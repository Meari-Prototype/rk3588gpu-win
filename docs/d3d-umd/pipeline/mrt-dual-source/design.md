# 多渲染目标与双源混合的设计

本文件写多渲染目标与双源混合的工作原理、流程、设计选择。

## 概述

`SetRenderTargets` 每次重建帧缓冲，绑定时按帧缓冲的采样数与深度附件选状态变体。D3D 的混合态译成 8 个目标的混合描述；当 0 号目标的混合读片元着色器的第二个颜色输出（`o1`）时，驱动按双源编译像素着色器。

## 帧缓冲的组装

`SetRenderTargets` 每次重建帧缓冲（`OutputMerger.cpp`）。

1. 逐个渲染目标视图取表面，复制进 `pipe_framebuffer_state::cbufs`；视图为空或没有纹理的槽不占个数。
2. 深度模板视图按同样方式填进 `zsbuf`。
3. 宽高取所有已绑表面的最小值，D3D 规定它们相同。
4. 交给驱动，再按新的帧缓冲重选深度模板态与光栅化态的变体，并更新 `"rasterizer"` 常量缓冲里的采样数。

- 第 4 步是延迟绑定的另一头：状态对象先记在 `Device` 上，帧缓冲变了才决定绑哪份（`State.h`）。

## 渲染目标视图与深度模板视图

- 视图内嵌一个 `pipe_surface`：格式、mip 层、首尾数组层，其余字段为 0（`OutputMerger.cpp`）。
- 格式翻译的口径分两种：深度模板视图按深度口径（第二个参数为真），渲染目标视图按颜色口径。
- 视图建好后登记到资源的视图链上，交换链轮换缓冲身份时要靠它重指。
- 渲染目标视图不能建在缓冲上。拒绝时返回 `E_OUTOFMEMORY`：运行时对建对象入口只收 `E_OUTOFMEMORY` 与设备移除码（见 [D3D 运行时 › 建对象入口的错误码](../../../external/d3d-runtime/README.md#建对象入口的错误码)），本路径用前者（`OutputMerger.cpp`）。

## 清除

- 颜色清除先按表面格式转换：纯整数格式逐通道钳到 int 或 uint 范围，NaN 归 0；浮点格式原样（`OutputMerger.cpp`）。
- 深度模板清除按 `Flags` 的两位分别清深度与模板。
- 两者都经过 `clear_render_target` 与 `clear_depth_stencil`，区域是整张表面。

## 多目标混合

- D3D10 的描述只给一套方程：8 个目标共用 `SrcBlend`、`DestBlend` 与两种运算，各自的 `BlendEnable` 与写掩码不同 [SDK: um/d3d10umddi.h:1391-1407]。前端把方程复制到 8 个目标；开关或写掩码不一致时置 `independent_blend_enable`（`OutputMerger.cpp`）。
- D3D10.1 的描述逐目标给方程，`IndependentBlendEnable` 原样传 [SDK: um/d3d10umddi.h:1829-1834]（`OutputMerger.cpp`）。
- `max_rt` 固定填 7，即"最大目标下标"（`OutputMerger.cpp`）。
- 为什么填 7：建混合态时不知道这次会绑几个目标。panfrost 只为前 `max_rt + 1` 个目标计算混合信息，其余目标按"不写"发射（`pan_cmdstream.c`）。
- 单目标绘制的行为不受影响：panfrost 读混合信息时按实际绑定的目标数过滤。

## 双源混合

### D3D 的语义与前端

- D3D 的 `SRC1_COLOR`、`INV_SRC1_COLOR`、`SRC1_ALPHA`、`INV_SRC1_ALPHA` 四个因子取片元着色器的第二个颜色输出，即 `o1` [SDK: um/d3d10umddi.h:1362-1365]。
- 前端把四个因子原样译成 `PIPE_BLENDFACTOR_SRC1_*`（`OutputMerger.cpp`）。
- 驱动没有报告双源能力时，这四个因子退成 ZERO 与 ONE，并记一行不支持。
- 能力取自屏幕，与功能等级无关，10.0 与 10.1 设备都按它取值（`Device.cpp`）。

### 从 `o1` 到 src1 的链路

| 步 | 做什么 | 代码 |
|---|---|---|
| 1 | 片元着色器的 `o1` 声明成 TGSI 的 `COLOR[1]` | `ShaderTGSI.c` |
| 2 | `tgsi_to_nir` 把 `COLOR[1]` 落成普通的 `FRAG_RESULT_DATA1`。TGSI 不带双源信息，这一步写死 `dual_src_blend = false` | `tgsi_to_nir.c` |
| 3 | panfrost 建着色器时记下 `tgsi_color1`：TGSI 来的片元着色器且写了 `DATA1` | `pan_shader.c` |
| 4 | 选变体时判 `dual_src_blend`：`tgsi_color1`、绑着的混合态 0 号目标开混合、四个因子里有 SRC1 | `pan_shader.c` |
| 5 | 变体里把 `DATA1` 的写入改成 `DATA0` 加 `dual_source_blend_index = 1`，并清掉 `DATA1` 位 | `pan_shader.c` |
| 6 | 后端见到 `dual_source_blend_index` 才把第二个输出放进 src1 寄存器，混合着色器按 1 号源读 | `pan_context.h` |
| 7 | 混合着色器的 src1 类型取自片元着色器的 `blend_src1_type` | `pan_context.c` |

- 因子判据用 gallium 的通用函数：四个因子里出现 `SRC1_*` 即视为双源 [参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_dual_blend.h:15-24]。逻辑运算开着、或 0 号目标没开混合时不视为双源，这两条由 panfrost 自己加（`pan_shader.c`）。
- 第 5 步之后 `DATA1` 不再是渲染目标，命令流里的目标掩码只剩 0 号。

### 变体随混合态重选

- 先绑着色器、后绑混合态，或反过来，结果都对：变体在编译时读当前的混合态（`pan_shader.c`）。
- 绑混合态时，如果片元着色器是 `tgsi_color1` 且当前变体的判据与新混合态不一致，就重选变体；变体真换了才置着色器与栈大小的脏位（`pan_context.c`）。
- 混合态不读 SRC1 时，二进制与改动之前相同：多出来的只是一个不进的判断（`pan_shader.c`）。

### 边界

- 只有 0 号目标读 SRC1 才选双源变体。只有 1 号目标读 SRC1 时不选，混合着色器读到的 src1 是空的 [推断]。
- 没写第二个颜色输出、或混合态不读 SRC1 的绘制，经过的还是原来的路径。
- 用计算着色器模拟几何着色器时，输出经流输出缓冲转发，不经这条链路（见[几何着色器加流输出](../../gs-so/gs-with-so/README.md)）。

## 依赖的原因

本模块没有划分微模块，四个主题共用 `OutputMerger.cpp` 与 `Device` 上的帧缓冲、视图链，彼此之间不算依赖。

依赖 [panfrost 的 Windows 后端](../../gallium/panfrost-win/README.md)（`D3D-GAL-PANF`）的屏与 CSO：双源的目标个数取自屏幕能力，帧缓冲与混合态最终要建成 panfrost 的 CSO。当屏与 CSO 还没有建起来时，双源能力取不到，混合态也无法创建。因此本模块的双源判据与多目标混合按该模块给出的屏与 CSO 做；缺了它，这两项无法在开发板上验证。

本模块不依赖其他中模块：帧缓冲、视图与混合态都由本模块组装，采样数与混合因子的翻译在各模块自己的入口完成，缺了它们时本模块仍能绑单采样目标与单目标混合。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `max_rt` 固定填 7 | 当建混合态时还不知道会绑几个目标，panfrost 只按 `max_rt` 计算混合信息。因此固定填最大下标 7，让 8 个目标都能算混合 | 绑定时按目标数重建混合态 | `pan_cmdstream.c` |
| 双源靠混合态进片元着色器的变体 key | 当只用混合态判据就能确定双源时，改动只落在驱动、不动共用的 `tgsi_to_nir`。因此把 0 号目标读 SRC1 作为变体 key，符合 gallium 约定 | 改 `tgsi_to_nir` 让它从 TGSI 判双源 | `pan_shader.c` |
| 变体在绑混合态时重选 | 当先绑着色器、后绑混合态时也要得到正确变体。因此在绑混合态时按判据变化重选，只在判据变了才动 | 每次绘制都重选 | `pan_context.c` |
| 视图的清除经过 gallium 的 `clear_*` | gallium 的驱动自己会挑渲染或 blit 的路径。因此前端只调 `clear_*`，不自己发绘制 | 前端自己发绘制 | `OutputMerger.cpp` |
