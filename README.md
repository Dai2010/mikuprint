# mikuprint

Android 与 Linux 上的局域网打印工具。核心完全内嵌（libcups + AOSP 原生打印层 + MuPDF），不需要系统 CUPS 服务或驱动；自己找打印机、自己探能力、自己编码发作业。

## 结构

```
core/                     C11 核心库（libmikuprint.so / .a）
  include/mikuprint.h     公开 API（发现、探测、打印、PDF、扫描、日志）
  src/net.c               TCP、本机网段推导
  src/scan.c              /24 上 631/9100/515/80 只读扫描 + mDNS 合并 + 增量回调 + CUPS 过滤
  src/mdns.c              PTR/SRV/TXT/A 完整解析（rp/ty/pdl/UUID/note/product 等）
  src/scanner.c           eSCL / 厂商状态端点只读判定
  src/http.c              极简 HTTP（扫描与只读探测）
  src/ipp.c               内嵌 libcups：IPP 能力查询 + Print-Job + Digest 401
  src/wprint_bridge.c     wprint 能力缓存与内存打印作业（PWG/PCLm 编码）
  src/urf.c               URF 编码（600 dpi 规则，core 与 URF 插件共用）
  src/print.c             候选格式链、失败语义、按 IP 记忆、PDF/光栅发送
  src/pdf.c               MuPDF 适配（页数/尺寸/RGB 渲染/错误处理）
  src/tls.c               443 eSCL（OpenSSL 可选）
cli/kpcli.c               联调命令：scan / probe / print / testpage / *dump / pdf*
core/third_party/
  cups/                   完整 CUPS 2.4.21 libcups（Apache-2.0）
  wprint/                 AOSP 原生打印层可移植子集 + URF 插件（Apache-2.0）
  mupdf/                  MuPDF 1.28.7 PDF 子集（AGPL-3.0）
app/                      Flutter 界面（Android + Linux）
tests/                    离线测试：PDF、URF/PWG/PCLm、尺寸/多页双面、mock IPP/Digest
```

## 两阶段

1. **扫描**（`kp_scan_lan` / `kp_scan_lan_ex`）：只连 631 / 9100 / 515 / 80，**9100 与 515 只握手不写字节**，不会让打印机吐出空白页；mDNS 只发查询。结果按 IP + UUID 合并；只暴露 631 的 Linux 桌面 CUPS 会打标并被界面默认隐藏；发现一台就通过回调增量回报一台。同网段扫描照旧，手动 IP 与已保存设备也走同一套去重。
2. **探测**（`kp_probe_device` / `kp_probe_address`）：用户点选或手动输入 IP 后才做，631 与 9100 并发，取回型号、UUID、支持格式、单双面、彩色/黑白、状态原因，以及纸张/介质、纸盒、颜色模式、分辨率、份数上限等扩展能力。协议优先级 631 优先，不可用自动落 9100。

## 打印栈

- **IPP**：内嵌 libcups 的 `httpConnect2` / `ippNewRequest` / `cupsSendRequest`，支持 401 Digest（空口令 guest 重试）与内存缓冲文档发送。
- **格式**：PDF 原文件直通（带纸型、缩放与边距参数，自动双面多张拼版时合并为单个多页作业）；光栅支持 URF（固定 600 dpi 输出）、PWG Raster、PCLm（wprint 插件编码）、PCL5；PCL6 与 PostScript 尚未实现编码发送。候选链会读取 wprint 能力对象与设备自述格式，并按 IP 记住成功格式。
- **失败语义**：只有连接前失败、631 熔断或设备明确拒收格式（`0x040A/0x0411`）才换通道/格式；请求已发出无回执（-2）、超时或 `0x0405`（-3）立即停止，不重发；`0x0507` 忙等 2 秒原地重试一次；HTTP 4xx/5xx 不自动降级。多份发送中途失败会提示已提交份数，不整批重发。
- **扫描**：eSCL 443 → 80 → 厂商 `/Scan/Status`，发现阶段全程只读；只有用户点“扫描”后才 POST `ScanJobs`。

## 构建与离线测试

```sh
make                       # build/libmikuprint.so / .a / build/kpcli
python3 tests/test_pdf.py build/kpcli
python3 tests/test_core.py build/kpcli
python3 tests/test_print_sizing.py build/libmikuprint.so
./build/kpcli scan         # 扫当前 /24
./build/kpcli probe 192.168.1.50
```

依赖：C/C++ 编译器、`make`、`pkg-config`（有 OpenSSL 则启用 443 eSCL，没有则降级到 80）、`python3`（测试）。MuPDF 只在首次构建时编译；Linux 下需要 `ar`/`ranlib`/`c++`。

Linux 运行时依赖（发行包已声明）：`libc6`、`libm`、`pthread`、`libssl3`（eSCL TLS）、Flutter/GTK 运行时（`libgtk-3`、`libstdc++6` 等，随桌面 bundle）。内嵌 libcups / wprint / MuPDF 不依赖系统 `libcups` 或 `libmupdf`；`kpcli` 与 `libmikuprint.so` 的链接审计在 CI 执行。Linux 包会把 `LICENSE`、`THIRD_PARTY_NOTICES.md` 与第三方许可证全文装到 `/usr/share/doc/mikuprint/`。

## 构建 APK

本机没有 Flutter 与 Android SDK，APK 由 GitHub Actions 出：

1. 开 PR 自动跑 `linux` + `apk` 检查；或手动触发 `android` workflow；推 `v*` 标签会发 Release。
2. 产物在 Actions 运行页 Artifacts，名为 `mikuprint-apk`（签名后发布为 `mikuprint-<tag>-multi-abi.apk`）。

签名需要两个仓库 Secret（Settings → Secrets and variables → Actions）：

| Secret | 内容 |
| --- | --- |
| `KEYSTORE_BASE64` | `base64 -w0 mikuprint-release.jks` 的输出 |
| `KEYSTORE_PASSWORD` | 密钥库口令（与 key 口令相同） |

本地密钥放在 `~/.mikuprint/mikuprint-release.jks`，别名 `mikuprint`，
口令记在 `~/.mikuprint/keystore.env`（600 权限，不进仓库）。
没配 Secret 时 workflow 仍会产出未签名 APK，能装但不可升级。

### ABI 覆盖

- core 默认编译四个 ABI：`arm64-v8a`、`armeabi-v7a`、`x86`、`x86_64`。
- Flutter release 引擎对应 APK 目标为 `android-arm` / `android-arm64` / `android-x64`（`armeabi-v7a`、`arm64-v8a`、`x86_64`）。APK 构建后 CI 会解包核对：每个随包 ABI 必须同时包含 `libflutter.so` 与 `libmikuprint.so`，不允许出现只有单个 `.so` 的半套 ABI（包括包体里 `libdartjni` 之类假 ABI 提示）；32 位 `x86` core 仍会编译验证，但 Flutter release 引擎不再提供 32 位 x86，所以不进 APK。

### 本地构建（需 Flutter + Android SDK）

```sh
cd app
flutter create --platforms=android --org org.dai2010 --project-name mikuprint .
# 核心库交叉编译到 jniLibs/<abi>/libmikuprint.so
flutter build apk --release \
  --target-platform android-arm,android-arm64,android-x64
```

## 当前进度

- [x] 骨架与构建
- [x] 阶段 1 端口扫描（631/9100/80 聚合去重，只读）
- [x] 阶段 2 并发探测框架与全部 `kp_*` 能力字段
- [x] Flutter 首页与设备页（空态、列表、扫描、探测结果、第三方许可）
- [x] 扫描仪判定（eSCL / 厂商状态端点，全程只读）
- [x] 扫描 2 分钟上限、转圈、超时失败态与重试
- [x] mDNS 完整 TXT 解析（PTR/SRV/TXT/A，`rp`/`ty`/`pdl`/UUID/note/product）
- [x] 手动输入 IP 探测；已保存设备与发现结果按 IP + UUID 去重
- [x] 发现逐设备增量回调（扫描过程中就能看到已发现数量/条目）
- [x] 桌面 CUPS 过滤（631 只有 GET `/` 响应头含 CUPS 时打标隐藏）
- [x] 内嵌 libcups IPP 能力查询与 Print-Job（401 Digest 重试）
- [x] 内嵌 AOSP wprint 能力对象与 PWG/PCLm 插件；URF 插件注册
- [x] 内嵌 MuPDF，PDF 原文件直通与渲染 API
- [x] URF（灰度 + 24 位彩色，固定 600 dpi）/ PWG / PCLm / PCL5 编码与提交
- [x] 纸型与拼版（1 / 2 / 4 / 6 / 9 页一面）
- [x] 扫描取图（eSCL ScanJobs，需用户点「扫描」后才发）
- [x] Android 四 ABI core 构建 + APK 三 ABI 校验
- [x] `THIRD_PARTY_NOTICES.md`、安装包许可证与对应源码说明

## 智能降级

- 协议：631 可用就优先 631（有状态回执），否则落 9100/515 备用通道。只有连接前失败或设备明确拒收格式（`0x040A/0x0411`）才自动换通道；无回执、超时或 `0x0405` 不换，免得作业已收下又发一遍。
- 格式：IPP 给了实测清单就用它；只有 9100/515 时才按 `pdl=` / CMD / 型号推断（可编码 PWG Raster / URF / PCL5）。
- 扫描：443 eSCL → 80 eSCL → 80 `/Scan/Status` → 443 `/Scan/Status`；全无则不计扫描。
- 命名：mDNS 实例名 → IPP 型号 → 9100 PJL 型号 → 都拿不到就显示「未命名设备」。

## 许可

GPL-3.0-or-later。内嵌第三方组件（CUPS、AOSP 原生打印层、MuPDF 及其子组件）的许可证与修改说明见 [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md)。每个发布二进制对应的完整源码可从本仓库同 tag 获取，Release 页面自动附带源码归档；Android 包内也携带 `assets/licenses/` 下的声明与许可证全文。
