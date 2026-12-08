import 'dart:io';

import 'package:file_picker/file_picker.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../models/mounted_pack.dart';
import '../services/api_client.dart';
import '../services/local_media_scanner.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/cover_artwork.dart';

/// 1-to-1 mirror of `render_seller_view` in `clients/desktop/src/ui_shell.cpp`.
class PublishPackScreen extends StatefulWidget {
  const PublishPackScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<PublishPackScreen> createState() => _PublishPackScreenState();
}

class _PublishPackScreenState extends State<PublishPackScreen> {
  static const List<String> _musicPresetTags = <String>[
    'Afrobeats',
    'Synthwave',
    'Lo-Fi',
    'Hip-Hop',
    'Electronic',
    'AI-Generated',
  ];

  static const List<String> _moviePresetTags = <String>[
    'Sci-Fi',
    'Cyberpunk',
    'Anime',
    'Short Film',
    'Documentary',
    'AI-Cinema',
  ];

  final _folderCtrl = TextEditingController();
  final _packIdCtrl = TextEditingController();
  final _titleCtrl = TextEditingController();
  final _artistCtrl = TextEditingController();
  final _priceCtrl = TextEditingController(text: '9.99');
  final _notesCtrl = TextEditingController();
  final _coverPathCtrl = TextEditingController();
  final _trailerPathCtrl = TextEditingController();
  final _customTagCtrl = TextEditingController();

  String _mediaType = 'MUSIC';
  String _selectedSeriesId = '';
  int _episodeNumber = 1;
  int _previewTrackIdx = 0;
  final List<String> _selectedTags = <String>[];
  List<PackMediaFile> _scannedFiles = const <PackMediaFile>[];

  bool _togglingStore = false;
  bool _mounting = false;
  final Set<String> _unmountingIds = <String>{};
  String? _feedback;
  bool _feedbackIsError = false;

  @override
  void initState() {
    super.initState();
    _packIdCtrl.text = ApiClient.generateUuidV4();
    _artistCtrl.text = widget.appState.session?.displayName ?? '';
    if (widget.appState.preselectedSeriesId.isNotEmpty) {
      _selectedSeriesId = widget.appState.preselectedSeriesId;
      _episodeNumber = widget.appState.preselectedEpisodeNumber;
    }
  }

  @override
  void didUpdateWidget(covariant PublishPackScreen oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (widget.appState.preselectedSeriesId.isNotEmpty &&
        widget.appState.preselectedSeriesId != _selectedSeriesId) {
      _selectedSeriesId = widget.appState.preselectedSeriesId;
      _episodeNumber = widget.appState.preselectedEpisodeNumber;
    }
  }

  @override
  void dispose() {
    _folderCtrl.dispose();
    _packIdCtrl.dispose();
    _titleCtrl.dispose();
    _artistCtrl.dispose();
    _priceCtrl.dispose();
    _notesCtrl.dispose();
    _coverPathCtrl.dispose();
    _trailerPathCtrl.dispose();
    _customTagCtrl.dispose();
    super.dispose();
  }

  Future<void> _pickStoreIcon() async {
    final picked = await FilePicker.pickFile(
      type: FileType.image,
      dialogTitle: 'Select Store Icon',
    );
    final path = picked?.path;
    if (path == null || path.isEmpty) return;
    try {
      await widget.appState.setStoreIconFromFile(path);
      setState(() {
        _feedbackIsError = false;
        _feedback = 'Store icon updated.';
      });
    } catch (e) {
      setState(() {
        _feedbackIsError = true;
        _feedback = e.toString();
      });
    }
  }

  Future<void> _toggleStoreOpen() async {
    setState(() {
      _togglingStore = true;
      _feedback = null;
    });
    final nextOpen = !widget.appState.isStoreOpen;
    try {
      await widget.appState.setStoreOpen(nextOpen);
      if (mounted) {
        setState(() {
          _feedbackIsError = false;
          _feedback = nextOpen ? 'Store is now LIVE.' : 'Store closed.';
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
        setState(() => _togglingStore = false);
      }
    }
  }

  Future<void> _pickFolder() async {
    final uri = await FilePicker.pickDirectory(
      dialogTitle: 'Select Pack Folder',
    );
    if (uri == null) return;
    final picked = uri.scheme == 'file' ? uri.toFilePath() : uri.toString();
    if (picked.isEmpty) return;
    _applyFolderPath(picked);
  }

  Future<void> _pickFiles() async {
    final files = await FilePicker.pickFiles(
      dialogTitle: 'Select Media Files',
    );
    if (files.isEmpty) return;
    final pickedFiles = <PackMediaFile>[];
    String? parentDir;
    for (final f in files) {
      final p = f.path;
      if (p == null || p.isEmpty) continue;
      if (!LocalMediaScanner.isSupportedMediaPath(p)) continue;
      final fileObj = File(p);
      parentDir ??= fileObj.parent.path;
      pickedFiles.add(
        PackMediaFile(
          relativePath: f.name,
          sizeBytes: fileObj.existsSync() ? fileObj.lengthSync() : 0,
          fullPath: p,
        ),
      );
    }
    setState(() {
      if (parentDir != null) {
        _folderCtrl.text = parentDir;
      }
      _scannedFiles = pickedFiles;
      _previewTrackIdx = 0;
      _feedbackIsError = pickedFiles.isEmpty;
      _feedback = pickedFiles.isEmpty
          ? 'No supported media files selected.'
          : 'Selected ${pickedFiles.length} media file(s) ready to mount.';
    });
  }

  void _applyFolderPath(String folderPath) {
    final files = LocalMediaScanner.scanSupportedMediaFiles(folderPath);
    final manifest = LocalMediaScanner.readPackManifest(folderPath);
    setState(() {
      _folderCtrl.text = folderPath;
      _scannedFiles = files;
      _previewTrackIdx = 0;
      if (manifest != null) {
        final pid = manifest['pack_id'] as String?;
        if (pid != null && pid.isNotEmpty) _packIdCtrl.text = pid;
        final t = manifest['title'] as String?;
        if (t != null && t.isNotEmpty) _titleCtrl.text = t;
        final a = manifest['artist'] as String?;
        if (a != null && a.isNotEmpty) _artistCtrl.text = a;
        final pc = (manifest['price_cents'] as num?)?.toInt() ?? 0;
        if (pc > 0) _priceCtrl.text = (pc / 100.0).toStringAsFixed(2);
        final mt = (manifest['media_type'] as String?) ?? 'MUSIC';
        _mediaType = mt.toUpperCase() == 'MOVIE' ? 'MOVIE' : 'MUSIC';
        final desc = manifest['description'] as String?;
        if (desc != null) _notesCtrl.text = desc;
        final prevRel = manifest['preview_track_rel_path'] as String?;
        if (prevRel != null && prevRel.isNotEmpty) {
          final idx = files.indexWhere((f) => f.relativePath == prevRel);
          if (idx >= 0) {
            _previewTrackIdx = idx;
          }
        }
        final tags = manifest['tags'];
        if (tags is List) {
          _selectedTags
            ..clear()
            ..addAll(tags.whereType<String>().take(5));
        }
      }
      _feedbackIsError = files.isEmpty;
      _feedback = files.isEmpty
          ? 'No supported media files found in folder.'
          : 'Scanned ${files.length} media file(s) ready to mount.';
    });
  }

  Future<void> _pickCoverArt() async {
    final picked = await FilePicker.pickFile(
      type: FileType.image,
      dialogTitle: 'Select Cover Art / Poster',
    );
    final path = picked?.path;
    if (path != null && path.isNotEmpty) {
      setState(() => _coverPathCtrl.text = path);
    }
  }

  Future<void> _pickTrailer() async {
    final picked = await FilePicker.pickFile(
      type: FileType.video,
      dialogTitle: 'Select Movie Trailer Video',
    );
    final path = picked?.path;
    if (path != null && path.isNotEmpty) {
      setState(() => _trailerPathCtrl.text = path);
    }
  }

  void _toggleTag(String tag) {
    final idx = _selectedTags.indexWhere(
      (t) => t.toLowerCase() == tag.toLowerCase(),
    );
    setState(() {
      if (idx >= 0) {
        _selectedTags.removeAt(idx);
      } else if (_selectedTags.length < 5) {
        _selectedTags.add(tag);
      }
    });
  }

  void _addCustomTag() {
    final trimmed = _customTagCtrl.text.trim();
    if (trimmed.isEmpty || trimmed.length > 32 || _selectedTags.length >= 5) {
      return;
    }
    final exists =
        _selectedTags.any((t) => t.toLowerCase() == trimmed.toLowerCase());
    if (!exists) {
      setState(() {
        _selectedTags.add(trimmed);
        _customTagCtrl.clear();
      });
    }
  }

  Future<void> _mountPack() async {
    final priceUsd = double.tryParse(_priceCtrl.text.trim()) ?? 0.0;
    final priceCents = (priceUsd * 100.0).round();
    final previewRel = (_mediaType == 'MUSIC' &&
            _scannedFiles.isNotEmpty &&
            _previewTrackIdx >= 0 &&
            _previewTrackIdx < _scannedFiles.length)
        ? _scannedFiles[_previewTrackIdx].relativePath
        : '';

    setState(() {
      _mounting = true;
      _feedback = null;
    });

    try {
      final mountedPack = await widget.appState.mountPack(
        packId: _packIdCtrl.text.trim(),
        folderPath: _folderCtrl.text.trim(),
        title: _titleCtrl.text.trim(),
        artist: _artistCtrl.text.trim(),
        priceCents: priceCents,
        mediaType: _mediaType,
        tags: List<String>.from(_selectedTags),
        description: _notesCtrl.text.trim(),
        coverArtPath: _coverPathCtrl.text.trim(),
        trailerFilePath: _mediaType == 'MOVIE' ? _trailerPathCtrl.text.trim() : '',
        previewTrackRelPath: previewRel,
        seriesId: _selectedSeriesId,
        episodeNumber: _selectedSeriesId.isEmpty ? 0 : _episodeNumber,
        preScannedFiles: _scannedFiles.isNotEmpty ? _scannedFiles : null,
      );
      if (mounted) {
        setState(() {
          _feedbackIsError = false;
          _feedback = mountedPack.isMovie
              ? 'Movie + 120s-capped Preview mounted & published.'
              : 'Music pack + 30s preview mounted & published.';
          _packIdCtrl.text = ApiClient.generateUuidV4();
          _scannedFiles = const <PackMediaFile>[];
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
        setState(() => _mounting = false);
      }
    }
  }

  Future<void> _unmountPack(MountedPack pack) async {
    setState(() {
      _unmountingIds.add(pack.packId);
      _feedback = null;
    });
    try {
      await widget.appState.unmountPack(pack.packId);
      if (mounted) {
        final l10n = AppLocalizations.of(context);
        setState(() {
          _feedbackIsError = false;
          _feedback = l10n.packUnmountedNotice;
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
        setState(() => _unmountingIds.remove(pack.packId));
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    final l10n = AppLocalizations.of(context);
    final desktopSupported = state.isDesktopNodeSupported;
    final isOpen = state.isStoreOpen;
    final payable =
        state.walletBalance?.formattedSellerPayable ?? '\$0.00';

    return LayoutBuilder(
      builder: (context, constraints) {
        final isWide = constraints.maxWidth >= 860;
        return Padding(
          padding: const EdgeInsets.all(16),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              if (!desktopSupported) ...<Widget>[
                Container(
                  key: const Key('publish_desktop_only_banner'),
                  padding: const EdgeInsets.all(12),
                  decoration: BoxDecoration(
                    color: KaarbitTheme.warningAmber.withValues(alpha: 0.14),
                    borderRadius: BorderRadius.circular(12),
                    border: Border.all(
                      color: KaarbitTheme.warningAmber.withValues(alpha: 0.6),
                    ),
                  ),
                  child: const Row(
                    children: <Widget>[
                      Icon(
                        Icons.desktop_windows_rounded,
                        color: KaarbitTheme.warningAmber,
                        size: 20,
                      ),
                      SizedBox(width: 10),
                      Expanded(
                        child: Text(
                          'Seeding & Pack Publishing require the Desktop kaarbit-node daemon (Windows). Discover, Previews, Series, and Library playback remain 100% functional on Android.',
                          style: TextStyle(fontSize: 12),
                        ),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),
              ],
              // Bold Editorial Store Status Banner (Paula Scher Warm Mayonnaise when OPEN)
              Container(
                decoration: BoxDecoration(
                  color: isOpen ? KaarbitTheme.textPrimary : KaarbitTheme.card,
                  borderRadius: BorderRadius.circular(12),
                  border: Border.all(
                    color: KaarbitTheme.editorialBorder,
                    width: 1.5,
                  ),
                ),
                clipBehavior: Clip.antiAlias,
                child: IntrinsicHeight(
                  child: Row(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: <Widget>[
                      if (isOpen)
                        const SizedBox(
                          width: 36,
                          child: CustomPaint(painter: _DiagonalSlashPainter()),
                        ),
                      Expanded(
                        child: Padding(
                          padding: const EdgeInsets.symmetric(
                            horizontal: 16,
                            vertical: 14,
                          ),
                          child: Wrap(
                            spacing: 12,
                            runSpacing: 10,
                            crossAxisAlignment: WrapCrossAlignment.center,
                            alignment: WrapAlignment.spaceBetween,
                            children: <Widget>[
                              Row(
                                mainAxisSize: MainAxisSize.min,
                                children: <Widget>[
                                  if (state.storeIconB64.isNotEmpty)
                                    Padding(
                                      padding: const EdgeInsets.only(right: 12),
                                      child: SizedBox(
                                        width: 42,
                                        height: 42,
                                        child: CoverArtwork(
                                          coverArtB64: state.storeIconB64,
                                          aspectRatio: 1.0,
                                          borderRadius: 8,
                                        ),
                                      ),
                                    )
                                  else if (!isOpen)
                                    Container(
                                      width: 14,
                                      height: 14,
                                      margin: const EdgeInsets.only(right: 10),
                                      decoration: const BoxDecoration(
                                        color: KaarbitTheme.dangerRed,
                                        shape: BoxShape.circle,
                                      ),
                                    ),
                                  Column(
                                    crossAxisAlignment:
                                        CrossAxisAlignment.start,
                                    children: <Widget>[
                                      Text(
                                        isOpen
                                            ? l10n.storeOpenLabel
                                            : l10n.storeClosedLabel,
                                        style: KaarbitTheme.editorialDisplay(
                                          fontSize: 26,
                                          letterSpacing: -0.8,
                                          fontStyle: isOpen
                                              ? FontStyle.italic
                                              : FontStyle.normal,
                                          color: isOpen
                                              ? KaarbitTheme.textOnAccent
                                              : KaarbitTheme.textPrimary,
                                        ),
                                      ),
                                      const SizedBox(height: 2),
                                      Text(
                                        'Creator Payable: $payable'
                                        '${state.isLocalNodeConnected && state.nodeStatus.peerId.isNotEmpty ? '  •  Node ${state.nodeStatus.peerId.substring(0, state.nodeStatus.peerId.length > 8 ? 8 : state.nodeStatus.peerId.length)} (${state.nodeStatus.activeConnections} Active)' : ''}',
                                        style: TextStyle(
                                          color: isOpen
                                              ? KaarbitTheme.textOnAccent
                                                  .withValues(alpha: 0.78)
                                              : KaarbitTheme.textMuted,
                                          fontSize: 12,
                                          fontWeight: FontWeight.w600,
                                        ),
                                      ),
                                    ],
                                  ),
                                ],
                              ),
                              Row(
                                mainAxisSize: MainAxisSize.min,
                                children: <Widget>[
                                  OutlinedButton.icon(
                                    onPressed: _pickStoreIcon,
                                    style: OutlinedButton.styleFrom(
                                      foregroundColor: isOpen
                                          ? KaarbitTheme.textOnAccent
                                          : KaarbitTheme.textPrimary,
                                      side: BorderSide(
                                        color: isOpen
                                            ? KaarbitTheme.textOnAccent
                                                .withValues(alpha: 0.45)
                                            : KaarbitTheme.hairline,
                                      ),
                                    ),
                                    icon: const Icon(
                                      Icons.image_outlined,
                                      size: 16,
                                    ),
                                    label: const Text('Store Icon...'),
                                  ),
                                  const SizedBox(width: 10),
                                  ElevatedButton(
                                    key: const Key('toggle_store_open_btn'),
                                    onPressed:
                                        (!desktopSupported || _togglingStore)
                                            ? null
                                            : _toggleStoreOpen,
                                    style: isOpen
                                        ? KaarbitTheme.darkOnCreamStyle(
                                            padding: const EdgeInsets.symmetric(
                                              horizontal: 22,
                                              vertical: 14,
                                            ),
                                          )
                                        : KaarbitTheme.primaryCtaStyle(
                                            padding: const EdgeInsets.symmetric(
                                              horizontal: 22,
                                              vertical: 14,
                                            ),
                                          ),
                                    child: Text(
                                      _togglingStore
                                          ? l10n.updatingLabel
                                          : (isOpen
                                              ? l10n.closeStoreBtn
                                              : l10n.openStoreBtn),
                                      style: const TextStyle(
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
                      ),
                    ],
                  ),
                ),
              ),
              const SizedBox(height: 14),

              // Split View: Left Publish Form / Right Spotlight Rank + Mounted Packs Table
              Expanded(
                child: isWide
                    ? Row(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        children: <Widget>[
                          Expanded(child: _buildMountForm(context, state)),
                          const SizedBox(width: 14),
                          Expanded(
                            child: Column(
                              crossAxisAlignment: CrossAxisAlignment.stretch,
                              children: <Widget>[
                                _buildSpotlightRankMeterCard(context, state, l10n),
                                const SizedBox(height: 12),
                                Expanded(
                                  child: _buildMountedPacksTable(context, state),
                                ),
                              ],
                            ),
                          ),
                        ],
                      )
                    : ListView(
                        children: <Widget>[
                          _buildSpotlightRankMeterCard(context, state, l10n),
                          const SizedBox(height: 14),
                          _buildMountForm(context, state, scrollable: false),
                          const SizedBox(height: 14),
                          _buildMountedPacksTable(
                            context,
                            state,
                            scrollable: false,
                          ),
                        ],
                      ),
              ),
            ],
          ),
        );
      },
    );
  }

  Widget _buildSpotlightRankMeterCard(
    BuildContext context,
    AppState state,
    AppLocalizations l10n,
  ) {
    final items = state.creatorSpotlightStatus.items;
    final topTrack = items.isNotEmpty ? items.first : null;
    final sharePackId = topTrack?.packId.isNotEmpty == true
        ? topTrack!.packId
        : (state.mountedPacks.isNotEmpty
            ? state.mountedPacks.first.packId
            : state.lastPublishedPackId);
    final spotlightUrl = sharePackId.isNotEmpty
        ? 'https://store.kaarbit.ng/?spotlight=1&pack=$sharePackId'
        : 'https://store.kaarbit.ng/';

    final String statusText;
    if (topTrack == null) {
      statusText = 'Publish a pack and share your link to unlock Free KAARBIT Hosting on Top Charts.';
    } else if (topTrack.isCharting) {
      statusText =
          '"${topTrack.title}" is #${topTrack.currentRank.toString().padLeft(2, '0')} • Free KAARBIT Hosting Active';
    } else {
      statusText =
          '"${topTrack.title}" needs ${topTrack.gapToTopN.toStringAsFixed(1)} more demand pts to enter Top ${topTrack.cap} & unlock Free KAARBIT Hosting';
    }

    return Container(
      key: const Key('publish_spotlight_rank_card'),
      padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 12),
      decoration: BoxDecoration(
        color: const Color(0xFF161512),
        borderRadius: BorderRadius.circular(12),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: Wrap(
        spacing: 12,
        runSpacing: 10,
        alignment: WrapAlignment.spaceBetween,
        crossAxisAlignment: WrapCrossAlignment.center,
        children: <Widget>[
          SizedBox(
            width: 520,
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              mainAxisSize: MainAxisSize.min,
              children: <Widget>[
                Row(
                  children: <Widget>[
                    Text(
                      l10n.spotlightRankMeterTitle,
                      style: KaarbitTheme.editorialKicker(
                        color: KaarbitTheme.textPrimary,
                      ),
                    ),
                    if (topTrack?.isKaarbitHosted == true) ...<Widget>[
                      const SizedBox(width: 8),
                      Container(
                        padding: const EdgeInsets.symmetric(
                          horizontal: 6,
                          vertical: 2,
                        ),
                        decoration: BoxDecoration(
                          color: KaarbitTheme.textPrimary,
                          borderRadius: BorderRadius.circular(4),
                        ),
                        child: Text(
                          l10n.spotlightHostedBadge,
                          style: const TextStyle(
                            color: KaarbitTheme.textOnAccent,
                            fontSize: 9.5,
                            fontWeight: FontWeight.w900,
                          ),
                        ),
                      ),
                    ],
                  ],
                ),
                const SizedBox(height: 5),
                Text(
                  statusText,
                  maxLines: 2,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 12,
                  ),
                ),
                const SizedBox(height: 7),
                ClipRRect(
                  borderRadius: BorderRadius.circular(999),
                  child: LinearProgressIndicator(
                    value: topTrack?.progressRatio ?? 0.0,
                    minHeight: 6,
                    backgroundColor: KaarbitTheme.card,
                    valueColor: AlwaysStoppedAnimation<Color>(
                      topTrack?.isCharting == true
                          ? KaarbitTheme.ownedGreen
                          : KaarbitTheme.textPrimary,
                    ),
                  ),
                ),
              ],
            ),
          ),
          OutlinedButton.icon(
            key: const Key('copy_spotlight_link_btn'),
            onPressed: () {
              Clipboard.setData(ClipboardData(text: spotlightUrl));
              setState(() {
                _feedbackIsError = false;
                _feedback = 'Copied Spotlight link: $spotlightUrl';
              });
            },
            icon: const Icon(Icons.link_rounded, size: 16),
            label: Text(l10n.copySpotlightLink),
          ),
        ],
      ),
    );
  }

  Widget _buildMountForm(
    BuildContext context,
    AppState state, {
    bool scrollable = true,
  }) {
    final isMovie = _mediaType == 'MOVIE';
    final presets = isMovie ? _moviePresetTags : _musicPresetTags;
    final mySeries = state.mySeries;
    final validSeriesValue = mySeries.any((s) => s.id == _selectedSeriesId)
        ? _selectedSeriesId
        : '';

    final formBody = Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        const Text(
          'Mount Album / Pack',
          style: TextStyle(fontSize: 17, fontWeight: FontWeight.w800),
        ),
        const Divider(height: 20),

        // Pack Folder / Files picker
        const Text('Pack Folder', style: TextStyle(fontSize: 12)),
        const SizedBox(height: 4),
        Row(
          children: <Widget>[
            Expanded(
              child: TextField(
                key: const Key('publish_folder_input'),
                controller: _folderCtrl,
                onSubmitted: _applyFolderPath,
                decoration: const InputDecoration(
                  hintText: 'Choose folder or media files...',
                ),
              ),
            ),
            const SizedBox(width: 8),
            ElevatedButton(
              onPressed: _pickFolder,
              style: KaarbitTheme.primaryCtaStyle(
                padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 11),
              ),
              child: const Text('Browse...'),
            ),
            const SizedBox(width: 6),
            ElevatedButton(
              onPressed: _pickFiles,
              style: KaarbitTheme.primaryCtaStyle(
                padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 11),
              ),
              child: const Text('Files...'),
            ),
          ],
        ),
        if (_scannedFiles.isNotEmpty) ...<Widget>[
          const SizedBox(height: 8),
          Text(
            'Detected ${_scannedFiles.length} supported media file(s):',
            style: const TextStyle(
              color: KaarbitTheme.ownedGreen,
              fontSize: 12,
              fontWeight: FontWeight.w600,
            ),
          ),
          const SizedBox(height: 4),
          Container(
            constraints: const BoxConstraints(maxHeight: 96),
            padding: const EdgeInsets.all(8),
            decoration: BoxDecoration(
              color: KaarbitTheme.canvas,
              borderRadius: BorderRadius.circular(8),
              border: Border.all(color: KaarbitTheme.border),
            ),
            child: ListView.builder(
              shrinkWrap: true,
              itemCount: _scannedFiles.length,
              itemBuilder: (_, idx) {
                final f = _scannedFiles[idx];
                return Text(
                  '  ${f.relativePath} (${LocalMediaScanner.formatBytesHuman(f.sizeBytes)})',
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 11,
                  ),
                );
              },
            ),
          ),
        ],
        const SizedBox(height: 10),

        // Pack UUID
        const Text('Pack UUID', style: TextStyle(fontSize: 12)),
        const SizedBox(height: 4),
        Row(
          children: <Widget>[
            Expanded(
              child: TextField(
                controller: _packIdCtrl,
                decoration: const InputDecoration(hintText: 'UUIDv4'),
              ),
            ),
            const SizedBox(width: 8),
            ElevatedButton(
              onPressed: () =>
                  setState(() => _packIdCtrl.text = ApiClient.generateUuidV4()),
              style: KaarbitTheme.primaryCtaStyle(
                padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 11),
              ),
              child: const Text('Gen ID'),
            ),
          ],
        ),
        const SizedBox(height: 10),

        // Title & Artist & Price
        TextField(
          key: const Key('publish_title_input'),
          controller: _titleCtrl,
          decoration: const InputDecoration(
            labelText: 'Title',
            hintText: 'e.g. Midnight Synth Pack',
          ),
        ),
        const SizedBox(height: 10),
        Row(
          children: <Widget>[
            Expanded(
              flex: 2,
              child: TextField(
                controller: _artistCtrl,
                decoration: const InputDecoration(labelText: 'Artist'),
              ),
            ),
            const SizedBox(width: 10),
            Expanded(
              child: TextField(
                key: const Key('publish_price_input'),
                controller: _priceCtrl,
                keyboardType:
                    const TextInputType.numberWithOptions(decimal: true),
                decoration: const InputDecoration(
                  labelText: 'Price (USD)',
                  prefixText: '\$',
                ),
              ),
            ),
          ],
        ),
        const SizedBox(height: 10),
        TextField(
          controller: _notesCtrl,
          decoration: const InputDecoration(labelText: 'Notes'),
        ),
        const SizedBox(height: 12),

        // Media Category
        const Text('Media Category', style: TextStyle(fontSize: 12)),
        const SizedBox(height: 4),
        Wrap(
          spacing: 8,
          children: <Widget>[
            ChoiceChip(
              label: Text(
                'Music Pack',
                style: TextStyle(
                  color: _mediaType == 'MUSIC'
                      ? KaarbitTheme.textOnAccent
                      : KaarbitTheme.textMuted,
                  fontWeight: _mediaType == 'MUSIC'
                      ? FontWeight.w800
                      : FontWeight.w500,
                ),
              ),
              selected: _mediaType == 'MUSIC',
              showCheckmark: false,
              backgroundColor: KaarbitTheme.chipUnselected,
              selectedColor: KaarbitTheme.chipSelected,
              side: BorderSide.none,
              onSelected: (_) => setState(() => _mediaType = 'MUSIC'),
            ),
            ChoiceChip(
              label: Text(
                'Movie (Requires Trailer)',
                style: TextStyle(
                  color: _mediaType == 'MOVIE'
                      ? KaarbitTheme.textOnAccent
                      : KaarbitTheme.textMuted,
                  fontWeight: _mediaType == 'MOVIE'
                      ? FontWeight.w800
                      : FontWeight.w500,
                ),
              ),
              selected: _mediaType == 'MOVIE',
              showCheckmark: false,
              backgroundColor: KaarbitTheme.chipUnselected,
              selectedColor: KaarbitTheme.chipSelected,
              side: BorderSide.none,
              onSelected: (_) => setState(() => _mediaType = 'MOVIE'),
            ),
          ],
        ),
        const SizedBox(height: 10),

        // Cover Art picker
        const Text(
          'Cover Art / Poster (Optional PNG/JPG)',
          style: TextStyle(fontSize: 12),
        ),
        const SizedBox(height: 4),
        Row(
          children: <Widget>[
            Expanded(
              child: TextField(
                controller: _coverPathCtrl,
                decoration: const InputDecoration(hintText: 'Path to PNG/JPG'),
              ),
            ),
            const SizedBox(width: 8),
            ElevatedButton(
              onPressed: _pickCoverArt,
              style: KaarbitTheme.primaryCtaStyle(
                padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 11),
              ),
              child: const Text('Image...'),
            ),
          ],
        ),
        const SizedBox(height: 10),

        // Trailer (for MOVIE) or Preview Track (for multi-track MUSIC)
        if (isMovie) ...<Widget>[
          const Text(
            'Mandatory Preview / Trailer Video (.mp4/.mov/.mkv/.webm/.m4v, auto-capped to 120s max)',
            style: TextStyle(color: KaarbitTheme.warningAmber, fontSize: 12),
          ),
          const SizedBox(height: 4),
          Row(
            children: <Widget>[
              Expanded(
                child: TextField(
                  controller: _trailerPathCtrl,
                  decoration: const InputDecoration(
                    hintText: 'Select trailer video file...',
                  ),
                ),
              ),
              const SizedBox(width: 8),
              ElevatedButton(
                onPressed: _pickTrailer,
                style: KaarbitTheme.primaryCtaStyle(
                  padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 11),
                ),
                child: const Text('Trailer...'),
              ),
            ],
          ),
          if (_trailerPathCtrl.text.trim().isEmpty)
            const Padding(
              padding: EdgeInsets.only(top: 4),
              child: Text(
                'A trailer file is required before mounting a MOVIE listing.',
                style: TextStyle(color: KaarbitTheme.dangerRed, fontSize: 11),
              ),
            ),
          const SizedBox(height: 10),
        ] else if (_scannedFiles.length > 1) ...<Widget>[
          const Text(
            'Preview Track (30s auto-clip)',
            style: TextStyle(fontSize: 12),
          ),
          const SizedBox(height: 4),
          DropdownButtonFormField<int>(
            isExpanded: true,
            initialValue: _previewTrackIdx.clamp(0, _scannedFiles.length - 1),
            items: List<DropdownMenuItem<int>>.generate(
              _scannedFiles.length,
              (i) => DropdownMenuItem<int>(
                value: i,
                child: Text(
                  _scannedFiles[i].relativePath,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                ),
              ),
            ),
            onChanged: (v) {
              if (v != null) setState(() => _previewTrackIdx = v);
            },
          ),
          const SizedBox(height: 10),
        ],

        // Optional Series & Episode stepper
        const Text(
          'Series (Optional — notifies followers on drop)',
          style: TextStyle(fontSize: 12),
        ),
        const SizedBox(height: 4),
        Row(
          children: <Widget>[
            Expanded(
              child: DropdownButtonFormField<String>(
                isExpanded: true,
                initialValue: validSeriesValue,
                items: <DropdownMenuItem<String>>[
                  const DropdownMenuItem<String>(
                    value: '',
                    child: Text('None (Standalone Release)'),
                  ),
                  ...mySeries.map(
                    (s) => DropdownMenuItem<String>(
                      value: s.id,
                      child: Text(
                        s.title,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                      ),
                    ),
                  ),
                ],
                onChanged: (v) {
                  setState(() {
                    _selectedSeriesId = v ?? '';
                    if (_selectedSeriesId.isNotEmpty) {
                      final found = mySeries.firstWhere(
                        (s) => s.id == _selectedSeriesId,
                      );
                      _episodeNumber = found.episodeCount + 1;
                    }
                  });
                },
              ),
            ),
            const SizedBox(width: 10),
            Opacity(
              opacity: _selectedSeriesId.isEmpty ? 0.45 : 1.0,
              child: Row(
                mainAxisSize: MainAxisSize.min,
                children: <Widget>[
                  const Text('Ep', style: TextStyle(fontSize: 12)),
                  IconButton(
                    icon: const Icon(Icons.remove_circle_outline, size: 18),
                    onPressed: _selectedSeriesId.isEmpty || _episodeNumber <= 1
                        ? null
                        : () => setState(() => _episodeNumber--),
                  ),
                  Text(
                    '$_episodeNumber',
                    style: const TextStyle(fontWeight: FontWeight.w700),
                  ),
                  IconButton(
                    icon: const Icon(Icons.add_circle_outline, size: 18),
                    onPressed: _selectedSeriesId.isEmpty
                        ? null
                        : () => setState(() => _episodeNumber++),
                  ),
                ],
              ),
            ),
          ],
        ),
        const SizedBox(height: 12),

        // Mandatory Tagging (1-5 tags)
        Text(
          'Tags (${_selectedTags.length} / 5) — Required',
          style: const TextStyle(fontSize: 12, fontWeight: FontWeight.w600),
        ),
        const SizedBox(height: 6),
        Wrap(
          spacing: 6,
          runSpacing: 6,
          children: presets.map((tag) {
            final selected = _selectedTags
                .any((t) => t.toLowerCase() == tag.toLowerCase());
            return FilterChip(
              key: Key('publish_tag_$tag'),
              label: Text(
                tag,
                style: TextStyle(
                  fontSize: 12,
                  color: selected
                      ? KaarbitTheme.textOnAccent
                      : KaarbitTheme.textMuted,
                  fontWeight: selected ? FontWeight.w800 : FontWeight.w500,
                ),
              ),
              selected: selected,
              showCheckmark: false,
              checkmarkColor: KaarbitTheme.textOnAccent,
              backgroundColor: KaarbitTheme.chipUnselected,
              selectedColor: KaarbitTheme.chipSelected,
              side: BorderSide.none,
              onSelected: (_) => _toggleTag(tag),
            );
          }).toList(growable: false),
        ),
        const SizedBox(height: 8),
        Row(
          children: <Widget>[
            Expanded(
              child: TextField(
                controller: _customTagCtrl,
                onSubmitted: (_) => _addCustomTag(),
                decoration: const InputDecoration(hintText: 'Custom tag...'),
              ),
            ),
            const SizedBox(width: 8),
            OutlinedButton(
              onPressed: _selectedTags.length >= 5 ? null : _addCustomTag,
              child: const Text('Add Tag'),
            ),
          ],
        ),
        if (_selectedTags.isNotEmpty) ...<Widget>[
          const SizedBox(height: 8),
          Wrap(
            spacing: 6,
            runSpacing: 6,
            children: _selectedTags.map((t) {
              return InputChip(
                label: Text(t, style: const TextStyle(fontSize: 12)),
                onDeleted: () => _toggleTag(t),
              );
            }).toList(growable: false),
          ),
        ] else
          const Padding(
            padding: EdgeInsets.only(top: 6),
            child: Text(
              'Select 1 to 5 tags before publishing.',
              style: TextStyle(color: KaarbitTheme.dangerRed, fontSize: 12),
            ),
          ),

        const SizedBox(height: 14),
        ElevatedButton.icon(
          key: const Key('mount_pack_btn'),
          onPressed: (!state.isDesktopNodeSupported ||
                  _mounting ||
                  _selectedTags.isEmpty ||
                  _selectedTags.length > 5 ||
                  (isMovie && _trailerPathCtrl.text.trim().isEmpty))
              ? null
              : _mountPack,
          icon: const Icon(Icons.publish_rounded, size: 18),
          label: Text(_mounting ? 'Processing...' : AppLocalizations.of(context).mountPackBtn),
        ),

        if (_feedback != null) ...<Widget>[
          const SizedBox(height: 10),
          if (_feedbackIsError)
            Container(
              key: const Key('publish_error_banner'),
              padding: const EdgeInsets.all(12),
              decoration: BoxDecoration(
                color: KaarbitTheme.dangerRed.withValues(alpha: 0.14),
                borderRadius: BorderRadius.circular(10),
                border: Border.all(
                  color: KaarbitTheme.dangerRed.withValues(alpha: 0.65),
                ),
              ),
              child: Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: <Widget>[
                  const Icon(
                    Icons.error_outline_rounded,
                    color: KaarbitTheme.dangerRed,
                    size: 18,
                  ),
                  const SizedBox(width: 8),
                  Expanded(
                    child: Text(
                      _feedback!,
                      style: const TextStyle(
                        color: KaarbitTheme.dangerRed,
                        fontSize: 12.5,
                        fontWeight: FontWeight.w600,
                      ),
                    ),
                  ),
                ],
              ),
            )
          else
            Text(
              _feedback!,
              style: const TextStyle(
                color: KaarbitTheme.ownedGreen,
                fontSize: 12,
              ),
            ),
        ],

        if (state.lastPublishedPackId.isNotEmpty) ...<Widget>[
          const SizedBox(height: 12),
          _PostPublishShareCard(
            shareUrl: state.api.packShareUrl(state.lastPublishedPackId),
          ),
        ],
      ],
    );

    return Container(
      padding: const EdgeInsets.all(14),
      decoration: BoxDecoration(
        color: KaarbitTheme.surface,
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.editorialBorder, width: 1.5),
      ),
      child: scrollable ? SingleChildScrollView(child: formBody) : formBody,
    );
  }

  Widget _buildMountedPacksTable(
    BuildContext context,
    AppState state, {
    bool scrollable = true,
  }) {
    final packs = state.mountedPacks;
    final l10n = AppLocalizations.of(context);

    final tableContent = Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: <Widget>[
        Text(
          l10n.mountedPacksHeading(packs.length),
          style: const TextStyle(fontSize: 17, fontWeight: FontWeight.w800),
        ),
        const Divider(height: 20),
        if (packs.isEmpty)
          Padding(
            padding: const EdgeInsets.symmetric(vertical: 32),
            child: Text(
              l10n.noPacksMountedYet,
              textAlign: TextAlign.center,
              style: const TextStyle(color: KaarbitTheme.textMuted),
            ),
          )
        else
          SingleChildScrollView(
            scrollDirection: Axis.horizontal,
            child: DataTable(
              headingRowHeight: 38,
              dataRowMinHeight: 52,
              dataRowMaxHeight: 58,
              columnSpacing: 16,
              columns: <DataColumn>[
                const DataColumn(label: Text('Title')),
                const DataColumn(label: Text('Price')),
                const DataColumn(label: Text('Files')),
                const DataColumn(label: Text('Folder / UID')),
                DataColumn(label: Text(l10n.share)),
              ],
              rows: packs.map((p) {
                final shareUrl = state.api.packShareUrl(p.packId);
                final isUnmounting = _unmountingIds.contains(p.packId);
                return DataRow(
                  cells: <DataCell>[
                    DataCell(
                      Row(
                        mainAxisSize: MainAxisSize.min,
                        children: <Widget>[
                          SizedBox(
                            width: 34,
                            height: 34,
                            child: CoverArtwork(
                              coverArtB64: p.coverArtB64,
                              aspectRatio: 1.0,
                              borderRadius: 5,
                              isVideo: p.isMovie,
                            ),
                          ),
                          const SizedBox(width: 8),
                          ConstrainedBox(
                            constraints: const BoxConstraints(maxWidth: 160),
                            child: Column(
                              mainAxisAlignment: MainAxisAlignment.center,
                              crossAxisAlignment: CrossAxisAlignment.start,
                              children: <Widget>[
                                Text(
                                  p.title,
                                  maxLines: 1,
                                  overflow: TextOverflow.ellipsis,
                                  style: const TextStyle(
                                    fontWeight: FontWeight.w600,
                                    fontSize: 13,
                                  ),
                                ),
                                Text(
                                  p.mediaType,
                                  style: TextStyle(
                                    color: p.isMovie
                                        ? const Color(0xFFA855F7)
                                        : KaarbitTheme.accentHover,
                                    fontSize: 10,
                                    fontWeight: FontWeight.w700,
                                  ),
                                ),
                              ],
                            ),
                          ),
                        ],
                      ),
                    ),
                    DataCell(
                      Text(KaarbitTheme.formatUsdCents(p.priceCents)),
                    ),
                    DataCell(Text('${p.mediaFiles.length}')),
                    DataCell(
                      Tooltip(
                        message: 'UID: ${p.packId}\nFolder: ${p.folderPath}',
                        child: ConstrainedBox(
                          constraints: const BoxConstraints(maxWidth: 140),
                          child: Text(
                            p.folderName,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: const TextStyle(
                              color: KaarbitTheme.textMuted,
                              fontSize: 12,
                            ),
                          ),
                        ),
                      ),
                    ),
                    DataCell(
                      Row(
                        mainAxisSize: MainAxisSize.min,
                        children: <Widget>[
                          OutlinedButton(
                            key: Key('edit_pack_${p.packId}'),
                            onPressed: isUnmounting
                                ? null
                                : () => _showEditMountedPackDialog(context, p),
                            style: OutlinedButton.styleFrom(
                              padding:
                                  const EdgeInsets.symmetric(horizontal: 10),
                              minimumSize: const Size(0, 30),
                            ),
                            child: const Text(
                              'Edit',
                              style: TextStyle(fontSize: 12),
                            ),
                          ),
                          const SizedBox(width: 8),
                          Tooltip(
                            message: shareUrl,
                            child: OutlinedButton(
                              onPressed: () {
                                Clipboard.setData(
                                  ClipboardData(text: shareUrl),
                                );
                                ScaffoldMessenger.of(context).showSnackBar(
                                  SnackBar(
                                    content:
                                        Text('Share URL copied: $shareUrl'),
                                    duration: const Duration(seconds: 2),
                                  ),
                                );
                              },
                              style: OutlinedButton.styleFrom(
                                padding:
                                    const EdgeInsets.symmetric(horizontal: 10),
                                minimumSize: const Size(0, 30),
                              ),
                              child: Text(
                                l10n.share,
                                style: const TextStyle(fontSize: 12),
                              ),
                            ),
                          ),
                          const SizedBox(width: 8),
                          OutlinedButton(
                            key: Key('unmount_pack_${p.packId}'),
                            onPressed:
                                isUnmounting ? null : () => _unmountPack(p),
                            style: OutlinedButton.styleFrom(
                              foregroundColor: KaarbitTheme.dangerRed,
                              side: BorderSide(
                                color: KaarbitTheme.dangerRed
                                    .withValues(alpha: 0.55),
                              ),
                              padding:
                                  const EdgeInsets.symmetric(horizontal: 10),
                              minimumSize: const Size(0, 30),
                            ),
                            child: Text(
                              isUnmounting ? l10n.unmounting : l10n.unmount,
                              style: const TextStyle(fontSize: 12),
                            ),
                          ),
                        ],
                      ),
                    ),
                  ],
                );
              }).toList(growable: false),
            ),
          ),
      ],
    );

    return Container(
      padding: const EdgeInsets.all(14),
      decoration: BoxDecoration(
        color: KaarbitTheme.surface,
        borderRadius: BorderRadius.circular(14),
        border: Border.all(color: KaarbitTheme.editorialBorder, width: 1.5),
      ),
      child: scrollable ? SingleChildScrollView(child: tableContent) : tableContent,
    );
  }

  Future<void> _showEditMountedPackDialog(
    BuildContext context,
    MountedPack pack,
  ) async {
    await showDialog<void>(
      context: context,
      builder: (dialogCtx) => _EditMountedPackDialog(
        appState: widget.appState,
        pack: pack,
        musicPresetTags: _musicPresetTags,
      ),
    );
  }
}

class _EditMountedPackDialog extends StatefulWidget {
  const _EditMountedPackDialog({
    required this.appState,
    required this.pack,
    required this.musicPresetTags,
  });

  final AppState appState;
  final MountedPack pack;
  final List<String> musicPresetTags;

  @override
  State<_EditMountedPackDialog> createState() => _EditMountedPackDialogState();
}

class _EditMountedPackDialogState extends State<_EditMountedPackDialog> {
  late final TextEditingController _titleCtrl;
  late final TextEditingController _artistCtrl;
  late final TextEditingController _priceCtrl;
  late final TextEditingController _notesCtrl;
  late final TextEditingController _coverCtrl;
  late final TextEditingController _customTagCtrl;
  late final List<String> _selectedTags;
  late String _selectedPreview;
  bool _saving = false;
  String? _errorMsg;

  @override
  void initState() {
    super.initState();
    final pack = widget.pack;
    _titleCtrl = TextEditingController(text: pack.title);
    _artistCtrl = TextEditingController(text: pack.artist);
    _priceCtrl = TextEditingController(
      text: (pack.priceCents / 100.0).toStringAsFixed(2),
    );
    _notesCtrl = TextEditingController(text: pack.description);
    _coverCtrl = TextEditingController(text: pack.coverArtPath);
    _customTagCtrl = TextEditingController();
    _selectedTags = List<String>.from(pack.tags);
    _selectedPreview = pack.previewTrackRelPath.isNotEmpty
        ? pack.previewTrackRelPath
        : (pack.mediaFiles.isNotEmpty ? pack.mediaFiles.first.relativePath : '');
  }

  @override
  void dispose() {
    _titleCtrl.dispose();
    _artistCtrl.dispose();
    _priceCtrl.dispose();
    _notesCtrl.dispose();
    _coverCtrl.dispose();
    _customTagCtrl.dispose();
    super.dispose();
  }

  Future<void> _save() async {
    final pack = widget.pack;
    final priceParsed = double.tryParse(_priceCtrl.text.trim()) ?? -1;
    final priceCents = (priceParsed * 100).round();
    if (_titleCtrl.text.trim().isEmpty) {
      setState(() => _errorMsg = 'Title is required.');
      return;
    }
    if (priceCents < 100) {
      setState(() => _errorMsg = 'Price must be at least \$1.00.');
      return;
    }
    setState(() {
      _saving = true;
      _errorMsg = null;
    });
    try {
      await widget.appState.updateMountedPack(
        existing: pack,
        title: _titleCtrl.text.trim(),
        artist: _artistCtrl.text.trim(),
        priceCents: priceCents,
        description: _notesCtrl.text.trim(),
        tags: _selectedTags,
        previewTrackRelPath: _selectedPreview,
        coverArtPath: _coverCtrl.text.trim() != pack.coverArtPath
            ? _coverCtrl.text.trim()
            : null,
      );
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(
            content: Text('Updated "${_titleCtrl.text.trim()}" in-place.'),
          ),
        );
        Navigator.of(context).pop();
      }
    } catch (e) {
      if (mounted) {
        setState(() {
          _saving = false;
          _errorMsg = e.toString();
        });
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final pack = widget.pack;
    final presets = pack.isMovie
        ? const <String>[
            'Sci-Fi',
            'Documentary',
            'Action',
            'Indie',
            'Animation',
            'Thriller',
            'Drama',
          ]
        : widget.musicPresetTags;

    return AlertDialog(
      key: Key('edit_pack_dialog_${pack.packId}'),
      backgroundColor: KaarbitTheme.surface,
      title: Text(
        'Update Mounted Pack',
        style: KaarbitTheme.editorialSection(fontSize: 20),
      ),
      content: SizedBox(
        width: 480,
        child: SingleChildScrollView(
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: <Widget>[
              TextField(
                key: const Key('edit_pack_title_field'),
                controller: _titleCtrl,
                decoration: const InputDecoration(labelText: 'Title'),
              ),
              const SizedBox(height: 10),
              Row(
                children: <Widget>[
                  Expanded(
                    child: TextField(
                      key: const Key('edit_pack_artist_field'),
                      controller: _artistCtrl,
                      decoration: const InputDecoration(labelText: 'Artist'),
                    ),
                  ),
                  const SizedBox(width: 10),
                  SizedBox(
                    width: 120,
                    child: TextField(
                      key: const Key('edit_pack_price_field'),
                      controller: _priceCtrl,
                      keyboardType: const TextInputType.numberWithOptions(
                        decimal: true,
                      ),
                      decoration: const InputDecoration(
                        labelText: 'Price (USD)',
                      ),
                    ),
                  ),
                ],
              ),
              const SizedBox(height: 10),
              TextField(
                key: const Key('edit_pack_notes_field'),
                controller: _notesCtrl,
                maxLines: 2,
                decoration: const InputDecoration(
                  labelText: 'Creator Notes / Description',
                ),
              ),
              if (pack.mediaFiles.isNotEmpty) ...<Widget>[
                const SizedBox(height: 12),
                DropdownButtonFormField<String>(
                  key: const Key('edit_pack_preview_dropdown'),
                  initialValue: pack.mediaFiles.any(
                    (f) => f.relativePath == _selectedPreview,
                  )
                      ? _selectedPreview
                      : pack.mediaFiles.first.relativePath,
                  dropdownColor: KaarbitTheme.elevated,
                  decoration: const InputDecoration(
                    labelText: 'Preview Track (30s auto-clip)',
                  ),
                  items: pack.mediaFiles
                      .map(
                        (f) => DropdownMenuItem<String>(
                          value: f.relativePath,
                          child: Text(
                            f.relativePath,
                            overflow: TextOverflow.ellipsis,
                          ),
                        ),
                      )
                      .toList(growable: false),
                  onChanged: (v) {
                    if (v != null) {
                      setState(() => _selectedPreview = v);
                    }
                  },
                ),
              ],
              const SizedBox(height: 12),
              Row(
                children: <Widget>[
                  Expanded(
                    child: TextField(
                      controller: _coverCtrl,
                      decoration: const InputDecoration(
                        labelText: 'Cover Art Path (Optional)',
                      ),
                    ),
                  ),
                  const SizedBox(width: 8),
                  OutlinedButton(
                    onPressed: () async {
                      final picked = await FilePicker.pickFile(
                        type: FileType.image,
                        dialogTitle: 'Select Cover Art',
                      );
                      final path = picked?.path;
                      if (path != null && path.isNotEmpty && mounted) {
                        setState(() => _coverCtrl.text = path);
                      }
                    },
                    child: const Text('Browse'),
                  ),
                ],
              ),
              const SizedBox(height: 12),
              Text(
                'Tags (${_selectedTags.length} / 5)',
                style: const TextStyle(
                  fontSize: 12,
                  fontWeight: FontWeight.w600,
                ),
              ),
              const SizedBox(height: 6),
              Wrap(
                spacing: 6,
                runSpacing: 6,
                children: presets.map((tag) {
                  final sel = _selectedTags.any(
                    (t) => t.toLowerCase() == tag.toLowerCase(),
                  );
                  return FilterChip(
                    label: Text(
                      tag,
                      style: TextStyle(
                        fontSize: 12,
                        color: sel
                            ? KaarbitTheme.textOnAccent
                            : KaarbitTheme.textMuted,
                        fontWeight: sel ? FontWeight.w800 : FontWeight.w500,
                      ),
                    ),
                    selected: sel,
                    showCheckmark: false,
                    checkmarkColor: KaarbitTheme.textOnAccent,
                    backgroundColor: KaarbitTheme.chipUnselected,
                    selectedColor: KaarbitTheme.chipSelected,
                    side: BorderSide.none,
                    onSelected: (_) {
                      setState(() {
                        if (sel) {
                          _selectedTags.removeWhere(
                            (t) => t.toLowerCase() == tag.toLowerCase(),
                          );
                        } else if (_selectedTags.length < 5) {
                          _selectedTags.add(tag);
                        }
                      });
                    },
                  );
                }).toList(growable: false),
              ),
              const SizedBox(height: 8),
              Row(
                children: <Widget>[
                  Expanded(
                    child: TextField(
                      controller: _customTagCtrl,
                      decoration: const InputDecoration(
                        hintText: 'Add custom tag...',
                      ),
                    ),
                  ),
                  const SizedBox(width: 8),
                  OutlinedButton(
                    onPressed: _selectedTags.length >= 5
                        ? null
                        : () {
                            final t = _customTagCtrl.text.trim();
                            if (t.isNotEmpty &&
                                !_selectedTags.any(
                                  (e) => e.toLowerCase() == t.toLowerCase(),
                                )) {
                              setState(() {
                                _selectedTags.add(t);
                                _customTagCtrl.clear();
                              });
                            }
                          },
                    child: const Text('Add'),
                  ),
                ],
              ),
              if (_errorMsg != null) ...<Widget>[
                const SizedBox(height: 10),
                Text(
                  _errorMsg!,
                  style: const TextStyle(
                    color: KaarbitTheme.dangerRed,
                    fontSize: 12,
                  ),
                ),
              ],
            ],
          ),
        ),
      ),
      actions: <Widget>[
        TextButton(
          onPressed: _saving ? null : () => Navigator.of(context).pop(),
          child: const Text('Cancel'),
        ),
        ElevatedButton(
          key: const Key('edit_pack_save_btn'),
          onPressed: _saving ? null : _save,
          style: KaarbitTheme.primaryCtaStyle(
            padding: const EdgeInsets.symmetric(
              horizontal: 18,
              vertical: 10,
            ),
          ),
          child: _saving
              ? const SizedBox(
                  width: 16,
                  height: 16,
                  child: CircularProgressIndicator(
                    strokeWidth: 2,
                    color: KaarbitTheme.textOnAccent,
                  ),
                )
              : const Text('Save Changes'),
        ),
      ],
    );
  }
}

class _DiagonalSlashPainter extends CustomPainter {
  const _DiagonalSlashPainter();

  @override
  void paint(Canvas canvas, Size size) {
    final paint = Paint()
      ..color = KaarbitTheme.canvas
      ..strokeWidth = 3.5
      ..style = PaintingStyle.stroke;
    for (double x = -size.height; x < size.width + size.height; x += 10) {
      canvas.drawLine(
        Offset(x, size.height),
        Offset(x + size.height * 0.45, 0),
        paint,
      );
    }
  }

  @override
  bool shouldRepaint(covariant CustomPainter oldDelegate) => false;
}

class _PostPublishShareCard extends StatelessWidget {
  const _PostPublishShareCard({required this.shareUrl});

  final String shareUrl;

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.all(10),
      decoration: BoxDecoration(
        color: KaarbitTheme.card,
        borderRadius: BorderRadius.circular(10),
        border: Border.all(color: KaarbitTheme.border),
      ),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: <Widget>[
          const Text(
            'SHAREABLE STOREFRONT URL',
            style: TextStyle(
              color: KaarbitTheme.accentHover,
              fontSize: 10,
              fontWeight: FontWeight.w800,
            ),
          ),
          const SizedBox(height: 4),
          Row(
            children: <Widget>[
              Expanded(
                child: Text(
                  shareUrl,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(fontSize: 12),
                ),
              ),
              const SizedBox(width: 8),
              OutlinedButton(
                onPressed: () {
                  Clipboard.setData(ClipboardData(text: shareUrl));
                  ScaffoldMessenger.of(context).showSnackBar(
                    SnackBar(content: Text('Share URL copied: $shareUrl')),
                  );
                },
                child: const Text('Copy Share URL', style: TextStyle(fontSize: 12)),
              ),
            ],
          ),
        ],
      ),
    );
  }
}
