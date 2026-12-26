---
id: VID-ENC-HEVC
title: HEVC 编码寄存器
paths:
  - mesa:src/rockchip/venc/venc_h265.h
  - mesa:src/rockchip/venc/venc_h265_layout.c
  - mesa:src/rockchip/venc/venc_h265_ps.c
  - mesa:src/rockchip/venc/venc_h265_tune.c
  - mesa:src/rockchip/venc/venc_tables_data.c
  - mesa:src/rockchip/venc/venc_tables_import.py
  - mesa:src/rockchip/venc/venc_tables.c
  - mesa:src/rockchip/venc/venc_h265_frame.c
  - mesa:src/rockchip/venc/venc_h265.c
  - mesa:src/rockchip/venc/venc_common_frame.c
  - mesa:src/rockchip/venc/venc_common_frame.h
  - mesa:src/rockchip/venc/vepu580_regs.h
  - mesa:src/rockchip/venc/venc_bits.h
  - mesa:src/rockchip/venc/venc_h265_test.c
  - mesa:src/rockchip/venc/venc_h265_ps_test.c
  - mesa:src/rockchip/venc/venc_h265_parse_test.c
  - mesa:src/rockchip/venc/venc_h265_frame_test.c
  - mesa:meson.build
  - mesa:src/rockchip/venc/venc_roi.h
---
# HEVC 编码寄存器

HEVC Main 编码的配置检查、缓冲布局、VPS/SPS/PPS 与 VEPU580 的寄存器取值；参数集由软件写，片头由硬件按寄存器写。

- 文档状态：配置检查、缓冲布局、level 选档、参数集的字段与字节流、基础段两个语法寄存器 `0x3B4`、`0x3B8` 的取值已实现，有三组主机单测（`rkvenc_h265_layout`、`rkvenc_h265_ps`、`rkvenc_h265_parse`）。接口与取值的依据见 [reference.md](reference.md)，设计理由见 [design.md](design.md)；开发板验证的结果写在 [testing.md](testing.md)。

## 职责

- 配置检查：宽、高的上下限与奇偶，profile 只收 Main。
- 缓冲布局：NV12 输入的行距与色度起点、FBC 重建帧的头与体、缩略帧、同位运动矢量缓冲与码流缓冲的大小。
- 参数集：VPS、SPS、PPS 的全部字段（含 level 选档），以及写成 Annex B 的字节流。
- 基础段两个语法寄存器 `0x3B4`、`0x3B8` 在 HEVC 下的取值，与写出的参数集取自同一份字段。
- 不支持的取值返回原因码，出参给出字段名与取值，由调用方写拒绝原因。

## 边界

- 只编 Main（8 位 4:2:0）的 I 帧与 P 帧：一帧一片，P 帧只参考前一帧。
- 不支持的项按原因码拒绝，或在参数集里固定不写：B 帧、多参考、长期参考、10 位、tile 与宽 4096 以上、多片、WPP、AQ、非平坦缩放表、VUI。
- 库不分配内存、不写日志、没有全局可写状态，结果只取决于入参。
- 码率控制归[码率控制](../rate-control/README.md)（`VID-ENC-RC`）；本库的参数集按固定 QP 取值。
- 写表的作业校验（哪些偏移可写、地址是否合法）归[编码单元（内核）](../kernel/README.md)（`VID-ENC-KERN`）。

## 代码位置

| 内容 | 位置 |
|---|---|
| 常量、结构与全部函数的声明 | mesa 的 `src/rockchip/venc/venc_h265.h` |
| 配置检查、两个短名函数与缓冲布局 | 同目录的 `venc_h265_layout.c` |
| level 选档、参数集的字段与字节流、两个语法寄存器的取值、参数集原因码的短名 | 同目录的 `venc_h265_ps.c` |
| 每帧的调优段（`venc_h265_tune_wtab`）与调优原因码的短名 | 同目录的 `venc_h265_tune.c` |
| 数值表（缩放表、色度 KLUT 与三张 λ 表、AQ 两张表） | 同目录的 `venc_tables_data.c`（由 `venc_tables_import.py` 生成，取值接口在 `venc_tables.c`） |
| 每帧的控制段与基础段（`venc_h265_frame_wtab`）与每帧写表原因码的短名 | 同目录的 `venc_h265_frame.c` |
| 每帧的入口与结果（`venc_h265_build`、`venc_h265_finish`、`venc_h265_rc_result`）与原因码的短名 | 同目录的 `venc_h265.c` |
| H.264 与 HEVC 共用的控制段写法（内部头，不对外） | 同目录的 `venc_common_frame.c`（声明在 `venc_common_frame.h`） |
| `0x3B4`、`0x3B8` 在 HEVC 下的字段（`VENC_580_H265_*` 一节） | 同目录的 `vepu580_regs.h` |
| 位写入器（与 H.264 一侧共用） | 同目录的 `venc_bits.h` |
| 配置检查与布局的单测 | 同目录的 `venc_h265_test.c`（测试名 `rkvenc_h265_layout`） |
| level、参数集字节与语法寄存器的单测 | 同目录的 `venc_h265_ps_test.c`（测试名 `rkvenc_h265_ps`） |
| 参数集的读回测试 | 同目录的 `venc_h265_parse_test.c`（测试名 `rkvenc_h265_parse`） |
| 调优段、每帧写表与入口结果的单测 | 同目录的 `venc_h265_frame_test.c`（测试名 `rkvenc_h265_frame`） |
| 源文件与四组单测的登记 | 同目录的 `meson.build` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 库的三层、编码的范围、尺寸与配置检查、缓冲布局、参数集的取值来由、语法寄存器、许可、接口总览、设计选择 |
| [reference.md](reference.md) | 配置检查与布局、原因码与出参、level、参数集的字段、字节流、语法寄存器、每帧写表要用的字段 |
| [testing.md](testing.md) | 三组主机单测的覆盖面、期望值的来历、命令与当前结果、上板时要核对的项、验证记录 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[Miracast 无线投屏](../../../display/miracast/README.md)（`DSP-MIRA`）
<!-- docs-tree:deps:end -->
