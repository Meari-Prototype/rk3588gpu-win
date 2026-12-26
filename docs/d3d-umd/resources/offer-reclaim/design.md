# 显存让出与收回的设计

本文件写显存让出与收回的工作原理、各微模块的流程与设计选择。职责、组成与代码位置见 [README.md](README.md)，接口、日志行与开关见 [reference.md](reference.md)。

## 概述

让出与收回按五个微模块分层，每层只管一件事：

| 微模块 | 输入 | 输出 |
|---|---|---|
| DXGI 入口（`D3D-RES-OFFER-DXGI`） | 运行时的资源句柄数组与优先级 | 每个资源是否已让出、是否已丢弃 |
| 资源的让出与收回（`D3D-RES-OFFER-RSRC`） | 一个资源 | 这个资源的全部 BO |
| BO 级（`D3D-RES-OFFER-BO`） | 一块 BO | 该 BO 的分配是否已让出、分页 fence |
| 传输层（`D3D-RES-OFFER-XPORT`） | 分配句柄列表 | VidMm 的返回码与逐分配结果 |
| BO 缓存的可驱逐钩子（`D3D-RES-OFFER-CACHE`） | 闲置 BO | 驱动自己的让出与收回，不经应用 |

共用数据三处：`pan_wddm_kmod_bo` 上的 `offered` 标记与 `cpu_map`、VM 上的 `paging_pending`、panfrost 资源上的 `valid.data`、`valid.crc` 与 `valid_buffer_range`。前两处归 kmod 一侧，第三处归 panfrost 一侧。

VidMm 何时丢弃内容、收回时怎样判定内容状态，见 [dxgkrnl 的"让出与收回"](../../../external/dxgkrnl/paging-segments.md#让出与收回)。本模块的结论：让出成功即分配进入已让出状态，内容随时可能被丢弃，收回时按逐分配结果报告内容状态。

## D3D-RES-OFFER-XPORT 传输层

### 触发条件

当 BO 级入口或资源级入口要让出或收回一块分配时，经 `pan_wddm_xport` 的 `offer_allocations` 与 `reclaim_allocations` 调到这里。KMT 传输与回调传输各有一套实现，回调传输优先。

### 两条传输的分工

| 传输 | 让出 | 收回 | 参数检查 |
|---|---|---|---|
| 回调传输 | `pan_wddm_xport_d3dddi.c` 的 `rt_offer_allocations` | 同文件的 `rt_reclaim_allocations` | 本文件先挡，再调回调 |
| KMT 传输 | `pan_wddm_xport_kmt.c` 的 `kmt_offer_allocations` | 同文件的 `kmt_reclaim_allocations` | 结构原样转发，由 VidMm 判 |

### 流程

回调传输的让出分这四步：

1. `NumAllocations` 为 0 时直接返回 0，不调回调。
2. 优先级不在 `D3DKMT_OFFER_PRIORITY_LOW` 到 `D3DKMT_OFFER_PRIORITY_AUTO`（1～4）时返回 `0xC000000D`，不调回调。
3. `pResources` 非空、或 `HandleList` 为空时返回 `0xC000000D`，不调回调。本后端没有分配句柄与运行时资源句柄的映射，只支持按分配句柄让出。
4. 有 `pfnOfferAllocations2Cb` 时用带 `Flags` 的新结构，否则退回 `pfnOfferAllocationsCb`，一个都没有时返回 `0xC0000002`。

回调传输的收回按这些规则做：

1. 只接受 `HandleList` 加 `pResults` 的参数组合，否则返回 `0xC000000D`。
2. 优先用 `pfnReclaimAllocations3Cb`，退回 `pfnReclaimAllocations2Cb`，再退回 `pfnReclaimAllocationsCb`。
3. 新回调的三态结果原样回填，越界值按 `DISCARDED` 处理，由 `rt_reclaim_check_results` 判定。
4. 旧回调返回的是 BOOL，`rt_reclaim_bools_to_results` 把它折成 `OK` 或 `DISCARDED`。
5. 最早的回调不返回分页 fence，出参写 0；它返回 `E_PENDING` 时写原因并按失败处理。
6. 返回码经 `rt_hr_to_nt` 折算：HRESULT 转 NTSTATUS，设备转返回 `0xC00002B6`，参数无效转 `0xC000000D`。

### 本层要守的系统规则

| 规则 | 原因 | 依据 |
|---|---|---|
| 收回返回 0 或 `STATUS_PENDING` 时，分页 fence 与逐分配结果才有效 | VidMm 已清除分配的让出状态，换入尚未完成；其余返回值没有已受理的依据 | `[SDK: um/d3dumddi.h:3744-3753、:4070-4080]`，dxgkrnl 一侧的判定见 [dxgkrnl 的"收回"](../../../external/dxgkrnl/paging-segments.md#收回) |
| 让出的 `OfferImmediately` 位不传 | DDI 结构没有这一位，`rt_offer_allocations` 只复制 `AllowDecommit`。丢掉这一位只影响让出的时机，VidMm 仍把让出排在已提交的工作之后 | `[SDK: shared/d3dukmdt.h:1700-1711；um/d3dumddi.h:4057-4064]` |
| 回调返回 `D3DDDIERR_DEVICEREMOVED` 时原样转成 `0xC00002B6` 报告给运行时 | 运行时按设备移除拆掉本设备的调用 | `[网页: learn PFND3DDDI_OFFERALLOCATIONSCB、PFND3DDDI_RECLAIMALLOCATIONSCB]` |
| 拒绝日志写明是哪个对象、哪个字段、取值多少 | 项目要求拒绝写明原因，见 [reference.md](reference.md) 的日志行 | 项目样式规范：拒绝写对象、字段与取值，见 [reference.md](reference.md) 的日志行 |

限制：回调传输按前缀读运行时的回调表，一直读到 WDDM 2.1.2 块。当运行时的接口版本低于 2.1.2 时，`pfnOfferAllocations2Cb` 与 `pfnReclaimAllocations3Cb` 两个槽位不在它给的表里，读到的不再是回调指针。开发板上的运行时版本未确认。

## D3D-RES-OFFER-BO BO 级的让出与收回

### 触发条件

当资源级入口要让出一块 BO，或 BO 缓存取出这块 BO 时，调 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_offer` 与 `pan_wddm_kmod_bo_reclaim`。

### 让出的流程

1. `wddm_bo_drop_cpu_map_locked` 丢掉这层缓存的 `Lock2` 映射。
2. `offered` 已经是真时直接返回成功，不再发内核设备命令。VidMm 那边的结果一样，多发的设备命令没有收益。
3. 按分配句柄调传输层的 `offer_allocations`，`Flags` 全 0，优先级由调用方给。
4. 返回 0 时置 `offered` 并返回成功；其余返回值按没让出处理，`offered` 与 `resident` 都不变。

让出之后，先前经 `pan_kmod_bo_mmap` 获得的 CPU 指针一律失效，让出成功与失败都一样。调用方在让出之后无条件清掉 panfrost 一侧的 `bo->ptr.cpu`，失败后要再用 CPU 得重新映射。当带 `Lock2` 映射的分配让出时，VidMm 返回 `0xC000000D`，因此先解除映射再让出。不带标志的让出在开发板上成功。

### 收回的流程

1. `offered` 为假时返回 `OK`，不发内核设备命令。分配本来就驻留。
2. 调传输层的 `reclaim_allocations`，带 `HandleList` 与逐分配结果。
3. 返回 0 或 `STATUS_PENDING` 时，`wddm_vm_record_paging_fence` 把分页 fence 并进这块 BO 所在 VM 的 `paging_pending`，再清 `offered`。fence 为 0 不记点，比现值小不倒退。
4. 找不到记点的 VM 时返回 `FAILED`，BO 保持已让出。分页 fence 没有地方记录，后续提交不会等这次换入；此时读写这块 BO 的内容会与 VidMm 的换入并发（竞态）。
5. 其余非零返回值按失败处理，BO 保持已让出。

`pan_wddm_kmod_bo_reclaim` 的返回值取 `D3DDDI_RECLAIM_RESULT` 的 `OK`、`DISCARDED`、`NOT_COMMITTED` 三值，另加本驱动所配的 `FAILED`。

当返回 `STATUS_PENDING` 时，VidMm 已清除分配的让出状态，换入还在分页队列上进行，分配仍有驻留引用 `[SDK: um/d3dumddi.h:3744-3753]`。因此本层按已受理处理：合并分页 fence、清 `offered`，再按逐分配结果返回内容状态。开发板上的实际返回值是 `0x00000103`。

### 分页 fence 的等待

`pan_wddm_kmod_vm_paging_point` 给出这块 VM 要等的分页点。提交前在 GPU 上等这个点的接线在 [panfrost Windows 后端](../../gallium/panfrost-win/README.md)（`D3D-GAL-PANF`）已有。

### 已让出的 BO 进批次

gallium 给每块进批次的 BO 打读写点，打完在同一线程提交。因此 `pan_wddm_kmod_note_offered_ref` 用线程本地变量记下被引用的已让出 BO，`pan_wddm_kmod_offered_submit_refused` 在 `pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_submit` 里看见就返回 -1，`SubmitCommand` 不发。当已让出的 BO 进批次时，内容可能已被丢弃，放它进 GPU 会读到无效数据或触发页错误。因此拒绝提交，调用方先收回再提交。

### 并发与加锁

- 让出与收回都在调用方线程上执行，不发 GPU 命令。
- BO 缓存的两个钩子在 `bo_cache.lock` 内被调用。
- 提交被拒的标记用线程本地变量，只在本线程的提交路径上读。
- 计数器不加锁，多线程下偶有偏差。

## D3D-RES-OFFER-CACHE BO 缓存的可驱逐钩子

### 触发条件

panfrost 的 BO 缓存在放入时调 `pan_kmod_bo_make_evictable`、取出时调 `pan_kmod_bo_make_unevictable`，实现在 `pan_wddm_kmod.c` 的 `wddm_bo_make_evictable` 与 `wddm_bo_make_unevictable`。Linux 的 panfrost 后端也挂这两个钩子，它的让出经 `MADVISE`，不读本模块的阈值。PanVK 不调这两个钩子，行为不变。

### 流程

放入时（`panfrost_bo_cache_put`）：

1. 先清 panfrost 一侧的 CPU 指针。
2. 读一次阈值，小于阈值或阈值为 0 时不发让出，计 `offer_skipped`。
3. 其余情况调 `pan_wddm_kmod_bo_offer`，优先级传 `D3DKMT_OFFER_PRIORITY_LOW`。缓存里的内容可以重画，用低优先级即可。

取出时（`panfrost_bo_cache_fetch`）：

1. 按大小与标志筛条目：大小不小于请求、标志完全相同才继续。判定是 `pan_bo.h` 的纯函数，单测与驱动共用。
2. 判 GPU 用完没有：`panfrost_bo_wait(entry, 0, true)`。忙时只在 Windows 上按 `PAN_BO_CACHE_WAIT_MS`（缺省 50 ms，`0` 为不等）做一次有界等待；超时或设备丢失回落到新建，不交还在用的块。
3. 让出过的块调 `pan_wddm_kmod_bo_reclaim` 收回；没让出过的不调内核。
4. 收回失败时钩子返回 `false`，调用方 `panfrost_bo_free` 这块 BO，并在同一个桶里继续找下一块；一块都没有才新建。

### 让出的阈值

阈值来自环境变量 `PAN_WDDM_OFFER_MIN_BYTES`，由 `pan_wddm_kmod_offer_min_bytes` 读取，缺省 1 MiB。`0` 表示一次让出都不发，作为回退开关。dwm 常驻，缓存里的 BO 小而多，每次让出都要提交一条内核设备命令，因此只让出不小于阈值的块。

小于阈值的 BO 留在缓存里不让出：它本来就在系统内存，VidMm 按普通分配管理。

### 收回结果与这块 BO 的可用性

| 收回结果 | 钩子返回 | 这块 BO |
|---|---|---|
| `OK` | `true` | 内容完好，计 `reclaimed` |
| `DISCARDED`、`NOT_COMMITTED` | `true` | 内容按无效处理，计 `discarded`。缓存取出的 BO 本来就不带内容，调用方当新分配的 BO 用 |
| `STATUS_PENDING` | `true` | 仍按已受理处理：合并分页 fence、清 `offered`，仍然可用 |
| 其余非零值 | `false` | 收回失败，计 `reclaim_failed`，调用方释放这块 BO |

BO 缓存清理过期 BO 时也是直接释放，不先收回：`panfrost_bo_cache_evict_stale_bos` 与 `panfrost_bo_cache_evict_all`。过期淘汰与分配失败路径只释放已空闲的块（`panfrost_bo_wait(entry, 0, true)`），过期但 GPU 还在用的留下；设备销毁时 GPU 已经不在，忙的也释放。销毁一块仍记为已让出的分配因此是常事，VidMm 对已让出的分配怎样收尾未验证。

### 计数器

计数器是 `struct pan_wddm_kmod_offer_stats`（`pan_wddm_kmod.h`），取快照用 `pan_wddm_kmod_offer_stats_get`。前六项只统计 BO 缓存钩子，`reclaim_pending` 在 BO 级入口计数，因此也包含应用的资源级收回。设备销毁时 `wddm_offer_stats_log_total` 写一行七项总数。

## D3D-RES-OFFER-RSRC 资源的让出与收回

### 触发条件

当应用调 `IDXGIDevice2::OfferResources` 或 `IDXGIDevice4::OfferResources1` 时，DXGI 入口按 `hResource` 找到资源，调 `pan_resource_wddm_offer.c` 的 `panfrost_resource_offer`。收回对应 `panfrost_resource_reclaim`。

### 流程

让出分三步：

1. 收集这个资源的全部 BO。槽位有六个：主 BO、`shadow_image`、`separate_stencil`、模板的 `shadow_image`、AFBC-P 的 `layout_bo` 与 `packed_bo`，由 `pan_resource.h` 的 `pan_resource_collect_bos` 收集。同一个 BO 只收一次，例如 `shadow_image` 与主 BO 是同一块时。
2. `panfrost_resource_offer_flush` 提交引用这个资源、尚未提交的批次。VidMm 只等已提交的工作，没提交的批次以后执行时分配可能已被丢弃。
3. `panfrost_resource_offer_unmap` 清这一层缓存的 CPU 指针，再由 `pan_resource_offer_bos` 按运行时给的优先级逐 BO 调 BO 级让出。

收回由 `pan_resource_reclaim_rsrc` 逐 BO 调 BO 级入口，再合并结果。任一 BO 返回 `DISCARDED`、`NOT_COMMITTED` 或收回失败，整个资源报"内容已丢弃"。

### 整单拒绝的条件

| 条件 | 处理 | 原因 |
|---|---|---|
| 优先级不在 1～4 | 不提交、不清映射、不调 BO 级入口，整单拒绝 | VidMm 对越界值返回 `0xC000000D`，提前挡下 |
| 有 `PAN_BO_SHARED` 的 BO | 整单拒绝，资源保持驻留 | 导入的 BO 另一个进程或另一个资源还在用，驱动无法判断该不该让出 |
| 某块 BO 让出被拒 | 其余 BO 仍然让出，整单返回失败 | 每次只让出一块，调用方按逐分配结果记日志 |

DXGI 1.2 的 `pDiscarded` 只有"内容完好"与"已丢弃"两态。当收回结果为 `DISCARDED` 或 `NOT_COMMITTED` 时，应用只看到"已丢弃"，两者无法区分。因此这两种结果都报丢弃并清有效标记，下一次渲染按无内容处理。`STATUS_PENDING` 不单独算失败或丢弃，仍按该分配的内容状态处理：pending 描述分页进度，不描述内容是否保留。

### 丢弃后清的标记

`pan_resource_discard_contents_all` 清三项：`valid.data` 的每一位、`valid.crc`、`valid_buffer_range`。模板与 `shadow_image` 各自也清。当这些标记不清时，下一次渲染会回读已失效的 AFBC 头，可能触发页错误，画面出现错乱。

## D3D-RES-OFFER-DXGI DXGI 入口的让出与收回

### 触发条件

当应用调 `IDXGIDevice2::OfferResources`、`ReclaimResources`，或 `IDXGIDevice4` 的同名 `…1` 接口时，运行时调 DXGI 基础函数表的让出与收回槽。1.2～1.4 表是 `pfnOfferResources` 与 `pfnReclaimResources`（`DxgiFns.cpp` 的 `_OfferResources`、`_ReclaimResources`）；1.5 与 1.6.1 表的让出槽是 `pfnOfferResources1`，尾部另有 `pfnReclaimResources1`（`_OfferResources1`、`_ReclaimResources1`）[SDK: um/dxgiddi.h:767-822]。整张表由 `DxgiFns.cpp` 的 `FillDxgiBaseFunctions` 按表版本一次填好。

当驱动报告的 DDI 接口为 D3D11.0 或 D3D11.1 时，运行时才给 DXGI 1.2 函数表，这张表里有这两个槽位。接口版本与开关的口径见 [D3D11.1 接口](../../loading/d3d11-1/README.md)（`D3D-LOAD-D111`）。当 `RK_UMD_D3D11` 关掉（环境变量，或 DLL 同目录有 `rk_umd_d3d11_off.txt`）时，驱动只报 D3D10.0 与 D3D10.1 接口，运行时只给 1.0、1.1 表，没有让出与收回的槽位。

`_OfferResources1` 是薄壳：`DXGI_DDI_ARG_OFFERRESOURCES1` 比 1.2 的结构多一个 `Flags`（只有 `AllowDecommit`，允许 VidMm 解提交、不是要求）[SDK: um/dxgiddi.h:596-603]，本驱动不解提交，`Flags` 非 0 时写一行 `OfferResources1 #n:`，其余字段原样交 `_OfferResources`。`_ReclaimResources1` 与 `_ReclaimResources` 共用 `ReclaimResourcesCommon`，结果按 `D3DDDI_RECLAIM_RESULT` 逐项写。11.1 接口档（`RK_UMD_DDI=111`）的运行时给 1.2 表，`IDXGIDevice4` 的两个 `…1` 接口落到 1.2 表的两个入口。

### 流程

按句柄找资源、逐个让出与收回、逐项回填 `pDiscarded` 的公共逻辑在 `DxgiOffer.h` 的 `d3d10umd_offer::OfferAll` 与 `ReclaimAll`，优先级判定在 `PriorityAccepted`。

| 项 | 做法 | 原因 |
|---|---|---|
| 找资源 | 每次操作之前按 `hResource` 当场解析 | 交换链缓冲经 `RotateResourceIdentities` 轮换过身份，当场解析得到的是当前那份资源 |
| 让出 | 每个资源调 `panfrost_resource_offer`，优先级原样传下去 | 见 `D3D-RES-OFFER-RSRC` |
| 一块资源没让出 | 其余资源照样让出，返回 `S_OK` | 让出是尽力而为；共享 BO 与 BO 级被拒只影响那一块 |
| 收回 | 每个资源调 `panfrost_resource_reclaim` | 不收回时分配一直停在已让出的状态 |
| `pDiscarded` | 给了就逐项写 `0`（内容完好）或 `1`（已丢弃）；为 `NULL` 时不写 | 运行时可以不查询这个结果，资源仍然要收回 |
| 让出时句柄找不到资源 | 先解析全部句柄，有一个找不到就一个资源都不让出（平铺池也不让出），返回 `E_INVALIDARG` | 应用看到让出失败就不会对这批资源调收回，已让出的资源会一直停在可丢弃的状态 |
| 收回时句柄找不到资源 | 其余资源照样收回，返回 `E_INVALIDARG` | 不收回的分配一直停在已让出的状态；找不到的那一项没有让出过，内容不会被丢 |
| 优先级不在 1～4 | 整单拒绝，返回 `E_INVALIDARG`，一个 BO 都不动 | VidMm 对越界值返回 `0xC000000D`，提前挡下 |
| 设备已移除 | 返回 `D3DDDIERR_DEVICEREMOVED` | 与其它 DXGI 入口一致 |

软件档（panfrost 没编入）没有资源级让出：两个入口收下不动内容，返回 `S_OK`，收回的 `pDiscarded` 逐个为 `FALSE`，日志写明。优先级检查在 `#if` 之外，软件档也执行，因此优先级越界时整单返回 `E_INVALIDARG`。

`bos` 字段由 `panfrost_resource_bo_count` 数出，是六个槽位里非空的个数。一块资源让出被拒时它的 BO 已经算进 `bos`，实际让出的块数看 BO 级的日志与计数器。

设备创建日志的表版本串里还写着 `offer/reclaim not wired yet`。这一串在 `UmdPolicy.h`，不属于本模块，以 [reference.md](reference.md) 的日志行为准。

## 依赖的原因

- 五个微模块按层分工，共用同一套传输层函数表与 BO 登记记录，彼此之间不算依赖。
- 让出与收回都按分配句柄发到 VidMm，`Lock2` 映射的在用计数决定让出能否受理，收回的分页 fence 要记在 VM 上并在提交时等待。当设备的分配、映射与分页操作还没有实现时，BO 级没有让出与收回的对象，分页 fence 也没有记账的地方。因此本模块依赖[设备与显存](../../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`）；缺了它，本模块无从实现，也无法在开发板上验证。
- 已让出的 BO 被批次引用时要由提交入口拒绝，判定在 `pan_wddm_kmod_offered_submit_refused`，调用点在 `pan_wddm_kmod_group_submit`。当提交入口没有接入这条判定时，已让出的 BO 会带着可能已丢弃的内容进 GPU。因此本模块依赖[任务提交](../../../umd-common/kmod-win/submission/README.md)（`UMC-KMOD-SUB`）；缺了它，这条规则无法在开发板上验证。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 让出前提交引用该资源的批次 | 当批次尚未提交时，VidMm 只排在已提交的工作之后，该批次以后执行会写入可能已被丢弃的分配。因此先提交，让让出排在全部 GPU 工作之后。 | 只记录未提交的批次，让出之后再补 | `[网页: learn PFND3DDDI_OFFERRESOURCES、PFND3DDDI_OFFERALLOCATIONSCB]` |
| 让出前解除 BO 的常驻 CPU 映射 | 当分配仍有 CPU 映射时，VidMm 对在用计数非 0 的让出返回 `0xC000000D`，让出不成功。因此在调传输层之前先 `Unlock2`，再发让出。 | 保留映射，让 VidMm 判 | 开发板实测；在用计数的含义见 [dxgkrnl 的"让出"](../../../external/dxgkrnl/paging-segments.md#让出)，该计数是否就是锁定计数未确认 |
| 让出之后无条件清 panfrost 的 `bo->ptr.cpu` | 当 kmod 已丢掉 `Lock2` 映射时，旧指针指向的页可能已不驻留，成功与失败都一样。因此调用方无条件清掉这一层的指针。 | 只在让出成功时清指针 | 开发板实测 |
| 收回用带回分页队列的回调，并等回来的分页 fence | 当分配还有驻留引用时，VidMm 在分页队列上排换入并返回分页 fence。不等这个点时，后续提交会读未换入的页。 | 收回后立即提交，不等 fence | `[SDK: um/d3dumddi.h:3744-3753]` |
| 收回返回 `STATUS_PENDING` 按已受理处理 | 当 VidMm 已清除让出状态、换入尚未完成时，返回 `STATUS_PENDING` 而逐分配结果与分页 fence 仍然有效。因此合并 fence、清 `offered`，不再收回一次。 | 按失败处理，BO 保持已让出 | 开发板实测 |
| 收回的其它非零返回值一律按失败处理，BO 保持已让出 | 没有已受理与有效 fence 的依据时，内容会与 VidMm 的换入并发（竞态）。因此按"已丢弃"处理最安全。 | 按内容完好返回，交回调用方 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_reclaim` |
| 回调的选用顺序为新回调优先、逐级退到旧回调 | 当运行时的接口版本较低时，新回调槽位不在它给的表里。逐级退回能用上的最高版本回调，缺的字段自己补。 | 只支持新回调，缺了就返回不支持 | `[SDK: um/d3dumddi.h:3736-3753]` |
| 最早的回调返回 `E_PENDING` 时按失败处理 | 这一版回调不返回分页 fence，没有可等的点。因此把 pending 折算成失败，并写明缺少 `PagingFenceValue`。 | 当成已受理 | `[SDK: um/d3dumddi.h:3736-3753]` |
| 传输层先挡下越界优先级与按资源句柄的请求 | 本后端没有分配句柄与运行时资源句柄的映射，越界优先级到 VidMm 也只是返回 `0xC000000D`。先挡下可省一条内核设备命令，并写明原因。 | 原样转发，由 VidMm 拒 | `pan_wddm_xport_d3dddi.c` 的 `rt_offer_allocations` |
| 资源级让出前按 1～4 整单检查优先级 | 当优先级越界时，逐 BO 让出会一块块被拒，每块都发一条内核命令。整单先挡下，一个 BO 都不动。 | 逐块试 | `DxgiOffer.h` 的 `PriorityAccepted` |
| 有共享 BO 时整单拒绝让出 | 导入的 BO 还被另一个进程或另一个资源使用，驱动无法判断让出会不会影响别人。因此不让出，资源保持驻留。 | 按引用计数决定 | `pan_resource_wddm_offer.c` 的 `panfrost_resource_offer` |
| 收回报丢弃时清三项有效标记 | 当内容已丢弃时，旧标记会让下一次渲染回读失效的 AFBC 头，可能页错误或画面错乱。因此 `valid.data`、`valid.crc`、`valid_buffer_range` 一起清。 | 只清 `valid.data` | `pan_resource.h` 的 `pan_resource_discard_contents_all` |
| BO 缓存的让出加阈值 | 当 dwm 常驻、缓存里的 BO 小而多时，每次让出都要提交一条内核设备命令。因此只让出不小于阈值的块。 | 全部让出，不设阈值 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_offer_min_bytes` |
| 取出时收回失败的 BO 直接释放，并在同一个桶里继续找 | 当收回失败时，这块 BO 仍记为已让出，内容不确定。继续使用会把未换入的页送进 GPU。因此交给 `panfrost_bo_free`，再找下一块。 | 保留这块 BO，等下次收回 | `pan_bo.c` 的 `panfrost_bo_cache_fetch` |
| 已让出的 BO 进批次时拒绝提交 | 当内容可能已被丢弃时，GPU 读它会读到无效数据或触发页错误。因此拒绝提交，先收回。 | 提交前自动收回 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_note_offered_ref` |
| 让出的阈值每次判定时读一次环境变量 | 当进程已在运行时，重启才能改阈值会让上板验证变慢。每次放入前读一次，设了之后下一次放入就生效。 | 只在设备创建时读一次 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_offer_min_bytes` |
| 阈值解析只接受十进制与 `0x` 十六进制，其余返回缺省值 | 当 `strtoull` 把 `-1` 读成 `ULLONG_MAX` 时，照收等于悄悄关掉让出。因此首字符不是数字的取值按"不是数字"处理，返回缺省并写一次日志。 | 用 `strtoull` 的结果照收 | `pan_wddm_kmod.c` 的 `wddm_offer_min_bytes_not_a_size` |
| 设备销毁时写一行七项计数器总数 | 当计数器只在前 8 条日志里出现时，上板看不出有没有发生过让出。销毁时补一行总数，一条日志就能判读。 | 只靠前 8 条日志 | `pan_wddm_kmod.c` 的 `wddm_offer_stats_log_total` |
| DXGI 入口每次操作前按 `hResource` 当场解析资源 | 当交换链缓冲经 `RotateResourceIdentities` 轮换过身份时，缓存的解析结果指向旧资源。因此当场解析。 | 在资源对象里缓存句柄到资源的映射 | `DxgiOffer.h` 的 `OfferAll` |
| 一块资源没让出时其余仍然让出并返回 `S_OK` | 当让出只是省显存的机会时，部分成功对应用有效，整单失败反而让应用以为显存没省下来。因此逐资源处理，只把找不到的句柄算失败。 | 整单返回失败 | `DxgiFns.cpp` 的 `_OfferResources` |
| 1.5 与 1.6.1 表的让出槽填类型相符的 `_OfferResources1` | 两个参数结构不同，按 1.2 的类型写进 1.5 的槽靠的是前缀相同，类型不符 | 1.5 的让出槽写 1.2 的 `_OfferResources` | `[SDK: um/dxgiddi.h:596-603、767-791]` |
| 应用级让出的链路分五层实现，BO 级入口只接受分配句柄 | 当让出的对象可能是资源、也可能只是驱动自己的缓存时，五层各自只处理一种对象，BO 级只接受分配句柄，映射与分页 fence 的归属清楚。 | 一个入口同时处理资源与句柄列表 | `pan_wddm_xport_d3dddi.c` 的 `rt_offer_allocations` |
