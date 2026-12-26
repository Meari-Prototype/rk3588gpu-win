# 第一个口的模式切换：接口、开关与日志

本文件列第一个口的入口、注册表开关、日志行与计数。

## 入口

| 函数 | 做什么 | IRQL | 返回 |
|---|---|---|---|
| `RkgDispSnapshotPort0` | 先读一次换模式的开关，再按项表读一次第一个口，存进 `RKG_DISP.Post.Port0Snap`；判一次第一个口的时钟（三个候选与 PHY0 的 12 项核对，再判 PHY0 在不在出像素时钟），定下固件实际在出的时钟与写回重走 PHY0 用的时钟 | PASSIVE | 无 |
| `RkgDispRestorePort0` | 先取消 10 秒重写回并等线程退出；然后调写回本体。只有停止设备调它 | PASSIVE，调用方不得持 `Disp->Lock` | TRUE = 该写的都写了；FALSE = 有块映射不到、有写失败、PHY0 没重走成，或重写回线程没等到退出（一笔不写） |
| `RkgDispModeRestoreBody` | 换模式写过 PHY0 时最先按写回用的时钟重走 PHY0；再按项表倒序把其余四块写回，提交前把扫描地址写成 `FwScanPa`，发一笔 `CFG_DONE`，之后 `Port0Win` 记成快照的窗口 | PASSIVE，调用方持 `Disp->Lock`（或两条线程已停的停止路径） | TRUE = 写了；FALSE = 不完整 |
| `RkgDispPort0SetMode` | Commit 路径的第一个口换模式：校验之后、拿锁之前先收掉上一次失败排上的重写回线程，再持 `Disp->Lock` 经内部纯尝试函数 `RkgDispPort0TryModeLocked` 执行第 0～6 步（第 0 步核对写回用的时钟、新窗口几何与固件一次性准备）；第 1 步起失败按快照写回并排 10 秒重写回。窗口几何由 `RKG_DISP_WIN_GEOM` 给（源宽高、行距、目标矩形与缩放计划） | PASSIVE；调用方不得持 `Disp->Lock`（显示器上电不经本入口，直接调 `RkgDispPort0TryModeLocked`，全路径无持锁例外） | TRUE = 六步都做了；FALSE = 校验没过、重写回线程没等到、写回用的时钟为 0 或某一步失败；`*Why` 给静态原因串。`*Result`（可空）：`RKG_DISP_MODESET_OK`、`_REFUSED`（第 1 步之前，一笔没写）、`_LOST`（第 1 步起失败，已按快照写回）；`TestFail` 非 0 时第 4 步按失败处理 |
| `RkgDispPort0LayerOnly` | 生效时序不变而窗口几何变了时只把新几何记成待写描述（`RkgDispPort0DeskWant`），一个寄存器都不写；翻页送来属于这次提交、宽高等于新几何的缓冲时，整张窗口表与地址写进同一笔 `CFG_DONE`。不改时序、不改动 PHY0、不写 AVI、不写背景色 | PASSIVE；进入后持 `Disp->Lock` | TRUE = 描述已记下；FALSE = 新几何写不进窗口寄存器（与换模式第 0 步同一个判据），`*Why` 给原因 |
| `RkgDispHdptxPhyRelock` | 按给定像素时钟把本口 PHY 的锁相环与 lane 连着重走一遍 | PASSIVE，调用方持 `Disp->Lock` 或在两条线程已停的停止路径上 | TRUE = 锁相环已锁定、lane 已就绪；FALSE = 某一步失败，三个复位已重新置位，写一行 `E` |
| `RkgDispPort0RetryArm` | 排一次 10 秒后看垂直同步的重写回，只排一次 | PASSIVE | 无 |
| `RkgDispPort0RetryStop` | 置取消事件，等重写回线程退出，最多 5 秒；等到了才放引用 | PASSIVE，调用方不得持 `Disp->Lock` | TRUE = 没有线程或已退出；FALSE = 没等到（写一行 `E`，引用留着） |
| `RkgDispDeskClose` | 关一个口的当前桌面窗口：只清使能位（Cluster 两处），与本口 `CFG_DONE` 经中断同步一起发出；`Wait` 时轮询提交位自清 | PASSIVE（`Wait` 为 FALSE 时不高于 DISPATCH） | TRUE = 已关；FALSE = 窗口记录没有使能位或提交没自清，`*Why` 是原因 |
| `RkgDispPort0DeskWant` | 记第一个口桌面窗口的待写描述：新几何（提交号取当前提交）或按已写定的窗口 1:1 | PASSIVE，调用方持 `Disp->Lock` | 无 |

- 快照与写回都不自己拿锁，调用者负责与换模式的写入、热插拔线程互斥：停止设备先停两条线程，换模式失败与 10 秒重写回持 `Disp->Lock` 调写回的本体。
- 写回的 `Where` 是日志里的来源标记：停止设备 `stop`、换模式失败 `commit-fail`、10 秒重写回 `retry`；没传时日志写 `unknown`。PHY0 重走的几行 `disp.phy:` 带同一个标记。换模式拿锁之前收线程用 `commit`，显示器电源关停与上电收线程用 `power off` / `power on`。
- 没有有效快照时 `RkgDispRestorePort0` 一个寄存器都不写，返回 TRUE；但进门那次取消重写回仍然执行。
- `RkgDispPort0SetMode` 的调用方是 `CommitVidPn`（经 `RkgDispCommitPort0Mode`）。开关、目标掩码、复制模式与 `HasMode` 都在它里面判，因此直接在别处调它只有开关与校验两条判据。
- `RkgDispCommitPort0Mode` 在没有生效模式、要设的就是固件时序且 `Port0LeftOff` 为 0 时不调 `RkgDispPort0SetMode`，只记录生效模式；`Port0LeftOff` 非 0（端口 0 停在关输出态）时必走换模式重新点亮。
- 第 1 步起失败之后，`RkgDispCommitPort0Back`（`driver/dispout_vidpn.c`）按纯函数 `RkgDispCalcPort0Back` 带回提交前的模式：返回 `RKG_DISP_P0BACK_RECORD`（只记回生效模式）、`_SETMODE`（再调一次 `RkgDispPort0SetMode` 换回，`TestFail` 传 0）、`_DONE`（提交前没有生效模式，写回之后就是提交前的样子）或 `_NONE`（提交前没有生效模式而硬件已在本次的模式上，换不回）。取值定义在 `driver/dispout_regs.h`。
- 显示器唤醒不经 `RkgDispPort0SetMode`，直接由 `RkgDispPowerProgram` 在 `Disp->Lock` 内调用内部函数 `RkgDispPort0TryModeLocked`（不写回快照、不排 10 秒重写回）。

## 端口 0 的读取入口

第一个口的 EDID 与描述符用两条入口，端口号就是子设备 UID。开关为 0 时两条都在入口拒绝，与接管时相同。

| 入口 | 做什么 | IRQL | 开关为 0 时的返回 |
|---|---|---|---|
| `RkgDispDdcReadEdid` | 经本口 hdmi 控制器的 I2CM 读 E-EDID | PASSIVE | `STATUS_NOT_SUPPORTED` |
| `RkgDispQueryDeviceDescriptor` | 按 UID 返回本口缓存的分段描述符。UID 0 缓存空着、没有读过时先读一次 EDID | PASSIVE | `STATUS_MONITOR_NO_DESCRIPTOR` |

- 两条都只认已经上报的 UID：`PortMask` 不含该端口时返回 `STATUS_INVALID_PARAMETER`。
- 描述符按偏移分段返回 128 字节一段，偏移越过缓存长度返回 `STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA`。
- 开关非 0、UID 0 的缓存为空且 `Port0EdidTried` = 0 时，描述符查询经 `RkgDispPort0EdidReadOnce` 补读一次：在锁里置 `Port0EdidTried`，在锁外经 `RkgDispPort0EdidRead` 读（口在出图时直接读，口关着时对 PHY0 临时锁相读，热插拔为低时不读），写一行 `descriptor: uid 0 (hdmi0) edid read once (<计划>): …`。读成功与否都只读一次。目标 0 的模式表重建调同一个函数，补读的规则只在这一处。
- 读完缓存仍为空（读失败）时返回 `STATUS_MONITOR_NO_DESCRIPTOR`：读失败不动缓存，旧的"没有"结论不会变成好数据。
- 端口 0 的 DDC 读取另过时钟守卫与访问白名单两道检查，拒绝原因与日志见下两节与 [design.md › DSP-HDMI-P0SW-ACC](design.md#DSP-HDMI-P0SW-ACC%20hdmi0%20的访问守卫与%20SCDC)。
- 开关非 0 时，端口 0 的 EDID 还有一个运行时调用方：目标 0 的模式表重建时缓存仍空、`Port0EdidTried` 也是 0 就经 `RkgDispPort0EdidReadOnce` 补读一次（写一行 `target 0 mode list: uid 0 (hdmi0) edid read once (<计划>): …`），见 [EDID 读取与解析 › RkgDispPort0EdidReadOnce](../../monitors/edid/reference.md#RkgDispPort0EdidReadOnce)。

## 注册表开关

| 名称 | 位置 | 类型 | 缺省值 | 生效时机 | 作用 |
|---|---|---|---|---|---|
| `FirstPortModeset` | 服务键 `Parameters` 下 | `REG_DWORD` | 1 | 启动设备时读一次（在 `RkgDispSnapshotPort0` 的最前面） | 非 0 时第一个口由本驱动接管：停止设备按快照写回、读它的 EDID、返回它的描述符、按目标 0 的模式表换时序；为 0 时寄存器留给固件 |
| `DispTestCommitFail` | 服务键 `Parameters` 下 | `REG_DWORD` | 0 | `CommitVidPn` 每次提交与第一个口每次上电经 `RkgDispReadTestCommitFail` 共用读一次 | 只用于测试：bit0（`0x1`）与 bit1（`0x2`）分别令第一个口与第二个口 Commit 请求的模式按失败处理，bit2（`0x4`）与 bit3（`0x8`）在恢复重提交时保持失败；bit4（`0x10`）令第一个口上电时请求的模式在第 4 步 PHY0 lane 按失败处理（1080p60 回落不受影响），bit5（`0x20`）令第一个口上电每一次尝试都按失败处理；bit6 及以上不起作用。详表见[模式设置 › 注册表开关](../../topology/mode-set/reference.md#注册表开关) |
| `Port0ScdcWatch` | 服务键 `Parameters` 下 | `REG_DWORD` | 1 | 显示上下文建立时（`RkgDispCreate`）读一次，改后要重启 GPU 设备 | 第一个口的 SCDC 守护开关：非 0 时热插拔线程那一拍复用第二个口那份守护，只在第一个口的扰码状态为"开"时经 I2CM 读写显示器的 SCDC，不写控制器其它偏移、不写源端 `SCRAMB_CONFIG0`；为 0 时整条第一个口守护关掉 |

- 名字与缺省值在 `driver/dispout.h`；读到的值缓存在 `RKG_DISP.FirstPortModeset`，另有 `FirstPortModesetRead` 记"读过了"。读不到（没有这个值、类型不对、服务键打不开）按缺省记，值存在而读不出时另写一行 `disp: Parameters\FirstPortModeset read failed (0x…; want a REG_DWORD): using the default 1`；`GpuDisplay` = 0 时根本不读注册表。改这个值要重启 GPU 设备才生效。
- 开关为 0 时，读 EDID 与两个写入入口各写一行 `W`，写出对象与取值。
- 开关非 0 时，换模式在第 1 步之前先只读核对第一个口的一次性准备（GRF、TX_ON）；对不上就整次换模式返回失败，一笔不写、不写回。
- `Port0ScdcWatch` 的放行只决定守护那一拍去不去看第一个口；那一拍读不读、重不重写仍由 `RkgDispCalcScdcWatchStep` 按扰码状态判。

## 日志行

前缀 `disp.mode:`。值与项按块顺序排：PHY0 12 项、接口位 2 项（先 `DSP_IF_CTRL` 后 `DSP_IF_EN`）、VP2 16 项、HDMI0 11 项；ESMART2 9 项另起一行，窗口块里光标的 6 项接在同一行末尾（`esmart3 6:`），CLUSTER2、CLUSTER3 与混合器 4/5 的 28 项再起一行；计数行把窗口块分成 `esmart2`、`esmart3`、`cluster2`、`cluster3`、`mixers` 五组分开计。

开关 `ColorTransform` 为 1（缺省）时项表多一项 VP2 槽 16 的 3D 表控制寄存器：计数行的 `vp2` 数为 17、读到的项数为 87，值行仍按 16 个 VP2 值打印（`dispout_mode.c` 的格式串不在本模块范围），分母随开关取值：开关为 0 时 86、为 1 时 87。开关为 0 时这一行与没有这一项时逐字相同。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.mode: port 0 snapshot: cmu_status 0x…, phy 12: … if 2: … vp2 16: … hdmi 11: …` | I | 快照读完，这一行只有值。`cmu_status` 是 hdmi0 时钟守卫读到的值 |
| `disp.mode: port 0 snapshot: esmart2 9: …, window WxH pitch P (0 = not known), esmart3 6: … (alpha 0x6b0..0x6bc, region0_ctrl, ctrl0)` | I | ESMART2 窗口几何的 9 个值（已按掩码取）、按 `ACT_INFO` 与 `VIR` 计算出的当前窗口，以及光标图层的 6 项。扫描地址不在这一行 |
| `disp.mode: port 0 snapshot: cluster2 10: …, cluster3 10: …, mixer4 4: …, mixer5 4: …` | I | CLUSTER2 与 CLUSTER3 的窗口项与混合器 4/5 的四个 Alpha。写回按这一行的倒序执行：先关两个 Cluster，再写 ESMART2 的项 |
| `disp.mode: port 0 snapshot: only N of 28 cluster/mixer item(s) read (see the skipped lines above): DeskCluster bit0 will not take effect, the desktop stays on esmart2 (…)` | W | Cluster 与混合器的 28 项有没取到的：`DeskCluster` bit0 不生效，第一个口的桌面留在 ESMART2。一次开机最多一行 |
| `disp.mode: port 0 snapshot clock check ok: C khz (refresh R hz, 0 = 60 assumed), ropll rate B khz matches all 12 phy0 items (candidate vp2 timing\|1000/1001\|phy0 readback)` | I | `EXACT`：某个候选时钟与 PHY0 的 12 项逐项相同。括注是哪一支：按 VP2 时序与刷新率算的、它的 1000/1001 一档、或按 PHY0 寄存器反算的 |
| `disp.mode: port 0 snapshot clock from the phy0 readback: R khz (vp2 timing K khz, 1000/1001 A khz), N of 12 phy0 item(s) differ from the driver's ropll parameters (off:want/got): …; write backs relock phy0 at R khz with the driver's parameters` | W | `RATE`：PHY0 在出、但参数与驱动的表或算式不同。两个时钟量都是 `R`，重走按驱动自己的参数锁到同一频率。`N` 与列表是对不上的项；计划缓冲分配不到时这一行写出分配失败与重走用的时钟，不列差异 |
| `disp.mode: port 0 snapshot: phy0 is not driving a pixel clock (REASON; phy0 readback R khz, vp2 timing K khz, dclk_vop2 mux M): no firmware mode, mode switches program phy0 from scratch, write backs relock phy0 at K khz` | W | `DARK`（`REASON` 是第一条不成立的原因：`grf not read`、`pll_en 0`、`lcpll (frl) mode`、`pcg clk_en 0`、`rate 0`）或 `FOREIGN`（PHY0 在出、参数算不出）。快照时钟 0，重走用 VP2 时序的时钟 |
| `disp.mode: port 0 snapshot clock check FAILED: VERDICT: vp2 timing K khz (refresh R hz, 0 = 60 assumed), phy0 readback R khz (REASON), dclk_vop2 mux M; snapshot clock set to 0 (no phy0 relock, no mode switch)` | E | `NOCLOCK` 或 `UNREAD`：两个时钟量都是 0，换模式第 0 步拒绝。`VERDICT` 写 `NOCLOCK` / `UNREAD`；`REASON` 在 `NOCLOCK` 时是判定的原因：PHY0 没在出时写第一条不成立的原因，PHY0 在出但两个候选时钟都得不出锁相环参数时写 `phy0 is driving a pixel clock`；`UNREAD` 时写 `the 12 phy0 items were not all read` |
| `disp.mode: port 0 snapshot: N of 86 item(s) read (vp2 …, phy …, hdmi …, esmart2 …, esmart3 …, cluster2 …, cluster3 …, mixers …, M skipped), pixel clock S khz (WHY), relock L khz, dclk_vop2 mux MUX` | I | 快照的计数行：读到的项数（开关 `ColorTransform` 为 1（缺省）时分母 87，写 0 时 86）、各块的有效项数、跳过数、固件实际在出的像素时钟 `S`、写回用的时钟 `L` 与 `CLKSEL_CON112` 的 `[12:11]`（`MUX`：0 = `dclk_vop2_src`、1 = PHY0 的像素时钟、2 = PHY1 的，映射失败写 -1）。`S` 为 0 时括注写原因；`NOCLOCK` / `UNREAD` 时行尾再加 `: no phy0 relock on write back, mode switches refused` |
| `disp.mode: port 0 snapshot skipped: vop2 window is not mapped; no register read` | W | VOP2 主窗没映射，整次快照跳过，快照无效 |
| `disp.mode: port 0 snapshot: phy0 window map failed at 0x… (len 0x…); phy block not read` | W | PHY0 映射失败，那 12 项按没取到计 |
| `disp.mode: port 0 snapshot: hdmi0 block skipped: cmu_status 0x… has clock off bits 0x… (0 = on); no offset above 0xb0 is read` | W | hdmi0 三路时钟有 off 位，11 项一个都不读 |
| `disp.mode: port 0 snapshot: hdmi0 window map failed at 0x… (len 0x…); hdmi0 block not read` | W | HDMI0 映射失败，11 项没读 |
| `disp.mode: port 0 restore (WHERE): phy0 untouched since the snapshot, not re-initialized` | I | 自快照以来换模式没写过 PHY0，这次写回不访问 PHY0。写回的第一行 |
| `disp.mode: port 0 restore (WHERE): phy0 relock clock L khz from SRC` | I | 写回要重走 PHY0：`L` 是重走用的时钟，`SRC` 是它来自哪一支（`exact`、`phy0 readback`、`vp2 timing (phy0 was not driving a pixel clock)`） |
| `disp.mode: port 0 restore (WHERE): phy0 relock L khz RESULT, if 2: … vp2 16: … hdmi 11: …` | I | 写回完成。`L` 是重走用的时钟，`RESULT` 是 `ok`、`FAILED`、`skipped (untouched since the snapshot)`、`skipped (no relock clock)`；其后是快照的值 |
| `disp.mode: port 0 restore (WHERE): esmart2 9: …, esmart3 6: …, scan address A -> firmware framebuffer F: R` | I | 写回的 ESMART2 9 个值与光标的 6 个值，末尾是扫描地址那一笔：`R` 是 `written, same cfg_done as the window`、`already the firmware framebuffer, not written`、`port 0 was not taken over, not written`、`write fell outside the vop2 window` 之一，没有执行到提交点时是 `not reached` |
| `disp.mode: port 0 restore (WHERE): cluster2 10: …, cluster3 10: …, mixer4 4: …, mixer5 4: …` | I | 写回的 28 个值。这一行的倒序就是写回顺序 |
| `disp.mode: port 0 restore (WHERE): the desktop record moves back to esmart2 (was cluster2); the snapshot items turned esmart2 on and both clusters off with the firmware scan address in one cfg_done` | I | 写回之前桌面在 CLUSTER2 上：快照的项把 ESMART2 开回、两个 Cluster 关掉后，桌面记录迁移回 ESMART2 |
| `disp.mode: port 0 restore (WHERE): W written, S already equal, K skipped, C commit(s), P phy0 item(s) not written one by one (phy0 re-initialized\|not re-initialized), N no-clock refusal(s)` | I | 写回的计数行。括注说 PHY0 这次重走成没成 |
| `disp.mode: port 0 restore (WHERE): T of W written item(s) differ from the snapshot: GROUP 0xOFF^BITS, …[, +K more]; by group grf N, if N, vp2 N, hdmi0 N, layer N, esmart2 N, esmart3 N, cluster2 N, cluster3 N, mixer4 N, mixer5 N` | I | 写回的差异行，紧跟计数行：写回时现值与快照值不同的项。每项写组名、块内偏移与不同的位（写入前的现值异或写入值，只含掩码内的位，8 位十六进制）；没有不同的项时写 `none`。列项按组排（即 `by group` 的次序），同组按写回顺序；列不下的项写成 `+K more`，`by group` 的各组项数总是写全。组见下表 |
| `disp.mode: port 0 restore (WHERE) done: cfg_done self cleared after N poll(s) M ms, cmu_status 0x…, phy0 relock R` | I | 提交位已自清（端口当时在出图） |
| `disp.mode: port 0 restore (WHERE) incomplete: cfg_done NOT self cleared (port may be in standby) after …, phy0 relock R` | W | 写回不完整（含 PHY0 没重走成），或提交位没自清（待机时不自清，不算失败） |
| `disp.mode: port 0 restore (WHERE): phy0 not re-initialized: relock clock 0 khz (VERDICT, REASON); phy0 left as it is (this reason is logged once, later ones are counted)` | E | 要重走但重走用的时钟为 0，PHY0 不重走。时钟为 0 时换模式到不了第 1 步，正常不会出现 |
| `disp.mode: port 0 item skipped (WHERE): block B slot S off 0x… mask 0x… val 0x…, R (block window 0x…)` | W | 一个项被跳过或写失败。同一原因只写一次。原因 `the cluster power domain of this window is off …` 表示 Cluster2 或 Cluster3 的项所在的电源域关着（停设备开电超时之后），这一项不读不写，计入 skipped，不算失败 |
| `disp.phy: port 0 relock (WHERE): re-running the phy init at K khz (pll, then lanes)` | I | 写回的第一步，开始重走 PHY0 |
| `disp.phy: port 0 relock (WHERE) done: pll locked and lanes ready at K khz` | I | 锁相环已锁定、lane 已就绪 |
| `disp.phy: port 0 relock (WHERE) FAILED at STEP: grf status 0x…, expected bits 0x… set (got 0x…); phy resets re-asserted` | E | 等锁定或等 lane 就绪超时 |
| `disp.mode: port 0 restore (WHERE): hdmi0 block skipped: cmu_status 0x… has clock off bits 0x… (0 = on); no offset above 0xb0 is written` | W | hdmi0 时钟关着，11 项不写 |
| `disp.mode: port 0 restore (WHERE): hdmi0 window map failed at 0x… (len 0x…); hdmi0 block not written` | W | HDMI0 映射失败，11 项不写，结果记为不完整 |
| `disp.mode: port 0 restore (WHERE): the display on port 0 changed (REASON): snapshot edid L1 byte(s) 0x…, current edid L2 byte(s) 0x… (…); write-back clock K1 khz, current pixel clock K2 khz; disposition: …` | W | 写回前判出第一个口的显示器换过；行里写出两份 EDID 的长度、指纹、写回用的时钟与当前的像素时钟、选的处置 |
| `disp.mode: port 0 restore (WHERE): the snapshot timing is not written back (REASON); the current mode is kept, the scan address … -> firmware framebuffer …` | I | 当前这台收不下快照的时序，只交还扫描地址。桌面记录是 CLUSTER2 时结果是 `not written: the desktop record is cluster2, esmart2 is closed and not the desktop window; …`：ESMART2 的扫描地址不写，只发 `CFG_DONE` |
| `disp.mode: port 0 restore (WHERE) skipped: vop2 window is not mapped; no register write` | W | 写回一笔都没写，返回 FALSE |

- 一行放不下就把值一行、计数一行分开：快照的值行 453 字节，合上计数是 514 字节，超过 `GpuLog` 一行的实参预算 494 字节，末尾的计数会被截掉。
- 写回的值行不再列 PHY0 的 12 个值，最长约 390 字节。
- 写回的差异行正文最多 447 字符，加上行首最长约 490 字节（`WHERE` 是 `commit-fail` 时），在预算之内：正文按长度少列项、不少计组数，驱动至多记 16 项（组号小的优先）。
- 写回时 PHY0 不映射：PHY0 的窗口由 `RkgDispHdptxPhyRelock` 自己映射，映射失败在 `disp.phy:` 的 `FAILED at … map` 行里。
- 跳过行的 `R` 有四类原因：块号或槽号超出存值的数组、快照时没取到这一项、读现值时偏移超出本块窗口、写寄存器时偏移超出本块窗口。
- 整块跳过（PHY0 或 HDMI0 的窗口没映射、hdmi0 时钟关着）只有那行整块日志，不逐项写。

差异行的组。组名与快照值行的分组同名，VP 与 HDMI 的组名是第一个口用的 VP2 与 HDMI0：

| 组 | 项表里的项 |
|---|---|
| `grf` | VO1_GRF 的两项（同步极性、颜色格式与位深） |
| `if` | 接口位两项（`DSP_IF_CTRL`、`DSP_IF_EN` 里 hdmi0 的字段） |
| `vp2` | VP2 块的时序、背景、后处理与 `LINE_FLAG`（槽 0～12），开关 `ColorTransform` 为 1 时加 3D 表控制寄存器 |
| `hdmi0` | HDMI0 控制器的 11 项 |
| `layer` | VP2 块的层序三项：`OVL_LAYER_SEL`、`OVL_PORT_SEL` 本口的字段与 `BG_MIX_CTRL` 的 `bg_dly` |
| `esmart2`、`esmart3` | ESMART2 的 9 项；光标图层的 6 项（混合器 6 的四个 Alpha、ESMART3 的 `REGION0_CTRL` 与 `CTRL0`） |
| `cluster2`、`cluster3` | 两个 Cluster 各 10 项 |
| `mixer4`、`mixer5` | 混合器 4、5 各四个 Alpha |

### 开关、模式表与换模式

换模式那几条的前缀也是 `disp.mode:`，只有模式表的几行是 `disp.vidpn:`（由 VidPn 模块的重建函数写），描述符查询读 EDID 的一行是 `disp.child:`。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.mode: FirstPortModeset N (registry\|default): port 0 …` | I | 开关的取值与来源，启动时一行。后半句写"允许换模式"或"寄存器留给固件" |
| `disp.child: WHERE: uid 0 (hdmi0) edid read once (PLAN): status 0x…, L byte(s) cached[ (WHY)]` | I/W | 读了一次第一个口的 EDID。`WHERE` 是 `descriptor`（描述符查询）或 `target 0 mode list`（模式表重建）；`PLAN` 是 `direct`、`phy lock`、`refused`、`no sink`；`L` 是缓存里的字节数；`WHY` 是失败时的原因。读成功为 `I`。`no sink`（第一个口空着，热插拔为低）为 `I`：`status 0xc000009d`、`0 byte(s) cached (no sink on port 0 (hpd is low))`。读失败或被拒为 `W`，`L` 为 0。后两种情形描述符返回"没有"、目标 0 退回接管模式 |
| `disp.vidpn: target 0 edid read: status 0x…, L byte(s): …` | I/W | 重建目标 0 的模式表时缓存仍空、描述符没有读过，由这里补读了一次 |
| `disp.vidpn: target 0 mode list: N mode(s) from edid (M pll-usable), first WxH clk K khz (F), link max L khz (WHY)` | I / D | 模式表每次重建都写一行，内容与上一次相同时降为 `D`，变了才写 `I`。`F` 是 `the firmware mode, the first commit keeps it` 或 `not the firmware mode` |
| `disp.vidpn: target 0 mode I: WxH reported as total HTxVT, R hz, hsync S hz, pixel P hz (vic V)` | I | 紧跟上一行，每条模式一行：报告给系统的总尺寸、刷新率、行频与像素时钟 |
| `disp.mode: port 0 keeps the firmware timing: WxH clk K khz total HTxVT is what the firmware set (snapshot clock S khz); no register written, the window is 1:1 with the active area, phy0 untouched, recorded as the applied mode` | I | 没有生效模式、提交的模式就是固件时序且窗口是 1:1（源宽高等于有效区）：不写硬件，只记成生效模式。时序相同而窗口有缩放时不采用这一档，只做第 6 步。这一行不带 `port 0 commit` |
| `disp.mode: port 0 commit: WxH is not in the target 0 mode list (N verified mode(s)); no hardware change` | W | 提交的宽高不在目标 0 的模式表里，不动硬件 |
| `disp.mode: port 0 commit: pixel clock K khz has no ropll parameters: no register written` | W | 校验没过（锁相环参数），一笔硬件都没写 |
| `disp.mode: port 0 commit: WxH clk K khz cannot be programmed as vp2 timing: no register written` | W | 校验没过（VP2 时序），一笔硬件都没写 |
| `disp.mode: port 0 commit: WxH clk K khz refused: the retry thread of an earlier failure did not exit (see the retry thread E line above); no register written, no write back, no retry` | W | 拿锁之前收上一次失败排上的重写回线程，5 秒没等到退出，这次换模式拒绝 |
| `disp.mode: port 0 vp2 timing: WxH clk K khz, T timing reg(s), bg_dly D, line_flag 0x…, polarity 0x… (not written: port mux M), cfg_done self cleared after …` | I | 第 2 步做完。括注说明同步极性没写 |
| `disp.mode: port 0 vp2 timing: cfg_done did not self clear after N poll(s) M ms` | W | 第 2 步的提交位没自清，这一步判失败 |
| `disp.mode: port 0 layer: D closed (cfg_done self cleared after N poll(s) M ms); the window description WxH pitch P target rect (X,Y,W,H) in AWxAH waits for the new scan address of commit #N, the flip writes the whole window table with the address in one cfg_done` | I | 第 6 步关了当前桌面窗口（`D` 是 `esmart2` 或 `cluster2`）并记下描述 |
| `disp.mode: port 0 layer: WxH pitch P: WHY; no layer register written` | W | 新窗口没有几何：第 6 步失败、一笔没写，随后按快照写回 |
| `disp.mode: port 0 layer: cluster2 WxH pitch P at pa 0x… rejected by the cluster write table check (geometry, format, power, ids or scale; sys_status0 0x…)` | W | CLUSTER2 桌面的全量写表被拒（几何、格式、电源、读通道号或缩放） |
| `disp.mode: port 0 commit: WxH clk K khz vic V applied (phy0 pll, vp2 timing, hdmi0 controller, phy0 lane, avmute clear, layer WxH pitch P target rect (X,Y,W,H) in AWxAH)` | I | 六步都做完，`Port0Applied` 记下这条模式，`Port0Geom` 记下这次写的窗口几何 |
| `disp.mode: port 0 commit: WxH clk K khz is already the active timing; the window geometry changed (source WxH pitch P, target rect (X,Y,W,H) in AWxAH): layer only` | I | 生效时序不变而窗口几何变了：只做第 6 步，不改动 PHY0、不重写 VP2 时序与 hdmi0 |
| `disp.mode: port 0 commit: WxH clk K khz refused at step 0: no relock clock (VERDICT: REASON), phy0 could not be written back; no register written, no write back, no retry (refusal #1, this reason is logged once, later refusals are counted)` | E | 写回用的时钟为 0（`NOCLOCK` / `UNREAD`），第 0 步就拒绝，一笔没写。只写第一次，之后的拒绝只计数 |
| `disp.mode: port 0 commit: WxH clk K khz refused at step 0: WHY (layer WxH pitch P, old window 0x…, firmware framebuffer 0x… FWxFH pitch FP); no register written, no write back, no retry (refusal #N, logged as W once)` | W / D | 新窗口没有几何，第 0 步就拒绝。第一次是 `W`，之后同一原因降为 `D` |
| `disp.mode: port 0 commit: WxH clk K khz: port 0 one-time prep check failed (reason in the disp.hdmi prep check line); no register written, no write back, no retry` | W | 第 0 步核对没过，一笔没写，不写回、不排重写回 |
| `disp.mode: port 0 commit: WxH clk K khz failed at R; writing the snapshot back` | W | 第 1 步起某一步失败，随后按快照写回。测试开关造成的失败，`R` 是 `phy0 lane failed (DispTestCommitFail bit0)` |
| `disp.mode: port 0 commit: WxH was not applied (R); the commit fails, no register written, port 0 stays at the pre-commit mode` | W | Commit 侧的一行：第 1 步之前就拒绝，硬件没动；Commit 返回失败 |
| `disp.mode: port 0 commit: WxH was not applied (R); the commit fails, going back to the pre-commit mode after the snapshot write back` | W | Commit 侧的一行：第 1 步起失败、已写回快照；接着是 `port 0 back:` 的几行，Commit 返回失败 |
| `disp.mode: port 0 back: the pre-commit mode WxH clk K khz is the firmware timing the snapshot write back restored; recorded as the applied mode again, no second mode change` | I | 提交前的模式就是固件时序：只记回生效模式，不再换；提交前的窗口有缩放时随后一行 `the pre-commit window is written again …` 只做第 6 步 |
| `disp.mode: port 0 back: changing back to the pre-commit mode WxH clk K khz (layer WxH pitch P, target rect (X,Y,W,H)) along the same six steps` | I | 提交前的模式与固件时序不同，按六步换回；随后是换模式的那几行 |
| `disp.mode: port 0 back: WxH clk K khz (the pre-commit mode) applied again` | I | 换回成功 |
| `disp.mode: port 0 back: changing back to WxH clk K khz failed (R): the hardware stays at the firmware mode of the snapshot, while the system keeps WxH (the pre-commit mode) recorded; the next commit of that mode changes port 0 again` | W | 换回失败：硬件停在快照的固件模式，系统记的是提交前的模式 |
| `disp.mode: port 0 back: no applied mode before this commit; the snapshot write back left port 0 at the firmware mode, which is where it was before this commit` | I | 提交前没有生效模式：写回之后就是提交前的样子 |
| `disp.mode: port 0 back: no applied mode before this commit but port 0 is at WxH from this commit (Port0AppliedValid N); not changed back` | W | 提交前没有生效模式，而第一个口已在本次换上的模式上；本驱动的提交顺序里不会出现 |
| `disp.mode: port 0 commit-fail: scan address is the firmware framebuffer 0x… (no write); flips shorter than the window are recorded, not scanned` | I | 失败写回之后在锁外核对：写回那一笔已把端口 0 换到固件帧缓冲，这次只读 |
| `disp.mode: port 0 commit-fail: scan address 0x… -> 0x… (firmware framebuffer) confirmed after the write back` | I | 写回那一笔没换成，这次换过去并确认 |
| `disp.mode: port 0 commit-fail: scan address 0x… -> 0x… (firmware framebuffer) FAILED (status 0x…), rollback R` | W | 换过去没确认，`R` 是旧地址回写的结果 |
| `disp.mode: port 0 commit-fail: scan address not moved to the firmware framebuffer: port 0 was not taken over or vop2 is not mapped` | W | 没接管或 VOP2 没映射，一笔不写 |
| `disp: port 0 released: the firmware scan address 0x… went in with the write back's cfg_done (was 0x…), settled 40 ms` | I | 停止设备的交还：写回那一笔已把地址换成固件帧缓冲，交还只把源 0 的记录改成固件值并等 2 帧 |
| `disp.mode: port 0 retry: armed, waiting 10000 ms for a vsync (vsync count N)` | I | 排上 10 秒重写回 |
| `disp.mode: port 0 retry: already armed, no second thread` / `disp.mode: port 0 retry: a thread is still running, not arming another` | I / W | 已经排过或线程还在执行，不再起第二条 |
| `disp.mode: port 0 retry: N vsync(s) in the 10000 ms after the write back (a -> b), no second write back` | I | 画面回来了，不再写回 |
| `disp.mode: port 0 retry: no vsync in the 10000 ms after the write back (count stays N), writing the snapshot back again` | W | 没出画面，拿 `Disp->Lock` 再写回一次（`Where` = `retry`） |
| `disp.vop2: port 0 desktop record moved to cluster2 (retry): esmart2 and cluster2 closed and the cluster2 layer order (N write(s)) went out in the same interrupt-synchronized call that switched the record, …; cfg_done confirmed (polls P M ms); …` 与 `disp.mode: port 0 retry: the record was on esmart2 after the snapshot write back; moved back to cluster2 …` | I | 第二次写回的提交位已自清、`DeskCluster` bit0 置位时把桌面记录搬回 CLUSTER2；提交位没确认时第一行是 `W`（`NOT confirmed, the writes take effect with the next flip's cfg_done`） |
| `disp.mode: port 0 retry: cancelled while waiting for the display lock (wait 0x…), no second write back` / `disp.mode: port 0 retry: cancelled right after taking the display lock, no second write back` / `disp.mode: port 0 retry: cancelled after N vsync(s), no second write back` | I | 等锁前后被取消，或 10 秒等待期间被取消，不写回 |
| `disp.mode: port 0 retry thread stopped (W)` | I | 取消方等到线程退出并回收了它。`W` 是取消方：`stop`、`commit` 或写回入口的 `Where` |
| `disp.mode: port 0 retry thread did not exit within 5000 ms after cancel (W): wait status 0x…, armed A; the thread may still use the context, so the write back is skipped and the context is not freed` | E | 没等到线程退出。这次不写回，停止设备时上下文不放 |
| `disp: context kept: the port 0 retry thread has not exited, so the vop2 and port windows stay mapped and the context is leaked on purpose` | E | `RkgDispDestroy` 见重写回线程还在，不解映射、不放上下文 |
| `disp.mode: port 0 retry: PsCreateSystemThread failed 0x…: no second write back` / `disp.mode: port 0 retry: ObReferenceObjectByHandle(thread) failed 0x…: the retry is cancelled` | W / E | 线程没起来，没有第二次写回 |

- 原因串 `R` 都是固定的英文：`phy0 pll failed`、`vp2 timing …`、`hdmi0 controller config failed`、`phy0 lane failed`、`avmute clear failed`、`no buffer covers the new layer window`、`layer geometry rejected (mode size or pitch)`、图层读写越界、`port 0 cfg_done after the layer geometry did not self clear`。
- 核对通过时写一行 `disp.hdmi: port 0 prep check: firmware state ok, nothing written (…)`：第 0 步一行，第 3 步控制器配置开头再一行。第 0 步不通过时写 `disp.hdmi: port 0 prep check refused: …`（同一原因只写第一次），接着是 `port 0 one-time prep check failed … no register written`，没有 `restore (commit-fail)` 与 `retry: armed`。
- 三条 `retry` 行里的 `10000` 是 `RKG_DISP_PORT0_RETRY_MS`，取消时等线程退出的上限是 5000 ms。

### 端口 0 的拒绝与守卫

前缀按路径分：读 EDID 用 `disp.ddc:`，描述符用 `disp.child:`，PHY0 用 `disp.phy:`，hdmi0 用 `disp.hdmi:`。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.ddc: read: port 0 refused (FirstPortModeset N, hdmi0 is not touched)` | W | 开关为 0，整次读取不做，返回 `STATUS_NOT_SUPPORTED` |
| `disp.ddc: read: port 0 refused: cmu_status 0x… has clock off bits 0x… (0 = on); no hdmi0 offset above 0xb0 is touched` | W | 时钟守卫不过，返回 `STATUS_DEVICE_NOT_READY` |
| `disp.ddc: read: port 0 cmu guard: cmu_status 0x…, ipi/vidqp/linkqp all on` | I | 时钟守卫过了，三路都开 |
| `disp.ddc: read: port N hdmi … rw … bytes + sys_grf, hpd bit B, cache up to 4 block(s)` | I | 读前落盘的那一行。`B` 是端口 0 的 bit16、第二个口的 bit24 |
| `disp.ddc: port 0 offset 0x…: read\|write offset refused: R (access check #K)` | E | 一笔偏移被访问白名单拒掉。同一偏移只写第一次 |
| `disp.ddc: ddc post: … timeouts … nacks … byte retries … refused N` | I | 读后状态，末位是端口 0 被拒的笔数 |
| `disp.child: edid: uid 0 (hdmi0) refused (FirstPortModeset N, no ddc read)` | W | 开关为 0 时不读第一个口的 EDID，返回 `STATUS_NOT_SUPPORTED` |
| `disp.child: descriptor: uid 0 (hdmi0): no descriptor while FirstPortModeset N -> generic monitor` | I | 开关为 0 时描述符返回 `STATUS_MONITOR_NO_DESCRIPTOR`，OS 用通用监视器 |
| `disp.child: descriptor: uid U (hdmiU): K byte(s) at offset O of L` | I | 按缓存返回了 `K` 字节 |
| `disp.phy: NAME: port 0 refused (FirstPortModeset N, phy0 stays with the firmware)` | W | 开关为 0 时 PHY0 一个位都不写 |
| `disp.hdmi: NAME: port 0 refused (FirstPortModeset N, hdmi0 stays with the firmware)` | W | 开关为 0 时 hdmi0 一个偏移都不访问 |
| `disp.hdmi: NAME: port N refused (no grf/tx_on entries for this port in RkgDispHdmiQpPort)` | W | 端口参数表缺该口的复用位或 TX_ON 引脚。两个口的表项都齐，正常不会出现 |
| `disp.hdmi: port 0 prep check: firmware state ok, nothing written (vo_con 0x0c V, soc_con7 V, vo_con9 0x24 V, cru gate 0x844 V, gpio dr V ddr V ext_port V: tx_on bit9 level 1 dir in/out; earlier refusals N)` | I | 第一个口的一次性准备核对通过：GRF 三项、GPIO4 的时钟门与三个 GPIO 寄存器的读数 |
| `disp.hdmi: port 0 prep check refused: REASON: BLOCK 0xPA +0xOFF read 0xV, want (& 0xMASK) == 0xWANT; nothing written, this mode change fails (refusal #N, this reason is logged once)` | E | 核对不通过。同一原因只写第一次 |
| `disp.hdmi: port 0 hdmi0 offset 0xOFF: read/write refused: WHY (access check #N)` | E | 控制器配置、清 avmute 或音频配置的某一笔不在 hdmi0 白名单里，这一笔没访问。同一偏移只写第一次 |
| `disp.audio: port 0 config: read\|read-modify-write\|write refused at offset 0xOFF (mask 0xMASK, value 0xVALUE) after K of N step(s); no further audio register was written (reason in the hdmi0 access line above); occurrence C` | W | 第一个口的音频配置被白名单拒掉，整次配置停下；同一原因只写第一次，之后只计数 |

- 访问白名单拒绝时的 `R` 是五个固定英文串之一：`ok`、`read would hang the bus`、`write-only register`、`not an offset the driver accesses`、`read-only register`。不认识的值写 `unknown`。
- 被白名单拒掉的偏移同时把本次读取或本次音频配置判失败：读 EDID 另有一行 `disp.ddc: read failed at block B byte N: controller offset refused by the access check (K byte(s) read, cache unchanged)`；音频配置另有一行 `disp.audio: … no further audio register was written`。
- 端口 1 的读取与音频配置不过访问白名单，上面的 `port 0 offset … refused` 只在端口 0 出现。

## 计数

| 计数 | 出现在 | 含义 |
|---|---|---|
| `N of 86 item(s) read` | 快照的计数行 | 真正读到的项数，开关 `ColorTransform` 为 1（缺省）时最多 87，写 0 时最多 86 |
| `vp2` / `phy` / `hdmi` / `esmart2` / `esmart3` / `cluster2` / `cluster3` / `mixers` | 快照的计数行 | 各块存下的有效项数；窗口块分五项 |
| `written` | 写回的计数行 | 逐项写进寄存器的笔数（PHY0 之外最多 75，开关 `ColorTransform` 为 0 时 74）。现值已等于快照值的项也写，算在里面 |
| `already equal` | 写回的计数行 | 现值已等于快照值、照样写了的笔数 |
| `skipped` | 快照与写回的计数行 | 槽号越界、块没映射、快照没取到这一项、读不到现值、写失败 |
| `commit(s)` | 写回的计数行 | 发了几笔 `CFG_DONE`。写完时是 2 |
| `phy0 item(s) not written one by one` | 写回的计数行 | PHY0 不逐项写的项数，恒为 12 |
| `T of W … differ from the snapshot` | 写回的差异行 | 写入值与现值不同的项数 `T` 与写数 `W`；`T` 加计数行的 `already equal` 等于 `written` |
| `by group …` | 写回的差异行 | 各组不同的项数，加起来是 `T` |
| `no-clock refusal(s)` | 写回的计数行 | 本次快照以来因重走用的时钟为 0（写回无从重走 PHY0）拒绝换模式（或写回跳过重走）的次数。核对通过时恒为 0 |
| `refused` | DDC 的读后状态行 | 端口 0 被访问白名单拒掉的笔数。端口 1 恒为 0 |
| `vsync count` | 重写回的三行 | 第一个口 `FS_FIELD` 的累计计数（`RKG_DISP.Irq.VsyncCount`） |
| `vsync(s)` | 重写回的两行 | 写回之后 10 秒里第一个口出了几帧 |

- 快照没取到的数组项在写回时计入 `skipped`，不按偏移 0 写；接口位两项看 `IfValid` 的位判断取没取到。
- 没改过模式时，停止设备的写回先有一行 `phy0 untouched since the snapshot, not re-initialized`，计数行是 `75 written, N already equal, 0 skipped, 2 commit(s), 12 phy0 item(s) not written one by one (phy0 not re-initialized), 0 no-clock refusal(s)`（项表 87 项除去 PHY0 的 12 项；开关 `ColorTransform` 为 0 时少一项 3D 表控制寄存器，是 74）。用它判断写路径是否执行过。桌面在 CLUSTER2 时 `N` 小于 75（开发板实测 62，原因见 [testing.md](testing.md) 开发板判据第 6 步），哪些项不同看紧跟的差异行：GRF、接口位与 VP2 时序都应为 0。换过模式之后停止，先有 `port 0 restore (stop): phy0 relock clock … khz from …` 与 `disp.phy: port 0 relock (stop) …` 几行，计数行括注是 `phy0 re-initialized`。
- `commit(s)` 只数写回序列里的两笔 `CFG_DONE`（第 1 笔在 VP2 与接口位之后，第 2 笔随窗口块与固件扫描地址）；换模式自己的两笔 `CFG_DONE` 不进这个计数（各有一行日志）。
