import 'dart:async';
import 'dart:math';

import 'package:flutter/foundation.dart';
import 'package:media_kit/media_kit.dart';
import 'package:media_kit_video/media_kit_video.dart';

import '../models/relay_models.dart';
import 'subtitle_loader.dart';

enum PlaybackRepeatMode {
  off,
  all,
  one,
}

class PlaybackItem {
  const PlaybackItem({
    required this.packId,
    required this.title,
    required this.artist,
    required this.mediaUrl,
    required this.isVideo,
    this.isPreview = false,
    this.coverArtB64 = '',
    this.coverUrl = '',
    this.httpHeaders = const <String, String>{},
    this.sourcePackId = '',
    this.subtitle = '',
    this.qualityLabel = 'DIRECT',
  });

  final String packId;
  final String title;
  final String artist;
  final String mediaUrl;
  final bool isVideo;
  final bool isPreview;
  final String coverArtB64;
  final String coverUrl;
  final Map<String, String> httpHeaders;
  final String sourcePackId;
  final String subtitle;
  final String qualityLabel;

  bool matchesPack(String targetPackId, {String trailerPackId = ''}) {
    if (targetPackId.isEmpty) return false;
    return packId == targetPackId ||
        sourcePackId == targetPackId ||
        (trailerPackId.isNotEmpty && packId == trailerPackId);
  }
}

abstract class PlaybackBackend {
  Stream<bool> get playingStream;
  Stream<Duration> get positionStream;
  Stream<Duration> get durationStream;
  Stream<String> get errorStream;

  VideoController? get videoController;

  Future<void> open(String url, {Map<String, String>? headers});
  Future<void> play();
  Future<void> pause();
  Future<void> seek(Duration position);
  Future<void> setVolume(double volume);
  Future<void> stop();
  Future<void> dispose();
}

abstract interface class ExtendedPlaybackBackend {
  Stream<Duration> get bufferStream;
  Stream<bool> get bufferingStream;
  Future<void> setRate(double rate);
}

abstract interface class SubtitlePlaybackBackend {
  Stream<List<SubtitleTrackOption>> get embeddedSubtitlesStream;
  Stream<List<String>> get subtitleTextStream;
  Future<void> setEmbeddedSubtitleTrack(String trackId);
  Future<void> disableNativeSubtitles();
}

class MediaKitPlaybackBackend
    implements PlaybackBackend, ExtendedPlaybackBackend, SubtitlePlaybackBackend {
  MediaKitPlaybackBackend() : _player = Player() {
    _videoController = VideoController(_player);
  }

  final Player _player;
  late final VideoController _videoController;

  @override
  Stream<bool> get playingStream => _player.stream.playing;

  @override
  Stream<Duration> get positionStream => _player.stream.position;

  @override
  Stream<Duration> get durationStream => _player.stream.duration;

  @override
  Stream<String> get errorStream => _player.stream.error;

  @override
  Stream<Duration> get bufferStream => _player.stream.buffer;

  @override
  Stream<bool> get bufferingStream => _player.stream.buffering;

  @override
  Stream<List<SubtitleTrackOption>> get embeddedSubtitlesStream =>
      _player.stream.tracks.map(
        (tracks) => tracks.subtitle
            .where((t) => t.id != 'auto' && t.id != 'no')
            .map(
              (t) => SubtitleTrackOption(
                id: 'embedded:${t.id}',
                label: (t.title != null && t.title!.trim().isNotEmpty)
                    ? t.title!.trim()
                    : ((t.language != null && t.language!.trim().isNotEmpty)
                        ? '${t.language!.toUpperCase()} (Embedded)'
                        : 'Track ${t.id} (Embedded)'),
                languageCode: (t.language ?? '').trim().toLowerCase(),
                isEmbedded: true,
                embeddedTrackId: t.id,
              ),
            )
            .toList(growable: false),
      );

  @override
  Stream<List<String>> get subtitleTextStream => _player.stream.subtitle;

  @override
  VideoController? get videoController => _videoController;

  @override
  Future<void> open(String url, {Map<String, String>? headers}) async {
    await _player.open(
      Media(url, httpHeaders: headers),
      play: true,
    );
  }

  @override
  Future<void> play() => _player.play();

  @override
  Future<void> pause() => _player.pause();

  @override
  Future<void> seek(Duration position) => _player.seek(position);

  @override
  Future<void> setVolume(double volume) => _player.setVolume(volume * 100.0);

  @override
  Future<void> setRate(double rate) => _player.setRate(rate);

  @override
  Future<void> setEmbeddedSubtitleTrack(String trackId) async {
    for (final t in _player.state.tracks.subtitle) {
      if (t.id == trackId) {
        await _player.setSubtitleTrack(t);
        return;
      }
    }
  }

  @override
  Future<void> disableNativeSubtitles() =>
      _player.setSubtitleTrack(SubtitleTrack.no());

  @override
  Future<void> stop() => _player.stop();

  @override
  Future<void> dispose() => _player.dispose();
}

class PlaybackController extends ChangeNotifier {
  PlaybackController({required this._backend}) {
    _subscriptions.add(
      _backend.playingStream.listen((playing) {
        _isPlaying = playing;
        _syncPreviewTimer();
        notifyListeners();
      }),
    );
    _subscriptions.add(
      _backend.positionStream.listen((pos) {
        _onPositionUpdate(pos);
      }),
    );
    _subscriptions.add(
      _backend.durationStream.listen((dur) {
        _duration = dur;
        notifyListeners();
      }),
    );
    _subscriptions.add(
      _backend.errorStream.listen((err) {
        if (err.trim().isNotEmpty) {
          _lastError = err;
          notifyListeners();
        }
      }),
    );
    if (_backend is ExtendedPlaybackBackend) {
      final ext = _backend as ExtendedPlaybackBackend;
      _subscriptions.add(
        ext.bufferStream.listen((buf) {
          _buffered = buf;
          notifyListeners();
        }),
      );
      _subscriptions.add(
        ext.bufferingStream.listen((buffering) {
          if (_isBuffering != buffering) {
            _isBuffering = buffering;
            notifyListeners();
          }
        }),
      );
    }
    if (_backend is SubtitlePlaybackBackend) {
      final subBackend = _backend as SubtitlePlaybackBackend;
      _subscriptions.add(
        subBackend.embeddedSubtitlesStream.listen((embedded) {
          _embeddedSubtitleTracks = embedded;
          if (_activeSubtitleTrack == null &&
              _sidecarSubtitleTracks.isEmpty &&
              embedded.isNotEmpty) {
            final lang = _preferredSubtitleLocale.toLowerCase();
            final matched = embedded.firstWhere(
              (t) => t.languageCode == lang,
              orElse: () => embedded.first,
            );
            unawaited(selectSubtitleTrack(matched));
          } else {
            notifyListeners();
          }
        }),
      );
      _subscriptions.add(
        subBackend.subtitleTextStream.listen((lines) {
          _nativeSubtitleText = lines.where((l) => l.trim().isNotEmpty).join('\n');
          if (_activeSubtitleTrack?.isEmbedded == true && _subtitlesEnabled) {
            notifyListeners();
          }
        }),
      );
    }
  }

  static const Duration audioPreviewCap = Duration(seconds: 30);
  static const Duration videoPreviewCap = Duration(seconds: 120);
  static const List<double> supportedRates = <double>[
    0.75,
    1.0,
    1.25,
    1.5,
    2.0,
  ];

  final PlaybackBackend _backend;
  final List<StreamSubscription<dynamic>> _subscriptions =
      <StreamSubscription<dynamic>>[];
  final Random _rng = Random();
  Timer? _previewGuardTimer;

  List<PlaybackItem> _queue = <PlaybackItem>[];
  int _queueIndex = -1;
  bool _isPlaying = false;
  Duration _position = Duration.zero;
  Duration _duration = Duration.zero;
  Duration _buffered = Duration.zero;
  bool _isBuffering = false;
  double _playbackRate = 1.0;
  double _volume = 0.85;
  bool _isMuted = false;
  bool _shuffle = false;
  PlaybackRepeatMode _repeatMode = PlaybackRepeatMode.off;
  EqualizerSettings _equalizer = const EqualizerSettings();
  bool _inlineVideoOpen = false;
  bool _previewLimitReached = false;
  String? _lastError;
  bool _enforcingCap = false;
  bool _disposed = false;
  String _dismissedInlineMediaKey = '';
  final Set<String> _activeInlineSurfaceIds = <String>{};
  String _preferredSubtitleLocale = 'en';
  List<SubtitleTrackOption> _sidecarSubtitleTracks = const <SubtitleTrackOption>[];
  List<SubtitleTrackOption> _embeddedSubtitleTracks = const <SubtitleTrackOption>[];
  SubtitleTrackOption? _activeSubtitleTrack;
  bool _subtitlesEnabled = false;
  List<SubtitleCue> _activeSidecarCues = const <SubtitleCue>[];
  String _nativeSubtitleText = '';

  PlaybackItem? get currentItem =>
      (_queueIndex >= 0 && _queueIndex < _queue.length)
          ? _queue[_queueIndex]
          : null;
  List<PlaybackItem> get queue => List<PlaybackItem>.unmodifiable(_queue);
  int get queueIndex => _queueIndex;
  bool get isPlaying => _isPlaying;
  Duration get position => _position;
  Duration get duration => _duration;
  Duration get buffered => _buffered;
  bool get isBuffering => _isBuffering;
  double get playbackRate => _playbackRate;
  double get volume => _volume;
  bool get isMuted => _isMuted;
  bool get shuffle => _shuffle;
  PlaybackRepeatMode get repeatMode => _repeatMode;
  EqualizerSettings get equalizer => _equalizer;
  bool get inlineVideoOpen =>
      _inlineVideoOpen && currentItem != null && currentItem!.isVideo;
  bool get previewLimitReached => _previewLimitReached;
  String? get lastError => _lastError;
  VideoController? get videoController => _backend.videoController;

  String get preferredSubtitleLocale => _preferredSubtitleLocale;
  List<SubtitleTrackOption> get subtitleTracks => List<SubtitleTrackOption>.unmodifiable(
        <SubtitleTrackOption>[..._sidecarSubtitleTracks, ..._embeddedSubtitleTracks],
      );
  SubtitleTrackOption? get activeSubtitleTrack => _activeSubtitleTrack;
  bool get subtitlesEnabled => _subtitlesEnabled && _activeSubtitleTrack != null;
  String get activeSubtitleText {
    if (!subtitlesEnabled) return '';
    if (_activeSubtitleTrack!.isEmbedded) {
      return _nativeSubtitleText;
    }
    return SubtitleLoader.activeCueTextAt(_activeSidecarCues, _position);
  }

  void setPreferredSubtitleLocale(String localeCode) {
    final norm = localeCode.trim().toLowerCase();
    if (norm.isEmpty || norm == _preferredSubtitleLocale) return;
    _preferredSubtitleLocale = norm;
    final cur = currentItem;
    if (cur != null && cur.isVideo) {
      unawaited(_discoverAndAutoLoadSubtitles(cur.mediaUrl));
    }
  }

  Future<void> selectSubtitleTrack(SubtitleTrackOption? track) async {
    if (track == null) {
      _subtitlesEnabled = false;
      _activeSubtitleTrack = null;
      _activeSidecarCues = const <SubtitleCue>[];
      _nativeSubtitleText = '';
      if (_backend is SubtitlePlaybackBackend) {
        try {
          await (_backend as SubtitlePlaybackBackend).disableNativeSubtitles();
        } catch (_) {}
      }
      notifyListeners();
      return;
    }

    if (track.isEmbedded) {
      _activeSubtitleTrack = track;
      _subtitlesEnabled = true;
      _activeSidecarCues = const <SubtitleCue>[];
      if (_backend is SubtitlePlaybackBackend) {
        try {
          await (_backend as SubtitlePlaybackBackend)
              .setEmbeddedSubtitleTrack(track.embeddedTrackId);
        } catch (_) {}
      }
      notifyListeners();
      return;
    }

    if (_backend is SubtitlePlaybackBackend) {
      try {
        await (_backend as SubtitlePlaybackBackend).disableNativeSubtitles();
      } catch (_) {}
    }
    final cues = SubtitleLoader.loadSubtitleFileSync(track.filePath);
    _activeSubtitleTrack = track;
    _subtitlesEnabled = true;
    _activeSidecarCues = cues;
    _nativeSubtitleText = '';
    notifyListeners();
  }

  Future<void> toggleSubtitles() async {
    if (subtitlesEnabled) {
      _subtitlesEnabled = false;
      if (_backend is SubtitlePlaybackBackend) {
        try {
          await (_backend as SubtitlePlaybackBackend).disableNativeSubtitles();
        } catch (_) {}
      }
      notifyListeners();
      return;
    }
    if (_activeSubtitleTrack != null) {
      await selectSubtitleTrack(_activeSubtitleTrack);
      return;
    }
    final all = subtitleTracks;
    if (all.isNotEmpty) {
      await selectSubtitleTrack(all.first);
    }
  }

  Future<bool> loadExternalSubtitleFile(String filePath) async {
    final trimmed = filePath.trim();
    if (trimmed.isEmpty) return false;
    final cues = SubtitleLoader.loadSubtitleFileSync(trimmed);
    final name = trimmed.replaceAll('\\', '/').split('/').last;
    final option = SubtitleTrackOption(
      id: 'file:$trimmed',
      label: name,
      filePath: trimmed,
      isEmbedded: false,
    );
    final existingIdx =
        _sidecarSubtitleTracks.indexWhere((t) => t.filePath == trimmed);
    if (existingIdx < 0) {
      _sidecarSubtitleTracks = <SubtitleTrackOption>[
        option,
        ..._sidecarSubtitleTracks,
      ];
    }
    if (_backend is SubtitlePlaybackBackend) {
      try {
        await (_backend as SubtitlePlaybackBackend).disableNativeSubtitles();
      } catch (_) {}
    }
    _activeSubtitleTrack = option;
    _activeSidecarCues = cues;
    _subtitlesEnabled = true;
    _nativeSubtitleText = '';
    notifyListeners();
    return true;
  }

  Future<void> _discoverAndAutoLoadSubtitles(String videoPath) async {
    final discovery = SubtitleLoader.discoverSidecarSubtitles(
      videoPath,
      localeCode: _preferredSubtitleLocale,
    );
    _sidecarSubtitleTracks = discovery.tracks;
    if (discovery.autoSelected != null) {
      await selectSubtitleTrack(discovery.autoSelected);
    } else {
      _activeSubtitleTrack = null;
      _subtitlesEnabled = false;
      _activeSidecarCues = const <SubtitleCue>[];
      notifyListeners();
    }
  }

  bool get hasActiveInlineSurface =>
      _activeInlineSurfaceIds.isNotEmpty && currentItem != null;
  bool get isInlineDismissed =>
      currentItem != null && _dismissedInlineMediaKey == _mediaKey(currentItem!);

  String _mediaKey(PlaybackItem item) => '${item.packId}|${item.mediaUrl}';

  bool isCurrentPack(String packId, {String trailerPackId = ''}) =>
      currentItem?.matchesPack(packId, trailerPackId: trailerPackId) ?? false;

  bool isPlayingPack(String packId, {String trailerPackId = ''}) =>
      _isPlaying && isCurrentPack(packId, trailerPackId: trailerPackId);

  bool get hasPrevious =>
      _queue.isNotEmpty &&
      (_queueIndex > 0 || _repeatMode == PlaybackRepeatMode.all || _position.inSeconds > 3);
  bool get hasNext =>
      _queue.isNotEmpty &&
      (_queueIndex + 1 < _queue.length || _repeatMode == PlaybackRepeatMode.all || _shuffle);

  Duration? get activePreviewCap {
    final item = currentItem;
    if (item == null || !item.isPreview) return null;
    return item.isVideo ? videoPreviewCap : audioPreviewCap;
  }

  Duration get effectiveDuration {
    final cap = activePreviewCap;
    if (cap != null) {
      if (_duration == Duration.zero || _duration > cap) {
        return cap;
      }
    }
    return _duration;
  }

  Future<void> playItem(PlaybackItem item) async {
    await playQueue(<PlaybackItem>[item], startIndex: 0);
  }

  Future<void> playQueue(List<PlaybackItem> items, {int startIndex = 0}) async {
    if (items.isEmpty) return;
    _queue = List<PlaybackItem>.from(items);
    _queueIndex = startIndex.clamp(0, _queue.length - 1);
    await _openCurrent();
  }

  Future<void> jumpToQueueIndex(int index) async {
    if (index < 0 || index >= _queue.length) return;
    _queueIndex = index;
    await _openCurrent();
  }

  void removeFromQueue(int index) {
    if (index < 0 || index >= _queue.length || index == _queueIndex) return;
    _queue.removeAt(index);
    if (index < _queueIndex) {
      _queueIndex--;
    }
    notifyListeners();
  }

  Future<void> clearQueue() async {
    await stop();
  }

  Future<void> next() async {
    if (_queue.isEmpty) return;
    if (_repeatMode == PlaybackRepeatMode.one) {
      await seek(Duration.zero);
      await _backend.play();
      return;
    }
    if (_shuffle && _queue.length > 1) {
      var candidate = _queueIndex;
      while (candidate == _queueIndex) {
        candidate = _rng.nextInt(_queue.length);
      }
      _queueIndex = candidate;
      await _openCurrent();
      return;
    }
    if (_queueIndex + 1 < _queue.length) {
      _queueIndex++;
      await _openCurrent();
    } else if (_repeatMode == PlaybackRepeatMode.all) {
      _queueIndex = 0;
      await _openCurrent();
    }
  }

  Future<void> previous() async {
    if (_queue.isEmpty) return;
    if (_position.inSeconds > 3) {
      await seek(Duration.zero);
      return;
    }
    if (_queueIndex > 0) {
      _queueIndex--;
      await _openCurrent();
    } else if (_repeatMode == PlaybackRepeatMode.all) {
      _queueIndex = _queue.length - 1;
      await _openCurrent();
    }
  }

  void toggleShuffle() {
    _shuffle = !_shuffle;
    notifyListeners();
  }

  void cycleRepeatMode() {
    _repeatMode = switch (_repeatMode) {
      PlaybackRepeatMode.off => PlaybackRepeatMode.all,
      PlaybackRepeatMode.all => PlaybackRepeatMode.one,
      PlaybackRepeatMode.one => PlaybackRepeatMode.off,
    };
    notifyListeners();
  }

  void setEqualizer(EqualizerSettings settings) {
    _equalizer = settings;
    notifyListeners();
  }

  void closeInlineVideo() {
    _inlineVideoOpen = false;
    notifyListeners();
  }

  void dismissInlinePlayer() {
    _dismissedInlineMediaKey =
        currentItem != null ? _mediaKey(currentItem!) : '';
    _inlineVideoOpen = false;
    notifyListeners();
  }

  void restoreInlinePlayer() {
    _dismissedInlineMediaKey = '';
    if (currentItem != null && currentItem!.isVideo) {
      _inlineVideoOpen = true;
    }
    notifyListeners();
  }

  void setInlineSurfaceActive(String surfaceId, bool active) {
    final changed = active
        ? _activeInlineSurfaceIds.add(surfaceId)
        : _activeInlineSurfaceIds.remove(surfaceId);
    if (changed) {
      scheduleMicrotask(() {
        if (!_disposed) {
          notifyListeners();
        }
      });
    }
  }

  Future<void> setPlaybackRate(double rate) async {
    _playbackRate = rate.clamp(0.5, 2.5);
    if (_backend is ExtendedPlaybackBackend) {
      await (_backend as ExtendedPlaybackBackend).setRate(_playbackRate);
    }
    notifyListeners();
  }

  Future<void> seekBy(Duration delta) async {
    if (currentItem == null) return;
    var target = _position + delta;
    if (target < Duration.zero) {
      target = Duration.zero;
    }
    final total = effectiveDuration;
    if (total > Duration.zero && target > total) {
      target = total;
    }
    await seek(target);
  }

  Future<void> retryCurrent() async {
    if (currentItem == null) return;
    await _openCurrent();
  }

  Future<void> togglePlayPause() async {
    if (currentItem == null) return;
    if (_previewLimitReached) {
      _previewLimitReached = false;
      await _backend.seek(Duration.zero);
      _position = Duration.zero;
    }
    if (_isPlaying) {
      await _backend.pause();
    } else {
      await _backend.play();
    }
    notifyListeners();
  }

  Future<void> seek(Duration target) async {
    if (currentItem == null) return;
    var clamped = target < Duration.zero ? Duration.zero : target;
    final cap = activePreviewCap;
    if (cap != null && clamped >= cap) {
      clamped = cap - const Duration(milliseconds: 250);
      if (clamped < Duration.zero) clamped = Duration.zero;
    }
    _previewLimitReached = false;
    _position = clamped;
    await _backend.seek(clamped);
    notifyListeners();
  }

  Future<void> setVolume(double value) async {
    _volume = value.clamp(0.0, 1.0);
    if (_volume > 0 && _isMuted) {
      _isMuted = false;
    }
    await _backend.setVolume(_isMuted ? 0.0 : _volume);
    notifyListeners();
  }

  Future<void> toggleMute() async {
    _isMuted = !_isMuted;
    await _backend.setVolume(_isMuted ? 0.0 : _volume);
    notifyListeners();
  }

  Future<void> stop() async {
    _previewGuardTimer?.cancel();
    _previewGuardTimer = null;
    _queue = <PlaybackItem>[];
    _queueIndex = -1;
    _isPlaying = false;
    _inlineVideoOpen = false;
    _position = Duration.zero;
    _duration = Duration.zero;
    _buffered = Duration.zero;
    _isBuffering = false;
    _dismissedInlineMediaKey = '';
    _activeInlineSurfaceIds.clear();
    _sidecarSubtitleTracks = const <SubtitleTrackOption>[];
    _embeddedSubtitleTracks = const <SubtitleTrackOption>[];
    _activeSubtitleTrack = null;
    _subtitlesEnabled = false;
    _activeSidecarCues = const <SubtitleCue>[];
    _nativeSubtitleText = '';
    _previewLimitReached = false;
    _lastError = null;
    await _backend.stop();
    notifyListeners();
  }

  void reportError(String message) {
    _lastError = message;
    notifyListeners();
  }

  void clearError() {
    _lastError = null;
    notifyListeners();
  }

  Future<void> _openCurrent() async {
    final item = currentItem;
    if (item == null) return;
    _lastError = null;
    _previewLimitReached = false;
    _position = Duration.zero;
    _duration = Duration.zero;
    _buffered = Duration.zero;
    _isBuffering = false;
    _dismissedInlineMediaKey = '';
    _inlineVideoOpen = item.isVideo;
    _sidecarSubtitleTracks = const <SubtitleTrackOption>[];
    _embeddedSubtitleTracks = const <SubtitleTrackOption>[];
    _activeSubtitleTrack = null;
    _subtitlesEnabled = false;
    _activeSidecarCues = const <SubtitleCue>[];
    _nativeSubtitleText = '';
    notifyListeners();
    try {
      await _backend.setVolume(_isMuted ? 0.0 : _volume);
      if (_playbackRate != 1.0 && _backend is ExtendedPlaybackBackend) {
        await (_backend as ExtendedPlaybackBackend).setRate(_playbackRate);
      }
      await _backend.open(
        item.mediaUrl,
        headers: item.httpHeaders.isEmpty ? null : item.httpHeaders,
      );
      if (item.isVideo) {
        await _discoverAndAutoLoadSubtitles(item.mediaUrl);
      }
      _syncPreviewTimer();
    } catch (e) {
      _lastError = 'Playback failed: $e';
      _isPlaying = false;
      notifyListeners();
    }
  }

  void _onPositionUpdate(Duration pos) {
    final cap = activePreviewCap;
    if (cap != null && pos >= cap) {
      _enforcePreviewCap(cap);
      return;
    }
    _position = pos;
    notifyListeners();
  }

  void _syncPreviewTimer() {
    _previewGuardTimer?.cancel();
    _previewGuardTimer = null;
    if (_isPlaying && activePreviewCap != null) {
      _previewGuardTimer = Timer.periodic(
        const Duration(milliseconds: 250),
        (_) {
          final cap = activePreviewCap;
          if (cap != null && _position >= cap) {
            _enforcePreviewCap(cap);
          }
        },
      );
    }
  }

  Future<void> _enforcePreviewCap(Duration cap) async {
    if (_enforcingCap) return;
    _enforcingCap = true;
    try {
      _previewGuardTimer?.cancel();
      _previewGuardTimer = null;
      _isPlaying = false;
      _previewLimitReached = true;
      _position = Duration.zero;
      await _backend.pause();
      await _backend.seek(Duration.zero);
      notifyListeners();
    } finally {
      _enforcingCap = false;
    }
  }

  @override
  void dispose() {
    _disposed = true;
    _previewGuardTimer?.cancel();
    for (final sub in _subscriptions) {
      sub.cancel();
    }
    _backend.dispose();
    super.dispose();
  }
}
