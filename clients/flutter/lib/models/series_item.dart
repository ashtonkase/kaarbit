class SeriesItem {
  const SeriesItem({
    required this.id,
    required this.creatorId,
    required this.title,
    this.description = '',
    this.coverUrl = '',
    this.mediaType = 'MUSIC',
    this.episodeCount = 0,
    this.followerCount = 0,
    this.isFollowing = false,
    this.createdAtUtc = '',
    this.latestPackId = '',
    this.latestPackTitle = '',
  });

  final String id;
  final String creatorId;
  final String title;
  final String description;
  final String coverUrl;
  final String mediaType;
  final int episodeCount;
  final int followerCount;
  final bool isFollowing;
  final String createdAtUtc;
  final String latestPackId;
  final String latestPackTitle;

  bool get isVideo {
    final upper = mediaType.toUpperCase();
    return upper == 'MOVIE' || upper == 'VIDEO';
  }

  SeriesItem copyWith({
    bool? isFollowing,
    int? followerCount,
  }) {
    return SeriesItem(
      id: id,
      creatorId: creatorId,
      title: title,
      description: description,
      coverUrl: coverUrl,
      mediaType: mediaType,
      episodeCount: episodeCount,
      followerCount: followerCount ?? this.followerCount,
      isFollowing: isFollowing ?? this.isFollowing,
      createdAtUtc: createdAtUtc,
      latestPackId: latestPackId,
      latestPackTitle: latestPackTitle,
    );
  }

  factory SeriesItem.fromJson(Map<String, dynamic> json) {
    return SeriesItem(
      id: (json['id'] as String?) ?? '',
      creatorId: (json['creator_id'] as String?) ?? '',
      title: (json['title'] as String?) ?? 'Untitled Series',
      description: (json['description'] as String?) ?? '',
      coverUrl: (json['cover_url'] as String?) ?? '',
      mediaType: (json['media_type'] as String?) ?? 'MUSIC',
      episodeCount: (json['episode_count'] as num?)?.toInt() ?? 0,
      followerCount: (json['follower_count'] as num?)?.toInt() ?? 0,
      isFollowing: json['is_following'] == true,
      createdAtUtc: (json['created_at_utc'] as String?) ?? '',
      latestPackId: (json['latest_pack_id'] as String?) ?? '',
      latestPackTitle: (json['latest_pack_title'] as String?) ?? '',
    );
  }
}
