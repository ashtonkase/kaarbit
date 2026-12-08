import 'dart:io';

/// Single timed subtitle cue parsed from `.srt`, `.vtt`, or `.ass`.
class SubtitleCue {
  const SubtitleCue({
    required this.start,
    required this.end,
    required this.text,
  });

  final Duration start;
  final Duration end;
  final String text;
}

/// Selectable subtitle track (external sidecar file or embedded container track).
class SubtitleTrackOption {
  const SubtitleTrackOption({
    required this.id,
    required this.label,
    this.languageCode = '',
    this.filePath = '',
    this.isEmbedded = false,
    this.embeddedTrackId = '',
  });

  final String id;
  final String label;
  final String languageCode;
  final String filePath;
  final bool isEmbedded;
  final String embeddedTrackId;
}

class SubtitleDiscoveryResult {
  const SubtitleDiscoveryResult({
    required this.tracks,
    this.autoSelected,
  });

  final List<SubtitleTrackOption> tracks;
  final SubtitleTrackOption? autoSelected;
}

/// Discovers, prioritizes by app locale, and parses `.srt`, `.vtt`, and `.ass`
/// subtitle files from the same directory as a local video file.
class SubtitleLoader {
  SubtitleLoader._();

  static const Set<String> supportedExtensions = <String>{
    '.srt',
    '.vtt',
    '.ass',
  };

  /// Scans the directory containing [videoPath] for matching subtitle files,
  /// prioritizing by [localeCode] (e.g. `en`, `fr`, `es`, `de`, `ja`, `ko`, `zh`):
  ///   1. `<basename>.<lang>.(srt|vtt|ass)`
  ///   2. Any subtitle in the same folder containing `.<lang>.` or `_<lang>.`
  ///   3. Fallback `<basename>.(srt|vtt|ass)`
  static SubtitleDiscoveryResult discoverSidecarSubtitles(
    String videoPath, {
    required String localeCode,
  }) {
    final trimmed = videoPath.trim();
    if (trimmed.isEmpty ||
        trimmed.startsWith('http://') ||
        trimmed.startsWith('https://')) {
      return const SubtitleDiscoveryResult(tracks: <SubtitleTrackOption>[]);
    }

    final videoFile = File(trimmed);
    final dir = videoFile.parent;
    if (!dir.existsSync()) {
      return const SubtitleDiscoveryResult(tracks: <SubtitleTrackOption>[]);
    }

    final videoName = _fileName(trimmed);
    final baseName = _stripExtension(videoName);
    final baseLower = baseName.toLowerCase();
    final lang = localeCode.trim().toLowerCase().split(RegExp(r'[-_]')).first;

    final candidates = <({SubtitleTrackOption track, int priority, int extRank})>[];
    try {
      for (final ent in dir.listSync(followLinks: false)) {
        if (ent is! File) continue;
        final name = _fileName(ent.path);
        final ext = _lowerExt(name);
        if (!supportedExtensions.contains(ext)) continue;

        final nameLower = name.toLowerCase();
        final stemLower = _stripExtension(nameLower);
        final extRank = switch (ext) {
          '.srt' => 0,
          '.vtt' => 1,
          '.ass' => 2,
          _ => 3,
        };

        var priority = 100;
        var detectedLang = _detectLangCode(stemLower);

        if (lang.isNotEmpty) {
          if (stemLower == '$baseLower.$lang' ||
              stemLower == '${baseLower}_$lang') {
            priority = 1; // Priority 1: <basename>.<lang>.<ext>
            detectedLang = lang;
          } else if (nameLower.contains('.$lang.') ||
              nameLower.contains('_$lang.')) {
            // Priority 2: any subtitle in same folder containing .<lang>. or _<lang>.
            priority = stemLower.startsWith(baseLower) ? 2 : 3;
            detectedLang = lang;
          }
        }
        if (priority == 100 && stemLower == baseLower) {
          priority = 4; // Priority 3 fallback: <basename>.<ext>
        }

        final label = _buildTrackLabel(name, detectedLang);
        candidates.add((
          track: SubtitleTrackOption(
            id: 'file:${ent.path}',
            label: label,
            languageCode: detectedLang,
            filePath: ent.path,
            isEmbedded: false,
          ),
          priority: priority,
          extRank: extRank,
        ));
      }
    } catch (_) {
      return const SubtitleDiscoveryResult(tracks: <SubtitleTrackOption>[]);
    }

    candidates.sort((a, b) {
      final pCmp = a.priority.compareTo(b.priority);
      if (pCmp != 0) return pCmp;
      final eCmp = a.extRank.compareTo(b.extRank);
      if (eCmp != 0) return eCmp;
      return a.track.label.toLowerCase().compareTo(b.track.label.toLowerCase());
    });

    final tracks = candidates.map((c) => c.track).toList(growable: false);
    SubtitleTrackOption? autoSelected;
    if (candidates.isNotEmpty && candidates.first.priority <= 4) {
      autoSelected = candidates.first.track;
    }

    return SubtitleDiscoveryResult(
      tracks: tracks,
      autoSelected: autoSelected,
    );
  }

  static Future<List<SubtitleCue>> loadSubtitleFile(String path) async {
    final file = File(path);
    if (!await file.exists()) return const <SubtitleCue>[];
    final raw = await file.readAsString();
    return parseSubtitleContent(raw, extension: _lowerExt(path));
  }

  static List<SubtitleCue> loadSubtitleFileSync(String path) {
    final file = File(path);
    if (!file.existsSync()) return const <SubtitleCue>[];
    final raw = file.readAsStringSync();
    return parseSubtitleContent(raw, extension: _lowerExt(path));
  }

  static List<SubtitleCue> parseSubtitleContent(
    String raw, {
    required String extension,
  }) {
    final normalized = raw.replaceAll('\r\n', '\n').replaceAll('\r', '\n');
    final ext = extension.toLowerCase();
    if (ext == '.ass') {
      return _parseAss(normalized);
    }
    return _parseSrtOrVtt(normalized);
  }

  static String activeCueTextAt(List<SubtitleCue> cues, Duration position) {
    if (cues.isEmpty) return '';
    final activeLines = <String>[];
    for (final cue in cues) {
      if (position >= cue.start && position <= cue.end) {
        if (cue.text.isNotEmpty) {
          activeLines.add(cue.text);
        }
      }
    }
    return activeLines.join('\n');
  }

  static List<SubtitleCue> _parseSrtOrVtt(String text) {
    final cues = <SubtitleCue>[];
    final blocks = text.split(RegExp(r'\n{2,}'));
    final tsPattern = RegExp(
      r'(\d{1,2}:)?(\d{2}):(\d{2})[.,](\d{1,3})\s*-->\s*(\d{1,2}:)?(\d{2}):(\d{2})[.,](\d{1,3})',
    );

    for (final rawBlock in blocks) {
      final lines = rawBlock
          .split('\n')
          .map((l) => l.trim())
          .where((l) => l.isNotEmpty)
          .toList(growable: false);
      if (lines.isEmpty) continue;
      if (lines.first.startsWith('WEBVTT') || lines.first.startsWith('NOTE')) {
        continue;
      }

      var tsLineIdx = -1;
      RegExpMatch? match;
      for (var i = 0; i < lines.length && i < 3; i++) {
        final m = tsPattern.firstMatch(lines[i]);
        if (m != null) {
          tsLineIdx = i;
          match = m;
          break;
        }
      }
      if (match == null || tsLineIdx < 0) continue;

      final start = _parseTimestampGroups(
        match.group(1),
        match.group(2)!,
        match.group(3)!,
        match.group(4)!,
      );
      final end = _parseTimestampGroups(
        match.group(5),
        match.group(6)!,
        match.group(7)!,
        match.group(8)!,
      );
      final payloadLines = lines.sublist(tsLineIdx + 1);
      if (payloadLines.isEmpty) continue;
      final cleaned = payloadLines
          .join('\n')
          .replaceAll(RegExp(r'<[^>]+>'), '')
          .trim();
      if (cleaned.isNotEmpty) {
        cues.add(SubtitleCue(start: start, end: end, text: cleaned));
      }
    }
    return cues;
  }

  static List<SubtitleCue> _parseAss(String text) {
    final cues = <SubtitleCue>[];
    final lines = text.split('\n');
    for (final rawLine in lines) {
      final line = rawLine.trim();
      if (!line.startsWith('Dialogue:')) continue;
      final rest = line.substring('Dialogue:'.length).trim();
      final parts = rest.split(',');
      if (parts.length < 10) continue;
      final start = _parseAssTime(parts[1].trim());
      final end = _parseAssTime(parts[2].trim());
      if (start == null || end == null) continue;
      final rawText = parts.sublist(9).join(',');
      final cleaned = rawText
          .replaceAll(RegExp(r'\{[^}]*\}'), '')
          .replaceAll(r'\N', '\n')
          .replaceAll(r'\n', '\n')
          .trim();
      if (cleaned.isNotEmpty) {
        cues.add(SubtitleCue(start: start, end: end, text: cleaned));
      }
    }
    return cues;
  }

  static Duration _parseTimestampGroups(
    String? hoursWithColon,
    String mins,
    String secs,
    String frac,
  ) {
    final h = hoursWithColon != null
        ? int.tryParse(hoursWithColon.replaceAll(':', '')) ?? 0
        : 0;
    final m = int.tryParse(mins) ?? 0;
    final s = int.tryParse(secs) ?? 0;
    final msStr = frac.padRight(3, '0').substring(0, 3);
    final ms = int.tryParse(msStr) ?? 0;
    return Duration(hours: h, minutes: m, seconds: s, milliseconds: ms);
  }

  static Duration? _parseAssTime(String raw) {
    final m = RegExp(r'^(\d+):(\d{2}):(\d{2})\.(\d{1,2})$').firstMatch(raw);
    if (m == null) return null;
    final h = int.parse(m.group(1)!);
    final min = int.parse(m.group(2)!);
    final sec = int.parse(m.group(3)!);
    final cs = int.parse(m.group(4)!.padRight(2, '0'));
    return Duration(
      hours: h,
      minutes: min,
      seconds: sec,
      milliseconds: cs * 10,
    );
  }

  static String _detectLangCode(String stemLower) {
    final m = RegExp(r'[._-]([a-z]{2,3})$').firstMatch(stemLower);
    if (m != null) {
      return m.group(1)!;
    }
    return '';
  }

  static String _buildTrackLabel(String fileName, String lang) {
    if (lang.isNotEmpty) {
      return '${lang.toUpperCase()} • $fileName';
    }
    return fileName;
  }

  static String _fileName(String path) {
    final norm = path.replaceAll('\\', '/');
    final idx = norm.lastIndexOf('/');
    return idx >= 0 ? norm.substring(idx + 1) : norm;
  }

  static String _lowerExt(String path) {
    final dot = path.lastIndexOf('.');
    if (dot < 0 || dot + 1 >= path.length) return '';
    return path.substring(dot).toLowerCase();
  }

  static String _stripExtension(String name) {
    final dot = name.lastIndexOf('.');
    return dot > 0 ? name.substring(0, dot) : name;
  }
}
