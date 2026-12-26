# 垂直同步中断的设计

本文件写中断的接入顺序、ISR 与 DPC 的分工、`ControlInterrupt`、数据归属与并发规则。

寄存器偏移、中断位与系统规则见 [platform.md](platform.md)。

## 接入与使能

上下文在 `RkgDispCreate` 里建：`GpuDisplay` 与 `Vop2Irq` 任一非 0 时建（纯函数 `RkgDispCalcContextWanted`）。StartDevice 本体成功返回后才访问中断寄存器。

写不写中断寄存器由纯函数 `RkgDispCalcIrqSetup(有上下文, VOP2 已映射)` 决定，初始化与恢复接管时的重设都调它：没有上下文时直接返回；有上下文而没有映射时不写，记一行原因；两者都有时写。

顺序固定，不能调换。整段持 `Disp->Lock`：

1. 给 VP0～VP3 的 `INT_EN` 写已知位的屏蔽值。
2. 给 VP0～VP3 的 `INT_CLR` 写已知位的清源值。
3. 读 `SYS0`、`SYS1` 的 `INT_EN` 与 `INT_STATUS`，给两组的 `INT_EN` 写低半字全部位的屏蔽值，再按读到的状态写
   `INT_CLR`。
4. 给两组的 `INT_CLR` 写总线错误位 `BUS_ERRPR`（bit1）的清源值，再给 `INT_EN` 写它的使能值（都是 `0x00020002`）。
5. 按 `RkgDispCalcIrqInitEnable(旧镜像)` 更新 `Disp->Irq.IrqEnable`：总置 `FS_FIELD`，旧镜像有 `RKG_DISP_IRQ_PORT1`
   或 `RKG_DISP_TGT_BIT_DP` 时保留那一位。
6. 按镜像写三个 VP（见[镜像与三个 VP 的使能](#镜像与三个-vp-的使能)）：VP2 开；镜像含 `RKG_DISP_IRQ_PORT1` 时
   VP1 也开；含 `RKG_DISP_TGT_BIT_DP` 时 VP0 也开。

- 先清后开是电平中断的规矩，否则一开就中断风暴。
- 先记镜像再开硬件，使能后立刻来的 DPC 按已使能处理。
- 第 3、4 步照参考：参考在启用 VOP2 时清并使能两组的总线错误位，ISR 读清两组状态并报错
  [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:927-934、2429-2439]。系统中断与 VP 中断共用一根中断线：
  先整组屏蔽并清一次，固件留下的使能与状态位就不会把中断线留住；之后只开总线错误位，ISR 认得它（见
  [系统中断：总线错误](#系统中断总线错误)）。偏移与位号见 [platform.md](platform.md)。
- 初始化那一行写出屏蔽前 `SYS0`/`SYS1` 的读数、总线错误位的使能写值与两组至今的次数、两个口的使能写值、镜像从多少
  变到多少、为什么，见 [reference.md](reference.md#日志行)。
- 只设 `Vop2Irq`、没有显示源时也照样使能：ISR 只计数，DPC 不上报。
- VOP2 没映射时不写寄存器，返回 `STATUS_DEVICE_NOT_READY` 并记一行 'W'。
- 初始化失败只降级：StartDevice 的返回值不看它。
- 第二个口（VP1）平时不在这里开：VP1 点亮并确认在运行之后由 `RkgDispIrqPort1(Disp, TRUE)` 开，进待机或关输出
  前由 `RkgDispIrqPort1(Disp, FALSE)` 关。目标 2 的 VP0 同理，由 `RkgDispIrqVp0OnDemand` 按目标 2 是否在出帧开关。
- `RKG_DISP_IRQ_PORT1` 记的是"本口在运行"，不是全局开关；全局开关还关着时只记意图，由中断初始化或
  `ControlInterrupt` 补开。
- 第二个口与中断初始化谁先谁后，结果都是镜像 `0x60`、VP1 已开：
  - 先点亮：`StartDevice` 里接上第二台时全局开关还关着，只记 `0x40`；初始化保留这一位并开 VP1。
  - 先初始化：镜像已有全局位，点亮时 `RkgDispIrqPort1` 直接开 VP1。
- 初始化丢掉 `0x40` 的后果：VP1 再没人开，第二个口的翻页等不到垂直同步，超时恢复连发后蓝屏 `0x116`。
  开发板实测。板上原文见 [testing.md](testing.md#初始化保留第二个口的请求)。

## 恢复接管时的重设

适配器回到 D0 时，固件可能改过 `INT_EN`。恢复入口放掉 `Disp->Lock` 之后调 `RkgDispIrqRearm`，让硬件回到镜像记下的状态。写不写与设备启动时的初始化用同一个判定 `RkgDispCalcIrqSetup`：有显示上下文且 VOP2 已映射就写，不看 `GpuDisplay` 与 `Vop2Irq` 各自的取值。只设 `Vop2Irq`（`GpuDisplay` 0）时恢复入口不做接管，但同样调重设；这时系统不调 `ControlInterrupt`，镜像停在初始化的 `0x20`，重设重新打开 VP2。恢复入口见[休眠恢复后的重新接管](../../boot-bugcheck/resume-takeover/README.md)（`DSP-BOOT-RESM`）。

整段持 `Disp->Lock`：

1. 与初始化的第 1～4 步相同：屏蔽并清 VP0～VP3 的已知位与 `SYS0`/`SYS1` 的全部位，再开两组的总线错误位。
2. 读镜像 `Disp->Irq.IrqEnable`。
3. 按镜像写三个 VP，开哪几个由 `RkgDispCalcIrqRearmPorts(镜像)` 决定：

   | 镜像 | 含义 | VP2 | VP1 | VP0（目标 2） |
   |---|---|---|---|---|
   | `0x00` | 系统关着垂直同步中断，没有口在运行 | 保持屏蔽 | 保持屏蔽 | 保持屏蔽 |
   | `0x20` | 系统开着，第二个口没有在运行 | 开 | 保持屏蔽 | 保持屏蔽 |
   | `0x40` | 系统关着，第二个口在运行 | 保持屏蔽 | 保持屏蔽 | 保持屏蔽 |
   | `0x60` | 系统开着，第二个口在运行 | 开 | 开 | 保持屏蔽 |
   | `0x80` | 系统关着，硬件翻转队列还有待回放的项 | 开 | 保持屏蔽 | 保持屏蔽 |
   | `0x24` | 系统开着，目标 2 在运行 | 开 | 保持屏蔽 | 开 |
   | `0x64` | 系统开着，第二个口与目标 2 都在运行 | 开 | 开 | 开 |

- 镜像不改。系统恢复后不重发 `ControlInterrupt`，镜像记的是系统上一次设下的开关与各 VP 是否在运行；重设只让硬件与它一致。
- 不用初始化函数的原因：`RkgDispIrqInit` 总置镜像的 `FS_FIELD`。系统关着垂直同步中断时用它，硬件被打开，DPC 也按镜像上报系统没有要的垂直同步。
- 重设之后系统再开、关垂直同步中断，结果与没有恢复过相同：镜像为 `0x40` 时重设不开 VP1，系统开中断时由 `ControlInterrupt` 补开。
- VOP2 没映射时不写寄存器，返回 `STATUS_DEVICE_NOT_READY` 并记一行 'W'。
- 重设写一行日志，写出镜像与三个 VP 写入的 `INT_EN`，见 [reference.md](reference.md#日志行)。

## 镜像与三个 VP 的使能

`Disp->Irq.IrqEnable` 是三个 VP `INT_EN` 的唯一依据：`FS_FIELD` 位是系统的 `CRTC_VSYNC` 开关，`RKG_DISP_IRQ_PORT1` 是
"第二个口在运行"，`RKG_DISP_TGT_BIT_DP`（位图 bit2）是"目标 2 在运行"，`RKG_DISP_IRQ_HWFQ_HOLD`（`0x80`）是"硬件翻转
队列还有待回放的项"，位 8～10 是每个目标的行标志 1 是否在用（位号 8 加目标号，右移 8 位就是端口位图）。改它的有初始化、
恢复重设、`RkgDispIrqPort1`（第二个口点亮与待机）、`ControlInterrupt` 与周期帧通知的建与毁；保持位的工作项也在锁内改
`RKG_DISP_IRQ_HWFQ_HOLD`。各方都在 `Disp->Lock` 内做同样两步：

1. 改镜像（`InterlockedExchange`，DPC 不取锁读它）。
2. 在中断同步里按纯函数 `RkgDispCalcIrqPortAct(旧镜像, 新镜像, 口)` 写三个 VP（`口` 取 0、1 或
   `RKG_DISP_TGT_DP`），再由 `RkgDispIrqVp0Reconcile` 按当前镜像收尾 VP0；写寄存器在中断同步里做，
   PASSIVE 与 DISPATCH 的调用方经 `RkgDispMpoRecSync` 进入。写寄存器不能只靠持锁：`RkgDispIrqVp0OnDemand`
   在锁外改镜像的目标 2 位，两方的写入必须与 ISR 互斥才收敛：

   | 结果 | 条件 | 写法 |
   |---|---|---|
   | `ACT_MASK` | 新镜像下本 VP 不开 | 写帧开始（场）位的屏蔽值；已屏蔽时再写一次 |
   | `ACT_KEEP` | 前后都开 | 不写，免得清掉一次 ISR 尚未认领的帧开始（场） |
   | `ACT_OPEN` | 由关变开 | 先写 `INT_CLR` 清这一位的 pending，再写使能值 |

   本 VP 开不开按 `RkgDispCalcIrqRearmPorts(镜像)`：有 `FS_FIELD` 或 `RKG_DISP_IRQ_HWFQ_HOLD` 时开 VP2，再有
   `RKG_DISP_IRQ_PORT1` 时开 VP1，再有 `RKG_DISP_TGT_BIT_DP` 时开 VP0；行标志 1 的位单独出现时打开本目标的 VP，
   与上面几个条件同时出现时不开新的 VP。初始化与恢复重设刚整组屏蔽过，旧镜像按 `0` 传。

- 行标志 1 的加入不改变 `ACT_*` 的判定：前后都开仍是 `KEEP`。只有这一位变化时，`RkgDispIrqApply` 另写一笔只带
  这一位的 `INT_EN`（写使能与数据位都只带它），不改帧开始（场）位——系统可能正屏蔽着它，整字重写会把它重新打开。
- 结果：任意先后次序下，硬件都等于 `RkgDispCalcIrqRearmPorts(镜像)`。
- 持锁的原因：第二个口的"置镜像位 → 判全局位 → 写 VP1"与 `ControlInterrupt` 的"清全局位 → 屏蔽两个口"交错时，
  VP1 会在系统关着垂直同步期间被打开；反向交错时待机的 VP1 被打开。改镜像的各方共用一把锁后不再交错。
- `ControlInterrupt` 在 PASSIVE 调用，可以等锁 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-second-level.md:13-25]。
  `Disp->Lock` 是 KMUTEX，同一线程可重入：点亮与待机的调用方已持锁，`RkgDispIrqPort1` 再取一次不会死锁。
- 热插拔线程持锁点亮第二个口时，`ControlInterrupt` 等到它放锁才返回。
- 目标 2 的位由 `RkgDispIrqVp0OnDemand` 收尾（翻页之后与每个 DPC 各调一次）：它不取锁，只用 `Interlocked` 改镜像的
  这一位，再按镜像收尾 VP0 的 `INT_EN`。这两步都在中断同步里（DISPATCH 或更低的调用方经 `RkgDispMpoRecSync` 进入，
  DIRQL 的翻页调用方已在同步里），开不开只有一个判据 `RkgDispIrqVp0Reconcile`：`RkgDispCalcIrqRearmPorts(镜像)` 含
  目标 2 时开，读到的硬件已与判据相同则一笔不写，与 `RkgDispIrqApply` 对 VP0 的结论相同。与持有锁的四方交错时
  两边各自按镜像写，最后写入之后硬件都等于这个判据，不会停在镜像要开而 VP0 屏蔽的状态。

## ISR

位置在 GPU 三路中断与 `HwOn` 判断之前。

- 理由：VOP2 与 GPU 不同电源域，GPU 断电时 VOP2 中断仍会来。
- 放在 `HwOn` 之后会被当成断电时的中断丢弃。

分支的判定与动作：

| 步骤 | 动作 |
|---|---|
| 1 | 三个 VP 各读自己的 `INT_STATUS`（VP2、VP1、VP0；目标 2 没在出帧时 VP0 只清源、不记账） |
| 2 | 行标志 1 与帧开始（场）位都没置起就跳过，不认领 |
| 3 | 清源写本次读到的全部已知位 |
| 4 | 行标志 1 置起时记一次周期帧通知的中断并置本目标的待报位；帧开始（场）位没置起时到此返回 |
| 5 | 两个口取中断时间（`KeQueryInterruptTimePrecise`，100 ns 单位）存入本口的 `PortVsync100ns[口]`，与上一次相减得本口一帧的长度 `PortPeriod100ns[口]`；另取一次 `KeQueryPerformanceCounter` 存入 `Hwfq.Clk[口]`，相邻两次之差是本口的帧长，这次取到的计数也存进 `Hwfq.IsrNow` |
| 6 | 第一个口另把 `VsyncCount` 加 1 |
| 7 | `IsrCount` 加 1 |
| 8 | 本目标有周期帧通知时读一次 `dsp_vcnt` 记作帧开始行 |
| 9 | 源在线时置本目标的待报位；各源做生效确认（`RkgDispIsrConfirm`），之后由帧长引擎写这一帧的总行数，再调 `RkgDispHwfqIsr` 回放已到时的翻页 |
| 10 | 任一个 VP 认领就调 `DxgkCbQueueDpc` 并返回 `TRUE` |

- 硬件翻转队列的帧开始计数与帧长（`Hwfq.Clk`）与 `PortVsync100ns`、`PortPeriod100ns` 分开记：后两个是 100 ns 的中断时间，供扫描行查询与刷新率用；系统的 `TargetFlipTime` 用 `KeQueryPerformanceCounter` 的计数，两种单位不能混用。目标 2 的帧开始记在 `Clk[RKG_DISP_TGT_DP]`。
- 第 9 步在生效确认之后做：这一帧刚确认的一笔已经搬成已生效，回放不会与它抢同一笔写组。帧长引擎的写排在回放之前，回放的翻页按这一帧的当前行决定总行数；回放与写翻页日志在本模块里完成，见[硬件翻转队列的设计](../hw-flip-queue/design.md#DSP-SCAN-HWFQ-EXEC%20帧开始时的执行)。
- 第 3 步清掉全部已知位，因为未使能前设过的位会把电平线留住。
- 第 5 步的帧长只在有上一次且时钟前进时更新，免得把 0 或回绕值当成周期。
- 行标志 1 只记中断与待报位，不经过帧长与生效确认；它的日志与类型 14 上报在 DPC，见[周期帧通知的设计](../periodic-frame/design.md#DSP-SCAN-PFN-IRQ%20中断与上报)。
- 帧开始行只在目标有周期帧通知时读；没有通知的口不读这一笔寄存器，帧开始分支与没有这个功能时相同。
- 相邻两次帧开始（场）的间隔就是一帧的长度，扫描行查询按它把时间换成行。
- 两个口各量自己的帧长：扩展时两个口的刷新率可以不同，共用一份会互相覆盖。扫描行查询按目标取本口那一份；模式与 VidPn 按 `PortPeriod100ns[0]` 报第一个口固件模式的刷新率。目标 2 不量帧长。
- 待报位按目标：端口 p 的帧开始置目标 p，VP0 的帧开始置 `PEND_TARGET2`。两个口各自点亮时各置自己那个目标，复制与扩展相同。
- 翻页的生效确认逐口做：本口 `CFG_DONE` 位已自清时把读到的本源写组发布序号记成本口的锁存序号 `MpoLatchSeq`；目标 2
  的锁存序号记在 `MpoLatchDp[源]`（读 `CFG_DONE` 的 VP0 位）。需要确认的口与目标 2 都锁存到了待生效那一笔的序号，
  这一笔整笔生效，判定见[翻页 › 生效确认](../flip/design.md#生效确认)。
- 规则：不写日志、不分配、不拿锁，不调会睡眠的函数。

### 系统中断：总线错误

两个口的分支之后，ISR 每次都读 `SYS0`、`SYS1` 的 `INT_STATUS`：

1. 读到非 0 就按读到的值写 `INT_CLR`（参考同样整值清），并把这个值记进 `BusErrStatus[组]`。
2. 纯函数 `RkgDispCalcSysIrqClaim(SYS0, SYS1)` 回两组里总线错误位 `BUS_ERRPR` 置起的那几组；那几组的 `BusErrCount[组]`
   加 1，ISR 认领并排 DPC。别的位只清，不认领。
3. DPC 第一次看到计数非 0 时写一行 W（`disp.irq: vop2 bus error (BUS_ERRPR): …`），之后只计数。计数也写在初始化与恢复
   重设两行里；`RkgDispIrqStateFill` 把计数与最近的状态填成诊断块 `RKG_DISP_IRQ_STATE`（`driver/dispout_diagout.h`），由 0xE03
   的第 8 个追加块（出参偏移 1096）导出，`gpudiag disp` 打成 `vop2 irq` 一行。计数在显示上下文里，每次设备启动以来累计。

总线错误说明 VOP2 取扫描缓冲或写回缓冲时 AXI 总线出错（地址不在映射里、从机报错）。参考在 ISR 里同样只报错、不做恢复
[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2429-2439]。拆除显示上下文之前，`RkgDispDestroy` 在关
`FS_FIELD` 之后调 `RkgDispIrqSysOff` 屏蔽并清两组：上下文清空之后 ISR 不再读 VOP2，开着的总线错误位会把电平中断线留住。

## DPC

在 `DxgkCbNotifyDpc` 之前调，排在同一 DPC 的末尾。

- 先取走 `IsrPending`；没有垂直同步待报就返回。
- 周期帧通知的帧开始行日志与类型 14 上报由 `RkgDispPfnDpc` 在同一个 DPC 里做，排在取 `IsrPending` 之前；它们的上报与 `CRTC_VSYNC` 的开关无关。行与计数见[周期帧通知的参考](../periodic-frame/reference.md#日志行)。
- 没有显示源、或帧开始（场）位已关时不上报。
- 待报位按目标：`PEND_TARGET0` 报目标 0，`PEND_TARGET1` 报目标 1（各由自己那个口的帧开始置），`PEND_TARGET2`
  报目标 2（由 VP0 的帧开始置）。
- 每个待报的目标 t：提供像素的源是 `Tgt[t].Feed`。源的 `TargetMask` 含 t 且目标 t 没有关停时报一张：复制时源 0
  的位图是 `0x3`，同一张 `ScanPa` 报目标 0、1；仅目标 1 时是 `0x2`；目标 2 时是 `0x4`。
- 关停是两种（纯函数 `RkgDispCalcVsyncOffTargets`）：`PortPowerOff` 非 0；或在某个源的位图里，而本目标没有
  就绪（拔线到系统重新提交之间、点亮失败、目标 2 的子设备 D3）。两种都由 `RkgDispDpcReportOff` 在任一出帧的
  口的这次垂直同步里代报；集合变化时写一行 I，`OffReports` 的计数也写在这行里。目标 2 没有 HDMI 口那种关停位，
  `DpAppliedValid` = 0 使就绪位图没有 bit2，经第二条进集合；整张卡没有出帧口时由合成 DPC 代报。
- DPC 开头另调一次 `RkgDispIrqVp0OnDemand`：目标 2 的 VP0 的 `FS_FIELD` 按"目标 2 在出帧"与镜像的全局位收尾。
- 在"没有显示源、或帧开始（场）位已关时不上报"之前收尾硬件翻转队列的保持位（`RkgDispHwfqHoldSettle`）：镜像与队列状态不一致时排一次工作项，清或置 `RKG_DISP_IRQ_HWFQ_HOLD`，并按镜像重写三个 VP。系统关着 `CRTC_VSYNC` 时 DPC 走不到上报那一段，保持位必须在这里收尾。
- 已声明硬件翻转队列时，类型按[硬件翻转队列的完成上报](../hw-flip-queue/design.md#DSP-SCAN-HWFQ-RPT%20完成上报与中断目标)判：本源至少一层有日志缓冲、现在扫的这一帧带非 0 编号时报类型 18，每层一项 `{层号, 下一条要写的日志下标}`；否则按本节上面的类型 3 或 10。中断目标不让上报时 ISR 仍然回放与写日志，DPC 写一次原因。
- DPC 末尾依次写出硬件翻转队列积累的原因行与统计行（`RkgDispHwfqLogDrain`、`RkgDispHwfqStatsDrain`）。
- 只报 ISR 确认过的扫描地址；地址不可用就不报，免得系统按不存在的地址安排翻转计时。
- 拓扑变化后的第一次上报写一行 I（目标、提供节拍的端口、源与源的位图）；需要确认的口集合变化时也写一行
  （`disp.flip: … flip confirm …`，见[翻页的 reference](../flip/reference.md#日志行)）。
- 上报内容固定：类型 `CRTC_VSYNC`、目标号 = t、物理地址 = 提供像素的源当前扫描地址。
- 上报经 `RkgNotifyInterrupt`，内部走同步例程 → `DxgkCbNotifyInterrupt` → `DxgkCbQueueDpc`。
- 为什么必须经过这条路：`DxgkCbNotifyInterrupt` 只能在 ISR 或同步例程里调，之后必须排 DPC，见
  [上报必须配 DPC](../../../external/dxgkrnl/flip-vsync.md#垂直同步的上报)。
- 目标号为什么必须对：系统拿通知里的 `VidPnTargetId` 与翻页项的目标号比对，不等就认为这次垂直同步不属于那张翻页；
  恒报目标 0 会让目标 1 的翻页队列超时（`0x117`/`0x116`）。依据反汇编，那条比对在 `dxgmms2`
  的 `VidSchiIsExpectedVSyncCookie` 里。

## ControlInterrupt

- 只实做 `CRTC_VSYNC`；其它类型返回 `STATUS_NOT_IMPLEMENTED`，与原来的桩一致。
- 没有显示上下文或没有 VOP2 映射时同样返回 `STATUS_NOT_IMPLEMENTED`，不访问硬件。
- 开：在锁内置镜像的全局位，再按镜像写三个 VP：VP2 由关变开时先清 pending 再开；第二个口在运行（`IRQ_PORT1`）时
  VP1 同样打开；目标 2 在运行（`RKG_DISP_TGT_BIT_DP`）时 VP0 同样打开。
- 关：在锁内清镜像里的全局位，三个 VP 都写屏蔽值，但保留 `IRQ_PORT1` 与 `RKG_DISP_TGT_BIT_DP`——第二个口与目标 2
  还在运行，下次开时要补开。
- 关时硬件翻转队列还有项：置镜像的 `RKG_DISP_IRQ_HWFQ_HOLD`（`0x80`），VP2 的帧开始（场）中断保持打开，ISR 继续按
  目标时刻回放；队列空了由保持位的工作项撤掉。开时清掉这一位，中断回到只由 `FS_FIELD` 控制。
- 保持位改变时写一行 `I`，写出旧镜像、新镜像与说明，见[硬件翻转队列的参考](../hw-flip-queue/reference.md#上报与保持位)。
- 已经是关状态时仍然写一次屏蔽，但不重复记日志。
- 只动 `INT_EN` 里帧开始（场）位的写使能位，别的位不动。行标志 1 的位由周期帧通知的建与毁改，关 `CRTC_VSYNC` 时不撤它：系统关着垂直同步时，周期帧通知仍要按行上报。
- 停设备时 `ddi.c` 先关一次，`RkgDispDestroy` 再关一次，随后排空 ISR 与 DPC。

## 数据结构与归属

| 字段 | 内容 | 归属与访问 |
|---|---|---|
| `Disp->Irq.VsyncCount` | 第一个口帧开始（场）的次数 | 只有 ISR 写，0xE03 原子读 |
| `Disp->Irq.PortVsync100ns[口]` | 本口最近一次同步的中断时间（`KeQueryInterruptTimePrecise`，100 ns 单位） | 只有 ISR 写，扫描行查询原子读 |
| `Disp->Irq.PortPeriod100ns[口]` | 本口相邻两次同步的间隔（同上，100 ns 单位），一帧的长度 | 只有 ISR 写，扫描行查询、模式与 VidPn 原子读 |
| `Disp->Irq.IsrCount` | 三个 VP 的 ISR 认领次数之和 | 只有 ISR 写，0xE03 原子读 |
| `Disp->Irq.IsrPending` | 待 DPC 上报的位（目标 0、目标 1 各一位，由同号的端口置；目标 2 一位，由 VP0 置） | ISR 置、DPC 用 `InterlockedExchange` 取走 |
| `Disp->Irq.IrqEnable` | `INT_EN` 已使能位的镜像：全局 `FS_FIELD`、第二个口在运行的 `IRQ_PORT1`、目标 2 在运行的 `RKG_DISP_TGT_BIT_DP` 与硬件翻转队列的保持位 `RKG_DISP_IRQ_HWFQ_HOLD` | 初始化、`ControlInterrupt`、`RkgDispIrqPort1` 在 `Disp->Lock` 内写，恢复接管时的重设在锁内读；保持位的工作项也在锁内写这一位；DPC 与翻页经 `RkgDispIrqVp0OnDemand` 只换目标 2 那一位；都不取锁读 |
| `Disp->Hwfq.Clk[目标]` | 每个目标的帧开始 `KeQueryPerformanceCounter` 计数与相邻两次之差 | 只有 ISR 写；回放、到期判定与生效记账原子读 |
| `Disp->Hwfq.IsrNow` | 这一次帧开始 ISR 取到的计数，作为已显示的日志时间戳 | ISR 写，生效记账原子读 |
| `Disp->Hwfq.Layer[源][层]` | 日志环、中断目标与显示、取消、丢弃的计数 | 见[硬件翻转队列的数据归属](../hw-flip-queue/design.md#数据结构与归属) |
| `Disp->Hwfq.WorkItem`、`WorkPending`、`WorkIdle` | 保持位的工作项与它的排队状态、空闲事件 | 只有 DPC 排队，工作项持锁执行；停设备等 `WorkIdle` 之后释放 |
| `Src[i].TargetMask` | 该源接到的目标位图（bit0 目标 0、bit1 目标 1、bit2 目标 2） | Commit（PASSIVE）写，DPC 读 |
| `Disp->Irq.VsyncReported[i]` | 该目标上一次记下的上报签名（源号、提供节拍的端口与源的位图打包；0 = 目标不在拓扑里） | 只在签名变化时记一行日志；DPC 写 |
| `Disp->Plane.MpoLatchSeq[][]` | 每源每口最近一次锁存的写组发布序号（本口 `CFG_DONE` 位已自清时读到的序号；翻页的逐口确认用，见[翻页 › 生效确认](../flip/design.md#生效确认)） | 只有 ISR 写，`Interlocked*` 访问 |
| `Disp->Plane.MpoLatchDp[]` | 每源在 VP0 的帧起点锁存的写组发布序号（`CFG_DONE` 的 VP0 位已自清时读到的序号；目标 2 的确认用） | 只有 ISR 写，`Interlocked*` 访问 |
| `Disp->Irq.OffReported` | 上一次代报的关着的目标集合 | 只在集合变化时记一行日志；DPC 写 |
| `Disp->Irq.FlipConfirmReported[i]` | 该源上一次记下的"需要确认的口"签名 | 只在签名变化时记一行日志；DPC 写 |
| `Disp->Irq.BusErrCount[组]` | `SYS0`、`SYS1` 各自的总线错误次数（驱动加载以来） | 只有 ISR 写（`InterlockedIncrement`），DPC 与诊断查询原子读 |
| `Disp->Irq.BusErrStatus[组]` | 最近一次读到的非 0 `INT_STATUS` | 只有 ISR 写（`InterlockedExchange`），DPC 与诊断查询原子读 |
| `Disp->Irq.BusErrLogged` | 1 = 总线错误那一行已写过 | 只有 DPC 写 |

## 并发、IRQL 与加锁

- ISR 在 DIRQL，DPC 在 DISPATCH，初始化、恢复重设、`ControlInterrupt` 与 `RkgDispIrqPort1` 在 PASSIVE，各自持
  `Disp->Lock`。
- 64 位量只用 `Interlocked*`；位只用 `InterlockedOr`、`InterlockedAnd`、`InterlockedExchange`。
- 不拿 `Disp->Lock`：ISR 与 DPC 里不能等。
- `TargetMask` 是单个对齐的 `ULONG`：Commit 在 PASSIVE 写、DPC 读，不需要锁。
- 保持位与镜像的其余位一样只在 `Disp->Lock` 内改；DPC 只判要不要排工作项，工作项在 PASSIVE 持锁复判队列与镜像。
- 销毁必须按序：先交还扫描地址，再关源（`FS_FIELD` 与总线错误位），再清 `Dev->Disp`。
- 清指针后用空同步例程等已进入的 ISR 退出，再 `KeFlushQueuedDpcs`，最后解除映射。
- 中断没连上时无法同步，只记 'W' 并直接解除映射。

## 依赖

- 依赖：VOP2 主窗的映射，由[第一个口接管](../port0-takeover/README.md)的 `RkgDispCreate` 建。
- 依赖：服务键 `Parameters` 的 `GpuDisplay` 与 `Vop2Irq`，任一为 1 才有显示上下文。
- 依赖：Commit 写下的 `Src[i].TargetMask` 决定 DPC 报哪些目标。
- 被依赖：[翻页](../flip/README.md)靠本模块的 ISR 确认新地址已在硬件上生效。
- 被依赖：[硬件翻转队列](../hw-flip-queue/README.md)取本模块记的帧开始计数、在 ISR 里回放、在 DPC 里上报类型 18。
- 被依赖：[扫描行查询](../scanline/README.md)取同步时刻与帧长。
- 被依赖：VidPn 的目标模式取实测帧长当刷新率。
- 被依赖：诊断 Escape 0xE03 导出 `VsyncCount` 与 `IsrCount`。总线错误的诊断块 `RKG_DISP_IRQ_STATE` 是 0xE03 的第 8 个
  追加块（以 `Size`、`Version` 开头，排在 Gamma 块之后，出参偏移 1096），由 `driver/escape.c` 的块表调 `RkgDispIrqStateFill`
  填写，布局见[诊断 Escape › reference.md](../../../kmd/diagnostics/diag-escapes/reference.md)的 0xE03 一节。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只使能帧开始（场）位 | Linux 用它报 vblank，其余位没有用途 | 打开帧开始 BIT(0) 或行标志位 | 维护者决定 |
| 显示分支放在 `HwOn` 判断之前 | VOP2 与 GPU 不同电源域，断电时中断仍会来 | 与 GPU 三路一起放在 `HwOn` 之后 | 维护者决定 |
| 清源时清掉全部已知位 | 未使能前设过的位会把电平线留住 | 只清本次认领的那一位 | 维护者决定 |
| 帧长取实测间隔 | `RKG_DISP_MODE` 不带刷新率，模式里的刷新率也是这段实测间隔换出来的 | 按 60 Hz 假设 | 维护者决定 |
| 扫描地址不可用就不报 | 系统会按不存在的地址安排翻转计时 | 照报，让系统自己发现 | 维护者决定 |
| 按目标位图逐目标上报 | 系统用 `VidPnTargetId` 把通知归到目标；复制时一张 `ScanPa` 要对应两个目标 | 恒报目标 0（目标 1 的翻页队列会超时 `0x117`/`0x116`） | 维护者决定 |
| 初始化保留第二个口的请求位 | 第二个口可能在 `StartDevice` 里先于初始化点亮，丢掉请求后 VP1 再没人开 | 初始化把镜像整字写成 `FS_FIELD`（开发板实测：重启设备后蓝屏 `0x116`） | 维护者决定 |
| 恢复接管时按镜像重设，镜像不改 | 系统恢复后不重发 `ControlInterrupt`，硬件要回到系统上一次设下的状态 | 照初始化无条件打开（系统关着垂直同步中断时驱动仍会上报）；只在 `Vop2Irq` 非 0 时重设（缺省配置下固件改过的 `INT_EN` 没有人写回）；只在 `GpuDisplay` 非 0 时重设（只设 `Vop2Irq` 时初始化开了中断而恢复不写回） | 代码：`RkgDispIrqRearm`（`driver/dispout_irq.c`） |
| 第二个口单独开关 FS_FIELD | VP1 待机时不再产生中断，源 1 的翻页与目标 1 的 VSYNC 都应该停 | 跟第一个口一起在初始化时开（待机时中断风暴） | 维护者决定 |
| 系统关掉 `CRTC_VSYNC` 而硬件翻转队列还有项时用镜像的保持位留住帧开始（场）中断 | ISR 靠它按目标时刻回放；没有它，队列要等到系统重新开中断才动 | 声明之后帧开始中断一直开着（空闲时每秒约 60 次 ISR） | 维护者决定 |
| 保持位只在镜像里、不写进 `INT_EN` | `INT_EN` 里可写的只有帧开始（场）位；保持位只是打开 VP 的条件 | 在 `INT_EN` 里新开一位 | 代码：`RkgDispCalcIrqRearmPorts`、`RkgDispHwfqHoldWorker` |
| 类型 18 只在本源至少一层有日志缓冲时报 | 系统按日志下标等完成，没有缓冲的层不能凭空给一项 | 没有缓冲也报一张空表 | 代码：`RkgDispCalcVsyncKindEx` |
| 关了第二个口就丢掉待报位 | 待机后残留的目标 1 待报位会用旧 `ScanPa` 再报一次目标 1 | 留给下一次 DPC | 维护者决定 |
| 镜像与两个口的 `INT_EN` 只在 `Disp->Lock` 内改 | 四个改动方交错时硬件会停在与镜像相反的状态 | `ControlInterrupt` 不持锁、恢复重设写完复核镜像并重做最多 3 遍（不保证收敛） | 代码：`RkgDispIrqApply`（`driver/dispout_irq.c`） |
| 系统中断先整组屏蔽并清，再只开总线错误位，ISR 读清并计数 | 照参考；总线错误说明 VOP2 取或写缓冲时 AXI 出错，整组屏蔽时它不可见。固件留下的其余位不能把共用的中断线留住 | 整组屏蔽（总线错误看不到）；开全部系统中断位（ISR 只认得总线错误） | [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:927-934、2429-2439] |
| `ControlInterrupt` 只动写使能位 | 中断寄存器里别的位不是本模块的 | 整字重写 `INT_EN` | 维护者决定 |
| 停用已是停用状态仍写一次屏蔽 | 硬件状态与镜像可能不同步 | 状态相同就跳过写 | 维护者决定 |
