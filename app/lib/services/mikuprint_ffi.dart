import 'dart:async';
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
  @Array(128)
  external Array<Uint8> mdnsRp;
  @Array(128)
  external Array<Uint8> mdnsNote;
  @Array(128)
  external Array<Uint8> mdnsProduct;
  @Array(128)
  external Array<Uint8> mdnsAdminurl;
  @Array(128)
  external Array<Uint8> lpdQueue;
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
  @Array(64)
  external Array<Uint8> mediaDefault;
  @Array(320)
  external Array<Uint8> mediaSizes;
  @Array(320)
  external Array<Uint8> mediaTypes;
  @Array(320)
  external Array<Uint8> mediaTrays;
  @Array(144)
  external Array<Uint8> colorModes;
  @Array(144)
  external Array<Uint8> sides;
  @Array(10)
  external Array<Int32> resolutions;
  @Array(4)
  external Array<Int32> printQualities;
  @Int32()
  external int maxCopies;
  @Uint8()
  external int mediaSizeCount;
  @Uint8()
  external int mediaTypeCount;
  @Uint8()
  external int mediaTrayCount;
  @Uint8()
  external int colorModeCount;
  @Uint8()
  external int sidesCount;
  @Uint8()
  external int resolutionCount;
  @Uint8()
  external int printQualityCount;
  @Uint8()
  external int borderless;
  @Uint8()
  external int canPrintPdf;
  @Uint8()
  external int canPrintPclm;
  @Uint8()
  external int canPrintPwg;
  @Uint8()
  external int canPrintUrf;
  @Uint8()
  external int canPrintPcl5;
  @Uint8()
  external int canPrintPcl6;
  @Uint8()
  external int canPrintPs;
  @Array(128)
  external Array<Uint8> ippPath;
  @Array(256)
  external Array<Uint8> mdnsPdl;
  @Array(192)
  external Array<Uint8> failReason;
  @Uint8()
  external int formatSource;
  @Uint8()
  external int colorSource;
  @Uint8()
  external int duplexSource;
  @Uint8()
  external int mediaSource;
  @Uint8()
  external int stateSource;
  @Uint8()
  external int rpSource;
  @Uint8()
  external int ippVersionMajor;
  @Uint8()
  external int ippVersionMinor;
  @Array(128)
  external Array<Uint8> lpdQueue;
}

typedef _ScanNative = Int32 Function(
    Pointer<Utf8>, Int32, Pointer<_DiscoveredDevice>, Int32, Pointer<Void>, Pointer<Void>);
typedef _ScanDart = int Function(
    Pointer<Utf8>, int, Pointer<_DiscoveredDevice>, int, Pointer<Void>, Pointer<Void>);

typedef _FoundNative = Void Function(Pointer<_DiscoveredDevice>, Pointer<Void>);
typedef _ScanExNative = Int32 Function(
    Pointer<Utf8>, Int32, Pointer<_DiscoveredDevice>, Int32,
    Pointer<NativeFunction<_FoundNative>>, Pointer<Void>, Pointer<Void>);
typedef _ScanExDart = int Function(
    Pointer<Utf8>, int, Pointer<_DiscoveredDevice>, int,
    Pointer<NativeFunction<_FoundNative>>, Pointer<Void>, Pointer<Void>);

typedef _ProbeNative = Int32 Function(Pointer<_DiscoveredDevice>, Int32, Pointer<_DeviceProfile>);
typedef _ProbeDart = int Function(Pointer<_DiscoveredDevice>, int, Pointer<_DeviceProfile>);

typedef _ProbeAddrNative = Int32 Function(Pointer<Utf8>, Int32, Pointer<_DeviceProfile>);
typedef _ProbeAddrDart = int Function(Pointer<Utf8>, int, Pointer<_DeviceProfile>);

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

typedef _PrintExNative = Int32 Function(
    Pointer<Utf8>, Uint8, Uint32, Pointer<Uint8>,
    Int32, Int32, Int32, Int32, Int32, Int32,
    Pointer<Utf8>, Int32, Int32,
    Pointer<Utf8>, IntPtr);
typedef _PrintExDart = int Function(
    Pointer<Utf8>, int, int, Pointer<Uint8>,
    int, int, int, int, int, int,
    Pointer<Utf8>, int, int,
    Pointer<Utf8>, int);

typedef _PrintPagesExNative = Int32 Function(
    Pointer<Utf8>, Uint8, Uint32, Pointer<Pointer<Uint8>>, Int32,
    Int32, Int32, Int32, Int32, Int32, Int32,
    Pointer<Utf8>, Int32, Int32,
    Pointer<Utf8>, IntPtr);
typedef _PrintPagesExDart = int Function(
    Pointer<Utf8>, int, int, Pointer<Pointer<Uint8>>, int,
    int, int, int, int, int, int,
    Pointer<Utf8>, int, int,
    Pointer<Utf8>, int);

typedef _DocExNative = Int32 Function(
    Pointer<Utf8>, Pointer<Utf8>, Pointer<Uint8>, IntPtr,
    Int32, Int32,
    Pointer<Utf8>, Int32, Int32,
    Pointer<Utf8>, IntPtr);
typedef _DocExDart = int Function(
    Pointer<Utf8>, Pointer<Utf8>, Pointer<Uint8>, int,
    int, int,
    Pointer<Utf8>, int, int,
    Pointer<Utf8>, int);
typedef _SetenvNative = Int32 Function(Pointer<Utf8>, Pointer<Utf8>, Int32);
typedef _SetenvDart = int Function(Pointer<Utf8>, Pointer<Utf8>, int);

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

typedef _LpdRegNative = Void Function(Pointer<Utf8>, Pointer<Utf8>);
typedef _LpdRegDart = void Function(Pointer<Utf8>, Pointer<Utf8>);
typedef _MdnsLpdNative = Int32 Function(Pointer<Utf8>, Pointer<Utf8>, Int32, Int32);
typedef _MdnsLpdDart = int Function(Pointer<Utf8>, Pointer<Utf8>, int, int);

typedef DocumentResult = ({String? error, bool canFallback});
typedef ScanBeginResult = ({String job, String error});
typedef ScanPageResult = ({int rc, String path, String error});

class MikuPrintCore {
  final DynamicLibrary _lib;
  late final _ScanDart _scan;
  late final _ScanExDart _scanEx;
  late final _ProbeDart _probe;
  late final _ProbeDart _refresh;
  late final _ProbeAddrDart _probeAddress;
  late final _IppDart _probeIpp;
  late final _RawDart _probeRaw;
  late final _PrintDart _print;
  late final _PrintExDart _printEx;
  late final _PrintPagesExDart _printPagesEx;
  late final _DocDart _printDoc;
  late final _DocExDart _printDocEx;
  late final _CapsDart _caps;
  late final _BeginDart _scanBegin;
  late final _NextDart _scanNext;
  late final _SubnetDart _subnet;
  late final _LogOnDart _logOn;
  late final _LogOffDart _logOff;
  late final _LpdRegDart _lpdReg;
  late final _MdnsLpdDart _mdnsLpd;

  MikuPrintCore._(this._lib) {
    _scan = _lib.lookupFunction<_ScanNative, _ScanDart>('kp_scan_lan');
    _scanEx = _lib.lookupFunction<_ScanExNative, _ScanExDart>('kp_scan_lan_ex');
    _probe = _lib.lookupFunction<_ProbeNative, _ProbeDart>('kp_probe_device');
    _refresh = _lib.lookupFunction<_ProbeNative, _ProbeDart>('kp_refresh_device');
    _probeAddress = _lib.lookupFunction<_ProbeAddrNative, _ProbeAddrDart>('kp_probe_address');
    _probeIpp = _lib.lookupFunction<_IppNative, _IppDart>('kp_probe_ipp');
    _probeRaw = _lib.lookupFunction<_RawNative, _RawDart>('kp_probe_raw');
    _print = _lib.lookupFunction<_PrintNative, _PrintDart>('kp_print_rgba');
    _printEx = _lib.lookupFunction<_PrintExNative, _PrintExDart>('kp_print_rgba_ex');
    _printPagesEx = _lib.lookupFunction<_PrintPagesExNative, _PrintPagesExDart>('kp_print_pages_ex');
    _printDoc = _lib.lookupFunction<_DocNative, _DocDart>('kp_print_document');
    _printDocEx = _lib.lookupFunction<_DocExNative, _DocExDart>('kp_print_document_ex');
    _caps = _lib.lookupFunction<_CapsNative, _CapsDart>('kp_scanner_capabilities');
    _scanBegin = _lib.lookupFunction<_BeginNative, _BeginDart>('kp_scan_begin');
    _scanNext = _lib.lookupFunction<_NextNative, _NextDart>('kp_scan_next');
    _subnet = _lib.lookupFunction<_SubnetNative, _SubnetDart>('kp_local_subnet');
    _logOn = _lib.lookupFunction<_LogOnNative, _LogOnDart>('kp_log_enable');
    _logOff = _lib.lookupFunction<_LogOffNative, _LogOffDart>('kp_log_disable');
    _lpdReg = _lib.lookupFunction<_LpdRegNative, _LpdRegDart>('kp_lpd_register');
    _mdnsLpd = _lib.lookupFunction<_MdnsLpdNative, _MdnsLpdDart>('kp_mdns_lpd_queue');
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
      return List.generate(n, (i) => _deviceFromNative(arr[i]));
    } finally {
      if (net != nullptr) calloc.free(net);
      calloc.free(arr);
    }
  }

  /// 放到独立 isolate 跑，界面不卡、超时才有意义。
  /// [onFound] 会在扫描过程中逐台回调，主 isolate 可增量刷新列表。
  static Future<List<DiscoveredDevice>> scanInBackground({
    String? subnet,
    int timeoutMs = 900,
    void Function(DiscoveredDevice)? onFound,
  }) async {
    final port = ReceivePort();
    final done = Completer<List<DiscoveredDevice>>();
    late StreamSubscription sub;
    sub = port.listen((msg) {
      if (msg is! Map)
        return;
      final type = msg['type'];
      if (type == 'found' && onFound != null) {
        final data = Map<Object?, Object?>.from(msg['data'] as Map);
        onFound(_deviceFromMap(data));
      } else if (type == 'done') {
        final items = (msg['items'] as List)
            .map((e) => _deviceFromMap(Map<Object?, Object?>.from(e as Map)))
            .toList();
        if (!done.isCompleted) done.complete(items);
      } else if (type == 'error') {
        if (!done.isCompleted) {
          done.completeError(StateError('${msg['message']}'));
        }
      }
    });
    final isolate = await Isolate.spawn(
      _scanWorkerEntry,
      <Object?>[port.sendPort, subnet, timeoutMs, onFound != null],
    );
    try {
      return await done.future;
    } finally {
      await sub.cancel();
      port.close();
      isolate.kill(priority: Isolate.immediate);
    }
  }

  static DiscoveredDevice _deviceFromNative(_DiscoveredDevice d) {
    return DiscoveredDevice(
      ip: _str(d.ip, 46),
      rawName: _str(d.name, 128),
      uuid: _str(d.uuid, 64),
      openPorts: d.openPorts,
      mdnsPdl: _str(d.mdnsPdl, 256),
      mdnsTy: _str(d.mdnsTy, 128),
      isCups: d.isCups != 0,
      scanProtocols: d.scanProtocols,
      mdnsRp: _str(d.mdnsRp, 128),
      mdnsNote: _str(d.mdnsNote, 128),
      mdnsProduct: _str(d.mdnsProduct, 128),
      mdnsAdminurl: _str(d.mdnsAdminurl, 128),
      lpdQueue: _str(d.lpdQueue, 128),
    );
  }

  static PrinterProfile _profileFromNative(
    _DeviceProfile r, {
    String? ipOverride,
    int? openPortsOverride,
    int? usableProtocolsOverride,
    int? preferredProtocolOverride,
  }) {
    List<String> slice(Array<Uint8> a, int count, int width, int max) {
      final out = <String>[];
      final n = count < max ? count : max;
      for (var i = 0; i < n; i++) {
        final s = _strSlice(a, i * width, width);
        if (s.isNotEmpty) out.add(s);
      }
      return out;
    }

    final mask = r.supportedFormats;

    final res = <int>[];
    for (var i = 0; i < r.resolutionCount && i < 10; i++) {
      res.add(r.resolutions[i]);
    }
    final qualities = <int>[];
    for (var i = 0; i < r.printQualityCount && i < 4; i++) {
      qualities.add(r.printQualities[i]);
    }

    return PrinterProfile(
      ip: ipOverride ?? _str(r.ip, 46),
      rawName: _str(r.name, 128),
      model: _str(r.model, 128),
      uuid: _str(r.uuid, 64),
      openPorts: openPortsOverride ?? r.openPorts,
      usableProtocols: usableProtocolsOverride ?? r.usableProtocols,
      preferredProtocol: preferredProtocolOverride ?? r.preferredProtocol,
      formats: _decodeFormats(mask),
      formatMask: mask,
      ippPath: _str(r.ippPath, 128),
      failReason: _str(r.failReason, 192),
      mdnsPdl: _str(r.mdnsPdl, 256),
      lpdQueue: _str(r.lpdQueue, 128),
      duplex: DuplexCapability.values[r.duplex.clamp(0, 2)],
      color: ColorCapability.values[r.color.clamp(0, 2)],
      status: _str(r.status, 192),
      acceptingJobs: r.acceptingJobs != 0,
      scanProtocols: r.scanProtocols,
      state: r.state,
      stateMessage: _str(r.stateMessage, 128),
      mediaDefault: _str(r.mediaDefault, 64),
      mediaSizes: slice(r.mediaSizes, r.mediaSizeCount, 40, 8),
      mediaTypes: slice(r.mediaTypes, r.mediaTypeCount, 40, 8),
      mediaTrays: slice(r.mediaTrays, r.mediaTrayCount, 40, 8),
      colorModes: slice(r.colorModes, r.colorModeCount, 24, 6),
      sides: slice(r.sides, r.sidesCount, 24, 6),
      resolutions: res,
      printQualities: qualities,
      maxCopies: r.maxCopies,
      borderless: r.borderless != 0,
      canPrintPdf: (mask & (1 << 3)) != 0,
      canPrintPclm: (mask & (1 << 2)) != 0,
      canPrintPwg: (mask & (1 << 1)) != 0,
      canPrintUrf: (mask & (1 << 0)) != 0,
      canPrintPcl5: (mask & (1 << 5)) != 0,
      canPrintPcl6: (mask & (1 << 4)) != 0,
      canPrintPs: (mask & (1 << 7)) != 0,
    );
  }

  /// 把已知的 LPD 队列名登记到 core 的能力缓存，供打印时回退使用。
  void registerLpdQueueSync(String ip, String queue) {
    if (ip.isEmpty || queue.isEmpty) return;
    final ipn = ip.toNativeUtf8();
    final qn = queue.toNativeUtf8();
    try {
      _lpdReg(ipn, qn);
    } finally {
      calloc.free(ipn);
      calloc.free(qn);
    }
  }

  static void registerLpdQueue(String ip, String queue) {
    if (queue.isEmpty) return;
    try {
      tryLoad()?.registerLpdQueueSync(ip, queue);
    } catch (_) {}
  }

  /// 通过 mDNS `_printer._tcp` 的 rp= 找这台 IP 的 LPD 队列名。
  String lpdQueueSync(String ip, {int listenMs = 1200}) {
    final ipn = ip.toNativeUtf8();
    final q = calloc<Uint8>(128);
    try {
      final rc = _mdnsLpd(ipn, q.cast<Utf8>(), 128, listenMs);
      return rc == 0 ? _strAt(q, 128) : '';
    } finally {
      calloc.free(ipn);
      calloc.free(q);
    }
  }

  static Future<String> lpdQueueInBackground(String ip, {int listenMs = 1200}) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      if (core == null) return '';
      return core.lpdQueueSync(ip, listenMs: listenMs);
    });
  }

  /// 本机网段，拿不到时空串。
  static Future<String> subnetInBackground() {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      return core?.localSubnet() ?? '';
    });
  }

  PrinterProfile? probeSync(DiscoveredDevice dev, {int timeoutMs = 4000, bool refresh = false}) {
    final d = calloc<_DiscoveredDevice>();
    final p = calloc<_DeviceProfile>();
    try {
      _writeStr(d.ref.ip, 46, dev.ip);
      _writeStr(d.ref.name, 128, dev.rawName);
      _writeStr(d.ref.uuid, 64, dev.uuid);
      _writeStr(d.ref.mdnsPdl, 256, dev.mdnsPdl);
      _writeStr(d.ref.mdnsTy, 128, dev.mdnsTy);
      _writeStr(d.ref.mdnsRp, 128, dev.mdnsRp);
      _writeStr(d.ref.mdnsNote, 128, dev.mdnsNote);
      _writeStr(d.ref.mdnsProduct, 128, dev.mdnsProduct);
      _writeStr(d.ref.mdnsAdminurl, 128, dev.mdnsAdminurl);
      _writeStr(d.ref.lpdQueue, 128, dev.lpdQueue);
      d.ref.openPorts = dev.openPorts;
      d.ref.scanProtocols = dev.scanProtocols;

      final rc = (refresh ? _refresh : _probe)(d, timeoutMs, p);
      if (rc != 0) return null;
      return _profileFromNative(p.ref);
    } finally {
      calloc.free(d);
      calloc.free(p);
    }
  }

  /// 手动输入 IP 的统一探测（先只读查端口，再探测 IPP / Raw / 扫描）。
  PrinterProfile? probeAddressSync(String ip, {int timeoutMs = 4000}) {
    final p = calloc<_DeviceProfile>();
    final ipn = ip.toNativeUtf8();
    try {
      if (_probeAddress(ipn, timeoutMs, p) != 0) return null;
      return _profileFromNative(p.ref, ipOverride: ip);
    } finally {
      calloc.free(p);
      calloc.free(ipn);
    }
  }

  static Future<PrinterProfile?> probeAddressInBackground(
    String ip, {
    int timeoutMs = 4000,
  }) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      if (core == null) return null;
      return core.probeAddressSync(ip, timeoutMs: timeoutMs);
    });
  }

  static Future<PrinterProfile?> probeInBackground(
    DiscoveredDevice dev, {
    int timeoutMs = 4000,
    bool refresh = false,
  }) {
    return Isolate.run(() {
      final core = MikuPrintCore.tryLoad();
      if (core == null) return null;
      return core.probeSync(dev, timeoutMs: timeoutMs, refresh: refresh);
    });
  }

  /// 单独跑 IPP（631）探测，供界面逐条显示步骤。
  PrinterProfile? ippProbeSync(String ip, {int timeoutMs = 4000}) {
    final p = calloc<_DeviceProfile>();
    final ipn = ip.toNativeUtf8();
    try {
      if (_probeIpp(ipn, timeoutMs, p) != 0) return null;
      return _profileFromNative(
        p.ref,
        ipOverride: ip,
        openPortsOverride: PortMask.ipp631,
        usableProtocolsOverride: PortMask.ipp631,
        preferredProtocolOverride: PortMask.ipp631,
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
    String? media,
    int scaleMode = 0,
    bool borderless = false,
  }) {
    final buf = calloc<Uint8>(rgba.length);
    try {
      buf.asTypedList(rgba.length).setAll(0, rgba);
      return printRgbaAt(
        buf.address,
        ip: ip,
        protocol: protocol,
        formats: formats,
        width: width,
        height: height,
        dpi: dpi,
        copies: copies,
        duplex: duplex,
        color: color,
        media: media,
        scaleMode: scaleMode,
        borderless: borderless,
      );
    } finally {
      calloc.free(buf);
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
    String? media,
    int scaleMode = 0,
    bool borderless = false,
  }) async {
    final buf = calloc<Uint8>(rgba.length);
    try {
      buf.asTypedList(rgba.length).setAll(0, rgba);
      final addr = buf.address;
      return await Isolate.run(() {
        final core = MikuPrintCore.tryLoad();
        if (core == null) return '打印组件加载失败';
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
          media: media,
          scaleMode: scaleMode,
          borderless: borderless,
        );
      });
    } finally {
      calloc.free(buf);
    }
  }

  /// 多页打包成单次打印作业（供自动双面等场景使用，让打印机在同一作业内翻面）。
  static Future<String?> printPagesInBackground({
    required String ip,
    required int protocol,
    required int formats,
    required List<Uint8List> pages,
    required int width,
    required int height,
    int dpi = 600,
    int copies = 1,
    int duplex = 0,
    bool color = false,
    String? media,
    int scaleMode = 0,
    bool borderless = false,
  }) async {
    if (pages.isEmpty) return '没有可发送的页面';
    final bufs = <Pointer<Uint8>>[];
    try {
      for (final page in pages) {
        final buf = calloc<Uint8>(page.length);
        buf.asTypedList(page.length).setAll(0, page);
        bufs.add(buf);
      }
      final addrs = [for (final b in bufs) b.address];
      return await Isolate.run(() {
        final core = MikuPrintCore.tryLoad();
        if (core == null) return '打印组件加载失败';
        return core.printPagesAt(
          addrs,
          ip: ip,
          protocol: protocol,
          formats: formats,
          width: width,
          height: height,
          dpi: dpi,
          copies: copies,
          duplex: duplex,
          color: color,
          media: media,
          scaleMode: scaleMode,
          borderless: borderless,
        );
      });
    } finally {
      for (final b in bufs) {
        calloc.free(b);
      }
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
    String? media,
    int scaleMode = 0,
    bool borderless = false,
  }) {
    final ipn = ip.toNativeUtf8();
    final median = (media != null && media.isNotEmpty) ? media.toNativeUtf8() : nullptr;
    final err = calloc<Uint8>(256);
    try {
      final rc = _printEx(
        ipn,
        protocol,
        formats,
        Pointer<Uint8>.fromAddress(addr),
        width,
        height,
        dpi,
        copies,
        duplex,
        color ? 1 : 0,
        median,
        scaleMode,
        borderless ? 1 : 0,
        err.cast<Utf8>(),
        256,
      );
      if (rc == 0) return null;
      final msg = _strAt(err, 256);
      return msg.isEmpty ? '发送失败' : msg;
    } finally {
      calloc.free(ipn);
      if (median != nullptr) calloc.free(median);
      calloc.free(err);
    }
  }

  /// 从调用方已分配好的多页 RGBA 缓冲列表发一次多页作业；不释放 addrs。
  String? printPagesAt(
    List<int> addrs, {
    required String ip,
    required int protocol,
    required int formats,
    required int width,
    required int height,
    int dpi = 600,
    int copies = 1,
    int duplex = 0,
    bool color = false,
    String? media,
    int scaleMode = 0,
    bool borderless = false,
  }) {
    if (addrs.isEmpty) return '没有可发送的页面';
    final ipn = ip.toNativeUtf8();
    final median = (media != null && media.isNotEmpty) ? media.toNativeUtf8() : nullptr;
    final ptrs = calloc<Pointer<Uint8>>(addrs.length);
    final err = calloc<Uint8>(256);
    try {
      for (var i = 0; i < addrs.length; i++) {
        ptrs[i] = Pointer<Uint8>.fromAddress(addrs[i]);
      }
      final rc = _printPagesEx(
        ipn,
        protocol,
        formats,
        ptrs,
        addrs.length,
        width,
        height,
        dpi,
        copies,
        duplex,
        color ? 1 : 0,
        median,
        scaleMode,
        borderless ? 1 : 0,
        err.cast<Utf8>(),
        256,
      );
      if (rc == 0) return null;
      final msg = _strAt(err, 256);
      return msg.isEmpty ? '发送失败' : msg;
    } finally {
      calloc.free(ipn);
      if (median != nullptr) calloc.free(median);
      calloc.free(ptrs);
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
    String? media,
    int scaleMode = 0,
    bool borderless = false,
  }) {
    final buf = calloc<Uint8>(data.length);
    try {
      buf.asTypedList(data.length).setAll(0, data);
      final result = printDocumentAt(
        buf.address,
        data.length,
        ip: ip,
        mime: mime,
        copies: copies,
        duplex: duplex,
        media: media,
        scaleMode: scaleMode,
        borderless: borderless,
      );
      return result.error;
    } finally {
      calloc.free(buf);
    }
  }

  static Future<DocumentResult> printDocumentInBackground({
    required String ip,
    required String mime,
    required Uint8List data,
    int copies = 1,
    int duplex = 0,
    String? media,
    int scaleMode = 0,
    bool borderless = false,
  }) async {
    final buf = calloc<Uint8>(data.length);
    try {
      buf.asTypedList(data.length).setAll(0, data);
      final addr = buf.address;
      return await Isolate.run(() {
        final core = MikuPrintCore.tryLoad();
        if (core == null) return (error: '打印组件加载失败', canFallback: false);
        return core.printDocumentAt(
          addr,
          data.length,
          ip: ip,
          mime: mime,
          copies: copies,
          duplex: duplex,
          media: media,
          scaleMode: scaleMode,
          borderless: borderless,
        );
      });
    } finally {
      calloc.free(buf);
    }
  }

  /// 从调用方已分配好的文档缓冲发一次；不释放 addr。
  DocumentResult printDocumentAt(
    int addr,
    int len, {
    required String ip,
    required String mime,
    int copies = 1,
    int duplex = 0,
    String? media,
    int scaleMode = 0,
    bool borderless = false,
  }) {
    final ipn = ip.toNativeUtf8();
    final mimen = mime.toNativeUtf8();
    final median = (media != null && media.isNotEmpty) ? media.toNativeUtf8() : nullptr;
    final err = calloc<Uint8>(256);
    try {
      final rc = _printDocEx(
        ipn,
        mimen,
        Pointer<Uint8>.fromAddress(addr),
        len,
        copies,
        duplex,
        median,
        scaleMode,
        borderless ? 1 : 0,
        err.cast<Utf8>(),
        256,
      );
      if (rc == 0) return (error: null, canFallback: false);
      const kpPrintCanFallback = -4;
      final msg = _strAt(err, 256);
      return (error: msg.isEmpty ? '发送失败' : msg, canFallback: rc == kpPrintCanFallback);
    } finally {
      calloc.free(ipn);
      calloc.free(mimen);
      if (median != nullptr) calloc.free(median);
      calloc.free(err);
    }
  }

  /// 把 C 核心使用的临时目录指到 App 自己的可写缓存目录。
  static void setTempDir(String path) {
    if (path.isEmpty) return;
    _SetenvDart? setenv;
    try {
      final libc = DynamicLibrary.open(
          Platform.isAndroid ? 'libc.so' : 'libc.so.6');
      setenv = libc.lookupFunction<_SetenvNative, _SetenvDart>('setenv');
    } catch (_) {
      try {
        setenv = DynamicLibrary.process()
            .lookupFunction<_SetenvNative, _SetenvDart>('setenv');
      } catch (_) {
        return;
      }
    }
    final name = 'TMPDIR'.toNativeUtf8();
    final value = path.toNativeUtf8();
    try {
      setenv(name, value, 1);
    } finally {
      calloc.free(name);
      calloc.free(value);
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
        return (job: '', error: '打印组件加载失败');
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
        return (rc: -1, path: '', error: '打印组件加载失败');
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

  static String _strSlice(Array<Uint8> a, int offset, int max) {
    final bytes = <int>[];
    for (var i = 0; i < max; i++) {
      final c = a[offset + i];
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
    const names = ['URF', 'PWG', 'PCLm', 'PDF', 'PCL6', 'PCL5', 'HBP', 'PS'];
    final out = <String>[];
    for (var i = 0; i < names.length; i++) {
      if ((mask & (1 << i)) != 0) out.add(names[i]);
    }
    return out;
  }
}

Map<String, Object?> _deviceToMap(_DiscoveredDevice d) => {
      'ip': MikuPrintCore._str(d.ip, 46),
      'name': MikuPrintCore._str(d.name, 128),
      'uuid': MikuPrintCore._str(d.uuid, 64),
      'openPorts': d.openPorts,
      'mdnsPdl': MikuPrintCore._str(d.mdnsPdl, 256),
      'mdnsTy': MikuPrintCore._str(d.mdnsTy, 128),
      'isCups': d.isCups != 0,
      'scanProtocols': d.scanProtocols,
      'mdnsRp': MikuPrintCore._str(d.mdnsRp, 128),
      'mdnsNote': MikuPrintCore._str(d.mdnsNote, 128),
      'mdnsProduct': MikuPrintCore._str(d.mdnsProduct, 128),
      'mdnsAdminurl': MikuPrintCore._str(d.mdnsAdminurl, 128),
      'lpdQueue': MikuPrintCore._str(d.lpdQueue, 128),
    };

DiscoveredDevice _deviceFromMap(Map<Object?, Object?> m) {
  int asInt(Object? v) => v is num ? v.toInt() : 0;
  String asStr(Object? v) => v is String ? v : '';
  return DiscoveredDevice(
    ip: asStr(m['ip']),
    rawName: asStr(m['name']),
    uuid: asStr(m['uuid']),
    openPorts: asInt(m['openPorts']),
    mdnsPdl: asStr(m['mdnsPdl']),
    mdnsTy: asStr(m['mdnsTy']),
    isCups: m['isCups'] == true,
    scanProtocols: asInt(m['scanProtocols']),
    mdnsRp: asStr(m['mdnsRp']),
    mdnsNote: asStr(m['mdnsNote']),
    mdnsProduct: asStr(m['mdnsProduct']),
    mdnsAdminurl: asStr(m['mdnsAdminurl']),
    lpdQueue: asStr(m['lpdQueue']),
  );
}

void _scanWorkerEntry(List<Object?> args) {
  final SendPort port = args[0] as SendPort;
  final String? subnet = args[1] as String?;
  final int timeoutMs = args[2] as int;
  final bool incremental = args[3] as bool;

  final core = MikuPrintCore.tryLoad();
  if (core == null) {
    port.send(<String, Object?>{'type': 'error', 'message': '打印组件加载失败'});
    return;
  }
  const max = 128;
  final arr = calloc<_DiscoveredDevice>(max);
  final net = subnet == null ? nullptr : subnet.toNativeUtf8();
  NativeCallable<_FoundNative>? cb;
  try {
    if (incremental) {
      cb = NativeCallable<_FoundNative>.isolateLocal(
        (Pointer<_DiscoveredDevice> p, Pointer<Void> ud) {
          port.send(<String, Object?>{
            'type': 'found',
            'data': _deviceToMap(p.ref),
          });
        },
      );
    }
    final n = core._scanEx(
      net,
      timeoutMs,
      arr,
      max,
      cb == null ? nullptr : cb.nativeFunction,
      nullptr,
      nullptr,
    );
    final items = <Map<String, Object?>>[];
    for (var i = 0; i < n && i < max; i++) {
      items.add(_deviceToMap(arr[i]));
    }
    port.send(<String, Object?>{'type': 'done', 'items': items});
  } catch (e) {
    port.send(<String, Object?>{'type': 'error', 'message': '$e'});
  } finally {
    cb?.close();
    if (net != nullptr) calloc.free(net);
    calloc.free(arr);
  }
}
