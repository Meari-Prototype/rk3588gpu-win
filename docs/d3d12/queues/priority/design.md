# 队列优先级的设计

本文件写创建标志到优先级的映射、为什么所有队列都按 MEDIUM 建、全局实时优先级的退回行，以及内核的组优先级。接口与日志行见 [reference.md](reference.md)。

## 优先级映射

D3D12 的建队列描述 `D3D12DDIARG_CREATECOMMANDQUEUE_0050` 只有 `QueueCreationFlags` 一个与优先级有关的字段，头文件里只有一位 `GLOBAL_REALTIME_PRIORITY` [SDK: um/d3d12umddi.h:5145-5150]。DDI 没有普通与高优先级的字段；API 的这两档由运行时经内核按上下文设置 [推断]。

映射因此只有两行：

| `QueueCreationFlags` | 交给后端的优先级 | 是否退回 | 说明 |
|---|---|---|---|
| 0（`NONE`） | `MEDIUM`（256） | 否 | 普通队列 |
| 0x1（`GLOBAL_REALTIME_PRIORITY`） | `MEDIUM`（256） | 是 | 全局实时队列按普通优先级建 |

纯函数 `d3d12_queue_priority_from_creation_flags` 在 `d3d12_queue_rules.h`，只读创建标志，不读设备状态。返回值是交给后端的优先级（取值同 `VkQueueGlobalPriorityKHR`）与一个"是否退回"的标志。

## 为什么都是 MEDIUM

- DDI 只给全局实时一位，普通与高优先级不经过建队列入口；驱动没有可映射的字段。
- 能力 1062 报 `SupportedQueueFlagsForGlobalRealtimeQueues=0`，表示没有队列类型支持全局实时优先级；运行时本不应交来 `GLOBAL_REALTIME_PRIORITY` [推断]。
- 内核对 REALTIME 回 `STATUS_ACCESS_DENIED`，先向内核请求 REALTIME 再降级会多一次经运行时回调失败的建上下文 [参考: driver\rk3588gpu_wddm.h:922-950]。
- 因此驱动一律按 MEDIUM 建，`GLOBAL_REALTIME_PRIORITY` 置位时退回 MEDIUM，不向内核请求 REALTIME。

API 的普通与高优先级由运行时经内核按上下文设置，驱动不参与。内核的组优先级取 LOW=0、MEDIUM=1、HIGH=2；HIGH 要求进程有 `SeIncreaseBasePriorityPrivilege`，REALTIME 回 `STATUS_ACCESS_DENIED` [参考: driver\rk3588gpu_wddm.h:922-950]。

## 退回行

`GLOBAL_REALTIME_PRIORITY` 置位时，建队列成功后写一行：

`global realtime priority requested, not supported (caps 1062 reports 0), created at normal priority`

第一次写一行，之后只计数（日志模块按同一原因只写第一次）。退回只影响这一行日志，不影响队列是否建成：队列仍然按 MEDIUM 建出。

## 建成行的优先级

队列建成行在创建标志之后写 `priority <LOW|MEDIUM|HIGH>`，取值来自映射结果。开发板上据此核对运行时交来的创建标志与驱动实际用的优先级。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 所有队列按 MEDIUM 建 | DDI 没有普通与高优先级的字段；1062 报 0；内核拒绝 REALTIME | 按 API 优先级建 LOW/HIGH | [SDK: um/d3d12umddi.h:5145-5150] |
| `GLOBAL_REALTIME_PRIORITY` 退回 MEDIUM 并记一次 | 1062 报 0，运行时本不应交来；先请求 REALTIME 会多一次失败 | 回 `E_INVALIDARG` | [推断] |
| 退回行同一原因只写一次 | 应用可能建很多队列，逐条写会淹没日志 | 每次建队列都写 | [推断] |
| 优先级写进建成行 | 开发板上能直接核对创建标志与优先级 | 只在详细日志里写 | [推断] |
