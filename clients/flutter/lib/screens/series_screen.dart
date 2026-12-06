import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/cover_artwork.dart';

class SeriesScreen extends StatelessWidget {
  const SeriesScreen({super.key, required this.appState});

  final AppState appState;

  @override
  Widget build(BuildContext context) {
    final series = appState.seriesList;
    return RefreshIndicator(
      onRefresh: appState.refreshSeries,
      child: series.isEmpty
          ? ListView(
              children: <Widget>[
                SizedBox(
                  height: 360,
                  child: Center(
                    child: appState.isBusy
                        ? const CircularProgressIndicator()
                        : Column(
                            mainAxisSize: MainAxisSize.min,
                            children: <Widget>[
                              const Icon(
                                Icons.video_library_outlined,
                                size: 48,
                                color: KaarbitTheme.textMuted,
                              ),
                              const SizedBox(height: 12),
                              const Text(
                                'No Series published yet.',
                                style: TextStyle(color: KaarbitTheme.textMuted),
                              ),
                              const SizedBox(height: 12),
                              OutlinedButton.icon(
                                onPressed: appState.refreshSeries,
                                icon: const Icon(Icons.refresh_rounded, size: 18),
                                label: const Text('Refresh'),
                              ),
                            ],
                          ),
                  ),
                ),
              ],
            )
          : CustomScrollView(
              slivers: <Widget>[
                SliverPadding(
                  padding: const EdgeInsets.all(16),
                  sliver: SliverLayoutBuilder(
                    builder: (context, constraints) {
                      const maxExtent = 260.0;
                      const spacing = 16.0;
                      final cols = math.max(
                        1,
                        ((constraints.crossAxisExtent + spacing) /
                                (maxExtent + spacing))
                            .ceil(),
                      );
                      final tileWidth = (constraints.crossAxisExtent -
                              spacing * (cols - 1)) /
                          cols;
                      final tileHeight = tileWidth + 150;

                      return SliverGrid(
                        gridDelegate: SliverGridDelegateWithMaxCrossAxisExtent(
                          maxCrossAxisExtent: maxExtent,
                          crossAxisSpacing: spacing,
                          mainAxisSpacing: spacing,
                          mainAxisExtent: tileHeight,
                        ),
                        delegate: SliverChildBuilderDelegate(
                          (context, index) {
                            final item = series[index];
                            return Container(
                              decoration: BoxDecoration(
                                color: KaarbitTheme.card,
                                borderRadius: BorderRadius.circular(14),
                                border: Border.all(color: KaarbitTheme.border),
                              ),
                              padding: const EdgeInsets.all(10),
                              child: Column(
                                crossAxisAlignment: CrossAxisAlignment.stretch,
                                children: <Widget>[
                                  CoverArtwork(
                                    coverUrl: item.coverUrl,
                                    aspectRatio: 1.0,
                                    borderRadius: 10,
                                    isVideo: item.isVideo,
                                  ),
                                  const SizedBox(height: 10),
                                  Text(
                                    item.title,
                                    maxLines: 1,
                                    overflow: TextOverflow.ellipsis,
                                    style: const TextStyle(
                                      fontSize: 14,
                                      fontWeight: FontWeight.w700,
                                    ),
                                  ),
                                  const SizedBox(height: 2),
                                  Text(
                                    '${item.episodeCount} episodes • ${item.followerCount} followers',
                                    maxLines: 1,
                                    overflow: TextOverflow.ellipsis,
                                    style: const TextStyle(
                                      color: KaarbitTheme.textMuted,
                                      fontSize: 12,
                                    ),
                                  ),
                                  const Spacer(),
                                  SizedBox(
                                    height: 36,
                                    child: item.isFollowing
                                        ? OutlinedButton.icon(
                                            onPressed: () =>
                                                appState.toggleSeriesFollow(item),
                                            icon: const Icon(
                                              Icons.check_rounded,
                                              size: 16,
                                              color: KaarbitTheme.ownedGreen,
                                            ),
                                            label: const Text('Following'),
                                          )
                                        : ElevatedButton.icon(
                                            onPressed: () =>
                                                appState.toggleSeriesFollow(item),
                                            icon: const Icon(
                                              Icons.notifications_active_outlined,
                                              size: 16,
                                            ),
                                            label: const Text('Follow'),
                                          ),
                                  ),
                                ],
                              ),
                            );
                          },
                          childCount: series.length,
                        ),
                      );
                    },
                  ),
                ),
              ],
            ),
    );
  }
}
