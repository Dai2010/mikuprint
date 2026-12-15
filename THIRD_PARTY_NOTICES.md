# Third-Party Notices / 第三方组件声明

mikuprint 本身按 **GPL-3.0-or-later** 发布，完整条款见仓库根目录 `LICENSE`。
下列组件随 core 静态/动态链接进发布二进制；各上游许可证全文随仓库与安装包提供。

## 1. CUPS 2.4.21（内嵌 libcups）

- 位置：`core/third_party/cups/`
- 许可证：**Apache License 2.0**（`core/third_party/cups/LICENSE`）
- 改动：仅保留网络/IPP/HTTP 所需源码与私有配置头 `config.h`，未启用 TLS/zlib/iconv 等可选后端；使其适配 Android/Termux 与 Linux 构建。
- 上游：<https://github.com/OpenPrinting/cups>

## 2. AOSP Print Service 原生打印层（wprint / libwfds 移植）

- 位置：`core/third_party/wprint/`
- 许可证：**Apache License 2.0**（`core/third_party/wprint/LICENSE`）
- 版权：The Android Open Source Project、Mopria Alliance、Hewlett-Packard Development Company 等，见各源文件头。
- 改动：移除 Android JNI 入口，改为独立可移植层（`port.c`、`plugins/pdf_render.c`），新增 URF 输出插件与 `core/src/wprint_bridge.c`；修正 PWG 输出按 libcups 2.4 逐行写入、PCLm JPEG 适配内嵌 MuPDF libjpeg 自定义内存钩子，以及编译期与 64 位兼容问题。
- 上游：Android/AOSP `platform/packages/printservice` 的 `native` 层。

## 3. MuPDF 1.28.7（PDF 渲染子集）

- 位置：`core/third_party/mupdf/`
- 许可证：**GNU Affero General Public License v3.0**（`core/third_party/mupdf/COPYING`）
- 改动：仅保留 PDF 渲染所需 `source/fitz`、`source/pdf`、`source/reflow`、`source/cbz`、最小字体与资源；新增可移植桥接 `core/src/pdf.c` 和 URF 插件；源码始终随本仓库提供。
- 上游：<https://mupdf.com/> / <https://github.com/ArtifexSoftware/mupdf>

内嵌的 MuPDF 第三方组件包括：

| 组件 | 位置 | 许可证文件 |
| --- | --- | --- |
| FreeType | `core/third_party/mupdf/thirdparty/freetype` | `LICENSE.TXT`（FTL 或 GPLv2+ 双授权） |
| libjpeg | `core/third_party/mupdf/thirdparty/libjpeg` | 源文件头部与 `README`（IJG 风格） |
| Little CMS 2 | `core/third_party/mupdf/thirdparty/lcms2` | `LICENSE`（MIT） |
| zlib | `core/third_party/mupdf/thirdparty/zlib` | `LICENSE`（zlib） |
| jbig2dec | `core/third_party/mupdf/thirdparty/jbig2dec` | `COPYING` / `LICENSE`（AGPL-3.0 / GPL） |
| OpenJPEG | `core/third_party/mupdf/thirdparty/openjpeg` | `LICENSE`（BSD-2-Clause） |

## 4. 源码可得性（AGPL / GPL 合规说明）

- 本项目每个发布二进制都对应本仓库的同一 tag（如 `v0.2.0`）源码；GitHub Release 自动附带源码归档，也可在 <https://github.com/Dai2010/mikuprint> 按 tag 获取完整对应源码（含内嵌 CUPS、wprint、MuPDF 及本项目的修改）。
- 安装包同时附带本声明与主要许可证全文（Linux 包位于 `/usr/share/doc/mikuprint/`；Android 包内位于 `assets/licenses/`）。
- 如通过二进制分发，接收者可依据 GPL-3.0 / AGPL-3.0 条款获取、修改并再分发对应源码；仓库中未提供的第三方许可证全文均位于其上述 `third_party` 原目录。
