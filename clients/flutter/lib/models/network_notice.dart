class NetworkNotice {
  const NetworkNotice({
    required this.id,
    required this.title,
    required this.body,
    this.targetUserId = '',
    this.isBroadcast = false,
    this.createdAtUtc = '',
  });

  final String id;
  final String title;
  final String body;
  final String targetUserId;
  final bool isBroadcast;
  final String createdAtUtc;

  factory NetworkNotice.fromJson(Map<String, dynamic> json) {
    return NetworkNotice(
      id: (json['id'] as String?) ?? '',
      title: (json['title'] as String?) ?? 'Network Notice',
      body: (json['body'] as String?) ?? '',
      targetUserId: (json['target_user_id'] as String?) ?? '',
      isBroadcast: json['is_broadcast'] == true,
      createdAtUtc: (json['created_at_utc'] as String?) ?? '',
    );
  }
}
