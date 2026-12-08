import '../theme/kaarbit_theme.dart';

class PackItem {
  const PackItem({
    required this.packId,
    required this.sellerId,
    required this.title,
    required this.artist,
    required this.mediaType,
    this.storeId = '',
    this.storeName = '',
    this.reputationTag = 'New Seller',
    this.sellerAvgRating = 0.0,
    this.sellerRatingCount = 0,
    this.sellerVerifiedSalesCount = 0,
    this.priceCents = 0,
    this.description = '',
    this.previewTrackRelPath = '',
    this.coverArtB64 = '',
    this.coverUrl = '',
    this.tags = const <String>[],
    this.trackNames = const <String>[],
    this.fileName = '',
    this.fileCount = 1,
    this.isOwned = false,
    this.isCreator = false,
    this.isArchived = false,
    this.seederOnline = false,
    this.isTrailer = false,
    this.trailerPackId = '',
    this.seriesId = '',
    this.seriesTitle = '',
    this.episodeNumber = 0,
    this.remainingFreeDownloads = 0,
    this.nextRedownloadFeeCents = 0,
    this.createdAtUnix = 0,
    this.sales7d = 0,
    this.totalSales = 0,
    this.packAvgRating = 0.0,
    this.packRatingCount = 0,
    this.bayesianRating = 0.0,
    this.trendingScore = 0.0,
    this.servingMode = 'CREATOR_DIRECT',
  });

  final String packId;
  final String sellerId;
  final String title;
  final String artist;
  final String mediaType;
  final String storeId;
  final String storeName;
  final String reputationTag;
  final double sellerAvgRating;
  final int sellerRatingCount;
  final int sellerVerifiedSalesCount;
  final int priceCents;
  final String description;
  final String previewTrackRelPath;
  final String coverArtB64;
  final String coverUrl;
  final List<String> tags;
  final List<String> trackNames;
  final String fileName;
  final int fileCount;
  final bool isOwned;
  final bool isCreator;
  final bool isArchived;
  final bool seederOnline;
  final bool isTrailer;
  final String trailerPackId;
  final String seriesId;
  final String seriesTitle;
  final int episodeNumber;
  final int remainingFreeDownloads;
  final int nextRedownloadFeeCents;
  final int createdAtUnix;
  final int sales7d;
  final int totalSales;
  final double packAvgRating;
  final int packRatingCount;
  final double bayesianRating;
  final double trendingScore;
  final String servingMode;

  bool get hasAccess => isOwned || isCreator;
  bool get isKaarbitHosted => servingMode == 'KAARBIT_HOSTED';

  bool get isVideo {
    final upper = mediaType.toUpperCase();
    return upper == 'MOVIE' || upper == 'VIDEO';
  }

  String get formattedPrice => KaarbitTheme.formatUsdCents(priceCents);

  factory PackItem.fromDiscoveryJson(Map<String, dynamic> json) {
    final rawPack = json['pack'];
    final packMap = rawPack is Map
        ? Map<String, dynamic>.from(rawPack)
        : json;
    return PackItem(
      packId: _readString(packMap['pack_id']),
      sellerId: _readString(json['seller_id']).isNotEmpty
          ? _readString(json['seller_id'])
          : _readString(packMap['seller_id']),
      title: _readString(packMap['title'], fallback: 'Untitled Pack'),
      artist: _readString(
        packMap['artist'],
        fallback: _readString(json['store_name'], fallback: 'Unknown Creator'),
      ),
      mediaType: _readString(packMap['media_type'], fallback: 'MUSIC'),
      storeId: _readString(json['store_id']),
      storeName: _readString(json['store_name']),
      reputationTag: _readString(json['reputation_tag'], fallback: 'New Seller'),
      sellerAvgRating: _readDouble(json['seller_avg_rating']),
      sellerRatingCount: _readInt(json['seller_rating_count']),
      sellerVerifiedSalesCount: _readInt(json['seller_verified_sales_count']),
      priceCents: _readInt(packMap['price_cents'] ?? packMap['price']),
      description: _readString(packMap['description']),
      previewTrackRelPath: _readString(
        packMap['preview_track_rel_path'] ?? packMap['preview_track'],
      ),
      coverArtB64: _readString(packMap['cover_art_b64'] ?? packMap['cover_art']),
      coverUrl: _readString(packMap['cover_url']),
      tags: _readStringList(packMap['tags']),
      trackNames: _readStringList(packMap['track_names']),
      fileName: _readString(packMap['file_name']),
      fileCount: _readInt(packMap['file_count'], fallback: 1),
      isOwned: _readBool(packMap['is_owned']),
      isCreator: _readBool(packMap['is_creator']),
      isArchived: _readBool(packMap['is_archived']),
      seederOnline: _readBool(packMap['seeder_online']),
      isTrailer: _readBool(packMap['is_trailer']),
      trailerPackId: _readString(packMap['trailer_pack_id']),
      seriesId: _readString(packMap['series_id']),
      seriesTitle: _readString(packMap['series_title']),
      episodeNumber: _readInt(packMap['episode_number']),
      remainingFreeDownloads: _readInt(packMap['remaining_free_downloads']),
      nextRedownloadFeeCents: _readInt(packMap['next_redownload_fee_cents']),
      createdAtUnix: _readInt(packMap['created_at_unix']),
      sales7d: _readInt(packMap['sales_7d']),
      totalSales: _readInt(packMap['total_sales']),
      packAvgRating: _readDouble(packMap['pack_avg_rating']),
      packRatingCount: _readInt(packMap['pack_rating_count']),
      bayesianRating: _readDouble(packMap['bayesian_rating']),
      trendingScore: _readDouble(packMap['trending_score']),
      servingMode: _readString(
        packMap['serving_mode'] ?? json['serving_mode'],
        fallback: 'CREATOR_DIRECT',
      ),
    );
  }

  factory PackItem.fromCatalogJson(Map<String, dynamic> json) {
    return PackItem(
      packId: _readString(json['pack_id']),
      sellerId: _readString(json['seller_id']),
      title: _readString(json['title'], fallback: 'Untitled Pack'),
      artist: _readString(json['artist'], fallback: 'Unknown Creator'),
      mediaType: _readString(json['media_type'], fallback: 'MUSIC'),
      priceCents: _readInt(json['price_cents'] ?? json['price']),
      description: _readString(json['description']),
      previewTrackRelPath: _readString(
        json['preview_track_rel_path'] ?? json['preview_track'],
      ),
      coverArtB64: _readString(json['cover_art_b64'] ?? json['cover_art']),
      coverUrl: _readString(json['cover_url']),
      tags: _readStringList(json['tags']),
      trackNames: _readStringList(json['track_names']),
      fileName: _readString(json['file_name']),
      fileCount: _readInt(json['file_count'], fallback: 1),
      isOwned: _readBool(json['is_owned']),
      isCreator: _readBool(json['is_creator']),
      isArchived: _readBool(json['is_archived']),
      seederOnline: _readBool(json['seeder_online']),
      isTrailer: _readBool(json['is_trailer']),
      trailerPackId: _readString(json['trailer_pack_id']),
      seriesId: _readString(json['series_id']),
      seriesTitle: _readString(json['series_title']),
      episodeNumber: _readInt(json['episode_number']),
      createdAtUnix: _readInt(json['created_at_unix']),
      servingMode: _readString(json['serving_mode'], fallback: 'CREATOR_DIRECT'),
    );
  }

  static String _readString(dynamic val, {String fallback = ''}) {
    if (val is String && val.trim().isNotEmpty) {
      return val;
    }
    return fallback;
  }

  static int _readInt(dynamic val, {int fallback = 0}) {
    if (val is int) return val;
    if (val is num) return val.toInt();
    if (val is String) return int.tryParse(val) ?? fallback;
    return fallback;
  }

  static double _readDouble(dynamic val) {
    if (val is double) return val;
    if (val is num) return val.toDouble();
    if (val is String) return double.tryParse(val) ?? 0.0;
    return 0.0;
  }

  static bool _readBool(dynamic val) {
    if (val is bool) return val;
    if (val is num) return val != 0;
    if (val is String) return val.toLowerCase() == 'true' || val == '1';
    return false;
  }

  static List<String> _readStringList(dynamic val) {
    if (val is List) {
      return val.whereType<String>().toList(growable: false);
    }
    return const <String>[];
  }
}
