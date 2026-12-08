import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../models/ledger_models.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/cover_artwork.dart';
import '../widgets/kaarbit_cinema_video_player.dart';
import '../widgets/kaarbit_inline_audio_player.dart';
import '../widgets/kaarbit_motion.dart';
import 'storefront_screen.dart';

/// Live Stores Directory screen accessible from the sidebar under MAIN.
class LiveStoresScreen extends StatelessWidget {
  const LiveStoresScreen({super.key, required this.appState});

  final AppState appState;

  void _openStorefront(
    BuildContext context,
    OnlineStoreEntry store,
    String heroTag,
  ) {
    Navigator.of(context).push(
      KaarbitPageRoute<void>(
        builder: (_) => StorefrontScreen(
          appState: appState,
          store: store,
          avatarHeroTag: heroTag,
        ),
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final l10n = AppLocalizations.of(context);
    final stores = appState.liveStores;

    return RefreshIndicator(
      onRefresh: () => appState.refreshLiveStores(),
      child: CustomScrollView(
        slivers: <Widget>[
          SliverToBoxAdapter(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(20, 20, 20, 14),
              child: Container(
                padding: const EdgeInsets.all(24),
                decoration: BoxDecoration(
                  color: KaarbitTheme.surface,
                  borderRadius: BorderRadius.circular(18),
                  border: Border.all(color: KaarbitTheme.hairline),
                ),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: <Widget>[
                    Row(
                      children: <Widget>[
                        const LivePulseDot(size: 9),
                        const SizedBox(width: 8),
                        Text(
                          l10n.storeLiveBadge,
                          style: KaarbitTheme.editorialKicker(
                            color: KaarbitTheme.ownedGreen,
                          ),
                        ),
                        const Spacer(),
                        OutlinedButton.icon(
                          onPressed: () => appState.refreshLiveStores(),
                          icon: const Icon(Icons.refresh_rounded, size: 16),
                          label: Text(l10n.refresh),
                        ),
                      ],
                    ),
                    const SizedBox(height: 10),
                    Text(
                      l10n.liveStoresHeader,
                      style: KaarbitTheme.editorialDisplay(
                        fontSize: 40,
                        letterSpacing: -2.2,
                      ),
                    ),
                    const SizedBox(height: 6),
                    Text(
                      l10n.liveStoresSubtitle,
                      style: const TextStyle(
                        color: KaarbitTheme.textMuted,
                        fontSize: 14,
                      ),
                    ),
                  ],
                ),
              ),
            ),
          ),
          if (appState.playback.currentItem != null &&
              !appState.playback.isInlineDismissed)
            SliverToBoxAdapter(
              child: Padding(
                padding: const EdgeInsets.fromLTRB(20, 0, 20, 14),
                child: appState.playback.currentItem!.isVideo
                    ? ConstrainedBox(
                        constraints: const BoxConstraints(maxHeight: 360),
                        child: KaarbitCinemaVideoPlayer(
                          key: const Key('live_stores_inline_player'),
                          controller: appState.playback,
                          surfaceId: 'live_stores',
                        ),
                      )
                    : KaarbitInlineAudioPlayer(
                        key: const Key('live_stores_inline_player'),
                        controller: appState.playback,
                        surfaceId: 'live_stores',
                      ),
              ),
            ),
          if (appState.isBusy && stores.isEmpty)
            SliverPadding(
              padding: const EdgeInsets.fromLTRB(20, 4, 20, 28),
              sliver: SliverGrid(
                gridDelegate: const SliverGridDelegateWithMaxCrossAxisExtent(
                  maxCrossAxisExtent: 360,
                  crossAxisSpacing: 16,
                  mainAxisSpacing: 16,
                  mainAxisExtent: 204,
                ),
                delegate: SliverChildBuilderDelegate(
                  (_, _) => const KaarbitSkeletonCard(compact: true),
                  childCount: 4,
                ),
              ),
            )
          else if (stores.isEmpty)
            SliverFillRemaining(
              hasScrollBody: false,
              child: Center(
                child: Padding(
                  padding: const EdgeInsets.all(28),
                  child: Column(
                    mainAxisSize: MainAxisSize.min,
                    children: <Widget>[
                      const Icon(
                        Icons.storefront_outlined,
                        size: 52,
                        color: KaarbitTheme.textMuted,
                      ),
                      const SizedBox(height: 14),
                      Text(
                        l10n.liveStoresEmpty,
                        textAlign: TextAlign.center,
                        style: const TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 14,
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            )
          else
            SliverPadding(
              padding: const EdgeInsets.fromLTRB(20, 4, 20, 28),
              sliver: SliverLayoutBuilder(
                builder: (context, constraints) {
                  const maxExtent = 360.0;
                  const spacing = 16.0;
                  final cols = math.max(
                    1,
                    ((constraints.crossAxisExtent + spacing) /
                            (maxExtent + spacing))
                        .ceil(),
                  );
                  return SliverGrid(
                    gridDelegate: SliverGridDelegateWithFixedCrossAxisCount(
                      crossAxisCount: cols,
                      crossAxisSpacing: spacing,
                      mainAxisSpacing: spacing,
                      mainAxisExtent: 204,
                    ),
                    delegate: SliverChildBuilderDelegate(
                      (context, idx) {
                        final st = stores[idx];
                        final heroTag = 'store-avatar-${st.sellerId}';
                        return LiveStoreCard(
                          key: Key('live_store_card_${st.storeId}'),
                          store: st,
                          avatarHeroTag: heroTag,
                          isPlaying: st.packs.any(
                            (pk) => appState.playback.isPlayingPack(
                              pk.packId,
                              trailerPackId: pk.trailerPackId,
                            ),
                          ),
                          onTap: () => _openStorefront(context, st, heroTag),
                        );
                      },
                      childCount: stores.length,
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

/// Reusable tactile Live Store card used in both Discover's horizontal rail and
/// the Live Stores directory screen.
class LiveStoreCard extends StatelessWidget {
  const LiveStoreCard({
    super.key,
    required this.store,
    required this.onTap,
    this.avatarHeroTag,
    this.compact = false,
    this.isPlaying = false,
  });

  final OnlineStoreEntry store;
  final VoidCallback onTap;
  final String? avatarHeroTag;
  final bool compact;
  final bool isPlaying;

  @override
  Widget build(BuildContext context) {
    final l10n = AppLocalizations.of(context);
    final feat = store.featuredPack;

    return HoverLiftCard(
      onTap: onTap,
      borderRadius: 16,
      backgroundColor: KaarbitTheme.card,
      padding: EdgeInsets.all(compact ? 12 : 16),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        mainAxisAlignment: MainAxisAlignment.spaceBetween,
        children: <Widget>[
          Row(
            children: <Widget>[
              StoreAvatar(
                storeName: store.displayName,
                storeIconB64: store.storeIconB64,
                avatarUrl: store.avatarUrl,
                size: compact ? 40 : 52,
                showLiveDot: true,
                isPlaying: isPlaying,
                heroTag: avatarHeroTag,
              ),
              const SizedBox(width: 12),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: <Widget>[
                    Text(
                      store.displayName,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                        color: KaarbitTheme.textPrimary,
                        fontSize: 15,
                        fontWeight: FontWeight.w800,
                        letterSpacing: -0.4,
                      ),
                    ),
                    const SizedBox(height: 2),
                    Row(
                      children: <Widget>[
                        Text(
                          l10n.storePacksCount(store.effectivePackCount),
                          style: KaarbitTheme.tabularMetric(
                            fontSize: 12,
                            fontWeight: FontWeight.w700,
                            color: KaarbitTheme.textMuted,
                          ),
                        ),
                        const Text(
                          '  •  ',
                          style: TextStyle(
                            color: KaarbitTheme.textMuted,
                            fontSize: 11,
                          ),
                        ),
                        Flexible(
                          child: Text(
                            store.reputationTag,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: TextStyle(
                              color: store.reputationTag == 'Trusted'
                                  ? KaarbitTheme.ownedGreen
                                  : KaarbitTheme.textMuted,
                              fontSize: 11.5,
                              fontWeight: FontWeight.w600,
                            ),
                          ),
                        ),
                      ],
                    ),
                  ],
                ),
              ),
              const Icon(
                Icons.arrow_forward_rounded,
                size: 18,
                color: KaarbitTheme.textMuted,
              ),
            ],
          ),
          if (feat != null) ...<Widget>[
            SizedBox(height: compact ? 8 : 12),
            Container(
              padding: EdgeInsets.all(compact ? 8 : 10),
              decoration: BoxDecoration(
                color: KaarbitTheme.surface,
                borderRadius: BorderRadius.circular(10),
                border: Border.all(color: KaarbitTheme.hairlineSoft),
              ),
              child: Row(
                children: <Widget>[
                  SizedBox(
                    width: compact ? 34 : 40,
                    height: compact ? 34 : 40,
                    child: CoverArtwork(
                      coverArtB64: feat.coverArtB64,
                      coverUrl: feat.coverUrl,
                      aspectRatio: 1.0,
                      borderRadius: 6,
                      isVideo: feat.isVideo,
                    ),
                  ),
                  const SizedBox(width: 10),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: <Widget>[
                        Text(
                          feat.title,
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                          style: const TextStyle(
                            color: KaarbitTheme.textPrimary,
                            fontSize: 12.5,
                            fontWeight: FontWeight.w700,
                          ),
                        ),
                        Text(
                          feat.formattedPrice,
                          style: KaarbitTheme.tabularMetric(
                            fontSize: 11.5,
                            color: KaarbitTheme.textMuted,
                          ),
                        ),
                      ],
                    ),
                  ),
                ],
              ),
            ),
          ] else ...<Widget>[
            SizedBox(height: compact ? 8 : 12),
            Text(
              l10n.storefrontOwnershipTagline,
              maxLines: 2,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(
                color: KaarbitTheme.textMuted,
                fontSize: 12,
              ),
            ),
          ],
        ],
      ),
    );
  }
}
