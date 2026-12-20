# 同步的排障手册

本文件写同步这条路上遇到的现象、成因与处理办法，每条一行。设计口径见 [design.md](design.md)；模块边界见 [README.md](README.md)。

## 诊断日志

等待路径有诊断日志，**缺省关闭**。

| 项 | 值 |
|---|---|
| 开关 | 环境变量 `PAN_WDDM_SYNC_TRACE=1`（取值必须正好是 `1`） |
| 关闭 | 不设这个变量，或设成别的值（缺省关闭） |
| 读取位置 | `src/panfrost/lib/kmod/pan_wddm_fence.c` 的 `fence_trace_on`，进程内只读一次 |

只开日志，不改提交与等待的行为。

> 警告：不要用 `PANVK_DEBUG=sync` 取证。`sync` 是 PanVK 原有的类别，打开后每笔提交都在 CPU 上等到执行完（`force_sync`），提交不再重叠，时序问题会被掩盖。`timeline_semaphore.device_host` 不开它全部超时，开了就通过，就是这个原因。

### 行格式

| 行 | 含义 |
|---|---|
| `wddm_sync: gpu_wait ctx=0x%llX fence=0x%X value=%llu current=%llu` | 挂 GPU 等待之前：上下文、要等的对象、要等的点、对象当前值 |
| `wddm_sync: cpu_wait fence=0x%X value=%llu current=%llu` | 进内核 CPU 等待之前：对象、要等的点、对象当前值 |
| `wddm_sync: gpu_signal ctx=0x%llX fence=0x%X value=%llu current=%llu` | 发 GPU 信号之前：上下文、对象、点的值、对象当前值 |
| `wddm_sync: cpu_signal fence=0x%X value=%llu current=%llu` | 发 CPU 信号之前：对象、点的值、对象当前值 |
| `wddm_sync: gpu_wait ctx=0x… fence=0x… value=… current=… wait_ms=5000` | 同一条等待，等超过 5 秒仍未满足，补写一行（多一个 `wait_ms` 字段，写的是已经等掉的毫秒数）。补写行的 `ctx` 固定写 `0x0`，按 `fence` 与 `value` 对回原来那条 `gpu_wait` 行 |
| `wddm_sync: cpu_wait fence=0x… value=… current=… wait_ms=5000` | 同上 |

GPU 等待是挂上去就返回的（不阻塞调用线程），因此"还在等"那一行由之后对同一个对象的信号或 CPU 等待触发补写。CPU 等待每 0.1 秒醒一次复查栅栏与设备（与开关无关）；开诊断时，每等满 5 秒补写一行，总超时不变。

### 失败行

同步对象的 D3DKMT 调用失败时写一行，**缺省就写**，不受 `PAN_WDDM_SYNC_TRACE` 控制。行里是调用名、状态码与传入结构的全部字段；对象数组写前 4 项，多出的项数写在末尾的 `(+N more)`。`current` 是写这一行时从 CPU 映射读到的值，不是结构的字段。

| 行 | 出处 |
|---|---|
| `D3DKMTCreateSynchronizationObject2 failed: nt=0x%08lX hDevice=0x%X Type=%u Flags=0x%X InitialFenceValue=%llu hSyncObject=0x%X` | 建时间线 |
| `D3DKMTSignalSynchronizationObjectFromCpu failed: nt=0x%08lX hDevice=0x%X ObjectCount=%u ObjectHandleArray=[…] FenceValueArray=[…] current=[…] Flags=0x%X` | 主机发信号（`vkSignalSemaphore`） |
| `D3DKMTWaitForSynchronizationObjectFromCpu failed: nt=0x%08lX hDevice=0x%X ObjectCount=%u ObjectHandleArray=[…] FenceValueArray=[…] current=[…] hAsyncEvent=%p Flags=0x%X` | 主机等待（`vkWaitSemaphores`、`vkWaitForFences`） |
| `D3DKMTWaitForSynchronizationObjectFromGpu failed: nt=0x%08lX hContext=0x%llX ObjectCount=%u ObjectHandleArray=[…] MonitoredFenceValueArray=[…] current=[…]` | 提交前挂 GPU 等待 |
| `D3DKMTSignalSynchronizationObjectFromGpu failed: nt=0x%08lX hContext=0x%llX ObjectCount=%u ObjectHandleArray=[…] MonitoredFenceValueArray=[…] current=[…]` | 提交后发 GPU 信号 |
| `D3DKMTDestroySynchronizationObject failed: nt=0x%08lX hSyncObject=0x%X`（`move` 里多一个 `in move`） | 毁时间线 |
| `<调用名> failed again: nt=0x%08lX, %u times so far` | 同一调用点、同一状态码第 2、4、8……次失败 |

同一调用点、同一状态码只在第一次写完整的行，之后只计数，次数到 2 的幂时写一行累计次数。不同的状态码各写一次。实现在 `src/panfrost/lib/kmod/pan_wddm_fence.c` 的 `pan_wddm_fence_fail_first`。

### 怎么读

- 只有 `gpu_wait` 没有随后的 `gpu_signal`／`cpu_signal`：阻塞在设备侧等的那一步，对象与点值就在行里。
- `cpu_wait` 反复出现且 `wait_ms` 一路涨：`current` 一直不变 = 设备（或主机另一侧）一直没发这个点。
- `cpu_wait` 的 `current` 已经大于等于 `value` 却仍在等：等待登记得比信号早，或对象不是同一根（比对 `fence=` 句柄）。

### 读 `timeline_semaphore.device_host` 的超时

这组用例的第 0 轮：写操作发 68，读操作等 68、发 141，下一轮写操作等主机发的 228；主机线程等 141 后发 228。开 `PAN_WDDM_SYNC_TRACE=1` 单独运行一条，同时取内核日志，按下表判断：

| 日志里看到的 | 说明 |
|---|---|
| 主机线程 `cpu_signal … value=228 current=141` 的下一行是 `D3DKMTSignalSynchronizationObjectFromCpu failed: nt=0xC000000D`，之后只剩每 5 秒一行的 `cpu_wait` | 主机的信号被系统拒绝，等 228 的上下文不再前进。失败行 `Flags=0x0`：系统按已排队的 GPU 信号值拒绝，原因与处理见下面"现象与处理"的第一行。`Flags=0x4` 仍被拒：比对失败行的 `hDevice` 是不是建这根栅栏的设备 |
| 有 `gpu_signal … value=68`；主机线程每 5 秒一行 `cpu_wait … value=141 current=68 wait_ms=…`；内核日志里写操作那笔完成后没有新提交 | 栅栏已到 68，读操作的等待仍没放行：本上下文自己的信号放行不了本上下文的等待 |
| 有 `gpu_signal … value=68`；`current` 一直小于 68，并补写 `gpu_wait ctx=0x0 … value=68 current=… wait_ms=…`；内核日志里写操作那笔已完成 | 命令做完了，系统没有执行之后的信号：查内核驱动上报完成的方式 |
| 没有 `gpu_signal … value=68` | 提交线程在发信号之前就停住了：查提交路径里的阻塞点 |
| 开诊断后用例通过 | 日志改变了时序，这一次看不出原因：只看内核日志里的提交与完成顺序 |

## 现象与处理

| 现象 | 原因 | 处理 |
|---|---|---|
| 一致性测试 `synchronization.timeline_semaphore.device_host` 与 `synchronization2.timeline_semaphore.device_host` 每条都一直等到超时；工作提交停在第一个写操作之后，GPU 空闲（`none in flight`），主机线程等设备的点等不到；日志里主机线程 `cpu_signal … value=228` 之后是 `nt=0xC000000D`；设 `PANVK_DEBUG=sync` 时通过 | 系统把同一根栅栏上已排队的 GPU 信号值计入栅栏的当前值。这组用例在一次提交里排好 12 轮的等待与信号（发 68、等 68、发 141、等 228、发 274……发 1790），主机线程等到 141 后发 228，比排队的 274 小。`D3DKMTSignalSynchronizationObjectFromCpu` 不带 `AllowFenceRewind` 时回 `0xC000000D`（开发板实测；电脑上按同样顺序重放，结果相同），等 228 的上下文从此不再前进。Vulkan 规范要求主机发的值大于当前值、小于所有未执行的信号值，这种用法合法 `[参考: ext-src/vulkan-docs/chapters/synchronization.adoc:4850-4855]`。`AllowFenceRewind` 的含义是允许栅栏回到排在当前值之后的已排队值 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dukmdt/ns-d3dukmdt-_d3dddicb_signalflags]`。`PANVK_DEBUG=sync` 让每笔提交做完再提下一笔，主机发信号时没有排队的更大信号值，因此不出现 | 已处理：CPU 信号在读到的值小于要发的值、且要发的值不大于栅栏对象记账的已排队最大值时带 `AllowFenceRewind`；共享、导入的栅栏上看不到的排队值由系统的拒绝发现，带标志重发一次。见 `src/panfrost/lib/kmod/pan_wddm_fence.c` 的 `pan_wddm_fence_signal_from_cpu`。仍出现时按失败行的 `Flags` 与 `hDevice` 查 |
| 主机发信号失败：`D3DKMTSignalSynchronizationObjectFromCpu failed: nt=0xC000000D`，`Flags=0x4` | `hDevice` 不是建这根栅栏的设备时，系统同样回 `0xC000000D`（电脑实测） | 比对失败行的 `hDevice` 与建栅栏的设备。本驱动用建同步对象时记下的 kmod 设备发信号（`vk_wddm_sync.c` 的 `vk_wddm_sync_signal`），正常不会不同 |
| 多个队列：一个队列排着"等 N、发 M"（M 大于 N），另一个队列在 GPU 上发 N，提交返回 `VK_ERROR_DEVICE_LOST`，日志里 `D3DKMTSignalSynchronizationObjectFromGpu2 failed: nt=0xC000000D` | 同一条系统规则也作用于 GPU 信号：信号值小于同一根栅栏上已排队的信号值即被拒（电脑实测） | 已处理：GPU 信号用带 `Flags` 的 `D3DKMTSignalSynchronizationObjectFromGpu2` `[SDK: shared/d3dkmthk.h:5084-5108]`，规则同 CPU 信号。仍出现且失败行 `Flags=0x4`：比对 `hContext` 与对象；`Flags=0x0`：读到的当前值已不小于要发的值，查应用是否在执行时发了不大于当前值的点 |
| 日志里有 `pan_wddm_fence: host signal <值> on fence 0x… rewound an executed value: … signaled <已排队最大值> again` | 主机信号带 `AllowFenceRewind` 时，同一根栅栏上已排队的最大值恰在这次信号生效之前执行完，被这次信号倒回（带标志时系统无条件置值，电脑实测）。原语在信号前登记了"栅栏到已排队最大值"的等待，受理后发现事件已置位而当前值更小 | 已自动补发已排队最大值；`nt=0x00000000` 时栅栏已回到该值，等它的提交正常放行。`nt=0xC000000D` 表示又有更大的值排了进去，下一行 `repair signal … was refused without AllowFenceRewind` 写出带标志再补发的结果（见下一行）；`nt` 为其它值时看该返回码。多次出现说明主机信号与另一条队列上不依赖它的更大信号同时发生，按应用的提交顺序查 |
| 日志里有 `pan_wddm_fence: repair signal <值> on fence 0x… was refused without AllowFenceRewind (nt=0xC000000D) … signaled it again with AllowFenceRewind (nt=… Flags=0x4)` | 上一行的补发不带标志被拒：倒回之后又有更大的值排进去，它的提交可能正等着被倒回的值，不带标志补不上就两边互等。原语重读当前值仍小于该值，带标志再补发了一次 | 括号里 `nt=0x00000000` 时已补上，等它的提交正常放行；非 0 时看这个返回码（例如 `hDevice` 不对）。行内写 `not signaled again (the fence has reached it)` 时栅栏已自己到了该值，不需要处理 |
| `vkWaitSemaphores` 一直不返回，`vkGetSemaphoreCounterValue` 的值停在某个点不动 | 对象上的点没到：设备侧没有发出，或发信号的那次提交被上游拒了 | 开 `PAN_WDDM_SYNC_TRACE=1`：看 `cpu_wait` 行的 `value` 与 `current`；差多少、`current` 停在哪一点能直接对上设备侧该发而没发的那个点 |
| `vkWaitSemaphores` 返回 `VK_ERROR_DEVICE_LOST` | 监视栅栏被置成 TDR 饱和值（`UINT64_MAX`），含义是设备丢失而不是"已满足" | 查设备丢失的原因；栅栏饱和后任何等待（包括无限超时）都会立刻回设备丢失 |
| `vkWaitSemaphores` 返回 `VK_TIMEOUT` | 到达了调用方给的超时点（绝对 ns），栅栏没到点 | 确认是应用给的超时太短，还是点真的没到；后者按上一行查 |
| 提交返回 `VK_ERROR_DEVICE_LOST`，日志里有 `WaitFromGpu failed` / `SignalFromGpu failed` / `GROUP_SUBMIT failed` | 挂等待、发信号或提交本身被系统拒绝 | 看它前面的失败行（`D3DKMTWaitForSynchronizationObjectFromGpu failed`、`D3DKMTSignalSynchronizationObjectFromGpu failed`）里的上下文、对象、点值与当前值；要看拒绝之前的顺序，开 `PAN_WDDM_SYNC_TRACE=1`。`GROUP_SUBMIT failed` 多半是流条数或流地址不合要求 |
| 同一根栅栏上"主机发的点"推不动时间线（`cpu_signal` 行之后 `current` 没变） | 栅栏单调，点的值必须比当前值大 | 查应用是否发了不大于当前值的点（Vulkan 规范不允许时间线倒退） |
