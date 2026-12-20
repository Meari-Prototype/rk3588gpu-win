# HDMI 2.0 高码率的接口与日志

本模块对外只有一个只读观察面——诊断码 0xE04 `DISP_LINK` 与它的命令行出口 `gpudiag link`——外加几条链路日志行。这里写每一格读的是什么、值由谁在什么时候填、什么情况下是"没读过"。工作原理与顺序在 [design.md](design.md)，寄存器与外部事实在 [platform.md](platform.md)，怎么用它判开发板在 [testing.md](testing.md)。

## 0xE04 DISP_LINK：这条链路的只读观察面

管理级 + Level 2、只读、入参 0 字节、出参 272 字节。码表、逐字段偏移、失败返回与不匹配行为写在[诊断类 Escape › reference.md](../../../kmd/diagnostics/diag-escapes/reference.md#0xE04%20DISP_LINK)，命令行形状与样例写在[测试与诊断工具 › reference.md](../../../testing/helpers/diag-tools/reference.md#link%20的用法与读数)。查询体在 `driver/dispout_mode.c` 的 `RkgDispLinkQuery`，工具侧在 `tools/gpudiag.ps1` 的 `link`。

一条链路的每一格有三个来源：**点亮那一拍写的**、**守护每秒写的**、**查询这次现算或现场读的**。前两种是尽力缓存，因此每一格都配一个"距今多久"的新鲜度（`reg_age_ms`、`err_age_ms`）。查询不改变链路状态：除现场读那一笔经过的 SCDC 入口自己的 I2CM 初始化与收尾（与守护、读 EDID 同一口径）之外不写寄存器。

硬件能不能读与 0xE03 同一个判据（`escape.c` 的 `RkgEscDispRegsReadable`：有显示上下文、VOP2 已映射、适配器在 D0）。不能读时 VOP2、GRF、PHY、CRU 一个都不读，也不发 SCDC 读事务：VOP2 时序与点时钟源各格为 0，位深诊断 `DeepPack` 不置有效位、`DeepTmdsKhz` 为"没有读"，三条通道的错误计数与 `err_age_ms` 为 `0xFFFFFFFF`；软件记录各格照填。

| 打印名 | 这一格读的是什么 | 谁填、什么时候填 |
|---|---|---|
| `lit` | 这个口当前是否在出图 | 查询现算：`PortMask` 接这个口且这个口没被关掉；端口 1 另要求 VP1 真的点着——拓扑移走目标 1 之后口被关掉（`port 1 off: link off, layer closed, vp restored`）时，`PortMask` 与关停位都不变，只有点亮跟着变 |
| `pixel_khz` | 生效模式的点时钟 | 查询按当拍的生效模式现算（端口 0 没换过模式时取接管快照那一拍的时钟） |
| `char_khz` | TMDS 字符率 | 查询现算 = 点时钟（本模块只出 8 位 RGB，字符率与点时钟同值） |
| `tmds_khz` | TMDS 码率 | 查询现算 = 字符率乘 10 |
| `lane` | 时钟比档 1/10 还是 1/40 | 查询现算，用的是 PHY 那一条判据（码率高于 3 400 000 kHz 走 1/40），与点亮时写的比是同一个函数 |
| `ln_top804` | PHY `0x804` 这一档该写的值 | 软件记录（1/10 档 `0x07`、1/40 档 `0x00`）；PHY 这一项从不读回 |
| `scrambler` | 扰码状态三档：`off`/`on`/`unknown`；三档怎么分、谁置它见 [design.md](design.md) 的"DSP-HDMI-H20-LINK 链路计划与开关"一节 | 点亮那一拍写的 `Disp->Link[口].State`；第一个口接管时先按快照的像素时钟填初值（高于 340 000 kHz 记 `on`、否则 `off`），此后由链路设置改写 |
| `scramb_last` | 最后写进 `SCRAMB_CONFIG0`（`0x960`）的值 | 点亮那一拍写的软件记录；`0x960` 只写不读，因此只能这么记 |
| `clk_src109` | 端口 1 的点时钟来源 `CLKSEL_CON112` `[10:9]` | 查询现场读：一次只读映射 CRU；端口 0 不适用或没映射上时 `n/a` |
| `scdc_present` | 这台显示器声明不声明 SCDC | 查询现算：解析缓存里的那份 EDID 的论坛能力块，不访问 DDC |
| `sink_ver` | 显示器 SCDC `0x01` 的最后读数 | 点亮那一拍写的（读显示器版本时）；0 = 没读到 |
| `scdc20` / `scdc21` / `scdc40` | 显示器 SCDC `0x20`/`0x21`/`0x40` 的最后读数 | 守护每秒那一拍写的；`0x20` 被重写时点亮那一路也写 |
| `reg_age_ms` | 上面三项距今多少毫秒 | 查询现算：`0xFFFFFFFF`（`unread`）= 这个口没有守护过 |
| `writes` / `fails` / `restores` | 本口对显示器 SCDC 的写次数 / 链路设置失败次数 / 守护重写 `0x20` 的次数 | 点亮与守护累加的软件计数 |
| `last_why` | 最后一次失败的原因名 | 点亮与关输出的执行入口写的（`plan`/`guard`/`hpd`/`sink`/`scdc_read`/`scdc_write`/`scramb`/`mmap`/`param`）；`none` = 没失败过 |
| `link_max_khz` / `link_why` | 这台显示器的链路上限（kHz）与这个上限的来源 | 查询现算：解析缓存的 EDID；没有有效 EDID 时返回缺省 340 000、来源 `NO_CAP` |
| `mode` / `vp_total` / `vp_active` | 生效模式的宽高、VP 读回计算的总尺寸与有效区 | `mode` 取当拍的生效模式；`vp_*` 是查询在锁外读 VOP2 的四个时序寄存器再换算的读回值 |
| `int_raw` + `post_buf_empty` | VP 的 `INT_RAW` 原文与其中的欠载位（bit4） | 查询现场读，**只读不清**（下一节） |
| `err_lanes` 三格 | 这次（或上一次成功那一次）现场读显示器 SCDC `0x50`～`0x55` 得到的三条通道字符错误计数 | 查询现场读，只有端口 1 有这四格（下一节）；`unread` = 没读到或显示器把这条通道标成无效 |
| `err_age_ms` | 那次现场读距今多少毫秒 | 查询现算：0 = 本次查询读到的；`unread` = 这个驱动加载以来一次都没读成 |

"读不到"在各格上的记法（都是 `0xFFFFFFFF`，工具按 `none`/`n/a`/`unread` 打印）：`scramb_last` = 从没写过 `SCRAMB_CONFIG0`；`clk_src109` = 端口 0 或不适用、CRU 没映射上；`scdc20`/`scdc21`/`scdc40` = 守护没有读过这台显示器的 SCDC；`reg_age_ms` = 没有守护过；`err_lanes`/`err_age_ms` = 一笔错误计数都没读成——口关着（`lit off`）或 hdmi1 三路时钟没全开的那一拍同样报这一组 `unread`，与读失败的差别是驱动另写一行 `disp.mode:`（见下面"日志行"表），不写 `disp.ddc:` 的 `E` 行。这些都不判失败：查询不因为读不到而回错。

## 现场读错误计数：门判、一笔、一个预算

查询先在 `Disp->Lock` 里拷链路记录与生效模式，**放锁之后**才去读显示器的错误计数，这一段只持本口的 DDC 锁，绝不拿 `Disp->Lock`（锁序见 [design.md › 并发、IRQL 与锁](design.md#并发、IRQL%20与锁)）。

- 发这一笔之前先过前提，纯函数 `RkgDispCalcScdcErrSkip(口是否点亮, hdmi1 三路时钟是否全开)`：口关着（`lit off`）时 hdmi1 的控制器窗一次都不映射、时钟不看；口点着时只读一次 `CMU_STATUS`（`0xB0`，读它本身不受时钟门影响），三路时钟（IPI、VIDQP、LINKQP）任一路关着也整段不做。两种情形都不拿 DDC 锁、不发事务：`err_lanes` 三格与 `err_age_ms` 填"没有读"（`0xFFFFFFFF`，工具按 `unread` 打印），同一原因只写一行 I、之后只计数。口点着且时钟全开时这一格不放行也不拦，接着走下面的门判。
- 这一笔发不发由一个纯函数判，全驱动只有这一处：`RkgDispCalcScdcErrReadGate(出图, 声明 SCDC, 真实 HPD)`。三格是：这个口在出图、这台显示器的 EDID 论坛块声明 SCDC、本口 HPD 的**原始**电平位为高（不经测试开关 `HdmiTestMask` 的掩码，与 DDC 入口传输前那道 HPD 检查同一个位）。三格不齐时一笔都不发：不拿 DDC 锁、不访问控制器、不访问总线。
- 一次查询最多这一笔 SCDC 读事务：从 `0x50` 起 6 个字节一次读完（三条通道各一对高低字节，高字节 bit7 = 该条计数有效）。
- 预算是驱动现有的 DDC 口径：前 2 ms 每 50 µs 忙等、之后睡眠轮询，单字节 20 ms、每字节最多 3 次、NACK 后等 10 ms、**整笔 2 000 ms 封顶**，超预算直接判读不到；查询里没有第二道等待，也不自己重试。故障总线上这一次 `gpudiag link` 自己那一笔最坏多等约 2 s，再加两道排队：守护那一拍正持着本口 DDC 锁时等它放锁（也在 2 s 预算内），而查询拷状态那一段排在 `Disp->Lock` 后面——点亮与守护重写都在这把锁里发 DDC，最坏 4 笔乘 2 s。因此一次调用观察到的耗时是秒级、上界约十秒，不是停止响应：查询放掉 `Disp->Lock` 之后才去拿 DDC 锁，不会反过来挡住出图路径，换模式不受它影响。
- 读不到或超时时不回错、不阻塞换模式：三项留**上一次成功现场读**的那一份，`err_age_ms` 报它距今的毫秒数；一次都没读成时四格全 `unread`。传输级的失败行由 DDC 入口按"同一口同一原因只写第一次、之后计数"写，查询这一路不重复它。
- 第一个口不参与这一段：查询在端口 0 不发 DDC 事务、不访问 hdmi0 控制器窗，因此出参里没有端口 0 的错误计数格（工具在端口 0 那一行写 `err_lanes n/a`）；端口 0 的 VP2 时序、`DSP_CTRL` 与 `INT_RAW` 照读，见下面两节。

## `int_raw` 只读不清的原因

查询读的是 `VP_INT_RAW`（`+0x0C`）并且**只读不清**：这一格是锁存的事件位，不是这一瞬间的电平，按位写 `INT_CLR`（`+0x04`）清得掉，清完再读就读不到那一位。这里不清 bit4 不是因为"清了也没用"，而是不让诊断往中断路径里写寄存器：`INT_CLR` 是中断服务例程按它自己读到的 `INT_STATUS` 清源的寄存器，诊断在 PASSIVE 抢着清一位，可能抹掉 ISR 没有处理的锁存事件。查询写寄存器的只有一处：SCDC 入口自己的 I2CM 初始化与收尾，见"现场读错误计数"一节。

- 这一格读到的是**锁存的事件位**，不是这一瞬间的电平：待机那一路就是靠"先写 `INT_CLR` 清 bit6、再轮询 `INT_RAW` 等它置起来"取得回执，开发板上多轮读到 `int_raw 0x000002af after clear -> 0x000002ef`（清完 bit6 是 0，事件到了才变 1）。
- 本驱动只使能 `FS_FIELD`（bit5）这一个中断源，ISR 清的是它从 `INT_STATUS` 读到的已知位，因此欠载位（bit4）在开中断之后没有任何路径再去清它。
- 结论：`int_raw` 的 `post_buf_empty` 说得出"这个口自清零以来欠过载"，说不出"这十秒里还在欠载"——第一次欠载之后它会一直读得到置位。要看一段时间的链路质量，用中断计数（0xE03 的 `IsrCount`、0xE01 的三路 ISR 计数）与现场读的三条通道错误计数（`err_lanes`）。

## 日志行

前缀与本模块有关的三条：`disp.hdmi:`（链路设置与关输出）、`disp.hpd:`（每秒守护）与启动时读开关的 `disp:`。格式与去重口径：

| 日志行 | 级别 | 什么时候有 |
|---|---|---|
| `disp: ScdcGraceMs <毫秒> (registry/default): after a mode set, the scdc watch only logs while the sink has not reported descrambling and rewrites after this many ms; 0 = old behavior (rewrite on the first beat)` | I | 启动时读 `ScdcGraceMs`，写取值与来源 |
| `disp.hdmi: port <口> link set: pixel <kHz>, char rate <kHz>, tmds clock 1/<10\|40>, scrambler <on\|off>, sink version <值>, scdc tmds_config 0x<前> -> 0x<后>, scramb_config0 wrote <0\|1>, state <名>` | I | 这一拍真的动了链路 |
| `disp.hdmi: port <口> link set: ... scrambler off, scrambler state is already off: nothing written` | I | 零写入那一拍（Linkr 与缺省开机采用这条） |
| `disp.hdmi: port <口> link off: ...` / `link off: scrambler state is already off, nothing written` | I | 关输出那一路，同上面两格的形状 |
| `disp.hpd: scdc watch port <口>: sink is not descrambling yet, <剩余> of <宽限> ms of grace left (scdc 0x20 0x.., 0x21 0x.., 0x40 0x..; char rate <kHz>, state <名>), streak <N> -> read only, nothing written` | D | 点亮/换模式后的宽限期内读到"没有解扰"；每拍一行，不占异常去重位 |
| `disp.hpd: scdc watch port 1: <健康结论> (scdc 0x20 0x.., 0x21 0x.., 0x40 0x..; char rate <kHz>, state <名>) -> <动作>` | W | 守护读到不健康的一拍；一段连续异常只写第一次 |
| `disp.hpd: scdc watch port 1: healthy again after <N> beat(s) (...; char rate <kHz>, rewrites <n>, link rebuilds <n>)` | I | 恢复健康时补一行，带上驱动加载以来累计的重写次数与链路重建次数 |
| `disp.hpd: scdc watch port 1: still <健康结论> after <n> rewrite(s) (scdc 0x20 0x.., 0x21 0x.., 0x40 0x..; char rate <kHz>, state on) -> link rebuild <i> of 3: port 1 off and on again with the current mode (...)` | W | 恢复阶梯的第二级：这一段已重写 5 次仍没恢复，这一拍改做链路重建；每次重建一行，随后是关停与恢复两张表的 `disp.power:` 行 |
| `disp.hpd: scdc watch port 1: link rebuild <i> of 3 done in <ms> ms: <宽>x<高> clock <kHz> khz lit again (state <名>, char rate <kHz>); the sink gets <ms> ms of grace again (link rebuilds <n> in total)` | I | 重建按原模式重新点亮；宽限期从这一刻重新起算 |
| `disp.hpd: scdc watch port 1: link rebuild <i> of 3 lit port 1 at <宽>x<高> clock <kHz> khz instead (the relight of the previous mode failed at <步>; ...)` | W | 原模式点不亮，恢复表回落 1080p60；下一拍扰码状态是"关"，守护整拍跳过 |
| `disp.hpd: scdc watch port 1: link rebuild <i> of 3 failed at <步> after <ms> ms: port 1 is off, child 1 is reported disconnected` | W | 两次都点不亮：恢复表已按关输出收口，守护向系统报目标 1 断开 |
| `disp.hpd: scdc watch port 1: link rebuild <i> of 3 stopped: the port 1 off sequence failed (<步>; ...), the relight is not tried` | W | 关停表没走完（端口 1 的关停各步本身不判失败，这一行只作防御） |
| `disp.hpd: scdc watch port 1: still <健康结论> after 3 link rebuild(s) (...): the rebuild limit is reached, only the sink tmds config is rewritten until the link stays healthy for 60 beat(s), the mode changes or port 1 goes off` | W | 这一段的重建次数用完，回到只重写；一段里只写一次 |
| `disp.hpd: scdc watch port <口>: cannot read the sink scdc (0x20, 0x21, 0x40; char rate <kHz>, state <名>): offset 0x<号> count 0x1 failed: <原因>, timeouts <n> nacks <n>, <剩余> of <宽限> ms of grace left, streak <N> -> read only` | W、I 或 E | 三项读不全的一拍，写出失败的那一笔。宽限期内与 HPD 低写 W，一段连续异常写一次；宽限期外同一口同一原因的第一次压到下一拍开头再写：这一拍之间 HPD 变低过写 I，行尾另有 ` (the hpd went low within one beat after the failure: the cable is being pulled or the sink dropped its hpd, not counted as a fault)`；HPD 一直为高写 E，行尾另有 ` (first time outside the grace for this port and reason; the hpd stayed high for one beat after the failure)`。之后写 W |
| `disp.hpd: scdc watch port <口>: rewrite failed (<链路原因>): offset 0x20 value 0x<值>: <原因>, timeouts <n> nacks <n>, scdc 0x20 last read 0x.., char rate <kHz>, link failures <n> (one line per reason)` | W、I 或 E | 重写 `0x20` 失败，级别规则同上一行；I 的行尾括号是 `(one line per reason; the hpd went low within one beat after the failure: …)`，E 的行尾括号是 `(one line per reason, first time outside the grace; the hpd stayed high for one beat after the failure)` |
| `disp.ddc: scdc read: port <口> offset 0x<号> count 0x<字节数> failed: <原因> (first time for this port and reason)`；写是 `scdc write: … value 0x<值> …` | E | 守护以外的 SCDC 传输失败；同一口同一原因只写第一次，之后计数 |
| `disp.ddc: scdc read: port <口> offset 0x<号> count 0x<字节数> failed: <原因> (the caller logs this failure)`；写同上 | D | 守护的 SCDC 传输失败，只在 `HdmiTestMask` 的 bit10 打开时写，每次一行 |
| `escape 0xE04: registers not read and no scdc transaction (power state D<n>, vop2 <mapped\|not mapped>): … later queries with this reason are only counted` | I | 适配器不在 D0（或 VOP2 没映射）时的查询只报软件记录；同一原因只写第一次 |
| `disp.mode: link query: port 1 scdc error counters <not read: the port is off\|not read: the hdmi clocks are off> (lit <0\|1>, cmu_status 0x<值>); no ddc transaction, err lanes and err age reported as unread (0xffffffff); later queries with this reason are counted only` | I | 0xE04 现场读被前提（`RkgDispCalcScdcErrSkip`）拦下：口关着或 hdmi1 三路时钟没全开。口关着时 `cmu_status` 没读、括号里另写 `, not read while the port is off`；同一原因只写第一次，之后的查询只计数 |

守护每秒读成功时不写日志（`disp.hpd:` 那几条只在异常、宽限期与恢复时出现）；`gpudiag link` 是唯一的"随时看一眼"的出口，它自己不发驱动日志。

## 模块内部的纯函数出口

接线与守护用这些纯函数决定动不动、怎么动，都在 `driver/dispout_calc.c`；诊断查询只用最后两个：

| 纯函数 | 判什么 | 用在哪 |
|---|---|---|
| `RkgDispCalcLinkPlan` | 这条模式能不能出、要不要扰码、走哪一档时钟比 | 模式能不能编程与点亮前的计划 |
| `RkgDispCalcLinkSteps` | 这一拍动哪几步（写显示器两位、开源端扰码、关扰码、清那两位） | 链路设置的开与关、关输出、守护重写 |
| `RkgDispCalcScdcWatchStep` | 这一拍跳过 / 只读 / 重写，含宽限期内"没解扰"只读这一档 | 每秒守护 |
| `RkgDispCalcScdcRelink` | 这一拍该重写时要不要改做链路重建（这一段重写够 5 次、重建不到 3 次、第二个口），并按这一拍改写重写次数、重建次数与连续健康拍数 | 每秒守护 |
| `RkgDispCalcScdcGraceStart` | 宽限期是否从这一拍重新起算（进入"开"或"开"下换了字符率） | 每秒守护 |
| `RkgDispCalcScdcGraceActive` | 这一拍在不在宽限期内（开关为 0、没起过窗口、到点都返回 0） | 每秒守护 |
| `RkgDispCalcDdcFailLevel` | DDC 入口的一次失败写 `E`、`D` 还是不写，调用方接管时不占"写过 `E`"的位 | SCDC 读写与 HDCP 探测 |
| `RkgDispCalcScdcWatchFailLevel` | 守护读写不成的那一行写 `W` 还是 `E` | 每秒守护 |
| `RkgDispCalcScdcWatchHold` | 读写不成的那一行会不会是第一条 `E`，是就压到下一拍再定级别（不改位图） | 每秒守护 |
| `RkgDispCalcScdcWatchHeldLevel` | 压下的那一行写 `I` 还是按宽限期外的规则写 `E`/`W`：这一拍之间 HPD 变低过写 `I` | 每秒守护 |
| `RkgDispCalcScdcHealth` | 三项读数健不健康（不含合规范那一格） | 守护每一拍的判定 |
| `RkgDispCalcScdcWatchHealth` | 先判 `0x20`/`0x21` 合不合规范，再取健康判定 | 守护每一拍的判定 |
| `RkgDispCalcScdcErrSkip` | 0xE04 现场读的前提：口关着（`lit` = 0，时钟不看）或 hdmi1 三路时钟没全开时整段不做 | 只有 0xE04 查询 |
| `RkgDispCalcScdcErrReadGate` | 诊断查询要不要发这笔错误计数读 | 只有 0xE04 查询 |
| `RkgDispCalcScdcErrCounts` | `0x50`～`0x55` 六个字节拆成三条通道的计数与有效性 | 只有 0xE04 查询 |

## 第一个口

第一个口与第二个口共用上面的接口与判据，只差"固件先点亮"这一层。这里记第一个口特有的读数与日志差别。

- `scrambler` 的初值：接管快照之后按快照的像素时钟填，高于 340 000 kHz 是 `on`、否则（含读回不可用的 0）是 `off`。`0x960` 只写不读，这一状态是推断出来的，不是读回来的。
- `scramb_last`（最后写进 `0x960` 的值）：第一个口在 `FirstPortModeset` = 0 时从没被驱动写过，读出来是 `none`；非 0 时才由换模式或整组写回的链路设置写进 0 或 1。
- 守护的日志：第一个口那一拍与第二个口同一形状，只是端口号是 0（`disp.hpd: scdc watch port 0: ...`）。放行只看开关 `Port0ScdcWatch`，扰码状态"开"才真读真写；Linkr（第一个口的模式都 ≤ 148.5 MHz、扰码状态"关"）下这一拍整拍跳过，`port 0` 那几条守护日志一条都不出现。
- 0xE04 查询仍不在端口 0 发 DDC 事务（`err_lanes` 恒 `n/a`，见上面"现场读错误计数"一节）：第一个口的 SCDC 读只发生在守护那一拍，与诊断查询是两条路。
- `writes`/`fails`/`restores` 三格是每口各自累加的软件计数，第一个口也仍然计。
