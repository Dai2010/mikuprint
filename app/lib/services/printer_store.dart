import 'dart:convert';
import 'dart:io';

import 'package:path/path.dart' as p;
import 'package:path_provider/path_provider.dart';

import '../models/printer_device.dart';

/// 已添加的打印机存在应用内部存储，重启后仍然在。
class PrinterStore {
  static Future<File> _file() async {
    final dir = await getApplicationSupportDirectory();
    return File(p.join(dir.path, 'printers.json'));
  }

  static Future<List<PrinterProfile>> load() async {
    try {
      final f = await _file();
      if (!await f.exists()) return const [];
      final raw = jsonDecode(await f.readAsString());
      if (raw is! List) return const [];
      return raw
          .whereType<Map>()
          .map((e) => profileFromJson(Map<String, Object?>.from(e)))
          .where((e) => e.ip.isNotEmpty)
          .toList();
    } catch (_) {
      return const [];
    }
  }

  static Future<void> save(List<PrinterProfile> list) async {
    try {
      final f = await _file();
      await f.parent.create(recursive: true);
      await f.writeAsString(jsonEncode(list.map(profileToJson).toList()));
    } catch (_) {
      // 存不下来不影响这次会话
    }
  }
}
