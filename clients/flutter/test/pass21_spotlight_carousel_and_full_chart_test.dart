import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter/gestures.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'package:kaarbit_app/l10n/app_localizations.dart';
import 'package:kaarbit_app/screens/discover_screen.dart';
import 'package:kaarbit_app/screens/pack_detail_screen.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
import 'package:kaarbit_app/widgets/spotlight_billboard.dart';

class _Pass21NoopPlaybackBackend implements PlaybackBackend {
  final _playingCtrl = StreamController<bool>.broadcast();
  final _posCtrl = StreamController<Duration>.broadcast();
  final _durCtrl = StreamController<Duration>.broadcast();
  final _errCtrl = StreamController<String>.broadcast();
  final List<String> openedUrls = <String>[];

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
  Future<void> open(String url, {Map<String, String>? headers}) async {
    openedUrls.add(url);
  }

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

class _Pass21MockPresenceSocket implements PresenceSocket {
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
  required Set<String> wishlistedPackIds,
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
      'wishlist_count': 100 - rank + (wishlistedPackIds.contains(packId) ? 1 : 0),
      'is_wishlisted': wishlistedPackIds.contains(packId),
    };
  });
}

Future<({AppState state, _Pass21NoopPlaybackBackend playback})> _createAppState({
  int songCount = 20,
  int movieCount = 10,
  Set<String>? wishlistedPackIds,
  void Function(String path, String method)? onRequest,
}) async {
  SharedPreferences.setMockInitialValues(<String, Object>{});
  final prefs = await SharedPreferences.getInstance();
  const userId = '33333333-3333-4333-8333-333333333333';
  const artistId = '22222222-2222-4222-8222-222222222222';
  final wishlisted = wishlistedPackIds ?? <String>{};

  final api = ApiClient(
    prefs: prefs,
    httpClient: MockClient((req) async {
      onRequest?.call(req.url.path, req.method);
      if (req.url.path == '/spotlight') {
        final category = req.url.queryParameters['category'] ?? 'song';
        final count = category == 'movie' ? movieCount : songCount;
        return http.Response(
          jsonEncode(<String, dynamic>{
            'category': category,
            'cap': category == 'movie' ? 10 : 20,
            'items': _buildSpotlightItems(
              category: category,
              count: count,
              artistId: artistId,
              wishlistedPackIds: wishlisted,
            ),
          }),
          200,
        );
      }
      if (req.url.path == '/wishlist') {
        final body = req.body.isNotEmpty
            ? jsonDecode(req.body) as Map<String, dynamic>
            : <String, dynamic>{};
        final packId = (body['pack_id'] as String?) ??
            req.url.queryParameters['pack_id'] ??
            '';
        if (req.method == 'POST' && packId.isNotEmpty) {
          wishlisted.add(packId);
        } else if (req.method == 'DELETE' && packId.isNotEmpty) {
          wishlisted.remove(packId);
        }
        return http.Response(
          jsonEncode(<String, dynamic>{
            'status': 'ok',
            'wishlisted': req.method == 'POST',
            'wishlist_count': 100,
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

  final playbackBackend = _Pass21NoopPlaybackBackend();
  final state = AppState(
    api: api,
    noticeStore: NoticeStore(prefs),
    playback: PlaybackController(backend: playbackBackend),
    presence: PresenceClient(
      connector: (_, {headers}) async => _Pass21MockPresenceSocket(),
    ),
    localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
    prefs: prefs,
  );
  await state.refreshSpotlight();
  return (state: state, playback: playbackBackend);
}

Widget _wrapWithApp(
  Widget child, {
  bool disableAnimations = false,
}) {
  return MediaQuery(
    data: MediaQueryData(disableAnimations: disableAnimations),
    child: MaterialApp(
      theme: KaarbitTheme.dark(),
      locale: const Locale('en'),
      localizationsDelegates: AppLocalizations.localizationsDelegates,
      supportedLocales: AppLocalizations.supportedLocales,
      home: Scaffold(body: child),
    ),
  );
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  group('Pass 21: Alternating Spotlight Top-4 Billboard & Full Chart View', () {
    testWidgets(
      'Billboard alternates pages of 4 on timer ticks, pauses on hover, respects disableAnimations, and hides pagination for <= 4 items',
      (tester) async {
        tester.view.physicalSize = const Size(1440, 960);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        final ctx = await _createAppState(songCount: 20, movieCount: 10);
        final state = ctx.state;
        addTearDown(state.dispose);

        await tester.pumpWidget(
          _wrapWithApp(
            ListenableBuilder(
              listenable: state,
              builder: (_, _) => DiscoverScreen(appState: state),
            ),
          ),
        );
        await tester.pump();

        // Initial page 1: ranks 01-04
        expect(find.text('Song 01'), findsOneWidget);
        expect(find.text('Song 04'), findsOneWidget);
        expect(find.text('Song 05'), findsNothing);
        expect(find.text('1–4 / 20'), findsOneWidget);

        // Advance 5.5s + transition -> page 2: ranks 05-08
        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        await tester.pump(const Duration(milliseconds: 400));

        expect(find.text('Song 05'), findsOneWidget);
        expect(find.text('Song 08'), findsOneWidget);
        expect(find.text('Song 01'), findsNothing);
        expect(find.text('5–8 / 20'), findsOneWidget);

        // Hover mouse over Spotlight billboard -> auto-rotation pauses
        final gesture = await tester.createGesture(
          kind: PointerDeviceKind.mouse,
        );
        addTearDown(gesture.removePointer);
        await gesture.addPointer(location: Offset.zero);
        await tester.pump();
        final billboardCenter = tester.getCenter(
          find.byKey(const Key('spotlight_billboard')),
        );
        await gesture.moveTo(billboardCenter);
        await tester.pump();

        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        expect(find.text('Song 05'), findsOneWidget);
        expect(find.text('5–8 / 20'), findsOneWidget);

        // Move mouse off billboard -> auto-rotation resumes to 09-12
        await gesture.moveTo(const Offset(5, 5));
        await tester.pump();
        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        await tester.pump(const Duration(milliseconds: 400));

        expect(find.text('Song 09'), findsOneWidget);
        expect(find.text('Song 12'), findsOneWidget);
        expect(find.text('9–12 / 20'), findsOneWidget);

        // Reduced motion disables auto-rotation while manual step controls still work
        await tester.pumpWidget(
          _wrapWithApp(
            ListenableBuilder(
              listenable: state,
              builder: (_, _) => DiscoverScreen(appState: state),
            ),
            disableAnimations: true,
          ),
        );
        await tester.pump();
        await tester.pump(const Duration(seconds: 11));
        expect(find.text('9–12 / 20'), findsOneWidget);

        await tester.tap(find.byKey(const Key('spotlight_page_next_btn')));
        await tester.pump();
        expect(find.text('13–16 / 20'), findsOneWidget);
        expect(find.text('Song 13'), findsOneWidget);

        // <= 4 items hides pagination controls and does not cycle empty pages
        final smallCtx = await _createAppState(songCount: 3, movieCount: 2);
        final smallState = smallCtx.state;
        addTearDown(smallState.dispose);

        await tester.pumpWidget(
          _wrapWithApp(
            ListenableBuilder(
              listenable: smallState,
              builder: (_, _) => SpotlightBillboard(
                appState: smallState,
                onInspectPack: (_) {},
                onPlayPreview: (_) {},
              ),
            ),
          ),
        );
        await tester.pump();

        expect(find.text('Song 01'), findsOneWidget);
        expect(find.text('Song 03'), findsOneWidget);
        expect(find.byKey(const Key('spotlight_page_range_label')), findsNothing);
        expect(find.byKey(const Key('spotlight_page_next_btn')), findsNothing);
        await tester.pump(const Duration(seconds: 11));
        expect(find.text('Song 01'), findsOneWidget);
      },
    );

    testWidgets(
      'Switching between Songs (Top 20) and Movies (Top 10) resets to 01-04 and Movies cycles 01-04 -> 05-08 -> 09-10',
      (tester) async {
        tester.view.physicalSize = const Size(1440, 960);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        final ctx = await _createAppState(songCount: 20, movieCount: 10);
        final state = ctx.state;
        addTearDown(state.dispose);

        await tester.pumpWidget(
          _wrapWithApp(
            ListenableBuilder(
              listenable: state,
              builder: (_, _) => DiscoverScreen(appState: state),
            ),
          ),
        );
        await tester.pump();

        // Advance Songs to page 2 (05-08)
        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        await tester.pump(const Duration(milliseconds: 400));
        expect(find.text('5–8 / 20'), findsOneWidget);

        // Switch to Movies (Top 10) -> immediately resets to 01-04
        await tester.tap(find.text('Movies (Top 10)'));
        await tester.pump();
        await tester.pump(const Duration(milliseconds: 400));

        expect(state.spotlightCategory, 'movie');
        expect(find.text('Movie 01'), findsOneWidget);
        expect(find.text('Movie 04'), findsOneWidget);
        expect(find.text('1–4 / 10'), findsOneWidget);

        // Movies cycles 01-04 -> 05-08 -> 09-10 -> 01-04
        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        await tester.pump(const Duration(milliseconds: 400));
        expect(find.text('Movie 05'), findsOneWidget);
        expect(find.text('5–8 / 10'), findsOneWidget);

        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        await tester.pump(const Duration(milliseconds: 400));
        expect(find.text('Movie 09'), findsOneWidget);
        expect(find.text('Movie 10'), findsOneWidget);
        expect(find.text('9–10 / 10'), findsOneWidget);

        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        await tester.pump(const Duration(milliseconds: 400));
        expect(find.text('Movie 01'), findsOneWidget);
        expect(find.text('1–4 / 10'), findsOneWidget);

        // Advance Movies to 05-08 then switch back to Songs -> resets to 01-04
        await tester.pump(SpotlightBillboard.defaultRotationInterval);
        await tester.pump(const Duration(milliseconds: 400));
        expect(find.text('5–8 / 10'), findsOneWidget);

        await tester.tap(find.text('Songs (Top 20)'));
        await tester.pump();
        await tester.pump(const Duration(milliseconds: 400));

        expect(state.spotlightCategory, 'song');
        expect(find.text('Song 01'), findsOneWidget);
        expect(find.text('1–4 / 20'), findsOneWidget);
      },
    );

    testWidgets(
      'Clicking billboard or View Full Chart opens Full Spotlight Chart matched to active tab without breaking Play/Wishlist',
      (tester) async {
        tester.view.physicalSize = const Size(1440, 960);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        final dlDir = Directory.systemTemp.createTempSync('kaarbit_p21_dl_');
        addTearDown(() {
          if (dlDir.existsSync()) {
            dlDir.deleteSync(recursive: true);
          }
        });
        final previewSubDir = Directory('${dlDir.path}${Platform.pathSeparator}tr-song-1')
          ..createSync(recursive: true);
        File('${previewSubDir.path}${Platform.pathSeparator}preview.wav')
            .writeAsBytesSync(List<int>.filled(64, 0x11));

        final wishlisted = <String>{};
        final ctx = await _createAppState(
          songCount: 20,
          movieCount: 10,
          wishlistedPackIds: wishlisted,
        );
        final state = ctx.state;
        addTearDown(state.dispose);
        await state.setDownloadsDir(dlDir.path);

        await tester.pumpWidget(
          _wrapWithApp(
            ListenableBuilder(
              listenable: state,
              builder: (_, _) => DiscoverScreen(appState: state),
            ),
          ),
        );
        await tester.pump();

        const song1PackId = '10000000-0000-4000-8000-000000000001';

        // 1. Tapping Play triggers preview without opening Full Spotlight Chart
        await tester.tap(find.byKey(const Key('spotlight_play_${song1PackId}_0')));
        await tester.pump();
        expect(find.byKey(const Key('spotlight_full_chart_screen')), findsNothing);
        expect(state.playback.currentItem, isNotNull);

        // 2. Tapping Wishlist toggles wishlist without opening Full Spotlight Chart
        await tester.tap(
          find.byKey(const Key('spotlight_wishlist_${song1PackId}_0')),
        );
        await tester.pump();
        await tester.pump(const Duration(milliseconds: 100));
        expect(wishlisted.contains(song1PackId), isTrue);
        expect(find.byKey(const Key('spotlight_full_chart_screen')), findsNothing);

        // 3. Tapping SPOTLIGHT CHARTS header opens Full Chart initialized to Songs
        await tester.tap(find.byKey(const Key('spotlight_billboard_header_tap')));
        await tester.pumpAndSettle();

        expect(find.byKey(const Key('spotlight_full_chart_screen')), findsOneWidget);
        expect(find.text('20 / 20'), findsOneWidget);
        expect(find.text('Song 01'), findsOneWidget);

        // Scroll to verify ranks beyond 4 (e.g. Song 05 and Song 20)
        await tester.scrollUntilVisible(
          find.text('Song 20'),
          400,
          scrollable: find.byType(Scrollable).first,
        );
        expect(find.text('Song 20'), findsOneWidget);

        // Scroll back to top and tap a row to verify PackDetailScreen navigation
        await tester.scrollUntilVisible(
          find.text('Song 01'),
          -400,
          scrollable: find.byType(Scrollable).first,
        );
        expect(
          find.byKey(const Key('full_spotlight_hosted_badge_${song1PackId}_0')),
          findsOneWidget,
        );
        await tester.tap(
          find.byKey(const Key('full_spotlight_row_${song1PackId}_0')),
        );
        await tester.pumpAndSettle();
        expect(find.byType(PackDetailScreen), findsOneWidget);

        // Pop PackDetailScreen and SpotlightChartScreen back to Discover
        await tester.pageBack();
        await tester.pumpAndSettle();
        await tester.pageBack();
        await tester.pumpAndSettle();
        expect(find.byKey(const Key('spotlight_full_chart_screen')), findsNothing);

        // 4. Switch billboard to Movies (Top 10) and tap View Full Chart -> opens Full Chart on Movies
        await tester.tap(find.text('Movies (Top 10)'));
        await tester.pump();
        await tester.pump(const Duration(milliseconds: 400));

        await tester.tap(find.byKey(const Key('spotlight_view_full_chart_btn')));
        await tester.pumpAndSettle();

        expect(find.byKey(const Key('spotlight_full_chart_screen')), findsOneWidget);
        expect(find.text('10 / 10'), findsOneWidget);
        expect(find.text('Movie 01'), findsOneWidget);

        await tester.scrollUntilVisible(
          find.text('Movie 10'),
          400,
          scrollable: find.byType(Scrollable).first,
        );
        expect(find.text('Movie 10'), findsOneWidget);

        // 5. Switch from Movies to Songs inside SpotlightChartScreen seamlessly
        await tester.scrollUntilVisible(
          find.byKey(const Key('spotlight_full_chart_category_switch')),
          -400,
          scrollable: find.byType(Scrollable).first,
        );
        await tester.tap(
          find.descendant(
            of: find.byKey(const Key('spotlight_full_chart_category_switch')),
            matching: find.text('Songs (Top 20)'),
          ),
        );
        await tester.pumpAndSettle();
        expect(find.text('20 / 20'), findsOneWidget);
        expect(find.text('Song 01'), findsOneWidget);
      },
    );

    test('Zero user-facing P2P or Peer-to-Peer strings in UI or .arb files', () {
      final p2pRegex = RegExp(r'\b(p2p|peer-to-peer)\b', caseSensitive: false);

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

      final stringLiteralRegex = RegExp(r'''(['"])((?:\\.|(?!\1).)*)\1''');
      for (final dirPath in const <String>['lib/screens', 'lib/widgets']) {
        final dir = Directory(dirPath);
        expect(dir.existsSync(), isTrue);
        for (final file
            in dir.listSync().whereType<File>().where((f) => f.path.endsWith('.dart'))) {
          final lines = file.readAsLinesSync();
          for (var i = 0; i < lines.length; i++) {
            final line = lines[i].trim();
            if (line.startsWith('//') ||
                line.startsWith('///') ||
                line.startsWith('import ')) {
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
