import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/paper.dart';
import '../models/print_options.dart';
import '../models/printer_device.dart';
import '../services/app_settings.dart';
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

  PrinterProfile? get _current => _devices.isEmpty ? null : _devices[_active];

  @override
  void initState() {
    super.initState();
    _restore();
  }

  Future<void> _restore() async {
    final saved = await PrinterStore.load();
    if (!mounted || saved.isEmpty) return;
    setState(() {
      _devices
        ..clear()
        ..addAll(saved);
      _active = 0;
    });
  }

  void _persist() => PrinterStore.save(List.of(_devices));

  Future<void> _deleteDevice(int index) async {
    final dev = _devices[index];
    final ok = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        backgroundColor: MikuColors.card,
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
  }

  Future<void> _openDeviceSheet() async {
    final picked = await Navigator.of(context).push<PrinterProfile>(
      MaterialPageRoute(builder: (_) => DeviceSelectPage(registered: _devices)),
    );
    if (picked == null) return;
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
  }

  void _onPrint() {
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
    Navigator.of(context).push(
      MaterialPageRoute(builder: (_) => PrintPage(printer: dev)),
    );
  }

  void _onScan() {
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
    Navigator.of(context).push(
      MaterialPageRoute(builder: (_) => ScanPage(printer: dev)),
    );
  }

  /// 设置：只放「新任务默认值」与版本，别把打印页里的逐次选项搬上来。
  Future<void> _openSettings() async {
    var s = await AppSettings.load();
    await PrintTrace.ensureLoaded();
    if (!mounted) return;
    await showModalBottomSheet<void>(
      context: context,
      backgroundColor: MikuColors.card,
      isScrollControlled: true,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(18)),
      ),
      builder: (ctx) => StatefulBuilder(
        builder: (ctx, setSheet) {
          Future<void> update(AppSettings next) async {
            setSheet(() => s = next);
            await AppSettings.save(next);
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
        backgroundColor: MikuColors.card,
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
        backgroundColor: MikuColors.card,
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
    return Scaffold(
      appBar: AppBar(
        title: const Text('首页'),
        actions: [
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
                SizedBox(height: 136, child: _buildDeviceStrip()),
                const SizedBox(height: 26),
                Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 16),
                  child: _buildEntries(),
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

    if (!showScan) return printEntry;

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

  Widget _buildDeviceStrip() {
    final count = _devices.length + 1; // 最后一张是「添加打印机」
    return ListView.separated(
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
          onTap: () => setState(() => _active = i),
          onLongPress: () => _deleteDevice(i),
        );
      },
    );
  }
}

class _PrinterCard extends StatelessWidget {
  final PrinterProfile device;
  final bool selected;
  final VoidCallback onTap;
  final VoidCallback onLongPress;

  const _PrinterCard({
    required this.device,
    required this.selected,
    required this.onTap,
    required this.onLongPress,
  });

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: onTap,
      onLongPress: onLongPress,
      borderRadius: BorderRadius.circular(14),
      child: Container(
        width: 210,
        padding: const EdgeInsets.all(14),
        decoration: BoxDecoration(
          color: selected ? MikuColors.cardSelected : MikuColors.card,
          borderRadius: BorderRadius.circular(14),
          border: Border.all(
            color: selected ? MikuColors.primary : MikuColors.divider,
            width: selected ? 1.6 : 1,
          ),
        ),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(
              children: [
                Icon(Icons.print,
                    size: 30,
                    color: selected ? MikuColors.primary : Colors.white54),
                const Spacer(),
                if (device.hasScanner)
                  const Icon(Icons.document_scanner_outlined,
                      size: 16, color: MikuColors.textSecondary),
              ],
            ),
            const Spacer(),
            Text(
              device.displayName,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: const TextStyle(fontSize: 15, fontWeight: FontWeight.w600),
            ),
            const SizedBox(height: 4),
            Text(
              device.ip,
              style: const TextStyle(fontSize: 12, color: MikuColors.textSecondary),
            ),
            const SizedBox(height: 4),
            Row(
              children: [
                Icon(
                  stateIcon(device.runState),
                  size: 13,
                  color: stateColor(device.runState),
                ),
                const SizedBox(width: 4),
                Expanded(
                  child: Text(
                    device.runState,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: TextStyle(fontSize: 11, color: stateColor(device.runState)),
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
      borderRadius: BorderRadius.circular(14),
      child: Container(
        width: 150,
        decoration: BoxDecoration(
          borderRadius: BorderRadius.circular(14),
          border: Border.all(color: MikuColors.divider),
        ),
        child: const Column(
          mainAxisAlignment: MainAxisAlignment.center,
          children: [
            Icon(Icons.add, size: 32, color: MikuColors.textSecondary),
            SizedBox(height: 8),
            Text('添加打印机',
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
      borderRadius: BorderRadius.circular(16),
      child: Container(
        padding: const EdgeInsets.symmetric(vertical: 30),
        decoration: BoxDecoration(
          color: MikuColors.card,
          borderRadius: BorderRadius.circular(16),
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
      child: Column(
        mainAxisAlignment: MainAxisAlignment.center,
        children: [
          Image.asset(
            'assets/icons/scanning_lan.png',
            height: 170,
            errorBuilder: (_, __, ___) =>
                Icon(Icons.print_outlined, size: 120, color: Colors.white.withOpacity(0.25)),
          ),
          const SizedBox(height: 22),
          const Text('未配置打印机', style: TextStyle(fontSize: 17)),
          const SizedBox(height: 6),
          const Text('请先添加打印机',
              style: TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
          const SizedBox(height: 22),
          OutlinedButton.icon(
            onPressed: onAdd,
            icon: const Icon(Icons.add, size: 18, color: MikuColors.primary),
            label: const Text('添加打印机',
                style: TextStyle(color: MikuColors.primary, fontSize: 15)),
            style: OutlinedButton.styleFrom(
              side: const BorderSide(color: MikuColors.primary, width: 1.5),
              padding: const EdgeInsets.symmetric(horizontal: 26, vertical: 13),
            ),
          ),
        ],
      ),
    );
  }
}
