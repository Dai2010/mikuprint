import 'dart:async';

import 'package:flutter/material.dart';

import '../models/printer_device.dart';
import '../services/kamiprint_ffi.dart';
import '../services/network_guard.dart';
import '../theme/app_theme.dart';

/// 设备页：空态 / 列表 / 扫描中 / 探测结果。
class DeviceSelectPage extends StatefulWidget {
  final List<PrinterProfile> registered;

  const DeviceSelectPage({super.key, this.registered = const []});

  @override
  State<DeviceSelectPage> createState() => _DeviceSelectPageState();
}

enum _Phase { idle, scanning, probing }

class _DeviceSelectPageState extends State<DeviceSelectPage> {
  final KamiPrintCore? _core = KamiPrintCore.tryLoad();
  final List<DiscoveredDevice> _found = [];
  final List<PrinterProfile> _profiles = [];
  _Phase _phase = _Phase.idle;
  String? _error;
  bool _failed = false;

  /// 扫描上限：两分钟后判超时，避免无网段时一直转圈。
  static const _scanBudget = Duration(minutes: 2);

  @override
  void initState() {
    super.initState();
    _profiles.addAll(widget.registered);
  }

  /// 阶段 1：只有端口扫描与命名，不碰 9100。
  Future<void> _scan() async {
    setState(() {
      _error = null;
      _failed = false;
      _phase = _Phase.scanning;
    });

    final guard = await NetworkGuard.checkLanScanAllowed();
    if (!guard.allowed) {
      setState(() {
        _phase = _Phase.idle;
        _failed = true;
        _error = guard.message;
      });
      return;
    }

    List<DiscoveredDevice> result;
    try {
      if (_core == null) {
        // TODO: 去掉假数据兜底
        await Future<void>.delayed(const Duration(milliseconds: 600));
        result = MockBackend.devices();
      } else {
        result = await KamiPrintCore.scanInBackground().timeout(_scanBudget);
      }
    } on TimeoutException {
      if (!mounted) return;
      setState(() {
        _phase = _Phase.idle;
        _failed = true;
        _error = null;
      });
      return;
    } catch (_) {
      if (!mounted) return;
      setState(() {
        _phase = _Phase.idle;
        _failed = true;
        _error = null;
      });
      return;
    }

    if (!mounted) return;
    setState(() {
      _found
        ..clear()
        ..addAll(result.where((d) => !d.isCups)); // Linux 桌面 CUPS 默认隐藏
      _phase = _Phase.idle;
      if (_found.isEmpty) _error = '未发现打印机';
    });
  }

  /// 阶段 2：用户点选后才探测协议与格式，631 与 9100 同步进行。
  Future<void> _probe(DiscoveredDevice dev) async {
    setState(() => _phase = _Phase.probing);
    final core = _core;
    PrinterProfile? profile;
    if (core == null) {
      await Future<void>.delayed(const Duration(milliseconds: 500));
      profile = PrinterProfile(
        ip: dev.ip,
        rawName: dev.rawName,
        model: dev.rawName,
        openPorts: dev.openPorts,
        usableProtocols: dev.has631 ? PortMask.ipp631 : PortMask.raw9100,
        preferredProtocol: dev.has631 ? PortMask.ipp631 : PortMask.raw9100,
        formats: dev.mdnsPdl.contains('pwg') ? const ['PWG'] : const ['URF'],
        duplex: DuplexCapability.supported,
        color: dev.ip.endsWith('.110') ? ColorCapability.color : ColorCapability.mono,
      );
    } else {
      try {
        profile = await KamiPrintCore.probeInBackground(dev)
            .timeout(const Duration(seconds: 15));
      } on TimeoutException {
        profile = null;
      }
    }
    if (!mounted) return;
    setState(() => _phase = _Phase.idle);

    if (profile == null) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('该设备未响应探测'), duration: Duration(seconds: 2)),
      );
      return;
    }
    await _showProfileSheet(profile);
  }

  Future<void> _showProfileSheet(PrinterProfile p) async {
    final use = await showModalBottomSheet<bool>(
      context: context,
      backgroundColor: KamiColors.card,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(18)),
      ),
      builder: (_) => _ProfileSheet(profile: p),
    );
    if (use == true && mounted) {
      Navigator.of(context).pop(p);
    }
  }

  @override
  Widget build(BuildContext context) {
    final devices = _mergeList();
    return Scaffold(
      appBar: AppBar(title: const Text('选择设备')),
      body: Stack(
        children: [
          if (_failed)
            _ScanFailedState(onRetry: _scan, message: _error)
          else if (devices.isEmpty && _phase == _Phase.idle)
            _EmptyState(onAdd: _scan, error: _error)
          else
            ListView(
              children: [
                if (_error != null)
                  Padding(
                    padding: const EdgeInsets.fromLTRB(16, 12, 16, 0),
                    child: Text(
                      _error!,
                      style: const TextStyle(color: KamiColors.warn, fontSize: 13),
                    ),
                  ),
                ...devices.map((d) {
                  final profile = _profileOf(d.ip);
                  return _DeviceTile(
                    title: d.displayName,
                    subtitle: d.ip,
                    detail: profile == null
                        ? d.portLabel
                        : '${d.ip} · ${profile.protocolLabel}',
                    warn: profile != null && profile.problemLabel.isNotEmpty,
                    hasScanner: d.hasScanner || (profile?.hasScanner ?? false),
                    onTap: () => _probe(d),
                  );
                }),
                const Divider(height: 1),
                ListTile(
                  leading: const Icon(Icons.add),
                  title: const Text('添加设备'),
                  onTap: _scan,
                  enabled: _phase == _Phase.idle,
                ),
              ],
            ),
          if (_phase != _Phase.idle)
            Container(
              color: Colors.black54,
              alignment: Alignment.center,
              child: Column(
                mainAxisSize: MainAxisSize.min,
                children: [
                  const CircularProgressIndicator(color: KamiColors.primary),
                  const SizedBox(height: 16),
                  Text(_phase == _Phase.scanning ? '正在扫描局域网…' : '正在探测打印机…'),
                ],
              ),
            ),
        ],
      ),
    );
  }

  /// 已注册的设备与本次扫到的设备按 IP 去重，同一台机器多端口只出现一次。
  List<DiscoveredDevice> _mergeList() {
    final map = <String, DiscoveredDevice>{};
    for (final p in _profiles) {
      map[p.ip] = DiscoveredDevice(
        ip: p.ip,
        rawName: p.rawName,
        uuid: p.uuid,
        openPorts: p.openPorts,
        scanProtocols: p.scanProtocols,
      );
    }
    for (final d in _found) {
      final old = map[d.ip];
      map[d.ip] = old == null
          ? d
          : DiscoveredDevice(
              ip: d.ip,
              rawName: d.rawName.isNotEmpty ? d.rawName : old.rawName,
              uuid: d.uuid.isNotEmpty ? d.uuid : old.uuid,
              openPorts: d.openPorts | old.openPorts,
              mdnsPdl: d.mdnsPdl.isNotEmpty ? d.mdnsPdl : old.mdnsPdl,
              scanProtocols: d.scanProtocols | old.scanProtocols,
            );
    }
    return map.values.toList();
  }

  PrinterProfile? _profileOf(String ip) {
    for (final p in _profiles) {
      if (p.ip == ip) return p;
    }
    return null;
  }
}

class _EmptyState extends StatelessWidget {
  final VoidCallback onAdd;
  final String? error;

  const _EmptyState({required this.onAdd, this.error});

  @override
  Widget build(BuildContext context) {
    return Center(
      child: Column(
        mainAxisAlignment: MainAxisAlignment.center,
        children: [
          const Text('设备未注册', style: TextStyle(fontSize: 17)),
          const SizedBox(height: 24),
          Icon(Icons.print_outlined, size: 120, color: Colors.white.withOpacity(0.25)),
          const SizedBox(height: 24),
          FilledButton(
            onPressed: onAdd,
            style: FilledButton.styleFrom(
              backgroundColor: KamiColors.primary,
              padding: const EdgeInsets.symmetric(horizontal: 28, vertical: 14),
            ),
            child: const Text('添加设备'),
          ),
          if (error != null) ...[
            const SizedBox(height: 20),
            Text(error!, style: const TextStyle(color: KamiColors.warn, fontSize: 13)),
          ],
        ],
      ),
    );
  }
}

/// 扫描失败 / 超时：停止牌样式的大图标 + 一句结论 + 重试。
class _ScanFailedState extends StatelessWidget {
  final VoidCallback onRetry;
  final String? message;

  const _ScanFailedState({required this.onRetry, this.message});

  @override
  Widget build(BuildContext context) {
    return Center(
      child: Column(
        mainAxisAlignment: MainAxisAlignment.center,
        children: [
          Container(
            width: 108,
            height: 108,
            decoration: BoxDecoration(
              shape: BoxShape.circle,
              color: KamiColors.card,
              border: Border.all(color: Colors.white70, width: 6),
            ),
            alignment: Alignment.center,
            child: const Text(
              '!',
              style: TextStyle(fontSize: 58, fontWeight: FontWeight.w700, height: 1.1),
            ),
          ),
          const SizedBox(height: 26),
          Text(
            message ?? '扫描超时请重试扫描',
            style: const TextStyle(fontSize: 15, color: KamiColors.textSecondary),
          ),
          const SizedBox(height: 22),
          OutlinedButton.icon(
            onPressed: onRetry,
            icon: const Icon(Icons.refresh, size: 18, color: KamiColors.primary),
            label: const Text('重试扫描',
                style: TextStyle(color: KamiColors.primary, fontSize: 15)),
            style: OutlinedButton.styleFrom(
              side: const BorderSide(color: KamiColors.primary, width: 1.5),
              padding: const EdgeInsets.symmetric(horizontal: 26, vertical: 13),
            ),
          ),
        ],
      ),
    );
  }
}

class _DeviceTile extends StatelessWidget {
  final String title;
  final String subtitle;
  final String detail;
  final bool warn;
  final bool hasScanner;
  final VoidCallback onTap;

  const _DeviceTile({
    required this.title,
    required this.subtitle,
    required this.detail,
    this.warn = false,
    this.hasScanner = false,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: onTap,
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 14),
        decoration: BoxDecoration(
          color: KamiColors.cardSelected.withOpacity(0.55),
          border: const Border(bottom: BorderSide(color: KamiColors.divider)),
        ),
        child: Row(
          children: [
            Icon(Icons.print, size: 40, color: Colors.white.withOpacity(0.55)),
            const SizedBox(width: 16),
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(title, style: const TextStyle(fontSize: 17)),
                  const SizedBox(height: 4),
                  Text(
                    detail,
                    style: const TextStyle(fontSize: 13, color: KamiColors.textSecondary),
                  ),
                  if (hasScanner) ...[
                    const SizedBox(height: 8),
                    Container(
                      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
                      decoration: BoxDecoration(
                        border: Border.all(color: KamiColors.primary),
                        borderRadius: BorderRadius.circular(6),
                      ),
                      child: const Row(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Icon(Icons.document_scanner_outlined,
                              size: 13, color: KamiColors.primary),
                          SizedBox(width: 4),
                          Text('扫描',
                              style: TextStyle(fontSize: 11, color: KamiColors.primary)),
                        ],
                      ),
                    ),
                  ],
                ],
              ),
            ),
            if (warn) const Icon(Icons.warning_amber, size: 18, color: KamiColors.warn),
            IconButton(
              icon: const Icon(Icons.more_vert, color: KamiColors.textSecondary),
              onPressed: onTap,
            ),
          ],
        ),
      ),
    );
  }
}

class _ProfileSheet extends StatelessWidget {
  final PrinterProfile profile;

  const _ProfileSheet({required this.profile});

  @override
  Widget build(BuildContext context) {
    return SafeArea(
      child: Padding(
        padding: const EdgeInsets.fromLTRB(20, 20, 20, 24),
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(profile.displayName, style: const TextStyle(fontSize: 18)),
            const SizedBox(height: 4),
            Text(profile.ip, style: const TextStyle(color: KamiColors.textSecondary)),
            const SizedBox(height: 18),
            _Row(label: '协议', value: profile.protocolLabel),
            _Row(label: '首选通道', value: profile.preferredLabel),
            _Row(label: '支持格式', value: profile.formatLabel),
            _Row(label: '双面', value: profile.duplexLabel),
            _Row(label: '色彩', value: profile.colorLabel),
            if (profile.status.isNotEmpty) _Row(label: '状态', value: profile.status),
            const SizedBox(height: 18),
            SizedBox(
              width: double.infinity,
              child: FilledButton(
                style: FilledButton.styleFrom(backgroundColor: KamiColors.primary),
                onPressed: () => Navigator.of(context).pop(true),
                child: const Text('使用此设备'),
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _Row extends StatelessWidget {
  final String label;
  final String value;

  const _Row({required this.label, required this.value});

  @override
  Widget build(BuildContext context) {
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 6),
      child: Row(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          SizedBox(
            width: 84,
            child: Text(label, style: const TextStyle(color: KamiColors.textSecondary, fontSize: 13)),
          ),
          Expanded(child: Text(value, style: const TextStyle(fontSize: 13))),
        ],
      ),
    );
  }
}
