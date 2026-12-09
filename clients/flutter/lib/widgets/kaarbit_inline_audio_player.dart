import 'package:material_ui/material_ui.dart';

import '../services/playback_controller.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import 'cover_artwork.dart';

/// Localized inline audio player embedded directly inside Discover, Storefront,
/// Pack Details, Series, and My Library. Shares the single `PlaybackController`.
class KaarbitInlineAudioPlayer extends StatefulWidget {
  const KaarbitInlineAudioPlayer({
    super.key,
    required this.controller,
    required this.surfaceId,
    this.onDismiss,
    this.onRetry,
  });

  final PlaybackController controller;
  final String surfaceId;
  final VoidCallback? onDismiss;
  final VoidCallback? onRetry;

  @override
  State<KaarbitInlineAudioPlayer> createState() =>
      _KaarbitInlineAudioPlayerState();
}

class _KaarbitInlineAudioPlayerState extends State<KaarbitInlineAudioPlayer> {
  @override
  void initState() {
    super.initState();
    widget.controller.setInlineSurfaceActive(widget.surfaceId, true);
  }

  @override
  void didUpdateWidget(covariant KaarbitInlineAudioPlayer oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.surfaceId != widget.surfaceId ||
        oldWidget.controller != widget.controller) {
      oldWidget.controller.setInlineSurfaceActive(oldWidget.surfaceId, false);
      widget.controller.setInlineSurfaceActive(widget.surfaceId, true);
    }
  }

  @override
  void dispose() {
    widget.controller.setInlineSurfaceActive(widget.surfaceId, false);
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: widget.controller,
      builder: (context, _) {
        final c = widget.controller;
        final item = c.currentItem;
        if (item == null) {
          return const SizedBox.shrink();
        }
        final cap = c.activePreviewCap;
        final total = c.effectiveDuration;
        final maxMs =
            total.inMilliseconds > 0 ? total.inMilliseconds.toDouble() : 1.0;
        final posMs =
            c.position.inMilliseconds.clamp(0, maxMs.toInt()).toDouble();
        final remaining = total > c.position ? total - c.position : Duration.zero;

        return Container(
          padding: const EdgeInsets.all(14),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(14),
            border: Border.all(color: KaarbitTheme.activeBorder, width: 1.2),
            boxShadow: <BoxShadow>[
              BoxShadow(
                color: Colors.black.withValues(alpha: 0.42),
                blurRadius: 20,
                offset: const Offset(0, 8),
              ),
            ],
          ),
          child: LayoutBuilder(
            builder: (context, constraints) {
              final isWide = constraints.maxWidth >= 620;
              final isCompact = constraints.maxWidth < 420;
              return Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: <Widget>[
                  Row(
                    children: <Widget>[
                      SizedBox(
                        width: 46,
                        height: 46,
                        child: CoverArtwork(
                          coverArtB64: item.coverArtB64,
                          coverUrl: item.coverUrl,
                          aspectRatio: 1.0,
                          borderRadius: 8,
                          isVideo: item.isVideo,
                        ),
                      ),
                      const SizedBox(width: 12),
                      Expanded(
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: <Widget>[
                            Row(
                              children: <Widget>[
                                KaarbitEqualizerBars(
                                  active: c.isPlaying,
                                  size: 14,
                                  color: KaarbitTheme.textPrimary,
                                ),
                                const SizedBox(width: 8),
                                Expanded(
                                  child: Text(
                                    item.title,
                                    maxLines: 1,
                                    overflow: TextOverflow.ellipsis,
                                    style: const TextStyle(
                                      color: KaarbitTheme.textPrimary,
                                      fontSize: 14.5,
                                      fontWeight: FontWeight.w800,
                                    ),
                                  ),
                                ),
                                const SizedBox(width: 8),
                                _BadgePill(
                                  label: cap != null
                                      ? 'PREVIEW ${cap.inSeconds}s'
                                      : item.qualityLabel,
                                  highlighted: cap == null,
                                ),
                              ],
                            ),
                            const SizedBox(height: 3),
                            Row(
                              children: <Widget>[
                                Expanded(
                                  child: Text(
                                    c.previewLimitReached
                                        ? 'Preview ended (${cap?.inSeconds ?? 30}s cap)'
                                        : (item.subtitle.isNotEmpty
                                            ? item.subtitle
                                            : item.artist),
                                    maxLines: 1,
                                    overflow: TextOverflow.ellipsis,
                                    style: const TextStyle(
                                      color: KaarbitTheme.textMuted,
                                      fontSize: 12,
                                    ),
                                  ),
                                ),
                                if (isWide) ...<Widget>[
                                  const SizedBox(width: 10),
                                  KaarbitWaveformBars(
                                    active: c.isPlaying,
                                    barCount: 14,
                                    height: 18,
                                    color: KaarbitTheme.textPrimary,
                                  ),
                                ],
                              ],
                            ),
                          ],
                        ),
                      ),
                      const SizedBox(width: 8),
                      if (c.isBuffering)
                        const Padding(
                          padding: EdgeInsets.only(right: 6),
                          child: SizedBox(
                            width: 18,
                            height: 18,
                            child: CircularProgressIndicator(
                              strokeWidth: 2,
                              color: KaarbitTheme.textPrimary,
                            ),
                          ),
                        ),
                      IconButton(
                        key: const Key('inline_audio_dismiss'),
                        tooltip: 'Minimize to bottom bar',
                        onPressed: widget.onDismiss ?? c.dismissInlinePlayer,
                        icon: const Icon(
                          Icons.keyboard_arrow_down_rounded,
                          color: KaarbitTheme.textMuted,
                        ),
                      ),
                    ],
                  ),
                  if (c.lastError != null && c.lastError!.trim().isNotEmpty) ...<Widget>[
                    const SizedBox(height: 8),
                    Container(
                      padding: const EdgeInsets.symmetric(
                        horizontal: 10,
                        vertical: 6,
                      ),
                      decoration: BoxDecoration(
                        color: KaarbitTheme.dangerRed.withValues(alpha: 0.14),
                        borderRadius: BorderRadius.circular(8),
                        border: Border.all(
                          color: KaarbitTheme.dangerRed.withValues(alpha: 0.5),
                        ),
                      ),
                      child: Row(
                        children: <Widget>[
                          const Icon(
                            Icons.error_outline_rounded,
                            size: 16,
                            color: KaarbitTheme.dangerRed,
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: Text(
                              c.lastError!,
                              maxLines: 2,
                              overflow: TextOverflow.ellipsis,
                              style: const TextStyle(
                                color: KaarbitTheme.textPrimary,
                                fontSize: 12,
                              ),
                            ),
                          ),
                          TextButton(
                            key: const Key('inline_audio_retry'),
                            onPressed: widget.onRetry ?? c.retryCurrent,
                            child: const Text('Retry'),
                          ),
                        ],
                      ),
                    ),
                  ],
                  const SizedBox(height: 8),
                  Row(
                    children: <Widget>[
                      Text(
                        _formatTime(c.position),
                        style: KaarbitTheme.tabularMetric(
                          fontSize: 11.5,
                          fontWeight: FontWeight.w600,
                          color: KaarbitTheme.textMuted,
                        ),
                      ),
                      Expanded(
                        child: SliderTheme(
                          data: SliderTheme.of(context).copyWith(
                            trackHeight: isCompact ? 4.0 : 3.5,
                            activeTrackColor: KaarbitTheme.scrubberFill,
                            inactiveTrackColor: KaarbitTheme.elevated,
                            thumbColor: KaarbitTheme.scrubberFill,
                            thumbShape: RoundSliderThumbShape(
                              enabledThumbRadius: isCompact ? 7 : 6,
                            ),
                            overlayShape: RoundSliderOverlayShape(
                              overlayRadius: isCompact ? 16 : 12,
                            ),
                          ),
                          child: Slider(
                            key: const Key('inline_audio_scrubber'),
                            value: posMs,
                            min: 0,
                            max: maxMs,
                            onChanged: (v) => c.seek(
                              Duration(milliseconds: v.round()),
                            ),
                          ),
                        ),
                      ),
                      Text(
                        !isCompact && total > Duration.zero
                            ? '-${_formatTime(remaining)} / ${_formatTime(total)}'
                            : _formatTime(total),
                        style: KaarbitTheme.tabularMetric(
                          fontSize: 11.5,
                          fontWeight: FontWeight.w600,
                          color: KaarbitTheme.textMuted,
                        ),
                      ),
                    ],
                  ),
                  const SizedBox(height: 4),
                  Row(
                    children: <Widget>[
                      if (c.queue.length > 1) ...<Widget>[
                        IconButton(
                          tooltip: 'Previous',
                          padding: isCompact ? EdgeInsets.zero : null,
                          constraints: isCompact
                              ? const BoxConstraints(minWidth: 32, minHeight: 32)
                              : null,
                          onPressed: c.hasPrevious ? c.previous : null,
                          icon: const Icon(Icons.skip_previous_rounded, size: 20),
                        ),
                      ],
                      IconButton(
                        key: const Key('inline_audio_rewind_10'),
                        tooltip: 'Rewind 10s',
                        padding: isCompact ? EdgeInsets.zero : null,
                        constraints: isCompact
                            ? const BoxConstraints(minWidth: 34, minHeight: 34)
                            : null,
                        onPressed: () =>
                            c.seekBy(const Duration(seconds: -10)),
                        icon: const Icon(Icons.replay_10_rounded, size: 20),
                      ),
                      const SizedBox(width: 4),
                      SizedBox(
                        width: 38,
                        height: 38,
                        child: FilledButton(
                          key: const Key('inline_audio_play_pause'),
                          onPressed: c.togglePlayPause,
                          style: FilledButton.styleFrom(
                            padding: EdgeInsets.zero,
                            backgroundColor: KaarbitTheme.accent,
                            foregroundColor: KaarbitTheme.textOnAccent,
                            shape: const CircleBorder(),
                          ),
                          child: Icon(
                            c.isPlaying
                                ? Icons.pause_rounded
                                : Icons.play_arrow_rounded,
                            size: 22,
                          ),
                        ),
                      ),
                      const SizedBox(width: 4),
                      IconButton(
                        key: const Key('inline_audio_forward_10'),
                        tooltip: 'Forward 10s',
                        padding: isCompact ? EdgeInsets.zero : null,
                        constraints: isCompact
                            ? const BoxConstraints(minWidth: 34, minHeight: 34)
                            : null,
                        onPressed: () =>
                            c.seekBy(const Duration(seconds: 10)),
                        icon: const Icon(Icons.forward_10_rounded, size: 20),
                      ),
                      if (c.queue.length > 1) ...<Widget>[
                        IconButton(
                          tooltip: 'Next',
                          padding: isCompact ? EdgeInsets.zero : null,
                          constraints: isCompact
                              ? const BoxConstraints(minWidth: 32, minHeight: 32)
                              : null,
                          onPressed: c.hasNext ? c.next : null,
                          icon: const Icon(Icons.skip_next_rounded, size: 20),
                        ),
                      ],
                      const Spacer(),
                      IconButton(
                        key: const Key('inline_audio_mute'),
                        tooltip: c.isMuted ? 'Unmute' : 'Mute',
                        padding: isCompact ? EdgeInsets.zero : null,
                        constraints: isCompact
                            ? const BoxConstraints(minWidth: 34, minHeight: 34)
                            : null,
                        onPressed: c.toggleMute,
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
                      if (isWide)
                        SizedBox(
                          width: 104,
                          child: SliderTheme(
                            data: SliderTheme.of(context).copyWith(
                              trackHeight: 2.8,
                              thumbShape: const RoundSliderThumbShape(
                                enabledThumbRadius: 5,
                              ),
                              overlayShape: const RoundSliderOverlayShape(
                                overlayRadius: 10,
                              ),
                            ),
                            child: Slider(
                              value: c.isMuted ? 0.0 : c.volume,
                              onChanged: c.setVolume,
                            ),
                          ),
                        ),
                    ],
                  ),
                ],
              );
            },
          ),
        );
      },
    );
  }
}

class _BadgePill extends StatelessWidget {
  const _BadgePill({required this.label, required this.highlighted});

  final String label;
  final bool highlighted;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
      decoration: BoxDecoration(
        color: highlighted
            ? KaarbitTheme.accent
            : KaarbitTheme.warningAmber.withValues(alpha: 0.18),
        borderRadius: BorderRadius.circular(999),
        border: highlighted
            ? null
            : Border.all(
                color: KaarbitTheme.warningAmber.withValues(alpha: 0.65),
              ),
      ),
      child: Text(
        label,
        style: TextStyle(
          color: highlighted
              ? KaarbitTheme.textOnAccent
              : KaarbitTheme.warningAmber,
          fontSize: 9.5,
          fontWeight: FontWeight.w900,
          letterSpacing: 0.5,
        ),
      ),
    );
  }
}

String _formatTime(Duration d) {
  final totalSeconds = d.inSeconds < 0 ? 0 : d.inSeconds;
  final hours = totalSeconds ~/ 3600;
  final minutes = (totalSeconds % 3600) ~/ 60;
  final seconds = totalSeconds % 60;
  final secStr = seconds.toString().padLeft(2, '0');
  final minStr = minutes.toString().padLeft(2, '0');
  return hours > 0 ? '$hours:$minStr:$secStr' : '$minStr:$secStr';
}
