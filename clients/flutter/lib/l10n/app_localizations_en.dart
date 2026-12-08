// ignore_for_file: deprecated_member_use

// ignore: unused_import
import 'package:intl/intl.dart' as intl;

import 'app_localizations.dart';

// ignore_for_file: type=lint

/// The translations for English (`en`).
class AppLocalizationsEn extends AppLocalizations {
  AppLocalizationsEn([String locale = 'en']) : super(locale);

  @override
  String get appTitle => 'KAARBIT';

  @override
  String get navSectionMain => 'MAIN';

  @override
  String get navSectionCreator => 'CREATOR';

  @override
  String get navSectionNode => 'NODE';

  @override
  String get navDiscover => 'Discover';

  @override
  String get navLiveStores => 'Live Stores';

  @override
  String get navSeries => 'Series';

  @override
  String get navLibrary => 'My Library';

  @override
  String get navPublishPack => 'Publish Pack';

  @override
  String get navManageSeries => 'Manage Series';

  @override
  String get navPayouts => 'Payouts';

  @override
  String get navRelayMode => 'Relay Mode';

  @override
  String get navWatermarkCheck => 'Watermark Check';

  @override
  String get navSettingsWallet => 'Settings & Wallet';

  @override
  String get navSettingsShort => 'Settings';

  @override
  String get walletBalanceLabel => 'WALLET BALANCE';

  @override
  String get copyId => 'Copy ID';

  @override
  String get copy => 'Copy';

  @override
  String get edit => 'Edit';

  @override
  String get signOut => 'Sign Out';

  @override
  String get online => 'ONLINE';

  @override
  String get offline => 'OFFLINE';

  @override
  String get searchHint => 'Search packs, series, creators, or tags...';

  @override
  String get refresh => 'Refresh';

  @override
  String get share => 'Share';

  @override
  String get unmount => 'Unmount';

  @override
  String get unmounting => 'Unmounting...';

  @override
  String get close => 'Close';

  @override
  String get back => 'Back';

  @override
  String get shelfTrending => 'Trending';

  @override
  String get shelfTopRated => 'Top Rated';

  @override
  String get shelfNewDrops => 'New Drops';

  @override
  String get shelfSeries => 'Series';

  @override
  String get shelfAll => 'All';

  @override
  String get mediaAll => 'All Media';

  @override
  String get mediaMusic => 'Music';

  @override
  String get mediaMovies => 'Movies';

  @override
  String get filterTrusted => 'Trusted';

  @override
  String get filterAllTags => 'All Tags';

  @override
  String get heroFeaturedSeries => 'FEATURED SERIES';

  @override
  String get heroFeaturedDrop => 'FEATURED DROP';

  @override
  String get heroStorefrontBadge => 'DIRECT-TO-CREATOR MARKETPLACE';

  @override
  String get heroDefaultHeadline => 'DIRECT-TO-CREATOR MEDIA';

  @override
  String get heroDefaultSubtitle =>
      'Zero central hosting. Stream previews, buy direct, and own your uncompressed files forever.';

  @override
  String get heroPreview => 'Preview';

  @override
  String get heroInspect => 'Inspect';

  @override
  String get heroVisitStore => 'Visit Store';

  @override
  String get railLiveStoresTitle => 'LIVE STORES RIGHT NOW';

  @override
  String get railFeaturedDropsTitle => 'FEATURED DROPS';

  @override
  String get railNewReleasesTitle => 'NEW RELEASES';

  @override
  String get railSeriesTitle => 'CREATOR SERIES';

  @override
  String get browseCatalogTitle => 'EXPLORE CATALOG';

  @override
  String get seeAll => 'See All';

  @override
  String get liveStoresHeader => 'LIVE STORES';

  @override
  String get liveStoresSubtitle =>
      'Creators streaming live right now, direct from creator.';

  @override
  String get liveStoresEmpty =>
      'No creator stores are live right now. Open Publish Pack to go live.';

  @override
  String get storeLiveBadge => 'LIVE NOW';

  @override
  String storePacksCount(int count) {
    String _temp0 = intl.Intl.pluralLogic(
      count,
      locale: localeName,
      other: 'packs',
      one: 'pack',
    );
    return '$count $_temp0';
  }

  @override
  String get storefrontOwnershipTagline =>
      'Direct from Creator • You Own Your Data';

  @override
  String get storefrontCatalogHeading => 'MOUNTED PACKS';

  @override
  String get storefrontSeriesHeading => 'SERIES BY THIS CREATOR';

  @override
  String get storefrontEmptyCatalog =>
      'This creator\'s store is open, with no mounted packs right now.';

  @override
  String get packOwnershipBadge => 'You Own Your Files — Direct from Creator';

  @override
  String get packDetailsTitle => 'Pack Details';

  @override
  String get seriesDetailsTitle => 'Series Details';

  @override
  String get packTracklistTitle => 'TRACKLIST';

  @override
  String get packCreatorNotesTitle => 'CREATOR NOTES';

  @override
  String get packTagsTitle => 'TAGS';

  @override
  String get packBuyFull => 'Buy Full Pack';

  @override
  String get packPlayFull => 'Play Full Pack';

  @override
  String get packOpenInLibrary => 'Open in Library';

  @override
  String get packRestoreToLibrary => 'Restore to Library';

  @override
  String get packPreview30s => 'Preview (30s)';

  @override
  String get packWatchTrailer60s => 'Watch Preview (2m)';

  @override
  String get packCopyShareUrl => 'Copy Share URL';

  @override
  String get packYourUpload => 'Your Upload';

  @override
  String get packOwned => 'Owned';

  @override
  String get packCreatorAccess => 'Creator Access';

  @override
  String get packInLibrary => 'In Library';

  @override
  String get packPlay => 'Play';

  @override
  String get packBuy => 'Buy';

  @override
  String get packStore => 'Store';

  @override
  String get packLocked => 'Locked';

  @override
  String get followSeries => 'Follow Series';

  @override
  String get followingSeries => 'Following';

  @override
  String get discoverEmptyNoStores =>
      'No stores are currently online. Open Publish Pack on another node to publish.';

  @override
  String get discoverEmptyNoMatches =>
      'No packs match the active discovery shelf, tag filters, or search query.';

  @override
  String get storeOpenLabel => 'STORE OPEN  (Live Presence)';

  @override
  String get storeClosedLabel => 'STORE CLOSED';

  @override
  String get openStoreBtn => 'OPEN STORE';

  @override
  String get closeStoreBtn => 'CLOSE STORE';

  @override
  String get updatingLabel => 'Updating...';

  @override
  String mountedPacksHeading(int count) {
    return 'Mounted Packs ($count)';
  }

  @override
  String get noPacksMountedYet => 'No packs mounted yet.';

  @override
  String get mountPackBtn => 'Mount Pack';

  @override
  String get packUnmountedNotice =>
      'Pack unmounted while keeping your store open.';

  @override
  String get settingsProfileHeading => 'Profile & Node Configuration';

  @override
  String get settingsControlPlaneHeading => 'Control Plane & Storage';

  @override
  String get settingsWalletHeading => 'Wallet & Top-Up';

  @override
  String get settingsLanguageHeading => 'Language & Region';

  @override
  String get settingsLanguageSubtitle =>
      'Switch the app language immediately without restarting.';

  @override
  String get settingsLanguageLabel => 'Display Language';

  @override
  String get settingsPayWithPaystack => 'Pay with Paystack';

  @override
  String get settingsSaveHandle => 'Save Handle';

  @override
  String get sessionResetNotice => 'Session reset — please sign in again.';

  @override
  String get spotlightTitle => 'SPOTLIGHT CHARTS';

  @override
  String get spotlightUpdatedLive => 'UPDATED LIVE';

  @override
  String get spotlightSongsTab => 'Songs (Top 20)';

  @override
  String get spotlightMoviesTab => 'Movies (Top 10)';

  @override
  String get spotlightHostedBadge => 'KAARBIT HOSTED';

  @override
  String get spotlightEmpty =>
      'No Spotlight entries yet. Wishlist or preview drops to push tracks onto the charts.';

  @override
  String get spotlightRankMeterTitle => 'SPOTLIGHT RANK & FREE HOSTING';

  @override
  String get copySpotlightLink => 'Copy Spotlight Link';

  @override
  String get celebrationSaveCard => 'Save Share Card (PNG)';

  @override
  String get celebrationDismiss => 'Continue';

  @override
  String get payoutBankStatusVerified => 'VERIFIED';

  @override
  String get payoutBankStatusNeedsUpdate => 'NEEDS UPDATE';

  @override
  String get payoutVerifyBankBtn => 'Verify Bank Account';

  @override
  String get payoutRequestBtn => 'Request Autonomous Payout';

  @override
  String get spotlightViewFullChart => 'View Full Chart';

  @override
  String get spotlightFullChartSubtitle =>
      'Live demand rankings across KAARBIT. Preview, wishlist, or inspect any charted release.';
}
