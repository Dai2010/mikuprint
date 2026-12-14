# mikuprint

Android 与 Linux 上的局域网打印工具。不依赖 CUPS，自己找打印机、自己探能力、自己发作业。

## 结构

```
core/                     C11 核心库（libmikuprint.so / .a）
  include/mikuprint.h     公开 API
  src/net.c               TCP、本机网段推导
  src/scan.c              阶段 1：/24 上 631 + 9100 并发扫描
  src/scanner.c           阶段 1：扫描仪判定（只读 GET）
  src/http.c              极简 HTTP GET，不发 POST
  src/mdns.c              阶段 1：mDNS 取名与 pdl=
  src/ipp.c               阶段 2：IPP Get-Printer-Attributes + Digest
  src/pjl.c               阶段 2：9100 PJL INFO ID
  src/probe.c             阶段 2：631 与 9100 并发探测
  src/md5.c               Digest 用的 MD5
cli/kpcli.c               联调命令：scan / probe
app/                      Flutter 界面（Android + Linux）
```

## 两阶段

1. **扫描**（`kp_scan_lan`）：只连 631 与 9100，**9100 只握手不写字节**，不会把打印机唤醒打废纸。同一 IP 的多个端口合并进一条记录。顺带用只读 GET 判定扫描仪（`/eSCL/ScannerStatus`、`/eSCL/ScannerCapabilities`，以及部分机型的 `/Scan/Status`），**绝不 POST `/eSCL/ScanJobs`**，扫描仪不会走纸。
2. **探测**（`kp_probe_device`）：用户点选设备后才做，631 与 9100 双线程同时进行，取回型号、UUID、支持格式、单双面、彩色/黑白、缺纸等状态。协议优先级 631 优先，不可用自动落 9100。

## 构建

```sh
make                     # build/libmikuprint.so, build/kpcli
./build/kpcli scan       # 扫当前 /24
./build/kpcli probe 192.168.1.50
```

## 构建 APK

本机没有 Flutter 与 Android SDK，APK 由 GitHub Actions 出：

1. 手动触发 `android` workflow，或推一个 `v*` 标签。
2. 产物在 Actions 运行页的 Artifacts 里，名为 `mikuprint-apk`。

签名需要两个仓库 Secret（Settings → Secrets and variables → Actions）：

| Secret | 内容 |
| --- | --- |
| `KEYSTORE_BASE64` | `base64 -w0 mikuprint-release.jks` 的输出 |
| `KEYSTORE_PASSWORD` | 密钥库口令（与 key 口令相同） |

本地密钥放在 `~/.mikuprint/mikuprint-release.jks`，别名 `mikuprint`，
口令记在 `~/.mikuprint/keystore.env`（600 权限，不进仓库）。
没配 Secret 时 workflow 仍会产出未签名 APK，能装但不可升级。

### 本地构建（需 Flutter + Android SDK）

```sh
cd app
flutter create --platforms=android --org org.dai2010 --project-name mikuprint .
# 核心库交叉编译到 jniLibs/arm64-v8a/libmikuprint.so
flutter build apk --release --target-platform android-arm64
```

## 当前进度

- [x] 骨架与构建
- [x] 阶段 1 端口扫描（631/9100 聚合去重）
- [x] 阶段 2 并发探测框架
- [x] Flutter 首页与设备页（空态、列表、扫描、探测结果）
- [x] 扫描仪判定（eSCL / 厂商状态端点，全程只读）
- [x] 扫描 2 分钟上限、转圈、超时失败态与重试
- [x] mDNS 解析（PTR/SRV/TXT/A，`_ipp` 取名、`_uscan`/`_scantype` 判扫描）
- [x] IPP Get-Printer-Attributes + Digest 认证（含 chunked 解块）
- [x] 443 TLS 探测，缺 OpenSSL 时自动降级到 80
- [x] 9100 PJL 探测与型号映射
- [ ] 桌面 CUPS 过滤
- [x] URF（灰度 + 24 位彩色）/ PWG / PCL5·PCL6 编码与提交
- [x] PDF 原文件直通（设备自述支持时不解光栅）
- [x] 纸型与拼版（1 / 2 / 4 / 6 / 9 页一面）
- [x] 扫描取图（eSCL ScanJobs，需用户点「扫描」后才发）

## 智能降级

- 协议：631 可用就优先 631（有状态回执），否则落 9100。631 明确拒收（格式不支持、忙、4xx）时自动换 9100 重发；超时不换，免得作业已收下又发一遍。
- 格式：IPP 给了实测清单就用它；只有 9100 时才按 `pdl=` / 型号推断，最后兜底 PCL6。
- 扫描：443 eSCL → 80 eSCL → 80 `/Scan/Status` → 443 `/Scan/Status`；全无则不计扫描。
- 命名：mDNS 实例名 → IPP 型号 → 9100 PJL 型号 → 都拿不到就显示「未命名设备」。

## 许可

GPL-3.0
