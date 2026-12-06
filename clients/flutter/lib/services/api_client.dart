import 'dart:convert';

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
  const ApiException(this.message, {this.statusCode});

  final String message;
  final int? statusCode;

  @override
  String toString() => message;
}

class DiscoveryResult {
  const DiscoveryResult({
    required this.items,
    required this.availableTags,
  });

  final List<PackItem> items;
  final List<String> availableTags;
}

class ApiClient {
  ApiClient({
    required SharedPreferences prefs,
    http.Client? httpClient,
    Duration timeout = const Duration(seconds: 8),
  })  : _prefs = prefs,
        _http = httpClient ?? http.Client(),
        _timeout = timeout {
    _baseUrl = _normalizeUrl(
      _prefs.getString(baseUrlKey) ?? defaultBaseUrl,
    );
    final savedToken = _prefs.getString(authTokenKey) ?? '';
    final savedUserId = _prefs.getString(userIdKey) ?? '';
    final savedHandle = _prefs.getString(userHandleKey) ?? '';
    final savedEmail = _prefs.getString(userEmailKey) ?? '';
    final isLocal = _prefs.getBool(localProfileKey) ?? false;
    if (savedUserId.isNotEmpty) {
      _session = AuthSession(
        token: savedToken,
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

  Map<String, String> get authHeaders {
    final headers = <String, String>{
      'Content-Type': 'application/json',
      'Accept': 'application/json',
    };
    final s = _session;
    if (s != null) {
      if (s.token.isNotEmpty) {
        headers['Authorization'] = 'Bearer ${s.token}';
      }
      if (s.userId.isNotEmpty) {
        headers['X-User-Id'] = s.userId;
      }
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

  Future<bool> checkHealth() async {
    try {
      final res = await _http
          .get(Uri.parse('$_baseUrl/api/config/public'), headers: authHeaders)
          .timeout(_timeout);
      return res.statusCode >= 200 && res.statusCode < 300;
    } catch (_) {
      return false;
    }
  }

  Future<AuthSession> login({
    required String email,
    required String password,
  }) async {
    final res = await _postJson('/auth/login', <String, dynamic>{
      'email': email.trim(),
      'password': password,
    });
    return _saveAuthResponse(res, fallbackEmail: email.trim());
  }

  Future<AuthSession> register({
    required String email,
    required String password,
    required String displayName,
  }) async {
    final res = await _postJson('/auth/register', <String, dynamic>{
      'email': email.trim(),
      'password': password,
      'display_name': displayName.trim(),
      'handle': displayName.trim(),
    });
    return _saveAuthResponse(
      res,
      fallbackEmail: email.trim(),
      fallbackName: displayName.trim(),
    );
  }

  Future<AuthSession> signInLocalProfile({
    required String userId,
    required String displayName,
  }) async {
    final trimmedId = userId.trim();
    if (!_isUuid(trimmedId)) {
      throw const ApiException('Please enter a valid UUID for the User ID.');
    }
    final name = displayName.trim().isEmpty ? 'KAARBIT Member' : displayName.trim();
    final session = AuthSession(
      token: trimmedId,
      userId: trimmedId,
      displayName: name,
      isLocalProfile: true,
    );
    await _persistSession(session);
    return session;
  }

  Future<void> signOut() async {
    _session = null;
    await _prefs.remove(authTokenKey);
    await _prefs.remove(userIdKey);
    await _prefs.remove(userHandleKey);
    await _prefs.remove(userEmailKey);
    await _prefs.remove(localProfileKey);
  }

  Future<DiscoveryResult> fetchDiscovery({
    String? shelf,
    String? mediaType,
    String? query,
    List<String> tags = const <String>[],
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
        );
      }
    }

    return DiscoveryResult(items: items, availableTags: availableTags);
  }

  Future<List<PackItem>> fetchCatalogPacks({
    String? mediaType,
    String? query,
    List<String> tags = const <String>[],
  }) async {
    final params = <String, dynamic>{};
    if (mediaType != null && mediaType.isNotEmpty && mediaType != 'ALL') {
      params['media_type'] = mediaType;
    }
    if (query != null && query.trim().isNotEmpty) {
      params['q'] = query.trim();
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

  Future<void> deleteLibraryPack(String packId) async {
    final uid = _requireUserId();
    await _postJson('/library/${Uri.encodeComponent(packId)}/delete', <String, dynamic>{
      'user_id': uid,
    });
  }

  Future<void> restoreLibraryPack(String packId) async {
    final uid = _requireUserId();
    await _postJson('/library/${Uri.encodeComponent(packId)}/restore', <String, dynamic>{
      'user_id': uid,
    });
  }

  Future<List<SeriesItem>> fetchSeries({String? mediaType}) async {
    final params = <String, dynamic>{};
    if (currentUserId.isNotEmpty) {
      params['user_id'] = currentUserId;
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

  Future<int> markNotificationsRead({String? notificationId}) async {
    final uid = _requireUserId();
    final data = await _postJson('/notifications/read', <String, dynamic>{
      'user_id': uid,
      if (notificationId != null && notificationId.isNotEmpty)
        'notification_id': notificationId,
    });
    return (data['unread_count'] as num?)?.toInt() ?? 0;
  }

  Future<List<NetworkNotice>> fetchNotices() async {
    final uid = currentUserId;
    if (uid.isEmpty || !_isUuid(uid)) {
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

  Future<WalletBalance?> fetchWalletBalance() async {
    final uid = currentUserId;
    if (uid.isEmpty || !_isUuid(uid)) return null;
    final uri = _buildUri('/wallet/balance', <String, dynamic>{'user_id': uid});
    final data = await _getJson(uri);
    return WalletBalance.fromJson(data);
  }

  String storeCheckoutUrl(String packId) {
    return 'https://store.kaarbit.ng/?pack=${Uri.encodeComponent(packId)}';
  }

  String previewMediaUrl(String packId) {
    return '$_baseUrl/packs/${Uri.encodeComponent(packId)}/preview';
  }

  String streamMediaUrl(String packId) {
    return '$_baseUrl/packs/${Uri.encodeComponent(packId)}/stream';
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

  Future<Map<String, dynamic>> _getJson(Uri uri) async {
    try {
      final res = await _http.get(uri, headers: authHeaders).timeout(_timeout);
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
      final detail = (parsed['detail'] as String?) ??
          (parsed['error'] as String?) ??
          'HTTP ${res.statusCode}';
      throw ApiException(detail, statusCode: res.statusCode);
    }
    return parsed;
  }

  Future<AuthSession> _saveAuthResponse(
    Map<String, dynamic> json, {
    String fallbackEmail = '',
    String fallbackName = '',
  }) async {
    final userObj = json['user'] is Map<String, dynamic>
        ? json['user'] as Map<String, dynamic>
        : const <String, dynamic>{};
    final token = (json['token'] as String?) ??
        (json['access_token'] as String?) ??
        (json['session_token'] as String?) ??
        '';
    final userId = (json['user_id'] as String?) ??
        (userObj['id'] as String?) ??
        (userObj['user_id'] as String?) ??
        token;
    final displayName = (json['display_name'] as String?) ??
        (json['handle'] as String?) ??
        (userObj['display_name'] as String?) ??
        (userObj['handle'] as String?) ??
        (fallbackName.isNotEmpty ? fallbackName : fallbackEmail.split('@').first);

    if (userId.isEmpty) {
      throw const ApiException('Server did not return a user ID.');
    }

    final session = AuthSession(
      token: token.isNotEmpty ? token : userId,
      userId: userId,
      displayName: displayName.isNotEmpty ? displayName : 'KAARBIT Member',
      email: (userObj['email'] as String?) ?? fallbackEmail,
      isLocalProfile: false,
    );
    await _persistSession(session);
    return session;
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

  static bool _isUuid(String value) {
    final regex = RegExp(
      r'^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$',
    );
    return regex.hasMatch(value);
  }

  void dispose() {
    _http.close();
  }
}
