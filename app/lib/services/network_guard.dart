import 'dart:io';

import 'package:connectivity_plus/connectivity_plus.dart';

/// 扫描前的网络闸门。
///
/// 规则：Android 上只有移动数据时直接拒绝扫描，提示用户连 Wi-Fi；
/// Linux 桌面不做限制（有线/虚拟网卡都可能承载局域网）。
class NetworkGuard {
  static Future<NetworkGuardResult> checkLanScanAllowed() async {
    if (!Platform.isAndroid) {
      return const NetworkGuardResult(allowed: true);
    }

    final results = await Connectivity().checkConnectivity();
    final hasLan = results.contains(ConnectivityResult.wifi) ||
        results.contains(ConnectivityResult.ethernet) ||
        results.contains(ConnectivityResult.vpn);

    if (hasLan) {
      return const NetworkGuardResult(allowed: true);
    }

    final mobileOnly = results.contains(ConnectivityResult.mobile);
    if (mobileOnly) {
      return const NetworkGuardResult(
        allowed: false,
        message: '当前使用移动数据，请连接 Wi-Fi 后扫描',
      );
    }

    return const NetworkGuardResult(
      allowed: false,
      message: '未连接到局域网',
    );
  }
}

class NetworkGuardResult {
  final bool allowed;
  final String message;

  const NetworkGuardResult({required this.allowed, this.message = ''});
}
