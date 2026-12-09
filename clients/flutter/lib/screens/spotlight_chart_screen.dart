import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../models/pack_item.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import '../widgets/kaarbit_cinema_video_player.dart';
import '../widgets/kaarbit_inline_audio_player.dart';
import '../widgets/spotlight_billboard.dart';
import 'pack_detail_screen.dart';

/// Dedicated full ranked Spotlight chart view displaying all 20 Songs or all 10 Movies
/// with seamless category switching, inline preview playback, Wishlist toggle,
/// `KAARBIT HOSTED` badges, and click-through to Pack Details.
class SpotlightChartScreen extends StatefulWidget {
  const SpotlightChartScreen({
    super.key,
    required this.appState,
    this.initialCategory,
  });

  final AppState appState;
  final String? initialCategory;

  @override
  State<SpotlightChartScreen> createState() => _SpotlightChartScreenState();
}

class _SpotlightChartScreenState extends State<SpotlightChartScreen> {
  @override
  void initState() {
    super.initState();
    final target = widget.initialCategory == 'movie'
        ? 'movie'
        : (widget.initialCategory == 'song'
            ? 'song'
            : widget.appState.spotlightCategory);
    if (widget.appState.spotlightCategory != target) {
      widget.appState.setSpotlightCategory(target);
    } else if (widget.appState.spotlightItems.isEmpty) {
      widget.appState.refreshSpotlight(silent: true);
    }
  }

  void _openPackDetail(BuildContext context, PackItem pack) {
    Navigator.of(context).push(
      KaarbitPageRoute<void>(
        builder: (_) => PackDetailScreen(
          appState: widget.appState,
          pack: pack,
          heroTag: 'full-spotlight-pack-cover-${pack.packId}',
        ),
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final appState = widget.appState;
    return ListenableBuilder(
      listenable: appState,
      builder: (context, _) {
        final l10n = AppLocalizations.of(context);
        final category = appState.spotlightCategory;
        final items = appState.spotlightItems;
        final cap = category == 'movie' ? 10 : 20;

        return Scaffold(
          key: const Key('spotlight_full_chart_screen'),
          backgroundColor: KaarbitTheme.canvas,
          appBar: AppBar(
            backgroundColor: KaarbitTheme.surface,
            leading: IconButton(
              tooltip: l10n.back,
              icon: const Icon(Icons.arrow_back_rounded),
              onPressed: () => Navigator.of(context).maybePop(),
            ),
            title: Row(
              children: <Widget>[
                Expanded(
                  child: Text(
                    l10n.spotlightTitle,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: KaarbitTheme.editorialSection(fontSize: 18),
                  ),
                ),
                const SizedBox(width: 8),
                Container(
                  padding: const EdgeInsets.symmetric(
                    horizontal: 10,
                    vertical: 4,
                  ),
                  decoration: BoxDecoration(
                    color: KaarbitTheme.ownedTintBg,
                    borderRadius: BorderRadius.circular(999),
                    border: Border.all(
                      color: KaarbitTheme.ownedGreen.withValues(alpha: 0.55),
                    ),
                  ),
                  child: Row(
                    mainAxisSize: MainAxisSize.min,
                    children: <Widget>[
                      Container(
                        width: 7,
                        height: 7,
                        decoration: const BoxDecoration(
                          color: KaarbitTheme.ownedGreen,
                          shape: BoxShape.circle,
                        ),
                      ),
                      const SizedBox(width: 6),
                      Flexible(
                        child: Text(
                          l10n.spotlightUpdatedLive,
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                          style: const TextStyle(
                            color: KaarbitTheme.ownedTintText,
                            fontSize: 10,
                            fontWeight: FontWeight.w800,
                            letterSpacing: 1.0,
                          ),
                        ),
                      ),
                    ],
                  ),
                ),
              ],
            ),
            actions: <Widget>[
              IconButton(
                tooltip: l10n.refresh,
                icon: const Icon(Icons.refresh_rounded),
                onPressed: () => appState.refreshSpotlight(),
              ),
            ],
          ),
          body: SafeArea(
            top: false,
            child: LayoutBuilder(
              builder: (context, constraints) {
                final hPad = constraints.maxWidth < 600 ? 14.0 : 24.0;
                return RefreshIndicator(
                  onRefresh: () => appState.refreshSpotlight(),
                  child: CustomScrollView(
                    slivers: <Widget>[
                      SliverToBoxAdapter(
                        child: Center(
                          child: ConstrainedBox(
                            constraints: const BoxConstraints(maxWidth: 1120),
                            child: Padding(
                              padding: EdgeInsets.fromLTRB(hPad, 16, hPad, 14),
                              child: Column(
                          crossAxisAlignment: CrossAxisAlignment.stretch,
                          children: <Widget>[
                            Container(
                              clipBehavior: Clip.antiAlias,
                              decoration: BoxDecoration(
                                color: KaarbitTheme.surface,
                                borderRadius: BorderRadius.circular(14),
                                border: Border.all(color: KaarbitTheme.border),
                              ),
                              child: Container(
                                decoration: const BoxDecoration(
                                  border: Border(
                                    top: BorderSide(
                                      color: KaarbitTheme.accent,
                                      width: 3,
                                    ),
                                    left: BorderSide(
                                      color: KaarbitTheme.accent,
                                      width: 4,
                                    ),
                                  ),
                                ),
                                padding: const EdgeInsets.all(18),
                                child: Wrap(
                                  spacing: 16,
                                  runSpacing: 12,
                                  alignment: WrapAlignment.spaceBetween,
                                  crossAxisAlignment: WrapCrossAlignment.center,
                                  children: <Widget>[
                                    ConstrainedBox(
                                      constraints:
                                          const BoxConstraints(maxWidth: 620),
                                      child: Column(
                                        crossAxisAlignment:
                                            CrossAxisAlignment.start,
                                        children: <Widget>[
                                          Wrap(
                                            spacing: 10,
                                            runSpacing: 6,
                                            crossAxisAlignment:
                                                WrapCrossAlignment.center,
                                            children: <Widget>[
                                              Text(
                                                category == 'movie'
                                                    ? l10n.spotlightMoviesTab
                                                    : l10n.spotlightSongsTab,
                                                style: KaarbitTheme
                                                    .editorialDisplay(
                                                  fontSize: 28,
                                                  letterSpacing: -0.9,
                                                ),
                                              ),
                                              Container(
                                                padding:
                                                    const EdgeInsets.symmetric(
                                                  horizontal: 10,
                                                  vertical: 4,
                                                ),
                                                decoration: BoxDecoration(
                                                  color:
                                                      KaarbitTheme.tagBgSubtle,
                                                  borderRadius:
                                                      BorderRadius.circular(
                                                    999,
                                                  ),
                                                  border: Border.all(
                                                    color:
                                                        KaarbitTheme.hairline,
                                                  ),
                                                ),
                                                child: Text(
                                                  '${items.length} / $cap',
                                                  style: KaarbitTheme
                                                      .tabularMetric(
                                                    fontSize: 11.5,
                                                    color: KaarbitTheme.tagText,
                                                  ),
                                                ),
                                              ),
                                            ],
                                          ),
                                          const SizedBox(height: 6),
                                          Text(
                                            l10n.spotlightFullChartSubtitle,
                                            style: const TextStyle(
                                              color: KaarbitTheme.textMuted,
                                              fontSize: 13,
                                            ),
                                          ),
                                        ],
                                      ),
                                    ),
                                    SegmentedButton<String>(
                                      key: const Key(
                                        'spotlight_full_chart_category_switch',
                                      ),
                                      segments: <ButtonSegment<String>>[
                                        ButtonSegment<String>(
                                          value: 'song',
                                          label: Text(l10n.spotlightSongsTab),
                                        ),
                                        ButtonSegment<String>(
                                          value: 'movie',
                                          label: Text(l10n.spotlightMoviesTab),
                                        ),
                                      ],
                                      selected: <String>{category},
                                      onSelectionChanged: (sel) {
                                        if (sel.isNotEmpty) {
                                          appState
                                              .setSpotlightCategory(sel.first);
                                        }
                                      },
                                    ),
                                  ],
                                ),
                              ),
                            ),
                            ListenableBuilder(
                              listenable: appState.playback,
                              builder: (context, _) {
                                final pb = appState.playback;
                                final cur = pb.currentItem;
                                final matchesChart = cur != null &&
                                    items.any(
                                      (it) => pb.isCurrentPack(
                                        it.packId,
                                        trailerPackId: it.trailerPackId,
                                      ),
                                    );
                                if (cur == null ||
                                    pb.isInlineDismissed ||
                                    !matchesChart) {
                                  return const SizedBox.shrink();
                                }
                                return Padding(
                                  padding: const EdgeInsets.only(top: 14),
                                  child: cur.isVideo
                                      ? ConstrainedBox(
                                          constraints: const BoxConstraints(
                                            maxHeight: 380,
                                          ),
                                          child: KaarbitCinemaVideoPlayer(
                                            key: const Key(
                                              'spotlight_full_inline_video_player',
                                            ),
                                            controller: pb,
                                            surfaceId: 'spotlight_full_inline',
                                          ),
                                        )
                                      : KaarbitInlineAudioPlayer(
                                          key: const Key(
                                            'spotlight_full_inline_audio_player',
                                          ),
                                          controller: pb,
                                          surfaceId: 'spotlight_full_inline',
                                        ),
                                );
                              },
                            ),
                          ],
                        ),
                      ),
                    ),
                  ),
                ),
                if (items.isEmpty)
                  SliverToBoxAdapter(
                    child: Center(
                      child: ConstrainedBox(
                        constraints: const BoxConstraints(maxWidth: 1120),
                        child: Padding(
                          padding: EdgeInsets.fromLTRB(hPad, 0, hPad, 32),
                          child: Container(
                            padding: const EdgeInsets.symmetric(
                              vertical: 20,
                              horizontal: 16,
                            ),
                            decoration: BoxDecoration(
                              color: KaarbitTheme.card,
                              borderRadius: BorderRadius.circular(10),
                              border:
                                  Border.all(color: KaarbitTheme.hairlineSoft),
                            ),
                            child: Text(
                              l10n.spotlightEmpty,
                              style: const TextStyle(
                                color: KaarbitTheme.textMuted,
                                fontSize: 13.5,
                              ),
                            ),
                          ),
                        ),
                      ),
                    ),
                  )
                else
                  SliverPadding(
                    padding: EdgeInsets.fromLTRB(hPad, 0, hPad, 32),
                    sliver: SliverList.separated(
                      itemCount: items.length,
                      separatorBuilder: (_, _) => const SizedBox(height: 10),
                      itemBuilder: (context, index) {
                        final item = items[index];
                        final isOwned = appState.isPackOwned(item.packId);
                        final needsRedownload = appState.needsRedownload(
                          item.packId,
                          isOwned: isOwned,
                        );
                        final canRedownload = appState.canRedownloadPack(
                          item.packId,
                          sellerId: item.artistId,
                          storeId: item.artistId,
                          servingMode: item.servingMode,
                        );
                        final isDownloading =
                            appState.isFullPackDownloadingFor(item.packId);
                        return Center(
                          child: ConstrainedBox(
                            constraints: const BoxConstraints(maxWidth: 1120),
                            child: SpotlightChartRow(
                              keyPrefix: 'full_spotlight',
                              item: item,
                              hostedLabel: l10n.spotlightHostedBadge,
                              isOwned: isOwned,
                              needsRedownload: needsRedownload,
                              canRedownload: canRedownload,
                              isDownloading: isDownloading,
                              onTap: () => _openPackDetail(
                                context,
                                spotlightItemToPackItem(appState, item),
                              ),
                              onPlayPreview: () => appState.playPack(
                                spotlightItemToPackItem(
                                  appState,
                                  item,
                                  forPreview: true,
                                ),
                                preview: true,
                              ),
                              onToggleWishlist: () =>
                                  appState.toggleWishlist(item),
                              onRedownload: () =>
                                  appState.restoreAndRedownloadPack(
                                packId: item.packId,
                                packTitle: item.albumTitle.isNotEmpty
                                    ? item.albumTitle
                                    : item.title,
                                artist: item.artistName,
                                isVideo: item.isMovie,
                                sellerId: item.artistId,
                                storeId: item.artistId,
                                servingMode: item.servingMode,
                                trackIndex: item.trackIndex,
                              ),
                            ),
                          ),
                        );
                      },
                    ),
                  ),
              ],
            ),
          );
        },
      ),
    ),
  );
      },
    );
  }
}
