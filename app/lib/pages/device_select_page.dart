import 'dart:async';
import 'dart:io';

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
  int _scanFound = 0;
  int _scanToken = 0;

  /// 扫描上限：两分钟后判超时，避免无网段时一直转圈。
  static const _scanBudget = Duration(minutes: 2);

  @override
  void initState() {
    super.initState();
    _profiles.addAll(widget.registered);
  }

  /// 阶段 1：只有端口扫描与命名，不碰 9100。
  Future<void> _scan() async {
    final token = ++_scanToken;
    setState(() {
      _error = null;
      _failed = false;
      _phase = _Phase.scanning;
      _scanFound = 0;
      _found.clear();
    });

    final guard = await NetworkGuard.checkLanScanAllowed();
    if (!mounted || token != _scanToken) return;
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
        throw StateError('核心库未加载');
      }
      result = await MikuPrintCore.scanInBackground(
        onFound: (d) {
          if (!mounted || token != _scanToken || d.isCups) return;
          setState(() {
            _scanFound++;
            final i = _found.indexWhere((e) => e.ip == d.ip);
            if (i >= 0) {
              _found[i] = _combineDevice(_found[i], d);
            } else {
              _found.add(d);
            }
          });
        },
      ).timeout(_scanBudget);
    } on TimeoutException {
      if (!mounted || token != _scanToken) return;
      setState(() {
        _phase = _Phase.idle;
        _failed = true;
        _error = null;
      });
      return;
    } catch (e) {
      if (!mounted || token != _scanToken) return;
      setState(() {
        _phase = _Phase.idle;
        _failed = true;
        // 真正的错误照原样显示，别再伪装成「扫描超时」。
        _error = '$e'.replaceFirst('Bad state: ', '');
      });
      return;
    }

    if (!mounted || token != _scanToken) return;
    setState(() {
      _found
        ..clear()
        ..addAll(result.where((d) => !d.isCups)); // Linux 桌面 CUPS 默认隐藏
      _phase = _Phase.idle;
    });
    if (_found.isEmpty) {
      final subnet = await MikuPrintCore.subnetInBackground();
      if (!mounted || token != _scanToken) return;
      setState(() {
        _error = subnet.isEmpty ? '未发现打印机' : '未发现打印机（网段 $subnet）';
      });
    }
  }

  void _cancelScan() {
    _scanToken++;
    setState(() {
      _phase = _Phase.idle;
      _scanFound = 0;
      _found.clear();
      _error = null;
      _failed = false;
    });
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
      setState(() {
        _phase = _Phase.failed;
        _error = '核心库未加载';
      });
      return;
    }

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
      mediaDefault: ipp?.mediaDefault ?? '',
      mediaSizes: ipp?.mediaSizes ?? const [],
      mediaTypes: ipp?.mediaTypes ?? const [],
      mediaTrays: ipp?.mediaTrays ?? const [],
      colorModes: ipp?.colorModes ?? const [],
      sides: ipp?.sides ?? const [],
      resolutions: ipp?.resolutions ?? const [],
      printQualities: ipp?.printQualities ?? const [],
      maxCopies: ipp?.maxCopies ?? 0,
      borderless: ipp?.borderless ?? false,
      canPrintPdf: ipp?.canPrintPdf ?? false,
      canPrintPclm: ipp?.canPrintPclm ?? false,
      canPrintPwg: ipp?.canPrintPwg ?? false,
      canPrintUrf: ipp?.canPrintUrf ?? false,
      canPrintPcl5: ipp?.canPrintPcl5 ?? false,
      canPrintPcl6: ipp?.canPrintPcl6 ?? false,
      canPrintPs: ipp?.canPrintPs ?? false,
    );

    setState(() => _phase = _Phase.idle);
    await _showProfileSheet(profile, caps);
  }

  Future<void> _manualIp() async {
    final controller = TextEditingController();
    final ip = await showDialog<String>(
      context: context,
      builder: (ctx) => AlertDialog(
        title: const Text('手动输入 IP'),
        content: TextField(
          controller: controller,
          autofocus: true,
          keyboardType: TextInputType.url,
          decoration: const InputDecoration(hintText: '192.168.1.100'),
          onSubmitted: (v) => Navigator.of(ctx).pop(v.trim()),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(),
            child: const Text('取消'),
          ),
          FilledButton(
            onPressed: () => Navigator.of(ctx).pop(controller.text.trim()),
            child: const Text('探测'),
          ),
        ],
      ),
    );
    controller.dispose();
    if (!mounted || ip == null || ip.isEmpty) return;
    final addr = InternetAddress.tryParse(ip);
    if (addr == null || addr.type != InternetAddressType.IPv4) {
      ScaffoldMessenger.of(context)
          .showSnackBar(const SnackBar(content: Text('请输入 IPv4 地址')));
      return;
    }

    setState(() {
      _phase = _Phase.probing;
      _steps = [
        ProbeStep('连接 $ip', status: StepStatus.running),
        const ProbeStep('汇总能力与格式', status: StepStatus.pending),
      ];
    });
    final profile = await MikuPrintCore.probeAddressInBackground(ip);
    if (!mounted) return;
    if (profile == null) {
      setState(() => _phase = _Phase.idle);
      ScaffoldMessenger.of(context)
          .showSnackBar(SnackBar(content: Text('无法连接 $ip')));
      return;
    }
    _setStep(0, StepStatus.done, note: profile.rawName);
    ScannerCaps? caps;
    if (profile.hasScanner) {
      caps = await MikuPrintCore.scannerCapsInBackground(ip);
    }
    if (!mounted) return;
    _setStep(1, StepStatus.done);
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
      isScrollControlled: true,
      builder: (_) => DeviceProfileSheet(profile: p, scanner: caps),
    );
    if (use == true && mounted) {
      Navigator.of(context).pop(p);
    }
  }

  @override
  Widget build(BuildContext context) {
    final devices = _mergeList();
    return Scaffold(
      appBar: AppBar(
        title: const Text('选择设备'),
        actions: [
          IconButton(
            tooltip: '手动输入 IP',
            icon: const Icon(Icons.edit_location_alt_outlined),
            onPressed: _phase == _Phase.idle ? _manualIp : null,
          ),
        ],
      ),
      body: Stack(
        children: [
          if (_failed)
            _ScanFailedState(onRetry: _scan, onManual: _manualIp, message: _error)
          else if (devices.isEmpty && _phase == _Phase.idle)
            _EmptyState(onAdd: _scan, onManual: _manualIp, error: _error)
          else
            ListView(
              padding: const EdgeInsets.only(top: 12),
              children: [
                if (_error != null)
                  Padding(
                    padding: const EdgeInsets.fromLTRB(16, 0, 16, 10),
                    child: Text(
                      _error!,
                      style: const TextStyle(color: MikuColors.warn, fontSize: 13),
                    ),
                  ),
                ...devices.map((d) {
                  final profile = _profileOf(d.ip);
                  return Padding(
                    padding: const EdgeInsets.fromLTRB(16, 0, 16, 10),
                    child: _DeviceTile(
                      title: d.displayName,
                      detail: '${d.ip} · ${profile?.protocolLabel ?? d.portLabel}',
                      warn: profile != null && profile.problemLabel.isNotEmpty,
                      hasScanner: d.hasScanner || (profile?.hasScanner ?? false),
                      onTap: () => _probe(d),
                    ),
                  );
                }),
                const Divider(height: 1),
                ListTile(
                  contentPadding: const EdgeInsets.symmetric(horizontal: 20),
                  leading: const Icon(Icons.add),
                  title: const Text('添加设备'),
                  onTap: _scan,
                  enabled: _phase == _Phase.idle,
                ),
                ListTile(
                  contentPadding: const EdgeInsets.symmetric(horizontal: 20),
                  leading: const Icon(Icons.edit_location_alt_outlined),
                  title: const Text('手动输入 IP'),
                  onTap: _manualIp,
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
                  Text(_scanFound > 0
                      ? '正在扫描局域网… 已发现 $_scanFound 台'
                      : '正在扫描局域网…'),
                  const SizedBox(height: 8),
                  TextButton(
                    onPressed: _cancelScan,
                    child: const Text('取消',
                        style: TextStyle(color: Colors.white70, fontSize: 14)),
                  ),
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

  DiscoveredDevice _combineDevice(DiscoveredDevice a, DiscoveredDevice b) {
    return DiscoveredDevice(
      ip: b.ip.isNotEmpty ? b.ip : a.ip,
      rawName: b.rawName.isNotEmpty ? b.rawName : a.rawName,
      uuid: b.uuid.isNotEmpty ? b.uuid : a.uuid,
      openPorts: a.openPorts | b.openPorts,
      mdnsPdl: b.mdnsPdl.isNotEmpty ? b.mdnsPdl : a.mdnsPdl,
      mdnsTy: b.mdnsTy.isNotEmpty ? b.mdnsTy : a.mdnsTy,
      isCups: a.isCups || b.isCups,
      scanProtocols: a.scanProtocols | b.scanProtocols,
      mdnsRp: b.mdnsRp.isNotEmpty ? b.mdnsRp : a.mdnsRp,
      mdnsNote: b.mdnsNote.isNotEmpty ? b.mdnsNote : a.mdnsNote,
      mdnsProduct: b.mdnsProduct.isNotEmpty ? b.mdnsProduct : a.mdnsProduct,
      mdnsAdminurl: b.mdnsAdminurl.isNotEmpty ? b.mdnsAdminurl : a.mdnsAdminurl,
    );
  }

  /// 已注册的设备与本次扫到的设备按 IP + UUID 去重。
  List<DiscoveredDevice> _mergeList() {
    final merged = <DiscoveredDevice>[];
    void add(DiscoveredDevice d) {
      final idx = merged.indexWhere((e) =>
          (d.ip.isNotEmpty && e.ip == d.ip) ||
          (d.uuid.isNotEmpty &&
              e.uuid.isNotEmpty &&
              e.uuid.toLowerCase() == d.uuid.toLowerCase()));
      if (idx < 0) {
        merged.add(d);
      } else {
        merged[idx] = _combineDevice(merged[idx], d);
      }
    }

    for (final p in _profiles) {
      add(DiscoveredDevice(
        ip: p.ip,
        rawName: p.rawName,
        uuid: p.uuid,
        openPorts: p.openPorts,
        scanProtocols: p.scanProtocols,
      ));
    }
    for (final d in _found) {
      add(d);
    }
    return merged;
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
  final VoidCallback onManual;
  final String? error;

  const _EmptyState({
    required this.onAdd,
    required this.onManual,
    this.error,
  });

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
                  size: 110, color: Colors.white.withOpacity(0.25)),
            ),
            const SizedBox(height: 22),
            const Text('未配置打印机', style: TextStyle(fontSize: 17)),
            const SizedBox(height: 6),
            const Text('扫描局域网或手动输入 IP',
                style: TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
            const SizedBox(height: 22),
            FilledButton.icon(
              onPressed: onAdd,
              icon: const Icon(Icons.wifi_find, size: 18),
              label: const Text('扫描局域网'),
              style: FilledButton.styleFrom(
                padding: const EdgeInsets.symmetric(horizontal: 26, vertical: 13),
              ),
            ),
            const SizedBox(height: 6),
            TextButton(
              onPressed: onManual,
              child: const Text('手动输入 IP'),
            ),
            if (error != null) ...[
              const SizedBox(height: 16),
              Text(error!, style: const TextStyle(color: MikuColors.warn, fontSize: 13)),
            ],
          ],
        ),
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
      width: double.infinity,
      constraints: const BoxConstraints(maxWidth: 360),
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
  final VoidCallback onManual;
  final String? message;

  const _ScanFailedState({
    required this.onRetry,
    required this.onManual,
    this.message,
  });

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
              padding: const EdgeInsets.symmetric(horizontal: 26, vertical: 13),
            ),
          ),
          const SizedBox(height: 6),
          TextButton(
            onPressed: onManual,
            child: const Text('手动输入 IP'),
          ),
        ],
      ),
    );
  }
}

class _DeviceTile extends StatelessWidget {
  final String title;
  final String detail;
  final bool warn;
  final bool hasScanner;
  final VoidCallback onTap;

  const _DeviceTile({
    required this.title,
    required this.detail,
    this.warn = false,
    this.hasScanner = false,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: onTap,
      borderRadius: BorderRadius.circular(MikuRadius.md),
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 12),
        decoration: BoxDecoration(
          color: MikuColors.card,
          borderRadius: BorderRadius.circular(MikuRadius.md),
          border: Border.all(color: MikuColors.divider),
        ),
        child: Row(
          children: [
            Container(
              width: 44,
              height: 44,
              decoration: BoxDecoration(
                color: MikuColors.surfaceElevated,
                borderRadius: BorderRadius.circular(MikuRadius.input),
              ),
              child: Icon(Icons.print, size: 26, color: Colors.white.withOpacity(0.55)),
            ),
            const SizedBox(width: 14),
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
                        color: MikuColors.primary.withOpacity(0.08),
                        border: Border.all(color: MikuColors.primary),
                        borderRadius: BorderRadius.circular(MikuRadius.sm),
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
            const SizedBox(width: 4),
            const Icon(Icons.chevron_right, color: MikuColors.textSecondary),
          ],
        ),
      ),
    );
  }
}

class DeviceProfileSheet extends StatelessWidget {
  final PrinterProfile profile;
  final ScannerCaps? scanner;
  final bool showUseButton;

  const DeviceProfileSheet({
    super.key,
    required this.profile,
    this.scanner,
    this.showUseButton = true,
  });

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
      child: SingleChildScrollView(
        padding: const EdgeInsets.fromLTRB(20, 10, 20, 24),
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
            if (profile.mediaSizes.isNotEmpty)
              _Row(label: '纸张', value: profile.mediaSizes.take(4).join(' / ')),
            if (profile.resolutions.isNotEmpty)
              _Row(
                  label: '分辨率',
                  value: '${profile.resolutions.join(' / ')} dpi'),
            _Row(label: '双面', value: profile.duplexLabel),
            _Row(label: '色彩', value: profile.colorLabel),
            if (profile.hasScanner) _Row(label: '扫描', value: _scannerLabel),
            _Row(label: '状态', value: profile.runState),
            if (profile.status.isNotEmpty && !profile.status.startsWith('none'))
              _Row(label: '详情', value: profile.status),
            const SizedBox(height: 18),
            if (showUseButton)
              SizedBox(
                width: double.infinity,
                child: FilledButton(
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
