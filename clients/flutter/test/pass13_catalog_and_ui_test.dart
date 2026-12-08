import 'dart:async';
import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:kaarbit_app/main.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/motion.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';
import 'package:shared_preferences/shared_preferences.dart';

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
  final _ctrl = StreamController<dynamic>.broadcast();
  final List<Map<String, dynamic>> sentFrames = <Map<String, dynamic>>[];
  bool _closed = false;

  @override
  Stream<dynamic> get stream => _ctrl.stream;

  @override
  bool get isClosed => _closed;

  @override
  void sendText(String text) {
    sentFrames.add(jsonDecode(text) as Map<String, dynamic>);
  }

  void pushInbound(Map<String, dynamic> event) {
    if (!_closed) {
      _ctrl.add(jsonEncode(event));
    }
  }

  @override
  Future<void> close() async {
    _closed = true;
    await _ctrl.close();
  }
}

void main() {
  const buyerUuid = '550e8400-e29b-41d4-a716-446655440201';
  const sellerUuid = '550e8400-e29b-41d4-a716-446655440202';
  const mountedPackId = '550e8400-e29b-41d4-a716-446655440203';
  const ownedLibPackId = '550e8400-e29b-41d4-a716-446655440204';

  testWidgets(
      'Buyer sees Seller mounted pack in Discover & Storefront, and unmount clears both',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: buyerUuid,
      ApiClient.authTokenKey: buyerUuid,
      ApiClient.userHandleKey: 'BuyerP13',
    });
    final prefs = await SharedPreferences.getInstance();

    var packMounted = true;
    final requestedPaths = <String>[];

    final mockHttp = MockClient((req) async {
      requestedPaths.add(req.url.path);
      final packsPayload = packMounted
          ? <Map<String, dynamic>>[
              <String, dynamic>{
                'pack_id': mountedPackId,
                'seller_id': sellerUuid,
                'title': 'Oldest Young Man',
                'artist': '2Baba',
                'media_type': 'MUSIC',
                'price_cents': 1800,
                'file_count': 15,
                'track_names': <String>['01_intro.wav', '02_happy.wav'],
                'tags': <String>['Afrobeats'],
                'seeder_online': true,
              },
            ]
          : <Map<String, dynamic>>[];

      if (req.url.path == '/api/config/public') {
        return http.Response(
          jsonEncode(<String, dynamic>{'fx_rate_ngn': 1600}),
          200,
        );
      }
      if (req.url.path == '/stores/live' || req.url.path == '/stores/online') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'stores': <Map<String, dynamic>>[
              <String, dynamic>{
                'store_id': sellerUuid,
                'seller_id': sellerUuid,
                'store_name': '2Baba Studio',
                'online_pack_count': packsPayload.length,
                'peer_status': 'online',
                'reputation_tag': 'Trusted',
                'avg_rating': 4.8,
                'rating_count': 12,
                'verified_sales_count': 30,
                'featured_pack':
                    packsPayload.isNotEmpty ? packsPayload.first : null,
                'packs': packsPayload,
              },
            ],
          }),
          200,
        );
      }
      if (req.url.path == '/stores/$sellerUuid/packs') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'online': true,
            'store_id': sellerUuid,
            'seller_id': sellerUuid,
            'store_name': '2Baba Studio',
            'online_pack_count': packsPayload.length,
            'peer_status': 'online',
            'reputation_tag': 'Trusted',
            'avg_rating': 4.8,
            'rating_count': 12,
            'verified_sales_count': 30,
            'featured_pack':
                packsPayload.isNotEmpty ? packsPayload.first : null,
            'packs': packsPayload,
          }),
          200,
        );
      }
      if (req.url.path == '/stores/discovery') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'shelf': 'TRENDING',
            'available_tags': packMounted ? <String>['Afrobeats'] : <String>[],
            'items': packsPayload
                .map(
                  (pk) => <String, dynamic>{
                    'store_id': sellerUuid,
                    'seller_id': sellerUuid,
                    'store_name': '2Baba Studio',
                    'reputation_tag': 'Trusted',
                    'pack': pk,
                  },
                )
                .toList(growable: false),
          }),
          200,
        );
      }
      if (req.url.path == '/library') {
        return http.Response(
          jsonEncode(<String, dynamic>{'items': <dynamic>[]}),
          200,
        );
      }
      if (req.url.path == '/series') {
        return http.Response(
          jsonEncode(<String, dynamic>{'series': <dynamic>[]}),
          200,
        );
      }
      if (req.url.path == '/wallet/balance') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'user_id': buyerUuid,
            'wallet_balance_cents': 6000,
            'seller_payable_cents': 0,
            'relay_earnings_cents': 0,
          }),
          200,
        );
      }
      return http.Response('{}', 200);
    });

    final sock = _ControllablePresenceSocket();
    final presence = PresenceClient(
      connector: (_, {headers}) async => sock,
    );
    await presence.ensureConnected(
      wsUrl: 'ws://127.0.0.1:8080/ws',
      peerId: buyerUuid,
      role: 'buyer',
    );

    final state = AppState(
      api: ApiClient(prefs: prefs, httpClient: mockHttp),
      noticeStore: NoticeStore(prefs),
      playback: PlaybackController(backend: _NoopPlaybackBackend()),
      presence: presence,
      localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
      prefs: prefs,
    );
    await state.initialize(resolvePlatformDirs: false);

    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    // 1. Discover shows Seller's mounted pack in Featured Drop + Steam Grid
    expect(find.text('FEATURED DROP /\nOLDEST YOUNG MAN'), findsOneWidget);
    expect(find.text('2Baba Studio'), findsWidgets);
    await tester.drag(find.byType(CustomScrollView), const Offset(0, -400));
    await tester.pumpAndSettle();
    expect(find.text('Oldest Young Man'), findsWidgets);
    expect(find.text('DIRECT'), findsWidgets);

    // 2. Tap Seller's Live Store card in Discover -> Storefront fetches /stores/:id/packs & renders pack
    final storeCard = find.byKey(const Key('discover_live_store_$sellerUuid'));
    await tester.ensureVisible(storeCard);
    await tester.pumpAndSettle();
    expect(storeCard, findsOneWidget);
    await tester.tap(storeCard);
    await tester.pumpAndSettle();

    expect(requestedPaths, contains('/stores/$sellerUuid/packs'));
    expect(find.text('2BABA STUDIO'), findsOneWidget);
    expect(find.text('Oldest Young Man'), findsOneWidget);
    expect(find.text('1 pack'), findsWidgets);

    // 3. Seller unmounts -> WS pack_unmounted removes pack from BOTH Discover and Storefront
    packMounted = false;
    sock.pushInbound(<String, dynamic>{
      'type': 'pack_unmounted',
      'store_id': sellerUuid,
      'seller_id': sellerUuid,
      'pack_id': mountedPackId,
    });
    await tester.pumpAndSettle();

    expect(state.discoverPacks, isEmpty);
    expect(state.liveStores.single.packs, isEmpty);
    expect(find.text('Oldest Young Man'), findsNothing);
    expect(
      find.text(
        "This creator's store is open, with no mounted packs right now.",
      ),
      findsOneWidget,
    );

    state.dispose();
  });

  testWidgets(
      'Paula Scher sidebar, My Library Cinema Mode, and KaarbitMotion reduced-motion & pulse',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: buyerUuid,
      ApiClient.authTokenKey: buyerUuid,
      ApiClient.userHandleKey: 'CinemaUser',
    });
    final prefs = await SharedPreferences.getInstance();

    final mockHttp = MockClient((req) async {
      if (req.url.path == '/api/config/public') {
        return http.Response(
          jsonEncode(<String, dynamic>{'fx_rate_ngn': 1600}),
          200,
        );
      }
      if (req.url.path == '/stores/live' || req.url.path == '/stores/online') {
        return http.Response(
          jsonEncode(<String, dynamic>{'stores': <dynamic>[]}),
          200,
        );
      }
      if (req.url.path == '/stores/discovery') {
        return http.Response(
          jsonEncode(<String, dynamic>{'items': <dynamic>[]}),
          200,
        );
      }
      if (req.url.path == '/library') {
        final archived = req.url.queryParameters['archived'] == 'true';
        return http.Response(
          jsonEncode(<String, dynamic>{
            'items': archived
                ? <dynamic>[]
                : <Map<String, dynamic>>[
                    <String, dynamic>{
                      'pack_id': ownedLibPackId,
                      'pack_title': 'Oldest Young Man',
                      'artist': '2Baba',
                      'media_type': 'MUSIC',
                      'source': 'purchase',
                      'is_creator': false,
                      'seeder_online': true,
                    },
                  ],
          }),
          200,
        );
      }
      if (req.url.path == '/series') {
        return http.Response(
          jsonEncode(<String, dynamic>{'series': <dynamic>[]}),
          200,
        );
      }
      if (req.url.path == '/wallet/balance') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'user_id': buyerUuid,
            'wallet_balance_cents': 6000,
            'seller_payable_cents': 0,
            'relay_earnings_cents': 0,
          }),
          200,
        );
      }
      return http.Response('{}', 200);
    });

    final state = AppState(
      api: ApiClient(prefs: prefs, httpClient: mockHttp),
      noticeStore: NoticeStore(prefs),
      playback: PlaybackController(backend: _NoopPlaybackBackend()),
      presence: PresenceClient(
        connector: (_, {headers}) async => _ControllablePresenceSocket(),
      ),
      localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
      prefs: prefs,
    );
    await state.initialize(resolvePlatformDirs: false);
    state.setTab(NavTab.library);

    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    // 1. Icon-only enlarged bunny mark (>= 88px) with NO 'KAARBIT' text in sidebar
    expect(find.text('KAARBIT'), findsNothing);
    final bunnyImages = tester.widgetList<Image>(find.byType(Image)).toList();
    expect(
      bunnyImages.any((img) => (img.width ?? 0) >= 88 && (img.height ?? 0) >= 88),
      isTrue,
    );

    // 2. My Library Netflix Cinema Mode hero + rail
    expect(find.text('MY\nLIBRARY'), findsOneWidget);
    expect(find.text('PLAY'), findsOneWidget);
    expect(find.text('TRACKLIST'), findsOneWidget);
    expect(find.text('OWNED ALBUMS & PACKS'), findsOneWidget);
    expect(find.text('OLDEST YOUNG MAN'), findsOneWidget);

    // 3. Reduced motion skips staggers/pulse; LivePulseDot animates when forcePulseInTests=true
    KaarbitMotion.forcePulseInTests = true;
    addTearDown(() => KaarbitMotion.forcePulseInTests = false);

    await tester.pumpWidget(
      const MaterialApp(
        home: MediaQuery(
          data: MediaQueryData(disableAnimations: true),
          child: Scaffold(
            body: StaggeredEntrance(
              index: 3,
              child: LivePulseDot(size: 10),
            ),
          ),
        ),
      ),
    );
    await tester.pump(const Duration(milliseconds: 50));
    final ctxReduced = tester.element(find.byType(LivePulseDot));
    expect(KaarbitMotion.isReducedMotion(ctxReduced), isTrue);
    expect(KaarbitMotion.shouldRepeatPulse(ctxReduced), isFalse);

    await tester.pumpWidget(
      const MaterialApp(
        home: MediaQuery(
          data: MediaQueryData(disableAnimations: false),
          child: Scaffold(
            body: LivePulseDot(size: 10),
          ),
        ),
      ),
    );
    await tester.pump(const Duration(milliseconds: 300));
    final ctxActive = tester.element(find.byType(LivePulseDot));
    expect(KaarbitMotion.shouldRepeatPulse(ctxActive), isTrue);

    state.dispose();
  });
}
