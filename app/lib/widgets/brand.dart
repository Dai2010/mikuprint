import 'dart:math' as math;

import 'package:flutter/material.dart';

import '../theme/app_theme.dart';

IconData stateIcon(String state) {
  if (state == '正在打印') return Icons.print;
  if (state == '空闲') return Icons.check_circle_outline;
  if (state == '休眠') return Icons.bedtime_outlined;
  if (state == '脱机') return Icons.link_off;
  if (state == '未知') return Icons.help_outline;
  return Icons.error_outline;
}

Color stateColor(String state) {
  if (state == '正在打印') return MikuColors.primary;
  if (state == '空闲') return MikuColors.ok;
  if (state == '休眠') return MikuColors.textSecondary;
  if (state == '未知') return MikuColors.textSecondary;
  return MikuColors.warn;
}

/// 首页 AppBar 的双色字标：图标 + miku(青) print(白)。
class MikuWordmark extends StatelessWidget {
  const MikuWordmark({super.key});

  @override
  Widget build(BuildContext context) {
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        ClipRRect(
          borderRadius: BorderRadius.circular(6),
          child: Image.asset(
            'assets/icons/app_icon.png',
            width: 24,
            height: 24,
            fit: BoxFit.cover,
            errorBuilder: (_, __, ___) =>
                const Icon(Icons.print, size: 22, color: MikuColors.primary),
          ),
        ),
        const SizedBox(width: 8),
        Text.rich(
          TextSpan(
            style: const TextStyle(fontSize: 20, fontWeight: FontWeight.w600),
            children: const [
              TextSpan(text: 'miku', style: TextStyle(color: MikuColors.primary)),
              TextSpan(text: 'print', style: TextStyle(color: Colors.white)),
            ],
          ),
        ),
      ],
    );
  }
}

/// 透明底插图 + 低透明度青绿径向柔光与细环刻度。
class StageImage extends StatelessWidget {
  final String asset;
  final double height;
  final IconData fallback;
  final double? width;

  const StageImage({
    super.key,
    required this.asset,
    required this.height,
    required this.fallback,
    this.width,
  });

  @override
  Widget build(BuildContext context) {
    final w = width ?? height * 1.25;
    return SizedBox(
      width: w,
      height: height,
      child: Stack(
        alignment: Alignment.center,
        children: [
          const Positioned.fill(child: CustomPaint(painter: _StageGlowPainter())),
          Image.asset(
            asset,
            height: height * 0.9,
            fit: BoxFit.contain,
            errorBuilder: (_, __, ___) => Icon(
              fallback,
              size: height * 0.62,
              color: Colors.white.withOpacity(0.25),
            ),
          ),
        ],
      ),
    );
  }
}

class _StageGlowPainter extends CustomPainter {
  const _StageGlowPainter();

  @override
  void paint(Canvas canvas, Size size) {
    final center = size.center(Offset.zero);
    final radius = size.shortestSide * 0.5;
    final glow = Paint()
      ..shader = RadialGradient(
        colors: [
          MikuColors.primary.withOpacity(0.14),
          MikuColors.primary.withOpacity(0.05),
          Colors.transparent,
        ],
        stops: const [0.0, 0.55, 1.0],
      ).createShader(Rect.fromCircle(center: center, radius: radius));
    canvas.drawCircle(center, radius, glow);

    final ring = radius * 0.86;
    final ringPaint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1
      ..color = MikuColors.primary.withOpacity(0.18);
    canvas.drawCircle(center, ring, ringPaint);

    final tickPaint = Paint()
      ..strokeWidth = 1
      ..color = MikuColors.primary.withOpacity(0.22);
    const count = 24;
    for (var i = 0; i < count; i++) {
      final a = i * 2 * math.pi / count;
      final inner = ring * (i % 6 == 0 ? 0.86 : 0.91);
      canvas.drawLine(
        center + Offset(math.cos(a) * inner, math.sin(a) * inner),
        center + Offset(math.cos(a) * ring, math.sin(a) * ring),
        tickPaint,
      );
    }
  }

  @override
  bool shouldRepaint(covariant CustomPainter oldDelegate) => false;
}

/// 声波条运行状态：正在打印律动 / 空闲平线 / 休眠暗青呼吸 / 脱机断开线。
class RunStateIndicator extends StatefulWidget {
  final String state;
  final double size;

  const RunStateIndicator({
    super.key,
    required this.state,
    this.size = 16,
  });

  @override
  State<RunStateIndicator> createState() => _RunStateIndicatorState();
}

class _RunStateIndicatorState extends State<RunStateIndicator>
    with SingleTickerProviderStateMixin {
  late final AnimationController _ctrl = AnimationController(
    vsync: this,
    duration: const Duration(milliseconds: 1100),
  );

  bool get _animated => widget.state == '正在打印' || widget.state == '休眠';

  @override
  void initState() {
    super.initState();
    if (_animated) _ctrl.repeat(reverse: true);
  }

  @override
  void didUpdateWidget(covariant RunStateIndicator oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (_animated && !_ctrl.isAnimating) {
      _ctrl.repeat(reverse: true);
    } else if (!_animated && _ctrl.isAnimating) {
      _ctrl.stop();
      _ctrl.value = 0;
    }
  }

  @override
  void dispose() {
    _ctrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return AnimatedBuilder(
      animation: _ctrl,
      builder: (_, __) => CustomPaint(
        size: Size(widget.size * 1.4, widget.size),
        painter: _RunStatePainter(state: widget.state, t: _ctrl.value),
      ),
    );
  }
}

class _RunStatePainter extends CustomPainter {
  final String state;
  final double t;

  const _RunStatePainter({required this.state, required this.t});

  @override
  void paint(Canvas canvas, Size size) {
    final barW = size.width / 7;
    void bar(int i, double fraction, Color color) {
      final h = math.max(2.0, size.height * fraction).toDouble();
      final rect = RRect.fromRectAndRadius(
        Rect.fromLTWH(i * barW * 2, size.height - h, barW, h),
        Radius.circular(barW / 2),
      );
      canvas.drawRRect(rect, Paint()..color = color);
    }

    switch (state) {
      case '正在打印':
        for (var i = 0; i < 4; i++) {
          final phase = (t + i * 0.16) * 2 * math.pi;
          final f = 0.34 + 0.66 * (0.5 + 0.5 * math.sin(phase));
          bar(i, f, MikuColors.primary);
        }
        break;
      case '休眠':
        for (var i = 0; i < 4; i++) {
          final phase = (t + i * 0.12) * 2 * math.pi;
          final f = 0.28 + 0.28 * (0.5 + 0.5 * math.sin(phase));
          bar(i, f, MikuColors.primaryDim.withOpacity(0.75));
        }
        break;
      case '空闲':
        for (var i = 0; i < 4; i++) {
          bar(i, 0.34, MikuColors.ok);
        }
        break;
      case '脱机':
        final h = math.max(2.0, size.height * 0.18).toDouble();
        final w = size.width * 0.34;
        final y = (size.height - h) / 2;
        final paint = Paint()..color = Colors.white24;
        canvas.drawRRect(
          RRect.fromRectAndRadius(
            Rect.fromLTWH(0, y, w, h),
            Radius.circular(h / 2),
          ),
          paint,
        );
        canvas.drawRRect(
          RRect.fromRectAndRadius(
            Rect.fromLTWH(size.width - w, y, w, h),
            Radius.circular(h / 2),
          ),
          paint,
        );
        break;
      default:
        final c = stateColor(state);
        for (var i = 0; i < 4; i++) {
          bar(i, i == 1 ? 0.6 : 0.36, c);
        }
    }
  }

  @override
  bool shouldRepaint(covariant _RunStatePainter oldDelegate) =>
      oldDelegate.state != state || oldDelegate.t != t;
}

/// 局域网扫描时的扩散青绿声波环。
class LanPulse extends StatefulWidget {
  final double size;

  const LanPulse({super.key, this.size = 72});

  @override
  State<LanPulse> createState() => _LanPulseState();
}

class _LanPulseState extends State<LanPulse> with SingleTickerProviderStateMixin {
  late final AnimationController _ctrl = AnimationController(
    vsync: this,
    duration: const Duration(milliseconds: 2400),
  )..repeat();

  @override
  void dispose() {
    _ctrl.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return SizedBox(
      width: widget.size,
      height: widget.size,
      child: AnimatedBuilder(
        animation: _ctrl,
        builder: (_, __) => CustomPaint(painter: _LanPulsePainter(_ctrl.value)),
      ),
    );
  }
}

class _LanPulsePainter extends CustomPainter {
  final double t;

  const _LanPulsePainter(this.t);

  @override
  void paint(Canvas canvas, Size size) {
    final center = size.center(Offset.zero);
    for (var i = 0; i < 3; i++) {
      final p = (t + i / 3) % 1.0;
      final radius = size.shortestSide * (0.16 + 0.34 * p);
      final alpha = (1 - p) * 0.45;
      canvas.drawCircle(
        center,
        radius,
        Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = 1.4
          ..color = MikuColors.primary.withOpacity(alpha),
      );
    }
    canvas.drawCircle(
      center,
      size.shortestSide * 0.09,
      Paint()..color = MikuColors.primary,
    );
  }

  @override
  bool shouldRepaint(covariant _LanPulsePainter oldDelegate) => oldDelegate.t != t;
}
