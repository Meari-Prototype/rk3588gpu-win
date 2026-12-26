# 超时与单引擎复位的测试

## 单元测试

| 组名 | 覆盖内容 | 条数 | 命令 |
|---|---|---|---|
| `VID-ENG-RST` | 超时判定（只看启动时刻）；每作业软件预算 1.2 秒折成 `KeSetTimer` 的 100 ns 单位（12000000，与看门狗同一换算）；reg032 下限 1.0 秒（`0x23C34600`，编译期断言 Floor < 预算 < TDR 假设 2 s）；复位计划（软复位成功也接着硬复位、失败且允许硬复位、失败且不允许、不允许硬复位时软复位成功即完成）；复位动作清单（六步与次序、每一步只出现一次、页错误只在页错误那一档上报、`decoder error` 一档同样六步含单元复位；引擎 0、1、2 逐引擎逐项与同一张清单相同；页错误的上报排在完成之后）；"要不要上报页错误"（`RkgVidRstPf`：原因是页错误，或本引擎还有等着上报的现场）；六个复位原因的名字与越界；复位期间到达的提交（`RkgVidSubmitPlan` 的三档，含整卡复位一档的复查）、复位第 1 步留不留排着的作业（`RkgVidRstKeepQueued`、`RkgVidRstPurgeJob`）与单元复位失败之后补报留下的作业（`RkgVidRstFailPurgeRest`）；厂商驱动读 `0x380` 的软复位就绪位；开发板实测的作业结束读数（`0x380` = `0x23` 判硬件超时、`0x380` = 0 加组 0 页错误判页错误）；`INT_RAWSTAT` 的偏移；两个引擎的动作清单与节点序、单元号；整卡复位与慢复位对每个引擎的计划（计时器建立过且单元在运行才走复位体，只开编码时引擎 0、1 只清队列、引擎 2 照样复位）与 RestartFromTimeout 的四档（不在运行、失败、已失效、放开）；复位工作项执行期间又来请求时要不要记下（`RkgVidRstNoteAgain`：复位待处理为 1 时并进、不重排）与要不要再排一次（`RkgVidRstRequeue`） | 107 | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-ENG-RST` 失败作业的同步软复位 | `RkgVidFailSoftRst`：开发板实测的码流溢出读数 `0x02C` = `0x00000010` 经编码核的判定得失败、失败位 `0x00000010`，有入口、没有复位在进行时做同步软复位；收尾动作 `RkgVidFailEnd`：软复位成功时只推队列与丢掉残留的状态待处理位，"复位待处理"保持 0、下一帧正常执行（`RUN`），不成功或没有调时置等复位、排复位工作项、下一帧留队等复位（`HOLD`）；`0x11`（完成位加溢出位）与 `0x100`（看门狗，判硬件超时）同样做；没有入口的引擎不做；判定为未结束、完成、页错误与表外值不做；复位待处理、整卡复位、等复位三者的七种非全 0 组合都不做 | 17 | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-ENG-RST` 失败作业后的下一个作业 | 场景：开发板实测的三组失败读数（`0x380` = `0x00000023` 判硬件超时、失败位 `0x20`；`0x00000117` 与 `0x00000010` 判失败、失败位 `0x10`）各走一遍：vdec0 没有同步软复位、置等复位并排复位；下一个提交在复位待处理时留队（`HOLD`，不是 `DEFER`）；错误位一档的复位留下没有启动的队首；六步以放开与推队列结束、单元复位成功时不补报；放开之后启动，复位之后的正常帧按开发板实测的完成读数 `0x00000107` 判完成；对照：单元复位失败时留下的作业按失败补报，系统单引擎复位整队清，整卡复位期间到达的提交仍登记延迟完成，系统单引擎复位失败时复位期间入队的作业同样按失败补报；第 6 步启动的作业在工作项退出之前又失败时再排一次工作项、第 5 步之前到达的请求并进当次执行 | 39 | `pwsh -NoProfile -File test\run-core.ps1` |
| `VID-PLAT-RST vdec1 reset plan` | 引擎 3 的单元复位是否拉 CRU 复位线（`RkgVidVdec1ResetPlan`）：两种用途 × 软复位成败、两个未定义的用途按引擎复位处理、出参两位的取值；复位入口寄存器一段的模拟（软复位表 → 计划 → CRU 复位表）在模拟寄存器上的写序：开发板读数 `0x00000202` 下引擎复位 5 笔（软复位 3 笔接拉住与撤销）、上电只有软复位 3 笔，就绪位等不到时两种用途都是 2 笔接 2 笔，CRU 拉住读回不符时返回失败、只计软复位并补一笔撤销 | 23 | `pwsh -NoProfile -File test\run-core.ps1` |

用例按下列输入：

| 用例 | 输入 | 期望 |
|---|---|---|
| 未超时 | `T0` = 18446744073、当前 = `T0` + 1000000 | 0 |
| 差一微秒 | 当前 = `T0` + 1199999 | 0 |
| 刚好超时 | 当前 = `T0` + 1200000 | 1 |
| 超时后一微秒 | 当前 = `T0` + 1200001 | 1 |
| 定时器的相对时间 | `RKG_VID_JOB_TIMEOUT_100NS` | 12000000（= 10000 × 1200；除以 10 得到的 120000 是 12 ms） |
| 没有启动 | `T0` = 0 | 0 |
| 时钟倒退 | 当前 = `T0` - 1 | 0 |
| 软复位成功 | `SoftOk` = 1、`HardAllowed` = 1 | `Soft` = 1、`Hard` = 1、`Fail` = 0 |
| 软复位失败 | `SoftOk` = 0、`HardAllowed` = 1 | `Soft` = 1、`Hard` = 1、`Fail` = 1 |
| 不允许硬复位 | `SoftOk` = 0、`HardAllowed` = 0 | `Soft` = 1、`Hard` = 0、`Fail` = 1 |
| 不允许硬复位、软复位成功 | `SoftOk` = 1、`HardAllowed` = 0 | `Hard` = 0、`Fail` = 0 |
| 动作清单 | 任一原因（含 `decoder error`） | 六步、次序固定、第 2 步是单元复位、`Pf` 只在页错误那一档为 1 |
| 复位期间到达的提交 | `RkgVidSubmitPlan`：(0,0)、(1,0)、(0,1)、(1,1)、(`0xFFFFFFFF`,0) | `RUN`、`HOLD`、`DEFER`、`DEFER`、`HOLD` |
| 第 1 步留不留排着的作业 | `RkgVidRstKeepQueued`：`TIMEOUT`、`FAULT`、`ERROR`、`PURGE`；`SYSTEM`、`ADAPTER`、`SLOW`、`RKG_VID_RST_WHY_COUNT`、`0xFFFFFFFF` | 前四个 1，其余 0 |
| 第 1 步对一个作业 | `RkgVidRstPurgeJob`（KeepQueued, IsHead, HeadBusy, Faulted）：`0,0,0,0`、`0,1,0,0`、`1,1,1,0`、`1,1,0,1`、`1,1,0,0`、`1,0,1,0`、`1,0,0,1`、`1,0,0,0` | 1、1、1、1、0、0、0、0 |
| 记下"又来了一次" | `RkgVidRstNoteAgain`（Queued, Resetting）：1,0、1,1、0,0、0,1、1,`0xFFFFFFFF` | 1、0、0、0、0 |
| 工作项再排一次 | `RkgVidRstRequeue`（Again, Stopping, WorkNull）八种组合；`0xFFFFFFFF`,0,0、1,2,0、1,0,2 | 只有 1,0,0 回 1；1、0、0 |
| 复位失败之后补报剩下的作业 | `RkgVidRstFailPurgeRest`（只看 UnitOk）：UnitOk, KeepQueued = (0,1)、(0,0)、(1,1)、(1,0)；UnitOk = 2 | 1、1、0、0；0 |
| 按引擎的复位范围 | 引擎号 0、1、2、3、`0xFFFFFFFF` | 0 与 1 回"动单元"，其余回"只清队列"（越界的号不动寄存器） |
| 三个引擎的动作清单 | 超时 × 三个引擎；页错误、系统请求 × 引擎 1 | 三个引擎六步、逐项相同；第 1 步停队列、第 2 步单元复位、第 6 步推队列 |
| 两个引擎的节点序与单元号 | 引擎号 0、1 | 节点 1 / 节点 2、单元 1 VDPU381 / 单元 2 VDPU981 |
| 开发板实测的作业结束 | `0x380` = `0x00000023`、两组 `INT_STATUS` = 0 | 硬件超时（`FailBits` = `0x20`） |
| 开发板实测的第一次页错误 | `0x380` = 0、组 0 的 `INT_STATUS` = 1 | 页错误，`DoneAlso` = 0 |
| vdec1 引擎复位、软复位完成 | `SoftOk` = 1、`Mode` = `RKG_VID_VDEC1_RST_ERROR`；模拟里 `0x480` 读到开发板实测的 `0x00000202` | `Hard` = 1；写序 `0x480` ← 0、`0x12C` ← `0x00100000`、`0x480` ← 0、`SOFTRST_CON(41)` ← `0x01CC01CC`、← `0x01CC0000`；`Done` = 3 |
| vdec1 上电复位、软复位完成 | `SoftOk` = 1、`Mode` = `RKG_VID_VDEC1_RST_UP`；同一读数 | `Hard` = 0；只有软复位的 3 笔；`Done` = 1 |
| vdec1 就绪位等不到 | `0x480` 冻结为 0，两种用途 | `Hard` = 1、`Fail` = 1；软复位 2 笔接 CRU 复位 2 笔；`Done` = 2 |
| vdec1 未定义的用途 | `Mode` = 2、`0xFFFFFFFF` | `Hard` = 1 |
| vdec1 CRU 拉住读回不符 | `SOFTRST_CON(41)` 冻结为 0、引擎复位 | 返回失败；`Done` = 1；5 笔，最后一笔是补写的撤销 `0x01CC0000` |

- 开发板实测的读数作为起点输入：`0x380` 空闲时为 0，两组 `STATUS` 为 `0x00000018`，`AUTO_GATING` 为 `0x80000003`，产品号 `0x53813F05`；第一次真实解码作业的页错误 `STATUS` 为 `0x0000004B`、地址 `0x10200000`（在 `VID-MMU-PF` 组），之后各作业以 `0x380` = `0x00000023` 结束。
- 厂商驱动在同一组寄存器上的读法是"轮询 `0x380` 的 bit9（软复位就绪）"，单测核对这一位不是作业判定，复位不会被当成一次完成。
- 复位计划与动作清单都是纯函数，不涉及定时器；定时器与工作项的排队由开发板测试确认。作业的结束方式（完成、错误位、超时、页错误）在 `VID-ENG-JOB` 组里各有一例。
- 按引擎的那几例只核对纯函数给出的范围、次序与节点序：两套定时器、DPC 与工作项的排队要上板看日志（引擎 0 的那一条路径已有上板记录，引擎 1 的随节点 2 的作业路径一起接入，上板判据见下一节第 7 条）。
- 复位工作项清掉排队作业时的上报规则（两引擎节点）在 `VID-ENG-MCORE` 组的场景里覆盖（作业页错误复位完成 → 新提交一个启动一个排队 → 执行中的作业判超时报出 → 应答抢占 → 复位工作项清队列；被撤回的排队提交不报出），见[多核调度的测试](../multicore/testing.md)。

## 开发板测试

前提是节点 1 已存在、`VideoEnable` = 1。

1. `vdecprobe -empty` 一次通过：作业在 1.2 秒内完成，没有复位。
2. `vdecprobe-arm64.exe -fault` 的 `fault_hwtimeout` PASS：写表把 reg32（`0x080`）写 1，驱动在提交入口把低于软件预算（1.2 s）的阈值抬到 1.0 s 下限（`RKG_VID_JOB_TMO_FLOOR_US`，编译期断言 Floor < 预算 < TDR 假设 2 s）：作业判 `done`（`INFO` 写出判定名），单元不复位，这一段日志里没有 `engine reset (decoder error)` 行、也没有 `ddi: CollectDbgInfo reason 0x141` 与 `W tdr: ResetEngine node 1`（驱动自己复位，系统的引擎超时检测不触发）。第 1 版写 reg032 时驱动写一行 `I vdec: engine 0 (node 1): job N reg032 (the core's own hardware timeout threshold) caller 0x00000001 / used 0x…, floor 0x…: raised to the floor …`（只对引擎前几个作业写，日志环被写满时读不到），这一行把下限生效写成事实。之后探针重建设备与上下文，再解一帧 176×144 I_PCM 并判通过。作业反而判 `fail`/`timeout`（下限失效或钳制缺失）时这一项 FAIL，那种情形下才会出现 `E vdec: job N failed (timeout): pid …, 0x380 = 0x000000xx, fail bits 0x00000020; iommu status …`、`W vdec: engine reset (decoder error): 7 step(s), no page fault to report; before: iommu status …`、`reset-soft`/`reset-hard` 各步与 `I vdec: engine reset (decoder error) done: … soft N hard N, node 1 resumes; after: iommu status S0/S1 …`（`hard` 比上一次复位完成一行加一，`S0`、`S1` 的 bit0 为 1、bit1 与 bit2 为 0）。
   - 页错误之后的复位同样是软复位加硬复位：`fault_badaddr` 之后的 `I vdec: engine reset (page fault) done` 一行同样 `hard` 加一、`after` 的两组 `STATUS` 没有 bit1 与 bit2；随后那一帧 I_PCM 通过，说明硬复位把 IOMMU 从页错误状态带了回来。提交入口拒收（原因码 12）那一形态没有页错误与复位：没有这一行、`hard` 不变，那一帧 I_PCM 照常通过（当前驱动走这一形态，真实页错误在 VDPU381 上不再从用户态可达）。
   - 判读：`before` 的 `STATUS` 有 bit1（页错误）或 bit2（停顿）而 `after` 没有，是硬复位清掉了故障状态；`after` 仍有，查 `reset-hard` 各步与 `mmu-on` 的失败行；整机停止响应时按本节末尾的警告处理，日志文件的最后一行是出错前的步骤。
   - 每个失败的作业各有一次写表补写：`fault_badaddr` 与 `fault_badaddr_again` 在单元页错误那一路各一个（`I vdec: job N write table replay (page fault): …` 在 `W vdec: engine reset (page fault)` 之后、`engine reset (page fault) done` 之前，页错误的作业留在队首，复位清队列时才补写）；提交入口拒收那一路没有执行、也没有补写行。`fault_hwtimeout` 现在判 `done`，同样没有补写行（reg032 的 1 被驱动抬到 1.0 s 下限，作业没有失败）。行文见[作业执行与完成的接口](../jobs/reference.md)第 7 节。
3. `kmtsmoke-arm64.exe -LongMs 3000` 在视频复位期间与之后都通过，3D 没有超时恢复：这是本模块最重要的判据。长包取 3000 ms：驱动终止在槽内累计超过 5 秒的作业，长包必须短于 5 秒。
4. `QueryEngineStatus` 在复位期间报告不响应、之后报告响应：由 `gpudiag` 的节点状态一行核对。
5. 整卡复位（`kmtsmoke` 的超时用例）之后视频仍可用，日志有清队列一行。
6. 节点 2（AV1）的复位：`vdecprobe -av1fault` 的 `av1_fault_badaddr` 之后内核日志有 `E vdec: job N AV1 page fault: vsi status 0x… addr 0x…, pid … ctx … fence N, reported after the completion`、`W vdec: engine 1 (node 2): engine reset (page fault): 4 step(s) …`、`E vdec: job N AV1 page fault walk: …`（AV1 的 PTA、目录项、页表项与 GPU 叶描述符）、`I vdec: engine 1 (node 2): engine reset (page fault) done: … node 2 resumes`；VSI 不报故障时（开发板实测：没有映射的地址经 AHB 异常应答报成 swreg1 = `0x00002109`）日志是 `E vdec: job N failed (fail): … swreg1 = 0x00002109, fail bits 0x00002000` 与 `engine reset (decoder error)`，同样算通过；之后重建设备再解一帧通过。`av1_fault_hwtimeout` 的日志是 `E vdec: job N failed (timeout): … swreg1 = 0x…` 与 `engine reset (decoder error)`，复位之后一帧通过。系统的 `ResetEngine node 2` 走 `RkgVidRecoverEngine`，日志有 `W tdr: ResetEngine node 2 (video decode, VDPU981): last aborted fence …`。
7. 另一个 GPU 进程退出不引起视频复位（切片 `VID-ENG-RST:proc-exit`）：`vdecprobe -h264` 运行期间循环 20 次启动并退出 `kmtsmoke-arm64.exe`，内核日志没有 `marked for the reset path`，没有 `W vdec: engine reset (system request)`、`W tdr: ResetEngine node 1` 与 `CollectDbgInfo reason 0x141`。步骤与判读见[作业执行与完成的测试](../jobs/testing.md)第 11 条。`marked for the reset path` 是改动之前的行文，现行驱动不写它；切片把"不误复位"判成下面几条读数，读数行原文如下（`<…>` 是驱动或程序填的值）：
   - 复位事件为 0：内核日志没有复位开始一行（[reference.md](reference.md) 第 6 节）`W vdec: engine reset (<原因>): <步数> step(s), <no page fault to report|the page fault is reported after the completions>; before: iommu status 0x…` 与复位完成一行 `I vdec: engine reset (<原因>) done: <个数> job(s) aborted (last fence <栅栏号>), soft <n> hard <n>, node <节点> resumes; after: …`；没有系统的单引擎复位一行 `W tdr: ResetEngine node <节点> (video decode, <单元名>): last aborted fence <栅栏号>, …` 与超时恢复的取证请求一行 `I ddi: CollectDbgInfo reason 0x<原因>`；也没有拒绝启动的"等复位"原因行 `W vdec: job <栅栏号> (pid <进程号>, dir <十六进制>) not started: waiting for the engine reset; the same reason is only counted after this`（`RKG_VID_JOB_GO_BLOCKED`，见[作业执行与完成的接口](../jobs/reference.md)第 7 节）。
   - 复位计数增量为 0：`gpudiag engine info` 的两行读数前后两次相同，整卡复位一行 `resets <n>, last reason <n> (<原因名>)`，单引擎复位一行 `engine resets <n> (single-engine resets that returned success; switch EngineReset)`；计数取自 `DEVICE_INFO`（[reference.md](reference.md) 第 4 节，`driver/engreset.c` 的 `RkgEngineResetRun` 与 `driver/reset.c`）。
   - vdec0 的作业计数只增不减出问题：`gpudiag state` 的 `video_jobs` 一行 `  video_jobs        nodes <节点数>, submit <n>, ok <n>, start <n>, done <n>, fail <n>, timeout <n>, reject <n>, nostart <n>, queued <n>, preempt <n>, last 0x<n> (<置起位>)`，其中 `fail`、`timeout`、`nostart`（拒绝启动的合计，含"等复位"一档）前后两次读数相同，`done` 至少加一；每轮探针末行 `RESULT pass=<n> fail=0 exit=0`、`kmtsmoke` 末行 `RESULT PASS mode=smoke fails=0`，进程退出码都是 0。
   - 别的进程确实建过 GPU 进程又退出：内核日志每个进程一行 `I pg destroy_process <句柄> (dxgk <句柄>, pid <进程号>, vm <序号>, reservation […), …, <张数> KMD leaf tables, linked <n>)`，这一段不少于 20 行。
   - 步骤：`before` 先读一次两项计数，`decode` 在后台一轮接一轮解 H.264（每轮 13 帧，直到 `churn` 写完标记），`churn` 在前台启动并退出 `kmtsmoke-arm64.exe` 20 次，`join` 回收 `decode`，`after` 再读一次两项计数。离屏运行，没有可见画面，不需要有人在场。
8. 两引擎节点上恢复路径只报系统仍受理的栅栏号（`VideoDec1` = 1，`HwSch` = 0）：`vdecprobe-arm64.exe -mcorefault` 连续运行 3 次（探针坏帧确定落在 vdec1 的那一组）没有蓝屏；一次失败或超时之后、复位工作项清掉排队作业的 `W` 行里，被应答的抢占撤回的提交写 `is dropped without a completion`、不写它的 `done` 行；重提交的作业正常执行与报出。判据的其余部分见[多核调度的测试](../multicore/testing.md)。
9. vdec1 页错误复位之后的恢复（`VideoDec1` = 1，`HwSch` = 0）：`vdecprobe-arm64.exe -mcorefault` 连续运行 5 次。每次有 `I vdec: engine 3 (node 1): engine reset (page fault) done` 的运行，之前有 `I video: vdec1 reset start (after an error): soft reset, then the cru reset, …`、`D video: vdec1-cru-reset step 1 cru 0xaa4 <= 0x01cc01cc`、`… step 3 cru 0xaa4 <= 0x01cc0000` 与 `I video: vdec1 reset done (soft reset done, cru reset done); paging opened on both groups …`，完成一行的 `soft` 与 `hard` 两数各比上一次 vdec1 复位完成一行加一；之后 vdec1 上的作业没有 `failed (timeout)` 行，`mcorefault-vdec1-recovery-*` 各帧 `PASS`。
10. 编码核失败作业的同步软复位（`VideoEnc` = 1）：`vkvenc -bad` 的 `bad-range`（1080p IDR 只给 4096 字节）之后紧接着提交的 IDR 回状态 1（COMPLETE）、字节数大于 0。内核日志这一段里有 `venc job … failed (fail): … 0x02c = 0x00000010, fail bits 0x00000010` 一行，而没有 `video: venc engine reset (encoder error)`、`venc1 engine reset (encoder error)` 与 `the video engine is being reset (resetting 1, …)` 的延迟完成行。判定依据：DPC 里的同步软复位没有做、没有做成或没有做完时，都退回复位工作项，复位工作项每次都写一行 W 级的 `video: venc engine reset (…)` 或 `venc1 engine reset (…)`；这一行不出现，说明失败的一帧由 DPC 里的同步软复位复位成功。`I video: venc<n> soft reset after a failed job done in the interrupt dpc, …` 与 `soft reset after a failed job did not complete`、`not attempted` 三行每个核在驱动加载期间只写第一次，同一次开机里第二段运行（例如先 ARM64 后 x64）时不会再出现，不作判据；出现时记下整行。
11. 失败作业之后的下一个作业在复位之后执行（`HwSch` = 0，离屏）：`d3d12probe -vaux`，取内核日志。
   - `RESULT … fail=0`，退出码 0；两个适配器 `main` 与 `high` 两段的 `good_after` 都是 `Status=0`。
   - 每个 `E vdec: job N failed (…)` 之后的下一个作业：完成行带写表条数（正常帧是 `164 entry(ies)`）、从启动位起算的微秒数不为 0、行末有 `; decoder 0x384-0x39C = …` 的解码核状态字，**不带** `, not executed`。
   - `high` 段 `truncated`、`drop_middle`、`cut_middle` 三帧的 `Status` 是该帧自己作业的读数：与内核日志里该帧作业的完成行（`done`/`fail`/`timeout`）对应。只记读数与对应关系，不设期望值（坏帧由硬件判定）。
   - 这一段内核日志没有 `vdec: submit … deferred completion` 行；可以有一行 `I vdec: submit … the job is queued and starts after the reset`。
   - 没有页错误行、没有 `vdec: job … timed out`（1.2 秒软件预算）、没有 `not started: waiting for the engine reset`、没有 `the queue is not clear`、没有 `engine reset (…) failed`；系统日志没有超时恢复（`CollectDbgInfo`）。
   - 每次 `engine reset (decoder error) done` 行都在；`job(s) aborted` 为 0（失败作业已在 DPC 里报出，第 1 步没有可清的队首）。

12. 解码进行中的慢复位（切片 `VID-ENG-RST:slow-reset-decode`，约 3 分钟）：后台一轮接一轮运行 `vdecprobe -h264`，解码起来之后运行一次 `gpudiag.ps1 engine reset`（`ENGINE_CTL` RESET，调度线程的慢复位，原因 7），停掉后台，再解一轮 `vdecprobe -h264`，最后看设备状态。整卡复位的第 ⑧ 步之后 `driver/reset.c` 的 `RkgResetRun` 经 `RKG_CORE_HOOKS.VidSlowReset` 调 `driver/vid_reset.c` 的 `RkgVidSlowReset`。判据：`gpudiag` 写 `engine reset: OK`；内核日志有 `W reset: begin (manual), …` 与 `W reset: done in <微秒> us (manual), engine READY, …`；这次复位里有视频慢复位的行，运行中的单元写复位体的行 `<单元行首> (slow reset): <步数> step(s), …`（vdec0 是 `vdec: engine reset (slow reset): …`），不在运行、队里有作业的单元写清队列行 `vdec: slow reset (the unit was not running): <n> job(s) dropped …`，至少一种出现；没有 `tdr: ResetFromTimeout`、`tdr: ResetEngine node` 与 `ddi: CollectDbgInfo reason`；复位之后那一轮 `RESULT pass=<n> fail=0 exit=0`、这一步内核日志没有 `E` 行；设备状态 `0 OK`。复位落在后台某一轮中间时那一轮可能失败，只记录、不判。按片前提同第 7 条：vdec0 有节点。判据步骤之间不重启；收尾（`restore`，`Finally = $true`，前序成败都做）重启一次 GPU 设备，结果行 `restore.restart` 判固件重新启动、设备 `0 OK`：手动慢复位把各组置 DEAD、等用户 `GROUP_DESTROY`，死组的新提交当场作废而进度栅栏照推，系统与 dwm 收不到设备丢失，桌面合成停到下次 GPU 设备重启；不重启时同批下一片的屏上取点全黑（2026-12-26 开发板实测，`D12-LAYR-ON12:d9on12-groups` 的 `-tri`）。重启时屏幕黑约 2 秒后恢复，一次变黑一次恢复。

没有可见画面：本模块不绘制任何内容（第 12 条收尾重启 GPU 设备时屏幕黑约 2 秒，是系统动作，不是绘制）。

> 警告：硬复位写 CRU 的 `SOFTRST_CON(40)`，出错时整机停止响应。需要手动断电重启；日志文件的最后一行是出错前的步骤。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-09 | 30.0.1109.1144 | 不通过（另一个进程退出时的误复位）：x64 `vdecprobe-x64.exe -pcm -h264` `pass=21 fail=2`。进程 `0x26E0` 销毁时进程 `0x2678` 的作业 32 正在逐笔落盘写寄存器（174 笔约 550 ms），清队列等满 50 ms 后写 `process destroyed: a job start was still writing registers after 500 wait rounds (100 us each): the queue is kept and marked for the reset path`；作业 32 正常完成，作业 33 停在 `not started: waiting for the engine reset`，3 s 后 `CollectDbgInfo reason 0x141`、`engine reset (system request)`、`ResetEngine node 1`，探针下一帧提交回 `0xC01E0200`。改为进程销毁不等别的进程的启动、启动不逐笔写日志，待下一包上板 |
| 2026-11-10 | 30.0.1110.148 | 通过：第 3 条 `-fault` 复位视频引擎三次期间同时运行 `kmtsmoke -LongMs 3000`，`RESULT PASS mode=longpreempt fails=0`，`ResetEngine` 0、`CollectDbgInfo` 0；第 5 条整卡复位（`gpudiag engine fault 1` 加 `kmtsmoke -Hang -HoldMs 3000`，`SMOKE-18 PASS`）时 `W vdec: engine reset (adapter reset): 7 step(s)`，之后作业汇总行 `queued 0`，`-pcm` `pass=10 fail=0`；第 4 条：系统在本驱动上没有调用 `QueryEngineStatus`，记"系统未调用" |
| 2026-11-19 | 30.0.1119.2102 | 通过（vdec1 出错之后的复位）：重启 GPU 设备后 `vdecprobe -mcorefault`（坏帧落到 vdec1 的旧版探针）连续 5 次，每次一行 `engine 3 (node 1): engine reset (page fault) done`，`soft`、`hard` 依次为 1 1 到 5 5，每次两笔 `vdec1-cru-reset step 1 cru 0xaa4 <= 0x01cc01cc`、`step 3 cru 0xaa4 <= 0x01cc0000`；复位后恢复运行的 `B0～B2` 每次都 `PASS`，0 行 `failed (timeout)`；不重启再跑 `-mcore`，`RESULT pass=89 fail=0` |
| 2026-12-05 | 30.0.1205.146 | 通过（系统复位视频节点，切片 `VID-ENG-RST:enginetdr`）：`vdecprobe -enginetdr` 不等待地提交 32 帧 1920×1080 I_PCM 后经 `D3DKMT_TDRDBGCTRLTYPE_ENGINETDR` 请求复位节点 1，2312 ms 后内核日志 `W tdr: ResetEngine node 1 (video decode, VDPU381): last aborted fence 58`，中止栅栏号等于本进程复位前最后一行作业完成的栅栏 58；`RESULT pass=7 fail=0 exit=0`。复位之后 `vdecprobe -pcm` `RESULT pass=10 fail=0 exit=0`，GPU 设备状态 `0 OK` |

第 1、2、6 条的完整读数尚未上板，待执行上一节对应步骤。第 7 条的切片 `proc-exit` 同样尚未上板，它的用时预算按估计写，第一次上板之后按实测重写。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-ENG-RST:enginetdr`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/vid_reset.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `unit-kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_video` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `enginetdr` | 切片 | `VID-ENG-RST:enginetdr` | — |
| `proc-exit` | 切片 | `VID-ENG-RST:proc-exit` | — |
| `slow-reset-decode` | 切片 | `VID-ENG-RST:slow-reset-decode` | — |

- `code` 只写 `driver/vid_reset.c`：[README.md](README.md)"代码位置"表里复位的执行（`RkgVidRecoverEngine`、`RkgVidTdrReset`、`RkgVidTdrRestart`、`RkgVidSlowReset`）、定时器与工作项的建拆（`RkgVidRstInit`、`RkgVidRstDone`）与页错误的上报（`vidPfReport`）都在这里。这个文件同时是[作业执行与完成](../jobs/README.md)（`VID-ENG-JOB`）的主体，那边的改动同样让本模块的读数变旧。超时判定、复位计划与动作清单的纯函数在 `driver/video_rst_calc.h`（经各视频模块共用的 `driver/video_calc.h` 包含）；`ResetEngine` 的分流与整卡复位时的清队列在 `driver/ddi_tdr.c`、`driver/ddi.c` 与 `driver/reset.c`，`INT_MASK` 的补写在 `driver/video_hw.c`，编码核的软复位入口在 `driver/video_venc_hw.c`，这些文件都由多个模块共用或归编码一侧，不写进来。
- `unit` 运行整份核心主机自测，"单元测试"一表的 `VID-ENG-RST` 三组与 `VID-PLAT-RST vdec1 reset plan` 是其中几节；别的节失败时这一项同样不通过。本机实跑一次约 42 秒，末行 `SELFTEST-CORE: PASS`。
- `unit-kshim` 只运行 `test/kshim/test_kmd_video.c`：在 kshim 上由 `RkgVidRstInit` 建引擎 0 的超时定时器与复位工作项，核对工作项的 `IoObject` 与再排一次，拆卸时经 `RkgVidRstDone` 释放，缺省开 AddressSanitizer。本机实跑一次约 43 秒，末行 `SELFTEST-KSHIM: PASS (47 ok, 0 warnings)`。
- `enginetdr` 判系统经 `DxgkDdiResetEngine` 复位视频节点（`vdecprobe -enginetdr`）与复位之后另起一个进程解 `-pcm` 一组，见"验证记录"的 `VID-ENG-RST:enginetdr` 一行；离屏、没有可见画面、不需要有人在场。
- `proc-exit` 判"开发板测试"第 7 条：另一个 GPU 进程反复启动与退出时不误复位视频引擎。读数行与门槛见上文第 7 条；门槛的出处是这一条与[接口](reference.md)第 4 节的复位计数、第 6 节的复位开始与完成行。这一片不写开关、不重启 GPU 设备，按片前提是 vdec0 有节点（开批事实 `video.node.vdec`）。离屏、没有可见画面、不需要有人在场。
- "开发板测试"一节的第 1～6 条与第 8～11 条在判据文件里没有切片，本表不判。
