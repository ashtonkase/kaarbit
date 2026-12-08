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
import 'package:kaarbit_app/models/ledger_models.dart';
import 'package:kaarbit_app/models/mounted_pack.dart';
import 'package:kaarbit_app/models/pack_item.dart';
import 'package:kaarbit_app/screens/discover_screen.dart';
import 'package:kaarbit_app/screens/library_screen.dart';
import 'package:kaarbit_app/screens/pack_detail_screen.dart';
import 'package:kaarbit_app/screens/publish_pack_screen.dart';
import 'package:kaarbit_app/screens/storefront_screen.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:kaarbit_app/services/local_node_client.dart';
import 'package:kaarbit_app/services/notice_store.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:kaarbit_app/services/presence_client.dart';
import 'package:kaarbit_app/state/app_state.dart';
import 'package:kaarbit_app/theme/kaarbit_theme.dart';
import 'package:kaarbit_app/widgets/pack_card.dart';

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
  final StreamController<dynamic> controller =
      StreamController<dynamic>.broadcast();
  final List<String> sentFrames = <String>[];
  bool _closed = false;

  void emitServerEvent(Map<String, dynamic> event) {
    if (!_closed) {
      controller.add(jsonEncode(event));
    }
  }

  @override
  Stream<dynamic> get stream => controller.stream;

  @override
  bool get isClosed => _closed;

  @override
  void sendText(String text) {
    sentFrames.add(text);
  }

  @override
  Future<void> close() async {
    _closed = true;
    await controller.close();
  }
}

Widget _wrapWithApp(Widget child) {
  return MaterialApp(
    theme: KaarbitTheme.dark(),
    locale: const Locale('en'),
    localizationsDelegates: AppLocalizations.localizationsDelegates,
    supportedLocales: AppLocalizations.supportedLocales,
    home: Scaffold(body: child),
  );
}

final RegExp _forbiddenP2pPattern = RegExp(
  r'\bp2p\b|p2p|peer[- ]to[- ]peer|pair[- ]à[- ]pair|pair[- ]a[- ]pair',
  caseSensitive: false,
);

/// Extracts single- and double-quoted Dart string literals from source lines,
/// ignoring line comments (`//`, `///`) and `import`/`export`/`part` directives.
Iterable<String> _extractDartUiStringLiterals(String source) sync* {
  final literalRe = RegExp(r"'([^'\\]|\\.)*'" '|' r'"([^"\\]|\\.)*"');
  for (final rawLine in const LineSplitter().convert(source)) {
    final trimmed = rawLine.trimLeft();
    if (trimmed.startsWith('//') ||
        trimmed.startsWith('*') ||
        trimmed.startsWith('/*') ||
        trimmed.startsWith('import ') ||
        trimmed.startsWith('export ') ||
        trimmed.startsWith('part ')) {
      continue;
    }
    // Strip trailing inline comment outside quotes best-effort.
    for (final m in literalRe.allMatches(trimmed)) {
      final lit = m.group(0);
      if (lit != null && lit.length >= 2) {
        yield lit.substring(1, lit.length - 1);
      }
    }
  }
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  group('Pass 15 Hard Rule — Zero P2P terminology in user-facing copy', () {
    test('All 7 ARB files and generated localizations contain zero P2P copy', () {
      final l10nDir = Directory('lib/l10n');
      expect(l10nDir.existsSync(), isTrue);

      final arbFiles = l10nDir
          .listSync()
          .whereType<File>()
          .where((f) => f.path.endsWith('.arb'))
          .toList();
      expect(arbFiles.length, greaterThanOrEqualTo(7));

      final violations = <String>[];
      for (final file in arbFiles) {
        final decoded =
            jsonDecode(file.readAsStringSync()) as Map<String, dynamic>;
        decoded.forEach((key, value) {
          if (key.startsWith('@')) return;
          if (value is String && _forbiddenP2pPattern.hasMatch(value)) {
            violations.add('${file.path} [$key]: "$value"');
          }
        });
      }

      final genFiles = l10nDir
          .listSync()
          .whereType<File>()
          .where((f) => f.path.endsWith('.dart'))
          .toList();
      for (final file in genFiles) {
        for (final lit in _extractDartUiStringLiterals(file.readAsStringSync())) {
          if (_forbiddenP2pPattern.hasMatch(lit)) {
            violations.add('${file.path}: "$lit"');
          }
        }
      }

      expect(
        violations,
        isEmpty,
        reason: 'Forbidden P2P terminology found in localization files:\n'
            '${violations.join('\n')}',
      );
    });

    test('Flutter UI screens, widgets, and state strings contain zero P2P copy',
        () {
      final violations = <String>[];
      for (final dirPath in <String>[
        'lib/screens',
        'lib/widgets',
        'lib/state',
      ]) {
        final dir = Directory(dirPath);
        if (!dir.existsSync()) continue;
        for (final entity in dir.listSync(recursive: true)) {
          if (entity is! File || !entity.path.endsWith('.dart')) continue;
          final content = entity.readAsStringSync();
          for (final lit in _extractDartUiStringLiterals(content)) {
            if (_forbiddenP2pPattern.hasMatch(lit)) {
              violations.add('${entity.path}: "$lit"');
            }
          }
        }
      }

      expect(
        violations,
        isEmpty,
        reason: 'Forbidden P2P terminology found in Flutter UI strings:\n'
            '${violations.join('\n')}',
      );
    });

    test('Admin & Store web HTML UI contain zero P2P terminology', () {
      final violations = <String>[];
      for (final relPath in <String>[
        '../../tools/admin_web/index.html',
        '../../tools/store_web/index.html',
      ]) {
        final file = File(relPath);
        if (!file.existsSync()) continue;
        final content = file.readAsStringSync();
        for (final line in const LineSplitter().convert(content)) {
          if (_forbiddenP2pPattern.hasMatch(line)) {
            violations.add('$relPath: ${line.trim()}');
          }
        }
      }
      expect(
        violations,
        isEmpty,
        reason: 'Forbidden P2P terminology found in web UI:\n'
            '${violations.join('\n')}',
      );
    });

    testWidgets(
      'Rendered widgets use DIRECT / Direct from Creator / Direct Download / Active copy',
      (tester) async {
        tester.view.physicalSize = const Size(1440, 960);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        SharedPreferences.setMockInitialValues(<String, Object>{});
        final prefs = await SharedPreferences.getInstance();

        const samplePack = PackItem(
          packId: '11111111-1111-4111-8111-111111111111',
          sellerId: '22222222-2222-4222-8222-222222222222',
          storeId: '22222222-2222-4222-8222-222222222222',
          storeName: 'Direct Studio',
          title: 'Solar Echoes',
          artist: 'Direct Studio',
          mediaType: 'MUSIC',
          priceCents: 1400,
          tags: <String>['Afrobeats'],
          fileCount: 2,
          trackNames: <String>['01_dawn.wav', '02_dusk.wav'],
          seederOnline: true,
        );

        final api = ApiClient(
          prefs: prefs,
          httpClient: MockClient((req) async {
            if (req.url.path == '/stores/live' ||
                req.url.path == '/stores/online') {
              return http.Response(jsonEncode(<String, dynamic>{'stores': []}), 200);
            }
            if (req.url.path == '/stores/discovery' ||
                req.url.path == '/catalog') {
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
        await api.signInWithUuid(
          userId: '33333333-3333-4333-8333-333333333333',
          displayName: 'CreatorOne',
        );

        final nodeClient = LocalNodeClient(
          isDesktopNodeSupportedOverride: true,
          baseUrl: 'http://127.0.0.1:18080',
          authToken: 'test-token',
          httpClient: MockClient((req) async {
            if (req.url.path == '/node/status') {
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'ok': true,
                  'configured': true,
                  'peer_id': 'peer12345678',
                  'user_id': '33333333-3333-4333-8333-333333333333',
                  'store_open': true,
                  'server_connected': true,
                  'active_connections': 0,
                  'mounted_packs': [],
                  'pull_progress': <String, dynamic>{
                    'job_id': 1,
                    'active': true,
                    'pack_id': samplePack.packId,
                    'pack_title': samplePack.title,
                    'chunks_done': 4,
                    'chunks_total': 10,
                    'status_message': 'Connecting directly to creator...',
                  },
                }),
                200,
              );
            }
            return http.Response(jsonEncode(<String, dynamic>{'ok': true}), 200);
          }),
        );

        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: PlaybackController(backend: _NoopPlaybackBackend()),
          presence: PresenceClient(
            connector: (_, {headers}) async => _ControllablePresenceSocket(),
          ),
          localNode: nodeClient,
          prefs: prefs,
        );
        addTearDown(state.dispose);
        await state.refreshNodeStatus();

        // 1. PackCard shows DIRECT, never P2P.
        await tester.pumpWidget(
          _wrapWithApp(
            SizedBox(
              width: 260,
              height: 400,
              child: PackCard(
                pack: samplePack,
                checkoutUrl: 'http://127.0.0.1:8080/store?pack=${samplePack.packId}',
                onTap: () {},
                onPlayFull: () {},
                onPlayPreview: () {},
                onOpenCheckout: () {},
              ),
            ),
          ),
        );
        await tester.pump();
        expect(find.text('DIRECT'), findsOneWidget);
        expect(find.textContaining('P2P'), findsNothing);

        // 2. PackDetailScreen shows "You Own Your Files — Direct from Creator".
        await tester.pumpWidget(
          _wrapWithApp(PackDetailScreen(appState: state, pack: samplePack)),
        );
        await tester.pump();
        expect(
          find.text('You Own Your Files — Direct from Creator'),
          findsOneWidget,
        );
        expect(find.textContaining('P2P'), findsNothing);

        // 3. PublishPackScreen shows "(0 Active)", never "(0 P2P)".
        await tester.pumpWidget(
          _wrapWithApp(PublishPackScreen(appState: state)),
        );
        await tester.pump();
        expect(find.textContaining('(0 Active)'), findsOneWidget);
        expect(find.textContaining('P2P'), findsNothing);

        // 4. LibraryScreen shows "Direct Download: Solar Echoes" banner, never P2P.
        await tester.pumpWidget(
          _wrapWithApp(LibraryScreen(appState: state)),
        );
        await tester.pump();
        expect(find.byKey(const Key('direct_transfer_banner')), findsOneWidget);
        expect(find.textContaining('Direct Download'), findsOneWidget);
        expect(find.textContaining('P2P'), findsNothing);
      },
    );
  });

  group('Pass 15 — Clean DB live pack_mounted sync & Mount-Before-Open', () {
    testWidgets(
      'Buyer Discover & Storefront immediately update on WS pack_mounted from empty catalog',
      (tester) async {
        tester.view.physicalSize = const Size(1440, 960);
        tester.view.devicePixelRatio = 1.0;
        addTearDown(tester.view.reset);

        SharedPreferences.setMockInitialValues(<String, Object>{});
        final prefs = await SharedPreferences.getInstance();

        const sellerId = 'aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa';
        const buyerId = 'bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb';
        const packId = 'cccccccc-cccc-4ccc-8ccc-cccccccccccc';

        var serverHasMountedPack = false;

        Map<String, dynamic> packJson() => <String, dynamic>{
              'pack_id': packId,
              'seller_id': sellerId,
              'title': 'Fresh Clean DB Drop',
              'artist': 'StudioClean',
              'media_type': 'MUSIC',
              'price_cents': 1800,
              'tags': <String>['Afrobeats'],
              'file_count': 2,
              'seeder_online': true,
            };

        Map<String, dynamic> storeJson() => <String, dynamic>{
              'store_id': sellerId,
              'seller_id': sellerId,
              'store_name': 'StudioClean',
              'online': true,
              'peer_status': 'online',
              'online_pack_count': serverHasMountedPack ? 1 : 0,
              'packs': serverHasMountedPack
                  ? <Map<String, dynamic>>[packJson()]
                  : <Map<String, dynamic>>[],
            };

        final api = ApiClient(
          prefs: prefs,
          httpClient: MockClient((req) async {
            if (req.url.path == '/stores/live' ||
                req.url.path == '/stores/online') {
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'stores': serverHasMountedPack
                      ? <Map<String, dynamic>>[storeJson()]
                      : <Map<String, dynamic>>[],
                }),
                200,
              );
            }
            if (req.url.path == '/stores/discovery' ||
                req.url.path == '/catalog') {
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'shelf': 'TRENDING',
                  'available_tags':
                      serverHasMountedPack ? <String>['Afrobeats'] : <String>[],
                  'items': serverHasMountedPack
                      ? <Map<String, dynamic>>[
                          <String, dynamic>{
                            'store_id': sellerId,
                            'seller_id': sellerId,
                            'store_name': 'StudioClean',
                            'pack': packJson(),
                          },
                        ]
                      : <Map<String, dynamic>>[],
                  'stores': serverHasMountedPack
                      ? <Map<String, dynamic>>[storeJson()]
                      : <Map<String, dynamic>>[],
                }),
                200,
              );
            }
            if (req.url.path == '/stores/$sellerId/packs') {
              return http.Response(jsonEncode(storeJson()), 200);
            }
            if (req.url.path == '/series') {
              return http.Response(jsonEncode(<String, dynamic>{'series': []}), 200);
            }
            return http.Response(jsonEncode(<String, dynamic>{}), 200);
          }),
        );
        await api.signInWithUuid(userId: buyerId, displayName: 'BuyerClean');

        final wsSock = _ControllablePresenceSocket();
        final presence = PresenceClient(
          connector: (_, {headers}) async => wsSock,
        );
        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: PlaybackController(backend: _NoopPlaybackBackend()),
          presence: presence,
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(state.dispose);

        await presence.ensureConnected(
          wsUrl: 'ws://127.0.0.1:8080/ws',
          peerId: buyerId,
          role: 'buyer',
        );
        await state.refreshDiscover();
        expect(state.discoverPacks, isEmpty);

        await tester.pumpWidget(
          _wrapWithApp(
            ListenableBuilder(
              listenable: state,
              builder: (_, _) => DiscoverScreen(appState: state),
            ),
          ),
        );
        await tester.pump();
        expect(find.text('Fresh Clean DB Drop'), findsNothing);

        // Seller mounts pack -> Control Plane pushes WS pack_mounted event.
        serverHasMountedPack = true;
        wsSock.emitServerEvent(<String, dynamic>{
          'type': 'pack_mounted',
          'action': 'pack_mounted',
          'store_id': sellerId,
          'seller_id': sellerId,
          'pack_id': packId,
        });
        await tester.pumpAndSettle();

        expect(state.discoverPacks.length, 1);
        expect(state.discoverPacks.first.packId, packId);
        expect(find.text('Fresh Clean DB Drop'), findsWidgets);

        // Also verify StorefrontScreen refreshes live on pack_mounted.
        await tester.pumpWidget(
          _wrapWithApp(
            StorefrontScreen(
              appState: state,
              store: OnlineStoreEntry(
                storeId: sellerId,
                sellerId: sellerId,
                storeName: 'StudioClean',
                peerStatus: 'online',
                packs: const <PackItem>[],
              ),
            ),
          ),
        );
        await tester.pumpAndSettle();
        expect(find.text('Fresh Clean DB Drop'), findsOneWidget);
      },
    );

    test(
      'Mount-Before-Open re-publishes mounted packs via POST /packs/publish and WS announce_pack',
      () async {
        SharedPreferences.setMockInitialValues(<String, Object>{
          AppState.mountedPacksKey: jsonEncode(<Map<String, dynamic>>[
            const MountedPack(
              packId: 'dddddddd-dddd-4ddd-8ddd-dddddddddddd',
              title: 'Mounted While Closed',
              artist: 'StudioClosed',
              mediaType: 'MUSIC',
              priceCents: 1500,
              folderPath: 'C:/tmp/closed_pack',
              tags: <String>['Lo-Fi'],
            ).toJson(),
          ]),
        });
        final prefs = await SharedPreferences.getInstance();

        var publishCalls = 0;
        final api = ApiClient(
          prefs: prefs,
          httpClient: MockClient((req) async {
            if (req.url.path == '/packs/publish' && req.method == 'POST') {
              publishCalls++;
              return http.Response(
                jsonEncode(<String, dynamic>{
                  'status': 'published',
                  'pack_id': 'dddddddd-dddd-4ddd-8ddd-dddddddddddd',
                  'media_type': 'MUSIC',
                  'tags': <String>['Lo-Fi'],
                }),
                200,
              );
            }
            if (req.url.path == '/stores/live' ||
                req.url.path == '/stores/online') {
              return http.Response(jsonEncode(<String, dynamic>{'stores': []}), 200);
            }
            return http.Response(
              jsonEncode(<String, dynamic>{
                'items': [],
                'stores': [],
                'available_tags': [],
              }),
              200,
            );
          }),
        );
        await api.signInWithUuid(
          userId: 'eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee',
          displayName: 'StudioClosed',
        );

        final wsSock = _ControllablePresenceSocket();
        final state = AppState(
          api: api,
          noticeStore: NoticeStore(prefs),
          playback: PlaybackController(backend: _NoopPlaybackBackend()),
          presence: PresenceClient(
            connector: (_, {headers}) async => wsSock,
          ),
          localNode: LocalNodeClient(isDesktopNodeSupportedOverride: false),
          prefs: prefs,
        );
        addTearDown(state.dispose);

        await state.setStoreOpen(true);

        expect(publishCalls, 1);
        final announceFrames = wsSock.sentFrames
            .map((s) => jsonDecode(s) as Map<String, dynamic>)
            .where((m) => m['type'] == 'announce_pack')
            .toList();
        expect(announceFrames, isNotEmpty);
        expect(
          announceFrames.first['pack_id'],
          'dddddddd-dddd-4ddd-8ddd-dddddddddddd',
        );
        expect(
          announceFrames.first['seller_id'],
          'eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee',
        );
      },
    );
  });
}
