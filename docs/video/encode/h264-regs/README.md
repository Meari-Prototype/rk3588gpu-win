---
id: VID-ENC-H264
title: H.264 编码寄存器
paths:
  - mesa:src/rockchip/venc/venc_wtab.c
  - mesa:src/rockchip/venc/venc_wtab.h
  - mesa:src/rockchip/venc/venc_layout.c
  - mesa:src/rockchip/venc/venc_h264.h
  - mesa:src/rockchip/venc/venc_bits.h
  - mesa:src/rockchip/venc/venc_h264_ps.c
  - mesa:src/rockchip/venc/venc_h264_frame.c
  - mesa:src/rockchip/venc/venc_h264_tune.c
  - mesa:src/rockchip/venc/venc_h264.c
  - mesa:src/rockchip/venc/venc_tables.c
  - mesa:src/rockchip/venc/venc_tables_data.c
  - mesa:src/rockchip/venc/venc_tables_import.py
  - mesa:src/rockchip/venc/vepu580_regs.h
  - mesa:meson.build
  - mesa:src/meson.build
  - mesa:src/rockchip/venc/venc_test.c
  - mesa:src/rockchip/venc/venc_h264_test.c
  - mesa:src/rockchip/venc/venc_h264_poc2.c
  - mesa:src/rockchip/venc/venc_roi.h
---
# H.264 编码寄存器

VEPU580 的寄存器定义与写表构造。

编码单元没有命令处理器：一次作业就是一张寄存器写表。用户态把编码参数换成"偏移 + 值"的条目，内核按作业校验的白名单核对后逐条写进单元，最后写启动位。本模块是编码寄存器库：可写区段、地址表、输入与重建帧的布局、SPS 与 PPS、每帧的 1341 条写表、入口与结果判定。库是纯 C，不分配内存、不写日志、没有全局可写状态，跨帧的状态只在调用方保存的序列状态里。

## 职责

- 定义 VEPU580 的可写区段与地址寄存器表，区段按偏移升序、互不重叠，共 29 段 1341 个偏移。
- 算 NV12 输入、FBC 重建帧、缩略帧与码流缓冲的布局。
- 写 SPS 与 PPS（Annex B），并给出基础段两个语法寄存器 `0x3B4`、`0x3B8` 的取值。
- 构造每帧的写表：控制段与基础段 83 条、调优段 1258 条，补齐未覆盖的可写偏移，排序后按内核的规则核对。
- 入口每帧调用一次；结果判定按内核读回的状态寄存器判成败并推进序列状态。
- 单元号、格式号、条目上限、提交私有数据长度与核心时钟与内核头 `rk3588gpu_wddm.h` 的取值由编译期断言核对；可写区段表、地址表与核对规则取自内核共享头 `driver/video_wtab.h`。

## 边界

- 写表的容器格式、magic 与条目数上限归[视频提交格式](../../engine/submit-format/README.md)。
- 哪些偏移允许用户态写、地址值怎么核对归[作业校验](../../engine/validation/README.md)。
- 码率控制（CBR、VBR）与宏块级调整归[码率控制](../rate-control/README.md)；本库只做固定 QP。
- 编码核的电源、窗口映射、作业提交与结果读回归[编码单元（内核）](../kernel/README.md)。
- 探针的帧循环、码流核对与解码归[编码探针](../../testing/vencprobe/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 可写区段表、地址表、写表构造与本地核对 | mesa 的 `src/rockchip/venc/venc_wtab.c`、`venc_wtab.h` |
| 输入、重建帧与码流缓冲的布局 | 同目录的 `venc_layout.c`、`venc_h264.h` |
| 位写入器与 SPS、PPS | 同目录的 `venc_bits.h`、`venc_h264_ps.c` |
| 每帧的控制段与基础段 | 同目录的 `venc_h264_frame.c` |
| 每帧的调优段 | 同目录的 `venc_h264_tune.c` |
| 每帧的入口与结果判定 | 同目录的 `venc_h264.c` |
| 数值表的只读接口与导入脚本 | 同目录的 `venc_tables.c`、`venc_tables_data.c`、`venc_tables_import.py` |
| 寄存器字段的位与宽度 | 同目录的 `vepu580_regs.h` |
| 构建与主机单测的注册 | 同目录的 `meson.build`，由 `src/meson.build` 在 Windows 与 panfrost 档接入 |
| 写表、布局与参数集的用例 | 同目录的 `venc_test.c`、`venc_h264_test.c` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 为什么放在用户态、许可规则、分工、接口总览、可写区段与地址表、每帧的写表、设计选择 |
| [reference.md](reference.md) | 可写区段与地址表、布局、参数集、每帧的写表与来源、入口与结果判定、原因码、厂商的调优补丁 |
| [testing.md](testing.md) | 两组主机单测的用例与期望、运行命令与输出、开发板上的核对方式 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[Miracast 无线投屏](../../../display/miracast/README.md)（`DSP-MIRA`）
<!-- docs-tree:deps:end -->
