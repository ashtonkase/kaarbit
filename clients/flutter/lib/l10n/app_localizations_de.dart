// ignore_for_file: deprecated_member_use

// ignore: unused_import
import 'package:intl/intl.dart' as intl;

import 'app_localizations.dart';

// ignore_for_file: type=lint

/// The translations for German (`de`).
class AppLocalizationsDe extends AppLocalizations {
  AppLocalizationsDe([String locale = 'de']) : super(locale);

  @override
  String get appTitle => 'KAARBIT';

  @override
  String get navSectionMain => 'HAUPTMENÜ';

  @override
  String get navSectionCreator => 'CREATOR';

  @override
  String get navSectionNode => 'KNOTEN';

  @override
  String get navDiscover => 'Entdecken';

  @override
  String get navLiveStores => 'Live-Stores';

  @override
  String get navSeries => 'Serien';

  @override
  String get navLibrary => 'Meine Bibliothek';

  @override
  String get navPublishPack => 'Paket veröffentlichen';

  @override
  String get navManageSeries => 'Serien verwalten';

  @override
  String get navPayouts => 'Auszahlungen';

  @override
  String get navRelayMode => 'Relay-Modus';

  @override
  String get navWatermarkCheck => 'Wasserzeichen-Check';

  @override
  String get navSettingsWallet => 'Einstellungen & Wallet';

  @override
  String get navSettingsShort => 'Einstellungen';

  @override
  String get walletBalanceLabel => 'WALLET-GUTHABEN';

  @override
  String get copyId => 'ID kopieren';

  @override
  String get copy => 'Kopieren';

  @override
  String get edit => 'Bearbeiten';

  @override
  String get signOut => 'Abmelden';

  @override
  String get online => 'ONLINE';

  @override
  String get offline => 'OFFLINE';

  @override
  String get searchHint => 'Pakete, Serien, Creator oder Tags suchen...';

  @override
  String get refresh => 'Aktualisieren';

  @override
  String get share => 'Teilen';

  @override
  String get unmount => 'Aushängen';

  @override
  String get unmounting => 'Wird ausgehängt...';

  @override
  String get close => 'Schließen';

  @override
  String get back => 'Zurück';

  @override
  String get shelfTrending => 'Beliebt';

  @override
  String get shelfTopRated => 'Bestbewertet';

  @override
  String get shelfNewDrops => 'Neuheiten';

  @override
  String get shelfSeries => 'Serien';

  @override
  String get shelfAll => 'Alle';

  @override
  String get mediaAll => 'Alle Medien';

  @override
  String get mediaMusic => 'Musik';

  @override
  String get mediaMovies => 'Filme';

  @override
  String get filterTrusted => 'Vertrauenswürdig';

  @override
  String get filterAllTags => 'Alle Tags';

  @override
  String get heroFeaturedSeries => 'EMPFOHLENE SERIE';

  @override
  String get heroFeaturedDrop => 'EMPFOHLENER DROP';

  @override
  String get heroStorefrontBadge => 'DIREKTER CREATOR-MARKTPLATZ';

  @override
  String get heroDefaultHeadline => 'DIREKTE MEDIEN VON CREATORN';

  @override
  String get heroDefaultSubtitle =>
      'Kein zentrales Hosting. Vorschauen streamen, direkt kaufen und Dateien wirklich besitzen.';

  @override
  String get heroPreview => 'Vorschau';

  @override
  String get heroInspect => 'Details';

  @override
  String get heroVisitStore => 'Store besuchen';

  @override
  String get railLiveStoresTitle => 'GERADE LIVE';

  @override
  String get railFeaturedDropsTitle => 'EMPFOHLENE DROPS';

  @override
  String get railNewReleasesTitle => 'NEUERSCHEINUNGEN';

  @override
  String get railSeriesTitle => 'CREATOR-SERIEN';

  @override
  String get browseCatalogTitle => 'KATALOG ENTDECKEN';

  @override
  String get seeAll => 'Alle ansehen';

  @override
  String get liveStoresHeader => 'LIVE-STORES';

  @override
  String get liveStoresSubtitle =>
      'Creator, die gerade live direkt aus ihren Studios teilen.';

  @override
  String get liveStoresEmpty =>
      'Derzeit sind keine Stores live. Öffne Paket veröffentlichen, um live zu gehen.';

  @override
  String get storeLiveBadge => 'LIVE';

  @override
  String storePacksCount(int count) {
    String _temp0 = intl.Intl.pluralLogic(
      count,
      locale: localeName,
      other: 'Pakete',
      one: 'Paket',
    );
    return '$count $_temp0';
  }

  @override
  String get storefrontOwnershipTagline =>
      'Direkt vom Creator • Deine Daten gehören dir';

  @override
  String get storefrontCatalogHeading => 'EINGEHÄNGTE PAKETE';

  @override
  String get storefrontSeriesHeading => 'SERIEN DIESES CREATORS';

  @override
  String get storefrontEmptyCatalog =>
      'Dieser Store ist geöffnet, aber es sind derzeit keine Pakete eingehängt.';

  @override
  String get packOwnershipBadge =>
      'Deine Dateien gehören dir — Direkt vom Creator';

  @override
  String get packDetailsTitle => 'Paketdetails';

  @override
  String get seriesDetailsTitle => 'Seriendetails';

  @override
  String get packTracklistTitle => 'TITELVERZEICHNIS';

  @override
  String get packCreatorNotesTitle => 'CREATOR-NOTIZEN';

  @override
  String get packTagsTitle => 'TAGS';

  @override
  String get packBuyFull => 'Komplettes Paket kaufen';

  @override
  String get packPlayFull => 'Komplettes Paket abspielen';

  @override
  String get packOpenInLibrary => 'In Bibliothek öffnen';

  @override
  String get packRestoreToLibrary => 'In Bibliothek wiederherstellen';

  @override
  String get packPreview30s => 'Vorschau (30s)';

  @override
  String get packWatchTrailer60s => 'Vorschau ansehen (2m)';

  @override
  String get packCopyShareUrl => 'Link kopieren';

  @override
  String get packYourUpload => 'Dein Upload';

  @override
  String get packOwned => 'Im Besitz';

  @override
  String get packCreatorAccess => 'Creator-Zugang';

  @override
  String get packInLibrary => 'In Bibliothek';

  @override
  String get packPlay => 'Abspielen';

  @override
  String get packBuy => 'Kaufen';

  @override
  String get packStore => 'Store';

  @override
  String get packLocked => 'Gesperrt';

  @override
  String get followSeries => 'Serie folgen';

  @override
  String get followingSeries => 'Gefolgt';

  @override
  String get discoverEmptyNoStores =>
      'Derzeit sind keine Stores online. Öffne Paket veröffentlichen auf einem anderen Knoten.';

  @override
  String get discoverEmptyNoMatches =>
      'Keine Pakete entsprechen den aktiven Filtern oder der Suche.';

  @override
  String get storeOpenLabel => 'STORE GEÖFFNET  (Live-Präsenz)';

  @override
  String get storeClosedLabel => 'STORE GESCHLOSSEN';

  @override
  String get openStoreBtn => 'STORE ÖFFNEN';

  @override
  String get closeStoreBtn => 'STORE SCHLIESSEN';

  @override
  String get updatingLabel => 'Aktualisieren...';

  @override
  String mountedPacksHeading(int count) {
    return 'Eingehängte Pakete ($count)';
  }

  @override
  String get noPacksMountedYet => 'Noch keine Pakete eingehängt.';

  @override
  String get mountPackBtn => 'Paket einhängen';

  @override
  String get packUnmountedNotice =>
      'Paket ausgehängt — dein Store bleibt geöffnet.';

  @override
  String get settingsProfileHeading => 'Profil & Knoten-Konfiguration';

  @override
  String get settingsControlPlaneHeading => 'Control Plane & Speicher';

  @override
  String get settingsWalletHeading => 'Wallet & Aufladung';

  @override
  String get settingsLanguageHeading => 'Sprache & Region';

  @override
  String get settingsLanguageSubtitle =>
      'Wechsle die App-Sprache sofort ohne Neustart.';

  @override
  String get settingsLanguageLabel => 'Anzeigesprache';

  @override
  String get settingsPayWithPaystack => 'Mit Paystack bezahlen';

  @override
  String get settingsSaveHandle => 'Namen speichern';

  @override
  String get sessionResetNotice =>
      'Sitzung zurückgesetzt — bitte erneut anmelden.';

  @override
  String get spotlightTitle => 'SPOTLIGHT-CHARTS';

  @override
  String get spotlightUpdatedLive => 'LIVE AKTUALISIERT';

  @override
  String get spotlightSongsTab => 'Songs (Top 20)';

  @override
  String get spotlightMoviesTab => 'Filme (Top 10)';

  @override
  String get spotlightHostedBadge => 'KAARBIT HOSTED';

  @override
  String get spotlightEmpty =>
      'Noch keine Spotlight-Einträge. Wunschliste oder Vorschau nutzen, um Tracks zu pushen.';

  @override
  String get spotlightRankMeterTitle => 'SPOTLIGHT-RANG & KOSTENLOSES HOSTING';

  @override
  String get copySpotlightLink => 'Spotlight-Link kopieren';

  @override
  String get celebrationSaveCard => 'Share-Card speichern (PNG)';

  @override
  String get celebrationDismiss => 'Weiter';

  @override
  String get payoutBankStatusVerified => 'VERIFIZIERT';

  @override
  String get payoutBankStatusNeedsUpdate => 'AKTUALISIERUNG NÖTIG';

  @override
  String get payoutVerifyBankBtn => 'Bankkonto verifizieren';

  @override
  String get payoutRequestBtn => 'Auszahlung anfordern';

  @override
  String get spotlightViewFullChart => 'Vollständige Charts';

  @override
  String get spotlightFullChartSubtitle =>
      'Live-Nachfrage-Charts auf KAARBIT. Vorschau abspielen, merken oder Details öffnen.';
}
