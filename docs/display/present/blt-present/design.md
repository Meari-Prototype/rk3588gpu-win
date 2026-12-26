# blit 与颜色填充类 Present 的设计

本文件写 Blt 与 ColorFill Present 的两条路线：空上下文里由 CPU 执行的两段式流程、普通上下文里由 GPU 拷贝的登记与每帧命令流。寄存器与扫描地址见[翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md)。

文中的 `[SDK: …]` 行号对应 WDK 10.0.26100.6584 与 SDK 10.0.26100.1。

## 概述

一次 Blt 或 ColorFill 按上下文分成两条路线：

1. 空上下文（开机画面与 GDI 路径）：`RkgDispBltPresent` 只校验并记录，把要做的拷贝或填充写进 `pDmaBufferPrivateData`，再往 `pDmaBuffer` 写 16 字节标记并前移指针。这个 Present 的 DMA 随后在空上下文的提交里按序执行，`RkgSubmitNull` 用 CPU 完成像素复制。
2. 普通上下文：上下文经 Escape 登记过拷贝模板时，`RkgDispPBltPresent` 在 Present 里为每个子矩形写一块参数与四条指令（参数块在前），模板流（用户态编好的拷贝程序）在应用自己的队列上执行。没有登记时返回 `STATUS_NOT_SUPPORTED`。

两条路线共用分配布局探测、打开句柄查询与矩形核对。记录、参数块与提交私有数据都是定长结构，布局在 `driver/dispout_scan_k.h`（经 `driver/dispout.h` 包含）与 `driver/rk3588gpu_wddm.h` 中定义，编译期断言保证与用户态契约同值。

## DSP-PRES-BLT-REC 呈现校验与记录

### 触发条件

当 `Flags.Blt` 或 `Flags.ColorFill` 置位、`Dev->Disp` 非空、上下文是空上下文时，`RkgDxgkPresentStub` 调用 `RkgDispBltPresent`。

### 流程

1. 取源与目的。联合体按 `pAllocationInfo` 解释：源在索引 1、目的在索引 2，每项 0x20 字节 [SDK: shared/d3dkmddi.h:234-250]。读哪几项由纯函数 `RkgDispCalcBltItems`（`driver/dispout_calc.c`）只按标志决定：Blt 读源与目的两项，ColorFill 与其余只读目的。项数 `NumSrcAllocations`/`NumDstAllocations` 是上下文分配的个数，系统对应用的位块呈现填 0，不作为拒绝依据（依据见[参考](reference.md#项数与布局的查证)）。读到的打开句柄要能经 `RkgAllocQueryOpen` 查到分配记录，否则拒绝，拒因写出是哪一项与句柄值。每种呈现（Blt、ColorFill）第一次到达时记一行系统给的两个项数（只作对照）。
2. 核对标志。只接受 `Flags.Value` 的 `0x1`（Blt）或 `0x2`（ColorFill）单个位；两个都置位、色键、旋转、`LinearToSrgb`、除 `BltStereoUseRight` 外的立体位、多平面叠加、保留位与 `MultipassOffset` 非 0 都拒绝；`BltStereoUseRight` 必须与 Blt 同置，源是立体分配时只把源地址加右视图偏移。
3. 用打开句柄取分配记录，先核对两块表面的布局：只有线性（`RKG_DISP_LAYOUT_LINEAR`）可以按 32 位字读写；AFBC 与认不出的布局返回 `STATUS_NOT_SUPPORTED`，原因串 `surface layout not linear (only linear)`。布局之后核对格式是 `D3DDDIFMT_A8R8G8B8`（21）或 `X8R8G8B8`（22），宽高非 0，行距是 4 的倍数且装得下一行，段号是 1（系统内存）或 2（可扫描块）。布局排在最前：AFBC 表面的行距是超块行距，先核几何会把它误报成参数不合格。
4. 核对矩形。源与目的矩形都要完全落在各自表面内、尺寸相等、非空；子矩形必须完全落在 `DstRect` 内。不满足就拒绝，不做静默裁剪。
5. 把每个目的子矩形记成一条 op。`OpCount` 最多 6；超过返回 `STATUS_NOT_SUPPORTED`，不截断。
6. 往 `pDmaBuffer` 写 16 字节的 `RKG_DISP_BLT_DMA_CMD`，前移 `pDmaBuffer` 16 字节，`DmaSize` 不改。`DmaSize` 小于 16 字节时返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`；`pDmaBuffer` 为空时返回 `STATUS_INVALID_PARAMETER`。
7. 最后写记录的 `Size` 与 `Magic`。中途拒绝时 magic 保持 0，私有数据里不会留下可执行的半条记录。

DMA 标记的布局：

| 偏移 | 字段 | 值 |
|---|---|---|
| 0 | `Magic` | `0x414D4442`（`'BDMA'`） |
| 4 | `Size` | 16 |
| 8 | `Kind` | 1 = Blt，2 = ColorFill |
| 12 | `Reserved` | 0 |

这条命令不执行。系统在 `DxgkDdiPresent` 返回后核对 `pDmaBuffer` 已前移、`DMABufferLength` 大于 0；不满足时记 triage 9448、9497。空上下文没有硬件队列，这条 DMA 只经 `SubmitCommandVirtual` 回到 `RkgSubmitNull`。

记录结构 `RKG_DISP_BLT_REC` 占 336 字节，正好填满空上下文的私有数据：

| 字段 | 含义 |
|---|---|
| `Magic` / `Size` | `0x544C4244`（`'DBLT'`）与结构大小；执行前先核，不符就当没有记录 |
| `Kind` | 1 = Blt，2 = ColorFill |
| `Layout` | 1 = `pAllocationInfo`（唯一的读法），只用于日志 |
| `SrcSeg` / `DstSeg` | 分配记录里的段号：1 = 系统内存，2 = 可扫描块 |
| `SrcSysSeg` / `DstSysSeg` | 系统在联合体里提供的 `SegmentId`，只用于对照日志 |
| `SrcWidth` / `SrcHeight` / `SrcPitch`、`DstWidth` / `DstHeight` / `DstPitch` | 像素尺寸与字节行距 |
| `SrcVa` / `DstVa` | 分配起点的 GPU VA |
| `DstPa` | `pAllocationInfo` 提供的目的物理地址；0 表示没有 |
| `hKmdProcess` | 源 GPU VA 所属的 KMD 进程，执行时用它取页表根 |
| `Ops[6]` | 每条含源与目的矩形、ColorFill 颜色 |

### 分配布局

系统在 WDDM 1.2 及以上的 Blt 与 ColorFill 路径上填 `pAllocationInfo`：`DXGK_PRESENTALLOCATIONINFO[3]`，源在索引 1、目的在索引 2。字段依次是打开句柄、`AllocationVirtualAddress`、`PhysicalAddress`、`SegmentId`（WORD）与 `PhysicalAdapterIndex`。

系统提供的 `SegmentId` 不能用。开发板实测：两个 `SegmentId` 都是 0，目的的 `PhysicalAddress` 也是 0。段号改从打开句柄对应的分配记录取：`RkgAllocQueryOpen` 返回 `ResSeg`（最近一次驻留通知的段）与 `PreferredSeg`（创建时定的段），`ResSeg` 非 0 时用它，否则用 `PreferredSeg`。退役前板上读数：目的分配在段 2、源分配在段 1。

### 并发与加锁

- IRQL：PASSIVE。`DxgkDdiPresent` 的声明就是 PASSIVE。
- 持有的锁：不获取 `PagingLock`，只写自己的 DMA 缓冲与私有数据。
- 记录复用：执行后清 `Magic`，下一次提交复用私有数据时不会重复执行。

## DSP-PRES-BLT-EXEC 空上下文执行与地址换算

### 触发条件

当空上下文的提交带私有数据、头 32 位是 `'DBLT'`、`Size` 等于记录大小时，`RkgSubmitNull` 在 `PagingLock` 内、`RkgRetireCompleteNow` 之前经 GDI 执行端 `RkgHwqExecGdiRecord` 调用 `RkgDispBltExecute`。

执行端先把整条记录拷到栈上，与 `RkgDispBltPresent` 写好记录时当场登记的那一份（栈上的记录，不从私有数据读回）逐字节比对；只有与某一条登记相同才执行，执行的是这份拷贝，一条登记只执行一次。登记与比对的规则见[硬件队列提交与进度栅栏](../../../kmd/hw-scheduling/hwq-submit/design.md)的"`'DBLT'` 记录的登记"。原因：记录里的 `hKmdProcess` 与两个 GPU 地址决定写哪些物理页，执行端不能执行驱动没有写过的记录。

### 流程

1. 核 `Magic`、`Size`、`Bpp`、`Kind` 与 `OpCount`；任何一项不符就记执行失败。DMA 长度不参与判断，`DmaBufferSize` 为 0 也执行。
2. 再核记录里的矩形。记录在 Present 时已核过，执行前再核一次，防止私有数据被改写后越界写主表面。
3. 源按物理地址读（`RkgDispBltReadVa`）：用 `RkgProcessQueryPt` 取分页进程的 4 级页表根，逐行逐页走表得到物理地址，页内一次 `MmCopyMemory(MM_COPY_MEMORY_PHYSICAL)` 读进一个非分页中转缓冲（每个 op 一个，按行复用）。读之前核页首对齐、40 位可寻址范围、整页在 `MmGetPhysicalMemoryRanges` 的 RAM 里（判据是纯函数 `RkgDispCalcBltSysMapPage`）；读回来的字节不足就判失败：失败的那一行与它之后的行都不写，已经写进目的的行不回滚（同 `bstor.c` 的先例"先读一次，读不全就不写"）。要连前面已写的行都不落地，得先把整个矩形读进中转缓冲，那要 `Width × 4 × Height` 的非分页内存（4K 一行 8 KB、一屏 33 MB），不做。这一侧不建 MDL、不建系统映射。不能用 `MmGetVirtualForPhysical`：ARM64 上它可能返回用户进程里的地址。
4. 目的要写，仍经系统内存一侧的 MDL 系统映射写当前物理页 —— 没有按物理地址写的入口（见本节下面的"为什么只有源的读能按物理地址做"）。
4a. 目的侧的映射建好之后立刻重走一遍页表复核（`RkgDispBltSysMapVerify`，逐页比 `RkgDispCalcBltSysMapPageMoved`）：有页已经换走就拆映射、按原因 `system memory pages moved before the mapping was built` 失败，这一个 op 一个像素都不写（之前的 op 已写入，不回滚）。复核之前要清掉走表的叶表缓存，否则比的是同一份缓存。
4b. 拆映射一律经 `RkgDispBltSysUnmap`：解除映射、清掉借来的 `MDL_PAGES_LOCKED`、释放 MDL。借来的标志只在一次目的映射内存在。
5. 按 op 做 32 位字行拷贝或颜色填充。每个 op 的目的写入完成后继续下一个；任一 op 失败，之前的 op 已经写入，不回滚。
6. 第一个 op 的目的写完后执行一次 `KeMemoryBarrier()`（目的可能是 WC 映射，读回前先让写入可见）。
7. 抽样：在第一个 op 的源与目的矩形里按固定 8×8 网格各取 64 个点，数非零的 32 位像素。源在拷贝前读，目的在拷贝后读；颜色填充没有源，源抽样恒为 0/64。抽样只读已映射的内存，不影响拷贝结果。

### 地址与顺序

- 源与目的都按分页进程页表走 MDL 系统映射；分配换出到系统内存时也写当前物理页。
- 屏幕到屏幕 Blt（源和目的同为光圈段）仍被拒绝。
- `vop_mmu` 就绪之后扫描缓冲在光圈的 IOVA 空间：Present 的段号对照行按 IOVA 记目的地址，与两个源当前扫描的地址是同一个口径。
- 顺序保证的范围是同一个空上下文的提交链，以及 `PagingLock` 保护的分页包与空包。它不等其他 GPU 上下文上对同一目的的未完成写入。若以后有 GPU 上下文同时写同一目的，需要额外的 fence 或等待。

### 为什么只有源的读能按物理地址做

- 源是只读的，按物理地址读没有障碍：`MmCopyMemory` 的源可以是物理地址（`SourceAddress` 是 `MM_COPY_ADDRESS`，`Flags` 取 `MM_COPY_MEMORY_PHYSICAL` [SDK: km/ntddk.h:10796-10805]）。不建 MDL、不建系统映射，Driver Verifier 的 `0xC4/0x85` 在这一侧无从触发。页在真正读之前才走表，走表与读之间只有一次拷贝的距离；页仍由 VidMm 持着、并由携带这条记录的那笔提交引用。
- 目的写不了（VidMm 的页）：`MmCopyMemory` 的目标是虚拟地址（`TargetAddress` 是 `_Out_writes_bytes_ PVOID`），没有"按物理地址写"的入口。而这些页属于 VidMm 的光圈段分配，本驱动也拿不到可锁住它们的内核 VA —— `DXGK_PRESENTALLOCATIONINFO` 只给打开句柄、GPU VA 与物理地址 [SDK: shared/d3dkmddi.h:234-274]；活得比一次 DDI 更长的 VidMm MDL 也拿不到（`DXGKARG_BUILDPAGINGBUFFER.MapApertureSegment.pMdl` 是那次 `MAP_APERTURE_SEGMENT` 调用的入参，而且只有被映进光圈的分配才有）；`MmProbeAndLockPages` 要一个这些页的内核 VA，`MmGetVirtualForPhysical` 在 ARM64 上给的是用户进程地址；`MmMapIoSpace`/`MmMapIoSpaceEx` 映射 RAM 没有依据，不用。
- 于是目的侧分两条支路（`RkgDispBltMapSys`）：
  - **目的页归本驱动所有时按自留区写**（`paging.c` 的 `RkgPgOwn*`）：一块驱动自己分配的页（`MmAllocatePagesForMdlEx` 给出的页已锁）与它的一份系统映射，一次建立、活到设备停止。目的整段都在块里时按块内映射写 —— 不建 MDL、不自置也不借 `MDL_PAGES_LOCKED`，页也不会在建映射与写之间被 VidMm 收回（页本来就归本驱动）。Driver Verifier 在这一侧无从触发。块由 `RkgDispBltOwnEnsure` 在第一笔执行时建一次。
  - **目的页归 VidMm 时回退**：自建 MDL 并借 `MDL_PAGES_LOCKED`。Driver Verifier 在 `MmMapLockedPages*` 处报 `0xC4` 参数 `0x85`（"the caller hasn't locked down the MDL pages"），不开 Verifier 时页在建映射与写之间被 VidMm 回收会让映射悬空。借来的标志只在一次映射内存在（`RkgDispBltSysUnmap` 收尾时清，失败路径也清），映射建好立刻复核（4a）；第一次走进这一支时写一行 `W` 说明这两点，`RkgDispBltOwnMissed` 另写一行说明为什么没走自留区。
- 让目的表面真的落进自留区，得让 VidMm 把呈现的主表面放进驱动自管的段（`qai.c` 报段 + `alloc.c` 的 `PreferredSegment`/段集合），并把段内地址换成光圈 IOVA —— 后一半落在 `dispout_flip.c`/`dispout_mpo.c`（三处 `Ctx->SegmentAddress` 原样进 VOP2），不在这一支的改动范围里。把整条拷贝交给 GPU 是另一条出路（要空上下文有硬件队列，`DSP-PRES-BLT-REG` 的拷贝模板已经存在）。

### 并发与加锁

- IRQL：PASSIVE。`MmCopyMemory` 与 MDL 映射都要求 PASSIVE。
- 持有的锁：`Dev->PagingLock`，由 `RkgSubmitNull` 持有。
- 完成顺序：拷贝在 `RkgRetireCompleteNow` 之前；失败不回滚已提交的 DMA，只把 Present 计为拒绝并写日志。

## DSP-PRES-BLT-REG 呈现 GPU 拷贝的登记与命令编码

### 触发条件

当用户态驱动经渲染类 Escape `0xC41`（`RKGPU_FN_PRESENT_BLT_REG`）把 `RKG_PRESENT_BLT_REG` 传入交帧用的普通上下文时，`RkgEscPresentBltReg` 核字段并把副本记进上下文。

### 流程

1. 核载荷：魔数、版本（1 或 2）、`Flags` 为 0、队列号小于上下文的队列数、工作组尺寸 4～1024 且是 4 的倍数、两段模板流的 GPU 地址非 0、长度 1～4096、源格式是 32 位 RGB 的四个值之一。
2. 第 2 版另收 10 位源格式 `D3DDDIFMT_A2B10G10R10`（31），并要求 `Reserved` 里的 10 位转换模板流长度在 1～4096。
3. 只收普通上下文。系统上下文与空上下文返回 `STATUS_INVALID_PARAMETER`。
4. 同一上下文再次登记就覆盖旧副本；载荷长度为 0 表示清除；上下文销毁时释放副本并写一行日志。
5. 每帧由 `RkgPbltRegCopy` 在自旋锁内把副本拷到栈上，之后只在栈上使用。

载荷布局（48 字节）：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Magic` | `0x50424752`（`'PBRG'`） |
| 4 | `Version` | 1 或 2 |
| 6 | `SrcFormat` | 源后备缓冲的 `D3DDDIFMT_*`：21、22、32、33；第 2 版另收 31 |
| 8 | `Flags` | 保留，必须为 0 |
| 12 | `GroupSize` | 一个工作组的调用数，4～1024 且是 4 的倍数 |
| 16 | `QueueIndex` | 模板流登记在哪条队列，用于核对与日志 |
| 20 / 24 | `TemplateSize` / `SwapSize` | 普通模板流与红蓝交换模板流的字节数，1～4096 |
| 28 | `Reserved` | 第 1 版为 0；第 2 版是 10 位转换模板流的字节数 |
| 32 / 40 | `TemplateVa` / `SwapVa` | 两段模板流的 GPU 地址，非 0 |

- 第 1 版只有普通与红蓝交换两段模板流。第 2 版多带一段 10 位转换模板流：长度放在 `Reserved`，地址不占字段，按 `SwapVa + align64(SwapSize)` 派生。三段模板流在同一页分配里逐项按 64 字节对齐，派生式与用户态排版一致。登记核对因此要求 `TemplateVa` 与 `SwapVa` 都按 64 字节对齐、各段整段在 48 位地址之内，第 2 版另要求派生出的转换流整段在 48 位之内；不符时拒绝（`template stream`），拒绝行写出载荷原值（`RkgDispCalcPBltRegCheck`）。
- 内核只核字段是否自洽，不核模板流的 GPU 地址有没有映射：映射属于用户态的地址空间，由用户态负责。

### 模板选择

| 源 | 目的 | 模板 |
|---|---|---|
| 8 位两族 | 同族 | 普通 |
| 8 位两族 | 另一族 | 红蓝交换 |
| 10 位（31） | 10 位（31） | 普通，不缩位 |
| 10 位（31） | 8 位两族 | 10 位转换，按参数块的目的字节序写出 |
| 8 位 | 10 位 | 不做，返回 `STATUS_NOT_SUPPORTED` |

8 位两族指 `A8R8G8B8`、`X8R8G8B8`（`D3DDDIFMT` 21、22，内存序 B、G、R、A）与 `A8B8G8R8`、`X8B8G8R8`（32、33，内存序 R、G、B、A）。32、33 是分配记录里 `R8G8B8A8` 族换算后的值：用户态建分配时填 DXGI 的 `R8G8B8A8_UNORM`/`_SRGB`，内核的 `RkgSurfDxgiToD3dddi` 换成这两个值；87、88 是 DXGI 的 `B8G8R8A8_UNORM`/`B8G8R8X8_UNORM`，不会出现在分配记录里。10 位源格式在分配记录里是 31：用户态建分配时 `RKG_SURF_PRIV.Format` 填 DXGI 原值 24（`R10G10B10A2_UNORM`），内核的 `RkgSurfDxgiToD3dddi` 转成 31。

### 命令编码

指令区开头一条 `REQ_RESOURCE`（8 字节），申请计算、分块与 IDVS 三种资源（位值 `0x0D`，操作码 34 `[参考: mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml:532、717-723]`）。之后每个子矩形一块参数块，64 字节；指令四条，各 8 字节：

1. `MOV48` 把参数块地址写进队列的地址寄存器对（本板 `92:93`）。
2. `MOV48` 把模板流地址写进 `16:17`。
3. `MOV32` 把模板流长度写进值寄存器（本板 94）。
4. `CALL` 从 `16:17` 取目标、从 `94` 取长度。

`16:17` 是 `COMPUTE.SPD_0`，模板进入后先覆写这一对再使用，不扩大模板原本修改的寄存器集合。`92` 与 `94` 来自队列的 CS 参数，与环序言同源。

参数块布局：

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 / 8 | `SrcVa` / `DstVa` | 源与目的矩形左上角像素的 GPU 地址 |
| 16 / 20 | `SrcPitch` / `DstPitch` | 字节行距 |
| 24 / 28 | `Width` / `Height` | 矩形宽高（像素） |
| 32 / 36 / 40 | `GroupCountX` / `GroupCountY` / `GroupCountZ` | 工作组数：X = ceil(宽 / (4 × GroupSize))、Y = 高、Z = 1 |
| 44 | `GroupSize` | 每个工作组的调用数 |
| 48 | `Reserved[0]` | 目的表面的字节序：0 = B,G,R,A，1 = R,G,B,A；转换模板按它选择写法，普通与交换模板不读 |
| 56 | `Reserved[1]` | 0 |

X 方向的组数向上取整，最右边那一组可能越过矩形右边界。末组由模板流自己按 `Width × Height` 把写入剪到矩形内，内核只输出组数。

### 并发与加锁

- 登记与每帧的读取都在 PASSIVE 上执行：Escape 与 `DxgkDdiPresent` 都不是 DIRQL 回调。
- 副本由上下文持有，读写只访问指针与长度，用自旋锁保护。

## DSP-PRES-BLT-GPU 每帧 GPU 拷贝路线

### 触发条件

当普通上下文是 Blt、上下文里登记过拷贝模板、且 `Dev->Disp` 非空时，`RkgDxgkPresentStub` 调用 `RkgDispPBltPresent`。

### 流程

1. 探测联合体布局。两种都试，都识别不出就整帧拒绝并记 `present allocation layout`。
2. 只收 Blt 一位：`ColorFill`、色键、`LinearToSrgb`、立体、旋转、多平面叠加与保留位都不采用这条路线；`MultipassOffset` 必须为 0。
3. 核 DMA 缓冲指针、GPU 地址非 0 且按 64 字节对齐，私有数据缓冲不小于 `RKG_SUB_PRIV`。
4. 两个打开句柄经 `RkgAllocQueryOpen` 取宽高、行距与格式。这里只取尺寸与格式，不取进程内 GPU 地址。
5. 核两块表面的布局：只有线性可以按 32 位字写；AFBC 与认不出的布局整帧拒绝，返回 `STATUS_NOT_SUPPORTED`，原因串 `surface layout not linear`，日志写出是哪一块、句柄、布局值与尺寸。这一步在几何、行距与格式之前：AFBC 表面的行距不是线性行距。
6. 取队列的 CS 参数寄存器号；取不到就不写流。
7. 按分配记录与两个矩形计算参数块，同时核两块表面、每个子矩形与工作组数。越界、为空、子矩形越出目的矩形返回 `STATUS_INVALID_PARAMETER`；拉伸与格式不认识返回 `STATUS_NOT_SUPPORTED`。
8. 按（源格式，目的格式）选模板；10 位源遇到第 1 版登记时没有转换模板流可用，返回 `STATUS_NOT_SUPPORTED`，不能以普通或交换模板顶替。
9. 核 `DmaSize` 装得下 `8 + 96 × 子矩形数`（`REQ_RESOURCE` 8 字节，每个子矩形的参数块 64 字节加四条指令 32 字节）。装不下返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`，DMA 与私有数据都不写，`pDmaBuffer` 不前移。
10. 把参数块与指令区一次性计入栈上的缓冲，再整体拷进 DMA。所有核对在写字节之前完成，任一项不符就整帧拒绝。
11. 私有数据写成 `RKG_SUB_PRIV`：魔数、版本、`Flags` 置 `RKG_SUB_F_PRESENT_BLT`、`QueueCount` 为 1、`Queues[0].QueueIndex` 取登记值。`StreamAddr` 是指令区的 GPU 地址（DMA 缓冲地址加 `64 × 子矩形数`），`StreamSize` 只含指令，即 `8 + 32 × 子矩形数`。`pDmaBuffer` 前移整个占用 `8 + 96 × 子矩形数`，`DmaSize` 与私有数据写入点不改。

DMA 缓冲里的偏移：

| 偏移 | 内容 |
|---|---|
| `64 × i` | 第 i 个子矩形的参数块 |
| `64 × 子矩形数` | 指令区起点，即 `StreamAddr`，按 64 字节对齐；这里是 `REQ_RESOURCE` |
| `64 × 子矩形数 + 8 + 32 × i` | 第 i 个子矩形的四条指令 |
| `8 + 96 × 子矩形数` | 参数块与指令的总占用与 `pDmaBuffer` 前移量，最多 6 个子矩形、584 字节；也是指令区末尾与 DMA 写入点 |

写入点放在指令区末尾，是为了硬件调度下系统随后调用的 `SignalMonitoredFence` 能在命令流末尾接着写 GPU 写值指令，不盖到参数块，见[硬件队列提交 › 内核提交的栅栏](../../../kmd/hw-scheduling/hwq-submit/design.md#KMD-HWS-SUB-KFEN%20内核提交的栅栏)。私有数据写入点不前移，`SignalMonitoredFence` 在写入点上找到这份 `RKG_SUB_PRIV`，把 `StreamSize` 加上追加的 96 字节。

参数块写在 DMA 缓冲里，因为 DMA 缓冲在应用的地址空间里有 GPU 地址；模板流直接按 GPU 地址读它，内核不用建映射，也不用把参数移进自己的分配。

### 地址与补丁

- 源与目的起点的 GPU 地址只用 dxgkrnl 在联合体里提供的 `AllocationVirtualAddress`。本驱动的分配记录里没有进程内的 GPU 地址，只有段号与段内地址。宽高、行距、格式与矩形核对全部取自分配记录。
- 用户态提供的地址不参与计算源与目的地址：交帧的 `pPrivateDriverData` 只读长度与头 16 字节做日志；登记里的模板流地址只经 `MOV48` 装入 `CALL` 的目标寄存器对。
- 补丁位置一条都不写：GPU 虚拟地址模式下 `pPatchLocationListOut` 标为 `Not used`。参数块与指令用的是 DMA 缓冲的 GPU 地址，源、目的与模板流同在那个进程的地址空间里。

### 工作组与执行顺序

- 一个调用拷 16 字节，即 4 个像素。一个工作组有 `GroupSize` 个调用（4～1024、4 的倍数），X 方向的工作组数是 `ceil(宽 / (4 × GroupSize))`，Y 方向一个工作组一行，Z 恒 1。开发板实测：256×256 的一帧在组 64 时是 1×256×1 个工作组，1920×1080 是 8×1080×1。
- 模板流运行在应用自己的队列上。同一队列的作业按序执行，环序言在每个作业末尾 `WAIT(all)`，拷贝因此排在此前的渲染之后。环序言调用内核流，内核流再调用不含 `CALL` 的模板流，最多两层嵌套。
- 模板流用 `RUN_COMPUTE` 做拷贝，命令流要先申请计算资源，`RUN_COMPUTE` 才会执行；没有申请时命令流停在 `RUN_COMPUTE`，不报故障，记录不完成，约 2 s 后系统复位节点。登记的队列此前申请了哪些资源由用户态驱动决定：PanVK（D3D12 用户态驱动）登记的 0 号队列是顶点与分块子队列，只申请 IDVS 与分块 `[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c:359-370]`；panfrost（D3D9、D3D10/11 用户态驱动）每批开头申请全部四种 `[参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_csf.c:410-411]`。`REQ_RESOURCE` 设定的是这条命令流申请的全部资源，不是追加，所以内核申请计算、分块与 IDVS：这是 PanVK 0 号队列可能持有的全集（本项目的 PanVK 在几何类工作时追加计算），PanVK 之后只会申请同样的或更大的掩码；panfrost 下一批开头重新申请四种。内核不申请片元资源：PanVK 的片元工作在另一条子队列上，两条命令流同时持有片元资源是否安全没有参考 `[推断]`。
- 拷出的像素要在报完成之前写回内存。环序言只在作业开头写回并失效缓存，`CALL` 返回后直接 `SYNC_ADD64` 报完成，作业末尾不写回。因此写回由用户态的模板流在返回前做；内核写的四条指令与环序言不变。
- 窗口帧的目的是 dxgkrnl 在应用设备里建的暂存表面（标准分配类型 3、段 1、GPU 侧回写缓存、CPU 侧写合并），完成后由系统按 CPU 读它。

### 提交与放行

`RKG_SUB_PRIV.Flags` 的 bit1（`0x0002`）是 `RKG_SUB_F_PRESENT_BLT`，表示这次提交的队列流里有内核写的呈现记录。这次 Present 的 DMA 缓冲由哪条提交路径交给驱动，取决于调度方式，两条路径各有放行规则：

| 调度方式 | 提交 DDI | 私有数据在哪 | 放行规则 | 执行 |
|---|---|---|---|---|
| 软件调度 | `SubmitCommandVirtual` | KMD 段的开头（`DmaBufferPrivateDataSize`），UMD 段为 0 | 入参带 Present 类标志、有 DMA、UMD 段为 0、头是 `RKG_SUB_PRIV` 且带这一位时，按 KMD 段的长度做 `RKG_SUB_PRIV` 校验（分类是 `driver/dispout_calc.c` 的 `RkgDispCalcSubmitClass`） | `RkgWddmSubmit` 在上下文的组队列上执行，按 `SubmissionFenceId` 退役 |
| 硬件调度 | `SubmitCommandToHwQueue`（应用的硬件队列） | 整块私有数据缓冲，长度同为建上下文时报的 `DmaBufferPrivateDataSize`（336）；这一 DDI 不分两段 [SDK: shared/d3dkmddi.h:5249-5261] | 入参带 Present 一类的位（`Present`、`RedirectedPresent`、`Flip`、`FlipWithNoWait`）、头是 `RKG_SUB_PRIV` 且 `Flags` 正好是这一位、一个子队列项、流从 DMA 缓冲之内起并止于 DMA 缓冲末尾（`driver/hwq_calc.c` 的 `RkgHwqSubmitCheck`） | 作业在这个应用的硬件队列上执行记录的流（含追加的写值指令），完成时写运行时给的进度栅栏 |

- 两条路径都不认没有 Present 类标志的提交里的这一位：用户态的提交回调没有可置的提交标志 [SDK: um/d3dumddi.h:4136-4164]，这一位只可能出现在运行时的呈现提交里。软件调度下带这一位而没有 Present 类标志的包按用户态提交校验，`Flags` 不合格被拒；硬件调度下按 `RKG_HWQ_SUB_R_PRIV_PRESENT` 拒绝。
- 软件调度下其余带 Present 标志的包（dwm 的 Flip 空包、没有这一位的用户态提交）照旧按空包完成。
- 两条路径都要求 `StreamAddr` 按 64 字节对齐、`StreamSize` 是 8 的倍数。本路线写出的 `StreamSize` 是 32 的倍数；运行时按 `pDmaBuffer` 的前移量提交 DMA 长度，硬件调度下入参的 `DmaBufferSize` 因此等于参数块加命令流（含追加的写值指令）的长度。开发板实测（硬件调度，参数块还在指令之后的布局）：入参 `Flags.Value` 0x2、DMA `800000011000`+32、私有数据 336 字节、`StreamAddr` `800000011000`、`StreamSize` 32，即提交的 DMA 长度等于前移量。
- 软件调度下 `RkgWddmSubmit` 按记录的 `StreamAddr`、`StreamSize` 执行，不看 DMA 入参，参数块在前的布局不需要另外放行。

### 并发与加锁

- IRQL：Present 与登记都是 PASSIVE。
- 登记副本由上下文的自旋锁保护；每帧只在锁内复制到栈上，之后不再读上下文里的副本。
- 模板流在应用队列上执行，驱动不在提交路径上加锁。
- 抢占：这类记录与普通记录一样应答中途挂起，恢复时从停下的地方继续、不重写环。记录里没有挂起之后不能接着执行的步骤，对照见[抢占的设计 › Blt 呈现记录与中途挂起](../../../kmd/scheduling/preemption/design.md#12.%20Blt%20呈现记录与中途挂起)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 日期 | 依据 |
|---|---|---|---|---|
| Present 只记录、写 DMA 标记，空上下文提交时执行 | 拷贝必须排在此前对同一目的提交的 Present 之后；在 Present 里直接拷贝会抢在更早的提交前。因此只记录，执行放到空提交按序完成。 | 在 `DxgkDdiPresent` 里直接做 CPU 拷贝 | 2026-10-21 | 开发板实测 |
| Present 写 16 字节 DMA 标记并前移 `pDmaBuffer` | 系统要求 `DMABufferLength` 大于 0；不写会记 triage 9448、9497，空提交的 DMA 长度也是 0。因此写标记并前移 16 字节。 | 只写私有数据，DMA 留空 | 2026-10-21 | 开发板实测 |
| 空提交按私有数据记录执行，不看 DMA 长度 | 提交的 DMA 长度可能为 0；按长度判断会跳过有效记录。因此只核记录的头与大小。 | 用 `DmaBufferSize` 非 0 作为执行条件 | 2026-10-21 | 开发板实测 |
| 用 CPU 做拷贝与填充 | 空上下文没有 GPU 队列，也不应为一次 GDI 呈现生成命令流；源在系统内存，CPU 直接可达。因此由提交路径用 CPU 完成。 | 生成 GPU 命令、让用户态驱动参与 | 2026-10-21 | 开发板实测 |
| 按 GPU VA 走分页进程的页表取物理页 | 源分配没有驻留地址，只能从页表取得页。因此按 4 级页表走表。 | 依赖分配记录里的 `ResAddr`；用 `MmGetVirtualForPhysical` | 2026-10-21 | 开发板实测 |
| 源与目的都经 MDL 系统映射 | 分配没有驻留的 CPU 映射；按分页进程页表走表取物理页，填 PFN 进 MDL 后映射系统 VA 写当前物理页。 | 只按记录段号硬套块内映射 | 2026-10-21 | 开发板实测 |
| 只按 `pAllocationInfo` 解释，读哪几项按标志定，项数不参与 | 联合体取哪一员由接口版本与 GPU 虚拟地址模式决定，不由内容决定；按另一种步长读到的值会被当作句柄去查。项数 `NumSrcAllocations`/`NumDstAllocations` 是上下文分配的个数，系统对应用的位块呈现填 0（开发板实测 `0/0 (flags 0x1)`），按项数拒绝会把每一帧位块呈现都拒掉。开发板实测系统给的是 `pAllocationInfo` | 两种布局按内容探测；按项数定读哪几项（`NumDstAllocations` 为 0 或 Blt 而 `NumSrcAllocations` 为 0 时拒绝）；ColorFill 也读源那一项 | 2026-11-16 | [SDK: shared/d3dkmddi.h:234-274]、[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_present.md:150、154]、开发板实测 |
| Present 的段号取分配记录 | 系统提供的 `SegmentId` 在开发板上是 0，分配记录的段才是实际段。因此从打开句柄取段号。 | 用系统提供的 `SegmentId` 做校验 | 2026-10-21 | 开发板实测 |
| 不支持的标志与格式返回 `STATUS_NOT_SUPPORTED` | 与 `PresentationCaps` 的声明一致，系统可据此改走别的路径。因此按能力拒绝，不做静默降级。 | 静默降级或做部分支持 | 2026-10-21 | [SDK: d3dkmddi.h:167-199]、[SDK: d3dkmddi.h:1924-1965]（`PresentationCaps`）、[SDK: d3dukmdt.h:802-803]（格式常量） |
| 屏幕到屏幕、同表面重叠 Blt 仍拒绝 | `PresentationCaps` 声明 `NoScreenToScreenBlt` 与 `NoOverlapScreenBlt`，DDI 与能力声明必须一致。因此在 Present 里再挡一次。 | 在 DDI 里支持，与能力声明冲突 | 2026-10-21 | `[SDK: d3dkmddi.h:1930-1931]` |
| 拷贝程序由用户态编，内核只写参数与 `MOV48`、`MOV32`、`CALL` | Mali 的着色器与描述符格式跟着 mesa 升级；内核不用追 GPU 内部格式，只用环序言已有的指令编码。因此模板流由用户态提供。 | 内核内置着色器二进制并自己打包描述符与 `RUN_COMPUTE` | 2026-10-25 | 开发板实测 |
| 参数块放在 DMA 开头、指令区在后，写入点在指令区末尾 | 硬件调度下 `SignalMonitoredFence` 要在命令流末尾追加 GPU 写值指令；参数块若在指令区之后，追加的指令会盖掉它。 | 参数块放在指令区之后，写栅栏改由退役时 CPU 写 | 2026-11-15 | [参考: linux/panthor/panthor_sched.c:3260-3268] |
| 指令区开头由内核写一条 `REQ_RESOURCE`（计算、分块、IDVS） | 模板流的 `RUN_COMPUTE` 要命令流已申请计算资源；PanVK 登记的 0 号队列只申请 IDVS 与分块，开发板上 D3D9On12 的第一条记录推环后一直不完成，约 2 s 后复位。内核写在自己的指令区里，对已登记的旧模板与两种用户态驱动都成立 | 在用户态的模板流开头申请（每个用户态驱动都要改，旧模板仍会停住）；登记改用计算子队列（那条子队列也只在应用提交过计算工作之后才持有计算资源）；申请全部四种（PanVK 的顶点与分块子队列另持片元资源，没有参考说明是否安全） | — | 开发板实测、[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c:359-370] |
| 登记走上下文，参数块写进这次的 DMA 缓冲 | 交帧回调带的私有数据到不了内核，地址只能经登记取得；DMA 缓冲本来就在应用的地址空间里，模板流按 GPU 地址读参数块。因此参数块写在 DMA 缓冲。 | 参数经 `pfnPresentCb` 的私有数据传入 `DxgkDdiPresent` | 2026-10-25 | 开发板实测 |
| 每帧的尺寸与矩形核对取自分配记录，起点地址取系统提供的 `AllocationVirtualAddress` | 分配记录里有宽高、行距、格式与段号，没有进程内的 GPU 地址；起点地址只有系统在联合体里提供的值。因此两者分开取。 | 只信任联合体，以它提供的段号与尺寸做核对 | 2026-10-25 | 开发板实测 |
| 提交用新标志 `RKG_SUB_F_PRESENT_BLT` 认内核写的记录 | 其余 Present 包（dwm 的 Flip、无窗口 Blt）必须逐位不变地按空包完成，只多一个位就能分辨。因此加这一位。 | 改 0xE03 结构，或用 DMA 头魔数以外的方式区分 | 2026-10-25 | 开发板实测 |
| 登记码取 `0xC41` | 它在 WDDM Escape 的号段里空闲，紧跟渲染段的 `0xC40`（VERSION）。因此只在这个号段里新增。 | 在 WDDM 段 `0xE00` 之后另开号 | 2026-10-25 | 开发板实测 |
| 第 2 版的转换模板流只登长度、地址按 `SwapVa + align64(SwapSize)` 派生 | 载荷固定在 48 字节，装不下第三个 64 位地址；三段流本来就在同一页分配里逐项 64 字节对齐，派生式与用户态排版一致。因此只登长度。 | 改大载荷，或按登记的源格式复用交换流那一对字段 | 2026-10-26 | 开发板实测 |

## 限制

- 只支持 32 位 RGB（`D3DDDIFMT_A8R8G8B8` 与 `X8R8G8B8`），不支持色键、拉伸、旋转、`LinearToSrgb`、立体、多平面叠加。
- 源与目的的表面布局只支持线性；AFBC 与认不出的布局返回 `STATUS_NOT_SUPPORTED`。
- Present 要求 `pDmaBuffer` 非空、`DmaSize` 至少 16 字节；前者不合格返回 `STATUS_INVALID_PARAMETER`，后者返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`。
- 每个 Present 最多 6 个子矩形；超过返回 `STATUS_NOT_SUPPORTED`。
- GPU 拷贝路线认 32 位 RGB 的四个格式与 10 位色深的 31，10 位源只配 10 位或 8 位目的；不做拉伸，不把 8 位扩成 10 位；模板流一段不超过 4096 字节，一个工作组 4～1024 个调用且是 4 的倍数。
- 源和目的都必须是本驱动认得的打开句柄；段号取分配记录，只接受光圈段（段 1）。
- 页表按 4 级、48 位、4 KiB 页走。
- 一个 op 执行失败时，之前的 op 已经写入，不回滚；失败会计入 `PresentReject` 并写日志。
