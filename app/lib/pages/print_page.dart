import 'dart:io';
import 'dart:typed_data';
import 'dart:ui' as ui;

import 'package:file_picker/file_picker.dart';
import 'package:flutter/material.dart';
import 'package:pdfrx/pdfrx.dart';

import '../models/print_options.dart';
import '../services/mikuprint_ffi.dart';
import '../models/printer_device.dart';
import '../services/duplex_planner.dart';
import '../theme/app_theme.dart';

/// 打印页：上面预览，中间打印机名，底部绿色长条。
/// 右上角是「页面选择」和「设置」。
class PrintPage extends StatefulWidget {
  final PrinterProfile printer;

  const PrintPage({super.key, required this.printer});

  @override
  State<PrintPage> createState() => _PrintPageState();
}

class _PrintPageState extends State<PrintPage> {
  PdfDocument? _doc;
  String? _path;
  bool _isImage = false;
  int _pageCount = 0;
  final Set<int> _selected = {};
  PrintOptions _opts = const PrintOptions();

  bool _sending = false;
  double _progress = 0;
  String _stage = '';
  String? _error;

  static const _barColor = Color(0xFF2F6BEA);

  @override
  void dispose() {
    _doc?.dispose();
    super.dispose();
  }

  Future<void> _pickFile() async {
    final res = await FilePicker.platform.pickFiles(
      type: FileType.custom,
      allowedExtensions: const ['pdf', 'jpg', 'jpeg', 'png', 'webp', 'bmp', 'gif'],
    );
    final path = res?.files.single.path;
    if (path == null) return;

    final lower = path.toLowerCase();
    if (!lower.endsWith('.pdf')) {
      if (!mounted) return;
      setState(() {
        _doc?.dispose();
        _doc = null;
        _path = path;
        _isImage = true;
        _pageCount = 1;
        _selected
          ..clear()
          ..add(1);
        _error = null;
      });
      return;
    }

    final doc = await PdfDocument.openFile(path);
    if (!mounted) {
      doc.dispose();
      return;
    }
    setState(() {
      _doc?.dispose();
      _doc = doc;
      _path = path;
      _isImage = false;
      _pageCount = doc.pages.length;
      _selected
        ..clear()
        ..addAll(List.generate(_pageCount, (i) => i + 1));
      _error = null;
    });
  }

  // ---------- 右侧：页面选择 ----------

  Future<void> _openPagePicker() async {
    if (_pageCount == 0) return;
    await showModalBottomSheet<void>(
      context: context,
      backgroundColor: MikuColors.card,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(18)),
      ),
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setSheet) {
          final all = _selected.length == _pageCount;
          return SafeArea(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(16, 16, 16, 20),
              child: Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Row(
                    children: [
                      const Text('页面选择', style: TextStyle(fontSize: 17)),
                      const Spacer(),
                      TextButton(
                        onPressed: () {
                          setSheet(() {
                            if (all) {
                              _selected.clear();
                            } else {
                              _selected
                                ..clear()
                                ..addAll(List.generate(_pageCount, (i) => i + 1));
                            }
                          });
                          setState(() {});
                        },
                        child: Text(all ? '清空' : '全选'),
                      ),
                    ],
                  ),
                  const SizedBox(height: 8),
                  Wrap(
                    spacing: 8,
                    runSpacing: 8,
                    children: List.generate(_pageCount, (i) {
                      final n = i + 1;
                      final on = _selected.contains(n);
                      return InkWell(
                        borderRadius: BorderRadius.circular(8),
                        onTap: () {
                          setSheet(() {
                            on ? _selected.remove(n) : _selected.add(n);
                          });
                          setState(() {});
                        },
                        child: Container(
                          width: 46,
                          height: 40,
                          alignment: Alignment.center,
                          decoration: BoxDecoration(
                            color: on ? MikuColors.primary.withOpacity(0.18) : Colors.white10,
                            borderRadius: BorderRadius.circular(8),
                            border: Border.all(
                              color: on ? MikuColors.primary : Colors.transparent,
                            ),
                          ),
                          child: Text('$n', style: const TextStyle(fontSize: 14)),
                        ),
                      );
                    }),
                  ),
                ],
              ),
            ),
          );
        },
      ),
    );
  }

  // ---------- 右侧：设置 ----------

  Future<void> _openSettings() async {
    final supportsDuplex = widget.printer.duplex == DuplexCapability.supported;
    final supportsColor = widget.printer.color == ColorCapability.color;

    await showModalBottomSheet<void>(
      context: context,
      backgroundColor: MikuColors.card,
      isScrollControlled: true,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(18)),
      ),
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setSheet) {
          void update(PrintOptions o) {
            setSheet(() => _opts = o);
            setState(() {});
          }

          return SafeArea(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(16, 16, 16, 22),
              child: Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  const Text('设置', style: TextStyle(fontSize: 17)),
                  const SizedBox(height: 16),
                  _label('色彩'),
                  SegmentedButton<ColorMode>(
                    segments: [
                      const ButtonSegment(value: ColorMode.mono, label: Text('黑白')),
                      ButtonSegment(
                        value: ColorMode.color,
                        label: const Text('彩色'),
                        enabled: supportsColor,
                      ),
                    ],
                    selected: {_opts.color},
                    onSelectionChanged: (s) => update(_opts.copyWith(color: s.first)),
                  ),
                  const SizedBox(height: 16),
                  _label('份数'),
                  Row(
                    children: [
                      IconButton(
                        onPressed: _opts.copies > 1
                            ? () => update(_opts.copyWith(copies: _opts.copies - 1))
                            : null,
                        icon: const Icon(Icons.remove_circle_outline),
                      ),
                      Text('${_opts.copies} 份', style: const TextStyle(fontSize: 15)),
                      IconButton(
                        onPressed: _opts.copies < 99
                            ? () => update(_opts.copyWith(copies: _opts.copies + 1))
                            : null,
                        icon: const Icon(Icons.add_circle_outline),
                      ),
                    ],
                  ),
                  const SizedBox(height: 8),
                  _label('每面页数'),
                  Wrap(
                    spacing: 8,
                    children: [1, 2, 4, 6, 9].map((n) {
                      final on = _opts.pagesPerSheet == n;
                      return ChoiceChip(
                        label: Text('$n 页'),
                        selected: on,
                        onSelected: (_) => update(_opts.copyWith(pagesPerSheet: n)),
                      );
                    }).toList(),
                  ),
                  const SizedBox(height: 16),
                  _label('单双面'),
                  SegmentedButton<SidesMode>(
                    segments: supportsDuplex
                        ? const [
                            ButtonSegment(value: SidesMode.simplex, label: Text('单面')),
                            ButtonSegment(value: SidesMode.autoDuplex, label: Text('自动双面')),
                          ]
                        : const [
                            ButtonSegment(value: SidesMode.simplex, label: Text('单面')),
                            ButtonSegment(value: SidesMode.manualDuplex, label: Text('手动双面')),
                          ],
                    selected: {
                      supportsDuplex && _opts.sides == SidesMode.manualDuplex
                          ? SidesMode.simplex
                          : _opts.sides
                    },
                    onSelectionChanged: (s) => update(_opts.copyWith(sides: s.first)),
                  ),
                  if (!supportsDuplex && _opts.sides == SidesMode.manualDuplex) ...[
                    const SizedBox(height: 10),
                    Text(
                      _manualHint(),
                      style: const TextStyle(fontSize: 12, color: MikuColors.textSecondary),
                    ),
                  ],
                ],
              ),
            ),
          );
        },
      ),
    );
  }

  String _manualHint() {
    final pages = _selected.isEmpty
        ? List<int>.generate(_pageCount, (i) => i + 1)
        : (_selected.toList()..sort());
    final plan = planManualDuplex(pages);
    return plan.hint;
  }

  Widget _label(String s) => Padding(
        padding: const EdgeInsets.only(bottom: 8),
        child: Text(s, style: const TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
      );

  // ---------- 底部绿色长条 ----------

  Future<void> _submit() async {
    if (_path == null || _sending) return;

    final core = MikuPrintCore.tryLoad();
    if (core == null) {
      setState(() => _error = '核心库未加载');
      return;
    }

    final pages = _selected.isEmpty
        ? List<int>.generate(_pageCount, (i) => i + 1)
        : (_selected.toList()..sort());
    final plan = _opts.sides == SidesMode.manualDuplex ? planManualDuplex(pages) : null;

    setState(() {
      _sending = true;
      _progress = 0;
      _stage = '准备文件';
      _error = null;
    });

    try {
      final passes = <List<int>>[
        if (plan != null && plan.needsSecondPass) plan.frontPass.whereType<int>().toList() else pages,
        if (plan != null && plan.needsSecondPass) plan.backPass.whereType<int>().toList(),
      ];

      final total = passes.fold<int>(0, (a, b) => a + b.length) * _opts.copies;
      var done = 0;

      for (var pass = 0; pass < passes.length; pass++) {
        if (pass > 0) {
          setState(() => _stage = '请把纸叠原样放回，继续打背面');
          await Future<void>.delayed(const Duration(seconds: 2));
        }
        for (final pageNo in passes[pass]) {
          if (mounted) {
            setState(() {
              _stage = '渲染第 $pageNo 页';
              _progress = (done + 0.05) / total;
            });
          }
          final page = await _renderPage(pageNo);
          if (page == null) continue;
          for (var c = 0; c < _opts.copies; c++) {
            if (mounted) {
              setState(() {
                _stage = '发送第 $pageNo 页';
                _progress = (done + 0.6) / total;
              });
            }
            final err = core.printRgbaSync(
              ip: widget.printer.ip,
              protocol: widget.printer.preferredProtocol,
              formats: _formatsMask(),
              rgba: page.$1,
              width: page.$2,
              height: page.$3,
              dpi: 300,
              duplex: 0,
              color: _opts.color == ColorMode.color,
            );
            if (err != null) throw Exception(err);
            done++;
            if (mounted) setState(() => _progress = done / total);
          }
        }
      }

      if (!mounted) return;
      setState(() {
        _sending = false;
        _progress = 1;
        _stage = '完成';
        _error = null;
      });
    } catch (e) {
      if (!mounted) return;
      setState(() {
        _sending = false;
        _progress = 0;
        _stage = '失败';
        _error = '$e'.replaceFirst('Exception: ', '');
      });
    }
  }

  /// 把一页渲染成 RGBA（200 dpi 等效）。
  Future<(Uint8List, int, int)?> _renderPage(int pageNo) async {
    const dpi = 300.0;

    if (_isImage) {
      final bytes = await File(_path!).readAsBytes();
      final probe = await ui.instantiateImageCodec(bytes);
      final src = (await probe.getNextFrame()).image;
      final w = (8.27 * dpi).round();
      final scale = w / src.width;
      final h = (src.height * scale).round();
      final codec = await ui.instantiateImageCodec(bytes, targetWidth: w, targetHeight: h);
      final img = (await codec.getNextFrame()).image;
      final data = await img.toByteData(format: ui.ImageByteFormat.rawRgba);
      if (data == null) return null;
      return (data.buffer.asUint8List(), img.width, img.height);
    }

    final doc = _doc;
    if (doc == null || pageNo < 1 || pageNo > doc.pages.length) return null;
    final page = doc.pages[pageNo - 1];
    final w = (page.width * dpi / 72).round();
    final h = (page.height * dpi / 72).round();
    final img = await page.render(
      width: w,
      height: h,
      fullWidth: page.width,
      fullHeight: page.height,
    );
    if (img == null) return null;
    return (img.pixels, img.width, img.height);
  }

  int _formatsMask() {
    const bits = {
      'URF': 1 << 0,
      'PWG': 1 << 1,
      'PCLm': 1 << 2,
      'PDF': 1 << 3,
      'PCL6': 1 << 4,
      'PCL5': 1 << 5,
      'HBP': 1 << 6,
      'PS': 1 << 7,
    };
    var mask = 0;
    for (final f in widget.printer.formats) {
      mask |= bits[f] ?? 0;
    }
    return mask;
  }

  Future<void> _advance(String stage, double to) async {
    if (!mounted) return;
    setState(() => _stage = stage);
    final from = _progress;
    for (var i = 1; i <= 10; i++) {
      await Future<void>.delayed(const Duration(milliseconds: 40));
      if (!mounted) return;
      setState(() => _progress = from + (to - from) * i / 10);
    }
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(
        title: const Text('打印'),
        actions: [
          IconButton(
            tooltip: '页面选择',
            icon: const Icon(Icons.filter_none),
            onPressed: _pageCount == 0 ? null : _openPagePicker,
          ),
          IconButton(
            tooltip: '设置',
            icon: const Icon(Icons.tune),
            onPressed: _openSettings,
          ),
        ],
      ),
      body: Column(
        children: [
          Expanded(child: _buildPreview()),
          _buildPrinterLine(),
          _buildPrintBar(),
        ],
      ),
    );
  }

  Widget _buildPreview() {
    if (_path == null || (!_isImage && _doc == null)) {
      return Center(
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            Icon(Icons.picture_as_pdf_outlined,
                size: 96, color: Colors.white.withOpacity(0.22)),
            const SizedBox(height: 20),
            OutlinedButton.icon(
              onPressed: _pickFile,
              icon: const Icon(Icons.upload_file, size: 18),
              label: const Text('选择文件'),
              style: OutlinedButton.styleFrom(
                side: const BorderSide(color: MikuColors.primary, width: 1.5),
                padding: const EdgeInsets.symmetric(horizontal: 22, vertical: 12),
              ),
            ),
            const SizedBox(height: 10),
            const Text('PDF · JPG · PNG · WEBP · BMP',
                style: TextStyle(fontSize: 12, color: MikuColors.textSecondary)),
          ],
        ),
      );
    }

    return Stack(
      children: [
        _isImage
            ? Image.file(File(_path!), fit: BoxFit.contain)
            : PdfViewer.file(_path!),
        if (_error != null)
          Positioned(
            left: 0,
            right: 0,
            bottom: 0,
            child: Container(
              color: Colors.black87,
              padding: const EdgeInsets.symmetric(vertical: 8),
              child: Text(
                _error!,
                textAlign: TextAlign.center,
                style: const TextStyle(color: MikuColors.warn, fontSize: 13),
              ),
            ),
          ),
      ],
    );
  }

  Widget _buildPrinterLine() {
    final p = widget.printer;
    return Container(
      width: double.infinity,
      padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 12),
      color: MikuColors.card,
      child: Row(
        children: [
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(p.displayName, style: const TextStyle(fontSize: 15)),
                const SizedBox(height: 3),
                Text(
                  '${p.ip} · ${_opts.colorLabel} · ${_opts.sidesLabel} · ${_opts.copies} 份',
                  style: const TextStyle(fontSize: 12, color: MikuColors.textSecondary),
                ),
              ],
            ),
          ),
          if (_pageCount > 0)
            Text(
              '${_selected.length}/$_pageCount 页',
              style: const TextStyle(fontSize: 12, color: MikuColors.textSecondary),
            ),
        ],
      ),
    );
  }

  Widget _buildPrintBar() {
    return SafeArea(
      top: false,
      child: Padding(
        padding: const EdgeInsets.fromLTRB(16, 10, 16, 14),
        child: Material(
          color: _barColor,
          borderRadius: BorderRadius.circular(12),
          child: InkWell(
            borderRadius: BorderRadius.circular(12),
            onTap: _path == null ? null : _submit,
            child: Container(
              height: 56,
              alignment: Alignment.center,
              child: _sending
                  ? Stack(
                      alignment: Alignment.center,
                      children: [
                        Positioned(
                          left: 0,
                          right: 0,
                          bottom: 0,
                          child: LinearProgressIndicator(
                            value: _progress == 0 ? null : _progress,
                            minHeight: 4,
                            backgroundColor: Colors.white24,
                            color: Colors.white,
                          ),
                        ),
                        Text(
                          '$_stage ${(_progress * 100).round()}%',
                          style: const TextStyle(fontSize: 16, fontWeight: FontWeight.w600),
                        ),
                      ],
                    )
                  : Text(
                      _path == null ? '选择文件后打印' : '打印',
                      style: TextStyle(
                        fontSize: 17,
                        fontWeight: FontWeight.w600,
                        color: _path == null ? Colors.white54 : Colors.white,
                      ),
                    ),
            ),
          ),
        ),
      ),
    );
  }
}
