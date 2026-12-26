---
id: TST-BRD-KMT
title: 内核测试工具
paths:
  - tools/kmtprobe.c
  - tools/kmtsmoke.c
  - tools/kmtprobe_abi.h
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_disp.h
  - mesa/tests/common/probe_result.h
  - tools/build-kmtprobe.ps1
  - tools/build-kmtsmoke.ps1
---
# 内核测试工具

两个用户态程序，经 `gdi32` 的 `D3DKMT*` 接口测 GPU 内核驱动：`kmtprobe` 测接口与显存，`kmtsmoke` 测完整提交链。

## 职责

- `kmtprobe`：枚举与打开适配器、Escape 回环、中断计数、分配与映射、走表、tiler 堆、VM 状态、光圈段的往返、显存让出与收回、历史缓冲的分配与读写；`wddm27caps` 读系统一侧的 2.7 硬件调度位，`wddmcaps` 读 2.7～3.1 四代能力结构，`features` 查询 13 个驱动类特性的打开状态，`shapetest` 核形态判据，`balancetest` 核分配对象判据，`segpower` 读回每个段的保留标志，`escmatrix` 逐码发只读请求记录结果（见下文），`link` 按 272 与 392 两种出参长度读 0xE04 并核块头与三个诊断段（见下文），`protsess` 试建受保护会话、预期被 dxgkrnl 拒绝（判读与验证记录见[受保护会话的探针](../../../display/protected/protected-session/testing.md)），`hwcnt` 取 Mali 硬件性能计数器样本，`bstor` 读写共享后备存储的 16 字节（见下文），`cpuevent` 验证内核态 CPU 事件（建带 `SignalByKmd` 的同步对象、报用途、`0x817` 置位一次，判据见[内核态 CPU 事件 › testing.md](../../../kmd/uapi/cpu-event/testing.md)），`miracast` 读系统给每个适配器的 Miracast 驱动类型与配套驱动名（见下文），`histbuf` 建历史缓冲分配并核对被拒的组合（见下文），`pfn` 测周期帧通知的间隔与相对垂直同步的提前量（见下文），`scanline` 连续取扫描行、判范围、消隐与单调（见下文）。
- `kmtsmoke`：建上下文与队列，提交命令，执行故障注入、杀进程、挂死、旁观者、致命错误遇到挂起这几类轮次。
- 两者都打 `T4A-<nn>`、`T4B-M<nn>` 这类验收行。退出码 0 = 没有 FAIL（旁观者轮另按旁观者是否丢设备给码，见下文）；`kmtsmoke -hwqueue` 在系统未打开硬件调度时按跳过退出 2。
- `kmtprobe` 每个子命令的末行都是统一的计数行 `RESULT pass=<n> fail=<n> skip=<n> exit=<code>`，写法与判定规则见 `mesa/tests/common/probe_result.h`。`exit=` 等于进程的退出码。`escmatrix` 在其后加 ` codes=<n>`，`-Procs` 的子进程加 ` proc=<i>`（父进程的那一行最后打）。
  - 子命令没有走到判据就结束时（没识别到本项目的适配器、`-DryRun` 与只打计划、所需的驱动能力位没有打开、目标没有活动路径），整次运行算跳过：末行是 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0，此前的枚举与打开一类 `PASS` 行不计入 `pass`。
  - 只记录读数、不判 PASS 的子命令（`escmatrix`、不带 `-Want` 的 `miracast`）正常结束时 `pass` 为 0、`skip` 为 1。
  - 用法错退出 2，不打 `RESULT` 行。
- `kmtsmoke` 的末行是 `RESULT PASS|FAIL|INFO mode=<模式> …`；电源循环与空闲间隔两种模式写 `RESULT pass=<p> fail=<f> exit=<e>`，见各节。

## 边界

- 不改驱动状态：`gpudiag.ps1` 管上电、复位与故障注入，本目录的两个程序不做。
- 不判日志：驱动日志的判据在[内核日志](../../../kmd/diagnostics/kernel-log/README.md)。
- 回归脚本按末行 `RESULT` 判，不看细节行。细节行由人判读。`kmtprobe` 的计数行由回归折成三种结论：`fail` 或 `exit` 不为 0 是 FAIL；否则 `pass` 不少于 1 是 PASS，`pass` 为 0 是 INFO（规则见[回归的判据 › 接口级别与特性读数（T4b-W）](../regression/testing.md#接口级别与特性读数（T4b-W）)）。上板判据 `Kind = 'probe-result'` 按同一口径判，`pass` 为 0 只在写了 `AllowZeroPass` 时通过。

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools/kmtprobe.c` | `kmtprobe`：子命令与验收行 |
| `tools/kmtsmoke.c` | `kmtsmoke`：提交链与 `SMOKE-<nn>` 行 |
| `tools/kmtprobe_abi.h` | 与驱动共用的接口头（`driver/rk3588gpu_wddm.h`） |
| `mesa/tests/common/probe_result.h` | 探针末行 `RESULT` 计数行的格式串与契约，`kmtprobe` 用它写末行 |
| `tools/build-kmtprobe.ps1`、`tools/build-kmtsmoke.ps1` | 电脑上编 arm64 与 x64 两版 |

## enum 与 open 的显示预期

`enum`（`T4b-2a`）与 `open`（`T4b-2b`）判适配器形态：`render=1`、`display` 按本次开机有没有显示来定，`soft=0`、驱动版本不低于 2700。源数不进判据，只打 INFO。

驱动版本由 `D3DKMTQueryAdapterInfo` 的 `KMTQAITYPE_DRIVERVERSION` 读回，值是枚举 `KMT_DRIVERVERSION_WDDM_2_7` = 十进制 2700（不是 `0x2700`）。判据取下限不取等值：驱动再升版本时这里不用改，上报 2600 判 FAIL。

| 路径 | 谁出显示 | 预期 |
|---|---|---|
| 旧路径 | HDMI 显示驱动 | `display=0`；源数只打 INFO |
| 新路径 | GPU 内核驱动 | `display=1`；源数只打 INFO |

- 判据来源按驱动同序：本次开机的 `SystemStartOptions` 按词含 `RKGPUDISPLAY`，否则读 `Parameters\GpuDisplay`（`driver/dispout_core.c` 的显示路径判定）。
- 词匹配：空白分词、词首去掉一个 `/`、不分大小写；标记是别的词的一部分不算（`driver/dispout_calc.c` 的词匹配函数）。
- `enum` 输出一行 `T4A-03 INFO gpu_display=<0|1> from=<boot_option|registry|forced|none> expect=render=1 display=…`，判错时 `open` 打 `adaptertype_mismatch`、`enum` 打 `ours_mismatch`。
- `-GpuDisplay 0|1` 强制预期，不看本机现状。电脑上测两条路径的预期用它。
- 本驱动识别先排除已成功查询类型且 `indirect=1` 的适配器，记 `ours=0 ours_display=0 how=excluded-indirect`。然后才检查私有应答 magic 与 `RK3588` / `Mali` 描述。开发板实测：虚拟适配器为 `type=0x342`、版本 3200，且命中了 `qai-magic`；只排除描述匹配不够（`tools/kmtprobe.c` 的 `IdentifyAdapter`、`QueryAdapterDetails`）。
- 类型查询失败时，不采用无效位域作排除依据，仍按原 magic / 描述规则识别；类型查询错误另行报告。真正 GPU 的识别与形态要求不变。display-only 的同族适配器（已退役的旧显示驱动）不判形态，另打 `adapter=<n> ours_display=1` 一行（`IdentifyAdapter`、`PrintAdapter`、`CmdEnum`）。
- 源数为什么不判：系统报的源数（`sources=`）在所有适配器上都是 0，两条路径都一样。旧路径上正在出画面的 HDMI 显示驱动适配器也是 `sources=0`；新路径上本项目的适配器 `display=1`、`sources=0`（开发板实测：旧路径与新路径的适配器都报 `sources=0`）。因此"源数 ≥ 1"这条预期本身写错了。形态判据在 `ShapeBad`，`enum`、`open` 与 `shapetest` 共用。

## alloc 的分配对象判据

普通 `alloc`（含 `-Evict`）比较两次 `0xE01` 快照的本进程增量。`step=objects` 要求 `proc_created == proc_destroyed` 且 `proc_opened == proc_closed`。这两对不等时判 FAIL，与适配器是否平衡无关（`tools/kmtprobe.c` 的 `CmdAlloc`）。

建和毁记在建这个分配的进程上：销毁时按建分配时记下的归属进程算，不按销毁调用时的当前进程。开和关记在打开、关闭的进程上。归属进程在销毁前已经退出时，销毁不计，`proc_destroyed` 会小于 `proc_created`；这是预期，不是漏记。依据见 [诊断类 Escape › 0xE01](../../../kmd/diagnostics/diag-escapes/reference.md#0xE01%20DIAG_COUNTERS)。

| 行 | 含义 | 是否影响结果 |
|---|---|---|
| `step=objects` | 调用进程的建、毁、打开、关闭四项增量（建 / 毁按分配归属的进程） | 两对不平衡时 FAIL |
| `step=adapter_objects` | 适配器的建、毁、释放、打开、关闭、拒绝与坏句柄增量 | 只记 INFO |
| `step=other_process_alloc` | 适配器与本进程的四项建毁开关增量不同，说明其它进程同期有活动 | 只记 INFO |
| `step=process_alloc_delta_all` | 每次快照间的本进程四项增量 | 只记 INFO |
| `step=ddi_calls` | 适配器的四个分配 DDI 调用次数 | 普通 `alloc` 只记 INFO |

`-Procs` 不能用父进程的本进程计数代表各子进程。它仍判适配器的 `created == destroyed == freed` 与 `opened == closed`，并保留 DDI 调用、进程、叶表和内核对象判据。

`counters` 的 `alloc_counts` 是适配器累计值，`process_alloc_counts` 是 `hKmdProcessHandle` 那个进程的累计值。建和毁记在建这个分配的进程上（销毁时按建分配时记下的归属进程算）；共享分配的打开和关闭记在实际发起调用的进程上，不记到创建者。归属进程先退出时销毁不计，`destroyed` 会小于 `created`。接口字段见 [诊断类 Escape › 0xE01](../../../kmd/diagnostics/diag-escapes/reference.md#0xE01%20DIAG_COUNTERS)。

电脑上运行 `balancetest`，不需要适配器。它用 `ObjDelta` 和正式判据回放开发板上的 `25/23` 与反向 `9/25`，再检查本进程不平衡、`-Procs` 子进程不平衡和 DDI 反例（`CmdBalanceTest`）。

```
out\kmtprobe\kmtprobe-x64.exe balancetest
```

每条 `BALANCE-<nn> PASS` 表示实际结果符合该样例的预期；样例本身的 `objects=FAIL` 是负例。末行 `fail=0`、`exit=0` 才表示全部样例通过。

板上连续运行三次：

```
kmtprobe-arm64.exe alloc -Evict
```

三次的末行都应是 `fail=0`、`exit=0`，且 `pass` 不少于 1。其它进程的增量只出现在上述 INFO 行，不应再使 `step=objects` 或 `step=ddi_calls` 判 FAIL。

## histbuf（历史缓冲的分配与读写）

`kmtprobe histbuf` 要在管理员会话里运行。它先打开系统的历史缓冲开关：开一个只缓冲在内存里的私有 ETW 会话（`kmtprobe-histbuf-<进程号>`），打开 `Microsoft-Windows-DxgKrnl` 的关键字 `0x4001`，再对本设备发 `D3DKMTEscape(D3DKMT_ESCAPE_HISTORY_BUFFER_STATUS)`，期望 `Enabled` = 1（`histbuf: etw`、`histbuf: status` 两步；开会话之前的回答写在 `histbuf: status_before` 一行，只记录）。设备没有这个开关时系统在驱动建成之后回滚历史缓冲分配、返回 `0xC0000001`，规则见[性能数据的平台规则](../../../kmd/diagnostics/perf-data/platform.md)。会话在命令结束时关掉。之后建一个 4 KiB、私有数据带 `RKG_ALLOC_PRIV_F_HISTORY_BUFFER` 的分配，`D3DKMTLock2` 写 16 字节头与 3 个时间戳后读回（解锁、重锁再比对），再核对同一标志加 `F_SCANOUT` 与按 `CreateResource|CreateShared|NtSecuritySharing` 建成共享资源时都被内核拒。每步一行 `histbuf: <step> ok|FAIL - …`，建分配失败时另有一行 `histbuf: create args` 写出字节数、私有标志、建分配的 `Flags`、开关的回答与回码；末行 `RESULT pass=<n> fail=<f> skip=0 exit=<退出码>`，全部通过时是 `RESULT pass=12 fail=0 skip=0 exit=0`；`rkgpu_version.caps` 没有 `RKGPU_CAP_HISTORY_BUFFER` 时打印 `SKIP: history buffer not supported by this driver (caps 0x…)`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。不画画面。

分配与头的规则见[历史缓冲的布局与分配](../../../kmd/diagnostics/perf-data/reference.md)；两条拒绝在驱动日志里各有一行 `W`，写出私有标志与原因。

## offer（显存让出与收回）

`offer` 绕开 D3D 运行时，直接调 `D3DKMTOfferAllocations` / `D3DKMTReclaimAllocations2`，看 VidMm 怎样处理段 1 的分配。系统一侧的规则见 [dxgkrnl 的"让出与收回"](../../../external/dxgkrnl/paging-segments.md#让出与收回)。

```
kmtprobe-arm64.exe offer [-OfferPressure <MiB>]
```

- 段 1 建 3 个 32 MiB 分配并写坐标图样：0 号保持 `Lock2` 映射就让出（反例；预期 `0xC000000D`，实际码是本命令要看的结果），1 号解锁后按 `Flags=0` 让出，2 号解锁后按 `OfferImmediately` 让出。
- `-OfferPressure` 缺省 384 MiB、上限 512，每块 32 MiB。段 1 的额度是 256 MiB，3×32 MiB 加这份压力会超过它。某一块无法创建或驻留不了就停在已有块数（INFO，不是判据）。
- 一次 `D3DKMTReclaimAllocations2` 收回全部让出成功的分配，取 `pResults` 与分页 fence；等 fence 后逐个读回。`DISCARDED` / `NOT_COMMITTED` 的不比旧内容，先重写图样再读。
- 前后各取一次 `0xE01` 计数（`alloc.*`、`paging.records/executed`、`op[5]`、`op[6]`）。
- VidMm 的故障注入开关要改注册表，不改，只打 `fault_injection=not tried (registry)`。
- 没识别到本项目的适配器，或 `-Adapter` 指到别的适配器：输出一行原因，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。

行编号 `T4B-O<nn>`：

| 行 | 内容 |
|---|---|
| `T4B-O00` | 计划（分配数、压力、故障注入）、适配器、收尾与销毁 |
| `T4B-O01` | 建分页队列、`CreateAllocation2`、`MakeResident` + fence、`Lock2` 写图样 |
| `T4B-O02` | 三次让出：0 号带映射、1 号 `Flags=0`、2 号 `OfferImmediately`；`nt=` 与 `offered=` 都是记录 |
| `T4B-O03` | 一次收回（`nt=`、`n=`、分页 `fence=`）、等 fence、每个分配的 `pResults` 与读回 |
| `T4B-O04` | `0xE01` 前后快照与差值 |
| `T4B-O05` | 压力计划、逐块建分配与驻留、停在几块、等压力 fence |

```
T4B-O00 INFO adapter=none note=no RK3588/Mali render adapter (display-only / software ones are skipped); pass -Adapter <luid> to target any adapter
T4B-O00 INFO step=offer skip=no_adapter note=no RK3588/Mali render adapter: nothing was offered (no FAIL, exit 0)
RESULT pass=0 fail=0 skip=1 exit=0
```

电脑上的无适配器输出就是上面三行，退出码 0。板上会多出 O01～O05 各行。

退出码：

| 码 | 含义 |
|---|---|
| 0 | 没有 FAIL（含末行 `pass=0` 的跳过：没识别到本项目的适配器、外来适配器；也含没有让出成功） |
| 1 | 基础设施 FAIL：建分配、`MakeResident`、`Lock2`、等分页 fence、销毁失败 |
| 2 | 参数 / 用法错（含 `-OfferPressure` 越界、`-OfferPressure` 不带 `offer`） |
| 64 | `alloc -Protection none`，与 `offer` 无关 |

让出与收回本身的返回码、`pResults`、读回差异都是 INFO 记录，不改变退出码。

板上要得到什么：

```
kmtprobe-arm64.exe offer
kmtprobe-arm64.exe offer -OfferPressure 0
kmtprobe-arm64.exe offer -OfferPressure 512
```

- 三条都运行完成、末行 `fail=0`、`exit=0`，不蓝屏、不触发超时恢复。末行 `pass=0 skip=1` 表示没识别到本项目的适配器，三条命令都没有测到。
- `T4B-O02` 0 号的 `nt=`：带 `Lock2` 映射时 VidMm 到底拒绝（预期 `0xC000000D`）还是仍然让出。
- `T4B-O03` 的 `result=` 与 `readback=`：压力下内容有没有被丢弃；`discard` / `rewrite` 之后读回是否一致。
- `T4B-O05` 的 `resident_blocks=` / `resident_mib=`：压力实际建到多少块；压力为 0 时这一行说明没有压力。
- `T4B-O04` 的差值配合内核日志的 `resident 0` / `resident 1`、光圈映射与解除映射行，核对 VidMm 发了哪些分页操作。
- 三条命令的结果等开发板上的读数；探针退出码 0 只表示没有 FAIL，不表示让出被支持。

## wddm27caps（系统一侧的硬件调度状态）

`wddm27caps` 用 `D3DKMTQueryAdapterInfo` 读 `D3DKMT_WDDM_2_7_CAPS`，打印三个位 [SDK: shared/d3dkmdt.h:2128-2142、shared/d3dkmthk.h:2444]。它只读，不改注册表、不改驱动的开关。

```
kmtprobe-arm64.exe wddm27caps
kmtprobe-arm64.exe -wddm27caps
```

| 位 | 含义 |
|---|---|
| `HwSchSupported` | 驱动向系统查询过硬件调度这个特性。不看节点元数据：开关 `HwSch` = 3（只询问）、节点三个位全 0 时也是 1 |
| `HwSchEnabled` | 系统当前对这块适配器打开了硬件调度 |
| `HwSchEnabledByDefault` | 系统的缺省策略是打开 |

```
WDDM27 adapter=0x00000000:0x00000000 ours=1 HwSchSupported=1 HwSchEnabled=0 HwSchEnabledByDefault=0 raw=0x00000001 note=read back with D3DKMTQueryAdapterInfo(KMTQAITYPE_WDDM_2_7_CAPS)
WDDM27 INFO driver=1 means the driver asked the OS for hardware scheduling in StartDevice (switch HwSch 1 or 2), not the node metadata; enabled=1 means the OS has hardware scheduling on for this adapter (Parameters\HwSch of the driver is a separate switch)
RESULT pass=1 fail=0 skip=0 exit=0
```

判据只有一项（系统回答了 2.7 的能力结构），读到时末行 `pass=1`。上面三个位与 `raw` 是开发板实测：驱动只询问系统、不声明支持时的读数（现在的开关 `HwSch` = 3）；适配器的 LUID 每次启动都不同。不设开关时三位都是 0。判读：

- `HwSchSupported` = 1 只说明驱动的 `HwSch` 取 1、2 或 3、`StartDevice` 查询过系统，不说明节点元数据报告了支持。工具第二行的说明也按这个写。
- `HwSchEnabled` = 0 而 `HwSchSupported` = 1 时，系统未对这块适配器打开硬件调度。系统的打开方式见[硬件调度 › 接口版本与特性握手](../../../kmd/hw-scheduling/version-feature/README.md)里的开关一节。
- `raw` 是同一组位的整数值，供与驱动日志逐位对账。
- 查询失败判 FAIL 并打 `nt=`：生成驱动包脚本缺省出的包报 3.0；`-DdiLevel 29` 的包报 2.9，`-DdiLevel 27` 的包报 2.7，`-DdiLevel 32` 的包报 3.2，各档都应当回答这一类型。查询失败时末行 `RESULT pass=0 fail=1 skip=0 exit=1`。没识别到本项目的适配器时不打 `WDDM27` 行，末行 `RESULT pass=0 fail=0 skip=1 exit=0`、退出码 0（与 `segpower` 相同）。
- 退出码：0 = 没有 FAIL（含末行 `pass=0 skip=1` 的跳过）；1 = 查询失败。电脑上运行也是这样：没有 RK3588 适配器时只打枚举行与 `RESULT pass=0 fail=0 skip=1 exit=0`。

## hwqueue（硬件队列提交与优先级）

`kmtsmoke -hwqueue` 的建法与用户态驱动一致：先用 `D3DKMTCreateContextVirtual` 建两个上下文，`Flags` 在系统打开硬件调度时带 `HwQueueSupported`（`0x10`），随后在每个上下文句柄上 `D3DKMTCreateHwQueue`、`D3DKMTSubmitCommandToHwQueue`，等进度栅栏，拆除走 `D3DKMTDestroyHwQueue` + `D3DKMTDestroyContext`。两个上下文各建一个硬件队列，每个队列缺省提交 4 条离屏命令流。`-Submits <n>` 把串长改为 1～64，`-Timeout <ms>` 改等待上限（`tools/kmtsmoke.c` 的 `HwQueueRun`、`RunSmoke`）。

不再走 `D3DKMTCreateHwContext` / `D3DKMTDestroyHwContext`：本系统（10.0.26100.9444）上 `dxgkrnl` 的这两个导出是常量桩，`NtGdiDdDDICreateHwContext`、`NtGdiDdDDIDestroyHwContext`、`DxgkSubmitPresentBltToHwQueue` 都指向同一个桩函数，它只返回常量 `0xC0000002`（`STATUS_NOT_IMPLEMENTED`）——不读适配器、设备或驱动任何状态，恒回该值，走不到驱动，也不能拿它当判据。用户态 `D3DDDI_CREATECONTEXTFLAGS` 没有 `VirtualAddressing` 位，工具侧只带 `HwQueueSupported`，`VirtualAddressing` 由系统转成 `DXGKARG_CREATECONTEXT` 时自补 [SDK: shared/d3dukmdt.h:672-700]。`D3DKMTCreateContextVirtual` 对 `HwQueueSupported` 与节点上下文调度声明的一致性判定见 [硬件上下文与硬件队列](../../../kmd/hw-scheduling/hw-queues/README.md) 的"用户态建上下文的系统条件"。

```
kmtsmoke-arm64.exe -hwqueue
kmtsmoke-arm64.exe -hwqueue -prio
```

- 每条流复用普通链的 `MOVE48` + `SYNC_ADD64`。两个队列分别对自己的 64 位计数加一。工具等待各自的进度栅栏到提交次数，再用 `Lock2` 核对计数与迭代状态（`CsBuild`、`HwQueueRun`）。
- 进度栅栏由 `CreateHwQueue` 返回。每次提交的 `HwQueueProgressFenceId` 从 1 递增到串长。工具不另发 `SignalSynchronizationObjectFromGpu` [SDK: shared/d3dkmthk.h:5212-5230、5460-5472]。
- 上下文私有数据沿用 `RKG_CTX_PRIV`（作为 `D3DKMTCreateContextVirtual` 的私有数据）。硬件队列私有数据使用 `RKG_HWQ_PRIV`，环长 4 KiB（`driver/rk3588gpu_wddm.h`）。
- 拆除顺序是 `DestroyHwQueue`、`DestroyContext`（本系统 `DestroyHwContext` 是常量桩，不能用；上下文句柄存 `S->C[k].hContext`，走普通链的销毁路），再释放映射与分配。进度栅栏随队列回收，不单独销毁。
- 普通模式在两个队列间轮转提交。末行 `RESULT PASS mode=hwqueue` 要求两个栅栏与两份数据都正确。
- `SMOKE-46` 的 `step=hwqueue_summary` 汇总队列数、每队列提交数、栅栏数与数据判据。`step=hwqueue_caps` 记录系统的三个硬件调度位。

### 优先级次序

`-hwqueue -prio` 把上下文 0 设为 LOW，上下文 1 设为 HIGH。工具先提交 LOW 的整串等待流，再提交 HIGH 的整串正常流：

1. LOW 的每条流先等数据页末行变为 1。
2. HIGH 必须在 LOW 放行前完成整串。
3. 工具打印 `step=priority_order high_first=1`。
4. 工具放行 LOW，再核对两个栅栏与两份结果。

HIGH 未先完成时，`high_first=0` 判 FAIL。工具仍放行 LOW，避免遗留等待作业。该模式需要管理员权限；工具启用 `SeIncreaseBasePriorityPrivilege`，供 HIGH 上下文通过驱动权限门（`driver/group.c` 的权限检查）。

### 跳过与画面

工具先用 `KMTQAITYPE_WDDM_2_7_CAPS` 读 `HwSchSupported`、`HwSchEnabled` 与 `HwSchEnabledByDefault`。只有查询成功且 `HwSchSupported` 或 `HwSchEnabled` 为 0 时，打印 `step=hwqueue_skip` 与英文原因，末行 `RESULT INFO ... exit=2`，退出码 2，不提交命令（`tools/kmtsmoke.c` 的 `HwqGate`、`HwqSkip`）。

能力报 `HwSchEnabled=1` 却无法创建上下文或队列（`D3DKMTCreateContextVirtual`（带 `HwQueueSupported`）或 `D3DKMTCreateHwQueue` 失败）时记 FAIL，末行 `RESULT FAIL`、退出码 1，不再按跳过处理。能力查询失败时无法证明 `HwSchEnabled=0`，同样记 FAIL——查不到不等于关着。三步都在实际调用点用同一条判定决定继续还是记 FAIL：建上下文与建队列两步把该步原样返回的状态码和出参是否合格交给判定，判定返回非 GO 就是 FAIL，不再在调用点各写一份条件；SKIP 只在能力那一步成立（`HwqGate`、`HwqGateRaw`）。判定是纯函数，本机可重复运行且结果确定：

```
kmtsmoke-x64.exe -selftest-hwqgate
```

自测覆盖两张表。前一组 `HWQ-GATE-RAW` 按板上收到的原值输入：能力取整个 `D3DKMT_WDDM_2_7_CAPS`（开发板实测 `raw=0x00000003`，即 `HwSchSupported=1`、`HwSchEnabled=1`），状态码取原码（`0xC0000002`、`0xC0000001`），按位取能力、按原码判成败；每条打印 `HWQ-GATE-RAW <名字> caps_ok=… caps_raw=0x… stage=… nt=0x… out_bad=… expect=… got=…`，小结行 `HWQ-GATE-RAW-SELFTEST: PASS|FAIL`。后一组 `HWQ-GATE` 按拆好的位输入，末行 `HWQ-GATE-SELFTEST: PASS|FAIL (8 case(s), 0 bad)`。两张表都运行，任一条不符即退出码 1。该入口不改变已有 CLI 语义与已有输出行（`HwqGateSelftest`）。

本模式只写离屏数据页并输出文本。它不开窗口、不改变屏幕内容，符合无闪烁 P0 规则。

本模式是主机自测。`-HwSch` 回归步骤在开发板上运行过：能力行 `HwSchSupported=1 HwSchEnabled=1 … raw=0x00000003`，冒烟程序的第 3a～3l 步都走硬件队列（`chain_path=hwqueue`）并通过（开发板实测）。

## 缺省各模式在打开硬件调度时的建法

不带 `-hwqueue` 的每一轮（含 `-Fault`、`-Hang`、`-Contexts`、`-GroupState`）在建设备之后、建上下文之前读一次 `D3DKMTQueryAdapterInfo(KMTQAITYPE_WDDM_2_7_CAPS)`，按 `HwSchEnabled` 分成两条路（`tools/kmtsmoke.c` 的 `ChainPath`、`WaitSyncOf`）：

| `HwSchEnabled` | 上下文 `Flags` | 提交 | 等待 |
|---|---|---|---|
| 1 | 带 `HwQueueSupported`（`0x10`） | 每个上下文一条硬件队列，第 i 轮用 `D3DKMTSubmitCommandToHwQueue`，进度值 `HwQueueProgressFenceId` = i | 该队列的进度栅栏 |
| 0 | 0 | `D3DKMTSubmitCommand` + `D3DKMTSignalSynchronizationObjectFromGpu`（fence = i） | 每上下文的监视栅栏 |

分路是必需的，不是可选优化：系统打开硬件调度时，不带 `0x10` 的上下文在调驱动之前就被拒（回 `0xC0000001`），内核日志里没有对应 `create context` 行，链在第一步就断。判定条件见[用户态建上下文的系统条件](../../../kmd/hw-scheduling/hw-queues/design.md#用户态建上下文的系统条件)。

- 门开时监视栅栏照建（`CreateSynchronizationObject2`），但这条路上不参与等待：提交不再另发 `SignalSynchronizationObjectFromGpu`，进度值由驱动在命令流执行完毕时写到进度栅栏。
- 门开时创建硬件队列失败记 FAIL 并写出对象、状态码与出参：系统已报 `HwSchEnabled=1`，这不是可跳过的情形。
- 能力查询失败时按 `HwSchEnabled=0` 处理（软件链，与改动前逐位相同），并打一行原因。
- `-Wbs`、`-VaReuse`、`-Long`、`-FatalPreempt`、`-powercycle` 五个模式走的是混合链：上下文照上表带 `HwQueueSupported`（`0x10`），每个上下文也建了硬件队列，但提交与信号仍用 `D3DKMTSubmitCommand` 与 `D3DKMTSignalSynchronizationObjectFromGpu`，等待仍用每上下文的监视栅栏，不经硬件队列提交，也不等进度栅栏。这五个模式各有自己的提交函数（`WbsRun`、`VaReuseRun`、`LongRun`、`FatalPreemptRun`、`PowerCycleRun`），命令流形态与缺省主链不同：多流、跨上下文信号、重建上下文与 fence。门开时它们的行为未验证。这五个模式不在回归第 3 步的表里（`$SmokeSets` 只有 3a～3l），本单的开发板判据不涉及它们。
- `-Resubmit` 的探测上下文与 `-Share` 的父子上下文另按不带 `0x10` 建，也自己 signal 监视栅栏。系统打开硬件调度时这两处照旧在建上下文处被拒（与改动前相同）。
- 改到硬件队列的是缺省主链、`-Hang -Contexts` 的无辜段与旁观者轮的再提交这三处。

输出行说明本次走的是哪条路，回归的第 3 步按它判（`run-stage2-t4b.ps1` 的 `Get-ChainPathVerdict`）：

```
SMOKE-10 INFO step=chain_path path=hwqueue caps_ok=1 HwSchSupported=1 HwSchEnabled=1 HwSchEnabledByDefault=0 raw=0x00000003 note=...
SMOKE-10 INFO step=create_context_virtual index=0 node=0 affinity=1 path=hwqueue priv_size=104 hcontext=0x... nt=0x00000000(SUCCESS)
SMOKE-10 INFO step=create_hw_queue ctx=0 path=hwqueue hhwcontext=0x... hhwqueue=0x... progress_sync=0x... progress_cpu=... initial=0 nt=0x00000000(SUCCESS)
SMOKE-12 INFO step=submit_to_hwqueue i=1 ctx=0 path=hwqueue hhwqueue=0x... commands=0x... length=24 priv_size=336 progress=1 nt=0x00000000(SUCCESS)
SMOKE-14 INFO step=wait_from_cpu ctx=0 path=hwqueue value=4 fence_now=4 ms=...
```

`path=hwqueue` 当且仅当能力报 `HwSchEnabled=1`；`caps_ok=0` 时没有三个位，`path=software` 并带 `nt=`。

路径判定是纯函数，本机可重复运行：

```
kmtsmoke-x64.exe -selftest-chainpath
```

四组输入取自板上读数：`raw=0x00000003`（`HwSch` = 2，走硬件队列）、`raw=0x00000001`（`HwSch` = 3，只询问过系统）、`raw=0x00000000`（不设开关）、能力查询失败。末行 `CHAIN-PATH-SELFTEST: PASS|FAIL (4 case(s), 0 bad)`，不符时退出码 1。该入口不改变已有 CLI 语义与已有输出行（`ChainPathSelftest`）。

两条路在开发板上都走过：硬件调度打开时 `kmtsmoke -hwqueue` 经硬件队列提交并 `RESULT PASS`，不打开时走旧路（开发板实测）。每上下文一条队列的系统上限，以及 `-Hang` 下进度栅栏与超时恢复的先后，没有单独核对。

## wddmcaps（2.7～3.1 的能力结构）

`wddmcaps` 用 `D3DKMTQueryAdapterInfo` 依次读 `KMTQAITYPE_WDDM_2_7_CAPS`、`2_9`、`3_0`、`3_1`，每代能力结构的位逐个打印 [SDK: shared/d3dkmdt.h:2128-2216、shared/d3dkmthk.h:2452-2461]。它只读，不改注册表、不改驱动的开关。板上判据与回归都写 `kmtprobe -wddmcaps`。

```
kmtprobe-arm64.exe wddmcaps
kmtprobe-arm64.exe -wddmcaps
```

| 行 | 打印的位 |
|---|---|
| `WDDMCAPS 2.7` | `HwSchSupported`、`HwSchEnabled`、`HwSchEnabledByDefault`、`IndependentVidPnVSyncControl`、`raw` |
| `WDDMCAPS 2.9` | `HwSchSupportState`（2 位；0 永远关、1 实验、2 稳定、3 永远开）、`HwSchEnabled`、`SelfRefreshMemorySupported`、`raw` |
| `WDDMCAPS 3.0` | `HwFlipQueueSupportState`、`HwFlipQueueEnabled`、`DisplayableSupported`、`raw` |
| `WDDMCAPS 3.1` | `NativeGpuFenceSupported`、`raw` |

电脑上一块 WDDM 3.2 显卡（NVIDIA，不是开发板）的原文，只作格式样：

```
WDDMCAPS 2.7 adapter=0x00000000:0x000149D8 ours=0 HwSchSupported=1 HwSchEnabled=1 HwSchEnabledByDefault=0 IndependentVidPnVSyncControl=1 raw=0x0000000B
WDDMCAPS 2.9 adapter=0x00000000:0x000149D8 ours=0 HwSchSupportState=2 HwSchEnabled=1 SelfRefreshMemorySupported=0 raw=0x00000006
WDDMCAPS 3.0 adapter=0x00000000:0x000149D8 ours=0 HwFlipQueueSupportState=2 HwFlipQueueEnabled=1 DisplayableSupported=1 raw=0x0000000E
WDDMCAPS 3.1 adapter=0x00000000:0x000149D8 ours=0 NativeGpuFenceSupported=0 raw=0x00000000
RESULT pass=1 fail=0 skip=0 exit=0
```

- 判据：2.7 那一次查询失败判 FAIL 并打 `T4A-09 FAIL caps=2.7 nt=…`。驱动报 3.2，系统应当回答这一代。
- 2.9、3.0、3.1 查不到只记 INFO 并打 `caps=` 与 `nt=`：系统给不给这几代的结构是这一单要看的读数，不是失败。
- 2.7 的三个位与 `wddm27caps` 读的是同一个结构；对同一块适配器，两处应给同一组值。
- 判据只有 2.7 这一项：系统回答时末行 `pass=1`，2.9～3.1 查不到不计入 `fail` 与 `skip`。
- 没识别到本项目的适配器时不打 `WDDMCAPS` 行，末行 `RESULT pass=0 fail=0 skip=1 exit=0`、退出码 0。
- 退出码：0 = 没有 FAIL（含末行 `pass=0 skip=1` 的跳过）；1 = 2.7 那一次查询失败；2 = 用法错。

## features（驱动类特性的打开状态）

`features` 用 `D3DKMTIsFeatureEnabled` 查询 13 个驱动类特性：0～5 与 31～37，值等于 `DXGK_DRIVER_FEATURE_*` [SDK: shared/d3dukmdt.h:2127-2170、:2219-2238；shared/d3dkmthk.h:940-945]。它只读。

```
kmtprobe-arm64.exe features
kmtprobe-arm64.exe -features
```

| 字段 | 含义 |
|---|---|
| `version` | 结果结构的版本（当前 1） |
| `enabled` | 系统对这块适配器打开了这个特性 |
| `known` | 系统认识这个特性号 |
| `drv` | 驱动报过支持这个特性（`SupportedByDriver`） |
| `cfg` | 当前配置允许打开（`SupportedOnCurrentConfig`） |
| `raw` | 同一位掩码的整数值 |

电脑上一块 WDDM 3.2 显卡（NVIDIA）的前几行，只作格式样：

```
FEATURE id=0 name=HWSCH version=1 enabled=1 known=1 drv=1 cfg=1 raw=0x001F
FEATURE id=1 name=HWFLIPQUEUE version=1 enabled=1 known=1 drv=1 cfg=1 raw=0x001F
FEATURE id=4 name=USER_MODE_SUBMISSION version=0 enabled=0 known=1 drv=0 cfg=0 raw=0x0002
FEATURE id=37 name=NATIVE_FENCE version=0 enabled=0 known=1 drv=0 cfg=0 raw=0x0002
RESULT pass=13 fail=0 skip=0 exit=0
```

- 判据：调用失败判 FAIL 并打 `T4A-10 FAIL id=… name=… nt=…`。这是 3.2 特性接口在系统一侧的入口，26100 对本驱动应当能回答。
- `enabled` 与内核日志的 `feature: <名字> os enabled …` 行对同一特性应给同一个 0/1。两个来源不一致时先看日志那一行写的路（`iface` / `qfs` / `ife`）。
- 13 行都在 = 表里每个驱动类特性都查询到了。每个回答了的特性计一项通过，全部回答时末行 `RESULT pass=13 fail=0 skip=0 exit=0`。
- 没识别到本项目的适配器时只打枚举行、末行 `RESULT pass=0 fail=0 skip=1 exit=0`、退出码 0。
- 退出码：0 = 没有 FAIL（含末行 `pass=0 skip=1` 的跳过）；1 = 有调用失败；2 = 用法错。

## segpower（段的保留标志）

`segpower` 读 VidMm 记的段属性，核对 GPU 内核驱动的两个段都带了待机与休眠保留位。段标志的取值与设计见 [段的保留标志](../../../kmd/hibernate/segment-flags/README.md)。

```
kmtprobe-arm64.exe segpower [-Adapter <luid-hex>]
```

- 先发 `D3DKMT_QUERYSTATISTICS_ADAPTER` 取 `NbSegments`，再对每个段号发 `D3DKMT_QUERYSTATISTICS_SEGMENT`，读 `D3DKMT_QUERYSTATISTICS_SEGMENT_INFORMATION.PowerFlags`。[SDK: shared/d3dkmthk.h:3881-3887]
- 一个段一行 `SEGPOWER`，打印三个保留位、`commit_limit` 与已提交、驻留的字节数；最后一行是计数行，`pass` 是保留位合法的段数。
- 三个保留位不是 1/1/0、1/0/1、1/0/0、0/0/0 之一时判 FAIL，并写出取值（`CmdSegPower`）。
- 没识别到本项目的适配器时打 INFO，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。

板上正常输出：

```
SEGPOWER adapter=0x00000000:0x00000000 ours=1 segments=2 note=PowerFlags read back from D3DKMTQueryStatistics(SEGMENT)
SEGPOWER seg=0 aperture=1 retain=1/1/0 (standby/hibernate/partial) legal=1 commit_limit=0x10000000 bytes_committed=0x0 bytes_resident=0x0
SEGPOWER seg=1 aperture=0 retain=1/1/0 (standby/hibernate/partial) legal=1 commit_limit=0x8000000 bytes_committed=0x0 bytes_resident=0x0
RESULT pass=2 fail=0 skip=0 exit=0
```

- 判据：两个段都是 `retain=1/1/0`、`legal=1`，末行 `RESULT pass=2 fail=0 skip=0 exit=0`；与内核日志 `qai: segment 0 (aperture) ... keep 0x180 (standby 1 hibernate 1 partial 0)` 及段 1 的同一行逐位相符。
- 段 1 不存在（没有可扫描内存段）时 `segments=1`，段 0 仍是 1/1/0，末行 `pass=1`；这一种不算失败。
- 退出码：0 = 没有 FAIL（含末行 `pass=0 skip=1` 的跳过）；1 = 查询失败或读回的组合不合法；2 = 用法错。

## dispresume（模拟固件接管）

`dispresume` 发一次诊断类 Escape `0x814`，让驱动模拟一次固件接管：第一个口写回接管时记下的固件帧缓冲与时序、第二个口进待机、停 1 s，再调恢复入口接管回来。它不依赖系统休眠，用来验收[休眠恢复后的重新接管](../../../display/boot-bugcheck/resume-takeover/README.md)。权限是管理级 + Level 2，要在管理员命令提示符里运行；驱动只在注册表 `PowerCycleTest` = 1 时受理，缺省 0 一律拒绝（原因在内核日志 `escape DISP_RESUME refused:`）。

```
kmtprobe-arm64.exe dispresume [-Adapter <luid-hex>]
kmtprobe-arm64.exe -dispresume
```

- 画面：桌面切到开机画面（驱动接管时记下的固件帧缓冲）约 1 s，再回桌面。整段只切换一次，没有循环与参数。Linkr 在模拟前、停留中、恢复后各截一张。
- 每步一行 `DISPRESUME`，字段与顺序照 `tools/kmtprobe.c` 的 `CmdDispResume`：

  ```
  DISPRESUME escape ms=<往返毫秒> status=<整体状态> step=<0..3> elapsed_us=<整个 Escape>
  DISPRESUME prepare_us=<写回与待机> hold_us=<停留实测> powerup_us=<接管> prepare_status=<写回那一步>
  DISPRESUME class before=<模拟前> after=<模拟后> up=<接管后>（括号里是判定名）
  DISPRESUME ports lit=<实际点亮> wanted=<应当出图> firmware_fb=<模拟用的固件帧缓冲> timing=<四个时序寄存器原文>
  DISPRESUME PASS|FAIL note=…
  RESULT pass=<0|1> fail=<n> skip=<n> exit=<0|1>
  ```

  上面是字段示意，数值等开发板上的读数。

- 判定：模拟前应是 `class before=0x0 (unchanged)`；模拟后应是 `after=0x3 (port 0 rewritten by the firmware, port 1 lost)`（第二个口不接时只有 `0x1`）；接管后应是 `up=0x0 (unchanged)`，`ports lit` 等于 `wanted`。
- 失败判据：Escape 通道或信封失败；`step` 不是 0（1 = 拒绝，2 = 写回没生效，3 = 接管没恢复两个口）；`ports lit` 不等于 `wanted`。原因查内核日志的 `escape DISP_RESUME` 与 `disp.resume: test:` 行。
- 这一步会改注册表开关与驱动状态：运行前设 `PowerCycleTest` = 1 并重启 GPU 设备，运行完成删掉这个值。本工具不写注册表。
- 复制时两个目标由同一个源输入：两个口各判自己的画面，模拟按目标逐口停。

## 故障注入轮（-Fault）的结果

`kmtsmoke -Fault` 提交一条写未映射 VA 的流（数据页 VA + 1 MiB），页错误使组被杀；已声明硬件调度的硬件队列路径报 `HWQUEUE_PAGE_FAULTED`，软件路报 `DMA_PAGE_FAULTED`。判定在 `SMOKE-18`，与 -Hang 共用观察链，按 `step=chain_path` 的路取判据（[缺省各模式在打开硬件调度时的建法](#缺省各模式在打开硬件调度时的建法)）：

| 路 | 结果 | 条件 |
|---|---|---|
| 两条路共同 | `FAIL` | 数据页被写（`[D] != 0`）：流没按设计的地址走（`BAD` 没用上或编码错），这次观察作废 |
| `path=software`（硬件调度关） | `PASS step=fault_observed` | `[D] == 0` 且等待非 `SUCCESS` 或 fence == `UINT64_MAX` |
| `path=software` | `INFO step=fault_unconfirmed` | 等待正常返回且 `[D] == 0`：带错作业可能被按正常完成上报，流带的地址也可能本有映射，两种情形用户态从栅栏分不出 |
| `path=software` | `INFO step=fault_not_reported` | 等待到 `-Timeout` 且 fence 未变：驱动没把页错误报上去 |
| `path=hwqueue`（硬件调度开） | `PASS step=fault_observed` | 肇事组的 `GROUP_GET_STATE`（Escape `0xC0A`）读到 `state` 含 `FATAL_FAULT` 且 `fatal_queues` 不为 0 |
| `path=hwqueue` | `INFO step=fault_unconfirmed` | 同一读数不满足上一条 |

- `path=hwqueue` 不按栅栏判：驱动按设计把进度栅栏写成作业的值（不是 `UINT64_MAX`），等待必然正常返回，栅栏判不出故障；判据落在肇事组自己的状态上，页错误的归属与上报见[页错误的归属与上报](../../../kmd/recovery/page-faults/reference.md)。
- `-GroupState` 在 `SMOKE-18` 之后、保持之前对肇事上下文再发一次 `0xC0A`（`SMOKE-32`）：`-Fault` 时 `state` 含 `FATAL_FAULT` 且 `fatal_queues` 不为 0 判 `PASS`，否则判 `FAIL`；escape 或信封失败同样判 `FAIL`（页错误路径上设备应存活）。不带 `-GroupState` 时没有这一步。

## 挂死轮（-Hang）的结果

`kmtsmoke -Hang` 提交一条永远等不到的 `SYNC_WAIT64`。`SMOKE-18` 先看是不是作业超时收尾，再看是不是超时恢复，共四种结果：

| 结果 | 条件 | 含义 |
|---|---|---|
| `PASS step=job_timeout_observed` | 等待在 `-Timeout` 之前返回、`wait_ms >= 1 s`，`0xE01` 取到了且 `reset_engine`、`reset_from_timeout`、`restart_from_timeout`、`collect_dbg_info` 都没增加；这台设备已被系统置错：fence == `UINT64_MAX`，或 `D3DKMTGetDeviceState` 的执行状态不是 `ACTIVE` | 驱动自己的 5 s 作业超时杀了组，并上报了这次杀组（软件调度 `DMA_PAGE_FAULTED`，硬件调度 `GPU_ENGINE_TIMEOUT`），系统把出错作业所属的设备置错。行里带 `wait_ms`、`submit_to_wait_ms`、`device_removed=1`、`exec_state=<n>(<名字>)`、`exec_nt=` 与 `ddi{reset_engine=… baseline_reset_engine=… reset_from_timeout=… baseline_reset_from_timeout=… restart_from_timeout=… baseline_restart_from_timeout=… collect_dbg_info=… baseline_collect_dbg_info=… preempt=… baseline_preempt=… destroy_context=… baseline_destroy_context=…}` |
| `FAIL step=job_timeout_unreported` | 同上一行，但这台设备没被置错：fence 不是 `UINT64_MAX`，执行状态仍是 `ACTIVE`（或查不到） | 驱动杀了组却没有上报，应用拿到的设备移除原因是 `S_OK`。字段同上一行，`device_removed=0` |
| `PASS step=hang_observed` | 不是上面两种，且等待非 SUCCESS 或 fence == `UINT64_MAX`；或正常返回、`wait_ms >= 1 s`，复位计数至少一个增加；或快照失败（TDR 后设备 `DEVICE_REMOVED`） | 系统按 `TdrDelay` 判超时并恢复 |
| `INFO step=tdr_not_seen` | 等待调用到 `-Timeout`（缺省 10 s）仍没信号 | 既没有超时恢复，也没有作业超时；按 KMD 日志查 |

- 两种 `PASS` 来源不同：`hang_observed` 对应 TDR；`job_timeout_observed` 对应驱动日志里的一行 `W sched: job timeout: group … waited … ms, deadline …; killing the group`。桌面有活动（任务管理器、浏览器）时新路径上多为后者；桌面静止时仍是前者，约 2.2 s。
- 作业超时收尾之后，出错的设备已被置错：它的 fence 饱和成 `UINT64_MAX`，与超时恢复的形态一样，所以作业超时一支排在 `hang_observed` 之前，靠复位计数区分。页错误上报置错的设备照样答 Escape，`0xE01` 能取到（开发板实测：`-Fault` 之后同一设备的 `0xC0A` 成功）；TDR 之后旧设备通常返回 `DEVICE_REMOVED`，快照失败时按 `hang_observed` 判，旧结果不变。
- 其他设备不受影响：置错只落在出错作业所属的那台设备上，同一进程新建的设备能打开并读到 `0xE01`（`SMOKE-19` 的存活探测）。
- 驱动只终止这一个组：未完成的 fence 带 `STATUS_IO_TIMEOUT` 退役，`DestroyContext` 不再等分钟级。回归脚本只在新路径上认作业超时收尾；旧路径不变（`driver/submit.c` 的作业超时收尾、`tools/kmtsmoke.c` 的挂死轮判定）。
- 判定是纯函数 `DevRemoved` 与 `HangJtVerdict`，隐藏自测 `kmtsmoke -selftest-devstate` 用开发板读数把两者跑一遍。
- `-DryRun` 与用法错不变：只打计划行，不提交。

## 旁观者轮（-Hang -Bystanders K）

测一个任务组挂死、超时恢复收尾之后，别的进程还保不保得住设备。`-Contexts K` 的 K 个上下文共用一个设备，肇事包会让这个设备整个丢失，测不出这件事；该轮改用 K 个子进程，各建自己的设备与上下文（`tools/kmtsmoke.c` 的旁观者轮）。

过程：

1. 父进程起 K 个旁观者（1..16），各建适配器、设备、上下文，提交一条正常流并等完（fence 1、数据页 `[D] == 1`），然后报到。
2. 父进程收齐 K 个报到后，在自己的设备上提交挂死流（永远等不到的 `SYNC_WAIT64`），等超时恢复走完。
3. 等待返回后，工具保持肇事设备与上下文 3 s。期间每 250 ms 读一次 `0xE01`，让 `ResetFromTimeout` 遇到槽上的组；不保持时拆除会抢在复位前约 0.01 s 收掉组。
4. 保持结束、拆除之后放行旁观者：各在同一台设备、同一条上下文上再提交一条正常流（`[D]` 由 1 变 2、fence 推到 2）。
5. 每个旁观者一行结果，再一行汇总。

```
kmtsmoke-arm64.exe -Hang -Bystanders 3
```

开关 `EngineReset` 关时的结果：

```
SMOKE-42 INFO step=bystander index=1 pid=4104 exit=10 alive=0 reason=device_removed note=…
SMOKE-43 INFO step=bystanders_summary bystanders_alive=0/3 lost=3 tool_fails=0 culprit_chain_ok=1 note=…
RESULT INFO mode=bystanders bystanders_alive=0/3 fails=0 note=3 of 3 bystander(s) lost the device after the timeout recovery
```

| 恢复方式 | 预期 | 依据 |
|---|---|---|
| 整卡复位（`EngineReset` 写 0） | `bystanders_alive=0/3`；每个旁观者第二次提交返回 `STATUS_DEVICE_REMOVED` 一类错误 | 整卡复位重建所有设备 |
| 单引擎复位（`EngineReset` 没有或非 0） | `bystanders_alive=3/3`；肇事的那台仍是 `DEVICE_REMOVED` | 只终止有未完成包的任务组，见[单引擎复位的开关](../../../kmd/recovery/engine-reset/design.md) |

- 工具只报数：两种恢复方式的预期相反，判据由回归脚本按 `bystanders_alive=` 与开关选。全部活下记 `RESULT PASS`，有旁观者丢设备记 `RESULT INFO`。
- 行：`SMOKE-42` 每个旁观者的结果；旁观者子进程另输出一行 `step=bystander_check`，带 `alive=1|0`、`nt=` 与 fence / 数据读回。子进程的行尾带 `bystander=<i>`，与父进程的行交错时可认行。
- 退出码：0 = 全部旁观者活过恢复；1 = 有旁观者丢设备（开关关时的预期），或工具自身有 FAIL；2 = 用法错。
- 旁观者子进程的退出码：0 = 活过恢复、第二次提交完成；10 = 设备被拔掉（开关关时的预期）；1 = 它自己的链有 FAIL 或没等到放行。
- `-DryRun` 只打计划行 `step=bystanders_plan`，不起子进程、不提交。
- 需要 `-Hang`；与其余模式开关互斥，也不与 `-Contexts`、`-HoldMs` 组合，用法错退出 2。

## 杀进程轮（-Kill）的计数判据

`-Kill` 前后各取一次 `0xE01` 计数，按整个运行的增量判平衡（`SMOKE-29`，`tools/kmtsmoke.c` 的杀进程轮）。默认三对建删加一对释放都要相等；带 `-KillSharedCounters` 时只判最后一对：

| 对 | 默认（旧路径） | 带 `-KillSharedCounters`（新路径） |
|---|---|---|
| context 建 / 毁 | 必须相等 | 差值只记 INFO |
| `kobj` 映射 / 解除 | 必须相等 | 差值只记 INFO |
| alloc 建 / 销毁 | 必须相等 | 差值只记 INFO |
| alloc 已销毁 / 已释放 | 必须相等 | 必须相等 |

- 为什么放宽：`0xE01` 是设备全局计数。新路径上 dwm 在 GPU 上合成，回归中途的超时恢复会让它重建设备与分配，这些增量落在 `-Kill` 的窗口里。旧路径上三对全平（context 60/60、`kobj` 120/120、alloc 24/24/24）；新路径上出现过 alloc 建 29、销毁 404、释放 404（开发板实测）。销毁多于创建只能是别的进程做的：被杀的子进程销毁不了比自己创建还多的分配，因此 `destroyed == freed` 仍然判。
- 带开关时 `kill_balance` 打 INFO，逐个写出 context / `kobj` / alloc 的建删差值与原因；另起一行 `step=kill_balance_freed` 判已销毁 == 已释放。板上的失败值在带开关后预期是这样：

  ```
  SMOKE-29 INFO step=kill_balance context{create=60 destroy=60 diff=0} kobj{map=120 unmap=120 diff=0} alloc{created=29 destroyed=404 diff=-375 freed=404} settle_ms=550 stable=1 note=INFO only: dwm composes on the GPU, so the 0xE01 counters are device-global and include its device/allocation rebuilds; a killed child cannot destroy more than it created; alloc destroyed == freed is still judged
  SMOKE-29 PASS step=kill_balance_freed destroyed=404 freed=404 note=destroyed == freed (the create/destroy deltas above are INFO only: dwm composes on the GPU)
  ```

- 不带开关的行与改动前一样，三对不等就打 FAIL 报差值。
- 用法：`-KillSharedCounters` 只配 `-Kill`；单独给、配 `-Children` 或其他模式都是用法错，退出 2。
- `0xE01` 快照取不到（`step=kill_balance skip=no_monitor`）或 `-DryRun`（`skip=dryrun`）时不判平衡，只打 INFO。
- 退出码：0 = 没有 FAIL；1 = `kill_balance` 或 `kill_balance_freed` 判失败（其余轮次的 FAIL 同样给 1）；2 = 用法错。
- 回归脚本 `T4b-3k` 只在新路径上带这个开关，旧路径不带；脚本自己按 `kill_balance` 的数值再判一次（`Get-KillBalanceVerdict`），单测直接输入板上原文。

## 致命错误遇到挂起（-FatalPreempt）

这一步把"一个组的 CS 致命错误"和"VidSch 的挂起请求"放进同一个调度轮。驱动在挂起等待里持 `SchedLock` 忙等，CS 致命错误只能等该次调度轮结束才处理（原因与证据见[抢占的设计 › 挂起等待与 CS 致命错误](../../../kmd/scheduling/preemption/design.md#8.%20挂起等待与%20CS%20致命错误)）。靠驱动的测试钩子保证相遇：第一个阻塞包提交之前用 `ENGINE_CTL` op 5（`DEFER_FATAL`，管理级 + Level 2，须以管理员运行）设 300 ms 推迟，调度线程读到的下一个 CS 致命错误先不处理（事件位保持未确认）；不推迟时挂起请求每次都落在别的组上，开发板上 4 次都没相遇。

两个上下文分属两个设备。驱动杀组之后按原因上报（软件调度 `DMA_PAGE_FAULTED`，硬件调度 `GPU_ENGINE_TIMEOUT`），系统把出错作业所属的设备置错 [参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3dkmddi\ne-d3dkmddi-_dxgk_interrupt_type.md:91]；两个上下文共用一个设备时，竞争上下文跟着被置错，`device_alive`、`drained`、`post_ok` 都不再成立。肇事上下文 0 单独建一个设备（`step=create_device which=culprit`），竞争上下文 1、两个分配、分页队列、放行字与 `0xE01` 快照都在主设备上（`tools/kmtsmoke.c` 的 `CtxDevice`）。

```text
kmtsmoke-arm64.exe -FatalPreempt
```

过程：

1. 调 `ENGINE_CTL` op 5 设 300 ms 推迟（`step=fatal_defer` 记事实）：调度线程读到的下一个 CS 致命错误先不处理，最多 300 ms；推迟期间这个 CSG 进了挂起等待，等待结束按致命错误收尾，到时未遇到挂起就按原路径处理。设定失败记 `FAIL` 并退出 1（没有 op 5 的旧驱动、或不是以管理员运行）。
   - 这一步必须在第一个阻塞包提交之前。op 5 是 Level 2 escape（`HardwareAccess = 1`），dxgkrnl 等 GPU 空闲才把它送进驱动；阻塞包不放行，GPU 就不空闲（`tools/kmtsmoke.c` 的 fatal 准备步骤；[dxgkrnl 的其它规则](../../../external/dxgkrnl/other.md)）。
   - 放在阻塞包之后时，escape 一直等到阻塞包 2 s 超时，单引擎复位后 4 ms 才到驱动。这时设备已丢，肇事流提交返回 `GRAPHICS_GPU_EXCEPTION_ON_DEVICE`（开发板实测）。
   - 设下的推迟没有时限，一直保留到下一个 CS 致命错误，只在设备停止与整卡复位时清掉（`driver/engreset_calc.c`、`driver/group.c` 的推迟标志）。
2. 上下文 1 交 4 个阻塞包：每个先写开始运行标记，再等数据页的放行字（与 `-BusyMs` 同一个字）。第一个包占住 GPU，其余排进 VidSch。等第一个包开始运行最多 500 ms（按墙钟计）。
3. 上下文 0 交一条自调用 `CALL` 流：`MOV48 r92:r93,<本流地址>`、`MOV32 r94,24`、`CALL r92:r93,r94`。每层 `CALL` 都回到流首，调用栈溢出，固件报 `CS_FATAL` 异常 `0x4a`。
4. 肇事流提交后约 1 s 写放行字（大于推迟 300 ms 加 100 ms 挂起确认上限，让致命错误的收尾先落定；小于 `TdrDelay` 2 s，竞争组挂起期间的 fence 不被判超时）。观察窗口总长仍 3 s，覆盖 VidSch 的量子、挂起确认上限与随后的整卡复位；放行后继续等 KMD 日志落盘。
5. 收完上下文 1 的 4 个包，再交一条正常流，看这个组还能不能用。
6. 读肇事设备的状态（`step=fatal_culprit`）：栅栏是否饱和成 `UINT64_MAX`、`D3DKMTGetDeviceState` 的执行状态。两者任一表明设备已被置错即 `culprit_removed=1`。放在收包之后读：软件调度要等这个提交到退役表头才上报。
7. 打 `SMOKE-44` 事实行；是不是真的让挂起请求落在致命错误上，看 KMD 日志。

时间线（`step=fatal_timeline`，毫秒，以第一个阻塞包开始运行为 0）：

| 字段 | 内容 | 预计 |
|---|---|---|
| `defer_ms` | 设推迟的 escape 返回时刻 | 负数，约 -1～-20（早于第一个阻塞包提交） |
| `defer_call_ms` | 这次 escape 本身的耗时（含 dxgkrnl 等 GPU 空闲） | 几毫秒，视其它进程的 GPU 工作而定 |
| `blocker_submit_ms` | 第一个阻塞包提交返回的时刻 | 负数，约 0～-16（轮询间隔是一个时钟节拍） |
| `blocker_start_ms` | 开始运行标记被看到的时刻 | 恒为 0 |
| `fatal_submit_ms` | 肇事流提交返回的时刻 | 约 1～3 |
| `release_ms` | 放行字写下的时刻，即阻塞包从开始运行到放行的时长 | 约 1000～1030，必须明显小于 2000 |

`started=0` 表示 500 ms 内没看到开始运行标记，这时各时刻以开始运行等待结束为 0。

| 行 | 内容 |
|---|---|
| `SMOKE-44 fatal_stream` | 两条流的 GPU 地址与自调用流的三条指令字 |
| `SMOKE-44 fatal_devices` | 肇事上下文与竞争上下文各自的设备句柄 |
| `SMOKE-44 fatal_defer` | 测试钩子的设定结果（`armed_ms=`、`nt=`）；失败时是 `FAIL` 行，退出 1 |
| `SMOKE-44 fatal_blocker_submit` | 竞争组的包提交被拒时才打（`FAIL`，`nt=`） |
| `SMOKE-44 fatal_blocker_start` | 开始运行标记与是否开始运行 |
| `SMOKE-44 fatal_submit` | 肇事流的提交结果 |
| `SMOKE-44 fatal_timeline` | 各步相对第一个阻塞包开始运行的毫秒数，字段见上面的时间线表 |
| `SMOKE-44 fatal_window` | 3 s 后的两个 fence 与 `device_alive=`（只看竞争上下文的设备；肇事上下文的 fence 饱和是预期） |
| `SMOKE-44 fatal_ddi` | 窗口内 `preempt`、`reset_engine`、`reset_from_timeout`、`restart_from_timeout`、`destroy_context` 的增量 |
| `SMOKE-44 fatal_drain` | 放行后每个竞争包的结果（`result=-1` = 设备已丢） |
| `SMOKE-44 fatal_post` | 竞争组再交一条正常流是否完成 |
| `SMOKE-44 fatal_release` | 写放行字的结果（`rel_write=`）、竞争包总数与收完数 |
| `SMOKE-44 fatal_culprit` | 肇事设备的 fence、`exec_state=<n>(<名字>)`、`exec_nt=` 与 `culprit_removed=` |
| `SMOKE-44 fatal_summary` | `device_alive=`、`blockers=`、`drained=`、`post_ok=`、`culprit_removed=`、`verdict=` |

KMD 日志的判读：

- 真遇到：这一组先有 `W sched: CS_FATAL group g CSG n deferred by the test hook (300 ms)`（钩子压住了致命错误），随后 `W sched: CSG n suspend ended ... with a pending fatal error on CS c`——挂起等待结束时按致命错误收尾。
- 没遇到：推迟到时未等来挂起，`I sched: CS_FATAL group g CSG n deferral expired without a suspend, processing it now` 后按原路径只终止肇事组；或 `preempt` 增量是 0。这一步不算数，重新运行。

| 驱动的行为 | 预期 |
|---|---|
| 一律判引擎死 | `E reset: CSG ack timeout`、`ResetEngine` 返回失败、整卡复位；`fatal_window` 的 `device_alive=0`、`reset_from_timeout` 或 `restart_from_timeout` 增量非 0 |
| 挂起等待结束时按致命错误收尾 | 只终止出错的组，没有 `E reset: CSG ack timeout`；`device_alive=1`、`drained=4`、`post_ok=1`，`reset_engine` 为 0（引擎没判死，没有单引擎复位），`reset_from_timeout` 与 `restart_from_timeout` 为 0；杀组已上报，`culprit_removed=1`（软件调度下执行状态为 7，`error_dmapagefault`） |
| 按致命错误收尾，但杀组没有上报 | 同上一行，只是 `culprit_removed=0`：肇事设备的 fence 照常到 1，执行状态仍是 `active`，应用拿到的移除原因是 `S_OK` |

- 末行：竞争上下文的设备与组都还在记 `RESULT PASS mode=fatalpreempt`；这台设备已丢记 `RESULT INFO mode=fatalpreempt fails=0`。肇事设备是否被置错只是事实行，由回归的 V14 判（`culprit_removed=1`）。退出码 0；工具自身出错（建分配、`Lock2`、提交被拒）记 `FAIL` 并退出 1，用法错退出 2。
- 与其余模式互斥：`-Fault`、`-Hang`、`-Kill`、`-Children`、`-Share`、`-VaReuse`、`-LongMs`、`-Contexts`、`-Submits`、`-DryRun`、`-HoldMs`、`-Resubmit`、`-GroupState`。
- 引擎判死时两个设备都被整卡复位，下一次运行要重新建上下文；按致命错误收尾时只有肇事设备被置错，竞争设备还在。工具每次运行都新建两个设备与全部上下文，运行结束时一并销毁。

## 长任务中途抢占（-LongMs）

`-LongMs` 测一个长包运行期间被 VidSch 抢占：上下文 0 交一个纯命令流循环（`ADD_IMMEDIATE32` / `BRANCH`，不派着色器、不等主机放行），上下文 1 同时保持 4 个 `SYNC_ADD64` 短包在途，迫使 VidSch 抢占长包；每个短包把自己的序号写进数据页的格数组，记从提交到 fence 完成的时间与两端的抢占计数（`tools/kmtsmoke.c` 的 `LongRun`、`CsBuildLoop`、`LpShortSubmit`）。

```
kmtsmoke-arm64.exe -LongMs 3000
```

- 目标时长 500～60000 ms。取 3000：要大于系统的 2 s（`TdrDelay`），让长包跨过超时恢复的窗口；又要小于驱动的在槽作业超时 5 s（`JobTimeoutMs` 的缺省值），否则长包在运行完毕之前被作业超时杀掉，量不到中途抢占。
- 校准在与长包相同的并发负载下进行：开始前上下文 1 先交满 4 个短包，每份校准包（与长包同形，外 256 圈）在短包洪泛中计时；长包随后在同一洪泛下运行。校准包用异步等待，等待期间同一线程补齐短包（`tools/kmtsmoke.c` 的 `LpTopUp`、`LpFloodTo`）。
  - 依据（开发板实测）：空载校准速率 32491～33635 内圈/ms，按它折算的 3000 ms 长包实测 4098～4595 ms，连续 20 次都偏长 37%～53%。同一批运行的内核日志里相邻两次抢占请求相隔 31～32 ms（中位 31.6 ms，四分位 29.8/31.9，最大 52.5），挂起确认约 55 µs；长包每个循环只占一部分槽，其余时间由短包组占用，并花在挂起、重提交与恢复上，空载速率里没有这一段 `[推断]`。
  - 同形带载样本的时长里已含这段占用，按它折算的圈数预期与目标一致（±15%）；上板运行按本节"`PASS` 要求"一条核对，两处的短包在途数都是 4，负载相同。
  - 校准包至少 150 ms（`KS_LP_CAL_MIN_MS`），覆盖约 5 次抢占循环，避免单次循环的波动直接进速率；不到 150 ms 的包算预热，把内圈放大 4 倍重来，然后取 3 份样本的中位数。单份样本的偏差可达数倍（首包冷启动、等待里落进调度延迟、GPU 时钟尚未升到工作档），中位数把单份的偏差排除。
- 长包的副作用用来判"恰好一次"：开头 `[D] += 1`、每外圈 `[D+32] += 1`（256 圈）、结尾 `[D+16] += 1`。
- 短包的计数按格记账，不共用一个累加计数：数据页 320 字节起是 236 个格，每格 16 字节（`SYNC_ADD64` 的累加和 + 这条指令写在 `+8` 处的 iter status，格与格因此隔 16 字节）。第 i 个短包（序号从 1 起，与它的监视 fence 值相同）把自己的序号加进格 `(i-1) mod 236`；运行结束时格 k 的值应等于分到它的序号之和（k+1、k+1+236、… 的等差数列和）。每个短包在数据页里留下自己的序号，一次读回即可核对全部短包，缺一次写入的缺口就是缺的那个序号（多格同时缺时缺口是它们的和，定不出单个序号）。4 条短流按序号轮转，每次提交前把对应在途槽的流改写成"把本次序号加进对应格"（`LatestFlush = 0`，内核驱动在每个作业前冲 GPU 缓存，改写必然可见）。
- 流在 CS 页中的布局：长流 0、4 条短流 128/192/256/320（每条占一个独立的 64 B 段）、校准流 384。驱动要求 `StreamAddr` 按 64 B 对齐（`driver/ddi.c` 的提交校验，不齐返回 `STATUS_INVALID_PARAMETER`），4 条短流按在途槽轮转，因此不能连续排布；整组仍在同一页（4 KiB）之内。
- 每个短包另有一条记录：提交时刻、完成时刻（距本次运行起点，0.1 ms 精度）与两端的抢占计数（0xE01 计数块的 `ddi[PREEMPTCOMMAND]`，即内核驱动收到的抢占请求次数，提交前与完成时各读一次）。记录上限 65536 条（开发板实测带载约 2300～2990 包/s：`-LongMs 3000` 的运行里 `short_done` / `short_counter` 为 7131/7130、7350/7349、8042/8041，提交长包时 `cal{... shorts=1470}`；长包正常完成时洪泛约 0.7～0.9 万条，只有长包卡满 4×target+10 s（22 s）才按速率到约 5.1～6.6 万条，可能超出上限）。超出后仍然计数与核对，缺格行打不出超出部分的时刻与计数。

| 行 | 内容 |
|---|---|
| `SMOKE-41 step=long_calibrate` | 每个带载校准包的 `outer`、`inner`、`ms` 与 fence |
| `SMOKE-41 step=long_target` | 只在目标时长超过作业超时时打：写明长包会被杀、这次运行判 `job_timeout` |
| `SMOKE-41 step=long_submit` | 长包的 `fence`、`outer`、`inner`、`target_ms`、`job_timeout_ms`、`rate_per_ms`（带载速率）与校准数据 `cal{ms min max runs shorts}`：`ms` / `min` / `max` 是样本（3 份）的时长与范围，`runs` 是校准提交总数（含被当作预热、不计入样本的包，通常大于样本数），`shorts` 是提交长包时已交出的短包数，即校准期间的负载 |
| `SMOKE-41 step=short_missing` | 缺格行，一格一行：含义见下面"缺格一行"一条 |
| `SMOKE-41 step=short_preempt` | 只在 0xE01 快照失败时打一次：`nt` 与 `esc_status`；抢占计数读不到，缺格行的 `preempt{...}` 写 `not_sampled` |
| `SMOKE-41 step=long_cs_write` | CS 页写入后读回不一致（`off`、`words`、`mismatched`）或访问异常（`off`、`words`、`note`）：这一步 `FAIL`，之后的提交不再进行 |
| `SMOKE-41 step=long_counters` | 数据页的起跑、结束、外圈计数，格数组汇总（`slots_sum` 实有和、`slots_expect` 期望和、`slots_bad` 异常格总数、`slots_faults` iter status 非 0 的格数、`recheck` 是否复读过），校准计数，`killed` 与 `job_timeout` |
| `SMOKE-41 step=long_target_miss` | 只在 `long_ms` 与 `target_ms` 的比超出 ±15% 时打的一行原因：`object=long_packet`、`field=long_ms`、`value`、`target_ms`、`ratio`、`limit` 与校准依据 `cal{rate_per_ms ms shorts}`（`shorts` 是提交长包时保存的校准阶段短包数，不是汇总时刻的 `short_submitted`）；`note` 只在长包正常完成时写偏差方向（偏长或偏短）与要核对的计数，设备丢失、`long_wait` 超时、作业超时等异常状态只写运行状态。每次运行至多一行 |
| `SMOKE-41 step=long_summary` | `long_done`、`long_ms`、`target_ms`、`ratio`、`ratio_ok`、`exactly_once`、`job_timeout`、短包提交数与完成数（`short_submitted`、`short_done`）、格数组总和与期望总和（`short_sum`、`short_sum_expect`）、异常格数（`short_missing`、`short_faults`）、短包最大 / 平均延迟、`latency_ok`、`device_lost`；失败时行尾 `note=` 写原因 |

- `PASS` 要求 `long_done=1`、`exactly_once=1`、`job_timeout=0`、短包完成数等于提交数且每格累加和完整（`short_missing=0`、`short_faults=0`）、`latency_ok=1`、`device_lost=0`。
- 缺格一行（`step=short_missing`）：格的累加和与分到该格的序号之和对不上时打，每格一行。异常格总数（`short_missing`、`slots_bad`）超过 8 个时只进汇总计数，不打明细；明细只遍历第一次读回的异常格（前 8 个），第一次读回正常、复读才变坏的格只进总数，不打明细。一行写格号 `slot`、缺口对应的序号 `seq`（唯一异常格且缺口恰为一个序号时才定得出，否则 0）、栅栏值 `fence`（短包的 fence 值就是它的序号）、该格应有与实有的和 `expected` / `got` 与缺口 `deficit`（负数表示多写，即同一个包被执行了两次）、提交与完成的时刻 `submitted_ms` / `completed_ms`（序号定不出或记录超出上限时为 `n/a`）、`preempt{changed pr0 pr1}`（提交前与完成时 `ddi[PREEMPTCOMMAND]` 的两次读数与是否变化）、`late` 与 `note`。
- 缺格的判定先复读一遍：读回后若有缺格，等 100 ms 再读一次（`SYNC_ADD64` 是同步指令，`wait_mask = 0`，写入先于 fence 完成；fence 已全部到达后仍有的缺口才是真缺）。`late=1`（缺口消失）说明写入迟落、第一次读回偏早，是探针侧的计时，不算 GPU 丢写；`late=0`（缺口仍在）且 `short_done == short_submitted` 时，该序号的 fence 已被上报完成而写入不在格上——GPU 或内核驱动把包按完成上报但没有执行它的写入；`preempt{changed=1}` 说明缺口落在该短包提交到完成之间的一次抢占请求之后，与内核日志的 `preempt:` 行按时刻比对可定位那次抢占。`note` 按顺序判：`short_done < short_submitted`（收尾没走完，格可能还在等这个包）优先，其次 `late`，再次缺口符号；`deficit` 为负（`got > expected`）时写同一个包被执行了两次，不写"缺写"。
- `ratio` 是 `long_ms` 与 `target_ms` 的比，`ratio_ok=1` 表示落在 ±15% 以内。二者只记录，不参与 `PASS`：时长偏差在上板判据里单独核（`-LongMs 3000` 的 `long_ms` 在 2550～3450）。`ratio_ok=0` 时先看 `step=long_target_miss` 里的校准依据：长包阶段的短包率是 `(short_submitted - cal{shorts})` / `long_ms`（`short_submitted` 含校准阶段已提交的短包），与校准阶段的 `cal{shorts}` / `cal{ms}` 相比——同样时长里长包阶段的短包越多（抢占循环越多），长包分到的槽越少，`long_ms` 越长，反之越短。
- 长包被作业超时杀掉时 `job_timeout=1`：fence 仍然到达（驱动把被杀作业按完成上报），但结束计数没写、外圈计数不到 `outer`。探针读不到错误码——监视 fence 只带值，`0xC00000B5` 在驱动的 `W retire: fence …` 行里，数据页的 status 字由 CS 自己写、包被杀时没有写——因此按"fence 到了但循环没有运行完毕"加"`long_ms` 不小于 5000 ms"认（在槽超过 5000 ms 才杀组，`long_ms` 不会比在槽时间小），最终以内核日志的 `W sched: job timeout: … killing the group` 为准。这次运行没有量到中途抢占，重新运行。
- 末行 `RESULT PASS|FAIL mode=longpreempt`，退出码 0 = 没有 FAIL、1 = 有 FAIL；与其余模式开关、`-Contexts`、`-Submits`、`-DryRun` 互斥，用法错退出 2。
- 本模式只写离屏数据页并输出文本，不开窗口、不改变屏幕内容。

## 电源循环（-powercycle / -coldcycle）

这一步让 GPU 在程序自己提交作业的过程中断电再上电：一个线程持续提交，主线程每 2 s 发一次[电源循环 Escape 0x813](../../../kmd/hibernate/power-cycle-test/README.md)。温模式复用 D3 温断电与 D0 温重启；冷模式复用冷拆除与冷 bringup。

```text
kmtsmoke-arm64.exe -powercycle <N>
kmtsmoke-arm64.exe -coldcycle
```

- 前置：服务键 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 下 `PowerCycleTest` = 1，且之后重启过 GPU 设备（`StartDevice` 只读一次）；以管理员运行（`0x813` 是管理级 + Level 2）。开关为 0 时 Escape 一律拒绝，工具每轮 `TEST … FAIL`，`RESULT pass=0 fail=<n> exit=1`。
- 温模式的 `N` 是 Escape 次数，1..64，两轮之间固定 2 s。冷模式只运行 1 轮，`OffMs` 用 100 ms。
- 冷模式不接受轮数：`-coldcycle 2` 及以上的用法错，工具打出 `-coldcycle <N> refused: rounds=<N>, ...` 并返回退出码 2。理由是每轮都会终止全部组，冷丢失故障又让调用设备进入错误状态；同一进程里第 2 轮没有活着的旧链可终止，也没有能发 `0x813` 的设备。每轮单独运行一次。
- 提交线程用的是这条链预写的 24 B 流（`MOVE48 r0,D; MOVE48 r2,1; SYNC_ADD64 [r0]+=r2`），每条完成数据页 `[D]` 加 1。每次提交把该上下文的 monitored fence 目标值加 1，这个目标值就是"同步对象序号"。
- 温模式：提交线程在 Escape 期间仍然提交（挂起期间入待发队列，恢复后推出）。冷模式：每轮开始先把提交线程停在轮次边界，再发 Escape（冷拆除会终止所有组，未完成的作业必然被丢）。

每轮核这些：

| 项 | 温模式 | 冷模式 |
|---|---|---|
| Escape 返回 | 信封 `status` 0、`Result.Status` 0、`Result.Step` 0、`Mode` 回写 0、`HwStateAfterSuspend` = 5（`OFF_KEPT`，电真的断了、内存保留）、`HwStateAfterResume` = 3（`FW_RUNNING`） | 同上，`Mode` 回写 1 |
| 组 | `GroupsSuspended` >= 1（提交线程的组被保留）且 `GroupsTerminated` = 0（组全保留） | `GroupsSuspended` = 0 且 `GroupsTerminated` >= 1（组全终止） |
| 同步对象序号单调 | CPU 侧 fence 值从不回退（`nonmono=0`） | 同左 |
| 作业结果 | 已发的序号全部等到，`data` = `completed` | 在新设备的新链上核：建立写入计数基线后提交一条，数据页必须等于基线 + 1，fence 值必须是 1（该轮只提交一次）；`data` 字段打印数据页的值 |
| 旧上下文 | 不适用 | 失效：提交、信号或等待失败，或 fence 读到 `UINT64_MAX`。三者都正常时记 `old_context_reused` 并判该轮失败 |
| 新设备 | 不适用 | 在同一个适配器上新建设备，建起整条提交链（分页队列、两个分配、映射、驻留、上下文、同步对象）后提交成功 |
| 设备 | Escape 之后 `0xE01` 快照仍取得到（取不到 = `DEVICE_REMOVED`） | 用新设备取 `0xE01` 快照与 GPU 信息（旧设备报告了冷丢失故障后进入错误状态，不能再查） |

输出：每轮一行 `TEST`，末行 `RESULT`。

```text
TEST powercycle 1 PASS mode=warm seq=12 completed=12 data=12 groups=1/0 status=0x00000000 step=0 hw=5/3 alive=1 errors=0 nonmono=0 ms=180
SMOKE-45 INFO step=powercycle_end rounds=3 pass=3 fail=0 note=the chain tears the device down below (allocations, device; warm mode also its contexts and fences)
RESULT pass=3 fail=0 exit=0
```

冷模式另打两行：`step=cold_old_context` 写旧上下文的提交结果、读到的 fence 与失效判定；`step=cold_new_device` 写新链的基线、数据页、完成计数与两个 VA。新链在每轮判据取完之后按相反顺序拆。

| 字段 | 含义 |
|---|---|
| `seq` | 已发出去的最大序号（每轮递增） |
| `completed` | 等到 fence 的作业数 |
| `data` | 数据页 `[D]` 的值；温模式正常时等于 `completed`，冷模式是新链的基线 + 1 |
| `groups` | `<挂起保留>/<终止>`（Escape 回参） |
| `status` / `step` | `Result.Status` / `Result.Step` |
| `hw` | `<断电后>/<重启后>` 的 `HwState`；温模式成功时是 `5/3`（5 = `OFF_KEPT`，3 = `FW_RUNNING`） |
| `alive` | `0xE01` 快照取没取到（冷模式用新设备） |
| `errors` / `nonmono` | 提交或等待失败次数 / fence 值回退次数 |
| `ms` | 该轮（含 Escape）的墙钟毫秒数 |
| `note` | 失败项，逗号分隔；另附第一次失败的原因原文 |

失败判读按 `note` 的项：`escape`、`cycle_status`、`cycle_step`、`mode_echo`、`hw_not_off_kept`、`hw_not_running`、`groups_not_suspended`、`groups_terminated`、`groups_not_terminated`、`submit_failed`、`issued_seq_not_completed`、`seq_went_back`、`data_mismatch`、`device_removed`、`data_read`、`old_context_reused`、`new_device_chain`、`new_device_submit`、`dev_query_after_resume`、`submitter_did_not_stop`。

冷模式下旧上下文那一次提交失败是预期，只记一行 `SMOKE-45 INFO step=cold_old_context submit=failed ...`。提交成功且 fence 正常时记 `old_context_reused`，该轮判失败：KMD 在旧组上重建了执行。

- 退出码：0 = 每轮都 PASS；1 = 有一轮 FAIL（含链在 `device` / `context` 等前置步骤就失败）；2 = 用法错（`-powercycle` 的 `N` 越界、`-coldcycle` 带轮数、与其余模式开关组合）。
- `-DryRun`：走完前置步骤（含建上下文），停在 `step=dryrun_stop`；不建 fence、不提交。末行 `RESULT pass=0 fail=0 exit=0 note=dry run: plan only, nothing submitted`。
- 不画任何画面，只有文字输出；符合测试画面不得闪烁的要求。
- 冷模式不会让设备消失：驱动不删自己的设备对象（移除只由 PnP 发起），设备对象仍在。冷模式看到的是"资源收回、断到冷、从镜像副本重装"，因此判据写的是组全终止 + 旧上下文失效 + 新设备上的新上下文能提交，而不是"设备移除后重建"。调用设备本身在冷丢失故障之后进入错误状态，因此判据与 `0xE01`、GPU 信息查询都落在新设备上；这也是冷模式只运行 1 轮的原因。板上 `-coldcycle` 的日志应当有冷路径的终止行（`engine: stop (power cycle)`、`sched: engine stop`、`quiesce`、`mem: pool reset`）与 `bringup (power cycle)`，没有 `warm resume OK`。

## 空闲间隔（-idlegap）

这一步给整个 GPU 的[运行时电源](../../../kmd/power/runtime-pm/README.md)造出"一个作业，再空闲一段时间"的节奏：驱动自管（`GpuRtpm` = 2）时 GPU 在全部提交退役、空闲 200 ms 后温断电，下一个作业到达时温重启。工具不读驱动状态，GPU 是否在空闲中断电、何时上电由内核日志判（`gpu rtpm: component 0 F0 -> F1 ... (idle)` 与 `F1 -> F0 ... (submit)`）。

```text
kmtsmoke-arm64.exe -idlegap <ms> [-Rounds <N>]
```

- `<ms>`：每轮作业完成之后的空闲毫秒数，1..10000。0、大于 10000 与缺值都是用法错，退出码 2（`bad -idlegap "<值>" (1..10000 ms)`、`-idlegap needs a value (1..10000 ms)`）。
- `-Rounds <N>`：轮数，1..32，缺省 10。
- 每轮在上下文 0 上交一条这条链预写的 24 B 流（`MOVE48 r0,D; MOVE48 r2,1; SYNC_ADD64 [r0]+=r2`，每条完成数据页 `[D]` 加 1），作业的序号就是轮次；等它完成，核数据页等于已完成的作业数、完成序号不回退，再睡 `<ms>` 毫秒（最后一轮之后同样睡一次）。
- 提交与等待按本次链的路径走：系统打开了硬件调度时经 `SubmitCommandToHwQueue` 提交、等该队列的进度栅栏；否则 `SubmitCommand` 加 `SignalSynchronizationObjectFromGpu`、等上下文的监视栅栏。
- 与其余模式开关互斥（`-Fault`、`-Hang`、`-Kill`、`-Children`、`-Bystanders`、`-Share`、`-VaReuse`、`-LongMs`、`-FatalPreempt`、`-powercycle`、`-coldcycle`、`-UpdateVa`、`-TestContext`、`-hwqueue`、`-prio`、`-Contexts`、`-Submits`、`-Queues` 大于 1、`-MapAt`、`-DualMap`、`-Wbs`、`-BusyMs`、`-GroupState`、`-HoldMs`、`-Resubmit`），组合时用法错，退出码 2。
- 不要管理员，不要开关；`GpuRtpm` 为 0 时同样运行，只是 GPU 不断电。

输出：计划一行、开始与结束各一行、每轮一行 `TEST`，末行 `RESULT`。

```text
SMOKE-00 INFO step=idlegap_plan rounds=<N> idle_ms=<ms> note=per round: one 24 B stream job on context 0, ...
SMOKE-49 INFO step=idlegap_begin rounds=<N> idle_ms=<ms> path=<software|hwqueue> api=<SubmitCommand|SubmitCommandToHwQueue> ...
TEST idlegap <i> PASS|FAIL seq=<n> data=<n> wait_ms=<n> errors=<n>[ note=<原因,...>]
SMOKE-49 INFO step=idlegap_end rounds=<N> pass=<p> fail=<f>
RESULT pass=<p> fail=<f> exit=<e>
```

| 字段 | 含义 |
|---|---|
| `seq` | 等待之后读回的完成序号（本次路径的栅栏 CPU 值）；作业完成时等于轮次 |
| `data` | 数据页 `[D]` 的值；正常时等于已完成的作业数 |
| `wait_ms` | 每轮中作业从提交到完成的毫秒数；GPU 在空闲中断了电时包含温重启的耗时 |
| `errors` | 截至打印这一行时判为 `FAIL` 的轮数（累计，含该行自己） |
| `note` | 只在 `FAIL` 行出现，逗号分隔：`create_event gle=<n>`、`submit api=<接口> nt=0x<hex>`、`wait_from_cpu nt=0x<hex>`、`fence_timeout value=<n> waited_ms=<n>`、`seq_went_back from=<n> to=<n>`、`data_read`、`data_mismatch want=<n>` |

- 等待上限是 `-Timeout`（缺省 5000 ms）。超时那一轮判 `FAIL`；作业之后才完成时下一轮的 `data` 与已完成数对不上，同样判 `FAIL`。
- 退出码：0 = 每轮都 `PASS`；1 = 有一轮 `FAIL`（含链在前置步骤就失败）；2 = 用法错。没有本驱动的适配器时一轮都不运行，末行 `RESULT pass=0 fail=0 exit=0 note=adapter=none: nothing was submitted`。
- `-DryRun`：走完前置步骤，停在 `step=dryrun_stop`，不提交；末行 `RESULT pass=0 fail=0 exit=0 note=dry run: plan only, nothing submitted`。
- 不画任何画面，只有文字输出；符合测试画面不得闪烁的要求。

## escmatrix（逐码只读探针）

`escmatrix` 在本驱动的适配器上建设备，对只读的码逐个发一次参数合法的请求，每码一行记录 DDI 返回值（`nt=`）与信封 status（`status=`）。宿主与来宾各运行一次，两份记录对照；预期结果表由 `escape-policy` 小模块的 `testing.md` 给。本子命令只记录，不判 PASS/FAIL。

```
kmtprobe-arm64.exe escmatrix [-Adapter <luid-hex>]
```

发的码：

| 码 | 名字 | 权限 | 私有数据 |
|---|---|---|---|
| `0x800` | `GET_STATE` | 管理级 | 无入参 |
| `0xE00` | `LOOPBACK` | 公开级 | 16 B 回环载荷 |
| `0xE01` | `DIAG_COUNTERS` | 渲染级 | 无入参 |
| `0xE03` | `DISP_STATE` | 公开级 | 无入参 |
| `0xE04` | `DISP_LINK` | 管理级 + Level 2 | 无入参 |
| `0xE08` | `VIDEO_STATE` | 公开级、带来宾属性 | 无入参 |
| `0xC00` | `PANTHOR_DEV_QUERY` | 渲染级 | `type=GPU_INFO`、只查询大小 |
| `0xC04` | `VM_GET_STATE` | 渲染级 | `vm_id=0` |
| `0xC40` | `VERSION` | 渲染级 | 无入参 |
| `0xC80` | `DEVICE_INFO` | 渲染级 | 无入参 |
| `0xC0B` + `0xC0C` | tiler heap 建与毁 | 渲染级 | 成对发：建（`vm_id` 0、2×2 MiB、max 4）后马上毁 |

再发一个码表外的 `0xD00` 与一次带 `DriverKnownEscape` 标志（`0x40`）的 `0xE00`，两行的 `note=` 分别是 `code outside the table` 与 `driver_known_escape=1`，后者供安全虚拟机的基线对照。写寄存器（`0x802`、`0x803`）、写物理内存（`0x812`）、电源、复位、`ENGINE_CTL`、`DISP_RESUME`、`DISP_HDCP` 一律不发。

输出格式（数值等开发板上的读数）：

```
ESC code=0x800 name=GET_STATE nt=0x00000000 status=0x00000000
ESC code=0xD00 name=none nt=0xC0000010 status=0x00000000 note=code outside the table
RESULT pass=0 fail=0 skip=1 exit=0 codes=14
```

- 每码一行 `ESC`，末行 `RESULT pass=0 fail=0 skip=1 exit=0 codes=<n>`：不判 PASS，`codes=` 是记下结果的码数。上板判据用 `probe-result` 判它时要写 `AllowZeroPass`。
- 管理级的 `0x800`、`0xE04` 非管理员运行时信封返回 `EACCES`，同样是记录。
- 没有本驱动的适配器时输出一行 `ESC note=no RK3588/Mali render adapter: ...`、末行 `RESULT pass=0 fail=1 skip=0 exit=1 codes=0`、退出码 1：判据输入缺一份，不按"无适配器跳过"处理。申请请求缓冲失败时该行写 `note=out of memory` 并计入 `fail`。

### link（0xE04 DISP_LINK 的两种出参长度，与 escmatrix 并列的子命令）

`link` 按共享头 `driver/rk3588gpu_wddm.h` 第 16b 节的两档出参容量读两次 0xE04，并核对返回的块头：容量 272～391 B 时驱动只写第 1 版（`rkgpu_disp_link`，块头 `Size = 272`、`Version = 1`，逐字节与加入第 2 版之前相同）；容量不小于 392 B 时写第 2 版（`rkgpu_disp_link2`，块头 `Size = 392`、`Version = 2`，前 272 B 之后接 `rkgpu_disp_diag_tgt Tgt[3]`，目标 0、1、2 各 40 B）。与 `gpudiag link -OutLen 272|392` 同一组判据，两个工具各用自己的写法。

```
kmtprobe-arm64.exe link [272] [392] [-Adapter <luid-hex>]
```

位置参数是要的出参容量，只认 272 与 392，可给一档或两档（一次跑两种长度，按给的次序）。不给时缺省一档 = 自动：先要 392，驱动只回 272 时按第 1 版判 PASS 并注一行（旧包没有诊断段）。管理级 + Level 2，要 elevated 管理员。

每档一行 `LINK PASS`，第 2 版再多三行 `LINK target=`：

```
LINK PASS out_len=272 size=272 version=1 gpu_display=1 port_mask=0x03 lit=1/1 pixel_khz=148500/594000 char_khz=148500/594000 targets=0 ms=3
LINK PASS out_len=392 size=392 version=2 gpu_display=1 port_mask=0x03 lit=1/1 pixel_khz=148500/594000 char_khz=148500/594000 targets=3 ms=4
LINK target=0 connectivity=1 topology=1 link=1 modeset=1 monitor=2 scanout=1 error=1 bandwidth=5 crc=4 substatus=0x0
LINK target=1 connectivity=2 topology=1 link=2 modeset=2 monitor=1 scanout=2 error=1 bandwidth=1 crc=2 substatus=0x0
LINK target=2 connectivity=1 topology=1 link=1 modeset=1 monitor=2 scanout=1 error=1 bandwidth=5 crc=4 substatus=0x4
RESULT pass=2 fail=0 skip=0 exit=0
```

判据（每档都判，逐条都要对上）：

| 档 | 期望 |
|---|---|
| `link 272` | `size=272`、`version=1`、驱动回写的 `args_size` = 272、`targets=0`（这一档**没有** `LINK target=` 行，第 2 版的三个诊断段不存在） |
| `link 392` | `size=392`、`version=2`、回写的 `args_size` = 392、`targets=3`，三行 `LINK target=0/1/2` 齐全 |
| `link`（不给长度） | 同 392 那档；驱动只回第 1 版时也是 PASS，另打一行 `LINK INFO … note=the driver answered version 1`，此时按第 1 版的判据看 |
| 两档的两个口读数 | `lit=` / `pixel_khz=` / `char_khz=` 与 `gpudiag link` 同一时刻的两行相同（`reg_age_ms`、`err_age_ms` 那类会随时间变的格不在本行里） |

不符时一行一项 `{对象, 字段, 期望/实际}`，该档计 FAIL、退出码 1：

```
LINK FAIL out_len=272 obj=rkgpu_disp_link field=Version want=1 got=2 note=out_len 272 B asks for version 1; …
LINK FAIL out_len=272 obj=rkgpu_esc_hdr field=args_size want=272 got=392
```

块头两版都不是（例如 `Size = 272` 配 `Version = 2`）时打 `obj=rkgpu_disp_link field=Size|Version want=272/1 or 392/2 got=…`。DDI 没收、信封 status 非 0（含非管理员的 `EACCES`）、信封字段不符各有一行 `LINK FAIL`。`link` 的用法错（长度既不是 272 也不是 392、给了三档以上）按退出码 2 结束、不打 `RESULT` 行。

## bstor（共享后备存储的 16 字节往返）

`bstor` 建一块 64 KiB、段 1、共享、私有数据带 `RKG_ALLOC_PRIV_F_SHARE_KMD` 与随机 `Label` 的分配，用 `D3DKMTLock2` 取用户态地址，然后经诊断类 Escape `0x816` 读写这块分配的后备存储（判定与 DDI 的契约见[共享后备存储 › reference.md](../../../kmd/memory/shared-backing-store/reference.md)，上板步骤与判据见同目录的 [testing.md](../../../kmd/memory/shared-backing-store/testing.md)）。

```
kmtprobe-arm64.exe bstor [-Adapter <luid-hex>]
```

步骤与判据：

| 行（前缀 `bstor:`） | 判据 |
|---|---|
| `caps ok caps=0x… share_backing_store=1` | `QAI(UMDRIVERPRIVATE)` 的 `rkgpu_version.caps` 带 `RKGPU_CAP_SHARE_BACKING_STORE`（bit 7） |
| `create ok bytes=65536 … flags=0x0080` | `CreateAllocation2`（`Flags.CreateResource` 与 `CreateShared` 同时置位）接受带新位的共享分配 |
| `fill ok cpu_va=… bytes=16` | `Lock2` 给出 CPU 视图（`cpu_va`），图样 A 写成功 |
| `read_back ok found=1` | 0x816 的 `Flags` 0 读回的 16 字节等于图样 A |
| `write_through ok found=1` | 0x816 的 `Flags` bit0 先写图样 B 再读，读回 B |
| `user_view ok match=1` | 用户态地址处也读到 B |
| `offset_guard ok offset=65528` | `Offset` + 16 越过分配末尾，信封 `status` = `STATUS_INVALID_PARAMETER` |
| `unknown_label ok found=0` | 换一个不存在的 `Label`，`Found` = 0、信封成功 |
| `unlock` / `destroy ok halloc=0x… hres=0x… flags=0x3` / `after_destroy ok found=0` | 分配建时带资源，销毁一步调 `D3DKMTDestroyAllocation2` 时传建分配回填的资源句柄 `hResource`、不给分配列表，分配随资源一起销毁（只给分配句柄时运行时回 `STATUS_INVALID_PARAMETER`）；销毁之后原 `Label` 找不到。`destroy` 一行的 `hres` 是资源句柄，`flags` 是 `D3DDDICB_DESTROYALLOCATION2FLAGS` 的值 |

- 销毁一步置 `AssumeNotInUse` 与 `SynchronousDestroy`（`flags=0x3`）。`Flags` 为 0 时系统推迟销毁，调用返回时驱动还没有收到 `DestroyAllocation`，紧接着的查询仍找得到原 `Label`。本探针没有提交命令，不必等排队的命令。系统规则见[共享后备存储 › platform.md](../../../kmd/memory/shared-backing-store/platform.md) 的"生命周期"一节。

- 末行 `RESULT pass=<n> fail=<f> skip=0 exit=<退出码>`（`FAIL` 行计入 `fail`），退出码 0 = 全部步骤通过。
- 适配器没有 `RKGPU_CAP_SHARE_BACKING_STORE` 时，建分配预期被拒：打一行 `SKIP: share backing store not enabled (caps 0x…)`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0；电脑上没有本驱动的适配器时同样结束，`SKIP` 一行是 `SKIP: no rk3588gpu adapter (nothing to test)`。
- 需要管理员（管理级码）与 Level 2；不画任何画面，只有文字输出。退出码同其它子命令：0 = 无 FAIL，1 = 有 FAIL。

## miracast（每个适配器的 Miracast 判定读数）

`miracast` 对每个适配器查询系统给的 Miracast 驱动类型与配套驱动名，每个适配器一行 `MIRACAST`。它不依赖无线网卡。

```
kmtprobe-arm64.exe miracast [-All] [-Want <NOT_SUPPORTED|IHV|MS>]
```

- 不带 `-Want` 时只读、只记录：两个查询的 NTSTATUS 原样输出，不判 PASS 与 FAIL，末行恒为 `RESULT pass=0 fail=0 skip=1 exit=0`、退出码 0；没有适配器时同样结束。
- 带 `-Want` 时另判本驱动那一行（`ours=1`）：类型与期望相符记一项通过；不符时写一行 `ERR kmtprobe case=miracast …`（带开关 `PostComp` 的读数）并记 FAIL，退出码 1；没有本驱动的适配器时写一行 `ENV kmtprobe case=miracast …`，整次记跳过，退出码 0。取值只认 `NOT_SUPPORTED`、`IHV`、`MS`，写错或配在别的子命令上是用法错，退出 2。
- `-All` 把 compute-only 与 display-only 的适配器也列进来。

输出行与判读见[系统 Miracast 栈的读数工具的参考](../../../display/miracast/inbox-stack/reference.md)。

## pfn（周期帧通知的间隔与提前量）

`pfn` 测周期帧通知（周期监控栅栏）的到达间隔，以及每个通知比垂直同步早多少。它建一个 `D3DDDI_PERIODIC_MONITORED_FENCE` 同步对象，由驱动在 `DxgkDdiCreatePeriodicFrameNotification` 里换成行标志中断；再从用户态同时等通知与等垂直同步，比较两者的到达时刻。

```
kmtprobe-arm64.exe pfn [-Target <0|1|2>] [-Time <100ns>] [-Frames <n>] [-Source <0|1|2>]
```

- `-Target`：视频呈现目标，缺省 0。目标 0 是第一个 HDMI 口，目标 1 是第二个 HDMI 口。只对接着显示器、有活动路径的目标测得出结果。
- `-Time`：垂直同步之前的提前量，单位 100 ns，缺省 20000（2 ms）。上限 10000000（1 s）。
- `-Frames`：等多少次通知，缺省 120，上限 6000。60 Hz 下 120 次约 2 秒。
- `-Source`：等垂直同步用的源号，覆盖从显示配置查到的源号。只用于目标没有活动路径或查询失败时的排查；给了它时，输出里有一行写明查到的源号（或没有路径）与覆盖后的值。
- 自成一步。`-Time`、`-Frames` 只有给 `pfn` 时才接受，`-Target`、`-Source` 只有给 `pfn` 与 `scanline` 时才接受，别的子命令带它们按用法错处理（退出码 2）。不开窗口、不画任何东西。
- 复制拓扑（一个源接几个目标）下，系统在调驱动之前就以 `0xC000000D` 拒绝给共用源的目标建周期监控栅栏：开发板实测目标 1、0 同接源 0 时目标 1 建成、目标 0 被拒，驱动的 `disp.pfn: counts target 0` 一行 `created 0`、`rejected 0`。这时探针打一行 `pfn: target <t> shares source <s> with target <u> (clone): create 0xC000000D …` 与一行 `SKIP: target <t> shares source …`，按 SKIP 结束（退出码 0），不计失败。要测这个目标，先把桌面切成扩展（`display-topo.ps1 -Mode extend`）。
- 要在交互会话（会话 1，即桌面所在的会话）里运行。经 ssh 运行时探针在会话 0，`QueryDisplayConfig` 可能拒绝（`ERROR_ACCESS_DENIED`）或看不到桌面会话的路径，因为显示配置按会话各自一份，会话 0 没有桌面 [推断]；这时输出的会话号是 0，可用 `-Source <n>` 指定源号排查。

做法：

1. 查目标接哪个源：`GetDisplayConfigBufferSizes` 与 `QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS)` 取当前的活动路径，按适配器 LUID 与 `targetInfo.id` 找路径，取 `sourceInfo.id` 与目标模式的有效行数、总行数和刷新率。驱动的源与目标不一定同号：只接第二个口时拓扑是源 0 接目标 1。显示配置按会话各自一份，输出写明探针所在的会话号。
2. 目标没有活动路径、又没给 `-Source` 时，打 `SKIP` 行并退出 0，不建栅栏。此时系统在调驱动之前就拒绝建栅栏（dxgkrnl 把目标映射到源，映射不到即回 `0xC000000D`），这一结果不反映驱动，接线恢复后再测该目标。查询本身失败、又没给 `-Source` 时判失败，写出返回码与原因。
3. 建周期监控栅栏：设备句柄用来等栅栏，`hAdapter`、`VidPnTargetId` 与 `Time` 交给系统，出参是两个栅栏值的地址（只读的 CPU 地址与 GPU 地址），一行 `pfn: create ok` 打印它们。
4. 栅栏值由系统写，每次通知写入该源的帧号（垂直同步计数加 0、1 或 2），不从 0 开始，也不是每次加 1，见 [dxgkrnl 的周期监控栅栏的值](../../../external/dxgkrnl/flip-vsync.md#周期监控栅栏的值)。探针因此在建好栅栏之后从 CPU 地址读一次当前值作基值，第一次等"基值 + 1"，之后每次等"前一次醒来读到的值 + 1"，第 i 次醒来对应第 i 次通知。每次醒来再读一次当前值。
5. 一个线程按第 4 步 `D3DKMTWaitForSynchronizationObjectFromCpu`，每次收到通知记 QPC；另一个线程同时 `D3DKMTWaitForVerticalBlankEvent2`（第 1 步查到的源号作 `VidPnSourceId`）记 QPC。
6. 间隔取相邻两次到达的 QPC 差；提前量取每个通知之后第一次垂直同步的 QPC 减去该通知的 QPC，因此落在 `[0, 一个垂直同步周期)` 内。两个等待都限时：栅栏一次最多等 10 秒，垂直同步线程收尾最多等 180 秒。等不到时写原因并判失败，不无限等。线程还停在调用里时，探针直接结束进程，不拆设备。
7. 再试一次 `Time` 为两帧（`333334`，60 Hz 下两帧），这一行只记录返回码，不进判据。系统拿 `Time` 与源模式的一帧时长比，超过即回 `0xC000000D`，不调驱动。开发板实测：返回 `0xC000000D`，内核日志没有 `disp.pfn: create` 行，停设备时的计数行 `rejected 0`。

输出行：

```
pfn: display config session 1: 1 active path(s) on all adapters, 1 on this adapter (targets 1)
pfn: target 1 source 0 active 1080 total 1125 refresh 60/1 (QueryDisplayConfig)
pfn: create ok target=1 time=20000 handle=0x40000200 cpu=0000022378F50000 gpu=0x800000000000
pfn: fence base 0
pfn target 1 time 20000: create 0x00000000, signals 120, interval mean 16683.3 us min 16650.0 us max 16720.0 us, lead to vblank mean 2005.2 us min 1900.1 us max 2100.4 us (expect 2000 us)
pfn: vblank source 0 signals 120 interval mean 16683.4 us min 16650.0 us max 16720.0 us
pfn: fence values base 0 first 5321 last 5440 wakes 120 max step 1
```

- 上面的数值是示意，不是实测。
- `refresh` 是目标模式的 `vSyncFreq`，原样写分子与分母。
- `fence values`：`base` 是建好之后读到的值，`first`、`last` 是第一次与最后一次醒来读到的值，`wakes` 是醒来次数，`max step` 是相邻两次醒来读数之差的最大值。`max step` 为 1 表示每帧一次通知；大于 1 表示其间有帧没有通知，或等待线程遗漏了一次。这一行只记录，不进判据。
- 没有活动路径的目标，打一行 `SKIP: target <t> has no active path (QueryDisplayConfig: <n> active path(s) on this adapter, targets <列表>)`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。`<列表>` 是本适配器活动路径的目标号，逗号分隔，没有时写 `none`。复制拓扑下共用源的目标同样以这一末行结束。
- 给了 `-Source` 时多一行 `pfn: -Source <s> overrides the source (QueryDisplayConfig: source <n>)`；查不到路径时括号里是 `target <t> has no active path`，查询失败时是 `QueryDisplayConfig failed, rc=<n>`。

| 项 | 判据 | 不成立时写什么 |
|---|---|---|
| 查源 | `QueryDisplayConfig` 返回 0 | `pfn: QueryDisplayConfig FAIL rc=<n> (<名字与原因>) session=<s> target=<t> …`；没给 `-Source` 时后面几项不做，记一次 FAIL |
| 建栅栏 | 返回 `0x00000000` | `pfn target <t> time <T>: create 0x<nt> (…)`，后面几项不判，记一次 FAIL |
| 栅栏地址 | 系统给出 CPU 地址 | `pfn: FAIL step=fence_base cpu=NULL …`，不等待 |
| 通知数 | 等于 `-Frames` | `pfn: signals FAIL got=… want=…` |
| 平均间隔 | 通知与垂直同步的平均间隔相差不超过 1% | `pfn: interval FAIL fence_mean=… vblank_mean=… diff=…%` |
| 平均提前量 | 与 `-Time` 相差不超过 500 µs | `pfn: lead FAIL mean=… expect=… diff=… us` |

- 1% 与 500 µs 是本探针的取值：周期通知按行标志中断产生，垂直同步按场中断产生，同一帧里两者的间隔应当一致；提前量的精度受中断到用户态的唤醒延迟影响，因此留 500 µs。上板实测之后按实测值修正本节。
- 末行 `RESULT pass=<n> fail=<n> skip=0 exit=<退出码>`：`pass` 是建栅栏、通知数、平均间隔、平均提前量四项里通过的数量（最多 4），有失败项时 `fail` 为非 0、退出码 1。
- 没有识别到本项目的适配器时打 `SKIP: no rk3588gpu adapter (nothing to test)`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。

## scanline（扫描行查询的范围、消隐与单调）

`scanline` 经 `D3DKMTGetScanLine` 在每个活动目标的源上连续取扫描行，判行号的范围、消隐标记与单调。系统桌面不调扫描行查询，本探针给驱动的 `DxgkDdiGetScanLine` 一个调用方：驱动在每个口第一次成功查询时写一行 `disp.flip: scanline: …` 日志，判据见[扫描行查询的测试](../../../display/scanout/scanline/testing.md)。

```
kmtprobe-arm64.exe scanline [-Target <0|1|2>] [-Source <0|1|2>] [-Samples <n>]
```

- `-Target`：只测这一个视频呈现目标。不给时测本适配器的每条活动路径。
- `-Source`：取样用的源号，覆盖从显示配置查到的源号，必须与 `-Target` 一起给（不给 `-Target` 时各目标的源号不同，一个值不能覆盖多个目标）。只用于目标没有活动路径或查询失败时的排查：此时没有目标模式，`range`、`vblank`、`monotonic` 三项写 `NOTJUDGED`，不计入通过或失败。
- `-Samples`：每个目标取样多少次，缺省 400，上限 20000。400 次约 100 ms，60 Hz 下约 6 帧。`-Samples` 只有给 `hwcnt` 与 `scanline` 时才接受。
- 要在交互会话（会话 1）里运行，原因同 `pfn` 一节：会话 0 里 `QueryDisplayConfig` 可能拒绝或看不到桌面会话的路径。会话号写在 `scanline: display config session <s>` 一行、查询失败行与 `SKIP` 行里。
- 只读：不发 Escape，不开窗口，不画任何东西。

做法：

1. 按 `pfn` 一节第 1 步的做法查显示配置，取本适配器的活动目标列表；对每个要测的目标取源号、有效行数 `H`、总行数 `T` 与刷新率。
2. 在该源上调 `D3DKMTGetScanLine`（`hAdapter` 为打开的适配器，`VidPnSourceId` 为源号），每次记调用返回后的 QPC、返回码、`ScanLine` 与 `InVerticalBlank`。两次之间按 QPC 自旋约 250 µs，不用 `Sleep`：`Sleep` 的粒度在 1 ms 以上，大于一个消隐期（1080p60 约 667 µs），会整段跳过消隐。第一次返回非 0 即停止取样。
3. 复制拓扑时几个目标接在同一个源上，而 `D3DKMT_GETSCANLINE` 只带源号，不带目标号 [SDK: shared/d3dkmthk.h:4544]：系统把查询转给其中一个目标，探针指定不了是哪一个。因此一个源只取样一次，并按读数判定它属于哪个目标：取第一次消隐取样的行号，它等于哪个目标的 `H` − 1，读数就按那个目标的时序判，`TEST` 行写那个目标号。没有消隐取样、或与哪个目标都不符时，按列表里排在前面的目标判。几个目标的 `H` 相同时分不出，同样取排在前面的一个。同一个源的其余目标不取样，不计通过或失败。
4. 按下表判定。消隐期 = (`T` − `H`) ÷ `T` × 帧长，帧长由刷新率计算。

| 项 | 判据 | 输出（每项一行 `TEST scanline.t<t>.<项> PASS\|FAIL …`） |
|---|---|---|
| `calls` | 全部返回 0 | 失败时写第一次失败的序号与 `nt`，以及该返回码在本驱动里的含义；其余四项不判 |
| `range` | 全部 `ScanLine` < `H` | `min`、`max`、`active` |
| `vblank` | 至少一次 `InVerticalBlank` 为真，且为真时 `ScanLine` 都等于 `H` − 1 | 为真的次数；不符时写第一次不符的序号与读数 |
| `monotonic` | 相邻两次非消隐取样之间行号减小，只允许发生在其间有消隐取样、或两次相隔不短于一个消隐期时 | 回绕次数与消隐期；不符时写不符的次数与第一对读数（两次的行号与相隔微秒数） |
| `wraps` | 相邻两次取样后一次的行号更小，至少一次 | 回绕次数；为 0 说明行号没有在走 |

- "消隐时报最后一个有效行"是本驱动的约定，不是系统的规定：系统要求的行号在有效区内，本驱动在消隐期间报 `H` − 1 并置 `InVerticalBlank`。`vblank` 一项按这一约定判，输出里写明 `driver convention`。
- 行速只记录：同一帧有效区内相邻两次取样的行号差之和除以时长之和，与按 `T` × 刷新率计算的期望值相比，写比值。门槛没有出处，不判。
- 判定没有数值门槛：五项都是范围与次序的判断，消隐期由显示配置的时序计算。

输出行：

```
scanline: display config session 1: 1 active path(s) on all adapters, 1 on this adapter (targets 1)
scanline: target 1 source 0 active 1080 total 1125 refresh 60/1 (QueryDisplayConfig)
scanline: target 1 source 0 samples 400 span 104210.3 us (spin 250 us between calls)
TEST scanline.t1.calls PASS calls=400 nt=0x00000000
TEST scanline.t1.range PASS min=0 max=1079 active=1080
TEST scanline.t1.vblank PASS in_vblank=14 line=1079 (the last active line in vertical blank is a driver convention)
TEST scanline.t1.monotonic PASS wraps=6 vblank_period=666.7 us
TEST scanline.t1.wraps PASS wraps=6
scanline: target 1 rate 0.06748 lines/us expect 0.06750 (total 1125 x refresh 60/1) ratio 1.000 (recorded only)
RESULT pass=5 fail=0 skip=0 exit=0
```

- 上面的数值是示意，不是实测。
- 复制拓扑时多出两行，`TEST` 行只有读数所属的那个目标的一组：

  ```
  scanline: source 0 feeds targets 1,0 (clone): D3DKMTGetScanLine names a source and the system picks the target; the samples are judged as target 1 (line 1079 in vertical blank = its active 1080 - 1)
  scanline: target 0 shares source 0 with a target sampled above (clone): not sampled again, D3DKMTGetScanLine cannot name the target
  ```

  第一行在该源取样之后、`samples` 行之前；无法判定时句尾改为 `line <n> in vertical blank matches the active height of none of them, judged as target <t>` 或 `no sample in vertical blank to tell which, judged as target <t>`。开发板实测：复制拓扑、源 0 接目标 1（1920×1080）与目标 0（3840×2160）时，源 0 的读数是目标 1 的（最大行号 1079，行速 0.0675 行/µs，等于 1125 行 × 60 Hz）。
- 末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<退出码>`：`pass` 是取样过的各源五项里通过的总数（一个源最多 5；扩展拓扑时一个目标一个源），`NOTJUDGED` 的项不计入；有失败项时退出码 1。
- 给了 `-Target`、该目标没有活动路径时，打一行 `SKIP: target <t> has no active path (QueryDisplayConfig: <n> active path(s) on this adapter, targets <列表>, session <s>)`，不调 `D3DKMTGetScanLine`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。不给 `-Target`、本适配器没有一条活动路径时，打一行 `SKIP: no target has an active path (…)`，末行与退出码相同。
- 查询失败、又没给 `-Source` 时判失败：`scanline: QueryDisplayConfig FAIL rc=<n> (<名字与原因>) session=<s> …`，末行 `RESULT pass=0 fail=1 skip=0 exit=1`。
- 没有识别到本项目的适配器时打 `SKIP: no rk3588gpu adapter (nothing to test)`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.737 | `features`：13 行都在，末行 `RESULT PASS`；3 号 `KMD_SIGNAL_CPU_EVENT` 与 5 号 `SHARE_BACKING_STORE_WITH_KMD` 都是 `version=1 enabled=1 known=1 drv=1 cfg=1 raw=0x001F`，与内核日志的 `feature: … os enabled 1` 行一致 |
| 2026-11-26 | 30.0.1126.737 | `bstor`：末行 `RESULT pass=10 fail=1`。`caps=0xE0`，建分配到 `unlock` 各步 `ok`；`destroy` 一步返回 `0xC000000D(INVALID_PARAMETER)`，`after_destroy` 没有运行。原因：分配建立时带资源，探针按分配句柄销毁这一分配，系统拒绝；探针的销毁调用待改 |
| 2026-11-26 | 30.0.1126.737 | `cpuevent`：末行 `RESULT pass=10 fail=0`，`reset` 一行为 `reset skipped` |
| 2026-11-26 | 30.0.1126.737 | `cpuevent -reset`：运行两次，各 `RESULT pass=11 fail=0`；复位一行 `reset ok status=0x00000000(OK) engine_state=1 hw_state=3 reason=7`，桌面停顿、不闪烁 |
| 2026-11-26 | 30.0.1126.737 | `escmatrix`：末行 `RESULT escmatrix codes=14`；码表内 12 行都是 `nt=0x00000000 status=0x00000000`；`0xD00` 为 `nt=0xC0000010`，带 `DriverKnownEscape` 的 `0xE00` 为 `nt=0xC000000D` |
| 2026-11-27 | 30.0.1127.1549 | `bstor`：末行 `RESULT pass=11 fail=1`。`destroy ok … hres=0x40000200` 之后 `after_destroy FAIL … found=1`：销毁时 `Flags` 为 0，系统推迟销毁，驱动在查询之后、设备销毁之时才收到 `DestroyAllocation`。探针的销毁现已改为同步销毁 |
| 2026-11-28 | 30.0.1128.908 | `bstor`：末行 `RESULT pass=12 fail=0`，`after_destroy ok … found=0`，内核日志 `destroy 1 allocation(s) with DestroyResource`，在 `destroy device` 之前；上一行推迟销毁的问题不再出现 |

## 运行方法

1. 编译：

   ```
   pwsh -NoProfile -File tools\build-kmtprobe.ps1
   ```

   结果：`BUILD-KMTPROBE: OK`，arm64 与 x64 各 0 警告。

2. 板上运行（管理员 pwsh 7）。MCDM 变体加 `-All`，否则枚举看不到 compute-only 适配器。

   ```
   kmtprobe-arm64.exe enum -All
   ```

3. 看末行。结果：`RESULT pass=<n> fail=0 skip=<n> exit=0`，`pass` 不少于 1；没认出本项目的适配器时是 `RESULT pass=0 fail=0 skip=1 exit=0`。

4. 电脑上核形态与识别判据（不需要开发板）：`shapetest` 直接调用生产函数 `ShapeBad`、`IdentifyAdapter` 和 `IsRenderPick`。9 条形态测试打 `SHAPE-<nn> PASS|FAIL`，15 条识别测试打 `IDENTITY-<nn> PASS|FAIL`。末行 `fail=0`、`exit=0` 表示全部符合预期。测试只输出文本，不创建窗口（`CmdShapeTest`）。

   ```
   out\kmtprobe\kmtprobe-x64.exe shapetest
   ```

   识别输入包括板上的 GPU、虚拟适配器和 WARP 原值。另测虚拟适配器不返回 magic 时的描述匹配、旧显示驱动的适配器、类型查询失败、私有查询失败、零类型值，以及 INF 现行的设备描述 `RK3588 GPU`（应答头与描述匹配两种认法）。虚拟适配器不得成为自动选择对象，GPU 与旧 HDMI 适配器的行为不变。

## 本目录的文件

- `README.md`：本文件。
