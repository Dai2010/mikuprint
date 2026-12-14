import 'dart:convert';
import 'dart:ffi';
import 'dart:typed_data';
import 'dart:io';
import 'dart:isolate';

import 'package:ffi/ffi.dart';

import '../models/printer_device.dart';
import '../models/scanner_caps.dart';

/// core/include/mikuprint.h 的 Dart 侧镜像。
///
/// sizeOf 必须与 C 结构体一致，改 C 头就同步改这里。
/// 当前按 64 位对齐估算，落 Android/Linux 前用 kp_sizeof_* 校验一次。
base class _DiscoveredDevice extends Struct {
  @Array(46)
  external Array<Uint8> ip;
  @Array(128)
  external Array<Uint8> name;
  @Array(64)
  external Array<Uint8> uuid;
  @Uint8()
  external int openPorts;
  @Array(256)
  external Array<Uint8> mdnsPdl;
  @Array(128)
  external Array<Uint8> mdnsTy;
  @Uint8()
  external int isCups;
  @Uint8()
  external int scanProtocols;
}

base class _DeviceProfile extends Struct {
  @Array(46)
  external Array<Uint8> ip;
  @Array(128)
  external Array<Uint8> name;
  @Array(64)
  external Array<Uint8> uuid;
  @Array(128)
  external Array<Uint8> model;
  @Uint8()
  external int openPorts;
  @Uint8()
  external int usableProtocols;
  @Uint8()
  external int preferredProtocol;
  @Uint32()
  external int supportedFormats;
  @Int32()
  external int duplex;
  @Int32()
  external int color;
  @Array(192)
  external Array<Uint8> status;
  @Uint8()
  external int acceptingJobs;
  @Uint8()
  external int colorDeclared;
  @Uint8()
  external int scanProtocols;
  @Int32()
  external int state;
  @Array(128)
  external Array<Uint8> stateMessage;
}

typedef _ScanNative = Int32 Function(
    Pointer<Utf8>, Int32, Pointer<_DiscoveredDevice>, Int32, Pointer<Void>, Pointer<Void>);
typedef _ScanDart = int Function(
    Pointer<Utf8>, int, Pointer<_DiscoveredDevice>, int, Pointer<Void>, Pointer<Void>);

typedef _ProbeNative = Int32 Function(Pointer<_DiscoveredDevice>, Int32, Pointer<_DeviceProfile>);
typedef _ProbeDart = int Function(Pointer<_DiscoveredDevice>, int, Pointer<_DeviceProfile>);

typedef _IppNative = Int32 Function(Pointer<Utf8>, Int32, Pointer<_DeviceProfile>);
typedef _IppDart = int Function(Pointer<Utf8>, int, Pointer<_DeviceProfile>);

typedef _RawNative = Int32 Function(Pointer<Utf8>, Pointer<Utf8>, Int32,
    Pointer<Utf8>, Int32, Pointer<Uint32>, Pointer<Int32>, Pointer<Utf8>, Int32);
typedef _RawDart = int Function(Pointer<Utf8>, Pointer<Utf8>, int,
    Pointer<Utf8>, int, Pointer<Uint32>, Pointer<Int32>, Pointer<Utf8>, int);

typedef RawProbeResult = ({int rc, String model, int formats, int state, String stateMessage});

typedef _PrintNative = Int32 Function(Pointer<Utf8>, Uint8, Uint32, Pointer<Uint8>,
    Int32, Int32, Int32, Int32, Int32, Int32, Pointer<Utf8>, Int32);
typedef _PrintDart = int Function(Pointer<Utf8>, int, int, Pointer<Uint8>,
    int, int, int, int, int, int, Pointer<Utf8>, int);

typedef _DocNative = Int32 Function(Pointer<Utf8>, Pointer<Utf8>, Pointer<Uint8>,
    IntPtr, Int32, Int32, Pointer<Utf8>, Int32);
typedef _DocDart = int Function(Pointer<Utf8>, Pointer<Utf8>, Pointer<Uint8>,
    int, int, int, Pointer<Utf8>, int);

base class _ScannerCaps extends Struct {
  @Uint8()
  external int hasPlaten;
  @Uint8()
  external int hasAdfSimplex;
  @Uint8()
  external int hasAdfDuplex;
  @Uint8()
  external int hasRgb;
  @Uint8()
  external int hasGray;
  @Uint8()
  external int hasBw;
  @Int32()
  external int maxWidth;
  @Int32()
  external int maxHeight;
  @Uint8()
  external int resolutionCount;
  @Array(8)
  external Array<Uint16> resolutions;
}

typedef _CapsNative = Int32 Function(Pointer<Utf8>, Int32, Pointer<_ScannerCaps>);
typedef _CapsDart = int Function(Pointer<Utf8>, int, Pointer<_ScannerCaps>);

typedef _BeginNative = Int32 Function(Pointer<Utf8>, Uint8, Uint8, Int32, Int32,
    Int32, Pointer<Utf8>, Int32, Pointer<Utf8>, Int32);
typedef _BeginDart = int Function(Pointer<Utf8>, int, int, int, int,
    int, Pointer<Utf8>, int, Pointer<Utf8>, int);

typedef _NextNative = Int32 Function(Pointer<Utf8>, Pointer<Utf8>, Pointer<Utf8>,
    Int32, Pointer<Utf8>, Int32, Pointer<Utf8>, Int32);
typedef _NextDart = int Function(Pointer<Utf8>, Pointer<Utf8>, Pointer<Utf8>,
    int, Pointer<Utf8>, int, Pointer<Utf8>, int);

typedef _SubnetNative = Int32 Function(Pointer<Utf8>, Int32);
typedef _SubnetDart = int Function(Pointer<Utf8>, int);

typedef _LogOnNative = Int32 Function(Pointer<Utf8>);
typedef _LogOnDart = int Function(Pointer<Utf8>);
typedef _LogOffNative = Void Function();
typedef _LogOffDart = void Function();

typedef ScanBeginResult = ({String job, String error});
typedef ScanPageResult = ({int rc, String path, String error});

class MikuPrintCore {
  final DynamicLibrary _lib;
  late final _ScanDart _scan;
  late final _ProbeDart _probe;
  late final _IppDart _probeIpp;
  late final _RawDart _probeRaw;
  late final _PrintDart _print;
  late final _DocDart _printDoc;
  late final _CapsDart _caps;
  late final _BeginDart _scanBegin;
  late final _NextDart _scanNext;
  late final _SubnetDart _subnet;
  late final _LogOnDart _logOn;
  late final _LogOffDart _logOff;

  MikuPrintCore._(this._lib) {
    _scan = _lib.lookupFunction<_ScanNative, _ScanDart>('kp_scan_lan');
    _probe = _lib.lookupFunction<_ProbeNative, _ProbeDart>('kp_probe_device');
    _probeIpp = _lib.lookupFunction<_IppNative, _IppDart>('kp_probe_ipp');
    _probeRaw = _lib.lookupFunction<_RawNative, _RawDart>('kp_probe_raw');
    _print = _lib.lookupFunction<_PrintNative, _PrintDart>('kp_print_rgba');
    _printDoc = _lib.lookupFunction<_DocNative, _DocDart>('kp_print_document');
    _caps = _lib.lookupFunction<_CapsNative, _CapsDart>('kp_scanner_capabilities');
    _scanBegin = _lib.lookupFunction<_BeginNative, _BeginDart>('kp_scan_begin');
    _scanNext = _lib.lookupFunction<_NextNative, _NextDart>('kp_scan_next');
    _subnet = _lib.lookupFunction<_SubnetNative, _SubnetDart>('kp_local_subnet');
    _logOn = _lib.lookupFunction<_LogOnNative, _LogOnDart>('kp_log_enable');
    _logOff = _lib.lookupFunction<_LogOffNative, _LogOffDart>('kp_log_disable');
  }

  /// 先按平台找随包 .so，再退回系统路径。
  /// 找到一次就记住，别在每次打印前重复 open。
  static MikuPrintCore? tryLoad() {
    if (_looked) return _cached;
    _looked = true;
    for (final name in _candidates()) {
      try {
        return _cached = MikuPrintCore._(DynamicLibrary.open(name));
      } catch (_) {
        continue;
      }
    }
    return null;
  }

  static MikuPrintCore? _cached;
  static bool _looked = false;

  static Iterable<String> _candidates() sync* {
    final env = Platform.environment['MIKUPRINT_LIB'];
    if (env != null && env.isNotEmpty) yield env;
    final exeDir = File(Platform.resolvedExecutable).parent.path;
    yield '$exeDir/libmikuprint.so';
    yield '${Directory.current.path}/build/libmikuprint.so';
    yield 'libmikuprint.so';
    yield 'mikuprint';
  }

  /// 同步扫描。FFI 会阻塞当前 isolate，界面层请用 [scanInBackground]。
  List<DiscoveredDevice> scanLanSync({String? subnet, int timeoutMs = 900}) {
    const max = 128;
    final arr = calloc<_DiscoveredDevice>(max);
    final net = subnet == null ? nullptr : subnet.toNativeUtf8();
    try {
      final n = _scan(net, timeoutMs, arr, max, nullptr, nullptr);
      if (n <= 0) return const [];
      return List.generate(n, (i) {
        final d = arr[i];
        return DiscoveredDevice(
          ip: _str(d.ip, 46),
          rawName: _str(d.name, 128),
          uuid: _str(d.uuid, 64),
          openPorts: d.openPorts,
          mdnsPdl: _str(d.mdnsPdl, 256),
          mdnsTy: _str(d.mdnsTy, 128),
          isCups: d.isCups != 0,
          scanProtocols: d.scanProtocols,
        );
      });
    } finally {
      if (net != nullptr) calloc.free(net);
      calloc.free(arr);
    }
  }

  /// 放到独立 isolate 跑，界面不卡、超时才有意义。
  static Future<List<DiscoveredDevice>> scanInBackground({
    String? subnet,
    int timeoutMs = 900,
  }) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      // 以前这里静默返回空列表，界面只会说「未发现打印机」，
      // 把 native 加载失败伪装成网络问题。直接抛出去。
      if (core == null) {
        throw StateError('libmikuprint.so 加载失败');
      }
      return core.scanLanSync(subnet: subnet, timeoutMs: timeoutMs);
    });
  }

  /// 本机网段，拿不到时空串。
  static Future<String> subnetInBackground() {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      return core?.localSubnet() ?? '';
    });
  }

  PrinterProfile? probeSync(DiscoveredDevice dev, {int timeoutMs = 4000}) {
    final d = calloc<_DiscoveredDevice>();
    final p = calloc<_DeviceProfile>();
    try {
      _writeStr(d.ref.ip, 46, dev.ip);
      _writeStr(d.ref.name, 128, dev.rawName);
      _writeStr(d.ref.uuid, 64, dev.uuid);
      _writeStr(d.ref.mdnsPdl, 256, dev.mdnsPdl);
      d.ref.openPorts = dev.openPorts;
      d.ref.scanProtocols = dev.scanProtocols;

      final rc = _probe(d, timeoutMs, p);
      if (rc != 0) return null;
      final r = p.ref;

      return PrinterProfile(
        ip: _str(r.ip, 46),
        rawName: _str(r.name, 128),
        model: _str(r.model, 128),
        uuid: _str(r.uuid, 64),
        openPorts: r.openPorts,
        usableProtocols: r.usableProtocols,
        preferredProtocol: r.preferredProtocol,
        formats: _decodeFormats(r.supportedFormats),
        duplex: DuplexCapability.values[r.duplex.clamp(0, 2)],
        color: ColorCapability.values[r.color.clamp(0, 2)],
        status: _str(r.status, 192),
        acceptingJobs: r.acceptingJobs != 0,
        scanProtocols: r.scanProtocols,
        state: r.state,
        stateMessage: _str(r.stateMessage, 128),
      );
    } finally {
      calloc.free(d);
      calloc.free(p);
    }
  }

  static Future<PrinterProfile?> probeInBackground(
    DiscoveredDevice dev, {
    int timeoutMs = 4000,
  }) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      if (core == null) return null;
      return core.probeSync(dev, timeoutMs: timeoutMs);
    });
  }

  /// 单独跑 IPP（631）探测，供界面逐条显示步骤。
  PrinterProfile? ippProbeSync(String ip, {int timeoutMs = 4000}) {
    final p = calloc<_DeviceProfile>();
    final ipn = ip.toNativeUtf8();
    try {
      if (_probeIpp(ipn, timeoutMs, p) != 0) return null;
      final r = p.ref;
      final name = _str(r.ip, 46).isEmpty ? ip : ip;
      return PrinterProfile(
        ip: name,
        rawName: _str(r.name, 128),
        model: _str(r.model, 128),
        uuid: _str(r.uuid, 64),
        openPorts: PortMask.ipp631,
        usableProtocols: PortMask.ipp631,
        preferredProtocol: PortMask.ipp631,
        formats: _decodeFormats(r.supportedFormats),
        duplex: DuplexCapability.values[r.duplex.clamp(0, 2)],
        color: ColorCapability.values[r.color.clamp(0, 2)],
        status: _str(r.status, 192),
        acceptingJobs: r.acceptingJobs != 0,
        scanProtocols: r.scanProtocols,
        state: r.state,
        stateMessage: _str(r.stateMessage, 128),
      );
    } finally {
      calloc.free(p);
      calloc.free(ipn);
    }
  }

  /// 单独跑 9100 探测，返回型号与推断格式。
  RawProbeResult rawProbeSync(String ip, {String mdnsPdl = '', int timeoutMs = 2500}) {
    final model = calloc<Uint8>(160);
    final msg = calloc<Uint8>(128);
    final state = calloc<Int32>();
    final pdl = mdnsPdl.toNativeUtf8();
    final ipn = ip.toNativeUtf8();
    final fmt = calloc<Uint32>();
    try {
      final rc = _probeRaw(
          ipn, pdl, timeoutMs, model.cast<Utf8>(), 160, fmt, state, msg.cast<Utf8>(), 128);
      String read(Pointer<Uint8> p, int max) {
        final out = <int>[];
        for (var i = 0; i < max - 1; i++) {
          final c = p[i];
          if (c == 0) break;
          out.add(c);
        }
        return utf8.decode(out, allowMalformed: true);
      }
      return (
        rc: rc,
        model: read(model, 160),
        formats: fmt.value,
        state: state.value,
        stateMessage: read(msg, 128),
      );
    } finally {
      calloc.free(model);
      calloc.free(msg);
      calloc.free(state);
      calloc.free(pdl);
      calloc.free(ipn);
      calloc.free(fmt);
    }
  }

  static Future<PrinterProfile?> ippInBackground(String ip, {int timeoutMs = 4000}) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      return core?.ippProbeSync(ip, timeoutMs: timeoutMs);
    });
  }

  static Future<RawProbeResult> rawInBackground(
    String ip, {
    String mdnsPdl = '',
    int timeoutMs = 2500,
  }) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      if (core == null) return (rc: -1, model: '', formats: 0, state: 0, stateMessage: '');
      return core.rawProbeSync(ip, mdnsPdl: mdnsPdl, timeoutMs: timeoutMs);
    });
  }

  /// 送一页 RGBA 位图。返回 null 表示成功，否则是错误文案。
  String? printRgbaSync({
    required String ip,
    required int protocol,
    required int formats,
    required Uint8List rgba,
    required int width,
    required int height,
    int dpi = 600,
    int copies = 1,
    int duplex = 0,
    bool color = false,
  }) {
    final ipn = ip.toNativeUtf8();
    final buf = calloc<Uint8>(rgba.length);
    final err = calloc<Uint8>(256);
    try {
      buf.asTypedList(rgba.length).setAll(0, rgba);
      final rc = _print(ipn, protocol, formats, buf, width, height, dpi,
          copies, duplex, color ? 1 : 0, err.cast<Utf8>(), 256);
      if (rc == 0) return null;
      final bytes = <int>[];
      for (var i = 0; i < 255; i++) {
        final c = err[i];
        if (c == 0) break;
        bytes.add(c);
      }
      return bytes.isEmpty ? '发送失败' : utf8.decode(bytes, allowMalformed: true);
    } finally {
      calloc.free(ipn);
      calloc.free(buf);
      calloc.free(err);
    }
  }

  /// 同 [printRgbaSync]，但放到独立 isolate —— 一张 A4 300 dpi 的编码
  /// 要几百毫秒，留在 UI 线程会把进度条冻住。
  /// 位图在主 isolate 分配成 native 缓冲，再把地址交给 worker：跨 isolate
  /// 传字节会整份复制，一页就多出 35 MB，手机容易被系统回收。
  static Future<String?> printInBackground({
    required String ip,
    required int protocol,
    required int formats,
    required Uint8List rgba,
    required int width,
    required int height,
    int dpi = 600,
    int copies = 1,
    int duplex = 0,
    bool color = false,
  }) async {
    final buf = calloc<Uint8>(rgba.length);
    try {
      buf.asTypedList(rgba.length).setAll(0, rgba);
      final addr = buf.address;
      return await Isolate.run(() {
        final core = MikuPrintCore.tryLoad();
        if (core == null) return 'libmikuprint.so 加载失败';
        return core.printRgbaAt(
          addr,
          ip: ip,
          protocol: protocol,
          formats: formats,
          width: width,
          height: height,
          dpi: dpi,
          copies: copies,
          duplex: duplex,
          color: color,
        );
      });
    } finally {
      calloc.free(buf);
    }
  }

  /// 从调用方已分配好的 RGBA 缓冲发一页；不释放 addr。
  String? printRgbaAt(
    int addr, {
    required String ip,
    required int protocol,
    required int formats,
    required int width,
    required int height,
    int dpi = 600,
    int copies = 1,
    int duplex = 0,
    bool color = false,
  }) {
    final ipn = ip.toNativeUtf8();
    final err = calloc<Uint8>(256);
    try {
      final rc = _print(ipn, protocol, formats, Pointer<Uint8>.fromAddress(addr),
          width, height, dpi, copies, duplex, color ? 1 : 0, err.cast<Utf8>(), 256);
      if (rc == 0) return null;
      final msg = _strAt(err, 256);
      return msg.isEmpty ? '发送失败' : msg;
    } finally {
      calloc.free(ipn);
      calloc.free(err);
    }
  }

  /// 原始文档直通：PDF 之类设备自己会解析的格式，不做光栅化。
  /// mime 必须是设备 document-format-supported 里声明过的那一项。
  String? printDocumentSync({
    required String ip,
    required String mime,
    required Uint8List data,
    int copies = 1,
    int duplex = 0,
  }) {
    final ipn = ip.toNativeUtf8();
    final mimen = mime.toNativeUtf8();
    final buf = calloc<Uint8>(data.length);
    final err = calloc<Uint8>(256);
    try {
      buf.asTypedList(data.length).setAll(0, data);
      final rc =
          _printDoc(ipn, mimen, buf, data.length, copies, duplex, err.cast<Utf8>(), 256);
      if (rc == 0) return null;
      final msg = _strAt(err, 256);
      return msg.isEmpty ? '发送失败' : msg;
    } finally {
      calloc.free(ipn);
      calloc.free(mimen);
      calloc.free(buf);
      calloc.free(err);
    }
  }

  static Future<String?> printDocumentInBackground({
    required String ip,
    required String mime,
    required Uint8List data,
    int copies = 1,
    int duplex = 0,
  }) async {
    final buf = calloc<Uint8>(data.length);
    try {
      buf.asTypedList(data.length).setAll(0, data);
      final addr = buf.address;
      return await Isolate.run(() {
        final core = MikuPrintCore.tryLoad();
        if (core == null) return 'libmikuprint.so 加载失败';
        return core.printDocumentAt(
          addr,
          data.length,
          ip: ip,
          mime: mime,
          copies: copies,
          duplex: duplex,
        );
      });
    } finally {
      calloc.free(buf);
    }
  }

  /// 从调用方已分配好的文档缓冲发一次；不释放 addr。
  String? printDocumentAt(
    int addr,
    int len, {
    required String ip,
    required String mime,
    int copies = 1,
    int duplex = 0,
  }) {
    final ipn = ip.toNativeUtf8();
    final mimen = mime.toNativeUtf8();
    final err = calloc<Uint8>(256);
    try {
      final rc = _printDoc(ipn, mimen, Pointer<Uint8>.fromAddress(addr), len,
          copies, duplex, err.cast<Utf8>(), 256);
      if (rc == 0) return null;
      final msg = _strAt(err, 256);
      return msg.isEmpty ? '发送失败' : msg;
    } finally {
      calloc.free(ipn);
      calloc.free(mimen);
      calloc.free(err);
    }
  }

  /// 打开原生侧的报文日志：HTTP / 9100 的请求与回复都会追加进 path。
  /// 传 null 关闭。原生没加载时静默跳过。
  static void setNativeLog(String? path) {
    final core = tryLoad();
    if (core == null) return;
    if (path == null || path.isEmpty) {
      core._logOff();
      return;
    }
    final p = path.toNativeUtf8();
    try {
      core._logOn(p);
    } finally {
      calloc.free(p);
    }
  }

  /// 本机所在网段（a.b.c.0/24），取不到时返回空串。
  String localSubnet() {
    final buf = calloc<Uint8>(64);
    try {
      if (_subnet(buf.cast<Utf8>(), 64) != 0) return '';
      return _strAt(buf, 64);
    } finally {
      calloc.free(buf);
    }
  }

  /// eSCL 扫描能力。null 表示这台设备不给读（或不是 eSCL）。
  ScannerCaps? scannerCapsSync(String ip, {int timeoutMs = 4000}) {
    final c = calloc<_ScannerCaps>();
    final ipn = ip.toNativeUtf8();
    try {
      if (_caps(ipn, timeoutMs, c) != 0) return null;
      final r = c.ref;
      final res = <int>[];
      for (var i = 0; i < r.resolutionCount && i < 8; i++) {
        res.add(r.resolutions[i]);
      }
      return ScannerCaps(
        hasPlaten: r.hasPlaten != 0,
        hasAdfSimplex: r.hasAdfSimplex != 0,
        hasAdfDuplex: r.hasAdfDuplex != 0,
        hasRgb: r.hasRgb != 0,
        hasGray: r.hasGray != 0,
        hasBw: r.hasBw != 0,
        maxWidth: r.maxWidth,
        maxHeight: r.maxHeight,
        resolutions: res.isEmpty ? const [150, 300] : res,
      );
    } finally {
      calloc.free(ipn);
      calloc.free(c);
    }
  }

  static Future<ScannerCaps?> scannerCapsInBackground(String ip) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      return core?.scannerCapsSync(ip);
    });
  }

  /// 建立扫描作业。成功时 job 为作业路径。
  ScanBeginResult scanBeginSync({
    required String ip,
    required int source,
    required int color,
    required int dpi,
    required int width,
    required int height,
  }) {
    final ipn = ip.toNativeUtf8();
    final job = calloc<Uint8>(256);
    final err = calloc<Uint8>(192);
    try {
      final rc = _scanBegin(ipn, source, color, dpi, width, height,
          job.cast<Utf8>(), 256, err.cast<Utf8>(), 192);
      if (rc == 0) {
        return (job: _strAt(job, 256), error: '');
      }
      final msg = _strAt(err, 192);
      return (job: '', error: msg.isEmpty ? '开始扫描失败' : msg);
    } finally {
      calloc.free(ipn);
      calloc.free(job);
      calloc.free(err);
    }
  }

  static Future<ScanBeginResult> scanBeginInBackground({
    required String ip,
    required int source,
    required int color,
    required int dpi,
    required int width,
    required int height,
  }) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      if (core == null) {
        return (job: '', error: 'libmikuprint.so 加载失败');
      }
      return core.scanBeginSync(
        ip: ip,
        source: source,
        color: color,
        dpi: dpi,
        width: width,
        height: height,
      );
    });
  }

  /// 取下一页，写进 dir/page-NN.ext。rc: 1 有页 / 0 结束 / -1 出错。
  ScanPageResult scanNextSync({
    required String ip,
    required String jobPath,
    required String dir,
    required int index,
  }) {
    final ipn = ip.toNativeUtf8();
    final jobn = jobPath.toNativeUtf8();
    final dirn = dir.toNativeUtf8();
    final saved = calloc<Uint8>(512);
    final err = calloc<Uint8>(192);
    try {
      final rc = _scanNext(ipn, jobn, dirn, index,
          saved.cast<Utf8>(), 512, err.cast<Utf8>(), 192);
      final msg = _strAt(err, 192);
      return (
        rc: rc,
        path: rc > 0 ? _strAt(saved, 512) : '',
        error: rc < 0 ? (msg.isEmpty ? '扫描失败' : msg) : '',
      );
    } finally {
      calloc.free(ipn);
      calloc.free(jobn);
      calloc.free(dirn);
      calloc.free(saved);
      calloc.free(err);
    }
  }

  static Future<ScanPageResult> scanNextInBackground({
    required String ip,
    required String jobPath,
    required String dir,
    required int index,
  }) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      if (core == null) {
        return (rc: -1, path: '', error: 'libmikuprint.so 加载失败');
      }
      return core.scanNextSync(ip: ip, jobPath: jobPath, dir: dir, index: index);
    });
  }

  static String _strAt(Pointer<Uint8> p, int max) {
    final chars = <int>[];
    for (var i = 0; i < max - 1; i++) {
      final c = p[i];
      if (c == 0) break;
      chars.add(c);
    }
    // C 侧是 UTF-8，按单字节转码会把中文变成乱码。
    return utf8.decode(chars, allowMalformed: true);
  }

  static String _str(Array<Uint8> a, int max) {
    final bytes = <int>[];
    for (var i = 0; i < max; i++) {
      final c = a[i];
      if (c == 0) break;
      bytes.add(c);
    }
    return utf8.decode(bytes, allowMalformed: true);
  }

  static void _writeStr(Array<Uint8> a, int max, String s) {
    final bytes = utf8.encode(s);
    for (var i = 0; i < max - 1 && i < bytes.length; i++) {
      a[i] = bytes[i] & 0xFF;
    }
    a[bytes.length < max ? bytes.length : max - 1] = 0;
  }

  static List<String> _decodeFormats(int mask) {
    const names = ['URF', 'PWG', 'PCLm', 'PDF', 'PCL6', 'PCL5', 'HBP'];
    final out = <String>[];
    for (var i = 0; i < names.length; i++) {
      if ((mask & (1 << i)) != 0) out.add(names[i]);
    }
    return out;
  }
}
