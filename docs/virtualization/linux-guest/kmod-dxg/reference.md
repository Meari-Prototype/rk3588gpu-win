# kmod dxg 后端：接口与类型参考

上级：[kmod dxg 后端](README.md)。路线与传输表见 [design.md](design.md)。

本文件写 Linux 来宾档自带的 Windows ABI 声明：头文件的生效范围、后端宏、类型宽度与结构布局。

## ABI 头文件

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_abi.h` | 后端宏与基础类型：`ULONG`、`UINT`、`BOOL`、`LONG`、`NTSTATUS`、`D3DKMT_HANDLE`、`HANDLE`、`ULONGLONG`、`WCHAR`、`LUID` |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_abi_dev.h` | 适配器与设备结构：枚举、按 LUID 打开、建设备/拆设备、查询适配器信息与硬件调度能力 |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_abi_alloc.h` | 分配、锁、GPU 地址、驻留、分页队列与按 NT 句柄打开的结构 |
| `mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_abi_sync.h` | 同步对象、上下文、Escape、提交与硬件队列的结构 |

头文件不包含 Windows SDK 头与 DirectX-Headers。字段按 SDK 头的顺序与名字声明，每个结构旁写 `[SDK: 头文件:行号]`，声明后用 `_Static_assert` 核对大小与关键字段偏移。大小按 Windows 的 64 位 ABI 手算；x86_64 与 aarch64 都是 LP64，两档数值相同。

探针 `tools/wsl/dxgprobe.c` 已在电脑 WSL 上验证过其中五项的大小，本模块的断言值与之一致：`D3DKMT_ADAPTERINFO` 20、`D3DKMT_ENUMADAPTERS2` 16、`D3DKMT_QUERYADAPTERINFO` 24、`D3DKMT_CREATEDEVICE` 64、`D3DKMT_ADAPTERTYPE` 4（`tools/wsl/dxgprobe.c` 声明处的 `_Static_assert`）。

## 后端宏

| 宏 | 取值 | 在哪定义 | 用途 |
|---|---|---|---|
| `PAN_WDDM` | 1 | Windows 档：`pan_wddm_abi.h` 在 `_WIN32` 下定义；Linux 来宾档：构建系统加 `-DPAN_WDDM` | WDDM kmod 后端正在编 |

规则：

- 共用文件里只把与 WDDM 后端有关的 `_WIN32` 条件改成 `PAN_WDDM`。按操作系统区分的条件（WSI 平台、DLL 导出、build-id）仍用 `_WIN32`。
- 头文件的结构声明在 `defined(PAN_WDDM) && !defined(_WIN32)` 下。Windows 档包含这些头不产生任何声明，类型仍由 `windows.h` 与 `d3dkmthk.h` 提供；先在 `pan_wddm_abi.h` 中定义 `PAN_WDDM`，供后续条件使用。
- Linux 上没有 `PAN_WDDM` 的构建（DRM 后端）包含这些头时同样为空。

### 共用文件里的用法

| 文件 | `PAN_WDDM` 的用法 |
|---|---|
| `pan_wddm_abi.h` | Windows 档在 `_WIN32` 下定义 `PAN_WDDM`；Linux 来宾档由构建加 `-DPAN_WDDM` |
| `pan_kmod.h` | 顶部无条件包含 `pan_wddm_abi.h`，因此包含它的翻译单元在 Windows 档也能取得宏定义；`bo_export`、`bo_mmap`、`bo_munmap` 的条件用它（分配句柄导入的三个声明已移到 `pan_wddm_kmod.h`）；Linux 来宾档不包含 `xf86drm.h`，就地声明 `drmVersion`/`drmVersionPtr` |
| `pan_kmod.c` | `pan_kmod_dev_create` 在 `PAN_WDDM` 下选 wddm 后端；`pan_kmod_bo_import` 在 `PAN_WDDM` 下回 `NULL`。`pan_kmod_bo_import_wddm` 在 `pan_wddm_bo.c`，来宾档同样编 |
| `pan_wddm_kmod.c`、`pan_wddm_kmod_util.c`、`pan_wddm_kmod_submit.c`、`pan_wddm_fence.c` | 全文的条件用 `PAN_WDDM`；Windows 档包含 SDK 头，Linux 来宾档包含四个 ABI 头 |
| `pan_wddm_kmod_priv.h`、`pan_wddm_xport.h`、`pan_wddm_kmod.h`、`pan_wddm_fence.h` | 头文件本身的条件用 `PAN_WDDM`；每个头在条件前包含 `pan_wddm_abi.h` |
| `pan_wddm_xport.h` | 声明 `pan_wddm_xport_dxcore`（实现在另一张单），并用 `PAN_WDDM_DEFAULT_XPORT` 选缺省传输：Windows 档是 `pan_wddm_xport_kmt`，Linux 来宾档是 `pan_wddm_xport_dxcore` |

Linux 来宾档不编回调传输（`pan_wddm_xport_d3dddi.c`）与 ETW。`pan_wddm_kmod_submit.c` 的运行时上下文句柄查询、`pan_wddm_fence.c` 的共享栅栏判定与 `pan_wddm_kmod.c` 拆设备时摘登记，都按传输表的 `ctx_lookup`、`dev_destroyed` 槽与 `caps` 位判，两档共用同一段代码；dxcore 表不填这几项，不引用回调传输的符号；`pan_wddm_fence.c` 的按 NT 句柄打开/导出共享栅栏直调 `D3DKMTOpenSyncObjectFromNtHandle2`/`D3DKMTShareObjects`，在来宾档换成返回 -1 并写一行原因。

`pan_kmod.c` 与 `pan_wddm_kmod.c` 的 assert 用了 `__LINE__`。这两个文件不用 `#line`，assert 编入的 `__LINE__` 是实际行号；文件中行号变化时，Windows 档编出的 `.text` 随之改变。

## 传输层

`mesa/src/mesa-26.0.8/src/panfrost/lib/kmod/pan_wddm_xport_dxcore.c` 是 Linux 来宾档的传输实现，内容在 `defined(PAN_WDDM) && !defined(_WIN32)` 下；Windows 档与没有 `PAN_WDDM` 的 Linux 构建编它是空文件，不产生符号。

- 打开方式：首次调用任一入口时执行一次（`dxcore_load_once`，经 `util_call_once` 调用）。先 `dlopen("/usr/lib/wsl/lib/libdxcore.so")`，失败再 `dlopen("libdxcore.so")`；都失败时写一行原因，整个传输不可用，此后不再重试。
- 多线程：多个线程同时首次进入时，只有一个线程执行打开与解析，其余线程等它做完。函数指针表、库路径与状态只由这一次初始化写入，状态最后以 release 语义写、各入口以 acquire 语义读，读到结果的线程同时看到完整的函数指针表。失败时关闭库也在这一次初始化之内，此时没有线程用过这个库。成功打开的库在进程内一直保持打开。日志计数器用原子操作递增。
- 导出表：`struct pan_wddm_xport` 的 38 个入口里，32 个经 `libdxcore` 转发、对应 33 个导出：30 个必需导出与 3 个可选导出（`D3DKMTEnumAdapters3`、`D3DKMTSignalSynchronizationObjectFromGpu2`、`D3DKMTUpdateGpuVirtualAddress`）。其余 6 个入口恒为 `NULL`、不取导出：表尾硬件队列的五个入口（[design.md](design.md) 的"硬件队列：来宾不使用"）与 `va_share_key`。下列 30 个必需导出缺任何一个都使整个传输不可用：

```
D3DKMTEnumAdapters2              D3DKMTOpenAdapterFromLuid
D3DKMTCreateDevice               D3DKMTDestroyDevice
D3DKMTCloseAdapter               D3DKMTQueryAdapterInfo
D3DKMTCreateAllocation2          D3DKMTDestroyAllocation2
D3DKMTLock2                      D3DKMTUnlock2
D3DKMTOfferAllocations           D3DKMTReclaimAllocations2
D3DKMTCreatePagingQueue          D3DKMTDestroyPagingQueue
D3DKMTMapGpuVirtualAddress       D3DKMTFreeGpuVirtualAddress
D3DKMTMakeResident               D3DKMTQueryResourceInfoFromNtHandle
D3DKMTOpenResourceFromNtHandle   D3DKMTReserveGpuVirtualAddress
D3DKMTDestroyKeyedMutex          D3DKMTCreateSynchronizationObject2
D3DKMTDestroySynchronizationObject
D3DKMTSignalSynchronizationObjectFromCpu
D3DKMTWaitForSynchronizationObjectFromCpu
D3DKMTWaitForSynchronizationObjectFromGpu
D3DKMTEscape                     D3DKMTCreateContextVirtual
D3DKMTDestroyContext             D3DKMTSubmitCommand
```

- 可选导出：`D3DKMTEnumAdapters3` 缺时不使传输失败，`enum_adapters` 直接用 `D3DKMTEnumAdapters2`；它存在但任一段调用失败或没有给出适配器时也改用 `D3DKMTEnumAdapters2`。`D3DKMTSignalSynchronizationObjectFromGpu2` 缺时不使传输失败，`signal_synchronization_object_from_gpu` 返回 `0xC000000D`，第一次写一行原因（对象 `libdxcore.so`、字段为导出名、取值 `NULL`），其后仅计数；不退回一版的 `D3DKMTSignalSynchronizationObjectFromGpu`，因为一版结构没有 `Flags` 字段。
- 适配器枚举：`enum_adapters` 把两个函数指针交给 `pan_wddm_xport_enum.c` 的 `pan_wddm_xport_enum_adapters`，KMT 传输调同一个函数。每种导出分两段调用：第一段 `pAdapters` 为 `NULL`，取个数，返回值 0、`0xC0000023`（`STATUS_BUFFER_TOO_SMALL`）与 `0x80000005`（`STATUS_BUFFER_OVERFLOW`）都按个数有效处理；按个数分配数组后第二段填表，只接受 0。第二段之后按 `pan_wddm_kmod_enum_size` 截掉第一段多算的尾部清零项。`D3DKMTEnumAdapters3` 的 `Filter` 置 `IncludeComputeOnly` 与 `IncludeDisplayOnly`。两段之间适配器增加时第二段回 `STATUS_BUFFER_TOO_SMALL`，按失败处理，不重试。
- 转发：纯透传入口一行转发结构指针。`destroy_allocation2` 忽略第三参 `h_rt_resource`。`escape`、`wait_for_synchronization_object_from_gpu`、`signal_synchronization_object_from_gpu` 把 `hcontext` 截断成 32 位填进 `args->hContext`；`create_context_virtual` 调用后把 `args->hContext` 写进 `*out_hcontext`；`destroy_context` 组装 `D3DKMT_DESTROYCONTEXT`；`submit_command` 填 `BroadcastContextCount = 1` 与 `BroadcastContext[0]`。
- 不转发的一项查询：`query_adapter_info` 对 `KMTQAITYPE_WDDM_2_7_CAPS`（70）不调 `D3DKMTQueryAdapterInfo`，直接回 `STATUS_NOT_SUPPORTED`（`0xC00000BB`）。来宾不使用硬件队列，这一项要让设备的结论固定为"硬件调度关闭"，不随宿主的 `HwSchEnabled` 变；其余查询类型照旧透传。
- 表尾硬件队列的五个入口（`create_hw_queue`、`destroy_hw_queue`、`submit_command_to_hw_queue`、`submit_wait_for_sync_objects_to_hw_queue`、`submit_signal_sync_objects_to_hw_queue`）恒为 `NULL`。调用方先判表项再调，因此它们不会被调用。
- 失败：传输不可用时，`enum_adapters` 回 -1，其余入口回 `0xC000000D`（`STATUS_INVALID_PARAMETER`）。缺导出的日志写出对象（`libdxcore.so`）、字段（导出名）与取值（`NULL`）；不可用后各入口的拒绝只在第一个入口写一次（对象为入口名、取值为 `transport-unavailable`），其后仅计数。`KMTQAITYPE_WDDM_2_7_CAPS` 的拒绝同样第一次写全文（对象 `query_adapter_info`、字段 `Type`、取值 `KMTQAITYPE_WDDM_2_7_CAPS(70)`、`hAdapter`、`status` 与 `reason=linux-guest-does-not-use-hardware-queues`），其后仅计数。适配器枚举每种失败写一行原因，第一次全文，其后仅计数：

  ```
  pan_wddm_xport_<传输>: object=enum_adapters export=<导出名> step=<sizing|fill> nt=0x<NTSTATUS> num_adapters=<个数> action=<fallback-D3DKMTEnumAdapters2|fail>; count follows
  ```

  `<传输>` 在本传输是 `dxcore`，在 Windows 的 KMT 传输是 `kmt`。`D3DKMTEnumAdapters3` 的失败带 `action=fallback-D3DKMTEnumAdapters2`，随后改用 `D3DKMTEnumAdapters2`；`D3DKMTEnumAdapters2` 的失败带 `action=fail`，`enum_adapters` 回 -1。分配数组失败另写一行（`field=calloc value=NULL count=<个数> action=fail`）。panvk 侧只看到 `VK_ERROR_INITIALIZATION_FAILED`，原因靠这些行。
- 上下文参数 `ctx` 不使用（调用方传 `NULL`）；错误码、日志与重试仍由调用方负责，本文件只转发。

## 类型宽度

| 类型 | 字节 | SDK 出处 |
|---|---|---|
| `ULONG`、`UINT`、`D3DKMT_HANDLE` | 4 | `[SDK: shared/d3dukmdt.h:367]`、`[SDK: shared/minwindef.h:51]`、`[SDK: shared/minwindef.h:177]` |
| `BOOL`、`LONG`、`NTSTATUS` | 4 | `[SDK: shared/minwindef.h:157]`、`[SDK: shared/ntdef.h:1060]` |
| `HANDLE` 与指针 | 8 | `[SDK: um/winnt.h:707]` |
| `ULONGLONG` | 8 | `[SDK: um/winnt.h:888]` |
| `LUID` | 8：`LowPart` 在 0、`HighPart` 在 4 | `[SDK: um/winnt.h:971-974]` |
| `WCHAR` | 4（Linux 的 `wchar_t`） | 见下节 |

`WCHAR` 在 Windows 上是 16 位，WSL 的 `libdxcore.so` 却按 4 字节的 `wchar_t` 收字符串结构。本模块按 `wchar_t` 声明，与探针的做法一致；受限范围见 [wsl-probe 参考](../wsl-probe/reference.md)的"结构布局"。

## 结构布局

| 结构 | 用途 | 大小 | 关键偏移 | SDK 出处 |
|---|---|---|---|---|
| `D3DKMT_ADAPTERINFO` | `EnumAdapters2`/`3` 的一项 | 20 | `AdapterLuid` 4、`NumOfSources` 12、`bPrecisePresentRegionsPreferred` 16 | `[SDK: shared/d3dkmthk.h:2505-2511]` |
| `D3DKMT_ENUMADAPTERS2` | `D3DKMTEnumAdapters2` 的参数 | 16 | `pAdapters` 8 | `[SDK: shared/d3dkmthk.h:2519-2523]` |
| `D3DKMT_ENUMADAPTERS_FILTER` | `EnumAdapters3` 的过滤位 | 8 | `Value` 0 | `[SDK: shared/d3dkmthk.h:2539-2553]` |
| `D3DKMT_ENUMADAPTERS3` | `D3DKMTEnumAdapters3` 的参数 | 24 | `NumAdapters` 8、`pAdapters` 16 | `[SDK: shared/d3dkmthk.h:2555-2560]` |
| `D3DKMT_OPENADAPTERFROMLUID` | `D3DKMTOpenAdapterFromLuid` 的参数 | 12 | `hAdapter` 8 | `[SDK: shared/d3dkmthk.h:2525-2529]` |
| `D3DKMT_CREATEDEVICEFLAGS` | 建设备的标志位 | 4 | `LegacyMode` 0 | `[SDK: shared/d3dkmthk.h:32-47]` |
| `D3DKMT_CREATEDEVICE` | `D3DKMTCreateDevice` 的参数 | 64 | `Flags` 8、`hDevice` 12、`pCommandBuffer` 16、`CommandBufferSize` 24、`pAllocationList` 32、`AllocationListSize` 40、`pPatchLocationList` 48、`PatchLocationListSize` 56 | `[SDK: shared/d3dkmthk.h:49-67]` |
| `D3DKMT_DESTROYDEVICE` | `D3DKMTDestroyDevice` 的参数 | 4 | `hDevice` 0 | `[SDK: shared/d3dkmthk.h:69-72]` |
| `D3DKMT_CLOSEADAPTER` | `D3DKMTCloseAdapter` 的参数 | 4 | `hAdapter` 0 | `[SDK: shared/d3dkmthk.h:2563-2566]` |
| `D3DKMT_QUERYADAPTERINFO` | `D3DKMTQueryAdapterInfo` 的参数 | 24 | `Type` 4、`pPrivateDriverData` 8、`PrivateDriverDataSize` 16 | `[SDK: shared/d3dkmthk.h:2470-2476]` |
| `D3DKMT_ADAPTERTYPE` | `KMTQAITYPE_ADAPTERTYPE` 的结果 | 4 | `Value` 0 | `[SDK: shared/d3dkmthk.h:1979-2019]` |
| `D3DKMT_WDDM_2_7_CAPS` | `KMTQAITYPE_WDDM_2_7_CAPS` 的结果（硬件调度能力） | 4 | `Value` 0 | `[SDK: shared/d3dkmdt.h:2128-2142]` |

`D3DKMT_CREATEDEVICE` 的首个成员是 `hAdapter` 与 `pAdapter` 的联合体（8 字节），`D3DKMT_CREATEDEVICEFLAGS` 是 32 位位域结构（SDK 里没有整值成员，代码只 `memset` 清零），`D3DKMT_ADAPTERTYPE` 是 32 位位域联合体，三个都按 SDK 的字段顺序声明。`D3DKMT_ENUMADAPTERS_FILTER` 的 `IncludeComputeOnly` 与 `IncludeDisplayOnly` 由传输层置 1，用来枚举计算专用与显示专用适配器。

查询类型只声明后端用到的三项：`KMTQAITYPE_UMDRIVERPRIVATE`（0，认 `QKGR` 应答头）、`KMTQAITYPE_ADAPTERTYPE`（15，排除间接显示与显示侧适配器）与 `KMTQAITYPE_WDDM_2_7_CAPS`（70，硬件调度能力；`pan_wddm_xport_dxcore.c` 不转发这一项）`[SDK: shared/d3dkmthk.h:2363、:2378、:2450]`。

## 分配与分页结构布局

`pan_wddm_abi_alloc.h` 覆盖传输表中 15 个入口用到的结构：`create_allocation2`、`destroy_allocation2`、`lock2`、`unlock2`、`offer_allocations`、`reclaim_allocations`、`create_paging_queue`、`destroy_paging_queue`、`map_gpu_virtual_address`、`free_gpu_virtual_address`、`make_resident`、`reserve_gpu_virtual_address`、`query_resource_info_from_nt_handle`、`open_resource_from_nt_handle`、`destroy_keyed_mutex`。这些结构都没有字符串字段，`WCHAR` 的宽度不影响它们。

| 结构 | 用途 | 大小 | 关键偏移 | SDK 出处 |
|---|---|---|---|---|
| `D3DDDI_ALLOCATIONINFO2` | `CreateAllocation2` 的一项分配 | 96 | `hSection` 8、`pPrivateDriverData` 16、`VidPnSourceId` 28、`Flags` 32、`GpuVirtualAddress` 40、`Reserved` 56 | `[SDK: shared/d3dukmdt.h:419-464]` |
| `D3DKMT_CREATEALLOCATION` | `D3DKMTCreateAllocation2` 的参数 | 72 | `hGlobalShare` 8、`pPrivateRuntimeData` 16、`pPrivateDriverData` 32、`PrivateDriverDataSize` 40、`NumAllocations` 44、`pAllocationInfo2` 48、`Flags` 56、`hPrivateRuntimeResourceHandle` 64 | `[SDK: shared/d3dkmthk.h:1603-1635]` |
| `D3DKMT_DESTROYALLOCATION2` | `D3DKMTDestroyAllocation2` 的参数 | 24 | `phAllocationList` 8、`AllocationCount` 16、`Flags` 20 | `[SDK: shared/d3dkmthk.h:1780-1787]` |
| `D3DKMT_LOCK2` | `D3DKMTLock2` 的参数 | 24 | `hAllocation` 4、`Flags` 8、`pData` 16 | `[SDK: shared/d3dkmthk.h:5124-5130]` |
| `D3DKMT_UNLOCK2` | `D3DKMTUnlock2` 的参数 | 8 | `hAllocation` 4 | `[SDK: shared/d3dkmthk.h:5132-5136]` |
| `D3DKMT_OFFERALLOCATIONS` | `D3DKMTOfferAllocations` 的参数 | 40 | `pResources` 8、`HandleList` 16、`NumAllocations` 24、`Priority` 28、`Flags` 32 | `[SDK: shared/d3dkmthk.h:4755-4765]` |
| `D3DKMT_RECLAIMALLOCATIONS2` | `D3DKMTReclaimAllocations2` 的参数 | 40 | `NumAllocations` 4、`pResources` 8、`HandleList` 16、`pResults` 24、`PagingFenceValue` 32 | `[SDK: shared/d3dkmthk.h:4776-4795]` |
| `D3DKMT_CREATEPAGINGQUEUE` | `D3DKMTCreatePagingQueue` 的参数 | 32 | `Priority` 4、`hPagingQueue` 8、`hSyncObject` 12、`FenceValueCPUVirtualAddress` 16、`PhysicalAdapterIndex` 24 | `[SDK: shared/d3dkmthk.h:5105-5113]` |
| `D3DDDI_DESTROYPAGINGQUEUE` | `D3DKMTDestroyPagingQueue` 的参数 | 4 | `hPagingQueue` 0 | `[SDK: shared/d3dukmdt.h:1648-1651]` |
| `D3DDDI_MAPGPUVIRTUALADDRESS` | `D3DKMTMapGpuVirtualAddress` 的参数 | 104 | `BaseAddress` 8、`hAllocation` 32、`OffsetInPages` 40、`SizeInPages` 48、`Protection` 56、`DriverProtection` 64、`VirtualAddress` 88、`PagingFenceValue` 96 | `[SDK: shared/d3dukmdt.h:1595-1610]` |
| `D3DKMT_FREEGPUVIRTUALADDRESS` | `D3DKMTFreeGpuVirtualAddress` 的参数 | 24 | `BaseAddress` 8、`Size` 16 | `[SDK: shared/d3dkmthk.h:5146-5151]` |
| `D3DDDI_MAKERESIDENT` | `D3DKMTMakeResident` 的参数 | 48 | `NumAllocations` 4、`AllocationList` 8、`Flags` 24、`PagingFenceValue` 32 | `[SDK: shared/d3dukmdt.h:1475-1489]` |
| `D3DDDI_RESERVEGPUVIRTUALADDRESS` | `D3DKMTReserveGpuVirtualAddress` 的参数 | 72 | `hAdapter` 0、`BaseAddress` 8、`Size` 32、`ReservationType` 40、`VirtualAddress` 56、`PagingFenceValue` 64 | `[SDK: shared/d3dukmdt.h:1612-1639]` |
| `D3DDDI_OPENALLOCATIONINFO2` | `OpenResourceFromNtHandle` 的一项分配 | 80 | `pPrivateDriverData` 8、`PrivateDriverDataSize` 16、`GpuVirtualAddress` 24、`Reserved` 32 | `[SDK: shared/d3dukmdt.h:479-486]` |
| `D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE` | `D3DKMTQueryResourceInfoFromNtHandle` 的参数 | 40 | `hNtHandle` 8、`PrivateRuntimeDataSize` 24、`ResourcePrivateDriverDataSize` 32、`NumAllocations` 36 | `[SDK: shared/d3dkmthk.h:1746-1755]` |
| `D3DKMT_OPENRESOURCEFROMNTHANDLE` | `D3DKMTOpenResourceFromNtHandle` 的参数 | 104 | `hNtHandle` 8、`pOpenAllocationInfo2` 24、`PrivateRuntimeDataSize` 32、`pResourcePrivateDriverData` 56、`pTotalPrivateDriverDataBuffer` 72、`hResource` 80、`hKeyedMutex` 84、`pKeyedMutexPrivateRuntimeData` 88、`KeyedMutexPrivateRuntimeDataSize` 96、`hSyncObject` 100 | `[SDK: shared/d3dkmthk.h:1660-1680]` |
| `D3DKMT_DESTROYKEYEDMUTEX` | `D3DKMTDestroyKeyedMutex` 的参数 | 4 | `hKeyedMutex` 0 | `[SDK: shared/d3dkmthk.h:4621-4624]` |

同文件还声明这些标志与枚举，各 4 字节（`D3DDDIGPUVIRTUALADDRESS_PROTECTION_TYPE` 是 8）：

| 类型 | 用途 | SDK 出处 |
|---|---|---|
| `D3DKMT_CREATEALLOCATIONFLAGS` | `D3DKMT_CREATEALLOCATION.Flags`，按 SDK 默认接口版本（WDDM3_2）声明，后端只清零 | `[SDK: shared/d3dkmthk.h:1547-1601]` |
| `D3DDDICB_DESTROYALLOCATION2FLAGS` | `D3DKMT_DESTROYALLOCATION2.Flags` | `[SDK: shared/d3dukmdt.h:579-592]` |
| `D3DDDICB_LOCK2FLAGS` | `D3DKMT_LOCK2.Flags` | `[SDK: shared/d3dukmdt.h:567-577]` |
| `D3DKMT_OFFER_PRIORITY` | 让出优先级，取值 1～4 | `[SDK: shared/d3dkmthk.h:4731-4737]` |
| `D3DKMT_OFFER_FLAGS` | `D3DKMT_OFFERALLOCATIONS.Flags` | `[SDK: shared/d3dkmthk.h:4740-4752]` |
| `D3DDDI_RECLAIM_RESULT` | 收回结果 | `[SDK: shared/d3dukmdt.h:1718-1723]` |
| `D3DDDI_PAGINGQUEUE_PRIORITY` | 分页队列优先级 | `[SDK: shared/d3dukmdt.h:1453-1458]` |
| `D3DDDIGPUVIRTUALADDRESS_PROTECTION_TYPE` | 映射保护位（8 字节） | `[SDK: shared/d3dukmdt.h:1525-1540]` |
| `D3DDDIGPUVIRTUALADDRESS_RESERVATION_TYPE` | 预留类型 | `[SDK: shared/d3dukmdt.h:1588-1593]` |
| `D3DDDI_MAKERESIDENT_FLAGS` | `D3DDDI_MAKERESIDENT.Flags` | `[SDK: shared/d3dukmdt.h:1460-1473]` |

## 同步、上下文、Escape、提交与硬件队列结构布局

`pan_wddm_abi_sync.h` 覆盖共享代码用到的这些传输入口的结构：`create_synchronization_object2`、`destroy_synchronization_object`、`signal_synchronization_object_from_cpu`、`wait_for_synchronization_object_from_cpu`、`wait_for_synchronization_object_from_gpu`、`signal_synchronization_object_from_gpu`、`escape`、`create_context_virtual`、`destroy_context`、`submit_command`，以及硬件队列的 `create_hw_queue`、`submit_command_to_hw_queue`、`submit_wait_for_sync_objects_to_hw_queue`、`submit_signal_sync_objects_to_hw_queue`。四个硬件队列入口在来宾不填表项（[design.md](design.md) 的"硬件队列：来宾不使用"），但结构仍要声明：`pan_wddm_kmod_submit.c` 与 `pan_wddm_fence.c` 两档共用同一段代码。这些结构都没有字符串字段，`WCHAR` 的宽度不影响它们。

| 结构 | 用途 | 大小 | 关键偏移 | SDK 出处 |
|---|---|---|---|---|
| `D3DDDI_SYNCHRONIZATIONOBJECTINFO2` | `CreateSynchronizationObject2` 的属性 | 80 | `Type` 0、`Flags` 4、`MonitoredFence` 8、`SharedHandle` 72 | `[SDK: shared/d3dukmdt.h:1837-1900]` |
| `D3DKMT_CREATESYNCHRONIZATIONOBJECT2` | `D3DKMTCreateSynchronizationObject2` 的参数 | 96 | `Info` 8、`hSyncObject` 88 | `[SDK: shared/d3dkmthk.h:138-143]` |
| `D3DKMT_DESTROYSYNCHRONIZATIONOBJECT` | `D3DKMTDestroySynchronizationObject` 的参数 | 4 | `hSyncObject` 0 | `[SDK: shared/d3dkmthk.h:195-198]` |
| `D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU` | `D3DKMTSignalSynchronizationObjectFromCpu` 的参数 | 32 | `ObjectHandleArray` 8、`FenceValueArray` 16、`Flags` 24 | `[SDK: shared/d3dkmthk.h:5028-5040]` |
| `D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU` | `D3DKMTWaitForSynchronizationObjectFromCpu` 的参数 | 40 | `ObjectHandleArray` 8、`FenceValueArray` 16、`hAsyncEvent` 24、`Flags` 32 | `[SDK: shared/d3dkmthk.h:5011-5026]` |
| `D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU` | `D3DKMTWaitForSynchronizationObjectFromGpu` 的参数 | 80 | `ObjectHandleArray` 8、`MonitoredFenceValueArray` 16 | `[SDK: shared/d3dkmthk.h:5042-5059]` |
| `D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU` | `D3DKMTSignalSynchronizationObjectFromGpu` 的参数 | 80 | `ObjectHandleArray` 8、`MonitoredFenceValueArray` 16 | `[SDK: shared/d3dkmthk.h:5061-5076]` |
| `D3DKMT_ESCAPE` | `D3DKMTEscape` 的参数 | 32 | `Type` 8、`Flags` 12、`pPrivateDriverData` 16、`PrivateDriverDataSize` 24、`hContext` 28 | `[SDK: shared/d3dkmthk.h:3403-3412]` |
| `D3DKMT_CREATECONTEXTVIRTUAL` | `D3DKMTCreateContextVirtual` 的参数 | 40 | `Flags` 12、`pPrivateDriverData` 16、`PrivateDriverDataSize` 24、`ClientHint` 28、`hContext` 32 | `[SDK: shared/d3dkmthk.h:5174-5184]` |
| `D3DKMT_DESTROYCONTEXT` | `D3DKMTDestroyContext` 的参数 | 4 | `hContext` 0 | `[SDK: shared/d3dkmthk.h:126-129]` |
| `D3DKMT_SUBMITCOMMAND` | `D3DKMTSubmitCommand` 的参数 | 384 | `Commands` 0、`BroadcastContextCount` 24、`BroadcastContext` 28、`pPrivateDriverData` 288、`WrittenPrimaries` 304、`HistoryBufferArray` 376 | `[SDK: shared/d3dkmthk.h:5194-5208]` |
| `D3DKMT_CREATEHWQUEUE` | `D3DKMTCreateHwQueue` 的参数 | 48 | `Flags` 4、`PrivateDriverDataSize` 8、`pPrivateDriverData` 16、`hHwQueue` 24、`hHwQueueProgressFence` 28、`HwQueueProgressFenceCPUVirtualAddress` 32、`HwQueueProgressFenceGPUVirtualAddress` 40 | `[SDK: shared/d3dkmthk.h:5466-5478]` |
| `D3DKMT_SUBMITCOMMANDTOHWQUEUE` | `D3DKMTSubmitCommandToHwQueue` 的参数 | 56 | `HwQueueProgressFenceId` 8、`CommandBuffer` 16、`CommandLength` 24、`PrivateDriverDataSize` 28、`pPrivateDriverData` 32、`NumPrimaries` 40、`WrittenPrimaries` 48 | `[SDK: shared/d3dkmthk.h:5218-5236]` |
| `D3DKMT_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE` | `D3DKMTSubmitWaitForSyncObjectsToHwQueue` 的参数 | 24 | `ObjectCount` 4、`ObjectHandleArray` 8、`FenceValueArray` 16 | `[SDK: shared/d3dkmthk.h:5238-5249]` |
| `D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE` | `D3DKMTSubmitSignalSyncObjectsToHwQueue` 的参数 | 40 | `BroadcastHwQueueCount` 4、`BroadcastHwQueueArray` 8、`ObjectCount` 16、`ObjectHandleArray` 24、`FenceValueArray` 32 | `[SDK: shared/d3dkmthk.h:5251-5267]` |

同文件还声明这些标志与枚举，各 4 字节：

| 类型 | 用途 | SDK 出处 |
|---|---|---|
| `D3DDDI_SYNCHRONIZATIONOBJECT_FLAGS` | `D3DDDI_SYNCHRONIZATIONOBJECTINFO2.Flags`，按 SDK 默认接口版本（WDDM3_2）声明 | `[SDK: shared/d3dukmdt.h:1756-1835]` |
| `D3DDDICB_SIGNALFLAGS` | `D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU.Flags` | `[SDK: shared/d3dukmdt.h:1357-1379]` |
| `D3DDDI_WAITFORSYNCHRONIZATIONOBJECTFROMCPU_FLAGS` | `D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU.Flags` | `[SDK: shared/d3dukmdt.h:1996-2008]` |
| `D3DDDI_ESCAPEFLAGS` | `D3DKMT_ESCAPE.Flags` | `[SDK: shared/d3dukmdt.h:594-629]` |
| `D3DDDI_CREATECONTEXTFLAGS` | `D3DKMT_CREATECONTEXTVIRTUAL.Flags` | `[SDK: shared/d3dukmdt.h:672-700]` |
| `D3DKMT_SUBMITCOMMANDFLAGS` | `D3DKMT_SUBMITCOMMAND.Flags` | `[SDK: shared/d3dkmthk.h:5186-5192]` |
| `D3DDDI_CREATEHWQUEUEFLAGS` | `D3DKMT_CREATEHWQUEUE.Flags`，后端只清零 | `[SDK: shared/d3dukmdt.h:717-734]` |
| `D3DDDI_SYNCHRONIZATIONOBJECT_TYPE` | `D3DDDI_SYNCHRONIZATIONOBJECTINFO2.Type`，后端用 `D3DDDI_MONITORED_FENCE` | `[SDK: shared/d3dukmdt.h:1384-1407]` |
| `D3DKMT_ESCAPETYPE` | `D3DKMT_ESCAPE.Type`，只声明 `D3DKMT_ESCAPE_DRIVERPRIVATE` | `[SDK: shared/d3dkmthk.h:2605-2607]` |
| `D3DKMT_CLIENTHINT` | `D3DKMT_CREATECONTEXTVIRTUAL.ClientHint`，只声明 `D3DKMT_CLIENTHINT_UNKNOWN` | `[SDK: shared/d3dkmthk.h:74-76]` |

`D3DKMT_ESCAPE`、`D3DKMT_CREATECONTEXTVIRTUAL`、`D3DKMT_DESTROYCONTEXT`、`D3DKMT_SUBMITCOMMAND` 与 GPU 等/信号同步对象的 `hContext` 在传输层提成 `uint64_t`；头里仍按 SDK 声明 32 位的 `D3DKMT_HANDLE` 字段，由传输在调用前写入（`escape`、`wait_for_synchronization_object_from_gpu`、`signal_synchronization_object_from_gpu`）或调用后读出（`create_context_virtual`）。`submit_command` 的 `BroadcastContextCount` 与 `BroadcastContext[0]` 也由传输填。

四个硬件队列入口的队列句柄按同一约定提成 `uint64_t`（`pan_wddm_xport.h` 的 `create_hw_queue` 等五项）：`D3DKMT_CREATEHWQUEUE` 的 `hHwContext` 由传输在调用前写入、出参 `hHwQueue` 在调用后读出并交给调用方；`D3DKMT_SUBMITCOMMANDTOHWQUEUE` 与 `D3DKMT_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE` 的 `hHwQueue` 由传输在调用前写入；`D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE` 的 `BroadcastHwQueueCount` 恒 1，传输把 `BroadcastHwQueueArray[0]` 填成参数给的句柄。`D3DKMT_SUBMITCOMMANDTOHWQUEUE.WrittenPrimaries` 是指针，与 `D3DKMT_SUBMITCOMMAND` 里的定长数组 `WrittenPrimaries[16]` 不同，按 SDK 声明。

`D3DDDI_SYNCHRONIZATIONOBJECTINFO2` 的联合体以 `Reserved[8]` 为最大成员（64 字节），`MonitoredFence` 一支按 SDK 顺序声明到 `Padding`。`PeriodicMonitoredFence` 用到 `D3DDDI_VIDEO_PRESENT_TARGET_ID`，本头按 SDK 补了这个 `UINT` 的 typedef `[SDK: shared/d3dukmdt.h:362]`；`UINT64`、`D3DGPU_VIRTUAL_ADDRESS` 等已在 `pan_wddm_abi_alloc.h` 中声明，本头包含该文件，不重复定义。

## 字符串字段

本文件声明的结构都没有字符串字段，因此 `WCHAR` 的宽度不影响它们。带字符串的三类结构（`D3DKMT_ADAPTERREGISTRYINFO`、`D3DKMT_DRIVER_DESCRIPTION`、`D3DDDI_QUERYREGISTRY_INFO`）只在探针里按 4 字节 `WCHAR` 声明并验证过；本模块的传输不查询它们，因此不在这里声明。
