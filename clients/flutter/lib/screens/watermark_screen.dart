import 'package:file_picker/file_picker.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';

/// 1-to-1 mirror of `render_inspector_view` in `clients/desktop/src/ui_shell.cpp`.
class WatermarkScreen extends StatefulWidget {
  const WatermarkScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<WatermarkScreen> createState() => _WatermarkScreenState();
}

class _WatermarkScreenState extends State<WatermarkScreen> {
  final _wavPathCtrl = TextEditingController();
  bool _checking = false;

  @override
  void dispose() {
    _wavPathCtrl.dispose();
    super.dispose();
  }

  Future<void> _browseWav() async {
    final picked = await FilePicker.pickFile(
      type: FileType.custom,
      allowedExtensions: const <String>['wav'],
      dialogTitle: 'Select WAV File to Verify',
    );
    final path = picked?.path;
    if (path == null || path.isEmpty) return;
    _wavPathCtrl.text = path;
    await _verify();
  }

  Future<void> _verify() async {
    setState(() => _checking = true);
    try {
      await widget.appState.verifyWatermark(_wavPathCtrl.text.trim());
    } finally {
      if (mounted) setState(() => _checking = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final result = widget.appState.lastWatermarkResult;

    return ListView(
      padding: const EdgeInsets.all(20),
      children: <Widget>[
        Center(
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 740),
            child: Container(
              padding: const EdgeInsets.all(20),
              decoration: BoxDecoration(
                color: KaarbitTheme.surface,
                borderRadius: BorderRadius.circular(14),
                border: Border.all(color: KaarbitTheme.border),
              ),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: <Widget>[
                  const Text(
                    'Watermark Provenance Inspector',
                    style: TextStyle(
                      color: KaarbitTheme.accentHover,
                      fontSize: 20,
                      fontWeight: FontWeight.w800,
                    ),
                  ),
                  const SizedBox(height: 4),
                  const Text(
                    'Verify any local .wav file for an embedded 128-bit ReceiptID watermark.',
                    style: TextStyle(
                      color: KaarbitTheme.textMuted,
                      fontSize: 13,
                    ),
                  ),
                  const Divider(height: 24),
                  const Text('WAV File', style: TextStyle(fontSize: 12)),
                  const SizedBox(height: 6),
                  Row(
                    children: <Widget>[
                      Expanded(
                        child: TextField(
                          key: const Key('watermark_wav_input'),
                          controller: _wavPathCtrl,
                          decoration: const InputDecoration(
                            hintText: 'Select or enter path to a 16-bit PCM .wav file...',
                          ),
                        ),
                      ),
                      const SizedBox(width: 10),
                      OutlinedButton.icon(
                        onPressed: _checking ? null : _browseWav,
                        icon: const Icon(Icons.folder_open_rounded, size: 16),
                        label: const Text('Browse WAV...'),
                      ),
                    ],
                  ),
                  const SizedBox(height: 12),
                  ElevatedButton.icon(
                    key: const Key('verify_watermark_btn'),
                    onPressed: _checking ? null : _verify,
                    icon: const Icon(Icons.verified_user_rounded, size: 18),
                    label: Text(_checking ? 'Verifying...' : 'Verify Watermark'),
                  ),
                  if (result != null && result.checked) ...<Widget>[
                    const SizedBox(height: 18),
                    Container(
                      width: double.infinity,
                      padding: const EdgeInsets.all(14),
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
                                const SizedBox(height: 10),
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
