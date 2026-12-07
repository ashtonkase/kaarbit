import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:kaarbit_app/l10n/app_localizations.dart';
import 'package:kaarbit_app/screens/discover_screen.dart';
import 'package:kaarbit_app/screens/library_screen.dart';
import 'package:kaarbit_app/screens/publish_pack_screen.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
import 'package:kaarbit_app/widgets/cover_artwork.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';
import 'package:shared_preferences/shared_preferences.dart';

class _RecordingPlaybackBackend implements PlaybackBackend {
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

class _DummyPresenceSocket implements PresenceSocket {
  final _ctrl = StreamController<dynamic>.broadcast();
  bool _closed = false;

  @override
  Stream<dynamic> get stream => _ctrl.stream;
  @override
  bool get isClosed => _closed;
  @override
  void sendText(String text) {}
  @override
  Future<void> close() async {
    _closed = true;
    await _ctrl.close();
  }
}

Widget _wrapScreen(Widget child, {AppState? listenTo}) {
  return MaterialApp(
    theme: KaarbitTheme.dark(),
    localizationsDelegates: AppLocalizations.localizationsDelegates,
    supportedLocales: AppLocalizations.supportedLocales,
    home: Scaffold(
      body: listenTo == null
          ? child
          : ListenableBuilder(
              listenable: listenTo,
              builder: (_, _) => child,
            ),
    ),
  );
}

void main() {
  const userUuid = '550e8400-e29b-41d4-a716-446655440401';
  const packUuid = '550e8400-e29b-41d4-a716-446655440402';

  Future<AppState> buildTestState({
    required _RecordingPlaybackBackend backend,
    required Directory tempDir,
    Map<String, dynamic> Function(http.Request req)? apiHandler,
    Map<String, dynamic> Function(http.Request req)? nodeHandler,
    bool connectNode = false,
  }) async {
    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.authTokenKey: 'test-token',
      ApiClient.userIdKey: userUuid,
      ApiClient.userHandleKey: 'StudioP14',
      ApiClient.userEmailKey: 'studio@kaarbit.test',
      ApiClient.localProfileKey: false,
      AppState.downloadsDirKey: tempDir.path,
    });
    final prefs = await SharedPreferences.getInstance();
    final apiClient = ApiClient(
      prefs: prefs,
      httpClient: MockClient((req) async {
        final payload = apiHandler != null
            ? apiHandler(req)
            : <String, dynamic>{};
        return http.Response(jsonEncode(payload), 200);
      }),
    );
    final nodeClient = LocalNodeClient(
      httpClient: MockClient((req) async {
        final payload = nodeHandler != null
            ? nodeHandler(req)
            : <String, dynamic>{};
        return http.Response(jsonEncode(payload), 200);
      }),
      wsConnector: (_) => Future<WebSocket>.error('no ws in unit test'),
      isDesktopNodeSupportedOverride: connectNode,
      baseUrl: connectNode ? 'http://127.0.0.1:19999' : '',
      authToken: connectNode ? 'node-tok' : '',
    );
    final state = AppState(
      api: apiClient,
      localNode: nodeClient,
      presence: PresenceClient(
        connector: (_, {headers}) async => _DummyPresenceSocket(),
      ),
      playback: PlaybackController(backend: backend),
      noticeStore: NoticeStore(prefs),
      prefs: prefs,
    );
    await state.initialize(resolvePlatformDirs: false);
    return state;
  }

  testWidgets('Selected ChoiceChip and FilterChip in PublishPackScreen use dark #0E1012 text', (tester) async {
    final tempDir = Directory.systemTemp.createTempSync('kaarbit_p14_chip_');
    addTearDown(() {
      if (tempDir.existsSync()) tempDir.deleteSync(recursive: true);
    });
    final backend = _RecordingPlaybackBackend();
    final state = await buildTestState(backend: backend, tempDir: tempDir);
    addTearDown(state.dispose);

    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);
    await tester.pumpWidget(_wrapScreen(PublishPackScreen(appState: state)));
    await tester.pumpAndSettle();

    final musicLabelFinder = find.text('Music Pack');
    expect(musicLabelFinder, findsOneWidget);
    final musicText = tester.widget<Text>(musicLabelFinder);
    expect(musicText.style?.color, KaarbitTheme.textOnAccent);

    final afrobeatsChip = find.byKey(const Key('publish_tag_Afrobeats'));
    await tester.ensureVisible(afrobeatsChip);
    await tester.tap(afrobeatsChip);
    await tester.pumpAndSettle();

    final afroText = tester.widget<Text>(
      find.descendant(of: afrobeatsChip, matching: find.text('Afrobeats')),
    );
    expect(afroText.style?.color, KaarbitTheme.textOnAccent);
  });

  testWidgets('Dismissed completed download banner persists across status updates', (tester) async {
    final tempDir = Directory.systemTemp.createTempSync('kaarbit_p14_dismiss_');
    addTearDown(() {
      if (tempDir.existsSync()) tempDir.deleteSync(recursive: true);
    });
    final backend = _RecordingPlaybackBackend();
    final dismissCalls = <String>[];

    final state = await buildTestState(
      backend: backend,
      tempDir: tempDir,
      connectNode: true,
      nodeHandler: (req) {
        if (req.url.path.contains('/dismiss')) {
          dismissCalls.add(req.url.path);
          return <String, dynamic>{'dismissed': true};
        }
        return <String, dynamic>{
          'running': true,
          'pull_progress': <String, dynamic>{
            'active': false,
            'succeeded': true,
            'failed': false,
            'job_id': 42,
            'pack_id': packUuid,
            'pack_title': 'Neon Tape',
            'chunks_done': 4,
            'chunks_total': 4,
          },
        };
      },
    );
    addTearDown(state.dispose);

    await state.refreshNodeStatus();

    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);
    await tester.pumpWidget(
      _wrapScreen(
        ListenableBuilder(
          listenable: state,
          builder: (_, _) => LibraryScreen(appState: state),
        ),
      ),
    );
    await tester.pumpAndSettle();

    expect(find.textContaining('Download Complete'), findsOneWidget);

    final dismissFinder = find.byKey(const Key('dismiss_download_banner_btn'));
    await tester.ensureVisible(dismissFinder);
    await tester.tap(dismissFinder);
    await tester.pumpAndSettle();

    expect(dismissCalls, contains('/node/downloads/42/dismiss'));
    expect(find.textContaining('Download Complete'), findsNothing);

    // Subsequent poll returning the SAME completed job must not resurface banner
    await state.refreshNodeStatus();
    await tester.pumpAndSettle();
    expect(find.textContaining('Download Complete'), findsNothing);
  });

  testWidgets('Library tracklist modal renders dark surface & tracks, and cards open tracklist on tap', (tester) async {
    final tempDir = Directory.systemTemp.createTempSync('kaarbit_p14_lib_');
    addTearDown(() {
      if (tempDir.existsSync()) tempDir.deleteSync(recursive: true);
    });
    final packDir = Directory('${tempDir.path}${Platform.pathSeparator}$packUuid');
    packDir.createSync(recursive: true);
    final trackFile = File('${packDir.path}${Platform.pathSeparator}01_midnight.wav');
    trackFile.writeAsBytesSync(List<int>.filled(64, 1));

    final backend = _RecordingPlaybackBackend();
    final state = await buildTestState(
      backend: backend,
      tempDir: tempDir,
      apiHandler: (req) {
        if (req.url.path == '/library') {
          return <String, dynamic>{
            'active': <Map<String, dynamic>>[
              <String, dynamic>{
                'pack_id': packUuid,
                'pack_title': 'Midnight Echoes',
                'artist': 'KaarbitOne',
                'seller_id': userUuid,
                'media_type': 'MUSIC',
                'price_cents': 1200,
                'seeder_online': true,
              },
            ],
            'archived': <Map<String, dynamic>>[],
          };
        }
        return <String, dynamic>{};
      },
    );
    addTearDown(state.dispose);
    await state.refreshLibrary();
    state.rescanLocalLibrary();

    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);
    await tester.pumpWidget(
      _wrapScreen(
        ListenableBuilder(
          listenable: state,
          builder: (_, _) => LibraryScreen(appState: state),
        ),
      ),
    );
    await tester.pumpAndSettle();

    // Tap OWNED ALBUMS & PACKS card -> opens tracklist modal with #15181C & track title
    final cardFinder = find.byKey(const Key('library_card_OWNED ALBUMS & PACKS_$packUuid'));
    expect(cardFinder, findsOneWidget);
    await tester.ensureVisible(cardFinder);
    await tester.tap(cardFinder);
    await tester.pumpAndSettle();

    final sheetFinder = find.byKey(const Key('library_tracklist_sheet'));
    expect(sheetFinder, findsOneWidget);
    final sheetBox = tester.widget<Material>(sheetFinder);
    expect(sheetBox.color, const Color(0xFF15181C));

    final trackTitleFinder = find.descendant(
      of: sheetFinder,
      matching: find.textContaining('01_midnight'),
    );
    expect(trackTitleFinder, findsOneWidget);
    final trackTitleText = tester.widget<Text>(trackTitleFinder);
    expect(trackTitleText.style?.color, KaarbitTheme.textPrimary);

    // Tap track row -> triggers playback
    await tester.tap(trackTitleFinder);
    await tester.pumpAndSettle();
    expect(backend.openedUrls, isNotEmpty);

    // Close modal & verify play badge plays directly without opening modal
    await tester.tap(find.byIcon(Icons.close_rounded));
    await tester.pumpAndSettle();
    expect(find.byKey(const Key('library_tracklist_sheet')), findsNothing);

    final prevOpens = backend.openedUrls.length;
    final playBtn = find.byKey(const Key('library_play_btn_$packUuid'));
    await tester.ensureVisible(playBtn.first);
    await tester.tap(playBtn.first);
    await tester.pumpAndSettle();
    expect(backend.openedUrls.length, greaterThan(prevOpens));
    expect(find.byKey(const Key('library_tracklist_sheet')), findsNothing);
  });

  testWidgets('Discover hero artwork panel spans 64% width and CoverArtwork uses neon/ink bunny assets', (tester) async {
    final tempDir = Directory.systemTemp.createTempSync('kaarbit_p14_hero_');
    addTearDown(() {
      if (tempDir.existsSync()) tempDir.deleteSync(recursive: true);
    });
    final backend = _RecordingPlaybackBackend();
    final state = await buildTestState(
      backend: backend,
      tempDir: tempDir,
      apiHandler: (req) {
        if (req.url.path == '/catalog') {
          return <String, dynamic>{
            'items': <Map<String, dynamic>>[
              <String, dynamic>{
                'store_id': userUuid,
                'seller_id': userUuid,
                'store_name': 'Neon Studio',
                'pack': <String, dynamic>{
                  'pack_id': packUuid,
                  'seller_id': userUuid,
                  'title': 'Hero Drop',
                  'artist': 'BunnyBeats',
                  'media_type': 'MUSIC',
                  'price_cents': 1800,
                  'file_count': 2,
                  'seeder_online': true,
                },
              },
            ],
          };
        }
        return <String, dynamic>{};
      },
    );
    addTearDown(state.dispose);
    await state.refreshDiscover();

    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);
    await tester.pumpWidget(
      _wrapScreen(
        DiscoverScreen(
          appState: state,
        ),
      ),
    );
    await tester.pumpAndSettle();

    final panelFinder = find.byKey(const Key('discover_hero_artwork_panel'));
    expect(panelFinder, findsOneWidget);
    final fracBox = tester.widget<FractionallySizedBox>(panelFinder);
    expect(fracBox.widthFactor, closeTo(0.64, 0.05));

    // Verify neon fallback bunny on dark card and ink fallback bunny on light surface
    await tester.pumpWidget(
      _wrapScreen(
        const Row(
          children: <Widget>[
            SizedBox(
              width: 180,
              height: 180,
              child: CoverArtwork(coverArtB64: '', lightSurface: false),
            ),
            SizedBox(
              width: 180,
              height: 180,
              child: CoverArtwork(coverArtB64: '', lightSurface: true),
            ),
          ],
        ),
      ),
    );
    await tester.pumpAndSettle();

    final images = tester.widgetList<Image>(find.byType(Image)).toList();
    final assetNames = images
        .map((img) => (img.image as AssetImage).assetName)
        .toList();
    expect(assetNames, contains('assets/kaarbit_icon_neon.png'));
    expect(assetNames, contains('assets/kaarbit_icon_ink.png'));
  });

  testWidgets('PublishPackScreen Edit button opens in-place update dialog and saves via PUT /packs/:id', (tester) async {
    final tempDir = Directory.systemTemp.createTempSync('kaarbit_p14_edit_');
    addTearDown(() {
      if (tempDir.existsSync()) tempDir.deleteSync(recursive: true);
    });
    final packDir = Directory('${tempDir.path}${Platform.pathSeparator}album');
    packDir.createSync(recursive: true);
    File('${packDir.path}${Platform.pathSeparator}01_a.wav').writeAsBytesSync(List<int>.filled(64, 1));
    File('${packDir.path}${Platform.pathSeparator}02_b.wav').writeAsBytesSync(List<int>.filled(64, 2));

    final backend = _RecordingPlaybackBackend();
    String? putPath;
    Map<String, dynamic>? putBody;

    final state = await buildTestState(
      backend: backend,
      tempDir: tempDir,
      apiHandler: (req) {
        if (req.method == 'PUT' && req.url.path == '/packs/$packUuid') {
          putPath = req.url.path;
          putBody = jsonDecode(req.body) as Map<String, dynamic>;
          return <String, dynamic>{
            'pack_id': packUuid,
            'updated': true,
            'trailer_pack_id': '550e8400-e29b-41d4-a716-446655440999',
          };
        }
        return <String, dynamic>{};
      },
    );
    addTearDown(state.dispose);

    await state.mountPack(
      packId: packUuid,
      folderPath: packDir.path,
      title: 'Before Edit',
      artist: 'ArtistOne',
      priceCents: 1000,
      mediaType: 'MUSIC',
      tags: const <String>['Afrobeats'],
      description: 'Old notes',
      previewTrackRelPath: '02_b.wav',
    );

    tester.view.physicalSize = const Size(1280, 900);
    tester.view.devicePixelRatio = 1.0;
    addTearDown(tester.view.reset);
    await tester.pumpWidget(_wrapScreen(PublishPackScreen(appState: state)));
    await tester.pumpAndSettle();

    final editBtn = find.byKey(const Key('edit_pack_$packUuid'));
    await tester.ensureVisible(editBtn);
    await tester.tap(editBtn);
    await tester.pumpAndSettle();

    expect(find.byKey(const Key('edit_pack_dialog_$packUuid')), findsOneWidget);
    await tester.enterText(
      find.byKey(const Key('edit_pack_title_field')),
      'After In-Place Edit',
    );
    await tester.enterText(
      find.byKey(const Key('edit_pack_notes_field')),
      'New creator notes',
    );
    await tester.tap(find.byKey(const Key('edit_pack_save_btn')));
    await tester.pumpAndSettle();

    expect(putPath, '/packs/$packUuid');
    expect(putBody?['title'], 'After In-Place Edit');
    expect(putBody?['description'], 'New creator notes');
    expect(state.mountedPacks.first.title, 'After In-Place Edit');
  });
}
