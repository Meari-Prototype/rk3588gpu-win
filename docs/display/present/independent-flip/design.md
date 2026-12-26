# 直接翻转的设计

本文件写直接翻转的内核一侧：能力与段、可显示分配的段选择、每帧翻页的核对与降级、翻页诊断。系统怎样判定直接翻转支持见[翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md)。

## 概述

四个微模块按调用顺序配合：

1. 适配器初始化时，`DSP-PRES-IFLIP-CAP` 决定报不报 `SupportDirectFlip` 与 `FlipIndependent`，为光圈段（段 1）加 `DirectFlip` 标志，并在段长低于门槛时写警告。
2. 应用建共享可显示资源时，`DSP-PRES-IFLIP-SEG` 决定分配的段与读/写集合，以及报不报 `CpuVisible`。
3. 每次翻页，`DSP-PRES-IFLIP-CHK` 先核提交模式，再按 `hAllocation` 的分配记录核对；不兼容时降级。
4. 打开诊断开关时，`DSP-PRES-IFLIP-TRC` 把每个翻页 DDI 调用（层 0）与多平面翻页写通的叠加层记进无锁环形，类别转变按源与层另记一张表。

四个微模块共用 `RKG_DISP` 里的计数与诊断结构；能力、段选择与核对函数都是纯函数，主机单测与内核用同一份代码。

## DSP-PRES-IFLIP-CAP 能力与段门槛

### 触发条件

当系统查询适配器能力、查询段描述符或翻页 DDI 收到提交模式时，分别进入本节的能力、段与模式判定。

### 流程

1. 能力：`GpuDisplay` 为 1 且 `vop_mmu` 就绪时，`RkgDispCalcDirectFlipCaps` 把 `SupportDirectFlip` 与 `FlipIndependent` 都置 1；否则都置 0。`RkgQaiDriverCaps` 填 `DXGK_DRIVERCAPS`，日志行另写两个值。光圈段带 `DirectFlip`。
2. 段标志：`RkgDispCalcSegFlags` 在显示功能打开时把 `DirectFlip`（0x400）并进光圈段的基础标志；`RkgDispCalcApertureSeg` 合成光圈段标志字（0x00080585）。VidMm 只在带这个标志的段里为直接翻转的分配钉页并扫描。
3. 段大小：光圈段簿记上限 `vop_mmu` 未就绪时 256 MiB，就绪时 1 GiB，与段描述符 `CommitLimit` 同值。
4. 段门槛：`RkgDispCalcDirectFlipSegOk` 把光圈段上报系统的段长与门槛（`RKG_DISP_DFLIP_REQ_MB`，200 MB）比较。低于门槛时写一行警告，写出段大小与门槛。`SupportDirectFlip` 照报，系统在适配器初始化时自己清 0。
5. 提交模式：`RkgDispCalcDirectFlipMode` 核格式是 `D3DDDIFMT_A8R8G8B8` 或 `X8R8G8B8`、行距装得下一行、整面字节数小于 4 GiB。任一项不满足时，这次翻页返回 `STATUS_INVALID_PARAMETER`，不写硬件。

### 并发与加锁

- IRQL：能力与段在适配器初始化或启动设备时判定，PASSIVE；提交模式在翻页 DDI 里判定，DISPATCH 或 DIRQL。
- 持有的锁：纯函数不获取锁；调用方只读已确定的开关与段状态。

## DSP-PRES-IFLIP-SEG 可显示分配的段选择

### 触发条件

当 `RkgDxgkCreateAllocation` 收到一条分配、且标准分配类型或私有标志表明它可能是主表面或可显示资源时，进入本节。

### 流程

1. 识别输入：标准分配类型是 `SHAREDPRIMARYSURFACE`，或私有标志带 `F_SCANOUT`，是主表面；私有标志带 `F_DISPLAYABLE`，是可显示候选；同时带 `F_NO_CPU_VISIBLE` 的是修正档。
2. 全部可上屏的分配都放光圈段：段 1、集合 0x1、报 `CpuVisible`，主表面与能扫描的可显示候选取 HIGH；不能扫描的可显示候选仍放段 1 并记 `Demoted`。修正档的 `F_NO_CPU_VISIBLE` 不再改变段与可见性。
3. 可显示候选的换算格式（`RkgSurfDxgiToD3dddi` 的结果，来自资源级私有数据 `RKG_SURF_PRIV`）不是 `A8R8G8B8`、`X8R8G8B8`、`A8B8G8R8`，或没有合格的表面描述（格式 0）：降回普通共享——仍首选段 1、集合 0x1、报 `CpuVisible`，出参 `Demoted` 记 1。`CreateAllocation` 据此写一行降回原因（分配、格式的 DXGI 原值与换算值、私有标志），同一原因只写第一次。声明可显示能力后驱动要保证可显示分配能被扫描，扫描不了的格式不占光圈段，交给 dwm 合成。
4. 主表面的优先级高于可显示候选。两条都带时仍按主表面处理。

### 为什么共享可显示缓冲不报 CpuVisible

共享建分配在 dxgkrnl 里恒带 Shareable 内部位。当分配同时报 `CpuVisible`、读/写段集合又含非光圈段时，dxgmms2 以 triage 2634 拒绝。退役连续块后段集合只有光圈段 1（`0x1`），这一条不再命中；共享可显示分配报 `CpuVisible`，集合全为光圈段。

置 `Flags.Primary` 是另一件事：内核固定直接翻转缓冲时要求每个分配带“直接翻转主表面”内部位（分配内部标志 `0x2000`）。该位只在用户态置 `Primary`、运行时建分配带 `CreateShared` 与 `SwapChainBackBuffer`、设备不是旧模式、适配器保留 `SupportDirectFlip` 时置位。用户态对带非间接主表面描述的建资源恒置 `Primary`（`UmdPolicy.h` 的 `SharedAllocPlanFor`），没有开关。

### 并发与加锁

- IRQL：PASSIVE，建分配路径本来就在 PASSIVE。
- 持有的锁：纯函数不获取锁，调用方在分配构造阶段填字段。

## DSP-PRES-IFLIP-CHK 翻页核对与降级

### 触发条件

当翻页 DDI 收到 `SetVidPnSourceAddress` 或带多平面叠加的版本时，在提交模式核对与地址核对之后、写硬件之前，进入本节。

### 流程

1. 用 `RkgAllocQueryFlip` 只读 `hAllocation` 的分配记录快照。这段代码在 DISPATCH 或 DIRQL 上执行，不获取锁、不分配内存、不写日志。
2. `RkgDispCalcFlipClass` 分类：标准分配类型是 `SHAREDPRIMARYSURFACE`，或私有标志带 `F_SCANOUT`，是 dwm 主表面；否则私有标志带 `F_DISPLAYABLE`，是可显示分配；其余是其它。共享表面的格式原值不改分类。
3. `RkgDispCalcDirectFlipAlloc` 比较：宽、高、行距、格式都要与当时的提交模式相同。路径旋转不是 IDENTITY 时，只有可显示分配判不兼容；主表面由 dwm 合成旋转后上屏，其它分配不是直接翻转的对象。
4. 记录没填（宽、高、行距、格式任一为 0）时不判不兼容：读不到记录不能冻结桌面。这次翻页照原路径写硬件，分类记其它，每种原因第一次写一行。
5. 兼容时维持原有的写路径。不兼容且是每帧翻页（`ContextCount` 非 0）时降级：不写任何寄存器，把本次地址记成已扫（`PendingPa` 清 0、`ScanPa` 取本次物理地址、`ScanSeq` 取 `CommitSeq`），`FlipCount` 加一，仍然返回 `STATUS_SUCCESS`。
6. 模式切换（`ContextCount` 为 0）不降级，仍按原路径写硬件。

降级的原因是：翻页被拒时系统每帧重发同一帧，dwm 会一直等待。把地址记为已扫能让 dxgmms2 按地址匹配推进这次翻页，画面停在上一帧，但系统不会停止响应。

### 并发与加锁

- IRQL：DISPATCH 或 DIRQL。翻页多在 DIRQL 进来，`GpuLog` 在那里通常被丢弃。
- 持有的锁：不获取锁；计数用 `InterlockedIncrement` 维护。
- 日志：完整原因行只在 DISPATCH 或更低的 IRQL 留在日志里；上板主要看停设备计数行的 `flip_downgraded`、`downgrade_<key>` 与 `flip_no_record`。

## DSP-PRES-IFLIP-TRC 翻页诊断

### 触发条件

当 `Parameters\FlipTrace` 非 0 且驱动加载完成时，分配两份记录。之后每次翻页 DDI 调用为层 0 写一条环形记录；第 3 版多平面翻页每写通一层叠加层，再为这一层写一条。某个源某一层的分类变化时写一条转变记录。

### 流程

1. 翻页环形 `RKG_DISP.Flip.FlipTrace` 有 1024 条、每条 40 字节、共 40 KiB。每条记层号、窗口、分配句柄、私有标志、分类（含拒绝占位）、标准分配类型、段集合与最近驻留段、归属进程 PID、状态位（每帧或模式切换、`IndependentFlipExclusive`、降级、记录读不到、拒绝）与物理地址。
   - 层 0（桌面层）：来自普通的设扫描地址与多平面翻页的层 0，由 `RkgDispFlipApply` 记；源 2（DP）的每帧翻页由 `RkgDispFlipDp` 记，窗口是 CLUSTER0。窗口取本帧要写的第一个口的桌面窗口，地址是换算后的物理地址。拒绝路径也记一条，层号 0、窗口 none。
   - 叠加层（层 1、层 2）：只来自第 3 版多平面翻页，由 `RkgDispFlipTraceOverlays` 记。调用点有两处：只写叠加窗口的 `RkgDispMpoOverlayFlip`，以及翻页本体每帧路径中写叠加窗口的那一支。记录时机是写清单进了影子寄存器之后；口关着或源不可见、直接记成已扫时同样记。这次关掉或没提的层不记。分类与层 0 用同一套规则：按平面上下文数据的 `hAllocation` 读分配记录快照（`RkgAllocQueryFlip`），分成 dwm 主表面、可显示分配或其它。窗口是写表选的窗口，地址是写表计算得到的 MST（线性布局是缓冲首地址，AFBC 布局是头的首地址）。
2. 类别转变表 `RKG_DISP.Flip.FlipTrans` 有 64 条，按（源、层）分别判转变，每个（源、层）的第一笔也算一条。层 0 出现 `dwm primary surface -> displayable allocation`，或叠加层第一次出现 `none -> displayable allocation`，表示应用缓冲到了扫描。层 0 第一笔的上一个分类写 `other`，叠加层写 `none`。
3. 类别转变发生时现场写一行 `I` 级日志；DIRQL 的那条由停设备转储补。
4. 停设备时，`RkgDiagLogCounters` 依次写出：`disp present counts` 行（只在有过 Present 调用时写）；`disp flip counts` 行；转变表全量（`I`）；环形尾部 128 条（`D`）。`disp flip counts` 行只在开关开着时写，与 Present 调用次数无关，共九格：`layer0_*` 三格取层 0 的分类计数，与 `disp present counts` 的 `flip_dwm_primary`、`flip_displayable`、`flip_other` 同值；`layer1_*`、`layer2_*` 取叠加层的分类计数。dwm 的帧走第 3 版多平面翻页时没有 Present 调用，`disp present counts` 行不出现，分类计数只能从这一行读到。一次转储最多约 200 行，不会刷满日志环。
5. 开关缺省关。关时不分配记录、不读叠加层的分配记录、不计叠加层的数，也不写 `disp flip counts` 行；打开时开机多一行 `disp: flip trace on`。

### 并发与加锁

- IRQL：记录可发生在任意 IRQL；每个调用只写自己的槽，不加锁、不分配。叠加层的分类计数与每个（源、层）的上一个分类都只用 `Interlocked*` 读写。转储在 PASSIVE。
- 叠加层的"上一个分类"存"分类 + 1"，0 表示还没有翻过页：`RKG_DISP` 整块分配时清零，这个值就是初值。
- 记录复用：环形按序号覆盖最旧的记录；转储只读，不改记录。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 日期 | 依据 |
|---|---|---|---|---|
| `SupportDirectFlip` 与 `FlipIndependent` 在同一条件报告 | 两项查询在适配器初始化后就固定，条件都是显示打开且 `vop_mmu` 就绪。因此由同一个纯函数决定。 | 分别判断，或按分配类型报告 | 2026-10-26 | 开发板实测 |
| 光圈段加 `DirectFlip` 标志 | VidMm 只在带这个标志的段里为直接翻转的分配钉页并扫描；不加就固定不到光圈段。可上屏的分配都在光圈段，由它带这一位。 | 只报能力、不加段标志 | 2026-10-25 | 开发板实测 |
| 就绪后光圈段长 1 GiB，直接翻转门槛不再按光标扣减判断 | 带 `DirectFlip` 的是整段光圈，硬件光标在自管区、不从段尾扣；1 GiB 远高于门槛。 | 就绪时沿用 256 MiB 的簿记上限 | — | 代码 |
| 共享可显示缓冲放光圈段、`CpuVisible` 按计划填报 | 共享分配带 CpuVisible 时段集合必须全为光圈段；可显示分配的段集合恒为光圈段 1/0x1，`CpuVisible` 按分配计划填报。 | 保留首选段 1、集合 0x3、报 CpuVisible | 2026-10-27 | 开发板实测 |
| 带非间接 `pPrimaryDesc` 的共享可显示缓冲置 `Flags.Primary` | 内核固定直接翻转缓冲时要求分配带“直接翻转主表面”内部位；缺这一位时固定失败、同一帧退出直接翻转。因此缺省置位并填 `VidPnSourceId`。 | 不置 Primary，只依赖 `VidPnSourceId` | 2026-10-27 | 开发板实测 |
| 每帧翻页按分配记录核对 | 提交模式只能说明目标模式，不能说明这次要扫的缓冲；分配记录有宽高、行距与格式。因此逐项比较。 | 只核提交模式，不看分配记录 | 2026-10-27 | 开发板实测 |
| 不兼容时降级，不拒绝 | 拒绝或不报完成会让系统每帧重发同一帧，dwm 一直等待。因此不写硬件、把地址记为已扫、仍然报完成。 | 返回失败等待上层重试 | 2026-10-27 | 开发板实测 |
| 旋转只对可显示分配判不兼容 | 主表面由 dwm 合成旋转后上屏，其它分配不是直接翻转对象；只有应用缓冲直接扫描时方向会错。因此按分类判。 | 所有分配都按旋转判 | 2026-10-27 | 开发板实测 |
| 记录读不到时不判不兼容 | 读不到记录不能说明缓冲真的不兼容，判错会冻结桌面。因此照原路径写硬件，只记分类与首行日志。 | 记录不可用时按不兼容降级 | 2026-10-27 | 开发板实测 |
| 诊断用无锁环形与转变表 | 翻页多在 DIRQL 进来，`GpuLog` 在那里被丢弃，逐条日志到不了日志环。因此任意 IRQL 只写自己的槽，停设备时转储。 | 每帧写日志 | 2026-10-27 | 开发板实测 |
| 诊断开关缺省关 | 记录占 40 KiB，平时不需要；只在排障时打开。因此缺省不分配、不写。 | 常开 | 2026-10-27 | 维护者决定 |
| 叠加层的翻页也进诊断，计数行不依赖 Present 调用 | 多平面叠加打开时，应用缓冲可以由叠加层扫出，层 0 一直是 dwm 主表面；dwm 的帧走第 3 版多平面翻页，没有 Present 调用。只记层 0、计数只挂在 `disp present counts` 行上时，这种直接翻转在诊断里看不到。因此叠加层按（源、层）分开记，计数另起一行。 | 只记层 0；计数行照旧要求有 Present 调用 | 2026-11-17 | 开发板实测 |

## 限制

- 直接翻转需要光圈段（段 1），且带 `DirectFlip` 标志的段合计不小于 200 MB；段小于门槛时系统清掉 `SupportDirectFlip`，驱动收不到这次清除的通知。
- 提交模式必须 32 位 RGB、行距装得下一行、整面小于 4 GiB；否则翻页返回 `STATUS_INVALID_PARAMETER`。
- 分配记录读不到时不冻结桌面，但也不核对；这时无法保证扫描的缓冲与提交模式一致。
- 降级后画面停在上一帧，直到下一次兼容的翻页或模式切换。
- `FlipTrace` 打开后一次转储最多约 200 行；环形只保留最近 1024 条翻页记录。
