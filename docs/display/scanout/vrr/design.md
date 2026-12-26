# 可变刷新率的设计

本文件写链路能力的判定、每口帧长引擎的状态与写点、不撕裂立即翻页的写入规则，以及并发与设计选择。

外部规则与硬件事实见 [platform.md](platform.md)；扫描地址的写入与生效确认见[翻页的设计](../flip/design.md)。

## DSP-SCAN-VRR-CAP 链路能力与上报

### 触发条件

当系统查询目标的链路信息时，`RkgDispUpdateMonitorLinkInfo` 调 `RkgDispVrrRefresh` 重算本目标的可变刷新率能力。EDID 更新与 DP 链路重建之后，系统会再查询一次，能力随之更新。

开关 `Parameters\Vrr` 不为 1 时同样重算，结果恒为不支持，不写日志。

### 流程

1. 取开关 `RkgDispVrrSwitchValue`、本目标的链路类型（目标 0、1 是 HDMI，目标 2 是 DP）与 DPCD `0x007` 的 bit6。
2. 按 EDID 缓存计算范围：版本、特征字节的 bit0（连续频率）、范围描述符的有无与标志字节、最低与最高垂直频率。
3. 频率按范围描述符的偏移字节加 255：bit0 给最低频率，bit1 给最高频率。只有标志字节为 `0x01`（只给范围）才成立。
4. HF-VSDB 的 VRRmin 与 VRRmax 只读出写日志，不参与判定。
5. 按下面的次序取第一个不成立的原因；全部成立时输出 `Capable` = 1 与范围（毫赫兹）。

| 次序 | 原因码 | 日志里的名字 | 条件 |
|---|---|---|---|
| 1 | 1 | `switch off` | 开关不是 1 |
| 2 | 2 | `no edid` | 本目标没有 EDID 缓存 |
| 3 | 3 | `hdmi vrr not implemented` | 目标是 HDMI 口 |
| 4 | 4 | `no msa timing ignore` | DPCD `0x007` 的 bit6 为 0 |
| 5 | 5 | `edid below 1.4` | EDID 版本低于 1.4 |
| 6 | 6 | `no continuous frequency` | 特征字节 bit0 为 0 |
| 7 | 7 | `no range descriptor` | 没有 tag `0xFD` 的范围描述符 |
| 8 | 8 | `range descriptor is not limits-only` | 标志字节不是 `0x01` |
| 9 | 9 | `range too narrow` | 最高频率减最低频率不大于 10 Hz |
| 10 | 10 | `edid too short` | 送来的字节数不足 128 字节 |
| 9 | 9 | `range too narrow` | 最高频率减最低频率不大于 10 Hz |

6. 10 Hz 的门槛取自 Linux i915 的可变刷新率能力判定；本机没有那份源码，取值本身是推断 `[推断]`。
7. 结论写进 `Tgt[].VrrCaps` 与 `VrrCapsValid`，`Capable` 时 `DxgkDdiUpdateMonitorLinkInfo` 报 `DXGK_MONITORLINKINFO_CAPABILITIES` 的 `VariableRefresh`（`0x800`）。
8. 第一个口归固件（`FirstPortModeset` 为 0）时能力位整体报 0，并在日志里写原因。
9. DP 链路配置在能力成立时把 DPCD `0x107` 的 bit7 置 1；控制器这一层按自己的 DPCD 与 EDID 缓存用同一组纯函数重算，结论与能力位同源。

结论变化时写一行 `disp.vrr: target …`，行原文见 [reference.md](reference.md#日志行)。

### 并发与加锁

- IRQL：PASSIVE。
- 持 `Disp->Lock` 读写本目标的 `VrrCaps`、`VrrCapsValid`、EDID 缓存与 EDID 解析结果；结论与它依据的字节在同一段锁里写。
- DPCD 的那一个字节在锁外读，取到的是同一次检测或上一次检测的结果。
- 日志在锁外写；每个目标每种结论只写第一次，结论变化时再写。
- 引擎在翻页路径上读能力时不能取这把锁，另有一份副本，见下一节。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力的重算挂在 `UpdateMonitorLinkInfo` | EDID 写入缓存的三处都不在显示拓扑模块；系统在监视器到达、EDID 更新与 DP 链路重建之后都会来查询一次 | 每处写缓存的地方各调一次判定 | 维护者决定 |
| 两个 HDMI 口一律报告不支持 | HDMI 2.1 的可变刷新率要 VTEM 包与 HDMI 控制器的改动，不在扫描模块 | 按 HF-VSDB 的 VRRmin 与 VRRmax 判 HDMI 口 | 维护者决定 |
| DP 口同时满足开关、DPCD bit6、EDID 四项才成立 | 显示器要先声明能忽略主链路属性里的时序参数，范围要能计算最长帧 | 只看 DPCD 位 | `[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6542-6599]` |
| 范围描述符只认 1.4、连续频率与"只给范围" | 与 Linux 的 `get_monitor_range` 同口径，1.3 的 GTF 范围不能当作连续可变 | 接受任意版本与任意标志 | `[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6542-6599]` |
| HF-VSDB 的两个值只写日志 | 两个 HDMI 口在本驱动里不判支持；留着供显示器换代后复核 | 用它算 HDMI 口的范围 | 维护者决定 |
| 结论变化时才写能力行 | 系统每次查询都写会把日志占满 | 每次查询写一行 | 维护者决定 |
| 第一个口归固件时能力位为 0 | 驱动不访问这个口的控制器，报支持会让系统按可变刷新率呈现而没有落地 | 只按 EDID 报 | `driver/dispout_vidpn.c` 的 `RkgDispUpdateMonitorLinkInfo` |

## DSP-SCAN-VRR-ENG 拉长前肩的引擎

### 触发条件

| 时机 | 调用 | 作用 |
|---|---|---|
| 提交模式点亮或换模式成功 | `RkgDispVrrNoteAppliedTarget`、`RkgDispVrrNoteTimingTarget` | 记下本口正在扫的名义时序与最长帧 |
| 提交模式而时序没变 | `RkgDispVrrCommitSameTiming` | 本口已有名义时序时退出（`RkgDispVrrExit`）：模式回名义，记下帧开始写回名义值。本口还没有名义时序时记下现在生效的那一条（`RkgDispVrrNoteAppliedTarget`） |
| 时序写组开始 | `RkgDispVrrStale` | 置"过期"位，写组期间引擎不写 |
| 帧开始（场）中断 | `RkgDispVrrOnFrameStart` | 写回名义值、最长帧或固定帧长 |
| 翻页之后 | `RkgDispVrrOnFlip` | 见下一节 |
| 超时恢复、停机交回、停设备 | `RkgDispVrrReset` | 清空点 |
| 用户态查询 | `RkgDispVrrQueryDuration` | 抄一份时序与能力，不改状态 |

### 流程

1. 记名义时序时，纯函数 `RkgVrrCalcNote` 按四个结论之一给出状态：时序可用（`link range`）、链路不支持、名义刷新率高于链路范围、时序不可用。
2. 最长帧 `VtotalMax = floor(像素时钟 kHz × 10^6 ÷ (htotal × 最低频率毫赫兹))`，夹到 [名义总行数, 8191]。最低频率取链路范围的最低值。
3. 名义刷新率高于链路最高频率时按不支持处理，最长帧等于名义总行数，本口不离开 `NOMINAL`。
4. 连读当前行：读两次 `dsp_vcnt`，两次的差按 13 位回绕不大于 1 才认后一次，最多 10 次；都不成立时取最后一次并计入 `vcnt retries`。
5. 唯一写函数 `RkgDispVrrWriteVtotal` 先核"过期"位、写入值落在 [名义总行数, 8191]、当前行加保护行数不大于写入值三项；三项都通过才写一个整字：总行数在 `[28:16]`、bit15 置 1（立即生效）、场同步结束行在 `[12:0]`。
6. 帧开始每帧只写一笔：固定模式每帧写同一条可达帧长；其余情形先取"帧开始要写"的那一笔，没有待写值时可变模式每帧写最长帧。
7. 取"帧开始要写"的那一笔之前清"过期"位；写不成功时保留，下一帧再试。
8. 退出（`RkgDispVrrExit`）：模式清成 `NOMINAL`、置"过期"位、记下帧开始写名义总行数、当前值记成未知。
   时序没变的提交先看本口有没有名义时序（纯函数 `RkgVrrCalcSameTiming`）：没有时不退出，改为记一次。设备启动后第一个口的第一次提交可以直接落在这一支：沿用固件的时序而源与有效区的大小不同，只重写图层。此前引擎没有写过本口的总行数，寄存器里就是名义值。不记的话，本口在下一次换模式之前都没有名义时序，引擎不写，[周期帧通知](../periodic-frame/design.md)也算不出比较行。
9. 超时恢复保留时序，只记下帧开始写回名义值；停机交回与停设备置"过期"位并清掉当前值，此后由接管或下一次点亮重写整组时序。
10. 停设备时每口写一行计数。

模式与字段：

| 模式 | 含义 | 帧开始写什么 |
|---|---|---|
| `NOMINAL` | 按名义时序扫描 | 有待写值时写它，否则不写 |
| `VARIABLE` | 帧开始拉到最长帧，翻页时结束前肩 | 最长帧 |
| `FIXED` | 呈现时长定下的固定帧长 | 同一条可达帧长，每帧重写 |

| 字段（`RKG_DISP_VRR_PORT`） | 内容 |
|---|---|
| `Mode` | 三种模式之一 |
| `Vnom`、`VsEnd` | 名义一帧的总行数与场同步结束行 |
| `VtotalMax` | 最长帧的总行数 |
| `PclkKhz`、`Htotal` | 本口一帧的像素时钟与一行像素数 |
| `VactSt`、`VactEnd` | 场有效区的起止行，非名义模式的扫描行按它们换算 |
| `Stale` | 1 = 时序写组进行中或还没有名义时序，引擎一笔不写 |
| `CurVtotal` | 最近一次写下去的总行数，0 = 不知道 |
| `FsWrite`、`FsWriteValid` | 帧开始要写的一笔 |
| 七项计数 | `CntNoTear`、`CntWroteNominal`、`CntWroteLineGuard`、`CntNoWrite`、`CntFixed`、`CntVcntRetries`、`CntStaleSkips` |

### 并发与加锁

- 引擎状态只在中断同步里改：PASSIVE 一侧先算好一组值，再经 `RkgDispMpoRecSync` 的回调发布。多字段写之后加内存屏障。
- 扫描期间 `DSP_VTOTAL_VS_END` 只有 `RkgDispVrrWriteVtotal` 一个写点；模式设置的时序写组由另一处写，不带立即生效位，写组期间引擎的"过期"位为 1。
- 帧开始中断在 DIRQL：只读状态、写寄存器与计数，不拿锁、不分配、不写日志。
- 模式变化行由 DPC 的 `RkgDispVrrLogDrain` 写；同一个目标的写方都在中断同步里，读到的新原因最多晚一帧。
- 计数在中断同步里加，停设备时只读。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每个目标一份引擎，包括 DP 目标 | 一台显示器的可变刷新率是它自己的事；DP 口也要能拉长前肩 | 只给两个 HDMI 口各一份（`RKG_DISP_PORT_COUNT`） | `driver/dispout.h` 的 `Vrr[]` |
| 只改 `dsp_vtotal`，不改 htotal 与像素时钟 | 画面几何不变，系统看到的刷新率仍由名义时序决定 | 换一组时序实现低刷新率 | 维护者决定 |
| 写值一律带立即生效位 | TRM 的 bit15 为 1 时新值立即生效，为 0 时等帧开始；翻页时要立即生效 | 依赖下一次帧开始生效 | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13310-13330]` |
| 写入值永远不小于"当前行 + 8 行" | TRM 没有写立即生效的新值小于当前行时会怎样；8 行给出余量 | 按需要的值直接写，赌硬件行为 | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13310-13330]` |
| 保护行数取 8 | 1080p60 一行约 14.8 µs，8 行约 119 µs；2160p60 约 59 µs，远大于读当前行与写寄存器的耗时 `[推断]` | 取 1 行或 32 行 | 维护者决定 |
| 最长帧夹到 8191 | `dsp_vtotal` 是 13 位字段 | 按链路最低频率计算出的值直接写 | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13310-13330]` |
| 连读两次、差不超过 1 才认，最多 10 次 | 与瑞芯微内核的 `vop2_read_vcnt` 相同；两次之间落到下一行是正常情形 | 读一次就用 | `[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:1935-1956]` |
| 时序写组期间"过期"，一组写完再记名义时序 | 写组正在改写总行数，引擎按旧时序插一笔会让新时序带着旧的总行数生效 | 写组期间仍按旧值写 | `driver/dispout_vop2.c` 的时序写组 |
| 超时恢复保留时序，只写回名义值 | 显示时序不随 GPU 复位 | 与停设备一样置"过期" | `driver/dispout_core.c` 的超时恢复门面（`RkgDispTdrReset` / `RkgDispTdrRestart`） |
| 名义时序不可用时置"过期"并写一次原因 | 写组成功却给不出可用的时序时，按旧值写会让画面错乱 | 沿用上一组时序 | `driver/dispout_vrr.c` 的 `RkgDispVrrNoteTiming` |

## DSP-SCAN-VRR-FLIP 不撕裂立即翻页与退出

### 触发条件

三版设扫描地址的入口在写完扫描地址与本口的 `CFG_DONE` 之后，按本源接的每个目标调 `RkgDispVrrOnFlip`。第 3 版的立即执行与硬件翻转队列的回放都经过同一处。第 1 版与多平面叠加版没有不撕裂位，只可能退出可变模式或按呈现时长固定帧长。

### 流程

1. 前置：有显示上下文、`GpuDisplay` 为 1、复位没有在进行、本口最长帧大于名义总行数、这一笔写了本口、本口没有关停。任一不满足时一笔寄存器都不写。
2. 名义模式下既不待不撕裂位、也没有呈现时长时立即返回，桌面每帧的普通翻页不多做一次中断同步。
3. 带呈现时长时先按本源判能否用（见[呈现时长的设计](../present-duration/design.md)）；选中的是固定帧长就进入 `FIXED`，下一帧开始写入。不撕裂位同时成立时以固定为准。
4. 带不撕裂位、不固定时进入 `VARIABLE`：读当前行，按三支决定这一帧的总行数。

| 当前行 | 这一帧怎么写 | 结果 |
|---|---|---|
| `Line + 8 <= Vnom` | 写 `Vnom` | 还在有效区或名义消隐内，这一帧在名义长度结束，消隐最短 |
| 否则，`Line + 8 < VtotalMax` | 写 `Line + 8` | 在拉长的前肩里，8 行之后结束前肩 |
| 否则 | 不写 | 这一帧本就在最长帧结束 |

5. 进入可变模式时同时记下"下一次帧开始写最长帧"，下一帧又从最长帧开始等翻页。
6. 不带不撕裂位、也没有呈现时长的翻页：本口在 `VARIABLE` 或 `FIXED` 时清成 `NOMINAL`、置"过期"位、记下帧开始写名义值；本口已在名义模式时什么都不做。
7. 不按"多少帧没有翻页"退出：应用停帧时显示器按最低刷新率保持，这正是可变刷新率的行为。

扫描行：`RkgDispGetScanLine` 在本口不为 `NOMINAL` 时读 `dsp_vcnt`，行号 = 当前行减场有效区起始行；落在消隐时报最后一个有效行并置消隐标记。

### 并发与加锁

- 入口可在任意 IRQL 被调；状态改动与写寄存器经 `RkgDispMpoRecSync` 进中断同步，与 ISR 串行。
- 读当前行与写总行数在同一次中断同步里，先读后写。两者之间只隔一笔寄存器读的时间。
- 入口不分配、不写日志；模式变化由 DPC 写一行。呈现时长的结果行由 DPC 写。
- 显示器关停的口不写硬件：翻页那一侧对它只记地址，帧开始中断也不会来写回约定值。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 翻页时结束前肩，而不是等下一次帧开始 | 不撕裂立即翻页要求"尽快上屏，只在消隐内翻转"，下一次帧开始最多晚一个最长帧 | 只改下一帧的总行数 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_plane_specific_input_flags]` |
| 在当前行与名义消隐之间写名义值 | 这一帧不必拉长，消隐最短，翻转后立刻开始下一帧 | 保持最长帧 | 同上 |
| 在拉长的前肩里写"当前行 + 8 行" | 写入值不小于当前行，避开 TRM 没有写的"新值小于当前行" | 直接写名义值（小于当前行） | `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13310-13330]` |
| 已在最长帧时不写 | 这一帧本来就在最长帧结束，再写一笔没有作用 | 仍写最长帧 | 维护者决定 |
| 任一开着的平面带不撕裂位即成立 | 系统按这一位表达"这一帧要尽快上屏"；合成器的多层里只要有一层要求 | 只看第一层或要求全部层 | `driver/dispout_flip.c` 的 `RkgDispMpo3NoTear` |
| 普通的翻页退出可变模式 | 桌面合成不带不撕裂位，说明这一源暂时不需要随帧刷新；退出后按名义帧长扫描、省电 | 另按 N 帧没有翻页退出 | 维护者决定 |
| 退出只在帧开始写回，不立即写 | 帧开始是当前行接近帧首的时刻，写入值一定不小于当前行；翻页路径上写会多一次读当前行 | 收到普通翻页时立刻写名义值 | 维护者决定 |
| 固定帧长优先于可变模式 | 固定帧长比名义帧长省电，下一帧开始就生效；两者同时满足时不必再拉长 | 以不撕裂位为准 | 维护者决定 |
| 三版入口都把时长交给引擎 | 第 1 版的参数结构带 `Duration`，48 Hz 的路径不只在第 3 版上 | 只接第 3 版 | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_setvidpnsourceaddress]` |

## 依赖

- 依赖：[适配器能力报告](../../../kmd/lifecycle/adapter-caps/README.md)已挂 `UpdateMonitorLinkInfo`，本模块的结论经它上报。
- 依赖：[EDID 读取与解析](../../monitors/edid/README.md)记下版本、特征字节与范围描述符；本模块按缓存判定。
- 依赖：DP 控制器已读 DPCD 能力区并配置链路（[DP 控制器](../../../usbc-dp/output/controller/design.md)）。
- 依赖：提交模式成功之后调用本模块记名义时序（[VidPn 与模式枚举](../../topology/vidpn/README.md)）。
- 依赖：时序写组开始前调用本模块置"过期"位（[视频端口与图层](../../hdmi/vp-layers/README.md)）。
- 依赖：帧开始中断与 DPC 的现成写法（[垂直同步中断](../vsync/README.md)）。
- 被依赖：[翻页](../flip/README.md)每写完一笔都要经过引擎。
- 被依赖：[呈现时长与 48 Hz 刷新](../present-duration/README.md)与[周期帧通知](../periodic-frame/README.md)读本模块记下的名义时序。
