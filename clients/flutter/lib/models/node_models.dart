import 'mounted_pack.dart';

class PullProgress {
  const PullProgress({
    this.jobId = 0,
    this.active = false,
    this.packId = '',
    this.packTitle = '',
    this.chunksDone = 0,
    this.chunksTotal = 0,
    this.speedKbps = 0.0,
    this.statusCode = 0,
    this.statusMessage = '',
    this.finalPath = '',
    this.succeeded = false,
    this.failed = false,
  });

  final int jobId;
  final bool active;
  final String packId;
  final String packTitle;
  final int chunksDone;
  final int chunksTotal;
  final double speedKbps;
  final int statusCode;
  final String statusMessage;
  final String finalPath;
  final bool succeeded;
  final bool failed;

  double get fraction {
    if (chunksTotal <= 0) return active ? 0.0 : (succeeded ? 1.0 : 0.0);
    return (chunksDone / chunksTotal).clamp(0.0, 1.0);
  }

  String get formattedSpeed {
    if (speedKbps <= 0.0) return '';
    if (speedKbps >= 1024.0) {
      return '${(speedKbps / 1024.0).toStringAsFixed(2)} MB/s';
    }
    return '${speedKbps.toStringAsFixed(1)} KB/s';
  }

  String get dismissKey {
    if (jobId > 0) return 'job:$jobId';
    return '$packId|$statusCode|$finalPath|$chunksDone|$chunksTotal|$succeeded|$failed';
  }

  PullProgress copyWith({
    int? jobId,
    bool? active,
    String? packId,
    String? packTitle,
    int? chunksDone,
    int? chunksTotal,
    double? speedKbps,
    int? statusCode,
    String? statusMessage,
    String? finalPath,
    bool? succeeded,
    bool? failed,
  }) {
    return PullProgress(
      jobId: jobId ?? this.jobId,
      active: active ?? this.active,
      packId: packId ?? this.packId,
      packTitle: packTitle ?? this.packTitle,
      chunksDone: chunksDone ?? this.chunksDone,
      chunksTotal: chunksTotal ?? this.chunksTotal,
      speedKbps: speedKbps ?? this.speedKbps,
      statusCode: statusCode ?? this.statusCode,
      statusMessage: statusMessage ?? this.statusMessage,
      finalPath: finalPath ?? this.finalPath,
      succeeded: succeeded ?? this.succeeded,
      failed: failed ?? this.failed,
    );
  }

  factory PullProgress.fromJson(
    Map<String, dynamic> json, {
    String packTitle = '',
  }) {
    return PullProgress(
      jobId: (json['job_id'] as num?)?.toInt() ?? 0,
      active: json['active'] == true,
      packId: (json['pack_id'] as String?) ?? '',
      packTitle: packTitle,
      chunksDone: (json['chunks_done'] as num?)?.toInt() ?? 0,
      chunksTotal: (json['chunks_total'] as num?)?.toInt() ?? 0,
      speedKbps: (json['speed_kbps'] as num?)?.toDouble() ?? 0.0,
      statusCode: (json['status_code'] as num?)?.toInt() ?? 0,
      statusMessage: (json['status_message'] as String?) ?? '',
      finalPath: (json['final_path'] as String?) ?? '',
      succeeded: json['succeeded'] == true,
      failed: json['failed'] == true,
    );
  }
}

class NodeStatus {
  const NodeStatus({
    this.configured = false,
    this.peerId = '',
    this.userId = '',
    this.userHandle = '',
    this.serverUrl = '',
    this.downloadDir = '',
    this.storeOpen = false,
    this.serverConnected = false,
    this.activeConnections = 0,
    this.relayEnabled = false,
    this.relayMaxUploadKbps = 2000,
    this.relayMaxCacheGb = 5,
    this.relayCachedBlobs = 0,
    this.relayCachedBytes = 0,
    this.mountedPacksCount = 0,
    this.mountedPacks = const <MountedPack>[],
    this.pullProgress = const PullProgress(),
  });

  final bool configured;
  final String peerId;
  final String userId;
  final String userHandle;
  final String serverUrl;
  final String downloadDir;
  final bool storeOpen;
  final bool serverConnected;
  final int activeConnections;
  final bool relayEnabled;
  final int relayMaxUploadKbps;
  final int relayMaxCacheGb;
  final int relayCachedBlobs;
  final int relayCachedBytes;
  final int mountedPacksCount;
  final List<MountedPack> mountedPacks;
  final PullProgress pullProgress;

  factory NodeStatus.fromJson(Map<String, dynamic> json) {
    final rawPull = json['pull_progress'];
    final rawMounted = json['mounted_packs'];
    final parsedMounted = rawMounted is List
        ? rawMounted
            .whereType<Map<String, dynamic>>()
            .map(MountedPack.fromJson)
            .where((m) => m.packId.isNotEmpty)
            .toList(growable: false)
        : const <MountedPack>[];
    return NodeStatus(
      configured: json['configured'] == true,
      peerId: (json['peer_id'] as String?) ?? '',
      userId: (json['user_id'] as String?) ?? '',
      userHandle: (json['user_handle'] as String?) ?? '',
      serverUrl: (json['server_url'] as String?) ?? '',
      downloadDir: (json['download_dir'] as String?) ?? '',
      storeOpen: json['store_open'] == true,
      serverConnected: json['server_connected'] == true,
      activeConnections: (json['active_connections'] as num?)?.toInt() ?? 0,
      relayEnabled: json['relay_enabled'] == true,
      relayMaxUploadKbps:
          (json['relay_max_upload_kbps'] as num?)?.toInt() ?? 2000,
      relayMaxCacheGb: (json['relay_max_cache_gb'] as num?)?.toInt() ?? 5,
      relayCachedBlobs: (json['relay_cached_blobs'] as num?)?.toInt() ?? 0,
      relayCachedBytes: (json['relay_cached_bytes'] as num?)?.toInt() ?? 0,
      mountedPacksCount: (json['mounted_packs_count'] as num?)?.toInt() ??
          parsedMounted.length,
      mountedPacks: parsedMounted,
      pullProgress: rawPull is Map<String, dynamic>
          ? PullProgress.fromJson(rawPull)
          : const PullProgress(),
    );
  }
}
