import 'package:material_ui/material_ui.dart';

import '../models/ledger_models.dart';
import '../models/library_item.dart';
import '../models/local_media_track.dart';
import '../models/node_models.dart';
import '../services/local_media_scanner.dart';
import '../services/playback_controller.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import '../widgets/action_modals.dart';
import '../widgets/cover_artwork.dart';
import '../widgets/download_progress_indicator.dart';
import '../widgets/kaarbit_cinema_video_player.dart';
import '../widgets/kaarbit_inline_audio_player.dart';
import '../widgets/netflix_rails.dart';

/// Netflix Cinema Mode for My Library:
/// - Compact header bar: Active / Deleted / Trash, search, Open Downloads, Scan
/// - Widescreen Cinematic Hero with full-bleed dark-vignetted artwork,
///   monumental Paula Scher `MY LIBRARY` + selected album title, `PLAY` & `TRACKLIST`
/// - Horizontal Scrollable Netflix Rails: `CONTINUE PLAYING`, `OWNED ALBUMS & PACKS`, `RECENTLY ADDED`
class LibraryScreen extends StatefulWidget {
  const LibraryScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<LibraryScreen> createState() => _LibraryScreenState();
}

class _LibraryScreenState extends State<LibraryScreen> {
  late final TextEditingController _searchCtrl;
  String? _feedback;
  bool _feedbackIsError = false;

  @override
  void initState() {
    super.initState();
    _searchCtrl = TextEditingController(
      text: widget.appState.librarySearchQuery,
    );
  }

  @override
  void dispose() {
    _searchCtrl.dispose();
    super.dispose();
  }

  String _shortUuid(String id) =>
      id.length <= 10 ? id : '${id.substring(0, 8)}...';

  String _lookupCoverB64(AppState state, String packId) {
    for (final mp in state.mountedPacks) {
      if (mp.packId == packId && mp.coverArtB64.isNotEmpty) {
        return mp.coverArtB64;
      }
    }
    for (final pk in state.discoverPacks) {
      if (pk.packId == packId && pk.coverArtB64.isNotEmpty) {
        return pk.coverArtB64;
      }
    }
    return '';
  }

  List<_AlbumGroup> _buildAlbumGroups(
    AppState state,
    List<LocalMediaTrack> localTracks,
  ) {
    final groups = <String, _AlbumGroup>{};
    for (final item in state.activeLibrary) {
      groups[item.packId] = _AlbumGroup(
        packId: item.packId,
        title: item.packTitle.isNotEmpty
            ? item.packTitle
            : 'Pack ${_shortUuid(item.packId)}',
        artist: item.artist,
        isCreator: item.isCreator || item.source == 'creator',
        hasVideo: item.isVideo,
        coverArtB64: _lookupCoverB64(state, item.packId),
        cloudItem: item,
        tracks: <LocalMediaTrack>[],
      );
    }
    for (final tr in localTracks) {
      final g = groups.putIfAbsent(
        tr.packId,
        () => _AlbumGroup(
          packId: tr.packId,
          title: tr.packTitle.isNotEmpty
              ? tr.packTitle
              : 'Pack ${_shortUuid(tr.packId)}',
          artist: tr.artist,
          isCreator: state.mountedPacks.any((m) => m.packId == tr.packId),
          hasVideo: tr.isVideo,
          coverArtB64: _lookupCoverB64(state, tr.packId),
          tracks: <LocalMediaTrack>[],
        ),
      );
      if (tr.isVideo) g.hasVideo = true;
      g.tracks.add(tr);
    }

    final q = state.librarySearchQuery.trim().toLowerCase();
    final list = groups.values.where((g) {
      if (q.isEmpty) return true;
      if (g.title.toLowerCase().contains(q) ||
          g.artist.toLowerCase().contains(q) ||
          g.packId.toLowerCase().contains(q)) {
        return true;
      }
      return g.tracks.any(
        (tr) =>
            tr.fileName.toLowerCase().contains(q) ||
            tr.relativePath.toLowerCase().contains(q),
      );
    }).toList(growable: false);
    return list;
  }

  Future<void> _playGroup(AppState state, _AlbumGroup grp) async {
    state.setSelectedLibraryPackId(grp.packId);
    if (grp.tracks.isNotEmpty) {
      await state.playLocalTracks(grp.tracks);
      return;
    }
    if (grp.cloudItem != null) {
      try {
        await state.playLibraryItem(grp.cloudItem!);
      } catch (e) {
        if (mounted) {
          setState(() {
            _feedbackIsError = true;
            _feedback = e.toString();
          });
        }
      }
    }
  }

  void _openTracklistSheet(
    BuildContext context,
    AppState state,
    _AlbumGroup group,
  ) {
    showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      backgroundColor: KaarbitTheme.surface,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(18)),
        side: BorderSide(color: KaarbitTheme.border),
      ),
      builder: (ctx) {
        return ListenableBuilder(
          listenable: state,
          builder: (context, _) {
            final allGroups = _buildAlbumGroups(state, state.localTracks);
            final liveGroup = allGroups.firstWhere(
              (g) => g.packId == group.packId,
              orElse: () => group,
            );
            BuyerInvoiceEntry? matchedInvoice;
            for (final inv in state.buyerInvoices.invoices) {
              if (inv.packId == liveGroup.packId &&
                  inv.eventType == 'PACK_PURCHASE') {
                matchedInvoice = inv;
                break;
              }
            }
            final tracks = liveGroup.tracks;
            final isMountedPack = state.isPackMounted(liveGroup.packId);
            return DraggableScrollableSheet(
              expand: false,
              initialChildSize: 0.65,
              minChildSize: 0.4,
              maxChildSize: 0.9,
              builder: (_, scrollCtrl) {
                return SafeArea(
                  top: false,
                  child: Material(
                    key: const Key('library_tracklist_sheet'),
                    color: KaarbitTheme.surface,
                    child: Padding(
                      padding: const EdgeInsets.fromLTRB(20, 14, 20, 20),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: <Widget>[
                        Center(
                          child: Container(
                            width: 42,
                            height: 4,
                            decoration: BoxDecoration(
                              color:
                                  KaarbitTheme.textMuted.withValues(alpha: 0.4),
                              borderRadius: BorderRadius.circular(999),
                            ),
                          ),
                        ),
                        const SizedBox(height: 14),
                        Row(
                          crossAxisAlignment: CrossAxisAlignment.center,
                          children: <Widget>[
                            Expanded(
                              child: Text(
                                liveGroup.title.toUpperCase(),
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                                style: KaarbitTheme.editorialSection(
                                  fontSize: 22,
                                  color: KaarbitTheme.textPrimary,
                                ),
                              ),
                            ),
                            const SizedBox(width: 8),
                            Container(
                              padding: const EdgeInsets.symmetric(
                                horizontal: 8,
                                vertical: 3,
                              ),
                              decoration: BoxDecoration(
                                color: liveGroup.isCreator
                                    ? KaarbitTheme.tagBg
                                    : KaarbitTheme.ownedTintBg,
                                borderRadius: BorderRadius.circular(999),
                                border: Border.all(
                                  color: liveGroup.isCreator
                                      ? KaarbitTheme.tagText.withValues(alpha: 0.5)
                                      : KaarbitTheme.ownedGreen,
                                ),
                              ),
                              child: Text(
                                liveGroup.isCreator ? 'Your Upload' : 'Owned',
                                style: TextStyle(
                                  color: liveGroup.isCreator
                                      ? KaarbitTheme.tagText
                                      : KaarbitTheme.ownedTintText,
                                  fontSize: 11,
                                  fontWeight: FontWeight.w700,
                                ),
                              ),
                            ),
                            const SizedBox(width: 4),
                            IconButton(
                              tooltip: 'Close',
                              onPressed: () => Navigator.of(ctx).pop(),
                              icon: const Icon(
                                Icons.close_rounded,
                                color: KaarbitTheme.textMuted,
                              ),
                            ),
                          ],
                        ),
                        const SizedBox(height: 10),
                        Wrap(
                          spacing: 8,
                          runSpacing: 8,
                          crossAxisAlignment: WrapCrossAlignment.center,
                          children: <Widget>[
                            if (tracks.isNotEmpty)
                              ElevatedButton.icon(
                                onPressed: () {
                                  state.playLocalTracks(tracks);
                                  Navigator.of(ctx).pop();
                                },
                                icon:
                                    const Icon(Icons.play_arrow_rounded, size: 17),
                                label: const Text('PLAY ALL'),
                              )
                            else if (liveGroup.cloudItem != null)
                              ElevatedButton.icon(
                                key: const Key('library_redownload_btn'),
                                onPressed: state.pullProgress.active
                                    ? null
                                    : () => _playGroup(state, liveGroup),
                                icon: const Icon(
                                  Icons.cloud_download_rounded,
                                  size: 17,
                                ),
                                label: const Text('RE-DOWNLOAD'),
                              ),
                            if (isMountedPack)
                              Tooltip(
                                message: AppState.mountedDeleteGuardTooltip,
                                child: Container(
                                  key: Key(
                                    'library_mounted_pill_${liveGroup.packId}',
                                  ),
                                  padding: const EdgeInsets.symmetric(
                                    horizontal: 10,
                                    vertical: 6,
                                  ),
                                  decoration: BoxDecoration(
                                    color: KaarbitTheme.tagBg,
                                    borderRadius: BorderRadius.circular(999),
                                    border: Border.all(
                                      color: KaarbitTheme.tagText
                                          .withValues(alpha: 0.55),
                                    ),
                                  ),
                                  child: const Row(
                                    mainAxisSize: MainAxisSize.min,
                                    children: <Widget>[
                                      Icon(
                                        Icons.lock_outline_rounded,
                                        size: 13,
                                        color: KaarbitTheme.tagText,
                                      ),
                                      SizedBox(width: 5),
                                      Text(
                                        'MOUNTED',
                                        style: TextStyle(
                                          color: KaarbitTheme.tagText,
                                          fontSize: 11,
                                          fontWeight: FontWeight.w800,
                                          letterSpacing: 0.6,
                                        ),
                                      ),
                                    ],
                                  ),
                                ),
                              )
                            else
                              OutlinedButton(
                                key: Key('library_delete_btn_${liveGroup.packId}'),
                                onPressed: () {
                                  Navigator.of(ctx).pop();
                                  showLibraryDeleteModal(
                                    context: context,
                                    appState: state,
                                    packId: liveGroup.packId,
                                    packTitle: liveGroup.title,
                                    isCreator: liveGroup.isCreator,
                                    artist: liveGroup.artist,
                                    isVideo: liveGroup.hasVideo,
                                  );
                                },
                                child: const Text('Delete'),
                              ),
                            if (matchedInvoice != null) ...<Widget>[
                              OutlinedButton(
                                onPressed: () => showRateSellerModal(
                                  context: context,
                                  appState: state,
                                  receiptId: matchedInvoice!.receiptId,
                                  packTitle: liveGroup.title,
                                ),
                                child: const Text('Rate Seller'),
                              ),
                              OutlinedButton(
                                onPressed: () => showReportAbuseModal(
                                  context: context,
                                  appState: state,
                                  targetUserId: matchedInvoice!.sellerId,
                                  packId: matchedInvoice.packId,
                                  receiptId: matchedInvoice.receiptId,
                                  packTitle: liveGroup.title,
                                ),
                                child: const Text('Report'),
                              ),
                            ],
                          ],
                        ),
                        const SizedBox(height: 12),
                        const Divider(height: 1),
                        Expanded(
                          child: tracks.isEmpty
                              ? const Center(
                                  child: Text(
                                    'Cloud ownership verified. Download files from an online seeder to play locally.',
                                    textAlign: TextAlign.center,
                                    style:
                                        TextStyle(color: KaarbitTheme.textMuted),
                                  ),
                                )
                              : ListView.separated(
                                  controller: scrollCtrl,
                                  itemCount: tracks.length,
                                  separatorBuilder: (_, _) =>
                                      const Divider(height: 1),
                                  itemBuilder: (context, idx) {
                                    final tr = tracks[idx];
                                    final isActive =
                                        state.playback.currentItem?.mediaUrl ==
                                            tr.fullPath;
                                    final isRowPlaying =
                                        isActive && state.playback.isPlaying;
                                    return Container(
                                      decoration: BoxDecoration(
                                        color: isActive
                                            ? KaarbitTheme.accent
                                                .withValues(alpha: 0.14)
                                            : Colors.transparent,
                                        border: Border(
                                          left: BorderSide(
                                            color: isActive
                                                ? KaarbitTheme.accent
                                                : Colors.transparent,
                                            width: 3,
                                          ),
                                        ),
                                      ),
                                      child: ListTile(
                                        dense: true,
                                        selected: isActive,
                                        leading: isActive
                                            ? KaarbitEqualizerBars(
                                                active: isRowPlaying,
                                                size: 14,
                                                color: KaarbitTheme.textPrimary,
                                              )
                                            : Text(
                                                '${idx + 1}'.padLeft(2, '0'),
                                                style: KaarbitTheme.tabularMetric(
                                                  fontSize: 12.5,
                                                  color: KaarbitTheme.textMuted,
                                                ),
                                              ),
                                        title: Text(
                                          tr.displayName,
                                          maxLines: 1,
                                          overflow: TextOverflow.ellipsis,
                                          style: TextStyle(
                                            color: KaarbitTheme.textPrimary,
                                            fontWeight: isActive
                                                ? FontWeight.w800
                                                : FontWeight.w500,
                                          ),
                                        ),
                                        subtitle: Text(
                                          '${tr.artist.isNotEmpty ? '${tr.artist} • ' : ''}${LocalMediaScanner.formatBytesHuman(tr.sizeBytes)}',
                                          maxLines: 1,
                                          overflow: TextOverflow.ellipsis,
                                          style: const TextStyle(
                                            color: KaarbitTheme.textMuted,
                                            fontSize: 11,
                                          ),
                                        ),
                                        trailing: IconButton(
                                          icon: Icon(
                                            isRowPlaying
                                                ? Icons.pause_rounded
                                                : Icons.play_arrow_rounded,
                                            color: KaarbitTheme.textPrimary,
                                          ),
                                          onPressed: isActive
                                              ? state.playback.togglePlayPause
                                              : () => state.playLocalTracks(
                                                    tracks,
                                                    startIndex: idx,
                                                  ),
                                        ),
                                        onTap: isActive
                                            ? state.playback.togglePlayPause
                                            : () => state.playLocalTracks(
                                                  tracks,
                                                  startIndex: idx,
                                                ),
                                      ),
                                    );
                                  },
                                ),
                        ),
                      ],
                    ),
                  ),
                  ),
                );
              },
            );
          },
        );
      },
    );
  }

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    final showArchived = state.libraryShowArchived;
    final archivedItems = state.archivedLibrary;
    final localTracks = state.localTracks;

    return LayoutBuilder(
      builder: (context, constraints) {
        final isNarrow = constraints.maxWidth < 600;
        final hPad = isNarrow ? 14.0 : 24.0;
        return Padding(
          padding: EdgeInsets.fromLTRB(hPad, isNarrow ? 12 : 18, hPad, 18),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              // Compact Header Bar
              Wrap(
                spacing: 10,
                runSpacing: 8,
                crossAxisAlignment: WrapCrossAlignment.center,
                children: <Widget>[
                  ChoiceChip(
                    label: Text(
                      'Active (${state.liveLibraryCount})',
                      style: TextStyle(
                        fontSize: 12,
                        fontWeight:
                            !showArchived ? FontWeight.w800 : FontWeight.w600,
                        color: !showArchived
                            ? KaarbitTheme.textOnAccent
                            : KaarbitTheme.textMuted,
                      ),
                    ),
                    selected: !showArchived,
                    showCheckmark: false,
                    backgroundColor: KaarbitTheme.chipUnselected,
                    selectedColor: KaarbitTheme.chipSelected,
                    side: BorderSide.none,
                    onSelected: (_) => state.setLibraryShowArchived(false),
                  ),
                  ChoiceChip(
                    label: Text(
                      'Deleted / Trash (${archivedItems.length})',
                      style: TextStyle(
                        fontSize: 12,
                        fontWeight:
                            showArchived ? FontWeight.w800 : FontWeight.w600,
                        color: showArchived
                            ? KaarbitTheme.textOnAccent
                            : KaarbitTheme.textMuted,
                      ),
                    ),
                    selected: showArchived,
                    showCheckmark: false,
                    backgroundColor: KaarbitTheme.chipUnselected,
                    selectedColor: KaarbitTheme.chipSelected,
                    side: BorderSide.none,
                    onSelected: (_) => state.setLibraryShowArchived(true),
                  ),
                  SizedBox(
                    width: isNarrow ? double.infinity : 240,
                    height: 36,
                    child: TextField(
                  controller: _searchCtrl,
                  onChanged: state.setLibrarySearchQuery,
                  decoration: const InputDecoration(
                    hintText: 'Filter tracks or albums...',
                    prefixIcon: Icon(Icons.search_rounded, size: 16),
                    contentPadding: EdgeInsets.symmetric(horizontal: 10),
                  ),
                ),
              ),
              OutlinedButton.icon(
                onPressed: () async {
                  final ok = await state.openDownloadsFolder();
                  if (!ok && mounted) {
                    setState(() {
                      _feedbackIsError = true;
                      _feedback =
                          'Could not open downloads folder: ${state.downloadsDir}';
                    });
                  }
                },
                icon: const Icon(Icons.folder_open_rounded, size: 16),
                label: const Text('Open Downloads'),
              ),
              OutlinedButton.icon(
                onPressed: () async {
                  state.rescanLocalLibrary();
                  await state.refreshLibrary();
                  if (mounted) {
                    setState(() => _feedback = null);
                  }
                },
                icon: const Icon(Icons.refresh_rounded, size: 16),
                label: const Text('Scan'),
              ),
            ],
          ),
          if (_feedback != null) ...<Widget>[
            const SizedBox(height: 8),
            Text(
              _feedback!,
              style: TextStyle(
                color: _feedbackIsError
                    ? KaarbitTheme.dangerRed
                    : KaarbitTheme.ownedGreen,
                fontSize: 12,
              ),
            ),
          ],
          const SizedBox(height: 12),

          if (state.pullProgress.active ||
              state.pullProgress.succeeded ||
              state.pullProgress.failed) ...<Widget>[
            _DirectTransferBanner(
              key: const Key('direct_transfer_banner'),
              progress: state.pullProgress,
              onDismiss: state.clearPullProgress,
            ),
            const SizedBox(height: 12),
          ],

          if (showArchived)
            Expanded(child: _buildTrashView(context, state, archivedItems))
          else ...<Widget>[
            // Localized Inline Cinema Video or Audio Player in My Library
            ListenableBuilder(
              listenable: state.playback,
              builder: (context, _) {
                final pb = state.playback;
                final cur = pb.currentItem;
                if (cur == null || pb.isInlineDismissed) {
                  return const SizedBox.shrink();
                }
                if (cur.isVideo && pb.inlineVideoOpen) {
                  return Padding(
                    padding: const EdgeInsets.only(bottom: 12),
                    child: ConstrainedBox(
                      constraints: const BoxConstraints(maxHeight: 360),
                      child: KaarbitCinemaVideoPlayer(
                        key: const Key('library_inline_video_player'),
                        controller: pb,
                        surfaceId: 'library_video',
                        onClose: pb.closeInlineVideo,
                      ),
                    ),
                  );
                }
                if (!cur.isVideo) {
                  return Padding(
                    padding: const EdgeInsets.only(bottom: 12),
                    child: KaarbitInlineAudioPlayer(
                      key: const Key('library_inline_audio_player'),
                      controller: pb,
                      surfaceId: 'library_audio',
                    ),
                  );
                }
                return const SizedBox.shrink();
              },
            ),

            Expanded(
              child: _buildCinemaLibraryView(context, state, localTracks),
            ),
          ],
        ],
      ),
        );
      },
    );
  }

  Widget _buildCinemaLibraryView(
    BuildContext context,
    AppState state,
    List<LocalMediaTrack> localTracks,
  ) {
    final groups = _buildAlbumGroups(state, localTracks);
    final selectedId = state.selectedLibraryPackId;
    final playingPackId = state.playback.currentItem?.packId ?? '';

    _AlbumGroup? heroGroup;
    if (selectedId.isNotEmpty) {
      for (final g in groups) {
        if (g.packId == selectedId) {
          heroGroup = g;
          break;
        }
      }
    }
    if (heroGroup == null && playingPackId.isNotEmpty) {
      for (final g in groups) {
        if (g.packId == playingPackId) {
          heroGroup = g;
          break;
        }
      }
    }
    heroGroup ??= groups.isNotEmpty ? groups.first : null;

    // Build Continue Playing rail strictly from real playback history
    final continueGroups = <_AlbumGroup>[];
    for (final pid in state.continuePlayingPackIds) {
      for (final g in groups) {
        if (g.packId == pid) {
          continueGroups.add(g);
          break;
        }
      }
    }

    final recentlyAdded = groups.reversed.toList(growable: false);

    return ListView(
      children: <Widget>[
        // Widescreen Netflix Cinematic Hero
        _LibraryCinemaHero(
          heroGroup: heroGroup,
          totalCount: groups.length,
          playback: state.playback,
          onPlay: heroGroup == null ? null : () => _playGroup(state, heroGroup!),
          onOpenTracklist: heroGroup == null
              ? null
              : () => _openTracklistSheet(context, state, heroGroup!),
        ),
        const SizedBox(height: 20),

        if (groups.isEmpty)
          Container(
            padding: const EdgeInsets.all(32),
            decoration: BoxDecoration(
              color: KaarbitTheme.surface,
              borderRadius: BorderRadius.circular(14),
              border: Border.all(color: KaarbitTheme.border),
            ),
            child: const Column(
              children: <Widget>[
                Icon(
                  Icons.library_music_outlined,
                  size: 40,
                  color: KaarbitTheme.textMuted,
                ),
                SizedBox(height: 10),
                Text(
                  'No owned albums or local media files yet. Purchase a release in Discover or drop files into Downloads and click Scan.',
                  textAlign: TextAlign.center,
                  style: TextStyle(color: KaarbitTheme.textMuted, fontSize: 13.5),
                ),
              ],
            ),
          )
        else ...<Widget>[
          if (continueGroups.isNotEmpty) ...<Widget>[
            _CinemaRailSection(
              title: 'CONTINUE PLAYING',
              groups: continueGroups,
              selectedPackId: heroGroup?.packId ?? '',
              playback: state.playback,
              pullProgress: state.pullProgress,
              showProgressBar: true,
              progressLookup: state.progressForPack,
              isMountedLookup: state.isPackMounted,
              onSelect: (g) {
                state.setSelectedLibraryPackId(g.packId);
                _openTracklistSheet(context, state, g);
              },
              onPlay: (g) => _playGroup(state, g),
            ),
            const SizedBox(height: 24),
          ],
          _CinemaRailSection(
            title: 'OWNED ALBUMS & PACKS',
            groups: groups,
            selectedPackId: heroGroup?.packId ?? '',
            playback: state.playback,
            pullProgress: state.pullProgress,
            showProgressBar: false,
            progressLookup: state.progressForPack,
            isMountedLookup: state.isPackMounted,
            onSelect: (g) {
              state.setSelectedLibraryPackId(g.packId);
              _openTracklistSheet(context, state, g);
            },
            onPlay: (g) => _playGroup(state, g),
          ),
          const SizedBox(height: 24),
          _CinemaRailSection(
            title: 'RECENTLY ADDED',
            groups: recentlyAdded,
            selectedPackId: heroGroup?.packId ?? '',
            playback: state.playback,
            pullProgress: state.pullProgress,
            showProgressBar: false,
            progressLookup: state.progressForPack,
            isMountedLookup: state.isPackMounted,
            onSelect: (g) {
              state.setSelectedLibraryPackId(g.packId);
              _openTracklistSheet(context, state, g);
            },
            onPlay: (g) => _playGroup(state, g),
          ),
          const SizedBox(height: 16),
        ],
      ],
    );
  }

  Widget _buildTrashView(
    BuildContext context,
    AppState state,
    List<LibraryItem> archived,
  ) {
    final q = state.librarySearchQuery.trim().toLowerCase();
    final filtered = archived.where((op) {
      if (q.isEmpty) return true;
      return op.packTitle.toLowerCase().contains(q) ||
          op.artist.toLowerCase().contains(q) ||
          op.packId.toLowerCase().contains(q);
    }).toList(growable: false);

    return Container(
      padding: const EdgeInsets.all(14),
      decoration: BoxDecoration(
        color: KaarbitTheme.surface,
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Text(
            'DELETED / TRASH (${archived.length})',
            style: KaarbitTheme.editorialSection(fontSize: 20),
          ),
          const SizedBox(height: 2),
          const Text(
            'Soft-deleted packs remain in your cloud account and can be restored anytime.',
            style: TextStyle(color: KaarbitTheme.textMuted, fontSize: 12),
          ),
          const Divider(height: 18),
          Expanded(
            child: filtered.isEmpty
                ? const Center(
                    child: Text(
                      'Trash is empty.',
                      style: TextStyle(color: KaarbitTheme.textMuted),
                    ),
                  )
                : ListView.separated(
                    itemCount: filtered.length,
                    separatorBuilder: (_, _) => const SizedBox(height: 8),
                    itemBuilder: (context, idx) {
                      final op = filtered[idx];
                      final title = op.packTitle.isNotEmpty
                          ? op.packTitle
                          : _shortUuid(op.packId);
                      return Container(
                        padding: const EdgeInsets.all(10),
                        decoration: BoxDecoration(
                          color: KaarbitTheme.card,
                          borderRadius: BorderRadius.circular(10),
                          border: Border.all(color: KaarbitTheme.border),
                        ),
                        child: Row(
                          children: <Widget>[
                            SizedBox(
                              width: 48,
                              height: 48,
                              child: CoverArtwork(
                                aspectRatio: 1.0,
                                borderRadius: 6,
                                isVideo: op.isVideo,
                              ),
                            ),
                            const SizedBox(width: 12),
                            Expanded(
                              child: Column(
                                crossAxisAlignment: CrossAxisAlignment.start,
                                children: <Widget>[
                                  Text(
                                    title,
                                    maxLines: 1,
                                    overflow: TextOverflow.ellipsis,
                                    style: const TextStyle(
                                      fontWeight: FontWeight.w700,
                                      fontSize: 14,
                                    ),
                                  ),
                                  Text(
                                    '${op.artist}${op.archivedAtUtc.isNotEmpty ? ' • Archived ${op.archivedAtUtc}' : ''}',
                                    maxLines: 1,
                                    overflow: TextOverflow.ellipsis,
                                    style: const TextStyle(
                                      color: KaarbitTheme.textMuted,
                                      fontSize: 12,
                                    ),
                                  ),
                                ],
                              ),
                            ),
                            ElevatedButton(
                              onPressed: () =>
                                  state.restoreLibraryPack(op.packId),
                              child: const Text('Restore'),
                            ),
                          ],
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

class _LibraryCinemaHero extends StatelessWidget {
  const _LibraryCinemaHero({
    required this.heroGroup,
    required this.totalCount,
    required this.playback,
    required this.onPlay,
    required this.onOpenTracklist,
  });

  final _AlbumGroup? heroGroup;
  final int totalCount;
  final PlaybackController playback;
  final VoidCallback? onPlay;
  final VoidCallback? onOpenTracklist;

  @override
  Widget build(BuildContext context) {
    final grp = heroGroup;
    final trackCount = grp?.tracks.length ?? 0;
    final mediaKind = (grp?.hasVideo ?? false) ? 'VIDEO' : 'AUDIO';
    final artistLabel =
        (grp?.artist ?? '').isNotEmpty ? grp!.artist.toUpperCase() : 'CREATOR';
    final metaLine = grp == null
        ? 'YOUR PERSONAL DIRECT MEDIA VAULT • $totalCount PACKS'
        : 'ALBUM BY $artistLabel • $trackCount ${trackCount == 1 ? 'TRACK' : 'TRACKS'} • $mediaKind';

    return LayoutBuilder(
      builder: (context, constraints) {
        final isCompactHero = constraints.maxWidth < 560;
        return Container(
          constraints: BoxConstraints(
            minHeight: isCompactHero ? 184 : 232,
          ),
          decoration: BoxDecoration(
            color: KaarbitTheme.surface,
            borderRadius: BorderRadius.circular(16),
            border: Border.all(color: KaarbitTheme.border, width: 1.0),
          ),
          clipBehavior: Clip.antiAlias,
          child: Stack(
            children: <Widget>[
              if (grp != null && grp.coverArtB64.isNotEmpty)
                Positioned.fill(
                  child: Opacity(
                    opacity: 0.45,
                    child: KenBurnsArtwork(
                      child: CoverArtwork(
                        coverArtB64: grp.coverArtB64,
                        aspectRatio: 16 / 9,
                        borderRadius: 0,
                        isVideo: grp.hasVideo,
                      ),
                    ),
                  ),
                ),
              Positioned.fill(
                child: AmbientHeroGlow(
                  seed: grp?.title ?? 'library',
                  intensity: 0.14,
                ),
              ),
              // Dark vignette gradient
              Positioned.fill(
                child: DecoratedBox(
                  decoration: BoxDecoration(
                    gradient: LinearGradient(
                      begin: Alignment.centerLeft,
                      end: Alignment.centerRight,
                      colors: <Color>[
                        KaarbitTheme.canvas.withValues(alpha: 0.94),
                        KaarbitTheme.canvas.withValues(alpha: 0.65),
                        KaarbitTheme.canvas.withValues(alpha: 0.90),
                      ],
                    ),
                  ),
                ),
              ),
              if (grp != null)
                Positioned(
                  right: 12,
                  bottom: 12,
                  child: ListenableBuilder(
                    listenable: playback,
                    builder: (context, _) => Material(
                      color: KaarbitTheme.canvas.withValues(alpha: 0.78),
                      shape: const CircleBorder(
                        side: BorderSide(color: KaarbitTheme.activeBorder),
                      ),
                      child: IconButton(
                        key: const Key('library_hero_mute_pill'),
                        tooltip: playback.isMuted ? 'Unmute' : 'Mute',
                        iconSize: 18,
                        constraints: const BoxConstraints(
                          minWidth: 34,
                          minHeight: 34,
                        ),
                        padding: EdgeInsets.zero,
                        onPressed: playback.toggleMute,
                        icon: Icon(
                          playback.isMuted
                              ? Icons.volume_off_rounded
                              : Icons.volume_up_rounded,
                          color: KaarbitTheme.textPrimary,
                        ),
                      ),
                    ),
                  ),
                ),
              Padding(
                padding: EdgeInsets.symmetric(
                  horizontal: isCompactHero ? 16 : 24,
                  vertical: isCompactHero ? 16 : 20,
                ),
                child: isCompactHero
                    ? Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        mainAxisSize: MainAxisSize.min,
                        children: <Widget>[
                          Text(
                            'MY LIBRARY',
                            style: KaarbitTheme.editorialDisplay(
                              fontSize: 32,
                              letterSpacing: -1.4,
                              height: 0.92,
                            ),
                          ),
                          if (grp != null) ...<Widget>[
                            const SizedBox(height: 8),
                            Text(
                              grp.title.toUpperCase(),
                              maxLines: 2,
                              overflow: TextOverflow.ellipsis,
                              style: KaarbitTheme.editorialDisplay(
                                fontSize: 24,
                                letterSpacing: -1.0,
                                height: 0.96,
                              ),
                            ),
                            const SizedBox(height: 4),
                            Text(
                              metaLine,
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: KaarbitTheme.editorialKicker(
                                fontSize: 10.5,
                                color: KaarbitTheme.textMuted,
                                letterSpacing: 1.2,
                              ),
                            ),
                          ],
                          const SizedBox(height: 14),
                          Padding(
                            padding: const EdgeInsets.only(right: 44),
                            child: Wrap(
                              spacing: 10,
                              runSpacing: 8,
                              children: <Widget>[
                                ElevatedButton.icon(
                                  onPressed: onPlay,
                                  style: KaarbitTheme.primaryCtaStyle(
                                    padding: const EdgeInsets.symmetric(
                                      horizontal: 16,
                                      vertical: 10,
                                    ),
                                  ),
                                  icon: const Icon(
                                    Icons.play_arrow_rounded,
                                    size: 18,
                                  ),
                                  label: const Text('PLAY'),
                                ),
                                OutlinedButton.icon(
                                  onPressed: onOpenTracklist,
                                  style: OutlinedButton.styleFrom(
                                    foregroundColor: KaarbitTheme.textPrimary,
                                    side: const BorderSide(
                                      color: KaarbitTheme.textPrimary,
                                      width: 1.2,
                                    ),
                                    padding: const EdgeInsets.symmetric(
                                      horizontal: 14,
                                      vertical: 10,
                                    ),
                                  ),
                                  icon: const Icon(
                                    Icons.format_list_bulleted_rounded,
                                    size: 16,
                                  ),
                                  label: const Text(
                                    'TRACKLIST',
                                    style: TextStyle(
                                      fontFamily: KaarbitTheme.displayFontFamily,
                                      fontWeight: FontWeight.w800,
                                      letterSpacing: 0.6,
                                    ),
                                  ),
                                ),
                              ],
                            ),
                          ),
                        ],
                      )
                    : SizedBox(
                        height: 192,
                        child: Row(
                          crossAxisAlignment: CrossAxisAlignment.center,
                          children: <Widget>[
                            Expanded(
                              flex: 5,
                              child: Column(
                                crossAxisAlignment: CrossAxisAlignment.start,
                                mainAxisAlignment: MainAxisAlignment.center,
                                children: <Widget>[
                                  Text(
                                    'MY\nLIBRARY',
                                    style: KaarbitTheme.editorialDisplay(
                                      fontSize: 52,
                                      letterSpacing: -2.0,
                                      height: 0.88,
                                    ),
                                  ),
                                  const SizedBox(height: 16),
                                  Wrap(
                                    spacing: 10,
                                    runSpacing: 8,
                                    children: <Widget>[
                                      ElevatedButton.icon(
                                        onPressed: onPlay,
                                        style: KaarbitTheme.primaryCtaStyle(
                                          padding: const EdgeInsets.symmetric(
                                            horizontal: 20,
                                            vertical: 11,
                                          ),
                                        ),
                                        icon: const Icon(
                                          Icons.play_arrow_rounded,
                                          size: 18,
                                        ),
                                        label: const Text('PLAY'),
                                      ),
                                      OutlinedButton.icon(
                                        onPressed: onOpenTracklist,
                                        style: OutlinedButton.styleFrom(
                                          foregroundColor:
                                              KaarbitTheme.textPrimary,
                                          side: const BorderSide(
                                            color: KaarbitTheme.textPrimary,
                                            width: 1.2,
                                          ),
                                          padding: const EdgeInsets.symmetric(
                                            horizontal: 18,
                                            vertical: 11,
                                          ),
                                        ),
                                        icon: const Icon(
                                          Icons.format_list_bulleted_rounded,
                                          size: 16,
                                        ),
                                        label: const Text(
                                          'TRACKLIST',
                                          style: TextStyle(
                                            fontFamily:
                                                KaarbitTheme.displayFontFamily,
                                            fontWeight: FontWeight.w800,
                                            letterSpacing: 0.6,
                                          ),
                                        ),
                                      ),
                                    ],
                                  ),
                                ],
                              ),
                            ),
                            if (grp != null) ...<Widget>[
                              const SizedBox(width: 20),
                              Expanded(
                                flex: 5,
                                child: Column(
                                  crossAxisAlignment: CrossAxisAlignment.end,
                                  mainAxisAlignment: MainAxisAlignment.center,
                                  children: <Widget>[
                                    Text(
                                      grp.title.toUpperCase(),
                                      textAlign: TextAlign.right,
                                      maxLines: 2,
                                      overflow: TextOverflow.ellipsis,
                                      style: KaarbitTheme.editorialDisplay(
                                        fontSize: 40,
                                        letterSpacing: -1.6,
                                        height: 0.92,
                                      ),
                                    ),
                                    const SizedBox(height: 8),
                                    Text(
                                      metaLine,
                                      textAlign: TextAlign.right,
                                      maxLines: 1,
                                      overflow: TextOverflow.ellipsis,
                                      style: KaarbitTheme.editorialKicker(
                                        fontSize: 11,
                                        color: KaarbitTheme.textMuted,
                                        letterSpacing: 1.4,
                                      ),
                                    ),
                                  ],
                                ),
                              ),
                            ],
                          ],
                        ),
                      ),
              ),
            ],
          ),
        );
      },
    );
  }
}

class _CinemaRailSection extends StatelessWidget {
  const _CinemaRailSection({
    required this.title,
    required this.groups,
    required this.selectedPackId,
    required this.playback,
    required this.pullProgress,
    required this.showProgressBar,
    required this.progressLookup,
    required this.isMountedLookup,
    required this.onSelect,
    required this.onPlay,
  });

  final String title;
  final List<_AlbumGroup> groups;
  final String selectedPackId;
  final PlaybackController playback;
  final PullProgress pullProgress;
  final bool showProgressBar;
  final double Function(String packId) progressLookup;
  final bool Function(String packId) isMountedLookup;
  final ValueChanged<_AlbumGroup> onSelect;
  final ValueChanged<_AlbumGroup> onPlay;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        Text(title, style: KaarbitTheme.editorialSection(fontSize: 21)),
        const SizedBox(height: 10),
        NetflixHorizontalRail(
          railId: 'library_$title',
          height: showProgressBar ? 214 : 206,
          itemCount: groups.length,
          itemBuilder: (context, idx) {
            final grp = groups[idx];
            final isSelected = grp.packId == selectedPackId;
            final progress = showProgressBar ? progressLookup(grp.packId) : 0.0;
            final isPlayingGrp = playback.isPlayingPack(grp.packId);
            final isDownloadingGrp =
                pullProgress.active && pullProgress.packId == grp.packId;
            final isMountedGrp = isMountedLookup(grp.packId);

            return StaggeredEntrance(
              index: idx,
              child: SizedBox(
                width: 156,
                child: HoverLiftCard(
                  key: Key('library_card_${title}_${grp.packId}'),
                  selected: isSelected,
                  borderRadius: 10,
                  backgroundColor: KaarbitTheme.card,
                  onTap: () => onSelect(grp),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: <Widget>[
                      Expanded(
                        child: Stack(
                          fit: StackFit.expand,
                          children: <Widget>[
                            CoverArtwork(
                              coverArtB64: grp.coverArtB64,
                              aspectRatio: 1.0,
                              borderRadius: 0,
                              isVideo: grp.hasVideo,
                            ),
                            if (isPlayingGrp)
                              Positioned(
                                left: 6,
                                top: 6,
                                child: Container(
                                  padding: const EdgeInsets.symmetric(
                                    horizontal: 6,
                                    vertical: 4,
                                  ),
                                  decoration: BoxDecoration(
                                    color:
                                        KaarbitTheme.canvas.withValues(alpha: 0.86),
                                    borderRadius: BorderRadius.circular(999),
                                    border: Border.all(
                                      color: KaarbitTheme.activeBorder,
                                    ),
                                  ),
                                  child: const KaarbitEqualizerBars(
                                    active: true,
                                    size: 11,
                                    color: KaarbitTheme.textPrimary,
                                  ),
                                ),
                              ),
                            if (isDownloadingGrp)
                              Positioned(
                                left: 6,
                                right: 6,
                                bottom: 6,
                                child: KaarbitDownloadProgressCard(
                                  key: Key('library_card_download_${grp.packId}'),
                                  progress: pullProgress,
                                  compact: true,
                                ),
                              ),
                            if (isMountedGrp)
                              Positioned(
                                right: 6,
                                top: 6,
                                child: Tooltip(
                                  message: AppState.mountedDeleteGuardTooltip,
                                  child: Container(
                                    key: Key(
                                      'library_card_mounted_${title}_${grp.packId}',
                                    ),
                                    padding: const EdgeInsets.symmetric(
                                      horizontal: 6,
                                      vertical: 2,
                                    ),
                                    decoration: BoxDecoration(
                                      color: KaarbitTheme.tagBg
                                          .withValues(alpha: 0.92),
                                      borderRadius: BorderRadius.circular(999),
                                      border: Border.all(
                                        color: KaarbitTheme.tagText
                                            .withValues(alpha: 0.6),
                                      ),
                                    ),
                                    child: const Text(
                                      'MOUNTED',
                                      style: TextStyle(
                                        color: KaarbitTheme.tagText,
                                        fontSize: 8.5,
                                        fontWeight: FontWeight.w800,
                                        letterSpacing: 0.5,
                                      ),
                                    ),
                                  ),
                                ),
                              ),
                            if (!isDownloadingGrp)
                            Positioned(
                              right: 6,
                              bottom: 6,
                              child: Material(
                                type: MaterialType.transparency,
                                child: InkWell(
                                  key: Key('library_play_btn_${grp.packId}'),
                                  customBorder: const CircleBorder(),
                                  onTap: () => onPlay(grp),
                                  child: Container(
                                    width: 30,
                                    height: 30,
                                    decoration: const BoxDecoration(
                                      color: KaarbitTheme.accent,
                                      shape: BoxShape.circle,
                                    ),
                                    child: Icon(
                                      isPlayingGrp
                                          ? Icons.pause_rounded
                                          : Icons.play_arrow_rounded,
                                      size: 18,
                                      color: KaarbitTheme.textOnAccent,
                                    ),
                                  ),
                                ),
                              ),
                            ),
                          ],
                        ),
                      ),
                      if (showProgressBar)
                        LinearProgressIndicator(
                          value: progress.clamp(0.05, 1.0),
                          minHeight: 3,
                          backgroundColor: KaarbitTheme.elevated,
                          valueColor: const AlwaysStoppedAnimation<Color>(
                            KaarbitTheme.textPrimary,
                          ),
                        ),
                      Padding(
                        padding: const EdgeInsets.fromLTRB(9, 8, 9, 8),
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: <Widget>[
                            Text(
                              grp.title,
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: const TextStyle(
                                color: KaarbitTheme.textPrimary,
                                fontSize: 12.5,
                                fontWeight: FontWeight.w700,
                              ),
                            ),
                            const SizedBox(height: 2),
                            Text(
                              '${grp.tracks.length} ${grp.tracks.length == 1 ? 'file' : 'tracks'}',
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: const TextStyle(
                                color: KaarbitTheme.textMuted,
                                fontSize: 11,
                              ),
                            ),
                          ],
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            );
          },
        ),
      ],
    );
  }
}

class _DirectTransferBanner extends StatelessWidget {
  const _DirectTransferBanner({
    super.key,
    required this.progress,
    required this.onDismiss,
  });

  final PullProgress progress;
  final VoidCallback onDismiss;

  @override
  Widget build(BuildContext context) {
    final color = progress.failed
        ? KaarbitTheme.dangerRed
        : (progress.succeeded
            ? KaarbitTheme.ownedGreen
            : KaarbitTheme.textPrimary);
    final pct = (progress.fraction * 100.0).toStringAsFixed(1);
    final prefix = progress.failed
        ? 'Download Failed'
        : (progress.succeeded ? 'Download Complete' : 'Direct Download');
    final titleText = progress.packTitle.isNotEmpty
        ? '$prefix: ${progress.packTitle} ($pct%)'
        : '$prefix ($pct%)';
    return Container(
      padding: const EdgeInsets.all(12),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.12),
        borderRadius: BorderRadius.circular(12),
        border: Border.all(color: color.withValues(alpha: 0.5)),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Row(
            children: <Widget>[
              Icon(
                progress.failed
                    ? Icons.error_outline_rounded
                    : (progress.succeeded
                        ? Icons.check_circle_outline_rounded
                        : Icons.downloading_rounded),
                color: color,
                size: 18,
              ),
              const SizedBox(width: 8),
              Expanded(
                child: Text(
                  titleText,
                  style: TextStyle(
                    color: color,
                    fontWeight: FontWeight.w700,
                    fontSize: 13,
                  ),
                ),
              ),
              if (!progress.active)
                TextButton(
                  key: const Key('dismiss_download_banner_btn'),
                  onPressed: onDismiss,
                  child: const Text('Dismiss'),
                ),
            ],
          ),
          const SizedBox(height: 6),
          LinearProgressIndicator(
            value: progress.active ? progress.fraction : 1.0,
            color: color,
            backgroundColor: KaarbitTheme.card,
          ),
          if (progress.chunksTotal > 0 || progress.statusMessage.isNotEmpty) ...<Widget>[
            const SizedBox(height: 4),
            Text(
              [
                if (progress.chunksTotal > 0)
                  '${progress.chunksDone}/${progress.chunksTotal} chunks',
                if (progress.formattedSpeed.isNotEmpty) progress.formattedSpeed,
                if (progress.statusMessage.isNotEmpty) progress.statusMessage,
              ].join(' • '),
              style: const TextStyle(
                color: KaarbitTheme.textMuted,
                fontSize: 11.5,
              ),
            ),
          ],
        ],
      ),
    );
  }
}

class _AlbumGroup {
  _AlbumGroup({
    required this.packId,
    required this.title,
    required this.artist,
    required this.isCreator,
    required this.hasVideo,
    this.coverArtB64 = '',
    this.cloudItem,
    required this.tracks,
  });

  final String packId;
  final String title;
  final String artist;
  final bool isCreator;
  bool hasVideo;
  final String coverArtB64;
  final LibraryItem? cloudItem;
  final List<LocalMediaTrack> tracks;
}
