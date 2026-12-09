import 'dart:ui';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:media_kit/media_kit.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'l10n/app_localizations.dart';
import 'screens/account_screen.dart';
import 'screens/auth_screen.dart';
import 'screens/discover_screen.dart';
import 'screens/library_screen.dart';
import 'screens/live_stores_screen.dart';
import 'screens/manage_series_screen.dart';
import 'screens/payouts_screen.dart';
import 'screens/publish_pack_screen.dart';
import 'screens/relay_screen.dart';
import 'screens/series_screen.dart';
import 'screens/watermark_screen.dart';
import 'services/api_client.dart';
import 'services/notice_store.dart';
import 'services/playback_controller.dart';
import 'state/app_state.dart';
import 'theme/kaarbit_theme.dart';
import 'theme/motion.dart';
import 'widgets/responsive_shell.dart';

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  await SystemChrome.setEnabledSystemUIMode(SystemUiMode.edgeToEdge);
  SystemChrome.setSystemUIOverlayStyle(
    const SystemUiOverlayStyle(
      statusBarColor: Colors.transparent,
      statusBarIconBrightness: Brightness.light,
      statusBarBrightness: Brightness.dark,
      systemNavigationBarColor: Colors.transparent,
      systemNavigationBarIconBrightness: Brightness.light,
      systemNavigationBarContrastEnforced: false,
    ),
  );
  MediaKit.ensureInitialized();

  final prefs = await SharedPreferences.getInstance();
  final api = ApiClient(prefs: prefs);
  final noticeStore = NoticeStore(prefs);
  final playback = PlaybackController(backend: MediaKitPlaybackBackend());
  final appState = AppState(
    api: api,
    noticeStore: noticeStore,
    playback: playback,
    prefs: prefs,
  );
  await appState.initialize();

  runApp(KaarbitApp(appState: appState));
}

class KaarbitApp extends StatefulWidget {
  const KaarbitApp({super.key, required this.appState});

  final AppState appState;

  @override
  State<KaarbitApp> createState() => _KaarbitAppState();
}

class _KaarbitAppState extends State<KaarbitApp> {
  AppLifecycleListener? _lifecycleListener;

  @override
  void initState() {
    super.initState();
    _lifecycleListener = AppLifecycleListener(
      onExitRequested: () async {
        await widget.appState.shutdownLocalNode();
        return AppExitResponse.exit;
      },
    );
  }

  @override
  void dispose() {
    _lifecycleListener?.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final appState = widget.appState;
    return ListenableBuilder(
      listenable: appState,
      builder: (context, _) {
        return MaterialApp(
          title: 'KAARBIT',
          debugShowCheckedModeBanner: false,
          theme: KaarbitTheme.dark(),
          locale: appState.locale,
          localizationsDelegates: const <LocalizationsDelegate<dynamic>>[
            AppLocalizations.delegate,
            ...GlobalMaterialLocalizations.delegates,
          ],
          supportedLocales: AppLocalizations.supportedLocales,
          home: !appState.isAuthenticated
              ? AuthScreen(appState: appState)
              : ResponsiveShell(
                  appState: appState,
                  body: AnimatedSwitcher(
                    duration: KaarbitMotion.pageForwardDuration,
                    reverseDuration: KaarbitMotion.pageReverseDuration,
                    switchInCurve: KaarbitMotion.pageCurve,
                    switchOutCurve: Curves.easeInCubic,
                    transitionBuilder: (child, animation) =>
                        KaarbitMotion.tabTransitionBuilder(
                      child,
                      animation,
                      context,
                    ),
                    child: KeyedSubtree(
                      key: ValueKey<NavTab>(appState.currentTab),
                      child: switch (appState.currentTab) {
                        NavTab.discover => DiscoverScreen(appState: appState),
                        NavTab.liveStores =>
                          LiveStoresScreen(appState: appState),
                        NavTab.series => SeriesScreen(appState: appState),
                        NavTab.library => LibraryScreen(appState: appState),
                        NavTab.publishPack =>
                          PublishPackScreen(appState: appState),
                        NavTab.manageSeries =>
                          ManageSeriesScreen(appState: appState),
                        NavTab.payouts => PayoutsScreen(appState: appState),
                        NavTab.relay => RelayScreen(appState: appState),
                        NavTab.watermarkCheck =>
                          WatermarkScreen(appState: appState),
                        NavTab.settings => AccountScreen(appState: appState),
                      },
                    ),
                  ),
                ),
        );
      },
    );
  }
}
