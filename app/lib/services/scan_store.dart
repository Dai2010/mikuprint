import 'dart:io';
import 'dart:typed_data';

import 'package:file_picker/file_picker.dart';
import 'package:gal/gal.dart';
import 'package:path/path.dart' as p;
import 'package:path_provider/path_provider.dart';
import 'package:pdf/pdf.dart';
import 'package:pdf/widgets.dart' as pw;

/// 扫描页的暂存与导出。
///
/// 扫描结果先落在应用内部存储（getApplicationDocumentsDirectory），
/// 导出成功前不删；导出由用户挑位置，取消就什么都不做。
class ScanStore {
  /// 一次扫描会话一个目录。
  static Future<Directory> newSession() async {
    final base = await getApplicationDocumentsDirectory();
    final dir = Directory(
        p.join(base.path, 'scans', DateTime.now().millisecondsSinceEpoch.toString()));
    await dir.create(recursive: true);
    return dir;
  }

  static String _stamp() {
    final t = DateTime.now();
    String two(int v) => v.toString().padLeft(2, '0');
    return '${t.year}${two(t.month)}${two(t.day)}-${two(t.hour)}${two(t.minute)}${two(t.second)}';
  }

  /// 每页存进系统相册的 mikuprint 相册。
  /// Android 11+ 直接写 /storage/emulated/0/Download 会被拒，走 MediaStore 才稳。
  static Future<ExportResult> exportImages(List<String> pages) async {
    if (pages.isEmpty) return const ExportResult(error: '没有可导出的页面');

    try {
      if (!await Gal.hasAccess()) {
        final granted = await Gal.requestAccess();
        if (!granted) return const ExportResult(error: '没有写入相册的权限');
      }
      for (final path in pages) {
        await Gal.putImage(path, album: 'mikuprint');
      }
    } catch (e) {
      return ExportResult(error: '保存到相册失败：$e');
    }
    return ExportResult(path: '相册 / mikuprint', count: pages.length);
  }

  /// 多页合成一个 PDF，页面按 A4 等比缩放居中。
  static Future<ExportResult> exportPdf(List<String> pages) async {
    if (pages.isEmpty) return const ExportResult(error: '没有可导出的页面');

    Uint8List bytes;
    try {
      final doc = pw.Document();
      for (final path in pages) {
        final data = await File(path).readAsBytes();
        final image = pw.MemoryImage(data);
        doc.addPage(pw.Page(
          pageFormat: PdfPageFormat.a4,
          margin: pw.EdgeInsets.zero,
          build: (_) => pw.Center(
            child: pw.Image(image, fit: pw.BoxFit.contain),
          ),
        ));
      }
      bytes = await doc.save();
    } catch (e) {
      return ExportResult(error: '生成 PDF 失败：$e');
    }

    String? out;
    try {
      out = await FilePicker.platform.saveFile(
        dialogTitle: '导出 PDF',
        fileName: 'mikuprint-${_stamp()}.pdf',
        type: FileType.custom,
        allowedExtensions: const ['pdf'],
        bytes: bytes,
      );
    } catch (_) {
      out = null;
    }
    if (out == null) return const ExportResult(cancelled: true);
    return ExportResult(path: out, count: pages.length);
  }

  /// 删掉整场会话的暂存文件。
  static Future<void> discard(String? dir) async {
    if (dir == null) return;
    try {
      final d = Directory(dir);
      if (await d.exists()) await d.delete(recursive: true);
    } catch (_) {
      // 暂存目录清不掉不影响使用
    }
  }
}

class ExportResult {
  final String path;
  final int count;
  final String error;
  final bool cancelled;

  const ExportResult({
    this.path = '',
    this.count = 0,
    this.error = '',
    this.cancelled = false,
  });

  bool get ok => error.isEmpty && !cancelled && path.isNotEmpty;
}
