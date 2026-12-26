# blit 与颜色填充类 Present 的排障

现象一列按日志原文写；会变化的数值用 `…`。原因串来自 `driver/dispout_blt.c`、`driver/dispout_pblt.c`、`driver/ddi_disp.c`、`driver/ddi_submit.c` 与 `driver/hwq_exec.c`（GDI 执行端的几行原因）的日志。

当前实现下，空上下文路线的 Blt 与 ColorFill 返回 `STATUS_SUCCESS`，像素在之后的空上下文提交里完成。若仍看到拒绝，按原因串定位。

## Present 被拒

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `W ddi: Present #N (blt/fill) … -> 0x… (unsupported present flags)` | 系统发了色键、旋转、`LinearToSrgb`、立体、多平面叠加或保留位；本驱动只做 `Blt` 与 `ColorFill` 单个位 | 看行里的 `flags`：`0x10` 源色键、`0x20` 目的色键、`0x40` `LinearToSrgb`、`0x80` 旋转、`0x100` 起是立体或多平面叠加 | 与 `PresentationCaps` 一致，不支持就不做；记录 flags 与调用场景 |
| `… -> 0x… (stretch blt)` | 源与目的矩形尺寸不等；本模块不做拉伸 | 看 `src` 与 `dst` 两对坐标的宽高 | 让 CDD 或 GDI 发等尺寸矩形；拉伸不支持是能力声明的一部分 |
| `… -> 0x… (screen-to-screen blt)` 或 `(overlapping blt)` | 分配记录里源与目的都是光圈段，或同一打开句柄且矩形相交；`PresentationCaps` 声明不支持 | 看 `disp.blt: present … seg … rec` 的两个 `rec` 是否都是 1；重叠看两个句柄是否相同 | 这是能力边界，不是故障 |
| `… -> 0x… (pAllocationInfo destination/source handle is not an open allocation of this device)`，`layout 0` | `pAllocationInfo` 里源与目的的打开句柄不是本驱动的 `RKG_ALLOC_OPEN` | 看行里的 `layout`、`src` 与 `dst` 的句柄与段号；对照同期的 `alloc … open` 日志 | 确认 Present 来自本驱动设备、句柄未关闭；不是本驱动的分配就会被拒 |
| `… -> 0x… (destination allocation)` 或 `(source allocation)` | 打开句柄已销毁、属于别的设备，或 magic 不对 | 搜 `alloc … (#N): freed` 与 `Destroyed`；看句柄是否在 Present 前已释放 | 分配生命周期问题，查 `driver/alloc.c` 的引用计数与调用方；不在本模块内修 |
| `… -> 0x… (surface geometry)` 或 `(surface pitch)` | 宽高为 0，行距不是 4 的倍数或小于宽 × 4 | 看分配日志里的 `1920x1080 fmt … pitch …` | 参数不合格；查 CDD 建分配时的描述 |
| 屏幕整窗纯黑，内核日志逐帧 `W ddi: Present #<n> (blt/fill) … -> 0xc00000bb (surface or rectangle check)`，程序退出码仍是 0 | `R8G8B8A8` 族后备缓冲的格式值被当成 DXGI 的 87、88，而分配记录里是 `D3DDDIFORMAT` 的 32、33，每一帧都按格式拒绝 | 看 Present 行里的原因串与同期 `std alloc … fmt` 的取值；看源格式是不是 32 或 33 | 格式常量取 `D3DDDIFORMAT` 的 32、33（`[SDK: shared/d3dukmdt.h:813-814]`）。改后这类源走红蓝交换模板，画面正确 |
| `… -> 0x… (surface format (only 32-bit RGB))` | 格式不是 `D3DDDIFMT_A8R8G8B8`（21）或 `X8R8G8B8`（22） | 看 Present 行的分配与同期的 `std alloc … fmt` | 只支持 32 位 RGB；其它格式按能力拒绝 |
| `… -> 0x… (destination segment)` 或 `(source segment)` | 从打开句柄得到的分配记录里，段号不是光圈段（段 1） | 看 `disp.blt: present … seg src rec <n> sys <n> dst rec <n> sys <n>`；`rec` 是分配记录的段，`sys` 是系统提供的段 | 段不认识按参数错误拒绝；查分配建在哪个段。不要用 `sys` 判断 |
| `… -> 0x… (destination GPU VA)` 或 `(source GPU VA)` | 分配虚拟地址为 0 | 看行里的 `va 0` | 分配没有 GPU 地址或布局读错；对照 `pAllocationInfo` 的 `AllocationVirtualAddress` |
| `… -> 0x… (subrect list missing)`、`(too many subrects)` 或 `(subrect outside DstRect)` | `SubRectCnt` 非 0 但 `pDstSubRects` 为空；超过 6 个；子矩形不在 `DstRect` 内 | 看 `subrects` 与 `src`、`dst` | 参数不合格或超出记录容量；GDI 正常只发 1 个全屏子矩形 |
| `… -> 0x… (source/destination rectangle)` 或 `(destination rectangle)` | 源或目的矩形越界、为空，或与表面求交后发生裁剪 | 看 `src`、`dst` 与分配宽高 | 不做静默裁剪；查 CDD 传入的矩形 |
| `… -> 0x… (blt/fill on a non-null context)` 或 `… -> 0x… (blt/fill on a non-null context without a present blt registration)` | Present 来自普通上下文，而这个上下文里没有登记拷贝模板；只有空上下文的提交会执行记录 | 看行里的 context 是否没有 `(null)`。上下文有组时打的是带 `without a present blt registration` 的串，说明用户态驱动未登记 `0xC41`；再看同一次的 `ddi: app-context blt #<n>/8` 行 | 先登记拷贝模板再交帧；登记之前这一帧回 GDI 读回。超过 8 次后只计数，看停设备的 `blt_app_ctx` |
| `W ddi: app-context blt #… mapped src … dst … dma … (no page-table root for the process) -> 0xc00000bb` | 应用进程的 GPU 页表没有根表，三处映射都没查，打 `n/a` | 搜同一进程的 `pg create_process` 与根级 `UPDATE` 行 | 只影响诊断，返回码不变。进程刚建、未提交过 GPU 工作时会这样 `[推断]` |
| `… -> 0x… (private data too small)`、`(missing present arguments)`、`(missing DMA buffer)` 或 `(no context / device)` | 私有数据不足 336 字节，或上下文、设备、参数为空 | 看 `DmaBufferPrivateDataSize` 与调用栈 | 上下文创建参数或系统调用异常；查 `ddi_ctx.c` 的 `RKG_USRCTX_PRIVATE_DATA_SIZE` |
| `W ddi: Present #N (blt/fill) … -> 0xc01e0001 (insufficient DMA buffer)` | `DmaSize` 小于 16 字节 | 看 Present 行与空上下文创建日志里的 `ContextInfo dma` | DDI 约定：系统换更大的 DMA 缓冲后重试；持续出现时查空上下文的 DMA 配置 |
| `no-op, retired in order` 且 `head` 第一项低 32 位是 `544c4244`（`'DBLT'`） | 私有数据里有记录，但提交没有按记录执行；记录不完整时另有 `private data head is 'DBLT' but …` 行 | 看 `dma … size` 是否为 0、有没有同 fence 的 `disp.blt: exec` | Present 应写 16 字节 DMA 标记，`RkgSubmitNull` 按记录执行；`size` 应为 16 |

项数 `0 / 0` 不是拒绝原因：`NumSrcAllocations`/`NumDstAllocations` 是源与目的里上下文分配（context allocations）的个数，系统对应用的位块呈现填 0（开发板实测 `NumSrcAllocations 0 NumDstAllocations 0 (flags 0x1)`），不代表表面缺失；读哪几项只按标志定，布局不合格的判定只有"打开句柄经 `RkgAllocQueryOpen` 查询失败"，依据见[参考](reference.md#项数与布局的查证)。

## 全黑时的抽样判读

执行行的 `sample src <n>/64` 与 `sample dst <n>/64` 是第一个 op 的 8×8 网格抽样：源在拷贝前读，目的在拷贝或填充后读，各 64 个点里的非零 32 位像素数。

| 源 | 目的 | 含义 | 处理 |
|---|---|---|---|
| 非零 | 非零 | 源有内容，目的也写进了内容 | 像素已到分配；查扫描地址与源可见性 |
| 非零 | 0 | 源有内容，目的矩形里仍是黑 | 写的位置不对：比对执行行的目的 VA 与 PA 和翻页日志里的扫描地址 |
| 0 | 0 | 源矩形本来就是黑的 | 查 CDD 交来的源分配；不是位块执行的问题 |
| 0 | 非零 | 颜色填充，或源在拷贝前是黑的、目的已有旧内容 | 填充没有源，`sample src` 恒为 0/64 |

> 注意：抽样是固定点，不是整面统计。全屏黑面与纯色面上 64 个点可能都为 0 或都非零，判读要结合同 fence 的 `ddi: Present` 行。

## 执行失败

Present 成功只说明 DMA 标记与记录都写好了；像素在 `RkgSubmitNull` 里执行。执行失败时看 `disp.blt: exec` 行，`rejected` 也会加一。

| 现象（`disp.blt: exec … -> 0x… (<原因>)`） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `no paging-process root page table` | `hKmdProcess` 取不到分页进程根表；进程已退出或不是源 VA 所属进程 | 看同期的 `pg create_process` 与进程句柄；确认 Present 的 context 属于哪个设备 | 进程生命周期或设备归属问题；源必须在本设备 KMD 进程的页表里 |
| `system memory page not mapped` | 源或目的的 VA 的页表项无效、是大页，或表页本身读不出（走表的每一级表页都要落在 RAM 里） | 看同期的 `pg upd`、`pte[...]` 行与 `disp.blt` 的 `src`、`dst` 起点 | 确认这一侧分配已驻留、页表已更新；不要用 `MmGetVirtualForPhysical` 取地址 |
| `system memory page is not page aligned` | 走表得到的物理地址不是页首（页表项里有页内偏移） | 看同期的 `pte[...]` 行的 `raw` 与 `pa` | 页表项坏了或被改写；查是谁写的这张表 |
| `system memory page is above the GPU address limit` | 物理地址不小于 40 位（`MCUPT_OA_LIMIT`），GPU 与 MDL 都用不到 | 同上 | 页表项坏了；不该出现在合法分配上 |
| `system memory page is not in the managed physical memory` | 页表项指向 MMIO 或保留区，或者页已被 VidMm 收回 | 对照 `MmGetPhysicalMemoryRanges` 的表与同期的 `pte[...]` | 分配未驻留或页表未更新；按它读会外部中止，所以先拒 |
| `system memory pages moved before the mapping was built` | 走表与建映射之间 VidMm 把页换走了（`disp.blt: system memory side at GPU va … moved` 行给出页数） | 看那一行的 GPU VA 与 `moved` 页数、同期的驻留通知与分页记录 | 这一个 op 被丢弃、一个像素都没写（之前的 op 已写入，不回滚）；成因是这些页不属于本驱动（见 [design.md](design.md) 的"为什么只有源的读能按物理地址做"） |
| `the physical copy came back short` | 源按物理地址读（`MmCopyMemory`）只拷回一部分字节：走表得到的物理地址对应的页在中途被换走，或跨页那一段超出物理内存表的空洞 | 看同期的 `pte[...]` 行、`disp.blt` 的 `dst` 与驻留通知 | 这份拷贝从失败的那一行起不写（这一行与之后的行），已经写进目的的行不回滚 —— 要一行都不写得多把整个矩形读进中转缓冲，那要 `Width × 4 × Height` 的非分页内存，不做（同 `bstor.c` "读不全就不写"）；页由 VidMm 与携带这条记录的提交持有，没驻留时重试这一帧 |
| `no bounce buffer for the source rows` | 源按物理地址读要一个非分页中转缓冲（每个 op 一个，`WidthPx × 4` 字节），`ExAllocatePool2` 失败 | 看系统 PT 与池标签 `RKG_DISP_POOL_TAG` | 资源问题；这个 op 一个像素都没写（之前的 op 已写入，不回滚） |
| `system memory range out of bounds` | 矩形跨度加页内偏移超过 4 GiB，或 VA 加长度溢出 | 看分配大小与 `src`、`dst` 坐标 | 缩小矩形或检查分配大小；`IoAllocateMdl` 的长度上限是 ULONG |
| `no MDL for the system memory side` 或 `no system VA for the system memory side` | 内存不足或 MDL 映射失败 | 看系统内存与池标签 `RKG_DISP_POOL_TAG` | 资源问题；重试并记录 |
| `no physical memory map` 或 `no memory for the page-table walk` | `MmGetPhysicalMemoryRanges` 或页表走表缓存分配失败 | 看启动日志与内存压力 | 资源问题 |
| `destination rectangle` 或 `source/destination rectangle`（执行阶段） | 私有数据被改写后矩形越界 | 看 Present 行与执行行的 `first src/dst` 是否一致 | 记录被破坏；查私有数据大小与复用 |

执行失败时，之前的 op 可能已经写入，不回滚。`rejected` 计数与 `ddi: null submit … execution failed` 行会同时出现。

第一次走到系统内存一侧时驱动写一行 `W`：`disp.blt: the source of the system memory side is read by physical address (MmCopyMemory, no MDL); the destination is written through a mapping with a borrowed MDL_PAGES_LOCKED …`。源那一半不建 MDL、不建系统映射，按物理地址直接拷；目的那一半要写，`MmCopyMemory` 的目标是虚拟地址、没有按物理地址写的入口，所以仍借 `MDL_PAGES_LOCKED` —— Driver Verifier 会在这里报 `0xC4/0x85`，属于已知的残余风险（成因与出路见 [design.md](design.md) 的"为什么只有源的读能按物理地址做"）。不是配置错误，也不要为此关掉 Verifier 的这条规则去跑测试。

## 呈现 GPU 拷贝的拒绝

普通上下文的 GPU 拷贝路线在写字节之前把所有核对做完，每种原因只写第一行详情（`surface or rectangle check` 一格底下按原因码分别写第一次），之后只计入停设备时的 `present blt gpu counts`。

### 每帧路线自己的拒绝

| 现象（`W disp.pblt: reject …`） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `present allocation layout: pAllocationInfo is not usable: <destination|source|argument> item unrecognized (dst handle … src handle …) (counts src … dst …, flags 0x…)` | 查询失败的那一项的打开句柄不是本驱动的分配（项数不是拒绝原因，`counts` 只是附注；`argument` 是参数缺失，两项都没读） | 看行里失败的一项与两个句柄值，再对照同期的 `alloc … open` | 句柄不是本设备或已关闭；帧回 GDI 读回 |
| `allocation record: source/destination open handle … status 0x…` | 该打开句柄查不到分配记录（已销毁、属于别的设备、magic 不对） | 搜 `alloc … (#N): freed`；看行里的句柄与返回码 | 分配生命周期问题，查 `driver/alloc.c` 的引用计数 |
| `dma buffer: pDmaBuffer … gpu address … size … alignment 64` | DMA 缓冲指针为空、GPU 地址为 0，或没按 64 字节对齐 | 看 `ddi: app-context blt` 行的 `dma … va` | 系统未提供可用的 DMA 缓冲；持续出现时查上下文的 DMA 池 |
| `dma buffer: DmaSize … need …` | 这次指令与参数块的总占用超过 `DmaSize`；返回 `STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER` | 看 `need` 与 `DmaSize`：每个子矩形总占用 96 字节，其中执行流与前移量只有 32 字节 | DDI 约定的重试，系统换更大的缓冲；不计 `rejected` |
| `dma private data: … size … need 336` | DMA 私有数据缓冲短于 `RKG_SUB_PRIV` | 看上下文创建日志里的 `ContextInfo` 私有数据大小 | 上下文类型不对；空上下文或系统上下文不应走到这里 |
| `color fill on the gpu copy route` | 这一帧是 `ColorFill`，这条路线只做拷贝 | 看 `flags 0x2` | 填充仍由空上下文的 CPU 路线做；帧回 GDI 读回 |
| `present flags other than blt: flags 0x… has bits other than Blt (0x1); …` | 这一帧的标志位不止 `Blt`：色键、`LinearToSrgb`、立体、旋转、多平面叠加或保留位 | 看行里的 `flags` 与两个矩形 | 这条路线只做纯拷贝，带这些位的帧回 GDI 读回 |
| `multipass present offset: MultipassOffset …` | `MultipassOffset` 非 0，即多趟呈现 | 看行里的取值与 `ddi: Present` 行的 `flags` | 多趟呈现不做，这一帧回 GDI 读回 |
| `queue cs registers: cs regs … unpreserved … scoreboards …` | 取不到队列的 CS 参数寄存器号 | 看 `GROUP_CREATE` 与 CSIF 的能力行 | 与环序言同源，取不到说明组未建好；帧回 GDI 读回 |
| `surface or rectangle check: <纯函数原因串>` | 由纯函数判定的帧不合格，原因串见下表 | 行里带两块表面的地址、宽高、行距、格式，两个矩形与 `subrects` | 按原因串查下表；帧回 GDI 读回 |

### 原因串

| 现象（原因串） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `registration magic` 或 `registration version` | 用户态交来的载荷魔数或版本与 `rk3588gpu_uapi.h` 不一致 | 看用户态驱动与驱动包是不是同一次构建 | 重编用户态驱动；`RKG_PRESENT_BLT_REG_VERSION` 只在布局改动时加 1 |
| `registration flags` | 载荷的 `Flags` 保留位非 0 | 看用户态填了什么 | 第一版 `Flags` 必须填 0 |
| `registration queue index` | `QueueIndex` 不小于上下文的队列数 | 看 `CreateContext` 的 `QueueCount` 与登记里的号 | 用户态按自己建的队列数填；只用于核对与日志 |
| `workgroup size` | 一个工作组的调用数为 0、超过 1024，或不是 4 的倍数 | 看登记里的 `GroupSize` | 一个调用拷 16 字节（4 个像素），组必须是 4 的倍数 |
| `template stream` | 模板流的 GPU VA 为 0 或超 48 位、长度为 0，或长度超过 4096；第 2 版的转换模板流还看 `Reserved`（0 表示没带，越界也拒） | 看登记里的两个地址与两个长度；第 2 版再看 `reserved` 一项 | 模板流上传后先确认获得 48 位 GPU 地址；一段指令流远小于 4 KiB。第 2 版登记必须带转换模板流 |
| `surface format` | 源格式（登记）或源与目的格式（交帧）不是 `A8R8G8B8`、`X8R8G8B8`、`A8B8G8R8`、`X8B8G8R8`，也不是 10 位的 `A2B10G10R10`（31）；或 8 位源配了 10 位目的 | 看分配日志里的 `fmt` | 只做 32 位格式；别的格式回 GDI 读回 |
| `surface address` | 分配记录的 GPU VA 为 0 | 看同期的 `alloc … va` | 分配没映射或记录读错；查 `driver/alloc.c` 的记录 |
| `surface pitch` | 行距小于宽 × 4 | 看分配日志里的 `1920x1080 … pitch …` | 行距至少装下一行 |
| `surface geometry` | 宽或高为 0 | 看分配日志 | 参数不合格 |
| `present rectangle` | 源或目的矩形越界、为空，或与表面求交后发生裁剪 | 看 `ddi: Present` 行的 `src`、`dst` 与分配宽高 | 不做静默裁剪；查谁发的这一帧 |
| `stretch blt` | 源与目的矩形尺寸不等 | 看 `src`、`dst` 两对坐标的宽高 | 拉伸不支持（与 `PresentationCaps` 一致），这一帧回 GDI 读回 |
| `subrect outside the destination rectangle` | 子矩形越出 `DstRect`、为空，或子矩形表指针为空 | 看 `subrects` 与两个矩形 | GDI 正常只发 1 个整块子矩形 |
| `too many subrects` | 子矩形超过 6 个，或调用方提供的输出缓冲放不下 | 看 `subrects` 与缓冲大小 | 与 `RKG_DISP_BLT_OPS_MAX` 同口径，不截断 |
| `instruction output buffer` | 编四条指令时，输出缓冲为空或放不下 4 条 | 看调用方提供的指令位置与这项 Present 的 DMA 剩余空间 | 指令区与参数尾部要一起计入 `DmaSize`；空间不够时这一帧回 GDI 读回 |
| `parameter block address` | 参数块的 GPU VA 为 0 或超 48 位 | 看这次 DMA 缓冲的 GPU 地址 | DMA 缓冲在应用地址空间里没映射或地址计算错误；查 `dma va` 那一行 |
| `instruction registers` | 寄存器号超 8 位、64 位寄存器对越界，或参数、目标、长度三类寄存器重叠 | 看队列 CS 参数得到的地址寄存器与值寄存器，以及目标对 16:17 | 参数对与长度由 CSIF 计算（本板 92:93 与 94），不要写死；目标对由 `RKG_PRESENT_BLT_CALL_ADDR_REG` 约定 |
| `no 10-bit conversion template in the version-1 registration` | 帧的源是 10 位色深，上下文里却只有第 1 版登记 | 看拒绝行的 `src format`、`registration version` 与 `reserved` | 第 1 版登记没有转换模板流；用户态要用第 2 版登记并放好第三段模板流，这一帧回 CPU 读回 |

模板的选择结果不是拒绝，但也经同一个原因串函数：`plain copy template`、`red-blue swap copy template`、`10-bit conversion copy template`、`copy template surface format`。这几个码从 `0x100` 起取值，与拒绝码不同值，日志不会把交换模板打成拒绝原因。

## 呈现 GPU 拷贝的记录不完成

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 第一条 `(present blt)` 提交推环之后没有 `DMA_COMPLETED`；之后同一组反复 `takes over held fence … (partially executed …)`，`sched: stall kick … group G queue q no progress`，约 2 s 后 `tdr: ResetEngine node 0` | 命令流停在模板流的 `RUN_COMPUTE`：这条命令流没有申请计算资源。PanVK（D3D12 用户态驱动）登记的 0 号队列只申请 IDVS 与分块 | 看 `disp.pblt: copy … ops N bytes B dma <x>+D`：`B` 应为 `8 + 32 × N`、`D` 应为 `8 + 96 × N`（指令区开头有 `REQ_RESOURCE`）；旧驱动是 `32 × N` 与 `96 × N`。看推环行到第一次 `group G suspended` 之间有没有完成 | 用带 `REQ_RESOURCE` 的驱动。字节数已对、仍不完成时，查模板流本身（登记行的模板地址与长度、用户态的拷贝程序）。挂起与恢复不是原因，见[抢占的设计 › Blt 呈现记录与中途挂起](../../../kmd/scheduling/preemption/design.md#12.%20Blt%20呈现记录与中途挂起) |

## 日志限频

- Present 行由 `RkgObs(RKG_OBS_PRESENT)` 限频：前 16 条逐条、之后每 256 条一条。
- 执行行单独限频：前 8 条逐条、之后每 256 条一条。
- 普通上下文的拒绝详情行（`ddi: app-context blt`）只记前 8 条，之后只计数；计数是停设备那行的 `blt_app_ctx`。
- 空提交的“头是 `'DBLT'` 却没执行”原因行由 `driver/hwq_exec.c` 的 `RkgHwqGdiRecSkipObs` 计数限频（判据同 `RkgObs`）：前 16 条逐条、之后每 256 条一条。
- GPU 拷贝路线的帧级日志由 `RkgDispPBltSeq` 限频：前 8 条逐条、之后每 256 条一条。
- 计数不受限频影响。`W ddi: Present` 一条都没有但 `disp present counts` 的 `rejected` 非 0，可能是被限频，也可能是执行失败；看 `disp.blt: exec` 与 `rejected` 的差值。
