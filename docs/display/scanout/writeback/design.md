# 画面回读的设计

本文件写画面回读的计划与执行两个微模块：输入输出、寄存器次序、校准、并发规则与设计选择。寄存器的位与厂商内核的做法见 [platform.md](platform.md)。

## 概述

画面回读按两段分工：

1. 计划（`DSP-SCAN-WB-PLAN`）：纯函数，按源时序与缓冲计算输出几何、缩放因子与寄存器写值，判出拒绝原因；还包括 x 缩放位极性的校准结论与尾段核对的区间。实现只在 `dispout_wb_calc.c`，不访问硬件。
2. 执行（`DSP-SCAN-WB-RUN`）：取缓冲、填哨兵、写寄存器、等帧开始、关闭写回、读出缓冲、核对尾段，以及诊断 Escape 0xE10 的请求与结果。实现只在 `dispout_wb.c`，在 PASSIVE 持 `Disp->Lock` 运行。

两段共用的量与结论只有这一份：计划结构、原因码、极性码与校准结论码在 `driver/dispout_wb.h`；寄存器位在 `driver/dispout_regs.h`；取帧缓冲的 IOVA 在 `driver/vopmmu.h`。

## DSP-SCAN-WB-PLAN 计划与判定

### 输入与输出

输入四项：视频端口号、源宽、源高、极性结论；另有一个校准请求位。

输出（`RKG_DISP_WB_PLAN`）：

| 字段 | 含义 |
|---|---|
| `OutW`、`OutH` | 硬件写出的宽度与高度 |
| `Stride` | 行距，`OutW * 4` |
| `Bytes` | 一帧字节数，`Stride * OutH` |
| `ScaleX`、`ThrowY` | `WB_CTRL0` bit7 与 bit8 的语义，1 = 这一项生效 |
| `ThrowMode` | `WB_CTRL0` bit9，本驱动取 0，丢奇数行 |
| `Factor`、`FifoThold` | `WB_XSPD_FACTOR` 的两个字段 |
| `WbCtrl0`、`XspdFactor` | 两个寄存器的整字写值 |
| `LutPortSel`、`LutPortSelMask` | `LUT_PORT_SEL` 的 `[9:8]` 值（未移位）与掩码 |

### 几何

- 宽度：`min(源宽, 1920)` 向下取 16 的倍数。硬件把不是 16 倍数的宽度向下对齐，计划把对齐后的值直接算成输出宽度。
- 高度：源高超过 1080 时打开隔行丢行，输出高为源高的一半；丢行后仍超过 1080、宽或高为 0 时拒绝。
- 校准请求：输出宽改为 `源宽 / 2` 向下取 16 的倍数，要求源宽不超过 1920。校准只在宽度不超过 1920 的已点亮口上做，两种极性读法下写出的字节数都不超过 `1920 × 1080 × 4`，落在 8 MiB 缓冲之内。

### 缩放因子与写值

- 因子照厂商 `vop2_scale_factor` 的双线性缩小：`((源宽 − 1) << 12) / (输出宽 − 1)`，再按 `因子 × (输出宽 − 1) >> 12 < 源宽 − 1` 递减修正，最多 100 次；不缩放时为 0。宽度被对齐到 16 的倍数而变小也算缩放。
- `fifo_thold` = 输出宽 × 4 / 16，上限 480（厂商的 `fifo_depth`）。
- `WB_CTRL0` 以复位值 `0x70680000` 为底（两个 AXI id：`wb_yrgb_id` = 0xD、`wb_uv_id` = 0xE），加 bit0 使能、格式 ARGB888（`[3:1]` = 0）、bit7 的缩放位与 bit8 的丢行位。
- bit7 按极性结论写：厂商读法缩放时 1、不缩放时 0；TRM 读法缩放时 0、不缩放时 1。极性未定时一切取帧都拒绝，因为 1:1 时两种读法要写不同的值。
- `LUT_PORT_SEL` 只改 `[9:8]`，其余 30 位原样：bit31 是第一个口 VP2 的像素时钟源，`[13:12]` 是 Gamma 选口，读改写不能访问。

### 校准结论

校准请求按厂商读法写 bit7 = 1，输出宽度减半：

- 若厂商读法成立（bit7 = 1 表示缩放），硬件只写半宽帧 `输出宽 × 输出高 × 4` 字节，`[输出宽 × 输出高 × 4, 源宽 × 输出高 × 4)` 这一段仍是哨兵，结论为 `vendor`。
- 若 TRM 读法成立（bit7 = 1 表示关闭缩放），硬件按源宽写出整帧 `源宽 × 输出高 × 4` 字节，这一段全部被写，结论为 `trm`。
- 这一段一部分被写时两种读法都不是，结论为 `neither`。

尾段核对的范围由 `RkgDispCalcWbTailCheck` 给出，按 32 位字核。校准请求的终点是整帧末尾：1920 宽的校准口从 4,147,200 字节核到 8,294,400 字节，共 1,036,800 字。常规取帧的终点是 CbCr 停放处的起点 8,294,400（`RKG_DISP_WB_UV_GUARD_OFF`，见下一段），用途与校准不同：查出写回越过期望字节数的越界写（`TAIL_DIRTY`）。停放处 `[8,294,400, 8 MiB)` 共 23 页，是 `WB_CBR_MST` 指的地方：任何一帧的 YRGB 都写不到它，取帧与校准之后另数一次，被写只写日志、不判 `TAIL_DIRTY`。执行层取帧之前整段填一次哨兵 `0x5A5A5A5A`，取帧之后数出尾段里不是哨兵的字节数。校准的尾段是被测量的区域，出参的 `TailDirty` 恒为 0，结论由写到的字数判。

### 拒绝原因码

| 码 | 产生处 | 固定英文名 |
|---|---|---|
| `BAD_ARG` | 计划 | `the plan output is null` |
| `BAD_PORT` | 计划 | `the video port number is outside the port table` |
| `POLARITY` | 计划 | `x-scale polarity is not calibrated` |
| `CALIB_WIDE` | 计划 | `the calibration port is wider than 1920` |
| `SIZE` | 计划 | `the writeback output size is not usable` |
| `PORT_OFF` | 执行 | `the port is not lit` |
| `NO_LAYER` | 执行 | `the port has no open layer` |
| `NOT_D0` | 执行 | `the adapter is not in D0` |
| `MMU_NOT_READY` | 执行 | `vop_mmu paging is not ready` |
| `PHYS_ACCESS_OFF` | 执行 | `DiagPhysAccess is not 1` |
| `FS_TIMEOUT` | 执行 | `waiting for the frame start timed out` |
| `FIFO_FULL` | 执行 | `the writeback FIFO was full` |
| `TAIL_DIRTY` | 执行 | `the buffer tail was written past the expected size` |
| `NO_CONTEXT` | 执行 | `the display context is absent` |
| `CALIB_BAD` | 执行 | `the calibration saw neither polarity reading` |
| `BAD_OP` | 执行 | `the operation is not one of calibrate, capture, read, release` |
| `READ_RANGE` | 执行 | `the read offset and byte count are outside the frame buffer` |
| `READ_NONE` | 执行 | `no capture has succeeded yet` |
| `READ_SIZE` | 执行 | `the read byte count does not fit the escape buffer` |
| `ALLOC` | 执行 | `the frame buffer pages or mapping are not available` |
| `NOT_LATCHED` | 执行 | `the writeback address registers did not take the written values` |
| `NO_WRITE` | 执行 | `the writeback wrote nothing into the frame` |

每个拒绝在日志里写对象（视频端口、缓冲区、请求）与取值，同一原因只写第一次，此后只计数。

## DSP-SCAN-WB-RUN 执行与 Escape

### 触发与输入

用户态经诊断 Escape 0xE10（`DISP_WB`）请求校准、取帧、读出或释放。信封 32 字节到 1 MiB、长度是 8 的倍数；权限是管理级与 Level 2（与 0xE04、0xE09、0xE0D 同），另要 `Parameters\DiagPhysAccess` = 1（每笔判定之前重读）。

请求给出操作号（1 校准、2 取帧、3 读出、4 释放）、显示口（0～1；0 是第一个口 VP2，1 是第二个口 VP1）、读出的字节偏移与字节数。出参固定部分 96 字节：端口与 VP、源与输出几何、行距、格式、两个缩放位、极性结论、成功取帧的序号、等到的帧开始次数、用时、尾段里不是哨兵的字节数、取帧前后系统中断 0 的写回三位与该口 `INT_RAW` 的后处理缓冲空位、失败时停在的步骤，以及这一笔的 `Status` 与原因码。读出时固定部分之后接读出的字节。字段表见 [诊断类 Escape 的参考](../../../kmd/diagnostics/diag-escapes/reference.md#0xE10%20DISP_WB)。

### 流程

1. 核前提：适配器在 D0；显示上下文在；端口在出帧（`RkgDispVpScanning`）；该口至少一个图层打开（桌面窗口或任一叠加窗口的使能位）；`vop_mmu` 分页就绪；x 缩放极性已定。任一项不成立就拒绝，原因写日志。校准请求跳过"端口在出帧"与"极性已定"两项，由它逐口挑的时候核。
2. 取 8 MiB 缓冲 `[0x00800000, 0x01000000)` 的使用权（第一次校准或取帧时取整段，重复调用不再取），整段填哨兵 `0x5A5A5A5A`。
3. 调 `RkgDispCalcWbPlan`。校准请求的极性结论尚未定时传厂商读法，输出宽取源宽的一半。
4. 寄存器序列在纯函数 `RkgDispCalcWbRun`（`dispout_wb_calc.c`）里，执行层只接钩子：VOP2 读写、中断同步整表写、等帧开始与逐步记录；主机单测接假寄存器运行同一份。先读下 `LUT_PORT_SEL`、`VAR_FREQ_CTRL`、`AUTO_GATING_CTRL`、系统中断 0 与 `INT_RAW`，`AUTO_GATING_CTRL` 清 bit31 与 bit11。
5. 预装填：按 `RkgDispCalcWbArmWrites`（`Enable` = 0）照厂商 `vop2_wb_commit` 的次序写 `LUT_PORT_SEL`（只改 `[9:8]`，立即生效）、`WB_YRGB_MST`（缓冲 IOVA）、`WB_CBR_MST`（缓冲 IOVA + 8,294,400，CbCr 停放处）、`WB_XSPD_FACTOR`、不带 bit0 的 `WB_CTRL0`、`VAR_FREQ_CTRL`（原值），最后写提交值：bit14 加本口提交位（`RkgDispCalcWbCommit` 的 `PORT`，VP2 是 0x4004C004）。整表在中断同步里写，与翻页串行。每个帧开始之后核对两个地址、因子与 `WB_CTRL0` 的 `[9:1]`（`RkgDispCalcWbLatched`），最多等两个帧开始。装不上就按 `NOT_LATCHED` 拒绝，打开表一笔都不写，写回始终没打开。备用写法 `PORT_SYS`（再加本口 sys 提交位，VP2 是 0x4044C044）不是厂商写法，缺省不试，只在诊断开关 `Parameters\DiagWbCommitSys` 为 1 时才试（见 [platform.md](platform.md#提交与生效)）。
6. 用 `INTR_CLR0` 的写掩码只清写回三位，再读一次作基线；按同一张表（`Enable` = 1，提交值沿用装上的那一种）写一遍，这一次 `WB_CTRL0` 带 bit0、`VAR_FREQ_CTRL` 置 bit3。每个帧开始之后核对 `WB_CTRL0` 的生效 bit0 为 1、地址与因子仍是写入值，最多等两个帧开始；没生效按 `NOT_LATCHED` 关闭并拒绝。
7. 使能生效之后才写关闭表 `RkgDispCalcWbOffWrites`：`WB_CTRL0` 的清使能、`VAR_FREQ_CTRL` bit3 的原值与只有 bit14 的 `0x4000C000`（厂商 `vop2_wb_disable`）。之后等帧开始，直到 `WB_CTRL0` 的生效 bit0 读回 0，最多两个；关闭生效时缓冲里是一整帧，轮询晚了只会多写一帧。两个帧开始都没关上按 `NOT_LATCHED`。超时同样写关闭表，再用失败收尾的预算等它关上。
8. 取帧之后再读该口 `INT_RAW` 的 `POST_BUF_EMPTY` 与系统中断 0 的两个 FIFO 满位，与第 6 步的基线比较新置起的位。系统中断 0 的 bit5（写回 DMA 完成）正常完成时必然置起，只记录、不参与判定。
9. 复原：`WB_CTRL0` 的生效 bit0 读到 0（写回已关）才把 `LUT_PORT_SEL` 写回原值。`vp_id` 立即生效，写回还开着时改它，写回会转去别的口接着写；因此关不上时 `LUT_PORT_SEL` 留在写回所选的口，写一行 `W`。`VAR_FREQ_CTRL` 只换回 bit3，`AUTO_GATING_CTRL` 只换回 bit31 与 bit11。
10. 判定（`RkgDispCalcWbJudge`，序列成功之后在锁内读缓冲）：帧区 `[0, 一帧字节数)` 全是哨兵按 `NO_WRITE` 拒绝，写回一个字也没写，不记极性、不留这一帧。写回没写时尾段同样全是哨兵，若按尾段判会被当成厂商读法记下，之后 4K 取帧会按 3840 宽写、越出 8 MiB 缓冲。其后新置起的 bit4、bit3 或 `POST_BUF_EMPTY` 按 `FIFO_FULL` 拒绝。尾段在校准请求时从半宽帧核到整帧末尾、在常规取帧时从期望字节数核到 CbCr 停放处的起点；校准据此给结论（两种都不是按 `CALIB_BAD`），取帧据此判 `TAIL_DIRTY`。停放处另数一次，被写时写一行 `W`。读完放锁。校准结论存进显示上下文，设备重启后清零。
11. 校准与取帧成功时各写一行 `I`：端口、VP、源与输出尺寸、两个缩放位、极性、等到的帧开始次数、用时、三位的前后值、尾段结论与停放处被写的字节数（`uv_guard_written`）；因 FIFO 满、尾段被写等原因拒绝时没有这一行，只有拒绝行。成败都另写两行追踪（`disp.wb: trace …`）：七个点上四个写回寄存器的回读、`dsp_vcnt`、三位、`POST_BUF_EMPTY` 与显示 IOMMU 组 0 的页错误累计，以及组 0 最近一次页错误的 `STATUS` 与 `page_fault_bus_id`，格式见[诊断 escape 参考](../../../kmd/diagnostics/diag-escapes/reference.md)。另写装载记录（`disp.wb: latch …`）：每种提交写法一行、打开一行、关闭一行、上下文一行。任何失败路径都按第 7 步与第 9 步收尾才返回；`Step` 记失败时停在的步骤（复原是收尾，不覆盖它；预装填与打开的两次等待都记 `WAIT_ON`）。

### 帧开始

帧开始用硬件的行计数，不新增中断源、也不改中断服务例程。`dispout_irq.c` 的每口计数只在 `FS_FIELD` 中断使能时递增，`ControlInterrupt` 关掉垂直同步上报后就停，不能作为可靠来源。改为读该口 `VP` 的 `SYS_CTRL_STATUS`（`0x060 + 4 × VP`）的 `[28:16]`（`dsp_vcnt`，扫描行查询模块读的同一个计数，见 `RkgDispGetScanLine`）：计数在 `0..VTOTAL−1` 里循环，看到它回绕（当前值小于上一次）即一个帧开始。全部等待共享一个总预算 `RkgDispCalcWbBudget`：2 × 最多等待次数 × (帧长 + 睡眠粒度)。最多等待次数缺省 6（预装填、打开与关闭各两个），开了 `DiagWbCommitSys` 是 8。帧长取 `PortPeriod100ns`，没有实测值时按 60 Hz 的 16.7 ms。睡眠粒度取 `KeQueryTimeIncrement`：1 ms 的睡眠实际按时钟中断取整（缺省 15.625 ms），高刷新率下每次等待至少一个睡眠粒度。失败收尾的关闭另有一份两次等待的预算，第一次用到时才起算。`VTOTAL` 读不到时不判回绕，按超时拒绝。

### 并发与缓冲

- 执行层在 PASSIVE 持 `Disp->Lock` 运行：写回寄存器与关闭排在扫描路径与关表之后，轮询期间没有别的线程改同一组寄存器。尾段哨兵核对也在同一把锁里读完再放锁：`RkgDispWbRelease` 取同一把锁之后才置空缓冲指针并还页，两者互斥。
- 缓冲是 vop_mmu 自管区的一段固定 IOVA，由本模块独占；同一时刻只做一次取帧，Escape 之间不排队。缓冲的页由 `RkgVopMmuSelfAlloc` 取（写合并映射，CPU 读到的是 DMA 写进内存的值），vop_mmu 自管槽位由 2 增到 3。
- 停设备、设备移除、进休眠与"释放"操作都放缓冲的使用权；分页未就绪时不退回物理地址，直接拒绝。

## 数据结构与归属

| 量 | 归属 | 生命周期 |
|---|---|---|
| 计划（`RKG_DISP_WB_PLAN`） | 栈上临时值 | 一次调用 |
| 极性结论与校准结论 | 显示上下文（`WbCalib`：0 没有、1 厂商读法、2 TRM 读法、3 两种都不是） | 设备启动到停止；设备重启清零 |
| 取帧缓冲的使用权 | 显示上下文（`WbVa` 与 `WbTaken`） | 第一次校准或取帧时取，释放、停设备、设备移除与进休眠时放 |
| 最近一次成功取帧与尾段结论 | 显示上下文（`WbHaveFrame`、序号、几何、`WbTailDirty`） | 下一次取帧覆盖；释放时清 |
| 缓冲页表 | vop_mmu | 分页就绪到停机 |

## 依赖

- 显示骨架与拓扑（`DSP-TOP`）：视频端口号与端口是否点亮。
- 显存管理（`KMD-MEM`）：vop_mmu 自管区的固定 IOVA 与页表；分页未就绪时拒绝。
- 诊断类 Escape（`KMD-DIAG`）：0xE10 的信封、权限与码表。
- 显示颜色（`DSP-CLR`）与 HDR 信号（`DSP-HDR`）：写回不能判的线上位深与信息帧由它们读寄存器判。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 画面回读走 VOP2 写回通道，经诊断 Escape 0xE10 交给用户态 | WDDM 没有显示输出回读的 DDI；本项目的诊断数据一律走驱动私有 Escape；0xE10 仍在 WDDM 段 | 在用户态直接读扫描缓冲；新加一个 DDI | [诊断类 Escape 的设计](../../../kmd/diagnostics/diag-escapes/design.md)；[诊断类 Escape 的参考](../../../kmd/diagnostics/diag-escapes/reference.md) |
| 写回只做单帧，不改中断服务例程 | RK3588 的厂商内核不用 oneframe 位，而是使能后在第 1 个帧开始关、第 2 个帧开始算完成 | 用 `wb_oneframe_mode`；在中断服务例程里加写回完成分支 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:17249-17295、4712-4853]；[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:4281-4304] |
| x 缩放位的极性先校准，按两种读法各取一次 | TRM 与厂商内核的源码对 bit7 的解释相反，选错时 4K 口会写出 3840×1080×4 字节，超出缓冲 | 直接照一种写法实现，错了再改 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5835-5840]；[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1163-1164]；[参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4583、4799] |
| 取帧缓冲用 vop_mmu 自管区的 `[0x00800000, 0x01000000)` | 这一段空着；8 MiB 正好装下最大输出 8,294,400 字节，尾部 23 页留给哨兵 | 复用蓝屏缓冲；每次临时分配连续物理内存 | `driver/vopmmu.h` 的 `RKG_VOPMMU_WB_BASE`、`RKG_VOPMMU_WB_SIZE`；`driver/vopmmu.c` 的 `RkgVopMmuSelfMap`、`RkgVopMmuSelfAlloc`；`driver/dispout_post.c` 的停机交回 |
| `WB_CBR_MST` 每次指到取帧缓冲的最后 23 页，地址先于使能一个帧开始装填 | 复位值 0 落在 vop_mmu 的保护区 `[0, 4 MiB)`；开发板两次在开机后第一次写回时报 `last iova 0x00000000 (write access)`，随后本口 `POST_BUF_EMPTY`。CbCr 通道与"使能、地址同一帧装"两种来由板上分不开，两处一起堵上，停放处被写另记一行 | 照厂商 RGB 时写 0；停放处被写按 `TAIL_DIRTY` 拒绝 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4795-4796]；[参考: driver/vopmmu.h:123-135]；开发板实测 |
| 4K 口按 x 缩小一半、y 隔行丢取 1920×1080 | 厂商的写回只支持 x 缩小与 y 减半，输出上限 1920×1080；Pixio 默认是 1920×1080 桌面拉伸到 3840×2160 时序 | 取 3840×2160 原始尺寸；只取局部窗口 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4459-4481、4560-4590、3447-3480] |
| 写回只用来判图层内容与叠加结果，线上格式读寄存器判 | 写回取的是叠加之后、后处理之前的 8 位数据，10 位被截成 8 位，证明不了位深、抖动、输出转换与信息帧 | 用写回值反推线上位深 | [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4770-4775]；[推断] |
| 取帧期间不许有新的 `POST_BUF_EMPTY` 或写回 FIFO 满 | 出图欠载即画面撕裂，任何一次都不允许；`fifo_thold` 说明写回 FIFO 不足门槛时会保持预扫描时序 | 只在取帧前后各看一眼状态，不判期间的置位 | [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5895-5899]；[推断] |
| 等帧开始读硬件的行计数 `dsp_vcnt` | 每口中断计数只在 `FS_FIELD` 使能时递增，`ControlInterrupt` 关掉垂直同步上报后就停；行计数由扫描产生，扫描行查询读的是同一个计数 | 用 `dispout_irq.c` 的每口计数；读 HDMI 控制器的状态 | [参考: driver/dispout_flip.c 的 RkgDispGetScanLine；driver/dispout_irq.c 的 RkgDispIsrSource] |
