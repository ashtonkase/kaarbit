import 'dart:async';

import 'package:file_picker/file_picker.dart';
import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';

import '../services/playback_controller.dart';
import '../services/subtitle_loader.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import 'cover_artwork.dart';

/// Opens the Cinema-Grade Video Player in native fullscreen theater mode.
Future<void> openCinemaFullscreen(
  BuildContext context,
  PlaybackController controller, {
  String surfaceId = 'cinema_theater',
}) async {
  final isMobile = defaultTargetPlatform == TargetPlatform.android ||
      defaultTargetPlatform == TargetPlatform.iOS;
  await defaultEnterNativeFullscreen();
  if (isMobile) {
    await SystemChrome.setEnabledSystemUIMode(SystemUiMode.immersiveSticky);
    await SystemChrome.setPreferredOrientations(const <DeviceOrientation>[
      DeviceOrientation.landscapeLeft,
      DeviceOrientation.landscapeRight,
    ]);
  }
  try {
    if (!context.mounted) return;
    await Navigator.of(context, rootNavigator: true).push<void>(
      PageRouteBuilder<void>(
        transitionDuration: const Duration(milliseconds: 180),
        reverseTransitionDuration: const Duration(milliseconds: 150),
        pageBuilder: (routeCtx, _, _) => Scaffold(
          backgroundColor: KaarbitTheme.canvas,
          body: SafeArea(
            top: false,
            bottom: false,
            child: KaarbitCinemaVideoPlayer(
              controller: controller,
              surfaceId: '${surfaceId}_fs',
              isFullscreen: true,
              aspectRatio: null,
              onClose: () => Navigator.of(routeCtx).maybePop(),
              onToggleFullscreen: () => Navigator.of(routeCtx).maybePop(),
            ),
          ),
        ),
      ),
    );
  } finally {
    if (isMobile) {
      await SystemChrome.setPreferredOrientations(DeviceOrientation.values);
      await SystemChrome.setEnabledSystemUIMode(SystemUiMode.edgeToEdge);
    }
    await defaultExitNativeFullscreen();
  }
}

/// Netflix-grade Cinema Video Player in `#0E1012` + Warm Mayonnaise (`#F4EEDB`).
class KaarbitCinemaVideoPlayer extends StatefulWidget {
  const KaarbitCinemaVideoPlayer({
    super.key,
    required this.controller,
    required this.surfaceId,
    this.titleOverride,
    this.subtitleOverride,
    this.isFullscreen = false,
    this.autoFocus = true,
    this.aspectRatio = 16 / 9,
    this.onClose,
    this.onRetry,
    this.onToggleFullscreen,
  });

  final PlaybackController controller;
  final String surfaceId;
  final String? titleOverride;
  final String? subtitleOverride;
  final bool isFullscreen;
  final bool autoFocus;
  final double? aspectRatio;
  final VoidCallback? onClose;
  final VoidCallback? onRetry;
  final VoidCallback? onToggleFullscreen;

  @override
  State<KaarbitCinemaVideoPlayer> createState() =>
      _KaarbitCinemaVideoPlayerState();
}

class _KaarbitCinemaVideoPlayerState extends State<KaarbitCinemaVideoPlayer> {
  final FocusNode _focusNode = FocusNode();
  Timer? _autoHideTimer;
  Timer? _skipFlashTimer;
  bool _hudVisible = true;
  bool _isScrubbing = false;
  bool _volumeHovered = false;
  String? _skipFeedbackText;

  @override
  void initState() {
    super.initState();
    widget.controller.setInlineSurfaceActive(widget.surfaceId, true);
    widget.controller.addListener(_onPlaybackChanged);
    _scheduleAutoHideIfPlaying();
  }

  @override
  void didUpdateWidget(covariant KaarbitCinemaVideoPlayer oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.controller != widget.controller ||
        oldWidget.surfaceId != widget.surfaceId) {
      oldWidget.controller.removeListener(_onPlaybackChanged);
      oldWidget.controller.setInlineSurfaceActive(oldWidget.surfaceId, false);
      widget.controller.addListener(_onPlaybackChanged);
      widget.controller.setInlineSurfaceActive(widget.surfaceId, true);
    }
  }

  @override
  void dispose() {
    _autoHideTimer?.cancel();
    _skipFlashTimer?.cancel();
    widget.controller.removeListener(_onPlaybackChanged);
    widget.controller.setInlineSurfaceActive(widget.surfaceId, false);
    _focusNode.dispose();
    super.dispose();
  }

  void _onPlaybackChanged() {
    if (!mounted) return;
    if (!widget.controller.isPlaying && !_hudVisible) {
      setState(() => _hudVisible = true);
      _autoHideTimer?.cancel();
    } else if (widget.controller.isPlaying && _hudVisible && _autoHideTimer == null) {
      _scheduleAutoHideIfPlaying();
    }
  }

  void _revealHud({bool scheduleHide = true}) {
    if (!_hudVisible) {
      setState(() => _hudVisible = true);
    }
    _autoHideTimer?.cancel();
    _autoHideTimer = null;
    if (scheduleHide) {
      _scheduleAutoHideIfPlaying();
    }
  }

  void _scheduleAutoHideIfPlaying() {
    _autoHideTimer?.cancel();
    _autoHideTimer = null;
    if (!widget.controller.isPlaying || _isScrubbing) return;
    _autoHideTimer = Timer(const Duration(milliseconds: 2500), () {
      if (!mounted) return;
      if (widget.controller.isPlaying && !_isScrubbing) {
        setState(() => _hudVisible = false);
      }
    });
  }

  void _triggerSkip(Duration delta) {
    widget.controller.seekBy(delta);
    _skipFlashTimer?.cancel();
    setState(() {
      _skipFeedbackText = delta.isNegative ? '-10s' : '+10s';
    });
    _skipFlashTimer = Timer(const Duration(milliseconds: 650), () {
      if (mounted) {
        setState(() => _skipFeedbackText = null);
      }
    });
    _revealHud();
  }

  void _handleFullscreenToggle() {
    if (widget.onToggleFullscreen != null) {
      widget.onToggleFullscreen!();
      return;
    }
    if (widget.isFullscreen) {
      Navigator.of(context).maybePop();
    } else {
      openCinemaFullscreen(
        context,
        widget.controller,
        surfaceId: widget.surfaceId,
      );
    }
  }

  KeyEventResult _handleKeyEvent(FocusNode node, KeyEvent event) {
    if (event is! KeyDownEvent) return KeyEventResult.ignored;
    final key = event.logicalKey;
    if (key == LogicalKeyboardKey.space || key == LogicalKeyboardKey.keyK) {
      widget.controller.togglePlayPause();
      _revealHud();
      return KeyEventResult.handled;
    }
    if (key == LogicalKeyboardKey.arrowLeft ||
        key == LogicalKeyboardKey.keyJ) {
      _triggerSkip(const Duration(seconds: -10));
      return KeyEventResult.handled;
    }
    if (key == LogicalKeyboardKey.arrowRight ||
        key == LogicalKeyboardKey.keyL) {
      _triggerSkip(const Duration(seconds: 10));
      return KeyEventResult.handled;
    }
    if (key == LogicalKeyboardKey.keyM) {
      widget.controller.toggleMute();
      _revealHud();
      return KeyEventResult.handled;
    }
    if (key == LogicalKeyboardKey.keyC) {
      widget.controller.toggleSubtitles();
      _revealHud();
      return KeyEventResult.handled;
    }
    if (key == LogicalKeyboardKey.keyF) {
      _handleFullscreenToggle();
      return KeyEventResult.handled;
    }
    if (key == LogicalKeyboardKey.escape) {
      if (widget.isFullscreen) {
        _handleFullscreenToggle();
      } else {
        (widget.onClose ?? widget.controller.dismissInlinePlayer).call();
      }
      return KeyEventResult.handled;
    }
    return KeyEventResult.ignored;
  }

  @override
  Widget build(BuildContext context) {
    final reduced = KaarbitMotion.isReducedMotion(context);
    final hudDuration =
        reduced ? Duration.zero : const Duration(milliseconds: 180);

    final content = Focus(
      focusNode: _focusNode,
      autofocus: widget.autoFocus,
      onKeyEvent: _handleKeyEvent,
      child: MouseRegion(
        cursor: (widget.isFullscreen && !_hudVisible)
            ? SystemMouseCursors.none
            : SystemMouseCursors.basic,
        onHover: (_) => _revealHud(),
        onEnter: (_) => _revealHud(),
        child: Container(
          decoration: BoxDecoration(
            color: KaarbitTheme.canvas,
            borderRadius:
                widget.isFullscreen ? BorderRadius.zero : BorderRadius.circular(14),
            border: widget.isFullscreen
                ? null
                : Border.all(color: KaarbitTheme.activeBorder, width: 1.2),
          ),
          clipBehavior: Clip.antiAlias,
          child: ListenableBuilder(
            listenable: widget.controller,
            builder: (context, _) {
              final c = widget.controller;
              final item = c.currentItem;
              final videoCtrl = c.videoController;
              final cap = c.activePreviewCap;
              final title = widget.titleOverride ?? item?.title ?? 'Now Playing';
              final subtitle = widget.subtitleOverride ??
                  (item?.subtitle.isNotEmpty == true
                      ? item!.subtitle
                      : item?.artist ?? '');

              return LayoutBuilder(
                builder: (context, constraints) {
                  final isCompact = constraints.maxWidth < 460;
                  return Stack(
                    fit: StackFit.expand,
                    children: <Widget>[
                      // Video surface or dark artwork fallback
                      if (videoCtrl != null)
                        Video(
                          controller: videoCtrl,
                          controls: NoVideoControls,
                          fill: KaarbitTheme.canvas,
                        )
                      else
                        Opacity(
                          opacity: 0.30,
                          child: CoverArtwork(
                            coverArtB64: item?.coverArtB64 ?? '',
                            coverUrl: item?.coverUrl ?? '',
                            aspectRatio: null,
                            borderRadius: 0,
                            isVideo: true,
                          ),
                        ),

                      // Tap + Double-tap seek interaction layer
                      GestureDetector(
                        behavior: HitTestBehavior.translucent,
                        onTap: () {
                          _focusNode.requestFocus();
                          if (_hudVisible && c.isPlaying) {
                            _autoHideTimer?.cancel();
                            setState(() => _hudVisible = false);
                          } else {
                            _revealHud();
                          }
                        },
                        onDoubleTapDown: (details) {
                          final halfWidth = constraints.maxWidth * 0.5;
                          final isLeft = details.localPosition.dx < halfWidth;
                          _triggerSkip(
                            isLeft
                                ? const Duration(seconds: -10)
                                : const Duration(seconds: 10),
                          );
                        },
                        onDoubleTap: () {},
                      ),

                      // Crisp Subtitle Overlay (always visible even when HUD auto-hides)
                      if (c.subtitlesEnabled &&
                          c.activeSubtitleText.trim().isNotEmpty)
                        Positioned(
                          left: 24,
                          right: 24,
                          bottom: _hudVisible ? 72 : 24,
                          child: IgnorePointer(
                            child: Center(
                              child: Container(
                                key: const Key('cinema_subtitle_overlay'),
                                padding: const EdgeInsets.symmetric(
                                  horizontal: 14,
                                  vertical: 7,
                                ),
                                decoration: BoxDecoration(
                                  color: KaarbitTheme.canvas
                                      .withValues(alpha: 0.80),
                                  borderRadius: BorderRadius.circular(8),
                                ),
                                child: Text(
                                  c.activeSubtitleText,
                                  textAlign: TextAlign.center,
                                  style: TextStyle(
                                    color: KaarbitTheme.textPrimary,
                                    fontSize: widget.isFullscreen ? 20 : 14.5,
                                    fontWeight: FontWeight.w600,
                                    height: 1.35,
                                    shadows: const <Shadow>[
                                      Shadow(
                                        color: Colors.black,
                                        blurRadius: 4,
                                        offset: Offset(0, 1),
                                      ),
                                    ],
                                  ),
                                ),
                              ),
                            ),
                          ),
                        ),

                      // Buffering spinner
                      if (c.isBuffering && c.lastError == null)
                        Center(
                          child: Container(
                            key: const Key('cinema_buffering_spinner'),
                            padding: const EdgeInsets.all(14),
                            decoration: BoxDecoration(
                              color: KaarbitTheme.canvas.withValues(alpha: 0.72),
                              shape: BoxShape.circle,
                            ),
                            child: const SizedBox(
                              width: 28,
                              height: 28,
                              child: CircularProgressIndicator(
                                strokeWidth: 2.8,
                                color: KaarbitTheme.textPrimary,
                              ),
                            ),
                          ),
                        ),

                      // Skip flash badge (-10s / +10s)
                      if (_skipFeedbackText != null)
                        Center(
                          child: Container(
                            key: const Key('cinema_skip_feedback'),
                            padding: const EdgeInsets.symmetric(
                              horizontal: 18,
                              vertical: 10,
                            ),
                            decoration: BoxDecoration(
                              color: KaarbitTheme.canvas.withValues(alpha: 0.85),
                              borderRadius: BorderRadius.circular(999),
                              border: Border.all(color: KaarbitTheme.activeBorder),
                            ),
                            child: Text(
                              _skipFeedbackText!,
                              style: KaarbitTheme.tabularMetric(
                                fontSize: 16,
                                color: KaarbitTheme.textPrimary,
                              ),
                            ),
                          ),
                        ),

                      // Error overlay with Retry
                      if (c.lastError != null && c.lastError!.trim().isNotEmpty)
                        Container(
                          key: const Key('cinema_error_overlay'),
                          color: KaarbitTheme.canvas.withValues(alpha: 0.86),
                          padding: const EdgeInsets.all(20),
                          child: Center(
                            child: ConstrainedBox(
                              constraints: const BoxConstraints(maxWidth: 420),
                              child: Column(
                                mainAxisSize: MainAxisSize.min,
                                children: <Widget>[
                                  const Icon(
                                    Icons.error_outline_rounded,
                                    size: 34,
                                    color: KaarbitTheme.dangerRed,
                                  ),
                                  const SizedBox(height: 8),
                                  Text(
                                    c.lastError!,
                                    textAlign: TextAlign.center,
                                    maxLines: 3,
                                    overflow: TextOverflow.ellipsis,
                                    style: const TextStyle(
                                      color: KaarbitTheme.textPrimary,
                                      fontSize: 13,
                                    ),
                                  ),
                                  const SizedBox(height: 12),
                                  ElevatedButton.icon(
                                    key: const Key('cinema_retry_btn'),
                                    onPressed: widget.onRetry ?? c.retryCurrent,
                                    style: KaarbitTheme.primaryCtaStyle(),
                                    icon: const Icon(Icons.refresh_rounded, size: 17),
                                    label: const Text('RETRY'),
                                  ),
                                ],
                              ),
                            ),
                          ),
                        ),

                      // Auto-hiding Cinema HUD
                      AnimatedOpacity(
                        key: const Key('cinema_hud_overlay'),
                        opacity: _hudVisible ? 1.0 : 0.0,
                        duration: hudDuration,
                        child: IgnorePointer(
                          ignoring: !_hudVisible,
                          child: Column(
                            children: <Widget>[
                              // Top gradient scrim
                              Container(
                                padding: const EdgeInsets.fromLTRB(12, 10, 12, 14),
                                decoration: BoxDecoration(
                                  gradient: LinearGradient(
                                    begin: Alignment.topCenter,
                                    end: Alignment.bottomCenter,
                                    colors: <Color>[
                                      KaarbitTheme.canvas.withValues(alpha: 0.88),
                                      KaarbitTheme.canvas.withValues(alpha: 0.0),
                                    ],
                                  ),
                                ),
                                child: Row(
                                  children: <Widget>[
                                    IconButton(
                                      key: const Key('cinema_close_btn'),
                                      tooltip: widget.isFullscreen
                                          ? 'Exit Fullscreen (Esc)'
                                          : 'Close Player',
                                      onPressed: widget.onClose ??
                                          (widget.isFullscreen
                                              ? _handleFullscreenToggle
                                              : c.dismissInlinePlayer),
                                      icon: Icon(
                                        widget.isFullscreen
                                            ? Icons.arrow_back_rounded
                                            : Icons.close_rounded,
                                        color: KaarbitTheme.textPrimary,
                                      ),
                                    ),
                                    const SizedBox(width: 6),
                                    Expanded(
                                      child: Column(
                                        crossAxisAlignment:
                                            CrossAxisAlignment.start,
                                        mainAxisSize: MainAxisSize.min,
                                        children: <Widget>[
                                          Text(
                                            title,
                                            maxLines: 1,
                                            overflow: TextOverflow.ellipsis,
                                            style: const TextStyle(
                                              color: KaarbitTheme.textPrimary,
                                              fontSize: 15,
                                              fontWeight: FontWeight.w800,
                                            ),
                                          ),
                                          if (subtitle.isNotEmpty)
                                            Text(
                                              subtitle,
                                              maxLines: 1,
                                              overflow: TextOverflow.ellipsis,
                                              style: const TextStyle(
                                                color: KaarbitTheme.textMuted,
                                                fontSize: 11.5,
                                              ),
                                            ),
                                        ],
                                      ),
                                    ),
                                    if (cap != null) ...<Widget>[
                                      Container(
                                        margin: const EdgeInsets.only(right: 8),
                                        padding: const EdgeInsets.symmetric(
                                          horizontal: 8,
                                          vertical: 3,
                                        ),
                                        decoration: BoxDecoration(
                                          color: KaarbitTheme.warningAmber
                                              .withValues(alpha: 0.2),
                                          borderRadius:
                                              BorderRadius.circular(999),
                                          border: Border.all(
                                            color: KaarbitTheme.warningAmber,
                                          ),
                                        ),
                                        child: Text(
                                          'PREVIEW ${cap.inSeconds}s',
                                          style: const TextStyle(
                                            color: KaarbitTheme.warningAmber,
                                            fontSize: 9.5,
                                            fontWeight: FontWeight.w800,
                                          ),
                                        ),
                                      ),
                                    ],
                                    if (!isCompact || cap == null)
                                      Container(
                                        padding: const EdgeInsets.symmetric(
                                          horizontal: 9,
                                          vertical: 3,
                                        ),
                                        decoration: BoxDecoration(
                                          color: KaarbitTheme.accent,
                                          borderRadius:
                                              BorderRadius.circular(999),
                                        ),
                                        child: const Text(
                                          'DIRECT',
                                          style: TextStyle(
                                            color: KaarbitTheme.textOnAccent,
                                            fontSize: 10,
                                            fontWeight: FontWeight.w900,
                                            letterSpacing: 0.6,
                                          ),
                                        ),
                                      ),
                                  ],
                                ),
                              ),

                              // Center overlay: Rewind 10s / Play-Pause / Forward 10s
                              Expanded(
                                child: Center(
                                  child: Row(
                                    mainAxisSize: MainAxisSize.min,
                                    children: <Widget>[
                                      _CenterCircleControl(
                                        key: const Key('cinema_center_rewind_10'),
                                        tooltip: 'Rewind 10s (J / Left)',
                                        icon: Icons.replay_10_rounded,
                                        size: 44,
                                        iconSize: 24,
                                        onPressed: () => _triggerSkip(
                                          const Duration(seconds: -10),
                                        ),
                                      ),
                                      const SizedBox(width: 20),
                                      _CenterCircleControl(
                                        key: const Key('cinema_center_play_pause'),
                                        tooltip: c.isPlaying
                                            ? 'Pause (Space / K)'
                                            : 'Play (Space / K)',
                                        icon: c.isPlaying
                                            ? Icons.pause_rounded
                                            : Icons.play_arrow_rounded,
                                        size: 58,
                                        iconSize: 32,
                                        primary: true,
                                        onPressed: () {
                                          c.togglePlayPause();
                                          _revealHud();
                                        },
                                      ),
                                      const SizedBox(width: 20),
                                      _CenterCircleControl(
                                        key: const Key('cinema_center_forward_10'),
                                        tooltip: 'Forward 10s (L / Right)',
                                        icon: Icons.forward_10_rounded,
                                        size: 44,
                                        iconSize: 24,
                                        onPressed: () => _triggerSkip(
                                          const Duration(seconds: 10),
                                        ),
                                      ),
                                    ],
                                  ),
                                ),
                              ),

                              // Bottom gradient scrim: Scrub bar + transport + speed + fullscreen
                              Container(
                                padding: const EdgeInsets.fromLTRB(14, 12, 14, 10),
                                decoration: BoxDecoration(
                                  gradient: LinearGradient(
                                    begin: Alignment.bottomCenter,
                                    end: Alignment.topCenter,
                                    colors: <Color>[
                                      KaarbitTheme.canvas.withValues(alpha: 0.92),
                                      KaarbitTheme.canvas.withValues(alpha: 0.0),
                                    ],
                                  ),
                                ),
                                child: Column(
                                  mainAxisSize: MainAxisSize.min,
                                  children: <Widget>[
                                    _CinemaScrubBar(
                                      key: const Key('cinema_scrub_bar'),
                                      position: c.position,
                                      buffered: c.buffered,
                                      duration: c.effectiveDuration,
                                      onScrubStart: () {
                                        setState(() => _isScrubbing = true);
                                        _autoHideTimer?.cancel();
                                      },
                                      onScrubEnd: () {
                                        setState(() => _isScrubbing = false);
                                        _scheduleAutoHideIfPlaying();
                                      },
                                      onSeek: (target) => c.seek(target),
                                    ),
                                    const SizedBox(height: 6),
                                    Row(
                                      children: <Widget>[
                                        IconButton(
                                          key: const Key('cinema_play_pause_btn'),
                                          tooltip: c.isPlaying
                                              ? 'Pause (Space)'
                                              : 'Play (Space)',
                                          padding: EdgeInsets.zero,
                                          constraints: const BoxConstraints(
                                            minWidth: 32,
                                            minHeight: 32,
                                          ),
                                          onPressed: () {
                                            c.togglePlayPause();
                                            _revealHud();
                                          },
                                          icon: Icon(
                                            c.isPlaying
                                                ? Icons.pause_rounded
                                                : Icons.play_arrow_rounded,
                                            color: KaarbitTheme.textPrimary,
                                          ),
                                        ),
                                        if (!isCompact) ...<Widget>[
                                          IconButton(
                                            key: const Key('cinema_rewind_10_btn'),
                                            tooltip: '-10s',
                                            padding: EdgeInsets.zero,
                                            constraints: const BoxConstraints(
                                              minWidth: 32,
                                              minHeight: 32,
                                            ),
                                            onPressed: () => _triggerSkip(
                                              const Duration(seconds: -10),
                                            ),
                                            icon: const Icon(
                                              Icons.replay_10_rounded,
                                              size: 19,
                                              color: KaarbitTheme.textPrimary,
                                            ),
                                          ),
                                          IconButton(
                                            key: const Key('cinema_forward_10_btn'),
                                            tooltip: '+10s',
                                            padding: EdgeInsets.zero,
                                            constraints: const BoxConstraints(
                                              minWidth: 32,
                                              minHeight: 32,
                                            ),
                                            onPressed: () => _triggerSkip(
                                              const Duration(seconds: 10),
                                            ),
                                            icon: const Icon(
                                              Icons.forward_10_rounded,
                                              size: 19,
                                              color: KaarbitTheme.textPrimary,
                                            ),
                                          ),
                                        ],
                                        MouseRegion(
                                          onEnter: (_) => setState(
                                            () => _volumeHovered = true,
                                          ),
                                          onExit: (_) => setState(
                                            () => _volumeHovered = false,
                                          ),
                                          child: Row(
                                            mainAxisSize: MainAxisSize.min,
                                            children: <Widget>[
                                              IconButton(
                                                key: const Key('cinema_mute_btn'),
                                                tooltip: c.isMuted
                                                    ? 'Unmute (M)'
                                                    : 'Mute (M)',
                                                padding: EdgeInsets.zero,
                                                constraints: const BoxConstraints(
                                                  minWidth: 32,
                                                  minHeight: 32,
                                                ),
                                                onPressed: () {
                                                  c.toggleMute();
                                                  _revealHud();
                                                },
                                                icon: Icon(
                                                  c.isMuted || c.volume == 0
                                                      ? Icons.volume_off_rounded
                                                      : Icons.volume_up_rounded,
                                                  size: 19,
                                                  color: c.isMuted
                                                      ? KaarbitTheme.dangerRed
                                                      : KaarbitTheme.textPrimary,
                                                ),
                                              ),
                                              AnimatedContainer(
                                                duration: reduced
                                                    ? Duration.zero
                                                    : const Duration(
                                                        milliseconds: 160,
                                                      ),
                                                width: _volumeHovered ? 84 : 0,
                                                curve: Curves.easeOutCubic,
                                                clipBehavior: Clip.hardEdge,
                                                decoration: const BoxDecoration(),
                                                child: SliderTheme(
                                                  data: SliderTheme.of(context)
                                                      .copyWith(
                                                    trackHeight: 2.5,
                                                    thumbShape:
                                                        const RoundSliderThumbShape(
                                                      enabledThumbRadius: 4.5,
                                                    ),
                                                    overlayShape:
                                                        const RoundSliderOverlayShape(
                                                      overlayRadius: 9,
                                                    ),
                                                  ),
                                                  child: Slider(
                                                    value: c.isMuted
                                                        ? 0.0
                                                        : c.volume,
                                                    onChanged: (v) {
                                                      c.setVolume(v);
                                                      _revealHud();
                                                    },
                                                  ),
                                                ),
                                              ),
                                            ],
                                          ),
                                        ),
                                        const SizedBox(width: 6),
                                        Flexible(
                                          child: Text(
                                            '${_formatCinemaTime(c.position)} / ${_formatCinemaTime(c.effectiveDuration)}',
                                            maxLines: 1,
                                            overflow: TextOverflow.ellipsis,
                                            style: KaarbitTheme.tabularMetric(
                                              fontSize: 12,
                                              fontWeight: FontWeight.w700,
                                              color: KaarbitTheme.textPrimary,
                                            ),
                                          ),
                                        ),
                                        const Spacer(),
                                        PopupMenuButton<double>(
                                          key: const Key('cinema_speed_btn'),
                                          tooltip: 'Playback Speed',
                                          initialValue: c.playbackRate,
                                          onSelected: (rate) {
                                            c.setPlaybackRate(rate);
                                            _revealHud();
                                          },
                                          itemBuilder: (_) => PlaybackController
                                              .supportedRates
                                              .map(
                                                (r) => PopupMenuItem<double>(
                                                  value: r,
                                                  child: Text(
                                                    '${_formatRate(r)}x',
                                                    style: TextStyle(
                                                      fontWeight: r ==
                                                              c.playbackRate
                                                          ? FontWeight.w800
                                                          : FontWeight.w500,
                                                    ),
                                                  ),
                                                ),
                                              )
                                              .toList(growable: false),
                                          child: Container(
                                            padding: const EdgeInsets.symmetric(
                                              horizontal: 8,
                                              vertical: 4,
                                            ),
                                            decoration: BoxDecoration(
                                              color: KaarbitTheme.elevated
                                                  .withValues(alpha: 0.85),
                                              borderRadius:
                                                  BorderRadius.circular(6),
                                              border: Border.all(
                                                color: KaarbitTheme.border,
                                              ),
                                            ),
                                            child: Text(
                                              '${_formatRate(c.playbackRate)}x',
                                              style: KaarbitTheme.tabularMetric(
                                                fontSize: 11.5,
                                                color: KaarbitTheme.textPrimary,
                                              ),
                                            ),
                                          ),
                                        ),
                                        SizedBox(width: isCompact ? 4 : 8),
                                        _CinemaSubtitleMenuButton(
                                          controller: c,
                                          onRevealHud: _revealHud,
                                        ),
                                        if (!isCompact) ...<Widget>[
                                          const SizedBox(width: 8),
                                          Container(
                                            padding: const EdgeInsets.symmetric(
                                              horizontal: 7,
                                              vertical: 3,
                                            ),
                                            decoration: BoxDecoration(
                                              color: KaarbitTheme.card
                                                  .withValues(alpha: 0.85),
                                              borderRadius:
                                                  BorderRadius.circular(6),
                                              border: Border.all(
                                                color: KaarbitTheme.hairlineSoft,
                                              ),
                                            ),
                                            child: Text(
                                              item?.qualityLabel ?? 'DIRECT',
                                              style: const TextStyle(
                                                color: KaarbitTheme.textMuted,
                                                fontSize: 10,
                                                fontWeight: FontWeight.w800,
                                              ),
                                            ),
                                          ),
                                        ],
                                        const SizedBox(width: 4),
                                        IconButton(
                                          key: const Key('cinema_fullscreen_btn'),
                                          tooltip: widget.isFullscreen
                                              ? 'Exit Fullscreen (F)'
                                              : 'Fullscreen (F)',
                                          padding: EdgeInsets.zero,
                                          constraints: const BoxConstraints(
                                            minWidth: 32,
                                            minHeight: 32,
                                          ),
                                          onPressed: _handleFullscreenToggle,
                                          icon: Icon(
                                            widget.isFullscreen
                                                ? Icons.fullscreen_exit_rounded
                                                : Icons.fullscreen_rounded,
                                            color: KaarbitTheme.textPrimary,
                                          ),
                                        ),
                                      ],
                                    ),
                                  ],
                                ),
                              ),
                            ],
                          ),
                        ),
                      ),
                    ],
                  );
                },
              );
            },
          ),
        ),
      ),
    );

    if (widget.aspectRatio != null && !widget.isFullscreen) {
      return AspectRatio(
        aspectRatio: widget.aspectRatio!,
        child: content,
      );
    }
    return content;
  }
}

class _CinemaSubtitleMenuButton extends StatelessWidget {
  const _CinemaSubtitleMenuButton({
    required this.controller,
    required this.onRevealHud,
  });

  final PlaybackController controller;
  final VoidCallback onRevealHud;

  static const String _offValue = '__sub_off__';
  static const String _loadExternalValue = '__sub_load_file__';

  Future<void> _pickSubtitleFile() async {
    final picked = await FilePicker.pickFile(
      type: FileType.custom,
      allowedExtensions: const <String>['srt', 'vtt', 'ass'],
      dialogTitle: 'Select Subtitle File (.srt, .vtt, .ass)',
    );
    final path = picked?.path;
    if (path != null && path.isNotEmpty) {
      await controller.loadExternalSubtitleFile(path);
    }
  }

  @override
  Widget build(BuildContext context) {
    final enabled = controller.subtitlesEnabled;
    final activeId = controller.activeSubtitleTrack?.id ?? '';
    final tracks = controller.subtitleTracks;

    return PopupMenuButton<String>(
      key: const Key('cinema_cc_btn'),
      tooltip: enabled ? 'Subtitles On (C)' : 'Subtitles / CC (C)',
      onOpened: onRevealHud,
      onSelected: (value) async {
        onRevealHud();
        if (value == _offValue) {
          await controller.selectSubtitleTrack(null);
          return;
        }
        if (value == _loadExternalValue) {
          await _pickSubtitleFile();
          return;
        }
        SubtitleTrackOption? chosen;
        for (final t in tracks) {
          if (t.id == value) {
            chosen = t;
            break;
          }
        }
        if (chosen != null) {
          await controller.selectSubtitleTrack(chosen);
        }
      },
      itemBuilder: (_) => <PopupMenuEntry<String>>[
        PopupMenuItem<String>(
          key: const Key('cinema_cc_off_item'),
          value: _offValue,
          child: Row(
            children: <Widget>[
              Icon(
                !enabled ? Icons.check_rounded : Icons.closed_caption_disabled_outlined,
                size: 16,
                color: !enabled ? KaarbitTheme.textPrimary : KaarbitTheme.textMuted,
              ),
              const SizedBox(width: 8),
              Text(
                'Subtitles Off',
                style: TextStyle(
                  fontWeight: !enabled ? FontWeight.w700 : FontWeight.w500,
                ),
              ),
            ],
          ),
        ),
        if (tracks.isNotEmpty) const PopupMenuDivider(),
        ...tracks.map(
          (t) {
            final isSelected = enabled && t.id == activeId;
            return PopupMenuItem<String>(
              key: Key('cinema_cc_track_${t.id}'),
              value: t.id,
              child: Row(
                children: <Widget>[
                  Icon(
                    isSelected ? Icons.check_rounded : Icons.subtitles_outlined,
                    size: 16,
                    color: isSelected
                        ? KaarbitTheme.ownedGreen
                        : KaarbitTheme.textMuted,
                  ),
                  const SizedBox(width: 8),
                  Flexible(
                    child: Text(
                      t.label,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        fontWeight: isSelected ? FontWeight.w700 : FontWeight.w500,
                      ),
                    ),
                  ),
                ],
              ),
            );
          },
        ),
        const PopupMenuDivider(),
        const PopupMenuItem<String>(
          key: Key('cinema_cc_load_file_item'),
          value: _loadExternalValue,
          child: Row(
            children: <Widget>[
              Icon(
                Icons.folder_open_rounded,
                size: 16,
                color: KaarbitTheme.textMuted,
              ),
              SizedBox(width: 8),
              Flexible(
                child: Text(
                  'Load Subtitle File (.srt / .vtt / .ass)...',
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                ),
              ),
            ],
          ),
        ),
      ],
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 4),
        decoration: BoxDecoration(
          color: enabled
              ? KaarbitTheme.accent
              : KaarbitTheme.elevated.withValues(alpha: 0.85),
          borderRadius: BorderRadius.circular(6),
          border: Border.all(
            color: enabled ? KaarbitTheme.accent : KaarbitTheme.border,
          ),
        ),
        child: Text(
          'CC',
          style: KaarbitTheme.tabularMetric(
            fontSize: 11.5,
            fontWeight: FontWeight.w800,
            color: enabled
                ? KaarbitTheme.textOnAccent
                : KaarbitTheme.textPrimary,
          ),
        ),
      ),
    );
  }
}

class _CenterCircleControl extends StatelessWidget {
  const _CenterCircleControl({
    super.key,
    required this.tooltip,
    required this.icon,
    required this.size,
    required this.iconSize,
    required this.onPressed,
    this.primary = false,
  });

  final String tooltip;
  final IconData icon;
  final double size;
  final double iconSize;
  final VoidCallback onPressed;
  final bool primary;

  @override
  Widget build(BuildContext context) {
    return Tooltip(
      message: tooltip,
      child: Material(
        color: primary
            ? KaarbitTheme.accent
            : KaarbitTheme.canvas.withValues(alpha: 0.72),
        shape: CircleBorder(
          side: BorderSide(
            color: primary ? KaarbitTheme.accentHover : KaarbitTheme.activeBorder,
          ),
        ),
        child: InkWell(
          customBorder: const CircleBorder(),
          onTap: onPressed,
          child: SizedBox(
            width: size,
            height: size,
            child: Icon(
              icon,
              size: iconSize,
              color:
                  primary ? KaarbitTheme.textOnAccent : KaarbitTheme.textPrimary,
            ),
          ),
        ),
      ),
    );
  }
}

class _CinemaScrubBar extends StatefulWidget {
  const _CinemaScrubBar({
    super.key,
    required this.position,
    required this.buffered,
    required this.duration,
    required this.onScrubStart,
    required this.onScrubEnd,
    required this.onSeek,
  });

  final Duration position;
  final Duration buffered;
  final Duration duration;
  final VoidCallback onScrubStart;
  final VoidCallback onScrubEnd;
  final ValueChanged<Duration> onSeek;

  @override
  State<_CinemaScrubBar> createState() => _CinemaScrubBarState();
}

class _CinemaScrubBarState extends State<_CinemaScrubBar> {
  bool _hovered = false;
  bool _dragging = false;
  double? _hoverFrac;

  void _updateHover(Offset localPos, double width) {
    if (width <= 0) return;
    setState(() {
      _hoverFrac = (localPos.dx / width).clamp(0.0, 1.0);
    });
  }

  void _seekAt(Offset localPos, double width) {
    if (width <= 0 || widget.duration <= Duration.zero) return;
    final frac = (localPos.dx / width).clamp(0.0, 1.0);
    final ms = (widget.duration.inMilliseconds * frac).round();
    widget.onSeek(Duration(milliseconds: ms));
  }

  @override
  Widget build(BuildContext context) {
    final totalMs = widget.duration.inMilliseconds;
    final playedFrac = totalMs > 0
        ? (widget.position.inMilliseconds / totalMs).clamp(0.0, 1.0)
        : 0.0;
    final bufferedFrac = totalMs > 0
        ? (widget.buffered.inMilliseconds / totalMs).clamp(0.0, 1.0)
        : 0.0;
    final active = _hovered || _dragging;

    return LayoutBuilder(
      builder: (context, constraints) {
        final width = constraints.maxWidth;
        final hoverDuration = (_hoverFrac != null && totalMs > 0)
            ? Duration(milliseconds: (totalMs * _hoverFrac!).round())
            : null;
        final thumbRadius = active ? 6.5 : 4.0;
        final trackHeight = active ? 5.0 : 3.2;

        return MouseRegion(
          cursor: SystemMouseCursors.click,
          onEnter: (_) => setState(() => _hovered = true),
          onHover: (event) => _updateHover(event.localPosition, width),
          onExit: (_) => setState(() {
            _hovered = false;
            _hoverFrac = null;
          }),
          child: GestureDetector(
            behavior: HitTestBehavior.opaque,
            onTapDown: (details) => _seekAt(details.localPosition, width),
            onHorizontalDragStart: (details) {
              setState(() => _dragging = true);
              widget.onScrubStart();
              _updateHover(details.localPosition, width);
              _seekAt(details.localPosition, width);
            },
            onHorizontalDragUpdate: (details) {
              _updateHover(details.localPosition, width);
              _seekAt(details.localPosition, width);
            },
            onHorizontalDragEnd: (_) {
              setState(() => _dragging = false);
              widget.onScrubEnd();
            },
            child: SizedBox(
              height: 32,
              child: Stack(
                clipBehavior: Clip.none,
                alignment: Alignment.centerLeft,
                children: <Widget>[
                  if (active && hoverDuration != null && _hoverFrac != null)
                    Positioned(
                      left: ((_hoverFrac! * width) - 26).clamp(
                        0.0,
                        (width - 52).clamp(0.0, width),
                      ),
                      top: -22,
                      child: Container(
                        padding: const EdgeInsets.symmetric(
                          horizontal: 6,
                          vertical: 2,
                        ),
                        decoration: BoxDecoration(
                          color: KaarbitTheme.canvas.withValues(alpha: 0.92),
                          borderRadius: BorderRadius.circular(4),
                          border: Border.all(color: KaarbitTheme.activeBorder),
                        ),
                        child: Text(
                          _formatCinemaTime(hoverDuration),
                          style: KaarbitTheme.tabularMetric(
                            fontSize: 10.5,
                            color: KaarbitTheme.textPrimary,
                          ),
                        ),
                      ),
                    ),
                  // Base track
                  Container(
                    height: trackHeight,
                    decoration: BoxDecoration(
                      color: KaarbitTheme.elevated,
                      borderRadius: BorderRadius.circular(999),
                    ),
                  ),
                  // Buffered track
                  FractionallySizedBox(
                    widthFactor: bufferedFrac,
                    child: Container(
                      height: trackHeight,
                      decoration: BoxDecoration(
                        color: KaarbitTheme.textPrimary.withValues(alpha: 0.30),
                        borderRadius: BorderRadius.circular(999),
                      ),
                    ),
                  ),
                  // Played Warm Mayonnaise track
                  FractionallySizedBox(
                    widthFactor: playedFrac,
                    child: Container(
                      height: trackHeight,
                      decoration: BoxDecoration(
                        color: KaarbitTheme.scrubberFill,
                        borderRadius: BorderRadius.circular(999),
                      ),
                    ),
                  ),
                  // Smooth expanding thumb
                  Positioned(
                    left: ((playedFrac * width) - thumbRadius).clamp(
                      0.0,
                      (width - thumbRadius * 2).clamp(0.0, width),
                    ),
                    child: AnimatedContainer(
                      duration: const Duration(milliseconds: 120),
                      width: thumbRadius * 2,
                      height: thumbRadius * 2,
                      decoration: const BoxDecoration(
                        color: KaarbitTheme.textPrimary,
                        shape: BoxShape.circle,
                      ),
                    ),
                  ),
                ],
              ),
            ),
          ),
        );
      },
    );
  }
}

String _formatRate(double rate) {
  if (rate == rate.roundToDouble()) {
    return rate.toStringAsFixed(0);
  }
  final s = rate.toStringAsFixed(2);
  return s.endsWith('0') ? s.substring(0, s.length - 1) : s;
}

String _formatCinemaTime(Duration d) {
  final totalSeconds = d.inSeconds < 0 ? 0 : d.inSeconds;
  final hours = totalSeconds ~/ 3600;
  final minutes = (totalSeconds % 3600) ~/ 60;
  final seconds = totalSeconds % 60;
  final secStr = seconds.toString().padLeft(2, '0');
  final minStr = minutes.toString().padLeft(2, '0');
  return hours > 0 ? '$hours:$minStr:$secStr' : '$minStr:$secStr';
}
