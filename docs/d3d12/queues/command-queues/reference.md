# 命令队列的参考

上级：[命令队列](README.md)。校验规则与取值见 [design.md](design.md)。

## 纯函数

全部在 `src/panfrost/d3d12/d3d12_queue_rules.h`（header-only，`static inline`），只依赖 `d3d12umddi.h` 的类型，不依赖 PanVK 与 kmod。

| 函数 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `d3d12_queue_desc_valid` | `const D3D12DDIARG_CREATECOMMANDQUEUE_0050 *`，可选的 `struct d3d12_queue_rules_error *` | 收下 1，拒绝 0 | 按固定次序校验四个字段；拒绝时把第一个不合格的字段名、原值与原因短语写进错误结构 |
| `d3d12_queue_flags_type` | `D3D12DDI_COMMAND_QUEUE_FLAGS` | `D3D12DDI_COMMAND_QUEUE_FLAG_3D`、`_COMPUTE`、`_COPY` 之一；三位都没有时 0 | 队列类型：三位中最高的一位（3D 高于 COMPUTE，COMPUTE 高于 COPY）。队列与列表的类型只经过本函数 |
| `d3d12_queue_flags_same_type` | 两份 `QueueFlags` | 同一类 1，否则 0 | 两边的类型相同，并且都有类型位。只用于命令列表与队列的配对 |
| `d3d12_queue_flags_reject_reason` | `D3D12DDI_COMMAND_QUEUE_FLAGS` | 不能收下时回原因短语，能收下时回 `NULL` | 次序：头文件里没有的位、`PAGING`、视频位、没有类型位。建队列、建录制器与建列表共用 |
| `d3d12_queue_type_name` | `D3D12DDI_COMMAND_QUEUE_FLAGS` | `"3D"`、`"COMPUTE"`、`"COPY"` 或 `"unknown"` | 日志名；入参是 `QueueFlags` 的原值，函数内先取类型；没有类型位时回 `"unknown"` |
| `d3d12_queue_accepts_command_list` | 队列的 `QueueFlags`、列表类型、列表的 `QueueFlags`，可选的错误结构 | 能交 1，不能交 0 | 列表类型须为 `DIRECT`，列表与队列的类型（`d3d12_queue_flags_type`）须相同；拒绝时错误结构写列表一方的原值 |

辅助函数 `d3d12_queue_rules_reject` 把字段名、原值与原因短语写进错误结构；调用方只需要判定、不写日志时，错误结构可以传空。

## 前端入口

三个设备核心表项在 `src/panfrost/d3d12/d3d12_queue.c`，由 `d3d12_queue_area.c` 装进设备核心表。命令队列表的 `pfnExecuteCommandLists` 也在同一个文件，由 `d3d12_queue_area.c` 装进命令队列表，接口与可提交对象见[提交](../submission/reference.md)。队列对象就地构造在运行时给的私有内存里，字段对模块外不透明。

| 入口 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `pfnCalcPrivateCommandQueueSize` | 设备、`D3D12DDIARG_CREATECOMMANDQUEUE_0050 *` | 对象字节数；描述为空时 0 | 只回答对象大小，参数是否可用由建队列判定 |
| `pfnCreateCommandQueue` | 设备、描述、`D3D12DDI_HCOMMANDQUEUE`、`D3D12DDI_HRTCOMMANDQUEUE` | 成功 `S_OK`；校验失败 `E_INVALIDARG`；后端缺失 `E_FAIL`；后端失败回它的 `HRESULT` | 校验描述后经后端表建 PanVK 队列；成功时两类计数各加一、读时间戳频率与当前计数，再写建成行 |
| `pfnDestroyCommandQueue` | 设备、`D3D12DDI_HCOMMANDQUEUE` | 无 | 经后端表拆 PanVK 队列；两类计数各减一并写销毁行；对象没有建出时只写原因 |

队列对象的只读查询函数（`d3d12_queue.h`，供提交入口与单测使用）：

| 函数 | 返回值 |
|---|---|
| `d3d12_queue_private_size` | 对象字节数 |
| `d3d12_queue_is_created` | 对象是否建出 |
| `d3d12_queue_flags` | 建队列时收下的 `QueueFlags`；没有建出时 0 |
| `d3d12_queue_rt_handle` | 运行时命令队列句柄；没有建出时 NULL |
| `d3d12_queue_backend_queue` | 后端交回的队列；没有建出时 NULL |
| `d3d12_queue_submissions`、`d3d12_queue_last_point` | 提交次数与最后一个信号点；没有建出时 0 |

## 后端表

设备后端表的队列五项在 `src/panfrost/d3d12/d3d12_device_backend.h` 的 `struct d3d12_device_backend`（主表）里，实现在 `src/panfrost/d3d12/d3d12_queue_panvk.c`。前端经这张表调用，不直接引用 PanVK 的头。

| 入口 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `queue_create` | 设备、运行时命令队列句柄、优先级（`VkQueueGlobalPriorityKHR` 的取值）、输出队列指针 | 成功 `S_OK` 并经输出交出队列；参数为空或 PanVK 建队列失败时按折算规则返回 | 在传输的按队列区段内调 `panvk_d3d12_internal_queue_create`；区段只对登记线程生效、不可嵌套 |
| `queue_destroy` | 设备、队列、`skip_wait` | `skip_wait` 为真时 `S_OK`；`skip_wait` 为假而 kmod 设备已移除时 `DXGI_ERROR_DEVICE_REMOVED`；其余返回等待那一步的结果：`S_OK`、`DXGI_ERROR_WAIT_TIMEOUT` 或等待本身的失败码 | 调 `panvk_d3d12_internal_queue_destroy`：按 `skip_wait` 与移除标志决定要不要 CPU 等到最后一个提交点，再销毁查询池初始化用的命令池（建过时）、拆 GPU 队列与完成时间线；队列为空时什么也不做 |
| `queue_submit` | 设备、队列、要初始化的查询池数组与个数、命令缓冲数组、条数、输出信号点 | 成功 `S_OK` 并经输出交出信号点；参数为空或提交失败时按折算规则返回 | 调 `panvk_d3d12_internal_queue_submit`；同一条队列的提交由前端串行化 |
| `timestamp_info` | 设备、频率与计数的输出指针 | 两项都取到时为真 | 转给 PanVK 一侧的时间戳入口，供队列建成行使用 |
| `device_lost` | 设备 | kmod 设备的某次内核调用回过 `STATUS_DEVICE_REMOVED` 或 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE` 之后为真；设备或逻辑设备为空时为假 | 只读标志，不进内核、不发 Escape，也不调 `vk_device_set_lost` |

- 折算规则：`queue_submit` 与 `queue_destroy` 两项把 `VK_ERROR_DEVICE_LOST` 折算成 `DXGI_ERROR_DEVICE_REMOVED`、`VK_TIMEOUT` 折算成 `DXGI_ERROR_WAIT_TIMEOUT`、内存不足折算成 `E_OUTOFMEMORY`，其余失败折算成 `E_FAIL`。`queue_create` 仍是内存不足 `E_OUTOFMEMORY`、其余 `E_FAIL`。失败原因由 PanVK 一侧写出。
- 队列是不透明指针。建成的队列必须在拆内部逻辑设备之前拆掉。

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `D3D12_QUEUE_FLAGS_TYPES` | 0x7 | 三类队列的 `QueueFlags` 位（3D、COMPUTE、COPY）；一个取值里可以同时有几位，类型取最高的一位 |
| `D3D12_QUEUE_FLAGS_VIDEO` | 0x70 | 三类视频队列的 `QueueFlags` 位（0x10、0x20、0x40） |
| `D3D12_QUEUE_FLAGS_KNOWN` | 0x7F | 头文件里定义过的 `QueueFlags` 位之和 |
| `D3D12_QUEUE_CREATION_FLAGS_KNOWN` | 0x1 | 头文件里定义过的 `QueueCreationFlags` 位（`GLOBAL_REALTIME_PRIORITY`） |
| `D3D12_QUEUE_RULES_INVALID_ARG` | `E_INVALIDARG`（0x80070057） | 校验失败时调用方返回的 HRESULT |
| `D3D12_QUEUE_PRIORITY_MEDIUM` | 256 | 建队列时交给后端的优先级，取值同 `VK_QUEUE_GLOBAL_PRIORITY_MEDIUM`；映射与退回行见[队列优先级](../priority/reference.md) |

## 接受的取值

| 字段 | 取值 |
|---|---|
| `QueueFlags` | 0x1～0x7：带 0x1 的是 `3D`；不带 0x1、带 0x2 的是 `COMPUTE`；只有 0x4 的是 `COPY`；或恰有一个视频位（0x10、0x20、0x40），可带 3D、COMPUTE、COPY 位 |
| `NodeMask` | 0、1 |
| `QueueCreationFlags` | 0、0x1（`GLOBAL_REALTIME_PRIORITY`） |
| `SchedulingGroup` | 空指针 |
| 命令列表的类型 | 0（`D3D12DDI_COMMAND_LIST_TYPE_DIRECT`） |
| 命令列表的 `QueueFlags` | 类型与队列的类型相同；附带位可以不同 |

## 拒绝的字段与原因

| 字段名（`field`） | 原值（`value`） | 原因短语（`reason`） |
|---|---|---|
| `args` | 0 | `is NULL` |
| `QueueFlags` | 整份标志值 | `has unknown bits` |
| `QueueFlags` | 整份标志值 | `is D3D12DDI_COMMAND_QUEUE_FLAG_PAGING` |
| `QueueFlags` | 整份标志值 | `has more than one video type bit` |
| `QueueFlags` | 整份标志值 | `has no queue type` |
| `NodeMask` | `NodeMask` | `is not 0 or 1` |
| `QueueCreationFlags` | 整份标志值 | `has unknown bits` |
| `SchedulingGroup` | 指针值 | `1067 reports no scheduling groups` |
| `type` | 列表类型 | `is not D3D12DDI_COMMAND_LIST_TYPE_DIRECT` |
| `queue_flags` | 列表的 `QueueFlags` | `does not match the queue's QueueFlags`：列表与队列的类型不同 |

- 校验次序固定，一份描述只有第一个不合格的字段被写出。
- 本头文件不写日志。调用方按"对象、字段与取值"写一行，例如 `pfnCreateCommandQueue: queue desc rejected: QueueFlags=0x8 (is D3D12DDI_COMMAND_QUEUE_FLAG_PAGING), return E_INVALIDARG (0x80070057)`；同一原因只写第一次，之后只计数。

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 队列建成 | `pfnCreateCommandQueue: queue <地址> created: type <3D\|COMPUTE\|COPY>, queue flags 0x<x>, node mask 0x<x>, creation flags 0x<x>, priority <LOW\|MEDIUM\|HIGH>, timestamp frequency <Hz>, counter <ticks>`；类型名取自 `d3d12_queue_type_name`，`queue flags` 是 `QueueFlags` 的原值，优先级见[队列优先级](../priority/reference.md)，时间戳两项见[时间戳频率与校准](../timestamps/reference.md) |
| 队列销毁 | `pfnDestroyCommandQueue: queue <地址> destroyed: submissions <n>, last point <n>` |
| 算大小时描述为空 | `pfnCalcPrivateCommandQueueSize: invalid argument: pArgs is NULL, return 0` |
| 建队列参数被拒 | `pfnCreateCommandQueue: queue desc rejected: <字段>=<原值> (<原因短语>), return E_INVALIDARG (0x80070057)` |
| 设备或队列私有内存为空 | `pfnCreateCommandQueue: invalid argument: hDevice is NULL, …` 或 `hQueue.pDrvPrivate is NULL, …` |
| 本档没有队列后端 | `pfnCreateCommandQueue: this build has no queue backend, hRTCommandQueue=<句柄> type=<类型> is not created, return E_FAIL (0x80004005)` |
| 前端回传后端建队列失败 | `pfnCreateCommandQueue: queue <地址> not created: hRTCommandQueue=<句柄> type=<类型>, backend queue_create returned HRESULT 0x<值>` |
| 拆没有建出的队列 | `pfnDestroyCommandQueue: queue <地址> was not created (magic 0x<值>), the queue is not destroyed` |
| 后端建队列的参数为空 | `pfnCreateCommandQueue: cannot create the PanVK GPU queue: logical device is <NULL 或 valid>, out_queue is <NULL 或 valid>, hRTCommandQueue=<句柄>` |
| 后端建队列失败 | `pfnCreateCommandQueue: cannot create the PanVK GPU queue (VkResult <值>, HRESULT 0x<值>), hRTCommandQueue=<句柄>, priority <值>` |
| 后端提交的参数为空 | `pfnExecuteCommandLists: cannot submit: device is <NULL 或 valid>, queue is <NULL 或 valid>, out_point is <NULL 或 valid>, <n> command buffer(s)` |
| 后端提交失败 | `pfnExecuteCommandLists: submit of <n> command buffer(s) failed (VkResult <值>, HRESULT 0x<值>)` |
| 命令列表不能交给队列 | 由提交入口写出第几张列表、字段与取值、队列的 `QueueFlags` 原值，再经 `pfnSetErrorCb` 报 `D3DDDIERR_DEVICEREMOVED`；见[提交](../submission/README.md) |
