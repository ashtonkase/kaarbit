import 'package:material_ui/material_ui.dart';

import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';

/// 1-to-1 mirror of `render_relay_view` in `clients/desktop/src/ui_shell.cpp`.
class RelayScreen extends StatefulWidget {
  const RelayScreen({super.key, required this.appState});

  final AppState appState;

  @override
  State<RelayScreen> createState() => _RelayScreenState();
}

class _RelayScreenState extends State<RelayScreen> {
  late bool _enabled;
  late double _maxKbps;
  late double _maxCacheGb;
  bool _saving = false;
  String? _feedback;
  bool _feedbackIsError = false;

  @override
  void initState() {
    super.initState();
    final rs = widget.appState.relayStats;
    _enabled = rs.enabled;
    _maxKbps = rs.maxUploadKbps.toDouble().clamp(250.0, 20000.0);
    _maxCacheGb = rs.maxCacheGb.toDouble().clamp(1.0, 100.0);
  }

  Future<void> _applySettings() async {
    setState(() {
      _saving = true;
      _feedback = null;
    });
    try {
      await widget.appState.configureRelay(
        enabled: _enabled,
        maxUploadKbps: _maxKbps.round(),
        maxCacheGb: _maxCacheGb.round(),
      );
      if (mounted) {
        setState(() {
          _feedbackIsError = false;
          _feedback = _enabled ? 'Relay active.' : 'Relay disabled.';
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
      if (mounted) {
        setState(() => _saving = false);
      }
    }
  }

  @override
  Widget build(BuildContext context) {
    final state = widget.appState;
    final desktopSupported = state.isDesktopNodeSupported;
    final rs = state.relayStats;
    final earnings =
        state.walletBalance?.formattedRelayEarnings ?? '\$0.00';
    final onlineStoreCount = state.onlineStores.length;
    final onlinePackCount = state.onlineStores.fold<int>(
      0,
      (sum, st) => sum + st.packs.length,
    );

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
                    'Opt-In Relay Mode (Retention Engine)',
                    style: TextStyle(
                      color: KaarbitTheme.warningAmber,
                      fontSize: 20,
                      fontWeight: FontWeight.w800,
                    ),
                  ),
                  const SizedBox(height: 4),
                  const Text(
                    'Seed encrypted canonical blobs only (never watermarked audio) and earn 3% store credit.',
                    style: TextStyle(
                      color: KaarbitTheme.textMuted,
                      fontSize: 13,
                    ),
                  ),
                  const Divider(height: 24),
                  if (!desktopSupported) ...<Widget>[
                    Container(
                      key: const Key('relay_desktop_only_banner'),
                      padding: const EdgeInsets.all(12),
                      margin: const EdgeInsets.only(bottom: 14),
                      decoration: BoxDecoration(
                        color: KaarbitTheme.warningAmber.withValues(alpha: 0.14),
                        borderRadius: BorderRadius.circular(10),
                        border: Border.all(
                          color: KaarbitTheme.warningAmber.withValues(alpha: 0.6),
                        ),
                      ),
                      child: const Row(
                        children: <Widget>[
                          Icon(
                            Icons.desktop_windows_rounded,
                            color: KaarbitTheme.warningAmber,
                            size: 20,
                          ),
                          SizedBox(width: 10),
                          Expanded(
                            child: Text(
                              'Relay Seeding is a Desktop-only node feature (requires kaarbit-node on Windows).',
                              style: TextStyle(fontSize: 12),
                            ),
                          ),
                        ],
                      ),
                    ),
                  ],
                  Material(
                    type: MaterialType.transparency,
                    child: CheckboxListTile(
                      contentPadding: EdgeInsets.zero,
                      value: _enabled,
                      onChanged: desktopSupported
                          ? (v) => setState(() => _enabled = v ?? false)
                          : null,
                      title: const Text('Enable Opt-In Relay Seeding'),
                    ),
                  ),
                  const SizedBox(height: 8),
                  Text(
                    'Max Upload Speed: ${_maxKbps.round()} kbps',
                    style: const TextStyle(fontSize: 13),
                  ),
                  Slider(
                    value: _maxKbps,
                    min: 250,
                    max: 20000,
                    divisions: 79,
                    onChanged: desktopSupported
                        ? (v) => setState(() => _maxKbps = v)
                        : null,
                  ),
                  const SizedBox(height: 8),
                  Text(
                    'Max Disk Cache: ${_maxCacheGb.round()} GB',
                    style: const TextStyle(fontSize: 13),
                  ),
                  Slider(
                    value: _maxCacheGb,
                    min: 1,
                    max: 100,
                    divisions: 99,
                    onChanged: desktopSupported
                        ? (v) => setState(() => _maxCacheGb = v)
                        : null,
                  ),
                  const SizedBox(height: 12),
                  Row(
                    children: <Widget>[
                      ElevatedButton(
                        key: const Key('apply_relay_settings_btn'),
                        onPressed:
                            (!desktopSupported || _saving) ? null : _applySettings,
                        child: Text(
                          _saving ? 'Applying...' : 'Apply Relay Settings',
                        ),
                      ),
                      const SizedBox(width: 10),
                      OutlinedButton.icon(
                        onPressed: () {
                          state.rescanRelayCache();
                          state.refreshOnlineStores();
                          state.refreshAccount();
                        },
                        icon: const Icon(Icons.refresh_rounded, size: 16),
                        label: const Text('Refresh Metrics'),
                      ),
                    ],
                  ),
                  if (_feedback != null) ...<Widget>[
                    const SizedBox(height: 10),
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
                  const Divider(height: 28),
                  Wrap(
                    spacing: 24,
                    runSpacing: 14,
                    children: <Widget>[
                      _MetricBlock(
                        label: 'Status',
                        value: rs.enabled ? 'SEEDING ACTIVE' : 'DISABLED',
                        valueColor: rs.enabled
                            ? KaarbitTheme.ownedGreen
                            : KaarbitTheme.textMuted,
                      ),
                      _MetricBlock(
                        label: 'Cached Canonical Blobs',
                        value:
                            '${rs.cachedBlobs} (${rs.cachedMib.toStringAsFixed(2)} MiB)',
                      ),
                      _MetricBlock(
                        label: 'Live Relay Earnings',
                        value: earnings,
                        valueColor: KaarbitTheme.ownedGreen,
                      ),
                      _MetricBlock(
                        label: 'Online Seeder Peers',
                        value: '$onlineStoreCount store(s) / $onlinePackCount pack(s)',
                        valueColor: KaarbitTheme.accentHover,
                      ),
                    ],
                  ),
                ],
              ),
            ),
          ),
        ),
      ],
    );
  }
}

class _MetricBlock extends StatelessWidget {
  const _MetricBlock({
    required this.label,
    required this.value,
    this.valueColor,
  });

  final String label;
  final String value;
  final Color? valueColor;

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
            color: valueColor ?? KaarbitTheme.textPrimary,
            fontSize: 16,
            fontWeight: FontWeight.w800,
          ),
        ),
      ],
    );
  }
}
