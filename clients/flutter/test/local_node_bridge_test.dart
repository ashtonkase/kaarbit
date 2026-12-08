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

http.Client _makeControlPlaneMock(String userUuid) {
  return MockClient((req) async {
    if (req.url.path == '/api/config/public') {
      return http.Response(jsonEncode(<String, dynamic>{'fx_rate_ngn': 1600}), 200);
    }
    if (req.url.path == '/stores/discovery') {
      return http.Response(jsonEncode(<String, dynamic>{'items': <dynamic>[]}), 200);
    }
    if (req.url.path == '/stores/online') {
      return http.Response(jsonEncode(<String, dynamic>{'stores': <dynamic>[]}), 200);
    }
    if (req.url.path == '/library') {
      return http.Response(jsonEncode(<String, dynamic>{'items': <dynamic>[]}), 200);
    }
    if (req.url.path == '/series') {
      return http.Response(jsonEncode(<String, dynamic>{'series': <dynamic>[]}), 200);
    }
    if (req.url.path == '/seller/sales') {
      return http.Response(jsonEncode(<String, dynamic>{'sales': <dynamic>[]}), 200);
    }
    if (req.url.path == '/buyer/invoices') {
      return http.Response(jsonEncode(<String, dynamic>{'invoices': <dynamic>[]}), 200);
    }
    if (req.url.path == '/notifications') {
      return http.Response(
        jsonEncode(<String, dynamic>{'unread_count': 0, 'notifications': <dynamic>[]}),
        200,
      );
    }
    if (req.url.path == '/messages') {
      return http.Response(jsonEncode(<String, dynamic>{'messages': <dynamic>[]}), 200);
    }
    if (req.url.path == '/wallet/balance') {
      return http.Response(
        jsonEncode(<String, dynamic>{
          'user_id': userUuid,
          'wallet_balance_cents': 2500,
          'seller_payable_cents': 1500,
          'relay_earnings_cents': 0,
        }),
        200,
      );
    }
    return http.Response('{}', 200);
  });
}

void main() {
  const userUuid = '550e8400-e29b-41d4-a716-446655440099';
  const nodeToken = 'secret_session_token_abc123';

  test('LocalNodeClient sends auth headers and round-trips all bridge endpoints', () async {
    var storeOpen = false;
    var relayEnabled = false;
    final seenPaths = <String>[];

    final mockNodeHttp = MockClient((req) async {
      expect(req.headers['Authorization'], 'Bearer $nodeToken');
      expect(req.headers['X-Node-Token'], nodeToken);
      seenPaths.add('${req.method} ${req.url.path}');

      if (req.method == 'GET' && req.url.path == '/node/status') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'ok': true,
            'configured': true,
            'peer_id': 'peer_test_12345',
            'store_open': storeOpen,
            'active_connections': 2,
            'relay_enabled': relayEnabled,
            'relay_max_upload_kbps': 4000,
            'relay_max_cache_gb': 10,
            'mounted_packs_count': 1,
            'pull_progress': <String, dynamic>{
              'active': false,
              'pack_id': '',
              'chunks_done': 0,
              'chunks_total': 0,
            },
          }),
          200,
        );
      }
      if (req.method == 'POST' && req.url.path == '/node/store/open') {
        storeOpen = true;
        return http.Response(
          jsonEncode(<String, dynamic>{'ok': true, 'store_open': true}),
          200,
        );
      }
      if (req.method == 'POST' && req.url.path == '/node/store/close') {
        storeOpen = false;
        return http.Response(
          jsonEncode(<String, dynamic>{'ok': true, 'store_open': false}),
          200,
        );
      }
      if (req.method == 'POST' && req.url.path == '/node/packs/mount') {
        final body = jsonDecode(req.body) as Map<String, dynamic>;
        return http.Response(
          jsonEncode(<String, dynamic>{
            'ok': true,
            'mounted_packs_count': 1,
            'mounted_pack': <String, dynamic>{
              'pack_id': body['pack_id'],
              'trailer_pack_id': 'tr_123',
            },
          }),
          200,
        );
      }
      if (req.method == 'POST' && req.url.path == '/node/packs/download') {
        final body = jsonDecode(req.body) as Map<String, dynamic>;
        return http.Response(
          jsonEncode(<String, dynamic>{
            'ok': true,
            'pull_progress': <String, dynamic>{
              'active': true,
              'pack_id': body['pack_id'],
              'chunks_done': 1,
              'chunks_total': 10,
              'speed_kbps': 512.0,
              'status_message': 'Pulling chunk 1/10',
            },
          }),
          200,
        );
      }
      if (req.method == 'POST' && req.url.path == '/node/relay/toggle') {
        final body = jsonDecode(req.body) as Map<String, dynamic>;
        relayEnabled = body['enabled'] == true;
        return http.Response(
          jsonEncode(<String, dynamic>{'ok': true, 'relay_enabled': relayEnabled}),
          200,
        );
      }
      if (req.method == 'POST' && req.url.path == '/node/watermark/verify') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'checked': true,
            'verified': true,
            'file_path': 'C:/music/track.wav',
            'receipt_id': '550e8400-e29b-41d4-a716-446655440001',
            'detail': 'Verified 128-bit ReceiptID watermark',
          }),
          200,
        );
      }
      return http.Response('{}', 200);
    });

    final client = LocalNodeClient(
      httpClient: mockNodeHttp,
      isDesktopNodeSupportedOverride: true,
      baseUrl: 'http://127.0.0.1:18080',
      authToken: nodeToken,
    );

    final status0 = await client.fetchStatus();
    expect(status0.peerId, 'peer_test_12345');
    expect(status0.activeConnections, 2);

    final opened = await client.openStore();
    expect(opened.storeOpen, isTrue);

    final mounted = await client.mountPack(
      packId: '550e8400-e29b-41d4-a716-446655440055',
      folderPath: 'D:/packs/demo',
      title: 'Demo Pack',
      artist: 'Artist',
      priceCents: 999,
      mediaType: 'MUSIC',
      tags: const <String>['Electronic'],
    );
    expect(mounted['mounted_packs_count'], 1);

    final pull = await client.startDownload(
      packId: '550e8400-e29b-41d4-a716-446655440055',
      packTitle: 'Demo Pack',
    );
    expect(pull.active, isTrue);
    expect(pull.chunksDone, 1);
    expect(pull.chunksTotal, 10);

    final relayStatus = await client.toggleRelay(
      enabled: true,
      maxUploadKbps: 4000,
      maxCacheGb: 10,
    );
    expect(relayStatus.relayEnabled, isTrue);

    final wm = await client.verifyWatermark('C:/music/track.wav');
    expect(wm.verified, isTrue);
    expect(wm.receiptId, '550e8400-e29b-41d4-a716-446655440001');

    final closed = await client.closeStore();
    expect(closed.storeOpen, isFalse);

    expect(
      seenPaths,
      containsAll(<String>[
        'GET /node/status',
        'POST /node/store/open',
        'POST /node/packs/mount',
        'POST /node/packs/download',
        'POST /node/relay/toggle',
        'POST /node/watermark/verify',
        'POST /node/store/close',
      ]),
    );
  });

  testWidgets('LibraryScreen displays live P2P download progress and completion',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: userUuid,
      ApiClient.authTokenKey: userUuid,
      ApiClient.userHandleKey: 'BuyerBeta',
    });
    final prefs = await SharedPreferences.getInstance();

    var pollCount = 0;
    final mockNodeHttp = MockClient((req) async {
      if (req.url.path == '/node/configure' || req.url.path == '/node/status') {
        final done = pollCount >= 1;
        return http.Response(
          jsonEncode(<String, dynamic>{
            'ok': true,
            'configured': true,
            'peer_id': 'peer_buyer',
            'pull_progress': <String, dynamic>{
              'active': !done && pollCount > 0,
              'pack_id': 'pack_p2p_1',
              'chunks_done': done ? 16 : 8,
              'chunks_total': 16,
              'speed_kbps': 1024.0,
              'status_message': done
                  ? 'Completed: track01.wav'
                  : 'Pulling chunk 8/16',
              'succeeded': done,
              'failed': false,
            },
          }),
          200,
        );
      }
      if (req.url.path == '/node/packs/download') {
        pollCount++;
        return http.Response(
          jsonEncode(<String, dynamic>{
            'ok': true,
            'pull_progress': <String, dynamic>{
              'active': true,
              'pack_id': 'pack_p2p_1',
              'chunks_done': 4,
              'chunks_total': 16,
              'speed_kbps': 768.0,
              'status_message': 'Pulling chunk 4/16',
            },
          }),
          200,
        );
      }
      return http.Response('{}', 200);
    });

    final localNode = LocalNodeClient(
      httpClient: mockNodeHttp,
      wsConnector: (_) => Future<Never>.error('skip ws in widget test'),
      isDesktopNodeSupportedOverride: true,
      baseUrl: 'http://127.0.0.1:18080',
      authToken: nodeToken,
    );

    final state = AppState(
      api: ApiClient(prefs: prefs, httpClient: _makeControlPlaneMock(userUuid)),
      noticeStore: NoticeStore(prefs),
      playback: PlaybackController(backend: _NoopPlaybackBackend()),
      localNode: localNode,
      prefs: prefs,
    );
    await state.initialize(resolvePlatformDirs: false);
    state.setTab(NavTab.library);

    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    await state.startPackDownload(
      packId: 'pack_p2p_1',
      packTitle: 'Neon Horizons',
    );
    await tester.pump();

    expect(find.byKey(const Key('direct_transfer_banner')), findsOneWidget);
    expect(find.textContaining('Direct Download: Neon Horizons'), findsOneWidget);
    expect(find.textContaining('4/16 chunks'), findsOneWidget);

    await tester.pump(const Duration(milliseconds: 300));
    await tester.pumpAndSettle();

    expect(find.textContaining('Download Complete: Neon Horizons'), findsOneWidget);
    expect(find.textContaining('16/16 chunks'), findsOneWidget);
  });

  testWidgets(
      'Android graceful mode disables Desktop-only seeding/relay controls with banner',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: userUuid,
      ApiClient.authTokenKey: userUuid,
      ApiClient.userHandleKey: 'AndroidUser',
    });
    final prefs = await SharedPreferences.getInstance();

    final localNode = LocalNodeClient(
      isDesktopNodeSupportedOverride: false,
    );

    final state = AppState(
      api: ApiClient(prefs: prefs, httpClient: _makeControlPlaneMock(userUuid)),
      noticeStore: NoticeStore(prefs),
      playback: PlaybackController(backend: _NoopPlaybackBackend()),
      localNode: localNode,
      prefs: prefs,
    );
    await state.initialize(resolvePlatformDirs: false);

    // 1. Publish Pack screen shows Desktop-only banner and disables controls
    state.setTab(NavTab.publishPack);
    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    expect(find.byKey(const Key('publish_desktop_only_banner')), findsOneWidget);
    final openStoreBtn = tester.widget<ElevatedButton>(
      find.byKey(const Key('toggle_store_open_btn')),
    );
    expect(openStoreBtn.onPressed, isNull);
    final mountBtn = tester.widget<ElevatedButton>(
      find.byKey(const Key('mount_pack_btn')),
    );
    expect(mountBtn.onPressed, isNull);

    // 2. Relay screen shows Desktop-only banner and disables Apply button
    state.setTab(NavTab.relay);
    await tester.pumpAndSettle();

    expect(find.byKey(const Key('relay_desktop_only_banner')), findsOneWidget);
    final applyRelayBtn = tester.widget<ElevatedButton>(
      find.byKey(const Key('apply_relay_settings_btn')),
    );
    expect(applyRelayBtn.onPressed, isNull);

    // 3. Discover & Series remain functional
    state.setTab(NavTab.discover);
    await tester.pumpAndSettle();
    expect(find.text('DISCOVER'), findsWidgets);
  });
}
