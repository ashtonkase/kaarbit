import 'dart:convert';
import 'dart:math' as math;
import 'dart:typed_data';

import 'package:material_ui/material_ui.dart';

import '../theme/kaarbit_theme.dart';

class CoverArtwork extends StatelessWidget {
  const CoverArtwork({
    super.key,
    this.coverArtB64 = '',
    this.coverUrl = '',
    this.aspectRatio = 1.0,
    this.borderRadius = 10.0,
    this.isVideo = false,
    this.lightSurface = false,
  });

  final String coverArtB64;
  final String coverUrl;
  final double? aspectRatio;
  final double borderRadius;
  final bool isVideo;
  final bool lightSurface;

  @override
  Widget build(BuildContext context) {
    final clipped = ClipRRect(
      borderRadius: BorderRadius.circular(borderRadius),
      child: _buildInner(),
    );
    if (aspectRatio != null) {
      return AspectRatio(
        aspectRatio: aspectRatio!,
        child: clipped,
      );
    }
    return SizedBox.expand(child: clipped);
  }

  Widget _buildInner() {
    final decoded = _decodeBase64(coverArtB64);
    if (decoded != null) {
      return Image.memory(
        decoded,
        key: ValueKey<String>('mem:${coverArtB64.length}:${coverArtB64.hashCode}'),
        fit: BoxFit.cover,
        gaplessPlayback: false,
        errorBuilder: (_, _, _) => _fallback(),
      );
    }
    final trimmedUrl = coverUrl.trim();
    if (trimmedUrl.isNotEmpty) {
      if (trimmedUrl.startsWith('http://') || trimmedUrl.startsWith('https://')) {
        return Image.network(
          trimmedUrl,
          key: ValueKey<String>('net:$trimmedUrl'),
          fit: BoxFit.cover,
          gaplessPlayback: false,
          errorBuilder: (_, _, _) => _fallback(),
        );
      }
      final urlDecoded = _decodeBase64(trimmedUrl);
      if (urlDecoded != null) {
        return Image.memory(
          urlDecoded,
          key: ValueKey<String>('urlmem:${trimmedUrl.length}:${trimmedUrl.hashCode}'),
          fit: BoxFit.cover,
          gaplessPlayback: false,
          errorBuilder: (_, _, _) => _fallback(),
        );
      }
    }
    return _fallback();
  }

  Widget _fallback() {
    final assetPath = lightSurface
        ? 'assets/kaarbit_icon_ink.png'
        : 'assets/kaarbit_icon_neon.png';

    return Container(
      decoration: BoxDecoration(
        color: lightSurface ? KaarbitTheme.textPrimary : const Color(0xFF15181C),
        gradient: lightSurface
            ? null
            : const LinearGradient(
                begin: Alignment.topLeft,
                end: Alignment.bottomRight,
                colors: <Color>[
                  Color(0xFF15181C),
                  KaarbitTheme.card,
                  KaarbitTheme.surface,
                ],
              ),
      ),
      child: LayoutBuilder(
        builder: (context, constraints) {
          final shortestSide = math.min(
            constraints.maxWidth.isFinite ? constraints.maxWidth : 200.0,
            constraints.maxHeight.isFinite ? constraints.maxHeight : 200.0,
          );
          final pad = (shortestSide * 0.14).clamp(4.0, 28.0);
          return Stack(
            alignment: Alignment.center,
            children: <Widget>[
              Positioned.fill(
                child: Padding(
                  padding: EdgeInsets.all(pad),
                  child: Image.asset(
                    assetPath,
                    fit: BoxFit.contain,
                    errorBuilder: (_, _, _) => Icon(
                      isVideo ? Icons.movie_outlined : Icons.music_note_rounded,
                      size: (shortestSide * 0.45).clamp(18.0, 64.0),
                      color: lightSurface
                          ? KaarbitTheme.textOnAccent
                          : KaarbitTheme.accentHover,
                    ),
                  ),
                ),
              ),
              if (shortestSide >= 72)
                Positioned(
                  right: 8,
                  bottom: 8,
                  child: Container(
                    padding: const EdgeInsets.symmetric(
                      horizontal: 6,
                      vertical: 2,
                    ),
                    decoration: BoxDecoration(
                      color: lightSurface
                          ? KaarbitTheme.canvas.withValues(alpha: 0.12)
                          : Colors.black54,
                      borderRadius: BorderRadius.circular(6),
                    ),
                    child: Icon(
                      isVideo ? Icons.videocam_rounded : Icons.audiotrack_rounded,
                      size: 12,
                      color: lightSurface
                          ? KaarbitTheme.textOnAccent
                          : KaarbitTheme.textMuted,
                    ),
                  ),
                ),
            ],
          );
        },
      ),
    );
  }

  static Uint8List? _decodeBase64(String raw) {
    final trimmed = raw.trim();
    if (trimmed.isEmpty) return null;
    try {
      final commaIndex = trimmed.indexOf(',');
      final payload =
          trimmed.startsWith('data:') && commaIndex != -1
              ? trimmed.substring(commaIndex + 1)
              : trimmed;
      return base64Decode(payload);
    } catch (_) {
      return null;
    }
  }
}
