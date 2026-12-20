# 硬件队列的接口与日志

- 文档号：`UMC-KMOD-HWQ`。

本文件逐项写本模块用到的 WDDM 结构与字段、各路径的调用参数、返回码与日志行。设计见 [design.md](design.md)。

- 头文件：WDK 10.0.26100.6584 的 `um/d3d10umddi.h`、`um/d3dumddi.h`；SDK 10.0.26100.1 的 `shared/d3dkmthk.h`、`shared/d3dkmdt.h`、`shared/d3dukmdt.h`。

## UMC-KMOD-HWQ-REF-CAPS 能力查询

### 直接调用 D3DKMT 的路径

`D3DKMT_QUERYADAPTERINFO` [SDK: shared/d3dkmthk.h:2470-2476]：

| 字段 | 取值 |
|---|---|
| `hAdapter` | 打开适配器得到的句柄 |
| `Type` | `KMTQAITYPE_WDDM_2_7_CAPS`（值 70）[SDK: shared/d3dkmthk.h:2444] |
| `pPrivateDriverData` | `D3DKMT_WDDM_2_7_CAPS` 的地址 |
| `PrivateDriverDataSize` | `sizeof(D3DKMT_WDDM_2_7_CAPS)` |

`D3DKMT_WDDM_2_7_CAPS` 是一个 32 位联合 [SDK: shared/d3dkmdt.h:2128-2142]：

| 位 | 字段 | 含义 |
|---|---|---|
| 0 | `HwSchSupported` | GPU 支持硬件调度 |
| 1 | `HwSchEnabled` | 系统为这个适配器打开了硬件调度 |
| 2 | `HwSchEnabledByDefault` | 系统的缺省策略是打开 |
| 3 | `IndependentVidPnVSyncControl` | 与本节无关 |
| 4..31 | `Reserved` | 0 |

### D3D 运行时回调的路径

| 项 | 结论 |
|---|---|
| `D3D10DDIARG_OPENADAPTER` | 没有 LUID；输入侧只有 `hRTAdapter`、`Interface`、`Version`、`pAdapterCallbacks`，出参是 `hAdapter` 与 `pAdapterFuncs`（或 `pAdapterFuncs_2`）[SDK: um/d3d10umddi.h:7637-7651] |
| `D3DDDICB_QUERYADAPTERINFO` | 仅有 `pPrivateDriverData` 与 `PrivateDriverDataSize`，没有查询类型 [SDK: um/d3dumddi.h:3399-3403] |
| `D3DDDICB_QUERYADAPTERINFO2` | 有 `QueryType`（`D3DDDI_QUERYADAPTERTYPE_*`），不能查适配器能力 [SDK: um/d3dumddi.h:3414-3419] |
| 结论 | 这条路径按建上下文的结果探测，见 [design.md](design.md#UMC-KMOD-HWQ-CAPS%20能力发现) |

### 上下文的标志

`D3DDDI_CREATECONTEXTFLAGS` [SDK: shared/d3dukmdt.h:672-700]：

| 位 | 字段 | 值 | 本模块的用法 |
|---|---|---|---|
| 0 | `NullRendering` | 0x1 | 0 |
| 1 | `InitialData` | 0x2 | 0 |
| 2 | `DisableGpuTimeout` | 0x4 | 0 |
| 3 | `SynchronizationOnly` | 0x8 | 0 |
| 4 | `HwQueueSupported` | 0x10 | 打开时置 1 |
| 5 | `NoKmdAccess` | 0x20 | 0 |
| 6 | `TestContext` | 0x40 | 0 |

`VirtualAddressing` 不在用户态的 `D3DDDI_CREATECONTEXTFLAGS` 里；系统把它转成内核的 `DXGKARG_CREATECONTEXT` 时自己补。

## UMC-KMOD-HWQ-REF-CTX 建上下文

### 直接调用 D3DKMT 的路径

`D3DKMT_CREATECONTEXTVIRTUAL` [SDK: shared/d3dkmthk.h:5174-5184]：

| 字段 | 取值 |
|---|---|
| `hDevice` | kmod 设备的 `hDevice` |
| `NodeOrdinal` | 0 |
| `EngineAffinity` | 1；返回 `STATUS_INVALID_PARAMETER`（`0xC000000D`）时换 0 再试一次 |
| `Flags.Value` | 0 或 `0x10` |
| `pPrivateDriverData` | `RKG_CTX_PRIV`，104 字节，字段同不带硬件队列的路径 |
| `PrivateDriverDataSize` | 104 |
| `ClientHint` | `D3DKMT_CLIENTHINT_UNKNOWN` |
| `hContext` | 出参 |

### D3D 运行时回调的路径

`D3DDDICB_CREATECONTEXTVIRTUAL` [SDK: um/d3dumddi.h:3976-3984]：

| 字段 | 取值 |
|---|---|
| `NodeOrdinal` | 0 |
| `EngineAffinity` | 1；同上重试 |
| `Flags.Value` | 0 或 `0x10`，按探测规则 |
| `pPrivateDriverData` | `RKG_CTX_PRIV` |
| `PrivateDriverDataSize` | 104 |
| `hContext` | 出参，运行时上下文句柄，指针宽度 |

回调签名：`PFND3DDDI_CREATECONTEXTVIRTUALCB`，首参 `hDevice` 是运行时设备句柄 [SDK: um/d3dumddi.h:4415-4416]。

## UMC-KMOD-HWQ-REF-QUEUE 硬件队列的结构

### 直接调用 D3DKMT 的路径

`D3DKMT_CREATEHWQUEUE` [SDK: shared/d3dkmthk.h:5460-5472]：

| 字段 | 方向 | 取值 |
|---|---|---|
| `hHwContext` | 入 | 建上下文返回的 `hContext` |
| `Flags.Value` | 入 | 0 |
| `PrivateDriverDataSize` | 入 | 16 |
| `pPrivateDriverData` | 入 | `RKG_HWQ_PRIV`（`Priority` 与 `RingSize` 取组建参数里第一个队列的值） |
| `hHwQueue` | 出 | 硬件队列句柄 |
| `hHwQueueProgressFence` | 出 | 进度栅栏的监视栅栏句柄 |
| `HwQueueProgressFenceCPUVirtualAddress` | 出 | 进度值的 CPU 只读映射 |
| `HwQueueProgressFenceGPUVirtualAddress` | 出 | 进度值的 GPU 地址 |

`D3DDDI_CREATEHWQUEUEFLAGS` 全部置 0 [SDK: shared/d3dukmdt.h:717-734]。开发板实测：`Flags.Value = 0` 可以建成队列，`UserModeSubmission`（0x10）与 `NativeProgressFence`（0x20）不需要置位。

`RKG_HWQ_PRIV`，16 字节：

| 字段 | 取值 |
|---|---|
| `Magic` | `'HKGR'` |
| `Version` | 1 |
| `Flags` | 0 |
| `Priority` | 0..15 |
| `RingSize` | 4 KiB..64 KiB 的 2 的幂 |

长度 0 表示按缺省（优先级 0、环 64 KiB）建；长度在 1 与 15 之间时内核拒绝。

拆除：`D3DKMT_DESTROYHWQUEUE`，仅有一个 `hHwQueue` [SDK: shared/d3dkmthk.h:5474-5477]。

### D3D 运行时回调的路径

`D3DDDICB_CREATEHWQUEUE` [SDK: um/d3dumddi.h:4117-4129]：

| 字段 | 方向 | 取值 |
|---|---|---|
| `hHwContext` | 入 | 运行时上下文句柄 |
| `Flags.Value` | 入 | 0 |
| `PrivateDriverDataSize` | 入 | 16 |
| `pPrivateDriverData` | 入 | `RKG_HWQ_PRIV`（字段来源同直接调用 D3DKMT 的路径） |
| `hHwQueue` | 出 | 硬件队列句柄，`HANDLE`（指针宽度） |
| `hHwQueueProgressFence` | 出 | 进度栅栏句柄 |
| `HwQueueProgressFenceCPUVirtualAddress` | 出 | CPU 只读映射 |
| `HwQueueProgressFenceGPUVirtualAddress` | 出 | GPU 地址 |

回调签名：`PFND3DDDI_CREATEHWQUEUECB`（WDDM 2.2.1 起）[SDK: um/d3dumddi.h:4461-4462]。拆除用 `D3DDDICB_DESTROYHWQUEUE` 与 `PFND3DDDI_DESTROYHWQUEUECB` [SDK: um/d3dumddi.h:4131-4134、4464-4465]；D3D12 核心层 `pfnCreateHwQueueCb` 建出的队列不调用这一项，生命周期归运行时。

### 回调表的位置

设备回调表 `D3DDDI_DEVICECALLBACKS` 的相关成员按下列顺序排列 [SDK: um/d3dumddi.h:4557-4581]：

1. `pfnReclaimAllocations3Cb`（WDDM 2.1.2）
2. `pfnAcquireResourceCb`（WDDM 2.1.2）
3. `pfnReleaseResourceCb`（WDDM 2.1.3）
4. `pfnCreateHwContextCb`、`pfnDestroyHwContextCb`（WDDM 2.2.1）
5. `pfnCreateHwQueueCb`、`pfnDestroyHwQueueCb`（WDDM 2.2.1）
6. `pfnSubmitCommandToHwQueueCb`（WDDM 2.2.1）
7. `pfnSubmitWaitForSyncObjectsToHwQueueCb`、`pfnSubmitSignalSyncObjectsToHwQueueCb`（WDDM 2.2.1）
8. `pfnSubmitPresentBltToHwQueueCb`（WDDM 2.4.2）
9. `pfnSubmitPresentToHwQueueCb`（WDDM 2.5.2）

本后端的回调表前缀抄写到第 9 项（`pfnSubmitPresentToHwQueueCb`）。读取硬件队列成员之前，前缀必须补齐第 2、3 项，否则偏移与运行时给出的表不一致；单测用同一份誊写布局，偏移由同一编译单元保证。

## UMC-KMOD-HWQ-REF-SUBMIT 经队列提交

`D3DKMT_SUBMITCOMMANDTOHWQUEUE` [SDK: shared/d3dkmthk.h:5218-5236]：

| 字段 | 取值 |
|---|---|
| `hHwQueue` | 组的硬件队列句柄 |
| `HwQueueProgressFenceId` | 按取号规则得到的值：读进度栅栏 CPU 地址，取 `max(当前值, 计数器) + 1`；非 0，单调递增 |
| `CommandBuffer` | 本批命令流的 GPU 地址，64 字节对齐 |
| `CommandLength` | 流字节数，8 的倍数且非 0 |
| `PrivateDriverDataSize` | `sizeof(RKG_SUB_PRIV)` |
| `pPrivateDriverData` | `RKG_SUB_PRIV`，`QueueCount = 1` |
| `NumPrimaries` | 0 |
| `WrittenPrimaries` | NULL |

`RKG_SUB_PRIV` 在队列提交里的用法：

| 字段 | 取值 |
|---|---|
| `Magic`、`Version` | 同未打开的上下文提交 |
| `Flags` | 0 |
| `QueueCount` | 1 |
| `Queues[0].QueueIndex` | 该流的子队列号 |
| `Queues[0].LatestFlush` | 0 |
| `Queues[0].StreamAddr` | 等于 `CommandBuffer` |
| `Queues[0].StreamSize` | 等于 `CommandLength` |

限制：内核要求 `QueueCount` 正好为 1，`Flags` 为 0，`StreamAddr` 与 `StreamSize` 等于提交入参，`LatestFlush` 的保留位为 0，见 `driver/hwq_calc.c` 的 `RkgHwqSubmitPlan`。空流同步位（`RKG_SUB_F_EMPTY_SYNC`）在这一入口不可用：`Flags` 必须为 0，流长为 0 也会被拒（`DMA_ZERO`）。

回调路径的 `D3DDDICB_SUBMITCOMMANDTOHWQUEUE` [SDK: um/d3dumddi.h:4148-4164]：

| 字段 | 取值 |
|---|---|
| `hHwQueue` | 组的队列句柄 |
| `HwQueueProgressFenceId` | 同上 |
| `Commands` | 流的 GPU 地址 |
| `CommandLength` | 流字节数 |
| `Flags.Value` | 0 |
| `PrivateDriverDataSize`、`pPrivateDriverData` | `RKG_SUB_PRIV` |
| `NumPrimaries`、`WrittenPrimaries` | 0、NULL |

回调签名：`PFND3DDDI_SUBMITCOMMANDTOHWQUEUECB` [SDK: um/d3dumddi.h:4467-4468]。

## UMC-KMOD-HWQ-REF-SYNC 等待与信号

### 排进队列的等待

`D3DKMT_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE` [SDK: shared/d3dkmthk.h:5238-5249]：

| 字段 | 取值 |
|---|---|
| `hHwQueue` | 组的队列句柄 |
| `ObjectCount` | 非 0 值对象的个数 |
| `ObjectHandleArray` | 监视栅栏句柄数组 |
| `FenceValueArray` | 对应的点值数组 |

回调路径：`D3DDDICB_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE` 与 `pfnSubmitWaitForSyncObjectsToHwQueueCb` [SDK: um/d3dumddi.h:4166-4177、4470-4471]。

### 排进队列的信号

`D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE` [SDK: shared/d3dkmthk.h:5251-5267]：

| 字段 | 取值 |
|---|---|
| `Flags.Value` | 0 |
| `BroadcastHwQueueCount` | 1 |
| `BroadcastHwQueueArray` | 组的队列句柄 |
| `ObjectCount` | 1 |
| `ObjectHandleArray` | 监视栅栏句柄 |
| `FenceValueArray` | 目标点值 |

回调路径：`D3DDDICB_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE` 与 `pfnSubmitSignalSyncObjectsToHwQueueCb`；结构有 `Flags`、`BroadcastHwQueueCount`、`BroadcastHwQueueArray`、`ObjectCount`、`ObjectHandleArray`、`FenceValueArray` [SDK: um/d3dumddi.h:4179-4195、4473-4474]。

### CPU 等进度栅栏

`D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU` [SDK: shared/d3dkmthk.h:5011-5026]：

| 字段 | 取值 |
|---|---|
| `hDevice` | kmod 设备的 `hDevice` |
| `ObjectCount` | 1 |
| `ObjectHandleArray` | 进度栅栏句柄 |
| `FenceValueArray` | 进度值 |
| `hAsyncEvent` | 自动复位事件；NULL 表示同步等待 |
| `Flags.Value` | 0 |

快路径直接读进度栅栏的 CPU 地址，不进内核。回调路径的 CPU 等待沿用 `pfnWaitForSynchronizationObjectFromCpuCb`。

## UMC-KMOD-HWQ-REF-PRESENT 呈现

两个入口各有 DXGI 回调表（`DXGI_DDI_BASE_CALLBACKS`）与设备回调表（`D3DDDI_DEVICECALLBACKS`）两份。三条呈现路都用 DXGI 表，设备表的两项不用，见 [design.md](design.md#UMC-KMOD-HWQ-PRESENT%20呈现)。DXGI 表的结构比设备表的同名结构多一个 `pDXGIContext`，其余字段的填法相同。

| 回调 | DXGI 表的成员与门槛 | 设备表的成员 |
|---|---|---|
| `pfnSubmitPresentBltToHwQueueCb` | `DXGI_DDI_BASE_CALLBACKS` 第 4 项，接口不低于 `0x000b0025` 时读 [SDK: um/dxgiddi.h:1001-1003] | [SDK: um/d3dumddi.h:4578] |
| `pfnSubmitPresentToHwQueueCb` | 第 5 项，接口不低于 `0x000b0026` 时读 [SDK: um/dxgiddi.h:1005-1007] | [SDK: um/d3dumddi.h:4581] |

### 2.5.2 的入口

DXGI 表：`DXGIDDICB_SUBMITPRESENTTOHWQUEUE` [SDK: um/dxgiddi.h:929-955]，回调签名 `PFNDDXGIDDI_SUBMITPRESENTTOHWQUEUECB` [SDK: um/dxgiddi.h:983-984]。字段同下表，另有 `pDXGIContext`（入，填 `DXGI_DDI_ARG_PRESENT.pDXGIContext` 原样）。

设备表：`D3DDDICB_SUBMITPRESENTTOHWQUEUE` [SDK: um/d3dumddi.h:4216-4241]：

| 字段 | 方向 | 取值 |
|---|---|---|
| `BroadcastSrcAllocations` | 入 | 源分配句柄数组，长度 1 |
| `BroadcastDstAllocations` | 入 | 目的分配句柄数组；没有目的时为 NULL |
| `hHwQueues` | 入 | 组的队列句柄数组，长度 1 |
| `BroadcastHwQueueCount` | 入 | 1 |
| `PrivateDriverDataSize`、`pPrivateDriverData` | 入 | 0、NULL |
| `bOptimizeForComposition` | 出 | 调用方不填 |
| `SyncIntervalOverrideValid`、`SyncIntervalOverride` | 入 | 0、0 |

回调签名：`PFND3DDDI_SUBMITPRESENTTOHWQUEUECB` [SDK: um/d3dumddi.h:4487-4488]。

### 2.4.2 的入口

DXGI 表：`DXGIDDICB_SUBMITPRESENTBLTTOHWQUEUE` [SDK: um/dxgiddi.h:912-923]，回调签名 `PFNDDXGIDDI_SUBMITPRESENTBLTTOHWQUEUECB` [SDK: um/dxgiddi.h:976-977]。字段同下表，另有 `pDXGIContext`（入，填 `DXGI_DDI_ARG_PRESENT.pDXGIContext` 原样）。

设备表：`D3DDDICB_SUBMITPRESENTBLTTOHWQUEUE` [SDK: um/d3dumddi.h:4201-4210]：

| 字段 | 取值 |
|---|---|
| `hSrcAllocation` | 源的分配句柄 |
| `hDstAllocation` | 目的分配句柄；没有目的时为 0 |
| `hHwQueue` | 组的队列句柄 |
| `HwQueueProgressFenceId` | 同上；呈现单独取一个号，不与下一次提交共用 |
| `PrivateDriverDataSize`、`pPrivateDriverData` | 0、NULL |

回调签名：`PFND3DDDI_SUBMITPRESENTBLTTOHWQUEUECB` [SDK: um/d3dumddi.h:4480-4481]。

### 直接调用 D3DKMT 的对应结构

本后端不直接用这两个结构呈现；字段列出以便对照。

- `D3DKMT_SUBMITPRESENTTOHWQUEUE`：`hHwQueues` 数组与 `D3DKMT_PRESENT` 私有呈现数据 [SDK: shared/d3dkmthk.h:962-967]。
- `D3DKMT_SUBMITPRESENTBLTTOHWQUEUE`：`hHwQueue`、`HwQueueProgressFenceId` 与 `D3DKMT_PRESENT` [SDK: shared/d3dkmthk.h:951-956]。

## UMC-KMOD-HWQ-REF-LOG 日志行

日志用英文，按下列字段写。同一原因仅写第一次全文，之后仅累加计数；计数在设备拆除时写一次总数。

带 `pan_wddm_kmod:` / `pan_wddm_fence:` / `pan_wddm_xport_d3dddi:` 前缀的行由共用的建组、提交、栅栏与传输代码产生，两条路径都经过。带 `Present(hwq)` 前缀的行由 `d3d10umd` 前端的呈现回调产生，只在系统打开硬件调度时出现。`Present path` 行由同一处产生，打开与未打开时都写。

| 日志行 | 何时写 | 频次 |
|---|---|---|
| `pan_wddm_kmod: hardware scheduling caps: HwSchSupported=%u HwSchEnabled=%u HwSchEnabledByDefault=%u raw=0x%08lX (hAdapter=0x%x)` | 设备建立，查询成功后（直接调用 D3DKMT 的路径） | 每设备一次 |
| `pan_wddm_kmod: KMTQAITYPE_WDDM_2_7_CAPS failed (nt=0x%08lX, hAdapter=0x%x); hardware scheduling treated as off` | 查询失败 | 每设备一次 |
| `pan_wddm_xport_d3dddi: hardware queue callbacks are incomplete, hardware scheduling treated as off for device %p (create=%u destroy=%u submit=%u wait=%u signal=%u)` | 回调传输建立设备时运行时的五项回调缺任一项 | 每设备一次 |
| `pan_wddm_kmod: context create with Flags=0x0 on device %p returned nt=0x%08lX; retrying once with HwQueueSupported (node %u, affinity %u, private %u bytes)` | 回调传输探测的第一次被系统拒绝 | 每设备第一次，之后只计数 |
| `pan_wddm_kmod: hardware scheduling disabled for device %p (context create with Flags=0 succeeded)` | 探测第一次成功（未打开） | 每设备一次 |
| `pan_wddm_kmod: hardware scheduling enabled for device %p (Flags=0 was refused with 0x%08lX, the retry with HwQueueSupported succeeded)` | 探测第二次成功（打开） | 每设备一次 |
| `pan_wddm_kmod: hardware scheduling probe failed (first nt=0x%08lX, second nt=0x%08lX, device %p, flags=0x%x/0x%x, node %u, affinity %u, private %u bytes); the device stays undetermined` | 两次建上下文都失败 | 每原因第一次，之后只计数 |
| `pan_wddm_kmod: hw queue create failed (nt=0x%08lX, hcontext=%u, queue count %u, priority %u, ring %u, private %u bytes); the context is destroyed` | 建队列失败（两条路径共用） | 每原因第一次 |
| `pan_wddm_kmod: D3DKMTDestroyContext failed after a failed hw queue create (nt=0x%08lX, hcontext=%u)` | 建队列失败后拆上下文也失败 | 每原因第一次（两处共用计数，先出现者写全文） |
| `pan_wddm_kmod: hardware queue record table full (hcontext=%u, capacity=%u); the queue and the context are destroyed` | 每设备的队列记录表已满 | 每原因第一次 |
| `pan_wddm_kmod: D3DKMTDestroyContext failed after the hardware queue record table filled up (nt=0x%08lX, hcontext=%u)` | 记录表满的拆除里拆上下文失败 | 每原因第一次（两处共用计数，先出现者写全文） |
| `pan_wddm_kmod: hw queue destroy failed (nt=0x%08lX, hcontext=%u, queue=0x%llX)` | 拆队列失败（拆组或记录表满的拆除）；不重试，继续拆上下文。D3D12 核心层建的队列拆入口直接成功、不转发回调，不计入本计数；`destroy=` 只数真被传输拒绝的拆请求 | 每原因第一次 |
| `pan_wddm_kmod: submit to hw queue failed (nt=0x%08lX, hcontext=%u, queue=0x%llX, stream #%u of %u, progress=%llu, command=0x%llX+%u)` | 队列提交失败（两条路径共用） | 每原因第一次，之后计数 |
| `pan_wddm_kmod: submit to hw queue failed: the group has no hardware queue (hcontext=%u, stream #%u of %u, command=0x%llX+%u); the submit is refused` | 取号时发现组记录已被拆组删掉（提交与拆组并发） | 每原因第一次，之后计数 |
| `pan_wddm_fence: wait on hw queue failed (nt=0x%08lX, hcontext=0x%llX, queue=0x%llX, objects=%u, handles=[0x%x,0x%x,0x%x,0x%x]%s, values=[%llu,%llu,%llu,%llu]%s)` | 队列上的 GPU 等待失败（两条路径共用） | 每原因第一次，之后计数 |
| `pan_wddm_fence: signal on hw queue failed (nt=0x%08lX, hcontext=0x%llX, queue=0x%llX, object=0x%x, value=%llu)` | 队列上的 GPU 信号失败（两条路径共用） | 每原因第一次，之后计数 |
| `pan_wddm_xport_d3dddi: hw queue signal refused, BroadcastHwQueueCount=%lu (only 1 is supported), queue=0x%llX` | 信号结构的广播队列数不是 1 | 每原因第一次，之后只计数 |
| `pan_wddm_xport_d3dddi: hw queue create returned S_OK without a queue handle (context %p, flags=0x%x, private %u bytes), reported as STATUS_UNSUCCESSFUL` | 建队列回调回成功但没有句柄 | 每原因第一次，之后只计数 |
| `pan_wddm_kmod: hardware queue failures on this device: create=%u table_full=%u destroy=%u ctx_destroy=%u submit=%u submit_no_queue=%u probe_retry=%u probe_fail=%u` | 设备拆除时汇总上面各类的总次数（任一非 0 才写）；`destroy=` 只数真被传输拒绝的拆请求（D3D12 核心层建的队列不转发、不计数） | 每设备一次 |
| `Present path %s: hRTDevice=%p cb=%s (%s) hContext=%p queue=%p table=dxgi interface=0x%08x dxgi.SubmitPresentToHwQueue=%u dxgi.SubmitPresentBltToHwQueue=%u` | 呈现路（`%s` = flip / blt / comp）第一次进入队列回调的选择；`cb` 取 `dxgi.SubmitPresentToHwQueue`、`dxgi.SubmitPresentBltToHwQueue` 或 `PresentCb`；括号里是原因（`hardware queue callback selected`、`hardware scheduling off: the group has no hardware queue`、`hardware queue present callbacks unavailable`）；两个回调 1 = 非 NULL，0 = NULL，2 = 接口低于门槛、不读；未打开时 `queue=0000000000000000`、`cb=PresentCb` | 每台设备每条呈现路径第一次 |
| `Present(hwq) %s #%u: cb=%s hr=0x%08lx hRTDevice=%p hContext=%p queue=%p src=0x%x dst=0x%x pDXGIContext=%p progress=%llu` | 队列呈现回调成功（`%s` = flip / blt / comp；`cb` 取 `dxgi.SubmitPresentToHwQueue` 或 `dxgi.SubmitPresentBltToHwQueue`；`hr` 是回调的成功码原值，例如 `0x087a0001`（`DXGI_STATUS_OCCLUDED`）也算成功；广播入口的 `progress` 为 0） | 每条呈现路径第一次 |
| `Present(hwq) %s FAILED #%u: cb=%s hr=0x%08lx hRTDevice=%p hContext=%p queue=%p src=0x%x dst=0x%x progress=%llu; falling back to pfnPresentCb` | 队列呈现回调返回失败 | 每条呈现路径第一次 |

## UMC-KMOD-HWQ-REF-RET 返回码

| 返回码 | 来源 | 本模块的处理 |
|---|---|---|
| `0` | 成功 | — |
| `0xC0000001`（`STATUS_UNSUCCESSFUL`） | 系统在建上下文之前拒绝 | D3D 路径据此探测；其余情况原样返回 |
| `0xC0000002`（`STATUS_NOT_IMPLEMENTED`） | `D3DKMTCreateHwContext` 与 `DxgkSubmitPresentBltToHwQueue` 的常量桩 | `CreateHwContext` 不调用；呈现的次选回调据此回退 `pfnPresentCb` |
| `0xC000000D`（`STATUS_INVALID_PARAMETER`） | 参数不合格，或 `EngineAffinity` 取值不被接受 | `EngineAffinity` 重试；其余原样返回 |
| `STATUS_DEVICE_BUSY` | 组的 CS 队列号已满 | 拆掉上下文后返回失败 |
| `STATUS_NOT_SUPPORTED` | 内核没有接受 `HwQueueSupported` | 原样返回，日志写出开关与系统状态 |
| `0xC00002B6`（`STATUS_DEVICE_REMOVED`） | 设备已移除 | 折成 `-ENODEV` 上报 |
| `0x102`（`STATUS_TIMEOUT`） | CPU 等待超时 | 折成 `-ETIMEDOUT` 上报 |
