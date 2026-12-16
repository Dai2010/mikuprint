import 'package:flutter/material.dart';

import '../models/printer_device.dart';
import '../models/scanner_caps.dart';
import '../theme/app_theme.dart';

/// 设备能力详情独立页：设备页「使用此设备」与首页菜单「查看能力详情」共用。
class DeviceProfilePage extends StatelessWidget {
  final PrinterProfile profile;
  final ScannerCaps? scanner;
  final bool showUseButton;

  const DeviceProfilePage({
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
    return Scaffold(
      appBar: AppBar(title: const Text('设备信息')),
      body: SingleChildScrollView(
        padding: const EdgeInsets.fromLTRB(20, 16, 20, 28),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(profile.displayName, style: const TextStyle(fontSize: 18)),
            const SizedBox(height: 4),
            Text(
              profile.ip,
              style: const TextStyle(
                color: MikuColors.textSecondary,
                fontFeatures: MikuText.tabular,
              ),
            ),
            const SizedBox(height: 18),
            _Row(label: '协议', value: profile.protocolLabel),
            _Row(label: '首选通道', value: profile.preferredLabel),
            _Row(label: '支持格式', value: profile.formatLabel),
            if (profile.mediaSizes.isNotEmpty)
              _Row(label: '纸张', value: profile.mediaSizes.take(4).join(' / ')),
            if (profile.resolutions.isNotEmpty)
              _Row(label: '分辨率', value: '${profile.resolutions.join(' / ')} dpi'),
            _Row(label: '双面', value: profile.duplexLabel),
            _Row(label: '色彩', value: profile.colorLabel),
            if (profile.hasScanner) _Row(label: '扫描', value: _scannerLabel),
            _Row(label: '状态', value: profile.runState),
            if (profile.status.isNotEmpty && !profile.status.startsWith('none'))
              _Row(label: '详情', value: profile.status),
            if (showUseButton) ...[
              const SizedBox(height: 22),
              SizedBox(
                width: double.infinity,
                child: FilledButton(
                  onPressed: () => Navigator.of(context).pop(true),
                  child: const Text('使用此设备'),
                ),
              ),
            ],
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
            child: Text(label,
                style: const TextStyle(color: MikuColors.textSecondary, fontSize: 13)),
          ),
          Expanded(child: Text(value, style: const TextStyle(fontSize: 13))),
        ],
      ),
    );
  }
}
