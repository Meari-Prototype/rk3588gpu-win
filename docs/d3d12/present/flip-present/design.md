# 翻页呈现的设计

本文件写命令列表表的 `pfnPresent` 与设备核心表的 `pfnGetPresentPrivateDriverDataSize` 两项：装表位置、呈现的入参、判定次序与拒绝、映射层交来的 Blt 呈现（拷贝模板的登记与线性中转资源）、三个出参的取值、分配与上下文及硬件队列的取法、同步间隔与撕裂的核对、私有数据大小为 0 的原因、日志节奏与设计选择。

上级：[flip 呈现](README.md)。接口字段与日志行的原文见 [reference.md](reference.md)。运行时与内核一侧的规则见 [platform.md](platform.md)。

## 概述

D3D12 的交换链只有翻页模型 [推断]：应用把每帧的画面渲染进交换链缓冲，运行时把这一帧交给驱动的 `pfnPresent`，驱动把源分配、目的分配（如果有）与命令队列的上下文填进三个出参；运行时不看返回值，只按出参把这一帧交给 dxgkrnl。dwm 取走各窗口的内容合成后，帧由内核的 flip 路径上屏。

翻页呈现在呈现入口里不录 GPU 命令，`AddedGpuWork` 为假。像素已由应用提交的命令写进交换链缓冲，呈现入口只把这批分配的句柄与上下文交出去；内核的 flip 帧进来时不写 DMA、也不生成 GPU 命令（[flip 类 Present](../../../display/present/flip-present/README.md)，`DSP-PRES-FLIP`）。

映射层（D3D9On12、D3D11On12）把应用的窗口呈现交成 Blt 呈现（`Flags` 的 `Blt` 位，`VidPnSourceID` 为 `0xFFFFFFFF`，开发板实测），源是应用的普通纹理。这一路见下文"Blt 呈现"：先保证队列的上下文登记了拷贝模板，源不是可显示资源时在运行时交来的命令列表里把源拷进线性中转资源，`AddedGpuWork` 为真。

呈现用的私有数据也不读：内核的 flip 帧不生成 GPU 命令，没有要用私有数据描述的工作，因此 `pfnGetPresentPrivateDriverDataSize` 回 0。

## 入口与装表

两项都装在呈现区，区函数 `d3d12_ddi_area_present`（`src/panfrost/d3d12/d3d12_present_area.c`）是十个区里最后调用的一区。

| 表 | 槽 | 项 | 原型 |
|---|---|---|---|
| 设备核心表 | 81 | `pfnGetPresentPrivateDriverDataSize` | `PFND3D12DDI_GET_PRESENT_PRIVATE_DRIVER_DATA_SIZE` [SDK: um/d3d12umddi.h:1792] |
| 命令列表表 | 19 | `pfnPresent` | `PFND3D12DDI_PRESENT_0051`，三个出参里的两个可为空 [SDK: um/d3d12umddi.h:7250-7251] |

命令列表表的槽 18 是 `pfnBlt`，它归本模块的 Blt 部分，实现在 `d3d12_present.c` 的 `d3d12_present_blt`（见[DXGI 函数表](../dxgi-ddi/design.md)的"命令列表的 Blt"）。呈现区只判表指针非空后装这两项，不改 DXGI 表的项。

两个入口的声明与定义都写 `APIENTRY`（x86 上是 `__stdcall`）。

## 呈现的入参

`D3D12DDIARG_PRESENT_0001` 的字段与用途 [SDK: um/d3d12umddi.h:1630-1644]：

| 字段 | 用途 |
|---|---|
| `phSurfacesToPresent`、`SurfacesToPresent` | 判定：数组非空、面数为 1；第 0 个面是源面 |
| `phSurfacesToPresent[0].hSurface`、`SubResourceIndex` | 判定：句柄解引用成资源对象，对象须是建出的可显示资源，子资源须为 0 |
| `hDstResource`、`DstSubResourceIndex` | 判定：非空时按源面的四条同样核对目的面 |
| `Flags` | 核对 `AllowTearing`（位 4，0x10）[SDK: um/dxgiddi.h:64-76]；每一位与保留位只进详细行 |
| `FlipInterval` | 核对取值 0～5 [SDK: um/dxgiddi.h:50-60]；表外值写一行原因、原样留给运行时与内核；不改写、不覆盖 |
| `VidPnSourceID` | 原样进日志；未初始化是 `D3DDDI_ID_UNINITIALIZED` [SDK: shared/d3dukmdt.h:1111] |
| `pDirtyRects`、`DirtyRects` | 只进详细行；本驱动不按脏矩形裁剪，不读数组内容 |
| `PrivateDriverDataSize` | 只进日志与日志签名；`pPrivateDriverData` 不读 |
| `OptimizeForComposition` | 只进详细行 |

D3D12 的 DDI 没有窗口句柄：运行时的呈现回调按面与队列决定交给内核什么。

## 判定次序与拒绝

判定分四处：入口参数、命令列表、队列与面。

| 次序 | 条件 | 拒绝的原因 |
|---|---|---|
| 1 | `out_present` 非空 | 三个出参无处可写 |
| 2 | `pArgs` 非空 | 没有入参 |
| 3 | 命令列表在录制态 | 未建出、Bundle、已关闭的列表，以及出错态按转换表拒绝 |
| 4 | `hCommandQueue` 是建出的队列 | 句柄为空或对象没有建出 |
| 5 | `phSurfacesToPresent` 非空 | 没有面数组 |
| 6 | `SurfacesToPresent` 不为 0 | 没有面可呈现 |
| 7 | `SurfacesToPresent` 为 1 | 立体呈现（2 个面），原因行写出面数与两个面句柄 |
| 8 | 源句柄非空 | 没有源面 |
| 9 | 源资源建出 | 资源对象没有建出 |
| 10 | 源是可显示资源（只对翻页呈现；Blt 呈现见下文"Blt 呈现"） | 不是交换链缓冲，没有可扫描的分配 |
| 11 | 源有核心层分配句柄 | 所在堆没有分配 |
| 12 | 源子资源为 0 | 一个资源只有一条分配 |
| 13 | 目的资源建出 | `hDstResource` 非空时核对 |
| 14 | 目的是可显示资源 | 同上 |
| 15 | 目的有核心层分配句柄 | 同上 |
| 16 | 目的子资源为 0 | 同上 |
| 17 | 队列的呈现句柄可读 | 后端缺席、返回失败或输出为空 |

第 3 条由录制入口的公共解析 `d3d12_cmd_list_recording_target` 判定并写原因，Bundle 与已关闭的列表在这里被拒；这两条没有可报的列表错误，入口不再报。第 17 条的原因由 `d3d12_queue_present_handles` 与其后端写出，入口再写一行包含返回码的原因。

第 5～16 条由纯函数 `d3d12_present_check`（`src/panfrost/d3d12/d3d12_present_rules.h`）按上表次序判定，只有第一个不合格的条件被回答。入口按回答写一行原因：对象、字段与取值。同一原因只写第一次，之后只计数（`D3D12_LOG_ONCE`）。

不满足第 5～17 条时，三个出参保持零值，入口经 `d3d12_cmd_list_backend_failed` 把 `E_INVALIDARG` 或后端返回的码报告给运行时。列表据此进入出错态，提交时整批拒绝。

`pfnPresent` 没有返回值。出参写错时运行时会把错的分配句柄交给内核，因此每次调用先把三个出参清零，拒绝时不改它们。

## Blt 呈现

`PFND3D12DDI_PRESENT_0051` 的说明是"copies content from source allocations to a primary surface (and sometimes to off-screen system memory allocations)" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_present_0051.md]。映射层交给运行时的源是应用的普通纹理：D3D9On12 只在无类型格式、多重采样、系统内存或要换红蓝通道时先拷进普通后备资源，其余情况直接交应用的资源 [参考: ext-src/ms-d3d9on12/D3D9On12/src/9on12SwapChain.cpp:60-178]；D3D12TranslationLayer 把源转到 `PRESENT` 状态、多重采样的源先解析 [参考: ext-src/D3D12TranslationLayer/src/ImmediateContext.cpp:5718-5798]。运行时照样交给驱动。

内核的 Blt 类呈现由登记过的拷贝程序在应用自己的上下文上执行（[blit 与颜色填充类 Present](../../../display/present/blt-present/design.md) 的"每帧 GPU 拷贝路线"）：没有登记的普通上下文上回 `STATUS_NOT_SUPPORTED`；源与目的的宽高、行距与格式取自分配的表面记录（资源级私有数据 `RKG_SURF_PRIV`），拷贝程序按线性内存读源。

### 判定次序

`Flags` 带 `Blt` 位时，纯函数 `d3d12_present_check_route` 按下面的次序判，第一条命中即按它处理：

| 次序 | 条件 | 处理 |
|---|---|---|
| 1 | 面数组为空、面数不为 1、源句柄为空、源没有建出 | 照翻页呈现的原因拒绝 |
| 2 | 源是可显示资源 | 照翻页呈现的路径交出它的分配（分配句柄非 0、子资源为 0 两条照判） |
| 3 | 源不是二维纹理 | 拒绝：`the blt source is not a 2D texture` |
| 4 | 源格式不在中转格式表里（下表） | 拒绝：`the blt source format cannot be copied by the kernel copy program` |
| 5 | 源子资源不小于 mip 级数 × 数组层数 | 拒绝：`the blt source sub-resource is out of range` |
| 6 | 其余（线性、AFBC、分块、放置于偏移非 0、多重采样） | 拷进队列的中转资源，交出中转资源的分配 |

- 目的（`hDstResource` 非空时）照翻页呈现的四条判。
- 线性、独占分配的源也走中转：内核按分配的表面记录取宽高、行距与格式，普通纹理的分配没有这份记录（只有可显示资源与带有效头部的共享资源有），不经中转时内核拒绝这一帧。
- 多重采样的源按平均解析拷进中转资源，写一次原因：映射层正常在交给运行时之前已解析，D3D12 一侧不做多重采样呈现。
- 拒绝的原因行写出 `Flags`、源资源的 `ResourceType`、`Format`、`SampleDesc.Count`、`MipLevels`、`DepthOrArraySize` 与 `SubResourceIndex`。`is not a displayable resource` 一行只在翻页呈现里出现。

中转格式表（源格式按内存序归到内核拷贝程序认的族，内核按两块表面的格式选普通、红蓝交换或 10 位转换模板）：

| 源格式 | 中转资源格式 |
|---|---|
| `B8G8R8A8_UNORM`（87）、`B8G8R8X8_UNORM`（88） | `B8G8R8A8_UNORM`（87） |
| `B8G8R8A8_UNORM_SRGB`（91）、`B8G8R8X8_UNORM_SRGB`（93） | `B8G8R8A8_UNORM_SRGB`（91） |
| `R8G8B8A8_UNORM`（28） | 28 |
| `R8G8B8A8_UNORM_SRGB`（29） | 29 |
| `R10G10B10A2_UNORM`（24） | 24 |
| 其余（含无类型格式与 `R16G16B16A16_FLOAT`） | 拒绝 |

`B8G8R8X8` 归到 `B8G8R8A8`：两者内存序相同，X 通道在窗口合成里不用。`_SRGB` 保持 `_SRGB`：逐位拷贝，不换色彩空间。

### 拷贝模板的登记

- 拷贝程序（三个计算着色器变体、`SHADER_PROGRAM` 与 `LOCAL_STORAGE` 描述符、三段模板流）与 D3D 用户态驱动共用 `src/panfrost/present_kit/pan_present_kit.c`：编译、排版与登记载荷（`RKG_PRESENT_BLT_REG` 第 2 版）是同一份代码，模板流与参数块契约见 [blit 交换链](../../../d3d-umd/present/blt-swapchain/design.md) 的"编译与上载"与"模板流与登记"两节。
- D3D12 一侧的分配：第一次 Blt 呈现时先由 `pan_present_kit_compile` 核 GPU 架构与 CSIF、编译三个变体，成功之后才在内部逻辑设备上申请一块 16 KiB、可执行、CPU 回写映射的内部 BO，由 `pan_present_kit_layout` 写入，再写回 CPU 缓存（`panvk_d3d12_present_kit.c`）。BO 由 kmod 驻留，随拆逻辑设备释放；那时队列都已拆掉，内核不会再 `CALL` 进这段地址。编译一类失败（架构、CSIF、编译，输入每次相同）之后这台设备不再重建；结构或 BO 申请失败（内存不足）不置失败标记，下一帧再建。
- 登记：经 kmod 的组 Escape（`pan_wddm_kmod_group_present_blt_register`，`Escape 0xC41`，`hContext` 是队列的内核上下文）登记给这条队列的上下文。这就是呈现出参里的 `hContext`。是否已登记只按队列记（`d3d12_present_staging.c` 的表里的 `registered`），同一队列登记成功之后不再调后端；PanVK 一侧不按组号去重：拆掉的队列的组号可能被新建的队列复用，按组号去重会把新的上下文当成已登记。内核对同一上下文的再次登记覆盖旧副本。
- 登记失败（拷贝程序建不成或内核拒绝）：仍然交出这一帧，不报命令列表错误，原因只写第一次（写出队列与 Escape 的 `status`）；内核对没有登记的上下文回 `STATUS_NOT_SUPPORTED`，只丢这一帧。下一帧再试。不报错误的原因：`pfnPresent` 没有返回值 [SDK: um/d3d12umddi.h:7250]，向运行时报告错误的唯一途径是命令列表的错误回调，开发板上运行时随后把设备当作移除（首次 `Present` 回 `0x80004005`，之后的绘制回 `0x88760827`）。
- 锁：设备的 `present_kit_lock` 只在读写拷贝程序指针、失败标记与各队列的中转资源表时持有。建拷贝程序（申请 BO）、发 Escape、建与拆中转资源（`pfnAllocateCb`、`pfnDeallocateCb`）与查提交点都在锁外做：这几步经运行时的回调，持锁调用会与运行时自己的锁互等（例如另一线程在运行时的锁里拆队列，拆队列要取同一把锁）。两条队列同时第一次呈现时可能各建一套拷贝程序，后装上的一套在锁外拆掉。

上下文能否登记的结论：

| 调度方式 | 登记落在哪 | 结论 |
|---|---|---|
| 软件调度 | 队列的内核上下文（组），普通上下文 | 能登记：内核只收普通上下文，组上下文是普通上下文（`driver/ddi.c` 的 `RkgDxgkPresentStub`） |
| 硬件调度 | 同一个上下文；硬件队列是这个上下文的队列 | 能登记：登记按上下文存，`DxgkDdiPresent` 按 `hContext` 取登记；呈现的 DMA 随后经 `SubmitCommandToHwQueue` 交给应用的硬件队列，内核对这一路的放行规则见 [blit 与颜色填充类 Present](../../../display/present/blt-present/design.md) 的"提交与放行"。D3D12 的运行时自己按出参的 `hHwQueues` 交帧，D3D 用户态驱动在硬件调度下的已知限制（交 `pfnPresentCb` 时帧被丢弃）不在这条路上 [推断]；未上板验证 |

### 中转资源

- 每条命令队列一张表，按（格式、宽、高）缓存至多 4 份（`d3d12_present_staging.c`，`D3D12_PRESENT_STAGING_SLOTS`）：D3D12 的 DDI 不给窗口句柄，按队列分；D3D12TranslationLayer 的中转资源按窗口缓存 [参考: ext-src/D3D12TranslationLayer/src/ImmediateContext.cpp:5855-5879]。同一条队列上可能有几条交换链交替呈现（D3D9 的附加交换链、D3D11 的多个窗口），只缓存一份时每帧建一份、释放一份。
- 建法：线性、行距 256 字节对齐、单 mip 单层单采样的二维纹理，借可显示资源的线性计划算行距、大小与表面描述（同一份 `RkgSurfValidate` 自核），资源级私有数据只有 56 字节的 `RKG_SURF_PRIV`（不带共享描述块），`MiscFlags` 0、分配私有标志 0（不可显示、不共享）、不置 `PRIMARY`。堆是驱动自己建的堆（运行时堆句柄为空，由 kmod 驻留）：默认池、CPU 不可见、`Flags` 只有 `NON_RT_DS_TEXTURES`，`ByteSize` 按 64 KiB 取整。图像按显式线性修饰符与计划行距建在偏移 0，建成后核行距。
- 内核记录表面：没有运行时资源的分配是设备分配（`DXGK_CREATEALLOCATIONFLAGS` 全 0 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_createallocation.md 的 Flags]），内核驱动对私有数据以 `RKG_SURF_PRIV` 魔数开头的设备分配同样核对并记录表面（[分配](../../../kmd/memory/allocations/design.md)）。D3D12 运行时对 `hResource` 为空的 `pfnAllocateCb` 是否把资源级私有数据交给内核驱动未查到原文 [推断]，开发板判据核内核日志。
- 复用：表里有格式与宽高都相同的一份就复用；没有时建一份，表满时把最久没用的一份换下。
- 释放：换下时记下队列的下一个提交点（`d3d12_queue_last_point` + 1，在提交锁内读），之后每次取中转资源时经后端表的 `queue_point_done` 按 0 超时查，完成（或设备已移除）才释放；读完成点失败时留着，写一次原因。这个点完成说明内核已读完被换下那份，依据是三条（内核不按上下文串行，下一节）：下一个提交点就是这次 `pfnPresent` 所在列表的提交（下一条前提）；带 Blt 呈现的列表置了三流模式（下一节），这次提交一定有子队列 0 的流，它在子队列 0 的环上排在被换下那份最后一次的 Blt 之后；提交点的信号等齐这次提交的各条流（开硬件调度时信号发在组的最后一条硬件队列上，先等其余各队列走到各自最近一次提交的进度，`src/panfrost/lib/kmod/pan_wddm_fence.c` 的 `fence_hwq_signal_objects`；各点的信号在同一条硬件队列上按序执行）。三流模式之前，纯计算的呈现列表不出子队列 0 的流，提交点可能先于旧的 Blt 完成（查 D3D9On12 的 tri 组屏上晚一帧的问题时核过）。
- 前提：同一条队列上的两次 `pfnPresent` 不并发，前一次的命令列表与呈现都已交出之后才有下一次，列表录完由运行时紧接着交出 [推断]。换下时读的"下一个提交点"因此排在被换下那份的最后一次使用之后，并且就是带呈现的那次提交；呈现与它的列表提交之间若插进一张不带呈现、不出子队列 0 流的列表，提交点可能提前完成，那时要改成等"换下之后第一次带呈现的提交"。
- 拆队列：后端已等到最后一个提交点（或设备已移除）时全部释放；等待超时（`DXGI_ERROR_WAIT_TIMEOUT`，队列已不再完成）时 GPU 可能仍在读，留下不放（随进程退出回收），写一行 `they are not released`。
- 拷贝：先录一道全屏障，再由 `cmd_copy_image` 把源的那个子资源整块拷进中转资源（多重采样用 `cmd_resolve_image`），录进运行时交来的这张命令列表，`AddedGpuWork` 为真。次序见下一节。像素经下一个作业开头环序言的缓存写回对内核写的模板流可见。
- 中转资源不带 `ALLOW_RENDER_TARGET`：解析一路（`vk_meta_resolve_image2`）把目的当颜色附件渲染，PanVK 对带 `TRANSFER_DST` 用途的颜色图像自动补上 `COLOR_ATTACHMENT`（`src/panfrost/vulkan/panvk_image.c` 的用途调整），而本驱动建的纹理都带 `TRANSFER_SRC` 与 `TRANSFER_DST`（`d3d12_layout_rules.h`）。
- 取不到中转资源（建堆或图像失败，例如显存不足）：三个出参保持零值，不报命令列表错误，原因只写一次（`no staging for source`），表里已有的几份保持不变，不移除设备。屏障或拷贝的录制失败时命令缓冲已不能执行，照旧经命令列表的错误回调报后端的码。
- 建立、换下与释放各写一行，前 8 次逐条，之后每 64 次写一行（行尾带第几次）。

### 执行次序

内核不按上下文串行执行。依据：

- 软件调度：`DxgkDdiSubmitCommand` 进 `RkgWddmSubmit`（`driver/submit.c`），一次提交里的每个子队列项建一个作业，挂到组里该子队列自己的待发表，各自推进自己的环（`RkgQueuePushLocked`）。内核不在作业之间加跨环的等待；作业指令序列末尾的 `WAIT(all)` 只等本环的 scoreboard（[命令环与门铃](../../../kmd/scheduling/rings/design.md) 的"作业指令序列"）。完成按提交次序报（退役表按序推进），执行不按序。
- 硬件调度：每次提交只有一个子队列项（`driver/hwq_calc.c` 的 `RkgHwqSubmitCheck`，[硬件队列提交](../../../kmd/hw-scheduling/hwq-submit/design.md)），同样各环各自执行。
- 内核写的 Blt 是登记时 `QueueIndex`（0，PanVK 的顶点与分块子队列）环上的一个作业（`driver/dispout_pblt.c` 写 `Queues[0].QueueIndex`）。PanVK 的一次提交按子队列 0、1（片段）、2（计算）各成一个作业。

因此"同一队列按序"只对同一个子队列的环成立，跨子队列的次序要由用户态的屏障给出。PanVK 的屏障是：源子队列等本子队列的 scoreboard 后把自己的同步对象加 1，目的子队列等源子队列的同步对象到达那一点（`src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` 的 `panvk_per_arch(emit_barrier)`）。子队列 0 的这一点在它环上更早的作业（含内核的 Blt）之后执行。本驱动靠两道全屏障加命令缓冲的三流模式保证次序：

| 位置 | 屏障 | 保证什么 |
|---|---|---|
| 拷进中转资源之前（`d3d12_present.c` 的 `present_blt_stage`） | 源 `ALL_COMMANDS` 与 `MEMORY_WRITE`，目的 `ALL_COMMANDS` 与 `MEMORY_READ \| MEMORY_WRITE` | 拷贝所在的子队列等子队列 0 走过上一帧的 Blt，本帧的拷贝不会盖掉上一帧 Blt 还在读的中转资源；应用写源的渲染（子队列 1）也已完成 |
| 命令列表关闭时（`d3d12_cmd_list.c` 的关闭，每张列表都录） | 源 `ALL_COMMANDS` 与 `MEMORY_WRITE`，目的 `ALL_COMMANDS \| HOST` 与 `MEMORY_READ \| MEMORY_WRITE \| HOST_READ` | 子队列 0 的最后一个作业等子队列 1、2 写完；内核的 Blt 排在子队列 0 的这个作业之后，读到的是拷完的中转资源。源直接交出（可显示资源）时，写源的渲染所在的列表同样在关闭时录这道屏障 |

两道屏障都要真正落到子队列 0 上才管用。PanVK 对没有图形工作的命令缓冲做了单流优化：屏障的源侧只留本命令缓冲录过命令的子队列（`panvk_cmd_query_ts.h` 的 `panvk_barrier_src_subqueue_gate`），对空的子队列 0、1 的等待并进 pending（`panvk_barrier_dst_can_defer`），结尾仍空着的子队列不发结束指令（`panvk_cs_stream_needs_end`）、留下的 pending 直接丢掉，理由是"没有本命令缓冲的工作会消费它们"。这一条对 Blt 呈现不成立：内核随后在子队列 0 的环上接着跑 Blt，消费的正是这些等待。只有呈现录的屏障与拷贝的列表（D3D9On12 的 tri 组就是）于是不出子队列 0 的流，内核的 Blt 与计算子队列上的中转拷贝赛跑，读到上一帧，屏上稳定晚一帧而读回正确（主机单测 D12-PVK-DEV 的"blt present command list streams"按 CS 编码解出了各子队列的流与等待）。

因此 `pfnPresent` 的 Blt 分支一进来先调后端的 `cmd_present_order`（`d3d12_present.c` 的 `present_blt_order`），把这张命令缓冲切到三流模式（PanVK 命令缓冲的 `state.force_all_streams`，`panvk_d3d12_internal_cmd_present_order`）：此后上面三个判据回到"每个命令缓冲固定三条流"的取值，切的那一刻子队列 0、1 上已推迟的等待当场落地。拷贝前的屏障、拷贝与关闭时的屏障都按三条流录：子队列 0 一定出流，等齐计算（中转拷贝）与片元（之前的渲染）；拷贝也等片元子队列走过之前列表的渲染。经中转与源直接交出两条路都切；调用失败只写一行原因、不报运行时（与登记失败同一口径）。影响面只限带 Blt 呈现的列表，Vulkan 驱动与其余 D3D12 列表照旧单流。

不变式：每张交给内核之前的命令列表都在关闭时录上面第二道全屏障，带 Blt 呈现的列表另在呈现之前置三流模式；去掉或缩小其中任何一项时，Blt 呈现要在 `pfnPresent` 里自己补出"子队列 0 等齐计算与片元"的那一道。

## 三个出参

三个结构都由运行时提供；表结构是 0051 版 [SDK: um/d3d12umddi.h:7226-7248]。

### 分配与 GPU 工作

| 字段 | 取值 | 说明 |
|---|---|---|
| `BroadcastSrcAllocation[0]` | 源资源所在堆的核心层分配句柄；Blt 呈现经中转时是中转资源的 | 资源本身不持有分配；一条资源只有它所在堆的那一条分配 |
| `BroadcastSrcAllocation[1..64]` | 0 | 数组长 `D3DDDI_MAX_BROADCAST_CONTEXT + 1`，即 65 项 [SDK: shared/d3dukmdt.h:2072]；本驱动只写第 0 项 |
| `BroadcastDstAllocation[0]` | 目的资源所在堆的分配句柄 | 只在 `hDstResource` 非空时写；为空时整项为 0 |
| `BroadcastDstAllocation[1..64]` | 0 | 同上 |
| `AddedGpuWork` | 源经中转资源时 `TRUE`，其余 `FALSE` | 只有 Blt 呈现经中转时在这张命令列表里录了拷贝 |
| `BackBufferMultiplicity` | 1 | 一次呈现只有一个缓冲 [推断] |
| `SyncIntervalOverrideValid` | `FALSE` | 不覆盖同步间隔；撕裂由运行时按内核能力决定 |
| `SyncIntervalOverride` | `DXGI_DDI_FLIP_INTERVAL_IMMEDIATE`（0） | 前一项为假时运行时不看它，写 0 与清零相同 |

目的资源非空时驱动不另录拷贝，交出两个分配，由内核的 blit 与颜色填充类呈现按两个分配执行拷贝（[blit 与颜色填充类 Present](../../../display/present/blt-present/README.md)，`DSP-PRES-BLT`）。内核只在普通（应用）上下文先经 Escape `0xC41` 登记过拷贝模板时执行，没有登记时回 `STATUS_NOT_SUPPORTED`（内核原因串 `blt/fill on a non-null context without a present blt registration`）。`Flags` 带 `Blt` 位的呈现都先登记（见"Blt 呈现"）；运行时对 D3D12 的翻页模型交换链会不会交 `hDstResource` 尚未见过：上板看 `pfnPresent:` 全参数行里 `dst=` 是否非 0。

分配句柄取自 `d3d12_resource_allocation`（`src/panfrost/d3d12/d3d12_resource.c`）：资源建出时返回它所在堆的 `d3d12_heap_allocation`，否则返回 0。可显示资源的分配在 `pfnCreateHeapAndResource` 里随资源建出（[可显示资源](../displayable/README.md)），因此收下时句柄非 0。

### 上下文

| 字段 | 取值 | 说明 |
|---|---|---|
| `hContext` | 命令队列的运行时上下文句柄 | 队列的内核上下文在 dxgkrnl 里登记的运行时上下文；呈现排在已提交的渲染之后 |
| `BroadcastContextCount` | 0 | 本驱动一个队列只有一个上下文，句柄写在 `hContext` |
| `BroadcastContext[]` | 0 | 不写数组 |

`out_contexts` 为空时不写它。

### 硬件队列

| 条件 | `BroadcastQueueCount` | `hHwQueues[0]` |
|---|---|---|
| 队列有硬件队列，句柄非 0 | 1 | 该句柄 |
| 队列没有硬件队列 | 0 | 0 |
| 后端说有、句柄为 0 | 0 | 0 |

`out_hwqueues` 为空时不写它。第 3 种情况另写一行原因：句柄 0 交给内核不能作为队列使用。

## 同步间隔与撕裂

运行时的 `Present(SyncInterval, Flags)` 换成 DDI 的 `FlipInterval` 与 `Flags`：间隔 0～4 对应 `IMMEDIATE`～`FOUR`，`DXGI_PRESENT_ALLOW_TEARING`（0x200）换成 `Flags.AllowTearing`（0x10）[SDK: shared/dxgi.h:1791；um/dxgiddi.h:64-76]。撕裂要两侧一起：间隔 `IMMEDIATE` 且置了 `AllowTearing`；头文件把 `IMMEDIATE_ALLOW_TEARING`（5）描述为"等价于 IMMEDIATE 加上 API 的 ALLOW_TEARING 标志" [SDK: um/dxgiddi.h:54-57]。

| `FlipInterval` | 收下与否 | 驱动的做法 |
|---|---|---|
| 0～5（`IMMEDIATE`～`IMMEDIATE_ALLOW_TEARING`） | 收下 | 原值进日志，不改写 |
| 6 及以上、`0xFFFFFFFF` | 收下 | 写一行原因；原值留给运行时与内核，本驱动不覆盖（`SyncIntervalOverrideValid=0`） |

- 表外值不拒绝：`pfnPresent` 没有返回值，拒绝一帧会让应用停在一幅画面上。也不改成 `ONE` 交下：改值只能经 `SyncIntervalOverrideValid`/`SyncIntervalOverride` 两个字段（[SDK: um/d3d12umddi.h:7226-7235]），本驱动不覆盖同步间隔，运行时与内核按原值处理。原因行写出间隔的原值、`Flags` 与 `AllowTearing`、命令列表、队列、源与第几次呈现。
- `Flags.AllowTearing` 与 `IMMEDIATE_ALLOW_TEARING` 两侧不一致时写一行：置了撕裂位而间隔不是 5，或间隔是 5 而没有置撕裂位。两处都不改写，间隔不覆盖（`SyncIntervalOverrideValid` 为假），标志原样留在入参里。同一原因只写第一次。表外间隔不判不一致。纯函数在表外值时把间隔记成 `ONE`，只作撕裂判定与日志取名的占位，不交给运行时。
- 本驱动不判断撕裂能不能出现在屏上：允许不允许由运行时按 `DXGI_FEATURE_PRESENT_ALLOW_TEARING` 回答，画面是否真的撕裂取决于 dwm 的直接翻转与内核的翻页路径（[platform.md](platform.md)）。D3D12 的 DDI 里没有查内核能力这一项。
- 其余的 `Flags` 位（`Blt`、`Flip`、`PreferRight`、`TemporaryMono`、`AllowFlexibleRefresh`、`NoScanoutTransform`）与保留位只进详细行：D3D12 的翻页模型呈现没有对应的做法，按它们改写会让运行时的路径变掉。

## 立体呈现

`SurfacesToPresent` 为 2 是两个面（左右眼）：D3D12 的运行时只建单眼交换链，本驱动一次也只呈现一个面，因此拒绝 [推断]。原因行写出对象、字段与取值：面数（`SurfacesToPresent=2`）、两个面句柄（`surfaces[0]`、`surfaces[1]`）与命令队列；三个出参保持零值，命令列表记一次 `E_INVALIDARG`。面数为 3 及以上同样拒绝，数组里没有第 2 项可读，只写面数。

## 脏矩形与 OptimizeForComposition

`pDirtyRects`、`DirtyRects` 来自 `Present1` 的 `DXGI_PRESENT_PARAMETERS`（`DirtyRectsCount` 与 `pDirtyRects`）[SDK: shared/dxgi1_2.h:1282-1289]，`OptimizeForComposition` 对应运行时交给内核的 `bOptimizeForComposition`（注释是 "DWM is involved in composition"）[SDK: um/dxgiddi.h:853]。

- 本驱动不按脏矩形裁剪：一帧整面交给内核，脏矩形对这些路径没有作用。
- 两项只在详细开关打开时写一行：个数、数组指针、`OptimizeForComposition` 与 `Flags` 的每一位。它们每帧都可能变，写进全参数行会让日志每帧一行。
- 个数非 0 而数组为空是运行时的问题：同一行里标出来（`the rects are ignored`），呈现照做，不拒绝。

## 分配、上下文与硬件队列的取法

两个句柄都按命令队列查，队列对象不另存它们。`d3d12_queue_present_handles`（`src/panfrost/d3d12/d3d12_queue.c`）先把三个输出清零，再判队列建出、队列的设备非空与输出非空，然后转给设备后端表"呈现"一节的 `queue_present_handles`，实现在 `src/panfrost/d3d12/d3d12_queue_panvk.c`。PanVK 一侧按队列的组号查内核数据：运行时上下文取自队列内核上下文登记的运行时上下文，硬件队列取自组的硬件队列（[命令队列](../../queues/command-queues/design.md#呈现句柄)）。

硬件队列可以没有：没有打开硬件调度时不交硬件队列。上下文为空时拒绝：`hContext` 是这一帧所在的上下文（[SDK: um/d3d12umddi.h:7237-7242]），开发板上设备都由 D3D12 的回调传输建出，每条队列的内核上下文都登记了运行时上下文，查询完成而上下文为空只会是组号没有登记或读错。入口写一次原因（`has no runtime context (field hContext)`），报命令列表错误 `E_FAIL`，三个出参保持零值。PanVK 一侧照实回答查询结果（假 kmod 设备上恒为空），拒绝在前端；`pContexts` 为空的调用不需要上下文，不拒绝。取句柄本身失败时同样拒绝并报后端返回的码。

## 私有数据大小为 0

`pfnGetPresentPrivateDriverDataSize` 收设备与呈现参数，回答呈现用的私有数据的字节数 [SDK: um/d3d12umddi.h:1792]。本驱动返回 0。

内核的 flip 帧不写 DMA、不生成 GPU 命令，帧进来后由翻页路径写扫描地址（[flip 类 Present](../../../display/present/flip-present/README.md)、[翻页](../../../display/scanout/flip/README.md)），没有要用私有数据描述的工作。运行时没有正数时不会在呈现里传私有数据。

第一次查询时写一行入参的标志、面数、同步间隔与源号，供上板核对运行时查询的是哪一路；`pArgs` 为空时同样返回 0 并写一行原因。

限制：内核的 flip 路径改为读呈现用的私有数据时，这一项要与内核一侧同时改。

## 日志与节奏

应用可能每帧呈现一次，全部写出会把日志占满。计数经 `d3d12_log_count("pfnPresent", "presented")` 登记，按次数与参数变化决定写哪种行：

| 条件 | 写的行 |
|---|---|
| 前 8 次呈现 | 全参数行 |
| 参数与上一次不同 | 全参数行 |
| 详细开关打开 | 全参数行（每次都写）；另写一行详细行 |
| 其余呈现且次数是 600 的整数倍 | 一行计数 |
| 其余呈现 | 不写 |

参数变化按一个 64 位签名比出来：签名混入命令列表、队列、源与目的资源、子资源、两个分配句柄、`Flags`、`FlipInterval`、`VidPnSourceID`、`PrivateDriverDataSize`、上下文与硬件队列句柄。换缓冲、换队列、换目的都会写一行全参数行。脏矩形与 `OptimizeForComposition` 不进签名：它们每帧都可能变，混进去会让全参数行每帧写一行。

详细行（只有详细开关打开时写）写 `OptimizeForComposition`、脏矩形的个数与数组指针、`Flags` 的七位与保留位。个数非 0 而数组为空时同一行标出 `the rects are ignored`。

签名是模块级状态，只有单测的复位函数清它。多个线程同时呈现时，两次呈现可能都写或都不写一行全参数行；三个出参不受影响。

拒绝的原因行与两条取值原因的行由 `D3D12_LOG_ONCE` 每个原因只写第一次，之后只计数，计数在适配器关闭时由 `d3d12_log_summary` 汇总。

全参数行、详细行、计数行、原因行与私有数据大小行的原文见 [reference.md](reference.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两个入口都装在呈现区 | 区的填表与入口的实现分开，填表一处能看出装了哪些项；命令列表表的槽 18 与 19、设备核心表的槽 81 归同一个区 | 把实现写进填表函数；每个入口一个文件 | — |
| 面与出参的判定放在纯函数头 `d3d12_present_rules.h` | 纯函数不写日志、不读模块状态，x64 档在电脑上直接单测 | 判定写进入口函数，靠调用入口来测 | — |
| 三个出参每次先清零 | 运行时不替驱动清自己给的缓冲；上一次留下的分配句柄与上下文会带进这一次，拒绝时把错句柄交给内核会翻错分配 | 只在收下时写字段 | — |
| 拒绝时经命令列表的错误回调报告 `E_INVALIDARG` | `pfnPresent` 没有返回值，运行时不看返回值；报错让列表进入出错态，提交时整批拒绝 | 只写日志、仍然返回空出参 | — |
| Blt 呈现的登记失败与取不到中转资源时不报命令列表错误，只丢这一帧 | 报错之后运行时把设备当作移除（开发板实测：首次 `Present` 回 `0x80004005`，之后的绘制回 `0x88760827`）；这两种失败只影响这一帧：登记失败时内核回 `STATUS_NOT_SUPPORTED`，取不到中转资源时三个出参为零 | 经错误回调报 `E_FAIL` 或 `E_OUTOFMEMORY` | 开发板实测；[SDK: um/d3d12umddi.h:7250] |
| 拷贝之前录一道全屏障，拷贝之后靠命令列表关闭时的全屏障 | 内核不按上下文串行执行，Blt 只在子队列 0 的环上，拷贝可能在计算或片段子队列上（见"执行次序"）；两道全屏障分别挡住"本帧拷贝盖掉上一帧 Blt 还在读的中转资源"与"Blt 读到未拷完的中转资源" | 把登记的 `QueueIndex` 或拷贝所在的子队列改成同一条（PanVK 按图像与格式选拷贝走计算还是图形管线，驱动左右不了）；只录精确到子队列 0 的阶段（阶段到子队列的映射是 PanVK 内部的，全屏障不依赖它） | `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` 的 `panvk_per_arch(emit_barrier)`；`driver/submit.c` 的 `RkgWddmSubmit` |
| 源面须是建出的可显示资源 | 内核要按可扫描的分配翻页；不是可显示资源的对象没有这样的分配，交上去会翻错段 | 只核句柄非空 | [可显示资源](../displayable/README.md) |
| 子资源只收 0 | 一个资源只有所在堆的那一条分配，其余子资源没有独立的分配句柄 | 按 `SubResourceIndex` 另立分配 | — |
| 目的资源非空时交两个句柄、不另录拷贝 | 内核的 blit 呈现按两个分配执行拷贝；Blt 呈现先登记拷贝模板（Escape `0xC41`） | 在运行时交来的列表里录拷贝到目的 | [blit 与颜色填充类 Present](../../../display/present/blt-present/README.md) |
| Blt 呈现的非可显示源拷进按队列复用的线性中转资源 | 内核的拷贝程序按线性内存读源，宽高、行距与格式取自分配的表面记录；映射层的源一般是 AFBC 或分块、也没有表面记录 | 交应用资源的分配（内核拒绝，开发板实测设备随后移除）；在内核里解 AFBC 与分块 | [参考: ext-src/D3D12TranslationLayer/src/ImmediateContext.cpp:5855-5879]；[blit 交换链](../../../d3d-umd/present/blt-swapchain/design.md) 的"GPU 交帧的选路" |
| 拷贝模板与 D3D 用户态驱动共用一份代码 | 同一个内核契约、同一套着色器与模板流；分开写会两处漂移 | D3D12 一侧另写一份 | `src/panfrost/present_kit/pan_present_kit.c` |
| 中转资源每队列按（格式、宽、高）缓存 4 份，满了换下最久没用的 | 同一条队列上几条交换链交替呈现时只缓存一份会每帧建一份、释放一份；D3D12TranslationLayer 按窗口各缓存一份 | 每队列一份 | [参考: ext-src/D3D12TranslationLayer/src/ImmediateContext.cpp:5855-5879] |
| 换下的中转资源按队列下一个提交点释放 | 内核按提交次序报完成，那个点完成时引用旧资源的呈现已读完；不必等 CPU | 换下时立即释放（内核可能还在读）；每帧 CPU 等呈现完成 | `d3d12_present_staging.c` |
| 不覆盖同步间隔 | 撕裂由运行时按内核能力决定；D3D12 的 DDI 没有内核能力这一项可查 | 按 `AllowTearing` 改写同步间隔 | `DSP-PRES-FLIP` |
| 表外间隔写一行原因、原样交给运行时与内核 | 入口没有返回值，拒绝一帧会让应用停在一幅画面上；本驱动不覆盖同步间隔 | 拒绝这一帧；经 `SyncIntervalOverride` 改成 `ONE` 交下 | [SDK: um/dxgiddi.h:50-60]；[SDK: um/d3d12umddi.h:7226-7235] |
| 撕裂标志与间隔不一致时只写日志 | 两侧都不改写，日志留下的原值让上板能看出运行时交的是哪一组；改写会替运行时决定这一帧的行为 | 按标志把间隔改成 5 或 1 | [SDK: um/dxgiddi.h:54-57] |
| 脏矩形与 `OptimizeForComposition` 只进详细行 | 两项每帧都可能变，进签名会让全参数行每帧写一行；本驱动不按脏矩形裁剪，详细行足够排障 | 写进全参数行 | [SDK: shared/dxgi1_2.h:1282-1289] |
| 后端说有硬件队列而句柄为 0 时按没有 | 句柄 0 交给内核会按错的对象处理；按没有处理只少了硬件队列，呈现仍然排得下去 | 原样写 0 并把计数写 1 | — |
| 私有数据大小返回 0 | 内核的 flip 帧不读呈现用的私有数据，索取一块没有读者的私有数据只会多占内存 | 猜一块结构体大小的私有数据 | `DSP-PRES-FLIP` |
| 一次只收一个面 | D3D12 交换链不分左右眼（立体呈现不在本驱动）；原因行写出面数与两个面句柄 | 收两个面并各写一项 | [SDK: um/d3d12umddi.h:1630-1644]；[推断] |
| 日志按前 8 次、参数变化、每 600 次与详细开关写 | 应用每帧呈现，全写会把日志占满；参数变化与节奏计数保住查问题需要的信息 | 每次都写；只写第一次 | [日志](../../loading/logging/README.md) |

## 上板要核实

- Blt 呈现：`d3d9probe -9on12` 的驱动日志有 `pfnPresent: blt present: queue … the copy program is registered` 与 `blt staging … created`，没有 `is not a displayable resource`；内核日志有 `ddi: Present #… (blt/fill gpu copy)` 一行，中转资源的分配有 `shared surface` 的描述，没有 `blt/fill on a non-null context without a present blt registration`。
- 打开硬件调度时 Blt 呈现是否同样出画面（登记在同一上下文上，呈现经硬件队列交出）。
- 中转资源的分配没有运行时资源（设备分配）：dxgkrnl 是否接受它作 Blt 呈现的源；内核日志里这一分配有 `surf alloc … (from RKG_SURF_PRIV, device priv 56 bytes)`。
- 登记失败与取不到中转资源时只丢这一帧：运行时对三个出参为零（或内核回 `STATUS_NOT_SUPPORTED`）的这一帧怎样回 `Present`，其后的绘制是否仍然成功（设备不被移除）。

- `pfnPresent` 的实收参数：`SurfacesToPresent`、`hDstResource` 是否非空、`Flags` 与 `FlipInterval` 的取值、`VidPnSourceID` 的取值、`PrivateDriverDataSize` 是否非 0。开发板上尚无这份记录，第一次上板时按全参数行记下原值。
- 运行时交的 `FlipInterval` 与 `AllowTearing` 组合：详细日志里 `present_tearing` 子测试运行时应交 5 加 `AllowTearing=1`（内核报撕裂支持后的路径）；没有一行"out of the table"或"tearing needs"的原因行即表示运行时交的取值都在表内且两侧一致。
- 详细行里的脏矩形与 `OptimizeForComposition`：运行时是否把 `Present1` 的脏矩形转进 DDI、窗口合成时 `OptimizeForComposition` 是否为 1。这两项不影响呈现，只用来核对运行时交下来的取值。
- 运行时是否接受 `BroadcastContextCount` 为 0 而只有 `hContext`：呈现返回成功但窗口不出画面时，先看这一项与 `hContext` 是否为 0。
- 打开硬件调度时 `hHwQueues[0]` 是否非 0，以及 `BroadcastQueueCount` 为 1 时内核的行为。
- `pfnGetPresentPrivateDriverDataSize` 被查询的时机与 `Flags` 取值：运行时按哪一路查询，决定私有数据大小这一行记下的字段。
- dwm 的 flip 帧是否走同一个队列的上下文：同一时刻看 dwm 的 D3D 用户态驱动日志与内核的 `disp present counts`。
