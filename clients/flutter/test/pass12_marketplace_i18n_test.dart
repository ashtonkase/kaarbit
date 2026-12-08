import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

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

Uint8List _makeSyntheticWav() {
  const frames = 2048;
  const dataSize = frames * 2;
  final bytes = Uint8List(44 + dataSize);
  final bd = ByteData.sublistView(bytes);
  bytes.setRange(0, 4, 'RIFF'.codeUnits);
  bd.setUint32(4, 36 + dataSize, Endian.little);
  bytes.setRange(8, 12, 'WAVE'.codeUnits);
  bytes.setRange(12, 16, 'fmt '.codeUnits);
  bd.setUint32(16, 16, Endian.little);
  bd.setUint16(20, 1, Endian.little);
  bd.setUint16(22, 1, Endian.little);
  bd.setUint32(24, 44100, Endian.little);
  bd.setUint32(28, 88200, Endian.little);
  bd.setUint16(32, 2, Endian.little);
  bd.setUint16(34, 16, Endian.little);
  bytes.setRange(36, 40, 'data'.codeUnits);
  bd.setUint32(40, dataSize, Endian.little);
  return bytes;
}

void main() {
  const userUuid = '550e8400-e29b-41d4-a716-446655440120';
  const sellerUuid = '550e8400-e29b-41d4-a716-446655440121';
  const livePackId = '550e8400-e29b-41d4-a716-446655440122';

  testWidgets(
      'Publish Pack Unmount button removes pack via API/WS while keeping store OPEN',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final tempDir = Directory.systemTemp.createTempSync('kaarbit_unmount_test_');
    addTearDown(() {
      if (tempDir.existsSync()) {
        tempDir.deleteSync(recursive: true);
      }
    });
    File('${tempDir.path}${Platform.pathSeparator}demo.wav')
        .writeAsBytesSync(_makeSyntheticWav());

    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: userUuid,
      ApiClient.authTokenKey: userUuid,
      ApiClient.userHandleKey: 'CreatorUnmount',
    });
    final prefs = await SharedPreferences.getInstance();

    final unmountedPaths = <String>[];
    final mockHttp = MockClient((req) async {
      if (req.method == 'POST' && req.url.path == '/packs/publish') {
        final body = jsonDecode(req.body) as Map<String, dynamic>;
        return http.Response(
          jsonEncode(<String, dynamic>{
            'status': 'published',
            'pack_id': body['pack_id'],
            'media_type': body['media_type'],
            'tags': body['tags'],
          }),
          200,
        );
      }
      if (req.method == 'POST' && req.url.path.endsWith('/unmount')) {
        unmountedPaths.add(req.url.path);
        return http.Response(
          jsonEncode(<String, dynamic>{'status': 'unmounted', 'store_open': true}),
          200,
        );
      }
      if (req.url.path == '/api/config/public') {
        return http.Response(jsonEncode(<String, dynamic>{'fx_rate_ngn': 1600}), 200);
      }
      if (req.url.path == '/stores/live' || req.url.path == '/stores/online') {
        return http.Response(jsonEncode(<String, dynamic>{'stores': <dynamic>[]}), 200);
      }
      if (req.url.path == '/stores/discovery') {
        return http.Response(jsonEncode(<String, dynamic>{'items': <dynamic>[]}), 200);
      }
      if (req.url.path == '/library') {
        return http.Response(jsonEncode(<String, dynamic>{'items': <dynamic>[]}), 200);
      }
      if (req.url.path == '/series') {
        return http.Response(jsonEncode(<String, dynamic>{'series': <dynamic>[]}), 200);
      }
      if (req.url.path == '/wallet/balance') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'user_id': userUuid,
            'wallet_balance_cents': 1000,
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
    final state = AppState(
      api: ApiClient(prefs: prefs, httpClient: mockHttp),
      noticeStore: NoticeStore(prefs),
      playback: PlaybackController(backend: _NoopPlaybackBackend()),
      presence: presence,
      localNode: LocalNodeClient(isDesktopNodeSupportedOverride: true),
      prefs: prefs,
    );
    await state.initialize(resolvePlatformDirs: false);
    await state.setStoreOpen(true);
    final mounted = await state.mountPack(
      packId: livePackId,
      folderPath: tempDir.path,
      title: 'Midnight Vinyl Tape',
      artist: 'CreatorUnmount',
      priceCents: 1200,
      mediaType: 'MUSIC',
      tags: const <String>['Afrobeats'],
    );
    state.setTab(NavTab.publishPack);

    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    expect(find.text('STORE OPEN  (Live Presence)'), findsOneWidget);
    expect(find.text('Mounted Packs (1)'), findsOneWidget);
    expect(find.widgetWithText(OutlinedButton, 'Share'), findsOneWidget);
    final unmountFinder = find.byKey(Key('unmount_pack_${mounted.packId}'));
    expect(unmountFinder, findsOneWidget);

    await tester.ensureVisible(unmountFinder);
    await tester.pumpAndSettle();
    await tester.tap(unmountFinder);
    await tester.pumpAndSettle();

    expect(state.isStoreOpen, isTrue);
    expect(state.mountedPacks, isEmpty);
    expect(find.text('STORE OPEN  (Live Presence)'), findsOneWidget);
    expect(find.text('Mounted Packs (0)'), findsOneWidget);
    expect(unmountedPaths, contains('/packs/$livePackId/unmount'));
    expect(
      sock.sentFrames.any(
        (f) => f['type'] == 'unannounce_pack' && f['pack_id'] == livePackId,
      ),
      isTrue,
    );

    state.dispose();
  });

  testWidgets(
      'Live Stores -> Storefront -> Pack Detail navigation and live WS sync update',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: userUuid,
      ApiClient.authTokenKey: userUuid,
      ApiClient.userHandleKey: 'BuyerOne',
    });
    final prefs = await SharedPreferences.getInstance();

    var packMountedOnServer = true;
    final mockHttp = MockClient((req) async {
      final packsPayload = packMountedOnServer
          ? <Map<String, dynamic>>[
              <String, dynamic>{
                'pack_id': livePackId,
                'title': 'Eko Nights Deluxe',
                'artist': 'Studio Eko',
                'media_type': 'MUSIC',
                'price_cents': 1500,
                'file_count': 2,
                'track_names': <String>['01_intro.wav', '02_sunset.wav'],
                'tags': <String>['Afrobeats', 'Electronic'],
                'seeder_online': true,
              },
            ]
          : <Map<String, dynamic>>[];

      if (req.url.path == '/api/config/public') {
        return http.Response(jsonEncode(<String, dynamic>{'fx_rate_ngn': 1600}), 200);
      }
      if (req.url.path == '/stores/live' || req.url.path == '/stores/online') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'stores': <Map<String, dynamic>>[
              <String, dynamic>{
                'store_id': sellerUuid,
                'seller_id': sellerUuid,
                'store_name': 'Studio Eko',
                'online_pack_count': packsPayload.length,
                'peer_status': 'online',
                'reputation_tag': 'Trusted',
                'avg_rating': 4.9,
                'rating_count': 18,
                'verified_sales_count': 42,
                'featured_pack':
                    packsPayload.isNotEmpty ? packsPayload.first : null,
                'packs': packsPayload,
              },
            ],
          }),
          200,
        );
      }
      if (req.url.path == '/stores/discovery') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'shelf': 'TRENDING',
            'available_tags': <String>['Afrobeats'],
            'items': packsPayload
                .map(
                  (pk) => <String, dynamic>{
                    'store_id': sellerUuid,
                    'seller_id': sellerUuid,
                    'store_name': 'Studio Eko',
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
        return http.Response(jsonEncode(<String, dynamic>{'items': <dynamic>[]}), 200);
      }
      if (req.url.path == '/series') {
        return http.Response(jsonEncode(<String, dynamic>{'series': <dynamic>[]}), 200);
      }
      if (req.url.path == '/wallet/balance') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'user_id': userUuid,
            'wallet_balance_cents': 5000,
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
      peerId: userUuid,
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

    // 1. Navigate to Live Stores tab from sidebar
    await tester.tap(find.byKey(const Key('sidebar_live_stores_tile')));
    await tester.pumpAndSettle();

    expect(find.text('LIVE STORES'), findsWidgets);
    expect(find.text('Studio Eko'), findsWidgets);

    // 2. Click live store card -> smooth route into StorefrontScreen
    await tester.tap(find.byKey(const Key('live_store_card_$sellerUuid')));
    await tester.pumpAndSettle();

    expect(find.text('STUDIO EKO'), findsOneWidget);
    expect(
      find.text('Direct from Creator • You Own Your Data'),
      findsOneWidget,
    );
    expect(find.text('Eko Nights Deluxe'), findsOneWidget);

    // 3. Click pack card inside Storefront -> smooth Hero route into PackDetailScreen
    await tester.tap(find.text('Eko Nights Deluxe'));
    await tester.pumpAndSettle();

    expect(find.text('EKO NIGHTS DELUXE'), findsOneWidget);
    expect(find.text('You Own Your Files — Direct from Creator'), findsOneWidget);
    expect(find.text('01_intro.wav'), findsOneWidget);
    expect(find.text('02_sunset.wav'), findsOneWidget);

    // 4. Push live pack_unmounted WS event -> state immediately updates without restart
    packMountedOnServer = false;
    sock.pushInbound(<String, dynamic>{
      'type': 'pack_unmounted',
      'store_id': sellerUuid,
      'seller_id': sellerUuid,
      'pack_id': livePackId,
    });
    await tester.pumpAndSettle();

    expect(state.discoverPacks, isEmpty);
    expect(state.liveStores.single.packs, isEmpty);

    state.dispose();
  });

  testWidgets(
      'Settings Language Selector switches app locale live across languages and persists',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: userUuid,
      ApiClient.authTokenKey: userUuid,
      ApiClient.userHandleKey: 'GlobalListener',
    });
    final prefs = await SharedPreferences.getInstance();

    final mockHttp = MockClient((req) async {
      if (req.url.path == '/api/config/public') {
        return http.Response(jsonEncode(<String, dynamic>{'fx_rate_ngn': 1600}), 200);
      }
      if (req.url.path == '/stores/live' || req.url.path == '/stores/online') {
        return http.Response(jsonEncode(<String, dynamic>{'stores': <dynamic>[]}), 200);
      }
      if (req.url.path == '/stores/discovery') {
        return http.Response(jsonEncode(<String, dynamic>{'items': <dynamic>[]}), 200);
      }
      if (req.url.path == '/library') {
        return http.Response(jsonEncode(<String, dynamic>{'items': <dynamic>[]}), 200);
      }
      if (req.url.path == '/series') {
        return http.Response(jsonEncode(<String, dynamic>{'series': <dynamic>[]}), 200);
      }
      if (req.url.path == '/wallet/balance') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'user_id': userUuid,
            'wallet_balance_cents': 0,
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
    state.setTab(NavTab.settings);

    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    // English default
    expect(find.text('Language & Region'), findsOneWidget);
    expect(find.text('DISCOVER'), findsOneWidget);
    expect(find.text('LIVE STORES'), findsWidgets);

    // Switch to French via the Settings dropdown
    final dropdown = find.byKey(const Key('language_selector_dropdown'));
    await tester.ensureVisible(dropdown);
    await tester.pumpAndSettle();
    await tester.tap(dropdown);
    await tester.pumpAndSettle();
    await tester.tap(find.text('Français (FR)').last);
    await tester.pumpAndSettle();

    expect(state.locale.languageCode, 'fr');
    expect(prefs.getString(AppState.localeCodeKey), 'fr');
    expect(find.text('Langue et région'), findsOneWidget);
    expect(find.text('DÉCOUVRIR'), findsOneWidget);
    expect(find.text('BOUTIQUES EN DIRECT'), findsOneWidget);

    // Switch live to Japanese
    await state.setLocale(const Locale('ja'));
    await tester.pumpAndSettle();

    expect(prefs.getString(AppState.localeCodeKey), 'ja');
    expect(find.text('言語と地域'), findsOneWidget);
    expect(find.text('見つける'), findsOneWidget);
    expect(find.text('ライブストア'), findsOneWidget);

    state.dispose();
  });
}
