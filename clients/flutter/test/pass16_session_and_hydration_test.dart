import 'dart:async';
import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'package:kaarbit_app/l10n/app_localizations.dart';
import 'package:kaarbit_app/main.dart';
import 'package:kaarbit_app/models/ledger_models.dart';
import 'package:kaarbit_app/models/mounted_pack.dart';
import 'package:kaarbit_app/models/pack_item.dart';
import 'package:kaarbit_app/screens/auth_screen.dart';
import 'package:kaarbit_app/screens/discover_screen.dart';
import 'package:kaarbit_app/screens/publish_pack_screen.dart';
import 'package:kaarbit_app/screens/storefront_screen.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';

class _NoopPlaybackBackend implements PlaybackBackend {
  final _playingCtrl = StreamController<bool>.broadcast();
  final _posCtrl = StreamController<Duration>.broadcast();
  final _durCtrl = StreamController<Duration>.broadcast();
  final _errCtrl = StreamController<String>.broadcast();

  @override
  Stream<bool> get playingStream => _playingCtrl.stream;
  @override
  Stream<Duration> get positionStream => _posCtrl.stream;
  @override
  Stream<Duration> get durationStream => _durCtrl.stream;
  @override
  Stream<String> get errorStream => _errCtrl.stream;
  @override
  VideoController? get videoController => null;

  @override
  Future<void> open(String url, {Map<String, String>? headers}) async {}
  @override
  Future<void> play() async {}
  @override
  Future<void> pause() async {}
  @override
  Future<void> seek(Duration position) async {}
  @override
  Future<void> setVolume(double volume) async {}
  @override
  Future<void> stop() async {}
  @override
  Future<void> dispose() async {
    await _playingCtrl.close();
    await _posCtrl.close();
    await _durCtrl.close();
    await _errCtrl.close();
  }
}

class _ControllablePresenceSocket implements PresenceSocket {
  final StreamController<dynamic> controller =
      StreamController<dynamic>.broadcast();
  final List<String> sentFrames = <String>[];
  bool _closed = false;

  void emitServerEvent(Map<String, dynamic> event) {
    if (!_closed) {
      controller.add(jsonEncode(event));
    }
  }

  @override
  Stream<dynamic> get stream => controller.stream;

  @override
  bool get isClosed => _closed;

  @override
  void sendText(String text) {
    sentFrames.add(text);
  }

  @override
  Future<void> close() async {
    _closed = true;
    await controller.close();
  }
}

Widget _wrapWithApp(Widget child) {
  return MaterialApp(
    theme: KaarbitTheme.dark(),
    locale: const Locale('en'),
    localizationsDelegates: AppLocalizations.localizationsDelegates,
    supportedLocales: AppLocalizations.supportedLocales,
    home: Scaffold(body: child),
  );
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  group('Pass 16 — Stale Session Auto-Recovery', () {
    testWidgets(
      '401 session_invalidated clears stale auth state, resets local node, and redirects to AuthScreen with notice',
      (tester) async {
        tester.view.physicalSize = const Size(1440, 960);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        const staleUserId = '11111111-1111-4111-8111-111111111111';
        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.authTokenKey: staleUserId,
          ApiClient.userIdKey: staleUserId,
          ApiClient.userHandleKey: 'StaleCreator',
          AppState.storeIconB64Key: 'ZmFrZQ==',
          AppState.mountedPacksKey: jsonEncode(<Map<String, dynamic>>[
            const MountedPack(
              packId: '22222222-2222-4222-8222-222222222222',
              title: 'Ghost Pack',
              artist: 'StaleCreator',
              mediaType: 'MUSIC',
              priceCents: 1000,
              folderPath: 'C:/tmp/ghost',
              tags: <String>['Electronic'],
            ).toJson(),
          ]),
        });
        final prefs = await SharedPreferences.getInstance();

        var nodeResetCalled = false;
        final api = ApiClient(
          prefs: prefs,
          httpClient: MockClient((req) async {
            if (req.url.path == '/api/config/public') {
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'paystack_public_key': '',
                  'fx_rate_ngn': 1600.0,
                }),
                200,
              );
            }
            if (req.url.path == '/me' || req.url.path == '/packs/publish') {
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'error': 'session_invalidated',
                  'reason': 'user_not_found',
                  'detail': 'Session invalidated: user no longer exists',
                }),
                401,
              );
            }
            return http.Response(jsonEncode(<String, dynamic>{}), 200);
          }),
        );

        final nodeClient = LocalNodeClient(
          isDesktopNodeSupportedOverride: true,
          baseUrl: 'http://127.0.0.1:18080',
          authToken: 'node-token',
          httpClient: MockClient((req) async {
            if (req.url.path == '/node/reset') {
              nodeResetCalled = true;
              return http.Response(jsonEncode(<String, dynamic>{'ok': true}), 200);
            }
            return http.Response(jsonEncode(<String, dynamic>{'ok': true}), 200);
          }),
        );

        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: PlaybackController(backend: _NoopPlaybackBackend()),
          presence: PresenceClient(
            connector: (_, {headers}) async => _ControllablePresenceSocket(),
          ),
          localNode: nodeClient,
          prefs: prefs,
        );
        addTearDown(state.dispose);

        expect(state.isAuthenticated, isTrue);
        expect(state.mountedPacks.length, 1);

        await tester.pumpWidget(KaarbitApp(appState: state));
        await tester.pump();

        // Trigger refreshAll which calls GET /me and receives 401 session_invalidated.
        await state.refreshAll(syncLocalNode: false);
        await tester.pumpAndSettle();

        expect(state.isAuthenticated, isFalse);
        expect(api.currentUserId, isEmpty);
        expect(prefs.getString(ApiClient.userIdKey), isNull);
        expect(prefs.getString(ApiClient.authTokenKey), isNull);
        expect(prefs.getString(AppState.mountedPacksKey), isNull);
        expect(state.mountedPacks, isEmpty);
        expect(nodeResetCalled, isTrue);
        expect(
          state.sessionResetNotice,
          'Session reset — please sign in again.',
        );
        expect(find.byType(AuthScreen), findsOneWidget);
        expect(
          find.byKey(const Key('session_reset_notice_banner')),
          findsOneWidget,
        );
        expect(
          find.text('Session reset — please sign in again.'),
          findsOneWidget,
        );
      },
    );

    test(
      'WebSocket error frame with session_invalidated triggers automatic session reset',
      () async {
        const staleUserId = '33333333-3333-4333-8333-333333333333';
        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.authTokenKey: staleUserId,
          ApiClient.userIdKey: staleUserId,
          ApiClient.userHandleKey: 'WsStale',
        });
        final prefs = await SharedPreferences.getInstance();

        final api = ApiClient(
          prefs: prefs,
          httpClient: MockClient(
            (_) async => http.Response(jsonEncode(<String, dynamic>{}), 200),
          ),
        );
        final wsSock = _ControllablePresenceSocket();
        final presence = PresenceClient(
          connector: (_, {headers}) async => wsSock,
        );
        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: PlaybackController(backend: _NoopPlaybackBackend()),
          presence: presence,
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(state.dispose);

        await presence.ensureConnected(
          wsUrl: 'ws://127.0.0.1:8080/ws',
          peerId: staleUserId,
          role: 'seller',
        );
        expect(state.isAuthenticated, isTrue);

        wsSock.emitServerEvent(<String, dynamic>{
          'type': 'error',
          'status': 'session_invalidated',
          'error': 'session_invalidated',
          'reason': 'user_not_found',
          'detail': 'Session invalidated: user no longer exists',
        });
        await Future<void>.delayed(const Duration(milliseconds: 50));

        expect(state.isAuthenticated, isFalse);
        expect(prefs.getString(ApiClient.userIdKey), isNull);
        expect(
          state.sessionResetNotice,
          'Session reset — please sign in again.',
        );
      },
    );

    testWidgets(
      'PublishPackScreen surfaces visible error banner when POST /packs/publish fails',
      (tester) async {
        tester.view.physicalSize = const Size(1440, 960);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        const userId = '44444444-4444-4444-8444-444444444444';
        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.authTokenKey: userId,
          ApiClient.userIdKey: userId,
          ApiClient.userHandleKey: 'CreatorErr',
        });
        final prefs = await SharedPreferences.getInstance();

        final api = ApiClient(
          prefs: prefs,
          httpClient: MockClient((req) async {
            if (req.url.path == '/packs/publish') {
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'error': 'ledger_error',
                  'detail': 'Simulated DB failure during publish',
                }),
                500,
              );
            }
            return http.Response(jsonEncode(<String, dynamic>{}), 200);
          }),
        );
        final nodeClient = LocalNodeClient(
          isDesktopNodeSupportedOverride: true,
          baseUrl: 'http://127.0.0.1:18080',
          authToken: 'tok',
          httpClient: MockClient((req) async {
            if (req.url.path == '/node/packs/mount') {
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'ok': false,
                  'error': 'ledger_error: Simulated DB failure during publish',
                }),
                400,
              );
            }
            return http.Response(jsonEncode(<String, dynamic>{'ok': true}), 200);
          }),
        );

        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: PlaybackController(backend: _NoopPlaybackBackend()),
          presence: PresenceClient(
            connector: (_, {headers}) async => _ControllablePresenceSocket(),
          ),
          localNode: nodeClient,
          prefs: prefs,
        );
        addTearDown(state.dispose);

        await expectLater(
          () => state.mountPack(
            packId: '55555555-5555-4555-8555-555555555555',
            folderPath: 'C:/tmp/nonexistent_unused',
            title: 'Should Fail',
            artist: 'CreatorErr',
            priceCents: 1000,
            mediaType: 'MUSIC',
            tags: const <String>['Electronic'],
            preScannedFiles: const <PackMediaFile>[
              PackMediaFile(relativePath: '01_track.wav', sizeBytes: 1024),
            ],
          ),
          throwsA(isA<LocalNodeException>()),
        );
        expect(state.mountedPacks, isEmpty);
        expect(state.lastPublishedPackId, isEmpty);

        // Also verify PublishPackScreen renders the error banner when triggered in UI.
        await tester.pumpWidget(
          _wrapWithApp(PublishPackScreen(appState: state)),
        );
        await tester.pump();
        await tester.enterText(
          find.byKey(const Key('publish_folder_input')),
          '.',
        );
        await tester.enterText(
          find.byKey(const Key('publish_title_input')),
          'Fail UI Pack',
        );
        await tester.tap(find.byKey(const Key('publish_tag_Electronic')));
        await tester.pump();
        await tester.ensureVisible(find.byKey(const Key('mount_pack_btn')));
        await tester.tap(find.byKey(const Key('mount_pack_btn')));
        await tester.pumpAndSettle();

        expect(find.byKey(const Key('publish_error_banner')), findsOneWidget);
        expect(state.mountedPacks, isEmpty);
      },
    );
  });

  group('Pass 16 — DB-to-UI Hydration with Nullable Optional Metadata', () {
    testWidgets(
      'DiscoverScreen and StorefrontScreen render newly mounted pack when cover_art, series_id, tags, and featured_pack are null/empty',
      (tester) async {
        tester.view.physicalSize = const Size(1440, 960);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        const sellerId = 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa';
        const buyerId = 'bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb';
        const packId = 'cccccccc-cccc-4ccc-8ccc-cccccccccccc';

        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.authTokenKey: buyerId,
          ApiClient.userIdKey: buyerId,
          ApiClient.userHandleKey: 'BuyerHydration',
        });
        final prefs = await SharedPreferences.getInstance();

        Map<String, dynamic> nullablePackJson() => <String, dynamic>{
              'pack_id': packId,
              'seller_id': sellerId,
              'title': 'Minimal Nullable Pack',
              'artist': null,
              'media_type': 'MUSIC',
              'price_cents': 1200,
              'cover_art_b64': null,
              'cover_art': null,
              'cover_url': null,
              'series_id': null,
              'series_title': null,
              'tags': null,
              'preview_track_rel_path': null,
              'seeder_online': true,
            };

        Map<String, dynamic> nullableStoreJson() => <String, dynamic>{
              'store_id': sellerId,
              'seller_id': sellerId,
              'store_name': 'Minimal Studio',
              'reputation_tag': null,
              'featured_pack': null,
              'online': true,
              'peer_status': 'online',
              'online_pack_count': 1,
              'packs': <Map<String, dynamic>>[nullablePackJson()],
            };

        final api = ApiClient(
          prefs: prefs,
          httpClient: MockClient((req) async {
            if (req.url.path == '/stores/live' ||
                req.url.path == '/stores/online') {
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'stores': <Map<String, dynamic>>[nullableStoreJson()],
                }),
                200,
              );
            }
            if (req.url.path == '/stores/discovery' ||
                req.url.path == '/catalog') {
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'shelf': 'TRENDING',
                  'available_tags': null,
                  'items': <Map<String, dynamic>>[
                    <String, dynamic>{
                      'store_id': sellerId,
                      'seller_id': sellerId,
                      'store_name': 'Minimal Studio',
                      'reputation_tag': null,
                      'pack': nullablePackJson(),
                    },
                  ],
                  'stores': <Map<String, dynamic>>[nullableStoreJson()],
                }),
                200,
              );
            }
            if (req.url.path == '/stores/$sellerId/packs') {
              return http.Response(jsonEncode(nullableStoreJson()), 200);
            }
            if (req.url.path == '/series') {
              return http.Response(jsonEncode(<String, dynamic>{'series': []}), 200);
            }
            return http.Response(jsonEncode(<String, dynamic>{}), 200);
          }),
        );

        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: PlaybackController(backend: _NoopPlaybackBackend()),
          presence: PresenceClient(
            connector: (_, {headers}) async => _ControllablePresenceSocket(),
          ),
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(state.dispose);

        await state.refreshDiscover();
        expect(state.discoverPacks.length, 1);
        expect(state.discoverPacks.first.packId, packId);
        expect(state.discoverPacks.first.artist, 'Minimal Studio');
        expect(state.discoverPacks.first.tags, isEmpty);

        await tester.pumpWidget(
          _wrapWithApp(DiscoverScreen(appState: state)),
        );
        await tester.pumpAndSettle();
        expect(find.text('Minimal Nullable Pack'), findsWidgets);

        await tester.pumpWidget(
          _wrapWithApp(
            StorefrontScreen(
              appState: state,
              store: OnlineStoreEntry(
                storeId: sellerId,
                sellerId: sellerId,
                storeName: 'Minimal Studio',
                peerStatus: 'online',
                packs: const <PackItem>[],
              ),
            ),
          ),
        );
        await tester.pumpAndSettle();
        expect(find.text('Minimal Nullable Pack'), findsOneWidget);
      },
    );
  });
}
