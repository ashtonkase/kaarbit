import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';

import '../models/relay_models.dart';
import '../services/playback_controller.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import 'cover_artwork.dart';
import 'kaarbit_cinema_video_player.dart';

/// Fixed-height (`84px`) Bottom Transport Bar mirroring `render_now_playing_bar`
/// in `clients/desktop/src/ui_shell.cpp`:
/// - Left: Track thumbnail/title
/// - Center: Shuffle / Prev / Play-Pause / Stop / Next / Repeat + Seek bar with timestamps
/// - Right: EQ, Queue, Mute, Volume slider, and Fullscreen
class DesktopPlayerBar extends StatelessWidget {
  const DesktopPlayerBar({
    super.key,
    required this.controller,
  });

  final PlaybackController controller;

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: controller,
      builder: (context, _) {
        final item = controller.currentItem;
        final cap = controller.activePreviewCap;
        final total = controller.effectiveDuration;
        final maxMs =
            total.inMilliseconds > 0 ? total.inMilliseconds.toDouble() : 1.0;
        final posMs = controller.position.inMilliseconds
            .clamp(0, maxMs.toInt())
            .toDouble();
        final repeatMode = controller.repeatMode;

        if (controller.hasActiveInlineSurface && item != null) {
          return Container(
            key: const Key('docked_bar_inline_handoff'),
            height: 42,
            padding: const EdgeInsets.symmetric(horizontal: 14),
            decoration: const BoxDecoration(
              color: KaarbitTheme.surface,
              border: Border(top: BorderSide(color: KaarbitTheme.border)),
            ),
            child: Row(
              children: <Widget>[
                KaarbitEqualizerBars(
                  active: controller.isPlaying,
                  size: 14,
                  color: KaarbitTheme.textPrimary,
                ),
                const SizedBox(width: 8),
                Container(
                  padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 2),
                  decoration: BoxDecoration(
                    color: KaarbitTheme.elevated,
                    borderRadius: BorderRadius.circular(999),
                    border: Border.all(color: KaarbitTheme.border),
                  ),
                  child: const Text(
                    'Playing in this view',
                    style: TextStyle(
                      color: KaarbitTheme.textPrimary,
                      fontSize: 10.5,
                      fontWeight: FontWeight.w700,
                    ),
                  ),
                ),
                const SizedBox(width: 10),
                Expanded(
                  child: Text(
                    '${item.title}  •  ${item.artist}',
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: const TextStyle(
                      color: KaarbitTheme.textMuted,
                      fontSize: 12,
                      fontWeight: FontWeight.w600,
                    ),
                  ),
                ),
                _CompactTransportIcon(
                  tooltip: controller.isPlaying ? 'Pause' : 'Play',
                  icon: controller.isPlaying
                      ? Icons.pause_rounded
                      : Icons.play_arrow_rounded,
                  color: KaarbitTheme.textPrimary,
                  onPressed: controller.togglePlayPause,
                ),
                const SizedBox(width: 6),
                SizedBox(
                  height: 26,
                  child: OutlinedButton(
                    onPressed: () => showQueueDialog(context, controller),
                    style: OutlinedButton.styleFrom(
                      padding: const EdgeInsets.symmetric(horizontal: 8),
                      minimumSize: const Size(0, 26),
                    ),
                    child: Text(
                      controller.queue.isEmpty
                          ? 'Queue'
                          : 'Queue (${controller.queue.length})',
                      style: const TextStyle(fontSize: 11),
                    ),
                  ),
                ),
                const SizedBox(width: 6),
                SizedBox(
                  height: 26,
                  child: OutlinedButton(
                    key: const Key('docked_bar_dock_here_btn'),
                    onPressed: controller.dismissInlinePlayer,
                    style: OutlinedButton.styleFrom(
                      padding: const EdgeInsets.symmetric(horizontal: 8),
                      minimumSize: const Size(0, 26),
                    ),
                    child: const Text(
                      'Dock Here',
                      style: TextStyle(fontSize: 11),
                    ),
                  ),
                ),
              ],
            ),
          );
        }

        return Container(
          height: 84,
          padding: const EdgeInsets.symmetric(horizontal: 14),
          decoration: const BoxDecoration(
            color: KaarbitTheme.surface,
            border: Border(top: BorderSide(color: KaarbitTheme.border)),
          ),
          child: Row(
            children: <Widget>[
              // Left: Cover thumbnail + track/movie title (smooth crossfade on track change)
              SizedBox(
                width: 240,
                child: AnimatedSwitcher(
                  duration: KaarbitMotion.playerCrossfadeDuration,
                  switchInCurve: KaarbitMotion.pageCurve,
                  child: Row(
                    key: ValueKey<String>(item?.mediaUrl ?? 'idle'),
                    children: <Widget>[
                      SizedBox(
                        width: 48,
                        height: 48,
                        child: CoverArtwork(
                          coverArtB64: item?.coverArtB64 ?? '',
                          coverUrl: item?.coverUrl ?? '',
                          aspectRatio: 1.0,
                          borderRadius: 6,
                          isVideo: item?.isVideo ?? false,
                        ),
                      ),
                      const SizedBox(width: 10),
                      Expanded(
                        child: Column(
                          mainAxisAlignment: MainAxisAlignment.center,
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: <Widget>[
                            Row(
                              children: <Widget>[
                                Expanded(
                                  child: Text(
                                    item?.title ?? 'Nothing playing',
                                    maxLines: 1,
                                    overflow: TextOverflow.ellipsis,
                                    style: const TextStyle(
                                      color: KaarbitTheme.textPrimary,
                                      fontSize: 13,
                                      fontWeight: FontWeight.w700,
                                    ),
                                  ),
                                ),
                                if (cap != null) ...<Widget>[
                                  const SizedBox(width: 4),
                                  _PreviewPill(cap: cap),
                                ],
                              ],
                            ),
                            const SizedBox(height: 2),
                            Text(
                              controller.previewLimitReached
                                  ? 'Preview ended (${cap?.inSeconds ?? 30}s cap)'
                                  : (controller.lastError ??
                                      item?.artist ??
                                      'Select a track in My Library'),
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: TextStyle(
                                color: controller.lastError != null
                                    ? KaarbitTheme.dangerRed
                                    : KaarbitTheme.textMuted,
                                fontSize: 11,
                              ),
                            ),
                          ],
                        ),
                      ),
                    ],
                  ),
                ),
              ),
              const SizedBox(width: 12),

              // Center: Shuffle / Prev / Play-Pause / Stop / Next / Repeat + Seek scrubber
              Expanded(
                child: Column(
                  mainAxisAlignment: MainAxisAlignment.center,
                  children: <Widget>[
                    SizedBox(
                      height: 36,
                      child: Row(
                        mainAxisAlignment: MainAxisAlignment.center,
                        children: <Widget>[
                          _CompactTransportIcon(
                            tooltip:
                                'Shuffle: ${controller.shuffle ? 'On' : 'Off'}',
                            icon: Icons.shuffle_rounded,
                            color: controller.shuffle
                                ? KaarbitTheme.accentHover
                                : KaarbitTheme.textMuted,
                            onPressed: controller.toggleShuffle,
                          ),
                          const SizedBox(width: 4),
                          _CompactTransportIcon(
                            tooltip: 'Previous',
                            icon: Icons.skip_previous_rounded,
                            color: KaarbitTheme.textPrimary,
                            onPressed: controller.hasPrevious
                                ? controller.previous
                                : null,
                          ),
                          const SizedBox(width: 6),
                          SizedBox(
                            width: 34,
                            height: 34,
                            child: FilledButton(
                              onPressed: item == null
                                  ? null
                                  : controller.togglePlayPause,
                              style: FilledButton.styleFrom(
                                padding: EdgeInsets.zero,
                                backgroundColor: KaarbitTheme.textPrimary,
                                foregroundColor: KaarbitTheme.textOnAccent,
                                disabledBackgroundColor: KaarbitTheme.elevated,
                                disabledForegroundColor:
                                    KaarbitTheme.textMuted.withValues(alpha: 0.4),
                                shape: const CircleBorder(),
                              ),
                              child: Icon(
                                controller.isPlaying
                                    ? Icons.pause_rounded
                                    : Icons.play_arrow_rounded,
                                size: 20,
                              ),
                            ),
                          ),
                          const SizedBox(width: 6),
                          _CompactTransportIcon(
                            tooltip: 'Stop',
                            icon: Icons.stop_rounded,
                            color: KaarbitTheme.textPrimary,
                            onPressed: item == null ? null : controller.stop,
                          ),
                          const SizedBox(width: 4),
                          _CompactTransportIcon(
                            tooltip: 'Next',
                            icon: Icons.skip_next_rounded,
                            color: KaarbitTheme.textPrimary,
                            onPressed:
                                controller.hasNext ? controller.next : null,
                          ),
                          const SizedBox(width: 4),
                          _CompactTransportIcon(
                            tooltip: 'Repeat: ${repeatMode.name}',
                            icon: repeatMode == PlaybackRepeatMode.one
                                ? Icons.repeat_one_rounded
                                : Icons.repeat_rounded,
                            color: repeatMode == PlaybackRepeatMode.off
                                ? KaarbitTheme.textMuted
                                : KaarbitTheme.accentHover,
                            onPressed: controller.cycleRepeatMode,
                          ),
                        ],
                      ),
                    ),
                    SizedBox(
                      height: 26,
                      child: Row(
                        children: <Widget>[
                          Text(
                            _formatDuration(controller.position),
                            style: const TextStyle(
                              color: KaarbitTheme.textMuted,
                              fontSize: 11,
                            ),
                          ),
                          Expanded(
                            child: SliderTheme(
                              data: SliderTheme.of(context).copyWith(
                                trackHeight: 3,
                                thumbShape: const RoundSliderThumbShape(
                                  enabledThumbRadius: 5.5,
                                ),
                                overlayShape: const RoundSliderOverlayShape(
                                  overlayRadius: 11,
                                ),
                              ),
                              child: Slider(
                                value: posMs,
                                min: 0,
                                max: maxMs,
                                onChanged: item == null
                                    ? null
                                    : (v) => controller.seek(
                                          Duration(milliseconds: v.round()),
                                        ),
                              ),
                            ),
                          ),
                          Text(
                            _formatDuration(total),
                            style: const TextStyle(
                              color: KaarbitTheme.textMuted,
                              fontSize: 11,
                            ),
                          ),
                        ],
                      ),
                    ),
                  ],
                ),
              ),
              const SizedBox(width: 12),

              // Right: EQ, Queue, Mute, Volume slider, Fullscreen
              SizedBox(
                width: 310,
                child: Row(
                  mainAxisAlignment: MainAxisAlignment.end,
                  children: <Widget>[
                    _CompactTransportIcon(
                      tooltip:
                          '5-Band Equalizer (${controller.equalizer.presetName})',
                      icon: Icons.equalizer_rounded,
                      color: controller.equalizer.enabled
                          ? KaarbitTheme.accentHover
                          : KaarbitTheme.textMuted,
                      onPressed: () => showEqualizerDialog(context, controller),
                    ),
                    const SizedBox(width: 6),
                    SizedBox(
                      height: 30,
                      child: OutlinedButton(
                        onPressed: () => showQueueDialog(context, controller),
                        style: OutlinedButton.styleFrom(
                          padding: const EdgeInsets.symmetric(horizontal: 10),
                          minimumSize: const Size(0, 30),
                          side: const BorderSide(color: KaarbitTheme.border),
                          backgroundColor: KaarbitTheme.card,
                        ),
                        child: Text(
                          controller.queue.isEmpty
                              ? 'Queue'
                              : 'Queue (${controller.queue.length})',
                          maxLines: 1,
                          style: const TextStyle(fontSize: 12),
                        ),
                      ),
                    ),
                    const SizedBox(width: 6),
                    _CompactTransportIcon(
                      tooltip: controller.isMuted ? 'Unmute (M)' : 'Mute (M)',
                      icon: controller.isMuted || controller.volume == 0
                          ? Icons.volume_off_rounded
                          : Icons.volume_up_rounded,
                      color: controller.isMuted
                          ? KaarbitTheme.dangerRed
                          : KaarbitTheme.textMuted,
                      onPressed: controller.toggleMute,
                    ),
                    Expanded(
                      child: SliderTheme(
                        data: SliderTheme.of(context).copyWith(
                          trackHeight: 3,
                          thumbShape: const RoundSliderThumbShape(
                            enabledThumbRadius: 5,
                          ),
                          overlayShape: const RoundSliderOverlayShape(
                            overlayRadius: 10,
                          ),
                        ),
                        child: Slider(
                          value: controller.isMuted ? 0.0 : controller.volume,
                          onChanged: controller.setVolume,
                        ),
                      ),
                    ),
                    _CompactTransportIcon(
                      tooltip: 'Fullscreen Player (F)',
                      icon: Icons.fullscreen_rounded,
                      color: item != null
                          ? KaarbitTheme.textPrimary
                          : KaarbitTheme.textMuted,
                      onPressed: () => showExpandedPlayer(context, controller),
                    ),
                  ],
                ),
              ),
            ],
          ),
        );
      },
    );
  }
}

class _CompactTransportIcon extends StatelessWidget {
  const _CompactTransportIcon({
    required this.tooltip,
    required this.icon,
    required this.color,
    required this.onPressed,
  });

  final String tooltip;
  final IconData icon;
  final Color color;
  final VoidCallback? onPressed;

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      width: 32,
      height: 30,
      child: IconButton(
        tooltip: tooltip,
        padding: EdgeInsets.zero,
        visualDensity: VisualDensity.compact,
        iconSize: 18,
        color: color,
        disabledColor: KaarbitTheme.textMuted.withValues(alpha: 0.38),
        onPressed: onPressed,
        icon: Icon(icon),
      ),
    );
  }
}

Future<void> showEqualizerDialog(
  BuildContext context,
  PlaybackController controller,
) {
  return showDialog<void>(
    context: context,
    builder: (ctx) => Dialog(
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 440),
        child: Padding(
          padding: const EdgeInsets.all(18),
          child: ListenableBuilder(
            listenable: controller,
            builder: (context, _) {
              final eq = controller.equalizer;
              return Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: <Widget>[
                  Row(
                    children: <Widget>[
                      const Expanded(
                        child: Text(
                          '5-Band Equalizer',
                          style: TextStyle(
                            fontSize: 16,
                            fontWeight: FontWeight.w800,
                          ),
                        ),
                      ),
                      Switch(
                        value: eq.enabled,
                        onChanged: (v) =>
                            controller.setEqualizer(eq.copyWith(enabled: v)),
                      ),
                      IconButton(
                        onPressed: () => Navigator.of(ctx).pop(),
                        icon: const Icon(Icons.close_rounded, size: 18),
                      ),
                    ],
                  ),
                  Text(
                    'Preset: ${eq.presetName}',
                    style: const TextStyle(
                      color: KaarbitTheme.textMuted,
                      fontSize: 12,
                    ),
                  ),
                  const SizedBox(height: 10),
                  Wrap(
                    spacing: 6,
                    runSpacing: 6,
                    children: EqualizerSettings.presets.entries.map((entry) {
                      final active = eq.presetName == entry.key;
                      return ChoiceChip(
                        label: Text(
                          entry.key,
                          style: TextStyle(
                            fontSize: 12,
                            fontWeight:
                                active ? FontWeight.w800 : FontWeight.w600,
                            color: active
                                ? KaarbitTheme.textOnAccent
                                : KaarbitTheme.textMuted,
                          ),
                        ),
                        selected: active,
                        showCheckmark: false,
                        backgroundColor: KaarbitTheme.chipUnselected,
                        selectedColor: KaarbitTheme.chipSelected,
                        side: BorderSide.none,
                        onSelected: (_) {
                          controller.setEqualizer(
                            EqualizerSettings(
                              enabled: eq.enabled,
                              presetName: entry.key,
                              bandGainsDb: List<double>.from(entry.value),
                            ),
                          );
                        },
                      );
                    }).toList(growable: false),
                  ),
                  const Divider(height: 20),
                  SizedBox(
                    height: 190,
                    child: Row(
                      mainAxisAlignment: MainAxisAlignment.spaceEvenly,
                      children: List<Widget>.generate(5, (i) {
                        final gain = eq.bandGainsDb[i];
                        return Column(
                          children: <Widget>[
                            Text(
                              '${gain >= 0 ? '+' : ''}${gain.toStringAsFixed(1)}',
                              style: const TextStyle(
                                color: KaarbitTheme.textMuted,
                                fontSize: 11,
                              ),
                            ),
                            Expanded(
                              child: RotatedBox(
                                quarterTurns: 3,
                                child: Slider(
                                  value: gain.clamp(-12.0, 12.0),
                                  min: -12.0,
                                  max: 12.0,
                                  onChanged: (v) {
                                    final next = List<double>.from(eq.bandGainsDb);
                                    next[i] = v;
                                    controller.setEqualizer(
                                      eq.copyWith(
                                        presetName: 'Custom',
                                        bandGainsDb: next,
                                      ),
                                    );
                                  },
                                ),
                              ),
                            ),
                            Text(
                              EqualizerSettings.bandLabels[i],
                              style: const TextStyle(fontSize: 11),
                            ),
                          ],
                        );
                      }),
                    ),
                  ),
                ],
              );
            },
          ),
        ),
      ),
    ),
  );
}

Future<void> showQueueDialog(
  BuildContext context,
  PlaybackController controller,
) {
  return showDialog<void>(
    context: context,
    builder: (ctx) => Dialog(
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 420, maxHeight: 420),
        child: Padding(
          padding: const EdgeInsets.all(16),
          child: ListenableBuilder(
            listenable: controller,
            builder: (context, _) {
              final queue = controller.queue;
              return Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: <Widget>[
                  Row(
                    children: <Widget>[
                      const Expanded(
                        child: Text(
                          'Up Next Queue',
                          style: TextStyle(
                            fontSize: 16,
                            fontWeight: FontWeight.w800,
                          ),
                        ),
                      ),
                      if (queue.isNotEmpty)
                        TextButton(
                          onPressed: controller.clearQueue,
                          child: const Text('Clear'),
                        ),
                      IconButton(
                        onPressed: () => Navigator.of(ctx).pop(),
                        icon: const Icon(Icons.close_rounded, size: 18),
                      ),
                    ],
                  ),
                  Text(
                    '${queue.length} track(s)  |  Shuffle: ${controller.shuffle ? 'On' : 'Off'}  |  Repeat: ${controller.repeatMode.name}',
                    style: const TextStyle(
                      color: KaarbitTheme.textMuted,
                      fontSize: 12,
                    ),
                  ),
                  const Divider(height: 16),
                  Expanded(
                    child: queue.isEmpty
                        ? const Center(
                            child: Text(
                              'Queue is empty. Play an album or track from My Library.',
                              textAlign: TextAlign.center,
                              style: TextStyle(color: KaarbitTheme.textMuted),
                            ),
                          )
                        : ListView.builder(
                            itemCount: queue.length,
                            itemBuilder: (context, idx) {
                              final item = queue[idx];
                              final isCur = idx == controller.queueIndex;
                              return ListTile(
                                dense: true,
                                selected: isCur,
                                title: Text(
                                  '${(idx + 1).toString().padLeft(2, '0')}. ${item.title}',
                                  maxLines: 1,
                                  overflow: TextOverflow.ellipsis,
                                  style: TextStyle(
                                    color: isCur
                                        ? KaarbitTheme.ownedGreen
                                        : KaarbitTheme.textPrimary,
                                    fontWeight: isCur
                                        ? FontWeight.w700
                                        : FontWeight.w400,
                                  ),
                                ),
                                onTap: () => controller.jumpToQueueIndex(idx),
                                trailing: isCur
                                    ? const Icon(
                                        Icons.graphic_eq_rounded,
                                        size: 16,
                                        color: KaarbitTheme.ownedGreen,
                                      )
                                    : IconButton(
                                        icon: const Icon(
                                          Icons.close_rounded,
                                          size: 16,
                                        ),
                                        onPressed: () =>
                                            controller.removeFromQueue(idx),
                                      ),
                              );
                            },
                          ),
                  ),
                ],
              );
            },
          ),
        ),
      ),
    ),
  );
}

class MobileMiniPlayer extends StatelessWidget {
  const MobileMiniPlayer({
    super.key,
    required this.controller,
  });

  final PlaybackController controller;

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: controller,
      builder: (context, _) {
        final item = controller.currentItem;
        final cap = controller.activePreviewCap;
        final total = controller.effectiveDuration;
        final progress = total.inMilliseconds > 0
            ? (controller.position.inMilliseconds / total.inMilliseconds)
                .clamp(0.0, 1.0)
            : 0.0;

        if (controller.hasActiveInlineSurface && item != null) {
          return Material(
            color: KaarbitTheme.surface,
            child: Container(
              key: const Key('mobile_mini_player_handoff'),
              height: 36,
              padding: const EdgeInsets.symmetric(horizontal: 12),
              decoration: const BoxDecoration(
                border: Border(top: BorderSide(color: KaarbitTheme.border)),
              ),
              child: Row(
                children: <Widget>[
                  KaarbitEqualizerBars(
                    active: controller.isPlaying,
                    size: 13,
                    color: KaarbitTheme.textPrimary,
                  ),
                  const SizedBox(width: 8),
                  Expanded(
                    child: Text(
                      'Playing in this view • ${item.title}',
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                        color: KaarbitTheme.textMuted,
                        fontSize: 11.5,
                        fontWeight: FontWeight.w600,
                      ),
                    ),
                  ),
                  IconButton(
                    padding: EdgeInsets.zero,
                    visualDensity: VisualDensity.compact,
                    onPressed: controller.togglePlayPause,
                    icon: Icon(
                      controller.isPlaying
                          ? Icons.pause_rounded
                          : Icons.play_arrow_rounded,
                      size: 18,
                    ),
                  ),
                ],
              ),
            ),
          );
        }

        return Material(
          color: KaarbitTheme.surface,
          child: InkWell(
            onTap: item == null
                ? null
                : () => showExpandedPlayer(context, controller),
            child: Container(
              height: 64,
              decoration: const BoxDecoration(
                border: Border(top: BorderSide(color: KaarbitTheme.border)),
              ),
              child: Column(
                children: <Widget>[
                  LinearProgressIndicator(
                    value: progress,
                    minHeight: 2,
                    backgroundColor: KaarbitTheme.card,
                    valueColor: const AlwaysStoppedAnimation<Color>(
                      KaarbitTheme.scrubberFill,
                    ),
                  ),
                  Expanded(
                    child: Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 12),
                      child: Row(
                        children: <Widget>[
                          Expanded(
                            child: AnimatedSwitcher(
                              duration: KaarbitMotion.playerCrossfadeDuration,
                              switchInCurve: KaarbitMotion.pageCurve,
                              child: Row(
                                key: ValueKey<String>(item?.mediaUrl ?? 'idle'),
                                children: <Widget>[
                                  SizedBox(
                                    width: 40,
                                    height: 40,
                                    child: CoverArtwork(
                                      coverArtB64: item?.coverArtB64 ?? '',
                                      coverUrl: item?.coverUrl ?? '',
                                      aspectRatio: 1.0,
                                      borderRadius: 6,
                                      isVideo: item?.isVideo ?? false,
                                    ),
                                  ),
                                  const SizedBox(width: 10),
                                  Expanded(
                                    child: Column(
                                      mainAxisAlignment:
                                          MainAxisAlignment.center,
                                      crossAxisAlignment:
                                          CrossAxisAlignment.start,
                                      children: <Widget>[
                                        Row(
                                          children: <Widget>[
                                            Expanded(
                                              child: Text(
                                                item?.title ?? 'Nothing playing',
                                                maxLines: 1,
                                                overflow: TextOverflow.ellipsis,
                                                style: const TextStyle(
                                                  color:
                                                      KaarbitTheme.textPrimary,
                                                  fontSize: 13,
                                                  fontWeight: FontWeight.w700,
                                                ),
                                              ),
                                            ),
                                            if (cap != null) ...<Widget>[
                                              const SizedBox(width: 6),
                                              _PreviewPill(cap: cap),
                                            ],
                                          ],
                                        ),
                                        Text(
                                          controller.previewLimitReached
                                              ? 'Preview ended (${cap?.inSeconds ?? 30}s cap)'
                                              : (item?.artist ??
                                                  'Select a track in My Library'),
                                          maxLines: 1,
                                          overflow: TextOverflow.ellipsis,
                                          style: const TextStyle(
                                            color: KaarbitTheme.textMuted,
                                            fontSize: 11,
                                          ),
                                        ),
                                      ],
                                    ),
                                  ),
                                ],
                              ),
                            ),
                          ),
                          IconButton(
                            onPressed: item == null
                                ? null
                                : controller.togglePlayPause,
                            icon: Icon(
                              controller.isPlaying
                                  ? Icons.pause_rounded
                                  : Icons.play_arrow_rounded,
                            ),
                          ),
                        ],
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

Future<void> showExpandedPlayer(
  BuildContext context,
  PlaybackController controller,
) {
  final current = controller.currentItem;
  if (current != null && current.isVideo) {
    return openCinemaFullscreen(context, controller);
  }
  return showDialog<void>(
    context: context,
    builder: (ctx) => Dialog(
      insetPadding: const EdgeInsets.all(16),
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 760),
        child: Padding(
          padding: const EdgeInsets.all(20),
          child: ListenableBuilder(
            listenable: controller,
            builder: (context, _) {
              final item = controller.currentItem;
              final cap = controller.activePreviewCap;
              final total = controller.effectiveDuration;
              final maxMs = total.inMilliseconds > 0
                  ? total.inMilliseconds.toDouble()
                  : 1.0;
              final posMs = controller.position.inMilliseconds
                  .clamp(0, maxMs.toInt())
                  .toDouble();
              final videoCtrl = controller.videoController;

              return SingleChildScrollView(
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: <Widget>[
                    Row(
                      children: <Widget>[
                        Expanded(
                          child: Text(
                            item?.title ?? 'Now Playing',
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: const TextStyle(
                              fontSize: 18,
                              fontWeight: FontWeight.w800,
                            ),
                          ),
                        ),
                        if (cap != null) ...<Widget>[
                          const SizedBox(width: 8),
                          _PreviewPill(cap: cap),
                        ],
                        IconButton(
                          onPressed: () => Navigator.of(ctx).pop(),
                          icon: const Icon(Icons.close_rounded),
                        ),
                      ],
                    ),
                    const SizedBox(height: 12),
                    if (item != null && item.isVideo && videoCtrl != null)
                      AspectRatio(
                        aspectRatio: 16 / 9,
                        child: ClipRRect(
                          borderRadius: BorderRadius.circular(12),
                          child: Video(
                            controller: videoCtrl,
                            controls: NoVideoControls,
                          ),
                        ),
                      )
                    else
                      Center(
                        child: SizedBox(
                          width: 220,
                          child: CoverArtwork(
                            coverArtB64: item?.coverArtB64 ?? '',
                            coverUrl: item?.coverUrl ?? '',
                            aspectRatio: 1.0,
                            borderRadius: 14,
                            isVideo: item?.isVideo ?? false,
                          ),
                        ),
                      ),
                    const SizedBox(height: 14),
                    Text(
                      item?.artist ?? '',
                      textAlign: TextAlign.center,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                        color: KaarbitTheme.textMuted,
                        fontSize: 14,
                      ),
                    ),
                    const SizedBox(height: 10),
                    Row(
                      children: <Widget>[
                        Text(
                          _formatDuration(controller.position),
                          style: const TextStyle(
                            color: KaarbitTheme.textMuted,
                            fontSize: 12,
                          ),
                        ),
                        Expanded(
                          child: Slider(
                            value: posMs,
                            min: 0,
                            max: maxMs,
                            onChanged: (v) => controller.seek(
                              Duration(milliseconds: v.round()),
                            ),
                          ),
                        ),
                        Text(
                          _formatDuration(total),
                          style: const TextStyle(
                            color: KaarbitTheme.textMuted,
                            fontSize: 12,
                          ),
                        ),
                      ],
                    ),
                    Row(
                      mainAxisAlignment: MainAxisAlignment.center,
                      children: <Widget>[
                        IconButton(
                          onPressed: controller.toggleShuffle,
                          icon: Icon(
                            Icons.shuffle_rounded,
                            color: controller.shuffle
                                ? KaarbitTheme.accentHover
                                : KaarbitTheme.textMuted,
                          ),
                        ),
                        IconButton(
                          iconSize: 28,
                          onPressed: controller.hasPrevious
                              ? controller.previous
                              : null,
                          icon: const Icon(Icons.skip_previous_rounded),
                        ),
                        const SizedBox(width: 8),
                        FilledButton(
                          onPressed: item == null
                              ? null
                              : controller.togglePlayPause,
                          style: FilledButton.styleFrom(
                            shape: const CircleBorder(),
                            padding: const EdgeInsets.all(14),
                          ),
                          child: Icon(
                            controller.isPlaying
                                ? Icons.pause_rounded
                                : Icons.play_arrow_rounded,
                            size: 28,
                          ),
                        ),
                        const SizedBox(width: 8),
                        IconButton(
                          iconSize: 26,
                          onPressed: item == null ? null : controller.stop,
                          icon: const Icon(Icons.stop_rounded),
                        ),
                        IconButton(
                          iconSize: 28,
                          onPressed:
                              controller.hasNext ? controller.next : null,
                          icon: const Icon(Icons.skip_next_rounded),
                        ),
                        IconButton(
                          onPressed: controller.cycleRepeatMode,
                          icon: Icon(
                            controller.repeatMode == PlaybackRepeatMode.one
                                ? Icons.repeat_one_rounded
                                : Icons.repeat_rounded,
                            color: controller.repeatMode == PlaybackRepeatMode.off
                                ? KaarbitTheme.textMuted
                                : KaarbitTheme.accentHover,
                          ),
                        ),
                      ],
                    ),
                  ],
                ),
              );
            },
          ),
        ),
      ),
    ),
  );
}

class _PreviewPill extends StatelessWidget {
  const _PreviewPill({required this.cap});

  final Duration cap;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 2),
      decoration: BoxDecoration(
        color: KaarbitTheme.warningAmber.withValues(alpha: 0.18),
        borderRadius: BorderRadius.circular(999),
        border: Border.all(
          color: KaarbitTheme.warningAmber.withValues(alpha: 0.65),
        ),
      ),
      child: Text(
        'PREVIEW ${cap.inSeconds}s',
        style: const TextStyle(
          color: KaarbitTheme.warningAmber,
          fontSize: 9,
          fontWeight: FontWeight.w800,
        ),
      ),
    );
  }
}

String _formatDuration(Duration d) {
  final totalSeconds = d.inSeconds < 0 ? 0 : d.inSeconds;
  final hours = totalSeconds ~/ 3600;
  final minutes = (totalSeconds % 3600) ~/ 60;
  final seconds = totalSeconds % 60;
  final secStr = seconds.toString().padLeft(2, '0');
  final minStr = minutes.toString().padLeft(2, '0');
  return hours > 0 ? '$hours:$minStr:$secStr' : '$minStr:$secStr';
}
