import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';

import '../services/playback_controller.dart';
import '../theme/kaarbit_theme.dart';
import 'cover_artwork.dart';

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
        final maxMs = total.inMilliseconds > 0 ? total.inMilliseconds.toDouble() : 1.0;
        final posMs = controller.position.inMilliseconds
            .clamp(0, maxMs.toInt())
            .toDouble();

        return Container(
          height: 84,
          padding: const EdgeInsets.symmetric(horizontal: 16),
          decoration: const BoxDecoration(
            color: KaarbitTheme.surface,
            border: Border(top: BorderSide(color: KaarbitTheme.border)),
          ),
          child: Row(
            children: <Widget>[
              SizedBox(
                width: 260,
                child: Row(
                  children: <Widget>[
                    SizedBox(
                      width: 48,
                      height: 48,
                      child: CoverArtwork(
                        coverArtB64: item?.coverArtB64 ?? '',
                        coverUrl: item?.coverUrl ?? '',
                        aspectRatio: 1.0,
                        borderRadius: 8,
                        isVideo: item?.isVideo ?? false,
                      ),
                    ),
                    const SizedBox(width: 12),
                    Expanded(
                      child: Column(
                        mainAxisAlignment: MainAxisAlignment.center,
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: <Widget>[
                          Row(
                            children: <Widget>[
                              Expanded(
                                child: Text(
                                  item?.title ?? 'Ready to play',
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
                                const SizedBox(width: 6),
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
                                    'Select any track or video'),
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
              const SizedBox(width: 16),
              Expanded(
                child: Column(
                  mainAxisAlignment: MainAxisAlignment.center,
                  children: <Widget>[
                    Row(
                      mainAxisAlignment: MainAxisAlignment.center,
                      children: <Widget>[
                        IconButton(
                          tooltip: 'Previous',
                          icon: const Icon(Icons.skip_previous_rounded),
                          onPressed: controller.hasPrevious ? controller.previous : null,
                        ),
                        const SizedBox(width: 4),
                        FilledButton(
                          onPressed: item == null ? null : controller.togglePlayPause,
                          style: FilledButton.styleFrom(
                            shape: const CircleBorder(),
                            padding: const EdgeInsets.all(10),
                            backgroundColor: KaarbitTheme.accent,
                          ),
                          child: Icon(
                            controller.isPlaying
                                ? Icons.pause_rounded
                                : Icons.play_arrow_rounded,
                            size: 22,
                          ),
                        ),
                        const SizedBox(width: 4),
                        IconButton(
                          tooltip: 'Next',
                          icon: const Icon(Icons.skip_next_rounded),
                          onPressed: controller.hasNext ? controller.next : null,
                        ),
                      ],
                    ),
                    Row(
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
                                enabledThumbRadius: 6,
                              ),
                              overlayShape: const RoundSliderOverlayShape(
                                overlayRadius: 12,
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
                  ],
                ),
              ),
              const SizedBox(width: 16),
              SizedBox(
                width: 200,
                child: Row(
                  mainAxisAlignment: MainAxisAlignment.end,
                  children: <Widget>[
                    if (item != null && item.isVideo)
                      IconButton(
                        tooltip: 'Open Video Player',
                        icon: const Icon(Icons.ondemand_video_rounded),
                        color: KaarbitTheme.accentHover,
                        onPressed: () => showExpandedPlayer(context, controller),
                      ),
                    const Icon(
                      Icons.volume_up_rounded,
                      size: 18,
                      color: KaarbitTheme.textMuted,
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
                          value: controller.volume,
                          onChanged: controller.setVolume,
                        ),
                      ),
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
                      KaarbitTheme.accentHover,
                    ),
                  ),
                  Expanded(
                    child: Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 12),
                      child: Row(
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
                              mainAxisAlignment: MainAxisAlignment.center,
                              crossAxisAlignment: CrossAxisAlignment.start,
                              children: <Widget>[
                                Row(
                                  children: <Widget>[
                                    Expanded(
                                      child: Text(
                                        item?.title ?? 'Ready to play',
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
                                      const SizedBox(width: 6),
                                      _PreviewPill(cap: cap),
                                    ],
                                  ],
                                ),
                                Text(
                                  controller.previewLimitReached
                                      ? 'Preview ended (${cap?.inSeconds ?? 30}s cap)'
                                      : (item?.artist ?? 'Tap any track to listen'),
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
  return showDialog<void>(
    context: context,
    builder: (ctx) => Dialog(
      insetPadding: const EdgeInsets.all(16),
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 720),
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
                          iconSize: 28,
                          onPressed:
                              controller.hasPrevious ? controller.previous : null,
                          icon: const Icon(Icons.skip_previous_rounded),
                        ),
                        const SizedBox(width: 12),
                        FilledButton(
                          onPressed: controller.togglePlayPause,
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
                        const SizedBox(width: 12),
                        IconButton(
                          iconSize: 28,
                          onPressed: controller.hasNext ? controller.next : null,
                          icon: const Icon(Icons.skip_next_rounded),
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
  final minutes = totalSeconds ~/ 60;
  final seconds = totalSeconds % 60;
  final secStr = seconds < 10 ? '0$seconds' : '$seconds';
  return '$minutes:$secStr';
}
