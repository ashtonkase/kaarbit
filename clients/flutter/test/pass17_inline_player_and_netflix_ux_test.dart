import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter/gestures.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'package:kaarbit_app/l10n/app_localizations.dart';
import 'package:kaarbit_app/models/ledger_models.dart';
import 'package:kaarbit_app/models/mounted_pack.dart';
import 'package:kaarbit_app/models/pack_item.dart';
import 'package:kaarbit_app/screens/pack_detail_screen.dart';
import 'package:kaarbit_app/screens/storefront_screen.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
import 'package:kaarbit_app/theme/motion.dart';
import 'package:kaarbit_app/widgets/kaarbit_cinema_video_player.dart';
import 'package:kaarbit_app/widgets/netflix_rails.dart';
import 'package:kaarbit_app/widgets/pack_card.dart';
import 'package:kaarbit_app/widgets/player_bar.dart';

class _TestExtendedPlaybackBackend
    implements PlaybackBackend, ExtendedPlaybackBackend {
  final _playingCtrl = StreamController<bool>.broadcast();
  final _posCtrl = StreamController<Duration>.broadcast();
  final _durCtrl = StreamController<Duration>.broadcast();
  final _errCtrl = StreamController<String>.broadcast();
  final _bufCtrl = StreamController<Duration>.broadcast();
  final _bufferingCtrl = StreamController<bool>.broadcast();

  bool playing = false;
  bool mutedState = false;
  double lastVolume = 0.85;
  double lastRate = 1.0;
  Duration lastPosition = Duration.zero;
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
  Stream<Duration> get bufferStream => _bufCtrl.stream;
  @override
  Stream<bool> get bufferingStream => _bufferingCtrl.stream;
  @override
  VideoController? get videoController => null;

  void emitBuffering(bool v) => _bufferingCtrl.add(v);
  void emitBuffered(Duration d) => _bufCtrl.add(d);
  void emitError(String err) => _errCtrl.add(err);

  @override
  Future<void> open(String url, {Map<String, String>? headers}) async {
    openedUrls.add(url);
    playing = true;
    _playingCtrl.add(true);
    _durCtrl.add(const Duration(minutes: 5));
    _bufCtrl.add(const Duration(minutes: 2));
  }

  @override
  Future<void> play() async {
    playing = true;
    _playingCtrl.add(true);
  }

  @override
  Future<void> pause() async {
    playing = false;
    _playingCtrl.add(false);
  }

  @override
  Future<void> seek(Duration position) async {
    lastPosition = position;
    _posCtrl.add(position);
  }

  @override
  Future<void> setVolume(double volume) async {
    lastVolume = volume;
    mutedState = volume == 0.0;
  }

  @override
  Future<void> setRate(double rate) async {
    lastRate = rate;
  }

  @override
  Future<void> stop() async {
    playing = false;
    _playingCtrl.add(false);
  }

  @override
  Future<void> dispose() async {
    await _playingCtrl.close();
    await _posCtrl.close();
    await _durCtrl.close();
    await _errCtrl.close();
    await _bufCtrl.close();
    await _bufferingCtrl.close();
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

Widget _wrapWithApp(Widget child, {bool disableAnimations = false}) {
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

  const sellerId = '11111111-1111-4111-8111-111111111111';
  const packId = '22222222-2222-4222-8222-222222222222';
  const trailerId = '33333333-3333-4333-8333-333333333333';

  Future<AppState> buildState({
    required _TestExtendedPlaybackBackend backend,
    required Directory tempDir,
    List<MountedPack> mounted = const <MountedPack>[],
  }) async {
    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.authTokenKey: 'test-token',
      ApiClient.userIdKey: sellerId,
      ApiClient.userHandleKey: 'CreatorP17',
      AppState.downloadsDirKey: tempDir.path,
      if (mounted.isNotEmpty)
        AppState.mountedPacksKey: jsonEncode(
          mounted.map((m) => m.toJson()).toList(growable: false),
        ),
    });
    final prefs = await SharedPreferences.getInstance();
    final api = ApiClient(
      prefs: prefs,
      httpClient: MockClient((req) async {
        if (req.url.path == '/stores/$sellerId/packs') {
          return http.Response(
            jsonEncode(<String, dynamic>{
              'store_id': sellerId,
              'seller_id': sellerId,
              'store_name': 'CreatorP17',
              'online': true,
              'packs': <Map<String, dynamic>>[
                <String, dynamic>{
                  'pack_id': packId,
                  'seller_id': sellerId,
                  'title': 'Storefront Beat',
                  'artist': 'CreatorP17',
                  'media_type': 'MUSIC',
                  'price_cents': 1500,
                  'trailer_pack_id': trailerId,
                  'seeder_online': true,
                },
              ],
            }),
            200,
          );
        }
        return http.Response('{}', 200);
      }),
    );
    final state = AppState(
      api: api,
      noticeStore: NoticeStore(prefs),
      playback: PlaybackController(backend: backend),
      presence: PresenceClient(
        connector: (_, {headers}) async => _DummyPresenceSocket(),
      ),
      localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
      prefs: prefs,
    );
    await state.initialize(resolvePlatformDirs: false);
    return state;
  }

  testWidgets(
    'PackDetailScreen Preview (30s) mounts localized inline audio player, highlights active track row, and dismisses cleanly',
    (tester) async {
      tester.view.physicalSize = const Size(1440, 960);
      tester.view.devicePixelRatio = 1.0;
      addTearDown(tester.view.reset);

      final tempDir = Directory.systemTemp.createTempSync('kaarbit_p17_detail_');
      addTearDown(() {
        if (tempDir.existsSync()) tempDir.deleteSync(recursive: true);
      });
      final previewFile = File('${tempDir.path}${Platform.pathSeparator}preview.wav')
        ..writeAsBytesSync(List<int>.filled(64, 1));

      final backend = _TestExtendedPlaybackBackend();
      final state = await buildState(
        backend: backend,
        tempDir: tempDir,
        mounted: <MountedPack>[
          MountedPack(
            packId: packId,
            title: 'Lagos Midnight',
            artist: 'CreatorP17',
            mediaType: 'MUSIC',
            priceCents: 1200,
            folderPath: tempDir.path,
            trailerFilePath: previewFile.path,
          ),
        ],
      );
      addTearDown(state.dispose);
      addTearDown(state.playback.dispose);

      const pack = PackItem(
        packId: packId,
        sellerId: sellerId,
        storeId: sellerId,
        storeName: 'CreatorP17',
        title: 'Lagos Midnight',
        artist: 'CreatorP17',
        mediaType: 'MUSIC',
        priceCents: 1200,
        fileCount: 2,
        trackNames: <String>['01_dawn.wav', '02_dusk.wav'],
        trailerPackId: trailerId,
        seederOnline: true,
      );

      await tester.pumpWidget(
        _wrapWithApp(PackDetailScreen(appState: state, pack: pack)),
      );
      await tester.pumpAndSettle();

      expect(find.byKey(const Key('pack_detail_inline_audio_player')), findsNothing);

      final previewBtn = find.text('Preview (30s)');
      expect(previewBtn, findsOneWidget);
      await tester.tap(previewBtn);
      await tester.pumpAndSettle();

      // Localized inline player mounts directly inside PackDetailScreen
      expect(find.byKey(const Key('pack_detail_inline_audio_player')), findsOneWidget);
      expect(find.byKey(const Key('inline_audio_play_pause')), findsOneWidget);
      expect(find.byKey(const Key('inline_audio_scrubber')), findsOneWidget);
      expect(find.byKey(const Key('inline_audio_mute')), findsOneWidget);
      expect(find.byKey(const Key('inline_audio_dismiss')), findsOneWidget);

      // Active track row highlights with KaarbitEqualizerBars & inline toggle
      final row0 = find.byKey(const Key('pack_detail_track_row_0'));
      expect(row0, findsOneWidget);
      expect(
        find.descendant(of: row0, matching: find.byType(KaarbitEqualizerBars)),
        findsOneWidget,
      );
      expect(find.byKey(const Key('pack_detail_track_toggle_0')), findsOneWidget);

      // Dismiss hides the inline player
      await tester.tap(find.byKey(const Key('inline_audio_dismiss')));
      await tester.pumpAndSettle();
      expect(find.byKey(const Key('pack_detail_inline_audio_player')), findsNothing);
    },
  );

  testWidgets(
    'StorefrontScreen mounts localized inline player and DesktopPlayerBar syncs to "Playing in this view" handoff',
    (tester) async {
      tester.view.physicalSize = const Size(1440, 960);
      tester.view.devicePixelRatio = 1.0;
      addTearDown(tester.view.reset);

      final tempDir = Directory.systemTemp.createTempSync('kaarbit_p17_store_');
      addTearDown(() {
        if (tempDir.existsSync()) tempDir.deleteSync(recursive: true);
      });
      final previewFile = File('${tempDir.path}${Platform.pathSeparator}store_prev.wav')
        ..writeAsBytesSync(List<int>.filled(64, 2));

      final backend = _TestExtendedPlaybackBackend();
      final state = await buildState(
        backend: backend,
        tempDir: tempDir,
        mounted: <MountedPack>[
          MountedPack(
            packId: packId,
            title: 'Storefront Beat',
            artist: 'CreatorP17',
            mediaType: 'MUSIC',
            priceCents: 1500,
            folderPath: tempDir.path,
            trailerFilePath: previewFile.path,
          ),
        ],
      );
      addTearDown(state.dispose);
      addTearDown(state.playback.dispose);

      const pack = PackItem(
        packId: packId,
        sellerId: sellerId,
        storeId: sellerId,
        storeName: 'CreatorP17',
        title: 'Storefront Beat',
        artist: 'CreatorP17',
        mediaType: 'MUSIC',
        priceCents: 1500,
        trailerPackId: trailerId,
        seederOnline: true,
      );

      final store = OnlineStoreEntry(
        storeId: sellerId,
        sellerId: sellerId,
        storeName: 'CreatorP17',
        peerStatus: 'online',
        packs: const <PackItem>[pack],
      );

      await tester.pumpWidget(
        _wrapWithApp(
          Column(
            children: <Widget>[
              Expanded(
                child: StorefrontScreen(appState: state, store: store),
              ),
              DesktopPlayerBar(controller: state.playback),
            ],
          ),
        ),
      );
      await tester.pumpAndSettle();

      // Click 30s preview on the PackCard in StorefrontScreen
      final preview30s = find.text('30s');
      await tester.ensureVisible(preview30s);
      await tester.tap(preview30s);
      await tester.pumpAndSettle();

      expect(find.byKey(const Key('storefront_inline_audio_player')), findsOneWidget);
      expect(find.byKey(const Key('docked_bar_inline_handoff')), findsOneWidget);
      expect(find.text('Playing in this view'), findsOneWidget);

      // Dismissing inline player via "Dock Here" restores the full bottom transport bar
      await tester.tap(find.byKey(const Key('docked_bar_dock_here_btn')));
      await tester.pumpAndSettle();

      expect(find.byKey(const Key('storefront_inline_audio_player')), findsNothing);
      expect(find.byKey(const Key('docked_bar_inline_handoff')), findsNothing);
      expect(find.text('Playing in this view'), findsNothing);
    },
  );

  testWidgets(
    'KaarbitCinemaVideoPlayer renders HUD, speed selector, 10s skips, keyboard shortcuts, auto-hide, buffering & error retry',
    (tester) async {
      tester.view.physicalSize = const Size(1280, 800);
      tester.view.devicePixelRatio = 1.0;
      addTearDown(tester.view.reset);

      final backend = _TestExtendedPlaybackBackend();
      final controller = PlaybackController(backend: backend);
      addTearDown(controller.dispose);

      await controller.playItem(
        const PlaybackItem(
          packId: 'vid-1',
          title: 'Cyber Lagos',
          artist: 'DirectorX',
          subtitle: 'Neon Series • Ep 1',
          mediaUrl: 'https://example.com/cyber.mp4',
          isVideo: true,
          isPreview: true,
        ),
      );

      var fullscreenToggled = false;
      await tester.pumpWidget(
        _wrapWithApp(
          Center(
            child: SizedBox(
              width: 800,
              child: KaarbitCinemaVideoPlayer(
                controller: controller,
                surfaceId: 'test_cinema',
                onToggleFullscreen: () => fullscreenToggled = true,
              ),
            ),
          ),
        ),
      );
      await tester.pump();

      // Verify Cinema HUD elements
      expect(find.text('Cyber Lagos'), findsOneWidget);
      expect(find.text('Neon Series • Ep 1'), findsOneWidget);
      expect(find.text('DIRECT'), findsWidgets);
      expect(find.text('PREVIEW 120s'), findsOneWidget);
      expect(find.byKey(const Key('cinema_scrub_bar')), findsOneWidget);
      expect(find.byKey(const Key('cinema_center_rewind_10')), findsOneWidget);
      expect(find.byKey(const Key('cinema_center_forward_10')), findsOneWidget);
      expect(find.byKey(const Key('cinema_speed_btn')), findsOneWidget);
      expect(find.byKey(const Key('cinema_fullscreen_btn')), findsOneWidget);

      // Speed selector -> 1.5x
      await tester.tap(find.byKey(const Key('cinema_speed_btn')));
      await tester.pumpAndSettle();
      await tester.tap(find.text('1.5x').last);
      await tester.pumpAndSettle();
      expect(controller.playbackRate, 1.5);
      expect(backend.lastRate, 1.5);

      // Keyboard shortcuts: M (mute), ArrowRight (+10s), Space (pause), F (fullscreen)
      await tester.sendKeyEvent(LogicalKeyboardKey.keyM);
      await tester.pump();
      expect(controller.isMuted, isTrue);

      await tester.sendKeyEvent(LogicalKeyboardKey.arrowRight);
      await tester.pump();
      expect(controller.position.inSeconds, 10);

      await tester.sendKeyEvent(LogicalKeyboardKey.space);
      await tester.pump();
      expect(controller.isPlaying, isFalse);

      // Resume playing and verify 2.5s auto-hide
      await tester.sendKeyEvent(LogicalKeyboardKey.space);
      await tester.pump();
      expect(controller.isPlaying, isTrue);

      await tester.pump(const Duration(milliseconds: 2600));
      await tester.pump(const Duration(milliseconds: 200));
      final hudOpacity = tester.widget<AnimatedOpacity>(
        find.byKey(const Key('cinema_hud_overlay')),
      );
      expect(hudOpacity.opacity, 0.0);

      await tester.sendKeyEvent(LogicalKeyboardKey.keyF);
      await tester.pump();
      expect(fullscreenToggled, isTrue);

      // Buffering state shows spinner
      backend.emitBuffering(true);
      await tester.pump();
      await tester.pump();
      expect(find.byKey(const Key('cinema_buffering_spinner')), findsOneWidget);
      backend.emitBuffering(false);
      await tester.pump();
      await tester.pump();

      // Error state shows Retry button
      backend.emitError('Stream dropped');
      await tester.pump();
      await tester.pump();
      expect(find.byKey(const Key('cinema_error_overlay')), findsOneWidget);
      expect(find.byKey(const Key('cinema_retry_btn')), findsOneWidget);

      final prevOpens = backend.openedUrls.length;
      await tester.tap(find.byKey(const Key('cinema_retry_btn')));
      await tester.pump();
      expect(backend.openedUrls.length, greaterThan(prevOpens));
    },
  );

  testWidgets(
    'PackCard hover reveals quick-actions + live strip, NetflixHorizontalRail reveals chevrons, and reduced motion renders cleanly',
    (tester) async {
      tester.view.physicalSize = const Size(1280, 900);
      tester.view.devicePixelRatio = 1.0;
      addTearDown(tester.view.reset);

      final backend = _TestExtendedPlaybackBackend();
      final playback = PlaybackController(backend: backend);
      addTearDown(playback.dispose);

      const pack = PackItem(
        packId: packId,
        sellerId: sellerId,
        title: 'Hover Pack',
        artist: 'ArtistH',
        mediaType: 'MUSIC',
        priceCents: 999,
        fileCount: 4,
        seederOnline: true,
      );

      await tester.pumpWidget(
        _wrapWithApp(
          Column(
            children: <Widget>[
              SizedBox(
                width: 240,
                height: 394,
                child: PackCard(
                  pack: pack,
                  playback: playback,
                  checkoutUrl: 'https://example.com',
                  onTap: () {},
                  onPlayFull: () {},
                  onPlayPreview: () {},
                  onOpenCheckout: () {},
                ),
              ),
              const SizedBox(height: 16),
              SizedBox(
                width: 600,
                child: NetflixHorizontalRail(
                  railId: 'test_rail',
                  height: 100,
                  itemCount: 8,
                  itemBuilder: (_, idx) => Container(
                    width: 180,
                    color: KaarbitTheme.card,
                    alignment: Alignment.center,
                    child: Text('Item $idx'),
                  ),
                ),
              ),
            ],
          ),
        ),
      );
      await tester.pumpAndSettle();

      // Hover over PackCard and wait > 280ms hover intent delay
      final cardCenter = tester.getCenter(find.byType(PackCard));
      final gesture = await tester.createGesture(kind: PointerDeviceKind.mouse);
      await gesture.addPointer(location: Offset.zero);
      addTearDown(gesture.removePointer);
      await gesture.moveTo(cardCenter);
      await tester.pump(const Duration(milliseconds: 320));
      await tester.pumpAndSettle();

      final quickOverlay = tester.widget<AnimatedOpacity>(
        find.byKey(const Key('pack_card_quick_actions_$packId')),
      );
      expect(quickOverlay.opacity, 1.0);
      expect(find.text('4 TRACKS'), findsOneWidget);

      // Start playback for pack -> live waveform/progress strip renders
      await playback.playItem(
        const PlaybackItem(
          packId: packId,
          title: 'Hover Pack',
          artist: 'ArtistH',
          mediaUrl: 'https://example.com/hover.mp3',
          isVideo: false,
          isPreview: true,
        ),
      );
      await tester.pump();
      expect(find.byKey(const Key('pack_card_live_strip_$packId')), findsOneWidget);

      // Hover NetflixHorizontalRail -> right chevron is visible and scrolls cleanly
      final railCenter = tester.getCenter(find.byType(NetflixHorizontalRail));
      await gesture.moveTo(railCenter);
      await tester.pumpAndSettle();
      final rightChevron = find.byKey(const Key('rail_chevron_right_test_rail'));
      expect(rightChevron, findsOneWidget);
      await tester.tap(rightChevron);
      await tester.pumpAndSettle();

      // Verify reduced motion renders PackCard + NetflixHorizontalRail without exceptions
      await tester.pumpWidget(
        _wrapWithApp(
          SizedBox(
            width: 240,
            height: 394,
            child: PackCard(
              pack: pack,
              playback: playback,
              checkoutUrl: 'https://example.com',
              onTap: () {},
              onPlayFull: () {},
              onPlayPreview: () {},
              onOpenCheckout: () {},
            ),
          ),
          disableAnimations: true,
        ),
      );
      await tester.pumpAndSettle();
      expect(tester.takeException(), isNull);
    },
  );

  test(
    'Zero P2P / Peer-to-Peer terminology across all .arb files and Flutter UI Dart literals',
    () {
      final forbidden = RegExp(
        r'\bp2p\b|p2p|peer[- ]to[- ]peer|pair[- ]à[- ]pair|pair[- ]a[- ]pair',
        caseSensitive: false,
      );
      final literalRe = RegExp(r"'([^'\\]|\\.)*'" '|' r'"([^"\\]|\\.)*"');
      final violations = <String>[];

      final l10nDir = Directory('lib/l10n');
      for (final file in l10nDir.listSync().whereType<File>()) {
        if (!file.path.endsWith('.arb')) continue;
        final decoded =
            jsonDecode(file.readAsStringSync()) as Map<String, dynamic>;
        decoded.forEach((key, value) {
          if (key.startsWith('@')) return;
          if (value is String && forbidden.hasMatch(value)) {
            violations.add('${file.path} [$key]: "$value"');
          }
        });
      }

      for (final dirPath in <String>['lib/screens', 'lib/widgets', 'lib/state']) {
        final dir = Directory(dirPath);
        if (!dir.existsSync()) continue;
        for (final entity in dir.listSync(recursive: true)) {
          if (entity is! File || !entity.path.endsWith('.dart')) continue;
          for (final rawLine
              in const LineSplitter().convert(entity.readAsStringSync())) {
            final trimmed = rawLine.trimLeft();
            if (trimmed.startsWith('//') ||
                trimmed.startsWith('*') ||
                trimmed.startsWith('/*') ||
                trimmed.startsWith('import ') ||
                trimmed.startsWith('export ') ||
                trimmed.startsWith('part ')) {
              continue;
            }
            for (final m in literalRe.allMatches(trimmed)) {
              final lit = m.group(0);
              if (lit != null && forbidden.hasMatch(lit)) {
                violations.add('${entity.path}: $lit');
              }
            }
          }
        }
      }

      expect(violations, isEmpty);
    },
  );
}
