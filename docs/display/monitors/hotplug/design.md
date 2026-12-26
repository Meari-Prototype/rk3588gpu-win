# 热插拔的设计

本文件写轮询与去抖、第二个口的变化处置、第一个口的插拔、每秒 SCDC 守护、测试开关、0xE03 的连接态与生命周期。

## 概述

一条 PASSIVE 系统线程每 250 ms 读一次 `SYS_GRF` 的 `SOC_STATUS1`，按端口取 HPD 位，经去抖后把稳定态变化交给各口的处置。第二个口接上只读 EDID 并上报，拔掉关输出并上报；第一个口只上报连接态、清或重读 EDID。同一条线程每 4 次轮询守护一拍显示器 SCDC，每一拍还按源的待写序号重写 HDR10 信息帧。测试开关、开机播种与上电前提核对共用同一份掩码判据。

## DSP-MON-HPD-POLL 轮询与去抖

### 触发条件

当显示上下文建立、`PortMask` 非 0，且第二个口在 `PortMask` 里、`Port0Hotplug` 非 0，或目标 2（DP）在 `PortMask` 里时，`RkgDispStart` 在末尾起线程。

### 流程

1. 等最多四个事件：停止事件、连接器的唤醒事件（`RkgDispStart` 交给 `RkgDpConnStart` 的 `DpWakeEvent`）、第一个口延迟断开事件（`Port0DiscEvent`）与系统轮询请求事件（`HpdPollEvent`）；停止事件排在数组第一个，同时置位时优先返回。等到 `Port0DiscEvent` 时清除该事件并排空第一个口上电失败留下的子设备 0 断开上报，不推进 250 ms 轮询节拍；等到连接器唤醒事件或系统轮询请求事件时清除该事件，这一拍提前开始（轮询请求另清 `CchgPollReq`）。没有事件时每 250 ms 一拍；等待返回停止事件或异常值时退出。
2. 一次读 `SOC_STATUS1`，取 bit24 作为第二个口的 HPD；`Port0Hotplug` 非 0 时同一次读数再取 bit16。第二个口输入的是掩码后的电平。
3. 去抖：两个口共用计数去抖器 `RkgDispHpdDebStepN`，连续 N 个相同输入、且与稳定态不同才翻转。第二个口两个方向都是 2 个采样；第一个口见下面"第一个口的插拔"。单个毛刺不翻转。
4. 第二个口的稳定态变化先过下面"第二个口的 HPD 脉冲"的两档规则。
5. 接上（稳定态 0 → 1）调接上入口 `RkgDispPort1Connect`：只读 EDID、记连接态，不点亮；读回连接态，报告连接。点亮由系统随后的提交做。
6. 拔掉（稳定态 1 → 0）调关输出入口：关链路、关图层、撤回 VP1、PHY1 复位、恢复 TX_ON；之后清有效标志、绑定与 EDID 缓存，报告断开。
7. 报告给系统的连接态取处置之后的 `Tgt[1].Connected`，不直接用去抖结果。接上入口的前提核对不过时该字段是 0，于是报告断开。
8. 每一拍还调 `RkgDispHdmiQpDrmTick`：HDR 开着（`Tgt[].SetTimingValid` = 1 且 `SetTimingColorSpace` = 12）、向本口输出的源待写序号非 0 且与本口已写序号、最近一次尝试的序号都不同的口，持 `Disp->Lock` 重写 DRM 静态元数据信息帧。写失败时同一个序号记进最近一次尝试的序号，不再每拍重试。锁序只拿 `Disp->Lock`，不拿 `DdcLock`。序号 0 表示没有收到过元数据，开信息帧时已经发过缺省帧；热插拔线程没起时元数据在下一次时序提交、点亮或换模式时生效。

接上与拔掉都在 `Disp->Lock` 里清 `Port1LayerBound`；关输出还清 `Port1AppliedValid`。关输出入口只清连接态，插回时旧值会让 Commit 判"模式没变"、绑定入口直接返回，第二个口整块黑。

不做 HPD 中断：250 ms 轮询加两个采样去抖，最迟 500 ms 发现变化；中断要改 SSDT 与 `SYS_GRF` 的屏蔽位。

### 拔掉清 EDID 缓存

稳定态 1 → 0 时，关输出之后在 `Disp->Lock` 里清 `Tgt[1].EdidValid` 与 `Tgt[1].EdidLen`，另记一行；缓存本来是空的不写这一行。目标 1 的模式表、链路上限与是否声明 SCDC 都由这份缓存计算得出；换一台显示器或同一台重新上电后接着用上一台的缓存会点出收不下的模式。

清完之后与"开机时没接"逐项一致：

| 项目 | 清完之后 |
|---|---|
| 连接态 | `Tgt[1].Connected` = 0，子设备 1 报告断开 |
| 模式表 | 目标 1 的表每次按 `Tgt[1].Edid` 重建，没有 EDID 时只剩 1080p60 最后的处理一条 |
| 子设备描述符 | `EdidValid` = 0 时回"没有描述符"，系统按通用监视器提交 |
| 链路判定 | 按"没有 EDID"只放行 340 000 kHz 以下，`ScdcPresent` = 0 |
| 生效模式与绑定 | `Port1AppliedValid` 与 `Port1LayerBound` 清 0，下一次 Commit 重做 |

这一路只清 `Tgt[1]`：第一个口的缓存跟随它自己的 HPD。EDID 字节本身留着不清，所有读它的地方都先看 `EdidValid`。

### 接上只读 EDID

接上时只读 EDID、记连接态并上报，不点亮。做法与主线 `dw-hdmi-qp` 的 `detect` 与 `edid_read` 相同：检测时只读 DDC，点亮由提交决定 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:795-824]。口开着关着、显示器电源开着关着都经过同一条路径；开机时已经接着的第二个口同样只读 EDID，等系统的第一次提交点亮。

接上入口 `RkgDispPort1Connect` 的先后：

1. 口没在出图时先做下面"接上时的就绪准备"。缺项没补上时不读 EDID，`Tgt[1].Connected` = 0，报告断开。
2. 调 `RkgDispPort1EdidRead` 读一次 EDID，全程持 `Disp->Lock`（与点亮序列内的读相同：这段时间内的提交与电源请求等它结束）：
   - 口在出图（VP1 亮着）：控制器的三路时钟开着，直接调 `RkgDispDdcReadEdid`。
   - 口关着（VP1 待机、PHY1 在复位中）：核对上电前提 → GRF 复用与 TX_ON → PHY1 按 1080p60 8 位锁相 → 读 `CMU_STATUS`，链路时钟开着才继续 → `RkgDispDdcReadEdid` → PHY1 三个复位置位 → TX_ON 恢复。VP1、图层与控制器的配置寄存器一笔不写，线上没有信号，返回时硬件与进入时相同。
   - 点亮序列做了一半（一次性准备做过或 PHY1 已出复位而 VP1 没亮）：不读，返回失败。
3. 记连接态 `Tgt[1].Connected` = 1，清 `Port1LayerBound`。
4. 上报子设备 1 已连接。

读 EDID 必须排在上报之前：系统收到上报后约 0.1 ms 就查询子设备描述符。那时缓存为空的话，描述符查询回"没有描述符"，系统把这台显示器建成没有名字的通用显示器（`Default_Monitor`），不用它为这台显示器保存的排列，目标 1 的模式表也只有 1080p60；之后点亮序列内读到 EDID 也不会让系统重新识别。EDID 在点亮之前已在缓存里，点亮写的 AVI 量化范围、链路的扰码与音频都按它算，不需要读到 EDID 之后再补写。

DDC 的 I2CM 只用控制器的链路时钟，口关着时由 PHY1 的锁相环给出，不需要 VP1 出时序。PHY1 锁相、VP1 待机时 `CMU_STATUS` 是 `0x0000024a`（开发板实测：IPI 与 VIDQP 两路关，LINKQP 开），这一档读 EDID 的三个块用时约 240 ms。判据是纯函数 `RkgDispCalcHdmiQpLinkClockOn`，只放行 I2CM；控制器的其它偏移仍要三路全开（`RkgDispCalcHdmiQpCmuClocksOn`）。读之前必须先锁相：PHY1 在复位中时不能访问 I2CM。

读失败（前提核对不过、锁相失败、链路时钟没开，或 DDC 每块重读 4 次仍失败）时照旧记连接态并上报，写一行 `W`，写明失败的一步、状态码与每块的重读次数。这时系统按通用显示器处理；开关 `DeepColor` 非 0 时点亮序列内再读一次。

### 第二个口的 HPD 脉冲

显示器会自己把 HPD 拉低不到 1 s 再放回高。Pixio 的开发板实测：第二个口关闭之后 750、800 ms；从无信号收到信号之后 631、642、679 ms；点亮之后 504、796 ms。按拔插处置时，系统收到断开后提交不含目标 1 的拓扑，回到高报告接上之后不一定把目标 1 加回去（开发板实测：驱动报告断开约 14 ms 后系统提交了不含目标 1 的拓扑，之后 60 s 没有提交把它加回）。

规则只有两档，不看拓扑、点亮状态与显示器电源：

1. 去抖后的下降沿压着：不关输出、不清 EDID 缓存、不报告。
2. 低电平不超过 2 000 ms（`RKG_DISP_HPD_PULSE_MS`）又回到高：整段忽略，按"EDID 可能变了"重读 EDID 与缓存比对（下一小节），不同才按一次拔插上报。第一次写一行 `port 1 hpd pulse <N> ms ignored (at most 2000 ms) …`，之后只计数。
3. 低电平超过 2 000 ms：压着的一段在超过的那一拍按拔掉处置并报告断开，因此晚 2 s 报出；回到高按接上处理。

无参考：厂商驱动只按方向延时（接上 150 ms、拔掉 20 ms）后调 `drm_helper_hpd_irq_event`，短拉低也按拔掉报 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:1028-1040][参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:1140-1196]。本驱动的两档规则依据是上面的开发板实测：阈值 2 000 ms 大于实测最长的脉冲 800 ms，小于实测真拔线的低电平 11 289 ms。HDMI 规范把 HPD 拉低至少 100 ms 作为显示器通知"EDID 可能变了"的手段 [推断]（本地没有规范原文）。

脉冲时长从原始电平变低算到回到高的那一拍，不从去抖后的稳定态算：去抖要两个采样，晚 500 ms；按去抖算会把 2.4 s 的真拔线读成 1.9 s。判据是 `dispout_hpd.h` 的纯函数 `RkgDispCalcHpdPulseStep` 与 `RkgDispCalcHpdEdidSame`；记录在线程自己的 `RKG_DISP_HPD_PULSE` 里，不进 `RKG_DISP`。

显示器若因这次拉低丢了 SCDC 的配置位（扰码与时钟比率），由每秒一拍的 SCDC 守护按现有规则重写（见"DSP-MON-HPD-WATCH SCDC 守护"一节）。

### 被忽略的脉冲之后的 EDID 比对

显示器会用一次短拉低通知"我的 EDID 变了"（在菜单里改设置一类）。被忽略的脉冲回到高之后，线程重读一次 EDID 与缓存逐字节比对，比对本体是 `dispout_hpd.h` 的纯函数 `RkgDispCalcHpdEdidSame`（真实输入用板上 Pixio 的 384 字节 EDID 在主机单测里核对）：

| 比对结果 | 处置 | 日志 |
|---|---|---|
| 相同 | 缓存、输出与连接态都不动 | 一行 I：`port 1: the edid re-read after the ignored <N> ms pulse is identical to the cache (<字节数> byte(s)) …` |
| 不同 | 按一次拔插处理：报断开、新 EDID 换进缓存、报接上；差异行写出第一个不同字节的位置与两边的值 | 一行 W：`port 1: the edid re-read after the ignored <N> ms pulse differs from the cache at byte <位置> (cached 0x<值>, read 0x<值>; …)`，随后 `child 1 reported disconnected (the edid changed during an ignored pulse)` 与一次接上报告 |
| 长度不同 | 同"不同"；公共前缀逐字节相同时位置取短侧的长度，短侧按"到此结束"写 | 同上，位置一格写 `<一侧> has no byte there` |
| 重读失败 | 保留缓存，不报告 | 一行 W：`port 1: the edid re-read after the ignored <N> ms pulse failed (<失败的一步>, status 0x<状态码>): the cache is kept …`；同一状态码只写第一次 |
| 缓存为空（`EdidValid` = 0） | 不读：没有可比对的那一份，下一次接上会读 | 一行 I：`port 1: no edid re-read after the ignored <N> ms pulse: the cache is empty …`；只写第一次 |

重读与接上同一个入口 `RkgDispPort1EdidRead`：口开着时直接读，口关着时让 PHY1 锁相给出链路时钟再读、读完撤回。读成功时新的一份已在 `Disp->Lock` 里换进缓存，比对用的是留底的旧缓存与读后的缓存。断开与接上两次报告之间不关输出、不点亮：断开让系统把目标 1 移出拓扑（提交路径关第二个口），接上让系统重新枚举并按新 EDID 提交。连接态跟着每次报告写（`Tgt[1].Connected`），`QueryChildStatus` 与报告同一口径。

### 接上时的就绪准备

开机时第二个口没接、固件又留着 hdmi1 的接口位（`DSP_IF_EN` 的 bit5）时，`RkgDispStart` 的那一次核对把 hpd 与 `hdmi1_free` 都记成缺项，只读拒绝、不做收尾。显示器随后接上时，接上入口在读 EDID 之前调 `RkgDispPort1Preflight`——与设备启动同一个入口——补做同一个就绪准备（口在出图时不做：收尾会撤掉正在出图的口）：

1. 先按 `RkgDispCalcPort1StartCleanup` 判：唯一缺项是 `hdmi1_free`、HPD 为高、其它前提都满足时才做收尾。其它缺项（HPD 低、电源域或任一时钟门没开）一笔不写，直接报未接。
2. 收尾复用停设备那一套：关链路、关图层、撤回 VP1、PHY1 复位、恢复 TX_ON（`RkgDispPort1Off`）。
3. 以活值为底只清 `DSP_IF_EN` 的 bit5，读回；读回与写入不一致时记 `W` 并写出写前值、写入值与读回值，仍按缺项处理。
4. 复检一次。通过就接着读 EDID；仍缺项时写两行 `W`：第一行 `port 1 connect skipped: preflight did not report ready` 之后写出这一路做过的写入（门判不成立时为 `no cleanup and no write`；收尾过时为 `the device-stop cleanup ran`，并写明 `hdmi1_en` 本来已为 0 还是写入了清位值），第二行 `port 1 readiness: <缺失项…>` 与这一拍的来源（收尾后复检写 `after the cleanup and recheck`，只读核对写 `from the read-only check`），各项取值在前面的 `port 1 preflight` 行；子设备 1 报告断开，等下一个 HPD 上升沿再试。

开机时第二个口接着显示器的路径不变：启动入口已经补做过收尾时，接上入口的核对直接通过，收尾不重复做。

就绪准备在 `Disp->Lock` 外调，收尾入口自己拿这把锁；接上入口只在读 EDID 与写连接态的段落持锁。接上入口只有设备启动与热插拔线程两条路径，启动在起线程之前，两者不并发。

依据：开发板实测三次：开机 `hpd 0 miss, hdmi1_free 0x000a2029 miss`；接上后 `hpd 1 ok, hdmi1_free 0x000a2029 miss`；重启设备的启动预检 `hdmi1_free 0x000a2009 ok`，收尾之后全部 `ready`。

### 换模式全部失败之后的待报断开

第二个口换模式时，请求的模式、提交前的模式与 1080p60 都点不亮时，`RkgDispPort1SetMode` 关输出、清 `Tgt[1].Connected`（[换模式与失败回退](../../topology/mode-set/design.md#DSP-TOP-MODE-SW%20换模式与失败回退)）。这一步在提交的调用栈里，`DxgkDdiCommitVidPn` 与 `DxgkDdiSetTimingsFromVidPn` 共用。入口不在这里同步上报，理由与第一个口上电失败的延迟上报相同（[显示器电源 › 第一个口唤醒失败之后的状态](../monitor-power/design.md)）。入口只登记一次待报断开：先写登记时刻 `Port1DiscTime`，再给计数 `Port1DiscPending` 加 1。

线程每一拍在第二个口的采样与拔插处置之后调 `RkgDispHpdPort1PendingDisc`，按纯函数 `RkgDispCalcPort1DiscAct` 处置登记，判定次序如下：

1. 没有登记：什么都不做。
2. `Tgt[1].Connected` 已回到 1：之后的提交点亮了第二个口，或已经报过接上。清掉登记，不上报，写一行 `I`。
3. 以下任一情况都等下一拍：
   - 时序提交或电源 DDI 还在（`PowerDdiInFlight` 非 0）；
   - 距登记不满 `RKG_DISP_P1DISC_WAIT_MS`（1 s）；
   - 这个口有提交失败之后的恢复请求，或正在按拔掉读；
   - 去抖后的稳定态不是接着。
4. 其余情况：清掉登记，经上报汇口报子设备 1 断开，写一行 `I`。

各种情形下由谁上报：

- 第一次失败时，提交本体给这个口排恢复（[提交失败之后的恢复](../../topology/mode-set/design.md#提交失败之后的恢复)）。恢复按拔掉读的那一段由拔插处置 `RkgDispHpdChange` 上报断开，上报时清掉登记，线程自己不报。
- 接回之后重新套用的那一次也失败时，这个口进入恢复挂起，不再排恢复；挂起期间又失败时也不排。这两种情形下没有别的路径会上报，由线程在登记 1 s 之后上报。
- 上报之后，这个口要真的拔插一次才重新报告连接；挂起也随这次拔掉解除。

清登记用比较交换，只清读到的那个计数：读完之后提交又登记了一次时，这一次留到下一拍。拔插处置上报连接态时直接清 0；`RkgDispHpdStart` 起线程之前清 0，上一次启动的登记不带到下一次。

等 1 s 的原因：登记之后，提交本体还要换回第一个口、再排恢复。等这一段，让排恢复的结论先落下。排恢复晚于 1 s 时，线程会先报一次断开，随后恢复的拔掉一支再报一次，系统收到两次相同的断开。

线程不采第二个口时（`HpdPorts` 不含 bit1，只在建线程或映射失败时出现），没有人处置登记。这时子设备查询回 `Tgt[1].Connected` 的 0，系统要到下一次查询才看到。

### 目标 2（DP）的快照处置

`PortMask` 含 bit2 时，线程每一拍在本拍的口采样与 SCDC 守护之后调一次 `RkgDispDpTick`（`driver/dispout_dptgt.c`）：取一次连接器驱动的状态快照（`RkgDpConnQueryState`），与上一拍比较（纯函数 `RkgDispCalcDpEvent`），按结论处置接上、断开、重连或记下 IRQ_HPD。同一拍再按线程上的守护记录调一次 `RkgDpWatch`（纯函数 `RkgDispCalcDpWatchDue`）：链路训练通过后每 1 s 一次，`IrqHpdSeq` 一变就立即一次；转接头后面的显示器没了时按断开处置。上一拍的快照与守护记录都在线程栈上，不进显示上下文；同一个变化因此只处置一次。接上失败、守护重训失败、换模式或子设备 D0 恢复失败把 child 2 报成断开而快照仍表示接着时，线程栈上的重连预算按 1、2、4、8 秒退避最多重走 4 次完整接上；真实断开、通道数重插或 `HpdSeq` 暴露的短拔插重置预算。DP 的 AUX 与读 EDID 不持 `Disp->Lock`，只写 `Tgt[2]` 的缓存与连接态时短暂持锁；处置与守护的细节见[显示目标接入 › design.md](../../../usbc-dp/output/target/design.md#DPA-OUT-TGT-HPD%20热插拔)（`DPA-OUT-TGT-HPD`）。

### 并发与加锁

- IRQL：PASSIVE。
- 线程不持锁调接上、关输出；只在读连接态与清模式标志时短暂持 `Disp->Lock`。
- 接上与重读经 `RkgDispPort1EdidRead` 在 `Disp->Lock` 里读 EDID，锁序先 `Disp->Lock` 后本口的 DDC 锁；DDC 写缓存时再拿一次 `Disp->Lock` 是同一线程重入。

### 上报

翻转之后的连接态经上报汇口 `RkgDispHpdIndicate` 送给系统，走哪一种模型由开关 `ConnChange` 决定（[连接变化](../connector-change/README.md)）：

| 模型 | 条件 | 本模块做什么 |
|---|---|---|
| 连接变化模型 | `ConnChange` 与 `SetTimings` 都非 0（缺省） | 汇口把连接态变成一条显示器状态入队，再调 `DxgkCbIndicateConnectorChange`；系统经 `DxgkDdiQueryConnectionChange` 取走。本模块的上报点与调用次序一行不改 |
| 子设备状态模型 | `ConnChange` 为 0，或 `SetTimings` 为 0 | 汇口调 `DxgkCbIndicateChildStatus`，与引入连接变化之前逐项相同 |

- 两条路不会同时活跃：接口挂着时汇口不再调 `DxgkCbIndicateChildStatus`，否则同一次插拔会在系统侧出现两条变化。
- 系统经 `DxgkDdiDisplayDetectControl` 要求轮询时，`HpdPollEvent` 让同一条线程提前醒一拍、立刻采样一次（去抖照旧）；开关通知与关通知分别置、清"通知已开"，关着期间的上报只记待报、下一次启用时补报。
- 队列、锁与提交后的记录见[连接变化的设计](../connector-change/design.md)，日志行与状态名见[连接变化的参考](../connector-change/reference.md)。

## DSP-MON-HPD-PORT0 第一个口的插拔

### 触发条件

当 `Port0Hotplug` 非 0 时，线程与第二个口一起采第一个口的 bit16。

### 流程

1. 判据与第二个口相同：连续 N 个相同采样、且与稳定态不同才翻转。N 按方向取：拔掉 8 个（2 s），接上 2 个（0.5 s）。拔掉要等得更久：误报会让系统把远程验收通道移出拓扑。
2. 线程翻转之后调 `RkgDispPort0Hotplug`，再对子设备 0 调 `DxgkCbIndicateChildStatus`。做哪几步由 `RkgDispCalcPort0HpdSteps` 定：

| 步骤 | 拔掉 | 接上 |
|---|---|---|
| 清 `Tgt[0]` 的 EDID 缓存，置 `Port0EdidTried` | 做 | 做：DDC 读失败时不改缓存，不先清就会把上一台显示器的 EDID 报告给系统 |
| 清目标 0 的模式表计数 | 做 | 做 |
| 经 `RkgDispPort0EdidRead` 重读 EDID | 不做 | `FirstPortModeset` 非 0 时做 |
| 写 `Tgt[0].Connected` | 0 | 1 |

时钟不在这一步处理：第一个口的时钟在取快照时一次判完（三个候选与 PHY0 的 12 项核对），快照只取一次，接上这一刻再核不会得到别的结论。

3. 拔掉方向一个寄存器都不写；接上方向的读 EDID 经 `RkgDispPort0EdidRead`（下一小节）：口在出图时直接读，口关着时按
   PHY0 临时锁相读，那是关停表之外的唯一一类寄存器访问，与第二个口关着时插回同一类。读之前的那几步仍不写寄存器。
   处置之后、报告系统之前，经 `RkgDispAudioPort0Hotplug` 给音频驱动发一次第一个口的状态（拔掉时 `Flags` 为 0，音频端点显示未连接），并把音频包记成未打开；接上之后系统的那一次提交据此重新配置音频（见 [HDMI 音频 › platform.md › 第一个口的执行时机](../../audio/platform.md#第一个口的执行时机)）。这一步同样不写寄存器，与第二个口拔插之后发状态是同一个时机。
4. `Port0EdidTried` 置 1：拔着时描述符查询与模式表重建都不访问 DDC；接上时由这里读，它们不再重复读。
5. 接上之后由系统的 Commit 提交模式，换模式经[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)的六步。同一台显示器接回来、提交的模式与 `Port0Applied` 相同时一笔不写。

### 开机初值

`Tgt[0].Connected` 的初值就是开机电平，由 `RkgDispHpdStart` 在建线程之前写好。开机没接显示器时从第一次子设备查询起就报告断开，系统把主屏放到虚拟显示器或第二个口。子设备查询、Commit 的目标连接判定、推荐拓扑与 0xE03 都经 `RkgDispCalcPort0Reported`：线程在采端口 0 时取 `Tgt[0].Connected`，否则恒连接。映射或建线程失败时 `HpdPorts` 留 0，第一个口退回恒连接。

### 拔掉时不关输出

- 误报时画面不断：系统把目标 0 移出拓扑后，Commit 让端口 0 改为扫描固件帧缓冲；接回来时同一条模式不重配。
- 第一个口没有从头点亮的路径：关掉之后只能靠写回用的时钟与换模式六步拉回来，多一个失败点。
- 停机交回与蓝屏画面不看连接态。交回按固件帧缓冲地址 `FwScanPa` 是否可用判第一个口能不能留，输出开着这条路照旧可用。
- 输出一直开着、没有显示器接收：HDMI 源端对空接口出 TMDS 不伤硬件 [推断]。

### 时钟不在接上时处理

不接显示器开机时固件点 640×480@59.94。第一个口取快照时按 VP2 时序与 60 Hz 计算 25 200 kHz，它的 1000/1001 一档是 25 175 kHz；PHY0 的 12 项与后者的计划逐项相同，取快照那一行就认 25 175 kHz，写回按它重走 PHY0、换模式放行。接上这一刻不再补核：快照只取一次，再核一次得到的结论不会不同。详见 [第一个口的模式切换 › 第一个口的时钟](../../hdmi/port0-mode-switch/design.md#DSP-HDMI-P0SW-CLK%20第一个口的时钟)。

换模式第 6 步还要一块够新窗口长的缓冲。目标 0 一直不在拓扑里时端口 0 扫描的是固件帧缓冲；它按接管回执的几何计算长度，640×480 的回执装不下 1080p 窗口，第 6 步按现有规则判失败、按快照写回。这一条归第一个口的模式切换，本模块不改。

### 接上时口关着先锁相再读 EDID

第一个口被显示器电源关停过（`PortPowerOff` = 1：置 avmute → VP2 进待机 → PHY0 三个复位置位）之后接上，端口的时钟是关着的：开发板实测，接上那一刻直接经 DDC 读被拒，`edid read: port 0 offset 0x00 blocks 0x4 refused: cmu_status 0x0000026a has clock off bits 0x2a (0 = on, needed: linkqp)`；缓存空着，目标 0 只报接管模式，成了通用监视器。接上之后第一个口不马上重新上电（上电要等系统把目标 0 加回拓扑并提交；复现里接上之后 40 多秒都没有 `port 0 on` 一行）：上电之后的补读在这一拍派不上用场，接上的那一步必须自己把链路时钟要出来。

接上的读经 `RkgDispPort0EdidRead`，做法照第二个口的 `RkgDispPort1EdidRead`：口关着时（VP2 待机、PHY0 在复位中、快照有效）核对一次性准备 → PHY0 按 1080p60 8 位锁相 → 等 `CMU_STATUS` 的 LINKQP 时钟开 → 读 EDID → PHY0 三个复位置位。DDC 的 I2CM 只用控制器的链路时钟，口关着时由 PHY0 的锁相环给出，不需要 VP2 出时序；读之前必须先锁相，PHY0 在复位中时不能访问 I2CM。锁相之后开发板实测 `CMU_STATUS` 是 `0x0000024a`（IPI 与 VIDQP 关、LINKQP 开，与第二个口的 `0x24a` 同一格）；锁相之前是 `0x0000026a`。判据是同一份纯函数 `RkgDispCalcHdmiQpLinkClockOn`。VP2、图层与控制器的配置寄存器一笔不写，线上没有信号；返回时 PHY0 回到复位，硬件与进入时相同。

与第二个口的差别只有三处，都来自两个口的一次性准备归属不同：

- 判定走纯函数 `RkgDispCalcPort0EdidReadPlan`（direct / phy lock / refused 三档），次序为：本层点亮着 → direct；固件点亮着 → direct（下一节）；口关着 → phy lock；其余 → refused。既不亮也不关（点亮序列做了一半，锁相会打断它）与快照无效（锁相之后的写回按快照时钟重走不了 PHY0）都不读。
- 锁相之前置 `Port0PhyTouched`：PHY0 从此不是快照的样子，之后的写回（唤醒失败、停止设备）按快照时钟重走它，与换模式第 1 步、关停第 4 步同一笔。
- 端口 0 的 GRF 复用、TX_ON 与 GPIO4 归固件与 Windows 的 GPIO 驱动：GRF 复用与 TX_ON 两步只核对、一笔不写；收尾只写 PHY0 的关断计划，TX_ON 无需恢复。

锁相失败或链路时钟没开时不读，汇总行写一行 `W`（所走的计划 `refused` 或 `phy lock`、原因与缓存状态）；`FirstPortModeset` 为 0 时步骤表本就不走到读，PHY0 也不收驱动写。

### 接上时口由固件点亮着直接读 EDID

开机后系统换模式之前，第一个口由固件点亮：PHY0 按固件的像素时钟锁着，给 VP2 出像素时钟。本层的两份记录这时都是 0：`RkgDispVpLit` 只看本层点亮的记录，`RkgDispHdptxResetsReleased` 只回本驱动自己放开过复位的标志。只看这两份记录，接上时的判定会落进 phy lock：PHY0 被改锁到 1080p60 的码率，收尾三个复位置位，固件的输出断开；VP2 不在待机却没有像素时钟，随后的提交关窗口等不到提交位自清、进待机等不到回执。开发板上接上第一个口时出现过 `port 0 desktop window 6 close: cfg_done after closing the desktop window did not self clear` 与 `port 0 standby NOT confirmed` 两行；它们由这条路径造成，是按代码推出的结论，没有锁相那一刻的寄存器现场 [推断]。

判定在"本层点亮"之后、"口关着"之前另有一档"固件点亮着"，取法分两步：

1. 本驱动的记录（纯函数 `RkgDispCalcPort0FwRecord`），四样都成立：
   - 快照有效（`Port0Snap.Valid`）。
   - 固件实际在出的像素时钟非 0（`Port0SnapClockKhz`）：PHY0 的 12 项与某一档锁相环参数逐项对上（或 PHY0 自己记着的参数反推出了它），即固件确实在按一档像素时钟出图。没给 EDID 开机时的 25 175 kHz 在取快照那一行就定了，不在接上时补核。
   - `Port0PhyTouched` 为 0：自快照以来本驱动没写过 PHY0，或写过之后已按写回用的时钟重走成功。换模式第 1 步、读 EDID 的锁相与关停的 PHY 一步都把它置 1。
   - `PortPowerOff[0]` 为 0：口没有被显示器电源关停。关停的 PHY 一步已置 `Port0PhyTouched`，这一项把"关停过再接上"那条路径在判据里也明写出来。
2. 记录成立时读一次本口 `CMU_STATUS`（`RkgDispHdmiQpCmuPeek`，只读），LINKQP 时钟开着才算（纯函数 `RkgDispCalcPort0FwLit`，判据与口关着时读 EDID 的 `RkgDispCalcHdmiQpLinkClockOn` 相同）。记录成立时 PHY0 不在复位中，控制器窗口可读。开发板实测：固件点亮的第一个口 `CMU_STATUS` 为 `0x00000255`（三路全开），关停之后接上那一拍为 `0x0000026a`（LINKQP 关）。

成立时直接读，PHY0 与控制器的配置一笔不写，日志行 `port 0 edid read while lit (lit by the firmware, link clock on, cmu_status 0x… read 1)`，汇总行的计划是 `direct`。记录成立而 `CMU_STATUS` 显示 LINKQP 关或读不到时，写一行 `I`（快照时钟、读数、所走的计划与原因），回到原有判定。

固件点亮而 DDC 读失败时不退回锁相：锁相的收尾会关掉固件的输出。写一行 `W`（口、起读偏移 `0x00`、状态、读前与读后两次 `CMU_STATUS`），缓存留空，目标 0 只报接管模式；下一次接上或显示器上电之后的补读（下一节）再读。换模式路径本身不重读第一个口的 EDID。

### 读之前先看热插拔：第一个口没有接收端时不读 EDID

`RkgDispPort0EdidRead` 的计划要读（direct 或 phy lock）时，访问 DDC 与 PHY0 之前先只读映射 `SYS_GRF` 一页，读一次 `SOC_STATUS1` 的 bit16（第一个口的热插拔电平，不经测试开关的掩码）。判定是纯函数 `RkgDispCalcPort0EdidPlanHpd`：

| 计划 | 热插拔 | 结论 |
|---|---|---|
| direct 或 phy lock | 读到 0 | 判为 `no sink`：不读 EDID，PHY0 与控制器一笔不写，回 `STATUS_DEVICE_NOT_CONNECTED`（`0xC000009D`，与 DDC 入口查到热插拔为低时同一个状态），调用方按"没有 EDID"处置，与读失败的处置相同 |
| direct 或 phy lock | 读到 1 | 计划与原因不变，以下各步与没有这一判时逐条相同；读成功与读失败的处置也不变 |
| direct 或 phy lock | 读不到（映射失败） | 计划不变，按原来的读法读；DDC 入口每字节前的热插拔检查仍会拦下 |
| refused | 不读热插拔 | 不变 |

依据：热插拔为低表示接收端没接或没上电，DDC 上没有应答方，读必然失败，属预期情况，不是错误。主线 RK3588 的 `read_hpd` 读 `SOC_STATUS1` 的 `RK3588_HDMI0_LEVEL_INT`（bit16），为 0 时报 `connector_status_disconnected` [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/rockchip/dw_hdmi_qp-rockchip.c:266-273]，`dw-hdmi-qp` 的检测只看它，读 EDID 是另一个回调 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:795-824]；EDK2 用同一位判连接，DDC 读每次重试前先看它，为 0 时放弃 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:178-191][参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/DwHdmiQpLib.c:222-226]。

这一判对 `RkgDispPort0EdidRead` 的所有调用方都成立：接上处置、子设备 0 描述符查询与目标 0 模式表重建的"只读一次"、停止设备写回快照前、EDID 缓存为空时的补读（`RkgDispRestorePort0`，判据 `RkgDispCalcRestoreStopReadEdid`；写回见[第一个口的模式切换 › design](../../hdmi/port0-mode-switch/design.md)）。只接第二个口、第一个口空着时重启 GPU 设备，停机补读的计划是 phy lock，同一轮 `SOC_STATUS1` 为 `0x1d200240`、`0x1d200270`（开发板实测，bit16 为 0）；若照计划去读，DDC 入口会写一行 `E`（`hpd is low, the sink is not connected`）。这一判之下这一路不读、不锁相，`no sink` 也不置 `Port0PhyTouched`（PHY0 一笔没写）。第一个口一直空着时，自快照以来没有任何一步写过 PHY0，停止设备的写回不重走 PHY0，写回的第一行是 `I disp.mode: port 0 restore (stop): phy0 untouched since the snapshot, not re-initialized`，计数行括注 `(phy0 not re-initialized)`。`no sink` 这一路写一行 `I`，每次启动只写第一次（`Port0EdidNoSinkCount`，判据 `RkgDispCalcPort0NoSinkLog`）。DDC 入口里热插拔为低那一支的级别不变：其它调用方在热插拔为低时去读，仍是异常。

各调用方的汇总行按自己的情形定级：停机补读与"只读一次"的汇总行在 `no sink` 时记 `I`（口空着属预期；读了而失败或被拒记 `W`）；接上处置的汇总行在 `no sink` 时记 `W`（热插拔刚去抖为高、读时又为低，属异常），读成功记 `I`。

### 第一个口一直空着时写回不判"换过"

停机补读之后，写回本体先判第一个口的显示器换过没有（`RkgDispCalcPort0EdidChanged`，由写回判定 `RkgDispCalcPort0WriteBack` 调用；判定与处置见[第一个口的模式切换 › design](../../hdmi/port0-mode-switch/design.md)）。两份输入是"参考指纹"（取快照之后第一次观测到的有效 EDID 的指纹，0 = 始终没有观测到）与写回这一刻 EDID 缓存的指纹（0 = 现在没有 EDID）。第一个口一直空着时两份都是 0：取快照之后没观测到 EDID，停机补读又按 `no sink` 不读。前后看到的是同一种状态，不算换过，不写 `the display on port 0 changed` 那一行 `W`。

| 参考指纹 | 现在的指纹 | 换过没有 | 原因名 |
|---|---|---|---|
| 0 | 0 | 否（两次看到的都是没有 EDID，不写那一行 `W`） | `there was no edid at the snapshot and there is none now` |
| 0 | 非 0 | 是（取快照之后才接上） | `there was no edid at the snapshot` |
| 非 0 | 0 | 是（拔掉了，或现在读不到） | `there is no edid now` |
| 非 0 | 非 0，不同 | 是 | `the edid is different` |
| 非 0 | 非 0，相同 | 否 | `the edids are the same` |

"换过没有"只决定写不写那一行 `W`。写回什么只由"当前这台收不收得下快照的时序"这一项判定决定，这一项不看"换过没有"，五种组合都只按链路上限、SCDC 声明与写回用的时钟判：第一个口空着、快照时钟 148 500 kHz 时（开发板实测），没有 EDID 的链路上限按缺省 340 000 kHz 算，整组写回快照的时序、不扰码、不访问显示器的 SCDC。

### 上电之后的补读

显示器电源的恢复表成功之后（`RkgDispPortPowerOn`），若 `Tgt[0].Connected` 为 1 而 EDID 缓存还空着，直接经 DDC 读一次：这时端口已按生效模式或固件时序点亮，三路时钟开着，不需要锁相。只更新缓存并写一行 `port 0 on: edid read after power on: …`，不向系统另报子设备状态——报断开会让系统把目标 0 移出拓扑、再触发一次关停与上电。模式表在下一次枚举时按新缓存重建。接上的那一步已读到 EDID 时这一步无事可做；接上的那一步被拒（例如锁相失败）时，这一步是第二次机会。

### 接上之后的提交：VP2 不出帧时关窗口与进待机不等

接上之后系统的提交经 `SetTimingsFromVidPn` → `RkgDispCommitVidPnBody` → `RkgDispCommitPort0Mode` → `RkgDispPort0SetMode` 换模式。换模式第 1 步在进待机之前关桌面窗口，再让 VP2 进待机并等待机回执；关显示器的关图层一步与 VP 一步做同样两件事。两处等待都要 VP2 出帧：提交位 `CFG_DONE` 在帧开始时取走影子寄存器才自清，待机回执 `DSP_HOLD_VALID` 在帧结束时置位。VP2 不出帧时两处都只会等满轮询预算。

VP2 不出帧有两种情形，由纯函数 `RkgDispCalcPort0VpHalt` 判，先判待机：

| 情形 | 判据 | 结论 |
|---|---|---|
| 待机 | `DSP_CTRL` 的生效读回与软件缓存都带 bit31（`RkgDispCalcVpStandby`） | `standby` |
| 没有像素时钟 | 不在待机；`Port0PhyTouched` 为 1 且 `RkgDispHdptxResetsReleased` 为假，即本驱动写过 PHY0、复位置位着 | `no clock` |
| 其余 | 本驱动没写过 PHY0（固件点亮的样子），或复位由本驱动放开着 | `run` |

第一个口的像素时钟通常由 PHY0 的锁相环给出（固件把 dclk 源指向 PHY0）。固件把另一口的时序克隆到第一个口时不成立：开发板实测一次 4K 克隆，PHY0 的 12 项对不上任何一档参数，像素时钟输出门（`0x218` 的 bit0）为 0，VP2 仍能提交，dclk 来自 PHY0 以外的时钟 `[推断]`。接上时第一个口若是固件点亮的（本层没有点亮记录，`RkgDispVpLit` 为假；本驱动没放开过复位），读 EDID 的计划按"口关着"取 PHY0 临时锁相，收尾把 PHY0 三个复位置位。这时 VP2 的待机位没有置，却没有像素时钟。开发板实测这一拍的两行：`W disp.vop2: port 0 desktop window 6 close: cfg_done after closing the desktop window did not self clear`、`W disp.vop2: port 0 standby NOT confirmed`。

关窗口的做法由 `RkgDispCalcPort0CloseWait` 按"出不出帧 × 窗口使能位读回"定，换模式与关显示器经同一个入口 `RkgDispModePort0DeskOff`：

- 在出帧：写关窗口并等提交位自清，进待机时等待机回执。两处等待的上限是 VOP2 等待函数的轮询预算。
- 不出帧、窗口已关：一笔不写，不等。
- 不出帧、窗口开着：只写关窗口的笔，不等，恢复出帧时随下一笔提交生效。
- 不出帧时进待机只写待机位，不等回执。

换模式在第 1 步把 `Port0PhyTouched` 置 1 之前取它的值，判的是进入换模式时 PHY0 的样子。没有像素时钟的那一格第一次写一行 `I disp.mode: port 0 commit: phy0 is held in reset by the driver, vp2 has no pixel clock (phy0 touched 1, resets released 0, dsp_ctrl 0x…): desktop window … ; no cfg_done wait and no standby hold wait`（关显示器时 `commit` 换成 `power off`），之后同一原因只写 `D` 行并计数。待机的两格仍写 `the desktop window … is already closed and vp2 is in standby` 与 `vp2 is in standby … close written without waiting` 两行。关显示器的步骤行在关图层一步写 `already closed, nothing written` 或 `close written without waiting` 与原因，VP 一步写 `hold not waited: <原因>`。

### 软件模拟拔掉

`HdmiTestMask` 的 bit0 每次由 0 变 1，第一个口按拔掉读 20 s，到点自己回到真实电平。开关每 1 s 重读一次，边沿那一拍起按低读，2 s 后报告拔掉，20 s 后电平回来，再 0.5 s 报告接上；改开关到报告接上最多 21.5 s。开关在驱动启动前就是 1 时不算上升沿：`RkgDispHpdStart` 在起线程之前先读一次开关作缓存。模拟期间再来一次上升沿时从头数 20 s。

模拟只改输入端口 0 去抖的采样，处置与真拔线经过同一条路：报告拔掉与接上、清 EDID 缓存与模式表、给音频驱动发状态（拔掉时 `Flags` 为 0）。第二个口的 HPD 掩码对端口 0 仍一律原样返回。

bit0 与第二个口的 bit1 做法不同：bit1 是电平开关，置位期间一直按低读，清掉才接回；bit0 是边沿开关，到点自己接回。原因：缺省接法下第一个口接远程画面通道 Linkr，按拔掉读期间系统把桌面从它上面移走，远程画面也就没有了，接回不能依赖再改一次开关。改开关之后保持 1 或删掉都不影响这一次模拟；要再模拟一次，先删掉（或写 0）再写 1。

### 上电两次均失败后的延迟断开上报

当第一个口在显示器上电时请求模式与 1080p60 回落两次尝试均失败后，若在 `DxgkDdiSetTimingsFromVidPn` 调用栈内同步调用 `DxgkCbIndicateChildStatus` 上报断开且未清空目标 0 的 EDID 缓存与模式表，开发板实测系统不会移除目标 0 的监视器可用态（`QDC_ALL_PATHS` 中 `available=True`）。因此，上电失败的断开与模拟拔掉复用同一套清理与上报路径：

1. `RkgDispModeOffLocked` 在 `Disp->Lock` 内关停端口 0 输出的同时，调用与 `RkgDispPort0Hotplug` 共用的 `RkgDispPort0ClearCacheAndModesLocked` 清空 `Tgt[0]` 的 EDID 缓存与目标 0 模式表，置 `Port0EdidTried = 1`、`Tgt[0].Connected = 0`、`Port0LeftOff = 1`。物理显示器仍插在口上（硬件 HPD 为 1）时，`HpdDeb0.Stable` 原本即为 1，后续轮询采样不会误翻转回 1；`Port0EdidTried = 1` 阻止描述符查询与模式枚举重新访问 DDC。
2. `RkgDispHpdQueuePort0PowerDisc` 记录失败原因并置 `Port0PwrDiscPending = 1`，不在此处调用系统回调。
3. 当 `DxgkDdiSetTimingsFromVidPn`、`DxgkDdiSetPowerState` 或休眠恢复接管执行完毕（`PowerDdiInFlight` 归零）后，`RkgDispHpdKickPort0PowerDisc` 按纯函数 `RkgDispCalcPort0DiscDispatch` 唤醒热插拔线程（`Port0DiscEvent`）；线程未启动时按次动态分配并通过 `IoInitializeWorkItem(RkgDispDriverObject(), Work)` 绑定本驱动对象的系统工作项，回调入口立即反初始化并释放该专属工作项，退出时在叶级自旋锁 `Port0DiscLock` 内清 `Port0DiscWorkActive` 并置 `Port0DiscIdleEvent`，停止路径等空闲事件后再经 `Port0DiscLock` 加放锁屏障，消除工作项复用、上下文 UAF 与驱动卸载竞态。
4. `RkgDispHpdDrainPort0PowerDisc` 确认 `PowerDdiInFlight` 为 0 并留出 10 ms 收尾窗口后，在不持任何锁的 PASSIVE 上下文中调用与 `RkgDispHpdChangePort0` 共用的 `RkgDispHpdReportPort0Disconnect`：先经 `RkgDispAudioPort0Hotplug` 向音频驱动发送未连接状态，再调用 `RkgDispHpdIndicate` 上报子设备 0 断开，并在日志中输出上报来源（`hotplug` 或 `power-on failure`）、所在上下文（`hpd thread` 或 `work item`）与上报值。子设备 0 保持断开直至出现真实 HPD 边沿、`HdmiTestMask` bit0 边沿、后续 Commit 重新点亮端口 0 或重启 GPU 设备。

### 并发与加锁

- IRQL：PASSIVE。
- `RkgDispPort0Hotplug` 在锁里改缓存标志与模式表计数；读 EDID 经 `RkgDispPort0EdidRead`，它自己持 `Disp->Lock`（锁序先 `Disp->Lock` 后本口的 `DdcLock`，DDC 写缓存再拿一次 `Disp->Lock` 是同一线程重入），调用处在锁外等它。这一条路径不读 PHY0 的寄存器、不改时钟量。
- `Tgt[0].Connected` 与 `HpdPorts`：前者在 `Disp->Lock` 里写，后者由 Start 在建线程之前写、Stop 在线程退出之后清，读的一方都不拿锁。

## DSP-MON-HPD-WATCH SCDC 守护

### 触发条件

线程每 `RKG_DISP_HPD_WATCH_TICKS` 次轮询（250 ms × 4 = 1 s）守护一拍。不另起线程或定时器。

### 流程

显示器自己关掉再上电、而 HPD 电平没掉时，它那一侧的 TMDS 配置位会清零，源端却还在扰码：显示器解不出信号，第二台一直黑到下一次点亮或插拔。守护一拍分四步：

| 步 | 做什么 | 锁 |
|---|---|---|
| 取输入 | 扰码状态、是否在出图、显示器关没关、这一拍的字符率、这台是否声明 SCDC | 短暂持 `Disp->Lock`，取完放锁 |
| 读 | 经 DDC 读显示器的 `0x20`、`0x21`、`0x40`，结果与时刻记进 `Link[Port]`；本口时钟关着时跳过 | 只持本口的 `DdcLock` |
| 判与重写 | 先判读数合不合规范，再判健康；配置位丢了或没在解扰码时重写显示器的两位 | 重写持 `Disp->Lock`，先核状态与字符率没变、还在出图、显示器没关 |
| 日志 | 读成功不写行；一段连续异常只写第一次，恢复时补一行 | 不持锁 |

1. 健康判定取 `RkgDispCalcScdcWatchHealth(0x20, 0x21, 0x40)`，本模块不再比较这三个字节的任何位。
2. 该不该动、动到哪一步由 `RkgDispCalcScdcWatchStep` 给三个动作之一（跳过、只读、重写）与新连续次数。三格门判里任何一格不满足就跳过，且连续次数清零：扰码状态不是“开”、没在出图、显示器被系统关着。
3. 这台显示器的 EDID 没声明 SCDC（或缓存刚被拔掉清掉）时整拍跳过，不读也不写：高于 340 000 kHz 的模式出不了，写一位进去只会把不认 SCDC 的显示器造成误判。
4. 通道没锁（`0x40` 不齐）只记日志、不重写：重写解决不了线缆与信号完整性的问题。
5. 重写之前先核一次“状态与字符率没变、还在出图、显示器没关”：这一秒里换过模式或关掉输出的话，点亮那一路已经按新的模式写过 SCDC，守护再按旧字符率重写就是把链路改回去。
6. 第二个口一段异常里已重写 5 次仍没恢复时，下一次该重写的那一拍改做链路重建：在这一拍里持 `Disp->Lock`，按显示器电源的关停表与恢复表把第二个口关掉、再按当前模式点亮，一段最多 3 次。判据是 `RkgDispCalcScdcRelink`，三个计数也放在线程栈上的守护记录里；点不亮时向系统报目标 1 断开。阶梯的条件、上限与理由见 [HDMI 2.0 链路 › 恢复的阶梯](../../hdmi/hdmi20-tmds/design.md#恢复的阶梯)。
7. 整卡复位期间不做链路重建，见下面“整卡复位期间延后链路重建”一节。

### 整卡复位期间延后链路重建

`DxgkDdiResetFromTimeout` 的显示一段（清硬件翻转队列、关叠加窗口、关扫描光圈的窗口）整段持 `Disp->Lock`，取锁之后置 `Disp->Reset.TdrDisplayHold`；`DxgkDdiRestartFromTimeout` 的显示一段在放锁之前清它（见 [超时恢复的设计](../../../kmd/recovery/tdr/design.md)）。标记为 1 期间，守护判据要重建的那一拍改为延后：

1. 判定是纯函数 `RkgDispCalcScdcRelinkGate`，包在 `RkgDispCalcScdcRelink` 外面，输入是那个判据这一拍的结论与标记的读数，输出“重建、延后、不重建”三者之一。原判据的语义不变。
2. 延后不算一次重建：守护记录里的重建次数减回 1、重写次数回到这一拍之前的值，`Link[1].RelinkCount` 不加。下一拍照原规则重判；标记清掉之后的第一个该重写的拍就重建。
3. 延后的那一拍不动硬件，也不重写显示器的 `0x20`。每段复位第一次写一行 `I`（`scdc watch port 1: link rebuild deferred: …`），之后只计 `Disp->Reset.TdrRelinkDefers`；`RestartFromTimeout` 清标记时把这一数写进 `disp.tdr: display lock released (tdr restart)` 一行。
4. 标记先在锁外读一次：读到 1 时不写重建行、不取显示组件的引用。重建入口 `RkgDispHpdScdcRelink` 持 `Disp->Lock` 复核时再读一次：锁外读到 0 之后整卡复位可能已经取锁、置标记，这时一笔不写，回 `RKG_DISP_RELINK_DEFERRED`，计数按延后退回。
5. 只延后链路重建这一个改硬件的动作。热插拔线程的采样、去抖、读 EDID 与上报仍然进行：它们不读写窗口块与电源域。
6. 系统在复位之后不调 `RestartFromTimeout`、直接停设备时，`RkgDispStop` 在停下热插拔线程之后清标记，下一次启动不会带着它。

理由：

- 第三级同步只约束系统发起的调用，驱动自己的线程仍然运行 [推断]（[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:13-30]）。链路重建持 `Disp->Lock` 关第二个口，它是最后一个出帧的口时 `RkgDispPwrPdOffBeforeStandby` 随帧关 Cluster 域；关窗在锁外先核电源域、再读写窗口块，两者之间可被插入，读写到关着的窗口块 [推断]。持锁使两者串行。
- 两次超时恢复 DDI 之间系统撤下光圈映射、逐出主表面 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/thread-synchronization-and-tdr.md:26-33]。重建恢复表的图层一步按当前记录重开第二个口的桌面窗口，地址是复位前的主表面 [推断]。只持锁时这一次重建仍会在两次 DDI 之间发生，复位期间还要延后。

本口时钟关着时跳过这一拍：恢复或关输出途中 VP1 已经停了，控制器的 ipi 与 vidqp 时钟关着。三笔读的失败行由守护接管（带 `Info` 进 DDC 入口），入口在时钟守卫处一个高位偏移都不访问、不写 `E` 行、不计失败，返回 `STATUS_DEVICE_POWERED_OFF`；守护按 `RKG_DISP_WATCH_CLOCK_OFF` 传给那一步，结论是跳过、连续次数清零。

读的时候 HPD 低也跳过这一拍：显示器进扰码模式后会自己撤销 HPD 几百毫秒（开发板上 Pixio 约 760 ms），每秒一拍的读会落在里面。这时 DDC 入口不发总线事务、不写 `E` 行、不计失败，返回 `STATUS_DEVICE_NOT_CONNECTED`；守护按 `RKG_DISP_WATCH_HPD_LOW` 传给那一步，结论是只读、不写、连续次数不变，并写一行 `W`（`scdc watch port <n>: hpd is low, this beat is skipped: …`，一段里只写第一次）。HPD 恢复后的下一拍仍然读三项读数，丢了配置位就重写。重写的两笔写同样由守护接管失败行，写的那一刻 HPD 低时由守护写 `rewrite failed (hpd is low, scdc tmds_config not written)` 一行 `W`。完整说明见 [HDMI 2.0 链路 › HPD 脉冲期间](../../hdmi/hdmi20-tmds/design.md#HPD%20脉冲期间)；其余读写失败写 `W` 还是 `E` 见 [HDMI 2.0 链路 › 读写失败的级别](../../hdmi/hdmi20-tmds/design.md#读写失败的级别)。

零写入的口径：这一口没在扰码、没在出图、显示器被系统关着，或这台没声明 SCDC 时，守护整拍跳过，控制器、PHY 与显示器的 SCDC 一个偏移都不访问。

### 宽限期

点亮或换模式之后显示器需要时间锁住链路。开关 `ScdcGraceMs`（缺省 2000 ms，0 等于改动前的行为）给出宽限期：窗口从扰码状态进入“开”或“开”下字符率变化时起算。在窗口内读到“未解扰”时只读、不重写，每拍一行，写出剩余毫秒；配置位丢失与其它异常不受宽限期影响。

### 覆盖第一个口

同一拍也用于第一个口。第一个口的扰码状态由接管快照的像素时钟填，守护只在这一档为“开”时经 I2CM 读写显示器的 SCDC，不写控制器其它偏移、不访问源端 `SCRAMB_CONFIG0`。放行只看开关 `Port0ScdcWatch`（缺省 1）：为 0 时线程连第一个口的扰码状态都不取，一次 DDC 事务都不发。

与第二个口的门判差别只在 EDID 那一格：第二个口用这台显示器 EDID 的“声明 SCDC”拦下不认 SCDC 的显示器。第一个口在 `FirstPortModeset` 为 0 时驱动没读它的 EDID，扰码状态已是“开”就仍然读显示器的 SCDC。推断错时那台显示器不认从机 `0x54`，守护那一笔读被 NACK，采用“读不到”那一档：只读、加连续次数、不动笔重写。

### 并发与加锁

- 读三项读数时只持本口的 `DdcLock`，那一段不持 `Disp->Lock`；要重写显示器的两位时才持 `Disp->Lock`，重写入口在里面再拿 `DdcLock`。
- 锁序只有这一个方向：持 `Disp->Lock` 时可以拿 `DdcLock`，持 `DdcLock` 时不许拿 `Disp->Lock`。
- 连续异常的次数、已写过哪些原因、重写失败的去重位与恢复阶梯的三个计数都放线程栈上的一份记录里：只有线程读写，不进显示上下文，也不需要锁。
- 链路重建从复核到点亮做完整段持 `Disp->Lock`，与显示器电源请求同一口径；这一拍里线程不采 HPD，重建做完之后的下一次轮询仍然采样，Pixio 收到信号之后撤销 HPD 的短脉冲按"出图时的 HPD 脉冲"忽略。
- 整卡复位的显示一段与重启的显示一段也持 `Disp->Lock`，复位期间的标记在锁里置与清，重建入口在锁里读它。这把锁是 `KMUTEX`，复位一段无限等待：本模块持锁期间不调系统回调（上报、取放显示组件的引用都在放锁之后），只等 `DdcLock`（持它的路径不拿 `Disp->Lock`）、日志落盘与有上限的寄存器轮询。持有方清单见 [超时恢复的设计](../../../kmd/recovery/tdr/design.md)。

## DSP-MON-HPD-TEST 测试开关

### 触发条件

轮询每 1 s 重读一次 `HdmiTestMask`；第二个口每次读到 EDID 之后取一次 `EdidTestPort1`。

### 流程

1. 掩码后的电平：`RkgDispCalcHpdMasked` 只对端口 1 生效，掩码含 bit1 时返回 0；端口 0 与别的端口号一律原样返回。采样、开机播种与上电前提核对读的是同一份缓存，因此不会出现“守护以为拔了、点亮那一路以为还接着”。
2. bit9 的上升沿清一次端口 1 显示器的 `0x20`（写 0）：做不做取守护那一拍的同一份门判，再加“这台声明 SCDC”与“真实 HPD 高”两格。不写源端的 `SCRAMB_CONFIG0`：写了扰码状态就变成“关”、守护整拍跳过，清掉的两位没人补。
3. bit10 让每笔 SCDC 事务多写一行 `disp.ddc: scdc diag`，bit11 去掉软复位后的丢弃读，只供与 bit10 对照。
4. `EdidTestPort1` 的替换排在 DDC 事务全部结束、缓冲释放之后，只拿一次 `Disp->Lock` 写缓存：不加一笔总线事务、不访问任何寄存器。值没写时提前返回，一个字节不改、一行不写。
5. 受理判序是类型、长度、整份校验：长度要 128 的整数倍且不超过 512 字节；任一格不过都按没设处理，缓存不动，并写一行原因。

## DSP-MON-HPD-CONN 连接态查询

### 触发条件

诊断 Escape 0xE03 每次查询时调用。

### 流程

掩码的位 n 为 1 表示目标 n 接着显示器，与它在不在拓扑里、有没有出图无关。三个目标都算：虚拟显示器只在掩码为 0 时报告，遗漏一个时只接那一处显示器的板子会多出一台虚拟显示器。

| 位 | 取值来源 |
|---|---|
| bit0（端口 0） | 经 `RkgDispCalcPort0QueryConn` 取值：线程在采端口 0 时取 `Tgt[0].Connected`（含 bit0 的模拟拔掉）；没在采时，若端口 0 因上电两次失败已关输出断开（`Port0PwrDisc` 非 0 且 `Tgt[0].Connected` 为 0），与 `RkgDispPort0Connected` 同口径报 0，其余取查询时读到的 `SOC_STATUS1` bit16 |
| bit1（端口 1） | 线程维护的 `Tgt[1].Connected`，与子设备查询、Commit 读同一份值 |
| bit2（目标 2，Type-C 的 DP 输出） | `driver/dispout_dptgt.c` 维护的 `Tgt[2].Connected`：读完 EDID、有可用模式时为 1，断开或换模式失败时清 0；与子设备 2 的查询读同一份值。接上、断开改了它之后各发一次 CPU 事件 `RKG_CPUEV_KIND_DISPLAY_CHANGE`（与两个 HDMI 口的变化处置相同），虚拟显示器不等 2 s 轮询就重读 0xE03 |

1. 合成后只留 `PortMask` 里的口，再清掉 `HpdForceMask` 置位的口。
2. 序号是报告出的掩码变化的次数，套上 `HpdForceMask` 之后的变化也计入。掩码与序号放在一个 64 位量里：低 32 位掩码，高 32 位序号。
3. 更新只用 `InterlockedCompareExchange64`。比较交换失败说明另一个查询刚改过状态，按读回的值重新计算；掩码已相同就不再加 1。
4. 每次查询都读一次 bit16 写进日志行：端口 0 每次查询各映射 `SYS_GRF` 一页、读完就解映射。
5. `HpdForceMask` 每次查询都重读；位 n 为 1 时 0xE03 报目标 n 未连接，子设备与系统看到的显示器不变。
6. 适配器不在 D0，或这次 Escape 带 `Flags.NoAdapterSynchronization` 时不读 `SYS_GRF`（判据是 `driver/escape.c` 的 `RkgEscDispHwReadable`，与 0xE03 不读 VOP2 的判据同一层）：线程在采端口 0 时 bit0 仍然取 `Tgt[0].Connected`；没在采时没有 bit0 的输入，回上一次报出的掩码与序号，状态不改。D3 时 GRF 读数没有出处，按 VOP2 同一条处理。

## 生命周期

1. 停止事件 `HpdStopEvent` 与端口 0 延迟断开同步原语（叶级自旋锁 `Port0DiscLock`、`Port0DiscEvent`、初值为置位的 `Port0DiscIdleEvent`）均在 `RkgDispCreate` 的 `RkgLockInit` 之后一次性初始化。池分配只清零，不做这一步时线程第一次等待会往全 0 的等待表头插块。
2. `RkgDispStart` 在第二个口接线之后调 `RkgDispHpdStart`。`RkgDispHpdStart` 在进入任何无线程（`Ports == 0`）或映射/建线程失败的早退分支之前先清除 `HpdStopEvent` 与 `Port0DiscEvent` 并清 `HpdStop`，再读 `Port0Hotplug`、按 `RkgDispCalcHpdPorts` 定采哪几个口：端口 1 在 `PortMask` 里就采，端口 0 要开关为 1。一个口都不采时不映射、不建线程，但工作项模式仍可正常等待 `HpdStopEvent`。
3. Start 只读映射 `SYS_GRF` 一页，按开机电平播种去抖，端口 0 在未处于上电失败断开态时另写好连接态初值，再写 `HpdPorts`、建线程。
4. `RkgDispDestroy` 的第一件事是 `RkgDispHpdStop`：置停止标志与停止事件、等线程对象、放引用、等 `Port0DiscIdleEvent` 后经 `Port0DiscLock` 加放锁屏障确保工作项回调完全退出、解映射。先停线程与工作项再交还、解映射、放上下文：线程会访问控制器与 PHY 的窗口，也会读 `SYS_GRF` 映射。
5. 两个入口都可重复调。已起过时 Start 是空操作；没起过或已停过时 Stop 是空操作、不写日志。

## 失败处置

| 失败 | 处理 |
|---|---|
| `SYS_GRF` 映射失败 | 记 `E`，地址、“child 1 hpd frozen at 0”与“child 0 reported connected all the time”；不建线程，`HpdPorts` 留 0，StartDevice 仍成功 |
| 建线程失败 | 记 `E`，状态码与端口 1 的初始电平；`HpdPorts` 清 0，解映射 |
| 线程对象引用失败 | 置事件、用句柄等线程退出、记 `E`、解映射 |
| 接上失败 | 接上入口记原因；本模块记 `W`（原因串加 “reported disconnected”），报告断开 |
| 接上时就绪准备失败 | 复检仍缺项时写两行 `W`：`connect skipped` 行写出这一路做过的写入（门判不成立时 `no cleanup and no write`，收尾过时写明 `hdmi1_en` 清位做没做），`port 1 readiness: <缺失项…>` 行写出缺项与这一拍的来源，各项取值在 `port 1 preflight` 行；清位读回不一致时另写一行 `W` 带写前值、写入值与读回值；报告断开 |
| 通知回调不可用 | 记 `E`，写出回调与设备句柄是否为空、要报告的连接态 |
| 通知失败 | 记 `W`，写出子设备号、连接态与状态码 |
| 守护读不到三项读数 | 记 `W`（端口、三个偏移、字符率与状态、连续次数），同一原因只写第一次；DDC 那侧另按自己的原因写对象与取值 |
| 守护重写失败 | 记 `W`（原因串、`0x20` 的最后读数、字符率、失败计数），同一原因只写第一次；失败总次数只记在重写入口 |
| 链路重建点不亮 | 恢复表先回落 1080p60；回落也点不亮时已按关输出收口，守护记 `W`（第几次重建、失败的那一步、耗时）并向系统报目标 1 断开 |
| 提交里第二个口换模式全部失败 | 换模式入口关输出、记 `E` 并登记待报断开；恢复排着时由恢复的拔掉一支上报，恢复挂起或不排时由线程在登记 1 s 之后上报并记 `I`；之后点亮了的登记清掉、记 `I` |
| 链路重建次数用完 | 回到只重写；记 `W`（健康结论、三项读数、字符率、已重建次数与什么时候重新计数），一段里只写一次 |
| 整卡复位期间该重建 | 不动硬件、计数退回；记 `I`（端口、健康结论、已重建次数与重写次数），每段复位只写第一次，之后只计数，延后的拍数写在重启那一行 |
| `HdmiTestMask` 读不到 | 按缺省 0 处理；记 `W` 写状态码与“要的是 REG_DWORD”，同一个码只写第一次 |
| bit9 有上升沿但门判没过 | 一笔不写；记 `W` 写门判每一格与两个附加格的当拍取值 |
| bit9 那一笔写失败 | `disp.ddc:` 那侧写对象与取值；本模块补一行 `W` 写状态码、端口、偏移与字符率 |
| `EdidTestPort1` 不合格 | 按没设处理：缓存不动，记 `W` 写原因名、字节数与细节；同一个原因只写第一次 |
| `EdidTestPort1` 打不开或读返回失败 | 按没设处理；同一个状态码只记一次 `W`，值没写时不记 |
| 被忽略的脉冲之后的 EDID 重读失败 | 保留缓存、不报告；记 `W`（状态码与留底的字节数），同一状态码只写第一次；DDC 那侧另按自己的原因写对象与取值 |

- 接上失败后不自动重试：只在下一个 HPD 上升沿再试。要重试就拔插一次线缆，或重启 GPU 设备。
- 线程没起时连接态停在 0，系统看到第二个口没有显示器；守护也跟着没有。
- 守护不重试队列：读不到或重写失败只加计数，下一拍照同一份判据再来一次。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 线程总是起（两个口任一要采） | 开机时没接的显示器插上后也要能用 | 只在开机点亮成功时才起线程 | 维护者决定 |
| 接上入口复用设备启动的就绪准备 | 开机没接时启动核对因 HPD 低做不了收尾，固件留下的 hdmi1 接口位只有接上那一刻才知道要清；两份判据会再次分叉 | 在接上入口另写一份收尾与门判 | `driver/dispout_mode.c` 的 `RkgDispPort1Preflight` |
| 第一个口进同一条线程、同一个判据，只是拔掉要连续 8 个采样 | 判据一份；第一个口上接的是常开的采集卡，误报告拔掉会让系统把它移出拓扑 | 另起一条线程；两个方向都 2 个采样 | `driver/dispout_hpd.h` 的 `RkgDispHpdDebStepN` |
| 第一个口拔掉时不关输出 | 误报时画面不断；没有从头点亮的路径；停机交回与蓝屏画面照旧可用 | 照第二个口关链路、撤回 VP2、PHY0 复位 | `driver/dispout_mode.c` 的 `RkgDispPort0Hotplug` |
| 第一个口由固件点亮着时接上直接读 EDID，读失败也不锁相 | 固件点亮时链路时钟已开（开发板实测 `CMU_STATUS` `0x255`），DDC 只要这一路；本层没有点亮记录，按口关着锁相会改锁 PHY0、收尾置复位，固件的输出断开 | 照原判定锁相读；读失败时退回锁相 | `driver/dispout_calc.c` 的 `RkgDispCalcPort0FwRecord`、`RkgDispCalcPort0FwLit`、`RkgDispCalcPort0EdidReadPlan` |
| 第一个口关着时接上按 PHY0 临时锁相读 EDID、读完回复位 | 端口时钟关着时 I2CM 访问被拒（锁相前 `0x26a`、锁相后 `0x24a`，开发板实测），读照第二个口关着时插回的做法，不点亮、不出信号；上电要等系统重新提交，接上的这一步等不来 | 直接读（被拒）或按 1080p60 点亮再读（线上出信号、动控制器配置） | `driver/dispout_mode.c` 的 `RkgDispPort0EdidRead`、`driver/dispout_calc.c` 的 `RkgDispCalcPort0EdidReadPlan` |
| 上电成功之后缓存还空着直接补读一次 | 这时三路时钟已开，不用锁相；只更新缓存、不报子设备状态，报断开会引起再一次关停与上电 | 不补读（缓存空到下一次插拔） | `driver/dispout_mode.c` 的 `RkgDispPortPowerOn` |
| 第一个口的连接态初值取开机电平 | 不接显示器开机时系统从第一次查询起就不把主屏放在它上面 | 第一次查询恒报告连接，等线程翻转再报告断开 | `driver/dispout_hpd.c` 的 `RkgDispHpdStart` |
| 模拟拔掉按上升沿起、定时自己恢复 | 第一个口没了远程画面也没了，恢复不能靠电脑上再发命令 | 照 bit1 那样按电平保持，改回 0 才恢复 | `driver/dispout_calc.c` 的 `RkgDispCalcPort0Sample` |
| 轮询周期用等待超时 | 线程栈上没有内核定时器，退出时没有要取消的定时器 | 栈上放 `KTIMER` | 维护者决定 |
| 守护由这条线程执行、每 4 次轮询一拍 | 线程本来每 250 ms 醒一次，节拍按轮询周期计算；另起定时器或线程要多一份生命周期与停止顺序 | 新建定时器或第二条线程 | `driver/dispout_hpd.h` 的 `RKG_DISP_HPD_WATCH_TICKS` |
| 守护的一拍分两段锁：读只持 `DdcLock`，重写持 `Disp->Lock` | 读一次 DDC 传输最长可达 2 s，持 `Disp->Lock` 会把 Commit 与点亮挡在外面；重写要与换模式串行 | 一把 `Disp->Lock` 管全程 | `driver/dispout_state.h` 的 `DdcLock`（`RKG_DISP` 的 `Ddc` 子结构） |
| 整卡复位期间延后链路重建，判定包在原判据外面 | 复位期间重建会关 Cluster 域、在旧地址上重开桌面窗口；包在外面不改原判据的语义与单测 | 复位期间只持锁不延后；在原判据里加一个入参 | `driver/dispout_calc.c` 的 `RkgDispCalcScdcRelinkGate` |
| 守护的一步做成纯函数、放 `dispout_calc.c` | 主机单测传入得进这几格，接线与诊断核的是同一份判据 | 判据内联在线程里 | `driver/dispout_calc.c` 的 `RkgDispCalcScdcWatchStep` |
| 连续次数与日志去重位放线程栈上 | 只有线程读写，不进显示上下文、不加锁 | 为它们加锁或加字段 | `driver/dispout_hpd.c` 的 `RkgDispHpdScdcWatch` |
| 拔掉只清 `Tgt[1]` 的两个标志 | 与“开机时没接”逐项一致，又不影响第一个口那台远程验收通道 | 连第一个口的缓存一起清 | `driver/dispout_hpd.c` 的 `RkgDispHpdChange` |
| 报处置之后的连接态 | 系统看到的连接态与实际输出一致 | 直接报去抖结果 | `driver/dispout_hpd.c` 的 `RkgDispHpdIndicate` |
| 换模式全部失败的断开由线程在 DDI 之外上报，恢复排着时让恢复报 | 换模式入口在提交的调用栈里，项目不在时序提交与电源 DDI 的调用栈里同步上报；恢复的拔掉一支本来就会上报，线程再报一次会在拔插之间多出一条变化 | 在换模式入口里同步上报；在提交本体判失败之后登记（要改与时序提交共用的本体）；复制第一个口那套事件与工作项 | `driver/dispout_hpd.c` 的 `RkgDispHpdPort1PendingDisc`、`driver/dispout_calc.c` 的 `RkgDispCalcPort1DiscAct` |
| 接上只读 EDID、不点亮 | 主线 `dw-hdmi-qp` 检测时只读 DDC、点亮由提交决定；接上先点亮要靠空闲定时器关输出，还会引出显示器自己的 HPD 脉冲 | 接上按 1080p60 点亮再读 EDID | `driver/dispout_mode.c` 的 `RkgDispPort1Connect`、`RkgDispPort1EdidRead` |
| 第二个口的 HPD 脉冲两档：不超过 2 000 ms 回到高时重读比对，超过按拔掉 | 不看拓扑与点亮状态，换一台显示器不会落到没覆盖的一格；无参考，阈值按 Pixio 的开发板实测取 | 按拓扑、点亮与显示器电源分档过滤 | `driver/dispout_hpd.h` 的 `RkgDispCalcHpdPulseStep` |
| 被忽略的脉冲回到高之后重读一次 EDID 与缓存比对，不同按拔插处置 | 显示器用一次短拉低通知 EDID 变化；只忽略不重读时，缓存停在旧的能力上，模式表与链路判定都按旧 EDID 算 | 忽略之后不重读，等下一次插拔 | `driver/dispout_hpd.c` 的 `RkgDispHpdEdidRecheck` 与 `driver/dispout_hpd.h` 的 `RkgDispCalcHpdEdidSame` |
| 两个口共用一个计数去抖器 | 第二个口传 2/2 时与原来的两采样状态机逐拍相同（单测核对），不留两份状态与播种代码 | 每口一份状态机 | `driver/dispout_hpd.h` 的 `RkgDispHpdDebStepN` |
| 连接态只存一份（`Tgt[1].Connected`） | 子设备查询、Commit 与 0xE03 不会各记一份 | 另设 `HpdStable` 字段 | `driver/dispout.h` 的 `Tgt[]` |
| 0xE03 的掩码与序号在查询时计算 | 端口 0 没有线程，查询时总要读一次；序号只随报告出的掩码变化 | 由轮询线程写好掩码与序号 | `driver/dispout_hpd.c` 的 `RkgDispHpdQueryConn` |
| 掩码与序号放进一个 64 位量、比较交换更新 | 并发查询时序号只加一次，不用锁 | 查询时持 `Disp->Lock` | `driver/dispout_calc.c` 的 `RkgDispCalcConnStep` |
| 线程不持锁调接上、关输出 | 两个入口自己持锁，套第二把锁会重复进入同一把 KMUTEX | 线程持锁再调接上入口 | `driver/dispout_mode.c` 的 `RkgDispModeOffLocked` |
| HPD 的掩码做成纯函数、三处共用 | 采样、开机播种与上电前提核对必须看到同一个电平 | 每一处各自判一次 bit1 | `driver/dispout_calc.c` 的 `RkgDispCalcHpdMasked` |
| 掩码只管端口 1，端口 0 调用同一个函数但原样返回 | 第一个口是远程验收通道，开着掩码重启 GPU 设备也要仍然出图 | 掩码对所有口生效 | `driver/dispout_calc.c` 的 `RkgDispCalcHpdMasked` |
| bit9 的上升沿只由这条线程判 | 点亮与换模式进来时已持 `Disp->Lock`，不能在它们里面读写显示器的 SCDC | 每个读 HPD 的地方都判一次边沿 | `driver/dispout_hpd.c` 的 `RkgDispHpdRefreshTestMask` |
| bit9 清显示器 SCDC 复用守护那一拍的门判 | 按扰码状态决定动不动的地方全仓库只能有一处 | 在测试开关里自己比一遍状态 | `driver/dispout_hpd.c` 的 `RkgDispHpdTestClearSinkScdc` |
| bit9 不写源端的 `SCRAMB_CONFIG0` | 写了扰码状态就变成“关”、守护整拍跳过，清掉的两位没人补 | 两头一起清，做成一次完整的关输出 | `driver/dispout_hpd.c` 的 `RkgDispHpdTestClearSinkScdc` |
| `EdidTestPort1` 的替换放在 DDC 收尾之后、单独拿一次 `Disp->Lock` | 不加一笔总线事务、不访问寄存器，值没写时读 EDID 的路径与起点逐字节相同 | 在读 EDID 的锁段里替换，或改 DDC 的缓冲 | `driver/dispout_hpd.c` 的 `RkgDispHpdApplyEdidTest` |
