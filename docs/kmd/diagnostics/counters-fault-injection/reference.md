# 诊断计数与故障注入的参考

本文件逐个列计数器及其累加点与判据，并写 0xE01、0xC80、0xCC0 三个接口、日志行与读计数的工具。工作原理见 [design.md](design.md)。Escape 的信封、权限与码表见[诊断类 Escape](../diag-escapes/reference.md)。

## 哪个计数进哪个块

| 计数 | 结构 | 出口 |
|---|---|---|
| QAI、DDI、新 DDI、硬件调度 DDI、三路 ISR、DPC、按段 Escape、未知 QAI | `RKG_DIAG` | 0xE01（新 DDI 与硬件调度 DDI 除外，只进停机日志） |
| 分页操作 `PgOp[32]` | `RKG_DIAG` | 0xE01 的 `paging.op[32]` |
| 分页标量 `Pg[]` 的前 14 项 | `RKG_DIAG` | 0xE01 的 `paging` |
| 分页标量 `Pg[]` 的第 15 项起 | `RKG_DIAG` | 0xE01 的 `paging_ext` |
| 分配与空包 | `RKG_DIAG` | 0xE01 的 `alloc`；按进程的四项在 `process_alloc` |
| 调度新路径计数 | `RKG_WSTAT` | `sched counts` 日志行；不进 0xE01 |
| 呈现 GPU 拷贝登记 | `RKG_WSTAT` | `present blt reg counts` 日志行；不进 0xE01 |
| 展示计数（`PresentCalls` 等） | `RKG_DISP` | 0xE03 与停机 `disp present counts` 行 |

## 0xE01 `DIAG_COUNTERS`

- 接口口径见[诊断类 Escape 的参考](../diag-escapes/reference.md)的 0xE01 一节；本文件只列字段布局与各计数的来源。

| 偏移 | 字段 | 内容 |
|---|---|---|
| 0 | `magic`、`abi`、`size`、`flags` | 魔数 `0x44474B52`、ABI 版本、结构大小、保留 0 |
| 16 | `qai_slots`、`ddi_slots`、`ddi_count`、`irq_lines` | 64、64、63、3 |
| 32 | `qai[64]` | 每个 `DXGKQAITYPE_*` 被问次数 |
| 288 | `ddi[64]` | 每个 DDI 入口被调次数 |
| 544 | `isr_claimed`、`isr_not_ours`、`isr_while_off` | 三路中断的认领、不认领、断电时进例程 |
| 580 | `dpc`、`notify_interrupt` | DPC 次数、通知中断次数 |
| 588 | `escape_by_seg[3]` | 各段 Escape 调用次数 |
| 600 | `unknown_qai_total`、`unknown_qai_slots`、`unknown_qai[8]` | 未知 QAI 类型的合计与逐类次数 |
| 672 | `paging` | 32 个分页操作计数 + 14 个分页标量 |
| 864 | `esc_process_id`、`esc_thread_id`、`esc_irql`、`esc_flags` | 本次调用的上下文与形态位 |
| 920 | `paging_ext` | 18 个新增分页标量 |
| 1000 | `alloc` | 分配对象与空包计数 |
| 1048 | `process_alloc` | 本进程的分配四项（只有 ABI 5 请求有） |

`esc_flags` 的五个位见[诊断类 Escape 的参考](../diag-escapes/reference.md)。

## 调用计数：QAI、DDI、中断、Escape

| 计数器 | 含义 | 加在哪 | 回归脚本用它判什么 |
|---|---|---|---|
| `qai[64]` | 每个 `DXGKQAITYPE_*` 被问的次数，下标 = 类型值 | `QueryAdapterInfo` 入口，一次询问一次 | 不判 |
| `unknown_qai_total`、`unknown_qai[8]` | 类型值不小于 64 或应答不了的类型：合计与逐类次数，表满只计合计 | `RkgDiagCountQai`、`RkgDiagNoteUnknownQai` | 不判 |
| `ddi[63]` | 每个 DDI 入口被调的次数 | 每个入口第一行；分配五个在 `alloc.c`，ISR、DPC 在 `hw.c` | 见下条 |
| 三对创建与销毁 | 上下文、设备、进程各自的建与毁 | 同上 | 快照 A→B 的差值必须两两相等，否则打 `UNBALANCED` 并 FAIL |
| `ddi[CREATECONTEXT]` | 同上 | `CreateContext` 入口 | 日志里 `W ddi: create context …QueueCount` 拒绝行必须 0 条 |
| `isr_claimed[3]` | 三路中断里清掉 `INT_STAT` 并排 DPC 的次数 | 中断服务例程 | 不判；`gpudiag irqtest` 用它的增量判 |
| `isr_not_ours[3]` | 进例程但三路状态全 0 的次数 | 中断服务例程 | 不判 |
| `isr_while_off[3]` | 硬件未上电时进例程的次数 | 中断服务例程 | 不判 |
| `dpc` | DPC 例程次数 | DPC 入口 | 不判 |
| `notify_interrupt` | 调 `DxgkCbNotifyInterrupt` 的次数 | 中断通知的回调 | 不判 |
| `escape_by_seg[3]` | 0x800 段、0xC00 段、其余段（含 0xE00）各被调次数 | Escape 分发之前 | 不判 |

下标 0～2 的中断路固定是 job、mmu、gpu。`ddi[]` 的 63 个下标名（= `kmtprobe` 打印的名字）如下：

| 下标 | 名字 | 下标 | 名字 | 下标 | 名字 |
|---|---|---|---|---|---|
| 0 | `ADD_DEVICE` | 1 | `START_DEVICE` | 2 | `STOP_DEVICE` |
| 3 | `REMOVE_DEVICE` | 4 | `UNLOAD` | 5 | `RESET_DEVICE` |
| 6 | `SET_POWER_STATE` | 7 | `INTERRUPT_ROUTINE` | 8 | `DPC_ROUTINE` |
| 9 | `CREATEDEVICE` | 10 | `DESTROYDEVICE` | 11 | `CREATECONTEXT` |
| 12 | `DESTROYCONTEXT` | 13 | `SUBMITCOMMANDVIRTUAL` | 14 | `PREEMPTCOMMAND` |
| 15 | `CREATEALLOCATION` | 16 | `DESTROYALLOCATION` | 17 | `DESCRIBEALLOCATION` |
| 18 | `OPENALLOCATION` | 19 | `CLOSEALLOCATION` | 20 | `RESETFROMTIMEOUT` |
| 21 | `RESTARTFROMTIMEOUT` | 22 | `COLLECTDBGINFO` | 23 | `QUERYDEPENDENTENGINEGROUP` |
| 24 | `QUERYENGINESTATUS` | 25 | `RESETENGINE` | 26 | `GETNODEMETADATA` |
| 27 | `QUERY_CHILD_RELATIONS` | 28 | `QUERY_CHILD_STATUS` | 29 | `QUERY_DEVICE_DESCRIPTOR` |
| 30 | `GETSTANDARDALLOCATIONDRIVERDATA` | 31 | `CALIBRATEGPUCLOCK` | 32 | `FORMATHISTORYBUFFER` |
| 33 | `SETSTABLEPOWERSTATE` | 34 | `SETVIRTUALMACHINEDATA` | 35 | `DISPATCH_IO_REQUEST` |
| 36 | `CONTROL_ETW_LOGGING` | 37 | `QUERY_INTERFACE` | 38 | `CANCELCOMMAND` |
| 39 | `NOTIFY_ACPI_EVENT` | 40 | `QUERYADAPTERINFO` | 41 | `ESCAPE` |
| 42 | `CREATEPROCESS` | 43 | `DESTROYPROCESS` | 44 | `SETROOTPAGETABLE` |
| 45 | `GETROOTPAGETABLESIZE` | 46 | `BUILDPAGINGBUFFER` | 47 | `IS_SUPPORTED_VIDPN` |
| 48 | `ENUMVIDPNCOFUNCMODALITY` | 49 | `RECOMMENDFUNCTIONALVIDPN` | 50 | `SETVIDPNSOURCEVISIBILITY` |
| 51 | `COMMITVIDPN` | 52 | `UPDATEACTIVEVIDPNPRESENTPATH` | 53 | `QUERYVIDPNHWCAPABILITY` |
| 54 | `RECOMMENDMONITORMODES` | 55 | `SETVIDPNSOURCEADDRESS` | 56 | `GETSCANLINE` |
| 57 | `SETPOINTERPOSITION` | 58 | `SETPOINTERSHAPE` | 59 | `SYSTEMDISPLAYENABLE` |
| 60 | `SYSTEMDISPLAYWRITE` | 61 | `STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP` | 62 | `GETCHILDCONTAINERID` |

`NewDdi[]` 的十个槽位（2.9、3.0、3.2 新增的 DDI）与 `HwDdi[]` 的十四个槽位（硬件调度一族）只在停机 `ddi counts` 行里出现。

## 分页操作计数 `paging.op[32]`

每个 `DXGK_BUILDPAGINGBUFFER_OPERATION` 值一个槽，`BuildPagingBuffer` 每被调一次加一次，含同一个操作的重调。回归脚本不判这一组，只要求 `kmtprobe counters` 命令成功。

## 分页标量：0xE01 `paging` 的 14 个

| 键名 | 含义 | 加在哪 | 回归脚本用它判什么 |
|---|---|---|---|
| `immediate` | 没有 DMA 缓冲、当场执行的次数 | `paging.c` 的三处当场执行分支 | 不判 |
| `records` | 写进私有数据区的记录条数 | 记录生成处 | 不判 |
| `executed` | 执行过的记录条数 | 执行入口 | 不判 |
| `insufficient` | 返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` 的次数 | 缓冲不够的各个出口 | 不判 |
| `pte_written` | 写出的页表项数，按项数累加 | 写页表项的两处 | 不判 |
| `bad` | 参数不合法、按空操作处理的次数 | 各操作的参数检查 | 不判 |
| `reserved_hits` | Level 1 更新与本进程预留区重叠的操作数 | 更新路径 | 不判 |
| `evict_notify` | 带 `NotifyEviction` 的更新操作数 | 更新路径 | 不判 |
| `process_created` | `CreateProcess` 次数 | 进程建立处 | 不判 |
| `process_destroyed` | `DestroyProcess` 次数 | 进程拆除处 | 不判 |
| `resv_ok` | 预留成功次数 | 预留结果处 | 不判 |
| `resv_fail` | 预留失败次数（不致命） | 同上 | 不判 |
| `set_root` | `SetRootPageTable` 次数 | 根表设置处 | 不判 |
| `dc_clean` | 清数据缓存范围的调用次数 | `paging.c` 的两处 | 不判 |

## 分页标量：`paging_ext` 的 18 个

| 键名 | 含义 | 加在哪 | 回归脚本用它判什么 |
|---|---|---|---|
| `resv_rewrite` | 执行时真的改写了预留项的记录数 | 更新执行处 | 不判 |
| `resv_unlink` | 驱逐通知访问到装预留项的上级表的操作数 | 更新与驱逐两处 | 不判 |
| `resv_leaf_write` | Level 0 覆盖区落进本进程预留区，应为 0 | 更新路径 | 不判 |
| `leaf_alloc` | 内核叶表页分配张数，每进程 32 | 预留建立处 | 不判 |
| `leaf_free` | 内核叶表页释放张数 | 预留拆除处 | 不判 |
| `leaf_fail` | 叶表分配失败的进程数 | 两处 | 不判 |
| `excl_mismatch` | 独占分配映进了别的进程 | 更新执行处 | 不判 |
| `halloc_ours` | Level 0 更新的 `hAllocation` 是本驱动分配的操作数 | 更新路径 | 不判 |
| `halloc_foreign` | 同上，但句柄不是本驱动的 | 同上 | 不判 |
| `halloc_null` | 同上，但句柄为空 | 同上 | 不判 |
| `as_flush` | 写完页表或清 TLB 时占住地址空间的命令成功 | 地址空间命令处 | 不判 |
| `as_flush_fail` | 同上的命令失败 | 同上 | 不判 |
| `root_as_update` | 根表落在一个已占 AS 的 VM 上，`RkgVmSetRoot` 同时把 TRANSTAB 与 UPDATE 发下去 | 根表设置处与更新执行处 | 不判 |
| `proc_gone` | 执行记录时进程已不是本驱动的进程 | 两处执行 | 不判 |
| `kobj_map` | 内核对象映进本进程预留区 | 映射处 | 快照差值必须等于 `kobj_unmap`，否则打 `UNBALANCED` 并 FAIL |
| `kobj_unmap` | 上面那次映射的解除 | 解除处 | 同上 |
| `kobj_fail` | 映射失败（无预留、叶表缺、区内地址不足） | 映射处 | 不判 |
| `resv_relink_l2` | Level 2 记录改写指向本进程的内核一级表 | 更新执行处 | 不判 |

## 分配与空包：`alloc` 的 11 个

| 键名 | 含义 | 加在哪 | 回归脚本用它判什么 |
|---|---|---|---|
| `created` | `CreateAllocation` 建成的分配个数 | 建成处 | 快照差值必须与 `destroyed`、`freed` 三者相等 |
| `destroyed` | 销毁时认得的句柄数（放创建引用） | 两处 | 同上 |
| `freed` | 引用归零、真正释放的分配个数 | 释放处 | 同上 |
| `opened` | `OpenAllocation` 建的设备侧引用个数 | 打开处 | 不判 |
| `closed` | `CloseAllocation` 放掉的引用个数 | 两处 | 不判 |
| `rejected` | 私有数据不合格、返回 `INVALID_PARAMETER` 的个数 | 两处 | 不判 |
| `bad_handle` | 销毁、打开、关闭遇到不认识的句柄 | 四处 | 不判 |
| `resident_on` | 驻留通知置 1 | 驻留处 | 不判 |
| `resident_off` | 驻留通知置 0 | 同上 | 不判 |
| `residency_foreign` | 驻留通知的句柄不是本驱动分配 | 驻留处 | 不判 |
| `null_submits` | 系统上下文空包按空操作完成的次数 | 提交入口 | 不判；`alloc counts` 日志行是日志窗口的结束标记 |

对账判据见回归脚本的差值段与失败文案。日志窗口以 `alloc counts` 这一组为结束。

## 0xC80 `DEVICE_INFO` 的四个计数

| 字段 | 含义 | 加在哪 | 回归脚本用它判什么 |
|---|---|---|---|
| `jobs_submitted` | 放进队列的作业数 | 两处入队 | 不判；`gpudiag engine info` 打印，人工看与完成数是否相等 |
| `jobs_completed` | 报过完成的作业数 | 完成处 | 同上 |
| `reset_count` | 成功复位次数 | 手动与其他慢复位、TDR 重启 | 判死注入前后必须加 1 |
| `last_reset_reason` | 最近一次复位的原因码 | 两处复位收尾 | 判死注入后必须是 1 |

原因码 1～8 的名字与来源见[故障检测的参考](../../recovery/fault-detection/reference.md)。

## 0xCC0 `ENGINE_CTL`

0xCC0 的码表、权限、参数结构与返回码见[渲染类 Escape 的参考](../../uapi/render-escapes/reference.md)的 `0xCC0 ENGINE_CTL` 一节，`START`、`STOP` 两个子操作归[启动、停止与撤销](../../lifecycle/start-stop/README.md)；本模块只用它判回归里 `FAULT_INJECT` 这一段：判命令回 `engine fault: OK` 与 `reason 1` 回显，再按 0xC80 的两个计数判 `resets` 加 1 且原因是 1。

## 日志行

| 行 | 何时 |
|---|---|
| `I diag: stop device: ddi counts: <名字>=<次数> …` | `StopDevice` 开头，只打非零项；续行带 ` (cont.)`；全零打 ` (none)` |
| `I diag: stop device: qai counts: …`、`… qai unknown types (total N): …` | 同上 |
| `I diag: stop device: paging op counts: op(<n>)=<次数>` | 同上 |
| `I diag: stop device: paging counts: <键名>=<次数>` | 同上 |
| `I diag: stop device: alloc counts: created=… null_submits=…` | 同上，11 项全打（含 0） |
| `I diag: stop device: disp present counts: …` | 同上，有显示上下文且调用过才打 |
| `I sched counts (<原因>): …` | `RkgWStatLog`，计数有变化时；原因取 `persist`、`stop device` 一类 |
| `E reset: <原因>: engine faulted, completions stopped, waiting for the VidSch TDR` | 判死注入后置故障标志 |
| `W engine_ctl: FAULT_INJECT reason <n> …: engine faulted <旧值> -> 1 …` | 注入请求被接受 |
| `W reset: requested (<原因>)`、`W reset: done in <n> us (<原因>), engine READY, reset_count <n>` | 复位排队与收尾 |
| `W reset: manual reset not finished within <n> ms …` | 手动复位等到超时 |

0xE01 成功时不记日志；被拒时按 Escape 的通用规则记一行调试日志。

## 读计数的工具

| 命令 | 读什么 | 输出与判据 |
|---|---|---|
| `kmtprobe counters` | 0xE01 全块 | 逐项打印 `qai`、`ddi`、`paging`、`paging_ext`、`alloc_counts`、未知 QAI；`kmtprobe counters` 要 1064（ABI 5） |
| `gpudiag counters` | 0xE01 全块 | 打印后核对块大小，判 `counters: OK`；按 ABI 4 读 1048 |
| `gpudiag engine info` | 0xC80 | 打印 `jobs submitted … completed …`、`resets <n>, last reason <n> (<名字>)` |
| `gpudiag engine reset` | 0xCC0 的 `RESET` | 判 `engine reset: OK`、`reason 7 (manual)`、引擎 READY；回 PENDING 不算失败 |
| `gpudiag engine fault <1..6>` | 0xCC0 的 `FAULT_INJECT` | 判 `engine fault: OK` 与 `reason <n> (<名字>)` |
| `kmtsmoke` 各轮 | 0xE01 前后快照 | 各轮自己比分配与栅栏的差值 |

开发板回归的步骤与判据见 [testing.md](testing.md)。
