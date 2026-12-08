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
      seederOnline: true,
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
        color: const Color(0xFF161512),
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: Container(
        decoration: const BoxDecoration(
          border: Border(
            top: BorderSide(color: KaarbitTheme.textPrimary, width: 3),
            left: BorderSide(color: KaarbitTheme.textPrimary, width: 4),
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
                      color: KaarbitTheme.textPrimary.withValues(alpha: 0.10),
                      borderRadius: BorderRadius.circular(999),
                      border: Border.all(
                        color: KaarbitTheme.textPrimary.withValues(alpha: 0.30),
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
                            color: KaarbitTheme.textPrimary,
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
                color: const Color(0xFF1B1A16),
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
                    return SizedBox(
                      width: itemWidth,
                      child: _SpotlightChartRow(
                        item: item,
                        hostedLabel: l10n.spotlightHostedBadge,
                        onTap: () => onInspectPack(_toPackItem(item)),
                        onPlayPreview: () => onPlayPreview(item),
                        onToggleWishlist: () => appState.toggleWishlist(item),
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
    required this.onTap,
    required this.onPlayPreview,
    required this.onToggleWishlist,
  });

  final SpotlightChartItem item;
  final String hostedLabel;
  final VoidCallback onTap;
  final VoidCallback onPlayPreview;
  final VoidCallback onToggleWishlist;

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
      color: const Color(0xFF1B1A16),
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
                                color: KaarbitTheme.textPrimary,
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
                        ],
                      ),
                    ],
                  ],
                ),
              ),
              IconButton(
                key: Key('spotlight_play_${item.packId}_${item.trackIndex}'),
                tooltip: 'Preview',
                onPressed: onPlayPreview,
                icon: const Icon(
                  Icons.play_circle_filled_rounded,
                  color: KaarbitTheme.textPrimary,
                  size: 26,
                ),
              ),
              OutlinedButton.icon(
                key: Key('spotlight_wishlist_${item.packId}_${item.trackIndex}'),
                onPressed: onToggleWishlist,
                style: OutlinedButton.styleFrom(
                  backgroundColor: item.isWishlisted
                      ? KaarbitTheme.textPrimary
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
