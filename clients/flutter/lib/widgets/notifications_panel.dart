import 'package:material_ui/material_ui.dart';

import '../models/drop_notification.dart';
import '../theme/kaarbit_theme.dart';

Future<void> showNotificationsPanel({
  required BuildContext context,
  required List<DropNotification> notifications,
  required VoidCallback onMarkAllRead,
  required ValueChanged<String> onMarkOneRead,
}) {
  return showDialog<void>(
    context: context,
    builder: (ctx) => AlertDialog(
      title: Row(
        children: <Widget>[
          const Expanded(
            child: Text(
              'Drop Notifications',
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
            ),
          ),
          if (notifications.any((n) => !n.isRead))
            TextButton(
              onPressed: () {
                onMarkAllRead();
                Navigator.of(ctx).pop();
              },
              child: const Text('Mark all read'),
            ),
        ],
      ),
      content: SizedBox(
        width: 440,
        height: 360,
        child: notifications.isEmpty
            ? const Center(
                child: Text(
                  'No author drops yet. Follow a Series to receive drop alerts.',
                  textAlign: TextAlign.center,
                  style: TextStyle(color: KaarbitTheme.textMuted),
                ),
              )
            : ListView.separated(
                itemCount: notifications.length,
                separatorBuilder: (_, _) => const Divider(height: 1),
                itemBuilder: (context, index) {
                  final n = notifications[index];
                  return ListTile(
                    contentPadding: const EdgeInsets.symmetric(vertical: 4),
                    leading: Icon(
                      n.isRead
                          ? Icons.notifications_none_rounded
                          : Icons.notifications_active_rounded,
                      color: n.isRead
                          ? KaarbitTheme.textMuted
                          : KaarbitTheme.accentHover,
                    ),
                    title: Text(
                      n.message,
                      maxLines: 2,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        color: KaarbitTheme.textPrimary,
                        fontWeight:
                            n.isRead ? FontWeight.w400 : FontWeight.w600,
                        fontSize: 13,
                      ),
                    ),
                    subtitle: n.createdAtUtc.isNotEmpty
                        ? Text(
                            n.createdAtUtc,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: const TextStyle(
                              color: KaarbitTheme.textMuted,
                              fontSize: 11,
                            ),
                          )
                        : null,
                    trailing: n.isRead
                        ? null
                        : IconButton(
                            tooltip: 'Mark read',
                            icon: const Icon(Icons.done_rounded, size: 18),
                            onPressed: () {
                              onMarkOneRead(n.id);
                              Navigator.of(ctx).pop();
                            },
                          ),
                  );
                },
              ),
      ),
      actions: <Widget>[
        TextButton(
          onPressed: () => Navigator.of(ctx).pop(),
          child: const Text('Close'),
        ),
      ],
    ),
  );
}
