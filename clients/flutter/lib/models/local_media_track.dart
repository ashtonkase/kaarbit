class LocalMediaTrack {
  const LocalMediaTrack({
    required this.packId,
    required this.fileName,
    required this.relativePath,
    required this.packTitle,
    required this.artist,
    required this.fullPath,
    required this.sizeBytes,
    required this.isVideo,
  });

  final String packId;
  final String fileName;
  final String relativePath;
  final String packTitle;
  final String artist;
  final String fullPath;
  final int sizeBytes;
  final bool isVideo;

  String get displayName => relativePath.isNotEmpty ? relativePath : fileName;
}
