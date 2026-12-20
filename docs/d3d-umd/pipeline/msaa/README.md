---
id: D3D-PIPE-MSAA
title: 多重采样
paths:
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/Rasterizer.cpp
  - mesa:src/gallium/frontends/d3d10umd/OutputMerger.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/gallium/drivers/panfrost/pan_resource.c
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_blit.c
  - mesa:src/gallium/drivers/panfrost/pan_job.c
  - mesa:src/gallium/drivers/panfrost/pan_device.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_context.c
---
# 多重采样

D3D 的多重采样渲染目标在 Mali 上按硬件的采样样式工作。资源按采样数建，绘制时按帧缓冲的采样数换光栅化态，解析经过 GPU blit。

## 职责

- 按 `SampleDesc.Count` 建多重采样资源，`nr_samples` 与 `nr_storage_samples` 取同一个值（`Resource.cpp`）。
- 绘制前按帧缓冲的采样数在光栅化态的两份变体之间选一份（`Rasterizer.cpp`）。
- 把混合态里的采样掩码交给驱动（`OutputMerger.cpp`）。
- 发起解析：源多采样、目标单采样的 blit（`Resource.cpp`）。
- 呈现：多重采样的窗口后备缓冲先解析进驱动自己的一份线性中转分配再交帧，见 [blit 交换链 › 多重采样的后备缓冲](../../present/blt-swapchain/design.md#d3d-pres-blt-msaa-多重采样的后备缓冲)。
- 不管：采样档与格式能力的查询（见[格式能力](../../resources/formats/README.md)）；资源创建、映射与解析入口的细节（见[资源与上传](../../resources/resources-upload/README.md)）；光栅化态其余字段（见[管线状态](../state/design.md)）；帧缓冲组装与目标个数（见[多渲染目标与双源混合](../mrt-dual-source/README.md)）；多重采样下的遮挡计数与管线统计（见[查询](../queries/README.md)）。

## 支持范围

| 项 | 范围 | 依据 |
|---|---|---|
| 设备档 | 只有 10.1 设备报告多重采样能力 | `Device.cpp` |
| 采样数 | 2 的幂，且驱动对该格式该采样数能当渲染目标或深度模板目标时可用。G610 上 2 采样被拒，可用 4、8、16；16x 未上板 | `Device.cpp`、`pan_screen.c` |
| 采样位置 | 4x、8x、16x 的位置与 D3D 标准样式逐点相同 | [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_samples.c:65-109][参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_sample_positions.c:23-59] |
| 解析 | 源多采样、目标单采样。`ResolveFormat` 翻不出或掩码为 0 时跳过并记一行 | `Resource.cpp` |
| 共享资源 | 多重采样资源不经过共享分配路径，退回设备分配 | `Resource.cpp` |

- 采样档的判定规则（族内取交集、只能当采样视图的深度视图返回 0）见[格式能力](../../resources/formats/README.md)。

## 平台事实

### Mali-G610 的多重采样

| 事实 | 后果 | 依据 |
|---|---|---|
| 帧缓冲的采样数取第一个有纹理的颜色缓冲，没有时取深度模板的 | 一个帧缓冲只有一个采样数，混合目标必须同采样数 | [参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_framebuffer.c:220-253] |
| 多重采样资源不用 AFBC 与 AFRC | 多重采样目标没有带宽压缩 | `pan_resource.c` |
| 校验和按每像素字节数乘采样数判定，超过 4 字节就关 | 多重采样目标没有 CRC 校验 | `pan_resource.c` |

- tile 上限与采样数上限的公式见[格式能力](../../resources/formats/platform.md)。

### panfrost 怎样消费采样数

| 事实 | 后果 | 依据 |
|---|---|---|
| 采样掩码只在光栅化态带多重采样时下发，否则恒为 `0xFFFF` | 单采样目标上 `SetBlendState` 的采样掩码不起作用 | `pan_csf.c` |
| 逐采样着色只在最小采样数大于 1、用了混合着色器，或着色器自己要求时打开 | D3D 前端不设最小采样数，普通多重采样绘制按每像素着色 | `pan_csf.c` |
| 混合态的 `AlphaToCoverageEnable` 直接进混合态，并让着色器被认为改覆盖率 | 多重采样下覆盖率按 alpha 抖动 | `OutputMerger.cpp`、`pan_csf.c` |
| 解析由 `u_blitter` 的解析着色器做：源采样数大于 1、目标只有 1 个采样时取平均 | 解析结果是各采样的平均，不是取某一个采样 | [参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/util/u_blitter.c:999-1024] |
| 解析是 GPU 上的 blit，排在上下文时间线上，不做 CPU 屏障 | 解析后的读回由运行时自己排同步 | `pan_blit.c` |

- 多重采样帧缓冲上的遮挡计数口径见[查询](../queries/README.md)。

## 日志

| 日志 | 含义 | 代码 |
|---|---|---|
| `CreateResource #N: multisampled <格式> <宽>x<高> array=… samples=… quality=0x… BindFlags=0x…` | 建了一个多重采样资源。前 8 条，之后每 256 条一条。行末带 `(CENTER pattern asked, standard pattern used)` 时，应用要中心样式，按标准样式建了 | `Resource.cpp` |
| `CreateResource #N: shared/primary falls back to device alloc: … samples=…` | 要共享或主表面的多重采样资源退回设备分配 | `Resource.cpp` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[资源与格式](../../resources/README.md)（`D3D-RES`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[几何着色器与流输出](../../gs-so/README.md)（`D3D-GSSO`）、[计算着色器](../../../d3d11/compute/README.md)（`D11-CS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：采样数从资源到 tile 的完整链路、光栅化变体、采样掩码、解析。
- [testing.md](testing.md)：探针项、板上测试与验证记录。
