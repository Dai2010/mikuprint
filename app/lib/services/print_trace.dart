import 'dart:io';

import 'package:path/path.dart' as p;
import 'package:path_provider/path_provider.dart';

import 'mikuprint_ffi.dart';

/// 打印诊断日志。默认关闭，打开后每行写完立即 flush ——
/// 进程被系统直接杀掉时，最后一行就是它死的位置。
class PrintTrace {
  static bool enabled = false;
  static bool _loaded = false;
  static File? _file;

  static Future<File?> _open() async {
    if (_file != null) return _file;
    try {
      final dir = await getApplicationSupportDirectory();
      final f = File(p.join(dir.path, 'print-trace.log'));
      if (await f.exists() && await f.length() > 256 * 1024) {
        final text = await f.readAsString();
        await f.writeAsString(text.substring(text.length - 32768));
      }
      return _file = f;
    } catch (_) {
      return null;
    }
  }

  static Future<File?> _flag() async {
    try {
      final dir = await getApplicationSupportDirectory();
      return File(p.join(dir.path, 'debug-log'));
    } catch (_) {
      return null;
    }
  }

  static Future<void> ensureLoaded() async {
    if (_loaded) return;
    _loaded = true;
    try {
      enabled = await (await _flag())?.exists() ?? false;
    } catch (_) {
      enabled = false;
    }
    if (enabled) {
      final f = await _open();
      MikuPrintCore.setNativeLog(f?.path);
    }
  }

  static Future<void> setEnabled(bool v) async {
    enabled = v;
    try {
      final f = await _flag();
      if (f == null) return;
      if (v) {
        await f.writeAsString('on');
      } else if (await f.exists()) {
        await f.delete();
      }
    } catch (_) {}

    if (v) {
      final trace = await _open();
      MikuPrintCore.setNativeLog(trace?.path);
    } else {
      MikuPrintCore.setNativeLog(null);
    }
  }

  static String _stamp() {
    final n = DateTime.now();
    String two(int v) => v.toString().padLeft(2, '0');
    return '${two(n.hour)}:${two(n.minute)}:${two(n.second)}.'
        '${n.millisecond.toString().padLeft(3, '0')}';
  }

  static Future<void> log(String message) async {
    if (!enabled) return;
    final f = await _open();
    if (f == null) return;
    try {
      await f.writeAsString('${_stamp()} $message\n',
          mode: FileMode.append, flush: true);
    } catch (_) {}
  }

  /// 失败要带栈：光有一句异常文字分不清是原生返回的还是 Dart 抛的。
  static Future<void> failure(Object e, StackTrace st) async {
    if (!enabled) return;
    await log('失败 $e');
    final frames = st.toString().split('\n').take(20);
    for (final line in frames) {
      if (line.trim().isEmpty) continue;
      await log('  $line');
    }
  }

  static Future<List<String>> tail(int n) async {
    final f = await _open();
    if (f == null || !await f.exists()) return const [];
    try {
      final lines = (await f.readAsString()).trimRight().split('\n');
      if (lines.length == 1 && lines.first.isEmpty) return const [];
      return lines.length > n ? lines.sublist(lines.length - n) : lines;
    } catch (_) {
      return const [];
    }
  }

  static Future<void> clear() async {
    try {
      final f = await _open();
      if (f != null && await f.exists()) await f.writeAsString('');
    } catch (_) {}
  }
}
