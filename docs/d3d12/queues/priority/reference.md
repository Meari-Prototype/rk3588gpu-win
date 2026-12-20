# 队列优先级的参考

上级：[队列优先级](README.md)。映射、为什么都是 MEDIUM 与退回行见 [design.md](design.md)。

## 入口

| 入口 | 位置 | 入参 | 返回值 | 说明 |
|---|---|---|---|---|
| `d3d12_queue_priority_from_creation_flags` | `src/panfrost/d3d12/d3d12_queue_rules.h` | `D3D12DDI_COMMAND_QUEUE_CREATION_FLAGS` | `struct d3d12_queue_priority`（优先级与是否退回） | 纯函数；只读创建标志，不读设备状态 |
| `d3d12_queue_priority_name` | 同上 | `uint32_t` 优先级 | `"LOW"`、`"MEDIUM"`、`"HIGH"` 或 `"unknown"` | 建成行的优先级一项用它 |
| `pfnCreateCommandQueue` | `src/panfrost/d3d12/d3d12_queue.c` | 建队列描述 | `HRESULT` | 按映射结果把优先级交给后端；退回时写一行 |

## 映射与常量

| 项 | 值 | 说明 |
|---|---|---|
| `D3D12_QUEUE_RULES_PRIORITY_LOW` | 128 | 与 `VK_QUEUE_GLOBAL_PRIORITY_LOW_KHR` 同值 |
| `D3D12_QUEUE_RULES_PRIORITY_MEDIUM` | 256 | 与 `VK_QUEUE_GLOBAL_PRIORITY_MEDIUM_KHR` 同值；前端交给后端的就是它 |
| `D3D12_QUEUE_RULES_PRIORITY_HIGH` | 512 | 与 `VK_QUEUE_GLOBAL_PRIORITY_HIGH_KHR` 同值 |
| `D3D12_QUEUE_PRIORITY_MEDIUM` | 256 | `d3d12_queue.h` 里的中档值，与上面的中档同值 |

| `QueueCreationFlags` | 优先级 | `fallback` |
|---|---|---|
| 0（`NONE`） | `MEDIUM` | 假 |
| 0x1（`GLOBAL_REALTIME_PRIORITY`） | `MEDIUM` | 真 |

- 映射只看 `GLOBAL_REALTIME_PRIORITY` 一位；未知位由建队列参数的校验先拒绝。
- 映射返回的优先级是交给设备后端表 `queue_create` 的 `priority` 参数。

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 队列建成 | `pfnCreateCommandQueue: queue <地址> created: type <3D\|COMPUTE\|COPY>, node mask 0x<x>, creation flags 0x<x>, priority <LOW\|MEDIUM\|HIGH>, timestamp frequency <Hz>, counter <ticks>` |
| 全局实时退回 | `global realtime priority requested, not supported (caps 1062 reports 0), created at normal priority`；第一次写一行，之后只计数 |

## 内核的组优先级

| 项 | 取值 | 说明 |
|---|---|---|
| `RKG_CTX_PRIO_LOW` | 0 | 内核的组优先级 |
| `RKG_CTX_PRIO_MEDIUM` | 1 | 本模块一律请求这一档 |
| `RKG_CTX_PRIO_HIGH` | 2 | 需要 `SeIncreaseBasePriorityPrivilege` |
| REALTIME | — | 内核对 REALTIME 回 `STATUS_ACCESS_DENIED` |

[参考: driver\rk3588gpu_wddm.h:922-950]
