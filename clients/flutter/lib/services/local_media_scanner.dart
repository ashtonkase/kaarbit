import 'dart:convert';
import 'dart:io';

import 'package:path_provider/path_provider.dart';

import '../models/local_media_track.dart';
import '../models/mounted_pack.dart';

class RelayCacheScan {
  const RelayCacheScan({
    required this.cachedBlobs,
    required this.cachedBytes,
    required this.cachedPackIds,
  });

  final int cachedBlobs;
  final int cachedBytes;
  final List<String> cachedPackIds;
}

class LocalMediaScanner {
  LocalMediaScanner._();

  static const Set<String> audioExtensions = <String>{
    '.wav',
    '.flac',
    '.mp3',
    '.ogg',
    '.aac',
    '.m4a',
    '.aiff',
    '.aif',
    '.opus',
  };

  static const Set<String> videoExtensions = <String>{
    '.mp4',
    '.mov',
    '.mkv',
    '.webm',
    '.avi',
    '.m4v',
  };

  static bool isVideoPath(String path) {
    final ext = _lowerExtension(path);
    return videoExtensions.contains(ext);
  }

  static bool isSupportedMediaPath(String path) {
    final ext = _lowerExtension(path);
    return audioExtensions.contains(ext) || videoExtensions.contains(ext);
  }

  static String _lowerExtension(String path) {
    final dot = path.lastIndexOf('.');
    if (dot < 0 || dot + 1 >= path.length) return '';
    return path.substring(dot).toLowerCase();
  }

  static Future<String> resolveDefaultDownloadsDir() async {
    try {
      final sep = Platform.pathSeparator;
      if (Platform.isWindows) {
        final localAppData = Platform.environment['LOCALAPPDATA'] ?? '';
        if (localAppData.isNotEmpty) {
          final dir = Directory('$localAppData${sep}KAARBIT${sep}downloads');
          if (!dir.existsSync()) {
            dir.createSync(recursive: true);
          }
          return dir.path;
        }
      }
      final appSupport = await getApplicationSupportDirectory();
      final dir = Directory('${appSupport.path}${sep}downloads');
      if (!dir.existsSync()) {
        dir.createSync(recursive: true);
      }
      return dir.path;
    } catch (_) {
      return '';
    }
  }

  static Future<String> resolveRelayCacheDir() async {
    try {
      final sep = Platform.pathSeparator;
      if (Platform.isWindows) {
        final localAppData = Platform.environment['LOCALAPPDATA'] ?? '';
        if (localAppData.isNotEmpty) {
          return '$localAppData${sep}KAARBIT${sep}relay_cache';
        }
      }
      final appSupport = await getApplicationSupportDirectory();
      return '${appSupport.path}${sep}relay_cache';
    } catch (_) {
      return '';
    }
  }

  /// Mirrors `DesktopController::scan_supported_media_files`.
  static List<PackMediaFile> scanSupportedMediaFiles(String folderOrFilePath) {
    final trimmed = folderOrFilePath.trim();
    if (trimmed.isEmpty) return const <PackMediaFile>[];

    final entityType = FileSystemEntity.typeSync(trimmed);
    if (entityType == FileSystemEntityType.notFound) {
      return const <PackMediaFile>[];
    }

    if (entityType == FileSystemEntityType.file) {
      if (!isSupportedMediaPath(trimmed)) return const <PackMediaFile>[];
      final file = File(trimmed);
      final name = _fileName(trimmed);
      return <PackMediaFile>[
        PackMediaFile(
          relativePath: name,
          sizeBytes: file.lengthSync(),
          fullPath: file.path,
        ),
      ];
    }

    if (entityType != FileSystemEntityType.directory) {
      return const <PackMediaFile>[];
    }

    final rootDir = Directory(trimmed);
    final rootPrefix = _normalizePath(rootDir.path);
    final found = <PackMediaFile>[];
    try {
      for (final entity in rootDir.listSync(recursive: true, followLinks: false)) {
        if (entity is! File) continue;
        if (!isSupportedMediaPath(entity.path)) continue;
        final norm = _normalizePath(entity.path);
        var rel = norm.startsWith('$rootPrefix/')
            ? norm.substring(rootPrefix.length + 1)
            : _fileName(entity.path);
        if (rel.isEmpty) rel = _fileName(entity.path);
        var size = 0;
        try {
          size = entity.lengthSync();
        } catch (_) {}
        found.add(
          PackMediaFile(
            relativePath: rel,
            sizeBytes: size,
            fullPath: entity.path,
          ),
        );
      }
    } catch (_) {}

    found.sort((a, b) => naturalCompare(a.relativePath, b.relativePath));
    return found;
  }

  /// Mirrors `DesktopController::read_pack_manifest`.
  static Map<String, dynamic>? readPackManifest(String folderOrFilePath) {
    final trimmed = folderOrFilePath.trim();
    if (trimmed.isEmpty) return null;
    try {
      final type = FileSystemEntity.typeSync(trimmed);
      final dirPath = type == FileSystemEntityType.directory
          ? trimmed
          : File(trimmed).parent.path;
      final manifestFile = File('$dirPath${Platform.pathSeparator}pack_manifest.json');
      if (!manifestFile.existsSync()) return null;
      final decoded = jsonDecode(manifestFile.readAsStringSync());
      if (decoded is Map<String, dynamic>) return decoded;
    } catch (_) {}
    return null;
  }

  static void writePackManifestBestEffort(MountedPack pack) {
    final trimmed = pack.folderPath.trim();
    if (trimmed.isEmpty) return;
    try {
      final type = FileSystemEntity.typeSync(trimmed);
      if (type == FileSystemEntityType.notFound) return;
      final dirPath = type == FileSystemEntityType.directory
          ? trimmed
          : File(trimmed).parent.path;
      final manifestFile = File('$dirPath${Platform.pathSeparator}pack_manifest.json');
      const encoder = JsonEncoder.withIndent('  ');
      manifestFile.writeAsStringSync('${encoder.convert(pack.toJson())}\n');
    } catch (_) {}
  }

  /// Mirrors `DesktopController::rescan_library`: scans downloadsDir + mounted packs.
  static List<LocalMediaTrack> scanLibraryTracks({
    required String downloadsDir,
    required List<MountedPack> mountedPacks,
    required Set<String> archivedPackIds,
    required Map<String, ({String title, String artist})> metaLookup,
  }) {
    final found = <LocalMediaTrack>[];
    final seenPaths = <String>{};

    if (downloadsDir.trim().isNotEmpty) {
      final root = Directory(downloadsDir.trim());
      if (root.existsSync()) {
        final rootPrefix = _normalizePath(root.path);
        try {
          for (final entity in root.listSync(recursive: true, followLinks: false)) {
            if (entity is! File) continue;
            if (!isSupportedMediaPath(entity.path)) continue;
            final normFull = _normalizePath(entity.path);
            if (normFull.contains('/.part/') || !seenPaths.add(normFull)) {
              continue;
            }

            final rel = normFull.startsWith('$rootPrefix/')
                ? normFull.substring(rootPrefix.length + 1)
                : _fileName(entity.path);
            final segments = rel.split('/');
            final packId = segments.length > 1
                ? segments.first
                : _fileName(entity.parent.path);
            if (archivedPackIds.contains(packId)) continue;
            final relTrack = segments.length > 1
                ? segments.sublist(1).join('/')
                : _fileName(entity.path);

            final meta = metaLookup[packId];
            var size = 0;
            try {
              size = entity.lengthSync();
            } catch (_) {}
            found.add(
              LocalMediaTrack(
                packId: packId,
                fileName: _fileName(entity.path),
                relativePath: relTrack,
                packTitle: meta?.title ?? '',
                artist: meta?.artist ?? '',
                fullPath: entity.path,
                sizeBytes: size,
                isVideo: isVideoPath(entity.path),
              ),
            );
          }
        } catch (_) {}
      }
    }

    for (final mp in mountedPacks) {
      if (mp.packId.isEmpty ||
          mp.folderPath.isEmpty ||
          archivedPackIds.contains(mp.packId)) {
        continue;
      }
      for (final mf in mp.mediaFiles) {
        final fullPath = mp.resolveTrackFullPath(mf);
        final file = File(fullPath);
        if (!file.existsSync()) continue;
        final normFull = _normalizePath(file.path);
        if (!seenPaths.add(normFull)) continue;
        var size = mf.sizeBytes;
        if (size <= 0) {
          try {
            size = file.lengthSync();
          } catch (_) {}
        }
        found.add(
          LocalMediaTrack(
            packId: mp.packId,
            fileName: _fileName(file.path),
            relativePath: mf.relativePath.isNotEmpty
                ? mf.relativePath
                : _fileName(file.path),
            packTitle: mp.title.isNotEmpty ? mp.title : mp.packId,
            artist: mp.artist.isNotEmpty ? mp.artist : 'You',
            fullPath: file.path,
            sizeBytes: size,
            isVideo: isVideoPath(file.path),
          ),
        );
      }
    }

    found.sort((a, b) {
      final cmpPack = a.packId.compareTo(b.packId);
      if (cmpPack != 0) return cmpPack;
      return naturalCompare(a.displayName, b.displayName);
    });
    return found;
  }

  /// Mirrors `DesktopController::rescan_relay_cache`.
  static RelayCacheScan scanRelayCache(String cacheDirPath) {
    if (cacheDirPath.trim().isEmpty) {
      return const RelayCacheScan(
        cachedBlobs: 0,
        cachedBytes: 0,
        cachedPackIds: <String>[],
      );
    }
    final dir = Directory(cacheDirPath.trim());
    if (!dir.existsSync()) {
      return const RelayCacheScan(
        cachedBlobs: 0,
        cachedBytes: 0,
        cachedPackIds: <String>[],
      );
    }
    var count = 0;
    var totalBytes = 0;
    final packIds = <String>[];
    const suffix = '.canonical.enc';
    try {
      for (final entity in dir.listSync(followLinks: false)) {
        if (entity is! File) continue;
        final name = _fileName(entity.path);
        if (!name.endsWith(suffix) || name.length <= suffix.length) continue;
        count++;
        try {
          totalBytes += entity.lengthSync();
        } catch (_) {}
        packIds.add(name.substring(0, name.length - suffix.length));
      }
    } catch (_) {}
    return RelayCacheScan(
      cachedBlobs: count,
      cachedBytes: totalBytes,
      cachedPackIds: packIds,
    );
  }

  static Future<bool> openFolderInOs(String folderPath) async {
    final trimmed = folderPath.trim();
    if (trimmed.isEmpty) return false;
    try {
      final dir = Directory(trimmed);
      if (!await dir.exists()) {
        await dir.create(recursive: true);
      }
      if (Platform.isWindows) {
        await Process.start('explorer.exe', <String>[dir.path]);
        return true;
      }
      if (Platform.isMacOS) {
        await Process.start('open', <String>[dir.path]);
        return true;
      }
      if (Platform.isLinux) {
        await Process.start('xdg-open', <String>[dir.path]);
        return true;
      }
    } catch (_) {}
    return false;
  }

  static String formatBytesHuman(int bytes) {
    if (bytes >= 1024 * 1024) {
      return '${(bytes / (1024 * 1024)).toStringAsFixed(2)} MiB';
    }
    if (bytes >= 1024) {
      return '${(bytes / 1024).toStringAsFixed(1)} KiB';
    }
    return '$bytes B';
  }

  static int naturalCompare(String a, String b) {
    final reg = RegExp(r'(\d+|\D+)');
    final aParts = reg.allMatches(a).map((m) => m.group(0)!).toList();
    final bParts = reg.allMatches(b).map((m) => m.group(0)!).toList();
    final len = aParts.length < bParts.length ? aParts.length : bParts.length;
    for (var i = 0; i < len; i++) {
      final pa = aParts[i];
      final pb = bParts[i];
      final na = int.tryParse(pa);
      final nb = int.tryParse(pb);
      if (na != null && nb != null) {
        if (na != nb) return na.compareTo(nb);
      } else {
        final cmp = pa.toLowerCase().compareTo(pb.toLowerCase());
        if (cmp != 0) return cmp;
      }
    }
    return aParts.length.compareTo(bParts.length);
  }

  static String _normalizePath(String path) =>
      path.replaceAll('\\', '/').replaceAll(RegExp(r'/+$'), '');

  static String _fileName(String path) {
    final norm = _normalizePath(path);
    final idx = norm.lastIndexOf('/');
    return idx >= 0 && idx + 1 < norm.length ? norm.substring(idx + 1) : norm;
  }
}
