import 'package:material_ui/material_ui.dart';

import '../theme/kaarbit_theme.dart';
import '../theme/motion.dart';

/// Netflix-style horizontal rail with hidden scrollbars, smooth left/right
/// edge gradient fades, and hover-revealed chevron scroll buttons (`<` / `>`).
class NetflixHorizontalRail extends StatefulWidget {
  const NetflixHorizontalRail({
    super.key,
    required this.railId,
    required this.height,
    required this.itemCount,
    required this.itemBuilder,
    this.itemSpacing = 14,
    this.padding = EdgeInsets.zero,
  });

  final String railId;
  final double height;
  final int itemCount;
  final IndexedWidgetBuilder itemBuilder;
  final double itemSpacing;
  final EdgeInsetsGeometry padding;

  @override
  State<NetflixHorizontalRail> createState() => _NetflixHorizontalRailState();
}

class _NetflixHorizontalRailState extends State<NetflixHorizontalRail> {
  final ScrollController _scrollController = ScrollController();
  bool _hovered = false;
  bool _canScrollLeft = false;
  bool _canScrollRight = false;

  @override
  void initState() {
    super.initState();
    _scrollController.addListener(_updateScrollEdges);
    WidgetsBinding.instance.addPostFrameCallback((_) => _updateScrollEdges());
  }

  @override
  void didUpdateWidget(covariant NetflixHorizontalRail oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.itemCount != widget.itemCount) {
      WidgetsBinding.instance.addPostFrameCallback((_) => _updateScrollEdges());
    }
  }

  @override
  void dispose() {
    _scrollController.removeListener(_updateScrollEdges);
    _scrollController.dispose();
    super.dispose();
  }

  void _updateScrollEdges() {
    if (!mounted || !_scrollController.hasClients) return;
    final pos = _scrollController.position;
    final nextLeft = pos.pixels > 4.0;
    final nextRight = pos.maxScrollExtent > pos.pixels + 4.0;
    if (nextLeft != _canScrollLeft || nextRight != _canScrollRight) {
      setState(() {
        _canScrollLeft = nextLeft;
        _canScrollRight = nextRight;
      });
    }
  }

  Future<void> _scrollByViewport(double direction) async {
    if (!_scrollController.hasClients) return;
    final pos = _scrollController.position;
    final step = (pos.viewportDimension * 0.75).clamp(240.0, 960.0);
    final target = (pos.pixels + direction * step).clamp(
      0.0,
      pos.maxScrollExtent,
    );
    await _scrollController.animateTo(
      target,
      duration: const Duration(milliseconds: 320),
      curve: Curves.easeOutCubic,
    );
  }

  @override
  Widget build(BuildContext context) {
    final reduced = KaarbitMotion.isReducedMotion(context);
    final chevronDuration =
        reduced ? Duration.zero : const Duration(milliseconds: 160);

    return MouseRegion(
      onEnter: (_) {
        _updateScrollEdges();
        setState(() => _hovered = true);
      },
      onExit: (_) => setState(() => _hovered = false),
      child: SizedBox(
        height: widget.height,
        child: Stack(
          children: <Widget>[
            ScrollConfiguration(
              behavior: ScrollConfiguration.of(context).copyWith(
                scrollbars: false,
              ),
              child: ListView.separated(
                controller: _scrollController,
                padding: widget.padding,
                scrollDirection: Axis.horizontal,
                itemCount: widget.itemCount,
                separatorBuilder: (_, _) => SizedBox(width: widget.itemSpacing),
                itemBuilder: widget.itemBuilder,
              ),
            ),
            if (_canScrollLeft)
              Positioned(
                left: 0,
                top: 0,
                bottom: 0,
                width: 44,
                child: IgnorePointer(
                  child: DecoratedBox(
                    decoration: BoxDecoration(
                      gradient: LinearGradient(
                        begin: Alignment.centerLeft,
                        end: Alignment.centerRight,
                        colors: <Color>[
                          KaarbitTheme.canvas,
                          KaarbitTheme.canvas.withValues(alpha: 0.0),
                        ],
                      ),
                    ),
                  ),
                ),
              ),
            if (_canScrollRight)
              Positioned(
                right: 0,
                top: 0,
                bottom: 0,
                width: 44,
                child: IgnorePointer(
                  child: DecoratedBox(
                    decoration: BoxDecoration(
                      gradient: LinearGradient(
                        begin: Alignment.centerRight,
                        end: Alignment.centerLeft,
                        colors: <Color>[
                          KaarbitTheme.canvas,
                          KaarbitTheme.canvas.withValues(alpha: 0.0),
                        ],
                      ),
                    ),
                  ),
                ),
              ),
            if (_canScrollLeft)
              Positioned(
                left: 6,
                top: 0,
                bottom: 0,
                child: Center(
                  child: AnimatedOpacity(
                    opacity: _hovered ? 1.0 : 0.0,
                    duration: chevronDuration,
                    child: IgnorePointer(
                      ignoring: !_hovered,
                      child: _RailChevronButton(
                        key: Key('rail_chevron_left_${widget.railId}'),
                        icon: Icons.chevron_left_rounded,
                        tooltip: 'Scroll left',
                        onPressed: () => _scrollByViewport(-1.0),
                      ),
                    ),
                  ),
                ),
              ),
            if (_canScrollRight)
              Positioned(
                right: 6,
                top: 0,
                bottom: 0,
                child: Center(
                  child: AnimatedOpacity(
                    opacity: _hovered ? 1.0 : 0.0,
                    duration: chevronDuration,
                    child: IgnorePointer(
                      ignoring: !_hovered,
                      child: _RailChevronButton(
                        key: Key('rail_chevron_right_${widget.railId}'),
                        icon: Icons.chevron_right_rounded,
                        tooltip: 'Scroll right',
                        onPressed: () => _scrollByViewport(1.0),
                      ),
                    ),
                  ),
                ),
              ),
          ],
        ),
      ),
    );
  }
}

class _RailChevronButton extends StatelessWidget {
  const _RailChevronButton({
    super.key,
    required this.icon,
    required this.tooltip,
    required this.onPressed,
  });

  final IconData icon;
  final String tooltip;
  final VoidCallback onPressed;

  @override
  Widget build(BuildContext context) {
    return Material(
      color: KaarbitTheme.surface.withValues(alpha: 0.92),
      shape: const CircleBorder(
        side: BorderSide(color: KaarbitTheme.activeBorder),
      ),
      elevation: 6,
      child: InkWell(
        customBorder: const CircleBorder(),
        onTap: onPressed,
        child: Tooltip(
          message: tooltip,
          child: SizedBox(
            width: 36,
            height: 36,
            child: Icon(
              icon,
              size: 22,
              color: KaarbitTheme.textPrimary,
            ),
          ),
        ),
      ),
    );
  }
}
