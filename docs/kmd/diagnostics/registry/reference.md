# 注册表参数的参考

本文件是全部注册表开关的总表：只写名称、类型、缺省值、读取时机、改后要做什么与所属模块的链接。开关的含义、取值范围与拒绝原因写在所属模块里，本文件不重复。

## 位置

两处，位置都由系统按驱动对象给出，驱动不拼路径：

- 参数键：`HKLM\SYSTEM\CurrentControlSet\Services\<服务名>\Parameters`。普通变体的服务名是 `rk3588gpu`，计算变体是 `rk3588gpuc`。驱动包 INF 在这里写入面向用户的开关缺省值（`HKR,Parameters,<名>,%REG_DWORD%,<值>`，带“不覆盖已有值”的位），按系统规定只读，驱动不改它。管理员与安装脚本写的设置也在这里。
- 持久状态键：`IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState` 返回的子键，每个服务一份，名字由系统给出。驱动运行时写回的值放这里：一次性开关写回的 0（`HwSch`、10 个视频单元开关与 `VideoSramRcb`）、探查档退出写回的 `Mpo` 0、`StartFailAt`、`HandbackFailAt` 与 `TdrSoftResetFail` 的本次开机标记 `StartFailAtBoot`、`HandbackFailAtBoot`、`TdrSoftResetFailBoot`，以及 `SavedLog`。

同一次开机的显示开关另有一个启动项标记 `RKGPUDISPLAY`，写在 `SystemStartOptions` 里，不在注册表中。

## 读取通道

| 环节 | 做法 |
|---|---|
| 存路径 | 驱动加载时把 `RegistryPath` 存一份副本，最多 512 个字符；读服务键自己的 `ImagePath` 用它 |
| 打开参数键 | `IoOpenDriverRegistryKey(DriverObject, DriverRegKeyParameters, …)` |
| 打开持久状态键 | `IoOpenDriverRegistryKey(DriverObject, DriverRegKeyPersistentState, …)` |
| 开关的读取顺序 | 持久状态键里的同名值是一次性开关写回的撤销值，只在参数键仍是 2 时优先（参数键打不开或值读不出来时同样按它）；参数键里没有这个值或不是 2 时它已过期，驱动删掉它、写一行 `reg: persistent state <名> <值> dropped (delete <状态>): …`，改读参数键。持久状态里有这个值但读不出来时把那个状态上报给调用方，不回退（`GpuRegQueryULongSwitchEx`） |
| IRQL 限制 | 不是 PASSIVE 一律读不了，返回“找不到” |
| 读 DWORD | `ZwQueryValueKey`，只认 `REG_DWORD` 且长度 4，其它类型回类型不符 |
| 读字符串 | `REG_SZ` 与 `REG_EXPAND_SZ` 原样取出，不展开环境变量，去掉结尾 NUL |
| 读多字符串 | `PriorityProcesses` 直接 `ZwQueryValueKey`，要求 `REG_MULTI_SZ` 且长度是偶数 |
| 写回 DWORD | `ZwSetValueKey` 写持久状态键，成功后立即 `ZwFlushKey`；三步的结果分开进日志 |
| 写回二进制 | `SavedLog` 写持久状态键，不刷盘（开机早期刷盘会失败，由系统的延迟写落盘） |
| 句柄 | 每次读完就关，不长期持有 |

一次性开关取值 2 的写回目标是持久状态键，参数键里管理员写的 2 因此不会被驱动改掉。写回之后再要一次性打开，把参数键改成别的值、重载一次驱动（过期的 0 在这一次被删掉），再写 2；或直接删掉持久状态键里的同名值。参数键一直是 2 时持久状态里的 0 照旧作数：打开后整机复位，下次开机读到 0。改成 1、3 或删掉参数键里的值都立即按参数键走，不会被旧的 0 遮住。

## 读绝对路径的一处

`driver/dispout_core.c` 的 `RkgDispReadStartOptions` 仍按绝对路径读 `\Registry\Machine\SYSTEM\CurrentControlSet\Control\SystemStartOptions`：本次开机的启动项原文（`RKGPUDISPLAY` 标记按词匹配）。系统没有给出读启动项的接口——`IoOpenDriverRegistryKey` 只给服务的两处键，`RtlQueryRegistryValues` 一类只按给定的键读，启动项不在服务键下。因此保留这一处，只读一个字符串值，失败按"没有标记"处理。查过的词：`SystemStartOptions`、`loadoptions`、`boot option`；目录 `ext-src/windows-driver-docs/windows-driver-docs-pr`、`ext-src/windows-driver-docs-develop`、`ext-src/ms-wdd-dch` 与 WDK 10.0.26100.6584 的 `km/` 头（`wdm.h`、`ntddk.h`）。未查到系统接口。

## 时机

| 时机 | 读哪些 |
|---|---|
| 驱动加载（`DriverEntry`，PASSIVE） | `LiveLog`、`LogFileMaxMB`、`LogFilesKeep`、`GpuDisplay`、`SetTimings`、`ConnChange`、`PostComp`、`FlipTrace`、`HwSch`、`HwFlipQueue`、`Vrr`、`PeriodicFrame`、`DisplayEngineReset`、`NewDdiStubs`、`FeatureProbe`、启动项标记 |
| 设备启动（`StartDevice`，PASSIVE，每次一次） | 其余全部：`StartFailAt` 最先读（紧接它的是 `HandbackFailAt`），其余在 `GpuReadStartParams` 与 `RkgEngineApplyParams` 里读 |
| 启动设备成功之后与每次回到 D0 | `VideoEnable`（视频单元的上电链；停止设备与 D3 不读它，按已上电的状态下电） |
| 显示上下文建立时 | 显示开关里标“显示上下文”的那些 |
| 0xE0F 每次设定、0xE03 每次查询、热插拔线程每 1 s、第二个口读到 EDID 之后、CommitVidPn 每次提交与第一个口每次上电 | 四个测试开关，见下表 |

## 总表

| 名称 | 类型 | 缺省值 | 读取时机 | 改后要做什么 | 所属模块 |
|---|---|---|---|---|---|
| `LiveLog` | `REG_DWORD` | 0（INF 写入 0，不覆盖已有值；没有这个值时也是 0） | 驱动加载 | 重载驱动 | [内核日志](../kernel-log/README.md) |
| `LogFileMaxMB` | `REG_DWORD` | 64 | 驱动加载 | 重载驱动 | [内核日志](../kernel-log/reference.md#注册表开关) |
| `LogFilesKeep` | `REG_DWORD` | 4 | 驱动加载 | 重载驱动 | [内核日志](../kernel-log/reference.md#注册表开关) |
| `SavedLog` | `REG_BINARY` | 驱动写入（持久状态键） | 启动失败、拆除、休眠与关机、移除设备时覆盖写入 | 不适用（驱动写入） | [内核日志](../kernel-log/README.md) |
| `FirmwarePath` | `REG_SZ` 或 `REG_EXPAND_SZ` | 不再写入；管理员手工写回时当覆盖用 | 设备启动 | 重启 GPU 设备 | [固件读取与解析](../../firmware/loading/README.md) |
| `JobTimeoutMs` | `REG_DWORD` | 5000 | 设备启动 | 重启 GPU 设备 | [故障检测](../../recovery/fault-detection/reference.md) |
| `BoQuotaMB` | `REG_DWORD` | 物理内存的 3/4 | 设备启动 | 重启 GPU 设备 | [内核缓冲与 tiler 堆](../../memory/kernel-buffers/README.md) |
| `FwPrioReorder` | `REG_DWORD` | 1 | 设备启动 | 重启 GPU 设备 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md) |
| `PriorityProcesses` | `REG_MULTI_SZ` | 空（只有内建的 `dwm.exe`） | 设备启动 | 重启 GPU 设备 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md) |
| `TimeSliceMs` | `REG_DWORD` | 50 | 设备启动 | 重启 GPU 设备 | [槽位调度与优先级](../../scheduling/slot-scheduling/README.md) |
| `OomSuspendTestUs` | `REG_DWORD` | 0（关闭；1～5000 是诊断注入：每次回 0 块之后按这个微秒数挂起一次，只在回归切片与排障时打开，启动行写成 W；超出与不是 `REG_DWORD` 的值按 0 并写原因） | 设备启动 | 重启 GPU 设备 | [槽位调度与优先级的接口](../../scheduling/slot-scheduling/reference.md#注册表开关)；设计见[槽位调度的设计](../../scheduling/slot-scheduling/design.md)的"tiler OOM 回复前后的挂起暂缓" |
| `StallKickMs` | `REG_DWORD` | 10 | 设备启动 | 重启 GPU 设备 | [命令环与门铃](../../scheduling/rings/README.md)；开关含义见[故障检测的参考](../../recovery/fault-detection/reference.md) |
| `EngineReset` | `REG_DWORD` | 1 | 设备启动 | 重启 GPU 设备 | [单引擎复位](../../recovery/engine-reset/README.md) |
| `WarmPower` | `REG_DWORD` | 1 | 设备启动 | 重启 GPU 设备 | [温断电与温重启](../../hibernate/warm-power/README.md) |
| `PowerCycleTest` | `REG_DWORD` | 0 | 设备启动 | 重启 GPU 设备 | [电源循环测试](../../hibernate/power-cycle-test/README.md) |
| `StartLeftoverHardReset` | `REG_DWORD` | 1（缺省：残留状态软复位清不掉时补一次 CRU 硬复位加电源域循环；写 0 回到软复位清不掉即 `BROKEN`；非 0 按 1）。先读持久状态键、再读参数键 | 设备启动 | 重启 GPU 设备 | [启动、停止与撤销 › 新上下文的残留状态恢复](../../lifecycle/start-stop/design.md#新上下文的残留状态恢复) |
| `TdrSoftResetFail` | `REG_DWORD` | 0（关闭；非 0 按 2。只供测试的注入：TDR 的软复位在完成后被判为超时，从而走已有的 CRU 硬复位与电源域一段；值 2 另加一次 CSG 挂起确认丢失，本次设备启动只丢一次。缺省关时不改变行为，正式包不写这个值，管理员不写就不生效）。上一次开机留下的值在每次开机的第一次 `StartDevice` 按 0 处理（写一行 `W … left over from the previous boot`），并把这次开机记进持久状态键 `TdrSoftResetFailBoot`：值只对「设定之后的那一次设备启动」生效 | 设备启动 | 重启 GPU 设备 | [TDR 的验证](../../recovery/tdr/testing.md)；[挂起与唤醒的开发板测试](../../scheduling/preemption/testing.md)；[复位与缓存维护](../../hw-access/reset-cache/README.md) |
| `TermAckDrop` | `REG_DWORD` | 0（关闭；2 及以上按位域解释。只供测试的注入：把选定槽选定的那一种状态请求的确认当没到——杀组路径等满 100 ms、重发 20 ms 之后排复位，复位②③ 只跳过记了账的槽，其余槽照常终止并按固件确认收尾；一次设备启动只丢一次，用过即作废。`1` 是旧写法，等同 `0x00010000`；槽掩码 `0` 时用位 `[15:12]` 选"头几个发出该类型请求的槽"（`2` = 两个槽），槽号写在低字节在板上不可靠；`StartDevice` 之后 5 s 内一次都不丢（设备重启拆上一次上下文时的 `TERMINATE` 不再消耗一次性注入）：自动选槽、每一次都丢、只丢 `TERMINATE`；2 及以上按位域：`[7:0]` 槽掩码（bit i = CSG i，`0` = 本设备启动里第一个发出被丢类型请求的槽，可多位）、`[11:8]` 丢该槽第几次同类请求（`0` = 每一次含重发，`1` = 只丢第一次）、位 `16` 丢 `TERMINATE`、位 `17` 丢 `SUSPEND`、位 `18` 丢 `START`/`RESUME`（三位都不写只丢 `TERMINATE`）。正式包不写这个值，管理员不写就不生效）。上一次开机留下的值在每次开机的第一次 `StartDevice` 按 0 处理（写一行 `W … left over from the previous boot`），并把这次开机记进持久状态键 `TermAckDropBoot`：值只对「设定之后的那一次设备启动」生效 | 设备启动 | 重启 GPU 设备 | [单引擎复位的接口与开关](../../recovery/engine-reset/reference.md)；[单引擎复位的验证](../../recovery/engine-reset/testing.md) |
| `DiagPhysAccess` | `REG_DWORD` | 0（关闭；仅 1 打开，其他值按 0 处理）。只关 Escape 0x811 `READ_PHYS` 与 0x812 `WRITE_PHYS` 两个码 | 设备启动读初始值；此后每笔 0x811、0x812 判定之前重读 | 运行时（下一次 Escape） | [诊断类 Escape](../diag-escapes/reference.md)的 0x811、0x812 一节 |
| `DiagWbCommitSys` | `REG_DWORD` | 0（关闭；仅 1 打开，其他值按 0 处理）。打开时画面回读（Escape 0xE10）的第一种提交写法装不上，再试一次带 sys 提交位的备用写法；它不是厂商写法，只供上板取证 | 每笔 0xE10 校准与取帧之前重读 | 运行时（下一次 Escape） | [画面回读的寄存器事实](../../../display/scanout/writeback/platform.md#提交与生效) |
| `GpuClockMHz` | `REG_DWORD` | 594 | 设备启动 | 重启 GPU 设备 | [运行频率](../../power/clock-rate/README.md) |
| `GpuDvfs` | `REG_DWORD` | 1（按负载调档） | 设备启动读一次；选档线程每 1 s 重读 | 运行时（1 s 内） | [调频与调压](../../power/dvfs/README.md) |
| `GpuThermalTripC` | `REG_DWORD` | 85（50～85，表外夹到最近的边界） | 设备启动读一次；选档线程每 1 s 重读 | 运行时（1 s 内） | [温控降频](../../power/thermal/README.md) |
| `StartFailAt` | `REG_DWORD` | 0（关闭）。只供测试的启动失败注入。参数键按系统规定只读，驱动不改它：上一次开机留下的值在每次开机的第一次 `StartDevice` 按 0 处理（写一行 `W … left over from the previous boot: ignored`），并把这次开机记进持久状态键 `StartFailAtBoot`；同一次开机内再写值并重启 GPU 设备照常注入 | 设备启动，早于其余参数 | 重启 GPU 设备 | [启动、停止与撤销](../../lifecycle/start-stop/README.md) |
| `HandbackFailAt` | `REG_DWORD` | 0（关闭）。只供测试的停机交回失败注入：1 = 写回一步判没读回确认、报告回滚确认；2 = 同一处判没确认、报告回滚也没确认。缺省关时不改变行为，正式包不写这个值。残留值的处理与 `StartFailAt` 同一依据：每次开机的第一次 `StartDevice` 按 0 处理（写一行 `W … left over from the previous boot: ignored`），并把这次开机记进持久状态键 `HandbackFailAtBoot`；同一次开机内再写值并重启 GPU 设备照常注入 | 设备启动，紧接 `StartFailAt` 之后读一次 | 重启 GPU 设备 | [第一个口接管的测试](../../../display/scanout/port0-takeover/testing.md#停机交回的失败注入) |
| `GpuPv` | `REG_DWORD` | 1（缺省声明半虚拟化能力位；写 0 关闭） | 设备启动 | 重启 GPU 设备 | [适配器能力](../../lifecycle/adapter-caps/reference.md) |
| `GpuRtpm` | `REG_DWORD` | 0（不做整 GPU 域运行时断电，维持缺省 0；1 = 报 WDDM 电源组件，本板无 PEP 系统不下发 F1；2 = 驱动自管，空闲 200 ms 温断电，三片专项切片均已通过，需整域省电可手设 2）。其它取值按 0 并写一行 `W` | 设备启动（`RkgVidNodesSet` 读一次，回到 D0 不重读） | 重启 GPU 设备 | [运行时电源](../../power/runtime-pm/README.md) |
| `HwCounters` | `REG_DWORD` | 0（关闭；仅 1 打开，其他值按 0 处理） | 设备启动 | 重启 GPU 设备 | [Mali 硬件性能计数器](../hw-counters/README.md) |
| `PfPreRead` | `REG_DWORD` | 0（关闭；非 0 打开）。只供上板取证，性能测量时不打开 | 设备启动 | 重启 GPU 设备 | [页错误的处理设计 › 提交前快照](../../recovery/page-faults/design.md#11.%20提交前快照) |
| `PfScan` | `REG_DWORD` | 0（关闭；非 0 按 1 打开）。诊断用，只供上板取证：打开后每次设备启动前 4 次页错误（`PfFirst` 可调）各写一组 `pfscan` 现场扫描行并做内存扫描；关时不扫描，只在每次设备启动前 4 次页错误写 `pfheap` 堆行 | 设备启动 | 重启 GPU 设备 | [页错误的接口与日志 › 诊断开关](../../recovery/page-faults/reference.md#2.5%20诊断开关) |
| `PfFirst` | `REG_DWORD` | 0（用内建的次数上限：归属行前 16 次，命令流转储、`pfscan` 与 `pfheap` 各前 4 次；非 0 时这四项都取这个值，最大 1024）。只供诊断调整次数上限 | 设备启动 | 重启 GPU 设备 | [页错误的接口与日志 › 诊断开关](../../recovery/page-faults/reference.md#2.5%20诊断开关) |
| `PfHeapAll` | `REG_DWORD` | 0（关闭；非 0 按 1 打开）。诊断用，只供上板取证：打开后页错误的堆行每个堆写到 64 块（关时 16 块；各行格式不变，超出时提示行里的 at most 上限随开关变）；命令流转储（`pfdump`）对每个解出的 Polygon List 另写其所在块头尾各 256 字节；带硬件队列且队列数不少于 6 的组（D3D12 与硬件调度下的 Vulkan）按 CS 3 顶点与分块、CS 4 片元认角色（关时仍 CS 0/1，不读 CS 4）；其余路径不变 | 设备启动 | 重启 GPU 设备 | [页错误的接口与日志 › 诊断开关](../../recovery/page-faults/reference.md#2.5%20诊断开关) |
| `PushTrace` | `REG_DWORD` | 0（关闭；非 0 按 1 打开）。诊断用，只供上板取证：打开后每个写进环的作业记一条推入记录（环满覆盖最旧），页错误时写出推入记录，`vm: unhandled page fault` 行尾加 GPU 时间戳（与 `tiler_oom_diag` 是同一个计数器）；缺省关时不记不写，只多一次调用 | 设备启动 | 重启 GPU 设备 | [页错误的接口与日志 › 诊断开关](../../recovery/page-faults/reference.md#2.5%20诊断开关) |
| `KboInit` | `REG_DWORD` | 1（0 与 2 只供上板对照与实验；表外的值按 1） | 设备启动 | 重启 GPU 设备 | [内核缓冲与 tiler 堆的设计](../../memory/kernel-buffers/design.md)的"清零之后的缓存维护"一节 |
| `FlushIdMode` | `REG_DWORD` | 0（提交时取刷新号；1 每个作业无条件刷新，保留作复现 Zink 页错误的手段；2 写环时取号，只供对照；表外的值按 0） | 设备启动 | 重启 GPU 设备 | [命令环的设计](../../scheduling/rings/design.md)的"缓存刷新号"一节 |
| `JobFlushOp` | `REG_DWORD` | 0（1、2、3 只供上板实验，启动时写一行 W 级警告：1 与 2 使作业可能读到 GPU 缓存里的旧数据，3 使作业之间不失效只读缓存；表外的值按 0） | 设备启动 | 重启 GPU 设备 | [命令环的设计](../../scheduling/rings/design.md)的"缓存刷新号"一节 |
| `JobFlushStress` | `REG_DWORD` | 0（关闭；1～6 只供上板实验，只对经 PanVK 的负载生效，启动时写一行 W 级警告；大于 6 按 6） | 设备启动 | 重启 GPU 设备 | [命令环的设计](../../scheduling/rings/design.md)的"缓存刷新号"一节 |
| `CrossGroupOrder` | `REG_DWORD` | 0（关闭；非 0 按 1。只供上板诊断：WDDM 作业等别的上下文提交号更小的包都做完才写环，启动时写一行 W 级警告） | 设备启动 | 重启 GPU 设备 | [命令环的设计](../../scheduling/rings/design.md)的"跨组按提交号写环"一节 |
| `JobFlushCleanMask` | `REG_DWORD` | 0x50002（低位第 n 位为 1 时子队列 n 的作业序言不失效其它缓存，L2 与 LSC 照样清理并失效；高位 `[23:16]` 位 `16 + n` 为 1 时，按 `0x233` 失效其它缓存的非片元子队列 n 先用 `SYNC_WAIT64` 等此前入队的 CS 1 片元作业完成。缺省 0x50002 = 低位 0x2（PanVK 片元子队列 CS 1 不失效其它缓存）+ 高位位 16 与位 18（CS 0 与 CS 2 失效其它缓存前等 CS 1）；0 = 各子队列都照 `JobFlushOp`，其余值如 `0x2`、`0x10002` 只供上板实验。启动时写一行 `start device: JobFlushCleanMask 0x<值> (…)`，取值是 0x50002 时为 I 级，不是 0x50002 时为 W 级） | 设备启动 | 重启 GPU 设备 | [命令环的设计](../../scheduling/rings/design.md)的"缓存刷新号"一节、[页错误的验证](../../recovery/page-faults/testing.md) 2.4 节第 13 条 |
| `PfSceneSeq` | `REG_DWORD` | 0（关闭；非 0 只供上板取证） | 设备启动 | 重启 GPU 设备 | [页错误的接口与日志 › 诊断开关](../../recovery/page-faults/reference.md#2.5%20诊断开关) |
| `CohFlushOnMap` | `REG_DWORD` | 0（关闭；非 0 打开）。打开后叶级更新指向的页里，归自留区（驱动自己的页）的做一次 `KeFlushIoBuffers`，其余只计数。只供上板取证，性能测量时不打开 | 设备启动 | 重启 GPU 设备 | [GPU 页表与分页操作的设计](../../memory/page-tables/design.md)的"诊断开关 `CohFlushOnMap`"一节 |
| `GpuDisplay` | `REG_DWORD` | 1（没写或类型不对时按 1；写 0 关显示） | 驱动加载 | 重载驱动（启动项标记要重启整板） | [扫描与翻页](../../../display/scanout/README.md) |
| `SetTimings` | `REG_DWORD` | 1（显示段挂 `DxgkDdiSetTimingsFromVidPn`，目标模式集报 4:2:0 的位并收只支持 4:2:0 的模式；非 0 值都按 1。写 0 时不挂，时序提交走 `DxgkDdiCommitVidPn`，4:2:0 的位不报，系统无法切到 HDR 色彩空间） | 驱动加载（与 `GpuDisplay` 同处） | 重载驱动 | [时序提交新接口](../../../display/topology/set-timings/README.md) |
| `ConnChange` | `REG_DWORD` | 1（非 0 按 1；没写或类型不对按 1） | 驱动加载（与 `SetTimings` 同处） | 重载驱动 | [连接变化](../../../display/monitors/connector-change/README.md) |
| `Vop2Irq` | `REG_DWORD` | 0 | 设备启动 | 重启 GPU 设备 | [扫描与翻页](../../../display/scanout/README.md) |
| `FlipTrace` | `REG_DWORD` | 0 | 驱动加载 | 重载驱动 | [独立翻页](../../../display/present/independent-flip/README.md) |
| `Hdmi1Port` | `REG_DWORD` | 1 | 显示上下文建立 | 重启 GPU 设备 | [源与 DDI 表](../../../display/topology/sources-ddi/README.md) |
| `DpPort` | `REG_DWORD` | 1 | 显示上下文建立 | 重启 GPU 设备 | [显示目标接入](../../../usbc-dp/output/target/README.md) |
| `HwCursor` | `REG_DWORD` | 1 | 显示上下文建立 | 重启 GPU 设备 | [光标](../../../display/scanout/cursor/README.md) |
| `GammaLut` | `REG_DWORD` | 1 | 显示上下文建立 | 重启 GPU 设备 | [Gamma LUT](../../../display/color/gamma-lut/README.md) |
| `ColorTransform` | `REG_DWORD` | 1（写 0 关闭） | 显示上下文建立 | 重启 GPU 设备 | [色彩变换矩阵](../../../display/hdr/color-transform/README.md) |
| `RgbRange` | `REG_DWORD` | 0 | 接管时的快照 | 重启 GPU 设备 | [量化范围](../../../display/color/quant-range/README.md) |
| `Port0PowerOff` | `REG_DWORD` | 1（写 0 关闭） | 显示上下文建立 | 重启 GPU 设备 | [显示器电源](../../../display/monitors/monitor-power/README.md) |
| `FirstPortModeset` | `REG_DWORD` | 1 | 接管时的快照 | 重启 GPU 设备 | [第一个口换模式](../../../display/hdmi/port0-mode-switch/README.md) |
| `Port0ScdcWatch` | `REG_DWORD` | 1 | 显示上下文建立 | 重启 GPU 设备 | [HDMI 2.0 高码率](../../../display/hdmi/hdmi20-tmds/README.md) |
| `ScdcGraceMs` | `REG_DWORD` | 2000 | 显示上下文建立 | 重启 GPU 设备 | [HDMI 2.0 高码率](../../../display/hdmi/hdmi20-tmds/README.md) |
| `HdmiMaxPixelKhz` | `REG_DWORD` | 600000 | 显示上下文建立 | 重启 GPU 设备 | [HDMI 2.0 高码率](../../../display/hdmi/hdmi20-tmds/README.md) |
| `DeepColor` | `REG_DWORD` | 1（0 = 关闭 10 位输出，两个口都按 8 位输出；非 0 都按 1 处理；改后要重启 GPU 设备） | 显示上下文建立 | 重启 GPU 设备 | [输出位深](../../../display/color/deep-color/README.md) |
| `WireFormat` | `REG_DWORD` | 0（1、2、3 只报所选的一种编码：1 = YCbCr 4:4:4、2 = 4:2:2、3 = 4:2:0；凡报告所选编码的模式，RGB 与其余编码置 0，没有所选编码的模式仍报 RGB，测试用） | 显示上下文建立 | 重启 GPU 设备 | [YCbCr 线路格式](../../../display/hdr/wire-format/README.md) |
| `HdrCaps` | `REG_DWORD` | 1（1 = HDR10 输出打开：显示能力扩展结构报 `HdrARGB10ScanoutSupport`，接口 2.7 及以上另报 `Hdr10MetadataSupport`；按 EDID 报 `MonitorLinkInfo.Capabilities` 的位 1 `WideColorSpace` 与位 2 `HighColorSpace`；不改 `WireFormat`。0 = 关闭，这些都不做。按原值读，只有 1 生效，2 等其它值与 0 相同。`SetTimings` 为 0 时按 0 处理，启动日志写出原因。不改变 `DeepColor`：`DeepColor` 写 0 时 HDR 输出保持 8 位线路。改后要重启 GPU 设备） | 显示上下文建立 | 重启 GPU 设备 | [HDR10 信令](../../../display/hdr/hdr10-signaling/README.md) |
| `Displayable` | `REG_DWORD` | 1（非 0 报 `MiscCaps.DisplayableSupport`） | 显示上下文建立 | 重启 GPU 设备 | [适配器能力](../../lifecycle/adapter-caps/reference.md) |
| `VopMmuFaultTest` | `REG_DWORD` | 0（关闭；仅 1、2 生效，注入一次受控只读页错误） | 显示上下文建立读一次；每次尝试注入之前重读 | 运行时（下一次可见性打开） | [扫描段](../../memory/scanout-segment/README.md) |
| `FlipRejectOnce` | `REG_DWORD` | 0（不设；1、2、3 各注入第一次翻转的一种拒绝） | 显示上下文建立读一次；0xE0F 写入 Escape 每次设定（下一笔翻页立即按新值）；热插拔线程每 1 s 重读注册表作后备（值变了才换） | 运行时（下一笔翻页） | [独立翻页](../../../display/scanout/flip/README.md) |
| `HpdForceMask` | `REG_DWORD` | 0 | 每次 0xE03 查询 | 运行时 | [热插拔](../../../display/monitors/hotplug/README.md) |
| `Port0Hotplug` | `REG_DWORD` | 1 | 热插拔线程起来时 | 重启 GPU 设备 | [热插拔](../../../display/monitors/hotplug/README.md) |
| `HdmiTestMask` | `REG_DWORD` | 0 | 热插拔线程每 1 s | 运行时 | [热插拔](../../../display/monitors/hotplug/README.md) |
| `EdidTestPort1` | `REG_BINARY` | 没写（不生效） | 第二个口每次读到 EDID 之后 | 运行时（下一次读到 EDID 时） | [EDID](../../../display/monitors/edid/README.md) |
| `DispTestCommitFail` | `REG_DWORD` | 0（不注入失败） | `CommitVidPn` 每次提交与第一个口每次上电 | 运行时 | [模式设置](../../../display/topology/mode-set/reference.md#注册表开关)（bit0～bit3 供 Commit 失败注入，bit4 `0x10` / bit5 `0x20` 供第一个口上电失败注入） |
| `Mpo` | `REG_DWORD` | 1（0 关叠加平面并让 `DeskCluster` 的缺省回到 0，2 是探查档） | 显示上下文建立 | 重启 GPU 设备 | [多平面能力](../../../display/mpo/caps-check/README.md) |
| `PostComp` | `REG_DWORD` | 0（1 = 显示能力扩展结构报 `VirtualModeSupport`，并安装 `DxgkDdiGetPostCompositionCaps`，报放大 4.0、缩小 1.0。0 = 两项都不做。按原值读，只有 1 生效，2 等其它值与 0 相同。有视频输出子设备的 `ChildUid` 高 8 位不为 0 时按 0 处理，启动日志写出原因。核对照旧仅放行恒等的合成后参数。改后要重启 GPU 设备） | 驱动加载（与 `GpuDisplay` 同处，仅在显示 DDI 挂着时读） | 重载驱动 | [合成后缩放](../../../display/mpo/post-composition/README.md) |
| `DeskCluster` | `REG_DWORD` | 没写时跟着 `Mpo`：`Mpo` 为 1 时 3，其余 0 | 显示上下文建立 | 重启 GPU 设备 | [图层池](../../../display/mpo/layer-pool/README.md) |
| `HwSch` | `REG_DWORD` | 1（缺省报告支持：挂硬件调度 DDI、`StartDevice` 询问系统，系统允许时声明；是否启用由系统设置与系统的缺省策略定。写 0 关闭，2 是一次性，3 只询问） | 驱动加载 | 重载驱动 | [接口版本与特性握手](../../hw-scheduling/version-feature/README.md) |
| `HwFlipQueue` | `REG_DWORD` | 0（关闭；1 = 挂五个翻转队列 DDI：2.9 的 `SetFlipQueueLogBuffer`、`UpdateFlipQueueLog`、`CancelQueuedFlips`、`SetInterruptTargetPresentId` 与 3.0 的 `CancelFlips`；队列的声明另要求硬件调度生效） | 驱动加载 | 重载驱动 | [硬件翻转队列](../../../display/scanout/hw-flip-queue/README.md) |
| `Vrr` | `REG_DWORD` | 1（缺省报告 `VariableRefresh` 能力并按 DP 链路配置；写 0 关闭；其它值按 0 并写 W） | 驱动加载 | 重载驱动 | [可变刷新率](../../../display/scanout/vrr/README.md) |
| `PeriodicFrame` | `REG_DWORD` | 1（缺省挂两个周期帧通知 DDI；写 0 关闭；其它值按 0 并写 W） | 驱动加载 | 重载驱动 | [周期帧通知](../../../display/scanout/periodic-frame/README.md) |
| `NewDdiStubs` | `REG_DWORD` | 0 | 驱动加载 | 重载驱动 | [接口版本升级与特性接口](../../lifecycle/ddi-upgrade/README.md) |
| `DisplayEngineReset` | `REG_DWORD` | 1（显示 DDI 已挂时挂 `DxgkDdiResetDisplayEngine` 的实体；写 0 时退回 `NewDdiStubs` 控制的记录桩，返回不支持） | 驱动加载（与 `NewDdiStubs` 同处） | 重载驱动 | [显示引擎复位](../../../display/topology/display-reset/README.md) |
| `FeatureProbe` | `REG_DWORD` | 0 | 驱动加载 | 重载驱动 | [接口版本升级与特性接口](../../lifecycle/ddi-upgrade/README.md) |
| `VideoEnable` | `REG_DWORD` | 没有这个值时上电（缺省开）；0 = 不上电 | 启动设备成功之后与每次回到 D0（取值 2 会被写回 0） | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoAv1` | `REG_DWORD` | 没有这个值时为 AV1 上电（缺省开）；0 = 不上电 | 同上（取值 2 会被写回 0） | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoEnc` | `REG_DWORD` | 没有这个值时为编码核 0 上电（缺省开）；0 = 不上电 | 同上（取值 2 会被写回 0） | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoDec1` | `REG_DWORD` | 1（首次使用时为第二个解码核 vdec1 上电；没有这个值时同样上电，写 0 不上电） | 同上（取值 2 会被写回 0）。设 1 时 vdec1 在 vdec0 与 AV1 的链之后上电，下电在 vdec0 之前；资源表没有 vdec1 的两路中断（旧表）时驱动写一行原因并不上电 | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoEnc1` | `REG_DWORD` | 1（首次使用时为编码核 1 上电；没有这个值时同样上电，写 0 不上电） | 同上（取值 2 会被写回 0）。设 1 时核 1 在编码核 0 的链完成之后上电，下电在核 0 之前；核 0 没有上电、核 1 的两块窗口没有映射或它已失效时驱动写一行原因并不上电 | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoLegacy` | `REG_DWORD` | 1（首次使用时为旧格式解码单元 VDPU121 上电；没有这个值时同样上电，写 0 不上电） | 同上（取值 2 会被写回 0）。设 1 时 VDPU121 经公共段与低速段上电，位置在 vdec0、AV1 与 vdec1 的链之后，下电在 vdec1 与 vdec0 之前；VDPU121 的窗口没有映射或它已失效时驱动写一行原因并不上电 | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoJpeg` | `REG_DWORD` | 1（首次使用时为 JPEG 解码单元 rkjpegd 上电；没有这个值时同样上电，写 0 不上电） | 同上（取值 2 会被写回 0）。设 1 时 rkjpegd 经公共段上电，位置在 vdec0、AV1、vdec1、VDPU121 与编码的链之后，下电在最前（VDPU121、vdec1 与 vdec0 之前）；rkjpegd 的窗口没有映射、它已失效或资源表没有它的两路中断时驱动写一行原因并不上电 | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoJpege` | `REG_DWORD` | 1（首次使用时为 VEPU121 的 JPEG 编码四核上电；没有这个值时同样上电，写 0 不上电） | 同上（取值 2 会被写回 0）。设 1 时按 `VideoJpegeCores` 选中的核、核 0～3 依次经公共段与低速段上电，位置在 rkjpegd 的链之后，下电在 rkjpegd 与其余单元之前；资源表没有八路 jpege 中断、窗口没有映射或某个核已失效时驱动按核写一行原因并不上电（四核共用一个开关） | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoJpegeCores` | `REG_DWORD` | `0xF`（四个核都选） | 每次按需探测（`gpudiag video probe <mode> [count] 7`）与每次上电链读一次。低 4 位是核 0～3 的掩码：有 bit4 及以上取低 4 位并写一行 `W`；低 4 位为 0 时不选任何核、写一行 `W`（探测返回 `STATUS_INVALID_PARAMETER`，上电链不上电）；值不存在按 `0xF` 且不写日志，值不是 `REG_DWORD` 按 `0xF` 并写一行 `W`。同一原因只写第一次，取值变化时重写一行 | 运行时（下一次探测或上电链） | [诊断的参考](../../../video/platform/diagnostics/reference.md) |
| `VideoRgaCores` | `REG_DWORD` | `0x3`（两个核都选） | 每次按需探测（`gpudiag video probe <mode> [count] 8`）与每次上电链读一次。低两位是核 0、1 的掩码：只取低两位（bit2 及以上忽略，不写日志）；低两位为 0 时按 `0x3` 并写一行 `W`（两个核都选）；值不存在按 `0x3` 且不写日志，值不是 `REG_DWORD` 按 `0x3` 并写一行 `W`。同一原因只写第一次，取值变化时重写一行 | 运行时（下一次探测或上电链） | [诊断的参考](../../../video/platform/diagnostics/reference.md) |
| `VideoRga` | `REG_DWORD` | 1（首次使用时为 RGA3 的两核上电；没有这个值时同样上电，写 0 不上电） | 同上（取值 2 会被写回 0）。设 1 时按 `VideoRgaCores` 选中的核、核 0 与核 1 依次上电：核 0 经公共段，核 1 是顶层域；位置在所有其他视频单元的链之后，下电在下电链的最前（核 1、核 0）。资源表的视频中断不足 26 路、本核窗口没有映射或本核已失效时写一行原因并不上电；硬件调度是否生效不影响上电（两核共用这一个开关） | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoIep` | `REG_DWORD` | 1（首次使用时为 IEP2 上电；没有这个值时同样上电，写 0 不上电） | 同上（取值 2 会被写回 0）。设 1 时 IEP2 经公共段与低速段上电，位置在其余各视频单元的链之后（最后一个），下电在下电链的最前（RGA3 两核之前）。资源表的视频中断不足 27 路、IEP2 的窗口没有映射或它已失效时驱动写一行原因并不上电；硬件调度是否生效不影响上电 | 下一次 D0 | [电源域与时钟](../../../video/platform/power-clock/README.md) |
| `VideoLegacyClrCache` | `REG_DWORD` | 1（VDPU121 的每个作业写清缓存 `0xC10` ← 1 一笔） | 启动设备成功之后与每次回到 D0（`VideoLegacy` 为 1 时）。0 = 作业不写清缓存（笔数 113 而不是 114）；1 或值不存在 = 写（笔数 114）；其它值按 1 处理并写一行 `W`（同一取值只写第一次）。只在 `VideoLegacy` 的链读一次，作业期间不变 | 下一次 D0（该单元的上电链读一次） | [作业执行与完成](../../../video/engine/jobs/design.md)的"VDPU121 的两份作业描述" |
| `VideoJpegeClrCache` | `REG_DWORD` | 1（VEPU121 的每个作业写清缓存 `0xC10` ← 1 一笔） | 启动设备成功之后与每次回到 D0（`VideoJpege` 为 1 时）。0 = 作业不写清缓存（笔数 187 而不是 188，184 条用户条目）；1 或值不存在 = 写（188）；其它值按 1 处理并写一行 `W`（同一取值只写第一次）。每个被 `VideoJpegeCores` 选中的核在自己上电链的开头读一次、存进本核的单元状态，作业期间不变 | 下一次 D0（该单元的上电链读一次） | [作业执行与完成](../../../video/engine/jobs/design.md)的"VEPU121 的两份作业描述" |
| `VideoSramRcb` | `REG_DWORD` | 0（不映射 SRAM 行缓冲的两个窗口） | 启动设备成功之后与每次回到 D0（取值 2 会被写回 0）。设 1 时此后建立的每进程影子把两个解码核的 SRAM 窗口映射进最上面 2 MiB；回到 D0 读到 0 时此后建立的影子不映射，已映射的留在影子里 | 下一次 D0 | [SRAM 行缓冲](../../../video/iommu/sram-rcb/README.md) |
| `VideoRtpm` | `REG_DWORD` | 2（驱动自管：空闲 100 ms 由驱动下电、首次使用或作业到达按需上电，0xE08 回填 mode 2、`gpudiag state` 打印逐组件行） | 启动设备（`RkgVidNodesSet` 读一次，回到 D0 不重读；改后要重启 GPU 设备）。0 = 不报组件且 0xE08 回填 mode 0（仍走按需上下电）；1 = 报 WDDM 电源组件（本板无 PEP，系统不下发 F1，不作缺省）；2 = 驱动自管（缺省）。其它取值或值不是 `REG_DWORD` 按缺省 2 处理并写一行 `W`，值不存在按缺省 2、不写日志 | 重启 GPU 设备 | [运行时电源](../../../video/platform/runtime-power/README.md) |
| `DisplayRtpm` | `REG_DWORD` | 0（不报告显示控制器组件；暂不翻转缺省：仅有单口实测记录，且缺省 `VideoRtpm = 2` 驱动自管下合表保留视频按需表、不挂显示组件） | 启动设备（`RkgVidNodesSet` 读一次，回到 D0 不重读；改后要重启 GPU 设备）。只有 1 生效（当前需同设 `VideoRtpm = 1`）；其它取值按 0 处理并写一行 `W`，值不存在按 0 | 重启 GPU 设备 | [显示控制器电源组件](../../../display/topology/display-power/README.md) |

- 缺省值一栏是“值不存在或类型不对时用的值”。驱动包 INF 把下列开关的值写进参数键，与代码里的缺省相同，带“不覆盖已有值”的位，升级时保留开发板上的设置：普通变体的 `driver/rk3588gpu.inf` 与计算变体的 `driver/rk3588gpu-mcdm.inf` 都写 `LiveLog`、`GpuDisplay`、`PostComp`、`HwSch`、`HwFlipQueue`、`Vrr`、`PeriodicFrame`、`GpuPv`、`GpuRtpm`、`VideoRtpm`、`DisplayRtpm`；十个视频单元开关 `VideoEnable`、`VideoAv1`、`VideoEnc`、`VideoDec1`、`VideoEnc1`、`VideoLegacy`、`VideoJpeg`、`VideoJpege`、`VideoRga`、`VideoIep`（都写 1）只有普通变体的 INF 写，计算变体不报视频节点。`FirmwarePath` 的旧缺省值由两个 INF 用 `DelReg` 删掉，没有覆盖时驱动按服务键 `ImagePath` 所在目录找固件。
- 显示上下文的开关只在 `GpuDisplay` 为 1 时读；`Vop2Irq` 在 `GpuReadStartParams` 里无条件读。`GpuDisplay` 本身由启动项标记或注册表决定，启动项优先。

## 不由驱动读取的值

| 名字 | 位置 | 谁读 |
|---|---|---|
| `DisableAutoAcpiPostDeivce` | `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` | 系统显示内核；装机脚本写 1。拼写照系统组件的二进制 |
| `HardwareInformation.AdapterString`、`ChipType`、`DacType`、`BiosString`、`qwMemorySize` | 适配器软件键 `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<编号>`，由 INF 的 `[Gpu_Device.NT]` 引用的 `[Gpu_HardwareInformation_AddReg]` 写（`driver/rk3588gpu.inf`、`driver/rk3588gpu-mcdm.inf`）；同一个键内容的镜像在 `Control\Video\{GUID}\<编号>` | 系统显示内核：`D3DKMTQueryAdapterInfo` 的 `ADAPTERREGISTRYINFO`（适配器名、芯片名）与 dxdiag 的名字、芯片、DAC、BIOS 行 |

这个值的作用见[构建变体](../../lifecycle/build-variants/README.md)。

`HardwareInformation.*` 是 WDDM 显示 INF 的惯例写法：四个字符串是 `REG_MULTI_SZ`（`0x00010000`）一个元素，`qwMemorySize` 是 `REG_QWORD`（`0x000B0001`：INF 写其它注册表类型时类型号放高 16 位、第 0 位置 1；写 `0x0000000b` 会被当成带追加位的标志，`infverif` 报 1265）的字节数。写在**适配器软件键**上：`DDInstall` 节（`[Gpu_Device.NT]`）引用的 AddReg 节的 `HKR` 落在 `Class\{4d36e968-…}\000N`，`.HW` 节引用的才落在设备硬件键。上一轮写在 `[Gpu_Device.NT.HW]`（硬件键 `Enum\ACPI\RKCP3005\<实例>\Device Parameters`）上，五个值都在而这一项仍回 `0xC0000033`，所以硬件键不是 dxgkrnl 读的地方，那一节已删。

落点由电脑上的只读实测定：Intel UHD Graphics 770 与 NVIDIA GeForce RTX 4070 SUPER 两块适配器的五个值都在各自的软件键 `Class\{4d36e968-…}\0000/\0001` 上，`Control\Video\{GUID}\0000` 与它逐行相同（各 66 个值与子键，含 `CopyToVmWhenNewer`、`VolatileSettings`），而 `Enum\PCI\<设备>\<实例>` 下一递归查一个都没有；两块适配器这一项都回 0。两家的真 INF（`iigd_dch.inf`、`nv_dispig.inf`）都没有 `HardwareInformation`，是各自的 GPU 内核驱动在启动时写自己的软件键——由本包的 INF 在安装时写同一个键，效果相同且不需要驱动代码。取值与来源写在 INF 的节注释里：名字取本驱动一直用的适配器名，芯片名取板上报的 `Mali-G610 MC4`，`qwMemorySize` 取驱动唯一那一段光圈段的 1 GiB（`RKG_DISP_APERTURE_SEG_SIZE_READY`，`test/kshim/test_inf_hardwareinfo.c` 把它与 INF 的字节逐字节核对）。一个都不写时 `ADAPTERREGISTRYINFO` 回 `0xC0000033`（`STATUS_OBJECT_NAME_INVALID`，注册表里查不到这个值名），来宾里因此拿不到适配器名与芯片名（读数见[WSL 探针的参考](../../../virtualization/linux-guest/wsl-probe/reference.md)）。

## 驱动写入的值

驱动写回的值全部落在持久状态键，参数键不改（按系统规定只读）。参数键仍是 2 时读取先取持久状态键；写回之后读到的是新值；参数键改成别的值之后，这个写回的值在下一次读取时被删掉。

`SavedLog` 是其中之一。写点在设备启动失败的出口、硬件拆除、关机、进入 D3 与移除设备。内容与读取方式见[内核日志](../kernel-log/README.md)。

由驱动写回的还有十个视频开关（`VideoEnable`、`VideoAv1`、`VideoEnc`、`VideoDec1`、`VideoEnc1`、`VideoLegacy`、`VideoJpeg`、`VideoJpege`、`VideoRga`、`VideoIep`）与 `VideoSramRcb` 的取值 2：一次性的 1，读到之后先把值写回持久状态键的 0 并 `ZwFlushKey`，两步都成功才按 1 处理（单元开关为那个单元上电，`VideoSramRcb` 为映射 SRAM 行缓冲的窗口）；任一步失败时本次按 0 处理，并在日志里写出是哪一步与 `NTSTATUS`。`HwSch` 的取值 2 与探查档 `Mpo` 超时恢复后的 0 同样写在这里。语义见[电源域与时钟](../../../video/platform/power-clock/README.md)、[SRAM 行缓冲](../../../video/iommu/sram-rcb/README.md)、[接口版本与特性握手](../../hw-scheduling/version-feature/README.md)与[多平面能力](../../../display/mpo/caps-check/README.md)。

`StartFailAtBoot` 记的是本次开机第一次 `StartDevice` 处理掉的那次开机（`KUSER_SHARED_DATA` 的 `BootId`）。每次开机的第一次 `StartDevice` 都写它，不管参数键里有没有 `StartFailAt`。它的值等于当前开机时，参数键里的 `StartFailAt` 照常注入；不等于（下一次开机）时，第一次 `StartDevice` 把参数键里的值（如果有）按 0 处理、不删值，并把这次开机写进去。这样上一次开机留下的注入值不会让这台机器每次开机都启动失败，同一次开机内新写的值仍会被读到。`HandbackFailAtBoot` 用同一套依据管 `HandbackFailAt`：两者各一个键、互不影响，各自记各自处理过的开机。`HandbackFailAt` 的作用点是停机交回的写回一步，第一个口在停设备时不出帧（VP2 待机、PHY0 没有像素时钟、关输出）时那一步不执行，注入也不生效：驱动另写一行 `W disp: port 0 release: fault injection HandbackFailAt … not used: port 0 is not scanning`，行为与没有注入时完全相同。切片的做法因此是先把第一个口点亮再重启设备。

`TdrSoftResetFailBoot` 用同一套写法：读 `Parameters\TdrSoftResetFail` 的那一次（`StartDevice` 的 `GpuReadTdrSoftResetFailSwitch`）在每次开机的第一次 `StartDevice` 写它，读到不为 0 的值时按 0 处理并写一行 `W … left over from the previous boot: no injection on this boot's first start`。依据：这个开关由脚本写进参数键，参数键只读，开机时读到的值只能是上一次开机留下的；注入让开发板蓝屏时值就留在注册表里，于是一次失败变成每次开机约一分钟又蓝屏一次。切片的路是「写开关 → 重启 GPU 设备 → 加载」，那时本次开机已经启动过设备，照常注入。

## 日志行

| 行 | 含义 |
|---|---|
| `start device: service Parameters key not readable (0x…): defaults` | 键打不开，全部取缺省 |
| `start device: Parameters\FirmwarePath unusable (0x…): default path` | 覆盖路径读不出来，用缺省路径 |
| `start device: firmware path …; fw prio reorder …, priority processes … bytes; time slice … ms; stall kick … ms` | 启动参数回显 |
| `start device: Parameters\GpuClockMHz is not a REG_DWORD: using … MHz` | 频率开关类型不对 |
| `start device: GpuClockMHz … not supported (198, 297, 396, 594, 750): using … MHz` | 频率不在表内 |
| `start device: gpu dvfs … (GpuDvfs; 1 = pick a tier from the load …, 0 = stay at … MHz)` | 调频开关回显 |
| `start device: GpuThermalTripC … outside 50..85: using … C` | 降频温度不在范围内，已夹到边界 |
| `start device: Parameters\GpuThermalTripC is not a REG_DWORD: using … C` | 降频温度的类型不对，取缺省 85 °C |
| `start device: thermal trip … C (GpuThermalTripC; …)` | 降频温度回显（本次启动读到的值） |
| `thermal: GpuThermalTripC … -> … C (Parameters\GpuThermalTripC raw 0x…)` | 选档线程重读到新的降频温度（表外时注明已夹取、类型不对时取缺省） |
| `thermal: GpuDvfs … -> … (pick the clock from the load\|stay at one tier); the governor reads the thermal switches again every 1 s` | 选档线程重读到新的固定档开关 |
| `thermal: TSADC … check failed (AUTO_CON … bit0 = …, AUTO_SRC_CON … bit5 = …): …` | 启动核对不通过，本次加载不读温度、不降频 |
| `thermal: GPU … C, trip … C: thermal cap … -> … MHz (step down\|step up)` | 温度上限档降了一档或升了一档 |
| `thermal: TSADC DATA(5) code … outside 215..395: invalid reading, …` | 码值越界，本周期不调档（第一次） |
| `dvfs: PsCreateSystemThread failed 0x…: staying at … MHz, no load summary` | 选档线程建不起来，行为等于固定档 |
| `start device: StartFailAt 0x… is not a valid injection point (1..10, optional 0x100): ignored` | 注入点不合法，按关处理 |
| `start device: HandbackFailAt 0x… is not a valid injection point (1..2): ignored` | 停机交回的注入点不合法（只有 1、2），按关处理 |
| `disp: GpuDisplay … from Parameters\GpuDisplay (persistent switch; …)` | 显示开关的来源 |
| `disp: SystemStartOptions not readable (0x…): the RKGPUDISPLAY boot option was not checked` | 启动项读不到 |

- 其余开关的日志行（显示开关的取值与来源、读取失败、轮转）写在各自的模块里。
- `video: switch …` 一组（`VideoEnable` 的取值、取值 2 的写回与刷新、读不出来与取值不在 0～2）写在[诊断的参考](../../../video/platform/diagnostics/reference.md)的日志行表。
