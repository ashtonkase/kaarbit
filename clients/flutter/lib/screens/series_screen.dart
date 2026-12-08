import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import '../widgets/cover_artwork.dart';
import '../widgets/kaarbit_cinema_video_player.dart';
import '../widgets/kaarbit_inline_audio_player.dart';

/// 1-to-1 mirror of `render_series_view` in `clients/desktop/src/ui_shell.cpp`.
class SeriesScreen extends StatelessWidget {
  const SeriesScreen({super.key, required this.appState});

  final AppState appState;

  static const List<String> _filters = <String>[
    'All Series',
    'Following',
    'Music',
    'Movies',
  ];

  @override
  Widget build(BuildContext context) {
    final q = appState.searchQuery.trim().toLowerCase();
    final filterIdx = appState.seriesFilterIdx;
    final filtered = appState.seriesList.where((s) {
      if (filterIdx == 1 && !s.isFollowing) return false;
      if (filterIdx == 2 && s.mediaType.toUpperCase() != 'MUSIC') return false;
      if (filterIdx == 3 && s.mediaType.toUpperCase() != 'MOVIE') return false;
      if (q.isNotEmpty &&
          !s.title.toLowerCase().contains(q) &&
          !s.description.toLowerCase().contains(q)) {
        return false;
      }
      return true;
    }).toList(growable: false);

    return RefreshIndicator(
      onRefresh: appState.refreshSeries,
      child: CustomScrollView(
        slivers: <Widget>[
          SliverToBoxAdapter(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(16, 16, 16, 10),
              child: Container(
                padding: const EdgeInsets.all(14),
                decoration: BoxDecoration(
                  color: KaarbitTheme.surface,
                  borderRadius: BorderRadius.circular(14),
                  border: Border.all(color: KaarbitTheme.border),
                ),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: <Widget>[
                    Row(
                      children: <Widget>[
                        const Expanded(
                          child: Text(
                            'Creator Series & Episodic Drops',
                            style: TextStyle(
                              fontSize: 18,
                              fontWeight: FontWeight.w800,
                            ),
                          ),
                        ),
                        OutlinedButton.icon(
                          onPressed: appState.refreshSeries,
                          icon: const Icon(Icons.refresh_rounded, size: 16),
                          label: const Text('Refresh'),
                        ),
                      ],
                    ),
                    const SizedBox(height: 10),
                    Wrap(
                      spacing: 8,
                      runSpacing: 6,
                      children: List<Widget>.generate(_filters.length, (i) {
                        final active = filterIdx == i;
                        return ChoiceChip(
                          label: Text(
                            _filters[i],
                            style: TextStyle(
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
                          onSelected: (_) => appState.setSeriesFilterIdx(i),
                        );
                      }),
                    ),
                  ],
                ),
              ),
            ),
          ),
          SliverToBoxAdapter(
            child: ListenableBuilder(
              listenable: appState.playback,
              builder: (context, _) {
                final pb = appState.playback;
                final cur = pb.currentItem;
                final seriesIds = filtered.map((s) => s.id).toSet();
                final playingSeriesEpisode = cur != null &&
                    appState.discoverPacks.any(
                      (pk) =>
                          seriesIds.contains(pk.seriesId) &&
                          pb.isCurrentPack(
                            pk.packId,
                            trailerPackId: pk.trailerPackId,
                          ),
                    );
                if (cur == null ||
                    pb.isInlineDismissed ||
                    !playingSeriesEpisode) {
                  return const SizedBox.shrink();
                }
                return Padding(
                  padding: const EdgeInsets.fromLTRB(16, 4, 16, 10),
                  child: cur.isVideo
                      ? ConstrainedBox(
                          constraints: const BoxConstraints(maxHeight: 360),
                          child: KaarbitCinemaVideoPlayer(
                            key: const Key('series_inline_player'),
                            controller: pb,
                            surfaceId: 'series_inline',
                          ),
                        )
                      : KaarbitInlineAudioPlayer(
                          key: const Key('series_inline_player'),
                          controller: pb,
                          surfaceId: 'series_inline',
                        ),
                );
              },
            ),
          ),
          if (appState.isBusy && filtered.isEmpty)
            SliverPadding(
              padding: const EdgeInsets.fromLTRB(16, 6, 16, 24),
              sliver: SliverGrid(
                gridDelegate: const SliverGridDelegateWithMaxCrossAxisExtent(
                  maxCrossAxisExtent: 260,
                  crossAxisSpacing: 14,
                  mainAxisSpacing: 14,
                  mainAxisExtent: 340,
                ),
                delegate: SliverChildBuilderDelegate(
                  (_, _) => const KaarbitSkeletonCard(),
                  childCount: 4,
                ),
              ),
            )
          else if (filtered.isEmpty)
            SliverFillRemaining(
              hasScrollBody: false,
              child: Center(
                child: Padding(
                  padding: const EdgeInsets.all(24),
                  child: Text(
                    appState.seriesList.isEmpty
                        ? 'No active series right now.'
                        : 'No series match the current filter. Create one in Manage Series!',
                    textAlign: TextAlign.center,
                    style: const TextStyle(color: KaarbitTheme.textMuted),
                  ),
                ),
              ),
            )
          else
            SliverPadding(
              padding: const EdgeInsets.fromLTRB(16, 6, 16, 24),
              sliver: SliverLayoutBuilder(
                builder: (context, constraints) {
                  const maxExtent = 260.0;
                  const spacing = 14.0;
                  final cols = math.max(
                    1,
                    ((constraints.crossAxisExtent + spacing) /
                            (maxExtent + spacing))
                        .ceil(),
                  );
                  final tileWidth = math.min(
                    maxExtent,
                    (constraints.crossAxisExtent - spacing * (cols - 1)) / cols,
                  );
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
                        final item = filtered[index];
                        return HoverLiftCard(
                          onTap: () => appState.inspectSeries(item),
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
                                  'SERIES  |  ${item.mediaType}',
                                  style: const TextStyle(
                                    color: KaarbitTheme.accentHover,
                                    fontSize: 10,
                                    fontWeight: FontWeight.w700,
                                  ),
                                ),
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
                                          label: const Text('Follow Series'),
                                        ),
                                ),
                              ],
                            ),
                        );
                      },
                      childCount: filtered.length,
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
