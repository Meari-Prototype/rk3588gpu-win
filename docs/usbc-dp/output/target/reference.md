# 显示目标接入的日志、诊断与开关

本文件写第三个显示目标（DP）可查的三项内容：驱动日志行、0xE03 诊断出参末尾的 DP 块与 `gpudiag disp` 的读法、注册表开关。设计与硬件事实见 [design.md](design.md) 与 [platform.md](platform.md)，DP 控制器一侧的行为见 [DP 控制器与链路训练](../controller/README.md)。

## 日志行

行首是前缀，级别 `I` 为信息、`W` 为异常但可继续、`E` 为失败。本节按前缀分组列出。

| 行 | 级别 | 含义 |
|---|---|---|
| `disp: DpPort <n> (<registry\|default>): …` | I | 启动设备时写一次。1 时报目标 2 与源 2；0 时与只有两个 HDMI 口时逐项相同。目标 2 接没接不由这个值决定 |
| `disp.dpconn: waiting for the connector interface {8E6B1C52-7A0D-4F39-B6C4-2D9E5A1F3B70}` | I | 已登记连接器驱动的设备接口到达通知，接口未出现 |
| `disp.dpconn: bound to the connector driver (interface version <n>)` | I | 打开连接器设备、取到接口表、登记了事件回调 |
| `disp.dpconn: unbound from the connector driver` | I | 目标设备被移除或停止设备，接口已释放 |
| `disp.dpconn: start failed: register interface notification (status 0x…)` | E | 登记到达通知失败，之后不会有绑定；目标 2 保持断开 |
| `disp.dpconn: bind failed: open connector device / query interface / interface table not usable / register event / register target notification (…)` | E | 绑定在哪一步失败，括号里是状态码；`interface table not usable` 的括号里是接口表的大小与版本、需要的值。目标 2 保持断开 |
| `disp.dp: dp0 window not in _CRS, target 2 stays disconnected` | I | 测试 ACPI 表的 `_CRS` 里没有 DP0 的窗口。驱动正常启动 |
| `disp.dp: dp0 window … is … bytes (resource <n>), want …: not mapped, target 2 stays disconnected` | W | 窗口存在但长度不足，写出窗口的基址、长度、资源序号与要求的长度 |
| `disp.dp: cannot map the dp0 window at …/…: target 2 stays disconnected` | W | 映射 DP0 窗口失败 |
| `disp.dp: cannot map the cru window at …/…: dp0 window … unmapped, target 2 …` | W | CRU 映射失败，DP0 窗口随即解映射 |
| `disp.dp: dp0 window mapped at …/…: dp controller attached (cru and pmu1 windows passed)` | I | 三个窗口齐，已交给 DP 控制器 |
| `disp.dp: register window too short (len 0x…, need 0x…), dp0 not usable` | E | 交入的 DP0 窗口短于控制器访问到的最后一个寄存器，之后的上电失败 |
| `disp.dp: power-on: pmu1 +0x150 = …, +0x290 = …` | I | 上电第 1 步写之前的读数 |
| `disp.dp: power-on: cru gate_con55 = …, gate_con56 = …, clksel_con117 = …` | I | 上电第 2、3 步写之后的读数 |
| `disp.dp: power-on ok (cctl = …)` | I | 上电与控制器基本设置做完 |
| `disp.dp: controller version 0x… type 0x… config1 0x… (streams <n>, pixel mode <n>)` | I | 每次上电完成基本设置后读取三个只读寄存器，记录版本与配置原值；像素模式为配置原编码 1、2、4 |
| `disp.dp: controller reports <n> streams; only stream 0 is used (VOP2 feeds DP0 from one video port)` | W | 控制器报告的流数不是 1，仍只使用流 0 |
| `disp.dp: mst capability <0x…\|--> (<mst\|sst-sideband\|sst>), mstm_ctrl <0x…\|--><处理>; this source transmits sst only` | I | DPCD 版本不低于 1.2 时写；未读或读失败显示 `--`，实际 `0xFF` 显示 `0xff`。控制字节保留写前读数；`<处理>` 为空、`, cleared to 0x00`，或带地址与状态码的 `, read failed …`、`, clear failed …`；读写失败不使检测失败 |
| `disp.dp: mstm_cap read failed (status 0x…, address 0x00021); treated as sst` | W | 读 `DP_MSTM_CAP` 失败，类别记单流；仍写能力摘要并继续检测 |
| `disp.dp: power-on failed: pd_vo0 did not come up in 10 ms (pmu1 +0x150 = …, +0x290 = …)` | E | `PD_VO0` 没有上电，写出两个 PMU1 寄存器的读数 |
| `disp.dp: power-on rejected: registers not mapped (dp … cru … pmu1 …)` | E | 窗口缺失时调上电，写出三个指针 |
| `disp.dp: power-off (dp0 in reset, clocks gated; pd_vo0 stays on)` | I | 下电。`PD_VO0` 与 VO0 根时钟不关，组合 PHY 还要写 VO0 GRF |
| `disp.dp: dpcd rev 0x…: max <通道> x <速率> (connector lanes <n>), enhanced framing …, …` | I | 能力区可用，写出 DPCD 版本、本次可用的上限与各项能力 |
| `disp.dp: dpcd 0x2210 = 0x…, vsc colorimetry <0/1>` | I | DPCD 1.3 起读能力枚举表的一个字节并定对端能否收 VSC SDP 的色度扩展：`1` 表示可以。DPCD 低于 1.3 时没有这一行 |
| `disp.dp: dpcd 0x2210 not readable (status 0x…): the sink is treated as not supporting the vsc colorimetry extension` | W | 能力枚举表读失败，按不支持色度扩展处理（不发 VSC SDP，其余不受影响） |
| `disp.dp: adapter attached, no display behind it (sink_count 0x…)` | I | 转接头后面没有显示器，按不连接处理 |
| `disp.dp: dpcd capabilities not usable (rev …, max rate code …, max lanes …)` | E | 版本为 0、速率码不认识或通道数不是 1、2、4 |
| `disp.dp: edid read: <n> bytes` | I | EDID 读完，写出缓存的字节数（按整块计，最多 512 字节） |
| `disp.dp: edid block 0 rejected (header …, checksum …, first bytes …)` | E | 块 0 的头或校验不对，一个字节都不用 |
| `disp.dp: edid extension block <n> not usable, keeping <n> bytes` | W | 扩展块不可用，只保留之前校验通过的块 |
| `disp.dp: combo phy dp power-on failed (status 0x…)` / `combo phy set-rate failed (<通道> x <速率>, status 0x…)` | E | 组合 PHY 的 DP 侧上电或设速率失败。两次调用都在连接器驱动里，状态码由它给出 |
| `disp.dp: link training rejected (powered …, caps valid …)` | E | 未上电或能力区不可用时调训练 |
| `disp.dp: link trained: <通道> x <速率> (started at <速率>), cr <n> reads, eq <n> reads, …` | I | 训练通过，写出起始速率、两阶段各读了几次与最后读到的链路状态 |
| `disp.dp: link training failed at <阶段>: …` | E | 训练失败，写出失败阶段、参数与两阶段的读数；`pixel clock … kHz does not fit` 表示上限带宽装不下这个模式 |
| `disp.dp: video enable rejected (powered …, trained …)` / `video enable rejected: timing reason <n> (…), encoding <编码> at <位深> bit` | E | 没训练通过、时序不合格或编码与位深不在表里时调开视频流，后者写出时序、原因码与线路格式 |
| `disp.dp: vsc sdp not sent: the sink does not report the vsc colorimetry extension (dpcd 0x2210 bit3, revision 0x…), so encoding <编码> at <位深> bit is sent through the msa only` | W | 要发 VSC SDP 而对端不支持色度扩展：MSA 的 VSC 位与组 1 的使能一起不置 |
| `disp.dp: video on: <宽>x<高>, clock <n> kHz, <通道> x <速率>, encoding <编码> at <位深> bit, vsc <0/1>, …` | I | 视频流打开，写出线路格式（编码 0 = RGB、1 = 4:2:2、2 = 4:4:4、3 = 4:2:0）与是否发了 VSC SDP |
| `disp.dp: audio on: i2s 2ch 16bit, aud_config1 0x…` | I | 打开视频流之后按固定格式打开了 DP0 的音频（`AUD_CONFIG1`、时间戳与音频流 SDP、组 0 的音频信息帧）；`aud_config1` 是读回值 |
| `disp.dp: audio not enabled: <原因> (edid valid …, edid … byte(s), cta …, basic audio …, status 0x…); occurrence <n>` | W | 打开视频流之后没有打开音频。`<原因>` 取 `no edid in the target 2 cache`、`the edid has no cta extension block`、`the cta block does not declare basic audio` 或 `the dp controller did not take the audio registers`；同一原因只写第一次，之后只计次 |
| `disp.dp: register 0x…: wrote 0x… with mask 0x…, read back 0x…` | W | 音频与 SDP 控制寄存器掩码写后读回不符。`SDP_REGISTER_BANK`（`0x0600` 起）按只写寄存器处理，`0x600`、`0x604` 不写这一行 |
| `disp.dp: sdp write rejected: …` / `sdp disable rejected: …` / `audio enable rejected: …` | E | 组号不在 0～2、字数组为空或控制器未上电时调音频与 SDP 的入口，一笔不写 |
| `disp.dp: output off (sink present <0/1>)` | I | 关视频流与链路；`sink present` 为 1 时把 DPCD 的 `SET_POWER` 写 D3 |
| `disp.dp: target 2 power: <来由>: no output on this target, nothing written (video stream <on\|off>, applied mode <recorded\|none>)` | I | 子设备 UID 2 的 D3 到达时目标 2 本来没有输出（没开视频流、也没有生效模式）：只记录，一个寄存器都不写 |
| `disp.dp: target 2 power: <来由>: video stream off, vp0 in standby, dsp_if_en 0x… (<dp0 enable cleared\|dp0 enable still set>), the controller keeps its power and the child stays connected` | I | 子设备 UID 2 的 D3：VP0 待机、清 DP0 使能位、关视频流与链路；控制器不下电，连接态保留（显示器没有拔） |
| `disp.dp: target 2 power: <来由>: no output to restore (connected 0/1, applied mode <recorded\|none>): the next commit lights the target` | I | 子设备 UID 2 的 D0 到达时目标 2 没有连接、或没有记着上一次的模式：不训练，等接上处置与下一次提交。显示器关闭期间的 record-only commit 只更新 `DpApplied`，这里随后仍按它恢复 |
| `disp.dp: target 2 power: <来由>: the video stream is already on (…), nothing written` | I | D0 到达时视频流已经开着、且 `DpAppliedValid` 仍为 1（例如没有经过 D3）：一笔不写；`StreamOn` = 1 而 `DpAppliedValid` = 0 是半开状态，不进入这一支 |
| `disp.dp: target 2 power: <来由>: restoring vp0, dsp_if_en dp0, cluster0 and the dp stream at … clk … khz, scan address 0x…` | I | D0 恢复按记录的同一模式整次重做点亮，先取显示组件活跃引用；扫描地址已经过了扫描记录、目标 2 表面描述与光圈页三道核对，地址为 0 时 CLUSTER0 保持关 |
| `disp.dp: target 2 power: <来由>: link retrained (<通道> x <速率>) and the video stream is back on at … clk … khz as …; vp0, dsp_if_en and the recorded window are restored` | I | D0 恢复成功：VP0 时序、DP0 接口位、记录的 CLUSTER0 窗口、链路与视频流都已按同一模式恢复 |
| `disp.dp: target 2 power: <来由>: … was not brought back (status 0x…; powered …, phy …, trained …, aux_status 0x…): the link and power cleanup follows the mode-set failure path` | E | D0 恢复失败，写出各项状态码与读数。失败收尾与换模式相同：VP0 待机、清接口位、关输出与组合 PHY、控制器下电，并报告断开；热插拔拍随后按重连预算重走完整接上 |
| `disp.dp: port 1 check (<事件>): <n> field(s) unchanged`、`disp.dp: port 1 check (<事件>): <字段> 0x<前> -> 0x<后>[, …] changed` | I／W | 目标 2 的换模式、关输出、控制器上电与下电各写一行：动作前后各读一次第二个口的关键状态，一项都没变写 I 级。有变化时写 W 级并逐个列出变化的字段（格式与各项的掩码见下面“port 1 check 一行”）。`<事件>` 取 `set mode <宽>x<高>`、`output off`、`power on`、`power off` |
| `disp.dp: target 2 output stopped for <原因>: vp0 in standby, dsp_if_en 0x… (<dp0 enable cleared\|dp0 enable still set>), video stream off, controller powered off` | I | 停止设备（`stop`）或适配器离开 D0（`adapter D3`）时目标 2 有输出或电源状态要收：按断开与关输出的顺序收尾并下电。`Powered`/`PhyOn` 半开状态也走这一支；不给显示器写 DPCD D3。四个状态都为 0 时不写寄存器，函数回 FALSE |
| `disp.dp: watch: display behind the adapter is gone (sink_count 0x…)` | I | 守护读到转接头后面的显示器不在了，按断开处置 |
| `disp.dp: watch: the link status could not be read (status 0x…; aux_status 0x… at address 0x…, result …): the link is left as it is, the next watch reads again` | W | 链路守护读 DPCD `0x0200`～`0x0205` 失败。同一次失败只在（阶段，`AUX_STATUS`）第一次出现时写；AUX 那一层另有按地址去重的失败行。链路保持原样，下一拍再读 |
| `disp.dp: watch: device service irq vector 0x…, cleared` | I | 守护读到服务中断向量，写回清除 |
| `disp.dp: watch: link lost (status … … …, <毫秒数> ms since last training), retraining` | W | 守护读到链路不再满足，写出 `0x202`～`0x204` 三个字节与距最近一次训练通过的毫秒数，重新训练；视频流保持打开。重训失败时随后按断开处置，断开原因写 `link retraining failed at <阶段> (ntstatus <状态码>)` |
| `disp.dp: aux request 0x… address 0x… len … failed: <结果> (aux_status 0x…, …)` | W | AUX 传输失败，写出请求类型、DPCD 地址、长度、结果码、`AUX_STATUS` 读数与重试次数。同一地址的同一失败只写第一次，之后只计数 |
| `disp.vidpn: target 2 mode list: <n> mode(s) from edid (<m> dp-usable), reported <r> after dedup, first <宽>x<高> clk <kHz> khz (<说明>), link max <kHz> khz (<原因>), <通道> lane(s) at <kHz> khz` | I/D | 重建目标 2 的模式表。`n` = EDID 解析出的条数；`m` = 通过 DP 判据（带宽、时序、V0PLL）的条数；`reported <r> after dedup` = 按宽高与有理数刷新率去重后报告给系统的条数；`first` = 第一条；`<说明>` 是 `the edid order`，或 `m` = 0 时 `no usable edid mode, the target stays without modes`；`link max … khz (<原因>)` = 显示器 EDID 给出的链路上限（DP 的过滤不按它判）；`<通道> lane(s) at <kHz> khz` = 本次可用的通道数与最高链路速率。每次重建都写。级别由七项签名判：`m`、`n`、`first` 的宽高与像素时钟、本次可用的通道数与最高速率；签名与上一次相同时是 `D`，不同时（含第一次、换了显示器、可用条数或首条变了、通道数或速率变了）是 `I`。行里的链路上限、`reported <r>` 与 `<原因>` 不在签名内，它们单独变化时级别不变 |
| `disp.vidpn: target 2 mode list: <n> mode(s) dropped: <原因>` | D | 表变了时按原因写丢掉的条数，原因取 `dispout_calc.h` 的 `RKG_DISP_DPMODE_*` 名表：隔行、有效区超过 4096×2304、行前肩为奇数、行同步短于 9、行后肩短于 16、链路带宽、V0PLL 给不出像素时钟。同一原因一行 |
| `disp.dp: target 2 connected: <通道> lane(s) at <kHz> khz (connector pin assignment <值>, hpd high), edid <n> byte(s) in <m> block(s), <k> of <n> mode(s) usable; child 2 is reported connected` | I | 接上处置成功：控制器已上电、DPCD 与 EDID 已读、模式表非空，目标 2 报告连接 |
| `disp.dp: target 2 disconnected: <原因> (available <0/1>, configured <0/1>, hpd <0/1>, lanes <n>, connected <0/1> -> 0): output off, child 2 is reported disconnected` | I | 断开处置：关输出与控制器、清缓存，目标 2 报告断开。`<原因>` 取比较的结论（连接器报告显示器不在了、通道数变了）或守护重训失败的阶段与状态码；连接变化写 `connected 1 -> 0` |
| `disp.dp: target 2 hpd cycled between snapshots (hpd seq <旧> -> <新>, connected <0/1>): treating it as unplug followed by replug` | W | 前后快照都表示接着而 `HpdSeq` 已增加：HPD 在两次轮询之间完成过高→低→高，或连接器状态清掉后恢复。驱动先按断开收尾，再按当前快照整次接上 |
| `disp.dp: target 2 edid cache cleared (EdidValid <0/1>, EdidLen <n>): the next connect reads it again` | I | 断开时缓存本来不空，写一行说明清掉的是多少字节；缓存本来为空时不写 |
| `disp.dp: target 2 connect failed at <阶段> (status 0x…; dpcd rev 0x…, max rate code 0x…, max lanes 0x…, sink count <n>, connector pin assignment <值>, connector lanes <n>): the target stays disconnected and is retried with the bounded hotplug backoff` | W | 接上处置的某一步失败，阶段是 `power-on`、`lane count`、`detect`、`edid read`、`edid check`、`edid parse` 或 `mode list`；控制器已关，目标不报告连接，由热插拔拍的重连预算按退避再试 |
| `disp.dp: target 2 reconnect retry <n> of 4 scheduled in <ms> ms (<initial-connect\|recovery>): the connector snapshot still reports a display, while child 2 is disconnected after a failed connect or output restore` | I | 快照没有变化但驱动连接态为 0：下一次完整接上已按 1、2、4、8 秒退避排好。`initial-connect` 是初次接上未成功；`recovery` 是已连接目标因重训、换模式或 D0 恢复失败而断开 |
| `disp.dp: target 2 reconnect retry <n> of 4 (<initial-connect\|recovery>): the connector snapshot did not change, connecting again so the os sees disconnect followed by a new connect` | I | 到点重试一次完整接上：上电、读 DPCD 与 EDID、重建模式表并报告连接；不是无声重训同一条失败链路 |
| `disp.dp: target 2 reconnect retry budget exhausted (4 of 4, <initial-connect\|recovery>): child 2 stays disconnected although the connector snapshot still reports a display; no more retries until a real unplug/replug. A successful initial connect or a recovery that reaches an applied mode would have reset this budget` | E | 同一连接世代的 4 次重连预算用完；保持断开，等真实拔出/重插。恢复段只在重新点亮（`DpAppliedValid` = 1）后清预算，避免重连成功、换模式再失败的无限循环 |
| `disp.dp: branch device without sink` | I | 转接头接着而它后面没有显示器（`RkgDpDetect` 回 `STATUS_NO_SUCH_DEVICE`，`SINK_COUNT` 为 0），按不连接处理；这个静止结论不消耗重连预算，快照事件、`HpdSeq` 世代变化或 IRQ_HPD 到达后才允许重新接上 |
| `disp.dp: irq hpd (<新增> new of <序号>; available <0/1>, configured <0/1>, hpd <0/1>, lanes <n>): recorded, the link watch handles the retrain` | I | 连接器报告的 IRQ_HPD 序号变了；这一拍只记录，读链路状态与重训归链路守护 |
| `disp.dp: v0pll <kHz> already set (…): nothing written` / `disp.dp: v0pll <kHz>: p … m … s … k …, divider …, dclk … hz (… ppm), locked in <n> us after <m> poll(s), …` | I | 换模式的第 2 步：七个寄存器与锁定位的读回已是目标值时一笔不写；写过时写出频点参数、分频、误差与等锁用时 |
| `disp.dp: v0pll: clock <kHz> is not reachable …` / `disp.dp: v0pll <kHz> did not lock in <n> us (… pll_con94 = …, mode_con0 = …): the clock is not set` | E | 像素时钟没有可用频点（一笔不写），或锁相环没在预算内锁定（`MODE_CON0` 留在慢速，写出读回）。换模式按第 2 步失败收尾 |
| `disp.vop2: target 2 light up <宽>x<高> clk <kHz> khz on vp0: port mux … -> bg_ovl_dly …, bg_dly …, polarity 0x…, cluster0 window <n> write(s), <m> write(s) in the vp group, dsp_if_en -> … (mask …), dsp_if_pol -> … (mask …)` | I | 第 3～5 步的写组已排好，接口位的值与掩码一并写出。`cluster0 window 0 write(s)` 表示这次没有扫描地址，桌面等翻页再绑 |
| `disp.vop2: target 2: vp0 cfg_done confirmed (polls … … ms, cfg_done …), <n> readback mismatch(es); vp timing, post and window on` / `disp.vop2: target 2: vp0 cfg_done TIMEOUT (…): the vp0 registers may not have taken effect` | I/W | 第一笔 `CFG_DONE`（时序、后处理与窗口）的结果。超时说明 VP0 没有取走影子寄存器；读回不符时另按偏移逐笔写 `readback mismatch` |
| `disp.vop2: target 2: dp0 interface committed (polls … … ms, cfg_done …): dsp_if_en …, dsp_if_pol … (dp0 fields only), <n> mismatch(es)` | I/W | 第二笔 `CFG_DONE`（`DSP_IF_EN` 与 `DSP_IF_POL` 的 DP0 字段）的结果。读回只比 DP0 字段；不符时另按寄存器写 `interface readback mismatch` |
| `disp.vop2: target 2: the vp0 interface write group was not issued, cfg_done 0x…` | W | 第二笔 `CFG_DONE`（接口位两笔）没有发出，写出当时的 `CFG_DONE` 读数。换模式按第 5 步失败收尾 |
| `disp.vop2: target 2: vp0 interface cfg_done TIMEOUT (polls … … ms, cfg_done 0x…): the dp0 interface bits may not have taken effect` | W | 第二笔 `CFG_DONE` 的提交位在等待预算内没有自清，DP0 的接口位可能没有生效 |
| `disp.vop2: target 2: interface readback mismatch dsp_if_en 0x…: wrote 0x…, read 0x…` / `disp.vop2: target 2: interface readback mismatch dsp_if_pol 0x…: wrote 0x…, read 0x…` | W | 第二笔 `CFG_DONE` 之后读回与写入的 DP0 字段不符，写出掩码、写入值与读回值；一个寄存器一行 |
| `disp.vop2: target 2: vp0 standby committed: …` / `disp.vop2: target 2: vp0 standby confirmed/ NOT confirmed: …` | I/W | 第 1 步与失败收尾的待机。`confirmed` 是 `DSP_HOLD_VALID` 回执，只有第 1 步（改时钟之前）等它 |
| `disp.vop2: target 2: dsp_if_en 0x… -> 0x… (dp0 enable cleared with mask 0x…, cfg_done_imd 0x… written in the same group; the video port fields and the other interfaces keep their values), cfg_done 0x…` | W | 关输出与换模式失败时清 DP0 的使能位。只动 bit0；VP0 此时已在待机、不取影子寄存器，同一笔里把 `DSP_IF_POL` 的 `CFG_DONE_IMD`（bit28）置 1，使接口位随写入立即生效 |
| `disp.vop2: target 2: dsp_if_en 0x… still has the dp0 enable set after the immediate write (mask 0x… with cfg_done_imd, dsp_if_pol 0x…): the interface keeps its enable bit` | E | 清 DP0 使能位之后读回 bit0 仍为 1，写出掩码与 `DSP_IF_POL` 读数 |
| `disp.vop2: target 2: the layer order is not the vp0 slot 0 split (ovl_layer_sel …, ovl_port_sel …): cluster0 may not be scanned on vp0` | W | 建立显示上下文时的槽划分没有生效（`DpPort` 在启动之后才改一类），CLUSTER0 的窗口可能不被 VP0 取到；写出两个寄存器 |
| `disp.vop2: target 2: cluster0 window for <宽>x<高> at … rejected: <字段> = …, needs …` | W | 第 4 步的窗口写表被拒（几何、行距、地址或 CLUSTER0 的电源域），写出字段与取值；VP0 不进点亮 |
| `disp.mode: target 2 commit: source <n> <宽>x<高> … scan address 0x…` / `… is already the active timing on vp0; no mode change` / `… has no pinned target 2 mode; target 2 keeps its output` | I | 提交本体的目标 2 动作：要换的模式与扫描地址、模式没变（不重训）、目标模式没 pin（输出保持） |
| `disp.mode: target 2 commit: <宽>x<高> clk <kHz> khz as <编码> <位深> bit recorded, no register written (timing active <0/1>, child power state <n>); the d0 power restore uses this mode and the target 2 wire record` | I | 显示器关闭（`SetTimings` Active 0）或 UID 2 在 D1/D2/D3 时的 record-only commit：只把这次模式写进 `DpApplied` 供 D0 恢复，线路格式记录取 `Tgt[2]`；不训练、不点亮，`DpAppliedValid` 与 `DpWire.Valid` 都不由这一路径置 1 |
| `disp.mode: target 2 commit: target 2 left the topology (source <n> -> none); vp0 in standby, dsp_if_en 0x… (<dp0 enable cleared\|dp0 enable still set>), video stream <on\|off> -> <on\|off>; the target stays connected` | I | 这次提交里目标 2 没有源输入：VP0 待机、清 DP0 使能位，视频流已开时再关 DP 输出（链路与 PHY），写出 `dsp_if_en` 读回与视频流的前后状态；`DpAppliedValid` 清 0。摘拓扑不是拔线，连接态保留，关输出不给显示器写 DPCD D3 |
| `disp.dp: target 2 mode set: <宽>x<高> clk <kHz> khz on vp0 (cluster0 at 0x…), link <通道> x <速率>, video on` | I | 七步全部通过：VP0 已出时序、链路已训练、视频流已开 |
| `disp.dp: target 2 mode change failed at step <n> (<原因>, status 0x…): vp0 in standby, dsp_if_en …, vp0 dsp_ctrl …, pll_con94 …, link … status … … …, connected <0/1> -> 0; the child is reported disconnected` | E | 换模式失败，`<n>` 是第 1～6 步，或第 7 步（CLUSTER0 搬口，排在步 1 与步 2 之间，阶段号 `0x17`）。收尾已做：VP0 待机、DP0 使能位清 0、DP 输出与控制器关掉（含组合 PHY 下电）、连接态清 0 并报告断开 |

### 别的模块写的、与目标 2 有关的行

| 行 | 级别 | 对目标 2 的含义 |
|---|---|---|
| `disp.mode: set timings: path <i> target 2 port 2 field target value 0x2 -> target: request rejected: the target is not one of the reported targets (reported target mask 0x3) (<n> so far)` | W | 只在开关 `DpPort` = 0 时出现：目标 2 没有报告，时序设置按已报告的目标位图拒绝这条路径。`DpPort` = 1 时位图是 `0x7`，目标 2 收下。见[时序提交新接口的参考](../../../display/topology/set-timings/reference.md#目标号的范围) |
| `disp.irq: source <s> vsync provider: <port 0\|port 1\|vp0\|… and vp0\|other scanning port (off-target report)\|synthetic dpc (no scanning port)> (targets 0x…, ready 0x…, off 0x…)` | I | 某个源的翻页确认与垂直同步取自哪里，按签名变化写。源的位图是 `0x4` 而 `ready` 没有 bit2（`DpAppliedValid` 为 0）时写 `other scanning port (off-target report)`：目标 2 不在代报集合里，这时这个源的翻页没有完成上报 |
| `disp.mpo: source <s> layer 0 present id <n> was handed over <ms> ms ago and is not reported yet; … driver record pending - (commit tag 0, published <n>) scanned 0 (wait line #<n>)` | W | 交给驱动的翻页过了很久仍没有报完成。目标 2 断开之后送到只接目标 2 的源的那一笔属于这一类 |
| `disp.flip: source <s> flip recorded, no register written, cluster0 written for target 2: port(s) 0x… off (…) … (powered off)` | I | 源只接目标 2 时每一笔翻页都经过这一支（两个 HDMI 口都不写），`cluster0 written for target 2` 表示 CLUSTER0 写了整张表；`powered off` 不表示 HDMI 口关着。只在前若干笔翻页写 |
| `vopmmu: grp0 fault: <n> page fault(s) … last iova 0x… (read access), outside every mapped interval …` | W | 总线 0（CLUSTER0、CLUSTER1、ESMART0、ESMART1）上有窗口读了未映射的地址。紧跟在目标 2 的 `light up … cluster0 … window 0 write(s)` 之后出现时，是 CLUSTER0 按收尾时留下的表取数，见 [design.md 的"收尾时 CLUSTER0 的状态"](design.md#收尾时%20CLUSTER0%20的状态) |
| `disp.color: SetTargetGamma target 2 type <t> DataSize <n>: the dp target (vp0) has no gamma or color transform table in this driver; STATUS_NOT_SUPPORTED, nothing written (reason logged once, later ones counted)` | W | 系统给目标 2 送了 Gamma 斜坡或颜色变换，驱动回 `STATUS_NOT_SUPPORTED`：VP0 没有斜坡 |
| `disp.flip: scanline not available (#<n>): target 2, the dp target is not lit (vp0 has no applied mode)` | W/D | 系统查询目标 2 的扫描行时 VP0 还没有生效的模式，驱动回 `STATUS_DEVICE_NOT_READY`；点亮之后读 VP0 的扫描行 |
| `disp.cursor: SetPointerShape declined: source <s> … target 2 feed <s> no cursor layer …: a target the source is shown on has no usable cursor layer (the dp target, target 2, never has one) …` | W | 源同时接 HDMI 口与目标 2（复制）：形状不收，回 `STATUS_UNSUCCESSFUL`，系统对这个源画软件光标，三台都有指针 |

### port 1 check 一行

目标 2 的每一次换模式（`set mode <宽>x<高>`）、关输出（`output off`、`power off`）与控制器上电（`power on`）前后，各读一次
第二个口的关键状态并比较：只比第二个口自己的寄存器与共享寄存器里属于它的字段，DP0 自己的字段（`DSP_IF_EN` 的 bit0 与
bit13:12、`DSP_IF_POL` 的 bit10:8 等）变了不算。比对的实现在 `driver/dispout_dptgt.c`（`RkgDispDpP1Snap`、
`RkgDispDpP1Check`），每项的掩码、比较与正文是纯函数（`driver/dispout_regs.h` 的 `RkgDispCalcP1CheckDiff`、
`RkgDispCalcP1CheckText`）。

| 项 | 寄存器与字段 | 为什么看它 |
|---|---|---|
| `clksel_con111` | `dclk_vop1_src` 的 mux bit15:14 与分频 bit13:9 | 第二个口的像素时钟源 |
| `clksel_con112` | `dclk_vop1` 的 mux bit10:9（2 = HDMI PHY1 的像素时钟） | 同上，第二个口从 PHY1 取点时钟 |
| `gate_con52` | bit11：`dclk_vop1_src` 的门（0 = 门开） | 门被关就没有时钟 |
| `gate_con53` | bit0：`dclk_vop1` 的门（0 = 门开） | 同上 |
| `softrst_con61` | bit2：HDMI1 控制器的 APB 复位 `SRST_P_HDMITX1` | 控制器被复位会丢配置 |
| `softrst_con72` | bit6：HDPTX PHY1 的 APB 复位 `SRST_P_HDPTX1` | PHY 被复位会丢锁定 |
| `pmu1_softrst_con03` | bit15：PHY1 的 init 复位 | 同上 |
| `pmu1_softrst_con04` | bit0：cmn、bit1：lane 复位 | 同上 |
| `phy1_grf` | HDPTX1 GRF 的 `STATUS`：`pll_lock_done` bit3、`phy_rdy` bit1 | PHY1 是否仍锁定 |
| `cmu_status` | HDMI1 控制器的时钟状态 | 三路时钟是否被关掉 |
| `vp1_dsp_ctrl` | VP1 的 `DSP_CTRL`（bit31 待机、`OUT_MODE`） | 第二个口的视频端口是否还在出帧的配置 |
| `vp1_bg_mix_ctrl` | VP1 的 `BG_MIX_CTRL` 的 bit31:24（`bg_dly`） | 背景延迟被改会让混合错位 |
| `vp1_pre_scan_htiming` | VP1 的 `PRE_SCAN_HTIMING` | 同上 |
| `dsp_if_en` | 共享：bit5（HDMI1 使能）、bit19:18（HDMI1 选哪个视频端口） | 接口位是共享寄存器 |
| `dsp_if_ctrl` | 共享：bit23:20（HDMI1 的 dclk/pixclk 分频） | 同上 |
| `ovl_ctrl` | 共享：bit31:30（层序与端口归属随哪个 VP 的帧同步生效）、bit1（VP1 的 YUV 合成位）。驱动每次改层序都先把 bit31:30 写成这一笔所在的 VP，CLUSTER0 搬家时它跟着变：只有 bit31:30 变、且同一行的 `ovl_layer_sel` 按下一行判为层序相同时不计入变化，原值并进行末的 `cluster0 moved` 括号 | 换错端口会让第二个口的层序不生效 |
| `ovl_port_sel` | 共享：VP1 的 port mux bit7:4 | 槽的归属被改会换错层 |
| `ovl_layer_sel` | 共享：第二个口的层序。按每份快照自己的 `ovl_port_sel` 求 VP1 的槽区间，按槽的次序取层号、跳过 CLUSTER0 之后比较（DP 设模式时驱动把 CLUSTER0 借给 VP0，DP 离开时还回第二个口）；整字变了而层序相同时不计入变化，前后两个寄存器的原值写在行末的括号里（`… cluster0 moved, the second port keeps its layer order`）。port mux 的编码不合格、求不出层序时，退回比槽 0 到 VP1 的 mux（含），mux 为 8（没有层）时比整个寄存器 | 同上 |
| `esmart0_ctrl` | 第二个口的桌面窗口：`REGION0_CTRL` 的 `WIN_EN` bit0 | 桌面窗口被关就没有画面 |
| `esmart0_yrgb_mst` | 同上：`REGION0_YRGB_MST` 的扫描地址 | 扫描地址被改会取错缓冲 |

- 两个 HDMI 口的 `dsp_if_en`、`dsp_if_ctrl`、`ovl_ctrl`、`ovl_port_sel`、`ovl_layer_sel` 字段互不重叠，掩码只覆盖第二个口的
  那几位（[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:409-412、:688-712]）；CRU 的位按
  [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2100-2123] 与同目录的 `rst-rk3588.c`。
- 有一项读不到时不比较，行末的括号写 `(<n> not readable)`。三种情形：窗口没有映射（`Cru` 为 NULL、DP0 窗口缺失）；
  临时映射失败；`esmart0_ctrl`、`esmart0_yrgb_mst` 两项在窗口块的电源域关着时不读（与显示诊断的读法同一条守卫）。
  HDMI1 控制器、HDPTX1 GRF 与 PMU1CRU 三页没有常驻映射，读时临时映射一页、读完解映射。
- 变化的项多到一行装不下时，装得下的逐个列出，其余记成 `<k> more`，`changed` 一定写在末尾。
- VP1 是否仍在出帧不在这一行里判：VOP2 没有行号或帧计数寄存器，`INT_RAW` 是锁存位、读它判不出进度（清它是中断服务例程
  的事）。判据用 `vp1_dsp_ctrl` 的待机位。
- 判读：没有 `W disp.dp: port 1 check` 就说明目标 2 的动作没有改动第二个口在用的任何字段；出现 `W` 行时列出的字段就是
  被改的那几项，按表查到是谁写的。开发板的切片 `DPA-OUT-TGT:linkr-keep` 按这两种前缀判读。

## 诊断字段

### 0xE03 末尾的 DP 块

出参在 `rkgpu_disp_state`（200 字节）与其余追加块之后追加这一块：起点 1120 字节、长 156 字节，整份出参 1276 字节。块表与追加规则见[诊断 Escape › reference.md](../../../kmd/diagnostics/diag-escapes/reference.md#0xE03%20末尾追加的九块)：缓冲容得下整块才写，只给 1120 字节或更少的调用方收到的字节与没有这一块时逐字节相同。

- 结构是 `driver/dispout_diagout.h` 的 `RKG_DISP_DP_STATE`，块头是 `Size` 与 `Version`（1），与其他追加块相同。
- 填充在 `driver/dispout_diag.c` 的 `RkgDispDpStateFill`（`driver/escape.c` 的块表转调）：只搬 `RKG_DP`、`RKG_DPCONN`、`Tgt[2]` 与 `RKG_DISP.DpTgt.DpStats` 的记录，不读寄存器、不发 AUX、不等待，因此不看适配器在不在 D0，也不受这次 Escape 的 `Flags` 影响。
- `0xFFFFFFFF` 只表示"读不到"：快照的八项在没有显示上下文、或热插拔线程还没有取过一次连接器快照时写它；接上、断开两个计数只在没有显示上下文时写它，有上下文时按 `DpStats` 的实际值写——没有处置就没有计数，0 是真实值。其余字段按实际值写；`FailStage` 为 0 表示还没有记录过失败（阶段号从 1 起）。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 156 |
| 4 | `Version` | 1（`RKG_DISP_DP_STATE_VERSION`） |
| 8 | `Valid` | 1 = 有显示上下文；0 时除下面几个 `0xFFFFFFFF` 的字段外都是 0 |
| 12 | `DpPort` | 归一后的 `DpPort`（0 或 1） |
| 16 | `Mapped` | 1 = DP0 的寄存器窗口已映射 |
| 20 | `Bound` | 1 = 连接器驱动的接口已绑定 |
| 24 | `Binds` | 绑定连接器接口的次数，重新绑定也计 |
| 28 | `Available` | 最近一次快照的 `Available`：1 = 连接器驱动在 D0 且组合 PHY 的寄存器已映射 |
| 32 | `DpConfigured` | 最近一次快照的 `DpConfigured`：1 = 已按某个引脚分配完成配置 |
| 36 | `PinAssignment` | 最近一次快照的 `PinAssignment`（`USBC_PIN_ASSIGNMENT_*`：0 无、3 C、4 D、5 E） |
| 40 | `DpLanes` | 最近一次快照的 DP 通道数（2 或 4） |
| 44 | `HpdHigh` | 最近一次快照的 HPD 电平 |
| 48 | `HpdSeq` | 最近一次快照的 HPD 电平变化累计次数 |
| 52 | `IrqHpdSeq` | 最近一次快照的 IRQ_HPD 累计次数 |
| 56 | `PhyFailed` | 最近一次快照的 `PhyFailed`：1 = 组合 PHY 的最近一次切换失败 |
| 60 | `Powered` | 1 = `PD_VO0`、时钟与复位已就绪、控制器已初始化 |
| 64 | `DpcdRevision` | DPCD `0x0000` 的读数（0x11、0x12、0x14 等）；0 = 没读到 |
| 68 | `MaxRate` | 本次可用的最高链路速率，kHz；0 = 未计算 |
| 72 | `MaxLanes` | 本次可用的通道数；0 = 未计算 |
| 76 | `Rate` | 当前链路速率，kHz |
| 80 | `Lanes` | 当前通道数 |
| 84 | `Trained` | 1 = 链路训练通过 |
| 88 | `StreamOn` | 1 = 视频流已打开 |
| 92 | `EdidLen` | EDID 缓存的字节数 |
| 96 | `Connected` | `Tgt[2].Connected`：报告给系统的连接态 |
| 100 | `ModeW` | 最近一次打开视频流时的有效区宽度；`StreamOn` 为 0 时为上一次的；0 = 没有时序 |
| 104 | `ModeH` | 同上，有效区高度 |
| 108 | `ModeKhz` | 同上，像素时钟，kHz |
| 112 | `Connects` | 目标 2 接上的次数（接上处置成功才计） |
| 116 | `Disconnects` | 目标 2 断开的次数（每次断开处置计一次，含重连的第一次断开） |
| 120 | `TrainOk` | 训练通过的次数（`RKG_DP.Trainings` 减 `TrainFailures`；视频流打开失败也计入） |
| 124 | `TrainFail` | 训练失败的次数（含降速后仍失败的整次训练；`RKG_DP.TrainFailures`） |
| 128 | `Retrain` | 链路守护重新训练的次数（`RKG_DP.Retrains`） |
| 132 | `AuxFail` | AUX 传输失败的次数（`RKG_DP.AuxFailures`） |
| 136 | `FailStage` | 最近一次失败的阶段号：1～8 是接上处置与守护的步骤（通道数、上电、读 DPCD、读 EDID、EDID 核对、EDID 解析、模式表、守护读状态），`0x10` 加第 1～6 步是换模式与点亮，加第 7 步是 CLUSTER0 搬口（阶段号 `0x17`，排在步 1 与步 2 之间）；0 = 没有记录过失败 |
| 140 | `FailRead` | 那个阶段失败时读到的值：通道数、`SINK_COUNT`、`AUX_STATUS`、EDID 字节数、最高链路速率，换模式时是 `DSP_IF_EN` 的读回（第 2 步是 `PLL_CON(94)`）。子设备 D0 恢复失败用与换模式第 6 步相同的阶段号，读数是 `AUX_STATUS`（`DpStats.AuxLastStatus`）；0 = 没有记录 |
| 144 | `AuxLastAddress` | 最近一次 AUX 失败的 DPCD 地址；0 = 没有失败过 |
| 148 | `AuxLastStatus` | 那次失败的 `AUX_STATUS` 读数 |
| 152 | `AuxLastResult` | 那次失败的结果码：0 成功、1 超时、2 NACK、3 DEFER、4 读到的字节数不够、5 参数不合格 |

`gpudiag disp` 要 1276 字节。出参够长时多打三行，键名是 `dp`、`dp link`、`dp counts`：

- `dp`：块头、开关、窗口与绑定，以及连接器快照的八个字段。引脚分配 0 打 `none`，3/4/5 打字母 C、D、E，其余打数值。
- `dp link`：控制器的上电状态、DPCD 版本、上限与当前链路、训练与视频流、EDID 长度、目标 2 的连接态与当前时序。DPCD 版本为 0 时打 `unread`。
- `dp counts`：接上、断开、训练成功与失败、重训、AUX 失败、最近一次失败的阶段号与读数，以及最近一次 AUX 失败的地址、状态与结果码。

出参短于 1276 字节时（没有这一块的旧驱动）三行都不打，前面几块的 `not reported` 行写出驱动实际报的字节数。连接器快照的八项在没有显示上下文、或热插拔线程还没有取过快照时打 `unread`；`Connects`、`Disconnects` 只在没有显示上下文时打 `unread`，有上下文时按数值打（没有处置过就是 0）。其余字段按数值打。

## 开关

本模块只有一个开关，位于服务键 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 下。

| 值名 | 类型 | 缺省 | 读的时机 | 作用 |
|---|---|---|---|---|
| `DpPort` | `REG_DWORD` | 1 | 显示上下文建立（`RkgDispCreate`），与其余显示开关一起读一次，改后要重启 GPU 设备 | 非 0 时 `PortMask` 置 bit2（`RKG_DISP_TGT_BIT_DP`），源数报 3，子设备表加 UID 2；0 时与没有第三个目标时逐项相同：两个源、两个目标、子设备 UID 0 与 1 |

- 值名与缺省在 `driver/dispout.h`（`RKG_DISP_REG_DP_PORT`、`RKG_DISP_DEF_DP_PORT`），结果缓存在 `RKG_DISP.DpPort`。
- 非 0 的值都按 1 处理。读不到（没有这个值、类型不对、键打不开）时按缺省记，类型不对时另写一行 `disp: Parameters\DpPort read failed (0x…; want a REG_DWORD): using the default 1`。
- 启动日志写一行 `disp: DpPort <取值> (<registry|default>): …`，括号里是来源，`default` 表示注册表没写。
- 开关只决定报不报目标 2，不决定它的连接态：开关为 1 而连接器驱动不在时目标 2 仍然报告给系统、连接态为断开；开关为 0 时目标 2 与源 2 不从 VidPn 报出来。
- `GpuDisplay` 为 0 时不读注册表，`DpPort` 按缺省 1 记，但显示上下文不建立，目标 2 也不报。
