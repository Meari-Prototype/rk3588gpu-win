# 多重采样的设计

本文件写 D3D 的采样数怎样传到 GPU 的采样样式、tile 与解析，以及有关的并发规则与设计选择。

## 概述

采样数从资源的 `SampleDesc.Count` 一路传到帧缓冲、光栅化态变体、tile 与混合着色器。解析是源多采样、目标单采样的 GPU blit。

## 采样数从资源到 tile

1. 建资源时把 `SampleDesc.Count` 同时写进 `nr_samples` 与 `nr_storage_samples`（`Resource.cpp`）。
2. 建资源前按格式、目标与采样数查询屏幕能力；不支持时返回 `E_OUTOFMEMORY`。
3. panfrost 把采样数写进图像属性，布局按采样数排（`pan_resource.c`）。
4. 绘制时帧缓冲的采样数由 `util_framebuffer_get_num_samples` 计算：取第一个有纹理的颜色缓冲的，没有时取深度模板的 [参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_framebuffer.c:220-253]。
5. 这个数进 `pan_fb_info::nr_samples`，每个颜色、深度、模板视图另记自己的 `nr_samples`（`pan_job.c`）。
6. 同一次提交里按每像素字节数乘采样数选 tile 大小；超过预算时关流水线。
7. 采样样式按采样数取：1 采样单采样、4x 旋转栅格、8x 与 16x 用 D3D 栅格 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/lib/pan_desc.h:227-248]。

- 采样位置的表在设备初始化时上载到 GPU 内存（`pan_device.c`；[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_samples.c:136-141]）。着色器要采样位置时，驱动按当前采样样式给出表里的偏移（`pan_cmdstream.c`）。

## 光栅化态的两份变体

1. 建光栅化态时建两份，只差 `multisample` 一个字段：`0` 给单采样目标，`1` 给多重采样目标（`Rasterizer.cpp`）。
2. 绑定光栅化态时看当前帧缓冲的采样数，大于 1 用 `1` 那份。
3. 10.0 设备只建一份。
4. `MultisampleEnable` 不参与翻译。10.1 起它只管线段抗锯齿，多重采样目标上的三角形恒按多重采样光栅化。

## 采样掩码与逐采样着色

- 采样掩码随 `SetBlendState` 下发，D3D 把它放在混合态里（`OutputMerger.cpp`）。
- panfrost 只在光栅化态带多重采样时用它，否则恒发 `0xFFFF`（`pan_csf.c`）。
- `AlphaToCoverageEnable` 翻成混合态的 `alpha_to_coverage`，再让着色器被认为改覆盖率。
- 逐采样着色在三种情况打开：最小采样数大于 1、用了混合着色器、着色器自己要求。
- D3D 前端不调 `set_min_samples`，这个钩子由 panfrost 提供（`pan_context.c`）。最小采样数保持 0，普通多重采样绘制因此按每像素着色，只有混合着色器或着色器要求时按采样着色。

## 解析

1. `ResolveSubresource` 拆出子资源号，按 `ResolveFormat` 翻成 pipe 格式，掩码取格式的全部通道（`Resource.cpp`）。
2. 格式翻不出或掩码为 0 时跳过，记一行 `unsupported ResolveFormat`。
3. 其余交给 `pipe->blit`。
4. panfrost 的 blit 先做格式合法化，再调 `u_blitter`，前后各冲一次批次（`pan_blit.c`）。
5. 源采样数大于 1、目标只有 1 个采样、且不是整数类型时，`u_blitter` 用取平均的解析着色器 [参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_blitter.c:999-1024]。
6. 解析是 GPU 上的绘制，排在上下文时间线上，不做 CPU 屏障。

## 依赖的原因

本模块没有划分微模块，采样数从资源、帧缓冲到 tile 与解析经过一条链，各节之间不算依赖。

依赖 [格式能力](../../resources/formats/README.md)（`D3D-RES-FMT`）的采样档的查询结果：建多重采样资源前查询屏幕能力，某格式在某采样数下能否当渲染目标或深度模板目标由该模块给出。当这个查询还没有实现时，本模块无从判断建不建资源。因此本模块按该模块的采样档建资源，非 2 的幂与不可用的档返回 0 档；缺了它，多重采样资源与解析无法在开发板上验证。

依赖 [panfrost 的 Windows 后端](../../gallium/panfrost-win/README.md)（`D3D-GAL-PANF`）的屏与 CSO：采样样式由屏的能力决定，光栅化态的两份变体与多重采样下的混合着色器都要建成 panfrost 的 CSO。当屏还没有建起来时，采样样式取不到，着色器也无法创建。因此本模块按该模块给出的屏与 CSO 做；缺了它，变体切换与多重采样下的混合无法在开发板上验证。

对 [多渲染目标与双源混合](../mrt-dual-source/README.md)（`D3D-PIPE-MRT`）的依赖未确认：上板测试的多重采样帧缓冲由该模块组装，本模块只读帧缓冲的采样数。是否算依赖未确认。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 光栅化态建两份，绑定时选 | 当建状态时还不知道会绑几个采样的目标，单采样路径不多绑东西。因此建两份只差 `multisample` 的 CSO，绑定时按采样数选 | 绑定时重建光栅化态 | `Rasterizer.cpp` |
| 中心采样样式按标准样式建资源 | 当应用请求中心采样样式时，Mali 的光栅化做不到全部采样落在像素中心。因此按标准样式建，行末记一行 | 拒绝建资源，让应用失败 | `Resource.cpp` |
| 解析复用 `u_blitter` 的解析着色器 | `u_blitter` 已有解析着色器与格式合法化。因此解析直接经过 blit，不写专用路径 | 自己写解析着色器与全屏绘制 | [参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_blitter.c:999-1024] |
| 采样档按族取交集 | 当逐族核对格式能力时，同族的格式与采样数能力一致。因此运行时逐族核对，规则见 [D3D 运行时 › 建设备后的格式校验](../../../external/d3d-runtime/README.md#建设备后的格式校验) | 每个格式各自给出结果 | `Device.cpp` |
| 采样数只收 2 的幂 | 当运行时查询 2 到 31 的全部档、而驱动只支持 2 的幂时，其余档没有可用布局。因此非 2 的幂返回 0 档 | 支持任意采样数 | `Device.cpp` |

## 已知限制

- 16x 只按公式计算可用，未上板。
- 多重采样目标没有 AFBC、AFRC 与 CRC 校验，带宽高于单采样目标（`pan_resource.c`）。
- 采样数越大 tile 越小，片元着色的并行度随之下降 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_desc.c:504-529]。
- 中心采样样式不支持，按标准样式建（`Resource.cpp`）。
- 多重采样资源不能经过共享分配（`Resource.cpp`）。
