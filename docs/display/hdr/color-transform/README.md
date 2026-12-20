---
id: DSP-HDR-CTM
title: 色彩变换矩阵
paths:
  - driver/dispout_ctm_calc.c
  - driver/dispout_calc.c
  - driver/dispout_ctm.h
  - driver/rk3588gpu.h
  - driver/dispout_ctm.c
  - driver/dispout_color.c
  - driver/dispout_vop2.c
  - driver/dispout_calc.h
  - driver/dispout_regs.h
  - driver/escape.c
---
# 色彩变换矩阵

3×4 与第 2 版色彩矩阵合成进 3D 查找表的网格点求值，`LookupTable1D` 降到 1024 项接 1D Gamma 表；两张表在 VOP2 里的先后手册没有写明，现按 1D 表在前生成，见 [design.md](design.md)。

外部规则与硬件事实见 [platform.md](platform.md)，合成方法见 [design.md](design.md)，单测与开发板判据见 [testing.md](testing.md)。

## 开关

注册表开关 `ColorTransform`（`REG_DWORD`，服务键 `Parameters` 下，显示上下文建立时读一次，改后要重启 GPU 设备）缺省为 1。

| 取值 | 行为 | 启动日志 |
|---|---|---|
| 没写，或非 0 值 | 给每个上报系统的口分配一块 3D 查找表缓冲，报 3×4 矩阵能力位，接受类型 4 的矩阵，第一个口的快照项表多一项 3D 表控制寄存器 | `disp: ColorTransform 1 (default): a 3D LUT buffer is allocated per reported port, the 3x4 matrix capability is reported, and the table is reinstalled after light-up, mode set and display power restore`；值写在注册表里时括注是 `registry` |
| 0 | 不分配缓冲，不访问 3D 表寄存器，不报 3×4 矩阵能力位，类型 4 返回不支持，快照项表没有 3D 表控制寄存器 | `disp: ColorTransform 0 (registry): no 3D LUT buffer, the 3x4 matrix capability is not reported` |

显示开关 `GpuDisplay` 为 0 时本模块不工作，两行都不写。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）
被依赖：无
<!-- docs-tree:deps:end -->
