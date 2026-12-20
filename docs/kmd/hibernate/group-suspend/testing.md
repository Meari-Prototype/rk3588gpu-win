# 任务组全部挂起的测试

本文件写本模块的主机单测、开发板判据与验证记录。做法见 [design.md](design.md)。

- 文档号：`KMD-HIB-GSUSP`。

## 主机单测

逐槽判定与引擎状态转移都是不含内核头的纯函数，在 `driver/pwrsave_calc.c`，由驱动与主机单测共编。组名 `KMD-HIB-GSUSP pwrsave`（逐槽）与 `KMD-HIB-GSUSP psengine`（引擎挂起与恢复），用例在 `test/hosttest_core.c`。预留区挂起门的两组 `KMD-HIB-GSUSP-SLOT gate` 与 `KMD-HIB-GSUSP-SLOT plan` 在 `test/hosttest_pwrsave.c`，见下面的“预留区挂起门”一节。

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：`hosttest_core: 3827 ok, 0 FAIL`、`SELFTEST-CORE: PASS`，其中 `KMD-HIB-GSUSP pwrsave` 38 条、`KMD-HIB-GSUSP psengine` 30 条。

纯函数也要能过内核态编译：

```
pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\pwrsave_calc.c
```

结果：`RESULT: OK (1 file(s), /kernel ARM64 /W4 /WX)`。

### KMD-HIB-GSUSP pwrsave

| 项 | 输入 | 期望 |
|---|---|---|
| 每槽第一次请求 | 空槽；能运行；在槽但不能运行；已终止；已判死；未启动；已挂起 | 空槽与已挂起不发；能运行发 `SUSPEND`；其余发 `TERMINATE` |
| 板上两组在槽 | 8 槽里槽 1、2 是能运行的组，其余空；全部 ack | `all suspended`，掩码 0x6，保留 2 组、终止 0 组 |
| 板上一次挂起超时 | 同上，槽 2 没 ack（`0xc00000b5 acked 00000000 state 1, 114238 us`） | `mixed`，槽 2 进 `EscalateMask`（0x4）、只终止它；槽 1 保留 |
| 补发终止（`EscalateMask`） | 挂起超时那组进 `EscalateMask` | 只有它进掩码；补发的终止请求与它的 ack 由 `driver/group.c` 发与等，纯函数没有这个入参，单测不覆盖补发 ack |
| 清缓存失败 | 两槽挂起都确认，`FlushFailed` 为 1 | `flush failed`，两组都改成终止、不补发终止 |
| 8 槽混合占用 | 空、能运行、已终止、已挂起、已判死、不能运行、挂起超时、空 | `mixed`；保留 2 组（含本来挂起的）、终止 4 组；第一批掩码 0x76、补发 0x40 |
| 终止没 ack | 一个不能运行的组，终止没 ack | `all terminated`，去向 `terminated (terminate not acked)`，`NoAckCount` 为 1 |
| 硬件不可用 | 两个能运行的组，`HwOk` 为 0 | `all terminated`，两批掩码都是 0，`NoAckCount` 为 2 |
| 没有在槽组 | 8 个空槽 | `empty`，没有请求与计数 |
| 槽数上限 | `SlotCount` 为 9 | 只判前 8 槽，不越界 |
| 全部终止 | 两组都已终止 | `all terminated`，两组都按终止已确认记账 |

### KMD-HIB-GSUSP psengine

引擎的挂起与恢复有两条判定：状态转移（`RkgPsEngineNext`）与“这次提交推不推”（`RkgPsSubmitRoute`）。两者都在 `driver/pwrsave_calc.c`。

| 项 | 输入 | 期望 |
|---|---|---|
| 挂起 | 可用；已挂起 | 可用 → 已挂起；已挂起 → 已挂起（幂等） |
| 恢复 | 已挂起；可用 | 已挂起 → 可用；可用 → 可用（幂等） |
| 停止 | 可用；已挂起；故障；已停 | 都 → 已停（已停幂等） |
| 非法边 | 挂起：已停、故障、复位中；恢复：已停、故障、复位中；停止：复位中 | 回 `RKG_PS_ENG_ILLEGAL`，调用者保持原状态并写原因 |
| 未知动作与状态 | 动作 3；状态 7 | 回 `RKG_PS_ENG_ILLEGAL` |
| 板上 D3 那一刻 | `engine 1`（可用）、`action 3` | 挂起 → 已挂起；回 D0 → 可用 |
| 板上一次挂起超时 | `0xc00000b5 acked 00000000 state 1, 114238 us` | 挂起失败退回可用后，冷路径的停止仍成立 |
| 提交就地推入 | 可用、未判死、组在槽 | `RKG_PS_SUB_PUSH` |
| 已挂起时的提交 | 组不在槽、组在槽、判死 | 三种都 `RKG_PS_SUB_DEFER`：入待发队列、不报错 |
| 其余只入队 | 判死、没绑槽、已停、复位中、故障 | `RKG_PS_SUB_DEFER`，不在这里拒收 |

开发板实测的输入：

- `engine 1` 与 `ActionType` 3：`power: uid 0xffffffff -> D3 (action 3), from D0, HwState FW_RUNNING, engine 1`。
- 挂起超时：`sched: CSG 2 suspend request failed (group 4099, 0xc00000b5 acked 00000000 state 1, 114238 us), kept in slot until reset`。
- 其余各行是设想值：非法边、未知动作与状态、已停、复位中、故障时的提交。

### 预留区挂起门

判定在 `driver/resvlink.h` 的 `RkgResvGroupDecide`（原因 `RKG_RG_CAUSE_PWRSUSP`），分流在 `driver/pwrsave_calc.c` 的 `RkgPsSlotRequestResv` 与 `RkgPsPlan`。两者都由驱动与主机单测共编。

```
pwsh -NoProfile -File test\run-pwrsave.ps1
```

结果：`hosttest_pwrsave: 37 ok, 0 FAIL`、`SELFTEST-PWRSAVE: PASS`，其中 `KMD-HIB-GSUSP-SLOT gate` 15 条、`KMD-HIB-GSUSP-SLOT plan` 22 条。

`KMD-HIB-GSUSP-SLOT gate`：

| 项 | 输入 | 期望 |
|---|---|---|
| 板上脱链现场 | 6 个 ACTIVE、能运行、没有在途作业的 WDDM 组，链接位全置与已清两种 | 全置时 6 个都 `RKG_RG_SUSPEND`；已清时 6 个都 `RKG_RG_KEEP_UNMAPPED` |
| 有在途作业 | 在途 3 个，可达与不可达 | 可达挂起，不可达判不可达；同样的输入按脱链原因判是“有在途作业留槽”，两种原因分开判 |
| 系统挂起在等确认、非 WDDM 组 | 可达与不可达 | 只看可不可达 |
| 不是 `ACTIVE`、不能运行 | 可达与不可达 | `RKG_RG_NONE`：挂起门不管，由逐槽判定按不能运行处理 |
| 换出原因 | 空闲、能运行的 WDDM 组，可达与不可达 | 结果与加断电原因之前相同 |

`KMD-HIB-GSUSP-SLOT plan`：

| 项 | 输入 | 期望 |
|---|---|---|
| 预留区可达时不变 | 占用 0、1 × 6 种状态（含未定义的 7）× 能否运行 0、1 | `RkgPsSlotRequestResv` 与 `RkgPsSlotRequest` 的 24 种结果逐项相同 |
| 第一次请求 | 能运行、不能运行、已挂起、空槽，都不可达 | 能运行改发 `TERMINATE`；不能运行仍是 `TERMINATE`；已挂起与空槽不发 |
| 板上 D3 那一刻 | 槽 1、2 是能运行的组、全部 ack，都可达；再把槽 2 改成不可达 | 都可达时 `all suspended`；槽 2 不可达时 `mixed`，槽 1 保留，槽 2 `terminated (reservation not linked)`，第一批掩码仍是 0x6，不补发终止 |
| 板上脱链时的 8 槽 | 槽 0、2 可达，槽 1、3～7 是同一进程的 6 个组、不可达，全部 ack | `mixed`；第一批掩码 0xff、2 个 `SUSPEND`；保留 2 组，终止 6 组、全部记不可达 |
| 只有不可达的组 | 槽 1、3～7 不可达 | `all terminated`，没有 `SUSPEND`（不清缓存），没 ack 0（按成功继续断电） |
| 不可达组的终止没 ack | 槽 1 可达、槽 3 不可达且没 ack | `terminated (terminate not acked)`，`NoAckCount` 1（调用者退回冷路径），不可达仍计 1 |
| 清缓存失败 | 槽 1 可达、槽 2 不可达，`FlushFailed` 1 | `flush failed`；槽 1 改判清缓存失败，槽 2 仍是预留区不可达 |
| 硬件不可用 | 槽 1 不可达、槽 2 可达，`HwOk` 0 | `all terminated`，两组按未 ack 收，不可达不计 |
| 不起作用的占用 | 已终止、已挂起、空槽，都标不可达 | `terminated (cannot run)`、只空出槽、不动，都不计不可达 |

开发板实测的输入：

- 脱链现场：进程退出时 vm 22（AS6）有 6 个空闲组在槽，组 4132、4127、4126、4129、4128、4131 依次在 CSG 1、3、4、5、6、7；CSG 0、2 是别的进程的组。日志原文（节选）：`evict hook: process FFFFC50F1F154600 (pid 0000000000001F40) vm 22 AS6 active 0: reservation about to be unlinked with group(s) on CSG slots: 6 idle group(s) suspended off their slots before the entry is written ...`。
- D3 那一刻：槽 1、2 两个能运行的组全部确认，同 `KMD-HIB-GSUSP pwrsave` 的输入。
- 其余是设想值：断电恰在链接位清掉之后到达、哪个槽不可达、CSG 0 与 2 两个组的状态（取 `ACTIVE`、能运行）、ack 没到、清缓存失败、硬件不可用、在途作业数、系统挂起在等确认、非 WDDM 组。

## 开发板测试

本模块随温断电路径一起上板，入口是[电源循环测试入口](../power-cycle-test/README.md)。判据：

1. 设 `PowerCycleTest` = 1，重启 GPU 设备，运行 `kmtsmoke -powercycle`。
2. 每次断电前内核日志有 `pwrsave: suspend all (<n> slots): <k> kept suspended, 0 terminated, flush ok (<us> us) -> all suspended`。
3. 每个有组的槽有一行 `pwrsave: CSG <n> group <G>: suspend, acked (<us> us) -> kept suspended`。
4. 紧随其后有 `engine: suspended (READY -> SUSPENDED): <k> group(s) kept, <m> AS slot(s) unbound, submissions are queued until resume`，每个解绑的槽有一行 `vm: AS<n> -> UNMAPPED (engine suspend), vm <id> (seq <n>) kept with its page tables`，没有 `slot released without a completed AS disable (engine suspend: …)` 行。
5. 没有 `E pwrsave:` 与 `E engine: suspend` 行，没有冷路径的 `sched: engine stop: <n> groups terminated`。
6. 温重启后有 `engine: resumed (SUSPENDED -> READY, gen <g>): <k> group(s) kept, masks gpu <a> mmu <b> job <c>`；随后组按 `RESUME` 绑回，`kmtsmoke` 的同步对象序号单调、作业结果正确，dwm 不丢设备。
7. 断电期间到达的提交有 `submit: engine suspended: fence <f> on wddm group <G> queued for resume (<n> job(s), <c> such submits)`，恢复后 fence 继续推进。
8. 每个有组的槽的逐槽行写明这个组走 `suspend` 还是 `terminate`。出现 `pwrsave: CSG <n> group <G> (vm <id>, process <p> pid <pid>): the reservation is not linked, ...` 时，同一槽紧接着的逐槽行是 `terminate, acked (<us> us) -> terminated (reservation not linked)`；同一窗口里没有 `pagefault:` 行，没有 `0x119` 停机。

异常路径（挂起超时、清缓存失败）没有可重复的板上触发手段，只由主机单测覆盖。上板遇到时按 [reference.md](reference.md) 的逐槽行判读，并确认随后采用的是冷路径。

预留区不可达的组（第 8 条）同样没有确定的板上触发手段：要让断电恰好落在进程退出、预留区已脱链而组还在槽上的那段时间里。这条路径以主机单测为准，上板只核对没有这种组时行为与以前相同。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | — | 主机单测 `KMD-HIB-GSUSP pwrsave` 38 条、`KMD-HIB-GSUSP psengine` 30 条全部通过，纯函数过内核态编译 |
| 2026-10-27 | — | 温模式的电源循环在开发板上运行通过：断电前判 `all suspended`，保留 4 个组、解绑 3 个 AS 槽，恢复后组按 `RESUME` 绑回 |
| 2026-11-09 | — | 主机单测 `KMD-HIB-GSUSP-SLOT gate` 15 条、`KMD-HIB-GSUSP-SLOT plan` 22 条全部通过；`KMD-HIB-GSUSP pwrsave` 38 条、`KMD-HIB-GSUSP psengine` 30 条与预留区的 `H20` 各组照旧通过；`driver/group.c` 与 `driver/pwrsave_calc.c` 过内核态编译。开发板未验证 |
