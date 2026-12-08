// ignore_for_file: deprecated_member_use

// ignore: unused_import
import 'package:intl/intl.dart' as intl;

import 'app_localizations.dart';

// ignore_for_file: type=lint

/// The translations for Spanish Castilian (`es`).
class AppLocalizationsEs extends AppLocalizations {
  AppLocalizationsEs([String locale = 'es']) : super(locale);

  @override
  String get appTitle => 'KAARBIT';

  @override
  String get navSectionMain => 'PRINCIPAL';

  @override
  String get navSectionCreator => 'CREADOR';

  @override
  String get navSectionNode => 'NODO';

  @override
  String get navDiscover => 'Descubrir';

  @override
  String get navLiveStores => 'Tiendas en vivo';

  @override
  String get navSeries => 'Series';

  @override
  String get navLibrary => 'Mi biblioteca';

  @override
  String get navPublishPack => 'Publicar pack';

  @override
  String get navManageSeries => 'Gestionar series';

  @override
  String get navPayouts => 'Pagos';

  @override
  String get navRelayMode => 'Modo retransmisión';

  @override
  String get navWatermarkCheck => 'Verificar marca';

  @override
  String get navSettingsWallet => 'Ajustes y cartera';

  @override
  String get navSettingsShort => 'Ajustes';

  @override
  String get walletBalanceLabel => 'SALDO DE CARTERA';

  @override
  String get copyId => 'Copiar ID';

  @override
  String get copy => 'Copiar';

  @override
  String get edit => 'Editar';

  @override
  String get signOut => 'Cerrar sesión';

  @override
  String get online => 'EN LÍNEA';

  @override
  String get offline => 'DESCONECTADO';

  @override
  String get searchHint => 'Buscar packs, series, creadores o etiquetas...';

  @override
  String get refresh => 'Actualizar';

  @override
  String get share => 'Compartir';

  @override
  String get unmount => 'Desmontar';

  @override
  String get unmounting => 'Desmontando...';

  @override
  String get close => 'Cerrar';

  @override
  String get back => 'Volver';

  @override
  String get shelfTrending => 'Tendencias';

  @override
  String get shelfTopRated => 'Mejor valorados';

  @override
  String get shelfNewDrops => 'Novedades';

  @override
  String get shelfSeries => 'Series';

  @override
  String get shelfAll => 'Todo';

  @override
  String get mediaAll => 'Todos los medios';

  @override
  String get mediaMusic => 'Música';

  @override
  String get mediaMovies => 'Películas';

  @override
  String get filterTrusted => 'Confiables';

  @override
  String get filterAllTags => 'Todas las etiquetas';

  @override
  String get heroFeaturedSeries => 'SERIE DESTACADA';

  @override
  String get heroFeaturedDrop => 'LANZAMIENTO DESTACADO';

  @override
  String get heroStorefrontBadge => 'MERCADO DIRECTO DE CREADORES';

  @override
  String get heroDefaultHeadline => 'MEDIOS DIRECTO DEL CREADOR';

  @override
  String get heroDefaultSubtitle =>
      'Cero alojamiento central. Escucha avances, compra directo y sé dueño de tus archivos.';

  @override
  String get heroPreview => 'Avance';

  @override
  String get heroInspect => 'Inspeccionar';

  @override
  String get heroVisitStore => 'Visitar tienda';

  @override
  String get railLiveStoresTitle => 'TIENDAS EN VIVO AHORA';

  @override
  String get railFeaturedDropsTitle => 'LANZAMIENTOS DESTACADOS';

  @override
  String get railNewReleasesTitle => 'NUEVOS LANZAMIENTOS';

  @override
  String get railSeriesTitle => 'SERIES DE CREADORES';

  @override
  String get browseCatalogTitle => 'EXPLORAR CATÁLOGO';

  @override
  String get seeAll => 'Ver todo';

  @override
  String get liveStoresHeader => 'TIENDAS EN VIVO';

  @override
  String get liveStoresSubtitle =>
      'Creadores compartiendo en directo ahora mismo, directo del creador.';

  @override
  String get liveStoresEmpty =>
      'No hay tiendas en vivo en este momento. Abre Publicar pack para transmitir.';

  @override
  String get storeLiveBadge => 'EN VIVO';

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
      'Directo del creador • Tú eres dueño de tus datos';

  @override
  String get storefrontCatalogHeading => 'PACKS MONTADOS';

  @override
  String get storefrontSeriesHeading => 'SERIES DE ESTE CREADOR';

  @override
  String get storefrontEmptyCatalog =>
      'La tienda de este creador está abierta, sin packs montados ahora.';

  @override
  String get packOwnershipBadge =>
      'Tus archivos son tuyos — Directo del creador';

  @override
  String get packDetailsTitle => 'Detalles del pack';

  @override
  String get seriesDetailsTitle => 'Detalles de la serie';

  @override
  String get packTracklistTitle => 'LISTA DE PISTAS';

  @override
  String get packCreatorNotesTitle => 'NOTAS DEL CREADOR';

  @override
  String get packTagsTitle => 'ETIQUETAS';

  @override
  String get packBuyFull => 'Comprar pack completo';

  @override
  String get packPlayFull => 'Reproducir pack completo';

  @override
  String get packOpenInLibrary => 'Abrir en biblioteca';

  @override
  String get packRestoreToLibrary => 'Restaurar en biblioteca';

  @override
  String get packPreview30s => 'Avance (30s)';

  @override
  String get packWatchTrailer60s => 'Ver vista previa (2m)';

  @override
  String get packCopyShareUrl => 'Copiar enlace';

  @override
  String get packYourUpload => 'Tu publicación';

  @override
  String get packOwned => 'Comprado';

  @override
  String get packCreatorAccess => 'Acceso creador';

  @override
  String get packInLibrary => 'En biblioteca';

  @override
  String get packPlay => 'Reproducir';

  @override
  String get packBuy => 'Comprar';

  @override
  String get packStore => 'Tienda';

  @override
  String get packLocked => 'Bloqueado';

  @override
  String get followSeries => 'Seguir serie';

  @override
  String get followingSeries => 'Siguiendo';

  @override
  String get discoverEmptyNoStores =>
      'No hay tiendas en línea ahora. Abre Publicar pack en otro nodo para publicar.';

  @override
  String get discoverEmptyNoMatches =>
      'Ningún pack coincide con los filtros o búsqueda activos.';

  @override
  String get storeOpenLabel => 'TIENDA ABIERTA  (Presencia en vivo)';

  @override
  String get storeClosedLabel => 'TIENDA CERRADA';

  @override
  String get openStoreBtn => 'ABRIR TIENDA';

  @override
  String get closeStoreBtn => 'CERRAR TIENDA';

  @override
  String get updatingLabel => 'Actualizando...';

  @override
  String mountedPacksHeading(int count) {
    return 'Packs montados ($count)';
  }

  @override
  String get noPacksMountedYet => 'Aún no hay packs montados.';

  @override
  String get mountPackBtn => 'Montar pack';

  @override
  String get packUnmountedNotice =>
      'Pack desmontado manteniendo tu tienda abierta.';

  @override
  String get settingsProfileHeading => 'Perfil y configuración del nodo';

  @override
  String get settingsControlPlaneHeading => 'Plano de control y almacenamiento';

  @override
  String get settingsWalletHeading => 'Cartera y recarga';

  @override
  String get settingsLanguageHeading => 'Idioma y región';

  @override
  String get settingsLanguageSubtitle =>
      'Cambia el idioma de la aplicación al instante sin reiniciar.';

  @override
  String get settingsLanguageLabel => 'Idioma de pantalla';

  @override
  String get settingsPayWithPaystack => 'Pagar con Paystack';

  @override
  String get settingsSaveHandle => 'Guardar alias';

  @override
  String get sessionResetNotice =>
      'Sesión restablecida — inicia sesión de nuevo.';

  @override
  String get spotlightTitle => 'LISTAS SPOTLIGHT';

  @override
  String get spotlightUpdatedLive => 'EN VIVO';

  @override
  String get spotlightSongsTab => 'Canciones (Top 20)';

  @override
  String get spotlightMoviesTab => 'Películas (Top 10)';

  @override
  String get spotlightHostedBadge => 'KAARBIT HOSTED';

  @override
  String get spotlightEmpty =>
      'Aún no hay entradas en Spotlight. Guarda en favoritos o reproduce avances.';

  @override
  String get spotlightRankMeterTitle => 'RANGO SPOTLIGHT Y HOSTING GRATIS';

  @override
  String get copySpotlightLink => 'Copiar enlace Spotlight';

  @override
  String get celebrationSaveCard => 'Guardar tarjeta (PNG)';

  @override
  String get celebrationDismiss => 'Continuar';

  @override
  String get payoutBankStatusVerified => 'VERIFICADA';

  @override
  String get payoutBankStatusNeedsUpdate => 'REQUIERE ACTUALIZACIÓN';

  @override
  String get payoutVerifyBankBtn => 'Verificar cuenta bancaria';

  @override
  String get payoutRequestBtn => 'Solicitar pago automático';

  @override
  String get spotlightViewFullChart => 'Ver lista completa';

  @override
  String get spotlightFullChartSubtitle =>
      'Clasificaciones en vivo por demanda en KAARBIT. Escucha avances, guarda o explora.';
}
