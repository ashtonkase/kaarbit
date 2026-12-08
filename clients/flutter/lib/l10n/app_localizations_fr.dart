// ignore_for_file: deprecated_member_use

// ignore: unused_import
import 'package:intl/intl.dart' as intl;

import 'app_localizations.dart';

// ignore_for_file: type=lint

/// The translations for French (`fr`).
class AppLocalizationsFr extends AppLocalizations {
  AppLocalizationsFr([String locale = 'fr']) : super(locale);

  @override
  String get appTitle => 'KAARBIT';

  @override
  String get navSectionMain => 'PRINCIPAL';

  @override
  String get navSectionCreator => 'CRÉATEUR';

  @override
  String get navSectionNode => 'NŒUD';

  @override
  String get navDiscover => 'Découvrir';

  @override
  String get navLiveStores => 'Boutiques en direct';

  @override
  String get navSeries => 'Séries';

  @override
  String get navLibrary => 'Ma bibliothèque';

  @override
  String get navPublishPack => 'Publier un pack';

  @override
  String get navManageSeries => 'Gérer les séries';

  @override
  String get navPayouts => 'Paiements';

  @override
  String get navRelayMode => 'Mode relais';

  @override
  String get navWatermarkCheck => 'Vérifier filigrane';

  @override
  String get navSettingsWallet => 'Paramètres et portefeuille';

  @override
  String get navSettingsShort => 'Paramètres';

  @override
  String get walletBalanceLabel => 'SOLDE DU PORTEFEUILLE';

  @override
  String get copyId => 'Copier l\'ID';

  @override
  String get copy => 'Copier';

  @override
  String get edit => 'Modifier';

  @override
  String get signOut => 'Déconnexion';

  @override
  String get online => 'EN LIGNE';

  @override
  String get offline => 'HORS LIGNE';

  @override
  String get searchHint => 'Rechercher des packs, séries, créateurs ou tags...';

  @override
  String get refresh => 'Actualiser';

  @override
  String get share => 'Partager';

  @override
  String get unmount => 'Démonter';

  @override
  String get unmounting => 'Démontage...';

  @override
  String get close => 'Fermer';

  @override
  String get back => 'Retour';

  @override
  String get shelfTrending => 'Tendances';

  @override
  String get shelfTopRated => 'Mieux notés';

  @override
  String get shelfNewDrops => 'Nouveautés';

  @override
  String get shelfSeries => 'Séries';

  @override
  String get shelfAll => 'Tout';

  @override
  String get mediaAll => 'Tous les médias';

  @override
  String get mediaMusic => 'Musique';

  @override
  String get mediaMovies => 'Films';

  @override
  String get filterTrusted => 'Fiables';

  @override
  String get filterAllTags => 'Tous les tags';

  @override
  String get heroFeaturedSeries => 'SÉRIE EN VEDETTE';

  @override
  String get heroFeaturedDrop => 'SORTIE EN VEDETTE';

  @override
  String get heroStorefrontBadge => 'PLACE DE MARCHÉ CRÉATEUR DIRECTE';

  @override
  String get heroDefaultHeadline => 'MÉDIAS DIRECTEMENT DES CRÉATEURS';

  @override
  String get heroDefaultSubtitle =>
      'Zéro hébergement central. Écoutez des aperçus, achetez en direct et possédez vos fichiers.';

  @override
  String get heroPreview => 'Aperçu';

  @override
  String get heroInspect => 'Inspecter';

  @override
  String get heroVisitStore => 'Visiter la boutique';

  @override
  String get railLiveStoresTitle => 'BOUTIQUES EN DIRECT';

  @override
  String get railFeaturedDropsTitle => 'SORTIES EN VEDETTE';

  @override
  String get railNewReleasesTitle => 'NOUVELLES SORTIES';

  @override
  String get railSeriesTitle => 'SÉRIES DE CRÉATEURS';

  @override
  String get browseCatalogTitle => 'EXPLORER LE CATALOGUE';

  @override
  String get seeAll => 'Tout voir';

  @override
  String get liveStoresHeader => 'BOUTIQUES EN DIRECT';

  @override
  String get liveStoresSubtitle =>
      'Créateurs en ligne diffusant en direct, directement depuis leur studio.';

  @override
  String get liveStoresEmpty =>
      'Aucune boutique en ligne pour le moment. Ouvrez Publier un pack pour passer en direct.';

  @override
  String get storeLiveBadge => 'EN DIRECT';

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
      'Directement du créateur • Vos données vous appartiennent';

  @override
  String get storefrontCatalogHeading => 'PACKS MONTÉS';

  @override
  String get storefrontSeriesHeading => 'SÉRIES DE CE CRÉATEUR';

  @override
  String get storefrontEmptyCatalog =>
      'Cette boutique est ouverte, sans pack monté pour le moment.';

  @override
  String get packOwnershipBadge =>
      'Vous possédez vos fichiers — Directement du créateur';

  @override
  String get packDetailsTitle => 'Détails du pack';

  @override
  String get seriesDetailsTitle => 'Détails de la série';

  @override
  String get packTracklistTitle => 'LISTE DES PISTES';

  @override
  String get packCreatorNotesTitle => 'NOTES DU CRÉATEUR';

  @override
  String get packTagsTitle => 'TAGS';

  @override
  String get packBuyFull => 'Acheter le pack complet';

  @override
  String get packPlayFull => 'Lire le pack complet';

  @override
  String get packOpenInLibrary => 'Ouvrir dans la bibliothèque';

  @override
  String get packRestoreToLibrary => 'Restaurer dans la bibliothèque';

  @override
  String get packPreview30s => 'Aperçu (30s)';

  @override
  String get packWatchTrailer60s => 'Voir l\'aperçu (2 min)';

  @override
  String get packCopyShareUrl => 'Copier le lien de partage';

  @override
  String get packYourUpload => 'Votre publication';

  @override
  String get packOwned => 'Possédé';

  @override
  String get packCreatorAccess => 'Accès créateur';

  @override
  String get packInLibrary => 'Dans la bibliothèque';

  @override
  String get packPlay => 'Lire';

  @override
  String get packBuy => 'Acheter';

  @override
  String get packStore => 'Boutique';

  @override
  String get packLocked => 'Verrouillé';

  @override
  String get followSeries => 'Suivre la série';

  @override
  String get followingSeries => 'Abonné';

  @override
  String get discoverEmptyNoStores =>
      'Aucune boutique n\'est actuellement en ligne. Ouvrez Publier un pack sur un autre nœud.';

  @override
  String get discoverEmptyNoMatches =>
      'Aucun pack ne correspond aux filtres ou à la recherche actifs.';

  @override
  String get storeOpenLabel => 'BOUTIQUE OUVERTE  (Présence en direct)';

  @override
  String get storeClosedLabel => 'BOUTIQUE FERMÉE';

  @override
  String get openStoreBtn => 'OUVRIR LA BOUTIQUE';

  @override
  String get closeStoreBtn => 'FERMER LA BOUTIQUE';

  @override
  String get updatingLabel => 'Mise à jour...';

  @override
  String mountedPacksHeading(int count) {
    return 'Packs montés ($count)';
  }

  @override
  String get noPacksMountedYet => 'Aucun pack monté pour le moment.';

  @override
  String get mountPackBtn => 'Monter le pack';

  @override
  String get packUnmountedNotice =>
      'Pack démonté tout en gardant votre boutique ouverte.';

  @override
  String get settingsProfileHeading => 'Profil et configuration du nœud';

  @override
  String get settingsControlPlaneHeading => 'Plan de contrôle et stockage';

  @override
  String get settingsWalletHeading => 'Portefeuille et recharge';

  @override
  String get settingsLanguageHeading => 'Langue et région';

  @override
  String get settingsLanguageSubtitle =>
      'Changez la langue de l\'application instantanément sans redémarrer.';

  @override
  String get settingsLanguageLabel => 'Langue d\'affichage';

  @override
  String get settingsPayWithPaystack => 'Payer avec Paystack';

  @override
  String get settingsSaveHandle => 'Enregistrer le pseudo';

  @override
  String get sessionResetNotice =>
      'Session réinitialisée — veuillez vous reconnecter.';

  @override
  String get spotlightTitle => 'CLASSEMENTS SPOTLIGHT';

  @override
  String get spotlightUpdatedLive => 'EN DIRECT';

  @override
  String get spotlightSongsTab => 'Titres (Top 20)';

  @override
  String get spotlightMoviesTab => 'Films (Top 10)';

  @override
  String get spotlightHostedBadge => 'KAARBIT HOSTED';

  @override
  String get spotlightEmpty =>
      'Aucune entrée Spotlight pour le moment. Ajoutez aux favoris ou écoutez un aperçu.';

  @override
  String get spotlightRankMeterTitle => 'RANG SPOTLIGHT & HÉBERGEMENT GRATUIT';

  @override
  String get copySpotlightLink => 'Copier le lien Spotlight';

  @override
  String get celebrationSaveCard => 'Enregistrer la carte (PNG)';

  @override
  String get celebrationDismiss => 'Continuer';

  @override
  String get payoutBankStatusVerified => 'VÉRIFIÉ';

  @override
  String get payoutBankStatusNeedsUpdate => 'MISE À JOUR REQUISE';

  @override
  String get payoutVerifyBankBtn => 'Vérifier le compte bancaire';

  @override
  String get payoutRequestBtn => 'Demander un virement';

  @override
  String get spotlightViewFullChart => 'Voir le classement complet';

  @override
  String get spotlightFullChartSubtitle =>
      'Classements en direct selon la demande sur KAARBIT. Écoutez, ajoutez aux favoris ou inspectez.';
}
