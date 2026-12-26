---
id: DSP-MPO-YUV
title: YUV 平面
paths:
  - driver/dispout_mpo_calc.c
  - driver/dispout_mpo.h
  - driver/dispout_mpo.c
  - test/hosttest_mpo.c
  - test/disp/hosttest_mpo.h
  - test/disp/mpo_win.c
  - test/disp/mpo_check.c
  - test/disp/mpo_flip.c
  - test/disp/mpo_pool.c
  - mesa:src/gallium/frontends/d3d10umd/common/MpoPresent_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test_priv.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyResource_test.cpp
  - mesa:src/rockchip/vcore/VideoFormat_test.cpp
  - mesa:src/panfrost/win32_umd_common/pan_wddm_display.h
  - tools/gpudiag.ps1
---
# YUV 平面

NV12、NV16、NV24、YUY2 在 Esmart 窗口上扫描，按颜色空间选转换矩阵。

## 职责

- 分配格式 → Esmart 的格式描述：格式码、色度抽样倍数、平面数、亮度每像素字节、UV 交换与格式名
  （`RkgDispCalcMpoYuvFormat`，`driver/dispout_mpo_calc.c`）。表里只有 Windows 能建分配的 NV12 与 YUY2 两行。
- 平面的颜色空间与本源的输出色彩空间 → 窗口的转换矩阵，或拒绝的原因串（`RkgDispCalcMpoYuvCsc`）。
- 一个 YUV 平面在 Esmart 窗口上的 14 笔写表：裁剪、按色度抽样取整、色度地址、亮度与色度两组缩放因子、CSC 与 UV 交换
  （`RkgDispCalcMpoYuvWrites`）。
- 一个平面在分配里占的整块字节数：色度平面的最后一行也算在内（`RkgDispCalcMpoPlaneSpan`）。
- 能力：池里叠加窗口中的 Esmart 个数报成 `MaxYUVPlanes`，大于 0 时能力位加 `StretchYUV`
  （`RkgDispCalcMpoYuvPlanes`、`RkgDispCalcMpoCaps`）。
- 核对：YUV 平面的格式、光圈段与颜色空间，拒绝时按字段写原因（`RkgDispCalcMpoCheck3`，`driver/dispout_mpo_calc.c`）。
- 叠加窗口按平面分派：线性 YUV 只能进 Esmart 窗口（`RkgDispCalcMpoAssign`、`RkgDispCalcMpoPlaneNeed`）。
- 用户态：NV12、YUY2 报叠加格式位与可显示格式位，可显示的共享视频表面按内核的扫描规则建分配
  （`pan_wddm_display.h`、`UmdPolicy.h`、`VideoResource.cpp`）。

## 组成

设计分四块，各有一节写在 [design.md](design.md)：

| 块 | 做什么 | 纯函数 |
|---|---|---|
| 格式表 | 分配格式 → Esmart 的格式描述 | `RkgDispCalcMpoYuvFormat` |
| 矩阵选择 | 平面颜色空间与输出色彩空间 → CSC 模式，或原因 | `RkgDispCalcMpoYuvCsc` |
| 写表 | 一个平面的 14 笔与裁剪后的几何 | `RkgDispCalcMpoYuvWrites` |
| 整块长度 | 平面在分配里占的字节数 | `RkgDispCalcMpoPlaneSpan` |

寄存器、格式码与对齐约束见 [platform.md](platform.md)；日志行、`gpudiag` 字段与原因串见 [reference.md](reference.md)；
单测与上板判据见 [testing.md](testing.md)。

## 边界

- Cluster 窗口的线性与 AFBC 写表归 [Cluster 窗口与 AFBC](../cluster-afbc/README.md)。Cluster 的 YUV 只在 AFBC
  解码器里可用，Windows 没有对应的分配格式，本模块不用。
- 池的槽位、层序与归属归[图层池](../layer-pool/README.md)。本模块只回答一层需要哪一类窗口，分到哪个槽由池与分派决定。
- 能力与逐平面核对的判序归[能力与配置核对](../caps-check/README.md)。本模块提供 YUV 的格式、矩阵与原因串。
- 每帧把写清单写进寄存器、换窗口与关窗的次序归[多平面翻页](../plane-flip/README.md)。
- 分配描述、色度起点与光圈段归显存管理，见[分配的记录](../../../kmd/memory/allocations/design.md)。
- 用户态的格式位、能力组与叠加颜色空间核对归[多平面叠加呈现](../../../d3d-umd/present/mpo-present/README.md)；
  可显示的共享视频表面归[共享资源](../../../d3d-umd/resources/shared-resources/design.md)与
  [视频格式](../../../video/d3d11-video/formats/design.md)。
- 寄存器与位的事实见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)的"Esmart 窗口的 YUV"一节。

## 代码位置

- 纯函数与写表：`driver/dispout_mpo_calc.c`；结构、掩码与原型：`driver/dispout_mpo.h`。
- 调用方：核对 `RkgDispMpoCheck3Body` 与翻页 `RkgDispMpoFlipPrepare`（`driver/dispout_mpo.c`）；能力 `RkgDispCalcMpoCaps`
  （`driver/dispout_mpo_calc.c`）。
- 单测：`hosttest_mpo` 的 `DSP-MPO-CHECK caps`（`test/disp/mpo_pool.c`）与 `DSP-MPO-YUV` 各节（`yuv format`、`yuv csc`、`yuv win`、`yuv check`、`yuv flip` 在 `test/disp/mpo_win.c`，`assign` 在 `test/disp/mpo_check.c`，`yuv board` 在 `test/disp/mpo_flip.c`；骨架 `test/hosttest_mpo.c`、共用头 `test/disp/hosttest_mpo.h`）；用户态单测在 `src/gallium/frontends/d3d10umd/common/` 的 `MpoPresent_test.cpp` 与
  `UmdPolicyResource_test.cpp`（骨架 `UmdPolicy_test.cpp`、共用头 `UmdPolicy_test_priv.h`）、`src/rockchip/vcore/VideoFormat_test.cpp`。
- 共用头：`src/panfrost/win32_umd_common/pan_wddm_display.h`（D3D 与 D3D12 两个用户态驱动共用）。
- 诊断：`tools/gpudiag.ps1` 的 `vop2` 子命令解出 Esmart 窗口的 YUV 字段，字段含义见
  [诊断工具的参考](../../../testing/helpers/diag-tools/reference.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内核侧呈现](../../present/README.md)（`DSP-PRES`）、[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[截屏与录屏](../../../d3d-umd/present/screen-capture/README.md)（`D3D-PRES-CAPT`）、[硬件翻转队列](../../scanout/hw-flip-queue/README.md)（`DSP-SCAN-HWFQ`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- `design.md`：格式表、矩阵选择、写表与整块长度，以及分派、翻页、用户态三处的入口和设计选择。
- `platform.md`：Esmart 的 YUV 寄存器、CSC 模式、格式码与对齐约束。
- `reference.md`：日志行、`gpudiag` 字段与原因串。
- `testing.md`：单测组名与覆盖、开发板判据。
