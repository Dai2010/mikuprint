/// 纸型表：内部 id → 显示名 → 尺寸（单位 1/300 英寸，与 PWG/URF 栅格同口径）。
///
/// 尺寸只取设备自述之外的通用集合；真正的可用列表由设备能力决定，
/// 这里给的是「机身和光栅都能表达」的那一层。
enum PaperSize {
  a4('A4', 2480, 3508),
  a5('A5', 1748, 2480),
  a6('A6', 1240, 1748),
  b5('B5', 2150, 3035),
  letter('Letter', 2550, 3300),
  legal('Legal', 2550, 4200);

  /// 纵向尺寸，单位 1/300 英寸。
  final int width300;
  final int height300;
  final String label;

  const PaperSize(this.label, this.width300, this.height300);

  /// 指定分辨率下的像素宽高（纵向）。
  int pxWidth(int dpi) => (width300 * dpi) ~/ 300;
  int pxHeight(int dpi) => (height300 * dpi) ~/ 300;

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

  /// 打印时 PWG 页头用的宽高比，便于核对。
  double get aspect => width300 / height300;
}
