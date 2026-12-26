---
id: D11-FL-LIMIT
title: 必需能力自查
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/FlLimitCheck.h
  - mesa:src/gallium/frontends/d3d10umd/common/FlLimitCheck_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/X3Smoke.cpp
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/gallium/drivers/panfrost/pan_compute_caps.h
  - mesa:src/panfrost/lib/pan_format.c
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdCaps.h
  - mesa:src/gallium/targets/d3d10umd/d3d10_gdi.c
---
# 必需能力自查

打开适配器时按 11_0 与 11_1 的必需能力逐项核对，决定该档是否报告、建设备是否继续。核对分两级：`GetCaps` 时还没有屏，只做预核；`CreateDevice` 建屏之后做整套核对。

## 职责

- 负责：预核。按回退开关、D3D11.1 接口开关、软件屏、几何着色器与本进程上一次整套核对的结论，给出最高能报告的档。两个关闭开关的上限不在预核里，由 `HighestReportedFor` 在预核之后合成。
- 负责：整套核对。建屏之后按屏能力快照逐项核对 11_0 与 11_1 的必需能力，写快照行与每档结论行，结论存入本进程的缓存。
- 负责：缺省模式下整套核对不过时拒绝建设备，写原因（对象、项名、要求值与实际值）。
- 不负责：功能等级上报的取值本身（由 `D11-FL-REP` 与 `D11-F111-REP` 决定）；格式能力逐格回答（由 `D11-FL-FMT` 负责）。
- 依赖：`D11-FL-REP`（功能等级上报）。自查结果决定报告哪几档，两者一起在板上验证。

## 做法

- 纯逻辑在 `FlLimitCheck.h`：屏能力快照、预核 `PrecheckHighest`、整套核对 `CheckLevel` 与 `CheckAllLevels`、自查模式 `ModeFor`、最高档 `HighestReportedFor`、模式、最高档与报到的档一处求值的 `DecideLevels`（结论 `LevelDecision`，打开适配器时存进适配器，`GetCaps` 与 `CreateDevice` 只读它）与"建不建"的判定 `BuildVerdictFor`。单测 `FlLimitCheck_test.cpp` 注册为 `d3d10umd_fl_limit`。检查表共 16 项，含视口数 `vp`：11_0 与 11_1 都要求 `max_viewports` ≥ 16，panfrost 在 v10 且几何模拟开着时报 16，`RK_GS=0` 时报 1。
- 预核在 `Adapter.cpp` 的 `GetCaps`（类型 130、129 与 136）里调用，不建屏。129 的计算位与 136 的平铺资源档都按"11_0 报不报"的同一个判定回答。
- 整套核对在 `Device.cpp` 的 `CreateDevice` 建屏之后执行：自查模式不是 OFF（预核到 11_x）且运行时选中的等级恰为 11_0 或 11_1 时执行。每进程第一次核对写一行快照与每档一行结论，之后的设备只在最高通过档变化时写一行。
- 结论存入本进程的原子量（`X3Smoke.cpp`），之后的预核用它。
- 测试开关打开时，两级核对都只写日志：预核的结论不改变上报，整套核对不过也照建 11_x 设备（现有的计算、可读写资源与管线测试在软件屏或没有外壳与域阶段时也要 11_x 设备）。
- 缺省模式（没有测试开关、预核到 11_x）下，整套核对不过时 `CreateDevice` 回 `E_FAIL` 并写原因；先写进程缓存再判拒绝，同一进程随后再建时预核已降到通过的档。预核只到 10_x 时（软件屏、几何着色器关、回退开关）不核对、不写自查行。

检查表、预核输入与设计选择见 [design.md](design.md)；日志行的原文、字段次序与格式位掩码见 [reference.md](reference.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[绘制与管线扩展](../../pipeline/README.md)（`D11-PIPE`）
被依赖：[功能等级 11_1](../../fl11-1/README.md)（`D11-F111`）、[可选能力](../../optional/README.md)（`D11-OPT`）
<!-- docs-tree:deps:end -->
