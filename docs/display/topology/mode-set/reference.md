# 模式设置：接口

- 文档号：`DSP-TOP-MODE`。

本文件写三个入口的原型与返回值、测试开关 `DispTestCommitFail`、日志行 `disp.mode:` 与提交失败那几行 `disp.vidpn:` 的含义，以及提交失败之后的恢复用的常量与日志行。

## 入口

| 入口 | 原型 | 说明 |
|---|---|---|
| `RkgDispPort1Preflight` | `driver/dispout_mode_k.h` 的 `dispout_mode.c` 一节 | 只读核对第二个口的上电前提；PASSIVE |
| `RkgDispPort1Connect` | 同上 | 前提核对与就绪准备（口没在出图时）、读 EDID 进 `Tgt[1]`、记连接态，不点亮；PASSIVE，读 EDID 时持 `Disp->Lock` |
| `RkgDispPort1EdidRead` | 同上 | 读一次第二个口的 EDID：口在出图时直接读，口关着时 PHY1 锁相给链路时钟、读完撤回；PASSIVE，持 `Disp->Lock` |
| `RkgDispPort1SetMode` | 同上 | 换模式；失败先换回提交前的模式，再失败按 1080p60 重做；PASSIVE，持 `Disp->Lock` |
| `RkgDispPort1Off` | 同上 | 关输出；PASSIVE，持 `Disp->Lock` |

- `RkgDispPort1Preflight` 返回值：`TRUE` = 前提全部满足；`FALSE` = 至少缺一项（日志结尾列出缺哪几项）。
- `RkgDispPort1Connect` 返回值：`TRUE` = 已点亮（EDID 读取失败只记日志，不影响返回值）；`FALSE` = 前提不满足或点亮失败，硬件已按相反顺序撤回。
- `RkgDispPort1SetMode` 的入参：`Back` 是提交前的模式（`NULL` = 没有，失败后直接按 1080p60 重做）；`TestFail` 非 0 时请求的模式在第 5 步按失败处理。
- `RkgDispPort1SetMode` 返回值：`TRUE` = 请求的模式已生效，入口在锁内把 `Port1Applied` 记成它，`Applied` 给同一个值。`FALSE` 时 `*Why` 是请求模式失败的原因，`*Result` 给硬件停在哪个模式：`RKG_DISP_MODESET_REFUSED`（校验失败或前提不满足，硬件不动）、`_BACK`（回到了 `Back`）、`_LOST`（停在 1080p60，或都失败已关输出）。点亮了的那一次都记进 `Port1Applied` 与 `Applied`；都失败时两者全 0。`Applied`、`Result` 可为 `NULL`。
- 纯函数在 `driver/dispout_calc.c`，原型在 `driver/dispout_calc_decls.h`（由 `driver/dispout_calc.h` 包含），取值定义在 `driver/dispout_regs.h`：
  - `RkgDispCalcPort1BindCheckScale`（`D26`、`D122`）：绑图层前按路径缩放核对提交的源模式与生效模式，返回 `RKG_DISP_BIND_OK`、`_NO_MODE`、`_SIZE` 或 `_SPAN`。
  - `RkgDispCalcPort1NextTry`、`RkgDispCalcPort1TryResult`（`D90`）：换模式的下一次尝试（`RKG_DISP_P1TRY_REQUEST`、`_BACK`、`_FALLBACK`、`_NONE`）与点亮了哪一次对应的结果码。换模式与显示器唤醒共用这一份尝试（`RkgDispPort1TryLocked`），点亮了的那一条就是生效模式。
  - `RkgDispCalcCommitResult`（`D90`）：各口的 `RKG_DISP_MODESET_*` 合成提交的结论与要换回的口。`RkgDispCalcTestCommitFail`（`D91`）：测试开关对这一次 Commit 换模式起不起作用；`RkgDispCalcTestPowerOnFail`（`port 0 power-on fail`）：测试开关 bit4/bit5 对第一个口上电的这一次尝试起不起作用。
  - `RkgDispCalcCommitFailMask`、`RkgDispCalcSetTimingPathOk`、`RkgDispCalcRecoverFed`（`D92`）：提交失败时请求的模式没有生效的口的位图（结果不是 `SAME` 也不是 `OK` 的口）；时序提交的一条路径按成功（`0xE`）还是失败（`0xD`）报（本体成功都报成功；本体失败时只有没有变化、目标不在失败位图里的路径报成功，位图为 0 时都报失败）；恢复判定里目标算不算有源（有源号并且这个源可见）。
  - `RkgDispCalcRecoverArm`、`RkgDispCalcRecoverHold`、`RkgDispCalcRecoverSwitch`、`RkgDispCalcRecoverStart`（`D92`；常量在 `driver/dispout_hpd.h`）：提交失败之后哪些口排恢复、哪些口从这里起挂起（`GiveUp`）或已在挂起里；挂起位在这一次事件之后的值（提交套上模式或真拔掉时解除）；恢复接回之后系统重新套用配置的那一次提交里测试开关的取值与用掉的“重新套用”位（KEEP 位置位时不清这个口的失败位）；热插拔线程这一拍对恢复请求的处置（`RKG_DISP_RECOVER_WAIT`、`_START`、`_IN_TOPO`、`_UNPLUGGED`）。
- `RkgDispPort1Off` 无返回值；可重复调。
- 调用点：`RkgDispStart` 里不管 `Hdmi1Port` 都调一次前提核对；三个入口在点亮与换模式之前再调一次，`FALSE` 时不点亮。`Hdmi1Port` = 1 时 `RkgDispStart` 调接上入口，`CommitVidPn` 在目标 1 的模式变了时调换模式入口。
- 图层补绑 `RkgDispPort1Bind` 由 Commit 末尾、提交失败而第二个口回到提交前的模式时、翻页确认地址后与目标 1 变可见时调；已绑、没点亮、复制中、地址不属于最新一次提交时是空操作。
- 只读 CRU、PMU1、PMU1CRU、SYS_GRF、VOP_GRF 与 VOP2 主窗；不读 HDMI 控制器与 PHY 的窗口。不改任何寄存器。
- 点亮、换模式、关输出只写第二个口的块与共享寄存器里 hdmi1 的字段。

## 注册表开关

| 名称 | 位置 | 类型 | 缺省值 | 生效时机 | 作用 |
|---|---|---|---|---|---|
| `DispTestCommitFail` | 服务键 `Parameters` 下 | `REG_DWORD` | 0 | `CommitVidPn` 每次提交与第一个口每次上电经 `RkgDispReadTestCommitFail`（`driver/dispout_core.c`）共用读一次，改后不用重启 GPU 设备 | 只用于测试（六位按位独立）：bit0（`0x1`）令第一个口 Commit 请求的模式在第 4 步（PHY0 lane）按失败处理，bit1（`0x2`）令第二个口 Commit 请求的模式在第 5 步（PHY1 lane）按失败处理（换回提交前模式不受影响）；bit2（`0x4`）与 bit0 一起、bit3（`0x8`）与 bit1 一起令恢复接回后系统重新套用配置的那一次也按失败处理；bit4（`0x10`）令第一个口显示器上电时请求的模式在第 4 步按失败处理（1080p60 回落不受影响）；bit5（`0x20`）令第一个口显示器上电时每一次尝试（请求的模式与 1080p60 回落）都按失败处理；bit6 及以上不起作用 |

- 名字与缺省值在 `driver/dispout.h`，六位常量在 `driver/dispout_regs.h`（`RKG_DISP_TEST_COMMIT_FAIL_PORT0` `0x1`、`_PORT1` `0x2`、`_PORT0_KEEP` `0x4`、`_PORT1_KEEP` `0x8`、`_PORT0_PWRON_REQ` `0x10`、`_PORT0_PWRON_ALL` `0x20`），读到的值缓存在 `RKG_DISP.Test.TestCommitFail`。
- Commit 位（bit0～bit3）不影响显示器上电，上电位（bit4～bit5）不影响 Commit。bit2、bit3 单独置位不让任何提交失败：它们只取消“开关对重新套用的那一次不起作用”这条规则。换回提交前模式的那一次在任何开关下都不失败。
- 读不到时按 0 处理：没有这个值不记日志；类型不是 `REG_DWORD` 等其余失败，同一个状态码只写第一次 `W`，之后只加 `TestCommitFailBadCount`。
- 测试做完后删掉这个值；没写时驱动的行为与没有这个开关时相同。

## 日志行 `disp.mode:`

### 前提核对 `port 1 preflight:`

一行写完。每项是“项名 值 ok/miss”，结尾是 `ready` 或缺哪几项。程序输出的字符串用英文。

| 字段 | 值 | 含义 |
|---|---|---|
| `pd_vo1` | `<pwr>/<status>` | PMU1 `+0x150` 与 `+0x290`；bit3 = 0 且 bit18 = 1 才算满足 |
| `clk_vo1` | `<gate59>` | CRU `GATE_CON59`；bit2/4/9 = 0 才算满足 |
| `clk_hdmitx1` | `<gate61>` | CRU `GATE_CON61`；bit2 = 0 且 bit7 = 0 才算满足 |
| `clk_hdmihdp1` | `<gate73>` | CRU `GATE_CON73`；bit13 = 0 才算满足 |
| `clk_hdptx1` | `<gate72>` | CRU `GATE_CON72`；bit6 = 0 才算满足 |
| `clk_vo1grf` | `<gate59>` | CRU `GATE_CON59`；bit12 = 0 才算满足 |
| `clk_gpio0` | `<gate5>` | PMU1CRU `GATE_CON5`；bit5 = 0 才算满足 |
| `phy1_rst` | `<srst3>/<srst4>` | PMU1CRU `SOFTRST_CON03` 与 `CON04`；只记现值，读到就判满足 |
| `hpd` | `0` 或 `1` | SYS_GRF `SOC_STATUS1` bit24；= 1 才算满足 |
| `hdmi1_free` | `<dsp_if_en>` 或 `ignored` | VOP2 `DSP_IF_EN`；接上路径 bit5 = 0 才算满足；换模式写 `ignored`（本口已点亮，bit5 为 1） |
| `esmart_pd` | `<sys_status0>` | VOP2 `SYS_STATUS0`；bit15 = 0 才算满足 |
| `vop_con2` | `<vop_con2>` | VOP_GRF `VOP_CON2` 现值（只记，不判） |
| `dsp_if_ctrl` | `<dsp_if_ctrl>` | VOP2 `DSP_IF_CTRL` 现值（只记，不判） |
| 结尾 | `ready` 或 `missing <项名…>` | 全部满足写 `ready`；否则列出缺的项名 |

- 映射失败的项按 `miss` 记，不能当成读到 0 就是门开。
- 值都是寄存器原文；判断口径见 [design.md](design.md)。

### 启动时打开第二个口

`RkgDispStart` 接管第一个口之后按 `PortMask` 决定是否动第二个口。前四行由 `dispout_core.c` 写，模式表那行由 `dispout_vidpn.c` 的 `RkgDispPortModeTable` 写。

| 日志行 | 含义 |
|---|---|
| `disp: Hdmi1Port <0/1> (<default\|registry>): PortMask 0x<掩码>, port 1 <reported\|not reported>` | 对象是显示上下文；取值是开关值与 `PortMask` 原值。`default` = 注册表没写，取缺省 1；`registry` = 写了的原值。只在上下文建立时写一行，`GpuDisplay` = 0 时不写 |
| `disp.mode: port 1 connect deferred: preflight not ready (hpd low or a clock gate closed); no writes, the hotplug thread connects it when it appears` | 对象是目标 1；前提核对没有 `ready`（HPD 低或有时钟门关）。不点亮、不写寄存器，留给热插拔线程 |
| `disp.mode: port 1 start: connected (edid valid <0/1>), target 1 reported (2 sources, 2 children); the os commit lights it` | 开机时已接上：读完 EDID、记连接态，目标 1 进 VidPn，系统的第一次提交点亮 |
| `disp.mode: port 1 start connect failed (<原因>); target 1 stays disconnected` | 开机时接上但点亮失败：目标 1 报告断开，第一个口不受影响；原因串写失败的那一步 |
| `disp.vidpn: target 1 mode list: <n> mode(s) from edid (<m> pll-usable), reported <r> after dedup, first <宽>x<高> clk <kHz> khz (<说明>), link max <kHz> khz (<原因>)` | 重建目标 1 的模式表。`n` = 表的条数；`m` = 锁相环可用的条数；`reported <r> after dedup` = 按宽高与有理数刷新率去重后报告给系统的条数；`first` = 第一条；`<说明>` 是 `the edid order`，或 `m` = 0 时 `no usable edid mode, 1080p60 fallback`；`link max <kHz> khz (<原因>)` = 这台显示器 EDID 给出的链路上限与限流原因。每次重建都写，内容与上一次相同时是 `D`，变了（含第一次、换了显示器）时是 `I` |

### 点亮、换模式与关输出

| 日志行 | 含义 |
|---|---|
| `port 1 lit at 1080p60 (<宽>x<高>, vic 16), no layer bound: background black` | 点亮成功，图层留给下一次 Commit 绑 |
| `port 1 connect done: edid <n> byte(s) in target 1 (valid <0/1>)` | EDID 已进 `Tgt[1]` |
| `port 1 lit but the edid read failed (status 0x…); connect continues` | 端口点亮但 EDID 读取失败；端口保持点亮 |
| `port 1 connect skipped: preflight did not report ready; no writes` | 前提不满足，未点亮 |
| `port 1 connect: already lit (vp1 on), nothing to do` | 已点亮，重复调用直接返回 |
| `port 1 mode change to <宽>x<高> clock <kHz> (vic <n>): …` | 换模式开始 |
| `port 1 <这一次> <宽>x<高> clock <kHz> khz (vic <n>) failed at <步骤> (register values in the disp.phy / disp.vop2 / disp.hdmi line above), <下一次>` | `<这一次>` 是 `mode change to`（请求的模式）、`change back to the pre-commit mode` 或 `1080p60 fallback`；`<下一次>` 是 `changing back to the pre-commit mode`、`retrying at 1080p60 (vic 16)` 或 `no more tries`。寄存器取值看紧挨着的上一行。测试开关造成的失败，步骤写 `phy lane failed (DispTestCommitFail bit1)` |
| `port 1 back to the pre-commit mode <宽>x<高> clock <kHz> khz (vic <n>) after the <宽>x<高> mode change failed at <步骤>` | 换回了提交前的模式；`Port1Applied` 与 `Applied` = 提交前的模式 |
| `port 1 fallback 1080p60 ok after the <宽>x<高> mode change failed at <步骤>` | 换回也失败（或没有提交前的模式），1080p60 点亮了；`Port1Applied` 与 `Applied` = 1080p60 |
| `port 1 mode change to <宽>x<高> failed at <步骤> and every retry failed (the last at <步骤>); port 1 off, Tgt[1].Connected 0; the disconnect of child 1 is queued: the hotplug thread reports it after the call returns, unless the commit-fail recovery or an hpd change reports it first` | `E`。都失败，已关输出，登记了待报断开；上报的那一行在 `disp.hpd:`（[热插拔 › 参考](../../monitors/hotplug/reference.md)） |
| `port 1 mode change rejected: <宽>x<高> clock <kHz> khz not usable (<原因>); no writes` | 校验失败，硬件不动 |
| `port 1 mode change skipped: preflight did not report ready; hardware stays on the current mode` | 前提不满足，留在当前模式 |
| `port 1 off: link off, layer closed, vp restored (wait hold <0/1>), phy1 reset, tx_on restored` | 关输出完成 |

### 两路输出的 Commit 与图层绑定

| 日志行 | 含义 |
|---|---|
| `disp.vidpn: commit: source <s> is not in the new topology (path count status 0x<状态>), handled as source off: target mask 0x<旧值> -> 0x0, visible 0, mode kept (recorded)` | 新拓扑里没有源 `<s>`，按关源记，Commit 返回成功。状态 `0xc01e0339` = `SOURCE_NOT_IN_TOPOLOGY`，`0x00000000` = 成功、0 条；`0x<旧值>` 是清掉前的目标位图 |
| `disp.vidpn: commit: source <s> path count failed (status 0x<状态>)` | 取源 `<s>` 的路径数失败（不是 `SOURCE_NOT_IN_TOPOLOGY`），整次提交返回这个状态，记录不动 |
| `port 1 commit: <宽>x<高> requested <刷新率> hz is not in the target 1 mode list (<n> mode(s) from edid); no hardware change` | 提交的源模式在目标 1 的模式表里找不到（EDID 没读到或尺寸对不上）；不动硬件。`requested 0 hz` 表示系统没给刷新率 |
| `port 1 commit: requested <宽>x<高> clk <kHz> khz was not applied (<原因>); port 1 is at <宽>x<高> clk <kHz> khz (<去向>); the commit fails` | 请求的模式没生效，Commit 判失败。`<去向>` 是 `no register written, the pre-commit mode`（没写硬件）、`back to the pre-commit mode`（换回了）或 `not the pre-commit mode: the 1080p60 fallback, 0x0 = off`（停在 1080p60；`0x0` 表示已关输出） |
| `port 1 commit: requested <宽>x<高>, applied <宽>x<高> clk <kHz> khz` | 换模式成功，请求模式已生效；`applied` 与 `clk` 是 `Port1Applied` 记下的模式 |
| `port 1 back: <宽>x<高> clk <kHz> khz (the pre-commit mode) applied again` | 第一个口失败，本次已换过的第二个口经换模式入口换回了提交前的模式 |
| `port 1 back: changing back to the pre-commit mode <宽>x<高> clk <kHz> khz failed (<原因>); port 1 is at <宽>x<高> clk <kHz> khz (0x0 = off)` | 换回失败，第二个口停在 1080p60 或已关输出 |
| `port 1 back: port 1 had no output of its own before this commit; turned off again (connected <0/1> kept)` | 提交前第二个口没有自己的输出：关掉这一次点亮的输出，连接态照旧 |
| `disp.vidpn: commit: the hardware did not take the requested mode (port 0: <结果>; port 1: <结果>; failed port mask 0x<m>): source modes, visibility, target masks and feeds restored to before this commit; returning 0xc01e0306 (vidpn modality not supported)` | 提交失败的总结行。`<结果>` 是 `no mode change`、`requested mode applied`、`refused, no register written`、`failed, back to the pre-commit mode`、`failed, NOT back to the pre-commit mode` 之一，换回过的口写换回的结果；`failed port mask` 是请求的模式没有生效的口。随后 Commit 的末行是 `commit: source … -> status 0xc01e0306` |
| `disp.mode: set timings: the commit failed (0x<状态>), failed port mask 0x<m>: the unchanged path(s) of target mask 0x<k> report 0xe (…), every other path reports 0xd (…)` | 时序提交的本体失败，每次一行。`0x<k>` 是仍然报 `0xE` 的目标（路径没有变化、目标不在失败的口里）；其余路径报 `0xD`，系统随后把它们的源设为不可见 |
| `disp.mode: port 0 desktop window (<commit-fail back\|commit>): the record was on esmart2 after a snapshot write back; moved back to cluster2 (esmart2 and cluster2 closed, cluster2 layer order), the next flip opens cluster2 with the main surface` | 整组写回之后桌面记录落在 ESMART2，这一次搬回了 CLUSTER2。`commit-fail back` = 提交失败回到提交前的模式时，`commit` = 之后时序不变的提交。没搬成时没有这一行，原因在 `disp.vop2:` 的桌面窗口行里（同一原因只写第一次） |
| `W disp.mode: port 0 commit: the window description <宽>x<高> pitch <n> could not be recorded after the desktop record moved back to cluster2 (<原因>); the window stays closed until the next commit` | 沿用固件时序的提交里搬回成功，但窗口的待写描述没记成；窗口关着，等下一次提交 |
| `disp: DispTestCommitFail 0x<旧值> -> 0x<新值> (<registry\|default>): …` | 测试开关的值变了（Commit 或第一个口上电读取时记录）；`default` 表示读不到、按 0 处理 |
| `disp: Parameters\DispTestCommitFail not readable (0x<状态>; want a REG_DWORD): using 0 (<n> read failure(s) so far)` | 测试开关读失败（值存在但读不出来），同一个状态码只写一次 |
| `port 1 bind (<commit\|visibility\|mode switch\|flip>): no scan address for source <s> from commit #<n> yet (scan #<n> pending #<n>); desktop stays unbound` | 提供像素给目标 1 的源没有属于最新一次提交的地址；图层留空，等翻页送来新地址 |
| `port 1 bind (<commit\|visibility\|mode switch\|flip>): Port1Applied is <宽>x<高> clk <kHz> khz (no applied mode recorded) while source <s> committed <宽>x<高>; desktop stays unbound` | 记下的生效模式宽或高为 0，不绑。正常换模式后不会出现；出现说明记账错了 |
| `port 1 bind (<commit\|visibility\|mode switch\|flip>): applied <宽>x<高> clk <kHz> khz but source <s> committed <宽>x<高> (the mode change fell back or was not applied); desktop stays unbound until the next commit` | 生效模式与提交模式尺寸不同（换模式停在 1080p60，或前提不满足没换）；缓冲与时序对不上，留黑等下一次 Commit |
| `port 1 bind (<commit\|visibility\|mode switch\|flip>): committed mode <宽>x<高> stride <n> gives span <n>, applied <宽>x<高> needs <n>; desktop stays unbound` | 提交模式的整面装不下生效模式，或几何算不出来；不绑 |
| `port 1 bind (<commit\|visibility\|mode switch\|flip>): desktop bound to vp1 at 0x…, <宽>x<高> pitch <n> span <n> (len from the committed mode)` | 绑定成功；长度用的是提交模式经翻页核对的整面字节数 |

- `<commit|visibility|mode switch|flip>` 说明这次补绑来自 Commit 末尾、目标 1 变可见、翻页慢路径确认了新地址，还是每帧翻页在 PASSIVE 时补一次；提交失败、第二个口回到提交前的模式时写 `commit-back`。
- 开发板实测：首次激活的正常顺序是 Commit（无地址、跳过）、`SetVidPnSourceAddress`、visibility（补绑）。
- 绑定只认与最新 `CommitSeq` 同一个号的地址（`ScanSeq` 或 `PendingSeq`）；换过模式后旧的 `ScanPa` 不会再拿来配新时序。
- 每个拒绝与跳过都写对象（port 1）、字段（模式、时钟、步骤）与取值；原因串是静态英文。
- 硬件序列的每一步在各自模块里另有日志：`disp.phy:`、`disp.vop2:`、`disp.hdmi:`、`disp.ddc:`。

### 提交失败之后的恢复

| 常量 | 取值 | 含义 |
|---|---|---|
| `RKG_DISP_RECOVER_DELAY_MS` | 1000 | 最后一次失败的提交之后等多久，热插拔线程才看目标有没有源 |
| `RKG_DISP_RECOVER_UNPLUG_MS` | 5000 | 开始恢复后这个口按拔掉读多久；`RKG_DISP_RECOVER_UNPLUG_TICKS` = 20 拍（每拍 250 ms） |

- 常量在 `driver/dispout_hpd.h`。状态在 `RKG_DISP` 的 `Recover.RecoverReq`（排了恢复的口）、`RecoverReqTime`（每个口最后一次失败的时刻）、`RecoverReapply`（开始恢复、未被提交用掉的口）、`RecoverHold`（恢复挂起的口）、`RecoverHeldFails`（挂起期间每个口失败的提交数），位同 `PortMask`；`CommitFailMask` 是最近一次提交里请求的模式没有生效的口，提交开始时清 0，时序提交回填各路径的结果时读。
- “目标有源”的判据是有源号并且这个源可见（`RkgDispCalcRecoverFed`）：时序提交报 `0xD` 之后系统只把源设为不可见，驱动记的源号不变。
- 没有注册表开关。热插拔线程不采的口（`Port0Hotplug` = 0 时的第一个口）不恢复。
- 每个口只恢复一次：接回之后系统重新套用配置的那一次也失败时，这个口进入恢复挂起（`RkgDispCalcRecoverHold`）。挂起期间它的提交失败不排恢复，只计数。解除只有两条：一次成功的提交给这个口套上了模式（系统回退到只用另一个目标的那次成功提交不算）；这个口真的拔掉一次（提交失败之后的恢复自己造成的拔掉不算）。

| 日志行 | 含义 |
|---|---|
| `disp.vidpn: commit: recovery armed for port mask 0x<m>: …` | 提交失败，位图 `0x<m>` 里的口排上了恢复；紧跟在 `the hardware did not take the requested mode` 那一行之后 |
| `W disp.vidpn: commit: port mask 0x<m> failed the commit that put it back after the commit-fail recovery: no second recovery; recovery held until a commit applies a mode to it or it is unplugged (it would loop otherwise); …` | 恢复接回之后系统重新套用配置的那一次也失败了，这个口从这一次起挂起、不再恢复；目标留在拓扑之外，直到系统给它套上模式成功、或它真的拔掉一次 |
| `W disp.vidpn: commit: port mask 0x<m> failed while its recovery is held (…): no recovery armed (<n> held failure(s); later ones are only counted)` | 挂起的口又失败了一次；每次挂起只写第一次，之后只计数 |
| `I disp.vidpn: commit: port mask 0x<m>: commit-fail recovery hold cleared, a commit applied a mode to it (<n> held failure(s))` | 一次成功的提交给这个口套上了模式，挂起解除；`<n>` 是挂起期间失败的提交数 |
| `I disp.hpd: port <p>: commit-fail recovery hold cleared, reported unplugged (<原因>) (<n> held failure(s))` | 这个口真的拔掉了一次，挂起解除。原因是 `the real hpd`、`HdmiTestMask bit0 put port 0 low` 或 `a hpd pulse longer than the threshold`；恢复自己造成的拔掉写这一行时不出现 |
| `W disp.vidpn: commit: port mask 0x<m> gets no commit-fail recovery: the hotplug thread does not sample it (HpdPorts 0x<n>, Port0Hotplug <n>); …` | 热插拔线程不采这个口，排不了恢复 |
| `disp.vidpn: commit: port mask 0x<m> is put back by the os after the commit-fail recovery: DispTestCommitFail 0x<旧值> does not apply to this commit (0x<n> used)` | 恢复接回之后系统重新套用配置的那一次提交；`0x<n>` 是这一次实际起作用的开关值 |
| `W disp.hpd: port <p>: target <p> still has no source <n> ms after the failed commit (the os left it without paths): port <p> reads as unplugged for 5000 ms, then follows its real hpd again; …` | 开始恢复；目标没有源号（系统送过撤路径的提交） |
| `W disp.hpd: port <p>: target <p> still has no source <n> ms after the failed commit (source <s> feeds it in the driver's record, but the os made that source invisible and did not show it again: …): port <p> reads as unplugged for 5000 ms, then follows its real hpd again; …` | 开始恢复；目标仍记着源 `<s>`，但系统把这个源设为不可见之后没有再设回（时序提交报 `0xD` 之后的情形） |
| `disp.hpd: hdmi0 status change: soc_status1 0x<原值> -> connected 0 (child 0, hpd read as low by the commit-fail recovery)` | 第一个口因恢复报出断开；第二个口是 `hdmi1 status change: … -> connected 0 (child 1)`，随后关输出 |
| `disp.hpd: port 0: the simulated unplug of the commit-fail recovery is over, port 0 follows its real hpd (<0/1>) again` | 5 s 到点；第二个口是 `port 1: … port 1 follows its hpd (<0/1>) again`。随后两拍报出接上，系统按保存的配置提交 |
| `disp.hpd: port <p>: target <p> has source <s> again <n> ms after the failed commit (the source is visible): no recovery` | 到点时目标有源并且源可见（系统已把它放回拓扑，或它的路径没有失败），撤掉请求 |
| `disp.hpd: port <p>: reported unplugged <n> ms after the failed commit: no recovery (…)` | 到点时这个口已按拔掉报着（真拔了线），撤掉请求；接上时系统本来就会重新套用配置 |
