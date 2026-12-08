import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'package:kaarbit_app/l10n/app_localizations.dart';
import 'package:kaarbit_app/screens/discover_screen.dart';
import 'package:kaarbit_app/screens/payouts_screen.dart';
import 'package:kaarbit_app/screens/publish_pack_screen.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
import 'package:kaarbit_app/widgets/responsive_shell.dart';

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

class _MockPresenceSocket implements PresenceSocket {
  final StreamController<dynamic> controller =
      StreamController<dynamic>.broadcast();
  bool _closed = false;

  void emit(Map<String, dynamic> event) {
    if (!_closed) {
      controller.add(jsonEncode(event));
    }
  }

  @override
  Stream<dynamic> get stream => controller.stream;
  @override
  bool get isClosed => _closed;
  @override
  void sendText(String text) {}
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

  testWidgets(
    'Spotlight Billboard renders rank numerals, movement pills, KAARBIT HOSTED badge, and Wishlist toggle',
    (tester) async {
      tester.view.physicalSize = const Size(1440, 960);
      tester.view.devicePixelRatio = 1.0;
      addTearDown(tester.view.reset);

      SharedPreferences.setMockInitialValues(<String, Object>{});
      final prefs = await SharedPreferences.getInstance();

      var wishlisted = false;
      var wishlistCount = 41;
      const packId = '11111111-1111-4111-8111-111111111111';
      const artistId = '22222222-2222-4222-8222-222222222222';
      const userId = '33333333-3333-4333-8333-333333333333';

      final api = ApiClient(
        prefs: prefs,
        httpClient: MockClient((req) async {
          if (req.url.path == '/spotlight') {
            return http.Response(
              jsonEncode(<String, dynamic>{
                'category': 'song',
                'cap': 20,
                'items': <Map<String, dynamic>>[
                  <String, dynamic>{
                    'id': 'sp-1',
                    'category': 'song',
                    'rank': 1,
                    'rank_delta': 2,
                    'is_new': false,
                    'pack_id': packId,
                    'track_index': 0,
                    'title': 'Lagos Midnight',
                    'artist_id': artistId,
                    'artist_name': 'Kora Wave',
                    'media_type': 'MUSIC',
                    'price_cents': 1200,
                    'serving_mode': 'KAARBIT_HOSTED',
                    'wishlist_count': wishlistCount,
                    'is_wishlisted': wishlisted,
                  },
                  <String, dynamic>{
                    'id': 'sp-2',
                    'category': 'song',
                    'rank': 2,
                    'rank_delta': 0,
                    'is_new': true,
                    'pack_id': '44444444-4444-4444-8444-444444444444',
                    'track_index': 1,
                    'title': 'Neon Rain',
                    'artist_id': artistId,
                    'artist_name': 'Kora Wave',
                    'media_type': 'MUSIC',
                    'price_cents': 1000,
                    'serving_mode': 'KAARBIT_HOSTED',
                    'wishlist_count': 19,
                    'is_wishlisted': false,
                  },
                ],
              }),
              200,
            );
          }
          if (req.url.path == '/wishlist' && req.method == 'POST') {
            wishlisted = true;
            wishlistCount = 42;
            return http.Response(
              jsonEncode(<String, dynamic>{
                'status': 'ok',
                'wishlisted': true,
                'wishlist_count': wishlistCount,
              }),
              200,
            );
          }
          if (req.url.path == '/wishlist' && req.method == 'DELETE') {
            wishlisted = false;
            wishlistCount = 41;
            return http.Response(
              jsonEncode(<String, dynamic>{
                'status': 'ok',
                'wishlisted': false,
                'wishlist_count': wishlistCount,
              }),
              200,
            );
          }
          if (req.url.path == '/stores/live' || req.url.path == '/stores/online') {
            return http.Response(jsonEncode(<String, dynamic>{'stores': []}), 200);
          }
          if (req.url.path == '/stores/discovery') {
            return http.Response(
              jsonEncode(<String, dynamic>{
                'shelf': 'TRENDING',
                'items': [],
                'stores': [],
                'available_tags': [],
              }),
              200,
            );
          }
          return http.Response(jsonEncode(<String, dynamic>{}), 200);
        }),
      );
      await api.signInWithUuid(userId: userId, displayName: 'Listener');

      final state = AppState(
        api: api,
        noticeStore: NoticeStore(prefs),
        playback: PlaybackController(backend: _NoopPlaybackBackend()),
        presence: PresenceClient(
          connector: (_, {headers}) async => _MockPresenceSocket(),
        ),
        localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
        prefs: prefs,
      );
      addTearDown(state.dispose);

      await state.refreshSpotlight();

      await tester.pumpWidget(
        _wrapWithApp(
          ListenableBuilder(
            listenable: state,
            builder: (_, _) => DiscoverScreen(appState: state),
          ),
        ),
      );
      await tester.pump();

      expect(find.byKey(const Key('spotlight_billboard')), findsOneWidget);
      expect(find.text('SPOTLIGHT CHARTS'), findsOneWidget);
      expect(find.text('01'), findsOneWidget);
      expect(find.text('02'), findsOneWidget);
      expect(find.text('#1'), findsOneWidget);
      expect(find.text('NEW'), findsOneWidget);
      expect(find.text('KAARBIT HOSTED'), findsNWidgets(2));
      expect(find.text('41'), findsOneWidget);

      await tester.tap(find.byKey(const Key('spotlight_wishlist_${packId}_0')));
      await tester.pumpAndSettle();
      expect(wishlisted, isTrue);
      expect(find.text('42'), findsOneWidget);

      // Verify PublishPackScreen renders Spotlight Rank meter & Copy Spotlight Link.
      await tester.pumpWidget(
        _wrapWithApp(PublishPackScreen(appState: state)),
      );
      await tester.pump();
      expect(find.byKey(const Key('publish_spotlight_rank_card')), findsOneWidget);
      expect(find.byKey(const Key('copy_spotlight_link_btn')), findsOneWidget);
    },
  );

  testWidgets(
    'Milestone Celebration Overlay renders on WS milestone_unlocked and marks celebrated on dismiss',
    (tester) async {
      tester.view.physicalSize = const Size(1440, 960);
      tester.view.devicePixelRatio = 1.0;
      addTearDown(tester.view.reset);

      SharedPreferences.setMockInitialValues(<String, Object>{});
      final prefs = await SharedPreferences.getInstance();

      const creatorId = '55555555-5555-4555-8555-555555555555';
      const milestoneId = '66666666-6666-4666-8666-666666666666';
      var celebratedCalled = false;

      final api = ApiClient(
        prefs: prefs,
        httpClient: MockClient((req) async {
          if (req.url.path == '/creator/milestones/$milestoneId/celebrate') {
            celebratedCalled = true;
            return http.Response(
              jsonEncode(<String, dynamic>{
                'status': 'celebrated',
                'milestone_id': milestoneId,
              }),
              200,
            );
          }
          return http.Response(jsonEncode(<String, dynamic>{}), 200);
        }),
      );
      await api.signInWithUuid(userId: creatorId, displayName: 'ChartStar');

      final sock = _MockPresenceSocket();
      final presence = PresenceClient(connector: (_, {headers}) async => sock);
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
        peerId: creatorId,
        role: 'seller',
      );

      await tester.pumpWidget(
        MaterialApp(
          theme: KaarbitTheme.dark(),
          locale: const Locale('en'),
          localizationsDelegates: AppLocalizations.localizationsDelegates,
          supportedLocales: AppLocalizations.supportedLocales,
          home: ListenableBuilder(
            listenable: state,
            builder: (_, _) => ResponsiveShell(
              appState: state,
              body: const SizedBox.shrink(),
            ),
          ),
        ),
      );
      await tester.pump();
      expect(find.byKey(const Key('milestone_celebration_overlay')), findsNothing);

      sock.emit(<String, dynamic>{
        'type': 'milestone_unlocked',
        'id': milestoneId,
        'creator_id': creatorId,
        'milestone_key': 'SPOTLIGHT_DEBUT',
        'headline': 'YOU HIT #04 ON SPOTLIGHT',
        'subtitle': 'Free KAARBIT Hosting unlocked!',
        'metadata_json': '{"rank":4,"pack_id":"11111111-1111-4111-8111-111111111111"}',
      });
      await tester.pump();
      await tester.pump(const Duration(milliseconds: 50));

      expect(find.byKey(const Key('milestone_celebration_overlay')), findsOneWidget);
      expect(find.text('YOU HIT #04 ON SPOTLIGHT'), findsOneWidget);
      expect(find.byKey(const Key('save_share_card_png_btn')), findsOneWidget);

      await tester.tap(find.byKey(const Key('dismiss_celebration_btn')));
      await tester.pumpAndSettle();

      expect(celebratedCalled, isTrue);
      expect(find.byKey(const Key('milestone_celebration_overlay')), findsNothing);
    },
  );

  testWidgets(
    'PayoutsScreen shows VERIFIED / NEEDS_UPDATE bank status and live autonomous payout states',
    (tester) async {
      tester.view.physicalSize = const Size(1440, 960);
      tester.view.devicePixelRatio = 1.0;
      addTearDown(tester.view.reset);

      SharedPreferences.setMockInitialValues(<String, Object>{});
      final prefs = await SharedPreferences.getInstance();

      const creatorId = '77777777-7777-4777-8777-777777777777';
      var bankStatus = 'VERIFIED';

      final api = ApiClient(
        prefs: prefs,
        httpClient: MockClient((req) async {
          if (req.url.path == '/payouts') {
            return http.Response(
              jsonEncode(<String, dynamic>{
                'creator_id': creatorId,
                'payable_cents': 4200,
                'payout_hold_cents': 1000,
                'bank_account': <String, dynamic>{
                  'creator_id': creatorId,
                  'bank_code': '058',
                  'account_number': '0123456789',
                  'account_name': 'CHART STAR LTD',
                  'recipient_code': 'RCP_live_999',
                  'status': bankStatus,
                },
                'payouts': <Map<String, dynamic>>[
                  <String, dynamic>{
                    'id': 'pay-1',
                    'creator_id': creatorId,
                    'amount_kobo': 1600000,
                    'amount_cents': 1000,
                    'currency': 'NGN',
                    'reference': 'kbt_pay_111',
                    'status': 'PAID',
                    'attempts': 1,
                    'updated_at_utc': '2026-12-08T12:00:00Z',
                  },
                  <String, dynamic>{
                    'id': 'pay-2',
                    'creator_id': creatorId,
                    'amount_kobo': 1600000,
                    'amount_cents': 1000,
                    'currency': 'NGN',
                    'reference': 'kbt_pay_222',
                    'status': 'REVERSED',
                    'attempts': 1,
                    'failure_reason': 'Account closed',
                    'updated_at_utc': '2026-12-08T13:00:00Z',
                  },
                ],
              }),
              200,
            );
          }
          return http.Response(jsonEncode(<String, dynamic>{}), 200);
        }),
      );
      await api.signInWithUuid(userId: creatorId, displayName: 'ChartStar');

      final state = AppState(
        api: api,
        noticeStore: NoticeStore(prefs),
        playback: PlaybackController(backend: _NoopPlaybackBackend()),
        presence: PresenceClient(
          connector: (_, {headers}) async => _MockPresenceSocket(),
        ),
        localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
        prefs: prefs,
      );
      addTearDown(state.dispose);

      await state.refreshPayoutsDashboard();

      await tester.pumpWidget(
        _wrapWithApp(
          ListenableBuilder(
            listenable: state,
            builder: (_, _) => PayoutsScreen(appState: state),
          ),
        ),
      );
      await tester.pump();

      expect(find.byKey(const Key('payout_bank_status_badge')), findsOneWidget);
      expect(find.text('VERIFIED'), findsOneWidget);
      expect(find.text('PAID'), findsOneWidget);
      expect(find.text('REVERSED'), findsOneWidget);
      expect(find.text('kbt_pay_111'), findsOneWidget);

      bankStatus = 'NEEDS_UPDATE';
      await state.refreshPayoutsDashboard();
      await tester.pump();
      expect(find.text('NEEDS UPDATE'), findsOneWidget);
    },
  );

  test('Pass 19 Resend HTML email template contains zero P2P terminology', () {
    final resendFile = File('../../server/src/resend_client.cpp');
    expect(resendFile.existsSync(), isTrue);
    final src = resendFile.readAsStringSync();
    final forbidden = RegExp(r'\bp2p\b|peer[- ]to[- ]peer', caseSensitive: false);
    expect(forbidden.hasMatch(src), isFalse);
  });
}
