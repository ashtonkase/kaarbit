import 'dart:async';
import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:kaarbit_app/main.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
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

class _FakePresenceSocket implements PresenceSocket {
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

Future<AppState> _buildTestAppState({
  bool emptyBackend = false,
  bool offlineDbHasStalePacks = false,
  bool onlineStoreWithZeroMatches = false,
}) async {
  SharedPreferences.setMockInitialValues(<String, Object>{
    ApiClient.userIdKey: '00000000-0000-4000-8000-000000000001',
    ApiClient.authTokenKey: 'test-token',
    ApiClient.userHandleKey: 'Tester',
  });
  final prefs = await SharedPreferences.getInstance();
  final mockHttp = MockClient((req) async {
    final path = req.url.path;
    if (path == '/api/config/public') {
      return http.Response(
        jsonEncode(<String, dynamic>{'fx_rate_ngn': 1600}),
        200,
      );
    }
    if (path == '/stores/discovery') {
      final hasItems = !emptyBackend && !onlineStoreWithZeroMatches;
      return http.Response(
        jsonEncode(<String, dynamic>{
          'shelf': 'TRENDING',
          'available_tags': hasItems ? <String>['Afrobeats'] : <String>[],
          'items': !hasItems
              ? <dynamic>[]
              : <Map<String, dynamic>>[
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
                      'seeder_online': true,
                    },
                  },
                ],
        }),
        200,
      );
    }
    if (path == '/packs') {
      return http.Response(
        jsonEncode(<String, dynamic>{
          'packs': offlineDbHasStalePacks
              ? <Map<String, dynamic>>[
                  <String, dynamic>{
                    'pack_id': 'ctest-offline-pack-1',
                    'seller_id': 'ctest-seller',
                    'title': 'CTest Stale Offline Pack',
                    'artist': 'Offline Bot',
                    'media_type': 'MUSIC',
                    'price_cents': 500,
                    'is_owned': false,
                    'seeder_online': false,
                  },
                ]
              : <dynamic>[],
        }),
        200,
      );
    }
    if (path == '/stores/online') {
      final hasOnlineStore = !emptyBackend || onlineStoreWithZeroMatches;
      return http.Response(
        jsonEncode(<String, dynamic>{
          'stores': hasOnlineStore
              ? <Map<String, dynamic>>[
                  <String, dynamic>{
                    'store_id': 'st1',
                    'seller_id': 's1',
                    'store_name': 'Kaarbit Store',
                    'packs': <Map<String, dynamic>>[
                      <String, dynamic>{
                        'pack_id': 'p1',
                        'title': 'Neon Lagos',
                        'artist': 'Artist One',
                        'media_type': 'MUSIC',
                        'price_cents': 1000,
                        'is_owned': false,
                        'seeder_online': true,
                      },
                    ],
                  },
                ]
              : <dynamic>[],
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
      final seriesPayload = <Map<String, dynamic>>[];
      if (offlineDbHasStalePacks) {
        seriesPayload.add(<String, dynamic>{
          'id': 'ctest-offline-series-1',
          'creator_id': 'ctest-offline-creator',
          'title': 'Neon Midnight Chronicles offline',
          'media_type': 'MUSIC',
          'episode_count': 1,
          'follower_count': 2,
          'is_following': false,
        });
      }
      if (!emptyBackend && !onlineStoreWithZeroMatches) {
        seriesPayload.add(<String, dynamic>{
          'id': 'online-series-1',
          'creator_id': 's1',
          'title': 'Lagos Live Sessions',
          'media_type': 'MUSIC',
          'episode_count': 2,
          'follower_count': 5,
          'is_following': false,
        });
      }
      return http.Response(
        jsonEncode(<String, dynamic>{'series': seriesPayload}),
        200,
      );
    }
    if (path == '/seller/sales') {
      return http.Response(
        jsonEncode(<String, dynamic>{
          'seller_id': '00000000-0000-4000-8000-000000000001',
          'total_gross_cents': 0,
          'total_seller_payable_cents': 0,
          'sales': <dynamic>[],
        }),
        200,
      );
    }
    if (path == '/buyer/invoices') {
      return http.Response(
        jsonEncode(<String, dynamic>{
          'buyer_id': '00000000-0000-4000-8000-000000000001',
          'total_spent_cents': 0,
          'invoices': <dynamic>[],
        }),
        200,
      );
    }
    if (path == '/notifications') {
      return http.Response(
        jsonEncode(<String, dynamic>{
          'unread_count': emptyBackend ? 0 : 1,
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
          'wallet_balance_cents': emptyBackend ? 0 : 5000,
          'seller_payable_cents': 0,
          'relay_earnings_cents': 0,
        }),
        200,
      );
    }
    return http.Response('{}', 200);
  });

  final api = ApiClient(prefs: prefs, httpClient: mockHttp);
  final presence = PresenceClient(
    connector: (_, {headers}) async => _FakePresenceSocket(),
  );
  final state = AppState(
    api: api,
    noticeStore: NoticeStore(prefs),
    playback: PlaybackController(backend: _NoopPlaybackBackend()),
    presence: presence,
    prefs: prefs,
  );
  await state.initialize(resolvePlatformDirs: false);
  return state;
}

void main() {
  testWidgets(
      'Desktop viewport (1280x800) renders exact 1:1 sidebar, top bar, and player',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 800);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final state = await _buildTestAppState();
    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    expect(find.text('KAARBIT'), findsNothing);
    final bunnyImages = tester.widgetList<Image>(find.byType(Image)).toList();
    expect(bunnyImages, isNotEmpty);
    expect(
      bunnyImages.any((img) => (img.width ?? 0) >= 88 && (img.height ?? 0) >= 88),
      isTrue,
    );
    expect(find.text('MAIN'), findsOneWidget);
    expect(find.text('CREATOR'), findsOneWidget);
    expect(find.text('NODE'), findsOneWidget);
    expect(find.text('PUBLISH PACK'), findsOneWidget);
    expect(find.text('MANAGE SERIES'), findsOneWidget);
    expect(find.text('PAYOUTS'), findsOneWidget);
    expect(find.text('RELAY MODE'), findsOneWidget);
    expect(find.text('WATERMARK CHECK'), findsOneWidget);
    expect(find.text('WALLET BALANCE'), findsOneWidget);
    expect(find.text('\$50.00'), findsOneWidget);
    expect(find.text('Copy ID'), findsOneWidget);
    expect(find.text('Settings & Wallet'), findsOneWidget);

    expect(find.text('Copy'), findsOneWidget);
    expect(find.text('Edit'), findsOneWidget);
    expect(find.text('Queue'), findsOneWidget);
    expect(find.text('Neon Lagos'), findsWidgets);
    expect(tester.takeException(), isNull);
  });

  testWidgets('All 9 sidebar routes render cleanly with zero fake data on empty backend',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 800);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final state = await _buildTestAppState(
      emptyBackend: true,
      offlineDbHasStalePacks: true,
    );
    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    // 1. Discover empty state (no fabricated packs, offline DB CTest rows hidden)
    expect(find.text('\$0.00'), findsOneWidget);
    expect(find.text('CTest Stale Offline Pack'), findsNothing);
    expect(
      find.text(
        'No stores are currently online. Open Publish Pack on another node to publish.',
      ),
      findsOneWidget,
    );

    // 2. Series empty state (offline creator series hidden, 0 badge hidden)
    expect(state.seriesList, isEmpty);
    expect(find.text('Neon Midnight Chronicles offline'), findsNothing);
    state.setTab(NavTab.series);
    await tester.pumpAndSettle();
    expect(find.text('Creator Series & Episodic Drops'), findsOneWidget);
    expect(find.text('Neon Midnight Chronicles offline'), findsNothing);
    expect(find.text('No active series right now.'), findsOneWidget);

    // 3. My Library empty state
    state.setTab(NavTab.library);
    await tester.pumpAndSettle();
    expect(find.text('MY\nLIBRARY'), findsOneWidget);
    expect(find.text('Open Downloads'), findsOneWidget);
    expect(find.text('Scan'), findsOneWidget);

    // 4. Publish Pack
    state.setTab(NavTab.publishPack);
    await tester.pumpAndSettle();
    expect(find.text('STORE CLOSED'), findsOneWidget);
    expect(find.text('OPEN STORE'), findsOneWidget);
    expect(find.text('Mount Pack'), findsOneWidget);
    expect(find.text('No packs mounted yet.'), findsOneWidget);

    // 5. Manage Series
    state.setTab(NavTab.manageSeries);
    await tester.pumpAndSettle();
    expect(find.text('Create New Series'), findsOneWidget);
    expect(find.text('You have not created any series yet.'), findsOneWidget);

    // 6. Payouts
    state.setTab(NavTab.payouts);
    await tester.pumpAndSettle();
    expect(find.text('Sales & Invoices Ledger'), findsOneWidget);
    expect(
      find.text('No sales recorded for this User ID yet.'),
      findsOneWidget,
    );
    expect(
      find.text('No purchases recorded for this User ID yet.'),
      findsOneWidget,
    );

    // 7. Relay Mode
    state.setTab(NavTab.relay);
    await tester.pumpAndSettle();
    expect(find.text('Opt-In Relay Mode (Retention Engine)'), findsOneWidget);
    expect(find.text('DISABLED'), findsOneWidget);

    // 8. Watermark Check
    state.setTab(NavTab.watermarkCheck);
    await tester.pumpAndSettle();
    expect(find.text('Watermark Provenance Inspector'), findsOneWidget);
    expect(find.text('Verify Watermark'), findsOneWidget);

    // 9. Settings & Wallet
    state.setTab(NavTab.settings);
    await tester.pumpAndSettle();
    expect(find.text('Profile & Node Configuration'), findsOneWidget);
    expect(find.text('Pay with Paystack'), findsOneWidget);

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
    expect(find.text('Series'), findsWidgets);
    expect(find.text('My Library'), findsOneWidget);
    expect(find.text('Settings'), findsOneWidget);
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

    expect(find.text('Neon Lagos'), findsWidgets);
    expect(tester.takeException(), isNull);
  });

  testWidgets(
      'Discover shows filter-mismatch state when a store is online but no packs match',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 800);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final state = await _buildTestAppState(onlineStoreWithZeroMatches: true);
    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    expect(state.onlineStores, isNotEmpty);
    expect(state.discoverPacks, isEmpty);
    expect(
      find.text(
        'No packs match the active discovery shelf, tag filters, or search query.',
      ),
      findsOneWidget,
    );
    expect(tester.takeException(), isNull);
  });

  testWidgets(
      'Dark Gray + Warm Mayonnaise theme and borderless filter chips render cleanly',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 800);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final theme = KaarbitTheme.dark();
    expect(theme.scaffoldBackgroundColor, const Color(0xFF0E1012));
    expect(theme.colorScheme.surface, const Color(0xFF141619));
    expect(theme.cardColor, const Color(0xFF1B1E23));
    expect(theme.colorScheme.primary, const Color(0xFFF4EEDB));
    expect(KaarbitTheme.elevated, const Color(0xFF262A31));
    expect(KaarbitTheme.textPrimary, const Color(0xFFF4EEDB));
    expect(KaarbitTheme.textMuted, const Color(0xFFB8B2A2));
    expect(KaarbitTheme.chipUnselected, const Color(0xFF1B1E23));
    expect(KaarbitTheme.chipSelected, const Color(0xFFF4EEDB));

    final state = await _buildTestAppState(emptyBackend: true);
    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    final filterChips = tester.widgetList<FilterChip>(find.byType(FilterChip));
    expect(filterChips, isNotEmpty);
    for (final chip in filterChips) {
      expect(chip.showCheckmark, isFalse);
      expect(chip.backgroundColor, const Color(0xFF1B1E23));
      expect(chip.selectedColor, const Color(0xFFF4EEDB));
      if (!chip.selected) {
        expect(chip.side, BorderSide.none);
      }
    }
    expect(tester.takeException(), isNull);
  });

  testWidgets(
      'Series tab shows only online creator series and updates sidebar count badge',
      (tester) async {
    tester.view.physicalSize = const Size(1280, 800);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);

    final state = await _buildTestAppState(
      emptyBackend: false,
      offlineDbHasStalePacks: true,
    );
    await tester.pumpWidget(KaarbitApp(appState: state));
    await tester.pumpAndSettle();

    // Only the online store's series ('s1') is visible; offline CTest series is hidden.
    expect(state.seriesList.length, 1);
    expect(state.seriesList.single.title, 'Lagos Live Sessions');
    expect(find.text('Neon Midnight Chronicles offline'), findsNothing);

    state.setTab(NavTab.series);
    await tester.pumpAndSettle();

    expect(find.text('Lagos Live Sessions'), findsOneWidget);
    expect(find.text('Neon Midnight Chronicles offline'), findsNothing);
    expect(find.text('No active series right now.'), findsNothing);
    expect(tester.takeException(), isNull);
  });
}
