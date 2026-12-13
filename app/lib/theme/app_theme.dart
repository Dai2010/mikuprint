import 'package:flutter/material.dart';

/// 初音应援色 #39C5BB 作为高亮色，配套的深色底与卡片都往青绿偏。
class MikuColors {
  static const primary = Color(0xFF39C5BB);
  static const primaryDim = Color(0xFF2A8F88);

  static const bg = Color(0xFF000000);
  static const appBar = Color(0xFF10302F);
  static const card = Color(0xFF0F1717);
  static const cardSelected = Color(0xFF163A39);
  static const divider = Color(0xFF1B2B2A);
  static const textSecondary = Color(0xFF9FB6B5);

  static const warn = Color(0xFFFFB300);
  static const danger = Color(0xFFE5534B);
  static const ok = Color(0xFF3DD68C);
}

ThemeData buildMikuTheme() {
  return ThemeData(
    useMaterial3: true,
    brightness: Brightness.dark,
    scaffoldBackgroundColor: MikuColors.bg,
    appBarTheme: const AppBarTheme(
      backgroundColor: MikuColors.appBar,
      foregroundColor: Colors.white,
      elevation: 0,
      centerTitle: false,
    ),
    colorScheme: const ColorScheme.dark(
      primary: MikuColors.primary,
      onPrimary: Colors.black,
      secondary: MikuColors.primaryDim,
      surface: MikuColors.card,
      error: MikuColors.danger,
    ),
    dividerColor: MikuColors.divider,
    listTileTheme: const ListTileThemeData(
      textColor: Colors.white,
      iconColor: MikuColors.textSecondary,
    ),
    splashFactory: InkSparkle.splashFactory,
    filledButtonTheme: FilledButtonThemeData(
      style: FilledButton.styleFrom(
        backgroundColor: MikuColors.primary,
        foregroundColor: Colors.black,
      ),
    ),
    progressIndicatorTheme: const ProgressIndicatorThemeData(
      color: MikuColors.primary,
      linearTrackColor: Colors.white24,
    ),
    snackBarTheme: const SnackBarThemeData(
      backgroundColor: MikuColors.cardSelected,
      contentTextStyle: TextStyle(color: Colors.white),
    ),
  );
}
