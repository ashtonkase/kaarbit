class LibraryItem {
  const LibraryItem({
    required this.packId,
    required this.sellerId,
    required this.packTitle,
    required this.artist,
    required this.mediaType,
    this.source = 'purchase',
    this.isCreator = false,
    this.isArchived = false,
    this.archivedAtUtc = '',
    this.createdAtUtc = '',
    this.downloadCount = 1,
    this.remainingFreeDownloads = 2,
    this.nextRedownloadFeeCents = 0,
    this.seederOnline = false,
    this.seederRole = '',
  });

  final String packId;
  final String sellerId;
  final String packTitle;
  final String artist;
  final String mediaType;
  final String source;
  final bool isCreator;
  final bool isArchived;
  final String archivedAtUtc;
  final String createdAtUtc;
  final int downloadCount;
  final int remainingFreeDownloads;
  final int nextRedownloadFeeCents;
  final bool seederOnline;
  final String seederRole;

  bool get isVideo {
    final upper = mediaType.toUpperCase();
    return upper == 'MOVIE' || upper == 'VIDEO';
  }

  Map<String, dynamic> toJson() => <String, dynamic>{
        'pack_id': packId,
        'seller_id': sellerId,
        'pack_title': packTitle,
        'artist': artist,
        'media_type': mediaType,
        'source': source,
        'is_creator': isCreator,
        'is_archived': isArchived,
        'archived_at_utc': archivedAtUtc,
        'created_at_utc': createdAtUtc,
        'download_count': downloadCount,
        'remaining_free_downloads': remainingFreeDownloads,
        'next_redownload_fee_cents': nextRedownloadFeeCents,
        'seeder_online': seederOnline,
        'seeder_role': seederRole,
      };

  factory LibraryItem.fromJson(Map<String, dynamic> json) {
    return LibraryItem(
      packId: (json['pack_id'] as String?) ?? '',
      sellerId: (json['seller_id'] as String?) ?? '',
      packTitle: (json['pack_title'] as String?) ?? 'Untitled Pack',
      artist: (json['artist'] as String?) ?? 'Unknown Creator',
      mediaType: (json['media_type'] as String?) ?? 'MUSIC',
      source: (json['source'] as String?) ?? 'purchase',
      isCreator: json['is_creator'] == true,
      isArchived: json['is_archived'] == true,
      archivedAtUtc: (json['archived_at_utc'] as String?) ?? '',
      createdAtUtc: (json['created_at_utc'] as String?) ?? '',
      downloadCount: (json['download_count'] as num?)?.toInt() ?? 1,
      remainingFreeDownloads: (json['remaining_free_downloads'] as num?)?.toInt() ?? 0,
      nextRedownloadFeeCents: (json['next_redownload_fee_cents'] as num?)?.toInt() ?? 0,
      seederOnline: json['seeder_online'] == true,
      seederRole: (json['seeder_role'] as String?) ?? '',
    );
  }
}
