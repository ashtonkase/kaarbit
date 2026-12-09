import 'dart:io';
import 'dart:math' as math;
import 'dart:ui' as ui;

import 'package:file_picker/file_picker.dart';
import 'package:flutter/rendering.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:path_provider/path_provider.dart';

import '../l10n/app_localizations.dart';
import '../models/milestone_models.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';

class MilestoneCelebrationOverlay extends StatefulWidget {
  const MilestoneCelebrationOverlay({
    super.key,
    required this.appState,
  });

  final AppState appState;

  @override
  State<MilestoneCelebrationOverlay> createState() =>
      _MilestoneCelebrationOverlayState();
}

class _MilestoneCelebrationOverlayState
    extends State<MilestoneCelebrationOverlay>
    with SingleTickerProviderStateMixin {
  final GlobalKey _shareCardKey = GlobalKey();
  late final AnimationController _particleCtrl;
  bool _muted = false;
  bool _savingCard = false;
  String? _saveFeedback;
  String _lastChimedId = '';

  @override
  void initState() {
    super.initState();
    _particleCtrl = AnimationController(
      vsync: this,
      duration: const Duration(milliseconds: 2800),
    );
  }

  @override
  void dispose() {
    _particleCtrl.dispose();
    super.dispose();
  }

  void _maybePlayChime(CreatorMilestone milestone) {
    if (_muted || _lastChimedId == milestone.id) return;
    _lastChimedId = milestone.id;
    SystemSound.play(SystemSoundType.alert);
  }

  Future<void> _saveShareCardPng(CreatorMilestone milestone) async {
    if (_savingCard) return;
    setState(() {
      _savingCard = true;
      _saveFeedback = null;
    });
    try {
      final boundary = _shareCardKey.currentContext?.findRenderObject()
          as RenderRepaintBoundary?;
      if (boundary == null) {
        throw StateError('Share card is not ready yet.');
      }
      final ui.Image image = await boundary.toImage(pixelRatio: 2.0);
      final ByteData? byteData =
          await image.toByteData(format: ui.ImageByteFormat.png);
      if (byteData == null) {
        throw StateError('Failed to encode share card PNG.');
      }
      final pngBytes = byteData.buffer.asUint8List();
      final fileName = 'kaarbit_${milestone.milestoneKey.toLowerCase()}.png';
      Uri? savedUri;
      String? fallbackPath;
      try {
        savedUri = await FilePicker.saveFile(
          dialogTitle: 'Save KAARBIT Milestone Share Card',
          fileName: fileName,
          mimeType: 'image/png',
          bytes: pngBytes,
        );
      } catch (_) {
        final docsDir = await getApplicationDocumentsDirectory();
        final outFile = File('${docsDir.path}${Platform.pathSeparator}$fileName');
        await outFile.writeAsBytes(pngBytes, flush: true);
        fallbackPath = outFile.path;
      }
      if (!mounted) return;
      setState(() {
        _saveFeedback = (savedUri == null && fallbackPath == null)
            ? null
            : (fallbackPath != null
                ? 'Saved share card PNG to $fallbackPath'
                : 'Saved share card PNG!');
      });
    } catch (e) {
      if (!mounted) return;
      setState(() => _saveFeedback = 'Could not save PNG: $e');
    } finally {
      if (mounted) {
        setState(() => _savingCard = false);
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final milestone = widget.appState.activeCelebrationMilestone;
    if (milestone == null) {
      if (_particleCtrl.isAnimating) {
        _particleCtrl.stop();
      }
      return const SizedBox.shrink();
    }

    final disableAnimations = MediaQuery.disableAnimationsOf(context);
    if (!disableAnimations) {
      if (!_particleCtrl.isAnimating) {
        _particleCtrl.repeat();
      }
      _maybePlayChime(milestone);
    }

    final l10n = AppLocalizations.of(context);
    final artistName =
        widget.appState.session?.displayName ?? 'KAARBIT Creator';
    final shareLink = milestone.packId.isNotEmpty
        ? 'store.kaarbit.ng/?spotlight=1&pack=${milestone.packId}'
        : 'store.kaarbit.ng';

    return Positioned.fill(
      child: Material(
        key: const Key('milestone_celebration_overlay'),
        color: KaarbitTheme.canvas.withValues(alpha: 0.92),
        child: Stack(
          children: <Widget>[
            if (!disableAnimations)
              Positioned.fill(
                child: IgnorePointer(
                  child: AnimatedBuilder(
                    animation: _particleCtrl,
                    builder: (context, _) {
                      return CustomPaint(
                        painter: _EmberParticlePainter(
                          progress: _particleCtrl.value,
                        ),
                      );
                    },
                  ),
                ),
              ),
            Center(
              child: SafeArea(
                child: LayoutBuilder(
                  builder: (context, constraints) {
                    final isCompact = constraints.maxWidth < 420;
                    return SingleChildScrollView(
                      padding: EdgeInsets.all(isCompact ? 16 : 24),
                      child: ConstrainedBox(
                        constraints: const BoxConstraints(maxWidth: 640),
                        child: Column(
                          mainAxisSize: MainAxisSize.min,
                          children: <Widget>[
                            Row(
                              mainAxisAlignment: MainAxisAlignment.end,
                              children: <Widget>[
                                IconButton(
                                  tooltip:
                                      _muted ? 'Unmute chime' : 'Mute chime',
                                  onPressed: () =>
                                      setState(() => _muted = !_muted),
                                  icon: Icon(
                                    _muted
                                        ? Icons.volume_off_rounded
                                        : Icons.volume_up_rounded,
                                    color: KaarbitTheme.textMuted,
                                  ),
                                ),
                              ],
                            ),
                            RepaintBoundary(
                              key: _shareCardKey,
                              child: ClipRRect(
                                borderRadius: BorderRadius.circular(16),
                                child: ConstrainedBox(
                                  constraints:
                                      const BoxConstraints(maxWidth: 420),
                                  child: Container(
                                    width: double.infinity,
                                    decoration: BoxDecoration(
                                      color: KaarbitTheme.surface,
                                      border:
                                          Border.all(color: KaarbitTheme.border),
                                    ),
                                    child: Container(
                                      decoration: const BoxDecoration(
                                        border: Border(
                                          top: BorderSide(
                                            color: KaarbitTheme.accent,
                                            width: 5,
                                          ),
                                          left: BorderSide(
                                            color: KaarbitTheme.accent,
                                            width: 5,
                                          ),
                                        ),
                                      ),
                                      padding:
                                          EdgeInsets.all(isCompact ? 18 : 28),
                                      child: Column(
                                        crossAxisAlignment:
                                            CrossAxisAlignment.start,
                                        mainAxisSize: MainAxisSize.min,
                                        children: <Widget>[
                                          Text(
                                            'KAARBIT • CREATOR MILESTONE',
                                            style: KaarbitTheme.editorialKicker(
                                              fontSize: 11,
                                              color: KaarbitTheme.textMuted,
                                              letterSpacing: 2.0,
                                            ),
                                          ),
                                          SizedBox(height: isCompact ? 12 : 18),
                                          Transform.rotate(
                                            angle: -0.035,
                                            child: Text(
                                              milestone.headline,
                                              style:
                                                  KaarbitTheme.editorialDisplay(
                                                fontSize: isCompact ? 32 : 44,
                                                letterSpacing: -1.6,
                                                height: 0.92,
                                                color: KaarbitTheme.textPrimary,
                                              ),
                                            ),
                                          ),
                                          SizedBox(height: isCompact ? 12 : 16),
                                          Text(
                                            milestone.subtitle,
                                            style: const TextStyle(
                                              color: KaarbitTheme.textMuted,
                                              fontSize: 14,
                                              height: 1.45,
                                            ),
                                          ),
                                          SizedBox(height: isCompact ? 16 : 22),
                                          Container(
                                            padding: const EdgeInsets.symmetric(
                                              horizontal: 12,
                                              vertical: 8,
                                            ),
                                            decoration: BoxDecoration(
                                              color: KaarbitTheme.accent,
                                              borderRadius:
                                                  BorderRadius.circular(6),
                                            ),
                                            child: Row(
                                              mainAxisAlignment:
                                                  MainAxisAlignment
                                                      .spaceBetween,
                                              children: <Widget>[
                                                Flexible(
                                                  child: Text(
                                                    artistName.toUpperCase(),
                                                    maxLines: 1,
                                                    overflow:
                                                        TextOverflow.ellipsis,
                                                    style: const TextStyle(
                                                      color: KaarbitTheme
                                                          .textOnAccent,
                                                      fontWeight:
                                                          FontWeight.w900,
                                                      fontSize: 12,
                                                      letterSpacing: 0.6,
                                                    ),
                                                  ),
                                                ),
                                                const SizedBox(width: 8),
                                                Flexible(
                                                  child: Text(
                                                    shareLink,
                                                    maxLines: 1,
                                                    overflow:
                                                        TextOverflow.ellipsis,
                                                    style: const TextStyle(
                                                      color: KaarbitTheme
                                                          .textOnAccent,
                                                      fontWeight:
                                                          FontWeight.w700,
                                                      fontSize: 11,
                                                    ),
                                                  ),
                                                ),
                                              ],
                                            ),
                                          ),
                                        ],
                                      ),
                                    ),
                                  ),
                                ),
                              ),
                            ),
                      if (_saveFeedback != null) ...<Widget>[
                        const SizedBox(height: 10),
                        Text(
                          _saveFeedback!,
                          style: const TextStyle(
                            color: KaarbitTheme.ownedGreen,
                            fontSize: 12,
                            fontWeight: FontWeight.w700,
                          ),
                        ),
                      ],
                      const SizedBox(height: 20),
                      Wrap(
                        spacing: 12,
                        runSpacing: 10,
                        alignment: WrapAlignment.center,
                        children: <Widget>[
                          OutlinedButton.icon(
                            key: const Key('save_share_card_png_btn'),
                            onPressed: _savingCard
                                ? null
                                : () => _saveShareCardPng(milestone),
                            icon: const Icon(Icons.download_rounded, size: 18),
                            label: Text(l10n.celebrationSaveCard),
                          ),
                          ElevatedButton(
                            key: const Key('dismiss_celebration_btn'),
                            onPressed: () =>
                                widget.appState.celebrateActiveMilestone(),
                            style: KaarbitTheme.primaryCtaStyle(),
                            child: Text(l10n.celebrationDismiss),
                          ),
                        ],
                      ),
                    ],
                  ),
                ),
              );
                  },
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _EmberParticlePainter extends CustomPainter {
  const _EmberParticlePainter({required this.progress});

  final double progress;

  @override
  void paint(Canvas canvas, Size size) {
    final paint = Paint()..style = PaintingStyle.fill;
    const count = 28;
    for (int i = 0; i < count; i++) {
      final seed = i * 137.5;
      final x = ((math.sin(seed) * 0.5 + 0.5) * size.width);
      final fall = ((progress + (i / count)) % 1.0);
      final y = fall * size.height;
      final sway = math.sin((fall * math.pi * 2) + seed) * 18.0;
      final radius = 2.0 + (i % 3);
      paint.color = KaarbitTheme.textPrimary.withValues(
        alpha: (1.0 - fall) * 0.45,
      );
      canvas.drawCircle(Offset(x + sway, y), radius, paint);
    }
  }

  @override
  bool shouldRepaint(covariant _EmberParticlePainter oldDelegate) {
    return oldDelegate.progress != progress;
  }
}
