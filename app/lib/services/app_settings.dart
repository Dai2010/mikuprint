import 'dart:convert';
import 'dart:io';

import 'package:path/path.dart' as p;
import 'package:path_provider/path_provider.dart';

import '../models/paper.dart';
import '../models/print_options.dart';

/// 与 pubspec.yaml 的 version 同步改。
const String kAppVersion = '0.4.1';

/// 应用级默认值：新开一个打印任务时套用，不覆盖用户在打印页里的临时改动。
class AppSettings {
  final PaperSize paper;
  final ColorMode color;
  final String activePrinterIp;

  const AppSettings({
    this.paper = PaperSize.a4,
    this.color = ColorMode.mono,
    this.activePrinterIp = '',
  });

  AppSettings copyWith({
    PaperSize? paper,
    ColorMode? color,
    String? activePrinterIp,
  }) =>
      AppSettings(
        paper: paper ?? this.paper,
        color: color ?? this.color,
        activePrinterIp: activePrinterIp ?? this.activePrinterIp,
      );

  static Future<File> _file() async {
    final dir = await getApplicationSupportDirectory();
    return File(p.join(dir.path, 'settings.json'));
  }

  static Future<AppSettings> load() async {
    try {
      final f = await _file();
      if (!await f.exists()) return const AppSettings();
      final raw = jsonDecode(await f.readAsString());
      if (raw is! Map) return const AppSettings();
      final paper = PaperSize.values.firstWhere(
        (e) => e.name == raw['paper'],
        orElse: () => PaperSize.a4,
      );
      return AppSettings(
        paper: paper,
        color: raw['color'] == ColorMode.color.name ? ColorMode.color : ColorMode.mono,
        activePrinterIp: (raw['activePrinterIp'] as String?) ?? '',
      );
    } catch (_) {
      return const AppSettings();
    }
  }

  static Future<void> save(AppSettings s) async {
    try {
      final f = await _file();
      await f.parent.create(recursive: true);
      await f.writeAsString(jsonEncode({
        'paper': s.paper.name,
        'color': s.color.name,
        'activePrinterIp': s.activePrinterIp,
      }));
    } catch (_) {}
  }
}
