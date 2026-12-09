import 'package:file_picker/file_picker.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:url_launcher/url_launcher.dart';

import '../l10n/app_localizations.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/server_url_dialog.dart';

/// 1-to-1 mirror of `render_config_modal` ("Settings & Wallet") in `ui_shell.cpp`.
class AccountScreen extends StatefulWidget {
  const AccountScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<AccountScreen> createState() => _AccountScreenState();
}

class _AccountScreenState extends State<AccountScreen> {
  static const List<int> _tiersUsd = <int>[5, 10, 25, 50];
  static const List<String> _tierLabels = <String>[
    '\$5.00 (~NGN 8,000)',
    '\$10.00 (~NGN 16,000)',
    '\$25.00 (~NGN 40,000)',
    '\$50.00 (~NGN 80,000)',
  ];

  late final TextEditingController _handleCtrl;
  late final TextEditingController _downloadsDirCtrl;
  late final TextEditingController _paystackEmailCtrl;
  late final TextEditingController _devSecretCtrl;

  int _tierIdx = 1;
  bool _busy = false;
  String? _feedback;
  bool _feedbackIsError = false;

  @override
  void initState() {
    super.initState();
    _handleCtrl = TextEditingController(
      text: widget.appState.session?.displayName ?? '',
    );
    _downloadsDirCtrl = TextEditingController(
      text: widget.appState.downloadsDir,
    );
    _paystackEmailCtrl = TextEditingController(
      text: widget.appState.session?.email ?? '',
    );
    _devSecretCtrl = TextEditingController(
      text: widget.appState.devPaddleSecret,
    );
  }

  @override
  void dispose() {
    _handleCtrl.dispose();
    _downloadsDirCtrl.dispose();
    _paystackEmailCtrl.dispose();
    _devSecretCtrl.dispose();
    super.dispose();
  }

  Future<void> _browseDownloadsDir() async {
    final uri = await FilePicker.pickDirectory(
      dialogTitle: 'Select Downloads Directory',
    );
    if (uri == null) return;
    final picked = uri.scheme == 'file' ? uri.toFilePath() : uri.toString();
    if (picked.isEmpty) return;
    try {
      await widget.appState.setDownloadsDir(picked);
      setState(() {
        _downloadsDirCtrl.text = picked;
        _feedbackIsError = false;
        _feedback = 'Downloads directory updated.';
      });
    } catch (e) {
      setState(() {
        _feedbackIsError = true;
        _feedback = e.toString();
      });
    }
  }

  Future<void> _payWithPaystack() async {
    await widget.appState.updateProfile(email: _paystackEmailCtrl.text.trim());
    final tier = _tiersUsd[_tierIdx];
    final url = widget.appState.api.paystackCheckoutUrl(
      tierUsd: tier,
      email: _paystackEmailCtrl.text.trim(),
    );
    final ok = await launchUrl(
      Uri.parse(url),
      mode: LaunchMode.externalApplication,
    );
    setState(() {
      _feedbackIsError = !ok;
      _feedback = ok
          ? 'Opened Paystack checkout in browser (\$$tier.00). Wallet will refresh on payment.'
          : 'Failed to open Paystack checkout: $url';
    });
  }

  Future<void> _devTopup() async {
    setState(() {
      _busy = true;
      _feedback = null;
    });
    try {
      final newBal = await widget.appState.simulateDevTopup(
        webhookSecret: _devSecretCtrl.text.trim(),
        amountCents: 2000,
      );
      if (mounted) {
        setState(() {
          _feedbackIsError = false;
          _feedback =
              'Wallet topped up +\$20.00 (Balance: ${KaarbitTheme.formatUsdCents(newBal)}).';
        });
      }
    } catch (e) {
      if (mounted) {
        setState(() {
          _feedbackIsError = true;
          _feedback = e.toString();
        });
      }
    } finally {
      if (mounted) setState(() => _busy = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    final l10n = AppLocalizations.of(context);
    final session = state.session;
    final wallet = state.walletBalance;

    return ListView(
      padding: const EdgeInsets.all(20),
      children: <Widget>[
        Center(
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 740),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: <Widget>[
                // Account & Profile Card
                Container(
                  padding: const EdgeInsets.all(20),
                  decoration: BoxDecoration(
                    color: KaarbitTheme.surface,
                    borderRadius: BorderRadius.circular(14),
                    border: Border.all(color: KaarbitTheme.border),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: <Widget>[
                      Wrap(
                        spacing: 12,
                        runSpacing: 10,
                        crossAxisAlignment: WrapCrossAlignment.center,
                        children: <Widget>[
                          ClipRRect(
                            borderRadius: BorderRadius.circular(12),
                            child: Image.asset(
                              'assets/kaarbit_icon_neon.png',
                              width: 52,
                              height: 52,
                              fit: BoxFit.contain,
                            ),
                          ),
                          ConstrainedBox(
                            constraints: const BoxConstraints(maxWidth: 420),
                            child: Column(
                              crossAxisAlignment: CrossAxisAlignment.start,
                              mainAxisSize: MainAxisSize.min,
                              children: <Widget>[
                                Text(
                                  l10n.settingsProfileHeading,
                                  style: const TextStyle(
                                    fontSize: 18,
                                    fontWeight: FontWeight.w800,
                                  ),
                                ),
                                const SizedBox(height: 2),
                                Row(
                                  children: <Widget>[
                                    Expanded(
                                      child: Text(
                                        'User UUID: ${session?.userId ?? ''}',
                                        maxLines: 1,
                                        overflow: TextOverflow.ellipsis,
                                        style: const TextStyle(
                                          color: KaarbitTheme.textMuted,
                                          fontSize: 12,
                                        ),
                                      ),
                                    ),
                                    if (session != null &&
                                        session.userId.isNotEmpty)
                                      IconButton(
                                        tooltip: 'Copy User UUID',
                                        visualDensity: VisualDensity.compact,
                                        onPressed: () {
                                          Clipboard.setData(
                                            ClipboardData(text: session.userId),
                                          );
                                          ScaffoldMessenger.of(context)
                                              .showSnackBar(
                                            const SnackBar(
                                              content:
                                                  Text('Account UUID copied.'),
                                            ),
                                          );
                                        },
                                        icon: const Icon(
                                          Icons.copy_rounded,
                                          size: 15,
                                        ),
                                      ),
                                  ],
                                ),
                              ],
                            ),
                          ),
                          OutlinedButton.icon(
                            onPressed: state.signOut,
                            icon: const Icon(Icons.logout_rounded, size: 16),
                            label: Text(l10n.signOut),
                          ),
                        ],
                      ),
                      const Divider(height: 24),
                      Row(
                        children: <Widget>[
                          Expanded(
                            child: TextField(
                              controller: _handleCtrl,
                              decoration: const InputDecoration(
                                labelText: 'Creator / Display Handle',
                              ),
                            ),
                          ),
                          const SizedBox(width: 10),
                          ElevatedButton(
                            onPressed: () async {
                              await state.updateProfile(
                                displayName: _handleCtrl.text.trim(),
                              );
                              setState(() {
                                _feedbackIsError = false;
                                _feedback = 'Display handle saved.';
                              });
                            },
                            child: Text(l10n.settingsSaveHandle),
                          ),
                        ],
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 16),

                // Global Localization Selector Card (7 Languages, live switch)
                Container(
                  padding: const EdgeInsets.all(20),
                  decoration: BoxDecoration(
                    color: KaarbitTheme.surface,
                    borderRadius: BorderRadius.circular(14),
                    border: Border.all(color: KaarbitTheme.border),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: <Widget>[
                      Row(
                        children: <Widget>[
                          const Icon(
                            Icons.translate_rounded,
                            size: 20,
                            color: KaarbitTheme.textPrimary,
                          ),
                          const SizedBox(width: 8),
                          Text(
                            l10n.settingsLanguageHeading,
                            style: const TextStyle(
                              fontSize: 16,
                              fontWeight: FontWeight.w800,
                            ),
                          ),
                        ],
                      ),
                      const SizedBox(height: 4),
                      Text(
                        l10n.settingsLanguageSubtitle,
                        style: const TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 12.5,
                        ),
                      ),
                      const SizedBox(height: 12),
                      DropdownButtonFormField<String>(
                        key: const Key('language_selector_dropdown'),
                        isExpanded: true,
                        initialValue: state.locale.languageCode,
                        decoration: InputDecoration(
                          labelText: l10n.settingsLanguageLabel,
                        ),
                        items: AppState.supportedLocales
                            .map(
                              (loc) => DropdownMenuItem<String>(
                                value: loc.languageCode,
                                child: Text(
                                  '${AppState.localeNativeName(loc)} (${loc.languageCode.toUpperCase()})',
                                ),
                              ),
                            )
                            .toList(growable: false),
                        onChanged: (code) {
                          if (code != null && code.isNotEmpty) {
                            state.setLocale(Locale(code));
                          }
                        },
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 16),

                // Control Plane URL + Downloads Folder
                Container(
                  padding: const EdgeInsets.all(20),
                  decoration: BoxDecoration(
                    color: KaarbitTheme.surface,
                    borderRadius: BorderRadius.circular(14),
                    border: Border.all(color: KaarbitTheme.border),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: <Widget>[
                      Text(
                        l10n.settingsControlPlaneHeading,
                        style: const TextStyle(
                          fontSize: 16,
                          fontWeight: FontWeight.w800,
                        ),
                      ),
                      const SizedBox(height: 10),
                      Row(
                        children: <Widget>[
                          Expanded(
                            child: Text(
                              state.api.baseUrl,
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: const TextStyle(
                                color: KaarbitTheme.accentHover,
                                fontSize: 13,
                              ),
                            ),
                          ),
                          OutlinedButton.icon(
                            onPressed: () {
                              Clipboard.setData(
                                ClipboardData(text: state.api.baseUrl),
                              );
                              ScaffoldMessenger.of(context).showSnackBar(
                                const SnackBar(
                                  content: Text('Server URL copied.'),
                                ),
                              );
                            },
                            icon: const Icon(Icons.copy_rounded, size: 15),
                            label: const Text('Copy URL'),
                          ),
                          const SizedBox(width: 8),
                          ElevatedButton.icon(
                            onPressed: () => showServerUrlDialog(
                              context: context,
                              currentUrl: state.api.baseUrl,
                              onSave: state.setServerUrl,
                            ),
                            icon: const Icon(Icons.edit_rounded, size: 15),
                            label: const Text('Edit Server URL'),
                          ),
                        ],
                      ),
                      const Divider(height: 24),
                      const Text(
                        'Downloads Directory',
                        style: TextStyle(fontSize: 12),
                      ),
                      const SizedBox(height: 6),
                      TextField(
                        controller: _downloadsDirCtrl,
                        onSubmitted: (v) => state.setDownloadsDir(v),
                        decoration: const InputDecoration(
                          hintText: 'Local downloads folder path',
                        ),
                      ),
                      const SizedBox(height: 8),
                      Wrap(
                        spacing: 8,
                        runSpacing: 8,
                        children: <Widget>[
                          OutlinedButton(
                            onPressed: _browseDownloadsDir,
                            child: const Text('Browse...'),
                          ),
                          OutlinedButton(
                            onPressed: () async {
                              final ok = await state.openDownloadsFolder();
                              if (!ok && mounted) {
                                setState(() {
                                  _feedbackIsError = true;
                                  _feedback = 'Unable to open downloads folder.';
                                });
                              }
                            },
                            child: const Text('Open Folder'),
                          ),
                          OutlinedButton(
                            onPressed: () async {
                              await state.resetDownloadsDir();
                              setState(() {
                                _downloadsDirCtrl.text = state.downloadsDir;
                                _feedbackIsError = false;
                                _feedback = 'Restored default downloads folder.';
                              });
                            },
                            child: const Text('Reset Default'),
                          ),
                        ],
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 16),

                // Wallet Balance & Top-Up Card
                Container(
                  padding: const EdgeInsets.all(20),
                  decoration: BoxDecoration(
                    color: KaarbitTheme.surface,
                    borderRadius: BorderRadius.circular(14),
                    border: Border.all(color: KaarbitTheme.border),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: <Widget>[
                      Text(
                        l10n.settingsWalletHeading,
                        style: const TextStyle(
                          fontSize: 16,
                          fontWeight: FontWeight.w800,
                        ),
                      ),
                      const SizedBox(height: 12),
                      Wrap(
                        spacing: 28,
                        runSpacing: 12,
                        children: <Widget>[
                          _BalanceStat(
                            label: 'Wallet Balance',
                            value: wallet?.formattedWalletBalance ?? '\$0.00',
                            color: KaarbitTheme.ownedGreen,
                          ),
                          _BalanceStat(
                            label: 'Creator Payable',
                            value: wallet?.formattedSellerPayable ?? '\$0.00',
                          ),
                          _BalanceStat(
                            label: 'Relay Earnings',
                            value: wallet?.formattedRelayEarnings ?? '\$0.00',
                          ),
                        ],
                      ),
                      const Divider(height: 24),
                      const Text(
                        'Top Up via Paystack (Bank Transfer / USSD / Card)',
                        style: TextStyle(
                          fontSize: 13,
                          fontWeight: FontWeight.w600,
                        ),
                      ),
                      const SizedBox(height: 8),
                      Row(
                        children: <Widget>[
                          Expanded(
                            child: DropdownButtonFormField<int>(
                              isExpanded: true,
                              initialValue: _tierIdx,
                              items: List<DropdownMenuItem<int>>.generate(
                                _tierLabels.length,
                                (i) => DropdownMenuItem<int>(
                                  value: i,
                                  child: Text(_tierLabels[i]),
                                ),
                              ),
                              onChanged: (v) {
                                if (v != null) setState(() => _tierIdx = v);
                              },
                            ),
                          ),
                          const SizedBox(width: 10),
                          ElevatedButton(
                            onPressed: _payWithPaystack,
                            child: Text(l10n.settingsPayWithPaystack),
                          ),
                        ],
                      ),
                      const SizedBox(height: 10),
                      TextField(
                        controller: _paystackEmailCtrl,
                        decoration: const InputDecoration(
                          labelText: 'Receipt Email (optional)',
                          hintText: 'you@example.com',
                        ),
                      ),
                      const Divider(height: 24),
                      const Text(
                        'Local Dev Top-Up (Offline / Testing)',
                        style: TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 12,
                        ),
                      ),
                      const SizedBox(height: 8),
                      Row(
                        children: <Widget>[
                          Expanded(
                            child: TextField(
                              controller: _devSecretCtrl,
                              decoration: const InputDecoration(
                                labelText: 'Dev Paddle Secret',
                              ),
                            ),
                          ),
                          const SizedBox(width: 10),
                          OutlinedButton(
                            onPressed: _busy ? null : _devTopup,
                            child: Text(
                              _busy ? 'Crediting...' : 'Dev Top-Up +\$20.00',
                            ),
                          ),
                        ],
                      ),
                      if (_feedback != null) ...<Widget>[
                        const SizedBox(height: 12),
                        Text(
                          _feedback!,
                          style: TextStyle(
                            color: _feedbackIsError
                                ? KaarbitTheme.dangerRed
                                : KaarbitTheme.ownedGreen,
                            fontSize: 12,
                          ),
                        ),
                      ],
                    ],
                  ),
                ),
              ],
            ),
          ),
        ),
      ],
    );
  }
}

class _BalanceStat extends StatelessWidget {
  const _BalanceStat({
    required this.label,
    required this.value,
    this.color,
  });

  final String label;
  final String value;
  final Color? color;

  @override
  Widget build(BuildContext context) {
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: <Widget>[
        Text(
          label,
          style: const TextStyle(color: KaarbitTheme.textMuted, fontSize: 12),
        ),
        const SizedBox(height: 2),
        Text(
          value,
          style: TextStyle(
            color: color ?? KaarbitTheme.textPrimary,
            fontSize: 18,
            fontWeight: FontWeight.w800,
          ),
        ),
      ],
    );
  }
}
