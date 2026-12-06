import 'package:material_ui/material_ui.dart';

import '../theme/kaarbit_theme.dart';

Future<void> showServerUrlDialog({
  required BuildContext context,
  required String currentUrl,
  required Future<void> Function(String newUrl) onSave,
}) {
  return showDialog<void>(
    context: context,
    builder: (ctx) => _ServerUrlDialog(
      currentUrl: currentUrl,
      onSave: onSave,
    ),
  );
}

class _ServerUrlDialog extends StatefulWidget {
  const _ServerUrlDialog({
    required this.currentUrl,
    required this.onSave,
  });

  final String currentUrl;
  final Future<void> Function(String newUrl) onSave;

  @override
  State<_ServerUrlDialog> createState() => _ServerUrlDialogState();
}

class _ServerUrlDialogState extends State<_ServerUrlDialog> {
  late final TextEditingController _controller;
  String? _error;
  bool _saving = false;

  @override
  void initState() {
    super.initState();
    _controller = TextEditingController(text: widget.currentUrl);
  }

  @override
  void dispose() {
    _controller.dispose();
    super.dispose();
  }

  Future<void> _submit() async {
    setState(() {
      _error = null;
      _saving = true;
    });
    try {
      await widget.onSave(_controller.text.trim());
      if (mounted) Navigator.of(context).pop();
    } catch (e) {
      if (mounted) {
        setState(() {
          _error = e.toString();
          _saving = false;
        });
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    return AlertDialog(
      title: const Text('Control Plane Server URL'),
      content: SizedBox(
        width: 420,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.start,
          children: <Widget>[
            const Text(
              'Connect to local server.exe, a Cloudflare tunnel (trycloudflare.com), or production.',
              style: TextStyle(color: KaarbitTheme.textMuted, fontSize: 13),
            ),
            const SizedBox(height: 12),
            TextField(
              controller: _controller,
              decoration: InputDecoration(
                labelText: 'Server URL',
                hintText: 'https://api.kaarbit.ng',
                errorText: _error,
              ),
              keyboardType: TextInputType.url,
              onSubmitted: (_) => _submit(),
            ),
            const SizedBox(height: 12),
            Wrap(
              spacing: 8,
              runSpacing: 8,
              children: <Widget>[
                ActionChip(
                  label: const Text('Local (127.0.0.1:8080)'),
                  onPressed: () => _controller.text = 'http://127.0.0.1:8080',
                ),
                ActionChip(
                  label: const Text('Production (api.kaarbit.ng)'),
                  onPressed: () => _controller.text = 'https://api.kaarbit.ng',
                ),
              ],
            ),
          ],
        ),
      ),
      actions: <Widget>[
        TextButton(
          onPressed: _saving ? null : () => Navigator.of(context).pop(),
          child: const Text('Cancel'),
        ),
        ElevatedButton(
          onPressed: _saving ? null : _submit,
          child: Text(_saving ? 'Saving...' : 'Save & Connect'),
        ),
      ],
    );
  }
}
