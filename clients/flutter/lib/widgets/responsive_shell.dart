import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../l10n/app_localizations.dart';
import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
import 'detail_drawer.dart';
import 'kaarbit_motion.dart';
import 'notice_banner.dart';
import 'notifications_panel.dart';
import 'player_bar.dart';
import 'server_url_dialog.dart';

class ResponsiveShell extends StatefulWidget {
  const ResponsiveShell({
    super.key,
    required this.appState,
    required this.body,
  });

  final AppState appState;
  final Widget body;

  @override
  State<ResponsiveShell> createState() => _ResponsiveShellState();
}

class _ResponsiveShellState extends State<ResponsiveShell> {
  late final TextEditingController _searchController;

  @override
  void initState() {
    super.initState();
    _searchController = TextEditingController(text: widget.appState.searchQuery);
  }

  @override
  void dispose() {
    _searchController.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return LayoutBuilder(
      builder: (context, constraints) {
        final isDesktop = constraints.maxWidth >= 900;
        if (isDesktop) {
          return _buildDesktopShell(context);
        }
        return _buildMobileShell(context);
      },
    );
  }

  Widget _buildDesktopShell(BuildContext context) {
    final state = widget.appState;
    return Scaffold(
      backgroundColor: KaarbitTheme.canvas,
      body: Stack(
        children: <Widget>[
          Column(
            children: <Widget>[
              Expanded(
                child: Row(
                  children: <Widget>[
                    _KaarbitSidebar(appState: state),
                    Expanded(
                      child: Column(
                        children: <Widget>[
                          _DesktopTopBar(
                            appState: state,
                            searchController: _searchController,
                            onEditServer: () => _openServerDialog(context),
                            onOpenNotifications: () =>
                                _openNotifications(context),
                          ),
                          NoticeBanner(
                            notices: state.visibleNotices,
                            onDismiss: state.noticeStore.dismissNotice,
                          ),
                          Expanded(child: widget.body),
                        ],
                      ),
                    ),
                  ],
                ),
              ),
              DesktopPlayerBar(controller: state.playback),
            ],
          ),
          DetailInspectorDrawer(appState: state),
        ],
      ),
    );
  }

  Widget _buildMobileShell(BuildContext context) {
    final state = widget.appState;
    final l10n = AppLocalizations.of(context);
    final mobileNavTabs = <NavTab>[
      NavTab.discover,
      NavTab.liveStores,
      NavTab.series,
      NavTab.library,
      NavTab.settings,
    ];
    final selectedIdx = mobileNavTabs.indexOf(state.currentTab);

    return Scaffold(
      backgroundColor: KaarbitTheme.canvas,
      drawer: Drawer(
        width: 260,
        backgroundColor: KaarbitTheme.surface,
        child: SafeArea(
          child: _KaarbitSidebar(
            appState: state,
            onAfterSelect: () => Navigator.of(context).pop(),
          ),
        ),
      ),
      appBar: AppBar(
        titleSpacing: 4,
        title: Row(
          children: <Widget>[
            ClipRRect(
              borderRadius: BorderRadius.circular(8),
              child: Image.asset(
                'assets/kaarbit-icon.png',
                width: 28,
                height: 28,
                fit: BoxFit.cover,
              ),
            ),
            const SizedBox(width: 6),
            const Flexible(
              child: Text(
                'KAARBIT',
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: TextStyle(
                  fontWeight: FontWeight.w900,
                  letterSpacing: 0.6,
                  fontSize: 16,
                ),
              ),
            ),
            const SizedBox(width: 6),
            _OnlinePill(isOnline: state.isOnline, compact: true),
          ],
        ),
        actions: <Widget>[
          IconButton(
            tooltip: 'Server URL',
            icon: const Icon(Icons.dns_rounded),
            onPressed: () => _openServerDialog(context),
          ),
          _NotificationBellButton(
            unreadCount: state.unreadNotifications,
            onPressed: () => _openNotifications(context),
          ),
        ],
      ),
      body: Stack(
        children: <Widget>[
          Column(
            children: <Widget>[
              NoticeBanner(
                notices: state.visibleNotices,
                onDismiss: state.noticeStore.dismissNotice,
              ),
              Expanded(child: widget.body),
              MobileMiniPlayer(controller: state.playback),
            ],
          ),
          DetailInspectorDrawer(appState: state),
        ],
      ),
      bottomNavigationBar: NavigationBar(
        selectedIndex: selectedIdx >= 0 ? selectedIdx : 0,
        onDestinationSelected: (idx) => state.setTab(mobileNavTabs[idx]),
        destinations: <NavigationDestination>[
          NavigationDestination(
            icon: const Icon(Icons.explore_outlined),
            selectedIcon: const Icon(Icons.explore_rounded),
            label: l10n.navDiscover,
          ),
          NavigationDestination(
            icon: const Icon(Icons.storefront_outlined),
            selectedIcon: const Icon(Icons.storefront_rounded),
            label: l10n.navLiveStores,
          ),
          NavigationDestination(
            icon: const Icon(Icons.video_library_outlined),
            selectedIcon: const Icon(Icons.video_library_rounded),
            label: l10n.navSeries,
          ),
          NavigationDestination(
            icon: const Icon(Icons.library_music_outlined),
            selectedIcon: const Icon(Icons.library_music_rounded),
            label: l10n.navLibrary,
          ),
          NavigationDestination(
            icon: const Icon(Icons.settings_outlined),
            selectedIcon: const Icon(Icons.settings_rounded),
            label: l10n.navSettingsShort,
          ),
        ],
      ),
    );
  }

  void _openServerDialog(BuildContext context) {
    showServerUrlDialog(
      context: context,
      currentUrl: widget.appState.api.baseUrl,
      onSave: widget.appState.setServerUrl,
    );
  }

  void _openNotifications(BuildContext context) {
    widget.appState.refreshNotifications();
    showNotificationsPanel(
      context: context,
      notifications: widget.appState.notifications,
      onMarkAllRead: () => widget.appState.markNotificationsRead(),
      onMarkOneRead: (id) =>
          widget.appState.markNotificationsRead(notificationId: id),
      onInspectDrop: (n) {
        widget.appState.setTab(NavTab.discover);
        widget.appState.inspectPackById(n.packId);
      },
    );
  }
}

/// Exact 260px Left Sidebar mirroring `render_sidebar` in `ui_shell.cpp`:
/// - Brand Header (`48x48` icon + bold `KAARBIT` + `ONLINE`/`OFFLINE` badge)
/// - MAIN: `Discover`, `Series` (count badge), `My Library` (count badge)
/// - CREATOR: `Publish Pack` (green live dot), `Manage Series`, `Payouts`
/// - NODE: `Relay Mode` (amber dot), `Watermark Check`
/// - Footer: `WALLET BALANCE` card (real USD balance, username, `Copy ID`) + `Settings & Wallet`
class _KaarbitSidebar extends StatelessWidget {
  const _KaarbitSidebar({
    required this.appState,
    this.onAfterSelect,
  });

  final AppState appState;
  final VoidCallback? onAfterSelect;

  void _select(NavTab tab) {
    appState.setTab(tab);
    onAfterSelect?.call();
  }

  @override
  Widget build(BuildContext context) {
    final l10n = AppLocalizations.of(context);
    final liveStoresCount = appState.liveStores.length;
    final seriesCount = appState.seriesList.length;
    final libCount = appState.liveLibraryCount;
    final wallet = appState.walletBalance;
    final balanceText = wallet?.formattedWalletBalance ?? '\$0.00';
    final username = appState.session?.displayName ?? 'KAARBIT Member';
    final userId = appState.session?.userId ?? '';

    return Container(
      width: 260,
      decoration: const BoxDecoration(
        color: KaarbitTheme.surface,
        border: Border(right: BorderSide(color: KaarbitTheme.border)),
      ),
      padding: const EdgeInsets.all(14),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: <Widget>[
          // Brand Header
          Row(
            children: <Widget>[
              ClipRRect(
                borderRadius: BorderRadius.circular(10),
                child: Image.asset(
                  'assets/kaarbit-icon.png',
                  width: 48,
                  height: 48,
                  fit: BoxFit.cover,
                ),
              ),
              const SizedBox(width: 12),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: <Widget>[
                    const Text(
                      'KAARBIT',
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        color: KaarbitTheme.textPrimary,
                        fontSize: 21,
                        fontWeight: FontWeight.w900,
                        letterSpacing: 1.0,
                      ),
                    ),
                    const SizedBox(height: 4),
                    _OnlinePill(isOnline: appState.isOnline),
                  ],
                ),
              ),
            ],
          ),
          const SizedBox(height: 12),
          const Divider(height: 1),
          const SizedBox(height: 10),

          // Scrollable Nav Groups (MAIN / CREATOR / NODE)
          Expanded(
            child: SingleChildScrollView(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: <Widget>[
                  _SidebarSectionLabel(l10n.navSectionMain),
                  const SizedBox(height: 4),
                  _SidebarNavTile(
                    icon: Icons.explore_rounded,
                    label: l10n.navDiscover,
                    selected: appState.currentTab == NavTab.discover,
                    onTap: () => _select(NavTab.discover),
                  ),
                  const SizedBox(height: 4),
                  _SidebarNavTile(
                    key: const Key('sidebar_live_stores_tile'),
                    icon: Icons.storefront_rounded,
                    label: l10n.navLiveStores,
                    rightBadge: liveStoresCount > 0 ? '$liveStoresCount' : null,
                    statusDotColor:
                        liveStoresCount > 0 ? KaarbitTheme.ownedGreen : null,
                    selected: appState.currentTab == NavTab.liveStores,
                    onTap: () => _select(NavTab.liveStores),
                  ),
                  const SizedBox(height: 4),
                  _SidebarNavTile(
                    icon: Icons.video_library_rounded,
                    label: l10n.navSeries,
                    rightBadge: seriesCount > 0 ? '$seriesCount' : null,
                    selected: appState.currentTab == NavTab.series,
                    onTap: () => _select(NavTab.series),
                  ),
                  const SizedBox(height: 4),
                  _SidebarNavTile(
                    icon: Icons.library_music_rounded,
                    label: l10n.navLibrary,
                    rightBadge: libCount > 0 ? '$libCount' : null,
                    selected: appState.currentTab == NavTab.library,
                    onTap: () => _select(NavTab.library),
                  ),
                  const SizedBox(height: 10),
                  const Divider(height: 1),
                  const SizedBox(height: 10),

                  _SidebarSectionLabel(l10n.navSectionCreator),
                  const SizedBox(height: 4),
                  _SidebarNavTile(
                    icon: Icons.cloud_upload_rounded,
                    label: l10n.navPublishPack,
                    statusDotColor:
                        appState.isStoreOpen ? KaarbitTheme.ownedGreen : null,
                    selected: appState.currentTab == NavTab.publishPack,
                    onTap: () => _select(NavTab.publishPack),
                  ),
                  const SizedBox(height: 4),
                  _SidebarNavTile(
                    icon: Icons.subscriptions_rounded,
                    label: l10n.navManageSeries,
                    selected: appState.currentTab == NavTab.manageSeries,
                    onTap: () => _select(NavTab.manageSeries),
                  ),
                  const SizedBox(height: 4),
                  _SidebarNavTile(
                    icon: Icons.receipt_long_rounded,
                    label: l10n.navPayouts,
                    selected: appState.currentTab == NavTab.payouts,
                    onTap: () => _select(NavTab.payouts),
                  ),
                  const SizedBox(height: 10),
                  const Divider(height: 1),
                  const SizedBox(height: 10),

                  _SidebarSectionLabel(l10n.navSectionNode),
                  const SizedBox(height: 4),
                  _SidebarNavTile(
                    icon: Icons.hub_rounded,
                    label: l10n.navRelayMode,
                    statusDotColor: appState.relayStats.enabled
                        ? KaarbitTheme.warningAmber
                        : null,
                    selected: appState.currentTab == NavTab.relay,
                    onTap: () => _select(NavTab.relay),
                  ),
                  const SizedBox(height: 4),
                  _SidebarNavTile(
                    icon: Icons.verified_user_rounded,
                    label: l10n.navWatermarkCheck,
                    selected: appState.currentTab == NavTab.watermarkCheck,
                    onTap: () => _select(NavTab.watermarkCheck),
                  ),
                ],
              ),
            ),
          ),

          const SizedBox(height: 10),
          // Sidebar Footer: WALLET BALANCE card
          Container(
            padding: const EdgeInsets.all(12),
            decoration: BoxDecoration(
              color: KaarbitTheme.card,
              borderRadius: BorderRadius.circular(12),
              border: Border.all(color: KaarbitTheme.border),
            ),
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: <Widget>[
                Text(
                  l10n.walletBalanceLabel,
                  style: const TextStyle(
                    color: KaarbitTheme.textMuted,
                    fontSize: 10,
                    fontWeight: FontWeight.w700,
                    letterSpacing: 0.6,
                  ),
                ),
                const SizedBox(height: 2),
                Text(
                  balanceText,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: KaarbitTheme.tabularMetric(
                    fontSize: 19,
                    color: KaarbitTheme.ownedGreen,
                  ),
                ),
                const SizedBox(height: 6),
                Row(
                  children: <Widget>[
                    Expanded(
                      child: Text(
                        username,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          color: KaarbitTheme.textMuted,
                          fontSize: 12,
                        ),
                      ),
                    ),
                    const SizedBox(width: 6),
                    SizedBox(
                      height: 24,
                      child: OutlinedButton(
                        onPressed: userId.isEmpty
                            ? null
                            : () {
                                Clipboard.setData(ClipboardData(text: userId));
                                ScaffoldMessenger.of(context).showSnackBar(
                                  const SnackBar(
                                    content: Text('User ID copied.'),
                                    duration: Duration(seconds: 2),
                                  ),
                                );
                              },
                        style: OutlinedButton.styleFrom(
                          padding: const EdgeInsets.symmetric(horizontal: 8),
                          minimumSize: const Size(0, 24),
                          side: const BorderSide(color: KaarbitTheme.border),
                        ),
                        child: Text(
                          l10n.copyId,
                          style: const TextStyle(fontSize: 11),
                        ),
                      ),
                    ),
                  ],
                ),
              ],
            ),
          ),
          const SizedBox(height: 8),
          _SidebarNavTile(
            icon: Icons.settings_rounded,
            label: l10n.navSettingsWallet,
            selected: appState.currentTab == NavTab.settings,
            onTap: () => _select(NavTab.settings),
          ),
        ],
      ),
    );
  }
}

class _SidebarSectionLabel extends StatelessWidget {
  const _SidebarSectionLabel(this.title);

  final String title;

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 2),
      child: Text(
        title,
        style: const TextStyle(
          color: KaarbitTheme.textMuted,
          fontSize: 11,
          fontWeight: FontWeight.w700,
          letterSpacing: 0.8,
        ),
      ),
    );
  }
}

class _SidebarNavTile extends StatelessWidget {
  const _SidebarNavTile({
    super.key,
    required this.icon,
    required this.label,
    required this.selected,
    required this.onTap,
    this.rightBadge,
    this.statusDotColor,
  });

  final IconData icon;
  final String label;
  final bool selected;
  final VoidCallback onTap;
  final String? rightBadge;
  final Color? statusDotColor;

  @override
  Widget build(BuildContext context) {
    return Material(
      color: selected ? KaarbitTheme.chipSelected : Colors.transparent,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(10),
        side: selected
            ? const BorderSide(color: KaarbitTheme.activeBorder)
            : BorderSide.none,
      ),
      child: InkWell(
        borderRadius: BorderRadius.circular(10),
        hoverColor: KaarbitTheme.elevatedHover.withValues(alpha: 0.45),
        onTap: onTap,
        child: Container(
          padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 9),
          child: Row(
            children: <Widget>[
              Icon(
                icon,
                size: 18,
                color: selected
                    ? KaarbitTheme.textPrimary
                    : KaarbitTheme.textMuted,
              ),
              const SizedBox(width: 10),
              Expanded(
                child: Text(
                  label,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    color: selected
                        ? KaarbitTheme.textPrimary
                        : KaarbitTheme.textMuted,
                    fontWeight: selected ? FontWeight.w700 : FontWeight.w500,
                    fontSize: 13.5,
                  ),
                ),
              ),
              if (statusDotColor != null) ...<Widget>[
                LivePulseDot(size: 6, color: statusDotColor!),
                if (rightBadge != null && rightBadge!.isNotEmpty)
                  const SizedBox(width: 6),
              ],
              if (rightBadge != null && rightBadge!.isNotEmpty)
                Container(
                  padding: const EdgeInsets.symmetric(
                    horizontal: 6,
                    vertical: 1,
                  ),
                  decoration: BoxDecoration(
                    color: selected
                        ? KaarbitTheme.elevatedHover
                        : KaarbitTheme.card,
                    borderRadius: BorderRadius.circular(999),
                  ),
                  child: Text(
                    rightBadge!,
                    style: TextStyle(
                      color: selected
                          ? KaarbitTheme.textPrimary
                          : KaarbitTheme.textMuted,
                      fontSize: 11,
                      fontWeight: FontWeight.w700,
                    ),
                  ),
                ),
            ],
          ),
        ),
      ),
    );
  }
}

class _DesktopTopBar extends StatelessWidget {
  const _DesktopTopBar({
    required this.appState,
    required this.searchController,
    required this.onEditServer,
    required this.onOpenNotifications,
  });

  final AppState appState;
  final TextEditingController searchController;
  final VoidCallback onEditServer;
  final VoidCallback onOpenNotifications;

  String _displayHost(String raw) {
    var s = raw.trim();
    if (s.startsWith('https://')) s = s.substring(8);
    if (s.startsWith('http://')) s = s.substring(7);
    while (s.endsWith('/')) {
      s = s.substring(0, s.length - 1);
    }
    return s.isEmpty ? 'Not connected' : s;
  }

  @override
  Widget build(BuildContext context) {
    final l10n = AppLocalizations.of(context);
    final username = appState.session?.displayName ?? 'Account';
    final accountLabel =
        appState.isStoreOpen ? '$username [LIVE]' : username;

    return Container(
      height: 60,
      padding: const EdgeInsets.symmetric(horizontal: 14),
      decoration: const BoxDecoration(
        color: KaarbitTheme.surface,
        border: Border(bottom: BorderSide(color: KaarbitTheme.border)),
      ),
      child: Row(
        children: <Widget>[
          Expanded(
            flex: 3,
            child: SizedBox(
              height: 38,
              child: TextField(
                controller: searchController,
                onSubmitted: appState.setSearchQuery,
                onChanged: (v) {
                  if (v.isEmpty && appState.searchQuery.isNotEmpty) {
                    appState.setSearchQuery('');
                  }
                },
                decoration: InputDecoration(
                  hintText: l10n.searchHint,
                  prefixIcon: const Icon(Icons.search_rounded, size: 18),
                  suffixIcon: searchController.text.isNotEmpty
                      ? IconButton(
                          icon: const Icon(Icons.clear_rounded, size: 16),
                          onPressed: () {
                            searchController.clear();
                            appState.setSearchQuery('');
                          },
                        )
                      : null,
                  contentPadding: const EdgeInsets.symmetric(horizontal: 12),
                ),
              ),
            ),
          ),
          const SizedBox(width: 10),
          // Server URL Pill with status dot + Copy + Edit
          Flexible(
            flex: 2,
            child: Container(
              height: 38,
              padding: const EdgeInsets.symmetric(horizontal: 10),
              decoration: BoxDecoration(
                color: KaarbitTheme.card,
                borderRadius: BorderRadius.circular(10),
                border: Border.all(color: KaarbitTheme.border),
              ),
              child: Row(
                mainAxisSize: MainAxisSize.min,
                children: <Widget>[
                  Container(
                    width: 8,
                    height: 8,
                    decoration: BoxDecoration(
                      color: appState.isOnline
                          ? KaarbitTheme.ownedGreen
                          : KaarbitTheme.dangerRed,
                      shape: BoxShape.circle,
                    ),
                  ),
                  const SizedBox(width: 8),
                  Expanded(
                    child: Tooltip(
                      message:
                          'Server API URL: ${appState.api.baseUrl}\nStatus: ${appState.isOnline ? 'Connected' : 'Offline'}',
                      child: Text(
                        _displayHost(appState.api.baseUrl),
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                          color: KaarbitTheme.textPrimary,
                          fontSize: 12,
                        ),
                      ),
                    ),
                  ),
                  const SizedBox(width: 4),
                  SizedBox(
                    height: 26,
                    child: OutlinedButton(
                      onPressed: () {
                        Clipboard.setData(
                          ClipboardData(text: appState.api.baseUrl),
                        );
                        ScaffoldMessenger.of(context).showSnackBar(
                          SnackBar(
                            content: Text(
                              'Server URL copied: ${appState.api.baseUrl}',
                            ),
                            duration: const Duration(seconds: 2),
                          ),
                        );
                      },
                      style: OutlinedButton.styleFrom(
                        padding: const EdgeInsets.symmetric(horizontal: 8),
                        minimumSize: const Size(0, 26),
                      ),
                      child: Text(l10n.copy, style: const TextStyle(fontSize: 11)),
                    ),
                  ),
                  const SizedBox(width: 4),
                  SizedBox(
                    height: 26,
                    child: OutlinedButton(
                      onPressed: onEditServer,
                      style: OutlinedButton.styleFrom(
                        padding: const EdgeInsets.symmetric(horizontal: 8),
                        minimumSize: const Size(0, 26),
                      ),
                      child: Text(l10n.edit, style: const TextStyle(fontSize: 11)),
                    ),
                  ),
                ],
              ),
            ),
          ),
          const SizedBox(width: 8),
          _NotificationBellButton(
            unreadCount: appState.unreadNotifications,
            onPressed: onOpenNotifications,
          ),
          const SizedBox(width: 8),
          PopupMenuButton<String>(
            tooltip: 'Account & Store Status',
            onSelected: (val) {
              if (val == 'settings') {
                appState.setTab(NavTab.settings);
              } else if (val == 'logout') {
                appState.signOut();
              }
            },
            itemBuilder: (_) => const <PopupMenuEntry<String>>[
              PopupMenuItem<String>(
                value: 'settings',
                child: Row(
                  children: <Widget>[
                    Icon(Icons.settings_rounded, size: 16),
                    SizedBox(width: 8),
                    Text('Settings & Wallet'),
                  ],
                ),
              ),
              PopupMenuItem<String>(
                value: 'logout',
                child: Row(
                  children: <Widget>[
                    Icon(Icons.logout_rounded, size: 16),
                    SizedBox(width: 8),
                    Text('Sign Out'),
                  ],
                ),
              ),
            ],
            child: Container(
              height: 36,
              padding: const EdgeInsets.symmetric(horizontal: 10),
              decoration: BoxDecoration(
                color: KaarbitTheme.card,
                borderRadius: BorderRadius.circular(10),
                border: Border.all(
                  color: appState.isStoreOpen
                      ? KaarbitTheme.ownedGreen.withValues(alpha: 0.65)
                      : KaarbitTheme.border,
                ),
              ),
              child: Row(
                mainAxisSize: MainAxisSize.min,
                children: <Widget>[
                  Icon(
                    Icons.person_rounded,
                    size: 16,
                    color: appState.isStoreOpen
                        ? KaarbitTheme.ownedGreen
                        : KaarbitTheme.accentHover,
                  ),
                  const SizedBox(width: 6),
                  ConstrainedBox(
                    constraints: const BoxConstraints(maxWidth: 140),
                    child: Text(
                      accountLabel,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                        color: KaarbitTheme.textPrimary,
                        fontSize: 12,
                        fontWeight: FontWeight.w600,
                      ),
                    ),
                  ),
                ],
              ),
            ),
          ),
        ],
      ),
    );
  }
}

class _NotificationBellButton extends StatelessWidget {
  const _NotificationBellButton({
    required this.unreadCount,
    required this.onPressed,
  });

  final int unreadCount;
  final VoidCallback onPressed;

  @override
  Widget build(BuildContext context) {
    return Stack(
      clipBehavior: Clip.none,
      children: <Widget>[
        IconButton(
          tooltip: 'Drop Notifications ($unreadCount unread)',
          onPressed: onPressed,
          icon: Icon(
            unreadCount > 0
                ? Icons.notifications_active_rounded
                : Icons.notifications_none_rounded,
          ),
        ),
        if (unreadCount > 0)
          Positioned(
            right: 6,
            top: 6,
            child: IgnorePointer(
              child: Container(
                padding: const EdgeInsets.symmetric(horizontal: 5, vertical: 1),
                decoration: BoxDecoration(
                  color: KaarbitTheme.elevated,
                  borderRadius: BorderRadius.circular(999),
                  border: Border.all(color: KaarbitTheme.activeBorder),
                ),
                child: Text(
                  unreadCount > 99 ? '99+' : '$unreadCount',
                  style: const TextStyle(
                    color: KaarbitTheme.textPrimary,
                    fontSize: 10,
                    fontWeight: FontWeight.w700,
                  ),
                ),
              ),
            ),
          ),
      ],
    );
  }
}

class _OnlinePill extends StatelessWidget {
  const _OnlinePill({
    required this.isOnline,
    this.compact = false,
  });

  final bool isOnline;
  final bool compact;

  @override
  Widget build(BuildContext context) {
    final color = isOnline ? KaarbitTheme.ownedGreen : KaarbitTheme.dangerRed;
    return Container(
      padding: EdgeInsets.symmetric(
        horizontal: compact ? 6 : 8,
        vertical: 2,
      ),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.14),
        borderRadius: BorderRadius.circular(999),
        border: Border.all(color: color.withValues(alpha: 0.45)),
      ),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: <Widget>[
          Container(
            width: 7,
            height: 7,
            decoration: BoxDecoration(
              color: color,
              shape: BoxShape.circle,
            ),
          ),
          const SizedBox(width: 5),
          Text(
            isOnline ? 'ONLINE' : 'OFFLINE',
            style: TextStyle(
              color: color,
              fontSize: compact ? 9 : 10,
              fontWeight: FontWeight.w800,
              letterSpacing: 0.5,
            ),
          ),
        ],
      ),
    );
  }
}
