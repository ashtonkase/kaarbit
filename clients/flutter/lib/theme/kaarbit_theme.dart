import 'package:material_ui/material_ui.dart';

class KaarbitTheme {
  KaarbitTheme._();

  static const String displayFontFamily = 'BarlowCondensed';
  static const String bodyFontFamily = 'NotoSans';

  // Neutral Dark Gray Surfaces (Strict: zero blue tint, zero harsh pure white)
  static const Color canvas = Color(0xFF0E1012);
  static const Color surface = Color(0xFF141619);
  static const Color card = Color(0xFF1B1E23);
  static const Color elevated = Color(0xFF262A31);
  static const Color elevatedHover = Color(0xFF2F343D);
  static const Color scrubberFill = Color(0xFFF4EEDB);
  static const Color chipUnselected = Color(0xFF1B1E23);
  static const Color chipSelected = Color(0xFFF4EEDB);

  // Warm Mayonnaise Accents & Typography
  static const Color textPrimary = Color(0xFFF4EEDB);
  static const Color textMuted = Color(0xFFB8B2A2);
  static const Color textOnAccent = Color(0xFF0E1012);
  static const Color hairlineSoft = Color(0x1AF4EEDB); // #F4EEDB @ 10% opacity
  static const Color border = Color(0x1FF4EEDB); // #F4EEDB @ ~12% opacity
  static const Color hairline = Color(0x24F4EEDB); // #F4EEDB @ ~14% opacity
  static const Color activeBorder = Color(0x73F4EEDB); // #F4EEDB @ 45% opacity
  static const Color hoverGlow = Color(0x73F4EEDB); // #F4EEDB @ 45% opacity
  static const Color editorialBorder = Color(0xFFF4EEDB); // Solid 1.5px editorial border

  // Semantic aliases (zero blue)
  static const Color accent = elevated;
  static const Color accentHover = textPrimary;

  static const Color ownedGreen = Color(0xFF34D399);
  static const Color creatorCyan = textPrimary;
  static const Color warningAmber = Color(0xFFF59E0B);
  static const Color dangerRed = Color(0xFFEF4444);

  /// Paula Scher editorial display headline: monumental, tightly-tracked condensed Warm Mayonnaise.
  static TextStyle editorialDisplay({
    double fontSize = 38,
    double letterSpacing = -1.5,
    double height = 0.94,
    Color color = textPrimary,
    FontStyle fontStyle = FontStyle.normal,
  }) {
    return TextStyle(
      fontFamily: displayFontFamily,
      color: color,
      fontSize: fontSize,
      fontWeight: FontWeight.w800,
      fontStyle: fontStyle,
      letterSpacing: letterSpacing,
      height: height,
    );
  }

  /// Bold condensed uppercase italic/slanted sidebar navigation type.
  static TextStyle editorialNav({
    double fontSize = 19,
    double letterSpacing = -0.6,
    double height = 0.96,
    Color color = textPrimary,
  }) {
    return TextStyle(
      fontFamily: displayFontFamily,
      color: color,
      fontSize: fontSize,
      fontWeight: FontWeight.w800,
      fontStyle: FontStyle.italic,
      letterSpacing: letterSpacing,
      height: height,
    );
  }

  /// Tightly-tracked bold editorial section header for Netflix/Steam rails & views.
  static TextStyle editorialSection({
    double fontSize = 22,
    double letterSpacing = -0.8,
    Color color = textPrimary,
  }) {
    return TextStyle(
      fontFamily: displayFontFamily,
      color: color,
      fontSize: fontSize,
      fontWeight: FontWeight.w800,
      letterSpacing: letterSpacing,
      height: 0.98,
    );
  }

  /// Crisp editorial kicker / eyebrow label.
  static TextStyle editorialKicker({
    double fontSize = 10,
    Color color = textMuted,
    double letterSpacing = 1.8,
  }) {
    return TextStyle(
      fontFamily: bodyFontFamily,
      color: color,
      fontSize: fontSize,
      fontWeight: FontWeight.w800,
      letterSpacing: letterSpacing,
    );
  }

  /// Clean tabular numerals for prices, balances, and counts.
  static TextStyle tabularMetric({
    double fontSize = 15,
    FontWeight fontWeight = FontWeight.w800,
    Color color = textPrimary,
  }) {
    return TextStyle(
      fontFamily: bodyFontFamily,
      color: color,
      fontSize: fontSize,
      fontWeight: fontWeight,
      fontFeatures: const <FontFeature>[FontFeature.tabularFigures()],
    );
  }

  /// High-contrast Warm Mayonnaise CTA button with dark #0E1012 text.
  static ButtonStyle primaryCtaStyle({
    EdgeInsetsGeometry padding =
        const EdgeInsets.symmetric(horizontal: 18, vertical: 12),
    double radius = 8,
  }) {
    return ElevatedButton.styleFrom(
      backgroundColor: textPrimary,
      foregroundColor: textOnAccent,
      elevation: 0,
      padding: padding,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(radius),
      ),
      textStyle: const TextStyle(
        fontFamily: displayFontFamily,
        fontWeight: FontWeight.w800,
        letterSpacing: 0.4,
      ),
    );
  }

  /// Dark #0E1012 block CTA for placement on Warm Mayonnaise banners.
  static ButtonStyle darkOnCreamStyle({
    EdgeInsetsGeometry padding =
        const EdgeInsets.symmetric(horizontal: 18, vertical: 12),
    double radius = 8,
  }) {
    return ElevatedButton.styleFrom(
      backgroundColor: canvas,
      foregroundColor: textPrimary,
      elevation: 0,
      padding: padding,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(radius),
      ),
      textStyle: const TextStyle(
        fontFamily: displayFontFamily,
        fontWeight: FontWeight.w800,
        letterSpacing: 0.4,
      ),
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
      primary: textPrimary,
      onPrimary: textOnAccent,
      secondary: elevated,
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
        return textMuted;
      }
      if (states.contains(WidgetState.hovered)) {
        return const Color(0xFFFAF5E8);
      }
      return textPrimary;
    });

    final primaryButtonFg = WidgetStateProperty.resolveWith<Color?>((states) {
      if (states.contains(WidgetState.disabled)) {
        return textMuted.withValues(alpha: 0.5);
      }
      return textOnAccent;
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
          side: const BorderSide(color: activeBorder, width: 1.2),
        ),
      ),
      popupMenuTheme: PopupMenuThemeData(
        color: card,
        surfaceTintColor: Colors.transparent,
        textStyle: const TextStyle(color: textPrimary, fontFamily: bodyFontFamily),
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(10),
          side: const BorderSide(color: border),
        ),
      ),
      navigationBarTheme: NavigationBarThemeData(
        backgroundColor: surface,
        indicatorColor: elevated,
        iconTheme: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return const IconThemeData(color: textPrimary);
          }
          return const IconThemeData(color: textMuted);
        }),
        labelTextStyle: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return const TextStyle(
              fontFamily: bodyFontFamily,
              color: textPrimary,
              fontSize: 12,
              fontWeight: FontWeight.w700,
            );
          }
          return const TextStyle(
            fontFamily: bodyFontFamily,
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
        checkmarkColor: textOnAccent,
        iconTheme: const IconThemeData(color: textOnAccent),
        elevation: 0,
        pressElevation: 0,
        surfaceTintColor: Colors.transparent,
        side: BorderSide.none,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(999),
        ),
        labelStyle: WidgetStateTextStyle.resolveWith((states) {
          final isSelected = states.contains(WidgetState.selected);
          return TextStyle(
            fontFamily: bodyFontFamily,
            color: isSelected ? textOnAccent : textMuted,
            fontSize: 12,
            fontWeight: isSelected ? FontWeight.w800 : FontWeight.w600,
          );
        }),
        secondaryLabelStyle: const TextStyle(
          fontFamily: bodyFontFamily,
          color: textOnAccent,
          fontSize: 12,
          fontWeight: FontWeight.w800,
        ),
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
      ),
      sliderTheme: SliderThemeData(
        activeTrackColor: scrubberFill,
        inactiveTrackColor: elevated,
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
            return textOnAccent;
          }
          return textMuted;
        }),
        trackColor: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return textPrimary;
          }
          return card;
        }),
        trackOutlineColor: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return textPrimary;
          }
          return border;
        }),
      ),
      checkboxTheme: CheckboxThemeData(
        fillColor: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return textPrimary;
          }
          return Colors.transparent;
        }),
        checkColor: const WidgetStatePropertyAll<Color>(textOnAccent),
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
              return textOnAccent;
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
        hintStyle: const TextStyle(
          fontFamily: bodyFontFamily,
          color: textMuted,
          fontSize: 13.5,
        ),
        labelStyle: const TextStyle(
          fontFamily: bodyFontFamily,
          color: textMuted,
          fontSize: 13.5,
        ),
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
          borderSide: const BorderSide(color: textPrimary, width: 1.5),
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
              borderRadius: BorderRadius.circular(8),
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
              borderRadius: BorderRadius.circular(8),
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
          side: const BorderSide(color: hairline),
          padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 10),
          shape: RoundedRectangleBorder(
            borderRadius: BorderRadius.circular(8),
          ),
        ),
      ),
      textTheme: base.textTheme.apply(
        fontFamily: bodyFontFamily,
        bodyColor: textPrimary,
        displayColor: textPrimary,
      ),
      snackBarTheme: SnackBarThemeData(
        backgroundColor: card,
        contentTextStyle: const TextStyle(
          fontFamily: bodyFontFamily,
          color: textPrimary,
        ),
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(10),
          side: const BorderSide(color: activeBorder),
        ),
        behavior: SnackBarBehavior.floating,
      ),
    );
  }
}
