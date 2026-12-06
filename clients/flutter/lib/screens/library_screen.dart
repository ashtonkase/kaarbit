import 'package:material_ui/material_ui.dart';
import 'package:media_kit_video/media_kit_video.dart';

import '../models/ledger_models.dart';
import '../models/library_item.dart';
import '../models/local_media_track.dart';
import '../models/node_models.dart';
import '../services/local_media_scanner.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/action_modals.dart';
import '../widgets/cover_artwork.dart';
import '../widgets/player_bar.dart';

/// 1-to-1 mirror of `render_library_view` in `clients/desktop/src/ui_shell.cpp`:
/// - Header: `My Library (N)`, search filter, `Open Downloads`, `Scan`, `Active` / `Deleted / Trash (N)`
/// - Optional inline `NOW PLAYING VIDEO` panel when playing video
/// - Split view: `ALBUMS & PACKS` list on left, selected pack tracklist on right
///   with `Play Album`, `Owned`/`Your Upload` badge, `Delete`/`Restore`, `Rate Seller`, `Report`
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

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    final showArchived = state.libraryShowArchived;
    final archivedItems = state.archivedLibrary;
    final localTracks = state.localTracks;

    return Padding(
      padding: const EdgeInsets.all(16),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          // Toolbar
          Container(
            padding: const EdgeInsets.all(12),
            decoration: BoxDecoration(
              color: KaarbitTheme.surface,
              borderRadius: BorderRadius.circular(14),
              border: Border.all(color: KaarbitTheme.border),
            ),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: <Widget>[
                Wrap(
                  spacing: 10,
                  runSpacing: 8,
                  crossAxisAlignment: WrapCrossAlignment.center,
                  children: <Widget>[
                    Text(
                      'My Library (${state.liveLibraryCount})',
                      style: const TextStyle(
                        fontSize: 18,
                        fontWeight: FontWeight.w800,
                      ),
                    ),
                    SizedBox(
                      width: 260,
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
                const SizedBox(height: 10),
                Row(
                  children: <Widget>[
                    ChoiceChip(
                      label: Text(
                        'Active',
                        style: TextStyle(
                          color: !showArchived
                              ? KaarbitTheme.textPrimary
                              : KaarbitTheme.textMuted,
                        ),
                      ),
                      selected: !showArchived,
                      showCheckmark: false,
                      backgroundColor: KaarbitTheme.chipUnselected,
                      selectedColor: KaarbitTheme.chipSelected,
                      side: !showArchived
                          ? const BorderSide(color: KaarbitTheme.activeBorder)
                          : BorderSide.none,
                      onSelected: (_) => state.setLibraryShowArchived(false),
                    ),
                    const SizedBox(width: 8),
                    ChoiceChip(
                      label: Text(
                        'Deleted / Trash (${archivedItems.length})',
                        style: TextStyle(
                          color: showArchived
                              ? KaarbitTheme.textPrimary
                              : KaarbitTheme.textMuted,
                        ),
                      ),
                      selected: showArchived,
                      showCheckmark: false,
                      backgroundColor: KaarbitTheme.chipUnselected,
                      selectedColor: KaarbitTheme.chipSelected,
                      side: showArchived
                          ? const BorderSide(color: KaarbitTheme.activeBorder)
                          : BorderSide.none,
                      onSelected: (_) => state.setLibraryShowArchived(true),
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
              ],
            ),
          ),
          const SizedBox(height: 12),

          if (state.pullProgress.active ||
              state.pullProgress.succeeded ||
              state.pullProgress.failed) ...<Widget>[
            _P2pTransferBanner(
              progress: state.pullProgress,
              onDismiss: state.clearPullProgress,
            ),
            const SizedBox(height: 12),
          ],

          if (showArchived)
            Expanded(child: _buildTrashView(context, state, archivedItems))
          else ...<Widget>[
            // Inline NOW PLAYING VIDEO panel when playing video
            ListenableBuilder(
              listenable: state.playback,
              builder: (context, _) {
                if (!state.playback.inlineVideoOpen ||
                    state.playback.videoController == null) {
                  return const SizedBox.shrink();
                }
                final cur = state.playback.currentItem!;
                return Padding(
                  padding: const EdgeInsets.only(bottom: 12),
                  child: Container(
                    height: 240,
                    padding: const EdgeInsets.all(10),
                    decoration: BoxDecoration(
                      color: KaarbitTheme.surface,
                      borderRadius: BorderRadius.circular(14),
                      border: Border.all(
                        color: const Color(0xFFA855F7).withValues(alpha: 0.6),
                      ),
                    ),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: <Widget>[
                        Row(
                          children: <Widget>[
                            Expanded(
                              child: Text(
                                'NOW PLAYING VIDEO  |  ${cur.title}',
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                                style: const TextStyle(
                                  color: Color(0xFFA855F7),
                                  fontSize: 12,
                                  fontWeight: FontWeight.w800,
                                ),
                              ),
                            ),
                            TextButton(
                              onPressed: () =>
                                  showExpandedPlayer(context, state.playback),
                              child: const Text('Fullscreen'),
                            ),
                            TextButton(
                              onPressed: state.playback.closeInlineVideo,
                              child: const Text('Close'),
                            ),
                          ],
                        ),
                        Expanded(
                          child: ClipRRect(
                            borderRadius: BorderRadius.circular(8),
                            child: Video(
                              controller: state.playback.videoController!,
                              controls: NoVideoControls,
                            ),
                          ),
                        ),
                      ],
                    ),
                  ),
                );
              },
            ),

            // Split View: Left ALBUMS & PACKS / Right Tracklist
            Expanded(
              child: _buildActiveSplitView(context, state, localTracks),
            ),
          ],
        ],
      ),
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
            'Deleted / Trash (${archived.length})',
            style: const TextStyle(fontSize: 17, fontWeight: FontWeight.w800),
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
                              style: ElevatedButton.styleFrom(
                                backgroundColor: KaarbitTheme.ownedGreen,
                              ),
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

  Widget _buildActiveSplitView(
    BuildContext context,
    AppState state,
    List<LocalMediaTrack> localTracks,
  ) {
    // Merge cloud activeLibrary items + localTracks into album/pack groups (zero fake data)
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
          tracks: <LocalMediaTrack>[],
        ),
      );
      if (tr.isVideo) g.hasVideo = true;
      g.tracks.add(tr);
    }

    final groupList = groups.values.toList(growable: false);
    final selectedId = state.selectedLibraryPackId;
    final selectedGroup = selectedId.isNotEmpty ? groups[selectedId] : null;
    final q = state.librarySearchQuery.trim().toLowerCase();

    final visibleTracks = localTracks.where((tr) {
      if (selectedId.isNotEmpty && tr.packId != selectedId) return false;
      if (q.isEmpty) return true;
      return tr.fileName.toLowerCase().contains(q) ||
          tr.relativePath.toLowerCase().contains(q) ||
          tr.packTitle.toLowerCase().contains(q) ||
          tr.artist.toLowerCase().contains(q);
    }).toList(growable: false);

    return LayoutBuilder(
      builder: (context, constraints) {
        final isWide = constraints.maxWidth >= 780;
        final leftPane = _buildAlbumsList(context, state, groupList, selectedId);
        final rightPane = _buildTracksPane(
          context,
          state,
          selectedGroup,
          visibleTracks,
        );

        if (isWide) {
          return Row(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              Expanded(flex: 34, child: leftPane),
              const SizedBox(width: 12),
              Expanded(flex: 66, child: rightPane),
            ],
          );
        }
        return Column(
          children: <Widget>[
            SizedBox(height: 220, child: leftPane),
            const SizedBox(height: 12),
            Expanded(child: rightPane),
          ],
        );
      },
    );
  }

  Widget _buildAlbumsList(
    BuildContext context,
    AppState state,
    List<_AlbumGroup> groups,
    String selectedId,
  ) {
    return Container(
      padding: const EdgeInsets.all(12),
      decoration: BoxDecoration(
        color: KaarbitTheme.surface,
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Text(
            'ALBUMS & PACKS (${groups.length})',
            style: const TextStyle(
              color: KaarbitTheme.textMuted,
              fontSize: 11,
              fontWeight: FontWeight.w800,
              letterSpacing: 0.6,
            ),
          ),
          const Divider(height: 16),
          Material(
            type: MaterialType.transparency,
            child: ListTile(
              dense: true,
              selected: selectedId.isEmpty,
              selectedTileColor: KaarbitTheme.chipSelected,
              shape: RoundedRectangleBorder(
                borderRadius: BorderRadius.circular(8),
              ),
              title: const Text('All Tracks', style: TextStyle(fontSize: 13)),
              onTap: () => state.setSelectedLibraryPackId(''),
            ),
          ),
          const SizedBox(height: 6),
          Expanded(
            child: groups.isEmpty
                ? const Center(
                    child: Text(
                      'No owned packs yet.',
                      style: TextStyle(
                        color: KaarbitTheme.textMuted,
                        fontSize: 12,
                      ),
                    ),
                  )
                : ListView.separated(
                    itemCount: groups.length,
                    separatorBuilder: (_, _) => const SizedBox(height: 6),
                    itemBuilder: (context, idx) {
                      final grp = groups[idx];
                      final selected = selectedId == grp.packId;
                      return InkWell(
                        borderRadius: BorderRadius.circular(10),
                        onTap: () => state.setSelectedLibraryPackId(grp.packId),
                        child: Container(
                          padding: const EdgeInsets.all(8),
                          decoration: BoxDecoration(
                            color: selected
                                ? KaarbitTheme.chipSelected
                                : KaarbitTheme.card,
                            borderRadius: BorderRadius.circular(10),
                            border: Border.all(
                              color: selected
                                  ? KaarbitTheme.activeBorder
                                  : KaarbitTheme.border,
                            ),
                          ),
                          child: Row(
                            children: <Widget>[
                              SizedBox(
                                width: 44,
                                height: 44,
                                child: CoverArtwork(
                                  aspectRatio: 1.0,
                                  borderRadius: 6,
                                  isVideo: grp.hasVideo,
                                ),
                              ),
                              const SizedBox(width: 10),
                              Expanded(
                                child: Column(
                                  crossAxisAlignment: CrossAxisAlignment.start,
                                  children: <Widget>[
                                    Text(
                                      grp.title,
                                      maxLines: 1,
                                      overflow: TextOverflow.ellipsis,
                                      style: const TextStyle(
                                        fontWeight: FontWeight.w700,
                                        fontSize: 13,
                                      ),
                                    ),
                                    Text(
                                      '${grp.tracks.length} ${grp.tracks.length == 1 ? 'file' : 'tracks'}'
                                      '${grp.artist.isNotEmpty ? ' • ${grp.artist}' : ''}',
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
                              IconButton(
                                tooltip: 'Delete',
                                icon: const Icon(
                                  Icons.delete_outline_rounded,
                                  size: 16,
                                  color: KaarbitTheme.dangerRed,
                                ),
                                onPressed: () => showLibraryDeleteModal(
                                  context: context,
                                  appState: state,
                                  packId: grp.packId,
                                  packTitle: grp.title,
                                  isCreator: grp.isCreator,
                                ),
                              ),
                            ],
                          ),
                        ),
                      );
                    },
                  ),
          ),
        ],
      ),
    );
  }

  Widget _buildTracksPane(
    BuildContext context,
    AppState state,
    _AlbumGroup? selectedGroup,
    List<LocalMediaTrack> visibleTracks,
  ) {
    BuyerInvoiceEntry? matchedInvoice;
    if (selectedGroup != null) {
      for (final inv in state.buyerInvoices.invoices) {
        if (inv.packId == selectedGroup.packId &&
            inv.eventType == 'PACK_PURCHASE') {
          matchedInvoice = inv;
          break;
        }
      }
    }

    return Container(
      padding: const EdgeInsets.all(12),
      decoration: BoxDecoration(
        color: KaarbitTheme.surface,
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          if (selectedGroup != null)
            Wrap(
              spacing: 8,
              runSpacing: 6,
              crossAxisAlignment: WrapCrossAlignment.center,
              children: <Widget>[
                Text(
                  selectedGroup.title,
                  style: const TextStyle(
                    fontSize: 17,
                    fontWeight: FontWeight.w800,
                  ),
                ),
                if (visibleTracks.isNotEmpty)
                  ElevatedButton.icon(
                    onPressed: () => state.playLocalTracks(visibleTracks),
                    icon: const Icon(Icons.play_arrow_rounded, size: 16),
                    label: const Text('Play Album'),
                    style: ElevatedButton.styleFrom(
                      padding: const EdgeInsets.symmetric(
                        horizontal: 10,
                        vertical: 6,
                      ),
                    ),
                  )
                else if (selectedGroup.cloudItem != null)
                  ElevatedButton.icon(
                    key: const Key('library_redownload_btn'),
                    onPressed: state.pullProgress.active
                        ? null
                        : () async {
                            try {
                              await state.playLibraryItem(
                                selectedGroup.cloudItem!,
                              );
                            } catch (e) {
                              if (mounted) {
                                setState(() {
                                  _feedbackIsError = true;
                                  _feedback = e.toString();
                                });
                              }
                            }
                          },
                    icon: const Icon(Icons.cloud_download_rounded, size: 16),
                    label: const Text('Re-download'),
                    style: ElevatedButton.styleFrom(
                      padding: const EdgeInsets.symmetric(
                        horizontal: 10,
                        vertical: 6,
                      ),
                    ),
                  ),
                Container(
                  padding: const EdgeInsets.symmetric(
                    horizontal: 8,
                    vertical: 3,
                  ),
                  decoration: BoxDecoration(
                    color: (selectedGroup.isCreator
                            ? KaarbitTheme.creatorCyan
                            : KaarbitTheme.ownedGreen)
                        .withValues(alpha: 0.18),
                    borderRadius: BorderRadius.circular(999),
                    border: Border.all(
                      color: selectedGroup.isCreator
                          ? KaarbitTheme.creatorCyan
                          : KaarbitTheme.ownedGreen,
                    ),
                  ),
                  child: Text(
                    selectedGroup.isCreator ? 'Your Upload' : 'Owned',
                    style: TextStyle(
                      color: selectedGroup.isCreator
                          ? KaarbitTheme.creatorCyan
                          : KaarbitTheme.ownedGreen,
                      fontSize: 11,
                      fontWeight: FontWeight.w700,
                    ),
                  ),
                ),
                OutlinedButton(
                  onPressed: () => showLibraryDeleteModal(
                    context: context,
                    appState: state,
                    packId: selectedGroup.packId,
                    packTitle: selectedGroup.title,
                    isCreator: selectedGroup.isCreator,
                  ),
                  style: OutlinedButton.styleFrom(
                    padding: const EdgeInsets.symmetric(horizontal: 10),
                    minimumSize: const Size(0, 30),
                  ),
                  child: const Text('Delete', style: TextStyle(fontSize: 12)),
                ),
                if (matchedInvoice != null) ...<Widget>[
                  OutlinedButton(
                    onPressed: () => showRateSellerModal(
                      context: context,
                      appState: state,
                      receiptId: matchedInvoice!.receiptId,
                      packTitle: selectedGroup.title,
                    ),
                    style: OutlinedButton.styleFrom(
                      padding: const EdgeInsets.symmetric(horizontal: 10),
                      minimumSize: const Size(0, 30),
                    ),
                    child: const Text(
                      'Rate Seller',
                      style: TextStyle(fontSize: 12),
                    ),
                  ),
                  OutlinedButton(
                    onPressed: () => showReportAbuseModal(
                      context: context,
                      appState: state,
                      targetUserId: matchedInvoice!.sellerId,
                      packId: matchedInvoice.packId,
                      receiptId: matchedInvoice.receiptId,
                      packTitle: selectedGroup.title,
                    ),
                    style: OutlinedButton.styleFrom(
                      padding: const EdgeInsets.symmetric(horizontal: 10),
                      minimumSize: const Size(0, 30),
                    ),
                    child: const Text('Report', style: TextStyle(fontSize: 12)),
                  ),
                ],
              ],
            )
          else
            Text(
              'ALL TRACKS (${visibleTracks.length})',
              style: const TextStyle(
                color: KaarbitTheme.textMuted,
                fontSize: 11,
                fontWeight: FontWeight.w800,
                letterSpacing: 0.6,
              ),
            ),
          const Divider(height: 16),
          Expanded(
            child: visibleTracks.isEmpty
                ? Center(
                    child: Text(
                      selectedGroup != null && selectedGroup.cloudItem != null
                          ? 'Cloud ownership verified. Download files from an online seeder to play locally.'
                          : 'No media files found in library yet. Purchase or re-download a pack from Discover.',
                      textAlign: TextAlign.center,
                      style: const TextStyle(color: KaarbitTheme.textMuted),
                    ),
                  )
                : ListView.separated(
                    itemCount: visibleTracks.length,
                    separatorBuilder: (_, _) => const Divider(height: 1),
                    itemBuilder: (context, idx) {
                      final tr = visibleTracks[idx];
                      final isActive =
                          state.playback.currentItem?.mediaUrl == tr.fullPath;
                      return ListTile(
                        dense: true,
                        selected: isActive,
                        leading: Text(
                          '${idx + 1}'.padLeft(2, '0'),
                          style: TextStyle(
                            color: isActive
                                ? KaarbitTheme.ownedGreen
                                : KaarbitTheme.textMuted,
                            fontWeight: FontWeight.w700,
                          ),
                        ),
                        title: Text(
                          tr.displayName,
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                          style: TextStyle(
                            color: isActive
                                ? KaarbitTheme.ownedGreen
                                : KaarbitTheme.textPrimary,
                            fontWeight: isActive
                                ? FontWeight.w700
                                : FontWeight.w500,
                          ),
                        ),
                        subtitle: Text(
                          tr.packTitle.isNotEmpty
                              ? tr.packTitle
                              : _shortUuid(tr.packId),
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                          style: const TextStyle(
                            color: KaarbitTheme.textMuted,
                            fontSize: 11,
                          ),
                        ),
                        trailing: Row(
                          mainAxisSize: MainAxisSize.min,
                          children: <Widget>[
                            Text(
                              tr.isVideo ? 'VIDEO' : 'AUDIO',
                              style: TextStyle(
                                color: tr.isVideo
                                    ? const Color(0xFFA855F7)
                                    : KaarbitTheme.accentHover,
                                fontSize: 11,
                                fontWeight: FontWeight.w700,
                              ),
                            ),
                            const SizedBox(width: 12),
                            Text(
                              LocalMediaScanner.formatBytesHuman(tr.sizeBytes),
                              style: const TextStyle(
                                color: KaarbitTheme.textMuted,
                                fontSize: 11,
                              ),
                            ),
                          ],
                        ),
                        onTap: () => state.playLocalTracks(
                          visibleTracks,
                          startIndex: idx,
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

class _AlbumGroup {
  _AlbumGroup({
    required this.packId,
    required this.title,
    required this.artist,
    required this.isCreator,
    required this.hasVideo,
    required this.tracks,
    this.cloudItem,
  });

  final String packId;
  final String title;
  final String artist;
  final bool isCreator;
  bool hasVideo;
  final LibraryItem? cloudItem;
  final List<LocalMediaTrack> tracks;
}

class _P2pTransferBanner extends StatelessWidget {
  const _P2pTransferBanner({
    required this.progress,
    required this.onDismiss,
  });

  final PullProgress progress;
  final VoidCallback onDismiss;

  @override
  Widget build(BuildContext context) {
    final borderColor = progress.failed
        ? KaarbitTheme.dangerRed
        : (progress.succeeded
            ? KaarbitTheme.ownedGreen
            : KaarbitTheme.accentHover);
    final label = progress.packTitle.isNotEmpty
        ? progress.packTitle
        : progress.packId;
    final chunksText = progress.chunksTotal > 0
        ? '${progress.chunksDone}/${progress.chunksTotal} chunks'
        : (progress.active ? 'Connecting...' : '');
    final speedText = progress.formattedSpeed;

    return Container(
      key: const Key('p2p_transfer_banner'),
      padding: const EdgeInsets.all(12),
      decoration: BoxDecoration(
        color: KaarbitTheme.surface,
        borderRadius: BorderRadius.circular(12),
        border: Border.all(color: borderColor.withValues(alpha: 0.7)),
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
                color: borderColor,
                size: 18,
              ),
              const SizedBox(width: 8),
              Expanded(
                child: Text(
                  progress.active
                      ? 'P2P Download: $label'
                      : (progress.succeeded
                          ? 'Download Complete: $label'
                          : 'Download Failed: $label'),
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(
                    fontWeight: FontWeight.w700,
                    fontSize: 13,
                  ),
                ),
              ),
              if (chunksText.isNotEmpty)
                Text(
                  speedText.isNotEmpty ? '$chunksText • $speedText' : chunksText,
                  style: const TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 12,
                  ),
                ),
              if (!progress.active)
                IconButton(
                  tooltip: 'Dismiss',
                  icon: const Icon(Icons.close_rounded, size: 16),
                  onPressed: onDismiss,
                ),
            ],
          ),
          const SizedBox(height: 6),
          LinearProgressIndicator(
            value: progress.active
                ? (progress.chunksTotal > 0 ? progress.fraction : null)
                : (progress.succeeded ? 1.0 : 0.0),
            color: borderColor,
            backgroundColor: KaarbitTheme.card,
          ),
          if (progress.statusMessage.isNotEmpty) ...<Widget>[
            const SizedBox(height: 4),
            Text(
              progress.statusMessage,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(
                color: KaarbitTheme.textMuted,
                fontSize: 11,
              ),
            ),
          ],
        ],
      ),
    );
  }
}
