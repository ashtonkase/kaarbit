import 'package:material_ui/material_ui.dart';

class KaarbitTheme {
  KaarbitTheme._();

  // Neutral Dark Gray Surfaces (zero blue tint)
  static const Color canvas = Color(0xFF0E1012);
  static const Color surface = Color(0xFF15181C);
  static const Color card = Color(0xFF1D2127);
  static const Color elevated = Color(0xFF2C313A);
  static const Color elevatedHover = Color(0xFF373D48);
  static const Color scrubberFill = Color(0xFF3A404C);
  static const Color chipUnselected = Color(0xFF1A1E24);
  static const Color chipSelected = Color(0xFF2E333B);

  // Warm Mayonnaise Accents & Typography (zero harsh pure white)
  static const Color textPrimary = Color(0xFFF4EEDB);
  static const Color textMuted = Color(0xFFB8B2A2);
  static const Color hairlineSoft = Color(0x14F4EEDB); // #F4EEDB @ ~8% opacity
  static const Color border = Color(0x1AF4EEDB); // #F4EEDB @ ~10% opacity
  static const Color hairline = Color(0x1FF4EEDB); // #F4EEDB @ ~12% opacity
  static const Color activeBorder = Color(0x4DF4EEDB); // #F4EEDB @ ~30% opacity
  static const Color hoverGlow = Color(0x66F4EEDB); // #F4EEDB @ ~40% opacity

  // Semantic aliases (dark gray fills, warm mayonnaise foreground highlights)
  static const Color accent = elevated;
  static const Color accentHover = textPrimary;

  static const Color ownedGreen = Color(0xFF10B981);
  static const Color creatorCyan = textPrimary;
  static const Color warningAmber = Color(0xFFF59E0B);
  static const Color dangerRed = Color(0xFFEF4444);

  /// Paula Scher editorial display headline: monumental, tightly-tracked Warm Mayonnaise.
  static TextStyle editorialDisplay({
    double fontSize = 38,
    double letterSpacing = -2.0,
    double height = 0.98,
    Color color = textPrimary,
  }) {
    return TextStyle(
      color: color,
      fontSize: fontSize,
      fontWeight: FontWeight.w900,
      letterSpacing: letterSpacing,
      height: height,
    );
  }

  /// Tightly-tracked bold editorial section header for Netflix-style rails & views.
  static TextStyle editorialSection({
    double fontSize = 20,
    double letterSpacing = -1.2,
    Color color = textPrimary,
  }) {
    return TextStyle(
      color: color,
      fontSize: fontSize,
      fontWeight: FontWeight.w900,
      letterSpacing: letterSpacing,
      height: 1.05,
    );
  }

  /// Crisp editorial kicker / eyebrow label.
  static TextStyle editorialKicker({
    double fontSize = 10.5,
    Color color = textMuted,
  }) {
    return TextStyle(
      color: color,
      fontSize: fontSize,
      fontWeight: FontWeight.w800,
      letterSpacing: 1.4,
    );
  }

  /// Clean tabular numerals for prices, balances, and counts.
  static TextStyle tabularMetric({
    double fontSize = 15,
    FontWeight fontWeight = FontWeight.w800,
    Color color = textPrimary,
  }) {
    return TextStyle(
      color: color,
      fontSize: fontSize,
      fontWeight: fontWeight,
      fontFeatures: const <FontFeature>[FontFeature.tabularFigures()],
    );
  }

  static String formatUsdCents(int cents) {
    final bool negative = cents < 0;
    final int absCents = negative ? -cents : cents;
    final int dollars = absCents ~/ 100;
    final int rem = absCents % 100;
    final String remStr = rem < 10 ? '0$rem' : '$rem';
    return '${negative ? '-' : ''}\$$dollars.$remStr';
  }

  static ThemeData dark() {
    final base = ThemeData.dark(useMaterial3: true);
    const colorScheme = ColorScheme.dark(
      primary: elevated,
      onPrimary: textPrimary,
      secondary: elevatedHover,
      onSecondary: textPrimary,
      surface: surface,
      onSurface: textPrimary,
      error: dangerRed,
      onError: textPrimary,
      outline: border,
      outlineVariant: border,
    );

    final primaryButtonBg = WidgetStateProperty.resolveWith<Color?>((states) {
      if (states.contains(WidgetState.disabled)) {
        return card;
      }
      if (states.contains(WidgetState.pressed)) {
        return scrubberFill;
      }
      if (states.contains(WidgetState.hovered)) {
        return elevatedHover;
      }
      return elevated;
    });

    final primaryButtonFg = WidgetStateProperty.resolveWith<Color?>((states) {
      if (states.contains(WidgetState.disabled)) {
        return textMuted.withValues(alpha: 0.5);
      }
      return textPrimary;
    });

    return base.copyWith(
      colorScheme: colorScheme,
      scaffoldBackgroundColor: canvas,
      canvasColor: canvas,
      cardColor: card,
      dividerColor: border,
      iconTheme: const IconThemeData(color: textPrimary),
      textSelectionTheme: const TextSelectionThemeData(
        cursorColor: textPrimary,
        selectionColor: elevatedHover,
        selectionHandleColor: textPrimary,
      ),
      dividerTheme: const DividerThemeData(
        color: border,
        thickness: 1,
      ),
      appBarTheme: const AppBarTheme(
        backgroundColor: surface,
        foregroundColor: textPrimary,
        elevation: 0,
        surfaceTintColor: Colors.transparent,
      ),
      cardTheme: CardThemeData(
        color: card,
        elevation: 0,
        margin: EdgeInsets.zero,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(14),
          side: const BorderSide(color: border),
        ),
      ),
      dialogTheme: DialogThemeData(
        backgroundColor: surface,
        surfaceTintColor: Colors.transparent,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(16),
          side: const BorderSide(color: border),
        ),
      ),
      popupMenuTheme: PopupMenuThemeData(
        color: card,
        surfaceTintColor: Colors.transparent,
        textStyle: const TextStyle(color: textPrimary),
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(10),
          side: const BorderSide(color: border),
        ),
      ),
      navigationBarTheme: NavigationBarThemeData(
        backgroundColor: surface,
        indicatorColor: chipSelected,
        iconTheme: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return const IconThemeData(color: textPrimary);
          }
          return const IconThemeData(color: textMuted);
        }),
        labelTextStyle: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return const TextStyle(
              color: textPrimary,
              fontSize: 12,
              fontWeight: FontWeight.w600,
            );
          }
          return const TextStyle(
            color: textMuted,
            fontSize: 12,
            fontWeight: FontWeight.w500,
          );
        }),
      ),
      chipTheme: ChipThemeData(
        backgroundColor: chipUnselected,
        selectedColor: chipSelected,
        disabledColor: chipUnselected.withValues(alpha: 0.5),
        showCheckmark: false,
        elevation: 0,
        pressElevation: 0,
        surfaceTintColor: Colors.transparent,
        side: BorderSide.none,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(999),
        ),
        labelStyle: const TextStyle(
          color: textMuted,
          fontSize: 12,
          fontWeight: FontWeight.w500,
        ),
        secondaryLabelStyle: const TextStyle(
          color: textPrimary,
          fontSize: 12,
          fontWeight: FontWeight.w600,
        ),
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
      ),
      sliderTheme: SliderThemeData(
        activeTrackColor: scrubberFill,
        inactiveTrackColor: card,
        thumbColor: textPrimary,
        overlayColor: textPrimary.withValues(alpha: 0.14),
        disabledActiveTrackColor: card,
        disabledInactiveTrackColor: surface,
        disabledThumbColor: textMuted.withValues(alpha: 0.4),
      ),
      progressIndicatorTheme: const ProgressIndicatorThemeData(
        color: textPrimary,
        linearTrackColor: card,
      ),
      switchTheme: SwitchThemeData(
        thumbColor: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return textPrimary;
          }
          return textMuted;
        }),
        trackColor: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return elevated;
          }
          return card;
        }),
        trackOutlineColor: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return activeBorder;
          }
          return border;
        }),
      ),
      checkboxTheme: CheckboxThemeData(
        fillColor: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return elevated;
          }
          return Colors.transparent;
        }),
        checkColor: const WidgetStatePropertyAll<Color>(textPrimary),
        side: const BorderSide(color: activeBorder, width: 1.5),
      ),
      segmentedButtonTheme: SegmentedButtonThemeData(
        style: ButtonStyle(
          backgroundColor: WidgetStateProperty.resolveWith((states) {
            if (states.contains(WidgetState.selected)) {
              return chipSelected;
            }
            return card;
          }),
          foregroundColor: WidgetStateProperty.resolveWith((states) {
            if (states.contains(WidgetState.selected)) {
              return textPrimary;
            }
            return textMuted;
          }),
          side: const WidgetStatePropertyAll<BorderSide>(
            BorderSide(color: border),
          ),
        ),
      ),
      inputDecorationTheme: InputDecorationTheme(
        filled: true,
        fillColor: card,
        hintStyle: const TextStyle(color: textMuted, fontSize: 14),
        labelStyle: const TextStyle(color: textMuted, fontSize: 14),
        prefixIconColor: textMuted,
        suffixIconColor: textMuted,
        contentPadding: const EdgeInsets.symmetric(horizontal: 14, vertical: 12),
        border: OutlineInputBorder(
          borderRadius: BorderRadius.circular(10),
          borderSide: const BorderSide(color: border),
        ),
        enabledBorder: OutlineInputBorder(
          borderRadius: BorderRadius.circular(10),
          borderSide: const BorderSide(color: border),
        ),
        focusedBorder: OutlineInputBorder(
          borderRadius: BorderRadius.circular(10),
          borderSide: const BorderSide(color: activeBorder, width: 1.5),
        ),
      ),
      elevatedButtonTheme: ElevatedButtonThemeData(
        style: ButtonStyle(
          backgroundColor: primaryButtonBg,
          foregroundColor: primaryButtonFg,
          elevation: const WidgetStatePropertyAll<double>(0),
          padding: const WidgetStatePropertyAll<EdgeInsetsGeometry>(
            EdgeInsets.symmetric(horizontal: 16, vertical: 12),
          ),
          shape: WidgetStatePropertyAll<OutlinedBorder>(
            RoundedRectangleBorder(
              borderRadius: BorderRadius.circular(10),
              side: const BorderSide(color: border),
            ),
          ),
        ),
      ),
      filledButtonTheme: FilledButtonThemeData(
        style: ButtonStyle(
          backgroundColor: primaryButtonBg,
          foregroundColor: primaryButtonFg,
          elevation: const WidgetStatePropertyAll<double>(0),
          shape: WidgetStatePropertyAll<OutlinedBorder>(
            RoundedRectangleBorder(
              borderRadius: BorderRadius.circular(10),
            ),
          ),
        ),
      ),
      textButtonTheme: TextButtonThemeData(
        style: TextButton.styleFrom(
          foregroundColor: textPrimary,
        ),
      ),
      outlinedButtonTheme: OutlinedButtonThemeData(
        style: OutlinedButton.styleFrom(
          foregroundColor: textPrimary,
          side: const BorderSide(color: border),
          padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 10),
          shape: RoundedRectangleBorder(
            borderRadius: BorderRadius.circular(10),
          ),
        ),
      ),
      textTheme: base.textTheme.apply(
        bodyColor: textPrimary,
        displayColor: textPrimary,
      ),
      snackBarTheme: SnackBarThemeData(
        backgroundColor: card,
        contentTextStyle: const TextStyle(color: textPrimary),
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(10),
          side: const BorderSide(color: border),
        ),
        behavior: SnackBarBehavior.floating,
      ),
    );
  }
}
