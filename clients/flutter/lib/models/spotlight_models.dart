class SpotlightChartItem {
  const SpotlightChartItem({
    required this.id,
    required this.category,
    required this.rank,
    this.previousRank,
    this.rankDelta = 0,
    this.isNew = false,
    required this.packId,
    this.trackIndex = 0,
    required this.title,
    this.albumTitle = '',
    required this.artistId,
    required this.artistName,
    this.mediaType = 'MUSIC',
    this.priceCents = 0,
    this.coverArtB64 = '',
    this.trailerPackId = '',
    this.previewTrackRelPath = '',
    this.demandScore = 0.0,
    this.servingMode = 'CREATOR_DIRECT',
    this.wishlistCount = 0,
    this.isWishlisted = false,
  });

  final String id;
  final String category;
  final int rank;
  final int? previousRank;
  final int rankDelta;
  final bool isNew;
  final String packId;
  final int trackIndex;
  final String title;
  final String albumTitle;
  final String artistId;
  final String artistName;
  final String mediaType;
  final int priceCents;
  final String coverArtB64;
  final String trailerPackId;
  final String previewTrackRelPath;
  final double demandScore;
  final String servingMode;
  final int wishlistCount;
  final bool isWishlisted;

  bool get isKaarbitHosted => servingMode == 'KAARBIT_HOSTED';
  bool get isMovie => category == 'movie' || mediaType.toUpperCase() == 'MOVIE';
  String get compositeKey => '$packId:$trackIndex';

  SpotlightChartItem copyWith({
    int? wishlistCount,
    bool? isWishlisted,
  }) {
    return SpotlightChartItem(
      id: id,
      category: category,
      rank: rank,
      previousRank: previousRank,
      rankDelta: rankDelta,
      isNew: isNew,
      packId: packId,
      trackIndex: trackIndex,
      title: title,
      albumTitle: albumTitle,
      artistId: artistId,
      artistName: artistName,
      mediaType: mediaType,
      priceCents: priceCents,
      coverArtB64: coverArtB64,
      trailerPackId: trailerPackId,
      previewTrackRelPath: previewTrackRelPath,
      demandScore: demandScore,
      servingMode: servingMode,
      wishlistCount: wishlistCount ?? this.wishlistCount,
      isWishlisted: isWishlisted ?? this.isWishlisted,
    );
  }

  factory SpotlightChartItem.fromJson(Map<String, dynamic> json) {
    return SpotlightChartItem(
      id: (json['id'] as String?) ?? '',
      category: (json['category'] as String?) ?? 'song',
      rank: (json['rank'] as num?)?.toInt() ?? 0,
      previousRank: (json['previous_rank'] as num?)?.toInt(),
      rankDelta: (json['rank_delta'] as num?)?.toInt() ?? 0,
      isNew: json['is_new'] as bool? ?? false,
      packId: (json['pack_id'] as String?) ?? '',
      trackIndex: (json['track_index'] as num?)?.toInt() ?? 0,
      title: (json['title'] as String?) ?? '',
      albumTitle: (json['album_title'] as String?) ?? '',
      artistId: (json['artist_id'] as String?) ?? '',
      artistName: (json['artist_name'] as String?) ?? 'Creator',
      mediaType: (json['media_type'] as String?) ?? 'MUSIC',
      priceCents: (json['price_cents'] as num?)?.toInt() ?? 0,
      coverArtB64: (json['cover_art_b64'] as String?) ?? '',
      trailerPackId: (json['trailer_pack_id'] as String?) ?? '',
      previewTrackRelPath: (json['preview_track_rel_path'] as String?) ?? '',
      demandScore: (json['demand_score'] as num?)?.toDouble() ?? 0.0,
      servingMode: (json['serving_mode'] as String?) ?? 'CREATOR_DIRECT',
      wishlistCount: (json['wishlist_count'] as num?)?.toInt() ?? 0,
      isWishlisted: json['is_wishlisted'] as bool? ?? false,
    );
  }
}

class SpotlightChartResponse {
  const SpotlightChartResponse({
    this.category = 'song',
    this.cap = 20,
    this.items = const <SpotlightChartItem>[],
  });

  final String category;
  final int cap;
  final List<SpotlightChartItem> items;

  factory SpotlightChartResponse.fromJson(Map<String, dynamic> json) {
    final raw = json['items'];
    final list = raw is List
        ? raw
            .whereType<Map<String, dynamic>>()
            .map(SpotlightChartItem.fromJson)
            .toList(growable: false)
        : const <SpotlightChartItem>[];
    return SpotlightChartResponse(
      category: (json['category'] as String?) ?? 'song',
      cap: (json['cap'] as num?)?.toInt() ?? 20,
      items: list,
    );
  }
}

class CreatorSpotlightTrackStatus {
  const CreatorSpotlightTrackStatus({
    required this.category,
    required this.packId,
    this.trackIndex = 0,
    required this.title,
    this.demandScore = 0.0,
    this.thresholdScore = 1.0,
    this.gapToTopN = 1.0,
    this.currentRank = 0,
    this.cap = 20,
    this.servingMode = 'CREATOR_DIRECT',
    this.wishlistCount = 0,
  });

  final String category;
  final String packId;
  final int trackIndex;
  final String title;
  final double demandScore;
  final double thresholdScore;
  final double gapToTopN;
  final int currentRank;
  final int cap;
  final String servingMode;
  final int wishlistCount;

  bool get isCharting => currentRank >= 1;
  bool get isKaarbitHosted => servingMode == 'KAARBIT_HOSTED';

  double get progressRatio {
    if (isCharting) return 1.0;
    if (thresholdScore <= 0.0) return 0.0;
    return (demandScore / thresholdScore).clamp(0.0, 1.0);
  }

  factory CreatorSpotlightTrackStatus.fromJson(Map<String, dynamic> json) {
    return CreatorSpotlightTrackStatus(
      category: (json['category'] as String?) ?? 'song',
      packId: (json['pack_id'] as String?) ?? '',
      trackIndex: (json['track_index'] as num?)?.toInt() ?? 0,
      title: (json['title'] as String?) ?? '',
      demandScore: (json['demand_score'] as num?)?.toDouble() ?? 0.0,
      thresholdScore: (json['threshold_score'] as num?)?.toDouble() ?? 1.0,
      gapToTopN: (json['gap_to_top_n'] as num?)?.toDouble() ?? 1.0,
      currentRank: (json['current_rank'] as num?)?.toInt() ?? 0,
      cap: (json['cap'] as num?)?.toInt() ?? 20,
      servingMode: (json['serving_mode'] as String?) ?? 'CREATOR_DIRECT',
      wishlistCount: (json['wishlist_count'] as num?)?.toInt() ?? 0,
    );
  }
}

class CreatorSpotlightStatus {
  const CreatorSpotlightStatus({
    this.creatorId = '',
    this.items = const <CreatorSpotlightTrackStatus>[],
  });

  final String creatorId;
  final List<CreatorSpotlightTrackStatus> items;

  factory CreatorSpotlightStatus.fromJson(Map<String, dynamic> json) {
    final raw = json['items'];
    final list = raw is List
        ? raw
            .whereType<Map<String, dynamic>>()
            .map(CreatorSpotlightTrackStatus.fromJson)
            .toList(growable: false)
        : const <CreatorSpotlightTrackStatus>[];
    return CreatorSpotlightStatus(
      creatorId: (json['creator_id'] as String?) ?? '',
      items: list,
    );
  }
}
