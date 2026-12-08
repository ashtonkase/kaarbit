import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:math';

import 'package:http/http.dart' as http;

import '../models/node_models.dart';
import '../models/relay_models.dart';

class LocalNodeException implements Exception {
  const LocalNodeException(
    this.message, {
    this.statusCode,
    this.errorCode,
    this.reason,
  });

  final String message;
  final int? statusCode;
  final String? errorCode;
  final String? reason;

  bool get isSessionInvalidated =>
      statusCode == 401 || errorCode == 'session_invalidated';

  @override
  String toString() => message;
}

typedef NodeEventsConnector = Future<WebSocket> Function(String wsUrl);

/// Manages the lifecycle and localhost HTTP/WS bridge to `kaarbit-node.exe`
/// on Windows Desktop. On Android / mobile, `isDesktopNodeSupported` is false
/// and all methods degrade gracefully.
class LocalNodeClient {
  LocalNodeClient({
    http.Client? httpClient,
    NodeEventsConnector? wsConnector,
    bool? isDesktopNodeSupportedOverride,
    String? baseUrl,
    String? authToken,
    this.preferredPort = 18080,
  })  : _http = httpClient ?? http.Client(),
        _wsConnector = wsConnector ?? ((url) => WebSocket.connect(url)),
        _desktopOverride = isDesktopNodeSupportedOverride,
        _baseUrl = baseUrl ?? (Platform.environment['KAARBIT_NODE_URL'] ?? ''),
        _authToken =
            authToken ?? (Platform.environment['KAARBIT_NODE_TOKEN'] ?? '');

  final http.Client _http;
  final NodeEventsConnector _wsConnector;
  final bool? _desktopOverride;
  final int preferredPort;

  String _baseUrl;
  String _authToken;
  Process? _process;
  StreamSubscription<String>? _stdoutSub;
  Future<bool>? _startingFuture;
  bool _disposed = false;
  void Function(String reason)? onSessionInvalidated;

  bool get isDesktopNodeSupported =>
      _desktopOverride ?? Platform.isWindows;

  bool get isConnected =>
      isDesktopNodeSupported && _baseUrl.isNotEmpty && _authToken.isNotEmpty;

  String get baseUrl => _baseUrl;
  String get authToken => _authToken;

  Map<String, String> get _headers => <String, String>{
        'Content-Type': 'application/json',
        'Accept': 'application/json',
        'Authorization': 'Bearer $_authToken',
        'X-Node-Token': _authToken,
      };

  Future<bool> ensureStartedAndConfigured({
    required String serverUrl,
    required String userId,
    required String userHandle,
    required String downloadDir,
    String storeIconB64 = '',
  }) async {
    if (!isDesktopNodeSupported || _disposed || userId.trim().isEmpty) {
      return false;
    }

    if (!isConnected) {
      final started = await _ensureProcessRunning();
      if (!started) {
        return false;
      }
    }

    try {
      await configure(
        serverUrl: serverUrl,
        userId: userId,
        userHandle: userHandle,
        downloadDir: downloadDir,
        storeIconB64: storeIconB64,
      );
      return true;
    } catch (_) {
      return false;
    }
  }

  Future<bool> _ensureProcessRunning() async {
    if (isConnected) return true;
    if (_startingFuture != null) return _startingFuture!;

    final completer = Completer<bool>();
    _startingFuture = completer.future;

    try {
      final exePath = resolveNodeExecutablePath();
      if (exePath == null) {
        completer.complete(false);
        return false;
      }

      final token = _authToken.isNotEmpty ? _authToken : _generateSessionToken();
      final exeFile = File(exePath);
      final proc = await Process.start(
        exePath,
        <String>[
          '--port',
          '$preferredPort',
          '--allow-ephemeral-fallback',
          '--token',
          token,
          '--parent-pid',
          '$pid',
        ],
        workingDirectory: exeFile.parent.path,
      );
      _process = proc;

      final readyCompleter = Completer<bool>();
      final timer = Timer(const Duration(seconds: 8), () {
        if (!readyCompleter.isCompleted) {
          readyCompleter.complete(false);
        }
      });

      _stdoutSub = proc.stdout
          .transform(utf8.decoder)
          .transform(const LineSplitter())
          .listen(
        (line) {
          if (line.startsWith('KAARBIT_NODE_READY ')) {
            try {
              final jsonPart = line.substring('KAARBIT_NODE_READY '.length);
              final decoded = jsonDecode(jsonPart) as Map<String, dynamic>;
              final host = (decoded['host'] as String?) ?? '127.0.0.1';
              final port = (decoded['port'] as num?)?.toInt() ?? preferredPort;
              final tok = (decoded['token'] as String?) ?? token;
              _baseUrl = 'http://$host:$port';
              _authToken = tok;
              if (!readyCompleter.isCompleted) {
                readyCompleter.complete(true);
              }
            } catch (_) {
              if (!readyCompleter.isCompleted) {
                readyCompleter.complete(false);
              }
            }
          }
        },
        onDone: () {
          if (!readyCompleter.isCompleted) {
            readyCompleter.complete(false);
          }
        },
      );

      proc.exitCode.then((_) {
        if (!readyCompleter.isCompleted) {
          readyCompleter.complete(false);
        }
        _process = null;
      });

      final ok = await readyCompleter.future;
      timer.cancel();
      if (!ok) {
        await shutdown();
      }
      completer.complete(ok);
      return ok;
    } catch (_) {
      completer.complete(false);
      return false;
    } finally {
      _startingFuture = null;
    }
  }

  static String? resolveNodeExecutablePath() {
    final envPath = Platform.environment['KAARBIT_NODE_EXE'];
    if (envPath != null && envPath.trim().isNotEmpty) {
      final f = File(envPath.trim());
      if (f.existsSync()) return f.path;
    }

    final exeDir = File(Platform.resolvedExecutable).parent.path;
    final candidates = <String>[
      '$exeDir${Platform.pathSeparator}node${Platform.pathSeparator}kaarbit-node.exe',
      '$exeDir${Platform.pathSeparator}kaarbit-node.exe',
    ];

    for (final base in <String>[exeDir, Directory.current.path]) {
      var dir = Directory(base);
      for (var i = 0; i < 8; i++) {
        candidates.add(
          '${dir.path}${Platform.pathSeparator}build${Platform.pathSeparator}msvc-v145'
          '${Platform.pathSeparator}clients${Platform.pathSeparator}node'
          '${Platform.pathSeparator}Release${Platform.pathSeparator}kaarbit-node.exe',
        );
        candidates.add(
          '${dir.path}${Platform.pathSeparator}build${Platform.pathSeparator}msvc-v145'
          '${Platform.pathSeparator}clients${Platform.pathSeparator}node'
          '${Platform.pathSeparator}Debug${Platform.pathSeparator}kaarbit-node.exe',
        );
        final parent = dir.parent;
        if (parent.path == dir.path) break;
        dir = parent;
      }
    }

    for (final c in candidates) {
      if (File(c).existsSync()) {
        return c;
      }
    }
    return null;
  }

  Future<NodeStatus> fetchStatus() async {
    final data = await _getJson('/node/status');
    return NodeStatus.fromJson(data);
  }

  Future<NodeStatus> configure({
    required String serverUrl,
    required String userId,
    required String userHandle,
    required String downloadDir,
    String storeIconB64 = '',
  }) async {
    final data = await _postJson('/node/configure', <String, dynamic>{
      'server_url': serverUrl,
      'user_id': userId,
      'user_handle': userHandle,
      'download_dir': downloadDir,
      if (storeIconB64.isNotEmpty) 'store_icon_b64': storeIconB64,
    });
    return NodeStatus.fromJson(data);
  }

  Future<NodeStatus> openStore({String storeIconB64 = ''}) async {
    final data = await _postJson('/node/store/open', <String, dynamic>{
      if (storeIconB64.isNotEmpty) 'store_icon_b64': storeIconB64,
    });
    return NodeStatus.fromJson(data);
  }

  Future<NodeStatus> closeStore() async {
    final data = await _postJson('/node/store/close', const <String, dynamic>{});
    return NodeStatus.fromJson(data);
  }

  Future<Map<String, dynamic>> mountPack({
    required String packId,
    required String folderPath,
    required String title,
    required String artist,
    required int priceCents,
    required String mediaType,
    required List<String> tags,
    String description = '',
    String coverArtPath = '',
    String coverArtB64 = '',
    String trailerFilePath = '',
    String previewTrackRelPath = '',
    String seriesId = '',
    int episodeNumber = 0,
  }) async {
    return _postJson(
      '/node/packs/mount',
      <String, dynamic>{
        'pack_id': packId,
        'folder_path': folderPath,
        'title': title,
        'artist': artist,
        'price_cents': priceCents,
        'description': description,
        'media_type': mediaType,
        'trailer_file_path': trailerFilePath,
        'cover_art_path': coverArtPath,
        'cover_art_b64': coverArtB64,
        'tags': tags,
        'preview_track_rel_path': previewTrackRelPath,
        'series_id': seriesId,
        'episode_number': episodeNumber,
      },
      timeout: const Duration(minutes: 2),
    );
  }

  Future<Map<String, dynamic>> unmountPack(String packId) async {
    return _postJson(
      '/node/packs/unmount',
      <String, dynamic>{'pack_id': packId},
    );
  }

  Future<Map<String, dynamic>> updatePack({
    required String packId,
    String? title,
    String? artist,
    int? priceCents,
    String? description,
    String? coverArtPath,
    String? coverArtB64,
    List<String>? tags,
    String? previewTrackRelPath,
    String? trailerFilePath,
    String? seriesId,
    int? episodeNumber,
  }) async {
    return _putJson(
      '/node/packs/${Uri.encodeComponent(packId)}',
      <String, dynamic>{
        'pack_id': packId,
        'title': ?title,
        'artist': ?artist,
        'price_cents': ?priceCents,
        'description': ?description,
        'cover_art_path': ?coverArtPath,
        'cover_art_b64': ?coverArtB64,
        'tags': ?tags,
        'preview_track_rel_path': ?previewTrackRelPath,
        'trailer_file_path': ?trailerFilePath,
        'series_id': ?seriesId,
        'episode_number': ?episodeNumber,
      },
      timeout: const Duration(minutes: 2),
    );
  }

  Future<void> dismissDownload({
    String jobId = '',
    String packId = '',
  }) async {
    final id = jobId.isNotEmpty ? jobId : packId;
    final path = id.isEmpty
        ? '/node/downloads/dismiss'
        : '/node/downloads/${Uri.encodeComponent(id)}/dismiss';
    await _postJson(path, const <String, dynamic>{});
  }

  Future<PullProgress> startDownload({
    required String packId,
    String mode = 'receipt',
    Map<String, dynamic>? receiptToken,
    String sellerId = '',
    int amountCents = 0,
    String packTitle = '',
    String downloadDir = '',
  }) async {
    final data = await _postJson('/node/packs/download', <String, dynamic>{
      'pack_id': packId,
      'mode': mode,
      if (receiptToken != null && receiptToken.isNotEmpty)
        'receipt_token_json': jsonEncode(receiptToken),
      if (sellerId.isNotEmpty) 'seller_id': sellerId,
      if (amountCents > 0) 'amount_cents': amountCents,
      if (packTitle.isNotEmpty) 'pack_title': packTitle,
      if (downloadDir.isNotEmpty) 'download_dir': downloadDir,
    });
    final rawPull = data['pull_progress'];
    return rawPull is Map<String, dynamic>
        ? PullProgress.fromJson(rawPull, packTitle: packTitle)
        : PullProgress(active: true, packId: packId, packTitle: packTitle);
  }

  Future<NodeStatus> toggleRelay({
    required bool enabled,
    required int maxUploadKbps,
    required int maxCacheGb,
  }) async {
    await _postJson('/node/relay/toggle', <String, dynamic>{
      'enabled': enabled,
      'max_upload_kbps': maxUploadKbps,
      'max_cache_gb': maxCacheGb,
    });
    return fetchStatus();
  }

  Future<WatermarkCheckResult> verifyWatermark(String filePath) async {
    final data = await _postJson('/node/watermark/verify', <String, dynamic>{
      'file_path': filePath,
    });
    return WatermarkCheckResult(
      checked: data['checked'] == true,
      verified: data['verified'] == true,
      filePath: (data['file_path'] as String?) ?? filePath,
      receiptId: (data['receipt_id'] as String?) ?? '',
      detail: (data['detail'] as String?) ?? '',
    );
  }

  Future<WebSocket?> connectEventsSocket() async {
    if (!isConnected) return null;
    final wsBase = _baseUrl.startsWith('https://')
        ? 'wss://${_baseUrl.substring(8)}'
        : (_baseUrl.startsWith('http://')
            ? 'ws://${_baseUrl.substring(7)}'
            : _baseUrl);
    final url = '$wsBase/node/events?token=${Uri.encodeQueryComponent(_authToken)}';
    try {
      return await _wsConnector(url).timeout(const Duration(seconds: 4));
    } catch (_) {
      return null;
    }
  }

  Future<void> resetIdentity() async {
    if (!isConnected) return;
    try {
      await _postJson('/node/reset', const <String, dynamic>{});
    } catch (_) {}
  }

  Future<void> shutdown() async {
    final proc = _process;
    _process = null;
    if (isConnected) {
      try {
        await _http
            .post(
              Uri.parse('$_baseUrl/node/shutdown'),
              headers: _headers,
              body: '{}',
            )
            .timeout(const Duration(milliseconds: 600));
      } catch (_) {}
    }
    await _stdoutSub?.cancel();
    _stdoutSub = null;
    if (proc != null) {
      try {
        await proc.exitCode.timeout(const Duration(milliseconds: 800));
      } catch (_) {
        proc.kill();
      }
    }
  }

  Future<void> dispose() async {
    _disposed = true;
    await shutdown();
    _http.close();
  }

  Future<Map<String, dynamic>> _getJson(String path) async {
    if (!isConnected) {
      throw const LocalNodeException('Local kaarbit-node is not connected.');
    }
    final res = await _http
        .get(Uri.parse('$_baseUrl$path'), headers: _headers)
        .timeout(const Duration(seconds: 10));
    return _decode(res);
  }

  Future<Map<String, dynamic>> _postJson(
    String path,
    Map<String, dynamic> body, {
    Duration timeout = const Duration(seconds: 15),
  }) async {
    if (!isConnected) {
      throw const LocalNodeException('Local kaarbit-node is not connected.');
    }
    final res = await _http
        .post(
          Uri.parse('$_baseUrl$path'),
          headers: _headers,
          body: jsonEncode(body),
        )
        .timeout(timeout);
    return _decode(res);
  }

  Future<Map<String, dynamic>> _putJson(
    String path,
    Map<String, dynamic> body, {
    Duration timeout = const Duration(seconds: 15),
  }) async {
    if (!isConnected) {
      throw const LocalNodeException('Local kaarbit-node is not connected.');
    }
    final res = await _http
        .put(
          Uri.parse('$_baseUrl$path'),
          headers: _headers,
          body: jsonEncode(body),
        )
        .timeout(timeout);
    return _decode(res);
  }

  Map<String, dynamic> _decode(http.Response res) {
    Map<String, dynamic> decoded = const <String, dynamic>{};
    if (res.body.isNotEmpty) {
      try {
        final raw = jsonDecode(res.body);
        if (raw is Map<String, dynamic>) {
          decoded = raw;
        }
      } catch (_) {}
    }
    if (res.statusCode < 200 || res.statusCode >= 300) {
      final errorCode = decoded['error'] as String?;
      final reason = decoded['reason'] as String?;
      final detail = (decoded['detail'] as String?) ??
          errorCode ??
          'Local node HTTP ${res.statusCode}';
      if (res.statusCode == 401 || errorCode == 'session_invalidated') {
        onSessionInvalidated?.call(reason ?? errorCode ?? 'session_invalidated');
      }
      throw LocalNodeException(
        detail,
        statusCode: res.statusCode,
        errorCode: errorCode,
        reason: reason,
      );
    }
    return decoded;
  }

  static String _generateSessionToken() {
    final rng = Random.secure();
    final bytes = List<int>.generate(32, (_) => rng.nextInt(256));
    return bytes.map((b) => b.toRadixString(16).padLeft(2, '0')).join();
  }
}
