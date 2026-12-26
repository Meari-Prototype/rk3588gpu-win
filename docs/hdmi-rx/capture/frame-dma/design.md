# 帧写入与缓冲的设计

本文件写缓冲池、帧 DMA 与轮转、缓存维护和格式转换的设计。寄存器与硬件规则见 [platform.md](platform.md)。

## 概述

1. 应用打开采集引脚、引脚进入 `KSSTATE_ACQUIRE` 时，Windows 采集接口调用本模块的"开始"：按当前信号描述分配缓冲，配置并打开帧 DMA。
2. 接收控制器每写完一帧产生 `dma` 中断。ISR 记下事件与时刻；DPC 推进缓冲状态机，并置位 `PinKickEvent` 唤醒设备级专用高优先级处理线程，在 `PASSIVE_LEVEL` 同步调用 `KsPinAttemptProcessing(Pin, FALSE)`。
3. 引脚处理函数调用本模块的"取帧"，获得最新完成的一帧；先对该块执行整块缓存失效维护，再调用"转换"直接从可缓存帧缓冲转换并写入应用的帧缓冲（按输出行分成若干条带，由处理线程与工作线程并行转换，见"性能"），全部条带做完后调用"归还"（CPU 只读帧缓冲，归还前不再维护，理由见"缓存维护"）。
4. 信号描述的代号变化、引脚停止或设备停止时，调用"停止"：关闭 DMA，等待最后一次中断；缓冲环的状态保留到下一次"开始"（开始先复位）。

## HRX-CAP-FDMA-BUF 缓冲池

### 大小

行距 = 一行的字节数按 64 字节向上取整。各存储格式的平面：

| 存储格式 | 输入色彩格式 | Y 平面（或唯一平面） | UV 平面 |
|---|---|---|---|
| BGR24 | RGB | 行距 = ALIGN(3 × 宽, 64)，高 行 | 无；`DMA_CONFIG3` 写与 Y 相同的地址 |
| NV24 | 4:4:4 | 行距 = ALIGN(宽, 64)，高 行 | 行距 = ALIGN(2 × 宽, 64)，高 行 |
| NV16 | 4:2:2 | 同上 | 行距 = ALIGN(宽, 64)，高 行 |
| NV12 | 4:2:0 | 同上 | 行距 = ALIGN(宽, 64)，高 ÷ 2 行 |

- UV 平面紧跟 Y 平面：UV 起点 = 缓冲起点 + Y 行距 × 高。
- 隔行信号的高是一帧（两场）的高。
- 每块缓冲的大小按 64 KB 向上取整。最大一块（4096×2160 的 BGR24 或 NV24）为 26 542 080 字节，取整后 26 542 080 字节（405 × 64 KB）。

### 数量与分配时机

- 缺省 4 块：DMA 正在写一块，DMA 的下一块一块，完成待取一块，正在复制一块。
- 分配：引脚进入 `KSSTATE_ACQUIRE` 时，按当前信号描述的帧布局（`hrx_calc_frame.h` 的 `HrxFrameLayoutCompute`）分配。启动设备时 `IoGetDmaAdapter`（`DEVICE_DESCRIPTION_VERSION3`，总线主、不散布聚集、地址宽 32 位，`MaximumLength` 取最大一块 26 542 080）取得适配器作为生命周期锚点。当 `HRX0` 的 `_CCA` 为 0 时，`AllocateCommonBufferEx` 在 ARM64 上会强制返回不可缓存的 Device Memory [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nc-wdm-pallocate_common_buffer_ex.md:86-90]。因此，每块缓冲使用 `MmAllocateContiguousNodeMemory`（`PAGE_READWRITE`，可缓存、不可执行，`LowestAcceptableAddress` 为 0、`HighestAcceptableAddress` 为 `0xFFFFFFFF`、`PreferredNode` 为 `MM_ANY_NODE_OK`）分配物理连续非分页内存，清零后经 `IoAllocateMdl` 与 `MmBuildMdlForNonPagedPool` 建立 `MDL` [参考: ext-src/ms-learn-dma-cache/nf-wdm-mmallocatecontiguousnodememory.md:66-107][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/using-mdls.md:25-29][SDK: km/wdm.h:29421][SDK: km/wdm.h:29971][SDK: km/wdm.h:33535]。缓存维护规则见"缓存维护"一节。
- 物理地址：接收控制器不经 IOMMU，帧 DMA 的地址寄存器是 32 位 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2958-2961]；`MmGetPhysicalAddress` 返回的物理地址仍核对高 32 位为 0、起点加长度不超过 4 GB，不合格的块释放后按分配失败处理 [SDK: km/ntddk.h:10772]。
- 适配器在启动设备时取得（映射之后）：取得失败仅写原因，设备仍然启动，此后"开始"返回 `STATUS_DEVICE_NOT_READY`。
- 保留：引脚停止后缓冲保留；下次开始时信号的缓冲大小不变则复用，变化则释放后重新分配。设备停止与移除时逐块调 `IoFreeMdl` 与 `MmFreeContiguousMemory` 释放缓冲并 `PutDmaAdapter` 释放适配器 [SDK: km/wdm.h:30007][SDK: km/wdm.h:34638]。重分与最终释放都先关闭新取帧并等待活动 `COPYING` 归还，锁序与完成事件见"并发与加锁"。
- 分配失败：按 3 块、2 块重试；2 块仍失败时，"开始"返回 `STATUS_INSUFFICIENT_RESOURCES`，日志写出每块大小、已分配的块数、信号的宽、高、色彩格式与失败位置（`MmAllocateContiguousNodeMemory` 返回 NULL、`IoAllocateMdl` 返回 NULL 或物理地址越界）。
- 每块缓冲记录物理地址（32 位）、可缓存内核虚拟地址、`MDL` 指针与大小。

## HRX-CAP-FDMA-DMA 帧 DMA 与轮转

### 配置与开始

"开始"（`hdmirx/hrx_dma.c` 的 `HrxDmaStart`，`PASSIVE_LEVEL`）由引脚状态切换与 `FRAME` 诊断调用。只有开关 `HdmiRxEnable` 为 1（信号线程在管）、信号描述已锁定且不是"不支持"、控制状态为 `IDLE` 时才打开 DMA；否则"开始"成功但不打开 DMA，写一行说明，调用方输出无信号帧。开关为 0 时不打开：没有线程维护信号描述，也没有人在信号变化时停 DMA。

条件满足时依次：

1. 按信号描述算帧布局（`hrx_calc_frame.h` 的 `HrxFrameLayoutCompute`）：它与"不支持"的判定共用一套原因码（[接收控制器的设计](../controller/design.md#时序与色彩格式)），位深不是 24 一类的信号在上面的打开条件里已判为"不支持"，受支持的已锁定信号一定算得出布局；仍算不出时按拒绝处理，返回 `STATUS_NOT_SUPPORTED` 并写一次原因（`dma: start: frame layout rejected (reason <码> <字段名>; …)`）；`HrxBufPoolEnsure` 保证缓冲池就绪（大小不变则复用），失败返回它写出的状态码。这两步在取闸之前——分配缓冲耗时长，不占闸。
2. 持单飞闸（见下文"开始与停止持单飞闸"）；取到之后重判挡标志、开关与控制状态——取闸最长 200 ms，期间收尾序列可能已把控制器下电、资源重评估可能改开关，打开条件要在写入时刻成立（持闸期间这三项不再变化：上电与下电都要取闸；挡标志只在收尾序列里置位）；重读快照核对"能否访问"（不通过返回 `STATUS_DEVICE_NOT_READY` 并写一次原因），日志落盘。
3. 清掉上一轮残留的事件位（`DmaEvents`），`KeFlushQueuedDpcs` 等已排队的 DPC 执行完，再持 `RingLock` 复位缓冲状态机（块 0 为当前）：DPC 的错误停止之后可能有已排队未运行的 DPC，带着残留事件在"开始"之后运行，会改刚复位的缓冲环或误触发错误停止；中断同步段（`HrxDmaSyncOpen`）只做寄存器写与置"已武装"。
4. 按 [platform.md](platform.md) 的"存储格式"表写 `DMA_CONFIG1` 的存储格式，以及 `UV_WID` = 1、`Y_WID` = 2、`ABANDON_EN` = 1（`hrx_regs.h` 的 `HrxDmaConfig1Word` 整字写）；`DMA_CONFIG6` 读改写 `uv_swap_en`（bit9，主线叫 `RB_SWAP_EN`）：4:2:2 清 0，其余置 1（`HrxDmaConfig6Update`）；`DMA_CONFIG7` 写行标志行号与锁定帧数 2（`HrxDmaConfig7Word`）。与主线驱动相同 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1179-1195]。
5. `DMA_CONFIG5` 写 `0xFFFFFFFF`，`CED_DYN_CONTROL` 写 1。
6. 在中断同步下（`KeSynchronizeExecution`，`HrxDmaSyncOpen`）：把块 0 的 Y 与 UV 逻辑地址写 `DMA_CONFIG2`、`DMA_CONFIG3`，置"已武装"，`DMA_CONFIG4` 打开七个中断（`0x1E7`），`HDMIRX_DMA_EN` 置 1。地址寄存器在行标志中断里写入、DMA 空闲中断时生效，先写地址再开中断，硬件从块 0 写起。
7. 放闸，写一行 `dma: start WxH store S, N buffers, line flag L`。

单测核对三个整字写值与中断打开位（`test/hrx/test_fdma.c` 的 `dma config words` 组，输入是开发板实测的 1080p 读数）：`DMA_CONFIG1` 为 `0x12000001`、`DMA_CONFIG7` 为 `0x021C0002`、`DMA_CONFIG4` 打开位 `0x1E7`，`DMA_CONFIG6` 的 bit9 RGB 置 1、4:2:2 清 0。

### 开始与停止持单飞闸

"开始""停止"取单飞闸用 try-lock：取不到时每 1 ms 重试，最多 200 ms，仍取不到返回 `STATUS_DEVICE_BUSY` 并写一次原因，调用方下一次再试。理由：接收控制器的寄存器只在持闸时访问（[采集驱动](../README.md#锁)），而信号线程的动作一般在几十毫秒内放闸。

设备停止、意外移除、移除、进入 D3 与关机通知五条收尾路径都在收尾序列之前调"停止"：下电关闭接收控制器的时钟并置复位，DMA 开着时控制器仍在向内存写帧，因此先停 DMA（主线驱动的 `hdmirx_disable` 先经 `hdmirx_plugout` 清 `HDMIRX_DMA_EN` 与 `DMA_CONFIG4`，再撤销 HPD、关时钟 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:658-680][参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2475-2484]）；收尾序列会取闸挡住信号线程，闸被取走之后"停止"就取不到了；"停止"取不到闸（例如一个诊断请求还在运行）时返回 `STATUS_DEVICE_BUSY`，收尾方写一行并继续（断开中断之前发现仍武装时在中断同步下强制关闭，控制器已下电则寄存器不写、缓冲随上下文保留，见"停止"）。

设备级挡标志 `DmaStartFenced` 挡住收尾期间的重新打开：设备停止、意外移除、移除、进入 D3 与关机通知五条收尾路径都在各自的"停止"之前置位它（置位时写一行 `dma: start fenced (<路径>)`），此后"开始"不打开 DMA，直到设备重新启动或回到 D0。"开始"判两次：入口（不取闸、不分配缓冲）与取闸之后的重判；判定次序是挡标志、开关 `HdmiRxEnable`、控制状态（`hrx_calc_pin.h` 的 `HrxDmaStartGate`，挡标志排第一：收尾已开始时开关与控制状态都不再作数）。取闸之后那一处是权威判定："停止"与"开始"都持单飞闸，挡标志在"停止"取闸之前置位，因此"开始"要么在"停止"之前打开、被"停止"关掉，要么在之后看到标志。标志的取值 0 为没挡，1 为已挡且"开始被挡"的原因行未写出，2 为已挡且原因行已写出；只经 `Interlocked*` 读写，不加锁。

被挡时"开始"成功返回但不打开 DMA，写一行 `dma: start: the device is stopping or leaving D0 (start fenced), …`（同一原因只写第一次），调用方输出黑帧。不返回错误的原因：引脚的"开始"重试据 `HrxPinStartNeedsRetry` 由"成功但没有打开"保留（见 [Windows 采集接口的设计](../avstream/design.md)的"同一代号内的恢复"一节）；设备回到 D0 后新的信号线程把信号描述整份清零再发布，代号可能与引脚持有的相同（例如都是 1），引脚看不到代号变化，只有保留的重试能在信号重新锁定之后打开 DMA。返回错误会让引脚停在黑帧，直到下一次代号变化。

启动设备（`HrxStartDevice` 开头）与没有收到关机通知时回到 D0 清除标志并写一行 `dma: start fence cleared (<路径>)`；收到关机通知之后回到 D0 不清——此后不再启动信号线程，"开始"保持不打开。

### 中断与 DPC

- `dma` 中断（GSIV 211）在启动设备时连接（映射之后、接收控制器上电之前；`IoConnectInterruptEx`，写法与 5V 中断相同），连接失败写原因，设备仍然启动，此后"开始"返回 `STATUS_DEVICE_NOT_READY`。停止与移除设备时在解除映射之前断开，断开后 `KeFlushQueuedDpcs`，与 5V 中断同一写法。
- **ISR 的武装标志**：ISR 只在"已武装"时读寄存器。"已武装"在打开 `DMA_CONFIG4` 之前置位、在关闭之后清除，都在中断同步下（`KeSynchronizeExecution` 的同步例程），与 ISR 互斥。未武装时 ISR 直接返回"不是本设备"，不读 `DMA_STATUS1`——中断连接时接收控制器可能未上电，读下电控制器的寄存器整机停止响应。
- ISR（`HrxDmaIsr`，DIRQL）：读 `DMA_STATUS1`；为 0 返回"不是本设备"。否则写 `DMA_CONFIG5` 清除（电平中断随即撤销，不会风暴），DMA 空闲位（bit7）置位时用 `KeQueryInterruptTimePrecise` 记下时刻（完成帧的时间戳），事件位按位或进事件变量（`InterlockedOr`），排 DPC。ISR 不取锁，不访问缓冲状态。
- DPC（`HrxDmaDpcRoutine`，`DISPATCH_LEVEL`）：取出累积的事件与 ISR 记下的时刻，持 `RingLock` 调 `HrxRingOnEvents`，然后按输出动作：
  - 要写地址（行标志取到下一块）且已武装时，把下一块的 Y 与 UV 地址写 `DMA_CONFIG2/3`（UV 地址 = 块的逻辑地址 + 布局的 UV 偏移；持锁期间只做这两个寄存器写）。
  - 有完成帧时置帧就绪事件（`DmaFrameReady`）；采集引脚在运行时调用 `HrxPinRequestProcess` 置位 `PinKickEvent`（`IO_VIDEO_INCREMENT`），唤醒专用高优先级线程同步推进引脚处理（线程未建立时回退异步 `KsPinAttemptProcessing`）。
  - 要求停止（总线错误 bit0、末帧总线写未完成 bit5）且已武装时：读出错误现场——`DMA_STATUS6` 是总线错误前最后一笔 AXI 写的地址、`DMA_STATUS7` 是该笔的属性 [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:12012-12052]（PDF 第 3077 页）——在中断同步下关 DMA（同"中止"的寄存器写），写一行 E 级（事件位、最后一笔写的地址与属性、当前块的逻辑地址）。DPC 不重新打开 DMA：运行中的引脚在信号仍为同一代号时由处理函数重试"开始"（[Windows 采集接口的设计](../avstream/design.md)的"同一代号内的恢复"一节）。未武装时跳过：上一个 DPC 可能已关过 DMA，而 ISR 在它关 DMA 之前又排入了一个带停止位的 DPC。
  - 锁定丢失（bit6）时置诊断请求事件（`SigRequestEvent`，自动复位），信号线程醒来重新判定，不改信号状态机。
  - "停止中"时置停止完成事件（`DmaStopDone`），"停止"醒来关 DMA。

### 缓冲状态机

| 状态 | 含义 |
|---|---|
| 空闲 | 可以交给 DMA |
| 当前 | 地址在 `DMA_CONFIG2/3` 中，DMA 正在写 |
| 下一块 | 地址已写进 `DMA_CONFIG2/3`，下一帧开始时生效 |
| 完成 | DMA 已写满一帧，带时刻与序号，等待引脚取走 |
| 复制中 | 引脚正在转换它 |

| 事件 | 处理 |
|---|---|
| 行标志 | 计数加 1。前 6 次不处理（硬件开始后的前几帧为全零）。之后若没有"下一块"：取一块"空闲"；没有空闲时取最旧的一块"完成"并计一次丢帧。把它的地址写进 `DMA_CONFIG2/3`，状态改为"下一块"。隔行时仅在偶数次处理 |
| DMA 空闲 | 前 6 次不处理。之后若有"下一块"：把"当前"改为"完成"，记下 ISR 记录的时刻与序号；"下一块"改为"当前"。没有"下一块"时，硬件继续写当前块，计一次覆盖。隔行时仅在偶数次处理 |
| 锁定丢失 | 计数；唤醒信号线程，由它确认信号变化 |
| FIFO 上溢、下溢 | 计数；把下一个完成的帧标为"可能不完整"，引脚处理函数丢弃它并计丢帧 |
| 末帧总线写未完成、总线错误 | 总线错误计数；两位都要求停止 DMA：DPC 关 DMA 并写一行日志（状态位、当前块的物理地址） |

状态机写成纯函数（`hdmirx/hrx_calc_frame.h`；DPC 持 `RingLock` 调用 `HrxRingOnEvents`，按输出写 `DMA_CONFIG2/3`，"取帧""归还"同样持锁，ISR 不调用）。`HRX_RING` 记块数、每块的状态与序号、时刻、"可能不完整"标记、行标志与 DMA 空闲的事件计数、丢帧／覆盖／FIFO 上溢／下溢／总线错误／锁定丢失／完成帧数七个计数与"停止中""已中止"两个标志。`HRX_COPY_GATE` 另记释放期间是否关闭新取帧与已取未还的活动数。五个核心函数：

| 函数 | 作用 |
|---|---|
| `HrxRingReset` | 复位：全部空闲，块 0 为"当前"，计数清零；返回要写进 `DMA_CONFIG2/3` 的块号 0 |
| `HrxRingOnEvents` | 输入 ISR 累积的 `DMA_STATUS1` 位、ISR 记下的时刻与隔行与否；输出要写地址的块号、新完成的块号、是否要停止 DMA（总线错误 bit0、末帧总线写未完成 bit5）与是否要唤醒信号线程（锁定丢失 bit6） |
| `HrxRingTake` | 取序号最大的完成块改为"复制中"，其余完成块回空闲并各计一次丢帧；没有完成块返回 -1 |
| `HrxRingReturn` | "复制中"回空闲；"已中止"时同样回空闲 |
| `HrxRingAbort` | 除"复制中"外全部回空闲，置"已中止"；之后调用方不再输入事件，下一次"开始"先复位 |

一次 `HrxRingOnEvents` 调用内的处理次序：

1. 错误与提示类事件位（只计数与置输出标志，不改各块的状态）：总线错误（bit0）计数并要求停止；末帧总线写未完成（bit5）要求停止；FIFO 上溢（bit2）、下溢（bit1）各计一次，并把"下一个完成的块"标为"可能不完整"——上溢发生在一帧的写入过程中，状态位要等 `DMA_CONFIG5` 清除才消失，与这一帧的 DMA 空闲同批到达时，正在完成的这一块就是"下一个完成的块"，这两位因此先于 DMA 空闲处理；锁定丢失（bit6）计数并要求唤醒信号线程。
2. DMA 空闲（bit7）。
3. 行标志（bit8）。

第 2、3 步与主线驱动的中断处理次序相同（先 DMA 空闲再行标志）[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2132-2135]。DMA 空闲与行标志各自计数，过了前 6 次才处理；隔行时各自只在偶数次处理。序号在完成时加 1 后记入，从 1 起（主线从 0 起、在每次处理 DMA 空闲时加 1，含没有完成块的那次，与本项目不同 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2018、:2038]）。

- "取帧"：取序号最大的一块"完成"，改为"复制中"；其余"完成"的块改为"空闲"并计丢帧。这样延迟最小。生产路径经 `HrxDmaRingTake` 调用纯函数 `HrxRingTakeTracked`，只有实际取到块才增加 `CopyGate.Active`；关闭状态返回 -1 并清空 `HRX_RING_TAKEN`。
- "归还"：把"复制中"改为"空闲"。生产路径经 `HrxDmaRingReturn` 调用 `HrxRingReturnTracked`，最后一次有效归还返回完成条件，由驱动置 `DmaCopyDone`；无效重复归还不递减活动数。
- 进入 `RUN` 之前丢弃预热：引脚在 `ACQUIRE` 时打开 DMA，`ACQUIRE` 到 `RUN` 之间没有人取帧，缓冲环会回收旧完成块。引脚进入 `RUN` 时持 `RingLock` 调用 `HrxRingDiscardDone`：全部"完成"块回空闲、不计丢帧，"当前""下一块""复制中"与前 6 次过滤计数不变，进入 `RUN` 后的第一帧是新到达的画面；本次 `ACQUIRE` 之后第一次进入 `RUN` 时（按引脚在 `ACQUIRE` 时清、首次进 `RUN` 时置的标志判定，`RUN` → `PAUSE` → `RUN` 不算）同时把完成帧数、丢帧、环内部丢帧与覆盖四个计数清零，`FRAME` 诊断读到的这几项从开流算起。
- 计数（丢帧、覆盖、FIFO 上溢与下溢、总线错误、锁定丢失、完成帧数）与行标志、DMA 空闲的事件次数经 `FRAME` 诊断读出（`avstream/reference.md` 的"FRAME 的出参"；模式 0 与导出后的出参都带），丢帧数同时交给 Windows 采集接口报告。

### 停止

"停止"（`HrxDmaStop`，`PASSIVE_LEVEL`，持单飞闸）由引脚状态切换与 `FRAME` 诊断（导出一帧之后）调用：

1. 没有打开过 DMA（`DmaOpen` 为 0）时直接成功——设备停止、意外移除、移除、进入 D3 与关机通知都调它，采集未开始时是常态。五条收尾路径都在调它之前置设备级挡标志，因此这次"停止"之后到下电之间不会有新的"开始"打开 DMA（"开始与停止持单飞闸"）。
2. 取闸之后重读快照核对"能否访问"：意外移除或诊断可能已把控制器下电而 `DmaOpen` 残留 1——不通过时不写寄存器（写下电控制器的寄存器整机停止响应），只清软件状态（"已武装"、"停止中"、`DmaOpen`）并写一行，返回成功。通过后置"停止中"（`Ring.Stopping`），等停止完成事件最多 500 ms（与主线驱动的停止相同 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1568-1590]）：下一次中断的 DPC 推进完缓冲状态机（最后一帧在这一次里完成）后置该事件。超时写一行 W 级并照样关闭。
3. 在中断同步下（`HrxDmaSyncClose`）`DMA_CONFIG4` 写 0、`DMA_CONFIG5` 写 `0xFFFFFFFF`、清 `HDMIRX_DMA_EN`，然后清"已武装"（关闭之后清除）；`KeFlushQueuedDpcs` 等排队的 DPC 执行完；放闸。

"停止"与"中止"之后：`DMA_CONFIG4` 为 0、`HDMIRX_DMA_EN` 为 0、"已武装"已清、排队的 DPC 已执行完。`KeFlushQueuedDpcs` 不等待 `PASSIVE_LEVEL` 的引脚 `Process`，仅凭冲洗排队 DPC 不能判定可缓存连续帧缓冲可释放；`HrxBufPoolFree` 另关闭新取帧并等待活动 `COPYING` 归还后，才逐块调用 `IoFreeMdl` 与 `MmFreeContiguousMemory` 释放可缓存连续帧缓冲。缓冲环的状态保留到下一次"开始"（开始先复位）；"复制中"的块由统一归还入口归还。

收尾取不到闸、DMA 还开着时（`HrxDmaStop` 返回 `STATUS_DEVICE_BUSY`）：断开中断之前，控制器仍上电（控制状态 `IDLE`）就在中断同步下强制关一次（`HrxDmaForceClose`，同"停止"的寄存器写，不持单飞闸），之后缓冲可以释放；控制器已下电或状态未知（`OFF`/`FAILED`）就不写寄存器——硬件随断电停止写缓冲。两种情况下缓冲与适配器都随设备上下文保留（`DmaOpen` 仍为 1，`HrxDmaAdapterRelease` 跳过并写一行），到 `HrxDeviceRelease` 补释放。

### 信号线程的中止

信号线程在信号变化与拔出时先执行动作 `HRX_SIG_ACT_STOP_DMA` 再复位 `axi`（[接收控制器](../controller/design.md)的"状态转换"表）。动作处理函数已持单飞闸，它调用 `HrxDmaAbort`：不等中断——中断同步下关 `DMA_CONFIG4`、清 `DMA_CONFIG5`、清 `HDMIRX_DMA_EN`，然后清"已武装"（关闭之后清除），`KeFlushQueuedDpcs`，缓冲环除"复制中"外全部回空闲并置"已中止"（`HrxRingAbort`；"复制中"的块在归还时回空闲）。与主线信号变化时先清 `HDMIRX_DMA_EN`、关中断再复位相同（[寄存器](../../../external/rk3588-hdmirx/registers.md#信号变化与拔出)）。没有打开过 DMA 时直接返回；"已中止"之后不再输入事件，下一次"开始"先复位缓冲环。

## HRX-CAP-FDMA-CACHE 缓存维护

接收控制器的 DMA 不经缓存一致的互连（`HRX0` 的 `_CCA` 为 0，见 [platform.md](platform.md)）。微软文档写明 ARM64 上 `AllocateCommonBuffer` 与 `AllocateCommonBufferEx` 是否可缓存由系统按设备 ACPI 的 `_CCA` 决定，`CacheEnabled` 被忽略；当 `_CCA` 为 0 时，系统会强制分配不可缓存的 Device Memory [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nc-wdm-pallocate_common_buffer_ex.md:86-90][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/using-common-buffer-bus-master-dma.md:33-37]。开发板实测：从不可缓存 Device Memory 按 64 位读取整块 1920×1080 BGR24 帧（6,225,920 字节）再转换单帧耗时达 25～32 ms，超过 60 Hz 帧间隔 16.67 ms。因此，帧缓冲使用 `MmAllocateContiguousNodeMemory`（`PAGE_READWRITE`）分配可缓存物理连续内存，由驱动显式执行非一致性 DMA 缓存维护，CPU 直接读取帧缓冲完成转换。

- 缓存维护接口采用 `KeFlushIoBuffers(Mdl, TRUE, TRUE)`（`ReadOperation = TRUE`、`DmaOperation = TRUE`）：WDK 头文件在 ARM64 分支将其声明为内核导出函数，DDI 文档规定其在 `<= DISPATCH_LEVEL` 下对 `MDL` 描述的内存区域刷写并失效全部处理器的缓存 [参考: ext-src/ms-learn-dma-cache/nf-wdm-keflushiobuffers.md:26-77][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/flushing-cached-data-during-dma-operations.md:23-35][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/version-3-of-the-dma-operations-interface.md:46][SDK: km/wdm.h:22066]。第 3 版 `MapTransferEx` / `FlushAdapterBuffersEx` 要求每次映射与刷写严格成对串行，不适合 4 块缓冲环同时挂接当前块、下一块与待取完成块的轮转模型 [参考: ext-src/ms-learn-dma-cache/nc-wdm-pmap_transfer_ex.md:208]。
- 非一致性 DMA 写入内存时有两种污染，缓存维护分别闭合（状态跟踪纯函数在 `hdmirx/hrx_calc_frame.h` 的 `HRX_DMA_CACHE_TRACKER`）：
  - 脏行回写：DMA 写入之前 CPU 缓存里若有该区域的脏行，脏行之后被逐出时会把旧数据写回内存，覆盖 DMA 刚写入的内容 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/flushing-cached-data-during-dma-operations.md:35]。只有 CPU 写过的行才是脏行；干净行被逐出时不写回内存。
  - 投机预取：普通可缓存映射允许处理器在 DMA 写入期间预取该区域，缓存里留下旧数据的干净行；DMA 完成之后、CPU 读取之前须失效整块，第 3 版接口的 `FlushAdapterBuffersEx` 在设备写内存之后做的也是这一步 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/version-3-of-the-dma-operations-interface.md:44]。
- 两处整块维护：
  1. **分配清零之后、第一次交给硬件 DMA 之前**（`HrxBufPoolEnsure` 分配成功时调用 `HrxDmaCachePreparePool`）：对每块执行 `KeFlushIoBuffers(Mdl, TRUE, TRUE)`，把 `RtlZeroMemory` 留下的脏行写回并失效，块标记为已清脏。`HrxDmaStart` 复位缓冲环前再调一次 `HrxDmaCachePreparePool`，已清脏的块跳过，不重复整池维护。
  2. **每次 DMA 帧完成之后、CPU 读取之前**（`HrxPinProcess` 格式转换前与 `HrxDiagFrameWriteFile` 帧导出写文件前）：调用 `HrxDmaCacheSyncForCpu` 对整块执行 `KeFlushIoBuffers(Mdl, TRUE, TRUE)`，失效投机预取的旧行，CPU 读到硬件写入内存的新像素。
- 归还缓冲环之前不再做第二次整块维护。依据：CPU 除分配时一次清零外不向帧缓冲写入（转换与帧导出只读，无信号黑帧写进应用的帧缓冲），第 1 处维护之后缓存里不会再出现该区域的脏行；读取产生的只是干净行，干净行不会写回覆盖 DMA 的数据，下一次完成后的失效（第 2 处）又会清掉它们。因此每一次交给 DMA 时，从该块最近一次整块维护到 DMA 开始写之间都没有 CPU 写入，满足"交给 DMA 时该块在 CPU 缓存中没有脏行"的要求；被丢弃、未被读取就归还的块同样如此。`KeFlushIoBuffers` 在 `ReadOperation = TRUE` 时无论按写回加失效还是仅失效执行，对没有脏行的区域结果相同。
- 不变式：**CPU 绝不写帧缓冲**（分配时的一次清零除外，它由第 1 处维护闭合）。分带并行转换的工作线程同样遵守：工作线程只读帧缓冲，只写应用帧缓冲里自己条带的输出行。上一条"归还前不再维护"只在这条不变式成立时正确。新增任何 CPU 写帧缓冲的路径（例如在帧缓冲里就地画标记、就地转换或把帧缓冲当作工作区）时，必须恢复归还前的整块维护：归还缓冲环、再次交给 DMA 之前对整块执行 `KeFlushIoBuffers(Mdl, TRUE, TRUE)`，把这次写入留下的脏行写回并失效；否则脏行被逐出时会覆盖 DMA 写入的下一帧。
- 两处维护均在 `PASSIVE_LEVEL`、`RingLock` 锁外执行；第 2 处在块处于 `COPYING` 活动占用期间执行，不增加 ISR、DPC 或自旋锁持有时间。
- 代价：按 64 字节缓存行计算，1920×1080 BGR24 一块缓冲 6,225,920 字节单次整块维护覆盖 97,280 条缓存行；每交出一帧维护一次（97,280 条），分配时每块另维护一次。单帧缓存维护耗时（平均、最大与五档直方图）由设备上下文统计，经 `FRAME` 诊断与停止采集汇总日志一并输出。

## HRX-CAP-FDMA-CONV 格式转换

### 组合

| 存储格式（输入） | 到 NV12 | 到 YUY2 | 到 RGB32 |
|---|---|---|---|
| NV12（4:2:0） | Y 与 UV 按行复制 | 色度按行复用两次，与 Y 交织 | YCbCr 到 RGB |
| NV16（4:2:2） | Y 按行复制；UV 取相邻两行的平均 | Y 与 UV 交织 | YCbCr 到 RGB |
| NV24（4:4:4） | Y 按行复制；UV 取 2×2 的平均 | UV 取水平相邻两点的平均，与 Y 交织 | YCbCr 到 RGB |
| BGR24（RGB） | RGB 到 YCbCr，UV 取 2×2 的平均 | RGB 到 YCbCr，UV 取水平两点的平均 | 每像素补第 4 字节 `0xFF` |

12 种组合与缩放由一条规则完成（一遍同时做色彩、色度子采样与缩放）：

- 输出像素 (x, y) 取源像素 (MapX[x], MapY[y])（最近邻，映射表见"缩放"一节）。
- 输出的一个色度样本取它覆盖的输出像素各自映射到的源像素的色度的平均：NV12 输出每个样本覆盖 2×2 个输出像素，YUY2 输出覆盖水平 2 个。平均的取整：2 个取 (a + b + 1) >> 1，4 个取 (a + b + c + d + 2) >> 2。
- 源像素的色度：4:4:4 与 RGB 是它自己的，4:2:2 取 (x/2, y)，4:2:0 取 (x/2, y/2)。

不缩放时这条规则就是上表的各项：NV12 到 NV12 原样复制（一个样本覆盖的四个输出像素映射到同一个源色度样本，平均不改值），NV16 到 NV12 取上下两行的平均（每个样本覆盖的两行各映射到一个源色度样本），NV24 到 NV12 取 2×2 的平均，NV12 到 YUY2 色度按行复用两次，NV16 到 YUY2 的 Y 与 UV 交织，NV24 到 YUY2 取水平相邻两点的平均。BGR24 输入的三个组合同样由这条规则完成：RGB 源逐像素按"色彩"一节的公式计算 Y、Cb、Cr，色度是它自己的；到 NV12 与 YUY2 的色度平均与 NV24 相同，到 RGB32 不经过 YCbCr（B、G、R 原样，有限范围输入先展开）。

- 内存布局：按主线驱动的 `DMA_CONFIG6` 设置，BGR24 为 B、G、R 字节顺序，NV 格式的 UV 平面为 Cb、Cr 交替，见 [platform.md](platform.md)。开发板帧导出核对之前为推断。
- 输出布局：NV12 为 Y 平面加 Cb、Cr 交替的 UV 平面（UV 平面起点 = 输出起点 + 行距 × 高，UV 行距等于 Y 行距）；YUY2 为 Y0、Cb、Y1、Cr；RGB32 为 B、G、R、`0xFF`，自下而上时输出第 0 行写在缓冲的最后一行（`biHeight` 为正）。
- 输出行跨度：应用在 `KS_FRAME_INFO` 中给出时按它写，否则按紧密排列（NV12 与 YUY2 的 Y 行为宽、2 × 宽，RGB32 为 4 × 宽）。
- 隔行信号：硬件已把两场交织存放，按逐行帧转换；帧率为场率的一半。

### 接口

转换定义在 `hdmirx/hrx_conv.h`，标量实现位于 `hrx_conv.c`（普通 C，不用浮点、不调用内核函数），BGR24 源的向量化实现位于 `hrx_conv_neon.c`（ARM64 驱动使用 `<arm64_neon.h>`，主机 x64 单测通过 `hrx_neon_host.h` 同语义逐通道内联兼容头原样编译同一份源码逐字节比对）。

| 名称 | 作用 |
|---|---|
| `HRX_CONV_PLAN` | 一次转换的全部参数：源布局（`HRX_FRAME_LAYOUT`）与源宽高、色彩信息（色度标准与量化范围）、输出格式、输出宽高与行距、RGB32 是否自下而上、列与行映射表的指针与长度 |
| `HrxConvPlanInit` | 生成计划并填映射表（`MapX[x]` = floor(x × 源宽 ÷ 输出宽)，`MapY` 同理）。映射表由调用方提供内存（需要 4 × (输出宽 + 输出高) 字节：驱动在引脚 ACQUIRE 时从非分页池分配，单测用栈或静态数组）；输出宽高必须为偶数，输出行距不小于该格式的最小行距（NV12 为宽、YUY2 为 2 × 宽、RGB32 为 4 × 宽），不满足时返回 `HRX_CONV_*` 原因码，调用方按它写拒绝日志。信号描述与帧布局必须来自同一次 `HrxFrameLayoutCompute`（宽、高、色彩格式一致） |
| `HrxConvRows` | 按计划转换输出行范围 `[StartY, EndY)`：`SrcY` 是源 Y 平面（RGB 源时是 BGR24 平面），`SrcUv` 是源 UV 平面起点（块起点 + 布局的 UV 偏移）。在 ARM64 上，BGR24 源自动分派到 `HrxConvRowsNeon`，其余源格式走 `HrxConvRowsScalar`。NV12 输出每两行共用一行 UV 色度，分段切片的 `StartY` 与非帧尾 `EndY` 须为偶数；仅写各行可见的字节，不修改行距填充 |
| `HrxConvRowsScalar`、`HrxConvRowsNeon` | 标量 C 与 ARM64 NEON 的行范围入口，两者共享 `hrx_conv.h` 中的定点系数表与偏置，对同一输入的输出逐字节一致 |
| `HrxConvFrame` | 整帧转换入口：直接调用全行范围 `[0, OutHeight)` 的 `HrxConvRows`，无重复转换代码 |
| `HrxConvBandRange` | 分带并行转换的条带切分（纯函数，驱动与主机单测共用）：输出高 `H` 分成 `n` 条，第 `i` 条的起点 = floor(H × i ÷ n) 向下取偶数；终点：最后一条为 `H`，其余为 floor(H × (i + 1) ÷ n) 向下取偶数。各条带首尾相接、覆盖 `[0, H)`，非末条的起止都是偶数，NV12 各条带写的 UV 行互不重叠。起点等于终点的条带为空，不派发。`n` 为 0 或 `i >= n` 时返回 `HRX_CONV_BAND_INVALID`，出参置 0。例：1080 行 2 条为 `[0,540)`、`[540,1080)`；4 条为 `[0,270)`、`[270,540)`、`[540,810)`、`[810,1080)` |
| `HrxConvFillBlack` | 写无信号帧（内容见"无信号帧"一节），输出格式的黑帧三个入口共用 |

### 色彩

两组换算按信号描述的色度标准与量化范围选公式与系数：YCbCr 到 RGB32 输出全范围 RGB；RGB 到 YCbCr（BGR24 输入的三个输出）输出有限范围（Y 16～235，Cb、Cr 16～240）。

- 有限范围 RGB 输入先展开到全范围：分量小于 16 取 0，否则 min(255, ((v − 16) × 298 + 128) >> 8)。
- 全范围 RGB 到有限范围 YCbCr：Y = 16 + ((yR·R + yG·G + yB·B + 128) >> 8)；Cb = (cbR·R + cbG·G + cbB·B + 32896) >> 8；Cr = (crR·R + crG·G + crB·B + 32896) >> 8；各截断到 0～255。
- 有限范围 YCbCr 到全范围 RGB：t = 298 × (Y − 16)；R = t + rV × (Cr − 128) + 128；G = t + gU × (Cb − 128) + gV × (Cr − 128) + 128；B = t + bU × (Cb − 128) + 128；结果为负取 0，否则 min(255, 值 >> 8)。
- 全范围 YCbCr 到 RGB：t = 256 × Y，系数用下表"全范围"一列，其余同上。

| 标准 | yR、yG、yB | cbR、cbG、cbB | crR、crG、crB | 有限范围到 RGB：rV、gU、gV、bU | 全范围到 RGB：rV、gU、gV、bU |
|---|---|---|---|---|---|
| BT.601 | 66、129、25 | −38、−74、112 | 112、−94、−18 | 409、−100、−208、516 | 359、−88、−183、454 |
| BT.709 | 47、157、16 | −26、−86、112 | 112、−102、−10 | 459、−55、−136、541 | 403、−48、−120、475 |

- 系数是实数系数乘 256 后四舍五入的整数（定点 8 位小数）；色度两行的 G 系数取"0 减另两个系数"，使灰色的 Cb、Cr 恰为 128——按实数独立取整会有 1 的偏差（BT.709 的 Cb 行 G 系数实数约 −0.339，乘 256 四舍五入为 −87）。Kr、Kb 的取值出处见 [platform.md](platform.md) 的"色彩标准"表。
- 标准与量化范围都取信号描述：色度标准不是 BT.709 的按 BT.601；RGB 输入与 YCbCr 输入的量化范围都取 `QuantRange`（AVI 信息帧的 YQ 缺省即有限范围），只有 FULL 按全范围处理，LIMITED 与 DEFAULT 按有限范围。
- YCbCr 到 YCbCr：不改变量化范围与色度标准。
- 单测输入：纯黑、纯白、75% 彩条的八种颜色，在两种标准与两种范围下各核对一次；并用开发板导出的真实帧的一行核对。

### 缩放

- 应用协商的宽高与信号不同时，按最近邻缩放到协商的宽高，不保持宽高比。映射表在计划生成时按"接口"一节的公式填好；信号描述的代号变化后按新信号重建计划的源一侧（协商的输出一侧不变）。
- 缩放与格式转换在同一遍中完成（"组合"一节的规则）。

### 无信号帧

- 内容：整帧黑色。NV12 与 YUY2 为 Y = 16、Cb = Cr = 128；RGB32 为 0、0、0、`0xFF`。不画文字、图案与动画。由 `HrxConvFillBlack` 写出（"接口"一节）。
- 画面不得闪烁：在"无信号帧"与输入画面之间切换时，信号须自状态机进入锁定态起连续锁定 1 秒以上才从黑色切到输入画面；失锁后立即切到黑色。当开流时信号已连续锁定满 1 秒时，流尚未输出过黑帧，首帧直接交付输入画面；任意 1 秒内画面的大面积变化不超过 2 次。

### 性能

- 开发板实测（1920×1080 60 Hz 全范围 BT.709 BGR24）：标量转换的墙钟耗时平均为 NV12 13,124 µs、YUY2 13,592 µs、RGB32 8,185 µs，单帧缓存失效平均为 99～133 µs、最大 276～345 µs，但转换墙钟最大值出现 48,098 µs（NV12）、46,866 µs（YUY2）、17,946 µs（RGB32），浏览器采集页帧率掉至 50～52 fps。尖峰来自三项叠加原因：
  1. 标量逐字节算力开销：1920×1080 单帧逐像素三次字节加载与定点乘加在大核 Cortex-A76 上已占 8.2～13.6 ms，被异构调度迁移到顺序执行小核 Cortex-A55 时耗时放大约 3～3.5 倍。
  2. 普通优先级系统工作线程被抢占：在 `DISPATCH_LEVEL` 调用 `KsPinAttemptProcessing(Pin, TRUE)` 会排入普通优先级（12/13）系统工作项执行 `HrxPinProcess`，运行期间被 DPC 以及优先级 14～24 的 Media Foundation、Frame Server、DWM 和图形用户态驱动线程抢占，墙钟时间跨越两到三帧。
  3. 分配器 2 帧缓冲乒乓饥饿：引脚分配器仅声明 2 帧时，Frame Server 下游合成占住 1 帧后只剩 1 帧可用，单次转换抖动超过 16.67 ms 即触发丢帧。
- 分段耗时与五档直方图：对每帧实际交出的输入画面（`HRX_PIN_ACT_FRAME`），处理函数分别计量纯格式转换耗时 `conv`、读前整块缓存失效耗时 `cache`、从本帧处理起点（首帧取 `HrxPinProcess` 入口时刻，同一循环后续帧取上一帧 `KsStreamPointerAdvance` 返回时刻，不重复计入上一帧转换时间）到缓存失效开始的等待耗时 `wait`，以及从硬件完成中断时刻到缓存失效开始的调度延迟 `sched`。前三段按 `[0, 8000)`、`[8000, 12000)`、`[12000, 16000)`、`[16000, 24000)`、`>= 24000` µs 五档直方图（`hrx_calc_pin.h` 的 `HRX_STAGE_TIMING`）在 `RingLock` 内累计；`ACQUIRE` 开流时清零，`STOP` 时输出到 `pin: stop summary` 并保留在设备上下文中供 `hrxdiag frame stats`（`HRX_DIAG_FRAME` 第 3 版，616 字节；尾部 `@520..612` 是画面判读的毒值残留、覆盖率、行差与行偏移、量化越界比例、16×9 网格哈希、两块比较、第二块序号与 ISR 时刻与转换字节数）读取。
- ARM64 NEON 向量化（`hdmirx/hrx_conv_neon.c`）：ARM64 内核可直接使用 NEON，无需保存浮点状态，见 [Windows 视频采集与录音设备的接口](../../../external/windows-capture/README.md#ARM64%20内核中使用%20NEON)。BGR24 到 NV12、YUY2、RGB32 三条输出路径使用 `vld3q_u8` 一次加载 16 个像素并解交织 B、G、R：
  - 全范围与有限范围展开后共用同一套 `uint16x8_t` 无符号乘加核（`vmlal_u8` / `vmlsl_u8` 加 `vshrn_n_u16(..., 8)`，中间值严格落在 `[4224, 61456]`，无 16 位溢出）；有限范围输入先经 `vqsubq_u8` 与 32 位 `vmlal_u16(..., 298)`、`vshrn_n_u32(..., 8)`、`vqmovn_u16` 展开。
  - NV12 每轮处理上下两行各 16 像素，经 `vpaddlq_u8`、`vpadalq_u8` 与 `vrshrn_n_u16(..., 2)` 完成 `(a + b + c + d + 2) >> 2` 的 2×2 色度平均并以 `vst2_u8` 交织写出；YUY2 经 `vpaddlq_u8`、`vrshrn_n_u16(..., 1)` 与 `vuzp_u8`、`vst4_u8` 一次写出 8 组宏像素；RGB32 经 `vst4q_u8` 一次写出 16 个像素。
  - 源帧缓冲指针全程为 `const uint8_t *` 只读（水平缩放时仅向线程栈上的 48 字节局部缓冲收集），严格保持"CPU 绝不写帧缓冲"不变式；尾部不足 16 像素处回落标量收尾，对任意输入、色彩标准、量化范围、奇偶宽高与行距与标量 C 逐字节完全一致。
- 专用高优先级唤醒与 4 帧分配器：DPC 唤醒优先级 16（`LOW_REALTIME_PRIORITY`）的专用系统线程同步执行 `KsPinAttemptProcessing(Pin, FALSE)`，且引脚分配器声明 4 帧（见 [Windows 采集接口的设计](../avstream/design.md)）。
- 启用 NEON 与专用线程之后，开发板实测（1920×1080 60 Hz 全范围 BT.709 BGR24，`ffmpeg -f dshow` 各 10 秒）的转换耗时：NV12 平均 6,730 µs、最大 18,503 µs，五档 416/42/52/93/0；YUY2 平均 9,641 µs、最大 11,626 µs，五档 125/479/0/0/0；RGB32 平均 3,194 µs、最大 3,631 µs，五档 603/0/0/0/0。NV12 的分布分成两团（多数低于 8 ms，约 15% 在 16～24 ms），缓存失效（最大 351 µs）与处理内等待（最大 17 µs）都很小。
- 转换耗时的尾部来自单线程转换的关键路径太长，而 `conv` 计的是墙钟（包含被抢占与被调度到小核的时间），不是 NV12 算法本身慢：
  - NV12 一段的 `sched`（完成中断到转换开始）最大 2,272 µs，YUY2、RGB32 两段最大不到 200 µs、分布都是单峰；慢的那一团与当时的系统负载同时出现，NV12 的快团比 YUY2 还快。
  - NV12 480 秒一段（拔线一次、改 720p 一次）`sched` 最大 16,653 µs，`conv` 最大 24,937 µs，五档 19980/3566/1579/2517/42。
  - 单线程 NEON 在 Cortex-A76 上一帧要 3～7 ms；被换到 Cortex-A55（顺序执行，约慢 3～3.5 倍）或被更高优先级的媒体线程抢占一次，就越过 16.67 ms。把处理线程固定在能效等级最高的一组核上（[Windows 采集接口的设计](../avstream/design.md#处理线程与处理器)的"处理线程与处理器"）只去掉"换到小核"一项，不缩短关键路径，也不防抢占。
  - 不是原因的项：缓存失效（平均 97～246 µs，最大 522 µs）、处理内等待（最大 119 µs）、拷贝次数（每帧只有一遍转换写出）、时间戳与帧率协商（`ts_guard` 0，10 秒 601 帧与 60.00 Hz 相符）。
- 分带并行转换：一帧按输出行切成 n 条带（`HrxConvBandRange`），处理线程自己做第 0 条带，第 1～n−1 条带交给设备级常驻的工作线程（与处理线程相同的优先级 16 与亲和性），全部条带做完后才归还缓冲环、交出帧。关键路径缩到约 1/n，同样的一次抢占或一次落到小核仍在 16.67 ms 之内。`HrxConvRows` 按输出行范围工作、只写各行可见字节、源帧缓冲只读，条带起点取偶数后各条带的输出互不重叠，输出与整帧单线程转换逐字节相同（主机单测 `conv bands` 组）。`conv` 的计时口径不变：从派发前到全部条带做完的墙钟，表示这一帧转换的关键路径。黑帧（`HrxConvFillBlack`）不分带。
- 条带数缺省 2，开关 `Parameters\ConvBands`（1～4）可改，实际条带数为 min(开关值, 能效等级最高一组核的个数)，至少 1（`hrx_calc_pin.h` 的 `HrxConvBandCount`；本板 4 个 Cortex-A76）。缺省取 2 的理由：关键路径减半，NV12 在大核上约 3.4 ms、落到小核约 10 ms，仍在 16.67 ms 之内 [推断]；瞬时内存带宽只增加一倍。接收控制器的 FIFO 上溢随输出写入量增加（开发板实测 10 秒：YUY2 上溢 47 次、RGB32 一帧写 8.3 MB 上溢 25 次，各丢 1 帧），并行转换会抬高瞬时带宽，因此条带数做成开关，上板按 1、2、4 三档对照耗时与上溢次数。开关不是功能开关；改后重启设备生效。
- 工作线程建不起来时少建，实际条带数随之减少；一个都建不起来时单线程转换，仍然正常工作。线程建起来了但取不到线程对象引用时，整个池停掉：先置退出事件，再按线程句柄有界等它退出（`ZwWaitForSingleObject`，时限同专用处理线程），确认后才关句柄；限时内等不到时保留句柄，该工作线程的槽位标为不可复用（它还可能在等本槽位的事件），此后建立线程池只用该槽位之前的槽位，条带数相应减少，并写一行原因（只写第一次）；之后的停止继续按句柄确认，确认退出后槽位恢复可用，确认之前停止返回"仍在运行"，设备上下文随之保留。工作线程的建立、停止与日志见 [Windows 采集接口的设计](../avstream/design.md#处理线程与处理器)的"处理线程与处理器"。
- 无参考实现：Microsoft AVStream 样例与 Linux 主线 hdmirx 都不在驱动里做色彩转换（主线按 `DMA_STATUS11` 读到的输入色彩格式选定输出 BGR24、NV16、NV24、NV12 之一 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1032-1064]，设置格式时也只接受这四种 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1297-1309]；转换由用户态或 RGA 完成 [推断]）。分带并行的依据是上述开发板读数与 `HrxConvRows` 的行范围语义。
- 一帧的转换跟不上帧率时，"取帧"总是取最新的一帧，中间的帧计入丢帧。接收控制器窗口的基础寄存器读写函数（`HrxHwCtrlRead`、`HrxHwCtrlWrite`、`HrxHwCtrlUpdateBits`）收敛为 `hrx.h` 的内联定义，由 `hrx_hw.c` 与 `hrx_dma.c` 共用。

## 并发与加锁

- ISR 不取锁，只在"已武装"时读写接收控制器的寄存器（"武装"的置清都在中断同步下）。DPC 与"取帧""归还"持 `RingLock`，持锁期间只改状态、活动计数与完成事件，或写两个地址寄存器，不做复制、不睡眠。
- "开始""停止"在 `PASSIVE_LEVEL` 持单飞闸进行（"开始与停止持单飞闸"），与信号线程经信号描述的代号配合：信号线程先持闸调"中止"，再置"无信号"并加代号，放闸后通知运行引脚；引脚处理函数发现代号变化后调用"停止"，信号重新锁定时再"开始"，无信号时不"开始"（[Windows 采集接口](../avstream/design.md#拔插与改分辨率)的"拔插与改分辨率"）。`HrxDmaStart` 另持 `DmaBufferMutex` 覆盖缓冲准备到 DMA 打开，适配器释放持同一互斥体，二者不能落在彼此的重分或释放窗口中。
- 锁序为 `DmaBufferMutex` → `RingLock`；开始持缓冲互斥体时可再取单飞闸，持 `RingLock` 不得取另外两者。`HrxDmaStop` 放单飞闸后，释放路径才取缓冲互斥体。`KMUTEX` 的递归取得用于开始、重分与释放的共用入口，每次取得都对应一次释放。[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/introduction-to-mutex-objects.md:19-45]
- 首次适配器初始化时建立手动复位 `DmaCopyDone`，初始置位；成功取帧清事件，最后一次活动归还置事件。释放或缓冲重分先在 `RingLock` 内置 `CopyGate.Closed`，阻止新取帧，再放锁在 `PASSIVE_LEVEL` 等事件，活动数非零时无限等待；不能拿 `RingLock` 等整帧复制，也不能超时后照样释放。事件等待与置位/清除的 IRQL 由 WDK 原型约束。[参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/defining-and-using-an-event-object.md:15-31][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/defining-and-using-an-event-object.md:39-53][SDK: km/wdm.h:23183-23230][SDK: km/wdm.h:23588-23600]
- "停止"与"中止"都在中断同步下关 DMA（`KeSynchronizeExecution`）并 `KeFlushQueuedDpcs`；DPC flush 只覆盖中断后续，不覆盖 `Process`。缓冲可能有"复制中"的块，统一归还入口把活动数减到 0 并置完成事件，释放方才继续。继续打开 DMA 的开始路径复位环后才清 `Closed`；失败保持关闭，避免旧 `DONE` 在空池上被取走。正常 `Abort` 不释放池，活动块由原处理路径归还。
- DPC 要求停止时也关 DMA 并把 `DmaOpen` 清 0：此后的"停止"直接成功，不再等中断。
- 分带并行转换的读期与归还次序：取帧之后的块处于 `COPYING`，处理线程先做整块缓存失效（一次，在派发之前），再给每个工作线程写好工作项（计划指针、源 Y、源 UV、输出起点与输出行范围）并置它的"有活"事件，自己做第 0 条带，然后以 `KeWaitForMultipleObjects`（`WaitAll`）等全部"做完"事件，之后才持 `RingLock` 归还块。工作线程读帧缓冲的时段因此完全落在该块的 `COPYING` 期间之内，`CopyGate` 与 `DmaCopyDone` 的释放等待照旧覆盖它；工作线程还在读时归还，DMA 会覆盖正在读的块。等待不设放弃的超时：工作线程只做计算、不等别的对象，必定完成；只有返回 `STATUS_WAIT_0`（全部"做完"都已置位）才算做完，超时与其它返回值都按超时处理：超过 1 秒写一行 W 级原因（只写第一次），帧数计入 `wait_over_1s`，返回值既不是 `STATUS_WAIT_0` 也不是 `STATUS_TIMEOUT` 时另写一行 W 级原因（写出状态码，只写第一次），之后继续等。全部条带做完后，处理线程先读出各工作线程记录的处理器编号，再放开派发权：放开之后下一次派发会重写这些记录。工作项与结果经事件的置位与等待传递（置位与等待提供内存次序），不另加锁，也不持 `RingLock`。等待对象不超过 3 个（`THREAD_WAIT_OBJECTS` 为 3 [SDK: km/wdm.h:22718]），仍传入设备上下文里预留的等待块数组 [SDK: km/wdm.h:23576-23585]。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 日期 | 依据 |
|---|---|---|---|---|
| DMA 写驱动自己的连续缓冲，再复制到应用的帧缓冲 | 当帧 DMA 只接受一块物理连续、4 GB 以下的地址时，AVStream 分配器给出的应用帧缓冲不满足这两项。因此驱动自备缓冲，在处理函数中复制。代价：每帧一次 CPU 复制或转换 | 引脚设 `KSPIN_FLAG_GENERATE_MAPPINGS` 直写应用缓冲 | 2026-11-02 | [AVStream 小端口驱动](../../../external/windows-capture/README.md#AVStream%20小端口驱动) |
| 对外报告 NV12、YUY2、RGB32 三种格式，转换在驱动内完成 | 当硬件输出 NV16、NV24 时，Windows 的媒体管线与 OBS 都不接受这两种格式；当输入色彩格式在采集中变化时，对外格式若随之变化，应用无法处理。因此对外格式固定，转换在复制时一并完成 | 按硬件输出格式原样报告 | 2026-11-02 | [媒体类型](../../../external/windows-capture/README.md#媒体类型) |
| 缺省 4 块缓冲，取帧时取最新一帧 | 当转换跟不上帧率时，取最旧的帧会使延迟逐帧增大。因此取最新一帧，其余计丢帧 | 先进先出 | 2026-11-02 | [推断] |
| 帧缓冲使用 `MmAllocateContiguousNodeMemory` 可缓存连续内存，配 `KeFlushIoBuffers` 执行整块缓存维护 | 当 `_CCA` 为 0 时，`AllocateCommonBufferEx` 在 ARM64 上会强制返回不可缓存的 Device Memory，开发板实测整帧读取加转换耗时达 25～32 ms。因此，使用 4 GB 以下可缓存连续内存，分配清零后第一次交给 DMA 前整块写回并失效一次，此后每次完成后 CPU 读取前整块失效一次；CPU 只读帧缓冲，不产生脏行，归还前不再维护。代价：1080p 单块每次维护 97,280 条 64 字节缓存行 | `AllocateCommonBufferEx` 不可缓存公共缓冲加非分页池副本；第 3 版单通道 `MapTransferEx`；归还前再整块维护一次（没有脏行时不改变结果，只增加一倍维护量） | 2026-11-22 | [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nc-wdm-pallocate_common_buffer_ex.md:86-90][参考: ext-src/ms-learn-dma-cache/nf-wdm-keflushiobuffers.md:48-77][参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/flushing-cached-data-during-dma-operations.md:35] |
| 格式转换分带并行：处理线程做第 0 条带，其余条带交给常驻工作线程，缺省 2 条，开关 `ConvBands` 可改 1～4 | 当单线程转换被抢占一次或落到 Cortex-A55 上时，墙钟耗时越过 16.67 ms（开发板实测 NV12 `conv` 最大 18,503～24,937 µs，同时 `sched` 最大 2,272～16,653 µs）。因此把关键路径缩到约 1/n；`HrxConvRows` 已按行范围工作，偶数边界的条带输出互不重叠，与整帧转换逐字节相同。代价：瞬时内存带宽随条带数增加，FIFO 上溢可能增多，上板按 1、2、4 对照 | RGA 硬件转换（RGA 归 GPU 内核驱动管，采集驱动要新建驱动间接口与跨驱动的缓冲共享，留作后续方向，由维护者定是否另立模块）；只固定处理线程的亲和性（不缩短关键路径，抢占时照样超时）；对外报告 RGB24 让应用转换（对外格式固定，见本表第 2 行） | 2026-11-29 | 无参考：AVStream 样例与 Linux 主线 hdmirx 都不在驱动里做色彩转换；依据为本文件"性能"一节的开发板读数 [推断] |
| 分辨率不符时最近邻缩放 | 当应用以 EDID 中的另一档分辨率打开设备时，输出黑屏使用户无从判断原因。因此按协商尺寸缩放输出，信号锁定状态另经属性报告 | 输出无信号帧 | 2026-11-02 | [推断] |
| 挡在"开始"的单飞闸内：收尾路径在"停止"之前置设备级挡标志，`HrxDmaStart` 在入口与取闸之后各判一次 | 当收尾序列在"停止"与下电之间等待信号线程退出时（最多 2 秒），引脚的处理函数照常运行，可以经"DMA 丢失"恢复、停滞重启、代号变化或 `ACQUIRE` 重新打开 DMA，控制器随后在下电过程中仍向内存写帧。因此把"不再打开"落在唯一的打开入口上：`HrxDmaStart` 要么在"停止"之前打开、被"停止"关掉，要么在之后看到标志；被挡时成功返回，引脚的"开始"重试据此保留。代价：`HrxDmaStart` 多一个入口判定，挡标志的三个取值要保证同一原因只写一行 | 收尾序列取到闸后一直持到下电（收尾等待信号线程退出时线程自己要取闸才能结束一轮，持闸会拖到等线程的时限才放，且要改"停止"与收尾两处接口）；只在引脚一侧挡（`FRAME` 导出、停滞重启与代号变化同样经 `HrxDmaStart`，只有闸内判定能一次挡全） | 2026-12-02 | 本文件"开始与停止持单飞闸"与 [Windows 采集接口的设计](../avstream/design.md)的"同一代号内的恢复" |
