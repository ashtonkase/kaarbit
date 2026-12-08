import 'dart:convert';
import 'dart:math';

import 'package:flutter/foundation.dart';
import 'package:http/http.dart' as http;
import 'package:shared_preferences/shared_preferences.dart';

import '../models/auth_session.dart';
import '../models/drop_notification.dart';
import '../models/ledger_models.dart';
import '../models/library_item.dart';
import '../models/milestone_models.dart';
import '../models/network_notice.dart';
import '../models/pack_item.dart';
import '../models/payout_models.dart';
import '../models/series_item.dart';
import '../models/spotlight_models.dart';
import '../models/wallet_balance.dart';

class ApiException implements Exception {
  const ApiException(
    this.message, {
    this.statusCode,
    this.errorCode,
    this.reason,
  });

  final String message;
  final int? statusCode;
  final String? errorCode;
  final String? reason;

  bool get isSessionInvalidated =>
      statusCode == 401 || errorCode == 'session_invalidated';

  @override
  String toString() => message;
}

class PublicConfig {
  const PublicConfig({
    required this.paystackPublicKey,
    required this.fxRateNgn,
    required this.clientDownloadUrl,
  });

  final String paystackPublicKey;
  final double fxRateNgn;
  final String clientDownloadUrl;

  factory PublicConfig.fromJson(Map<String, dynamic> json) {
    return PublicConfig(
      paystackPublicKey: (json['paystack_public_key'] as String?) ?? '',
      fxRateNgn: (json['fx_rate_ngn'] as num?)?.toDouble() ?? 1600.0,
      clientDownloadUrl: (json['client_download_url'] as String?) ?? '',
    );
  }
}

class DiscoveryResult {
  const DiscoveryResult({
    required this.items,
    required this.availableTags,
    this.activeTags = const <String>[],
    this.shelf = 'ALL',
    this.stores = const <OnlineStoreEntry>[],
  });

  final List<PackItem> items;
  final List<String> availableTags;
  final List<String> activeTags;
  final String shelf;
  final List<OnlineStoreEntry> stores;
}

class SignedReceipt {
  const SignedReceipt({
    required this.receiptId,
    required this.buyerId,
    required this.sellerId,
    required this.packId,
    required this.amountCents,
    required this.issuedAtUnix,
    required this.signatureHex,
    this.publicKeyHex = '',
    this.rawJson = const <String, dynamic>{},
  });

  final String receiptId;
  final String buyerId;
  final String sellerId;
  final String packId;
  final int amountCents;
  final int issuedAtUnix;
  final String signatureHex;
  final String publicKeyHex;
  final Map<String, dynamic> rawJson;

  factory SignedReceipt.fromJson(Map<String, dynamic> json) {
    return SignedReceipt(
      receiptId: (json['receipt_id'] as String?) ?? '',
      buyerId: (json['buyer_id'] as String?) ?? '',
      sellerId: (json['seller_id'] as String?) ?? '',
      packId: (json['pack_id'] as String?) ?? '',
      amountCents: (json['amount_cents'] as num?)?.toInt() ?? 0,
      issuedAtUnix: (json['issued_at_unix'] as num?)?.toInt() ?? 0,
      signatureHex: (json['signature_hex'] as String?) ?? '',
      publicKeyHex: (json['public_key_hex'] as String?) ?? '',
      rawJson: Map<String, dynamic>.from(json),
    );
  }
}

class TrailerPullResult {
  const TrailerPullResult({
    required this.receiptToken,
    required this.pullCount,
    required this.feeCents,
    required this.buyerBalanceCents,
    required this.sellerPayableCents,
    required this.platformFeeCents,
  });

  final SignedReceipt receiptToken;
  final int pullCount;
  final int feeCents;
  final int buyerBalanceCents;
  final int sellerPayableCents;
  final int platformFeeCents;

  factory TrailerPullResult.fromJson(Map<String, dynamic> json) {
    final rawReceipt = json['receipt_token'] is Map<String, dynamic>
        ? json['receipt_token'] as Map<String, dynamic>
        : const <String, dynamic>{};
    return TrailerPullResult(
      receiptToken: SignedReceipt.fromJson(rawReceipt),
      pullCount: (json['pull_count'] as num?)?.toInt() ?? 0,
      feeCents: (json['fee_cents'] as num?)?.toInt() ?? 0,
      buyerBalanceCents: (json['buyer_balance_cents'] as num?)?.toInt() ?? 0,
      sellerPayableCents: (json['seller_payable_cents'] as num?)?.toInt() ?? 0,
      platformFeeCents: (json['platform_fee_cents'] as num?)?.toInt() ?? 0,
    );
  }
}

class RatingResult {
  const RatingResult({
    required this.status,
    required this.ratingId,
    required this.sellerId,
    required this.reputationTag,
    required this.avgRating,
    required this.ratingCount,
  });

  final String status;
  final String ratingId;
  final String sellerId;
  final String reputationTag;
  final double avgRating;
  final int ratingCount;

  factory RatingResult.fromJson(Map<String, dynamic> json) {
    final rep = json['seller_reputation'] is Map<String, dynamic>
        ? json['seller_reputation'] as Map<String, dynamic>
        : const <String, dynamic>{};
    return RatingResult(
      status: (json['status'] as String?) ?? 'rated',
      ratingId: (json['rating_id'] as String?) ?? '',
      sellerId: (json['seller_id'] as String?) ?? '',
      reputationTag: (rep['reputation_tag'] as String?) ?? 'New Seller',
      avgRating: (rep['avg_rating'] as num?)?.toDouble() ?? 0.0,
      ratingCount: (rep['rating_count'] as num?)?.toInt() ?? 0,
    );
  }
}

class PublishPackResult {
  const PublishPackResult({
    required this.status,
    required this.packId,
    required this.mediaType,
    required this.isTrailer,
    required this.trailerPackId,
    required this.tags,
    required this.seriesId,
    required this.episodeNumber,
    required this.notificationsSent,
  });

  final String status;
  final String packId;
  final String mediaType;
  final bool isTrailer;
  final String trailerPackId;
  final List<String> tags;
  final String seriesId;
  final int episodeNumber;
  final int notificationsSent;

  factory PublishPackResult.fromJson(Map<String, dynamic> json) {
    final rawTags = json['tags'];
    return PublishPackResult(
      status: (json['status'] as String?) ?? 'published',
      packId: (json['pack_id'] as String?) ?? '',
      mediaType: (json['media_type'] as String?) ?? 'MUSIC',
      isTrailer: json['is_trailer'] == true,
      trailerPackId: (json['trailer_pack_id'] as String?) ?? '',
      tags: rawTags is List
          ? rawTags.whereType<String>().toList(growable: false)
          : const <String>[],
      seriesId: (json['series_id'] as String?) ?? '',
      episodeNumber: (json['episode_number'] as num?)?.toInt() ?? 0,
      notificationsSent: (json['notifications_sent'] as num?)?.toInt() ?? 0,
    );
  }
}

class BuyPackResult {
  const BuyPackResult({
    required this.receiptToken,
    required this.buyerBalanceCents,
    required this.sellerPayableCents,
    required this.platformFeeCents,
  });

  final SignedReceipt receiptToken;
  final int buyerBalanceCents;
  final int sellerPayableCents;
  final int platformFeeCents;

  factory BuyPackResult.fromJson(Map<String, dynamic> json) {
    final rawReceipt = json['receipt_token'] is Map<String, dynamic>
        ? json['receipt_token'] as Map<String, dynamic>
        : const <String, dynamic>{};
    return BuyPackResult(
      receiptToken: SignedReceipt.fromJson(rawReceipt),
      buyerBalanceCents: (json['buyer_balance_cents'] as num?)?.toInt() ?? 0,
      sellerPayableCents: (json['seller_payable_cents'] as num?)?.toInt() ?? 0,
      platformFeeCents: (json['platform_fee_cents'] as num?)?.toInt() ?? 0,
    );
  }
}

class RedownloadPackResult {
  const RedownloadPackResult({
    required this.receiptToken,
    required this.downloadCount,
    required this.feeCents,
    required this.buyerBalanceCents,
  });

  final SignedReceipt receiptToken;
  final int downloadCount;
  final int feeCents;
  final int buyerBalanceCents;

  factory RedownloadPackResult.fromJson(Map<String, dynamic> json) {
    final rawReceipt = json['receipt_token'] is Map<String, dynamic>
        ? json['receipt_token'] as Map<String, dynamic>
        : const <String, dynamic>{};
    return RedownloadPackResult(
      receiptToken: SignedReceipt.fromJson(rawReceipt),
      downloadCount: (json['download_count'] as num?)?.toInt() ?? 1,
      feeCents: (json['fee_cents'] as num?)?.toInt() ?? 0,
      buyerBalanceCents: (json['buyer_balance_cents'] as num?)?.toInt() ?? 0,
    );
  }
}

class HostedSpotlightDownload {
  const HostedSpotlightDownload({
    required this.bytes,
    required this.contentType,
    required this.servingMode,
  });

  final List<int> bytes;
  final String contentType;
  final String servingMode;
}

class ApiClient {
  ApiClient({
    required this._prefs,
    http.Client? httpClient,
    this._timeout = const Duration(seconds: 8),
  }) : _http = httpClient ?? http.Client() {
    _baseUrl = _normalizeUrl(
      _prefs.getString(baseUrlKey) ?? defaultBaseUrl,
    );
    final savedUserId = (_prefs.getString(userIdKey) ?? '').trim().toLowerCase();
    final savedHandle = _prefs.getString(userHandleKey) ?? '';
    final savedEmail = _prefs.getString(userEmailKey) ?? '';
    final isLocal = _prefs.getBool(localProfileKey) ?? false;
    if (savedUserId.isNotEmpty && isValidUuid(savedUserId)) {
      _session = AuthSession(
        token: savedUserId,
        userId: savedUserId,
        displayName: savedHandle.isNotEmpty ? savedHandle : 'KAARBIT Member',
        email: savedEmail,
        isLocalProfile: isLocal,
      );
    }
  }

  static const String baseUrlKey = 'kaarbit_server_base_url';
  static const String authTokenKey = 'kaarbit_auth_token';
  static const String userIdKey = 'kaarbit_user_id';
  static const String userHandleKey = 'kaarbit_user_handle';
  static const String userEmailKey = 'kaarbit_user_email';
  static const String localProfileKey = 'kaarbit_is_local_profile';

  static String get defaultBaseUrl =>
      kDebugMode ? 'http://127.0.0.1:8080' : 'https://api.kaarbit.ng';

  final SharedPreferences _prefs;
  final http.Client _http;
  final Duration _timeout;

  late String _baseUrl;
  AuthSession? _session;
  void Function(String reason)? onSessionInvalidated;

  String get baseUrl => _baseUrl;
  AuthSession? get session => _session;
  bool get isAuthenticated => _session != null && _session!.isValid;
  String get currentUserId => _session?.userId ?? '';

  /// Matches `server/src/router.cpp`:
  /// - `X-User-Id: <uuid>` (checked by Hard Ban Gate and `extract_request_user_id`)
  /// - `Authorization: Bearer <uuid>` (fallback in `extract_request_user_id`)
  Map<String, String> get authHeaders => _headersForUser(_session?.userId ?? '');

  Map<String, String> _headersForUser(String userId) {
    final headers = <String, String>{
      'Content-Type': 'application/json',
      'Accept': 'application/json',
    };
    final uid = userId.trim();
    if (uid.isNotEmpty) {
      headers['X-User-Id'] = uid;
      headers['Authorization'] = 'Bearer $uid';
    }
    return headers;
  }

  Future<void> setBaseUrl(String rawUrl) async {
    final normalized = _normalizeUrl(rawUrl);
    if (normalized.isEmpty) {
      throw const ApiException('Server URL cannot be empty.');
    }
    final uri = Uri.tryParse(normalized);
    if (uri == null ||
        (uri.scheme != 'http' && uri.scheme != 'https') ||
        uri.host.isEmpty) {
      throw const ApiException('Server URL must start with http:// or https://');
    }
    _baseUrl = normalized;
    await _prefs.setString(baseUrlKey, _baseUrl);
  }

  /// `GET /api/config/public`
  Future<PublicConfig> fetchPublicConfig() async {
    final uri = _buildUri('/api/config/public', const <String, dynamic>{});
    final data = await _getJson(uri);
    return PublicConfig.fromJson(data);
  }

  Future<bool> checkHealth() async {
    try {
      await fetchPublicConfig();
      return true;
    } catch (_) {
      return false;
    }
  }

  /// Authenticates a KAARBIT Account UUID against `server.exe` by verifying
  /// reachability and ban status via `GET /wallet/balance?user_id=<uuid>` with
  /// `X-User-Id` and `Authorization: Bearer` headers.
  ///
  /// Note: `server/src/router.cpp` uses passwordless UUID identity (no
  /// `/auth/login` or `/auth/register` routes).
  Future<AuthSession> signInWithUuid({
    required String userId,
    String displayName = '',
    String email = '',
  }) async {
    final normalizedId = userId.trim().toLowerCase();
    if (!isValidUuid(normalizedId)) {
      throw const ApiException(
        'Please enter a valid 36-character UUID (e.g. 550e8400-e29b-41d4-a716-446655440000).',
      );
    }

    final trimmedName = displayName.trim();
    final trimmedEmail = email.trim();
    final fallbackName = trimmedEmail.contains('@')
        ? trimmedEmail.split('@').first
        : 'KAARBIT Member';
    final resolvedName =
        trimmedName.isNotEmpty ? trimmedName : fallbackName;

    try {
      final res = await _http
          .post(
            Uri.parse('$_baseUrl/auth/register'),
            headers: _headersForUser(normalizedId),
            body: jsonEncode(<String, dynamic>{
              'user_id': normalizedId,
              'display_name': resolvedName,
              'email': trimmedEmail,
            }),
          )
          .timeout(_timeout);
      _decodeResponse(res);
    } on ApiException catch (e) {
      if (e.statusCode != 404) rethrow;
      // Fallback for older server builds without /auth/register.
      final uri = _buildUri('/wallet/balance', <String, dynamic>{
        'user_id': normalizedId,
      });
      await _getJson(uri, headersOverride: _headersForUser(normalizedId));
    } catch (e) {
      throw ApiException('Network error: $e');
    }

    final session = AuthSession(
      token: normalizedId,
      userId: normalizedId,
      displayName: resolvedName,
      email: trimmedEmail,
      isLocalProfile: false,
    );
    await _persistSession(session);
    return session;
  }

  /// Verifies the cached session against `GET /me`. Returns `false` if the
  /// server responds with 401 `session_invalidated` (triggering
  /// [onSessionInvalidated]), or `true` if valid or on legacy servers (404).
  Future<bool> verifySession() async {
    if (!isAuthenticated) return false;
    try {
      final uri = _buildUri('/me', const <String, dynamic>{});
      await _getJson(uri);
      return true;
    } on ApiException catch (e) {
      if (e.isSessionInvalidated) {
        return false;
      }
      // Do not log user out on transient network errors or legacy 404.
      return true;
    }
  }

  Future<void> openStore({
    String storeName = '',
    String storeIconB64 = '',
  }) async {
    final uid = _requireUserId();
    try {
      await _postJson('/stores/open', <String, dynamic>{
        'store_id': uid,
        'seller_id': uid,
        'peer_id': uid,
        if (storeName.trim().isNotEmpty) 'store_name': storeName.trim(),
        if (storeIconB64.isNotEmpty) 'store_icon_b64': storeIconB64,
      });
    } on ApiException catch (e) {
      if (e.statusCode != 404) rethrow;
    }
  }

  Future<void> closeStore() async {
    final uid = currentUserId;
    if (uid.isEmpty) return;
    try {
      await _postJson('/stores/close', <String, dynamic>{
        'store_id': uid,
        'seller_id': uid,
      });
    } on ApiException catch (e) {
      if (e.statusCode != 404) rethrow;
    }
  }

  /// Generates a fresh RFC 4122 UUIDv4 account ID and verifies it against
  /// `server.exe` via `GET /wallet/balance?user_id=<uuid>`.
  Future<AuthSession> createInstantAccount({
    String displayName = '',
    String email = '',
  }) {
    return signInWithUuid(
      userId: generateUuidV4(),
      displayName: displayName,
      email: email,
    );
  }

  Future<void> signOut() async {
    _session = null;
    await _prefs.remove(authTokenKey);
    await _prefs.remove(userIdKey);
    await _prefs.remove(userHandleKey);
    await _prefs.remove(userEmailKey);
    await _prefs.remove(localProfileKey);
  }

  /// `GET /stores/discovery` — returns ONLY packs from currently online stores
  /// (mirrors `render_storefront_view` in `clients/desktop/src/ui_shell.cpp`,
  /// never falling back to offline DB rows from `GET /packs`).
  Future<DiscoveryResult> fetchDiscovery({
    String? shelf,
    String? mediaType,
    String? query,
    String? sellerId,
    List<String> tags = const <String>[],
    bool trustedOnly = false,
  }) async {
    final params = <String, dynamic>{};
    if (shelf != null && shelf.isNotEmpty && shelf != 'ALL') {
      params['shelf'] = shelf;
    }
    if (mediaType != null && mediaType.isNotEmpty && mediaType != 'ALL') {
      params['media_type'] = mediaType;
    }
    if (query != null && query.trim().isNotEmpty) {
      params['q'] = query.trim();
    }
    if (sellerId != null && sellerId.trim().isNotEmpty) {
      params['seller_id'] = sellerId.trim();
    }
    if (currentUserId.isNotEmpty) {
      params['buyer_id'] = currentUserId;
    }
    if (tags.isNotEmpty) {
      params['tag'] = tags;
    }
    if (trustedOnly) {
      params['trusted_only'] = '1';
    }

    final uri = _buildUri('/stores/discovery', params);
    final data = await _getJson(uri);
    final rawItems = data['items'];
    final items = <PackItem>[];
    if (rawItems is List) {
      for (final entry in rawItems) {
        if (entry is Map) {
          try {
            final parsed =
                PackItem.fromDiscoveryJson(Map<String, dynamic>.from(entry));
            if (!parsed.isTrailer) {
              items.add(parsed);
            }
          } catch (_) {}
        }
      }
    }

    final rawStores = data['stores'];
    final stores = <OnlineStoreEntry>[];
    if (rawStores is List) {
      for (final raw in rawStores) {
        if (raw is Map) {
          try {
            stores.add(
              OnlineStoreEntry.fromJson(Map<String, dynamic>.from(raw)),
            );
          } catch (_) {}
        }
      }
    }

    final rawAvailTags = data['available_tags'];
    final availableTags = rawAvailTags is List
        ? rawAvailTags.whereType<String>().toList(growable: false)
        : <String>[];
    final rawActiveTags = data['active_tags'];
    final activeTags = rawActiveTags is List
        ? rawActiveTags.whereType<String>().toList(growable: false)
        : <String>[];
    final resolvedShelf = (data['shelf'] as String?) ?? (shelf ?? 'ALL');

    return DiscoveryResult(
      items: items,
      availableTags: availableTags,
      activeTags: activeTags,
      shelf: resolvedShelf,
      stores: stores,
    );
  }

  /// `GET /packs`
  Future<List<PackItem>> fetchCatalogPacks({
    String? mediaType,
    String? query,
    String? sellerId,
    List<String> tags = const <String>[],
  }) async {
    final params = <String, dynamic>{};
    if (currentUserId.isNotEmpty) {
      params['user_id'] = currentUserId;
    }
    if (mediaType != null && mediaType.isNotEmpty && mediaType != 'ALL') {
      params['media_type'] = mediaType;
    }
    if (query != null && query.trim().isNotEmpty) {
      params['q'] = query.trim();
    }
    if (sellerId != null && sellerId.trim().isNotEmpty) {
      params['seller_id'] = sellerId.trim();
    }
    if (tags.isNotEmpty) {
      params['tag'] = tags;
    }
    final uri = _buildUri('/packs', params);
    final data = await _getJson(uri);
    final rawPacks = data['packs'];
    if (rawPacks is! List) return const <PackItem>[];
    final packs = <PackItem>[];
    for (final raw in rawPacks) {
      if (raw is Map) {
        try {
          packs.add(PackItem.fromCatalogJson(Map<String, dynamic>.from(raw)));
        } catch (_) {}
      }
    }
    return packs;
  }

  /// `POST /ratings`
  Future<RatingResult> submitRating({
    required String receiptId,
    required int stars,
    String comment = '',
  }) async {
    final uid = _requireUserId();
    final data = await _postJson('/ratings', <String, dynamic>{
      'receipt_id': receiptId,
      'buyer_id': uid,
      'stars': stars,
      'comment': comment,
    });
    return RatingResult.fromJson(data);
  }

  /// `GET /library?user_id=<uuid>&archived=true|false`
  Future<List<LibraryItem>> fetchLibrary({bool archived = false}) async {
    final uid = _requireUserId();
    final uri = _buildUri('/library', <String, dynamic>{
      'user_id': uid,
      'archived': archived ? 'true' : 'false',
    });
    final data = await _getJson(uri);
    final rawItems = data['items'];
    if (rawItems is! List) return const <LibraryItem>[];
    return rawItems
        .whereType<Map<String, dynamic>>()
        .map(LibraryItem.fromJson)
        .toList(growable: false);
  }

  /// `GET /buyer/owned?buyer_id=<uuid>&archived=true|false`
  Future<List<LibraryItem>> fetchBuyerOwned({bool archived = false}) async {
    final uid = _requireUserId();
    final uri = _buildUri('/buyer/owned', <String, dynamic>{
      'buyer_id': uid,
      'archived': archived ? 'true' : 'false',
    });
    final data = await _getJson(uri);
    final rawItems = data['owned_packs'];
    if (rawItems is! List) return const <LibraryItem>[];
    return rawItems
        .whereType<Map<String, dynamic>>()
        .map(LibraryItem.fromJson)
        .toList(growable: false);
  }

  /// `POST /library/{pack_id}/delete`
  Future<void> deleteLibraryPack(String packId) async {
    final uid = _requireUserId();
    await _postJson(
      '/library/${Uri.encodeComponent(packId)}/delete',
      <String, dynamic>{'user_id': uid},
    );
  }

  /// `POST /library/{pack_id}/restore`
  Future<void> restoreLibraryPack(String packId) async {
    final uid = _requireUserId();
    await _postJson(
      '/library/${Uri.encodeComponent(packId)}/restore',
      <String, dynamic>{'user_id': uid},
    );
  }

  /// `GET /series`
  Future<List<SeriesItem>> fetchSeries({
    String? mediaType,
    String? creatorId,
  }) async {
    final params = <String, dynamic>{};
    if (currentUserId.isNotEmpty) {
      params['user_id'] = currentUserId;
    }
    if (creatorId != null && creatorId.trim().isNotEmpty) {
      params['creator_id'] = creatorId.trim();
    }
    if (mediaType != null && mediaType.isNotEmpty && mediaType != 'ALL') {
      params['media_type'] = mediaType;
    }
    final uri = _buildUri('/series', params);
    final data = await _getJson(uri);
    final rawSeries = data['series'];
    if (rawSeries is! List) return const <SeriesItem>[];
    return rawSeries
        .whereType<Map<String, dynamic>>()
        .map(SeriesItem.fromJson)
        .toList(growable: false);
  }

  /// `POST /series/{series_id}/follow` or `/unfollow`
  Future<SeriesItem?> toggleSeriesFollow(
    SeriesItem series, {
    required bool follow,
  }) async {
    final uid = _requireUserId();
    final action = follow ? 'follow' : 'unfollow';
    final data = await _postJson(
      '/series/${Uri.encodeComponent(series.id)}/$action',
      <String, dynamic>{'user_id': uid},
    );
    return series.copyWith(
      isFollowing: data['is_following'] == true,
      followerCount: (data['follower_count'] as num?)?.toInt() ?? series.followerCount,
    );
  }

  /// `GET /notifications?user_id=<uuid>[&unread_only=1]`
  Future<NotificationsResponse> fetchNotifications({bool unreadOnly = false}) async {
    final uid = _requireUserId();
    final uri = _buildUri('/notifications', <String, dynamic>{
      'user_id': uid,
      if (unreadOnly) 'unread_only': '1',
    });
    final data = await _getJson(uri);
    final raw = data['notifications'];
    final items = raw is List
        ? raw
            .whereType<Map<String, dynamic>>()
            .map(DropNotification.fromJson)
            .toList(growable: false)
        : const <DropNotification>[];
    final unreadCount = (data['unread_count'] as num?)?.toInt() ??
        items.where((n) => !n.isRead).length;
    return NotificationsResponse(unreadCount: unreadCount, notifications: items);
  }

  /// `POST /notifications/read`
  Future<int> markNotificationsRead({String? notificationId}) async {
    final uid = _requireUserId();
    final data = await _postJson('/notifications/read', <String, dynamic>{
      'user_id': uid,
      if (notificationId != null && notificationId.isNotEmpty)
        'notification_id': notificationId,
    });
    return (data['unread_count'] as num?)?.toInt() ?? 0;
  }

  /// `GET /messages?user_id=<uuid>`
  Future<List<NetworkNotice>> fetchNotices() async {
    final uid = currentUserId;
    if (uid.isEmpty || !isValidUuid(uid)) {
      return const <NetworkNotice>[];
    }
    final uri = _buildUri('/messages', <String, dynamic>{'user_id': uid});
    final data = await _getJson(uri);
    final raw = data['messages'];
    if (raw is! List) return const <NetworkNotice>[];
    return raw
        .whereType<Map<String, dynamic>>()
        .map(NetworkNotice.fromJson)
        .toList(growable: false);
  }

  /// `GET /wallet/balance?user_id=<uuid>`
  Future<WalletBalance?> fetchWalletBalance() async {
    final uid = currentUserId;
    if (uid.isEmpty || !isValidUuid(uid)) return null;
    final uri = _buildUri('/wallet/balance', <String, dynamic>{'user_id': uid});
    final data = await _getJson(uri);
    return WalletBalance.fromJson(data);
  }

  /// `POST /trailer/pull` — authorizes a P2P trailer/preview pull and returns a
  /// signed receipt token.
  Future<TrailerPullResult> pullTrailer({
    required String sellerId,
    required String trailerPackId,
    String packTitle = '',
    String fxRateNgn = '',
  }) async {
    final uid = _requireUserId();
    final data = await _postJson('/trailer/pull', <String, dynamic>{
      'buyer_id': uid,
      'seller_id': sellerId,
      'trailer_pack_id': trailerPackId,
      if (fxRateNgn.isNotEmpty) 'fx_rate_ngn': fxRateNgn,
      if (packTitle.isNotEmpty) 'pack_title': packTitle,
    });
    return TrailerPullResult.fromJson(data);
  }

  /// `GET /store` (or `https://store.kaarbit.ng/` when pointing at production)
  String storeCheckoutUrl(String packId) {
    if (_baseUrl == 'https://api.kaarbit.ng') {
      return 'https://store.kaarbit.ng/?pack=${Uri.encodeComponent(packId)}';
    }
    return '$_baseUrl/store?pack=${Uri.encodeComponent(packId)}';
  }

  /// Exact share URL mirrored from `ui_shell.cpp`: `https://store.kaarbit.ng/?pack=<id>`.
  String packShareUrl(String packId) =>
      'https://store.kaarbit.ng/?pack=${Uri.encodeComponent(packId)}';

  /// Exact share URL mirrored from `ui_shell.cpp`: `https://store.kaarbit.ng/?series=<id>`.
  String seriesShareUrl(String seriesId) =>
      'https://store.kaarbit.ng/?series=${Uri.encodeComponent(seriesId)}';

  /// `POST /packs/publish` — mirrors `ControlPlaneClient::publish_pack`
  Future<PublishPackResult> publishPack({
    required String packId,
    required String title,
    required String artist,
    required String mediaType,
    required int priceCents,
    required List<String> tags,
    bool isTrailer = false,
    String trailerPackId = '',
    String description = '',
    String previewTrackRelPath = '',
    String coverArtB64 = '',
    bool hasInlineTrailer = false,
    String trailerTitle = '',
    String seriesId = '',
    int episodeNumber = 0,
    String fileName = '',
    int fileCount = 1,
    List<String> trackNames = const <String>[],
  }) async {
    final uid = _requireUserId();
    final data = await _postJson('/packs/publish', <String, dynamic>{
      'pack_id': packId,
      'seller_id': uid,
      'title': title,
      'artist': artist,
      'media_type': mediaType.toUpperCase(),
      'is_trailer': isTrailer,
      'trailer_pack_id': trailerPackId,
      'price_cents': priceCents,
      if (description.isNotEmpty) 'description': description,
      if (previewTrackRelPath.isNotEmpty)
        'preview_track_rel_path': previewTrackRelPath,
      'cover_art_b64': coverArtB64,
      'has_inline_trailer': hasInlineTrailer,
      'trailer_title': trailerTitle,
      'tags': tags,
      'series_id': seriesId,
      'episode_number': episodeNumber,
      if (fileName.isNotEmpty) 'file_name': fileName,
      if (fileCount > 0) 'file_count': fileCount,
      if (trackNames.isNotEmpty) 'track_names': trackNames,
    });
    return PublishPackResult.fromJson(data);
  }

  /// `PUT /packs/:id` — updates pack metadata (and preview track / trailer) in-place.
  Future<Map<String, dynamic>> updatePack({
    required String packId,
    required String title,
    required String artist,
    required String mediaType,
    required int priceCents,
    required List<String> tags,
    String description = '',
    String trailerPackId = '',
    String oldTrailerPackId = '',
    String coverArtB64 = '',
    bool hasInlineTrailer = false,
    String trailerTitle = '',
    String previewTrackRelPath = '',
    String seriesId = '',
    int episodeNumber = 0,
    String fileName = '',
    int fileCount = 1,
    List<String> trackNames = const <String>[],
  }) async {
    final uid = _requireUserId();
    return _putJson('/packs/${Uri.encodeComponent(packId)}', <String, dynamic>{
      'pack_id': packId,
      'seller_id': uid,
      'title': title,
      'artist': artist,
      'media_type': mediaType.toUpperCase(),
      'price_cents': priceCents,
      'description': description,
      'trailer_pack_id': trailerPackId,
      if (oldTrailerPackId.isNotEmpty)
        'old_trailer_pack_id': oldTrailerPackId,
      'cover_art_b64': coverArtB64,
      'has_inline_trailer': hasInlineTrailer,
      'trailer_title': trailerTitle,
      'preview_track_rel_path': previewTrackRelPath,
      'tags': tags,
      'series_id': seriesId,
      'episode_number': episodeNumber,
      if (fileName.isNotEmpty) 'file_name': fileName,
      if (fileCount > 0) 'file_count': fileCount,
      if (trackNames.isNotEmpty) 'track_names': trackNames,
    });
  }

  /// `POST /packs/:id/unmount` — removes a pack from active P2P seeding/storefront
  /// while keeping the creator's store open.
  Future<void> unmountPack({
    required String packId,
    String trailerPackId = '',
  }) async {
    final uid = _requireUserId();
    await _postJson(
      '/packs/${Uri.encodeComponent(packId)}/unmount',
      <String, dynamic>{
        'seller_id': uid,
        if (trailerPackId.isNotEmpty) 'trailer_pack_id': trailerPackId,
      },
    );
  }

  /// `GET /stores/:sellerOrStoreId/packs` — fetches a live creator's storefront
  /// metadata and mounted pack catalog, with fallback to `/catalog?seller_id=...`.
  Future<OnlineStoreEntry?> fetchStorePacks(String sellerOrStoreId) async {
    final id = sellerOrStoreId.trim();
    if (id.isEmpty) return null;
    final params = <String, dynamic>{};
    if (currentUserId.isNotEmpty) {
      params['buyer_id'] = currentUserId;
    }
    try {
      final uri = _buildUri('/stores/${Uri.encodeComponent(id)}/packs', params);
      final data = await _getJson(uri);
      return OnlineStoreEntry.fromJson(data);
    } on ApiException catch (e) {
      if (e.statusCode != 404) rethrow;
    } catch (_) {}

    try {
      final disc = await fetchDiscovery(sellerId: id);
      if (disc.stores.isNotEmpty) {
        return disc.stores.first;
      }
      final live = await fetchLiveStores();
      final low = id.toLowerCase();
      for (final st in live) {
        if (st.sellerId.toLowerCase() == low ||
            st.storeId.toLowerCase() == low) {
          return st;
        }
      }
    } catch (_) {}
    return null;
  }

  /// `GET /stores/live` — returns all currently online creator stores with
  /// avatar, pack count, peer status, featured pack, and full catalog.
  Future<List<OnlineStoreEntry>> fetchLiveStores({
    String? mediaType,
    String? query,
  }) async {
    final params = <String, dynamic>{};
    if (mediaType != null && mediaType.isNotEmpty && mediaType != 'ALL') {
      params['media_type'] = mediaType;
    }
    if (query != null && query.trim().isNotEmpty) {
      params['q'] = query.trim();
    }
    if (currentUserId.isNotEmpty) {
      params['buyer_id'] = currentUserId;
    }
    try {
      final uri = _buildUri('/stores/live', params);
      final data = await _getJson(uri);
      final rawStores = data['stores'];
      if (rawStores is List) {
        final stores = <OnlineStoreEntry>[];
        for (final raw in rawStores) {
          if (raw is Map) {
            try {
              stores.add(
                OnlineStoreEntry.fromJson(Map<String, dynamic>.from(raw)),
              );
            } catch (_) {}
          }
        }
        return stores;
      }
    } catch (_) {
      // Fallback to /stores/online if talking to an older server build.
    }
    return fetchOnlineStores(mediaType: mediaType, query: query);
  }

  /// `POST /series` — mirrors `ControlPlaneClient::create_series`
  Future<SeriesItem> createSeries({
    required String title,
    String description = '',
    String coverUrl = '',
    String mediaType = 'MUSIC',
  }) async {
    final uid = _requireUserId();
    final data = await _postJson('/series', <String, dynamic>{
      'creator_id': uid,
      'title': title,
      'description': description,
      'cover_url': coverUrl,
      'media_type': mediaType.toUpperCase(),
    });
    final rawSeries = data['series'] is Map<String, dynamic>
        ? data['series'] as Map<String, dynamic>
        : data;
    return SeriesItem.fromJson(rawSeries);
  }

  /// `GET /stores/online` — mirrors `ControlPlaneClient::fetch_online_stores`
  Future<List<OnlineStoreEntry>> fetchOnlineStores({
    String? mediaType,
    String? query,
    String? sort,
    bool trustedOnly = false,
    List<String> tags = const <String>[],
  }) async {
    final params = <String, dynamic>{};
    if (mediaType != null && mediaType.isNotEmpty && mediaType != 'ALL') {
      params['media_type'] = mediaType;
    }
    if (query != null && query.trim().isNotEmpty) {
      params['q'] = query.trim();
    }
    if (sort != null && sort.isNotEmpty) {
      params['sort'] = sort;
    }
    if (trustedOnly) {
      params['trusted_only'] = '1';
    }
    if (currentUserId.isNotEmpty) {
      params['buyer_id'] = currentUserId;
    }
    if (tags.isNotEmpty) {
      params['tag'] = tags;
    }
    final uri = _buildUri('/stores/online', params);
    final data = await _getJson(uri);
    final rawStores = data['stores'];
    if (rawStores is! List) return const <OnlineStoreEntry>[];
    final stores = <OnlineStoreEntry>[];
    for (final raw in rawStores) {
      if (raw is Map) {
        try {
          stores.add(OnlineStoreEntry.fromJson(Map<String, dynamic>.from(raw)));
        } catch (_) {}
      }
    }
    return stores;
  }

  /// `GET /seller/sales?seller_id=<uuid>`
  Future<SellerSalesData> fetchSellerSales() async {
    final uid = _requireUserId();
    final uri = _buildUri('/seller/sales', <String, dynamic>{'seller_id': uid});
    final data = await _getJson(uri);
    return SellerSalesData.fromJson(data);
  }

  /// `GET /buyer/invoices?buyer_id=<uuid>`
  Future<BuyerInvoicesData> fetchBuyerInvoices() async {
    final uid = _requireUserId();
    final uri = _buildUri('/buyer/invoices', <String, dynamic>{'buyer_id': uid});
    final data = await _getJson(uri);
    return BuyerInvoicesData.fromJson(data);
  }

  /// `POST /buy`
  Future<BuyPackResult> buyPack({
    required String sellerId,
    required String packId,
    required int amountCents,
    String packTitle = '',
    String fxRateNgn = '1600.0000',
  }) async {
    final uid = _requireUserId();
    final data = await _postJson('/buy', <String, dynamic>{
      'buyer_id': uid,
      'seller_id': sellerId,
      'pack_id': packId,
      'amount_cents': amountCents,
      'fx_rate_ngn': fxRateNgn,
      if (packTitle.isNotEmpty) 'pack_title': packTitle,
    });
    return BuyPackResult.fromJson(data);
  }

  /// `POST /redownload`
  Future<RedownloadPackResult> redownloadPack({
    required String packId,
    String fxRateNgn = '1600.0000',
  }) async {
    final uid = _requireUserId();
    final data = await _postJson('/redownload', <String, dynamic>{
      'buyer_id': uid,
      'pack_id': packId,
      'fx_rate_ngn': fxRateNgn,
    });
    return RedownloadPackResult.fromJson(data);
  }

  /// `POST /reports`
  Future<String> submitAbuseReport({
    required String targetUserId,
    required String packId,
    required String receiptId,
    required String category,
    required String details,
  }) async {
    final uid = _requireUserId();
    final data = await _postJson('/reports', <String, dynamic>{
      'reporter_id': uid,
      'target_user_id': targetUserId,
      'pack_id': packId,
      'receipt_id': receiptId,
      'category': category,
      'details': details,
    });
    return (data['report_id'] as String?) ?? '';
  }

  /// `POST /webhook/paddle` with genuine HMAC-SHA256 `Paddle-Signature`
  /// (exact mirror of `ControlPlaneClient::simulate_paddle_topup`).
  Future<int> simulatePaddleTopup({
    required String webhookSecret,
    required int amountCents,
    String fxRateNgn = '1600.0000',
  }) async {
    final uid = _requireUserId();
    final eventId = 'evt_flutter_${generateUuidV4()}';
    final bodyJson = jsonEncode(<String, dynamic>{
      'event_id': eventId,
      'event_type': 'transaction.completed',
      'buyer_id': uid,
      'amount_cents': amountCents,
      'fx_rate_ngn': fxRateNgn,
    });
    final ts = (DateTime.now().millisecondsSinceEpoch ~/ 1000).toString();
    final sig = _computePaddleSignature(webhookSecret, ts, bodyJson);

    final headers = Map<String, String>.from(authHeaders);
    headers['Paddle-Signature'] = sig;

    try {
      final res = await _http
          .post(
            Uri.parse('$_baseUrl/webhook/paddle'),
            headers: headers,
            body: bodyJson,
          )
          .timeout(_timeout);
      final parsed = _decodeResponse(res);
      return (parsed['balance_cents'] as num?)?.toInt() ?? 0;
    } on ApiException {
      rethrow;
    } catch (e) {
      throw ApiException('Network error: $e');
    }
  }

  Future<AuthSession?> updateProfile({
    String? displayName,
    String? email,
  }) async {
    final current = _session;
    if (current == null) return null;
    final updated = AuthSession(
      token: current.token,
      userId: current.userId,
      displayName: (displayName != null && displayName.trim().isNotEmpty)
          ? displayName.trim()
          : current.displayName,
      email: email != null ? email.trim() : current.email,
      isLocalProfile: current.isLocalProfile,
    );
    await _persistSession(updated);
    return updated;
  }

  static String _computePaddleSignature(String secret, String ts, String body) {
    final signedPayload = utf8.encode('$ts:$body');
    final key = utf8.encode(secret);
    final mac = _hmacSha256(key, signedPayload);
    final hex = mac.map((b) => b.toRadixString(16).padLeft(2, '0')).join();
    return 'ts=$ts;h1=$hex';
  }

  static Uint8List _hmacSha256(List<int> key, List<int> message) {
    const blockSize = 64;
    var k = key.length > blockSize ? _sha256(key) : Uint8List.fromList(key);
    final paddedKey = Uint8List(blockSize);
    paddedKey.setRange(0, k.length, k);

    final oKeyPad = Uint8List(blockSize);
    final iKeyPad = Uint8List(blockSize);
    for (var i = 0; i < blockSize; i++) {
      oKeyPad[i] = paddedKey[i] ^ 0x5c;
      iKeyPad[i] = paddedKey[i] ^ 0x36;
    }

    final inner = Uint8List(blockSize + message.length);
    inner.setRange(0, blockSize, iKeyPad);
    inner.setRange(blockSize, inner.length, message);
    final innerHash = _sha256(inner);

    final outer = Uint8List(blockSize + innerHash.length);
    outer.setRange(0, blockSize, oKeyPad);
    outer.setRange(blockSize, outer.length, innerHash);
    return _sha256(outer);
  }

  static Uint8List _sha256(List<int> data) {
    const k = <int>[
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
      0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
      0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
      0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
      0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
      0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
      0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
      0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
      0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
      0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
      0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    ];

    final msgLen = data.length;
    final bitLen = msgLen * 8;
    final padLen = ((msgLen + 9 + 63) ~/ 64) * 64;
    final padded = Uint8List(padLen);
    padded.setRange(0, msgLen, data);
    padded[msgLen] = 0x80;
    final bd = ByteData.sublistView(padded);
    bd.setUint32(padLen - 8, (bitLen >>> 32) & 0xFFFFFFFF, Endian.big);
    bd.setUint32(padLen - 4, bitLen & 0xFFFFFFFF, Endian.big);

    var h0 = 0x6a09e667;
    var h1 = 0xbb67ae85;
    var h2 = 0x3c6ef372;
    var h3 = 0xa54ff53a;
    var h4 = 0x510e527f;
    var h5 = 0x9b05688c;
    var h6 = 0x1f83d9ab;
    var h7 = 0x5be0cd19;

    int rotr(int x, int n) => ((x >>> n) | (x << (32 - n))) & 0xFFFFFFFF;
    final w = List<int>.filled(64, 0);

    for (var offset = 0; offset < padLen; offset += 64) {
      for (var i = 0; i < 16; i++) {
        w[i] = bd.getUint32(offset + i * 4, Endian.big);
      }
      for (var i = 16; i < 64; i++) {
        final s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >>> 3);
        final s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >>> 10);
        w[i] = (w[i - 16] + s0 + w[i - 7] + s1) & 0xFFFFFFFF;
      }

      var a = h0;
      var b = h1;
      var c = h2;
      var d = h3;
      var e = h4;
      var f = h5;
      var g = h6;
      var h = h7;

      for (var i = 0; i < 64; i++) {
        final s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        final ch = (e & f) ^ ((~e & 0xFFFFFFFF) & g);
        final temp1 = (h + s1 + ch + k[i] + w[i]) & 0xFFFFFFFF;
        final s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        final maj = (a & b) ^ (a & c) ^ (b & c);
        final temp2 = (s0 + maj) & 0xFFFFFFFF;

        h = g;
        g = f;
        f = e;
        e = (d + temp1) & 0xFFFFFFFF;
        d = c;
        c = b;
        b = a;
        a = (temp1 + temp2) & 0xFFFFFFFF;
      }

      h0 = (h0 + a) & 0xFFFFFFFF;
      h1 = (h1 + b) & 0xFFFFFFFF;
      h2 = (h2 + c) & 0xFFFFFFFF;
      h3 = (h3 + d) & 0xFFFFFFFF;
      h4 = (h4 + e) & 0xFFFFFFFF;
      h5 = (h5 + f) & 0xFFFFFFFF;
      h6 = (h6 + g) & 0xFFFFFFFF;
      h7 = (h7 + h) & 0xFFFFFFFF;
    }

    final out = Uint8List(32);
    final outBd = ByteData.sublistView(out);
    outBd.setUint32(0, h0, Endian.big);
    outBd.setUint32(4, h1, Endian.big);
    outBd.setUint32(8, h2, Endian.big);
    outBd.setUint32(12, h3, Endian.big);
    outBd.setUint32(16, h4, Endian.big);
    outBd.setUint32(20, h5, Endian.big);
    outBd.setUint32(24, h6, Endian.big);
    outBd.setUint32(28, h7, Endian.big);
    return out;
  }

  /// `GET /checkout/paystack?buyer_id=<uuid>&tier=<5|10|25|50>[&email=<email>]`
  String paystackCheckoutUrl({required int tierUsd, String? email}) {
    final uid = _requireUserId();
    final resolvedEmail = (email ?? _session?.email ?? '').trim();
    final uri = _buildUri('/checkout/paystack', <String, dynamic>{
      'buyer_id': uid,
      'tier': '$tierUsd',
      if (resolvedEmail.isNotEmpty) 'email': resolvedEmail,
    });
    return uri.toString();
  }

  Uri _buildUri(String path, Map<String, dynamic> queryParams) {
    final base = Uri.parse('$_baseUrl$path');
    if (queryParams.isEmpty) return base;
    return base.replace(
      queryParameters: queryParams.map(
        (key, value) => MapEntry<String, dynamic>(key, value),
      ),
    );
  }

  Future<Map<String, dynamic>> _getJson(
    Uri uri, {
    Map<String, String>? headersOverride,
  }) async {
    try {
      final res = await _http
          .get(uri, headers: headersOverride ?? authHeaders)
          .timeout(_timeout);
      return _decodeResponse(res);
    } on ApiException {
      rethrow;
    } catch (e) {
      throw ApiException('Network error: $e');
    }
  }

  Future<Map<String, dynamic>> _postJson(
    String path,
    Map<String, dynamic> body,
  ) async {
    try {
      final res = await _http
          .post(
            Uri.parse('$_baseUrl$path'),
            headers: authHeaders,
            body: jsonEncode(body),
          )
          .timeout(_timeout);
      return _decodeResponse(res);
    } on ApiException {
      rethrow;
    } catch (e) {
      throw ApiException('Network error: $e');
    }
  }

  Future<Map<String, dynamic>> _putJson(
    String path,
    Map<String, dynamic> body,
  ) async {
    try {
      final res = await _http
          .put(
            Uri.parse('$_baseUrl$path'),
            headers: authHeaders,
            body: jsonEncode(body),
          )
          .timeout(_timeout);
      return _decodeResponse(res);
    } on ApiException {
      rethrow;
    } catch (e) {
      throw ApiException('Network error: $e');
    }
  }

  Future<Map<String, dynamic>> _deleteJson(
    String path,
    Map<String, dynamic> body,
  ) async {
    try {
      final res = await _http
          .delete(
            Uri.parse('$_baseUrl$path'),
            headers: authHeaders,
            body: jsonEncode(body),
          )
          .timeout(_timeout);
      return _decodeResponse(res);
    } on ApiException {
      rethrow;
    } catch (e) {
      throw ApiException('Network error: $e');
    }
  }

  // --- Pass 19: Spotlight Charts, Milestones & Autonomous Payouts ---

  Future<SpotlightChartResponse> fetchSpotlight({
    String category = 'song',
  }) async {
    final uid = currentUserId;
    final uri = _buildUri('/spotlight', <String, dynamic>{
      'category': category,
      if (uid.isNotEmpty) 'user_id': uid,
    });
    final json = await _getJson(uri);
    return SpotlightChartResponse.fromJson(json);
  }

  /// `GET /spotlight/hosted/{pack_id}?track_index={trackIndex}` — pulls a
  /// KAARBIT_HOSTED Spotlight pack directly from KAARBIT's hosted endpoint
  /// with streaming byte progress even when the creator's PC is offline.
  Future<HostedSpotlightDownload> fetchHostedSpotlightPack({
    required String packId,
    int trackIndex = 0,
    void Function(int receivedBytes, int totalBytes)? onProgress,
  }) async {
    final uri = _buildUri(
      '/spotlight/hosted/${Uri.encodeComponent(packId)}',
      <String, dynamic>{'track_index': '$trackIndex'},
    );
    try {
      final req = http.Request('GET', uri)..headers.addAll(authHeaders);
      final streamed = await _http.send(req).timeout(const Duration(seconds: 30));
      final totalBytes = streamed.contentLength ?? 0;
      final chunks = <int>[];
      var received = 0;
      await for (final chunk in streamed.stream) {
        chunks.addAll(chunk);
        received += chunk.length;
        onProgress?.call(received, totalBytes > 0 ? totalBytes : received);
      }
      if (streamed.statusCode < 200 || streamed.statusCode >= 300) {
        final bodyText = utf8.decode(chunks, allowMalformed: true);
        String detail = 'HTTP ${streamed.statusCode}';
        try {
          final parsed = jsonDecode(bodyText);
          if (parsed is Map<String, dynamic>) {
            detail = (parsed['detail'] as String?) ??
                (parsed['error'] as String?) ??
                detail;
          }
        } catch (_) {}
        throw ApiException(detail, statusCode: streamed.statusCode);
      }
      final contentType = streamed.headers['content-type'] ?? 'application/octet-stream';
      final servingMode =
          streamed.headers['x-kaarbit-serving-mode'] ?? 'KAARBIT_HOSTED';
      return HostedSpotlightDownload(
        bytes: chunks,
        contentType: contentType,
        servingMode: servingMode,
      );
    } on ApiException {
      rethrow;
    } catch (e) {
      throw ApiException('Network error: $e');
    }
  }

  Future<CreatorSpotlightStatus> fetchCreatorSpotlightStatus() async {
    final uid = _requireUserId();
    final json = await _getJson(
      _buildUri('/creator/spotlight-status', <String, dynamic>{
        'creator_id': uid,
      }),
    );
    return CreatorSpotlightStatus.fromJson(json);
  }

  Future<int> addWishlist({
    required String packId,
    required String itemType,
    int trackIndex = 0,
  }) async {
    final uid = _requireUserId();
    final json = await _postJson('/wishlist', <String, dynamic>{
      'user_id': uid,
      'item_type': itemType,
      'pack_id': packId,
      'track_index': trackIndex,
    });
    return (json['wishlist_count'] as num?)?.toInt() ?? 0;
  }

  Future<int> removeWishlist({
    required String packId,
    int trackIndex = 0,
  }) async {
    final uid = _requireUserId();
    final json = await _deleteJson('/wishlist', <String, dynamic>{
      'user_id': uid,
      'pack_id': packId,
      'track_index': trackIndex,
    });
    return (json['wishlist_count'] as num?)?.toInt() ?? 0;
  }

  Future<void> recordPreviewComplete({
    required String packId,
    required String itemType,
    int trackIndex = 0,
    int durationSeconds = 30,
  }) async {
    final uid = currentUserId;
    if (uid.isEmpty || packId.isEmpty) return;
    await _postJson('/spotlight/preview-complete', <String, dynamic>{
      'user_id': uid,
      'item_type': itemType,
      'pack_id': packId,
      'track_index': trackIndex,
      'duration_seconds': durationSeconds,
    });
  }

  Future<List<CreatorMilestone>> fetchUncelebratedMilestones() async {
    final uid = _requireUserId();
    final json = await _getJson(
      _buildUri('/creator/milestones/uncelebrated', <String, dynamic>{
        'creator_id': uid,
      }),
    );
    final raw = json['milestones'];
    if (raw is! List) return const <CreatorMilestone>[];
    return raw
        .whereType<Map<String, dynamic>>()
        .map(CreatorMilestone.fromJson)
        .toList(growable: false);
  }

  Future<void> markMilestoneCelebrated(String milestoneId) async {
    final uid = _requireUserId();
    await _postJson(
      '/creator/milestones/${Uri.encodeComponent(milestoneId)}/celebrate?creator_id=${Uri.encodeQueryComponent(uid)}',
      <String, dynamic>{'creator_id': uid},
    );
  }

  Future<CreatorBankAccount> verifyBankAccount({
    required String bankCode,
    required String accountNumber,
  }) async {
    final uid = _requireUserId();
    final json = await _postJson('/payouts/bank-account', <String, dynamic>{
      'creator_id': uid,
      'bank_code': bankCode.trim(),
      'account_number': accountNumber.trim(),
    });
    final acct = json['bank_account'];
    return acct is Map<String, dynamic>
        ? CreatorBankAccount.fromJson(acct)
        : const CreatorBankAccount();
  }

  Future<PayoutsDashboardData> fetchPayoutsDashboard() async {
    final uid = _requireUserId();
    final json = await _getJson(
      _buildUri('/payouts', <String, dynamic>{'creator_id': uid}),
    );
    return PayoutsDashboardData.fromJson(json);
  }

  Future<AutonomousPayoutRecord> requestAutonomousPayout({
    required int amountCents,
  }) async {
    final uid = _requireUserId();
    final json = await _postJson('/payouts/request', <String, dynamic>{
      'creator_id': uid,
      'amount_cents': amountCents,
      'currency': 'NGN',
    });
    final payoutJson = json['payout'];
    return payoutJson is Map<String, dynamic>
        ? AutonomousPayoutRecord.fromJson(payoutJson)
        : AutonomousPayoutRecord(
            id: '',
            creatorId: uid,
            amountKobo: 0,
            amountCents: amountCents,
            currency: 'NGN',
            reference: '',
            status: 'QUEUED',
          );
  }

  Map<String, dynamic> _decodeResponse(http.Response res) {
    Map<String, dynamic> parsed = <String, dynamic>{};
    if (res.body.isNotEmpty) {
      try {
        final decoded = jsonDecode(res.body);
        if (decoded is Map<String, dynamic>) {
          parsed = decoded;
        }
      } catch (_) {
        // Ignore non-JSON bodies on error paths
      }
    }
    if (res.statusCode < 200 || res.statusCode >= 300) {
      final errorCode = parsed['error'] as String?;
      final reason = parsed['reason'] as String?;
      final detail = (parsed['detail'] as String?) ??
          errorCode ??
          'HTTP ${res.statusCode}';
      if (res.statusCode == 401 || errorCode == 'session_invalidated') {
        onSessionInvalidated?.call(reason ?? errorCode ?? 'session_invalidated');
      }
      throw ApiException(
        detail,
        statusCode: res.statusCode,
        errorCode: errorCode,
        reason: reason,
      );
    }
    return parsed;
  }

  Future<void> _persistSession(AuthSession session) async {
    _session = session;
    await _prefs.setString(authTokenKey, session.token);
    await _prefs.setString(userIdKey, session.userId);
    await _prefs.setString(userHandleKey, session.displayName);
    await _prefs.setString(userEmailKey, session.email);
    await _prefs.setBool(localProfileKey, session.isLocalProfile);
  }

  String _requireUserId() {
    final uid = currentUserId;
    if (uid.isEmpty) {
      throw const ApiException('Sign in required.');
    }
    return uid;
  }

  static String _normalizeUrl(String raw) {
    var out = raw.trim();
    while (out.endsWith('/')) {
      out = out.substring(0, out.length - 1);
    }
    return out;
  }

  static bool isValidUuid(String value) {
    final regex = RegExp(
      r'^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$',
    );
    return regex.hasMatch(value);
  }

  static String generateUuidV4() {
    final rng = Random.secure();
    final bytes = List<int>.generate(16, (_) => rng.nextInt(256));
    bytes[6] = (bytes[6] & 0x0f) | 0x40;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;

    String hex(int b) => b.toRadixString(16).padLeft(2, '0');
    final buf = StringBuffer();
    for (var i = 0; i < 16; i++) {
      if (i == 4 || i == 6 || i == 8 || i == 10) {
        buf.write('-');
      }
      buf.write(hex(bytes[i]));
    }
    return buf.toString();
  }

  void dispose() {
    _http.close();
  }
}
