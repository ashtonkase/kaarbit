import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../l10n/app_localizations_en.dart';
import '../models/pack_item.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import 'cover_artwork.dart';

class PackCard extends StatelessWidget {
  const PackCard({
    super.key,
    required this.pack,
    required this.onPlayFull,
    required this.onPlayPreview,
    required this.onOpenCheckout,
    required this.checkoutUrl,
    this.onTap,
    this.heroTag,
  });

  final PackItem pack;
  final VoidCallback onPlayFull;
  final VoidCallback onPlayPreview;
  final VoidCallback onOpenCheckout;
  final String checkoutUrl;
  final VoidCallback? onTap;
  final String? heroTag;

  @override
  Widget build(BuildContext context) {
    final isAndroid = defaultTargetPlatform == TargetPlatform.android;
    final l10n = Localizations.of<AppLocalizations>(context, AppLocalizations) ??
        AppLocalizationsEn();

    Widget artwork = CoverArtwork(
      coverArtB64: pack.coverArtB64,
      coverUrl: pack.coverUrl,
      aspectRatio: 1.0,
      borderRadius: 10,
      isVideo: pack.isVideo,
    );
    if (heroTag != null && heroTag!.isNotEmpty) {
      artwork = Hero(tag: heroTag!, child: artwork);
    }

    return HoverLiftCard(
      onTap: onTap,
      borderRadius: 14,
      backgroundColor: KaarbitTheme.card,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Padding(
            padding: const EdgeInsets.fromLTRB(10, 10, 10, 0),
            child: Stack(
              children: <Widget>[
                artwork,
                // Top-left: Media / Ownership badge
                Positioned(
                  top: 8,
                  left: 8,
                  child: pack.hasAccess
                      ? _OwnershipBadge(
                          isCreator: pack.isCreator,
                          label: pack.isCreator
                              ? l10n.packYourUpload
                              : l10n.packOwned,
                        )
                      : Container(
                          padding: const EdgeInsets.symmetric(
                            horizontal: 8,
                            vertical: 3,
                          ),
                          decoration: BoxDecoration(
                            color: KaarbitTheme.canvas.withValues(alpha: 0.86),
                            borderRadius: BorderRadius.circular(999),
                            border: Border.all(color: KaarbitTheme.border),
                          ),
                          child: Text(
                            pack.isVideo ? 'VIDEO' : 'MUSIC',
                            style: const TextStyle(
                              color: KaarbitTheme.textPrimary,
                              fontSize: 9.5,
                              fontWeight: FontWeight.w800,
                              letterSpacing: 0.6,
                            ),
                          ),
                        ),
                ),
                // Top-right: High-contrast Warm Mayonnaise DIRECT corner badge
                Positioned(
                  top: 8,
                  right: 8,
                  child: Container(
                    padding: const EdgeInsets.symmetric(
                      horizontal: 8,
                      vertical: 3,
                    ),
                    decoration: BoxDecoration(
                      color: KaarbitTheme.textPrimary,
                      borderRadius: BorderRadius.circular(999),
                    ),
                    child: const Text(
                      'DIRECT',
                      style: TextStyle(
                        color: KaarbitTheme.textOnAccent,
                        fontSize: 9.5,
                        fontWeight: FontWeight.w900,
                        letterSpacing: 0.6,
                      ),
                    ),
                  ),
                ),
              ],
            ),
          ),
          Expanded(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(12, 10, 12, 10),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                mainAxisAlignment: MainAxisAlignment.spaceBetween,
                children: <Widget>[
                  Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: <Widget>[
                      Text(
                        pack.title,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          color: KaarbitTheme.textPrimary,
                          fontSize: 14.5,
                          fontWeight: FontWeight.w800,
                          letterSpacing: -0.3,
                        ),
                      ),
                      const SizedBox(height: 2),
                      Text(
                        pack.artist.isNotEmpty ? pack.artist : pack.storeName,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 12,
                        ),
                      ),
                    ],
                  ),
                  Row(
                    children: <Widget>[
                      if (!pack.hasAccess)
                        Expanded(
                          child: Text(
                            pack.formattedPrice,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: KaarbitTheme.tabularMetric(fontSize: 14.5),
                          ),
                        )
                      else
                        Expanded(
                          child: Text(
                            pack.isCreator
                                ? l10n.packCreatorAccess
                                : l10n.packInLibrary,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: TextStyle(
                              color: pack.isCreator
                                  ? KaarbitTheme.textPrimary
                                  : KaarbitTheme.ownedGreen,
                              fontSize: 12,
                              fontWeight: FontWeight.w700,
                            ),
                          ),
                        ),
                      if (pack.seederOnline) const LivePulseDot(size: 6),
                    ],
                  ),
                  if (pack.hasAccess)
                    SizedBox(
                      width: double.infinity,
                      height: 34,
                      child: ElevatedButton.icon(
                        onPressed: onPlayFull,
                        style: KaarbitTheme.primaryCtaStyle(
                          padding: const EdgeInsets.symmetric(horizontal: 10),
                        ),
                        icon: const Icon(Icons.play_arrow_rounded, size: 17),
                        label: Text(
                          l10n.packPlay.toUpperCase(),
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                        ),
                      ),
                    )
                  else
                    Row(
                      children: <Widget>[
                        SizedBox(
                          height: 34,
                          child: OutlinedButton.icon(
                            onPressed: onPlayPreview,
                            icon: const Icon(
                              Icons.play_circle_outline_rounded,
                              size: 14,
                            ),
                            label: Text(
                              pack.isVideo ? '60s' : '30s',
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: const TextStyle(fontSize: 11.5),
                            ),
                            style: OutlinedButton.styleFrom(
                              padding:
                                  const EdgeInsets.symmetric(horizontal: 8),
                            ),
                          ),
                        ),
                        const SizedBox(width: 6),
                        Expanded(
                          child: SizedBox(
                            height: 34,
                            child: ElevatedButton(
                              onPressed: onOpenCheckout,
                              style: KaarbitTheme.primaryCtaStyle(
                                padding:
                                    const EdgeInsets.symmetric(horizontal: 8),
                              ),
                              child: Text(
                                (isAndroid ? l10n.packStore : l10n.packBuy)
                                    .toUpperCase(),
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                              ),
                            ),
                          ),
                        ),
                        if (!isAndroid) ...<Widget>[
                          const SizedBox(width: 4),
                          SizedBox(
                            width: 30,
                            height: 34,
                            child: IconButton(
                              tooltip: l10n.packCopyShareUrl,
                              padding: EdgeInsets.zero,
                              onPressed: () {
                                Clipboard.setData(
                                  ClipboardData(text: checkoutUrl),
                                );
                                ScaffoldMessenger.of(context).showSnackBar(
                                  const SnackBar(
                                    content: Text('Store checkout link copied.'),
                                    duration: Duration(seconds: 2),
                                  ),
                                );
                              },
                              icon: const Icon(Icons.link_rounded, size: 15),
                            ),
                          ),
                        ],
                      ],
                    ),
                ],
              ),
            ),
          ),
        ],
      ),
    );
  }
}

class _OwnershipBadge extends StatelessWidget {
  const _OwnershipBadge({required this.isCreator, required this.label});

  final bool isCreator;
  final String label;

  @override
  Widget build(BuildContext context) {
    final color = isCreator ? KaarbitTheme.textPrimary : KaarbitTheme.ownedGreen;
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
      decoration: BoxDecoration(
        color: KaarbitTheme.canvas.withValues(alpha: 0.88),
        borderRadius: BorderRadius.circular(999),
        border: Border.all(color: color),
      ),
      child: Text(
        label,
        maxLines: 1,
        overflow: TextOverflow.ellipsis,
        style: TextStyle(
          color: color,
          fontSize: 9.5,
          fontWeight: FontWeight.w700,
        ),
      ),
    );
  }
}
