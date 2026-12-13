import 'package:flutter/material.dart';

import '../models/printer_device.dart';
import '../theme/app_theme.dart';
import 'device_select_page.dart';

/// 首页：顶部设备卡 + 单一「打印」入口。
/// 扫描已按需求并入打印流程，不再单列入口。
class HomePage extends StatefulWidget {
  const HomePage({super.key});

  @override
  State<HomePage> createState() => _HomePageState();
}

class _HomePageState extends State<HomePage> {
  final List<PrinterProfile> _devices = [];
  int _active = 0;

  PrinterProfile? get _current => _devices.isEmpty ? null : _devices[_active];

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
  }

  void _onPrintPressed() {
    if (_current == null) {
      _openDeviceSheet();
      return;
    }
    // TODO: 选文件 -> 按 preferredProtocol 与 formats 排序择一 -> 提交作业
    ScaffoldMessenger.of(context).showSnackBar(
      const SnackBar(content: Text('打印流程待接入'), duration: Duration(seconds: 1)),
    );
  }

  @override
  Widget build(BuildContext context) {
    final dev = _current;
    return Scaffold(
      appBar: AppBar(
        title: const Text('首页'),
        actions: [
          IconButton(
            tooltip: '选择设备',
            icon: const Icon(Icons.print_outlined),
            onPressed: _openDeviceSheet,
          ),
          IconButton(
            tooltip: '设置',
            icon: const Icon(Icons.settings_outlined),
            onPressed: () {},
          ),
        ],
      ),
      body: ListView(
        padding: const EdgeInsets.fromLTRB(16, 16, 16, 32),
        children: [
          _DeviceCard(device: dev, onTap: _openDeviceSheet),
          const SizedBox(height: 28),
          _PrintEntry(enabled: dev != null, onTap: _onPrintPressed),
        ],
      ),
    );
  }
}

class _DeviceCard extends StatelessWidget {
  final PrinterProfile? device;
  final VoidCallback onTap;

  const _DeviceCard({required this.device, required this.onTap});

  @override
  Widget build(BuildContext context) {
    final d = device;
    return InkWell(
      onTap: onTap,
      borderRadius: BorderRadius.circular(14),
      child: Container(
        padding: const EdgeInsets.all(18),
        decoration: BoxDecoration(
          color: KamiColors.card,
          borderRadius: BorderRadius.circular(14),
          border: Border.all(color: KamiColors.divider),
        ),
        child: Row(
          children: [
            Icon(
              d == null ? Icons.print_disabled : Icons.print,
              size: 46,
              color: d == null ? Colors.white24 : Colors.white70,
            ),
            const SizedBox(width: 16),
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(
                    d?.displayName ?? '未选择设备',
                    style: const TextStyle(fontSize: 18, fontWeight: FontWeight.w600),
                  ),
                  const SizedBox(height: 6),
                  Text(
                    d?.ip ?? '点击从局域网添加打印机',
                    style: const TextStyle(color: KamiColors.textSecondary, fontSize: 13),
                  ),
                  if (d != null) ...[
                    const SizedBox(height: 8),
                    Row(
                      children: [
                        _Tag(text: d.colorLabel),
                        const SizedBox(width: 8),
                        _Tag(text: d.duplexLabel),
                        if (d.problemLabel.isNotEmpty) ...[
                          const SizedBox(width: 8),
                          _Tag(text: d.problemLabel, warn: true),
                        ],
                      ],
                    ),
                  ],
                ],
              ),
            ),
            const Icon(Icons.chevron_right, color: KamiColors.textSecondary),
          ],
        ),
      ),
    );
  }
}

class _Tag extends StatelessWidget {
  final String text;
  final bool warn;

  const _Tag({required this.text, this.warn = false});

  @override
  Widget build(BuildContext context) {
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
      decoration: BoxDecoration(
        color: warn ? KamiColors.warn.withOpacity(0.16) : Colors.white.withOpacity(0.06),
        borderRadius: BorderRadius.circular(6),
      ),
      child: Text(
        text,
        style: TextStyle(
          fontSize: 11,
          color: warn ? KamiColors.warn : KamiColors.textSecondary,
        ),
      ),
    );
  }
}

class _PrintEntry extends StatelessWidget {
  final bool enabled;
  final VoidCallback onTap;

  const _PrintEntry({required this.enabled, required this.onTap});

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: onTap,
      borderRadius: BorderRadius.circular(16),
      child: Container(
        padding: const EdgeInsets.symmetric(vertical: 34),
        decoration: BoxDecoration(
          color: KamiColors.card,
          borderRadius: BorderRadius.circular(16),
          border: Border.all(color: KamiColors.divider),
        ),
        child: Column(
          children: [
            Icon(
              Icons.print,
              size: 56,
              color: enabled ? KamiColors.primary : Colors.white24,
            ),
            const SizedBox(height: 12),
            const Text('打印', style: TextStyle(fontSize: 17)),
            const SizedBox(height: 4),
            const Text(
              '文档 · 照片',
              style: TextStyle(fontSize: 12, color: KamiColors.textSecondary),
            ),
          ],
        ),
      ),
    );
  }
}
