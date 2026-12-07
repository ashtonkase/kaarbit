import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import '../l10n/app_localizations.dart';
import '../models/ledger_models.dart';
import '../models/pack_item.dart';
import '../models/series_item.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import '../widgets/cover_artwork.dart';
import '../widgets/pack_card.dart';
import 'live_stores_screen.dart';
import 'pack_detail_screen.dart';
import 'storefront_screen.dart';

/// Netflix × Steam × Paula Scher editorial marketplace Discover screen.
class DiscoverScreen extends StatefulWidget {
  const DiscoverScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<DiscoverScreen> createState() => _DiscoverScreenState();
}

class _DiscoverScreenState extends State<DiscoverScreen> {
  static const List<String> _presetFilterTags = <String>[
    'Afrobeats',
    'Synthwave',
    'Lo-Fi',
    'Hip-Hop',
    'Electronic',
    'AI-Generated',
    'Sci-Fi',
    'Cyberpunk',
    'Anime',
    'Short Film',
    'Documentary',
    'AI-Cinema',
  ];

  final _mobileSearchController = TextEditingController();

  @override
  void dispose() {
    _mobileSearchController.dispose();
    super.dispose();
  }

  List<String> _mergedTags(AppState state) {
    final out = <String>[];
    final seen = <String>{};
    void addTag(String t) {
      final trimmed = t.trim();
      if (trimmed.isEmpty) return;
      if (seen.add(trimmed.toLowerCase())) {
        out.add(trimmed);
      }
    }

    for (final pt in _presetFilterTags) {
      addTag(pt);
    }
    for (final t in state.availableTags) {
      addTag(t);
    }
    for (final pk in state.discoverPacks) {
      for (final t in pk.tags) {
        addTag(t);
      }
    }
    return out;
  }

  void _openPackDetail(BuildContext context, PackItem pack, String heroTag) {
    Navigator.of(context).push(
      KaarbitPageRoute<void>(
        builder: (_) => PackDetailScreen(
          appState: widget.appState,
          pack: pack,
          heroTag: heroTag,
        ),
      ),
    );
  }

  void _openStorefront(
    BuildContext context,
    OnlineStoreEntry store,
    String heroTag,
  ) {
    Navigator.of(context).push(
      KaarbitPageRoute<void>(
        builder: (_) => StorefrontScreen(
          appState: widget.appState,
          store: store,
          avatarHeroTag: heroTag,
        ),
      ),
    );
  }

  String _shelfLabel(AppLocalizations l10n, DiscoveryShelf shelf) {
    return switch (shelf) {
      DiscoveryShelf.trending => l10n.shelfTrending,
      DiscoveryShelf.topRated => l10n.shelfTopRated,
      DiscoveryShelf.newDrops => l10n.shelfNewDrops,
      DiscoveryShelf.series => l10n.shelfSeries,
      DiscoveryShelf.all => l10n.shelfAll,
    };
  }

  String _mediaLabel(AppLocalizations l10n, DiscoveryMediaFilter mf) {
    return switch (mf) {
      DiscoveryMediaFilter.all => l10n.mediaAll,
      DiscoveryMediaFilter.music => l10n.mediaMusic,
      DiscoveryMediaFilter.movies => l10n.mediaMovies,
    };
  }

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    final l10n = AppLocalizations.of(context);
    final tags = _mergedTags(state);
    final isSeriesShelf = state.discoveryShelf == DiscoveryShelf.series;
    final liveStores = state.liveStores;
    final discoverPacks = state.discoverPacks;
    final seriesList = state.seriesList;

    return RefreshIndicator(
      onRefresh: () async {
        await state.refreshDiscover();
        await state.refreshSeries(silent: true);
      },
      child: CustomScrollView(
        slivers: <Widget>[
          SliverToBoxAdapter(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(18, 16, 18, 12),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: <Widget>[
                  if (MediaQuery.of(context).size.width < 900) ...<Widget>[
                    TextField(
                      controller: _mobileSearchController,
                      onSubmitted: state.setSearchQuery,
                      decoration: InputDecoration(
                        hintText: l10n.searchHint,
                        prefixIcon: const Icon(Icons.search_rounded, size: 18),
                        suffixIcon: _mobileSearchController.text.isNotEmpty
                            ? IconButton(
                                icon: const Icon(Icons.clear_rounded, size: 16),
                                onPressed: () {
                                  _mobileSearchController.clear();
                                  state.setSearchQuery('');
                                },
                              )
                            : null,
                      ),
                    ),
                    const SizedBox(height: 14),
                  ],

                  // Paula Scher Poster-Inspired Asymmetric Hero Showcase
                  _EditorialHeroShowcase(
                    appState: state,
                    onInspectPack: (pack) => _openPackDetail(
                      context,
                      pack,
                      'featured-pack-cover-${pack.packId}',
                    ),
                    onVisitStore: (store) => _openStorefront(
                      context,
                      store,
                      'store-avatar-${store.sellerId}',
                    ),
                  ),

                  // Horizontal Rail 1: LIVE STORES
                  if (liveStores.isNotEmpty) ...<Widget>[
                    const SizedBox(height: 16),
                    _RailHeader(
                      title: l10n.liveStoresHeader,
                      trailingLabel: l10n.seeAll,
                      showLivePulse: true,
                      onTrailingTap: () => state.setTab(NavTab.liveStores),
                    ),
                    const SizedBox(height: 8),
                    SizedBox(
                      height: 148,
                      child: ListView.separated(
                        scrollDirection: Axis.horizontal,
                        itemCount: liveStores.length,
                        separatorBuilder: (_, _) => const SizedBox(width: 14),
                        itemBuilder: (context, idx) {
                          final st = liveStores[idx];
                          final heroTag = 'store-avatar-${st.sellerId}';
                          return StaggeredEntrance(
                            index: idx,
                            child: SizedBox(
                              width: 310,
                              child: LiveStoreCard(
                                key: Key('discover_live_store_${st.storeId}'),
                                store: st,
                                compact: true,
                                avatarHeroTag: heroTag,
                                onTap: () =>
                                    _openStorefront(context, st, heroTag),
                              ),
                            ),
                          );
                        },
                      ),
                    ),
                  ],

                  // Horizontal Rail 2: CREATOR SERIES
                  if (!isSeriesShelf && seriesList.isNotEmpty) ...<Widget>[
                    const SizedBox(height: 22),
                    _RailHeader(
                      title: l10n.railSeriesTitle,
                      trailingLabel: l10n.seeAll,
                      onTrailingTap: () => state.setTab(NavTab.series),
                    ),
                    const SizedBox(height: 10),
                    SizedBox(
                      height: 144,
                      child: ListView.separated(
                        scrollDirection: Axis.horizontal,
                        itemCount: seriesList.length,
                        separatorBuilder: (_, _) => const SizedBox(width: 14),
                        itemBuilder: (context, idx) {
                          final s = seriesList[idx];
                          return SizedBox(
                            width: 310,
                            child: HoverLiftCard(
                              onTap: () => state.inspectSeries(s),
                              padding: const EdgeInsets.all(12),
                              child: Row(
                                children: <Widget>[
                                  SizedBox(
                                    width: 108,
                                    child: CoverArtwork(
                                      coverUrl: s.coverUrl,
                                      aspectRatio: 1.0,
                                      borderRadius: 10,
                                      isVideo: s.isVideo,
                                    ),
                                  ),
                                  const SizedBox(width: 12),
                                  Expanded(
                                    child: Column(
                                      crossAxisAlignment:
                                          CrossAxisAlignment.start,
                                      mainAxisAlignment:
                                          MainAxisAlignment.center,
                                      children: <Widget>[
                                        Text(
                                          'SERIES • ${s.mediaType}',
                                          style: KaarbitTheme.editorialKicker(),
                                        ),
                                        const SizedBox(height: 4),
                                        Text(
                                          s.title,
                                          maxLines: 2,
                                          overflow: TextOverflow.ellipsis,
                                          style: const TextStyle(
                                            color: KaarbitTheme.textPrimary,
                                            fontSize: 15,
                                            fontWeight: FontWeight.w800,
                                          ),
                                        ),
                                        const SizedBox(height: 4),
                                        Text(
                                          '${s.episodeCount} ep • ${s.followerCount} followers',
                                          style: const TextStyle(
                                            color: KaarbitTheme.textMuted,
                                            fontSize: 12,
                                          ),
                                        ),
                                      ],
                                    ),
                                  ),
                                ],
                              ),
                            ),
                          );
                        },
                      ),
                    ),
                  ],

                  const SizedBox(height: 16),
                  _RailHeader(title: l10n.browseCatalogTitle),
                  const SizedBox(height: 8),

                  // Clean Sort + Media Type + Trusted + Tag Filter Bar (flat borderless dark-gray pills)
                  Container(
                    padding: const EdgeInsets.all(14),
                    decoration: BoxDecoration(
                      color: KaarbitTheme.surface,
                      borderRadius: BorderRadius.circular(14),
                      border: Border.all(color: KaarbitTheme.border),
                    ),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: <Widget>[
                        Wrap(
                          spacing: 6,
                          runSpacing: 8,
                          crossAxisAlignment: WrapCrossAlignment.center,
                          children: <Widget>[
                            ...DiscoveryShelf.values.map((shelf) {
                              final active = state.discoveryShelf == shelf;
                              return _buildPillChip(
                                label: _shelfLabel(l10n, shelf),
                                selected: active,
                                onSelected: (_) =>
                                    state.setDiscoveryShelf(shelf),
                              );
                            }),
                            const SizedBox(
                              height: 20,
                              child: VerticalDivider(
                                width: 16,
                                thickness: 1,
                                color: KaarbitTheme.border,
                              ),
                            ),
                            ...DiscoveryMediaFilter.values.map((mf) {
                              final active = state.mediaFilter == mf;
                              return _buildPillChip(
                                label: _mediaLabel(l10n, mf),
                                selected: active,
                                onSelected: (_) => state.setMediaFilter(mf),
                              );
                            }),
                            const SizedBox(
                              height: 20,
                              child: VerticalDivider(
                                width: 16,
                                thickness: 1,
                                color: KaarbitTheme.border,
                              ),
                            ),
                            _buildFilterPillChip(
                              label: l10n.filterTrusted,
                              selected: state.trustedOnly,
                              onSelected: (_) => state.toggleTrustedOnly(),
                            ),
                          ],
                        ),
                        const SizedBox(height: 10),
                        Wrap(
                          spacing: 6,
                          runSpacing: 6,
                          children: <Widget>[
                            _buildPillChip(
                              label: l10n.filterAllTags,
                              selected: state.selectedTags.isEmpty,
                              onSelected: (_) => state.clearTags(),
                            ),
                            ...tags.map((tag) {
                              final active = state.selectedTags.any(
                                (t) => t.toLowerCase() == tag.toLowerCase(),
                              );
                              return _buildFilterPillChip(
                                label: tag,
                                selected: active,
                                onSelected: (_) => state.toggleTag(tag),
                              );
                            }),
                          ],
                        ),
                      ],
                    ),
                  ),

                  if (!isSeriesShelf && !state.isBusy && discoverPacks.isEmpty)
                    Center(
                      child: Padding(
                        padding: const EdgeInsets.symmetric(
                          horizontal: 24,
                          vertical: 28,
                        ),
                        child: Column(
                          mainAxisSize: MainAxisSize.min,
                          children: <Widget>[
                            const Icon(
                              Icons.storefront_outlined,
                              size: 42,
                              color: KaarbitTheme.textMuted,
                            ),
                            const SizedBox(height: 10),
                            Text(
                              state.errorMessage ??
                                  (state.onlineStores.isEmpty
                                      ? l10n.discoverEmptyNoStores
                                      : l10n.discoverEmptyNoMatches),
                              textAlign: TextAlign.center,
                              style: const TextStyle(
                                color: KaarbitTheme.textMuted,
                              ),
                            ),
                            const SizedBox(height: 10),
                            OutlinedButton.icon(
                              onPressed: state.refreshDiscover,
                              icon: const Icon(Icons.refresh_rounded, size: 18),
                              label: Text(l10n.refresh),
                            ),
                          ],
                        ),
                      ),
                    ),
                ],
              ),
            ),
          ),

          if (isSeriesShelf)
            _buildSeriesSliver(context, state, l10n)
          else if (state.isBusy && discoverPacks.isEmpty)
            const SliverFillRemaining(
              child: Center(child: CircularProgressIndicator()),
            )
          else if (discoverPacks.isNotEmpty)
            SliverPadding(
              padding: const EdgeInsets.fromLTRB(18, 4, 18, 28),
              sliver: SliverLayoutBuilder(
                builder: (context, constraints) {
                  const maxExtent = 260.0;
                  const spacing = 16.0;
                  final crossAxisCount = math.max(
                    1,
                    ((constraints.crossAxisExtent + spacing) /
                            (maxExtent + spacing))
                        .ceil(),
                  );
                  final tileWidth = math.min(
                    maxExtent,
                    (constraints.crossAxisExtent -
                            spacing * (crossAxisCount - 1)) /
                        crossAxisCount,
                  );
                  final tileHeight = tileWidth + 154;

                  return SliverGrid(
                    gridDelegate: SliverGridDelegateWithMaxCrossAxisExtent(
                      maxCrossAxisExtent: maxExtent,
                      crossAxisSpacing: spacing,
                      mainAxisSpacing: spacing,
                      mainAxisExtent: tileHeight,
                    ),
                    delegate: SliverChildBuilderDelegate(
                      (context, index) {
                        final pack = discoverPacks[index];
                        final heroTag = 'pack-cover-${pack.packId}';
                        return StaggeredEntrance(
                          index: index,
                          child: PackCard(
                            pack: pack,
                            heroTag: heroTag,
                            checkoutUrl: state.api.packShareUrl(pack.packId),
                            onTap: () =>
                                _openPackDetail(context, pack, heroTag),
                            onPlayFull: () =>
                                state.playPack(pack, preview: false),
                            onPlayPreview: () =>
                                state.playPack(pack, preview: true),
                            onOpenCheckout: () =>
                                _openWebCheckout(context, state, pack),
                          ),
                        );
                      },
                      childCount: discoverPacks.length,
                    ),
                  );
                },
              ),
            ),
        ],
      ),
    );
  }

  Widget _buildSeriesSliver(
    BuildContext context,
    AppState state,
    AppLocalizations l10n,
  ) {
    final series = state.seriesList;
    if (series.isEmpty) {
      return const SliverFillRemaining(
        hasScrollBody: false,
        child: Center(
          child: Text(
            'No active series right now.',
            style: TextStyle(color: KaarbitTheme.textMuted),
          ),
        ),
      );
    }
    return SliverPadding(
      padding: const EdgeInsets.fromLTRB(18, 4, 18, 28),
      sliver: SliverLayoutBuilder(
        builder: (context, constraints) {
          const maxExtent = 260.0;
          const spacing = 16.0;
          final cols = math.max(
            1,
            ((constraints.crossAxisExtent + spacing) / (maxExtent + spacing))
                .ceil(),
          );
          final tileWidth = math.min(
            maxExtent,
            (constraints.crossAxisExtent - spacing * (cols - 1)) / cols,
          );
          final tileHeight = tileWidth + 132;

          return SliverGrid(
            gridDelegate: SliverGridDelegateWithMaxCrossAxisExtent(
              maxCrossAxisExtent: maxExtent,
              crossAxisSpacing: spacing,
              mainAxisSpacing: spacing,
              mainAxisExtent: tileHeight,
            ),
            delegate: SliverChildBuilderDelegate(
              (context, index) {
                final s = series[index];
                return HoverLiftCard(
                  onTap: () => state.inspectSeries(s),
                  padding: const EdgeInsets.all(10),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: <Widget>[
                      CoverArtwork(
                        coverUrl: s.coverUrl,
                        aspectRatio: 1.0,
                        borderRadius: 10,
                        isVideo: s.isVideo,
                      ),
                      const SizedBox(height: 8),
                      Text(
                        'SERIES  |  ${s.mediaType}',
                        style: const TextStyle(
                          color: KaarbitTheme.accentHover,
                          fontSize: 10,
                          fontWeight: FontWeight.w700,
                        ),
                      ),
                      Text(
                        s.title,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          fontSize: 14,
                          fontWeight: FontWeight.w800,
                        ),
                      ),
                      Text(
                        '${s.episodeCount} episodes • ${s.followerCount} followers',
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 11,
                        ),
                      ),
                      const Spacer(),
                      SizedBox(
                        height: 32,
                        child: s.isFollowing
                            ? OutlinedButton(
                                onPressed: () => state.toggleSeriesFollow(s),
                                child: Text(
                                  l10n.followingSeries,
                                  style: const TextStyle(fontSize: 12),
                                ),
                              )
                            : ElevatedButton(
                                onPressed: () => state.toggleSeriesFollow(s),
                                child: Text(
                                  l10n.followSeries,
                                  style: const TextStyle(fontSize: 12),
                                ),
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
    );
  }

  Widget _buildPillChip({
    required String label,
    required bool selected,
    required ValueChanged<bool> onSelected,
  }) {
    return ChoiceChip(
      label: Text(
        label,
        style: TextStyle(
          fontSize: 12,
          fontWeight: selected ? FontWeight.w800 : FontWeight.w600,
          color: selected ? KaarbitTheme.textOnAccent : KaarbitTheme.textMuted,
        ),
      ),
      selected: selected,
      showCheckmark: false,
      backgroundColor: KaarbitTheme.chipUnselected,
      selectedColor: KaarbitTheme.chipSelected,
      side: BorderSide.none,
      shape: const StadiumBorder(),
      onSelected: onSelected,
    );
  }

  Widget _buildFilterPillChip({
    required String label,
    required bool selected,
    required ValueChanged<bool> onSelected,
  }) {
    return FilterChip(
      label: Text(
        label,
        style: TextStyle(
          fontSize: 12,
          fontWeight: selected ? FontWeight.w800 : FontWeight.w600,
          color: selected ? KaarbitTheme.textOnAccent : KaarbitTheme.textMuted,
        ),
      ),
      selected: selected,
      showCheckmark: false,
      backgroundColor: KaarbitTheme.chipUnselected,
      selectedColor: KaarbitTheme.chipSelected,
      side: BorderSide.none,
      shape: const StadiumBorder(),
      onSelected: onSelected,
    );
  }

  Future<void> _openWebCheckout(
    BuildContext context,
    AppState state,
    PackItem pack,
  ) async {
    final uri = Uri.parse(state.api.storeCheckoutUrl(pack.packId));
    final ok = await launchUrl(uri, mode: LaunchMode.externalApplication);
    if (!ok && context.mounted) {
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(content: Text('Could not open ${uri.toString()}')),
      );
    }
  }
}

class _RailHeader extends StatelessWidget {
  const _RailHeader({
    required this.title,
    this.trailingLabel,
    this.onTrailingTap,
    this.showLivePulse = false,
  });

  final String title;
  final String? trailingLabel;
  final VoidCallback? onTrailingTap;
  final bool showLivePulse;

  @override
  Widget build(BuildContext context) {
    return Row(
      children: <Widget>[
        if (showLivePulse) ...<Widget>[
          const LivePulseDot(size: 8),
          const SizedBox(width: 8),
        ],
        Expanded(
          child: Text(
            title,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: KaarbitTheme.editorialSection(fontSize: 21),
          ),
        ),
        if (trailingLabel != null && onTrailingTap != null)
          TextButton.icon(
            onPressed: onTrailingTap,
            icon: Text(
              trailingLabel!,
              style: const TextStyle(
                color: KaarbitTheme.textMuted,
                fontSize: 12.5,
                fontWeight: FontWeight.w700,
              ),
            ),
            label: const Icon(
              Icons.arrow_forward_rounded,
              size: 15,
              color: KaarbitTheme.textMuted,
            ),
          ),
      ],
    );
  }
}

/// Asymmetric, poster-inspired Paula Scher Featured Drop Banner at the top of Discover:
/// Warm Mayonnaise (#F4EEDB) slanted editorial block on the left + full-bleed artwork on the right.
class _EditorialHeroShowcase extends StatelessWidget {
  const _EditorialHeroShowcase({
    required this.appState,
    required this.onInspectPack,
    required this.onVisitStore,
  });

  final AppState appState;
  final ValueChanged<PackItem> onInspectPack;
  final ValueChanged<OnlineStoreEntry> onVisitStore;

  @override
  Widget build(BuildContext context) {
    final l10n = AppLocalizations.of(context);
    final PackItem? featPack =
        appState.discoverPacks.isNotEmpty ? appState.discoverPacks.first : null;
    final SeriesItem? featSeries =
        appState.seriesList.isNotEmpty ? appState.seriesList.first : null;
    final OnlineStoreEntry? featStore = featPack != null
        ? appState.findLiveStore(
            storeId: featPack.storeId,
            sellerId: featPack.sellerId,
          )
        : (appState.liveStores.isNotEmpty ? appState.liveStores.first : null);

    final badge = featPack != null
        ? 'FEATURED RELEASE'
        : (featSeries != null
            ? l10n.heroFeaturedSeries
            : l10n.heroStorefrontBadge);
    final headline = featPack != null
        ? 'FEATURED DROP /\n${featPack.title.toUpperCase()}'
        : (featSeries != null
            ? featSeries.title.toUpperCase()
            : l10n.heroDefaultHeadline);

    return LayoutBuilder(
      builder: (context, constraints) {
        final isWide = constraints.maxWidth >= 680;
        final isCompactEmpty = featPack == null && featSeries == null;

        return Container(
          constraints: BoxConstraints(minHeight: isCompactEmpty ? 156 : 196),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(14),
            border: Border.all(
              color: KaarbitTheme.editorialBorder,
              width: 1.5,
            ),
          ),
          clipBehavior: Clip.antiAlias,
          child: IntrinsicHeight(
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: <Widget>[
                Expanded(
                  flex: isWide ? 6 : 10,
                  child: ClipPath(
                    clipper: isWide ? const _SlantedRightEdgeClipper() : null,
                    child: Container(
                      color: KaarbitTheme.textPrimary,
                      padding: EdgeInsets.fromLTRB(
                        24,
                        20,
                        isWide ? 44 : 24,
                        20,
                      ),
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        mainAxisAlignment: MainAxisAlignment.center,
                        children: <Widget>[
                          Text(
                            badge,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: KaarbitTheme.editorialKicker(
                              fontSize: 10.5,
                              color: KaarbitTheme.textOnAccent,
                              letterSpacing: 1.6,
                            ),
                          ),
                          const SizedBox(height: 6),
                          Text(
                            headline,
                            maxLines: 2,
                            overflow: TextOverflow.ellipsis,
                            style: KaarbitTheme.editorialDisplay(
                              fontSize: isCompactEmpty
                                  ? 28
                                  : (isWide ? 36 : 26),
                              letterSpacing: -1.4,
                              height: 0.94,
                              color: KaarbitTheme.textOnAccent,
                            ),
                          ),
                          const SizedBox(height: 14),
                          if (featPack != null)
                            Wrap(
                              spacing: 10,
                              runSpacing: 8,
                              children: <Widget>[
                                ElevatedButton.icon(
                                  onPressed: () => onInspectPack(featPack),
                                  style: KaarbitTheme.darkOnCreamStyle(
                                    padding: const EdgeInsets.symmetric(
                                      horizontal: 16,
                                      vertical: 10,
                                    ),
                                  ),
                                  icon: const Icon(
                                    Icons.play_arrow_rounded,
                                    size: 16,
                                  ),
                                  label: const Text('PREVIEW & INSPECT'),
                                ),
                                if (featStore != null)
                                  OutlinedButton.icon(
                                    onPressed: () => onVisitStore(featStore),
                                    style: OutlinedButton.styleFrom(
                                      foregroundColor:
                                          KaarbitTheme.textOnAccent,
                                      side: const BorderSide(
                                        color: KaarbitTheme.textOnAccent,
                                      ),
                                    ),
                                    icon: const Icon(
                                      Icons.storefront_rounded,
                                      size: 15,
                                    ),
                                    label: Text(l10n.heroVisitStore),
                                  ),
                              ],
                            )
                          else if (featSeries != null)
                            Wrap(
                              spacing: 10,
                              runSpacing: 8,
                              children: <Widget>[
                                ElevatedButton(
                                  onPressed: () =>
                                      appState.toggleSeriesFollow(featSeries),
                                  style: KaarbitTheme.darkOnCreamStyle(),
                                  child: Text(
                                    featSeries.isFollowing
                                        ? l10n.followingSeries
                                        : l10n.followSeries,
                                  ),
                                ),
                              ],
                            )
                          else
                            Wrap(
                              spacing: 10,
                              runSpacing: 8,
                              children: <Widget>[
                                if (featStore != null)
                                  ElevatedButton.icon(
                                    onPressed: () => onVisitStore(featStore),
                                    style: KaarbitTheme.darkOnCreamStyle(),
                                    icon: const Icon(
                                      Icons.storefront_rounded,
                                      size: 16,
                                    ),
                                    label: Text(l10n.heroVisitStore),
                                  ),
                                ElevatedButton.icon(
                                  onPressed: () =>
                                      appState.setTab(NavTab.publishPack),
                                  style: KaarbitTheme.darkOnCreamStyle(),
                                  icon: const Icon(
                                    Icons.cloud_upload_rounded,
                                    size: 16,
                                  ),
                                  label: Text(l10n.navPublishPack),
                                ),
                              ],
                            ),
                        ],
                      ),
                    ),
                  ),
                ),
                if (isWide)
                  Expanded(
                    flex: 4,
                    child: featPack != null
                        ? Hero(
                            tag: 'featured-pack-cover-${featPack.packId}',
                            child: CoverArtwork(
                              coverArtB64: featPack.coverArtB64,
                              coverUrl: featPack.coverUrl,
                              aspectRatio: 16 / 9,
                              borderRadius: 0,
                              isVideo: featPack.isVideo,
                            ),
                          )
                        : (featSeries != null
                            ? CoverArtwork(
                                coverUrl: featSeries.coverUrl,
                                aspectRatio: 16 / 9,
                                borderRadius: 0,
                                isVideo: featSeries.isVideo,
                              )
                            : Container(
                                color: KaarbitTheme.card,
                                child: Center(
                                  child: Icon(
                                    Icons.graphic_eq_rounded,
                                    size: 56,
                                    color: KaarbitTheme.textPrimary
                                        .withValues(alpha: 0.14),
                                  ),
                                ),
                              )),
                  ),
              ],
            ),
          ),
        );
      },
    );
  }
}

class _SlantedRightEdgeClipper extends CustomClipper<Path> {
  const _SlantedRightEdgeClipper();

  @override
  Path getClip(Size size) {
    return Path()
      ..moveTo(0, 0)
      ..lineTo(size.width, 0)
      ..lineTo(size.width - 34, size.height)
      ..lineTo(0, size.height)
      ..close();
  }

  @override
  bool shouldReclip(covariant CustomClipper<Path> oldClipper) => false;
}
