# CSF 固件格式与接口

本文件记 Mali-G610 的 CSF 固件镜像格式、共享段里的全局、CSG 与 CS 接口，以及门铃寄存器和 MCU 控制寄存器。规则来自固件实现与上游 panthor 驱动（`ref/linux/panthor/panthor_fw.c`），不是本项目的设计。

- 文档号：`EXT-MALI-CSF`。

## 镜像格式

镜像由 20 字节文件头、entry 区、段初始数据组成，字段一律小端。

### 文件头

| 偏移 | 字段 | 规则 | 依据 |
|---|---|---|---|
| `0x00` | `magic` | 必须为 `0xC3F13A6E` | — |
| `0x04` | `minor` | 无约束 | — |
| `0x05` | `major` | 必须为 0 | — |
| `0x08` | `version_hash` | 版本哈希，格式不定义 | — |
| `0x10` | `size` | entry 区的结束偏移，不是文件长度 | — |

entry 区占偏移 20 到文件头记录的 `size`。

### entry 头

entry 头 4 字节：

| 位 | 含义 |
|---|---|
| `[7:0]` | 类型：0 IFACE，1 CONFIG，2 FUTF_TEST，3 TRACE_BUFFER，4 TIMELINE_METADATA，6 BUILD_INFO |
| `[15:8]` | entry 长度，含这 4 字节；必须是 4 的倍数、不小于 4 |
| 30 | UPDATE，不使用 |
| 31 | OPTIONAL：类型未知且置这一位时跳过该 entry |

CONFIG、FUTF_TEST、TRACE_BUFFER、TIMELINE_METADATA 四种 entry 的内容未定义。

### IFACE（段）entry

entry 头之后是 20 字节段头，其后剩余字节是段名。

| 偏移 | 字段 | 含义 | 依据 |
|---|---|---|---|
| `0x00` | `flags` | 见下表 | — |
| `0x04` | `va.start` | MCU 虚拟地址起点（含） | — |
| `0x08` | `va.end` | MCU 虚拟地址终点（不含） | — |
| `0x0C` | `data.start` | 初始数据在整个文件里的偏移 | — |
| `0x10` | `data.end` | 同上，终点（不含） | — |

段 flags：

| 位 | 宏 | 含义 |
|---|---|---|
| 0 | RD | 可读；所有段都可读 |
| 1 | WR | GPU 侧可写；没有则只读映射 |
| 2 | EX | 可执行；没有则不可执行 |
| `[4:3]` | CACHE_MODE | 0 NONE，1 CACHED，2 UNCACHED_COHERENT，3 CACHED_COHERENT；只有 1 在 GPU 侧可缓存 |
| 5 | PROT | 保护模式段：整段跳过，不分配不映射 |
| 30 | SHARED | 与主机共享的接口区；MCU VA `0x04000000` 的段必须置此位 |
| 31 | ZERO | 数据之外的部分为零 |

受支持的 flags 位合计 `0xC000003F`，位图之外的位出现即判定镜像无效。

### 校验顺序

镜像按下列顺序校验，前一条不过即镜像无效。

1. 段头不短于 20 字节，段数不超过 16。
2. `data.end ≥ data.start`，`va.end ≥ va.start`。
3. `data.end` 不超过整个文件长度，不是文件头记录的 `size`。
4. `va.start` 与 `va.end` 都按 4 KiB 对齐。
5. flags 里没有多余的位。
6. `PROT` 段跳过；`va.start` 为 `0x04000000` 的段必须置 SHARED。
7. 数据长度不超过段长度；段长为 0 时跳过。
8. 装载字节合计不溢出。

镜像里必须有一个 `va.start` 为 `0x04000000` 的共享段，否则整个镜像被拒。要装载的段还要两两比对 VA 区间，重叠即判定镜像无效。

### BUILD_INFO

entry 头之后是两个 32 位值：元数据在文件里的偏移与长度。内容以 `git_sha: ` 开头并以 0 结尾时，取其后字符串当 build info；格式不符只忽略，不计为错误。

## 共享段与三级控制区

共享段是 MCU VA `0x04000000` 那一段，布局写在固件镜像里。各级控制区按下面的偏移排布 `[参考: linux/panthor/panthor_fw.c:203-217]`：

| 结构 | 位置 |
|---|---|
| 全局控制区 `CSF_GLB_CONTROL` | 共享段偏移 0，`0x20` 字节 |
| 全局 input | 控制区的 `input_va` 指到的地方，`0x88` 字节 |
| 全局 output | 控制区的 `output_va` 指到的地方，`0x1C` 字节 |
| CSG i 控制区 | `0x1000 + i * group_stride`，`0x1C` 字节 |
| CS j（属于 CSG i） | CSG 控制区 `+0x40 + j * stream_stride`，`0xC` 字节 |

- 控制区里 `version` 由固件在启动时写；`input_va`、`output_va`、`group_num`、`group_stride`、各 CSG 的 `stream_num` 与 `stream_stride` 来自镜像的初始数据 `[参考: linux/panthor/panthor_fw.h:15-277]`。
- 共享段占 `[0x04000000, 0x04010000)` 64 KiB，整体在 MCU 只能寻址的 4 GiB 内，见 [paging.md](paging.md)。

## 全局接口

`GLB_INPUT.Req` 的位：

| 位 | 宏 | 类型 | 含义 |
|---|---|---|---|
| 0 | `GLB_HALT` | level | 停机请求 |
| 1 | `GLB_CFG_PROGRESS_TIMER` | toggle | 配置进展计时器 |
| 2 | `GLB_CFG_ALLOC_EN` | toggle | 打开堆分配 |
| 3 | `GLB_CFG_POWEROFF_TIMER` | toggle | 配置下电计时器 |
| 7 | `GLB_COUNTER_EN` | level | 计数器使能 |
| 8 | `GLB_PING` | toggle | PING |
| 10 | `GLB_IDLE_EN` | level | 空闲检测使能 |
| 26 | `GLB_IDLE` | 事件 | 固件报告空闲 |

- 请求位掩码 bits 0..10，事件位掩码 bits 20..26。
- 应答在 `GLB_OUTPUT.Ack`。`ack_irq_mask` 里置位的位在 ack 变化时让固件拉 JOB 的 `GLOBAL_IF`（bit31）。
- `GLB_SLEEP` 与 `GLB_STATE_MASK` 只在接口版本 4.1.0 及以上使用 `[参考: linux/panthor/panthor_fw.c:326-331]`。
- 固件不会因为 CPU 改了同步对象就重新检查挂起的 `SYNC_WAIT`；写全局门铃寄存器（doorbell 0）才会重新检查。

## CSG 接口

- `CSF_CSG_INPUT` 长 `0x58` 字节，`CSF_CSG_OUTPUT` 长 `0x20` 字节。
- 状态请求域是低 3 位：TERMINATE = 0、START = 1、SUSPEND = 2、RESUME = 3。
- 另外两个请求位是 `ENDPOINT_CONFIG`（`0x10`）与 `STATUS_UPDATE`（`0x20`）。
- 固件优先级是 `endpoint_req` 的 bit 28～31，值域 0～15。
- 接口 4.0 起用 64 位的 `endpoint_req2` 字段，更早的接口用 32 位字段。
- 每个组有两个挂起缓冲地址：`SuspendBuf` 与 `ProtmSuspendBuf`，大小取自固件全局摘要里的 CSG 控制区。
- SUSPEND 时固件把 CS 现场存进挂起缓冲，RESUME 时从停处继续。
- 固件不自发 SUSPEND；SUSPEND 的 ack 只在主机请求后到达。
- panthor 建议每个 CSG 槽用不同优先级。两个同优先级的组申请重叠资源时，固件调度器可能死锁 `[参考: linux/panthor/panthor_sched.c:4120-4130]`。

## CSG 的终止与整卡复位

不重启 MCU 时，能做到的最大恢复范围是终止出错的 CSG。其余 CSG 由固件正常调度。

| 事实 | 依据 |
|---|---|
| 主机可以只向一个 CSG 发 TERMINATE（状态请求域写 0），写全局门铃寄存器（doorbell 0）后等 ack；其余 CSG 不受影响，不停 MCU | `[参考: linux/panthor/panthor_sched.c:2283-2295、:3413-3445]` |
| panthor 的作业超时与固件进展计时器事件都只把该组置为 `timedout`，由下一轮调度用 TERMINATE 把它逐出；不复位整卡 | `[参考: linux/panthor/panthor_sched.c:1760-1778、:3413-3445]` |
| ack 的状态是 TERMINATE 时，组的 CS 槽要由主机复位，槽才能分配给下一个组；不必等待、不必写门铃寄存器 | `[参考: linux/panthor/panthor_sched.c:1396-1409]` |
| 不在槽上的组（已 SUSPEND）没有固件状态要收，终止只是主机簿记 | `[参考: linux/panthor/panthor_sched.c:3430-3440]` |
| 固件不重发任何命令。被终止组的环与现场作废；其余组的环指针与现场不变。依据是 panthor 终止超时组后不动其他组，固件接口里也没有重发请求 | `[推断]` |

遇到下列情况，固件或硬件已不可信，必须停 MCU、软复位、重载固件（整卡复位）：

| 条件 | 依据 |
|---|---|
| 任一 CSG 请求（START、TERMINATE、SUSPEND、STATUS_UPDATE 等）100 ms 内没有 ack | `[参考: linux/panthor/panthor_sched.c:1985-2004、:2325-2328]` |
| ack 的状态不是 START、RESUME、TERMINATE、SUSPEND 之一 | `[参考: linux/panthor/panthor_sched.c:1371-1392]` |
| `CS_FATAL` 的异常类型是 `CS_UNRECOVERABLE`（`0x41`）；其他类型只标该队列出错 | `[参考: linux/panthor/panthor_sched.c:1495-1505]` |
| 全局 PING 100 ms 内没有 ack | `[参考: linux/panthor/panthor_fw.c:1470-1476]` |
| 清缓存或 AS 命令 100 ms 内没完成 | `[参考: linux/panthor/panthor_gpu.c:363-365][参考: linux/panthor/panthor_mmu.c:546-550]` |
| MCU 的地址空间（AS0）页错误 | — |

整卡复位的固件事实：

- 软复位终止所有活动的组 `[参考: linux/panthor/panthor_sched.c:2885-2887]`。
- panthor 复位前向能运行的组发 SUSPEND，复位后再 RESUME；SUSPEND 超时的组才改发 TERMINATE 并标为不可用 `[参考: linux/panthor/panthor_sched.c:2826-2905、:2991-3016]`。
- 固件停止响应时触发的复位不发 GLB_HALT，复位后重载全部固件段。只有 GLB_HALT 成功时才采用快复位：不重载段，只把 MCU 置为活动后重启。两种都要重新初始化全局接口 `[参考: linux/panthor/panthor_fw.c:1229-1280]`。

## CS 接口与队列环

- CS 控制区 `features`：低 8 位加 1 是工作寄存器数，`[15:8]` 是 scoreboard 数。
- CS 的 `config` 低 4 位是优先级，`[15:8]` 是门铃号。
- 每个 CS 队列一条环。环大小 4 KiB～64 KiB，必须是 2 的幂。
- 队列接口页 8 KiB：input 在 +0，output 在 +`0x1000`。
- 主机写 `input.insert` 与 `input.extract`；固件只写 `output.extract` 与 `output.active`。
- `insert` 与 `extract` 是单调字节偏移，不是环内偏移；环内位置按大小取模。
- 指令是 64 位字，操作码在 63:56 位。
- 作业指令流地址必须 64 B 对齐，长度必须是 8 B 的倍数。
- 环里的指令按缓存行取指。

CS 指令的常用操作码：

| 名字 | 值 | 用途 |
|---|---|---|
| `MOV48` | 1 | 写 48 位立即数或寄存器对 |
| `MOV32` | 2 | 写 32 位立即数 |
| `WAIT` | 3 | 等 scoreboard |
| `CALL` | 32 | 执行用户态指令流 |
| `FLUSH_CACHE2` | 36 | 清缓存并点亮 scoreboard |
| `ERROR_BARRIER` | 47 | 作业边界，故障后从这里恢复 |
| `SYNC_ADD64` | 51 | 同步对象加 1 |

## 同步对象

- 每队列一个 16 B 的同步对象：`seqno`（u64）、`status`（u32）、填充（u32）。
- 作业末尾的 `SYNC_ADD64.system_scope.propagate_err.nowait` 把 `seqno` 加 1。

## 门铃寄存器

- 门铃寄存器地址是 `0x80000 + n × 0x10000`，写 1 触发。
- 门铃 0 是全局门铃寄存器（doorbell 0），用于全局接口、CSG 请求和 CS 事件应答。
- 写门铃寄存器前必须先做一次屏障，否则固件可能先看到门铃寄存器、后看到环内容。

## MCU 控制与状态

| 寄存器 | 值 | 含义 |
|---|---|---|
| `MCU_CONTROL` | 0 | DISABLE，MCU 停 |
| `MCU_CONTROL` | 1 | ENABLE |
| `MCU_CONTROL` | 2 | AUTO |
| `MCU_STATUS` | 0 / 1 / 2 / 3 | DISABLED / ENABLED / HALT / FATAL |

- 固件不写 `MCU_CONTROL`，主机写；`MCU_STATUS` 由硬件更新。
- 启动完成的硬件信号是 JOB 的 `INT_RAWSTAT` bit31。
- 停机后 output 区的 `halt_status`：0 = 正常，`0x4E` = 固件 panic，`0x4F` = 固件看门狗。

## 定时器字段

三个定时器字段以 GPU 或系统计数器的 tick 为单位：

- `mod = ceil(µs × CNTFRQ / (1000000 << 10))`，上限 `0x7FFFFFFF`。
- bit31 为 1 表示用 GPU 计数器作时钟源；无法获得频率时才这样置位，此时取最大值。

`progress_timer` 不是微秒值，是 `PROGRESS_TIMEOUT_CYCLES >> 10`，恒为 `0x271000`；到期发 CSG 的 `PROGRESS_TIMER_EVENT`（`0x80000000`）。

## 术语

| 术语 | 定义 |
|---|---|
| CSF | Command Stream Frontend，Mali 的固件驱动前端 |
| CSG | 调度组，一组 CS 队列的容器 |
| CS | 队列，对应一条命令环 |
| entry | 固件镜像里的一个记录，类型见上文 |
| IFACE | 固件镜像里的段记录 |
