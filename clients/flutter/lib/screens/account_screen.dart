import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';

import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import '../widgets/server_url_dialog.dart';

class AccountScreen extends StatelessWidget {
  const AccountScreen({super.key, required this.appState});

  final AppState appState;

  @override
  Widget build(BuildContext context) {
    final session = appState.session;
    final wallet = appState.walletBalance;

    return ListView(
      padding: const EdgeInsets.all(20),
      children: <Widget>[
        Center(
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 680),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: <Widget>[
                Container(
                  padding: const EdgeInsets.all(20),
                  decoration: BoxDecoration(
                    color: KaarbitTheme.card,
                    borderRadius: BorderRadius.circular(14),
                    border: Border.all(color: KaarbitTheme.border),
                  ),
                  child: Row(
                    children: <Widget>[
                      ClipRRect(
                        borderRadius: BorderRadius.circular(12),
                        child: Image.asset(
                          'assets/kaarbit-icon.png',
                          width: 56,
                          height: 56,
                          fit: BoxFit.cover,
                        ),
                      ),
                      const SizedBox(width: 16),
                      Expanded(
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: <Widget>[
                            Text(
                              session?.displayName ?? 'KAARBIT Member',
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: const TextStyle(
                                fontSize: 18,
                                fontWeight: FontWeight.w800,
                              ),
                            ),
                            const SizedBox(height: 4),
                            Row(
                              children: <Widget>[
                                Expanded(
                                  child: Text(
                                    session?.userId ?? '',
                                    maxLines: 1,
                                    overflow: TextOverflow.ellipsis,
                                    style: const TextStyle(
                                      color: KaarbitTheme.textMuted,
                                      fontSize: 12,
                                    ),
                                  ),
                                ),
                                if (session != null && session.userId.isNotEmpty)
                                  IconButton(
                                    tooltip: 'Copy Account UUID',
                                    visualDensity: VisualDensity.compact,
                                    onPressed: () {
                                      Clipboard.setData(
                                        ClipboardData(text: session.userId),
                                      );
                                      ScaffoldMessenger.of(context).showSnackBar(
                                        const SnackBar(
                                          content: Text('Account UUID copied.'),
                                        ),
                                      );
                                    },
                                    icon: const Icon(Icons.copy_rounded, size: 15),
                                  ),
                              ],
                            ),
                          ],
                        ),
                      ),
                      OutlinedButton.icon(
                        onPressed: appState.signOut,
                        icon: const Icon(Icons.logout_rounded, size: 18),
                        label: const Text('Sign Out'),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 16),
                if (wallet != null)
                  Container(
                    padding: const EdgeInsets.all(20),
                    decoration: BoxDecoration(
                      color: KaarbitTheme.card,
                      borderRadius: BorderRadius.circular(14),
                      border: Border.all(color: KaarbitTheme.border),
                    ),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: <Widget>[
                        const Text(
                          'Ledger Balances',
                          style: TextStyle(
                            fontSize: 15,
                            fontWeight: FontWeight.w700,
                          ),
                        ),
                        const SizedBox(height: 12),
                        Wrap(
                          spacing: 24,
                          runSpacing: 12,
                          children: <Widget>[
                            _BalanceStat(
                              label: 'Wallet',
                              value: wallet.formattedWalletBalance,
                            ),
                            _BalanceStat(
                              label: 'Creator Payable',
                              value: wallet.formattedSellerPayable,
                            ),
                            _BalanceStat(
                              label: 'Relay Earnings',
                              value: wallet.formattedRelayEarnings,
                            ),
                          ],
                        ),
                      ],
                    ),
                  ),
                if (wallet != null) const SizedBox(height: 16),
                Container(
                  padding: const EdgeInsets.all(20),
                  decoration: BoxDecoration(
                    color: KaarbitTheme.card,
                    borderRadius: BorderRadius.circular(14),
                    border: Border.all(color: KaarbitTheme.border),
                  ),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: <Widget>[
                      const Text(
                        'Control Plane Connection',
                        style: TextStyle(
                          fontSize: 15,
                          fontWeight: FontWeight.w700,
                        ),
                      ),
                      const SizedBox(height: 8),
                      Text(
                        appState.api.baseUrl,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          color: KaarbitTheme.accentHover,
                          fontSize: 13,
                        ),
                      ),
                      const SizedBox(height: 12),
                      Wrap(
                        spacing: 8,
                        runSpacing: 8,
                        children: <Widget>[
                          OutlinedButton.icon(
                            onPressed: () {
                              Clipboard.setData(
                                ClipboardData(text: appState.api.baseUrl),
                              );
                              ScaffoldMessenger.of(context).showSnackBar(
                                const SnackBar(
                                  content: Text('Server URL copied.'),
                                ),
                              );
                            },
                            icon: const Icon(Icons.copy_rounded, size: 16),
                            label: const Text('Copy URL'),
                          ),
                          ElevatedButton.icon(
                            onPressed: () => showServerUrlDialog(
                              context: context,
                              currentUrl: appState.api.baseUrl,
                              onSave: appState.setServerUrl,
                            ),
                            icon: const Icon(Icons.edit_rounded, size: 16),
                            label: const Text('Edit Server URL'),
                          ),
                        ],
                      ),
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
  const _BalanceStat({required this.label, required this.value});

  final String label;
  final String value;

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
          style: const TextStyle(
            color: KaarbitTheme.textPrimary,
            fontSize: 18,
            fontWeight: FontWeight.w800,
          ),
        ),
      ],
    );
  }
}
