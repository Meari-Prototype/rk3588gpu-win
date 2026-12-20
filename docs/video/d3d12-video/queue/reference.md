# 视频队列与执行的参考

本文件写视频队列与上下文组的建成行、拆除行、执行器与延后段的拒绝行与诊断行的原文，记录种类与执行器表，以及对外函数清单。设计与依据见 [design.md](design.md) 与 [platform.md](platform.md)。

表里的"日志行"是源码中格式串的原文，`%p`、`%u`、`%llu` 等按 printf 的口径解释。同一原因只写第一次的行由日志模块按原因键去重，之后只计数。

## 视频列表的屏障核对

三种视频命令列表的增强屏障同步位收规范集合：`SYNC_NONE`（0）、`SYNC_ALL`（0x1）、本类型的视频位（解码 0x100000、编码 0x400000、处理 0x200000）与 `SYNC_SPLIT`（0x80000000）[参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:918-980 的 "Command Queue Sync Compatibility"；SDK: um/d3d12umddi.h:10640-10664，与 SDK 的 um/d3d12.h:21929-21953 同值]。解码与编码列表的核对在 `d3d12_video_list_cmds.c`：集合之外的同步位写一行 `has sync bits outside this video command list` 并把列表置入出错态；`SYNC_ALL` 在视频列表里的含义是"本列表的全部视频工作"，按本类型的视频位对待；`SYNC_SPLIT` 按同文 "Split barriers" 一节放行：它是拆分对（前半 `SyncAfter=SPLIT`、后半 `SyncBefore=SPLIT`）的标记位，两侧都是 SPLIT 拒绝，单个半仍然核对；拆分只是"转换要在两点之间完成"的提示，视频列表的屏障不录命令、没有要延后的转换，两个半都收下即满足该节的要求。处理列表的增强屏障装的是 3D 列表表的同名入口（`d3d12_cmd_list_barrier`），把同步位换成阶段、视频位不加阶段，不按这套集合拒绝。

## 建成行与拆除行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCreateCommandQueue: queue %p created: type %s, queue flags 0x%x, node mask 0x%x, creation flags 0x%x, priority %s, timestamp frequency %llu, counter %llu` | 一条队列建成；`type` 取 `video_decode`、`video_process` 或 `video_encode` | 每次成功建队列 |
| `pfnCreateCommandQueue: queue %p video group %p role %s: node %u, unit %u, context %p, create %llu ns` | 组里的一个角色建成：角色名、节点序、单元号、上下文句柄与建成耗时 | 每个角色一行；两条 PanVK 队列的角色名是 `COMPANION` 与 `WORKER_QUEUE`，节点与单元写 0 |
| `pfnCreateCommandQueue: queue %p video group %p fences: seg_start %llu, deferred_done %llu, companion_done %llu` | 组的三条栅栏的初值 | 建组成功后一行；初值都是 0 |
| `video group destroyed: contexts=%u fences=%u companion=%u worker_queue=%u skip_wait=%u vm_paging_noted=%u` | 组拆完；计数是本次实际拆掉的视频上下文、组栅栏、伴随队列与 W 专用队列个数；`vm_paging_noted` 是本组交过进程 VM 分页点的写表提交次数 | 每次成功拆组一行 |
| `d3d12: video-hw totals queue=%p rga3-segs=%llu iep2-runs=%llu iep2-reuse=%llu fallback=%llu` | 处理队列拆除前的硬件段执行合计：RGA3 段数、IEP2 提交次数、IEP2 复用次数与后备命令缓冲执行次数 | 处理队列拆除前且四项不全为 0 时写一行 |
| `pfnDestroyCommandQueue: queue %p destroyed: submissions %llu, last point %llu` | 队列拆完；`last point` 是本批最后一段的段号（处理队列是 PanVK 完成点） | 每次成功拆队列一行 |

## 组建成与拆除的失败行

| 日志行（原文） | 含义 |
|---|---|
| `pfnCreateCommandQueue: cannot create the video context group: hRTCommandQueue=%p, out_group is NULL, return E_INVALIDARG (0x80070057)` | 调用方没有交出输出指针 |
| `pfnCreateCommandQueue: cannot create the video context group: hRTCommandQueue=%p, plan is %s, plan count %u, companion %s, return E_INVALIDARG (0x80070057)` | 计划为空、条目数为 0 且不要伴随队列，或条目数超过 4 |
| `pfnCreateCommandQueue: cannot create the video context group: hRTCommandQueue=%p, no host memory for %u bytes` | 组结构分配失败 |
| `pfnCreateCommandQueue: cannot create the video context group: hRTCommandQueue=%p, dev=%p has no kmod device (physical device %p), return E_FAIL (0x80004005)` | 设备没有可用的 kmod 设备 |
| `pfnCreateCommandQueue: video context group step %u of %u (context) failed: role %s, node %u, unit %u, hRTCommandQueue=%p, kmod video layer returned %d` | 建视频上下文失败；步号、总步数、角色、节点与单元都在行内 |
| `pfnCreateCommandQueue: video context group step %u of %u (fence %u) failed: role (none, a group fence), node 0, unit 0, hRTCommandQueue=%p, pan_wddm_fence_create returned %d` | 建组栅栏失败；`fence %u` 是 0、1、2 |
| `pfnCreateCommandQueue: video context group step %u of %u (companion queue) failed: role COMPANION, node 0, unit 0, hRTCommandQueue=%p, priority %u, PanVK returned VkResult %d (HRESULT 0x%08lx)` | 建伴随 PanVK 队列失败 |
| `pfnCreateCommandQueue: video context group step %u of %u (worker queue) failed: role WORKER_QUEUE, node 0, unit 0, hRTCommandQueue=%p, priority %u, PanVK returned VkResult %d (HRESULT 0x%08lx)` | 建 worker 专用 PanVK 队列失败；已建的上下文、栅栏与伴随队列按相反次序拆掉 |
| `pfnCreateCommandQueue: queue %p: QueueFlags=0x%x (%s) is rejected: %s, the video context group is not built, return E_INVALIDARG (0x80070057)` | 计划被拒：节点不在、该类没有能力或视频位多于一个 |
| `pfnCreateCommandQueue: queue %p: the video context group %p %s, the companion queue is %s, the group is destroyed, return E_FAIL (0x80004005)` | 组建成但查询不到伴随队列；组随即拆掉 |
| `d3d12: video-hw process queue %p: the video context group is not built (%s), the queue has one PanVK queue` | 处理队列在硬件单元可用时未建成上下文组（计划被拒、缺少视频后端、`group_create` 失败或查不到伴随队列），写原因后退回单条 PanVK 队列 |
| `pfnDestroyCommandQueue: video context group %p: dev=%p has no kmod device (physical device %p), the fences and contexts are not destroyed` | 拆组时 kmod 设备已不在；只释放组结构，不再调内核 |
| `video group %p: destroying the companion PanVK queue %p reported VkResult %d (HRESULT 0x%08lx, skip_wait %s)` | 拆伴随队列失败；拆除继续 |
| `video group %p: destroying the worker PanVK queue %p reported VkResult %d (HRESULT 0x%08lx, skip_wait %s)` | 拆 W 专用队列失败；拆除继续 |
| `video group %p: destroying fence %u (index %u) returned NTSTATUS 0x%08lx` | 拆一条组栅栏失败；拆除继续 |
| `video group %p: role %s (node %u, unit %u) is not waited to its last submitted fence value %llu: CPU wait returned %d` | 拆视频上下文之前 CPU 等作业栅栏失败；拆除继续 |
| `video: the kmod video layer reported a lost device: fence value %llu, nt 0x%08x, reason %s` | 视频一层在提交或等待中发现设备丢失 |

## 执行器的拒绝与失败行

| 日志行（原文） | 含义 |
|---|---|
| `video group %p: the process VM is not available (vk device %p, VM %p), the paging point is not noted and the submit continues` | 写表提交之前取不到进程 VM（`vk_dev` 或它的 `kmod.vm` 为空），不交分页点，仍然提交 |
| `video group %p: the kmod device %p is not the one of the logical device %p (kmod device %p), the paging point is not noted and the submit continues` | 组的 kmod 设备与逻辑设备的不是同一个，不交分页点，仍然提交 |
| `pfnExecuteCommandLists: video: invalid argument: hCommandQueue.pDrvPrivate is NULL, the batch is not submitted` | 队列句柄为空 |
| `pfnExecuteCommandLists: video: queue %p was not created, the batch is not submitted` | 队列对象没有建出 |
| `pfnExecuteCommandLists: %s queue %p has no device, the batch is not submitted` | 队列没有设备 |
| `pfnExecuteCommandLists: %s queue %p: device %p is removed, %u command list(s) dropped` | 设备已移除，整批丢弃；每台设备第一次丢弃一行 |
| `pfnExecuteCommandLists: %s queue %p: invalid argument: Count=%u but pCommandLists is NULL, the batch is not submitted, reported D3DDDIERR_DEVICEREMOVED (0x%08lx) via pfnSetErrorCb` | 列表数组为空而张数非 0 |
| `pfnExecuteCommandLists: %s queue %p: command list %u rejected: %s=%llu (%s), queue QueueFlags=0x%x, the batch is not submitted, reported D3DDDIERR_DEVICEREMOVED (0x%08lx) via pfnSetErrorCb` | 第几张列表不合格；字段取 `hCommandList`、`magic`、`closed` 或 `QueueFlags` |
| `pfnExecuteCommandLists: %s queue %p: this build has no video group backend (video table is %s, group_submit %s, group_gpu_wait %s, group_gpu_signal %s, companion_submit %s), %u command list(s) are not submitted, reported D3DDDIERR_DEVICEREMOVED (0x%08lx) via pfnSetErrorCb` | 后端视频子表缺项；逐项写出 `present` 或 `NULL` |
| `pfnExecuteCommandLists: %s queue %p has no video context group, %u command list(s) are not submitted` | 队列上没有上下文组 |
| `pfnExecuteCommandLists: %s queue %p: a record of kind %d has no executor row, the record is not executed, the rest of the batch is not executed` | 记录的种类越出执行器表 |
| `pfnExecuteCommandLists: %s queue %p: the executor for %s failed: HRESULT 0x%08lx, the record and the rest of the batch are not executed` | 一条记录的执行器失败；后面的记录不再执行 |
| `pfnExecuteCommandLists: %s queue %p submit of %u command list(s) failed: the executor returned HRESULT 0x%08lx, %s 0x%08lx via pfnSetErrorCb (a removal is reported at most once per device)` | 整批失败后的回报行；`%s` 取 `reporting` 或 `reported` |
| `pfnExecuteCommandLists: the video executor for %s is not implemented: the record is not executed, return E_NOTIMPL (0x80004001)` | 八行未实现的执行器；写出种类名 |
| `pfnExecuteCommandLists: a companion segment record is invalid: count=%u, the limit is %u, the record is not executed` | 伴随段记录的条数为 0 或超过 4 |

写表（`RKG_VID_SUB_PRIV`）：内核视频层执行的一段描述表。

执行器对后续模块提供的入口在参数或状态不合格时写出：

| 日志行（原文） | 含义 |
|---|---|
| `video executor: cannot submit: executor is %s, group is %s, queue is %s` | 写表提交缺少执行器、组或队列 |
| `video executor: cannot submit on the %s context: the video group backend is not complete` | 后端缺项 |
| `video executor: cannot submit on the %s context: table is NULL` | 写表为空 |
| `video executor: cannot join the %s context: the executor has no group` | 接力时没有组 |
| `video executor: cannot join the %s context: the video group backend is not complete` | 接力时后端缺项 |
| `video executor: cannot join the COMPANION queue: its completion point is the companion_done group fence, waited by the companion segment itself` | 用接力等伴随队列 |
| `video executor: cannot submit a companion segment: the executor has no group` | 伴随段缺少执行器或组 |
| `video executor: cannot submit a companion segment: %u command buffer(s), cmdbufs is %s` | 伴随段的命令缓冲为 0 条或数组为空 |
| `video executor: cannot submit a companion segment: the video group backend is not complete` | 伴随段的后端缺项 |
| `video executor: cannot queue a deferred segment: the executor has no group or queue` | 延后段缺少执行器、组或队列 |
| `video executor: cannot queue a deferred segment: job is %s, run is %s` | 延后段的任务或任务入口为空 |
| `video executor: cannot queue a deferred segment: the video group backend is missing %s` | 延后段的后端缺项；`%s` 逐项写 `名字=missing` |
| `video executor: %s queue %p: deferred segment %u (%s) is not queued: HRESULT 0x%08lx; the deferred_done fence is CPU signalled to %u (%s, HRESULT 0x%08lx)` | 工作线程没有接手；`X` 已由 CPU 信号，末两项写 `signalled` 或 `not signalled` |

## 视频处理分段提交与回退行

| 日志行（原文） | 含义 |
|---|---|
| `d3d12: video-hw queue %p: no-context fallback for %u segment(s)` | 含硬件段的处理列表交给无上下文组的队列执行，拼入后备命令缓冲一次提交；每条队列只写第一次 |
| `d3d12: video-hw seg_begin rejected: ...` | 列表无效、状态非录制、嵌套开段或种类/记录参数不合法 |
| `d3d12: video-hw seg_begin: list %p out of pool CPU memory (%zu bytes)` | 从命令池 CPU 内存区分配段记录失败，列表进出错态 |
| `d3d12: video-hw seg_end rejected: ...` | 列表无效、未在段中或状态非录制 |
| `d3d12: video-hw seg_run: kind=%d has no handler, fallback` | 该硬件种类在段执行表尚未登记处理器，按后备命令缓冲执行 |

## 延后段的拒绝与失败行

| 日志行（原文） | 含义 |
|---|---|
| `video segment probe switch: RK_D3D12_VIDEO_SEGMENT_PROBE=%s is not 0 or 1, the probe stays off` | 诊断开关的取值不是 0 或 1 |
| `video deferred worker: queue %p started (type %s)` | 队列第一次有延后段，工作线程启动 |
| `video deferred worker: queue %p: no host memory for %u bytes, the deferred segment is not queued` | 工作线程或登记结点分配失败 |
| `video deferred worker: queue %p: CreateThread failed (GetLastError %lu), the deferred segment is not queued` | 线程无法创建 |
| `video deferred worker: cannot queue a deferred segment: executor is %s, queue is %s, job is %s, run is %s` | 入队参数为空 |
| `video deferred worker: queue %p: no host memory for %u bytes, segment %u is not queued` | 任务结点分配失败 |
| `video deferred worker: queue %p: no host memory for %u payload bytes, segment %u is not queued` | 载荷副本分配失败 |
| `video deferred worker: queue %p is no longer accepting deferred segments (stop is set), segment %u is not queued` | 队列已停止接收 |
| `video deferred worker: queue %p: segment %u (job %s) failed: HRESULT 0x%08lx, the deferred_done fence is signalled to %u and the following segments run (later failures of this worker are counted, not written)` | 任务失败；第一次写完整行，之后只计数 |
| `video deferred worker: queue %p: CPU signalling the deferred_done fence to segment %u failed: HRESULT 0x%08lx (%s)` | CPU 信号失败；末一项是 `the segment ran`、`device removed` 等 |
| `video deferred worker: queue %p stopped (device_removed=%u)` | 拆队列时工作线程开始停止 |
| `video deferred worker: queue %p: deferred task failures: %u (scratch slot waits: %u)` | 线程结束时的失败汇总；没有失败时不写 |
| `video deferred worker: queue %p: segment %u: CPU waiting the companion_done fence to %llu for scratch slot %u failed: HRESULT 0x%08lx, the slot is not used (later failures of this worker are counted, not written)` | 暂存格的等待失败 |
| `video deferred worker: queue %p: the video group backend has no scratch allocation, segment %u cannot take a slot` | 后端没有暂存块的两项 |
| `video deferred worker: queue %p: segment %u: the scratch allocation of %llu bytes failed: HRESULT 0x%08lx, the segment has no slot` | 暂存块分配失败 |
| `video deferred worker: cannot submit on the %s context: a deferred segment submits on SHADOW_MAIN or SHADOW_AUX only` | 工作线程往非影子上下文提交 |
| `video deferred worker: cannot take a scratch slot: the worker has no current segment (queue %p)` | 任务之外取暂存格 |

## W 专用队列的拒绝与失败行

工作线程的三个入口（`d3d12_video_worker_cmdbuf_begin`、`_submit_wait`、`_cancel`）与后端的两项在这条队列上报出的行：

| 日志行（原文） | 含义 |
|---|---|
| `video worker queue: cannot take a command buffer: worker is %s, out_cmdbuf is %s` | 参数为空 |
| `video worker queue: queue %p: cannot %s: the call runs on thread %lu, the worker thread is %lu; these entries run inside job->run on the worker thread only` | 不在工作线程里调用；`%s` 取 `take a command buffer` 或 `submit a command buffer` |
| `video worker queue: queue %p: cannot take a command buffer: the worker has no current segment (the entry runs outside job->run)` / `video worker queue: queue %p: cannot submit a command buffer %p: the worker has no current segment (the entry runs outside job->run)` | 当前没有段号，进了入口但不在任务里 |
| `video worker queue: queue %p: cannot take a command buffer: one may still run at point %llu and the device is treated as removed` | 上一次提交可能仍在 GPU 上 |
| `video worker queue: queue %p: cannot take a command buffer: the device is removed` / `video worker queue: queue %p: cannot submit a command buffer %p: the device is removed, the command buffer is not submitted and stays reusable` | 设备已移除 |
| `video worker queue: queue %p: cannot take a command buffer: the backend is missing %s` / `video worker queue: queue %p: cannot submit a command buffer %p: the backend is missing %s` | 后端缺项；`%s` 逐项写 `名字=present` 或 `名字=NULL`（命令项四项、子表两项、读栅栏与 CPU 等两项） |
| `video worker queue: queue %p: cannot take a command buffer: %p is open and not submitted yet, hand it out before taking the next one` | 同一时刻取第二张 |
| `video worker queue: queue %p: cannot submit a command buffer %p: the open one is %p (open %u); only the one that begin handed out can be submitted` | 交出的不是打开的那一张 |
| `video worker queue: queue %p: creating the command pool failed: HRESULT 0x%08lx (memory exhausted or the pool cannot be built), no command buffer is handed out` | 建命令池失败 |
| `video worker queue: queue %p: taking a command buffer from pool %p (reuse %p) failed: HRESULT 0x%08lx, no command buffer is handed out` | 取用失败 |
| `video worker queue: queue %p: recording the closing barrier of command buffer %p failed: HRESULT 0x%08lx, the recording is ended and the command buffer is not submitted (the next segment reuses it)` | 关闭屏障录制失败 |
| `video worker queue: queue %p: ending command buffer %p failed: HRESULT 0x%08lx, the command buffer is not submitted (the next segment reuses it)` | 结束录制失败 |
| `video worker queue: queue %p: command buffer %p is not submitted: CPU waiting the seg_start fence to segment %u failed: HRESULT 0x%08lx (the device is removed or the wait itself failed; the command buffer stays reusable)` | 等段起点失败；设备置移除 |
| `video worker queue: queue %p: submitting command buffer %p failed: the backend is out of memory in the batch (HRESULT 0x%08lx), nothing is submitted and the point does not advance` | 提交回 `E_OUTOFMEMORY`；设备不置移除 |
| `video worker queue: queue %p: submitting command buffer %p failed: HRESULT 0x%08lx, the point does not advance and the device is marked removed` | 提交回其它失败；设备置移除 |
| `video worker queue: queue %p: CPU waiting the completion timeline of point %llu (timeout %u ms) failed: HRESULT 0x%08lx, the command buffer may still run and the device is marked removed` | 等完成超时、移除或其它失败；命令缓冲可能仍在 GPU 上，命令池不拆 |
| `video worker queue: cannot cancel command buffer %p: the worker is %s, the open command buffer is %s; nothing is ended` | 取消的不是打开的那一张 |
| `video worker queue: queue %p: command buffer %p is recorded but the backend has no cmdbuf_end: the recording is not ended` | 取消时后端没有结束录制的项 |
| `video worker queue: queue %p: ending command buffer %p during the cancel failed: HRESULT 0x%08lx` | 取消时结束录制失败 |
| `video deferred worker: queue %p: segment %u (job %s) returned with its worker command buffer unsubmitted: the recording is ended and the next segment reuses the command buffer (later cases are counted, not written)` | 任务返回时还有未交出的命令缓冲；工作线程替它结束录制 |
| `video worker queue submit refused: group is %p, worker queue is %p, return E_INVALIDARG (0x80070057)` / `video worker queue submit refused: group %p submitted %u command buffer(s), cmdbufs is %p, out_point is %p, return ...` | 后端提交的参数不合格 |
| `video worker queue submit failed: group %p, queue %p, %u command buffer(s), PanVK returned VkResult %d (HRESULT 0x%08lx), the point does not advance` | 后端提交失败 |
| `video worker queue wait refused: group is %p, worker queue is %p, return E_INVALIDARG (0x80070057)` | 后端等待的组或队列为空 |
| `video worker queue wait failed: group %p, queue %p, point %llu, timeout %u ms, PanVK returned VkResult %d (HRESULT 0x%08lx)` | 后端等待失败（超时为 `DXGI_ERROR_WAIT_TIMEOUT`） |

提交之前的分片等待会让后端的 `video group CPU wait failed: group %p, fence %d, value %llu, timeout %u ms, return %d (HRESULT 0x%08lx)` 行出现一次（超时为 `DXGI_ERROR_WAIT_TIMEOUT`，0x887a0027）。这一行在这里不表示失败：它只说明这一片 100 毫秒内段起点没有到，工作线程随即再核一次设备与栅栏；先读栅栏已到点时不进等待，因此段起点已经发出时不会出现这一行。

同一行在 `video segment order probe` 的读回里也会出现。`fence` 一格写 `which_fence` 的枚举值：`D3D12_VIDEO_FENCE_SEG_START`（P）为 0，`D3D12_VIDEO_FENCE_DEFERRED_DONE`（X）为 1，`D3D12_VIDEO_FENCE_COMPANION_DONE`（Q）为 2。探针第一次等本段的 P，回超时（`p_wait=timeout`）时写 `fence 0`；第二次以 0 毫秒的上限查伴随段的 Q，Q 未到点（`order=violated`）时写 `fence 2`。这一行不写 X：探针与工作线程的 CPU 等都不等 X，X 由工作线程在任务返回之后信号。

两种失败不是一回事。`p_wait=timeout` 只说明本段的 P 在 100 毫秒内没有到点、读回没有完成；此时 `order` 写 `unknown`，对契约是否成立不作判断。`order=violated` 表示 P 已到点而伴随段的 Q 仍未到点，主上下文没有按"等 Q 再信号 P"的次序执行；只有这一种情形表示契约在开发板上没有成立，而不是分片的正常现象。

这一行由 `d3d12_log_once` 写出：同一调用点的同一原因只写第一次，其后只计数、不再写行。后端 CPU 等失败的各条路径共用一个原因，因此一次运行中这一行最多出现一次，写的是这次运行里第一次失败的 CPU 等；其后的分片等待超时与探针的两种失败都不再写行。

## 诊断行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `video companion segment: group %p submitted %u command buffer(s) at point %llu, companion_done %llu` | 一段伴随段交出 | 详细开关打开时每段一行 |
| `video group CPU signal: group %p fence %d value %llu` | 一条组栅栏由 CPU 信号 | 详细开关打开时每次一行 |
| `video scratch created: group %p, handle %p, %llu bytes, CPU %p, GPU 0x%llx` | 暂存块建成 | 详细开关打开时一次一行 |
| `video deferred worker: queue %p: scratch block created: %u slots of %u bytes, GPU address 0x%llx` | 工作线程建出暂存块 | 每次建块一行 |
| `video worker queue: queue %p: first command buffer completed at point %llu in %llu us` | W 专用队列上第一次成功的提交：完成点与这一段的耗时（微秒） | 每条队列第一次成功提交一行 |
| `video deferred worker: queue %p: the command pool %p is left: a command buffer may still run at point %llu` | 拆队列时命令池留着不拆：有一次提交可能仍在 GPU 上 | 等待失败或超时之后拆队列时一行 |
| `video worker queue probe queue=%s k=%u submit_wait_us=%llu hr=0x%08lx` | W 专用队列的一次往返：`queue` 是队列类型，`k` 是这一个空延后段的段号，`submit_wait_us` 是取用、录制、关闭、等段起点、提交与等到完成的总耗时（微秒），`hr` 是回值（成功为 0） | 诊断开关打开时前 8 个空延后段各一行 |
| `video segment probe queue=%s k=%u companion_us=%u deferred_signal_to_gpu_us=%llu` | 一对探针段的读数。`queue`：队列类型。`k`：空延后段的段号。`companion_us`：执行器发出空伴随段四步（主上下文信号 P、伴随队列等 P、伴随队列信号 Q、主上下文等 Q）的 CPU 耗时（微秒）。`deferred_signal_to_gpu_us`：从工作线程 CPU 信号 X = k 之前一刻，到 CPU 等到量时段的 P ≥ k + 1 为止（微秒）。量时段是执行器在同一批里紧跟主上下文"等 X ≥ k"放的一个 P = k + 1 信号。这一项量的是"X 放行主上下文，主上下文下一包完成"，不含应用下一次提交之前的间隔。等待超过 100 ms（`D3D12_VIDEO_PROBE_WAIT_MS`）时写已过的时间 | 诊断开关打开时前 8 对，每对一行 |
| `video segment probe: queue %p: CPU waiting the seg_start fence for segment %u (the timing segment right after the wait on deferred_done %u) failed: HRESULT 0x%08lx, the line reports the elapsed time` | 探针等量时段的 P 失败：`segment` 是量时段的段号，括号内是空延后段的段号；超时为 `DXGI_ERROR_WAIT_TIMEOUT`（0x887a0027） | 诊断开关打开且等待失败时一行 |
| `pfnExecuteCommandLists: %s queue %p: the GPU signal of the seg_start fence to %u after the empty deferred segment %u of the video segment probe failed: HRESULT 0x%08lx, the probe line of this pair reports the wait timeout` | 量时段的 P 信号失败；这一对的读数行随后写 100 ms 的等待上限 | 诊断开关打开且失败时一行 |
| `pfnExecuteCommandLists: %s queue %p: the empty companion segment of the video segment probe failed: HRESULT 0x%08lx, this pair of probe segments is skipped` | 探针的空伴随段失败 | 诊断开关打开且失败时一行 |
| `pfnExecuteCommandLists: %s queue %p: the empty deferred segment of the video segment probe failed: HRESULT 0x%08lx, the probe pair is not appended` | 探针的空延后段失败 | 诊断开关打开且失败时一行 |
| `video segment order probe queue=%s companion_k=%u deferred_k=%u p_wait=%s order=%s` | 一对探针段里"主上下文等 Q 是否挡住了延后段的信号 P"的读数。`companion_k`：空伴随段的段号 k；`deferred_k`：空延后段的段号 k + 1。`p_wait`：工作线程 CPU 等本段的 P ≥ k + 1 的结果：`ok`、`timeout`（超过 100 ms）或 `0x%08lx`（其它失败）。`order`：P 到点之后用 0 毫秒的上限查伴随段的 Q ≥ k 的结果，`ok` 或 `violated`；`p_wait` 不是 `ok` 时写 `unknown` | 诊断开关打开时前 8 对，每对一行 |
| `video segment order probe: queue %s: companion segment %u, deferred segment %u: CPU waiting the companion_done fence to %u after the seg_start fence reached %u failed: HRESULT 0x%08lx, the deferred segment started before the companion segment completed` | `order=violated` 的失败行：两个段号、Q 要等的值与返回码 | 诊断开关打开且 Q 未到点（含超时）时一行 |

## 记录种类与执行器表

记录的种类在 `d3d12_video_cmd.h` 的 `enum d3d12_video_cmd_kind`，执行器表在 `d3d12_video_exec_table.c`，按种类取下标，共 `D3D12_VIDEO_EXEC_TABLE_ROWS` 行，即 10 行，下标 0 不用，九个种类从 1 起，最后一行是 `SET_PREDICATION`：

| 下标 | 种类 | 载荷 | 本模块的执行器 |
|---|---|---|---|
| 1 | `D3D12_VIDEO_CMD_COMPANION` | `struct d3d12_video_cmd_companion`：命令缓冲数组与条数 | `video_exec_companion`（实现） |
| 2 | `D3D12_VIDEO_CMD_DECODE_FRAME` | 解码一帧的参数块 | 未实现（`E_NOTIMPL`） |
| 3 | `D3D12_VIDEO_CMD_ENCODE_FRAME` | 编码一帧的参数块 | 未实现 |
| 4 | `D3D12_VIDEO_CMD_RESOLVE_ENCODER_METADATA` | 编码元数据解析的参数块 | 未实现 |
| 5 | `D3D12_VIDEO_CMD_WRITE_BUFFER_IMMEDIATE` | 立即写入的参数块 | 未实现 |
| 6 | `D3D12_VIDEO_CMD_BEGIN_QUERY` | 开始查询的参数块 | 未实现 |
| 7 | `D3D12_VIDEO_CMD_END_QUERY` | 结束查询的参数块 | 未实现 |
| 8 | `D3D12_VIDEO_CMD_RESOLVE_QUERY_DATA` | 汇集查询数据的参数块 | 未实现 |
| 9 | `D3D12_VIDEO_CMD_SET_PREDICATION` | 设谓词的参数块 | 未实现 |

一条记录由 `struct d3d12_video_cmd_record` 头（种类、载荷字节数、下一条）与载荷组成，头按 16 字节取整，载荷从取整处开始。为 `COMPANION` 的记录一段最多放 4 条命令缓冲（`D3D12_VIDEO_CMD_COMPANION_CMDBUFS`）。

## 角色与栅栏名

角色名由 `d3d12_video_role_name` 给出，写在建成行、失败行与查询结果里：

| 角色 | 日志名 | 含义 |
|---|---|---|
| `D3D12_VIDEO_ROLE_MAIN` | `MAIN` | 主上下文，段起点 P 在这里信号 |
| `D3D12_VIDEO_ROLE_AUX` | `AUX` | 解码的 AV1 上下文（VDPU981），节点在时才有 |
| `D3D12_VIDEO_ROLE_SHADOW_MAIN` | `SHADOW_MAIN` | 主上下文的影子上下文，延后段在这里提交 |
| `D3D12_VIDEO_ROLE_SHADOW_AUX` | `SHADOW_AUX` | AUX 的影子上下文，AV1 的延后段在这里提交 |
| `D3D12_VIDEO_ROLE_COMPANION` | `COMPANION` | 伴随 PanVK 队列，不是视频上下文；在 `companion_main` 为真时作为主角色 |
| `D3D12_VIDEO_ROLE_WORKER_QUEUE` | `WORKER_QUEUE` | 工作线程专用的节点 0 PanVK 队列：只承载工作线程录的命令缓冲，不承载任何组栅栏 |
| `D3D12_VIDEO_ROLE_SHADOW_LEG` | `SHADOW_LEG` | VDPU121 的影子上下文 |
| `D3D12_VIDEO_ROLE_SHADOW_JPG` | `SHADOW_JPG` | RKJPEGD 的影子上下文 |
| `D3D12_VIDEO_ROLE_HW_RGA3` | `HW_RGA3` | 视频处理的 RGA3 上下文 |
| `D3D12_VIDEO_ROLE_HW_IEP2` | `HW_IEP2` | 视频处理的 IEP2 上下文 |

三条组栅栏在 `enum d3d12_video_fence_select` 的前三项：`D3D12_VIDEO_FENCE_SEG_START`（P）、`D3D12_VIDEO_FENCE_DEFERRED_DONE`（X）、`D3D12_VIDEO_FENCE_COMPANION_DONE`（Q）。其后八项是各角色的作业栅栏：`JOB_MAIN`、`JOB_AUX`、`JOB_SHADOW_MAIN`、`JOB_SHADOW_AUX`、`JOB_SHADOW_LEG`、`JOB_SHADOW_JPG`、`JOB_HW_RGA3`、`JOB_HW_IEP2`。

## 对外函数

后端表的视频子表与 PanVK 一侧的入口（`d3d12_video_backend.h`、`d3d12_video_queue_panvk.c`）：

| 名字 | 内容 |
|---|---|
| `d3d12_vp_hw_available(f, unit)` | 查询适配器的视频事实下 RGA3（7）或 IEP2（8）是否可用（`d3d12_vp_hw.h`） |
| `d3d12_vp_hw_seg_begin(list, kind, proc, rec, bytes, out_cmdbuf)` | 结束当前主线命令缓冲、在池 CPU 内存区记录一段硬件段并取后备命令缓冲（`d3d12_vp_hw.h`） |
| `d3d12_vp_hw_seg_end(list)` | 结束后备命令缓冲并取回新的主线命令缓冲继续录制（`d3d12_vp_hw.h`） |
| `d3d12_vp_hw_seg_run(ex, seg)` | 按段种类调段执行表；未登记或无处理函数时返回 `S_FALSE` 走后备 |
| `d3d12_vp_hw_execute_batch(dev, queue, backend_queue, cmd_lists, list_count, ...)` | 在提交锁内交替执行主线片段、段执行表与 `S_FALSE` 后备命令缓冲 |
| `d3d12_vp_hw_queue_totals(queue, out)` | 只读查询处理队列的四项硬件段合计计数 |
| `d3d12_vp_hw_queue_gone_register`、`_unregister`、`_gone` | 队列上下文组销毁时通告会话清理失效组句柄的线程安全回调表 |
| `d3d12_video_group_plan_build(queue_type, nodes, classes, plan, reason)` | 按队列类型给出上下文组计划；收下返回 1，拒绝返回 0 并写原因短语（`d3d12_video_queue_rules.h`） |
| `d3d12_video_group_plan_add(plan, role, node, unit)` | 向计划追加一项；超过 6 项时不写入 |
| `d3d12_panvk_video_group_create(dev, h_rt_command_queue, plan, priority, out_group)` | 在建队列的区段内按 `companion_main` 次序建组；失败时按相反次序拆掉已建的部分 |
| `d3d12_panvk_video_group_destroy(dev, group, skip_wait)` | 按建立的相反次序拆组；`skip_wait` 为真时跳过 CPU 等待 |
| `d3d12_panvk_video_group_info(group, info)` | 只读查询：每个角色的节点、单元、句柄与建成耗时，三条栅栏的当前值 |
| `d3d12_panvk_video_group_submit(group, role, table, table_bytes, frame, tag, out_fence)` | 在一个角色的上下文上提交一张写表，交出作业值 |
| `d3d12_panvk_video_group_gpu_wait(group, role, which_fence, value)` | 在一个角色的上下文上 GPU 等一条组栅栏或作业栅栏 |
| `d3d12_panvk_video_group_gpu_signal(group, role, which_fence, value)` | 同上，信号 |
| `d3d12_panvk_video_group_fence_read(group, which_fence)` | 读一条组栅栏的当前值；作业栅栏与空组返回 0 |
| `d3d12_panvk_video_companion_submit(group, cmdbufs, count, which_wait_fence, wait_value, signal_value)` | 一段伴随段：等、提交、信号 Q |
| `d3d12_panvk_video_group_cpu_signal(group, which_fence, value)` | 由 CPU 信号一条组栅栏；作业栅栏拒绝 |
| `d3d12_panvk_video_group_cpu_wait(group, which_fence, value, timeout_ms)` | 由 CPU 等一条组栅栏或作业栅栏；超时返回 `DXGI_ERROR_WAIT_TIMEOUT` |
| `d3d12_panvk_video_scratch_create(group, bytes, out_cpu, out_gpu_va, out_handle)` | 建一块 CPU 可见的内部缓冲 |
| `d3d12_panvk_video_scratch_destroy(group, handle)` | 拆掉暂存块；句柄为空时什么都不做 |
| `d3d12_panvk_video_worker_queue_submit(group, cmdbufs, count, out_point)` | W 专用队列上的一段提交，交出完成时间线上的点；不访问任何组栅栏 |
| `d3d12_panvk_video_worker_queue_wait(group, point, timeout_ms)` | CPU 等 W 专用队列的完成时间线到达 point；point 为 0 时不进内核 |

执行器与延后段（`d3d12_video_exec.h`、`d3d12_video_deferred.h`）：

| 名字 | 内容 |
|---|---|
| `d3d12_video_exec_execute(hCommandQueue, Count, pCommandLists)` | 解码与编码两张视频队列表的提交入口 |
| `d3d12_video_exec_init(ex, dev, queue, queue_type, main_role)` | 就地构造执行器并指定主上下文角色（`MAIN` 或 `COMPANION`） |
| `d3d12_video_exec_submit(ex, role, table, frame, tag, out_fence)` | 取段号、`ex->main_role` 信号 P、从属上下文等 P 后提交 |
| `d3d12_video_exec_join(ex, role, fence_value)` | `ex->main_role` 等从属上下文的作业值 |
| `d3d12_video_exec_companion(ex, cmdbufs, count, wait_on)` | 一段伴随段；`wait_on` 取 `D3D12_VIDEO_WAIT_SEG_START` 或 `D3D12_VIDEO_WAIT_DEFERRED_DONE`。成功返回时"主上下文等 Q ≥ k"已排上，此后开的段的 P 都排在它之后（见 [design.md](design.md) 的"与前面各段的先后"） |
| `d3d12_video_exec_defer(ex, job)` | 一段延后段：信号 P、等 X、交给工作线程。要排在某个伴随段之后时先调 `d3d12_video_exec_companion`，回 `S_OK` 再调本函数，返回失败时不调 |
| `d3d12_video_exec_shutdown(queue, device_removed)` | 拆队列前停掉本队列的工作线程 |
| `d3d12_video_worker_enqueue(ex, job, segment)` | 把一段延后段交给工作线程；第一次入队时建线程 |
| `d3d12_video_worker_submit(w, role, table, frame, tag, out_fence)` | 工作线程在影子上下文上等 P 后提交 |
| `d3d12_video_worker_cpu_wait(w, which_fence, value, timeout_ms)` | 工作线程由 CPU 等一条栅栏 |
| `d3d12_video_worker_scratch(w, out_cpu, out_gpu_va)` | 本段在暂存块里的一格 |
| `d3d12_video_worker_cmdbuf_begin(w, out_cmdbuf)` | 在 W 专用队列上取一张已开始录制的命令缓冲 |
| `d3d12_video_worker_cmdbuf_submit_wait(w, cmdbuf)` | 关闭、CPU 等本段段起点、交给 W 专用队列并 CPU 等到完成 |
| `d3d12_video_worker_cmdbuf_cancel(w, cmdbuf)` | 结束录制、不提交 |
| `d3d12_video_worker_lookup_for_test(queue)` | 只供单测：取一条队列的工作线程 |
| `d3d12_video_worker_shutdown(w, device_removed)` | 排空并结束一个工作线程 |
| `d3d12_video_segment_probe_enabled()` | 诊断开关当前是否打开；第一次调用时读一次 |
| `d3d12_video_segment_probe_next()` | 这一对探针段在本进程里是第几次（从 1 起） |

视频列表（`d3d12_video_list.h`）：

| 名字 | 内容 |
|---|---|
| `d3d12_video_list_create`、`_destroy`、`_reset`、`_close` | 解码与编码列表的建、拆、复位与关闭 |
| `d3d12_video_list_record(hCommandList, entry, out)` | 录制入口的先导：核对句柄与录制态，出错态按"忽略"接受 |
| `d3d12_video_list_append(list, kind, bytes)` | 在分配器的 CPU 内存里追加一条记录，交出 16 字节对齐的载荷 |
| `d3d12_video_list_copy(list, src, bytes)` | 把一块参数拷进同一份内存 |
| `d3d12_video_list_companion_cmdbuf(list)` | 当前伴随段的 PanVK 命令缓冲；上一条记录不是伴随段时开新的一段 |
| `d3d12_video_list_fail(list, hr, fmt, ...)` | 置列表错误：每次录制只报一次，原因行只写一次 |
| `d3d12_video_list_queue_type(list)` | 列表的队列类型：那一个视频位（去掉附带的 3D、计算、复制位） |
| `d3d12_video_list_is_created`、`_submittable`、`_state`、`_first_record`、`_record_count`、`_handle_is_video` | 只读查询 |
| `d3d12_video_list_pool_destroyed(list, pool)` | 池先于列表销毁时由分配器调用：列表丢掉池与记录的指针并进入出错态 |

## 开关

| 开关 | 位置与取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `RK_D3D12_VIDEO_SEGMENT_PROBE` | 进程的环境变量。`1` 为开，`0` 或不设为关；其它取值按关并写一行原因（带原值）。开时每批成功执行之后追加一段空伴随段与一段空延后段；前 8 批再追加一个量时段（主上下文只信号 P，多用一个段号）。关时不追加任何段，也不多发任何信号 | 关（未设） | 第一次执行需判断开关的批次时读一次，之后只读缓存值 |
