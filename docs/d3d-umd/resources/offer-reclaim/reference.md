# 显存让出与收回的参考

本文件写让出与收回的接口入口、日志行、开关与计数器。工作原理见 [design.md](design.md)。

## 接口

| 入口 | 提供方 | 参数 | 说明 |
|---|---|---|---|
| `pfnOfferResources` | 运行时的 DXGI 1.2 表 | `DXGI_DDI_ARG_OFFERRESOURCES` | 应用让出一批资源，落到 `DxgiFns.cpp` 的 `_OfferResources` |
| `pfnReclaimResources` | 运行时的 DXGI 1.2 表 | `DXGI_DDI_ARG_RECLAIMRESOURCES` | 应用收回一批资源，落到 `DxgiFns.cpp` 的 `_ReclaimResources` |
| `offer_allocations` | `pan_wddm_xport` | `D3DKMT_OFFERALLOCATIONS *` | KMT 传输经 `D3DKMTOfferAllocations`；回调传输用 `pfnOfferAllocations2Cb`，退到 `pfnOfferAllocationsCb` |
| `reclaim_allocations` | `pan_wddm_xport` | `D3DKMT_RECLAIMALLOCATIONS2 *` | KMT 传输经 `D3DKMTReclaimAllocations2`；回调传输用 `pfnReclaimAllocations3Cb`，退到 `pfnReclaimAllocations2Cb`，再退到 `pfnReclaimAllocationsCb` |
| `pan_wddm_kmod_bo_offer` | `pan_wddm_kmod.c` | `dev`、`bo`、`priority`（1～4） | 让出一块 BO，返回是否已让出 |
| `pan_wddm_kmod_bo_reclaim` | `pan_wddm_kmod.c` | `dev`、`bo` | 收回一块 BO，返回 `OK`、`DISCARDED`、`NOT_COMMITTED` 或 `FAILED` |
| `panfrost_resource_offer` | `pan_resource_wddm_offer.c` | `pctx`、`rsrc`、`priority` | 让出一个资源的全部 BO |
| `panfrost_resource_reclaim` | `pan_resource_wddm_offer.c` | `rsrc` | 收回一个资源，返回是否要报"内容已丢弃" |
| `panfrost_resource_bo_count` | `pan_resource_wddm_offer.c` | `rsrc` | 六个槽位里非空的块数，供 `OfferResources` 日志的 `bos` 字段 |
| `pan_kmod_bo_make_evictable` | `pan_bo.c` 调用，实现在 `pan_wddm_kmod.c` | `bo` | BO 放入缓存时让出，无返回值 |
| `pan_kmod_bo_make_unevictable` | `pan_bo.c` 调用，实现在 `pan_wddm_kmod.c` | `bo` | BO 取出时收回，返回这块 BO 能不能用 |
| `pan_wddm_kmod_offer_stats_get` | `pan_wddm_kmod.c` | 输出 `struct pan_wddm_kmod_offer_stats` | 取计数器快照 |

`D3DDDI_DEVICECALLBACKS` 里本模块用到五个回调槽位：`pfnOfferAllocationsCb`、`pfnOfferAllocations2Cb`、`pfnReclaimAllocationsCb`、`pfnReclaimAllocations2Cb`、`pfnReclaimAllocations3Cb`。`CreateDevice`（`Device.cpp`）的日志列出这五个的有无。

## DXGI 1.5 / 1.6.1 表的状态

DXGI 1.5 与 1.6.1 表的 `pfnOfferResources1` 与 `pfnReclaimResources1` 由 `DxgiFns.cpp` 的 `FillDxgiBaseFunctions` 按表版本填成 `_OfferResources1`、`_ReclaimResources1`。板上的运行时给的是 1.2 表，`IDXGIDevice4` 的 `OfferResources1`、`ReclaimResources1` 落到 1.2 表这两个入口（开发板实测）。

## 返回码

| 情形 | 返回 |
|---|---|
| 越界优先级、按资源句柄请求、收回参数不合法 | `0xC000000D`（`STATUS_INVALID_PARAMETER`），DXGI 入口返回 `E_INVALIDARG` |
| 运行时没给任何让出或收回回调 | `0xC0000002`（`STATUS_NOT_IMPLEMENTED`） |
| 设备已移除 | `0xC00002B6`（`STATUS_DEVICE_REMOVED`），DXGI 入口返回 `D3DDDIERR_DEVICEREMOVED` |
| 收回返回 `0x00000103`（`STATUS_PENDING`） | 按已受理处理，分页 fence 与逐分配结果有效 |
| 最早的收回回调返回 `E_PENDING`（`0x8000000A`） | 按失败处理，fence 出参为 0 |

## 开关

| 名称 | 取值 | 缺省值 | 生效时机 | 说明 |
|---|---|---|---|---|
| `PAN_WDDM_OFFER_MIN_BYTES` | 字节数。十进制，或 `0x` 开头的十六进制 | `1048576`（1 MiB） | 每次 BO 缓存放入、判定之前读一次 | 不小于阈值的 BO 才让出。`0` 表示一次让出都不发，作为回退开关。前导 `0` 按十进制读，`0100000` 是 100000，不是八进制 32768 |
| `RK_UMD_D3D11` | 环境变量，`0` 为关；或 DLL 同目录放 `rk_umd_d3d11_off.txt` | 开 | 建设备时读 | 开着时驱动报 D3D11.0 与 11.1 接口，运行时才给 DXGI 1.2 表，表里填 `pfnOfferResources` 与 `pfnReclaimResources`。关掉时运行时只给 1.0、1.1 表，没有这两个槽位。`RK_UMD_FL100` 开着时不追加 11.x 项 |
| `PAN_BO_CACHE_WAIT_MS` | 毫秒，`0` 为不等 | `50` | 每次 BO 缓存取出判定之前读 | 缓存取出的块还被 GPU 用时，Windows 后端做一次有界等待。口径见 [panfrost Windows 后端](../../gallium/panfrost-win/README.md)（`D3D-GAL-PANF`） |

- 只有 WDDM 后端读让出阈值。Linux panfrost 后端的让出经 `MADVISE`，不读它；PanVK 不调这两个钩子。
- 阈值不是数字时（空串、带单位如 `1MiB`、带尾巴、溢出、首字符不是数字的 `-1` 与 `+1048576`、前导空白）按没设处理，返回缺省值并写一次日志。

## 计数器

计数器是 `struct pan_wddm_kmod_offer_stats`（`pan_wddm_kmod.h`），不加锁，多线程下偶有偏差；日志里带的计数就是它。

| 字段 | 含义 |
|---|---|
| `offered` | 让出成功（含重复让出） |
| `offer_failed` | 让出被拒或失败，按"没让出"处理 |
| `offer_skipped` | 没发让出：小于阈值，或阈值为 0 |
| `reclaimed` | 收回成功、内容完好 |
| `discarded` | 收回返回 `DISCARDED` 或 `NOT_COMMITTED`，内容按无效处理。两种结果合用一个计数器，日志行按名字分开写 |
| `reclaim_failed` | 收回失败，调用方释放这块 BO |
| `reclaim_pending` | 所有 BO 级收回中返回 `STATUS_PENDING` 的次数，包含资源级收回与 BO 缓存收回 |

- 前六项只统计 BO 缓存钩子；`reclaim_pending` 在 BO 级入口计数，因此也包含应用的资源级收回。
- 判"阈值设 0 时没有让出"看销毁总数行的 `offered=0`，不要只搜关键字。阈值为 0 时每块放入都记 `offer_skipped`，这一行照样输出。整行不出现说明七项全为 0，例如 PanVK 不调可驱逐钩子。

## 日志行

传输层（`pan_wddm_xport_d3dddi.c`，前缀 `MESA: error:`）：

| 日志行（原文） | 含义 |
|---|---|
| `offer refused, priority=%u out of 1..4, n=%u` | 优先级越界，请求被挡，没调回调 |
| `offer refused, pResources=%p HandleList=%p n=%u, only HandleList is supported` | 按资源句柄请求，本后端不支持 |
| `offer refused, no runtime offer callback, dev=%p n=%u` | 运行时没给让出回调 |
| `reclaim refused, pResources=… HandleList=… pResults=… n=%u, need HandleList plus pResults` | 收回的参数不合法 |
| `reclaim refused, no runtime reclaim callback, dev=%p n=%u` | 运行时没给收回回调 |
| `reclaim result out of range, alloc=0x%x index=%u value=%d, treated as DISCARDED` | 回调返回的结果越界 |
| `reclaim failed, legacy ReclaimAllocationsCb returned hr=0x8000000A E_PENDING without PagingFenceValue, alloc=0x%x n=%u, treated as STATUS_UNSUCCESSFUL` | 最早的回调没有分页 fence，不能把 pending 当成功 |

BO 级（`pan_wddm_kmod.c`，前缀 `MESA: error:`；`STATUS_PENDING` 行用 `MESA: info:`）：

| 日志行（原文） | 含义 |
|---|---|
| `offer ignored, bo=%p alloc=0x%x is already offered` | 重复让出 |
| `offer refused, bo=%p alloc=0x%x size=%llu nt=0x%08lX INVALID_PARAMETER (still mapped, or the runtime rejected the handle)` | 让出返回 `0xC000000D`，按没让出处理 |
| `offer refused, bo=%p alloc=0x%x size=%llu nt=0x%08lX DEVICE_REMOVED` | 设备已移除 |
| `offer failed, bo=%p alloc=0x%x size=%llu nt=0x%08lX, treated as not offered` | 其它失败 |
| `reclaim ignored, bo=%p alloc=0x%x was not offered` | 没让出就收回 |
| `pan_wddm_kmod: reclaim returned STATUS_PENDING, bo=%p alloc=0x%x size=%llu paging_fence=0x%llX, accepted; submits wait for the paging fence` | 收回已受理，分页尚未完成。每个进程只写第一次，之后只累加 `reclaim_pending` |
| `reclaim refused, bo=%p alloc=0x%x size=%llu has no VM to record the paging fence, stays offered` | 找不到 VM，分页点没处记 |
| `reclaim failed, bo=%p alloc=0x%x size=%llu nt=0x%08lX …, stays offered` | 收回失败，按原因分三种 |
| `bo=%p alloc=0x%x was offered and is being mapped, reclaimed first` | 让出中又被映射 |
| `bo=%p alloc=0x%x is offered to VidMm and referenced by a batch, its submit will be refused` | 已让出的 BO 进了批次 |
| `submit refused, bo=%p alloc=0x%x is offered to VidMm, reclaim it before using it again` | 因此拒绝提交 |

资源级（`pan_resource.c` 与 `pan_resource.h`，前缀 `MESA: error:`）：

| 日志行（原文） | 含义 |
|---|---|
| `panfrost: offer refused, rsc=%p priority=%u out of 1..4, the BO-level offer was not called` | 优先级越界，整单拒绝 |
| `panfrost: offer refused, rsc=%p bo=%p alloc=0x%x slot=%s is shared, the resource is left resident` | 有共享 BO |
| `panfrost: offer failed, rsc=%p bo=%p alloc=0x%x slot=%s priority=%u, %u of the resource's BOs were not offered (the pan_wddm_kmod line has the NTSTATUS)` | 某块 BO 没让出。资源、BO、分配句柄与槽位在这一行，返回码在同一事件的 BO 级行（`nt=`） |
| `panfrost: reclaim failed, rsc=%p bo=%p alloc=0x%x slot=%s, the resource's contents are treated as discarded (the pan_wddm_kmod line has the reason)` | 收回失败，按丢弃处理 |

槽位名由 `pan_resource_bo_slot_name` 给出：`main`、`shadow`、`stencil`、`stencil-shadow`、`afbcp-layout`、`afbcp-packed`。

DXGI 入口（`DxgiFns.cpp`，前缀 `MESA: error:`）：

| 日志行（原文） | 含义 |
|---|---|
| `OfferResources #%u: Priority=%d offered=%u refused=%u unresolved=%u bos=%u Resources=%u hDevice=%p` | 一次让出请求。`offered` 是全部 BO 都让出的资源数，`refused` 是有 BO 没让出的资源数，`bos` 是交给资源级让出的 BO 块数（含随后被拒的），`unresolved` 是找不到资源的句柄数 |
| `OfferResources refused, Priority=%d out of 1..4, no BO was offered, hr=0x80070057 hDevice=%p Resources=%u` | 优先级越界，整单拒绝 |
| `OfferResources refused, pResources[%u]=%p has no resource (%u of %u handles unresolved), nothing was offered, hr=0x80070057 hDevice=%p` | 句柄找不到资源，整单不让出。写第一个这样的句柄与它的下标、找不到的个数与请求的个数 |
| `ReclaimResources #%u: discarded=%u unresolved=%u Resources=%u pDiscarded=%s hDevice=%p` | 一次收回请求。`discarded` 是报"内容已丢弃"的资源数，`pDiscarded` 写 `given` 或 `NULL` |
| `ReclaimResources refused, pResources[%u]=%p has no resource (the rest of the request was reclaimed), hr=0x80070057 hDevice=%p Resources=%u` | 收回时句柄找不到资源 |

BO 缓存钩子（`pan_wddm_kmod.c`，前缀 `MESA: error:`；让出跳过、让出成功、收回成功三行与总数行用 `MESA: info:`，`%llu` 在源码里是 `PRIu64`）：

| 日志行（原文） | 含义 |
|---|---|
| `pan_wddm_kmod: bo=%p alloc=0x%x size=%llu not offered, PAN_WDDM_OFFER_MIN_BYTES=%llu (skipped %llu)` | 小于阈值，或阈值为 0，没发让出 |
| `pan_wddm_kmod: bo=%p alloc=0x%x size=%llu offered, threshold=%llu (offered %llu)` | 让出成功 |
| `pan_wddm_kmod: bo=%p alloc=0x%x reclaimed, contents intact (reclaimed %llu)` | 收回，内容完好 |
| `pan_wddm_kmod: bo=%p alloc=0x%x reclaimed with result DISCARDED, contents are invalid and the BO stays usable (discarded %llu)` | 收回返回丢弃，BO 仍然可用。结果名字另一种是 `NOT_COMMITTED` |
| `pan_wddm_kmod: bo=%p alloc=0x%x size=%llu reclaim failed, the BO cache frees it (failed %llu)` | 收回失败，BO 被释放；失败原因由 BO 级的那几行写 |
| `pan_wddm_kmod: PAN_WDDM_OFFER_MIN_BYTES="%s" is not a size, using the default 1048576-byte offer threshold` | 环境变量不是数字 |
| `pan_wddm_kmod: offer stats at device destroy: offered=%llu offer_failed=%llu offer_skipped=%llu reclaimed=%llu discarded=%llu reclaim_failed=%llu reclaim_pending=%llu` | 设备销毁时的七项总数快照。前六项只数 BO 缓存；`reclaim_pending` 数所有 BO 级收回。七项全为 0 时不输出 |

- 每条拒绝日志写对象、字段与取值。同一个原因只写第一次，之后只计数，不再写日志。
- 逐次的让出、收回与失败数量由 kmod 层的计数器给出，传输层不逐次统计。
- 让出与收回失败的日志都带 `size=`（`bo->size`）：同一块 BO 让出被拒时，日志能看清是多大的一块。
- 让出失败（`offer_failed`）没有单独的日志行：原因由 BO 级的 `offer refused, …` 与 `offer failed, …` 写出。
- [panfrost Windows 后端](../../gallium/panfrost-win/README.md)（`D3D-GAL-PANF`）另有一组 BO 缓存计数与销毁时的 `panfrost: BO cache stats (device destroy): …` 一行（放入、取出命中与未中分类、过期与全部淘汰、新建 BO 总数与按大小分布、批次提交数），字段与日志串见该模块，`reclaim_pending` 的语义不变。
