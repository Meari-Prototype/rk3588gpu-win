# 视频编码的设计

本文件写视频编码的现行设计：能力与门槛、队列族号、队列与执行、图像、会话与参数集覆盖、码率、参考核对、反馈、限制与设计选择。外部规则的原文见 [platform.md](platform.md)；能力数值、覆盖表、日志行与入口见 [reference.md](reference.md)；测试见 [testing.md](testing.md)。

## 能力与门槛

一种编码格式报不报由六项同时决定。第 1 到 5 项是报出判定，判定次序即下面的次序，第一个不成立的一项给出原因短词；第 6 项的 profile 受理在能力查询里先于这五项（`panvk_video_physical.c` 先按本硬件收哪些 profile 判，受理之后才走第 1 到 5 项），会话建立的核对表也把它排在第一位。六项如下：

1. `0xE08 VIDEO_STATE` 的读数可用、`VideoEnable` 为 1、`Running` 为 1（`not-capable`）。
2. 节点映射里有 VEPU580 的节点（`node unavailable`）。
3. 该编码标准的专利开关为开（`VideoEncodeH264`、`VideoEncodeHevc`，缺省读到 missing 时按关，`switch-off`）。
4. 该格式的就绪位为 1（`not ready`）。H.264 与 H.265 两位都已置。
5. `RK_VK_VIDEO` 不为 0（`disabled by RK_VK_VIDEO`）。
6. profile 受理：操作是 H.264 或 H.265 编码、`pNext` 上带该格式的 profile 结构、运行时的 profile 组合约束通过、色度 4:2:0、亮度与色度都是 8 位。

本硬件收的 profile：H.264 的 Constrained Baseline（`STD_VIDEO_H264_PROFILE_IDC_BASELINE`）、Main、High；H.265 的 Main。其它 profile 用 `VK_ERROR_VIDEO_PROFILE_CODEC_NOT_SUPPORTED_KHR`，4:2:0 与 8 位之外用 `VK_ERROR_VIDEO_PROFILE_FORMAT_NOT_SUPPORTED_KHR`，其它操作用 `VK_ERROR_VIDEO_PROFILE_OPERATION_NOT_SUPPORTED_KHR`。

能力数值在 `panvk_video_enc_rules.h` 里一处给出，物理设备按原样写进应用的结构：

| 项 | 值 |
|---|---|
| 编码尺寸界 | 64×64～4096×2304（编码库的配置界） |
| `pictureAccessGranularity` | H.264 16×16（宏块）、H.265 64×64（CTU） |
| 两个码流对齐 | 8（码流写指针用地址的 bit 30 到 bit 3） |
| `maxDpbSlots`、`maxActiveReferencePictures` | 16、1 |
| 参考数 | P 帧 L0 1、B 帧 L0 0、L1 0 |
| 编码能力 `flags` | `PRECEDING_EXTERNALLY_ENCODED_BYTES` 与 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE_DETECTION` |
| `rateControlModes` | `DISABLED`、`CBR`、`VBR` |
| `maxRateControlLayers`、`maxBitrate`、`maxQualityLevels` | 1、800,000,000、1 |
| `supportedEncodeFeedbackFlags` | 偏移、字节数、覆盖位三项 |
| `flags`（两种格式） | `PER_PICTURE_TYPE_MIN_MAX_QP` |
| `maxLevelIdc` | H.264 5.2（枚举 15）、H.265 6.0（枚举 10） |
| `minQp`、`maxQp` | 0、51 |
| H.264 的 `stdSyntaxFlags` | `0x3fa38`，按 profile 收窄：Baseline 去掉变换 8×8 与 CABAC 两位，Main 去掉变换 8×8 |
| H.265 的 `stdSyntaxFlags` | `0x1802`；`ctbSizes` 64×64、`transformBlockSizes` 4 到 32、`maxTiles` 1×1、`maxSubLayerCount` 1 |

`stdSyntaxFlags` 每一位表示"应用给的那一项照用、不必覆盖"。不报的位都有对应的覆盖值：参数集部分见 [reference.md](reference.md) 的覆盖表；片头项（`direct_spatial_mv_pred_flag`、`slice_qp_delta`、`different_slice_qp_delta` 等）由编码库按固定值写。

`maxDpbSlots` 取 16：DPB 槽是应用给参考图像起的编号，硬件一帧只读一个参考（活动参考数另报 1），槽数只决定应用同时能占住多少份重建帧。FFmpeg 的 Vulkan 编码器给每一帧在发出时占一个空槽，这一帧不再被参考且已取回结果时才放回，找不到空槽时以 `av_assert0(slot_index >= 0)` 结束进程 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode.c:216-223] [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode.c:44]。只编 P 帧、`async_depth` 取缺省 2 时同时占住 4 个槽：在途两帧、上一帧的参考，以及再上一帧（它的引用要等上一帧取回结果才释放）[参考: ext-src/ffmpeg-libavcodec/libavcodec/hw_base_encode.c:358-394] [参考: ext-src/ffmpeg-libavcodec/libavcodec/hw_base_encode.h:258-261]；`async_depth` 为 n 时占 n + 2 个。报 2 个槽时 FFmpeg 在第 3 帧发出时断言，进程以 0xC0000409 结束。16 与 ANV 的编码能力相同 [参考: ext-src/mesa-main/src/intel/vulkan/anv_video.c:514]，也是 H.265 的 DPB 上限。代价：FFmpeg 按槽数建分层 DPB 图像，1920×1080 一层约 3.4 MB，16 层约 54 MB，都占 32 位视频地址窗口。

质量级别只有 0 级，属性照 RADV 的写法：首选码率模式 `DEFAULT`、首选层数 0、首选 GOP 60、IDR 周期 60、B 帧 0、时域层 1（H.265 为子层 1）、固定 QP 26/26/26、首选 L0 1、L1 0；H.264 首选 CABAC，但 Constrained Baseline 只有 CAVLC，基准档的首选值改为假。`qualityLevel` 不小于 1 时按 `VK_ERROR_VIDEO_PROFILE_OPERATION_NOT_SUPPORTED_KHR` 拒绝。

编码能力查询要求 `pNext` 上有 `VkVideoEncodeCapabilitiesKHR` 与该格式的能力结构：缺前者回 `VK_ERROR_VIDEO_PROFILE_OPERATION_NOT_SUPPORTED_KHR`，缺后者回 `VK_ERROR_VIDEO_PROFILE_CODEC_NOT_SUPPORTED_KHR`。编码三个扩展只在至少一种编码格式报出时报（就绪位与门槛都成立）；`videoMaintenance1` 与 `videoMaintenance2` 由解码一侧报，编码不另加。

## 队列族号

族号与种类分开：上报给应用的族号按"报出的种类依次编号"，种类次序固定为 `GPU`、`VIDEO_DECODE`、`VIDEO_ENCODE`、`BIND`，不报的种类不占族号。物理设备初始化时按这一组次序算一次族表，此后只读。按族号分支的位置一律先经 `panvk_queue_family_kind` 换成种类，不再把族号当枚举值使用。

`GPU` 恒是族 0；Windows 上的种类编号是 `GPU` 0、`VIDEO_DECODE` 1、`BIND` 2、`VIDEO_ENCODE` 3，其它目标是 `GPU` 0、`BIND` 1、`VIDEO_DECODE` 2、`VIDEO_ENCODE` 3。种类编号与族号只在编号发生位移时不等（解码不报而编码报时族 1 是编码族，而编码的种类编号是 3）；两个视频族都报时两者相同。D3D12 内部设备只建 `GPU` 族的队列，族 0 不随编号位移而变，那里不受影响。

编码族报一条队列：`queueFlags` 只有 `VK_QUEUE_VIDEO_ENCODE_BIT_KHR`（不带 `TRANSFER`），`queueCount` 1，`timestampValidBits` 0，`minImageTransferGranularity` 1×1×1，全局优先级只报中；`VkQueueFamilyVideoPropertiesKHR::videoCodecOperations` 按报出的编码格式给，`queryResultStatusSupport` 为真。

命令池与入口层按种类判断：解码族与编码族的池都分出视频命令缓冲的 `ops`；入口层按族的种类决定是否装视频记录，编码族的视频命令缓冲因此能录 `vkCmdEncodeVideoKHR`，3D 命令缓冲与解码命令缓冲的行为不变。

## 队列与执行

### 队列

一条视频编码队列由一个主上下文、一个影子上下文、两条组栅栏与一个工作线程组成，角色表是 `{MAIN, SHADOW_ENC}`，两个角色都在 VEPU580 的节点上。编码不使用内部 GPU 队列：码流由编码核直接写进应用的缓冲，反馈由工作线程在 CPU 上写，没有要在 Mali 一侧录制的拷贝或派发。提交的五步、段号、工作线程等待 `P` 与信号 `X`、拆除次序与解码相同：主上下文只排应用的等待与信号、段起点 `P`、段完成 `X`；工作线程 CPU 等 `P` 之后执行记录，结束时 CPU 信号 `X`，每段恰好一次。没有 VEPU580 的节点时编码族不报；仍要建编码队列时回 `VK_ERROR_INITIALIZATION_FAILED` 并写一行。

编码队列上没有要在 GPU 上写内存的命令，因此不设伴随段与第三条栅栏。VEPU580 的写表提交是 16408 字节的 `RKG_VID_SUB_ENC_PRIV`：16400 字节写表加 8 字节用户序号，格式号 H.264 为 `0x100`、H.265 为 `0x101`，单元号 3。`vkQueueSubmit` 的调用线程只排 GPU 次序并把任务入队，不调编码库、不做 CPU 等待。

### 一帧的十四步

工作线程执行一条 `ENCODE` 记录按十四步走，前一步不合格时后面的不做：

1. 录制时标为不合格的记录（不在编码范围、没有换算、换算拒绝、录制期的七种拒绝）→ 结果 ERROR，不改动会话；换算块缺失是内部不变式被破坏，单独一个原因桶。
2. 取会话锁。会话未初始化、记录的编码格式与会话不同、该格式的执行接点没装齐、有 DPB 槽的会话而这一帧没有 setup 槽（录制时已拒，执行一侧再核一次）、只编帧内的会话没有绑会话内存，五种都写一行并回 ERROR。
3. 核绑定：输入图像是编码输入布局、层号在界内（见"图像"一节的层号换算）、`codedOffset` 为 0、`codedExtent` 非 0 且不大于图像与会话；重建帧取自 setup 层（没有 setup 槽时取会话内存），必须是编码 DPB 图像、编码格式与会话相同、按本帧编码尺寸（见"编码尺寸"）计算出的重建帧合计放得进层距，且 setup 槽记下的 `codedExtent` 与本帧相同；参考帧同样，参考槽记下的 `codedExtent` 也必须与本帧相同（硬件不缩放参考）；码流缓冲已绑内存、`dstBufferOffset` 按 8 对齐、范围在缓冲之内。
4. 参考核对（见"参考核对"）：不过则写原因、结果 ERROR，参考状态不变。
5. 取地址：输入两平面、重建帧四块（或会话内存）、参考帧四块、码流起点 = 32 位视频地址加绑定偏移、层号乘层距、块偏移（码流再加 `dstBufferOffset`）。码流容量取 `dstBufferRange`：起点本身落在编码核的保留区（0xFFE00000 及以上）时拒绝，起点加容量越过上限时按越过处截短并写一行。
6. 码率帧开始：`DEFAULT` 回固定 QP 26、`DISABLED` 回应用的 `constantQp`、`CBR` 与 `VBR` 按模型给出帧 QP 与本帧决定。
7. 写表：`venc_h264_build_ext` 或 `venc_h265_build_ext` 写进工作线程持有的 16400 字节写表；拒绝时写库的原因短名、字段与取值，跳过码率模型并回 ERROR。
8. 取下一个用户序号写进私有数据，按 `SHADOW_ENC` 提交；失败时跳过码率模型并回 ERROR，设备丢失时置队列丢失。
9. CPU 等这一次提交，上限 2 秒（该值在旧预算时与内核的软件超时同值；现行内核每作业软件预算 1.2 s，会先收尾）。超时仍取一次结果并写一行。
10. 按用户序号经 `0xE0A` 取结果并核对出参；取不到或字段不符时跳过码率模型并回 ERROR。判定为失败（2）、且出参 `Status`（编码核 `0x02C` 的原值）含码流溢出位 bit4 时（不论别的失败位），回 `VK_QUERY_RESULT_STATUS_INSUFFICIENT_BITSTREAM_BUFFER_RANGE_KHR` 并跳过码率模型（见"码流溢出"）。其余不是"完成"的判定（0、不含溢出位的 2、3、4 与表外取值）都跳过码率模型并回 ERROR。
11. 结果判定（只对判定为"完成"的帧）：`OVERFLOW`（`0x402C` 的溢出位）与 `LENGTH_MAX` 回 `VK_QUERY_RESULT_STATUS_INSUFFICIENT_BITSTREAM_BUFFER_RANGE_KHR`，其余拒绝回 ERROR；两种都跳过码率模型。H.264 的 SPS 是 POC 类型 2 时接着改写片头（见"POC 类型 2 的片头改写"）：改写后装不下码流范围回 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE`，码流缓冲映射不到 CPU 或改写被拒回 ERROR，都跳过码率模型；通过时字节数与码率位数取改写之后的。
12. 码率：`CBR`、`VBR` 时判超标重编，判定回 1 才回第 7 步，最多两遍；回 0 与负值都不重编。最后一遍通过之后调帧结束一次。
13. 推进参考状态，把偏移 0、字节数、覆盖位与状态写进记录的执行上下文（编码反馈查询从这里取）。
14. 每帧一行详细日志：会话、用户序号、帧类型、字节数、平均 QP、判定。

### 锁与线程

会话锁在编码一帧的第 2 步取，在成功与失败的出口各放一次；`CONTROL` 的 `RESET` 与码率部分各取放一次，两者不嵌套。编码库的四个接点（参考核对、写表、结果判定、参考推进）与码率模型的四个接点都只许工作线程调，非工作线程调用回 `-EINVAL` 并写一行。录制线程只读参数对象与记录，不写会话状态。

### 用户序号

用户序号是进程内一个 64 位单调计数，从 1 起，一帧一个，重编的每一遍各取一个；0 表示"不取结果"，`0xE0A` 不受理序号 0，因此提交之前一定写进私有数据。内核的结果环每个编码上下文 16 项，每帧提交之后立即取，不会被覆盖。计数取 64 位而不取 32 位：32 位绕回 0 之后内核会把提交当成"不取结果"。

### 超时与重编

CPU 等超时不是失败：内核在软件超时收尾时会往结果环补一项，判定为"完成"时按成功帧结束——那一帧确实编完、位数已经花掉，当成失败帧跳过会让码率模型的位数与实际不符。判定为超时、失败一类才跳过码率模型。

重编的第二遍另取用户序号，码流起点与重建帧不变，帧 QP 用重编判定就地更新后的值；第二遍不再调帧开始（再调会清掉"已重编"标志并重算 QP），帧结束只对最后成功的一遍调一次。

### 码流溢出

码流范围装不下一帧时，编码核置 `0x02C` 的 bit4（码流溢出）并停下，不置完成位 bit0（开发板实测：码流范围 4096 字节的 1080p IDR，`0x02C` = `0x00000010`）。内核按失败上报这一帧：结果的判定为 2，失败位是 `Status` 与错误掩码 `0x3F0`（bit4～bit9：码流溢出、总线写满、写总线错、读总线错、看门狗、链表错）相与，内核日志写一行 E（`venc status bit 4 (stream overflow) set` 或 `venc job … failed (fail) … fail bits 0x00000010`）。内核把溢出归为失败、不照厂商的做法移动写指针续编，结局分类写在内核与用户态的结果契约里，用户态不要求内核改分类。

用户态在第 10 步从 `Status` 区分这一种：判定为 2 且 bit4 置起时回 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE`，与第 11 步 `OVERFLOW` 的结局相同（那一支是编码核置完成位、同时 `0x402C` 的 bit0 置位）。`Status` 带完成位 bit0 或别的失败位都不影响这一判定，例如 `0x11`（完成位加溢出位）与 `0x30`（溢出加总线写满）都回 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE`；判定为 2 而不含 bit4 时（例如 `0x20`，只有总线写满）回 ERROR。判定为超时（3，看门狗）的帧不按这一条判定，照旧回 ERROR。两种结局都跳过码率模型、不调结果判定与帧结束、不推进参考状态。

依据：本驱动对编码 profile 声明 `VK_VIDEO_ENCODE_CAPABILITY_INSUFFICIENT_BITSTREAM_BUFFER_RANGE_DETECTION_BIT_KHR`。规范对这一位的说明是："applications must: not assume that a different negative query result status code indicating an unsuccessful completion of a video encode operation is not the result of an insufficient bitstream buffer condition unless this encode capability flag is supported" `[参考: ext-src/vulkan-docs/chapters/video/encode.adoc:345-369]`。即声明了这一位，应用就可以认定 ERROR 一类的负值结局不是码流范围不够造成的；`INSUFFICIENT_BITSTREAM_BUFFER_RANGE` 的定义是"did not complete successfully due to the destination video bitstream buffer range not being sufficiently large" `[参考: ext-src/vulkan-docs/chapters/queries.adoc:1601-1604]`。溢出位置起说明码流范围已经不够，此时回 ERROR 会让应用作出错误的认定，因此只要溢出位置起就回 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE`。

溢出之后的下一帧在用户态正常提交：第 10 步失败的一帧不改动编码库的序列状态与会话的参考状态，下一帧 IDR 的写表与第一帧相同。

内核一侧的时序：编码核判为失败（溢出与别的错误位）或硬件超时（看门狗）的一帧，内核在中断的 DPC 里先读结果、再做一次编码核的软复位，之后才上报这一帧的完成并启动下一个作业；软复位成功时不排复位工作项，也不置"复位待处理"。因此用户态在这一帧的栅栏完成之后立即提交的下一帧正常执行，不会被当成复位期间的提交按失败结束。软复位等不到安全清除时，内核退回复位工作项（含 CRU 复位），那时紧随其后的一帧仍会回 `-1`、0 字节。时序与判定见[超时与单引擎复位](../../engine/engine-reset/design.md)的"失败作业的同步软复位"。

### `CONTROL` 与 `BEGIN_CODING`

- `RESET`：把码率状态置回 `DEFAULT` 与固定 QP 26、清空参考状态、置"已初始化"位。
- `ENCODE_RATE_CONTROL`：记录里只存应用给的那一段码率状态；执行时按会话的 `maxCodedExtent` 重算一份配置交给码率模块。录制时已被拒的记录不改会话状态，只写一行原因（字段、取值与库的原因码）。
- `ENCODE_QUALITY_LEVEL`：只有 0 级，记录里存下级别；级别不在能力界内或没有带结构时写一行、不改记录。
- `BEGIN_CODING` 里的码率信息只作核对：规范要求它与当前状态一致，驱动不改状态；录制线程没有会话状态的副本，因此与"本命令缓冲上一次记下的期望"比较，不一致写一行，不拒绝。不带该结构时按规范隐含空结构（`DEFAULT`），驱动有意不核对这个隐含值。

## 图像

编码输入图像（`VIDEO_ENCODE_SRC`）与解码输出图像同一布局：行距按 256 字节取整、对齐高度按 64 行取整、色度接在亮度之后、层按 4096 字节取整。解码输出因此可以直接作编码输入。视频格式查询对编码输入报 `G8_B8R8_2PLANE_420_UNORM`，tiling 报 `OPTIMAL`，`imageCreateFlags` 含 `MUTABLE_FORMAT`、`EXTENDED_USAGE`、`VIDEO_PROFILE_INDEPENDENT`，用途含编码输入与取样、拷贝；用途同时含解码位与编码位时按两边的格式求交（布局相同）。

格式特性与视频格式查询一致：视频格式查询报出的格式，`vkGetPhysicalDeviceFormatProperties2` 的最优与线性 tiling 特性都带上所报用途对应的视频位 [参考: ext-src/vulkan-docs/chapters/videocoding.adoc:1089-1108]（用途与特性位的对应见 [参考: ext-src/vulkan-docs/chapters/formats.adoc:4283-4305]）。报出任一编码格式时，`G8_B8R8_2PLANE_420_UNORM` 带 `VIDEO_ENCODE_INPUT` 与 `VIDEO_ENCODE_DPB`；报出任一解码格式时它另带 `VIDEO_DECODE_OUTPUT` 与 `VIDEO_DECODE_DPB`；`G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16` 在报出 H.264 以外的任一解码格式时带解码两位（H.264 只收 8 位）。DRM 修饰符一栏不带视频位：显式修饰符建视频图像会被拒绝。FFmpeg 的 `hwcontext_vulkan` 只在最优 tiling 特性含 `VIDEO_ENCODE_INPUT` 时给帧池图像加 `VIDEO_ENCODE_SRC` 用途 [参考: ext-src/ffmpeg-libavutil/libavutil/hwcontext_vulkan.c:3346-3350]，而编码器给每个输入帧建视图时总带 `VIDEO_ENCODE_SRC` [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode.c:92-96]；不报这一位时视图用途超出图像用途。

视图用途超出图像用途（`VkImageViewUsageCreateInfo::usage` 含图像用途之外的位，`VUID-VkImageViewCreateInfo-pNext-02662`）属于应用的错误。公共层 `vk_image_view_init` 对此只有 `assert`，发布包的 `assert` 生效，会以 0xC0000409 结束应用进程；`vkCreateImageView` 因此先核一遍（图像用途按公共层的同一算法取：展开视图的 aspect，深度模板按 `stencilUsage` 的规则），超出时写一行原因（图像、请求的用途、图像用途与超出的位，同一原因只写第一次）并回 `VK_ERROR_VALIDATION_FAILED`。规范允许任何返回 `VkResult` 的命令在发现违反有效用法时返回这个错误码 [参考: ext-src/vulkan-docs/chapters/fundamentals.adoc:1541-1542]。驱动内部建的视图不核（公共层同样不核）。

编码 DPB 图像（`VIDEO_ENCODE_DPB`）每层是一份重建帧，不按 NV12 排。每层依次是四块：

| 块 | 偏移 | 大小 |
|---|---|---|
| FBC 头 | 0 | 编码库按宽高与行距给出 |
| FBC 体 | 头的大小（体紧跟头，不留空隙） | 同上 |
| 缩略帧 | 体末尾按 4 KiB 取整 | 同上 |
| 同位运动矢量 | 缩略帧末尾按 4 KiB 取整（H.264 为 0） | H.265 才有 |

一份重建帧的合计按 4 KiB 补齐；层距是合计按 64 KiB 取整；图像大小是层距乘 `arrayLayers`。行距按宽取 16 的倍数（编码库的行距规则）。1920×1080 的合计：H.264 3,362,816 字节、H.265 3,551,232 字节。

建 DPB 图像只收二维、1 级 mip、单采样、宽高为偶数且在后编码库的配置界内、用途恰为 `VIDEO_ENCODE_DPB`、`pNext` 的 profile 列表恰有一个编码 profile、格式是两种 4:2:0 视频格式之一、层数不为 0。tiling 线性与最优都按这一份布局排；显式修饰符被拒（那是应用自己的平面偏移与层距）。DPB 图像不报 `VIDEO_PROFILE_INDEPENDENT`：规范禁止带这一位的图像同时有 `ENCODE_DPB` 用途。`vkGetImageSubresourceLayout` 对它回全 0 并写一行：每层是驱动自己的块布局，没有按平面的行距可报。

图像资源的层号按规范相对于图像视图的子资源范围：`VkVideoPictureResourceInfoKHR::baseArrayLayer` 是视图里的层号，必须小于视图的 `layerCount` [参考: ext-src/vulkan-docs/chapters/videocoding.adoc:65-68] [参考: ext-src/vulkan-docs/chapters/videocoding.adoc:102-104]。执行一侧取图像里的层号 = 视图的起始层 + `baseArrayLayer`；`baseArrayLayer` 不小于视图的 `layerCount`，或换算出的层号不在图像的层数之内时拒绝这一帧，原因行写 `baseArrayLayer` 的取值与视图的起始层、`layerCount` 和图像的层数。多层 DPB 图像每个槽一个单层视图（起始层各不相同、`baseArrayLayer` 都是 0）时，各槽因此落在各自的层上。解码一侧用同一个函数（`panvk_video_cmd.h` 的 `panvk_video_cmd_picture_layer`）。

一帧一片：DPB 的一层装这一帧的重建帧，片 NAL 写进码流缓冲。帧的 `codedExtent` 小于图像时按 `codedExtent` 重算四块偏移，合计不大于层距；setup 槽与参考槽记下的 `codedExtent` 必须与本帧相同，否则一层装不下本帧的块。

会话内存只在 `maxDpbSlots` 为 0 的会话（只编帧内）报一项绑定：索引 0，大小是 `maxCodedExtent` 的一份重建帧合计，按 65536 对齐，`memoryTypeBits` 报全部位。其余会话报 0 项：有 DPB 槽的会话每帧都要给重建帧的去处，驱动不需要另绑一块。绑定时只记下内存对象、偏移与大小，32 位地址在执行时经解码一侧的内存映射懒建。

## 会话与参数集覆盖

### 会话

编码会话在 `struct panvk_video_session` 之后另分配一块编码状态，由 `session->enc` 指向：编码格式、会话锁、"已初始化"位、码率状态、参考状态、只编帧内时的会话内存绑定。`node_home` 与 `node_job` 在编码会话里填主上下文一侧；执行一帧的提交角色固定用 `SHADOW_ENC`，不看这两个字段。

建会话的核对次序即判定次序，第一处不过写一行并回该处的返回码：

| 次序 | 核对 | 不通过时 |
|---|---|---|
| 1 | profile 受理 | 各条的 profile 错误码 |
| 2 | `pStdHeaderVersion` 的名字与版本与能力相同 | `VK_ERROR_VIDEO_STD_VERSION_NOT_SUPPORTED_KHR` |
| 3 | `maxCodedExtent` 在能力界内、宽高为偶数 | 界外 `VK_ERROR_INITIALIZATION_FAILED`，奇数 `VK_ERROR_VIDEO_PROFILE_FORMAT_NOT_SUPPORTED_KHR` |
| 4 | `maxDpbSlots` 不大于 16、`maxActiveReferencePictures` 不大于 1，且两者同为 0 或同为非 0 | `VK_ERROR_INITIALIZATION_FAILED` |
| 5 | 两个图像格式都是 `G8_B8R8_2PLANE_420_UNORM` | `VK_ERROR_VIDEO_PROFILE_FORMAT_NOT_SUPPORTED_KHR` |
| 6 | `flags` 不含量化图两位、`pNext` 的帧内刷新模式为 `NONE` | `VK_ERROR_FEATURE_NOT_PRESENT` |
| 7 | `useMaxLevelIdc` 为真时 `maxLevelIdc` 不大于能力 | `VK_ERROR_INVALID_VIDEO_STD_PARAMETERS_KHR` |

拆会话：应用保证没有在途使用；持会话对象的锁，持编码锁放掉码率与参考状态，再放编码状态并 `vk_video_session_finish`。会话内存由应用释放，会话只丢掉记下的引用，不解映射。

### 参数集的覆盖与取回

参数对象用驱动的外层结构建：首成员是运行时的 `vk_video_session_parameters`，其后是各参数集种类的"改过"位图与"已写全文日志"的位图。位图的编号域按规范：H.264 的 SPS 0 到 31、PPS 0 到 255；H.265 的 VPS 与 SPS 0 到 15、PPS 0 到 63。建立之后与每次更新之后遍历对象里的全部参数集做一次覆盖；某一编号第一次被改时置位，此后重做覆盖找不出改动、位保持。以另一个参数对象作模板时模板的位图一并复制，否则"改过"这一事实会丢。

覆盖的依据有两类：编码库自写参数集时的取值（`venc_h264_ps.c`、`venc_h265_ps.c`），与外部参数集入口收下的字段（`VENC_H264_EXT_PS`、`VENC_H265_EXT_PS`）。外部入口收下的字段照应用的值用，不覆盖；与片头、片数据有关的字段一律取库的值。逐字段的清单与取值见 [reference.md](reference.md) 的覆盖表。

不改的字段：`profile_idc`、`level_idc`、`chroma_format_idc`、VUI 各项、裁剪窗、参数集编号，以及外部入口收下的量化相关项。`videoMaintenance2` 打开时规范禁止覆盖的字段在这张表里一项也没有；单测核对这些字段在覆盖前后逐项相同。profile 或 level 为枚举的"未定"取值时不改字段，只写一行原因。H.264 的隔行 SPS 在建立与更新时拒绝（`VK_ERROR_INVALID_VIDEO_STD_PARAMETERS_KHR`）：只把 `frame_mbs_only_flag` 改成 1 会写出高度减半、裁剪窗按错的单位算的码流。

取回：`vkGetEncodedVideoSessionParametersKHR` 经运行时的 `vk_video_find_h26x_enc_std_*` 取改过的结构，依次调 `vk_video_encode_h264_sps`、`_pps`（或 H.265 的 VPS、SPS、PPS）写出码流。`hasStdSPSOverrides` 等取该编号的位，`hasOverrides` 取几项的或。取回分两遍（先查长度再写出）：单遍无法区分"恰好写满"与"被截断"，H.265 三段拼接时还会把不足的容量判成成功并写出截断的 PPS。第一遍不给缓冲，走运行时的内部缓冲——它以 `VL_BITSTREAM_MAX_BUFFER`（256 字节）起步、装不下就加长，因此报出的就是真实长度，带大 VUI 或 HRD 的合法 SPS 超过 256 字节也不截断；第二遍按这个长度写用户缓冲，某一段写出的字节数与第一遍不符时回 `VK_ERROR_UNKNOWN` 并写一行原因，不把截断的码流当成成功交出（两遍按真实长度写，不截断）。编号不在对象里、对象为空、`pDataSize` 为空、编码操作不是 H.264 与 H.265 时回 `VK_ERROR_UNKNOWN`。

### 编码尺寸

编码核编的图像尺寸取 SPS：H.264 是 `pic_width_in_mbs_minus1`、`pic_height_in_map_units_minus1` 推出的宏块数（换算核它等于 `codedExtent` 按 16 取整，裁剪窗等于差值的一半），H.265 是 `pic_width_in_luma_samples` × `pic_height_in_luma_samples`。H.265 的 SPS 尺寸可以比 `codedExtent` 大：7.4.3.2.1 要求它是 MinCbSizeY 的整数倍，多出的行列由一致性窗口裁掉；FFmpeg 按编码输入粒度 64 把 1920×1080 写成 1920×1088 加下边 4 的裁剪窗 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode.c:1053-1057] [参考: ext-src/ffmpeg-libavcodec/libavcodec/hw_base_encode_h265.c:177-189]，RADV 同样按 SPS 尺寸编、把差值当作 padding [参考: ext-src/mesa-main/src/amd/vulkan/radv_video_enc.c:536-572]。

录制时按 `panvk_video_enc_h265_coded_size` 判（判据在 `panvk_video_enc_rules.h`，次序即判定次序）：宽高是 MinCbSizeY 的整数倍；一致性窗口的左、上偏移为 0（编码核从平面起点读）；裁掉右、下两边之后等于 `codedExtent`；SPS 尺寸不超过 `codedExtent` 取到 `pictureAccessGranularity`（64）的整数倍——编码访问的图像范围只到这里 [参考: ext-src/vulkan-docs/chapters/video/h265_encode.adoc:192-221]。通过时 SPS 尺寸记进换算块头的 `enc_width`、`enc_height`，交编码库作编码宽高并算重建帧布局。重建帧按 64×64 的 CTU 计块，SPS 尺寸不超过 `codedExtent` 取到 64 时块数与按 `codedExtent` 建的 DPB 图像相同，层距装得下；输入图像的对齐高度按 64 取整，多读的行也在图像之内。

### H.265 的 profile

交给编码库的 profile（`VENC_H265_EXT_PS.Profile`）取会话的 profile，即建会话时 `VkVideoEncodeH265ProfileInfoKHR` 的 `stdProfileIdc`。会话建立时已按"能力与门槛"一节只收 Main，因此编码库得到的一定是 1；编码库的布局只收 1（`venc_h265_layout` 的 `VENC_H265_CFG_REJ_PROFILE`）。

SPS 的 `general_profile_idc` 由应用写进它自己的码流，录制时只核它不与会话矛盾：

- 是一种已定义的 profile（`StdVideoH265ProfileIdc` 的 Main、Main 10、Main Still Picture、Format Range Extensions、SCC Extensions）而不是会话的那一种时，录制即拒，原因写 `general_profile_idc` 的取值与会话的 `stdProfileIdc`。
- 是 0 或表外的取值时按会话的 profile 编。这两类取值不表示任何 profile。表外的取值包括 `STD_VIDEO_H265_PROFILE_IDC_INVALID`（`0x7FFFFFFF`）：FFmpeg 的 `ff_vk_h265_profile_to_vk` 遇到 Main、Main 10、Format Range Extensions 以外的 profile 时交这个值 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_video.c:274-282]。应用没给 `pProfileTierLevel` 的 SPS 在运行时深拷贝之后得到一份全 0 的 `profile_tier_level`，指针却不为空（`src/vulkan/runtime/vk_video.c` 的 `copy_or_zero_init`）。

FFmpeg 的 `hevc_vulkan` 把 `general_profile_idc` 填成 `ff_vk_h265_profile_to_vk(Main)`，即 `STD_VIDEO_H265_PROFILE_IDC_MAIN` [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode_h265.c:923-933] [参考: ext-src/ffmpeg-libavcodec/libavcodec/hw_base_encode_h265.c:82]。只按 SPS 取 profile 时，取到 0 的一帧要到执行时写表才按 `LAYOUT` 被拒，后面的 P 帧因会话没有参考帧而全部被拒（排障见 [troubleshooting.md](troubleshooting.md)）。

### POC 类型 2 的片头改写

硬件只按 POC 类型 0 写 H.264 片头（`0x3B4` 没有 POC 类型字段），片头里有 `pic_order_cnt_lsb`。SPS 是类型 2 时不覆盖它：FFmpeg 只取回 PPS 的覆盖，SPS 照自己的写进码流 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode_h264.c:1053-1083]，片头若按类型 0 写，解码端按类型 2 读片头就会把 POC 低位读成 `slice_qp_delta` 等后续字段（开发板上软件解码报 `QP 4294966803 out of range`、`cabac_init_idc 15 overflow`）。RADV 也不覆盖 H.264 的 SPS [参考: ext-src/mesa-main/src/amd/vulkan/radv_video_enc.c:3569-3577]。

做法：换算给编码库 `PocType` 2 与库的 `Log2MaxPocLsbMinus4` 12（POC 低位宽 16 位，只定硬件过渡片头的位宽），并置换算块头的 `slice_rewrite`。结果判定通过之后，工作线程把码流缓冲整块映射到 CPU（`pan_kmod_bo_mmap`，与 `vkMapMemory` 的映射互不占用），经 `h264_rewrite` 调 vcore 的 `vcore_enc_h264_poc2`（内部调编码库的 `venc_h264_slice_poc2`，与 D3D12 共用，见[视频前端公共层的设计](../../d3d11-video/core/design.md)的"编码的码率状态与 POC 类型 2 改写"）：读回片头、去掉 `pic_order_cnt_lsb`、片数据按去掉的位数移动。执行一段（`enc_slice_rewrite`）按 `vcore_enc_h264_poc2_host_bytes` 分配主机工作区，vcore 在改写前先把本帧码流从映射整段拷进工作区（主机可见类型报的是写合并、不经缓存，逐位读映射一帧要数十毫秒以上；应用若把码流缓冲放进可缓存的内存类型（本平台新增的 `0xf`，见[设备与显存的设计](../../../vulkan/device-memory/memory/design.md)），映射可缓存，这里照旧先拷一份，判据与结果不变，而改写在持会话锁的工作线程里做），改写读工作区里的副本、写工作区的后段，通过后整段拷回码流起点。这是 MPP 的 `h264e_vepu_stream_amend_proc` 与 D3D12 一侧的同一做法。工作区是原长加上界 `min(码流容量, 原长 + 原长 / 2 + 16)`：改写不会让 RBSP 变长，重新转义时每个防竞争字节前至少有两个零字节。改写后装不下码流范围回 `INSUFFICIENT_BITSTREAM_BUFFER_RANGE`；反馈字节数与码率位数取改写之后的。类型 1 的片头另有 `delta_pic_order_cnt`，外部参数集入口不收，仍覆盖为类型 0。

## 码率

`DISABLED` 取每帧的 `constantQp`（0 到 51 之外拒绝），不进编码库的模型；`DEFAULT` 取固定 QP 26（编码库的缺省 QP），I 与 P 同值，也不进模型；`CBR` 取 `VENC_RC_MODE_CBR`；`VBR` 取 `VENC_RC_MODE_PEAK_VBR`。换算取目标码率与峰值码率、帧率的分子与分母、`GopLen`；`QpInit` 取自动；`QpMinI`、`QpMinP`、`QpMaxI`、`QpMaxP` 在应用带 `useMinQp`、`useMaxQp` 时取 I 与 P 两项，不带时取库的缺省范围 10 到 51；`QpDeltaIp` 取 2；`virtualBufferSizeInMs` 只在库的低延迟模式用，本模块两种模式不用，只记一行。换算最后调 `venc_rc_check_config`，拒绝时报脚本第 8 节的原因（码率、峰值、帧率）。

码率状态是会话状态：`CONTROL` 记录带 `ENCODE_RATE_CONTROL` 时由工作线程按序执行，`CBR`、`VBR` 在这里写模型（原先有模型时 `venc_rc_reinit`，否则 `venc_rc_init`），失败时整份回退到原状态并写一行；`RESET` 回到 `DEFAULT`。码率状态里有 vcore 编码公共层的 `struct vcore_enc_rc`（模型状态）与 `struct vcore_enc_rc_frame`（本帧的进度），按字节容量内嵌在会话状态里，会话对象一次分配、拆会话只清那一块；模型与本帧进度的推进（init/reinit、帧开始、重编最多一次、帧结束、丢帧）在 vcore 的 `vcore_encode`，本模块负责换算、线程判定、日志与整份回退。

改码率（会话已在编码时再录一段带 `ENCODE_RATE_CONTROL` 的 `CONTROL`）：

- 在原有模型上重建帧级模型：`venc_rc_reinit` 按新的配置重填窗口与水位、置首帧标记，只保留 I 帧附加修正（会话原先没有模型时调 `venc_rc_init`，修正从 0 起），下一帧按"首帧"一支取 QP（I 帧按目标位数查表，P 帧按重建后的定点 QP）。规范允许这样做：这一段 `CONTROL` 替换会话的全部码率配置，并可以把码率状态复位到初值 [参考: ext-src\vulkan-docs\chapters\video\encode.adoc:3063-3071]。
- 与 MPP 相同：MPP 在目标、上限、下限码率任一变化时记 `RC_CHANGE_BPS` 并标"码率配置已改" [参考: ext-src\rockchip-mpp\mpp\codec\mpp_enc_impl.c:798-820]，下一帧 `rc_update_usr_cfg` 调模型的 `init` [参考: ext-src\rockchip-mpp\mpp\codec\rc\rc.c:105-120]，`rc_model_v2_init` → `bits_model_init` 置 `first_frm_flg`、按新码率重填窗口，上下文不整块清零，`next_i_ratio` 带到重建之后 [参考: ext-src\rockchip-mpp\mpp\codec\rc\rc_model_v2.c:1180-1283][参考: ext-src\rockchip-mpp\mpp\codec\rc\rc_model_v2.c:1436-1450]。
- 不强制 IDR：MPP 只在码率模式、帧率与 GOP 变化时重发参数集（`enc_set_resend_hdr`），改码率不在其中 [参考: ext-src\rockchip-mpp\mpp\codec\mpp_enc_impl.c:815-816]；本驱动的帧类型完全由应用给出。
- 重建之后第一个 GOP 的码率低于新目标是模型的收敛过程，不是缺陷。按开发板逐帧字节以参考模型重放（4→2 Mbit/s、GOP 30、1080p）：重建时 I 帧窗口按稳态预填 I 帧占 10 份，第一个 I 帧的实际位数又高于目标，此后 P 帧的目标按 I 帧与 P 帧窗口之比分配，30 帧的目标之和只有新码率的 93% 左右；P 帧的实际位数再低于目标，第一个 GOP 的实测约 −11%。重放的帧 QP 与开发板的平均 QP 相差不超过 2，所走的首帧一支、I 帧附加修正、CBR 修正量四项与水位逐段与 MPP 相同。码率判据因此按 `rate-control/testing.md` 的口径（每段 270 帧）统计，第一个 GOP 只记录（见 [testing.md](testing.md) 的 `-rc`）。

每帧：帧开始给出帧 QP 与本帧决定；帧结束把结果位数加上 `precedingExternallyEncodedBytes` 乘 8 传给库。单帧超标重编最多两遍，判据在 `venc_rc_reencode`；重编的第二遍不调帧开始，帧结束只对最后成功的一遍调一次。失败的帧（提交失败、等待失败、取结果失败、结果判定失败、写表被拒）调跳过，不进码率模型：帧结束与跳过的次序固定，下一帧的决定与"那一帧不存在"相同。

## 参考核对

硬件不写参考列表重排与长期参考，解码端按缺省列表取参考。驱动在会话里记参考状态，逐帧核应用选的参考是否正是解码端缺省列表取到的那一项。

核对之前，录制时的换算先核 setup 槽的有无：会话的 `maxDpbSlots` 不为 0 时每帧都要给 setup 槽，不作参考的帧也给（VUID-vkCmdEncodeVideoKHR-pEncodeInfo-08377；这个槽只在按格式语义请求了参考帧建立时才被激活，不作参考时槽里的内容在编码之后未定义）[参考: ext-src/vulkan-docs/chapters/video/encode.adoc:857-874]，且 setup 槽要带图像资源；不合格时记录标为不合格，原因写 VUID 与会话的 `maxDpbSlots`。再核槽号：setup 槽与每个参考槽的 `slotIndex` 都要在会话的 `[0, maxDpbSlots)` 之内（VUID-vkCmdEncodeVideoKHR-pEncodeInfo-08213、VUID-vkCmdEncodeVideoKHR-slotIndex-08217）[参考: ext-src/vulkan-docs/chapters/video/encode.adoc:1173-1177] [参考: ext-src/vulkan-docs/chapters/video/encode.adoc:1191-1195]，不在时记录标为不合格，原因写字段（`pSetupReferenceSlot->slotIndex` 或 `pReferenceSlots[i].slotIndex`）、取值与范围。判定与解码各格式的换算共用 `panvk_video_cmd_slot_in_range`。

H.264 的参考状态是"最近一个参考帧"三项：槽号、`PicOrderCnt`、`FrameNum`。P 帧要求：

- `referenceSlotCount` 为 1，参考槽带 `StdVideoEncodeH264ReferenceInfo`；
- 参考信息的槽号、POC、`frame_num` 都等于会话记下的三项；
- `num_ref_idx_l0_active_minus1` 为 0；
- `pRefLists->RefPicList0[0]` 等于参考槽号。

IDR 不许带参考槽。参考状态只在第 13 步推进，且只对真正通过的一帧；IDR 的清空也在那里（先清后按 setup 槽写入）。不作参考的帧不改状态。清空不放核对一步：核对通过之后还有写表、提交、等待与结果判定，提前清空会让下一帧合法的 P 被误拒。

H.265 的参考状态是解码端 DPB 的两项（本帧的参考、本帧作参考时），每项是槽号与 POC。P 帧要求：

- 参考槽的 `(槽号, POC)` 落在两项之一；
- `num_ref_idx_l0_active_minus1` 为 0；
- `RefPicList0[0]` 等于参考槽号。

H.265 没有 `frame_num`，状态里记 0 不比。IDR 同样不许带参考槽，清空与写入也在第 13 步。硬件在片头按 `Poc - RefPoc - 1` 写短期参考集（按 POC 显式命名），解码端因此能取到两项中的任一项。

参考核对不过的帧不提交、查询写 ERROR、参考状态不变；原因写进一行（`referenceState`、`pSetupReferenceSlot`、`num_ref_idx_l0_active_minus1`、`RefPicList0[0]`、`referenceSlotIndex`、`referencePicOrderCnt`、`referenceFrameNum` 之一）。

## 反馈

编码反馈查询报三项：`BITSTREAM_BUFFER_OFFSET`、`BITSTREAM_BYTES_WRITTEN`、`BITSTREAM_HAS_OVERRIDES`。

- 偏移恒为 0：码流从 `dstBufferOffset` 起写，参数集由应用写在它之前，不属于本次写出的范围。
- 字节数是 `venc_h264_finish_ext` 或 `venc_h265_finish_ext` 给出的片 NAL 字节数（一帧一片）；`precedingExternallyEncodedBytes` 不改变它。
- 覆盖位是参数集"改过"位与片头比较的或：参数集被驱动改过、或应用的片头字段与硬件写的取值不同，这一位就置。片头比较只看硬件确实有自己写法的那几项（H.264 的参考列表覆盖标志与 `cabac_init_idc`；H.265 的参考列表覆盖标志、`slice_temporal_mvp_enabled_flag`、`short_term_ref_pic_set_sps_flag`、`collocated_from_l0_flag`、`MaxNumMergeCand`）。
- 状态：完成写 `VK_QUERY_RESULT_STATUS_COMPLETE_KHR`；硬件溢出或长度越界写 `VK_QUERY_RESULT_STATUS_INSUFFICIENT_BITSTREAM_BUFFER_RANGE_KHR`；其余失败写 `VK_QUERY_RESULT_STATUS_ERROR_KHR`。状态不是完成时三个反馈值写 0（规范对失败时的取值未定义，写 0 便于诊断）。

池子在建立时用 `VkQueryPoolVideoEncodeFeedbackCreateInfoKHR::encodeFeedbackFlags` 选启用的值；不支持的位按不存在处理并写一行，`flags` 为 0 是合法用法（"零位或多位"的掩码）。每条查询按启用的反馈位存 `feedback_count` 个 64 位报告（偏移、字节数、覆盖位，从低位到高位紧排；0 位时报告数为 0、跨度仍非 0 以保住地址与步长，`pool->mem` 仍每查询占 1 个占位报告、读写都不访问它），结果状态另存一条报告（`status_mem`），另有一个可用标志（`available_mem`）；读取时按启用的位从低到高依次取值，带 `WITH_STATUS` 时在值之后接状态字，值宽按 `VK_QUERY_RESULT_64_BIT` 取 32 或 64 位。`feedback_count` 是取值个数（可为 0），`query_stride` 是逐条查询的跨度，两者分开算：0 位池子仍要保住非 0 的跨度。

主机读取（`vkGetQueryPoolResults`）的写法：

- 第 `i` 条查询的结果从 `pData + i × stride` 起写；`stride` 由应用给出，小于一条结果的字节数时规范说写入的值未定义，驱动不另做补救。
- 值与状态同宽：带 `VK_QUERY_RESULT_64_BIT` 写 64 位，否则 32 位。状态按有符号数写，ERROR 在 32 位下是 `0xFFFFFFFF`，在 64 位下符号扩展。
- 带 `WITH_STATUS` 时状态写在启用的反馈值之后；结果状态查询没有结果值，状态写在第 0 个槽。
- 查询不可用、不带 `WAIT` 与 `PARTIAL` 时，反馈值不写，命令回 `VK_NOT_READY`；状态仍然写，值为 `VK_QUERY_RESULT_STATUS_NOT_READY_KHR`（0），位置仍在启用的反馈值之后（第 `feedback_count` 个槽），各条查询按 `stride` 定位、互不错位。这符合规范：状态 "written directly after the results of each query"，"A value of zero indicates that the results are not yet available" [参考: ext-src/vulkan-docs/chapters/queries.adoc:1356-1360]。不可用时状态的位置与上游 RADV、ANV 不同：它们不写结果时把状态写在 0 号槽 [参考: ext-src/mesa-main/src/amd/vulkan/radv_query.c:2328-2349] [参考: ext-src/mesa-main/src/intel/vulkan/genX_query.c:1002-1028]。带 `PARTIAL` 时反馈值与状态都写 0。
- 可用标志由工作线程在报告写完之后以带 release 语义的原子写置位，主机读取以带 acquire 语义的原子读读它，读到可用时报告已是最终值。
- 带 `WAIT` 时逐条等可用标志，不设上限，直到可用或设备丢失：视频查询由工作线程写，积压的段、码率重编与等分页的 CPU 等待都可以让一条查询超过 2 秒才可用，规范对 `WAIT` 没有规定超时 [参考: ext-src/vulkan-docs/chapters/queries.adoc:1419-1442]。等待前 1 毫秒每次检查之间让出处理器，之后每次睡 1 毫秒；等满 2 秒仍不可用时写一行 `query %u is still unavailable after %u ms of a VK_QUERY_RESULT_WAIT_BIT read`（池、类型与查询号，进程里只写第一次），仍然继续等。工作线程对每条视频命令都写出结果（失败写 ERROR，硬件等待超时由执行一侧判失败），已提交的查询一定会变为可用。3D 查询仍按 2 秒上限置设备丢失。

FFmpeg 的 Vulkan 编码器按 32 位、带 `WITH_STATUS`、不带 `WAIT` 读一条查询，`dataSize` 与 `stride` 都是 12（两个反馈值加状态，各 4 字节）：池子的 `query_64bit` 从不置位，`ff_vk_exec_get_query` 只加 `WITH_STATUS` [参考: ext-src/ffmpeg-libavutil/libavutil/vulkan.c:487-503] [参考: ext-src/ffmpeg-libavutil/libavutil/vulkan.c:602-628] [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode.c:987-989]。读之前 FFmpeg 不等栅栏（提交时不带栅栏），而是用 `vkWaitSemaphores` 无限期等执行上下文自己的时间线信号量到本次提交的值 [参考: ext-src/ffmpeg-libavutil/libavutil/vulkan.c:653-666] [参考: ext-src/ffmpeg-libavutil/libavutil/vulkan.c:991-1030]；取 `query_data[0]` 为偏移、`[1]` 为字节数、`[2]` 为状态，读回 `VK_NOT_READY` 或状态不是完成时报错返回，不断言 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode.c:515-535]。视频队列的工作线程写完查询之后才信号段尾的 X，应用的信号量信号排在主上下文"等 X"之后，因此信号量到点时查询已可用，这一读法取得的是最终值。

3D 队列上的 `vkCmdCopyQueryPoolResults` 与主机读取同源：按 `feedback_count` 搬值，带 `WITH_STATUS` 时另搬状态字。编码队列上的结果状态查询与解码同款：`BEGIN_QUERY` 与 `END_QUERY` 之间任一帧 ERROR 则整条 ERROR，没有编码帧时为 COMPLETE；内联查询只写一个（一条编码命令只发出一个操作）。

## 限制

- 只编 IDR 与 P 帧，一帧一片，一个参考。不支持非 IDR 的 I 帧（H.264 的 I 片、H.265 的 CRA 与非 IRAP 的 I 帧）、B 帧、多参考、长期参考、多片、帧内刷新、量化图与 AV1 编码；只做 8 位 4:2:0，不支持 10 位编码。H.264 的隔行 SPS 拒绝。
- 参数集由应用给：应用用取回的参数集写在 `dstBufferOffset` 之前，驱动从 `dstBufferOffset` 起写片 NAL。码流起点不含参数集，反馈的偏移恒为 0。
- 就绪位按格式置位：H.264 与 H.265 两位都已置，能力、视频格式、编码队列族与两个查询随之报出；`RK_VK_VIDEO=0` 时全部关闭。
- 地址按编码核的上限 `0xFFE00000` 判，不按 4 GiB 判：最上 2 MiB 是 SRAM 行缓冲的保留区，写进表的地址必须小于这一上限。输入的两个平面、重建帧的四块、会话内存的四块、层起点与码流的起点在落进这一段时直接拒绝；码流的范围越过上限时按越过处截短并写一行。内核把视频 32 位映射的上界定在 `0xFFE00000`，正常映射到不了保留区；即使有映射落在那里，写表的 `entry.value` 校验也会拒。
- 32 位地址按内存对象映射一次：一块内存第一次被编码用到时映射（`panvk_video_memory_map32`），`vkFreeMemory` 在释放 BO 之前解映射；拆会话不解映射。同时持有的映射块数没有固定上限（每帧一份输入图像、码流缓冲与 DPB 各占一块）：内核的映射登记表按需增长，真正的上限是 32 位地址窗口，1920×1080 NV12 一份 3342336 字节时约 1203 份（3D 一侧退回 `[1 GiB, 4 GiB)` 预留的进程约 240 份），算法与拒绝时的原因行见 [设备与显存的设计](../../../umd-common/kmod-win/device-memory/design.md) 的"同时能映射多少块"。
- `codedOffset` 只能是 (0, 0)：编码一侧的 `codedOffsetGranularity` 按规范是 (0, 0)（VUID-vkCmdEncodeVideoKHR-pEncodeInfo-08208、08214，codedOffset-08218），录制侧对输入、setup 与参考三处都按它拒；执行侧再核一次，编码核只能从平面起点读写。
- DPB 槽数是 16：FFmpeg 的 Vulkan 编码器按 `async_depth` 为 n 同时占 n + 2 个槽（见"能力与门槛"），`async_depth` 的上限是 64 [参考: ext-src/ffmpeg-libavcodec/libavcodec/hw_base_encode.h:29] [参考: ext-src/ffmpeg-libavcodec/libavcodec/hw_base_encode.h:258-261]。`async_depth` 不小于 15 时 16 个槽不够，FFmpeg 找不到空槽，以 `av_assert0` 结束进程；ANV 同样报 16 个槽，行为相同。不把槽数再提高：FFmpeg 的分层 DPB 按 `maxDpbSlots` 建层 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode.c:668-673]，槽数报 66 时缺省 `async_depth` 2（只用 4 个槽）的每个 1920×1080 会话也要占约 225 MB 的 32 位视频窗口，3D 一侧退回 `[1 GiB, 4 GiB)` 预留的进程只放得下 3 个这样的会话；16 也是 H.265 的 DPB 上限。
- H.264 的 `is_reference=0` 的 IDR 被拒（H.264 7.4.1 要求 IDR 的 `nal_ref_idc` 非 0；库对 IDR 加不作参考也拒）。H.265 同款拒绝。
- H.265 的参考状态可同时含"同槽号不同 POC"两项：应用复用正在参考的 DPB 槽本身违反 HEVC 的 DPB 规则，驱动不拦，只在参考核对上放行。
- H.265 没有 POC 类型 1、2；`slice_temporal_mvp_enabled_flag` 一类的片头字段由覆盖位计入，不拒绝。
- 编码 DPB 图像只报 `ENCODE_DPB` 一个用途；`VkVideoProfileListInfoKHR` 必须恰有一个编码 profile。tiling 线性与最优都接受，但布局只有重建帧这一种，`vkGetImageSubresourceLayout` 回 0。
- `CBR` 不写填充数据：规范只要求实现"尝试"按恒定码率产出码流 [参考: ext-src/vulkan-docs/chapters/video/encode.adoc:2857-2861]；编码库照 MPP 的码率模型不写填充，ANV 也不写，RADV 由 VCN 固件写（`radv_video_enc.c` 的 `enabled_filler_data`）[参考: ext-src/mesa-main/src/amd/vulkan/radv_video_enc.c:146]。画面简单、QP 已降到下限（不带 `useMinQp` 时为 10）时实际码率低于目标。
- 受保护内容不报；编码队列不接受稀疏绑定，也不提供时间戳。
- 编码 DPB 图像里的缩略帧按每层一份排（与 D3D12 的重建帧每片相同）；编码库单测的向量把缩略帧放在另一块缓冲，两者地址不同，执行侧的地址核对按本模块的布局算。
- H.264 的 `deblocking_filter_control_present_flag` 照应用的值，不覆盖；应用给 0 时硬件是否省掉片头的去块三项只能由开发板的软件解码回读确认。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 能力与门槛写在一个纯函数头里 | 能力查询、质量级别、会话建立、建图像与执行对同一份事实得同一结论；编码就绪位为 0 时整族不报 | 各入口各写一套判定 | `panvk_video_enc_rules.h` 的 `panvk_video_enc_profile_reported`、`panvk_video_enc_caps_get` |
| 族号与种类分开 | 编码族加入之后族号不再总等于枚举值；报出的族号必须连续 | 继续按枚举值当族号 | `panvk_queue_family_table_build`、`panvk_queue_family_kind` |
| 编码队列与解码共用同一个队列对象 | 五步提交、段号、工作线程与拆除次序只编一份；差别只在角色表与提交字节数 | 另建一套编码队列 | `panvk_video_queue.c` 的 `panvk_video_encode_roles` 与 `panvk_video_worker_submit_bytes` |
| 一帧的提交固定用 `SHADOW_ENC` | 编码队列的角色表里只有主上下文与影子上下文两个角色 | 照解码按会话的 `node_home` 选角色 | `panvk_video_enc_exec.c` 的 `panvk_video_enc_encode` |
| 录制时换算完，执行时只补地址与会话状态 | 录制返回之后应用的指针不再有效；参数对象可以在录制之后追加内容 | 执行时再读应用的结构 | `panvk_video_enc_cmd.c` 的 `panvk_video_CmdEncodeVideoKHR` |
| H.264 的 POC 类型 2 保留，结果判定之后改写片头；类型 1 覆盖为类型 0 | 应用不一定换用驱动改过的 SPS（FFmpeg 只取回 PPS 的覆盖），片头必须与应用自己的 SPS 一致；类型 1 的片头另有 `delta_pic_order_cnt`，外部入口不收 | 把类型 2 覆盖为 0：FFmpeg 照自己的类型 2 SPS 写码流，解码端读片头错位 | `panvk_video_enc_h264.c` 的 `h264_rewrite`；`panvk_video_enc_params.c` 的 `panvk_video_enc_override_h264_sps` |
| 参数集覆盖，取回码流交给应用 | 规范允许覆盖，条件是改后的码流仍合规；应用取回后拼在片之前 | 驱动自己写参数集：应用给的 SPS、PPS 会被丢掉，与规范的应用模型不符 | `panvk_video_enc_params.c`；`vk_video_encode_h264_sps` 等 |
| 参考按会话状态逐帧核对 | 硬件不写参考列表重排与长期参考，解码端取缺省列表的第一项；应用选的参考必须正是它 | 覆盖参考列表：要读应用没有交出的图像，违反参数覆盖不得影响码流数据访问语义的条件 | `panvk_video_enc_h264.c` 的 `h264_ref_check`、`panvk_video_enc_h265.c` 的 `h265_ref_check` |
| 参考状态只在成功的一帧之后推进 | 核对通过之后还有写表、提交、等待与判定，提前推进会让下一帧的合法参考被误拒 | 在核对里清空或写入 | `h264_ref_update`、`h265_ref_update` |
| 会话内存只在只编帧内的会话报一项 | 有 DPB 槽的会话每帧都给重建帧的去处，硬件写的重建帧总有去处 | 让每个会话都绑一块：应用多绑一块用不到的内存 | `panvk_video_enc_session.c` 的 `panvk_video_enc_session_memory_requirements` |
| 编码 DPB 图像每层一份重建帧 | 每层是编码核要写与读的完整一块；层距按 64 KiB 对齐，应用按层号给槽 | 按 NV12 排：FBC 头、体、缩略帧与同位运动矢量无处放 | `panvk_video_image.c` 的 `panvk_video_enc_recon_layout` |
| 反馈三项写进记录的执行上下文 | 工作线程在 CPU 上已有结果，直接写；查询池按报告次序搬字 | 另走伴随段或计算着色器把反馈写进缓冲 | `panvk_video_enc_exec.c` 的第 13 步；`panvk_vX_query_pool.c` |
| 码率模型状态内嵌在会话状态里 | 会话对象一次分配、拆会话只清那一块；本头不带编码库的头 | 另分配模型对象：拆会话多一条释放路径 | `panvk_video_enc.h` 的 `PANVK_VIDEO_ENC_RC_MODEL_BYTES` |
| 不另提交 L2 清理 | 内核在每个 Mali 作业开头无条件清并失效 L2，用户态刷新号恒为 0，读结果的提交在等待满足之后才进环 | 段末再提交一次清理：多一次 GPU 作业，现状下不缺 | `panvk_video_enc_queue` 的提交路径；内核的作业开头 |

## 与参考不同之处

本节的"参考"指 D3D12 视频编码、RADV、ANV、编码库自写参数集的路径与规范给的做法。逐条写本实现的取值与理由。

1. 码流起点不含参数集。编码库自写参数集的路径把参数集写在片之前（`HeaderLen` 为 21 或 0），D3D12 的应用把参数集写在 `Offset` 之前；本实现取后者：应用用 `vkGetEncodedVideoSessionParametersKHR` 取回覆盖后的参数集、写在 `dstBufferOffset` 之前，驱动从 `dstBufferOffset` 起写片 NAL，`HeaderLen` 恒为 0。理由：规范的参数覆盖模型要求应用取回并使用改过的参数集，驱动不能另写一份。代价：应用必须把取回的参数集紧放在 `dstBufferOffset` 之前，否则码流缺参数集。
2. 缩略帧放在 DPB 图像的一层之内。编码库单测的向量把缩略帧放在另一块缓冲；本实现把缩略帧与同位运动矢量按每层一份排进层里（与 D3D12 的重建帧每片相同）。理由：P 帧读参考的缩略帧、写本帧的，一份放不下，而应用的 DPB 图像是唯一可写的地方。
3. 编码核的地址上限取 `0xFFE00000`，不是 4 GiB。写表的地址要小于这个值，最上 2 MiB 留给以后的 SRAM 行缓冲；码流范围越过它时截短。其余地址检查也按同一上限判，落进保留区直接拒绝（见"限制"一节）。
4. POC 类型 2 的片头改写直接在应用的码流缓冲上做。D3D12 一侧经暂存块的两半与伴随段的 GPU 拷贝（它的命令在录制时定下）；本实现的工作线程在 CPU 上等完这一帧之后就能读写码流缓冲，改写进主机暂存区再拷回码流起点。
5. 参数集由应用给、驱动覆盖。D3D12 由宿主自写 SPS、PPS，驱动只写片；Vulkan 的会话参数对象由应用给 SPS、PPS，规范允许驱动在改后码流仍合规的前提下覆盖，因此覆盖表取库的取值、取回交给应用。
6. 不做 L2 清理。D3D12 与上游的编码单元各有自己的可见性安排；本实现的依据是内核在每个 Mali 作业开头的清缓存与刷新号恒为 0（见 [platform.md](platform.md)）。
7. 用户序号是进程内一个计数，不是每条队列一个。D3D12 每条队列的工作线程各从 1 起；本实现用一个进程内计数：内核的结果环每个编码上下文 16 项、每帧提交后立即取，序号只需唯一且递增，跨队列用同一个计数省去每队列状态与重置点。
8. `DEFAULT` 码率模式取固定 QP 26。RADV 的质量级别首选 `DEFAULT` 与 `constantQp` 26，本实现与之一致；取 CBR 会要一个应用没给的码率。
9. 反馈偏移恒为 0。规范允许偏移指向整帧码流的起点，允许中间夹有帧头；本实现把参数集交给应用写在 `dstBufferOffset` 之前，驱动写出的范围从 `dstBufferOffset` 起，偏移因此恒为 0，与 D3D12 一侧的 `SubregionStartOffset` 恒 0 同一写法。
10. 不建编码的空壳来试探能力。编码三个扩展、编码队列族、视频格式、图像格式与两个查询都按就绪位与开关整族开关：两位都不置时行为与没有编码代码的设备相同。
11. 主机读取不可用的编码反馈查询、不带 `PARTIAL` 时，状态 0 写在第 `feedback_count` 个槽，RADV 与 ANV 写在 0 号槽（见"反馈"一节的依据）。本实现按规范"状态在每条查询的结果之后"写；应用若按上游的位置读不可用的查询，读到的是哨兵或旧值而不是 0。
