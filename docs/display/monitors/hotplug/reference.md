# 热插拔的参考

本文件写入口、注册表开关、测试开关、日志行与上报对象。

## 入口

| 入口 | 原型位置 | 说明 |
|---|---|---|
| `RkgDispHpdStart` | `driver/dispout_mode_k.h` 的 `dispout_hpd.c` 一节 | 读 `Port0Hotplug`、映射 `SYS_GRF`、播种去抖、写第一个口连接态初值、建线程；PASSIVE，重复调是空操作 |
| `RkgDispHpdStop` | 同上 | 置停止事件、等线程退出、解映射，`HpdPorts` 清 0；PASSIVE，重复调是空操作 |
| `RkgDispHpdDebStepN` | `driver/dispout_hpd.h` | 两个口共用的计数去抖：翻到 1、翻到 0 各要几个连续采样由入参给，小于 2 按 2（第二个口 2/2，第一个口 2/8）；返回 -1 = 无变化，否则返回新稳定态；纯函数 |
| `RkgDispCalcHpdPulseStep` | `driver/dispout_hpd.h` 的脉冲一节 | 第二个口一个稳定态变化或压着的一段怎么处置：压着、忽略并重读比对、拔掉、接上、先拔掉再接上；纯函数 |
| `RkgDispCalcPort1DiscAct` | `driver/dispout_calc_decls.h`（取值在 `driver/dispout_hpd.h` 的待报断开一节） | 第二个口换模式全部失败之后登记的断开这一拍怎么处置：没有登记、等、清掉不报、上报；纯函数 |
| `RkgDispPort0Connected` | `driver/dispout_mode_k.h` 的 `dispout_hpd.c` 一节 | 子设备 0 报告给系统的连接态（经 `RkgDispCalcPort0Reported`）；不拿锁，任意 IRQL |
| `RkgDispPort0Hotplug` | `driver/dispout_mode_k.h` 的 `dispout_mode.c` 一节 | 第一个口翻转之后的处置：清 EDID 缓存与模式表计数，接上时重读 EDID，写 `Tgt[0].Connected`；不写寄存器，不读 PHY0。实现在 `driver/dispout_mode.c`；PASSIVE，调用方不得持锁 |
| `RkgDispCalcHpdPorts` | `driver/dispout_hpd.h` | 线程采哪几个口（位同 `PortMask`），返回 0 不起线程；纯函数 |
| `RkgDispCalcHpdLevel` | 同上 | `SOC_STATUS1` 整字取一个口的 HPD 电平（端口 0 = bit16、端口 1 = bit24）；纯函数 |
| `RkgDispCalcPort0Reported` | 同上 | 子设备 0 报什么：没在采端口 0 时恒 1，在采时取 `Tgt[0].Connected`；纯函数 |
| `RkgDispCalcPort0Sample` | 同上 | 输入端口 0 去抖的采样：模拟拔掉的剩余拍数非 0 时返回 0 并减一，否则返回真实电平；上升沿从 80 拍重新数；纯函数 |
| `RkgDispCalcPort0HpdSteps` | 同上 | 翻转之后做哪几步（清缓存、清模式表计数、重读 EDID 的位或）；纯函数 |
| `RkgDispCalcPort0ClockAlt` | 同上 | 一个像素时钟的 1000/1001 一档（四舍五入到 kHz），取第一个口快照时的候选之一；纯函数 |
| `RkgDispHpdQueryConn` | `driver/dispout_mode_k.h` 的 `dispout_hpd.c` 一节 | 0xE03 查询时调，给出连接掩码与序号；PASSIVE，不拿锁 |
| `RkgDispCalcConnMask` | `driver/dispout_calc_decls.h` | 端口 0 的 HPD 与 `Tgt[1].Connected` 合成掩码，只留 `PortMask` 里的口，再清掉强制位 |
| `RkgDispCalcConnStep` | 同上 | 序号的一步：掩码变了返回 1 并给出序号加 1 的新状态，调用方据此做比较交换 |
| `RkgDispCalcConnSeqOf` | 同上 | 取共享状态里的序号（高 32 位） |
| `RkgDispCalcScdcWatchStep` | `driver/dispout_hpd.h` 的守护一节 | 守护一拍执行哪一步：扰码状态、是否在出图、显示器关没关、健康判定、在不在宽限期内、连续次数进，给出跳过、只读、重写与新的连续次数；纯函数 |
| `RkgDispCalcScdcWatchHealth` | 同上 | 三个读数换成健康结论；先判读数合不合规范 |
| `RkgDispCalcScdcGraceStart` | 同上 | 宽限期的起算：扰码状态进入“开”或“开”下字符率变了才返回 1 |
| `RkgDispCalcScdcGraceActive` | 同上 | 这一拍在不在宽限期内：开关为 0、没起过窗口或到点返回 0 |
| `RkgDispCalcHpdEdidSame` | 同上 | 被忽略的脉冲之后两份 EDID 的逐字节比对：相同返回 1，不同给出第一个不同字节的位置与两边的值；长度不同而公共前缀相同时短侧返回“没有字节”；纯函数 |
| `RkgDispHpdTestMask` | `driver/dispout_mode_k.h` 的 `dispout_hpd.c` 一节 | 取测试开关 `HdmiTestMask` 当前值的入口：采样、开机播种与上电前提核对读同一份；PASSIVE |
| `RkgDispHpdApplyEdidTest` | 同上 | 第二个口读到 EDID 之后按 `EdidTestPort1` 顶掉 `Tgt[1]` 的缓存；由 `driver/dispout_ddc.c` 的读收尾调，PASSIVE，调用方不得持锁 |
| `RkgDispCalcHpdMasked` | `driver/dispout_hpd.h` 的测试开关一节 | HPD 电平进、掩码后的电平出：端口 1 且掩码有 bit1 时返回 0，其余一律原样返回；纯函数 |
| `RkgDispCalcTestBitRising` | 同上 | 开关里某一位的上升沿：旧值这一位 0、新值 1 才返回 1；纯函数 |
| `RkgDispCalcEdidTestAccept` | 同上 | `EdidTestPort1` 那份字节的受理判据：类型、长度、校验三格按序回答，返回四个结论之一；纯函数 |

- `RkgDispHpdStart` 的入口条件是 `Disp` 非空、`GpuDisplay` 为 1、`PortMask` 非 0，且 `RkgDispCalcHpdPorts` 给出的口不为空。
- 起停调用点：`RkgDispStart` 末尾、`RkgDispDestroy` 开头。
- 线程内部的处置函数不对其他模块开放。`RkgDispHpdScdcWatch` 只在轮询循环里每 `RKG_DISP_HPD_WATCH_TICKS` 次轮询调一次。
- 守护用的三个入口不属于本模块：读显示器的 SCDC 经 `driver/dispout_ddc.c` 的 `RkgDispDdcScdcReadEx`，重写经 `driver/dispout_hdmiqp.c` 的 `RkgDispHdmiQpScdcRestore`，这台显示器有没有声明 SCDC 经 `driver/dispout_mode.c` 的 `RkgDispModeLinkInfo`。

## 开关

| 开关 | 取值 | 缺省 | 生效 | 影响 |
|---|---|---|---|---|
| `GpuDisplay` | 0 / 1 | 1 | 启动设备时 | 0 时没有显示上下文，本模块全部入口不执行 |
| `Hdmi1Port` | 0 / 1 | 1 | 启动设备时 | 0 时 `PortMask` 不含 bit1，不采第二个口；`Port0Hotplug` 也为 0 时不起线程 |
| `Port0Hotplug` | 0 / 1（非 0 按 1） | 1 | 启动设备时 | 1 = 线程也采第一个口，拔插报告给系统、接上时重读 EDID、开机没接时报告断开；0 = 第一个口恒报告连接、不采样 |
| `Port0ScdcWatch` | 0 / 1 | 1 | 启动设备时 | 0 时第一个口的 SCDC 守护整拍跳过，一次 DDC 事务都不发 |
| `ScdcGraceMs` | 毫秒 | 2000 | 启动设备时 | 点亮或换模式后的宽限期；0 等于改动前的行为 |
| `HpdForceMask` | 位掩码：bit0 端口 0，bit1 端口 1，bit2 目标 2（Type-C 的 DP 输出） | 0 | 每次 0xE03 查询时重读 | 置位的目标在 0xE03 里报告未连接；子设备与系统看到的显示器不变。3 只盖两个 HDMI 口，7 连 DP 一起盖 |
| `HdmiTestMask` | 位掩码：bit0 的上升沿模拟第一个口拔掉 20 s，bit1 端口 1 的 HPD 按低读，bit9 的上升沿清一次端口 1 显示器的 SCDC，bit10 输出 SCDC 诊断行，bit11 去掉丢弃读 | 0 | 线程每 1 s 重读一次；起线程之前先读一次作缓存 | 见下面“测试开关”一节 |
| `EdidTestPort1` | `REG_BINARY`，128～512 字节的整块数 | 没写（按没设处理） | 第二个口每次读到 EDID 之后取一次 | 用这里那份 EDID 顶掉 `Tgt[1]` 的缓存，只动第二个口 |

- 改 `Port0Hotplug`、`Port0ScdcWatch`、`ScdcGraceMs` 之后要重启 GPU 设备才生效。
- `HdmiTestMask` 起作用的是 bit0、bit1、bit9、bit10、bit11；`HpdForceMask` bit2 以上的位不起作用。
- `Hdmi1Port` 为 0 且 `Port0Hotplug` 为 0 时没有轮询线程，不访问 `SYS_GRF`；0xE03 查询仍读端口 0 的 HPD。

## 测试开关

`HdmiTestMask` 与 `EdidTestPort1` 合起来让板上不插拔线缆、不按面板键也能完成“插拔”“显示器重新上电”“换一台 EDID 不同的显示器”与“开机时没接”四条路径。判据都是 `driver/dispout_calc.c` 的纯函数，与守护、上电前提核对共用。

| 开关位 | 行为 | 不做什么 |
|---|---|---|
| `HdmiTestMask` bit0 | 每次由 0 变 1，第一个口按拔掉读 20 s，到点自己回到真实电平：2 s 后报告拔掉，20.5 s 后报告接上。改开关到报告接上最多 21.5 s。只在 `Port0Hotplug` 非 0 时起作用。处置与真拔线相同，包括给音频驱动发第一个口的状态（拔掉时 `Flags` 为 0）。到点自己接回的原因见 [design.md › 软件模拟拔掉](design.md#软件模拟拔掉) | 不写任何寄存器，不关第一个口的输出；开关留在 1 不会再触发（驱动启动前就是 1 也不算上升沿），要再模拟一次先写 0、等 1 s 以上再写 1 |
| `HdmiTestMask` bit1 | 端口 1 的 HPD 读成低：采样、开机播种与上电前提核对三处都经 `RkgDispCalcHpdMasked` 取同一个电平，因此稳定态翻成“断开”、关输出、清缓存、报告断开这一串采用的就是驱动自己的插拔路径；设回 0 之后采用接上那一路 | 不改端口 0 的读数，不写任何寄存器，也不伪造 HPD 中断 |
| `HdmiTestMask` bit9 | 每次由 0 变 1 清一次端口 1 显示器的 SCDC `0x20`（写 0），模拟显示器重新上电而 HPD 没掉；做不做取守护那一拍的同一份门判，再加“这台声明 SCDC”与“真实 HPD 高”两格 | 不写源端的 `SCRAMB_CONFIG0`；不按位保持清（旧值已经是 1 时不再清） |
| `HdmiTestMask` bit10 | 每笔 SCDC 事务多写一行 `disp.ddc: scdc diag`，列出丢弃读与真正那一笔的 `0xF4`、完成位、轮询次数与 `RDDATA` | 不改任何一笔寄存器访问，只在丢弃读那一笔多读两次 `RDDATA` |
| `HdmiTestMask` bit11 | 去掉软复位后的丢弃读，复现改动前的读法，只供与 bit10 一起对照 | 不改其它访问 |
| `EdidTestPort1` | 第二个口读到 EDID 之后（不论那一次读成功与否）用这里那份顶掉 `Tgt[1]` 的缓存：目标 1 的模式表、链路上限与是否声明 SCDC 都按替换后的字节计算 | 只动 `Tgt[1]`；不加一笔 DDC 事务、不动任何寄存器；值没写时一个字节不改、一行不写 |

- 两个开关都不设时，本模块的寄存器与 DDC 事务序列与没有它们时逐笔相同。
- bit0 不经 `RkgDispCalcHpdMasked`：那个掩码对端口 0 仍一律原样返回，第一个口只认 bit0 的上升沿与 20 s 倒数。

### 板上模拟第一个口拔掉

1. 写开关（`HdmiTestMask` 原来是 0 时）：

   ```
   Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters -Name HdmiTestMask -Type DWord -Value 1
   ```

   结果：1 s 内出 `HdmiTestMask 0x0 -> 0x1 …` 与 `HdmiTestMask 0x0 -> 0x1: port 0 reads as unplugged for 20000 ms …`；约 2 s 后出 `hdmi0 status change: … -> connected 0 (child 0, hpd read as low by HdmiTestMask bit0)` 与 `child 0 reported disconnected …`。

2. 等 25 s。结果：`the simulated port 0 unplug is over`、`hdmi0 status change: … -> connected 1 (child 0)`、`port 0 connected: edid re-read (<direct/phy lock>) status 0x00000000, <N> byte(s) cached …`、`child 0 reported connected …`，随后系统提交模式。

3. 写回 0。结果：`HdmiTestMask 0x1 -> 0x0 …` 一行，没有别的动作。

> 注意：第 1 步之后不用再发命令，第一个口在 21.5 s 内自己恢复。ssh 断开时等 30 s 再连。

## 结论行

驱动在接上、提交与换模式之后一帧之内为每个口写一行结论。格式固定为下面两种之一，判据只读这一行与 `gpudiag ports`
读回的同一组字段，不解析整份日志去推断：

```text
port <号>: ready in <毫秒> ms (receiver <接收端名>, preferred <宽>x<高>@<赫兹>, committed <宽>x<高>@<赫兹>, scan ok)
port <号>: not ready: <步骤> <原因> (receiver <接收端名>, preferred ..., committed ..., scan ok|scan not ok|not connected)
```

- 对象是口，编号是目标号（0 = 第一个口，1 = 第二个口）。`<步骤>` 取 `connect`（接上与读 EDID）、`apply`（提交与
  换模式）、`bind`（绑图层与扫描地址）之一。没有 EDID 时接收端写 `unknown`，首选模式写 `none`；没有点亮时生效模式
  写 `none`。
- 接收端名与首选模式取解析后的 EDID（`0xFC` 描述符与首选时序）；生效模式取 `Port0Applied` / `Port1Applied`；扫描
  一栏按本口当前是否在出帧判（第一个口 `RkgDispPort0NotScanning`，第二个口 `RkgDispVpLit` 的 VP 状态）。
- 写下这一行的时机：提交结束（两个 HDMI 口各一行，用时从进入提交算起）、第二个口接上（停在 `apply`，原因
  `connected, waiting for the os commit` 或 `the edid read failed`）、第一个口接上（同一口径）、第二个口补绑桌面
  窗口（成功写一行就绪；失败停在 `bind`，原因 `no scan address yet (…)` 或 `the scan address is from before the
  tdr reset (…)`）、提交在 `Apply` 之前失败（停在 `apply`，原因 `commit failed: <失败的一步> (0x<状态码>)`，只写本次
  涉及的 HDMI 口）。拔掉不写结论行。
- 同一组字段与最近一次结论的时刻经 Escape 0xE0E 随时读回（[诊断 Escape](../../../kmd/diagnostics/diag-escapes/reference.md)
  的 0xE0E 一节），`gpudiag ports` 打印每口的就绪或停在的步骤、用时、接收端名、首选与生效模式、扫描与连接状态、
  结论距查询时刻的毫秒数，以及硬件翻转队列的合计。字段见共享头 `rk3588gpu_wddm.h` 的 §16g。
- 组装是纯函数 `RkgDispCalcReadyLine`（`driver/dispout_calc.c`），主机单测 D72 用开发板两个口的提交行原值逐字
  核对。日志前缀是 `disp.port:`。

## 日志行 `disp.hpd:`

| 日志行 | 含义 |
|---|---|
| `Port0Hotplug <0/1> (registry/default): …` | 起线程之前读到的开关值与来源 |
| `poll thread started (sys_grf+0x384 every 250 ms: port 1 bit24 initial hpd <-1/0/1>, port 0 bit16 initial hpd <-1/0/1>, debounce 8/2 samples to unplug/plug port 0; soc_status1 0x<原值>)` | 线程已起。两个 `initial hpd` 是播种用的开机电平，-1 表示这个口不采 |
| `hdmi0 status change: soc_status1 0x<原值> -> connected <0/1> (child 0[, hpd read as low by HdmiTestMask bit0])` | 第一个口去抖后的稳定态翻转；括号里多一句表示这次翻到 0 是模拟的 |
| `child 0 reported disconnected (port 0 output kept, the os moves the desktop to the other displays)` / `child 0 reported connected (port 0 output kept, the os commit applies the mode)` | 第一个口报告给系统之后的一行 |
| `disp.mode: port 0 disconnected: edid cache cleared (Tgt[0].EdidValid <0/1>, EdidLen <字节数>), target 0 mode list emptied (<n> mode(s)); no register written, port 0 keeps its output …` | 第一个口拔掉的处置：括号里是清掉之前的值 |
| `disp.mode: port 0 connected: edid re-read (<direct/phy lock/refused/no sink>[: <原因>]) status 0x<状态码>, <N> byte(s) cached (was <N>, valid <0/1>); target 0 mode list rebuilt from it at the next enumeration[ (no edid: only the takeover mode is reported)]; <phy0 phase-locked for the read and back in reset, vp2 timing and controller config untouched/no register written>` | 第一个口接上的处置：重读 EDID 的结果。读成功为 `I`；读失败、被拒或 `no sink`（热插拔刚去抖为高、读时又为低，属异常）为 `W`。末段在计划为 `phy lock` 时是前一种，其余是 `no register written` |
| `disp.mode: port 0 connected: edid not read (FirstPortModeset 0: …)` | `FirstPortModeset` 为 0：不读第一个口的 EDID |
| `HdmiTestMask 0x<旧> -> 0x<新>: port 0 reads as unplugged for 20000 ms (real hpd <0/1>), then follows its real hpd again without another switch change` | bit0 的上升沿，模拟拔掉开始 |
| `HdmiTestMask bit0: the simulated port 0 unplug is over, port 0 follows its real hpd (<0/1>) again` | 20 s 到点 |
| `hdmi1 status change: soc_status1 0x<原值> -> connected <0/1> (child 1)` | 第二个口去抖后的稳定态翻转 |
| `port 1 connect: edid <N> byte(s) read (port <lit/off>), connection recorded; the os commit lights the port` | `I`。接上入口只读 EDID、记连接态并上报，点亮由系统随后的提交做 |
| `port 1 connect failed (<原因>): hpd is high but child 1 is reported disconnected` | HPD 为高但点亮失败 |
| `port 1 connected while the port is off (PortPowerOff <值>): edid <N> byte(s) read before the report, connection recorded, no light up until D0 or a commit` | 口关着时插回：上报之前已读到 EDID，只记连接态，不点亮 |
| `port 1 connected while the port is off (PortPowerOff <值>): the edid read before the report failed (<失败的一步>, status 0x<状态码>, up to 4 tries per block): connection recorded without an edid, no light up until D0 or a commit` | `W`。口关着时插回而 EDID 没读到：照旧记连接态并上报，系统按通用显示器处理。失败的一步是 `port 1 is not off`、`port 1 preflight missing`、`grf iomux failed`、`tx_on failed`、`phy pll failed`、`cmu_status not readable`、`link clock off`、`edid read failed` 之一 |

口关着时读 EDID 的过程另有 `disp.mode:` 的几行：

| 日志行 | 含义 |
|---|---|
| `port 1 edid while off: tx_on set, phy1 pll locked at <码率> khz, cmu_status 0x<值> (linkqp clock on after <N> poll(s)); reading the edid with no vp1 timing and no controller config` | PHY1 已锁相、链路时钟已开，接下来读 EDID。正常取值 `cmu_status 0x0000024a` |
| `port 1 edid while off: <结果> (status 0x<状态码>, edid <N> byte(s), valid <0/1>); phy1 back in reset, tx_on restored` | 读完并已撤回。结果是 `edid read ok` 或失败的一步 |
| `port 1 edid while off: refused, the port is not off (vp1 lit <0/1>, prepared <0/1>, phy1 resets released <0/1>); no register written` | `W`。口不是关着的，不读 |
| `port 1 edid while off: refused, preflight did not report ready (values in the preflight line above); no register written` | `W`。上电前提有缺项，不读；缺项见上一行 `port 1 preflight` |
| `port 1 edid while off: phy1 pll locked at <码率> khz but cmu_status 0x<值> (read <0/1>) has the linkqp clock off after <N> poll(s) of 5 ms; no ddc access` | `W`。锁相后链路时钟仍关着，不访问 I2CM |
| `port 0 edid read: no sink on port 0 (soc_status1 0x<原值>, hpd bit16 0), the edid is not read; plan <direct/phy lock> skipped, no register written, handled as no edid (first time; later ones are only counted)` | `I`。第一个口读 EDID 之前热插拔为低：不读、一笔不写，调用方按没有 EDID 处置。每次启动只写第一次，之后只计数 |
| `port 0 restore (stop): edid cache was empty, re-read before write back (<direct/phy lock/refused/no sink>): status 0x<状态码>, edid <N> byte(s) valid <0/1>[, reason: <原因>]` | 停止设备写回快照前的补读。`no sink` 时为 `I`（`status 0xc000009d`，原因 `no sink on port 0 (hpd is low)`）；读成功为 `I`；读失败或被拒为 `W` |
| `port 0 restore (<入口>): the display on port 0 changed (<原因名>): snapshot edid <N> byte(s) 0x<指纹>, current edid <N> byte(s) 0x<指纹> (…); write-back clock <kHz> khz, current pixel clock <kHz> khz; disposition: <处置>` | `W`。写回前判出第一个口的显示器换过。参考指纹与现在的指纹都为 0（第一个口一直空着）时不算换过，不写这一行；原因名 `there was no edid at the snapshot` 只在取快照之后才接上（现在有 EDID）时出现 |
| `child 1 reported disconnected (port 1 output off)` | 拔掉：关输出之后报告断开 |
| `child 1 reported disconnected <N> ms after the port 1 mode change and every retry failed (port 1 off, Tgt[1].Connected 0, hpd high; no commit-fail recovery is armed or running for port 1, RecoverHold 0x<位图>); child 1 is reported connected again when port 1 is unplugged and plugged` | `I`。提交里第二个口换模式全部失败之后登记的断开，由线程在登记满 1 s、没有恢复排着或正在按拔掉读时上报；`RecoverHold` 写当时挂起的口 |
| `port 1: the queued disconnect of child 1 is dropped after <N> ms: Tgt[1].Connected is 1 again (a later commit lit port 1, or a connect was reported)` | `I`。登记之后第二个口又点亮了，或已经报过接上：清掉登记，不上报 |
| `disp.hdmi: port <N> link: hpd is low, the sink scdc is left as is (pixel <kHz> khz, char rate <kHz> khz, scramb_config0 last wrote 0x<值>, state <off/on/unknown>; failures on this port <n>, one line per reason)` | `I`。拔线时关链路：源端扰码已关，显示器声明了 SCDC 而真实 HPD 为低（显示器已拔下或正在拔下），不写显示器的 SCDC（0x20）。这是正常处置，不计入失败次数；同一个口只写第一次。HPD 为高而 SCDC 读写失败的行（`scdc tmds_config clear failed` 等）仍是 `E` |
| `DxgkCbIndicateChildStatus(child 1, connected <0/1>) failed 0x<状态码>` | 通知失败 |
| `cannot report child 1 connected <0/1>: DxgkCbIndicateChildStatus is NULL/is set, device handle is NULL/is set` | 回调或设备句柄不可用，没发通知 |
| `poll thread stopped (<n> notification(s) total)` | 停设备时线程已退出 |
| `cannot map sys_grf 0x<基址> (page, read only): child 1 hpd frozen at 0, child 0 reported connected all the time` | 映射失败，没起线程 |
| `PsCreateSystemThread failed 0x<状态码>: child 1 hpd frozen at <-1/0/1>, child 0 reported connected all the time (soc_status1 0x<原值>)` | 建线程失败，已解映射 |
| `ObReferenceObjectByHandle(thread) failed 0x<状态码>: …` | 拿线程对象引用失败 |
| `escape 0xE03 connected mask 0x<旧> -> 0x<新>, seq <n> (port 0 hpd <0/1>, soc_status1 0x<原值>, port 0 bit from <Tgt[0].Connected/hpd> <0/1>; Tgt[1].Connected <0/1>; Tgt[2].Connected <0/1>; PortMask 0x<m>; HpdForceMask 0x<f>)` | 0xE03 报告出的掩码变了 |
| `HpdForceMask 0x<旧> -> 0x<新> (registry/default): escape 0xE03 reports the ports in the mask as not connected; child devices are unchanged` | 查询时读到的开关值变了 |
| `Parameters\HpdForceMask not readable (0x<状态码>; want a REG_DWORD): using 0` | 开关读取失败，按 0；同一个状态码只记一次 |
| `escape 0xE03: cannot map sys_grf 0x<基址> (page, read only): port 0 reported connected without reading its hpd` | 查询时映射失败，端口 0 按连接报 |
| `port 1 edid cache cleared (Tgt[1].EdidValid <0/1>, EdidLen <字节数>): target 1 now behaves as if nothing was connected at boot, the mode list falls back to 1080p60` | 拔掉：清掉 `Tgt[1]` 的 EDID 缓存 |
| `port 1 hpd pulse <N> ms ignored (at most 2000 ms): no output change, no edid clear, no report; the edid is read again and compared; further pulses are counted only` | 低电平不超过 2 000 ms 的脉冲：整段忽略、不报告，随后重读 EDID 与缓存比对；第一次写一行，之后只计数 |
| `port 1: the edid re-read after the ignored <N> ms pulse is identical to the cache (<字节数> byte(s)): no report, the output and the connection are kept` | 被忽略的脉冲回到高之后重读 EDID，与缓存逐字节相同 |
| `port 1: the edid re-read after the ignored <N> ms pulse differs from the cache at byte <位置> (cached 0x<值>, read 0x<值>;<字节数> byte(s) cached, <字节数> byte(s) read): …` | 重读与缓存不同：新 EDID 已换进缓存，按一次拔插处理（报断开、报接上）；一边在这个位置没有字节时写成 `<一侧> has no byte there` |
| `child 1 reported disconnected (the edid changed during an ignored pulse)` | EDID 变化的断开报告，紧随差异行；之后一行接上报告 |
| `port 1: the edid re-read after the ignored <N> ms pulse failed (status 0x<状态码>): the cache is kept (edid valid <0/1>, <字节数> byte(s)), nothing reported` | 重读失败：保留缓存、不报告；同一状态码只写第一次 |
| `port 1: no edid re-read after the ignored <N> ms pulse: port 1 is not lit (the hdmi1 clocks are off, no ddc is issued); the cache is kept …` | 口没点着：时钟关着，不发 DDC；同一原因只写第一次 |
| `port 1: no edid re-read after the ignored <N> ms pulse: the cache is empty (edid valid 0, 0 byte(s)), nothing to compare; the next connect reads it` | 缓存为空：没有可比对的那一份；同一原因只写第一次 |
| `scdc watch port <N>: sink is not descrambling yet, <剩余> of <宽限> ms of grace left (…)` | 宽限期内读到“未解扰”：只读、不重写，每拍一行 |
| `scdc watch port <N>: <健康结论> (…) -> rewrite the sink tmds config` | 守护要重写显示器两位 |
| `scdc watch port 1: <健康结论> (…) -> link rebuild deferred (gpu reset in progress)` | 一段异常的第一行恰好落在整卡复位期间、判据要重建的那一拍：这一拍不重建，紧跟下面的 `link rebuild deferred` 行 |
| `scdc watch port <N>: <健康结论> (…) -> read only` | 异常但不重写（通道没锁等） |
| `scdc watch port <N>: cannot read the sink scdc (0x20, 0x21, 0x40; …): offset 0x.. count 0x1 failed: <原因>, …` | 三项读数没读全；读不到就不动笔。宽限期内写 `W`；宽限期外同一口同一原因的第一次压到下一拍开头再写，这一拍之间 HPD 变低过（线缆正在拔）写 `I`，否则写 `E` |
| `scdc watch port <N>: healthy again after <n> beat(s) (…, rewrites <n>, link rebuilds <n>)` | 一段连续异常之后第一次读到健康 |
| `scdc watch port <N>: rewrite failed (<原因串>): offset 0x20 value 0x..: <DDC 的原因>, …` | 重写没成功；级别规则同 `cannot read` 那一行 |
| `scdc watch port 1: still <健康结论> after <n> rewrite(s) (…) -> link rebuild <i> of 3: …` | 重写 5 次仍没恢复，这一拍改做链路重建；随后是 `disp.power:` 的关停与恢复各步 |
| `scdc watch port 1: link rebuild <i> of 3 done in <ms> ms: …` / `… lit port 1 at … instead (…)` / `… failed at <步> after <ms> ms: …` / `… stopped: the port 1 off sequence failed (…)` | 重建的结果：按原模式点亮、回落 1080p60、点不亮并报断开、关停表没走完 |
| `scdc watch port 1: still <健康结论> after 3 link rebuild(s) (…): the rebuild limit is reached, …` | 这一段的重建次数用完，回到只重写；一段里只写一次 |
| `scdc watch port 1: link rebuild deferred: a gpu reset is in progress (ResetFromTimeout took the display, RestartFromTimeout has not released it: TdrDisplayHold 1) and the sink is still <健康结论>; this beat writes nothing and is not counted (link rebuilds <i> of 3, rewrites <n>), the next beat decides again (…)` | `I`。整卡复位期间判据要重建的那一拍：一笔不写，计数退回这一拍之前；每段复位只写第一次，之后的拍只计数 |
| `disp.tdr: display lock taken (tdr reset): the hotplug thread does not rebuild a link until RestartFromTimeout (TdrDisplayHold 1)` | `I`。`ResetFromTimeout` 的显示一段取得 `Disp->Lock`、置上复位期间的标记（行前缀是 `disp.tdr:`，记在这里是因为它管链路重建） |
| `disp.tdr: display lock released (tdr restart): TdrDisplayHold <0/1> -> 0, <n> link rebuild beat(s) were deferred during the reset; …` | `I`。`RestartFromTimeout` 的显示一段清标记、放锁；`<n>` 是这段复位里延后的拍数 |
| `disp.tdr: TdrDisplayHold cleared by the device stop (no RestartFromTimeout after the reset), <n> link rebuild beat(s) were deferred` | `I`。复位之后系统没调 `RestartFromTimeout`、直接停设备；只在标记置着时写 |
| `HdmiTestMask 0x<旧> -> 0x<新> (registry/default): bit0's 0->1 edge … bit1 … bit9 …` | 线程每秒重读时取值变了 |
| `Parameters\HdmiTestMask not readable (0x<状态码>; want a REG_DWORD): using 0 (<n> read failure(s) so far)` | 开关读取失败，按 0 |
| `HdmiTestMask 0x<旧> -> 0x<新>: cleared the sink scdc once (…)` / `…: no scdc clear (…)` / `…: the scdc clear failed (…)` | bit9 的上升沿：写了、门判拦下、写失败三种 |
| `EdidTestPort1 replaced target 1's edid: <N> byte(s) from the registry, vendor <三字母>, product 0x<型号> (…)` | 替换生效 |
| `Parameters\EdidTestPort1 ignored (<原因名>; <细节>): <N> byte(s), target 1 keeps the edid it read (…)` | 那份字节被拒 |
| `Parameters\EdidTestPort1 not readable (read status 0x<状态码>; …)` | 值打不开或读返回失败；值没写时一行都不写 |
| `EdidTestPort1 not checked: cannot allocate the registry buffer (<N> bytes): …` | 缓冲没分到，这一次不查这个开关 |

- 轮询本身不写日志：250 ms 一行会刷满日志环。只在稳定态翻转、失败与起停时写。
- 守护每秒读成功时也不写日志；重写成功不出单独一行，只以异常行尾的 `-> rewrite the sink tmds config` 和恢复行里的 `rewrites <n>` 体现。链路重建每次都写一行起因与一行结果：一段最多 3 次，不会刷满日志。
- 第一个口的守护行按端口号打印（`scdc watch port 0:`）。Linkr 的快照不高于 340 MHz，扰码状态为“关”，这一拍整拍跳过，`port 0` 的守护日志一条都不出现。
- 0xE03 查询本身不写日志，只在掩码或开关值变化时各写一行。

## 上报的对象

- 子设备 UID 1 = 第二个口 = 目标 1；UID 0 = 第一个口 = 目标 0。
- 连接态与 `QueryChildStatus`、`CommitVidPn` 的目标连接判定、诊断 Escape 的连接位同源。UID 0 经 `RkgDispCalcPort0Reported`：`Port0Hotplug` 为 0 或线程没起时恒连接。第一个口按断开报时推荐拓扑回“无推荐”。
- 诊断 Escape 0xE03 的 `ConnectedMask`（偏移 16）与 `ConnectedSeq`（偏移 20）由 `RkgDispHpdQueryConn` 填。位与 `PortMask` 相同：bit0 端口 0，bit1 端口 1。
- `gpudiag disp` 打一行 `connected  port0 port1 (mask 0x00000003), seq <n>`，没有连接时写 `none`。

## 上报的两种模型

| 项 | 内容 |
|---|---|
| 入口 | `RkgDispHpdIndicate`（`driver/dispout.h` 的纯函数内核侧一节，实现在 `dispout_hpd.c`），签名与调用方不变 |
| 选哪一种 | 开关 `ConnChange`：非 0 且 `SetTimings` 挂着时（缺省）走连接变化模型，汇口入队并调 `DxgkCbIndicateConnectorChange`；否则调 `DxgkCbIndicateChildStatus` |
| 生效 | 驱动加载时（`DriverEntry` 定 DDI 表），改后要重载驱动 |
| 日志 | 连接变化那一侧是 `disp.cchg:` 前缀的行（入队、取走、探测控制、拒绝）；子设备状态那一侧与改动前相同，`disp.hpd:` 与 `disp.child:` 的 `reported` 行 |
| 细节 | 队列、锁、两个接口与日志全表见[连接变化](../connector-change/README.md)、[它的设计](../connector-change/design.md)与[参考](../connector-change/reference.md) |

- 两条路不会同时活跃：接口挂着时汇口不再调 `DxgkCbIndicateChildStatus`，否则同一次插拔会在系统侧出现两条变化。
- 系统经 `DxgkDdiDisplayDetectControl` 要求轮询时，本模块的线程提前醒一拍立刻采样，`HpdPollEvent` 是它的第四个等待对象。
