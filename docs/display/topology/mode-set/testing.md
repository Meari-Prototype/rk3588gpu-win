# 模式设置：测试

- 文档号：`DSP-TOP-MODE`。

本文件写本模块的单元测试、开发板测试与验证记录。

## 单元测试

前提核对与三个入口要映射寄存器、等硬件，不是纯函数，不进主机单测。后处理区与 `LINE_FLAG` 的算法是纯函数（`RkgDispCalcPostRegion`、`RkgDispCalcLineFlag`），由 `hosttest_disp.c` 的 `DSP-HDMI-VP post region` 组覆盖：

- 1080p60 计算得到 `0x00C00840` 与 `0x00290461`、`LINE_FLAG` NUM0 `0x461`，与旧实现写死的常量一致。
- 720p60 与 Pixio 2560×1440@60 两组值与 `RkgDispCalcVpTiming` 写出的 `HACT_ST_END`、`VACT_ST_END` 逐字相等。
- 空模式、几何为 0、同步宽度为 0、前肩为 0、总数不超过同步起点时返回 0，两个出参清零。

换模式与绑图层前的核对（`RkgDispCalcPort1BindCheckScale`，路径缩放取 Identity）由 `DSP-TOP-MODE port1 mode switch` 组覆盖，输入取开发板上“只用第二台”的换模式序列：

- 开机按 VIC 16 点亮；commit #2 的 1920x1080 在 Pixio 模式表里是首选详细时序，与 VIC 16 同一条时序，不换模式；绑定长度 8294400。
- commit #3 换 2560x1440：记 `2560x1440 clk 241700`，stride 10240 时绑定长度 14745600；旧代码记下的 0x0 判 `NO_MODE`。
- commit #4 换回 1920x1080：记 `1920x1080 clk 148500`，绑定长度 8294400。
- 请求失败、1080p60 重做成功记 VIC 16，提交模式仍是 2560x1440 时判 `SIZE`；请求与重做都失败时不再试、按丢失收口；没有回退模式、没有请求模式、唤醒模式本身是 1080p60、提交前的模式是 1080p60 时序几种尝试顺序（`RkgDispCalcPort1NextTry`）。
- 核对的边界：行距 0、行距小于宽 × 4、行距更大、生效模式行同步宽度 0 或高为 0、空指针。

硬件设不上请求的模式时返回什么、两个口回到哪个模式，由 `DSP-TOP-MODE commit fail back` 组覆盖；测试开关由 `DSP-TOP-MODE commit fail switch` 组覆盖：

- 第二个口的尝试先后（`RkgDispCalcPort1NextTry`）：Pixio 1920×1080@60 换 1280×720@60 时是请求 → 换回 1080p60，换回失败后不再重做 1080p60（提交前的模式就是它）；2560×1440 换 720p60 时是请求 → 换回 2560×1440 → 1080p60；没有提交前的模式、与请求同一条、取不到 VIC 16、请求为空各一格。结果码：请求 → `OK`，换回 → `BACK`，1080p60 或都失败 → `LOST`。
- 第一个口的四种处置（`RkgDispCalcPort0Back`）：模式取 Linkr 板上 EDID 解析出的 1080p60、720p60、1600×1200@30 与开发板上失败过的 1024×768@30（32 500 kHz），固件时序取板上冷开机读回的 VP2 时序。提交前 1080p60、写回之后只记录（判据 1）；提交前 720p60 要换回（判据 2）；写回时 PHY0 没重走成或快照时钟为 0 时换回；另有 8 格全表。
- 两个口的结果合成（`RkgDispCalcCommitResult`）：15 组，含两个目标一失败一成功（要换回的位图 `0x2`）、不动硬件的失败（`REFUSED` 也判失败）与不认识的取值；空指针与条数 0。
- 测试开关（`RkgDispCalcTestCommitFail`）：开关取 0、1、2、3、没定义的 0x4、全 1 与全 1 去掉 bit0，端口取 0、1 与越界的 2，请求与换回各一遍，共 42 格；另把开关 2 代入第二个口的尝试循环，请求失败、换回成功，结果 `BACK`。

提交失败之后的恢复由 `DSP-TOP-MODE commit fail recovery` 组覆盖，时刻取开发板实测的失败序列（第一次失败、72 ms 后 0 条路径的提交、214 ms 后第二次失败）：

- 排恢复（`RkgDispCalcRecoverArm`）：16 行，前 10 行挂起为 0、期望与原先相同：板上单显示器（涉及 `0x1`、`HpdPorts` 为 `0x3` 与 `0x1`）、重新套用的那一次也失败（放弃）、`Port0Hotplug` = 0（排不了）、第二个口、复制、热插拔线程没起来、没有涉及的口与口号 2 以上。后 6 行是挂起：同一个口既用掉位又挂着时放弃优先、复制里一个口挂着一个口仍然排、挂起的口再失败不排、挂起的口与线程不采的口同时出现、口号 2 以上的挂起位不起作用；出参为空。
- 挂起位（`RkgDispCalcRecoverHold`）：6 行，覆盖一次成功的提交给这个口套上模式（解除）、真拔掉一次（解除）、只用目标 1 的成功提交（第一个口仍挂着）、重新套用的那一次也失败（置挂起）、口号 2 以上与同一口既放弃又套上模式；另核对一次真拔掉只解除自己的口、恢复自己造成的拔掉传 0 不解除。
- 开关取值（`RkgDispCalcRecoverSwitch`）：开关 0、1、2、3、全 1 × “重新套用”位 0～3 × 给了模式的口 0～3，共 80 格，用 `RkgDispCalcTestCommitFail` 核对：两者都有的口开关不起作用并用掉这一位，另一个口照旧，定义之外的位不动。全 1 那一行含 bit2、bit3，两个口的失败位都不清，回值等于开关值（改期望的原因：KEEP 位置位时不清这个口的失败位）。另有 6 格：bit2、bit3 对各自的“重新套用”那一次起作用、位仍然算用掉、另一个口仍然清掉、没有用掉位时开关原样。另有开关 1 的三格（接回后提交、0 条路径不用掉、复制里第二个口仍失败）。
- 线程处置（`RkgDispCalcRecoverStart`）：11 行，含板上 72 ms 与 214 ms 两个时刻、999 ms 与 1000 ms 的边界、有源优先于拔掉。
- 按驱动的先后把提交一侧与线程一侧交错走完一整轮，线程相位取 0、100、249 ms：两次失败都排上、0 条路径的提交不触发；第二次失败后 1099～1249 ms 开始；开始后 1750 ms 报出拔掉、5250 ms 报出接上（断开 3500 ms）；接上那一拍系统按保存的配置提交，开关 1 不让它失败，“重新套用”位用掉，挂起始终为 0；第一次失败到接回 6563～6713 ms；之后再请求 1280×720 仍到达驱动、仍然失败并再排一次。
- 同一轮改走开关 5（bit0 与 bit2，失败持续）：接回之后的那一次仍失败，这个口从那一次起挂起，随后同一轮的 3 次失败都只挂起、只计数（3 次）；模拟到 120 s，第二次开始恢复的次数为 0。这是开发板上每 7 s 一次的模拟拔插的短复现。
- 挂起之后一次给第一个口模式的成功提交：挂起解除、失败计数清 0，下一次失败重新排恢复。
- 开发板实测序列：开始时“重新套用”位 `0x1`、挂起 0、`HpdPorts` `0x3`、开关 0，按 C1～C8 走：C1 放弃第一个口、只给第二个口排恢复；C2、C3、C5～C7 第一个口都挂着、只给第二个口排；C4、C8 只用目标 1 的成功提交（`ModeMask` `0x2`）不解除第一个口的挂起。之后第一个口没有请求，183.80 s 那一拍不开始恢复；第二个口到点时目标 1 有源，撤掉请求。
- 时序提交失败、系统只把源设为不可见的情形（16 项），输入取开发板实测（两台显示器扩展，源 1 给第一个口、源 0 给第二个口；第一个口请求 1280×720 失败并回到提交前的 3840×2160，第二个口没有变化；失败在 257850 ms，线程在 258871 ms 到点）：
  - 失败的口（`RkgDispCalcCommitFailMask`）：结果 `BACK`、`SAME` 得 `0x1`；`REFUSED`、`LOST` 也算失败，`OK`、`SAME` 不算；空指针得 0。
  - 各路径的结果（`RkgDispCalcSetTimingPathOk`）：实测的两条路径，目标 1（没有变化）报 `0xE`、目标 0（有变化）报 `0xD`；本体成功、更新类型 0～3、失败位图 0～3、目标 0～1 共 96 格与定义逐格相同；失败位图为 0 时都报失败；目标号 32 以上报失败。
  - 目标算不算有源（`RkgDispCalcRecoverFed`）：有源号且可见才算；源号越界不算。
  - 到点那一拍：只看源号时两个口都撤掉请求（开发板上两台显示器 145 s 没有桌面的原因）；按“有源号并且可见”判，第二个口撤掉请求、第一个口开始恢复；两个源都不可见时两个口都开始。
  - 整轮走到 120 s：开关 5 与开关 1 各只开始恢复一次，开关 5 在接回之后的那一次失败时挂起。
  - 写回之后桌面搬回 CLUSTER2 的判定（`RkgDispCalcPort0DeskClosedPlan`）：实测的 1280×720 源、3840×2160 目标（缩放 3 倍，在 Cluster 窗口的 4 倍之内）可搬；没接管、显示器关着、快照里没有 Cluster 项、电源域关着、缩放超出范围各一格不搬。
- 第二个口换模式全部失败之后的待报断开（`RkgDispCalcPort1DiscAct`，`TestPort1QueuedDisc`）：判定 12 行（没有登记、连接态回到 1 优先、DDI 还在、999 ms 与 1000 ms 的边界、恢复排着、恢复正在按拔掉读、稳定态是拔掉、登记多次且很久之后）；按驱动的先后走一轮：第一次失败排恢复，恢复按拔掉读满 2000 ms 之后由拔掉一支上报、清掉登记，线程不报；接回之后重新套用的那一次也失败时挂起、不排恢复，线程在登记之后 1000 ms 上报一次；挂起期间又失败同样上报一次；登记之后 500 ms 又点亮时清掉登记、不上报。
- 另有：重新套用的那一次硬件真的失败（放弃并挂起，不循环）；到点时目标已有源或已拔掉（撤掉请求）；`Port0Hotplug` = 0；已在进行的更长的模拟拔掉不缩短；第二个口两个方向都是 2 个采样，系统看到整 5000 ms 的断开。

第一个口的提交要不要写寄存器（`RkgDispCalcPort0Change`、`RkgDispCalcPort0GeomSame`）由 `DSP-TOP-VIDPN port0 scale` 组覆盖，几何取 `RkgDispCalcPort0Geom` 计算的 1920×1080 1:1 窗口（行距 7680）与 3840×2160 缩到 1080p 的窗口（行距 15360），时序取 1080p60 148500 kHz：

- 开发板实测：提交前源 0、提交后源 1，时序与 1920×1080 几何都不变：只重写窗口，原因 `the source changed`。
- 源同为 0，时序与几何都不变：不写寄存器。源同为 0，几何换成 4K 缩到 1080p：只重写窗口，原因 `the window geometry changed`。
- 源与几何都变：原因报源变了；提交前没有源（`RKG_DISP_FEED_NONE`）：算源变了；提交前没有几何记录：只重写窗口；时序不同（源也变了）：六步，原因 `the timing changed`。
- 几何比较的空指针与原因出参为空各一格。

命令（电脑上）：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`compile: ok (0 warnings)`、`RESULT: PASS`、末行 `SELFTEST-DISP: PASS`，关键行是 `hosttest_disp: <n> ok, 0 FAIL`。

写回快照之后桌面搬回 CLUSTER2 的调用由本机内核垫片测试 `test_kmd_dispback`（`test\kshim\test_kmd_dispback.c`）覆盖。上面 `DSP-TOP-MODE` 组只调纯函数 `RkgDispCalcPort0DeskClosedPlan`，`RkgDispCommitPort0Back` 漏调搬回时照样通过；这个程序直接调 `RkgDispCommitPort0Back`，经 `RkgDispCommitPort0DeskReclaim` 与 `RkgDispPort0DeskToClusterClosed` 写虚拟 VOP2 寄存器：

- 输入（开发板实测，`DispTestCommitFail` = 5）：第一个口请求 1280×720（74 250 kHz）在第 4 步失败并按快照写回；提交前的模式 3840×2160（594 000 kHz）就是写回恢复的固件时序（VP2 时序 `0x11300058`、`0x01801080`、`0x08ca000a`、`0x005208c2`，`DSP_CTRL` `0xf`，固件扫描地址 `0xe5f20000`）；提交前的窗口 1920×1080 行距 7680 放大到 3840×2160，属于源 1 的提交 #4；`DeskCluster` 3，第一个口桌面 ESMART2（MST 偏移 `0x1c14`），第二个口桌面 CLUSTER1（`0x1210`），换到 CLUSTER2 已试 1 次、成 1 次。
- 期望：回 `RKG_DISP_MODESET_BACK`，两个口的结果合成为提交失败，状态 `0xc01e0306`；生效模式记回 3840×2160；桌面记录是 CLUSTER2（MST 偏移 `0x1410`，与重启之后的开发板读数相同）；换到 CLUSTER2 的次数与成功次数都是 2；层 0 几何作废，窗口描述 1920×1080 行距 7680 记为待写，由下一笔翻页按 CLUSTER2 打开窗口。
- 用例：只记回生效模式的一支按缩放取值拉伸、`UNPINNED`、`NOTSPECIFIED` 各运行一次（开发板日志没有提交前那条路径的缩放取值）；提交前没有生效模式的一支运行一次。
- 去掉 `RkgDispCommitPort0Back` 里两处搬回的调用时，四个用例各有 3 项失败（桌面记录仍是 ESMART2、`0x1c14`；换到 CLUSTER2 的次数仍是 1；没有搬回的日志行），共 12 项。

命令（电脑上）：

```
pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_dispback
```

结果：`test_kmd_dispback compile: ok (0 warnings)`、`test_kmd_dispback: 40 ok, 0 FAIL`、末行 `SELFTEST-KSHIM: PASS (40 ok, 0 warnings)`。

## 开发板测试

前提核对与点亮：

1. 装包，重启开发板（新路径是缺省）。结果：日志有一行 `disp.mode: port 1 preflight:`，每项写现值与 `ok` 或 `miss`，结尾是 `ready` 或缺哪几项。
2. 第二个口接着显示器时，日志有 `port 1 lit at 1080p60`、`port 1 connect done: edid 384 byte(s)`、`disp.phy:` 的 `pll locked`、`disp.vop2:` 的 `cfg_done confirmed`、`disp.hdmi:` 的控制器配置与 `avmute`。
3. 前提不满足时日志是 `port 1 connect deferred: preflight not ready` 或 `port 1 connect skipped`，没有寄存器写入；接上线后热插拔线程点亮。

运行中换模式（只用第二台，`display-mode.ps1 -Width 2560 -Height 1440`，再换回 `-Width 1920 -Height 1080`）：

1. 提交行是 `port 1 commit: requested 2560x1440, applied 2560x1440 clk 241700 khz`；换回时是 `requested 1920x1080, applied 1920x1080 clk 148500 khz`。
2. 紧接着有 `port 1 bind (mode switch)` 或 `port 1 bind (visibility)` 的 `desktop bound to vp1`，2560x1440 时 `pitch 10240 span 14745600`，1920x1080 时 `pitch 7680 span 8294400`。
3. 没有 `no applied mode recorded`。出现 `failed at <步骤>, applied the 1080p60 fallback` 时，看紧挨着的上一行 `disp.phy:`、`disp.vop2:` 或 `disp.hdmi:` 的寄存器取值。
4. 第二台有桌面。

硬件设不上请求的模式（用测试开关 `DispTestCommitFail` 造成失败）。失败之后系统要约 7 s 才把目标放回拓扑，每次换模式之后等 10 s 再查询或再换。本组第 6、8 条由下面“上板切片 `commit-fail` 的四片”执行：`db-prep` 做准备，`persistent-fail` 测持续失败，`prep-transient` 重做准备，`transient-fail` 测转瞬失败；人工步骤保留为造法的出处与单独排障用。

注入的前提：

- 开关的 bit0～bit3 只作用于提交换模式的路径（`RkgDispCommitPort0Mode` 调 `RkgDispPort0SetMode`）。提交失败之后的恢复只由这条路径排（`RkgDispCommitArmRecover`）；第一个口上电的路径（`RkgDispPowerProgram`）失败时清掉连接状态、上报断开，不排这条恢复。
- 注入时第一个口必须亮着，目标 0 在拓扑里；第 6、8 条还要求显示配置数据库里第一个口保存的输出时序不是固件时序：系统接回之后按保存的配置重新提交，这一次要换时序，测试开关才作用得到它。保存的是固件时序时，这一次只重写窗口（`layer only`），开关作用不到。
- 不能用 `HdmiTestMask` 模拟拔掉来造成"接回之后的提交失败"。模拟拔掉时目标 0 还在拓扑里，系统送 `active 0` 把口关断；接回之后的提交在口关断时只记录、不写寄存器（日志 `port 0 commit: … recorded …, no register written: the display is off`），驱动看来是成功，恢复不会开始，随后由上电路径点亮。
- 真实的持续失败（第一个口的快照时钟为 0）时关口的核对失败、口关不掉，系统之后的提交都走提交换模式的路径。口亮着时让换模式失败，与这种故障一致。
- 系统经 `DxgkDdiSetTimingsFromVidPn` 提交时（缺省），一次失败只有一段失败的日志，没有 `commit: 0 path(s)`，也没有第二次失败；失败那一段之后多一行 `set timings: the commit failed`，1 s 后开始恢复的那一行带 `source <s> feeds it in the driver's record, but the os made that source invisible`。第 1～4 条的“两段失败与中间的 `commit: 0 path(s)`”是系统经 `DxgkDdiCommitVidPn` 提交时的日志；经时序提交时按本条核对，其余期望相同。
- 两台显示器、扩展时，只有请求的模式没有生效的口报 `0xD`；另一个口的路径没有变化，报 `0xE`，它的桌面不中断。`recovery armed for port mask` 的位图是这次提交涉及的口（两台都在时是 `0x3`），到点时没有失败的口写 `has source <s> again … (the source is visible): no recovery`。

1. 只接第一个口。开关设 1，第一个口从 1920×1080@60 换 1280×720@60。结果：`display-mode.ps1` 报失败。日志依次有：
   - 两段 `port 0 commit: <宽>x<高> clk <n> khz failed at step 4 (phy lane failed (DispTestCommitFail bit0)); writing the snapshot back` 与 `commit: the hardware did not take the requested mode`，各跟一行 `commit: recovery armed for port mask 0x1`，两段之间是 `commit: 0 path(s)`。
   - 约 1 s 后 `port 0: target 0 still has no source … reads as unplugged for 5000 ms`，约 2 s 后 `hdmi0 status change: … -> connected 0 (child 0, hpd read as low by the commit-fail recovery)`。
   - 5 s 到点的 `the simulated unplug of the commit-fail recovery is over`、`-> connected 1 (child 0)`，随后 `commit: port mask 0x1 is put back by the os after the commit-fail recovery` 与一次成功的提交。

   10 s 后 `display-topo -Mode query` 的目标 0 为 `active=True`、1920×1080，Linkr 为桌面。
2. 开关仍为 1，再请求 1600×1200@30。结果：驱动收到提交（有 `disp.vidpn: commit` 行），结果同第 1 条。
3. 开关为 0 时第一个口换 1280×720@60，成功；开关设 1 后再换 1600×1200@30。结果：报失败；恢复之后是显示配置数据库里的模式：`display-mode.ps1` 不写数据库时回到 1920×1080@60，不是 1280×720@60。
4. 两个口都接显示器。开关设 2，第二个口从 1920×1080@60 换 1280×720@60。结果：报失败；日志有 `port 1 back to the pre-commit mode 1920x1080`。系统撤掉目标 1 时第二个口按同一条路恢复（`hdmi1 status change: … -> connected 0 (child 1)`、关输出；5 s 后接回只读 EDID、报告连接 `-> connected 1 (child 1)`，不点亮），之后系统按保存的配置提交，由这次提交点亮。
5. 删掉开关，两个口各换 1280×720@60 一次，再换回 1920×1080@60。结果：都成功，Linkr 为桌面；没有 `recovery armed` 行。
6. 失败持续（第一个口设不上任何请求的模式）：恢复只开始一次。
   - 前提：两个口都接显示器、扩展；第一个口的显示器以 3840×2160@60 为首选时序（例如 Pixio），第一个口沿用固件的 3840×2160 时序、桌面 1920×1080（开机时的样子）；开关 `DispTestCommitFail` 不存在。`<第一个口>` 是 `display-mode.ps1 -Query` 里 `target=0` 那条路径的 `gdi=` 名（`\\.\DISPLAYn`）。本次开机的日志里没有快照时钟为 0 的拒绝 `port 0 commit: … refused at step 0: no relock clock (…)`；有的话先拔插一次第一个口的线缆，见 [热插拔排障](../../monitors/hotplug/troubleshooting.md)。
   - 准备（三次换模式，各黑屏一下）：
     1. `display-topo.ps1 -Mode save -File <文件>`：存下现在的拓扑与模式，第 7 条按它恢复。
     2. `display-mode.ps1 -Display <第一个口> -Width 1280 -Height 720 -Hz 60 -Native -Save`：显示配置数据库里第一个口存成 1280×720 时序，结果 `saved=yes`。
     3. `display-mode.ps1 -Display <第一个口> -Width 3840 -Height 2160 -Hz 60 -Native`，再 `display-mode.ps1 -Display <第一个口> -Width 1920 -Height 1080 -Hz 60`，两次都不保存：第一个口回到固件时序、桌面 1920×1080。随后 `display-mode.ps1 -Display <第一个口> -Query` 的 `saved mode` 行是 `1280x720@60Hz/orient0; current 1920x1080@60Hz/orient0; same=no`。
   - 注入：开关设 5（bit0 与 bit2）；`display-mode.ps1 -Display <第一个口> -Width 1280 -Height 720 -Hz 60 -Native`（不保存）。不使用 `HdmiTestMask`。
   - 注入生效的前提核对（设开关之后的日志）：换桌面那一步是 `port 0 commit: 3840x2160 clk 594000 khz is already the active timing; the window geometry changed (…): layer only`；换时序那一步有 `port 0 commit: 1280x720 clk 74250 khz failed at step 4 (phy lane failed (DispTestCommitFail bit0)); writing the snapshot back`，其后依次有 `port 0 back: the pre-commit mode 3840x2160 clk 594000 khz is the firmware timing the snapshot write back restored`、`commit: the hardware did not take the requested mode (port 0: failed, back to the pre-commit mode; port 1: no mode change; failed port mask 0x1)`、`commit: recovery armed for port mask 0x3` 与 `set timings: the commit failed (0xc01e0306), failed port mask 0x1: the unchanged path(s) of target mask 0x2 report 0xe`。不成立时本条记"注入未生效"，不判通过，取回日志分析。
   - 结果（注入之后 90 s 内）：
     - `display-mode.ps1` 以 1 退出：`SetDisplayConfig(APPLY flags=0xA0)` 本身回 `ERROR_SUCCESS (0)`，失败由 1.5 s 的读回报出（`path source <s> -> target 0 is no longer active`）。
     - 约 1 s 后 `port 1: target 1 has source <s> again … (the source is visible): no recovery`；恢复行 `port 0: target 0 still has no source … after the failed commit (source <s> feeds it in the driver's record, but the os made that source invisible …)`。整段恢复行（`port 0: target 0 still has no source`）恰好 1 行，`port 1: target 1 still has no source` 0 行，`hdmi0 status change: … -> connected 0 (child 0, hpd read as low by the commit-fail recovery)` 恰好 1 行，之后有 `the simulated unplug of the commit-fail recovery is over`。
     - 接回之后系统按数据库里的配置提交（`commit: source <s> 1280x720 target 0 mode 1280x720 …`），这一次用掉"重新套用"位而开关不变：`commit: port mask 0x1 is put back by the os after the commit-fail recovery: DispTestCommitFail 0x5 does not apply to this commit (0x5 used)` 恰好 1 行；它仍失败，`port 0 commit: 1280x720 clk 74250 khz failed at step 4` 一共 2 行以上；`commit: port mask 0x1 failed the commit that put it back after the commit-fail recovery: no second recovery; recovery held …` 恰好 1 行。
     - 之后 `recovery is held` 的 `W` 至多 1 行。
   - 记录（不判）：挂起之后系统换拓扑重试的各次提交（`commit: source 4294967293 … path(s)` 各行）与最后停在哪一种拓扑；隔 30 s 的两张 Linkr 截图。第二个口的桌面在整个过程中是否中断只记录，不判。
   - 造法的依据：
     - 换模式工具先用 `ChangeDisplaySettingsEx` 只换桌面分辨率，再用 `SetDisplayConfig` 换输出时序。第一个口在固件时序（显示器的首选时序）上时，第一步只重写窗口，失败只发生在第二步（开发板实测）。第一个口停在别的时序上时，第一步系统挑哪个输出时序没有开发板实测，第一步就可能换时序、在第一步失败。
     - 系统经 `DxgkDdiSetTimingsFromVidPn` 提交，只有目标 0 的路径报 `0xd`：系统只把这条路径的源设为不可见，不再调驱动；模拟拔掉期间系统没有提交（目标 0 已不在它的拓扑里），接回之后约 0.2 s 按数据库里这组显示器的配置提交两条路径（开发板实测）。
     - 数据库里第一个口是 1280×720 时，接回之后的这次提交要换时序，开关的 bit2 让它再失败，走到"只恢复一次"；数据库里是固件时序时这次提交只重写窗口，走不到。
7. 收尾：删掉开关；`display-topo.ps1 -Mode restore -File <第 6 条准备第 1 步的文件>` 报 `RESULT mode=restore validate=0 apply=0 verify=ok`，两个目标 `active=True`；从注入算起的日志有一行 `commit: port mask 0x1: commit-fail recovery hold cleared, a commit applied a mode to it`（系统在挂起之后换拓扑重试、有一次给第一个口套上了模式时，这一行在恢复之前已经写出）。恢复同时写回数据库，第一个口保存的时序回到准备之前。
8. 转瞬失败仍然恢复（只有一次提交失败）。
   - 前提与准备同第 6 条。第 7 条已把数据库写回准备之前，要重做准备第 2、3 步；第 1 步的文件可以沿用。
   - 注入：开关设 1；`display-mode.ps1 -Display <第一个口> -Width 1280 -Height 720 -Hz 60 -Native`（不保存）。不使用 `HdmiTestMask`。前提核对同第 6 条（开关那一行是 `DispTestCommitFail 0x0 -> 0x1`），不成立时记"注入未生效"。
   - 结果（注入之后 60 s 内）：恢复行（`port 0: target 0 still has no source … the os made that source invisible …`）恰好 1 行，第二个口是 `has source <s> again … (the source is visible): no recovery`；`-> connected 0 (child 0, hpd read as low by the commit-fail recovery)` 恰好 1 行；接回之后 `commit: port mask 0x1 is put back by the os after the commit-fail recovery: DispTestCommitFail 0x1 does not apply to this commit (0x0 used)` 恰好 1 行，随后 `port 0 commit: 1280x720 clk 74250 khz vic <n> applied (…)` 与 `source <s> port 0 window <n>: desktop window opened`；`port 0 commit: 1280x720 clk 74250 khz failed at step 4` 只有注入那 1 行；没有 `failed the commit that put it back` 与 `recovery is held` 行。随后 `display-topo.ps1 -Mode query` 里接 Pixio 的目标 `active=True`、`mode=1280x720`，Linkr 为桌面。
   - 收尾：删掉开关；`display-topo.ps1 -Mode restore -File <第 6 条准备第 1 步的文件>`，报 `verify=ok`。
   - 准备与第 6 条相同的原因：数据库里第一个口保存的是固件时序时，同一造法里接回之后那一次只重写窗口，开关本来就作用不到，测不出"重新套用的那一次不受开关影响"。
9. 失败并写回快照之后第一个口的桌面窗口。由上板切片 `DSP-TOP-MODE:desk-back` 执行，步骤、判据与出处见下文“上板切片 `desk-back`”一节。前提：第一个口接着显示器（哪一台都可以），注入之前第一个口在开机时的固件时序上（切片先在开关为 0 时换一次桌面分辨率把它换上去，见下文 `prep`），开关 `DeskCluster` 是缺省值。第二个口接不接都可以：没接显示器时，第二个口的各项判 `SKIP`，不删项。
   - 失败那一段的日志依次有：`port 0 commit: <宽>x<高> clk <n> khz failed at step 4 (phy lane failed (DispTestCommitFail bit0)); writing the snapshot back`；`port 0 back: the pre-commit mode <宽>x<高> clk <n> khz is the firmware timing the snapshot write back restored`；`port 0 desktop window (commit-fail back): the record was on esmart2 after a snapshot write back; moved back to cluster2`；`port 0 back: the pre-commit window is written again`；`commit: the hardware did not take the requested mode (port 0: failed, back to the pre-commit mode; …)`。两个口都接显示器、扩展时随后还有 `commit: recovery armed for port mask 0x3` 与 `set timings: the commit failed (0xc01e0306), failed port mask 0x1: the unchanged path(s) of target mask 0x2 report 0xe`。
   - 约 1 s 后第一个口开始恢复（`port 0: target 0 still has no source … port 0 reads as unplugged for 5000 ms`），5 s 后接回，系统按显示配置数据库提交；开关是 1 时这一次用掉“重新套用”位、不失败，没有 `recovery held` 行。第二个口接着显示器时写 `port 1: target 1 has source <s> again … (the source is visible): no recovery`。
   - 开发板实测（两个口都接显示器、扩展，第一个口固件时序 3840×2160、桌面 1920×1080，开关 1）：失败之后 1252 ms 第一个口开始恢复，模拟拔掉 5 s，接上之后 0.2 s 系统按数据库提交、只重写窗口，第一个口的桌面窗口打开；从失败到重新出桌面约 7 s。
   - 结果（失败之后约 20 s，切片按下列各项判定）：
     - 第一个口：`gpudiag.ps1 disp` 的 `desk:` 行仍是 `port0 desktop CLUSTER2 (mst 0x1410)`，`->cluster2` 的 `tries` 比注入之前至少多 1、`ok` 的增量与它相等；失败之后有一行 `source <s> port 0 window 6: desktop window opened`（或翻页写成整张窗口表、`desktop window 6`）；没有 `stays on esmart2` 行。
     - 两个口：日志没有 `not written after` 行（不分端口），没有 `the desktop window is not a cluster window` 的 `W disp.flip` 行。
     - 第二个口：注入那一步的日志里第二个口每有一行 `port 1 window <n>: desktop window closed`，其后必有一行 `port 1 window <n>: desktop window opened`；没有 `closed` 行时判 `SKIP`，原文写“第二个口没有关过”。注入之前第二个口在桌面里（`display-mode.ps1 -Query` 有目标 1 的活动路径）时，失败之后约 20 s 仍有这条路径，即第二台显示器仍是桌面；注入之前就没有时判 `SKIP`。第二个口这几项判的是提交失败只给请求的模式没有生效的路径报 `0xD`、没有变化的路径报 `0xE`、不连带关掉没有失败的口的那一半修复（[design.md](design.md#提交失败) 时序提交的判定次序第 4 条），也就是“两个口各有一行 `desktop window opened`”在不绑定拓扑时的写法。
     - 原先由人看的“两张 Linkr 截图与第二台显示器都是桌面”改由程序判：第一个口按上面的 `desk:` 行与窗口 6 打开，第二个口按活动路径与关开配对，两个口都没有 2 秒没写成窗口描述的行。上板判据由程序判定，不需要人看屏。
   - 记录（不判）：从失败到两个口各自 `desktop window opened` 的时间（第二个口关过时切片写出从关到开的用时，第一个口的打开行带时间戳）；`display-mode.ps1` 的返回文字；失败之后的 `visibility:` 行（第一行与行数）；按路径报结果的 `set timings: the commit failed …` 一行；第二个口到点时的恢复判定行。
10. 第 6、8、9 条做完后，内核日志里 `E` 级别的行为 0（取回内核日志后按行首级别统计）。

### 上板切片 `desk-back`：提交失败之后桌面窗口退回 CLUSTER2

切片写在同目录 `board-checks.psd1`，上板判据写 `DSP-TOP-MODE:desk-back`。不需要人在场，约 2.5 分钟；屏幕上是桌面，`prep` 换桌面分辨率时第一个口可能黑约 1 s，注入的换模式让第一个口的显示器黑约 7 s 后回到桌面，不绘制测试画面。

- 故障注入：运行器在切片开始前写开关 `DispTestCommitFail` = 1，切片结束后写回切片开始前读到的值（那时没有这个值就删除）。`desk0` 读完 `desk:` 行把开关写 0（`DESKBACK-OFF`），`prep` 之后 `arm` 写回 1 并读回（不是 `0x1` 时 `INVALID`，`premise.armed`）。驱动每次提交都重读这个开关，不重启 GPU 设备。不取开关 5：bit2 让恢复之后系统按显示配置数据库重新提交的那一次也失败，数据库里第一个口存的不是固件时序时第一个口会挂起、切片结束时没有桌面。
- 让第一个口先在固件时序上（`prep`，开关为 0）：从 `-Query` 认出目标 0 的路径、桌面分辨率与目标时序，从下面同一张请求表里取第一个在模式表里、宽高既不同于目标时序也不同于桌面的，只换桌面分辨率（不带 `-Native`、不保存），3 s 后再 `-Query` 一次（`DESKBACK-PREP-AFTER`）。出处：驱动包 30.0.1207.724 上显示配置数据库让第一个口开机后停在 1920×1080，只换桌面分辨率那一步系统就把输出时序换成首选时序（`commit: source 1 1280x720 target 0 mode 3840x2160 scaling 3`），开关为 1 时这一步就失败、提交前不在固件时序上，`premise.back` 判 `INVALID`；驱动把第一个口的固件时序排在模式表第一条并标首选（`dispout_vidpn.c` 的 `RkgDispPortModeTable`、`RkgDispAddTargetModes`），所以开关为 0 时这一步把第一个口换到固件时序，已在上面时只重写窗口。
- 不绑定拓扑：哪台显示器接第一个口、第二个口接不接都可以。第一个口与 GDI 名从 `display-mode.ps1 -Query` 里目标 0 的路径认出；请求的模式从 1280×720@60、1920×1080@60、1024×768@60、800×600@60、640×480@60 里取第一个在这台显示器的模式表里、宽高又不同于当前目标时序的，按 `-Native` 换（不保存）。注入之后等约 20 s，再用 `-Query` 读一次全部活动路径（`DESKBACK-AFTER` 一行），并读 `desk:` 行。第二个口没接显示器时，第二个口的两项判 `SKIP`，不删项。
- 不满足前提时不判失败：

  | 情形 | 结果 | 写出的读数 |
  |---|---|---|
  | 本次开机固件没有点亮第一个口（整板上电时第一个口的显示器关着）：内核日志文件里最后一行驱动加载行之后的 `disp: port 0 takeover scan state:` 一行不是 `vp2 is scanning out`。快照是待机，失败之后的写回把第一个口放回待机，带出 E 行 `port 0 link: cmu_status has clock off bits`；两台显示器都开着时整板重启才恢复 | 本模块各片 `INVALID`（模块前提 `scan.lit`），一步不跑 | `PORT0-SCAN` 一行（读到的那一行与要怎么做） |
  | 注入之前 `gpudiag.ps1 disp` 的 `desk:` 行不是 `port0 desktop CLUSTER2 (mst 0x1410)`（`DeskCluster` bit0 为 0，或接管之后的换窗没成） | `INVALID`，`premise.tries0` | `desk:` 行 |
  | 没有目标 0 的活动路径（第一个口没接显示器） | `INVALID`，`premise.port0`，不注入 | 读到的全部路径（`DESKBACK-PATHS`） |
  | 显示器的模式表里没有上述任何一个、宽高又不同于当前时序的模式 | 整片 `SKIP`，不注入 | `DESKBACK-REQ none: …` |
  | `arm` 写开关之后读回不是 `0x1` | `INVALID`，`premise.armed` | `DESKBACK-ARM` 一行 |
  | 没有第 4 步失败的行（注入没有生效） | `INVALID`，`premise.fail` | — |
  | 提交前第一个口不在固件时序上（`prep` 没能把它换上去）：驱动按六步换回，第 6 步自己搬桌面，走不到这处修复 | `INVALID`，`premise.back` | `back.read` 一行写出读到的 `port 0 back:` 行；`prep`、`prep.after` 写出换之前与之后的目标时序 |
  | 注入那一步的内核日志里没有第二个口的 `desktop window closed` 行（第二个口没有关过，或没接显示器） | `p1open` 判 `SKIP`，原文写第二个口没有关过 | 第二个口到点时的恢复判定行（`disp.hpd: port 1:`），没有这一行时写 `no line matching` |
  | 注入之前没有目标 1 的活动路径（第二个口没接显示器，或不在桌面里） | `p1path` 判 `SKIP` | 读到的全部路径（`DESKBACK-PATHS`） |

- 判据（来源是注入那一步期间的内核日志、那一步注入前后两次读到的活动路径，以及前后两次 `gpudiag.ps1 disp`）：

  | 判据 | 期望 | 出处 |
  |---|---|---|
  | `failed` | `commit: the hardware did not take the requested mode (port 0: failed, back to the pre-commit mode; …` | 提交失败时的结论行，回到提交前的模式 |
  | `moved` | `port 0 desktop window (commit-fail back): the record was on esmart2 after a snapshot write back; moved back to cluster2` | 写回快照之后只记回生效模式的一支调搬回函数（见 [design.md](design.md#写回快照之后第一个口的桌面窗口)） |
  | `stays` | 没有 `stays on esmart2` 行 | 搬回没成时由换窗函数写出原因 |
  | `opened` | 失败之后有 `visibility: source <s> port 0 window 6: desktop window opened`，或翻页写成整张窗口表的 `port 0 window description of commit #<n>: … desktop window 6)` | 窗口 6 是 CLUSTER2 |
  | `notwritten` | 两个口都没有 `port <n> window description … not written after` 行 | 翻页 2 秒没写成窗口描述时写这一行（第一个口由 `RkgDispFlipPort0Watch`、第二个口由 `RkgDispFlipDeskWatch` 写），行尾写出原因：没有翻页送来，或送来的缓冲写不进桌面窗口（例如第一个口的桌面留在 ESMART2 时 AFBC 主表面不能扫描）。第一个口的守护不计“源不可见、又还没有翻页来过”的那一段（`RkgDispCalcPort0WaitPlan`）：失败的路径报 `0xD` 之后系统让源不可见，模拟拔插、重新提交之前不送翻页。与第一个口提交前走哪一支无关，不随 `premise.back` 判 |
  | `notcluster` | 没有 `the desktop window is not a cluster window` 的 `W disp.flip` 行 | 桌面留在 ESMART2 时翻页写出的原因 |
  | `desk` | 失败之后约 20 s 的 `desk:` 行是 `port0 desktop CLUSTER2 (mst 0x1410)` | 桌面记录 |
  | `tries`、`ok` | `->cluster2` 的 `tries` 比注入之前至少多 1，`ok` 的增量与它相等 | 搬回记一次换到 CLUSTER2 的尝试与成功（本机内核垫片测试 `test_kmd_dispback` 核对由 1 变 2）；恢复中的模拟拔插可能另换一次 |
  | `p1open` | 注入那一步的日志里，第二个口的每一行 `visibility: source <s> port 1 window <n>: desktop window closed` 之后都有一行第二个口的 `desktop window opened` | 时序提交失败时没有变化的路径报 `0xE`，系统不撤它的源，第二个口的桌面不中断（[design.md](design.md#提交失败) 时序提交的判定次序第 4 条）；关过也要重新打开。逐行配对：任何一次关之后没有开都判 `FAIL`。配对的时限取这一步的 `TimeoutSec`（240 s）：这一步的日志不会长过它，这个时限不截掉任何一对，只判“其后有”；从关到开的用时只记录 |
  | `p1path` | 注入之前有目标 1 的活动路径时，失败之后约 20 s 的 `DESKBACK-AFTER` 里仍有 `target=1` 的路径 | 路径报 `0xD` 时系统把它的源置为不活动、删掉它的路径，第二台显示器离开桌面（同上）；这一项是“第二台显示器是桌面”的程序判法 |
  | `klog` | 没有 `E` 行，没有页错误与超时恢复事件 | — |

- 只记录：`desk0` 写开关 0 的一行（`off`）、`prep` 的请求、结果行与换之后目标 0 的路径（`prep`、`prep.mode`、`prep.after`）、开关值变化的一行、请求的模式与 `display-mode.ps1` 的结果行、恢复与重新套用的行；按路径报结果的 `set timings: the commit failed … report 0xe` 一行（`kept`，经 `DxgkDdiSetTimingsFromVidPn` 提交时才有）、第二个口到点时的恢复判定行（`recover1`）、失败之后的 `visibility:` 行（`vis`，第一行与行数）。
- 判读逻辑在电脑上按开发板实测的日志原文与驱动的格式串拼成的证据回放过八种情形：
  - 两个口都接、第二个口关了又开：判定 12 项全部 `PASS`；
  - 两个口都接、第二个口没有关过：`p1open` 判 `SKIP`，其余 11 项 `PASS`；
  - 只接第一个口：`p1open`、`p1path` 判 `SKIP`，其余 10 项 `PASS`；
  - 第一个口已搬回 CLUSTER2、第二个口关了没开、2 秒没写成窗口描述、失败之后没有目标 1 的路径：`notwritten`、`p1open`、`p1path` 三项判 `FAIL`；
  - 第二个口关、开、再关而没开：`p1open` 判 `FAIL`；
  - 去掉搬回行、`desk:` 行留在 ESMART2：`moved`、`opened`、`notwritten`、`notcluster`、`desk`、`tries` 六项判 `FAIL`；
  - 第一个口没有路径：`INVALID`（`premise.port0`）；
  - 提交前不在固件时序上：`INVALID`（`premise.back`）。

### 上板切片 `commit-fail` 的四片

第 6、8 条写成四片，按声明顺序连续运行；四片都不带 `Attended`，自动批次收它们。每片换模式的次数不超过 3 次（P0 不闪烁）：准备片 3 次，注入片 1 次注入加片末 1 次恢复拓扑。

- `db-prep`（约 2.5 分钟）：第 6 条的准备。`display-topo.ps1 -Mode save` 把当前拓扑存到 `C:\rock5t\tmp\commit-fail-topo.json`；`display-mode.ps1 -Query` 读出第一个口的 GDI 名、桌面宽高与目标时序（固件时序），从它的模式表里取第一个宽高既不同于桌面也不同于目标时序的模式，先 `-Native -Save` 把它存进显示配置数据库，再 `-Native` 把第一个口换到固件时序，最后把桌面换回原来的宽高、同时用 `-Target` 把固件时序一起交上去（桌面与目标同尺寸时按 `-Scaling identity`，否则按 `aspect`）。第三步不能只换桌面分辨率：系统在只看桌面的请求里自己重挑目标时序，保留固件时序还是换成别的与显示器首选、数据库里存的那一条都有关，本批两包实测两种结果都出现过（30.26.1213.2244 里口留在 3840×2160、30.26.1214.1709 里口跟着掉到 1920×1080）。判据：
  - `topo`：`RESULT mode=save verify=ok`；
  - `save`：那次 `-Native -Save` 的 RESULT 是 `saved=yes`；
  - `firmware`、`desktop`：后两次换模式的 RESULT 是 `failed=no`；
  - `saved`：`-Query` 的 `saved mode` 行里保存的尺寸等于请求的尺寸、`current` 是换之前的桌面尺寸、`same=no`；
  - `after`：`target 0` 的路径读回 `sourceMode` 等于换之前的桌面、`targetMode` 等于固件时序。
  期望的尺寸、刷新率与目标时序全部由 `-Query`、`-ListModes` 的读数代入，不写死分辨率或显示器。模式表里没有可选尺寸时整片判 SKIP。
- `persistent-fail`（约 3.5 分钟）：第 6 条的注入。片首 `check` 读前提：第一个口有活动路径，数据库里存的尺寸不等于它的目标（固件）时序。不满足判 INVALID 并写出读到的 `saved mode` 与 `targetMode`（这时先跑 `db-prep`）。`arm` 写开关 `DispTestCommitFail` = 5 并读回 `0x5`；`inject` 按数据库里存的尺寸 `-Native` 换一次，等 20 s 读一次 `-Query`，再等 60 s。判据（来源是 `inject` 的内核日志）：
  - `failed`：`port 0 commit: <存的尺寸> … failed at step 4 (phy lane failed (DispTestCommitFail bit0)); writing the snapshot back` 至少 2 行（注入一次、接回之后系统按数据库提交一次）；
  - `back`：`port 0 back: the pre-commit mode <固件时序> … is the firmware timing the snapshot write back restored`；
  - `rearmed`：有 `commit: recovery armed for port mask …`；
  - `recover`：`port 0: target 0 still has no source` 恰好 1 行——恢复只开始一次；
  - `unplugged`：`hdmi0 status change: … -> connected 0 (child 0, hpd read as low by the commit-fail recovery)` 恰好 1 行；`over`：模拟拔掉结束那一行；
  - `putback`：`commit: port mask … is put back by the os after the commit-fail recovery: DispTestCommitFail 0x5 does not apply to this commit (0x5 used)` 恰好 1 行；
  - `held`：`failed the commit that put it back after the commit-fail recovery: no second recovery; recovery held` 恰好 1 行；
  - `klog`：没有 E 行。
  片末 `restore`（`Finally`）删开关并按 `db-prep` 存的文件恢复拓扑（数据库同时写回）；文件不存在时只删开关，`CFAIL-RESTORE none` 记 INFO。这一步是第 7 条的收尾。
- `prep-transient`（约 2.5 分钟）：第 8 条要求的重做准备，步骤与判据同 `db-prep`（`persistent-fail` 恢复拓扑时把数据库写回准备之前）。
- `transient-fail`（约 2.5 分钟）：第 8 条的注入。`check` 的前提与 `persistent-fail` 相同（由 `prep-transient` 留下）；`arm` 写开关 = 1 并读回 `0x1`；`inject` 按数据库里存的尺寸 `-Native` 换一次，等 20 s 读 `-Query`，再等 40 s。判据（来源是 `inject` 的内核日志）：
  - `failed`：第 4 步失败行恰好 1 行（只有注入那一次）；
  - `back`、`recover`（恰好 1 行）、`unplugged`（恰好 1 行）、`over`：同 `persistent-fail`；
  - `putback`：`… DispTestCommitFail 0x1 does not apply to this commit (0x0 used)` 恰好 1 行——接回之后那一次用掉“重新套用”位、不受开关影响；
  - `applied`：`port 0 commit: <存的尺寸> … applied`；`opened`：`visibility: source … port 0 window …: desktop window opened`；
  - `noheld`、`noholdfail`：没有 `failed the commit that put it back …` 与 `failed while its recovery is held` 行（挂起不出现）；
  - `klog`：没有 E 行。
  片末 `restore` 删开关并恢复拓扑，是第 8 条的收尾。
- 只记录：`CFAIL-PREP`（前提读数）、`CFAIL-READY`（保存的尺寸）、`CFAIL-ARM`（开关读回）、`CFAIL-INJECT`（请求与 RESULT）、`CFAIL-AFTER`、`CFAIL-AFTER-LATE`（两次 `-Query` 的全部行，末态拓扑只记录不判）、`CFAIL-OFF`、`CFAIL-RESTORE`；`heldfails`（挂起期间的失败行）。
- 前提不满足一律判 INVALID 并写出读到的 `saved mode`、`targetMode` 与路径，不判 FAIL：没有第一个口的活动路径、`saved mode` 读不到、数据库里存的就是目标时序（没有跑 `db-prep`）、`arm` 读回不是目标值。

切拓扑（新路径，`display-topo.ps1 -Mode extend`，再 `-Mode clone`、`-Mode extend`、`-Mode single -Target 1`，每次停 2 分钟）：

1. 每次都是 `VERIFY ok`，没有 `W disp.vidpn: commit` 行，没有 `CollectDbgInfo`、`ResetFromTimeout`。
2. 扩展切复制时，去掉源 1 的那次提交写成两行：`commit: source 1 is not in the new topology … handled as source off …` 与 `commit: source 1 flags poff 0 ptrans 0, 1 path(s), recorded 1 -> status 0x00000000`。两行之间没有 `disp.mode:` 行。
3. 随后 `port 1 clone on: source 0 feeds both targets` 与 `commit: source 0 #<n> … target mask 0x3`。
4. 复制切回扩展：`port 1 clone off (commit)`，接着第二个口按自己的模式点亮；`commit: source 1 #<n> … target mask 0x1`。
5. 扩展切只用第二台：去掉源 1 的提交同样是 `handled as source off: target mask 0x1 -> 0x0`，返回 `0x00000000`。

交换两个口的源（`display-topo.ps1` 存下两个口都在的布局，交换两个口的源后应用；工具做不到交换时，先接第一个口的显示器、约 4 s 后再接第二个口的显示器一次）：

1. 第一个口的提交没有 `no register written`，有 `port 0 commit: source changed 0 -> 1` 与紧随的 `the source changed (source 1 …): layer only`。
2. Linkr 截图是 1920×1080 的桌面，没有放大与横纹。

## 上板时遇到的问题

| 现象 | 原因 | 处理 |
|---|---|---|
| 扩展切复制时去掉源 1 的提交返回 `0xc01e0339`，复制随后仍成功 | 新拓扑里没有源 1，`pfnGetNumPathsFromSource` 返回 `STATUS_GRAPHICS_SOURCE_NOT_IN_TOPOLOGY`；旧代码只认“成功、0 条”，把这个状态原样返回给系统 | 按关源处理并返回成功，见 [design.md](design.md#DSP-TOP-MODE-CMT%20提交时的硬件动作与图层绑定) 与 [VidPn 与模式枚举的提交记账](../vidpn/design.md#DSP-TOP-VIDPN-CMT%20提交记账) |
| 运行中换模式后提交行记 `applied 0x0`，之后每次补绑都跳过，第二台黑底 | 换模式入口先把出参清零，第一次就成功时又把出参拷回它自己，记成全 0；Commit 再按出参写 `Port1Applied` | 入口按尝试的结果选生效模式（`RkgDispPort1TryLocked` 点亮了的那一条），在锁内写进 `Port1Applied` |
| 开机点亮与绑定正常，只有运行中换模式出错 | 开机点亮不经过换模式入口，因此开机的绑定一直正常 | 同上；检查换模式入口的 `Port1Applied` 写入 |
| 第一个口换模式失败、Commit 返回 `0xc01e0306` 之后 Linkr 全黑，目标 0 `active=False`；之后的换模式请求都返回失败，驱动收不到提交 | dxgkrnl 收到失败后撤掉源 0 的路径提交一次（`commit: 0 path(s)`），再提交同一个模式；再失败就让源 0 留在没有路径的状态，不换回提交前的 VidPn | 提交失败之后让失败的口模拟一次拔掉与接上，系统按保存的配置重新提交，见 [design.md](design.md#提交失败之后的恢复) |
| 失败持续（第一个口的快照时钟为 0）时第一个口每约 7 s 被模拟拔掉一次，Linkr 画面反复中断 | 恢复的依据是“系统重新套用配置的那一次会成功”，但那一版只在接回之后的第一次提交上放弃。系统一轮送 8 次提交（复制、扩展、只用目标 0、只用目标 1，各两轮），放弃只覆盖其中一次，其余每次失败都再排恢复，1 s 后目标 0 又不在拓扑里，于是每 7 s 一次 | 恢复接回之后的那一次也失败时这个口进入恢复挂起，挂起期间不再排恢复，直到一次成功的提交给它套上模式或它真的拔掉一次，见 [design.md](design.md#提交失败之后的恢复) |
| 用 `HdmiTestMask` 模拟拔插再让接回后的提交失败，日志没有恢复行 | 模拟拔掉时目标 0 还在拓扑里，系统送 `active 0` 把第一个口关断；接回之后的提交在口关断时只记录、不写寄存器（`recorded …, no register written: the display is off`），驱动看来是成功，`RkgDispCommitArmRecover` 不被调用；随后由上电路径（`RkgDispPowerProgram`）点亮，测试开关的 bit0 对这条路径不起作用 | 改为第一个口亮着时换模式注入，并先核对注入生效（"硬件设不上请求的模式"一组的第 6、8 条） |
| 两台显示器扩展，第一个口换模式失败之后第一个口没有画面直到重启；`gpudiag.ps1 disp` 是 `port0 desktop ESMART2 (mst 0x1c14)`，日志有 `window description … not written after 2002 ms … an afbc buffer and the desktop window is not a cluster window` | 快照是接管固件时取的，整组写回把桌面带回 ESMART2；提交前的模式就是固件时序时，回到提交前的模式只记回生效模式，不走换模式第 6 步，没有任何一步把桌面搬回 CLUSTER2；桌面主表面是 AFBC 缓冲，ESMART2 不能扫描 | 回到提交前的模式时与之后时序不变的提交里，桌面记录在 ESMART2 就搬回 CLUSTER2，见 [design.md](design.md#写回快照之后第一个口的桌面窗口) |
| 同一次失败之后两台显示器都没有桌面约 145 s，期间没有提交；日志在失败 1 s 后对两个口都写 `has source … again … no recovery` | 时序提交失败时驱动给全部路径报 `0xD`，系统把每条报 `0xD` 的路径的源设为不可见并删掉路径，不再调驱动；驱动的记录退回了提交前，目标仍记着源号，恢复按“有源号”判成系统已把目标放回拓扑 | 只给没有生效的路径报 `0xD`；恢复按“有源号并且源可见”判，见 [design.md](design.md#提交失败之后的恢复) |
| 驱动包 30.0.1207.724 跑 `desk-back`：`premise.back` 判 `INVALID`（读到 `port 0 back: changing back to the pre-commit mode 1920x1080 clk 148500 khz … along the same six steps`），`notwritten` 判 `FAIL`（`port 0 window description 1920x1080 pitch 7680 of commit #2 not written after 2001 ms; the last flip that skipped it: no flip arrived`） | 显示配置数据库让第一个口开机后在 1920×1080 而不是固件时序，只换桌面分辨率那一步系统就换到首选时序、在开关下失败，提交前不在固件时序上；失败的路径报 `0xD` 后源 1 从 5134.725 到 5142.094 一直不可见，系统不送翻页，第一笔翻页在模拟拔插、重新提交之后，旧的 2 秒守护照样计时 | 切片加 `prep`（开关为 0 时换一次桌面分辨率，把第一个口换到首选即固件时序）与 `arm`（写回 1）；第一个口的守护不计源不可见、又还没有翻页来过的那一段（`RkgDispCalcPort0WaitPlan`，主机单测 `port0 wait while the source is hidden`） |

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-TOP-MODE[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行列换模式的入口与第一个口的接管、恢复（`driver/dispout_mode.c`）、提交记账（`driver/dispout_vidpn.c`）与纯函数所在的 `driver/dispout_calc.c`。主机单测 `D21`、`DSP-TOP-MODE`～`DSP-TOP-MODE`、`D123` 各组都在 `test/run-disp.ps1` 里。

切片列 `db-prep`、`persistent-fail`、`prep-transient`、`transient-fail` 与 `desk-back`：都不带 `Attended`，读 `gpudiag.ps1 disp`、`display-topo.ps1 -Query`/`save`/`restore` 与内核日志判定，自动批次收它们。四片按声明顺序成对运行：`db-prep` 留给 `persistent-fail` 前提，`prep-transient` 留给 `transient-fail` 前提；单独运行前一片没跑时，后一片判 INVALID 并写出读到的 `saved mode` 与 `targetMode`。五片共用一条模块前提：本次开机固件点亮了第一个口（见上文 `desk-back` 一节的前提表第一行）；三片注入的提交失败都按快照写回第一个口，快照是待机时写回带出 E 行，不满足时五片都判 INVALID、不跑。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_mode.c`、`gpu-win:driver/dispout_vidpn.c`、`gpu-win:driver/dispout_calc.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `db-prep` | 切片 | `DSP-TOP-MODE:db-prep` | — |
| `persistent-fail` | 切片 | `DSP-TOP-MODE:persistent-fail` | — |
| `prep-transient` | 切片 | `DSP-TOP-MODE:prep-transient` | — |
| `transient-fail` | 切片 | `DSP-TOP-MODE:transient-fail` | — |
| `desk-back` | 切片 | `DSP-TOP-MODE:desk-back` | — |

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1515 | 新路径开机打一行前提核对，十一项全 `ok`，结尾 `ready`。与旧路径基线比只有 PMU1 `+0x290` 不同：现在是 `0xffff8001`，基线是 `0xFFFF8003`，差的是别的电源域的 bit1，`PD_VO1` 看的 bit18 仍为 1 |
| 2026-10-22 | 0.0.1022.1836 | 两路输出接线完成；首次激活的图层补绑走源 1 的可见性路径，换模式后等新扫描地址再绑。生成驱动包 `SELFTEST: PASS`，三个变体 `0 errors, 0 warnings` |
| 2026-10-23 | 0.0.1023.239 | 单路径 `源 → 目标 1` 用自己的 EDID 模式表与扫描地址；目标 0 换到源 1 时只写翻页的两笔地址寄存器；复制源可为 0 或 1。生成驱动包 `SELFTEST: PASS` |
| 2026-10-23 | 0.0.1023.940 | 不通过。开机点亮与绑定正常；运行中换到 2560x1440 与换回 1920x1080 都点亮了，但提交行记 `applied 0x0`，图层一直不绑，第二台黑底 |
| 2026-10-23 | 0.0.1023.1208 | 扩展、复制都切成功，各停 2 分钟没有超时恢复；扩展切复制时去掉源 1 的提交返回 `0xc01e0339` |
| 2026-10-23 | 0.0.1023.1246 | 新拓扑里没有的源按关源记、返回成功；生成驱动包 `SELFTEST: PASS`，各变体 `0 errors, 0 warnings` |
| 2026-11-02 | 0.0.1102.308 | 不通过。只接第一个口、开关 1、1920×1080@60 换 1280×720@60：`DISP_CHANGE_FAILED`；驱动先后收到失败、0 条路径、同一模式再失败三次提交，之后目标 0 `active=False`、Linkr 全黑，开关设 0 或删掉后的换模式请求都到不了驱动；`SetDisplayConfig` 带 `SAVE_TO_DATABASE` 套用扩展拓扑之后恢复 |
| 2026-11-02 | 0.0.1102.418 | 加提交失败之后的恢复：主机单测 `DSP-TOP-MODE commit fail recovery 26 passed, 0 failed`，生成驱动包 `SELFTEST: PASS`，两个变体 `0 errors, 0 warnings`；板上判据未验证 |
| 2026-11-02 | 0.0.1102.435 | 只接第一个口，判据 1、2、4 通过：失败后约 7 s 系统把目标 0 放回拓扑，`active=True`、1920×1080，Linkr 为桌面；开关仍为 1 时再请求，驱动收到提交，同样恢复。判据 3：1280×720 换 1600×1200@30 失败后回到数据库里的 1920×1080。系统日志没有 4101。两个口的判据未测 |
| 2026-12-01 | 30.0.1130.2029 | 两个口都接显示器（第一个口 Pixio，时序 3840×2160、桌面 1920×1080；第二个口 Linkr），第 6、7 条没有验证。开关设 5 后模拟第一个口拔出 25 s 再插回：模式在显示器上电的路径上设置，不经提交路径，开关的 bit0 不起作用，恢复行 0 行。开关设 5 后 `display-mode.ps1 -Native` 把第一个口换成 1280×720@60：`ChangeDisplaySettingsEx` 成功（桌面 1280×720 缩放到 3840×2160），`SetDisplayConfig(APPLY)` 回 `ERROR_GEN_FAILURE (31)`，驱动只收到一次失败的提交，没有 0 条路径的提交；1020 ms 后写 `target 0 has source 1 again … no recovery`，恢复行 0 行。未通过：这一次失败之后系统把两个源设为不可见，145 s 内没有再提交，两个口的桌面窗口关着，Linkr 截图全黑；删开关后 `display-topo.ps1 -Mode extend` 的提交只把第二个口的窗口打开。第一个口的桌面窗口在快照写回时由 CLUSTER2 退回 ESMART2（`gpudiag disp` 的 `port0 desktop ESMART2`），AFBC 主表面不能在它上面扫描，日志写 `port 0 window description … not written after 2002 ms; the last flip that skipped it: an afbc buffer and the desktop window is not a cluster window`，显示器黑屏到重启开发板为止。同一次上板另测：系统有意不给第一个口路径时不触发恢复，通过 |
| 2026-12-02 | 30.0.1201.2336 | 两个口都接显示器（第一个口 Pixio，固件时序 3840×2160、桌面 1920×1080；数据库是开机时的配置），开关 1，`display-mode.ps1 -Native` 把第一个口换 1280×720：换桌面一步 `layer only`；换时序一步在第 4 步失败，回到固件时序并把桌面搬回 CLUSTER2，目标 1 的路径报 `0xe`、目标 0 报 `0xd`，`SetDisplayConfig(APPLY)` 回 `ERROR_SUCCESS (0)`，系统只把源 1 设为不可见；1252 ms 后第二个口 `no recovery`、第一个口按源不可见开始恢复；模拟拔掉的 5 s 里系统没有提交；接上之后 0.2 s 系统按数据库提交 `source 1 1920x1080 target 0 mode 3840x2160`，写 `put back … DispTestCommitFail 0x1 does not apply to this commit (0x0 used)`，只重写窗口，第一个口的桌面窗口打开，内核日志没有 `E` 行。转瞬失败的恢复链走通；接回之后那一次不换时序，开关作用不到它，第 8 条仍要按现在的准备再运行一次；第 6 条没有运行 |
| 2026-12-03 | 30.0.1203.1745 | 两个口都接显示器（第一个口 Pixio，固件时序 3840×2160、桌面 1920×1080；第二个口 Linkr；扩展），第 6～8 条按现行造法运行：数据库里第一个口存成 1280×720，开关设 5（持续）或 1（一次）后把第一个口按 `-Native` 换 1280×720。两次提交后读回都是 `path source 1 -> target 0 is no longer active`，日志有 `commit: recovery armed`；持续失败一段 31 项、一次失败一段 26 项全部满足，收尾删开关、按存档恢复后两个目标 `active=True`，Linkr 截图为桌面，满足 |
