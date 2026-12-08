import 'pack_item.dart';

class SellerSaleEntry {
  const SellerSaleEntry({
    required this.eventType,
    required this.createdAtUtc,
    required this.receiptId,
    required this.packId,
    required this.packTitle,
    required this.buyerId,
    required this.grossAmountCents,
    required this.sellerPayableCents,
    required this.platformFeeCents,
    required this.downloadCount,
  });

  final String eventType;
  final String createdAtUtc;
  final String receiptId;
  final String packId;
  final String packTitle;
  final String buyerId;
  final int grossAmountCents;
  final int sellerPayableCents;
  final int platformFeeCents;
  final int downloadCount;

  factory SellerSaleEntry.fromJson(Map<String, dynamic> json) {
    return SellerSaleEntry(
      eventType: (json['event_type'] as String?) ?? 'PACK_PURCHASE',
      createdAtUtc: (json['created_at_utc'] as String?) ?? '',
      receiptId: (json['receipt_id'] as String?) ?? '',
      packId: (json['pack_id'] as String?) ?? '',
      packTitle: (json['pack_title'] as String?) ?? '',
      buyerId: (json['buyer_id'] as String?) ?? '',
      grossAmountCents: (json['gross_amount_cents'] as num?)?.toInt() ?? 0,
      sellerPayableCents: (json['seller_payable_cents'] as num?)?.toInt() ?? 0,
      platformFeeCents: (json['platform_fee_cents'] as num?)?.toInt() ?? 0,
      downloadCount: (json['download_count'] as num?)?.toInt() ?? 1,
    );
  }
}

class SellerSalesData {
  const SellerSalesData({
    this.sellerId = '',
    this.totalGrossCents = 0,
    this.totalSellerPayableCents = 0,
    this.sales = const <SellerSaleEntry>[],
  });

  final String sellerId;
  final int totalGrossCents;
  final int totalSellerPayableCents;
  final List<SellerSaleEntry> sales;

  factory SellerSalesData.fromJson(Map<String, dynamic> json) {
    final raw = json['sales'];
    final items = raw is List
        ? raw
            .whereType<Map<String, dynamic>>()
            .map(SellerSaleEntry.fromJson)
            .toList(growable: false)
        : const <SellerSaleEntry>[];
    return SellerSalesData(
      sellerId: (json['seller_id'] as String?) ?? '',
      totalGrossCents: (json['total_gross_cents'] as num?)?.toInt() ?? 0,
      totalSellerPayableCents:
          (json['total_seller_payable_cents'] as num?)?.toInt() ?? 0,
      sales: items,
    );
  }
}

class BuyerInvoiceEntry {
  const BuyerInvoiceEntry({
    required this.eventType,
    required this.createdAtUtc,
    required this.receiptId,
    required this.packId,
    required this.packTitle,
    required this.sellerId,
    required this.amountCents,
    required this.downloadCount,
    required this.remainingFreeDownloads,
  });

  final String eventType;
  final String createdAtUtc;
  final String receiptId;
  final String packId;
  final String packTitle;
  final String sellerId;
  final int amountCents;
  final int downloadCount;
  final int remainingFreeDownloads;

  factory BuyerInvoiceEntry.fromJson(Map<String, dynamic> json) {
    return BuyerInvoiceEntry(
      eventType: (json['event_type'] as String?) ?? 'PACK_PURCHASE',
      createdAtUtc: (json['created_at_utc'] as String?) ?? '',
      receiptId: (json['receipt_id'] as String?) ?? '',
      packId: (json['pack_id'] as String?) ?? '',
      packTitle: (json['pack_title'] as String?) ?? '',
      sellerId: (json['seller_id'] as String?) ?? '',
      amountCents: (json['amount_cents'] as num?)?.toInt() ?? 0,
      downloadCount: (json['download_count'] as num?)?.toInt() ?? 1,
      remainingFreeDownloads:
          (json['remaining_free_downloads'] as num?)?.toInt() ?? 0,
    );
  }
}

class BuyerInvoicesData {
  const BuyerInvoicesData({
    this.buyerId = '',
    this.totalSpentCents = 0,
    this.invoices = const <BuyerInvoiceEntry>[],
  });

  final String buyerId;
  final int totalSpentCents;
  final List<BuyerInvoiceEntry> invoices;

  factory BuyerInvoicesData.fromJson(Map<String, dynamic> json) {
    final raw = json['invoices'];
    final items = raw is List
        ? raw
            .whereType<Map<String, dynamic>>()
            .map(BuyerInvoiceEntry.fromJson)
            .toList(growable: false)
        : const <BuyerInvoiceEntry>[];
    return BuyerInvoicesData(
      buyerId: (json['buyer_id'] as String?) ?? '',
      totalSpentCents: (json['total_spent_cents'] as num?)?.toInt() ?? 0,
      invoices: items,
    );
  }
}

class OnlineStoreEntry {
  const OnlineStoreEntry({
    required this.storeId,
    required this.sellerId,
    required this.storeName,
    this.avatarUrl = '',
    this.storeIconB64 = '',
    this.onlinePackCount = 0,
    this.peerStatus = 'online',
    this.reputationTag = 'New Seller',
    this.avgRating = 0.0,
    this.ratingCount = 0,
    this.verifiedSalesCount = 0,
    this.featuredPack,
    this.packs = const <PackItem>[],
  });

  final String storeId;
  final String sellerId;
  final String storeName;
  final String avatarUrl;
  final String storeIconB64;
  final int onlinePackCount;
  final String peerStatus;
  final String reputationTag;
  final double avgRating;
  final int ratingCount;
  final int verifiedSalesCount;
  final PackItem? featuredPack;
  final List<PackItem> packs;

  int get effectivePackCount =>
      onlinePackCount > 0 ? onlinePackCount : packs.length;

  String get displayName =>
      storeName.trim().isNotEmpty ? storeName.trim() : 'Creator Store';

  factory OnlineStoreEntry.fromJson(Map<String, dynamic> json) {
    final storeId = (json['store_id'] as String?) ?? '';
    final sellerId = (json['seller_id'] as String?) ?? '';
    final storeName = (json['store_name'] as String?) ?? '';
    final avatarUrl = (json['avatar_url'] as String?) ?? '';
    final storeIconB64 = (json['store_icon_b64'] as String?) ?? '';
    final peerStatus = (json['peer_status'] as String?) ?? 'online';
    final repTag = (json['reputation_tag'] as String?) ?? 'New Seller';
    final avgRating = (json['avg_rating'] as num?)?.toDouble() ?? 0.0;
    final ratingCount = (json['rating_count'] as num?)?.toInt() ?? 0;
    final salesCount = (json['verified_sales_count'] as num?)?.toInt() ?? 0;

    Map<String, dynamic> wrapPack(Map<String, dynamic> raw) => <String, dynamic>{
          'store_id': storeId,
          'seller_id': sellerId,
          'store_name': storeName,
          'reputation_tag': repTag,
          'seller_avg_rating': avgRating,
          'seller_rating_count': ratingCount,
          'seller_verified_sales_count': salesCount,
          'pack': raw,
        };

    final rawPacks = json['packs'];
    final packs = <PackItem>[];
    if (rawPacks is List) {
      for (final raw in rawPacks) {
        if (raw is Map) {
          try {
            packs.add(
              PackItem.fromDiscoveryJson(
                wrapPack(Map<String, dynamic>.from(raw)),
              ),
            );
          } catch (_) {}
        }
      }
    }

    PackItem? featured;
    final rawFeatured = json['featured_pack'];
    if (rawFeatured is Map) {
      try {
        featured = PackItem.fromDiscoveryJson(
          wrapPack(Map<String, dynamic>.from(rawFeatured)),
        );
      } catch (_) {}
    } else if (packs.isNotEmpty) {
      featured = packs.first;
    }

    final rawCount = (json['online_pack_count'] as num?)?.toInt();
    return OnlineStoreEntry(
      storeId: storeId.isNotEmpty ? storeId : sellerId,
      sellerId: sellerId.isNotEmpty ? sellerId : storeId,
      storeName: storeName,
      avatarUrl: avatarUrl,
      storeIconB64: storeIconB64,
      onlinePackCount: rawCount ?? packs.length,
      peerStatus: peerStatus,
      reputationTag: repTag,
      avgRating: avgRating,
      ratingCount: ratingCount,
      verifiedSalesCount: salesCount,
      featuredPack: featured,
      packs: packs,
    );
  }
}
