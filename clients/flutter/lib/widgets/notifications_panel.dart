import 'package:material_ui/material_ui.dart';

import '../models/drop_notification.dart';
import '../theme/kaarbit_theme.dart';

Future<void> showNotificationsPanel({
  required BuildContext context,
  required List<DropNotification> notifications,
  required VoidCallback onMarkAllRead,
  required ValueChanged<String> onMarkOneRead,
  ValueChanged<DropNotification>? onInspectDrop,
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
                  'No author drop notifications yet.\nFollow a Series to get notified on new drops.',
                  textAlign: TextAlign.center,
                  style: TextStyle(color: KaarbitTheme.textMuted),
                ),
              )
            : ListView.separated(
                itemCount: notifications.length,
                separatorBuilder: (_, _) => const SizedBox(height: 8),
                itemBuilder: (context, index) {
                  final n = notifications[index];
                  return Container(
                    padding: const EdgeInsets.all(10),
                    decoration: BoxDecoration(
                      color: n.isRead ? KaarbitTheme.surface : KaarbitTheme.card,
                      borderRadius: BorderRadius.circular(10),
                      border: Border.all(color: KaarbitTheme.border),
                    ),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: <Widget>[
                        Row(
                          children: <Widget>[
                            if (!n.isRead) ...<Widget>[
                              const Text(
                                'NEW DROP',
                                style: TextStyle(
                                  color: KaarbitTheme.accentHover,
                                  fontSize: 10,
                                  fontWeight: FontWeight.w800,
                                ),
                              ),
                              const SizedBox(width: 8),
                            ],
                            Expanded(
                              child: Text(
                                n.createdAtUtc,
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                                style: const TextStyle(
                                  color: KaarbitTheme.textMuted,
                                  fontSize: 11,
                                ),
                              ),
                            ),
                          ],
                        ),
                        const SizedBox(height: 4),
                        Text(
                          n.message,
                          style: TextStyle(
                            color: KaarbitTheme.textPrimary,
                            fontWeight:
                                n.isRead ? FontWeight.w400 : FontWeight.w600,
                            fontSize: 13,
                          ),
                        ),
                        if (n.packId.isNotEmpty || !n.isRead) ...<Widget>[
                          const SizedBox(height: 6),
                          Row(
                            children: <Widget>[
                              if (n.packId.isNotEmpty && onInspectDrop != null)
                                OutlinedButton(
                                  onPressed: () {
                                    onMarkOneRead(n.id);
                                    Navigator.of(ctx).pop();
                                    onInspectDrop(n);
                                  },
                                  style: OutlinedButton.styleFrom(
                                    padding: const EdgeInsets.symmetric(
                                      horizontal: 10,
                                      vertical: 4,
                                    ),
                                    minimumSize: const Size(0, 28),
                                  ),
                                  child: const Text(
                                    'Inspect Drop',
                                    style: TextStyle(fontSize: 12),
                                  ),
                                ),
                              if (!n.isRead) ...<Widget>[
                                const SizedBox(width: 8),
                                TextButton(
                                  onPressed: () {
                                    onMarkOneRead(n.id);
                                    Navigator.of(ctx).pop();
                                  },
                                  child: const Text(
                                    'Mark read',
                                    style: TextStyle(fontSize: 12),
                                  ),
                                ),
                              ],
                            ],
                          ),
                        ],
                      ],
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
