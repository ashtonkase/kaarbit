import 'dart:async';
import 'dart:convert';

import 'package:material_ui/material_ui.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:kaarbit_app/main.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/state/app_state.dart';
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

Future<AppState> _buildTestAppState() async {
  SharedPreferences.setMockInitialValues(<String, Object>{
    ApiClient.userIdKey: '00000000-0000-4000-8000-000000000001',
    ApiClient.authTokenKey: 'test-token',
    ApiClient.userHandleKey: 'Tester',
  });
  final prefs = await SharedPreferences.getInstance();
  final mockHttp = MockClient((req) async {
    final path = req.url.path;
    if (path == '/api/config/public') {
      return http.Response(jsonEncode(<String, dynamic>{'fx_rate_ngn': 1600}), 200);
    }
    if (path == '/stores/discovery') {
      return http.Response(
        jsonEncode(<String, dynamic>{
          'shelf': 'TRENDING',
          'available_tags': <String>['afrobeats'],
          'items': <Map<String, dynamic>>[
            <String, dynamic>{
              'store_id': 'st1',
              'seller_id': 's1',
              'store_name': 'Kaarbit Store',
              'pack': <String, dynamic>{
                'pack_id': 'p1',
                'title': 'Neon Lagos',
                'artist': 'Artist One',
                'media_type': 'MUSIC',
                'price_cents': 1000,
                'is_owned': false,
              },
            },
          ],
        }),
        200,
      );
    }
    if (path == '/library') {
      return http.Response(
        jsonEncode(<String, dynamic>{'items': <dynamic>[]}),
        200,
      );
    }
    if (path == '/series') {
      return http.Response(
        jsonEncode(<String, dynamic>{'series': <dynamic>[]}),
        200,
      );
    }
    if (path == '/notifications') {
      return http.Response(
        jsonEncode(<String, dynamic>{
          'unread_count': 1,
          'notifications': <dynamic>[],
        }),
        200,
      );
    }
    if (path == '/messages') {
      return http.Response(
        jsonEncode(<String, dynamic>{'messages': <dynamic>[]}),
        200,
      );
    }
    if (path == '/wallet/balance') {
      return http.Response(
        jsonEncode(<String, dynamic>{
          'user_id': '00000000-0000-4000-8000-000000000001',
          'wallet_balance_cents': 5000,
          'seller_payable_cents': 0,
          'relay_earnings_cents': 0,
        }),
        200,
      );
    }
    return http.Response('{}', 200);
  });

  final api = ApiClient(prefs: prefs, httpClient: mockHttp);
  final state = AppState(
    api: api,
    noticeStore: NoticeStore(prefs),
    playback: PlaybackController(backend: _NoopPlaybackBackend()),
  );
  await state.initialize();
  return state;
}

void main() {
  testWidgets('Desktop viewport (1280x800) renders sidebar, top bar, and player',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 800);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final state = await _buildTestAppState();
    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    expect(find.text('KAARBIT'), findsOneWidget);
    expect(find.text('Copy'), findsOneWidget);
    expect(find.text('Edit'), findsOneWidget);
    expect(find.text('Neon Lagos'), findsOneWidget);
    expect(tester.takeException(), isNull);
  });

  testWidgets('Mobile viewport (390x844) renders bottom NavigationBar and mini-player',
      (tester) async {
    tester.view.physicalSize = const Size(390, 844);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final state = await _buildTestAppState();
    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    expect(find.byType(NavigationBar), findsOneWidget);
    expect(find.text('Discover'), findsOneWidget);
    expect(find.text('Series'), findsNWidgets(2)); // nav destination + filter chip
    expect(find.text('Library'), findsOneWidget);
    expect(find.text('Account'), findsOneWidget);
    expect(tester.takeException(), isNull);
  });

  testWidgets('Ultrawide viewport (2560x1080) renders without overflow',
      (tester) async {
    tester.view.physicalSize = const Size(2560, 1080);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final state = await _buildTestAppState();
    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    expect(find.text('Neon Lagos'), findsOneWidget);
    expect(tester.takeException(), isNull);
  });
}
