import 'dart:convert';
import 'dart:math';

import 'package:flutter/foundation.dart';
import 'package:http/http.dart' as http;
import 'package:shared_preferences/shared_preferences.dart';

import '../models/auth_session.dart';
import '../models/drop_notification.dart';
import '../models/library_item.dart';
import '../models/network_notice.dart';
import '../models/pack_item.dart';
import '../models/series_item.dart';
import '../models/wallet_balance.dart';

class ApiException implements Exception {
  const ApiException(this.message, {this.statusCode, this.errorCode});

  final String message;
  final int? statusCode;
  final String? errorCode;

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
  });

  final List<PackItem> items;
  final List<String> availableTags;
  final List<String> activeTags;
  final String shelf;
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
  });

  final String receiptId;
  final String buyerId;
  final String sellerId;
  final String packId;
  final int amountCents;
  final int issuedAtUnix;
  final String signatureHex;

  factory SignedReceipt.fromJson(Map<String, dynamic> json) {
    return SignedReceipt(
      receiptId: (json['receipt_id'] as String?) ?? '',
      buyerId: (json['buyer_id'] as String?) ?? '',
      sellerId: (json['seller_id'] as String?) ?? '',
      packId: (json['pack_id'] as String?) ?? '',
      amountCents: (json['amount_cents'] as num?)?.toInt() ?? 0,
      issuedAtUnix: (json['issued_at_unix'] as num?)?.toInt() ?? 0,
      signatureHex: (json['signature_hex'] as String?) ?? '',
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

    final uri = _buildUri('/wallet/balance', <String, dynamic>{
      'user_id': normalizedId,
    });
    await _getJson(uri, headersOverride: _headersForUser(normalizedId));

    final trimmedName = displayName.trim();
    final trimmedEmail = email.trim();
    final fallbackName = trimmedEmail.contains('@')
        ? trimmedEmail.split('@').first
        : 'KAARBIT Member';
    final session = AuthSession(
      token: normalizedId,
      userId: normalizedId,
      displayName: trimmedName.isNotEmpty ? trimmedName : fallbackName,
      email: trimmedEmail,
      isLocalProfile: false,
    );
    await _persistSession(session);
    return session;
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

  /// `GET /stores/discovery` (falls back to `GET /packs` when no live seeders
  /// are online).
  Future<DiscoveryResult> fetchDiscovery({
    String? shelf,
    String? mediaType,
    String? query,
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
        if (entry is Map<String, dynamic>) {
          items.add(PackItem.fromDiscoveryJson(entry));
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

    if (items.isEmpty) {
      final catalogItems = await fetchCatalogPacks(
        mediaType: mediaType,
        query: query,
        tags: tags,
      );
      if (catalogItems.isNotEmpty) {
        final mergedTags = <String>{...availableTags};
        for (final pk in catalogItems) {
          mergedTags.addAll(pk.tags);
        }
        return DiscoveryResult(
          items: catalogItems,
          availableTags: mergedTags.toList(growable: false),
          activeTags: activeTags,
          shelf: resolvedShelf,
        );
      }
    }

    return DiscoveryResult(
      items: items,
      availableTags: availableTags,
      activeTags: activeTags,
      shelf: resolvedShelf,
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
    return rawPacks
        .whereType<Map<String, dynamic>>()
        .map(PackItem.fromCatalogJson)
        .toList(growable: false);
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
      final detail = (parsed['detail'] as String?) ??
          errorCode ??
          'HTTP ${res.statusCode}';
      throw ApiException(
        detail,
        statusCode: res.statusCode,
        errorCode: errorCode,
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
