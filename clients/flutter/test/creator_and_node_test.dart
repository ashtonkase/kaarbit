import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:kaarbit_app/main.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/services/watermark_verifier.dart';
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

class _RecordingPresenceSocket implements PresenceSocket {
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

  @override
  Future<void> close() async {
    _closed = true;
    await _ctrl.close();
  }
}

Uint8List _makeSyntheticPcm16Wav({int frames = 4096, int channels = 1}) {
  final dataSize = frames * channels * 2;
  final totalSize = 44 + dataSize;
  final bytes = Uint8List(totalSize);
  final bd = ByteData.sublistView(bytes);

  bytes.setRange(0, 4, 'RIFF'.codeUnits);
  bd.setUint32(4, totalSize - 8, Endian.little);
  bytes.setRange(8, 12, 'WAVE'.codeUnits);
  bytes.setRange(12, 16, 'fmt '.codeUnits);
  bd.setUint32(16, 16, Endian.little);
  bd.setUint16(20, 1, Endian.little); // PCM
  bd.setUint16(22, channels, Endian.little);
  bd.setUint32(24, 44100, Endian.little);
  bd.setUint32(28, 44100 * channels * 2, Endian.little);
  bd.setUint16(32, channels * 2, Endian.little);
  bd.setUint16(34, 16, Endian.little);
  bytes.setRange(36, 40, 'data'.codeUnits);
  bd.setUint32(40, dataSize, Endian.little);

  return bytes;
}

void main() {
  const userUuid = '550e8400-e29b-41d4-a716-446655440010';

  testWidgets(
      'OPEN STORE / CLOSE STORE and Mount Pack bind to /ws and POST /packs/publish',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final tempDir = Directory.systemTemp.createTempSync('kaarbit_mount_test_');
    addTearDown(() {
      if (tempDir.existsSync()) {
        tempDir.deleteSync(recursive: true);
      }
    });
    final wavFile = File('${tempDir.path}${Platform.pathSeparator}track01.wav');
    wavFile.writeAsBytesSync(_makeSyntheticPcm16Wav());

    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: userUuid,
      ApiClient.authTokenKey: userUuid,
      ApiClient.userHandleKey: 'CreatorAlpha',
    });
    final prefs = await SharedPreferences.getInstance();

    final publishRequests = <Map<String, dynamic>>[];
    final mockHttp = MockClient((req) async {
      if (req.method == 'POST' && req.url.path == '/packs/publish') {
        final body = jsonDecode(req.body) as Map<String, dynamic>;
        publishRequests.add(body);
        return http.Response(
          jsonEncode(<String, dynamic>{
            'status': 'published',
            'pack_id': body['pack_id'],
            'media_type': body['media_type'],
            'is_trailer': false,
            'trailer_pack_id': body['trailer_pack_id'],
            'tags': body['tags'],
            'series_id': body['series_id'],
            'episode_number': body['episode_number'],
            'notifications_sent': 0,
          }),
          200,
        );
      }
      if (req.url.path == '/api/config/public') {
        return http.Response(jsonEncode(<String, dynamic>{'fx_rate_ngn': 1600}), 200);
      }
      if (req.url.path == '/stores/discovery') {
        return http.Response(jsonEncode(<String, dynamic>{'items': <dynamic>[]}), 200);
      }
      if (req.url.path == '/stores/online') {
        return http.Response(jsonEncode(<String, dynamic>{'stores': <dynamic>[]}), 200);
      }
      if (req.url.path == '/packs') {
        return http.Response(jsonEncode(<String, dynamic>{'packs': <dynamic>[]}), 200);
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
            'wallet_balance_cents': 1200,
            'seller_payable_cents': 3400,
            'relay_earnings_cents': 150,
          }),
          200,
        );
      }
      return http.Response('{}', 200);
    });

    final recordedSockets = <_RecordingPresenceSocket>[];
    String? connectedWsUrl;
    final presence = PresenceClient(
      connector: (wsUrl, {headers}) async {
        connectedWsUrl = wsUrl;
        final sock = _RecordingPresenceSocket();
        recordedSockets.add(sock);
        return sock;
      },
    );

    final state = AppState(
      api: ApiClient(prefs: prefs, httpClient: mockHttp),
      noticeStore: NoticeStore(prefs),
      playback: PlaybackController(backend: _NoopPlaybackBackend()),
      presence: presence,
      prefs: prefs,
    );
    await state.initialize(resolvePlatformDirs: false);
    state.setTab(NavTab.publishPack);

    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    // Verify Store Banner initial state + Creator Payable from API
    expect(find.text('STORE CLOSED'), findsOneWidget);
    expect(find.text('Creator Payable: \$34.00'), findsOneWidget);
    expect(find.byKey(const Key('toggle_store_open_btn')), findsOneWidget);
    expect(find.byKey(const Key('mount_pack_btn')), findsOneWidget);

    // 1. Click OPEN STORE -> connects ws://127.0.0.1:8080/ws, sends register + heartbeat
    await tester.tap(find.byKey(const Key('toggle_store_open_btn')));
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 200));

    expect(connectedWsUrl, 'ws://127.0.0.1:8080/ws');
    expect(state.isStoreOpen, isTrue);
    expect(find.text('STORE OPEN  (Live Presence)'), findsOneWidget);
    expect(find.text('CLOSE STORE'), findsOneWidget);
    expect(find.text('CreatorAlpha [LIVE]'), findsOneWidget);

    final sock = recordedSockets.last;
    expect(sock.sentFrames.any((f) => f['type'] == 'register' && f['peer_id'] == userUuid), isTrue);
    expect(
      sock.sentFrames.any(
        (f) => f['type'] == 'heartbeat' && f['store_id'] == userUuid && f['seller_id'] == userUuid,
      ),
      isTrue,
    );

    // 2. Fill Publish Pack form & tap Mount Pack -> POST /packs/publish + WS announce_pack
    await tester.enterText(find.byKey(const Key('publish_folder_input')), tempDir.path);
    await tester.testTextInput.receiveAction(TextInputAction.done);
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 100));

    await tester.enterText(find.byKey(const Key('publish_title_input')), 'Lagos Synth Tape');
    await tester.enterText(find.byKey(const Key('publish_price_input')), '14.50');
    await tester.pumpAndSettle();

    // Select a required tag chip ('Afrobeats')
    final tagFinder = find.byKey(const Key('publish_tag_Afrobeats'));
    await tester.ensureVisible(tagFinder);
    await tester.pumpAndSettle();
    await tester.tap(tagFinder);
    await tester.pumpAndSettle();

    final mountFinder = find.byKey(const Key('mount_pack_btn'));
    await tester.ensureVisible(mountFinder);
    await tester.pumpAndSettle();
    await tester.tap(mountFinder);
    await tester.pumpAndSettle();

    expect(publishRequests, hasLength(1));
    expect(publishRequests.first['seller_id'], userUuid);
    expect(publishRequests.first['title'], 'Lagos Synth Tape');
    expect(publishRequests.first['price_cents'], 1450);
    expect(publishRequests.first['media_type'], 'MUSIC');
    expect(publishRequests.first['tags'], <String>['Afrobeats']);

    // Verify WS announced the mounted pack while store is open
    expect(
      sock.sentFrames.any(
        (f) => f['type'] == 'announce_pack' && f['title'] == 'Lagos Synth Tape' && f['is_trailer'] == false,
      ),
      isTrue,
    );

    // Mounted Packs table shows the real pack + Share button (plus Share column header)
    expect(find.text('Mounted Packs (1)'), findsOneWidget);
    expect(find.text('Lagos Synth Tape'), findsWidgets);
    expect(find.widgetWithText(OutlinedButton, 'Share'), findsOneWidget);

    // 3. Click CLOSE STORE -> sends WS store_close
    await tester.ensureVisible(find.byKey(const Key('toggle_store_open_btn')));
    await tester.pump();
    await tester.tap(find.byKey(const Key('toggle_store_open_btn')));
    await tester.pumpAndSettle();

    expect(state.isStoreOpen, isFalse);
    expect(find.text('STORE CLOSED'), findsOneWidget);
    expect(
      sock.sentFrames.any((f) => f['type'] == 'store_close' && f['store_id'] == userUuid),
      isTrue,
    );

    state.dispose();
  });

  test('WatermarkVerifier embeds and extracts 128-bit ReceiptID UUID accurately', () {
    const receiptUuid = '550e8400-e29b-41d4-a716-446655440099';
    final cleanWav = _makeSyntheticPcm16Wav(frames: 4096, channels: 2);

    final unwatermarked = WatermarkVerifier.verifyBytes(cleanWav);
    expect(unwatermarked.checked, isTrue);
    expect(unwatermarked.verified, isFalse);

    final watermarked = WatermarkVerifier.embedWavWatermarkBytes(cleanWav, receiptUuid);
    final verified = WatermarkVerifier.verifyBytes(watermarked);
    expect(verified.checked, isTrue);
    expect(verified.verified, isTrue);
    expect(verified.receiptId, receiptUuid);
  });

  test('ApiClient Creator/Ledger/Report/Paddle endpoints match server/src/router.cpp', () async {
    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: userUuid,
      ApiClient.userHandleKey: 'CreatorAlpha',
    });
    final prefs = await SharedPreferences.getInstance();

    final seen = <String>[];
    final client = MockClient((req) async {
      seen.add('${req.method} ${req.url.path}');
      switch ('${req.method} ${req.url.path}') {
        case 'POST /packs/publish':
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
        case 'POST /series':
          final body = jsonDecode(req.body) as Map<String, dynamic>;
          return http.Response(
            jsonEncode(<String, dynamic>{
              'status': 'created',
              'series': <String, dynamic>{
                'id': '550e8400-e29b-41d4-a716-446655440077',
                'creator_id': body['creator_id'],
                'title': body['title'],
                'media_type': body['media_type'],
              },
            }),
            200,
          );
        case 'GET /seller/sales':
          expect(req.url.queryParameters['seller_id'], userUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'seller_id': userUuid,
              'total_gross_cents': 2000,
              'total_seller_payable_cents': 1700,
              'sales': <dynamic>[],
            }),
            200,
          );
        case 'GET /buyer/invoices':
          expect(req.url.queryParameters['buyer_id'], userUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'buyer_id': userUuid,
              'total_spent_cents': 1500,
              'invoices': <dynamic>[],
            }),
            200,
          );
        case 'POST /reports':
          return http.Response(
            jsonEncode(<String, dynamic>{'status': 'submitted', 'report_id': 'rep-1'}),
            200,
          );
        case 'POST /webhook/paddle':
          expect(req.headers['Paddle-Signature'], startsWith('ts='));
          expect(req.headers['Paddle-Signature'], contains(';h1='));
          return http.Response(
            jsonEncode(<String, dynamic>{'status': 'credited', 'balance_cents': 2000}),
            200,
          );
        default:
          return http.Response('{}', 404);
      }
    });

    final api = ApiClient(prefs: prefs, httpClient: client);

    final pub = await api.publishPack(
      packId: '550e8400-e29b-41d4-a716-446655440055',
      title: 'Test Pack',
      artist: 'CreatorAlpha',
      mediaType: 'MUSIC',
      priceCents: 1000,
      tags: const <String>['Afrobeats'],
    );
    expect(pub.status, 'published');

    final ser = await api.createSeries(title: 'Sessions', mediaType: 'MUSIC');
    expect(ser.title, 'Sessions');

    final sales = await api.fetchSellerSales();
    expect(sales.totalSellerPayableCents, 1700);

    final invoices = await api.fetchBuyerInvoices();
    expect(invoices.totalSpentCents, 1500);

    final repId = await api.submitAbuseReport(
      targetUserId: '550e8400-e29b-41d4-a716-446655440022',
      packId: '550e8400-e29b-41d4-a716-446655440055',
      receiptId: '550e8400-e29b-41d4-a716-446655440033',
      category: 'Fraud / Scam',
      details: 'Test report',
    );
    expect(repId, 'rep-1');

    final bal = await api.simulatePaddleTopup(
      webhookSecret: 'dev_paddle_webhook_secret',
      amountCents: 2000,
    );
    expect(bal, 2000);

    expect(seen, <String>[
      'POST /packs/publish',
      'POST /series',
      'GET /seller/sales',
      'GET /buyer/invoices',
      'POST /reports',
      'POST /webhook/paddle',
    ]);
  });
}
