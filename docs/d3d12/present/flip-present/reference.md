# 翻页呈现的参考

上级：[flip 呈现](README.md)。装表位置、判定次序的原因、出参取值的理由与日志节奏见 [design.md](design.md)。

## 入口

两个入口的声明在 `src/panfrost/d3d12/d3d12_present.h`，实现在 `src/panfrost/d3d12/d3d12_present.c`。

| 入口 | 表与槽 | 原型 | 行为 |
|---|---|---|---|
| `d3d12_present_present` | 命令列表表，19 | `PFND3D12DDI_PRESENT_0051`：命令列表、命令队列、呈现参数、三个出参（两个可为空） [SDK: um/d3d12umddi.h:7250-7251] | 没有返回值。先清零三个出参；判定不通过时写原因、经命令列表的错误回调报告返回码，出参保持零值；通过时填三个出参并写日志 |
| `d3d12_present_private_data_size` | 设备核心表，81 | `PFND3D12DDI_GET_PRESENT_PRIVATE_DRIVER_DATA_SIZE` [SDK: um/d3d12umddi.h:1792] | 返回 0；第一次查询时写一行入参的标志、面数、同步间隔与源号，`pArgs` 为空时写一行原因 |

单测另用 `d3d12_present_reset_log_for_test`（`d3d12_present.h`）：清掉"上一次呈现的参数"签名，计数器随 `d3d12_log_reset_for_test` 清零。驱动代码不调用它。

## 入参结构

`D3D12DDI_ARG_PRESENTSURFACE` 是数组元素 [SDK: um/d3d12umddi.h:1624-1628]：

| 字段 | 类型 | 内容 |
|---|---|---|
| `hSurface` | `D3D12DDI_HRESOURCE` | 要呈现的资源句柄 |
| `SubResourceIndex` | `UINT` | 子资源下标；本驱动只收 0 |

`D3D12DDIARG_PRESENT_0001` 的字段 [SDK: um/d3d12umddi.h:1630-1644]：

| 字段 | 类型 | 本驱动怎么用 |
|---|---|---|
| `phSurfacesToPresent` | `CONST D3D12DDI_ARG_PRESENTSURFACE *` | 判定非空，读第 0 项 |
| `SurfacesToPresent` | `UINT` | 判定为 1 |
| `hDstResource` | `D3D12DDI_HRESOURCE` | 非空时判定目的资源 |
| `DstSubResourceIndex` | `UINT` | 目的资源非空时判定为 0 |
| `Flags` | `DXGI_DDI_PRESENT_FLAGS` | 核对 `AllowTearing`；七位与保留位进详细行；`Value` 是它的联合体取值 |
| `FlipInterval` | `DXGI_DDI_FLIP_INTERVAL_TYPE` | 核对取值 0～5 [SDK: um/dxgiddi.h:50-60]；表外值写一行原因、原样留给运行时与内核 |
| `VidPnSourceID` | `D3DDDI_VIDEO_PRESENT_SOURCE_ID` | 原样进日志 |
| `pDirtyRects`、`DirtyRects` | `CONST RECT *`、`UINT` | 只进详细行，不读数组内容 |
| `PrivateDriverDataSize` | `UINT` | 只进日志与签名 |
| `pPrivateDriverData` | `VOID *` | 不读 |
| `OptimizeForComposition` | `BOOL` | 只进详细行 |

## 出参结构

`D3D12DDI_PRESENT_0051` [SDK: um/d3d12umddi.h:7226-7235]：

| 字段 | 类型 | 本驱动写的值 |
|---|---|---|
| `BroadcastSrcAllocation` | `D3DKMT_HANDLE[65]` | 第 0 项是源资源所在堆的分配句柄，其余 0 |
| `BroadcastDstAllocation` | `D3DKMT_HANDLE[65]` | 目的资源非空时第 0 项是它的分配句柄，其余 0 |
| `AddedGpuWork` | `BOOL` | `FALSE` |
| `BackBufferMultiplicity` | `UINT` | 1 |
| `SyncIntervalOverrideValid` | `BOOL` | `FALSE` |
| `SyncIntervalOverride` | `DXGI_DDI_FLIP_INTERVAL_TYPE` | `DXGI_DDI_FLIP_INTERVAL_IMMEDIATE`（0） |

两个数组的长度是 `D3DDDI_MAX_BROADCAST_CONTEXT + 1`，即 65 项；`D3DDDI_MAX_BROADCAST_CONTEXT` 是 64 [SDK: shared/d3dukmdt.h:2072]。

`D3D12DDI_PRESENT_CONTEXTS_0051` [SDK: um/d3d12umddi.h:7237-7242]：

| 字段 | 类型 | 本驱动写的值 |
|---|---|---|
| `hContext` | `HANDLE` | 队列的运行时上下文句柄，不为 0（为 0 时入口拒绝） |
| `BroadcastContextCount` | `UINT` | 0 |
| `BroadcastContext` | `HANDLE[64]` | 0 |

`D3D12DDI_PRESENT_HWQUEUES_0051` [SDK: um/d3d12umddi.h:7244-7248]：

| 字段 | 类型 | 本驱动写的值 |
|---|---|---|
| `BroadcastQueueCount` | `UINT` | 队列有硬件队列时为 1，否则 0 |
| `hHwQueues` | `HANDLE[65]` | 有硬件队列时第 0 项是它，其余 0 |

## 纯函数

全部在 `src/panfrost/d3d12/d3d12_present_rules.h`（header-only，`static inline`）。不写日志、不读模块状态，x64 档在电脑上单测。

| 名称 | 入参 | 返回值 |
|---|---|---|
| `d3d12_present_check` | 面数组是否存在、面数、源面的事实、目的面的事实 | `struct d3d12_present_check`：原因、`HRESULT`、两个分配句柄与"有没有目的" |
| `d3d12_present_reject_name` | 原因 | 原因短语（英文），`D3D12_PRESENT_OK` 返回 `presentable` |
| `d3d12_present_flags` | `Flags.Value` | `struct d3d12_present_flags`：七位与保留位 |
| `d3d12_present_interval_check` | `FlipInterval`、`Flags.Value` | `struct d3d12_present_interval`：实际使用的间隔、是否在表内、`AllowTearing`、两侧是否不一致 |
| `d3d12_present_interval_name` | 间隔 | 间隔的名字；表外取值回 `out-of-table` |
| `d3d12_present_dirty_rects` | 脏矩形个数、数组是否非空 | `struct d3d12_present_dirty_rects`：个数、数组在不在、是否不一致 |

`struct d3d12_present_surface` 是一个面的判定事实：

| 字段 | 内容 |
|---|---|
| `handle_present` | 句柄非空 |
| `created` | 资源对象建出 |
| `displayable` | 是可显示资源（`d3d12_texture_displayable_plan` 非空） |
| `subresource` | 入参的子资源下标 |
| `allocation` | 资源所在堆的核心层分配句柄 |

`struct d3d12_present_check` 是判定结果：

| 字段 | 内容 |
|---|---|
| `reason` | `enum d3d12_present_reject` 的一个取值 |
| `hr` | 收下时 `S_OK`，拒绝时 `E_INVALIDARG` |
| `src_allocation`、`dst_allocation` | 收下时的两个分配句柄；目的为空或拒绝时为 0 |
| `has_dst` | 目的面是否存在；拒绝时为假 |

`struct d3d12_present_interval` 是间隔的核对结果：

| 字段 | 内容 |
|---|---|
| `interval` | 日志与撕裂判定取名用的间隔：表内为原值，表外为占位的 `DXGI_DDI_FLIP_INTERVAL_ONE`；不交给运行时 |
| `known` | 入参在表内（0～5） |
| `allow_tearing` | `Flags.AllowTearing`（位 4） |
| `tearing_mismatch` | `AllowTearing` 与 `IMMEDIATE_ALLOW_TEARING` 两侧不一致；表外间隔不判 |

`struct d3d12_present_flags`：`blt`、`flip`、`prefer_right`、`temporary_mono`、`allow_tearing`、`allow_flexible_refresh`、`no_scanout_transform` 七位各一个布尔，`reserved_bits` 是位 7～31。

`struct d3d12_present_dirty_rects`：`count` 是 `DirtyRects`，`array_present` 是 `pDirtyRects` 非空，`inconsistent` 是"个数非 0 而数组为空"。

## 拒绝原因

判定分四处：入口先判出参指针与入参；命令列表由录制入口的公共解析判状态（未建出、Bundle、已关闭的列表与出错态都在这里被拒）；入口再判队列句柄；面与目的的十二条由 `d3d12_present_check` 判定，只有第一个不合格的条件被回答。队列的呈现句柄取不到是入口的最后一处拒绝。

| `enum d3d12_present_reject` | 条件 | 原因短语 |
|---|---|---|
| `D3D12_PRESENT_OK` | 收下 | `presentable` |
| `D3D12_PRESENT_REJECT_NULL_SURFACES` | `phSurfacesToPresent` 为空 | `the surface array is NULL` |
| `D3D12_PRESENT_REJECT_NO_SURFACE` | `SurfacesToPresent` 为 0 | `no surface is presented` |
| `D3D12_PRESENT_REJECT_SURFACE_COUNT` | `SurfacesToPresent` 不为 1 | `only one surface can be presented at a time` |
| `D3D12_PRESENT_REJECT_NULL_SURFACE` | 源句柄为空 | `the surface handle is NULL` |
| `D3D12_PRESENT_REJECT_SURFACE_NOT_CREATED` | 源资源没有建出 | `the source resource is not created` |
| `D3D12_PRESENT_REJECT_SURFACE_NOT_DISPLAYABLE` | 源不是可显示资源 | `the source resource is not a displayable resource` |
| `D3D12_PRESENT_REJECT_SURFACE_NO_ALLOCATION` | 源没有分配句柄 | `the source resource has no allocation` |
| `D3D12_PRESENT_REJECT_SURFACE_SUBRESOURCE` | 源子资源不为 0 | `the source sub-resource index is not 0` |
| `D3D12_PRESENT_REJECT_DST_NOT_CREATED` | 目的资源没有建出 | `the destination resource is not created` |
| `D3D12_PRESENT_REJECT_DST_NOT_DISPLAYABLE` | 目的不是可显示资源 | `the destination resource is not a displayable resource` |
| `D3D12_PRESENT_REJECT_DST_NO_ALLOCATION` | 目的没有分配句柄 | `the destination resource has no allocation` |
| `D3D12_PRESENT_REJECT_DST_SUBRESOURCE` | 目的子资源不为 0 | `the destination sub-resource index is not 0` |

目的的四条只在 `hDstResource` 非空时看。

拒绝时入口经 `d3d12_cmd_list_backend_failed` 报告 `E_INVALIDARG`；队列的呈现句柄取不到时报告后端返回的码。命令列表据此进入出错态，提交时整批拒绝。Bundle 与已关闭的列表由公共解析拒绝，没有可报告的列表错误。

## 日志行

日志行的格式、详细开关与大小上限见[日志](../../loading/logging/README.md)（`D12-LOAD-LOG`）。下面是本模块的行。行末的 `return E_INVALIDARG (0x80070057)` 指经命令列表的错误回调报告给运行时的码；`pfnPresent` 本身没有返回值。

| 触发 | 日志行的关键内容 |
|---|---|
| 收下，前 8 次、参数变化或详细开关打开 | `pfnPresent: src=<源资源> sub-resource <n> hSrcAllocation=0x<x>, dst=<目的资源> hDstAllocation=0x<x>, FlipInterval=<n> (<名字>) Flags=0x<x> AllowTearing=<0/1> VidPnSourceID=<n> PrivateDriverDataSize=<n>; hContext=<句柄> hHwQueue=<句柄>, AddedGpuWork=0 BackBufferMultiplicity=1 SyncIntervalOverrideValid=0; command list <列表> queue <队列>, present #<次数>` |
| 详细开关打开（每次呈现） | `pfnPresent: OptimizeForComposition=<n> DirtyRects=<n> pDirtyRects=<指针>, Flags bits blt=<0/1> flip=<0/1> prefer-right=<0/1> temporary-mono=<0/1> allow-tearing=<0/1> allow-flexible-refresh=<0/1> no-scanout-transform=<0/1> reserved=0x<x>; command list <列表> queue <队列>`；个数非 0 而数组为空时指针后跟 `(DirtyRects is not zero but the array is NULL, the rects are ignored)` |
| 收下，参数没变且次数是 600 的整数倍 | `pfnPresent: <次数> presents so far, the parameters are unchanged since the last full line: src=… dst=… hContext=… hHwQueue=…, command list <列表> queue <队列>` |
| 出参指针为空 | `pfnPresent: invalid argument: out_present is NULL (field out_present), command list <列表>, the present is not prepared, return E_INVALIDARG (0x80070057)` |
| 入参为空 | `pfnPresent: invalid argument: pArgs is NULL (field pArgs), command list <列表>, the three outputs keep zero, return E_INVALIDARG (0x80070057)` |
| 命令列表未建出、Bundle、已关闭或出错态 | `<入口>: command list <列表> was not created (magic 0x<x>), the call is rejected` 或 `<入口>: command list <列表> is <状态>, the call is rejected`；入口名是 `pfnPresent` |
| 队列句柄为空或对象没有建出 | `pfnPresent: invalid argument: hCommandQueue=<指针> (field hCommandQueue, not a created queue), command list <列表>, the three outputs keep zero, return E_INVALIDARG (0x80070057)` |
| 面数组为空 | `pfnPresent: invalid argument: phSurfacesToPresent is NULL (field phSurfacesToPresent), SurfacesToPresent=<n>, command list <列表> queue <队列>, the three outputs keep zero, …` |
| 面数为 0 | `pfnPresent: invalid argument: SurfacesToPresent=0 (field SurfacesToPresent), there is no surface to present; phSurfacesToPresent=<指针>, …` |
| 面数不为 1 | `pfnPresent: unsupported: SurfacesToPresent=<n> (field SurfacesToPresent), only one surface can be presented at a time and this driver does not present stereo; object: surfaces[0]=<句柄> surfaces[1]=<句柄>, command list <列表> queue <队列>, …`；面数不是 2 时 `surfaces[1]` 写 0 |
| 源句柄为空 | `pfnPresent: invalid argument: phSurfacesToPresent[0].hSurface is NULL (field phSurfacesToPresent[0].hSurface), SurfacesToPresent=<n>, …` |
| 源资源没有建出 | `pfnPresent: invalid argument: source resource <资源> is not a created resource (field phSurfacesToPresent[0].hSurface), SubResourceIndex=<n>, …` |
| 源不是可显示资源 | `pfnPresent: unsupported: source resource <资源> (ResourceType=<n>, heap Flags=0x<x>) is not a displayable resource (field phSurfacesToPresent[0].hSurface), SubResourceIndex=<n>, …` |
| 源没有分配 | `pfnPresent: unsupported: displayable source resource <资源> (heap Flags=0x<x>) has no allocation handle (field phSurfacesToPresent[0].hAllocation=0), SubResourceIndex=<n>, …` |
| 源子资源不为 0 | `pfnPresent: invalid argument: source resource <资源>: SubResourceIndex=<n> (field phSurfacesToPresent[0].SubResourceIndex), one allocation per resource so only 0 can be presented; …` |
| 目的资源没有建出 | `pfnPresent: invalid argument: destination resource <资源> is not a created resource (field hDstResource), DstSubResourceIndex=<n>, …` |
| 目的不是可显示资源 | `pfnPresent: unsupported: destination resource <资源> (ResourceType=<n>, heap Flags=0x<x>) is not a displayable resource (field hDstResource), DstSubResourceIndex=<n>, …` |
| 目的没有分配 | `pfnPresent: unsupported: displayable destination resource <资源> (heap Flags=0x<x>) has no allocation handle (field hDstResource hAllocation=0), DstSubResourceIndex=<n>, …` |
| 目的子资源不为 0 | `pfnPresent: invalid argument: destination resource <资源>: DstSubResourceIndex=<n> (field DstSubResourceIndex), one allocation per resource so only 0 can be presented; …` |
| 队列的呈现句柄取不到 | `pfnPresent: the present handles of queue <队列> cannot be read (field hCommandQueue): hContext=NULL, hHwQueue=NULL, HRESULT 0x<x>; command list <列表>, the three outputs keep zero` |
| 后端交回的运行时上下文为空 | `pfnPresent: queue <队列> has no runtime context (field hContext): the queue's kernel context has no runtime context registered, the present cannot be ordered after the queue's work; command list <列表>, the three outputs keep zero, return E_FAIL (0x80004005)` |
| 后端说有硬件队列、句柄为 0 | `pfnPresent: queue <队列> reports a hardware queue with handle 0 (field hHwQueue), no hardware queue is handed to the runtime, command list <列表>` |
| 间隔在表外 | `pfnPresent: unsupported: FlipInterval=<n> (field FlipInterval, Flags=0x<x> AllowTearing=<0/1>) is not one of DXGI_DDI_FLIP_INTERVAL_IMMEDIATE (0) to DXGI_DDI_FLIP_INTERVAL_IMMEDIATE_ALLOW_TEARING (5); the value goes to the runtime and the kernel as is, this driver does not override it (SyncIntervalOverrideValid=0), object: command list <列表> queue <队列> src <源资源>, present #<次数>` |
| 撕裂标志与间隔不一致 | `pfnPresent: Flags.AllowTearing=<0/1> with FlipInterval=<n> (<名字>) (field Flags.AllowTearing, FlipInterval): tearing needs AllowTearing together with DXGI_DDI_FLIP_INTERVAL_IMMEDIATE_ALLOW_TEARING (5), this driver rewrites neither; object: command list <列表> queue <队列> src <源资源>, present #<次数>` |
| 私有数据大小（第一次查询） | `pfnGetPresentPrivateDriverDataSize: Flags=0x<x> SurfacesToPresent=<n> FlipInterval=<n> VidPnSourceID=<n>, the driver asks for no private data, return 0` |
| 私有数据大小，入参为空 | `pfnGetPresentPrivateDriverDataSize: invalid argument: pArgs is NULL, no private data is asked, return 0` |
| Blt 呈现：登记成功（每条队列一次） | `pfnPresent: blt present: queue <队列>: the copy program is registered with its context` |
| Blt 呈现：登记失败（仍然交出，只丢这一帧） | `pfnPresent: blt present: the copy program is not registered with the context of queue <队列> (escape 0xc41 status 0x<x>, HRESULT 0x<x>[, the copy program was not built]): the kernel refuses a blt present on a context without a registration (STATUS_NOT_SUPPORTED), this frame is handed over and dropped by the kernel, the device is kept` |
| Blt 呈现：拷贝程序建不成（PanVK 一侧） | `pfnPresent: the present copy program was not built on device <设备> (VkResult <n>, HRESULT 0x<x>); the input is the same every time, it is not built again on this device`；内存不足时句尾是 `it is built again at the next blt present` |
| Blt 呈现：取不到中转资源（不报列表错误） | `pfnPresent: blt present: no staging for source <资源> (format <源格式> -> <中转格式>, <宽>x<高>, HRESULT 0x<x>), command list <列表> queue <队列>: the three outputs keep zero, no error is reported to the runtime, this frame is dropped and the device is kept`；其上一行是建堆或图像失败的原因 |
| Blt 呈现：屏障录制失败 | `pfnPresent: blt present: recording the barrier before the copy into staging <资源> failed (HRESULT 0x<x>), command list <列表>, the three outputs keep zero`；码经命令列表的错误回调报告 |
| 中转资源建立 | `pfnPresent: blt staging <对象> created: format <n>, <宽>x<高>, pitch=<n>, size=<n>, hAllocation=0x<x>, resource <资源> (creation #<n>)` |
| 中转资源换下 | `pfnPresent: blt staging <对象> retired: format <n>, <宽>x<高> (least recently used of 4) -> format <n>, <宽>x<高>, released after point <n> of queue <队列> (retirement #<n>)` |
| 中转资源释放 | `pfnPresent: blt staging <对象> released: format <n>, <宽>x<高>, retire point <n> (release #<n>)` |
| 读换下资源的完成点失败 | `pfnPresent: blt staging <对象>: reading completion point <n> of queue <队列> failed (HRESULT 0x<x>), the staging is kept until the queue is destroyed` |
| 拆队列等待超时 | `pfnDestroyCommandQueue: queue <队列>: waiting for the last submission point timed out, the GPU may still read its <n> blt staging resource(s) (<n> in use, <n> retired), they are not released` |

建立、换下与释放三种行前 8 次逐条写，之后每 64 次写一行。

拒绝的行每条原因只写第一次，之后只计数；计数在适配器关闭时由 `d3d12_log_summary` 汇总，写成 `pfnPresent:<key> x<次数>`。

## 单测

两个单测都在套件 `d3d12` 里：

| 名称 | 文件 | 测什么 |
|---|---|---|
| `D12-PRES-FLIP` | `src/panfrost/d3d12/tests/d3d12_present_test.c` | 两个入口：经呈现区装表后在假运行时与假后端上调用 |
| `D12-PRES-FLIP (rules)` | `src/panfrost/d3d12/tests/d3d12_present_rules_test.c` | 纯函数：不建设备，直接输入取值 |

`D12-PRES-FLIP` 的用例经呈现区把设备核心表与命令列表表装好，在假运行时与假后端上建出设备、命令池、录制器、列表、队列与两只堆，再经表里的 `pfnPresent` 调用。

覆盖：三个出参逐字段（源与目的的分配、其余 64 项为 0、`AddedGpuWork`、`BackBufferMultiplicity`、同步间隔、`hContext`、两个计数、硬件队列句柄），`FlipInterval` 0～5、`VidPnSourceID` 0、1 与 `D3DDDI_ID_UNINITIALIZED`、`Flags` 的 0 与 `AllowTearing` 各一遍；两个可空出参为空；硬件队列有、无与句柄为 0；`hDstResource` 为空；面数组为空、面句柄为空、面数 0、面数 2、源子资源 1、源未建、源不是可显示资源、源没有分配、目的未建、目的不是可显示资源、目的子资源 1、队列句柄为空、队列没有建出、队列的呈现句柄取不到、后端交回的运行时上下文为空、Bundle 列表与已关闭的列表各一次。每个拒绝用例都核三个出参保持零值；除 Bundle 与已关闭的列表（没有可报的列表对象）、队列呈现句柄取不到的那一条（报后端返回的码）与上下文为空的那一条（报 `E_FAIL`）外，各报告一次 `E_INVALIDARG`。另核私有数据大小恒 0、入参为空回 0，日志节奏的前 8 次、参数变化与第 600 次，以及详细开关下每次都写。

间隔与撕裂：`FlipInterval` 0～5 收下且不写原因行；6、7 与 `0xFFFFFFFF` 收下、不覆盖（`SyncIntervalOverrideValid` 为假、`SyncIntervalOverride` 为 0）、全参数行标 `out-of-table`，原因行只写第一次；`AllowTearing` 与间隔的四组（置与不置 × 间隔 0 与 5）各一遍，不一致的两组只写一行；`Flags` 每一位与保留位都收下。`SurfacesToPresent=2` 的那一次另外核原因行里的两个面句柄与命令队列。脏矩形与 `OptimizeForComposition` 只在详细开关打开时出现，0、1、4 个与数组为空各一遍。最后一组按开发板实测的注册值与能力回答：两项翻转能力都为 1（间隔 5 加 `AllowTearing`）与没有硬件队列（`HwSch` 不存在）两条路径。

`D12-PRES-FLIP (rules)` 覆盖：间隔 0～5 原值回给调用方、6、7、`0x7FFFFFFF` 与 `0xFFFFFFFF` 的 `known` 为假、`interval` 为占位的 `ONE`；`Flags` 的每一位与保留位（位 7、位 31、全 1）；`AllowTearing` 与间隔的四种组合与表外间隔不判不一致；六个间隔的名字与表外取值的名字；脏矩形的 0、1、4 个与数组为空。

堆描述与资源描述的字段取开发板实测的取值（堆 `Flags=0x36` 含 `PRIMARY`、资源 `Layout=1`、`Flags=0x11`）；用例把宽高取 64，两种布局的行距都是 256。分配句柄由假运行时按开发板实测的 `0x40000740` 起依次给出。

命令：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir mesa\build\pres-x64
```
