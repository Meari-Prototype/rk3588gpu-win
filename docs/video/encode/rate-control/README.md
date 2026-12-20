---
id: VID-ENC-RC
title: 码率控制
paths:
  - mesa:src/rockchip/venc/venc_rc.h
  - mesa:src/rockchip/venc/venc_rc.c
  - mesa:src/rockchip/venc/venc_h264.c
  - mesa:src/rockchip/venc/venc_h264_frame.c
  - mesa:src/rockchip/venc/venc_h264_tune.c
  - mesa:src/rockchip/venc/venc_rc_test.c
  - mesa:src/rockchip/venc/venc_rc_ref.py
  - mesa:meson.build
---
# 码率控制

与编码格式无关的帧级码率控制（CQP、CBR、峰值受限与不受限 VBR、低延迟 VBR），与 VEPU580 宏块级码率段的取值。

## 职责

- 负责：帧 QP 与宏块 QP 的上下限、每帧的目标位数，以及码率段寄存器（`0x0300`、`0x0350`～`0x0358`、`0x1000`～`0x103C`）的取值。
- 不负责：寄存器的写表与写表的本地核对，归[H.264 编码寄存器](../h264-regs/README.md)（`VID-ENC-H264`）。
- 不负责：作业提交与状态寄存器的读回，归[编码单元（内核）](../kernel/README.md)（`VID-ENC-KERN`）；结果判定与码流写出归 H.264 编码寄存器，本模块在 `venc_h264.c` 里提供 `venc_h264_rc_result`，把结果判定的出参换成码率控制的入参。
- 不负责：码率模式在系统接口上的编号与枚举，归[硬件 MFT](../hmft/README.md)（`VID-ENC-HMFT`）。
- 不负责：HEVC 的码率接入，归[HEVC 编码寄存器](../hevc-regs/README.md)（`VID-ENC-HEVC`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/rockchip/venc/venc_rc.h` | 类型、常量、原因码与十五个函数的原型；结构字段的含义在注释里 |
| 同目录的 `venc_rc.c` | 全部：配置检查、状态的初值、帧开始、单帧超标重编、帧结束、码率段的取值与模型的单步函数 |
| 同目录的 `venc_h264.c` | 接入部分：`venc_h264_build` 里码率出参的检查与 `venc_rc_hw_params` 的调用，以及 `venc_h264_rc_result` |
| 同目录的 `venc_h264_frame.c` | 接入部分：`0x0350`～`0x0358` 三个寄存器按码率段的取值写出 |
| 同目录的 `venc_h264_tune.c` | 接入部分：`rate_section` 写 `0x1000`～`0x1028` 的九个 QP 调整量与九个偏差阈值、`0x1030`～`0x103C` 八个区的 QP 上下限 |
| 同目录的 `venc_rc_test.c` | 码率控制的单测 |
| 同目录的 `venc_rc_ref.py` | 参考模型：生成 `venc_rc_test.c` 的期望值，不参与构建 |
| 同目录的 `meson.build` | 源文件与单测 `rkvenc_rc` 的登记 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `rkvenc_rc` | 配置检查、码率段取值、模型的单步函数、帧开始与结束、单帧超标重编、12 条序列与 8 条性质 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -Target venc_rc_test`，再运行 `<构建目录>\src\rockchip\venc\venc_rc_test.exe` |
| L2 | `rkvenc_h264_ps` 的码率接入七组 | 固定 QP 时两层写表逐字节相同、码率段的取值、结果换算与拒绝 | 同一条命令换 `-Target venc_h264_test`，再运行 `<构建目录>\src\rockchip\venc\venc_h264_test.exe` |
| L3 | 开发板测试 | 编码探针按码率配置编一段，核对码率窗与 QP | 步骤见 [testing.md](testing.md) |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[Miracast 无线投屏](../../../display/miracast/README.md)（`DSP-MIRA`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：五种模式、三个窗口、一帧的流程与单帧超标重编、整数与定点、码率段的取值、不支持的 MPP 行为与设计选择。
- [reference.md](reference.md)：十五个函数与两个编码格式一侧的接入、四个结构、原因码、模式编号与码率段寄存器。
- [testing.md](testing.md)：两组主机单测的覆盖与命令、期望值的来历、开发板测试的步骤与判据。
