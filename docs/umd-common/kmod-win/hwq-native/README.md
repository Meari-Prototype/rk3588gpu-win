---
id: UMC-KMOD-HWQ
title: 硬件队列与原生栅栏
paths:
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_priv.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_fence.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_kmt.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/PresentHwq.h
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
---
# 硬件队列与原生栅栏

上级：[kmod Windows 后端](../README.md)。

系统为适配器打开硬件调度时，kmod 后端为每个组（WDDM 上下文）建一个硬件队列：建上下文带 `HwQueueSupported`，提交与 GPU 侧等待、信号都经这个队列，D3D 用户态驱动的呈现也排在它上面。系统没有打开硬件调度时，所有调用与没有这部分代码时相同。

两条路径的能力发现方式不同：Vulkan 与 OpenCL 直接调用 `D3DKMT`，在打开 kmod 设备时查询 `HwSchEnabled`；D3D 用户态驱动经运行时回调，按第一次建上下文的结果探测。两条路径之后的队列、提交、等待与拆除相同。

## 职责

- 能力发现：按适配器判断系统是否打开了硬件调度，结果每设备保存一次。见 [design.md](design.md#UMC-KMOD-HWQ-CAPS%20能力发现)。
- 上下文与队列：打开时建上下文带 `HwQueueSupported`，建成后建一个硬件队列；组拆除时先拆队列再拆上下文。见 [design.md](design.md#UMC-KMOD-HWQ-CTX%20建上下文与硬件队列)。
- 提交：打开时每条命令流一次经队列提交，进度值单调递增；未打开时一次上下文提交。见 [design.md](design.md#UMC-KMOD-HWQ-SUBMIT%20经硬件队列提交)。
- GPU 侧等待与信号：打开时排在组队列上；CPU 侧等待与分页栅栏不变。见 [design.md](design.md#UMC-KMOD-HWQ-SYNC%20GPU%20侧等待与信号)。
- 呈现：打开时按回调可用性选 `pfnSubmitPresentToHwQueueCb`、`pfnSubmitPresentBltToHwQueueCb`，两者都不可用或返回失败时改用 `pfnPresentCb`。Blt、Flip 与合成三条呈现路都用 DXGI 回调表里带 `pDXGIContext` 的两项，设备回调表的同名两项不用。见 [design.md](design.md#UMC-KMOD-HWQ-PRESENT%20呈现)。
- 拆除：组先拆队列、后拆上下文，栅栏由各自所有者拆除；失败处理见 [design.md](design.md#UMC-KMOD-HWQ-TEARDOWN%20拆除顺序)。

## 边界

| 不管什么 | 归谁管 |
|---|---|
| 组的私有数据 `RKG_CTX_PRIV`、提交私有数据 `RKG_SUB_PRIV` 的字段与内核侧校验 | [上下文与提交私有数据](../../../kmd/uapi/submit-private-data/README.md) |
| 硬件队列在内核里的建毁、CS 队列号的分配、进度栅栏的写值与完成中断 | [硬件上下文与硬件队列](../../../kmd/hw-scheduling/hw-queues/README.md)、[硬件队列提交与进度栅栏](../../../kmd/hw-scheduling/hwq-submit/README.md) |
| 建组、拆组、一次提交流的组装、组状态与 tiler heap | [任务提交](../submission/README.md) |
| 监视栅栏原语、VM 时间线、分页栅栏、CPU 等待与超时 | [同步](../sync/README.md) |
| 分配、GPU 地址、驻留 | [设备与显存](../device-memory/README.md) |
| 原生栅栏（WDDM 3.2） | 不在本模块 |

## 代码位置

| 内容 | 位置 |
|---|---|
| 能力查询、设备上的状态 | `src/panfrost/lib/kmod/pan_wddm_kmod.c`、`pan_wddm_kmod_priv.h` |
| 建上下文、建队列、拆除、提交 | `src/panfrost/lib/kmod/pan_wddm_kmod_submit.c` |
| GPU 侧等待与信号、CPU 等进度栅栏 | `src/panfrost/lib/kmod/pan_wddm_fence.c`、`pan_wddm_fence.h` |
| 传输表的新入口与回调侧实现 | `src/panfrost/lib/kmod/pan_wddm_xport.h`、`pan_wddm_xport_kmt.c`、`pan_wddm_xport_d3dddi.c` |
| 回调表与 `D3DDDICB_*` 结构的誊写 | `src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c` 头部 |
| D3D 用户态驱动的呈现在回调之间的选择 | `src/gallium/frontends/d3d10umd/d3d11/PresentHwq.h` 的 `SelectPresentHwqCallback`（纯函数）、`DxgiFns.cpp` 的 `PresentHwqCb`（调用与日志） |

## 本目录的文件

- [design.md](design.md)：两条路径的调用序列、能力发现、选择逻辑、拆除顺序与设计选择。
- [reference.md](reference.md)：用到的 WDDM 结构、字段、回调、返回码与日志行。
- [testing.md](testing.md)：单测文件与用例、运行方法、覆盖与未覆盖的项、上板核对项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[用户态接口](../../../kmd/uapi/README.md)（`KMD-UAPI`）
被依赖：[rusticl Windows 移植](../../../compute/rusticl-win/README.md)（`CMP-RCL`）、[Gallium 后端与同步](../../../d3d-umd/gallium/README.md)（`D3D-GAL`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）、[加载与适配器](../../../d3d9/loading/README.md)（`D9-LOAD`）、[Vulkan 设备与内存](../../../vulkan/device-memory/README.md)（`VK-DEV`）、[设备枚举](../../../vulkan/device-memory/enumeration/README.md)（`VK-DEV-ENUM`）、[显存与地址映射](../../../vulkan/device-memory/memory/README.md)（`VK-DEV-MEM`）、[同步对象](../../../vulkan/device-memory/sync/README.md)（`VK-DEV-SYNC`）
<!-- docs-tree:deps:end -->
