import 'paper.dart';

enum ColorMode { mono, color }

enum SidesMode { simplex, autoDuplex, manualDuplex }

class PrintOptions {
  final ColorMode color;
  final int copies;
  final int pagesPerSheet;
  final SidesMode sides;
  final PaperSize paper;

  const PrintOptions({
    this.color = ColorMode.mono,
    this.copies = 1,
    this.pagesPerSheet = 1,
    this.sides = SidesMode.simplex,
    this.paper = PaperSize.a4,
  });

  PrintOptions copyWith({
    ColorMode? color,
    int? copies,
    int? pagesPerSheet,
    SidesMode? sides,
    PaperSize? paper,
  }) =>
      PrintOptions(
        color: color ?? this.color,
        copies: copies ?? this.copies,
        pagesPerSheet: pagesPerSheet ?? this.pagesPerSheet,
        sides: sides ?? this.sides,
        paper: paper ?? this.paper,
      );

  String get colorLabel => color == ColorMode.color ? '彩色' : '黑白';
  String get sidesLabel => switch (sides) {
        SidesMode.simplex => '单面',
        SidesMode.autoDuplex => '自动双面',
        SidesMode.manualDuplex => '手动双面',
      };
}
