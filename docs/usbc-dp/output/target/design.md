# 显示目标接入的设计

本文件写 DP 输出作为 GPU 内核驱动第三个显示目标的接入方式：视频端口绑定、子设备与开关、与连接器驱动的事件、模式表、换模式顺序、扫描与中断、蓝屏画面与停机交回、与两个 HDMI 目标的共存规则，以及设计选择。

## 概述

| 项 | 取值 |
|---|---|
| 目标号、子设备 UID | 2 |
| 视频输出类型 | `D3DKMDT_VOT_DISPLAYPORT_EXTERNAL`，热插拔感知为可中断（`HpdAwarenessInterruptible`） |
| VidPn 源 | 源数由 2 增到 3：源 0、1 与目标 0、1 任意配对，源 2 只连目标 2 |
| 视频端口 | VP0 |
| 桌面窗口 | CLUSTER0 |
| 像素时钟 | V0PLL → `dclk_vop0_src` → `dclk_vop0` |
| 输出接口 | DP0，经组合 PHY0 与 USB-C 口 |
| 开关 | 注册表 `DpPort`：1（缺省）报告目标 2；0 不报告。启动设备时读 |
- 本模块在现有显示上下文（`RKG_DISP`）上扩展：`RKG_DISP_SRC_COUNT` 与 `RKG_DISP_TGT_COUNT` 由 2 改为 3，`PortMask` 增加 bit2，`RkgDispCounts` 按 `PortMask` 报告源数与子设备数。
- 目标 2 不是物理口：以目标号为下标访问按口号定长的数组（HDMI、PHY、DDC、链路、光标、Gamma、桌面窗口等）之前，先用 `RkgDispCalcTgtIsHdmiPort` 判它是不是两个 HDMI 口之一，不是时跳过。
- 叠加平面的局部数组只按两个 HDMI 源定长（`RKG_DISP_MPO_SRC_COUNT`）：以源号为下标访问这些数组之前，先按 `RKG_DISP_MPO_SRC_COUNT` 判源号；源 2（DP）没有叠加平面，核对与多平面翻页的入口对它的单平面（层 0）仍然放行，多于一个平面按没有叠加平面拒绝。
- 0xE03 诊断出参的布局冻结：末尾各块里按源定长的数组用固定 2 项的 `RKG_DISP_DIAG_SRCS`，按口号定长的数组保持 `RKG_DISP_PORT_COUNT` 项，`rkgpu_disp_state` 与 `rkgpu_disp_link` 不改。原因见[诊断查询](../../../kmd/diagnostics/diag-escapes/reference.md#0xE03%20末尾追加的九块)。
- 连接器驱动没有安装或没有启动时，目标 2 仍报告给系统，连接状态为断开。

## DPA-OUT-TGT-CHILD 子设备与连接状态

- `QueryChildRelations`：`PortMask` 含 bit2 时报告 UID 2，接口类型 `D3DKMDT_VOT_DISPLAYPORT_EXTERNAL`，热插拔感知 `HpdAwarenessInterruptible`；前两个 UID 照旧报 `D3DKMDT_VOT_HDMI`。
- `QueryChildStatus`：UID 2 取 `Tgt[2].Connected`，在接上处置接进来之前恒为 0。
- `QueryDeviceDescriptor`：UID 2 从 `Tgt[2].Edid` 缓存按偏移复制；缓存为空时返回 `STATUS_MONITOR_NO_DESCRIPTOR`。
- `Tgt[2].Connected` 为 1 的条件：连接器接口状态 `DpConfigured` 与 `HpdHigh` 都为 1；DPCD 能力区读取成功；对端是转接头时 `SINK_COUNT` 大于 0；模式表不为空。
- 子设备电源：UID 2 记 `Tgt[2].PowerState`，再走目标 2 自己的关开（`RkgDispDpPowerRequest`）。D3 先让 VP0 待机、清 `DSP_IF_EN` 的 DP0 使能位，再关视频流与链路（`RkgDpOutputOff`）；控制器保持上电，连接态保留（显示器没有拔）。D0 在目标 2 仍连接且记着上一次的模式时按这份模式整次重做点亮：像素时钟、VP0 时序、`DSP_IF_EN` 的 DP0 位、CLUSTER0 窗口、链路训练与视频流。扫描地址只取输入目标 2 的源仍记着扫描、能命中目标 2 表面描述且按该表面记录的分配宽高计算整面长度、光圈首页/末页未撤成哑页的地址；复位关窗标记为 OLD 时不取。取不到或核对失败时仍恢复时序、链路与背景，但不写 CLUSTER0，窗口保持关，等下一笔翻页；绝不把失效 IOVA 写进扫描寄存器。整张 CLUSTER0 表带着源的可见状态写：源隐藏时地址与几何仍写入、使能位为 0，下一次置可见只需打开使能位。D0 恢复失败走 `RkgDispDpSetMode` 的同一收尾：VP0 待机、清接口位、关输出与组合 PHY、控制器下电，并上报断开；只有这次恢复新取过显示组件活跃引用（`RKG_DISP_PWR_ENSURE_TAKE`）时才在这里配对释放，引用已被复位、提交或其他出帧口持有时不能提前放。热插拔拍随后按上一节的重连预算重走完整接上。
- 目标 2 没有两个 HDMI 口那样的关停位：`PortPowerOff`、`PowerWant` 与 `PortResumeRetry` 仍按口号定长（`RKG_DISP_PORT_COUNT` 项）；`PowerTimingActive` 与代报计数 `OffReports` 按目标数定长，显示上下文建立时三个目标都初始化成 Active 1。D3 之后"目标 2 关着"由 `Tgt[2].PowerState`（D 状态）、`DpAppliedValid` = 0 与 `Dp.StreamOn` = 0 共同表现；就绪位图（`RkgDispReadyMask`）的 bit2 取自 `DpAppliedValid`，关停位图（`RkgDispIrqPowerOffMask`）只含两个 HDMI 口，目标 2 经"在拓扑里而未就绪"进代报集合。
- 显示器电源对提交的约束与 HDMI 相同：`PowerTimingActive[2]` 为 0（`SetTimings` 已把目标 2 关进非 Active）或 UID 2 的电源态明确是 D1/D2/D3 时，`RkgDispCommitDpMode` 只更新待恢复记录，不训练、不点亮、不写任何寄存器（纯函数 `RkgDispCalcDpCommitRecordOnly`）。它把这次目标模式写进 `RKG_DISP.DpTgt.DpApplied` 供 D0 恢复整次重做；线路格式记录已由提交 pending 记录写进 `Tgt[2]`。`DpAppliedValid` 只表示硬件已点亮，记录路径不置 1；`DpWire.Valid` 也表示硬件当前输出，记录路径同样不置 1。这样显示器关闭或子设备 D3 期间的无关 commit 不会把 VP0、CLUSTER0 与 DP 链路重新点亮。
- 时序设置入口的电源循环把三个目标的 `Active` 位都接进电源路径：两个 HDMI 口走 `RkgDispPortPowerRequest`，目标 2 走 `RkgDispDpPowerRequest`；目标 2 的关停状态用 `DpAppliedValid` = 0 对账。

## 开关与报告的数

- 开关 `DpPort`（REG_DWORD，缺省 1）：1 时 `PortMask` 置 bit2（`RKG_DISP_TGT_BIT_DP`），源数报 3（`RkgDispCalcSourceCount`），子设备表加 UID 2（`RkgDispCalcChildTable`）；0 时与没有第三个目标时逐项相同。`RkgDispCreate` 读一次，启动日志写取值与来源。
- 目标 2 的连接态与开关无关：开关为 0 时目标 2 不从 VidPn 报出来；开关为 1 而连接器驱动不在时目标 2 仍然报出、连接态为断开。
- VidPn：目标 2 可用要同时满足"报出来"（`PortMask` 含 bit2）与"接上"（`Tgt[2].Connected` 非 0），判据是纯函数 `RkgDispCalcDpTargetState`。不满足时目标 2 的模式集为空（`RkgDispTargetModeTable` 返回 0 条）、含目标 2 的路径在 `IsSupportedVidPn` 里判不支持，两处各写一行原因，同一原因只写一次。源 2 只能连目标 2（`RkgDispCalcPathAllowed`），复制与交叉连接在推荐拓扑与提交路径接进来时才放开。

## DPA-OUT-TGT-HPD 热插拔

### 事件的接收

1. GPU 内核驱动启动设备时登记连接器驱动接口的到达通知（见[连接器驱动的设计](../../typec/connector/design.md#DPA-TC-CONN-IF%20与%20GPU%20内核驱动的接口)）。`RkgDispStart` 在 `PortMask` 含 bit2 时调 `RkgDpConnStart`，窗口含本驱动的驱动对象（`DriverEntry` 经 `RkgDispSetDriverObject` 登记）与唤醒事件；`RkgDispStop` 在线程退出之后调 `RkgDpConnStop`，先注销通知再解绑。
2. 接口到达后先打开连接器设备并立即登记目标设备的移除通知，再查询接口、登记事件回调。目标通知必须排在两个锁外慢操作之前：否则这段时间里到达的`QUERY_REMOVE`或意外移除对绑定不可见，接口表与文件对象可能发布到已经走远的设备上。事件回调仅置内核事件（`RKG_DISP.DpTgt.DpWakeEvent`，通知型），唤醒现有的热插拔线程；绑定与解绑也置它一次，接口晚到时线程的第一拍就能取到状态。绑定本身是`RKG_DPCONN`里的一代生命周期：`Binding`与`BindSeq`盖住打开设备、登记目标通知、查询接口与登记回调的锁外窗口，`QUERY_REMOVE`、`REMOVE_COMPLETE`与`Stop`即使在`Bound`仍是 0 时到达也让代数前进；发布前重新核对`Started/Bound/BindSeq`，过期的一律按相反顺序收尾（事件回调、接口引用、目标通知、文件对象）。符号链接名在打开设备前就记入`RKG_DPCONN`，因此登记后、发布前到达的取消移除也能排入重绑；取消移除后的重绑不会在`Stop`之后发布。
3. 热插拔线程等两个事件：停止事件（数组第一个，两者同时置位时先返回它）与唤醒事件。每次醒来（事件或 250 ms 轮询）调一次 `RkgDpConnQueryState`，与前一次的快照比较；唤醒事件只让这一拍提前开始，状态以快照为准。

### 比对的判据

比较是纯函数 `RkgDispCalcDpEvent`（`driver/dispout_hpd.h`），入参是本模块自己的七字段视图 `RKG_DISP_DP_SNAP`（`Available`、`DpConfigured`、`PinAssignment`、`DpLanes`、`HpdHigh`、`HpdSeq`、`IrqHpdSeq`，取自快照同名项）。`HpdSeq` 不参与边沿事件比较；前后快照都表示接着而它已变化时，另按一次隐藏的拔出/插回处置。结论按下面的次序取第一个成立的一档：

| 次序 | 条件 | 结论 |
|---|---|---|
| 1 | `Available`、`DpConfigured`、`HpdHigh` 任一由 1 变 0；或上一次接着而这一次不再接着 | 断开 |
| 2 | 两边都已配置而 `DpLanes` 不同 | 重接（先按断开、再按接上处置） |
| 3 | `HpdHigh` 由 0 变 1；或 `DpConfigured` 由 0 变 1 而 HPD 已经为高；且这一份快照表示接着显示器 | 接上 |
| 4 | `IrqHpdSeq` 与上一次不同（按无符号差值判，`0xFFFFFFFF` → 0 也算增加） | 记下 IRQ_HPD |
| 5 | 其余 | 无 |

- "接着显示器"要求连接器可用、DP 已配置、HPD 为高、通道数为 2 或 4、引脚分配是 C、D 或 E。其它引脚分配（`Invalid`、A、B、F 与 UFP 的几档）不判接上：组合 PHY 没有切到 DP 时 AUX 发不出去。`DpConfigured` 为 0 时无论引脚分配是什么都不判接上。
- 断开优先于重接与 IRQ_HPD：HPD 与通道数同时变化时先报断开，回到高之后的那一拍再报接上。

### 处置

| 变化 | 处置 |
|---|---|
| `HpdHigh` 0 → 1（或 `DpConfigured` 0 → 1 且 HPD 为高） | DP 控制器上电、组合 PHY 上电、读 DPCD 与 EDID、建模式表；`Tgt[2].Connected` 置 1；`DxgkCbIndicateChildStatus` 报告连接 |
| `HpdHigh` 1 → 0；`DpConfigured` 1 → 0；`Available` 1 → 0 | VP0 待机、清 `DSP_IF_EN` bit0；关视频流与链路；清 EDID 缓存与模式表；`Tgt[2].Connected` 清 0；报告断开 |
| `DpLanes` 改变（引脚分配在 C、E 与 D 之间切换） | 按拔出处理后再按接上处理：通道数决定模式表 |
| `IrqHpdSeq` 增加 | 交给 DP 控制器的链路守护：这一拍立即读一次链路状态，必要时重训 |

- 接上按 `RkgDpPowerOn` → `RkgDpDetect(DpLanes)` → `RkgDpReadEdid` → 按实读块数夹取块 0 的扩展块数（`RkgDispEdidClampExtCount`，与 DDC 读缓存共用）→ 校验与解析（与两个 HDMI 口同一组上限，缓存 512 字节）→ `RkgDispCalcDpModesEx`（与上报给系统的模式表同一组线路格式规则：EDID 的位深与编码、对端 VSC 色度扩展能力、三个开关与本次链路）的次序。模式表非空时，EDID 字节、解析结果、模式列表 `EdidModes`/`EdidModeCount`、过滤后的模式表与 `Connected` 在同一把锁里写进 `Tgt[2]`，模式枚举按这份列表建目标 2 的模式集。模式表为空时不报告连接：DP 的带宽与时钟都是接上时才知道的量，不回落 1080p60。
- 转接头后面没有显示器（`RkgDpDetect` 返回 `STATUS_NO_SUCH_DEVICE`）时按"不连接"处理，只写 `disp.dp: branch device without sink` 一行、按关输出的次序关掉组合 PHY 后关 DP 控制器，不写接上失败行。这个静止结论不消耗重连预算：线程把它记在 `RKG_DISP_DP_WATCH.NoSink`，不再按退避反复打扰一条已经确认没有显示器的转接链路；快照事件、`HpdSeq` 世代变化或 IRQ_HPD 到达时推翻它，之后才允许重新接上。下游显示器插到转接头后面时 HPD 电平可以已经是高，因此重复高被连接器计成 IRQ_HPD 也必须推翻这个结论。
- 任一步失败：写一行原因（阶段、状态码、DPCD 前三个字节、`SinkCount`、连接器的引脚分配与通道数）、先 `RkgDpOutputOff` 关掉视频流/发送与组合 PHY（清 `PhyOn`）再 `RkgDpPowerOff`、不报告连接。快照可能因此保持"接着显示器"而不再产生接上边沿；热插拔线程改用重连预算补齐恢复，不每拍重试。
- 重连预算是纯状态机 `RkgDispCalcDpRetryStep`（`driver/dispout_hpd.h`），状态放在热插拔线程栈上的 `RKG_DISP_DP_WATCH.Retry`：快照仍表示接着而 `Tgt[2].Connected` 为 0 时，按 1、2、4、8 秒的退避最多重连 4 次。到点按同一份接上处置重新上电、读 DPCD 与 EDID、重建模式表并报告连接，因此系统看到的是清楚的断开之后再一次连接，不是无声重训。同一个预算覆盖初次接上失败、链路守护重训失败、换模式失败与子设备 D0 恢复失败：这些路径都已先报告断开，剩下的缺口相同。初次接上成功立即清预算；已连接目标的恢复要等重新点亮（`DpAppliedValid` = 1）才清，只重新报告 connect 不清，避免"重连成功 → 换模式再失败 → 再重连"无限循环。真实断开或通道数重插立即清预算；前后快照都表示接着而 `HpdSeq` 已变化时，驱动先按断开收尾再按当前快照整次接上（纯函数 `RkgDispCalcDpHiddenReconnect`），并清重连预算——连接器接口明确说明这个计数只增，驱动因此能认出两次轮询之间完成的短拔出/插回。4 次用完时写一行原因并保持断开，等真实拔出/重插。
- 断开时只有 HPD 仍为高、连接器可用且 DP 已配置才给显示器写 DPCD 的 D3（`RkgDpOutputOff` 的 `SinkPresent`）；其余情形不发 AUX。
- 拔出后清 EDID 缓存，原因与第二个口相同：换显示器后不能沿用上一台的模式表，见[热插拔的设计](../../../display/monitors/hotplug/design.md#拔掉清%20EDID%20缓存)。
- 不做去抖：HPD 来自 PD 消息，PD 一侧已经去抖 [推断]。
- 线程不持 `Disp->Lock` 调 DP 控制器的 AUX 与读 EDID；仅在改连接状态与模式表时短暂持锁。一整拍（查询、接上、断开、重连与链路守护）都持目标 2 的操作锁`Dp->OpLock`，与换模式、子设备电源、停止输出和拓扑摘除串行；锁序固定`DpOpLock → Disp->Lock → Dp->Lock → Dp->AuxLock`，连接器绑定的`Conn->Lock`只是叶子锁。
- 连接器解绑也进同一把`Dp->OpLock`一次：先在`Conn->Lock`内清`Bound/File/Device`使新接口调用立即失败，放锁后取得`OpLock`、清`Dp->Conn`并失效`Powered/PhyOn/Trained/StreamOn/CapsValid/EdidLen`这一组状态，随后才等接口 rundown 归零并释放接口。这样训练、接上/断开或系统 AUX 要么整次做完，要么在解绑之后从新状态开始；解绑等待时不再持`Conn->Lock`，也不在`OpLock`下反取`Conn->Lock`，PnP 回调里没有反向锁序。

#### 链路守护

- 热插拔线程的同一拍在处置快照之后按 `RKG_DISP_DP_WATCH` 判一次要不要调 `RkgDpWatch`（纯函数 `RkgDispCalcDpWatchDue`，`driver/dispout_calc.c`）：链路训练通过后每 1 s 一次；`IrqHpdSeq` 与上一次守护看到的序号不同（按无符号差值判，`0xFFFFFFFF` → 0 也算增加）时立即一次。守护记录归线程所有（线程栈上），进线程时取一次初值；接上并训练通过后的第一拍就会读一次状态。
- `RkgDpWatch` 读 DPCD `0x0200`～`0x0205`：`SINK_COUNT` 变为 0 时回 `SinkGone`，线程按断开处置（与热插拔的断开同一份收尾：停 VP0、关输出与控制器、清缓存、报告断开）；服务中断向量非 0 时写回清除；时钟恢复、通道均衡或通道间对齐不再满足时重新训练。它内部的重训不关视频流；重训成功时本模块不动 VP0 与接口位。
- 重训失败时不再把目标留在"已连接、没有视频流"：守护按控制器带回的失败阶段与状态码走同一份断开收尾，断开原因写 `link retraining failed at <阶段> (ntstatus <状态码>)`，报告断开后由系统重新枚举。参考实现只写警告、没有恢复路径；这里的分支选择与依据见 [DP 控制器与链路训练](../controller/design.md#DPA-OUT-CTRL-WATCH%20IRQ_HPD%20与链路守护)。
- AUX 读链路状态失败不是重训失败：链路保持原样，下一拍按 1 s 的节拍再读；失败按 `RKG_DISP_DPFAIL_WATCH` 记进诊断块，AUX 那一层按地址去重写失败行，本模块只在（阶段，读数）变化时补一行。
- 原因：系统的 Type-C 通知里没有 IRQ_HPD，每秒一次的读保证链路丢失后最迟 1 s 内重训；代价是链路训练通过期间每秒一次 6 字节的 AUX 读（[DP 控制器与链路训练](../controller/design.md#DPA-OUT-CTRL-WATCH%20IRQ_HPD%20与链路守护)）。

## DPA-OUT-TGT-MODE 模式表

目标 2 的模式表与两个 HDMI 目标用同一套解析、排序、去重与挑选的纯函数（[VidPn 与模式枚举](../../../display/topology/vidpn/design.md)），过滤条件换成 DP 的。上报给系统的线路格式位由 `RkgDispCalcDpWireFormat` 按 DP 的规则逐编码算，不再沿用 HDMI 的 `RkgDispVidpnWireFormat`：

- 位深上限：开关 `DeepColor` 为 0 时 8 位，否则取 EDID 1.4 的数字输入位深（未定义或模拟输入时按 8 位，声明的 6 位也按 8 位：本驱动只报 8 位与 10 位，6 位的面板收 8 位是常态）。
- 编码集合：RGB 恒在；YCbCr 4:4:4 与 4:2:2 取 EDID 1.4 特性字节的位或 CTA 头的对应位；4:2:0 要这条模式的 VIC 在 Y420CMDB 或 Y420VDB 里。
- 4:2:0 另要求对端支持 VSC SDP 的色度扩展（`RkgDispCalcVscOk` 的结论）且开关 `SetTimings` 非 0。
- 只支持 4:2:0 的模式（VIC 在 Y420VDB 里）不报其他编码。
- 带宽：像素时钟 × 每像素位数不超过"可用通道数 × 最高速率 × 8"。每像素位数取参考的输出格式表：RGB 与 4:4:4 的 8 位 24、10 位 30；4:2:2 的 8 位 16、10 位 20；4:2:0 的 8 位 12、10 位 15。
- 视频端口给得出 dclk 且 V0PLL 有频点（见下表）。

八种编码与位深的组合按参考的输出格式表从高优先级的次序逐条判：RGB 10、RGB 8、4:4:4 10、4:4:4 8、4:2:2 10、4:2:2 8、4:2:0 10、4:2:0 8。

模式保留的条件（`RkgDispCalcDpModeOkEx`，`VIC` 取自这条模式）：

| 条件 | 规则 |
|---|---|
| 隔行 | 丢弃。EDID 解析已丢掉隔行的详细时序与 VIC，这一条与下面几条同在判据里，供以后别的模式来源使用 |
| 视频端口 | 有效区不超过 4096×2304 |
| DP 时序 | 行前肩为偶数，行同步不小于 9 像素，行后肩不小于 16 像素；不满足的模式丢弃，不修改时序 |
| 视频端口给不出 dclk | 按像素时钟算 dclk 与两个分频（`RkgDispCalcDpDclk`）：dclk 取"像素时钟 ÷ 4"的 4、2、1 倍中不超过 600 MHz 的最大者，4:2:0 的除数换成 8（取满 4 倍时 dclk 是像素时钟的一半）；V0PLL 只取 `rk3588_pll_rates` 的 72 个频点（`clk-rk3588.c` 的 `rk3588_pll_rates`），`dclk_vop0_src` 用 1～128 的整数分频；输出不超过 600 MHz、相对误差不超过 0.5%。取误差最小者，误差相同时取分频小者，再相同取表里靠前者。像素时钟超过 600 000 kHz 的模式，dclk 退到一倍（像素时钟的一半），按这个 dclk 判，不再一律判不可得 |
| 没有可输出的编码 | `RkgDispCalcDpWireFormat` 一位也报不出来（回 0）：上面列的五组条件（位深上限、编码集合、4:2:0 的 VSC 与开关、只支持 4:2:0、带宽）逐格式判完，没有一种编码与位深放得下 |

- 判定次序即上表自上而下，第一条不满足即丢弃，原因码各一个（`RKG_DISP_DPMODE_*`）。前三条与 DP 控制器写视频参数时的时序判据同一组码（`dispout_dp.h` 的 `RKG_DP_TIMING_*`）：建表时丢掉的模式与写视频参数时被拒的是同一组条件；后两条是本模块加的，日志里的名字分别是 `the video port cannot give the dclk` 与 `no encodable format`。
- 实际判定次序先判 dclk 与 V0PLL（第 4 条），再判线路格式位（第 5 条），与线路格式位内部的次序（dclk 与 V0PLL 一条排在那八种格式的最后）不同：先按 RGB 把"视频端口给不出时钟"单独排除，日志才能把两种丢弃原因分开写；线路格式位内部仍按八种格式逐条判那一条，两处对同一条模式的结果一致。
- 位深上限不低于 8：EDID 1.4 的位深码里只有 6 这一档低于 8。上限取 6 时 8 位与 10 位都被位深上限挡掉，这条显示器一种编码也报不出来、模式表整表为空；现在按 8 位报，与 8 位的面板报同一张表。系统从表里选中的 8 位也落在 `RkgDispSetTimingDpWireOk` 认的几位里（两处用的是同一个 `RkgDispCalcDpWireFormat`）。代价是 6 位面板按 8 位驱动：多出的两位由显示器自己处理（丢或抖动）。6 位线路位深（DP 的 MSA 支持）本驱动仍不出。
- 不回落 1080p60：一条模式都不剩时表为空，接上处置不报告连接。两个 HDMI 口的目标 1 有回落，目标 2 没有，因为 DP 的链路带宽与时钟都是接上时才知道的量，回落可能点不亮。
- 每次重建写一行 `disp.vidpn: target 2 mode list: …`，字段与两个 HDMI 目标的同类行相同，另写可用通道数与最高速率，内容与上一次相同时降为 `D`，不同时（含第一次、换了显示器、可用条数或首条变了、通道数或速率变了）是 `I`。表变了（含第一次）时另写两类行：去重后每条模式一行 `disp.vidpn: target 2 mode <i>: … wire rgb 0x<nn> yuv444 0x<nn> yuv422 0x<nn> yuv420 0x<nn>`，报出的四位按 `RkgDispCalcDpWireFormat` 算；按原因写丢掉的条数（同一原因一行）。行文见 [reference.md](reference.md#日志行)。
- 例：引脚分配 D（2 通道）、显示器支持 HBR3 时，上限为 2 × 810 000 × 8 = 12 960 000（kHz·位）：3840×2160@60 的 CVT 缩减消隐时序（533 250 kHz，RGB 8 位的每像素 24 位 → 12 798 000）放得下；CEA 时序（594 000 kHz，RGB 8 位 → 14 256 000）放不下，要改用每像素位数更少的编码（4:2:2 8 位是 9 504 000，4:2:0 8 位是 7 128 000），前提是显示器声明了那种编码，4:2:0 还要求对端支持 VSC 的色度扩展。引脚分配 C（4 通道）时两者都能以 RGB 8 位出；4 通道 HBR2（4 × 540 000 × 8 = 17 280 000）时 Pixio 的 12 条模式全部保留，2 通道 HBR2（2 × 540 000 × 8 = 8 640 000）时丢掉三条：4K60 的详细时序与 CTA VIC 97、4K50 的 VIC 96（三者都 594 000 kHz，RGB 8 位要 14 256 000、4:2:2 8 位要 9 504 000，都放不下；这三条的 VIC 不在 Y420CMDB 里，这台显示器的 Y420CMDB 只列了 1080p 的 VIC 16 与 31，4:2:0 也报不出来）。2560×1440@120 的 497 760 kHz 由 4:2:2 8 位留下：这台显示器的 CTA 头声明了 4:2:2，497 760 × 16 = 7 964 160 不超过 8 640 000；RGB 8 位要 11 946 240，放不下。这条模式报 `yuv422 0x02`。可用条数与 `test/disp/test_link.c` 的目标 2 模式表用例的实际运行输出一致：`pixio 2 lane(s) vsc 0: 9 of 12 mode(s) usable`、`3 mode(s) dropped for the format`。

## DPA-OUT-TGT-SET 换模式与点亮

系统提交含目标 2 的路径时，按以下顺序：

1. 关：VP0 进待机、清 `DSP_IF_EN` 的 DP0 使能位；视频流已开时再关视频流（`RkgDpOutputOff`，`SinkPresent` 传 0）。与断开处置同一顺序：先停视频端口，再关输出。
2. 时钟：按本次编码计算出的 dclk 设 V0PLL（4:2:0 的 dclk 是像素时钟的一半，其余编码等于像素时钟），`dclk_vop0_src` 选 V0PLL 并设分频，`dclk_vop0` 选 `dclk_vop0_src`，打开两个门。
3. VP0：写时序、后处理四笔（1:1 的行场有效区、缩放因子 `0x10001000`、缩放控制 0）与 `BG_MIX_CTRL` 的 `bg_dly`；`DSP_CTRL` 整字、`DSP_CLK_CTRL` 的 core 与 out 分频、`OVL_CTRL` 的本 VP 位与 `DSP_BG` 按本次的编码与位深取值（见下表）；`DSP_IF_EN` bit0 置 1、bit13:12 写 0（VP0）；`DSP_IF_POL` bit10:8 写同步极性。
4. 窗口：CLUSTER0 归属 VP0，按这块缓冲的布局写格式、行距（AFBC 时是超块列数）、尺寸与扫描地址；`WIN_CTRL0` 那一笔按编码并入 R2Y（bit9）与 CSC（`[11:10]`：`G22_P709` 是 BT.709 limited、`G2084_P2020` 是 BT.2020；RGB 时两位清 0）。AFBC 另写头地址、解码尺寸与偏移；VP0 的混合槽与背景延迟按"槽位"一节。
5. 退出 VP0 待机，分两笔写 `CFG_DONE`（VP0），各等提交位被取走：先提交时序、后处理、窗口与上面那四项（同一笔 `CFG_DONE`），再提交 `DSP_IF_EN`/`DSP_IF_POL` 的 DP0 字段。
6. DP：链路训练（按 DP 控制器的"链路训练"），通过后按同一编码与位深写视频参数并打开视频流；4:2:0 或 HDR（输出色彩空间 12）且对端支持 VSC 色度扩展时另发 VSC SDP（色度按编码取 BT.709，HDR 取 BT.2020）。
7. 失败：训练失败或时钟设不出时，VP0 进待机、清 `DSP_IF_EN` bit0，再按关输出的次序关视频流与发送、组合 PHY 下电（清 `PhyOn`）、控制器复位并下电；`Tgt[2].Connected` 清 0 并报告断开。日志写出失败的步号与读数。换模式不判提交失败（与第二个口的规则相同）。

- 第 3 步之后、第 6 步之前，DP 控制器的视频输入已有时钟，但视频流未开，显示器看不到画面 [推断]。
- 第 2 步的寄存器、位与次序见 [platform.md](platform.md#CRU%20与%20V0PLL)。
- 写 `DSP_IF_EN` 与 `DSP_IF_POL` 用掩码写，仅改 DP0 的字段，与两个 HDMI 口的字段不重叠，见 [platform.md](platform.md#接口位)。

`DSP_CTRL` 只改 `OUT_MODE`（`[3:0]`）、R2Y（bit15）、两位交换（bit10 与 bit9）、预降位抖动（bit16，仅 RGB 8 位）与待机位（bit31），其余位取现值（`RkgDispCalcDpVpDspCtrl`）。`DSP_CLK_CTRL` 的两个分频按 log2 写：core 分频在 4:2:0 时是 2（写 1）、其余编码是 4（写 2），out 分频一律是 4（写 2）；两个分频与 V0PLL 都取 `RkgDispCalcDpDclk` 计算出的同一个 dclk。

| 编码 | `OUT_MODE` | R2Y | 两位交换 | `OVL_CTRL` 本 VP 位 | `DSP_BG` |
|---|---|---|---|---|---|
| RGB | `0xF` | 0 | 0 | 0 | 0 |
| YCbCr 4:4:4 | `0xF` | 1 | 1 | 1 | `0x20010200` |
| YCbCr 4:2:2 | `0xC`（DP 的 S888_DUMMY；HDMI 的 4:2:2 是 9） | 1 | 0 | 1 | `0x20010200` |
| YCbCr 4:2:0 | `0xE` | 1 | 0 | 1 | `0x20010200` |

实现的要点（`driver/dispout_dptgt.c` 的 `RkgDispDpSetMode`、`driver/dispout_vop2.c` 的 `RkgDispDpLightUp` / `RkgDispDpStandby` / `RkgDispDpIfOff`）：

- 第 1 步先关 CLUSTER0（`RkgDispDpDeskClose`，见下一节"收尾时 CLUSTER0 的状态"），再让 VP0 待机、清 DP0 使能位，再调 `RkgDpOutputOff` 时 `SinkPresent` 传 0。控制器没有"只关视频流"的入口：关输出会把组合 PHY 一起关、控制器复位。不把显示器送进 DPCD D3，因为马上要重开；第 6 步训练之前按"接上"的次序重新 `RkgDpDetect`（上电 PHY、读回能力），不重读 EDID 与模式表。
- 第 3～5 步分两笔或三笔 `CFG_DONE`（`0x00018001`）。第一笔至多 31 个写：`DSP_CLK_CTRL` 的两个分频、五个时序寄存器、`DSP_CTRL` 整字、背景、`OVL_CTRL` 的本 VP 位、后处理五笔、CLUSTER0 的窗口（线性 13 笔或 AFBC 20 笔）与它的混合级；第二笔 2 个写：`DSP_IF_EN` 与 `DSP_IF_POL` 的 DP0 字段。两笔各等提交位自清之后读回。分成两笔的原因：加上后处理五笔后整组 33 笔（AFBC 时 38 笔），超过 `RKG_DISP_VOP2_GROUP_MAX`（32）；读回不一致的笔数用 32 位掩码表示，提高上限要改纯函数接口。窗口是 AFBC 表时与混合级另起一组（24 笔），时序与后处理那一组先提交，两组都在视频流打开之前生效。接口位放在最后一组，使能之前时序与窗口已经生效。
- 第 4 步只在扫描地址属于这次提交时写 CLUSTER0 的窗口：系统先提交模式、再送扫描地址，第一次提交时地址可能还没有。没有地址时点亮对 CLUSTER0 一笔不写（日志 `cluster0 linear window 0 write(s) … 0 in the cluster0 group`），窗口保持点亮之前的关闭态：开机后第一次点亮时是固件留下的关闭态，VP0 只出背景色；之前点亮过、随后被收尾的，是收尾关净的状态（见下一节"收尾时 CLUSTER0 的状态"）；使能位残留时把关窗并进同一笔提交。点亮写一行日志，带窗口使能位与地址的读回。翻页送地址时再写整张表。开发板实测三次点亮的提交都没有扫描地址。窗口按这块缓冲的布局开：翻页写成之后记下它的布局、格式、分配宽高与行距（`RkgDispFlipDpSurface`），点亮按同一个扫描地址取回，AFBC 的主表面按 20 笔 AFBC 表开窗口、线性按 13 笔线性表；没有记录时按线性、提交模式的宽高与主表面行距写。
- 整卡复位之后、第一笔翻页写 CLUSTER0 之前的提交（目标 2 的复位关窗标记置着）：点亮照做，记录里是复位前的地址
  （标记 `OLD`）或源不可见时不把地址交给点亮，第 4 步不写窗口，CLUSTER0 保持复位时关掉的状态，由随后的第一笔翻页按
  可见状态写整张表；记录里已是复位之后的地址（标记 `RECORDED`）且源可见时按它写窗口并清标记。规则与理由见
  [翻页 › 整卡复位之后桌面窗口的重开](../../../display/scanout/flip/design.md#整卡复位之后桌面窗口的重开)。
- 接口位是 VOP2 的影子寄存器，随本口的 `CFG_DONE` 生效；`DSP_IF_POL` 的 `CFG_DONE_IMD`（bit28）置位时随写入立即生效，开发板实测固件把它留成 1（`DSP_IF_POL` 读回 `0x10000000`）。关输出与换模式失败时 VP0 已在待机、不再取影子寄存器：清 `DSP_IF_EN` 的 DP0 使能位时在同一笔里把 bit28 置 1，写完读回核对 bit0 已清。写这两笔只改 DP0 的字段，两个 HDMI 口的写组不会被整字覆盖；读回只比 DP0 字段。
- 目标 2 被提交摘出拓扑时（这一源没有源输入）按同一处置收尾：先关 CLUSTER0，VP0 待机、清 DP0 使能位，视频流已开时再调 `RkgDpOutputOff` 关链路与 PHY，连接态保留。关输出时组合 PHY 下电、控制器复位，下一次加回目标 2 的第一次换模式因此按"接上"的次序重新 `RkgDpDetect` 再训练。
- 目标 2 的换模式在点亮开始时按这次生效的记录先写下要出的线路格式（`RKG_DISP.Output.DpWire` 的编码、位深与输出色彩空间），子设备的电源恢复分支在开流成功之后才写这一份记录。点亮失败时把 `DpWire` 的 `Valid` 位清 0 作废（字段保留旧值，读方只看 `Valid`）；点亮成功后记下生效模式（`RKG_DISP.DpTgt.DpApplied`）。`CommitVidPn` 拿系统这次钉住的目标 2 模式与它比较：时序、编码与位深都相同且输出色彩空间没在 0 与 12 之间变过时不再换模式；时序相同而编码或位深不同也算换模式（同一条时序由 RGB 8 位改 4:2:2 8 位要重做整次点亮，日志写出前后两种编码）；色彩空间在 0 与 12 之间变化（`RkgDispCalcCsRedo`）同样整次重做同一模式，VSC 的色度、MSA 的 MISC1 与组 2 随之改写。换模式要关流、重训链路（可达数百毫秒），每次都做画面会闪一次。
- 第 7 步的失败行写出失败的步号、原因与读数（`dsp_if_en`、VP0 的 `dsp_ctrl`、`pll_con94`、链路状态六字节、连接态 `connected 1 -> 0`）；输出与控制器已经按上一步收尾关掉，`Tgt[2].Connected` 清 0 之后报告断开。
- 拔出与关输出采用同一收尾顺序：VP0 待机、清 `DSP_IF_EN` 的 DP0 使能位，再关 DP 输出与控制器（[热插拔](#DPA-OUT-TGT-HPD%20热插拔) 的断开处置）。
- 换模式不判提交失败，结果码留 `SAME`：提交失败的回退与恢复只管两个 HDMI 口。目标 2 的链路带宽与时钟都是接上时才知道的量，没有回退到提交前模式的余地。

### 收尾时 CLUSTER0 的状态

目标 2 的各条收尾路径对 VP0 与 CLUSTER0 做的事：

| 收尾 | 函数 | VP0 | CLUSTER0 的窗口寄存器 |
|---|---|---|---|
| 断开处置（含链路守护判显示器不在） | `RkgDispDpDisconnect` | 关窗之后待机，不等回执 | 关 |
| 换模式第 1 步 | `RkgDispDpSetMode` | 关窗之后待机；上一次点亮成功时等 `DSP_HOLD_VALID` | 关 |
| 换模式失败（第 7 步） | `RkgDispDpSetMode` | 关窗之后待机，不等回执 | 关 |
| 子设备 D3 | `RkgDispDpPowerRequest` | 关窗之后待机，不等回执 | 关 |
| 停止设备、适配器离开 D0、停机交回 | `RkgDispDpOutputStop` | 关窗之后待机，不等回执 | 关 |
| 提交把目标 2 摘出拓扑 | `RkgDispDpTopologyRemove`（由`RkgDispCommitVidPnBody`调用） | 关窗之后待机，不等回执 | 关 |
| 整卡复位 | `RkgDispResetTarget2Stop`（`driver/dispout_resume.c`） | 复位先按 `DpOpLock → Disp->Lock` 排空慢操作并关门排干翻页/可见性写；随后关窗、等 `CFG_DONE` 自清，再待机、等 `DSP_HOLD_VALID` | 关 |

- 关窗统一走 `RkgDispDpDeskClose`（`driver/dispout_vop2.c`），排在 VP0 待机之前，与两个 HDMI 口关输出同一顺序（先关窗口、再进待机）。写表由纯函数 `RkgDispCalcDpDeskCloseWrites` 排：两个使能位清 0（与两个 HDMI 口关桌面窗口同一个纯函数 `RkgDispCalcPort0LayerEnWrite` 的同一组寄存器与位）加 `YRGB_MST` 清 0 一笔，共 3 笔，随 VP0 的 `CFG_DONE` 提交。处置由纯函数 `RkgDispCalcDpDeskCloseAction` 按生效读回定：使能位、扫描地址与待取走的提交全为 0 时窗口已关净、一笔不写；VP0 在出帧时等提交位自清再进待机（确认之后硬件不再读这块缓冲）；VP0 在待机时写进影子寄存器不等自清——待机的口不取影子寄存器，但影子里的关窗随下一次点亮的提交落进生效值。
- `YRGB_MST` 一并清 0 的原因：收尾之后不再有翻页重写这张表，而 `RkgDispVisDpApply` 置可见的一支只看 `YRGB_MST` 非 0 就重开使能位；地址留着时点亮之后的可见性打开会把使能位写回旧表，扫已撤下的缓冲。可见性关窗与平面全关只清使能位、不清地址：收尾的关窗判定因此把"使能位已 0 而地址非 0"也视为没关净，仍然写这 3 笔。
- 断开、换模式失败、子设备 D3、停止设备与摘拓扑三条以上收尾先把 `DpAppliedValid` 清 0，再在操作锁内关闭目标 2 的翻页门并等低 31 位的正在执行的计数归零，之后才关窗、待机、清接口位与关输出。翻页门是`DpFlipGate`的 bit31 开放位加正在执行的计数：DIRQL 翻页与可见性打开/关闭只在写 CLUSTER0 与 VP0 `CFG_DONE` 的微秒段进入，进入后复查目标输入源、`DpAppliedValid`与`ResetHold`；点亮成功且`DpAppliedValid`发布后重新开门。整卡复位先取`DpOpLock`再取`Disp->Lock`，与慢操作同一锁序，随后关门排干，翻页、可见性与训练/换模式都不会穿过复位写。纯迁移函数在`driver/dispout_dp.h`，主机单测覆盖关门、正在执行、溢出与重开矩阵。换模式第 1 步不清`DpAppliedValid`，但同样先关门排干：换模式期间的翻页不能穿过这次 VP0/链路拆除。
- 点亮没有扫描地址时对 CLUSTER0 一笔不写，窗口能不开靠的就是上表各条收尾把它关净（开机后第一次点亮时是固件留下的关闭态）。生效使能位仍读回 1 是这个不变量被破坏的证据：点亮按纯函数 `RkgDispCalcDpLitCloseNeed` 把关窗写表并进同一笔提交（只占窗口表留下的空位，不写窗口表），并写一行 W。点亮成功之后 CLUSTER0 因此恒为关净或刚写进的整张表两种状态之一，没有半写状态。
- 窗口电源域关着（`PwrPdOff`）时窗口块不能读写，窗口也不可能再取数：关窗按已关净记一行，不写寄存器。
- 外部规则：
  - 主线驱动关一个 CRTC 时，先关这个 CRTC 上的全部平面，再写待机并等 `DSP_HOLD_VALID`；注释写明 "we must wait standby complete when we want to disable aclk, if not, memory bus maybe dead" `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1022、1027-1041]`。
  - 关一个 Cluster 平面是清 `CLUSTER_WIN_CTRL0` bit0（`WIN_ENABLE`）与 `CLUSTER_CTRL` bit0（`CLUSTER_ENABLE`）`[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:150-156；ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:282、313]`；本驱动的同一组两笔是 `RkgDispCalcMpoClusterCloseWrites`。
  - 待机生效在当前帧结束；待机中的视频端口不取影子寄存器，随它的 `CFG_DONE` 写的关窗不生效（`RkgDispDpStandby` 的日志 `no commit wait: a port in standby stops taking the shadow`）。
  - VOP2 的 AXI 总线 0 挂 CLUSTER0、CLUSTER1、ESMART0、ESMART1（[VOP2 与 HDMI 的外部事实](../../../external/vop2-hdmi/README.md)）。CLUSTER1 是第二个 HDMI 口的桌面窗口（`DeskCluster` bit1，缺省）。`vop_mmu` 组 0 停在页错误时，这条总线上的窗口都不再取数。
  - AFBC 窗口按 `AFBCD_HDR_PTR` 读超块头，再按头里的偏移读块体；头所在的页已改指哑页或别的分配时，拼出的地址可以落在光圈之外，组 0 停在页错误态，停机交回时被强制复位，之后 GPU 的固件启动失败。同一现象的整卡复位一侧见[光圈段的排查](../../../kmd/memory/scanout-segment/troubleshooting.md)。
- 开发板实测（`SetTimings` = 0 点亮之后拔出再插回）：拔出前目标 2 扫 AFBC 主表面（撤下的三块各 2072 页 = 1920×1080 AFBC 的头加块体）；断开处置只写了 VP0 待机与接口位；插回点亮写 `cluster0 linear window 0 write(s)`，约 6 ms 后 `W vopmmu: grp0 fault: … last iova 0xa5756200 (read access), outside every mapped interval`；之后 Pixio 有信号没有画面，第二个 HDMI 口的 Linkr 截图全黑，停机交回时 `grp0 active fault (status 0x0000010b) cleared by force reset`，随后 `E fw: Failed to boot MCU`。开机后第一次点亮（CLUSTER0 是固件留下的关闭态）没有 `vopmmu` 故障。记录见 [testing.md](testing.md#验证记录)。

### 与两个 HDMI 口的收尾与恢复对照

| 环节 | 两个 HDMI 口 | 目标 2 |
|---|---|---|
| 关输出 | 先关本口的光标、叠加与桌面窗口并等提交位自清，再待机并等回执：第二个口是 `RkgDispModeOffLocked` 的 `RkgDispLayerUnbind` → `RkgDispVpRestore`，第一个口是 `RkgDispModePort0DeskOff` → `RkgDispModeVpOff`；显示器电源关用同一张步骤表（`RkgDispCalcPowerSteps`） | 先关 CLUSTER0（`RkgDispDpDeskClose`，在出帧时等提交位自清）再待机与清接口位，见上一节 |
| 没有扫描地址的点亮 | 第二个口写 `desktop stays unbound`（`RkgDispPort1Bind`），窗口保持上一次解绑关掉的状态 | 一笔不写，窗口保持收尾关净的状态；使能位残留时把关窗并进同一笔提交 |
| 子设备回到 D0 | `RkgDispPortPowerRequest` → `RkgDispPortPowerOn` → `RkgDispPortPower` 的步骤表：`RkgDispPowerProgram` 按生效模式重做点亮，`LAYER_ON` 绑桌面（`RkgDispPort1Bind`），`RkgDispPowerScan` 按源最近一次翻页记下的主表面写桌面窗口（`RkgDispDeskRewrite`） | `RkgDispDpPowerRequest` 按生效模式整次重做 `RkgDispDpSetMode`；扫描地址经扫描记录、目标 2 表面描述与光圈页三重核对后才交给 CLUSTER0，整张表按 `SrcHidden` 写使能位 |
| 关停记录 | `PortPowerOff` | 没有，见"子设备与连接状态" |
| 关着时的翻页完成 | 由还在出帧的口代报（[垂直同步](../../../display/scanout/vsync/design.md#DPC)） | 同一代报集合；目标 2 未就绪时由任一在出帧的口代报，整张卡无出帧口时由合成 DPC 代报 |

VP0 至少要一个混合槽。CLUSTER0 按"目标 2 在不在已提交拓扑"在 VP0 与第二个口之间搬，两组划分：

| 视频端口 | 目标 2 在已提交拓扑 | 目标 2 不在已提交拓扑 |
|---|---|---|
| VP0（目标 2） | 槽 0：CLUSTER0 | 没有槽（port mux 8） |
| VP1（第二个口） | 槽 1～3：CLUSTER1、ESMART0、ESMART1 | 槽 0～3：CLUSTER0、CLUSTER1、ESMART0、ESMART1 |
| VP2（第一个口） | 槽 4～7 | 槽 4～7 |

- 两笔值：在已提交拓扑时 `OVL_PORT_SEL` 的四个 port mux 写成 0、3、7、7、CLUSTER0 的归属写 VP0，不在时写成 8、3、7、7、归属写第二个口。`OVL_LAYER_SEL` 在"在"时把 CLUSTER0 放到槽 0（它已在槽 0 时不变），在"不在"时排第二个口当前桌面的四格布局。开发板实测的状态 A（`0x76543210` / `0xa5a47738`）因此写成 `0x74563102` / `0xA5A57738`；目标 2 在拓扑时的两笔是开发板实测的 `0x74563120` / `0xA5A47730`。两组只差 VP0 的 port mux、CLUSTER0 的归属（`OVL_PORT_SEL` 异或 `0x00010008`）与第二个口那几格层序，其余位逐位保持；VP1 的 port mux 两种都是 3，第二个口的背景延迟因此不变。
- 算式是纯函数 `RkgDispCalcMpoSlotSplit`（`driver/dispout_mpo_calc.c`）：入参是两个共享寄存器最后写入的值、"目标 2 在不在已提交拓扑"、开关 `DpPort` 与第二个口的桌面记录（`DeskWin[1]`、`DeskCluster`），两个方向都由同一次调用算出，不读硬件。port mux 的写法照厂商内核的 rk3588 槽位写法。VP0 的 mux 不是 8（固件已把层放在 VP0 上）时写一行 W，写明取值与"原有层落进 VP1 的 1～3"这一结论；层序排不出来时两笔都不写并写一行 W。后果：VP0 的槽 0 在归属没搬之前指向别的口的窗口，目标 2 要等换模式时重写层序才能出图。
- "目标 2 在已提交拓扑"是纯函数 `RkgDispCalcTarget2Topology`（`driver/dispout_calc.c`）：开关 `DpPort` 为 0、`PortMask` 没有 bit2、`Tgt[2].Feed` 没有源（`RKG_DISP_FEED_NONE`），三条缺一即"不在"。不取 `DpAppliedValid`：那是"上一次点亮已生效"的记录，不是拓扑——显示器拔出与整卡复位的拆除都会清它而拓扑不变，按它判会把还要出图的目标 2 的桌面窗口交给第二个口。判据只看提交拓扑留下的量，所以显示器休眠与唤醒、热插拔的其余情形都不搬。
- 启动：`RkgDispVpSlotsSplitApply`（`driver/dispout_vop2.c`）由 `RkgDispMpoStartup`（`driver/dispout_mpo.c`）在显示上下文建立、接管快照之后、任何点亮之前调一次，按"目标 2 不在拓扑"写（启动时还没有提交过拓扑；`DpPort` 为 0 也按不在算，CLUSTER0 一直归第二个口）。这一笔不改固件画面：第二个口正由固件扫描，层序只在 VP1 的槽 0～3 之内对调、VP1 的 port mux 不变。写入置 `OVL_CTRL` 的 bit28（`LAYERSEL_REGDONE_IMD`，立即生效），把要改的几笔一笔写完，再把 bit28 恢复成写前的值；变了哪个寄存器就轮询哪个，任一读回不等于新值时写一行 W，并丢掉两个寄存器的软件记录。日志一行写出两笔的改前、改后与读回。CLUSTER0 的使能位读出为 1 时先关它再改归属，关不掉时两笔都不写。
- 目标 2 进入：`RkgDispDpSetModeLocked`（`driver/dispout_dptgt.c`）在点亮 VP0 之前、CLUSTER0 一笔窗口写入之前调搬口（给 VP0）。搬不过去时目标 2 不点亮：写一行 W（对象目标 2、原因与两笔读回值），按换模式失败的第 7 步收尾并报告断开。搬口排在步 1（关输出）与步 2（时钟）之间，失败登记的步号写 7（`RKG_DISP_DPSET_STEP_CL0`）——点亮六步之外的 1b，阶段号是 `RKG_DISP_DPFAIL_MODE_SET` + 7 = 0x17，与六步的 0x11～0x16 不重复。
- 目标 2 离开：`RkgDispDpTopologyRemove`（同一个文件）在 CLUSTER0 关净、VP0 待机之后调搬口（还给第二个口），第二个口的池回到三个平面，窗口由下一次翻页打开。搬不回去时第二个口少一个 Cluster 叠加窗口，写一行 W 与两笔读回值，其余收尾照做。`RkgDispCommitVidPnBody` 的这一支在目标 2 没有路径时也判一次"CLUSTER0 是否还记在 VP0 上"（`Disp->Desk.Cl0Vp`）：点亮失败或显示器先被拔出时 `DpAppliedValid` 与视频流都已是 0，这一次提交正是把它还给第二个口的地方。
- 搬口的次序照 Linux：开着时先关第二个口放在 CLUSTER0 上的窗口并等提交位自清 → 经 `RkgDispVop2OvlApply`（端口取第二个口）写 port mux 与归属（中断同步写、自旋等读回）→ 层序与第二个口层 1 的混合器随第二个口的写组一笔 `CFG_DONE` 提交 → 还给第二个口时按池核对。两笔读回都等于目标值才算搬成。理由：厂商内核的注释写明窗口搬到别的 VP 之后要等 port mux 生效才能打开；先改归属再关窗口会让这个窗口被两个混合链同时选中。实现在 `RkgDispCluster0Move`（`driver/dispout_vop2.c`），步骤表由纯函数 `RkgDispCalcCluster0MovePlan`（`driver/dispout_calc.c`）给出；与 `RkgDispVop2OvlApply` 同一条件，只在 PASSIVE、持 `Disp->Lock` 时调，锁序 `DpOpLock → Disp->Lock`。细节见[图层池与槽位规划](../../../display/mpo/layer-pool/design.md)。
- 第二个口的叠加层正在 CLUSTER0 上时，目标 2 进入拓扑的那一帧里叠加区露出 VP1 的背景色（黑）一次，dwm 改为合成之后画出来。系统会不会先撤回其他源的叠加平面未查到，设计不依赖它，由驱动在搬窗口之前自己关窗口；一次变黑再恢复在 1 秒内是 2 次变化，不超过画面安全规则的上限。
- 子设备 D3 与显示器关不搬（目标 2 仍在拓扑里）。停止设备、适配器离开 D0 与停机交回也不搬。整组写回对 `OVL_PORT_SEL` 的掩码是 `RKG_DISP_SNAP_PORT_SEL_MASK`（`0xF0000F00`，`driver/dispout_regs.h`）：只覆盖 VP2 的 port mux（11:8）与 ESMART2、ESMART3 的归属（31:28），不含 `cluster0_sel_port`（17:16）也不含 VP0 的 port mux（3:0）。"整组写回按快照恢复状态 A"的前提因此不成立：停设备与交回时 CLUSTER0 保持当前归属，由基本显示驱动接手时重新初始化；要恢复状态 A 得往这张掩码里加那几位，属另一处改动。
- 整卡复位：`RkgDispResetRestore`（`driver/dispout_resume.c`）写回两个共享寄存器之后，期望值按当前拓扑选（同一个划分函数、以复位前读下的值为底），不以复位前的保存值为唯一期望；保存值已是目标值时一笔不写，与期望不符时写一行 W 与读回值。层序排不出来时退回保存值并写一行 W。这一处写回直接经访问层写两个寄存器，不走 `RkgDispVop2OvlApply`，也不等 port mux 被硬件取走：读回只是刚写入的值（与改前的机制相同，`OVL_CTRL` 的立即生效位在这一段之前已恢复）。让 port mux 真正生效仍靠随后的搬口与换模式那一笔，不靠这里的读回——"等读回"说的是搬口函数，不是复位写回。
- 第二个口的槽区间随归属变：目标 2 在拓扑时是 1～3（槽 1 成了本口首槽、不经混合器，桌面窗口用混合器 `0x660`），不在时是固件的 0～3（槽 0 是 CLUSTER0，层 1 用混合器 `0x650`）。两种布局的槽、混合器与读通道号见[图层池与槽位规划](../../../display/mpo/layer-pool/design.md)。
- 这一改动涉及第二个口的槽区间与图层池，归[图层池与槽位规划](../../../display/mpo/layer-pool/README.md)（`DSP-MPO-POOL`）与[视频端口与图层](../../../display/hdmi/vp-layers/README.md)（`DSP-HDMI-VP`）。

## DPA-OUT-TGT-SCAN 扫描、翻页与中断

- 源 2 的主表面与翻页按现有的翻页路径处理（`RkgDispFlipApply` 的源 2 一支，`driver/dispout_flip.c` 的
  `RkgDispFlipDp`）：与两个 HDMI 口共用同一组核对（段号、段存在、模式可用、模式能直接扫、段地址换算、整面核对、
  分配记录），拒绝走同一个路径（记成已扫、返回成功、原因写日志）。`vop_mmu` 就绪之后段号是光圈段（1），段地址
  就是 IOVA，整面先按提交模式过光圈初核；读到分配记录之后按它的分配宽高、行距与布局重算长度，再由
  `RkgDispCalcApCheck` 与 `RkgVopMmuScanCheck` 复核边界和首页/末页，段存在一条不判；写进
  CLUSTER0 的扫描地址是 IOVA，复制到目标 2 的 `RkgDispFlipDpCopy` 只把它原样转写。扫描地址写进 CLUSTER0 的窗口，
  提交写 VP0 的 `CFG_DONE`（`0x00018001`）。
- 窗口每帧写整张表：CLUSTER0 的线性 13 笔（格式 ARGB8888、1:1、行距、扫描地址、半块模式、使能位与总线号）或
  AFBC 20 笔（格式码、AFBC 头地址、尺寸、偏移、超宽与半块模式）与 4 笔混合级一次写进影子寄存器。两张表与两个 HDMI
  口的桌面窗口共用（`driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoClusterOpenWrites`、`RkgDispCalcMpoClusterAfbcWrites`）。
  点亮时没有扫描地址时窗口与混合级一笔没写，窗口保持点亮之前的状态，第一笔翻页补上。分配是 AFBC 时按 AFBC 表写；分配既不是线性也不是 AFBC
  时拒绝并写原因（布局、格式、宽高与行距），地址记成已扫。
- 复制到目标 2：当源 0 或源 1 连接目标 2 时，该源的翻页在写完两个 HDMI 口之后同时写 CLUSTER0 的窗口与混合级并提交
  VP0 的 `CFG_DONE`（`RkgDispFlipDpCopy`）。写表与源 2 的翻页共用同一张表（`RkgDispFlipDpTable`），布局、格式、分配宽高与
  行距取该源本帧分配的记录（AFBC 20 笔、线性 13 笔），缓冲描述同时记入点亮复用的记录。当目标 2 未点亮或由其他源提供像素时，
  复制翻页仅写两个 HDMI 口；当源单独驱动目标 2（有效目标掩码为 `0x4`）时，两个 HDMI 口一笔不写，仅写 CLUSTER0。复制到目标 2
  遵守两条约束：
  1. 整幅 1:1 尺寸匹配：CLUSTER0 在复制时仅按整幅 1:1 写入（`RkgDispCalcGeomIdentity`，不经过 HDMI 口层 0 的裁剪与缩放几何）。
     `RkgDispFlipDpCopy` 以 `RkgDispCalcPathScale(RKG_DISP_SCALE_IDENTITY, RKG_DISP_SCALE_WIN_NONE, 源宽高, DpApplied 宽高)`
     核对；当源尺寸与目标 2 已点亮的模式有效区不同时，不写 CLUSTER0（目标 2 保持上一帧），按计数 `RkgDispDpCopySizeSkip`
     在首次及之后每 1024 次输出一行警告，写出源宽高、目标 2 模式宽高与 `RkgDispCalcScaleName` 返回的原因名。
  2. 复制模式拒绝叠加层：当源同时连接目标 2 与其他目标（有效目标掩码为 `0x5`、`0x6` 或 `0x7`，连同双 HDMI 的 `0x3`）时，
     CLUSTER0 仅能扫描桌面层，无第二个硬件窗口承载叠加层。`CheckMultiPlaneOverlaySupport3` 与 `RkgDispMpoFlipPrepare`
     通过 `RkgDispCalcMpoCloneReject` 拒绝多于 1 个平面或含非 0 层号的请求，字段为 `clone targets (bit mask)`、取值为
     `TargetMask`，原因名写 `clone` 与共享该源的目标列表（`RkgDispCalcMpoCloneTargetsName`），交由 `dwm` 为各输出统一合成桌面画面；
     单平面层 0 须同时满足 CLUSTER0 的整幅 1:1 约束（`RkgDispCalcMpoDpPrimaryCheck`）。
- 源只接目标 2（掩码 `0x4`）时，`RkgDispFlipApply` 要写的 HDMI 口为 0，走"一个口都写不了"那一支：记下主表面后由 `RkgDispFlipDpCopy` 写 CLUSTER0 并提交 VP0 的 `CFG_DONE`。这一支的日志行写 `flip recorded, no register written, cluster0 written for target 2 … (powered off)`，括号里的 `powered off` 沿用两个 HDMI 口都关着时的字样，这时两个口并没有关。
- 叠加能力报 0 个平面（`GetMultiPlaneOverlayCaps` 的 `MaxPlanes 0`，源只接目标 2）时，系统仍经 `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3` 送单平面（层 0）翻页，完成按 `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2` 报；第 3 版接口的选择不看驱动报告的能力位，见 [flip-vsync.md 的第 3 版](../../../external/dxgkrnl/flip-vsync.md#第%203%20版：销毁平面上的分配)。层 0 开着时经 `RkgDispMpo3Flip` → `RkgDispMpoApply` 到 `RkgDispFlipApply`。
- 目标 2 就绪的判据是 `DpAppliedValid`（点亮成功、视频流已开）。它在换模式第 6 步开流之后才置 1，而 VP0 在第 5 步的写组提交时已开始出帧：这段时间（开发板实测约 80 ms）送来的翻页不写 CLUSTER0，`disp.irq: source <s> vsync provider:` 一行写 `other scanning port (off-target report)`；置 1 之后的第一次 DPC 改写 `vp0`。目标 2 不在关着的目标的代报集合里（[垂直同步](../../../display/scanout/vsync/design.md#DPC)），`other scanning port` 这一句对目标 2 不代表有代报：VP0 待机期间（断开到重新点亮之间）送到只接目标 2 的源的翻页在发布后即判生效（需要确认的口为 0），没有完成上报。开发板实测：断开之后 35 ms 的平面全关一笔（present id 210）到这个源回到拓扑时仍写 `present id 210 was handed over 354609 ms ago and is not reported yet`。当目标 2 未点亮时，源 2 的翻页以及单独驱动目标 2（掩码 `0x4`）的
  源 0、1 的翻页均经过未就绪拒绝分支，原因写 `target 2 is not lit yet`，并将本次地址与 `PresentId` 记为已扫描，避免翻页队列等待超时；
  源 0、1 同时驱动 HDMI 口的复制翻页不因目标 2 未点亮而拒绝，仅跳过写 CLUSTER0。
- VOP2 中断（GSIV 188）已在 GPU 节点里。ISR 增加 VP0 的帧开始位（`RkgDispIsrVp0`），DPC 按 `Tgt[2].Feed` 报
  `CRTC_VSYNC`，`VidPnTargetId` 是 2。VP0 的 `FS_FIELD` 只在目标 2 点亮时打开，由 `RkgDispIrqVp0OnDemand` 按目标 2
  的状态与镜像的全局开关收尾（源 2 或复制到目标 2 的源的第一笔翻页之后与每个 DPC 各一次）；镜像里"目标 2 在运行"
  是 `RKG_DISP_TGT_BIT_DP`（bit2）。
- 目标 2 的生效确认与两个口同一口径：VP0 的帧起点中断在 `CFG_DONE` 的 VP0 位已自清时记下本源的发布序号
  （`MpoLatchDp[源]`），需要确认的目标里有它时整笔生效还要等这个序号。
- 光圈段要能同时容纳三个源的主表面，容量由[光圈段与 `vop_mmu` 映射](../../../kmd/memory/scanout-segment/README.md)
  （`KMD-MEM-SCAN`）调整。三个 3840×2160 的主表面各两份（翻页的最小份数）是 6 × 33 177 600 = 199 065 600 字节
  （189.84 MiB）；各三份是 298 598 400 字节（284.76 MiB）。`vop_mmu` 未就绪时光圈段簿记上限 256 MiB，三份装不下；
  就绪后光圈段 1 GiB，装得下。
- 硬件光标与叠加平面：目标 2 没有，系统对单独驱动目标 2 的源使用软件光标与单平面。原因：VOP2 的八个窗口里七个已分配给两个
  HDMI 口，VP0 仅分到槽 0 的 CLUSTER0，见 [platform.md](platform.md#窗口与混合槽)。无论是源 2，还是在单屏 DP 或双屏扩展拓扑下
  单独连接目标 2（有效目标掩码 `0x4`）的源 0、1（`RkgDispCalcMpoDpOnlySource`）：`RkgDispSetPointerShape` 返回
  `STATUS_UNSUCCESSFUL`；`GetMultiPlaneOverlayCaps` 不分配 HDMI 口叠加池；`CheckMultiPlaneOverlaySupport3` 通过
  `RkgDispCalcMpoDpTargetReject` 拒绝多于 1 个平面或非 0 层号的请求并写出原因，单平面层 0 通过 `RkgDispCalcMpoDpPrimaryCheck`
  核对 CLUSTER0 的整幅 1:1 约束后放行。

## DPA-OUT-TGT-BOOT 开机、蓝屏与停机交回

| 场合 | 处理 |
|---|---|
| 显示上下文建立 | 读 `DSP_IF_EN`：bit0 为 1 时（固件把 DP0 接在某个视频端口上）清 bit0，并提交 bit13:12 指的那个视频端口（接口位随它的 `CFG_DONE` 生效），写一行日志。`DpPort` 为 0 时同样清：DP0 不应复制第一个口。之后 DP0 仅由目标 2 使用 |
| 蓝屏（`SystemDisplayEnable`、`SystemDisplayWrite`） | 目标 2 已点亮时，与两个 HDMI 目标相同：锁存 CLUSTER0 正在扫描的地址与几何，CPU 逐行写入；不发 AUX，不调 PHY。其余仍在扫描本驱动缓冲的目标（最多两个）一并写入，目标 2 的窗口线性与 AFBC 两种布局都钉住 |
| 停机交回 | 目标 2 不能被保留：固件帧缓冲在 VP2 上，而 VP0 与 DP 链路按目标 2 自己的模式运行。系统要求保留目标 2 时，按"不能保留"处理，改选第一个口；目标 2 在写回第一个口之前按停止设备的顺序关掉（VP0 待机、清 `DSP_IF_EN` bit0、关视频流与链路、控制器下电） |
| 停止设备、移除 | 目标 2 点亮时：VP0 待机、清 `DSP_IF_EN` bit0，再关视频流与链路、控制器下电（`RkgDispDpOutputStop`）；之后取消事件回调、释放接口 |
| 适配器离开 D0（D1、D2 按 D3 处理） | 与停止设备同一顺序关输出并给控制器下电（`RkgDispDpOutputStop`），日志 `disp.dp: target 2 output stopped for adapter D3`；不写 DPCD D3、不发 AUX。控制器的连接态保留；回到 D0 不自动重新点亮，等下一次含目标 2 的提交按新模式完整点亮 |

- 适配器离开 D0 的关输出在 GPU 下电之前调，不持 GPU 的 `CtlLock`：显示一侧拿 `Disp->Lock`，且不反过来拿 `CtlLock`。此时热插拔线程仍在运行，它的断开处置与链路守护可能与这几步重叠；每一步都可重复调，输出保持关闭。`RkgDispDpOutputStop` 的"有输出要收"不只按视频流与生效模式判：接上或检测可能停在 `Powered` = 1 / `PhyOn` = 1 而从未点亮，这两个半开记录也让它走同一份 `RkgDpOutputOff` + `RkgDpPowerOff`；四者都为 0 时才一笔不写并回 FALSE，第二次调用因此保持幂等。
- 蓝屏画面的锁存与写入归[蓝屏画面](../../../display/boot-bugcheck/bugcheck-screen/README.md)（`DSP-BOOT-BUGC`）；本模块提供目标 2 的扫描地址与几何。蓝屏的"另一路"锁存（`BsOther*`）已扩成两路的数组，三路目的地由纯函数 `RkgDispCalcBsPick` 给出。
- 停机交回的选口规则归[停机交回](../../../display/boot-bugcheck/stop-handback/README.md)（`DSP-BOOT-HAND`）；`RkgDispCalcPostKeep` 的入参多了"目标 2 点亮没有"，目标 2 一律按"不能保留"处理。

## 与两个 HDMI 目标的共存

| 规则 | 内容 |
|---|---|
| 视频端口 | VP0 仅分配给 DP；VP1 仅分配给第二个口；VP2 分配给第一个口，复制模式时同时驱动第二个口 |
| 像素时钟 | DP 仅用 V0PLL；两个 HDMI 口仅用各自 HDMI PHY 的像素时钟；GPLL、CPLL、AUPLL 不改 |
| 接口位 | 三个接口各写自己的字段，读改写 |
| 窗口 | CLUSTER0 按目标 2 在不在已提交拓扑归 VP0（目标 2 的桌面）或第二个口（它的第二个叠加窗口，见"VP0 至少要一个混合槽"）；其余七个窗口的分配不变 |
| 复制 | 目标 2 进入复制路径时，源 0 或源 1 可以同时接目标 2，VP0 按同一模式扫描复制源的缓冲（不共用 VP2 的时序）；该源的翻页同时写 CLUSTER0 的窗口与混合级，与源 2 的翻页同一张表。同一源的两条路径的目标模式必须相同，不同则按不支持拒绝，写两条路径与各自的宽高、刷新率（`RkgDispCalcCloneDpModeSame`） |
| 同时点亮 | 三个目标可以同时点亮；推荐拓扑在目标 2 接着时增加源 2 → 目标 2 一条路径，重要性为 `D3DKMDT_VPPI_TERTIARY`，排在两条 HDMI 路径之后（`RkgDispCalcRecommendPaths`） |
| 开关为 0 的范围 | 当 `DpPort` 为 0 时，驱动各路径统一按启动设备报告的源数（`RkgDispSourceCount`）与目标集合（`RkgDispTargetValid`）界定循环和入参校验，不访问未报告的源 2 与目标 2 |
| 拓扑工具 | `tools/board/display-topo.ps1` 认目标 2：`query` 列出目标 2 的摘要，`single -Target 2` 只交目标 2，`extend -Targets 0,1,2` 把三台设成扩展（目标 1、目标 0、目标 2 依次在 `(0,0)`、`(Width,0)`、`(2*Width,0)`） |

### DpPort 为 0 时的源与目标范围

当 `DpPort` 为 0 时，`RkgDispCounts` 仅向 `dxgkrnl` 报告源 0、1 与子设备 UID 0、1；若驱动仍按编译期数组容量 3 遍历并向 `dxgkrnl` 查询源 2，拓扑接口返回 `0xC01E0304`（`STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE` `[SDK: shared/ntstatus.h]`，不同于源已报告但不在拓扑时返回的 `0xC01E0339` `STATUS_GRAPHICS_SOURCE_NOT_IN_TOPOLOGY`），导致每次提交均失败（开发板实测：`AffectedVidPnSourceId` 为 `4294967293` 即 `D3DDDI_ID_ALL` 时连续提交均输出 `source 2 path count failed (status 0xc01e0304)`，系统无活动拓扑，`QueryDisplayConfig` 返回 87；复制枚举日志亦写出未报告的 `target 2`）。因此，驱动以 `RkgDispSourceCount`、`RkgDispCalcSourceRange`（`driver/dispout_calc.c`）与 `RkgDispTargetValid`（复用 `RkgDispCalcChildUidValid`）作为唯一依据界定范围，不访问未报告的源 2 与目标 2，且 `RkgDispCalcCommitSource` 继续将 `0xC01E0304` 判为失败。当 `DpPort` 为 1 时，已报告源数与目标数仍为 3，循环范围、行为与日志保持不变。

| 文件与函数 | 原条件或循环 | `DpPort` 为 0 时此前是否访问源 2 或目标 2 | 处置 |
|---|---|---|---|
| `dispout_vidpn.c`：`RkgDispCommitVidPnBody` | `AffectedVidPnSourceId == ID_ALL` 取 3 个源，路径上限 3，重建 `Feeds` 遍历 3 源 3 目标 | 是，向 `dxgkrnl` 查询源 2 返回 `0xC01E0304` 导致整次提交失败 | 源区间改由 `RkgDispCalcSourceRange` 计算，路径上限取 `RkgDispCalcChildTable`，仅遍历已报告的源与目标 |
| `dispout_vidpn.c`：`RkgDispCommitApplyGamma`、`RkgDispSetTimingCopyMask` | 逐源 `0..2` 调用 `pfnGetNumPathsFromSource` | 是，每次提交与 `SetTimingsFromVidPn` 均向 `dxgkrnl` 查询源 2 | 循环上限改为 `RkgDispSourceCount` |
| `dispout_vidpn.c`：`RkgDispEnumCloneSrcModes`、`RkgDispLogCloneSrcSet` | 逐目标 `0..2` 查询固定模式并拼接日志 | 是，向 `dxgkrnl` 查询目标 2 并在日志写出 `target 2` | 按 `RkgDispTargetValid` / `RkgDispCalcChildUidValid` 过滤，仅查询并记录已报告目标 |
| `dispout_vidpn.c`：`RkgDispSetVidPnSourceVisibility`、`RkgDispSourcesHideRecord`、`RkgDispSourcesHideApply` | `ID_ALL` 与隐藏遍历 `0..2`，单源接受 2 | 是，写 `SrcHidden[2]` 并刷新源 2 的光标与叠加层 | 改用 `RkgDispCalcSourceRange` 与 `RkgDispSourceCount` |
| `dispout_vidpn.c`：`RkgDispVidpnPathFieldsValid`、`RkgDispUpdateActiveVidPnPresentPath`、`RkgDispCommitPlanSource` | 源与目标按固定上限 3 判越界 | 仅合成越界输入会接受源 2 或目标 2 | 源上限改为 `RkgDispSourceCount`；更新路径与提交校验 `RkgDispTargetValid`（`IsSupportedVidPn` 保留目标 2 的 `RkgDispCalcDpTargetState` 原因分支） |
| `dispout_vidpn.c`：`RkgDispCommitRefreshRate`、`RkgDispEnumVidPnCofuncModality`、`RkgDispRecommendFunctionalVidPn`、`RkgDispCommitPrevSave` / `Restore` / `PendingApply`、`RkgDispSetTimingsFromVidPn` | 遍历 `0..2` 读写 `Src[]`、`Tgt[]` | 是，读 `Src[2]` 或 `Tgt[2]` | 源循环上限改为 `RkgDispSourceCount`，目标循环按 `RkgDispTargetValid` 过滤 |
| `dispout_vidpn.c`：`RkgDispRecommendMonitorModes`、`RkgDispUpdateMonitorLinkInfo`、`RkgDispSetTargetContentType`；`dispout_color.c`：`RkgDispTargetGamma`；`qai.c`：`RkgQaiColorimetryOverrides` | 目标号仅与 3 比较 | 仅合成调用传入目标 2 时会访问 `Tgt[2]` | 增加 `RkgDispTargetValid` 校验，未报告目标直接按目标越界或未报告拒绝 |
| `dispout_flip.c`：`RkgDispFlipApply`、`RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay`、`RkgDispMpo3Flip` | 源号与 3 比较，读 `Tgt[2].Feed` | 仅异常调用传入源 2 时进入 DP 分支，常规翻页读 `Tgt[2].Feed` | 源号与 `RkgDispSourceCount` 比较，复制判定先核对 `PortMask` bit2 |
| `dispout_mpo.c`：能力查询、合成后能力、`CheckMultiPlaneOverlaySupport3`、复位收集 | 源号与 3 比较，计数与复位遍历 `0..2` | 核对与复位遍历源 2 | DDI 入口按 `RkgDispSourceCount` 校验，叠加层复位与分格按 `RKG_DISP_MPO_SRC_COUNT` 遍历 |
| `dispout_cursor.c`：`RkgDispSetPointerPosition`、`RkgDispSetPointerShape` | 源号与 3 比较，源 2 先走 DP 无光标分支 | 仅异常调用传入源 2 时走 DP 分支或写 `CursorSrc[2]` | 先与 `RkgDispSourceCount` 比较，未报告源按越界处理 |
| `dispout_irq.c`：`RkgDispIsrSource`、`RkgDispIsrVp0`、`RkgDispDpcConfirmLog`、`RkgDispDpc` | 每帧遍历 3 个源确认，每次 DPC 调用 `RkgDispIrqVp0OnDemand` 读 VP0 `INT_EN` | 是，每次垂直同步中断与 DPC 访问源 2 记录并读 VP0 寄存器 | 确认循环上限改为 `RkgDispSourceCount`，DPC 仅在 `PortMask` 含 bit2 时调用 `RkgDispIrqVp0OnDemand` |
| `dispout_post.c`：`RkgDispPostBsTargetState` | 蓝屏收集目标 `0..2` 读 `Tgt[2].Feed` | 蓝屏时读 `Tgt[2].Feed` | 目标 2 分支与 `Feed` 读取先核对 `PortMask` bit2 / `RkgDispTargetValid` |

### DpPort 为 1 时各显示入口对目标 2 的处理

| 入口与函数 | 对目标 2 |
|---|---|
| 子设备三项、`GetChildContainerId`、子设备电源（`driver/dispout_child.c`） | 按 `RkgDispCalcChildUidValid(PortMask, …)` 收 |
| `IsSupportedVidPn`、`EnumVidPnCofuncModality`、`RecommendFunctionalVidPn`、`RecommendMonitorModes`、`CommitVidPn` | 收，按 `RkgDispTargetValid` 与 `RkgDispCalcDpTargetState` |
| `SetTimingsFromVidPn`（`RkgDispCalcSetTimingPaths`） | 收：目标号按已报告的目标位图判（`0x7`），目标 2 的线路格式再按 DP 的模式表核对（`RkgDispSetTimingDpWireOk`），见[时序提交新接口的参考](../../../display/topology/set-timings/reference.md#目标号的范围) |
| `SetTargetContentType` | 收下并记录，不发 AVI |
| `UpdateMonitorLinkInfo` | 收（开发板 `link info: target 2 caps …`） |
| `CreatePeriodicFrameNotification` | 收，行标志写在 VP0 |
| 类型 20 色度应答（`driver/qai.c`） | 收；没有报告的目标的拒绝原因串写 `the target id is not a reported target (0..2; 1 needs Hdmi1Port 1, 2 needs DpPort 1)` |
| `GetScanLine`（`RkgDispCalcScanTarget`） | 收：读 VP0 的扫描行，帧时刻与帧长取 VP0 中断记下的 `PortVsync100ns[2]`、`PortPeriod100ns[2]`；VP0 没有生效的模式（`DpAppliedValid` = 0）时回 `STATUS_DEVICE_NOT_READY`，日志 `the dp target is not lit (vp0 has no applied mode)` |
| `SetTargetGamma`（`driver/dispout_color.c`） | 不支持：VP0 没有斜坡（1D 表与 3D 表只给两个 HDMI 口装），回 `STATUS_NOT_SUPPORTED`，日志 `SetTargetGamma target 2 type <t> DataSize <n>: the dp target (vp0) has no gamma or color transform table in this driver; STATUS_NOT_SUPPORTED, nothing written`（同一原因只写第一次） |
| `SetPointerShape`（`RkgDispCalcCursorPorts`） | 源 2 与只接目标 2 的源回 `STATUS_UNSUCCESSFUL`（系统画软件光标）；源 0 或源 1 同时接 HDMI 口与目标 2（复制）时同样回 `STATUS_UNSUCCESSFUL`，HDMI 口的光标窗口关掉，系统对这个源画软件光标，目标 2 上也有指针 |
| `GetMultiPlaneOverlayCaps`、`CheckMultiPlaneOverlaySupport3` | 只接目标 2 的源报 0 个平面；接着目标 2 的源只放行层 0 并核整幅 1:1 |
| DDC/CI 的 I2C 传输（`driver/dispout_ddcci.c`） | 回 `STATUS_GRAPHICS_MONITOR_NOT_CONNECTED`（`the target is not one of the two display ports`） |
| 主路径目标（`RkgDispCalcPrimaryTarget`，`DescribeAllocation` 的刷新率用） | 收：目标号取 0～2，只接目标 2 的源主路径目标是 2，`DescribeAllocation` 认出源之后按目标 2 钉住的目标模式的 `VSyncFreq` 报刷新率 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| DP0 接 VP0 | 当两个 HDMI 口分别占用 VP2、VP1 时，仅剩 VP0 与 VP3；VP3 最大 2048×1536，且设备树没有 VP3 到 DP0 的端点 | VP3；与第一个口共用 VP2（仅能复制，不能扩展桌面） | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1056-1090] |
| 像素时钟取 V0PLL | 当 DP 不经 HDMI PHY 时，视频端口时钟仅能来自 CRU 的锁相环。GPLL、CPLL、AUPLL 供给其他外设，改频会影响它们；V0PLL 是视频专用的锁相环 | 用 GPLL 或 CPLL 整数分频（大多数模式给不出准确的像素时钟） | [参考: ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:2099-2111] |
| 桌面窗口用 CLUSTER0，目标 2 没有硬件光标与叠加平面 | 当两个 HDMI 口的桌面、光标与叠加平面都启用时，八个窗口里仅剩 CLUSTER0 | 从第一个口的叠加池借窗口（插拔时要改第一个口的层序） | [platform.md](platform.md#窗口与混合槽) |
| 槽位按 VP0 0、VP1 1～3、VP2 4～7 固定划分 | 当 VP0 没有槽时无法出画面；VP1 用到三个窗口，三个槽足够；固定划分使插拔目标 2 不改动两个 HDMI 口 | 目标 2 接上时临时重排 | [推断] |
| 源数增到 3 | 当仅有 2 个源时，第三个显示器仅能复制，不能扩展桌面 | 保持 2 个源，目标 2 仅能接现有的某个源 | [推断] |
| 连接器驱动不在时仍报告目标 2 | 当子设备数在启动设备时已确定、之后不能增加时，晚启动的连接器驱动无法再加目标 | 连接器驱动在时才报告 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_start_device] |
| 开机时清掉固件留在 VP2 上的 DP0 接口位 | 当固件把 DP0 接在 VP2 上时，DP0 会复制第一个口的画面，且 VP2 的换模式会改变 DP0 的时序。`DpPort` 为 0 时同样清：DP0 不应复制第一个口；提交值取 bit13:12 指的那个视频端口，不只认 VP2 | 保留固件的接口位；只在 `DpPort` 为 1 时清 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:1527-1552] |
| 停机交回不保留目标 2 | 当固件帧缓冲在 VP2 上、几何按第一个口的初始模式时，VP0 与 DP 链路的模式可能不同 | 让 VP0 扫描固件帧缓冲 | [推断] |
| 目标 2 的桌面窗口与两个 HDMI 口共用 Cluster 的两张表（线性 13 笔、AFBC 20 笔），翻页每帧写整张表 | 用户态的 dwm 主表面按 AFBC 建（适配器的全局标志，`driver/dispout_calc.c` 的 `RkgDispCalcAfbcScanout`），只写线性的窗口在 DP 屏上没有画面。CLUSTER0 的窗口块与 CLUSTER1～3 相同，只差块基址、总线号与电源位；共用一张表就不会两处分叉。点亮时没有扫描地址时窗口一笔不写，第一笔翻页补上；每帧按同一份表写的代价与两个 HDMI 口的整张表写点相同 | 点亮与翻页各排一份 CLUSTER0 的 AFBC 表（两块代码要各自跟上格式、偏移与几何的改动）；目标 2 只收线性（AFBC 主表面在 DP 屏上按线性扫，画面不可用） | [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:1120-1140]；[Cluster 窗口与 AFBC](../../../display/mpo/cluster-afbc/design.md#目标%202%20的桌面窗口（CLUSTER0）) |
| 目标 2 的桌面缓冲描述由翻页记下、点亮按扫描地址取回 | 点亮的扫描地址属于同一笔提交的翻页写进去的那块缓冲，布局、格式、分配宽高与行距只有翻页知道；不记时点亮会把 AFBC 的主表面按线性写一遍。源 2 与复制到目标 2 的源 0/1 都写这张记录 | 点亮读回 CLUSTER0 的寄存器猜布局；点亮不写窗口、在第一笔翻页之前不补（点亮到第一笔翻页之间 VP0 已在出帧） | `RkgDispFlipDpSurface`；[翻页的设计](../../../display/scanout/flip/design.md#目标%202（DP）的翻页) |
| 链路守护挂在热插拔线程的同一拍，不另起线程或定时器 | 已有的线程每 250 ms 醒一次，1 s 的节拍与 IRQ_HPD 的立即读在同一处判；AUX 一次最长 10 ms、重训可达数百毫秒，都在 PASSIVE 的这条线程里，不持 `Disp->Lock` | 另起线程或定时器；在连接器的事件回调里直接处置 | [推断] |
| 适配器离开 D0 时关目标 2 的输出并给控制器下电，回到 D0 不自动重新点亮 | 适配器断电之后本驱动不再驱动面板；控制器下电后链路要重新检测，而恢复时没有扫描地址，自动点亮只能按记住的模式写 VP0 整组，代价与风险都高于等下一次提交 | 离开 D0 只关视频流、控制器保持上电（D3 期间仍在出时钟）；回到 D0 自动按记住的模式重新点亮（休眠与恢复的整体处理在暂缓清单里） | [推断] |
| `DpPort` 为 0 时按启动设备报告的源数与目标集合界定范围，不忽略 `0xC01E0304` | 当 `DpPort` 为 0 时，`dxgkrnl` 仅建立已报告的两个源与两个目标，查询源 2 返回 `0xC01E0304`；按已报告范围遍历既消除越界查询与多余日志，又保留对真实非法源状态码的错误检测 | 将 `0xC01E0304` 当作不在拓扑放行（会掩盖驱动传入非法源号的错误）；另存一份开关计数（易与 `StartDevice` 报告值不一致） | `RkgDispCalcSourceRange`、`RkgDispSourceCount`、`RkgDispTargetValid` |
