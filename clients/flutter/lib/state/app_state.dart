import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter/foundation.dart';
import 'package:flutter/widgets.dart' show Locale, PaintingBinding;
import 'package:shared_preferences/shared_preferences.dart';

import '../models/auth_session.dart';
import '../models/drop_notification.dart';
import '../models/ledger_models.dart';
import '../models/library_item.dart';
import '../models/local_media_track.dart';
import '../models/milestone_models.dart';
import '../models/mounted_pack.dart';
import '../models/network_notice.dart';
import '../models/node_models.dart';
import '../models/pack_item.dart';
import '../models/payout_models.dart';
import '../models/relay_models.dart';
import '../models/series_item.dart';
import '../models/spotlight_models.dart';
import '../models/wallet_balance.dart';
import '../services/api_client.dart';
import '../services/local_media_scanner.dart';
import '../services/local_node_client.dart';
import '../services/notice_store.dart';
import '../services/playback_controller.dart';
import '../services/presence_client.dart';
import '../services/watermark_verifier.dart';

/// 1-to-1 mirror of `ActiveTab` + Settings in `clients/desktop/src/ui_shell.cpp`,
/// plus Live Stores directory added in Pass 12.
enum NavTab {
  discover,
  liveStores,
  series,
  library,
  publishPack,
  manageSeries,
  payouts,
  relay,
  watermarkCheck,
  settings,
}

enum DiscoveryShelf {
  trending('Trending', apiValue: 'TRENDING'),
  topRated('Top Rated', apiValue: 'TOP_RATED'),
  newDrops('New Drops', apiValue: 'NEWEST'),
  series('Series', apiValue: 'ALL'),
  all('All', apiValue: 'ALL');

  const DiscoveryShelf(this.label, {required this.apiValue});

  final String label;
  final String apiValue;
}

enum DiscoveryMediaFilter {
  all('All Media', apiValue: 'ALL'),
  music('Music', apiValue: 'MUSIC'),
  movies('Movies', apiValue: 'MOVIE');

  const DiscoveryMediaFilter(this.label, {required this.apiValue});

  final String label;
  final String apiValue;
}

class AppState extends ChangeNotifier {
  AppState({
    required this.api,
    required this.noticeStore,
    required this.playback,
    PresenceClient? presence,
    LocalNodeClient? localNode,
    this.prefs,
  })  : presence = presence ?? PresenceClient(),
        localNode = localNode ?? LocalNodeClient() {
    noticeStore.addListener(_onNoticesChanged);
    playback.addListener(_onPlaybackChanged);
    _presenceSub = this.presence.events.listen(_onPresenceEvent);
    api.onSessionInvalidated = _onSessionInvalidatedCallback;
    this.localNode.onSessionInvalidated = _onSessionInvalidatedCallback;
    this.presence.onSessionInvalidated = _onSessionInvalidatedCallback;
    _loadLocalPrefs();
  }

  static const String mountedPacksKey = 'kaarbit_mounted_packs_v1';
  static const String storeIconB64Key = 'kaarbit_store_icon_b64_v1';
  static const String downloadsDirKey = 'kaarbit_downloads_dir_v1';
  static const String relayEnabledKey = 'kaarbit_relay_enabled_v1';
  static const String relayMaxKbpsKey = 'kaarbit_relay_max_kbps_v1';
  static const String relayMaxCacheGbKey = 'kaarbit_relay_max_cache_gb_v1';
  static const String devPaddleSecretKey = 'kaarbit_dev_paddle_secret_v1';
  static const String localeCodeKey = 'kaarbit_locale_v1';
  static const String localTrashKey = 'kaarbit_local_trash_v1';
  static const String mountedDeleteGuardTooltip =
      'Unmount this pack in Publish Pack before removing it from your library.';

  static const List<Locale> supportedLocales = <Locale>[
    Locale('en'),
    Locale('fr'),
    Locale('es'),
    Locale('pt'),
    Locale('de'),
    Locale('ja'),
    Locale('ko'),
  ];

  static String localeNativeName(Locale locale) {
    switch (locale.languageCode) {
      case 'fr':
        return 'Français';
      case 'es':
        return 'Español';
      case 'pt':
        return 'Português';
      case 'de':
        return 'Deutsch';
      case 'ja':
        return '日本語';
      case 'ko':
        return '한국어';
      case 'en':
      default:
        return 'English';
    }
  }

  final ApiClient api;
  final NoticeStore noticeStore;
  final PlaybackController playback;
  final PresenceClient presence;
  final LocalNodeClient localNode;
  final SharedPreferences? prefs;
  StreamSubscription<Map<String, dynamic>>? _presenceSub;
  WebSocket? _nodeEventsSocket;
  StreamSubscription<dynamic>? _nodeEventsSub;
  Timer? _nodeEventsReconnectTimer;
  Timer? _pullPollTimer;
  bool _disposed = false;
  bool _handlingSessionInvalidation = false;
  String? _sessionResetNotice;

  NavTab _currentTab = NavTab.discover;
  Locale _locale = const Locale('en');
  bool _isOnline = false;
  bool _isBusy = false;
  String? _errorMessage;
  String? _statusMessage;

  // Discovery filters (1-to-1 with ui_shell.cpp: Sort + Media Type + Trusted + Tags)
  DiscoveryShelf _discoveryShelf = DiscoveryShelf.trending;
  DiscoveryMediaFilter _mediaFilter = DiscoveryMediaFilter.all;
  bool _trustedOnly = false;
  String _searchQuery = '';
  final Set<String> _selectedTags = <String>{};
  List<String> _availableTags = const <String>[];

  // Catalog, Series, Online Stores
  List<PackItem> _discoverPacks = const <PackItem>[];
  List<OnlineStoreEntry> _onlineStores = const <OnlineStoreEntry>[];
  List<OnlineStoreEntry> _liveStores = const <OnlineStoreEntry>[];
  List<SeriesItem> _seriesList = const <SeriesItem>[];
  int _seriesFilterIdx = 0; // 0=All Series, 1=Following, 2=Music, 3=Movies

  // Detail Inspector Drawer
  PackItem? _inspectedPack;
  SeriesItem? _inspectedSeries;

  // Library (Active + Trash + Local Disk Files)
  List<LibraryItem> _activeLibrary = const <LibraryItem>[];
  List<LibraryItem> _archivedLibrary = const <LibraryItem>[];
  final Map<String, LibraryItem> _localArchivedPacks = <String, LibraryItem>{};
  List<LocalMediaTrack> _localTracks = const <LocalMediaTrack>[];
  bool _libraryShowArchived = false;
  String _selectedLibraryPackId = '';
  String _librarySearchQuery = '';
  String _downloadsDir = '';

  // Creator — Publish Pack & Store Presence
  bool _isStoreOpen = false;
  String _storeIconB64 = '';
  List<MountedPack> _mountedPacks = <MountedPack>[];
  String _lastPublishedPackId = '';
  String _preselectedSeriesId = '';
  int _preselectedEpisodeNumber = 1;

  // Ledger (Sales & Invoices / Payouts)
  SellerSalesData _sellerSales = const SellerSalesData();
  BuyerInvoicesData _buyerInvoices = const BuyerInvoicesData();

  // Relay Mode
  RelayStats _relayStats = const RelayStats();
  String _relayCacheDir = '';

  // Watermark Inspector & Local Node Bridge
  WatermarkCheckResult? _lastWatermarkResult;
  String _lastWatermarkSource = '';
  NodeStatus _nodeStatus = const NodeStatus();
  PullProgress _pullProgress = const PullProgress();
  final Map<String, String> _pullPackTitles = <String, String>{};
  final Set<String> _dismissedDownloadKeys = <String>{};
  _PendingAutoPlay? _pendingAutoPlay;
  String _handledCompletedPullKey = '';

  // Notifications, Notices, Wallet
  List<DropNotification> _notifications = const <DropNotification>[];
  int _unreadNotifications = 0;
  List<NetworkNotice> _rawNotices = const <NetworkNotice>[];
  WalletBalance? _walletBalance;
  String _devPaddleSecret = 'dev_paddle_webhook_secret';
  String _activeStorefrontId = '';
  final Map<String, double> _packPlaybackProgress = <String, double>{};
  final List<String> _continuePlayingPackIds = <String>[];

  // Pass 19: Spotlight, Milestones & Autonomous Payouts
  String _spotlightCategory = 'song';
  List<SpotlightChartItem> _spotlightItems = const <SpotlightChartItem>[];
  final Map<String, List<SpotlightChartItem>> _spotlightCache =
      <String, List<SpotlightChartItem>>{};
  CreatorSpotlightStatus _creatorSpotlightStatus = const CreatorSpotlightStatus();
  final List<CreatorMilestone> _uncelebratedMilestones = <CreatorMilestone>[];
  CreatorBankAccount _bankAccount = const CreatorBankAccount();
  List<AutonomousPayoutRecord> _autonomousPayouts = const <AutonomousPayoutRecord>[];
  int _payoutHoldCents = 0;
  final Set<String> _reportedPreviewPackIds = <String>{};

  // Getters
  NavTab get currentTab => _currentTab;
  Locale get locale => _locale;
  bool get isOnline => _isOnline;
  bool get isBusy => _isBusy;
  String? get errorMessage => _errorMessage;
  String? get statusMessage => _statusMessage;
  String? get sessionResetNotice => _sessionResetNotice;
  bool get isAuthenticated => api.isAuthenticated;

  void clearSessionResetNotice() {
    if (_sessionResetNotice == null) return;
    _sessionResetNotice = null;
    notifyListeners();
  }

  void _onSessionInvalidatedCallback(String reason) {
    unawaited(handleSessionInvalidated(reason: reason));
  }
  AuthSession? get session => api.session;

  DiscoveryShelf get discoveryShelf => _discoveryShelf;
  DiscoveryMediaFilter get mediaFilter => _mediaFilter;
  bool get trustedOnly => _trustedOnly;
  String get searchQuery => _searchQuery;
  Set<String> get selectedTags => Set<String>.unmodifiable(_selectedTags);
  List<String> get availableTags => _availableTags;

  List<PackItem> get discoverPacks => _discoverPacks;
  List<OnlineStoreEntry> get onlineStores => _onlineStores;
  List<OnlineStoreEntry> get liveStores =>
      _liveStores.isNotEmpty ? _liveStores : _onlineStores;
  List<SeriesItem> get seriesList =>
      filterOnlineSeries(_seriesList, _onlineStores);
  List<SeriesItem> get allSeriesList => _seriesList;
  List<SeriesItem> get mySeries => _seriesList
      .where((s) => s.creatorId == api.currentUserId)
      .toList(growable: false);
  int get seriesFilterIdx => _seriesFilterIdx;

  PackItem? get inspectedPack => _inspectedPack;
  SeriesItem? get inspectedSeries => _inspectedSeries;

  List<LibraryItem> get activeLibrary => _activeLibrary
      .where((e) => !_localArchivedPacks.containsKey(e.packId))
      .toList(growable: false);
  List<LibraryItem> get archivedLibrary {
    final seen = <String>{};
    final out = <LibraryItem>[];
    for (final item in _archivedLibrary) {
      if (item.packId.isNotEmpty && seen.add(item.packId)) {
        out.add(item);
      }
    }
    for (final item in _localArchivedPacks.values) {
      if (item.packId.isNotEmpty && seen.add(item.packId)) {
        out.add(item);
      }
    }
    return out;
  }
  List<LocalMediaTrack> get localTracks => _localTracks;
  bool get libraryShowArchived => _libraryShowArchived;
  String get selectedLibraryPackId => _selectedLibraryPackId;
  String get librarySearchQuery => _librarySearchQuery;
  String get downloadsDir => _downloadsDir;

  int get liveLibraryCount {
    final archivedIds = archivedLibrary.map((e) => e.packId).toSet();
    final ids = <String>{
      ...activeLibrary.map((e) => e.packId),
      ..._localTracks.map((t) => t.packId),
    }..removeWhere(archivedIds.contains);
    return ids.length;
  }

  bool get isStoreOpen => _isStoreOpen;
  String get storeIconB64 => _storeIconB64;
  List<MountedPack> get mountedPacks => List<MountedPack>.unmodifiable(_mountedPacks);

  /// Returns true if [packId] is currently mounted by the user's local node
  /// (either in local Flutter mounted state or reported live by kaarbit-node).
  bool isPackMounted(String packId) {
    final norm = packId.trim().toLowerCase();
    if (norm.isEmpty) return false;
    if (_mountedPacks.any((m) => m.packId.trim().toLowerCase() == norm)) {
      return true;
    }
    if (_nodeStatus.mountedPacks
        .any((m) => m.packId.trim().toLowerCase() == norm)) {
      return true;
    }
    return false;
  }

  /// Returns true when the current user owns [packId] (active library, trash,
  /// invoices, creator mount, or server ownership flag).
  bool isPackOwned(
    String packId, {
    bool? fallbackOwned,
    bool? fallbackCreator,
  }) {
    if (fallbackOwned == true || fallbackCreator == true) return true;
    final norm = packId.trim().toLowerCase();
    if (norm.isEmpty) return false;
    if (_activeLibrary.any((e) => e.packId.trim().toLowerCase() == norm)) {
      return true;
    }
    if (_archivedLibrary.any((e) => e.packId.trim().toLowerCase() == norm)) {
      return true;
    }
    if (_localArchivedPacks.keys.any((k) => k.trim().toLowerCase() == norm)) {
      return true;
    }
    if (_buyerInvoices.invoices
        .any((inv) => inv.packId.trim().toLowerCase() == norm)) {
      return true;
    }
    return false;
  }

  /// Returns true if [packId] is currently in Deleted / Trash (server or local).
  bool isPackArchivedInLibrary(String packId, {bool? fallbackArchived}) {
    if (fallbackArchived == true) return true;
    final norm = packId.trim().toLowerCase();
    if (norm.isEmpty) return false;
    if (_localArchivedPacks.keys.any((k) => k.trim().toLowerCase() == norm)) {
      return true;
    }
    if (_archivedLibrary.any((e) => e.packId.trim().toLowerCase() == norm)) {
      return true;
    }
    return false;
  }

  /// Returns true if playable local files exist on disk (mounted or downloaded).
  bool hasLocalPlayableFiles(String packId) {
    final norm = packId.trim().toLowerCase();
    if (norm.isEmpty) return false;
    if (isPackMounted(norm)) return true;
    if (_localTracks.any((t) => t.packId.trim().toLowerCase() == norm)) {
      return true;
    }
    return hasLocalDownloadedCopy(packId);
  }

  /// Returns true when an owned pack is deleted/trashed OR missing local files
  /// on disk and should offer a Re-download action.
  bool needsRedownload(
    String packId, {
    bool? isOwned,
    bool? isCreator,
    bool? isArchived,
  }) {
    final owned = isPackOwned(
      packId,
      fallbackOwned: isOwned,
      fallbackCreator: isCreator,
    );
    if (!owned) return false;
    if (isPackMounted(packId)) return false;
    if (isPackArchivedInLibrary(packId, fallbackArchived: isArchived)) {
      return true;
    }
    return !hasLocalPlayableFiles(packId);
  }

  /// Returns true when [packId] is currently hosted by KAARBIT Spotlight.
  bool isPackKaarbitHosted(String packId, {String? servingMode}) {
    if (servingMode == 'KAARBIT_HOSTED') return true;
    final norm = packId.trim().toLowerCase();
    if (norm.isEmpty) return false;
    return _spotlightItems.any(
          (it) => it.packId.trim().toLowerCase() == norm && it.isKaarbitHosted,
        ) ||
        _spotlightCache.values.any(
          (list) => list.any(
            (it) =>
                it.packId.trim().toLowerCase() == norm && it.isKaarbitHosted,
          ),
        );
  }

  /// Returns true when the creator's store for [packId] is currently online.
  bool isPackCreatorOnline(
    String packId, {
    String sellerId = '',
    String storeId = '',
    bool fallbackSeederOnline = false,
  }) {
    if (fallbackSeederOnline) return true;
    if (findLiveStore(storeId: storeId, sellerId: sellerId) != null) {
      return true;
    }
    final norm = packId.trim().toLowerCase();
    if (norm.isEmpty) return false;
    for (final p in _discoverPacks) {
      if (p.packId.trim().toLowerCase() == norm && p.seederOnline) {
        return true;
      }
    }
    for (final st in liveStores) {
      if (st.packs.any((p) => p.packId.trim().toLowerCase() == norm)) {
        return true;
      }
    }
    return false;
  }

  /// Re-download is enabled when the creator is online OR the pack is
  /// KAARBIT_HOSTED on Spotlight (even if the creator's PC is offline).
  bool canRedownloadPack(
    String packId, {
    String sellerId = '',
    String storeId = '',
    bool fallbackSeederOnline = false,
    String? servingMode,
  }) {
    return isPackCreatorOnline(
          packId,
          sellerId: sellerId,
          storeId: storeId,
          fallbackSeederOnline: fallbackSeederOnline,
        ) ||
        isPackKaarbitHosted(packId, servingMode: servingMode);
  }
  String get lastPublishedPackId => _lastPublishedPackId;
  String get preselectedSeriesId => _preselectedSeriesId;
  int get preselectedEpisodeNumber => _preselectedEpisodeNumber;

  SellerSalesData get sellerSales => _sellerSales;
  BuyerInvoicesData get buyerInvoices => _buyerInvoices;

  RelayStats get relayStats => _relayStats;
  WatermarkCheckResult? get lastWatermarkResult => _lastWatermarkResult;
  String get lastWatermarkSource => _lastWatermarkSource;
  bool get isDesktopNodeSupported => localNode.isDesktopNodeSupported;
  bool get isLocalNodeConnected => localNode.isConnected;
  NodeStatus get nodeStatus => _nodeStatus;
  PullProgress get pullProgress => _pullProgress;

  List<DropNotification> get notifications => _notifications;
  int get unreadNotifications => _unreadNotifications;
  List<NetworkNotice> get visibleNotices =>
      noticeStore.filterAndDeduplicate(_rawNotices);
  WalletBalance? get walletBalance => _walletBalance;
  String get devPaddleSecret => _devPaddleSecret;
  List<String> get continuePlayingPackIds =>
      List<String>.unmodifiable(_continuePlayingPackIds);
  double progressForPack(String packId) =>
      _packPlaybackProgress[packId] ?? 0.0;

  // Pass 19 Getters
  String get spotlightCategory => _spotlightCategory;
  List<SpotlightChartItem> get spotlightItems => _spotlightItems;
  CreatorSpotlightStatus get creatorSpotlightStatus => _creatorSpotlightStatus;
  List<CreatorMilestone> get uncelebratedMilestones =>
      List<CreatorMilestone>.unmodifiable(_uncelebratedMilestones);
  CreatorMilestone? get activeCelebrationMilestone =>
      _uncelebratedMilestones.isEmpty ? null : _uncelebratedMilestones.first;
  CreatorBankAccount get bankAccount => _bankAccount;
  List<AutonomousPayoutRecord> get autonomousPayouts => _autonomousPayouts;
  int get payoutHoldCents => _payoutHoldCents;

  void setActiveStorefrontId(String id) {
    _activeStorefrontId = id.trim();
  }

  void _loadLocalPrefs() {
    final p = prefs;
    if (p == null) return;
    final savedLocale = (p.getString(localeCodeKey) ?? 'en').trim().toLowerCase();
    if (supportedLocales.any((l) => l.languageCode == savedLocale)) {
      _locale = Locale(savedLocale);
    }
    playback.setPreferredSubtitleLocale(_locale.languageCode);
    final rawTrash = p.getString(localTrashKey);
    if (rawTrash != null && rawTrash.isNotEmpty) {
      try {
        final decoded = jsonDecode(rawTrash);
        if (decoded is List) {
          for (final ent in decoded.whereType<Map<String, dynamic>>()) {
            final item = LibraryItem.fromJson(ent);
            if (item.packId.isNotEmpty) {
              _localArchivedPacks[item.packId] = item;
            }
          }
        }
      } catch (_) {}
    }
    _storeIconB64 = p.getString(storeIconB64Key) ?? '';
    _downloadsDir = p.getString(downloadsDirKey) ?? '';
    _devPaddleSecret =
        p.getString(devPaddleSecretKey) ?? 'dev_paddle_webhook_secret';
    _relayStats = _relayStats.copyWith(
      enabled: p.getBool(relayEnabledKey) ?? false,
      maxUploadKbps: p.getInt(relayMaxKbpsKey) ?? 2000,
      maxCacheGb: p.getInt(relayMaxCacheGbKey) ?? 5,
    );
    final rawMounted = p.getString(mountedPacksKey);
    if (rawMounted != null && rawMounted.isNotEmpty) {
      try {
        final decoded = jsonDecode(rawMounted);
        if (decoded is List) {
          _mountedPacks = decoded
              .whereType<Map<String, dynamic>>()
              .map(MountedPack.fromJson)
              .where((m) => m.packId.isNotEmpty)
              .toList();
        }
      } catch (_) {}
    }
  }

  Future<void> _saveMountedPacks() async {
    final p = prefs;
    if (p == null) return;
    await p.setString(
      mountedPacksKey,
      jsonEncode(_mountedPacks.map((m) => m.toJson()).toList(growable: false)),
    );
  }

  Future<void> _saveLocalTrash() async {
    final p = prefs;
    if (p == null) return;
    await p.setString(
      localTrashKey,
      jsonEncode(
        _localArchivedPacks.values.map((e) => e.toJson()).toList(growable: false),
      ),
    );
  }

  Future<void> setLocale(Locale next) async {
    final code = next.languageCode.trim().toLowerCase();
    final matched = supportedLocales.firstWhere(
      (l) => l.languageCode == code,
      orElse: () => const Locale('en'),
    );
    if (_locale == matched) return;
    _locale = matched;
    playback.setPreferredSubtitleLocale(matched.languageCode);
    await prefs?.setString(localeCodeKey, matched.languageCode);
    notifyListeners();
  }

  Future<void> initialize({bool resolvePlatformDirs = true}) async {
    if (resolvePlatformDirs) {
      if (_downloadsDir.isEmpty) {
        _downloadsDir = await LocalMediaScanner.resolveDefaultDownloadsDir();
      }
      _relayCacheDir = await LocalMediaScanner.resolveRelayCacheDir();
      rescanRelayCache();
    }
    await refreshAll(syncLocalNode: resolvePlatformDirs || localNode.isConnected);
    if (api.isAuthenticated) {
      unawaited(refreshUncelebratedMilestones(silent: true));
    }
    if (api.isAuthenticated && !localNode.isConnected && resolvePlatformDirs) {
      unawaited(
        presence.ensureConnected(
          wsUrl: PresenceClient.deriveWsUrl(api.baseUrl),
          peerId: api.currentUserId,
          role: _isStoreOpen ? 'seller' : 'buyer',
        ),
      );
    }
  }

  Future<void> _syncLocalNode() async {
    if (!localNode.isDesktopNodeSupported || !api.isAuthenticated) return;
    final ok = await localNode.ensureStartedAndConfigured(
      serverUrl: api.baseUrl,
      userId: api.currentUserId,
      userHandle: session?.displayName ?? 'KAARBIT Creator',
      downloadDir: _downloadsDir,
      storeIconB64: _storeIconB64,
    );
    if (ok) {
      try {
        _nodeStatus = await localNode.fetchStatus();
        _isStoreOpen = _nodeStatus.storeOpen;
        await _reconcileMountedPacksWithNode();
      } catch (_) {}
      unawaited(_ensureNodeEventsSocket());
    }
  }

  Future<void> _reconcileMountedPacksWithNode() async {
    final nodePacks = _nodeStatus.mountedPacks;
    final knownIds = _mountedPacks.map((m) => m.packId.toLowerCase()).toSet();
    var added = false;
    for (final np in nodePacks) {
      if (np.packId.isNotEmpty && !knownIds.contains(np.packId.toLowerCase())) {
        _mountedPacks = <MountedPack>[..._mountedPacks, np];
        knownIds.add(np.packId.toLowerCase());
        added = true;
      }
    }
    if (added) {
      await _saveMountedPacks();
      notifyListeners();
    }
  }

  Future<void> _ensureLocalMountedPacksSyncedToNode() async {
    if (!localNode.isConnected) return;
    try {
      _nodeStatus = await localNode.fetchStatus();
    } catch (_) {
      return;
    }
    final nodeIds =
        _nodeStatus.mountedPacks.map((m) => m.packId.toLowerCase()).toSet();
    for (final mp in _mountedPacks) {
      if (mp.packId.isEmpty || nodeIds.contains(mp.packId.toLowerCase())) {
        continue;
      }
      if (mp.folderPath.trim().isEmpty) continue;
      final exists = Directory(mp.folderPath).existsSync() ||
          File(mp.folderPath).existsSync();
      if (!exists) continue;
      try {
        await localNode.mountPack(
          packId: mp.packId,
          folderPath: mp.folderPath,
          title: mp.title,
          artist: mp.artist,
          priceCents: mp.priceCents,
          mediaType: mp.mediaType,
          tags: mp.tags,
          description: mp.description,
          coverArtPath: mp.coverArtPath,
          coverArtB64: mp.coverArtB64,
          trailerFilePath: mp.trailerFilePath,
          previewTrackRelPath: mp.previewTrackRelPath,
          seriesId: mp.seriesId,
          episodeNumber: mp.episodeNumber,
        );
      } catch (_) {}
    }
  }

  Future<void> shutdownLocalNode() async {
    _pullPollTimer?.cancel();
    _pullPollTimer = null;
    _nodeEventsReconnectTimer?.cancel();
    _nodeEventsReconnectTimer = null;
    await _nodeEventsSub?.cancel();
    _nodeEventsSub = null;
    try {
      await _nodeEventsSocket?.close();
    } catch (_) {}
    _nodeEventsSocket = null;
    await localNode.shutdown();
  }

  void setTab(NavTab tab) {
    if (_currentTab == tab) return;
    _currentTab = tab;
    notifyListeners();
    switch (tab) {
      case NavTab.discover:
        refreshDiscover(silent: true);
        break;
      case NavTab.liveStores:
        refreshLiveStores(silent: true);
        refreshSeries(silent: true);
        break;
      case NavTab.series:
      case NavTab.manageSeries:
        refreshSeries(silent: true);
        break;
      case NavTab.library:
        refreshLibrary(silent: true);
        break;
      case NavTab.publishPack:
        refreshSeries(silent: true);
        refreshAccount(silent: true);
        refreshCreatorSpotlightStatus(silent: true);
        break;
      case NavTab.payouts:
        refreshSalesAndInvoices(silent: true);
        refreshAccount(silent: true);
        refreshPayoutsDashboard(silent: true);
        break;
      case NavTab.relay:
        rescanRelayCache();
        refreshOnlineStores(silent: true);
        refreshAccount(silent: true);
        break;
      case NavTab.watermarkCheck:
        break;
      case NavTab.settings:
        refreshAccount(silent: true);
        break;
    }
  }

  void openPublishForSeries(SeriesItem series) {
    _preselectedSeriesId = series.id;
    _preselectedEpisodeNumber = series.episodeCount + 1;
    _currentTab = NavTab.publishPack;
    notifyListeners();
  }

  void setSeriesFilterIdx(int idx) {
    if (_seriesFilterIdx == idx) return;
    _seriesFilterIdx = idx;
    notifyListeners();
  }

  void inspectPack(PackItem pack) {
    _inspectedPack = pack;
    _inspectedSeries = null;
    notifyListeners();
  }

  void inspectPackById(String packId) {
    for (final p in _discoverPacks) {
      if (p.packId == packId) {
        inspectPack(p);
        return;
      }
    }
    for (final st in _onlineStores) {
      for (final p in st.packs) {
        if (p.packId == packId) {
          inspectPack(p);
          return;
        }
      }
    }
  }

  void inspectSeries(SeriesItem series) {
    _inspectedSeries = series;
    _inspectedPack = null;
    notifyListeners();
  }

  void closeInspector() {
    if (_inspectedPack == null && _inspectedSeries == null) return;
    _inspectedPack = null;
    _inspectedSeries = null;
    notifyListeners();
  }

  Future<void> setServerUrl(String url) async {
    await api.setBaseUrl(url);
    await refreshAll();
  }

  Future<void> setDiscoveryShelf(DiscoveryShelf shelf) async {
    if (_discoveryShelf == shelf) return;
    _discoveryShelf = shelf;
    notifyListeners();
    if (shelf == DiscoveryShelf.series) {
      await refreshSeries();
    } else {
      await refreshDiscover();
    }
  }

  Future<void> setMediaFilter(DiscoveryMediaFilter filter) async {
    if (_mediaFilter == filter) return;
    _mediaFilter = filter;
    notifyListeners();
    await refreshDiscover();
  }

  Future<void> toggleTrustedOnly() async {
    _trustedOnly = !_trustedOnly;
    notifyListeners();
    await refreshDiscover();
  }

  Future<void> setSearchQuery(String query) async {
    _searchQuery = query;
    notifyListeners();
    await refreshDiscover();
  }

  Future<void> toggleTag(String tag) async {
    final existing = _selectedTags.firstWhere(
      (t) => t.toLowerCase() == tag.toLowerCase(),
      orElse: () => '',
    );
    if (existing.isNotEmpty) {
      _selectedTags.remove(existing);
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

  void setSelectedLibraryPackId(String packId) {
    _selectedLibraryPackId = packId;
    notifyListeners();
  }

  void setLibrarySearchQuery(String query) {
    _librarySearchQuery = query;
    notifyListeners();
  }

  void openPackInLibrary(String packId) {
    _libraryShowArchived = false;
    _selectedLibraryPackId = packId;
    _inspectedPack = null;
    _inspectedSeries = null;
    _currentTab = NavTab.library;
    notifyListeners();
    refreshLibrary(silent: true);
  }

  Future<void> refreshAll({bool syncLocalNode = true}) async {
    _isBusy = true;
    _errorMessage = null;
    notifyListeners();
    try {
      _isOnline = await api.checkHealth();
      if (_isOnline && api.isAuthenticated) {
        final sessionOk = await api.verifySession();
        if (!sessionOk) {
          return;
        }
      }
      if (syncLocalNode) {
        await _syncLocalNode();
        if (api.isAuthenticated && !localNode.isConnected) {
          unawaited(
            presence.ensureConnected(
              wsUrl: PresenceClient.deriveWsUrl(api.baseUrl),
              peerId: api.currentUserId,
              role: _isStoreOpen ? 'seller' : 'buyer',
            ),
          );
        }
      }
      await Future.wait<void>(<Future<void>>[
        refreshDiscover(silent: true),
        refreshSeries(silent: true),
        if (api.isAuthenticated) refreshLibrary(silent: true),
        if (api.isAuthenticated) refreshNotifications(silent: true),
        if (api.isAuthenticated) refreshNotices(silent: true),
        if (api.isAuthenticated) refreshAccount(silent: true),
        if (api.isAuthenticated) refreshSalesAndInvoices(silent: true),
      ]);
      rescanLocalLibrary(notify: false);
    } finally {
      _isBusy = false;
      notifyListeners();
    }
  }

  /// Mirrors `render_storefront_view` in `clients/desktop/src/ui_shell.cpp`:
  /// only packs backed by currently online stores appear in Discover.
  static List<PackItem> filterOnlineDiscoverPacks(
    List<PackItem> items,
    List<OnlineStoreEntry> onlineStores,
  ) {
    if (onlineStores.isEmpty) {
      return const <PackItem>[];
    }
    final onlineStoreIds = <String>{};
    final onlineSellerIds = <String>{};
    final onlinePackIds = <String>{};
    for (final st in onlineStores) {
      if (st.storeId.isNotEmpty) onlineStoreIds.add(st.storeId.toLowerCase());
      if (st.sellerId.isNotEmpty) {
        onlineSellerIds.add(st.sellerId.toLowerCase());
      }
      for (final pk in st.packs) {
        if (pk.packId.isNotEmpty) onlinePackIds.add(pk.packId.toLowerCase());
      }
    }

    return items.where((pk) {
      if (pk.isTrailer) return false;
      if (pk.packId.isNotEmpty &&
          onlinePackIds.contains(pk.packId.toLowerCase())) {
        return true;
      }
      final stLow = pk.storeId.toLowerCase();
      final slLow = pk.sellerId.toLowerCase();
      return (stLow.isNotEmpty &&
              (onlineStoreIds.contains(stLow) ||
                  onlineSellerIds.contains(stLow))) ||
          (slLow.isNotEmpty &&
              (onlineSellerIds.contains(slLow) ||
                  onlineStoreIds.contains(slLow)));
    }).toList(growable: false);
  }

  Future<void> refreshDiscover({bool silent = false}) async {
    if (!silent) {
      _isBusy = true;
      _errorMessage = null;
      notifyListeners();
    }
    try {
      unawaited(refreshSpotlight(silent: true));
      final onlineStores = await api.fetchLiveStores();
      final result = await api.fetchDiscovery(
        shelf: _discoveryShelf.apiValue,
        mediaType: _mediaFilter.apiValue,
        query: _searchQuery,
        tags: _selectedTags.toList(growable: false),
        trustedOnly: _trustedOnly,
      );
      final mergedStores = <OnlineStoreEntry>[];
      final storeIndexByKey = <String, int>{};

      void mergeStore(OnlineStoreEntry incoming) {
        final stKey = incoming.storeId.toLowerCase();
        final slKey = incoming.sellerId.toLowerCase();
        var existingIdx = -1;
        if (stKey.isNotEmpty && storeIndexByKey.containsKey(stKey)) {
          existingIdx = storeIndexByKey[stKey]!;
        } else if (slKey.isNotEmpty && storeIndexByKey.containsKey(slKey)) {
          existingIdx = storeIndexByKey[slKey]!;
        }
        if (existingIdx < 0) {
          final idx = mergedStores.length;
          mergedStores.add(incoming);
          if (stKey.isNotEmpty) storeIndexByKey[stKey] = idx;
          if (slKey.isNotEmpty) storeIndexByKey[slKey] = idx;
          return;
        }
        final existing = mergedStores[existingIdx];
        final seenPackIds = <String>{
          for (final pk in existing.packs)
            if (pk.packId.isNotEmpty) pk.packId.toLowerCase(),
        };
        final combinedPacks = <PackItem>[...existing.packs];
        for (final pk in incoming.packs) {
          if (pk.packId.isNotEmpty &&
              seenPackIds.add(pk.packId.toLowerCase())) {
            combinedPacks.add(pk);
          }
        }
        if (combinedPacks.length != existing.packs.length) {
          mergedStores[existingIdx] = OnlineStoreEntry(
            storeId: existing.storeId,
            sellerId: existing.sellerId,
            storeName: existing.storeName.isNotEmpty
                ? existing.storeName
                : incoming.storeName,
            avatarUrl: existing.avatarUrl.isNotEmpty
                ? existing.avatarUrl
                : incoming.avatarUrl,
            storeIconB64: existing.storeIconB64.isNotEmpty
                ? existing.storeIconB64
                : incoming.storeIconB64,
            onlinePackCount: combinedPacks.length,
            peerStatus: existing.peerStatus,
            reputationTag: existing.reputationTag,
            avgRating: existing.avgRating,
            ratingCount: existing.ratingCount,
            verifiedSalesCount: existing.verifiedSalesCount,
            featuredPack: existing.featuredPack ?? incoming.featuredPack,
            packs: combinedPacks,
          );
        }
      }

      for (final st in onlineStores) {
        mergeStore(st);
      }
      for (final st in result.stores) {
        mergeStore(st);
      }
      _onlineStores = mergedStores;
      _liveStores = mergedStores;
      _discoverPacks = filterOnlineDiscoverPacks(result.items, mergedStores);
      _availableTags =
          mergedStores.isEmpty ? const <String>[] : result.availableTags;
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

  Future<void> refreshOnlineStores({bool silent = false}) async {
    try {
      final stores = await api.fetchLiveStores();
      _onlineStores = stores;
      _liveStores = stores;
      _isOnline = true;
      if (!silent) notifyListeners();
    } catch (_) {}
  }

  Future<void> refreshLiveStores({bool silent = false}) async {
    if (!silent) {
      _isBusy = true;
      _errorMessage = null;
      notifyListeners();
    }
    try {
      final stores = await api.fetchLiveStores();
      _liveStores = stores;
      _onlineStores = stores;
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

  OnlineStoreEntry? findLiveStore({String storeId = '', String sellerId = ''}) {
    final stLow = storeId.toLowerCase();
    final slLow = sellerId.toLowerCase();
    for (final st in liveStores) {
      final curSt = st.storeId.toLowerCase();
      final curSl = st.sellerId.toLowerCase();
      if ((stLow.isNotEmpty && (curSt == stLow || curSl == stLow)) ||
          (slLow.isNotEmpty && (curSl == slLow || curSt == slLow))) {
        return st;
      }
    }
    return null;
  }

  Future<OnlineStoreEntry?> fetchStorefront(String storeOrSellerId) async {
    final id = storeOrSellerId.trim();
    if (id.isEmpty) return null;
    try {
      final fetched = await api.fetchStorePacks(id);
      if (fetched != null) {
        final low = id.toLowerCase();
        bool matches(OnlineStoreEntry s) =>
            s.storeId.toLowerCase() == low ||
            s.sellerId.toLowerCase() == low ||
            s.storeId.toLowerCase() == fetched.storeId.toLowerCase() ||
            s.sellerId.toLowerCase() == fetched.sellerId.toLowerCase();

        final updatedLive = <OnlineStoreEntry>[];
        var replaced = false;
        for (final s in _liveStores) {
          if (matches(s)) {
            if (fetched.peerStatus == 'online') {
              updatedLive.add(fetched);
            }
            replaced = true;
          } else {
            updatedLive.add(s);
          }
        }
        if (!replaced && fetched.peerStatus == 'online') {
          updatedLive.add(fetched);
        }
        _liveStores = updatedLive;
        _onlineStores = updatedLive;
        _isOnline = true;
        notifyListeners();
      }
      return fetched;
    } catch (_) {
      return null;
    }
  }

  /// Filters public series to those backed by a currently online creator store
  /// (mirrors Discover's online-store presence filter).
  static List<SeriesItem> filterOnlineSeries(
    List<SeriesItem> series,
    List<OnlineStoreEntry> onlineStores,
  ) {
    if (onlineStores.isEmpty) {
      return const <SeriesItem>[];
    }
    final onlineSellerIds = <String>{};
    final onlineStoreIds = <String>{};
    final onlineSeriesIds = <String>{};
    for (final st in onlineStores) {
      if (st.sellerId.isNotEmpty) onlineSellerIds.add(st.sellerId);
      if (st.storeId.isNotEmpty) onlineStoreIds.add(st.storeId);
      for (final pk in st.packs) {
        if (pk.seriesId.isNotEmpty) onlineSeriesIds.add(pk.seriesId);
      }
    }
    return series.where((s) {
      if (s.creatorId.isNotEmpty &&
          (onlineSellerIds.contains(s.creatorId) ||
              onlineStoreIds.contains(s.creatorId))) {
        return true;
      }
      return s.id.isNotEmpty && onlineSeriesIds.contains(s.id);
    }).toList(growable: false);
  }

  Future<void> refreshSeries({bool silent = false}) async {
    if (!silent) {
      _isBusy = true;
      _errorMessage = null;
      notifyListeners();
    }
    try {
      final results = await Future.wait<dynamic>(<Future<dynamic>>[
        api.fetchOnlineStores(),
        api.fetchSeries(),
      ]);
      _onlineStores = results[0] as List<OnlineStoreEntry>;
      _seriesList = results[1] as List<SeriesItem>;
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

  Future<SeriesItem> createSeries({
    required String title,
    required String description,
    required String mediaType,
    String coverImagePath = '',
  }) async {
    var coverB64 = '';
    if (coverImagePath.trim().isNotEmpty) {
      coverB64 = await _encodeImageBase64(coverImagePath.trim());
    }
    final created = await api.createSeries(
      title: title.trim(),
      description: description.trim(),
      coverUrl: coverB64,
      mediaType: mediaType,
    );
    _preselectedSeriesId = created.id;
    _preselectedEpisodeNumber = 1;
    await refreshSeries(silent: true);
    notifyListeners();
    return created;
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
        if (_inspectedSeries?.id == updated.id) {
          _inspectedSeries = updated;
        }
        notifyListeners();
      }
    } catch (e) {
      _errorMessage = e.toString();
      notifyListeners();
    }
  }

  /// Mirrors `DesktopController::seller_set_store_open`:
  /// Connects WebSocket `/ws` presence (`register` -> `heartbeat` + `announce_pack`)
  /// or closes (`store_close`) and refreshes `/stores/online`.
  Future<void> setStoreOpen(bool open) async {
    final uid = api.currentUserId;
    if (uid.isEmpty) {
      throw const ApiException('Sign in required to open or close your store.');
    }
    if (localNode.isConnected) {
      if (open) {
        await _ensureLocalMountedPacksSyncedToNode();
      }
      _nodeStatus = open
          ? await localNode.openStore(storeIconB64: _storeIconB64)
          : await localNode.closeStore();
      _isStoreOpen = _nodeStatus.storeOpen;
    } else {
      if (open) {
        await api.openStore(
          storeName: session?.displayName ?? 'KAARBIT Creator',
          storeIconB64: _storeIconB64,
        );
      } else {
        await api.closeStore();
      }
      final wsUrl = PresenceClient.deriveWsUrl(api.baseUrl);
      await presence.setStoreOpen(
        open: open,
        wsUrl: wsUrl,
        userId: uid,
        storeName: session?.displayName ?? 'KAARBIT Creator',
        storeIconB64: _storeIconB64,
        mountedPacks: _mountedPacks,
      );
      if (open) {
        for (final mp in _mountedPacks) {
          if (mp.packId.isEmpty) continue;
          try {
            await api.publishPack(
              packId: mp.packId,
              title: mp.title,
              artist: mp.artist.isNotEmpty
                  ? mp.artist
                  : (session?.displayName ?? 'Creator'),
              mediaType: mp.mediaType,
              priceCents: mp.priceCents > 0 ? mp.priceCents : 1000,
              tags: mp.tags.isNotEmpty
                  ? mp.tags
                  : <String>[mp.isMovie ? 'Short Film' : 'Electronic'],
              description: mp.description,
              previewTrackRelPath: mp.previewTrackRelPath,
              isTrailer: false,
              trailerPackId: mp.trailerPackId,
              coverArtB64: mp.coverArtB64,
              hasInlineTrailer: mp.trailerPackId.isNotEmpty,
              trailerTitle: mp.trailerPackId.isNotEmpty
                  ? '${mp.title} (${mp.isMovie ? 'Trailer' : '30s Preview'})'
                  : '',
              seriesId: mp.seriesId,
              episodeNumber: mp.seriesId.isEmpty ? 0 : mp.episodeNumber,
              fileName: mp.firstFileName,
              fileCount: mp.mediaFiles.isEmpty ? 1 : mp.mediaFiles.length,
              trackNames: mp.trackNames.take(200).toList(growable: false),
            );
          } on ApiException catch (e) {
            if (e.isSessionInvalidated) rethrow;
          } catch (_) {}
        }
      }
      _isStoreOpen = open;
    }
    _statusMessage = open ? 'Store is now LIVE.' : 'Store closed.';
    notifyListeners();
    await refreshOnlineStores(silent: true);
    await refreshDiscover(silent: true);
    if (_activeStorefrontId.isNotEmpty) {
      await fetchStorefront(_activeStorefrontId);
    }
  }

  Future<void> setStoreIconFromFile(String imagePath) async {
    final b64 = await _encodeImageBase64(imagePath);
    _storeIconB64 = b64;
    await prefs?.setString(storeIconB64Key, b64);
    if (localNode.isConnected && api.isAuthenticated) {
      try {
        await localNode.configure(
          serverUrl: api.baseUrl,
          userId: api.currentUserId,
          userHandle: session?.displayName ?? 'KAARBIT Creator',
          downloadDir: _downloadsDir,
          storeIconB64: b64,
        );
      } catch (_) {}
    }
    notifyListeners();
  }

  /// Mirrors `DesktopController::seller_mount_pack_internal`:
  /// 1. Validates inputs & 1–5 tags (and mandatory trailer for MOVIE)
  /// 2. Scans local folder/files via `LocalMediaScanner`
  /// 3. Encodes optional cover art to base64 (<= 128 KiB)
  /// 4. Calls `POST /packs/publish` on Control Plane
  /// 5. Persists `MountedPack` + writes `pack_manifest.json`
  /// 6. Announces pack via WebSocket `/ws` if store is open
  /// 7. Rescans local library and refreshes catalog/library
  Future<MountedPack> mountPack({
    required String packId,
    required String folderPath,
    required String title,
    required String artist,
    required int priceCents,
    required String mediaType,
    required List<String> tags,
    String description = '',
    String coverArtPath = '',
    String trailerFilePath = '',
    String previewTrackRelPath = '',
    String seriesId = '',
    int episodeNumber = 0,
    List<PackMediaFile>? preScannedFiles,
  }) async {
    final normPackId = packId.trim().isNotEmpty
        ? packId.trim()
        : ApiClient.generateUuidV4();
    if (!ApiClient.isValidUuid(normPackId)) {
      throw const ApiException('Pack UUID must be a valid 36-character UUID.');
    }
    if (title.trim().isEmpty) {
      throw const ApiException('Pack title is required.');
    }
    if (priceCents <= 0) {
      throw const ApiException('Price must be greater than \$0.00.');
    }

    final cleanTags = _cleanTags(tags);
    if (cleanTags.isEmpty || cleanTags.length > 5) {
      throw const ApiException('Select 1 to 5 tags before publishing.');
    }

    final normMediaType =
        mediaType.toUpperCase() == 'MOVIE' ? 'MOVIE' : 'MUSIC';
    final isMovie = normMediaType == 'MOVIE';
    if (isMovie && trailerFilePath.trim().isEmpty) {
      throw const ApiException(
        'MOVIE listings require a trailer video file (.mp4/.mov/.mkv/.webm).',
      );
    }

    if (_mountedPacks.any((m) => m.packId == normPackId)) {
      throw ApiException('Duplicate Pack UID: $normPackId is already mounted.');
    }

    final scannedFiles = (preScannedFiles != null && preScannedFiles.isNotEmpty)
        ? preScannedFiles
        : LocalMediaScanner.scanSupportedMediaFiles(folderPath);
    if (folderPath.trim().isEmpty && scannedFiles.isEmpty) {
      throw const ApiException('Select a pack folder or media files to mount.');
    }
    if (scannedFiles.isEmpty) {
      throw const ApiException(
        'No supported media files found in selected folder.',
      );
    }

    var coverB64 = '';
    if (coverArtPath.trim().isNotEmpty) {
      coverB64 = await _encodeImageBase64(coverArtPath.trim());
    }

    final trailerPackId = (isMovie || scannedFiles.isNotEmpty)
        ? ApiClient.generateUuidV4()
        : '';

    var resolvedTrailerPackId = trailerPackId;
    var resolvedPreviewRel = previewTrackRelPath;
    var resolvedCoverB64 = coverB64;
    var resolvedFiles = scannedFiles;
    if (localNode.isConnected) {
      final res = await localNode.mountPack(
        packId: normPackId,
        folderPath: folderPath.trim(),
        title: title.trim(),
        artist: artist.trim().isNotEmpty
            ? artist.trim()
            : (session?.displayName ?? 'Creator'),
        priceCents: priceCents,
        mediaType: normMediaType,
        tags: cleanTags,
        description: description.trim(),
        coverArtPath: coverArtPath.trim(),
        coverArtB64: coverB64,
        trailerFilePath: trailerFilePath.trim(),
        previewTrackRelPath: previewTrackRelPath,
        seriesId: seriesId,
        episodeNumber: seriesId.isEmpty ? 0 : episodeNumber,
      );
      final rawMp = res['mounted_pack'];
      if (rawMp is Map) {
        final mpMap = Map<String, dynamic>.from(rawMp);
        final parsedNodePack = MountedPack.fromJson(mpMap);
        if (parsedNodePack.trailerPackId.isNotEmpty) {
          resolvedTrailerPackId = parsedNodePack.trailerPackId;
        }
        if (parsedNodePack.previewTrackRelPath.isNotEmpty) {
          resolvedPreviewRel = parsedNodePack.previewTrackRelPath;
        }
        if (parsedNodePack.coverArtB64.isNotEmpty) {
          resolvedCoverB64 = parsedNodePack.coverArtB64;
        }
        if (parsedNodePack.mediaFiles.isNotEmpty) {
          resolvedFiles = parsedNodePack.mediaFiles;
        }
      }
      try {
        _nodeStatus = await localNode.fetchStatus();
      } catch (_) {}
    } else {
      await api.publishPack(
        packId: normPackId,
        title: title.trim(),
        artist: artist.trim().isNotEmpty
            ? artist.trim()
            : (session?.displayName ?? 'Creator'),
        mediaType: normMediaType,
        priceCents: priceCents,
        tags: cleanTags,
        description: description.trim(),
        previewTrackRelPath: previewTrackRelPath,
        isTrailer: false,
        trailerPackId: trailerPackId,
        coverArtB64: coverB64,
        hasInlineTrailer: trailerPackId.isNotEmpty,
        trailerTitle: isMovie
            ? '${title.trim()} (Trailer)'
            : '${title.trim()} (30s Preview)',
        seriesId: seriesId,
        episodeNumber: seriesId.isEmpty ? 0 : episodeNumber,
        fileName: scannedFiles.isNotEmpty ? scannedFiles.first.relativePath : '',
        fileCount: scannedFiles.isNotEmpty ? scannedFiles.length : 1,
        trackNames: scannedFiles
            .take(200)
            .map((f) => f.relativePath)
            .toList(growable: false),
      );
    }

    final mounted = MountedPack(
      packId: normPackId,
      title: title.trim(),
      artist: artist.trim().isNotEmpty
          ? artist.trim()
          : (session?.displayName ?? 'Creator'),
      mediaType: normMediaType,
      priceCents: priceCents,
      folderPath: folderPath.trim(),
      description: description.trim(),
      coverArtPath: coverArtPath.trim(),
      coverArtB64: resolvedCoverB64,
      trailerPackId: resolvedTrailerPackId,
      trailerFilePath: trailerFilePath.trim(),
      previewTrackRelPath: resolvedPreviewRel,
      tags: cleanTags,
      seriesId: seriesId,
      episodeNumber: seriesId.isEmpty ? 0 : episodeNumber,
      mediaFiles: resolvedFiles,
    );

    _mountedPacks = <MountedPack>[..._mountedPacks, mounted];
    _lastPublishedPackId = normPackId;
    await _saveMountedPacks();
    LocalMediaScanner.writePackManifestBestEffort(mounted);

    if (_isStoreOpen && !localNode.isConnected) {
      presence.announceMountedPack(mounted);
    }

    rescanLocalLibrary(notify: false);
    notifyListeners();
    await refreshLibrary(silent: true);
    await refreshDiscover(silent: true);
    await refreshLiveStores(silent: true);
    if (_activeStorefrontId.isNotEmpty) {
      await fetchStorefront(_activeStorefrontId);
    }
    return mounted;
  }

  /// Updates a mounted pack in-place without unmounting or closing the store.
  Future<MountedPack> updateMountedPack({
    required MountedPack existing,
    required String title,
    required String artist,
    required int priceCents,
    String description = '',
    List<String> tags = const <String>[],
    String previewTrackRelPath = '',
    String? coverArtPath,
    String? coverArtB64,
  }) async {
    final cleanTags = tags
        .map((t) => t.trim())
        .where((t) => t.isNotEmpty)
        .take(5)
        .toList(growable: false);
    final resolvedTitle = title.trim().isNotEmpty ? title.trim() : existing.title;
    final resolvedArtist =
        artist.trim().isNotEmpty ? artist.trim() : existing.artist;
    final resolvedPreview = previewTrackRelPath.trim().isNotEmpty
        ? previewTrackRelPath.trim()
        : existing.previewTrackRelPath;
    var resolvedCoverPath = coverArtPath?.trim() ?? existing.coverArtPath;
    var resolvedCoverB64 = coverArtB64 ?? existing.coverArtB64;
    if (coverArtPath != null && coverArtPath.trim().isNotEmpty) {
      try {
        resolvedCoverB64 = await _encodeImageBase64(coverArtPath.trim());
      } catch (_) {}
    }

    var resolvedTrailerId = existing.trailerPackId;
    if (localNode.isConnected) {
      final res = await localNode.updatePack(
        packId: existing.packId,
        title: resolvedTitle,
        artist: resolvedArtist,
        priceCents: priceCents,
        tags: cleanTags,
        description: description.trim(),
        coverArtPath: resolvedCoverPath,
        coverArtB64: resolvedCoverB64,
        previewTrackRelPath: resolvedPreview,
        seriesId: existing.seriesId,
        episodeNumber: existing.episodeNumber,
      );
      final rawMp = res['mounted_pack'];
      if (rawMp is Map<String, dynamic>) {
        final nativeTrailer = (rawMp['trailer_pack_id'] as String?) ?? '';
        if (nativeTrailer.isNotEmpty) {
          resolvedTrailerId = nativeTrailer;
        }
      }
      try {
        _nodeStatus = await localNode.fetchStatus();
      } catch (_) {}
    } else if (api.isAuthenticated) {
      final res = await api.updatePack(
        packId: existing.packId,
        title: resolvedTitle,
        artist: resolvedArtist,
        mediaType: existing.mediaType,
        priceCents: priceCents,
        tags: cleanTags,
        description: description.trim(),
        trailerPackId: resolvedTrailerId,
        coverArtB64: resolvedCoverB64,
        previewTrackRelPath: resolvedPreview,
        seriesId: existing.seriesId,
        episodeNumber: existing.episodeNumber,
        fileName: existing.firstFileName,
        fileCount: existing.mediaFiles.isNotEmpty
            ? existing.mediaFiles.length
            : 1,
        trackNames: existing.trackNames.take(200).toList(growable: false),
      );
      final rawTrailer = (res['trailer_pack_id'] as String?) ?? '';
      if (rawTrailer.isNotEmpty) {
        resolvedTrailerId = rawTrailer;
      }
    }

    final updated = MountedPack(
      packId: existing.packId,
      title: resolvedTitle,
      artist: resolvedArtist,
      mediaType: existing.mediaType,
      priceCents: priceCents,
      folderPath: existing.folderPath,
      description: description.trim(),
      coverArtPath: resolvedCoverPath,
      coverArtB64: resolvedCoverB64,
      trailerPackId: resolvedTrailerId,
      trailerFilePath: existing.trailerFilePath,
      previewTrackRelPath: resolvedPreview,
      tags: cleanTags,
      seriesId: existing.seriesId,
      episodeNumber: existing.episodeNumber,
      mediaFiles: existing.mediaFiles,
    );

    _mountedPacks = _mountedPacks
        .map((m) => m.packId == existing.packId ? updated : m)
        .toList(growable: false);
    await _saveMountedPacks();
    LocalMediaScanner.writePackManifestBestEffort(updated);

    if (_isStoreOpen && !localNode.isConnected) {
      presence.announceMountedPack(updated);
    }

    rescanLocalLibrary(notify: false);
    notifyListeners();
    await refreshDiscover(silent: true);
    await refreshLiveStores(silent: true);
    return updated;
  }

  /// Unmounts a mounted pack from active P2P seeding and hides it from other
  /// clients' Discover/Storefront while keeping the creator's store OPEN.
  Future<void> unmountPack(String packId) async {
    final idx = _mountedPacks.indexWhere((m) => m.packId == packId);
    final existing = idx >= 0 ? _mountedPacks[idx] : null;

    if (localNode.isConnected) {
      await localNode.unmountPack(packId);
      try {
        _nodeStatus = await localNode.fetchStatus();
        _isStoreOpen = _nodeStatus.storeOpen;
      } catch (_) {}
    } else {
      if (existing != null) {
        presence.unannounceMountedPack(existing);
      }
      try {
        await api.unmountPack(
          packId: packId,
          trailerPackId: existing?.trailerPackId ?? '',
        );
      } catch (_) {}
    }

    _mountedPacks =
        _mountedPacks.where((m) => m.packId != packId).toList(growable: true);
    if (_lastPublishedPackId == packId) {
      _lastPublishedPackId = '';
    }
    await _saveMountedPacks();
    rescanLocalLibrary(notify: false);
    _statusMessage = 'Pack unmounted while keeping your store open.';
    notifyListeners();
    await refreshDiscover(silent: true);
    await refreshLiveStores(silent: true);
  }

  Future<void> refreshLibrary({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    if (!silent) {
      _isBusy = true;
      _errorMessage = null;
      notifyListeners();
    }
    try {
      final results =
          await Future.wait<List<LibraryItem>>(<Future<List<LibraryItem>>>[
        api.fetchLibrary(archived: false),
        api.fetchLibrary(archived: true),
      ]);
      _activeLibrary = results[0];
      _archivedLibrary = results[1];
      // Reconcile server-archived items with local trash cache.
      final serverArchivedIds = _archivedLibrary.map((e) => e.packId).toSet();
      var trashChanged = false;
      for (final sid in serverArchivedIds) {
        if (_localArchivedPacks.remove(sid) != null) {
          trashChanged = true;
        }
      }
      if (trashChanged) {
        unawaited(_saveLocalTrash());
      }
      rescanLocalLibrary(notify: false);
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

  void rescanLocalLibrary({bool notify = true}) {
    final archivedIds = <String>{
      ..._archivedLibrary.map((e) => e.packId),
      ..._localArchivedPacks.keys,
    };
    final meta = <String, ({String title, String artist})>{};
    for (final item in _activeLibrary) {
      meta[item.packId] = (title: item.packTitle, artist: item.artist);
    }
    for (final mp in _mountedPacks) {
      meta.putIfAbsent(mp.packId, () => (title: mp.title, artist: mp.artist));
      if (mp.trailerPackId.isNotEmpty) {
        meta.putIfAbsent(
          mp.trailerPackId,
          () => (title: '${mp.title} (Preview)', artist: mp.artist),
        );
      }
    }
    for (final pk in _discoverPacks) {
      meta.putIfAbsent(pk.packId, () => (title: pk.title, artist: pk.artist));
      if (pk.trailerPackId.isNotEmpty) {
        meta.putIfAbsent(
          pk.trailerPackId,
          () => (title: '${pk.title} (Preview)', artist: pk.artist),
        );
      }
    }
    _localTracks = LocalMediaScanner.scanLibraryTracks(
      downloadsDir: _downloadsDir,
      mountedPacks: _mountedPacks,
      archivedPackIds: archivedIds,
      metaLookup: meta,
    );
    if (notify) notifyListeners();
  }

  bool hasLocalDownloadedCopy(String packId) {
    if (packId.isEmpty || _downloadsDir.isEmpty) return false;
    final dir = Directory('$_downloadsDir${Platform.pathSeparator}$packId');
    if (dir.existsSync()) {
      try {
        if (dir.listSync(recursive: true).whereType<File>().isNotEmpty) {
          return true;
        }
      } catch (_) {}
    }
    final normDl = _downloadsDir.replaceAll('\\', '/').toLowerCase();
    for (final tr in _localTracks) {
      if (tr.packId != packId) continue;
      final normPath = tr.fullPath.replaceAll('\\', '/').toLowerCase();
      if (normPath.startsWith('$normDl/') && File(tr.fullPath).existsSync()) {
        return true;
      }
    }
    return false;
  }

  Future<void> setDownloadsDir(String path) async {
    final trimmed = path.trim();
    if (trimmed.isEmpty) {
      throw const ApiException('Downloads directory path cannot be empty.');
    }
    final dir = Directory(trimmed);
    if (!dir.existsSync()) {
      dir.createSync(recursive: true);
    }
    _downloadsDir = dir.path;
    await prefs?.setString(downloadsDirKey, _downloadsDir);
    if (localNode.isConnected && api.isAuthenticated) {
      try {
        await localNode.configure(
          serverUrl: api.baseUrl,
          userId: api.currentUserId,
          userHandle: session?.displayName ?? 'KAARBIT Creator',
          downloadDir: _downloadsDir,
        );
      } catch (_) {}
    }
    rescanLocalLibrary();
  }

  Future<void> resetDownloadsDir() async {
    _downloadsDir = await LocalMediaScanner.resolveDefaultDownloadsDir();
    await prefs?.setString(downloadsDirKey, _downloadsDir);
    if (localNode.isConnected && api.isAuthenticated) {
      try {
        await localNode.configure(
          serverUrl: api.baseUrl,
          userId: api.currentUserId,
          userHandle: session?.displayName ?? 'KAARBIT Creator',
          downloadDir: _downloadsDir,
        );
      } catch (_) {}
    }
    rescanLocalLibrary();
  }

  Future<bool> openDownloadsFolder() =>
      LocalMediaScanner.openFolderInOs(_downloadsDir);

  Future<bool> deleteLibraryPack(
    String packId, {
    bool removeLocalFiles = false,
    String? packTitle,
    String? artist,
    bool? isVideo,
    bool? isCreator,
  }) async {
    if (packId.trim().isEmpty) return false;
    if (isPackMounted(packId)) {
      _errorMessage = mountedDeleteGuardTooltip;
      notifyListeners();
      return false;
    }
    _errorMessage = null;

    // 1. Capture pack metadata before mutating state so Deleted / Trash renders cleanly.
    LibraryItem? existingCloud;
    for (final item in _activeLibrary) {
      if (item.packId == packId) {
        existingCloud = item;
        break;
      }
    }
    final matchingTracks =
        _localTracks.where((t) => t.packId == packId).toList(growable: false);
    final resolvedTitle = (packTitle != null && packTitle.trim().isNotEmpty)
        ? packTitle.trim()
        : (existingCloud?.packTitle.isNotEmpty == true
            ? existingCloud!.packTitle
            : (matchingTracks.isNotEmpty && matchingTracks.first.packTitle.isNotEmpty
                ? matchingTracks.first.packTitle
                : 'Pack ${packId.length > 8 ? '${packId.substring(0, 8)}...' : packId}'));
    final resolvedArtist = (artist != null && artist.trim().isNotEmpty)
        ? artist.trim()
        : (existingCloud?.artist ??
            (matchingTracks.isNotEmpty ? matchingTracks.first.artist : ''));
    final resolvedIsVideo = isVideo ??
        existingCloud?.isVideo ??
        matchingTracks.any((t) => t.isVideo);
    final resolvedIsCreator = isCreator ??
        existingCloud?.isCreator ??
        _mountedPacks.any((m) => m.packId == packId);

    // 2. Release any open media player file handle BEFORE deleting cached files on Windows.
    final curMediaUrl = playback.currentItem?.mediaUrl ?? '';
    final packDlDirPath = _downloadsDir.isNotEmpty
        ? '$_downloadsDir${Platform.pathSeparator}$packId'
        : '';
    final playingFromPackDir = packDlDirPath.isNotEmpty &&
        curMediaUrl
            .replaceAll('\\', '/')
            .toLowerCase()
            .startsWith(packDlDirPath.replaceAll('\\', '/').toLowerCase());
    if (playback.isCurrentPack(packId) || playingFromPackDir) {
      try {
        await playback.stop();
      } catch (_) {}
    }

    // 3. Delete local cached files on disk when requested (never touching creator source folders).
    String? diskDeleteError;
    if (removeLocalFiles && _downloadsDir.isNotEmpty) {
      final dir = Directory(packDlDirPath);
      if (dir.existsSync()) {
        var deleted = false;
        for (var attempt = 0; attempt < 4; attempt++) {
          try {
            dir.deleteSync(recursive: true);
            deleted = true;
            break;
          } catch (e) {
            diskDeleteError = e.toString();
            await Future<void>.delayed(Duration(milliseconds: 80 * (attempt + 1)));
          }
        }
        if (deleted) {
          diskDeleteError = null;
        }
      }
      // Also remove any stray downloaded files under downloadsDir belonging to packId.
      final normDl = _downloadsDir.replaceAll('\\', '/').toLowerCase();
      for (final tr in matchingTracks) {
        final normPath = tr.fullPath.replaceAll('\\', '/').toLowerCase();
        if (normPath.startsWith('$normDl/')) {
          final f = File(tr.fullPath);
          if (f.existsSync()) {
            try {
              f.deleteSync();
            } catch (_) {}
          }
        }
      }
    }

    // 4. Immediately mark as trashed in local state so Active -> Deleted / Trash updates right away.
    final archivedEntry = LibraryItem(
      packId: packId,
      sellerId: existingCloud?.sellerId ?? '',
      packTitle: resolvedTitle,
      artist: resolvedArtist,
      mediaType: resolvedIsVideo ? 'MOVIE' : (existingCloud?.mediaType ?? 'MUSIC'),
      source: existingCloud?.source ?? (resolvedIsCreator ? 'creator' : 'local'),
      isCreator: resolvedIsCreator,
      isArchived: true,
      archivedAtUtc: DateTime.now().toUtc().toIso8601String(),
      createdAtUtc: existingCloud?.createdAtUtc ?? '',
      downloadCount: existingCloud?.downloadCount ?? 1,
      remainingFreeDownloads: existingCloud?.remainingFreeDownloads ?? 0,
      nextRedownloadFeeCents: existingCloud?.nextRedownloadFeeCents ?? 0,
      seederOnline: existingCloud?.seederOnline ?? false,
      seederRole: existingCloud?.seederRole ?? '',
    );
    _localArchivedPacks[packId] = archivedEntry;
    _activeLibrary =
        _activeLibrary.where((e) => e.packId != packId).toList(growable: false);
    if (_selectedLibraryPackId == packId) {
      _selectedLibraryPackId = '';
    }
    _continuePlayingPackIds.remove(packId);
    _packPlaybackProgress.remove(packId);
    await _saveLocalTrash();
    rescanLocalLibrary(notify: false);
    notifyListeners();

    // 5. Sync archive mutation to Control Plane server (gracefully tolerating local-only packs).
    if (api.isAuthenticated) {
      try {
        await api.deleteLibraryPack(packId);
        await refreshLibrary(silent: true);
        await refreshDiscover(silent: true);
      } on ApiException catch (e) {
        final msg = e.message.toLowerCase();
        final isLocalOnlyNotFound = e.statusCode == 404 ||
            msg.contains('not in user') ||
            msg.contains('not found');
        if (!isLocalOnlyNotFound) {
          _errorMessage = e.toString();
          notifyListeners();
        }
      } catch (_) {
        // Offline / transient network error: local trash already persisted.
      }
    }

    if (diskDeleteError != null) {
      _errorMessage = 'Moved to Trash, but could not delete some cached files: $diskDeleteError';
      notifyListeners();
    }
    return true;
  }

  Future<bool> restoreLibraryPack(String packId) async {
    if (packId.trim().isEmpty) return false;
    _errorMessage = null;

    final restoredLocal = _localArchivedPacks.remove(packId);
    await _saveLocalTrash();

    if (restoredLocal != null &&
        !_activeLibrary.any((e) => e.packId == packId) &&
        restoredLocal.source != 'local') {
      _activeLibrary = <LibraryItem>[
        LibraryItem(
          packId: restoredLocal.packId,
          sellerId: restoredLocal.sellerId,
          packTitle: restoredLocal.packTitle,
          artist: restoredLocal.artist,
          mediaType: restoredLocal.mediaType,
          source: restoredLocal.source,
          isCreator: restoredLocal.isCreator,
          isArchived: false,
          createdAtUtc: restoredLocal.createdAtUtc,
          downloadCount: restoredLocal.downloadCount,
          remainingFreeDownloads: restoredLocal.remainingFreeDownloads,
          nextRedownloadFeeCents: restoredLocal.nextRedownloadFeeCents,
          seederOnline: restoredLocal.seederOnline,
          seederRole: restoredLocal.seederRole,
        ),
        ..._activeLibrary,
      ];
    }
    _archivedLibrary =
        _archivedLibrary.where((e) => e.packId != packId).toList(growable: false);
    rescanLocalLibrary(notify: false);
    notifyListeners();

    if (api.isAuthenticated) {
      try {
        await api.restoreLibraryPack(packId);
        await refreshLibrary(silent: true);
        await refreshDiscover(silent: true);
      } on ApiException catch (e) {
        final msg = e.message.toLowerCase();
        final isLocalOnlyNotFound = e.statusCode == 404 ||
            msg.contains('not in user') ||
            msg.contains('not found');
        if (!isLocalOnlyNotFound) {
          _errorMessage = e.toString();
          notifyListeners();
        }
      } catch (_) {}
    }
    return true;
  }

  Future<BuyPackResult> buyPack(PackItem pack) async {
    final res = await api.buyPack(
      sellerId: pack.sellerId,
      packId: pack.packId,
      amountCents: pack.priceCents,
      packTitle: pack.title,
    );
    if (localNode.isConnected) {
      try {
        await startPackDownload(
          packId: pack.packId,
          receiptToken: res.receiptToken.rawJson,
          packTitle: pack.title,
        );
      } catch (_) {}
    }
    await Future.wait<void>(<Future<void>>[
      refreshAccount(silent: true),
      refreshLibrary(silent: true),
      refreshSalesAndInvoices(silent: true),
      refreshDiscover(silent: true),
    ]);
    return res;
  }

  Future<RedownloadPackResult> redownloadPack(
    String packId, {
    String packTitle = '',
  }) async {
    final res = await api.redownloadPack(packId: packId);
    if (localNode.isConnected) {
      await startPackDownload(
        packId: packId,
        receiptToken: res.receiptToken.rawJson,
        packTitle: packTitle,
      );
    }
    await Future.wait<void>(<Future<void>>[
      refreshAccount(silent: true),
      refreshLibrary(silent: true),
      refreshSalesAndInvoices(silent: true),
    ]);
    return res;
  }

  Future<void> downloadOwnedPack(
    String packId, {
    String packTitle = '',
  }) async {
    if (!localNode.isConnected) {
      throw const ApiException(
        'Direct pack download requires the Desktop kaarbit-node daemon.',
      );
    }
    await redownloadPack(packId, packTitle: packTitle);
  }

  /// Restores a deleted/archived owned pack back to Active in My Library and
  /// re-downloads its files either from KAARBIT's hosted Spotlight endpoint
  /// (when `KAARBIT_HOSTED`, even if the creator is offline) or direct from
  /// the creator's online node with live progress (`%` + `MB/s`).
  Future<bool> restoreAndRedownloadPack({
    required String packId,
    String packTitle = '',
    String artist = '',
    bool isVideo = false,
    String sellerId = '',
    String storeId = '',
    bool fallbackSeederOnline = false,
    String? servingMode,
    int trackIndex = 0,
  }) async {
    if (packId.trim().isEmpty) return false;
    final hosted = isPackKaarbitHosted(packId, servingMode: servingMode);
    final online = isPackCreatorOnline(
      packId,
      sellerId: sellerId,
      storeId: storeId,
      fallbackSeederOnline: fallbackSeederOnline,
    );
    if (!hosted && !online) {
      _errorMessage = 'Creator Offline';
      notifyListeners();
      return false;
    }

    _errorMessage = null;
    final wasArchived = isPackArchivedInLibrary(packId);
    if (wasArchived) {
      await restoreLibraryPack(packId);
    }

    // Ensure the restored pack is represented in activeLibrary immediately.
    if (!_activeLibrary.any(
      (e) => e.packId.trim().toLowerCase() == packId.trim().toLowerCase(),
    )) {
      _activeLibrary = <LibraryItem>[
        LibraryItem(
          packId: packId,
          sellerId: sellerId,
          packTitle: packTitle,
          artist: artist,
          mediaType: isVideo ? 'MOVIE' : 'MUSIC',
          source: 'purchase',
          isCreator: false,
          isArchived: false,
          seederOnline: online || hosted,
        ),
        ..._activeLibrary,
      ];
      notifyListeners();
    }

    final resolvedTitle = packTitle.isNotEmpty ? packTitle : packId;
    if (hosted) {
      final sw = Stopwatch()..start();
      _pullPackTitles[packId] = resolvedTitle;
      _applyPullProgress(
        PullProgress(
          jobId: DateTime.now().millisecondsSinceEpoch,
          active: true,
          packId: packId,
          packTitle: resolvedTitle,
          chunksDone: 0,
          chunksTotal: 1,
          downloadedBytes: 0,
          totalBytes: 0,
          percent: 0.0,
          speedKbps: 0.0,
          speedMbps: 0.0,
          statusMessage: 'Downloading from KAARBIT Spotlight...',
        ),
      );
      try {
        final dl = await api.fetchHostedSpotlightPack(
          packId: packId,
          trackIndex: trackIndex,
          onProgress: (received, total) {
            final elapsedSec = sw.elapsedMilliseconds / 1000.0;
            final kbps =
                elapsedSec > 0.001 ? (received / 1024.0) / elapsedSec : 0.0;
            final pct = total > 0 ? ((received * 100.0) / total).clamp(0.0, 100.0) : 0.0;
            _applyPullProgress(
              PullProgress(
                jobId: _pullProgress.jobId,
                active: true,
                packId: packId,
                packTitle: resolvedTitle,
                chunksDone: total > 0 && received >= total ? 1 : 0,
                chunksTotal: 1,
                downloadedBytes: received,
                totalBytes: total,
                percent: pct,
                speedKbps: kbps,
                speedMbps: kbps / 1024.0,
                statusMessage: 'Downloading from KAARBIT Spotlight...',
              ),
            );
          },
        );
        sw.stop();
        String savedPath = '';
        if (_downloadsDir.isNotEmpty) {
          final targetDir = Directory(
            '$_downloadsDir${Platform.pathSeparator}$packId',
          );
          if (!targetDir.existsSync()) {
            targetDir.createSync(recursive: true);
          }
          final safeBase = resolvedTitle
              .replaceAll(RegExp(r'[^a-zA-Z0-9_\-\s]'), '_')
              .trim();
          final fileStem = safeBase.isEmpty ? 'track' : safeBase;
          final ct = dl.contentType.toLowerCase();
          if (ct.contains('json')) {
            final manifestFile = File(
              '${targetDir.path}${Platform.pathSeparator}spotlight_hosted_manifest.json',
            );
            manifestFile.writeAsBytesSync(dl.bytes);
            final ext = isVideo ? 'mp4' : 'wav';
            final mediaFile = File(
              '${targetDir.path}${Platform.pathSeparator}$fileStem.$ext',
            );
            if (!mediaFile.existsSync()) {
              mediaFile.writeAsBytesSync(
                isVideo ? dl.bytes : _buildSilentWavStub(),
              );
            }
            savedPath = mediaFile.path;
          } else {
            final ext = ct.contains('mp4') || isVideo
                ? 'mp4'
                : (ct.contains('mpeg') || ct.contains('mp3') ? 'mp3' : 'wav');
            final mediaFile = File(
              '${targetDir.path}${Platform.pathSeparator}$fileStem.$ext',
            );
            mediaFile.writeAsBytesSync(dl.bytes);
            savedPath = mediaFile.path;
          }
        }
        final elapsedSec = sw.elapsedMilliseconds / 1000.0;
        final finalKbps =
            elapsedSec > 0.001 ? (dl.bytes.length / 1024.0) / elapsedSec : 0.0;
        _applyPullProgress(
          PullProgress(
            jobId: _pullProgress.jobId,
            active: false,
            packId: packId,
            packTitle: resolvedTitle,
            chunksDone: 1,
            chunksTotal: 1,
            downloadedBytes: dl.bytes.length,
            totalBytes: dl.bytes.length,
            percent: 100.0,
            speedKbps: finalKbps,
            speedMbps: finalKbps / 1024.0,
            statusMessage: 'Downloaded from KAARBIT Spotlight',
            finalPath: savedPath,
            succeeded: true,
            failed: false,
          ),
        );
        rescanLocalLibrary(notify: false);
        notifyListeners();
        if (api.isAuthenticated) {
          unawaited(refreshLibrary(silent: true));
          unawaited(refreshDiscover(silent: true));
        }
        return true;
      } catch (e) {
        _errorMessage = e.toString();
        _applyPullProgress(
          PullProgress(
            jobId: _pullProgress.jobId,
            active: false,
            packId: packId,
            packTitle: resolvedTitle,
            statusMessage: e.toString(),
            succeeded: false,
            failed: true,
          ),
        );
        return false;
      }
    }

    // Direct pull from creator's online node.
    try {
      if (api.isAuthenticated) {
        await redownloadPack(packId, packTitle: resolvedTitle);
      } else if (localNode.isConnected) {
        await startPackDownload(
          packId: packId,
          mode: 'redownload',
          packTitle: resolvedTitle,
        );
      }
      rescanLocalLibrary(notify: false);
      notifyListeners();
      return true;
    } catch (e) {
      _errorMessage = e.toString();
      notifyListeners();
      return false;
    }
  }

  static List<int> _buildSilentWavStub() {
    const sampleRate = 22050;
    const channels = 1;
    const dataBytes = 4410;
    final bytes = Uint8List(44 + dataBytes);
    final bd = ByteData.sublistView(bytes);
    bytes.setRange(0, 4, 'RIFF'.codeUnits);
    bd.setUint32(4, 36 + dataBytes, Endian.little);
    bytes.setRange(8, 12, 'WAVE'.codeUnits);
    bytes.setRange(12, 16, 'fmt '.codeUnits);
    bd.setUint32(16, 16, Endian.little);
    bd.setUint16(20, 1, Endian.little);
    bd.setUint16(22, channels, Endian.little);
    bd.setUint32(24, sampleRate, Endian.little);
    bd.setUint32(28, sampleRate * channels * 2, Endian.little);
    bd.setUint16(32, channels * 2, Endian.little);
    bd.setUint16(34, 16, Endian.little);
    bytes.setRange(36, 40, 'data'.codeUnits);
    bd.setUint32(40, dataBytes, Endian.little);
    return bytes;
  }

  Future<void> startPackDownload({
    required String packId,
    Map<String, dynamic>? receiptToken,
    String mode = 'receipt',
    String sellerId = '',
    int amountCents = 0,
    String packTitle = '',
  }) async {
    if (packTitle.isNotEmpty) {
      _pullPackTitles[packId] = packTitle;
    }
    final initial = await localNode.startDownload(
      packId: packId,
      mode: mode,
      receiptToken: receiptToken,
      sellerId: sellerId,
      amountCents: amountCents,
      packTitle: packTitle,
      downloadDir: _downloadsDir,
    );
    _applyPullProgress(initial);
    unawaited(_attachNodeEventsAndPoll());
  }

  Future<void> refreshNodeStatus() async {
    if (!localNode.isConnected) return;
    try {
      final st = await localNode.fetchStatus();
      _nodeStatus = st;
      _applyPullProgress(st.pullProgress);
    } catch (_) {}
  }

  void clearPullProgress() {
    if (_pullProgress.active) return;
    final previous = _pullProgress;
    if (previous.dismissKey.isNotEmpty) {
      _dismissedDownloadKeys.add(previous.dismissKey);
    }
    _pullProgress = const PullProgress();
    notifyListeners();
    if (localNode.isConnected) {
      unawaited(
        localNode
            .dismissDownload(
              jobId: previous.jobId > 0 ? '${previous.jobId}' : '',
              packId: previous.packId,
            )
            .catchError((_) {}),
      );
    }
  }

  void _applyPullProgress(PullProgress next) {
    final key = next.dismissKey;
    if (next.active && key.isNotEmpty) {
      _dismissedDownloadKeys.remove(key);
    }
    if (!next.active && key.isNotEmpty && _dismissedDownloadKeys.contains(key)) {
      if (_pullProgress.packId.isNotEmpty || _pullProgress.active) {
        _pullProgress = const PullProgress();
        notifyListeners();
      }
      return;
    }
    final resolvedTitle = next.packTitle.isNotEmpty
        ? next.packTitle
        : (_pullPackTitles[next.packId] ?? _pullProgress.packTitle);
    _pullProgress = next.copyWith(packTitle: resolvedTitle);
    notifyListeners();
  }

  Future<void> _ensureNodeEventsSocket() async {
    if (_nodeEventsSocket != null || !localNode.isConnected) return;
    final sock = await localNode.connectEventsSocket();
    if (sock == null) return;
    _nodeEventsSocket = sock;
    _nodeEventsSub = sock.listen(
      (raw) {
        if (raw is! String || raw.isEmpty) return;
        try {
          final decoded = jsonDecode(raw) as Map<String, dynamic>;
          final evType = (decoded['type'] as String?) ?? '';
          final evStatus = (decoded['status'] as String?) ?? '';
          final evError = (decoded['error'] as String?) ?? '';
          if (evType == 'session_invalidated' ||
              (evType == 'error' &&
                  (evStatus == 'session_invalidated' ||
                      evError == 'session_invalidated'))) {
            _onSessionInvalidatedCallback(
              (decoded['reason'] as String?) ?? 'user_not_found',
            );
            return;
          }
          if (evType == 'store_updated' ||
              evType == 'pack_mounted' ||
              evType == 'pack_updated' ||
              evType == 'pack_unmounted') {
            refreshDiscover(silent: true);
            refreshLiveStores(silent: true);
            refreshSeries(silent: true);
            if (_activeStorefrontId.isNotEmpty) {
              fetchStorefront(_activeStorefrontId);
            }
            return;
          }
          final rawPull = decoded['pull_progress'];
          if (rawPull is Map<String, dynamic>) {
            final next = PullProgress.fromJson(rawPull);
            final wasActive = _pullProgress.active;
            _applyPullProgress(next);
            if (wasActive && next.succeeded && !next.active) {
              _onPullSucceeded(next);
            }
          }
        } catch (_) {}
      },
      onDone: () {
        _nodeEventsSocket = null;
        _scheduleNodeEventsReconnect();
      },
      onError: (_) {
        _nodeEventsSocket = null;
        _scheduleNodeEventsReconnect();
      },
    );
  }

  void _scheduleNodeEventsReconnect() {
    if (_disposed || !localNode.isConnected) return;
    _nodeEventsReconnectTimer?.cancel();
    _nodeEventsReconnectTimer = Timer(const Duration(seconds: 2), () {
      if (!_disposed && localNode.isConnected && _nodeEventsSocket == null) {
        unawaited(_ensureNodeEventsSocket());
      }
    });
  }

  Future<void> _attachNodeEventsAndPoll() async {
    await _ensureNodeEventsSocket();

    _pullPollTimer?.cancel();
    _pullPollTimer = Timer.periodic(const Duration(milliseconds: 250), (t) async {
      if (!localNode.isConnected) {
        t.cancel();
        return;
      }
      try {
        final st = await localNode.fetchStatus();
        _nodeStatus = st;
        final wasActive = _pullProgress.active;
        _applyPullProgress(st.pullProgress);
        if (!st.pullProgress.active) {
          t.cancel();
          _pullPollTimer = null;
          if (wasActive && st.pullProgress.succeeded) {
            _onPullSucceeded(st.pullProgress);
          }
        }
      } catch (_) {}
    });
  }

  void _onPullSucceeded(PullProgress completed) {
    final key = completed.dismissKey;
    if (key.isNotEmpty && _handledCompletedPullKey == key) {
      return;
    }
    if (key.isNotEmpty) {
      _handledCompletedPullKey = key;
    }

    rescanLocalLibrary();
    rescanRelayCache();
    refreshLibrary(silent: true);
    refreshAccount(silent: true);
    refreshSalesAndInvoices(silent: true);

    final pending = _pendingAutoPlay;
    if (pending != null && pending.packId == completed.packId) {
      _pendingAutoPlay = null;
      final matching = _localTracks
          .where((t) => t.packId == completed.packId)
          .toList(growable: false);
      String? mediaPath;
      var isVideo = pending.isVideo;
      if (matching.isNotEmpty) {
        mediaPath = matching.first.fullPath;
        isVideo = matching.first.isVideo;
      } else if (_downloadsDir.isNotEmpty) {
        final dir = Directory(
          '$_downloadsDir${Platform.pathSeparator}${completed.packId}',
        );
        if (dir.existsSync()) {
          for (final ent in dir.listSync(recursive: true).whereType<File>()) {
            final lower = ent.path.toLowerCase();
            if (lower.endsWith('.wav') ||
                lower.endsWith('.mp3') ||
                lower.endsWith('.flac') ||
                lower.endsWith('.ogg') ||
                lower.endsWith('.aac') ||
                lower.endsWith('.m4a') ||
                lower.endsWith('.mp4') ||
                lower.endsWith('.mkv') ||
                lower.endsWith('.webm') ||
                lower.endsWith('.mov')) {
              mediaPath = ent.path;
              isVideo = lower.endsWith('.mp4') ||
                  lower.endsWith('.mkv') ||
                  lower.endsWith('.webm') ||
                  lower.endsWith('.mov');
              break;
            }
          }
        }
      }
      if (mediaPath != null && mediaPath.isNotEmpty) {
        unawaited(
          playback.playItem(
            PlaybackItem(
              packId: pending.packId,
              sourcePackId: pending.sourcePackId,
              title: pending.title,
              artist: pending.artist,
              subtitle: pending.subtitle,
              mediaUrl: mediaPath,
              isVideo: isVideo,
              isPreview: pending.isPreview,
              coverArtB64: pending.coverArtB64,
            ),
          ),
        );
      }
    }
  }

  Future<RatingResult> submitRating({
    required String receiptId,
    required int stars,
    required String comment,
  }) async {
    final res = await api.submitRating(
      receiptId: receiptId,
      stars: stars,
      comment: comment,
    );
    await refreshDiscover(silent: true);
    return res;
  }

  Future<String> submitAbuseReport({
    required String targetUserId,
    required String packId,
    required String receiptId,
    required String category,
    required String details,
  }) async {
    final id = await api.submitAbuseReport(
      targetUserId: targetUserId,
      packId: packId,
      receiptId: receiptId,
      category: category,
      details: details,
    );
    return id;
  }

  Future<void> refreshSalesAndInvoices({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    if (!silent) {
      _isBusy = true;
      _errorMessage = null;
      notifyListeners();
    }
    try {
      final results = await Future.wait<dynamic>(<Future<dynamic>>[
        api.fetchSellerSales(),
        api.fetchBuyerInvoices(),
      ]);
      _sellerSales = results[0] as SellerSalesData;
      _buyerInvoices = results[1] as BuyerInvoicesData;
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

  String buildLedgerCsv() {
    String esc(String s) {
      if (!s.contains(',') && !s.contains('"') && !s.contains('\n')) return s;
      return '"${s.replaceAll('"', '""')}"';
    }

    final buf = StringBuffer()
      ..writeln(
        'ledger_section,event_type,created_at_utc,receipt_id,pack_id,pack_title,'
        'counterparty_id,gross_or_paid_cents,seller_payable_cents,platform_fee_cents,'
        'download_count,remaining_free_downloads',
      );
    for (final s in _sellerSales.sales) {
      buf.writeln(
        'SELLER_SALE,${esc(s.eventType)},${esc(s.createdAtUtc)},${esc(s.receiptId)},'
        '${esc(s.packId)},${esc(s.packTitle)},${esc(s.buyerId)},${s.grossAmountCents},'
        '${s.sellerPayableCents},${s.platformFeeCents},${s.downloadCount},0',
      );
    }
    for (final inv in _buyerInvoices.invoices) {
      buf.writeln(
        'BUYER_INVOICE,${esc(inv.eventType)},${esc(inv.createdAtUtc)},${esc(inv.receiptId)},'
        '${esc(inv.packId)},${esc(inv.packTitle)},${esc(inv.sellerId)},${inv.amountCents},'
        '0,0,${inv.downloadCount},${inv.remainingFreeDownloads}',
      );
    }
    return buf.toString();
  }

  Future<void> exportLedgerCsv(String outputPath) async {
    final file = File(outputPath);
    await file.writeAsString(buildLedgerCsv());
  }

  void rescanRelayCache() {
    final scan = LocalMediaScanner.scanRelayCache(_relayCacheDir);
    _relayStats = _relayStats.copyWith(
      cachedBlobs: scan.cachedBlobs,
      cachedBytes: scan.cachedBytes,
      cachedPackIds: scan.cachedPackIds,
    );
    notifyListeners();
  }

  Future<void> configureRelay({
    required bool enabled,
    required int maxUploadKbps,
    required int maxCacheGb,
  }) async {
    final scan = LocalMediaScanner.scanRelayCache(_relayCacheDir);
    if (localNode.isConnected) {
      _nodeStatus = await localNode.toggleRelay(
        enabled: enabled,
        maxUploadKbps: maxUploadKbps,
        maxCacheGb: maxCacheGb,
      );
      _relayStats = _relayStats.copyWith(
        enabled: _nodeStatus.relayEnabled,
        maxUploadKbps: _nodeStatus.relayMaxUploadKbps,
        maxCacheGb: _nodeStatus.relayMaxCacheGb,
        cachedBlobs: _nodeStatus.relayCachedBlobs > 0
            ? _nodeStatus.relayCachedBlobs
            : scan.cachedBlobs,
        cachedBytes: _nodeStatus.relayCachedBytes > 0
            ? _nodeStatus.relayCachedBytes
            : scan.cachedBytes,
        cachedPackIds: scan.cachedPackIds,
      );
    } else {
      final uid = api.currentUserId;
      if (uid.isNotEmpty) {
        await presence.configureRelay(
          enabled: enabled,
          wsUrl: PresenceClient.deriveWsUrl(api.baseUrl),
          userId: uid,
          cachedPackIds: scan.cachedPackIds,
        );
      }
      _relayStats = _relayStats.copyWith(
        enabled: enabled,
        maxUploadKbps: maxUploadKbps,
        maxCacheGb: maxCacheGb,
        cachedBlobs: scan.cachedBlobs,
        cachedBytes: scan.cachedBytes,
        cachedPackIds: scan.cachedPackIds,
      );
    }
    await prefs?.setBool(relayEnabledKey, enabled);
    await prefs?.setInt(relayMaxKbpsKey, maxUploadKbps);
    await prefs?.setInt(relayMaxCacheGbKey, maxCacheGb);
    notifyListeners();
  }

  Future<WatermarkCheckResult> verifyWatermark(String wavPath) async {
    WatermarkCheckResult result;
    if (localNode.isConnected) {
      result = await localNode.verifyWatermark(wavPath);
      _lastWatermarkSource = 'C++ Native Node';
    } else {
      result = await WatermarkVerifier.verifyFile(wavPath);
      _lastWatermarkSource = 'Local Verifier';
    }
    _lastWatermarkResult = result;
    notifyListeners();
    return result;
  }

  Future<int> simulateDevTopup({
    required String webhookSecret,
    int amountCents = 2000,
  }) async {
    _devPaddleSecret = webhookSecret;
    await prefs?.setString(devPaddleSecretKey, webhookSecret);
    final newBalance = await api.simulatePaddleTopup(
      webhookSecret: webhookSecret,
      amountCents: amountCents,
    );
    await refreshAccount(silent: false);
    return newBalance;
  }

  Future<void> updateProfile({
    String? displayName,
    String? email,
  }) async {
    await api.updateProfile(displayName: displayName, email: email);
    notifyListeners();
  }

  Future<void> refreshNotifications({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    try {
      final res = await api.fetchNotifications();
      _notifications = res.notifications;
      _unreadNotifications = res.unreadCount;
      if (!silent) notifyListeners();
    } catch (_) {}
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
    } catch (_) {}
  }

  Future<void> refreshAccount({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    try {
      _walletBalance = await api.fetchWalletBalance();
      if (!silent) notifyListeners();
    } catch (_) {}
  }

  Future<void> playLocalTracks(
    List<LocalMediaTrack> tracks, {
    int startIndex = 0,
  }) async {
    if (tracks.isEmpty) return;
    final items = tracks.map((t) {
      final cover = _lookupCoverB64(t.packId);
      return PlaybackItem(
        packId: t.packId,
        sourcePackId: t.packId,
        title: t.displayName,
        artist: t.artist.isNotEmpty ? t.artist : t.packTitle,
        subtitle: t.packTitle,
        mediaUrl: t.fullPath,
        isVideo: t.isVideo,
        isPreview: false,
        coverArtB64: cover,
      );
    }).toList(growable: false);
    await playback.playQueue(items, startIndex: startIndex);
  }

  bool isPreviewDownloadingFor(PackItem pack) {
    if (!_pullProgress.active) return false;
    final trailerId = pack.trailerPackId.isNotEmpty
        ? pack.trailerPackId
        : (pack.isTrailer ? pack.packId : '');
    return trailerId.isNotEmpty && _pullProgress.packId == trailerId;
  }

  bool isFullPackDownloadingFor(String packId) {
    if (!_pullProgress.active || packId.isEmpty) return false;
    return _pullProgress.packId == packId;
  }

  PullProgress? activeDownloadForPack(
    String packId, {
    String trailerPackId = '',
  }) {
    if (!_pullProgress.active) return null;
    if (packId.isNotEmpty && _pullProgress.packId == packId) {
      return _pullProgress;
    }
    if (trailerPackId.isNotEmpty && _pullProgress.packId == trailerPackId) {
      return _pullProgress;
    }
    return null;
  }

  @visibleForTesting
  void debugSetPullProgress(PullProgress next) {
    _applyPullProgress(next);
  }

  Future<void> playPack(PackItem pack, {required bool preview}) async {
    final matchingLocal =
        _localTracks.where((t) => t.packId == pack.packId).toList(growable: false);
    if (!preview && matchingLocal.isNotEmpty) {
      await playLocalTracks(matchingLocal, startIndex: 0);
      return;
    }

    if (preview) {
      final trailerId = pack.trailerPackId.isNotEmpty
          ? pack.trailerPackId
          : (pack.isTrailer ? pack.packId : '');
      final cover = pack.coverArtB64.isNotEmpty
          ? pack.coverArtB64
          : _lookupCoverB64(pack.packId);

      final subtitle = pack.seriesTitle.isNotEmpty
          ? '${pack.seriesTitle} • Ep ${pack.episodeNumber > 0 ? pack.episodeNumber : 1}'
          : pack.artist;

      // 1) Creator's own mounted pack: play trailer file or selected preview track directly.
      for (final mp in _mountedPacks) {
        if (mp.packId == pack.packId) {
          if (mp.trailerFilePath.isNotEmpty &&
              File(mp.trailerFilePath).existsSync()) {
            await playback.playItem(
              PlaybackItem(
                packId: trailerId.isNotEmpty ? trailerId : pack.packId,
                sourcePackId: pack.packId,
                title: '${pack.title} (Preview)',
                artist: pack.artist,
                subtitle: subtitle,
                mediaUrl: mp.trailerFilePath,
                isVideo: mp.isMovie,
                isPreview: true,
                coverArtB64: cover,
              ),
            );
            return;
          }
          if (mp.mediaFiles.isNotEmpty) {
            final wantedRel = pack.previewTrackRelPath.isNotEmpty
                ? pack.previewTrackRelPath
                : mp.previewTrackRelPath;
            final chosen = mp.mediaFiles.firstWhere(
              (f) => f.relativePath == wantedRel,
              orElse: () => mp.mediaFiles.first,
            );
            final full = mp.resolveTrackFullPath(chosen);
            if (File(full).existsSync()) {
              await playback.playItem(
                PlaybackItem(
                  packId: pack.packId,
                  sourcePackId: pack.packId,
                  title: '${pack.title} (Preview)',
                  artist: pack.artist,
                  subtitle: subtitle,
                  mediaUrl: full,
                  isVideo: mp.isMovie,
                  isPreview: true,
                  coverArtB64: cover,
                ),
              );
              return;
            }
          }
        }
      }

      if (trailerId.isEmpty) {
        playback.reportError('No preview trailer attached to this pack.');
        return;
      }

      // 2) Already cached preview in local downloads?
      rescanLocalLibrary(notify: false);
      final cachedPreview = _localTracks
          .where((t) => t.packId == trailerId)
          .toList(growable: false);
      if (cachedPreview.isNotEmpty) {
        await playback.playItem(
          PlaybackItem(
            packId: trailerId,
            sourcePackId: pack.packId,
            title: '${pack.title} (Preview)',
            artist: pack.artist,
            subtitle: subtitle,
            mediaUrl: cachedPreview.first.fullPath,
            isVideo: cachedPreview.first.isVideo,
            isPreview: true,
            coverArtB64: cover,
          ),
        );
        return;
      }

      // 3) Pull direct preview chunk from seller's live node and auto-play on completion.
      if (api.isAuthenticated && pack.sellerId.isNotEmpty) {
        try {
          final pull = await api.pullTrailer(
            sellerId: pack.sellerId,
            trailerPackId: trailerId,
            packTitle: pack.title,
          );
          if (localNode.isConnected) {
            _pendingAutoPlay = _PendingAutoPlay(
              packId: trailerId,
              sourcePackId: pack.packId,
              title: '${pack.title} (Preview)',
              artist: pack.artist,
              subtitle: subtitle,
              coverArtB64: cover,
              isPreview: true,
              isVideo: pack.isVideo,
            );
            await startPackDownload(
              packId: trailerId,
              receiptToken: pull.receiptToken.rawJson,
              packTitle: '${pack.title} (Preview)',
            );
            if (_pullProgress.packId == trailerId &&
                !_pullProgress.active &&
                _pullProgress.succeeded) {
              _onPullSucceeded(_pullProgress);
            }
            return;
          }
          playback.reportError(
            'Trailer receipt ${pull.receiptToken.receiptId} issued; direct download requires an active local node.',
          );
          return;
        } catch (e) {
          playback.reportError(e.toString());
          return;
        }
      }
    }
    playback.reportError(
      'Direct media streaming is delivered straight from online creators when not cached locally.',
    );
  }

  Future<void> playLibraryItem(LibraryItem item) async {
    final matchingLocal =
        _localTracks.where((t) => t.packId == item.packId).toList(growable: false);
    if (matchingLocal.isNotEmpty) {
      await playLocalTracks(matchingLocal, startIndex: 0);
      return;
    }
    if (localNode.isConnected) {
      try {
        await downloadOwnedPack(item.packId, packTitle: item.packTitle);
      } catch (e) {
        playback.reportError(e.toString());
      }
      return;
    }
    playback.reportError(
      'Owned pack is not cached locally yet (seeder ${item.seederOnline ? 'online' : 'offline'}).',
    );
  }

  String _lookupCoverB64(String packId) {
    for (final mp in _mountedPacks) {
      if ((mp.packId == packId ||
              (mp.trailerPackId.isNotEmpty && mp.trailerPackId == packId)) &&
          mp.coverArtB64.isNotEmpty) {
        return mp.coverArtB64;
      }
    }
    for (final pk in _discoverPacks) {
      if ((pk.packId == packId ||
              (pk.trailerPackId.isNotEmpty && pk.trailerPackId == packId)) &&
          pk.coverArtB64.isNotEmpty) {
        return pk.coverArtB64;
      }
    }
    return '';
  }

  Future<String> _encodeImageBase64(String filePath) async {
    final file = File(filePath);
    if (!file.existsSync()) {
      throw ApiException('Image file not found: $filePath');
    }
    final bytes = file.readAsBytesSync();
    if (bytes.length > 96 * 1024) {
      throw const ApiException(
        'Image exceeds 96 KiB (128 KiB base64) Control Plane limit. Choose a smaller cover image.',
      );
    }
    return base64Encode(bytes);
  }

  List<String> _cleanTags(List<String> raw) {
    final out = <String>[];
    final seen = <String>{};
    for (final t in raw) {
      final trimmed = t.trim();
      if (trimmed.isEmpty || trimmed.length > 32) continue;
      if (seen.add(trimmed.toLowerCase())) {
        out.add(trimmed);
      }
    }
    return out;
  }

  Future<void> handleSessionInvalidated({String reason = 'user_not_found'}) async {
    if (_disposed || _handlingSessionInvalidation) return;
    _handlingSessionInvalidation = true;
    try {
      await playback.stop();
      await presence.disconnect(sendStoreClose: false);
      _pullPollTimer?.cancel();
      _pullPollTimer = null;
      _nodeEventsReconnectTimer?.cancel();
      _nodeEventsReconnectTimer = null;
      await _nodeEventsSub?.cancel();
      _nodeEventsSub = null;
      try {
        await _nodeEventsSocket?.close();
      } catch (_) {}
      _nodeEventsSocket = null;
      await localNode.resetIdentity();
      await api.signOut();
      await prefs?.remove(mountedPacksKey);
      await prefs?.remove(storeIconB64Key);

      _isStoreOpen = false;
      _storeIconB64 = '';
      _mountedPacks = <MountedPack>[];
      _lastPublishedPackId = '';
      _discoverPacks = const <PackItem>[];
      _onlineStores = const <OnlineStoreEntry>[];
      _liveStores = const <OnlineStoreEntry>[];
      _activeLibrary = const <LibraryItem>[];
      _archivedLibrary = const <LibraryItem>[];
      _localArchivedPacks.clear();
      await prefs?.remove(localTrashKey);
      _localTracks = const <LocalMediaTrack>[];
      _notifications = const <DropNotification>[];
      _unreadNotifications = 0;
      _rawNotices = const <NetworkNotice>[];
      _walletBalance = null;
      _sellerSales = const SellerSalesData();
      _buyerInvoices = const BuyerInvoicesData();
      _inspectedPack = null;
      _inspectedSeries = null;
      _nodeStatus = const NodeStatus();
      _pullProgress = const PullProgress();
      _errorMessage = null;
      _statusMessage = null;
      _sessionResetNotice = 'Session reset — please sign in again.';
      try {
        PaintingBinding.instance.imageCache.clear();
        PaintingBinding.instance.imageCache.clearLiveImages();
      } catch (_) {}
      notifyListeners();
    } finally {
      _handlingSessionInvalidation = false;
    }
  }

  Future<void> signOut() async {
    await playback.stop();
    await presence.disconnect(sendStoreClose: true);
    await api.signOut();
    _isStoreOpen = false;
    _activeLibrary = const <LibraryItem>[];
    _archivedLibrary = const <LibraryItem>[];
    _localArchivedPacks.clear();
    _localTracks = const <LocalMediaTrack>[];
    _notifications = const <DropNotification>[];
    _unreadNotifications = 0;
    _rawNotices = const <NetworkNotice>[];
    _walletBalance = null;
    _sellerSales = const SellerSalesData();
    _buyerInvoices = const BuyerInvoicesData();
    _inspectedPack = null;
    _inspectedSeries = null;
    notifyListeners();
  }

  void _onPresenceEvent(Map<String, dynamic> ev) {
    final type = ev['type'] as String? ?? '';
    final status = ev['status'] as String? ?? '';
    final error = ev['error'] as String? ?? '';
    if (type == 'session_invalidated' ||
        (type == 'error' &&
            (status == 'session_invalidated' ||
                error == 'session_invalidated'))) {
      _onSessionInvalidatedCallback(
        (ev['reason'] as String?) ?? 'user_not_found',
      );
      return;
    }
    if (type == 'store_updated' ||
        type == 'pack_mounted' ||
        type == 'pack_updated' ||
        type == 'pack_unmounted') {
      refreshDiscover(silent: true);
      refreshLiveStores(silent: true);
      refreshSeries(silent: true);
      if (_activeStorefrontId.isNotEmpty) {
        fetchStorefront(_activeStorefrontId);
      }
    } else if (type == 'purchase_confirmed' ||
        type == 'download_completed' ||
        type == 'wallet_credited') {
      refreshAccount(silent: true);
      refreshSalesAndInvoices(silent: true);
      refreshLibrary(silent: true);
    } else if (type == 'admin_message') {
      refreshNotices(silent: true);
    } else if (type == 'milestone_unlocked') {
      final m = CreatorMilestone.fromJson(ev);
      if (m.id.isNotEmpty &&
          !_uncelebratedMilestones.any((existing) => existing.id == m.id)) {
        _uncelebratedMilestones.add(m);
        notifyListeners();
      }
    } else if (type == 'spotlight_updated') {
      refreshSpotlight(silent: true);
    } else if (type == 'payout_updated') {
      refreshPayoutsDashboard(silent: true);
      refreshAccount(silent: true);
    }
  }

  void _onNoticesChanged() {
    notifyListeners();
  }

  void _onPlaybackChanged() {
    final cur = playback.currentItem;
    if (cur == null || cur.packId.isEmpty) return;
    _continuePlayingPackIds.remove(cur.packId);
    _continuePlayingPackIds.insert(0, cur.packId);
    final totalMs = playback.effectiveDuration.inMilliseconds;
    if (totalMs > 0) {
      _packPlaybackProgress[cur.packId] =
          (playback.position.inMilliseconds / totalMs).clamp(0.05, 1.0);
    } else {
      _packPlaybackProgress.putIfAbsent(cur.packId, () => 0.12);
    }
    if (cur.isPreview && api.isAuthenticated) {
      final targetId = cur.sourcePackId.isNotEmpty ? cur.sourcePackId : cur.packId;
      final reqSecs = cur.isVideo ? 120 : 30;
      if (playback.position.inSeconds >= reqSecs &&
          _reportedPreviewPackIds.add(targetId)) {
        unawaited(
          api
              .recordPreviewComplete(
                packId: targetId,
                itemType: cur.isVideo ? 'movie' : 'song',
                durationSeconds: playback.position.inSeconds,
              )
              .catchError((_) {}),
        );
      }
    }
  }

  // --- Pass 19: Spotlight, Milestones & Autonomous Payouts ---

  Future<void> setSpotlightCategory(String category) async {
    final norm = category == 'movie' ? 'movie' : 'song';
    if (_spotlightCategory == norm) return;
    _spotlightCategory = norm;
    _spotlightItems = _spotlightCache[norm] ?? const <SpotlightChartItem>[];
    notifyListeners();
    await refreshSpotlight();
  }

  Future<void> refreshSpotlight({bool silent = false}) async {
    final requestedCategory = _spotlightCategory;
    try {
      final res = await api.fetchSpotlight(category: requestedCategory);
      _spotlightCache[requestedCategory] = res.items;
      if (_spotlightCategory == requestedCategory) {
        _spotlightItems = res.items;
      }
      if (!_disposed) {
        notifyListeners();
      }
    } catch (_) {
      if (!silent && !_disposed) {
        notifyListeners();
      }
    }
  }

  Future<void> refreshCreatorSpotlightStatus({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    try {
      _creatorSpotlightStatus = await api.fetchCreatorSpotlightStatus();
      if (!_disposed) {
        notifyListeners();
      }
    } catch (_) {
      if (!silent && !_disposed) {
        notifyListeners();
      }
    }
  }

  Future<void> toggleWishlist(SpotlightChartItem item) async {
    if (!api.isAuthenticated) return;
    final nextWishlisted = !item.isWishlisted;
    final nextCount = nextWishlisted
        ? item.wishlistCount + 1
        : (item.wishlistCount > 0 ? item.wishlistCount - 1 : 0);
    _spotlightItems = _spotlightItems
        .map(
          (it) => it.compositeKey == item.compositeKey
              ? it.copyWith(
                  isWishlisted: nextWishlisted,
                  wishlistCount: nextCount,
                )
              : it,
        )
        .toList(growable: false);
    final cached = _spotlightCache[item.category];
    if (cached != null) {
      _spotlightCache[item.category] = cached
          .map(
            (it) => it.compositeKey == item.compositeKey
                ? it.copyWith(
                    isWishlisted: nextWishlisted,
                    wishlistCount: nextCount,
                  )
                : it,
          )
          .toList(growable: false);
    }
    notifyListeners();

    try {
      if (nextWishlisted) {
        await api.addWishlist(
          packId: item.packId,
          itemType: item.category,
          trackIndex: item.trackIndex,
        );
      } else {
        await api.removeWishlist(
          packId: item.packId,
          trackIndex: item.trackIndex,
        );
      }
      await refreshSpotlight(silent: true);
    } catch (_) {
      await refreshSpotlight(silent: true);
    }
  }

  Future<void> refreshUncelebratedMilestones({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    try {
      final items = await api.fetchUncelebratedMilestones();
      for (final m in items) {
        if (m.id.isNotEmpty &&
            !_uncelebratedMilestones.any((existing) => existing.id == m.id)) {
          _uncelebratedMilestones.add(m);
        }
      }
      if (!_disposed && (_uncelebratedMilestones.isNotEmpty || !silent)) {
        notifyListeners();
      }
    } catch (_) {}
  }

  Future<void> celebrateActiveMilestone() async {
    final active = activeCelebrationMilestone;
    if (active == null) return;
    _uncelebratedMilestones.removeWhere((m) => m.id == active.id);
    notifyListeners();
    try {
      if (active.id.isNotEmpty) {
        await api.markMilestoneCelebrated(active.id);
      }
    } catch (_) {}
  }

  Future<void> refreshPayoutsDashboard({bool silent = false}) async {
    if (!api.isAuthenticated) return;
    try {
      final data = await api.fetchPayoutsDashboard();
      _bankAccount = data.bankAccount;
      _autonomousPayouts = data.payouts;
      _payoutHoldCents = data.payoutHoldCents;
      if (!_disposed) {
        notifyListeners();
      }
    } catch (_) {
      if (!silent && !_disposed) {
        notifyListeners();
      }
    }
  }

  Future<CreatorBankAccount> verifyBankAccount({
    required String bankCode,
    required String accountNumber,
  }) async {
    final acct = await api.verifyBankAccount(
      bankCode: bankCode,
      accountNumber: accountNumber,
    );
    _bankAccount = acct;
    notifyListeners();
    return acct;
  }

  Future<AutonomousPayoutRecord> requestAutonomousPayout({
    required int amountCents,
  }) async {
    final rec = await api.requestAutonomousPayout(amountCents: amountCents);
    await refreshPayoutsDashboard(silent: true);
    await refreshAccount(silent: true);
    notifyListeners();
    return rec;
  }

  @override
  void dispose() {
    _disposed = true;
    _pullPollTimer?.cancel();
    _nodeEventsReconnectTimer?.cancel();
    _nodeEventsSub?.cancel();
    _nodeEventsSocket?.close();
    _presenceSub?.cancel();
    playback.removeListener(_onPlaybackChanged);
    noticeStore.removeListener(_onNoticesChanged);
    presence.dispose();
    localNode.dispose();
    super.dispose();
  }
}

class _PendingAutoPlay {
  const _PendingAutoPlay({
    required this.packId,
    this.sourcePackId = '',
    required this.title,
    required this.artist,
    this.subtitle = '',
    required this.coverArtB64,
    required this.isPreview,
    required this.isVideo,
  });

  final String packId;
  final String sourcePackId;
  final String title;
  final String artist;
  final String subtitle;
  final String coverArtB64;
  final bool isPreview;
  final bool isVideo;
}
