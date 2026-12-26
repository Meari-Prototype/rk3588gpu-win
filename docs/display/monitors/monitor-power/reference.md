# 显示器电源的参考

本文件写两个入口、纯函数、步骤码、事件码、日志行与计数。

## 入口

| 函数 | 做什么 | IRQL 与锁 | 返回 |
|---|---|---|---|
| `RkgDispPortPowerOff(Disp, Port, &Why)` | 按步骤表关停一个口。端口 1：置 avmute、关链路、关图层、撤回 VP1、PHY1 复位、恢复 TX_ON。端口 0：核对、置 avmute、关链路、关叠加/光标/桌面窗口、VP2 进待机、PHY0 三个复位置位 | PASSIVE，调用方持 `Disp->Lock`；端口 0 关停之前调用方先在锁外 `RkgDispPort0RetryStop` | TRUE = 已关（或本来就关着）；FALSE = 端口 0 核对没过或 PHY 复位没写成（一笔没写，端口仍然出图） |
| `RkgDispPortPowerOn(Disp, Port, &Why)` | 按步骤表恢复一个口。端口 1：核对、点亮（失败回落 1080p60）、绑图层、扫描地址（VP1 仍由本驱动点着时先走端口 1 关停的六步）。端口 0：核对、经 `RkgDispPort0TryModeLocked` 点亮（失败且非 1080p60 时回落 1080p60，不写回快照、不排 10 秒重写回）、扫描地址。步骤做完之后补做本次唤醒没有装过的 Gamma 表与 3D 表 | PASSIVE，调用方持 `Disp->Lock`；端口 0 上电（当前记着关）之前调用方先在锁外 `RkgDispPort0RetryStop` | TRUE = 已恢复（或本来就开着、或该口未连接/没有要恢复的输出；端口 0 返回 `DONE` 时置 `Port0LeftOff` = 1）；FALSE = 没恢复回来。两口点亮失败均按关输出收口，`Tgt[Port].Connected` = 0（端口 0 同时置 `Port0LeftOff` = 1），调用方放锁后报告断开 |
| `RkgDispHdptxPhyPowerOff(Disp, Port)` | 本口 PHY 的三个复位置位，不看驱动是否放开过复位；端口 0 要 `FirstPortModeset` 非 0 | PASSIVE，调用方持 `Disp->Lock` | TRUE = 两笔已写 |
| `RkgDispPortPowerRequest(Dev, Port, On, Source, Who)` | 显示器电源请求的共用入口：按门槛与待重试决定只记录还是做硬件动作，再调上面两个入口；第一个口关停与上电（当前记着关时）之前均在锁外先收 10 秒重写回线程，上电失败放锁后报告断开，唤醒真正点亮后补写光标并按需补唤醒第二个口；上电不再排 10 秒重写回。`Source` 是 `RKG_DISP_PWR_SRC_CHILD` 或 `RKG_DISP_PWR_SRC_TIMING`；`Who` 是这次请求的说明，作每一行结果日志的开头 | PASSIVE，调用方不持 `Disp->Lock`；入口自己拿 `Disp->Mon.PowerReqLock`，再拿 `Disp->Lock` | 无。结果在日志与 `PortPowerOff` 里 |
| `RkgDispChildPower(Dev, ChildUid, State)` | 子设备电源请求：记 `Tgt[uid].PowerState`，再调共用入口（D0 为开，其余为关） | PASSIVE，不持锁 | 无 |

- `Why` 可为 NULL。返回 FALSE 时 `*Why` 是失败那一步的静态英文串。
- 返回 TRUE 而 `*Why` 非空，表示恢复走了 1080p60 回落（端口 0 或端口 1 均适用）：`*Why` 是首次尝试失败的原因；端口 0 保持原桌面窗口按源尺寸整屏缩放到 `1920×1080`，端口 1 图层等下一次 Commit 才绑。
- `Disp` 为 NULL（不设 `GpuDisplay`）时 `RkgDispPortPowerOff` 与 `RkgDispPortPowerOn` 都直接返回 FALSE，不写日志；共用入口与 `RkgDispChildPower` 直接返回。
- 端口不在 `PortMask` 里时写一行 `W`、返回 FALSE，一笔不写。

## 纯函数

在 `driver/dispout_calc.c`，主机单测 `D45 power steps`、`D46 power events`、`DSP-MON-MPWR default`、`DSP-MON-MPWR resume retry`、`D131 set timings power`、`DSP-MON-MPWR retry thread`、`DSP-MON-MPWR color`、`DSP-MON-MPWR port 0 link off`、`DSP-MON-MPWR port 0 wake geometry` 与 `port 0 power-on fail` 逐条核对。

| 函数 | 做什么 |
|---|---|
| `RkgDispCalcPowerSteps(Port, On, Flags, Out, Max)` | 给步骤表，返回步数。端口 0 上电统一为核对、点亮、扫描地址；已关再关、已开再开返回 0；端口越界、`Out` 为空或放不下也返回 0，`Out` 不动 |
| `RkgDispCalcPowerFail(Port, Step)` | 某一步失败后怎么办：`STOP`（核对、点亮、PHY 关等）或 `NEXT`（扫描地址、端口 1 绑图层）；不再返回快照写回 |
| `RkgDispCalcPowerStepName(Step)` | 步骤码的英文名，日志用 |
| `RkgDispCalcPort0PowerOnNextTry(Failed, Mode, Fallback)` | 第一个口上电的下一次尝试（复用 `RKG_DISP_P1TRY_NONE`/`_REQUEST`/`_FALLBACK`）：`NONE` → `REQUEST`；`REQUEST` → 请求模式与 1080p60 不同时回 `FALLBACK`，已是 1080p60 时直接回 `NONE`；其余回 `NONE` |
| `RkgDispCalcTestPowerOnFail(Switch, Port, TryKind)` | `DispTestCommitFail` 上电位判定：仅作用于端口 0，bit5（`0x20`）对 `REQUEST` 与 `FALLBACK` 均回 1，bit4（`0x10`）仅对 `REQUEST` 回 1，Commit 位 bit0～bit3 回 0 |
| `RkgDispDeskRewrite(Disp, Port, &Pa, &Why)`（`driver/dispout_flip.c`） | 恢复最后一步重写桌面窗口：按最近一次翻页记下的主表面与翻页同一个判定写整张表、只写地址或不写；回 `RKG_DISP_DESK_RW_DONE`/`SKIP`/`FAIL`，`FAIL` 时这一步失败 |
| `RkgDispCalcPowerPort0Record(CommitGeom, Applied, &Out)` | 关闭期间提交保存完整端口 0 窗口几何前的有效性核对 |
| `RkgDispCalcPowerPort0Geom(WinClass, Applied, RecordedValid, Recorded, SrcW, SrcH, SrcPitch, Scaling, Port0Win, AppliedPitch, &Out, &Source)` | 端口 0 上电（含 1080p60 回落）时的完整窗口几何三级求解：已记录几何 → 源提交模式 → 既有窗口记录 |
| `RkgDispCalcPowerPort0Layer(Win, Applied, AppliedPitch, &W, &H, &P)` | 端口 0 恢复时图层的几何回退（第三级）：先取 `Port0Win`，不知道时按生效模式，行距没有就按宽乘 4 |
| `RkgDispCalcPowerPort0Gate(Port0PowerOff, FirstPortModeset)` | 第一个口跟不跟着显示器关：两个都非 0 返回 1，其余三种组合返回 0 |
| `RkgDispCalcPowerGateName(Port0PowerOff, FirstPortModeset)` | 门槛为 0 的英文原因；为 1 时是一句状态说明 |
| `RkgDispCalcPowerEvent(Event, Port, Port0Off, Port1Off)` | 关闭期间某事件该怎么做（`RKG_DISP_PWR_ACT_*`）。不认识的事件码、坏口号返回 `NORMAL` |
| `RkgDispCalcPowerEventName(Event)`、`RkgDispCalcPowerActionName(Action)` | 事件与处置的英文名，日志用；不认识的返回 `unknown` |
| `RkgDispCalcOffTargetPa(ScanPa, ScanSeq, CommitSeq)` | 关着的目标的代报用哪块扫描地址：已生效的 `ScanPa`，与 `CommitSeq` 不同号或地址不可用时返回 0，调用方跳过这个目标 |
| `RkgDispCalcChildPowerAction(On, Gate, ResumeRetry)` | 一次电源请求（两个来源相同）怎么办：门槛非 0 返回 `HW`；门槛为 0 而这次是“开”、`ResumeRetry` 非 0 返回 `RESUME_RETRY`；其余返回 `RECORD` |
| `RkgDispCalcSetTimingPower(&In, &Out)` | 时序提交的一条路径要不要向共用入口提请求。没被收下或被移除（更新类型 3）：不提。`Active` 0 而口开着：提“关”。`Active` 1 而口记着关：提“开”。口的状态已相符：不提。门槛为 0 时只在 `Active` 变化时提一次，有待重试的“开”仍然提。`Out->NextActive` 是之后要记下的 `PowerTimingActive`。返回 `Out->Action` |
| `RkgDispCalcSetTimingPowerWhyName(Why)` | 原因码的英文名，日志用；不认识的返回 `unknown` |
| `RkgDispCalcPort0RetryFirst(VsyncDelta, IrqEnable)` | 10 秒重写回线程的第一步：计数增量非 0 返回 `ALIVE_VSYNC`；为 0 而镜像没有 `FS_FIELD` 返回 `PROBE`；为 0 而镜像有 `FS_FIELD` 返回 `DEAD` |
| `RkgDispCalcPort0RetryProbe(VsyncDelta, IntRaw)` | 清 `INT_RAW` 的 `FS_FIELD`、等过观察窗口之后：计数增量非 0 返回 `ALIVE_VSYNC`；`IntRaw` 的 `FS_FIELD` 置位返回 `ALIVE_RAW`；否则返回 `DEAD` |
| `RkgDispCalcColorPortState(Standby, PowerOff)` | 系统送来颜色表时这个口的状态：待机位非 0 返回 `STANDBY`；否则 `PowerOff` 非 0 返回 `NO_CLOCK`；否则返回 `LIVE` |
| `RkgDispCalcPowerOnColor(GammaBefore, GammaAfter, CtmBefore, CtmAfter)` | 唤醒末尾还要补做哪几样颜色表：Gamma 表的装表次数没变置 `GAMMA` 位，3D 表的写表次数没变置 `CTM` 位 |

`RkgDispCalcChildPowerAction` 起的七个函数的取值在 `driver/dispout_regs.h`，只有一份：

| 名称 | 值 | 含义 |
|---|---|---|
| `RKG_DISP_CHILD_PWR_RECORD` | 0 | 只记录电源状态，一笔寄存器都不写 |
| `RKG_DISP_CHILD_PWR_HW` | 1 | 按步骤表关停或唤醒 |
| `RKG_DISP_CHILD_PWR_RESUME_RETRY` | 2 | 门槛为 0，但恢复接管留下了待重试：这一次“开”的请求重做唤醒步骤 |
| `RKG_DISP_PWR_SRC_NONE` | 0 | 这个口还没有收到过电源请求 |
| `RKG_DISP_PWR_SRC_CHILD` | 1 | 请求来自子设备电源请求 |
| `RKG_DISP_PWR_SRC_TIMING` | 2 | 请求来自时序提交里路径的 `Active` 位 |
| `RKG_DISP_STPWR_NONE` | 0 | 这条路径不提电源请求 |
| `RKG_DISP_STPWR_OFF` | 1 | 提“关” |
| `RKG_DISP_STPWR_ON` | 2 | 提“开” |
| `RKG_DISP_STPWR_WHY_EDGE` | 0 | `Active` 与这个目标上一次收下的取值不同。日志名 `active changed` |
| `RKG_DISP_STPWR_WHY_LEVEL` | 1 | `Active` 没变，口的状态与它不符。日志名 `active unchanged, the port state did not match it` |
| `RKG_DISP_STPWR_WHY_SAME` | 2 | 口的状态已与 `Active` 相符。日志名 `the port state already matches active` |
| `RKG_DISP_STPWR_WHY_REMOVED` | 3 | 路径被移除。日志名 `the path is removed (topology change, not a display power change)` |
| `RKG_DISP_STPWR_WHY_NOT_ACCEPTED` | 4 | 提交失败或路径没被收下。日志名 `the path was not accepted (commit failed or color space not supported)` |
| `RKG_DISP_STPWR_WHY_GATE_QUIET` | 5 | 门槛为 0 而 `Active` 没变。日志名 `the port does not follow display power and active is unchanged` |

`RKG_DISP_STPWR_IN` 的七个字段：`Update`（`Input.VidPnPathUpdates`）、`Active`（`Input.Active`）、`Accepted`（提交本体成功且这条路径被收下）、`PrevActive`（`PowerTimingActive[口]`）、`PortOff`（`PortPowerOff[口]`）、`Gate`（这个口的门槛）、`ResumeRetry`（`PortResumeRetry[口]`）。`RKG_DISP_STPWR_OUT` 的三个字段：`Action`、`Why`、`NextActive`。
| `RKG_DISP_P0RETRY_ALIVE_VSYNC` | 0 | 垂直同步计数涨了，在出帧 |
| `RKG_DISP_P0RETRY_ALIVE_RAW` | 1 | 计数没涨，`INT_RAW` 的 `FS_FIELD` 在观察窗口里置位，在出帧 |
| `RKG_DISP_P0RETRY_PROBE` | 2 | 计数没涨而 `FS_FIELD` 中断被屏蔽，要看 `INT_RAW` |
| `RKG_DISP_P0RETRY_DEAD` | 3 | 没有出帧，再按快照写回一次 |
| `RKG_DISP_P0RETRY_PROBE_MS` | 200 | `INT_RAW` 的观察窗口，毫秒 |
| `RKG_DISP_COLOR_PORT_LIVE` | 0 | 在出帧，仍然装表 |
| `RKG_DISP_COLOR_PORT_STANDBY` | 1 | VP 在待机，按待机的既有处置 |
| `RKG_DISP_COLOR_PORT_NO_CLOCK` | 2 | 显示器电源关着而 VP 不在待机，没有像素时钟，只缓存不写 |
| `RKG_DISP_PWRON_COLOR_GAMMA` | `0x1` | 本次唤醒没有装过 Gamma 表 |
| `RKG_DISP_PWRON_COLOR_CTM` | `0x2` | 本次唤醒没有写过 3D 表 |

## 步骤码与标志

| 名称 | 值 | 日志里的名字 |
|---|---|---|
| `RKG_DISP_PWR_STEP_CHECK` | 1 | `check` |
| `RKG_DISP_PWR_STEP_LAYER_OFF` | 2 | `layer off` |
| `RKG_DISP_PWR_STEP_VP_OFF` | 3 | `vp off` |
| `RKG_DISP_PWR_STEP_PHY_OFF` | 4 | `phy off` |
| `RKG_DISP_PWR_STEP_TXON_OFF` | 5 | `tx_on off` |
| `RKG_DISP_PWR_STEP_PROGRAM` | 6 | `program` |
| `RKG_DISP_PWR_STEP_LAYER_ON` | 8 | `layer on` |
| `RKG_DISP_PWR_STEP_SCAN` | 10 | `scan` |
| `RKG_DISP_PWR_STEP_LINK_OFF` | 11 | `link off` |
| `RKG_DISP_PWR_STEP_AVMUTE_ON` | 12 | `avmute on` |

- 步骤码 7 与 9 不用：`RkgDispCalcPowerStepName(7)` 与 `RkgDispCalcPowerStepName(9)` 均返回 `unknown`。
- 标志：`RKG_DISP_PWR_F_OFF`（`0x1`，本口关着）、`RKG_DISP_PWR_F_LIT`（`0x8`，端口 1 的 VP1 仍由本驱动点着）。`0x2` 与 `0x4` 不用。
- 值在纯头 `driver/dispout_calc.h`，驱动、纯函数文件与主机单测共用。

## 事件码与处置码

| 名称 | 值 | 日志里的名字 |
|---|---|---|
| `RKG_DISP_PWR_EV_FLIP` | 1 | `flip` |
| `RKG_DISP_PWR_EV_HPD_OUT` | 3 | `hpd out` |
| `RKG_DISP_PWR_EV_COMMIT` | 4 | `commit` |
| `RKG_DISP_PWR_EV_RETRY` | 5 | `retry timer` |
| `RKG_DISP_PWR_EV_STOP` | 6 | `stop device` |
| `RKG_DISP_PWR_EV_CURSOR` | 7 | `cursor` |
| `RKG_DISP_PWR_EV_ANY_PORT` | `0xFFFFFFFF` | —（停止设备这类不分口的事件） |
| `RKG_DISP_PWR_ACT_NORMAL` | 0 | `normal`（正常做硬件动作） |
| `RKG_DISP_PWR_ACT_RECORD` | 1 | `recorded only`（只记记录，不写硬件、不拒绝） |
| `RKG_DISP_PWR_ACT_SKIP` | 2 | `skipped`（这一次不做，恢复时按当前状态补写） |
| `RKG_DISP_PWR_ACT_CANCEL` | 3 | `cancelled`（取消定时器，不要重设） |

- 值在纯头 `driver/dispout_calc.h`，驱动、纯函数文件与主机单测共用。
- 各格的结果见 [design.md 的关闭期间的事件表](design.md#DSP-MON-MPWR-EVENT%20关闭期间的事件与门槛)。

## 开关

本模块不读注册表。两个开关由别处读进结构，本模块只看字段：

- 第一个口要 `FirstPortModeset` 非 0：核对与 `RkgDispHdptxPhyPowerOff` 都看这个字段，为 0 时一笔不写。接管时的快照读一次。
- `Port0PowerOff`（显示器关闭时第一个口也停）由 `RkgDispCreate` 读一次，两个都非 0 时第一个口才跟着关。

| 开关 | 类型 | 缺省 | 取值 |
|---|---|---|---|
| `Port0PowerOff` | `REG_DWORD` | 1 | 没写或非 0：系统关显示器时第一个口置 PHY0 复位、停止输出，唤醒时重做换模式六步。0：第一个口只记录电源请求，保持输出 |
| `FirstPortModeset` | `REG_DWORD` | 1 | 没写或非 0：第一个口由本驱动换模式。0：第一个口的寄存器留给固件，`Port0PowerOff` 不起作用 |

- 两个缺省值的常量是 `driver/dispout_regs.h` 末尾的 `RKG_DISP_DEF_PORT0_POWER_OFF` 与 `RKG_DISP_DEF_FIRST_PORT_MODESET`，驱动的读取与主机单测引用同一对常量。
- 两个开关都在服务键 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 下，改后要重启 GPU 设备。全部开关见[注册表开关参考](../../../kmd/diagnostics/registry/reference.md)。

## 日志行

前缀 `disp.power:`。关闭期间的调用方另有几行，前缀 `disp.child:`、`disp.flip:`、`disp.hpd:`、`disp.mode:`、`disp.cursor:` 与 `disp:`。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.power: port P off step I/N NAME: done: DETAIL` | I | 关停的第 I 步做完。`DETAIL` 写做了什么、取值多少 |
| `disp.power: port P on step I/N NAME: done: DETAIL` | I | 恢复的第 I 步做完 |
| `disp.power: port 0 on try (requested\|1080p60 fallback): WxH clk K khz vic V ok (…)` | I | 端口 0 上电某一次尝试点亮成功，带窗口号、源几何、目标矩形、缩放因子与隔行抽行值 |
| `disp.power: port 0 on try (requested\|1080p60 fallback): WxH clk K khz vic V FAILED at step S (R; DispTestCommitFail 0x… test bit 0x…), …` | W | 端口 0 上电某一次尝试失败：写出模式、类别、失败步号、原因、测试开关及是否重试 1080p60 |
| `disp.power: port 0 on fallback ok: 1920x1080 clk 148500 khz vic 16 lit on window W (…) after requested WxH clk K khz failed at step S (R)` | I | 端口 0 上电回落 1080p60 成功 |
| `disp.power: port 0 on failed (R): shutting port 0 output off, clearing Tgt[0].Connected, and reporting target 0 disconnected (no snapshot write back, no 10s retry)` | W | 端口 0 上电所有尝试失败，执行关输出收口并报断开（不写回固件快照、不排 10 秒重写回） |
| `disp.power: port P on step 1/N check: nothing more to do: Tgt[P].Connected 0: port P stays off` | I | 端口 0 或端口 1 没连着，不点亮 |
| `disp.power: port P on step 1/N check: nothing more to do: PortPAppliedValid 0: …` | I | 端口 0 或端口 1 没有要恢复的输出 |
| `disp.power: port P DIR step I/N NAME: FAILED: DETAIL` | W 或 D | 这一步失败，`DETAIL` 写对象、字段与取值；同一原因之后降为 `D` |
| `disp.power: port P DIR done: all steps done (PortPowerOff X, failures F)` | I | 整次做完 |
| `disp.power: port P DIR done: all steps done, fell back after: R (…)` | I | 恢复走了 1080p60 回落（端口 0 或端口 1） |
| `disp.power: port P on done: nothing to bring back (…)` | I | 端口 0 或端口 1 没有要恢复的输出 |
| `disp.power: port P DIR FAILED: R (PortPowerOff X, failures F)` | W | 整次没做成 |
| `disp.power: port P already off\|on (PortPowerOff X), no register written` | I | 已关再关、已开再开 |
| `disp.power: port P off\|on refused: not a reported display port (port mask 0x…), no register written` | W | 端口不在 `PortMask` 里 |
| `disp.phy: power off: port 0 refused (FirstPortModeset 0, phy0 stays with the firmware)` | W | 第一个口开关为 0，PHY0 一个位都不写 |
| `disp.phy: power off: port P pmu1cru mmap failed at 0x…, resets left as they are` | W | 映射不到 PMU1CRU，复位没写 |
| `disp.phy: port P: resets re-asserted (softrst +0x… bits 0x…, +0x… bits 0x…)` | I | 三个复位已置位 |

各步的 `DETAIL`：

| 步骤 | `DETAIL` |
|---|---|
| `check`（端口 0 关停） | `FirstPortModeset 1, snapshot valid, relock clock K khz, Port0AppliedValid A`；失败时是 `FirstPortModeset 0: …`、`vop2 window is not mapped …`、`Port0Snap.Valid 0: …` 或 `relock clock 0 khz (原因): …` |
| `check`（端口 0 恢复） | `FirstPortModeset 1, connected, applied mode WxH clk K khz, phy0 touched T`；无输出时为 `Tgt[0].Connected 0: port 0 stays off` 或 `Port0AppliedValid 0: no output to bring back…` |
| `check`（端口 1 恢复） | `connected, applied mode WxH clk K khz, preflight ready` |
| `avmute on` | `avmute set, waited 50 ms before the phy goes off` 或 `avmute not set (…), continuing` |
| `link off` | `scrambler state now <off/on/unknown>, scramb_config0 last wrote 0x…` |
| `layer off` | 端口 1：`desktop closed (was bound B)`；端口 0：`desktop window W closed\|already closed\|close written without waiting` |
| `vp off` | 端口 1：`vp1 standby, interface bits and dclk source restored (lit now L)`；端口 0：`vp2 standby (interface bits and dclk source stay as the firmware set them) (lit now L)` |
| `phy off` | 端口 1：`phy1 resets asserted (released now R)`；端口 0：`phy0 init/cmn/lane resets asserted after the vp2 standby, desktop window closed by the layer off step, phy0 touched 1` |
| `tx_on off` | `tx_on back to its entry level` |
| `program`（端口 1） | `WxH clk K khz vic V lit (…)`；回落时 `… failed at R, lit at 1920x1080 clk 148500 khz instead …`；失败时 `… failed at R and every retry failed (the last at R2)` |
| `program`（端口 0） | `WxH clk K khz vic V: phy0 pll, vp2 timing, hdmi0 controller, phy0 lane, avmute clear, layer WxH pitch P -> (X,Y,DW,DH) scale 0x… 0x… skip S (来源)`；回落时 `… failed at step S1 (R1), lit at 1920x1080 clk 148500 khz fallback instead (…)`；全失败时 `… failed at step S1 (R1) and 1080p60 fallback failed at step S2 (R2); no snapshot write back, shutting port 0 off` |
| `layer on` | `source S, desktop bound B`；没绑时原因在 `disp.mode: port 1 bind (power on): …` 那一行 |
| `scan` | `source S main 0x…, scan 0x…: <重写结论>` |

- 每步的硬件函数仍然写自己的日志（`disp.vop2:`、`disp.phy:`、`disp.hdmi:`、`disp.mode:`），`disp.power:` 那一行跟在它们之后。
- 端口 0 上电的 `program` 调用内部纯尝试函数 `RkgDispPort0TryModeLocked`（日志标签 `power on`），不再调 `RkgDispModeRestoreBody`，也不产生 `disp.mode: port 0 restore (power-on):` 行。

## 调用方与关闭期间的日志行

电源请求的结果行由共用入口写，开头是这次请求的说明：

- 子设备电源请求：`disp.child: power: uid N -> D<m>`。
- 时序提交的 `Active` 位：`disp.mode: set timings: power: target N active A -> B`，A 是这个目标上一次收下的 `Active`，B 是本次的。`Active` 没变而口的状态与它不符时后面多一段 `(active unchanged, the port state did not match)`。

下表里以 `disp.child: power: uid N -> …` 开头的行，时序提交来源只把开头换成上面第二种，其余文字相同。例如关第二个口是 `disp.mode: set timings: power: target 1 active 1 -> 0 stopped: the port sequence in the disp.power lines above (PortPowerOff 1, off cycles C)`，唤醒第一个口是 `disp.mode: set timings: power: target 0 active 0 -> 1 woken: all power steps done (PortPowerOff 0, failures F)`。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.mode: set timings: power: target N active A -> B not applied: the path was not accepted (commit failed or color space not supported) (commit 0x…, color space accepted\|not supported); display power left as it is (PortPowerOff X)` | I | 时序提交的 `Active` 变了，但提交失败或这条路径没被收下：电源状态不动 |
| `disp.mode: set timings: power: target N update 3 active A: the path is removed (topology change, not a display power change); the port stays off (PortPowerOff 1) until a path with active 1 arrives for this target` | I | 口关着的时候这个目标的路径被移除：不提请求，口留在关着 |
| `<请求的说明>: port N is not reported (PortMask 0x…), no hardware action` | W | 请求的口不在 `PortMask` 里 |
| `disp: Port0PowerOff 1 (default), FirstPortModeset 1 (read by the takeover snapshot): port 0 stops with the display` | I | 建立显示上下文时写一次：两个开关的取值、`Port0PowerOff` 的来源（`default` 或 `registry`）与门槛的结论。缺省配置是这一行 |
| `disp: Port0PowerOff 0 (registry), FirstPortModeset 1 (read by the takeover snapshot): Port0PowerOff is 0: the first port keeps its output` | I | `Port0PowerOff` 写 0：第一个口不跟着显示器关 |
| `disp: Port0PowerOff 1 (default), FirstPortModeset 0 (read by the takeover snapshot): FirstPortModeset is 0: Port0PowerOff is ignored, the first port keeps the firmware timing` | I | `FirstPortModeset` 写 0：第一个口归固件，`Port0PowerOff` 不起作用 |
| `disp.child: power: uid N -> D3 recorded, no hardware action (Port0PowerOff …, FirstPortModeset …: 原因)` | I | 门槛为 0，第一个口只记录电源请求 |
| `disp.child: power: uid 0 -> D3 NOT stopped: the retry thread of an earlier port 0 failure did not exit within the join timeout …, port 0 keeps its output and PortPowerOff stays 0` | W | 10 秒重写回线程没退出，第一个口不关 |
| `disp.child: power: uid 0 -> D0 NOT woken: the retry thread of an earlier port 0 failure did not exit within the join timeout …, port 0 stays off and PortPowerOff stays 1` | W | 10 秒重写回线程没退出，第一个口不唤醒 |
| `disp.child: power: uid 0 -> D0: port 1 woken\|NOT woken after port 0 (the last power request for port 1 was on but the port was still recorded off: left by a failed resume takeover\|no resume retry was pending): 原因 (PortPowerOff X)` | I 或 W | 第一个口唤醒之后补唤醒仍记为关着的第二个口；开头是第一个口那次请求的说明。第二个口自己的请求一到就唤醒，这一行只在恢复接管重做第二个口失败之后出现 |
| `disp.child: power: uid 0 -> D0: display power requests are only recorded on this port (Port0PowerOff …, FirstPortModeset …: 原因), but an earlier resume takeover failed and left it recorded off (PortPowerOff 1, PortResumeRetry 1): running the wake-up steps once to bring it back` | W | 门槛为 0，恢复接管重做第一个口失败留下了待重试：这一次“开”的请求重做唤醒步骤。随后是 `disp.power: port 0 on step …` 与 `disp.child: power: uid 0 -> D0 woken\|NOT woken: …` |
| `disp.child: power: uid 0 -> D3: the port is still recorded off after a failed resume takeover (PortPowerOff 1, PortResumeRetry 1); it is retried at the next power-on request for this port` | I | 门槛为 0，待重试还在而来的是“关”：只记录，不重做 |
| `disp.resume: <tag>: port 0 re-takeover by the mode switch six steps (…) FAILED: 原因 (PortPowerOff[0] 1, failures F); port 0 stays recorded off and is retried at the next child D0 of uid 0 (also when Port0PowerOff is 0), flips and commits are only recorded until then` | W | 恢复接管重做第一个口失败，置了待重试 |
| `disp.mode: port 0 retry: N vsync(s) in the 10000 ms after the write back (A -> B), no second write back` | I | 10 秒重写回线程：垂直同步计数涨了，第一个口在出帧 |
| `disp.mode: port 0 retry: the vsync count stays A because the vsync interrupt is masked (IrqEnable 0x… has no FS_FIELD: CRTC_VSYNC is off); vp2 int_raw 0x… has FS_FIELD set 200 ms after clearing it: frames are going out, no second write back` | I | 10 秒重写回线程：垂直同步中断被屏蔽，按 `INT_RAW` 判在出帧，不再写回 |
| `disp.mode: port 0 retry: no vsync in the 10000 ms after the write back (count stays A), writing the snapshot back again (IrqEnable 0x…: 说明, vp2 int_raw 0x…)` | W | 10 秒重写回线程判没有出帧，再按快照写回一次。说明是 `the vsync interrupt is enabled, int_raw not probed` 或 `the vsync interrupt is masked, FS_FIELD stayed clear in int_raw for the probe window` |
| `disp.color: SetTargetGamma target 0 type T DataSize N: the display is powered off and the port has no pixel clock, the ramp is stored until the port wakes; the ramp is stored and pending on port 0 (vp2)` | I | 第一个口关着时系统送来 Gamma 表：只缓存，唤醒后装。同一原因只写第一次 |
| `disp.color: default ramp with range compression on port 0 (vp2): the display is powered off and the port has no pixel clock (PortPowerOff 1); the identity table is stored and installed when the port wakes` | I | 第一个口关着、按有限范围输出时系统送来缺省或恒等斜坡：压缩用的恒等表只缓存 |
| `disp.ctm: matrix\|table off request on port 0 stored, no register written: the display is powered off (PortPowerOff 1) and vp2 is not in standby, so the port has no pixel clock and cfg_done would not self clear; the request is applied when the port wakes (table on B; later stored requests are only counted)` | I | 第一个口关着时系统送来色彩变换矩阵或要求关 3D 表：只缓存。每个口只写第一次，之后计入 `Ctm.Port[].StoreCount` |
| `disp.child: power: uid N -> D3\|D0 stopped\|woken\|NOT stopped\|NOT woken: 原因 (PortPowerOff X, …)` | I 或 W | 一次电源请求的结果 |
| `disp.child: child P reported connected 0 after the power request (Tgt[P].Connected 0; reason: R)` | I | 端口 0 或端口 1 唤醒失败按关输出收口后，放锁向系统报告断开 |
| `disp.mode: port 0 off: avmute, link off, layer closed, vp2 standby (wait hold W), phy0 resets asserted (phy0 touched T); Port0AppliedValid 0, Port0GeomValid 0, Tgt[0].Connected 0, Port0LeftOff 1` | I | 端口 0 上电失败按关停步骤收口完成 |
| `disp.flip: source S flip recorded, no register written: port(s) 0x… off (…) … (powered off)` | I | 关闭期间翻页只记地址 |
| `disp.hpd: port 1 connected while the port is off (PortPowerOff X): edid N byte(s) read before the report, connection recorded, no light up until D0 or a commit` | I | 关闭期间插回：上报之前已读到 EDID，只记连接态 |
| `disp.hpd: port 1 connected while the port is off (PortPowerOff X): the edid read before the report failed (…): connection recorded without an edid, no light up until D0 or a commit` | W | 关闭期间插回而 EDID 没读到，照旧记连接态；失败的一步见[热插拔的参考](../hotplug/reference.md) |
| `disp.mode: port 0\|port 1 commit: WxH clk K khz recorded, no register written: <原因> (PortPowerOff X, PortResumeRetry Y), …` | I | 这个口记着关时 Commit 只记模式。原因是 `the display is off`（系统关了显示器，`PortResumeRetry` 0），或 `the port is held off after a failed resume redo and waits for the retry at the next child D0`（恢复接管重做失败后等重试，`PortResumeRetry` 1） |
| `disp.cursor: power on: cursor window written back from the current shape and position (N write(s), …, skipped writes while the display was off: K)` | I | 第一个口唤醒后补写关闭期间跳过的光标窗口 |
| `disp: power counters: port 0 off X (flips recorded A, flips reported B), port 1 off Y (…), cursor writes skipped C, power requests E/F` | I | 停止设备时的一行汇总 |

## 计数与状态字段

| 字段 | 含义 |
|---|---|
| `RKG_DISP.Mon.PortPowerOff[2]` | 1 = 本口记着关。关停做完置 1，恢复时清 0；恢复接管重做本口之前置 1，失败时记回 1 |
| `RKG_DISP.Port0.Port0LeftOff` | 原子字段（`volatile LONG`），只由 `driver/dispout_port0.c` 的 `RkgDispPort0OutSet` 写。1 = 第一个口停在关输出态（上电全失败收口、上电核对判无输出可恢复，或写回前判定无模式可点亮）；翻页、中断、可见性与光标路径按未点亮处理，下一次 Commit 必重新点亮并清 0 |
| `RKG_DISP.Mon.PortResumeRetry[2]` | 1 = `PortPowerOff` 的 1 是恢复接管重做本口失败后记回的，等下一次“开”的请求重做。唤醒步骤走过一遍之后清 0 |
| `RKG_DISP.Color.Ctm.Port[2].StoreCount` | 口没有像素时钟时只缓存、没有写硬件的 3D 表请求次数 |
| `RKG_DISP.Mon.PowerFails[2]` | 本口关停或恢复失败的次数，结尾那一行写出 |
| `RKG_DISP.Mon.PowerLastWhy[2]` | 上一次失败的原因串，用来判同一原因只写第一次 `W` |
| `RKG_DISP.Mon.OffFlips[2]` | 关着时收到的翻页次数（只记地址、不写硬件） |
| `RKG_DISP.Mon.OffReports[2]` | 关着时由另一个口的垂直同步代报完成的次数 |
| `RKG_DISP.Mon.CursorSkipped` | 关着时跳过的光标寄存器写入次数 |
| `RKG_DISP.Mon.PowerRequests[2]` | 经共用入口的电源请求次数，两个来源、关与开都算。时序提交没有提请求的路径不算 |
| `RKG_DISP.Mon.PowerWant[2]`、`RKG_DISP.Mon.PowerWantSrc[2]` | 这个口最后一次电源请求的方向（1 = 开）与来源（`RKG_DISP_PWR_SRC_*`）。启动时方向为 1、来源为 `NONE` |
| `RKG_DISP.Mon.PowerTimingActive[2]` | 这个目标上一次被收下的未移除路径的 `Active` 位，启动时为 1。只用来判 `Active` 有没有变化 |
| `RKG_DISP.Mon.PowerReqLock` | 把一次电源请求从头到尾串起来的锁。锁序在 `Disp->Lock` 之前 |
| `RKG_DISP.Tgt[2].PowerState` | 子设备电源请求的最后取值（`DEVICE_POWER_STATE`）。时序提交来源不改它 |
