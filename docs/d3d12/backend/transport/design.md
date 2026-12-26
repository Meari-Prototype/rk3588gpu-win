# D3D12 回调传输的设计

本文件写 D3D12 的传输怎样叠在回调传输之上：每个入口走哪张回调表（路由表）、核心层一侧各项调哪一个回调、核心层回调的四个版本、运行时命令队列句柄从哪里来、锁、建设备与拆除的次序，以及当前实现受哪些限制。检查命令与验证记录见 [testing.md](testing.md)，上板才查得清的事实见 [platform.md](platform.md)。

## 概述

kmod 后端的内核调用全部经函数表 `struct pan_wddm_xport`（`pan_wddm_xport.h`）。这份表有四张实例：前三张各自独立地取内核调用，第四张叠在回调传输之上。

| 实例 | 内核调用的来源 | 使用者 |
|---|---|---|
| KMT 传输 | 直调 `D3DKMT*` | Vulkan 驱动 |
| dxcore 传输 | 经 `libdxcore.so` 转发 `D3DKMT*` | Linux 来宾档 |
| 回调传输 | D3D 运行时给的 `D3DDDI_DEVICECALLBACKS` | D3D 用户态驱动 |
| D3D12 的回调传输 | 回调传输 + 核心层回调表 | D3D12 驱动 |

D3D12 运行时在建设备时给驱动两张表：设备回调表 `D3DDDI_DEVICECALLBACKS`，与 D3D10/11 是同一张；核心层回调表 `D3D12DDI_CORELAYER_DEVICECALLBACKS_XXXX`，只有 D3D12 有 `[SDK: um/d3d12umddi.h:2660、2664]`。本模块按对象归属为每个入口固定选一张表，没有开关。

## 路由表

| 入口 | 走哪张表 | 首参 |
|---|---|---|
| 建上下文、拆上下文 | 核心层 | 运行时命令队列句柄：建时取区段登记的句柄，拆时取按组 id 记下的句柄 |
| 建硬件队列 | 核心层 `pfnCreateHwQueueCb`（`0050` 版起）；协商版本没有这一项或表项为 NULL 时设备回调表，写一行原因 | 运行时命令队列句柄：该上下文按组 id 记下的句柄（设备回调表时为运行时设备句柄） |
| 建分配、拆分配 | 核心层（`0022` 版起） | 运行时设备句柄 |
| 建分页队列、拆分页队列、驻留、让出、收回 | 设备回调表 | 运行时设备句柄；分页队列在调用方的结构里 |
| 拆硬件队列 | 核心层 `pfnCreateHwQueueCb` 建出的队列：拆入口直接返回成功、不转发 `pfnDestroyHwQueueCb`（核心层建的队列归运行时管生命周期）；`pfnCreateHwQueueCb` 缺失时经设备回调表建的旧式回落队列仍真拆 | 核心层队列不调回调；旧式回落队列为运行时设备句柄 |
| 经硬件队列提交、硬件队列上的等与信号 | 设备回调表 | 运行时设备句柄 |
| 查询适配器信息、CPU 映射与解锁、GPU 地址映射与释放、GPU VA 预留、页表更新、同步对象的建与毁、CPU 与 GPU 侧的等与信号、Escape、提交 | 设备回调表（原样转给回调传输） | 运行时设备句柄（Escape 与查询适配器信息是运行时适配器句柄） |

分工的依据是微软 D3D12 计算示例的对象归属：

- 绑定运行时命令队列的对象经核心层回调建，首参是运行时命令队列句柄 `[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandQueueGpuVa.cpp:32]`。核心层回调表中建拆上下文与建硬件队列的首参类型都是 `D3D12DDI_HRTCOMMANDQUEUE` `[SDK: um/d3d12umddi.h:2562-2570、7172-7175]`。运行时据此知道上下文与硬件队列属于哪条命令队列，`Signal` 与 `Wait` 才与这条队列上的提交同序。
- 驱动自有的分页队列与这个分页队列上的驻留经设备回调表，首参是运行时设备句柄 `[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Device.cpp:46、65]`、`[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Heap.cpp:100]`。应用级的驻留经核心层回调并带运行时分页队列 `[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:878]`，在本驱动里由 D3D12 前端直调，不经过本传输。

各项的具体理由：

- 建分配与拆分配走核心层：D3D12 运行时给的设备回调表里这两项为 NULL（开发板实测，见 [platform.md](platform.md)）。`0003` 版的核心层回调表没有这两项，驱动在该版本上没有建分配的途径，因此拒绝建设备。
- 分页队列、驻留、让出与收回走设备回调表：这几项在本传输里的调用者都是 kmod 对驱动自有分配的处理。参数结构里带的是 kmod 经设备回调表建的内核分页队列（`D3DDDI_MAKERESIDENT.hPagingQueue`、`D3DKMT_RECLAIMALLOCATIONS2.hPagingQueue`），驻留与收回返回的分页点也属于这个分页队列，kmod 在后续提交前在 GPU 上等它。核心层的同名项按运行时分页队列（`D3D12DDI_HRTPAGINGQUEUE`）工作 `[SDK: um/d3d12umddi.h:2542-2546]`，返回的分页点与 kmod 等待的不是同一个栅栏。本运行时的 `0062` 表里核心层建拆分页队列两项还为 NULL（开发板实测）。
- 拆硬件队列按队列的来处分两条：核心层 `pfnCreateHwQueueCb` 建出的队列由运行时管生命周期、核心层没有拆回调，拆入口直接返回成功、不转发 `pfnDestroyHwQueueCb`（转过去只会拿到 `E_INVALIDARG`，`0xC000000D`），每设备首拆写一行说明；只有核心层建队列缺失、经设备回调表建的旧式回落队列才真拆，真被拒绝时照常计数。
- 经硬件队列提交与硬件队列上的等与信号走设备回调表：核心层回调表没有这几项。
- 逐出在函数表里没有入口：kmod 不调用它，本模块也不保存这一项的指针。

## 核心层回调的四个版本

四个结构的前缀相同，只在尾部追加成员 `[SDK: um/d3d12umddi.h:2624-2653、4874-4905、7178-7218、8606-8647]`：

| 版本 | 尾部比上一版多的成员 | 本模块调用的项 |
|---|---|---|
| `0003` | —（到 `pfnOfferAllocationsCb` 为止） | 拒绝建设备：没有建分配与拆分配 |
| `0022` | `pfnAllocateCb`、`pfnDeallocateCb` | 建拆上下文、建拆分配；建硬件队列走设备回调表 |
| `0050` | `pfnCreateSchedulingGroupContextCb`、`pfnCreateSchedulingGroupContextVirtualCb`、`pfnCreateHwQueueCb` | 建拆上下文、建拆分配、建硬件队列 |
| `0062` | `pfnQueueBackgroundProcessingWorkCb` | 传输不用，由后台处理模块调用 |

- 版本由适配器报告给运行时的接口版本决定，驱动在 `D3D12DDIARG_CREATEDEVICE` 的联合体里取对应成员，并把版本号一并传给 `pan_wddm_kmod_dev_create_from_d3d12`。
- 读表按版本：建硬件队列一项只在 `0050` 版起读；`0022` 版的结构到 `pfnDeallocateCb` 为止，读后面的成员会读到表外的内存。
- 必备的四项（建拆上下文、建拆分配）任一为 NULL 时拒绝建设备；建硬件队列一项可以为 NULL，此时经设备回调表建。
- 调用的各项按头文件里的签名保存为类型化的函数指针，参数结构按头文件誊写；本模块不调的成员按 `void *` 占位，只保偏移。
- 四个版本以外的版本号一律拒绝建设备并写出取值：不知道指针在哪一版之后，读下去就越界。

## 核心层一侧各项调哪一个回调

传输入口收的是 `D3DKMT_*` 结构，回调收的是 `D3DDDICB_*` 与 `D3D12DDICB_*` 结构。

| 项 | 传输入口 | 回调 | 参数结构 | 首参 | 出参与结果 |
|---|---|---|---|---|---|
| 建上下文 | `create_context_virtual` | `pfnCreateContextVirtualCb` | `D3DDDICB_CREATECONTEXTVIRTUAL` | 区段登记的命令队列句柄 | `hContext` 登记成 32 位组 id，同时按组 id 记下命令队列句柄 |
| 拆上下文 | `destroy_context` | `pfnDestroyContextCb` | `D3DDDICB_DESTROYCONTEXT` | 按组 id 记下的命令队列句柄 | 失败码折算后返回 |
| 建硬件队列 | `create_hw_queue` | `pfnCreateHwQueueCb`（`_0050`） | `D3DDDICB_CREATEHWQUEUE` | 按组 id 记下的命令队列句柄 | 指针宽的队列句柄经出参交回；进度栅栏与它的两个地址写回调用方的结构 |
| 建分配 | `create_allocation2` | `pfnAllocateCb`（`_0022`） | `D3D12DDICB_ALLOCATE_0022` | 设备句柄 | `hAllocation` 写回调用方的分配数组 |
| 拆分配 | `destroy_allocation2` | `pfnDeallocateCb`（`_0022`） | `D3D12DDICB_DEALLOCATE_0022` | 设备句柄 | 失败码折算后返回 |

- 参数结构的来源：`D3DDDICB_CREATECONTEXTVIRTUAL`、`D3DDDICB_DESTROYCONTEXT`、`D3DDDICB_CREATEHWQUEUE` 由 `um/d3dumddi.h` 定义 `[SDK: um/d3dumddi.h:3976-3984、3696-3699、4117-4129]`；`D3D12DDICB_ALLOCATE_0022` 与 `D3D12DDICB_DEALLOCATE_0022` 由 `um/d3d12umddi.h` 定义 `[SDK: um/d3d12umddi.h:4828-4866]`。
- 分配数组不复制：调用方给的是 `D3DDDI_ALLOCATIONINFO2` 数组，核心层回调要 `D3D12DDI_ALLOCATION_INFO_0022` 数组。两份结构的字段次序与对齐相同，原数组按指针转交 `[SDK: shared/d3dukmdt.h:419-464][SDK: um/d3d12umddi.h:4828-4840]`。三处偏移（`GpuVirtualAddress`、`Priority`、`Reserved`）与总长度在编译期核对，任一处对不上时构建失败。分配信息里的标志位两组取值相同（`PRIMARY` 0x1、`STEREO` 0x2、`OVERRIDE_PRIORITY` 0x4）。
- 拆分配给出运行时资源句柄时只填 `hResource`，运行时忽略句柄表；否则按句柄表与标志拆，标志位按位搬（`SYNCHRONOUS_DESTROY` 同为 0x2）。
- 建硬件队列的 `hHwContext` 是该组 id 登记的运行时上下文句柄。建成时写一行 `hw queue <句柄> created on context <id>, runtime command queue <句柄>`。
- 拒绝时写对象、字段与取值，返回 `STATUS_INVALID_PARAMETER`，不调运行时：建分配的 `NumAllocations` 与 `pAllocationInfo2` 对不上；区段外建上下文（见"运行时命令队列句柄"）；建硬件队列时组 id 没有登记，或组句柄映射里有、记录表里没有（核心层建的队列拆入口不查组记录，句柄归运行时）。组句柄表满时返回 `STATUS_INSUFFICIENT_RESOURCES`，并用建它时的句柄把刚建的那个上下文拆掉，不在运行时侧留下半个。
- 回调返回成功却没有交出上下文句柄或队列句柄时按 `STATUS_UNSUCCESSFUL` 处理，写一行原因。
- 拆硬件队列不在核心层回调表里：核心层 `pfnCreateHwQueueCb` 建出的队列拆入口直接成功、不转发设备回调表的 `pfnDestroyHwQueueCb`（核心层回调没有拆入口，设备回调的拆入口对这些句柄只回 `E_INVALIDARG`），每设备首拆写一行说明；旧式回落队列（`pfnCreateHwQueueCb` 缺失时建）仍经设备回调表真拆。

## 运行时命令队列句柄

| 项 | 首个实参 | 第二个实参 |
|---|---|---|
| 建上下文、拆上下文、建硬件队列 | 运行时命令队列句柄 `D3D12DDI_HRTCOMMANDQUEUE` | — |
| 建分配、拆分配 | 运行时设备句柄 `D3D12DDI_HRTDEVICE` | — |
| 设备回调表的全部入口 | 运行时设备句柄（Escape 与查询适配器信息是运行时适配器句柄） | — |

- 两个句柄类型在头文件里都是单成员结构（成员 `.handle`），传参规则与指针相同，传输里按 `HANDLE` 保存与传递。
- 设备句柄在建设备时收下，存在传输上下文里。
- 命令队列句柄按队列登记，没有设备级的命令队列句柄：建拆上下文的首参只有运行时命令队列一种 `[SDK: um/d3d12umddi.h:2562-2570]`。建队列时，建队列的一方在建设之前调 `pan_wddm_xport_d3d12_queue_begin` 登记该队列的运行时句柄，建完调 `pan_wddm_xport_d3d12_queue_end`。`begin` 取传输的区段锁并记下句柄与调用线程，`end` 清掉并放锁，同一时间只有一个区段，建队列因此串行。
- 只有登记线程在区段内建上下文才取得句柄。区段外建上下文、别的线程在区段期间建上下文、区段登记的句柄为 NULL 时，不调运行时，返回 `STATUS_INVALID_PARAMETER`，原因行写设备、`NodeOrdinal`、`EngineAffinity` 与原因（不在区段内，或区段登记了 NULL）。运行时只认带命令队列句柄建的上下文，用 NULL 建出的上下文上的提交与运行时的信号、等待对不上。
- 每个建成的上下文按组 id 记下建成时用的句柄，建硬件队列与拆上下文都取记下的那个，因此拆队列不必再开区段；建成与拆除各写一行 `context <id> ... on runtime command queue <句柄>`。
- 区段不可嵌套：同一线程重入只累加深度并写一行原因，区段并入外层，配平的 `end` 次数到 0 才放锁。不是登记线程调 `end` 时写一行原因后忽略，不放锁。

## 锁

| 锁 | 取的地方 | 保护的内容 |
|---|---|---|
| 区段锁 `queue_lock` | `begin` 取、`end` 放 | 同一时间只有一个区段 |
| 记录表锁 `ctx_cmdq_lock` | 读写区段状态与上下文记录表时短暂持有，持有期间不调运行时 | 区段的句柄、线程、深度；按组 id 记下的命令队列句柄 |
| 去重表锁（文件内静态） | 判断一个未映射的 `HRESULT` 是否第一次出现时 | 去重表与它的计数 |

- 拆上下文与建硬件队列只取记录表锁，不取区段锁。调用方在区段内可以再取自己的锁：D3D12 的队列建拆锁在区段锁之后取，在记录表锁之前（见[命令队列](../../queues/command-queues/design.md)）。
- 日志的"只写第一次"计数用原子加；设备回调表缺项的计数同样用原子加。

## 返回码折算

核心层回调返回 `HRESULT`，传输入口返回 `NTSTATUS`。两张表各写一份实现：核心层一侧是 `pan_wddm_xport_d3d12.c` 的 `d12_hr_to_nt`，经设备回调表的入口由回调传输按它的 `rt_hr_to_nt` 折算。两处不共用实现，因此写在这里的是两处必须对得上的地方，以及两处仍然不同的地方。

| 回调返回 | 核心层回调一侧（`pan_wddm_xport_d3d12.c` 的 `d12_hr_to_nt`） | 设备回调表一侧（`rt_hr_to_nt`） |
|---|---|---|
| 成功（`>= 0`） | `0` | `0` |
| `E_PENDING` | `STATUS_PENDING` | `STATUS_PENDING` |
| `E_INVALIDARG` | `STATUS_INVALID_PARAMETER` | `STATUS_INVALID_PARAMETER` |
| `E_ACCESSDENIED` | `STATUS_ACCESS_DENIED` | `STATUS_ACCESS_DENIED` |
| `D3DDDIERR_DEVICEREMOVED` | `STATUS_DEVICE_REMOVED` | `STATUS_DEVICE_REMOVED` |
| `DXGI_ERROR_DEVICE_REMOVED` | `STATUS_DEVICE_REMOVED`，并写一行原始码 | `STATUS_DEVICE_REMOVED` |
| `DXGI_ERROR_DEVICE_HUNG`、`_DEVICE_RESET`、`_DRIVER_INTERNAL_ERROR` | `STATUS_DEVICE_REMOVED`，并写一行原始码 | `STATUS_DEVICE_REMOVED` |
| `D3DDDIERR_OUTOFVIDEOMEMORY` | `STATUS_GRAPHICS_NO_VIDEO_MEMORY` | `STATUS_GRAPHICS_NO_VIDEO_MEMORY` |
| `E_OUTOFMEMORY` | `STATUS_NO_MEMORY` | `STATUS_NO_MEMORY` |
| 其余失败 | `STATUS_UNSUCCESSFUL`，并写一行原始码 | `STATUS_UNSUCCESSFUL`，并写一行原始码；预留入口按原始 `HRESULT` 交回 |

两侧折成同一个 `NTSTATUS` 的原因：

- 四个 DXGI 码按 SDK `winerror.h` 的说明都表示设备已不可用（`DXGI_ERROR_DEVICE_HUNG`：设备因命令出错进入挂起状态；`DXGI_ERROR_DEVICE_RESET`：设备因命令出错失效；`DXGI_ERROR_DRIVER_INTERNAL_ERROR`：驱动遇到问题被置于设备移除状态）。D3D12 用户态驱动的内部逻辑设备经设备回调一侧预留 GPU 地址，一侧不认时，建 VM 会把移除当成普通失败退回 4 GiB 以下，后续调用也不按移除处理。
- 内存不足的两个码在两侧都折成 KMT 传输的对应码。kmod 的提交与分配路径把 `STATUS_NO_MEMORY` 与 `STATUS_GRAPHICS_NO_VIDEO_MEMORY` 折成 `-ENOMEM`；折成 `STATUS_UNSUCCESSFUL` 时，D3D12 的提交失败处理把内存不足当成设备移除上报。

两处仍然不同的地方：核心层一侧对 DXGI 移除码写一行原始码，设备回调一侧不写；表外的码在预留入口按原始 `HRESULT` 交回（见下一条）。

- 原始 `HRESULT` 只在两处的缺省分支里还看得到。核心层一侧同一个码只写第一次（`d12_hr_code_once`），不同的码各写第一次；判定与追加在去重表锁内，几个线程同时遇到未映射的码时不会写过表尾。表最多记 8 个不同的码；记满之后新出现的码每次都写、不登记（与日志模块登记表满后的取舍相同：多写几行比吞掉原因更可查）。
- 设备回调一侧同样按码去重（`rt_hr_log_unlisted`）：同一个码只写第一次，最多记 8 个不同的码，记满之后新出现的码每次都写。预留入口把表外的码按原始 `HRESULT` 交回，不折成 `STATUS_UNSUCCESSFUL`：建 VM 的选址只在 `0xC0000001`（区间不空闲）上改试下一窗。

## 建设备

`pan_wddm_kmod_dev_create_from_d3d12`（`pan_wddm_kmod.h`）按下表收参数，按下面的次序做：

| 参数 | 内容 |
|---|---|
| `h_rt_adapter` | `D3D12DDIARG_OPENADAPTER.hRTAdapter.handle` |
| `h_rt_device` | `D3D12DDIARG_CREATEDEVICE.hRTDevice.handle` |
| `kt_callbacks` | 设备回调表：15 个必备入口 |
| `adapter_callbacks` | 适配器回调表，可 NULL |
| `core_layer_callbacks` | `D3D12DDIARG_CREATEDEVICE` 联合体里的那个指针 |
| `core_layer_version` | 取的是哪一版，见"核心层回调的四个版本" |
| `out_xctx` | 传输上下文，必填 |
| `flags`、`allocator` | 同回调传输的建立入口，`allocator` 为 NULL 时用本文件的缺省 |

1. 判 `out_xctx` 非 NULL。为 NULL 时写一行原因并返回：不取传输上下文就无法在拆除时释放。
2. 判核心层回调的版本在四个版本之内。不在时写一行原因（版本取值）并返回。
3. 版本是 `0003` 时写一行原因（表名、版本与缺的 `pfnAllocateCb`、`pfnDeallocateCb`）并返回。
4. 判核心层回调表的指针非 NULL。为 NULL 时写一行原因并返回。
5. 判设备回调表的 15 个必备入口：锁定与解锁、Escape、同步对象六项、建拆分页队列、GPU 地址映射与释放、驻留、提交。缺项时逐项写出表名（`D3DDDI_DEVICECALLBACKS`）、版本、字段并返回 NULL，同一项只写第一次。建分配、拆分配与建拆上下文走核心层，不在其中；让出与收回缺项时由回调传输在调用时拒绝并写原因。
6. 按版本读核心层回调的必备四项，任一为 NULL 时逐项写一行原因（表名 `D3D12DDI_CORELAYER_DEVICECALLBACKS_XXXX`、版本、回调名）并返回；`0050` 版起另读建硬件队列一项。
7. 建回调传输的上下文，再以本模块的函数表与这个上下文建 kmod 设备：`0xC00` 的 `DEV_QUERY` 四次立即执行，经 `pfnEscapeCb`。这一步失败时释放传输上下文并返回。
8. 按设备回调表的硬件队列五项齐全与否处置设备状态：缺任一项时设备按"未打开"处理。判据与回调传输相同。
9. 写一行说明：版本、版本名，建拆上下文与建拆分配走核心层，建硬件队列走哪一套，拆硬件队列只对旧式回落队列转发，其余走设备回调表。

- 第 7 步之前失败不发任何回调，因此版本或项数不对时不会在运行时侧留下半建的状态。

## 拆除

1. `pan_kmod_dev_destroy`：释放设备。传输的入口在这之后不再被调用。
2. `pan_wddm_xport_d3d12_ctx_free`：先释放回调传输的上下文，再释放本模块的上下文。

- 次序不能倒：设备与回调传输的上下文互相引用（设备的 `xctx` 是本模块的上下文，本模块的上下文里有回调传输的上下文）。

## 设备回调表一侧的入口

这些入口由本模块的转发函数实现：把上下文换成回调传输的上下文，其余参数与返回值原样传。因此这些入口的参数复制、返回码折算、32 位组句柄与运行时上下文句柄的映射、硬件队列缺项的处置，与回调传输逐字节相同。

- 建上下文虽然走核心层回调，组句柄映射仍用回调传输那张表：核心层回调交出的运行时上下文句柄经 `pan_wddm_xport_d3dddi_ctx_insert` 换得 32 位组 id，拆之前经 `pan_wddm_xport_d3dddi_ctx_remove` 摘掉。提交、Escape、页表更新与硬件队列各项都按组 id 找运行时句柄。
- 让出与收回经回调传输调设备回调表的 `pfnOfferAllocations2Cb`/`pfnOfferAllocationsCb` 与 `pfnReclaimAllocations3Cb`/`pfnReclaimAllocations2Cb`/`pfnReclaimAllocationsCb`，带调用方结构里的内核分页队列；表里都没有时回调传输拒绝并写一行原因。
- 建拆适配器与设备的五个入口、按 NT 句柄打开共享资源的两项、键控互斥的销毁在回调侧没有对应入口，与回调传输一样置 NULL：调用方见到 NULL 就拒绝并写一行原因。GPU VA 预留有入口：D3D12 的内部逻辑设备按显式地址建 VM，需要向 VidMm 预留整窗；本模块的表项与回调传输自己的表项（D3D10/11 平铺资源按资源预留地址时用）指向同一个实现（`pan_wddm_xport_d3dddi_reserve_gpu_virtual_address`）。运行时的 `pfnReserveGpuVirtualAddressCb` 为 NULL 时，宿主传输写一行原因并回 `PAN_WDDM_NT_ENTRY_ABSENT`，kmod 按"传输没有预留入口"处理：不预留、不进 [1 GiB, 4 GiB) 的退路、不使建 VM 失败。

## 按组号查运行时上下文

本传输的建上下文走核心层回调，但交回的运行时上下文句柄经 `pan_wddm_xport_d3dddi_ctx_insert` 登记进内嵌回调传输的那张组句柄表（见"首参不是同一个句柄"）。按组号取运行时上下文句柄因此查这张表：`pan_wddm_xport_d3d12_ctx_lookup` 取内嵌回调传输的上下文，再调 `pan_wddm_xport_d3dddi_ctx_lookup`。本函数只读那张表，锁沿用表自己的。

- `pan_wddm_kmod_group_runtime_handle` 按传输表的 `ctx_lookup` 槽查：回调传输填它自己那一份，本传输填上面这一份。其余情形（`NULL`、非 WDDM 后端、表里没填这一项的 KMT、dxcore 与离线传输）返回空。
- `pan_wddm_kmod_group_hw_queue` 不按传输分派：硬件队列记录按组号索引，两条回调路线共用同一套记录。本传输建的设备因此与回调传输的设备一样能取到组的硬件队列，取法仅与系统是否打开硬件调度、组有没有队列记录有关。
- 呈现路径取这两项：队列与组的两个句柄填进呈现回调的出参（见[呈现句柄](../../queues/command-queues/design.md)）。本模块建的设备不登记呈现表（回调传输里的 `rt_devs`），这两个查询不经过那张表。

## 限制

- 运行时把栅栏信号发在哪条硬件队列上、核心层建的硬件队列是否改变信号与提交的次序，代码与参考都回答不了，要在打开硬件调度（`HwSch`=2）的开发板上核对，见 [platform.md](platform.md)。缺省 `HwSch`=0 时不建硬件队列。
- 建硬件队列在 `0022` 版或核心层表项为 NULL 时经设备回调表：此时运行时不知道这条硬件队列属于哪条命令队列，日志里有一行原因。
- 设备的硬件调度状态按设备回调表的硬件队列五项判定，与建硬件队列是否走核心层无关：设备回调表缺建硬件队列一项而核心层有时，设备仍按"未打开"处理。
- 核心层 `pfnCreateHwQueueCb` 建出的硬件队列拆入口直接返回成功、不转发 `pfnDestroyHwQueueCb`：这些队列的生命周期归运行时，核心层回调表没有拆回调，设备回调的拆入口只会回 `E_INVALIDARG`；因此 `destroy=` 只数真被传输拒绝的拆请求（旧式回落队列与其它失败），字段名与汇总行格式不变。
- GPU VA 预留的地址池与退路记录按"设备的 LUID 非 0 用 LUID、为 0 时用运行时适配器句柄"分键（`pan_wddm_xport.h` 的 `va_share_key`）。D3D12 的运行时设备没有 LUID，两个适配器句柄不同的设备各得一份池；限制：两个运行时适配器句柄相同时只有一份池，传输既没有这一项、LUID 也为 0 时同键的设备共用一份池。
- 运行时的 `pfnReserveGpuVirtualAddressCb` 为 NULL 时按"传输没有预留入口"处理：不预留、不进 [1 GiB, 4 GiB) 的退路、建 VM 仍然成功；代价是显式地址映射可能与同进程里别的设备的自动选址相撞，日志里有一行原因。
- 本模块建的设备不登记呈现表（回调传输里的 `rt_devs`）。那张表按运行时上下文句柄反查设备与组号，供 D3D10 用户态驱动的呈现路径使用；D3D12 前端自己持有 kmod 设备，按组句柄取队列，不经过它。
- 调度组的两项（`0050` 版追加）本模块不使用；`pfnQueueBackgroundProcessingWorkCb`（`0062` 版追加）本传输不用，由[后台处理](../../loading/background/README.md)（`D12-LOAD-BGP`）模块保存并调用。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每个入口走哪张表按对象归属固定，没有开关 | 绑定运行时命令队列的对象只能经核心层建，驱动自有的分页队列与分配处理只能经设备回调表；按单项现象逐个切换的组合在产品路径上只有一种在运行 | 环境变量切换整组入口；按版本与缺项组合推导 | `[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandQueueGpuVa.cpp:32]`、`[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Heap.cpp:100]` |
| 建硬件队列走核心层 `pfnCreateHwQueueCb` | 首参是运行时命令队列句柄，运行时据此把硬件队列归到命令队列，信号与提交同序 | 经设备回调表建，运行时不知道归属 | `[SDK: um/d3d12umddi.h:7172-7175、7210-7212、8640]` |
| 核心层建的硬件队列拆入口直接成功、不转发 `pfnDestroyHwQueueCb` | 这些队列由运行时建与销毁（`the lifetimes are managed by the runtime`），核心层没有拆回调；转发只会拿到 `E_INVALIDARG`，把 `destroy=` 计数虚高 | 照旧转发给设备回调表 | `[SDK: um/d3d12umddi.h:7172-7175]` |
| 让出与收回走设备回调表，带调用方的内核分页队列 | 调用者是 kmod 对驱动自有分配的处理，返回的分页点要属于 kmod 等待的那个分页队列 | 经核心层回调，带运行时分页队列 | `[SDK: um/d3d12umddi.h:2542-2546]`、`[SDK: um/d3dumddi.h:3744-3753]` |
| 区段外建上下文拒绝，不以 NULL 句柄调用运行时 | 用 NULL 建出的上下文上的提交与运行时的信号、等待对不上，错误留到以后才发作 | 按 NULL 调用并写一行 | `[SDK: um/d3d12umddi.h:2562-2570]` |
| `0003` 版拒绝建设备 | 核心层没有建分配与拆分配，D3D12 运行时的设备回调表这两项又为 NULL（开发板实测），没有可用的分配入口 | 改走设备回调表 | `[SDK: um/d3d12umddi.h:2624-2653]` |
| 单独一份函数表，不往回调传输里加分支 | 每份实现各管一套内核调用的来源，D3D10/11 走的那条路不受 D3D12 影响 | 在回调传输里按版本分叉 | `[推断]` |
| 设备回调表一侧的入口用转发函数，不复制实现 | 返回码折算、组句柄映射、硬件队列缺项处置只写一处，两份实现不会走偏 | 把回调传输的入口实现复制一份到新文件 | `[推断]` |
| 回调传输的建设备拆成三段并开放 | 本模块要另建一个回调传输的上下文，并用同一份判据决定设备的硬件调度状态 | 让本模块直接读写回调传输的私有结构 | `[推断]` |
| 建设备时一次读齐核心层的必备项并拒绝缺项 | 缺项若留到分配或建上下文时才发作，失败点离原因很远 | 用到时判 NULL 并返回"不支持" | `[推断]` |
| 版本号单独传，不用结构大小判断 | 四个版本的结构大小随接口版本变化，大小不是版本标识 | 按结构大小反推版本 | `[推断]` |
| 核心层的项按签名保存为类型化的函数指针 | 参数结构按同一份誊写核对，偏移对不上时编译期就报错 | 统一按 `(HANDLE, void *)` 保存，调用点再转类型 | `[推断]` |
| 折算表各写一份实现，不共用 | 那份实现的调用点在回调传输里，共用要把它改成非静态并跨文件调用；两张表的日志前缀不同 | 把 `rt_hr_to_nt` 开放给本文件 | `[推断]` |
| 失败时按相反次序释放 | 第 7 步失败时设备没建成，只有上下文要释放；建成之后归拆除路径 | 只用一处 `free` 处理全部失败 | `[推断]` |

## 术语

| 术语 | 定义 |
|---|---|
| 传输 | `struct pan_wddm_xport`：kmod 后端用到的全部内核调用的函数表。 |
| 回调传输 | 经 `D3DDDI_DEVICECALLBACKS` 实现传输的入口，D3D 用户态驱动用。 |
| 核心层回调 | `D3D12DDI_CORELAYER_DEVICECALLBACKS_XXXX`：D3D12 运行时留在用户态的另一些回调。本模块用其中的建拆上下文、建拆分配与建硬件队列。 |
| 设备回调表 | `D3DDDI_DEVICECALLBACKS`：D3D12 与 D3D10/11 相同的运行时回调，运行时在用户态替驱动调内核。 |
| 协商版本 | 核心层回调表的版本号，取 `0003`、`0022`、`0050`、`0062` 之一。四个结构前缀相同，只在尾部追加成员。 |
| 前缀 | 四个版本共有的成员。按前缀读表对四个版本都成立。 |
| 运行时命令队列句柄 | `D3D12DDI_HRTCOMMANDQUEUE`：运行时的命令队列对象。建拆上下文与建硬件队列的首参是它。 |
| 区段 | `pan_wddm_xport_d3d12_queue_begin` 与 `_queue_end` 之间的区间：登记线程在这段里建的上下文用区段登记的运行时命令队列句柄。同一时间只有一个区段。 |
| 运行时分页队列句柄 | `D3D12DDI_HRTPAGINGQUEUE`：运行时的分页队列对象。应用级驻留与收回由 D3D12 前端带它调核心层回调；本模块不用它。 |
| 内核分页队列 | kmod 经设备回调表的 `pfnCreatePagingQueueCb` 建的分页队列。驻留、让出与收回带它走设备回调表。 |
