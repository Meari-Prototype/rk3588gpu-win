# 设备与显存：接口、返回码与日志

- 文档号：`UMC-KMOD-DEV`。

本文件列这个模块对外的接口、返回码、日志行与环境变量。工作原理见 [design.md](design.md)。

## 后端接口表

`pan_kmod_ops` 里由本模块实现的槽。接口定义见上游文件 `src/panfrost/lib/kmod/pan_kmod.h` 的 `struct pan_kmod_ops`，本项目的实现挂在 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_ops`。

| 接口 | 做什么 | 依据 |
|---|---|---|
| `dev_create` | 忽略 fd 与版本，自枚举适配器后开放 | `wddm_dev_create_entry` |
| `dev_destroy` | 打一次让出与收回的总数快照，再拆设备与适配器 | `wddm_dev_destroy` |
| `dev_query_user_va_range` | 固定报 `[1 GiB, 4 GiB)` | `wddm_dev_query_user_va_range` |
| `bo_alloc` | 建 WDDM 分配，私有数据 `RKG_ALLOC_PRIV2`；失败时把原因写进出参，见下文"建分配失败的原因" | `wddm_bo_alloc` |
| `bo_free` | 解映射，按归属销毁分配 | `wddm_bo_free` |
| `bo_mmap` | 整 BO 的 `Lock2` 映射，按 BO 缓存 | `wddm_bo_mmap` |
| `bo_get_mmap_offset` | 占位，只写一行日志 | `wddm_bo_get_mmap_offset` |
| `flush_bo_map_syncs` | 空操作：后端没有写回映射的 BO，没有排队的缓存维护 | `wddm_flush_bo_map_syncs` |
| `bo_wait` | 不实现 BO 级的读写点，回 false 并写原因，见[同步](../sync/README.md) | `wddm_bo_wait` |
| `bo_set_label` | 把标签换算成分配日志的用途 | `wddm_bo_set_label` |
| `bo_make_evictable`、`bo_make_unevictable` | 按阈值让出、取出时收回，见[显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md) | `wddm_bo_make_evictable`、`wddm_bo_make_unevictable` |
| `vm_create` | 建一条分页队列，VM 句柄恒 0 | `wddm_vm_create` |
| `vm_destroy` | 拆分页队列，懒建过时间线栅栏的也一并销毁 | `wddm_vm_destroy` |
| `vm_bind` | MAP 与 UNMAP，只支持立即与延迟两种模式 | `wddm_vm_bind` |
| `vm_query_state` | `0xC04` Escape，参数结构从偏移 32 读 | `wddm_vm_query_state` |
| `query_timestamp` | `0xC00` TIMESTAMP_INFO 的当前值 | `wddm_query_timestamp` |

`bo_import` 与 `bo_export` 不挂：前者的公共入口是 `pan_kmod_bo_import_wddm`（见下一节的表），后者的格式在 Windows 上不支持，见 `pan_wddm_kmod_ops`。

## 建分配失败的原因

通用层的入口，声明在 `pan_kmod.h`：

```c
struct pan_kmod_bo *pan_kmod_bo_alloc_why(struct pan_kmod_dev *dev,
                                          struct pan_kmod_vm *exclusive_vm,
                                          uint64_t size, uint32_t flags,
                                          struct pan_kmod_alloc_failure *why);
```

返回空指针时 `*why` 是原因；成功时 `*why` 全 0；`why` 可以是空指针。`struct pan_kmod_alloc_failure` 定义在 `pan_kmod_alloc_failure.h`，这个头只依赖标准头：

| 字段 | 类型 | 含义 |
|---|---|---|
| `reason` | `enum pan_kmod_alloc_fail_reason` | `PAN_KMOD_ALLOC_FAIL_UNKNOWN`（0，后端没有填写）、`PAN_KMOD_ALLOC_FAIL_HOST_MEMORY`（主机分配器分不出后端自己的对象）、`PAN_KMOD_ALLOC_FAIL_OS_STATUS`（内核调用返回失败或没有给句柄）、`PAN_KMOD_ALLOC_FAIL_UNSUPPORTED`（后端不支持请求的参数） |
| `what` | `const char *` | 静态字符串：分不出的对象的名称、失败的内核调用的名称，或不支持的参数的名称；`UNKNOWN` 时为空指针 |
| `host_size` | `uint64_t` | `HOST_MEMORY` 时向设备分配器要的字节数 |
| `os_status` | `uint32_t` | `OS_STATUS` 时内核调用的返回值（NTSTATUS）；为 0 表示调用返回成功但没有给句柄 |

本后端各失败出口填写的值见 [design.md](design.md) 的"UMC-KMOD-DEV-BO 分配与 CPU 映射"。

## 不经过接口表的对外函数

声明在 `pan_wddm_kmod.h` 与 `pan_wddm_xport.h`。

| 函数 | 用途 | 依据 |
|---|---|---|
| `pan_wddm_kmod_dev_create(luid, flags, allocator)` | 按 LUID 建设备；`luid` 为 0 时自枚举 | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_dev_get_luid64(dev)` | 取打包成 `uint64_t` 的 LUID，非本后端回 0 | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_dev_get_hdevice(dev)` | 取 D3DKMT 设备句柄，回调传输回 0 | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_enumerate_adapters(cb, priv)` | 枚举本驱动的适配器，逐个回调 | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_dev_create_from_rt(...)` | 用运行时句柄与回调表建设备，D3D 用户态驱动用 | `pan_wddm_kmod.h` |
| `pan_kmod_bo_import_wddm(dev, h_allocation, size, owned, h_rt_resource, flags)` | 按分配句柄导入：同一句柄重复导入回同一块 BO 并加引用，归属以第一次为准 | 声明在 `pan_wddm_kmod.h`，实现在 `pan_wddm_bo.c` |
| `pan_kmod_bo_import_wddm_opened(...)` | 按共享句柄打开之后的导入：在同一段锁内决定是否新建，新建时记下这次打开的资源、键控互斥与同步对象句柄 | 声明在 `pan_wddm_kmod.h`，实现在 `pan_wddm_bo.c` |
| `pan_kmod_bo_disown_wddm(bo)` | 只有一次引用的自有导入交还归属（改为借来），调用方自己收回分配 | 声明在 `pan_wddm_kmod.h`，实现在 `pan_wddm_bo.c` |
| `pan_wddm_kmod_bo_import(...)` | 导入分配的构造层，只由 `pan_kmod_bo_import_wddm` 调用 | `pan_wddm_kmod.h`，实现在 `pan_wddm_bo.c` |
| `pan_wddm_kmod_bo_set_owner`、`pan_wddm_kmod_bo_owner` | 设与读分配日志里的属主，换 BO 时新 BO 继承它 | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_bo_offer`、`pan_wddm_kmod_bo_reclaim` | BO 级让出与收回，口径见[显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md) | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_vm_paging_point(vm, fence, point)` | 查当前待同步的分页点，提交路径用 | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_dev_has_gpu_va_reserve(dev)` | 本设备的传输层有没有 `reserve_gpu_virtual_address` 入口；NULL 与非 WDDM 后端回假。报出稀疏绑定这类能力之前先查询这一项 | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_dev_is_removed(dev)` | 设备是否已丢失：已移除，或系统已把它置成错误态。只读标志 | `pan_wddm_kmod.h`，实现在 `pan_wddm_kmod_util.c` |
| `pan_wddm_kmod_query_adapter_info(dev, type, data, size)` | 在本设备的适配器上转发一次 `D3DKMTQueryAdapterInfo`：私有数据由调用方按 WDK 布局填，`hAdapter` 由本函数填；结果经设备移除记账。非本后端回 `0xC000000D`，传输表没有查询入口回 `0xC00000BB`，都不调传输 | 声明在 `pan_wddm_kmod.h`，实现在 `pan_wddm_kmod_util.c` |
| `pan_wddm_kmod_adapter_escape(dev, buf, size)` | 发一个调用方已填好信封头的驱动私有 Escape（`hContext` 为 0），不改写信封头；结果经设备移除记账 | 声明在 `pan_wddm_kmod.h`，实现在 `pan_wddm_kmod_util.c` |
| `pan_wddm_kmod_dev_get_hadapter(dev)` | 取 KMT 传输按 LUID 打开的适配器句柄，回调传输与非本后端回 0 | 声明在 `pan_wddm_kmod.h`，实现在 `pan_wddm_kmod_util.c` |
| `pan_wddm_kmod_dev_mem_usage(dev, out)` | 取本设备用 `bo_alloc` 建出、还没有销毁的分配的字节数与块数；导入的分配不计 | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_vm_sync_snapshot(vm, out)` | 取 VM 时间线的完整快照，见[同步](../sync/README.md) | `pan_wddm_kmod.h` |
| `pan_wddm_kmod_dev_create_with_xport(...)` | 以传输表与上下文建设备，两条传输共用 | `pan_wddm_xport.h` |
| `pan_wddm_kmod_esc_send(...)` | 拼 Escape 信封并发送，同一目录的各翻译单元共用 | `pan_wddm_kmod_priv.h`，定义在 `pan_wddm_kmod_util.c` |

## 适配器识别的私有约定

`D3DKMTQueryAdapterInfo`（`KMTQAITYPE_UMDRIVERPRIVATE`）的请求头与应答头都带 magic `QKGR`（`RKG_QAI_PRIV_MAGIC`，与内核共享头的约定）：应答头 magic 不是 `QKGR` 的适配器不是本驱动的，枚举时跳过。这是本项目 GPU 内核驱动与用户态后端之间的私有约定，不是系统的行为；这条查询在系统侧的规则见 [dxgkrnl 的适配器枚举与适配器私有信息](../../../external/dxgkrnl/other.md#适配器枚举与适配器私有信息)，见 `wddm_adapter_probe`。

## 返回码

设备与显存这一段用到的返回码。接口表里的函数按上游约定回指针或 `int`，内核调用回 `NTSTATUS`。

| 值 | 名称 | 含义与处理 | 依据 |
|---|---|---|---|
| `0` | `STATUS_SUCCESS` | 成功 | `wddm_nt_ok` |
| `0x00000103` | `STATUS_PENDING` | 映射与驻留把分页交给 fence，按成功处理 | `wddm_nt_ok` |
| `0xC000000D` | `STATUS_INVALID_PARAMETER` | 参数或状态不合法：句柄无效、分配还在用、分配不可见等。日志写对象、字段与取值 | `pan_wddm_kmod.h` 的返回码定义 |
| `0xC00002B6` | `STATUS_DEVICE_REMOVED` | 设备已被复位或移除，调用方按设备丢失处理 | `pan_wddm_kmod.h` 的返回码定义 |
| `0xC0000002` | `STATUS_NOT_IMPLEMENTED` | 回调传输缺可选回调（让出与收回）时回它 | `pan_wddm_xport_d3dddi.c` 的 `rt_hr_to_nt` |
| `MAP_FAILED` | — | `bo_mmap` 失败：只支持整 BO，或 `Lock2` 失败 | `wddm_bo_mmap` |

回调传输把回调的 `HRESULT` 集中折成 `NTSTATUS`，折算表见 `pan_wddm_xport_d3dddi.c` 的 `rt_hr_listed`：

| 回调返回 | 折成 |
|---|---|
| 成功（≥ 0） | `0` |
| `E_PENDING` | `STATUS_PENDING` |
| `E_INVALIDARG` | `STATUS_INVALID_PARAMETER` |
| `E_ACCESSDENIED` | `STATUS_ACCESS_DENIED` |
| `D3DDDIERR_DEVICEREMOVED`（`0x88760870`）`[SDK: um/d3dumddi.h:4723]` | `STATUS_DEVICE_REMOVED`（`0xC00002B6`） |
| `DXGI_ERROR_DEVICE_REMOVED`（`0x887A0005`）`[SDK: shared/winerror.h:58990]` | `STATUS_DEVICE_REMOVED`（`0xC00002B6`） |
| `DXGI_ERROR_DEVICE_HUNG`（`0x887A0006`）、`DXGI_ERROR_DEVICE_RESET`（`0x887A0007`）、`DXGI_ERROR_DRIVER_INTERNAL_ERROR`（`0x887A0020`）`[SDK: shared/winerror.h:59396、59406、59444]` | `STATUS_DEVICE_REMOVED`（`0xC00002B6`）。SDK 的说明：设备因命令出错挂起或失效，驱动被置于设备移除状态 |
| `D3DDDIERR_OUTOFVIDEOMEMORY`（`0x8876017C`） | `STATUS_GRAPHICS_NO_VIDEO_MEMORY`（`0xC01E0100`） |
| `E_OUTOFMEMORY` | `STATUS_NO_MEMORY`（`0xC0000017`） |
| `E_FAIL` | `STATUS_UNSUCCESSFUL`（`0xC0000001`）。开发板实测：按 `BaseAddress` 预留一段已被预留的区间，回调传输取得 `E_FAIL`，KMT 传输取得 `0xC0000001` |
| 其它负值 | 预留入口（`rt_reserve_gpu_virtual_address`）按原始 `HRESULT` 交回，不折成 `0xC0000001`；其余入口（`rt_hr_to_nt`）折成 `STATUS_UNSUCCESSFUL`。两处都经 `rt_hr_log_unlisted` 写一行带原始 `HRESULT` 的日志，同一个码只写第一次 |

预留入口不把表外的值折成 `0xC0000001`，是因为建 VM 的选址只在 `0xC0000001`（区间不空闲）上改试下一窗：表外的值说明不了换一窗就能成功，按原值交回后选址把它当成别的失败码，直接进 4 GiB 以下的退路，原因行的 `nt=` 一栏即原始 `HRESULT`。`HRESULT` 的失败值最高位为 1，当作 `NTSTATUS` 同样判为失败；最高 4 位是 `0x8`，不会与折算表里 `0xC` 开头的值相同。

`DXGI_ERROR_DEVICE_REMOVED` 那一行是推断：它与 `D3DDDIERR_DEVICEREMOVED` 都表示设备已移除，分属 DXGI 与 D3DDDI 两个错误码族 `[推断]`。识别为设备移除之后，建 VM 时不进退路、不试下一窗，本设备记成已移除。

`E_ACCESSDENIED` 那一行是推断：运行时把内核的拒绝折成哪个 `HRESULT`，头文件与文档都没写 `[推断]`。

## 日志行

日志经 `mesa_loge` 输出，带 `MESA: error:` 前缀；适配器枚举的过程行用 `mesa_logi`，带 `MESA: info:` 前缀（见表中注明）。本模块的拒绝与失败日志同一个原因只写第一次全文，之后只累加计数，见 `wddm_log_now`。

| 行（原文，`%llu` 在源码里是 `PRIu64`） | 含义 | 依据 |
|---|---|---|
| `pan_wddm_kmod: Escape(PANTHOR_DEV_QUERY) type=%u (%s) failed: nt=0x%08lX, envelope status=0x%08lX (hAdapter=0x%x hDevice=0x%x size=%u); later failures of this type are only counted` | 一条 DEV_QUERY 失败：`type` 是查询类型（0 GPU_INFO、1 CSIF_INFO、2 TIMESTAMP_INFO、3 GROUP_PRIORITIES_INFO），`nt` 是通道返回码，`envelope status` 是 GPU 内核驱动写在信封里的结果。每类第一次写全文 | `wddm_dev_query` |
| `pan_wddm_kmod: Escape(PANTHOR_DEV_QUERY) type=%u (%s) failed again (nt=0x%08lX, envelope status=0x%08lX), total %u` | 同一类 DEV_QUERY 累计失败满 1024 的倍数次 | `wddm_dev_query` |
| `PANTHOR_DEV_QUERY failed on the WDDM adapter (engine not running? run gpudiag bringup)` | 四条 DEV_QUERY 有一条失败，设备建不起来；失败的是哪一类、返回码是什么见上一行 | `pan_wddm_kmod_dev_create_with_xport` |
| `D3DKMTCreateDevice failed (nt=0x%08lX)` | 在适配器上建设备失败 | `wddm_dev_create_on_adapter` |
| `D3DKMTOpenAdapterFromLuid failed (nt=0x%08lX)` | 按 LUID 打开适配器失败 | `pan_wddm_kmod_dev_create` |
| `pan_wddm_kmod_dev_create_from_rt: a required runtime callback is NULL (need 19, got KTCallbacks=%p)` | 运行时给的回调表缺必备项，设备建不起来 | `pan_wddm_kmod_dev_create_from_rt` |
| `pan_wddm_kmod_dev_create_from_rt: out_xctx is required` | 调用方没要传输上下文，收尾时会泄漏 | `pan_wddm_kmod_dev_create_from_rt` |
| `pan_wddm_xport_d3dddi: HRESULT 0x%08lX not mapped, reported as %s (later ones with the same code are not logged)` | 回调回的 `HRESULT` 不在折算表里。`%s` 是交回的值：预留入口写 `the HRESULT value itself (GPU VA reservation)`，其余入口写 `STATUS_UNSUCCESSFUL`。同一个码只写第一次；最多记 8 个不同的码，记满之后新出现的码每次都写 | `rt_hr_log_unlisted` |
| `pan_wddm_kmod doesn't support PAN_KMOD_BO_FLAG_ALLOC_ON_FAULT` | 建分配时带了按缺页分配标志 | `wddm_bo_alloc` |
| `pan_wddm_kmod doesn't support zero-sized BOs` | 建 0 字节的 BO | `wddm_bo_alloc` |
| `D3DKMTCreateAllocation2 failed (nt=0x%08lX, object=allocation size=%llu flags=0x%x; live allocations made by this device: %d, %lld bytes)` | 建分配失败，带请求大小、标志与本设备当时持有的分配 | `wddm_bo_alloc` |
| `failed to allocate a %s object (%zu bytes from the device allocator)` | 设备分配器（主机内存）分不出后端自己的对象，没有调用内核；建 BO 时对象是 `pan_wddm_kmod_bo` | `wddm_log_host_alloc_failure` |
| `pan_wddm_kmod cannot import hAllocation=%u size=%llu` | 导入的句柄为 0 或大小为 0 | `pan_wddm_kmod_bo_import` |
| `D3DKMTDestroyAllocation2 failed (nt=0x%08lX, handle=%u)` | 释放时销毁分配失败，句柄已不可用 | `wddm_bo_free` |
| `bo_get_mmap_offset is not supported by pan_wddm_kmod (use bo_mmap/Lock2)` | 调用方采用了取偏移的旧路 | `wddm_bo_get_mmap_offset` |
| `pan_wddm_kmod only supports whole-BO CPU mappings (offset=%lld size=%zu, BO size=%llu)` | 映射带了偏移或不是整 BO | `wddm_bo_mmap` |
| `D3DKMTLock2 failed (nt=0x%08lX, handle=%u)` | `Lock2` 失败，`bo_mmap` 回 `MAP_FAILED` | `wddm_bo_mmap` |
| `pan_wddm_kmod: D3DKMTUnlock2 failed on %s (bo=%p alloc=0x%x size=%llu, nt=0x%08lX); the CPU mapping is treated as released, later failures are only counted` | `Unlock2` 失败，映射照旧当作已解除。`%s` 是 `dropping the CPU mapping`（释放或让出 BO）。设备已移除时不写 | `wddm_bo_drop_cpu_map_locked` |
| `pan_wddm_kmod: D3DKMTUnlock2 failed again (nt=0x%08lX), total %u` | `Unlock2` 累计失败满 1024 的倍数次 | `wddm_log_unlock2_failure` |
| `pan_wddm_kmod: Escape(VM_GET_STATE) failed for vm=%p (hDevice=0x%x): nt=0x%08lX, envelope status=0x%08lX; the VM is reported FAULTY (failure #%u, only the first and every 1024th are written)` | VM 状态查询的 Escape 失败，按故障报告 | `wddm_vm_query_state` |
| `pan_wddm_kmod: VM_GET_STATE reports vm=%p (hDevice=0x%x) not usable: state=%u (USABLE is %u); the VM is reported FAULTY (#%u, only the first and every 1024th are written)` | GPU 内核驱动报告 VM 不可用（GPU 缺页或复位之后），按故障报告 | `wddm_vm_query_state` |
| `pan_wddm_kmod: adapter enumeration: %lu adapter(s)`（`info`） | 开始枚举适配器，带枚举到的个数 | `pan_wddm_kmod_enumerate_adapters` |
| `pan_wddm_kmod: adapter[%lu] luid=%08X:%08X open_nt=0x%08lX type_nt=0x%08lX type=0x%lX render=%u display=%u soft=%u indirect=%u -> %s, %s`（`info`） | 一个适配器的识别结论，以及是否交给 Vulkan | `pan_wddm_kmod_enumerate_adapters` |
| `pan_wddm_kmod: %lu of %lu adapter(s) given to Vulkan/OpenGL/OpenCL: %s` | 枚举汇总。至少一个交出时是 `info`，一个也没有时是 `error`，列表写 `none` | `pan_wddm_kmod_enumerate_adapters` |
| `D3DKMTCreatePagingQueue failed (nt=0x%08lX)` | 建分页队列失败，建 VM 失败 | `wddm_vm_create` |
| `D3DKMTDestroyPagingQueue failed (nt=0x%08lX)` | 拆分页队列失败 | `wddm_vm_destroy` |
| `D3DKMTMapGpuVirtualAddress failed (nt=0x%08lX, handle=%u, va=0x%llX, object=allocation size=%llu; live allocations made by this device: %d, %lld bytes)` | 映射 GPU 地址失败，带分配的大小与本设备当时持有的分配 | `wddm_vm_bind` |
| `D3DKMTMapGpuVirtualAddress returned 0x%llX, requested 0x%llX` | 显式地址映射回来的地址与请求不符，按失败处理 | `wddm_vm_bind` |
| `D3DKMTMakeResident failed (nt=0x%08lX, handle=%u, object=allocation size=%llu NumBytesToTrim=%llu; live allocations made by this device: %d, %lld bytes)` | 首次映射时驻留失败。`NumBytesToTrim` 是系统在预算不足时给出的要让出的字节数 | `wddm_vm_bind` |
| `pan_wddm_kmod: %s returned STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE (0x%08lX): the system put this device in the error state, …` | 内核调用返回 `0xC01E0200`，设备标成错误态。每个设备只写第一次，全文见 [design.md › 设备进入错误态](design.md#设备进入错误态) | `pan_wddm_kmod_note_nt` |
| `pan_wddm_kmod: bo=%p alloc=0x%x size=%llu reclaimed with result %s, contents are invalid and the BO stays usable (discarded %llu)` | BO 缓存取出的块收回结果是 `DISCARDED` 或 `NOT_COMMITTED`，前 8 条 | `wddm_bo_make_unevictable` |
| `D3DKMTFreeGpuVirtualAddress failed (nt=0x%08lX, va=0x%llx)` | 解绑释放地址失败 | `wddm_vm_bind` |
| `pan_wddm_kmod only supports PAN_KMOD_VM_OP_MODE_IMMEDIATE (mode=%d)` | 用了异步或未知的 VM 操作模式 | `wddm_vm_bind` |
| `PAN_KMOD_VM_OP_MODE_DEFER_TO_NEXT_IDLE_POINT requires PAN_KMOD_VM_FLAG_TRACK_ACTIVITY` | 延迟解绑要 VM 带活动跟踪标志 | `wddm_vm_bind` |
| `pan_wddm_kmod doesn't support VM op type %d` | VM 操作的类型不支持 | `wddm_vm_bind` |
| `pan_wddm_kmod: bo=%p alloc=0x%x was offered and is being mapped, reclaimed first` | 已让出的 BO 又被映射，先收回 | `wddm_bo_map` |
| `pan_wddm_kmod: residency trim cannot evict (object=allocation handle=0x%x size=%llu field=xport->evict): this transport has no Evict entry, the allocation stays resident` | 回调传输的运行时没有给 `pfnEvictCb`，逐出请求按"没逐出"处理 | `wddm_resid_evict_obj` |
| `pan_wddm_kmod: Evict failed, the allocation stays resident (object=allocation handle=0x%x size=%llu nt=0x%08lX NumBytesToTrim=%llu)` | 系统拒绝逐出，状态不变 | `wddm_resid_evict_obj` |
| `pan_wddm_kmod: cannot re-resident an evicted imported allocation (object=allocation handle=0x%x size=%llu field=vm): the BO has no VM, its paging fence cannot be recorded` | 已逐出的受管分配没有 VM，无法重新驻留，含它的批次不提交 | `wddm_resid_resident_obj` |
| `pan_wddm_kmod: re-resident of an evicted imported allocation failed, the batch is dropped (object=allocation handle=0x%x size=%llu nt=0x%08lX NumBytesToTrim=%llu)` | 提交路径重新驻留失败，批次按失败处理 | `wddm_resid_resident_obj` |
| `pan_wddm_kmod: re-resident for a video mapping failed, the mapping is refused (object=allocation handle=0x%x size=%llu nt=0x%08lX NumBytesToTrim=%llu)` | 视频映射钉住时重新驻留失败，映射按失败处理 | `wddm_resid_pin_make_resident` |
| `pan_wddm_kmod: cannot re-resident a pinned imported allocation (object=allocation handle=0x%x size=%llu field=vm): the BO has no VM, its paging fence cannot be recorded` | 视频钉住时重新驻留找不到 VM，钉住失败 | `wddm_resid_pin_make_resident` |
| `pan_wddm_kmod: residency budget: no render adapter of this driver was found (%lu adapter(s) enumerated); the pressure-based aging grace period is unbounded until a later sample succeeds` | 识别不出本驱动的适配器，预算未知，普通对象按压力规则的宽限期按无限（只能放在光圈段的对象仍按固定宽限期老化） | `wddm_resid_budget_sample` |
| `pan_wddm_kmod: residency budget: cannot open the adapter (luid=%08X:%08X, nt=0x%08lX); the pressure-based aging grace period is unbounded until a later sample succeeds` | 按 LUID 打开适配器失败，预算未知 | `wddm_resid_budget_sample` |
| `pan_wddm_kmod: residency budget: D3DKMTQueryVideoMemoryInfo failed (object=process field=MemorySegmentGroup value=%u nt=0x%08lX); the pressure-based aging grace period is unbounded until a later sample succeeds` | 预算查询失败，预算未知 | `wddm_resid_budget_sample` |
| `pan_wddm_kmod: residency budget sample: status=%s budget=%llu current_usage=%llu pressure=%.3f grace_ms=%s`（`info`） | 一次预算样本：设备第一次查询、以后每次查询失败、压力跨过 0.7 门限（升或降）时各写一行，逐次查询不写。`status` 是 `ok`、`no_adapter`、`open_failed` 或 `query_failed`；`pressure` 是 `current_usage / budget`（上限 1.0，预算未知时 0）；`grace_ms` 是按压力规则得出的宽限期（数字）或 `infinite`（无限） | `wddm_resid_budget_sample` |
| `pan_wddm_kmod: TrimResidencySet #%u (TrimFlags=0x%x PeriodicTrim=%u RestartPeriodicTrim=%u TrimToBudget=%u NumBytesToTrim=%llu): evicted=%u bytes=%llu failed=%u`（`info`） | 每次修剪的整行，前 16 次与按 1024 的倍数 | `pan_wddm_kmod_resid_trim` |
| `pan_wddm_kmod: residency of imported shared allocations on this device: managed=%u evicted=%llu (%llu bytes) re-resident=%llu (%llu bytes) aged_evicted=%llu (%llu bytes) aged_fixed_evicted=%llu (%llu bytes) periodic_trims=%llu (evicted %llu) budget_trims=%llu (evicted %llu) evict_failed=%llu pins=%llu unpins=%llu`（`info`） | 设备销毁时的汇总；受管对象数峰值大于 0 的设备一律写。`aged_evicted` 是全部老化逐出，`aged_fixed_evicted` 只算按固定宽限期（只能放在光圈段的对象）逐出的；周期修剪与按预算修剪的 `evicted` 按逐次修剪的结果累加，与 `TrimResidencySet` 逐次行之和相等 | `wddm_dev_destroy` |
| `pan_wddm_kmod: residency reference ignored (object=bo %p field=dev->ops value=%p): not a WDDM device` | 提交路径对非 WDDM 设备的记录引用，什么都不做 | `pan_wddm_kmod_note_resid_ref` |

让出与收回、分配日志、打开共享资源的日志行不在本表，见[显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md)、[ETW 事件与诊断报告](../../../kmd/diagnostics/etw/README.md)与 [README › Open 的日志](README.md#open%20的日志)。

## 开关

| 名称 | 取值 | 缺省 | 生效时机 | 依据 |
|---|---|---|---|---|
| `PAN_WDDM_OFFER_MIN_BYTES` | 字节数，十进制或 `0x` 十六进制；`0` 表示不让出 | 1 MiB（1048576 字节） | 每次 BO 缓存放入、判定之前读一次 | `pan_wddm_kmod_offer_min_bytes`；[显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md) |
| `PAN_WDDM_COHERENCY_DIAG` | 逗号分隔的标志名：`desc_uncached`、`submit_dsb`、`zeroed`、`pool_poison`、`heap_chunks8`、`heap_chunks3`、`heap_chunks4`、`heap_chunks5`、`tiling_wait_all`、`frag_end_wait_all`、`frag_sync_log`、`frag_plist_snap`、`frag_start_delay`、`vt_sync_system`、`oom_order_old`、`oom_order_a`，另有数值项 `heap_max<N>`（N 为 8～127）；不能识别的名字写一行警告并忽略 | 未设（诊断用开关，缺省关；交接次序为 b） | 进程里第一次建成 kmod 设备时读一次 | `pan_wddm_coherency_diag_parse`、`pan_wddm_kmod_coherency_diag`；[design.md › 一致性诊断开关](design.md#一致性诊断开关) |

- 本模块不读注册表，也没有别的环境变量开关。
- 让出与收回的六个计数器（`struct pan_wddm_kmod_offer_stats`）用 `pan_wddm_kmod_offer_stats_get` 取快照，字段含义见[显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md)，见 `pan_wddm_kmod.h`。

### 一致性诊断开关的日志

| 行（原文，`%llu` 在源码里是 `PRIu64`） | 含义 | 依据 |
|---|---|---|
| `wddm: coherency diag: <标志列表>; tiler oom order <b\|a\|old>`（`info`） | 环境变量设了且不为空时，打开了的标志（逗号分隔，没有时写 `none`）与 tiler OOM 处理程序的交接次序，例如 `wddm: coherency diag: desc_uncached; tiler oom order b`、`wddm: coherency diag: none; tiler oom order b`（只写了 `heap_max16`）。每个进程一行 | `wddm_coh_diag_read_env`、`pan_wddm_coherency_diag_oom_order` |
| `wddm: coherency diag: PAN_WDDM_COHERENCY_DIAG="%s" has %u unknown name(s), the first is "%.*s"; known names are desc_uncached, submit_dsb, zeroed, pool_poison, heap_chunks3/4/5/8, tiling_wait_all, frag_end_wait_all, frag_sync_log, frag_plist_snap, frag_start_delay, vt_sync_system, oom_order_old, oom_order_a and heap_max<N> (N 8..127), unknown names are ignored`（`warning`） | 取值里有不能识别的名字。每个进程一行 | `wddm_coh_diag_read_env` |
| `wddm: coherency diag: allocation 0x%x size %llu flags 0x%x not zeroed`（`info`） | `zeroed` 打开时，系统给的分配 `Zeroed = 0`。`allocation` 是分配句柄，`flags` 是 kmod 的 BO 标志。每个进程前 8 条 | `wddm_coh_diag_note_zeroed` |
| `wddm: coherency diag: allocation 0x%x size %llu flags 0x%x was made through the runtime callbacks, which do not return D3DKMT_CREATEALLOCATIONFLAGS.Zeroed; such allocations are not counted (later ones are not logged)`（`info`） | `zeroed` 打开时，分配经运行时回调传输建出，读不到 `Zeroed`。每个进程一行 | `wddm_coh_diag_note_zeroed` |
| `wddm: coherency diag: zeroed %u of %u allocation(s), not zeroed %u (at process exit)`（`info`） | `zeroed` 打开时，进程退出时的汇总，字段同下一行。程序不销毁设备就退出时只有这一行 | `wddm_coh_diag_log_zeroed_at_exit` |
| `panvk: pool poison: id 0x%02x = pool "%s" (first block %zu bytes at gpu va 0x%llx); every 64-bit word of a block handed to this pool is 0x%llx + offset`（`info`） | `pool_poison` 打开时，每个池号第一次填块时一行：池号、池的标签、哨兵的基值。两个标签散列到同一池号时只有先出现的那个有这一行 | `panvk_pool_poison_backing`（`panvk_mempool.c`） |
| `panvk: coherency diag tiling_wait_all: no effect, the end of tiling already waits for all iteration scoreboard slots`（`info`） | `tiling_wait_all` 打开时，每次建物理设备一行。它不再改变行为，这一行说明这已经是缺省做法 | `panvk_physical_device.c` |
| `panvk: coherency diag frag_end_wait_all: no effect, the deferred operations that end the fragment job already wait for all iteration scoreboard slots`（`info`） | `frag_end_wait_all` 打开时，每次建物理设备一行。它不再改变行为，这一行说明这已经是缺省做法 | `panvk_physical_device.c` |
| `panvk: coherency diag frag_sync_log: the fragment stream records the tiling wait point, the vertex/tiler sequence number read after the wait and the pass counts in the line after the queue sync objects (syncobjs +0x40)`（`info`） | `frag_sync_log` 打开时，每次建物理设备一行 | `panvk_physical_device.c` |
| `panvk: coherency diag frag_plist_snap: after the tiling wait the fragment stream copies the tiler context (128 bytes) and the first 128 bytes of its bin pointer table into a ring of 8 slots after the queue sync objects (header syncobjs +0x80, slots from +0xc0, 0x140 bytes each, magic 0x4e534c50)`（`info`） | `frag_plist_snap` 打开时，每次建物理设备一行 | `panvk_physical_device.c` |
| `panvk: coherency diag frag_start_delay: after the tiling wait the fragment stream does 2 rounds of the snapshot's loads and stores inside the queue sync object allocation (header syncobjs +0x80, magic 0x4c444c50), without reading the tiler context or the bin pointer table`（`info`） | `frag_start_delay` 打开、`frag_plist_snap` 没开时，每次建物理设备一行 | `panvk_physical_device.c` |
| `panvk: coherency diag frag_start_delay is ignored: frag_plist_snap is also set and uses the same memory`（`warning`） | 两个标志同开时，每次建物理设备一行；只做快照 | `panvk_physical_device.c` |
| `panvk: coherency diag vt_sync_system: the vertex/tiler stream signals the fragment stream after the tiling with a system scope sync add (the default is the CSG scope)`（`info`） | `vt_sync_system` 打开时，每次建物理设备一行 | `panvk_physical_device.c` |
| `panvk: coherency diag: precompiled kernel %u dispatched on the vertex/tiler stream (first time in this process; the stream moves to the next iteration scoreboard slot)`（`info`） | 任何标志打开时，进程里第一次把预编译内核发到顶点与分块命令流上 | `panvk_vX_cmd_precomp.c` |
| `panvk: coherency diag heap_chunks%u: tiler heap starts with %u chunks instead of %u`（`info`） | `heap_chunks8`、`heap_chunks3`、`heap_chunks4`、`heap_chunks5` 之一打开时，每次建物理设备一行，前两个数都是实际取的块数 | `panvk_physical_device.c` |
| `panvk: coherency diag heap_max%u: tiler heap max chunks %u instead of %u`（`info`） | 写了合法的 `heap_max<N>` 时，每次建物理设备一行，前两个数都是 N，第三个是缺省上限 64（`PANVK_CSF_TILER_MAX_CHUNKS`） | `panvk_physical_device.c` |
| `panvk: coherency diag: PAN_WDDM_COHERENCY_DIAG="%s" has a heap_max name outside heap_max8..heap_max127 or without a number; it is ignored`（`warning`） | `heap_max` 打头的名字越界或后面不是数字，每次建物理设备一行；那一项不生效 | `panvk_physical_device.c`、`pan_wddm_coherency_diag_heap_max` |
| `wddm: coherency diag: zeroed %u of %u allocation(s), not zeroed %u`（`info`） | `zeroed` 打开时，每个 kmod 设备销毁时的汇总：`Zeroed = 1` 的个数、计数的分配总数、`Zeroed = 0` 的个数。全进程累计，最后一行是全进程的总数 | `wddm_coh_diag_log_zeroed_total` |

这几行写到进程的标准错误与调试输出。开发板上用 `tools/board/perf-bench.ps1` 的 `Invoke-BenchExe` 启动的程序（例如 Zink 的 `glbench`），标准错误接在标准输出之后存进同一个逐次输出文件（`-SaveTo` 给的文件）。
