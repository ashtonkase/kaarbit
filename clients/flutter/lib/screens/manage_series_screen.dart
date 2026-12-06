import 'package:file_picker/file_picker.dart';
import 'package:material_ui/material_ui.dart';

import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/cover_artwork.dart';

/// 1-to-1 mirror of `render_manage_series_view` in `clients/desktop/src/ui_shell.cpp`.
class ManageSeriesScreen extends StatefulWidget {
  const ManageSeriesScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<ManageSeriesScreen> createState() => _ManageSeriesScreenState();
}

class _ManageSeriesScreenState extends State<ManageSeriesScreen> {
  final _titleCtrl = TextEditingController();
  final _descCtrl = TextEditingController();
  final _coverCtrl = TextEditingController();

  String _mediaType = 'MUSIC';
  bool _creating = false;
  String? _feedback;
  bool _feedbackIsError = false;

  @override
  void dispose() {
    _titleCtrl.dispose();
    _descCtrl.dispose();
    _coverCtrl.dispose();
    super.dispose();
  }

  Future<void> _pickCover() async {
    final picked = await FilePicker.pickFile(
      type: FileType.image,
      dialogTitle: 'Select Series Cover Art',
    );
    final path = picked?.path;
    if (path != null && path.isNotEmpty) {
      setState(() => _coverCtrl.text = path);
    }
  }

  Future<void> _createSeries() async {
    if (_titleCtrl.text.trim().isEmpty) {
      setState(() {
        _feedbackIsError = true;
        _feedback = 'Series title is required.';
      });
      return;
    }
    setState(() {
      _creating = true;
      _feedback = null;
    });
    try {
      final created = await widget.appState.createSeries(
        title: _titleCtrl.text.trim(),
        description: _descCtrl.text.trim(),
        mediaType: _mediaType,
        coverImagePath: _coverCtrl.text.trim(),
      );
      if (mounted) {
        setState(() {
          _feedbackIsError = false;
          _feedback = 'Created series: ${created.title}';
          _titleCtrl.clear();
          _descCtrl.clear();
          _coverCtrl.clear();
        });
      }
    } catch (e) {
      if (mounted) {
        setState(() {
          _feedbackIsError = true;
          _feedback = e.toString();
        });
      }
    } finally {
      if (mounted) {
        setState(() => _creating = false);
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    final mySeries = state.mySeries;

    return LayoutBuilder(
      builder: (context, constraints) {
        final isWide = constraints.maxWidth >= 820;
        final left = _buildCreatePanel(context);
        final right = _buildMySeriesPanel(context, state, mySeries);

        return Padding(
          padding: const EdgeInsets.all(16),
          child: isWide
              ? Row(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: <Widget>[
                    Expanded(flex: 44, child: left),
                    const SizedBox(width: 14),
                    Expanded(flex: 56, child: right),
                  ],
                )
              : ListView(
                  children: <Widget>[
                    left,
                    const SizedBox(height: 14),
                    right,
                  ],
                ),
        );
      },
    );
  }

  Widget _buildCreatePanel(BuildContext context) {
    return Container(
      padding: const EdgeInsets.all(16),
      decoration: BoxDecoration(
        color: KaarbitTheme.surface,
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: SingleChildScrollView(
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: <Widget>[
            const Text(
              'Create New Series',
              style: TextStyle(fontSize: 18, fontWeight: FontWeight.w800),
            ),
            const SizedBox(height: 4),
            const Text(
              'Followers receive automatic drop notifications whenever you publish an episode.',
              style: TextStyle(color: KaarbitTheme.textMuted, fontSize: 12),
            ),
            const Divider(height: 20),
            TextField(
              key: const Key('series_title_input'),
              controller: _titleCtrl,
              decoration: const InputDecoration(
                labelText: 'Series Title',
                hintText: 'e.g. Midnight Sessions',
              ),
            ),
            const SizedBox(height: 12),
            TextField(
              controller: _descCtrl,
              maxLines: 3,
              decoration: const InputDecoration(
                labelText: 'Description',
                hintText: 'Describe your episodic series...',
              ),
            ),
            const SizedBox(height: 12),
            const Text('Media Format', style: TextStyle(fontSize: 12)),
            const SizedBox(height: 6),
            Wrap(
              spacing: 8,
              children: <String>['MUSIC', 'MOVIE', 'MIXED'].map((mt) {
                final active = _mediaType == mt;
                return ChoiceChip(
                  label: Text(
                    mt[0] + mt.substring(1).toLowerCase(),
                    style: TextStyle(
                      color: active
                          ? KaarbitTheme.textPrimary
                          : KaarbitTheme.textMuted,
                    ),
                  ),
                  selected: active,
                  showCheckmark: false,
                  backgroundColor: KaarbitTheme.chipUnselected,
                  selectedColor: KaarbitTheme.chipSelected,
                  side: active
                      ? const BorderSide(color: KaarbitTheme.activeBorder)
                      : BorderSide.none,
                  onSelected: (_) => setState(() => _mediaType = mt),
                );
              }).toList(growable: false),
            ),
            const SizedBox(height: 12),
            const Text(
              'Series Cover Art (Optional)',
              style: TextStyle(fontSize: 12),
            ),
            const SizedBox(height: 4),
            Row(
              children: <Widget>[
                Expanded(
                  child: TextField(
                    controller: _coverCtrl,
                    decoration: const InputDecoration(hintText: 'PNG/JPG path'),
                  ),
                ),
                const SizedBox(width: 8),
                OutlinedButton(
                  onPressed: _pickCover,
                  child: const Text('Browse...'),
                ),
              ],
            ),
            const SizedBox(height: 16),
            ElevatedButton(
              key: const Key('create_series_btn'),
              onPressed: _creating ? null : _createSeries,
              child: Text(_creating ? 'Creating...' : 'Create Series'),
            ),
            if (_feedback != null) ...<Widget>[
              const SizedBox(height: 10),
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
    );
  }

  Widget _buildMySeriesPanel(
    BuildContext context,
    AppState state,
    List<dynamic> mySeries,
  ) {
    final items = state.mySeries;
    return Container(
      padding: const EdgeInsets.all(16),
      decoration: BoxDecoration(
        color: KaarbitTheme.surface,
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          Row(
            children: <Widget>[
              Expanded(
                child: Text(
                  'Your Series (${items.length})',
                  style: const TextStyle(
                    fontSize: 18,
                    fontWeight: FontWeight.w800,
                  ),
                ),
              ),
              IconButton(
                tooltip: 'Refresh Series',
                onPressed: state.refreshSeries,
                icon: const Icon(Icons.refresh_rounded, size: 18),
              ),
            ],
          ),
          const Divider(height: 16),
          if (items.isEmpty)
            const Padding(
              padding: EdgeInsets.symmetric(vertical: 32),
              child: Text(
                'You have not created any series yet.',
                textAlign: TextAlign.center,
                style: TextStyle(color: KaarbitTheme.textMuted),
              ),
            )
          else
            Expanded(
              child: ListView.separated(
                shrinkWrap: true,
                itemCount: items.length,
                separatorBuilder: (_, _) => const SizedBox(height: 10),
                itemBuilder: (context, idx) {
                  final s = items[idx];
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
                          width: 54,
                          height: 54,
                          child: CoverArtwork(
                            coverUrl: s.coverUrl,
                            aspectRatio: 1.0,
                            borderRadius: 8,
                            isVideo: s.isVideo,
                          ),
                        ),
                        const SizedBox(width: 12),
                        Expanded(
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.start,
                            children: <Widget>[
                              Text(
                                s.title,
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                                style: const TextStyle(
                                  fontWeight: FontWeight.w700,
                                  fontSize: 15,
                                ),
                              ),
                              const SizedBox(height: 2),
                              Text(
                                '${s.mediaType}  •  ${s.episodeCount} episodes  •  ${s.followerCount} followers',
                                style: const TextStyle(
                                  color: KaarbitTheme.textMuted,
                                  fontSize: 12,
                                ),
                              ),
                              const SizedBox(height: 8),
                              Wrap(
                                spacing: 8,
                                children: <Widget>[
                                  OutlinedButton(
                                    onPressed: () =>
                                        state.openPublishForSeries(s),
                                    style: OutlinedButton.styleFrom(
                                      padding: const EdgeInsets.symmetric(
                                        horizontal: 10,
                                      ),
                                      minimumSize: const Size(0, 30),
                                    ),
                                    child: const Text(
                                      'Publish Episode',
                                      style: TextStyle(fontSize: 12),
                                    ),
                                  ),
                                  OutlinedButton(
                                    onPressed: () => state.inspectSeries(s),
                                    style: OutlinedButton.styleFrom(
                                      padding: const EdgeInsets.symmetric(
                                        horizontal: 10,
                                      ),
                                      minimumSize: const Size(0, 30),
                                    ),
                                    child: const Text(
                                      'Inspect',
                                      style: TextStyle(fontSize: 12),
                                    ),
                                  ),
                                ],
                              ),
                            ],
                          ),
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
