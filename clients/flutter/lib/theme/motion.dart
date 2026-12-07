import 'dart:async';
import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../widgets/cover_artwork.dart';
import 'kaarbit_theme.dart';

/// Centralized Pass 13 animation & motion system for 60fps+ tactile physics.
class KaarbitMotion {
  KaarbitMotion._();

  static const Duration pageForwardDuration = Duration(milliseconds: 240);
  static const Duration pageReverseDuration = Duration(milliseconds: 180);
  static const Curve pageCurve = Curves.easeOutCubic;

  static const Duration hoverDuration = Duration(milliseconds: 160);
  static const Curve hoverCurve = Curves.easeOutQuart;

  static const Duration staggerStep = Duration(milliseconds: 35);
  static const Duration staggerMaxDelay = Duration(milliseconds: 300);

  static const Duration livePulseDuration = Duration(milliseconds: 1800);
  static const Duration playerCrossfadeDuration = Duration(milliseconds: 220);

  /// Allows unit/widget tests to explicitly exercise the repeating pulse
  /// controller while keeping `pumpAndSettle()` safe in general UI tests.
  static bool forcePulseInTests = false;

  static bool get _isTestBinding {
    final name = WidgetsBinding.instance.runtimeType.toString();
    return name.contains('TestWidgetsFlutterBinding') ||
        name.contains('AutomatedTestWidgetsFlutterBinding');
  }

  static bool isReducedMotion(BuildContext context) {
    return MediaQuery.disableAnimationsOf(context);
  }

  static bool shouldRepeatPulse(BuildContext context) {
    if (isReducedMotion(context)) return false;
    if (_isTestBinding && !forcePulseInTests) return false;
    return true;
  }

  static Duration staggerDelayForIndex(int index) {
    final clampedMs = math.min(
      math.max(0, index) * staggerStep.inMilliseconds,
      staggerMaxDelay.inMilliseconds,
    );
    return Duration(milliseconds: clampedMs);
  }

  /// Shared `AnimatedSwitcher` transition for sidebar tab changes.
  static Widget tabTransitionBuilder(
    Widget child,
    Animation<double> animation,
    BuildContext context,
  ) {
    if (isReducedMotion(context)) {
      return child;
    }
    final curved = CurvedAnimation(
      parent: animation,
      curve: pageCurve,
      reverseCurve: Curves.easeInCubic,
    );
    return FadeTransition(
      opacity: curved,
      child: SlideTransition(
        position: Tween<Offset>(
          begin: const Offset(0, 0.025),
          end: Offset.zero,
        ).animate(curved),
        child: child,
      ),
    );
  }
}

/// Smooth custom page route with `240ms`/`180ms` fade + subtle vertical slide.
class KaarbitPageRoute<T> extends PageRouteBuilder<T> {
  KaarbitPageRoute({
    required WidgetBuilder builder,
    super.settings,
  }) : super(
          transitionDuration: KaarbitMotion.pageForwardDuration,
          reverseTransitionDuration: KaarbitMotion.pageReverseDuration,
          pageBuilder: (context, animation, secondaryAnimation) =>
              builder(context),
          transitionsBuilder: (context, animation, secondaryAnimation, child) {
            if (KaarbitMotion.isReducedMotion(context)) {
              return child;
            }
            final curved = CurvedAnimation(
              parent: animation,
              curve: KaarbitMotion.pageCurve,
              reverseCurve: Curves.easeInCubic,
            );
            return FadeTransition(
              opacity: curved,
              child: SlideTransition(
                position: Tween<Offset>(
                  begin: const Offset(0, 0.025),
                  end: Offset.zero,
                ).animate(curved),
                child: child,
              ),
            );
          },
        );
}

/// Tactile hover-elevated card with `1.0 -> 1.025` scale, `160ms` `easeOutQuart`,
/// soft dark lift shadow, and border brightening from 12% to 45% `#F4EEDB`.
class HoverLiftCard extends StatefulWidget {
  const HoverLiftCard({
    super.key,
    required this.child,
    this.onTap,
    this.borderRadius = 14,
    this.backgroundColor = KaarbitTheme.card,
    this.hoverScale = 1.025,
    this.padding,
    this.clipBehavior = Clip.antiAlias,
    this.selected = false,
  });

  final Widget child;
  final VoidCallback? onTap;
  final double borderRadius;
  final Color backgroundColor;
  final double hoverScale;
  final EdgeInsetsGeometry? padding;
  final Clip clipBehavior;
  final bool selected;

  @override
  State<HoverLiftCard> createState() => _HoverLiftCardState();
}

class _HoverLiftCardState extends State<HoverLiftCard> {
  bool _hovered = false;

  @override
  Widget build(BuildContext context) {
    final reduced = KaarbitMotion.isReducedMotion(context);
    final radius = BorderRadius.circular(widget.borderRadius);
    final active = _hovered || widget.selected;
    final targetScale = (!reduced && _hovered) ? widget.hoverScale : 1.0;

    return MouseRegion(
      cursor: widget.onTap != null
          ? SystemMouseCursors.click
          : SystemMouseCursors.basic,
      onEnter: (_) => setState(() => _hovered = true),
      onExit: (_) => setState(() => _hovered = false),
      child: AnimatedScale(
        scale: targetScale,
        duration: reduced ? Duration.zero : KaarbitMotion.hoverDuration,
        curve: KaarbitMotion.hoverCurve,
        child: AnimatedContainer(
          duration: reduced ? Duration.zero : KaarbitMotion.hoverDuration,
          curve: KaarbitMotion.hoverCurve,
          decoration: BoxDecoration(
            color: _hovered
                ? KaarbitTheme.elevated
                : widget.backgroundColor,
            borderRadius: radius,
            border: Border.all(
              color: active ? KaarbitTheme.hoverGlow : KaarbitTheme.border,
              width: active ? 1.35 : 1.0,
            ),
            boxShadow: _hovered
                ? <BoxShadow>[
                    BoxShadow(
                      color: Colors.black.withValues(alpha: 0.48),
                      blurRadius: 22,
                      offset: const Offset(0, 10),
                    ),
                    BoxShadow(
                      color: KaarbitTheme.textPrimary.withValues(alpha: 0.05),
                      blurRadius: 10,
                      spreadRadius: 0.5,
                    ),
                  ]
                : <BoxShadow>[
                    BoxShadow(
                      color: Colors.black.withValues(alpha: 0.16),
                      blurRadius: 6,
                      offset: const Offset(0, 2),
                    ),
                  ],
          ),
          clipBehavior: widget.clipBehavior,
          child: Material(
            type: MaterialType.transparency,
            child: InkWell(
              borderRadius: radius,
              hoverColor: Colors.transparent,
              splashColor: KaarbitTheme.textPrimary.withValues(alpha: 0.08),
              onTap: widget.onTap,
              child: widget.padding != null
                  ? Padding(padding: widget.padding!, child: widget.child)
                  : widget.child,
            ),
          ),
        ),
      ),
    );
  }
}

/// Staggered fade + slide entrance (`35ms` per item, capped at `300ms`).
class StaggeredEntrance extends StatefulWidget {
  const StaggeredEntrance({
    super.key,
    required this.index,
    required this.child,
  });

  final int index;
  final Widget child;

  @override
  State<StaggeredEntrance> createState() => _StaggeredEntranceState();
}

class _StaggeredEntranceState extends State<StaggeredEntrance>
    with SingleTickerProviderStateMixin {
  late final AnimationController _controller;
  late final Animation<double> _opacity;
  late final Animation<Offset> _slide;
  Timer? _delayTimer;
  bool _started = false;

  @override
  void initState() {
    super.initState();
    _controller = AnimationController(
      vsync: this,
      duration: KaarbitMotion.pageForwardDuration,
    );
    final curved = CurvedAnimation(
      parent: _controller,
      curve: KaarbitMotion.pageCurve,
    );
    _opacity = Tween<double>(begin: 0.0, end: 1.0).animate(curved);
    _slide = Tween<Offset>(
      begin: const Offset(0, 0.04),
      end: Offset.zero,
    ).animate(curved);
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    if (_started) return;
    _started = true;

    if (KaarbitMotion.isReducedMotion(context)) {
      _controller.value = 1.0;
      return;
    }

    final delay = KaarbitMotion.staggerDelayForIndex(widget.index);
    if (delay == Duration.zero) {
      _controller.forward();
    } else {
      _delayTimer = Timer(delay, () {
        if (mounted) {
          _controller.forward();
        }
      });
    }
  }

  @override
  void dispose() {
    _delayTimer?.cancel();
    _controller.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    if (KaarbitMotion.isReducedMotion(context)) {
      return widget.child;
    }
    return FadeTransition(
      opacity: _opacity,
      child: SlideTransition(
        position: _slide,
        child: widget.child,
      ),
    );
  }
}

/// Smooth `1.8s` breathing pulse indicator for `LIVE` store dots.
class LivePulseDot extends StatefulWidget {
  const LivePulseDot({
    super.key,
    this.size = 10,
    this.color = KaarbitTheme.ownedGreen,
  });

  final double size;
  final Color color;

  @override
  State<LivePulseDot> createState() => _LivePulseDotState();
}

class _LivePulseDotState extends State<LivePulseDot>
    with SingleTickerProviderStateMixin {
  late final AnimationController _controller;

  @override
  void initState() {
    super.initState();
    _controller = AnimationController(
      vsync: this,
      duration: KaarbitMotion.livePulseDuration,
    );
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    if (KaarbitMotion.shouldRepeatPulse(context)) {
      if (!_controller.isAnimating) {
        _controller.repeat(reverse: true);
      }
    } else {
      if (_controller.isAnimating) {
        _controller.stop();
      }
      _controller.value = 1.0;
    }
  }

  @override
  void dispose() {
    _controller.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      width: widget.size * 1.9,
      height: widget.size * 1.9,
      child: AnimatedBuilder(
        animation: _controller,
        builder: (context, _) {
          final t = _controller.value;
          final haloScale = 0.90 + (0.30 * t);
          final dotOpacity = 0.65 + (0.35 * t);
          return Stack(
            alignment: Alignment.center,
            children: <Widget>[
              Transform.scale(
                scale: haloScale,
                child: Container(
                  width: widget.size * 1.8,
                  height: widget.size * 1.8,
                  decoration: BoxDecoration(
                    color: widget.color.withValues(alpha: 0.24 * t),
                    shape: BoxShape.circle,
                  ),
                ),
              ),
              Opacity(
                opacity: dotOpacity,
                child: Container(
                  width: widget.size,
                  height: widget.size,
                  decoration: BoxDecoration(
                    color: widget.color,
                    shape: BoxShape.circle,
                    boxShadow: <BoxShadow>[
                      BoxShadow(
                        color: widget.color.withValues(alpha: 0.65),
                        blurRadius: 6,
                      ),
                    ],
                  ),
                ),
              ),
            ],
          );
        },
      ),
    );
  }
}

/// Sidebar navigation item wrapper that slides `4px` right and brightens on hover.
class SidebarNavMotionItem extends StatefulWidget {
  const SidebarNavMotionItem({
    super.key,
    required this.selected,
    required this.onTap,
    required this.builder,
  });

  final bool selected;
  final VoidCallback onTap;
  final Widget Function(BuildContext context, bool hovered) builder;

  @override
  State<SidebarNavMotionItem> createState() => _SidebarNavMotionItemState();
}

class _SidebarNavMotionItemState extends State<SidebarNavMotionItem> {
  bool _hovered = false;

  @override
  Widget build(BuildContext context) {
    final reduced = KaarbitMotion.isReducedMotion(context);
    final shift = (!reduced && _hovered && !widget.selected) ? 4.0 : 0.0;
    return MouseRegion(
      cursor: SystemMouseCursors.click,
      onEnter: (_) => setState(() => _hovered = true),
      onExit: (_) => setState(() => _hovered = false),
      child: GestureDetector(
        behavior: HitTestBehavior.opaque,
        onTap: widget.onTap,
        child: AnimatedPadding(
          duration: reduced ? Duration.zero : KaarbitMotion.hoverDuration,
          curve: KaarbitMotion.hoverCurve,
          padding: EdgeInsets.only(left: shift),
          child: widget.builder(context, _hovered),
        ),
      ),
    );
  }
}

/// Creator store avatar with optional Hero transition & live pulse dot.
class StoreAvatar extends StatelessWidget {
  const StoreAvatar({
    super.key,
    required this.storeName,
    this.storeIconB64 = '',
    this.avatarUrl = '',
    this.size = 48,
    this.showLiveDot = true,
    this.heroTag,
  });

  final String storeName;
  final String storeIconB64;
  final String avatarUrl;
  final double size;
  final bool showLiveDot;
  final String? heroTag;

  String get _initials {
    final trimmed = storeName.trim();
    if (trimmed.isEmpty) return 'K';
    final parts =
        trimmed.split(RegExp(r'\s+')).where((p) => p.isNotEmpty).toList();
    if (parts.length >= 2) {
      return '${parts[0][0]}${parts[1][0]}'.toUpperCase();
    }
    return trimmed.substring(0, trimmed.length >= 2 ? 2 : 1).toUpperCase();
  }

  @override
  Widget build(BuildContext context) {
    final hasImage =
        storeIconB64.trim().isNotEmpty || avatarUrl.trim().isNotEmpty;
    Widget avatarBody = Container(
      width: size,
      height: size,
      decoration: BoxDecoration(
        color: KaarbitTheme.elevated,
        borderRadius: BorderRadius.circular(size * 0.26),
        border: Border.all(color: KaarbitTheme.activeBorder),
      ),
      clipBehavior: Clip.antiAlias,
      child: hasImage
          ? CoverArtwork(
              coverArtB64: storeIconB64,
              coverUrl: avatarUrl,
              aspectRatio: 1.0,
              borderRadius: size * 0.24,
            )
          : Center(
              child: Text(
                _initials,
                style: TextStyle(
                  color: KaarbitTheme.textPrimary,
                  fontSize: size * 0.36,
                  fontWeight: FontWeight.w900,
                  letterSpacing: -0.5,
                ),
              ),
            ),
    );

    if (heroTag != null && heroTag!.isNotEmpty) {
      avatarBody = Hero(tag: heroTag!, child: avatarBody);
    }

    if (!showLiveDot) return avatarBody;

    return SizedBox(
      width: size + 4,
      height: size + 4,
      child: Stack(
        clipBehavior: Clip.none,
        children: <Widget>[
          avatarBody,
          Positioned(
            right: -2,
            bottom: -2,
            child: Container(
              padding: const EdgeInsets.all(2),
              decoration: const BoxDecoration(
                color: KaarbitTheme.surface,
                shape: BoxShape.circle,
              ),
              child: LivePulseDot(size: size >= 56 ? 9 : 7),
            ),
          ),
        ],
      ),
    );
  }
}
