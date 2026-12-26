# Flush 与等待的接口与日志

本文件写同步口的接口、返回码，以及这一层会输出的日志行。

## 同步口

```c
int panfrost_wddm_context_sync(struct pipe_context *pctx,
                               enum panfrost_wddm_sync_op op,
                               uint64_t timeout_ns,
                               struct panfrost_wddm_sync_info *info);
```

- `timeout_ns` 是相对时长，只有屏障与等空闲两个操作用它；`info` 可为 NULL。
- 前端直接链接；纯软件构建由 meson 编入前端的 `PanfrostStubs.c`，空实现返回"没有这条路"。

| 操作 | 值 | 做什么 |
|---|---|---|
| `PANFROST_WDDM_SYNC_QUERY` | 0 | 只读：取组、VM 栅栏句柄、最后提交点与栅栏当前值，不进内核 |
| `PANFROST_WDDM_SYNC_BARRIER` | 1 | 在本上下文上排一个软件信号包，再 CPU 等它到点 |
| `PANFROST_WDDM_SYNC_WAIT_IDLE` | 2 | CPU 等本上下文已提交的全部工作完成 |

## 同步口的出参

| 字段 | 含义 |
|---|---|
| `group` | 组 id；0 表示没有组 |
| `fence_handle` | 屏障操作返回屏障栅栏的句柄，其余返回 VM 栅栏的句柄 |
| `submit_point` | 本上下文最后一次提交的点；0 表示没提交过 |
| `completed` | 调用返回前读到的栅栏当前值 |
| `barrier_value` | 本次信号或等待的值；其余操作为 0 |
| `wait_ns` | 屏障与等空闲的耗时，含信号回调 |

## 返回码

| 值 | 含义 |
|---|---|
| 0 | 成功 |
| `-ENOSYS` | 没有这条路：非 CSF、组未建或已丢失、纯软件构建 |
| `-ETIMEDOUT` | 到点没等到 |
| `-ENODEV` | 设备丢失或超时检测饱和 |
| `-ENOMEM` | 屏障栅栏无法创建 |
| -1 | 未知操作 |

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `panfrost: fence wait reports the device lost (fence 0x%x point %llu current %llu, wait ret %d); the wait fails and the caller must not read the result buffers` | 等栅栏时设备丢失（或读数饱和），这次等待返回失败 | 每次这样的等待一行 |
| `panfrost: fence wait refused: this snapshot was created after a failed submit (…)` | 快照建立时上下文已记提交失败，等待直接返回失败 | 每个这样的快照一行 |
| `panfrost: fence snapshot after a failed submit (group %u, point %llu, current %llu, failure %u); waits on it fail` | 同上，在取快照时记（点 0 的空快照不记） | 同一进程前 8 条 |
| `panfrost_batch_submit failed: %d` | 批提交失败 | Windows 下是负的 WDDM 返回码 |
| `Flushing everything due to: <原因>` | 冲全部批 | 只在性能调试档打印 |

## 跨进程同步与组级失败的日志行

| 日志行（原文） | 级别与次数 |
|---|---|
| `panfrost: fence_server_sync without a fence handle (fence=%p point=%llu), nothing to wait on` | error，每次；句柄 0 的快照没有东西可等，不进内核 |
| `panfrost: fence_server_sync refused: fence hSyncObject=%u value %llu is the TDR saturation value (device lost), wait point %llu; the wait is not queued and the context is marked failed` | error，第一次写全行，之后计数，次数到 2 的幂时写一行累计次数 |
| `panfrost: fence_server_sync GPU wait failed (ret=%d, group %u, hSyncObject=%u point=%llu value=%llu); the context is marked failed` | 同上 |
| `panfrost: fence_server_signal without a fence handle (fence=%p), signal dropped` | error，每次 |
| `panfrost: fence_server_signal refused, neither a timeline value nor a semaphore handle was given (hSyncObject=%u)` | error，每次；调用方没给取值，且快照是普通提交快照（`next` 为 0） |
| `panfrost: fence_server_signal: context point %llu not reached within %llu ms on the CPU (ret=%d, group %u, fence value %llu); stopping the group before pushing hSyncObject=%u to %llu` | error，第一次写全行，之后计数 |
| `panfrost: fence_server_signal GPU signal failed (ret=%d, group %u, hSyncObject=%u point=%llu value=%llu); waited for context point %llu on the CPU (ret=%d) and pushed the fence from the CPU (ret=%d); the context is marked failed` | 同上 |
| `panfrost: fence_server_signal CPU push failed too (ret=%d, hSyncObject=%u point=%llu value=%llu); waiters on this point end only when the device is reported lost` | 同上 |
| `panfrost: context marked failed (%s): group %u, context point %llu; waits on this context report an error instead of success` | error，每次标记；同一个上下文只写第一次 |
| `panfrost: group %u stopped (%s): destroyed the group, then pushed context fence 0x%x to %llu from the CPU (ret=%d, value %llu) and fence 0x%x to %llu (ret=%d, value %llu); the context is marked failed and rebuilt` | error，整个进程第一次写全行，之后计数，次数到 2 的幂时写一行累计次数 |
| `panfrost: closing the sync object of a semaphore or imported fence failed (nt=0x%08x, hSyncObject=%u); the handle stays open` | error，第一次写全行，之后计数；关失败时句柄保持打开，不重试 |
| `panfrost: out of memory recording a queued wait or signal (hSyncObject=%u, context point %llu, %u entries); the sync object of this fence is never closed` | error，第一次写全行，之后计数；保留表扩容失败，这份快照的句柄改为永不关 |

- 这些行的原因里写对象（栅栏句柄、组号、上下文点）、字段与取值（点、当前值）与返回码。同一原因只写第一次，之后计数。
- 按 NT 句柄导入的信号量的 `next` 非 0，调用方没有给取值时信号按 `next` 排进 GPU，不写 `fence_server_signal refused` 一行。只有普通提交快照（`next` 为 0）没有给取值时写这一行。

## 注册表开关

本模块没有开关。同步口的三个操作由调用方按需要选，不设环境变量。
