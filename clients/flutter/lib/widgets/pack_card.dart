import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../l10n/app_localizations_en.dart';
import '../models/node_models.dart';
import '../models/pack_item.dart';
import '../services/playback_controller.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import 'cover_artwork.dart';
import 'download_progress_indicator.dart';

class PackCard extends StatefulWidget {
  const PackCard({
    super.key,
    required this.pack,
    required this.onPlayFull,
    required this.onPlayPreview,
    required this.onOpenCheckout,
    required this.checkoutUrl,
    this.onTap,
    this.heroTag,
    this.playback,
    this.activeDownload,
    this.needsRedownload = false,
    this.canRedownload = true,
    this.onRedownload,
  });

  final PackItem pack;
  final VoidCallback onPlayFull;
  final VoidCallback onPlayPreview;
  final VoidCallback onOpenCheckout;
  final String checkoutUrl;
  final VoidCallback? onTap;
  final String? heroTag;
  final PlaybackController? playback;
  final PullProgress? activeDownload;
  final bool needsRedownload;
  final bool canRedownload;
  final VoidCallback? onRedownload;

  @override
  State<PackCard> createState() => _PackCardState();
}

class _PackCardState extends State<PackCard> {
  bool _hoverExpanded = false;
  Timer? _hoverIntentTimer;

  @override
  void dispose() {
    _hoverIntentTimer?.cancel();
    super.dispose();
  }

  void _onPointerEnter() {
    _hoverIntentTimer?.cancel();
    _hoverIntentTimer = Timer(const Duration(milliseconds: 280), () {
      if (mounted) {
        setState(() => _hoverExpanded = true);
      }
    });
  }

  void _onPointerExit() {
    _hoverIntentTimer?.cancel();
    _hoverIntentTimer = null;
    if (_hoverExpanded) {
      setState(() => _hoverExpanded = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final pack = widget.pack;
    final playback = widget.playback;
    final isAndroid = defaultTargetPlatform == TargetPlatform.android;
    final l10n = Localizations.of<AppLocalizations>(context, AppLocalizations) ??
        AppLocalizationsEn();
    final reduced = KaarbitMotion.isReducedMotion(context);

    Widget artwork = CoverArtwork(
      coverArtB64: pack.coverArtB64,
      coverUrl: pack.coverUrl,
      aspectRatio: 1.0,
      borderRadius: 10,
      isVideo: pack.isVideo,
    );
    if (widget.heroTag != null && widget.heroTag!.isNotEmpty) {
      artwork = Hero(tag: widget.heroTag!, child: artwork);
    }

    Widget buildCard(bool isThisPackCurrent, bool isThisPackPlaying, double progress) {
      final elevated = _hoverExpanded || isThisPackCurrent;
      final activeDl = widget.activeDownload;
      final isDownloading = activeDl != null && activeDl.active;
      final durationOrTrackPill = pack.isVideo
          ? '2m • VIDEO'
          : '${pack.fileCount} ${pack.fileCount == 1 ? 'TRACK' : 'TRACKS'}';

      return MouseRegion(
        cursor: widget.onTap != null
            ? SystemMouseCursors.click
            : SystemMouseCursors.basic,
        onEnter: (_) => _onPointerEnter(),
        onExit: (_) => _onPointerExit(),
        child: AnimatedScale(
          scale: (!reduced && _hoverExpanded) ? 1.015 : 1.0,
          duration: reduced ? Duration.zero : const Duration(milliseconds: 180),
          curve: Curves.easeOutCubic,
          child: AnimatedContainer(
            duration: reduced ? Duration.zero : const Duration(milliseconds: 180),
            curve: Curves.easeOutCubic,
            decoration: BoxDecoration(
              color: _hoverExpanded ? KaarbitTheme.elevated : KaarbitTheme.card,
              borderRadius: BorderRadius.circular(16),
              border: Border.all(
                color: elevated
                    ? KaarbitTheme.activeBorder
                    : KaarbitTheme.border,
                width: 1.0,
              ),
              boxShadow: _hoverExpanded
                  ? <BoxShadow>[
                      BoxShadow(
                        color: Colors.black.withValues(alpha: 0.36),
                        blurRadius: 18,
                        offset: const Offset(0, 8),
                      ),
                    ]
                  : <BoxShadow>[
                      BoxShadow(
                        color: Colors.black.withValues(alpha: 0.14),
                        blurRadius: 6,
                        offset: const Offset(0, 2),
                      ),
                    ],
            ),
            clipBehavior: Clip.antiAlias,
            child: Material(
              type: MaterialType.transparency,
              child: InkWell(
                borderRadius: BorderRadius.circular(16),
                hoverColor: Colors.transparent,
                onTap: widget.onTap,
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: <Widget>[
                    Padding(
                      padding: const EdgeInsets.fromLTRB(12, 12, 12, 0),
                      child: Stack(
                        children: <Widget>[
                          artwork,
                          // Top-left: Clean media badge or ownership pill (owned2.png calm hierarchy)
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
                                      color: KaarbitTheme.canvas
                                          .withValues(alpha: 0.82),
                                      borderRadius: BorderRadius.circular(6),
                                      border:
                                          Border.all(color: KaarbitTheme.border),
                                    ),
                                    child: Text(
                                      pack.isVideo ? 'VIDEO' : 'MUSIC',
                                      style: const TextStyle(
                                        color: KaarbitTheme.textPrimary,
                                        fontSize: 9.5,
                                        fontWeight: FontWeight.w700,
                                        letterSpacing: 0.5,
                                      ),
                                    ),
                                  ),
                          ),
                          // Top-right: Calm DIRECT badge
                          Positioned(
                            top: 8,
                            right: 8,
                            child: Container(
                              padding: const EdgeInsets.symmetric(
                                horizontal: 8,
                                vertical: 3,
                              ),
                              decoration: BoxDecoration(
                                color: KaarbitTheme.canvas.withValues(alpha: 0.82),
                                borderRadius: BorderRadius.circular(6),
                                border: Border.all(color: KaarbitTheme.border),
                              ),
                              child: const Text(
                                'DIRECT',
                                style: TextStyle(
                                  color: KaarbitTheme.textPrimary,
                                  fontSize: 9.5,
                                  fontWeight: FontWeight.w800,
                                  letterSpacing: 0.5,
                                ),
                              ),
                            ),
                          ),
                          // Live Download Progress overlay when this pack or its preview is downloading
                          if (isDownloading)
                            Positioned(
                              left: 6,
                              right: 6,
                              bottom: 6,
                              child: KaarbitDownloadProgressCard(
                                key: Key('pack_card_download_${pack.packId}'),
                                progress: activeDl,
                                isPreview: pack.trailerPackId.isNotEmpty &&
                                    activeDl.packId == pack.trailerPackId,
                                compact: true,
                              ),
                            ),
                          // Live playing waveform + progress strip along bottom edge of artwork
                          if (isThisPackCurrent)
                            Positioned(
                              left: 0,
                              right: 0,
                              bottom: 0,
                              child: Container(
                                key: Key('pack_card_live_strip_${pack.packId}'),
                                padding: const EdgeInsets.fromLTRB(8, 4, 8, 4),
                                color: KaarbitTheme.canvas.withValues(alpha: 0.88),
                                child: Column(
                                  mainAxisSize: MainAxisSize.min,
                                  children: <Widget>[
                                    Row(
                                      children: <Widget>[
                                        KaarbitWaveformBars(
                                          active: isThisPackPlaying,
                                          barCount: 10,
                                          height: 10,
                                          color: KaarbitTheme.textPrimary,
                                        ),
                                        const Spacer(),
                                        Text(
                                          isThisPackPlaying ? 'PLAYING' : 'PAUSED',
                                          style: const TextStyle(
                                            color: KaarbitTheme.textPrimary,
                                            fontSize: 9,
                                            fontWeight: FontWeight.w800,
                                            letterSpacing: 0.6,
                                          ),
                                        ),
                                      ],
                                    ),
                                    const SizedBox(height: 3),
                                    LinearProgressIndicator(
                                      value: progress.clamp(0.03, 1.0),
                                      minHeight: 2.5,
                                      backgroundColor: KaarbitTheme.elevated,
                                      valueColor:
                                          const AlwaysStoppedAnimation<Color>(
                                        KaarbitTheme.scrubberFill,
                                      ),
                                    ),
                                  ],
                                ),
                              ),
                            ),
                          // Hover Quick-Action Overlay Bar
                          Positioned(
                            left: 6,
                            right: 6,
                            bottom: isThisPackCurrent ? 28 : 6,
                            child: AnimatedOpacity(
                              key: Key('pack_card_quick_actions_${pack.packId}'),
                              opacity: (_hoverExpanded || isThisPackCurrent)
                                  ? 1.0
                                  : 0.0,
                              duration: reduced
                                  ? Duration.zero
                                  : const Duration(milliseconds: 180),
                              child: IgnorePointer(
                                ignoring: !(_hoverExpanded || isThisPackCurrent),
                                child: Container(
                                  padding: const EdgeInsets.symmetric(
                                    horizontal: 8,
                                    vertical: 5,
                                  ),
                                  decoration: BoxDecoration(
                                    color: KaarbitTheme.canvas
                                        .withValues(alpha: 0.88),
                                    borderRadius: BorderRadius.circular(999),
                                    border: Border.all(
                                      color: KaarbitTheme.activeBorder,
                                    ),
                                  ),
                                  child: Row(
                                    children: <Widget>[
                                      InkWell(
                                        key: Key(
                                          'pack_card_quick_play_${pack.packId}',
                                        ),
                                        customBorder: const CircleBorder(),
                                        onTap: isThisPackCurrent &&
                                                playback != null
                                            ? playback.togglePlayPause
                                            : (pack.hasAccess
                                                ? widget.onPlayFull
                                                : widget.onPlayPreview),
                                        child: Container(
                                          width: 26,
                                          height: 26,
                                          decoration: const BoxDecoration(
                                            color: KaarbitTheme.accent,
                                            shape: BoxShape.circle,
                                          ),
                                          child: Icon(
                                            isThisPackPlaying
                                                ? Icons.pause_rounded
                                                : Icons.play_arrow_rounded,
                                            size: 16,
                                            color: KaarbitTheme.textOnAccent,
                                          ),
                                        ),
                                      ),
                                      const SizedBox(width: 6),
                                      InkWell(
                                        key: Key(
                                          'pack_card_quick_info_${pack.packId}',
                                        ),
                                        customBorder: const CircleBorder(),
                                        onTap: widget.onTap,
                                        child: Container(
                                          width: 26,
                                          height: 26,
                                          decoration: BoxDecoration(
                                            color: KaarbitTheme.elevated,
                                            shape: BoxShape.circle,
                                            border: Border.all(
                                              color: KaarbitTheme.border,
                                            ),
                                          ),
                                          child: const Icon(
                                            Icons.info_outline_rounded,
                                            size: 14,
                                            color: KaarbitTheme.textPrimary,
                                          ),
                                        ),
                                      ),
                                      const Spacer(),
                                      Text(
                                        durationOrTrackPill,
                                        style: KaarbitTheme.tabularMetric(
                                          fontSize: 10,
                                          color: KaarbitTheme.textMuted,
                                        ),
                                      ),
                                    ],
                                  ),
                                ),
                              ),
                            ),
                          ),
                        ],
                      ),
                    ),
                    Expanded(
                      child: Padding(
                        padding: const EdgeInsets.fromLTRB(14, 12, 14, 12),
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
                                    fontWeight: FontWeight.w700,
                                    letterSpacing: -0.2,
                                  ),
                                ),
                                const SizedBox(height: 4),
                                Row(
                                  children: <Widget>[
                                    if (pack.seederOnline) ...<Widget>[
                                      const LivePulseDot(size: 6),
                                      const SizedBox(width: 6),
                                    ],
                                    Expanded(
                                      child: Text(
                                        pack.artist.isNotEmpty
                                            ? pack.artist
                                            : pack.storeName,
                                        maxLines: 1,
                                        overflow: TextOverflow.ellipsis,
                                        style: const TextStyle(
                                          color: KaarbitTheme.textMuted,
                                          fontSize: 12,
                                        ),
                                      ),
                                    ),
                                    if (pack.reputationTag.isNotEmpty) ...<Widget>[
                                      const SizedBox(width: 6),
                                      Container(
                                        padding: const EdgeInsets.symmetric(
                                          horizontal: 7,
                                          vertical: 2,
                                        ),
                                        decoration: BoxDecoration(
                                          color: pack.reputationTag == 'Trusted'
                                              ? KaarbitTheme.ownedTintBg
                                              : KaarbitTheme.tagBg,
                                          borderRadius:
                                              BorderRadius.circular(999),
                                          border: Border.all(
                                            color: pack.reputationTag == 'Trusted'
                                                ? KaarbitTheme.ownedGreen
                                                    .withValues(alpha: 0.5)
                                                : KaarbitTheme.accent
                                                    .withValues(alpha: 0.4),
                                          ),
                                        ),
                                        child: Text(
                                          pack.reputationTag,
                                          style: TextStyle(
                                            color: pack.reputationTag == 'Trusted'
                                                ? KaarbitTheme.ownedTintText
                                                : KaarbitTheme.tagText,
                                            fontSize: 9.5,
                                            fontWeight: FontWeight.w600,
                                          ),
                                        ),
                                      ),
                                    ],
                                  ],
                                ),
                                if (pack.tags.isNotEmpty) ...<Widget>[
                                  const SizedBox(height: 6),
                                  Container(
                                    padding: const EdgeInsets.symmetric(
                                      horizontal: 7,
                                      vertical: 2,
                                    ),
                                    decoration: BoxDecoration(
                                      color: KaarbitTheme.tagBgSubtle,
                                      borderRadius: BorderRadius.circular(6),
                                      border: Border.all(
                                        color: KaarbitTheme.hairline,
                                      ),
                                    ),
                                    child: Text(
                                      pack.tags.first,
                                      maxLines: 1,
                                      overflow: TextOverflow.ellipsis,
                                      style: const TextStyle(
                                        color: KaarbitTheme.tagText,
                                        fontSize: 10,
                                        fontWeight: FontWeight.w600,
                                      ),
                                    ),
                                  ),
                                ],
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
                                      style: KaarbitTheme.tabularMetric(
                                        fontSize: 14.5,
                                      ),
                                    ),
                                  )
                                else
                                  Expanded(
                                    child: Align(
                                      alignment: Alignment.centerLeft,
                                      child: Container(
                                        padding: const EdgeInsets.symmetric(
                                          horizontal: 8,
                                          vertical: 2,
                                        ),
                                        decoration: BoxDecoration(
                                          color: pack.isCreator
                                              ? KaarbitTheme.tagBg
                                              : KaarbitTheme.ownedTintBg,
                                          borderRadius: BorderRadius.circular(999),
                                          border: Border.all(
                                            color: pack.isCreator
                                                ? KaarbitTheme.tagText
                                                    .withValues(alpha: 0.45)
                                                : KaarbitTheme.ownedGreen
                                                    .withValues(alpha: 0.55),
                                          ),
                                        ),
                                        child: Text(
                                          pack.isCreator
                                              ? l10n.packCreatorAccess
                                              : ((widget.needsRedownload ||
                                                      pack.isArchived)
                                                  ? 'Owned'
                                                  : l10n.packInLibrary),
                                          maxLines: 1,
                                          overflow: TextOverflow.ellipsis,
                                          style: TextStyle(
                                            color: pack.isCreator
                                                ? KaarbitTheme.tagText
                                                : KaarbitTheme.ownedTintText,
                                            fontSize: 11,
                                            fontWeight: FontWeight.w700,
                                          ),
                                        ),
                                      ),
                                    ),
                                  ),
                                if (isThisPackPlaying)
                                  const Padding(
                                    padding: EdgeInsets.only(right: 6),
                                    child: KaarbitEqualizerBars(
                                      active: true,
                                      size: 13,
                                      color: KaarbitTheme.textPrimary,
                                    ),
                                  ),
                                if (pack.seederOnline) const LivePulseDot(size: 6),
                              ],
                            ),
                            if (pack.hasAccess &&
                                (widget.needsRedownload || pack.isArchived))
                              SizedBox(
                                width: double.infinity,
                                height: 34,
                                child: Tooltip(
                                  message: widget.canRedownload
                                      ? 'Restore & Re-download'
                                      : 'Creator Offline',
                                  child: ElevatedButton.icon(
                                    key: Key('pack_card_redownload_${pack.packId}'),
                                    onPressed: (!widget.canRedownload ||
                                            isDownloading)
                                        ? null
                                        : (widget.onRedownload ??
                                            widget.onPlayFull),
                                    style: KaarbitTheme.primaryCtaStyle(
                                      padding: const EdgeInsets.symmetric(
                                        horizontal: 10,
                                      ),
                                    ),
                                    icon: const Icon(
                                      Icons.cloud_download_rounded,
                                      size: 16,
                                    ),
                                    label: const Text(
                                      'Re-download',
                                      maxLines: 1,
                                      overflow: TextOverflow.ellipsis,
                                    ),
                                  ),
                                ),
                              )
                            else if (pack.hasAccess)
                              SizedBox(
                                width: double.infinity,
                                height: 34,
                                child: ElevatedButton.icon(
                                  onPressed: widget.onPlayFull,
                                  style: KaarbitTheme.primaryCtaStyle(
                                    padding: const EdgeInsets.symmetric(
                                      horizontal: 10,
                                    ),
                                  ),
                                  icon: const Icon(
                                    Icons.play_arrow_rounded,
                                    size: 17,
                                  ),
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
                                      onPressed: widget.onPlayPreview,
                                      icon: const Icon(
                                        Icons.play_circle_outline_rounded,
                                        size: 14,
                                      ),
                                      label: Text(
                                        pack.isVideo ? '2m' : '30s',
                                        maxLines: 1,
                                        overflow: TextOverflow.ellipsis,
                                        style: const TextStyle(fontSize: 11.5),
                                      ),
                                      style: OutlinedButton.styleFrom(
                                        padding: const EdgeInsets.symmetric(
                                          horizontal: 8,
                                        ),
                                      ),
                                    ),
                                  ),
                                  const SizedBox(width: 6),
                                  Expanded(
                                    child: SizedBox(
                                      height: 34,
                                      child: ElevatedButton(
                                        onPressed: widget.onOpenCheckout,
                                        style: KaarbitTheme.primaryCtaStyle(
                                          padding: const EdgeInsets.symmetric(
                                            horizontal: 8,
                                          ),
                                        ),
                                        child: Text(
                                          (isAndroid
                                                  ? l10n.packStore
                                                  : l10n.packBuy)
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
                                            ClipboardData(
                                              text: widget.checkoutUrl,
                                            ),
                                          );
                                          ScaffoldMessenger.of(context)
                                              .showSnackBar(
                                            const SnackBar(
                                              content: Text(
                                                'Store checkout link copied.',
                                              ),
                                              duration: Duration(seconds: 2),
                                            ),
                                          );
                                        },
                                        icon: const Icon(
                                          Icons.link_rounded,
                                          size: 15,
                                        ),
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
            ),
          ),
        ),
      );
    }

    if (playback == null) {
      return buildCard(false, false, 0.0);
    }

    return ListenableBuilder(
      listenable: playback,
      builder: (context, _) {
        final isCurrent = playback.isCurrentPack(
          pack.packId,
          trailerPackId: pack.trailerPackId,
        );
        final isPlaying = playback.isPlaying && isCurrent;
        final totalMs = playback.effectiveDuration.inMilliseconds;
        final progress = (isCurrent && totalMs > 0)
            ? (playback.position.inMilliseconds / totalMs).clamp(0.0, 1.0)
            : 0.0;
        return buildCard(isCurrent, isPlaying, progress);
      },
    );
  }
}

class _OwnershipBadge extends StatelessWidget {
  const _OwnershipBadge({required this.isCreator, required this.label});

  final bool isCreator;
  final String label;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
      decoration: BoxDecoration(
        color: isCreator ? KaarbitTheme.tagBg : KaarbitTheme.ownedGreen,
        borderRadius: BorderRadius.circular(6),
        border: Border.all(
          color: isCreator
              ? KaarbitTheme.tagText.withValues(alpha: 0.55)
              : KaarbitTheme.ownedGreenDark,
        ),
      ),
      child: Text(
        label,
        maxLines: 1,
        overflow: TextOverflow.ellipsis,
        style: TextStyle(
          color: isCreator ? KaarbitTheme.tagText : KaarbitTheme.textOnAccent,
          fontSize: 9.5,
          fontWeight: FontWeight.w800,
          letterSpacing: 0.3,
        ),
      ),
    );
  }
}
