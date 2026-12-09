import 'package:material_ui/material_ui.dart';

import '../models/node_models.dart';
import '../theme/kaarbit_theme.dart';

/// Live download progress bar showing percentage, speed (MB/s or KB/s),
/// and chunk/byte transfer telemetry for both previews and full packs.
class KaarbitDownloadProgressCard extends StatelessWidget {
  const KaarbitDownloadProgressCard({
    super.key,
    required this.progress,
    this.isPreview = false,
    this.compact = false,
  });

  final PullProgress progress;
  final bool isPreview;
  final bool compact;

  @override
  Widget build(BuildContext context) {
    final prefix = isPreview ? 'Downloading Preview' : 'Downloading Pack';
    final headline = progress.formattedInlineLabel(prefix: prefix);
    final metaParts = <String>[
      if (progress.chunksTotal > 0)
        '${progress.chunksDone}/${progress.chunksTotal} chunks',
      if (progress.formattedBytesProgress.isNotEmpty)
        progress.formattedBytesProgress,
    ];

    if (compact) {
      return Container(
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 7),
        decoration: BoxDecoration(
          color: KaarbitTheme.canvas.withValues(alpha: 0.90),
          borderRadius: BorderRadius.circular(10),
          border: Border.all(color: KaarbitTheme.border),
        ),
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: <Widget>[
            Row(
              children: <Widget>[
                const Icon(
                  Icons.downloading_rounded,
                  size: 13,
                  color: KaarbitTheme.textPrimary,
                ),
                const SizedBox(width: 5),
                Expanded(
                  child: Text(
                    headline,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: KaarbitTheme.tabularMetric(
                      fontSize: 10.5,
                      fontWeight: FontWeight.w700,
                      color: KaarbitTheme.textPrimary,
                    ),
                  ),
                ),
              ],
            ),
            const SizedBox(height: 5),
            ClipRRect(
              borderRadius: BorderRadius.circular(999),
              child: LinearProgressIndicator(
                value: progress.hasDeterminateProgress
                    ? progress.fraction
                    : null,
                minHeight: 3.5,
                backgroundColor: KaarbitTheme.elevated,
                valueColor: const AlwaysStoppedAnimation<Color>(
                  KaarbitTheme.ownedGreen,
                ),
              ),
            ),
          ],
        ),
      );
    }

    return LayoutBuilder(
      builder: (context, constraints) {
        final isCompactWidth = constraints.maxWidth < 400;
        return Container(
          padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 12),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(12),
            border: Border.all(color: KaarbitTheme.border),
          ),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            mainAxisSize: MainAxisSize.min,
            children: <Widget>[
              Row(
                children: <Widget>[
                  const Icon(
                    Icons.downloading_rounded,
                    size: 17,
                    color: KaarbitTheme.ownedGreen,
                  ),
                  const SizedBox(width: 8),
                  Expanded(
                    child: Text(
                      headline,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: KaarbitTheme.tabularMetric(
                        fontSize: 13,
                        fontWeight: FontWeight.w700,
                        color: KaarbitTheme.textPrimary,
                      ),
                    ),
                  ),
                  if (!isCompactWidth && metaParts.isNotEmpty) ...<Widget>[
                    const SizedBox(width: 10),
                    Text(
                      metaParts.join(' • '),
                      style: KaarbitTheme.tabularMetric(
                        fontSize: 11.5,
                        fontWeight: FontWeight.w600,
                        color: KaarbitTheme.textMuted,
                      ),
                    ),
                  ],
                ],
              ),
              if (isCompactWidth && metaParts.isNotEmpty) ...<Widget>[
                const SizedBox(height: 4),
                Text(
                  metaParts.join(' • '),
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: KaarbitTheme.tabularMetric(
                    fontSize: 11,
                    fontWeight: FontWeight.w600,
                    color: KaarbitTheme.textMuted,
                  ),
                ),
              ],
              const SizedBox(height: 8),
              ClipRRect(
                borderRadius: BorderRadius.circular(999),
                child: LinearProgressIndicator(
                  value: progress.hasDeterminateProgress
                      ? progress.fraction
                      : null,
                  minHeight: 5,
                  backgroundColor: KaarbitTheme.elevated,
                  valueColor: const AlwaysStoppedAnimation<Color>(
                    KaarbitTheme.ownedGreen,
                  ),
                ),
              ),
            ],
          ),
        );
      },
    );
  }
}
