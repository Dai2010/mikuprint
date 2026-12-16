/// 手动双面的排页规划。
///
/// 打印机只会单面出纸时，用「先打第一面、整叠原样放回、再打第二面」的方式
/// 凑出双面，不需要用户自己重排纸张顺序。
class SheetPlan {
  /// 第一遍：正面。按升序，全部有内容。
  final List<int?> frontPass;

  /// 第二遍：背面。按纸张叠放顺序倒序；null 表示空白页。
  final List<int?> backPass;

  final int sheetCount;

  /// 选中页数为奇数时，最后一张纸背面为空，第二遍要先送一张空白页对齐。
  final bool blankPad;

  final String hint;

  const SheetPlan({
    required this.frontPass,
    required this.backPass,
    required this.sheetCount,
    required this.blankPad,
    required this.hint,
  });

  bool get needsSecondPass => backPass.isNotEmpty;
}

List<int> _sortedSelected(List<int> selectedPages) =>
    selectedPages.toSet().toList()..sort();

/// 第一遍（正面）：选中页按升序取第 1、3、5… 张。
List<int?> planManualDuplexFront(List<int> selectedPages) {
  final seq = _sortedSelected(selectedPages);
  return [for (var i = 0; i < seq.length; i += 2) seq[i]];
}

/// 第二遍（背面）：用户确认第一面已打印并把纸叠直接放回之后再算。
List<int?> planManualDuplexBack(List<int> selectedPages) {
  final seq = _sortedSelected(selectedPages);
  if (seq.length <= 1) return const [];
  final backs = <int>[];
  for (var i = 1; i < seq.length; i += 2) {
    backs.add(seq[i]);
  }
  final backPass = <int?>[];
  // 奇数张时最后一张纸背面为空；先送一张空白页，后面每一张才能对齐。
  if (seq.length.isOdd) backPass.add(null);
  backPass.addAll(backs.reversed);
  return backPass;
}

SheetPlan planManualDuplex(List<int> selectedPages) {
  final seq = _sortedSelected(selectedPages);

  if (seq.length <= 1) {
    return SheetPlan(
      frontPass: seq.map<int?>((e) => e).toList(),
      backPass: const [],
      sheetCount: seq.length,
      blankPad: false,
      hint: '只有一面，直接用单面打印',
    );
  }

  final fronts = planManualDuplexFront(seq);
  final backPass = planManualDuplexBack(seq);
  final odd = seq.length.isOdd;
  final sheets = (seq.length + 1) ~/ 2;
  final buffer = StringBuffer()
    ..write('第一面 ${fronts.length} 页，纸叠直接放回后再打背面');
  if (odd) {
    buffer.write('；共 ${seq.length} 页为奇数，第二遍第一张会先吐一张空白对齐');
  }

  return SheetPlan(
    frontPass: fronts,
    backPass: backPass,
    sheetCount: sheets,
    blankPad: odd,
    hint: buffer.toString(),
  );
}
