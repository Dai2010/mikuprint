import 'dart:math' as math;
import 'dart:ui';

import '../models/paper.dart';
import '../models/print_options.dart';

/// 拼版：把 N 个源页摆到一张纸上。
///
/// 只做几何，不碰像素 —— 预览与出墨都调同一套结果，保证「看到的就是打出来的」。
class SheetLayout {
  /// 标准安全边距（毫米）：略大于常见打印机的 4.23 mm 硬件不可打印区，
  /// 避免内容贴边被硬件裁切，并让预览与实打边距保持一致。
  static const double standardMarginMm = 5.0;

  /// 计算当前画布宽度对应的单边安全边距像素。
  static double marginPx(PaperSize paper, int canvasWidthPx, MarginMode mode) {
    if (mode == MarginMode.borderless || canvasWidthPx <= 0) return 0.0;
    return standardMarginMm * canvasWidthPx / paper.widthMm;
  }

  /// 计算整张纸去除边距后的可打印内容区域。
  static Rect contentArea(Size sheetPx, PaperSize paper, MarginMode mode) {
    final m = marginPx(paper, sheetPx.width.round(), mode);
    final w = (sheetPx.width - 2 * m).clamp(1.0, sheetPx.width);
    final h = (sheetPx.height - 2 * m).clamp(1.0, sheetPx.height);
    return Rect.fromLTWH(m, m, w, h);
  }

  /// 每面页数 → (列, 行)。顺序与网格一致：从左到右、从上到下。
  static (int, int) gridFor(int count) {
    switch (count) {
      case 2:
        return (1, 2);
      case 4:
        return (2, 2);
      case 6:
        return (2, 3);
      case 9:
        return (3, 3);
      default:
        return (1, 1);
    }
  }

  /// 把 [area] 均分成 count 个格子，支持格子间距 [gutter]。
  static List<Rect> cells(Rect area, int count, {double gutter = 0}) {
    if (count <= 1) return [area];
    final (cols, rows) = gridFor(count);
    final g = gutter < 0 ? 0.0 : gutter;
    final w = ((area.width - g * (cols - 1)) / cols).clamp(1.0, area.width);
    final h = ((area.height - g * (rows - 1)) / rows).clamp(1.0, area.height);
    final out = <Rect>[];
    for (var r = 0; r < rows; r++) {
      for (var c = 0; c < cols; c++) {
        if (out.length >= count) break;
        out.add(Rect.fromLTWH(
          area.left + c * (w + g),
          area.top + r * (h + g),
          w,
          h,
        ));
      }
    }
    return out;
  }

  /// 等比放进 cell 并居中，留 [inset] 的边距。
  static Rect fit(Size src, Rect cell, {double inset = 0}) {
    final box = cell.deflate(inset);
    if (src.width <= 0 || src.height <= 0) return box;
    final scale = math.min(box.width / src.width, box.height / src.height);
    final w = src.width * scale;
    final h = src.height * scale;
    return Rect.fromLTWH(
      box.left + (box.width - w) / 2,
      box.top + (box.height - h) / 2,
      w,
      h,
    );
  }

  /// 按指定缩放模式把源内容摆进 [cell]。
  ///
  /// - [ScaleMode.fit]：完整等比适应，不裁切。
  /// - [ScaleMode.fill]：等比铺满并居中，超出部分由调用方按 [cell] 裁切。
  /// - [ScaleMode.actual]：当有 PDF 物理点尺寸 [srcPt] 时按 1:1 物理尺寸居中；
  ///   无物理尺寸的图片退回适应模式，避免按未知 DPI 缩成极小图。
  static Rect place({
    required Size srcPx,
    required Rect cell,
    required ScaleMode mode,
    Size? srcPt,
    PaperSize? paper,
    double? sheetWidthPx,
    double inset = 0,
  }) {
    final box = cell.deflate(inset);
    if (srcPx.width <= 0 || srcPx.height <= 0) return box;

    switch (mode) {
      case ScaleMode.fit:
        return fit(srcPx, cell, inset: inset);
      case ScaleMode.fill:
        final scale = math.max(box.width / srcPx.width, box.height / srcPx.height);
        final w = srcPx.width * scale;
        final h = srcPx.height * scale;
        return Rect.fromLTWH(
          box.left + (box.width - w) / 2,
          box.top + (box.height - h) / 2,
          w,
          h,
        );
      case ScaleMode.actual:
        if (srcPt != null &&
            paper != null &&
            sheetWidthPx != null &&
            srcPt.width > 0 &&
            srcPt.height > 0 &&
            paper.widthPt > 0) {
          final pxPerPt = sheetWidthPx / paper.widthPt;
          final w = srcPt.width * pxPerPt;
          final h = srcPt.height * pxPerPt;
          return Rect.fromLTWH(
            box.left + (box.width - w) / 2,
            box.top + (box.height - h) / 2,
            w,
            h,
          );
        }
        return fit(srcPx, cell, inset: inset);
    }
  }
}
