import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/paper.dart';
import '../models/print_options.dart';
import '../services/app_settings.dart';
import '../services/print_trace.dart';
import '../theme/app_theme.dart';
import 'diagnostics_page.dart';

/// 应用设置独立页：新任务默认值、诊断日志开关与第三方许可。
class AppSettingsPage extends StatefulWidget {
  const AppSettingsPage({super.key});

  @override
  State<AppSettingsPage> createState() => _AppSettingsPageState();
}

class _AppSettingsPageState extends State<AppSettingsPage> {
  AppSettings _s = const AppSettings();
  bool _loading = true;

  @override
  void initState() {
    super.initState();
    _load();
  }

  Future<void> _load() async {
    final s = await AppSettings.load();
    await PrintTrace.ensureLoaded();
    if (!mounted) return;
    setState(() {
      _s = s;
      _loading = false;
    });
  }

  Future<void> _update(AppSettings next) async {
    setState(() => _s = next);
    await AppSettings.save(next);
  }

  Future<void> _openNotices() async {
    String text;
    try {
      text = await rootBundle.loadString('assets/licenses/THIRD_PARTY_NOTICES.md');
    } catch (_) {
      text = '未能读取第三方声明';
    }
    if (!mounted) return;
    await showDialog<void>(
      context: context,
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

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: const Text('设置')),
      body: _loading
          ? const Center(child: CircularProgressIndicator())
          : SingleChildScrollView(
              padding: const EdgeInsets.fromLTRB(16, 16, 16, 28),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  const Text('默认纸型',
                      style: TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
                  const SizedBox(height: 8),
                  Wrap(
                    spacing: 8,
                    runSpacing: 8,
                    children: PaperSize.values.map((p) {
                      return ChoiceChip(
                        label: Text(p.label),
                        selected: _s.paper == p,
                        onSelected: (_) => _update(_s.copyWith(paper: p)),
                      );
                    }).toList(),
                  ),
                  const SizedBox(height: 18),
                  const Text('默认色彩',
                      style: TextStyle(fontSize: 13, color: MikuColors.textSecondary)),
                  const SizedBox(height: 8),
                  SegmentedButton<ColorMode>(
                    segments: const [
                      ButtonSegment(value: ColorMode.mono, label: Text('黑白')),
                      ButtonSegment(value: ColorMode.color, label: Text('彩色')),
                    ],
                    selected: {_s.color},
                    onSelectionChanged: (v) => _update(_s.copyWith(color: v.first)),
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
                      if (mounted) setState(() {});
                    },
                  ),
                  if (PrintTrace.enabled)
                    Align(
                      alignment: Alignment.centerLeft,
                      child: TextButton(
                        onPressed: () => Navigator.of(context).push(
                          MaterialPageRoute(builder: (_) => const DiagnosticsPage()),
                        ),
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
                        onPressed: _openNotices,
                        child: const Text('第三方许可'),
                      ),
                    ],
                  ),
                ],
              ),
            ),
    );
  }
}
