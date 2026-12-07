import 'package:material_ui/material_ui.dart';

import '../theme/kaarbit_theme.dart';
import 'cover_artwork.dart';

/// Smooth custom page route with fade + subtle vertical slide (`Curves.easeOutCubic`).
class KaarbitPageRoute<T> extends PageRouteBuilder<T> {
  KaarbitPageRoute({
    required WidgetBuilder builder,
    super.settings,
  }) : super(
          transitionDuration: const Duration(milliseconds: 260),
          reverseTransitionDuration: const Duration(milliseconds: 210),
          pageBuilder: (context, animation, secondaryAnimation) =>
              builder(context),
          transitionsBuilder: (context, animation, secondaryAnimation, child) {
            final curved = CurvedAnimation(
              parent: animation,
              curve: Curves.easeOutCubic,
              reverseCurve: Curves.easeInCubic,
            );
            return FadeTransition(
              opacity: curved,
              child: SlideTransition(
                position: Tween<Offset>(
                  begin: const Offset(0, 0.03),
                  end: Offset.zero,
                ).animate(curved),
                child: child,
              ),
            );
          },
        );
}

/// Tactile hover-elevated card with smooth 1.02x scale and warm-mayonnaise border glow.
class HoverLiftCard extends StatefulWidget {
  const HoverLiftCard({
    super.key,
    required this.child,
    this.onTap,
    this.borderRadius = 14,
    this.backgroundColor = KaarbitTheme.card,
    this.hoverScale = 1.02,
    this.padding,
    this.clipBehavior = Clip.antiAlias,
  });

  final Widget child;
  final VoidCallback? onTap;
  final double borderRadius;
  final Color backgroundColor;
  final double hoverScale;
  final EdgeInsetsGeometry? padding;
  final Clip clipBehavior;

  @override
  State<HoverLiftCard> createState() => _HoverLiftCardState();
}

class _HoverLiftCardState extends State<HoverLiftCard> {
  bool _hovered = false;

  @override
  Widget build(BuildContext context) {
    final radius = BorderRadius.circular(widget.borderRadius);
    return MouseRegion(
      cursor: widget.onTap != null
          ? SystemMouseCursors.click
          : SystemMouseCursors.basic,
      onEnter: (_) => setState(() => _hovered = true),
      onExit: (_) => setState(() => _hovered = false),
      child: AnimatedScale(
        scale: _hovered ? widget.hoverScale : 1.0,
        duration: const Duration(milliseconds: 180),
        curve: Curves.easeOutCubic,
        child: AnimatedContainer(
          duration: const Duration(milliseconds: 180),
          curve: Curves.easeOutCubic,
          decoration: BoxDecoration(
            color: _hovered
                ? Color.alphaBlend(
                    KaarbitTheme.textPrimary.withValues(alpha: 0.03),
                    widget.backgroundColor,
                  )
                : widget.backgroundColor,
            borderRadius: radius,
            border: Border.all(
              color: _hovered ? KaarbitTheme.hoverGlow : KaarbitTheme.border,
              width: _hovered ? 1.25 : 1.0,
            ),
            boxShadow: _hovered
                ? <BoxShadow>[
                    BoxShadow(
                      color: Colors.black.withValues(alpha: 0.42),
                      blurRadius: 22,
                      offset: const Offset(0, 10),
                    ),
                    BoxShadow(
                      color: KaarbitTheme.textPrimary.withValues(alpha: 0.06),
                      blurRadius: 12,
                      spreadRadius: 0.5,
                    ),
                  ]
                : <BoxShadow>[
                    BoxShadow(
                      color: Colors.black.withValues(alpha: 0.18),
                      blurRadius: 8,
                      offset: const Offset(0, 3),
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

/// Crisp live presence pulse indicator (halo ring + bright core, pumpAndSettle-safe).
class LivePulseDot extends StatelessWidget {
  const LivePulseDot({
    super.key,
    this.size = 10,
    this.color = KaarbitTheme.ownedGreen,
  });

  final double size;
  final Color color;

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      width: size * 1.8,
      height: size * 1.8,
      child: Stack(
        alignment: Alignment.center,
        children: <Widget>[
          Container(
            width: size * 1.8,
            height: size * 1.8,
            decoration: BoxDecoration(
              color: color.withValues(alpha: 0.22),
              shape: BoxShape.circle,
            ),
          ),
          Container(
            width: size,
            height: size,
            decoration: BoxDecoration(
              color: color,
              shape: BoxShape.circle,
              boxShadow: <BoxShadow>[
                BoxShadow(
                  color: color.withValues(alpha: 0.65),
                  blurRadius: 6,
                ),
              ],
            ),
          ),
        ],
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
    final parts = trimmed.split(RegExp(r'\s+')).where((p) => p.isNotEmpty).toList();
    if (parts.length >= 2) {
      return '${parts[0][0]}${parts[1][0]}'.toUpperCase();
    }
    return trimmed.substring(0, trimmed.length >= 2 ? 2 : 1).toUpperCase();
  }

  @override
  Widget build(BuildContext context) {
    final hasImage = storeIconB64.trim().isNotEmpty || avatarUrl.trim().isNotEmpty;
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
