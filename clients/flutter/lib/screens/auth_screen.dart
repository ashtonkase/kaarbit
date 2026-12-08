import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../services/api_client.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';

class AuthScreen extends StatefulWidget {
  const AuthScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<AuthScreen> createState() => _AuthScreenState();
}

class _AuthScreenState extends State<AuthScreen> {
  final _uuidController = TextEditingController();
  final _generatedUuidController = TextEditingController();
  final _nameController = TextEditingController();
  final _emailController = TextEditingController();
  late final TextEditingController _serverController;

  bool _isCreateAccount = false;
  bool _submitting = false;
  String? _error;

  @override
  void initState() {
    super.initState();
    _serverController = TextEditingController(text: widget.appState.api.baseUrl);
    _generatedUuidController.text = ApiClient.generateUuidV4();
  }

  @override
  void dispose() {
    _uuidController.dispose();
    _generatedUuidController.dispose();
    _nameController.dispose();
    _emailController.dispose();
    _serverController.dispose();
    super.dispose();
  }

  void _regenerateUuid() {
    setState(() {
      _generatedUuidController.text = ApiClient.generateUuidV4();
      _error = null;
    });
  }

  Future<void> _submit() async {
    setState(() {
      _submitting = true;
      _error = null;
    });
    try {
      final serverUrl = _serverController.text.trim();
      if (serverUrl != widget.appState.api.baseUrl) {
        await widget.appState.api.setBaseUrl(serverUrl);
      }

      final targetUuid = _isCreateAccount
          ? _generatedUuidController.text
          : _uuidController.text;

      await widget.appState.api.signInWithUuid(
        userId: targetUuid,
        displayName: _nameController.text,
        email: _emailController.text,
      );
      widget.appState.clearSessionResetNotice();

      await widget.appState.refreshAll();
    } catch (e) {
      if (mounted) {
        setState(() => _error = e.toString());
      }
    } finally {
      if (mounted) {
        setState(() => _submitting = false);
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      backgroundColor: KaarbitTheme.canvas,
      body: Center(
        child: SingleChildScrollView(
          padding: const EdgeInsets.all(24),
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 460),
            child: Container(
              padding: const EdgeInsets.all(24),
              decoration: BoxDecoration(
                color: KaarbitTheme.surface,
                borderRadius: BorderRadius.circular(18),
                border: Border.all(color: KaarbitTheme.border),
              ),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: <Widget>[
                  if (widget.appState.sessionResetNotice != null) ...<Widget>[
                    Container(
                      key: const Key('session_reset_notice_banner'),
                      margin: const EdgeInsets.only(bottom: 14),
                      padding: const EdgeInsets.symmetric(
                        horizontal: 12,
                        vertical: 10,
                      ),
                      decoration: BoxDecoration(
                        color: KaarbitTheme.warningAmber.withValues(alpha: 0.14),
                        borderRadius: BorderRadius.circular(10),
                        border: Border.all(
                          color: KaarbitTheme.warningAmber.withValues(alpha: 0.6),
                        ),
                      ),
                      child: Row(
                        children: <Widget>[
                          const Icon(
                            Icons.info_outline_rounded,
                            color: KaarbitTheme.warningAmber,
                            size: 18,
                          ),
                          const SizedBox(width: 8),
                          Expanded(
                            child: Text(
                              widget.appState.sessionResetNotice!,
                              style: const TextStyle(
                                color: KaarbitTheme.textPrimary,
                                fontSize: 12.5,
                                fontWeight: FontWeight.w600,
                              ),
                            ),
                          ),
                          IconButton(
                            icon: const Icon(Icons.close_rounded, size: 16),
                            padding: EdgeInsets.zero,
                            constraints: const BoxConstraints(),
                            onPressed: widget.appState.clearSessionResetNotice,
                          ),
                        ],
                      ),
                    ),
                  ],
                  Row(
                    children: <Widget>[
                      ClipRRect(
                        borderRadius: BorderRadius.circular(12),
                        child: Image.asset(
                          'assets/kaarbit_icon_neon.png',
                          width: 48,
                          height: 48,
                          fit: BoxFit.contain,
                        ),
                      ),
                      const SizedBox(width: 14),
                      const Expanded(
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: <Widget>[
                            Text(
                              'KAARBIT',
                              style: TextStyle(
                                fontSize: 22,
                                fontWeight: FontWeight.w900,
                                letterSpacing: 1.0,
                              ),
                            ),
                            Text(
                              'Creator-Direct Music & Cinema',
                              style: TextStyle(
                                color: KaarbitTheme.textMuted,
                                fontSize: 12,
                              ),
                            ),
                          ],
                        ),
                      ),
                    ],
                  ),
                  const SizedBox(height: 20),
                  TextField(
                    controller: _serverController,
                    decoration: const InputDecoration(
                      labelText: 'Control Plane Server URL',
                      hintText: 'http://127.0.0.1:8080 or https://api.kaarbit.ng',
                      prefixIcon: Icon(Icons.dns_rounded, size: 18),
                    ),
                    keyboardType: TextInputType.url,
                  ),
                  const SizedBox(height: 8),
                  Wrap(
                    spacing: 8,
                    runSpacing: 8,
                    children: <Widget>[
                      ActionChip(
                        label: const Text('Local (127.0.0.1:8080)'),
                        onPressed: _submitting
                            ? null
                            : () => _serverController.text = 'http://127.0.0.1:8080',
                      ),
                      ActionChip(
                        label: const Text('Production (api.kaarbit.ng)'),
                        onPressed: _submitting
                            ? null
                            : () => _serverController.text = 'https://api.kaarbit.ng',
                      ),
                    ],
                  ),
                  const SizedBox(height: 14),
                  SegmentedButton<bool>(
                    segments: const <ButtonSegment<bool>>[
                      ButtonSegment<bool>(
                        value: false,
                        label: Text('Sign In (UUID)'),
                      ),
                      ButtonSegment<bool>(
                        value: true,
                        label: Text('Create Account'),
                      ),
                    ],
                    selected: <bool>{_isCreateAccount},
                    onSelectionChanged: (s) {
                      setState(() {
                        _isCreateAccount = s.first;
                        _error = null;
                      });
                    },
                  ),
                  const SizedBox(height: 14),
                  if (_isCreateAccount) ...<Widget>[
                    TextField(
                      controller: _generatedUuidController,
                      readOnly: true,
                      decoration: InputDecoration(
                        labelText: 'New Account UUIDv4',
                        helperText:
                            'Save this UUID to access your wallet & library on any device.',
                        suffixIcon: Row(
                          mainAxisSize: MainAxisSize.min,
                          children: <Widget>[
                            IconButton(
                              tooltip: 'Copy UUID',
                              icon: const Icon(Icons.copy_rounded, size: 18),
                              onPressed: () {
                                Clipboard.setData(
                                  ClipboardData(
                                    text: _generatedUuidController.text,
                                  ),
                                );
                                ScaffoldMessenger.of(context).showSnackBar(
                                  const SnackBar(
                                    content: Text('Account UUID copied.'),
                                    duration: Duration(seconds: 2),
                                  ),
                                );
                              },
                            ),
                            IconButton(
                              tooltip: 'Generate New UUID',
                              icon: const Icon(Icons.refresh_rounded, size: 18),
                              onPressed: _submitting ? null : _regenerateUuid,
                            ),
                          ],
                        ),
                      ),
                    ),
                  ] else ...<Widget>[
                    TextField(
                      controller: _uuidController,
                      decoration: const InputDecoration(
                        labelText: 'Existing KAARBIT Account UUID',
                        hintText: '550e8400-e29b-41d4-a716-446655440000',
                        prefixIcon: Icon(Icons.key_rounded, size: 18),
                      ),
                      onSubmitted: (_) => _submit(),
                    ),
                  ],
                  const SizedBox(height: 12),
                  TextField(
                    controller: _nameController,
                    decoration: const InputDecoration(
                      labelText: 'Display Name / Handle (optional)',
                      hintText: 'KAARBIT Member',
                    ),
                  ),
                  const SizedBox(height: 12),
                  TextField(
                    controller: _emailController,
                    decoration: const InputDecoration(
                      labelText: 'Email for Paystack Receipts (optional)',
                      hintText: 'buyer@kaarbit.ng',
                    ),
                    keyboardType: TextInputType.emailAddress,
                    onSubmitted: (_) => _submit(),
                  ),
                  if (_error != null) ...<Widget>[
                    const SizedBox(height: 12),
                    Container(
                      padding: const EdgeInsets.all(10),
                      decoration: BoxDecoration(
                        color: KaarbitTheme.dangerRed.withValues(alpha: 0.14),
                        borderRadius: BorderRadius.circular(10),
                        border: Border.all(
                          color: KaarbitTheme.dangerRed.withValues(alpha: 0.5),
                        ),
                      ),
                      child: Text(
                        _error!,
                        style: const TextStyle(
                          color: KaarbitTheme.dangerRed,
                          fontSize: 12,
                        ),
                      ),
                    ),
                  ],
                  const SizedBox(height: 16),
                  SizedBox(
                    height: 44,
                    child: ElevatedButton(
                      onPressed: _submitting ? null : _submit,
                      child: Text(
                        _submitting
                            ? 'Connecting...'
                            : (_isCreateAccount
                                ? 'Create Instant Account'
                                : 'Sign In with UUID'),
                      ),
                    ),
                  ),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }
}
