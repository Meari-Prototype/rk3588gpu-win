# Win32 外部内存与同步的平台规则

本文件写本模块受哪些外部规则约束：句柄的所有权、`D3DKMTShareObjects` 的受理条件、全局共享句柄的取法与寿命、键控互斥的取得与释放、`GetCopyableFootprints` 对无效描述的回答与 4 KiB 小资源对齐的条件、打开共享栅栏的标志，以及开发板实测值。驱动自己的判定与做法见 [design.md](design.md)。

## 句柄的所有权

Vulkan 规范把六种 Win32 内存句柄分成两类：

- NT 句柄（`OPAQUE_WIN32`、`D3D11_TEXTURE`、`D3D12_HEAP`、`D3D12_RESOURCE`）持有底层资源的一个引用。导入不转移所有权，应用自己 `CloseHandle`。
- KMT 句柄（`OPAQUE_WIN32_KMT`、`D3D11_TEXTURE_KMT`）不持引用，全部内存对象与 D3D 资源销毁后失效。

[参考: ext-src/vulkan-docs/chapters/capabilities.adoc:588-620]

因此本模块的做法是：

- 导入时驱动只关自己打开得到的本进程资源句柄，不关应用给的句柄。
- 按名字导入时，这次临时取得的 NT 句柄在函数返回前关闭，成功与失败都关。
- 导出的 NT 句柄交给应用的是 `DuplicateHandle` 出的副本，内存对象留存的一份在 `vkFreeMemory` 时关闭；栅栏与信号量留存的一份在对象销毁时关闭。
- 导出的全局共享句柄随分配一起由内核回收，不需要也不可以 `CloseHandle`。

子进程能否继承导出的 NT 句柄由导出参数的 `pAttributes` 决定。规范对内存、信号量与栅栏的导出结构写法相同：没给 `VkExport*Win32HandleInfoKHR`，或给了但 `pAttributes` 为空时，使用缺省安全描述符，"child processes created by the application will not inherit the handle" [参考: ext-src/vulkan-docs/chapters/memory.adoc:2445-2451；ext-src/vulkan-docs/chapters/synchronization.adoc:2238-2246、3785-3792]。本模块据此：

- 驱动留存的那一份句柄恒不可继承：共享时 `OBJECT_ATTRIBUTES.Attributes` 不置 `OBJ_INHERIT`（见下一节），即使 `bInheritHandle` 为真。留存的句柄若可继承，应用建任何继承句柄的子进程（`CreateProcess` 的 `bInheritHandles` 为真）都会多带走一份，子进程不知道它的存在、不会关闭，共享对象的寿命随之延长到子进程退出。
- 继承位只给交给应用的副本：记下 `pAttributes->bInheritHandle`，每次交给应用的副本以 `DuplicateHandle(…, bInheritHandle = 记下的值, DUPLICATE_SAME_ACCESS)` 得到；为真时应用取得的句柄带 `HANDLE_FLAG_INHERIT`。`DuplicateHandle` 按自己的 `bInheritHandle` 参数给新句柄置继承位，与源句柄是否可继承无关 [网页: https://learn.microsoft.com/windows/win32/api/handleapi/nf-handleapi-duplicatehandle]。
- `bInheritHandle` 为假、`pAttributes` 为空或没给导出结构时，副本也不可继承。
- 与上游 dozen 的不同：dozen 把应用的 `SECURITY_ATTRIBUTES` 原样交 `ID3D12Device::CreateSharedHandle`，留存的句柄按 `bInheritHandle` 可继承，交给应用的副本却恒以 `bInheritHandle = FALSE` 复制 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_sync.c:254-256、275-277；ext-src/mesa-main/src/microsoft/vulkan/dzn_device.c:3823-3824]，应用的句柄不可继承，与规范对 `pAttributes` 的说明不符。本模块按规范给应用的副本置继承位，留存的一份不可继承。

带导出参数的对象在创建时当场共享（安全属性与名字只保证到创建调用结束）。共享失败时创建失败，不推迟到取句柄时报错：

- `vkCreateSemaphore`、`vkCreateFence` 回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，对象与已建的同步对象都已释放。这两个入口的错误码只有 `VK_ERROR_OUT_OF_HOST_MEMORY`、`VK_ERROR_OUT_OF_DEVICE_MEMORY` 与 `VK_ERROR_UNKNOWN` [参考: ext-src/vulkan-docs/xml/vk.xml:15027、15059]；取值与上游 dozen 相同 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_sync.c:269-279]。
- `vkAllocateMemory` 回 `VK_ERROR_INVALID_EXTERNAL_HANDLE`，与 dozen 的内存导出相同 [参考: ext-src/mesa-main/src/microsoft/vulkan/dzn_device.c:2968-2981]。
- 典型原因是带名字导出时同名对象已存在，系统回 `STATUS_OBJECT_NAME_COLLISION`（`0xC0000035`）[SDK: shared/ntstatus.h:2568]。日志写对象句柄、名字、访问位、安全属性、`bInheritHandle` 与返回码。

## D3DKMTShareObjects

把资源、键控互斥或同步对象共享成一个 NT 句柄的入口是 `D3DKMTShareObjects`。受理条件：

- 建分配时带 `CreateResource`、`CreateShared` 与 `NtSecuritySharing` 三位 [SDK: shared/d3dkmthk.h:1552-1561]。
- 第三参是必填的 `OBJECT_ATTRIBUTES`：对象名与安全描述符由它携带，传空会返回 `STATUS_INVALID_PARAMETER` [SDK: shared/d3dkmthk.h:5890-5896]。`Attributes` 的继承位 `OBJ_INHERIT`（`0x2`）[SDK: shared/ntdef.h:1837] 决定新句柄能否被子进程继承；本模块恒为 0，导出的句柄由驱动留存（见上一节）。不置 `OBJ_CASE_INSENSITIVE`，对象名按原样匹配。
- 访问位由调用方给出；为 0 时按全权 `GENERIC_ALL` 处理。

一次调用仅共享一个对象。导出的句柄是一个新的引用，归调用方，用完自己 `CloseHandle`，不转移底层资源的所有权。

`NtSecuritySharing` 让创建方仅能出 NT 句柄，且只在 `Shared` 同时置位时有效；单独置位时图形内核返回 `STATUS_INVALID_PARAMETER`。不带它的 `CreateShared` 建出匿名的全局共享句柄。

## 全局共享句柄

`D3DKMT_CREATEALLOCATION` 只在 `CreateShared` 置位、`NtSecuritySharing` 未置位时由内核回填全局共享句柄 `hGlobalShare` [SDK: shared/d3dkmthk.h:1610-1612]。

- 全局共享句柄是 32 位值，不是进程句柄，不能 `DuplicateHandle` 或 `CloseHandle`，也不持有资源引用。
- 打开它用 `D3DKMTQueryResourceInfo` 查询两级私有数据与分配个数，再用 `D3DKMTOpenResource2` 打开 [SDK: shared/d3dkmthk.h:1642-1660、1768]。打开结果是本进程的一份资源引用，最后一次放 BO 时按资源关掉。
- 全局句柄的打开没有键控互斥与同步对象的出参：`D3DKMT_OPENRESOURCE` 结构里没有这两个字段。按全局句柄导入的资源，两个句柄从运行时私有数据里另外取得并打开（见[KMT 导入的键控互斥](#KMT%20导入的键控互斥)）。
- 全部内存对象与 D3D 资源销毁后，全局句柄失效。

## 键控互斥

D3D11 的共享资源带 `MISC_SHARED_KEYEDMUTEX` 时，打开方另外得到两个句柄：键控互斥句柄 `hKeyedMutex` 与同步对象句柄 `hSyncObject` [SDK: shared/d3dkmthk.h:1665-1686]。

- 取得：`D3DKMTAcquireKeyedMutex2(hKeyedMutex, Key, pTimeout, &FenceValue)`。`FenceValue` 是出参，内容是该 GPU 同步对象的当前值 [SDK: shared/d3dkmthk.h:4696-4717]。`pTimeout` 是负的 100 ns 单位，`NULL` 表示无限等待。
- 释放：`D3DKMTReleaseKeyedMutex2(hKeyedMutex, Key, FenceValue)`。`FenceValue` 是入参，内容是要把 GPU 同步对象推到的新值 [SDK: shared/d3dkmthk.h:4696-4717]。释放到本次工作的完成点，下一个取得方等这个点就知道工作已完成。
- 私有数据：取得时可以把运行时私有数据拷进调用方的缓冲，释放时可以交回新的私有数据 [SDK: shared/d3dkmthk.h:4702-4705、4713-4716]。开发板实测：不带私有数据释放之后 D3D11 一侧仍能取得，因此本模块不带私有数据。
- 两个句柄各有一个销毁入口（`D3DKMTDestroyKeyedMutex`、`D3DKMTDestroySynchronizationObject`），关资源句柄不代关它们。本模块在最后一次放 BO 时各关一次。

同步对象的类别：键控互斥的 `hSyncObject` 是旧式栅栏（`D3DDDI_FENCE`）[SDK: shared/d3dukmdt.h:1387-1393]。它接受 GPU 等待与信号，不接受 CPU 等待，也没有 CPU 映射：

- 开发板实测：对 `hSyncObject` 调 `D3DKMTWaitForSynchronizationObjectFromCpu` 返回 `0xc000000d`（`STATUS_INVALID_PARAMETER`），对 `D3DKMTSignalSynchronizationObjectFromCpu` 同样返回 `0xc000000d`。监视栅栏才接受这两种 CPU 操作 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/nf-d3dkmthk-d3dkmtsignalsynchronizationobjectfromcpu]。
- GPU 等待的 union 里，`FenceValue` 是"要等的栅栏值"，与监视栅栏的值数组共用位置 [SDK: shared/d3dkmthk.h:5056-5064]。
- GPU 信号用二版 `D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2`，union 里的 `FenceValue` 对旧式栅栏有效 [SDK: shared/d3dkmthk.h:5098-5108]。

硬件队列仅收监视栅栏：`D3DKMT_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE` 的说明写"Handles to monitored fence synchronization objects to wait on." [SDK: shared/d3dkmthk.h:5244]，信号一侧同 [SDK: shared/d3dkmthk.h:5262]。

### 硬件调度下的键控互斥

开发板实测（硬件调度打开：内核驱动日志 `hwsch: hardware scheduling declared on node 0`，kmod 查到 `HwSchSupported=1 HwSchEnabled=1`）：

- 对 `hSyncObject` 的 CPU 信号与 CPU 等待仍返回 `0xc000000d`，与缺省配置相同。CPU 侧等待到取得交回的值这条路不可行，与硬件调度无关。
- 旧式栅栏排不进硬件队列（见上一段），而系统没有交回监视栅栏。同步对象的类型没有直接读出，"旧式栅栏"是按 `D3DKMT_OPENRESOURCEFROMNTHANDLE` 交回的同步对象推断的 [推断]。
- 同一配置下 D3D12 共享栅栏与 Vulkan 时间线信号量的互通通过：它们是监视栅栏。

因此硬件调度打开时，键控互斥的 GPU 等待与信号都排不进去。本模块在建物理设备时按 kmod 查到的硬件调度状态决定：打开时不报 `VK_KHR_win32_keyed_mutex`，写一行原因（适配器 LUID 与"legacy fence"），不等到提交时才失败。kmod 建设备时就向内核查询硬件调度状态（`D3DKMTQueryAdapterInfo` 的 `KMTQAITYPE_WDDM_2_7_CAPS`）；运行在 D3D 运行时之内的回调传输建设备时状态未定，按未打开报，提交路径另有一条拒绝（原因行 `keyed mutex sync object is a legacy fence; hardware queues accept monitored fences only`）。

### 取得与释放的返回状态

`D3DKMTAcquireKeyedMutex2` 与 `D3DKMTReleaseKeyedMutex2` 按 NTSTATUS 返回。值不小于 0 的状态是成功类：`NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)` [SDK: shared/ntdef.h:1101]。两个入口的文档只列出 `STATUS_SUCCESS`、`STATUS_DEVICE_REMOVED`、`STATUS_INVALID_PARAMETER`、`STATUS_NO_MEMORY`，并写明"This function might also return other NTSTATUS values." [参考: ext-src/ms-keyed-mutex-docs/nf-d3dkmthk-d3dkmtacquirekeyedmutex2.md:58-69、nf-d3dkmthk-d3dkmtreleasekeyedmutex2.md:58-69]。

`D3DKMTAcquireKeyedMutex2` 是一次内核等待，成功类的返回状态不全表示"已取得" [SDK: shared/ntstatus.h:218、227、250、277、286]：

| 状态 | 值 | 含义 | 本模块的处理 |
|---|---|---|---|
| `STATUS_SUCCESS` | `0x00000000` | 已取得 | 已取得 |
| 遗弃一段（`STATUS_ABANDONED`、`STATUS_ABANDONED_WAIT_0`～`_63`） | `0x00000080`～`0x000000BF` | 前一个持有方没有释放就退出，互斥已被遗弃 | 没有取得：不等待、不发信号、不释放；kmod 回 `-EOWNERDEAD`，提交按取得失败收尾（见下文） |
| `STATUS_TIMEOUT` | `0x00000102` | 超时 | 没有取得，提交返回 `VK_ERROR_UNKNOWN` |
| `STATUS_USER_APC`、`STATUS_ALERTED`、`STATUS_PENDING` | `0x000000C0`、`0x00000101`、`0x00000103` | 等待被打断或未完成 | 没有取得，按失败处理，写状态原值 |
| `STATUS_DEVICE_REMOVED` | `0xC00002B6` | 设备移除 | 没有取得，提交返回 `VK_ERROR_DEVICE_LOST` |
| 其余失败类 | — | — | 没有取得，提交返回 `VK_ERROR_UNKNOWN`，写状态原值 |

开发板实测：持有方取得键 0 后不释放就退出，下一个取得方取得键 0 时 `D3DKMTAcquireKeyedMutex2` 返回 `0x00000080`，交回 `FenceValue=0`；同一取得方随后的 `D3DKMTReleaseKeyedMutex2` 同样返回 `0x00000080`。

遗弃之后系统的行为（电脑实测：Windows 10.0.26100，`d3d11.dll` 10.0.26100.9818，`dxgkrnl.sys` 10.0.26100.9974，NVIDIA GeForce RTX 4070 SUPER；子进程按键 0 取放 3 轮后取得并结束进程，父进程经 D3D11 与 D3DKMT 两层各做一轮）：

- 遗弃之后 `D3DKMTAcquireKeyedMutex2` 交回的 `FenceValue` 恒为 0：调用前预填的值被覆盖成 0，此前同步对象已在 3，分别按 4、5 释放之后再取仍交回 0。电脑实测；开发板实测遗弃之前 `fence_before=3`、遗弃之后交回 0，与此相同。
- 没有入口能读出这个同步对象的当前值：`D3DKMTSignalSynchronizationObjectFromCpu` 与 `D3DKMTWaitForSynchronizationObjectFromCpu` 对它都回 `STATUS_INVALID_PARAMETER`（`0xC000000D`），与取值无关（遗弃之前按比当前值大的 4 发信号同样被拒）。头文件写这两个入口用于 monitored fence [SDK: shared/d3dkmthk.h:5017-5046]，键控互斥的同步对象是旧式栅栏，不收这两个入口 [推断]。电脑实测；开发板实测 CPU 信号同样回 `0xc000000d`。
- 遗弃之后每一次取得都回 `0x00000080`、交回 0，D3D11 与 D3DKMT 两层相同。电脑实测；开发板实测 D3DKMT 一层第二次取放仍回 `0x80`。
- 遗弃之后键控互斥不再互斥：句柄 A 取得且未释放时，按同一 NT 句柄打开的句柄 B 也立即取得，回 `0x80`；没有取得也能"释放"，同样回 `0x80`。电脑实测；开发板未测 [推断]，由探针 `km_abandon_fact` 的 `abandon_second_acq_nt` 记录。
- D3D11 运行时（挂钩 win32u 记录它调用的内核入口）：正常取得时按交回的 3 排 GPU 等待、按 4 发信号、按 4 释放；`AcquireSync` 回 `WAIT_ABANDONED`（`0x80`）之后不排任何等待，`ReleaseSync` 回 `DXGI_ERROR_INVALID_CALL`（`0x887A0001`），既不发信号也不调 `D3DKMTReleaseKeyedMutex2`。之后每一次 `AcquireSync` 都同样回 `0x80`，`ReleaseSync` 都回 `0x887A0001`。电脑实测；开发板未测 [推断]，由探针 `s_km_holder_exit` 的 `d3d11_acq_hr`、`d3d11_rel_hr` 记录。

DXGI 文档对这一情形的要求是重建："The shared surface and keyed mutex are no longer in a consistent state. If AcquireSync returns this value, you should release and recreate both the keyed mutex and the shared surface." [参考: ext-src/ms-keyed-mutex-docs/nf-dxgi-idxgikeyedmutex-acquiresync.md:84-85]。

因此遗弃一段的取得按"没有取得"处理，与 D3D11 运行时相同：交回的值不是同步对象的当前值，按它等待或发信号都没有依据；释放也没有可恢复的东西。提交的返回码见[设计](design.md#失败路径)。

释放的返回状态按下表处理：

| 状态 | 值 | 本模块的处理 |
|---|---|---|
| `STATUS_SUCCESS` | `0x00000000` | 已释放 |
| 遗弃一段（开发板实测 `STATUS_ABANDONED`） | `0x00000080`～`0x000000BF` | 已释放，写一行警告（内存、键、状态原值、取得与释放用的 `FenceValue`、累计次数） |
| `STATUS_DEVICE_REMOVED` | `0xC00002B6` | 设备移除，提交返回 `VK_ERROR_DEVICE_LOST` |
| 其余成功类非 0 状态（`STATUS_USER_APC`、`STATUS_ALERTED`、`STATUS_TIMEOUT`、`STATUS_PENDING` 等） | 例如 `0x000000C0`、`0x00000101`、`0x00000102`、`0x00000103` | 没有释放，按失败处理：kmod 写一行原因（含 `nt=0x…`），本进程仍持有；提交返回 `VK_ERROR_DEVICE_LOST`（工作已经提交） |
| 其余失败类 | — | 同上一行 |

只把遗弃一段视为已释放，依据是头文件对这一段的说明："The success status codes 128 - 191 are reserved for wait completion status with an abandoned mutant object." [SDK: shared/ntstatus.h:214-218]。`STATUS_ABANDONED` 只报告这把互斥曾被遗弃，与 Win32 互斥对象返回 `WAIT_ABANDONED` 时调用方已取得所有权的约定一致 [推断]。成功类状态不都表示操作已完成：`STATUS_PENDING` 的原文是 "The operation that was requested is pending completion." [SDK: shared/ntstatus.h:293]，`STATUS_TIMEOUT`、`STATUS_USER_APC`、`STATUS_ALERTED` 表示等待没有完成。释放返回这些状态时不能断定互斥已经放开，按失败处理，持有状态写回，回设备丢失。本模块只在撤回或提交之后释放自己取得的键时会收到遗弃一段的释放状态（取得之后另一方遗弃了互斥）；遗弃一段的取得不释放。

取得交回的 `FenceValue` 按文档是同步对象的当前值 [SDK: shared/d3dkmthk.h:4696-4706]，只对 `STATUS_SUCCESS` 成立：遗弃之后交回的 0 不是当前值（见上文）。遗弃前后的读数由 `vkinterop -ext d3d11` 的事实记录项 `km_abandon_fact` 记录（见 [testing.md](testing.md)）。

`vkQueueSubmit` 的成功码只有 `VK_SUCCESS`，错误码只有 `VK_ERROR_OUT_OF_HOST_MEMORY`、`VK_ERROR_OUT_OF_DEVICE_MEMORY`、`VK_ERROR_DEVICE_LOST`、`VK_ERROR_UNKNOWN` 与 `VK_ERROR_VALIDATION_FAILED` [参考: ext-src/vulkan-docs/xml/vk.xml:14908、18318]；键控互斥一节没有定义取得超时的返回码 [参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:2873-2925]。`VK_TIMEOUT` 不在其中，应用会把它当作提交成功，因此取得超时返回 `VK_ERROR_UNKNOWN`。

返回 `VK_ERROR_DEVICE_LOST` 之后逻辑设备即视为丢失，`vkWaitForFences` 等无限等待的命令在设备丢失时必须在有限时间内返回 [参考: ext-src/vulkan-docs/chapters/devsandqueues.adoc:3449-3450、3496-3504]。Vulkan 运行时的 `vk_common_WaitForFences` 只在 `vk_device_is_lost` 为真时提前返回 [参考: ext-src/mesa-main/src/vulkan/runtime/vk_fence.c:250-292]，而应用的 `VkFence` 挂在这次调用的最后一段上，已提交一段之后的失败可能使那一段没有提交。因此本模块回 `VK_ERROR_DEVICE_LOST` 之前都先 `vk_queue_set_lost`，不置丢失时应用按 `UINT64_MAX` 等这个 `VkFence` 会一直等下去。

键控互斥一节不禁止同一次调用里前一项按键 K1 释放、后一项按另一个键 K2 取得同一内存对象（D3D 一侧在两项之间按 K1 取得、按 K2 释放）[参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:2873-2925]。后一项的取得要等 D3D 一侧释放 K2，只能在前一项的释放之后做，不能在提交任何一项之前取得。本模块把调用在后一项之前切成新的阶段：前一个阶段按正常次序取得、提交、信号与释放，后一个阶段开始时再取得；后一个阶段的失败（含取得超时）发生在前一个阶段已提交之后，返回 `VK_ERROR_DEVICE_LOST`。切分写一行说明（`… so the call is split before submit … (phase …)`）。

### KMT 导入的键控互斥

全局句柄的打开没有这两个出参。D3D12 运行时按全局句柄打开同类资源时，从运行时私有数据里取两个全局句柄另外打开：旧式描述与 D3D11 描述的偏移 0x1C 非 0 时，以 0x20 调 `D3DKMTOpenKeyedMutex2`、以 0x24 调 `D3DKMTOpenSynchronizationObject`（`D3D12Core.dll` 的 `CDevice::QueryAndOpenSharedResource` 反汇编）。开发板实测：D3D11 建的带键控互斥的 KMT 纹理运行时私有数据 104 字节，偏移 28 为 1，偏移 32、36 的两个值分别被这两个入口打开成功。

本模块按同样的读法打开（`pan_wddm_rt_priv_keyed_mutex`），按系统 D3D12 运行时的版本分三档处理（三档的划分见[运行时私有数据的版本](#运行时私有数据的版本)）：

- 核实版本：块合格时打开两个句柄；两次打开任一失败，或传输层缺 `D3DKMTOpenKeyedMutex2` 入口时，导入失败。
- 同族修订号（与表内一行只差修订号）：先查块，块不合格按下面"块不合格"处理；块合格时同样打开，首次写一行 `keyed mutex handles are read from the runtime private data of an unverified revision (…): unverified revision, structure check passed`。打开失败或传输层缺入口时不判导入失败，降级为不带键控互斥导入，原因记作版本未核实，失败行末尾接 `; the runtime revision is not verified, so the resource is imported without a keyed mutex`。同族的处理不比表外差：表外本来就是"导入成功、不带键控互斥"。
- 表外或读不到版本：不按运行时私有数据打开，写一行原因（全局句柄、运行时私有数据长度、版本或读不到的那一步），内存仍然导入。

块长度不合格、或标了键控互斥而句柄为 0 时同样按不带键控互斥导入。

没有打开的原因记在导入的 BO 上（`pan_wddm_kmod_bo_keyed_mutex_skip`），之后带键控互斥的提交按它写拒绝行，三种原因写法不同：

- 资源本来不带键控互斥：`the shared resource was not created with a keyed mutex`。
- 系统运行时版本不在表内，或同族修订号上打开失败而降级：`the shared resource has a keyed mutex, but the import did not open it because the version of the system D3D12 runtime is not in the verified table …`。
- 块不合格：`the shared resource marks a keyed mutex, but the import did not open it because the runtime private data that carries its handles is malformed …`。

## 运行时私有数据的版本

运行时私有数据（`D3DKMT_CREATEALLOCATION.pPrivateRuntimeData`）的格式没有公开文档，本模块的读法与写法取自开发板上的 D3D12 运行时的反汇编（`pan_wddm_rt_priv.h` 的文件头注）。系统运行时的版本分三档（`pan_wddm_rt_priv_runtime_class`）：

- 核实版本（`VERIFIED`）：`VS_FIXEDFILEINFO` 的 `dwFileVersionMS` 与 `dwFileVersionLS` 与版本表一行精确相同（`pan_wddm_rt_priv_runtime_known` 在同一张表上精确匹配）。一行进表的条件是：读法按这一份运行时反汇编，且这一份运行时自建的共享对象的运行时私有数据原文已与本驱动的打包逐双字比对过（样本库 `pan_wddm_rt_priv_samples.h`，见下面的证据表）。
- 同族修订号（`SAME_FAMILY`）：不在表内，但有一行 `ms` 相同、`ls` 的高 16 位（构建号）相同，只差低 16 位的修订号（例如 9457 变为 9458）。累积更新只换修订号，结构上同族；读、写之前另凭结构把关（导出见下面"同族修订号时"，导入见上一节）。
- 表外（`UNKNOWN`）：构建号或主版本不同（Agility 运行时、另一个系统构建），或版本读不到。
- 导出可共享分配与按全局句柄导入的进程核对系统运行时：`GetSystemDirectoryW` 下的 `D3D12Core.dll`，32 位进程经文件系统重定向读到 `SysWOW64` 的那一份。写运行时私有数据的进程不知道打开方装载哪一份运行时，因此按系统运行时核。
- 两种位数的系统运行时版本可能不同（开发板实测：`System32` 10.0.26100.9457，`SysWOW64` 10.0.26100.9278，见下表）。导出方与打开方位数不同时，导出方核的那一份不是打开方装载的那一份：64 位导出方核的一份在表内，按原样写，32 位的 D3D12 打开方装载的却是表外的一份；32 位导出方核 `SysWOW64` 那一份，表外时不写，64 位打开方即使装载表内的一份也打不开。导出时不知道打开方的位数，本模块不按猜测取舍，仍按与本进程位数相同的那一份核；原因行写明本进程的位数与核的那一份，并写出另一种位数的那一份（64 位进程读 `GetSystemWow64DirectoryW` 下的，WOW64 下的 32 位进程读 Windows 目录下 `Sysnative` 的）的路径与版本、是否在表内。D3D12 打开方另写本进程装载的那一份（见下面最后一条）。
- 版本按数据文件映射后读版本资源（`LoadLibraryExW` 带 `LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE`，`VerQueryValueW` 取 `"\\"`），不用 `GetFileVersionInfoW`：清单里没有声明支持 Windows 10 的进程用 `GetFileVersionInfoW` 或 `GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL)` 读系统文件时，主版本号交回 6.2（电脑实测：`System32\D3D12Core.dll` 读成 `6.2.26100.9818`，`ms=0x00060002`；读版本资源与 PowerShell 的 `FileVersionRaw` 都是 `10.0.26100.9818`）。
- 版本在需要时读（导出时、按全局句柄导入带键控互斥的资源时），调用点不持锁。读到版本，或得到不会随时间改变的结果（文件不存在、文件没有版本资源、版本资源签名不对、系统没有另一种位数）时进程内缓存；其余失败（内存不足、模块尚未装载、系统调用的瞬时失败）不缓存，下一次需要时重读。读取在一把锁里进行，几个线程同时第一次需要时只读一次。
- D3D12 打开方按本进程装载的 `D3D12Core.dll`（`GetModuleHandleW`、`GetModuleFileNameW`，读已映射模块的版本资源，不读文件）写一行版本，只记录，不改变打开的结果。

| 运行时 | `ms` | `ls` | 族（`ms`、`ls >> 16`） | 进表 | 依据 |
|---|---|---|---|---|---|
| ARM64X `System32\D3D12Core.dll` 10.0.26100.9457 | `0x000A0000` | `0x65F424F1` | 10.0.26100 | 是 | 读法按它反汇编；开发板实测 ARM64 与 x64 进程装载同一份，D3D12 自建对象的原文已比对（样本库六份） |
| x86 `SysWOW64\D3D12Core.dll` 10.0.26100.9278 | `0x000A0000` | `0x65F4243E` | 10.0.26100 | 否，与上一行同族 | 开发板实测版本；没有取到它自建对象的原文（判据 `VK-DEV-W32X:rt-priv` 取） |
| Agility 运行时 1.620.2.0（驱动包随 `d3d12probe-agility.exe` 发布） | `0x0001026C` | `0x00020000` | 1.620 | 否，表外 | 同上 |

核实版本时，导出照写运行时私有数据，按全局句柄导入照读键控互斥的两个句柄。

同族修订号时：

- 导出：只在本进程已有"活数据"证明打包与这一份运行时一致时写。证据来自按 NT 句柄导入 D3D12 自建的共享对象：导入成功之后，拿资源级私有数据里的描述块打包，与同一分配的运行时私有数据原文按比对规则逐双字比（`pan_wddm_rt_priv_compare`），写一行 `runtime private data compare: D3D12-created <buffer|texture> … class=<verified|same-family> result=<equal|different> compared=<n>`。本进程第一个可比的对象定结论（`pan_wddm_rt_family_record`，先到先得，之后不翻），结论记在 `pan_wddm_rt_version.c`。结论为"一致"且记下的版本与本次核的系统运行时相同时写，首次写一行 `shared allocations get D3D12 runtime private data for an unverified revision: … compared equal (<n> dwords)`；其余情形（还没有比过、比出不同、比过的是另一份运行时）按表外不写，原因行在同族原因之后写明是哪一种。
- 按全局句柄导入：见上一节。
- 已知局限：结论只在进程内，Vulkan 导出方要先在同一进程里导入过一个 D3D12 自建的共享对象；只导出不导入的进程在同族修订号上与表外相同。

表外或读不到版本时：

- 导出：不写运行时私有数据，分配仍然建出、导出仍然成功；写一行原因（分配大小、`D3D12Core.dll` 的路径与版本或读不到的那一步、`not in the verified table`、本进程位数与另一种位数的那一份（另一种位数那一份按三档写 `in the verified table`、`same family, revision not verified` 或 `not in the verified table`）、受影响的能力）。D3D12 按 `ID3D12Heap` 打开这块内存回 `E_NOINTERFACE`，按 `ID3D12Resource` 打开得到空描述，与没有这份数据时相同；Vulkan 之间的导入只读资源级私有数据，不受影响。
- 按全局句柄导入：见上一节。

后果：系统的累积更新替换 `D3D12Core.dll` 之后（修订号变化，例如 9457 变为 9458），新版本落在同族一档：按全局句柄导入的键控互斥照常打开（凭块结构把关，打开失败降级为不带键控互斥导入）；Vulkan 导出给 D3D12 打开成堆或资源，在本进程比对一致之后照写，此前降级（D3D12 打开回 `E_NOINTERFACE` 或空描述）。构建号变化（另一个系统构建）或 Agility 运行时落在表外，两项能力都降级；Vulkan 之间的互通、按 NT 句柄导入的键控互斥不受影响。每种降级在日志里写一行原因（首次出现时），行内有新的版本号。开发板 Windows 更新之后跑一次判据 `VK-DEV-W32X:rt-priv` 取样，比对一致后把新版本的样本加进样本库、把版本加进表。

## 系统约定证据表

本模块依赖的、由系统组件决定的约定。"已核实的版本"一列写在哪一份系统组件上核过；没有开发板读数的写"推断"。

| 约定 | 内容 | 出处 | 已核实的版本 | 依赖它的能力 | 版本不认识时 |
|---|---|---|---|---|---|
| 运行时私有数据的块格式 | 块以 uint32 长度、uint32 类型开头；类型 4 是 D3D11 资源描述，类型 6 子类型 0 是堆，其余类型 6 是资源；拷进 0x118 字节的 `SKernelOwnedData` | `D3D12Core.dll` 的 `CDevice::QueryAndOpenSharedResource` 反汇编 | ARM64X 10.0.26100.9457 | D3D12 按堆或资源打开 Vulkan 导出的内存 | 同族修订号：本进程比对一致后写，否则不写；表外：不写；都写原因 |
| 打开成堆还是资源 | 有堆块时建堆；资源块末尾内部资源标志 0x2 置位时交回 `ID3D12Heap`，否则交回偏移 0 的资源 | `CDevice::OpenResourceAndHeapImpl` 反汇编；开发板实测 D3D12 自建的堆该位为 2、提交缓冲与提交纹理为 0，`vk_export_to_d3d12` 与 `vk_export_image_to_d3d12` 通过 | 同上 | 同上 | 同上（与上一行同一次写） |
| D3D12 自建共享对象的运行时私有数据 | 280 字节，三块依次排列，即 `SKernelOwnedData` 原样 | `NDXGI::CDevice::AllocateCB_0022` 反汇编；开发板实测 12 类对象（堆、提交缓冲、六种二维纹理、三种深度纹理、BC1 纹理）各 280 字节；电脑实测 10.0.26100.9818 的 x64 与 x86 进程堆、提交缓冲与 64×64 纹理各 280 字节 | 同上（ARM64 与 x64 进程） | 打包的单测输入（样本库）；同族修订号上的活数据比对 | 同族修订号：照样比对，结论只在本进程 |
| 打包与原文的比对 | 堆、提交缓冲与 64×64 `R8G8B8A8_UNORM` 提交纹理三份原文与本驱动按同一对象的描述块打包的结果逐双字比，按类比的个数：缓冲类（堆与提交缓冲）39 个，纹理类 38 个；全部相同。不比的与按类有意不同的双字只写在 `pan_wddm_rt_priv.h` 的规则表（`pan_wddm_rt_priv_cmp_skip`、`pan_wddm_rt_priv_cmp_own`），说明见下一段 | 单测 `pan_wddm_rt_priv` 的样本一节，输入是样本库 `pan_wddm_rt_priv_samples.h` 的开发板实测原文；旁证：电脑 10.0.26100.9818 的 x64 与 x86 进程、四个硬件适配器同建法的三类对象按同一规则全部相同 | 同上 | 运行时私有数据的写法；同族修订号的导出 | 同族修订号：运行时同一规则比活数据（`pan_wddm_rt_priv_compare`） |
| KMT 键控互斥的两个全局句柄 | 旧式描述与 D3D11 描述的偏移 0x1C 为"带键控互斥"，0x20、0x24 为键控互斥与同步对象的全局句柄 | `CDevice::QueryAndOpenSharedResource` 反汇编；开发板实测 104 字节、偏移 28 为 1，两个句柄打开成功 | 读方同上；写方 `d3d11.dll` 10.0.26100.9457（开发板实测版本） | KMT 导入的键控互斥 | 同族修订号：块合格时打开，打开失败降级为不带键控互斥导入；表外：不打开；都在提交时写原因 |
| 带渲染目标的小纹理的对齐 | 运行时按资源块的 `Alignment` 调 `pfnCheckResourceAllocationInfo`；带渲染目标或深度模板的二维纹理本驱动写 0（缺省 64 KiB），答复可能大于分配 | 推断。旁证（开发板实测）：不带渲染目标的 Vulkan 导出 BC1 与 `R8G8B8A8_SRGB` 64×64 交来 `AlignmentRestriction=4096`，驱动回答 4096 与 20480，打开成功；D3D12 自建的带渲染目标的 64×64 与 16×16 纹理按 65536 建、打开成功。Vulkan 导出带颜色附件用途的小图像给 D3D12 的读数没有取到 | — | 导出带颜色附件用途的图像给 D3D12 | — |
| 足迹物理尺寸的单位 | `PhysicalWidth/Height` 为按块对齐的纹素数，不是块数 | 开发板实测：62×62 的 BC1 交 `physical=64x64`，第 1 级 30×30 交 32×32，第 5 级 2×2 交 4×4；没有出现 `PLACED_VIRTUAL` | ARM64X 10.0.26100.9457（ARM64 与 x64 进程） | D3D12 块压缩拷贝 | — |
| 打开入口的拒绝码 | `pfnOpenHeapAndResource` 只有回 `E_OUTOFMEMORY` 时原样交回应用、设备不移除；`E_INVALIDARG` 在内的其余失败码使运行时以 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`（0x887A0020）移除设备 | `CResource::FinalConstruct` 把返回值交 `CDevice::ProcessDriverErrors`（依据反汇编）；开发板实测回 `E_OUTOFMEMORY` 时应用得 `0x8007000e`，打开方与创建方的设备都不移除 | ARM64X 10.0.26100.9457；`E_INVALIDARG` 一支没有开发板读数 | D3D12 打开失败时应用看到的码 | — |
| DDI 堆标志 0x80 | 运行时给提交资源的隐含堆带 `0115_IMPLICIT`（0x80） | [SDK: um/d3d12umddi.h 的 `0115_IMPLICIT` 位]；开发板实测 `0xa6` | 同上 | 打开 D3D12 提交资源 | — |
| `AllowFenceRewind` | `ID3D12Fence::Signal` 每次都带：`CFence::Signal` 把 `Flags` 置为 0x4、不读当前值；带这一位时系统无条件把栅栏置成要发的值，已执行的值也会倒回。本驱动只在当前值小于要发的值、且要发的值不大于已排队最大值时带 | `CFence::Signal` 反汇编（ARM64X 版与 x86 版各一份）；电脑实测（Intel UHD Graphics 770）带标志的 CPU 与 GPU 信号都会倒回已执行的值 | ARM64X 10.0.26100.9457、x86 10.0.26100.9278 | 主机信号小于已排队值 | — |
| 硬件调度下的键控互斥同步对象 | 硬件调度打开时，键控互斥的同步对象仍不接受 CPU 信号与 CPU 等待（`0xc000000d`），提交路径拒绝它（不是监视栅栏，排不进硬件队列）；本驱动在硬件调度打开时不报 `VK_KHR_win32_keyed_mutex` | 开发板实测（见[硬件调度下的键控互斥](#硬件调度下的键控互斥)）；同步对象的类型没有直接读出 | 开发板系统 26100.9457 | 硬件调度时的键控互斥 | — |

打包与原文的比对不比、或有意不同的双字：

- 不比：旧式描述块里除长度、类型、0x1C、0x28、0x30 以外的双字。有堆块时运行时只用 0x1C、0x28、0x30；类型 0 时它只拷前 0x38 字节。开发板原文里这些位置是进程地址与栈上残留（ARM64 进程的堆一份在 0x34 起是一段 UTF-16 串），两个进程不同。
- 不比：结构的对齐填充，共 7 个。堆块与资源块的 0x0C；堆块的 0x2C（`D3D12_HEAP_PROPERTIES` 与 `Alignment` 之间）；堆块的 0x3C（`D3D12_HEAP_DESC` 的尾部填充：自 0x10 起 44 字节按 `UINT64` 对齐到 48，`Flags` 之后的 4 字节，即整份的 0xA4）；资源块的 0x14（`Dimension` 与 `Alignment` 之间）；两块末尾内部标志之后的 4 字节 [SDK: um/d3d12.h 的 `D3D12_HEAP_DESC` 与 `D3D12_RESOURCE_DESC1`]。开发板两个进程不同的双字全部落在这两类里。运行时不清填充：开发板六份样本的 0xA4 碰巧都是 0，电脑 10.0.26100.9818 同建法的堆与缓冲是 1（x64）与 `0x00ffffff`（x86），同一进程里各适配器也不一样。
- 有意不同：堆块的 API 堆标志。运行时记应用给的"不允许"位（`ALLOW_ONLY_BUFFERS` 的堆与提交缓冲 `0xC1`，提交纹理 `0x45`，带渲染目标的提交纹理 `0x85`），交给 D3D12 用户态驱动的 DDI 堆标志却是三类都允许（`0x26`，提交资源 `0xA6`），描述块里没有这些位；本驱动的导出三类都允许，写 `SHARED`（`0x1`）。
- 有意不同：内部堆标志。运行时写 `0x2`（堆）与 `0x10000102`（提交资源）；`0x2` 是读方按旧式描述块 0x28 另加的那一位，`0x100` 的含义没有查明。本驱动只写隐含堆位 `0x10000000`（专用于二维纹理时），开发板实测堆与纹理都能打开。
- 有意不同：提交缓冲的内部资源标志。运行时写 0（交回资源）；本驱动的缓冲描述块是导出的整块内存，写 `0x2`（交回堆）。
- 有意不同：提交纹理的 `Alignment` 与 `Layout`。运行时记解析后的 65536；本驱动写资源描述的 `Alignment`，这份描述块的布局是 `ROW_MAJOR`，不满足 4 KiB 小资源对齐的布局条件（见[4 KiB 小资源对齐的条件](#4-kib-小资源对齐的条件)），写 0。描述块记的是 DDI 的 `Layout`：D3D12 用户态驱动收到的是 `ROW_MAJOR`（1），运行时私有数据记 API 的 `UNKNOWN`（0）；本驱动导出的纹理描述块记 `UNDEFINED`，打包得 `UNKNOWN`。

开发板上 D3D12 自建的 12 类对象的旧式描述块都是类型 0，带渲染目标的纹理在类型 0 时也写宽、高、格式与层数。本驱动对单采样、非深度模板的二维纹理写类型 4 的 D3D11 描述（排法取自 D3D11 建的共享纹理），这一支与 D3D12 自建的对象没有可比的原文。

## GetCopyableFootprints 对无效描述的回答

- `pTotalBytes`："If *pResourceDesc* is invalid, then the value of *pTotalBytes* is set to **UINT64_MAX**." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12device-getcopyablefootprints.md:115]
- 结果与适配器无关："are GPU adapter-agnostic"（同文件第 122 行）。因此电脑上任一 D3D12 设备（WARP 即可）对同一份描述给出的结论，与开发板上相同（电脑是 x64，开发板是 ARM64，系统版本号相同）`[推断]`。
- 电脑上 WARP 实测（Windows 11 IoT 企业版 LTSC 2024 10.0.26100，`D3D12Core.dll`、`d3d12.dll`、`d3d10warp.dll` 10.0.26100.9818）：描述无效时，运行时除总数外，把足迹、行数与行字节数组也整个填成 0xFF（`Offset` 与行字节为 `0xffffffffffffffff`，宽、高、行距与行数为 `0xffffffff`），不保留调用前的值。
- 参考实现：vkd3d-proton 的 `d3d12_device_GetCopyableFootprints1` 先把三个数组 `memset` 成 0xff，再调 `d3d12_resource_validate_desc`，失败即把总数置为 `~0` [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:8351、8374、8392]。

## 4 KiB 小资源对齐的条件

`D3D12_RESOURCE_DESC` 的 `Alignment` 只能取 0、4 KiB、64 KiB 或 4 MiB。4 KiB 的条件 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_resource_desc.md:170-178]：

- 布局、采样与用途："Textures with UNKNOWN layout without MSAA and without render-target nor depth-stencil flags may be created with 4KB Alignment (again, passing the small size restriction)."
- 大小："Applications can create smaller aligned resources when the estimated size of the most-detailed mip level is a total of the larger alignment restriction or less." 以及 "If the number of tiles is equal to or less than 16, then the application can create a 4KB aligned resource."：16 个 4 KiB 的块即 64 KiB，按最细一级估计，层数与级数不计入（"a mipped tex2d array of any array size and any number of mip levels can be 4KB, as long as the width and height are small enough"）。
- vkd3d-proton 按同一条件判定：`d3d12_resource_supports_small_resource_alignment` 把 `Width × Height × 块字节 ÷ 块面积` 与 64 KiB 比，注释写 "Windows uses the slice size to determine small alignment eligibility. DepthOrArraySize is ignored."；`d3d12_resource_validate_texture_alignment` 在 `Alignment` 小于 64 KiB 而不满足该条件时判描述无效 [参考: ext-src/vkd3d-proton/libs/vkd3d/resource.c:3075-3092、3117-3159]。

电脑上 WARP 实测的 `GetCopyableFootprints` 总数（二维纹理、`R8G8B8A8_UNORM`、`FirstSubresource=0`、`NumSubresources` 为级数乘层数；未写出的字段为 `SampleDesc={1,0}`、`Layout=UNKNOWN`、`Flags=0`）：

| 描述 | `Alignment` | 总数 |
|---|---|---|
| 256x256、1 层、7 级 | 0 | 359184 |
| 256x256、1 层、7 级 | 4096 | `0xffffffffffffffff` |
| 256x256、1 层、7 级 | 65536 | 359184 |
| 64x64、4 层、1 级 | 0 | 65536 |
| 64x64、4 层、1 级 | 4096 | 65536 |
| 128x128、1 层、1 级（第 0 级正好 64 KiB） | 4096 | 65536 |
| 256x256、1 层、1 级 | 4096 | `0xffffffffffffffff` |
| 256x256、1 层、7 级，`SampleDesc.Count=0` | 0 | `0xffffffffffffffff` |
| 256x256、1 层、7 级，`Layout=ROW_MAJOR` | 0 | `0xffffffffffffffff` |
| 64x64、4 层、1 级，`SampleDesc.Count=0` | 0 | `0xffffffffffffffff` |
| 64x64、4 层、1 级，`Layout=ROW_MAJOR` | 0 | `0xffffffffffffffff` |

读法：无效的只是"4 KiB 且第 0 级超过 64 KiB"一类，与级数无关（单级的 256x256 同样无效）；边界取"不超过"。

## 打开共享栅栏的标志

`D3DKMTOpenSyncObjectFromNtHandle2` 打开一个 NT 句柄上的同步对象。`Flags.NoGPUAccess` 必须与建侧一致：

- 建侧带 `NoGPUAccess=1` 时，对象不取 GPU 虚拟地址，等与信号一律经上下文的包式调用。
- 建侧带 GPU 地址时，按 `NoGPUAccess=1` 打开返回 `STATUS_INVALID_PARAMETER`（`0xc000000d`）；按 `NoGPUAccess=0` 打开成功，并交回 CPU 只读映射与 GPU 地址。

[SDK: shared/d3dkmthk.h:1695-1715]、[SDK: shared/d3dukmdt.h:1790-1793]

开发板实测：D3D12 建的共享栅栏按 `NoGPUAccess=1` 打开成功（`open_nt=0x00000000 hSyncObject=0xc0002180`），按 `NoGPUAccess=0` 返回 `0xc000000d`。D3D11 建的同一种对象按哪种标志打开，开发板上未确认。

本驱动自己建的栅栏两侧都是 `NoGPUAccess=1`。打开方先按 `=1` 试，被拒再按 `=0` 试一次，两次都失败才写原因。

## 同时访问

D3D11 一侧把共享资源当作 D3D12 的 `simultaneous_access` 对象，两侧的读写由应用按规范同步 [参考: ext-src/DirectX-Specs/d3d/ResourceHeaps.md:1856]。本模块导入后不做额外的主机侧同步。

## 格式与共享的对应

D3D12 的共享资源兼容档决定哪些格式能跨 API 共享，运行时自己回答 `SharedResourceCompatibilityTier`，DDI 里没有对应能力项。档 0 的八种颜色格式、档 1 的八种无类型母格式、档 2 的 `NV12`、档 3 的 `R11G11B10_FLOAT` 见 [D3D12 共享堆与资源的平台规则](../../../d3d12/sharing/shared-resources/platform.md#跨%20API%20的格式集合)。开发板实测的探针回答 `compat_tier=2`。

本模块的格式族表按 `dxgiformat.h` 的取值写成数据，比 D3D12 一侧的兼容档宽：族表收全部颜色格式、块压缩格式与无类型母格式，深度与视频格式整组排除。

## 开发板实测值

### 两级私有数据

- D3D 用户态驱动建的共享纹理：资源级 56 字节（只有 `RKG_SURF_PRIV` 头部），分配级 48 字节，运行时私有数据 104 字节。
- D3D12 建的共享堆与纹理：资源级为头部加描述块，分配级 48 字节，运行时私有数据 280 字节。现行描述块第 2 版 152 字节，资源级共 208 字节；开发板读数取自第 1 版（144 字节、共 200 字节），下面两条的字段取值两版相同。
- 共享堆的描述块：`desc_flags=0x1 desc_modifier=0x0`，分配级 `alloc_ver=2 alloc_flags=0x1 alloc_size=262144`。`desc_flags` 的位 0 是 `HAS_RESOURCE`，探针先在堆上放置了缓冲。
- 共享纹理的描述块：渲染目标 `desc_flags=0x7`（`HAS_RESOURCE`、`CROSS_API`、`HEAD_VALID`），UAV 同为 `0x7`；`surf_magic=0x544b4752 surf_ver=1 pitch=1024 format=28 mips=1 array=1 modifier=0x0`。

### 格式与行距

D3D 用户态驱动建 64×64 共享纹理，各格式的行距都按 256 字节对齐：

| 格式 | DXGI | 行距 | 分配大小 | 导入结果 |
|---|---|---|---|---|
| `R8G8B8A8_UNORM` | 28 | 256 | 16384 | 成功 |
| `R8G8B8A8_SRGB` | 29 | 256 | 16384 | 成功 |
| `R8G8B8A8_TYPELESS` | 27 | 256 | 16384 | 按 `VK_FORMAT_R8G8B8A8_UINT` 导入成功 |
| `B8G8R8A8_SRGB` | 91 | 256 | 16384 | 成功 |
| `R10G10B10A2_UNORM` | 24 | 256 | 16384 | 成功 |
| `R16G16B16A16_FLOAT` | 10 | 512 | 32768 | 成功 |
| `R32G32B32A32_FLOAT` | 2 | 1024 | 65536 | 成功 |
| `R16_UINT` | 57 | 256 | 16384 | 成功 |
| `R8_UNORM` | 61 | 256 | 16384 | 成功 |
| 256×256 `R8G8B8A8_UNORM`，7 级 mip | 28 | 1024 | 352256 | 成功 |
| `D16_UNORM`、`D32_FLOAT` | 55、40 | — | — | D3D 用户态驱动拒绝创建带 `DEPTH_STENCIL` 的共享纹理 |

共享纹理的内存大小：1920×1061 的图像要 8151040 字节，请求字节数是 7680 × 1061 = 8148480，按 4 KiB 页取整后是 8151040。导入按页比较，请求字节数小于图像需求是正常现象。

### 共享栅栏的打开

| 建侧 | 打开标志 | 返回码 | `hSyncObject` |
|---|---|---|---|
| D3D12 共享栅栏 | `NoGPUAccess=1` | `0x00000000` | `0xc0002180` |
| D3D12 共享栅栏 | `NoGPUAccess=0` | `0xc000000d` | `0x0` |

### 键控互斥

- NT 句柄打开：`open_nt=0x00000000 hResource=0xc00013c0 hKeyedMutex=0xc0001440 hSyncObject=0x80002f40`，取得键 0 交回 `FenceValue=1`。
- 对 `hSyncObject` 的 CPU 等待返回 `0xc000000d`；不带私有数据释放之后 D3D11 一侧 `AcquireSync(1)` 返回 `0x00000000`。
- 带私有数据的取得：4 字节返回 `0x00000000`，内容为全 0；原样交回后 D3D11 一侧同样取得成功。
- 全局句柄打开：`NumAllocations=1`，资源级 56 字节、分配级 48 字节、运行时私有数据 104 字节；`D3DKMTOpenResource2` 不交回两个键控互斥句柄。
- 硬件调度打开：NT 句柄打开取得键 0 交回 `FenceValue=2`，对 `hSyncObject` 的 CPU 信号返回 `0xc000000d`；另一次打开 `F=1`，CPU 等待返回 `0xc000000d`。驱动照报扩展时，键控互斥三项用例（NT、KMT、超时）在提交时被拒（`vk_submit=VK_ERROR_UNKNOWN`），内核驱动日志没有监视栅栏信号的记录。ARM64 与 x64 相同。本模块据此在硬件调度打开时不报这个扩展。
- 持有方退出：子进程取得键 0 后不释放即结束，父进程取得键 0 回 `0x00000080`、交回 `FenceValue=0`，随后按键 0、`FenceValue=1` 释放回 `0x00000080`。ARM64 与 x64 相同。
