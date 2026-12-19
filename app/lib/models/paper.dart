/// 纸型表：内部 id → 显示名 → 尺寸（单位 1/300 英寸，与 PWG/URF 栅格同口径）。
///
/// 尺寸只取设备自述之外的通用集合；真正的可用列表由设备能力决定，
/// 这里给的是「机身和光栅都能表达」的那一层。
enum PaperSize {
  a4('A4', 2480, 3508, 210.0, 297.0),
  a5('A5', 1748, 2480, 148.0, 210.0),
  a6('A6', 1240, 1748, 105.0, 148.0),
  b5('B5', 2150, 3035, 182.0, 257.0),
  letter('Letter', 2550, 3300, 215.9, 279.4),
  legal('Legal', 2550, 4200, 215.9, 355.6);

  /// 纵向尺寸，单位 1/300 英寸。
  final int width300;
  final int height300;

  /// 物理宽高，单位毫米。
  final double widthMm;
  final double heightMm;

  final String label;

  const PaperSize(
    this.label,
    this.width300,
    this.height300,
    this.widthMm,
    this.heightMm,
  );

  /// 指定分辨率下的像素宽高（纵向）。
  int pxWidth(int dpi) => (width300 * dpi) ~/ 300;
  int pxHeight(int dpi) => (height300 * dpi) ~/ 300;

  /// 物理宽高，单位 PostScript 点（1 pt = 1/72 英寸）。
  double get widthPt => widthMm * 72.0 / 25.4;
  double get heightPt => heightMm * 72.0 / 25.4;

  /// 检查 PDF 页面物理尺寸（单位 pt）是否与本纸型一致（而非仅看宽高比）。
  bool matchesPdfSize(double wPt, double hPt, {double toleranceMm = 4.0}) {
    final wMm = wPt * 25.4 / 72.0;
    final hMm = hPt * 25.4 / 72.0;
    return (wMm - widthMm).abs() <= toleranceMm &&
        (hMm - heightMm).abs() <= toleranceMm;
  }

  /// 对应的 IPP/PWG 媒体名，与 wprint 媒体表与设备自述一致。
  String get ippMediaName => switch (this) {
        PaperSize.a4 => 'iso_a4_210x297mm',
        PaperSize.a5 => 'iso_a5_148x210mm',
        PaperSize.a6 => 'iso_a6_105x148mm',
        PaperSize.b5 => 'jis_b5_182x257mm',
        PaperSize.letter => 'na_letter_8.5x11in',
        PaperSize.legal => 'na_legal_8.5x14in',
      };

  /// 设备没报媒体列表时按支持处理，避免把选项全禁掉。
  bool supportedBy(List<String> mediaSizes) =>
      mediaSizes.isEmpty || mediaSizes.contains(ippMediaName);

  PaperSize? forPrinter(List<String> sizes, String mediaDefault) {
    if (sizes.isNotEmpty && supportedBy(sizes)) return this;
    for (final name in [mediaDefault, ...sizes]) {
      if (sizes.isNotEmpty && !sizes.contains(name)) continue;
      for (final paper in PaperSize.values) {
        if (paper.ippMediaName == name) return paper;
      }
    }
    return sizes.isEmpty && mediaDefault.isEmpty ? this : null;
  }

  /// 打印时 PWG 页头用的宽高比，便于核对。
  double get aspect => width300 / height300;
}
