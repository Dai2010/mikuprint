import 'package:flutter/material.dart';

import '../theme/app_theme.dart';

/// 扫描导出方式独立页：图片或合并 PDF。
class ScanExportPage extends StatelessWidget {
  final int pageCount;

  const ScanExportPage({super.key, required this.pageCount});

  @override
  Widget build(BuildContext context) {
    return Scaffold(
      appBar: AppBar(title: Text('导出 $pageCount 页')),
      body: ListView(
        padding: const EdgeInsets.fromLTRB(16, 16, 16, 28),
        children: [
          _ExportTile(
            icon: Icons.image_outlined,
            title: '图片',
            subtitle: '每页一张图片，保存到相册',
            onTap: () => Navigator.of(context).pop('image'),
          ),
          const SizedBox(height: 10),
          _ExportTile(
            icon: Icons.picture_as_pdf_outlined,
            title: 'PDF',
            subtitle: pageCount > 1 ? '多页合并为一个 PDF' : null,
            onTap: () => Navigator.of(context).pop('pdf'),
          ),
        ],
      ),
    );
  }
}

class _ExportTile extends StatelessWidget {
  final IconData icon;
  final String title;
  final String? subtitle;
  final VoidCallback onTap;

  const _ExportTile({
    required this.icon,
    required this.title,
    required this.subtitle,
    required this.onTap,
  });

  @override
  Widget build(BuildContext context) {
    return InkWell(
      onTap: onTap,
      borderRadius: BorderRadius.circular(MikuRadius.md),
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 14),
        decoration: BoxDecoration(
          color: MikuColors.card,
          borderRadius: BorderRadius.circular(MikuRadius.md),
          border: Border.all(color: MikuColors.divider),
        ),
        child: Row(
          children: [
            Icon(icon, size: 26, color: MikuColors.primary),
            const SizedBox(width: 14),
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(title, style: const TextStyle(fontSize: 15)),
                  if (subtitle != null && subtitle!.isNotEmpty) ...[
                    const SizedBox(height: 2),
                    Text(subtitle!,
                        style: const TextStyle(
                            fontSize: 12, color: MikuColors.textSecondary)),
                  ],
                ],
              ),
            ),
            const Icon(Icons.chevron_right, color: MikuColors.textSecondary),
          ],
        ),
      ),
    );
  }
}
