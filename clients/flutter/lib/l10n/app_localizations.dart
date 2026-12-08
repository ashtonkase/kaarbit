// ignore_for_file: deprecated_member_use
import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/widgets.dart';
import 'package:material_ui/material_ui.dart' show GlobalMaterialLocalizations;
import 'package:intl/intl.dart' as intl;

import 'app_localizations_de.dart';
import 'app_localizations_en.dart';
import 'app_localizations_es.dart';
import 'app_localizations_fr.dart';
import 'app_localizations_ja.dart';
import 'app_localizations_ko.dart';
import 'app_localizations_pt.dart';

// ignore_for_file: type=lint

/// Callers can lookup localized strings with an instance of AppLocalizations
/// returned by `AppLocalizations.of(context)`.
///
/// Applications need to include `AppLocalizations.delegate()` in their app's
/// `localizationDelegates` list, and the locales they support in the app's
/// `supportedLocales` list. For example:
///
/// ```dart
/// import 'l10n/app_localizations.dart';
///
/// return MaterialApp(
///   localizationsDelegates: AppLocalizations.localizationsDelegates,
///   supportedLocales: AppLocalizations.supportedLocales,
///   home: MyApplicationHome(),
/// );
/// ```
///
/// ## Update pubspec.yaml
///
/// Please make sure to update your pubspec.yaml to include the following
/// packages:
///
/// ```yaml
/// dependencies:
///   # Internationalization support.
///   flutter_localizations:
///     sdk: flutter
///   intl: any # Use the pinned version from flutter_localizations
///
///   # Rest of dependencies
/// ```
///
/// ## iOS Applications
///
/// iOS applications define key application metadata, including supported
/// locales, in an Info.plist file that is built into the application bundle.
/// To configure the locales supported by your app, you’ll need to edit this
/// file.
///
/// First, open your project’s ios/Runner.xcworkspace Xcode workspace file.
/// Then, in the Project Navigator, open the Info.plist file under the Runner
/// project’s Runner folder.
///
/// Next, select the Information Property List item, select Add Item from the
/// Editor menu, then select Localizations from the pop-up menu.
///
/// Select and expand the newly-created Localizations item then, for each
/// locale your application supports, add a new item and select the locale
/// you wish to add from the pop-up menu in the Value field. This list should
/// be consistent with the languages listed in the AppLocalizations.supportedLocales
/// property.
abstract class AppLocalizations {
  AppLocalizations(String locale)
    : localeName = intl.Intl.canonicalizedLocale(locale.toString());

  final String localeName;

  static AppLocalizations of(BuildContext context) {
    return Localizations.of<AppLocalizations>(context, AppLocalizations)!;
  }

  static const LocalizationsDelegate<AppLocalizations> delegate =
      _AppLocalizationsDelegate();

  /// A list of this localizations delegate along with the default localizations
  /// delegates.
  ///
  /// Returns a list of localizations delegates containing this delegate along with
  /// GlobalMaterialLocalizations.delegates.
  ///
  /// Additional delegates can be added by appending to this list in
  /// MaterialApp. This list does not have to be used at all if a custom list
  /// of delegates is preferred or required.
  static const List<LocalizationsDelegate<dynamic>> localizationsDelegates =
      <LocalizationsDelegate<dynamic>>[
        delegate,
        ...GlobalMaterialLocalizations.delegates,
      ];

  /// A list of this localizations delegate's supported locales.
  static const List<Locale> supportedLocales = <Locale>[
    Locale('de'),
    Locale('en'),
    Locale('es'),
    Locale('fr'),
    Locale('ja'),
    Locale('ko'),
    Locale('pt'),
  ];

  /// No description provided for @appTitle.
  ///
  /// In en, this message translates to:
  /// **'KAARBIT'**
  String get appTitle;

  /// No description provided for @navSectionMain.
  ///
  /// In en, this message translates to:
  /// **'MAIN'**
  String get navSectionMain;

  /// No description provided for @navSectionCreator.
  ///
  /// In en, this message translates to:
  /// **'CREATOR'**
  String get navSectionCreator;

  /// No description provided for @navSectionNode.
  ///
  /// In en, this message translates to:
  /// **'NODE'**
  String get navSectionNode;

  /// No description provided for @navDiscover.
  ///
  /// In en, this message translates to:
  /// **'Discover'**
  String get navDiscover;

  /// No description provided for @navLiveStores.
  ///
  /// In en, this message translates to:
  /// **'Live Stores'**
  String get navLiveStores;

  /// No description provided for @navSeries.
  ///
  /// In en, this message translates to:
  /// **'Series'**
  String get navSeries;

  /// No description provided for @navLibrary.
  ///
  /// In en, this message translates to:
  /// **'My Library'**
  String get navLibrary;

  /// No description provided for @navPublishPack.
  ///
  /// In en, this message translates to:
  /// **'Publish Pack'**
  String get navPublishPack;

  /// No description provided for @navManageSeries.
  ///
  /// In en, this message translates to:
  /// **'Manage Series'**
  String get navManageSeries;

  /// No description provided for @navPayouts.
  ///
  /// In en, this message translates to:
  /// **'Payouts'**
  String get navPayouts;

  /// No description provided for @navRelayMode.
  ///
  /// In en, this message translates to:
  /// **'Relay Mode'**
  String get navRelayMode;

  /// No description provided for @navWatermarkCheck.
  ///
  /// In en, this message translates to:
  /// **'Watermark Check'**
  String get navWatermarkCheck;

  /// No description provided for @navSettingsWallet.
  ///
  /// In en, this message translates to:
  /// **'Settings & Wallet'**
  String get navSettingsWallet;

  /// No description provided for @navSettingsShort.
  ///
  /// In en, this message translates to:
  /// **'Settings'**
  String get navSettingsShort;

  /// No description provided for @walletBalanceLabel.
  ///
  /// In en, this message translates to:
  /// **'WALLET BALANCE'**
  String get walletBalanceLabel;

  /// No description provided for @copyId.
  ///
  /// In en, this message translates to:
  /// **'Copy ID'**
  String get copyId;

  /// No description provided for @copy.
  ///
  /// In en, this message translates to:
  /// **'Copy'**
  String get copy;

  /// No description provided for @edit.
  ///
  /// In en, this message translates to:
  /// **'Edit'**
  String get edit;

  /// No description provided for @signOut.
  ///
  /// In en, this message translates to:
  /// **'Sign Out'**
  String get signOut;

  /// No description provided for @online.
  ///
  /// In en, this message translates to:
  /// **'ONLINE'**
  String get online;

  /// No description provided for @offline.
  ///
  /// In en, this message translates to:
  /// **'OFFLINE'**
  String get offline;

  /// No description provided for @searchHint.
  ///
  /// In en, this message translates to:
  /// **'Search packs, series, creators, or tags...'**
  String get searchHint;

  /// No description provided for @refresh.
  ///
  /// In en, this message translates to:
  /// **'Refresh'**
  String get refresh;

  /// No description provided for @share.
  ///
  /// In en, this message translates to:
  /// **'Share'**
  String get share;

  /// No description provided for @unmount.
  ///
  /// In en, this message translates to:
  /// **'Unmount'**
  String get unmount;

  /// No description provided for @unmounting.
  ///
  /// In en, this message translates to:
  /// **'Unmounting...'**
  String get unmounting;

  /// No description provided for @close.
  ///
  /// In en, this message translates to:
  /// **'Close'**
  String get close;

  /// No description provided for @back.
  ///
  /// In en, this message translates to:
  /// **'Back'**
  String get back;

  /// No description provided for @shelfTrending.
  ///
  /// In en, this message translates to:
  /// **'Trending'**
  String get shelfTrending;

  /// No description provided for @shelfTopRated.
  ///
  /// In en, this message translates to:
  /// **'Top Rated'**
  String get shelfTopRated;

  /// No description provided for @shelfNewDrops.
  ///
  /// In en, this message translates to:
  /// **'New Drops'**
  String get shelfNewDrops;

  /// No description provided for @shelfSeries.
  ///
  /// In en, this message translates to:
  /// **'Series'**
  String get shelfSeries;

  /// No description provided for @shelfAll.
  ///
  /// In en, this message translates to:
  /// **'All'**
  String get shelfAll;

  /// No description provided for @mediaAll.
  ///
  /// In en, this message translates to:
  /// **'All Media'**
  String get mediaAll;

  /// No description provided for @mediaMusic.
  ///
  /// In en, this message translates to:
  /// **'Music'**
  String get mediaMusic;

  /// No description provided for @mediaMovies.
  ///
  /// In en, this message translates to:
  /// **'Movies'**
  String get mediaMovies;

  /// No description provided for @filterTrusted.
  ///
  /// In en, this message translates to:
  /// **'Trusted'**
  String get filterTrusted;

  /// No description provided for @filterAllTags.
  ///
  /// In en, this message translates to:
  /// **'All Tags'**
  String get filterAllTags;

  /// No description provided for @heroFeaturedSeries.
  ///
  /// In en, this message translates to:
  /// **'FEATURED SERIES'**
  String get heroFeaturedSeries;

  /// No description provided for @heroFeaturedDrop.
  ///
  /// In en, this message translates to:
  /// **'FEATURED DROP'**
  String get heroFeaturedDrop;

  /// No description provided for @heroStorefrontBadge.
  ///
  /// In en, this message translates to:
  /// **'DIRECT-TO-CREATOR MARKETPLACE'**
  String get heroStorefrontBadge;

  /// No description provided for @heroDefaultHeadline.
  ///
  /// In en, this message translates to:
  /// **'DIRECT-TO-CREATOR MEDIA'**
  String get heroDefaultHeadline;

  /// No description provided for @heroDefaultSubtitle.
  ///
  /// In en, this message translates to:
  /// **'Zero central hosting. Stream previews, buy direct, and own your uncompressed files forever.'**
  String get heroDefaultSubtitle;

  /// No description provided for @heroPreview.
  ///
  /// In en, this message translates to:
  /// **'Preview'**
  String get heroPreview;

  /// No description provided for @heroInspect.
  ///
  /// In en, this message translates to:
  /// **'Inspect'**
  String get heroInspect;

  /// No description provided for @heroVisitStore.
  ///
  /// In en, this message translates to:
  /// **'Visit Store'**
  String get heroVisitStore;

  /// No description provided for @railLiveStoresTitle.
  ///
  /// In en, this message translates to:
  /// **'LIVE STORES RIGHT NOW'**
  String get railLiveStoresTitle;

  /// No description provided for @railFeaturedDropsTitle.
  ///
  /// In en, this message translates to:
  /// **'FEATURED DROPS'**
  String get railFeaturedDropsTitle;

  /// No description provided for @railNewReleasesTitle.
  ///
  /// In en, this message translates to:
  /// **'NEW RELEASES'**
  String get railNewReleasesTitle;

  /// No description provided for @railSeriesTitle.
  ///
  /// In en, this message translates to:
  /// **'CREATOR SERIES'**
  String get railSeriesTitle;

  /// No description provided for @browseCatalogTitle.
  ///
  /// In en, this message translates to:
  /// **'EXPLORE CATALOG'**
  String get browseCatalogTitle;

  /// No description provided for @seeAll.
  ///
  /// In en, this message translates to:
  /// **'See All'**
  String get seeAll;

  /// No description provided for @liveStoresHeader.
  ///
  /// In en, this message translates to:
  /// **'LIVE STORES'**
  String get liveStoresHeader;

  /// No description provided for @liveStoresSubtitle.
  ///
  /// In en, this message translates to:
  /// **'Creators streaming live right now, direct from creator.'**
  String get liveStoresSubtitle;

  /// No description provided for @liveStoresEmpty.
  ///
  /// In en, this message translates to:
  /// **'No creator stores are live right now. Open Publish Pack to go live.'**
  String get liveStoresEmpty;

  /// No description provided for @storeLiveBadge.
  ///
  /// In en, this message translates to:
  /// **'LIVE NOW'**
  String get storeLiveBadge;

  /// No description provided for @storePacksCount.
  ///
  /// In en, this message translates to:
  /// **'{count} {count, plural, =1{pack} other{packs}}'**
  String storePacksCount(int count);

  /// No description provided for @storefrontOwnershipTagline.
  ///
  /// In en, this message translates to:
  /// **'Direct from Creator • You Own Your Data'**
  String get storefrontOwnershipTagline;

  /// No description provided for @storefrontCatalogHeading.
  ///
  /// In en, this message translates to:
  /// **'MOUNTED PACKS'**
  String get storefrontCatalogHeading;

  /// No description provided for @storefrontSeriesHeading.
  ///
  /// In en, this message translates to:
  /// **'SERIES BY THIS CREATOR'**
  String get storefrontSeriesHeading;

  /// No description provided for @storefrontEmptyCatalog.
  ///
  /// In en, this message translates to:
  /// **'This creator\'s store is open, with no mounted packs right now.'**
  String get storefrontEmptyCatalog;

  /// No description provided for @packOwnershipBadge.
  ///
  /// In en, this message translates to:
  /// **'You Own Your Files — Direct from Creator'**
  String get packOwnershipBadge;

  /// No description provided for @packDetailsTitle.
  ///
  /// In en, this message translates to:
  /// **'Pack Details'**
  String get packDetailsTitle;

  /// No description provided for @seriesDetailsTitle.
  ///
  /// In en, this message translates to:
  /// **'Series Details'**
  String get seriesDetailsTitle;

  /// No description provided for @packTracklistTitle.
  ///
  /// In en, this message translates to:
  /// **'TRACKLIST'**
  String get packTracklistTitle;

  /// No description provided for @packCreatorNotesTitle.
  ///
  /// In en, this message translates to:
  /// **'CREATOR NOTES'**
  String get packCreatorNotesTitle;

  /// No description provided for @packTagsTitle.
  ///
  /// In en, this message translates to:
  /// **'TAGS'**
  String get packTagsTitle;

  /// No description provided for @packBuyFull.
  ///
  /// In en, this message translates to:
  /// **'Buy Full Pack'**
  String get packBuyFull;

  /// No description provided for @packPlayFull.
  ///
  /// In en, this message translates to:
  /// **'Play Full Pack'**
  String get packPlayFull;

  /// No description provided for @packOpenInLibrary.
  ///
  /// In en, this message translates to:
  /// **'Open in Library'**
  String get packOpenInLibrary;

  /// No description provided for @packRestoreToLibrary.
  ///
  /// In en, this message translates to:
  /// **'Restore to Library'**
  String get packRestoreToLibrary;

  /// No description provided for @packPreview30s.
  ///
  /// In en, this message translates to:
  /// **'Preview (30s)'**
  String get packPreview30s;

  /// No description provided for @packWatchTrailer60s.
  ///
  /// In en, this message translates to:
  /// **'Watch Preview (2m)'**
  String get packWatchTrailer60s;

  /// No description provided for @packCopyShareUrl.
  ///
  /// In en, this message translates to:
  /// **'Copy Share URL'**
  String get packCopyShareUrl;

  /// No description provided for @packYourUpload.
  ///
  /// In en, this message translates to:
  /// **'Your Upload'**
  String get packYourUpload;

  /// No description provided for @packOwned.
  ///
  /// In en, this message translates to:
  /// **'Owned'**
  String get packOwned;

  /// No description provided for @packCreatorAccess.
  ///
  /// In en, this message translates to:
  /// **'Creator Access'**
  String get packCreatorAccess;

  /// No description provided for @packInLibrary.
  ///
  /// In en, this message translates to:
  /// **'In Library'**
  String get packInLibrary;

  /// No description provided for @packPlay.
  ///
  /// In en, this message translates to:
  /// **'Play'**
  String get packPlay;

  /// No description provided for @packBuy.
  ///
  /// In en, this message translates to:
  /// **'Buy'**
  String get packBuy;

  /// No description provided for @packStore.
  ///
  /// In en, this message translates to:
  /// **'Store'**
  String get packStore;

  /// No description provided for @packLocked.
  ///
  /// In en, this message translates to:
  /// **'Locked'**
  String get packLocked;

  /// No description provided for @followSeries.
  ///
  /// In en, this message translates to:
  /// **'Follow Series'**
  String get followSeries;

  /// No description provided for @followingSeries.
  ///
  /// In en, this message translates to:
  /// **'Following'**
  String get followingSeries;

  /// No description provided for @discoverEmptyNoStores.
  ///
  /// In en, this message translates to:
  /// **'No stores are currently online. Open Publish Pack on another node to publish.'**
  String get discoverEmptyNoStores;

  /// No description provided for @discoverEmptyNoMatches.
  ///
  /// In en, this message translates to:
  /// **'No packs match the active discovery shelf, tag filters, or search query.'**
  String get discoverEmptyNoMatches;

  /// No description provided for @storeOpenLabel.
  ///
  /// In en, this message translates to:
  /// **'STORE OPEN  (Live Presence)'**
  String get storeOpenLabel;

  /// No description provided for @storeClosedLabel.
  ///
  /// In en, this message translates to:
  /// **'STORE CLOSED'**
  String get storeClosedLabel;

  /// No description provided for @openStoreBtn.
  ///
  /// In en, this message translates to:
  /// **'OPEN STORE'**
  String get openStoreBtn;

  /// No description provided for @closeStoreBtn.
  ///
  /// In en, this message translates to:
  /// **'CLOSE STORE'**
  String get closeStoreBtn;

  /// No description provided for @updatingLabel.
  ///
  /// In en, this message translates to:
  /// **'Updating...'**
  String get updatingLabel;

  /// No description provided for @mountedPacksHeading.
  ///
  /// In en, this message translates to:
  /// **'Mounted Packs ({count})'**
  String mountedPacksHeading(int count);

  /// No description provided for @noPacksMountedYet.
  ///
  /// In en, this message translates to:
  /// **'No packs mounted yet.'**
  String get noPacksMountedYet;

  /// No description provided for @mountPackBtn.
  ///
  /// In en, this message translates to:
  /// **'Mount Pack'**
  String get mountPackBtn;

  /// No description provided for @packUnmountedNotice.
  ///
  /// In en, this message translates to:
  /// **'Pack unmounted while keeping your store open.'**
  String get packUnmountedNotice;

  /// No description provided for @settingsProfileHeading.
  ///
  /// In en, this message translates to:
  /// **'Profile & Node Configuration'**
  String get settingsProfileHeading;

  /// No description provided for @settingsControlPlaneHeading.
  ///
  /// In en, this message translates to:
  /// **'Control Plane & Storage'**
  String get settingsControlPlaneHeading;

  /// No description provided for @settingsWalletHeading.
  ///
  /// In en, this message translates to:
  /// **'Wallet & Top-Up'**
  String get settingsWalletHeading;

  /// No description provided for @settingsLanguageHeading.
  ///
  /// In en, this message translates to:
  /// **'Language & Region'**
  String get settingsLanguageHeading;

  /// No description provided for @settingsLanguageSubtitle.
  ///
  /// In en, this message translates to:
  /// **'Switch the app language immediately without restarting.'**
  String get settingsLanguageSubtitle;

  /// No description provided for @settingsLanguageLabel.
  ///
  /// In en, this message translates to:
  /// **'Display Language'**
  String get settingsLanguageLabel;

  /// No description provided for @settingsPayWithPaystack.
  ///
  /// In en, this message translates to:
  /// **'Pay with Paystack'**
  String get settingsPayWithPaystack;

  /// No description provided for @settingsSaveHandle.
  ///
  /// In en, this message translates to:
  /// **'Save Handle'**
  String get settingsSaveHandle;

  /// No description provided for @sessionResetNotice.
  ///
  /// In en, this message translates to:
  /// **'Session reset — please sign in again.'**
  String get sessionResetNotice;

  /// No description provided for @spotlightTitle.
  ///
  /// In en, this message translates to:
  /// **'SPOTLIGHT CHARTS'**
  String get spotlightTitle;

  /// No description provided for @spotlightUpdatedLive.
  ///
  /// In en, this message translates to:
  /// **'UPDATED LIVE'**
  String get spotlightUpdatedLive;

  /// No description provided for @spotlightSongsTab.
  ///
  /// In en, this message translates to:
  /// **'Songs (Top 20)'**
  String get spotlightSongsTab;

  /// No description provided for @spotlightMoviesTab.
  ///
  /// In en, this message translates to:
  /// **'Movies (Top 10)'**
  String get spotlightMoviesTab;

  /// No description provided for @spotlightHostedBadge.
  ///
  /// In en, this message translates to:
  /// **'KAARBIT HOSTED'**
  String get spotlightHostedBadge;

  /// No description provided for @spotlightEmpty.
  ///
  /// In en, this message translates to:
  /// **'No Spotlight entries yet. Wishlist or preview drops to push tracks onto the charts.'**
  String get spotlightEmpty;

  /// No description provided for @spotlightRankMeterTitle.
  ///
  /// In en, this message translates to:
  /// **'SPOTLIGHT RANK & FREE HOSTING'**
  String get spotlightRankMeterTitle;

  /// No description provided for @copySpotlightLink.
  ///
  /// In en, this message translates to:
  /// **'Copy Spotlight Link'**
  String get copySpotlightLink;

  /// No description provided for @celebrationSaveCard.
  ///
  /// In en, this message translates to:
  /// **'Save Share Card (PNG)'**
  String get celebrationSaveCard;

  /// No description provided for @celebrationDismiss.
  ///
  /// In en, this message translates to:
  /// **'Continue'**
  String get celebrationDismiss;

  /// No description provided for @payoutBankStatusVerified.
  ///
  /// In en, this message translates to:
  /// **'VERIFIED'**
  String get payoutBankStatusVerified;

  /// No description provided for @payoutBankStatusNeedsUpdate.
  ///
  /// In en, this message translates to:
  /// **'NEEDS UPDATE'**
  String get payoutBankStatusNeedsUpdate;

  /// No description provided for @payoutVerifyBankBtn.
  ///
  /// In en, this message translates to:
  /// **'Verify Bank Account'**
  String get payoutVerifyBankBtn;

  /// No description provided for @payoutRequestBtn.
  ///
  /// In en, this message translates to:
  /// **'Request Autonomous Payout'**
  String get payoutRequestBtn;

  /// No description provided for @spotlightViewFullChart.
  ///
  /// In en, this message translates to:
  /// **'View Full Chart'**
  String get spotlightViewFullChart;

  /// No description provided for @spotlightFullChartSubtitle.
  ///
  /// In en, this message translates to:
  /// **'Live demand rankings across KAARBIT. Preview, wishlist, or inspect any charted release.'**
  String get spotlightFullChartSubtitle;
}

class _AppLocalizationsDelegate
    extends LocalizationsDelegate<AppLocalizations> {
  const _AppLocalizationsDelegate();

  @override
  Future<AppLocalizations> load(Locale locale) {
    return SynchronousFuture<AppLocalizations>(lookupAppLocalizations(locale));
  }

  @override
  bool isSupported(Locale locale) => <String>[
    'de',
    'en',
    'es',
    'fr',
    'ja',
    'ko',
    'pt',
  ].contains(locale.languageCode);

  @override
  bool shouldReload(_AppLocalizationsDelegate old) => false;
}

AppLocalizations lookupAppLocalizations(Locale locale) {
  // Lookup logic when only language code is specified.
  switch (locale.languageCode) {
    case 'de':
      return AppLocalizationsDe();
    case 'en':
      return AppLocalizationsEn();
    case 'es':
      return AppLocalizationsEs();
    case 'fr':
      return AppLocalizationsFr();
    case 'ja':
      return AppLocalizationsJa();
    case 'ko':
      return AppLocalizationsKo();
    case 'pt':
      return AppLocalizationsPt();
  }

  throw FlutterError(
    'AppLocalizations.delegate failed to load unsupported locale "$locale". This is likely '
    'an issue with the localizations generation tool. Please file an issue '
    'on GitHub with a reproducible sample app and the gen-l10n configuration '
    'that was used.',
  );
}
