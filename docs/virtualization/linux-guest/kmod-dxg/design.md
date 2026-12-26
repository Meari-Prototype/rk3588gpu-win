# kmod dxg 后端：设计

上级：[kmod dxg 后端](README.md)。职责、边界与代码位置见该文件。

本文件写五件事：Linux 后端采用哪条调用路线、传输表每一项对到哪个 `libdxcore` 导出、来宾为什么不用硬件队列、现有 Windows 后端的哪些文件能在 Linux 上编、PanVK 在没有 DRM 节点的来宾里怎样枚举设备。

## 路线：经 `libdxcore` 调 `D3DKMT*`，不对 `/dev/dxg` 发 ioctl

| 依据 | 事实 |
|---|---|
| 入口齐全 | `libdxcore.so` 导出 106 个 C 链接的 `D3DKMT*` 函数，传输表里经它转发的 31 个入口对应的 32 个导出全部在内（`enum_adapters` 对应 `D3DKMTEnumAdapters3` 与 `D3DKMTEnumAdapters2` 两个名字），含 `D3DKMTCreateAllocation2`、`D3DKMTSubmitCommand` 与同步对象一组；表尾硬件队列的五个入口来宾不填，不取导出。电脑 WSL 实测（`nm -D --defined-only /usr/lib/wsl/lib/libdxcore.so`）；导出名见 `pan_wddm_xport.h` 的 `struct pan_wddm_xport` 与 `pan_wddm_xport_dxcore.c` 的 `dxcore_load_once` |
| 路线已验证 | 探针按 Windows 的 64 位布局调用 `D3DKMTEnumAdapters2` 与 `D3DKMTCreateDevice`/`D3DKMTDestroyDevice`，枚举与建设备都回 0；`DRIVERSTOREPATH` 回 `0xC000000D`，`VulkanDriverName` 按 `REG_SZ` 查可以读到，原因见[探针的接口与输出](../wsl-probe/reference.md#已知限制)与[探针的测试](../wsl-probe/testing.md#驱动名值的类型)。电脑 WSL 实测 |
| ioctl 没有现成定义 | 工作区里唯一的 Linux 版 `d3dkmthk.h` 是内核 uapi 的 ioctl 结构（`struct d3dkmthandle`、`struct ntstatus`），与 Windows 的 `D3DKMT_*` 结构不同 `[参考: mesa/src/mesa-26.0.8/include/drm-uapi/d3dkmthk.h:20-56]`。直接用 ioctl 要自己定 ioctl 号与全部结构，`libdxcore` 已经做了这件事 |
| 省掉一整层 | 现有 Windows 后端的结构填法、错误码折算、日志与重试规则原样保留，只换传输与类型头，见 [kmod Windows 后端](../../../umd-common/kmod-win/README.md#一次%20Vulkan%20提交从%20PanVK%20到内核驱动的全过程) |

被否决的做法是直接对 `/dev/dxg` 发 ioctl：要重写全部结构、ioctl 号与版本兼容，而且 `libdxcore` 的 ABI 已由 WSL 保证与宿主一致。

## 传输表逐项映射

`struct pan_wddm_xport` 有 38 个入口，其中 32 个经 `libdxcore` 转发、对应 33 个导出（30 个必需导出与 3 个可选导出）；`enum_adapters` 有 `D3DKMTEnumAdapters3` 与 `D3DKMTEnumAdapters2` 两个名字。其余 6 个入口在来宾不填：表尾的五个硬件队列入口（见下节）与 `va_share_key`（`pan_wddm_xport.h` 的 `struct pan_wddm_xport`）。新传输 `pan_wddm_xport_dxcore.c` 用 `dlopen("/usr/lib/wsl/lib/libdxcore.so")` 打开，失败再试 `libdxcore.so`，再用 `dlsym` 取下列名字。可缺的导出有三个：缺 `D3DKMTEnumAdapters3` 或它调用失败时，枚举退回 `D3DKMTEnumAdapters2`；缺 `D3DKMTSignalSynchronizationObjectFromGpu2` 时，GPU 侧信号一项返回失败，第一次写一行原因，其后只计数；缺 `D3DKMTUpdateGpuVirtualAddress` 时页表更新一项回 `STATUS_NOT_SUPPORTED`（第一次写一行原因，其后只计数），共享代码退回立即映射。其余导出缺任何一个，整个传输不可用（`dxcore_load_once`）。

| `pan_wddm_xport` 入口 | `libdxcore` 导出 | 备注 |
|---|---|---|
| `enum_adapters` | `D3DKMTEnumAdapters3`，缺时 `D3DKMTEnumAdapters2` | 两段式流程与失败日志在 `pan_wddm_xport_enum.c` 的 `pan_wddm_xport_enum_adapters`，与 KMT 传输共用；KMT 传输用 `GetProcAddress` 取函数指针，本传输用 `dlsym` |
| `open_adapter_from_luid` | `D3DKMTOpenAdapterFromLuid` | 透传 |
| `create_device` | `D3DKMTCreateDevice` | 透传 |
| `destroy_device` | `D3DKMTDestroyDevice` | 透传 |
| `close_adapter` | `D3DKMTCloseAdapter` | 透传 |
| `query_adapter_info` | `D3DKMTQueryAdapterInfo` | 认本驱动的 `UMDRIVERPRIVATE` 查询用这个入口 |
| `create_allocation2` | `D3DKMTCreateAllocation2` | 透传 |
| `destroy_allocation2` | `D3DKMTDestroyAllocation2` | 第三参 `h_rt_resource` 在 Linux 上恒 0 |
| `lock2` | `D3DKMTLock2` | 透传 |
| `unlock2` | `D3DKMTUnlock2` | 透传 |
| `offer_allocations` | `D3DKMTOfferAllocations` | PanVK 不用 |
| `reclaim_allocations` | `D3DKMTReclaimAllocations2` | PanVK 不用 |
| `create_paging_queue` | `D3DKMTCreatePagingQueue` | 透传 |
| `destroy_paging_queue` | `D3DKMTDestroyPagingQueue` | 参数结构是 `D3DDDI_DESTROYPAGINGQUEUE` |
| `map_gpu_virtual_address` | `D3DKMTMapGpuVirtualAddress` | 参数结构是 `D3DDDI_MAPGPUVIRTUALADDRESS` |
| `free_gpu_virtual_address` | `D3DKMTFreeGpuVirtualAddress` | 透传 |
| `make_resident` | `D3DKMTMakeResident` | 参数结构是 `D3DDDI_MAKERESIDENT` |
| `create_synchronization_object2` | `D3DKMTCreateSynchronizationObject2` | 透传 |
| `destroy_synchronization_object` | `D3DKMTDestroySynchronizationObject` | 透传 |
| `signal_synchronization_object_from_cpu` | `D3DKMTSignalSynchronizationObjectFromCpu` | 透传 |
| `wait_for_synchronization_object_from_cpu` | `D3DKMTWaitForSynchronizationObjectFromCpu` | 透传 |
| `wait_for_synchronization_object_from_gpu` | `D3DKMTWaitForSynchronizationObjectFromGpu` | `hContext` 由传输截断到 32 位填入 |
| `signal_synchronization_object_from_gpu` | `D3DKMTSignalSynchronizationObjectFromGpu2` | 二版结构没有 `hContext` 字段：传输把 `hContext` 截断到 32 位，填入广播上下文数组的第 0 项；缺这一导出时不退回一版入口 |
| `escape` | `D3DKMTEscape` | `hContext` 由传输截断到 32 位填入；`0xC00` DEV_QUERY 与组状态都走它 |
| `create_context_virtual` | `D3DKMTCreateContextVirtual` | 成功时把 `args->hContext` 交给调用方 |
| `destroy_context` | `D3DKMTDestroyContext` | 组装一个 `D3DKMT_DESTROYCONTEXT` |
| `submit_command` | `D3DKMTSubmitCommand` | 传输填 `BroadcastContextCount = 1` 与 `BroadcastContext[0]` |
| `query_resource_info_from_nt_handle` | `D3DKMTQueryResourceInfoFromNtHandle` | 透传；按 NT 句柄打开共享资源的第一步 |
| `open_resource_from_nt_handle` | `D3DKMTOpenResourceFromNtHandle` | 透传；第二步 |
| `reserve_gpu_virtual_address` | `D3DKMTReserveGpuVirtualAddress` | 参数结构是 `D3DDDI_RESERVEGPUVIRTUALADDRESS` |
| `destroy_keyed_mutex` | `D3DKMTDestroyKeyedMutex` | 透传；关按 NT 句柄打开时另给的键控互斥 |
| `create_hw_queue` | 不取 | 来宾不填（恒 `NULL`），见"硬件队列：来宾不使用" |
| `destroy_hw_queue` | 不取 | 同上 |
| `submit_command_to_hw_queue` | 不取 | 同上 |
| `submit_wait_for_sync_objects_to_hw_queue` | 不取 | 同上 |
| `submit_signal_sync_objects_to_hw_queue` | 不取 | 同上 |
| `va_share_key` | 不取 | 不填：设备按 LUID 打开，LUID 非 0，进程级 GPU VA 记账直接用 LUID 作键 |
| `update_gpu_virtual_address` | `D3DKMTUpdateGpuVirtualAddress`（可选，电脑 WSL 实测 `libdxcore.so` 导出这个名字，`nm -D --defined-only`） | 照 KMT 传输透传：中立操作经 `pan_wddm_update_va_op_to_ddi` 转成 `D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION`，`hContext` 截成 32 位，填 `D3DKMT_UPDATEGPUVIRTUALADDRESS`（来宾档的结构在 `pan_wddm_abi_alloc.h`，按 SDK 布局并有静态断言）。缺这个导出时回 `STATUS_NOT_SUPPORTED`，共享代码退回立即映射并写原因 |

表尾四项（`query_resource_info_from_nt_handle`、`open_resource_from_nt_handle`、`reserve_gpu_virtual_address`、`destroy_keyed_mutex`）与再往后的五个硬件队列入口位于结构尾部，前面各项的初始化不受影响。

## 硬件队列：来宾不使用

Windows 侧的共享代码（`pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c`、`pan_wddm_fence.c`）在系统打开硬件调度时给每个组建一个硬件队列，提交与 GPU 侧的等/信号排在队列上。来宾不用这条路：经 `libdxcore` 使用硬件队列要先验证队列记录、进度取号与栅栏信号在 WSL 这条路上的行为；本模块不实现这条路径。本模块要保证的是来宾仍按原有的提交路径运行，且不受宿主报告的影响。

两处合起来保证选路：

| 位置 | 做法 | 共享代码的读法 |
|---|---|---|
| `pan_wddm_xport_dxcore.c` 的传输表尾 | 五个硬件队列入口恒为 `NULL`，不取 `D3DKMTCreateHwQueue` 等导出 | `pan_wddm_kmod_submit.c` 的 `group_uses_hw_queue` 与 `pan_wddm_fence.c` 的 `fence_hwq_rec` 先判表项非 `NULL`；为 `NULL` 时按"本传输没有这条路径"处理，建上下文不带 `HwQueueSupported`、不建队列，提交走 `submit_command`，GPU 侧的等与信号排在上下文上。这五个入口因此不会被调用，不会经 `PAN_WDDM_CALL` 解引用空指针 |
| `pan_wddm_xport_dxcore.c` 的 `query_adapter_info` | `KMTQAITYPE_WDDM_2_7_CAPS` 不转发给宿主，直接回 `STATUS_NOT_SUPPORTED`（`0xC00000BB`），第一次写一行原因（对象、字段与取值），其后只计数 | `pan_wddm_kmod.c` 的 `wddm_dev_query_hw_sch` 收到非 0 就把本设备的硬件调度定为 `PAN_WDDM_HW_SCH_DISABLED`，无论宿主的 `HwSchEnabled` 报什么 |

表项写成返回失败的桩而不是 `NULL` 会让"传输有没有这条路径"这个信息丢掉：`group_uses_hw_queue` 判的是指针，桩非 `NULL`，能力一旦报打开就会去建队列。定能力查询为拒绝而不是让宿主的结果进来，是为了让设备的结论固定，不随宿主的 WDDM 2.7 开关变。

`pan_wddm_abi_dev.h` 与 `pan_wddm_abi_sync.h` 仍声明这些入口用的结构（见 [reference.md](reference.md) 的布局表）：共享代码在两个档位都用同一批字段名，来宾档不声明就无法编译。

这五个导出在 `libdxcore.so` 里都存在：`D3DKMTCreateHwQueue`、`D3DKMTDestroyHwQueue`、`D3DKMTSubmitCommandToHwQueue`、`D3DKMTSubmitWaitForSyncObjectsToHwQueue`、`D3DKMTSubmitSignalSyncObjectsToHwQueue`（电脑 WSL 实测，`nm -D --defined-only /usr/lib/wsl/lib/libdxcore.so`）。将来经 `libdxcore` 用硬件队列时，取这五个名字即可，不需要再判断导出是否存在。

传输的其余部分照 `pan_wddm_xport_kmt.c`：错误码、日志与重试都在调用方，传输只转发（`pan_wddm_xport_kmt.c` 的文件头注释与纯透传宏 `PAN_WDDM_XPORT_PASSTHRU`）。`pan_wddm_xport_dxcore.c` 在首次调用任一入口时完成 `dlopen` 与 `dlsym`，由 Mesa 的 `util_call_once`（`src/util/u_call_once.h`）保证整个进程只做一次：多个线程同时首次进入时，其余线程等这一次做完再读结果。缺必需导出时关闭库、把整个传输标记为不可用并写一行缺的名字，此后不再重试，各入口返回失败，原因只在第一个入口写出一次、其后仅计数。适配器枚举的失败原因由共用的 `pan_wddm_xport_enum_adapters` 写出，与 KMT 传输的日志相同。细节见 [reference.md](reference.md) 的"传输层"。

## 现有代码在 Linux 上能编多少

下表是换宏之后的现状。行号指 `src/panfrost/lib/kmod/` 下的文件。

| 文件 | Windows 档 | Linux 来宾档 |
|---|---|---|
| `pan_wddm_kmod.c` | 全文在 `#ifdef PAN_WDDM` 内（Windows 档由 `pan_wddm_abi.h` 定义该宏）；包含 `windows.h`、`winternl.h`、`d3dkmthk.h`；包含并调用分配日志（ETW，`advapi32`） | 同一段代码编进来；类型头换 `pan_wddm_abi.h`、`pan_wddm_abi_dev.h`、`pan_wddm_abi_alloc.h`、`pan_wddm_abi_sync.h`；`pan_wddm_umdetw.h` 的包含与全部 ETW 调用不编，BO 里也不留登记记录；建/拆设备经 `PAN_WDDM_DEFAULT_XPORT` 取 `pan_wddm_xport_dxcore`；GPU VA 的日志把带 `4ull` 常量的和式转成 `uint64_t`（LP64 下 `PRIX64` 是 `"lX"`，与 `ull` 相加会触发 `-Wformat`）；`wddm_dev_destroy` 里摘回调传输登记经传输表的 `dev_destroyed` 槽调，dxcore 表不填（见同表 `pan_wddm_xport_d3dddi.c` 一行） |
| `pan_wddm_kmod_util.c` | 全文在 `#ifdef PAN_WDDM` 内；包含 `windows.h`、`winternl.h`、`d3dkmthk.h`；置错误态时经 `gdi32.dll` 的 `D3DKMTGetDeviceState` 补读设备状态 | 同一段代码编进来；类型头换 `pan_wddm_abi_dev.h`、`pan_wddm_abi_sync.h`；补读设备状态那一段只在 `_WIN32` 下编 |
| `pan_wddm_kmod_submit.c` | 全文在 `#ifdef PAN_WDDM` 内；包含 `windows.h`、`winternl.h`、`d3dkmthk.h` | 同一段代码编进来；类型头换四个 ABI 头；`pan_wddm_kmod_group_runtime_handle` 按传输表的 `ctx_lookup` 槽查，两档共用同一段代码，dxcore 表不填这一项，回 `NULL` |
| `pan_wddm_fence.c` | 全文在 `#ifdef PAN_WDDM` 内；包含 `windows.h`（经 `pan_wddm_kmod_priv.h`）；读 fence 用 `__try`/`__except`；CPU 等用 `CreateEventA` + `WaitForSingleObject`；诊断表用 `SRWLOCK`；共享栅栏的打开与导出直调 `D3DKMTOpenSyncObjectFromNtHandle2` 与 `D3DKMTShareObjects` | 同一段代码编进来；类型头换四个 ABI 头；读 fence 改成对齐与用户地址范围检查后直读；CPU 等改成每 1 ms 直读栅栏的轮询；诊断日志整段换成空实现（缺省本来就是关的）；打开与导出共享栅栏换成写一行原因并回 -1，不引用那两个 SDK 符号；创建可共享栅栏仍可用 |
| `pan_wddm_kmod_priv.h`、`pan_wddm_xport.h`、`pan_wddm_kmod.h`、`pan_wddm_fence.h` | 条件用 `PAN_WDDM`，引入 `windows.h`/`d3dkmthk.h` | 条件用 `PAN_WDDM`，引入四个 ABI 头；`pan_wddm_xport.h` 另声明 `pan_wddm_xport_dxcore` 与 `PAN_WDDM_DEFAULT_XPORT` |
| `pan_wddm_xport_kmt.c` | 直调 `D3DKMT*`，枚举用 `GetProcAddress` | 不编，由 `pan_wddm_xport_dxcore.c` 代替 |
| `pan_wddm_xport_d3dddi.c` | D3D 运行时的回调传输 | 不编：来宾里没有 D3D 运行时；原来引用它的三处（`submit.c` 的运行时句柄、`fence.c` 的共享栅栏判定、`kmod.c` 的 `wddm_dev_destroy` 摘登记）按传输表的 `ctx_lookup`、`dev_destroyed` 槽与 `caps` 位判，两档共用同一段代码；dxcore 表不填这几项 |
| `pan_wddm_umdetw.c` 与 `.h` | ETW 事件 | 不编：Linux 来宾没有 ETW |
| `pan_kmod.c` | `pan_kmod_dev_create` 在 `PAN_WDDM` 下、`fd < 0` 时选 wddm 后端；`pan_kmod_bo_import` 回 `NULL`。`pan_kmod_bo_import_wddm` 在 `pan_wddm_bo.c`，来宾档同样编 | 同左侧；不包含 `xf86drm.h`（来宾没有 libdrm） |
| `pan_kmod.h` | 导出与 mmap 的 `PAN_WDDM` 分支（分配句柄导入的三个声明已移到 `pan_wddm_kmod.h`）；包含 `xf86drm.h` | 同左侧的 `PAN_WDDM` 分支；不包含 `xf86drm.h`，包含 `util/libdrm.h` 的无 libdrm 替身（`drmVersion`、`drmDevicePtr`、`drmGetDevices2` 等内联桩），PanVK 的物理设备接口要用 `drmDevicePtr` |
| `panvk_instance.c` | 枚举钩子 `panvk_enumerate_physical_devices_win`（`:228-260`）遍历适配器，`:420` 挂到 `physical_devices.enumerate`；`try_create_for_drm` 只在非 `PAN_WDDM` 档挂（`:421-424`）。`panvk_trace` 两档都编，且只在环境变量 `RKVKTRACE` 存在且不为 `0` 时写（缺省不写）：Windows 档写 `<系统临时目录>\RK3588\vkshim-trace.log` 与标准错误，Linux 来宾档用 `getpid()` 只写标准错误 | 同左侧（`PAN_WDDM` 两档都为真） |
| `panvk_physical_device.c` | `create_kmod_dev` 的 WDDM 分支（`:80-102`）、`get_drm_device_ids` 置 0（`:163-168`）、`get_device_sync_types` 的 `fd < 0` 分支（`:380-401`）；drm syncobj 段在 `#ifndef PAN_WDDM` 内（`:403-435`） | `PAN_WDDM` 下取 WDDM 一侧；DRM 设备号置 0；`fd` 恒 -1 |
| `panvk_physical_device.h` | `wddm_sync_glue` 成员（`:78-85`）与两个函数声明（`:111-121`，含 `panvk_wddm_sync_glue_destroy` 的 `:119-120`）在 `PAN_WDDM` 内 | 同左侧 |
| `panvk_vX_device.c` | 逻辑设备用适配器 LUID 建设备（`:743-753`）；`copy_sync_payloads = NULL`（`:733`）、VA 区间按整窗取（`:779-780`）、`pan_wddm_kmod_vm_explicit_va_range` 调用（`:803`）；`vk_device_set_drm_fd` 分支只在非 `PAN_WDDM` 档（`:926-931`） | 同左侧；不设 DRM fd |
| `csf/panvk_vX_gpu_queue.c` | 提交队列里 `PAN_WDDM` 条件 35 处，是条件分支最多的文件 | 全部取 WDDM 一侧：组、提交、tiler heap、等待/信号都在这一侧 |
| `csf/panvk_vX_bind_queue.c` | 绑定队列的 `PAN_WDDM` 是同步三步（CPU 等 waits、IMMEDIATE 批、CPU 发 signals），`#ifndef PAN_WDDM` 是异步 VM_BIND | 取 WDDM 一侧 |
| `csf/panvk_queue.h` | `syncobj_handle` 与内部时间线按 `PAN_WDDM` 二选一（`:85-93`） | 取内部时间线 |
| `jm/panvk_vX_gpu_queue.c`、`jm/panvk_vX_event.c` | WDDM 只走 CSF：JM 的提交与事件在 `PAN_WDDM` 下是桩——事件与 `create_gpu_queue` 回 `VK_ERROR_FEATURE_NOT_PRESENT`，`gpu_queue_submit`/`QueueWaitIdle` 回 `VK_ERROR_DEVICE_LOST` | 同左侧（取桩） |
| `vk_wddm_sync.h`、`vk_wddm_sync.c`、`panvk_wddm_sync_glue.c` | Windows 档经 `windows.h`、`winternl.h`、`d3dkmthk.h` 取 D3DKMT 类型；glue 里的 calibrated timestamps 两个入口只在 Windows 档编 | 同一段代码编进来；`vk_wddm_sync.h` 改包含 `pan_wddm_abi.h`（`D3DKMT_HANDLE`、`NTSTATUS` 等），glue 只编类型对部分。这是 Linux 来宾要用的同步类型 |
| `panvk_wsi.c` | Windows 的 WSI 平台 | Linux 来宾只保留 headless，`-Dplatforms=` 空、平台文件不编 |

`src/panfrost/vulkan/meson.build` 把 `vk_wddm_sync.c` 与 `panvk_wddm_sync_glue.c` 在 `host_machine.system() == 'windows' or with_panthor_linux_guest` 时加入；`gdi32` 仍只在 Windows 档链接。

条件是逐处改的：`pan_wddm_abi.h` 在 Windows 档的 `_WIN32` 下定义 `PAN_WDDM`，Linux 来宾档由构建加 `-DPAN_WDDM`；共用文件把与 WDDM 有关的 `#ifdef _WIN32` 改成 `#ifdef PAN_WDDM`。只改与 WDDM 有关的判断；`panvk_wsi.c`、DLL 导出、build-id 这类按平台区分的判断保持原样。`PAN_WDDM` 的定义由 `pan_kmod.h` 顶部的 `#include "pan_wddm_abi.h"` 带给所有包含它的翻译单元，Windows 档该头只定义宏、不产生声明。

Linux 来宾档编出的 `libpankmod_lib.a` 含 5 个目标文件：`pan_kmod.c`、`pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c`、`pan_wddm_fence.c`、`pan_wddm_xport_dxcore.c`（`ar t` 核对）。DRM 后端、KMT 传输、D3DDDI 传输与 ETW 都不在库里。`perf/pan_perf.c` 直接包含 `xf86drm.h`，来宾档也不编。

### 两档的语义差别

- **读 fence**：Windows 档用 `__try`/`__except` 包住 CPU 映射的直读，驱动给的地址越界（含 guard 页）时捕获异常并回 0。Linux 来宾没有 SEH，改为先检查地址 8 字节对齐且落在用户段 `[0x10000, user_va_limit)` 内，越界回 0；上界按架构取：x86_64 的用户段止于 2^47（`TASK_SIZE_MAX` = `0x00007fffffffffff`），aarch64 在 48 位 VA 下用户段可到 2^48（来宾的 mmap 地址常在 2^47 以上，按 2^47 判断会一直读到 0、等待永不满足 [推断]），其余架构未核实、沿用保守的 2^47 [推断]。范围内的野指针仍会触发 `SIGSEGV` 杀掉进程。两档读到 0 时的取舍相同（低于任何正常时间线点，按"没满足"继续等），但来宾档的保证比 Windows 弱。
- **CPU 等**：Windows 档用 `D3DKMTWaitForSynchronizationObjectFromCpu` 的异步事件加 `WaitForSingleObject`，每 100 ms 复查栅栏与设备。Linux 来宾没有 Windows 事件，改为每 1 ms 直读 CPU 映射的栅栏，返回码与超时/设备移除的判据相同；这条路径不调用传输表的 `wait_for_synchronization_object_from_cpu`。
- **诊断日志**：`PAN_WDDM_SYNC_TRACE` 的跟踪表在 Windows 档用 `SRWLOCK`；Linux 来宾档整段换成空实现，设了环境变量也不出行。
- **共享栅栏**：创建（`CreateSynchronizationObject2` 带 `NtSecuritySharing`）两档都能走传输表；按 NT 句柄打开与导出是 D3D 共享纹理/共享栅栏的 Windows 互操作路径，Linux 来宾档不编直调，调用时写一行原因并回 -1。
- **硬件队列**：Windows 档在系统打开硬件调度时给每个组建一个队列，提交与 GPU 侧的等/信号排在队列上。Linux 来宾档恒按"硬件调度关闭"选路：传输表尾的五个入口为 `NULL`，`KMTQAITYPE_WDDM_2_7_CAPS` 的查询在本传输内直接拒绝，因此建组不带 `HwQueueSupported`、不建队列，提交与等/信号都排在上下文上，与加硬件队列之前的调用逐处相同。硬件队列的代码仍编进来（它与 Windows 档共用同一段），只是选路不进它。做法与理由见上面"硬件队列：来宾不使用"一节。
- **分配日志**：ETW 的包含、登记表与事件在 Linux 来宾档完全不编；`bo_set_label`、`bo_set_owner`、`bo_owner` 保留入口，前两个空操作、后者回 0。

## 类型从哪来

新建 `pan_wddm_abi.h`，按 Windows SDK 头的字段顺序与名字声明用到的类型与结构，不包含 Windows SDK 头。类型宽度照 Windows 的 64 位 ABI：`ULONG`、`UINT`、`D3DKMT_HANDLE` 是 32 位 `[SDK: shared/d3dukmdt.h:367]`，`HANDLE` 与指针是 64 位，`NTSTATUS` 是 32 位有符号，`LUID` 是两个 32 位 `[SDK: shared/ntdef.h:1283-1286]`。

`WCHAR` 按 `wchar_t`（Linux 上 4 字节）。这个差别不影响 kmod：传输用到的结构都没有字符串字段。受影响的只有适配器名、驱动描述与注册表查询三类结构，它们在探针里按 4 字节声明并在电脑 WSL 上验证通过，见[探针的接口与输出](../wsl-probe/reference.md#结构布局)。

每个结构旁写 `[SDK: 头文件:行号]`，声明处用 `_Static_assert` 核对大小与关键字段偏移。x86_64 与 aarch64 的指针宽度相同，两档断言值一致。

可以对照但不引入 DirectX-Headers 的 `wsl/winadapter.h` 与 `wsl/stubs/basetsd.h`：后者把 `WCHAR` 定义成 `wchar_t`，与本方案同口径 `[参考: mesa/src/mesa-26.0.8/subprojects/DirectX-Headers-1.0/include/wsl/stubs/basetsd.h:45-58]`。这份源码已经在 `subprojects/DirectX-Headers-1.0`（被 `.gitignore` 忽略），本方案仍不用它。

## PanVK 怎样在 WSL 里枚举设备

Linux 上游的 PanVK 靠 DRM 节点枚举：`panvk_physical_device_try_create` 要求设备有 render 节点且 `bustype` 是 `DRM_BUS_PLATFORM`（`panvk_instance.c` 的 `panvk_physical_device_try_create`），在 `panvk_CreateInstance` 里挂到 `physical_devices.try_create_for_drm`。WSL 里没有 `/dev/dri`，这条路径一个设备也枚举不到。

Windows 版换掉了这一处：`panvk_enumerate_physical_devices_win` 遍历 `D3DKMTEnumAdapters3`/`2` 的结果，对每个适配器读 `UMDRIVERPRIVATE` 应答头，魔数为 `QKGR` 的才算本驱动，然后把 LUID 存进 `device->wddm_adapter_luid`（`panvk_instance.c` 的 `panvk_enumerate_physical_devices_win` 与 `panvk_wddm_adapter_cb`；`pan_wddm_kmod.c` 的 `pan_wddm_kmod_enumerate_adapters` 与 `wddm_adapter_probe`）。

Linux 来宾照同一个结构：`PAN_WDDM` 下把 `panvk_enumerate_physical_devices_win` 挂到 `physical_devices.enumerate`，不挂 `try_create_for_drm`；`create_kmod_dev` 走 LUID 分支，`pan_wddm_kmod_dev_create(luid)` 自己 `OpenAdapterFromLuid` 再 `CreateDevice`；`get_drm_device_ids` 把 render 与 primary 的设备号置 0（没有 DRM 设备号）；物理设备属性里的 `deviceLUID` 仍按 LUID 填，便于日志核对，Linux 加载器不按 LUID 匹配，枚举只调 `vkEnumeratePhysicalDevices` `[参考: mesa/src/mesa-26.0.8/src/vulkan/runtime/vk_instance.h:144-147]`。

`panvk_trace` 在 Linux 来宾档也编（Windows 档写日志文件与标准错误，来宾只写标准错误），只在设了 `RKVKTRACE=1` 时写，枚举前后各出一行 `RKVKTRACE physical-devices-in/out result=… devices=…`；一个适配器都没有时另出一行 `MESA: info: no RK3588 WDDM adapter`。

`pan_kmod_dev->fd` 恒为 -1，这是"没有 DRM 节点"的统一标记，后续判断都按它走。

## 同步类型

`get_device_sync_types` 在 `fd < 0` 时用 `vk_wddm_sync` 时间线加 `vk_sync_binary`（`panvk_physical_device.c` 的 `get_device_sync_types`）。Linux 上游那一支用 `vk_drm_syncobj`（同一函数的 drm syncobj 段），WSL 里没有 DRM 节点，`vk_drm_syncobj_get_type(-1)` 取不到特征，这一支在 `PAN_WDDM` 下不编。

`vk_wddm_sync.c` 与 `panvk_wddm_sync_glue.c` 只经 `pan_wddm_fence` 原语与 xport 进内核，来宾档直接编（`vk_wddm_sync.c` 的文件头注释）。`vk_wddm_sync.h` 在 Windows 档包含 `windows.h`/`d3dkmthk.h`，来宾档改包含 `pan_wddm_abi.h`；`panvk_wddm_sync_glue.c` 的 calibrated timestamps 两个入口要 QueryPerformanceCounter，仍在 `_WIN32` 内。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 经 `libdxcore` 调 `D3DKMT*` | 32 个导出齐全，探针已验证，ABI 由 WSL 保证 | 直接对 `/dev/dxg` 发 ioctl | 电脑 WSL 实测：`nm -D --defined-only /usr/lib/wsl/lib/libdxcore.so` 与 `dxgprobe` 输出原文 |
| 复用 Windows 后端源码，换传输与类型头 | 提交、分配、同步的填法与错误处理已上板验证 | 为 Linux 另写一套后端 | [kmod Windows 后端](../../../umd-common/kmod-win/README.md) |
| 自己声明 ABI 头 | 不下载 SDK 或 DirectX-Headers；`WCHAR` 宽度按 WSL 实际行为 | 包含 Windows SDK 头，或引入 `subprojects/` 里的 DirectX-Headers | [探针的接口与输出](../wsl-probe/reference.md#结构布局) |
| 用 `physical_devices.enumerate` 钩子枚举 | WSL 没有 DRM 节点，Linux 的 DRM 枚举不会触发 | 造一个假 DRM 节点或改 libdrm | `panvk_instance.c` 的 `panvk_physical_device_try_create` 与 `panvk_CreateInstance` |
| 同步沿用 `vk_wddm_sync` | 无 DRM syncobj；时间线已在 Windows 上验证 | 在 Linux 上另做同步 | `panvk_physical_device.c` 的 `get_device_sync_types` |

## 上板结果与未验证

- Escape 送达与 `Lock2` 映射：开发板的来宾里 PanVK 建设备、zink 画三角形并读回像素都通过（见 [OpenGL（zink）](../zink/README.md)）。建设备要先过四条 `0xC00` DEV_QUERY，读回像素要经分配的 `Lock2` 映射，因此两者在 WSL 里都可用 `[推断]`。
- `D3DKMTEnumAdapters3` 在 WSL 里是否可用（探针只验证了 `EnumAdapters2`）。传输缺 `EnumAdapters3` 时退回 `EnumAdapters2`，与原实现一致。
