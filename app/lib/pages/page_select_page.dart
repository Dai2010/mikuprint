import 'dart:async';
import 'dart:ui' as ui;

import 'package:flutter/material.dart';

import '../services/page_range.dart';
import '../theme/app_theme.dart';

/// 页面选择：独立一页，三列缩略图 + 全选 / 不全选。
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

  void _selectAll() =>
      setState(() => _sel = List.generate(widget.pageCount, (i) => i + 1).toSet());

  void _selectNone() => setState(_sel.clear);

  Future<void> _askRange() async {
    final ctrl = TextEditingController();
    final ok = await showDialog<bool>(
      context: context,
      builder: (ctx) => AlertDialog(
        backgroundColor: MikuColors.card,
        title: const Text('页码范围'),
        content: TextField(
          controller: ctrl,
          autofocus: true,
          decoration: const InputDecoration(
            hintText: '如 1-3,5',
            helperText: '例：1-3,5 表示第 1 到 3 页和第 5 页',
          ),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(false),
            child: const Text('取消'),
          ),
          TextButton(
            onPressed: () => Navigator.of(ctx).pop(true),
            child: const Text('应用', style: TextStyle(color: MikuColors.primary)),
          ),
        ],
      ),
    );
    final text = ctrl.text;
    ctrl.dispose();
    if (ok != true || !mounted) return;

    final parsed = parsePageRange(text, widget.pageCount);
    if (parsed.isEmpty) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('没有可用的页码'), duration: Duration(seconds: 2)),
      );
      return;
    }
    setState(() => _sel = parsed);
  }

  @override
  Widget build(BuildContext context) {
    return Scaffold(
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
            padding: const EdgeInsets.fromLTRB(16, 12, 16, 4),
            child: Row(
              children: [
                Text('已选 ${_sel.length}/${widget.pageCount}',
                    style: const TextStyle(
                        fontSize: 13, color: MikuColors.textSecondary)),
                const Spacer(),
                OutlinedButton.icon(
                  onPressed: _selectAll,
                  icon: const Icon(Icons.select_all, size: 16, color: MikuColors.primary),
                  label: const Text('全选', style: TextStyle(color: MikuColors.primary)),
                  style: OutlinedButton.styleFrom(
                    side: const BorderSide(color: MikuColors.primary, width: 1.4),
                    padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 6),
                    minimumSize: const Size(0, 34),
                  ),
                ),
                const SizedBox(width: 8),
                OutlinedButton.icon(
                  onPressed: _selectNone,
                  icon: const Icon(Icons.deselect, size: 16, color: MikuColors.textSecondary),
                  label: const Text('不全选',
                      style: TextStyle(color: MikuColors.textSecondary)),
                  style: OutlinedButton.styleFrom(
                    side: const BorderSide(color: MikuColors.divider, width: 1.4),
                    padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 6),
                    minimumSize: const Size(0, 34),
                  ),
                ),
              ],
            ),
          ),
          Expanded(
            child: GridView.builder(
              padding: const EdgeInsets.fromLTRB(16, 8, 16, 16),
              gridDelegate: const SliverGridDelegateWithFixedCrossAxisCount(
                crossAxisCount: 3,
                mainAxisSpacing: 10,
                crossAxisSpacing: 10,
                childAspectRatio: 0.74,
              ),
              itemCount: widget.pageCount,
              itemBuilder: (_, i) {
                final n = i + 1;
                final on = _sel.contains(n);
                final future = widget.thumbs.putIfAbsent(n, () => widget.loadThumb(n));
                return InkWell(
                  borderRadius: BorderRadius.circular(8),
                  onTap: () => setState(() {
                    on ? _sel.remove(n) : _sel.add(n);
                  }),
                  child: Container(
                    decoration: BoxDecoration(
                      color: Colors.white,
                      borderRadius: BorderRadius.circular(8),
                      border: Border.all(
                        color: on ? MikuColors.primary : MikuColors.divider,
                        width: on ? 2.2 : 1,
                      ),
                    ),
                    clipBehavior: Clip.antiAlias,
                    child: Stack(
                      fit: StackFit.expand,
                      children: [
                        FutureBuilder<ui.Image?>(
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
                        Positioned(
                          right: 4,
                          top: 4,
                          child: Icon(
                            on ? Icons.check_circle : Icons.radio_button_unchecked,
                            size: 17,
                            color: on ? MikuColors.primary : Colors.black26,
                          ),
                        ),
                        Positioned(
                          left: 5,
                          bottom: 3,
                          child: Text('$n',
                              style: const TextStyle(fontSize: 10, color: Colors.black54)),
                        ),
                      ],
                    ),
                  ),
                );
              },
            ),
          ),
        ],
      ),
    );
  }
}
