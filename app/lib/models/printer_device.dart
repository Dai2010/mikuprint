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
  String rawName;
  String model;
  String uuid;
  final int openPorts;
  int usableProtocols;
  int preferredProtocol;
  List<String> formats;
  int formatMask;
  String ippPath;
  String failReason;
  String mdnsPdl;
  String lpdQueue;
  DuplexCapability duplex;
  ColorCapability color;
  String status;
  bool acceptingJobs;
  int scanProtocols;
  int state;
  String stateMessage;
  String mediaDefault;
  List<String> mediaSizes;
  List<String> mediaTypes;
  List<String> mediaTrays;
  List<String> colorModes;
  List<String> sides;
  List<int> resolutions;
  List<int> printQualities;
  int maxCopies;
  bool borderless;
  bool canPrintPdf;
  bool canPrintPclm;
  bool canPrintPwg;
  bool canPrintUrf;
  bool canPrintPcl5;
  bool canPrintPcl6;
  bool canPrintPs;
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

  static bool _sameList<T>(List<T> a, List<T> b) {
    if (a.length != b.length) return false;
    for (var i = 0; i < a.length; i++) {
      if (a[i] != b[i]) return false;
    }
    return true;
  }

  /// 把一次实时 IPP 探测的能力合进当前档案。
  /// 设备没报的字段（空列表、未知枚举）不覆盖旧值，返回是否有需要落盘的改动。
  bool applyLiveIpp(PrinterProfile live) {
    var changed = false;

    if (live.rawName.isNotEmpty && live.rawName != rawName) {
      rawName = live.rawName;
      changed = true;
    }
    if (live.model.isNotEmpty && live.model != model) {
      model = live.model;
      changed = true;
    }
    if (live.uuid.isNotEmpty && live.uuid != uuid) {
      uuid = live.uuid;
      changed = true;
    }
    if (live.formatMask != 0 &&
        (formatMask != live.formatMask || !_sameList(formats, live.formats))) {
      formats = List<String>.of(live.formats);
      formatMask = live.formatMask;
      changed = true;
    }
    final m = formatMask;
    final fPdf = (m & (1 << 3)) != 0;
    final fPclm = (m & (1 << 2)) != 0;
    final fPwg = (m & (1 << 1)) != 0;
    final fUrf = (m & (1 << 0)) != 0;
    final fPcl5 = (m & (1 << 5)) != 0;
    final fPcl6 = (m & (1 << 4)) != 0;
    final fPs = (m & (1 << 7)) != 0;
    if (canPrintPdf != fPdf) {
      canPrintPdf = fPdf;
      changed = true;
    }
    if (canPrintPclm != fPclm) {
      canPrintPclm = fPclm;
      changed = true;
    }
    if (canPrintPwg != fPwg) {
      canPrintPwg = fPwg;
      changed = true;
    }
    if (canPrintUrf != fUrf) {
      canPrintUrf = fUrf;
      changed = true;
    }
    if (canPrintPcl5 != fPcl5) {
      canPrintPcl5 = fPcl5;
      changed = true;
    }
    if (canPrintPcl6 != fPcl6) {
      canPrintPcl6 = fPcl6;
      changed = true;
    }
    if (canPrintPs != fPs) {
      canPrintPs = fPs;
      changed = true;
    }

    if (live.ippPath.isNotEmpty && live.ippPath != ippPath) {
      ippPath = live.ippPath;
      changed = true;
    }
    if (live.failReason != failReason) {
      failReason = live.failReason;
      changed = true;
    }
    if (live.mdnsPdl.isNotEmpty && live.mdnsPdl != mdnsPdl) {
      mdnsPdl = live.mdnsPdl;
      changed = true;
    }
    if (live.duplex != DuplexCapability.unknown && live.duplex != duplex) {
      duplex = live.duplex;
      changed = true;
    }
    if (live.color != ColorCapability.unknown && live.color != color) {
      color = live.color;
      changed = true;
    }
    if (live.scanProtocols != 0 && live.scanProtocols != scanProtocols) {
      scanProtocols = live.scanProtocols;
      changed = true;
    }

    // 瞬时状态不进落盘，但首页的在线/状态显示要跟着刷新。
    // IPP 探测不带状态属性时这些字段是 0/空串，不能拿来覆盖旧状态。
    final hasState = live.state != 0 ||
        live.stateMessage.isNotEmpty ||
        (live.status.isNotEmpty && live.status != 'none');
    if (hasState) {
      if (live.state != 0) state = live.state;
      stateMessage = live.stateMessage;
      status = live.status;
      acceptingJobs = live.acceptingJobs;
    }

    if (live.mediaDefault.isNotEmpty && live.mediaDefault != mediaDefault) {
      mediaDefault = live.mediaDefault;
      changed = true;
    }
    if (live.mediaSizes.isNotEmpty && !_sameList(mediaSizes, live.mediaSizes)) {
      mediaSizes = List<String>.of(live.mediaSizes);
      changed = true;
    }
    if (live.mediaTypes.isNotEmpty && !_sameList(mediaTypes, live.mediaTypes)) {
      mediaTypes = List<String>.of(live.mediaTypes);
      changed = true;
    }
    if (live.mediaTrays.isNotEmpty && !_sameList(mediaTrays, live.mediaTrays)) {
      mediaTrays = List<String>.of(live.mediaTrays);
      changed = true;
    }
    if (live.colorModes.isNotEmpty && !_sameList(colorModes, live.colorModes)) {
      colorModes = List<String>.of(live.colorModes);
      changed = true;
    }
    if (live.sides.isNotEmpty && !_sameList(sides, live.sides)) {
      sides = List<String>.of(live.sides);
      changed = true;
    }
    if (live.resolutions.isNotEmpty && !_sameList(resolutions, live.resolutions)) {
      resolutions = List<int>.of(live.resolutions);
      changed = true;
    }
    if (live.printQualities.isNotEmpty &&
        !_sameList(printQualities, live.printQualities)) {
      printQualities = List<int>.of(live.printQualities);
      changed = true;
    }
    if (live.maxCopies > 0 && live.maxCopies != maxCopies) {
      maxCopies = live.maxCopies;
      changed = true;
    }
    if (live.borderless && !borderless) {
      borderless = true;
      changed = true;
    }
    return changed;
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
