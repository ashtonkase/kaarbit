import 'dart:io';

class PackMediaFile {
  const PackMediaFile({
    required this.relativePath,
    required this.sizeBytes,
    this.fullPath = '',
  });

  final String relativePath;
  final int sizeBytes;
  final String fullPath;

  Map<String, dynamic> toJson() => <String, dynamic>{
        'relative_path': relativePath,
        'size_bytes': sizeBytes,
        if (fullPath.isNotEmpty) 'full_path': fullPath,
      };

  factory PackMediaFile.fromJson(Map<String, dynamic> json) {
    return PackMediaFile(
      relativePath: (json['relative_path'] as String?) ?? '',
      sizeBytes: (json['size_bytes'] as num?)?.toInt() ?? 0,
      fullPath: (json['full_path'] as String?) ?? '',
    );
  }
}

class MountedPack {
  const MountedPack({
    required this.packId,
    required this.title,
    required this.artist,
    required this.mediaType,
    required this.priceCents,
    required this.folderPath,
    this.description = '',
    this.coverArtPath = '',
    this.coverArtB64 = '',
    this.trailerPackId = '',
    this.trailerFilePath = '',
    this.previewTrackRelPath = '',
    this.tags = const <String>[],
    this.seriesId = '',
    this.episodeNumber = 0,
    this.mediaFiles = const <PackMediaFile>[],
  });

  final String packId;
  final String title;
  final String artist;
  final String mediaType;
  final int priceCents;
  final String folderPath;
  final String description;
  final String coverArtPath;
  final String coverArtB64;
  final String trailerPackId;
  final String trailerFilePath;
  final String previewTrackRelPath;
  final List<String> tags;
  final String seriesId;
  final int episodeNumber;
  final List<PackMediaFile> mediaFiles;

  bool get isMovie => mediaType.toUpperCase() == 'MOVIE';

  String get folderName {
    if (folderPath.isEmpty) return packId;
    final norm = folderPath.replaceAll('\\', '/');
    final trimmed = norm.endsWith('/') && norm.length > 1
        ? norm.substring(0, norm.length - 1)
        : norm;
    final idx = trimmed.lastIndexOf('/');
    if (idx >= 0 && idx + 1 < trimmed.length) {
      return trimmed.substring(idx + 1);
    }
    return trimmed.isNotEmpty ? trimmed : packId;
  }

  String get firstFileName =>
      mediaFiles.isNotEmpty ? mediaFiles.first.relativePath : '';

  List<String> get trackNames =>
      mediaFiles.map((f) => f.relativePath).toList(growable: false);

  String resolveTrackFullPath(PackMediaFile file) {
    if (file.fullPath.isNotEmpty) return file.fullPath;
    if (folderPath.isEmpty) return file.relativePath;
    final f = File(folderPath);
    if (f.existsSync()) return folderPath;
    final sep = Platform.pathSeparator;
    final cleanFolder = folderPath.endsWith(sep)
        ? folderPath.substring(0, folderPath.length - 1)
        : folderPath;
    return '$cleanFolder$sep${file.relativePath.replaceAll('/', sep)}';
  }

  Map<String, dynamic> toJson() => <String, dynamic>{
        'pack_id': packId,
        'title': title,
        'artist': artist,
        'media_type': mediaType,
        'price_cents': priceCents,
        'folder_path': folderPath,
        'description': description,
        'cover_art_path': coverArtPath,
        'cover_art_b64': coverArtB64,
        'trailer_pack_id': trailerPackId,
        'trailer_file_path': trailerFilePath,
        'preview_track_rel_path': previewTrackRelPath,
        'tags': tags,
        'series_id': seriesId,
        'episode_number': episodeNumber,
        'media_files': mediaFiles.map((f) => f.toJson()).toList(growable: false),
      };

  factory MountedPack.fromJson(Map<String, dynamic> json) {
    final rawFiles = json['media_files'] ?? json['files'];
    final files = rawFiles is List
        ? rawFiles
            .whereType<Map<String, dynamic>>()
            .map(PackMediaFile.fromJson)
            .toList(growable: false)
        : const <PackMediaFile>[];
    final rawTags = json['tags'];
    final tags = rawTags is List
        ? rawTags.whereType<String>().toList(growable: false)
        : const <String>[];
    return MountedPack(
      packId: (json['pack_id'] as String?) ?? '',
      title: (json['title'] as String?) ?? '',
      artist: (json['artist'] as String?) ?? '',
      mediaType: (json['media_type'] as String?) ?? 'MUSIC',
      priceCents: (json['price_cents'] as num?)?.toInt() ?? 0,
      folderPath: (json['folder_path'] as String?) ?? '',
      description: (json['description'] as String?) ?? '',
      coverArtPath: (json['cover_art_path'] as String?) ?? '',
      coverArtB64: (json['cover_art_b64'] as String?) ?? '',
      trailerPackId: (json['trailer_pack_id'] as String?) ?? '',
      trailerFilePath: (json['trailer_file_path'] as String?) ?? '',
      previewTrackRelPath: (json['preview_track_rel_path'] as String?) ?? '',
      tags: tags,
      seriesId: (json['series_id'] as String?) ?? '',
      episodeNumber: (json['episode_number'] as num?)?.toInt() ?? 0,
      mediaFiles: files,
    );
  }
}
