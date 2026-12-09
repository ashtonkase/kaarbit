import 'package:material_ui/material_ui.dart';

class KaarbitTheme {
  KaarbitTheme._();

  static const String displayFontFamily = 'BarlowCondensed';
  static const String bodyFontFamily = 'NotoSans';

  // Calm Midnight-Navy Web Storefront Surfaces (Screenshot 2026-12-08 164050.png)
  static const Color canvas = Color(0xFF0A0F1A);
  static const Color canvasDeep = Color(0xFF0B1120);
  static const Color surface = Color(0xFF111827);
  static const Color card = Color(0xFF131C2E);
  static const Color elevated = Color(0xFF1E293B);
  static const Color elevatedHover = Color(0xFF243047);
  static const Color scrubberFill = Color(0xFF3B82F6);
  static const Color chipUnselected = Color(0xFF131C2E);
  static const Color chipSelected = Color(0xFF2563EB);

  // Crisp Soft-White Typography & Subtle Translucent Slate Borders
  static const Color textPrimary = Color(0xFFF8FAFC);
  static const Color textMuted = Color(0xFF94A3B8);
  static const Color textOnAccent = Color(0xFFFFFFFF);
  static const Color hairlineSoft = Color(0xFF1F2937);
  static const Color border = Color(0xFF1F2937);
  static const Color hairline = Color(0xFF243047);
  static const Color activeBorder = Color(0xFF3B82F6);
  static const Color hoverGlow = Color(0x383B82F6);
  static const Color editorialBorder = Color(0xFF243047);

  // Primary Royal Blue Accents & Secondary Soft-Navy Tag/Reputation Pills
  static const Color accent = Color(0xFF2563EB);
  static const Color accentHover = Color(0xFF3B82F6);
  static const Color accentPressed = Color(0xFF1D4ED8);
  static const Color calmBlue = Color(0xFF3B82F6);
  static const Color tagBg = Color(0xFF172554);
  static const Color tagBgSubtle = Color(0xFF1E293B);
  static const Color tagText = Color(0xFF60A5FA);

  // Owned / Live Emerald Green & Semantic Accents
  static const Color ownedGreen = Color(0xFF10B981);
  static const Color ownedGreenDark = Color(0xFF059669);
  static const Color ownedTintBg = Color(0xFF064E3B);
  static const Color ownedTintText = Color(0xFF34D399);
  static const Color creatorCyan = Color(0xFF60A5FA);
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

  /// Calm, legible upright navigation typography for effortless desktop scanning.
  static TextStyle editorialNav({
    double fontSize = 13.5,
    double letterSpacing = 0.3,
    double height = 1.2,
    Color color = textPrimary,
  }) {
    return TextStyle(
      fontFamily: bodyFontFamily,
      color: color,
      fontSize: fontSize,
      fontWeight: FontWeight.w600,
      fontStyle: FontStyle.normal,
      letterSpacing: letterSpacing,
      height: height,
    );
  }

  /// Calm, spacious section header.
  static TextStyle editorialSection({
    double fontSize = 20,
    double letterSpacing = -0.3,
    Color color = textPrimary,
  }) {
    return TextStyle(
      fontFamily: displayFontFamily,
      color: color,
      fontSize: fontSize,
      fontWeight: FontWeight.w700,
      letterSpacing: letterSpacing,
      height: 1.05,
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

  /// Crisp Royal Blue (#2563EB) CTA button with crisp white (#FFFFFF) text.
  static ButtonStyle primaryCtaStyle({
    EdgeInsetsGeometry padding =
        const EdgeInsets.symmetric(horizontal: 18, vertical: 12),
    double radius = 8,
  }) {
    return ButtonStyle(
      backgroundColor: WidgetStateProperty.resolveWith<Color?>((states) {
        if (states.contains(WidgetState.disabled)) {
          return elevated;
        }
        if (states.contains(WidgetState.pressed)) {
          return accentPressed;
        }
        if (states.contains(WidgetState.hovered)) {
          return accentHover;
        }
        return accent;
      }),
      foregroundColor: WidgetStateProperty.resolveWith<Color?>((states) {
        if (states.contains(WidgetState.disabled)) {
          return textMuted.withValues(alpha: 0.6);
        }
        return textOnAccent;
      }),
      elevation: const WidgetStatePropertyAll<double>(0),
      padding: WidgetStatePropertyAll<EdgeInsetsGeometry>(padding),
      shape: WidgetStatePropertyAll<OutlinedBorder>(
        RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(radius),
        ),
      ),
      textStyle: const WidgetStatePropertyAll<TextStyle>(
        TextStyle(
          fontFamily: bodyFontFamily,
          fontWeight: FontWeight.w700,
          letterSpacing: 0.3,
        ),
      ),
    );
  }

  /// Calm elevated navy secondary CTA style for banner/toolbar contrast.
  static ButtonStyle darkOnCreamStyle({
    EdgeInsetsGeometry padding =
        const EdgeInsets.symmetric(horizontal: 18, vertical: 12),
    double radius = 8,
  }) {
    return ElevatedButton.styleFrom(
      backgroundColor: elevated,
      foregroundColor: textPrimary,
      elevation: 0,
      padding: padding,
      side: const BorderSide(color: hairline),
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(radius),
      ),
      textStyle: const TextStyle(
        fontFamily: bodyFontFamily,
        fontWeight: FontWeight.w700,
        letterSpacing: 0.3,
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
      primary: accent,
      onPrimary: textOnAccent,
      secondary: tagBg,
      onSecondary: tagText,
      surface: surface,
      onSurface: textPrimary,
      error: dangerRed,
      onError: textOnAccent,
      outline: border,
      outlineVariant: hairline,
    );

    final primaryButtonBg = WidgetStateProperty.resolveWith<Color?>((states) {
      if (states.contains(WidgetState.disabled)) {
        return elevated;
      }
      if (states.contains(WidgetState.pressed)) {
        return accentPressed;
      }
      if (states.contains(WidgetState.hovered)) {
        return accentHover;
      }
      return accent;
    });

    final primaryButtonFg = WidgetStateProperty.resolveWith<Color?>((states) {
      if (states.contains(WidgetState.disabled)) {
        return textMuted.withValues(alpha: 0.55);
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
        cursorColor: accentHover,
        selectionColor: tagBg,
        selectionHandleColor: accentHover,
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
          borderRadius: BorderRadius.circular(16),
          side: const BorderSide(color: border),
        ),
      ),
      dialogTheme: DialogThemeData(
        backgroundColor: surface,
        surfaceTintColor: Colors.transparent,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(16),
          side: const BorderSide(color: border, width: 1.0),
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
              fontSize: 11,
              fontWeight: FontWeight.w700,
            );
          }
          return const TextStyle(
            fontFamily: bodyFontFamily,
            color: textMuted,
            fontSize: 11,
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
        padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 8),
      ),
      sliderTheme: SliderThemeData(
        activeTrackColor: scrubberFill,
        inactiveTrackColor: elevated,
        thumbColor: textPrimary,
        overlayColor: accentHover.withValues(alpha: 0.18),
        disabledActiveTrackColor: card,
        disabledInactiveTrackColor: surface,
        disabledThumbColor: textMuted.withValues(alpha: 0.4),
      ),
      progressIndicatorTheme: const ProgressIndicatorThemeData(
        color: accentHover,
        linearTrackColor: elevated,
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
            return accent;
          }
          return card;
        }),
        trackOutlineColor: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return accent;
          }
          return border;
        }),
      ),
      checkboxTheme: CheckboxThemeData(
        fillColor: WidgetStateProperty.resolveWith((states) {
          if (states.contains(WidgetState.selected)) {
            return accent;
          }
          return Colors.transparent;
        }),
        checkColor: const WidgetStatePropertyAll<Color>(textOnAccent),
        side: const BorderSide(color: hairline, width: 1.5),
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
          borderSide: const BorderSide(color: accentHover, width: 1.5),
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
