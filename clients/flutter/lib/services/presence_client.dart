import 'dart:async';
import 'dart:convert';
import 'dart:io';

import '../models/mounted_pack.dart';

/// Minimal WebSocket transport abstraction so `PresenceClient` uses real
/// `dart:io` WebSockets in production and can be verified deterministically in tests.
abstract class PresenceSocket {
  Stream<dynamic> get stream;
  bool get isClosed;
  void sendText(String text);
  Future<void> close();
}

class IoPresenceSocket implements PresenceSocket {
  IoPresenceSocket(this._ws);

  final WebSocket _ws;
  bool _closed = false;

  @override
  Stream<dynamic> get stream => _ws;

  @override
  bool get isClosed => _closed || _ws.readyState != WebSocket.open;

  @override
  void sendText(String text) {
    if (!isClosed) {
      _ws.add(text);
    }
  }

  @override
  Future<void> close() async {
    _closed = true;
    await _ws.close();
  }
}

typedef PresenceSocketConnector = Future<PresenceSocket> Function(
  String wsUrl, {
  Map<String, dynamic>? headers,
});

Future<PresenceSocket> defaultPresenceSocketConnector(
  String wsUrl, {
  Map<String, dynamic>? headers,
}) async {
  final ws = await WebSocket.connect(wsUrl, headers: headers)
      .timeout(const Duration(seconds: 6));
  return IoPresenceSocket(ws);
}

/// Real WebSocket `/ws` Presence Client mirroring `libcore/src/p2p_session.cpp`
/// and `server/src/ws_presence.cpp`:
/// - `register` (`{type: "register", peer_id, role}`)
/// - `heartbeat` (`{type: "heartbeat", store_id, seller_id, store_name, store_icon_b64}`)
/// - `store_close` (`{type: "store_close", store_id}`)
/// - `announce_pack` (`{type: "announce_pack", pack_id, role, ...}`)
/// - `unannounce_pack` (`{type: "unannounce_pack", pack_id, role}`)
class PresenceClient {
  PresenceClient({
    PresenceSocketConnector? connector,
    this.heartbeatInterval = const Duration(seconds: 15),
  }) : _connector = connector ?? defaultPresenceSocketConnector;

  final PresenceSocketConnector _connector;
  final Duration heartbeatInterval;

  PresenceSocket? _socket;
  StreamSubscription<dynamic>? _sub;
  Timer? _heartbeatTimer;

  bool _storeOpen = false;
  String _wsUrl = '';
  String _peerId = '';
  String _storeName = '';
  String _storeIconB64 = '';

  final StreamController<Map<String, dynamic>> _eventsController =
      StreamController<Map<String, dynamic>>.broadcast();

  void Function(String reason)? onSessionInvalidated;

  Stream<Map<String, dynamic>> get events => _eventsController.stream;
  bool get isConnected => _socket != null && !_socket!.isClosed;
  bool get isStoreOpen => _storeOpen;

  static String deriveWsUrl(String httpBaseUrl) {
    var trimmed = httpBaseUrl.trim();
    while (trimmed.endsWith('/')) {
      trimmed = trimmed.substring(0, trimmed.length - 1);
    }
    if (trimmed.startsWith('https://')) {
      return 'wss://${trimmed.substring(8)}/ws';
    }
    if (trimmed.startsWith('http://')) {
      return 'ws://${trimmed.substring(7)}/ws';
    }
    if (trimmed.startsWith('ws://') || trimmed.startsWith('wss://')) {
      return trimmed.endsWith('/ws') ? trimmed : '$trimmed/ws';
    }
    return 'ws://$trimmed/ws';
  }

  Future<bool> ensureConnected({
    required String wsUrl,
    required String peerId,
    String role = 'buyer',
  }) async {
    if (peerId.trim().isEmpty || wsUrl.trim().isEmpty) return false;

    if (isConnected && _wsUrl == wsUrl && _peerId == peerId) {
      return true;
    }

    await disconnect(sendStoreClose: false);

    try {
      final sock = await _connector(
        wsUrl,
        headers: <String, dynamic>{
          'X-User-Id': peerId,
          'Authorization': 'Bearer $peerId',
        },
      );
      _socket = sock;
      _wsUrl = wsUrl;
      _peerId = peerId;

      _sub = sock.stream.listen(
        _onInboundFrame,
        onError: (_) => _handleSocketClosed(),
        onDone: _handleSocketClosed,
      );

      _sendJson(<String, dynamic>{
        'type': 'register',
        'peer_id': peerId,
        'role': role,
      });
      return true;
    } catch (_) {
      _socket = null;
      return false;
    }
  }

  /// Mirrors `NodeEngine::seller_set_store_open` in `libcore/src/p2p_session.cpp`.
  Future<void> setStoreOpen({
    required bool open,
    required String wsUrl,
    required String userId,
    required String storeName,
    String storeIconB64 = '',
    List<MountedPack> mountedPacks = const <MountedPack>[],
  }) async {
    _storeName = storeName;
    _storeIconB64 = storeIconB64;

    if (open) {
      final ok = await ensureConnected(
        wsUrl: wsUrl,
        peerId: userId,
        role: 'seller',
      );
      if (!ok) {
        _storeOpen = false;
        throw StateError('Unable to connect WebSocket presence at $wsUrl');
      }
      _storeOpen = true;
      _sendHeartbeat(userId);
      for (final pack in mountedPacks) {
        announceMountedPack(pack);
      }
      _heartbeatTimer?.cancel();
      _heartbeatTimer = Timer.periodic(heartbeatInterval, (_) {
        if (_storeOpen && isConnected) {
          _sendHeartbeat(userId);
        }
      });
    } else {
      _heartbeatTimer?.cancel();
      _heartbeatTimer = null;
      _storeOpen = false;
      if (isConnected) {
        _sendJson(<String, dynamic>{
          'type': 'store_close',
          'store_id': userId,
        });
      }
    }
  }

  void announceMountedPack(MountedPack pack) {
    if (!_storeOpen || !isConnected) return;

    if (pack.trailerPackId.isNotEmpty) {
      _sendJson(<String, dynamic>{
        'type': 'announce_pack',
        'pack_id': pack.trailerPackId,
        'peer_id': _peerId,
        'seller_id': _peerId,
        'store_id': _peerId,
        if (_storeName.isNotEmpty) 'store_name': _storeName,
        'role': 'seller',
        'title':
            '${pack.title} (${pack.isMovie ? 'Trailer' : '30s Preview'})',
        'artist': pack.artist,
        'media_type': pack.mediaType,
        'is_trailer': true,
        'trailer_pack_id': '',
        'cover_art_b64': pack.coverArtB64,
        'price_cents': 0,
        'file_name': pack.trailerFilePath.isNotEmpty
            ? pack.trailerFilePath.split(RegExp(r'[/\\]')).last
            : pack.firstFileName,
        'file_count': 1,
        'track_names': <String>[],
        'tags': pack.tags,
      });
    }

    _sendJson(<String, dynamic>{
      'type': 'announce_pack',
      'pack_id': pack.packId,
      'peer_id': _peerId,
      'seller_id': _peerId,
      'store_id': _peerId,
      if (_storeName.isNotEmpty) 'store_name': _storeName,
      'role': 'seller',
      'title': pack.title,
      'artist': pack.artist,
      'media_type': pack.mediaType,
      'is_trailer': false,
      'trailer_pack_id': pack.trailerPackId,
      'cover_art_b64': pack.coverArtB64,
      'price_cents': pack.priceCents,
      if (pack.description.isNotEmpty) 'description': pack.description,
      if (pack.previewTrackRelPath.isNotEmpty)
        'preview_track_rel_path': pack.previewTrackRelPath,
      'file_name': pack.firstFileName,
      'file_count': pack.mediaFiles.isEmpty ? 1 : pack.mediaFiles.length,
      'track_names': pack.trackNames,
      'tags': pack.tags,
    });
  }

  void unannounceMountedPack(MountedPack pack) {
    if (!isConnected) return;
    _sendJson(<String, dynamic>{
      'type': 'unannounce_pack',
      'pack_id': pack.packId,
      'role': 'seller',
    });
    if (pack.trailerPackId.isNotEmpty) {
      _sendJson(<String, dynamic>{
        'type': 'unannounce_pack',
        'pack_id': pack.trailerPackId,
        'role': 'seller',
      });
    }
  }

  /// Mirrors `NodeEngine::relay_configure` in `libcore/src/p2p_session.cpp`.
  Future<void> configureRelay({
    required bool enabled,
    required String wsUrl,
    required String userId,
    required List<String> cachedPackIds,
  }) async {
    if (enabled) {
      final ok = await ensureConnected(
        wsUrl: wsUrl,
        peerId: userId,
        role: _storeOpen ? 'seller' : 'relay',
      );
      if (!ok) {
        throw StateError('Unable to connect WebSocket presence for Relay at $wsUrl');
      }
      for (final pid in cachedPackIds) {
        _sendJson(<String, dynamic>{
          'type': 'announce_pack',
          'pack_id': pid,
          'role': 'relay',
        });
      }
    } else if (isConnected) {
      _sendJson(<String, dynamic>{
        'type': 'unannounce_pack',
        'pack_id': '',
        'role': 'relay',
      });
    }
  }

  Future<void> disconnect({bool sendStoreClose = true}) async {
    _heartbeatTimer?.cancel();
    _heartbeatTimer = null;
    if (sendStoreClose && _storeOpen && isConnected && _peerId.isNotEmpty) {
      _sendJson(<String, dynamic>{
        'type': 'store_close',
        'store_id': _peerId,
      });
    }
    _storeOpen = false;
    await _sub?.cancel();
    _sub = null;
    final sock = _socket;
    _socket = null;
    if (sock != null) {
      try {
        await sock.close();
      } catch (_) {}
    }
  }

  void _sendHeartbeat(String userId) {
    _sendJson(<String, dynamic>{
      'type': 'heartbeat',
      'store_id': userId,
      'seller_id': userId,
      'store_name': _storeName,
      'store_icon_b64': _storeIconB64,
    });
  }

  void _sendJson(Map<String, dynamic> payload) {
    final sock = _socket;
    if (sock == null || sock.isClosed) return;
    sock.sendText(jsonEncode(payload));
  }

  void _onInboundFrame(dynamic raw) {
    if (raw is! String || raw.isEmpty) return;
    try {
      final decoded = jsonDecode(raw);
      if (decoded is Map<String, dynamic>) {
        final type = decoded['type'] as String? ?? '';
        final status = decoded['status'] as String? ?? '';
        final error = decoded['error'] as String? ?? '';
        if ((type == 'error' &&
                (status == 'session_invalidated' ||
                    error == 'session_invalidated')) ||
            type == 'session_invalidated') {
          onSessionInvalidated?.call(
            (decoded['reason'] as String?) ?? 'user_not_found',
          );
        }
        _eventsController.add(decoded);
      }
    } catch (_) {}
  }

  void _handleSocketClosed() {
    _heartbeatTimer?.cancel();
    _heartbeatTimer = null;
    _socket = null;
  }

  Future<void> dispose() async {
    await disconnect(sendStoreClose: true);
    await _eventsController.close();
  }
}
