# blit 与颜色填充类 Present 的参考

本文件写本模块对外表现：`DxgkDdiPresent` 的行为与返回码、两种分配布局、私有数据里的记录协议、登记载荷、参数块、注册表开关、日志与计数。

## 接口

入口是 `driver/ddi_disp.c` 的 `RkgDxgkPresentStub`。只有 `Flags.Blt` 或 `Flags.ColorFill` 置位、且 `Dev->Disp` 非空时才进本模块；`GpuDisplay` 与 `Vop2Irq` 都为 0 时仍走原来的 `STATUS_NOT_SUPPORTED` 分支，日志与返回码不变。

### 空上下文路线

| 条件 | 返回码 | 说明 |
|---|---|---|
| `Flags.Blt` 或 `Flags.ColorFill`，参数合格 | `STATUS_SUCCESS` | DMA 标记已写、`pDmaBuffer` 已前移 16 字节；记录已写进 `pDmaBufferPrivateData`，像素在之后的空上下文提交里完成 |
| `DmaSize` 小于 16 字节 | `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` | 系统换更大的 DMA 缓冲后重试；不计 `PresentReject` |
| 色键、旋转、`LinearToSrgb`、立体、多平面叠加、其它保留位 | `STATUS_NOT_SUPPORTED` | 只接受 `Flags.Value` 的 `0x1` 或 `0x2` 单个位 |
| `Blt` 与 `ColorFill` 同时置位 | `STATUS_NOT_SUPPORTED` | 不猜优先级 |
| 源与目的矩形尺寸不等（拉伸） | `STATUS_NOT_SUPPORTED` | 系统没有拉伸标志位，按矩形尺寸判断 |
| 屏幕到屏幕 Blt（分配记录里源、目的都是光圈段） | `STATUS_NOT_SUPPORTED` | 与 `PresentationCaps.NoScreenToScreenBlt = 1` 一致 |
| 同一打开句柄且源与目的矩形相交 | `STATUS_NOT_SUPPORTED` | 与 `PresentationCaps.NoOverlapScreenBlt = 1` 一致 |
| `MultipassOffset` 非 0 | `STATUS_NOT_SUPPORTED` | 多趟呈现不做 |
| 子矩形超过 6 个 | `STATUS_NOT_SUPPORTED` | 记录容量上限 |
| 表面格式不是 32 位 RGB | `STATUS_NOT_SUPPORTED` | 只做 `D3DDDIFMT_A8R8G8B8` 与 `X8R8G8B8` |
| 参数缺失、私有数据太小、DMA 缓冲指针为空、布局或句柄识别不出、段号不认识、GPU VA 为 0 | `STATUS_INVALID_PARAMETER` | 调用参数不合格 |
| 表面宽高为 0、行距不是 4 的倍数或装不下一行 | `STATUS_INVALID_PARAMETER` | 几何或行距不合格 |
| 子矩形不在 `DstRect` 内，源或目的矩形越界或为空 | `STATUS_INVALID_PARAMETER` | 不静默裁剪 |

### 普通上下文路线

| 条件 | 返回码 | 说明 |
|---|---|---|
| 上下文没登记拷贝模板 | `STATUS_NOT_SUPPORTED` | 只有空上下文的提交会执行记录；前 8 次另记一行诊断，见[普通上下文的拒绝详情](#普通上下文的拒绝详情) |
| 上下文登记过拷贝模板，Blt 参数合格 | `STATUS_SUCCESS` | 参数块与每块四条指令写进这次 Present 的 DMA 缓冲（参数块在前），拷贝运行在应用自己的队列上 |
| 上下文登记过拷贝模板，帧是 ColorFill | `STATUS_NOT_SUPPORTED` | 这条路线只做拷贝；填充仍由空上下文的 CPU 路线做 |
| 登记过模板，但 DMA 空间不足 | `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` | 系统换更大的缓冲重试；不计 `rejected` |

## 两种分配布局

`DXGKARG_PRESENT` 的联合体按 `pAllocationInfo` 解释：

| 布局 | 结构 | 源索引 | 目的索引 | 源与目的字段 |
|---|---|---|---|---|
| `RKG_DISP_BLT_LAYOUT_INFO`（1） | `DXGK_PRESENTALLOCATIONINFO[]` | 1 | 2 | `hDeviceSpecificAllocation`、`AllocationVirtualAddress`、`PhysicalAddress`、`SegmentId`、`PhysicalAdapterIndex` |

- 索引常量来自 SDK：`DXGK_PRESENT_SOURCE_INDEX = 1`、`DXGK_PRESENT_DESTINATION_INDEX = 2`。
- 读哪几项只按标志定（`RkgDispCalcBltItems`）：目的必读；源只有 Blt 读，ColorFill 不读。项数不参与判定，见下面的[项数与布局的查证](#项数与布局的查证)。打开句柄要能经 `RkgAllocQueryOpen` 查到分配记录，查询失败是唯一的布局拒绝原因。
- 每种呈现第一次到达时写一行 `I disp.blt: first <blt|colorfill|other> present: NumSrcAllocations <n> NumDstAllocations <n> (flags 0x<n>)`，记下系统给的项数（只作对照，不是拒绝依据）。
- `RkgAllocQueryOpen` 只读 `RKG_ALLOC` 的字段，不建引用；句柄不是本驱动的、分配已销毁或不属于本设备都返回 `STATUS_INVALID_HANDLE`。
- 段号不用联合体里的 `SegmentId`。开发板实测：系统提供的两个 `SegmentId` 都是 0，目的的 `PhysicalAddress` 也是 0。段号取分配记录的 `ResSeg`（非 0 时）或 `PreferredSeg`。
- 退役前板上读数：实际提供的是 info 布局，源 VA `0x109e9000`、目的 VA `0x10200000`，两个 `SegmentId` 都是 0；目的分配在段 2、源分配在段 1。

### 项数与布局的查证

应用的位块呈现到达时系统给 `NumSrcAllocations 0 NumDstAllocations 0 (flags 0x1)`（开发板实测），此前按项数拒绝导致整帧位块呈现被拒。两个项数的含义与布局的依据：

- `DXGKARG_PRESENT` 的 `NumSrcAllocations`、`NumDstAllocations` 是 WDDM 2.0 起加在结构尾部的字段，头文件没有注释 [SDK: shared/d3dkmddi.h:273-274]；源与目的的索引常量在 [SDK: shared/d3dkmddi.h:163-164]。
- WDK 说明页原文：`NumSrcAllocations` "The number of context allocations in the source."、`NumDstAllocations` "The number of context allocations in the destination." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_present.md:150、154]——两个项数是源与目的里**上下文分配（context allocations）**的个数，不是源与目的表面是否存在。源与目的表面的有无按 `pAllocationList[DXGK_PRESENT_SOURCE_INDEX]`/`[DXGK_PRESENT_DESTINATION_INDEX]` 的 `hDeviceSpecificAllocation` 是否为 NULL 判断 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_present.md:83、85]。
- `pAllocationInfo` 的说明页原文是 "Reserved for system use. The display miniport driver should ignore this member." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_present.md:73]。它在 GPU 虚拟地址模式下实际装的是 `DXGK_PRESENTALLOCATIONINFO[]`，布局以开发板实测为准：源与目的两个打开句柄都能经 `RkgAllocQueryOpen` 认出（开发板实测，与本节"两种分配布局"的 VA 与段号取值同一次）。
- `NumSrcAllocations` 的用法在本机两处资料各搜一次：`docs/external/dxgkrnl/` 未查到；`ext-src/graphics-driver-samples/`（compute-only-sample、render-only-sample 两个样例）未查到。没有别的样例可对照，上面的说明页原文是唯一依据。

结论：读 `pAllocationInfo` 的哪几项只按标志定（Blt 读源与目的，ColorFill 与其余只读目的）；项数只作日志对照，不作为拒绝依据。布局不合格的判定只有"打开句柄经 `RkgAllocQueryOpen` 查询失败"。

## DMA 命令

Present 成功时往 `pDmaBuffer` 写 16 字节的 `RKG_DISP_BLT_DMA_CMD`，并把 `pDmaBuffer` 前移 16 字节。空上下文没有硬件队列，不执行这条命令；像素复制仍按私有数据里的记录做。

| 偏移 | 字段 | 值 |
|---|---|---|
| 0 | `Magic` | `0x414D4442`（`'BDMA'`） |
| 4 | `Size` | 16 |
| 8 | `Kind` | 1 = Blt，2 = ColorFill |
| 12 | `Reserved` | 0 |

- `DmaSize` 小于 16 字节时返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`；`pDmaBuffer` 为空时返回 `STATUS_INVALID_PARAMETER`。两种情况都不写标记、不置记录 magic；前者由系统换更大的缓冲重试。
- 系统在 `DdiPresent` 返回成功后核对 `pDmaBuffer` 已前移、`DMABufferLength` 大于 0；不满足时记 triage 9448、9497。
- `RkgSubmitNull` 不读 DMA 内容。记录在私有数据里，两者用不同的 magic：DMA 是 `'BDMA'`，记录是 `'DBLT'`。

## 记录协议

记录放在 Present 的 `pDmaBufferPrivateData`，由 `RkgSubmitNull` 读取。空上下文的私有数据是 336 字节，记录也占 336 字节，正好填满。

| 偏移 | 字段 | 说明 |
|---|---|---|
| 0 | `Magic` | `0x544C4244`（`'DBLT'`） |
| 4 | `Size` | 336 |
| 8 | `Kind` | 1 = Blt，2 = ColorFill |
| 12 | `Bpp` | 32 |
| 16 | `Layout` | 1 = info |
| 20 / 24 | `SrcSeg` / `DstSeg` | 分配记录里的段号；本驱动只报光圈段（段 1） |
| 28 / 32 | `SrcSysSeg` / `DstSysSeg` | 系统在联合体里提供的段号，只用于对照日志 |
| 36 | `OpCount` | 1～6 |
| 40～63 | 源与目的的宽高与字节行距 | `SrcWidth`、`SrcHeight`、`DstWidth`、`DstHeight`、`SrcPitch`、`DstPitch` |
| 64 / 72 / 80 | `SrcVa` / `DstVa` / `DstPa` | 分配起点 VA；目的物理地址提示（0 表示没有） |
| 88 | `hKmdProcess` | 源页表所属进程 |
| 96 起 | `Ops[6]` | 每条 40 字节：`Src` 16、`Dst` 16、`Color` 4、`Reserved` 4 |

- `RkgSubmitNull` 只按 `Magic` 与 `Size` 认记录，`DmaBufferSize` 不是执行条件；`DmaBufferSize` 为 0 也执行。
- 私有数据头是 `'DBLT'`、但长度不足 336 或 `Size` 不是 336 时不执行，写一行限频日志说明原因。
- 执行前核 `Magic`、`Size`、`Bpp`、`Kind` 与 `OpCount`；任何一项不符就记执行失败。
- 执行后 `RkgSubmitNull` 把 `Magic` 清 0，防止私有数据复用时重复执行。
- 记录里的矩形在 Present 时已核过，执行前再核一次，防止私有数据被改写后越界写主表面。

## 登记载荷（Escape 0xC41）

用户态驱动经 `pfnEscapeCb` 带 `hContext`（交帧用的那个上下文）调这个码，把预先编好的拷贝模板流登记到上下文。码是 `RKGPU_FN_PRESENT_BLT_REG`（`0xC41`），载荷是 `RKG_PRESENT_BLT_REG`；缓冲按 Escape 的通用规矩：`rkgpu_esc_hdr` 信封加 48 字节载荷。

`0xC41` 只在 WDDM Escape 的号段里空闲。第 1 段的 IOCTL 号段里，同一个值仍然是 `IOCTL_RK3588GPU_GEM_CLOSE`；同一个数值在 Escape 上是本载荷，在 IOCTL 上是 `GEM_CLOSE`。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Magic` | `0x50424752`（`'PBRG'`） |
| 4 | `Version` | 1，或 2 |
| 6 | `SrcFormat` | 源后备缓冲的 `D3DDDIFMT_*`：21、22、32、33；第 2 版另收 31（`A2B10G10R10`） |
| 8 | `Flags` | 保留，必须为 0；模板的选择只由源格式与目的格式定 |
| 12 | `GroupSize` | 一个工作组的调用数：4～1024 且是 4 的倍数（一个调用拷 16 字节） |
| 16 | `QueueIndex` | 模板流登记在哪条队列，必须小于该上下文的队列数 |
| 20 / 24 | `TemplateSize` / `SwapSize` | 两段模板流的字节数：1～4096 |
| 28 | `Reserved` | 第 1 版为 0；第 2 版是第 3 段 10 位转换模板流的字节数，1～4096，0（没带）与越界都拒绝 |
| 32 / 40 | `TemplateVa` / `SwapVa` | 两段模板流的 GPU 地址，非 0；内核不核映射 |

- `TemplateVa` 与 `TemplateSize` 是普通模板流，`SwapVa` 与 `SwapSize` 是红蓝交换模板流。
- 第 2 版多带一段 10 位转换模板流：10 位源配 8 位目的的帧由它缩位写出。载荷仍是 48 字节，转换流的地址按 `SwapVa + align64(SwapSize)` 派生；长度在 `Reserved`。两段登记地址都要按 64 字节对齐，三段都要整段在 48 位之内，否则登记被拒（`template stream`）。
- 载荷长度为 0 表示清除登记；清除不走字段核对，仍要求魔数与版本 1。被清除的上下文此后按没有登记处理。
- 同一上下文重复登记覆盖旧的副本；上下文销毁时释放。
- 只有普通上下文能登记：系统上下文与空上下文返回 `STATUS_INVALID_PARAMETER`。

## 参数块

内核在每帧 DMA 的指令区之后写这个块，每个子矩形一块，64 字节。每个子矩形的指令依次是 `MOV48`（参数块地址到 `92:93`）、`MOV48`（模板流地址到 `16:17`）、`MOV32`（模板流长度到 `94`）、`CALL`（目标取 `16:17`，长度取 `94`）。`16:17` 是模板随后覆写的 `COMPUTE.SPD_0`，模板不读它的入口值；`94` 不被模板访问。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 / 8 | `SrcVa` / `DstVa` | 源与目的矩形左上角像素的 GPU 地址（已按矩形起点偏移） |
| 16 / 20 | `SrcPitch` / `DstPitch` | 字节行距 |
| 24 / 28 | `Width` / `Height` | 矩形宽高（像素） |
| 32 / 36 / 40 | `GroupCountX` / `GroupCountY` / `GroupCountZ` | 工作组数：X = ceil(宽 / (4 × GroupSize))、Y = 高、Z = 1 |
| 44 | `GroupSize` | 每个工作组的调用数，与登记一致 |
| 48 | `Reserved[0]` | 目的表面的字节序：0 = B,G,R,A（目的 21、22 与 10 位目的），1 = R,G,B,A（目的 32、33） |
| 56 | `Reserved[1]` | 0 |

X 方向的组数向上取整，最右边那一组可能超出矩形右边界。末组由模板流自己按 `Width × Height` 把写入剪到矩形内，内核不写边缘像素、也不调整组数。

参数块与模板流的地址都按 8 字节对齐。第 i 块参数地址是 DMA 基址加 `64 × i`，在执行范围之前；指令区从 DMA 基址加 `64 × 子矩形数` 起。模板流由用户态上传时对齐。内核只核模板流地址非 0、长度不超过 4096，不核对齐。

## 提交标志 RKG_SUB_F_PRESENT_BLT

`RKG_SUB_PRIV.Flags` 的 bit1（`0x0002`）。置了这一位表示这次提交的队列流里有内核写的呈现记录。提交路径按这一位把私有数据当作 KMD 段校验，放行后由 `RkgWddmSubmit` 在环上执行。其余带 Present 标志的包（dwm 的 Flip 空包、没有这一位的用户态提交）照旧按空包完成。

提交路径同时要求 `StreamAddr` 按 64 字节对齐、`StreamSize` 是 8 的倍数；`StreamSize` 为 0 时必须同时带空流同步位。

## 每帧路线（普通上下文的 GPU 拷贝）

普通上下文上的 Blt 分两条：上下文里登记过拷贝模板时走 GPU 拷贝（`RkgDispPBltPresent`），成功返回 `STATUS_SUCCESS`；没登记时返回 `STATUS_NOT_SUPPORTED`，原因串是 `blt/fill on a non-null context without a present blt registration`。

| 步骤 | 做什么 | 不合格时 |
|---|---|---|
| 1 | 探测联合体布局（两种都试） | 返回 `STATUS_INVALID_PARAMETER`，记 `present allocation layout` |
| 2 | 只收 Blt 一位；`ColorFill`、色键、`LinearToSrgb`、立体、旋转、多平面叠加与保留位都不采用这条路线；`MultipassOffset` 必须是 0 | 返回 `STATUS_NOT_SUPPORTED`，记对应原因格 |
| 3 | 核 DMA 缓冲指针、GPU 地址非 0 且按 64 字节对齐 | 返回 `STATUS_INVALID_PARAMETER`，记 `dma buffer` |
| 4 | 核 DMA 私有数据缓冲不小于 336 字节 | 返回 `STATUS_INVALID_PARAMETER`，记 `dma private data` |
| 5 | 两个打开句柄经 `RkgAllocQueryOpen` 查分配记录取宽高、行距、格式 | 返回 `STATUS_INVALID_PARAMETER`，记 `allocation record` |
| 6 | 核两块表面的布局：只有线性可以按 32 位字写，AFBC 与认不出的布局整帧拒绝（先源后目的） | 返回 `STATUS_NOT_SUPPORTED`，记 `surface or rectangle check`（原因码 20），只有第一次写详情行 |
| 7 | 取队列的 CS 参数寄存器号（本板 92:93、94）；目标地址对固定为 `RKG_PRESENT_BLT_CALL_ADDR_REG` 指定的 16:17 | 返回 `STATUS_INVALID_PARAMETER`，记 `queue cs registers` |
| 8 | 核两块表面、两个矩形与每个子矩形，计算参数块 | 越界、为空、子矩形越出目的矩形返回 `STATUS_INVALID_PARAMETER`；拉伸与格式不认识返回 `STATUS_NOT_SUPPORTED` |
| 9 | 按（源格式，目的格式）选模板 | 有一边格式不认识（含 8 位源配 10 位目的）返回 `STATUS_NOT_SUPPORTED`；10 位源遇到第 1 版登记也返回 `STATUS_NOT_SUPPORTED` |
| 10 | 核 `DmaSize` 装得下 `8 + 96 × 子矩形数` | 返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER`，不计 `rejected` |
| 11 | 写参数块与指令区、写 `RKG_SUB_PRIV`、按总占用前移 `pDmaBuffer` | 前面都通过才走到这里 |

- 每个子矩形有四条指令，占 32 字节；参数块另占 64 字节，`REQ_RESOURCE` 另占 8 字节。六个子矩形的总占用是 584 字节。
- `StreamAddr` 是 DMA 缓冲的 GPU 地址加 `64 × 子矩形数`。`StreamSize = 8 + 32 × 子矩形数`，只含 `REQ_RESOURCE` 与指令。
- `pDmaBuffer` 前移 `96 × 子矩形数`，写入点落在指令区末尾；`DmaSize` 与私有数据写入点不改。硬件调度下 `SignalMonitoredFence` 在写入点追加 96 字节写值指令并把 `StreamSize` 加上 96。
- 补丁位置一条都不写：GPU 虚拟地址模式下 `pPatchLocationListOut` 标为 `Not used`。
- 起点地址取系统提供的 `AllocationVirtualAddress`；宽高、行距、格式与矩形核对取自分配记录。

## 纯函数

| 函数 | 行为 | 返回 |
|---|---|---|
| `RkgDispCalcBltRect` | 两个矩形分别与表面求交；要求不裁剪、非空、等尺寸 | 1 = 接受，0 = 拒绝；接受时输出源矩形 |
| `RkgDispCalcBltRow` | 按 32 位字拷一行 | 拷贝的像素数；空指针或 0 宽返回 0 |
| `RkgDispCalcFillRect` | 按行距填 32 位颜色 | 填充的字节数；行距装不下一行时返回 0 且不写 |
| `RkgDispCalcBltLayoutOk` | 表面布局能否按线性写：只有线性放行，AFBC 与认不出的值都拒 | `RKG_DISP_PBLT_OK`（0）= 线性；`RKG_DISP_PBLT_E_TILED`（20）= 不是线性 |
| `RkgDispCalcPBltRegCheck` | 核登记：魔数、版本、`Flags`、队列号、工作组尺寸、两段模板流、源格式、第 2 版的转换模板流 | 0 = 接受，否则原因码 |
| `RkgDispCalcPBltSwap` | 按（源，目的）两个格式选模板 | `0x100` = 普通、`0x101` = 红蓝交换、`0x102` = 组合不认识、`0x103` = 10 位转换 |
| `RkgDispCalcPBltConvVa` | 派生第 2 版转换模板流的 GPU 地址：`SwapVa + align64(SwapSize)` | 派生出的 48 位内地址 |
| `RkgDispCalcPBltConvReady` | 这份登记带没带源格式要的转换模板流 | 1 = 带了，0 = 没带 |
| `RkgDispCalcPBltParams` | 核两块表面与两个矩形，按子矩形逐个计算参数块与工作组数 | 写出的参数块个数（1～6），0 = 拒绝并输出原因码 |
| `RkgDispCalcPBltLayout` | 计算参数块与指令区的布局（参数块在前） | 总字节数 = `96 × Ops`；参数不对时返回 0 |
| `RkgDispCalcPBltCall` | 编四条指令 | 4；输出不足、地址或长度越界、寄存器对越界或寄存器重叠时返回 0，不写半截 |
| `RkgDispCalcPBltStream` | 生成整帧 DMA：先核容量与 48 位地址范围，再写参数块与指令区 | 成功返回总字节数并写出 `StreamSize`；失败返回 0，不写输出 |
| `RkgDispCalcPBltReasonName` | 原因码转静态原因串 | 静态字符串；未知码返回 `unknown` |

原因码与原因串：

| 码 | 原因串 | 什么情况 |
|---|---|---|
| 1 | `missing arguments` | 指针为空 |
| 2 | `registration magic` | 登记的魔数不对 |
| 3 | `registration version` | 登记的版本不认识 |
| 4 | `registration flags` | `Flags` 保留位非 0 |
| 5 | `registration queue index` | 队列号不小于上下文的队列数 |
| 6 | `workgroup size` | 工作组尺寸为 0、越界或不是 4 的倍数 |
| 7 | `template stream` | 模板流的 GPU VA 为 0 或超 48 位、长度为 0 或超过 4096 |
| 8 | `surface format` | 格式不在支持的值里 |
| 9 | `surface address` | 表面 GPU VA 为 0 |
| 10 | `surface pitch` | 行距装不下一行 |
| 11 | `surface geometry` | 宽或高为 0 |
| 12 | `present rectangle` | 矩形越界或为空 |
| 13 | `stretch blt` | 源与目的矩形尺寸不等 |
| 14 | `subrect outside the destination rectangle` | 子矩形越出 `DstRect`、为零，或子矩形表指针为空 |
| 15 | `too many subrects` | 子矩形超过 6 个，或输出缓冲放不下 |
| 16 | `instruction output buffer` | 输出缓冲为空或放不下 4 条指令 |
| 17 | `parameter block address` | 参数块 GPU VA 为 0 或超 48 位 |
| 18 | `instruction registers` | 寄存器号超 8 位、64 位寄存器对越界，或寄存器重叠 |
| 19 | `no 10-bit conversion template in the version-1 registration` | 帧的源是 10 位色深，上下文里却是第 1 版登记 |
| 20 | `surface layout not linear` | 源或目的的表面布局不是线性（AFBC 或认不出的值） |

模板选择结果不在这张表里，取值从 `0x100` 起：`plain copy template`、`red-blue swap copy template`、`10-bit conversion copy template`、`copy template surface format`。它们与拒绝码不同值，日志不会把模板选择打成拒绝原因。

## 注册表开关

| 名称 | 取值 | 缺省 | 生效时机 | 作用 |
|---|---|---|---|---|
| `Parameters\GpuDisplay` | 0 或 1 | 1 | `DriverEntry` 读，`StartDevice` 取本次加载的值 | 1 = 建显示上下文；为 0 时 `Dev->Disp` 为空，Blt 与 ColorFill 仍返回 `STATUS_NOT_SUPPORTED` |
| `Parameters\Vop2Irq` | 0 或 1 | 0 | 同上 | 1 = 只建中断与显示上下文；任一开关非 0 都会让 `Dev->Disp` 非空 |
| `SystemStartOptions` 里的 `RKGPUDISPLAY` | 有或无 | 无 | 本次开机 | 有标记时按 `GpuDisplay = 1` 处理，只影响这次开机 |

两个开关都为 0 时，`RkgDispCreate` 直接返回，`Dev->Disp` 保持空，本模块的代码与日志都不执行。

## 日志行

### Present 级

成功（`RkgObs(RKG_OBS_PRESENT)` 限频：前 16 条逐条、之后每 256 条一条）：

```text
I ddi: Present #N (blt/fill) context <ctx> (null) flags 0x1 src <l,t,r,b> dst <l,t,r,b> subrects <n> kind <1|2> layout <1|2> src [<handle> seg <n> va <va>] dst [<handle> seg <n> va <va> pa <pa>] -> STATUS_SUCCESS (copy in the null submission)
```

这条日志出现时 DMA 标记已写、`pDmaBuffer` 已前移 16 字节；随后的空提交 `dma … size` 应为 16。

这里的 `seg` 是分配记录里的段，不是系统提供的 `SegmentId`。每个 Present 在探测成功后还会写一条段号对照行，限频相同：

```text
I disp.blt: present #N layout 1 seg src rec <n> sys <n> dst rec <n> sys <n>
```

- `rec` 是分配记录里的段：`ResSeg` 非 0 时用它，否则用 `PreferredSeg`。
- `sys` 是系统在 `pAllocationInfo` 里提供的 `SegmentId`；开发板实测是 0。ColorFill 的源一栏是 0（不读源那一项）。
- 同一限频下另有一行写目的表面与两个源正在扫描的地址，用来判明这次位块传输写进的表面是不是屏幕上正在扫描的那一块（不是时看得到的是旧内容）。格式见下。

```text
I disp.blt: present #N destination <w>x<h> pitch <p> fmt <f> std <s> resident seg <seg> addr <va> pa <pa> (system pa <pa>); source 0 scans <pa>, source 1 scans <pa>: destination <is scanned out|is not the scanned surface>
```

目的不在光圈段或地址换算失败时前者记 0。两个 `scans` 取该源的扫描地址记录，未接管时为 0。这一行只读记录，不改状态。

拒绝（同一限频）：

```text
W ddi: Present #N (blt/fill) context <ctx> (null) flags 0x... src ... dst ... subrects <n> kind <n> layout <0|1|2> src [...] dst [...] -> 0x<c00000xx> (<原因>)
```

`layout 0` 表示两个布局都没识别出；此时 `src` 与 `dst` 打印 0。`kind` 1 = Blt、2 = ColorFill，来自 `RkgDispCalcPresentClass`。

### 普通上下文的拒绝详情

普通上下文上的 Blt 与 ColorFill，上下文没登记拷贝模板时返回 `STATUS_NOT_SUPPORTED`。除了上面的拒绝行，前 8 次各另记一行详情；之后只计数，停设备时在 `disp present counts` 里写 `blt_app_ctx`。返回码与没有这一行时相同。

```text
W ddi: app-context blt #<n>/8 context <ctx> flags 0x<f> src <l,t,r,b> dst <l,t,r,b> subrects <n> dma <字节> va <GPU 地址> priv <字节> @<kernel|user|null> [<头 16 字节>] allocs src <n> dst <n> layout <0|1|2> src [<句柄> seg <n> va <va>] dst [<句柄> seg <n> va <va>] mapped src <yes|no|n/a> dst <yes|no|n/a> dma <yes|no|n/a>[ (<没查成的原因>)] -> 0xc00000bb
```

| 字段 | 含义 |
|---|---|
| `#<n>/8` | 这是第几次被拒（`BltAppReject` 的值），8 是详情行的上限 |
| `src`、`dst`、`subrects` | `SrcRect`、`DstRect` 与 `SubRectCnt` |
| `dma`、`va` | `DmaSize` 与 `DmaBufferGpuVirtualAddress`：系统提供的 DMA 缓冲长度与它在应用进程里的 GPU 地址 |
| `priv` | `PrivateDriverDataSize`：用户态驱动经 `pfnPresentCb` 交帧时带的私有数据长度 |
| `@kernel`、`@user`、`@null` | `pPrivateDriverData` 是内核地址、用户地址还是空指针 |
| `[…]` | 私有数据的头 16 字节（不足 16 字节时按实际长度），按内存顺序逐字节写十六进制，4 字节一组；读时发生异常写 `unreadable 0x<异常码>` |
| `allocs src`、`allocs dst` | `NumSrcAllocations`、`NumDstAllocations` |
| `layout`、`src [...]`、`dst [...]` | 与拒绝行同一次布局探测（`RkgDispBltProbe`，`pAllocationInfo` 只由它读）。`layout 0` 时句柄是探测按标志读到的原值（ColorFill 不读源那一项，源句柄写 0），段号与 VA 写 0 |
| `mapped src`、`dst`、`dma` | 按应用进程的 GPU 页表查源 VA、目的 VA 与 DMA 缓冲首地址：`yes` = 4 级表都走通、叶表项有效；`no` = 某一级表项无效或表页读不到；`n/a` = VA 为 0 或没查 |
| `(<没查成的原因>)` | 只在没查成时出现：`no page-table root for the process`、`no physical memory map`、`no memory for the page-table walk`、`not at PASSIVE_LEVEL`、`no process` |

- 走表与执行路径同一套：`RkgDispBltQueryMapped` 逐个调 `RkgDispBltVirtToPa`，只读物理页，不改页表、不建映射。
- 页表由显存管理器并发更新，`mapped` 是查询那一刻的结论。
- 页表属于上下文所在设备的 `hKmdProcess`，即发起 Present 的应用进程。
- 私有数据照 `CreateContext` 读私有数据的做法在 `__try` 里拷，指针无效时只记异常码。
- 用户态驱动的实验交帧开关打开时带 32 字节私有数据：魔数 `0x50424B52`，后面依次是版本 1、源宽、源高，各 4 字节。1920×1080 的源在这一行写作 `priv 32 @… [524b4250 01000000 80070000 38040000]`，魔数在内存里的 4 个字节是 `RKBP`。

### 执行级

`RkgDispBltExecute` 自己限频：前 8 条逐条、之后每 256 条一条：

```text
I disp.blt: exec #N fence <fence> kind <blt|fill> layout <1|2> seg src rec <n> sys <n> dst rec <n> sys <n> ops <done>/<total> bytes <n> sample src <n>/64 dst <n>/64 first src <l,t,r,b> dst <l,t,r,b> -> STATUS_SUCCESS
W disp.blt: exec #N fence <fence> kind <blt|fill> layout <1|2> seg src rec <n> sys <n> dst rec <n> sys <n> ops <done>/<total> bytes <n> sample src <n>/64 dst <n>/64 first src <l,t,r,b> dst <l,t,r,b> -> 0x<c00000xx> (<原因>)
```

- `bytes` 是已完成的像素字节数（宽 × 4 × 高，按 op 累加）。
- `ops` 是已完成与总 op 数；失败时可能小于总数，之前的 op 已写入。
- `sample src` 与 `sample dst` 是第一个 op 的抽样：在两个矩形里按固定 8×8 网格各取 64 个点，数其中非零的 32 位像素。源在拷贝前读，目的在拷贝或填充后读；颜色填充没有源，`sample src` 恒为 0/64。
- 失败后 GDI 执行端（`driver/hwq_exec.c` 的 `RkgHwqExecGdiRecord`，`RkgSubmitNull` 经它执行）还会写一条 `W gdi submit fence <fence>: blt/fill execution failed 0x... (present counted as rejected)`，并把 `PresentReject` 加一。

### 空提交级

`RkgSubmitNull` 的通用行由 `RkgObs(RKG_OBS_NULLSUBMIT)` 限频。行尾有三种：`blt/fill record executed`、`no-op`、`blt/fill record not executed`。

```text
I ddi: null submit #N fence <fence> context <ctx> (#<n>) flags 0x2 dma va <va> size <n>; private 336 (umd 0) head <...>; vidpn <n> pid <p>: blt/fill record executed, retired in order
I ddi: null submit #N fence <fence> context <ctx> (#<n>) flags 0x... dma va <va> size <n>; private 336 (umd 0) head <...>; vidpn <n> pid <p>: no-op, retired in order
I ddi: null submit #N fence <fence> context <ctx> (#<n>) flags 0x... dma va <va> size <n>; private 336 (umd 0) head <...>; vidpn <n> pid <p>: blt/fill record not executed, retired in order
```

- `dma … size` 是本次提交的 DMA 长度；位块 Present 的提交应为 16，0 表示 Present 没写标记。
- `head` 是私有数据的头 32 字节。记录有效时第一项形如 `00000150544c4244`：低 32 位是 `'DBLT'`，高 32 位是记录大小 336。
- `blt/fill record executed` 表示按记录执行过；结果看同 fence 的 `disp.blt: exec` 行。`no-op` 表示私有数据里没有 `'DBLT'` 记录，例如 flip 空包。
- `blt/fill record not executed` 表示头是 `'DBLT'` 但记录不完整，另有一条原因行（`driver/hwq_exec.c` 的 `RkgHwqGdiRecSkipObs` 计数限频，判据同 `RkgObs`：前 16 条逐条，之后每 256 条一条）：

```text
W gdi submit #N fence <fence>: private data head is 'DBLT' but <原因> (field PrivBytes <n>, field Size <n>, record 336 bytes); blt/fill record not executed
```

原因有两种：`private data is shorter than the 'DBLT' record`、`the 'DBLT' record size does not match`。

### 普通上下文的 GPU 拷贝

成功（前 8 条逐条、之后每 256 条一条）：

```text
I ddi: Present #N (blt/fill gpu copy) context <ctx> flags 0x1 src <l,t,r,b> dst <l,t,r,b> subrects <n> kind 1 layout 1 ops <n> bytes <n> stream <GPU 地址> template <长度>[ (red-blue swap)] -> STATUS_SUCCESS (copy runs on the app queue)
I disp.pblt: copy #N ok ops <n> bytes <n> dma <GPU 地址> template <地址>+<长度> (plain|red-blue swap|10-bit conversion) queue <n> group <n>
```

拒绝：`disp.pblt` 那一行每种原因只写第一次，行里带对象、字段与取值。`surface or rectangle check` 一格底下有十几种原因码，按原因码分别写第一次；其余各格一个原因一格。例如：

```text
W disp.pblt: reject surface or rectangle check: stretch blt; src [<va> 256x256 pitch <n> fmt 21] dst [<va> 128x128 pitch <n> fmt 21] src 0,0-256,256 dst 0,0-128,128 subrects 1 group 64
W disp.pblt: reject surface or rectangle check: surface layout not linear: source open handle <h> layout 1 (0 = linear, 1 = afbc), 256x256 pitch <n> format 21
W disp.pblt: reject allocation record: source open handle <h> (layout 1), status 0xc0000008
W disp.pblt: reject dma buffer: pDmaBuffer <p>, gpu address <va>, size <n>, alignment 64
W disp.pblt: reject dma private data: pDmaBufferPrivateData <p>, size <n>, need 336 (RKG_SUB_PRIV)
W disp.pblt: reject color fill on the gpu copy route: flags 0x2 has ColorFill set (this route copies a blt only; the null-context path keeps doing fills)
W disp.pblt: reject present flags other than blt: flags 0x30 has bits other than Blt (0x1); src 0,0-1920,1080 dst 0,0-1920,1080
W disp.pblt: reject multipass present offset: MultipassOffset 1 (this route copies one pass)
W disp.pblt: reject queue cs regs: cs regs <n>, unpreserved <n>, scoreboards <n> (queue <n>)
W disp.pblt: reject surface or rectangle check: no 10-bit conversion template in the version-1 registration; src format 31, dst format 21, registration version 1 reserved 0 (only version 2 carries the 10-bit conversion template; this frame keeps the cpu readback route)
```

拒绝时还会走 `ddi: Present #N (blt/fill) … -> 0x… (<原因串>)` 那一条限频行，普通上下文的诊断行 `ddi: app-context blt #<n>/8 …` 也照旧写。

## 计数

`RKG_DISP` 里的 Present 计数：

| 计数 | 何时加 | 日志字段 |
|---|---|---|
| `PresentCalls` | `Disp` 非空时每次 Present 都加 | `calls` |
| `PresentKinds[RKG_DISP_PRESENT_FLIP]` | 只置 Flip 类 | `flip` |
| `PresentKinds[RKG_DISP_PRESENT_BLT]` | `Blt` 置位（同时 `ColorFill` 也按 Blt 归） | `blt` |
| `PresentKinds[RKG_DISP_PRESENT_FILL]` | 只置 `ColorFill` | `fill` |
| `PresentKinds[RKG_DISP_PRESENT_OTHER]` | 其它 | `other` |
| `PresentReject` | 本模块拒绝 Present，或执行失败；`STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` 不计 | `rejected` |
| `RotateReject` | 显示功能打开时带 `Rotate` 标志的 Present 被拒 | `rotate`（只在显示功能打开时写） |
| `BltAppReject` | 普通上下文上的 Blt 或 ColorFill 被拒，含超过 8 次、没记详情行的 | `blt_app_ctx` |
| `PBltFrames` | 呈现 GPU 拷贝路线写好 DMA 的帧数 | `present blt gpu counts` 的 `frames` |
| `PBltOps` | 这条路线写出的子矩形总数 | `ops` |
| `PBltBytes` | 这条路线写出的命令流字节数合计，不含执行范围后的参数块 | `bytes` |
| `PBltRejects` | 这条路线整帧拒绝的次数；`STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` 不计 | `rejected` |
| `PBltReasons[]` | 按原因分的拒绝数：`shape`、`layout`、`record`、`fill`、`dma`、`private`、`regs`、`flags`、`multipass` | 同名的九格 |
| `PBltShapeSeen` | `shape` 一格里的原因码各占一位，置位表示这个原因写过详情行 | 不进日志 |

停设备时 `RkgDiagLogCounters` 写一行 `disp present counts`：`calls`、`flip`、`blt`、`fill`、`other`、`rejected`、`rotate`、`blt_app_ctx`。另有一行 `present blt gpu counts`，只在走过 GPU 拷贝路线时写：`frames`、`ops`、`bytes`、`rejected`，后面九格按原因。`blt_app_ctx` 也计入 `rejected`。0xE03 把这组数填在出参末尾的 Present 块（`RKG_DISP_PRESENT_STATE`，出参偏移 952）：64 位的 `Calls`、`Reject` 与四格 `Kinds`。GPU 拷贝路线的计数只进日志，不进 0xE01 与 0xE03。

注意：`rejected` 既包含 Present 当场的拒绝，也包含 Present 成功但执行失败的次数；两者用 `ddi: Present` 与 `disp.blt: exec` 两组日志区分。DMA 空间不足的 Present 不计入 `rejected`。
