import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/paper.dart';
import '../models/print_options.dart';
import '../models/printer_device.dart';
import '../services/app_settings.dart';
import '../services/mikuprint_ffi.dart';
import '../services/print_trace.dart';
import '../services/printer_store.dart';
import '../theme/app_theme.dart';
import 'device_select_page.dart';
import 'print_page.dart';
import 'scan_page.dart';

/// 首页：顶部横向设备卡（最右是「添加打印机」），下面是打印与扫描两个入口。
class HomePage extends StatefulWidget {
  const HomePage({super.key});

  @override
  State<HomePage> createState() => _HomePageState();
}

class _HomePageState extends State<HomePage> {
  final List<PrinterProfile> _devices = [];
  int _active = 0;
  final ScrollController _stripCtrl = ScrollController();
  PaperSize _defaultPaper = PaperSize.a4;
  bool _refreshing = false;

  PrinterProfile? get _current => _devices.isEmpty ? null : _devices[_active];

  @override
  void initState() {
    super.initState();
    _restore();
  }

  @override
  void dispose() {
    _stripCtrl.dispose();
    super.dispose();
  }

  Future<void> _restore() async {
    final saved = await PrinterStore.load();
    final settings = await AppSettings.load();
    if (!mounted || saved.isEmpty) return;
    var idx = saved.indexWhere((d) => d.ip == settings.activePrinterIp);
    if (idx < 0) idx = 0;
    setState(() {
      _devices
        ..clear()
        ..addAll(saved);
      _defaultPaper = settings.paper;
      _active = idx;
    });
    _scrollToDevice(idx);
    _refreshActive();
  }

  Future<void> _saveActive() async {
    final dev = _current;
    if (dev == null) return;
    final s = await AppSettings.load();
    await AppSettings.save(s.copyWith(activePrinterIp: dev.ip));
  }

  Future<PrinterProfile?> _probeLive(String ip) async {
    try {
      return await MikuPrintCore.ippInBackground(ip);
    } catch (_) {
      return null;
    }
  }

  Future<void> _refreshActive() async {
    final dev = _current;
    if (dev == null || _refreshing) return;
    setState(() => _refreshing = true);
    final p = await _probeLive(dev.ip);
    if (!mounted) return;
    final i = _devices.indexWhere((d) => d.ip == dev.ip);
    final ok = p != null;
    final newState = p?.state ?? 0;
    final newMsg = p?.stateMessage ?? '';
    setState(() {
      _refreshing = false;
      if (i < 0) return;
      _devices[i].online = ok;
      if (ok) {
        _devices[i].state = newState;
        _devices[i].stateMessage = newMsg;
      }
    });
  }

  void _scrollToDevice(int index) {
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (!_stripCtrl.hasClients) return;
      final target = (index * 222.0)
          .clamp(0.0, _stripCtrl.position.maxScrollExtent)
          .toDouble();
      _stripCtrl.animateTo(
        target,
        duration: const Duration(milliseconds: 260),
        curve: Curves.easeOut,
      );
    });
  }

  void _persist() => PrinterStore.save(List.of(_devices));

  Future<void> _deleteDevice(int index) async {
    final dev = _devices[index];
    final ok = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('移除打印机'),
        content: Text('不再保留 ${dev.displayName}（${dev.ip}）？'),
        actions: [
          TextButton(onPressed: () => Navigator.of(ctx).pop(false), child: const Text('取消')),
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(true),
            child: const Text('移除', style: TextStyle(color: MikuColors.danger)),
          ),
        ],
      ),
    );
    if (ok != true || !mounted) return;
    setState(() {
      _devices.removeAt(index);
      if (_active >= _devices.length) _active = _devices.isEmpty ? 0 : _devices.length - 1;
    });
    _persist();
    if (_devices.isEmpty) {
      final s = await AppSettings.load();
      await AppSettings.save(s.copyWith(activePrinterIp: ''));
    } else {
      _saveActive();
    }
  }

  Future<void> _onCardMenu(int index, String action) async {
    if (index < 0 || index >= _devices.length) return;
    final dev = _devices[index];
    if (action == 'remove') {
      await _deleteDevice(index);
      return;
    }
    if (action == 'detail') {
      await showModalBottomSheet<void>(
        context: context,
        isScrollControlled: true,
        builder: (_) => DeviceProfileSheet(profile: dev, showUseButton: false),
      );
      return;
    }
    if (action == 'reprobe') {
      final p = await _probeLive(dev.ip);
      if (!mounted) return;
      if (p == null) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('无法连接 ${dev.ip}'), duration: const Duration(seconds: 2)),
        );
        return;
      }
      if (index < _devices.length) {
        setState(() => _devices[index] = p);
        _persist();
      }
    }
  }

  Future<void> _openDeviceSheet() async {
    final picked = await Navigator.of(context).push<PrinterProfile>(
      MaterialPageRoute(builder: (_) => DeviceSelectPage(registered: _devices)),
    );
    if (!mounted || picked == null) return;
    setState(() {
      final i = _devices.indexWhere((d) => d.ip == picked.ip);
      if (i >= 0) {
        _devices[i] = picked;
        _active = i;
      } else {
        _devices.add(picked);
        _active = _devices.length - 1;
      }
    });
    _persist();
    _saveActive();
    _scrollToDevice(_active);
  }

  Future<void> _onPrint() async {
    final dev = _current;
    if (dev == null) {
      _openDeviceSheet();
      return;
    }
    if (!dev.hasPrinter) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('该设备不支持打印'), duration: Duration(seconds: 2)),
      );
      return;
    }
    await Navigator.of(context).push(
      MaterialPageRoute(builder: (_) => PrintPage(printer: dev)),
    );
    if (mounted) _refreshActive();
  }

  Future<void> _onScan() async {
    final dev = _current;
    if (dev == null) {
      _openDeviceSheet();
      return;
    }
    if (!dev.hasScanner) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('该设备没有扫描单元'), duration: Duration(seconds: 2)),
      );
      return;
    }
    await Navigator.of(context).push(
      MaterialPageRoute(builder: (_) => ScanPage(printer: dev)),
    );
    if (mounted) _refreshActive();
  }

  /// 设置：只放「新任务默认值」与版本，别把打印页里的逐次选项搬上来。
  Future<void> _openSettings() async {
    var s = await AppSettings.load();
    await PrintTrace.ensureLoaded();
    if (!mounted) return;
    await showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setSheet) {
          Future<void> update(AppSettings next) async {
            setSheet(() => s = next);
            if (mounted) setState(() => _defaultPaper = next.paper);
            await AppSettings.save(next);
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
                  const Text('默认纸型',
                      style: TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
                  const SizedBox(height: 8),
                  Wrap(
                    spacing: 8,
                    runSpacing: 8,
                    children: PaperSize.values.map((p) {
                      return ChoiceChip(
                        label: Text(p.label),
                        selected: s.paper == p,
                        onSelected: (_) => update(s.copyWith(paper: p)),
                      );
                    }).toList(),
                  ),
                  const SizedBox(height: 16),
                  const Text('默认色彩',
                      style: TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
                  const SizedBox(height: 8),
                  SegmentedButton<ColorMode>(
                    segments: const [
                      ButtonSegment(value: ColorMode.mono, label: Text('黑白')),
                      ButtonSegment(value: ColorMode.color, label: Text('彩色')),
                    ],
                    selected: {s.color},
                    onSelectionChanged: (v) => update(s.copyWith(color: v.first)),
                  ),
                  const SizedBox(height: 22),
                  const Divider(height: 1),
                  SwitchListTile(
                    contentPadding: EdgeInsets.zero,
                    dense: true,
                    title: const Text('诊断日志', style: TextStyle(fontSize: 14)),
                    subtitle: const Text('记录打印过程，便于排查',
                        style: TextStyle(fontSize: 11, color: MikuColors.textSecondary)),
                    value: PrintTrace.enabled,
                    onChanged: (v) async {
                      await PrintTrace.setEnabled(v);
                      setSheet(() {});
                    },
                  ),
                  if (PrintTrace.enabled)
                    Align(
                      alignment: Alignment.centerLeft,
                      child: TextButton(
                        onPressed: () => _openTrace(ctx),
                        child: const Text('查看日志'),
                      ),
                    ),
                  Row(
                    children: [
                      Expanded(
                        child: Text(
                          'mikuprint $kAppVersion · GPL-3.0',
                          style: const TextStyle(
                              fontSize: 12, color: MikuColors.textSecondary),
                        ),
                      ),
                      TextButton(
                        onPressed: () => _openNotices(ctx),
                        child: const Text('第三方许可'),
                      ),
                    ],
                  ),
                ],
              ),
            ),
          );
        },
      ),
    );
  }

  /// 查看内嵌的第三方声明与主要许可证全文。
  Future<void> _openNotices(BuildContext parent) async {
    String text;
    try {
      text = await rootBundle
          .loadString('assets/licenses/THIRD_PARTY_NOTICES.md');
    } catch (_) {
      text = '未能读取第三方声明';
    }
    if (!parent.mounted) return;
    await showDialog<void>(
      context: parent,
      builder: (ctx) => AlertDialog(
        title: const Text('第三方许可', style: TextStyle(fontSize: 16)),
        content: SizedBox(
          width: double.maxFinite,
          height: 360,
          child: SingleChildScrollView(
            child: SelectableText(
              text,
              style: const TextStyle(fontSize: 11, height: 1.4),
            ),
          ),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(),
            child: const Text('关闭'),
          ),
        ],
      ),
    );
  }

  /// 查看 / 复制诊断日志。
  Future<void> _openTrace(BuildContext parent) async {
    final lines = await PrintTrace.tail(60);
    if (!parent.mounted) return;
    await showDialog<void>(
      context: parent,
      builder: (ctx) => AlertDialog(
        title: const Text('诊断日志', style: TextStyle(fontSize: 16)),
        content: SizedBox(
          width: double.maxFinite,
          height: 320,
          child: SingleChildScrollView(
            child: SelectableText(
              lines.isEmpty ? '还没有记录' : lines.join('\n'),
              style: const TextStyle(fontSize: 11, fontFamily: 'monospace', height: 1.4),
            ),
          ),
        ),
        actions: [
          TextButton(
            onPressed: lines.isEmpty
                ? null
                : () async {
                    await Clipboard.setData(ClipboardData(text: lines.join('\n')));
                    if (ctx.mounted) Navigator.of(ctx).pop();
                  },
            child: const Text('复制'),
          ),
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(),
            child: const Text('关闭'),
          ),
        ],
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final width = MediaQuery.sizeOf(context).width;
    return Scaffold(
      appBar: AppBar(
        title: const Text('首页'),
        actions: [
          IconButton(
            tooltip: '刷新状态',
            icon: _refreshing
                ? const SizedBox(
                    width: 18,
                    height: 18,
                    child: CircularProgressIndicator(strokeWidth: 2),
                  )
                : const Icon(Icons.refresh),
            onPressed: _current == null || _refreshing ? null : _refreshActive,
          ),
          IconButton(
            tooltip: '设置',
            icon: const Icon(Icons.settings_outlined),
            onPressed: _openSettings,
          ),
        ],
      ),
      body: _current == null
          ? _Unconfigured(onAdd: _openDeviceSheet)
          : ListView(
              padding: const EdgeInsets.only(bottom: 28),
              children: [
                const SizedBox(height: 14),
                SizedBox(height: 148, child: _buildDeviceStrip()),
                const SizedBox(height: 24),
                Center(
                  child: ConstrainedBox(
                    constraints: BoxConstraints(
                      maxWidth: MikuLayout.contentMaxWidth(width),
                    ),
                    child: Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 16),
                      child: Column(
                        children: [
                          _buildEntries(),
                          const SizedBox(height: 16),
                          _buildCapabilityChips(_current!),
                        ],
                      ),
                    ),
                  ),
                ),
              ],
            ),
    );
  }

  /// 没有扫描单元就不显示扫描；只有扫描单元的独立扫描仪则把打印禁用。
  Widget _buildEntries() {
    final dev = _current;
    final showScan = dev?.hasScanner ?? false;

    final printEntry = _MainEntry(
      asset: 'assets/icons/print_hero.png',
      fallback: Icons.print,
      label: '打印',
      enabled: dev?.hasPrinter ?? false,
      onTap: _onPrint,
    );

    if (!showScan) {
      return Align(
        alignment: Alignment.center,
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 360),
          child: printEntry,
        ),
      );
    }

    return Row(
      children: [
        Expanded(child: printEntry),
        const SizedBox(width: 14),
        Expanded(
          child: _MainEntry(
            asset: 'assets/icons/scan_hero.png',
            fallback: Icons.document_scanner_outlined,
            label: '扫描',
            enabled: true,
            onTap: _onScan,
          ),
        ),
      ],
    );
  }

  Widget _buildCapabilityChips(PrinterProfile p) {
    final chips = <String>[
      p.protocolLabel,
      p.colorLabel,
      if (p.duplex != DuplexCapability.unknown) p.duplexLabel,
      _defaultPaper.label,
    ];
    return Wrap(
      spacing: 8,
      runSpacing: 8,
      alignment: WrapAlignment.center,
      children: chips.map((t) {
        return Container(
          padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 5),
          decoration: BoxDecoration(
            color: MikuColors.surfaceElevated,
            borderRadius: BorderRadius.circular(MikuRadius.sm),
            border: Border.all(color: MikuColors.divider),
          ),
          child: Text(
            t,
            style: const TextStyle(fontSize: 12, color: MikuColors.textSecondary),
          ),
        );
      }).toList(),
    );
  }

  Widget _buildDeviceStrip() {
    final count = _devices.length + 1; // 最后一张是「添加打印机」
    return ScrollConfiguration(
      behavior: ScrollConfiguration.of(context).copyWith(
        dragDevices: {
          PointerDeviceKind.touch,
          PointerDeviceKind.mouse,
          PointerDeviceKind.trackpad,
          PointerDeviceKind.stylus,
        },
      ),
      child: Listener(
        onPointerSignal: (event) {
          if (event is PointerScrollEvent && _stripCtrl.hasClients) {
            final delta = event.scrollDelta.dx != 0
                ? event.scrollDelta.dx
                : event.scrollDelta.dy;
            if (delta == 0) return;
            final next = (_stripCtrl.offset + delta)
                .clamp(0.0, _stripCtrl.position.maxScrollExtent)
                .toDouble();
            _stripCtrl.jumpTo(next);
          }
        },
        child: ListView.separated(
          controller: _stripCtrl,
          scrollDirection: Axis.horizontal,
          padding: const EdgeInsets.symmetric(horizontal: 16),
          itemCount: count,
          separatorBuilder: (_, __) => const SizedBox(width: 12),
          itemBuilder: (_, i) {
            if (i == _devices.length) {
              return _AddPrinterCard(onTap: _openDeviceSheet);
            }
            final d = _devices[i];
            return _PrinterCard(
              device: d,
              selected: i == _active,
              onTap: () {
                if (_active != i) {
                  setState(() => _active = i);
                  _saveActive();
                  _refreshActive();
                }
              },
              onLongPress: () => _deleteDevice(i),
              onMenu: (action) => _onCardMenu(i, action),
            );
          },
        ),
      ),
    );
  }
}

class _PrinterCard extends StatelessWidget {
  final PrinterProfile device;
  final bool selected;
  final VoidCallback onTap;
  final VoidCallback onLongPress;
  final ValueChanged<String> onMenu;

  const _PrinterCard({
    required this.device,
    required this.selected,
    required this.onTap,
    required this.onLongPress,
    required this.onMenu,
  });

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: onTap,
      onLongPress: onLongPress,
      borderRadius: BorderRadius.circular(MikuRadius.lg),
      child: Container(
        width: 210,
        padding: const EdgeInsets.fromLTRB(14, 10, 8, 12),
        decoration: BoxDecoration(
          color: selected ? MikuColors.cardSelected : MikuColors.card,
          borderRadius: BorderRadius.circular(MikuRadius.lg),
          border: Border.all(
            color: selected ? MikuColors.primary : MikuColors.divider,
            width: selected ? 1.6 : 1,
          ),
          boxShadow: selected
              ? [
                  BoxShadow(
                    color: MikuColors.primary.withOpacity(0.12),
                    blurRadius: 12,
                  )
                ]
              : null,
        ),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(
              children: [
                Icon(Icons.print,
                    size: 30,
                    color: selected ? MikuColors.primary : Colors.white38),
                const Spacer(),
                if (device.hasScanner)
                  const Icon(Icons.document_scanner_outlined,
                      size: 16, color: MikuColors.textSecondary),
                PopupMenuButton<String>(
                  tooltip: '更多',
                  padding: EdgeInsets.zero,
                  iconSize: 18,
                  icon: const Icon(Icons.more_horiz, color: MikuColors.textSecondary),
                  onSelected: onMenu,
                  itemBuilder: (_) => const [
                    PopupMenuItem(value: 'detail', child: Text('查看能力详情')),
                    PopupMenuItem(value: 'reprobe', child: Text('重新探测')),
                    PopupMenuItem(
                      value: 'remove',
                      child: Text('移除打印机', style: TextStyle(color: MikuColors.danger)),
                    ),
                  ],
                ),
              ],
            ),
            const Spacer(),
            Padding(
              padding: const EdgeInsets.only(right: 6),
              child: Text(
                device.displayName,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: TextStyle(
                  fontSize: 15,
                  fontWeight: FontWeight.w600,
                  color: selected ? Colors.white : Colors.white70,
                ),
              ),
            ),
            const SizedBox(height: 4),
            Text(
              device.ip,
              style: TextStyle(
                fontSize: 12,
                color: selected
                    ? MikuColors.textSecondary
                    : MikuColors.textSecondary.withOpacity(0.7),
              ),
            ),
            const SizedBox(height: 4),
            Row(
              children: [
                Icon(
                  stateIcon(device.runState),
                  size: 13,
                  color: stateColor(device.runState)
                      .withOpacity(selected ? 1 : 0.7),
                ),
                const SizedBox(width: 4),
                Expanded(
                  child: Text(
                    device.runState,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: TextStyle(
                      fontSize: 11,
                      color: stateColor(device.runState)
                          .withOpacity(selected ? 1 : 0.7),
                    ),
                  ),
                ),
              ],
            ),
          ],
        ),
      ),
    );
  }
}

class _AddPrinterCard extends StatelessWidget {
  final VoidCallback onTap;

  const _AddPrinterCard({required this.onTap});

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: onTap,
      borderRadius: BorderRadius.circular(MikuRadius.lg),
      child: Container(
        width: 150,
        decoration: BoxDecoration(
          color: MikuColors.card,
          borderRadius: BorderRadius.circular(MikuRadius.lg),
          border: Border.all(color: MikuColors.divider),
        ),
        child: Column(
          mainAxisAlignment: MainAxisAlignment.center,
          children: [
            Container(
              width: 36,
              height: 36,
              decoration: BoxDecoration(
                color: MikuColors.primary.withOpacity(0.14),
                shape: BoxShape.circle,
              ),
              child: const Icon(Icons.add, size: 22, color: MikuColors.primary),
            ),
            const SizedBox(height: 10),
            const Text('添加打印机',
                style: TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
          ],
        ),
      ),
    );
  }
}

/// 主入口卡：优先用 assets/icons 下的图，没有就退回 Material 图标。
class _MainEntry extends StatelessWidget {
  final String asset;
  final IconData fallback;
  final String label;
  final bool enabled;
  final VoidCallback onTap;

  const _MainEntry({
    required this.asset,
    required this.fallback,
    required this.label,
    required this.enabled,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: onTap,
      borderRadius: BorderRadius.circular(MikuRadius.lg),
      child: Container(
        padding: const EdgeInsets.symmetric(vertical: 30),
        decoration: BoxDecoration(
          color: MikuColors.card,
          borderRadius: BorderRadius.circular(MikuRadius.lg),
          border: Border.all(color: MikuColors.divider),
        ),
        child: Column(
          children: [
            SizedBox(
              height: 92,
              child: Image.asset(
                asset,
                fit: BoxFit.contain,
                errorBuilder: (_, __, ___) => Icon(
                  fallback,
                  size: 64,
                  color: enabled ? MikuColors.primary : Colors.white24,
                ),
              ),
            ),
            const SizedBox(height: 12),
            Text(
              label,
              style: TextStyle(
                fontSize: 17,
                color: enabled ? Colors.white : Colors.white38,
              ),
            ),
          ],
        ),
      ),
    );
  }
}


IconData stateIcon(String state) {
  if (state == '正在打印') return Icons.print;
  if (state == '空闲') return Icons.check_circle_outline;
  if (state == '休眠') return Icons.bedtime_outlined;
  if (state == '脱机') return Icons.link_off;
  if (state == '未知') return Icons.help_outline;
  return Icons.error_outline;
}

Color stateColor(String state) {
  if (state == '正在打印') return MikuColors.primary;
  if (state == '空闲') return MikuColors.ok;
  if (state == '休眠') return MikuColors.textSecondary;
  if (state == '未知') return MikuColors.textSecondary;
  return MikuColors.warn;
}


/// 没有任何已保存的打印机时显示这一页，不给打印/扫描入口。
class _Unconfigured extends StatelessWidget {
  final VoidCallback onAdd;

  const _Unconfigured({required this.onAdd});

  @override
  Widget build(BuildContext context) {
    return Center(
      child: Padding(
        padding: const EdgeInsets.symmetric(horizontal: 24),
        child: Column(
          mainAxisAlignment: MainAxisAlignment.center,
          children: [
            Image.asset(
              'assets/icons/scanning_lan.png',
              height: 160,
              errorBuilder: (_, __, ___) => Icon(Icons.print_outlined,
                  size: 120, color: Colors.white.withOpacity(0.25)),
            ),
            const SizedBox(height: 22),
            const Text('未配置打印机', style: TextStyle(fontSize: 17)),
            const SizedBox(height: 6),
            const Text('请先添加打印机',
                style: TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
            const SizedBox(height: 22),
            FilledButton.icon(
              onPressed: onAdd,
              icon: const Icon(Icons.add, size: 18),
              label: const Text('添加打印机'),
              style: FilledButton.styleFrom(
                padding: const EdgeInsets.symmetric(horizontal: 26, vertical: 13),
              ),
            ),
          ],
        ),
      ),
    );
  }
}
