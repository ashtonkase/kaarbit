import 'dart:convert';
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
  });

  final String coverArtB64;
  final String coverUrl;
  final double aspectRatio;
  final double borderRadius;
  final bool isVideo;

  @override
  Widget build(BuildContext context) {
    return AspectRatio(
      aspectRatio: aspectRatio,
      child: ClipRRect(
        borderRadius: BorderRadius.circular(borderRadius),
        child: _buildInner(),
      ),
    );
  }

  Widget _buildInner() {
    final decoded = _decodeBase64(coverArtB64);
    if (decoded != null) {
      return Image.memory(
        decoded,
        fit: BoxFit.cover,
        errorBuilder: (_, _, _) => _fallback(),
      );
    }
    final trimmedUrl = coverUrl.trim();
    if (trimmedUrl.isNotEmpty) {
      if (trimmedUrl.startsWith('http://') || trimmedUrl.startsWith('https://')) {
        return Image.network(
          trimmedUrl,
          fit: BoxFit.cover,
          errorBuilder: (_, _, _) => _fallback(),
        );
      }
      final urlDecoded = _decodeBase64(trimmedUrl);
      if (urlDecoded != null) {
        return Image.memory(
          urlDecoded,
          fit: BoxFit.cover,
          errorBuilder: (_, _, _) => _fallback(),
        );
      }
    }
    return _fallback();
  }

  Widget _fallback() {
    return Container(
      decoration: const BoxDecoration(
        gradient: LinearGradient(
          begin: Alignment.topLeft,
          end: Alignment.bottomRight,
          colors: <Color>[
            KaarbitTheme.elevated,
            KaarbitTheme.card,
            KaarbitTheme.surface,
          ],
        ),
      ),
      child: Stack(
        alignment: Alignment.center,
        children: <Widget>[
          Image.asset(
            'assets/kaarbit-icon.png',
            width: 44,
            height: 44,
            fit: BoxFit.contain,
            errorBuilder: (_, _, _) => Icon(
              isVideo ? Icons.movie_outlined : Icons.music_note_rounded,
              size: 36,
              color: KaarbitTheme.accentHover,
            ),
          ),
          Positioned(
            right: 8,
            bottom: 8,
            child: Container(
              padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 2),
              decoration: BoxDecoration(
                color: Colors.black54,
                borderRadius: BorderRadius.circular(6),
              ),
              child: Icon(
                isVideo ? Icons.videocam_rounded : Icons.audiotrack_rounded,
                size: 12,
                color: KaarbitTheme.textMuted,
              ),
            ),
          ),
        ],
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
