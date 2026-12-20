# blit 交换链的排障

本文件按"现象 → 原因 → 怎么查 → 处理"列出 BitBlt 交换链两条路线与 GPU 拷贝程序出过的问题。日志字段的含义见 [reference.md](reference.md)，路线怎么走见 [design.md](design.md)。

## 路线与交帧

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 蓝屏 `0x3B`，崩在 `dxgmms2!AddDmaBufferToPool` | 交帧让内核在应用的上下文上取 DMA 缓冲；该上下文建池时段集合为 0，池里没有 VidMm 分配，随后映射 GPU 地址读空指针 | 看内核的 `ddi: Present … (blt/fill)` 行与转储里崩溃上下文的池 | 只有 BitBlt 模型后备缓冲、六项条件全满足时才交帧，参数走上下文登记；旧实验开关与 32 字节私有数据不用 |
| `Present #n: gdi readback+blt FAILED (no window)` 加 `PresentMiss … -> S_OK` | `pDXGIContext` 里没有窗口，读回没有落点；源是共享面，内容由 dwm 取 | 看同一行的 `src=` 与 `MiscFlags`；看同一进程有没有 `PresentContext #n:` 行 | 共享面的帧不需要读回。1.0～1.3 表下应用的 BitBlt 交换链一定有窗口，出现这行说明这条帧不是窗口应用发的。1.4 起的表（WDDM 2.0 起的接口）下 `pDXGIContext` 不透明，共享面的帧应走 `path=shared_present_cb` 交给运行时，不会出现这一行；出现时说明装的用户态驱动没有 `shared_present_cb` 这条路线，2.6 档下任务栏与新窗口会不上屏，见 [flip 与合成交换链 › 排障](../flip-swapchain/README.md#排障) |
| `Present #n: gdi readback+blt FAILED (unsupported format)` 加 `PresentMiss … -> DXGI_DDI_ERR_UNSUPPORTED` | 后备缓冲既不是 32 位 RGB 的两族，也不是 `R10G10B10A2`，GDI 画不了 | 看 `PresentGdiBlt` 的 `unsupported format %s` | 应用改用 `B8G8R8A8`、`R8G8B8A8` 或 `R10G10B10A2` 的交换链 |
| 4 倍多重采样的窗口程序（例如 DXUT 的 DetailTessellation11）每帧回 `DXGI_DDI_ERR_UNSUPPORTED`，程序当设备丢失反复重建设备；用户态日志的 `Present #n:` 是 `path=gdi_readback`（改前），改后是 `path=resolve_present_cb` 加 `PresentResolve #n: not staged (multisampled source resolved):`（改名之前的包写 `not resolved:`） | 多采样的后备缓冲建成设备分配、没有 KMT 分配句柄；`pDXGIContext` 不透明时又取不到窗口，两条老路都交不出这一帧。改后走解析路线，走不了时看原因串 | 看 `CreateResource` 行的 `samples=` 与 `shared/primary falls back to device alloc`；看两条 `PresentResolve` 行的原因串、采样数与分配句柄 | 用带解析路线的用户态驱动（本模块的 `D3D-PRES-BLT-MSAA`）。原因串是 `no panfrost screen to import the staging allocation on` 或 `the runtime did not give Allocate and Deallocate2 callbacks` 时查设备与回调表；是 `no linear layout for this format and extent` 时查格式与尺寸 |
| 应用日志 `ERR: SwapChain11.cpp (present): Present failed: the D3D11 device was removed, HRESULT: 0x887A0020`，同一进程的 UMD 日志有 `PresentMiss … -> DXGI_DDI_ERR_UNSUPPORTED` | 这一帧交不出去，驱动回 `DXGI_DDI_ERR_UNSUPPORTED`；运行时据此把设备标成 `DRIVER_INTERNAL_ERROR`（`0x887a0020`），设备进入丢失状态，同一进程之后建对象都失败 | 在同一进程的 UMD 日志里找 `PresentMiss` 行与它上面的 `PresentGdiBlt … unsupported format` 或 `no hWindow`；看内核有没有 `fault` 与超时恢复（没有就是返回值引起，不是 GPU 挂住） | 让这一帧能交出去：格式是 `R10G10B10A2` 时采用 GPU 交帧或 GDI 读回缩位。仍交不出去的格式要应用换格式；不要把这个返回值当成只影响一帧 |
| ANGLE 应用报 `ERROR: SceneShaderGLES3: Vertex shader compilation failed:`，编译日志为空；同一进程的 UMD 日志没有 `shader create failed` 行 | 设备已被上一次交帧失败标成丢失（`0x887a0020`），ANGLE 的 D3D11 后端无法创建着色器对象。不是本驱动的着色器翻译失败 | 看 UMD 日志里有没有 `shader create failed #n: stage=… reason=…`（本驱动建着色器失败必写这一行）；看 `PresentMiss` 是否出现在编译失败之前；看内核 `fault`、`tdr/reset` 是否都是 0 | 先修前面的交帧失败；着色器这条会随设备丢失一起消失。不改 ANGLE |
| `PresentGdiBlt #n: fence not signaled in 1000 ms, proceeding` 之后画面是旧的 | 读回前的有界等待到点，GPU 仍在画，CPU 直接读 | 看同时段有没有设备丢失行；看内核有没有超时恢复 | 设备没丢时读回会等到超时恢复作为最后的处理；频繁出现要查 GPU 侧是否停止响应 |
| `PresentCb(blt) FAILED` 连续出现，且 `path=gpu_copy_present_cb` | 内核没有受理这次交帧：登记不在这个上下文上、登记被清掉，或内核拒绝提交 | 看行里的 `hr`；看内核的 `present blt reg`、`present blt gpu` 计数行与 `ddi: Present` 行 | 看 `present kit:` 的登记行；失败一次会落回 GDI 读回。要整进程停用 GPU 交帧，放关闭文件后重开程序 |
| 日志 `bltgpu switch: off (…)`，所有帧 `path=gdi_readback` | 关闭开关的某一处在场 | 看括号里写的是环境变量、固定路径还是 DLL 同目录 | 删掉对应文件或取消环境变量，重开程序 |
| 日志 `PresentGpu #n: not selected: …` | 这一帧没选 GPU 交帧；原因串见 [reference.md](reference.md) 的"没选 GPU 交帧的原因" | 看原因串后的 `hwnd=`、`client=`、`backbuffer=`、`format=`、`modifier=`、`switch=`、`kit=` | 按原因处理：界面没窗口、后备缓冲与客户区不同尺寸、格式不对、源是 AFBC、开关关着、拷贝程序没建好 |
| `PresentGpu #n: not selected: source is AFBC (modifier …), the gpu copy route reads linear memory …` | 源是 AFBC，拷贝程序按线性内存读写，选不了 GPU 交帧 | 看行里的修饰符、格式与尺寸；看主行的 `modifier=`；看建资源日志里这份缓冲的 `MiscFlags`、`BindFlags` 与 `pPrimaryDesc` | 窗口 BitBlt 交换链的后备缓冲已按线性建，不出现这一行。出现时源是带主表面描述或 `MiscFlags` 为 0x0 的缓冲，判定见 [AFBC 主表面](../afbc-primary/README.md#窗口-bitblt-交换链的后备缓冲)；帧落 GDI 读回，窗口不明（1.6.1 表）时回 `DXGI_DDI_ERR_UNSUPPORTED`、dwm 重建设备。AFBC 源改走中转之后的包上（`PresentStage #n: AFBC source decompressed to linear`），不再出现这一行 |
| `Blt FAILED #n: rotation not supported` | 应用要求带旋转的 blt | 看行里的 `Rotate=` | 旋转由系统合成完成；应用改用不旋转的 blt |
| `Blt FAILED #n: format pair not supported by blit` | 源或目的不能采样、不能作渲染目标，或是深度模板与压缩格式 | 看行里两边的格式与尺寸 | 换成颜色格式；这类 blt 不在呈现路径上 |

## GPU 拷贝程序

拷贝程序无法创建时，日志输出一次原因就不再输出。之后呈现仍然采用 GDI 读回，画面正常、CPU 时间回到基线。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `NIR validation failed gpu-win present copy program`，随后进程 `abort()` | 拷贝程序的 6 条 `load_ubo` 都未填写读取范围，NIR 校验器拒绝 `range=0` | 看日志的 `6 errors`，以及偏移 `0x0`、`0x8`、`0x10`、`0x14`、`0x18`、`0x1c` 的 `range=0` | 用带此修复的 D3D 用户态驱动；临时放 `C:\rock5t\rk_umd_bltgpu_off.txt` 并重开程序，退回 GDI 读回 |
| 拷贝什么也不复制：工作组的线程数是 0、FAU 字数 0，画面不动 | 建模板流时变体的工作组大小、参数块字数、红蓝交换标志、`WG_SIZE` 打包字还是 0。结构体是 `calloc` 出来的，这四项必须在上载块之前填，而建流在上载之前 | 读那段分配里三段模板流的字节：`WG_SIZE` 的立即数与 `FAU_0` 的高 8 位都是 0 | 在排版那一步填这四项，再建模板流 |
| 执行到一次拷贝就 abort，崩在 `cs_reg_tuple` 的上界断言 | 参数指针那一对 92:93 在构造器认的可用上界之上；断言要求 `reg + size ≤ cs_reg_count − nr_kernel_registers`，本板是 `92 + 2 ≤ 92`，不成立 | 看崩溃点的断言与 `cs_reg_count`、`unpreserved_cs_reg_count` 两个数 | 这一对按 `struct cs_index` 直接构造，只读不写，不走 `cs_reg_tuple` |
| `present kit: dev=… gave no CSIF props (cs_reg_count unknown)` 或 `present kit: CSIF props unusable: cs_reg_count=… unpreserved_cs_reg_count=…` | 取不到 CSIF 的属性，或内核保留的寄存器少于 4 个、放不下参数指针那一对 | 看行里的两个数，与板上队列的 CS 参数比对 | 查 panthor 上报的 CSIF 属性；这两条是硬失败，不建拷贝程序，呈现走 GDI 读回 |
| 电脑上（软件档）从头到尾没有 `present kit:` 开头的行 | 软件档的屏不是 panfrost，`PresentKit.cpp` 不进 DLL，进程里没有这段代码 | 看构建目录里有没有 `PresentKit.cpp.obj`；看 DLL 的组成 | 正常现象：软件档本来就不建拷贝程序，呈现走 GDI 读回 |
| `present kit: screen vendor … is not panfrost` | 屏报的厂商串不是 panfrost 的 `Arm`：软件屏（softpipe、llvmpipe）报 `Mesa`，没有 Mali 的编码器 | 看行里的厂商名 | 换到 panfrost 屏的设备上运行；软件档不需要处理。厂商名是 `Arm` 的仍被拒时，看认屏函数是不是比错了串 |
| `present kit: screen=… get_device_vendor=…; … keeps GDI readback` | 调用方给的屏是空指针，或屏没有取设备厂商的函数 | 看行里的屏指针与 `set` / `NULL` | 查调用点取得的是哪个屏；软件档与设备建了一半时会出现 |
| `present kit: no D3DDDI_DEVICECALLBACKS (cb=NULL, screen=…)` | 调用方没把设备回调表传进来，申请与映射都无从下手 | 看行里的屏指针 | 查调用点是不是漏传 `D3DDDI_DEVICECALLBACKS` |
| `present kit: calloc(… B) for struct PresentKit returned NULL` | 拷贝程序的结构体本身分配失败，进程内存不足 | 看行里的字节数 | 查进程内存与堆碎片；这一行只输出一次 |
| `present kit: …: params not fully pushed to FAU (push.count=… words = … B, … B needed)` | 参数块的读取没有全部降成 FAU 的推入常量：`push.count` 折成字节盖不到需要的范围——普通与交换变体是前 32 字节（偏移 28 的 `Height`），转换变体是 52 字节（偏移 48 的字节序字） | 看行里的 `push.count` 与两个字节数 | 查 `pushable_ubos` 的位与缺省 UBO 标志；模板流只装一个指针，少推一项就读到零 |
| `present kit: gpu_id=0x… is arch N, this copy program is only built for arch 10 (Mali-G610)` | GPU 架构不是 v10 | 看行里的 `gpu_id` 与架构号 | 别的架构要另编一份描述符打包，本模块只做 v10 |
| `present kit: screen gave no NIR compiler options for compute (screen=…)` | 屏没有留下计算阶段的 NIR 选项，编译链无法起头 | 看行里的屏指针 | 屏的初始化没走 panfrost 的正常流程，先查 `nir_options` 的填写 |
| `present kit: NIR lost first_ubo_is_default_ubo; not building the copy program` | 参数块不再走缺省 UBO 的推入常量，模板流只装指针就不够了 | 看行首是哪个变体 | 恢复 NIR 的缺省 UBO 标志；否则要另编 Mali 描述符，超出内核只写 `MOV` 与 `CALL` 的范围 |
| `present kit: …: pan_shader_compile produced 0 bytes` | panfrost 编译没有产出机器码 | 看行首是哪个变体 | 查编译链的输入 NIR 与 panfrost 的编译选项；这是硬失败，不要改成别的做法 |
| `present kit: …: tls_size=… wls_size=… (expected 0/0); not building the copy program` | 着色器要用栈或工作组共享内存，两者各要一段自己的缓冲，本模块不建 | 看行里的两个取值 | 保持着色器不用栈与共享内存；要用时先补 scratchpad 与共享内存的分配 |
| `present kit: N bytes of code, descriptors and template streams do not fit in 16384 bytes` | 三段机器码加六个描述符与三段模板流超过申请的四页 | 看行里的两个字节数 | 放宽分配页数，或缩小着色器；描述符不能拆到不同页 |
| `present kit: 10-bit convert template at 0x… does not follow the swap stream (0x…+N aligned to 64) as the kernel derives it` | 转换模板流的排版地址与内核的派生式（`SwapVa + align64(SwapSize)`）不一致；内核按派生式找第三段，排版一变就 `CALL` 错段 | 看行里的两个地址与对齐值 | 自检拦下时整套拷贝程序不建；查排版代码有没有在交换流与转换流之间插了别的东西 |
| `present kit: a WDDM2 callback is NULL (alloc/map/resident/lock)` | 设备回调表缺项，取不到分配、映射、驻留与加锁 | 看运行时给的 `DXGK_DEVICEINFO` 里回调表的版本 | 查运行时的 WDDM 版本；缺项时不建拷贝程序 |
| `present kit: pfnAllocateCb hr=… size=…` | 设备分配申请失败 | 看行里的 HRESULT 与尺寸 | 按 HRESULT 查分配契约与段集合；已申请的资源会按顺序退回 |
| `present kit: pfnMapGpuVirtualAddressCb hr=… pages=…` | 映射本进程的 GPU 地址失败 | 看行里的 HRESULT 与页数 | 查分页队列与地址空间是否可用；失败时分配与分页队列都会退回 |
| `present kit: pfnMakeResidentCb hr=…` | 驻留失败 | 看行里的 HRESULT | 查显存是否足够；失败时分配与分页队列都会退回 |
| `present kit: pfnLock2Cb hr=…` | 上载前锁不出 CPU 地址 | 看行里的 HRESULT | 查分配的 CPU 可见属性；此时整个拷贝程序释放 |
| `present kit: paging fence … wait=… (timeout or failed)` 或 `paging wait refused fence=…` | 等不到分页队列的栅栏值，分配或映射没完成 | 看行里的栅栏值与等待结果 | 查分页队列是否停止响应、有没有超时恢复；等待上限 10 秒 |
| `present kit: destroy left va=… unreleased` | 拆设备时按地址释放分配失败，这段显存没退回 | 看行里的地址与同期的内核行 | 查释放顺序（GPU 地址、分配、分页队列）与 VidMm 的返回值 |
| `present kit: … template stream not built; not building the copy program` 或 `… template stream is N bytes, the contract allows at most 4096` | 模板流用构造器编不出来，或长度超过契约上限 | 看行首是哪个变体（straight / R/B swap / 10-bit convert）、行里的字节数与上限 | 查构造器的容量与寄存器上界；上限是内核能接受的 4096 字节，不能放宽用户态那一侧 |
| `present kit: register FAILED: escape 0xc41 … hr=…` 或 `… returned status=…` | 登记没成：Escape 回错，或内核拒了载荷里的某个字段 | 看行里的 HRESULT、信封 status 与内核对同一帧的登记拒绝行 | 按内核行写的字段名改载荷；改不动就确认这条路线整进程已退回 GDI 读回 |
| `present kit: register: no runtime hContext for pipe=…` | 取不到交帧用的上下文句柄，登记不能落到别的上下文上 | 看行里的 pipe 指针；比对交帧行的 `hContext` | 查 panfrost 的上下文是否已建好；这一条是硬失败 |
| `present kit: N devices already tracked, device=… cannot be tracked` | 每个进程最多跟 8 台设备，第 9 台没有拷贝程序 | 数日志里的 `device=%p` 有几个不同的值 | 正常上限；一个进程通常只有一台设备，出现这行要查是不是遗漏了销毁 |
| 建好后没有 `present kit: ready gpu_id=0x…` 行，也没有任何 `present kit:` 失败行 | 进程没有遇到要建拷贝程序的帧：没有 BitBlt 模型窗口帧，或窗口、尺寸、格式、关闭开关任一不满足，选路没走到第 6 项 | 看 `PresentGpu #n: not selected:` 的原因串与 `switch=`、`kit=` 两项；看有没有设复现钩子 `RK_D3D10_FAKE_SCREEN=pan10` | 正常现象：只有满足前四项、开关开着、才会建与登记；电脑上可用复现钩子主动触发 |

- 拷贝程序在进程里按设备各建一套，与设备同寿命；交帧上下文换了（组重建）时在新上下文上再登记；建或登记失败一次就不再重试，整个进程走 GDI 读回。
- 建成功时日志给出这段分配的 GPU 地址、三个变体的机器码长度、参数块字数、推入字数与三段模板流，例如 `present kit: ready gpu_id=0x06000000 va=0x800000010000 variants=3 group=64 words=8 push=8/8/13w regs=…/…/… code=…/…/… B template=0x800000010000+…/0x800000010300+…/0x800000010400+… B`。
- 每段模板流不超过 512 字节：上限是 64 条 64 位指令（`PRESENT_KIT_TPL_INSTRS_MAX`），比契约头给内核的 4096 字节更紧，超了整段不建。
- 行里的 `push=A/B/Cw` 是三个变体各自推入 FAU 的 32 位字数。前两个不小于 8（32 字节）、转换变体不小于 13（52 字节）时，参数块读到的字段才整块在 FAU 里。
- 登记成功后再有一行 `present kit: owner=d3d10 device=0x… ready and registered on context=…`。没有这一行就是没走到登记，或者登记失败。
- 认 panfrost 屏看 `get_device_vendor()` 的厂商串，不看驱动名。panfrost 报 `Arm`，软件屏（softpipe、llvmpipe）报 `Mesa`。

## 拷出来的画面不对

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| 矩形左边不是 4 的倍数时画面错位，或 GPU 报地址非对齐 | 16 字节快路径按 128 位访问。行内地址是基址 + y × 行距 + x0 × 4，矩形左边界或行距不整除时落不到 16 字节边界 | 看参数块的 `SrcVa`、`DstVa` 与两个行距，再看矩形左边界能否被 4 像素整除 | 快路径按 `((src_addr \| dst_addr) & 15) == 0` 判，不满足就走逐像素拷 |
| 矩形下方多出几行，或读到相邻分配的内容 | 着色器按组号 Y 起行。模板流起的组数大于 `Height` 时，多出的组会读写矩形外的行 | 看参数块的 `Height` 与模板流的组数 Y 是否相等 | 内核按 `GroupCountY = Height` 起组；着色器按 `Height` 再裁一次，多出的组整组跳过 |
| 整幅画面错乱，或拷过来的像素全是 0 | 参数块没有整块降成 FAU 推入常量，模板流只装一个指针，后面的字段读不到 | 看有没有 `params not fully pushed to FAU` 这一行 | 查 `pushable_ubos` 的位与缺省 UBO 标志；这条是硬失败，不改成别的做法 |
| 只交一帧时屏上是上一帧（连续交帧时看不出），只交一帧的窗口一直是黑的；屏上别处一有变化（另开一个窗口），窗口立刻显示出交上去的那一帧。用户态与内核日志都正常：交帧返回成功、`disp.pblt: copy #n ok`、`DMA_COMPLETED` | 模板流运行完计算就回到内核，拷出的像素还在 GPU 的 L2 里；目的暂存表面是系统内存，内核报完成后系统从内存读它，读到的是上一帧留下的内容 | 看 `present kit: ready` 行的 `template=…+120` 还是 `…+144`；屏上取点用 `d3d9probe -tri` 或 `d3d11probe -oneframe`，每次 Present 后 300 ms 取点 | 用模板流结尾写回 L2 与 LS 缓存再返回的用户态驱动。换了仍落后时，说明系统读暂存表面不等这次提交完成，按 [D3D9 窗口呈现](../../../d3d9/present/windowed/README.md)的"拷贝完成后帧怎么到屏上"一节查 |

- 三处判据都取自参数块与编译结果，与内核写的模板流无关；模板流只要把指针装进 FAU_0、按登记的组数起组。
