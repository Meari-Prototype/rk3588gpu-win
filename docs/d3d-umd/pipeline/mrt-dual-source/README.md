---
id: D3D-PIPE-MRT
title: 多渲染目标与双源混合
paths:
  - mesa:src/gallium/frontends/d3d10umd/OutputMerger.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/drivers/panfrost/pan_shader.c
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_blend_cso.c
  - mesa:src/panfrost/lib/pan_blend.c
---
# 多渲染目标与双源混合

一次绘制可以绑多个渲染目标，每个目标有自己的混合；片元着色器的第二个颜色输出可以作为第一个目标的混合源。

## 职责

- 组装帧缓冲：把渲染目标视图与深度模板视图挂进 `pipe_framebuffer_state`，计算宽高，交给驱动。
- 渲染目标视图与深度模板视图的创建、销毁、清除。
- 把 D3D 的混合态译成 8 个渲染目标的混合描述，填上 `max_rt`，让驱动为每个目标计算混合。
- 识别双源混合：片元着色器写第二个颜色输出、且第一个目标的混合读它时，让驱动按双源编译。
- 不管：混合因子与写掩码的逐字段翻译（见[管线状态](../state/design.md)）；多重采样的资源、解析与能力（见[多重采样](../msaa/README.md)）；交换链缓冲的身份轮换（见[flip 与合成交换链](../../present/flip-swapchain/README.md)）；着色器翻译（见[着色器模型 4.0 与 4.1](../../shader-translation/sm4/README.md)）。

## 支持范围

| 项 | 范围 | 依据 |
|---|---|---|
| 渲染目标个数 | 8 个，D3D 的上限；panfrost 也最多报告 8 个 | [SDK: um/d3d10umddi.h:1390][参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_props.h:101-113] |
| 每个目标的混合 | 各目标可以不同；D3D10 的描述只能给一套方程，10.1 的描述逐目标给 | [SDK: um/d3d10umddi.h:1391-1407、1829-1834] |
| 双源的目标 | 只有 0 号目标。第二个颜色输出只接到 0 号目标 | `pan_shader.c` |
| 双源的格式 | 不限。双源一定经过混合着色器，不查定点混合的格式表 | `pan_context.c` |
| 双源的采样数 | 混合着色器按帧缓冲的采样数编译；支持几倍采样见[多重采样](../msaa/README.md) | `pan_context.c`、`pan_blend_cso.c` |

## 平台事实

### panfrost 的混合实现

| 事实 | 后果 | 依据 |
|---|---|---|
| 定点混合不收 `SRC1_COLOR` 与 `SRC1_ALPHA` 两种因子（含取反）。浮点格式的定点混合只收 ZERO、ONE、`SRC_ALPHA`、`INV_SRC_ALPHA` | 双源混合一定经过混合着色器 | [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_blend.c:25-43、65-91] |
| 定点混合还要求目标格式在可混合表里；不在表里的格式也经过混合着色器 | 格式不可混合不影响双源 | `pan_context.c` |
| 混合着色器按目标各建一份，键含格式、两个源类型、目标号、逻辑运算、采样数、方程与 `alpha_to_one` | 同一方程在不同格式或不同采样数下是不同着色器 | `pan_blend_cso.c` |
| 混合着色器缓存每个设备一份，访问时加锁。Windows 上用 `simple_mtx`，不用 pthread | 多线程绑混合态不冲突 | `pan_blend_cso.c` |
| 混合着色器在驱动里编成 Mali 二进制，放进 64 字节对齐的池 | 第一次用到某个组合时有编译开销 | `pan_blend_cso.c` |
| 第二个源放在 r4 到 r7 | 混合着色器按 1 号源读它 | `bifrost_compile.c`；[参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/bifrost/bi_ra.c:445] |
| src1 的类型取自片元着色器的 `blend_src1_type` | src1 的类型随着色器输出而定 | `pan_context.c` |
| 混合描述符按实际绑定的目标数发射；没绑缓冲或方程被关的目标发"关" | 绑几个目标就发几份 | `pan_cmdstream.c` |
| 最多 8 个渲染目标，与 D3D 的上限相同 | 前端不用截断目标数 | [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_props.h:101-113] |
| 屏幕能力报告 1 个双源目标 | 前端因此不拒 SRC1 因子 | `pan_screen.c` |
| 混合着色器只在 Bifrost 及之后的架构上用，且不用在完全不透明的方程上 | Mali-G610 是 Valhall，经过混合着色器 | `pan_blend_cso.c` |
| 目标的写掩码为 0，或逻辑运算为 NOOP 时，该目标的混合按"关"处理 | 不写这个目标，也不读它的原值 | `pan_cmdstream.c` |

## 代码位置

下表前三行的位置都相对于 `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/`。

| 文件 | 内容 |
|---|---|
| `OutputMerger.cpp` | 视图的创建与清除、`SetRenderTargets`、混合态的 8 个目标与 `max_rt` |
| `State.h` | `RenderTargetView`、`DepthStencilView`、`BlendState`；`Device::fb` 与双源能力 |
| `Device.cpp` | 从屏幕能力取双源目标个数 |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_shader.c` | 双源变体的判据与 lowering |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_context.c` | 混合态换绑时重选双源变体；按目标取混合着色器 |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_cmdstream.c` | 混合态的 CSO、每个目标的混合描述符 |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_blend_cso.c` | 混合着色器的缓存、键与编译 |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/pan_blend.c` | 定点混合的因子与方程支持判定 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与格式](../../resources/README.md)（`D3D-RES`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[几何着色器与流输出](../../gs-so/README.md)（`D3D-GSSO`）、[计算着色器](../../../d3d11/compute/README.md)（`D11-CS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：帧缓冲组装、视图、多目标混合、双源的完整链路。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。
