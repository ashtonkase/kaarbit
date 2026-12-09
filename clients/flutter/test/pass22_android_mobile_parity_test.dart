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
import 'package:kaarbit_app/models/mounted_pack.dart';
import 'package:kaarbit_app/models/node_models.dart';
import 'package:kaarbit_app/models/pack_item.dart';
import 'package:kaarbit_app/screens/discover_screen.dart';
import 'package:kaarbit_app/screens/library_screen.dart';
import 'package:kaarbit_app/screens/pack_detail_screen.dart';
import 'package:kaarbit_app/screens/payouts_screen.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
import 'package:kaarbit_app/widgets/detail_drawer.dart';
import 'package:kaarbit_app/widgets/responsive_shell.dart';
import 'package:kaarbit_app/widgets/spotlight_billboard.dart';

class _Pass22NoopPlaybackBackend implements PlaybackBackend {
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

class _Pass22MockPresenceSocket implements PresenceSocket {
  final StreamController<dynamic> controller =
      StreamController<dynamic>.broadcast();
  bool _closed = false;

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

List<Map<String, dynamic>> _buildSpotlightItems({
  required String category,
  required int count,
  required String artistId,
}) {
  final isMovie = category == 'movie';
  return List<Map<String, dynamic>>.generate(count, (index) {
    final rank = index + 1;
    final numStr = rank.toString().padLeft(2, '0');
    final packId = isMovie
        ? '20000000-0000-4000-8000-${rank.toString().padLeft(12, '0')}'
        : '10000000-0000-4000-8000-${rank.toString().padLeft(12, '0')}';
    return <String, dynamic>{
      'id': '${category}_sp_$rank',
      'category': category,
      'rank': rank,
      'rank_delta': rank == 1 ? 2 : 0,
      'is_new': rank == 2,
      'pack_id': packId,
      'track_index': 0,
      'title': isMovie ? 'Movie $numStr' : 'Song $numStr',
      'album_title': isMovie ? 'Movie $numStr' : 'Song $numStr',
      'artist_id': artistId,
      'artist_name': isMovie ? 'Director $numStr' : 'Artist $numStr',
      'media_type': isMovie ? 'MOVIE' : 'MUSIC',
      'price_cents': 1200,
      'trailer_pack_id': 'tr-$category-$rank',
      'serving_mode': rank <= 5 ? 'KAARBIT_HOSTED' : 'CREATOR_DIRECT',
      'wishlist_count': 100 - rank,
      'is_wishlisted': false,
    };
  });
}

Future<AppState> _createMobileTestAppState({
  bool includeArchivedOwned = false,
  bool includeLibraryItems = false,
  bool includePayoutData = false,
}) async {
  const hostedPackId = '10000000-0000-4000-8000-000000000001';
  const unmountedPackId = '44444444-4444-4444-8444-444444444444';
  const mountedPackId = '55555555-5555-4555-8555-555555555555';
  SharedPreferences.setMockInitialValues(
    includeLibraryItems
        ? <String, Object>{
            AppState.mountedPacksKey: jsonEncode(<Map<String, dynamic>>[
              const MountedPack(
                packId: mountedPackId,
                title: 'Mounted Creator Album',
                artist: 'Creator Self',
                mediaType: 'MUSIC',
                priceCents: 1000,
                folderPath: 'D:\\tmp\\mounted',
              ).toJson(),
            ]),
          }
        : <String, Object>{},
  );
  final prefs = await SharedPreferences.getInstance();
  const userId = '33333333-3333-4333-8333-333333333333';
  const artistId = '22222222-2222-4222-8222-222222222222';

  var unmountedArchived = false;

  final api = ApiClient(
    prefs: prefs,
    httpClient: MockClient((req) async {
      final path = req.url.path;
      if (path == '/spotlight') {
        final category = req.url.queryParameters['category'] ?? 'song';
        final count = category == 'movie' ? 10 : 20;
        return http.Response(
          jsonEncode(<String, dynamic>{
            'category': category,
            'cap': count,
            'items': _buildSpotlightItems(
              category: category,
              count: count,
              artistId: artistId,
            ),
          }),
          200,
        );
      }
      if (path == '/stores/live' || path == '/stores/online') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'stores': <Map<String, dynamic>>[
              <String, dynamic>{
                'store_id': artistId,
                'seller_id': artistId,
                'store_name': 'Kaarbit Studio Live',
                'reputation_tag': 'Trusted',
                'pack_count': 2,
                'packs': <Map<String, dynamic>>[
                  <String, dynamic>{
                    'pack_id': hostedPackId,
                    'seller_id': artistId,
                    'store_id': artistId,
                    'store_name': 'Kaarbit Studio Live',
                    'title': 'Song 01',
                    'artist': 'Artist 01',
                    'media_type': 'MUSIC',
                    'price_cents': 1200,
                    'seeder_online': true,
                    'serving_mode': 'KAARBIT_HOSTED',
                    'trailer_pack_id': 'tr-song-1',
                  },
                ],
              },
            ],
          }),
          200,
        );
      }
      if (path == '/stores/discovery') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'shelf': 'TRENDING',
            'available_tags': <String>['Afrobeats', 'AI-Cinema'],
            'stores': <dynamic>[],
            'items': <Map<String, dynamic>>[
              <String, dynamic>{
                'store_id': artistId,
                'seller_id': artistId,
                'store_name': 'Kaarbit Studio Live',
                'pack': <String, dynamic>{
                  'pack_id': hostedPackId,
                  'seller_id': artistId,
                  'store_id': artistId,
                  'store_name': 'Kaarbit Studio Live',
                  'title': 'Midnight Lagos',
                  'artist': 'Artist 01',
                  'media_type': 'MUSIC',
                  'price_cents': 1200,
                  'seeder_online': true,
                  'serving_mode': 'KAARBIT_HOSTED',
                  'trailer_pack_id': 'tr-song-1',
                  'tags': <String>['Afrobeats'],
                },
              },
            ],
          }),
          200,
        );
      }
      if (path == '/library') {
        final items = <Map<String, dynamic>>[];
        if (includeArchivedOwned) {
          items.add(<String, dynamic>{
            'pack_id': hostedPackId,
            'pack_title': 'Song 01',
            'artist': 'Artist 01',
            'media_type': 'MUSIC',
            'source': 'purchased',
            'is_creator': false,
            'is_archived': true,
            'serving_mode': 'KAARBIT_HOSTED',
          });
        }
        if (includeLibraryItems) {
          items.addAll(<Map<String, dynamic>>[
            <String, dynamic>{
              'pack_id': mountedPackId,
              'pack_title': 'Mounted Creator Album',
              'artist': 'Creator Self',
              'media_type': 'MUSIC',
              'source': 'creator',
              'is_creator': true,
              'is_archived': false,
              'serving_mode': 'CREATOR_DIRECT',
            },
            <String, dynamic>{
              'pack_id': unmountedPackId,
              'pack_title': 'Purchased EP',
              'artist': 'Artist Two',
              'media_type': 'MUSIC',
              'source': 'purchased',
              'is_creator': false,
              'is_archived': unmountedArchived,
              'serving_mode': 'CREATOR_DIRECT',
            },
          ]);
        }
        return http.Response(jsonEncode(<String, dynamic>{'items': items}), 200);
      }
      if (path == '/library/$unmountedPackId' && req.method == 'DELETE') {
        unmountedArchived = true;
        return http.Response(jsonEncode(<String, dynamic>{'status': 'ok'}), 200);
      }
      if (path == '/library/$unmountedPackId/restore' && req.method == 'POST') {
        unmountedArchived = false;
        return http.Response(jsonEncode(<String, dynamic>{'status': 'ok'}), 200);
      }
      if (path == '/creator/bank-account' && includePayoutData) {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'status': 'NEEDS_UPDATE',
            'bank_code': '058',
            'account_number': '0123456789',
            'account_name': 'Kaarbit Creator',
            'recipient_code': 'RCP_TEST_01',
            'needs_update': true,
          }),
          200,
        );
      }
      if (path == '/creator/payouts' && includePayoutData) {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'payout_hold_cents': 500,
            'payouts': <Map<String, dynamic>>[
              <String, dynamic>{
                'id': 'po_1',
                'reference': 'KAARBIT_PO_001',
                'amount_cents': 2500,
                'status': 'FAILED',
                'attempts': 2,
                'failure_reason': 'Bank account requires update',
                'updated_at_utc': '2026-12-08T12:00:00Z',
              },
            ],
          }),
          200,
        );
      }
      if (path == '/creator/milestones/uncelebrated' && includePayoutData) {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'milestones': <Map<String, dynamic>>[
              <String, dynamic>{
                'id': 'ms-1',
                'creator_id': userId,
                'milestone_key': 'FIRST_100_STREAMS',
                'headline': '100 STREAMS\nUNLOCKED',
                'subtitle': 'Your drop is catching fire across KAARBIT.',
                'metadata': <String, dynamic>{
                  'pack_id': hostedPackId,
                },
              },
            ],
          }),
          200,
        );
      }
      if (path == '/wallet/balance') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'wallet_balance_cents': 5000,
            'seller_payable_cents': 4250,
          }),
          200,
        );
      }
      if (path == '/packs/mounted' || path == '/packs/mine') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'packs': includeLibraryItems
                ? <Map<String, dynamic>>[
                    <String, dynamic>{
                      'pack_id': mountedPackId,
                      'title': 'Mounted Creator Album',
                      'media_type': 'MUSIC',
                      'price_cents': 1000,
                      'file_count': 2,
                    },
                  ]
                : <dynamic>[],
          }),
          200,
        );
      }
      return http.Response(jsonEncode(<String, dynamic>{}), 200);
    }),
  );

  await api.signInWithUuid(userId: userId, displayName: 'Mobile Tester');
  final state = AppState(
    api: api,
    noticeStore: NoticeStore(prefs),
    playback: PlaybackController(backend: _Pass22NoopPlaybackBackend()),
    presence: PresenceClient(
      connector: (_, {headers}) async => _Pass22MockPresenceSocket(),
    ),
    localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
    prefs: prefs,
  );
  await state.refreshAll();
  return state;
}

Widget _wrapMobileApp(Widget child) {
  return MaterialApp(
    theme: KaarbitTheme.dark(),
    locale: const Locale('en'),
    localizationsDelegates: AppLocalizations.localizationsDelegates,
    supportedLocales: AppLocalizations.supportedLocales,
    home: child,
  );
}

void _assertNoP2pInWidgetTree(WidgetTester tester) {
  final p2pPattern = RegExp(r'\bP2P\b|Peer-to-Peer', caseSensitive: false);
  for (final w in tester.widgetList<Text>(find.byType(Text))) {
    final text = w.data ?? w.textSpan?.toPlainText() ?? '';
    expect(
      p2pPattern.hasMatch(text),
      isFalse,
      reason: 'Found forbidden P2P string in Text widget: "$text"',
    );
  }
  for (final w in tester.widgetList<Tooltip>(find.byType(Tooltip))) {
    final msg = w.message ?? '';
    expect(
      p2pPattern.hasMatch(msg),
      isFalse,
      reason: 'Found forbidden P2P string in Tooltip: "$msg"',
    );
  }
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  group('Pass 22: Android 16 Mobile Parity & Zero-Overflow Regression', () {
    testWidgets(
      'Discover Spotlight adapts to 2 cards/page on 360x800, auto-alternates, opens Full Chart, and renders 4 cards/page on 800x1280 with zero overflow',
      (tester) async {
        tester.view.physicalSize = const Size(360, 800);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        final state = await _createMobileTestAppState();
        addTearDown(state.dispose);

        await tester.pumpWidget(
          _wrapMobileApp(
            ListenableBuilder(
              listenable: state,
              builder: (_, _) => Scaffold(body: DiscoverScreen(appState: state)),
            ),
          ),
        );
        await tester.pump();
        await tester.pump();

        final billboard = find.byKey(const Key('spotlight_billboard'));
        expect(find.text('1–2 / 20'), findsOneWidget);
        expect(
          find.descendant(of: billboard, matching: find.text('Song 01')),
          findsOneWidget,
        );
        expect(
          find.descendant(of: billboard, matching: find.text('Song 02')),
          findsOneWidget,
        );
        expect(
          find.descendant(of: billboard, matching: find.text('Song 03')),
          findsNothing,
        );
        _assertNoP2pInWidgetTree(tester);

        // Auto-alternates after 5.5s to ranks 03-04
        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        await tester.pump(const Duration(milliseconds: 400));
        expect(find.text('3–4 / 20'), findsOneWidget);
        expect(find.text('Song 03'), findsOneWidget);
        expect(find.text('Song 04'), findsOneWidget);

        // Open Full Spotlight Chart and switch to Movies (Top 10)
        await tester.tap(find.byKey(const Key('spotlight_view_full_chart_btn')));
        await tester.pump();
        await tester.pump(const Duration(milliseconds: 350));

        expect(find.byKey(const Key('spotlight_full_chart_screen')), findsOneWidget);
        expect(find.text('20 / 20'), findsOneWidget);
        _assertNoP2pInWidgetTree(tester);

        await tester.tap(
          find.descendant(
            of: find.byKey(const Key('spotlight_full_chart_category_switch')),
            matching: find.text('Movies (Top 10)'),
          ),
        );
        await tester.pump();
        await tester.pump(const Duration(milliseconds: 250));
        expect(find.text('10 / 10'), findsOneWidget);
        expect(find.text('Movie 01'), findsOneWidget);

        // Pop Full Chart and verify 412x915 and 800x1280 tablet layout
        tester.state<NavigatorState>(find.byType(Navigator)).pop();
        await tester.pumpAndSettle();

        tester.view.physicalSize = const Size(412, 915);
        await tester.pump();
        await tester.pump();

        tester.view.physicalSize = const Size(800, 1280);
        await tester.pump();
        await tester.pump();
        await tester.tap(find.byKey(const Key('spotlight_page_dot_0')));
        await tester.pump();
        expect(find.text('1–4 / 10'), findsOneWidget);
      },
    );

    testWidgets(
      'Pack Details at 360x800 renders inline audio & cinema video players, live progress, and Re-download with zero overflow',
      (tester) async {
        tester.view.physicalSize = const Size(360, 800);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        final state = await _createMobileTestAppState(includeArchivedOwned: true);
        addTearDown(state.dispose);

        const pack = PackItem(
          packId: '10000000-0000-4000-8000-000000000001',
          sellerId: '22222222-2222-4222-8222-222222222222',
          storeId: '22222222-2222-4222-8222-222222222222',
          storeName: 'Kaarbit Studio Live',
          title: 'Song 01',
          artist: 'Artist 01',
          mediaType: 'MOVIE',
          priceCents: 1200,
          trailerPackId: 'tr-song-1',
          isOwned: true,
          isArchived: true,
          seederOnline: true,
          servingMode: 'KAARBIT_HOSTED',
        );

        // Start inline video preview + live download progress
        await state.playback.playItem(
          const PlaybackItem(
            packId: '10000000-0000-4000-8000-000000000001',
            title: 'Song 01 (Preview)',
            artist: 'Artist 01',
            mediaUrl: 'http://127.0.0.1:8080/preview.mp4',
            isVideo: true,
            isPreview: true,
          ),
        );
        state.debugSetPullProgress(
          const PullProgress(
            active: true,
            packId: '10000000-0000-4000-8000-000000000001',
            packTitle: 'Song 01',
            chunksDone: 4,
            chunksTotal: 10,
            downloadedBytes: 4 * 1024 * 1024,
            totalBytes: 10 * 1024 * 1024,
            percent: 40.0,
            speedMbps: 2.5,
          ),
        );

        await tester.pumpWidget(
          _wrapMobileApp(PackDetailScreen(appState: state, pack: pack)),
        );
        await tester.pump();

        expect(find.byKey(const Key('pack_detail_redownload_btn')), findsOneWidget);
        expect(find.byKey(const Key('pack_detail_download_progress')), findsOneWidget);
        expect(find.byKey(const Key('pack_detail_inline_video_player')), findsOneWidget);
        expect(find.byKey(const Key('cinema_cc_btn')), findsOneWidget);
        expect(find.byKey(const Key('cinema_scrub_bar')), findsOneWidget);
        expect(find.byKey(const Key('cinema_fullscreen_btn')), findsOneWidget);
        _assertNoP2pInWidgetTree(tester);

        // Switch to inline audio player and verify zero overflow
        await state.playback.playItem(
          const PlaybackItem(
            packId: '10000000-0000-4000-8000-000000000001',
            title: 'Song 01 (Audio)',
            artist: 'Artist 01',
            mediaUrl: 'http://127.0.0.1:8080/preview.mp3',
            isVideo: false,
            isPreview: true,
          ),
        );
        await tester.pump();
        expect(find.byKey(const Key('pack_detail_inline_audio_player')), findsOneWidget);
        expect(find.byKey(const Key('inline_audio_scrubber')), findsOneWidget);
      },
    );

    testWidgets(
      'My Library, Mounted Guard, Trash/Restore, Payouts, Detail Drawer, and Milestone Celebration render cleanly at 360x800 with zero overflow',
      (tester) async {
        tester.view.physicalSize = const Size(360, 800);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        final state = await _createMobileTestAppState(
          includeLibraryItems: true,
          includePayoutData: true,
        );
        addTearDown(state.dispose);

        await tester.pumpWidget(
          _wrapMobileApp(
            ListenableBuilder(
              listenable: state,
              builder: (_, _) => Scaffold(body: LibraryScreen(appState: state)),
            ),
          ),
        );
        await tester.pump();

        expect(find.text('MY LIBRARY'), findsOneWidget);
        expect(
          find.byKey(const Key('library_card_mounted_OWNED ALBUMS & PACKS_55555555-5555-4555-8555-555555555555')),
          findsOneWidget,
        );
        _assertNoP2pInWidgetTree(tester);

        // Open tracklist sheet for mounted pack -> MOUNTED pill shown, Delete absent
        await tester.tap(
          find.byKey(const Key('library_card_OWNED ALBUMS & PACKS_55555555-5555-4555-8555-555555555555')),
        );
        await tester.pumpAndSettle();
        expect(
          find.byKey(const Key('library_mounted_pill_55555555-5555-4555-8555-555555555555')),
          findsOneWidget,
        );
        expect(
          find.byKey(const Key('library_delete_btn_55555555-5555-4555-8555-555555555555')),
          findsNothing,
        );
        await tester.tap(find.byTooltip('Close'));
        await tester.pumpAndSettle();

        // Open tracklist sheet for unmounted pack -> Delete -> Move to Trash -> Restore
        await tester.tap(
          find.byKey(const Key('library_card_OWNED ALBUMS & PACKS_44444444-4444-4444-8444-444444444444')),
        );
        await tester.pumpAndSettle();
        await tester.tap(
          find.byKey(const Key('library_delete_btn_44444444-4444-4444-8444-444444444444')),
        );
        await tester.pumpAndSettle();
        await tester.tap(find.byKey(const Key('confirm_move_to_trash_btn')));
        await tester.pumpAndSettle();

        // Switch to Deleted / Trash and restore
        await tester.tap(
          find.descendant(
            of: find.byType(ChoiceChip),
            matching: find.textContaining('Deleted / Trash'),
          ),
        );
        await tester.pumpAndSettle();
        expect(find.text('Restore'), findsWidgets);
        await tester.tap(find.text('Restore').first);
        await tester.pumpAndSettle();

        // Milestone Celebration Overlay inside ResponsiveShell at 360x800
        await state.refreshUncelebratedMilestones();

        await tester.pumpWidget(
          _wrapMobileApp(
            ListenableBuilder(
              listenable: state,
              builder: (_, _) => ResponsiveShell(
                appState: state,
                body: PayoutsScreen(appState: state),
              ),
            ),
          ),
        );
        await tester.pump();

        expect(find.byKey(const Key('milestone_celebration_overlay')), findsOneWidget);
        expect(find.byKey(const Key('save_share_card_png_btn')), findsOneWidget);
        expect(find.byKey(const Key('dismiss_celebration_btn')), findsOneWidget);
        _assertNoP2pInWidgetTree(tester);

        await tester.tap(find.byKey(const Key('dismiss_celebration_btn')));
        await tester.pump();
        expect(find.byKey(const Key('milestone_celebration_overlay')), findsNothing);

        // Open DetailInspectorDrawer at 360x800
        state.inspectPack(
          const PackItem(
            packId: '10000000-0000-4000-8000-000000000001',
            sellerId: '22222222-2222-4222-8222-222222222222',
            title: 'Song 01',
            artist: 'Artist 01',
            mediaType: 'MUSIC',
            priceCents: 1200,
          ),
        );
        await tester.pumpWidget(
          _wrapMobileApp(
            Scaffold(
              body: DetailInspectorDrawer(appState: state),
            ),
          ),
        );
        await tester.pump();
        expect(find.text('Pack Details'), findsOneWidget);
        _assertNoP2pInWidgetTree(tester);
      },
    );

    test('All 7 .arb localization files contain zero P2P terminology and Android 16 config is compliant', () {
      final p2pPattern = RegExp(r'\bP2P\b|Peer-to-Peer', caseSensitive: false);
      final l10nDir = Directory('lib/l10n');
      final arbFiles = l10nDir
          .listSync()
          .whereType<File>()
          .where((f) => f.path.endsWith('.arb'))
          .toList();
      expect(arbFiles.length, 7);
      for (final file in arbFiles) {
        final content = file.readAsStringSync();
        expect(
          p2pPattern.hasMatch(content),
          isFalse,
          reason: 'Forbidden P2P string found in ${file.path}',
        );
      }

      final gradleText = File('android/app/build.gradle.kts').readAsStringSync();
      expect(gradleText, contains('compileSdk = 36'));
      expect(gradleText, contains('targetSdk = 36'));
      expect(gradleText, contains('useLegacyPackaging = false'));

      final manifestText =
          File('android/app/src/main/AndroidManifest.xml').readAsStringSync();
      expect(
        manifestText,
        contains('android:enableOnBackInvokedCallback="true"'),
      );

      final mainActivity = File(
        'android/app/src/main/kotlin/ng/kaarbit/app/MainActivity.kt',
      );
      expect(mainActivity.existsSync(), isTrue);
      expect(mainActivity.readAsStringSync(), contains('package ng.kaarbit.app'));
    });
  });
}
