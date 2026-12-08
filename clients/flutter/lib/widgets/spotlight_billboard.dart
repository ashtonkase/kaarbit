import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../models/pack_item.dart';
import '../models/spotlight_models.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import 'cover_artwork.dart';

class SpotlightBillboard extends StatelessWidget {
  const SpotlightBillboard({
    super.key,
    required this.appState,
    required this.onInspectPack,
    required this.onPlayPreview,
  });

  final AppState appState;
  final void Function(PackItem pack) onInspectPack;
  final void Function(SpotlightChartItem item) onPlayPreview;

  PackItem _toPackItem(SpotlightChartItem item) {
    final isOwned = appState.isPackOwned(item.packId);
    final isArchived = appState.isPackArchivedInLibrary(item.packId);
    final creatorOnline = appState.isPackCreatorOnline(
      item.packId,
      sellerId: item.artistId,
      storeId: item.artistId,
    );
    return PackItem(
      packId: item.packId,
      sellerId: item.artistId,
      storeId: item.artistId,
      storeName: item.artistName,
      title: item.albumTitle.isNotEmpty ? item.albumTitle : item.title,
      artist: item.artistName,
      mediaType: item.mediaType,
      trailerPackId: item.trailerPackId,
      priceCents: item.priceCents,
      coverArtB64: item.coverArtB64,
      previewTrackRelPath: item.previewTrackRelPath,
      isOwned: isOwned,
      isArchived: isArchived,
      seederOnline: creatorOnline,
      servingMode: item.servingMode,
    );
  }

  @override
  Widget build(BuildContext context) {
    final l10n = AppLocalizations.of(context);
    final items = appState.spotlightItems;
    final category = appState.spotlightCategory;

    return Container(
      key: const Key('spotlight_billboard'),
      margin: const EdgeInsets.only(bottom: 18),
      clipBehavior: Clip.antiAlias,
      decoration: BoxDecoration(
        color: KaarbitTheme.surface,
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: Container(
        decoration: const BoxDecoration(
          border: Border(
            top: BorderSide(color: KaarbitTheme.accent, width: 3),
            left: BorderSide(color: KaarbitTheme.accent, width: 4),
          ),
        ),
        padding: const EdgeInsets.all(18),
        child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Wrap(
            spacing: 12,
            runSpacing: 10,
            alignment: WrapAlignment.spaceBetween,
            crossAxisAlignment: WrapCrossAlignment.center,
            children: <Widget>[
              Wrap(
                spacing: 10,
                runSpacing: 8,
                crossAxisAlignment: WrapCrossAlignment.center,
                children: <Widget>[
                  Text(
                    l10n.spotlightTitle,
                    style: KaarbitTheme.editorialDisplay(
                      fontSize: 28,
                      letterSpacing: -0.9,
                    ),
                  ),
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
                        Text(
                          l10n.spotlightUpdatedLive,
                          style: const TextStyle(
                            color: KaarbitTheme.ownedTintText,
                            fontSize: 10.5,
                            fontWeight: FontWeight.w800,
                            letterSpacing: 1.0,
                          ),
                        ),
                      ],
                    ),
                  ),
                ],
              ),
              SegmentedButton<String>(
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
                    appState.setSpotlightCategory(sel.first);
                  }
                },
              ),
            ],
          ),
          const SizedBox(height: 14),
          if (items.isEmpty)
            Container(
              padding: const EdgeInsets.symmetric(vertical: 16, horizontal: 14),
              decoration: BoxDecoration(
                color: KaarbitTheme.card,
                borderRadius: BorderRadius.circular(10),
                border: Border.all(color: KaarbitTheme.hairlineSoft),
              ),
              child: Text(
                l10n.spotlightEmpty,
                style: const TextStyle(
                  color: KaarbitTheme.textMuted,
                  fontSize: 13,
                ),
              ),
            )
          else
            LayoutBuilder(
              builder: (context, constraints) {
                final columns = constraints.maxWidth >= 900 ? 2 : 1;
                final spacing = 10.0;
                final itemWidth = columns == 2
                    ? (constraints.maxWidth - spacing) / 2
                    : constraints.maxWidth;
                return Wrap(
                  spacing: spacing,
                  runSpacing: 10,
                  children: items.take(10).map((item) {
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
                    return SizedBox(
                      width: itemWidth,
                      child: _SpotlightChartRow(
                        item: item,
                        hostedLabel: l10n.spotlightHostedBadge,
                        isOwned: isOwned,
                        needsRedownload: needsRedownload,
                        canRedownload: canRedownload,
                        isDownloading: isDownloading,
                        onTap: () => onInspectPack(_toPackItem(item)),
                        onPlayPreview: () => onPlayPreview(item),
                        onToggleWishlist: () => appState.toggleWishlist(item),
                        onRedownload: () => appState.restoreAndRedownloadPack(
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
                    );
                  }).toList(growable: false),
                );
              },
            ),
        ],
      ),
      ),
    );
  }
}

class _SpotlightChartRow extends StatelessWidget {
  const _SpotlightChartRow({
    required this.item,
    required this.hostedLabel,
    required this.isOwned,
    required this.needsRedownload,
    required this.canRedownload,
    required this.isDownloading,
    required this.onTap,
    required this.onPlayPreview,
    required this.onToggleWishlist,
    required this.onRedownload,
  });

  final SpotlightChartItem item;
  final String hostedLabel;
  final bool isOwned;
  final bool needsRedownload;
  final bool canRedownload;
  final bool isDownloading;
  final VoidCallback onTap;
  final VoidCallback onPlayPreview;
  final VoidCallback onToggleWishlist;
  final VoidCallback onRedownload;

  String _movementLabel() {
    if (item.rank == 1) return '#1';
    if (item.isNew) return 'NEW';
    if (item.rankDelta > 0) return '▲ +${item.rankDelta}';
    return '';
  }

  @override
  Widget build(BuildContext context) {
    final rankText = item.rank.toString().padLeft(2, '0');
    final moveText = _movementLabel();

    return Material(
      color: KaarbitTheme.card,
      borderRadius: BorderRadius.circular(10),
      child: InkWell(
        key: Key('spotlight_row_${item.packId}_${item.trackIndex}'),
        onTap: onTap,
        borderRadius: BorderRadius.circular(10),
        child: Container(
          padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 10),
          decoration: BoxDecoration(
            borderRadius: BorderRadius.circular(10),
            border: Border.all(color: KaarbitTheme.hairlineSoft),
          ),
          child: Row(
            children: <Widget>[
              SizedBox(
                width: 40,
                child: Text(
                  rankText,
                  textAlign: TextAlign.center,
                  style: KaarbitTheme.editorialDisplay(
                    fontSize: 30,
                    letterSpacing: -1.4,
                    color: KaarbitTheme.textPrimary,
                  ),
                ),
              ),
              const SizedBox(width: 8),
              ClipRRect(
                borderRadius: BorderRadius.circular(6),
                child: SizedBox(
                  width: 44,
                  height: 44,
                  child: CoverArtwork(
                    coverArtB64: item.coverArtB64,
                    isVideo: item.isMovie,
                  ),
                ),
              ),
              const SizedBox(width: 10),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  mainAxisSize: MainAxisSize.min,
                  children: <Widget>[
                    Text(
                      item.title,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                        color: KaarbitTheme.textPrimary,
                        fontWeight: FontWeight.w800,
                        fontSize: 13.5,
                      ),
                    ),
                    const SizedBox(height: 2),
                    Text(
                      '${item.artistName} • ${KaarbitTheme.formatUsdCents(item.priceCents)}',
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                        color: KaarbitTheme.textMuted,
                        fontSize: 11.5,
                      ),
                    ),
                    if (moveText.isNotEmpty || item.isKaarbitHosted) ...<Widget>[
                      const SizedBox(height: 5),
                      Wrap(
                        spacing: 6,
                        runSpacing: 4,
                        children: <Widget>[
                          if (moveText.isNotEmpty)
                            Container(
                              padding: const EdgeInsets.symmetric(
                                horizontal: 7,
                                vertical: 2,
                              ),
                              decoration: BoxDecoration(
                                color: KaarbitTheme.ownedGreen.withValues(alpha: 0.14),
                                borderRadius: BorderRadius.circular(999),
                                border: Border.all(
                                  color: KaarbitTheme.ownedGreen.withValues(alpha: 0.5),
                                ),
                              ),
                              child: Text(
                                moveText,
                                style: const TextStyle(
                                  color: KaarbitTheme.ownedGreen,
                                  fontSize: 10,
                                  fontWeight: FontWeight.w800,
                                ),
                              ),
                            ),
                          if (item.isKaarbitHosted)
                            Container(
                              key: Key('kaarbit_hosted_badge_${item.packId}_${item.trackIndex}'),
                              padding: const EdgeInsets.symmetric(
                                horizontal: 7,
                                vertical: 2,
                              ),
                              decoration: BoxDecoration(
                                color: KaarbitTheme.accent,
                                borderRadius: BorderRadius.circular(4),
                              ),
                              child: Text(
                                hostedLabel,
                                style: const TextStyle(
                                  color: KaarbitTheme.textOnAccent,
                                  fontSize: 10,
                                  fontWeight: FontWeight.w900,
                                  letterSpacing: 0.5,
                                ),
                              ),
                            ),
                          if (isOwned && !needsRedownload)
                            Container(
                              padding: const EdgeInsets.symmetric(
                                horizontal: 7,
                                vertical: 2,
                              ),
                              decoration: BoxDecoration(
                                color: KaarbitTheme.ownedTintBg,
                                borderRadius: BorderRadius.circular(999),
                                border: Border.all(
                                  color: KaarbitTheme.ownedGreen
                                      .withValues(alpha: 0.55),
                                ),
                              ),
                              child: const Text(
                                'OWNED',
                                style: TextStyle(
                                  color: KaarbitTheme.ownedTintText,
                                  fontSize: 9.5,
                                  fontWeight: FontWeight.w800,
                                ),
                              ),
                            ),
                        ],
                      ),
                    ],
                  ],
                ),
              ),
              if (isOwned && needsRedownload) ...<Widget>[
                Tooltip(
                  message: canRedownload
                      ? (item.isKaarbitHosted
                          ? 'Restore & Re-download from KAARBIT Spotlight'
                          : 'Restore & Re-download')
                      : 'Creator Offline',
                  child: ElevatedButton.icon(
                    key: Key('spotlight_redownload_${item.packId}_${item.trackIndex}'),
                    onPressed: (!canRedownload || isDownloading)
                        ? null
                        : onRedownload,
                    style: KaarbitTheme.primaryCtaStyle(
                      padding: const EdgeInsets.symmetric(
                        horizontal: 10,
                        vertical: 6,
                      ),
                    ),
                    icon: const Icon(Icons.cloud_download_rounded, size: 14),
                    label: Text(
                      isDownloading ? 'Downloading...' : 'Re-download',
                      style: const TextStyle(fontSize: 11),
                    ),
                  ),
                ),
                const SizedBox(width: 6),
              ],
              IconButton(
                key: Key('spotlight_play_${item.packId}_${item.trackIndex}'),
                tooltip: 'Preview',
                onPressed: onPlayPreview,
                icon: const Icon(
                  Icons.play_circle_filled_rounded,
                  color: KaarbitTheme.accentHover,
                  size: 26,
                ),
              ),
              OutlinedButton.icon(
                key: Key('spotlight_wishlist_${item.packId}_${item.trackIndex}'),
                onPressed: onToggleWishlist,
                style: OutlinedButton.styleFrom(
                  backgroundColor: item.isWishlisted
                      ? KaarbitTheme.accent
                      : Colors.transparent,
                  foregroundColor: item.isWishlisted
                      ? KaarbitTheme.textOnAccent
                      : KaarbitTheme.textPrimary,
                  padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
                  minimumSize: const Size(0, 32),
                ),
                icon: Icon(
                  item.isWishlisted
                      ? Icons.favorite_rounded
                      : Icons.favorite_border_rounded,
                  size: 15,
                ),
                label: Text(
                  '${item.wishlistCount}',
                  style: const TextStyle(
                    fontSize: 11.5,
                    fontWeight: FontWeight.w800,
                  ),
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }
}
