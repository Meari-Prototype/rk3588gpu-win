---
id: D11-F111-TIR
title: 与目标无关的光栅化
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Rasterizer.cpp
  - mesa:src/gallium/frontends/d3d10umd/OutputMerger.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp
  - mesa:src/gallium/drivers/panfrost/pan_context.h
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/drivers/panfrost/pan_fs_coverage.h
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_job.c
---
# 与目标无关的光栅化

绘制可按强制采样数 1、4、8、16 光栅化：1 可配任意采样数的渲染目标，4、8、16 配单采样渲染目标或只绑的可读写资源。

## 职责

- 负责：11.1 光栅状态的强制采样数的收与拒：收 0、1、4、8、16，2 与其余值拒；软件屏（softpipe / llvmpipe）上没有 panfrost 的强制采样数入口，大于 1 的取值拒绝。取值记在光栅状态上，大于 0 时交驱动侧填帧缓冲描述符的 `force_samples`。强制采样数大于 1 或帧缓冲多重采样时绑多重采样变体。
- 负责：不绑渲染目标与深度模板视图时的无附件帧缓冲：各等级都交该等级的最大渲染目标尺寸（10_x 为 8192，11_x 为 16384）、1 层，采样数取强制采样数（0 按 1）。软件屏同样装这块帧缓冲；片元执行器不提供覆盖，该项由探针记 SKIP。
- 负责：强制采样数不为 0 又绑了深度模板视图或开了深度测试的未定义组合：照画，每进程写一行。
- 不负责：光栅状态其余 10 个字段与多重采样目标的光栅化变体，归 [D3D 用户态驱动](../../../d3d-umd/loading/d3d11-1/README.md)（`D3D-LOAD-D111`）与光栅状态的既有实现。
- 不负责：可读写资源视图、绑定与计数器，归[可读写资源](../../uav/README.md)（`D11-UAV`）和[各阶段的可读写资源](../uav-all-stages/README.md)（`D11-F111-UAVS`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | `ForcedSampleCountVerdictFor`：取值与是否软件屏到收/拒的判定；`ForceSampleCountDepthConflictFor`：不为 0 且绑 DSV 或开深度测试的未定义组合；`RasterizerUsesMultisampleVariant`：绑哪一份光栅变体；`NoAttachmentSamplesFor`、`NoAttachmentFramebufferExtentFor`：无附件帧缓冲的采样数与宽高；`Is11PipelineLevel`：11_0 与 11_1 的等级判定；`SoftwareRasterRejectFor`：软件屏上做不到的两种光栅化，只用于写日志 |
| `.../d3d10umd/Rasterizer.cpp` | `CreateRasterizerState11_1`：判定、拒绝日志与 `E_OUTOFMEMORY`、把取值记到光栅状态、panfrost 屏上大于 0 时记到两个变体；`BindRasterizerState`：按 `RasterizerUsesMultisampleVariant` 选变体，换光栅状态后查一次未定义组合；`SetRasterizerState`：先同步无附件帧缓冲的采样数 |
| 同目录 `OutputMerger.cpp` | `FramebufferApplyNoAttachmentShape`：没有附件时的宽高、层数与采样数；`OutputMergerSyncNoAttachmentSamples`：换光栅状态后采样数变了才重交帧缓冲；`SetRenderTargets`：软件屏上多重采样目标只写日志；`OutputMergerNoteForceSamplesDepth`：未定义组合的日志（每进程一行），由 `BindDepthStencilState` 与 `BindRasterizerState` 调用 |
| 同目录 `State.h` | `RasterizerState::forced_sample_count`、`DepthStencilState::test_enabled`（深度或模板测试是否开着） |
| `.../d3d10umd/common/UmdPolicyCaps_test.cpp` | 第 21 组 `ForcedSampleCount` 逐值、软件屏、真实输入、与深度模板的组合、绑哪一份变体、无附件帧缓冲的采样数与宽高；第 32 组 `Is11PipelineLevel` 逐值 |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_context.h` | `struct panfrost_rasterizer_head`（光栅 CSO 开头两个成员，`force_samples` 紧跟 `base`）、`panfrost_context::rasterizer_force_samples`、私有入口 `panfrost_rasterizer_set_force_samples` |
| 同目录 `pan_context.c` | 入口：只收 0、1、4、8、16，其余按 0 记并写一行；写进光栅 CSO；绑定光栅状态时取到上下文 |
| 同目录 `pan_fs_coverage.h`、`pan_csf.c` | `pan_fs_dcd_sample_mask`：强制采样数下 SampleMask 进绘制描述符的取法；`csf_emit_draw_state` 调用它 |
| `.../panfrost/pan_job.h`、`pan_job.c` | `panfrost_batch::force_samples` / `force_samples_set`；提交时填 `pan_fb_info::force_samples`（1 配单采样目标归 0），线平滑与强制采样数同时出现时以强制采样数为准并记一行 |
| `.../panfrost/pan_cmdstream.c` | `panfrost_compatible_batch_state`：本批取值，同批不同取值换批，空批次可复位；`emit_fbd`：按描述符的图样选采样位置表，每种取值记一行 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/Rasterizer.cpp` | `CreateRasterizerState11_1` 建完 CSO 后调私有入口（`D3D10UMD_HAVE_PANFROST` 下、panfrost 屏上，大于 0 的取值两个变体都记） |

## 测试

- 单测 `d3d10umd_umd_policy`：`ForcedSampleCount` 取 0～17 与 `0xFFFFFFFF` 逐值；panfrost 屏上只收 0、1、4、8、16，软件屏上只收 0 与 1；dwm 实际送的 1 两种屏都收；与深度模板视图、深度测试的四种组合逐值；`RasterizerUsesMultisampleVariant` 用开发板上的 4 配 1 个采样、1 配 4 倍目标、dwm 的 1 配单采样目标，以及采样数 0、3、7、32；`NoAttachmentSamplesFor` 与 `NoAttachmentFramebufferExtentFor` 对等级 0～8 与表外值逐值；`Is11PipelineLevel` 与 `SoftwareRasterRejectFor` 同前。命令与结果见 [testing.md](testing.md)。
- ARM64 用户态驱动的增量构建：新增代码 0 警告（`pan_cmdstream.c` 本次未重编，增量 0 条）；其余告警都落在 `pan_cmdstream.c` 的编译单元（含 `pan_cmdstream.h` 等头）里，均为基线既有。三个 panfrost 架构变体各一段，末尾都是 `7 warnings generated.`。
- 上板判据见探针 `fl11probe -f111` 的 `tir_cov`、`uavonly_fsc`、`fsc1_msaa` 三项。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 取值表、前端的判定与记录、无附件帧缓冲的形态与范围计算，`[推断]` 第 3 条的核对，设计选择 |
| [reference.md](reference.md) | 强制采样数的取值与日志行、未定义组合的日志行 |
| [testing.md](testing.md) | 单元测试的分组与命令、电脑上的整链与探针结果、开发板判据 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
