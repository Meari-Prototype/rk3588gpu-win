# 命令队列的设计

本文件写队列类型的取值、建队列参数的校验规则与命令列表和队列的配对。纯函数的接口与拒绝的原因短语见 [reference.md](reference.md)。

## 概述

D3D12 运行时经 `pfnCreateCommandQueue` 传入 `D3D12DDIARG_CREATECOMMANDQUEUE_0050`，字段依次是 `QueueFlags`、`NodeMask`、`QueueCreationFlags` 与 `SchedulingGroup` [SDK: um/d3d12umddi.h:7019-7025]。队列的类型由 `QueueFlags` 决定，节点掩码选物理节点，创建标志带全局实时优先级，调度组把队列挂到硬件调度的调度组上。

`src/panfrost/d3d12/d3d12_queue_rules.h` 收下与设备无关的判定，调用方拿结果去建队列。纯函数不建对象、不做系统调用、不写日志；拒绝时把字段名、该字段的原值与原因短语交给调用方。

## 队列类型

`QueueFlags` 的各位：

| `QueueFlags` 的位 | 值 | 日志名 | 说明 |
|---|---|---|---|
| `D3D12DDI_COMMAND_QUEUE_FLAG_3D` | 0x1 | `3D` | 直接队列 |
| `D3D12DDI_COMMAND_QUEUE_FLAG_COMPUTE` | 0x2 | `COMPUTE` | 计算队列 |
| `D3D12DDI_COMMAND_QUEUE_FLAG_COPY` | 0x4 | `COPY` | 复制队列 |
| `D3D12DDI_COMMAND_QUEUE_FLAG_PAGING` | 0x8 | — | 分页队列，归运行时的分页路径与内核，本驱动不建 |
| `D3D12DDI_COMMAND_QUEUE_FLAG_0022_VIDEO_DECODE` | 0x10 | `video_decode` | 视频解码队列 |
| `D3D12DDI_COMMAND_QUEUE_FLAG_0022_VIDEO_PROCESS` | 0x20 | `video_process` | 视频处理队列 |
| `D3D12DDI_COMMAND_QUEUE_FLAG_0053_VIDEO_ENCODE` | 0x40 | `video_encode` | 视频编码队列 |

- 取值见 [SDK: um/d3d12umddi.h:1435-1448]。
- `QueueFlags` 是能力集：运行时按"这类队列要支持的操作"置位，一个取值里可以同时有 3D、COMPUTE、COPY 中的几位。开发板实测：计算队列的 `QueueFlags` 是 0x6（COMPUTE 加 COPY）。
- 队列的类型取 3D、COMPUTE、COPY 三位中最高的一位：3D 高于 COMPUTE，COMPUTE 高于 COPY。其余两类位是这类队列附带的操作，一律收下。微软的示例驱动同样按位判定类型 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandList.h:41-42]。
- 类型由纯函数 `d3d12_queue_flags_type` 给出；队列与命令列表的类型都只经过这个函数，不比较 `QueueFlags` 的原值。命令录制器的 `QueueFlags` 不按类型用：它是录制器能录的操作集合，复位命令列表时不与列表的 `QueueFlags` 比对，只写进复位成功行（[命令列表的设计](../../commands/command-lists/design.md)的"复位参数的校验规则"）。
- 有视频位时，类型就是那一个视频位，不再看 3D、COMPUTE、COPY 位：恰有一个视频位时为视频类，多于一个时没有类型（原因 `has more than one video type bit`）。视频位可以与其他三类位并置，类型名取 `d3d12_queue_type_name` 的 `video_decode`、`video_process`、`video_encode`。视频队列的上下文组见[下节](#视频队列与上下文组)。

三位的全部组合与类型：

| `QueueFlags` | 类型 | 日志名 | 来源 |
|---|---|---|---|
| 0x1 | 3D | `3D` | 只有 3D 位 |
| 0x2 | COMPUTE | `COMPUTE` | 只有 COMPUTE 位 |
| 0x3 | 3D | `3D` | 3D 加 COMPUTE |
| 0x4 | COPY | `COPY` | 复制队列 [推断] |
| 0x5 | 3D | `3D` | 3D 加 COPY |
| 0x6 | COMPUTE | `COMPUTE` | 计算队列，开发板实测 |
| 0x7 | 3D | `3D` | 直接队列 [推断] |

- 0、`PAGING` 与头文件没有的位一律拒绝；恰有一个视频位的取值是三类视频队列之一，保留。
- 3D、计算与复制队列建在节点 0 的上下文上；处理队列同样是一条节点 0 的 PanVK 队列；解码与编码队列的视频上下文在各自的视频节点上。`NodeMask` 只收 0 与 1，与能力的节点号口径相同。

## 校验规则

校验次序固定：`QueueFlags`、`NodeMask`、`QueueCreationFlags`、`SchedulingGroup`。一处的拒绝不再看后面的字段。

| 字段 | 接受的取值 | 拒绝原因（`reason`） | 依据 |
|---|---|---|---|
| `QueueFlags` | 0x1～0x7：3D、COMPUTE、COPY 三位的任意非空组合；或恰有一个视频位（0x10、0x20、0x40），可带 3D、COMPUTE、COPY 位 | `has unknown bits`；`is D3D12DDI_COMMAND_QUEUE_FLAG_PAGING`；`has more than one video type bit`；`has no queue type` | 取值见 [SDK: um/d3d12umddi.h:1435-1448]；视频位见"视频队列与上下文组" |
| `NodeMask` | 0、1 | `is not 0 or 1` | 本驱动只有一个节点（节点 0） |
| `QueueCreationFlags` | 0、0x1（`GLOBAL_REALTIME_PRIORITY`） | `has unknown bits` | 头文件只有这一位 [SDK: um/d3d12umddi.h:5145-5150] |
| `SchedulingGroup` | 空指针 | `1067 reports no scheduling groups` | 能力 1067 报 0，运行时不调调度组 [SDK: um/d3d12umddi.h:7007] |

- `QueueFlags` 先查头文件里没有的位，再查 `PAGING`、多于一个的视频位与"没有类型位"：`0x18` 报 `PAGING`，`0x81` 报未知位，`0x30` 报多于一个视频位。这四条由纯函数 `d3d12_queue_flags_reject_reason` 给出，建队列、建命令录制器与建命令列表共用。
- 字段的原值按 `unsigned long long` 交给调用方；`QueueFlags` 与 `QueueCreationFlags` 的原值是整份标志值，不只不合格的那一位。
- 拒绝时调用方写一行原因，返回 `E_INVALIDARG`。

## 命令列表与队列的配对

D3D12 的命令列表类型只有直接（`DIRECT`=0）与 Bundle（`BUNDLE`=1）两种；计算列表与复制列表由建列表时的 `QueueFlags` 区分 [SDK: um/d3d12umddi.h:1425-1429]、[SDK: um/d3d12umddi.h:1465-1475]。因此一个命令列表能交给某个队列的条件是两条：

- 列表类型是 `D3D12DDI_COMMAND_LIST_TYPE_DIRECT`。Bundle 不能直接交给队列，它只被别的列表调用。
- 列表的类型与队列的类型相同，两边都取 `d3d12_queue_flags_type` 的结果。直接列表只能进直接队列，计算列表只能进计算队列，复制列表只能进复制队列；解码列表只能进解码队列，处理列表只能进处理队列，编码列表只能进编码队列。不比较 `QueueFlags` 的原值：同一类的两个对象，运行时给的附带位可以不同，例如 `QueueFlags` 为 0x2 的列表可以交给 `QueueFlags` 为 0x6 的队列，两者都是计算类。

两条都不满足时只报第一条；第二条不满足时，拒绝行写出列表与队列两边的 `QueueFlags` 原值。

## 后端表的队列五项

设备后端表的主表（`d3d12_device_backend.h` 的 `struct d3d12_device_backend`）有队列五项：`queue_create`、`queue_destroy`、`queue_submit`、`timestamp_info` 与 `device_lost`。实现在 `src/panfrost/d3d12/d3d12_queue_panvk.c`，前端经这张表调 PanVK 一侧的入口，不直接引用 PanVK 的头。

- `queue_create(dev, h_rt_command_queue, priority, out_queue)`：先用这条队列的运行时命令队列句柄调 `pan_wddm_xport_d3d12_queue_begin`，再调 `panvk_d3d12_internal_queue_create`，最后调 `pan_wddm_xport_d3d12_queue_end`。区段让核心层的建上下文回调取得这条队列的句柄：运行时只认经 `pfnCreateContextVirtualCb(hRTCommandQueue, …)` 建的上下文属于哪个队列（见[回调传输](../../backend/transport/design.md)）。优先级取 `VkQueueGlobalPriorityKHR` 的取值，原样交给 PanVK 的建队列路径。
- `queue_destroy(dev, queue, skip_wait)`：调 `panvk_d3d12_internal_queue_destroy`。PanVK 一侧按 `skip_wait` 与 kmod 设备的移除标志决定要不要 CPU 等到最后一个提交点（最多 10 s），再销毁查询池初始化用的命令池（建过时），按架构拆 GPU 队列，最后拆完成时间线。等待那一步的 `VkResult` 交回前端，由后端折算成 `HRESULT`：`VK_SUCCESS` 折成 `S_OK`，`VK_TIMEOUT` 折成 `DXGI_ERROR_WAIT_TIMEOUT`，`VK_ERROR_DEVICE_LOST` 折成 `DXGI_ERROR_DEVICE_REMOVED`。`skip_wait` 为真时不等，返回 `S_OK`；`skip_wait` 为假而 kmod 设备已移除时也不等，返回 `DXGI_ERROR_DEVICE_REMOVED`。
- `queue_submit(dev, queue, init_query_pools, init_query_pool_count, cmdbufs, count, out_point)`：调 `panvk_d3d12_internal_queue_submit`，本批有要初始化的时间戳查询池时，PanVK 一侧在最前面放一条队列自有的初始化命令缓冲，见[提交](../submission/design.md)。
- `timestamp_info` 读时间戳频率与当前计数；`device_lost` 只读 kmod 设备的移除标志，不进内核、不发 Escape，也不调 `vk_device_set_lost`。

区段只对登记线程生效，同一时间只有一个区段，不可嵌套。

建拆队列由 `panvk_d3d12_queue.c` 的一把静态锁串行化。PanVK 的 `create_gpu_queue` 经 `vk_queue_init` 把队列挂进设备的队列链表（`device->vk.queues`），`destroy_gpu_queue` 经 `vk_queue_finish` 摘下，两处都不加锁：上游 Vulkan 只在建设备与拆设备时建拆队列，而 D3D12 的命令队列可以在任何线程随时建拆。因此建队列（含第二步失败时的拆）与拆队列都在这把锁内调这两个函数。拆队列前的 CPU 等待在锁外。

锁次序固定为：传输的区段锁 → 队列建拆锁 → 传输的上下文记录表锁。

- 建队列：`queue_create` 先开区段（取区段锁），PanVK 一侧再取队列建拆锁；建上下文与建硬件队列时传输只取记录表锁。
- 拆队列：只取队列建拆锁；拆上下文时传输只取记录表锁，不取区段锁。

返回码按设备后端表的规则折算。`queue_submit` 与 `queue_destroy` 两项把后面两个码单独交回：`VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 折算成 `E_OUTOFMEMORY`，`VK_ERROR_DEVICE_LOST` 折算成 `DXGI_ERROR_DEVICE_REMOVED`，`VK_TIMEOUT` 折算成 `DXGI_ERROR_WAIT_TIMEOUT`，其余失败折算成 `E_FAIL`。这两个码说明最后一次提交不再保证完成，前端据此把设备标成已移除（见[设备移除与恢复](../../integration/device-removed/design.md)）。`queue_create` 按原来的折算：内存不足折成 `E_OUTOFMEMORY`，其余失败折成 `E_FAIL`；`timestamp_info` 与 `device_lost` 返回真假。失败原因由 PanVK 一侧写出，后端只写步名与返回码。

队列建在内部逻辑设备上，而逻辑设备建时不建队列；PanVK 拆设备时只拆 `queue_families[]` 里的队列，看不到这里建的队列，因此拆队列必须早于拆逻辑设备（见[内部设备](../../backend/device-mode/design.md)）。

## 呈现句柄

翻页呈现要向呈现回调交出两个句柄：队列内核上下文的运行时上下文句柄，与组的硬件队列句柄。两项都按队列查出，队列对象不另存。

- `d3d12_queue_present_handles`（`d3d12_queue.h` 与 `d3d12_queue.c`）是只读查询。它先把三个输出清零，再判队列已建出、队列的设备非空与三个输出非空；不满足时写一行原因并返回 `E_FAIL`，三个输出保持清零。
- 队列已建出时转给设备后端表"呈现"一节的 `queue_present_handles`，实现在 `src/panfrost/d3d12/d3d12_queue_panvk.c` 的 `d3d12_panvk_queue_present_handles`。后端没有这一项时写一行原因并返回 `E_FAIL`。
- 运行时上下文句柄可以为空：设备不是经 D3D 运行时回调建的时候没有这一层，例如单测的假 kmod 设备。系统没有打开硬件调度、或组没有硬件队列记录时，`out_has_hw_queue` 为假、`out_hw_queue` 写 0。
- 参数不合法时前端与后端各写一行原因；PanVK 一侧的失败原因由那一侧写出，后端与前端仅回答返回码。成功与失败都不改队列对象的字段，因此本查询不取提交锁。

两个句柄的取法见[内部接口](../../backend/internal-api/reference.md)的"呈现一节的接口"，按组号查两张表的做法见[回调传输](../../backend/transport/design.md)的"按组号查运行时上下文"。

## 前端队列对象

`src/panfrost/d3d12/d3d12_queue.c` 与 `d3d12_queue.h` 实现三个设备核心表项：`pfnCalcPrivateCommandQueueSize`、`pfnCreateCommandQueue`（`_0050`）与 `pfnDestroyCommandQueue`。队列对象就地构造在运行时给的私有内存（`D3D12DDI_HCOMMANDQUEUE` 的 `pDrvPrivate`）里，本模块不另行分配；`pfnCalcPrivateCommandQueueSize` 返回对象结构的字节数。

队列对象记这些字段：

| 字段 | 用途 |
|---|---|
| 魔数 | 判断对象是否建出；拆掉时清掉 |
| 设备 | 未释放计数与后端调用 |
| 运行时命令队列句柄 | 建队列时交给后端，传输据此让核心层认出上下文属于哪个队列 |
| `QueueFlags` | 建队列时收下的原值；提交时按它的类型与命令列表的类型比对 |
| 后端队列 | 后端交回的 PanVK 队列，拆队列时原样交回；解码与编码队列是组里的伴随队列 |
| 上下文组 | 解码与编码队列的上下文组（后端 `group_create` 交回）；其余队列为空 |
| 视频段号 | 解码与编码队列的段号计数器，每开一段加一，跨批递增；其余队列恒为 0 |
| 提交锁 | 同一条队列的提交串行化 |
| 提交次数与最后一个信号点 | 销毁行写出，提交入口在锁内更新 |

建队列的次序：

1. 按 [校验规则](#校验规则) 逐字段校验描述。拒绝时写一行对象、字段与取值，返回 `E_INVALIDARG`。
2. 经设备后端表的 `queue_create` 建 PanVK 队列，传这条队列的运行时命令队列句柄与创建标志映射出的优先级（当前一律 `MEDIUM`）。解码与编码队列改为经设备后端表的视频子表 `group_create` 按计划建上下文组（见"视频队列与上下文组"），伴随 PanVK 队列就是这条队列的后端队列。后端失败时回它的 `HRESULT`，两类计数不变；对象保持零值，失败路径上运行时再调 `pfnDestroyCommandQueue` 时什么也不做。
3. 3D、计算、复制与处理队列的上下文与同步对象两类未释放计数各加一：一条队列一个内核上下文，一条完成时间线一个同步对象。解码与编码队列按组实际建出的个数加：视频上下文与伴随队列各一个内核上下文，同步对象是每个视频上下文的监视栅栏、三条组栅栏与伴随队列的完成时间线。
4. 读时间戳频率与当前计数（见[时间戳频率与校准](../timestamps/design.md)），写建成行（类型、`QueueFlags` 的原值、节点掩码、创建标志、优先级与时间戳两项）。

拆队列时先读一次设备状态，把结果作为 `skip_wait` 交给后端表的 `queue_destroy`；解码与编码队列改为先停工作线程，再把 `skip_wait` 交给视频子表的 `group_destroy` 按组的相反次序拆组。后端交回 `DXGI_ERROR_DEVICE_REMOVED` 或 `DXGI_ERROR_WAIT_TIMEOUT` 时把设备置为已移除，拆队列属没有错误的一类，不调 `pfnSetErrorCb`。随后两类计数各减一，写一行销毁行（提交次数与最后一个信号点），最后清掉魔数。

优先级按创建标志映射后交给后端：DDI 的创建标志只有全局实时一位，能力 1062 报 0 表示不支持全局实时队列，因此所有队列按 `MEDIUM` 建；全局实时置位时退回 `MEDIUM` 并写一次退回行。映射与退回行见[队列优先级](../priority/design.md)（`D12-QUE-PRIO`）。

`src/panfrost/d3d12/d3d12_queue_area.c` 实现 queues 一区的按区填表：写上面三个设备核心表项，再写命令队列表（`D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001`）的 `pfnExecuteCommandLists`（见[提交](../submission/design.md)）、`pfnSignalFence` 与 `pfnWaitForFence`，以及三个栅栏设备核心表项（见[栅栏](../fences/design.md)）。两个 `void*` 占位保持桩的空指针；块映射两项归 `D12-TILE-MAP`；时间戳没有设备核心表项（DDI 没有取时间戳频率的入口，归[时间戳频率与校准](../timestamps/design.md)）。

## 视频队列与上下文组

三类视频队列复用本文件描述的队列对象，另在对象上挂一个上下文组（`video_group`）与一个段号计数器。

- 解码队列至多四个视频上下文加一条伴随 PanVK 队列，编码队列两个加一条伴随队列；处理队列的组是伴随队列为主加 RGA3、IEP2 的上下文（两个单元都不可用时它不建组，队列本身是节点 0 的 PanVK 队列）。细节见 [视频队列的上下文组](../../../video/d3d12-video/queue/design.md)的"处理队列的上下文组"。
- 建组在建这条队列的传输层区段内一次建齐：运行时按队列句柄认上下文属于哪条队列，区段不可嵌套。任一步失败时按相反次序拆掉已建的部分。
- 拆队列先停延后段的工作线程，再按组的相反次序拆：伴随队列 → 三条栅栏 → 视频上下文逆序。设备已移除时两处 CPU 等待都跳过。
- 解码与编码队列的提交入口是执行器 `d3d12_video_exec_execute`；处理队列装 3D 的提交入口。

上下文组的计划表、三条组栅栏与段号、执行器与延后段的完整设计见[视频队列与执行](../../../video/d3d12-video/queue/design.md)。

## 限制

- 设备丢失时，上游 Vulkan 运行时的 `_vk_device_report_lost` 从报告丢失的线程遍历设备的队列链表。这条路径不经本模块，但运行时给 `vk_device::queues` 加了一把锁 `queues_mtx`：队列建拆（`vk_queue_init` 的加节点、`vk_queue_finish` 的摘节点）与遍历（报告丢失、`vkGetDeviceQueue2`）都持住它，所以本模块建拆 D3D12 命令队列与报告丢失可以同时发生，遍历不会读到正在改的链表。
- 报错本身会调到应用的调试消息回调（`__vk_errorf`），回调可能再进运行时（`vkGetDeviceQueue2` 也要这把锁），因此报告丢失时持锁只把出错的队列抄进栈数组、报错放在锁外。留下的窗口：抄出到报错之间，另一线程若把那条队列拆掉并释放，报错里用的对象指针会悬空。窗口留着是因为持锁报错会让两把锁互相等：报告线程持 `queues_mtx` 等实例的调试回调锁，正在提交调试消息的线程持那把回调锁等 `queues_mtx`，两个线程都进不去。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 3D、COMPUTE、COPY 与三种视频位都按类型收下 | 运行时按能力建这些队列；视频队列的上下文组按类型建出，分页队列归运行时与内核 | 只收 3D、COMPUTE、COPY，视频位返回失败 | [SDK: um/d3d12umddi.h:1435-1448] |
| `NodeMask` 只收 0、1 | 本驱动只有一个节点（节点 0），与能力的节点号口径相同 | 收下任意掩码再忽略 | [推断] |
| `SchedulingGroup` 必须为空 | 能力 1067（`ComputeQueuesPer3DQueue`）报 0，表示不用调度组，运行时不调调度组的建拆入口 | 收下调度组再忽略 | [SDK: um/d3d12umddi.h:7007] |
| `GLOBAL_REALTIME_PRIORITY` 收下、建队列时退回普通优先级 | 能力 1062 报 0，运行时本不应交来；内核对 REALTIME 回 `STATUS_ACCESS_DENIED` | 回 `E_INVALIDARG`；先向内核请求 REALTIME 再降级 | 见[队列优先级](../priority/README.md) |
| `QueueFlags` 按能力集收下，最高的类型位定类型 | 运行时给计算队列的是 0x6（开发板实测）；建入口返回 `E_INVALIDARG` 时运行时移除设备（开发板实测），之后的调用全部失败 | 要求恰好置一位；只收开发板上见过的取值 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandList.h:41-42] |
| 命令列表须为 `DIRECT` 且类型与队列相同 | 计算与复制列表由 `QueueFlags` 区分；Bundle 不能直接交给队列；类型相同的两个对象附带位可以不同 | 按列表类型推断队列类型；比较 `QueueFlags` 的原值 | [SDK: um/d3d12umddi.h:1425-1429] |
| 拆队列把"设备是否已移除"交给后端作 `skip_wait` | 前端是唯一持有移除状态的一方；已移除时不等到最后一个提交点，交回结果由前端置位，置位只写在一处 | 后端自己读 kmod 标志、前端不传；签名不变 | `d3d12_queue_destroy`、`queue_destroy` 的签名见[后端表](#后端表的队列五项) |
