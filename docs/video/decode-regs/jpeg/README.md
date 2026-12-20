---
id: VID-REG-JPEG
title: JPEG
paths:
  - mesa:src/rockchip/vcodec/rkjpegd_regs.h
  - mesa:src/rockchip/vcodec/vcodec_jpeg.h
  - mesa:src/rockchip/vcodec/vcodec_jpeg.c
  - mesa:src/rockchip/vcodec/vcodec_jpeg_tbl.c
  - mesa:src/rockchip/vcodec/vcodec_jpeg_test.c
  - mesa:src/rockchip/vcodec/vcodec_vdpu121_test.c
  - mesa:src/rockchip/vcodec/meson.build
---
# JPEG

rkjpegd 解 MJPEG 4:2:0、4:2:2、4:4:4。

- 寄存器定义、接口头、量化表与霍夫曼派生表、SOS 与 SOF 读取、码流尾、表缓冲、17 个寄存器与提交入口已实现，有主机单测。

## 职责

- 给出 rkjpegd 的寄存器定义。
- 把 DXVA 的量化表换成光栅次序，由霍夫曼表的 BITS 算硬件要的派生表。
- 从码流读取 SOS 与可核对的 SOF，处理码流尾，生成表缓冲与 17 个寄存器，并发出单元 5、格式 `0x300` 的写表。

## 边界

- 写表的容器与核对归[公共层](../common/README.md)（`VID-REG-COM`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/rockchip/vcodec/rkjpegd_regs.h` | rkjpegd 的寄存器定义 |
| `src/rockchip/vcodec/vcodec_jpeg.h` | 接口头：常量、原因码、SOS 与 SOF 结构、入口的输入、出参与出错结构、全部函数声明 |
| `src/rockchip/vcodec/vcodec_jpeg.c` | SOS 读取、SOF 逐段走读、码流尾、17 个寄存器与提交入口 |
| `src/rockchip/vcodec/vcodec_jpeg_tbl.c` | Z 字形表、T.81 表 K.1～K.6、量化表转光栅、霍夫曼派生表、1,280 字节表缓冲、原因码短名 |
| `src/rockchip/vcodec/vcodec_jpeg_test.c` | 接口、码流、表缓冲、寄存器与提交入口的主机单测 `rkvcodec_jpeg` |
| `src/rockchip/vcodec/vcodec_vdpu121_test.c` | rkjpegd 寄存器定义一组的主机单测 |
| `src/rockchip/vcodec/meson.build` | 源文件与单测的登记 |

## 单元测试

本模块有两个单测程序：`rkvcodec_jpeg` 核对接口、码流、表缓冲、寄存器与提交入口，`rkvcodec_vdpu121` 核对 rkjpegd 的寄存器定义。公共写表规则另由 `rkvcodec_wtab` 核对。覆盖面、命令与输入期望见 [testing.md](testing.md)。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 原理与设计选择：量化表与霍夫曼派生表、缺省表、码流、表缓冲、寄存器与提交入口 |
| [reference.md](reference.md) | rkjpegd 的寄存器定义与逐寄存器的出处；接口、算式、判定次序与写表约定 |
| [testing.md](testing.md) | 主机单测的覆盖面、命令与输入期望 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）
<!-- docs-tree:deps:end -->
