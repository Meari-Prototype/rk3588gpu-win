---
id: UMC-KMOD-DEV
title: 设备与显存
paths:
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_adapter.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_bo.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_diag.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_vm.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_priv.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_kmt.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.h
  - mesa:src/panfrost/lib/kmod/pan_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_umdetw.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_umdetw.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_bo_import_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_share_open_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_va_resv_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_update_va_test.c
---
# 设备与显存

上级：[kmod Windows 后端](../README.md)。

本模块是 kmod 的 Windows 后端里管设备与显存的部分：枚举适配器，建设备，取 GPU 属性，建与导入 WDDM 分配，做 CPU 映射，管 GPU 地址与驻留。代码约 3,900 行，按机制分成七个微模块。

## 职责

- 枚举适配器：逐个识别是不是本驱动，把识别出的适配器 LUID 打包成 `uint64_t` 交给调用方。识别之前先查 `KMTQAITYPE_ADAPTERTYPE`：查询成功且 `IndirectDisplayDevice` 置位的适配器（内置虚拟显示器的宿主）不识别，它对私有查询也回本驱动的应答头，只看应答头会把它识别为第二块 GPU。类型查询失败时退回只按应答头判，并写一行原因，见 `pan_wddm_kmod.c` 的 `wddm_adapter_probe`、`pan_wddm_kmod_adapter_verdict`。枚举、按 LUID 打开、识别与关闭句柄是同一段 `wddm_adapter_scan`，下一条也用它。
- 找显示适配器：给 D3D 用户态驱动与 D3D12 用户态驱动的多平面叠加入口用。取第一台识别为本驱动（渲染侧或显示适配器一侧）且 `D3DKMT_ADAPTERINFO.NumOfSources` 不为 0 的适配器，写出 LUID 与显示源个数；间接显示设备与别家的适配器带显示源也不取。找不到回 `-ENOENT`，枚举失败回 -1，各写一行原因（同一原因只写第一次）；不建设备，返回前关闭全部句柄。见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_find_display_adapter` 与 `pan_wddm_kmod_priv.h` 的 `pan_wddm_kmod_adapter_for_display`。KMT 传输的 `D3DKMTCloseAdapter`、`D3DKMTQueryAdapterInfo` 两项按名字从 gdi32 取：D3D 用户态驱动的 DLL 链入了软件档的同名桩，静态引用会落到桩上（`pan_wddm_xport_kmt.c`）。
- 建设备：打开适配器，建 D3DKMT 设备，执行四条 `0xC00` DEV_QUERY 取 GPU_INFO、CSIF、TIMESTAMP、GROUP_PRIORITIES，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_dev_create_with_xport`、`wddm_dev_create_on_adapter`。
- 给 D3D 用户态驱动用运行时给的句柄与回调表建同一个后端，见 `pan_wddm_xport_d3dddi.c` 的 `pan_wddm_kmod_dev_create_from_rt`。
- 建分配、按分配句柄导入、释放分配。分配背后是一块 WDDM 分配，私有数据是 48 字节的 `RKG_ALLOC_PRIV2`，见 `pan_wddm_kmod.c` 的 `wddm_bo_alloc`、`pan_wddm_kmod_bo_import`、`wddm_bo_free`。
- 按 NT 句柄打开别的进程建的共享资源：先查询 D3D 运行时的私有数据与两级私有数据的长度，再按这些长度传入缓冲并打开，核对私有数据，导入成不拥有底层分配的 BO，BO 的大小按 4 KiB 取整。最后一次释放关本进程这次的打开句柄，带键控互斥的资源另关键控互斥与同步对象两个句柄；不销毁 D3D 侧的分配，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_import_shared_nt_handle`。
- 按全局共享句柄打开 D3D10 与 D3D9Ex 建的共享资源：句柄是 32 位的 `D3DKMT_HANDLE`，查询与打开改用 `D3DKMTQueryResourceInfo` 与 `D3DKMTOpenResource2`，其余核对与导入同上；打开没有键控互斥与同步对象的出参，任何路径都不 `CloseHandle`，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_import_shared_global_handle`。
- CPU 映射：整 BO 的 `Lock2` 映射，同一 BO 只映射一次，见 `pan_wddm_kmod.c` 的 `wddm_bo_mmap`。
- GPU 地址：VM 对象只承载一条分页队列，MAP 与 UNMAP 采用 `MapGpuVirtualAddress` 与 `FreeGpuVirtualAddress`，首次映射时驻留，见 `pan_wddm_kmod.c` 的 `wddm_vm_create`、`wddm_vm_bind`。
- GPU 地址预留：不带 `AUTO_VA` 的 VM（Vulkan 逻辑设备与 D3D12 的内部逻辑设备）建立时，把调用方自管的 VA 区间整段向 VidMm 预留；同一进程、同一记账键（LUID 非 0 用 LUID，为 0 时用运行时适配器句柄）上的所有这些 VM 共用一份预留，各自分到互不重叠的子区间做自己的 VA 堆，PanVK 侧用 `pan_wddm_kmod_vm_explicit_va_range` 取回子区间。预留区里的 UNMAP 按 NoAccess 重新映射，那一段仍属预留；最后一个 VM 销毁时才按预留起点整段放掉。同进程别的设备按 BaseAddress 0 映射时，VidMm 不会把它们放进这一段，见 `pan_wddm_kmod.c` 的 `wddm_vm_share_join`、`wddm_va_share_key`、`wddm_vm_map`、`wddm_vm_destroy` 与 `panvk_vX_device.c` 的 `user_va_start`、`user_va_size`。平铺资源的身份分配另按资源预留一段：`BaseAddress` 0 由 VidMm 选址，分配不建 CPU 映射，段随分配释放而整段放掉，见 `pan_wddm_kmod_bo_alloc_gpu_va`。
- 记分页 fence：MAP 与驻留回的点取最大记在 VM 上，提交前由 GPU 侧等，见 `pan_wddm_kmod.c` 的 `wddm_vm_record_paging_fence`。
- 报 VM 状态与 GPU 时间戳，见 `pan_wddm_kmod.c` 的 `wddm_vm_query_state`、`wddm_query_timestamp`。
- 给分配日志提供每个 BO 的登记记录与用途，见 `pan_wddm_kmod.c` 的 `wddm_bo_report`、`wddm_semantic_from_label`。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 设备建立与属性 | `UMC-KMOD-DEV-DEV` | 枚举适配器、建设备、四条 DEV_QUERY 与属性换算、VM 状态与时间戳 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_dev_create_with_xport`、`wddm_dev_create_on_adapter`、`wddm_dev_query_props`、`pan_wddm_kmod_dev_create`、`wddm_dev_destroy`、`wddm_dev_query_user_va_range`；`pan_wddm_kmod_util.c` 的 `pan_wddm_dev_query`；`pan_wddm_adapter.c` 的 `pan_wddm_adapter_probe`、`wddm_adapter_scan`、`pan_wddm_kmod_enumerate_adapters`、`pan_wddm_kmod_find_display_adapter`；`pan_wddm_tiled.c` 的 `pan_wddm_vm_query_state`、`pan_wddm_query_timestamp`；`pan_wddm_xport_d3dddi.c` 的 `pan_wddm_kmod_dev_create_from_rt` |
| 分配与 CPU 映射 | `UMC-KMOD-DEV-BO` | 建、导入、释放分配；整 BO 的 `Lock2` 映射；标签与属主 | `pan_wddm_bo.c` 的 `pan_wddm_bo_alloc`、`pan_wddm_bo_free`、`pan_kmod_bo_import_wddm`、`pan_kmod_bo_import_wddm_opened`、`pan_kmod_bo_disown_wddm`、`pan_wddm_kmod_bo_import`、`pan_wddm_bo_drop_cpu_map_locked`、`pan_wddm_bo_mmap`、`pan_wddm_bo_get_mmap_offset`、`pan_wddm_bo_set_label`、`pan_wddm_kmod_bo_set_owner`、`pan_wddm_kmod_bo_owner`；`pan_wddm_diag.c` 的 `pan_wddm_bo_map` |
| 打开共享资源 | `UMC-KMOD-DEV-SHARE` | 按 NT 句柄与全局共享句柄打开共享资源，核对两级私有数据，管理键控互斥与同步对象句柄 | `pan_wddm_bo.c` 的 `pan_wddm_kmod_bo_import_shared_nt_handle`、`pan_wddm_kmod_bo_import_shared_global_handle`、`wddm_shared_priv_check`、`wddm_shared_alloc_priv`、`wddm_shared_priv_bufs_alloc`、`wddm_shared_open_err`、`wddm_close_opened_resource`、`wddm_close_shared_sync` |
| VM 与 GPU 地址 | `UMC-KMOD-DEV-VM` | 建、拆 VM；MAP、UNMAP；显式地址与自动选址；分页 fence 记账 | `pan_wddm_vm.c` 的 `pan_wddm_vm_create`、`pan_wddm_vm_destroy`、`pan_wddm_vm_map`、`pan_wddm_vm_resv_unmap`、`pan_wddm_vm_record_paging_fence`；`pan_wddm_diag.c` 的 `pan_wddm_vm_bind`、`pan_wddm_map_driver_protection` |
| GPU 地址预留 | `UMC-KMOD-DEV-RESV` | 进程级共用预留：4 GiB 整窗、退路子区间、NoAccess 解除、放回与复用 | `pan_wddm_kmod.c` 的 `wddm_vm_share_join`、`wddm_va_share_take_window`、`wddm_va_share_grant_alloc`、`wddm_va_share_grant_return`、`wddm_va_share_drop_windows`、`wddm_va_fallback_*`、`pan_wddm_kmod_vm_explicit_va_range` |
| 显存让出与收回 | `UMC-KMOD-DEV-EVICT` | BO 级让出、收回、阈值、计数器 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_offer`、`pan_wddm_kmod_bo_reclaim`、`wddm_bo_make_evictable`、`wddm_bo_make_unevictable`、`pan_wddm_kmod_offer_min_bytes` |
| 传输层 | `UMC-KMOD-DEV-XPORT` | 内核调用的函数表与两种实现：KMT 直调、运行时回调；页表更新的两路入口与字段转换 | `pan_wddm_xport.h`；`pan_wddm_xport_kmt.c`；`pan_wddm_xport_d3dddi.c` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| 组、提交、组状态、tiler 堆 | [任务提交](../submission/README.md) |
| 栅栏、信号量、CPU 与 GPU 的等待 | [同步](../sync/README.md) |
| BO 级与资源级的让出、收回，阈值与计数器 | [显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md) |
| 分配日志的提供程序、事件与登记表格式 | [ETW 事件与诊断报告](../../../kmd/diagnostics/etw/README.md) |
| 分配进哪个段、页表属性、驻留通知 | [分配与共享](../../../kmd/memory/allocations/README.md) |
| 每进程地址空间与 GPU 页表 | [进程地址空间](../../../kmd/memory/process-vm/README.md)、[GPU 页表与分页操作](../../../kmd/memory/page-tables/README.md) |
| 适配器私有数据与渲染类 Escape 的字段 | [用户态接口](../../../kmd/uapi/README.md) |
| 物理设备怎么报告给应用、deviceLUID 怎么填 | [设备枚举](../../../vulkan/device-memory/enumeration/README.md) |
| Vulkan 的显存类型与 GPU 地址由谁选 | [显存与地址映射](../../../vulkan/device-memory/memory/README.md) |

## 两种调用方式

Vulkan 驱动直接调 D3DKMT；D3D 用户态驱动不能直调，全部经运行时回调。同一份后端代码靠传输层的函数表切换，两边的差别集中在传输层，见 `pan_wddm_xport.h` 的 `struct pan_wddm_xport`。

| 步骤 | D3D 用户态驱动（回调传输） | Vulkan 驱动（KMT 传输） |
|---|---|---|
| 识别适配器 | 运行时代办：前端打开适配器时给适配器句柄 | 枚举后逐个查：先查 `KMTQAITYPE_ADAPTERTYPE`，查询成功且 `IndirectDisplayDevice` 置位的适配器不识别（间接显示适配器）；其余再查适配器私有信息，只识别应答头魔数 `'QKGR'`。类型查询失败时退回只按魔数判，并写一行原因（句柄、LUID、返回码），见 `pan_wddm_kmod.c` 的 `wddm_adapter_probe` |
| 打开适配器 | 本后端不调，回调表里没有这个入口 | `D3DKMTOpenAdapterFromLuid` |
| 建设备 | 用运行时给的两个句柄与 19 个必备回调建传输上下文，随即执行四条 DEV_QUERY，经 `pfnEscapeCb` | `D3DKMTCreateDevice`，句柄归本模块 |
| 拆设备 | 运行时代办。传输的五个建拆入口是空指针，设备上的适配器与设备句柄恒 0 | 自己先销毁设备，再关适配器 |
| 设备 LUID | 没有，`pan_wddm_kmod_dev_get_luid64` 回 0 | 枚举给的 LUID 打包成 `uint64_t` |
| 建分配 | `pfnAllocateCb`，私有数据与 KMT 侧同为 48 字节 | `D3DKMTCreateAllocation2` |
| 销毁分配 | `pfnDeallocate2Cb`：自有导入按资源句柄，其余按句柄表 | `D3DKMTDestroyAllocation2`：自建按句柄表，自有导入按资源句柄；按 NT 句柄打开的带资源句柄、句柄表为空，只关这次打开，不销毁 D3D 侧的分配 |
| 打开共享资源 | 回调表里没有对应入口，直接拒绝并写一行原因 | `D3DKMTQueryResourceInfoFromNtHandle` 再 `D3DKMTOpenResourceFromNtHandle`；全局共享句柄用 `D3DKMTQueryResourceInfo` 再 `D3DKMTOpenResource2` |
| 关键控互斥与同步对象 | 恒 NULL：回调传输没有打开入口，不经过这一步 | `D3DKMTDestroyKeyedMutex` 与 `D3DKMTDestroySynchronizationObject`，都直通 |
| CPU 映射 | `pfnLock2Cb`、`pfnUnlock2Cb` | `D3DKMTLock2`、`D3DKMTUnlock2` |
| 分页队列 | `pfnCreatePagingQueueCb`，出参拷回 | `D3DKMTCreatePagingQueue` |
| GPU 地址 | `pfnMapGpuVirtualAddressCb`、`pfnFreeGpuVirtualAddressCb`，结构直传 | `D3DKMTMapGpuVirtualAddress`、`D3DKMTFreeGpuVirtualAddress` |
| GPU 地址更新 | `pfnUpdateGpuVirtualAddressCb` 也在设备回调表里，与预留、映射、释放三项相邻；回调传 `D3DDDICB_UPDATEGPUVIRTUALADDRESS`，`hContext` 是运行时的上下文句柄 | `D3DKMTUpdateGpuVirtualAddress`，`hContext` 是本模块打开的上下文句柄 |
| GPU 地址预留 | `pfnReserveGpuVirtualAddressCb`，回调传输的表项与 D3D12 传输都调同一个实现。`hAdapter` 传 0，运行时按它为本次调用填内核句柄 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_reservegpuvirtualaddresscb]。D3D10/11 的平铺资源身份分配按资源预留一段，普通 BO 的 VM 带 `AUTO_VA`，不整段预留；D3D12 的内部逻辑设备按显式地址建 VM，经它预留整窗。回调为 NULL 时回 `PAN_WDDM_NT_ENTRY_ABSENT`：建 VM 不预留、不进 [1 GiB, 4 GiB) 的退路、照样成功；身份分配无法获得地址段，建平铺资源失败 | `D3DKMTReserveGpuVirtualAddress`，按 `hAdapter`、NO_ACCESS |
| 驻留 | `pfnMakeResidentCb`，结构直传 | `D3DKMTMakeResident` |
| Escape | `pfnEscapeCb`，首参是适配器句柄，设备字段必须填运行时设备句柄 | `D3DKMTEscape`，适配器与设备句柄是本模块打开的 |
| 返回码 | 回调回 `HRESULT`，传输集中折成 `NTSTATUS` | 直接是 `NTSTATUS` |

页表更新按段分组，一次调用的目的地址属于同一段预留；每次系统调用不超过 128 项，块与块之间等渲染上下文的监视栅栏 N+1，下一批从 N+1 开始。回调为空或回错时不静默失败：等 GPU 空闲后改为立即映射，映射后等分页栅栏；`COPY` 与 `DoNotWait` 下的退路按原因拒绝。两路的结构、字段转换与退路的完整口径见[平铺资源的 GPU 地址更新](../../../d3d11/optional/tile-gpuva/README.md)（`D11-OPT-TGVA`）[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_updategpuvirtualaddresscb]。

## 代码位置

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

| 内容 | 位置 |
|---|---|
| 设备、属性、分配、CPU 映射、打开共享资源、VM、GPU 地址、页表更新、预留、让出收回 | `src/panfrost/lib/kmod/pan_wddm_kmod.c` |
| 两个翻译单元共用的设备结构与 Escape 信封助手 | `src/panfrost/lib/kmod/pan_wddm_kmod_priv.h` |
| 传输层函数表 | `src/panfrost/lib/kmod/pan_wddm_xport.h` |
| KMT 传输：本目录唯一直接调 `D3DKMT*` 的文件 | `src/panfrost/lib/kmod/pan_wddm_xport_kmt.c` |
| 回调传输：回调结构的誊写、组句柄映射 | `src/panfrost/lib/kmod/pan_wddm_xport_d3dddi.c` |
| 对外声明 | `src/panfrost/lib/kmod/pan_wddm_kmod.h` |
| 后端选择 | `src/panfrost/lib/kmod/pan_kmod.c` 的 `PAN_WDDM` 分支（上游文件的本地改动） |
| 分配句柄导入的去重与引用计数 | `src/panfrost/lib/kmod/pan_wddm_bo.c` 的 `pan_kmod_bo_import_wddm` |
| 设备核心的叶子原语：Escape 信封、内核调用结果的记账、设备移除判定、DEV_QUERY、分配失败日志、PanVK 视频事实用的三个公开入口 | `src/panfrost/lib/kmod/pan_wddm_kmod_util.c` |
| 分配日志的登记表与事件 | `src/panfrost/lib/kmod/pan_wddm_umdetw.c`、`pan_wddm_umdetw.h` |
| 电脑单测 | `src/panfrost/lib/kmod/pan_wddm_kmod_bo_import_test.c` |
| 电脑单测：按 NT 句柄打开共享资源 | `src/panfrost/lib/kmod/pan_wddm_kmod_share_open_test.c` |
| 电脑单测：GPU 地址预留 | `src/panfrost/lib/kmod/pan_wddm_kmod_va_resv_test.c` |
| 电脑单测：页表更新 | `src/panfrost/lib/kmod/pan_wddm_kmod_update_va_test.c` |

## 开发板上发现的问题

### 按 NT 句柄打开 D3D11 共享纹理被系统拒绝

- 现象：`vkinterop` 在会话 0 运行。D3D11 在本项目适配器上以功能等级 10_1 建 256×256 `B8G8R8A8_UNORM` 纹理，misc 为 `SHARED_NTHANDLE|SHARED_KEYEDMUTEX`，取 NT 句柄成功。Vulkan 导入时失败：

  ```
  MESA: error: D3DKMTOpenResourceFromNtHandle failed (handle=00000000000000CC, nt=0xC000000D, hAllocation=0x0)
  ERROR: vkGetMemoryWin32HandlePropertiesKHR rejected the NT handle (step 'vkGetMemoryWin32HandlePropertiesKHR')
      result=VK_ERROR_INVALID_EXTERNAL_HANDLE handleType=D3D11_TEXTURE_BIT handle=0xcc
  ```

- 共享纹理在内核里建好了：256x256、pitch 1024、size 0x40000，资源级私有数据 56 字节，分配级 48 字节。D3D 用户态驱动一侧是 `CreateSharedResource #1: 256x256 pitch 1024 size 262144 hAllocation=0x40000740`。
- 之后这个分配没有第二条打开记录。系统显示内核（dxgkrnl）在调 GPU 内核驱动的打开分配之前，就以参数无效拒绝了。
- `D3DKMTQueryResourceInfoFromNtHandle` 成功了：代码只在它失败时写日志，本次实测没有那一行。

两步入参按 SDK 的 `d3dkmthk.h` 逐字段核对如下（Query 结构 `[SDK: d3dkmthk.h:1746-1755]`，Open 结构 `[SDK: d3dkmthk.h:1660-1680]`，`D3DDDI_OPENALLOCATIONINFO2` `[SDK: d3dukmdt.h:479-486]`）：

| 步骤 | 字段 | SDK 的说明 | 本驱动的用法 |
|---|---|---|---|
| Query | `hDevice` | 入参，标识设备 | Vulkan 驱动自己建的 D3DKMT 设备 `wdev->hDevice` |
| Query | `pPrivateRuntimeData`、`PrivateRuntimeDataSize` | 进出同用；指针为空时出参是运行时私有数据要多大 | 空、0；出参的长度用来分配缓冲 |
| Query | `TotalPrivateDriverDataSize`、`ResourcePrivateDriverDataSize`、`NumAllocations` | 出参 | 用 |
| Open | `hDevice` | 入参 | 同 Query |
| Open | `NumAllocations` | 入参，资源的分配个数 | 取 Query 的出参（已核对为 1） |
| Open | `pOpenAllocationInfo2` | 入参，数组 | 1 个，全 0 |
| Open | `pPrivateRuntimeData`、`PrivateRuntimeDataSize` | 入参，调用方的缓冲，运行时私有数据拷进来 | Query 报的长度和同长度的缓冲 |
| Open | `pResourcePrivateDriverData`、`ResourcePrivateDriverDataSize` | 入参，调用方的缓冲 | Query 报的长度和缓冲 |
| Open | `pTotalPrivateDriverDataBuffer`、`TotalPrivateDriverDataBufferSize` | 进出同用；出参是实际写入的长度 | Query 报的长度和缓冲 |
| Open | `pKeyedMutexPrivateRuntimeData`、`KeyedMutexPrivateRuntimeDataSize` | 入参，可为空，此时长度必须为 0；互斥已有数据时不拷 | 空、0 |
| Open | `hResource`、`hKeyedMutex`、`hSyncObject` | 出参 | 三个都用：`hResource` 用于关这次打开，后两个在释放时销毁；三个都写进日志 |

结论：

- 能确定的错：Open 的运行时私有数据恒给 0 字节，没有按 Query 报的长度给。SDK 规定 Open 把运行时私有数据拷进这块缓冲。kmtsmoke 经 D3DKMT 直接建的资源没有运行时私有数据，因此它在开发板上能打开；D3D11 建的共享资源带运行时私有数据 `[推断]`。改为按 Query 报的长度给缓冲，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_import_shared_nt_handle`。
- 开发板实测：按 Query 报的长度给缓冲后，会话 0 的 `vkinterop` 打开成功，D3D 运行时私有数据是 104 字节。
- `oi` 改为全 0：SDK 里分配私有数据的落点只有总缓冲一块，开发板上验过的 kmtsmoke 也是 `oi` 全 0，见 `tools/kmtsmoke.c` 的 `RunShareChild`。打开后分配级私有数据从总缓冲取；内核让 `oi` 指进总缓冲时用它，指到总缓冲以外不读，见 `pan_wddm_kmod.c` 的 `wddm_shared_alloc_priv`。
- 键控互斥与同步对象：带 `SHARED_KEYEDMUTEX` 的资源打开后，内核另外回 `hKeyedMutex` 与 `hSyncObject` 两个本进程的句柄。两个句柄各有自己的销毁入口，由打开方在最后一次释放时逐个关掉；细节见下一节[键控互斥与同步对象句柄](#键控互斥与同步对象句柄)。WSI 建的交换链纹理不带键控互斥，两个句柄都是 0，不受影响。

#### 键控互斥与同步对象句柄

带 `SHARED_KEYEDMUTEX` 的资源打开后，`D3DKMTOpenResourceFromNtHandle` 另外回 `hKeyedMutex` 与 `hSyncObject`，两者都是本进程的句柄 `[SDK: d3dkmthk.h:1665-1685]`。两个句柄各有一个销毁入口。SDK 没有写关资源句柄会不会一并关掉它们，这里按"各关各的、关资源不代关"处理，释放时逐个关掉 `[推断]`。

| 时机 | 做什么 | 依据 |
|---|---|---|
| 最后一次释放 BO（正常路径） | 依次调 `D3DKMTDestroyKeyedMutex`（`hKeyedMutex`）、`D3DKMTDestroySynchronizationObject`（`hSyncObject`），再关资源句柄 | `pan_wddm_kmod.c` 的 `wddm_close_shared_sync`、`wddm_close_opened_resource` |
| 打开成功后核对失败 | 同一组三个句柄，顺序同上 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_import_shared_nt_handle` |
| 同一分配本进程重复打开 | 多余那次打开的三个句柄在导入后立即关掉 | `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_import_shared_nt_handle` |

- 句柄为 0 的不调对应的销毁入口，两个值相同时只关一次。不带键控互斥的资源两个都是 0，这一步对它什么都不做。开发板实测：`vkswap` 的交换链纹理是 `hKeyedMutex=0x0 hSyncObject=0x0`。
- 带键控互斥的开发板实测值：`hKeyedMutex=0x400014C0`、`hSyncObject=0x40001500`（会话 0 的 `vkinterop`，256×256 共享纹理）。
- 关失败只写一行原因（对象、句柄、资源句柄、返回码），不重试，句柄保持打开；同一个原因只写第一次，见 `pan_wddm_kmod.c` 的 `wddm_close_shared_sync`。
- 传输表里的入口：键控互斥新增 `destroy_keyed_mutex`，同步对象用已有的 `destroy_synchronization_object`，见 `pan_wddm_xport.h`。

每个进程第一次成功关掉时写一行，失败按原因各写第一次：

```
MESA: info: pan_wddm_kmod: closed the keyed mutex of the opened shared resource (hKeyedMutex=<句柄>, hResource=<句柄>)
MESA: info: pan_wddm_kmod: closed the sync object of the opened shared resource (hSyncObject=<句柄>, hResource=<句柄>)
MESA: error: D3DKMTDestroyKeyedMutex failed (nt=0x<NTSTATUS>, hKeyedMutex=<句柄>, hResource=<句柄>); the handle stays open
MESA: error: D3DKMTDestroySynchronizationObject failed (nt=0x<NTSTATUS>, hSyncObject=<句柄>, hResource=<句柄>); the handle stays open
```

开发板实测：`vkinterop` 退出时两行 info 各出现一次，没有失败行，说明两个句柄各被自己的入口接受。后两行的失败码形状取自开发板上的 `0xC000000D`，这两行本身未在开发板上出现。

某个入口回 `0xC0000008`（句柄无效）时，说明那个句柄已被别的调用带走，删掉这一次关闭即可。

#### Open 的日志

失败与成功各写一行，字段相同，见 `pan_wddm_kmod.c` 的 `wddm_log_nt_open`。同类第 1、10 次与 100 的倍数次写，其余只计数：

```
MESA: error: D3DKMTOpenResourceFromNtHandle failed (handle=<句柄>, nt=0x<NTSTATUS>, hDevice=0x<设备>; query out: NumAllocations=<n> PrivateRuntimeDataSize=<n> ResourcePrivateDriverDataSize=<n> TotalPrivateDriverDataSize=<n>; open in: NumAllocations=<n> PrivateRuntimeDataSize=<n>(buf|null) ResourcePrivateDriverDataSize=<n>(buf|null) TotalPrivateDriverDataBufferSize=<n>(buf|null) KeyedMutexPrivateRuntimeDataSize=<n>(buf|null) pOpenAllocationInfo2=buf; open out: hResource=0x<h> hAllocation=0x<h> hKeyedMutex=0x<h> hSyncObject=0x<h> TotalPrivateDriverDataBufferSize=<n> per-allocation PrivateDriverDataSize=<n>) (<次数> times)
MESA: info: OpenResourceFromNtHandle: imported <宽>x<高> pitch <行距> size <字节> format <DXGI 格式> (handle=..., 其余字段同上) (<次数> times)
```

| 字段 | 含义 |
|---|---|
| `query out:` 四项 | Query 的全部出参：分配个数，运行时、资源级、总缓冲三块私有数据的长度 |
| `open in:` 各项 | Open 调用前的入参长度；`(buf)` 表示给了指针，`(null)` 表示空指针 |
| `open out:` 各项 | Open 的出参：资源句柄、分配句柄、键控互斥句柄、同步对象句柄、总缓冲实际写入的长度、`oi` 回的分配私有数据长度 |
| `imported` 那一段 | 核对过的表面描述：宽、高、行距、DXGI 格式原值；`size` 是私有数据里的请求字节数 `RKG_ALLOC_PRIV2.Size`，不是 BO 的大小 |

开发板实测的成功行（会话 0 的 `vkinterop`）：

```
MESA: info: OpenResourceFromNtHandle: imported 256x256 pitch 1024 size 262144 format 87 (handle=0000000000000230, nt=0x00000000, hDevice=0x400010C0; query out: NumAllocations=1 PrivateRuntimeDataSize=104 ResourcePrivateDriverDataSize=56 TotalPrivateDriverDataSize=48; open in: ...
```

#### BO 的大小按页取整

- `RKG_ALLOC_PRIV2.Size` 是建侧的请求字节数，GPU 内核驱动按 4 KiB 向上取整建分配，见 `driver/rk3588gpu_wddm.h` 的 `RKG_ALLOC_PRIV2`。导入的 BO 因此按 4 KiB 取整，与分配实际的页数一致，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_import_shared_nt_handle`。
- 开发板实测：WSI 建的 1920×1061 交换链纹理请求 0x7C5600 字节，GPU 内核驱动建的分配是 0x7C6000。按请求字节数当 BO 大小时，Vulkan 按页取整的内存需求 8151040 装不下 8148480，导入被拒。现象与 Vulkan 侧的改法见[硬件呈现 › 交换链图像的导入被拒](../../../vulkan/wsi/hw-present/README.md#排障)。
- 调用方给的 `expected_size` 仍与请求字节数比，表面描述里的 `size` 也仍是请求字节数，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_import_shared_nt_handle`。

### 按全局共享句柄打开共享资源被拒

D3D10 与 D3D9Ex 的共享资源按全局共享句柄打开，入口是 `pan_wddm_kmod_bo_import_shared_global_handle`。流程、两路差别与日志格式见[设计 › 按全局共享句柄打开](design.md#按全局共享句柄打开)。判读按下表，行首的调用名与字段名就是日志里的原文：

| 日志片段 | 原因 | 查什么 |
|---|---|---|
| `... bad args (dev=..., global=0x00000000)` | 句柄为 0，或设备不是 WDDM 后端的设备 | 调用方给值之前核对句柄；设备是否由 `pan_wddm_kmod_dev_create*` 建立 |
| `D3DKMTQueryResourceInfo: global=0x... not supported by this transport (the callback transport has no global-handle entry)` | 传输表没有全局句柄的查询或打开项 | 这条只走 KMT 传输；回调传输由运行时打开共享资源 |
| `D3DKMTQueryResourceInfo failed (global=0x..., nt=0x...)` | 查询失败 | `0xC000000D`：句柄无效或不是全局共享句柄；`0xC0000022`：访问被拒；句柄可能已被创建方关掉 |
| `D3DKMTQueryResourceInfo: global=0x... NumAllocations=%u, only single-allocation resources import` | 资源有多块分配 | 只收单分配资源；对方的资源不是一张纹理 |
| `ResourcePrivateDriverDataSize=... expected 56..4096`、`TotalPrivateDriverDataSize=... expected 48..4096`、`PrivateRuntimeDataSize=... expected 0..65536` | 三段私有数据长度越界 | 对方不是本项目 D3D 用户态驱动建共享纹理时写下的布局 |
| `OpenResource2: global=0x... failed to allocate private data buffers` | 三块缓冲分配失败 | 进程内存不足；长度按 Query 报的值，异常大时先查上一行 |
| `D3DKMTOpenResource2 failed (global=0x..., nt=0x...)` | 打开失败 | 句柄已被关掉或类型不对；后面的 `query out` 与 `open in` 给出三段长度与三个指针是否给了 |
| `RKG_SURF_PRIV.Magic=... expected ...`、`Version=`、`size %ux%u, expected both non-zero`、`Pitch=`、`MipLevels=...ArraySize=...SampleCount=...`、`Modifier=... expected 0` | 资源级私有数据不合格 | 对方不是 D3D10/D3D9Ex 建的线性共享纹理；AFBC 等非线性在这一路拒收 |
| `RKG_ALLOC_PRIV2.Base.Magic=`、`Base.Version=`、`Size=0`、`pitch=... x height=... > RKG_ALLOC_PRIV2.Size=` | 分配级私有数据不合格 | 对方的分配不是本项目 D3D 用户态驱动建的共享分配 |
| `... hAllocation=0x... could not be imported` | 导入 BO 失败 | 分配句柄为空或分配的私有数据不完整，前一行给出原因 |

- 全局句柄不是进程句柄，任何路径都不 `CloseHandle`；调用方也不要在打开成功后关它。打开得到的资源句柄由 BO 的最后一次释放关掉，不销毁 D3D 侧的分配。
- 打开成功、上层随后拒绝时只放 BO：关一次这次打开的资源句柄，不按句柄表销毁分配，不访问 GPU 地址。
- 调用方把 D3D10、D3D9Ex 接口给出的 `HANDLE` 截成 32 位；截断前高 32 位不为 0 的由调用方拒绝并写原因，kmod 只收截好的 `uint32_t`。

### 同进程的 D3D11 设备映射进 Vulkan 的地址堆

- 现象：会话 1 的 `vkswap` 退回软件路径后，命令流池按显式地址映射失败：

  ```
  MESA: error: D3DKMTMapGpuVirtualAddress failed (nt=0xC0000001, handle=1073748672, va=0xFFF1C000)
  ```

- 0xFFF1C000 那一页是 WSI 建的 D3D11 设备的分配 #874。这个设备与 Vulkan 逻辑设备在同一进程，共用一张 GPU 地址空间。它的 11 块小分配按 BaseAddress 0 映射，VidMm 把它们放在 0xFFF00000～0xFFF1C000，正是 Vulkan 堆里没用的空洞。完整的经过见[硬件呈现 › 退回软件路径后，命令流池的映射遇到 WSI 的 D3D11 设备](../../../vulkan/wsi/hw-present/README.md#排障)。
- 根因：Vulkan 自管 [1 GiB, 4 GiB) 里的地址，VidMm 不知道。若驱动只传显式地址、VidMm 只在 [0x10000, 1 GiB) 里自动选址，两者互不侵入；开发板实测 VidMm 选进了 0xFFF00000，这个前提不成立。
- 修法：把自管的区间向 VidMm 预留。VidMm 自动选址时跳过预留区，Vulkan 按显式地址映射时落在预留区里。

| 时机 | 做什么 | 依据 |
|---|---|---|
| 建 VM（不带 `AUTO_VA`、传输有预留入口） | 找同进程、同一记账键的地址池，没有就建一份。记账键：设备的 LUID 非 0 时用 LUID，LUID 为 0（回调传输的运行时设备）时用运行时适配器句柄。池正常时给本 VM 一个 4 GiB 对齐、位于 4 GiB 以上的整窗：销毁后放回的窗优先复用；新窗从 [4 GiB, 8 GiB) 起逐个试，取第一个 VidMm 接受的窗，本池已持有的窗不试。某一窗回 `0xC0000001`（区间不空闲：同进程里别的驱动或别的池已经预留了它）就试下一窗，第一次出现时写一行 `info`，写出被占的窗、状态码与实际得到的窗。整窗用 `D3DKMTReserveGpuVirtualAddress` 预留（`hAdapter`、`BaseAddress` 为窗起点、NO_ACCESS），本 VM 的堆是 [窗起点 + 32 MiB, 窗起点 + 4 GiB)。窗口表记实际得到的起点。成功写一行 `info` | `pan_wddm_kmod.c` 的 `wddm_vm_share_join`、`wddm_va_share_key`、`wddm_va_share_take_window`、`wddm_va_share_probe_window`；选址规则见 [设计 › GPU 地址预留](design.md#UMC-KMOD-DEV-RESV%20GPU%20地址预留) |
| 整窗定大小 | 每窗 4 GiB，下界 32 MiB 不用，单个设备的堆约 4288 MiB（4 GiB - 32 MiB）。第二个设备同样是一整窗，不再从余量里切。堆整段落在一个 4 GiB 窗口里，v10 的 WLS 区间不跨 4 GiB 边界因此自然满足，编译器一侧不用改 | `pan_wddm_kmod.c` 的 `PAN_WDDM_VA_WINDOW_*`；开发板实测由头：`llama-completion` 的用量 |
| 窗口个数与分尽 | 同一个地址池最多同时持有 64 个窗。64 只是窗口表的长度；每个窗的起点由选址在 [4 GiB, 512 GiB) 的 127 个 4 GiB 对齐位置里定，别的驱动或别的池占住的位置被跳过，窗口表的第 N 项因此不一定是第 N 窗。整窗必须全部落在 GPU 地址的前 512 GiB 里：GPU 内核驱动为每个进程预留的 [2 MiB, 258 MiB) 与它们同在 GPU 页表根表的第 0 项之下，前 512 GiB 里没有用户映射时 VidMm 把这一项写成无效，预留区不可达，本进程的作业不能调度（见 [GPU 页表与分页操作的设计](../../../kmd/memory/page-tables/design.md)的"静默释放与 KMD level-1 接回"一节）。这条约束最多容许 127 个窗；源码用一条 `static_assert` 核对选址范围的上界不越过 512 GiB。按需开窗：设备真正建 VM 时才预留，用多少占多少，不在进程首次一次性预留若干窗（预留不占页表但占地址）。第 65 个逻辑设备建 VM 失败，写一行原因。设备创建失败比"照建但地址必撞"诚实 | `pan_wddm_kmod.c` 的 `wddm_va_share_take_window` 的失败分支 |
| 数据窗（按需扩窗） | 首窗之外，PanVK 给应用数据（`vkAllocateMemory` 与 D3D12 应用堆）另开数据窗：`pan_kmod_vm_add_va_window` 从 4 GiB 起逐个 4 GiB 对齐地给 `BaseAddress` 预留，本池已持有的窗不试，取第一个 VidMm 接受的窗。数据窗是整 4 GiB（没有底部 32 MiB），记进本 VM 的 `data_windows`（单 VM 最多 16 个，PanVK 只用 4 个），与首窗共用窗口表的 64 个槽；表满回 `EXHAUSTED`。VM 销毁时数据窗立即 `Free` 还给 VidMm，不放回池里复用 | `pan_wddm_vm.c` 的 `pan_wddm_vm_add_va_window`、`wddm_va_share_take_data_window` |
| 数据窗（按地址开窗） | D3D12 回放按 GPU 地址重建对象时，建设备那一步按运行时交下的预留范围所在的窗开数据窗：`pan_kmod_vm_add_va_window_at(vm, 窗起点)`。前提与按需扩窗相同（有预留入口、整窗模式、本 VM 的数据窗数组未满）；窗起点必须 4 GiB 对齐且整窗落在 [4 GiB, 512 GiB) 里，否则回 `FAILED`；本池已持有这一窗回 `BUSY`，不向 VidMm 发起预留；没有空槽且 64 窗用满回 `EXHAUSTED`，同样不发起预留；按这个 `BaseAddress` 预留一次，`0xC0000001`（别的池或别的驱动占着）回 `BUSY`，回调缺失回 `UNSUPPORTED`，设备已移除与其余失败回 `FAILED`，回来的地址不等于请求值时放掉再回 `BUSY`。成功后照按需扩窗登记（先复用空槽），写一行 `info`；销毁路径相同 | `pan_wddm_vm.c` 的 `pan_wddm_vm_add_va_window_at`、`wddm_va_share_take_data_window_at`；用法见 [GPU 地址的设计](../../../d3d12/memory/gpu-va/design.md)的"回放：首窗外按地址开数据窗" |
| 4 GiB 以上的预留失败 | 127 窗都回 `0xC0000001`，或某一窗回了别的失败码（设备已移除除外；回调传输上折算表外的 `HRESULT` 按原值交回，也属于别的失败码，不试下一窗）。写一行原因（试过的窗数、第一个被占的窗与状态码、最后一次的区间、`nt` 与返回的地址），本进程本适配器此后不再试 4 GiB 以上的预留，退回退路的 [1 GiB, 4 GiB) 整段预留与切分。退路每个进程每个适配器只采用一次 | `pan_wddm_kmod.c` 的 `wddm_va_share_take_window` 的失败分支、`wddm_va_fallback_*` |
| 退路里的切分 | 第一个 VM 按定值 2.5 GiB 分，之后的 VM 取当前未分量的一半，一半小于 32 MiB 时整段给出去；VM 销毁时子区间放回（相邻合并，与未分量相接时并回余量）。 | `pan_wddm_kmod.c` 的 `wddm_va_share_grant_alloc`、`wddm_va_share_grant_return`；32 MiB = PanVK 的 `PANVK_VA_RESERVE_BOTTOM`，见 `panvk_vX_device.c` |
| 第一次显式映射 | 在锁里映射。成功则预留状态改为"已验证"。失败时只有这份池没有别的 VM 在用（引用计数为 1）才放掉整池（4 GiB 以上的窗全部 `Free`）、写一行原因、按原参数重试一次，并把本进程本适配器记为已退回 [1 GiB, 4 GiB)；别的 VM 在用就保住预留，失败仍然上报。失败码是设备移除、`STATUS_NO_MEMORY`（`0xC0000017`）或 `STATUS_GRAPHICS_NO_VIDEO_MEMORY`（`0xC01E0100`）时同样保住预留，状态仍为待验证，下一次显式映射再验证，失败仍然上报：这几种失败不说明预留里不能映射，内存不足是暂时的，放掉整窗之后本进程此后新建的逻辑设备一直用退路，内存不足消失之后也回不去。内存不足的原因行每个进程只写第一次。验证只做池里的第一次映射：之后的窗同属 4 GiB 以上的地址类，不再逐个验证，它们的映射失败仍然上报 | `pan_wddm_kmod.c` 的 `wddm_vm_map` |
| 之后的映射 | 仍然按显式地址映射，不加锁 | `pan_wddm_kmod.c` 的 `wddm_vm_map` |
| UNMAP（区间在本 VM 的整窗里） | `D3DKMTMapGpuVirtualAddress`：`BaseAddress` 为映射起点、`hAllocation` 为 0、`Protection.NoAccess`。这一段放回无效态，仍属预留。第一次成功写一行 `info`，失败写出地址、页数、预留区间与 `nt` | `pan_wddm_kmod.c` 的 `wddm_vm_resv_unmap` |
| UNMAP（没有预留，或预留已放掉） | `D3DKMTFreeGpuVirtualAddress`，按映射起点整块放掉 | `pan_wddm_kmod.c` 的 `wddm_vm_bind` 的 UNMAP 分支 |
| 销毁 VM（不是最后一个） | 引用计数减一。整窗放回池里（保留向 VidMm 的预留，下一个设备直接复用）；退路的子区间放回，预留不放 | `pan_wddm_kmod.c` 的 `wddm_vm_destroy` |
| 销毁 VM（最后一个） | 先拆分页队列，再逐个整窗、再按退路预留起点 `Free`。里面未解除的映射一起放掉。同进程下一个逻辑设备因此能再预留 | `pan_wddm_kmod.c` 的 `wddm_vm_destroy` |

- 为什么保留"第一次映射失败就放掉预留"：往大预留里映射一段，开发板实测正常。这条退路留给不接受这种映射的 VidMm 版本。放掉的前提是这份预留没有别的 VM 在用：共用之后引用计数大于 1 时保住预留，映射失败仍然上报；失败码是设备移除或内存不足时也保住预留。`STATUS_INSUFFICIENT_RESOURCES`（`0xC000009A`）没有视为内存不足：它在大预留里映射时是否另有含义，没有查到参考。
- 为什么预留区里的 UNMAP 不能用 `Free`：VidMm 按块释放，预留里的映射不成块，`Free` 回 `0xC000000D`。释放规则与开发板实验见下一节[退出时释放显存被拒（预留区里的映射不能 Free）](#退出时释放显存被拒：预留区里的映射不能%20Free)。
- 同进程第二个及以后的 Vulkan 逻辑设备：并进同一份地址池，取下一个空窗（第二个设备是 [8 GiB, 12 GiB)）；销毁后放回的窗优先复用。两个设备的堆从此不重叠。撞车的原因：CTS 的 Win32 平台层启动时建 OpenGL 上下文，zink 先建一个 PanVK 设备占住预留；测试自己的设备预留失败，两个设备按显式地址映射到同一段互相覆盖，释放回 `0xC000000D` 后断言中止。开发板实测：冒烟 6 条里 4 条 Crash；设 `GALLIUM_DRIVER=softpipe` 让 OpenGL 采用软件实现后 6 条全 Pass。
- 请求区间不再作为池的键：同一进程同一适配器上的 VM 一律用同一个池的窗。PanVK 在退路前后的请求区间不同（正常是 4 GiB 以上的窗，退路生效后是 [1 GiB, 4 GiB)），按区间分池会建出两份互相重叠的地址空间。
- 整窗把单个设备的堆定为约 4288 MiB。开发板实测：`llama-completion`（上下文 1024）在 2.5 GiB 的堆上会耗尽：已用 0x9AD570C0 后线程栈池还要 0x980000（2 MiB 对齐），剩余总量够（0x9B6D70C0 < 0xA0000000），但最大空洞只剩 0x400000。4288 MiB 的堆覆盖这条用量与 `llama-bench`、Ollama 两组用量（约 1.43 GiB）。代价：每个设备各占一个 4 GiB 窗，同一进程同一适配器最多 64 个设备（第 65 个建 VM 失败并写原因）；开发板实测：Vulkan 一致性测试的多线程建设备用例在一个进程里同时有 9 个逻辑设备。为什么现在可以用 4 GiB 以上的地址：v10 描述符的地址字段都放得下 48 位，GPU 内核驱动报 48 位 VA，且每个设备的堆整段落在一个 4 GiB 窗口里。这样两条硬件限制都满足：WLS 区间不跨 4 GiB 边界；混合着色器的入口地址只存低 32 位，高 32 位取片元着色器的地址。
- 整窗带来的限制：驱动不能把 GPU 地址存成 32 位，也不能只对地址的低 32 位做运算。上游 PanVK 的堆在 4 GiB 以下，高 32 位恒为 0，这类写法在 Linux 上不出错，堆移到 4 GiB 以上后才出错。PanVK 的命令流代码里有两处，已改为 64 位：片元子队列调用"翻转 FBD 里 provoking vertex 位"函数的地址存进了 `uint32_t`；描述符环形缓冲的指针只加低 32 位，见 `panvk_vX_cmd_draw.c` 的 `issue_fragment_jobs`、`cs_render_desc_ringbuf_move_ptr`。第一处让 Blender 第 11 秒设备丢失：函数表映射在 0x1ffff4000，片元命令流 CALL 到截断后的 0xffff4000，取指页错误。kmod 的 Windows 后端没有这类写法：映射、解除映射、提交的流地址与 tiler heap 的地址都是 64 位，见 `pan_wddm_kmod.h` 与 `pan_wddm_kmod_submit.c`。开发板实测：4 GiB 以上的预留与映射正常，退路没有触发。命令流的写法规则与查过的范围见 [显存与地址映射的设计](../../../vulkan/device-memory/memory/design.md) 的"驱动堆的区间"。
- D3D10/11 用户态驱动的 VM 带 `AUTO_VA`，普通 BO 因此不整段预留，见 `pan_device.c` 的 `panfrost_open_device`。平铺资源的身份分配是例外：它按资源向 VidMm 预留一段（`pan_wddm_kmod_bo_alloc_gpu_va`，`BaseAddress` 0 由 VidMm 选址），段随身份分配释放而整段放掉。KMT 传输按 `hAdapter` 预留；两路都在 `pan_wddm_kmod.c` 的 `wddm_reserve_va` 收口。D3D12 的内部逻辑设备按显式地址建 VM：D3D12 传输的表项与回调传输自己的表项指向同一个实现，经运行时的 `pfnReserveGpuVirtualAddressCb` 预留。结构里的 `hAdapter` 填 0，运行时会换成内核的 `D3DKMT_HANDLE`（[网页: pfnReserveGpuVirtualAddressCb](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_reservegpuvirtualaddresscb)）；第一次调用时把取值写进日志。
- 运行时没有给 `pfnReserveGpuVirtualAddressCb` 时，回调传输写一行原因（请求的起点与长度、设备与适配器句柄），回 `PAN_WDDM_NT_ENTRY_ABSENT`，见 `pan_wddm_xport_d3dddi.c` 的 `rt_reserve_gpu_virtual_address`。建 VM 按"传输没有预留入口"处理：不预留、不进 [1 GiB, 4 GiB) 的退路、建 VM 仍然成功；平铺资源的身份分配无法获得地址段，按失败拒绝并写原因（`pan_wddm_kmod_bo_alloc_gpu_va`）。
- 地址池与退路记录的键：设备的 LUID 非 0 时用 LUID（Vulkan 的 KMT 传输）；LUID 为 0 时用运行时适配器句柄（回调传输的运行时设备没有 LUID），见 `pan_wddm_xport.h` 的 `va_share_key`。限制：两个运行时适配器句柄相同时只有一份池；传输没设这一项、LUID 也为 0 时，同键的设备共用一份池。

日志如下。NoAccess 解除失败那一行按第 1、10 次与 100 的倍数次写；"窗被占、改取更高一窗"一行按本进程第 1 次与 64 的倍数次写，行尾是累计次数；两种退回行（试过的窗都被占、某一窗回了别的失败码）各在退回时写一次；整窗预留、复用与退路各行每个 VM 最多写一次；第一次显式映射因内存不足失败的一行（`warning`）每个进程只写第一次；两种分尽行（整窗分尽、退路整段分完）每个地址池只写第一次，之后建 VM 照样失败、不再写；放回整窗或子区间不写日志。

```
MESA: info: pan_wddm_xport_d3dddi: D3DDDI_RESERVEGPUVIRTUALADDRESS.hAdapter=0 (the runtime replaces it with the kernel D3DKMT_HANDLE; first reservation [0x<起点>, +0x<字节>), device <句柄>)
MESA: error: pan_wddm_xport_d3dddi: D3DDDI_DEVICECALLBACKS.pfnReserveGpuVirtualAddressCb is NULL; the transport has no GPU VA reservation entry (requested [0x<起点>, +0x<字节>), device <句柄>, adapter <句柄>); a VM goes on without a reservation, a GPU-address-only allocation is refused
MESA: info: pan_wddm_kmod: reserved GPU VA window [0x100000000, 0x200000000) for logical device 1; its VA heap is [0x102000000, 0x200000000)
MESA: info: pan_wddm_kmod: reserved GPU VA window [0x200000000, 0x300000000) for logical device 2; its VA heap is [0x202000000, 0x300000000)
MESA: info: pan_wddm_kmod: reused the GPU VA window [0x200000000, 0x300000000) for logical device 3; its VA heap is [0x202000000, 0x300000000)
MESA: info: pan_wddm_kmod: GPU VA window [0x100000000, 0x200000000) is not free in this process (nt=0xC0000001), another driver or VA pool holds it; reserved [0x200000000, 0x300000000) instead after <个数> busy window(s) (<次数> such event(s) in this process)
MESA: error: pan_wddm_kmod: D3DKMTReserveGpuVirtualAddress above 4 GiB failed: <个数> of <个数> window(s) tried were not free (first [0x<起点>, 0x<终点>) nt=0xC0000001), the last tried [0x<起点>, 0x<终点>) returned nt=0x<NTSTATUS> va=0x<地址>; this process falls back to the [0x40000000, 0x100000000) reservation and stops trying windows above 4 GiB
MESA: error: pan_wddm_kmod: D3DKMTReserveGpuVirtualAddress [0x<起点>, 0x<终点>) above 4 GiB failed (nt=0x<NTSTATUS>, returned va=0x<地址>); this process falls back to the [0x40000000, 0x100000000) reservation and stops trying windows above 4 GiB
MESA: error: pan_wddm_kmod: D3DKMTReserveGpuVirtualAddress [0x<起点>, 0x<终点>) failed on a removed device (nt=0xC00002B6); the VM is not created and the reservation scheme of this process stays unchanged
MESA: info: pan_wddm_kmod: reserved GPU VA data window #<k> [0x<起点>, 0x<终点>) at the requested address for VM (replay at a given GPU address); its first-window heap stays [0x<起点>, 0x<终点>)
MESA: info: pan_wddm_kmod: reserved GPU VA [0x40000000, 0x100000000) for the driver-managed VA heap; automatic placements of other devices in this process stay outside it (logical device 1 gets [0x40000000, 0xE0000000))
MESA: info: pan_wddm_kmod: logical device 2 reuses the GPU VA reservation [0x40000000, 0x100000000) already held by this process; its VA heap is [0xE0000000, 0xF0000000)
MESA: error: pan_wddm_kmod: all 64 GPU VA windows of this process are in use; no window left for another logical device (each window is 4 GiB, the first starts at 0x100000000)
MESA: error: pan_wddm_kmod: D3DKMTReserveGpuVirtualAddress [0x40000000, 0x100000000) failed (nt=0x<NTSTATUS>, returned va=0x<地址>); explicit-VA maps go on without a reservation and may collide with automatic placements of other devices in this process
MESA: error: pan_wddm_kmod: the GPU VA reservation [0x40000000, 0x100000000) of this process has no free range left for another logical device (<个数> logical devices hold all of it); the VM is not created, and later VM creations on this reservation fail the same way without another line
MESA: error: pan_wddm_kmod: the first D3DKMTMapGpuVirtualAddress inside the GPU VA window [0x100000000, 0x200000000) above 4 GiB failed (nt=0x<NTSTATUS>, va=0x<地址>, pages=<页数>); released the windows (nt=0x<NTSTATUS>) and retried without a reservation; this process falls back to the [0x40000000, 0x100000000) reservation
MESA: warning: pan_wddm_kmod: the first D3DKMTMapGpuVirtualAddress inside the reserved GPU VA failed with out of memory (nt=0x<C0000017 或 C01E0100>, va=0x<地址>, pages=<页数>); the reservation is kept and the next explicit map checks it again; the same reason is only counted after this
MESA: info: pan_wddm_kmod: unmaps inside the reserved GPU VA [0x102000000, 0x200000000) go back to no-access with D3DKMTMapGpuVirtualAddress (first: va=0x<地址>, pages=<页数>, nt=0x<NTSTATUS>, paging fence <值>); the ranges stay reserved
MESA: error: pan_wddm_kmod: unmapping GPU VA [0x<地址>, +0x<字节>) inside the reserved range [0x102000000, 0x200000000) failed: D3DKMTMapGpuVirtualAddress with Protection.NoAccess returned nt=0x<NTSTATUS> (<次数> times)
MESA: info: pan_wddm_kmod: the last logical device using the GPU VA window [0x100000000, 0x200000000) of this process was destroyed; releasing it
MESA: info: pan_wddm_kmod: released the GPU VA window [0x100000000, 0x200000000) together with any mappings still inside it
MESA: error: pan_wddm_kmod: releasing the GPU VA window [0x100000000, 0x200000000) failed (nt=0x<NTSTATUS>)
MESA: info: pan_wddm_kmod: the last logical device using the GPU VA reservation [0x40000000, 0x100000000) of this process was destroyed; releasing it
MESA: info: pan_wddm_kmod: released the GPU VA reservation [0x40000000, 0x100000000) together with any mappings still inside it
MESA: error: pan_wddm_kmod: releasing the GPU VA reservation [0x40000000, 0x100000000) failed (nt=0x<NTSTATUS>)
MESA: error: D3DKMTFreeGpuVirtualAddress failed (nt=0x<NTSTATUS>, va=0x<地址>, size=0x<字节>; VidMm frees whole blocks by their start address only)
```

整窗预留、整窗复用、退路与窗口分尽三行是电脑单测打出的原文，未取得开发板上的原文；退路的整段预留、复用与最后销毁几行沿用整窗的格式，第一行的开发板原文出现在 `vkinterop` 与 `vkswap` 的标准错误里。最后一行只在点对点的映射没有预留时出现。

### 退出时释放显存被拒：预留区里的映射不能 Free

- 现象：VM 建立时的预留成功，硬件呈现与互操作都正常。`vkinterop`（会话 0）五项测试全部通过后释放显存失败，随后断言中止：

  ```
  MESA: error: D3DKMTFreeGpuVirtualAddress failed (nt=0xC000000D, va=0xfff60000)
  Assertion failed: !ret, file ../../src/panfrost/vulkan/panvk_device_memory.c, line 544
  ```

- `vkswap`（会话 1）在拆除阶段同样失败，地址是命令流池的 0xFFFD0000：

  ```
  MESA: error: D3DKMTFreeGpuVirtualAddress failed (nt=0xC000000D, va=0xfffd0000)
  Assertion failed: !ret, file ../../src/panfrost/vulkan/panvk_priv_bo.c, line 223
  ```

- 两次失败都是进程里第一次解除预留区里的映射。失败那次没有改页表，内核日志里随后的页表清理来自断言后的进程拆除。
- 根因：VidMm 的 `Free` 只接受整块。预留里的映射不成块，按映射自己的地址 `Free` 回 `0xC000000D`。

#### VidMm 怎么释放 GPU 地址

微软文档只写了 `Free` 释放"此前预留或映射的区间"，没写预留区里的映射怎么释放。文档写了两条相关的约束：`Map` 的 `BaseAddress` 落在预留或已有映射里时也接受；`Map` 带 `Protection.NoAccess`、`hAllocation` 为 0 时，把这一段放回无效态 `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/d3dumddi/ns-d3dumddi-d3dddi_mapgpuvirtualaddress]`、`[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-d3dddi_gpuvirtualaddress_protection_type]`。预留的 `BaseAddress` 要 64 KiB 对齐，区间不空闲时预留失败 `[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-d3dddi_reservegpuvirtualaddress]`。

下表是开发板实测的规则。实验在开发板的会话 0 运行，每个场景一个进程，地址取开发板上 Vulkan 用过的值。"探测"一步按 `BaseAddress` 预留 64 KiB：成功说明区间空闲，失败（`0xC0000001`）说明区间属于某个预留或映射。

| 规则 | 实测 | 依据 |
|---|---|---|
| 地址空间由块组成：一块预留，或一块不在预留里的独立映射 | 映射落在预留里时不成块，只是预留里的一段 | 由下面各行推出 |
| `Free` 的 `BaseAddress` 必须是某块的起点 | 预留里的映射按自己的地址 `Free`，整段或只第一页都回 `0xC000000D`；预留中间一段回 `0xC000000D`；独立映射的第二页回 `0xC000000D` | 开发板实测 |
| `Free` 整块放掉，不核对 `Size` | 按预留起点、`Size` 64 KiB `Free`，整段 3 GiB 预留连同里面的映射一起放掉；`Size` 比预留大也整段放掉；独立的 16 页映射按起点、`Size` 1 页 `Free`，16 页全放掉 | 开发板实测 |
| 预留与映射一样大时，`Free` 放掉两者 | 预留 64 KiB、映射 16 页、按起点 `Free` 成功，之后区间空闲 | 开发板实测 |
| 预留里的映射按 NoAccess 解除 | `Map` 带 `Protection.NoAccess`、`hAllocation` 0 回 0，分页 fence 为 0；探测仍失败，说明这一段仍属预留；之后再映射成功 | 开发板实测 |
| 解除后 VidMm 自动选址不选进来 | `BaseAddress` 0、`MinimumAddress`/`MaximumAddress` 限定在这一段或整个预留，回 `0xC0000001`；不预留时同样的窗口落在 0xFFF60000 | 开发板实测 |
| NoAccess 可以只解除映射的一部分 | 16 页映射分两次各解除 8 页，都回 0 | 开发板实测 |
| NoAccess 在内核里是把页表项写成无效 | 叶表里还有别的映射时，内核收到这几项写成无效；叶表空了时 VidMm 直接放掉这张叶表 | 开发板实测 |
| 预留里已有映射的地方可以再映射 | 不解除、直接把另一个分配映射到同一段，回 `0x103`（STATUS_PENDING，等分页 fence） | 开发板实测 |
| 销毁分配时，它在预留里的映射回到预留 | 映射还在时销毁分配成功；探测仍失败；之后再映射成功 | 开发板实测 |
| 整段 `Free` 放掉预留里未解除的映射 | 预留里有两段映射时按预留起点 `Free` 成功；之后两处探测都空闲，按映射地址再 `Free` 回 `0xC000000D` | 开发板实测 |
| 分页队列拆掉后整段 `Free` 照样成功 | 先拆分页队列，再按预留起点 `Free`，回 0，区间空闲 | 开发板实测 |
| 预留的起点要 64 KiB 对齐 | 起点 4 KiB 对齐回 `0xC000000D`；起点 64 KiB 对齐时 `Size` 4 KiB 也接受 | 开发板实测 |

由此得出三条做法：

- 预留区里的 UNMAP 用 NoAccess 重新映射。"`Free` 之后按原地址重新预留"在两处都不成立：`Free` 回 `0xC000000D`；Vulkan 的映射按 4 KiB 对齐，重新预留的起点不满足 64 KiB 对齐。
- 不能按预留起点 `Free` 一段映射。映射正好从 0x40000000 开始时，这样做会把整段预留连同所有映射一起放掉。
- 销毁 VM 时按预留起点 `Free` 一次即可，不必逐个解除里面的映射。

`Protection.Zero` 不用：本项目的 GPU 内核驱动不支持零页，把这类页表项写成无效并报一行 `E pg update: ... unsupported/out of range, written as invalid`。

上面的实验程序是一次性的，不在仓库里。

#### 退出时的 FATAL_FAULT 一行与本问题无关

两个程序退出时内核日志都有一行 `W sched: group 4101 on faulting VM 5: FATAL_FAULT (faulted fence 0, none in flight)`。它紧跟在 `W pg ... unlink ... no user mapping left in the first 512 GiB` 之后：进程拆除时 VidMm 放掉最后一个用户映射所在的上级页表，GPU 内核驱动的内核对象预留随之断开，这时上下文未销毁，组被标成出错。没有预留时也有这一行。它与 `Free` 被拒无关，本修复不处理；正常退出时可能仍会出现 `[推断]`。

### 每销毁一个解码器 9 次视频解映射失败，32 位地址不释放

- 现象：经 D3D11 视频接口每销毁一个解码器，进程的标准错误里有 9 行解映射失败，每行后面跟一次 BO 回缓存。开发板实测（一个进程 27 行，按 9 行一个解码器折合 3 个；另一个进程 99 行，折合 11 个）：

  ```
  MESA: error: pan_wddm_xport_d3dddi: HRESULT 0x80004005 not mapped, reported as STATUS_UNSUCCESSFUL
  MESA: info: panfrost: BO cache put, size=28672 flags=0x8 (put 2)
  MESA: error: pan_wddm_xport_d3dddi: HRESULT 0x80004005 not mapped, reported as STATUS_UNSUCCESSFUL
  MESA: info: panfrost: BO cache put, size=2097152 flags=0x8 (put 3)
  ```

- 9 行对应一个解码器的 9 块缓冲：行缓冲 1 块，4 个作业槽各有码流块与私有表。`0x80004005 not mapped` 是回调传输把运行时回的 `E_FAIL` 折成 `STATUS_UNSUCCESSFUL` 时写的，见 `pan_wddm_xport_d3dddi.c` 的 `rt_hr_to_nt`。现在 `E_FAIL` 已列进折算表，照样折成 `STATUS_UNSUCCESSFUL`，不再写这一行；调用方的失败行里仍是 `nt=0xC0000001`。
- 原因：视频 32 位地址的解映射按 `Protection.NoAccess`、`hAllocation` 0 对映射地址重新映射，返回值没有检查。视频映射是 `BaseAddress` 0、由 VidMm 在 `[0x100000, 0xFFE00000)` 里自选起点的独立块，不在预留区里；`NoAccess` 重新映射只在预留区里被接受（见上一节的规则表），对独立块每次都失败 `[推断]`：依据是失败的行数、次序与上一节的规则，没有单独做对照实验。
- 后果：地址没有释放。视频缓冲是 panfrost 的 BO，销毁解码器后回到 BO 缓存，分配不销毁，地址也就不会随分配销毁被系统收回。每建立并销毁一个 1080p 解码器，32 位窗口少约 12 MiB（4 × (3,211,264 + 28,672) 字节，加行缓冲与用过的 colmv 块）；BO 从缓存取出再用于视频时又映射一个新地址。解码表面销毁时走同一个解映射入口。
- 修法：解映射改为 `FreeGpuVirtualAddress` 按映射起点整块释放，与 `wddm_vm_bind` 对不在预留区里的映射的做法相同；只释放登记过的映射，失败与拒绝各写一行原因。见[设计 › 解映射](design.md#解映射)与 `pan_wddm_kmod_video.c` 的 `pan_wddm_kmod_video_unmap`。
- 同时改了三处，都是地址真正释放之后才会暴露的问题：
  - 映射成功、之后的步骤失败时，映射入口释放刚得到的地址。
  - 每个在途作业有自己的栅栏值：不按已完成值加一，前一个作业没完成就提交下一个时两个作业不会同值，销毁解码器前的等待覆盖到最后一个作业。见 `VideoDecoderState.h` 的 `VideoSubmitFenceBase`。
  - 解码表面解映射前等视频上下文上已提交的最后一个作业，不只等最后一次写它的作业：它可能还是后面某个作业的参考帧。见 `VideoDecoder.cpp` 的 `VideoDecoderSurfaceUnmap`。
### Godot 一轮 1222 次让出跳过按错误级别打印

- 现象：Godot 4.7.2（Forward+）运行一轮，BO 缓存的逐缓冲让出行按 `MESA: error:` 前缀打印。让出跳过一行 `MESA: error: pan_wddm_kmod: bo=... size=4096 not offered, PAN_WDDM_OFFER_MIN_BYTES=1048576 (skipped N)` 缺省每种只写前 8 条，一轮回 `offer_skipped=1222`；让出成功与收回成功两行也是 `MESA: error:` 前缀。开发板实测。
- 原因：这三种是 BO 缓存的正常往返——放入时比让出阈值、取出时收回且内容完好——却按错误级别写，见 `pan_wddm_kmod.c` 的 `wddm_bo_log_normal` 与 `pan_wddm_kmod_bo_offer`。
- 修法：三行进详细档（`wddm_bo_log_normal`）。缺省一行不写；打开 `RK_UMD_VERBOSE=1`（D3D 用户态驱动的详细开关）或 `MESA_LOG_LEVEL=debug`（mesa 的日志级别开关）才写。`MESA_LOG_LEVEL=debug` 时按 `MESA: debug:` 前缀写；只开 `RK_UMD_VERBOSE=1` 时按 `MESA: info:` 前缀写，因为 mesa 在非调试构建把日志级别缺省收到 info，调试级到不了 logger，见 `util/log.h` 的 `mesa_log_level` 与 `util/log.c` 的 `mesa_log`。两个开关都只在第一次调用时读一次，重启进程才生效，见 `pan_wddm_kmod.c` 的 `wddm_bo_log_normal`。
- 逐次限频（每种前 8 条）与六项计数器不变。设备销毁时的汇总一行保持 info 级；逐缓冲三行静默后，它是缺省口径下唯一的让出伴行日志，`offer_skipped=1222` 这类一轮回路数从它读，见 `pan_wddm_kmod.c` 的 `wddm_offer_stats_log_total`。
- 收回回 `DISCARDED` / `NOT_COMMITTED`（内容被丢弃）与收回失败两行不是正常往返，仍按错误级写，见 `pan_wddm_kmod.c` 的 `pan_wddm_kmod_bo_reclaim`。
- 开发板实测：Godot Forward+ 运行一轮，`not offered` 0 行、`MESA: error` 0 行。
- 让出与收回的完整口径（阈值、计数器、失败原因行）见[显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md)。

## 测试

本模块的电脑单测与开发板判据见[测试](testing.md)。下面的单测都注册在 `src/panfrost/lib/kmod/meson.build`，suite `panfrost`，只在 x64 主机运行，运行时链接真实现（`libpankmod_lib`），传输层换假表：

- `pan_wddm_kmod_bo_import`：WDDM 分配句柄的导入、去重与释放归属。
- `pan_wddm_kmod_share_open`：按 NT 句柄打开共享资源，两级私有数据按开发板原文输入。
- `pan_wddm_kmod_share_global`：按全局共享句柄打开共享资源；开发板实测的 D3D11 与 D3D9Ex 两份查询结果、三段长度与运行时私有数据原文原样输入，覆盖句柄为 0、传输表缺项、Query 与 Open 失败、逐项拒绝，以及释放只关这次打开的资源句柄。
- `pan_wddm_kmod_va_resv`：GPU 地址预留；假 VidMm 重放开发板上的映射序列与释放实验，覆盖进程级共用的 4 GiB 整窗分配、退路里的 [1 GiB, 4 GiB) 子区间切分与窗口复用。也覆盖平铺资源的身份分配：按资源预留、回调为空与 VidMm 拒绝预留时的拒绝、销毁时先销毁分配再整段 Free、两段的地址不重叠，以及这种分配不能 CPU 映射。
- `pan_wddm_kmod_update_va`：页表更新；回调路与 KMT 路的形状、回调为空与回错时的立即映射退路、128 项分块、按段组、重复块映射与栅栏次序。口径见[平铺资源的 GPU 地址更新](../../../d3d11/optional/tile-gpuva/testing.md)。

VM 时间线与分页 fence 的单测（`pan_wddm_kmod_vm_sync`、`pan_wddm_kmod_paging`）见[同步](../sync/README.md)。本模块没有单独的开发板测试程序：让出与收回的开发板探针与判读见[显存让出与收回](../../../d3d-umd/resources/offer-reclaim/README.md)，分配日志的事件序列见 [ETW 事件与诊断报告](../../../kmd/diagnostics/etw/README.md)。

## 依赖

- 依赖系统显示内核的 D3DKMT 入口，或 D3D 运行时给的回调表。
- 依赖 GPU 内核驱动的 Escape、分页与同步对象，见 [GPU 内核驱动](../../../kmd/README.md)。
- 依赖共享契约头 `driver/rk3588gpu_wddm.h` 与 `driver/rk3588gpu_uapi.h`；Escape 码与结构归[用户态接口](../../../kmd/uapi/README.md)。
- 被 Vulkan 驱动依赖：设备枚举与逻辑设备创建。
- 被 D3D 用户态驱动依赖：建屏时经回调传输建同一个后端。
- 被 gallium 的 panfrost 依赖：BO、VM 与 CPU 映射。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 七个微模块的工作原理、对象与归属、加锁规则、设计选择 |
| [reference.md](reference.md) | 后端接口逐项、新增的对外函数、返回码、日志行、开关 |
| [testing.md](testing.md) | 电脑单测、开发板判据与验证记录 |

术语见 [mesa/README.md 的术语](../../../../mesa/README.md#术语)。
