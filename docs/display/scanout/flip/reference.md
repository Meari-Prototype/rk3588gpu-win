# 翻页的参考

本文件写 DDI 的输入与返回码、0xE03 字段、日志行与计数器。

## DDI `DxgkDdiSetVidPnSourceAddress`

入口 `RkgDispSetVidPnSourceAddress`，`GpuDisplay` 为 1 时由 DriverEntry 挂表。每次调用累加一次 DDI 计数。

| 输入 | 本驱动怎么用 |
|---|---|
| `VidPnSourceId` | 0 = 第一个口、1 = 第二个口、2 = DP 目标，其余拒绝 |
| `PrimarySegment` | 只接受光圈段（段 1） |
| `PrimaryAddress` | 段地址，按含段基址的口径换成物理地址；段内偏移的数值换不过、按拒绝处理 |
| `ContextCount` | 为 0 且当前是 PASSIVE 时走慢路径 |

| 返回码 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 每帧路径的两笔写已发出，或慢路径已读回确认 |
| `STATUS_INVALID_PARAMETER` | 参数为空、源越界、读不出平面表（空表、空平面指针、平面数超过 3） |
| `STATUS_NOT_IMPLEMENTED` | 没有显示上下文，或运行中把 `GpuDisplay` 改成 0 |

- 位图里的口一个都不就绪、不是光圈段、光圈段簿记不可用、模式不可用、地址不合格、写点拒绝与慢路径超时都按拒绝处理并报完成：未声明硬件翻转队列时回 `STATUS_SUCCESS`（见 [design.md › 拒绝之后](design.md#拒绝之后)），只在日志里区分原因。
- 原因用词表见 `RkgDispFlipWhy`。

## DDI `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay`

入口 `RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay`，`GpuDisplay` 为 1 时由 DriverEntry 挂表。系统在 dwm 退出
与改拓扑时用它发一次关平面翻页，什么时候发、怎么判断完成见
[flip-vsync.md](../../../external/dxgkrnl/flip-vsync.md#关平面翻页)。不挂这一项时适配器里的槽为空，包装不判空，
蓝屏 `0xD1`。

只接源 0、一个平面（图层 0）。平面参数的核对是纯函数 `RkgDispCalcMpoCheck`。

| 输入 | 本驱动怎么用 |
|---|---|
| `VidPnSourceId` | 只接受 0，其余拒绝 |
| `PlaneCount` | 0 = 关平面，不写寄存器；1 = 走核对；大于 1 拒绝 |
| `pPlanes[0].LayerIndex` | 只接受 0 |
| `pPlanes[0].Enabled` | 为假时按关平面处理，不写寄存器 |
| `pPlanes[0].AllocationSegment` | 当作段号，交给与 `SetVidPnSourceAddress` 相同的核对（只接受光圈段（段 1）） |
| `pPlanes[0].AllocationAddress` | 当作段地址，口径同 `PrimaryAddress` |
| `ContextCount` | 与 `SetVidPnSourceAddress` 同义：为 0 且当前是 PASSIVE 时走慢路径 |

| 返回码 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 平面开着且两笔写已发出 / 慢路径已确认；或平面数为 0、平面没开（不写寄存器） |
| `STATUS_INVALID_PARAMETER` | 参数为空、源不是 0、平面数大于 1、图层号不是 0；以及本体里的各项核对失败 |
| `STATUS_NOT_IMPLEMENTED` | 没有显示上下文，或运行中把 `GpuDisplay` 改成 0 |

- 平面开着时，本入口把段与地址填进一个等价的每帧翻页参数，直接调用 `RkgDispSetVidPnSourceAddress`：核对、写点与
  返回码与每帧翻页逐项相同，没有第二个写入点。
- 拒绝时返回 `STATUS_INVALID_PARAMETER`。系统的 DDI 包装对任何非 0 返回只记一条"非法 NTSTATUS" triage，然后按
  成功继续。
- 这次调用与每帧翻页同一个上下文：可以在 DIRQL，不拿锁、不分配 `[SDK: d3dkmddi.h:6415-6418]`。

## 0xE03 `DISP_STATE` 的翻页字段

| 偏移 | 字段 | 含义 |
|---|---|---|
| 84 | `AddrForm` | 最近一次换算口径：1 = 含段基址；取值表保留 2 = 段内偏移，驱动不产生；0 = 没换算成 |
| 88 | `ScanPa[0]` | 已确认的当前扫描地址 |
| 120 | `FlipCount` | 翻页成功的次数 |
| 128 | `FlipReject` | 翻页被拒的次数，含慢路径超时 |

- 读法：`gpudiag disp`，其中 `scan` 一行打印这四个值。
- 这四个字段里 `ScanPa` 由中断侧写，`AddrForm` 与两个计数由翻页路径写；读侧一律走原子读，避免读到半更新的值。
- 其余字段的完整布局见[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/README.md)。

## 注册表开关

- 本模块没有自己的开关。
- 这个 DDI 只在 `GpuDisplay` 为 1 时挂表：取值、缺省值与生效时机见
  [第一个口接管的参考](../port0-takeover/reference.md#注册表开关)。
- `GpuDisplay` 为 1 且光圈段簿记可用时才声明直接翻转能力。

## 日志行

前缀 `disp.flip:`。成功与拒绝各有一个限频序号，前 8 条逐条记，之后降 'D'。

- 多平面叠加的入口另有两个序号：关平面与走通共用一个，平面参数被拒一个；门槛相同。

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.flip: source 0 flip issued: segment 2 addr … -> pa … form … (waits for vsync)` | I | 两笔写已发出，等本口的垂直同步确认；`source` 后的数是源号（0 或 1） |
| `disp.flip: source 2 flip issued on target 2: segment 2 addr … -> pa … form … alloc … class … commit #… present id …, cluster0 1920x1080 pitch 7680 format 21, 17 write(s) and the vp0 cfg_done (waits for the vp0 frame start)` | I | 源 2（DP）的翻页：CLUSTER0 的整张窗口表与混合级共 17 笔写进影子寄存器、VP0 的 `CFG_DONE` 已写，等 VP0 的帧起点确认。行里另写这块缓冲的宽高、行距、格式与分配记录的类 |
| `disp.flip: source 2 flip ignored: no target to write (source target mask 0x0 recorded by commit #0)` | I | 源 2 不在拓扑里（提交未记上，或目标 2 被摘出）：不写窗口、返回成功 |
| `disp.flip: source 2 flip confirm: targets 0x4 ready 0x7 off 0x0 confirm 0x4` | I | 与上面同一行，位图的 bit2 是目标 2；就绪位图的 bit2 表示目标 2 在出帧 |
| `disp.flip: source 2 flip rejected (原因): segment … addr …` | W | 源 2 的拒绝，原因与两个口同一组原文（`target 2 is not lit yet` 是它独有的第一条） |
| `disp.flip: source 0 flip confirm: targets 0x1 ready 0x3 off 0x0 confirm 0x1` | I | 需要确认的口集合变化时写一行：源的目标位图、就绪位图（bit0 端口 0 已接管、bit1 端口 1 已点亮、bit2 目标 2 在出帧）、关停位图与需要确认的口（要写的口中没关停的）。这一行由 DPC 写（ISR 在 DIRQL 上写不了日志），集合只随提交、接管、点亮与显示器关停变化 |
| `disp.flip: source 0 mode switch: segment 2 addr … -> pa … form … (confirmed)` | I | 慢路径已读回确认 |
- 设扫描地址的两行（`flip issued`、`mode switch`）在末尾另写 `flags 0x<值> present id <n>`：前者是这次提交的 `Flags.Value`，后者是第 3 版起带的 `PresentId`（低档结构里为 0）。用途：接口 3.2 的对照里，系统的第 3 版翻页全是"关平面（没有平面启用、present id 全 0）"，靠这两个字段与 `mpo` 行判读。
| `disp.flip: source 0 flip rejected (原因): segment … addr …` | W | 拒绝，括号里是原因 |
| `disp.flip: source 0 flip (#K of this reason): port N window not written (WHY): window description WxH pitch P of commit #N, buffer WxH pitch P layout L length B of commit #M; pa … recorded as scanned, the window keeps what it shows` | I / D | 这块缓冲配不上口 N 的窗口描述（`WHY` 是 `RkgDispCalcDeskFlipWhyName` 的原因），这一笔不写这个口；要写的口都不写时地址记成已扫。每口每种原因第一次与之后每 1024 次写 `I`。第二个口的描述没有提交号，`commit #0` |
| `disp.flip: source 0 flip (#K of this kind): no port written (WHY), the allocation is also incompatible with the mode; pa … recorded as scanned, cluster0 not written for target 2` | I / D | 要写的口这一笔全都配不上窗口描述：两个口一笔不写，目标 2 也不写，地址记成已扫、仍然报完成。`WHY` 是最后一个不写的口的原因，每口齐全的原因另有上一行。`the allocation is also incompatible with the mode` 只在核对也不兼容时出现，`cluster0 not written for target 2` 只在目标 2 由本源提供像素且已点亮时出现。第一次与之后每 1024 次写 `I` |
| `disp.flip: source 0 copied to target 2: cluster0 not written (原因): pa …, alloc WxH pitch P fmt F layout L, handle …; the address is recorded as scanned` | W | 复制到目标 2 的这一笔里，这块分配与提交模式不兼容（`原因` 是 `RkgDispCalcFlipDownReasonName`，与降级同一组）：CLUSTER0 一笔不写，目标 2 停在上一帧。每种原因只写第一次 |
| `disp.flip: source 0 flip recorded, no register written: port(s) 0x1 off (port 0 off 1, port 1 off 0), segment 2 addr … -> pa … form … alloc … class … commit #… (powered off)` | I | 要写的口都在关停位图里（显示器已关）：只把地址记进待生效的一笔，不写硬件，完成由还在出帧的口代报。目标 2 由本源提供像素且已点亮、CLUSTER0 写成时，句中是 `no register written, cluster0 written for target 2` |
| `disp.flip: port 0 window description WxH pitch P of commit #N not written after T ms; the last flip that skipped it: WHY (watch line #K)` | W / D | 描述记下 2 秒仍没有翻页写成，每份描述只写一次；`WHY` 是最近一笔不写它的原因，没有翻页到达时写 `no flip arrived` |
| `disp.vop2: switch port N 0x… -> 0x… confirmed\|TIMEOUT: whole linear table\|whole afbc table\|address only\|address only (afbc) K write(s), polls …, readback 0x… cfg_done 0x…` | I / W | 慢路径（`RkgDispSwitchDesk`：模式切换、休眠恢复、停机交回、第二个口原地重绑）写桌面窗口之后的 MST 读回。第一个地址是写之前的读回。`TIMEOUT (injected by FlipRejectOnce 3)` 是开关值 3 的注入 |
| `disp.vop2: port N desktop window closed\|NOT closed after the table timeout` | W / E | 整张表超时之后关窗口；下一笔翻页写整张表重开 |
| `disp.vop2: port N rollback -> 0x… confirmed\|TIMEOUT: polls …` / `disp.vop2: port N rollback skipped: old value 0x… is not a usable scan address` | W / E | 只写地址超时之后按同一布局回写写之前的地址 |
| `disp.flip: source 1 flip ignored: no target to write (targets 0x0; source target mask 0x0 recorded by commit #0)` | I | 没有要写的口，不写、返回成功。`targets` 是选口的结果；`source target mask` 是这个源最近一次提交记下的位图，`commit #` 是那次提交的号。位图为 0 是源不在拓扑里。与成功共用限频序号 |
| `disp.flip: source 0 mode 1920x1080 pitch 7680 fmt 21 cannot be scanned directly` | W | 提交模式不能直接扫描，紧跟在上面那行之后 |
| `disp.flip: mpo source 0 planes 1: plane off, no write (keeps scanning pa …)` | I | 多平面叠加的入口收到关平面：不写寄存器，继续扫描这一行里的地址 |
| `disp.flip: mpo source 0 planes 1 layer 0: commit segment 2 addr …` | I | 多平面叠加的入口收到开着的平面，把段与地址交给每帧翻页的本体 |
| `disp.flip: mpo source 0 planes 2 layer 0 rejected (more than one plane): no write` | W | 多平面叠加的入口拒绝了平面参数，一笔未写 |
| `disp.vop2: base write rejected (#N): port P pa 0x…: <field> = <value> (0x…), needs <requirement> [<limit>]; no writes` | W | 写点拒绝，一笔未写；`<field>` 是第一项不满足的条件（例如 `pitch = 7680 (0x1e00), needs a non-zero multiple of 4 and at least the source width x 4 = 15360`、`pa offset in its 4 KiB page = 2048`），判据见 [design.md](design.md#拒绝之后)；调用方没给原因时写 `reason not known` 并列出地址的四项要求。前 8 次逐条，之后每 256 次一条 |
| `disp.mode: port 1 window description (commit): source 0 1920x1080 pitch 7680 target 3840x2160 scaling … rect (…) of commit #2; the flip that brings a buffer of this size writes the whole window table` | I | 提交记下第二个口的窗口描述；没绑时句末是 `the bind opens the window with it`。几何不可行时是一行 W：`port 1 window description (<场合>): … ; the description is not changed`，写出生效模式、源模式、缩放与拒因 |
| `disp.flip: port 1 desktop window 1 after the tdr reset: opened with the first address written after the reset (flip, whole window table, pa 0000000040000000, source visible; #1)` | I | 整卡复位之后这个口第一次写新地址时对桌面窗口的处置：`opened`（源可见）或 `kept closed (source not visible)`；括号里是路径（`flip, address only`、`flip, whole window table`、`rewrite from the recorded main surface`）、地址与可见状态，`#` 是这个口在本次设备启动以来累计的次数（每段复位一次，停止设备时清 0）。每帧翻页在 DIRQL 时这一行由垂直同步 DPC 写，句末加 `(written by the vsync dpc, the flip ran at dirql)` |
| `disp.flip: port N desktop window W NOT opened\|NOT closed after the address was confirmed: <原因>` | W | 慢路径或按记录重写的只写地址一支，地址确认之后开窗或关窗的那一笔没写成 |
| `disp.tdr: scanout stop (tdr reset): desktop windows held for the first flip after the reset (TdrDeskHold 1 on ports 0, 1 and target 2): no path opens them before a flip brings a new address` | I | 整卡复位置三个目标（两个 HDMI 口与目标 2）的复位关窗标记（显示 IOMMU 就绪时每次复位一行，在 `scanout stop` 的结论行之前） |
| `disp.vidpn: visibility: source 0 port 1 window 1: desktop window stays closed until the first flip after the reset writes a new address` | I | 可见性打开时复位关窗标记置着：不写使能位，由随后的第一笔翻页按可见状态开窗 |
| `disp.flip: target 2 desktop window 0 (cluster0) after the tdr reset: opened with the first address written after the reset (flip, whole window table, pa 0000000040000000, source visible; #1)` | I | 整卡复位之后目标 2 第一次由翻页（源 2 的翻页或复制到目标 2）写 CLUSTER0 整张表时的处置：`opened` 或 `kept closed (source not visible)`；其余各项与两个口的同一行相同，DIRQL 时由 VP0 的垂直同步 DPC 补写 |
| `disp.vidpn: visibility: source 2 target 2 window 0 (cluster0): desktop window stays closed until the first flip after the reset writes a new address (TdrDeskHold 1)` | I / D | 目标 2 可见性打开时复位关窗标记置着（`1` = `OLD`，`2` = `RECORDED`）：不写 CLUSTER0 使能位。连续挡住时第一次 `I`，之后 `D`；下一次不被挡住的打开重新计 |
| `disp.mode: target 2 commit after the tdr reset: vp0 is lit without the recorded scan address 0x0000000040818000 (TdrDeskHold 1, kept closed until the first flip after the reset writes a new address); cluster0 stays closed until the first flip after the reset writes the window table` | I / D | 目标 2 提交时点亮 VP0、复位关窗标记置着且不清：点亮照做，不把记录的地址交给点亮（CLUSTER0 的窗口与混合级不写，窗口保持关）。括号里第二项是处置名或原因：`kept closed until …`（`OLD`）、`kept closed (source not visible)`（`RECORDED`、源不可见）或 `no scan address for this commit`（`RECORDED`、源可见，但这次提交没有记录的地址，窗口没开）。连续挡住时第一次 `I`，之后 `D` |
| `disp.mode: target 2 desktop window 0 (cluster0) after the tdr reset: opened by the commit that lit vp0 (rewrite from the recorded main surface, pa 0000000040000000, source visible)` | I | 目标 2 提交时点亮 VP0、标记为 `RECORDED` 且源可见：点亮按复位之后记下的地址写了 CLUSTER0 整张表，标记清掉 |
| `disp.mode: port 1 bind (<场合>): scan address 0x… of source 0 is from before the tdr reset (TdrDeskHold 1); the desktop window stays closed until the first flip after the reset writes a new address` | I / D | 第二个口绑定时复位关窗标记为 `OLD`：不绑。连续挡住时第一次 `I`，之后 `D`；下一次不被挡住的绑定重新计 |
| 按记录重写的原因 `the desktop window stays closed until the first flip after the reset writes a new address` | — | `RkgDispDeskRewrite` 在复位关窗标记为 `OLD` 时一笔不写，原因串出现在调用方的行里（`disp.power: port N on step … scan …`、`disp.resume: … desktop window NOT rewritten`） |
| `disp.flip: port 0 desktop window switched to afbc (format 21) on the flip path: no readback on the per-frame path (the next vsync confirms the address); later switches of this kind on this port are counted only` | I | 每口第一次切到 AFBC（`afbc`）或第一次切回线性（`linear`）各写一行：端口、格式、路径（`flip` 或 `mode switch`）与结果。慢路径的 `mode switch` 写"confirmed by the readback in the switch line above"；端口 0 打开图层与扫描固件帧缓冲两支按线性写，也各写一行 |

- 慢路径超时的原文：整张表是 `port N window table timed out, the desktop window is closed` 与
  `port N window table timed out and closing the desktop window also failed`；只写地址是
  `mode switch timed out, the old address is confirmed back` 与 `mode switch timed out and the rollback is not confirmed`。
  开关 `FlipRejectOnce` 值 3 的注入在末尾加 ` (FlipRejectOnce 3)`。
- 拒绝原因的原文：`source out of range`、`port 0 was not taken over`、`port 1 is not lit yet`、
  `primary segment is not the scanout segment (2)`、`scanout segment is not present`、`base write rejected`，
  以及 `RkgDispFlipWhy` 的四种模式与地址用词。两条口的拒绝只在位图里的口一个都不就绪时出现；位图里至少一个
  口就绪时只写就绪的口，不拒绝。
- 源 2（DP）另有两条原文：`target 2 is not lit yet`（目标 2 未点亮）与
  `target 2 scans a linear or afbc 32-bit window: layout <值> format <值> 宽x高 pitch <值> (<原因>)`（布局既不是线性也不是
  AFBC：不写窗口，地址记成已扫，画面停在上一帧）。线性缓冲按 13 笔的线性表写，AFBC 缓冲按 20 笔的 AFBC 表写，两种都接受。
- 中断侧的 `disp.irq:` 行归[垂直同步中断](../vsync/README.md)。

## 计数器

- `FlipCount` 与 `FlipReject` 是全局计数，不分口。
- 第一个口配不上窗口描述、这一笔不写第一个口的翻页也算成功，同样计一次 `FlipCount`，不计 `FlipReject`；累计次数
  按原因记在那一行日志的 `#K` 里。
- 每帧路径与慢路径的成功都计一次 `FlipCount`。
- 慢路径超时计一次 `FlipReject`，与拒绝同一个计数。
- 写点自己另有一个限频序号，只用于日志，不进 0xE03。
- 多平面叠加的入口另有三个计数，只在日志里读，不进 0xE03：`MpoCount`（交给翻页本体的次数）、`MpoOff`
  （关平面、没写寄存器的次数）、`MpoReject`（平面参数被拒的次数）。
