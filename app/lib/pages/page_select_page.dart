import 'dart:async';
import 'dart:ui' as ui;

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../services/page_range.dart';
import '../theme/app_theme.dart';

/// 页面选择：独立一页，缩略图网格 + 全选 / 不全选。
///
/// 缩略图缓存由调用方持有并传进来，来回进出这一页不会重渲染。
class PageSelectPage extends StatefulWidget {
  final int pageCount;
  final Set<int> initial;
  final Map<int, Future<ui.Image?>> thumbs;
  final Future<ui.Image?> Function(int pageNo) loadThumb;

  const PageSelectPage({
    super.key,
    required this.pageCount,
    required this.initial,
    required this.thumbs,
    required this.loadThumb,
  });

  @override
  State<PageSelectPage> createState() => _PageSelectPageState();
}

class _PageSelectPageState extends State<PageSelectPage> {
  late Set<int> _sel = {...widget.initial};

  void _selectAll() {
    HapticFeedback.selectionClick();
    setState(() => _sel = List.generate(widget.pageCount, (i) => i + 1).toSet());
  }

  void _selectNone() {
    HapticFeedback.selectionClick();
    setState(_sel.clear);
  }

  Future<void> _askRange() async {
    final ctrl = TextEditingController();
    final result = await showDialog<Set<int>>(
      context: context,
      builder: (ctx) {
        void submitText() {
          final parsed = parsePageRange(ctrl.text, widget.pageCount);
          if (parsed.isEmpty) {
            ScaffoldMessenger.of(ctx).showSnackBar(
              const SnackBar(content: Text('没有可用的页码'), duration: Duration(seconds: 2)),
            );
            return;
          }
          Navigator.of(ctx).pop(parsed);
        }

        void submitParity(bool odd) {
          final set = <int>{
            for (var i = 1; i <= widget.pageCount; i++)
              if (i.isOdd == odd) i,
          };
          if (set.isEmpty) {
            ScaffoldMessenger.of(ctx).showSnackBar(
              const SnackBar(content: Text('没有可用的页码'), duration: Duration(seconds: 2)),
            );
            return;
          }
          Navigator.of(ctx).pop(set);
        }

        return AlertDialog(
          title: const Text('页码范围'),
          content: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              TextField(
                controller: ctrl,
                autofocus: true,
                decoration: const InputDecoration(
                  hintText: '如 1-3,5',
                  helperText: '例：1-3,5 表示第 1 到 3 页和第 5 页',
                ),
                onSubmitted: (_) => submitText(),
              ),
              const SizedBox(height: 12),
              Wrap(
                spacing: 8,
                runSpacing: 8,
                children: [
                  ActionChip(
                    label: const Text('奇数页'),
                    onPressed: () => submitParity(true),
                  ),
                  ActionChip(
                    label: const Text('偶数页'),
                    onPressed: () => submitParity(false),
                  ),
                ],
              ),
            ],
          ),
          actions: [
            TextButton(
              onPressed: () => Navigator.of(ctx).pop(),
              child: const Text('取消'),
            ),
            TextButton(
              onPressed: submitText,
              child: const Text('应用', style: TextStyle(color: MikuColors.primary)),
            ),
          ],
        );
      },
    );
    ctrl.dispose();
    if (!mounted || result == null) return;
    setState(() => _sel = result);
  }

  @override
  Widget build(BuildContext context) {
    return PopScope(
      canPop: false,
      onPopInvokedWithResult: (didPop, result) {
        if (didPop) return;
        Navigator.of(context).pop(_sel);
      },
      child: Scaffold(
        appBar: AppBar(
          title: const Text('页面选择'),
          actions: [
            TextButton(
              onPressed: _askRange,
              child: const Text('范围', style: TextStyle(color: MikuColors.primary)),
            ),
            TextButton(
              onPressed: () => Navigator.of(context).pop(_sel),
              child: const Text('完成', style: TextStyle(color: MikuColors.primary)),
            ),
          ],
        ),
        body: Column(
          children: [
            Padding(
              padding: const EdgeInsets.fromLTRB(16, 12, 16, 8),
              child: Row(
                children: [
                  Text('已选 ${_sel.length}/${widget.pageCount}',
                      style: const TextStyle(
                        fontSize: 13,
                        color: MikuColors.textSecondary,
                        fontFeatures: MikuText.tabular,
                      )),
                  const Spacer(),
                  OutlinedButton.icon(
                    onPressed: _selectAll,
                    icon: const Icon(Icons.select_all, size: 16),
                    label: const Text('全选'),
                    style: OutlinedButton.styleFrom(
                      padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 6),
                      minimumSize: const Size(0, 34),
                    ),
                  ),
                  const SizedBox(width: 8),
                  OutlinedButton.icon(
                    onPressed: _selectNone,
                    icon: const Icon(Icons.deselect, size: 16),
                    label: const Text('不全选'),
                    style: OutlinedButton.styleFrom(
                      foregroundColor: MikuColors.textSecondary,
                      side: const BorderSide(color: MikuColors.divider, width: 1.4),
                      padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 6),
                      minimumSize: const Size(0, 34),
                    ),
                  ),
                ],
              ),
            ),
            const Divider(height: 1),
            Expanded(
              child: LayoutBuilder(
                builder: (context, constraints) {
                  final cols =
                      (constraints.maxWidth / 120).floor().clamp(3, 6).toInt();
                  return GridView.builder(
                    padding: const EdgeInsets.fromLTRB(16, 12, 16, 16),
                    gridDelegate: SliverGridDelegateWithFixedCrossAxisCount(
                      crossAxisCount: cols,
                      mainAxisSpacing: 10,
                      crossAxisSpacing: 10,
                      childAspectRatio: 0.74,
                    ),
                    itemCount: widget.pageCount,
                    itemBuilder: (_, i) {
                      final n = i + 1;
                      final on = _sel.contains(n);
                      final future =
                          widget.thumbs.putIfAbsent(n, () => widget.loadThumb(n));
                      return InkWell(
                        borderRadius: BorderRadius.circular(MikuRadius.sm),
                        onTap: () {
                          HapticFeedback.selectionClick();
                          setState(() {
                            on ? _sel.remove(n) : _sel.add(n);
                          });
                        },
                        child: Container(
                          decoration: BoxDecoration(
                            color: Colors.white,
                            borderRadius: BorderRadius.circular(MikuRadius.sm),
                            border: Border.all(
                              color: on ? MikuColors.primary : MikuColors.divider,
                              width: on ? 2.2 : 1,
                            ),
                          ),
                          clipBehavior: Clip.antiAlias,
                          child: Stack(
                            fit: StackFit.expand,
                            children: [
                              Opacity(
                                opacity: on ? 1.0 : 0.68,
                                child: FutureBuilder<ui.Image?>(
                                  future: future,
                                  builder: (_, snap) {
                                    final img = snap.data;
                                    if (img == null) {
                                      return const Center(
                                        child: SizedBox(
                                          width: 16,
                                          height: 16,
                                          child: CircularProgressIndicator(strokeWidth: 2),
                                        ),
                                      );
                                    }
                                    return RawImage(image: img, fit: BoxFit.contain);
                                  },
                                ),
                              ),
                              Positioned(
                                right: 5,
                                top: 5,
                                child: Container(
                                  width: 20,
                                  height: 20,
                                  decoration: BoxDecoration(
                                    shape: BoxShape.circle,
                                    color: on ? MikuColors.primary : Colors.black38,
                                    border: on
                                        ? null
                                        : Border.all(color: Colors.white70, width: 1.2),
                                  ),
                                  child: on
                                      ? const Icon(Icons.check,
                                          size: 14, color: Colors.white)
                                      : null,
                                ),
                              ),
                              Positioned(
                                left: 5,
                                bottom: 5,
                                child: Container(
                                  padding:
                                      const EdgeInsets.symmetric(horizontal: 6, vertical: 1),
                                  decoration: BoxDecoration(
                                    color: Colors.black54,
                                    borderRadius: BorderRadius.circular(6),
                                  ),
                                  child: Text('$n',
                                      style: const TextStyle(
                                        fontSize: 10,
                                        color: Colors.white,
                                        fontFeatures: MikuText.tabular,
                                      )),
                                ),
                              ),
                            ],
                          ),
                        ),
                      );
                    },
                  );
                },
              ),
            ),
          ],
        ),
      ),
    );
  }
}
