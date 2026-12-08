import 'dart:async';

import 'package:flutter_test/flutter_test.dart';
import 'package:kaarbit_app/services/playback_controller.dart';
import 'package:media_kit_video/media_kit_video.dart';

class FakePlaybackBackend implements PlaybackBackend {
  final _playingCtrl = StreamController<bool>.broadcast();
  final _posCtrl = StreamController<Duration>.broadcast();
  final _durCtrl = StreamController<Duration>.broadcast();
  final _errCtrl = StreamController<String>.broadcast();

  bool pauseCalled = false;
  Duration? lastSeek;

  @override
  Stream<bool> get playingStream => _playingCtrl.stream;

  @override
  Stream<Duration> get positionStream => _posCtrl.stream;

  @override
  Stream<Duration> get durationStream => _durCtrl.stream;

  @override
  Stream<String> get errorStream => _errCtrl.stream;

  @override
  VideoController? get videoController => null;

  void emitPosition(Duration d) => _posCtrl.add(d);

  @override
  Future<void> open(String url, {Map<String, String>? headers}) async {
    pauseCalled = false;
    _playingCtrl.add(true);
    _durCtrl.add(const Duration(minutes: 4));
  }

  @override
  Future<void> play() async {
    _playingCtrl.add(true);
  }

  @override
  Future<void> pause() async {
    pauseCalled = true;
    _playingCtrl.add(false);
  }

  @override
  Future<void> seek(Duration position) async {
    lastSeek = position;
    _posCtrl.add(position);
  }

  @override
  Future<void> setVolume(double volume) async {}

  @override
  Future<void> stop() async {
    _playingCtrl.add(false);
  }

  @override
  Future<void> dispose() async {
    await _playingCtrl.close();
    await _posCtrl.close();
    await _durCtrl.close();
    await _errCtrl.close();
  }
}

void main() {
  test('Audio preview auto-stops strictly at 30 seconds', () async {
    final backend = FakePlaybackBackend();
    final controller = PlaybackController(backend: backend);

    await controller.playItem(
      const PlaybackItem(
        packId: 'a1',
        title: 'Audio Preview',
        artist: 'Artist',
        mediaUrl: 'https://api.kaarbit.ng/packs/a1/preview',
        isVideo: false,
        isPreview: true,
      ),
    );
    await Future<void>.delayed(Duration.zero);
    expect(controller.isPlaying, isTrue);

    backend.emitPosition(const Duration(seconds: 29));
    await Future<void>.delayed(Duration.zero);
    expect(controller.previewLimitReached, isFalse);

    backend.emitPosition(const Duration(seconds: 30));
    await Future<void>.delayed(Duration.zero);
    expect(controller.previewLimitReached, isTrue);
    expect(controller.isPlaying, isFalse);
    expect(backend.pauseCalled, isTrue);

    controller.dispose();
  });

  test('Video preview auto-stops strictly at 120 seconds', () async {
    final backend = FakePlaybackBackend();
    final controller = PlaybackController(backend: backend);

    await controller.playItem(
      const PlaybackItem(
        packId: 'v1',
        title: 'Video Preview',
        artist: 'Director',
        mediaUrl: 'https://api.kaarbit.ng/packs/v1/preview',
        isVideo: true,
        isPreview: true,
      ),
    );
    await Future<void>.delayed(Duration.zero);

    backend.emitPosition(const Duration(seconds: 119));
    await Future<void>.delayed(Duration.zero);
    expect(controller.previewLimitReached, isFalse);

    backend.emitPosition(const Duration(seconds: 120));
    await Future<void>.delayed(Duration.zero);
    expect(controller.previewLimitReached, isTrue);
    expect(controller.isPlaying, isFalse);

    controller.dispose();
  });

  test('Full library playback is not capped at 120 seconds', () async {
    final backend = FakePlaybackBackend();
    final controller = PlaybackController(backend: backend);

    await controller.playItem(
      const PlaybackItem(
        packId: 'v2',
        title: 'Owned Film',
        artist: 'Director',
        mediaUrl: 'https://api.kaarbit.ng/packs/v2/stream',
        isVideo: true,
        isPreview: false,
      ),
    );
    await Future<void>.delayed(Duration.zero);

    backend.emitPosition(const Duration(seconds: 155));
    await Future<void>.delayed(Duration.zero);
    expect(controller.previewLimitReached, isFalse);
    expect(controller.isPlaying, isTrue);

    controller.dispose();
  });
}
