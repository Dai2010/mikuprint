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

  /// 打印时 PWG 页头用的宽高比，便于核对。
  double get aspect => width300 / height300;
}
