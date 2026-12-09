import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../models/pack_item.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/cover_artwork.dart';
import '../widgets/download_progress_indicator.dart';
import '../widgets/kaarbit_cinema_video_player.dart';
import '../widgets/kaarbit_inline_audio_player.dart';
import '../widgets/kaarbit_motion.dart';
import 'storefront_screen.dart';

/// Rich Steam-style Pack Detail View with Hero cover art transition,
/// P2P ownership badge, ratings, tags, tracklist preview, and Buy/Play actions.
class PackDetailScreen extends StatefulWidget {
  const PackDetailScreen({
    super.key,
    required this.appState,
    required this.pack,
    this.heroTag,
  });

  final AppState appState;
  final PackItem pack;
  final String? heroTag;

  @override
  State<PackDetailScreen> createState() => _PackDetailScreenState();
}

class _PackDetailScreenState extends State<PackDetailScreen> {
  bool _buying = false;

  PackItem _resolveLatestPack() {
    for (final p in widget.appState.discoverPacks) {
      if (p.packId == widget.pack.packId) return p;
    }
    for (final st in widget.appState.liveStores) {
      for (final p in st.packs) {
        if (p.packId == widget.pack.packId) return p;
      }
    }
    return widget.pack;
  }

  Future<void> _buyPack(PackItem pk) async {
    setState(() => _buying = true);
    try {
      await widget.appState.buyPack(pk);
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('Purchased "${pk.title}"!')),
        );
      }
    } catch (e) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text(e.toString())),
        );
      }
    } finally {
      if (mounted) setState(() => _buying = false);
    }
  }

  void _openCreatorStore(PackItem pk) {
    final store = widget.appState.findLiveStore(
      storeId: pk.storeId,
      sellerId: pk.sellerId,
    );
    if (store == null) return;
    Navigator.of(context).push(
      KaarbitPageRoute<void>(
        builder: (_) => StorefrontScreen(
          appState: widget.appState,
          store: store,
        ),
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: widget.appState,
      builder: (context, _) {
        final l10n = AppLocalizations.of(context);
        final pk = _resolveLatestPack();
        final shareUrl = widget.appState.api.packShareUrl(pk.packId);
        final localTracks = widget.appState.localTracks
            .where((t) => t.packId == pk.packId)
            .toList(growable: false);
        final trackCount = localTracks.isNotEmpty
            ? localTracks.length
            : (pk.trackNames.isNotEmpty
                ? pk.trackNames.length
                : (pk.fileCount > 0 ? pk.fileCount : 1));
        final matchedStore = widget.appState.findLiveStore(
          storeId: pk.storeId,
          sellerId: pk.sellerId,
        );
        final mountedMatch = widget.appState.mountedPacks
            .where((m) => m.packId == pk.packId)
            .toList(growable: false);
        final creatorNotes = pk.description.isNotEmpty
            ? pk.description
            : (mountedMatch.isNotEmpty ? mountedMatch.first.description : '');

        return Scaffold(
          backgroundColor: KaarbitTheme.canvas,
          appBar: AppBar(
            backgroundColor: KaarbitTheme.surface,
            title: Text(
              l10n.packDetailsTitle,
              style: KaarbitTheme.editorialSection(fontSize: 17),
            ),
            leading: IconButton(
              tooltip: l10n.back,
              icon: const Icon(Icons.arrow_back_rounded),
              onPressed: () => Navigator.of(context).maybePop(),
            ),
            actions: <Widget>[
              if (matchedStore != null)
                Padding(
                  padding: const EdgeInsets.only(right: 12),
                  child: (MediaQuery.maybeSizeOf(context)?.width ?? 0) > 0 &&
                          MediaQuery.maybeSizeOf(context)!.width < 480
                      ? IconButton(
                          tooltip: l10n.heroVisitStore,
                          onPressed: () => _openCreatorStore(pk),
                          icon: const Icon(Icons.storefront_rounded, size: 20),
                        )
                      : OutlinedButton.icon(
                          onPressed: () => _openCreatorStore(pk),
                          icon: const Icon(Icons.storefront_rounded, size: 16),
                          label: Text(l10n.heroVisitStore),
                        ),
                ),
            ],
          ),
          body: SafeArea(
            top: false,
            child: LayoutBuilder(
              builder: (context, constraints) {
              final isWide = constraints.maxWidth >= 880;
              return SingleChildScrollView(
                padding: EdgeInsets.symmetric(
                  horizontal: isWide ? 36 : 16,
                  vertical: 24,
                ),
                child: Center(
                  child: ConstrainedBox(
                    constraints: const BoxConstraints(maxWidth: 1120),
                    child: isWide
                        ? Row(
                            crossAxisAlignment: CrossAxisAlignment.start,
                            children: <Widget>[
                              SizedBox(
                                width: 380,
                                child: _buildLeftPosterColumn(
                                  context,
                                  l10n,
                                  pk,
                                  shareUrl,
                                  matchedStore != null,
                                ),
                              ),
                              const SizedBox(width: 32),
                              Expanded(
                                child: _buildRightDetailsColumn(
                                  context,
                                  l10n,
                                  pk,
                                  localTracks,
                                  trackCount,
                                  creatorNotes,
                                  matchedStore != null,
                                ),
                              ),
                            ],
                          )
                        : Column(
                            crossAxisAlignment: CrossAxisAlignment.stretch,
                            children: <Widget>[
                              _buildLeftPosterColumn(
                                context,
                                l10n,
                                pk,
                                shareUrl,
                                matchedStore != null,
                              ),
                              const SizedBox(height: 24),
                              _buildRightDetailsColumn(
                                context,
                                l10n,
                                pk,
                                localTracks,
                                trackCount,
                                creatorNotes,
                                matchedStore != null,
                              ),
                            ],
                          ),
                  ),
                ),
              );
            },
          ),
        ),
        );
      },
    );
  }

  Widget _buildLeftPosterColumn(
    BuildContext context,
    AppLocalizations l10n,
    PackItem pk,
    String shareUrl,
    bool hasLiveStore,
  ) {
    Widget artwork = CoverArtwork(
      coverArtB64: pk.coverArtB64,
      coverUrl: pk.coverUrl,
      aspectRatio: 1.0,
      borderRadius: 16,
      isVideo: pk.isVideo,
    );
    if (widget.heroTag != null && widget.heroTag!.isNotEmpty) {
      artwork = Hero(tag: widget.heroTag!, child: artwork);
    }

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        Container(
          decoration: BoxDecoration(
            borderRadius: BorderRadius.circular(18),
            border: Border.all(color: KaarbitTheme.activeBorder),
            boxShadow: <BoxShadow>[
              BoxShadow(
                color: Colors.black.withValues(alpha: 0.45),
                blurRadius: 28,
                offset: const Offset(0, 14),
              ),
            ],
          ),
          clipBehavior: Clip.antiAlias,
          child: artwork,
        ),
        const SizedBox(height: 16),
        // Prominent Direct-P2P Ownership Guarantee Badge
        Container(
          padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 12),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(12),
            border: Border.all(color: KaarbitTheme.hairline),
          ),
          child: Row(
            children: <Widget>[
              const Icon(
                Icons.verified_user_rounded,
                color: KaarbitTheme.ownedGreen,
                size: 20,
              ),
              const SizedBox(width: 10),
              Expanded(
                child: Text(
                  l10n.packOwnershipBadge,
                  style: const TextStyle(
                    color: KaarbitTheme.textPrimary,
                    fontSize: 12.5,
                    fontWeight: FontWeight.w700,
                  ),
                ),
              ),
            ],
          ),
        ),
        const SizedBox(height: 12),
        if (pk.tags.isNotEmpty) ...<Widget>[
          Text(l10n.packTagsTitle, style: KaarbitTheme.editorialKicker()),
          const SizedBox(height: 8),
          Wrap(
            spacing: 6,
            runSpacing: 6,
            children: pk.tags
                .map(
                  (t) => Container(
                    padding:
                        const EdgeInsets.symmetric(horizontal: 10, vertical: 5),
                    decoration: BoxDecoration(
                      color: KaarbitTheme.tagBgSubtle,
                      borderRadius: BorderRadius.circular(999),
                      border: Border.all(color: KaarbitTheme.hairline),
                    ),
                    child: Text(
                      t,
                      style: const TextStyle(
                        color: KaarbitTheme.tagText,
                        fontSize: 12,
                        fontWeight: FontWeight.w600,
                      ),
                    ),
                  ),
                )
                .toList(growable: false),
          ),
          const SizedBox(height: 14),
        ],
        OutlinedButton.icon(
          onPressed: () {
            Clipboard.setData(ClipboardData(text: shareUrl));
            ScaffoldMessenger.of(context).showSnackBar(
              SnackBar(content: Text('Share URL copied: $shareUrl')),
            );
          },
          icon: const Icon(Icons.share_rounded, size: 16),
          label: Text(l10n.packCopyShareUrl),
        ),
        if (hasLiveStore) ...<Widget>[
          const SizedBox(height: 8),
          OutlinedButton.icon(
            onPressed: () => _openCreatorStore(pk),
            icon: const Icon(Icons.storefront_rounded, size: 16),
            label: Text(l10n.heroVisitStore),
          ),
        ],
      ],
    );
  }

  Widget _buildRightDetailsColumn(
    BuildContext context,
    AppLocalizations l10n,
    PackItem pk,
    List<dynamic> localTracks,
    int trackCount,
    String creatorNotes,
    bool hasLiveStore,
  ) {
    final avgRating =
        pk.packRatingCount > 0 ? pk.packAvgRating : pk.sellerAvgRating;
    final ratingCount =
        pk.packRatingCount > 0 ? pk.packRatingCount : pk.sellerRatingCount;
    final isOwned = widget.appState.isPackOwned(
      pk.packId,
      fallbackOwned: pk.isOwned,
      fallbackCreator: pk.isCreator,
    );
    final needsRedownload = widget.appState.needsRedownload(
      pk.packId,
      isOwned: isOwned,
      isCreator: pk.isCreator,
      isArchived: pk.isArchived,
    );
    final canRedownload = widget.appState.canRedownloadPack(
      pk.packId,
      sellerId: pk.sellerId,
      storeId: pk.storeId,
      fallbackSeederOnline: pk.seederOnline,
      servingMode: pk.servingMode,
    );
    final isHosted = widget.appState.isPackKaarbitHosted(
      pk.packId,
      servingMode: pk.servingMode,
    );
    final activeFullDl = widget.appState.activeDownloadForPack(pk.packId);
    final isDownloadingFull = activeFullDl != null && activeFullDl.active;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        Wrap(
          spacing: 10,
          runSpacing: 8,
          crossAxisAlignment: WrapCrossAlignment.center,
          children: <Widget>[
            Text(
              pk.seriesTitle.isNotEmpty
                  ? '${pk.seriesTitle.toUpperCase()}  •  EP ${pk.episodeNumber > 0 ? pk.episodeNumber : 1}'
                  : '${pk.mediaType.toUpperCase()}  •  ${pk.fileCount} ${pk.fileCount == 1 ? 'FILE' : 'TRACKS'}',
              style: KaarbitTheme.editorialKicker(
                color: KaarbitTheme.textPrimary,
              ),
            ),
            if (pk.seederOnline)
              Container(
                padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
                decoration: BoxDecoration(
                  color: KaarbitTheme.ownedGreen.withValues(alpha: 0.14),
                  borderRadius: BorderRadius.circular(999),
                  border: Border.all(
                    color: KaarbitTheme.ownedGreen.withValues(alpha: 0.5),
                  ),
                ),
                child: Row(
                  mainAxisSize: MainAxisSize.min,
                  children: <Widget>[
                    const LivePulseDot(size: 6),
                    const SizedBox(width: 4),
                    Text(
                      l10n.storeLiveBadge,
                      style: const TextStyle(
                        color: KaarbitTheme.ownedGreen,
                        fontSize: 10,
                        fontWeight: FontWeight.w800,
                      ),
                    ),
                  ],
                ),
              ),
          ],
        ),
        const SizedBox(height: 10),
        Text(
          pk.title.toUpperCase(),
          style: KaarbitTheme.editorialDisplay(
            fontSize: 38,
            letterSpacing: -1.9,
          ),
        ),
        const SizedBox(height: 8),
        Row(
          children: <Widget>[
            Expanded(
              child: InkWell(
                onTap: hasLiveStore ? () => _openCreatorStore(pk) : null,
                child: Text(
                  pk.artist.isNotEmpty ? pk.artist : pk.storeName,
                  style: TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 16,
                    fontWeight: FontWeight.w600,
                    decoration: hasLiveStore
                        ? TextDecoration.underline
                        : TextDecoration.none,
                  ),
                ),
              ),
            ),
          ],
        ),
        const SizedBox(height: 16),

        // Steam-depth metrics strip: Price, Rating, Reputation, Ownership
        Container(
          padding: const EdgeInsets.all(16),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(14),
            border: Border.all(color: KaarbitTheme.hairline),
          ),
          child: Wrap(
            spacing: 24,
            runSpacing: 12,
            crossAxisAlignment: WrapCrossAlignment.center,
            children: <Widget>[
              if (!isOwned)
                Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: <Widget>[
                    Text('PRICE', style: KaarbitTheme.editorialKicker()),
                    const SizedBox(height: 2),
                    Text(
                      pk.formattedPrice,
                      style: KaarbitTheme.tabularMetric(fontSize: 24),
                    ),
                  ],
                ),
              Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: <Widget>[
                  Text('REPUTATION', style: KaarbitTheme.editorialKicker()),
                  const SizedBox(height: 4),
                  Text(
                    pk.reputationTag.isEmpty ? 'New Seller' : pk.reputationTag,
                    style: TextStyle(
                      color: pk.reputationTag == 'Trusted'
                          ? KaarbitTheme.ownedGreen
                          : KaarbitTheme.textPrimary,
                      fontSize: 14,
                      fontWeight: FontWeight.w800,
                    ),
                  ),
                ],
              ),
              if (ratingCount > 0)
                Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: <Widget>[
                    Text('RATING', style: KaarbitTheme.editorialKicker()),
                    const SizedBox(height: 4),
                    Row(
                      mainAxisSize: MainAxisSize.min,
                      children: <Widget>[
                        const Icon(
                          Icons.star_rounded,
                          size: 16,
                          color: KaarbitTheme.warningAmber,
                        ),
                        const SizedBox(width: 4),
                        Text(
                          '${avgRating.toStringAsFixed(1)} ($ratingCount)',
                          style: KaarbitTheme.tabularMetric(fontSize: 14),
                        ),
                      ],
                    ),
                  ],
                ),
              if (isOwned)
                Container(
                  padding:
                      const EdgeInsets.symmetric(horizontal: 10, vertical: 5),
                  decoration: BoxDecoration(
                    color: pk.isCreator
                        ? KaarbitTheme.tagBg
                        : KaarbitTheme.ownedTintBg,
                    borderRadius: BorderRadius.circular(999),
                    border: Border.all(
                      color: pk.isCreator
                          ? KaarbitTheme.tagText
                          : KaarbitTheme.ownedGreen,
                    ),
                  ),
                  child: Text(
                    pk.isCreator ? l10n.packYourUpload : l10n.packOwned,
                    style: TextStyle(
                      color: pk.isCreator
                          ? KaarbitTheme.tagText
                          : KaarbitTheme.ownedTintText,
                      fontSize: 12,
                      fontWeight: FontWeight.w800,
                    ),
                  ),
                ),
            ],
          ),
        ),
        const SizedBox(height: 18),

        // Primary Actions
        Wrap(
          spacing: 12,
          runSpacing: 10,
          children: <Widget>[
            if (isOwned) ...<Widget>[
              if (needsRedownload)
                Tooltip(
                  message: canRedownload
                      ? (isHosted
                          ? 'Restore & Re-download from KAARBIT Spotlight'
                          : 'Restore & Re-download from Creator')
                      : 'Creator Offline',
                  child: ElevatedButton.icon(
                    key: const Key('pack_detail_redownload_btn'),
                    style: KaarbitTheme.primaryCtaStyle(
                      padding: const EdgeInsets.symmetric(
                        horizontal: 24,
                        vertical: 14,
                      ),
                    ),
                    onPressed: (!canRedownload || isDownloadingFull)
                        ? null
                        : () async {
                            final ok =
                                await widget.appState.restoreAndRedownloadPack(
                              packId: pk.packId,
                              packTitle: pk.title,
                              artist: pk.artist,
                              isVideo: pk.isVideo,
                              sellerId: pk.sellerId,
                              storeId: pk.storeId,
                              fallbackSeederOnline: pk.seederOnline,
                              servingMode: pk.servingMode,
                            );
                            if (!ok && context.mounted) {
                              ScaffoldMessenger.of(context).showSnackBar(
                                SnackBar(
                                  content: Text(
                                    widget.appState.errorMessage ??
                                        'Could not re-download "${pk.title}".',
                                  ),
                                ),
                              );
                            }
                          },
                    icon: const Icon(Icons.cloud_download_rounded, size: 19),
                    label: Text(
                      isDownloadingFull ? 'Re-downloading...' : 'Re-download',
                      style: const TextStyle(fontWeight: FontWeight.w800),
                    ),
                  ),
                )
              else ...<Widget>[
                ElevatedButton.icon(
                  style: ElevatedButton.styleFrom(
                    backgroundColor: KaarbitTheme.ownedGreenDark,
                    foregroundColor: KaarbitTheme.textOnAccent,
                    padding: const EdgeInsets.symmetric(
                      horizontal: 24,
                      vertical: 14,
                    ),
                  ),
                  onPressed: () => widget.appState.playPack(pk, preview: false),
                  icon: const Icon(Icons.play_arrow_rounded, size: 20),
                  label: Text(
                    l10n.packPlayFull,
                    style: const TextStyle(fontWeight: FontWeight.w800),
                  ),
                ),
                OutlinedButton(
                  onPressed: () {
                    widget.appState.openPackInLibrary(pk.packId);
                    Navigator.of(context).pop();
                  },
                  style: OutlinedButton.styleFrom(
                    padding: const EdgeInsets.symmetric(
                      horizontal: 20,
                      vertical: 14,
                    ),
                  ),
                  child: Text(l10n.packOpenInLibrary),
                ),
              ],
            ] else ...<Widget>[
              ElevatedButton.icon(
                onPressed: _buying ? null : () => _buyPack(pk),
                style: KaarbitTheme.primaryCtaStyle(
                  padding: const EdgeInsets.symmetric(
                    horizontal: 24,
                    vertical: 14,
                  ),
                ),
                icon: const Icon(Icons.shopping_bag_rounded, size: 18),
                label: Text(
                  '${l10n.packBuyFull}  ${pk.formattedPrice}',
                  style: const TextStyle(fontWeight: FontWeight.w800),
                ),
              ),
              Builder(
                builder: (context) {
                  final activeDl = widget.appState.activeDownloadForPack(
                    pk.packId,
                    trailerPackId: pk.trailerPackId,
                  );
                  final downloadingPreview =
                      widget.appState.isPreviewDownloadingFor(pk);
                  return OutlinedButton.icon(
                    onPressed: downloadingPreview
                        ? null
                        : () async {
                            await widget.appState.playPack(pk, preview: true);
                            final err = widget.appState.playback.lastError;
                            if (context.mounted &&
                                err != null &&
                                err.isNotEmpty) {
                              ScaffoldMessenger.of(context).showSnackBar(
                                SnackBar(content: Text(err)),
                              );
                            }
                          },
                    style: OutlinedButton.styleFrom(
                      padding: const EdgeInsets.symmetric(
                        horizontal: 20,
                        vertical: 14,
                      ),
                    ),
                    icon: downloadingPreview
                        ? const SizedBox(
                            width: 16,
                            height: 16,
                            child: CircularProgressIndicator(strokeWidth: 2),
                          )
                        : const Icon(Icons.play_circle_outline_rounded, size: 19),
                    label: Text(
                      downloadingPreview
                          ? (activeDl?.formattedInlineLabel(
                                prefix: 'Downloading Preview',
                              ) ??
                              'Downloading Preview...')
                          : (pk.isVideo
                              ? l10n.packWatchTrailer60s
                              : l10n.packPreview30s),
                    ),
                  );
                },
              ),
            ],
          ],
        ),

        // Live Download Progress Indicator for both previews and full packs
        Builder(
          builder: (context) {
            final activeDl = widget.appState.activeDownloadForPack(
              pk.packId,
              trailerPackId: pk.trailerPackId,
            );
            if (activeDl == null || !activeDl.active) {
              return const SizedBox.shrink();
            }
            final isPrev = widget.appState.isPreviewDownloadingFor(pk);
            return Padding(
              padding: const EdgeInsets.only(top: 14),
              child: KaarbitDownloadProgressCard(
                key: const Key('pack_detail_download_progress'),
                progress: activeDl,
                isPreview: isPrev,
              ),
            );
          },
        ),

        // Localized Inline Audio / Cinema Video Player
        ListenableBuilder(
          listenable: widget.appState.playback,
          builder: (context, _) {
            final pb = widget.appState.playback;
            final cur = pb.currentItem;
            if (cur == null ||
                pb.isInlineDismissed ||
                !pb.isCurrentPack(pk.packId, trailerPackId: pk.trailerPackId)) {
              return const SizedBox.shrink();
            }
            return Padding(
              padding: const EdgeInsets.only(top: 18),
              child: cur.isVideo
                  ? ConstrainedBox(
                      constraints: const BoxConstraints(maxHeight: 380),
                      child: KaarbitCinemaVideoPlayer(
                        key: const Key('pack_detail_inline_video_player'),
                        controller: pb,
                        surfaceId: 'pack_detail_${pk.packId}',
                      ),
                    )
                  : KaarbitInlineAudioPlayer(
                      key: const Key('pack_detail_inline_audio_player'),
                      controller: pb,
                      surfaceId: 'pack_detail_${pk.packId}',
                    ),
            );
          },
        ),

        if (creatorNotes.isNotEmpty) ...<Widget>[
          const SizedBox(height: 24),
          Text(l10n.packCreatorNotesTitle, style: KaarbitTheme.editorialKicker()),
          const SizedBox(height: 8),
          Container(
            padding: const EdgeInsets.all(14),
            decoration: BoxDecoration(
              color: KaarbitTheme.surface,
              borderRadius: BorderRadius.circular(12),
              border: Border.all(color: KaarbitTheme.hairlineSoft),
            ),
            child: Text(
              creatorNotes,
              style: const TextStyle(
                color: KaarbitTheme.textMuted,
                fontSize: 13.5,
                height: 1.5,
              ),
            ),
          ),
        ],

        const SizedBox(height: 28),
        Text(
          l10n.packTracklistTitle,
          style: KaarbitTheme.editorialSection(fontSize: 18),
        ),
        const SizedBox(height: 10),
        ListenableBuilder(
          listenable: widget.appState.playback,
          builder: (context, _) => Container(
            decoration: BoxDecoration(
              color: KaarbitTheme.surface,
              borderRadius: BorderRadius.circular(14),
              border: Border.all(color: KaarbitTheme.hairline),
            ),
            child: Column(
              children: List<Widget>.generate(trackCount, (i) {
              final trackTitle = i < widget.appState.localTracks.length &&
                      localTracks.isNotEmpty &&
                      i < localTracks.length
                  ? widget.appState.localTracks
                      .where((t) => t.packId == pk.packId)
                      .elementAt(i)
                      .displayName
                  : (i < pk.trackNames.length
                      ? pk.trackNames[i]
                      : (i == 0 && pk.fileName.isNotEmpty
                          ? pk.fileName
                          : 'Track ${i + 1}'));
              final matchingLocal = widget.appState.localTracks
                  .where((t) => t.packId == pk.packId)
                  .toList(growable: false);
              final pb = widget.appState.playback;
              final curItem = pb.currentItem;
              final isRowActive = i < matchingLocal.length
                  ? curItem?.mediaUrl == matchingLocal[i].fullPath
                  : (i == 0 &&
                      curItem != null &&
                      pb.isCurrentPack(
                        pk.packId,
                        trailerPackId: pk.trailerPackId,
                      ));
              final isRowPlaying = isRowActive && pb.isPlaying;

              return Container(
                key: Key('pack_detail_track_row_$i'),
                padding:
                    const EdgeInsets.symmetric(horizontal: 14, vertical: 10),
                decoration: BoxDecoration(
                  color: isRowActive
                      ? KaarbitTheme.textPrimary.withValues(alpha: 0.10)
                      : Colors.transparent,
                  border: Border(
                    left: BorderSide(
                      color: isRowActive
                          ? KaarbitTheme.textPrimary
                          : Colors.transparent,
                      width: 3,
                    ),
                    bottom: i < trackCount - 1
                        ? const BorderSide(color: KaarbitTheme.hairlineSoft)
                        : BorderSide.none,
                  ),
                ),
                child: Row(
                  children: <Widget>[
                    SizedBox(
                      width: 32,
                      child: isRowActive
                          ? KaarbitEqualizerBars(
                              active: isRowPlaying,
                              size: 14,
                              color: KaarbitTheme.textPrimary,
                            )
                          : Text(
                              '${i + 1}'.padLeft(2, '0'),
                              style: KaarbitTheme.tabularMetric(
                                fontSize: 12.5,
                                fontWeight: FontWeight.w700,
                                color: KaarbitTheme.textMuted,
                              ),
                            ),
                    ),
                    Expanded(
                      child: Text(
                        trackTitle,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          color: KaarbitTheme.textPrimary,
                          fontSize: 13.5,
                          fontWeight:
                              isRowActive ? FontWeight.w800 : FontWeight.w600,
                        ),
                      ),
                    ),
                    const SizedBox(width: 8),
                    if (isRowActive)
                      IconButton(
                        key: Key('pack_detail_track_toggle_$i'),
                        padding: EdgeInsets.zero,
                        constraints: const BoxConstraints(
                          minWidth: 32,
                          minHeight: 32,
                        ),
                        tooltip: isRowPlaying ? 'Pause' : 'Play',
                        onPressed: pb.togglePlayPause,
                        icon: Icon(
                          isRowPlaying
                              ? Icons.pause_rounded
                              : Icons.play_arrow_rounded,
                          size: 18,
                          color: KaarbitTheme.textPrimary,
                        ),
                      )
                    else if (pk.hasAccess && i < matchingLocal.length)
                      TextButton.icon(
                        onPressed: () => widget.appState.playLocalTracks(
                          matchingLocal,
                          startIndex: i,
                        ),
                        icon: const Icon(Icons.play_arrow_rounded, size: 16),
                        label: Text(l10n.packPlay),
                      )
                    else if (pk.trailerPackId.isNotEmpty)
                      TextButton(
                        onPressed: () =>
                            widget.appState.playPack(pk, preview: true),
                        child: Text(pk.isVideo ? '2m' : '30s'),
                      )
                    else
                      Text(
                        l10n.packLocked,
                        style: const TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 12,
                        ),
                      ),
                  ],
                ),
              );
            }),
          ),
        ),
        ),
      ],
    );
  }
}
