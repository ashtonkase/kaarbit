import 'mounted_pack.dart';

class PullProgress {
  const PullProgress({
    this.jobId = 0,
    this.active = false,
    this.packId = '',
    this.packTitle = '',
    this.chunksDone = 0,
    this.chunksTotal = 0,
    this.downloadedBytes = 0,
    this.totalBytes = 0,
    this.percent = 0.0,
    this.speedKbps = 0.0,
    this.speedMbps = 0.0,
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
  final int downloadedBytes;
  final int totalBytes;
  final double percent;
  final double speedKbps;
  final double speedMbps;
  final int statusCode;
  final String statusMessage;
  final String finalPath;
  final bool succeeded;
  final bool failed;

  double get fraction {
    if (percent > 0.0) {
      return (percent / 100.0).clamp(0.0, 1.0);
    }
    if (totalBytes > 0 && downloadedBytes > 0) {
      return (downloadedBytes / totalBytes).clamp(0.0, 1.0);
    }
    if (chunksTotal <= 0) return active ? 0.0 : (succeeded ? 1.0 : 0.0);
    return (chunksDone / chunksTotal).clamp(0.0, 1.0);
  }

  double get effectivePercent {
    if (succeeded && !active) return 100.0;
    if (percent > 0.0) return percent.clamp(0.0, 100.0);
    return (fraction * 100.0).clamp(0.0, 100.0);
  }

  int get effectiveDownloadedBytes =>
      downloadedBytes > 0 ? downloadedBytes : chunksDone * 65536;

  int get effectiveTotalBytes =>
      totalBytes > 0 ? totalBytes : chunksTotal * 65536;

  bool get hasDeterminateProgress =>
      chunksTotal > 0 || totalBytes > 0 || percent > 0.0 || succeeded;

  String get formattedPercent => '${effectivePercent.round()}%';

  String get formattedSpeed {
    final mbps = speedMbps > 0.0 ? speedMbps : (speedKbps / 1024.0);
    if (mbps >= 1.0) {
      return '${mbps.toStringAsFixed(1)} MB/s';
    }
    if (speedKbps > 0.0) {
      return '${speedKbps.toStringAsFixed(0)} KB/s';
    }
    return '';
  }

  String get formattedBytesProgress {
    final tot = effectiveTotalBytes;
    if (tot <= 0) return '';
    String fmt(int b) {
      if (b >= 1024 * 1024) {
        return '${(b / (1024 * 1024)).toStringAsFixed(1)} MB';
      }
      if (b >= 1024) {
        return '${(b / 1024).toStringAsFixed(0)} KB';
      }
      return '$b B';
    }

    return '${fmt(effectiveDownloadedBytes)} / ${fmt(tot)}';
  }

  String formattedInlineLabel({String prefix = 'Downloading'}) {
    if (!hasDeterminateProgress) {
      return '$prefix...';
    }
    final parts = <String>['$prefix... $formattedPercent'];
    if (formattedSpeed.isNotEmpty) {
      parts.add(formattedSpeed);
    }
    return parts.join(' • ');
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
    int? downloadedBytes,
    int? totalBytes,
    double? percent,
    double? speedKbps,
    double? speedMbps,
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
      downloadedBytes: downloadedBytes ?? this.downloadedBytes,
      totalBytes: totalBytes ?? this.totalBytes,
      percent: percent ?? this.percent,
      speedKbps: speedKbps ?? this.speedKbps,
      speedMbps: speedMbps ?? this.speedMbps,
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
    final chunksDone = (json['chunks_done'] as num?)?.toInt() ?? 0;
    final chunksTotal = (json['chunks_total'] as num?)?.toInt() ?? 0;
    final downloadedBytes = (json['downloaded_bytes'] as num?)?.toInt() ?? 0;
    final totalBytes = (json['total_bytes'] as num?)?.toInt() ?? 0;
    final speedKbps = (json['speed_kbps'] as num?)?.toDouble() ?? 0.0;
    final speedMbps = (json['speed_mbps'] as num?)?.toDouble() ??
        (speedKbps > 0.0 ? speedKbps / 1024.0 : 0.0);
    final rawPercent = (json['percent'] as num?)?.toDouble() ??
        (chunksTotal > 0 ? (chunksDone * 100.0 / chunksTotal) : 0.0);
    return PullProgress(
      jobId: (json['job_id'] as num?)?.toInt() ?? 0,
      active: json['active'] == true,
      packId: (json['pack_id'] as String?) ?? '',
      packTitle: packTitle,
      chunksDone: chunksDone,
      chunksTotal: chunksTotal,
      downloadedBytes: downloadedBytes,
      totalBytes: totalBytes,
      percent: rawPercent.clamp(0.0, 100.0),
      speedKbps: speedKbps,
      speedMbps: speedMbps,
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
