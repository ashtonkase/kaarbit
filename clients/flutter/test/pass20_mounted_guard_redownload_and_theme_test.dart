import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:kaarbit_app/l10n/app_localizations.dart';
import 'package:kaarbit_app/models/mounted_pack.dart';
import 'package:kaarbit_app/models/pack_item.dart';
import 'package:kaarbit_app/screens/library_screen.dart';
import 'package:kaarbit_app/screens/pack_detail_screen.dart';
import 'package:kaarbit_app/screens/storefront_screen.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
import 'package:kaarbit_app/widgets/spotlight_billboard.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';
import 'package:shared_preferences/shared_preferences.dart';

class _Pass20FakePlaybackBackend
    implements PlaybackBackend, ExtendedPlaybackBackend {
  final _playingCtrl = StreamController<bool>.broadcast();
  final _posCtrl = StreamController<Duration>.broadcast();
  final _durCtrl = StreamController<Duration>.broadcast();
  final _errCtrl = StreamController<String>.broadcast();
  final _bufCtrl = StreamController<Duration>.broadcast();
  final _bufferingCtrl = StreamController<bool>.broadcast();

  @override
  Stream<bool> get playingStream => _playingCtrl.stream;
  @override
  Stream<Duration> get positionStream => _posCtrl.stream;
  @override
  Stream<Duration> get durationStream => _durCtrl.stream;
  @override
  Stream<String> get errorStream => _errCtrl.stream;
  @override
  Stream<Duration> get bufferStream => _bufCtrl.stream;
  @override
  Stream<bool> get bufferingStream => _bufferingCtrl.stream;
  @override
  VideoController? get videoController => null;

  @override
  Future<void> open(String url, {Map<String, String>? headers}) async {
    _durCtrl.add(const Duration(minutes: 3));
    _playingCtrl.add(true);
  }

  @override
  Future<void> play() async => _playingCtrl.add(true);
  @override
  Future<void> pause() async => _playingCtrl.add(false);
  @override
  Future<void> seek(Duration position) async => _posCtrl.add(position);
  @override
  Future<void> setVolume(double volume) async {}
  @override
  Future<void> setRate(double rate) async {}
  @override
  Future<void> stop() async => _playingCtrl.add(false);

  @override
  Future<void> dispose() async {
    await _playingCtrl.close();
    await _posCtrl.close();
    await _durCtrl.close();
    await _errCtrl.close();
    await _bufCtrl.close();
    await _bufferingCtrl.close();
  }
}

Widget _wrapApp(Widget child) {
  return MediaQuery(
    data: const MediaQueryData(disableAnimations: true),
    child: MaterialApp(
      theme: KaarbitTheme.dark(),
      localizationsDelegates: AppLocalizations.localizationsDelegates,
      supportedLocales: AppLocalizations.supportedLocales,
      home: Scaffold(body: child),
    ),
  );
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  group('Pass 20: Mounted-pack delete guard, owned re-download & midnight-navy palette',
      () {
    testWidgets(
      'Currently mounted pack cannot be deleted from My Library and shows MOUNTED guard pill + tooltip',
      (tester) async {
        tester.view.physicalSize = const Size(1400, 900);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(() {
          tester.view.resetPhysicalSize();
          tester.view.resetDevicePixelRatio();
        });

        const userId = '11111111-2222-4333-8444-555555555555';
        const mountedPackId = 'aaaaaaaa-1111-4222-8333-444455556666';

        final sourceDir =
            Directory.systemTemp.createTempSync('kaarbit_p20_src_');
        addTearDown(() {
          if (sourceDir.existsSync()) {
            sourceDir.deleteSync(recursive: true);
          }
        });
        final sourceTrack = File(
          '${sourceDir.path}${Platform.pathSeparator}01_lagos_night.wav',
        )..writeAsBytesSync(List<int>.filled(256, 0x11));

        final mountedPack = MountedPack(
          packId: mountedPackId,
          title: 'Lagos Night Master',
          artist: '2face',
          mediaType: 'MUSIC',
          priceCents: 1500,
          folderPath: sourceDir.path,
          tags: const <String>['Afrobeats'],
        );

        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.userIdKey: userId,
          ApiClient.userHandleKey: '2face',
          AppState.mountedPacksKey: jsonEncode(<Map<String, dynamic>>[
            mountedPack.toJson(),
          ]),
        });
        final prefs = await SharedPreferences.getInstance();

        var backendDeleteCalls = 0;
        final mockHttp = MockClient((req) async {
          if (req.url.path == '/library') {
            final archived = req.url.queryParameters['archived'] == 'true';
            return http.Response(
              jsonEncode(<String, dynamic>{
                'items': archived
                    ? <dynamic>[]
                    : <Map<String, dynamic>>[
                        <String, dynamic>{
                          'pack_id': mountedPackId,
                          'seller_id': userId,
                          'pack_title': 'Lagos Night Master',
                          'artist': '2face',
                          'media_type': 'MUSIC',
                          'source': 'creator',
                          'is_creator': true,
                          'is_archived': false,
                          'seeder_online': true,
                        },
                      ],
              }),
              200,
            );
          }
          if (req.url.path.endsWith('/delete')) {
            backendDeleteCalls++;
            return http.Response(
              jsonEncode(<String, dynamic>{'error': 'pack_mounted'}),
              409,
            );
          }
          return http.Response('{}', 200);
        });

        final api = ApiClient(httpClient: mockHttp, prefs: prefs);
        final playback = PlaybackController(backend: _Pass20FakePlaybackBackend());
        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: playback,
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(() {
          state.dispose();
          playback.dispose();
        });

        await state.refreshLibrary();
        expect(state.isPackMounted(mountedPackId), isTrue);
        expect(state.liveLibraryCount, 1);

        // Programmatic delete attempt must be rejected cleanly without touching source folder or calling backend.
        final deleted = await state.deleteLibraryPack(
          mountedPackId,
          removeLocalFiles: true,
        );
        expect(deleted, isFalse);
        expect(state.errorMessage, AppState.mountedDeleteGuardTooltip);
        expect(backendDeleteCalls, 0);
        expect(sourceTrack.existsSync(), isTrue);
        expect(state.liveLibraryCount, 1);
        expect(state.archivedLibrary, isEmpty);

        // Render My Library and verify MOUNTED pill + tooltip and no Delete button in Tracklist sheet.
        await tester.pumpWidget(
          _wrapApp(
            ListenableBuilder(
              listenable: state,
              builder: (context, _) => LibraryScreen(appState: state),
            ),
          ),
        );
        await tester.pumpAndSettle();

        expect(find.text('MOUNTED'), findsWidgets);

        // Tap TRACKLIST in hero to open the tracklist sheet for the mounted pack.
        await tester.tap(find.text('TRACKLIST'));
        await tester.pumpAndSettle();

        expect(find.byKey(const Key('library_tracklist_sheet')), findsOneWidget);
        expect(
          find.byKey(const Key('library_mounted_pill_$mountedPackId')),
          findsOneWidget,
        );
        expect(
          find.byKey(const Key('library_delete_btn_$mountedPackId')),
          findsNothing,
        );
        expect(find.text('Delete'), findsNothing);

        final tooltipFinder = find.ancestor(
          of: find.byKey(const Key('library_mounted_pill_$mountedPackId')),
          matching: find.byType(Tooltip),
        );
        expect(tooltipFinder, findsOneWidget);
        final tooltipWidget = tester.widget<Tooltip>(tooltipFinder);
        expect(
          tooltipWidget.message,
          'Unmount this pack in Publish Pack before removing it from your library.',
        );
        expect(tester.takeException(), isNull);
      },
    );

    testWidgets(
      'Deleted owned pack shows Re-download in Pack Details & Storefront when creator is online, and restores to Active on tap',
      (tester) async {
        tester.view.physicalSize = const Size(1400, 900);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(() {
          tester.view.resetPhysicalSize();
          tester.view.resetDevicePixelRatio();
        });

        const buyerId = '22222222-3333-4444-8555-666666666666';
        const sellerId = '77777777-8888-4999-8aaa-bbbbbbbbbbbb';
        const packId = 'bbbbbbbb-1111-4222-8333-444455556666';

        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.userIdKey: buyerId,
          ApiClient.userHandleKey: 'BuyerOne',
        });
        final prefs = await SharedPreferences.getInstance();

        var isArchivedOnServer = true;
        var restoreCalls = 0;
        var redownloadCalls = 0;

        final mockHttp = MockClient((req) async {
          if (req.url.path == '/library') {
            final archived = req.url.queryParameters['archived'] == 'true';
            final item = <String, dynamic>{
              'pack_id': packId,
              'seller_id': sellerId,
              'pack_title': 'Online Re-Download LP',
              'artist': '2face',
              'media_type': 'MUSIC',
              'source': 'purchase',
              'is_creator': false,
              'is_archived': isArchivedOnServer,
              'seeder_online': true,
            };
            final include = archived ? isArchivedOnServer : !isArchivedOnServer;
            return http.Response(
              jsonEncode(<String, dynamic>{
                'items': include ? <Map<String, dynamic>>[item] : <dynamic>[],
              }),
              200,
            );
          }
          if (req.url.path == '/library/$packId/restore') {
            restoreCalls++;
            isArchivedOnServer = false;
            return http.Response(
              jsonEncode(<String, dynamic>{
                'status': 'restored',
                'pack_id': packId,
                'is_archived': false,
              }),
              200,
            );
          }
          if (req.url.path == '/redownload') {
            redownloadCalls++;
            return http.Response(
              jsonEncode(<String, dynamic>{
                'receipt_token': <String, dynamic>{
                  'receipt_id': 'rcpt-p20-1',
                  'buyer_id': buyerId,
                  'seller_id': sellerId,
                  'pack_id': packId,
                  'amount_cents': 0,
                  'issued_at_unix': 1700000000,
                  'signature_hex': 'aa' * 64,
                },
                'download_count': 2,
                'fee_cents': 0,
                'buyer_balance_cents': 1000,
              }),
              200,
            );
          }
          if (req.url.path == '/stores/live' ||
              req.url.path == '/stores/online' ||
              req.url.path == '/stores/discovery') {
            final packJson = <String, dynamic>{
              'pack_id': packId,
              'seller_id': sellerId,
              'title': 'Online Re-Download LP',
              'artist': '2face',
              'media_type': 'MUSIC',
              'price_cents': 1200,
              'is_owned': true,
              'is_creator': false,
              'is_archived': isArchivedOnServer,
              'seeder_online': true,
              'tags': <String>['Afrobeats'],
            };
            final storeJson = <String, dynamic>{
              'store_id': sellerId,
              'seller_id': sellerId,
              'store_name': '2face Live Store',
              'reputation_tag': 'New Seller',
              'packs': <Map<String, dynamic>>[packJson],
            };
            return http.Response(
              jsonEncode(<String, dynamic>{
                'stores': <Map<String, dynamic>>[storeJson],
                'items': <Map<String, dynamic>>[
                  <String, dynamic>{
                    'store_id': sellerId,
                    'seller_id': sellerId,
                    'store_name': '2face Live Store',
                    'pack': packJson,
                  },
                ],
                'available_tags': <String>['Afrobeats'],
              }),
              200,
            );
          }
          return http.Response('{}', 200);
        });

        final api = ApiClient(httpClient: mockHttp, prefs: prefs);
        final playback = PlaybackController(backend: _Pass20FakePlaybackBackend());
        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: playback,
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(() {
          state.dispose();
          playback.dispose();
        });

        await state.refreshLibrary();
        await state.refreshDiscover();

        expect(state.archivedLibrary.length, 1);
        expect(state.activeLibrary, isEmpty);
        expect(state.discoverPacks.length, 1);

        final onlinePack = state.discoverPacks.first;
        final onlineStore = state.liveStores.first;

        // 1. StorefrontScreen shows enabled Re-download button on PackCard
        await tester.pumpWidget(
          _wrapApp(
            StorefrontScreen(
              appState: state,
              store: onlineStore,
            ),
          ),
        );
        await tester.pumpAndSettle();

        final cardRedownloadBtn = find.byKey(const Key('pack_card_redownload_$packId'));
        expect(cardRedownloadBtn, findsOneWidget);
        expect(find.text('Re-download'), findsOneWidget);
        expect(tester.widget<ElevatedButton>(cardRedownloadBtn).onPressed, isNotNull);

        // 2. PackDetailScreen shows enabled Re-download button and restores to Active on click
        await tester.pumpWidget(
          _wrapApp(
            PackDetailScreen(
              appState: state,
              pack: onlinePack,
            ),
          ),
        );
        await tester.pumpAndSettle();

        final detailBtn = find.byKey(const Key('pack_detail_redownload_btn'));
        expect(detailBtn, findsOneWidget);
        expect(tester.widget<ElevatedButton>(detailBtn).onPressed, isNotNull);

        await tester.tap(detailBtn);
        await tester.pumpAndSettle();

        expect(restoreCalls, 1);
        expect(redownloadCalls, 1);
        expect(state.archivedLibrary, isEmpty);
        expect(state.activeLibrary.any((e) => e.packId == packId), isTrue);
        expect(tester.takeException(), isNull);
      },
    );

    testWidgets(
      'Deleted owned KAARBIT_HOSTED Spotlight item enables Re-download even with creator offline, pulls hosted file, and restores to Active',
      (tester) async {
        tester.view.physicalSize = const Size(1400, 900);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(() {
          tester.view.resetPhysicalSize();
          tester.view.resetDevicePixelRatio();
        });

        const buyerId = '33333333-4444-4555-8666-777777777777';
        const offlineSellerId = '88888888-9999-4aaa-8bbb-cccccccccccc';
        const hostedPackId = 'cccccccc-1111-4222-8333-444455556666';
        const unhostedOfflinePackId = 'dddddddd-1111-4222-8333-444455556666';

        final dlDir = Directory.systemTemp.createTempSync('kaarbit_p20_dl_');
        addTearDown(() {
          if (dlDir.existsSync()) {
            dlDir.deleteSync(recursive: true);
          }
        });

        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.userIdKey: buyerId,
          ApiClient.userHandleKey: 'SpotlightBuyer',
        });
        final prefs = await SharedPreferences.getInstance();

        var hostedArchived = true;
        var hostedEndpointHits = 0;

        final mockHttp = MockClient((req) async {
          if (req.url.path == '/library') {
            final archived = req.url.queryParameters['archived'] == 'true';
            final items = <Map<String, dynamic>>[];
            if (archived) {
              if (hostedArchived) {
                items.add(<String, dynamic>{
                  'pack_id': hostedPackId,
                  'seller_id': offlineSellerId,
                  'pack_title': 'Midnight Spotlight Anthem',
                  'artist': 'Offline Creator',
                  'media_type': 'MUSIC',
                  'source': 'purchase',
                  'is_creator': false,
                  'is_archived': true,
                  'seeder_online': false,
                });
              }
              items.add(<String, dynamic>{
                'pack_id': unhostedOfflinePackId,
                'seller_id': offlineSellerId,
                'pack_title': 'Offline Unhosted Track',
                'artist': 'Offline Creator',
                'media_type': 'MUSIC',
                'source': 'purchase',
                'is_creator': false,
                'is_archived': true,
                'seeder_online': false,
              });
            } else if (!hostedArchived) {
              items.add(<String, dynamic>{
                'pack_id': hostedPackId,
                'seller_id': offlineSellerId,
                'pack_title': 'Midnight Spotlight Anthem',
                'artist': 'Offline Creator',
                'media_type': 'MUSIC',
                'source': 'purchase',
                'is_creator': false,
                'is_archived': false,
                'seeder_online': false,
              });
            }
            return http.Response(
              jsonEncode(<String, dynamic>{'items': items}),
              200,
            );
          }
          if (req.url.path == '/library/$hostedPackId/restore') {
            hostedArchived = false;
            return http.Response(
              jsonEncode(<String, dynamic>{
                'status': 'restored',
                'pack_id': hostedPackId,
                'is_archived': false,
              }),
              200,
            );
          }
          if (req.url.path == '/spotlight') {
            return http.Response(
              jsonEncode(<String, dynamic>{
                'category': 'song',
                'cap': 20,
                'items': <Map<String, dynamic>>[
                  <String, dynamic>{
                    'id': 'spot-1',
                    'category': 'song',
                    'rank': 1,
                    'pack_id': hostedPackId,
                    'track_index': 0,
                    'title': 'Midnight Spotlight Anthem',
                    'album_title': 'Midnight Spotlight Anthem',
                    'artist_id': offlineSellerId,
                    'artist_name': 'Offline Creator',
                    'media_type': 'MUSIC',
                    'price_cents': 1500,
                    'serving_mode': 'KAARBIT_HOSTED',
                    'wishlist_count': 42,
                  },
                ],
              }),
              200,
            );
          }
          if (req.url.path == '/spotlight/hosted/$hostedPackId') {
            hostedEndpointHits++;
            return http.Response(
              jsonEncode(<String, dynamic>{
                'pack_id': hostedPackId,
                'track_index': 0,
                'category': 'song',
                'title': 'Midnight Spotlight Anthem',
                'artist_id': offlineSellerId,
              }),
              200,
              headers: const <String, String>{
                'content-type': 'application/json',
                'x-kaarbit-serving-mode': 'KAARBIT_HOSTED',
              },
            );
          }
          if (req.url.path == '/stores/live' ||
              req.url.path == '/stores/online' ||
              req.url.path == '/stores/discovery') {
            return http.Response(
              jsonEncode(<String, dynamic>{
                'stores': <dynamic>[],
                'items': <dynamic>[],
                'available_tags': <dynamic>[],
              }),
              200,
            );
          }
          return http.Response('{}', 200);
        });

        final api = ApiClient(httpClient: mockHttp, prefs: prefs);
        final playback = PlaybackController(backend: _Pass20FakePlaybackBackend());
        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: playback,
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(() {
          state.dispose();
          playback.dispose();
        });

        await state.setDownloadsDir(dlDir.path);
        await state.refreshLibrary();
        await state.refreshSpotlight();

        // Creator is completely offline (zero live stores)
        expect(state.liveStores, isEmpty);
        expect(state.isPackCreatorOnline(hostedPackId, sellerId: offlineSellerId), isFalse);
        expect(state.isPackKaarbitHosted(hostedPackId), isTrue);
        expect(state.canRedownloadPack(hostedPackId, sellerId: offlineSellerId), isTrue);
        expect(
          state.canRedownloadPack(unhostedOfflinePackId, sellerId: offlineSellerId),
          isFalse,
        );

        // 1. Offline unhosted pack in PackDetailScreen shows disabled Re-download with "Creator Offline" tooltip
        await tester.pumpWidget(
          _wrapApp(
            PackDetailScreen(
              appState: state,
              pack: const PackItem(
                packId: unhostedOfflinePackId,
                sellerId: offlineSellerId,
                title: 'Offline Unhosted Track',
                artist: 'Offline Creator',
                mediaType: 'MUSIC',
                isOwned: true,
                isArchived: true,
                seederOnline: false,
                servingMode: 'CREATOR_DIRECT',
              ),
            ),
          ),
        );
        await tester.pumpAndSettle();

        final disabledBtn = find.byKey(const Key('pack_detail_redownload_btn'));
        expect(disabledBtn, findsOneWidget);
        expect(tester.widget<ElevatedButton>(disabledBtn).onPressed, isNull);
        final offlineTooltip = tester.widget<Tooltip>(
          find.ancestor(of: disabledBtn, matching: find.byType(Tooltip)),
        );
        expect(offlineTooltip.message, 'Creator Offline');

        // 2. SpotlightBillboard shows enabled Re-download button for KAARBIT_HOSTED deleted owned item
        await tester.pumpWidget(
          _wrapApp(
            ListenableBuilder(
              listenable: state,
              builder: (context, _) => SpotlightBillboard(
                appState: state,
                onInspectPack: (_) {},
                onPlayPreview: (_) {},
              ),
            ),
          ),
        );
        await tester.pumpAndSettle();

        final spotRedownloadBtn = find.byKey(
          const Key('spotlight_redownload_${hostedPackId}_0'),
        );
        expect(spotRedownloadBtn, findsOneWidget);
        expect(
          tester.widget<ElevatedButton>(spotRedownloadBtn).onPressed,
          isNotNull,
        );

        // Tap Re-download -> restores to Active, fetches from /spotlight/hosted/<packId>, writes playable file!
        await tester.tap(spotRedownloadBtn);
        await tester.pumpAndSettle();

        expect(hostedEndpointHits, 1);
        expect(state.activeLibrary.any((e) => e.packId == hostedPackId), isTrue);
        expect(state.archivedLibrary.any((e) => e.packId == hostedPackId), isFalse);
        expect(state.hasLocalPlayableFiles(hostedPackId), isTrue);
        expect(state.localTracks.any((t) => t.packId == hostedPackId), isTrue);
        expect(state.pullProgress.succeeded, isTrue);
        expect(tester.takeException(), isNull);
      },
    );

    test('KaarbitTheme uses calm midnight-navy web storefront palette tokens', () {
      final theme = KaarbitTheme.dark();

      // App Canvas Background: #0A0F1A / #0B1120
      expect(KaarbitTheme.canvas, const Color(0xFF0A0F1A));
      expect(KaarbitTheme.canvasDeep, const Color(0xFF0B1120));
      expect(theme.scaffoldBackgroundColor, const Color(0xFF0A0F1A));

      // Elevated Cards, Sidebar & Top Bar Surfaces + slate borders
      expect(KaarbitTheme.surface, const Color(0xFF111827));
      expect(KaarbitTheme.card, const Color(0xFF131C2E));
      expect(KaarbitTheme.border, const Color(0xFF1F2937));
      expect(KaarbitTheme.hairline, const Color(0xFF243047));
      expect(theme.colorScheme.surface, const Color(0xFF111827));
      expect(theme.cardColor, const Color(0xFF131C2E));

      // Primary Royal Blue CTAs & Active Pills (#2563EB / hover #3B82F6 / white text)
      expect(KaarbitTheme.accent, const Color(0xFF2563EB));
      expect(KaarbitTheme.accentHover, const Color(0xFF3B82F6));
      expect(KaarbitTheme.chipSelected, const Color(0xFF2563EB));
      expect(KaarbitTheme.textOnAccent, const Color(0xFFFFFFFF));
      expect(theme.colorScheme.primary, const Color(0xFF2563EB));
      expect(theme.colorScheme.onPrimary, const Color(0xFFFFFFFF));

      // Secondary / Tag / Reputation Pills (#172554 / #1E293B + #60A5FA)
      expect(KaarbitTheme.tagBg, const Color(0xFF172554));
      expect(KaarbitTheme.tagBgSubtle, const Color(0xFF1E293B));
      expect(KaarbitTheme.tagText, const Color(0xFF60A5FA));

      // Owned / Live Status Pills (Emerald green)
      expect(KaarbitTheme.ownedGreen, const Color(0xFF10B981));
      expect(KaarbitTheme.ownedGreenDark, const Color(0xFF059669));
      expect(KaarbitTheme.ownedTintBg, const Color(0xFF064E3B));
      expect(KaarbitTheme.ownedTintText, const Color(0xFF34D399));

      // Typography (crisp soft white, cool muted slate, warm amber)
      expect(KaarbitTheme.textPrimary, const Color(0xFFF8FAFC));
      expect(KaarbitTheme.textMuted, const Color(0xFF94A3B8));
      expect(KaarbitTheme.warningAmber, const Color(0xFFF59E0B));
    });

    test('Zero user-facing P2P or Peer-to-Peer strings in UI or .arb files', () {
      final p2pRegex = RegExp(r'\b(p2p|peer-to-peer)\b', caseSensitive: false);

      // 1. Check all .arb localization files
      final l10nDir = Directory('lib/l10n');
      expect(l10nDir.existsSync(), isTrue);
      for (final file
          in l10nDir.listSync().whereType<File>().where((f) => f.path.endsWith('.arb'))) {
        final content = file.readAsStringSync();
        expect(
          p2pRegex.hasMatch(content),
          isFalse,
          reason: 'Found forbidden P2P terminology in ${file.path}',
        );
      }

      // 2. Check string literals in all lib/screens and lib/widgets Dart files
      final stringLiteralRegex = RegExp(r'''(['"])((?:\\.|(?!\1).)*)\1''');
      for (final dirPath in const <String>['lib/screens', 'lib/widgets']) {
        final dir = Directory(dirPath);
        expect(dir.existsSync(), isTrue);
        for (final file
            in dir.listSync().whereType<File>().where((f) => f.path.endsWith('.dart'))) {
          final lines = file.readAsLinesSync();
          for (var i = 0; i < lines.length; i++) {
            final line = lines[i].trim();
            if (line.startsWith('//') || line.startsWith('///') || line.startsWith('import ')) {
              continue;
            }
            for (final m in stringLiteralRegex.allMatches(line)) {
              final literal = m.group(2) ?? '';
              expect(
                p2pRegex.hasMatch(literal),
                isFalse,
                reason:
                    'Found forbidden P2P string "$literal" in ${file.path}:${i + 1}',
              );
            }
          }
        }
      }
    });
  });
}
