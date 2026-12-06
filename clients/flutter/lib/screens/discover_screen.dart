import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import '../models/pack_item.dart';
import '../models/series_item.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/cover_artwork.dart';
import '../widgets/pack_card.dart';

/// 1-to-1 mirror of `render_storefront_view` in `clients/desktop/src/ui_shell.cpp`.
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

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    final tags = _mergedTags(state);
    final isSeriesShelf = state.discoveryShelf == DiscoveryShelf.series;

    return RefreshIndicator(
      onRefresh: () async {
        await state.refreshDiscover();
        await state.refreshSeries(silent: true);
      },
      child: CustomScrollView(
        slivers: <Widget>[
          SliverToBoxAdapter(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(16, 14, 16, 10),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: <Widget>[
                  if (MediaQuery.of(context).size.width < 900) ...<Widget>[
                    TextField(
                      controller: _mobileSearchController,
                      onSubmitted: state.setSearchQuery,
                      decoration: InputDecoration(
                        hintText: 'Search packs, series, creators, or tags...',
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
                    const SizedBox(height: 12),
                  ],

                  // Featured Series / Release Hero Banner
                  _FeaturedHeroBanner(appState: state),
                  const SizedBox(height: 12),

                  // Clean Sort + Media Type + Trusted + Tag Filter Bar (flat borderless dark-gray pills)
                  Container(
                    padding: const EdgeInsets.all(12),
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
                                label: shelf.label,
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
                                label: mf.label,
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
                              label: 'Trusted',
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
                              label: 'All Tags',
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
                ],
              ),
            ),
          ),

          if (isSeriesShelf)
            _buildSeriesSliver(context, state)
          else if (state.isBusy && state.discoverPacks.isEmpty)
            const SliverFillRemaining(
              child: Center(child: CircularProgressIndicator()),
            )
          else if (state.discoverPacks.isEmpty)
            SliverFillRemaining(
              hasScrollBody: false,
              child: Center(
                child: Padding(
                  padding: const EdgeInsets.all(24),
                  child: Column(
                    mainAxisSize: MainAxisSize.min,
                    children: <Widget>[
                      const Icon(
                        Icons.storefront_outlined,
                        size: 48,
                        color: KaarbitTheme.textMuted,
                      ),
                      const SizedBox(height: 12),
                      Text(
                        state.errorMessage ??
                            (state.onlineStores.isEmpty
                                ? 'No stores are currently online. Open Publish Pack on another node to publish.'
                                : 'No packs match the active discovery shelf, tag filters, or search query.'),
                        textAlign: TextAlign.center,
                        style: const TextStyle(color: KaarbitTheme.textMuted),
                      ),
                      const SizedBox(height: 12),
                      OutlinedButton.icon(
                        onPressed: state.refreshDiscover,
                        icon: const Icon(Icons.refresh_rounded, size: 18),
                        label: const Text('Refresh'),
                      ),
                    ],
                  ),
                ),
              ),
            )
          else
            SliverPadding(
              padding: const EdgeInsets.fromLTRB(16, 4, 16, 24),
              sliver: SliverLayoutBuilder(
                builder: (context, constraints) {
                  const maxExtent = 260.0;
                  const spacing = 14.0;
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
                  final tileHeight = tileWidth + 152;

                  return SliverGrid(
                    gridDelegate: SliverGridDelegateWithMaxCrossAxisExtent(
                      maxCrossAxisExtent: maxExtent,
                      crossAxisSpacing: spacing,
                      mainAxisSpacing: spacing,
                      mainAxisExtent: tileHeight,
                    ),
                    delegate: SliverChildBuilderDelegate(
                      (context, index) {
                        final pack = state.discoverPacks[index];
                        return PackCard(
                          pack: pack,
                          checkoutUrl: state.api.packShareUrl(pack.packId),
                          onTap: () => state.inspectPack(pack),
                          onPlayFull: () => state.playPack(pack, preview: false),
                          onPlayPreview: () =>
                              state.playPack(pack, preview: true),
                          onOpenCheckout: () =>
                              _openWebCheckout(context, state, pack),
                        );
                      },
                      childCount: state.discoverPacks.length,
                    ),
                  );
                },
              ),
            ),
        ],
      ),
    );
  }

  Widget _buildSeriesSliver(BuildContext context, AppState state) {
    final series = state.seriesList;
    if (series.isEmpty) {
      return const SliverFillRemaining(
        hasScrollBody: false,
        child: Center(
          child: Text(
            'No series match the current filter. Create one in Manage Series!',
            style: TextStyle(color: KaarbitTheme.textMuted),
          ),
        ),
      );
    }
    return SliverPadding(
      padding: const EdgeInsets.fromLTRB(16, 4, 16, 24),
      sliver: SliverLayoutBuilder(
        builder: (context, constraints) {
          const maxExtent = 260.0;
          const spacing = 14.0;
          final cols = math.max(
            1,
            ((constraints.crossAxisExtent + spacing) / (maxExtent + spacing))
                .ceil(),
          );
          final tileWidth = math.min(
            maxExtent,
            (constraints.crossAxisExtent - spacing * (cols - 1)) / cols,
          );
          final tileHeight = tileWidth + 130;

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
                return InkWell(
                  borderRadius: BorderRadius.circular(14),
                  onTap: () => state.inspectSeries(s),
                  child: Container(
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
                            fontWeight: FontWeight.w700,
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
                                  child: const Text(
                                    'Following',
                                    style: TextStyle(fontSize: 12),
                                  ),
                                )
                              : ElevatedButton(
                                  onPressed: () => state.toggleSeriesFollow(s),
                                  child: const Text(
                                    'Follow Series',
                                    style: TextStyle(fontSize: 12),
                                  ),
                                ),
                        ),
                      ],
                    ),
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
          fontWeight: selected ? FontWeight.w600 : FontWeight.w500,
          color: selected ? KaarbitTheme.textPrimary : KaarbitTheme.textMuted,
        ),
      ),
      selected: selected,
      showCheckmark: false,
      backgroundColor: KaarbitTheme.chipUnselected,
      selectedColor: KaarbitTheme.chipSelected,
      side: selected
          ? const BorderSide(color: KaarbitTheme.activeBorder)
          : BorderSide.none,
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
          fontWeight: selected ? FontWeight.w600 : FontWeight.w500,
          color: selected ? KaarbitTheme.textPrimary : KaarbitTheme.textMuted,
        ),
      ),
      selected: selected,
      showCheckmark: false,
      backgroundColor: KaarbitTheme.chipUnselected,
      selectedColor: KaarbitTheme.chipSelected,
      side: selected
          ? const BorderSide(color: KaarbitTheme.activeBorder)
          : BorderSide.none,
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

class _FeaturedHeroBanner extends StatelessWidget {
  const _FeaturedHeroBanner({required this.appState});

  final AppState appState;

  @override
  Widget build(BuildContext context) {
    final SeriesItem? featSeries =
        appState.seriesList.isNotEmpty ? appState.seriesList.first : null;
    final PackItem? featPack = appState.discoverPacks.isNotEmpty
        ? appState.discoverPacks.first
        : null;

    final badge = featSeries != null
        ? 'FEATURED SERIES'
        : (featPack != null ? 'FEATURED RELEASE' : 'KAARBIT STOREFRONT');
    final title = featSeries != null
        ? featSeries.title
        : (featPack != null
            ? featPack.title
            : 'Direct-to-Creator P2P Media');

    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 20, vertical: 18),
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.border),
        gradient: const LinearGradient(
          begin: Alignment.topLeft,
          end: Alignment.bottomRight,
          colors: <Color>[
            KaarbitTheme.elevated,
            KaarbitTheme.card,
            KaarbitTheme.surface,
          ],
        ),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: <Widget>[
          Text(
            badge,
            style: const TextStyle(
              color: KaarbitTheme.accentHover,
              fontSize: 11,
              fontWeight: FontWeight.w800,
              letterSpacing: 0.7,
            ),
          ),
          const SizedBox(height: 4),
          Text(
            title,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: const TextStyle(
              fontSize: 22,
              fontWeight: FontWeight.w900,
              color: KaarbitTheme.textPrimary,
            ),
          ),
          const SizedBox(height: 10),
          if (featSeries != null)
            Wrap(
              spacing: 12,
              runSpacing: 8,
              crossAxisAlignment: WrapCrossAlignment.center,
              children: <Widget>[
                Text(
                  '${featSeries.episodeCount} episodes  •  ${featSeries.followerCount} followers',
                  style: const TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 13,
                  ),
                ),
                ElevatedButton(
                  onPressed: () => appState.toggleSeriesFollow(featSeries),
                  style: ElevatedButton.styleFrom(
                    backgroundColor: featSeries.isFollowing
                        ? KaarbitTheme.card
                        : KaarbitTheme.accent,
                  ),
                  child: Text(
                    featSeries.isFollowing ? 'Following' : 'Follow Series',
                  ),
                ),
                if (featSeries.latestPackId.isNotEmpty)
                  OutlinedButton(
                    onPressed: () =>
                        appState.inspectPackById(featSeries.latestPackId),
                    child: const Text('Preview Latest'),
                  ),
              ],
            )
          else if (featPack != null)
            Wrap(
              spacing: 12,
              runSpacing: 8,
              crossAxisAlignment: WrapCrossAlignment.center,
              children: <Widget>[
                Text(
                  featPack.artist.isNotEmpty
                      ? featPack.artist
                      : featPack.storeName,
                  style: const TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 13,
                  ),
                ),
                ElevatedButton(
                  onPressed: () => appState.inspectPack(featPack),
                  child: const Text('Preview & Inspect'),
                ),
              ],
            )
          else
            const Text(
              'Publish a pack or follow a creator series to populate live P2P drops.',
              style: TextStyle(color: KaarbitTheme.textMuted, fontSize: 13),
            ),
        ],
      ),
    );
  }
}
