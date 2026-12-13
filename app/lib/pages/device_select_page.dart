import 'dart:async';

import 'package:flutter/material.dart';

import '../models/printer_device.dart';
import '../models/probe_step.dart';
import '../models/scanner_caps.dart';
import '../services/mikuprint_ffi.dart';
import '../services/network_guard.dart';
import '../theme/app_theme.dart';

/// 设备页：空态 / 列表 / 扫描中 / 探测结果。
class DeviceSelectPage extends StatefulWidget {
  final List<PrinterProfile> registered;

  const DeviceSelectPage({super.key, this.registered = const []});

  @override
  State<DeviceSelectPage> createState() => _DeviceSelectPageState();
}

enum _Phase { idle, scanning, probing, failed }

class _DeviceSelectPageState extends State<DeviceSelectPage> {
  final MikuPrintCore? _core = MikuPrintCore.tryLoad();
  final List<DiscoveredDevice> _found = [];
  final List<PrinterProfile> _profiles = [];
  _Phase _phase = _Phase.idle;
  String? _error;
  bool _failed = false;
  List<ProbeStep> _steps = const [];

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
        result = await MikuPrintCore.scanInBackground().timeout(_scanBudget);
      }
    } on TimeoutException {
      if (!mounted) return;
      setState(() {
        _phase = _Phase.idle;
        _failed = true;
        _error = null;
      });
      return;
    } catch (e) {
      if (!mounted) return;
      setState(() {
        _phase = _Phase.idle;
        _failed = true;
        // 真正的错误照原样显示，别再伪装成「扫描超时」。
        _error = '$e'.replaceFirst('Bad state: ', '');
      });
      return;
    }

    if (!mounted) return;
    setState(() {
      _found
        ..clear()
        ..addAll(result.where((d) => !d.isCups)); // Linux 桌面 CUPS 默认隐藏
      _phase = _Phase.idle;
    });
    if (_found.isEmpty) {
      final subnet = await MikuPrintCore.subnetInBackground();
      if (!mounted) return;
      setState(() {
        _error = subnet.isEmpty ? '未发现打印机' : '未发现打印机（网段 $subnet）';
      });
    }
  }

  /// 阶段 2：用户点选后才探测。631 与 9100 同时进行，逐条打勾。
  Future<void> _probe(DiscoveredDevice dev) async {
    setState(() {
      _phase = _Phase.probing;
      _steps = [
        const ProbeStep('扫描端口 631 / 9100', status: StepStatus.done),
        const ProbeStep('读取 IPP 属性 (631)', status: StepStatus.running),
        const ProbeStep('探测 Raw 通道 (9100)', status: StepStatus.running),
        ProbeStep('检测扫描单元',
            status: dev.hasScanner ? StepStatus.done : StepStatus.pending),
        const ProbeStep('汇总能力与格式', status: StepStatus.pending),
      ];
    });

    final core = _core;
    PrinterProfile? ipp;
    RawProbeResult? raw;

    if (core == null) {
      await Future<void>.delayed(const Duration(milliseconds: 700));
      ipp = PrinterProfile(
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
      raw = (rc: dev.has9100 ? 0 : -1, model: '', formats: 0, state: 0, stateMessage: '');
    } else {
      try {
        final r = await Future.wait([
          MikuPrintCore.ippInBackground(dev.ip),
          MikuPrintCore.rawInBackground(dev.ip, mdnsPdl: dev.mdnsPdl),
        ]).timeout(const Duration(seconds: 20));
        ipp = r[0] as PrinterProfile?;
        raw = r[1] as RawProbeResult;
      } on TimeoutException {
        ipp = null;
        raw = (rc: -1, model: '', formats: 0, state: 0, stateMessage: '');
      }
    }
    if (!mounted) return;

    _setStep(1, ipp != null ? StepStatus.done : StepStatus.failed,
        note: ipp?.rawName);
    _setStep(2, (raw?.rc ?? -1) == 0 ? StepStatus.done : StepStatus.failed,
        note: raw?.model);

    // 扫描单元也在这里判：能取到 eSCL 能力才知道平板/送稿器与双面。
    ScannerCaps? caps;
    if (dev.hasScanner) {
      _setStep(3, StepStatus.running);
      caps = await MikuPrintCore.scannerCapsInBackground(dev.ip);
      if (!mounted) return;
      _setStep(3, StepStatus.done,
          note: caps == null ? '支持扫描' : _capsSummary(caps));
    } else {
      _setStep(3, StepStatus.done, note: '没有扫描单元');
    }

    final usable = (ipp != null ? PortMask.ipp631 : 0) |
        ((raw?.rc ?? -1) == 0 ? PortMask.raw9100 : 0);

    if (usable == 0 && dev.scanProtocols == 0) {
      _setStep(4, StepStatus.failed);
      setState(() => _phase = _Phase.failed);
      return;
    }

    _setStep(4, StepStatus.done);

    final formats = <String>{
      ...?ipp?.formats,
      ...decodeFormats(raw?.formats ?? 0),
    }.toList();

    final name = (ipp?.rawName.isNotEmpty ?? false)
        ? ipp!.rawName
        : (raw?.model.isNotEmpty ?? false)
            ? raw!.model
            : dev.rawName;

    final profile = PrinterProfile(
      ip: dev.ip,
      rawName: name,
      model: ipp?.model ?? raw?.model ?? '',
      uuid: ipp?.uuid ?? dev.uuid,
      openPorts: dev.openPorts,
      usableProtocols: usable,
      preferredProtocol: (usable & PortMask.ipp631) != 0
          ? PortMask.ipp631
          : PortMask.raw9100,
      formats: formats,
      duplex: ipp?.duplex ?? DuplexCapability.unknown,
      color: ipp?.color ?? ColorCapability.unknown,
      status: ipp?.status ?? '',
      acceptingJobs: ipp?.acceptingJobs ?? true,
      scanProtocols: dev.scanProtocols,
      state: (ipp?.state ?? 0) != 0 ? ipp!.state : (raw?.state ?? 0),
      stateMessage: (ipp?.stateMessage.isNotEmpty ?? false)
          ? ipp!.stateMessage
          : (raw?.stateMessage ?? ''),
    );

    setState(() => _phase = _Phase.idle);
    await _showProfileSheet(profile, caps);
  }

  String _capsSummary(ScannerCaps c) {
    final parts = <String>[
      if (c.hasPlaten) '平板',
      if (c.hasAdfSimplex) '送稿器',
      if (c.hasAdfDuplex) '送稿器双面',
    ];
    return parts.isEmpty ? '支持扫描' : parts.join(' + ');
  }

  void _setStep(int i, StepStatus status, {String? note}) {
    if (i < 0 || i >= _steps.length) return;
    setState(() {
      _steps[i] = _steps[i].copyWith(status: status, note: note);
    });
  }

  Future<void> _showProfileSheet(PrinterProfile p, [ScannerCaps? caps]) async {
    final use = await showModalBottomSheet<bool>(
      context: context,
      backgroundColor: MikuColors.card,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(18)),
      ),
      builder: (_) => _ProfileSheet(profile: p, scanner: caps),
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
                      style: const TextStyle(color: MikuColors.warn, fontSize: 13),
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
          if (_phase == _Phase.scanning)
            Container(
              color: Colors.black54,
              alignment: Alignment.center,
              child: Column(
                mainAxisSize: MainAxisSize.min,
                children: [
                  Image.asset('assets/icons/scanning_lan.png',
                      height: 160,
                      errorBuilder: (_, __, ___) => const SizedBox(height: 160)),
                  const SizedBox(height: 18),
                  const CircularProgressIndicator(color: MikuColors.primary),
                  const SizedBox(height: 14),
                  const Text('正在扫描局域网…'),
                ],
              ),
            ),
          if (_phase == _Phase.probing || _phase == _Phase.failed)
            Container(
              color: Colors.black87,
              alignment: Alignment.center,
              child: _StepPanel(
                steps: _steps,
                failed: _phase == _Phase.failed,
                onRetry: () => setState(() => _phase = _Phase.idle),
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
          const Text('未配置打印机', style: TextStyle(fontSize: 17)),
          const SizedBox(height: 6),
          const Text('请先添加打印机',
              style: TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
          const SizedBox(height: 24),
          Icon(Icons.print_outlined, size: 120, color: Colors.white.withOpacity(0.25)),
          const SizedBox(height: 24),
          FilledButton(
            onPressed: onAdd,
            style: FilledButton.styleFrom(
              backgroundColor: MikuColors.primary,
              padding: const EdgeInsets.symmetric(horizontal: 28, vertical: 14),
            ),
            child: const Text('添加设备'),
          ),
          if (error != null) ...[
            const SizedBox(height: 20),
            Text(error!, style: const TextStyle(color: MikuColors.warn, fontSize: 13)),
          ],
        ],
      ),
    );
  }
}

/// 逐条显示探测步骤：等待中与进行中都转圈，完成打绿勾，出错打红叉。
class _StepPanel extends StatelessWidget {
  final List<ProbeStep> steps;
  final bool failed;
  final VoidCallback onRetry;

  const _StepPanel({
    required this.steps,
    required this.failed,
    required this.onRetry,
  });

  Widget _leading(StepStatus s) {
    switch (s) {
      case StepStatus.pending:
      case StepStatus.running:
        return const SizedBox(
          width: 18,
          height: 18,
          child: CircularProgressIndicator(strokeWidth: 2, color: MikuColors.primary),
        );
      case StepStatus.done:
        return const Icon(Icons.check_circle, size: 20, color: MikuColors.ok);
      case StepStatus.failed:
        return const Icon(Icons.cancel, size: 20, color: MikuColors.danger);
    }
  }

  @override
  Widget build(BuildContext context) {
    return Container(
      width: 320,
      margin: const EdgeInsets.symmetric(horizontal: 24),
      padding: const EdgeInsets.fromLTRB(20, 20, 20, 18),
      decoration: BoxDecoration(
        color: MikuColors.card,
        borderRadius: BorderRadius.circular(16),
        border: Border.all(color: MikuColors.divider),
      ),
      child: Column(
        mainAxisSize: MainAxisSize.min,
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Center(
            child: Image.asset(
              failed ? 'assets/icons/failed.png' : 'assets/icons/probing.png',
              height: 92,
              errorBuilder: (_, __, ___) => const SizedBox(height: 92),
            ),
          ),
          const SizedBox(height: 10),
          Text(
            failed ? '配置失败' : '正在配置打印机',
            style: TextStyle(
              fontSize: 16,
              color: failed ? MikuColors.danger : Colors.white,
            ),
          ),
          const SizedBox(height: 16),
          ...steps.map((s) => Padding(
                padding: const EdgeInsets.only(bottom: 12),
                child: Row(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    SizedBox(width: 22, child: Center(child: _leading(s.status))),
                    const SizedBox(width: 10),
                    Expanded(
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: [
                          Text(
                            s.title,
                            style: TextStyle(
                              fontSize: 14,
                              color: s.status == StepStatus.pending
                                  ? MikuColors.textSecondary
                                  : Colors.white,
                            ),
                          ),
                          if (s.note != null && s.note!.isNotEmpty)
                            Text(
                              s.note!,
                              style: const TextStyle(
                                  fontSize: 11, color: MikuColors.textSecondary),
                            ),
                        ],
                      ),
                    ),
                  ],
                ),
              )),
          if (failed)
            SizedBox(
              width: double.infinity,
              child: OutlinedButton.icon(
                onPressed: onRetry,
                icon: const Icon(Icons.refresh, size: 18, color: MikuColors.primary),
                label: const Text('重试', style: TextStyle(color: MikuColors.primary)),
                style: OutlinedButton.styleFrom(
                  side: const BorderSide(color: MikuColors.primary, width: 1.5),
                ),
              ),
            ),
        ],
      ),
    );
  }
}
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
          Image.asset(
            'assets/icons/failed.png',
            height: 150,
            errorBuilder: (_, __, ___) => const Icon(Icons.error_outline,
                size: 96, color: MikuColors.danger),
          ),
          const SizedBox(height: 26),
          Text(
            message ?? '扫描超时请重试扫描',
            style: const TextStyle(fontSize: 15, color: MikuColors.textSecondary),
          ),
          const SizedBox(height: 22),
          OutlinedButton.icon(
            onPressed: onRetry,
            icon: const Icon(Icons.refresh, size: 18, color: MikuColors.primary),
            label: const Text('重试扫描',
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
          color: MikuColors.cardSelected.withOpacity(0.55),
          border: const Border(bottom: BorderSide(color: MikuColors.divider)),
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
                    style: const TextStyle(fontSize: 13, color: MikuColors.textSecondary),
                  ),
                  if (hasScanner) ...[
                    const SizedBox(height: 8),
                    Container(
                      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
                      decoration: BoxDecoration(
                        border: Border.all(color: MikuColors.primary),
                        borderRadius: BorderRadius.circular(6),
                      ),
                      child: const Row(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Icon(Icons.document_scanner_outlined,
                              size: 13, color: MikuColors.primary),
                          SizedBox(width: 4),
                          Text('扫描',
                              style: TextStyle(fontSize: 11, color: MikuColors.primary)),
                        ],
                      ),
                    ),
                  ],
                ],
              ),
            ),
            if (warn) const Icon(Icons.warning_amber, size: 18, color: MikuColors.warn),
            IconButton(
              icon: const Icon(Icons.more_vert, color: MikuColors.textSecondary),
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
  final ScannerCaps? scanner;

  const _ProfileSheet({required this.profile, this.scanner});

  String get _scannerLabel {
    final s = scanner;
    if (s == null) return '支持扫描';
    final parts = <String>[
      if (s.hasPlaten) '平板',
      if (s.hasAdfSimplex) '送稿器',
      if (s.hasAdfDuplex) '送稿器双面',
    ];
    final r = s.resolutions;
    if (r.isNotEmpty) {
      parts.add(r.length == 1 ? '${r.first} dpi' : '${r.first}–${r.last} dpi');
    }
    return parts.isEmpty ? '支持扫描' : parts.join(' · ');
  }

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
            Text(profile.ip, style: const TextStyle(color: MikuColors.textSecondary)),
            const SizedBox(height: 18),
            _Row(label: '协议', value: profile.protocolLabel),
            _Row(label: '首选通道', value: profile.preferredLabel),
            _Row(label: '支持格式', value: profile.formatLabel),
            _Row(label: '双面', value: profile.duplexLabel),
            _Row(label: '色彩', value: profile.colorLabel),
            if (profile.hasScanner) _Row(label: '扫描', value: _scannerLabel),
            _Row(label: '状态', value: profile.runState),
            if (profile.status.isNotEmpty && !profile.status.startsWith('none'))
              _Row(label: '详情', value: profile.status),
            const SizedBox(height: 18),
            SizedBox(
              width: double.infinity,
              child: FilledButton(
                style: FilledButton.styleFrom(backgroundColor: MikuColors.primary),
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
            child: Text(label, style: const TextStyle(color: MikuColors.textSecondary, fontSize: 13)),
          ),
          Expanded(child: Text(value, style: const TextStyle(fontSize: 13))),
        ],
      ),
    );
  }
}
