class DropNotification {
  const DropNotification({
    required this.id,
    required this.userId,
    required this.seriesId,
    required this.packId,
    required this.message,
    required this.isRead,
    this.createdAtUtc = '',
  });

  final String id;
  final String userId;
  final String seriesId;
  final String packId;
  final String message;
  final bool isRead;
  final String createdAtUtc;

  DropNotification copyWith({bool? isRead}) {
    return DropNotification(
      id: id,
      userId: userId,
      seriesId: seriesId,
      packId: packId,
      message: message,
      isRead: isRead ?? this.isRead,
      createdAtUtc: createdAtUtc,
    );
  }

  factory DropNotification.fromJson(Map<String, dynamic> json) {
    return DropNotification(
      id: (json['id'] as String?) ?? '',
      userId: (json['user_id'] as String?) ?? '',
      seriesId: (json['series_id'] as String?) ?? '',
      packId: (json['pack_id'] as String?) ?? '',
      message: (json['message'] as String?) ?? '',
      isRead: json['is_read'] == true,
      createdAtUtc: (json['created_at_utc'] as String?) ?? '',
    );
  }
}

class NotificationsResponse {
  const NotificationsResponse({
    required this.unreadCount,
    required this.notifications,
  });

  final int unreadCount;
  final List<DropNotification> notifications;
}
