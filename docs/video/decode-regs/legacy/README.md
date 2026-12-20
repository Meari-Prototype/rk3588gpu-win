---
id: VID-REG-LEGCY
title: 旧格式
paths:
  - mesa:src/rockchip/vcodec/vdpu121_regs.h
  - mesa:src/rockchip/vcodec/vcodec_vdpu121.h
  - mesa:src/rockchip/vcodec/vcodec_vdpu121.c
  - mesa:src/rockchip/vcodec/vcodec_mpeg2.h
  - mesa:src/rockchip/vcodec/vcodec_mpeg2_qm.c
  - mesa:src/rockchip/vcodec/vcodec_mpeg2.c
  - mesa:src/rockchip/vcodec/vcodec_mpeg4.h
  - mesa:src/rockchip/vcodec/vcodec_mpeg4.c
  - mesa:src/rockchip/vcodec/vcodec_vp8.h
  - mesa:src/rockchip/vcodec/vcodec_vp8_hdr.c
  - mesa:src/rockchip/vcodec/vcodec_vdpu121_test.c
  - mesa:src/rockchip/vcodec/vcodec_mpeg2_test.c
  - mesa:src/rockchip/vcodec/vcodec_mpeg4_test.c
  - mesa:src/rockchip/vcodec/vcodec_vp8_test.c
  - mesa:src/rockchip/vcodec/meson.build
---
# 旧格式

VDPU121：MPEG-1/2、MPEG-4 Part 2、VP8。

- 文档状态：公共段、MPEG-1/2、MPEG-4 Part 2 与 VP8 的映像与入口已实现并有主机单测：VDPU121 的寄存器定义（三种格式用到的全部 172 个字段与 19 个地址寄存器）、原生布局与辅助缓冲的大小、表面表项、寄存器映像的初值、107 条写表的发出；三种格式的入口都能由 DXVA 结构出整份写表。

## 职责

- 给出 VDPU121 的寄存器定义。
- 计算原生布局与两块辅助缓冲的大小。
- 给出寄存器映像与它的初值。
- 把 MPEG-1/2、MPEG-4 Part 2 与 H.263 短头、VP8 的 DXVA 结构换成写表。

## 边界

- 写表的容器、单元号与本地核对归[公共层](../common/README.md)（`VID-REG-COM`）与作业校验。
- 原生布局到应用表面的拷贝归 D3D11 视频接口。
- rkjpegd 的寄存器归 [JPEG](../jpeg/README.md)（`VID-REG-JPEG`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/rockchip/vcodec/vdpu121_regs.h` | 寄存器号换算、拼字宏、格式号、四段字段与地址寄存器 |
| `src/rockchip/vcodec/vcodec_vdpu121.h`、`vcodec_vdpu121.c` | 布局、原因码短名、表面表项、映像与初值、公共 Z 字形表 |
| `src/rockchip/vcodec/vcodec_mpeg2.h` | MPEG-1/2 的接口：模式、原因码、量化表状态、入口输入与出错结构 |
| `src/rockchip/vcodec/vcodec_mpeg2_qm.c` | MPEG-1/2 量化表：状态初值、按 DXVA 规则的更新、256 字节写出、原因码短名 |
| `src/rockchip/vcodec/vcodec_mpeg2.c` | MPEG-1/2 的模式判定、寄存器映像与每帧一次的入口（核对、量化表、布局、映像、发出、状态写回） |
| `src/rockchip/vcodec/vcodec_mpeg4.h` | MPEG-4 Part 2 与 H.263 短头的接口：原因码、入口输入与输出、出错结构 |
| `src/rockchip/vcodec/vcodec_mpeg4.c` | MPEG-4 量化表：缺省表写出与 Z 字形重排、128 字节缓冲、B-VOP 三个时间比值；MPEG-4 与 H.263 短头的寄存器映像；每帧一次的入口（核对、量化表、布局、映像、发出、出参）；原因码短名 |
| `src/rockchip/vcodec/vcodec_vp8.h` | VP8 的接口：布尔解码器状态与四个函数、帧头结构、原因码、入口输入与出错结构 |
| `src/rockchip/vcodec/vcodec_vp8_hdr.c` | VP8 帧头第一层：布尔解码器、帧标记与关键帧头、两张常量更新概率表、原因码短名 |
| `src/rockchip/vcodec/vcodec_vdpu121_test.c` | 主机单测，含 rkjpegd 寄存器定义的一组 |
| `src/rockchip/vcodec/vcodec_mpeg2_test.c` | 主机单测：MPEG-1/2 量化表与公共 Z 字形表 |
| `src/rockchip/vcodec/vcodec_mpeg4_test.c` | 主机单测：MPEG-4 量化表、B-VOP 时间比值、MPEG-4/H.263 映像与入口 |
| `src/rockchip/vcodec/vcodec_vp8_test.c` | 主机单测：VP8 的布尔解码器三步链、帧标记与五种拒绝、两张概率表 |
| `src/rockchip/vcodec/meson.build` | 源文件与单测的登记 |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 公共段的原理、原生布局与寄存器映像的设计选择 |
| [reference.md](reference.md) | 寄存器定义、原生布局、表面表项与寄存器映像的接口 |
| [testing.md](testing.md) | 主机单测 `rkvcodec_vdpu121` 的覆盖面、命令与输入期望 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）
<!-- docs-tree:deps:end -->
