import 'dart:async';
import 'dart:io';
import 'dart:typed_data';
import 'dart:ui' as ui;

import 'package:file_picker/file_picker.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:path_provider/path_provider.dart';
import 'package:pdfrx/pdfrx.dart';

import '../models/paper.dart';
import '../models/print_options.dart';
import '../services/app_settings.dart';
import '../services/print_trace.dart';
import '../services/mikuprint_ffi.dart';
import '../models/printer_device.dart';
import '../services/duplex_planner.dart';
import '../services/page_layout.dart';
import 'page_select_page.dart';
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

  /// 页面选择的缩略图：按页码缓存 Future，避免每次 build 重渲染。
  final Map<int, Future<ui.Image?>> _thumbs = {};

  /// 拼版用到的单页位图，键为「页码@目标宽」。
  final Map<String, Future<ui.Image?>> _pageCache = {};

  /// 预览图缓存：键变化才重渲染。
  String? _previewKey;
  Future<ui.Image?>? _previewFuture;

  bool _sending = false;
  bool _opening = false;
  int _previewSheetIndex = 0;
  bool _justSent = false;
  Timer? _sentTimer;
  double _progress = 0;
  String _stage = '';
  String? _error;

  static const _barColor = Color(0xFF2F6BEA);
  static const _barDisabled = Color(0xFF1B3366);

  @override
  void initState() {
    super.initState();
    PrintTrace.ensureLoaded();
    AppSettings.load().then((s) {
      if (!mounted) return;
      final color =
          widget.printer.color == ColorCapability.color ? s.color : ColorMode.mono;
      setState(() => _opts = _opts.copyWith(paper: s.paper, color: color));
    });
  }

  @override
  void dispose() {
    _sentTimer?.cancel();
    disposeAll();
    _doc?.dispose();
    super.dispose();
  }

  /// 打开新文件时把旧缩略图与单页缓存扔掉。
  void _clearThumbs() {
    for (final f in _thumbs.values) {
      f.then((img) => img?.dispose());
    }
    _thumbs.clear();
    for (final f in _pageCache.values) {
      f.then((img) => img?.dispose());
    }
    _pageCache.clear();
    _previewKey = null;
    _previewFuture = null;
  }

  void disposeAll() {
    for (final f in _thumbs.values) f.then((i) => i?.dispose());
    for (final f in _pageCache.values) f.then((i) => i?.dispose());
    _thumbs.clear();
    _pageCache.clear();
  }

  /// 单页缩略图。PDF 走 pdfium 小尺寸渲染，图片直接缩。
  Future<ui.Image?> _thumbFor(int pageNo) async {
    const w = 132;
    if (_isImage) {
      final bytes = await File(_path!).readAsBytes();
      final codec = await ui.instantiateImageCodec(bytes, targetWidth: w);
      final frame = await codec.getNextFrame();
      return frame.image;
    }
    final doc = _doc;
    if (doc == null || pageNo < 1 || pageNo > doc.pages.length) return null;
    final page = doc.pages[pageNo - 1];
    final h = (page.height / page.width * w).round().clamp(1, 400);
    final img = await page.render(
      width: w,
      height: h,
      fullWidth: page.width,
      fullHeight: page.height,
    );
    if (img == null) return null;
    final completer = Completer<ui.Image>();
    ui.decodeImageFromPixels(
      img.pixels,
      img.width,
      img.height,
      ui.PixelFormat.rgba8888,
      completer.complete,
    );
    return completer.future;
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
      _clearThumbs();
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
        _previewSheetIndex = 0;
      });
      return;
    }

    if (mounted) setState(() => _opening = true);
    PdfDocument? opened;
    try {
      opened = await PdfDocument.openFile(path);
      if (opened.pages.isEmpty) {
        opened.dispose();
        opened = null;
      }
    } catch (_) {
      opened = null;
    }
    final doc = opened;
    if (!mounted) {
      doc?.dispose();
      return;
    }
    if (doc == null) {
      setState(() => _opening = false);
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('无法打开该 PDF'), duration: Duration(seconds: 2)),
      );
      return;
    }
    _clearThumbs();
    setState(() {
      _opening = false;
      _doc?.dispose();
      _doc = doc;
      _path = path;
      _isImage = false;
      _pageCount = doc.pages.length;
      _selected
        ..clear()
        ..addAll(List.generate(_pageCount, (i) => i + 1));
      _error = null;
      _previewSheetIndex = 0;
    });
  }

  // ---------- 右侧：页面选择 ----------

  Future<void> _openPagePicker() async {
    if (_pageCount == 0) return;
    final picked = await Navigator.of(context).push<Set<int>>(
      MaterialPageRoute(
        builder: (_) => PageSelectPage(
          pageCount: _pageCount,
          initial: _selected,
          thumbs: _thumbs,
          loadThumb: _thumbFor,
        ),
      ),
    );
    if (picked == null || !mounted) return;
    setState(() {
      _selected
        ..clear()
        ..addAll(picked);
      _previewSheetIndex = 0;
    });
  }

  // ---------- 右侧：设置 ----------

  Future<void> _openSettings() async {
    final supportsDuplex = widget.printer.duplex == DuplexCapability.supported;
    final supportsColor = widget.printer.color == ColorCapability.color;

    await showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setSheet) {
          void update(PrintOptions o) {
            setSheet(() {
              _opts = o;
              _previewSheetIndex = 0;
            });
            setState(() {});
          }

          return SafeArea(
            child: SingleChildScrollView(
              padding: const EdgeInsets.fromLTRB(16, 0, 16, 22),
              child: Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  const Text('设置', style: TextStyle(fontSize: 17)),
                  const SizedBox(height: 16),
                  _label('纸型'),
                  Wrap(
                    spacing: 8,
                    runSpacing: 8,
                    children: PaperSize.values.map((p) {
                      final on = _opts.paper == p;
                      return ChoiceChip(
                        label: Text(p.label),
                        selected: on,
                        onSelected: (_) => update(_opts.copyWith(paper: p)),
                      );
                    }).toList(),
                  ),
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
                        onSelected: (_) => update(_opts.copyWith(
                          pagesPerSheet: n,
                          sides: n > 1 && _opts.sides == SidesMode.manualDuplex
                              ? SidesMode.simplex
                              : _opts.sides,
                        )),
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
                        : [
                            const ButtonSegment(value: SidesMode.simplex, label: Text('单面')),
                            ButtonSegment(
                              value: SidesMode.manualDuplex,
                              label: const Text('手动双面'),
                              enabled: _opts.pagesPerSheet <= 1,
                            ),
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
    final plan = planManualDuplex(_pagesToPrint);
    return plan.hint;
  }

  Widget _label(String s) => Padding(
        padding: const EdgeInsets.only(bottom: 8),
        child: Text(s, style: const TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
      );

  /// 底部进展长条。

  void _markSent() {
    if (!mounted) return;
    _sentTimer?.cancel();
    setState(() {
      _sending = false;
      _progress = 1;
      _stage = '完成';
      _error = null;
      _justSent = true;
    });
    ScaffoldMessenger.of(context).showSnackBar(
      const SnackBar(content: Text('已发送'), duration: Duration(seconds: 2)),
    );
    _sentTimer = Timer(const Duration(seconds: 2), () {
      if (mounted) setState(() => _justSent = false);
    });
  }

  Future<void> _confirmManualFlip(List<int?> frontPass) async {
    final fronts = frontPass.whereType<int>().toList();
    final allOdd = fronts.isNotEmpty && fronts.every((p) => p.isOdd);
    final allEven = fronts.isNotEmpty && fronts.every((p) => p.isEven);
    final side = allOdd ? '奇数页' : (allEven ? '偶数页' : '第一面');
    final pageText = fronts.isEmpty ? '' : '（第 ${fronts.join('、')} 页）';
    return showDialog<bool>(
      context: context,
      barrierDismissible: false,
      builder: (ctx) => AlertDialog(
        title: const Text('手动双面'),
        content: Text(
          '$side已发送完成$pageText。\n\n请确认这些页面已打印完成，然后将纸叠直接放回纸盒，无需翻面或重排。',
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(false),
            child: const Text('取消'),
          ),
          FilledButton(
            onPressed: () => Navigator.of(ctx).pop(true),
            child: const Text('确定打印'),
          ),
        ],
      ),
    );
  }

  Future<void> _submit() async {
    if (_path == null || _sending) return;

    final pages = _pagesToPrint;
    if (pages.isEmpty) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('请先选择页面'), duration: Duration(seconds: 2)),
      );
      return;
    }

    _sentTimer?.cancel();
    setState(() {
      _sending = true;
      _progress = 0;
      _stage = '准备文件';
      _error = null;
      _justSent = false;
    });

    final p = widget.printer;
    final clock = Stopwatch()..start();
    await PrintTrace.log('———— 提交 ————');
    await PrintTrace.log('文件 ${_isImage ? "图片" : "PDF"} '
        '${_path!.split("/").last} pages=$_pageCount 选中=${pages.join(",")}');
    await PrintTrace.log('选项 paper=${_opts.paper.label}(${_opts.paper.width300}x'
        '${_opts.paper.height300}) color=${_opts.color.name} '
        'sides=${_opts.sides.name} perSheet=${_opts.pagesPerSheet} '
        'copies=${_opts.copies} duplexCap=${p.duplex.name}');
    await PrintTrace.log('设备 ${p.ip} model=${p.model} '
        'formats=${p.formats.join("/")} proto=${p.preferredProtocol} '
        'usable=${p.usableProtocols} state=${p.state} (${p.runState})');

    try {
      if (_passthroughEligible(pages) && await _sendOriginalPdf()) return;
      await _sendRaster(pages);
      await PrintTrace.log('完成 总耗时=${clock.elapsedMilliseconds}ms');
    } catch (e, st) {
      await PrintTrace.log('总耗时=${clock.elapsedMilliseconds}ms');
      await PrintTrace.failure(e, st);
      if (!mounted) return;
      setState(() {
        _sending = false;
        _progress = 0;
        _stage = '失败';
        _error = '$e'.replaceFirst('Exception: ', '');
      });
    }
  }

  /// PDF 直通的条件：设备自述收 PDF、一面一页、全选、版面对得上，
  /// 且不是「彩色机上强制黑白」—— 原文件没法替用户改色改版。
  bool _passthroughEligible(List<int> pages) {
    final p = widget.printer;
    final doc = _doc;
    if (_isImage || doc == null) return false;
    if ((p.usableProtocols & PortMask.ipp631) == 0) return false;
    if (!p.formats.contains('PDF')) return false;
    if (_opts.pagesPerSheet != 1) return false;
    if (_opts.sides == SidesMode.manualDuplex) return false;
    if (pages.length != _pageCount) return false;
    if (_opts.color == ColorMode.mono && p.color == ColorCapability.color) return false;
    final paper = _opts.paper.aspect;
    for (final pg in doc.pages) {
      if ((pg.width / pg.height - paper).abs() > 0.03) return false;
    }
    return true;
  }

  /// 把原 PDF 直接交给设备解析。返回 true 表示这条路已经了结（成功，或
  /// 失败已上报）；false 表示设备没收下作业，可以退回光栅。
  Future<bool> _sendOriginalPdf() async {
    if (mounted) {
      setState(() {
        _stage = '发送原文件';
        _progress = 0.25;
      });
    }
    final bytes = await File(_path!).readAsBytes();
    await PrintTrace.log('直通 PDF ${bytes.length}B mime=application/pdf '
        'copies=${_opts.copies}');
    final clock = Stopwatch()..start();
    final err = await MikuPrintCore.printDocumentInBackground(
      ip: widget.printer.ip,
      mime: 'application/pdf',
      data: bytes,
      copies: _opts.copies,
      duplex: _opts.sides == SidesMode.autoDuplex ? 1 : 0,
    );
    await PrintTrace.log('直通返回 err=${err ?? "-"} ${clock.elapsedMilliseconds}ms');
    if (err == null) {
      await PrintTrace.log('直通完成');
      if (mounted) _markSent();
      return true;
    }
    // 核心把 0x040A / 0x0411 译成「设备不接受 …」，说明这机器不解析 PDF。
    if (_rejectedBeforeJob(err)) return false;
    throw Exception(err);
  }

  /// 只有设备「明确拒收」才允许退回光栅再走 9100 —— 那种情况作业没被收下。
  /// 超时、断流不在此列：作业可能已经进了队列，再发一次就是重复打印。
  bool _rejectedBeforeJob(String err) {
    if (err.contains('不接受')) return true; // 0x040A / 0x0411
    if (err.contains('设备忙')) return true; // 0x0507
    if (err.startsWith('IPP 状态 0x04')) return true;
    if (err.startsWith('HTTP 4')) return true; // 401 / 404 / 413 …
    if (err.startsWith('无法连接')) return true; // 一个字节都没发出去
    return false;
  }

  Future<void> _sendRaster(List<int> pages) async {
    // 拼版时「一张纸」才是双面的单位，手动双面的翻纸顺序不适用。
    final manual = _opts.pagesPerSheet <= 1 && _opts.sides == SidesMode.manualDuplex;
    final plan = manual ? planManualDuplex(pages) : null;

    // 背面第二遍里的 null 是占位空白页：奇数页时靠它把纸叠对齐，
    // 不能当「没有页」过滤掉，否则每张纸的背面都会错位一张。
    final passes = <List<int?>>[
      if (plan != null && plan.needsSecondPass)
        plan.frontPass
      else
        pages.cast<int?>(),
      if (plan != null && plan.needsSecondPass) plan.backPass,
    ];

    final perPass = [for (final p in passes) _sheetsOf(p)];
    final total = perPass.fold<int>(0, (a, s) => a + s.length) * _opts.copies;
    var done = 0;

    for (var pass = 0; pass < perPass.length; pass++) {
      List<List<int?>> passSheets;
      if (pass == 0) {
        passSheets = perPass[0];
      } else {
        if (mounted) setState(() => _stage = '等待翻面');
        final ok = await _confirmManualFlip(plan?.frontPass ?? passes[0]);
        if (ok != true) {
          await PrintTrace.log('手动双面已取消');
          if (mounted) {
            setState(() {
              _sending = false;
              _progress = 0;
              _stage = '';
            });
          }
          return;
        }
        // 用户确认第一面已打印并直接放回后，重新计算背面次序再发送。
        final back = planManualDuplexBack(pages);
        passSheets = _sheetsOf(back);
      }
      for (final sheet in passSheets) {
        final label = sheet.map((e) => e?.toString() ?? '空白').join('/');
        if (mounted) {
          setState(() {
            _stage = '排版 $label';
            _progress = (done + 0.05) / total;
          });
        }
        final sheetClock = Stopwatch()..start();
        final raster = await _renderSheet(sheet);
        await PrintTrace.log('排版完成 $label '
            '${raster.$2}x${raster.$3} ${raster.$1.length}B '
            '${sheetClock.elapsedMilliseconds}ms');
        for (var c = 0; c < _opts.copies; c++) {
          if (mounted) {
            setState(() {
              _stage = '发送第 ${done + 1}/$total 张';
              _progress = (done + 0.6) / total;
            });
          }
          final sendClock = Stopwatch()..start();
          await PrintTrace.log(
              '送印 ${done + 1}/$total usable=${widget.printer.usableProtocols} '
              'fmts=0x${_formatsMask().toRadixString(16)} dpi=300 '
              'duplex=${!manual && _opts.sides == SidesMode.autoDuplex ? 1 : 0} '
              'color=${_opts.color == ColorMode.color}');
          final err = await MikuPrintCore.printInBackground(
            ip: widget.printer.ip,
            // 传完整掩码而不是 preferred：core 按「631 优先、9100 兜底」排候选，
            // 只给 preferred 时另一边根本不会进候选表，631 一失败就无路可走。
            protocol: widget.printer.usableProtocols,
            formats: _formatsMask(),
            rgba: raster.$1,
            width: raster.$2,
            height: raster.$3,
            dpi: 300,
            duplex: !manual && _opts.sides == SidesMode.autoDuplex ? 1 : 0,
            color: _opts.color == ColorMode.color,
          );
          await PrintTrace.log(
              '送印返回 err=${err ?? "-"} ${sendClock.elapsedMilliseconds}ms');
          if (err != null) throw Exception(err);
          done++;
          if (mounted) setState(() => _progress = done / total);
        }
      }
    }

    await PrintTrace.log('光栅完成');
    _markSent();
  }

  /// 选中的页码（升序）。空集就是「一页都没选」，不再当作全选。
  List<int> get _pagesToPrint => _selected.toList()..sort();

  /// 把一组页按每面页数切成「张」。
  List<List<int?>> _sheetsOf(List<int?> pages) {
    final per = _opts.pagesPerSheet <= 0 ? 1 : _opts.pagesPerSheet;
    final out = <List<int?>>[];
    for (var i = 0; i < pages.length; i += per) {
      out.add(pages.sublist(i, i + per > pages.length ? pages.length : i + per));
    }
    return out;
  }

  /// 单页渲染成 ui.Image，宽度取目标像素（缓存按 100 px 归档）。
  /// 超过 800 px 的按需现渲现弃，不留在缓存里。
  Future<ui.Image?> _pageImage(int pageNo, int targetW) {
    final bucket = (targetW / 100).ceil() * 100;
    final key = '$pageNo@$bucket';
    if (bucket >= 800) return _renderPageImage(pageNo, bucket);
    return _pageCache.putIfAbsent(key, () => _renderPageImage(pageNo, bucket));
  }

  Future<ui.Image?> _renderPageImage(int pageNo, int bucket) async {
      if (_isImage) {
        final bytes = await File(_path!).readAsBytes();
        final codec = await ui.instantiateImageCodec(bytes, targetWidth: bucket);
        return (await codec.getNextFrame()).image;
      }
      final doc = _doc;
      if (doc == null || pageNo < 1 || pageNo > doc.pages.length) return null;
      final page = doc.pages[pageNo - 1];
      final w = bucket;
      final h = (page.height / page.width * w).round().clamp(1, 20000);
      final img = await page.render(
        width: w,
        height: h,
        fullWidth: page.width,
        fullHeight: page.height,
      );
      if (img == null) return null;
      final completer = Completer<ui.Image>();
      ui.decodeImageFromPixels(
        img.pixels,
        img.width,
        img.height,
        ui.PixelFormat.rgba8888,
        completer.complete,
      );
      return completer.future;
  }

  /// 把一组页拼到一张纸上（预览与出墨共用这一套几何）。
  /// group 里的 null 是手动双面的占位空白页，占一格但不画内容。
  Future<ui.Image?> _composeSheet(List<int?> group, int w, int h,
      {bool forPrint = false}) async {
    final recorder = ui.PictureRecorder();
    final canvas = Canvas(recorder, Rect.fromLTWH(0, 0, w.toDouble(), h.toDouble()));
    canvas.drawRect(
      Rect.fromLTWH(0, 0, w.toDouble(), h.toDouble()),
      Paint()..color = const Color(0xFFFFFFFF),
    );

    final used = <ui.Image>[];
    final cells = SheetLayout.cells(Rect.fromLTWH(0, 0, w.toDouble(), h.toDouble()), group.length);
    for (var i = 0; i < group.length && i < cells.length; i++) {
      final pageNo = group[i];
      if (pageNo == null) continue;
      final cell = cells[i];
      final img = await _pageImage(pageNo, cell.width.round());
      if (img == null) {
        // 预览可以少一页，出墨不行：缺页会静默印出一份内容不全的文档。
        if (forPrint) throw Exception('第 $pageNo 页排版失败');
        continue;
      }
      final src = Rect.fromLTWH(0, 0, img.width.toDouble(), img.height.toDouble());
      canvas.drawImageRect(
        img,
        src,
        SheetLayout.fit(Size(img.width.toDouble(), img.height.toDouble()), cell),
        Paint()
          ..filterQuality = FilterQuality.high
          ..isAntiAlias = true,
      );
      // 出墨路径的大图不进缓存，等整张画完再放，避免整份文档堆在内存里。
      if (forPrint) used.add(img);
    }

    final pic = recorder.endRecording();
    final out = await pic.toImage(w, h);
    pic.dispose();
    for (final i in used) {
      i.dispose();
    }
    return out;
  }

  /// 一张纸出成 RGBA，交给核心编码。失败必须抛出：少印一张也要让用户知道。
  Future<(Uint8List, int, int)> _renderSheet(List<int?> group, {int dpi = 300}) async {
    final w = _opts.paper.pxWidth(dpi);
    final h = _opts.paper.pxHeight(dpi);
    final img = await _composeSheet(group, w, h, forPrint: true);
    if (img == null) throw Exception('排版失败');
    final data = await img.toByteData(format: ui.ImageByteFormat.rawRgba);
    img.dispose();
    if (data == null) throw Exception('排版失败');
    return (data.buffer.asUint8List(), w, h);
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
    return PopScope(
      canPop: !_sending,
      child: Scaffold(
        appBar: AppBar(
          title: const Text('打印'),
          actions: [
            if (_path != null)
              IconButton(
                tooltip: '更换文件',
                icon: const Icon(Icons.folder_open_outlined),
                onPressed: _sending || _opening ? null : _pickFile,
              ),
            IconButton(
              tooltip: '页面选择',
              icon: const Icon(Icons.filter_none),
              onPressed: (_pageCount <= 1 || _sending) ? null : _openPagePicker,
            ),
            IconButton(
              tooltip: '设置',
              icon: const Icon(Icons.tune),
              onPressed: _sending ? null : _openSettings,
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
      ),
    );
  }

  Widget _buildPreview() {
    if (_opening) {
      return const Center(child: CircularProgressIndicator());
    }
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

    if (_pagesToPrint.isEmpty) {
      return const Center(
        child: Text('未选择页面', style: TextStyle(fontSize: 14, color: MikuColors.textSecondary)),
      );
    }

    // 文档本来就是 A4、纸型也是 A4 时，排版是恒等变换 —— 直接给矢量预览，
    // 别走「渲染成位图再贴一次」那条路，贴一次就糊一次。
    final doc = _doc;
    if (!_isImage && doc != null && doc.pages.isNotEmpty && _opts.pagesPerSheet <= 1) {
      final p0 = doc.pages.first;
      final srcAspect = p0.width / p0.height;
      final paperAspect = _opts.paper.width300 / _opts.paper.height300;
      if ((srcAspect - paperAspect).abs() < 0.02) {
        return Stack(
          children: [
            Positioned.fill(
              child: Padding(
                padding: const EdgeInsets.all(16),
                child: Container(
                  decoration: const BoxDecoration(
                    boxShadow: [
                      BoxShadow(
                        color: Colors.black54,
                        blurRadius: 16,
                        offset: Offset(0, 6),
                      ),
                    ],
                  ),
                  child: PdfViewer.file(_path!),
                ),
              ),
            ),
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
    }

    // 预览按屏幕实际像素渲染，别拿固定的 900 px 去拉伸。
    final mq = MediaQuery.of(context);
    final pw = (mq.size.width * mq.devicePixelRatio).clamp(720, 1600).round();
    final ph = (pw * _opts.paper.height300 / _opts.paper.width300).round();

    final sheets = _sheetsOf(_pagesToPrint);
    final idx = _previewSheetIndex.clamp(0, sheets.length - 1).toInt();
    final key =
        '${_path}|${_pagesToPrint.join(',')}|${_opts.pagesPerSheet}|${_opts.paper.index}|$_pageCount|$pw|$idx';
    if (_previewKey != key) {
      final stale = _previewFuture;
      if (stale != null) stale.then((i) => i?.dispose());
      _previewKey = key;
      _previewFuture = _composeSheet(sheets[idx], pw, ph);
    }

    return Stack(
      children: [
        Positioned.fill(
          child: Center(
            child: FutureBuilder<ui.Image?>(
              future: _previewFuture,
              builder: (_, snap) {
                final img = snap.data;
                if (img == null) {
                  return const SizedBox(
                    width: 26,
                    height: 26,
                    child: CircularProgressIndicator(strokeWidth: 2.5),
                  );
                }
                return Padding(
                  padding: const EdgeInsets.all(16),
                  child: AspectRatio(
                    aspectRatio: pw / ph,
                    child: DecoratedBox(
                      decoration: const BoxDecoration(
                        boxShadow: [
                          BoxShadow(
                            color: Colors.black54,
                            blurRadius: 16,
                            offset: Offset(0, 6),
                          ),
                        ],
                      ),
                      child: ClipRect(
                        child: InteractiveViewer(
                          minScale: 1,
                          maxScale: 5,
                          child: RawImage(
                            image: img,
                            fit: BoxFit.contain,
                            filterQuality: FilterQuality.high,
                          ),
                        ),
                      ),
                    ),
                  ),
                );
              },
            ),
          ),
        ),
        if (sheets.length > 1)
          Positioned(
            left: 0,
            right: 0,
            bottom: 12,
            child: Center(child: _buildSheetPager(idx, sheets.length)),
          ),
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

  Widget _buildSheetPager(int idx, int count) {
    return Container(
      decoration: BoxDecoration(
        color: Colors.black54,
        borderRadius: BorderRadius.circular(MikuRadius.sm),
        border: Border.all(color: Colors.white24),
      ),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          _pagerButton(Icons.chevron_left, () {
            setState(() => _previewSheetIndex = (idx - 1 + count) % count);
          }),
          Padding(
            padding: const EdgeInsets.symmetric(horizontal: 4),
            child: Text(
              '${idx + 1} / $count',
              style: const TextStyle(fontSize: 12, color: Colors.white),
            ),
          ),
          _pagerButton(Icons.chevron_right, () {
            setState(() => _previewSheetIndex = (idx + 1) % count);
          }),
        ],
      ),
    );
  }

  Widget _pagerButton(IconData icon, VoidCallback onTap) {
    return InkWell(
      borderRadius: BorderRadius.circular(MikuRadius.sm),
      onTap: onTap,
      child: Padding(
        padding: const EdgeInsets.all(6),
        child: Icon(icon, size: 18, color: Colors.white),
      ),
    );
  }

  /// 长按打印机那一行才进来。普通用户看不到，也就不会被这些字打扰。
  Future<void> _openDiagnostics() async {
    await PrintTrace.ensureLoaded();
    var lines = await PrintTrace.tail(40);
    if (!mounted) return;

    await showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setSheet) => SafeArea(
          child: SingleChildScrollView(
            padding: const EdgeInsets.fromLTRB(16, 0, 16, 18),
            child: Column(
              mainAxisSize: MainAxisSize.min,
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Row(
                  children: [
                    const Text('诊断', style: TextStyle(fontSize: 16)),
                    const Spacer(),
                    Text('${lines.length} 行',
                        style: const TextStyle(
                            fontSize: 12, color: MikuColors.textSecondary)),
                  ],
                ),
                SwitchListTile(
                  contentPadding: EdgeInsets.zero,
                  dense: true,
                  title: const Text('记录打印日志', style: TextStyle(fontSize: 14)),
                  value: PrintTrace.enabled,
                  onChanged: (v) async {
                    await PrintTrace.setEnabled(v);
                    final fresh = await PrintTrace.tail(40);
                    setSheet(() => lines = fresh);
                  },
                ),
                Container(
                  width: double.infinity,
                  constraints: const BoxConstraints(maxHeight: 240),
                  padding: const EdgeInsets.all(10),
                  decoration: BoxDecoration(
                    color: Colors.black.withOpacity(0.35),
                    borderRadius: BorderRadius.circular(8),
                  ),
                  child: SingleChildScrollView(
                    child: SelectableText(
                      lines.isEmpty
                          ? (PrintTrace.enabled ? '还没有记录' : '日志未开启')
                          : lines.join('\n'),
                      style: const TextStyle(
                          fontSize: 11, fontFamily: 'monospace', height: 1.45),
                    ),
                  ),
                ),
                const SizedBox(height: 6),
                Row(
                  children: [
                    TextButton(
                      onPressed: lines.isEmpty
                          ? null
                          : () async {
                              await Clipboard.setData(
                                  ClipboardData(text: lines.join('\n')));
                              if (ctx.mounted) Navigator.of(ctx).pop();
                            },
                      child: const Text('复制'),
                    ),
                    TextButton(
                      onPressed: () async {
                        await PrintTrace.clear();
                        setSheet(() => lines = const []);
                      },
                      child: const Text('清空'),
                    ),
                    const Spacer(),
                    TextButton(
                      onPressed: () => Navigator.of(ctx).pop(),
                      child: const Text('关闭'),
                    ),
                  ],
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }

  Widget _buildPrinterLine() {
    final p = widget.printer;
    final summary = [
      _opts.paper.label,
      _opts.colorLabel,
      if (_opts.pagesPerSheet > 1) '${_opts.pagesPerSheet}页/面',
      _opts.sidesLabel,
      '${_opts.copies} 份',
    ].join(' · ');
    return Container(
      decoration: BoxDecoration(
        color: MikuColors.card,
        border: Border(
          top: BorderSide(color: MikuColors.divider),
        ),
      ),
      child: InkWell(
        onTap: _sending ? null : _openSettings,
        onLongPress: _openDiagnostics,
        child: Padding(
          padding: const EdgeInsets.fromLTRB(16, 10, 12, 10),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Row(
                children: [
                  Expanded(
                    child: Text(
                      p.displayName,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(fontSize: 15),
                    ),
                  ),
                  if (_pageCount > 0)
                    InkWell(
                      borderRadius: BorderRadius.circular(MikuRadius.sm),
                      onTap: (_sending || _pageCount <= 1) ? null : _openPagePicker,
                      child: Container(
                        padding:
                            const EdgeInsets.symmetric(horizontal: 9, vertical: 4),
                        decoration: BoxDecoration(
                          borderRadius: BorderRadius.circular(MikuRadius.sm),
                          border: Border.all(color: MikuColors.primary),
                        ),
                        child: Text(
                          '${_selected.length}/$_pageCount 页',
                          style: const TextStyle(
                              fontSize: 12, color: MikuColors.primary),
                        ),
                      ),
                    ),
                ],
              ),
              const SizedBox(height: 6),
              Row(
                children: [
                  Expanded(
                    child: Text(
                      summary,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                          fontSize: 12, color: MikuColors.textSecondary),
                    ),
                  ),
                  const SizedBox(width: 6),
                  const Icon(Icons.tune, size: 14, color: MikuColors.textSecondary),
                ],
              ),
            ],
          ),
        ),
      ),
    );
  }

  Widget _buildPrintBar() {
    final enabled = _path != null && !_sending;
    final color = _path == null ? _barDisabled : _barColor;
    return SafeArea(
      top: false,
      child: Padding(
        padding: const EdgeInsets.fromLTRB(16, 10, 16, 14),
        child: Material(
          color: color,
          borderRadius: BorderRadius.circular(MikuRadius.md),
          clipBehavior: Clip.antiAlias,
          child: InkWell(
            borderRadius: BorderRadius.circular(MikuRadius.md),
            onTap: enabled ? _submit : null,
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
                  : _justSent
                      ? const Row(
                          mainAxisSize: MainAxisSize.min,
                          children: [
                            Icon(Icons.check_circle_outline,
                                size: 20, color: Colors.white),
                            SizedBox(width: 6),
                            Text(
                              '已发送',
                              style: TextStyle(
                                  fontSize: 17,
                                  fontWeight: FontWeight.w600,
                                  color: Colors.white),
                            ),
                          ],
                        )
                      : Text(
                          _path == null ? '选择文件后打印' : '打印',
                          style: TextStyle(
                            fontSize: 17,
                            fontWeight: FontWeight.w600,
                            color: _path == null ? Colors.white38 : Colors.white,
                          ),
                        ),
            ),
          ),
        ),
      ),
    );
  }
}
