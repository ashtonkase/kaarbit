import 'dart:math' as math;

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../models/pack_item.dart';
import '../models/series_item.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import 'cover_artwork.dart';
import 'kaarbit_cinema_video_player.dart';
import 'kaarbit_inline_audio_player.dart';
import 'kaarbit_motion.dart';

/// Slide-over Detail Drawer mirroring `render_detail_drawer` in `ui_shell.cpp`.
class DetailInspectorDrawer extends StatelessWidget {
  const DetailInspectorDrawer({super.key, required this.appState});

  final AppState appState;

  @override
  Widget build(BuildContext context) {
    final pack = appState.inspectedPack;
    final series = appState.inspectedSeries;
    if (pack == null && series == null) {
      return const SizedBox.shrink();
    }

    return Stack(
      children: <Widget>[
        Positioned.fill(
          child: GestureDetector(
            onTap: appState.closeInspector,
            child: Container(color: Colors.black54),
          ),
        ),
        Align(
          alignment: Alignment.centerRight,
          child: LayoutBuilder(
            builder: (context, constraints) => SafeArea(
              top: false,
              child: Container(
                width: math.min(400.0, constraints.maxWidth),
                height: double.infinity,
            decoration: const BoxDecoration(
              color: KaarbitTheme.surface,
              border: Border(left: BorderSide(color: KaarbitTheme.border)),
            ),
            padding: const EdgeInsets.all(16),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: <Widget>[
                Row(
                  children: <Widget>[
                    Expanded(
                      child: Text(
                        series != null ? 'Series Details' : 'Pack Details',
                        style: const TextStyle(
                          fontSize: 18,
                          fontWeight: FontWeight.w800,
                        ),
                      ),
                    ),
                    OutlinedButton(
                      onPressed: appState.closeInspector,
                      style: OutlinedButton.styleFrom(
                        padding: const EdgeInsets.symmetric(
                          horizontal: 12,
                          vertical: 6,
                        ),
                      ),
                      child: const Text('Close'),
                    ),
                  ],
                ),
                const Divider(height: 20),
                Expanded(
                  child: SingleChildScrollView(
                    child: series != null
                        ? _buildSeriesContent(context, series)
                        : _buildPackContent(context, pack!),
                  ),
                ),
              ],
            ),
          ),
            ),
          ),
        ),
      ],
    );
  }

  Widget _buildSeriesContent(BuildContext context, SeriesItem s) {
    final shareUrl = appState.api.seriesShareUrl(s.id);
    final episodes = appState.discoverPacks
        .where((p) => !p.isTrailer && p.seriesId == s.id)
        .toList(growable: false);

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        CoverArtwork(
          coverUrl: s.coverUrl,
          aspectRatio: 16 / 10,
          borderRadius: 12,
          isVideo: s.isVideo,
        ),
        const SizedBox(height: 12),
        Text(
          'SERIES  |  ${s.mediaType}',
          style: const TextStyle(
            color: KaarbitTheme.accentHover,
            fontSize: 11,
            fontWeight: FontWeight.w700,
          ),
        ),
        const SizedBox(height: 4),
        Text(
          s.title,
          style: const TextStyle(fontSize: 20, fontWeight: FontWeight.w800),
        ),
        if (s.description.isNotEmpty) ...<Widget>[
          const SizedBox(height: 6),
          Text(
            s.description,
            style: const TextStyle(color: KaarbitTheme.textMuted, fontSize: 13),
          ),
        ],
        const SizedBox(height: 8),
        Text(
          '${s.episodeCount} episode${s.episodeCount == 1 ? '' : 's'}  •  '
          '${s.followerCount} follower${s.followerCount == 1 ? '' : 's'}',
          style: const TextStyle(color: KaarbitTheme.textMuted, fontSize: 12),
        ),
        const SizedBox(height: 14),
        ElevatedButton(
          onPressed: () => appState.toggleSeriesFollow(s),
          style: ElevatedButton.styleFrom(
            backgroundColor:
                s.isFollowing ? KaarbitTheme.card : KaarbitTheme.accent,
          ),
          child: Text(s.isFollowing ? 'Following Series' : 'Follow Series'),
        ),
        const SizedBox(height: 8),
        OutlinedButton.icon(
          onPressed: () {
            Clipboard.setData(ClipboardData(text: shareUrl));
            ScaffoldMessenger.of(context).showSnackBar(
              SnackBar(content: Text('Share URL copied: $shareUrl')),
            );
          },
          icon: const Icon(Icons.share_rounded, size: 16),
          label: const Text('Copy Share URL'),
        ),
        const Divider(height: 24),
        const Text(
          'EPISODES IN THIS SERIES',
          style: TextStyle(
            color: KaarbitTheme.textMuted,
            fontSize: 11,
            fontWeight: FontWeight.w700,
          ),
        ),
        const SizedBox(height: 8),
        if (episodes.isEmpty)
          const Text(
            'No online episodes right now.',
            style: TextStyle(color: KaarbitTheme.textMuted, fontSize: 13),
          )
        else
          ...episodes.map((ep) {
            final lbl = ep.episodeNumber > 0
                ? 'Ep ${ep.episodeNumber}: ${ep.title}'
                : ep.title;
            return ListTile(
              dense: true,
              contentPadding: EdgeInsets.zero,
              title: Text(lbl, maxLines: 1, overflow: TextOverflow.ellipsis),
              trailing: const Icon(Icons.chevron_right_rounded, size: 18),
              onTap: () => appState.inspectPack(ep),
            );
          }),
      ],
    );
  }

  Widget _buildPackContent(BuildContext context, PackItem pk) {
    final shareUrl = appState.api.packShareUrl(pk.packId);
    final localTracks = appState.localTracks
        .where((t) => t.packId == pk.packId)
        .toList(growable: false);
    final isOwned = appState.isPackOwned(
      pk.packId,
      fallbackOwned: pk.isOwned,
      fallbackCreator: pk.isCreator,
    );
    final needsRedownload = appState.needsRedownload(
      pk.packId,
      isOwned: isOwned,
      isCreator: pk.isCreator,
      isArchived: pk.isArchived,
    );
    final canRedownload = appState.canRedownloadPack(
      pk.packId,
      sellerId: pk.sellerId,
      storeId: pk.storeId,
      fallbackSeederOnline: pk.seederOnline,
      servingMode: pk.servingMode,
    );
    final trackCount = localTracks.isNotEmpty
        ? localTracks.length
        : (pk.trackNames.isNotEmpty
            ? pk.trackNames.length
            : (pk.fileCount > 0 ? pk.fileCount : 1));

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        CoverArtwork(
          coverArtB64: pk.coverArtB64,
          coverUrl: pk.coverUrl,
          aspectRatio: 16 / 10,
          borderRadius: 12,
          isVideo: pk.isVideo,
        ),
        const SizedBox(height: 12),
        Text(
          pk.seriesTitle.isNotEmpty
              ? '${pk.seriesTitle}  •  Ep ${pk.episodeNumber > 0 ? pk.episodeNumber : 1}'
              : '${pk.mediaType}  •  ${pk.fileCount} ${pk.fileCount == 1 ? 'FILE' : 'TRACKS'}',
          style: const TextStyle(
            color: KaarbitTheme.accentHover,
            fontSize: 11,
            fontWeight: FontWeight.w700,
          ),
        ),
        const SizedBox(height: 4),
        Text(
          pk.title,
          style: const TextStyle(fontSize: 20, fontWeight: FontWeight.w800),
        ),
        const SizedBox(height: 2),
        Text(
          pk.artist.isNotEmpty ? pk.artist : pk.storeName,
          style: const TextStyle(color: KaarbitTheme.textMuted, fontSize: 13),
        ),
        const SizedBox(height: 8),
        Wrap(
          spacing: 8,
          runSpacing: 6,
          children: <Widget>[
            _MiniPill(
              label: pk.reputationTag.isEmpty ? 'New Seller' : pk.reputationTag,
              color: pk.reputationTag == 'Trusted'
                  ? KaarbitTheme.ownedGreen
                  : KaarbitTheme.accentHover,
            ),
            if (pk.hasAccess)
              _MiniPill(
                label: pk.isCreator ? 'Your Upload' : 'Owned',
                color: pk.isCreator
                    ? KaarbitTheme.creatorCyan
                    : KaarbitTheme.ownedGreen,
              ),
          ],
        ),
        const SizedBox(height: 14),
        ListenableBuilder(
          listenable: appState.playback,
          builder: (context, _) {
            final pb = appState.playback;
            final cur = pb.currentItem;
            if (cur == null ||
                pb.isInlineDismissed ||
                !pb.isCurrentPack(pk.packId, trailerPackId: pk.trailerPackId)) {
              return const SizedBox.shrink();
            }
            return Padding(
              padding: const EdgeInsets.only(bottom: 14),
              child: cur.isVideo
                  ? KaarbitCinemaVideoPlayer(
                      key: const Key('drawer_inline_video_player'),
                      controller: pb,
                      surfaceId: 'drawer_${pk.packId}',
                    )
                  : KaarbitInlineAudioPlayer(
                      key: const Key('drawer_inline_audio_player'),
                      controller: pb,
                      surfaceId: 'drawer_${pk.packId}',
                    ),
            );
          },
        ),
        if (isOwned) ...<Widget>[
          if (needsRedownload)
            Tooltip(
              message: canRedownload
                  ? 'Restore & Re-download'
                  : 'Creator Offline',
              child: ElevatedButton.icon(
                key: const Key('drawer_redownload_btn'),
                style: KaarbitTheme.primaryCtaStyle(),
                onPressed: canRedownload
                    ? () => appState.restoreAndRedownloadPack(
                          packId: pk.packId,
                          packTitle: pk.title,
                          artist: pk.artist,
                          isVideo: pk.isVideo,
                          sellerId: pk.sellerId,
                          storeId: pk.storeId,
                          fallbackSeederOnline: pk.seederOnline,
                          servingMode: pk.servingMode,
                        )
                    : null,
                icon: const Icon(Icons.cloud_download_rounded, size: 18),
                label: const Text('Re-download'),
              ),
            )
          else ...<Widget>[
            ElevatedButton.icon(
              style: ElevatedButton.styleFrom(
                backgroundColor: KaarbitTheme.ownedGreenDark,
                foregroundColor: KaarbitTheme.textOnAccent,
              ),
              onPressed: () => appState.playPack(pk, preview: false),
              icon: const Icon(Icons.play_arrow_rounded),
              label: const Text('Play Full Pack'),
            ),
            const SizedBox(height: 8),
            OutlinedButton(
              onPressed: () => appState.openPackInLibrary(pk.packId),
              child: const Text('Open in Library'),
            ),
          ],
        ] else ...<Widget>[
          ElevatedButton(
            onPressed: () async {
              try {
                await appState.buyPack(pk);
                if (context.mounted) {
                  ScaffoldMessenger.of(context).showSnackBar(
                    SnackBar(content: Text('Purchased "${pk.title}"!')),
                  );
                }
              } catch (e) {
                if (context.mounted) {
                  ScaffoldMessenger.of(context).showSnackBar(
                    SnackBar(content: Text(e.toString())),
                  );
                }
              }
            },
            child: Text('Buy Full Pack  ${pk.formattedPrice}'),
          ),
          if (pk.trailerPackId.isNotEmpty) ...<Widget>[
            const SizedBox(height: 8),
            OutlinedButton.icon(
              onPressed: () => appState.playPack(pk, preview: true),
              icon: const Icon(Icons.play_circle_outline_rounded, size: 18),
              label: Text(pk.isVideo ? 'Watch Preview (2m)' : 'Preview (30s)'),
            ),
          ],
        ],
        const SizedBox(height: 8),
        OutlinedButton.icon(
          onPressed: () {
            Clipboard.setData(ClipboardData(text: shareUrl));
            ScaffoldMessenger.of(context).showSnackBar(
              SnackBar(content: Text('Share URL copied: $shareUrl')),
            );
          },
          icon: const Icon(Icons.share_rounded, size: 16),
          label: const Text('Copy Share URL'),
        ),
        const Divider(height: 24),
        const Text(
          'TRACKLIST',
          style: TextStyle(
            color: KaarbitTheme.textMuted,
            fontSize: 11,
            fontWeight: FontWeight.w700,
          ),
        ),
        const SizedBox(height: 8),
        for (var i = 0; i < trackCount; i++)
          Builder(
            builder: (context) {
              final pb = appState.playback;
              final cur = pb.currentItem;
              final isRowActive = i < localTracks.length
                  ? cur?.mediaUrl == localTracks[i].fullPath
                  : (i == 0 &&
                      cur != null &&
                      pb.isCurrentPack(
                        pk.packId,
                        trailerPackId: pk.trailerPackId,
                      ));
              final isRowPlaying = isRowActive && pb.isPlaying;
              return Container(
                padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 4),
                decoration: BoxDecoration(
                  color: isRowActive
                      ? KaarbitTheme.textPrimary.withValues(alpha: 0.10)
                      : Colors.transparent,
                  borderRadius: BorderRadius.circular(6),
                ),
                child: Row(
                  children: <Widget>[
                    SizedBox(
                      width: 26,
                      child: isRowActive
                          ? KaarbitEqualizerBars(
                              active: isRowPlaying,
                              size: 13,
                              color: KaarbitTheme.textPrimary,
                            )
                          : Text(
                              '${i + 1}'.padLeft(2, '0'),
                              style: const TextStyle(
                                color: KaarbitTheme.textMuted,
                                fontSize: 12,
                              ),
                            ),
                    ),
                    Expanded(
                      child: Text(
                        i < localTracks.length
                            ? localTracks[i].displayName
                            : (i < pk.trackNames.length
                                ? pk.trackNames[i]
                                : (i == 0 && pk.fileName.isNotEmpty
                                    ? pk.fileName
                                    : 'Track ${i + 1}')),
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          fontSize: 13,
                          color: KaarbitTheme.textPrimary,
                          fontWeight:
                              isRowActive ? FontWeight.w700 : FontWeight.w400,
                        ),
                      ),
                    ),
                    const SizedBox(width: 8),
                    if (isRowActive)
                      IconButton(
                        padding: EdgeInsets.zero,
                        constraints: const BoxConstraints(
                          minWidth: 28,
                          minHeight: 28,
                        ),
                        onPressed: pb.togglePlayPause,
                        icon: Icon(
                          isRowPlaying
                              ? Icons.pause_rounded
                              : Icons.play_arrow_rounded,
                          size: 16,
                          color: KaarbitTheme.textPrimary,
                        ),
                      )
                    else if (i < localTracks.length)
                      TextButton(
                        onPressed: () => appState.playLocalTracks(
                          localTracks,
                          startIndex: i,
                        ),
                        child: const Text('Play', style: TextStyle(fontSize: 12)),
                      )
                    else if (pk.trailerPackId.isNotEmpty)
                      TextButton(
                        onPressed: () => appState.playPack(pk, preview: true),
                        child: Text(
                          pk.isVideo ? '2m' : '30s',
                          style: const TextStyle(fontSize: 12),
                        ),
                      )
                    else
                      const Text(
                        'Locked',
                        style: TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 11,
                        ),
                      ),
                  ],
                ),
              );
            },
          ),
      ],
    );
  }
}

class _MiniPill extends StatelessWidget {
  const _MiniPill({required this.label, required this.color});

  final String label;
  final Color color;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 9, vertical: 3),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.16),
        borderRadius: BorderRadius.circular(999),
        border: Border.all(color: color.withValues(alpha: 0.65)),
      ),
      child: Text(
        label,
        style: TextStyle(
          color: color,
          fontSize: 11,
          fontWeight: FontWeight.w700,
        ),
      ),
    );
  }
}
