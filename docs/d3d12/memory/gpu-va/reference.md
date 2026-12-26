# GPU 地址的参考

上级：[GPU 地址](README.md)。裁剪的情形与地址堆的取值见 [design.md](design.md)。

## 纯函数

裁剪的实现下沉到 `src/panfrost/lib/pan_va_range.h` 的 `pan_va_range_clip`（header-only，`static inline`，只包含 `<stdint.h>`，不包含 WDK、Vulkan 与 d3d12 前端的头，不登记进任何 `meson.build`，经 `inc_src` 按 `panfrost/lib/pan_va_range.h` 找到）。前端的名字保留为薄包装：`src/panfrost/d3d12/d3d12_resource_rules.h` 的 `d3d12_resource_clip_reserved_range` 调 `pan_va_range_clip`，再把两个字段抄进前端的结构，名字与签名不变；PanVK 适配层（`panvk_d3d12_device.c` 的 `panvk_d3d12_internal_address_reserve`）直接调 `pan_va_range_clip`，两侧的裁剪逐条相同。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `pan_va_range_clip` | 请求范围的起点与长度、地址堆的起点与长度，输出 `struct pan_va_range *` | 交集非空 1，空 0 | 返回落在堆内的一段；返回空时输出的起点与终点都是 0 |
| `d3d12_resource_clip_reserved_range` | 同上，输出 `struct d3d12_resource_va_range *` | 同上 | `pan_va_range_clip` 的薄包装，前端合并预留范围与单测用它 |

`struct pan_va_range` 与 `struct d3d12_resource_va_range` 都有两个 `uint64_t` 字段 `start` 与 `end`，终点不含。

同一头文件里的 `d3d12_resource_gpu_va` 算缓冲的 GPU 地址（堆的地址加放置偏移），接口见 [缓冲资源的参考](../buffers/reference.md)。建堆的容纳判定用 `d3d12_heap_rules.h` 的 `d3d12_heap_fits_address_range`，接口见 [堆的参考](../heaps/reference.md)。

`d3d12_heap_rules.h` 里本模块另有四个纯函数（不写日志、不取锁，单测 `d3d12_heap_rules_test.c` 直接驱动）：

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_heap_fits_app_range` | 大小、对齐、`data_window_size`、首窗起点与长度 | 放得下为真 | `data_window_size` 非 0 时按"大小按对齐取整后不超过一个数据窗"判，否则等于 `d3d12_heap_fits_address_range` |
| `d3d12_heap_va_level_percents` | 无 | 4 个档位 `{50, 75, 90, 95}` | 档位个数是 `D3D12_HEAP_VA_LEVEL_COUNT`（4） |
| `d3d12_heap_va_level_bits` | 已用、容量 | 已达到的档位位图（第 0～3 位） | 容量为 0 时为 0；乘积拆成高低两个 32 位半段比较，64 位边界不溢出 |
| `d3d12_log_burst_wanted` | 第几次（`d3d12_log_count` 的返回值） | 要写为真 | `n <= 8` 或 `n` 是 2 的幂时写；`n == 0`（登记失败）照写 |

PanVK 一侧的纯函数在 `src/panfrost/vulkan/panvk_va_budget.h`，主机单测 `panvk_va_budget_test.c` 直接驱动：

| 函数 | 说明 |
|---|---|
| `panvk_va_alloc_app` | 应用内存的取址次序：先数据堆（含扩窗与退避），取不到再退回首窗；`*out_source` 交回 `PANVK_VA_SOURCE_DATA` 或 `PANVK_VA_SOURCE_FIRST`，两本都取不到时返回 0 |
| `panvk_va_free_app` | 释放的分账：落在预留范围里的还预留池，落在数据窗里的还数据堆，其余还首窗；返回还进了哪本账 |
| `panvk_data_va_add_window`、`panvk_data_va_has_window` | 把一个 4 GiB 窗灌进数据堆（顶部 `PANVK_AS_DATA_WINDOW_GUARD` 不灌，灌进 `[ws, ws + PANVK_AS_DATA_WINDOW_USABLE)`）并记进窗表；窗是否已在表里 |
| `panvk_va_stats_fill_first`、`panvk_va_stats_fill_data_opt` | 把首窗与数据堆的统计写进 `struct panvk_va_stats`，最大空洞按参数决定算不算 |

## 实现位置

| 入口 | 位置 | 用途 |
|---|---|---|
| `panvk_d3d12_internal_address_range` | mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c`，声明在 `panvk_d3d12.h`（子头 `panvk_d3d12_api_device.h`） | 读逻辑设备地址堆的起点与长度；设备为空、输出为空或地址堆长度为 0 时返回假并写一行原因 |
| `panvk_d3d12_internal_address_reserve` | 同上 | 不能扩数据窗时按首窗地址堆裁剪请求范围，在首窗里占住裁后的一段，再把它移进预留池并登记进预留范围表；返回假表示这一段没占住（首窗里已分出去、裁后为空或扩表失败），原因写一行；D3D12 前端建设备时据此失败并回 `E_INVALIDARG`。能扩数据窗时按 4 GiB 窗切段：首窗那段照上面做，别的窗先按地址开数据窗、裁掉窗顶 64 KiB，再从数据堆挪进预留池；开不了窗与落在首窗底部 32 MiB 的段写一行后丢弃；只有占不住与扩表失败回假，整条丢弃也回真（[design.md](design.md) 的"回放：首窗外按地址开数据窗"）。预留池里的地址只给按给定 GPU 地址创建的堆与缓冲（能力 1087 报 `RecreateAtTier=1`），自选地址不从预留池取，见[抓帧与回放的驱动支持的设计](../../integration/capture-replay/design.md)的"两本账与预留范围" |
| `panvk_d3d12_internal_address_stats` | 同上，声明在子头 `panvk_d3d12_api_device.h` | 在 `as.lock` 下读首窗与数据堆的统计，写进 `struct panvk_d3d12_address_stats`；`with_largest_free` 为假时两个最大空洞写 0（不遍历空洞）。设备为空、输出为空或首窗长度为 0 时返回假，与 `address_range` 同一判法。`data_window_size` 由 `panvk_as_data_can_grow` 定：建逻辑设备时存下的 `as.data_can_grow` 为真（`pan_kmod_dev_can_add_va_windows` 第一次调用会向 VidMm 预留再放掉一个窗，所以在锁外取一次存下）、VM 不是 kmod 自选地址、且 `as.data.unsupported` 为假 |
| `panvk_d3d12_internal_memory_import_ex` | mesa 的 `src/panfrost/vulkan/panvk_d3d12_memory.c`，声明在子头 `panvk_d3d12_api_memory.h` | 导入内存对象：给定地址为 0 时按 `kind` 自选地址（`PANVK_D3D12_VA_APP_DATA` 走 `panvk_as_alloc_data`，`PANVK_D3D12_VA_INTERNAL` 走 `panvk_as_alloc`），非 0 时经 `panvk_as_alloc_at` 从首窗或预留池取。`out_info` 可空，见下面"导入结果"。`_import` 与 `_import_at` 是它的薄包装（`INTERNAL`、`out_info` 为空） |
| 后端表的 `address_range` | mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h`（主表），实现在 `d3d12_device_panvk.c` | 把上面第一个入口交给 D3D12 前端；建堆时 `d3d12_heap.c` 用它读区间 |
| 后端表的 `address_stats` | 同上，表末尾 | `bool address_stats(dev, with_largest_free, struct d3d12_address_stats *out)`，换算 `panvk_d3d12_internal_address_stats`；表项为空或返回假时前端走首窗口径 |
| 后端表的 `memory_import_ex` | 同上，表末尾，实现在 `d3d12_memory_panvk.c` | 参数同 `memory_import`，在 `size` 之后加 `address`（0 表示自选），末尾加 `bool app_data` 与 `struct d3d12_memory_import_info *out_info`；返回码与 `memory_import` 相同，`VA_AT` 折成 `E_INVALIDARG`。`d3d12_heap_allocate` 在这一项非空时自选地址与给定地址两种导入都用它，为空时照旧分 `memory_import` 与 `memory_import_at` |
| `panvk_as_add_data_window_at` | mesa 的 `src/panfrost/vulkan/panvk_device.h` | 在 `as.lock` 下按地址开一个数据窗：窗已在 `as.data` 里直接成功；否则调 `pan_kmod_vm_add_va_window_at`，成功后灌进数据堆，计入 `PANVK_AS_DATA_WINDOW_MAX` |
| `pan_kmod_vm_add_va_window_at` | mesa 的 `src/panfrost/lib/kmod/pan_kmod.h`，WDDM 实现 `pan_wddm_vm.c` 的 `pan_wddm_vm_add_va_window_at` | 按给定的 4 GiB 对齐起点向 VidMm 预留一个数据窗。回 `PAN_KMOD_VM_ADD_WINDOW_OK`、`UNSUPPORTED`（没有预留入口、退路单窗、别的 kmod 后端）、`EXHAUSTED`（窗口表或本 VM 的数据窗数组满，不发起预留）、`BUSY`（本池已持有、别的池或驱动占着、回来的地址不等于请求值）或 `FAILED`（不对齐、4 GiB 以下或越过 512 GiB、设备已移除、其余失败） |

## 统计与导入结果

`struct d3d12_address_stats`（`d3d12_device.h`，与 PanVK 一侧的 `struct panvk_d3d12_address_stats` 逐字段对应）：

| 字段 | 含义 |
|---|---|
| `as_start`、`as_size` | 首窗地址堆的起点与长度（开发板 `0x102000000`、`0xFE000000`） |
| `as_used` | 首窗已用字节：`as_size` 减空闲 |
| `as_peak` | 首窗已用的峰值 |
| `as_largest_free` | 首窗最大的连续空洞；`with_largest_free` 为假时是 0 |
| `data_windows`、`data_window_max` | 已开的数据窗个数与单设备上限（`PANVK_AS_DATA_WINDOW_MAX`，4） |
| `data_size` | 数据堆的总长：已开的窗数乘每窗可用（`0xFFFF0000`） |
| `data_used` | 数据堆已用字节：`data_size` 减空闲。按地址开窗后挪进预留池的段也算已用 |
| `data_peak` | 数据堆已用的峰值 |
| `data_largest_free` | 数据堆最大的连续空洞；`with_largest_free` 为假时是 0 |
| `data_window_size` | 能扩数据窗时是每窗可用的长度 `0xFFFF0000`（4 GiB 减窗顶 64 KiB；空洞从 4 GiB 对齐的窗起点起，与对齐无关），否则是 0；非 0 时前端按数据窗口径判容纳、合并预留范围与判给定地址 |

`struct d3d12_memory_import_info`（`memory_import_ex` 的 `out_info`）：

| 字段 | 含义 |
|---|---|
| `fail` | `D3D12_MEMORY_IMPORT_OK`，或失败原因 `PARAMS`、`MEMORY_TYPE`、`HOST_MEMORY`、`VA_HEAP`（自选地址取不到）、`VA_AT`（给定地址取不到）、`BO_IMPORT`、`BO_SIZE`（BO 大小与取址长度不等且按 BO 大小重取失败）、`VM_BIND` |
| `heap` | 成功时是地址的来源：`FIRST`、`DATA` 或 `POOL`（应用堆退回首窗时写 `FIRST`）；失败时是本该取址的那本账，应用堆自选地址失败写 `DATA`（数据堆与首窗都试过） |
| `bo_size`、`va_size` | `BO_SIZE` 失败时的 BO 大小与取址长度 |
| `stats` | 失败时两个地址堆的统计（含最大空洞） |

导入时 kmod 对同一个 `hAllocation` 去重、交回已有的 BO，BO 大小可以与本次的 `size` 不同（只在去重命中时发生）。这时先按原长度把刚取的地址还回原来那本账，再按 BO 大小从同一条路重取一次（自选地址按原来的 `kind`，给定地址按 BO 大小重新 `panvk_as_alloc_at`），取址、映射与归还三处始终同一长度；重取失败才按 `BO_SIZE` 失败，收尾放掉这次加的 BO 引用，`out_bo_imported` 照旧为真，前端不调 `pfnDeallocateCb`。

## 预留与取用的日志

| 日志行 | 含义 |
|---|---|
| `panvk_d3d12: cannot reserve GPU address range StartAddress=0x… SizeInBytes=0x…: the device's GPU address heap is 0x… + 0x…, the range has no usable part inside it (the clipped range must be non-empty, its start must be non-zero, and the end must not wrap), the range stays unreserved` | 裁后为空或裁后起点为 0 |
| `panvk_d3d12: GPU address range StartAddress=0x… SizeInBytes=0x… clipped to 0x… + 0x…: the device's GPU address heap is 0x… + 0x…, the part outside the heap is not reserved` | 裁掉了一部分，只预留裁后的一段 |
| `panvk_d3d12: cannot reserve GPU address range StartAddress=0x… SizeInBytes=0x…: the device's GPU address heap is 0x… + 0x… and the range is not free in it, the range stays unreserved` | 裁后的一段在地址堆里不空闲 |
| `panvk_d3d12: cannot reserve GPU address range StartAddress=0x… SizeInBytes=0x…: no host memory to grow the reserved range table from capacity … to …, the range stays unreserved` | 预留范围表的容量扩不出内存 |
| `pfnCreateHeapAndResource: heap desc rejected: ByteSize=… rounds to …, Alignment=… gives the GPU address alignment …, the device's GPU address heap is 0x… + 0x…: the heap does not fit, hResource=… is not allocated, return E_OUTOFMEMORY (0x8007000e); checked against <one data window of\|the first-window GPU address heap of> 0x<16 位> bytes; failure #<n>` | 堆放不进地址堆；末尾写按哪种口径判的（应用堆在数据窗口径下按一个数据窗，否则按首窗）与第几次 |
| `panvk_d3d12: GPU address range [0x…, 0x…) of StartAddress=0x… SizeInBytes=0x… clipped to 0x… + 0x…: the first-window GPU address heap is 0x… + 0x…, the part outside the heap is not reserved` | 数据窗口径下首窗那一段裁掉了一部分 |
| `panvk_d3d12: GPU address range [0x…, 0x…) of StartAddress=0x… SizeInBytes=0x… dropped: it lies in the bottom of the first 4 GiB window outside the first-window GPU address heap 0x… + 0x…` | 数据窗口径下落在首窗底部 32 MiB 的一段丢弃 |
| `panvk_d3d12: GPU address range [0x…, 0x…) of StartAddress=0x… SizeInBytes=0x… dropped: opening the 4 GiB data window at 0x… at its address failed (<码>, <原因>); objects at these addresses cannot be recreated on this device` | 按地址开不了数据窗，这一段丢弃、不让建设备失败。原因四种：`unsupported (fallback single window or no reserve entry)`、`exhausted (the shared window table or this device's data windows are full)`、`busy (another device, VA pool or driver holds the window)`、`failed (misaligned, outside [4 GiB, 512 GiB) or the device is removed)` |
| `panvk_d3d12: GPU address range [0x…, 0x…) of StartAddress=0x… SizeInBytes=0x… <clipped at the top\|dropped>: the top 0x10000 bytes from 0x… of the data window at 0x… separate it from the next window and are never handed out, that part is not reserved` | 数据窗口径下盖住数据窗顶部 64 KiB 隔离段的一段裁到隔离段之下；整段落在隔离段里时丢弃 |
| `panvk_d3d12: GPU address range StartAddress=0x… SizeInBytes=0x… dropped: the start must be non-zero, the size non-zero and the end must not wrap` | 数据窗口径下起点为 0、长度为 0 或终点回绕，整条丢弃、回真 |
| `panvk_d3d12: cannot reserve GPU address range StartAddress=0x… SizeInBytes=0x…: the range is not free in the <first-window GPU address heap\|data heap>, the range stays unreserved` | 数据窗口径下这一段在首窗或数据堆里不空闲，回假，建设备失败 |
| `pan_wddm_kmod: reserved GPU VA data window #<k> [0x…, 0x…) at the requested address for VM (replay at a given GPU address); its first-window heap stays [0x…, 0x…)` | kmod 按地址开成一个数据窗（K 级） |
| `pfnCreateDevice: reserve ranges: <n> range(s) are rounded, sorted and merged over the whole GPU address space (data-window mode: the backend opens data windows of 0x… bytes at given addresses); the first-window GPU address heap is 0x… + 0x…, the backend clips each range to the first window or a data window when it reserves it` | 数据窗口径下建设备合并预留范围的说明行（K 级），代替"the backend did not report the GPU address heap"那一行 |
| `pfnCreateHeapAndResource: create at GPU VA 0x<16 位> size 0x<16 位> (<heap\|placed buffer>), hRTHeap=<句柄>, hResource=<句柄>` | 资源描述带非 0 的 `CreateAtVirtualAddress`，且资源类型是缓冲：堆或放置缓冲按这个地址创建。每个带地址的调用一行，不属于拒绝 |
| `pfnCreateHeapAndResource: heap desc rejected: CreateAtVirtualAddress=0x<16 位> size 0x<16 位> is outside the device's GPU address heap 0x<16 位> + 0x<16 位>; …, return E_INVALIDARG (0x80070057)` | 给定地址加大小回绕、在地址堆之前或末尾越过地址堆 |
| `panvk_d3d12: memory allocation at a given GPU VA rejected: hAllocation <句柄> size <字节数> address 0x<16 位>: <原因>` | 按给定地址取址失败。原因五种：`the range is not free in the reserve pool`、`the range crosses the edge of a reserved range`、`the range is not free in the first-window GPU address heap 0x… + 0x…`、`the range is neither inside the first-window GPU address heap 0x… + 0x… nor inside any reserved range (<n> reserved range(s)); an address in a data window can only be taken at a given address after the runtime reserved it when the device was created`、`the device's VM picks GPU addresses itself, so the given address cannot be reserved` |

以上各行除 `create at GPU VA` 一行之外，同一原因只写第一次，之后只计数。按给定地址创建的全部日志行见[抓帧与回放的驱动支持的参考](../../integration/capture-replay/reference.md)的"日志行"。

## 失败行、跨档行与建成行

导入失败（两种）、`pfnAllocateCb` 失败与放不下这三类行按 `d3d12_log_count(__func__, <键>)` 计数，第 1～8 次逐条写，之后只在 2 的幂次写（16、32、64 …），其余只计数（`d3d12_log_burst_wanted`）；级别 E（`d3d12_log_error`）。四条行的原文逐字保留，新字段只追加在后面，末尾都是 `; failure #<n>`（`n` 是这一类的第几次）。

| 行 | 追加的字段 |
|---|---|
| `pfnCreateHeapAndResource: importing hAllocation=0x… hResource=… size=… alignment=… failed (HRESULT 0x…, memory is <NULL\|valid>)` | 见下 |
| `pfnCreateHeapAndResource: importing hAllocation=0x… hResource=… size=… at CreateAtVirtualAddress=0x… alignment=… failed (HRESULT 0x…, memory is …); the address is taken, straddles a reserved range or is outside the device's GPU address heap` | 见下 |
| `pfnCreateHeapAndResource: pfnAllocateCb failed for hResource=… size=… (HRESULT 0x…), no allocation was created, return 0x…` | 只有 `; failure #<n>` |
| 放不下那一行（上表） | `; checked against …; failure #<n>` |

两条导入失败行在 HRESULT 那一段之后追加：

```
; reason=<原因> heap=<账>; first window 0x<as_start>+0x<as_size> used 0x<as_used> peak 0x<as_peak> largest free 0x<as_largest_free>; data heap windows <data_windows>/<data_window_max> size 0x<data_size> used 0x<data_used> peak 0x<data_peak> largest free 0x<data_largest_free>
```

- `reason` 取 `params`、`memory_type`、`host_memory`、`va_heap`、`va_at`、`bo_import`、`bo_size`、`vm_bind`；后端没有 `memory_import_ex`（走旧的两项）时整段只有 `; reason=unknown`。
- `heap` 取 `first`（内部堆或打开的堆在首窗取不到）、`data+first`（应用堆数据堆与首窗都取不到）、`data`（应用堆在别的步骤失败）、`pool`（给定地址落在预留范围里）、`none`（失败在取址之前）。
- `reason=bo_size` 时另接 `; the BO is 0x… bytes, the GPU address range was 0x…`。
- PanVK 一侧同时把取不到地址、BO 导入失败与 vm_bind 失败计入 `alloc_diag`（`panvk_report_alloc_failure`，`what` 写 `D3D12 heap import`），每类第一次写全文、带两个地址堆的统计，进程退出时 `panvk_report_alloc_totals` 汇总；按给定地址取不到不计入。

跨档行（K 级，`d3d12_log`）：每次导入之后（成功与失败都算）按 `address_stats(dev, false, …)` 算两个地址堆已到的档，新跨过的位用 `InterlockedOr` 占住设备的 `va_levels_logged`（首窗第 0～3 位，数据堆第 4～7 位，对应 50/75/90/95%），每位每台设备只写一行：

```
pfnCreateHeapAndResource: GPU address heap level: <first window|data heap> used 0x<已用> of 0x<容量> (<百分比>%) crossed <档>%: peak 0x<峰值>, largest free 0x<最大空洞>, data windows <data_windows>/<data_window_max>; after heap <堆指针> size=<字节数>
```

- 首窗的容量是 `as_size`；数据堆的容量是 `data_window_max × data_window_size`（单设备数据堆的最大容量），`data_window_size` 为 0 时不算数据堆的档。
- 要写时再取一次带最大空洞的统计。百分比向下取整。
- 内部对象（着色器、命令池）引起的跨档在下一次建堆时报出，行里的堆是那一次建的堆。

建成行（`pfnCreateHeapAndResource: heap … created: …, allocation owned by kmod=…, residency=…`）只在末尾追加 `, GPU address heap=<first|data|pool|unknown>`，取自 `memory_import_ex` 交回的 `heap`；旧路与 kmod 自选地址时写 `unknown`。级别、已有字段与次序不变。

## 返回空的语义

| 输入 | 返回 |
|---|---|
| 请求长度 0 | 空 |
| 地址堆长度 0 | 空 |
| 请求范围或地址堆的终点跨过 `2^64` | 空 |
| 请求范围与地址堆没有交集，或只贴住起点、终点 | 空 |

## 开发板实测的取值

| 名称 | 值 |
|---|---|
| 整窗 | `[0x100000000, 0x200000000)` |
| 地址堆 | `[0x102000000, 0x200000000)` |
| 地址堆的长度 | `0xFE000000` |
| 第一次解除映射的地址与长度 | `0x1FF400000`，2560 页（16 MiB） |
| 第一个数据窗 | `[0x200000000, 0x300000000)`，数据堆里可用 `[0x200010000, 0x300000000)` |
| 整窗的范围 | `[4 GiB, 512 GiB)`，每个进程的窗口池最多 64 个整窗，单 VM 最多 16 个数据窗（PanVK 只用 4 个） |
