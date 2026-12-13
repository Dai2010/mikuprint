/// eSCL ScannerCapabilities 的摘要，与 core 的 kp_scanner_caps_t 对应。
class ScannerCaps {
  final bool hasPlaten;
  final bool hasAdfSimplex;
  final bool hasAdfDuplex;
  final bool hasRgb;
  final bool hasGray;
  final bool hasBw;

  /// 扫描区域，单位 1/300 英寸（A4 = 2480 x 3508）。
  final int maxWidth;
  final int maxHeight;
  final List<int> resolutions;

  const ScannerCaps({
    this.hasPlaten = false,
    this.hasAdfSimplex = false,
    this.hasAdfDuplex = false,
    this.hasRgb = true,
    this.hasGray = true,
    this.hasBw = true,
    this.maxWidth = 2480,
    this.maxHeight = 3508,
    this.resolutions = const [150, 300],
  });

  bool get hasAdf => hasAdfSimplex || hasAdfDuplex;

  List<ScanSource> get sources => [
        if (hasPlaten) ScanSource.platen,
        if (hasAdfSimplex) ScanSource.adf,
        if (hasAdfDuplex) ScanSource.adfDuplex,
      ];

  List<ScanColor> get colors => [
        if (hasRgb) ScanColor.rgb,
        if (hasGray) ScanColor.gray,
        if (hasBw) ScanColor.bw,
      ];

  /// 当前输入源的提示。
  String hintFor(ScanSource s) {
    switch (s) {
      case ScanSource.platen:
        return '把纸放到玻璃板上，一次一页';
      case ScanSource.adf:
        return '送稿器会自动连续扫描，直到没纸';
      case ScanSource.adfDuplex:
        return '送稿器自动双面连续扫描，直到没纸';
    }
  }

  ScanSource sourceOr(ScanSource s) {
    final list = sources;
    if (list.isEmpty) return ScanSource.platen;
    return list.contains(s) ? s : list.first;
  }

  ScanColor colorOr(ScanColor c) {
    final list = colors;
    if (list.isEmpty) return ScanColor.rgb;
    return list.contains(c) ? c : list.first;
  }
}

enum ScanSource {
  platen(0, '平板'),
  adf(1, '送稿器'),
  adfDuplex(2, '送稿器双面');

  final int code;
  final String label;
  const ScanSource(this.code, this.label);

  bool get isFeeder => this != ScanSource.platen;
}

enum ScanColor {
  rgb(0, '彩色'),
  gray(1, '灰度'),
  bw(2, '黑白');

  final int code;
  final String label;
  const ScanColor(this.code, this.label);
}
