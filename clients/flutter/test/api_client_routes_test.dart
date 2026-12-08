import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:http/http.dart' as http;
import 'package:http/testing.dart';
import 'package:kaarbit_app/models/series_item.dart';
import 'package:kaarbit_app/services/api_client.dart';
import 'package:shared_preferences/shared_preferences.dart';

void main() {
  const testUuid = '550e8400-e29b-41d4-a716-446655440000';
  const sellerUuid = '550e8400-e29b-41d4-a716-446655440001';
  const packUuid = '550e8400-e29b-41d4-a716-446655440002';
  const trailerUuid = '550e8400-e29b-41d4-a716-446655440003';
  const seriesUuid = '550e8400-e29b-41d4-a716-446655440004';
  const receiptUuid = '550e8400-e29b-41d4-a716-446655440005';
  const notifUuid = '550e8400-e29b-41d4-a716-446655440006';

  test('UUID auth verifies GET /wallet/balance and sends X-User-Id & Bearer',
      () async {
    SharedPreferences.setMockInitialValues(<String, Object>{});
    final prefs = await SharedPreferences.getInstance();

    final seen = <http.Request>[];
    final client = MockClient((req) async {
      seen.add(req);
      if (req.method == 'POST' && req.url.path == '/auth/register') {
        expect(req.headers['X-User-Id'], testUuid);
        expect(req.headers['Authorization'], 'Bearer $testUuid');
        return http.Response(
          jsonEncode(<String, dynamic>{
            'status': 'ok',
            'user_id': testUuid,
            'token': testUuid,
            'display_name': 'Kaarbit Tester',
            'email': 'tester@kaarbit.ng',
          }),
          200,
        );
      }
      if (req.method == 'GET' && req.url.path == '/wallet/balance') {
        expect(req.url.queryParameters['user_id'], testUuid);
        expect(req.headers['X-User-Id'], testUuid);
        expect(req.headers['Authorization'], 'Bearer $testUuid');
        return http.Response(
          jsonEncode(<String, dynamic>{
            'user_id': testUuid,
            'wallet_balance_cents': 2500,
            'seller_payable_cents': 1000,
            'relay_earnings_cents': 50,
          }),
          200,
        );
      }
      return http.Response('{"error":"not_found","detail":"Unknown endpoint"}', 404);
    });

    final api = ApiClient(prefs: prefs, httpClient: client);
    await api.setBaseUrl('http://127.0.0.1:8080');

    final session = await api.signInWithUuid(
      userId: testUuid.toUpperCase(),
      displayName: 'Kaarbit Tester',
      email: 'tester@kaarbit.ng',
    );
    expect(session.userId, testUuid);
    expect(session.token, testUuid);
    expect(api.isAuthenticated, isTrue);
    expect(seen.single.url.path, '/auth/register');

    final generated = ApiClient.generateUuidV4();
    expect(ApiClient.isValidUuid(generated), isTrue);
  });

  test('All API client routes match server/src/router.cpp 1:1', () async {
    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: testUuid,
      ApiClient.userHandleKey: 'Tester',
    });
    final prefs = await SharedPreferences.getInstance();

    final requests = <String>[];
    final client = MockClient((req) async {
      requests.add('${req.method} ${req.url.path}');
      expect(req.headers['X-User-Id'], testUuid);
      expect(req.headers['Authorization'], 'Bearer $testUuid');

      switch ('${req.method} ${req.url.path}') {
        case 'GET /api/config/public':
          return http.Response(
            jsonEncode(<String, dynamic>{
              'paystack_public_key': 'pk_test_123',
              'fx_rate_ngn': 1600.0,
              'client_download_url': 'https://example.com/download',
            }),
            200,
          );
        case 'GET /stores/discovery':
          expect(req.url.queryParameters['shelf'], 'TRENDING');
          expect(req.url.queryParameters['media_type'], 'MUSIC');
          expect(req.url.queryParameters['q'], 'lagos');
          expect(req.url.queryParameters['buyer_id'], testUuid);
          expect(req.url.queryParametersAll['tag'], <String>['afrobeats', 'live']);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'shelf': 'TRENDING',
              'active_tags': <String>['afrobeats', 'live'],
              'available_tags': <String>['afrobeats', 'live'],
              'items': <Map<String, dynamic>>[
                <String, dynamic>{
                  'store_id': 'st1',
                  'seller_id': sellerUuid,
                  'store_name': 'Lagos Sound',
                  'reputation_tag': 'Trusted',
                  'seller_avg_rating': 4.8,
                  'seller_rating_count': 12,
                  'seller_verified_sales_count': 40,
                  'pack': <String, dynamic>{
                    'pack_id': packUuid,
                    'title': 'Midnight Eko',
                    'artist': 'Artist',
                    'media_type': 'MUSIC',
                    'price_cents': 1500,
                    'tags': <String>['afrobeats', 'live'],
                    'trailer_pack_id': trailerUuid,
                    'is_owned': false,
                    'is_creator': false,
                    'seeder_online': true,
                    'pack_avg_rating': 4.9,
                    'pack_rating_count': 5,
                  },
                },
              ],
              'stores': <dynamic>[],
            }),
            200,
          );
        case 'GET /packs':
          expect(req.url.queryParameters['user_id'], testUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'packs': <Map<String, dynamic>>[
                <String, dynamic>{
                  'pack_id': packUuid,
                  'seller_id': sellerUuid,
                  'title': 'Midnight Eko',
                  'artist': 'Artist',
                  'media_type': 'MUSIC',
                  'price_cents': 1500,
                  'tags': <String>['afrobeats'],
                  'is_owned': true,
                  'is_creator': false,
                },
              ],
            }),
            200,
          );
        case 'POST /ratings':
          final body = jsonDecode(req.body) as Map<String, dynamic>;
          expect(body['receipt_id'], receiptUuid);
          expect(body['buyer_id'], testUuid);
          expect(body['stars'], 5);
          expect(body['comment'], 'Fire');
          return http.Response(
            jsonEncode(<String, dynamic>{
              'status': 'rated',
              'rating_id': 'r1',
              'seller_id': sellerUuid,
              'seller_reputation': <String, dynamic>{
                'seller_id': sellerUuid,
                'reputation_tag': 'Trusted',
                'avg_rating': 4.9,
                'rating_count': 13,
              },
            }),
            200,
          );
        case 'GET /library':
          expect(req.url.queryParameters['user_id'], testUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'user_id': testUuid,
              'archived': req.url.queryParameters['archived'] == 'true',
              'pack_ids': <String>[packUuid],
              'items': <Map<String, dynamic>>[
                <String, dynamic>{
                  'pack_id': packUuid,
                  'seller_id': sellerUuid,
                  'pack_title': 'Midnight Eko',
                  'artist': 'Artist',
                  'media_type': 'MUSIC',
                  'source': 'purchase',
                  'is_creator': false,
                  'is_archived': req.url.queryParameters['archived'] == 'true',
                  'download_count': 1,
                  'remaining_free_downloads': 2,
                  'next_redownload_fee_cents': 0,
                  'seeder_online': true,
                },
              ],
            }),
            200,
          );
        case 'POST /library/$packUuid/delete':
          final body = jsonDecode(req.body) as Map<String, dynamic>;
          expect(body['user_id'], testUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'status': 'archived',
              'user_id': testUuid,
              'pack_id': packUuid,
              'is_archived': true,
            }),
            200,
          );
        case 'POST /library/$packUuid/restore':
          final body = jsonDecode(req.body) as Map<String, dynamic>;
          expect(body['user_id'], testUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'status': 'restored',
              'user_id': testUuid,
              'pack_id': packUuid,
              'is_archived': false,
            }),
            200,
          );
        case 'GET /series':
          expect(req.url.queryParameters['user_id'], testUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'series': <Map<String, dynamic>>[
                <String, dynamic>{
                  'id': seriesUuid,
                  'creator_id': sellerUuid,
                  'title': 'Eko Sessions',
                  'media_type': 'MUSIC',
                  'episode_count': 3,
                  'follower_count': 10,
                  'is_following': false,
                },
              ],
            }),
            200,
          );
        case 'POST /series/$seriesUuid/follow':
          final body = jsonDecode(req.body) as Map<String, dynamic>;
          expect(body['user_id'], testUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'status': 'following',
              'series_id': seriesUuid,
              'user_id': testUuid,
              'is_following': true,
              'follower_count': 11,
            }),
            200,
          );
        case 'POST /series/$seriesUuid/unfollow':
          final body = jsonDecode(req.body) as Map<String, dynamic>;
          expect(body['user_id'], testUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'status': 'unfollowed',
              'series_id': seriesUuid,
              'user_id': testUuid,
              'is_following': false,
              'follower_count': 10,
            }),
            200,
          );
        case 'GET /notifications':
          expect(req.url.queryParameters['user_id'], testUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'user_id': testUuid,
              'unread_count': 1,
              'notifications': <Map<String, dynamic>>[
                <String, dynamic>{
                  'id': notifUuid,
                  'user_id': testUuid,
                  'series_id': seriesUuid,
                  'pack_id': packUuid,
                  'message': 'New episode dropped',
                  'is_read': false,
                  'created_at_utc': '2026-12-06T00:00:00Z',
                },
              ],
            }),
            200,
          );
        case 'POST /notifications/read':
          final body = jsonDecode(req.body) as Map<String, dynamic>;
          expect(body['user_id'], testUuid);
          expect(body['notification_id'], notifUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'status': 'ok',
              'marked_count': 1,
              'unread_count': 0,
            }),
            200,
          );
        case 'GET /messages':
          expect(req.url.queryParameters['user_id'], testUuid);
          return http.Response(
            jsonEncode(<String, dynamic>{
              'user_id': testUuid,
              'messages': <Map<String, dynamic>>[
                <String, dynamic>{
                  'id': 'm1',
                  'target_user_id': '',
                  'is_broadcast': true,
                  'title': 'System Notice',
                  'body': 'Control plane online',
                  'created_at_utc': '2026-12-06T00:00:00Z',
                },
              ],
            }),
            200,
          );
        case 'POST /trailer/pull':
          final body = jsonDecode(req.body) as Map<String, dynamic>;
          expect(body['buyer_id'], testUuid);
          expect(body['seller_id'], sellerUuid);
          expect(body['trailer_pack_id'], trailerUuid);
          expect(body['pack_title'], 'Midnight Eko');
          return http.Response(
            jsonEncode(<String, dynamic>{
              'receipt_token': <String, dynamic>{
                'receipt_id': receiptUuid,
                'buyer_id': testUuid,
                'seller_id': sellerUuid,
                'pack_id': trailerUuid,
                'amount_cents': 0,
                'issued_at_unix': 1700000000,
                'signature_hex': 'deadbeef',
              },
              'pull_count': 1,
              'fee_cents': 0,
              'buyer_balance_cents': 2500,
              'seller_payable_cents': 0,
              'platform_fee_cents': 0,
            }),
            200,
          );
        default:
          return http.Response('{"error":"not_found","detail":"Unknown endpoint"}', 404);
      }
    });

    final api = ApiClient(prefs: prefs, httpClient: client);

    final cfg = await api.fetchPublicConfig();
    expect(cfg.paystackPublicKey, 'pk_test_123');
    expect(cfg.fxRateNgn, 1600.0);

    final disc = await api.fetchDiscovery(
      shelf: 'TRENDING',
      mediaType: 'MUSIC',
      query: 'lagos',
      tags: const <String>['afrobeats', 'live'],
    );
    expect(disc.items.single.packId, packUuid);
    expect(disc.items.single.packAvgRating, 4.9);

    final catalog = await api.fetchCatalogPacks();
    expect(catalog.single.isOwned, isTrue);

    final rating = await api.submitRating(
      receiptId: receiptUuid,
      stars: 5,
      comment: 'Fire',
    );
    expect(rating.status, 'rated');
    expect(rating.reputationTag, 'Trusted');

    final activeLib = await api.fetchLibrary(archived: false);
    expect(activeLib.single.isArchived, isFalse);
    final archivedLib = await api.fetchLibrary(archived: true);
    expect(archivedLib.single.isArchived, isTrue);

    await api.deleteLibraryPack(packUuid);
    await api.restoreLibraryPack(packUuid);

    final series = await api.fetchSeries();
    expect(series.single.id, seriesUuid);
    final followed = await api.toggleSeriesFollow(
      const SeriesItem(id: seriesUuid, creatorId: sellerUuid, title: 'Eko Sessions'),
      follow: true,
    );
    expect(followed?.isFollowing, isTrue);
    expect(followed?.followerCount, 11);
    final unfollowed = await api.toggleSeriesFollow(followed!, follow: false);
    expect(unfollowed?.isFollowing, isFalse);

    final notifs = await api.fetchNotifications();
    expect(notifs.unreadCount, 1);
    final remaining = await api.markNotificationsRead(notificationId: notifUuid);
    expect(remaining, 0);

    final notices = await api.fetchNotices();
    expect(notices.single.title, 'System Notice');

    final pull = await api.pullTrailer(
      sellerId: sellerUuid,
      trailerPackId: trailerUuid,
      packTitle: 'Midnight Eko',
    );
    expect(pull.receiptToken.receiptId, receiptUuid);
    expect(pull.pullCount, 1);

    expect(
      api.storeCheckoutUrl(packUuid),
      'http://127.0.0.1:8080/store?pack=$packUuid',
    );
    expect(requests, containsAll(<String>[
      'GET /api/config/public',
      'GET /stores/discovery',
      'GET /packs',
      'POST /ratings',
      'GET /library',
      'POST /library/$packUuid/delete',
      'POST /library/$packUuid/restore',
      'GET /series',
      'POST /series/$seriesUuid/follow',
      'POST /series/$seriesUuid/unfollow',
      'GET /notifications',
      'POST /notifications/read',
      'GET /messages',
      'POST /trailer/pull',
    ]));
  });

  test('fetchDiscovery never falls back to offline /packs when no stores are online',
      () async {
    SharedPreferences.setMockInitialValues(<String, Object>{
      ApiClient.baseUrlKey: 'http://127.0.0.1:8080',
      ApiClient.userIdKey: testUuid,
    });
    final prefs = await SharedPreferences.getInstance();

    final seenPaths = <String>[];
    final client = MockClient((req) async {
      seenPaths.add(req.url.path);
      if (req.url.path == '/stores/discovery') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'shelf': 'TRENDING',
            'active_tags': <String>[],
            'available_tags': <String>[],
            'items': <dynamic>[],
            'stores': <dynamic>[],
          }),
          200,
        );
      }
      if (req.url.path == '/packs') {
        return http.Response(
          jsonEncode(<String, dynamic>{
            'packs': <Map<String, dynamic>>[
              <String, dynamic>{
                'pack_id': packUuid,
                'seller_id': sellerUuid,
                'title': 'Offline CTest Row',
                'artist': 'CTest',
                'media_type': 'MUSIC',
                'price_cents': 1000,
              },
            ],
          }),
          200,
        );
      }
      return http.Response('{}', 404);
    });

    final api = ApiClient(prefs: prefs, httpClient: client);
    final res = await api.fetchDiscovery(shelf: 'TRENDING');
    expect(res.items, isEmpty);
    expect(res.stores, isEmpty);
    expect(seenPaths, <String>['/stores/discovery']);
  });
}
