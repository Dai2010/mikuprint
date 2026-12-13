/// 页码范围解析：支持 `1-3,5`、`1~3 5`、`1到3，5` 这类写法。
///
/// 越界与无法识别的片段直接丢掉，不报错 —— 输入框里手打着，报错比忽略更烦。
Set<int> parsePageRange(String input, int pageCount) {
  final out = <int>{};
  final tokens = input.split(RegExp(r'[,，;；、\s]+'));
  for (final raw in tokens) {
    if (raw.isEmpty) continue;
    final range = RegExp(r'^(\d+)\s*[-~到至]\s*(\d+)$').firstMatch(raw);
    if (range != null) {
      var a = int.parse(range.group(1)!);
      var b = int.parse(range.group(2)!);
      if (a > b) {
        final t = a;
        a = b;
        b = t;
      }
      for (var i = a; i <= b; i++) {
        if (i >= 1 && i <= pageCount) out.add(i);
      }
      continue;
    }
    if (RegExp(r'^\d+$').hasMatch(raw)) {
      final n = int.parse(raw);
      if (n >= 1 && n <= pageCount) out.add(n);
    }
  }
  return out;
}
