import 'dart:ui';

/// 拼版：把 N 个源页摆到一张纸上。
///
/// 只做几何，不碰像素 —— 预览与出墨都调同一套结果，保证「看到的就是打出来的」。
class SheetLayout {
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

  /// 把 [area] 均分成 count 个格子。
  static List<Rect> cells(Rect area, int count) {
    if (count <= 1) return [area];
    final (cols, rows) = gridFor(count);
    final w = area.width / cols;
    final h = area.height / rows;
    final out = <Rect>[];
    for (var r = 0; r < rows; r++) {
      for (var c = 0; c < cols; c++) {
        if (out.length >= count) break;
        out.add(Rect.fromLTWH(area.left + c * w, area.top + r * h, w, h));
      }
    }
    return out;
  }

  /// 等比放进 cell 并居中，留 [inset] 的边距。
  static Rect fit(Size src, Rect cell, {double inset = 0}) {
    final box = cell.deflate(inset);
    if (src.width <= 0 || src.height <= 0) return box;
    final scale = (box.width / src.width < box.height / src.height)
        ? box.width / src.width
        : box.height / src.height;
    final w = src.width * scale;
    final h = src.height * scale;
    return Rect.fromLTWH(
      box.left + (box.width - w) / 2,
      box.top + (box.height - h) / 2,
      w,
      h,
    );
  }
}
