/// 手动双面的排页规划。
///
/// 打印机只会单面出纸时，用「先打正面、整叠原样放回、再打背面」的方式凑出双面，
/// 不需要用户自己重排纸张顺序。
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

SheetPlan planManualDuplex(List<int> selectedPages) {
  final seq = selectedPages.toSet().toList()..sort();

  if (seq.length <= 1) {
    return SheetPlan(
      frontPass: seq.map<int?>((e) => e).toList(),
      backPass: const [],
      sheetCount: seq.length,
      blankPad: false,
      hint: '只有一面，直接用单面打印',
    );
  }

  final fronts = <int>[];
  final backs = <int>[];
  for (var i = 0; i < seq.length; i++) {
    if (i.isEven) {
      fronts.add(seq[i]);
    } else {
      backs.add(seq[i]);
    }
  }

  final odd = seq.length.isOdd;
  final backPass = <int?>[];
  // 奇数页时最后一张纸背面为空；先送一张空白页，后面每一张才能对齐。
  if (odd) backPass.add(null);
  backPass.addAll(backs.reversed.map<int?>((e) => e));

  final sheets = (seq.length + 1) ~/ 2;
  final buffer = StringBuffer()
    ..write('先打正面 ${fronts.length} 页，整叠原样放回，再打背面');
  if (odd) {
    buffer.write('；共 ${seq.length} 页为奇数，第二遍第一张会先吐一张空白对齐');
  }

  return SheetPlan(
    frontPass: fronts.map<int?>((e) => e).toList(),
    backPass: backPass,
    sheetCount: sheets,
    blankPad: odd,
    hint: buffer.toString(),
  );
}
