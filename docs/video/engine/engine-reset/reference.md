# 超时与单引擎复位的接口

本文件写判定函数、`ResetEngine` 与 `QueryEngineStatus` 的行为、计数器与日志行。规则与理由见 [design.md](design.md)。

## 1. 判定函数

这些函数放在 `driver/video_rst_calc.h`（经伞头 `driver/video_calc.h` 包含），主机单测直接包含。

```c
/* 系统的 TDR 假设：dxgkrnl 的 TdrDelay 缺省 2 秒；每作业软件预算必须严格早于它 */
#define RKG_VID_JOB_TDR_US   (2ull * 1000ull * 1000ull)

/* 每作业的软件预算：从启动位写完之后起算的微秒数，以及它折成 KeSetTimer 相对时间（100 ns）的值 */
#define RKG_VID_JOB_TIMEOUT_US   (1200000ull)
#define RKG_VID_JOB_TIMEOUT_100NS  (RKG_VID_JOB_TIMEOUT_US * 10ull)

/* reg032 的下限：固定的 1.0 s，严格小于软件预算（Floor < 预算 < TDR） */
#define RKG_VID_JOB_TMO_FLOOR_US  1000000u

/* 一个作业是否超时：只看启动时刻，不看 0x380 的待处理位 */
uint32_t RkgVidJobTimedOut(uint64_t T0, uint64_t NowUs);

/* 软复位之后做不做硬复位 */
typedef struct _RKG_VID_RESET_PLAN {
  uint32_t Soft;     /* 1 = 做软复位（从不跳过） */
  uint32_t Hard;     /* 1 = 软复位之后做硬复位并重新打开两组分页（允许时恒为 1） */
  uint32_t Fail;     /* 1 = 软复位没有完成 */
} RKG_VID_RESET_PLAN;
RKG_VID_RESET_PLAN RkgVidResetPlan(uint32_t SoftOk, uint32_t HardAllowed);

/* 一次复位的动作清单，按执行顺序 */
typedef struct _RKG_VID_RST_RUN {
  uint32_t Steps;                       /* 动作个数（三个引擎都是 6；越界的引擎号是 3） */
  uint32_t Act[RKG_VID_RST_ACT_SLOTS];  /* 动作，按顺序（容量 6） */
  uint32_t Pf;                          /* 1 = 复位原因是页错误 */
} RKG_VID_RST_RUN;
uint32_t RkgVidRstActions(uint32_t Why, RKG_VID_RST_RUN *Out);          /* 六步 */
uint32_t RkgVidRstActionsEng(uint32_t EngIx, uint32_t Why, RKG_VID_RST_RUN *Out);  /* 按引擎：引擎 0～2 同上 */
uint32_t RkgVidRstPf(uint32_t Why, uint32_t PendingFault);              /* 这次复位要不要上报页错误 */

/* 整卡复位与慢复位对一个引擎做什么：计时器建立过且单元在运行时走复位体，否则只清队列 */
#define RKG_VID_ADAPTER_PURGE    0u
#define RKG_VID_ADAPTER_RECOVER  1u
uint32_t RkgVidAdapterPlan(uint32_t RstInit, uint32_t Running);

/* RestartFromTimeout 对一个引擎做什么 */
#define RKG_VID_RESTART_PURGE    0u   /* 单元不在运行：清队列 */
#define RKG_VID_RESTART_FAIL     1u   /* 整卡复位失败：标失效、停队列 */
#define RKG_VID_RESTART_KEEP     2u   /* 已失效或窗口里的复位体没有完成："等复位"留着，只报登记的延迟完成 */
#define RKG_VID_RESTART_RESUME   3u   /* 清"等复位"并推队列 */
uint32_t RkgVidRestartPlan(uint32_t Running, uint32_t Failed, uint32_t Broken, uint32_t RstFail);

/* 失败作业补写写表的限次在作业描述 RKG_VID_JOB_DESC 的 DumpFirst 里：vdec0 与 AV1 填 16，编码核 0 填 2
   （一张编码写表 1351 笔、169 行） */
#define RKG_VID_JOB_DUMP_FIRST_DEC   16u
#define RKG_VID_JOB_DUMP_FIRST_VENC  2u
uint32_t RkgVidJobDumpFull(const RKG_VID_JOB_DESC *D, uint32_t Nth);

/* 编码核的复位原因名 */
const char *RkgVidVencRstWhyName(uint32_t Why);

/* 提交入口对一个新提交的处理：整卡复位进行中 → DEFER；本引擎复位待处理 → HOLD；其余 → RUN */
#define RKG_VID_SUB_RUN    0u   /* 照常校验、入队、推队列 */
#define RKG_VID_SUB_HOLD   1u   /* 照常校验、入队；复位成功之后才启动 */
#define RKG_VID_SUB_DEFER  2u   /* 整卡复位期间：入队并登记延迟完成，不校验、不执行 */
uint32_t RkgVidSubmitPlan(uint32_t Resetting, uint32_t TdrActive);

/* 复位第 1 步留不留排着的作业：TIMEOUT、FAULT、ERROR、PURGE 回 1；SYSTEM、ADAPTER、SLOW 与越界值回 0 */
uint32_t RkgVidRstKeepQueued(uint32_t Why);

/* 复位第 1 步对一个作业：1 = 清掉、按失败补报，0 = 留下。KeepQueued 为 0 时恒 1；
   否则只有队首且（已启动或带 RKG_VID_JOB_F_FAULT）时为 1 */
uint32_t RkgVidRstPurgeJob(uint32_t KeepQueued, uint32_t IsHead, uint32_t HeadBusy, uint32_t Faulted);

/* 单元复位失败（UnitOk 为 0）时回 1，不论复位原因：把队列里剩下的作业整队清、按失败补报 */
uint32_t RkgVidRstFailPurgeRest(uint32_t UnitOk);

/* 复位工作项返回之前要不要再排一次：Again 非 0、不在下电（Stopping 为 0）、工作项还在（WorkNull 为 0）时回 1 */
uint32_t RkgVidRstRequeue(uint32_t Again, uint32_t Stopping, uint32_t WorkNull);

/* 工作项已排队时到达的复位请求要不要记下"又来了一次"：Queued 非 0 且 Resetting（VidResetAsk）为 0 时回 1；
   Resetting 为 1 时并进当次执行 */
uint32_t RkgVidRstNoteAgain(uint32_t Queued, uint32_t Resetting);
```

`RKG_VID_JOB_TIMEOUT_100NS` 是 `KeSetTimer` 用的那个数：`KeSetTimer` 的相对时间单位是 100 ns，1 µs = 10 个 100 ns，因此是微秒乘 10。1.2 秒 = 12000000，与 GPU 看门狗 12 s 的 `-10000LL * Ms` 同一换算；按微秒除以 10 会得到 120000（12 ms），那时定时器会早到 100 倍。

`RKG_VID_JOB_TMO_FLOOR_US` 是 reg032 下限的时长：1.0 s（600 MHz 折成 `0x23C34600` 个周期），严格小于软件预算 1.2 s、也早于 `RKG_VID_JOB_TDR_US` 的 2 s。板上按 577～592 MHz 反推，下限折回约 1.0399～1.0135 s。编译期断言与宿主单测守住 Floor < 预算 < TDR 这个次序。

`RkgVidJobTimedOut` 的两个入参都取 `GpuNowUs()` 的微秒数：`T0` 是 `RKG_VID_JOB.T0`（启动时刻）。`T0` 为 0（作业没有启动）、`NowUs` 不大于 `T0`（时钟的两次读数被抢过）时返回 0。判定只比这两个数：不读 `0x380`，不看中断，不等任何标志。

作业的结束方式由 [作业执行与完成的判定](../jobs/reference.md) 给出（`RkgVidJobJudge` 的 `RKG_VID_JOB_DONE` / `FAIL` / `TIMEOUT` / `FAULT`），本模块不另定一份：完成、错误位、硬件超时与页错误各一例都在那一组单测里。

复位的动作清单（`RkgVidRstActions`；`RkgVidRstActionsEng` 对引擎 0、1、2 给同一张，`Steps` 恒为 6，顺序固定）。第 2、3 步做什么由引擎描述给出（vdec0 的在 `driver/vdec.c`，其余在各单元文件）（[design.md](design.md) 的"按引擎"一节）：

| 顺序 | 动作 | 做什么 | 何时跳过 |
|---|---|---|---|
| 1 | `RKG_VID_RST_ACT_QUEUE` | 停队列：超时的那一个先按超时收尾（写一行 `E`、按失败上报完成）；范围按 `RkgVidRstKeepQueued`：为 1 时只清正在执行或已判故障的队首（`driver/vid_reset.c` 的 `vidJobPurgeSel` 按 `RkgVidRstPurgeJob` 判），排着的作业留下；为 0 时整队清，队首起连续的那一段按失败上报完成；页错误的上报排在这些完成之后 | 从不跳过（队列为空时是空操作） |
| 2 | `RKG_VID_RST_ACT_UNIT` | 单元复位：引擎 0 是软复位加硬复位并重新打开两组分页（成败以硬复位为准），引擎 1 是 `RkgVidAv1Reset`，引擎 2 是 `RkgVidVencReset` | 从不跳过（窗口没映射或单元已失效时单元复位一笔寄存器都不写，只写原因行） |
| 3 | `RKG_VID_RST_ACT_MASK` | 引擎 0：两组的 `INT_MASK` ← 页错误与总线错两位；引擎 1、2 是空操作 | 复位失败时 |
| 4 | `RKG_VID_RST_ACT_SHAD` | 还回这个引擎扣住的影子页表（`RkgVidShadReleaseHeldEng`） | 复位失败时 |
| 5 | `RKG_VID_RST_ACT_UNBLOCK` | 先清"复位待处理"（`VidResetAsk`），再清"等复位"（`VidJobBlocked`） | 复位失败时只清"复位待处理"，并在清它之前把"等复位"置 1 |
| 6 | `RKG_VID_RST_ACT_PUMP` | 推队列（`RkgVidJobPump` 意义上的下一次启动）：第 1 步留下的作业与复位期间到达的作业按序启动 | 复位失败时（`RkgVidRstFailPurgeRest` 为 1，不论原因把队列里剩下的作业整队清、按失败补报完成） |

越界的引擎号只有三步（`QUEUE`、`UNBLOCK`、`PUMP`），不写任何寄存器。

复位原因（`Why`）只决定动作清单里的 `Pf` 与日志文字：`RKG_VID_RST_WHY_TIMEOUT`（超时）、`RKG_VID_RST_WHY_FAULT`（页错误，唯一 `Pf` = 1 的一档）、`RKG_VID_RST_WHY_SYSTEM`（系统的单引擎复位）、`RKG_VID_RST_WHY_ADAPTER`（整卡复位）、`RKG_VID_RST_WHY_SLOW`（慢复位，原因 7）、`RKG_VID_RST_WHY_ERROR`（解码核置起错误位或硬件超时位，作业已按失败上报；DPC 判定之后立即排）、`RKG_VID_RST_WHY_PURGE`（进程销毁清掉了正在执行的队首，清队列放锁之后排）。`RkgVidRstWhyName` 给每个原因一个名字：`timeout`、`page fault`、`system request`、`adapter reset`、`slow reset`、`decoder error`、`process destroy`，越界时回 `?`。引擎 2 的行用 `RkgVidVencRstWhyName`：同一个 `RKG_VID_RST_WHY_ERROR` 在那里读作 `encoder error`（编码核自己置起的错误位），其余名字相同。引擎 7～10（VEPU121 四核）的行用 `RkgVidJpeRstWhyName`，这一档读作 `encoder error`（`0x1B4` 的总线错与硬件超时位），清队列一行的原因段是 `engine reset (encoder error)`。引擎 11、12（RGA3 两核）与引擎 13（IEP2）是视频处理单元，行用 `RkgVidProcRstWhyName`，这一档读作 `unit error`（单元的中断状态报错误位或硬件超时位），清队列一行的原因段是 `engine reset (unit error)`。四个名字函数都经 `RkgVidRstWhyNameErr`，只有错误位一档按引擎不同。

`RkgVidRstPf(Why, PendingFault)` 给三个引擎的复位决定要不要报页错误：`Why` 是页错误那一档、或者这次复位之前本引擎已经记下一份故障现场（`Eng[i]` 的 `VidPfPending`）时返回 1。后一种的典型是编码核"故障之后由硬件看门狗或软件超时结束作业"的两次复位：现场已经记下，复位之后没有别人再报它。

`RkgVidResetPlan` 的四行结果：

| 软复位 | 允许硬复位 | `Soft` | `Hard` | `Fail` |
|---|---|---|---|---|
| 成功 | 是 | 1 | 1 | 0 |
| 失败 | 是 | 1 | 1 | 1 |
| 失败 | 否 | 1 | 0 | 1 |
| 成功 | 否 | 1 | 0 | 0 |

视频引擎的复位恒传"允许硬复位"，因此每次复位都在软复位之后硬复位并重新打开两组分页（理由见 [design.md](design.md) 的"复位的六步"）。`Fail` = 1 表示软复位没有完成，硬复位是唯一的退路；不允许硬复位时直接把视频标为失效。

`RkgVidSubmitPlan` 的两个入参是"本引擎复位待处理"（`Eng[i]` 的 `VidResetAsk`）与"整卡复位进行中"（`Eng->Tdr.Active`）：后者非 0 时回 `DEFER`，否则前者非 0 时回 `HOLD`，都为 0 时回 `RUN`。`HOLD` 的作业仍然校验、入队，不置不执行、不置"等复位"；推队列（`vidJobPump`）在"复位待处理"非 0 时放锁返回，不启动、不写拒绝行、不计 `VidRefused`。`DEFER` 的作业置不执行与拒绝两个标志、置"等复位"、入队之后用同一判据复查一次（为 `RUN` 且队列干净时放开并推队列）。

`vidRecoverGated` 过了本引擎的互斥之后调唯一的复位体 `vidRecoverRun`；动作清单由 `RkgVidRstActionsEng` 给出，三个引擎都是上表的六步。`RkgVidAdapterPlan` 的两个入参是这个引擎的 `VidRstInit` 与"在运行"标志，都为 1 时回 `RKG_VID_ADAPTER_RECOVER`。`RkgVidRestartPlan` 的四个入参是"在运行"、整卡复位失败、"已失效"与本次窗口里复位体没有完成（`VidRstLastFail`：`RkgVidTdrReset` 对每个引擎先清 0，`vidRecoverGated` 按复位体的返回值写），按 `PURGE`、`FAIL`、`KEEP`、`RESUME` 的先后取第一档成立的。复位体失败而单元不标失效的两种情形（"能否访问"判定不通过、空页目录分配失败）同样取 `KEEP`：单元没有复位过，不能放开"等复位"。

失败作业补写写表的限次是作业描述的 `DumpFirst`（`RkgVidJobVdec0`、`RkgVidJobAv1` 为 16，`RkgVidJobVenc` 为 2），由引擎描述的 `Job` 引用。理由见 [design.md](design.md) 的设计选择表：一张编码写表 169 行，2 个是 338 行，与解码的 16 × 22 = 352 行相当。

`RkgVidJobDumpFull` 给作业描述与"第几个失败的作业"（从 1 数起），返回 1 表示补写整张表、0 表示只计数：编码核 0 的第 1、2 个为 1，第 3 个起为 0；vdec0 与 AV1 的前 16 个为 1，第 17 个起为 0；第 0 个与作业描述为 NULL 时为 0。`driver/vdec.c` 的 `vidJobDump` 用它（作业描述取本引擎描述的 `Job`），单测按字面值核对。

## 2. `ResetEngine`

`driver/ddi_tdr.c` 的 `RkgDxgkResetEngine`（`RkgErResetVideoNode`）对节点表里有单元的节点按节点表取引擎，调 `RkgVidRecoverEngine`；节点 0 交 `driver/engreset.c` 的 `RkgEngineResetRun`，路径逐字不变。写一行 `W`（`tdr: ResetEngine node <n> (video decode|encode, <单元名>): last aborted fence ...`：节点、最后被中止的栅栏号、已中止的作业数、该引擎的复位次数）并回 `STATUS_SUCCESS`。硬件调度的 `ResetHwEngine` 恒为节点 0，只走 `RkgEngineResetRun`。引擎 2 失败只把编码标为失效，vdec0 与 AV1 不受影响。

| 步 | 动作 | 返回 |
|---|---|---|
| 1 | 该引擎不在运行、正在下电，或视频从没上电 | `STATUS_SUCCESS`（没有可复位的东西） |
| 2 | 整卡复位进行中（`Tdr.Active`） | `STATUS_SUCCESS`（整卡复位自己会复位视频单元） |
| 3 | 该引擎已有复位在执行（`VidResetRun`） | `STATUS_SUCCESS`（并进那一次，计数 `VidRecoverBusy`；不等前一次做完） |
| 4 | 按第 1 节该引擎的清单执行 | — |
| 5 | 复位失败 | `STATUS_SUCCESS`，该引擎标为失效（AV1 只在复位表、`swreg0` 核对与 VSI 打开分页失败时标失效；编码核在软复位、CRU 复位、`0x000` 核对与打开分页失败时标失效） |

- 恒返回 `STATUS_SUCCESS`：返回失败会让系统做整卡恢复，而视频是可选功能。
- 复位体持 `CtlLock`（工作项与 `ResetEngine` 两条路都取它）；整卡复位那一条不取（见第 5 节）。
- 复位请求排不进（复位工作项没有分配成功，或正在下电）时不置"复位待处理"：这一次复位不会有人做，置了没有人清，此后每个提交都留在队列里不启动、节点停住。工作项分配失败已经写过一行 `E`，提交侧按平常的路径继续执行；下电之后由下电链清队列。
- "等复位"在下电链留下时，上电链的上电步骤之后清一次（队列没清干净时保留并写一行 `W`）。
- "复位待处理"（`VidResetAsk`）在 `vidRstRequest` 把复位排进工作项时就置 1（DPC 到工作项开始之间那一段也按"进行中"处理），`vidRecoverGated` 取得 `VidResetRun` 之后再置一次、在该引擎的 `UNBLOCK` 步之前清 0：四条入口都经由这一处，提交侧（`RkgVidSubmitPlan`）、推队列（`vidJobPump`）与引擎状态（`QueryEngineStatus`）因此在整个复位期间都按"进行中"处理。清 0 之后都推一次队列：复位体的 `PUMP` 步、`RkgVidTdrRestart`、上电链之后运行时电源的推队列、第二引擎提交之前的 `vidRstPrepare`（整卡复位进行中时不推）。提交入口不取 `CtlLock`；挡住启动的是这个标志与"等复位"，不是锁。
- `LastAborted` 出参：这一次复位里最后一个被中止的作业的栅栏号（该引擎的 `VidAbortLast`，入口先清 0）；没有中止的作业时是该节点最后上报完成的栅栏号（`VidLastFence`），不回 0。两者按 32 位栅栏号的回绕比较取较大的一个。

## 3. `QueryEngineStatus`

| 状态 | `Responsive` | `EngineStatus` |
|---|---|---|
| 该引擎在运行、没有作业在执行 | `TRUE` | 全 0 |
| 该引擎在运行、队首有作业在执行 | `TRUE` | `StallMs` 为该作业已执行的毫秒数 |
| 该引擎复位待处理或正在进行 | `FALSE` | 全 0 |
| 该引擎关闭、上电失败或标为失效 | `TRUE` | 全 0 |

节点 1、2、3 都取 `RkgVidJobElapsedMsOf` 与 `RkgVidResettingOf`，传入各自的引擎号（节点 1 为引擎 0，节点 2、3 为引擎 1、2）。不响应只在复位的那一小段时间里成立：视频没有可 ping 的固件，长期报不响应会使系统做整卡恢复。

## 4. 计数器

| 计数器 | 位置 | 含义 |
|---|---|---|
| `VidTimeout` | `Eng[i]` | 本引擎超时的作业数（定时器 DPC 计数） |
| `VidRecover` | `Eng[i]` | 本引擎开始过的复位次数 |
| `VidRecoverSoft` | `Eng[i]` | 本引擎软复位成功的次数（引擎 0 与引擎 3 有软复位；引擎 1、2 恒 0） |
| `VidRecoverHard` | `Eng[i]` | 本引擎单元复位成功的次数（引擎 0 是硬复位，引擎 1 是 `RkgVidAv1Reset`，引擎 2 是 `RkgVidVencReset`） |
| `VidRecoverFail` | `Eng[i]` | 本引擎复位失败、单元标为失效的次数 |
| `VidRecoverBusy` | `Eng[i]` | 本引擎已有复位在执行而并进那一次的请求数 |
| `VidJobAborted` | `Eng[i]` | 本引擎复位时被中止并已上报完成的作业数 |
| `VidAbortLast` | `Eng[i]` | 其中最后一个的栅栏号（`LastAborted` 的来源） |
| `VidSubmitHold` | `Eng[i]` | 本引擎复位期间到达、留队等复位的提交数（`HOLD`；原因行只写第一次） |
| `VidSubmitDefer` | `Eng[i]` | 整卡复位期间登记延迟完成的提交数（`DEFER`；原因行只写第一次） |
| `VidRstAgain`、`VidRstAgainWhy` | `Eng[i]` | 工作项已开始执行之后又来了一次复位请求（标志，`VidRstLock` 保护）与它的原因：例程返回之前按 `RkgVidRstRequeue` 再排一次 |
| `VidRstWorkFail` | `Eng[i]` | 本引擎工作项没能建立的次数（驱动对象没有登记，或池分配失败） |
| `IrqVdec0Count[8]` | `GPU_VIDEO` | 已有的计数：`0x380` 的 bit2～bit9 各自置起的次数（由中断分派维护，本模块读它写日志，不新增；只属于引擎 0） |

`Eng[i]` 指 `GPU_VIDEO` 的 `Eng[0]`（vdec0 / 节点 1）、`Eng[1]`（AV1 / 节点 2）或 `Eng[2]`（编码核 0 / VEPU580 的节点）：每个引擎一套计数，`ResetEngine` 的 `LastAbortedFenceId` 取被复位那个引擎的 `VidAbortLast`。


## 5. 整卡复位

| 入口 | 位置 | 动作 |
|---|---|---|
| TDR 的 `ResetFromTimeout` | `driver/ddi.c` 的 `RkgDxgkResetFromTimeout` | 第 ①～④ 步之后调 `RkgVidTdrReset`：对每个引擎停计时器，按 `RkgVidAdapterPlan` 走它的复位体或只清队列 |
| TDR 的 `RestartFromTimeout` | `driver/ddi.c` 的 `RkgDxgkRestartFromTimeout` | 调 `RkgVidTdrRestart`：对每个引擎清"复位待处理"，按 `RkgVidRestartPlan` 报掉登记的延迟完成并推队列，或在失败时把单元标为失效 |
| 慢复位（原因 7） | `driver/reset.c` 的 `RkgResetRun` | 第 ①～⑧ 步之后调 `RkgVidSlowReset`（经 `RKG_CORE_HOOKS.VidSlowReset`）：对每个引擎按 `RkgVidAdapterPlan` 走它的复位体或只清队列 |

- 两条 TDR 入口与慢复位都不重新上电视频单元：电源域与时钟在上电链里已经打开，整卡复位只复位 GPU 的控制器与固件。
- 整卡复位期间提交一律回 `STATUS_SUCCESS` 并登记延迟完成（`RkgVidSubmitPlan` 的第二个入参非 0 时回 `DEFER`，不论本引擎是否复位待处理）。
- 整卡复位失败、引擎判死时在运行的视频单元同样标为失效。

## 6. 日志行

| 时机 | 级别 | 内容 |
|---|---|---|
| 定时器到期 | `W` | 提交栅栏号、进程号、从启动位起算的微秒数、预算 |
| 超时收尾（FAIL 路径） | `E` | 提交栅栏号、已执行的微秒数、预算、进程号 |
| 解码核报错误位或硬件超时 | `E` | 见[作业执行与完成的接口](../jobs/reference.md)第 7 节：栅栏号、判定名、进程号、`0x380`、错误位与两组 IOMMU 的读数；随后排一次复位（原因 `decoder error`） |
| 复位开始 | `W` | 原因、动作个数、要不要上报页错误（`the page fault is reported after the completions` 或 `no page fault to report`；不上报而有 IOMMU 读数的引擎某一组 `INT_RAWSTAT` 带页错误或总线错位时，这一段改写 `the iommu raw status has fault bits 0x<位> that no interrupt reported (masked, not counted)`，位由 `RkgVidRstRawFault` 求出，只写出、不计入页错误次数）；引擎 0 另带 `before:` 之后两组 IOMMU 的 `STATUS`、`INT_RAWSTAT`、`INT_MASK`、`PAGE_FAULT_ADDR`（组 0/组 1），引擎 1 的行首写 `engine 1 (node 2)` 并写明 AV1 复位与 VSI 分页重开排在清队列之后 |
| 清队列 | `W` | 原因、清掉的个数、首末栅栏号、补报的个数 |
| 扣留的影子页表 | `W` | 原因、进程号、栅栏号、还给它还是继续扣着（只有引擎 0） |
| 软复位与硬复位 | `I`、`E` | 步号、寄存器偏移、写值（由复位步骤表写）；每次复位都有 `reset-soft` 与 `reset-hard` 两组 `D` 行与 `video: reset soft done`、`video: reset hard done; paging reopened on both groups`（只有引擎 0） |
| AV1 的单元复位 | `I`、`E` | `video: av1 reset done: hwid 0x<读数>` 或失败行（`RkgVidAv1Reset`，只有引擎 1 的复位体调用） |
| 复位完成 | `I` | 引擎 0：原因、被中止的作业数与最后一个的栅栏号、软复位与硬复位的次数；`after:` 之后是复位之后两组 IOMMU 的 `STATUS`、`INT_RAWSTAT`、`INT_MASK`，以及中断分派的累计计数（`irq isr` 与按本单元实有的 IOMMU 组数写的页错误读/写次数：两组的单元写 `group 0` 与 `group 1`，一组的单元只写 `group 0`）。引擎 1：`vdec: engine 1 (node 2): engine reset (<原因>) done: <N> job(s) aborted (last fence <F>); node 2 resumes` |
| 复位完成之后 | `I` | 作业侧的汇总行 `vdec: jobs: ...`（节点数、作业计数、拒绝计数、超时计数、最后状态位，即 `gpudiag state` 的 `video_jobs` 解的那一行）。行文与字段见[作业执行与完成的接口](../jobs/reference.md)第 8 节 |
| 复位失败 | `E` | 原因、该引擎标为失效；引擎 1 的复位表、`swreg0` 核对与 VSI 打开分页失败标失效，表页分配失败与"能否访问"判定不通过只停队列；引擎 2 的失败只关编码 |
| 已有复位在执行 | `W` | 新请求的原因（并进那一次） |
| 复位期间到达的提交留队（`HOLD`） | `I` | `vdec: submit <F> on video context <上下文>: the video engine is being reset: the job is queued and starts after the reset (the same reason is only counted after this)`：每个引擎只在 `VidSubmitHold` 第一次为 1 时写，之后只计数 |
| 整卡复位期间到达的提交登记延迟完成（`DEFER`） | `W` | `vdec: submit <F> on video context <上下文>: the video engine is being reset (resetting <0/1>, adapter reset 1): STATUS_SUCCESS and a deferred completion (the same reason is only counted after this)`：每个引擎只在 `VidSubmitDefer` 第一次为 1 时写，之后只计数 |
| 放开"等复位"的条件不成立 | `W` | 原因、留着的标志（清队列超时，或队首还带着"已判故障"）；引擎 1 另带引擎号与节点序 |
| 上电时清掉上一次下电留下的"等复位" | `D` | — |
| 上电时"等复位"保留（队列没清干净） | `W` | 队列里还有作业、队首带"已判故障" |
| 窗口已解映射时下电、扣留的影子页表不还 | `W` | 进程号、栅栏号 |
| 影子页表扣不上（只有一个槽） | `W` | 两个进程号与栅栏号 |
| 整卡复位失败 | `E` | 视频标为失效、队列停下、作业按失败上报 |
| 整卡复位期间收到单引擎复位 | `W` | 节点序（整卡复位拥有视频单元） |
| 编码核复位开始 | `W` | `video: venc engine reset (<原因>): <N> step(s)`，要不要上报页错误，以及 `before:` 之后编码核两组 IOMMU 的 `STATUS`、`INT_RAWSTAT`、`INT_MASK`、`PAGE_FAULT_ADDR`（组 0/组 1） |
| 编码核复位完成 | `I` | `video: venc engine reset (<原因>) done: <N> job(s) aborted (last fence <F>), hard <H>, node <N> resumes; after: ...`（`after:` 之后是复位之后两组的四个读数） |
| 编码核复位失败 | `E` | 原因、编码标为失效或只停队列、节点停住、`vdec0` 与 AV1 不受影响；`RkgVidVencReset` 自己的失败行带阶段、寄存器组、偏移、期望值与最后读数 |
| 编码核看门狗结束了判过故障的作业 | `E` | `video: venc job <F> ended by the hardware watchdog after a page fault (0x02c = ..., group <G> addr ...): pid ...`；随后按失败上报并排一次页错误那一档的复位 |
| 编码核的清队列 | `W` | `vdec: encoder reset (<原因>): <N> job(s) dropped from the queue (first fence ..., last fence ...)`，与引擎 0、1 的清单同形，原因文字用 `encoder reset (...)` |
| 复位工作项等不到归零 | `W` | 等了多少毫秒、保留的指针 |
| 复位工作项分配失败 | `E` | 只写第一次 |
| 驱动对象没有登记，复位工作项不分配 | `W` | `vdec: engine <序> (node <序>): no driver object registered by DriverEntry (RkgDispDriverObject() = NULL): no engine reset work item …`，只写第一次；生产代码里 `DriverEntry` 无条件登记，只有主机单测走到这一支 |

程序输出使用英文。
