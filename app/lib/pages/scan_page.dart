import 'dart:io';

import 'package:flutter/material.dart';

import '../models/printer_device.dart';
import '../models/scanner_caps.dart';
import '../services/mikuprint_ffi.dart';
import '../services/scan_store.dart';
import '../theme/app_theme.dart';

/// 扫描页：先扫进应用内部存储，页可以删、可以补扫，
/// 最后导出成图片或合并成一个 PDF。
class ScanPage extends StatefulWidget {
  final PrinterProfile printer;

  const ScanPage({super.key, required this.printer});

  @override
  State<ScanPage> createState() => _ScanPageState();
}

class _ScanPageState extends State<ScanPage> {
  static const _barColor = Color(0xFF2F6BEA);

  ScannerCaps? _caps;
  bool _loadingCaps = true;
  String? _capsError;

  ScanSource _source = ScanSource.platen;
  ScanColor _color = ScanColor.rgb;
  int _dpi = 300;

  final List<String> _pages = [];
  Directory? _session;
  int _index = 0; // 文件序号只增不减，删页不会撞名

  bool _busy = false;
  bool _scanning = false;
  bool _stopRequested = false;
  String _status = '';

  @override
  void initState() {
    super.initState();
    _loadCaps();
  }

  @override
  void dispose() {
    // 暂存目录随页面一起清掉，导出过的副本不受影响。
    final dir = _session?.path;
    if (dir != null) ScanStore.discard(dir);
    super.dispose();
  }

  Future<void> _loadCaps() async {
    setState(() {
      _loadingCaps = true;
      _capsError = null;
    });

    final caps = await MikuPrintCore.scannerCapsInBackground(widget.printer.ip);
    if (!mounted) return;

    if (caps == null) {
      setState(() {
        _loadingCaps = false;
        _capsError = widget.printer.scanProtocols == 0
            ? '这台设备没有扫描单元'
            : '读不到扫描仪能力，可能只支持私有协议';
      });
      return;
    }

    _session ??= await ScanStore.newSession();
    if (!mounted) return;
    setState(() {
      _loadingCaps = false;
      _caps = caps;
      _source = caps.sourceOr(_source);
      _color = caps.colorOr(_color);
      _dpi = caps.resolutions.contains(_dpi)
          ? _dpi
          : caps.resolutions.contains(300)
              ? 300
              : caps.resolutions.last;
    });
  }

  void _cycleSource() {
    final list = _caps?.sources ?? const [];
    if (list.length < 2) return;
    setState(() => _source = list[(list.indexOf(_source) + 1) % list.length]);
  }

  void _cycleColor() {
    final list = _caps?.colors ?? const [];
    if (list.length < 2) return;
    setState(() => _color = list[(list.indexOf(_color) + 1) % list.length]);
  }

  void _cycleDpi() {
    final list = _caps?.resolutions ?? const [];
    if (list.length < 2) return;
    setState(() => _dpi = list[(list.indexOf(_dpi) + 1) % list.length]);
  }

  // ---------- 扫描 ----------

  Future<void> _scan() async {
    if (_busy) return;
    final caps = _caps;
    final session = _session;
    if (caps == null || session == null) return;

    setState(() {
      _busy = true;
      _scanning = true;
      _stopRequested = false;
      _status = '正在连接扫描仪…';
    });

    final begin = await MikuPrintCore.scanBeginInBackground(
      ip: widget.printer.ip,
      source: _source.code,
      color: _color.code,
      dpi: _dpi,
      width: caps.maxWidth,
      height: caps.maxHeight,
    );
    if (!mounted) return;
    if (begin.job.isEmpty) {
      setState(() {
        _busy = false;
        _scanning = false;
        _status = '';
      });
      _toast(begin.error);
      return;
    }

    var failed = '';
    while (true) {
      setState(() => _status = _stopRequested
          ? '正在停止…'
          : '正在扫描第 ${_pages.length + 1} 页${_source.isFeeder ? ' · 点击停止' : ''}');
      final r = await MikuPrintCore.scanNextInBackground(
        ip: widget.printer.ip,
        jobPath: begin.job,
        dir: session.path,
        index: _index + 1,
      );
      if (!mounted) return;
      if (r.rc < 0) {
        failed = r.error;
        break;
      }
      if (r.rc == 0) break;

      _index++;
      setState(() => _pages.add(r.path));

      // 平板一次只出一页，剩下的交给「继续扫描」。
      if (_source == ScanSource.platen) break;
      if (_stopRequested) break;
    }

    if (!mounted) return;
    setState(() {
      _busy = false;
      _scanning = false;
      _status = '';
    });
    if (failed.isNotEmpty) _toast(failed);
  }

  void _stopScan() {
    if (!_scanning || _stopRequested) return;
    setState(() {
      _stopRequested = true;
      _status = '正在停止…';
    });
  }

  void _toast(String msg) {
    if (!mounted || msg.isEmpty) return;
    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(content: Text(msg), duration: const Duration(seconds: 3)),
    );
  }

  void _removePage(int i) {
    final path = _pages[i];
    setState(() => _pages.removeAt(i));
    try {
      final f = File(path);
      if (f.existsSync()) f.deleteSync();
    } catch (_) {
      // 删不掉就留着，导出时只按列表走
    }
  }

  Future<bool> _confirmClear() async {
    final ok = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('清空扫描'),
        content: Text('清空已扫描的 ${_pages.length} 页？'),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(false),
            child: const Text('取消'),
          ),
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(true),
            child: const Text('清空', style: TextStyle(color: MikuColors.danger)),
          ),
        ],
      ),
    );
    return ok == true;
  }

  void _clearAll() {
    for (final p in List.of(_pages)) {
      try {
        File(p).deleteSync();
      } catch (_) {}
    }
    setState(_pages.clear);
  }

  Future<bool> _confirmLeave() async {
    final ok = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('离开扫描'),
        content: Text('有 ${_pages.length} 页尚未导出，离开后将清空暂存'),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(false),
            child: const Text('继续编辑'),
          ),
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(true),
            child: const Text('离开', style: TextStyle(color: MikuColors.danger)),
          ),
        ],
      ),
    );
    return ok == true;
  }

  // ---------- 导出 ----------

  Future<void> _export() async {
    final choice = await showModalBottomSheet<String>(
      context: context,
      builder: (ctx) => SafeArea(
        child: SingleChildScrollView(
          padding: const EdgeInsets.fromLTRB(16, 0, 16, 22),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Text('导出 ${_pages.length} 页',
                  style: const TextStyle(fontSize: 17)),
              const SizedBox(height: 16),
              _ExportTile(
                icon: Icons.image_outlined,
                title: '图片',
                subtitle: '每页一张 JPEG，存到自选目录',
                onTap: () => Navigator.of(ctx).pop('image'),
              ),
              const SizedBox(height: 10),
              _ExportTile(
                icon: Icons.picture_as_pdf_outlined,
                title: 'PDF',
                subtitle: _pages.length > 1 ? '多页合并成一个 PDF' : '存成一个 PDF',
                onTap: () => Navigator.of(ctx).pop('pdf'),
              ),
            ],
          ),
        ),
      ),
    );
    if (choice == null || !mounted) return;

    setState(() {
      _busy = true;
      _status = choice == 'pdf' ? '正在生成 PDF…' : '正在导出图片…';
    });

    final result = choice == 'pdf'
        ? await ScanStore.exportPdf(List.of(_pages))
        : await ScanStore.exportImages(List.of(_pages));

    if (!mounted) return;
    setState(() {
      _busy = false;
      _status = '';
    });

    if (result.cancelled) return; // 用户取消，静默
    if (result.error.isNotEmpty) {
      _toast(result.error);
      return;
    }
    _toast('已导出到 ${result.path}');
  }

  void _preview(int i) {
    showDialog<void>(
      context: context,
      builder: (_) => _ScanPreviewDialog(
        paths: List.of(_pages),
        initialIndex: i,
        onDelete: (path) {
          final idx = _pages.indexOf(path);
          if (idx >= 0) _removePage(idx);
        },
      ),
    );
  }

  // ---------- 界面 ----------

  @override
  Widget build(BuildContext context) {
    return PopScope(
      canPop: _pages.isEmpty && !_busy,
      onPopInvokedWithResult: (didPop, result) async {
        if (didPop) return;
        if (_busy) return;
        final leave = await _confirmLeave();
        if (leave && mounted) Navigator.of(context).pop();
      },
      child: Scaffold(
        appBar: AppBar(
          title: const Text('扫描'),
          actions: [
            if (_pages.isNotEmpty && !_busy)
              IconButton(
                tooltip: '清空',
                icon: const Icon(Icons.delete_sweep_outlined),
                onPressed: () async {
                  if (await _confirmClear() && mounted) _clearAll();
                },
              ),
          ],
        ),
        body: Column(
          children: [
            _buildOptions(),
            Expanded(
              child: _capsError != null
                  ? _buildCapsError()
                  : _pages.isEmpty
                      ? _buildHint()
                      : _buildGrid(),
            ),
          ],
        ),
        bottomNavigationBar: _buildBar(),
      ),
    );
  }

  Widget _buildOptions() {
    final caps = _caps;
    final busy = _busy || _loadingCaps || caps == null;
    return Container(
      width: double.infinity,
      padding: const EdgeInsets.fromLTRB(16, 12, 16, 12),
      color: MikuColors.card,
      child: Wrap(
        spacing: 8,
        runSpacing: 8,
        children: [
          _OptionChip(
            icon: Icons.input,
            label: _source.label,
            enabled: !busy && (caps?.sources.length ?? 0) > 1,
            onTap: _cycleSource,
          ),
          _OptionChip(
            icon: Icons.palette_outlined,
            label: _color.label,
            enabled: !busy && (caps?.colors.length ?? 0) > 1,
            onTap: _cycleColor,
          ),
          _OptionChip(
            icon: Icons.high_quality_outlined,
            label: '$_dpi dpi',
            enabled: !busy && (caps?.resolutions.length ?? 0) > 1,
            onTap: _cycleDpi,
          ),
        ],
      ),
    );
  }

  Widget _buildHint() {
    final hint = _caps?.hintFor(_source) ??
        (_loadingCaps ? '正在读取扫描仪…' : '这台扫描仪用不了');
    return Center(
      child: Column(
        mainAxisAlignment: MainAxisAlignment.center,
        children: [
          Image.asset(
            'assets/icons/scan_hero.png',
            height: 150,
            errorBuilder: (_, __, ___) => Icon(Icons.document_scanner_outlined,
                size: 96, color: Colors.white.withOpacity(0.22)),
          ),
          const SizedBox(height: 20),
          Text(hint,
              style: const TextStyle(fontSize: 14, color: MikuColors.textSecondary)),
          if (_source.isFeeder) ...[
            const SizedBox(height: 6),
            const Text('扫完一叠会自动停',
                style: TextStyle(fontSize: 12, color: MikuColors.textSecondary)),
          ],
        ],
      ),
    );
  }

  Widget _buildCapsError() {
    return Center(
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 32),
        child: Column(
          mainAxisAlignment: MainAxisAlignment.center,
          children: [
            const Icon(Icons.error_outline, size: 72, color: MikuColors.danger),
            const SizedBox(height: 18),
            Text(_capsError!,
                textAlign: TextAlign.center,
                style: const TextStyle(fontSize: 14, color: MikuColors.textSecondary)),
            const SizedBox(height: 20),
            OutlinedButton.icon(
              onPressed: _loadCaps,
              icon: const Icon(Icons.refresh, size: 18, color: MikuColors.primary),
              label: const Text('重试', style: TextStyle(color: MikuColors.primary)),
              style: OutlinedButton.styleFrom(
                side: const BorderSide(color: MikuColors.primary, width: 1.5),
              ),
            ),
          ],
        ),
      ),
    );
  }

  Widget _buildGrid() {
    return LayoutBuilder(
      builder: (context, constraints) {
        final cols = (constraints.maxWidth / 180).floor().clamp(2, 5).toInt();
        return GridView.builder(
          padding: const EdgeInsets.all(16),
          gridDelegate: SliverGridDelegateWithFixedCrossAxisCount(
            crossAxisCount: cols,
            mainAxisSpacing: 12,
            crossAxisSpacing: 12,
            childAspectRatio: 0.72,
          ),
          itemCount: _pages.length,
          itemBuilder: (_, i) {
            return GestureDetector(
              onTap: () => _preview(i),
              child: Container(
                decoration: BoxDecoration(
                  color: Colors.white,
                  borderRadius: BorderRadius.circular(MikuRadius.input),
                  border: Border.all(color: MikuColors.divider),
                ),
                clipBehavior: Clip.antiAlias,
                child: Stack(
                  fit: StackFit.expand,
                  children: [
                    Image.file(File(_pages[i]), fit: BoxFit.contain),
                    Positioned(
                      left: 6,
                      top: 6,
                      child: Container(
                        padding: const EdgeInsets.symmetric(horizontal: 7, vertical: 2),
                        decoration: BoxDecoration(
                          color: Colors.black54,
                          borderRadius: BorderRadius.circular(6),
                        ),
                        child: Text('${i + 1}',
                            style: const TextStyle(fontSize: 11, color: Colors.white)),
                      ),
                    ),
                    Positioned(
                      right: 2,
                      top: 2,
                      child: IconButton(
                        tooltip: '删除这页',
                        icon: const Icon(Icons.cancel, size: 20, color: Colors.black54),
                        onPressed: _busy ? null : () => _removePage(i),
                      ),
                    ),
                  ],
                ),
              ),
            );
          },
        );
      },
    );
  }

  Widget _buildBar() {
    Widget bar = Container(
      height: 56,
      alignment: Alignment.center,
      child: _busy
          ? Stack(
              alignment: Alignment.center,
              children: [
                const Positioned(
                  left: 0,
                  right: 0,
                  bottom: 0,
                  child: LinearProgressIndicator(
                    minHeight: 4,
                    backgroundColor: Colors.white24,
                    color: Colors.white,
                  ),
                ),
                Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 12),
                  child: Text(
                    _status.isEmpty ? '处理中…' : _status,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: const TextStyle(fontSize: 15, fontWeight: FontWeight.w600),
                  ),
                ),
              ],
            )
          : Text(
              _pages.isEmpty ? '开始扫描' : '导出（${_pages.length} 页）',
              style: const TextStyle(fontSize: 17, fontWeight: FontWeight.w600),
            ),
    );

    final showContinue = _pages.isNotEmpty && !_busy;

    return SafeArea(
      top: false,
      child: Padding(
        padding: const EdgeInsets.fromLTRB(16, 10, 16, 14),
        child: Row(
          children: [
            if (showContinue) ...[
              Expanded(
                child: SizedBox(
                  height: 56,
                  child: OutlinedButton.icon(
                    onPressed: _scan,
                    icon: const Icon(Icons.add, size: 18),
                    label: const Text('继续扫描', style: TextStyle(fontSize: 15)),
                  ),
                ),
              ),
              const SizedBox(width: 12),
            ],
            Expanded(
              flex: showContinue ? 2 : 1,
              child: Material(
                color: _barColor,
                borderRadius: BorderRadius.circular(MikuRadius.md),
                clipBehavior: Clip.antiAlias,
                child: InkWell(
                  borderRadius: BorderRadius.circular(MikuRadius.md),
                  onTap: _capsError != null
                      ? _loadCaps
                      : _scanning
                          ? _stopScan
                          : _busy
                              ? null
                              : _pages.isEmpty
                                  ? _scan
                                  : _export,
                  child: bar,
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _OptionChip extends StatelessWidget {
  final IconData icon;
  final String label;
  final bool enabled;
  final VoidCallback onTap;

  const _OptionChip({
    required this.icon,
    required this.label,
    required this.enabled,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: enabled ? onTap : null,
      borderRadius: BorderRadius.circular(MikuRadius.sm),
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 7),
        decoration: BoxDecoration(
          color: enabled ? MikuColors.surfaceElevated : null,
          borderRadius: BorderRadius.circular(MikuRadius.sm),
          border: Border.all(color: enabled ? MikuColors.divider : Colors.white12),
        ),
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            Icon(icon, size: 15, color: enabled ? MikuColors.primary : Colors.white38),
            const SizedBox(width: 6),
            Text(label,
                style: TextStyle(
                    fontSize: 13, color: enabled ? Colors.white : Colors.white38)),
            if (enabled) ...[
              const SizedBox(width: 6),
              const Icon(Icons.unfold_more, size: 14, color: MikuColors.textSecondary),
            ],
          ],
        ),
      ),
    );
  }
}

class _ScanPreviewDialog extends StatefulWidget {
  final List<String> paths;
  final int initialIndex;
  final ValueChanged<String> onDelete;

  const _ScanPreviewDialog({
    required this.paths,
    required this.initialIndex,
    required this.onDelete,
  });

  @override
  State<_ScanPreviewDialog> createState() => _ScanPreviewDialogState();
}

class _ScanPreviewDialogState extends State<_ScanPreviewDialog> {
  late List<String> _paths;
  late int _current;
  bool _zoomed = false;
  int? _primaryPointer;
  double? _downX;
  DateTime? _downAt;
  bool _multiTouch = false;

  @override
  void initState() {
    super.initState();
    _paths = List.of(widget.paths);
    _current = widget.initialIndex.clamp(0, _paths.length - 1).toInt();
  }

  void _onPointerDown(PointerDownEvent e) {
    if (_primaryPointer == null) {
      _primaryPointer = e.pointer;
      _downX = e.localPosition.dx;
      _downAt = DateTime.now();
      _multiTouch = false;
    } else {
      _multiTouch = true;
    }
  }

  void _onPointerUp(PointerUpEvent e) {
    if (e.pointer != _primaryPointer) return;
    final dx = _downX == null ? 0.0 : e.localPosition.dx - _downX!;
    final ms = _downAt == null
        ? 9999
        : DateTime.now().difference(_downAt!).inMilliseconds;
    _primaryPointer = null;
    _downX = null;
    _downAt = null;
    if (_multiTouch || _zoomed || ms > 500 || dx.abs() < 50) return;
    if (dx < 0 && _current < _paths.length - 1) {
      setState(() {
        _current++;
        _zoomed = false;
      });
    } else if (dx > 0 && _current > 0) {
      setState(() {
        _current--;
        _zoomed = false;
      });
    }
  }

  void _onPointerCancel(PointerCancelEvent e) {
    if (e.pointer != _primaryPointer) return;
    _primaryPointer = null;
    _downX = null;
    _downAt = null;
  }

  void _deleteCurrent() {
    if (_paths.isEmpty) return;
    final path = _paths.removeAt(_current);
    widget.onDelete(path);
    if (_paths.isEmpty) {
      Navigator.of(context).pop();
      return;
    }
    setState(() {
      if (_current >= _paths.length) _current = _paths.length - 1;
      _zoomed = false;
    });
  }

  @override
  Widget build(BuildContext context) {
    return Dialog(
      backgroundColor: Colors.black,
      insetPadding: EdgeInsets.zero,
      child: SafeArea(
        child: Column(
          children: [
            Row(
              children: [
                IconButton(
                  tooltip: '关闭',
                  icon: const Icon(Icons.close, color: Colors.white),
                  onPressed: () => Navigator.of(context).pop(),
                ),
                Expanded(
                  child: Text(
                    '${_current + 1} / ${_paths.length}',
                    textAlign: TextAlign.center,
                    style: const TextStyle(fontSize: 15, color: Colors.white),
                  ),
                ),
                IconButton(
                  tooltip: '删除这页',
                  icon: const Icon(Icons.delete_outline, color: Colors.white),
                  onPressed: _deleteCurrent,
                ),
              ],
            ),
            Expanded(
              child: Listener(
                onPointerDown: _onPointerDown,
                onPointerUp: _onPointerUp,
                onPointerCancel: _onPointerCancel,
                child: _ZoomableScanPage(
                  key: ValueKey(_paths[_current]),
                  path: _paths[_current],
                  onZoomChanged: (z) => _zoomed = z,
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _ZoomableScanPage extends StatefulWidget {
  final String path;
  final ValueChanged<bool> onZoomChanged;

  const _ZoomableScanPage({
    required this.path,
    required this.onZoomChanged,
  });

  @override
  State<_ZoomableScanPage> createState() => _ZoomableScanPageState();
}

class _ZoomableScanPageState extends State<_ZoomableScanPage> {
  final TransformationController _tc = TransformationController();
  bool _zoomed = false;

  @override
  void dispose() {
    _tc.dispose();
    super.dispose();
  }

  void _syncZoom() {
    final zoomed = _tc.value.getMaxScaleOnAxis() > 1.01;
    if (zoomed != _zoomed) {
      setState(() => _zoomed = zoomed);
      widget.onZoomChanged(zoomed);
    }
  }

  @override
  Widget build(BuildContext context) {
    return InteractiveViewer(
      transformationController: _tc,
      maxScale: 5,
      panEnabled: _zoomed,
      onInteractionUpdate: (_) => _syncZoom(),
      onInteractionEnd: (_) => _syncZoom(),
      child: Center(
        child: Image.file(File(widget.path), fit: BoxFit.contain),
      ),
    );
  }
}

class _ExportTile extends StatelessWidget {
  final IconData icon;
  final String title;
  final String subtitle;
  final VoidCallback onTap;

  const _ExportTile({
    required this.icon,
    required this.title,
    required this.subtitle,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: onTap,
      borderRadius: BorderRadius.circular(12),
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 12),
        decoration: BoxDecoration(
          borderRadius: BorderRadius.circular(12),
          border: Border.all(color: MikuColors.divider),
        ),
        child: Row(
          children: [
            Icon(icon, size: 26, color: MikuColors.primary),
            const SizedBox(width: 14),
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(title, style: const TextStyle(fontSize: 15)),
                  const SizedBox(height: 2),
                  Text(subtitle,
                      style: const TextStyle(
                          fontSize: 12, color: MikuColors.textSecondary)),
                ],
              ),
            ),
            const Icon(Icons.chevron_right, color: MikuColors.textSecondary),
          ],
        ),
      ),
    );
  }
}
