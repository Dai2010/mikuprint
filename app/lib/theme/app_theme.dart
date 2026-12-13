import 'package:flutter/material.dart';

/// 取自样例截图：纯黑底 + 蓝灰顶栏 + 深灰卡片。
class KamiColors {
  static const bg = Color(0xFF000000);
  static const appBar = Color(0xFF252C48);
  static const card = Color(0xFF14161F);
  static const cardSelected = Color(0xFF303857);
  static const primary = Color(0xFF6E85F7);
  static const divider = Color(0xFF1F222D);
  static const textSecondary = Color(0xFFB0B5C6);
  static const warn = Color(0xFFFFB300);
  static const danger = Color(0xFFE5534B);
}

ThemeData buildKamiTheme() {
  return ThemeData(
    useMaterial3: true,
    brightness: Brightness.dark,
    scaffoldBackgroundColor: KamiColors.bg,
    appBarTheme: const AppBarTheme(
      backgroundColor: KamiColors.appBar,
      foregroundColor: Colors.white,
      elevation: 0,
      centerTitle: false,
    ),
    colorScheme: const ColorScheme.dark(
      primary: KamiColors.primary,
      surface: KamiColors.card,
    ),
    dividerColor: KamiColors.divider,
    listTileTheme: const ListTileThemeData(
      textColor: Colors.white,
      iconColor: KamiColors.textSecondary,
    ),
  );
}
