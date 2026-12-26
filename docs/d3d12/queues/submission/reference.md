# 提交的参考

上级：[提交](README.md)。流程与设计选择见 [design.md](design.md)。

## 前端入口

`pfnExecuteCommandLists` 声明在 `src/panfrost/d3d12/d3d12_queue.h`，实现在 `src/panfrost/d3d12/d3d12_queue.c`，由 `d3d12_queue_area.c` 装进命令队列表（`D3D12DDI_COMMAND_QUEUE_FUNCS_CORE_0001` 的第一项）。

| 入口 | 入参 | 返回 | 说明 |
|---|---|---|---|
| `pfnExecuteCommandLists` | `D3D12DDI_HCOMMANDQUEUE`、`UINT Count`、`const D3D12DDI_HCOMMANDLIST *pCommandLists` | 无（DDI 无返回值） | `Count` 为 0 时什么都不做；否则逐张校验可提交对象，合格时按次序拼接命令缓冲，在队列的锁内一次交给后端 |

- 校验失败与提交失败都经 `dev->um_callbacks.pfnSetErrorCb(dev->hRTDevice, hr)` 交给运行时。核心层回调表没有 `pfnSetErrorCb` 时只写一行原因。
- 只报 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED` 两种（理由见 [design.md](design.md) 的"失败时的行为"）：拼接命令缓冲的分配失败与后端回 `E_OUTOFMEMORY` 时报 `E_OUTOFMEMORY`（不置位）；列表数组为空而条数非 0、可提交对象校验失败、没有队列后端与其余提交失败报 `D3DDDIERR_DEVICEREMOVED`，并把设备标成已移除。置位之后每台设备只报一次，之后到来的批整批丢弃并计数（[设备移除与恢复的设计](../../integration/device-removed/design.md)）。
- 设备已移除时，入口不再校验列表：整批丢弃，丢弃的批数加一，每台设备第一次丢弃写一行。
- 提交次数与最后一个信号点只在后端成功时更新。

## 可提交对象

`src/panfrost/d3d12/d3d12_queue.h` 定义：

| 名称 | 值或类型 | 用途 |
|---|---|---|
| `D3D12_QUEUE_SUBMITTABLE_MAGIC` | `0x5355424D`（"SUBM"） | 可提交对象的魔数 |
| `struct d3d12_queue_submittable` | 结构 | 命令列表对象以它为首成员 |
| `magic` | `uint32_t` | 须等于上面的常量 |
| `closed` | `bool` | 须为真 |
| `type` | `D3D12DDI_COMMAND_LIST_TYPE` | 须为 `D3D12DDI_COMMAND_LIST_TYPE_DIRECT` |
| `queue_flags` | `D3D12DDI_COMMAND_QUEUE_FLAGS` | 类型须与队列的类型相同（两边取 `d3d12_queue_flags_type` 的结果，不比原值） |
| `cmdbuf_count` | `uint32_t` | 命令缓冲条数 |
| `cmdbufs` | `void *const *` | `VkCommandBuffer` 数组；条数非 0 时不能为空 |
| `query_heap_count` | `uint32_t` | 录制时用到、还没有初始化的时间戳查询堆个数 |
| `query_heaps` | `struct d3d12_query_heap *const *` | 查询堆数组；个数非 0 时不能为空，提交入口逐个调 `d3d12_query_heap_claim_init` 认领 |

## 接口

入口声明在 `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_queue.h`）的"队列"一节，实现在 `src/panfrost/vulkan/panvk_d3d12_queue.c`。

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_queue_submit` | 队列已建好；`init_query_pool_count` 为 0 时 `init_query_pools` 可以为 NULL，否则非空、每项是 `panvk_d3d12_internal_query_pool_create` 交出的池；`count` 为 0 时 `cmdbufs` 可以为 NULL，否则非空、每个都是这块内部逻辑设备上录好的 `VkCommandBuffer`；`out_point` 非空；同一条队列的提交由调用方串行化 | 成功 `VK_SUCCESS`，经 `out_point` 交出信号点；参数为空 `VK_ERROR_INITIALIZATION_FAILED`；命令缓冲数组分配失败 `VK_ERROR_OUT_OF_HOST_MEMORY`；建初始化命令池、取用、等待（超时 `VK_TIMEOUT`）或录制初始化命令缓冲失败时返回那一步的 `VkResult`，整批不交；提交失败返回它的 `VkResult`；失败时点不前进、`out_point` 不写 | 不改所有权；命令缓冲在这次提交完成之前不得复位或释放，查询池在这次提交完成之前不得销毁 |
| `panvk_d3d12_internal_queue_submit_markers` | 与 `panvk_d3d12_internal_queue_submit` 相同，另带 `markers`（可以为 NULL，为空时与原入口相同）；队列的提交模式须为 `VK_QUEUE_SUBMIT_MODE_IMMEDIATE` | 与 `panvk_d3d12_internal_queue_submit` 相同；丢弃标记不使提交失败 | 不改所有权；`markers` 及其数组只在这次提交期间有效，最后一个提交包带它 |

- 参数：`queue` 是 `panvk_d3d12_internal_queue_create` 交出的不透明指针；`init_query_pools` 与 `init_query_pool_count` 是本批要初始化的查询池；`cmdbufs` 与 `count` 是这批命令缓冲；`out_point` 是这次提交的信号点。
- 有要初始化的查询池时，队列自有的初始化命令缓冲排在这批命令缓冲之前，与它们在同一个 `VkSubmitInfo2` 里（[design.md](design.md) 的"查询池初始化的命令缓冲"）。
- 提交点从 1 起，每次成功提交加 1。0 个命令缓冲的提交也推进一个点。
- 提交是同步的：返回时命令已经交到队列的内核上下文。

## 后端表

设备后端表的提交项在 `src/panfrost/d3d12/d3d12_device_backend.h` 的 `struct d3d12_device_backend`（主表）里，实现在 `src/panfrost/d3d12/d3d12_queue_panvk.c`。

| 入口 | 入参 | 返回 | 说明 |
|---|---|---|---|
| `queue_submit` | 设备、队列、要初始化的查询池数组与个数、命令缓冲数组、条数、输出信号点 | 成功 `S_OK` 并经输出交出信号点；参数为空 `E_FAIL`；提交失败按折算规则返回 | 调 `panvk_d3d12_internal_queue_submit`；同一条队列的提交由前端串行化 |
| `queue_submit_markers` | 与 `queue_submit` 相同，另带一次提交的标记数据（可以为 NULL） | 与 `queue_submit` 相同；丢弃标记不使提交失败 | 调 `panvk_d3d12_internal_queue_submit_markers`；标记只挂在这次提交的最后一个提交包上 |

- 折算规则：`VK_ERROR_OUT_OF_HOST_MEMORY` 与 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 折算成 `E_OUTOFMEMORY`，`VK_ERROR_DEVICE_LOST` 折算成 `DXGI_ERROR_DEVICE_REMOVED`，`VK_TIMEOUT` 折算成 `DXGI_ERROR_WAIT_TIMEOUT`，其余失败折算成 `E_FAIL`。失败原因由 PanVK 一侧写出。

## 日志行

| 日志行 | 触发 | 频次 |
|---|---|---|
| `device <地址> removed: first seen at <地方>, HRESULT 0x<值> (<码名>); later submissions are dropped and reported at most once` | 第一次置位；括号里是码名，不在表里时写 `other` | 每台设备一次 |
| `pfnExecuteCommandLists: queue <地址>: device <地址> is removed, <n> command list(s) dropped` | 设备已移除时第一次丢弃一批 | 每台设备一次 |
| `panvk_d3d12: queue submit rejected: queue is <NULL 或 valid>, completion timeline is <NULL 或 valid>, out_point is <NULL 或 valid>, <n> command buffer(s), command buffer array is <NULL 或 valid>, <n> query pool(s) to initialize, query pool array is <NULL 或 valid>` | 参数为空：队列、完成时间线或输出指针为空，或命令缓冲数组、查询池数组为空而个数非 0 | 只写第一次 |
| `panvk_d3d12: queue <地址>: submit of <n> command buffer(s) (<n> query pool(s) to initialize) failed (VkResult <值>), point stays at <点>` | 提交失败；条数含初始化命令缓冲 | 每次 |
| `panvk_d3d12: queue <地址>: markers dropped: the queue submit mode is <n>, not VK_QUEUE_SUBMIT_MODE_IMMEDIATE (log type <n>, RenderCBSequence <n>, <n> batch(es), <n> history buffer(s)); later drops for this reason are only counted` | 带标记的提交遇到非立即提交模式 | 只写第一次 |
| `panvk: queue <地址> (hContext=0x<值>): markers dropped: this submission has no packet (log type <n>, RenderCBSequence <n>, <n> batch(es), <n> history buffer(s)); later drops for this reason are only counted` | PanVK 分包时这次提交一个提交包也没有 | 每条队列只写第一次 |
| `panvk_d3d12: queue <地址>: query pool init: <步骤> failed (VkResult <值>), <n> query pool(s) not initialized` | 建初始化命令池（`creating the command pool`）、取命令缓冲（`allocating command buffer <i>`）、等它上一次的点（`waiting for point <点> of command buffer <i>`）、开始录制（`starting command buffer <i>`）或结束录制（`ending command buffer <i>`）失败 | 每次 |
| `panvk_d3d12: queue <地址>: query pool init: query pool <i> of <n> (<地址>) rejected (VkResult <值>)` | 初始化名单里有空池 | 每次 |
| `panvk_d3d12: queue <地址>: submit of <n> command buffer(s) failed: no host memory for the command buffer array` | 命令缓冲超过 8 条且堆分配失败 | 每次 |
| `pfnExecuteCommandLists: cannot submit: device is <NULL 或 valid>, queue is <NULL 或 valid>, out_point is <NULL 或 valid>, <n> command buffer(s), <n> query pool(s) to initialize` | 后端提交的参数为空 | 每次 |
| `pfnExecuteCommandLists: submit of <n> command buffer(s) with <n> query pool(s) to initialize failed (VkResult <值>, HRESULT 0x<值>)` | 后端提交失败（含初始化失败） | 每次 |
| `pfnExecuteCommandLists: command list <i> rejected: query_heaps=NULL while query_heap_count=<n>, the batch is not submitted, reported D3DDDIERR_DEVICEREMOVED (0x88760870) via pfnSetErrorCb` | 可提交对象的查询堆数组为空而个数非 0 | 只写第一次 |
| `pfnExecuteCommandLists: cannot collect <n> query heap(s) to initialize: no host memory, the batch is not submitted, reported E_OUTOFMEMORY via pfnSetErrorCb` | 认领名单的堆分配失败 | 只写第一次 |
| `pfnExecuteCommandLists: queue <地址>: query heap <地址> (<n> queries) was not initialized: the batch with <n> query heap(s) to initialize failed, backend returned HRESULT 0x<值>` | 本批有认领到的堆而提交失败，每个堆一行 | 只写第一次，之后计数 |
| `pfnExecuteCommandLists: queue <地址>: query heap <地址> initialized at the front of submission point <点>: <n> queries reset and written once` | 本批初始化了这个堆（详细开关） | 每次 |
| `pfnExecuteCommandLists: command list <i> rejected: <字段>=<值> (<原因短语>), queue QueueFlags=0x<x>, the batch is not submitted, reported D3DDDIERR_DEVICEREMOVED (0x88760870) via pfnSetErrorCb` | 第 i 张命令列表的可提交对象不合格；`queue QueueFlags` 是队列的原值，类型不符时与列表的原值对照 | 同一原因只写第一次 |
| `pfnExecuteCommandLists: invalid argument: Count=<n> but pCommandLists is NULL, the batch is not submitted, reported D3DDDIERR_DEVICEREMOVED (0x88760870) via pfnSetErrorCb` | 条数非 0 而列表数组为空 | 只写第一次 |
| `pfnExecuteCommandLists: cannot collect <n> command buffer(s): no host memory, the batch is not submitted` | 拼接命令缓冲的堆分配失败 | 只写第一次 |
| `pfnExecuteCommandLists: queue <地址> submit of <n> command buffer(s) failed: backend returned HRESULT 0x<值>, <reporting 或 reported> 0x<值> via pfnSetErrorCb (a removal is reported at most once per device)` | 后端提交失败，前端折算后回报；要置位时写 `reporting`，只报 `E_OUTOFMEMORY` 时写 `reported` | 同一原因只写第一次 |
| `pfnExecuteCommandLists: this build has no queue backend, <n> command buffer(s) are not submitted, reported D3DDDIERR_DEVICEREMOVED (0x88760870) via pfnSetErrorCb` | 设备后端表没有提交项 | 只写第一次 |
| `pfnExecuteCommandLists: queue <地址> was not created (magic 0x<值>), the batch is not submitted` | 队列对象没有建出 | 只写第一次 |
| `pfnExecuteCommandLists: invalid argument: hQueue.pDrvPrivate is NULL, the batch is not submitted` | 队列私有内存为空 | 只写第一次 |

- 拒绝行写出对象、字段与取值；同一原因只在第一次写出，之后只计数（计数不写日志）。
- 提交失败时写出 `VkResult` 与保持不变的点。折算成 `HRESULT` 与经 `pfnSetErrorCb` 回报是前端的事，见 [design.md](design.md) 的"失败时的行为"。
