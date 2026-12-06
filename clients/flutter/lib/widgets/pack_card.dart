import 'package:flutter/foundation.dart';
import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';

import '../models/pack_item.dart';
import '../theme/kaarbit_theme.dart';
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
  });

  final PackItem pack;
  final VoidCallback onPlayFull;
  final VoidCallback onPlayPreview;
  final VoidCallback onOpenCheckout;
  final String checkoutUrl;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) {
    final isAndroid = defaultTargetPlatform == TargetPlatform.android;

    return InkWell(
      borderRadius: BorderRadius.circular(14),
      onTap: onTap,
      child: Container(
        decoration: BoxDecoration(
          color: KaarbitTheme.card,
          borderRadius: BorderRadius.circular(14),
          border: Border.all(color: KaarbitTheme.border),
        ),
        clipBehavior: Clip.antiAlias,
        child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Padding(
            padding: const EdgeInsets.fromLTRB(10, 10, 10, 0),
            child: Stack(
              children: <Widget>[
                CoverArtwork(
                  coverArtB64: pack.coverArtB64,
                  coverUrl: pack.coverUrl,
                  aspectRatio: 1.0,
                  borderRadius: 10,
                  isVideo: pack.isVideo,
                ),
                Positioned(
                  top: 8,
                  left: 8,
                  child: Container(
                    padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
                    decoration: BoxDecoration(
                      color: KaarbitTheme.canvas.withValues(alpha: 0.82),
                      borderRadius: BorderRadius.circular(999),
                      border: Border.all(color: KaarbitTheme.border),
                    ),
                    child: Text(
                      pack.isVideo ? 'VIDEO' : 'MUSIC',
                      style: const TextStyle(
                        color: KaarbitTheme.textPrimary,
                        fontSize: 10,
                        fontWeight: FontWeight.w700,
                        letterSpacing: 0.5,
                      ),
                    ),
                  ),
                ),
                if (pack.hasAccess)
                  Positioned(
                    top: 8,
                    right: 8,
                    child: _OwnershipBadge(isCreator: pack.isCreator),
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
                          fontSize: 14,
                          fontWeight: FontWeight.w700,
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
                            style: const TextStyle(
                              color: KaarbitTheme.textPrimary,
                              fontSize: 14,
                              fontWeight: FontWeight.w800,
                            ),
                          ),
                        )
                      else
                        Expanded(
                          child: Text(
                            pack.isCreator ? 'Creator Access' : 'In Library',
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: TextStyle(
                              color: pack.isCreator
                                  ? KaarbitTheme.creatorCyan
                                  : KaarbitTheme.ownedGreen,
                              fontSize: 12,
                              fontWeight: FontWeight.w600,
                            ),
                          ),
                        ),
                      if (pack.seederOnline)
                        Container(
                          width: 8,
                          height: 8,
                          decoration: const BoxDecoration(
                            color: KaarbitTheme.ownedGreen,
                            shape: BoxShape.circle,
                          ),
                        ),
                    ],
                  ),
                  if (pack.hasAccess)
                    SizedBox(
                      width: double.infinity,
                      height: 36,
                      child: ElevatedButton.icon(
                        onPressed: onPlayFull,
                        icon: const Icon(Icons.play_arrow_rounded, size: 18),
                        label: const Text(
                          'Play',
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                        ),
                        style: ElevatedButton.styleFrom(
                          padding: const EdgeInsets.symmetric(horizontal: 10),
                        ),
                      ),
                    )
                  else
                    Row(
                      children: <Widget>[
                        Expanded(
                          child: SizedBox(
                            height: 36,
                            child: OutlinedButton.icon(
                              onPressed: onPlayPreview,
                              icon: const Icon(Icons.play_circle_outline_rounded, size: 16),
                              label: Text(
                                pack.isVideo ? '60s' : '30s',
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                              ),
                              style: OutlinedButton.styleFrom(
                                padding: const EdgeInsets.symmetric(horizontal: 8),
                              ),
                            ),
                          ),
                        ),
                        const SizedBox(width: 8),
                        Expanded(
                          child: SizedBox(
                            height: 36,
                            child: ElevatedButton(
                              onPressed: onOpenCheckout,
                              style: ElevatedButton.styleFrom(
                                padding: const EdgeInsets.symmetric(horizontal: 10),
                              ),
                              child: Text(
                                isAndroid ? 'Store' : 'Buy',
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                                style: const TextStyle(
                                  fontSize: 12,
                                  fontWeight: FontWeight.w600,
                                ),
                              ),
                            ),
                          ),
                        ),
                        if (!isAndroid) ...<Widget>[
                          const SizedBox(width: 4),
                          SizedBox(
                            width: 34,
                            height: 36,
                            child: IconButton(
                              tooltip: 'Copy checkout link',
                              padding: EdgeInsets.zero,
                              onPressed: () {
                                Clipboard.setData(ClipboardData(text: checkoutUrl));
                                ScaffoldMessenger.of(context).showSnackBar(
                                  const SnackBar(
                                    content: Text('Store checkout link copied.'),
                                    duration: Duration(seconds: 2),
                                  ),
                                );
                              },
                              icon: const Icon(Icons.link_rounded, size: 16),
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
      ),
    );
  }
}

class _OwnershipBadge extends StatelessWidget {
  const _OwnershipBadge({required this.isCreator});

  final bool isCreator;

  @override
  Widget build(BuildContext context) {
    final color = isCreator ? KaarbitTheme.creatorCyan : KaarbitTheme.ownedGreen;
    final label = isCreator ? 'Your Upload' : 'Owned';
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.2),
        borderRadius: BorderRadius.circular(999),
        border: Border.all(color: color),
      ),
      child: Text(
        label,
        maxLines: 1,
        overflow: TextOverflow.ellipsis,
        style: TextStyle(
          color: color,
          fontSize: 10,
          fontWeight: FontWeight.w700,
        ),
      ),
    );
  }
}
