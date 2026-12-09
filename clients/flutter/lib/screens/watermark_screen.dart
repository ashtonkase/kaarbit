import 'package:file_picker/file_picker.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../services/watermark_verifier.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';

/// Multi-format Watermark & Provenance Fingerprint Inspector for all supported
/// KAARBIT video and audio formats.
class WatermarkScreen extends StatefulWidget {
  const WatermarkScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<WatermarkScreen> createState() => _WatermarkScreenState();
}

class _WatermarkScreenState extends State<WatermarkScreen> {
  final _mediaPathCtrl = TextEditingController();
  bool _checking = false;

  @override
  void dispose() {
    _mediaPathCtrl.dispose();
    super.dispose();
  }

  Future<void> _browseMedia() async {
    final picked = await FilePicker.pickFile(
      type: FileType.custom,
      allowedExtensions: WatermarkVerifier.supportedExtensions,
      dialogTitle: 'Select Audio or Video File to Verify',
    );
    final path = picked?.path;
    if (path == null || path.isEmpty) return;
    _mediaPathCtrl.text = path;
    await _verify();
  }

  Future<void> _verify() async {
    setState(() => _checking = true);
    try {
      await widget.appState.verifyWatermark(_mediaPathCtrl.text.trim());
    } finally {
      if (mounted) setState(() => _checking = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final result = widget.appState.lastWatermarkResult;

    return ListView(
      padding: const EdgeInsets.symmetric(horizontal: 28, vertical: 24),
      children: <Widget>[
        Center(
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 780),
            child: Container(
              padding: const EdgeInsets.all(26),
              decoration: BoxDecoration(
                color: KaarbitTheme.surface,
                borderRadius: BorderRadius.circular(16),
                border: Border.all(color: KaarbitTheme.border),
              ),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: <Widget>[
                  const Text(
                    'Watermark Provenance Inspector',
                    style: TextStyle(
                      color: KaarbitTheme.accentHover,
                      fontSize: 22,
                      fontWeight: FontWeight.w800,
                    ),
                  ),
                  const SizedBox(height: 6),
                  const Text(
                    'Verify any supported KAARBIT video or audio file for an embedded 128-bit ReceiptID provenance watermark.',
                    style: TextStyle(
                      color: KaarbitTheme.textMuted,
                      fontSize: 13.5,
                      height: 1.4,
                    ),
                  ),
                  const SizedBox(height: 14),
                  Wrap(
                    spacing: 6,
                    runSpacing: 6,
                    children: WatermarkVerifier.supportedExtensions
                        .map(
                          (ext) => Container(
                            padding: const EdgeInsets.symmetric(
                              horizontal: 8,
                              vertical: 3,
                            ),
                            decoration: BoxDecoration(
                              color: KaarbitTheme.card,
                              borderRadius: BorderRadius.circular(6),
                              border: Border.all(
                                color: KaarbitTheme.hairlineSoft,
                              ),
                            ),
                            child: Text(
                              '.${ext.toUpperCase()}',
                              style: const TextStyle(
                                color: KaarbitTheme.textMuted,
                                fontSize: 10.5,
                                fontWeight: FontWeight.w600,
                              ),
                            ),
                          ),
                        )
                        .toList(growable: false),
                  ),
                  const Divider(height: 28),
                  const Text(
                    'Media File (Video or Audio)',
                    style: TextStyle(
                      fontSize: 12.5,
                      fontWeight: FontWeight.w600,
                      color: KaarbitTheme.textMuted,
                    ),
                  ),
                  const SizedBox(height: 8),
                  LayoutBuilder(
                    builder: (context, constraints) {
                      final field = TextField(
                        key: const Key('watermark_wav_input'),
                        controller: _mediaPathCtrl,
                        decoration: const InputDecoration(
                          hintText:
                              'Select or enter path to a video or audio file (.mp4, .mkv, .wav, .mp3, .flac...)',
                        ),
                      );
                      final btn = OutlinedButton.icon(
                        key: const Key('watermark_browse_btn'),
                        onPressed: _checking ? null : _browseMedia,
                        icon: const Icon(Icons.folder_open_rounded, size: 16),
                        label: const Text('Browse Media...'),
                      );
                      if (constraints.maxWidth < 480) {
                        return Column(
                          crossAxisAlignment: CrossAxisAlignment.stretch,
                          children: <Widget>[
                            field,
                            const SizedBox(height: 10),
                            Align(alignment: Alignment.centerLeft, child: btn),
                          ],
                        );
                      }
                      return Row(
                        children: <Widget>[
                          Expanded(child: field),
                          const SizedBox(width: 12),
                          btn,
                        ],
                      );
                    },
                  ),
                  const SizedBox(height: 16),
                  ElevatedButton.icon(
                    key: const Key('verify_watermark_btn'),
                    onPressed: _checking ? null : _verify,
                    icon: const Icon(Icons.verified_user_rounded, size: 18),
                    label: Text(_checking ? 'Verifying...' : 'Verify Watermark'),
                  ),
                  if (result != null && result.checked) ...<Widget>[
                    const SizedBox(height: 20),
                    Container(
                      width: double.infinity,
                      padding: const EdgeInsets.all(16),
                      decoration: BoxDecoration(
                        color: KaarbitTheme.card,
                        borderRadius: BorderRadius.circular(12),
                        border: Border.all(
                          color: result.verified
                              ? KaarbitTheme.ownedGreen
                              : KaarbitTheme.dangerRed,
                        ),
                      ),
                      child: result.verified
                          ? Column(
                              crossAxisAlignment: CrossAxisAlignment.start,
                              children: <Widget>[
                                Text(
                                  'VERIFIED PROVENANCE${widget.appState.lastWatermarkSource.isNotEmpty ? '  (${widget.appState.lastWatermarkSource})' : ''}',
                                  style: const TextStyle(
                                    color: KaarbitTheme.ownedGreen,
                                    fontSize: 14,
                                    fontWeight: FontWeight.w800,
                                  ),
                                ),
                                const SizedBox(height: 6),
                                Text(
                                  'Embedded ReceiptID: ${result.receiptId}',
                                  style: const TextStyle(fontSize: 13),
                                ),
                                if (result.detail.isNotEmpty) ...<Widget>[
                                  const SizedBox(height: 4),
                                  Text(
                                    result.detail,
                                    style: const TextStyle(
                                      color: KaarbitTheme.textMuted,
                                      fontSize: 12,
                                    ),
                                  ),
                                ],
                                const SizedBox(height: 12),
                                OutlinedButton.icon(
                                  onPressed: () {
                                    Clipboard.setData(
                                      ClipboardData(text: result.receiptId),
                                    );
                                    ScaffoldMessenger.of(context).showSnackBar(
                                      const SnackBar(
                                        content: Text('ReceiptID copied.'),
                                      ),
                                    );
                                  },
                                  icon: const Icon(Icons.copy_rounded, size: 16),
                                  label: const Text('Copy ReceiptID'),
                                ),
                              ],
                            )
                          : Column(
                              crossAxisAlignment: CrossAxisAlignment.start,
                              children: <Widget>[
                                const Text(
                                  'Unverified / No Watermark',
                                  style: TextStyle(
                                    color: KaarbitTheme.dangerRed,
                                    fontSize: 14,
                                    fontWeight: FontWeight.w800,
                                  ),
                                ),
                                const SizedBox(height: 4),
                                Text(
                                  result.detail.isNotEmpty
                                      ? result.detail
                                      : result.filePath,
                                  style: const TextStyle(
                                    color: KaarbitTheme.textMuted,
                                    fontSize: 12,
                                  ),
                                ),
                              ],
                            ),
                    ),
                  ],
                ],
              ),
            ),
          ),
        ),
      ],
    );
  }
}
