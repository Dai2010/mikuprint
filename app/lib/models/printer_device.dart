/// 与 core/include/mikuprint.h 一一对应。

enum DuplexCapability { unknown, simplexOnly, supported }

enum ColorCapability { unknown, mono, color }

class PortMask {
  static const none = 0;
  static const ipp631 = 1 << 0;
  static const raw9100 = 1 << 1;
  static const http = 1 << 2;
  static const lpd515 = 1 << 3;
}

/// 阶段 1：局域网扫描结果，一个 IP 一条。
class DiscoveredDevice {
  final String ip;
  final String rawName;
  final String uuid;
  final int openPorts;
  final String mdnsPdl;
  final String mdnsTy;
  final bool isCups;
  final int scanProtocols;
  final String mdnsRp;
  final String mdnsNote;
  final String mdnsProduct;
  final String mdnsAdminurl;
  final String lpdQueue;

  const DiscoveredDevice({
    required this.ip,
    this.rawName = '',
    this.uuid = '',
    required this.openPorts,
    this.mdnsPdl = '',
    this.mdnsTy = '',
    this.isCups = false,
    this.scanProtocols = 0,
    this.mdnsRp = '',
    this.mdnsNote = '',
    this.mdnsProduct = '',
    this.mdnsAdminurl = '',
    this.lpdQueue = '',
  });

  /// 有扫描单元才在列表里挂「扫描」标记。
  bool get hasScanner => scanProtocols != 0;

  /// 有 631 / 9100 / LPD 才算能打印；只有 eSCL 的独立扫描仪不满足。
  bool get hasPrinter => has631 || has9100 || hasLpd;

  /// 扫不出名字就显示「未命名设备」。
  String get displayName => rawName.trim().isEmpty ? '未命名设备' : rawName.trim();

  bool get has631 => (openPorts & PortMask.ipp631) != 0;
  bool get has9100 => (openPorts & PortMask.raw9100) != 0;
  bool get hasLpd => (openPorts & PortMask.lpd515) != 0;

  String get portLabel {
    final parts = <String>[];
    if (has631) parts.add('631');
    if (has9100) parts.add('9100');
    if (hasLpd) parts.add('515');
    return parts.join(' · ');
  }
}

/// 阶段 2：选中设备后探测出的能力档案。
class PrinterProfile {
  final String ip;
  final String rawName;
  final String model;
  final String uuid;
  final int openPorts;
  int usableProtocols;
  int preferredProtocol;
  final List<String> formats;
  final int formatMask;
  final String ippPath;
  final String failReason;
  final String mdnsPdl;
  String lpdQueue;
  final DuplexCapability duplex;
  final ColorCapability color;
  final String status;
  final bool acceptingJobs;
  final int scanProtocols;
  int state;
  String stateMessage;
  final String mediaDefault;
  final List<String> mediaSizes;
  final List<String> mediaTypes;
  final List<String> mediaTrays;
  final List<String> colorModes;
  final List<String> sides;
  final List<int> resolutions;
  final List<int> printQualities;
  final int maxCopies;
  final bool borderless;
  final bool canPrintPdf;
  final bool canPrintPclm;
  final bool canPrintPwg;
  final bool canPrintUrf;
  final bool canPrintPcl5;
  final bool canPrintPcl6;
  final bool canPrintPs;
  bool online;

  PrinterProfile({
    required this.ip,
    required this.rawName,
    this.model = '',
    this.uuid = '',
    required this.openPorts,
    required this.usableProtocols,
    required this.preferredProtocol,
    required this.formats,
    int? formatMask,
    this.ippPath = '',
    this.failReason = '',
    this.mdnsPdl = '',
    this.lpdQueue = '',
    required this.duplex,
    required this.color,
    this.status = '',
    this.acceptingJobs = true,
    this.scanProtocols = 0,
    this.state = 0,
    this.stateMessage = '',
    this.mediaDefault = '',
    this.mediaSizes = const [],
    this.mediaTypes = const [],
    this.mediaTrays = const [],
    this.colorModes = const [],
    this.sides = const [],
    this.resolutions = const [],
    this.printQualities = const [],
    this.maxCopies = 0,
    this.borderless = false,
    this.canPrintPdf = false,
    this.canPrintPclm = false,
    this.canPrintPwg = false,
    this.canPrintUrf = false,
    this.canPrintPcl5 = false,
    this.canPrintPcl6 = false,
    this.canPrintPs = false,
    this.online = true,
  }) : formatMask = formatMask ?? encodeFormats(formats);

  bool get hasScanner => scanProtocols != 0;

  bool get hasPrinter =>
      (usableProtocols &
              (PortMask.ipp631 | PortMask.raw9100 | PortMask.lpd515)) !=
          0;

  /// IPP printer-state: 3 空闲 / 4 打印中 / 5 停止；休眠靠状态消息判断。
  String get runState {
    if (!online) return '脱机';
    final m = stateMessage.toLowerCase();
    if (m.contains('sleep') || stateMessage.contains('休眠') || stateMessage.contains('省电')) {
      return '休眠';
    }
    if (state == 4) return '正在打印';
    if (state == 5) return problemLabel.isEmpty ? '已停止' : problemLabel;
    if (state == 3) return '空闲';
    return '未知';
  }

  String get displayName => rawName.trim().isEmpty ? '未命名设备' : rawName.trim();

  String get protocolLabel {
    final parts = <String>[];
    if ((usableProtocols & PortMask.ipp631) != 0) parts.add('IPP 631');
    if ((usableProtocols & PortMask.raw9100) != 0) parts.add('Raw 9100');
    if ((usableProtocols & PortMask.lpd515) != 0) parts.add('LPD 515');
    return parts.isEmpty ? '未知' : parts.join(' / ');
  }

  String get preferredLabel {
    if ((preferredProtocol & PortMask.ipp631) != 0) return 'IPP 631';
    if ((preferredProtocol & PortMask.raw9100) != 0) return 'Raw 9100';
    if ((preferredProtocol & PortMask.lpd515) != 0) return 'LPD 515';
    return 'Raw 9100';
  }

  String get duplexLabel => switch (duplex) {
        DuplexCapability.supported => '支持双面',
        DuplexCapability.simplexOnly => '仅单面',
        DuplexCapability.unknown => '双面未知',
      };

  String get colorLabel => switch (color) {
        ColorCapability.color => '彩色',
        ColorCapability.mono => '黑白',
        ColorCapability.unknown => '色彩未知',
      };

  String get formatLabel => formats.isEmpty ? '未探测到' : formats.join(' / ');

  /// 「脱机」「缺纸」这类短提示，空字符串表示正常。
  String get problemLabel {
    if (!online) return '脱机';
    if (!acceptingJobs) return '不接收作业';
    if (status.contains('media-empty')) return '缺纸';
    if (status.contains('media-jam')) return '卡纸';
    if (status.contains('door-open')) return '舱门未关';
    return '';
  }
}

/// 落盘用的 JSON 形状：只存「这台机器是什么」，不存瞬时状态。
Map<String, Object?> profileToJson(PrinterProfile p) => {
      'ip': p.ip,
      'rawName': p.rawName,
      'model': p.model,
      'uuid': p.uuid,
      'openPorts': p.openPorts,
      'usableProtocols': p.usableProtocols,
      'preferredProtocol': p.preferredProtocol,
      'formats': p.formats,
      'formatMask': p.formatMask,
      'ippPath': p.ippPath,
      'failReason': p.failReason,
      'mdnsPdl': p.mdnsPdl,
      'lpdQueue': p.lpdQueue,
      'duplex': p.duplex.index,
      'color': p.color.index,
      'scanProtocols': p.scanProtocols,
      'state': p.state,
      'stateMessage': p.stateMessage,
      'mediaDefault': p.mediaDefault,
      'mediaSizes': p.mediaSizes,
      'mediaTypes': p.mediaTypes,
      'mediaTrays': p.mediaTrays,
      'colorModes': p.colorModes,
      'sides': p.sides,
      'resolutions': p.resolutions,
      'printQualities': p.printQualities,
      'maxCopies': p.maxCopies,
      'borderless': p.borderless,
      'canPrintPdf': p.canPrintPdf,
      'canPrintPclm': p.canPrintPclm,
      'canPrintPwg': p.canPrintPwg,
      'canPrintUrf': p.canPrintUrf,
      'canPrintPcl5': p.canPrintPcl5,
      'canPrintPcl6': p.canPrintPcl6,
      'canPrintPs': p.canPrintPs,
    };

PrinterProfile profileFromJson(Map<String, Object?> j) {
  int asInt(Object? v, [int d = 0]) => v is num ? v.toInt() : d;
  bool asBool(Object? v) => v == true;
  List<String> strList(Object? v) =>
      ((v as List?) ?? const []).whereType<String>().toList();
  List<int> intList(Object? v) =>
      ((v as List?) ?? const []).whereType<num>().map((e) => e.toInt()).toList();
  final formats = ((j['formats'] as List?) ?? const []).whereType<String>().toList();
  return PrinterProfile(
    ip: (j['ip'] as String?) ?? '',
    rawName: (j['rawName'] as String?) ?? '',
    model: (j['model'] as String?) ?? '',
    uuid: (j['uuid'] as String?) ?? '',
    openPorts: asInt(j['openPorts']),
    usableProtocols: asInt(j['usableProtocols']),
    preferredProtocol: asInt(j['preferredProtocol']),
    formats: formats,
    formatMask: j['formatMask'] is num ? asInt(j['formatMask']) : encodeFormats(formats),
    ippPath: (j['ippPath'] as String?) ?? '',
    failReason: (j['failReason'] as String?) ?? '',
    mdnsPdl: (j['mdnsPdl'] as String?) ?? '',
    lpdQueue: (j['lpdQueue'] as String?) ?? '',
    duplex: DuplexCapability.values[asInt(j['duplex']).clamp(0, 2)],
    color: ColorCapability.values[asInt(j['color']).clamp(0, 2)],
    scanProtocols: asInt(j['scanProtocols']),
    state: asInt(j['state']),
    stateMessage: (j['stateMessage'] as String?) ?? '',
    mediaDefault: (j['mediaDefault'] as String?) ?? '',
    mediaSizes: strList(j['mediaSizes']),
    mediaTypes: strList(j['mediaTypes']),
    mediaTrays: strList(j['mediaTrays']),
    colorModes: strList(j['colorModes']),
    sides: strList(j['sides']),
    resolutions: intList(j['resolutions']),
    printQualities: intList(j['printQualities']),
    maxCopies: asInt(j['maxCopies']),
    borderless: asBool(j['borderless']),
    canPrintPdf: asBool(j['canPrintPdf']),
    canPrintPclm: asBool(j['canPrintPclm']),
    canPrintPwg: asBool(j['canPrintPwg']),
    canPrintUrf: asBool(j['canPrintUrf']),
    canPrintPcl5: asBool(j['canPrintPcl5']),
    canPrintPcl6: asBool(j['canPrintPcl6']),
    canPrintPs: asBool(j['canPrintPs']),
  );
}

/// 与 core 的 KP_FMT_* 位掩码一致。
const kpFormatNames = ['URF', 'PWG', 'PCLm', 'PDF', 'PCL6', 'PCL5', 'HBP', 'PS'];

List<String> decodeFormats(int mask) {
  final out = <String>[];
  for (var i = 0; i < kpFormatNames.length; i++) {
    if ((mask & (1 << i)) != 0) out.add(kpFormatNames[i]);
  }
  return out;
}

int encodeFormats(List<String> formats) {
  var mask = 0;
  for (final f in formats) {
    final i = kpFormatNames.indexOf(f);
    if (i >= 0) mask |= 1 << i;
  }
  return mask;
}
