// ignore_for_file: deprecated_member_use

// ignore: unused_import
import 'package:intl/intl.dart' as intl;

import 'app_localizations.dart';

// ignore_for_file: type=lint

/// The translations for Portuguese (`pt`).
class AppLocalizationsPt extends AppLocalizations {
  AppLocalizationsPt([String locale = 'pt']) : super(locale);

  @override
  String get appTitle => 'KAARBIT';

  @override
  String get navSectionMain => 'PRINCIPAL';

  @override
  String get navSectionCreator => 'CRIADOR';

  @override
  String get navSectionNode => 'NÓ';

  @override
  String get navDiscover => 'Descobrir';

  @override
  String get navLiveStores => 'Lojas ao vivo';

  @override
  String get navSeries => 'Séries';

  @override
  String get navLibrary => 'Minha biblioteca';

  @override
  String get navPublishPack => 'Publicar pacote';

  @override
  String get navManageSeries => 'Gerenciar séries';

  @override
  String get navPayouts => 'Pagamentos';

  @override
  String get navRelayMode => 'Modo retransmissão';

  @override
  String get navWatermarkCheck => 'Verificar marca';

  @override
  String get navSettingsWallet => 'Configurações e carteira';

  @override
  String get navSettingsShort => 'Ajustes';

  @override
  String get walletBalanceLabel => 'SALDO DA CARTEIRA';

  @override
  String get copyId => 'Copiar ID';

  @override
  String get copy => 'Copiar';

  @override
  String get edit => 'Editar';

  @override
  String get signOut => 'Sair';

  @override
  String get online => 'ONLINE';

  @override
  String get offline => 'OFFLINE';

  @override
  String get searchHint => 'Buscar pacotes, séries, criadores ou tags...';

  @override
  String get refresh => 'Atualizar';

  @override
  String get share => 'Compartilhar';

  @override
  String get unmount => 'Desmontar';

  @override
  String get unmounting => 'Desmontando...';

  @override
  String get close => 'Fechar';

  @override
  String get back => 'Voltar';

  @override
  String get shelfTrending => 'Em alta';

  @override
  String get shelfTopRated => 'Mais bem avaliados';

  @override
  String get shelfNewDrops => 'Novidades';

  @override
  String get shelfSeries => 'Séries';

  @override
  String get shelfAll => 'Todos';

  @override
  String get mediaAll => 'Todas as mídias';

  @override
  String get mediaMusic => 'Música';

  @override
  String get mediaMovies => 'Filmes';

  @override
  String get filterTrusted => 'Confiáveis';

  @override
  String get filterAllTags => 'Todas as tags';

  @override
  String get heroFeaturedSeries => 'SÉRIE EM DESTAQUE';

  @override
  String get heroFeaturedDrop => 'LANÇAMENTO EM DESTAQUE';

  @override
  String get heroStorefrontBadge => 'MERCADO DIRETO DE CRIADORES';

  @override
  String get heroDefaultHeadline => 'MÍDIA DIRETO DO CRIADOR';

  @override
  String get heroDefaultSubtitle =>
      'Zero hospedagem central. Ouça prévias, compre direto e seja dono dos seus arquivos.';

  @override
  String get heroPreview => 'Prévia';

  @override
  String get heroInspect => 'Inspecionar';

  @override
  String get heroVisitStore => 'Visitar loja';

  @override
  String get railLiveStoresTitle => 'LOJAS AO VIVO AGORA';

  @override
  String get railFeaturedDropsTitle => 'LANÇAMENTOS EM DESTAQUE';

  @override
  String get railNewReleasesTitle => 'NOVOS LANÇAMENTOS';

  @override
  String get railSeriesTitle => 'SÉRIES DE CRIADORES';

  @override
  String get browseCatalogTitle => 'EXPLORAR CATÁLOGO';

  @override
  String get seeAll => 'Ver tudo';

  @override
  String get liveStoresHeader => 'LOJAS AO VIVO';

  @override
  String get liveStoresSubtitle =>
      'Criadores transmitindo arquivos ao vivo agora, direto do criador.';

  @override
  String get liveStoresEmpty =>
      'Nenhuma loja ao vivo agora. Abra Publicar pacote para entrar ao vivo.';

  @override
  String get storeLiveBadge => 'AO VIVO';

  @override
  String storePacksCount(int count) {
    String _temp0 = intl.Intl.pluralLogic(
      count,
      locale: localeName,
      other: 'pacotes',
      one: 'pacote',
    );
    return '$count $_temp0';
  }

  @override
  String get storefrontOwnershipTagline =>
      'Direto do criador • Você é dono dos seus dados';

  @override
  String get storefrontCatalogHeading => 'PACOTES MONTADOS';

  @override
  String get storefrontSeriesHeading => 'SÉRIES DESTE CRIADOR';

  @override
  String get storefrontEmptyCatalog =>
      'A loja deste criador está aberta, sem pacotes montados agora.';

  @override
  String get packOwnershipBadge =>
      'Você possui seus arquivos — Direto do criador';

  @override
  String get packDetailsTitle => 'Detalhes do pacote';

  @override
  String get seriesDetailsTitle => 'Detalhes da série';

  @override
  String get packTracklistTitle => 'LISTA DE FAIXAS';

  @override
  String get packCreatorNotesTitle => 'NOTAS DO CRIADOR';

  @override
  String get packTagsTitle => 'TAGS';

  @override
  String get packBuyFull => 'Comprar pacote completo';

  @override
  String get packPlayFull => 'Reproduzir pacote completo';

  @override
  String get packOpenInLibrary => 'Abrir na biblioteca';

  @override
  String get packRestoreToLibrary => 'Restaurar na biblioteca';

  @override
  String get packPreview30s => 'Prévia (30s)';

  @override
  String get packWatchTrailer60s => 'Ver prévia (2m)';

  @override
  String get packCopyShareUrl => 'Copiar link';

  @override
  String get packYourUpload => 'Seu envio';

  @override
  String get packOwned => 'Adquirido';

  @override
  String get packCreatorAccess => 'Acesso do criador';

  @override
  String get packInLibrary => 'Na biblioteca';

  @override
  String get packPlay => 'Tocar';

  @override
  String get packBuy => 'Comprar';

  @override
  String get packStore => 'Loja';

  @override
  String get packLocked => 'Bloqueado';

  @override
  String get followSeries => 'Seguir série';

  @override
  String get followingSeries => 'Seguindo';

  @override
  String get discoverEmptyNoStores =>
      'Nenhuma loja online agora. Abra Publicar pacote em outro nó para publicar.';

  @override
  String get discoverEmptyNoMatches =>
      'Nenhum pacote corresponde aos filtros ou busca ativos.';

  @override
  String get storeOpenLabel => 'LOJA ABERTA  (Presença ao vivo)';

  @override
  String get storeClosedLabel => 'LOJA FECHADA';

  @override
  String get openStoreBtn => 'ABRIR LOJA';

  @override
  String get closeStoreBtn => 'FECHAR LOJA';

  @override
  String get updatingLabel => 'Atualizando...';

  @override
  String mountedPacksHeading(int count) {
    return 'Pacotes montados ($count)';
  }

  @override
  String get noPacksMountedYet => 'Nenhum pacote montado ainda.';

  @override
  String get mountPackBtn => 'Montar pacote';

  @override
  String get packUnmountedNotice =>
      'Pacote desmontado mantendo sua loja aberta.';

  @override
  String get settingsProfileHeading => 'Perfil e configuração do nó';

  @override
  String get settingsControlPlaneHeading => 'Plano de controle e armazenamento';

  @override
  String get settingsWalletHeading => 'Carteira e recarga';

  @override
  String get settingsLanguageHeading => 'Idioma e região';

  @override
  String get settingsLanguageSubtitle =>
      'Altere o idioma do aplicativo imediatamente sem reiniciar.';

  @override
  String get settingsLanguageLabel => 'Idioma de exibição';

  @override
  String get settingsPayWithPaystack => 'Pagar com Paystack';

  @override
  String get settingsSaveHandle => 'Salvar nome';

  @override
  String get sessionResetNotice => 'Sessão redefinida — entre novamente.';

  @override
  String get spotlightTitle => 'PARADAS SPOTLIGHT';

  @override
  String get spotlightUpdatedLive => 'AO VIVO';

  @override
  String get spotlightSongsTab => 'Músicas (Top 20)';

  @override
  String get spotlightMoviesTab => 'Filmes (Top 10)';

  @override
  String get spotlightHostedBadge => 'KAARBIT HOSTED';

  @override
  String get spotlightEmpty =>
      'Nenhuma entrada no Spotlight ainda. Adicione aos favoritos ou reproduza prévias.';

  @override
  String get spotlightRankMeterTitle => 'RANK SPOTLIGHT E HOSPEDAGEM GRÁTIS';

  @override
  String get copySpotlightLink => 'Copiar link Spotlight';

  @override
  String get celebrationSaveCard => 'Salvar cartão (PNG)';

  @override
  String get celebrationDismiss => 'Continuar';

  @override
  String get payoutBankStatusVerified => 'VERIFICADA';

  @override
  String get payoutBankStatusNeedsUpdate => 'PRECISA ATUALIZAR';

  @override
  String get payoutVerifyBankBtn => 'Verificar conta bancária';

  @override
  String get payoutRequestBtn => 'Solicitar pagamento automático';

  @override
  String get spotlightViewFullChart => 'Ver parada completa';

  @override
  String get spotlightFullChartSubtitle =>
      'Rankings ao vivo por demanda no KAARBIT. Ouça prévias, favorite ou explore.';
}
