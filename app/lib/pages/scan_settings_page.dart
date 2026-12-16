import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/scanner_caps.dart';
import '../theme/app_theme.dart';

/// 扫描参数独立页：输入源 / 色彩 / 分辨率，点每一行弹出悬浮单选菜单。
class ScanSettingsPage extends StatefulWidget {
  final ScannerCaps caps;
  final ScanSource initialSource;
  final ScanColor initialColor;
  final int initialDpi;
  final ValueChanged<ScanSource> onSourceChanged;
  final ValueChanged<ScanColor> onColorChanged;
  final ValueChanged<int> onDpiChanged;

  const ScanSettingsPage({
    super.key,
    required this.caps,
    required this.initialSource,
    required this.initialColor,
    required this.initialDpi,
    required this.onSourceChanged,
    required this.onColorChanged,
    required this.onDpiChanged,
  });

  @override
  State<ScanSettingsPage> createState() => _ScanSettingsPageState();
}

class _ScanSettingsPageState extends State<ScanSettingsPage> {
  late ScanSource _source = widget.initialSource;
  late ScanColor _color = widget.initialColor;
  late int _dpi = widget.initialDpi;

  @override
  Widget build(BuildContext context) {
    final caps = widget.caps;
    return Scaffold(
      appBar: AppBar(title: const Text('扫描设置')),
      body: ListView(
        padding: const EdgeInsets.fromLTRB(16, 16, 16, 28),
        children: [
          Container(
            decoration: BoxDecoration(
              color: MikuColors.card,
              borderRadius: BorderRadius.circular(MikuRadius.md),
              border: Border.all(color: MikuColors.divider),
            ),
            clipBehavior: Clip.antiAlias,
            child: Column(
              children: [
                _ChoiceRow<ScanSource>(
                  label: '输入源',
                  selected: _source,
                  options: [for (final s in caps.sources) (s, s.label)],
                  onSelected: (v) {
                    setState(() => _source = v);
                    widget.onSourceChanged(v);
                  },
                ),
                const Divider(height: 1, indent: 16, endIndent: 16),
                _ChoiceRow<ScanColor>(
                  label: '色彩',
                  selected: _color,
                  options: [for (final c in caps.colors) (c, c.label)],
                  onSelected: (v) {
                    setState(() => _color = v);
                    widget.onColorChanged(v);
                  },
                ),
                const Divider(height: 1, indent: 16, endIndent: 16),
                _ChoiceRow<int>(
                  label: '分辨率',
                  selected: _dpi,
                  options: [for (final d in caps.resolutions) (d, '$d dpi')],
                  onSelected: (v) {
                    setState(() => _dpi = v);
                    widget.onDpiChanged(v);
                  },
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

class _ChoiceRow<T> extends StatelessWidget {
  final String label;
  final T selected;
  final List<(T, String)> options;
  final ValueChanged<T> onSelected;

  const _ChoiceRow({
    required this.label,
    required this.selected,
    required this.options,
    required this.onSelected,
  });

  String get _currentLabel {
    for (final o in options) {
      if (o.$1 == selected) return o.$2;
    }
    return options.isEmpty ? '—' : options.first.$2;
  }

  @override
  Widget build(BuildContext context) {
    final enabled = options.length > 1;
    final current = _currentLabel;
    return PopupMenuButton<T>(
      enabled: enabled,
      position: PopupMenuPosition.under,
      padding: EdgeInsets.zero,
      color: MikuColors.card,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(MikuRadius.md),
      ),
      onSelected: (v) {
        HapticFeedback.selectionClick();
        onSelected(v);
      },
      itemBuilder: (_) => [
        for (final o in options)
          PopupMenuItem<T>(
            value: o.$1,
            height: 42,
            child: Row(
              children: [
                Expanded(
                  child: Text(
                    o.$2,
                    style: TextStyle(
                      fontSize: 14,
                      color: o.$1 == selected ? MikuColors.primary : Colors.white,
                      fontFeatures: MikuText.tabular,
                    ),
                  ),
                ),
                if (o.$1 == selected)
                  const Icon(Icons.check, size: 18, color: MikuColors.primary),
              ],
            ),
          ),
      ],
      child: SizedBox(
        width: double.infinity,
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 15),
          child: Row(
            children: [
              SizedBox(
                width: 84,
                child: Text(
                  label,
                  style: const TextStyle(fontSize: 13, color: MikuColors.textSecondary),
                ),
              ),
              Expanded(
                child: Text(
                  current,
                  style: TextStyle(
                    fontSize: 14,
                    color: enabled ? Colors.white : Colors.white70,
                    fontFeatures: MikuText.tabular,
                  ),
                ),
              ),
              if (enabled)
                const Icon(Icons.unfold_more, size: 16, color: MikuColors.textSecondary),
            ],
          ),
        ),
      ),
    );
  }
}
