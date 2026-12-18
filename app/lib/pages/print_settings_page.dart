import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/paper.dart';
import '../models/print_options.dart';
import '../models/printer_device.dart';
import '../services/duplex_planner.dart';
import '../theme/app_theme.dart';

/// 打印参数设置页：从打印页底部面板迁出，改的每一项都立刻回传给打印页。
class PrintSettingsPage extends StatefulWidget {
  final PrinterProfile printer;
  final PrintOptions initial;
  final List<int> selectedPages;
  final ValueChanged<PrintOptions> onChanged;

  const PrintSettingsPage({
    super.key,
    required this.printer,
    required this.initial,
    required this.selectedPages,
    required this.onChanged,
  });

  @override
  State<PrintSettingsPage> createState() => _PrintSettingsPageState();
}

class _PrintSettingsPageState extends State<PrintSettingsPage> {
  late PrintOptions _opts = widget.initial;

  bool get _supportsDuplex =>
      widget.printer.duplex == DuplexCapability.supported;

  bool get _supportsColor => widget.printer.color == ColorCapability.color;

  bool get _supportsBorderless => widget.printer.borderless;

  void _update(PrintOptions o) {
    HapticFeedback.selectionClick();
    setState(() => _opts = o);
    widget.onChanged(o);
  }

  String _manualHint() => planManualDuplex(widget.selectedPages).hint;

  Widget _label(String s) => Padding(
        padding: const EdgeInsets.only(bottom: 8),
        child: Text(
          s,
          style: const TextStyle(fontSize: 13, color: MikuColors.textSecondary),
        ),
      );

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(
        title: const Text('打印设置'),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(context).pop(),
            child: const Text('完成', style: TextStyle(color: MikuColors.primary)),
          ),
        ],
      ),
      body: SingleChildScrollView(
        padding: const EdgeInsets.fromLTRB(16, 16, 16, 28),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            _label('纸型'),
            Wrap(
              spacing: 8,
              runSpacing: 8,
              children: PaperSize.values.map((p) {
                final on = _opts.paper == p;
                final supported = p.supportedBy(widget.printer.mediaSizes);
                return ChoiceChip(
                  label: Text(p.label),
                  selected: on,
                  onSelected:
                      supported ? (_) => _update(_opts.copyWith(paper: p)) : null,
                );
              }).toList(),
            ),
            const SizedBox(height: 18),
            _label('缩放'),
            SegmentedButton<ScaleMode>(
              segments: const [
                ButtonSegment(value: ScaleMode.fit, label: Text('适应纸张')),
                ButtonSegment(value: ScaleMode.actual, label: Text('实际大小')),
                ButtonSegment(value: ScaleMode.fill, label: Text('铺满整页')),
              ],
              selected: {_opts.scaleMode},
              onSelectionChanged: (s) =>
                  _update(_opts.copyWith(scaleMode: s.first)),
            ),
            const SizedBox(height: 18),
            _label('边距'),
            SegmentedButton<MarginMode>(
              segments: [
                const ButtonSegment(
                  value: MarginMode.standard,
                  label: Text('标准边距'),
                ),
                ButtonSegment(
                  value: MarginMode.borderless,
                  label: const Text('无边距'),
                  enabled: _supportsBorderless,
                ),
              ],
              selected: {
                !_supportsBorderless && _opts.marginMode == MarginMode.borderless
                    ? MarginMode.standard
                    : _opts.marginMode
              },
              onSelectionChanged: (s) =>
                  _update(_opts.copyWith(marginMode: s.first)),
            ),
            const SizedBox(height: 18),
            _label('色彩'),
            SegmentedButton<ColorMode>(
              segments: [
                const ButtonSegment(value: ColorMode.mono, label: Text('黑白')),
                ButtonSegment(
                  value: ColorMode.color,
                  label: const Text('彩色'),
                  enabled: _supportsColor,
                ),
              ],
              selected: {_opts.color},
              onSelectionChanged: (s) => _update(_opts.copyWith(color: s.first)),
            ),
            const SizedBox(height: 18),
            _label('份数'),
            Row(
              children: [
                IconButton(
                  onPressed: _opts.copies > 1
                      ? () => _update(_opts.copyWith(copies: _opts.copies - 1))
                      : null,
                  icon: const Icon(Icons.remove_circle_outline),
                ),
                Text(
                  '${_opts.copies} 份',
                  style: const TextStyle(
                    fontSize: 15,
                    fontFeatures: MikuText.tabular,
                  ),
                ),
                IconButton(
                  onPressed: _opts.copies < 99
                      ? () => _update(_opts.copyWith(copies: _opts.copies + 1))
                      : null,
                  icon: const Icon(Icons.add_circle_outline),
                ),
              ],
            ),
            const SizedBox(height: 10),
            _label('每面页数'),
            Wrap(
              spacing: 8,
              runSpacing: 8,
              children: [1, 2, 4, 6, 9].map((n) {
                final on = _opts.pagesPerSheet == n;
                return ChoiceChip(
                  label: Text('$n 页'),
                  selected: on,
                  onSelected: (_) => _update(_opts.copyWith(
                    pagesPerSheet: n,
                    sides: n > 1 && _opts.sides == SidesMode.manualDuplex
                        ? SidesMode.simplex
                        : _opts.sides,
                  )),
                );
              }).toList(),
            ),
            const SizedBox(height: 18),
            _label('单双面'),
            SegmentedButton<SidesMode>(
              segments: _supportsDuplex
                  ? const [
                      ButtonSegment(value: SidesMode.simplex, label: Text('单面')),
                      ButtonSegment(
                        value: SidesMode.autoDuplex,
                        label: Text('自动双面'),
                      ),
                    ]
                  : [
                      const ButtonSegment(
                        value: SidesMode.simplex,
                        label: Text('单面'),
                      ),
                      ButtonSegment(
                        value: SidesMode.manualDuplex,
                        label: const Text('手动双面'),
                        enabled: _opts.pagesPerSheet <= 1,
                      ),
                    ],
              selected: {
                _supportsDuplex && _opts.sides == SidesMode.manualDuplex
                    ? SidesMode.simplex
                    : _opts.sides
              },
              onSelectionChanged: (s) => _update(_opts.copyWith(sides: s.first)),
            ),
            if (!_supportsDuplex && _opts.sides == SidesMode.manualDuplex) ...[
              const SizedBox(height: 10),
              Text(
                _manualHint(),
                style:
                    const TextStyle(fontSize: 12, color: MikuColors.textSecondary),
              ),
            ],
          ],
        ),
      ),
    );
  }
}
