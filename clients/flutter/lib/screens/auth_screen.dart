import 'package:material_ui/material_ui.dart';

import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';

class AuthScreen extends StatefulWidget {
  const AuthScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<AuthScreen> createState() => _AuthScreenState();
}

class _AuthScreenState extends State<AuthScreen> {
  final _emailController = TextEditingController();
  final _passwordController = TextEditingController();
  final _nameController = TextEditingController();
  final _localUuidController = TextEditingController();
  late final TextEditingController _serverController;

  bool _isRegister = false;
  bool _useLocalUuid = false;
  bool _submitting = false;
  String? _error;

  @override
  void initState() {
    super.initState();
    _serverController = TextEditingController(text: widget.appState.api.baseUrl);
  }

  @override
  void dispose() {
    _emailController.dispose();
    _passwordController.dispose();
    _nameController.dispose();
    _localUuidController.dispose();
    _serverController.dispose();
    super.dispose();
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

      if (_useLocalUuid) {
        await widget.appState.api.signInLocalProfile(
          userId: _localUuidController.text,
          displayName: _nameController.text,
        );
      } else if (_isRegister) {
        await widget.appState.api.register(
          email: _emailController.text,
          password: _passwordController.text,
          displayName: _nameController.text,
        );
      } else {
        await widget.appState.api.login(
          email: _emailController.text,
          password: _passwordController.text,
        );
      }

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
            constraints: const BoxConstraints(maxWidth: 440),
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
                  Row(
                    children: <Widget>[
                      ClipRRect(
                        borderRadius: BorderRadius.circular(12),
                        child: Image.asset(
                          'assets/kaarbit-icon.png',
                          width: 48,
                          height: 48,
                          fit: BoxFit.cover,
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
                      hintText: 'https://api.kaarbit.ng or trycloudflare.com',
                      prefixIcon: Icon(Icons.dns_rounded, size: 18),
                    ),
                    keyboardType: TextInputType.url,
                  ),
                  const SizedBox(height: 12),
                  Row(
                    children: <Widget>[
                      Expanded(
                        child: SegmentedButton<bool>(
                          segments: const <ButtonSegment<bool>>[
                            ButtonSegment<bool>(value: false, label: Text('Sign In')),
                            ButtonSegment<bool>(value: true, label: Text('Register')),
                          ],
                          selected: <bool>{_isRegister},
                          onSelectionChanged: (s) {
                            setState(() {
                              _useLocalUuid = false;
                              _isRegister = s.first;
                            });
                          },
                        ),
                      ),
                    ],
                  ),
                  const SizedBox(height: 14),
                  if (_useLocalUuid) ...<Widget>[
                    TextField(
                      controller: _localUuidController,
                      decoration: const InputDecoration(
                        labelText: 'User UUID',
                        hintText: '00000000-0000-4000-8000-000000000001',
                      ),
                    ),
                    const SizedBox(height: 12),
                    TextField(
                      controller: _nameController,
                      decoration: const InputDecoration(
                        labelText: 'Display Handle',
                        hintText: 'Creator',
                      ),
                    ),
                  ] else ...<Widget>[
                    if (_isRegister) ...<Widget>[
                      TextField(
                        controller: _nameController,
                        decoration: const InputDecoration(
                          labelText: 'Display Name / Handle',
                        ),
                      ),
                      const SizedBox(height: 12),
                    ],
                    TextField(
                      controller: _emailController,
                      decoration: const InputDecoration(
                        labelText: 'Email',
                      ),
                      keyboardType: TextInputType.emailAddress,
                    ),
                    const SizedBox(height: 12),
                    TextField(
                      controller: _passwordController,
                      decoration: const InputDecoration(
                        labelText: 'Password',
                      ),
                      obscureText: true,
                      onSubmitted: (_) => _submit(),
                    ),
                  ],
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
                            : (_useLocalUuid
                                ? 'Continue with UUID'
                                : (_isRegister ? 'Create Account' : 'Sign In')),
                      ),
                    ),
                  ),
                  const SizedBox(height: 8),
                  TextButton(
                    onPressed: _submitting
                        ? null
                        : () => setState(() => _useLocalUuid = !_useLocalUuid),
                    child: Text(
                      _useLocalUuid
                          ? 'Use Email & Password instead'
                          : 'Use Local / Dev UUID Profile',
                      style: const TextStyle(
                        color: KaarbitTheme.textMuted,
                        fontSize: 12,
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
