class RelayStats {
  const RelayStats({
    this.enabled = false,
    this.maxUploadKbps = 2000,
    this.maxCacheGb = 5,
    this.cachedBlobs = 0,
    this.cachedBytes = 0,
    this.cachedPackIds = const <String>[],
  });

  final bool enabled;
  final int maxUploadKbps;
  final int maxCacheGb;
  final int cachedBlobs;
  final int cachedBytes;
  final List<String> cachedPackIds;

  double get cachedMib => cachedBytes / (1024.0 * 1024.0);

  RelayStats copyWith({
    bool? enabled,
    int? maxUploadKbps,
    int? maxCacheGb,
    int? cachedBlobs,
    int? cachedBytes,
    List<String>? cachedPackIds,
  }) {
    return RelayStats(
      enabled: enabled ?? this.enabled,
      maxUploadKbps: maxUploadKbps ?? this.maxUploadKbps,
      maxCacheGb: maxCacheGb ?? this.maxCacheGb,
      cachedBlobs: cachedBlobs ?? this.cachedBlobs,
      cachedBytes: cachedBytes ?? this.cachedBytes,
      cachedPackIds: cachedPackIds ?? this.cachedPackIds,
    );
  }
}

class WatermarkCheckResult {
  const WatermarkCheckResult({
    required this.checked,
    required this.verified,
    required this.filePath,
    this.receiptId = '',
    this.detail = '',
  });

  final bool checked;
  final bool verified;
  final String filePath;
  final String receiptId;
  final String detail;
}

class EqualizerSettings {
  const EqualizerSettings({
    this.enabled = false,
    this.presetName = 'Flat',
    this.bandGainsDb = const <double>[0.0, 0.0, 0.0, 0.0, 0.0],
  });

  static const List<String> bandLabels = <String>[
    '60 Hz',
    '230 Hz',
    '910 Hz',
    '3.6 kHz',
    '14 kHz',
  ];

  static const Map<String, List<double>> presets = <String, List<double>>{
    'Flat': <double>[0.0, 0.0, 0.0, 0.0, 0.0],
    'Bass Boost': <double>[6.0, 4.0, 0.0, -1.0, 1.5],
    'Vocal': <double>[-2.0, 1.5, 4.5, 3.0, -1.0],
    'Electronic': <double>[5.0, 2.5, -1.5, 3.5, 5.0],
    'Cinematic': <double>[4.5, 2.0, 0.5, 2.0, 3.5],
  };

  final bool enabled;
  final String presetName;
  final List<double> bandGainsDb;

  EqualizerSettings copyWith({
    bool? enabled,
    String? presetName,
    List<double>? bandGainsDb,
  }) {
    return EqualizerSettings(
      enabled: enabled ?? this.enabled,
      presetName: presetName ?? this.presetName,
      bandGainsDb: bandGainsDb ?? this.bandGainsDb,
    );
  }
}
