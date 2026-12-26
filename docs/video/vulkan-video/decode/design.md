# 视频队列与解码的设计

本文件写视频队列与解码的现行设计：报出与就绪位、队列与提交、图像与内存、会话与参数换算、10 位输出、AV1、结果与事件，以及限制与设计选择。外部规则的原文见 [platform.md](platform.md)；能力数值、日志行与入口见 [reference.md](reference.md)；测试见 [testing.md](testing.md)。

## 报出与就绪位

一个解码 profile 报不报由三件事同时决定：

1. 公共层的报告计划为真。计划按解码的两个专利开关、一次 `0xE08 VIDEO_STATE` 的读数与节点映射给出（`vcore_c_build_profile_plan`）。节点不在时报 `node-unavailable`，10 位输出未就绪时报 `10bit-output-not-ready`，开关关闭时报 `switch-off`。
2. 该编码格式的就绪位为 1。就绪位按六种报出的 profile 各一位：H.264、HEVC Main、HEVC Main10、VP9 profile 0、VP9 profile 2、AV1 Main。本实现的 `PANVK_VIDEO_CODECS_READY` 六位全为 1。
3. 环境变量 `RK_VK_VIDEO` 不为 0。不设、为 `1` 或为其它取值时都不影响；恰为 `0` 时关闭全部视频能力。其它取值在读取时另写一行警告，判定仍按不影响。

不报的原因按上述次序取第一个不成立的项：`env-disabled`、`lib-not-ready`，然后是公共层的原因短词。

一个 profile 都不报的设备不建设备级视频对象，`panvk_device` 的 `video` 成员为 NULL。这类设备不报视频扩展、不报视频解码队列族、不建入口层，普通 3D 程序的行为与没有本模块时相同。

四个专利开关按适配器键读一次：`VideoDecodeH264`、`VideoDecodeHevc`、`VideoEncodeH264`、`VideoEncodeHevc`。只有读到 4 字节的 `REG_DWORD` 才算开关存在；值为 1 算开，其余算关；没读到、类型不符与调用失败各记为一种原因，不算失败。视频事实在物理设备初始化时读一次，此后只读。

## 队列与提交

### 队列族与上下文组

视频解码队列族报一条队列（`queueCount` 为 1），队列旗标只有 `VK_QUEUE_VIDEO_DECODE_BIT_KHR`，不带 `TRANSFER`，时间戳位数为 0，图像传输粒度为 1×1×1，全局优先级只报中。队列族的编解码操作位由已报出的编码格式取：H.264、H.265、VP9、AV1 四种操作位各按对应格式的就绪位与报告计划置位。族属性里 `queryResultStatusSupport` 报真。

一条视频解码队列由一个主上下文、一到两个影子上下文、两条组栅栏、一个工作线程与一条内部 GPU 队列组成：

| 角色 | 节点 | 用途 |
|---|---|---|
| `MAIN` | VDPU381 | 只排应用的 GPU 等待、GPU 信号段起点 `P`、GPU 等段完成 `X` 与应用的 GPU 信号。不提交作业。 |
| `SHADOW_MAIN` | VDPU381 | H.264、H.265、VP9 的作业从工作线程提交到这里。 |
| `SHADOW_AUX` | VDPU981 | AV1 的作业提交到这里；该单元没有节点时这一角色不建，向它提交会返回失败。 |

角色表按节点序填：主上下文没有节点时整条队列无法创建，因为应用的等待与信号没有落点。影子上下文不经过应用的全局优先级，作业在同一条队列上串行执行。编码队列共用这套上下文组、两条组栅栏与工作线程，角色是 `MAIN` 与 `SHADOW_ENC`，见[视频编码的设计](../encode/design.md)。

内部 GPU 队列在节点 0 上，是一条与应用无关的 PanVK GPU 队列。它由工作线程使用，只录码流拷贝与 10 位转换的派发；建后从设备队列链表摘下，拆之前挂回并拆掉，因此应用的 `vkDeviceWaitIdle` 不会向它提交空批。

### 一次提交的五步

段号 `k` 从 1 起，只有提交线程取它（Vulkan 规定同一条队列的提交由应用串行化）。带命令缓冲的一次提交按下面五步排：

1. 主上下文 GPU 等应用给的等待。
2. 主上下文 GPU 信号 `P = k`。
3. 主上下文 GPU 等 `X ≥ k`。
4. 把任务（命令缓冲指针数组的副本与段号）入队。
5. 主上下文 GPU 信号应用给的信号，最后 GPU 信号这一段的应用信号 `A = k`。

没有命令缓冲的提交不取段号，只做第 1 步与第 5 步。取过段号之后任何一步失败，这一段仍入队并标为不执行，由工作线程按序信号 `X`，随后把队列置丢失。

工作线程 CPU 等 `P ≥ k`，每次最多等 100 毫秒，每片之后检查设备是否丢失；到点后按入队次序执行任务里的命令缓冲，最后 CPU 信号 `X = k`。任务失败、设备丢失与队列拆除时同样信号 `X`，因此 `X` 对每一段恰好信号一次，后面的段不会被前一档阻塞。

### 等待的上限

视频栅栏的值只有三处会写出：作业的栅栏值由内核在作业执行完之后写，段起点 `P` 与段的应用信号 `A` 由主上下文上的 GPU 写（`A = k` 排在第 ⑤ 步之后，本段的每一条应用信号都排在它之前）。值没来，要么作业根本没有执行（例如它前面在视频上下文上排的那份分页等待没有完成），要么写值的那个包没有排上：这时再等下去没有任何一件事能把它变来。

因此本模块的每一处 CPU 等待都有上限，统一由 `panvk_video_queue.c` 的 `panvk_video_queue_wait_fence` 做，上限是 `PANVK_VIDEO_WAIT_LIMIT_MS`（10 秒，与内部 GPU 队列等拷贝完成的 `PANVK_VIDEO_GPU_WAIT_TIMEOUT_NS` 同一个数），按 `PANVK_VIDEO_QUEUE_WAIT_SLICE_MS`（100 毫秒）分片，每片之后检查设备是否丢失：

| 等待点 | 等的值 | 达上限时 |
|---|---|---|
| 公共层选槽（`job-slot`） | 最早一槽在途作业的栅栏值 | 这一帧按失败回报（查询为 ERROR），队列置丢失 |
| 一帧收尾（`video->3D`） | 本帧作业的栅栏值 | 同上 |
| 两个节点之间的接力（`chain-fence`） | 作业上下文上本帧的值 | 同上 |
| 段起点 `P`（工作线程） | 段号 | 这一段不执行、`X` 照常信号，队列置丢失 |
| 段的应用信号 `A`（工作线程，信号 `X` 之后） | 段号 | 这一段的工作已完成但应用拿不回它；写原因、队列置丢失 |

达上限时先写一行原因（等待点、等的值、栅栏的当前值、上限毫秒数，同一原因在进程里只写第一次），再置队列丢失：队列丢失同时把设备的丢失计数加一，因此应用停在这一段上的 `vkWaitForFences` 与后续提交都拿到 `VK_ERROR_DEVICE_LOST`，而不是一直等着。

应用自己的 `vkWaitForFences`／`vkWaitSemaphores` 的超时由应用给（常见是 `UINT64_MAX`，即无限等），不在这条上限里。它们也必须在队列置丢失之后有限时间内返回，否则上面每一条上限都等于没有：一次把整段时间交给 kmod 的等待原语时，已经进内核等的线程只在栅栏到点、读到 TDR 饱和值或 kmod 设备被移除时回来，别处置了设备丢失不会唤醒它。因此应用侧的那条等待在 `vk_wddm_sync.c` 的 `vk_wddm_wait_sliced` 里按 `VK_WDDM_WAIT_LOST_SLICE_MS`（100 毫秒）分片，片间核一次设备是否丢失，丢失即回 `VK_ERROR_DEVICE_LOST` [参考: ext-src/vulkan-docs/chapters/devsandqueues.adoc:3449-3450、3496-3504]。开发板上的表现因此从上板切片等到步骤超时被强杀变成一条能定位的失败（见[故障处理](troubleshooting.md)）。

结果状态查询带 `VK_QUERY_RESULT_WAIT_BIT` 的读取另有 30 秒的总上限（`panvk_vX_query_pool.c` 的 `PANVK_QUERY_VIDEO_WAIT_LIMIT`）：等满 2 秒只写一行"还在等"，等满 30 秒置设备丢失并回失败。规范对 WAIT 没有规定超时 [参考: ext-src/vulkan-docs/chapters/queries.adoc:1419-1442、1563]，这条上限是给"写这条查询的那段任务不会走完"这一种故障留的出口。

两处例外不在这条上限里：拆队列第 3 步各上下文等自己已提交的最高值（设备丢失时跳过，走 kmod 一层的整段等待），以及视频队列上的 `vkCmdWaitEvents2`（轮询事件，队列丢失或拆除时退出）。

### 排上与送出的读数

上面每一条上限都在"值不会再来"时给出原因行，但**应用**的等待没有上限（超时由应用给）。应用卡住时要知道的是：它等的那个值有没有人排进过信号包。为此视频队列在三个位置各留一份带时间线值的读数：

| 位置 | 读数 | 回答什么 |
|---|---|---|
| `panvk_video_queue_submit`（取过段号） | `panvk: video queue %p (%s): segment %u queued with …`：段号、命令缓冲数、这一笔等几条与第一条等待对象的内核句柄与值、信号几条与第一条信号对象 | 排上：驱动收到了这一笔，带的是哪些点 |
| 主上下文上排应用等待/信号的两处（`panvk_video_kmod_app_gpu_wait`／`_signal`） | `panvk: video: handed to the kernel: … application wait(s)/object … ; the kernel answered %d` | 送出：这个点真排进了内核，还是停在这一笔的排包路上 |
| 全局快照 `vk_wddm_sync_activity.video_last`，由卡住时那几行读数写出（每 10 秒一次） | `vk_wddm_sync:   the video queue's last submission is segment %u: …; <走到哪一步>` | 切片只留 stderr 末 20 行时仍能看到最近一笔带来的点与它走到哪一步（停在驱动里／包在主上下文上／这一段跑了／某一步失败） |

三者与 `vk_wddm_sync:` 的两行读数（摘要行、对象行）配对使用：对象行说"等的对象、已排进这个对象的最大值"，快照行按十六进制句柄把这个对象与某一笔提交对上，"送出"行说那一笔的包有没有真的交给内核。另外同一笔提交里既等某个对象到 V、又信号它到 V' ≤ V 时写一行原因（`PANVK_VIDEO_QUEUE_REASON_SELF_WAIT`）：主上下文按序执行，那个等待排在它自己的信号之前，谁也不会先走——这种用法在别的驱动上同样卡住，所以这里只点名、不改等待与信号。

### 入口层

设备建了视频队列时，设备分派表的最前面装一层本模块的入口。入口按命令缓冲的 `ops` 判断类型：视频命令缓冲按本模块记录，其余原样转到下一层。编码族的命令缓冲也经过这一层，另装 `vkCmdEncodeVideoKHR`，见[视频编码的设计](../encode/design.md)。装层的入口包括 `vkBeginCommandBuffer`、`vkEndCommandBuffer`、`vkCmdPipelineBarrier2`、`vkCmdSetEvent2`、`vkCmdResetEvent2`、`vkCmdWaitEvents2`、`vkCmdResetQueryPool`、`vkCmdBeginQuery`、`vkCmdEndQuery`、`vkCmdBeginQueryIndexedEXT`、`vkCmdEndQueryIndexedEXT`、`vkCmdWriteTimestamp2` 与四条视频命令。1.0 版的命令经运行时的公共实现转到 2 版，因此只装 2 版；标签类命令走运行时，不装。没有视频队列的设备不装层，3D 路径因此没有额外开销。

### 与 D3D12 视频队列的差别

D3D12 的视频队列有伴随段与第三条栅栏。Vulkan 视频队列上没有要在 GPU 上写内存的命令，因此本实现不设伴随段与第三条栅栏，时间戳位数报 0。工作线程一开始就 CPU 等 `P`，影子上下文上不再另排 GPU 等：码流拷贝必须在 `P` 之后，整段都排在它后面。

### 给编码留的位置

本模块不建任何编码的空壳，只把位置留出：队列族按用途分（`PANVK_QUEUE_FAMILY_VIDEO_DECODE`，编码另加一个）；`struct panvk_video_queue` 的上下文组按角色表建，编码加自己的角色；命令记录带种类号；会话对象以 `struct vk_video_session` 为首成员，解码的部分放在 `dec` 指针之后；入口层在编码族的命令缓冲上装 `vkCmdEncodeVideoKHR`。编码已接上这些位置；队列族号在编码族加入之后按报出的种类依次编号，不再总等于枚举值，见[视频编码的设计](../encode/design.md)。

## 图像与内存

### 图像格式与布局

视频图像是线性的多平面图像，布局只有一处公式：公共层 `VideoFormatLayout.h` 的 `vfmtComputeD3d12Layout`。行距按 256 字节取整，对齐高度按 64 行取整，色度平面接在亮度平面之后，层按 4096 字节取整，层距在单层时为 0。`usage` 带 `VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR` 或 `VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR` 的图像，不论 `tiling` 是线性还是最优，都按这一种排法落位。

两种视频格式与公共层的两种格式一一对应：

| Vulkan 格式 | 公共层格式 | 平面 |
|---|---|---|
| `VK_FORMAT_G8_B8R8_2PLANE_420_UNORM` | NV12 | 平面 0 为 `R8`，平面 1 为 `R8G8` |
| `VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16` | P010 | 平面 0 按硬件的 `R16_UNORM` 采样，平面 1 按 `RG16_UNORM` 采样 |

10 位格式的两个平面用的是硬件的 16 位格式，归一化的最大值是 65472/65535，不做按位换算。应用（FFmpeg、CTS）只认这两种格式。

建图像只收二维、1 级 mip、单采样、偶数宽高、上述两种格式之一。不接受 `VK_IMAGE_CREATE_DISJOINT_BIT`：两个平面必须在同一分配里按固定偏移排，分开绑定内存会让视频单元读到别处。显式修饰符的创建参数带来的是应用自己的平面偏移与层距，与驱动这份布局不是一回事，因此拒绝。不是解码用途的图像不参与这条路径，行为与没有本模块时相同。

视频格式查询报 `OPTIMAL`，同时报三个建立标志：`MUTABLE_FORMAT`、`EXTENDED_USAGE` 与 `VIDEO_PROFILE_INDEPENDENT`。用途位除视频解码的 `DST`、`DPB` 之外，还含 `SAMPLED`、`TRANSFER_SRC`、`TRANSFER_DST`，便于应用取样、读回与拷贝。

### 输出与 DPB

本实现只报 `VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR`，同时报基础能力的 `VK_VIDEO_CAPABILITY_SEPARATE_REFERENCE_IMAGES_BIT_KHR`。8 位格式的解码单元直接写应用给出的输出图像，同一张图像就是重建图像与参考图像；分开的输出要多一次拷贝。因此设了重建槽的帧要求它的图像与输出图像是同一张图像、同一层，否则拒绝并写出原因。带胶片颗粒的 AV1 帧是唯一的例外，见"AV1"一节。

### 32 位视频地址

视频单元只认 4 GiB 以下的地址。一块 `VkDeviceMemory` 第一次被视频一侧要地址时，驱动把整个 BO 映射成 VidMm 在 32 位范围内自选起点的一块独立地址，此后这块内存的地址等于映射起点加调用方给的偏移。映射按内存对象一份，懒建、失败不缓存；地址加偏移到 4 GiB 及以上时返回失败，日志写出映射起点、偏移与和。解映射只在 `vkFreeMemory` 里、释放 BO 之前进行。设备内部的块（公共层的作业槽、colmv、AV1 的内部参考面、10 位的紧凑面）经同一个函数映射。

映射需要一条分页队列与它的同步对象：设备上按需建一块视频命令缓冲，只为映射的这一步，不用于提交。命令缓冲在队列拆完之后、关 kmod 设备之前释放。

### 码流

码流由内部 GPU 队列拷进公共层的作业槽码流块，拷完 CPU 等到完成再交公共层。应用的码流缓冲可以在 CPU 不可见的类型上，公共层还要在 CPU 上就地改排码流（H.264 的片表），而应用用 GPU 写的码流可能还在 Mali 的 L2 里；经同一 GPU 读不必另做缓存维护。因此 `minBitstreamBufferOffsetAlignment` 与 `minBitstreamBufferSizeAlignment` 都报 1，视频缓冲的内存类型不加限制。内部队列的完成经它自己的时间线由工作线程 CPU 等，上限 10 秒，不与 `P`、`X` 互等。

### 会话内存

会话报 0 个内存绑定。会话的块由驱动自己分配：公共层的块各有常驻 CPU 映射与 32 位地址；10 位的紧凑面、colmv 与 AV1 内部参考面按表面号第一次用到时才建。块在 `vkCreateVideoSessionKHR` 里建，失败按 `VK_ERROR_OUT_OF_DEVICE_MEMORY` 返回。D3D12 的视频块在第一次执行时才建；Vulkan 的设备只有一条视频解码队列，建会话时就知道用哪组上下文，错误可以在建立点返回。

## 会话与参数换算

### 会话对象

会话对象以 `struct vk_video_session` 为首成员，运行时的会话状态、对象基类与句柄换算沿用 `vk_video_session_init` 与 `vk_video_session_finish`。其后是本模块的字段：编码格式号、编码宽高、公共层的输出格式（NV12 或 P010）、绑定的视频队列、公共层对象的存放区，以及按 DXVA 表面号索引的 128 项紧凑面表。`node_home` 恒为主上下文角色 `SHADOW_MAIN`；`node_job` 在 AV1 时为 `SHADOW_AUX`，其余与 `node_home` 相同。

会话可以在没有视频队列的设备上创建，执行时在第一次 `vkCmdBeginVideoCodingKHR` 绑定队列；换到另一条队列时先等旧队列上的最后一个作业，再换句柄。

### profile 的受理

判定次序是：操作、运行时对 profile 组合的约束、编码专用参数、格式参数。本硬件收的 profile 如下：

| 编码 | profile | 位深与色度 |
|---|---|---|
| H.264 | Constrained Baseline（`STD_VIDEO_H264_PROFILE_IDC_BASELINE`）、Main、High | 8 位 4:2:0 |
| H.265 | Main、Main Still Picture、Main 10 | 4:2:0，两个位深相同，8 或 10 位 |
| VP9 | profile 0、profile 2 | 4:2:0，两个位深相同，8 或 10 位 |
| AV1 | Main | 4:2:0，两个位深相同，8 或 10 位 |

H.264 的 `pictureLayout` 收逐行与交错行，不收交错分平面。H.265 的 Main Still Picture 用 Main 的编码格式号。AV1 的 `filmGrainSupport` 两个取值都收。

格式参数不符用 `VK_ERROR_VIDEO_PROFILE_FORMAT_NOT_SUPPORTED_KHR`，编码专用参数不符用 `VK_ERROR_VIDEO_PROFILE_CODEC_NOT_SUPPORTED_KHR`，H.264 的分平面用 `VK_ERROR_VIDEO_PICTURE_LAYOUT_NOT_SUPPORTED_KHR`，其它操作用 `VK_ERROR_VIDEO_PROFILE_OPERATION_NOT_SUPPORTED_KHR`。

建会话另核对：标准头版本的名字与版本号与能力报的一致；`maxCodedExtent` 在两份尺寸界之间、公共层的布局函数收，且宽高为偶数（4:2:0 的视频图像要求偶数宽高）；`maxDpbSlots` 大于 0 且不超过能力的 `maxDpbSlots`；`maxActiveReferencePictures` 不超过能力的值；`pictureFormat` 与 `referencePictureFormat` 都等于该 profile 的格式。

### 表面号等于 DPB 槽号

有 `pSetupReferenceSlot` 时本帧的表面号是它的 `slotIndex`；没有时用会话的临时号 `maxDpbSlots`。参考的表面号是各自的 `slotIndex`。H.264、H.265、VP9、AV1 的 `maxDpbSlots` 分别是 17、17、9、9，因此临时号是 17 或 9，槽号在会话内唯一且远小于表面号表的 128 项。公共层的 colmv、紧凑参考面、AV1 内部参考面与 CDF 都按表面号放；参考图像可以每帧换成另一份资源，8 位格式在执行每帧之前按本帧给的资源改记亮度地址（`VideoCoreDecSurfaceSetLuma`）。

### 换算在录制时做完

`vkCmdDecodeVideoKHR` 把换算好的 DXVA 结构、片表、码流的缓冲与范围、输出与参考的图像绑定存进命令记录；执行时只取地址。

- 参数换算的落点是 DXVA 结构，经公共层的 `VideoCoreDecEndFrame` 交下去。寄存器库只收 DXVA 结构；跨帧状态（VP9 的概率、AV1 的 CDF 与内部参考面、等关键帧、灰色错误参考面）都在公共层，D3D9、D3D11、D3D12 与 Vulkan 用同一份。
- 录制时取值没有歧义：`pNext` 链上的指针在录制返回之后不再有效，参数集对象可以在录制之后追加内容。RADV 同样在录制时组完消息。D3D12 是录制时拷参数、执行时组消息，与本实现不同。
- 片表在执行时另拷一份可写副本：结束帧会按片表就地改排码流与片表（H.264），同一张命令缓冲可以提交多次，记录里的原件不能改。图像参数与量化矩阵只读，直接用记录里的。

一次解码记录走下面八步，前一步不合格时后面的不做：

1. 录制时标为不合格的记录返回 ERROR，不改动会话。
2. 取会话锁。会话未初始化（从没执行过 RESET）或已标坏时返回 ERROR。
3. 核绑定：输出图像必须是按视频布局排的会话格式，层号在范围内（图像里的层号 = 视图的起始层 + `baseArrayLayer`，`baseArrayLayer` 必须小于视图的 `layerCount` [参考: ext-src/vulkan-docs/chapters/videocoding.adoc:65-68] [参考: ext-src/vulkan-docs/chapters/videocoding.adoc:102-104]，换算出的层号在图像的层数之内；与编码一侧共用 `panvk_video_cmd.h` 的 `panvk_video_cmd_picture_layer`，拒绝行写视图的起始层与 `layerCount`），`codedOffset` 只能为 0，`codedExtent` 不为 0 且不大于会话与图像；参考槽在 DPB 范围内且互不相同；8 位格式的参考行距等于输出行距（单元对全部参考只用一套行距）。AV1 的参考读内部参考面，不核行距。
4. RESET：第一次只置"已初始化"；之后等在途作业结束，再拆块重建。重建失败时会话标坏，后续帧返回 ERROR。
5. 取地址：每个平面的地址等于 32 位映射加绑定偏移、层号乘层距、平面偏移。10 位格式的输出目标换成会话的紧凑面。
6. 8 位格式按参考改记亮度地址。表里没有的槽不造项，公共层按缺参考处理。AV1 的参考图像地址不参与解码，不取、也不改记。
7. 选作业槽、拷码流、拷片表、填一帧的输入、调 `VideoCoreDecEndFrame`。10 位格式的 convert 转交转换着色器。
8. 结局写进记录：成功为 `VK_QUERY_RESULT_STATUS_COMPLETE_KHR`，其余为 `VK_QUERY_RESULT_STATUS_ERROR_KHR`。设备丢失时置队列丢失，本段后面的命令不再执行。

### H.264 量化矩阵的对应

H.264 的换算把运行时推导后的缩放表（`vk_video_derive_h264_scaling_list` 的输出，已含 SPS、PPS 的回退，码流次序）写进 `DXVA_Qmatrix_H264`。两边的表份数不同，份数一律取 DXVA 数组的大小：

| StdVideo（`StdVideoH264ScalingLists`） | DXVA（`DXVA_Qmatrix_H264`） | 对应 |
|---|---|---|
| `ScalingList4x4[6][16]`：Intra Y、Cb、Cr，Inter Y、Cb、Cr | `bScalingLists4x4[6][16]` | 6 份按原样写。 |
| `ScalingList8x8[6][64]`：依次为 Intra Y、Inter Y、Intra Cb、Inter Cb、Intra Cr、Inter Cr（H.264 规范 `scaling_list` 语法中 8×8 表的次序，即 `vk_video_derive_h264_scaling_list` 的输出次序） | `bScalingLists8x8[2][64]` | 只取 `[0]`（Intra Y）与 `[1]`（Inter Y）。 |

- DXVA 只有 2 份 8×8 表 [SDK: C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0/um/dxva.h:801-805]。其余四份是 4:4:4 的色度 8×8 表，DXVA 没有位置，不能经 DXVA 交出。本模块的 H.264 只收 4:2:0，这四份在 4:2:0 上不参与解码。
- Intel 的 Vulkan 解码同样只取两份：`AVC_8x8_Intra_MATRIX` 取 `ScalingList8x8[0]`，`AVC_8x8_Inter_MATRIX` 取 `ScalingList8x8[1]` [参考: src/intel/vulkan/genX_cmd_video.c:1152-1164]。
- 按 StdVideo 的 6 份写会越过 `DXVA_Qmatrix_H264` 的末尾 256 字节（4×64），写坏录制时申请的参数块之后的堆。

## 10 位输出

解码单元写不了 P010：VDPU381 的 10 位输出只有 RK 紧凑 10 位（一行 4 个样本 5 字节，低位在前）。因此 10 位会话的输出目标是会话自有的紧凑面，按 DXVA 表面号一块，第一次作当前帧时建；解码单元写紧凑面，解码单元解完之后由计算着色器把紧凑面转成应用的 `VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16` 图像。

转换着色器用 `nir_builder` 写成计算着色器，经设备已有的 `vk_meta` 建管线与推常量布局，按 key 缓存。一个调用转一行里的一组 4 个样本：读 5 字节（10 位源）或 4 字节（8 位源）所在的 8 字节对齐窗口，写两个 32 位字；行末不满一组时只改要写的半字。10 位源的值左移 6，8 位源的值左移 8。时机在公共层 CPU 等到本帧视频作业之后，两趟派发（亮度、色度），提交到内部 GPU 队列并 CPU 等到完成。失败时这一帧返回 ERROR，紧凑面与参考仍然正确，应用图像保持旧内容。

着色器的两条写法规则：

- 移位量是 32 位。NIR 的移位指令（`ishl`、`ishr`、`ushr`）被移的数可以是任意位宽，移位量固定是 32 位 [参考: mesa 的 src/compiler/nir/nir_opcodes.py 的 `shift` 一类，第二个操作数是 `tuint32`]。8 字节窗口是 64 位，它的移位量仍给 32 位的值；常数移位量用 `nir_ushr_imm`。移位量给成 64 位时，`nir_builder` 在建指令时断言（`nir_builder.c` 的 `src_bit_size == nir_alu_type_get_type_size(op_info->input_types[i])`），断言发生在工作线程第一次建转换管线时，也就是进程里第一帧 10 位解码结束时。窗口是无符号的位串，用逻辑右移。
- 地址是内存对象的 GPU 地址。着色器在 Mali 上执行，源取紧凑面那一块内存对象的 GPU 地址，目的取应用图像的内存对象 GPU 地址加绑定偏移、层号乘层距与平面偏移，都是 PanVK 的缓冲与图像使用的同一个地址。32 位视频地址只交给解码单元。D3D12 的同一个转换（`d3d12_video_dec_core.cpp` 的 `dec_sink_convert`）同样取 Mali 的 GPU 地址。任何一个地址为 0 时不派发，这一帧返回 ERROR 并写一行原因。

紧凑面的字节数取 P010 解码布局的紧凑行距与 64 行对齐高，另加 16 字节末尾余量并按 4096 取整。着色器读一组 5 字节所在的 8 字节窗口，最后一行那次读不越出块。

## AV1

AV1 的作业提交到 VDPU981 的影子上下文；该单元没有节点时不报 AV1。VDPU981 的参考面是它自己的格式，因此：

- 参考读公共层的内部参考面；应用的参考图像地址不参与解码。
- 应用的 DPB 图像只在与输出相同时有内容。打开胶片颗粒的帧，`dstPictureResource` 必须与 `pSetupReferenceSlot` 的重建图像不同（规范要求）；这一帧只把加过颗粒的画面写进输出图像，`pSetupReferenceSlot` 的图像不写。参考不读 DPB 图像，解码结果不受影响。
- 七个参考名的槽号填法：`frame_refs[i].Index` 取 `i`（0～6），`RefFrameMapTextureIndex[i]` 是该参考名的槽号；没有参考或槽没有图像绑定时写 `0xFF`，下标 7 也写 `0xFF`。库按两级取纹理号（先按 `Index` 再按 `RefFrameMapTextureIndex`），第一级取恒等时第二级取到的就是该参考名的槽号。下标 7 不被这 7 个参考名使用，库只用它重建参考次序。
- tile 的 `DataOffset`、`DataSize` 取应用给的 `pTileOffsets`、`pTileSizes`，基准与整段码流范围的起点相同。tile 的行列按光栅次序算，tile 数 1～128、列与行各 1～64，越界拒绝。均匀 tile 间距时宽高按序列头的超块大小与本帧编码宽高推导。
- 活跃序列头从会话参数集对象或维护 2 的内联参数取，两者都没有时拒绝这一帧。

## 结果与事件

- 结果状态查询只收 `VK_QUERY_TYPE_RESULT_STATUS_ONLY_KHR`，池子在视频队列上用 `vkCmdResetQueryPool` 复位。
- 一条 `vkCmdDecodeVideoKHR` 只发出一个解码操作，内联查询因此只写一个；应用给的个数大于 1 时只写第一个并写一行原因。
- `vkCmdBeginQuery` 与 `vkCmdEndQuery` 之间的解码结局并入范围内的每条查询：范围内有任一帧返回 ERROR，整条查询为 ERROR；范围内没有解码帧时查询为 COMPLETE。没有配对的 BEGIN/END 不写结果并写一行原因。
- 事件：SET_EVENT、RESET_EVENT 与 WAIT_EVENTS 由工作线程执行，走运行时的 `vkSetEvent` 等同一写法；等事件时检查设备丢失与队列拆除。
- BARRIER 记录只留作按序的占位，执行时不做事。
- 时间戳在视频命令缓冲上写一行原因、不记录，因为族的时间戳位数为 0。
- 换算或绑定不合格的帧不提交，写一行原因，查询为 ERROR，命令缓冲里其余命令仍然执行。
- 已提交的帧的结局取自视频单元：单元报错或超时为 ERROR，单元正常结束为 COMPLETE。驱动不解析码流，码流内容不合规而单元正常结束时查询是 COMPLETE。规范对不合规的码流只规定解码"可以"不成功完成 [参考: ext-src/vulkan-docs/chapters/video/decode.adoc:82-83]、[参考: ext-src/vulkan-docs/chapters/video/h264_decode.adoc:52-58]。开发板实测：只给前一半字节的单片 H.264 帧，VDPU381 正常结束，查询为 COMPLETE。

## 限制

- AV1 胶片颗粒帧的 DPB 图像不写重建帧。应用若把这一张 `pSetupReferenceSlot` 的图像当普通图像读，内容是旧的；参考解码不受影响。
- VP9 的参考 `ref_frame_map` 按名次序填：LAST、GOLDEN、ALTREF 依次占前三个槽，每槽的 `Index7Bits` 是该参考的槽号（与 `frame_refs`、`CurrPic` 同号空间）。库侧的非压缩头核对（`check_inter_size`）与跨帧层同一口径：按码流里的 `ref_frame_idx` 在整张 8 项表里找 `Index7Bits` 相等的那一项，再取它的编码宽高；名次序与码流缓冲下标不一致时不误拒改尺寸的码流，对不上时按缺失参考不核对（按槽号查表，与跨帧层一致）。
- 10 位的应用图像由计算着色器转换写入，不是解码单元直接写。转换失败时这一帧报 ERROR，应用图像保持旧内容。
- 受保护内容不报：物理设备的 `protectedMemory` 为假，因此不提供受保护的视频会话与受保护的图像。
- H.264 的 `VK_VIDEO_DECODE_H264_PICTURE_LAYOUT_INTERLACED_SEPARATE_PLANES_BIT_KHR` 不报，只收逐行与交错行。
- 只报 DPB 与输出重合：应用必须把重建槽的图像与输出图像绑成同一张图像、同一层，带胶片颗粒的 AV1 帧除外。
- 不支持编码；不支持 VP9 profile 1 与 profile 3；AV1 只收 Main 的 8 位与 10 位；H.264 只收 8 位 4:2:0。
- 视频队列不接受稀疏绑定，也不提供时间戳。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 参数换算的落点是 DXVA 结构，经公共层的结束帧交下去 | 寄存器库只收 DXVA 结构；跨帧状态在公共层，四种接口共用同一份 | 另写一条 Vulkan 参数到寄存器库的路径，跨帧状态要重写一遍 | `panvk_video_core.cpp` 的接点表；`panvk_video_h264.c`、`panvk_video_h265.c`、`panvk_video_vp9.c`、`panvk_video_av1.c` 的换算函数 |
| 换算在录制时做完 | `pNext` 链上的指针在录制返回之后不再有效；参数集对象可以在录制之后追加内容；录制时取值没有歧义 | 执行时再读应用的结构 | `panvk_video_cmd.c` 的 `panvk_video_CmdDecodeVideoKHR` |
| 表面号等于 DPB 槽号 | 公共层的 colmv、紧凑面、AV1 内部参考面与 CDF 都按表面号放；槽号在会话内唯一且上限远小于 128 | 另造一套与槽号无关的表面编号 | `panvk_video_decode.c` 的 `panvk_video_decode_frame`；`panvk_video_session.c` |
| 只报 DPB 与输出重合，同时报分开的参考图像 | 8 位格式的解码单元直接写应用图像，同一图像即参考；分开的输出要多一次拷贝；FFmpeg 要求只报重合的驱动同时报分开 | 只报重合、不报分开；或报分开并要求应用准备两套图像 | `panvk_video_rules.h` 的 `panvk_video_fill_capabilities`；`panvk_video_decode.c` 的重建槽核对 |
| 线性多平面图像，固定布局 | 视频单元只认这一种排法；两种 tiling 按同一种排法落位，应用不必另选 | 按 `tiling` 分别排；或按应用给的显式修饰符落位 | `panvk_video_image.c`；公共层 `VideoFormatLayout.h` 的 `vfmtComputeD3d12Layout` |
| 10 位格式报 `G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16`，平面按 R16 采样 | 应用只认这一格式；硬件的 16 位格式直接可用，照 ANV 的取法 | 报 `G16_B16R16`；或按位换算取样 | `panvk_video_rules.h` 的 `panvk_video_format_for_profile`；`pan_format.c` 的 `X6R10_UNORM`、`X6R10X6G10_UNORM` |
| 一条视频队列由主上下文、影子上下文、两条栅栏、一个工作线程与一条内部队列组成 | PanVK 的同步类型支持等待先于信号，而 `vkQueueSubmit` 的调用线程不能 CPU 等；公共层要 CPU 等待 | 在 `vkQueueSubmit` 的调用线程上 CPU 等；或用运行时的提交线程 | `panvk_video_queue.c` 的 `panvk_video_queue_submit` 与工作线程 |
| 码流由内部 GPU 队列拷进公共层的作业槽 | 应用的缓冲可以在 CPU 不可见的类型上；公共层要在 CPU 上就地改排码流；经同一 GPU 读不必另做缓存维护 | 让公共层直接读应用缓冲；或经 CPU 映射复制 | `panvk_video_gpu.c` 的 `panvk_video_gpu_record_bitstream_copy` |
| AV1 颗粒帧只写输出图像 | 规范要求输出与重建图像不同；VDPU981 的参考面是自己的格式，后处理器一次作业只写一份画面 | 颗粒帧再提交一次后处理写 DPB 图像 | `panvk_video_decode.c` 的 `dec_frame_applies_grain` 分支；`panvk_video_av1.c` |
| 会话报 0 个内存绑定，块由驱动分配 | 块各有 CPU 映射与 32 位地址，应用无从放置；建会话时就知道用哪组上下文，错误可在建立点返回 | 报固定的绑定数，让应用分配与绑定 | `panvk_video_session.c` 的 `panvk_video_GetVideoSessionMemoryRequirementsKHR` |
| 就绪位与 `RK_VK_VIDEO` 两层开关 | 没做完的格式不会把半成品能力报告给应用；`RK_VK_VIDEO=0` 用于对照 | 用缺省关、设 1 才开 | `panvk_video.h` 的 `PANVK_VIDEO_CODECS_READY`；`panvk_video_rules.h` 的 `panvk_video_plan` |
| 设备分派表最前面装一层入口 | 3D 录制路径一行不改；没有视频队列的设备不装层，没有额外开销 | 在每个 3D 入口里各判一次命令缓冲类型 | `panvk_video_layer.c` 的 `panvk_video_layer_install` |
| 视频文件只进 `libpanvk`，只在 Windows 编 | D3D12 与 Vulkan 共用同一份目标文件；契约头只在 Windows 档有包含路径 | 另建一份只在 Vulkan 驱动里的实现 | `meson.build` 的视频文件块；`panvk_video_core.cpp` 的接点表 |
| 结局按公共层的结果写查询 | 公共层的结局是唯一判据；失败原因的细节由公共层写 | 在 PanVK 一侧另判成功与否 | `panvk_video_decode.c` 的 `dec_result_of` 与 `dec_record_note` |

## 与参考不同之处

本节的"参考"指 D3D12 视频、RADV、ANV 与规范给的做法。逐条写本实现的取值与理由。

1. 换算时机。D3D12 在录制时拷参数、执行时组消息；本实现在录制时直接把参数换成 DXVA 结构。理由见"换算在录制时做完"。
2. H.264 Baseline 按 Constrained Baseline 受理。Vulkan 的 `STD_VIDEO_H264_PROFILE_IDC_BASELINE` 在规范里就是 Constrained Baseline，不是 H.264 附录 A 的 Baseline。因此报这一 profile 的应用得到的是 Constrained Baseline 的解码能力；不另报 Baseline。
3. 报 `VIDEO_PROFILE_INDEPENDENT` 与规范 NOTE 相反。规范建议实现在任何视频格式的 `imageCreateFlags` 里都不报这一位，因为开启维护 1 特性之后总可以使用。本实现仍报：视频图像的布局只由格式与宽高决定，与 video profile 无关；报出之后，应用可以按查询结果原样建与 profile 无关的图像，不必在 `pNext` 上带 profile 表。代价：与规范的推荐写法不同；应用按查询结果建图仍然正确。
4. 只报 `DPB_AND_OUTPUT_COINCIDE`，同时报 `SEPARATE_REFERENCE_IMAGES`。规范只要求二者之一；FFmpeg 的 Vulkan 解码路径要求只报重合的驱动同时报分开。本实现的图像按层寻址，参考在哪张图像没有区别，因此这一位不带来额外的实现约束。
5. 不设伴随段与第三条栅栏。D3D12 的视频队列有这两项；Vulkan 视频队列上没有要在 GPU 上写内存的命令，时间戳位数报 0，因此不需要。
6. 会话的块在建立点分配。D3D12 在第一次执行时才建块；Vulkan 的设备只有一条视频解码队列，建会话时就知道用哪组上下文，错误可以在建立点返回。
7. H.264 的分平面场不收。规范定义了 `INTERLACED_SEPARATE_PLANES`，本硬件与公共层的布局只排交错行与逐行，因此只报逐行与交错行，分平面场在建会话时被拒。
8. 10 位输出的转换时机。D3D12 与 ANV 的路径各有自己的 10 位处理；本实现在公共层结束帧之后用计算着色器把紧凑面转成应用的 P010，因为 VDPU381 不能直接写 P010。
9. 报 H.264 级别 6.0。8K 单帧有 129,600 个宏块，超过 5.2 级的 `MaxFS` 36,864；报 5.2 时应用会拒绝硬件能解的 8K30。6.0 级的宏块率比硬件的像素率界高约 7%，只影响实时性。H.265、VP9 报 6.1，AV1 报 5.1。
