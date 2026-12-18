import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/paper.dart';
import '../models/printer_device.dart';
import '../services/app_settings.dart';
import '../services/mikuprint_ffi.dart';
import '../services/printer_store.dart';
import '../theme/app_theme.dart';
import '../widgets/brand.dart';
import 'app_settings_page.dart';
import 'device_profile_page.dart';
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
    for (final d in saved) {
      if (d.lpdQueue.isNotEmpty) MikuPrintCore.registerLpdQueue(d.ip, d.lpdQueue);
    }
    _scrollToDevice(idx);
    _refreshActive();
  }

  Future<void> _saveActive() async {
    final dev = _current;
    if (dev == null) return;
    final s = await AppSettings.load();
    await AppSettings.save(s.copyWith(activePrinterIp: dev.ip));
  }

  Future<(PrinterProfile?, RawProbeResult, String)> _probeLive(
    String ip, {
    String knownLpd = '',
  }) async {
    try {
      final futures = <Future<Object?>>[
        MikuPrintCore.ippInBackground(ip),
        MikuPrintCore.rawInBackground(ip),
      ];
      if (knownLpd.isEmpty) futures.add(MikuPrintCore.lpdQueueInBackground(ip));
      final r = await Future.wait<Object?>(futures)
          .timeout(const Duration(seconds: 10));
      return (
        r[0] as PrinterProfile?,
        r[1] as RawProbeResult,
        knownLpd.isEmpty ? r[2] as String : knownLpd,
      );
    } catch (_) {
      return (
        null,
        (rc: -1, model: '', formats: 0, state: 0, stateMessage: ''),
        knownLpd,
      );
    }
  }

  bool _applyLive(
    PrinterProfile d,
    PrinterProfile? ipp,
    RawProbeResult raw,
    String lpdQueue,
  ) {
    final before =
        (d.usableProtocols, d.preferredProtocol, d.online, d.lpdQueue);
    var changed = false;
    if (lpdQueue.isNotEmpty) {
      if (d.lpdQueue != lpdQueue) {
        d.lpdQueue = lpdQueue;
        changed = true;
      }
      if ((d.usableProtocols & PortMask.lpd515) == 0) {
        d.usableProtocols |= PortMask.lpd515;
      }
    }
    if (ipp != null) {
      d.online = true;
      d.usableProtocols |= PortMask.ipp631;
      d.preferredProtocol = PortMask.ipp631;
      if (d.applyLiveIpp(ipp)) changed = true;
    } else if (raw.rc == 0) {
      d.online = true;
      d.state = raw.state;
      d.stateMessage = raw.stateMessage;
      d.usableProtocols = (d.usableProtocols & ~PortMask.ipp631) | PortMask.raw9100;
      d.preferredProtocol = PortMask.raw9100;
    } else {
      d.online = false;
    }
    return changed ||
        before.$1 != d.usableProtocols ||
        before.$2 != d.preferredProtocol ||
        before.$3 != d.online ||
        before.$4 != d.lpdQueue;
  }

  Future<void> _refreshActive() async {
    final dev = _current;
    if (dev == null || _refreshing) return;
    setState(() => _refreshing = true);
    final live = await _probeLive(dev.ip, knownLpd: dev.lpdQueue);
    if (!mounted) return;
    final i = _devices.indexWhere((d) => d.ip == dev.ip);
    var changed = false;
    setState(() {
      _refreshing = false;
      if (i < 0) return;
      changed = _applyLive(_devices[i], live.$1, live.$2, live.$3);
    });
    if (changed) _persist();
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
        content: Text('确定移除 ${dev.displayName}（${dev.ip}）？'),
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
      await Navigator.of(context).push(
        MaterialPageRoute(
          builder: (_) => DeviceProfilePage(profile: dev, showUseButton: false),
        ),
      );
      return;
    }
    if (action == 'reprobe') {
      final live = await _probeLive(dev.ip, knownLpd: dev.lpdQueue);
      if (!mounted || index >= _devices.length) return;
      var changed = false;
      setState(() {
        changed = _applyLive(_devices[index], live.$1, live.$2, live.$3);
      });
      if (changed) _persist();
      if (live.$1 == null && live.$2.rc != 0) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('无法连接 ${dev.ip}'), duration: const Duration(seconds: 2)),
        );
      }
      return;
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
    if (dev.lpdQueue.isNotEmpty) {
      MikuPrintCore.registerLpdQueue(dev.ip, dev.lpdQueue);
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

  Future<void> _openSettings() async {
    await Navigator.of(context).push(
      MaterialPageRoute(builder: (_) => const AppSettingsPage()),
    );
    if (!mounted) return;
    final s = await AppSettings.load();
    if (mounted) setState(() => _defaultPaper = s.paper);
  }

  @override
  Widget build(BuildContext context) {
    final width = MediaQuery.sizeOf(context).width;
    return Scaffold(
      appBar: AppBar(
        title: const MikuWordmark(),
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
    Widget chip(String text, {bool accent = false}) => Container(
          padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 5),
          decoration: BoxDecoration(
            color: MikuColors.surfaceElevated,
            borderRadius: BorderRadius.circular(MikuRadius.sm),
            border: Border.all(color: MikuColors.divider),
          ),
          child: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              if (accent) ...[
                Container(
                  width: 5,
                  height: 5,
                  decoration: const BoxDecoration(
                    color: MikuColors.accentMagenta,
                    shape: BoxShape.circle,
                  ),
                ),
                const SizedBox(width: 6),
              ],
              Text(text,
                  style: const TextStyle(fontSize: 12, color: MikuColors.textSecondary)),
            ],
          ),
        );
    return Wrap(
      spacing: 8,
      runSpacing: 8,
      alignment: WrapAlignment.center,
      children: [
        chip(p.protocolLabel),
        chip(p.colorLabel, accent: p.color == ColorCapability.color),
        if (p.duplex != DuplexCapability.unknown) chip(p.duplexLabel),
        chip(_defaultPaper.label),
      ],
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
              index: i,
              selected: i == _active,
              onTap: () {
                if (_active != i) {
                  HapticFeedback.selectionClick();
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
  final int index;
  final bool selected;
  final VoidCallback onTap;
  final VoidCallback onLongPress;
  final ValueChanged<String> onMenu;

  const _PrinterCard({
    required this.device,
    required this.index,
    required this.selected,
    required this.onTap,
    required this.onLongPress,
    required this.onMenu,
  });

  @override
  Widget build(BuildContext context) {
    final color = stateColor(device.runState);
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
        child: Stack(
          children: [
            Positioned(
              right: 6,
              bottom: 2,
              child: Text(
                (index + 1).toString().padLeft(2, '0'),
                style: TextStyle(
                  fontSize: 46,
                  fontWeight: FontWeight.w800,
                  height: 1,
                  color: Colors.white.withOpacity(0.09),
                  fontFeatures: MikuText.tabular,
                ),
              ),
            ),
            Positioned.fill(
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
                        icon: const Icon(Icons.more_horiz,
                            color: MikuColors.textSecondary),
                        onSelected: onMenu,
                        itemBuilder: (_) => const [
                          PopupMenuItem(value: 'detail', child: Text('设备信息')),
                          PopupMenuItem(value: 'reprobe', child: Text('重新探测')),
                          PopupMenuItem(
                            value: 'remove',
                            child: Text('移除打印机',
                                style: TextStyle(color: MikuColors.danger)),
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
                      fontFeatures: MikuText.tabular,
                    ),
                  ),
                  const SizedBox(height: 4),
                  Row(
                    children: [
                      RunStateIndicator(state: device.runState, size: 13),
                      const SizedBox(width: 5),
                      Expanded(
                        child: Text(
                          device.runState,
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                          style: TextStyle(
                            fontSize: 11,
                            color: color.withOpacity(selected ? 1 : 0.7),
                          ),
                        ),
                      ),
                    ],
                  ),
                ],
              ),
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
            Opacity(
              opacity: enabled ? 1 : 0.35,
              child: StageImage(
                asset: asset,
                height: 92,
                width: 140,
                fallback: fallback,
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
            const StageImage(
              asset: 'assets/icons/scanning_lan.png',
              height: 160,
              fallback: Icons.print_outlined,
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
