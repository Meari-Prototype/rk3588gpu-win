---
id: VID-ENC-JPEG
title: JPEG 编码
paths:
  - mesa:src/rockchip/venc/vepu121_regs.h
  - mesa:src/rockchip/venc/venc_jpeg.h
  - mesa:src/rockchip/venc/venc_jpeg_tables.c
  - mesa:src/rockchip/venc/venc_jpeg_tables_import.py
  - mesa:src/rockchip/venc/venc_jpeg_hdr.c
  - mesa:src/rockchip/venc/venc_jpeg.c
  - mesa:src/rockchip/venc/venc_jpeg_hdr_test.c
  - mesa:src/rockchip/venc/venc_jpeg_test.c
  - mesa:meson.build
---
# JPEG 编码

VEPU121 四核 JPEG 编码：把 NV12、I420、YUY2、UYVY、BGRA、RGBA 输入换成基线 JPEG（SOF0、8 位、4:2:0）的寄存器写表，四个核各编一段或整帧一次。

## 职责

- 负责：质量换量化表与 JFIF 头、配置核对与分段计划、每段 184 个寄存器的映像、发成单元 6 格式 `0x402` 的写表、按内核读回的结果判定该段成败并给出字节数。
- 不负责：内核的节点与作业接入（归视频引擎，`VID-ENG`）；码流的拼接与缓冲加倍重编由调用方（探针与后续的前端）做；编码探针归[编码探针](../../testing/vencprobe/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/rockchip/venc/vepu121_regs.h` | VEPU121 只在 JPEG 模式用到的寄存器偏移与位域宏 |
| 同目录的 `venc_jpeg.h` | 常量、输入格式号、数值表的声明与各节接口 |
| 同目录的 `venc_jpeg_tables.c` | 数值表的数据（K.1、K.2、Z 字形、硬件重排、K.3～K.6），由脚本生成不手改 |
| 同目录的 `venc_jpeg_tables_import.py` | 从 MPP 生成数值表并自检的脚本 |
| 同目录的 `venc_jpeg_hdr.c` | 质量换量化表、JFIF 头的写出与 COM 补齐 |
| 同目录的 `venc_jpeg.c` | 配置核对、输入格式与行距、分段计划、每段寄存器映像、结果判定 |
| 同目录的 `venc_jpeg_hdr_test.c`、`venc_jpeg_test.c` | 主机单测 |
| 同目录的 `meson.build` | 静态库 `lib_rkvenc` 与单测的注册；编码探针也编入库源 |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 标准表的来源与两处换序、生成与自检；要上板核对的推断 |
| [reference.md](reference.md) | 位域头 `vepu121_regs.h` 的寄存器与字段、数值表 |
| [testing.md](testing.md) | 主机单测的组名与期望、参考脚本的取法、上板核对项 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[Miracast 无线投屏](../../../display/miracast/README.md)（`DSP-MIRA`）、[JPEG 编码的系统接入](../jpeg-system/README.md)（`VID-ENC-JSYS`）
<!-- docs-tree:deps:end -->
