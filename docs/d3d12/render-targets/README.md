---
id: D12-RT
title: 渲染目标与渲染通道
paths: []
---
# 渲染目标与渲染通道

渲染目标绑定、渲染通道推断、清除与丢弃、多重采样解析、纹理屏障都是同一类约束。这类约束来自分块渲染对资源状态的要求。渲染通道推断给出通道的起止、加载与存储。整视图的清除先记为待清，并入下一个渲染通道的 `LOAD_OP_CLEAR`，不能并入时在通道之外单独执行；渲染目标与深度模板纹理的整子资源丢弃按清零处理，同样经这条路。`ResolveSubresource` 与 `ResolveSubresourceRegion` 在渲染通道之外经 `vk_meta` 解析，命令列表 Blt 的解析一路走同一个后端项。本驱动不做通道末的解析附件：PanVK 的解析附件同样在结束通道之后由 `vk_meta` 另画一遍 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_cmd_meta.c:647-762]、[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:3786-3788]，没有带宽收益，且 D3D12 的解析调用在通道开始之后才出现。纹理屏障把资源转到下一处要用的状态。

共用数据：纹理屏障的布局与[纹理与格式](../textures/README.md)的布局共用。渲染目标的格式与多重采样描述来自[图形管线状态](../gfx-pipelines/README.md)。

边界：绘制命令归[绘制、拷贝与 Bundle](../draw/README.md)；纹理资源与视图归[纹理与格式](../textures/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [渲染目标绑定](rt-binding/README.md)（`D12-RT-BIND`）：从 CPU 侧堆取 RTV、DSV 绑定渲染目标。
- [渲染通道推断](pass-inference/README.md)（`D12-RT-PASS`）：分块渲染要推断渲染通道的起止、加载与存储；解析在通道结束之后单独执行。
- [清除与丢弃](clears/README.md)（`D12-RT-CLEAR`）：渲染目标与深度模板的清除（带矩形）；DiscardResource。
- [多重采样解析](resolve/README.md)（`D12-RT-RSLV`）：整体与按区域解析，平均、最小、最大三种方式。
- [纹理屏障](texture-barriers/README.md)（`D12-RT-TBAR`）：纹理状态转换、别名屏障与拆分屏障。
<!-- docs-tree:end -->
