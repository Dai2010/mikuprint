import 'paper.dart';

enum ColorMode { mono, color }

enum SidesMode { simplex, autoDuplex, manualDuplex }

enum ScaleMode { fit, actual, fill }

enum MarginMode { standard, borderless }

class PrintOptions {
  final ColorMode color;
  final int copies;
  final int pagesPerSheet;
  final SidesMode sides;
  final PaperSize paper;
  final ScaleMode scaleMode;
  final MarginMode marginMode;

  const PrintOptions({
    this.color = ColorMode.mono,
    this.copies = 1,
    this.pagesPerSheet = 1,
    this.sides = SidesMode.simplex,
    this.paper = PaperSize.a4,
    this.scaleMode = ScaleMode.fit,
    this.marginMode = MarginMode.standard,
  });

  PrintOptions copyWith({
    ColorMode? color,
    int? copies,
    int? pagesPerSheet,
    SidesMode? sides,
    PaperSize? paper,
    ScaleMode? scaleMode,
    MarginMode? marginMode,
  }) =>
      PrintOptions(
        color: color ?? this.color,
        copies: copies ?? this.copies,
        pagesPerSheet: pagesPerSheet ?? this.pagesPerSheet,
        sides: sides ?? this.sides,
        paper: paper ?? this.paper,
        scaleMode: scaleMode ?? this.scaleMode,
        marginMode: marginMode ?? this.marginMode,
      );

  String get colorLabel => color == ColorMode.color ? '彩色' : '黑白';
  String get sidesLabel => switch (sides) {
        SidesMode.simplex => '单面',
        SidesMode.autoDuplex => '自动双面',
        SidesMode.manualDuplex => '手动双面',
      };
  String get scaleLabel => switch (scaleMode) {
        ScaleMode.fit => '适应纸张',
        ScaleMode.actual => '实际大小',
        ScaleMode.fill => '铺满整页',
      };
  String get marginLabel =>
      marginMode == MarginMode.borderless ? '无边距' : '标准边距';

  /// 对应 C 核心 KP_SCALE_* 常量。
  int get nativeScaleMode => switch (scaleMode) {
        ScaleMode.fit => 0,
        ScaleMode.actual => 1,
        ScaleMode.fill => 2,
      };

  bool get isBorderless => marginMode == MarginMode.borderless;
}
