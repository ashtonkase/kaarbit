import 'dart:async';
import 'dart:math';

import 'package:flutter/foundation.dart';
import 'package:media_kit/media_kit.dart';
import 'package:media_kit_video/media_kit_video.dart';

import '../models/relay_models.dart';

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

class MediaKitPlaybackBackend implements PlaybackBackend {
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
  }

  static const Duration audioPreviewCap = Duration(seconds: 30);
  static const Duration videoPreviewCap = Duration(seconds: 60);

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
  double _volume = 0.85;
  bool _isMuted = false;
  bool _shuffle = false;
  PlaybackRepeatMode _repeatMode = PlaybackRepeatMode.off;
  EqualizerSettings _equalizer = const EqualizerSettings();
  bool _inlineVideoOpen = false;
  bool _previewLimitReached = false;
  String? _lastError;
  bool _enforcingCap = false;

  PlaybackItem? get currentItem =>
      (_queueIndex >= 0 && _queueIndex < _queue.length)
          ? _queue[_queueIndex]
          : null;
  List<PlaybackItem> get queue => List<PlaybackItem>.unmodifiable(_queue);
  int get queueIndex => _queueIndex;
  bool get isPlaying => _isPlaying;
  Duration get position => _position;
  Duration get duration => _duration;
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
    _inlineVideoOpen = item.isVideo;
    notifyListeners();
    try {
      await _backend.setVolume(_isMuted ? 0.0 : _volume);
      await _backend.open(
        item.mediaUrl,
        headers: item.httpHeaders.isEmpty ? null : item.httpHeaders,
      );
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
    _previewGuardTimer?.cancel();
    for (final sub in _subscriptions) {
      sub.cancel();
    }
    _backend.dispose();
    super.dispose();
  }
}
