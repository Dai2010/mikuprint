import 'dart:ui' show FontFeature;

import 'package:flutter/material.dart';

/// 初音应援色 #39C5BB 作为高亮色，配套的深色底与卡片都往青绿偏。
class MikuColors {
  static const primary = Color(0xFF39C5BB);
  static const primaryDim = Color(0xFF2A8F88);
  static const accentMagenta = Color(0xFFE12885);

  static const bg = Color(0xFF000000);
  static const appBar = Color(0xFF10302F);
  static const card = Color(0xFF0F1717);
  static const cardSelected = Color(0xFF163A39);
  static const surfaceElevated = Color(0xFF142222);
  static const divider = Color(0xFF1B2B2A);
  static const textSecondary = Color(0xFF9FB6B5);

  static const warn = Color(0xFFFFB300);
  static const danger = Color(0xFFE5534B);
  static const ok = Color(0xFF3DD68C);
}

/// 三档圆角：小元素 / 按钮输入 / 卡片与弹窗。
class MikuRadius {
  static const double sm = 8;
  static const double input = 10;
  static const double md = 12;
  static const double lg = 16;
}

class MikuText {
  static const tabular = <FontFeature>[FontFeature.tabularFigures()];
}

/// 按窗口宽度分档，不看设备类型。
class MikuLayout {
  static const double narrow = 600;
  static const double wide = 900;

  static bool isWide(double width) => width >= wide;

  static double contentMaxWidth(double width) {
    if (width >= wide) return 720;
    if (width >= narrow) return 640;
    return double.infinity;
  }
}

ThemeData buildMikuTheme() {
  final mdShape = RoundedRectangleBorder(
    borderRadius: BorderRadius.circular(MikuRadius.md),
  );
  final lgShape = RoundedRectangleBorder(
    borderRadius: BorderRadius.circular(MikuRadius.lg),
  );
  final sheetShape = RoundedRectangleBorder(
    borderRadius: BorderRadius.vertical(top: Radius.circular(MikuRadius.lg)),
  );
  final inputBorder = OutlineInputBorder(
    borderRadius: BorderRadius.circular(MikuRadius.input),
    borderSide: BorderSide.none,
  );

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
    dialogTheme: DialogThemeData(
      backgroundColor: MikuColors.card,
      shape: lgShape,
    ),
    bottomSheetTheme: BottomSheetThemeData(
      backgroundColor: MikuColors.card,
      modalBackgroundColor: MikuColors.card,
      showDragHandle: true,
      dragHandleColor: MikuColors.textSecondary.withOpacity(0.35),
      shape: sheetShape,
    ),
    outlinedButtonTheme: OutlinedButtonThemeData(
      style: OutlinedButton.styleFrom(
        foregroundColor: MikuColors.primary,
        side: const BorderSide(color: MikuColors.primary, width: 1.5),
        shape: mdShape,
      ),
    ),
    filledButtonTheme: FilledButtonThemeData(
      style: FilledButton.styleFrom(
        backgroundColor: MikuColors.primary,
        foregroundColor: Colors.black,
        shape: mdShape,
      ),
    ),
    inputDecorationTheme: InputDecorationThemeData(
      filled: true,
      fillColor: MikuColors.surfaceElevated,
      border: inputBorder,
      enabledBorder: inputBorder.copyWith(
        borderSide: const BorderSide(color: MikuColors.divider),
      ),
      focusedBorder: inputBorder.copyWith(
        borderSide: const BorderSide(color: MikuColors.primary, width: 1.5),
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
