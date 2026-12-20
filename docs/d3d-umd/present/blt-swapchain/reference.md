# blit 交换链的日志与开关

本文件只列本模块的日志行、开关、拷贝程序的参数块与描述符，以及登记的日志行。采样口径见文末。

## 日志行

| 行 | 字段 | 何时打 |
|---|---|---|
| `Present #n:` 的 `path=` | `gdi_readback`、`gpu_blt`、`gpu_copy_present_cb`、`resolve_present_cb`、`flip_present_cb`、`compose_present_cb`、`shared_present_cb`、`sw_flush_frontbuffer` | 每个 `_Present` 一次；`shared_present_cb` 的交帧行与失败行见 [flip 与合成交换链的日志](../flip-swapchain/reference.md) |
| `Present #n: gdi readback+blt ok\|FAILED` | 读回耗时；失败分 `no window`、`unsupported format`、其它 | 每次 GDI 读回 |
| `PresentGdiBlt #n: no hWindow in pDXGIContext` | — | `pDXGIContext` 里取不到窗口 |
| `PresentContext #n: pDXGIContext=%p is an opaque runtime value with DXGI table %s, not read as D3DKMT_PRESENT: the window is unknown (…)` | 取值、建设备时的 DXGI 表版本 | `pDXGIContext` 判为不透明值（1.4 起的表，或小于 `0x10000`），驱动不解引用 |
| `PresentGdiBlt #n: unsupported format %s` | 格式名 | 格式不是 `B8G8R8A8` / `R8G8B8A8` 两族，也不是 `R10G10B10A2` |
| `PresentGdiBlt #n: fence not signaled in %d ms, proceeding` | 等待上限 | 读回前没等到栅栏，设备也没丢 |
| `PresentGdiBlt #n: texture_map failed` / `GetDC failed` | — | 映射或取窗口 DC 失败 |
| `PresentGdiBlt #n: StretchDIBits failed (gle=%lu)` | GDI 的错误码 | GDI 画失败 |
| `PresentBlt #n:` | 不交帧的原因、`hSurface`、`hAllocation`、`hDst`、目的分配 | Blt 帧的条件不具备 |
| `PresentCb(blt) ok\|FAILED #n:` | `hr`、设备、两个分配、上下文、子资源、`Flags`、`FlipInterval` | Blt 帧交帧之后 |
| `PresentGpu #n: not selected:` | 第一个不满足的原因、`hSurface`、`Flags`、窗口、客户区与后备缓冲尺寸、格式、修饰符、开关、拷贝程序、源 `MiscFlags / BindFlags`；窗口不明时行尾加 `window=unknown (opaque pDXGIContext)` | 每种原因第一次，只对没选 GPU 交帧的 Blt 帧 |
| `PresentResolve #n: staging allocation (%s): %ux%u source format=%s dxgi=%u samples=%u MiscFlags=0x%x BindFlags=0x%x -> staging format=%s dxgi=%u hAllocation=0x%x (linear, pitch 256-byte aligned; …)` | 中转原因、尺寸、源的格式名、DXGI 格式号、采样数与两组标志，落点的格式名与 DXGI 格式号（FP16 源是 `R10G10B10A2_UNORM`、24）、KMT 分配句柄 | 换了（或第一次建）中转分配时，前 3 次全写，之后详细级每 60 次、缺省级每 1024 次一行 |
| `PresentResolve #n: not staged (%s): %s (hSurface=%p srcSub=%u samples=%u format=%u)` | 中转原因、原因串（九条，见下文）、源与子资源、采样数、DXGI 格式 | 中转路线走不了、这一帧落 GDI 读回时，每次失败都计数，按采样口径限频：前 3 次全写，之后详细级每 60 次、缺省级每 1024 次一行；行内 `#n` 是累计的失败帧数，不分原因 |
| `PresentCb(blt) ok\|FAILED #n:` 的 `hSrcAllocation` | 多重采样的帧这里写的是中转分配的句柄，不是源资源的（源资源 `hAllocation=0x0`） | 同常规 Blt 交帧 |
| `PresentGpu #n: not selected: source is AFBC …` | 修饰符、`hSurface`、子资源、尺寸、格式 | 旧包：源是 AFBC 且原因串是格式那一项时，另写一行。AFBC 源改走中转之后不再出现 |
| `PresentStage #n: <原因> (…)` | 原因（`format converted for the copy program`、`multisampled source resolved`、`AFBC source decompressed to linear`）、`hSurface`、子资源、`Flags`、尺寸、格式、采样数、源的 `MiscFlags/BindFlags`、窗口不明时 `window=unknown` | 走中转路线 `resolve_present_cb` 的帧，每种原因第一次写 |
| `PresentGpu totals at %s (this process): gpu_copy=… not_candidate=… …` | 各原因的进程级计数 | 设备销毁 |
| `Blt #n:` | 走的是哪条路（`resource_copy_region`、`blit(stretch)`、`blit(convert)`、`blit(afbc)`）、目的与源的子资源、矩形、标志、旋转、两边格式与尺寸 | `pfnBlt` 执行之后 |
| `Blt FAILED #n:` | 原因、`hr`、目的与源的子资源、矩形、标志、旋转 | `pfnBlt` 回错 |
| `Blt1 #n: <路径> hr=… hDst=… DstSub=… dst=[…] dst[…] hSrc=… SrcSub=… src=[…] src[…] Flags=… Rotate=…` | 路径（`copy_region`、`blit`、`blit(resolve)`、`empty`）、两边的子资源、矩形、分配、尺寸、采样数与格式；失败时 `Blt1 FAILED #n:` 另写原因 | 11.1 表的 `Blt1` 每次调用（按采样口径） |

- `PresentResolve #n: not staged` 的原因串共九条，照日志原文列出。`DxgiFns.cpp` 的 `PresentResolve` 三条：源不是纹理 `the source is not a texture`；源不是第 0 层 `the source subresource is not the first layer`；源格式没有落点格式 `the source format has no staging format the copy program takes`（选路已按 `FormatStageable` 挡掉，只作防御）。`Resource.cpp` 的 `ResourceCreatePresentResolve` 六条：认不出能导入中转分配的 panfrost screen `no panfrost screen to import the staging allocation on`；运行时没给那两个回调 `the runtime did not give Allocate and Deallocate2 callbacks`；源后备缓冲的宽或高为零 `the source back buffer has a zero extent`；该格式与尺寸没有线性布局 `no linear layout for this format and extent`；分配被拒 `pfnAllocateCb refused the staging allocation`；导入被拒 `resource_from_handle refused the staging allocation`。
- GDI 读回接三种源像素：`B8G8R8A8` 族直接拷，`R8G8B8A8` 族逐像素换 R/B，`R10G10B10A2` 逐像素把 10 位缩到 8 位。三种都不另写日志，只在 `Present #n: gdi readback+blt ok` 行报告耗时。

## 关闭开关

BitBlt 模型交换链的 GPU 交帧缺省开；下面三处任一处关，整进程退回 GDI 读回，不建也不登记拷贝程序。

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| 环境变量 `RK_UMD_BLTGPU` | 恰好为 `"0"` 时关 | 不设 | 进程第一次遇到满足窗口、尺寸与格式条件的 BitBlt 模型帧时读一次 |
| `C:\rock5t\rk_umd_bltgpu_off.txt` | 存在且不是目录时关 | 不存在 | 同上 |
| DLL 同目录的 `rk_umd_bltgpu_off.txt` | 存在且不是目录时关 | 不存在 | 同上 |
| `RK_D3D10_FAKE_SCREEN` | 字符串 `pan10` | 不设 | 建设备时读一次；只在电脑上用 |

- 次序是环境变量 → 固定路径 → DLL 同目录，前面的赢；只有环境变量恰好是 `"0"` 才算关，`"00"`、空串、`"0 "` 都按缺省开（`UmdPolicy.h` 的 `EvaluateProcessSwitch`，开关描述 `BLTGPU_SWITCH`）。
- 日志写起作用的那一处，形如 `bltgpu switch: off (file C:\rock5t\rk_umd_bltgpu_off.txt, read once per process): every present keeps the gdi readback route; the copy program is not built or registered`。
- Flip 帧、有目的资源的帧、不是 BitBlt 模型后备缓冲的帧都不读这个开关。
- `RK_D3D10_FAKE_SCREEN=pan10` 是电脑上的复现钩子：设了之后建设备时会主动走一次拷贝程序的建与登记，于是电脑上也能看到"没建出来"的退回两行。板上不设。

### 没选 GPU 交帧的原因

`PresentGpu #n: not selected:` 行里的原因串与含义如下。每种原因第一次写全，之后只计数；设备销毁时的总数行按同样的先后列出计数（`PresentGpuReasonName`）。

| 原因串 | 含义 | 处理 |
|---|---|---|
| `not a candidate for the gpu copy route` | 软件档、有目的资源、Flip 或合成交换链的帧；这一帧本就不在这条路线的考虑范围 | 不写这一行 |
| `not a bitblt-model back buffer` | 源带 `MISC_SHARED`，或没有 `BIND_PRESENT`（dwm 的共享面就是这一种） | 路线不变，GDI 读回或交帧照旧 |
| `no window` | `pDXGIContext` 里没有有效窗口；窗口不明时不报这一项 | 路线不变 |
| `back buffer size != client size` | 后备缓冲尺寸与窗口客户区不同 | 路线不变；应用改窗口尺寸或交换链尺寸 |
| `format is not a B8G8R8A8/R8G8B8A8/R10G10B10A2 family` | 格式不在接的族里，或源是 AFBC（另有一行说明） | 路线不变；10 位格式没建好变体时落 `present kit not ready`；AFBC 源落 GDI 读回 |
| `RK_UMD_BLTGPU switch off` | 关闭开关任一处关 | 删掉关闭文件或改环境变量后重开程序 |
| `present kit not ready` | 拷贝程序没建出来或登记失败（原因行在它上面） | 看 `present kit:` 开头的行；整进程已退回 GDI 读回 |

- 内核不认用户态带的 32 字节私有数据：板上实测这份数据到不了 `DxgkDdiPresent`（内核行 `priv 0 @null []`），参数改由上下文登记传（开发板实测）。
- 登记的内容与布局见 [design.md](design.md) 的"登记给交帧用的上下文"一节，内核行的样子见 [渲染类 Escape 的参考](../../../kmd/uapi/render-escapes/reference.md)。

## 拷贝程序：参数块与描述符

拷贝程序是用户态预先编好的计算着色器与两个描述符。内核在呈现的 DMA 缓冲里只写 `MOV`、`CALL` 与一块 64 字节的参数块，模板流本身由用户态登记给上下文。本节写参数块与两个描述符的布局，以及上载后留给模板流的那组取值。

### 参数块

参数块的定义在 GPU 内核驱动与用户态驱动共用的契约头 `driver/rk3588gpu_wddm.h` 的 `RKG_PRESENT_BLT_PARAMS`。着色器按小端读它：每个地址是两个连续的 32 位，其余字段是 32 位。

| 偏移 | 长度 | 字段 | 含义 |
|---|---|---|---|
| 0 | 8 | `SrcVa` | 源矩形左上角像素的 GPU 地址 |
| 8 | 8 | `DstVa` | 目的矩形左上角像素的 GPU 地址 |
| 16 | 4 | `SrcPitch` | 源行距，字节 |
| 20 | 4 | `DstPitch` | 目的行距，字节 |
| 24 | 4 | `Width` | 要拷的矩形宽，像素 |
| 28 | 4 | `Height` | 要拷的矩形高，像素 |
| 32 | 4 | `GroupCountX` | 工作组数 X = 宽 ÷ (4 × 工作组大小) 向上取整 |
| 36 | 4 | `GroupCountY` | 工作组数 Y = 矩形高，一个工作组一行 |
| 40 | 4 | `GroupCountZ` | 恒 1 |
| 44 | 4 | `GroupSize` | 每个工作组的调用数，须与登记的一致 |
| 48 | 4 | `Reserved[0]` | 目的表面的字节序（内核写）：0 = B,G,R,A，1 = R,G,B,A。转换模板按它选写的字节序；普通与交换模板不读 |
| 52 | 12 | `Reserved[1]` | 0 |

- 编译期核对：`pan_present_kit.c` 用 `static_assert` 钉住总长 64 字节与六个偏移。偏移的取值是 `SrcVa` 0、`DstVa` 8、`SrcPitch` 16、`DstPitch` 20、`Width` 24、`Height` 28；另核偏移 48 的 `Reserved`。契约头一改，这里就编不过。
- 着色器只用矩形宽与高、两个行距、两个地址，以及自己的组号与组内号。工作组数由内核写进模板流，着色器不读它。
- 右边界按矩形宽裁：每个调用先判自己那 4 个像素是否在宽内。
- 下边界按矩形高裁：组号 Y 不小于 `Height` 时整组跳过。`GroupCountY = Height` 是内核起组的约定，不是硬件保证。
- 一次拷 16 字节的快路径还要求地址对齐。行内地址是 `SrcVa + y × SrcPitch + x0 × 4`，目的同理。矩形左边不是 4 像素的倍数、或行距不是 16 字节的倍数时，128 位访问落在非对齐地址上。快路径因此判 `((src_addr | dst_addr) & 15) == 0`，不满足就逐像素拷。
- 矩形宽小于 4、或最后一组右侧不足 4 个像素时，逐像素拷，不越过右边界。

### 两个描述符

三个变体的排布相同，逐项按 64 字节对齐：

| 顺序 | 内容 | 模板流怎么用 |
|---|---|---|
| 1 | 三份机器码 | 着色器指针装进模板流，`CALL` 时由硬件取指 |
| 2 | 三个 `SHADER_PROGRAM` | 装进 `SPD_0` 与同组的寄存器 |
| 3 | 三个 `LOCAL_STORAGE` | 装进 `TSD_0` |

`SHADER_PROGRAM` 的字段按 panfrost 给计算程序填的取同一组值：阶段是计算、寄存器分配按编译出的寄存器数、代码地址指到本变体的机器码、preload 取编译结果的高 16 位、非规格化数的处理取编译结果的两个标志位。

`LOCAL_STORAGE` 只有一个字段非 0：`WLS Instances`。这个着色器不用栈，也不用工作组共享内存，panfrost 的打包函数在 `wls.size == 0` 时并不留空，而是显式写这一项表示"没有工作组共享内存"。该字段带 log2 修饰，落位是描述符第 1 个字的第 0～4 位 = `log2(0x80000000)` = 31；`TLS Size`、`WLS Size Base`、`WLS Size Scale`、两个基址与地址模式都是 0。描述符因此不是全 0，不能按全 0 填 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_desc.c:836-846]。

- 上载完成时写一行日志，例如 `present kit: ready gpu_id=0x06000000 va=0x800000010000 variants=3 group=64 words=8 push=8/8/13w regs=…/…/… code=…/…/… B template=0x800000010000+…/0x800000010300+…/0x800000010400+… B`。行里的 `va` 是这段分配在本进程的 GPU 地址，代码与描述符的地址都由它加偏移算；`template=` 后是三个变体（普通、红蓝交换、10 位转换）的模板流地址与字节数，写法是 `0x<地址>+<字节数>`，每段不超过 512 字节，第三段紧跟第二段按 64 字节对齐。
- 每段模板流不超过 512 字节，即 64 条 64 位指令（`PRESENT_KIT_TPL_INSTRS_MAX`）。构造器编出来超过这个长度时整段不建、走 GDI 读回；契约头给内核的上限是 4096 字节，本模块自己收得更紧。
- 每段模板流 144 字节（18 条，结尾多写回缓存的三条），`template=` 与登记行里写 `…+144`、`…/144`。板上看到 120 说明装的用户态驱动没有结尾写回，只交一帧时屏上会落后一帧（开发板实测）。
- 同一行里的 `words=8` 是模板流装进 FAU_0 的 64 位字数，`push=8/8/13w` 是三个变体各自推入 FAU 的 32 位字数（编译结果的 `push.count`）。普通与交换变体 8 个字 = 32 字节，盖到偏移 28 的 `Height`；转换变体要盖到偏移 48 的字节序字，即 13 个字（52 字节），不足时编完就放弃建。
- 三个变体、六个描述符与三段模板流排在同一段设备分配里，固定 16384 字节（四页），每项按 64 字节对齐。显存用量与对齐的细节见 [design.md](design.md) 的"显存用量与对齐"一节。
- 参数块不在这段分配里。它在呈现的 DMA 缓冲里，每个带 Blt 的帧重写一次（[推断]）。
- 留给模板流的取值有六项：代码地址、`SHADER_PROGRAM` 地址、`LOCAL_STORAGE` 地址、`WG_SIZE` 打包字（工作组 64 × 1 × 1、不合并工作组）、工作组大小、参数块的 64 位字数（8）。另有每线程寄存器数与红蓝交换标志，供选步长与选变体。

### 不建拷贝程序时的日志

| 行 | 含义 |
|---|---|
| `present kit: screen vendor %s is not panfrost; …` | 屏不是 panfrost（软件档、别的驱动），呈现路径保持 GDI 读回 |
| `present kit: screen=%p get_device_vendor=%s; … keeps GDI readback` | 调用方给的屏是空指针，或屏没有取设备厂商的函数；行里写屏指针与该项有没有 |
| `present kit: no D3DDDI_DEVICECALLBACKS (cb=NULL, screen=%p) …` | 调用方没给设备回调表，无法申请与映射 |
建拷贝程序分两步：先编译（`pan_present_kit_compile`，核架构与 CSIF、编译三个变体），成功之后才申请分配，再排版写入（`pan_present_kit_layout`）。下表前一组行出现时还没有申请任何分配。

编译一步（申请分配之前）：

| 行 | 含义 |
|---|---|
| `present kit: dev=%p gave no CSIF props (cs_reg_count unknown); not building the copy program` | 取不到 CSIF 的属性，无法计算出参数指针所在的寄存器号 |
| `present kit: gpu_id=0x%08x is arch %u, this copy program is only built for arch 10 (Mali-G610)` | GPU 架构不是 v10 |
| `present kit: CSIF props unusable: cs_reg_count=%u unpreserved_cs_reg_count=%u (need unpreserved >= 4 and cs_reg_count - unpreserved >= 2); not building the copy program` | 内核保留的寄存器少于 4 个，或保留之后放不下参数指针那一对；内核侧同样会拒这种队列 |
| `present kit: panfrost gave no NIR compiler options for arch %u; not building the copy program` | panfrost 编译器没有这一架构的 NIR 选项 |
| `present kit: allocating %u bytes for the compiled copy program failed; not building the copy program` | 存放编译结果的结构分配失败 |
| `present kit: %s: building the NIR shader failed; not building the copy program` | 这一变体（`straight`、`R/B swap`、`10-bit convert`）的 NIR 没有建出 |
| `present kit: %s: cloning the NIR shader failed; not building the copy program` | 编译前复制 NIR 失败 |
| `present kit: %s: NIR lost first_ubo_is_default_ubo; not building the copy program` | 预处理之后缺省 UBO 标志丢失，参数块进不了 FAU |
| `present kit: %s: params not fully pushed to FAU (push.count=%u words = %u B, %u B needed); not building the copy program` | 参数块没有整块降成 FAU 的推入常量：普通与交换变体要盖到偏移 28 的 `Height`（32 字节），转换变体要盖到偏移 48 的字节序字（52 字节） |
| `present kit: %s: pan_shader_compile produced 0 bytes; not building the copy program` | 编译结果为空 |
| `present kit: %s: tls_size=%u wls_size=%u (expected 0/0); not building the copy program` | 着色器要用栈或工作组共享内存 |

申请分配（D3D 用户态驱动一侧，编译成功之后）：

| 行 | 含义 |
|---|---|
| `present kit: calloc(%u B) for struct PresentKit returned NULL …` | 拷贝程序结构本身分配失败 |
| `present kit: a WDDM2 callback is NULL (alloc/map/resident/lock)` | 设备回调表缺项，无法申请与映射 |
| `present kit: pfnCreatePagingQueueCb hr=…` / `pfnAllocateCb hr=… size=…` / `pfnMapGpuVirtualAddressCb hr=… pages=…` / `pfnMakeResidentCb hr=…` / `pfnLock2Cb hr=…` | 分页队列、分配、映射、驻留、加锁失败，行里带 HRESULT 与尺寸 |

排版一步（写进已申请的分配）：

| 行 | 含义 |
|---|---|
| `present kit: no compiled copy program to lay out (program=%p, %u of %u variants); not building the copy program` | 调用方没有给编译结果 |
| `present kit: no allocation to lay out the copy program in (cpu=%p va=0x%llx size=%u); not building the copy program` | 分配的 CPU 映射为空，或 GPU 地址、长度为 0 |
| `present kit: %s template stream: cs_builder ran out of space (capacity %u instructions, regs 0-%u of %u); not building the copy program` | 这一变体的模板流超过 64 条指令，一行写出容量与寄存器范围 |
| `present kit: %s template stream is %u bytes, the contract allows at most %u; not building the copy program` | 模板流超过契约的 4096 字节 |
| `present kit: 10-bit convert template at 0x%llx does not follow the swap stream (0x%llx+%u aligned to %u) as the kernel derives it; not building the copy program` | 转换模板流不在内核派生的地址上 |
| `present kit: %u bytes of code, descriptors and template streams do not fit in %u bytes; not building the copy program` | 排版放不下 16384 字节 |

- 这几行都只在建拷贝程序时输出一次，不随帧刷屏。

### 登记的日志行

登记在每台设备第一次要用拷贝程序时做一次。成功或失败各写一行，失败之后整个进程不再试，因此这几行不随帧刷屏。

| 行 | 含义 |
|---|---|
| `present kit: ready gpu_id=… variants=3 … template=…/…/… B` | 三段模板流已上载；`template=` 三项是普通、红蓝交换与 10 位转换的地址与字节数 |
| `present kit: registered with context=%p device=%p version=2 template=%llx/%u swap=%llx/%u conv=%llx/%u group=%u src_fmt=%u[ owner=%s]` | 内核接受了登记；`context` 与交帧回调填的 `hContext` 是同一个值；`conv=` 是转换模板流的派生地址与登记长度。D3D10/11 的行没有 `owner=`；D3D9 前端的行末尾是 ` owner=d3d9` |
| `present kit: register: kit=%p ready=%u …; the present path keeps gdi_readback` | 没有可登记的拷贝程序，没建出来或已销毁 |
| `present kit: register: cb=%p pfnEscapeCb=%s; …` | 设备回调表里没有 Escape 回调，登记无从发起 |
| `present kit: register: no runtime hContext for pipe=%p …` | 取不到交帧用的上下文，不能登记到别的上下文上 |
| `present kit: register refused: template stream GPU address is 0: …`、`… template stream length out of range: …` 或 `… convert stream is not at the derived address: …` | 本地先核，三段地址非 0、长度在 1～4096、转换流的排版地址与派生式一致，不成立就不发 Escape |
| `present kit: register FAILED: escape 0xc41 (device=… context=…) hr=…, envelope status=…` | Escape 回错，行里带 HRESULT 与信封状态 |
| `present kit: register FAILED: escape 0xc41 (device=… context=…) returned status=… (the kernel refused the registration)` | Escape 成功但内核拒，行里带 NTSTATUS 数值 |
| `present kit: owner=d3d10 device=%p has no copy program (reason above); every present of this process keeps gdi_readback` | 建失败；原因行在它上面 |
| `present kit: owner=d3d10 device=%p could not register the copy program (reason above); every present of this process keeps gdi_readback` | 登记失败（第一次或换上下文之后）；原因行在它上面 |
| `present kit: owner=d3d10 device=%p ready and registered on context=%p (%s); the present path may use the GPU copy` | 建好并登记完，这条路线可用；括号里写 `first use` 或 `after context change` |
| `present kit: owner=d3d10 device=%p context changed %p -> %p (panfrost group rebuilt; …); registering the copy program again (#%u)` | 交帧上下文换了（组重建），在新上下文上再登记 |
| `present kit: device=%p dropped with the device (copy program destroyed\|never built, re-registered %u times)` | 拆设备时收回分配（GPU 地址随分配释放）；写出换上下文后再登记的次数 |
| `present kit: %u devices already tracked, device=%p cannot be tracked …` | 设备表满 8 项，这台设备没有拷贝程序 |

- D3D9 前端也用这套拷贝程序与登记。它自己的行都带 `owner=d3d9`，列在 [D3D9 窗口呈现](../../../d3d9/present/windowed/README.md)的"日志行"一节；上表的原因行两个前端共用。
- 计数口径：失败行每台设备写一次，之后调用方直接回空，不再写也不另开计数行。设备表满那一行走采样，前 3 次全写。
- 电脑上没有 panfrost 屏，无法创建拷贝程序，因此 `registered` 与 `register FAILED` 两类行只能在板上看到。电脑上能复现的是建失败之后的两行，办法见 [testing.md](testing.md) 的"电脑上复现建与退回"一节。

## 采样

- `Present`、`PresentCb*`、`PresentGdiBlt` 的失败行、`PresentMiss` 都走统一采样。前 3 条全打；之后详细开关下每 60 条一条，缺省每 1024 条一条。
- `Blt #n` 与 `Blt FAILED` 各用一个计数器，成功与失败分开采样。
