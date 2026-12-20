---
id: D3D-PIPE
title: 管线与绘制
paths: []
---
# 管线与绘制

本模块把 D3D 的状态对象与绘制调用接到 gallium。四个小模块分工：[管线状态](state/README.md)管输入装配、视口、光栅化、深度模板与采样器，[多渲染目标与双源混合](mrt-dual-source/README.md)管帧缓冲、视图与混合，[多重采样](msaa/README.md)管采样数与解析，[查询](queries/README.md)管 8 种查询与谓词。

## 一次绘制从状态到提交

1. 建状态对象：各状态在建时翻译一次成 CSO。光栅化态建两份（单采样与多重采样），深度模板态最多三份（原状态、关模板、全关）（`Rasterizer.cpp`、`OutputMerger.cpp`）。
2. 绑渲染目标：`SetRenderTargets` 组装帧缓冲交给驱动，随后重选深度模板态与光栅化态的变体，并更新 `rasterizer` 常量缓冲。见[帧缓冲的组装](mrt-dual-source/design.md#帧缓冲的组装)。
3. 绑混合态：0 号目标读 SRC1 时重选像素着色器的双源变体（`pan_context.c`）。见[双源混合](mrt-dual-source/design.md#双源混合)。
4. 绘制前：解析不带几何着色器的流输出目标，绑输入布局与顶点缓冲，步长在此时补上（`Draw.cpp`）。
5. 提交：带索引的绘制把索引缓冲填进 `pipe_draw_info`；panfrost 在 `draw_vbo` 入口先查谓词，再发绘制描述符（`pan_cmdstream.c`）。
6. 谓词跳过：绘制与两种清除经过 gallium 的条件渲染；拷贝、解析与生成类在各自入口查（`Query.cpp`）。见[按谓词跳过绘制](queries/README.md#按谓词跳过绘制)。

## 四个小模块共用的数据与规则

| 共用项 | 内容 |
|---|---|
| 设备上的绑定池 | `Device` 存当前绑定与变体指针：图元拓扑、顶点与索引缓冲、四类状态对象（输入布局、光栅、深度模板、采样器）、帧缓冲、当前谓词（`State.h`）。混合态经 `SetBlendState` 直接绑到上下文，不存 `Device`（`OutputMerger.cpp`）。小模块之间靠它配合 |
| 建时翻译、绑时选变体 | 状态对象建时翻译；深度模板态按视图有没有模板分量、光栅化态按帧缓冲采样数、双源按混合态，在绑定时各选一份。见[管线状态的设计](state/design.md)、[双源混合](mrt-dual-source/design.md#双源混合) |
| 帧缓冲是变体的开关 | 三处变体都由 `SetRenderTargets` 触发重选：深度模板、光栅化采样数、`rasterizer` 常量缓冲的采样数（`OutputMerger.cpp`） |
| 谓词与统计的口径 | 被谓词跳过的绘制不计入管线统计；遮挡查询与管线统计共用一条硬件通道，见[查询 › 已知限制](queries/design.md#已知限制)（`pan_cmdstream.c`） |

- 采样数一条线：资源按 `SampleDesc.Count` 建，帧缓冲取第一个颜色缓冲的采样数，光栅化态与混合着色器跟着它选。见[多重采样 › 支持范围](msaa/README.md#支持范围)。
- 几何着色器：本模块只经[着色器翻译](../shader-translation/README.md)把 GS 字节码翻成 NIR；模拟执行与流输出在[几何着色器与流输出](../gs-so/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [管线状态](state/README.md)（`D3D-PIPE-STATE`）：输入布局、光栅化、混合、深度模板和采样器状态。
- [多渲染目标与双源混合](mrt-dual-source/README.md)（`D3D-PIPE-MRT`）：多个渲染目标各自混合；第二个颜色输出参与混合。
- [多重采样](msaa/README.md)（`D3D-PIPE-MSAA`）：4x、8x、16x 多重采样与解析。
- [查询](queries/README.md)（`D3D-PIPE-QRY`）：事件、遮挡计数、遮挡谓词、时间戳、管线统计等 8 种查询，按谓词跳过绘制。
<!-- docs-tree:end -->
