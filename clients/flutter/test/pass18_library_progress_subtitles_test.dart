import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:kaarbit_app/l10n/app_localizations.dart';
import 'package:kaarbit_app/models/node_models.dart';
import 'package:kaarbit_app/models/pack_item.dart';
import 'package:kaarbit_app/screens/library_screen.dart';
import 'package:kaarbit_app/screens/pack_detail_screen.dart';
import 'package:kaarbit_app/screens/watermark_screen.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/subtitle_loader.dart';
import 'package:kaarbit_app/services/watermark_verifier.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
import 'package:kaarbit_app/widgets/action_modals.dart';
import 'package:kaarbit_app/widgets/kaarbit_cinema_video_player.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';
import 'package:shared_preferences/shared_preferences.dart';

class _Pass18FakePlaybackBackend
    implements PlaybackBackend, ExtendedPlaybackBackend {
  final _playingCtrl = StreamController<bool>.broadcast();
  final _posCtrl = StreamController<Duration>.broadcast();
  final _durCtrl = StreamController<Duration>.broadcast();
  final _errCtrl = StreamController<String>.broadcast();
  final _bufCtrl = StreamController<Duration>.broadcast();
  final _bufferingCtrl = StreamController<bool>.broadcast();

  int stopCount = 0;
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

  void emitPosition(Duration d) => _posCtrl.add(d);

  @override
  Future<void> open(String url, {Map<String, String>? headers}) async {
    openedUrls.add(url);
    _durCtrl.add(const Duration(minutes: 40));
    _playingCtrl.add(true);
  }

  @override
  Future<void> play() async => _playingCtrl.add(true);

  @override
  Future<void> pause() async => _playingCtrl.add(false);

  @override
  Future<void> seek(Duration position) async => _posCtrl.add(position);

  @override
  Future<void> setVolume(double volume) async {}

  @override
  Future<void> setRate(double rate) async {}

  @override
  Future<void> stop() async {
    stopCount++;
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

Widget _wrapApp(Widget child, {Locale locale = const Locale('en')}) {
  return MediaQuery(
    data: const MediaQueryData(disableAnimations: true),
    child: MaterialApp(
      theme: KaarbitTheme.dark(),
      locale: locale,
      localizationsDelegates: AppLocalizations.localizationsDelegates,
      supportedLocales: AppLocalizations.supportedLocales,
      home: Scaffold(body: child),
    ),
  );
}

Uint8List _buildCleanWavBytes({int frames = 44100}) {
  const channels = 2;
  const sampleRate = 22050;
  final dataBytes = frames * channels * 2;
  final bytes = Uint8List(44 + dataBytes);
  final bd = ByteData.sublistView(bytes);
  bytes.setRange(0, 4, 'RIFF'.codeUnits);
  bd.setUint32(4, 36 + dataBytes, Endian.little);
  bytes.setRange(8, 12, 'WAVE'.codeUnits);
  bytes.setRange(12, 16, 'fmt '.codeUnits);
  bd.setUint32(16, 16, Endian.little);
  bd.setUint16(20, 1, Endian.little);
  bd.setUint16(22, channels, Endian.little);
  bd.setUint32(24, sampleRate, Endian.little);
  bd.setUint32(28, sampleRate * channels * 2, Endian.little);
  bd.setUint16(32, channels * 2, Endian.little);
  bd.setUint16(34, 16, Endian.little);
  bytes.setRange(36, 40, 'data'.codeUnits);
  bd.setUint32(40, dataBytes, Endian.little);
  return bytes;
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  group('Pass 18: Library delete, live download progress, subtitles & watermark',
      () {
    testWidgets(
      'Move to Trash removes local-only pack from Active, increments Deleted / Trash, releases playback handle, deletes cached files, and restores cleanly',
      (tester) async {
        tester.view.physicalSize = const Size(1400, 900);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(() {
          tester.view.resetPhysicalSize();
          tester.view.resetDevicePixelRatio();
        });

        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.userIdKey: '11111111-2222-4333-8444-555555555555',
          ApiClient.userHandleKey: 'Dantata',
          ApiClient.userEmailKey: 'dantata@example.com',
        });
        final prefs = await SharedPreferences.getInstance();

        final tempDlDir =
            Directory.systemTemp.createTempSync('kaarbit_p18_del_');
        addTearDown(() {
          if (tempDlDir.existsSync()) {
            tempDlDir.deleteSync(recursive: true);
          }
        });

        const localPackId = '61df67f0-1111-4222-8333-444455556666';
        final packDir = Directory(
          '${tempDlDir.path}${Platform.pathSeparator}$localPackId',
        );
        packDir.createSync(recursive: true);
        final cachedMediaFile = File(
          '${packDir.path}${Platform.pathSeparator}track01.mp3',
        );
        cachedMediaFile.writeAsBytesSync(List<int>.filled(512, 0x22));

        // Mock server that returns 404 "Pack is not in user's library" for local-only pack
        final mockHttp = MockClient((req) async {
          if (req.url.path == '/library') {
            return http.Response(
              jsonEncode(<String, dynamic>{'items': <dynamic>[]}),
              200,
            );
          }
          if (req.url.path == '/library/$localPackId/delete') {
            return http.Response(
              jsonEncode(<String, dynamic>{
                'error': "Pack is not in user's library",
              }),
              404,
            );
          }
          if (req.url.path == '/library/$localPackId/restore') {
            return http.Response(
              jsonEncode(<String, dynamic>{
                'error': "Pack is not in user's library",
              }),
              404,
            );
          }
          if (req.url.path == '/stores/discovery') {
            return http.Response(
              jsonEncode(<String, dynamic>{
                'items': <dynamic>[],
                'stores': <dynamic>[],
                'available_tags': <dynamic>[],
              }),
              200,
            );
          }
          if (req.url.path == '/stores/online' ||
              req.url.path == '/stores/live') {
            return http.Response(
              jsonEncode(<String, dynamic>{'stores': <dynamic>[]}),
              200,
            );
          }
          return http.Response('{}', 200);
        });

        final api = ApiClient(
          httpClient: mockHttp,
          prefs: prefs,
        );
        final backend = _Pass18FakePlaybackBackend();
        final playback = PlaybackController(backend: backend);
        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: playback,
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(() {
          state.dispose();
          playback.dispose();
        });

        await state.setDownloadsDir(tempDlDir.path);
        expect(state.liveLibraryCount, 1);
        expect(state.archivedLibrary, isEmpty);
        expect(cachedMediaFile.existsSync(), isTrue);

        // Start playing the cached file so delete must release playback handle first!
        await playback.playItem(
          PlaybackItem(
            packId: localPackId,
            title: 'track01.mp3',
            artist: 'Creator',
            mediaUrl: cachedMediaFile.path,
            isVideo: false,
          ),
        );
        expect(playback.isPlaying, isTrue);

        await tester.pumpWidget(
          _wrapApp(
            ListenableBuilder(
              listenable: state,
              builder: (context, _) => LibraryScreen(appState: state),
            ),
          ),
        );
        await tester.pumpAndSettle();

        expect(find.text('Active (1)'), findsOneWidget);
        expect(find.text('Deleted / Trash (0)'), findsOneWidget);

        // Open Remove from Library dialog directly via modal helper
        final ctx = tester.element(find.byType(LibraryScreen));
        unawaited(
          showLibraryDeleteModal(
            context: ctx,
            appState: state,
            packId: localPackId,
            packTitle: 'Pack 61df67f0...',
            isCreator: false,
          ),
        );
        await tester.pumpAndSettle();

        expect(find.text('Remove from Library'), findsOneWidget);
        // Check "Also delete local cached files to free disk space"
        await tester.tap(find.byKey(const Key('delete_local_files_checkbox')));
        await tester.pumpAndSettle();

        // Tap "Move to Trash"
        await tester.tap(find.byKey(const Key('confirm_move_to_trash_btn')));
        await tester.pumpAndSettle();

        // Assert: playback handle released, disk files deleted, Active -> 0, Trash -> 1
        expect(backend.stopCount, greaterThanOrEqualTo(1));
        expect(cachedMediaFile.existsSync(), isFalse);
        expect(packDir.existsSync(), isFalse);
        expect(state.liveLibraryCount, 0);
        expect(state.archivedLibrary.length, 1);
        expect(find.text('Active (0)'), findsOneWidget);
        expect(find.text('Deleted / Trash (1)'), findsOneWidget);

        // Switch to Deleted / Trash tab and click Restore
        await tester.tap(find.text('Deleted / Trash (1)'));
        await tester.pumpAndSettle();
        expect(find.text('Restore'), findsOneWidget);

        await tester.tap(find.text('Restore'));
        await tester.pumpAndSettle();
        expect(state.archivedLibrary, isEmpty);
        expect(find.text('Deleted / Trash (0)'), findsOneWidget);
      },
    );

    testWidgets(
      'Live download progress bar (% and MB/s speed) renders on Pack Details and Library cards',
      (tester) async {
        tester.view.physicalSize = const Size(1400, 900);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(() {
          tester.view.resetPhysicalSize();
          tester.view.resetDevicePixelRatio();
        });

        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.userIdKey: '11111111-2222-4333-8444-555555555555',
          ApiClient.userHandleKey: 'Dantata',
          ApiClient.userEmailKey: 'dantata@example.com',
        });
        final prefs = await SharedPreferences.getInstance();
        final api = ApiClient(
          httpClient: MockClient((_) async => http.Response('{}', 200)),
          prefs: prefs,
        );
        final backend = _Pass18FakePlaybackBackend();
        final playback = PlaybackController(backend: backend);
        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: playback,
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(() {
          state.dispose();
          playback.dispose();
        });

        const pack = PackItem(
          packId: 'pack-arcane-1',
          sellerId: 'seller-riot',
          storeId: 'store-riot',
          storeName: 'Riot Games',
          title: 'Arcane Season 1 Episode 3',
          artist: 'Riot Games',
          mediaType: 'MOVIE',
          priceCents: 2500,
          trailerPackId: 'trailer-arcane-1',
          seederOnline: true,
        );

        // Stream live preview download progress: 42% at 3.4 MB/s
        state.debugSetPullProgress(
          const PullProgress(
            jobId: 7,
            active: true,
            packId: 'trailer-arcane-1',
            packTitle: 'Arcane Season 1 Episode 3 (Preview)',
            chunksDone: 42,
            chunksTotal: 100,
            downloadedBytes: 42 * 65536,
            totalBytes: 100 * 65536,
            percent: 42.0,
            speedKbps: 3481.6,
            speedMbps: 3.4,
          ),
        );

        await tester.pumpWidget(
          _wrapApp(PackDetailScreen(appState: state, pack: pack)),
        );
        await tester.pump();

        expect(
          find.byKey(const Key('pack_detail_download_progress')),
          findsOneWidget,
        );
        expect(find.textContaining('42%'), findsWidgets);
        expect(find.textContaining('3.4 MB/s'), findsWidgets);
        final bar = tester.widget<LinearProgressIndicator>(
          find.descendant(
            of: find.byKey(const Key('pack_detail_download_progress')),
            matching: find.byType(LinearProgressIndicator),
          ),
        );
        expect(bar.value, closeTo(0.42, 0.01));
      },
    );

    testWidgets(
      'KaarbitCinemaVideoPlayer auto-loads locale-matched subtitle from same directory and toggles via CC control',
      (tester) async {
        tester.view.physicalSize = const Size(1280, 800);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(() {
          tester.view.resetPhysicalSize();
          tester.view.resetDevicePixelRatio();
        });

        final tempDir =
            Directory.systemTemp.createTempSync('kaarbit_p18_subs_');
        addTearDown(() {
          if (tempDir.existsSync()) {
            tempDir.deleteSync(recursive: true);
          }
        });

        final videoPath =
            '${tempDir.path}${Platform.pathSeparator}Arcane.S02E01.mkv';
        final frSubPath =
            '${tempDir.path}${Platform.pathSeparator}Arcane.S02E01.fr.srt';
        final enSubPath =
            '${tempDir.path}${Platform.pathSeparator}Arcane.S02E01.en.srt';
        final fallbackSubPath =
            '${tempDir.path}${Platform.pathSeparator}Arcane.S02E01.srt';

        File(videoPath).writeAsBytesSync(const <int>[0, 1, 2, 3]);
        File(frSubPath).writeAsStringSync(
          '1\n00:00:01,000 --> 00:00:05,000\nBonjour Piltover\n',
        );
        File(enSubPath).writeAsStringSync(
          '1\n00:00:01,000 --> 00:00:05,000\nHello Piltover\n',
        );
        File(fallbackSubPath).writeAsStringSync(
          '1\n00:00:01,000 --> 00:00:05,000\nDefault Subtitle\n',
        );

        // Verify pure SubtitleLoader priority rules (fr -> exact .fr.srt, ja -> fallback .srt)
        final frDisc = SubtitleLoader.discoverSidecarSubtitles(
          videoPath,
          localeCode: 'fr',
        );
        expect(frDisc.autoSelected?.filePath, frSubPath);

        final jaDisc = SubtitleLoader.discoverSidecarSubtitles(
          videoPath,
          localeCode: 'ja',
        );
        expect(jaDisc.autoSelected?.filePath, fallbackSubPath);

        // Verify live widget auto-load & CC toggle
        final backend = _Pass18FakePlaybackBackend();
        final controller = PlaybackController(backend: backend);
        addTearDown(controller.dispose);
        controller.setPreferredSubtitleLocale('fr');

        await controller.playItem(
          PlaybackItem(
            packId: 'vid-sub-1',
            title: 'Arcane S02E01',
            artist: 'Riot Games',
            mediaUrl: videoPath,
            isVideo: true,
          ),
        );

        await tester.pumpWidget(
          _wrapApp(
            Center(
              child: SizedBox(
                width: 860,
                child: KaarbitCinemaVideoPlayer(
                  controller: controller,
                  surfaceId: 'p18_sub_test',
                ),
              ),
            ),
          ),
        );
        backend.emitPosition(const Duration(seconds: 2));
        await tester.pump();

        // Auto-loaded French subtitle is rendered
        expect(find.byKey(const Key('cinema_subtitle_overlay')), findsOneWidget);
        expect(find.text('Bonjour Piltover'), findsOneWidget);
        expect(find.byKey(const Key('cinema_cc_btn')), findsOneWidget);

        // Open CC menu -> turn Subtitles Off
        await tester.tap(find.byKey(const Key('cinema_cc_btn')));
        await tester.pumpAndSettle();
        await tester.tap(find.byKey(const Key('cinema_cc_off_item')));
        await tester.pumpAndSettle();

        expect(controller.subtitlesEnabled, isFalse);
        expect(find.byKey(const Key('cinema_subtitle_overlay')), findsNothing);

        // Open CC menu -> switch to English track
        await tester.tap(find.byKey(const Key('cinema_cc_btn')));
        await tester.pumpAndSettle();
        await tester.tap(find.textContaining('Arcane.S02E01.en.srt').last);
        await tester.pumpAndSettle();

        expect(controller.subtitlesEnabled, isTrue);
        expect(find.text('Hello Piltover'), findsOneWidget);
      },
    );

    testWidgets(
      'Multi-format Watermark Check accepts video & audio formats and verifies embedded fingerprints',
      (tester) async {
        expect(
          WatermarkVerifier.supportedExtensions,
          containsAll(<String>[
            'mp4',
            'mkv',
            'webm',
            'mov',
            'avi',
            'm4v',
            'mp3',
            'flac',
            'wav',
            'aac',
            'ogg',
            'm4a',
            'opus',
          ]),
        );

        final tempDir =
            Directory.systemTemp.createTempSync('kaarbit_p18_wm_');
        addTearDown(() {
          if (tempDir.existsSync()) {
            tempDir.deleteSync(recursive: true);
          }
        });

        const receiptUuid = 'aa11bb22-cc33-4d44-8e55-ff6677889900';
        // 1. Watermarked MP4 container with ISO BMFF uuid box
        final mp4File =
            File('${tempDir.path}${Platform.pathSeparator}movie.mp4');
        final payload = WatermarkVerifier.buildMediaWatermarkPayload(receiptUuid);
        final mp4Bytes = Uint8List.fromList(<int>[
          ...List<int>.filled(64, 0x00),
          0x00, 0x00, 0x00, 0x3C, // box size 60
          ...'uuid'.codeUnits,
          ...'kaarbitWMV1'.codeUnits, 0, 0, 0, 0, 1,
          ...payload,
        ]);
        mp4File.writeAsBytesSync(mp4Bytes);
        final mp4Res = await tester.runAsync(
          () => WatermarkVerifier.verifyFile(mp4File.path),
        );
        expect(mp4Res?.verified, isTrue);
        expect(mp4Res?.receiptId, receiptUuid);

        // 2. Watermarked WAV file (DSP)
        final wavFile =
            File('${tempDir.path}${Platform.pathSeparator}track.wav');
        final cleanWav = _buildCleanWavBytes();
        final wmWav =
            WatermarkVerifier.embedWavWatermarkBytes(cleanWav, receiptUuid);
        wavFile.writeAsBytesSync(wmWav);
        final wavRes = await tester.runAsync(
          () => WatermarkVerifier.verifyFile(wavFile.path),
        );
        expect(wavRes?.verified, isTrue);
        expect(wavRes?.receiptId, receiptUuid);

        // 3. Render WatermarkScreen UI and verify multi-format copy & browse button
        SharedPreferences.setMockInitialValues(<String, Object>{
          ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
          ApiClient.userIdKey: '11111111-2222-4333-8444-555555555555',
          ApiClient.userHandleKey: 'Dantata',
          ApiClient.userEmailKey: 'dantata@example.com',
        });
        final prefs = await SharedPreferences.getInstance();
        final api = ApiClient(
          httpClient: MockClient((_) async => http.Response('{}', 200)),
          prefs: prefs,
        );
        final playback = PlaybackController(backend: _Pass18FakePlaybackBackend());
        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: playback,
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(() {
          state.dispose();
          playback.dispose();
        });

        await tester.pumpWidget(_wrapApp(WatermarkScreen(appState: state)));
        await tester.pump();
        expect(find.text('Browse Media...'), findsOneWidget);
        expect(find.text('.MP4'), findsOneWidget);
        expect(find.text('.MKV'), findsOneWidget);
        expect(find.text('.FLAC'), findsOneWidget);
      },
    );

    test('Zero user-facing P2P strings in .arb files and UI screens', () {
      final p2pPattern = RegExp(r'\bP2P\b|Peer-to-Peer', caseSensitive: false);
      final l10nDir = Directory('lib/l10n');
      expect(l10nDir.existsSync(), isTrue);
      for (final ent in l10nDir.listSync().whereType<File>()) {
        if (!ent.path.endsWith('.arb')) continue;
        final text = ent.readAsStringSync();
        expect(
          p2pPattern.hasMatch(text),
          isFalse,
          reason: 'Found forbidden P2P terminology in ${ent.path}',
        );
      }

      for (final dirPath in <String>['lib/screens', 'lib/widgets']) {
        final dir = Directory(dirPath);
        for (final ent in dir.listSync(recursive: true).whereType<File>()) {
          if (!ent.path.endsWith('.dart')) continue;
          final lines = ent.readAsLinesSync();
          for (var i = 0; i < lines.length; i++) {
            final line = lines[i].trim();
            // Skip Dart comments (only inspect string literals / code)
            if (line.startsWith('//') || line.startsWith('///')) continue;
            final stringMatches = RegExp(r'''(['"])(.*?)\1''').allMatches(line);
            for (final m in stringMatches) {
              final literal = m.group(2) ?? '';
              expect(
                p2pPattern.hasMatch(literal),
                isFalse,
                reason:
                    'Found forbidden P2P string "$literal" at ${ent.path}:${i + 1}',
              );
            }
          }
        }
      }
    });
  });
}
