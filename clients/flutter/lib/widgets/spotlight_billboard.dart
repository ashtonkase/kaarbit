import 'dart:async';
import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../models/pack_item.dart';
import '../models/spotlight_models.dart';
import '../screens/spotlight_chart_screen.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';
import 'cover_artwork.dart';

/// Converts a [SpotlightChartItem] into a [PackItem] for inspection or preview.
PackItem spotlightItemToPackItem(
  AppState appState,
  SpotlightChartItem item, {
  bool forPreview = false,
}) {
  final isOwned = appState.isPackOwned(item.packId);
  final isArchived = appState.isPackArchivedInLibrary(item.packId);
  final creatorOnline = appState.isPackCreatorOnline(
    item.packId,
    sellerId: item.artistId,
    storeId: item.artistId,
  );
  return PackItem(
    packId: item.packId,
    sellerId: item.artistId,
    storeId: item.artistId,
    storeName: item.artistName,
    title: forPreview
        ? item.title
        : (item.albumTitle.isNotEmpty ? item.albumTitle : item.title),
    artist: item.artistName,
    mediaType: item.mediaType,
    trailerPackId: item.trailerPackId,
    priceCents: item.priceCents,
    coverArtB64: item.coverArtB64,
    previewTrackRelPath: item.previewTrackRelPath,
    isOwned: isOwned,
    isArchived: isArchived,
    seederOnline: forPreview ? true : creatorOnline,
    servingMode: item.servingMode,
  );
}

class SpotlightBillboard extends StatefulWidget {
  const SpotlightBillboard({
    super.key,
    required this.appState,
    required this.onInspectPack,
    required this.onPlayPreview,
    this.onOpenFullChart,
    this.rotationInterval = defaultRotationInterval,
  });

  static const int pageSize = 4;
  static const Duration defaultRotationInterval = Duration(milliseconds: 5500);

  final AppState appState;
  final void Function(PackItem pack) onInspectPack;
  final void Function(SpotlightChartItem item) onPlayPreview;
  final VoidCallback? onOpenFullChart;
  final Duration rotationInterval;

  @override
  State<SpotlightBillboard> createState() => _SpotlightBillboardState();
}

class _SpotlightBillboardState extends State<SpotlightBillboard> {
  int _pageIndex = 0;
  int _slideDirection = 1;
  int _activePageSize = SpotlightBillboard.pageSize;
  bool _isHovered = false;
  String _lastCategory = '';
  Timer? _rotationTimer;

  @override
  void initState() {
    super.initState();
    _lastCategory = widget.appState.spotlightCategory;
    widget.appState.addListener(_onAppStateChanged);
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _syncRotationTimer();
  }

  @override
  void didUpdateWidget(covariant SpotlightBillboard oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.appState != widget.appState) {
      oldWidget.appState.removeListener(_onAppStateChanged);
      widget.appState.addListener(_onAppStateChanged);
    }
    final cat = widget.appState.spotlightCategory;
    if (cat != _lastCategory) {
      _lastCategory = cat;
      _pageIndex = 0;
      _slideDirection = 1;
    } else {
      final pageCount = _pageCountFor(widget.appState.spotlightItems.length);
      if (pageCount > 0 && _pageIndex >= pageCount) {
        _pageIndex = 0;
      }
    }
    _syncRotationTimer(resetTimer: oldWidget.rotationInterval != widget.rotationInterval);
  }

  @override
  void dispose() {
    _rotationTimer?.cancel();
    _rotationTimer = null;
    widget.appState.removeListener(_onAppStateChanged);
    super.dispose();
  }

  int _pageCountFor(int length, [int? pageSizeOverride]) {
    final size = pageSizeOverride ?? _activePageSize;
    if (length <= 0 || size <= 0) return 0;
    return ((length - 1) ~/ size) + 1;
  }

  void _onAppStateChanged() {
    if (!mounted) return;
    final cat = widget.appState.spotlightCategory;
    final categoryChanged = cat != _lastCategory;
    if (categoryChanged) {
      _lastCategory = cat;
      _pageIndex = 0;
      _slideDirection = 1;
    } else {
      final pageCount = _pageCountFor(widget.appState.spotlightItems.length);
      if (pageCount > 0 && _pageIndex >= pageCount) {
        _pageIndex = 0;
      }
    }
    _syncRotationTimer(resetTimer: categoryChanged);
    setState(() {});
  }

  bool _shouldAutoRotate() {
    if (!mounted) return false;
    final pageCount = _pageCountFor(widget.appState.spotlightItems.length);
    if (pageCount <= 1) return false;
    if (_isHovered) return false;
    if (MediaQuery.disableAnimationsOf(context)) return false;
    if (!TickerMode.valuesOf(context).enabled) return false;
    return true;
  }

  void _syncRotationTimer({bool resetTimer = false}) {
    if (!_shouldAutoRotate()) {
      _rotationTimer?.cancel();
      _rotationTimer = null;
      return;
    }
    if (resetTimer) {
      _rotationTimer?.cancel();
      _rotationTimer = null;
    }
    _rotationTimer ??= Timer(widget.rotationInterval, _onAutoRotateTick);
  }

  void _onAutoRotateTick() {
    _rotationTimer = null;
    if (!mounted || !_shouldAutoRotate()) return;
    final pageCount = _pageCountFor(widget.appState.spotlightItems.length);
    if (pageCount <= 1) return;
    setState(() {
      _slideDirection = 1;
      _pageIndex = (_pageIndex + 1) % pageCount;
    });
    _syncRotationTimer();
  }

  void _stepPage(int delta) {
    final pageCount = _pageCountFor(widget.appState.spotlightItems.length);
    if (pageCount <= 1) return;
    setState(() {
      _slideDirection = delta >= 0 ? 1 : -1;
      _pageIndex = (_pageIndex + delta) % pageCount;
      if (_pageIndex < 0) _pageIndex += pageCount;
    });
    _syncRotationTimer(resetTimer: true);
  }

  void _goToPage(int index) {
    final pageCount = _pageCountFor(widget.appState.spotlightItems.length);
    if (pageCount <= 1) return;
    final clamped = index.clamp(0, pageCount - 1);
    if (clamped == _pageIndex) return;
    setState(() {
      _slideDirection = clamped > _pageIndex ? 1 : -1;
      _pageIndex = clamped;
    });
    _syncRotationTimer(resetTimer: true);
  }

  void _setHovered(bool hovered) {
    if (_isHovered == hovered) return;
    setState(() {
      _isHovered = hovered;
    });
    _syncRotationTimer(resetTimer: !hovered);
  }

  void _handleOpenFullChart() {
    if (widget.onOpenFullChart != null) {
      widget.onOpenFullChart!();
      return;
    }
    Navigator.of(context).push(
      KaarbitPageRoute<void>(
        builder: (_) => SpotlightChartScreen(
          appState: widget.appState,
          initialCategory: widget.appState.spotlightCategory,
        ),
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final l10n = AppLocalizations.of(context);
    final items = widget.appState.spotlightItems;
    final category = widget.appState.spotlightCategory;
    final reducedMotion = MediaQuery.disableAnimationsOf(context);

    return LayoutBuilder(
      builder: (context, outerConstraints) {
        final isCompactMobile = outerConstraints.maxWidth < 560;
        final effectivePageSize =
            isCompactMobile ? 2 : SpotlightBillboard.pageSize;
        if (_activePageSize != effectivePageSize) {
          WidgetsBinding.instance.addPostFrameCallback((_) {
            if (!mounted) return;
            setState(() {
              _activePageSize = effectivePageSize;
              final nextCount = _pageCountFor(
                widget.appState.spotlightItems.length,
                effectivePageSize,
              );
              if (nextCount > 0 && _pageIndex >= nextCount) {
                _pageIndex = 0;
              }
            });
            _syncRotationTimer();
          });
        }

        final pageCount = _pageCountFor(items.length, effectivePageSize);
        final clampedPage =
            pageCount > 0 ? _pageIndex.clamp(0, pageCount - 1) : 0;
        final start = clampedPage * effectivePageSize;
        final end = math.min(start + effectivePageSize, items.length);
        final pageItems = items.isEmpty
            ? const <SpotlightChartItem>[]
            : items.sublist(start, end);

        return MouseRegion(
          key: const Key('spotlight_billboard_hover_region'),
          onEnter: (_) => _setHovered(true),
          onExit: (_) => _setHovered(false),
          child: GestureDetector(
            key: const Key('spotlight_billboard_surface_tap'),
            behavior: HitTestBehavior.opaque,
            onTap: _handleOpenFullChart,
            child: Container(
              key: const Key('spotlight_billboard'),
              margin: const EdgeInsets.only(bottom: 18),
              clipBehavior: Clip.antiAlias,
              decoration: BoxDecoration(
                color: KaarbitTheme.surface,
                borderRadius: BorderRadius.circular(14),
                border: Border.all(color: KaarbitTheme.border),
              ),
              child: Container(
                decoration: const BoxDecoration(
                  border: Border(
                    top: BorderSide(color: KaarbitTheme.accent, width: 3),
                    left: BorderSide(color: KaarbitTheme.accent, width: 4),
                  ),
                ),
                padding: EdgeInsets.all(isCompactMobile ? 12 : 18),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: <Widget>[
                    Wrap(
                      spacing: 12,
                      runSpacing: 10,
                      alignment: WrapAlignment.spaceBetween,
                      crossAxisAlignment: WrapCrossAlignment.center,
                      children: <Widget>[
                        MouseRegion(
                          cursor: SystemMouseCursors.click,
                          child: GestureDetector(
                            key: const Key('spotlight_billboard_header_tap'),
                            behavior: HitTestBehavior.opaque,
                            onTap: _handleOpenFullChart,
                            child: Wrap(
                              spacing: 10,
                              runSpacing: 8,
                              crossAxisAlignment: WrapCrossAlignment.center,
                              children: <Widget>[
                                Text(
                                  l10n.spotlightTitle,
                                  style: KaarbitTheme.editorialDisplay(
                                    fontSize: isCompactMobile ? 22 : 28,
                                    letterSpacing: -0.9,
                                  ),
                                ),
                            Container(
                              padding: const EdgeInsets.symmetric(
                                horizontal: 10,
                                vertical: 4,
                              ),
                              decoration: BoxDecoration(
                                color: KaarbitTheme.ownedTintBg,
                                borderRadius: BorderRadius.circular(999),
                                border: Border.all(
                                  color: KaarbitTheme.ownedGreen
                                      .withValues(alpha: 0.55),
                                ),
                              ),
                              child: Row(
                                mainAxisSize: MainAxisSize.min,
                                children: <Widget>[
                                  Container(
                                    width: 7,
                                    height: 7,
                                    decoration: const BoxDecoration(
                                      color: KaarbitTheme.ownedGreen,
                                      shape: BoxShape.circle,
                                    ),
                                  ),
                                  const SizedBox(width: 6),
                                  Text(
                                    l10n.spotlightUpdatedLive,
                                    style: const TextStyle(
                                      color: KaarbitTheme.ownedTintText,
                                      fontSize: 10.5,
                                      fontWeight: FontWeight.w800,
                                      letterSpacing: 1.0,
                                    ),
                                  ),
                                ],
                              ),
                            ),
                          ],
                        ),
                      ),
                    ),
                    Wrap(
                      spacing: 10,
                      runSpacing: 8,
                      crossAxisAlignment: WrapCrossAlignment.center,
                      children: <Widget>[
                        SegmentedButton<String>(
                          key: const Key('spotlight_billboard_category_switch'),
                          segments: <ButtonSegment<String>>[
                            ButtonSegment<String>(
                              value: 'song',
                              label: Text(l10n.spotlightSongsTab),
                            ),
                            ButtonSegment<String>(
                              value: 'movie',
                              label: Text(l10n.spotlightMoviesTab),
                            ),
                          ],
                          selected: <String>{category},
                          onSelectionChanged: (sel) {
                            if (sel.isNotEmpty) {
                              widget.appState.setSpotlightCategory(sel.first);
                            }
                          },
                        ),
                        OutlinedButton.icon(
                          key: const Key('spotlight_view_full_chart_btn'),
                          onPressed: _handleOpenFullChart,
                          iconAlignment: IconAlignment.end,
                          style: OutlinedButton.styleFrom(
                            backgroundColor: KaarbitTheme.tagBgSubtle,
                            foregroundColor: KaarbitTheme.tagText,
                            side: const BorderSide(color: KaarbitTheme.hairline),
                            padding: const EdgeInsets.symmetric(
                              horizontal: 12,
                              vertical: 9,
                            ),
                          ),
                          icon: const Icon(Icons.arrow_forward_rounded, size: 16),
                          label: Text(
                            l10n.spotlightViewFullChart,
                            style: const TextStyle(
                              fontSize: 12.5,
                              fontWeight: FontWeight.w700,
                            ),
                          ),
                        ),
                      ],
                    ),
                  ],
                ),
                const SizedBox(height: 14),
                if (items.isEmpty)
                  Container(
                    padding: const EdgeInsets.symmetric(
                      vertical: 16,
                      horizontal: 14,
                    ),
                    decoration: BoxDecoration(
                      color: KaarbitTheme.card,
                      borderRadius: BorderRadius.circular(10),
                      border: Border.all(color: KaarbitTheme.hairlineSoft),
                    ),
                    child: Text(
                      l10n.spotlightEmpty,
                      style: const TextStyle(
                        color: KaarbitTheme.textMuted,
                        fontSize: 13,
                      ),
                    ),
                  )
                else ...<Widget>[
                  AnimatedSwitcher(
                    duration: reducedMotion
                        ? Duration.zero
                        : const Duration(milliseconds: 320),
                    reverseDuration: reducedMotion
                        ? Duration.zero
                        : const Duration(milliseconds: 220),
                    switchInCurve: Curves.easeOutCubic,
                    switchOutCurve: Curves.easeInCubic,
                    layoutBuilder: (currentChild, previousChildren) {
                      return Stack(
                        alignment: Alignment.topCenter,
                        children: <Widget>[
                          ...previousChildren,
                          ?currentChild,
                        ],
                      );
                    },
                    transitionBuilder: (child, animation) {
                      if (reducedMotion) return child;
                      final isIncoming = child.key ==
                          ValueKey<String>('$category-$clampedPage');
                      final offsetBegin = isIncoming
                          ? Offset(0.03 * _slideDirection, 0)
                          : Offset(-0.03 * _slideDirection, 0);
                      return FadeTransition(
                        opacity: animation,
                        child: SlideTransition(
                          position: Tween<Offset>(
                            begin: offsetBegin,
                            end: Offset.zero,
                          ).animate(animation),
                          child: child,
                        ),
                      );
                    },
                    child: KeyedSubtree(
                      key: ValueKey<String>('$category-$clampedPage'),
                      child: LayoutBuilder(
                        builder: (context, constraints) {
                          final columns = constraints.maxWidth >= 900 ? 2 : 1;
                          const spacing = 10.0;
                          final itemWidth = columns == 2
                              ? (constraints.maxWidth - spacing) / 2
                              : constraints.maxWidth;
                          return Wrap(
                            spacing: spacing,
                            runSpacing: 10,
                            children: pageItems.map((item) {
                              final isOwned =
                                  widget.appState.isPackOwned(item.packId);
                              final needsRedownload =
                                  widget.appState.needsRedownload(
                                item.packId,
                                isOwned: isOwned,
                              );
                              final canRedownload =
                                  widget.appState.canRedownloadPack(
                                item.packId,
                                sellerId: item.artistId,
                                storeId: item.artistId,
                                servingMode: item.servingMode,
                              );
                              final isDownloading = widget.appState
                                  .isFullPackDownloadingFor(item.packId);
                              return SizedBox(
                                width: itemWidth,
                                child: SpotlightChartRow(
                                  item: item,
                                  hostedLabel: l10n.spotlightHostedBadge,
                                  isOwned: isOwned,
                                  needsRedownload: needsRedownload,
                                  canRedownload: canRedownload,
                                  isDownloading: isDownloading,
                                  onTap: () => widget.onInspectPack(
                                    spotlightItemToPackItem(
                                      widget.appState,
                                      item,
                                    ),
                                  ),
                                  onPlayPreview: () =>
                                      widget.onPlayPreview(item),
                                  onToggleWishlist: () =>
                                      widget.appState.toggleWishlist(item),
                                  onRedownload: () => widget.appState
                                      .restoreAndRedownloadPack(
                                    packId: item.packId,
                                    packTitle: item.albumTitle.isNotEmpty
                                        ? item.albumTitle
                                        : item.title,
                                    artist: item.artistName,
                                    isVideo: item.isMovie,
                                    sellerId: item.artistId,
                                    storeId: item.artistId,
                                    servingMode: item.servingMode,
                                    trackIndex: item.trackIndex,
                                  ),
                                ),
                              );
                            }).toList(growable: false),
                          );
                        },
                      ),
                    ),
                  ),
                  if (pageCount > 1) ...<Widget>[
                    const SizedBox(height: 12),
                    Row(
                      children: <Widget>[
                        Text(
                          '${start + 1}–$end / ${items.length}',
                          key: const Key('spotlight_page_range_label'),
                          style: KaarbitTheme.tabularMetric(
                            fontSize: 11.5,
                            fontWeight: FontWeight.w700,
                            color: KaarbitTheme.textMuted,
                          ),
                        ),
                        if (_isHovered) ...<Widget>[
                          const SizedBox(width: 6),
                          const Tooltip(
                            message: 'Paused while hovering',
                            child: Icon(
                              Icons.pause_rounded,
                              size: 13,
                              color: KaarbitTheme.textMuted,
                            ),
                          ),
                        ],
                        const SizedBox(width: 8),
                        Expanded(
                          child: Align(
                            alignment: Alignment.centerRight,
                            child: SingleChildScrollView(
                              scrollDirection: Axis.horizontal,
                              child: Row(
                                mainAxisSize: MainAxisSize.min,
                                children: List<Widget>.generate(pageCount, (i) {
                                  final isActive = i == clampedPage;
                                  return Padding(
                                    padding: const EdgeInsets.symmetric(horizontal: 2),
                                    child: InkWell(
                                      key: Key('spotlight_page_dot_$i'),
                                      borderRadius: BorderRadius.circular(999),
                                      onTap: () => _goToPage(i),
                                      child: Padding(
                                        padding: const EdgeInsets.symmetric(
                                          horizontal: 2,
                                          vertical: 4,
                                        ),
                                        child: AnimatedContainer(
                                          duration: reducedMotion
                                              ? Duration.zero
                                              : const Duration(milliseconds: 180),
                                          width: isActive ? 16 : 6,
                                          height: 6,
                                          decoration: BoxDecoration(
                                            color: isActive
                                                ? KaarbitTheme.accentHover
                                                : KaarbitTheme.hairline,
                                            borderRadius:
                                                BorderRadius.circular(999),
                                          ),
                                        ),
                                      ),
                                    ),
                                  );
                                }),
                              ),
                            ),
                          ),
                        ),
                        const SizedBox(width: 4),
                        IconButton(
                          key: const Key('spotlight_page_prev_btn'),
                          tooltip: 'Previous',
                          visualDensity: VisualDensity.compact,
                          padding: EdgeInsets.zero,
                          constraints: const BoxConstraints(
                            minWidth: 28,
                            minHeight: 28,
                          ),
                          iconSize: 18,
                          onPressed: () => _stepPage(-1),
                          icon: const Icon(Icons.chevron_left_rounded),
                        ),
                        IconButton(
                          key: const Key('spotlight_page_next_btn'),
                          tooltip: 'Next',
                          visualDensity: VisualDensity.compact,
                          padding: EdgeInsets.zero,
                          constraints: const BoxConstraints(
                            minWidth: 28,
                            minHeight: 28,
                          ),
                          iconSize: 18,
                          onPressed: () => _stepPage(1),
                          icon: const Icon(Icons.chevron_right_rounded),
                        ),
                      ],
                    ),
                  ],
                ],
              ],
            ),
          ),
        ),
      ),
        );
      },
    );
  }
}

class SpotlightChartRow extends StatelessWidget {
  const SpotlightChartRow({
    super.key,
    required this.item,
    required this.hostedLabel,
    required this.isOwned,
    required this.needsRedownload,
    required this.canRedownload,
    required this.isDownloading,
    required this.onTap,
    required this.onPlayPreview,
    required this.onToggleWishlist,
    required this.onRedownload,
    this.keyPrefix = 'spotlight',
  });

  final SpotlightChartItem item;
  final String hostedLabel;
  final bool isOwned;
  final bool needsRedownload;
  final bool canRedownload;
  final bool isDownloading;
  final VoidCallback onTap;
  final VoidCallback onPlayPreview;
  final VoidCallback onToggleWishlist;
  final VoidCallback onRedownload;
  final String keyPrefix;

  String _movementLabel() {
    if (item.rank == 1) return '#1';
    if (item.isNew) return 'NEW';
    if (item.rankDelta > 0) return '▲ +${item.rankDelta}';
    return '';
  }

  @override
  Widget build(BuildContext context) {
    final rankText = item.rank.toString().padLeft(2, '0');
    final moveText = _movementLabel();
    final hostedBadgeKey = keyPrefix == 'spotlight'
        ? Key('kaarbit_hosted_badge_${item.packId}_${item.trackIndex}')
        : Key('${keyPrefix}_hosted_badge_${item.packId}_${item.trackIndex}');

    return Material(
      color: KaarbitTheme.card,
      borderRadius: BorderRadius.circular(10),
      child: InkWell(
        key: Key('${keyPrefix}_row_${item.packId}_${item.trackIndex}'),
        onTap: onTap,
        borderRadius: BorderRadius.circular(10),
        child: LayoutBuilder(
          builder: (context, constraints) {
            final isCompactRow = constraints.maxWidth < 460;
            final redownloadButton = (isOwned && needsRedownload)
                ? Tooltip(
                    message: canRedownload
                        ? (item.isKaarbitHosted
                            ? 'Restore & Re-download from KAARBIT Spotlight'
                            : 'Restore & Re-download')
                        : 'Creator Offline',
                    child: ElevatedButton.icon(
                      key: Key(
                        '${keyPrefix}_redownload_${item.packId}_${item.trackIndex}',
                      ),
                      onPressed: (!canRedownload || isDownloading)
                          ? null
                          : onRedownload,
                      style: KaarbitTheme.primaryCtaStyle(
                        padding: const EdgeInsets.symmetric(
                          horizontal: 10,
                          vertical: 6,
                        ),
                      ),
                      icon: const Icon(Icons.cloud_download_rounded, size: 14),
                      label: Text(
                        isDownloading ? 'Downloading...' : 'Re-download',
                        style: const TextStyle(fontSize: 11),
                      ),
                    ),
                  )
                : null;
            final playButton = IconButton(
              key: Key('${keyPrefix}_play_${item.packId}_${item.trackIndex}'),
              tooltip: 'Preview',
              onPressed: onPlayPreview,
              visualDensity:
                  isCompactRow ? VisualDensity.compact : VisualDensity.standard,
              icon: const Icon(
                Icons.play_circle_filled_rounded,
                color: KaarbitTheme.accentHover,
                size: 26,
              ),
            );
            final wishlistButton = OutlinedButton.icon(
              key: Key(
                '${keyPrefix}_wishlist_${item.packId}_${item.trackIndex}',
              ),
              onPressed: onToggleWishlist,
              style: OutlinedButton.styleFrom(
                backgroundColor: item.isWishlisted
                    ? KaarbitTheme.accent
                    : Colors.transparent,
                foregroundColor: item.isWishlisted
                    ? KaarbitTheme.textOnAccent
                    : KaarbitTheme.textPrimary,
                padding:
                    const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
                minimumSize: const Size(0, 32),
              ),
              icon: Icon(
                item.isWishlisted
                    ? Icons.favorite_rounded
                    : Icons.favorite_border_rounded,
                size: 15,
              ),
              label: Text(
                '${item.wishlistCount}',
                style: const TextStyle(
                  fontSize: 11.5,
                  fontWeight: FontWeight.w800,
                ),
              ),
            );

            final infoColumn = Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                mainAxisSize: MainAxisSize.min,
                children: <Widget>[
                  Text(
                    item.title,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: const TextStyle(
                      color: KaarbitTheme.textPrimary,
                      fontWeight: FontWeight.w800,
                      fontSize: 13.5,
                    ),
                  ),
                  const SizedBox(height: 2),
                  Text(
                    '${item.artistName} • ${KaarbitTheme.formatUsdCents(item.priceCents)}',
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: const TextStyle(
                      color: KaarbitTheme.textMuted,
                      fontSize: 11.5,
                    ),
                  ),
                  if (moveText.isNotEmpty ||
                      item.isKaarbitHosted ||
                      (isOwned && !needsRedownload)) ...<Widget>[
                    const SizedBox(height: 5),
                    Wrap(
                      spacing: 6,
                      runSpacing: 4,
                      children: <Widget>[
                        if (moveText.isNotEmpty)
                          Container(
                            padding: const EdgeInsets.symmetric(
                              horizontal: 7,
                              vertical: 2,
                            ),
                            decoration: BoxDecoration(
                              color: KaarbitTheme.ownedGreen
                                  .withValues(alpha: 0.14),
                              borderRadius: BorderRadius.circular(999),
                              border: Border.all(
                                color: KaarbitTheme.ownedGreen
                                    .withValues(alpha: 0.5),
                              ),
                            ),
                            child: Text(
                              moveText,
                              style: const TextStyle(
                                color: KaarbitTheme.ownedGreen,
                                fontSize: 10,
                                fontWeight: FontWeight.w800,
                              ),
                            ),
                          ),
                        if (item.isKaarbitHosted)
                          Container(
                            key: hostedBadgeKey,
                            padding: const EdgeInsets.symmetric(
                              horizontal: 7,
                              vertical: 2,
                            ),
                            decoration: BoxDecoration(
                              color: KaarbitTheme.accent,
                              borderRadius: BorderRadius.circular(4),
                            ),
                            child: Text(
                              hostedLabel,
                              style: const TextStyle(
                                color: KaarbitTheme.textOnAccent,
                                fontSize: 10,
                                fontWeight: FontWeight.w900,
                                letterSpacing: 0.5,
                              ),
                            ),
                          ),
                        if (isOwned && !needsRedownload)
                          Container(
                            padding: const EdgeInsets.symmetric(
                              horizontal: 7,
                              vertical: 2,
                            ),
                            decoration: BoxDecoration(
                              color: KaarbitTheme.ownedTintBg,
                              borderRadius: BorderRadius.circular(999),
                              border: Border.all(
                                color: KaarbitTheme.ownedGreen
                                    .withValues(alpha: 0.55),
                              ),
                            ),
                            child: const Text(
                              'OWNED',
                              style: TextStyle(
                                color: KaarbitTheme.ownedTintText,
                                fontSize: 9.5,
                                fontWeight: FontWeight.w800,
                              ),
                            ),
                          ),
                      ],
                    ),
                  ],
                ],
              ),
            );

            return Container(
              padding: EdgeInsets.symmetric(
                horizontal: isCompactRow ? 10 : 12,
                vertical: 10,
              ),
              decoration: BoxDecoration(
                borderRadius: BorderRadius.circular(10),
                border: Border.all(color: KaarbitTheme.hairlineSoft),
              ),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                mainAxisSize: MainAxisSize.min,
                children: <Widget>[
                  Row(
                    children: <Widget>[
                      SizedBox(
                        width: isCompactRow ? 32 : 40,
                        child: Text(
                          rankText,
                          textAlign: TextAlign.center,
                          style: KaarbitTheme.editorialDisplay(
                            fontSize: isCompactRow ? 24 : 30,
                            letterSpacing: -1.4,
                            color: KaarbitTheme.textPrimary,
                          ),
                        ),
                      ),
                      const SizedBox(width: 8),
                      ClipRRect(
                        borderRadius: BorderRadius.circular(6),
                        child: SizedBox(
                          width: isCompactRow ? 40 : 44,
                          height: isCompactRow ? 40 : 44,
                          child: CoverArtwork(
                            coverArtB64: item.coverArtB64,
                            isVideo: item.isMovie,
                          ),
                        ),
                      ),
                      const SizedBox(width: 10),
                      infoColumn,
                      if (!isCompactRow && redownloadButton != null) ...<Widget>[
                        redownloadButton,
                        const SizedBox(width: 6),
                      ],
                      playButton,
                      if (!isCompactRow) wishlistButton,
                    ],
                  ),
                  if (isCompactRow) ...<Widget>[
                    const SizedBox(height: 8),
                    Wrap(
                      alignment: WrapAlignment.end,
                      spacing: 8,
                      runSpacing: 6,
                      crossAxisAlignment: WrapCrossAlignment.center,
                      children: <Widget>[
                        ?redownloadButton,
                        wishlistButton,
                      ],
                    ),
                  ],
                ],
              ),
            );
          },
        ),
      ),
    );
  }
}
