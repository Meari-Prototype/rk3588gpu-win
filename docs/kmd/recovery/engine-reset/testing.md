# 单引擎复位的测试

本文写单引擎复位的单元测试、开发板判据与验证记录。做法见 [design.md](design.md)。

## 1. 主机单测

判定写成不含内核头的纯函数 `driver/engreset_calc.c`，由驱动与主机单测共编。用例在 `test/hosttest_core.c` 的单引擎复位组。

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：`hosttest_core: … ok, 0 FAIL`、`SELFTEST-CORE: PASS`，其中本组 65 条。

两次挂起相隔很近时仍走单引擎复位（不设最小间隔）不在纯函数里：判定已不看时间。它由 kshim 的状态机用例覆盖，与驱动整份链接、用虚拟时钟输入开发板实测的两次挂起间隔，用例与判据见[故障检测的测试](../fault-detection/testing.md#1.%20单元测试)：

```
pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched
```

结果：`SELFTEST-KSHIM: PASS (…)`。

同一个程序里另有 `slow-reset-persist-not-under-ctllock`：`Parameters\LiveLog` 置 1 之后逐条核对慢复位持 `CtlLock` 期间没有同步写穿（每次同步落盘都会试开写穿文件，`kmd_stub.c` 的 `ZwCreateFile` 桩按"当前线程持不持这把锁"分档计数），锁内只有 `GpuLogPersistAsync`。落盘时机见 [design.md](design.md#复位路径的落盘时机)。

纯函数也要能过内核态编译：

```
pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\engreset_calc.c
```

结果：`RESULT: OK (1 file(s), /kernel ARM64 /W4 /WX)`。

覆盖：

| 项 | 输入 | 期望 |
|---|---|---|
| 板上单上下文挂死轮 | 完成 1997、提交 1998、保留项 `{1998, 组 4112}`、dwm 的组 4097 没有项 | 成功，1998，受害 `{4112}` |
| 板上多上下文挂死轮 | 完成 3341、提交 3342、保留项 `{3342, 组 4116}`，另 5 个组没有项 | 成功，3342，受害 `{4116}` |
| 页错误后挂死 | 完成 5477、提交 5478、保留项 `{5478, 组 4125}` | 成功，5478，受害 `{4125}` |
| 注入故障 | 完成 = 提交 = 3564，判死原因 1 | 返回失败，交整卡复位 |
| 同上未判死 | 完成 = 提交 = 3564 | 成功、没有未完成包，3564，不处理组 |
| fence 回绕 | 完成 `0xFFFFFFFF`、提交 1 | 成功，1；区间含 `0xFFFFFFFF`、0、1，不含 2、`0xFFFFFFFE` |
| 分页包未完成 | 退役表里有分页项，或保留 1 个分页包 | 返回失败，一个组都不终止 |
| 空包项 | 只有空包项 | 成功，没有受害组 |
| 组已销毁 | 项里的组不在在册表里 | 成功，不算受害 |
| 同组多项 | 同组两个渲染项 | 成功，受害组只记一次 |
| 开关关 | 其余条件都满足；另测同时判死 | 返回失败；原因报开关关 |
| 引擎不在 `READY`、整卡 TDR 在进行 | — | 返回失败 |
| 第二次 `ResetEngine` | 同一次 TDR 里的第二次调用、完成 = 提交 = 1998、保留项已空 | 成功、没有未完成包，1998，不处理组 |
| 受害组装不下 | 17 个在册组 | 返回失败，一个都不终止 |
| 在槽但没被挂起的主因组 | 退役表 1 项 `{2229, 组 4116}`，保留表空，完成 2228、提交 2229 | 成功，2229，受害 `{4116}` |
| 刚 ack 的组要不要收尾 | 状态 `TERMINATED` 且本次刚 ack；调用前就 `TERMINATED` / `DEAD`；`ACTIVE`、`SUSPENDED`、`CREATED` | 刚 ack 的要收尾；调用前就 `TERMINATED` / `DEAD` 的不重复收尾 |
| 复位计数 | 返回成功、收尾 1 / 2 组；返回成功、收尾 0 组；`OK_NOTHING`；返回失败 | 只有返回成功且收尾至少一个组时加一 |
| 挂起等待遇到 CS 致命错误 | 挂起超时（`0xC00000B5`、acked 0、组状态 1）且 CS 0 有致命事件（exception `0x4a`）；同上去掉事件位；挂起已确认且有致命事件；事件位在、`Fatal` 字段为 0；只有 CS 故障；多个 CS 同时有致命与故障；坏状态（组已 `TERMINATED`）+ 致命事件 | 第一组与后四组判“按致命错误收尾、不判引擎死”；去掉事件位那组与坏状态那组判“引擎死”；已确认且没有故障走成功路径 |
| 测试钩子的推迟判定 | 未设定；设定后第一个致命错误（组 4099、CSG 2、CS 0，+300 ms）；同一事件差 1 µs / 正好到期限；到期后再来；推迟期间别的组（4100）与同槽新组（4101）的致命错误；挂起检查收走目标（身份不符不消耗） | 未设定与到期的照原路径处理；第一个推迟并记目标与期限；差 1 µs 仍压着、正好到期限处理；一次性只押一个目标，别的组的事件仍然处理；挂起检查收走后状态清空 |

前五行的输入取自开发板：

- 单上下文与多上下文挂死轮、以及“在槽但没被挂起的主因组”：新路径回归与单引擎复位窗口的日志。
- 页错误后挂死：页错误后立即挂死的日志窗口。
- 注入故障：旧路径回归的日志窗口。
- 挂起等待遇到 CS 致命错误：开发板实测 `0xc00000b5 acked 00000000 state 1, 114238 us` 与 `exception 0x4a data 0x0 info 0x800000010050`。

其余各行是设想值。受害组容量取 16（`RKG_ER_MAX_VICTIMS`），理由见 [design.md](design.md#KMD-RCV-ENG-PLAN%20判定与快照)。

开关的取值（没有、0、1、`0xFFFFFFFF`）不是主机单测，判在回归脚本的纯函数 `Get-EngineResetState` 里：没有 = 开、0 = 关、1 与 `0xFFFFFFFF` = 开。驱动侧取缺省的办法是“查询失败不写值”，因此没有这个值、类型不对或读失败时留下缺省 1，非 0 一律归一为 1。脚本只判“是不是 0”（去掉前导 0 后为空即关），不按 `Int32` 转数字。

## 2. 开发板测试

开关开、关时的日志行与判据见 [reference.md](reference.md#5.%20日志行)；回归脚本按开关选判据（没有这个值按开），已接。判据与做法见[回归测试](../../../testing/board/regression/testing.md#开关%20EngineReset%20的判据)。

1. 装驱动包，确认启动行是 `I start device: engine reset 1`。
2. 跑挂死轮，让节点上的作业超过 `TdrDelay`。

   ```
   kmtsmoke -Hang -HoldMs 3000 -Timeout 10000
   ```

   结果：每次挂死出现一次 `W tdr: ResetEngine node 0: done in … us: 1 group(s) terminated, …, firmware kept running`，一行 `I tdr: ResetEngine node 0: fences last completed …`，以及逐组 `W sched: engine-reset group …`；没有整卡 TDR 的 `tdr: ResetFromTimeout` 行。

3. 跑多上下文轮，确认没有出错进程的设备不丢。

   ```
   kmtsmoke -Hang -Contexts 4 -HoldMs 3000
   ```

   结果：3 个组继续跑或正常完成，1 个组被终止；没有 `pre-reset` 行。

4. 注入故障后跑挂死轮，确认升级成整卡复位。

   ```
   gpudiag engine fault 1
   kmtsmoke -Hang -HoldMs 3000
   ```

   结果：`W tdr: ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL (engine faulted (reason 1)): escalate to adapter reset`，随后是整卡复位的 `tdr:` 行。

5. 跑致命错误遇到挂起的用例。

   ```
   kmtsmoke -FatalPreempt
   ```

   结果：`RESULT PASS`，日志有 `CS_FATAL group … deferred by the test hook (300 ms)` 与 `suspend ended … with a pending fatal error on CS 0 …: fatal finish this CSG only`，没有 `ResetEngine`。

6. 写 0 关开关并重启设备，重跑挂死轮。

   结果：启动行 `engine reset 0`，`ResetEngine` 恒返回失败，随后整卡复位。

> 注意：回归判据只数 `W` 级行。同一个失败条件重复出现时驱动写 `D` 级并带次数，`ResetEngine` 的状态行会同时有 `W` 与 `D` 两种。

### 硬件调度下的这两步

开关的缺省是开：`Parameters\HwSch` 缺省 1（`driver/rk3588gpu.inf` 写 1；没有这个值或读不出来时 `driver/feature.c` 的 `RkgHwSchReadSwitch` 也按 1），所以装缺省包时上面第 2～4 步跑在硬件调度下，系统调的是 `ResetHwEngine` 而不是 `ResetEngine`。判据随之分三样：

1. 复位核心（`driver/engreset.c` 的 `RkgEngineResetRun`）由两个 DDI 共用，`tdr: ResetEngine node 0: fences last completed …` 与 `tdr: ResetEngine node 0: done in …` 两行在硬件调度下照样出现，内容也一样。
2. 硬件调度另有 `driver/hwq.c` 的行：汇总行 `W hwq: reset hw engine node 0: <n> group(s) terminated, <m> hw context(s) invalidated, <f> failed; …`；每个被作废的上下文一行 `I hwq: reset hw engine node 0: hw context <指针> (group <组>, <来源>) <原因> -> STATUS_SUCCESS`；作废不成功时写 `… not invalidated: …`、`… invalidate failed … (collateral <c>) -> 0x…; escalate to adapter reset` 或（回调表里没有这个回调时）一行 `E`。上下文作废之后系统把被作废上下文所在的设备标成出错、不再向它提交，所以 `kmtsmoke -Hang` 不会以 0 退出：本片不判它的退出码与 `RESULT`，应用侧的结果（设备移除、栅栏饱和）由 `hws-reset` 判。复位核心失败时（开关 `EngineReset` = 0 的注入、引擎判死、分页未完成、快照超容量、连续答"没有未完成包"到上限）系统改走整卡复位，被驱动的作业超时杀掉的组仍在失败返回之前逐个作废：整卡复位之后不会再来一次 `ResetHwEngine`，不在这时作废就只有一个上下文拿到 `device_reset`（`DSP-SCAN-HWFQ:tdr-order` 的两个应用，见该单的读数）。
3. 挂住的组由系统挂起超时终止，还是先被驱动的作业超时（5000 ms）杀掉、系统约 150 ms 之后补作废，两条路都不固定；不论哪一条，作废行的来源字段分别写 `terminated by this ResetHwEngine` 与 `killed earlier by the driver (timeout or job error)`。

第 1、2 条由切片 `KMD-RCV-ENG:hwctx-reset` 判（第 2 步在缺省开关下的写法）：汇总行要求终止了组、作废了上下文、`0 failed`，逐组的作废行报 `STATUS_SUCCESS` 且作废数等于受害数，`invalidate failed`、`escalate to adapter reset` 与 `tdr: ResetFromTimeout` 都要没有，GPU 设备回到问题码 0。前提是这一次加载真的开了硬件调度：切片不写开关（缺省即 1），另按 `kmtsmoke` 自报的 `SMOKE-10 INFO step=chain_path path=hwqueue` 判前提，不是时报 INVALID 而不是 FAIL。这一行的开发板读数（30.26.1212.1450，缺省开关）：`SMOKE-10 INFO step=chain_path path=hwqueue caps_ok=1 HwSchSupported=1 HwSchEnabled=1 HwSchEnabledByDefault=0 raw=0x00000003`。要判软件调度的那几行（`last aborted` 等于 `last submitted`、复位不升级为整卡复位）必须把 `HwSch` 写 0 并重启 GPU 设备，那是切片 `last-aborted`。

### 注入的确认不应答：场景表 S1～S5

开发板实测（包 30.26.1214.1709，`VID-VKV-ENC:cts-encode`）：CSG 5 的 `TERMINATE` 等满 100 ms、重发 20 ms 都不应答 → 判死（原因 2）；复位前的 `RkgSchedPreReset` 把原因 2 与 ping 超时、MCU 页错误并成"固件无响应"，八个槽一个都没发 `TERMINATE`，桌面那几组（4097～4104）一起丢。现在按槽记账（`Eng->CsgAckTimeoutMask`，`group.c` 的 `RkgSchedNoteCsgAckTimeout` 在排原因 2 之前记下没应答的槽）：复位②③ 只跳过记了账的槽，其余槽照常发 `TERMINATE`、按固件确认收尾；没有按槽的账（固件回了坏状态之类）时仍按整个固件无响应处理。

这一现场由注入开关 `Parameters\TermAckDrop` 造（`driver/device.c` 的 `GpuReadTermAckDropSwitch`，缺省 0 = 关）：置上并重启 GPU 设备，本设备启动里第一个发出被丢类型的状态请求的槽把槽号定下来，此后这个槽的确认当没到（`group.c` 的 `RkgTermAckDropHit`，解码在 `RkgTermAckDropDecode`；等确认照常做，只是结论按没到算），杀组路径等满 100 ms、重发 20 ms 之后排复位；复位②③ 用过一次即作废（`Dev->TermAckDropUsed`），之后的 `TERMINATE` 照常确认。与 `TdrSoftResetFail` 同一套开机闸门：值只对「设定之后的那一次设备启动」生效，上一次开机留下的值在本次开机的第一次 `StartDevice` 按 0 处理并写一行 `W`。值 `1` 是旧写法，其余按位：

位域表（槽掩码 / 第几次 / 类型位）、取值与开机闸门见[单引擎复位的对外接口、开关与日志](reference.md)的第 2 节；本文件只写场景与判据。

切片按这张场景表一片一个值（`board-checks.psd1`，每片各自重启一次 GPU 设备），每片一行 `X-T501` 记内核侧结论：

| # | 切片 | 注入值 | 期望内核行 | 期望应用侧 |
|---|---|---|---|---|
| S1 | `x-t501-s1-term` | `0x00010000` | `X-T501 scenario=0x00010000 mask=0x..`（`mask` 只有一位）`kind=term attempt=0 lost≥1 terminated≥1`；`pre-reset (reason 2)` 后缀 `(no terminate on CSG mask 0x..: CSG ack timeout, left to the reset)` | 旁路负载与复位后提交都完成（`desktop_ok=1`、`post_res=0`） |
| S2 | `x-t501-s2-susp` | `0x00020000` | **负片**：注入行 `CSG <n> SUSPEND ack treated as not arrived` 与升级行 `sched: CSG <n> suspend request not acked …: escalated to terminate this CSG` 在场；没有 `X-T501` 行、没有 `pre-reset (reason 2)`、没有 `no terminate: FW unresponsive`（升级的终止照常确认，组离槽、不排复位） | 旁路负载与之后那次提交都完成（`desktop_ok=1`、`post_res=0`） |
| S3 | `x-t501-s3-two` | `0x00012000` | 位 `[15:12]` = 2："头两个真正发 `TERMINATE` 的槽"，与槽号无关（掩码写死槽号在板上不可靠：上一轮 `0x00010003` 在包 30.26.1215.1226 上一次都没命中，见下面的窗口一节）。`mask` 是**两位**，`kind=term attempt=0 lost≥1 terminated≥1`；后缀用同一个 `{mask}` 互校；per-request 注入行至少两条 | 同上 |
| S4 | `x-t501-s4-ping` | 只用 `ENGINE_CTL` op 4 reason 1（不写 `TermAckDrop`：原因 1 一注入调度线程就停，终止根本不发） | `pre-reset (reason 1)` 后缀 `(no terminate: FW unresponsive)`、没有点名掩码的那一句；`X-T501` 若写只记录 | 复位后提交完成（`post_res=0`）；旁路负载随复位带错收尾 |
| S5 | `x-t501-s5-mid` | `0x00010100` | **负片**：`sched: CSG <n> terminate confirmed on retry #1` 在场；没有 `X-T501` 行、没有 `pre-reset (reason 2)`、没有 `no terminate: FW unresponsive`（重发被确认，组离槽、不排复位）。要造"复位途中再超时"须写 `0x00010102`（丢第二次＝重发那次） | 同上 |

每片的步骤骨架相同（照旧切片 `term-ack-drop`）：另起一个 `kmtsmoke`（S2 用 `-Contexts 10 -Submits 2`——十个上下文各提交两次，8 个 CSG 槽装不下，调度器必须换槽，换槽那一支才写下异步的 `RKG_SUSP_SWAP` SUSPEND，`0x00020000` 丢的就是这笔的确认；别的片照旧 `-Submits 8`）→ 3 s 之后前台跑一次普通 `kmtsmoke`（它退出时销毁上下文，被丢的确认当没到 → 判死 → TDR）→ 等 25 s（S4 是整卡复位，等 45 s；两片负片只等 10 s，它们本来就不排复位）→ 再一次普通 `kmtsmoke` → `pnp-check`。三次运行写在同一个 `pwsh` 步骤里，末行是应用侧的一行 `X-T501 scenario=0x… desktop_ok=<0|1> bg_res=0x… post_res=0x…`（`desktop_ok=1` 要两件事同时成立：旁路负载自己打印了一行 `RESULT`（`PASS` 或 `FAIL` 都算，它随复位带错收尾是正常的、不当作失败）并自己退出，且复位之后那次提交的 `RESULT PASS` 与退出码 0；旁路负载打出 `RESULT INFO … note=adapter=none` 说明它根本没提交，判据不算过）。每片判据：

1. 内核侧的 `X-T501` 行：`scenario` 是注入值原样，`mask` 是实际丢过确认的槽，`kind` 是丢过的类型，`lost` / `terminated` / `reset_ms` 由复位②③ 记；每片按上表判 `mask`、`kind`、`attempt` 与 `lost`。
2. `pre-reset` 那行的后缀按**原因**定，不按"发了几个终止"：原因 2 只要有按槽的账就点名掩码（账覆盖全部在槽槽、以及固件不在跑时同理）；`(no terminate: FW unresponsive)` 只给原因 1、6 与没有按槽账的原因 2。
3. 复位之后那次普通 `kmtsmoke` 的 `RESULT` 通过（提交照常完成），GPU 设备问题码 0。
4. 每片另记 `info` 行：注入行、`pre-reset group` 逐组行、`post-reset` 行与三次运行的读数。

**读哪一份日志（30.26.1215.1226 的教训）**：每片目录里有两份内核日志——`restart-on-klog.txt` 是改注册表之后那次设备重启的完整内核日志，`drop-klog.txt` 才是 `drop` 步骤窗口内的过滤日志。开发板上"注入行一行都没有"的三片，注入本身都发生在**重启那一段**，不在 `drop` 窗口里：`s2-susp` 的 8 条 `CSG 0 SUSPEND ack treated as not arrived` 从 `restart-on-klog.txt` 第 5076 行起（0.6 s 后就蓝屏 `0x119 0xa000`）；`s3-two` 只有第 3314 行的 start device 注入行，`value 0x00010003` 的 per-request 行 0 条；`s5-mid` 的 per-request 行在第 6666 行（283.538 s，`CSG 0 TERMINATE ack treated as not arrived (request #1)`，第 6668 行 `terminate confirmed on retry #1`），而步骤到 306 s 才跑。现在两件事一起改：注入在 `StartDevice` 之后 `RKG_TERMACK_ARM_DELAY_MS`（5 s）内不生效（设备重启拆上一次上下文时的那些 `TERMINATE` 不再消耗一次性注入），每片另判 `restart.on:klog` 两格——`rrread`（开关被这一次加载读到）与 `rrdrop`（这一段里没有本片值的 per-request 行）。`rrread` 缺 = 那一片没读到开关（开机闸门或重启时机不对），`rrdrop` 有行 = 注入点又被重启消耗了。

S2 的期望是有前提的：只丢 `SUSPEND` 时，到上限之后按 `RKG_SUSP_DO_ESCALATE` 升级成终止这个 CSG，而那次 `TERMINATE` 不在注入的类型里、照常按固件确认收尾，所以这一片可能根本不排复位、也就没有 `X-T501` 行。切片把那一行当**前提**判（取不到判 INVALID，不判 FAIL），判据落在注入行、升级行与应用侧；板上若要的是"`SUSPEND` 超时也排复位、后缀点名掩码"，值要写成 `0x00030000`（`TERM` 与 `SUSP` 两位）。这一笔 SUSPEND 只有在真的换槽时才出现（换槽那一支写异步请求、不等 ack，`RKG_SUSP_SWAP`），所以旁路负载要开够十个上下文把八个 CSG 槽挤满；一个组自己提交几次不会有并发挂起，注入只会挂着等下一次设备启动被吃掉。S4 的 `ENGINE_CTL` 注入是 `gpudiag engine fault 1`（`op 4` 的 `reason 1`，见[引擎复位参考](reference.md)与 `tools/gpudiag.ps1` 的 `ENGINE_OP_FAULT_INJECT`）；原因 1 是"整个固件不响应"，单引擎复位对判死原因 1 按设计返回失败，系统升级整卡复位。

旧切片 `KMD-RCV-ENG:term-ack-drop`（写 `TermAckDrop` = 1）与 S1 是同一现场，判据和步骤骨架就是上表 S1 那一行，留着作旧写法的回归。

另起的那一个 `kmtsmoke` 的 `RESULT` 行只记录：整卡/单引擎复位会终止引擎上的每一个组，它在途的包本来就随复位带错收尾；它不挂死、跑到末尾这一点由 `BG RESULT …` 这一行记下。

对应的主机用例在 `test/kshim/test_kmd_sched_term.c`（`pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched`）：`pre-reset-csg-ack-one-slot`（槽 5 的固件不确认、其余七槽确认：七个槽收到 `TERMINATE` 并 ack、槽 5 的请求字停在 `START`、那行只点名 `0x20`）、`pre-reset-csg-ack-all-slots`（账是全部槽、固件一个也不确认：一次 `TERMINATE` 都不写，后缀是点名 `0xff` 的那一句）、`pre-reset-csg-ack-no-account`（原因 2 但账为 0：同样一次都不写，后缀是固件无响应）、`term-ack-drop-off` 与 `term-ack-drop-injected`（注入开关本身：开关关时组当场终止离槽；开关开时确认当没到、排原因 2、组留槽，注入用掉之后另一个槽的 `TERMINATE` 照常确认）。前三个用例向反方向验过：把按槽记账那一句换成"原因 2 一律按固件无响应"时，`one-slot` 与 `all-slots` 当场失败（`no-account` 走的就是这个回退，照旧通过）。

## 3. 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-23 | 0.0.1023.940 | 开关开、旧路径：单上下文、多上下文与旁观者三轮通过；多上下文轮的复位终止 0 组、计数多 1、出现 `E vm` 进程销毁行、复位后的抢占请求被丢、`ResetEngine` 状态行数成 2，共 3 步失败 |
| 2026-10-26 | 0.0.1026.1455 | 开关开：回归 79 步 0 失败。单上下文与多上下文轮各一次 `ResetEngine node 0: done`，各终止 1 组；旁观者全通过；注入故障仍然整卡复位，原因 `engine faulted (reason 1)`；没有抢占请求被丢的行 |
| 2026-10-26 | 0.0.1026.2042 | 缺省改为开：启动行 `start device: engine reset 1`。单上下文与多上下文轮各一次单引擎复位、各终止 1 组，旁观者全通过，注入故障仍然整卡复位。`-FatalPreempt` 4 次都没遇到“致命错误遇到挂起”：挂起落在竞争组上，主因组的 `CS_FATAL` 立即被单独终止 |
| 2026-10-26 | 0.0.1026.2302 | 加测试钩子 op 5：`-FatalPreempt` 3 次都 `RESULT FAIL`，`device_alive=0`。阻塞组跑满 2 s 被超时复位后 4 ms 才出现 `engine_ctl: DEFER_FATAL armed 300 ms`：设推迟走 Level 2 Escape，系统等 GPU 空闲才送进驱动；回归只有致命错误遇到挂起这一步失败 |
| 2026-10-26 | 0.0.1026.2328 | 设推迟挪到第一个阻塞组提交之前：`-FatalPreempt` 3 次都 `RESULT PASS`，每次 `CS_FATAL group … deferred by the test hook (300 ms)` 加 `suspend ended … fatal finish this CSG only`，`drained=4 post_ok=1`，dwm 进程号不变，没有 `ResetEngine` 与 `ack timeout`。回归 0 失败。设 `EngineReset` = 0 并重启：`engine reset 0`，回归 0 失败 |

## 4. 未覆盖项

- `TERMINATE` 不被固件 ack 时重发路径上的每一种现场（事件未收走、门铃未被取走、状态域未变）没有各自的板上用例；板上只有注入制造的一类（场景表 S1～S5，`term-ack-drop` 与 `x-t501-s1-term` 是状态域未变）。
- 快照超容量与受害组超容量的分支没有板上用例（在册组最多 8 个）。
- 系统快照本身驱动读不到：驱动的“最后提交”与系统快照是否相等，只能由 `LastAbortedFenceId` 被系统收下、没有升级为整卡复位间接确认（切片 `last-aborted`，见“判据汇总”）。

## 判据汇总

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/engreset_calc.c` `gpu-win:driver/engreset.h` `gpu-win:driver/engreset.c` `gpu-win:driver/ddi_tdr.c` `gpu-win:driver/group.c` `gpu-win:driver/submit.c` `gpu-win:driver/hwq.c` `gpu-win:driver/qai.c` | `—` |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `last-aborted` | 切片 | `KMD-RCV-ENG:last-aborted` | `—` |
| `hwctx-reset` | 切片 | `KMD-RCV-ENG:hwctx-reset` | `—` |
| `term-ack-drop` | 切片 | `KMD-RCV-ENG:term-ack-drop` | `—` |
| `hws-reset` | 切片 | `KMD-RCV-DET:hang-removed-hws` | `—` |

- `unit` 与 `kshim` 即第 1 节的两条命令。
- `last-aborted` 是第 2 节第 2 步在软件调度下的判定：切片的开关段写 `HwSch` = 0 并重启 GPU 设备，组末恢复原值再重启一次。`kmtsmoke -Hang` 挂死之后，每一次终止了组的 `ResetEngine`，快照行的 `last aborted` 都等于同一行的 `last submitted`；没有 `tdr: ResetFromTimeout`，开发板接着跑完一次普通 `kmtsmoke`，GPU 设备问题码 0。系统对账不等时判 0x119 蓝屏，开发板不会走到后面两步。前提与 `KMD-RCV-TDR:softreset-fail-hard-reset` 相同：挂死期间节点 0 上没有别的上下文提交（桌面静止），系统才在 `TdrDelay` 之后调 `ResetEngine`；挂死一步之后电脑侧的 `tools/host/tdr-quiet.ps1` 写一行 `TDR-QUIET tdr=<0|1> maxgap_ms=<n> …`，`tdr=0` 且 `maxgap_ms` 小于 2000 时判 INVALID（读法见 [TDR 的测试](../tdr/testing.md) 第 2 节第 8 步）。12-26 通过的一次读数 `tdr=1 maxgap_ms=2052`。
- `hwctx-reset` 是同一步在硬件调度下的驱动侧判定：不写开关（缺省 `Parameters\HwSch` = 1），前提是 `kmtsmoke` 自报 `step=chain_path path=hwqueue`，否则判 INVALID。判 `hwq: reset hw engine node 0: <n> group(s) terminated, <m> hw context(s) invalidated, 0 failed;`（`n`、`m` 都不为 0）、至少一行逐组的 `hwq: reset hw engine node 0: hw context … (group …) … -> STATUS_SUCCESS`、作废数等于受害数，没有 `invalidate failed`、`escalate to adapter reset` 与 `tdr: ResetFromTimeout`，GPU 设备问题码 0。复位核心的两行（`fences last completed …`、`done in …`）、杀组与进度栅栏暂扣的行只记录。
- `hws-reset` 是同一次挂死在应用侧的结果，在[故障检测](../fault-detection/testing.md)模块：`HwSch` 为一次性打开时 `d3d12probe -hang` 的挂死，判据 `reset` 要求至少两行 `hwq: reset hw engine node 0: … group(s) terminated, <n> hw context(s) invalidated`，`<n>` 不为 0；其余判据是探针的栅栏饱和、设备移除原因与重建设备。逐组的作废行由本文件的 `hwctx-reset` 判，两片不重复。
