import 'package:material_ui/material_ui.dart';
import 'package:flutter/services.dart';

import '../state/app_state.dart';
import '../theme/kaarbit_theme.dart';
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
      body: Column(
        children: <Widget>[
          Expanded(
            child: Row(
              children: <Widget>[
                _DesktopSidebar(appState: state),
                Expanded(
                  child: Column(
                    children: <Widget>[
                      _DesktopTopBar(
                        appState: state,
                        searchController: _searchController,
                        onEditServer: () => _openServerDialog(context),
                        onOpenNotifications: () => _openNotifications(context),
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
    );
  }

  Widget _buildMobileShell(BuildContext context) {
    final state = widget.appState;
    return Scaffold(
      backgroundColor: KaarbitTheme.canvas,
      appBar: AppBar(
        titleSpacing: 12,
        title: Row(
          children: <Widget>[
            ClipRRect(
              borderRadius: BorderRadius.circular(8),
              child: Image.asset(
                'assets/kaarbit-icon.png',
                width: 30,
                height: 30,
                fit: BoxFit.cover,
              ),
            ),
            const SizedBox(width: 8),
            const Text(
              'KAARBIT',
              style: TextStyle(
                fontWeight: FontWeight.w900,
                letterSpacing: 0.8,
                fontSize: 17,
              ),
            ),
            const SizedBox(width: 8),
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
      body: Column(
        children: <Widget>[
          NoticeBanner(
            notices: state.visibleNotices,
            onDismiss: state.noticeStore.dismissNotice,
          ),
          Expanded(child: widget.body),
          MobileMiniPlayer(controller: state.playback),
        ],
      ),
      bottomNavigationBar: NavigationBar(
        selectedIndex: state.currentTab.index,
        onDestinationSelected: (idx) => state.setTab(NavTab.values[idx]),
        destinations: const <NavigationDestination>[
          NavigationDestination(
            icon: Icon(Icons.explore_outlined),
            selectedIcon: Icon(Icons.explore_rounded),
            label: 'Discover',
          ),
          NavigationDestination(
            icon: Icon(Icons.video_library_outlined),
            selectedIcon: Icon(Icons.video_library_rounded),
            label: 'Series',
          ),
          NavigationDestination(
            icon: Icon(Icons.library_music_outlined),
            selectedIcon: Icon(Icons.library_music_rounded),
            label: 'Library',
          ),
          NavigationDestination(
            icon: Icon(Icons.person_outline_rounded),
            selectedIcon: Icon(Icons.person_rounded),
            label: 'Account',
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
    showNotificationsPanel(
      context: context,
      notifications: widget.appState.notifications,
      onMarkAllRead: () => widget.appState.markNotificationsRead(),
      onMarkOneRead: (id) =>
          widget.appState.markNotificationsRead(notificationId: id),
    );
  }
}

class _DesktopSidebar extends StatelessWidget {
  const _DesktopSidebar({required this.appState});

  final AppState appState;

  @override
  Widget build(BuildContext context) {
    return Container(
      width: 260,
      decoration: const BoxDecoration(
        color: KaarbitTheme.surface,
        border: Border(right: BorderSide(color: KaarbitTheme.border)),
      ),
      padding: const EdgeInsets.all(16),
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
                        fontSize: 20,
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
          const SizedBox(height: 24),
          _SidebarNavTile(
            icon: Icons.explore_rounded,
            label: 'Discover',
            selected: appState.currentTab == NavTab.discover,
            onTap: () => appState.setTab(NavTab.discover),
          ),
          const SizedBox(height: 6),
          _SidebarNavTile(
            icon: Icons.video_library_rounded,
            label: 'Series',
            selected: appState.currentTab == NavTab.series,
            onTap: () => appState.setTab(NavTab.series),
          ),
          const SizedBox(height: 6),
          _SidebarNavTile(
            icon: Icons.library_music_rounded,
            label: 'My Library',
            selected: appState.currentTab == NavTab.library,
            onTap: () => appState.setTab(NavTab.library),
          ),
          const SizedBox(height: 6),
          _SidebarNavTile(
            icon: Icons.person_rounded,
            label: 'Account',
            selected: appState.currentTab == NavTab.account,
            onTap: () => appState.setTab(NavTab.account),
          ),
          const Spacer(),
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
                const Text(
                  'Signed in as',
                  style: TextStyle(color: KaarbitTheme.textMuted, fontSize: 11),
                ),
                const SizedBox(height: 4),
                Text(
                  appState.session?.displayName ?? 'Guest',
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(
                    color: KaarbitTheme.textPrimary,
                    fontWeight: FontWeight.w700,
                    fontSize: 13,
                  ),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

class _SidebarNavTile extends StatelessWidget {
  const _SidebarNavTile({
    required this.icon,
    required this.label,
    required this.selected,
    required this.onTap,
  });

  final IconData icon;
  final String label;
  final bool selected;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    return Material(
      color: selected
          ? KaarbitTheme.accent.withValues(alpha: 0.18)
          : Colors.transparent,
      borderRadius: BorderRadius.circular(10),
      child: InkWell(
        borderRadius: BorderRadius.circular(10),
        onTap: onTap,
        child: Container(
          padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 11),
          decoration: BoxDecoration(
            borderRadius: BorderRadius.circular(10),
            border: Border.all(
              color: selected
                  ? KaarbitTheme.accentHover.withValues(alpha: 0.5)
                  : Colors.transparent,
            ),
          ),
          child: Row(
            children: <Widget>[
              Icon(
                icon,
                size: 20,
                color: selected
                    ? KaarbitTheme.accentHover
                    : KaarbitTheme.textMuted,
              ),
              const SizedBox(width: 12),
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
                    fontSize: 14,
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

  @override
  Widget build(BuildContext context) {
    return Container(
      height: 64,
      padding: const EdgeInsets.symmetric(horizontal: 16),
      decoration: const BoxDecoration(
        color: KaarbitTheme.surface,
        border: Border(bottom: BorderSide(color: KaarbitTheme.border)),
      ),
      child: Row(
        children: <Widget>[
          Expanded(
            flex: 3,
            child: SizedBox(
              height: 40,
              child: TextField(
                controller: searchController,
                onSubmitted: appState.setSearchQuery,
                decoration: InputDecoration(
                  hintText: 'Search tracks, movies, creators, tags...',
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
          const SizedBox(width: 12),
          Flexible(
            flex: 2,
            child: Container(
              height: 40,
              padding: const EdgeInsets.symmetric(horizontal: 10),
              decoration: BoxDecoration(
                color: KaarbitTheme.card,
                borderRadius: BorderRadius.circular(10),
                border: Border.all(color: KaarbitTheme.border),
              ),
              child: Row(
                mainAxisSize: MainAxisSize.min,
                children: <Widget>[
                  const Icon(
                    Icons.dns_rounded,
                    size: 16,
                    color: KaarbitTheme.textMuted,
                  ),
                  const SizedBox(width: 6),
                  Expanded(
                    child: Text(
                      appState.api.baseUrl,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                        color: KaarbitTheme.textPrimary,
                        fontSize: 12,
                      ),
                    ),
                  ),
                  TextButton(
                    onPressed: () {
                      Clipboard.setData(
                        ClipboardData(text: appState.api.baseUrl),
                      );
                      ScaffoldMessenger.of(context).showSnackBar(
                        const SnackBar(
                          content: Text('Server URL copied.'),
                          duration: Duration(seconds: 2),
                        ),
                      );
                    },
                    style: TextButton.styleFrom(
                      padding: const EdgeInsets.symmetric(horizontal: 8),
                      minimumSize: const Size(0, 28),
                    ),
                    child: const Text('Copy', style: TextStyle(fontSize: 12)),
                  ),
                  TextButton(
                    onPressed: onEditServer,
                    style: TextButton.styleFrom(
                      padding: const EdgeInsets.symmetric(horizontal: 8),
                      minimumSize: const Size(0, 28),
                    ),
                    child: const Text('Edit', style: TextStyle(fontSize: 12)),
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
          ActionChip(
            avatar: const CircleAvatar(
              backgroundColor: KaarbitTheme.accent,
              child: Icon(Icons.person_rounded, size: 15, color: Colors.white),
            ),
            label: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 120),
              child: Text(
                appState.session?.displayName ?? 'Account',
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
              ),
            ),
            onPressed: () => appState.setTab(NavTab.account),
          ),
        ],
      ),
    );
  }
}

class _OnlinePill extends StatelessWidget {
  const _OnlinePill({required this.isOnline, this.compact = false});

  final bool isOnline;
  final bool compact;

  @override
  Widget build(BuildContext context) {
    final color = isOnline ? KaarbitTheme.ownedGreen : KaarbitTheme.warningAmber;
    return Container(
      padding: EdgeInsets.symmetric(
        horizontal: compact ? 6 : 8,
        vertical: 2,
      ),
      decoration: BoxDecoration(
        color: color.withValues(alpha: 0.16),
        borderRadius: BorderRadius.circular(999),
        border: Border.all(color: color.withValues(alpha: 0.6)),
      ),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: <Widget>[
          Container(
            width: 6,
            height: 6,
            decoration: BoxDecoration(color: color, shape: BoxShape.circle),
          ),
          const SizedBox(width: 5),
          Text(
            isOnline ? 'Online' : 'Offline',
            style: TextStyle(
              color: color,
              fontSize: 10,
              fontWeight: FontWeight.w700,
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
          tooltip: 'Drop Notifications',
          icon: const Icon(Icons.notifications_none_rounded),
          onPressed: onPressed,
        ),
        if (unreadCount > 0)
          Positioned(
            right: 6,
            top: 6,
            child: Container(
              padding: const EdgeInsets.symmetric(horizontal: 5, vertical: 1),
              decoration: BoxDecoration(
                color: KaarbitTheme.accent,
                borderRadius: BorderRadius.circular(999),
              ),
              child: Text(
                unreadCount > 99 ? '99+' : '$unreadCount',
                style: const TextStyle(
                  color: Colors.white,
                  fontSize: 10,
                  fontWeight: FontWeight.w700,
                ),
              ),
            ),
          ),
      ],
    );
  }
}
