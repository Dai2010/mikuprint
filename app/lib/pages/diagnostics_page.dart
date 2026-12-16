import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../services/print_trace.dart';
import '../theme/app_theme.dart';

/// 诊断日志独立页。
class DiagnosticsPage extends StatefulWidget {
  const DiagnosticsPage({super.key});

  @override
  State<DiagnosticsPage> createState() => _DiagnosticsPageState();
}

class _DiagnosticsPageState extends State<DiagnosticsPage> {
  List<String> _lines = const [];
  bool _loading = true;

  @override
  void initState() {
    super.initState();
    _load();
  }

  Future<void> _load() async {
    await PrintTrace.ensureLoaded();
    final lines = await PrintTrace.tail(40);
    if (!mounted) return;
    setState(() {
      _lines = lines;
      _loading = false;
    });
  }

  @override
  Widget build(BuildContext context) {
    final hasLines = _lines.isNotEmpty;
    return Scaffold(
      appBar: AppBar(
        title: const Text('诊断日志'),
        actions: [
          TextButton(
            onPressed: hasLines
                ? () async {
                    await Clipboard.setData(ClipboardData(text: _lines.join('\n')));
                    if (!mounted) return;
                    ScaffoldMessenger.of(context).showSnackBar(
                      const SnackBar(
                        content: Text('已复制'),
                        duration: Duration(seconds: 2),
                      ),
                    );
                  }
                : null,
            child: const Text('复制', style: TextStyle(color: MikuColors.primary)),
          ),
          TextButton(
            onPressed: hasLines
                ? () async {
                    await PrintTrace.clear();
                    if (mounted) setState(() => _lines = const []);
                  }
                : null,
            child: const Text('清空', style: TextStyle(color: MikuColors.primary)),
          ),
        ],
      ),
      body: _loading
          ? const Center(child: CircularProgressIndicator())
          : SingleChildScrollView(
              padding: const EdgeInsets.fromLTRB(16, 8, 16, 28),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  SwitchListTile(
                    contentPadding: EdgeInsets.zero,
                    dense: true,
                    title: const Text('记录打印日志', style: TextStyle(fontSize: 14)),
                    value: PrintTrace.enabled,
                    onChanged: (v) async {
                      await PrintTrace.setEnabled(v);
                      final fresh = await PrintTrace.tail(40);
                      if (!mounted) return;
                      setState(() => _lines = fresh);
                    },
                  ),
                  Container(
                    width: double.infinity,
                    padding: const EdgeInsets.all(12),
                    decoration: BoxDecoration(
                      color: MikuColors.surfaceElevated,
                      borderRadius: BorderRadius.circular(MikuRadius.sm),
                      border: Border.all(color: MikuColors.divider),
                    ),
                    child: SelectableText(
                      hasLines
                          ? _lines.join('\n')
                          : (PrintTrace.enabled ? '还没有记录' : '日志未开启'),
                      style: const TextStyle(
                          fontSize: 11, fontFamily: 'monospace', height: 1.45),
                    ),
                  ),
                ],
              ),
            ),
    );
  }
}
