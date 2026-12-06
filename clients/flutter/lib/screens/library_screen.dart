import 'package:material_ui/material_ui.dart';

import '../models/library_item.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/cover_artwork.dart';

class LibraryScreen extends StatelessWidget {
  const LibraryScreen({super.key, required this.appState});

  final AppState appState;

  @override
  Widget build(BuildContext context) {
    final showArchived = appState.libraryShowArchived;
    final items =
        showArchived ? appState.archivedLibrary : appState.activeLibrary;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 16, 16, 8),
          child: Row(
            children: <Widget>[
              SegmentedButton<bool>(
                segments: <ButtonSegment<bool>>[
                  ButtonSegment<bool>(
                    value: false,
                    label: Text('Active (${appState.activeLibrary.length})'),
                  ),
                  ButtonSegment<bool>(
                    value: true,
                    label: Text(
                      'Deleted / Trash (${appState.archivedLibrary.length})',
                    ),
                  ),
                ],
                selected: <bool>{showArchived},
                onSelectionChanged: (s) =>
                    appState.setLibraryShowArchived(s.first),
              ),
              const Spacer(),
              IconButton(
                tooltip: 'Refresh Library',
                onPressed: appState.refreshLibrary,
                icon: const Icon(Icons.refresh_rounded),
              ),
            ],
          ),
        ),
        Expanded(
          child: RefreshIndicator(
            onRefresh: appState.refreshLibrary,
            child: items.isEmpty
                ? ListView(
                    children: <Widget>[
                      SizedBox(
                        height: 300,
                        child: Center(
                          child: Text(
                            showArchived
                                ? 'Trash is empty.'
                                : 'Your Library is empty. Purchased and uploaded packs appear here.',
                            textAlign: TextAlign.center,
                            style: const TextStyle(color: KaarbitTheme.textMuted),
                          ),
                        ),
                      ),
                    ],
                  )
                : ListView.separated(
                    padding: const EdgeInsets.all(16),
                    itemCount: items.length,
                    separatorBuilder: (_, _) => const SizedBox(height: 10),
                    itemBuilder: (context, index) {
                      final item = items[index];
                      return _LibraryRow(
                        item: item,
                        showArchived: showArchived,
                        onPlay: () => appState.playLibraryItem(item),
                        onDelete: () => appState.deleteLibraryPack(item.packId),
                        onRestore: () =>
                            appState.restoreLibraryPack(item.packId),
                      );
                    },
                  ),
          ),
        ),
      ],
    );
  }
}

class _LibraryRow extends StatelessWidget {
  const _LibraryRow({
    required this.item,
    required this.showArchived,
    required this.onPlay,
    required this.onDelete,
    required this.onRestore,
  });

  final LibraryItem item;
  final bool showArchived;
  final VoidCallback onPlay;
  final VoidCallback onDelete;
  final VoidCallback onRestore;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.all(12),
      decoration: BoxDecoration(
        color: KaarbitTheme.card,
        borderRadius: BorderRadius.circular(12),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: Row(
        children: <Widget>[
          SizedBox(
            width: 52,
            height: 52,
            child: CoverArtwork(
              aspectRatio: 1.0,
              borderRadius: 8,
              isVideo: item.isVideo,
            ),
          ),
          const SizedBox(width: 12),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: <Widget>[
                Text(
                  item.packTitle,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(
                    fontWeight: FontWeight.w700,
                    fontSize: 14,
                  ),
                ),
                const SizedBox(height: 2),
                Text(
                  '${item.artist} • ${item.isCreator ? 'Your Upload' : 'Owned'}',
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
          const SizedBox(width: 8),
          if (!showArchived) ...<Widget>[
            ElevatedButton.icon(
              onPressed: onPlay,
              icon: const Icon(Icons.play_arrow_rounded, size: 18),
              label: const Text('Play'),
            ),
            const SizedBox(width: 8),
            IconButton(
              tooltip: 'Move to Trash',
              onPressed: onDelete,
              icon: const Icon(
                Icons.delete_outline_rounded,
                color: KaarbitTheme.dangerRed,
              ),
            ),
          ] else
            ElevatedButton.icon(
              onPressed: onRestore,
              icon: const Icon(Icons.restore_from_trash_rounded, size: 18),
              label: const Text('Restore'),
            ),
        ],
      ),
    );
  }
}
