import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import '../l10n/app_localizations.dart';
import '../models/ledger_models.dart';
import '../models/pack_item.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/cover_artwork.dart';
import '../widgets/kaarbit_cinema_video_player.dart';
import '../widgets/kaarbit_inline_audio_player.dart';
import '../widgets/kaarbit_motion.dart';
import '../widgets/netflix_rails.dart';
import '../widgets/pack_card.dart';
import 'pack_detail_screen.dart';

/// Dedicated Clickable Creator Storefront Page featuring a Paula Scher
/// monumental banner, live status badge, direct ownership tagline, and the
/// creator's full catalog of mounted packs & series.
class StorefrontScreen extends StatefulWidget {
  const StorefrontScreen({
    super.key,
    required this.appState,
    required this.store,
    this.avatarHeroTag,
  });

  final AppState appState;
  final OnlineStoreEntry store;
  final String? avatarHeroTag;

  @override
  State<StorefrontScreen> createState() => _StorefrontScreenState();
}

class _StorefrontScreenState extends State<StorefrontScreen> {
  String get _targetId => widget.store.sellerId.isNotEmpty
      ? widget.store.sellerId
      : widget.store.storeId;

  @override
  void initState() {
    super.initState();
    widget.appState.setActiveStorefrontId(_targetId);
    widget.appState.fetchStorefront(_targetId);
  }

  @override
  void dispose() {
    widget.appState.setActiveStorefrontId('');
    super.dispose();
  }

  OnlineStoreEntry _resolveLatestStore() {
    return widget.appState.findLiveStore(
          storeId: widget.store.storeId,
          sellerId: widget.store.sellerId,
        ) ??
        widget.store;
  }

  List<PackItem> _resolveStorePacks(OnlineStoreEntry currentStore) {
    final out = <PackItem>[];
    final seen = <String>{};
    for (final p in currentStore.packs) {
      if (!p.isTrailer &&
          p.packId.isNotEmpty &&
          seen.add(p.packId.toLowerCase())) {
        out.add(p);
      }
    }
    final stLow = currentStore.storeId.toLowerCase();
    final slLow = currentStore.sellerId.toLowerCase();
    for (final p in widget.appState.discoverPacks) {
      if (p.isTrailer || p.packId.isEmpty) continue;
      final pSt = p.storeId.toLowerCase();
      final pSl = p.sellerId.toLowerCase();
      final matches = (slLow.isNotEmpty && (pSl == slLow || pSt == slLow)) ||
          (stLow.isNotEmpty && (pSt == stLow || pSl == stLow));
      if (matches && seen.add(p.packId.toLowerCase())) {
        out.add(p);
      }
    }
    return out;
  }

  Future<void> _openCheckout(BuildContext context, PackItem pack) async {
    final uri = Uri.parse(widget.appState.api.storeCheckoutUrl(pack.packId));
    await launchUrl(uri, mode: LaunchMode.externalApplication);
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

  @override
  Widget build(BuildContext context) {
    final appState = widget.appState;
    return ListenableBuilder(
      listenable: appState,
      builder: (context, _) {
        final l10n = AppLocalizations.of(context);
        final currentStore = _resolveLatestStore();
        final creatorSeries = appState.seriesList
            .where(
              (s) =>
                  s.creatorId.toLowerCase() ==
                  currentStore.sellerId.toLowerCase(),
            )
            .toList(growable: false);
        final packs = _resolveStorePacks(currentStore);
        final pb = appState.playback;
        final isStorePlaying = packs.any(
          (pk) => pb.isPlayingPack(pk.packId, trailerPackId: pk.trailerPackId),
        );
        final featuredPack =
            currentStore.featuredPack ?? (packs.isNotEmpty ? packs.first : null);

        return Scaffold(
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
                const LivePulseDot(size: 7),
                const SizedBox(width: 8),
                Expanded(
                  child: Text(
                    currentStore.displayName,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: KaarbitTheme.editorialSection(fontSize: 17),
                  ),
                ),
              ],
            ),
            actions: <Widget>[
              IconButton(
                tooltip: l10n.refresh,
                icon: const Icon(Icons.refresh_rounded),
                onPressed: () {
                  appState.fetchStorefront(_targetId);
                  appState.refreshLiveStores(silent: true);
                },
              ),
            ],
          ),
          body: CustomScrollView(
            slivers: <Widget>[
              // Monumental Paula Scher Creator Banner
              SliverToBoxAdapter(
                child: Padding(
                  padding: const EdgeInsets.fromLTRB(20, 20, 20, 12),
                  child: Container(
                    decoration: BoxDecoration(
                      borderRadius: BorderRadius.circular(18),
                      border: Border.all(color: KaarbitTheme.hairline),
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
                    clipBehavior: Clip.antiAlias,
                    child: Stack(
                      children: <Widget>[
                        if (featuredPack != null &&
                            (featuredPack.coverArtB64.isNotEmpty ||
                                featuredPack.coverUrl.isNotEmpty))
                          Positioned.fill(
                            child: Opacity(
                              opacity: 0.22,
                              child: KenBurnsArtwork(
                                child: CoverArtwork(
                                  coverArtB64: featuredPack.coverArtB64,
                                  coverUrl: featuredPack.coverUrl,
                                  aspectRatio: null,
                                  borderRadius: 0,
                                  isVideo: featuredPack.isVideo,
                                ),
                              ),
                            ),
                          ),
                        Positioned.fill(
                          child: AmbientHeroGlow(
                            seed: currentStore.displayName,
                            intensity: 0.10,
                          ),
                        ),
                        Padding(
                          padding: const EdgeInsets.all(28),
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.start,
                            children: <Widget>[
                              Wrap(
                                spacing: 20,
                                runSpacing: 16,
                                crossAxisAlignment: WrapCrossAlignment.center,
                                children: <Widget>[
                                  StoreAvatar(
                                    storeName: currentStore.displayName,
                                    storeIconB64: currentStore.storeIconB64,
                                    avatarUrl: currentStore.avatarUrl,
                                    size: 76,
                                    showLiveDot: true,
                                    isPlaying: isStorePlaying,
                                    heroTag: widget.avatarHeroTag ??
                                        'store-avatar-${currentStore.sellerId}',
                                  ),
                            ConstrainedBox(
                              constraints: const BoxConstraints(maxWidth: 720),
                              child: Column(
                                crossAxisAlignment: CrossAxisAlignment.start,
                                children: <Widget>[
                                  Wrap(
                                    spacing: 10,
                                    runSpacing: 6,
                                    crossAxisAlignment:
                                        WrapCrossAlignment.center,
                                    children: <Widget>[
                                      Container(
                                        padding: const EdgeInsets.symmetric(
                                          horizontal: 10,
                                          vertical: 4,
                                        ),
                                        decoration: BoxDecoration(
                                          color: KaarbitTheme.ownedGreen
                                              .withValues(alpha: 0.16),
                                          borderRadius:
                                              BorderRadius.circular(999),
                                          border: Border.all(
                                            color: KaarbitTheme.ownedGreen
                                                .withValues(alpha: 0.7),
                                          ),
                                        ),
                                        child: Row(
                                          mainAxisSize: MainAxisSize.min,
                                          children: <Widget>[
                                            const LivePulseDot(size: 6),
                                            const SizedBox(width: 5),
                                            Text(
                                              l10n.storeLiveBadge,
                                              style: const TextStyle(
                                                color: KaarbitTheme.ownedGreen,
                                                fontSize: 10.5,
                                                fontWeight: FontWeight.w800,
                                                letterSpacing: 0.8,
                                              ),
                                            ),
                                          ],
                                        ),
                                      ),
                                      Container(
                                        padding: const EdgeInsets.symmetric(
                                          horizontal: 10,
                                          vertical: 4,
                                        ),
                                        decoration: BoxDecoration(
                                          color: KaarbitTheme.tagBg,
                                          borderRadius:
                                              BorderRadius.circular(999),
                                          border: Border.all(
                                            color: KaarbitTheme.accent
                                                .withValues(alpha: 0.45),
                                          ),
                                        ),
                                        child: Text(
                                          currentStore.reputationTag,
                                          style: const TextStyle(
                                            color: KaarbitTheme.tagText,
                                            fontSize: 11,
                                            fontWeight: FontWeight.w700,
                                          ),
                                        ),
                                      ),
                                    ],
                                  ),
                                  const SizedBox(height: 12),
                                  Text(
                                    currentStore.displayName.toUpperCase(),
                                    style: KaarbitTheme.editorialDisplay(
                                      fontSize: 42,
                                      letterSpacing: -2.2,
                                    ),
                                  ),
                                  const SizedBox(height: 10),
                                  Container(
                                    padding: const EdgeInsets.symmetric(
                                      horizontal: 12,
                                      vertical: 6,
                                    ),
                                    decoration: BoxDecoration(
                                      color: KaarbitTheme.canvas
                                          .withValues(alpha: 0.55),
                                      borderRadius: BorderRadius.circular(8),
                                      border: Border.all(
                                        color: KaarbitTheme.hairlineSoft,
                                      ),
                                    ),
                                    child: Text(
                                      l10n.storefrontOwnershipTagline,
                                      style: const TextStyle(
                                        color: KaarbitTheme.textPrimary,
                                        fontSize: 13,
                                        fontWeight: FontWeight.w600,
                                      ),
                                    ),
                                  ),
                                ],
                              ),
                            ),
                          ],
                        ),
                        const SizedBox(height: 20),
                        const Divider(height: 1, color: KaarbitTheme.hairline),
                        const SizedBox(height: 14),
                        Wrap(
                          spacing: 28,
                          runSpacing: 10,
                          children: <Widget>[
                            _StoreMetric(
                              label: l10n.storefrontCatalogHeading,
                              value: l10n.storePacksCount(packs.length),
                            ),
                            if (currentStore.ratingCount > 0)
                              _StoreMetric(
                                label: 'RATING',
                                value:
                                    '★ ${currentStore.avgRating.toStringAsFixed(1)} (${currentStore.ratingCount})',
                              ),
                            _StoreMetric(
                              label: 'VERIFIED SALES',
                              value: '${currentStore.verifiedSalesCount}',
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
        ),

              // Localized Inline Audio / Video Player for this Storefront
              SliverToBoxAdapter(
                child: ListenableBuilder(
                  listenable: pb,
                  builder: (context, _) {
                    final activeInlinePack = packs.where(
                      (pk) => pb.isCurrentPack(
                        pk.packId,
                        trailerPackId: pk.trailerPackId,
                      ),
                    );
                    if (pb.currentItem == null ||
                        pb.isInlineDismissed ||
                        activeInlinePack.isEmpty) {
                      return const SizedBox.shrink();
                    }
                    return Padding(
                      padding: const EdgeInsets.fromLTRB(20, 4, 20, 8),
                      child: pb.currentItem!.isVideo
                          ? ConstrainedBox(
                              constraints: const BoxConstraints(maxHeight: 380),
                              child: KaarbitCinemaVideoPlayer(
                                key: const Key('storefront_inline_video_player'),
                                controller: pb,
                                surfaceId: 'storefront_$_targetId',
                              ),
                            )
                          : KaarbitInlineAudioPlayer(
                              key: const Key('storefront_inline_audio_player'),
                              controller: pb,
                              surfaceId: 'storefront_$_targetId',
                            ),
                    );
                  },
                ),
              ),

              // Section Title: Mounted Packs
              SliverToBoxAdapter(
                child: Padding(
                  padding: const EdgeInsets.fromLTRB(20, 14, 20, 10),
                  child: Text(
                    l10n.storefrontCatalogHeading,
                    style: KaarbitTheme.editorialSection(fontSize: 22),
                  ),
                ),
              ),

              if (appState.isBusy && packs.isEmpty)
                SliverPadding(
                  padding: const EdgeInsets.fromLTRB(20, 4, 20, 24),
                  sliver: SliverGrid(
                    gridDelegate: const SliverGridDelegateWithMaxCrossAxisExtent(
                      maxCrossAxisExtent: 260,
                      crossAxisSpacing: 16,
                      mainAxisSpacing: 16,
                      mainAxisExtent: 340,
                    ),
                    delegate: SliverChildBuilderDelegate(
                      (_, _) => const KaarbitSkeletonCard(),
                      childCount: 4,
                    ),
                  ),
                )
              else if (packs.isEmpty)
                SliverToBoxAdapter(
                  child: Padding(
                    padding: const EdgeInsets.all(24),
                    child: Container(
                      padding: const EdgeInsets.all(28),
                      decoration: BoxDecoration(
                        color: KaarbitTheme.surface,
                        borderRadius: BorderRadius.circular(14),
                        border: Border.all(color: KaarbitTheme.border),
                      ),
                      child: Text(
                        l10n.storefrontEmptyCatalog,
                        textAlign: TextAlign.center,
                        style: const TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 14,
                        ),
                      ),
                    ),
                  ),
                )
              else
                SliverPadding(
                  padding: const EdgeInsets.fromLTRB(24, 6, 24, 32),
                  sliver: SliverLayoutBuilder(
                    builder: (context, constraints) {
                      const maxExtent = 276.0;
                      const spacing = 20.0;
                      final cols = math.max(
                        1,
                        ((constraints.crossAxisExtent + spacing) /
                                (maxExtent + spacing))
                            .ceil(),
                      );
                      final tileWidth = math.min(
                        maxExtent,
                        (constraints.crossAxisExtent - spacing * (cols - 1)) /
                            cols,
                      );
                      final tileHeight = tileWidth + 186;

                      return SliverGrid(
                        gridDelegate: SliverGridDelegateWithMaxCrossAxisExtent(
                          maxCrossAxisExtent: maxExtent,
                          crossAxisSpacing: spacing,
                          mainAxisSpacing: spacing,
                          mainAxisExtent: tileHeight,
                        ),
                        delegate: SliverChildBuilderDelegate(
                          (context, index) {
                            final pack = packs[index];
                            final heroTag = 'pack-cover-${pack.packId}';
                            final isOwned = appState.isPackOwned(
                              pack.packId,
                              fallbackOwned: pack.isOwned,
                              fallbackCreator: pack.isCreator,
                            );
                            final needsRedownload = appState.needsRedownload(
                              pack.packId,
                              isOwned: isOwned,
                              isCreator: pack.isCreator,
                              isArchived: pack.isArchived,
                            );
                            final canRedownload = appState.canRedownloadPack(
                              pack.packId,
                              sellerId: pack.sellerId.isNotEmpty
                                  ? pack.sellerId
                                  : currentStore.sellerId,
                              storeId: pack.storeId.isNotEmpty
                                  ? pack.storeId
                                  : currentStore.storeId,
                              fallbackSeederOnline: pack.seederOnline,
                              servingMode: pack.servingMode,
                            );
                            return StaggeredEntrance(
                              index: index,
                              child: PackCard(
                                pack: pack,
                                heroTag: heroTag,
                                playback: pb,
                                activeDownload: appState.activeDownloadForPack(
                                  pack.packId,
                                  trailerPackId: pack.trailerPackId,
                                ),
                                needsRedownload: needsRedownload,
                                canRedownload: canRedownload,
                                onRedownload: () =>
                                    appState.restoreAndRedownloadPack(
                                  packId: pack.packId,
                                  packTitle: pack.title,
                                  artist: pack.artist,
                                  isVideo: pack.isVideo,
                                  sellerId: pack.sellerId.isNotEmpty
                                      ? pack.sellerId
                                      : currentStore.sellerId,
                                  storeId: pack.storeId.isNotEmpty
                                      ? pack.storeId
                                      : currentStore.storeId,
                                  fallbackSeederOnline: pack.seederOnline,
                                  servingMode: pack.servingMode,
                                ),
                                checkoutUrl:
                                    appState.api.packShareUrl(pack.packId),
                                onTap: () =>
                                    _openPackDetail(context, pack, heroTag),
                                onPlayFull: () =>
                                    appState.playPack(pack, preview: false),
                                onPlayPreview: () =>
                                    appState.playPack(pack, preview: true),
                                onOpenCheckout: () =>
                                    _openCheckout(context, pack),
                              ),
                            );
                          },
                          childCount: packs.length,
                        ),
                      );
                    },
                  ),
                ),

              // Creator Series section
              if (creatorSeries.isNotEmpty) ...<Widget>[
                SliverToBoxAdapter(
                  child: Padding(
                    padding: const EdgeInsets.fromLTRB(20, 8, 20, 10),
                    child: Text(
                      l10n.storefrontSeriesHeading,
                      style: KaarbitTheme.editorialSection(fontSize: 22),
                    ),
                  ),
                ),
                SliverToBoxAdapter(
                  child: NetflixHorizontalRail(
                    railId: 'storefront_series_$_targetId',
                    height: 220,
                    padding: const EdgeInsets.symmetric(horizontal: 20),
                    itemCount: creatorSeries.length,
                    itemBuilder: (context, idx) {
                      final s = creatorSeries[idx];
                      return SizedBox(
                        width: 280,
                        child: HoverLiftCard(
                          onTap: () => appState.inspectSeries(s),
                          padding: const EdgeInsets.all(14),
                          child: Row(
                            children: <Widget>[
                              SizedBox(
                                width: 110,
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
                                  crossAxisAlignment: CrossAxisAlignment.start,
                                  mainAxisAlignment: MainAxisAlignment.center,
                                  children: <Widget>[
                                    Text(
                                      s.mediaType,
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
                                    const SizedBox(height: 10),
                                    SizedBox(
                                      height: 30,
                                      child: OutlinedButton(
                                        onPressed: () =>
                                            appState.toggleSeriesFollow(s),
                                        child: Text(
                                          s.isFollowing
                                              ? l10n.followingSeries
                                              : l10n.followSeries,
                                          style: const TextStyle(fontSize: 11.5),
                                        ),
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
                const SliverToBoxAdapter(child: SizedBox(height: 28)),
              ],
            ],
          ),
        );
      },
    );
  }
}

class _StoreMetric extends StatelessWidget {
  const _StoreMetric({required this.label, required this.value});

  final String label;
  final String value;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: <Widget>[
        Text(label, style: KaarbitTheme.editorialKicker()),
        const SizedBox(height: 2),
        Text(value, style: KaarbitTheme.tabularMetric(fontSize: 16)),
      ],
    );
  }
}
