import 'package:flutter/foundation.dart';

import '../models/auth_session.dart';
import '../models/drop_notification.dart';
import '../models/library_item.dart';
import '../models/network_notice.dart';
import '../models/pack_item.dart';
import '../models/series_item.dart';
import '../models/wallet_balance.dart';
import '../services/api_client.dart';
import '../services/notice_store.dart';
import '../services/playback_controller.dart';

enum NavTab {
  discover,
  series,
  library,
  account,
}

enum DiscoveryFilter {
  trending('Trending', shelf: 'TRENDING'),
  topRated('Top Rated', shelf: 'TOP_RATED'),
  newDrops('New Drops', shelf: 'NEWEST'),
  series('Series', shelf: 'ALL'),
  music('Music', shelf: 'ALL', mediaType: 'MUSIC'),
  movies('Movies', shelf: 'ALL', mediaType: 'MOVIE');

  const DiscoveryFilter(
    this.label, {
    required this.shelf,
    this.mediaType = 'ALL',
  });

  final String label;
  final String shelf;
  final String mediaType;
}

class AppState extends ChangeNotifier {
  AppState({
    required this.api,
    required this.noticeStore,
    required this.playback,
  }) {
    noticeStore.addListener(_onNoticesChanged);
  }

  final ApiClient api;
  final NoticeStore noticeStore;
  final PlaybackController playback;

  NavTab _currentTab = NavTab.discover;
  bool _isOnline = false;
  bool _isBusy = false;
  String? _errorMessage;

  DiscoveryFilter _activeFilter = DiscoveryFilter.trending;
  String _searchQuery = '';
  final Set<String> _selectedTags = <String>{};
  List<String> _availableTags = const <String>[];

  List<PackItem> _discoverPacks = const <PackItem>[];
  List<SeriesItem> _seriesList = const <SeriesItem>[];
  List<LibraryItem> _activeLibrary = const <LibraryItem>[];
  List<LibraryItem> _archivedLibrary = const <LibraryItem>[];
  bool _libraryShowArchived = false;

  List<DropNotification> _notifications = const <DropNotification>[];
  int _unreadNotifications = 0;

  List<NetworkNotice> _rawNotices = const <NetworkNotice>[];
  WalletBalance? _walletBalance;

  NavTab get currentTab => _currentTab;
  bool get isOnline => _isOnline;
  bool get isBusy => _isBusy;
  String? get errorMessage => _errorMessage;
  bool get isAuthenticated => api.isAuthenticated;
  AuthSession? get session => api.session;

  DiscoveryFilter get activeFilter => _activeFilter;
  String get searchQuery => _searchQuery;
  Set<String> get selectedTags => Set<String>.unmodifiable(_selectedTags);
  List<String> get availableTags => _availableTags;

  List<PackItem> get discoverPacks => _discoverPacks;
  List<SeriesItem> get seriesList => _seriesList;
  List<LibraryItem> get activeLibrary => _activeLibrary;
  List<LibraryItem> get archivedLibrary => _archivedLibrary;
  bool get libraryShowArchived => _libraryShowArchived;

  List<DropNotification> get notifications => _notifications;
  int get unreadNotifications => _unreadNotifications;
  List<NetworkNotice> get visibleNotices =>
      noticeStore.filterAndDeduplicate(_rawNotices);
  WalletBalance? get walletBalance => _walletBalance;

  Future<void> initialize() async {
    await refreshAll();
  }

  void setTab(NavTab tab) {
    if (_currentTab == tab) return;
    _currentTab = tab;
    notifyListeners();
    if (tab == NavTab.series && _seriesList.isEmpty) {
      refreshSeries();
    } else if (tab == NavTab.library) {
      refreshLibrary();
    } else if (tab == NavTab.account) {
      refreshAccount();
    }
  }

  Future<void> setServerUrl(String url) async {
    await api.setBaseUrl(url);
    await refreshAll();
  }

  Future<void> setDiscoveryFilter(DiscoveryFilter filter) async {
    if (_activeFilter == filter) return;
    _activeFilter = filter;
    notifyListeners();
    if (filter == DiscoveryFilter.series) {
      _currentTab = NavTab.series;
      notifyListeners();
      await refreshSeries();
    } else {
      await refreshDiscover();
    }
  }

  Future<void> setSearchQuery(String query) async {
    _searchQuery = query;
    notifyListeners();
    await refreshDiscover();
  }

  Future<void> toggleTag(String tag) async {
    if (_selectedTags.contains(tag)) {
      _selectedTags.remove(tag);
    } else {
      _selectedTags.add(tag);
    }
    notifyListeners();
    await refreshDiscover();
  }

  Future<void> clearTags() async {
    if (_selectedTags.isEmpty) return;
    _selectedTags.clear();
    notifyListeners();
    await refreshDiscover();
  }

  void setLibraryShowArchived(bool archived) {
    if (_libraryShowArchived == archived) return;
    _libraryShowArchived = archived;
    notifyListeners();
    refreshLibrary();
  }

  Future<void> refreshAll() async {
    _isBusy = true;
    _errorMessage = null;
    notifyListeners();
    try {
      _isOnline = await api.checkHealth();
      await Future.wait<void>(<Future<void>>[
        refreshDiscover(silent: true),
        if (api.isAuthenticated) refreshSeries(silent: true),
        if (api.isAuthenticated) refreshLibrary(silent: true),
        if (api.isAuthenticated) refreshNotifications(silent: true),
        if (api.isAuthenticated) refreshNotices(silent: true),
        if (api.isAuthenticated) refreshAccount(silent: true),
      ]);
    } finally {
      _isBusy = false;
      notifyListeners();
    }
  }

  Future<void> refreshDiscover({bool silent = false}) async {
    if (!silent) {
      _isBusy = true;
      _errorMessage = null;
      notifyListeners();
    }
    try {
      final result = await api.fetchDiscovery(
        shelf: _activeFilter.shelf,
        mediaType: _activeFilter.mediaType,
        query: _searchQuery,
        tags: _selectedTags.toList(growable: false),
      );
      _discoverPacks = result.items;
      _availableTags = result.availableTags;
      _isOnline = true;
    } catch (e) {
      if (!silent) {
        _errorMessage = e.toString();
      }
    } finally {
      if (!silent) {
        _isBusy = false;
      }
      notifyListeners();
    }
  }

  Future<void> refreshSeries({bool silent = false}) async {
    if (!silent) {
      _isBusy = true;
      _errorMessage = null;
      notifyListeners();
    }
    try {
      _seriesList = await api.fetchSeries();
    } catch (e) {
      if (!silent) {
        _errorMessage = e.toString();
      }
    } finally {
      if (!silent) {
        _isBusy = false;
      }
      notifyListeners();
    }
  }

  Future<void> toggleSeriesFollow(SeriesItem item) async {
    try {
      final updated = await api.toggleSeriesFollow(
        item,
        follow: !item.isFollowing,
      );
      if (updated != null) {
        _seriesList = _seriesList
            .map((s) => s.id == updated.id ? updated : s)
            .toList(growable: false);
        notifyListeners();
      }
    } catch (e) {
      _errorMessage = e.toString();
      notifyListeners();
    }
  }

  Future<void> refreshLibrary({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    if (!silent) {
      _isBusy = true;
      _errorMessage = null;
      notifyListeners();
    }
    try {
      final results = await Future.wait<List<LibraryItem>>(<Future<List<LibraryItem>>>[
        api.fetchLibrary(archived: false),
        api.fetchLibrary(archived: true),
      ]);
      _activeLibrary = results[0];
      _archivedLibrary = results[1];
    } catch (e) {
      if (!silent) {
        _errorMessage = e.toString();
      }
    } finally {
      if (!silent) {
        _isBusy = false;
      }
      notifyListeners();
    }
  }

  Future<void> deleteLibraryPack(String packId) async {
    try {
      await api.deleteLibraryPack(packId);
      await refreshLibrary();
    } catch (e) {
      _errorMessage = e.toString();
      notifyListeners();
    }
  }

  Future<void> restoreLibraryPack(String packId) async {
    try {
      await api.restoreLibraryPack(packId);
      await refreshLibrary();
    } catch (e) {
      _errorMessage = e.toString();
      notifyListeners();
    }
  }

  Future<void> refreshNotifications({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    try {
      final res = await api.fetchNotifications();
      _notifications = res.notifications;
      _unreadNotifications = res.unreadCount;
      if (!silent) notifyListeners();
    } catch (_) {
      // Non-fatal
    }
  }

  Future<void> markNotificationsRead({String? notificationId}) async {
    if (!api.isAuthenticated) return;
    try {
      _unreadNotifications = await api.markNotificationsRead(
        notificationId: notificationId,
      );
      _notifications = _notifications
          .map((n) => (notificationId == null || n.id == notificationId)
              ? n.copyWith(isRead: true)
              : n)
          .toList(growable: false);
      notifyListeners();
    } catch (e) {
      _errorMessage = e.toString();
      notifyListeners();
    }
  }

  Future<void> refreshNotices({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    try {
      _rawNotices = await api.fetchNotices();
      if (!silent) notifyListeners();
    } catch (_) {
      // Non-fatal
    }
  }

  Future<void> refreshAccount({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    try {
      _walletBalance = await api.fetchWalletBalance();
      if (!silent) notifyListeners();
    } catch (_) {
      // Non-fatal
    }
  }

  Future<void> playPack(PackItem pack, {required bool preview}) async {
    await playback.playItem(
      PlaybackItem(
        packId: pack.packId,
        title: pack.title,
        artist: pack.artist,
        mediaUrl: preview
            ? api.previewMediaUrl(pack.packId)
            : api.streamMediaUrl(pack.packId),
        isVideo: pack.isVideo,
        isPreview: preview,
        coverArtB64: pack.coverArtB64,
        coverUrl: pack.coverUrl,
        httpHeaders: api.authHeaders,
      ),
    );
  }

  Future<void> playLibraryItem(LibraryItem item) async {
    final queue = _activeLibrary
        .map(
          (entry) => PlaybackItem(
            packId: entry.packId,
            title: entry.packTitle,
            artist: entry.artist,
            mediaUrl: api.streamMediaUrl(entry.packId),
            isVideo: entry.isVideo,
            isPreview: false,
            httpHeaders: api.authHeaders,
          ),
        )
        .toList(growable: false);
    final idx = queue.indexWhere((q) => q.packId == item.packId);
    await playback.playQueue(
      queue.isNotEmpty
          ? queue
          : <PlaybackItem>[
              PlaybackItem(
                packId: item.packId,
                title: item.packTitle,
                artist: item.artist,
                mediaUrl: api.streamMediaUrl(item.packId),
                isVideo: item.isVideo,
                isPreview: false,
                httpHeaders: api.authHeaders,
              ),
            ],
      startIndex: idx < 0 ? 0 : idx,
    );
  }

  Future<void> signOut() async {
    await playback.stop();
    await api.signOut();
    _activeLibrary = const <LibraryItem>[];
    _archivedLibrary = const <LibraryItem>[];
    _notifications = const <DropNotification>[];
    _unreadNotifications = 0;
    _rawNotices = const <NetworkNotice>[];
    _walletBalance = null;
    notifyListeners();
  }

  void _onNoticesChanged() {
    notifyListeners();
  }

  @override
  void dispose() {
    noticeStore.removeListener(_onNoticesChanged);
    super.dispose();
  }
}
