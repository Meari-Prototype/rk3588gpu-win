# 视频队列与解码的参考

本文件列本模块的对外数值与接口：能力表、入口与结构、环境变量、日志行，以及参考脚本给出的期望值。设计见 [design.md](design.md)；规范原文与本地路径见 [platform.md](platform.md)。

## 能力表

四种编码格式各按 profile 报一份能力。数值来源：DPB 槽与活动参考数取参考脚本的期望值（与 RADV 的取值相同），级别取参考脚本的级别表，尺寸界与像素率界取公共层的 `vcore_c_codec_limits`，两个码流对齐固定为 1。

| 编码 | 报出的 profile | `maxDpbSlots` | `maxActiveReferencePictures` | 级别 | `pictureAccessGranularity` | 编码尺寸界 |
|---|---|---|---|---|---|---|
| H.264 | Constrained Baseline、Main、High（8 位，另含单色 4:0:0） | 17 | 16 | 6.0 | 16×16 | 64～16384，宽高须为偶数 |
| H.264 | High 10（4:2:0 10 位） | 17 | 16 | 6.0 | 16×16 | 64～16384，宽高须为偶数 |
| H.265 | Main、Main Still Picture | 17 | 15 | 6.1 | 64×64 | 64～8192 × 64～4352 |
| H.265 | Main 10 | 17 | 15 | 6.1 | 64×64 | 64～8192 × 64～4352 |
| VP9 | profile 0 | 9 | 3 | 6.1 | 64×64 | 64～8192 × 64～4352 |
| VP9 | profile 2 | 9 | 3 | 6.1 | 64×64 | 64～8192 × 64～4352 |
| AV1 | Main（8 位与 10 位） | 9 | 7 | 5.1 | 64×64 | 64～4096 × 64～2304 |

所有行都要求 `maxCodedExtent` 的宽高为偶数：4:2:0 的视频图像要求偶数宽高。H.264 的尺寸界本身只收偶数；其余三种编码的尺寸界不限制奇偶，但建会话仍按偶数核对。

H.264 的两行按 `stdProfileIdc` 分：High 那一行的组合是 `VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR` 或 `VK_VIDEO_CHROMA_SUBSAMPLING_MONOCHROME_BIT_KHR` 配 8 位（单色只在 8 位），High 10 那一行是 4:2:0 配两个 10 位。剖面 idc 取 `STD_VIDEO_H264_PROFILE_IDC_HIGH`（100）与 `STD_VIDEO_H264_PROFILE_IDC_HIGH_10`（110，H.264 A.2 的 profile_idc）；色度与位深不进 idc，但运行时的剖面检查（`src/vulkan/runtime/vk_video.c` 的 `is_h264_profile_supported`）只有 High 4:4:4 Predictive 放非 8 位，本仓库在那里补了 High 10 的 4:2:0 10 位这一条（规范 h264_decode.adoc 的 High 10 一节，H.264 7.4.1.2.1 的 `chroma_format_idc` 为 1、两个 `bit_depth_minus8` 为 2），其余组合照旧拒。High 10 配 4:2:2、4:4:4、单色或 8 位都拒；4:2:2 是解码库没做（[解码寄存器](../../decode-regs/h264/README.md)的拒绝表），不是剖面层的问题。

所有行的 `minBitstreamBufferOffsetAlignment` 与 `minBitstreamBufferSizeAlignment` 都是 1。基础能力的 `flags` 报 `VK_VIDEO_CAPABILITY_SEPARATE_REFERENCE_IMAGES_BIT_KHR`；解码能力的 `flags` 只报 `VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR`。H.264 另报 `fieldOffsetGranularity` 为 0×0。能力结构的 `stdHeaderVersion` 取该编码扩展的名字与版本号。

视频格式：8 位为 `VK_FORMAT_G8_B8R8_2PLANE_420_UNORM`，10 位为 `VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16`。查询报 `imageTiling` 为 `VK_IMAGE_TILING_OPTIMAL`，`imageCreateFlags` 含 `MUTABLE_FORMAT`、`EXTENDED_USAGE`、`VIDEO_PROFILE_INDEPENDENT`，用途位含视频解码的 `DST`、`DPB` 与 `SAMPLED`、`TRANSFER_SRC`、`TRANSFER_DST`。

## 入口与结构

### 入口

| 入口 | 实现在 | 作用 |
|---|---|---|
| `vkGetPhysicalDeviceVideoCapabilitiesKHR` | `panvk_video_physical.c` | 按 profile 回填能力与视频格式的尺寸界。 |
| `vkGetPhysicalDeviceVideoFormatPropertiesKHR` | `panvk_video_physical.c` | 按 profile 表与用途报一种视频格式；8 位与 10 位混用时返回 0 个格式。 |
| `vkGetPhysicalDeviceImageFormatProperties2` | `panvk_physical_device.c` 与 `panvk_video_image.c` | 图像用途含视频位时核对 profile 与图像布局。 |
| `vkCreateVideoSessionKHR`、`vkDestroyVideoSessionKHR` | `panvk_video_session.c` | 建会话时分配并建公共层的块；拆会话时等最后一个作业、放紧凑面。 |
| `vkGetVideoSessionMemoryRequirementsKHR` | `panvk_video_session.c` | 报 0 个绑定；`pMemoryRequirementsCount` 为空时返回 `VK_ERROR_INITIALIZATION_FAILED`。 |
| `vkBindVideoSessionMemoryKHR` | `panvk_video_session.c` | 绑定个数为 0 时成功；非 0 时写一行原因并忽略。 |
| `vkCreateVideoSessionParametersKHR`、`vkUpdateVideoSessionParametersKHR`、`vkDestroyVideoSessionParametersKHR` | `panvk_video_session.c` | 走运行时的公共实现。 |
| `vkCmdBeginVideoCodingKHR`、`vkCmdControlVideoCodingKHR`、`vkCmdEndVideoCodingKHR`、`vkCmdDecodeVideoKHR` | `panvk_video_cmd.c` | 录进命令记录；解码的换算在录制时完成。 |
| `vkBeginCommandBuffer`、`vkEndCommandBuffer` 与视频队列上允许的其余命令 | `panvk_video_layer.c` | 视频命令缓冲按本模块记录，其余转到下一层。 |
| 视频队列的 `driver_submit` | `panvk_video_queue.c` | 一次提交的五步、段号、工作线程与设备丢失。 |
| `vkFreeMemory` 的映射与解开 | `panvk_video_device.c` | 32 位视频地址。 |

### 结构

| 结构 | 归属 |
|---|---|
| `VkVideoCapabilitiesKHR`、`VkVideoDecodeCapabilitiesKHR`、`VkVideoDecodeH264/H265/VP9/AV1CapabilitiesKHR` | 物理设备的视频能力查询。 |
| `VkVideoFormatPropertiesKHR`、`VkVideoProfileListInfoKHR` | 视频格式与图像格式查询。 |
| `VkVideoSessionCreateInfoKHR`、`VkVideoSessionMemoryRequirementsKHR`、`VkBindVideoSessionMemoryInfoKHR` | 会话的建、内存查询与绑定。 |
| `VkVideoBeginCodingInfoKHR`、`VkVideoCodingControlInfoKHR`、`VkVideoEndCodingInfoKHR` | 视频编码范围的起止与 RESET。 |
| `VkVideoDecodeInfoKHR`、`VkVideoDecodeH264PictureInfoKHR`、`VkVideoDecodeH265PictureInfoKHR`、`VkVideoDecodeVP9PictureInfoKHR`、`VkVideoDecodeAV1PictureInfoKHR` | 一帧解码的绑定与参数。 |
| `VkVideoInlineQueryInfoKHR` | 一条解码命令的内联结果状态查询；个数按 1 记。 |
| `VkVideoPictureResourceInfoKHR`、`VkVideoReferenceSlotInfoKHR` | 输出、重建与参考的绑定。 |
| `DXVA_PicParams_H264`、`DXVA_Qmatrix_H264`、`DXVA_Slice_H264_Short` | H.264 的换算结果，存在命令记录里。 |
| `DXVA_PicParams_HEVC`、`DXVA_Qmatrix_HEVC`、`DXVA_Slice_HEVC_Short` | H.265 的换算结果。 |
| `DXVA_PicParams_VP9`、`DXVA_Slice_VPx_Short` | VP9 的换算结果。 |
| `DXVA_PicParams_AV1`、`DXVA_Tile_AV1` | AV1 的换算结果。 |

## 环境变量

| 名称 | 取值 | 缺省 | 生效时机 | 作用 |
|---|---|---|---|---|
| `RK_VK_VIDEO` | `0` | 不设（视为开） | 物理设备初始化时读一次 | `0` 关闭全部视频能力：不报视频扩展、不报视频解码队列族、不建设备级视频对象。 |
| `RK_VK_VIDEO` | `1` 或不设 | 不设 | 同上 | 视频能力按就绪位与报告计划报出。 |
| `RK_VK_VIDEO` | 其它取值 | — | 同上 | 按开处理，并写一行警告说明取值不被认出。 |

视频开关分两处存放，本模块的开关表里不另设缺省值。`VideoEnable`、`VideoAv1` 不是适配器键：它们在内核服务键 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 下，由 GPU 内核驱动在启动设备成功之后与每次回到 D0 时读；本模块不直接读它们，只按内核驱动的 `0xE08` 读数看视频单元是否上电。适配器键里是用户态读的四个专利开关（`VideoDecodeH264`、`VideoDecodeHevc`、`VideoEncodeH264`、`VideoEncodeHevc`），本模块在物理设备初始化时读一次它们的适配器键读数。只有读到 4 字节的 `REG_DWORD` 才算开关存在；值为 1 算开。

## 日志行

日志行由 `mesa_logi`、`mesa_logw`、`mesa_loge` 写出。同一原因在其中多数位置只写第一次全文，此后只计数；下表是各行的原文与出现时机。

| 日志行原文 | 时机 |
|---|---|
| `video: facts <node-map> h264-switch=<kind>(<value>) hevc-switch=<kind>(<value>) enc-h264-switch=<kind>(<value>) enc-hevc-switch=<kind>(<value>) e08=<read\|read-failed> backfill=<n> size=<n> ver=<n> nodes=<n> video-enable=<n> running=<n> rk-vk-video=<on\|off>` | 物理设备初始化读完视频事实之后的一行汇总。节点映射段在没有发过查询时写 `node-map not-read (<原因>)`。Escape 读失败时，`e08=read-failed` 之后另写 ` e08-nt=0x……` 与 ` e08-status=0x……`；有失败步骤时行末写 ` fail-step=<transport 或 e08>`。 |
| `video: node map reject (object=node ordinal=%u name="%s" field=EngineType value=%u) the node is not a video unit` | 节点元数据的引擎类型不是视频单元。每个进程只写第一次。 |
| `video: node map reject (object=node ordinal=%u name="%s" field=FriendlyName value=duplicate) the first node is kept` | 两个节点的名字相同。每个进程只写第一次。 |
| <code>video: facts e08 read failed (object=adapter hAdapter=0x%x field=E&#48;8 value=0x%x) %s</code> | 一次 `0xE08 VIDEO_STATE` 的 Escape 读不到。`field` 是该 Escape 的字段名，`value` 是 `RKGPU_ESC_VIDEO_STATE` 的转义码（即 `0xE08`），不是返回码；末尾的 `%s` 是失败原因。每个进程只写第一次。 |
| `video: environment value RK_VK_VIDEO="%s" is not 0 or 1; it leaves video enabled` | `RK_VK_VIDEO` 的取值不是 `0` 或 `1`。每个进程只写第一次。 |
| `panvk: video capability query refused (object=physical device 0x%p, field=video profile, codecOperation=0x%x, reason=%s, result=0x%x); later queries with this reason are counted` | 能力查询不受理。同一原因只写第一次。 |
| `panvk: video format query refused (object=physical device 0x%p, field=imageUsage, value=0x%x, profiles=%u, reason=%s, result=0x%x); later queries with this reason are counted` | 视频格式查询不受理。同一原因只写第一次。 |
| `panvk: video format query returns no formats (object=physical device 0x%p, field=imageUsage, value=0x%x, profiles=%u, reason=%s); later queries with this reason are counted` | 视频格式查询成功但返回 0 个格式，例如 8 位与 10 位 profile 混用。同一原因只写第一次。 |
| `panvk: image format query refused for video usage (object=physical device 0x%p, field=usage, value=0x%x, flags=0x%x, profiles=%u, reason=%s, result=0x%x); later queries with this reason are counted` | 图像格式查询的视频用途被拒。同一原因只写第一次。 |
| `panvk: video image create refused (object=image create info 0x%p, format=%d, type=%d, tiling=%d, extent=%ux%ux%u, layers=%u, mipLevels=%u, samples=0x%x, flags=0x%x, field=%s, value=%llu, reason=%s); later refusals with this reason are counted` | 建视频图像时参数不合格。每类原因只写第一次。 |
| `panvk: video image layout mismatch (object=image 0x%p, format=%d, extent=%ux%u, layers=%u, plane=%u, field=%s, panvk=%llu, video=%llu); the image is destroyed` | 建成的图像与公共层布局不一致。每次写。图像被销毁。 |
| `panvk: video map32: allocation 0x%08x with %llu bytes failed to map below 4 GiB (device %p)` | 整块 BO 的 32 位映射失败。每类原因只写第一次。 |
| `panvk: video map32: address 0x%llx plus offset 0x%llx reaches 0x%llx, past 4 GiB (device %p, allocation 0x%08x, %llu bytes)` | 地址加偏移越过 4 GiB。每类原因只写第一次。 |
| `panvk: vkCreateVideoSession: refused (object=video session field=... reason=... result=0x%x)` | 建会话时某一项不合格。每类原因只写第一次，字段与取值随原因不同。 |
| `panvk: video session %p: cannot wait role %u to fence %llu: the session is not bound to a video queue` | 会话尚未绑定视频队列时公共层要等作业。每个进程只写第一次。 |
| `panvk: video session %p: cannot submit (field=queue value=NULL frame=%u slot=%u); the session is not bound to a video queue` | 同上，写表提交一侧。每个进程只写第一次。 |
| `panvk: video queue %p: segment %u: GPU waiting %u application semaphore(s) on the main context 0x%llx failed: %d; the segment is queued without running and its X is signalled` | 五步中第 1 步失败。每类原因只写第一次。 |
| `panvk: video queue %p: segment %u: GPU signalling P=%u on the main context 0x%llx failed; the segment is queued without running and its X is signalled` | 五步中第 2 步失败。 |
| `panvk: video queue %p: segment %u: GPU waiting X>=%u on the main context 0x%llx failed; the segment is queued without running and its X is signalled` | 五步中第 3 步失败。 |
| `panvk: video queue %p: segment %u: running the task failed: %d; X is signalled and the following segments still run` | 工作线程执行任务失败。 |
| `panvk: video command buffer %p: decode %u is recorded as unqualified: %s` | 录制时换算失败或不在编码范围内。每类原因在一条命令缓冲上只写第一次。 |
| `panvk: video decode frame refused (object=video session %p binding=%s field=%s value=%llu frame=%u codec=%u; %s)` | 执行一帧时绑定或状态不合格，帧不提交。每类原因只写第一次。 |
| `panvk: video decode frame failed (object=video session %p binding=%s field=%s value=%llu frame=%u codec=%u; %s)` | 执行一帧时作业槽、片表或公共层结束帧失败。每类原因只写第一次。 |
| `panvk: vkBindVideoSessionMemory: ignored a binding (object=video session field=memoryBindings value=%u); the session reports no memory bindings and the driver allocates its own blocks` | 应用按非 0 个绑定调用绑定。每个进程只写第一次。 |
| `panvk: video queue %p: writing query %u of pool %p is refused (the query pool side wrote the reason); the query stays unavailable` | 视频队列向查询池写结果被拒；拒绝原因由查询池一侧写出，这一行只写队列、查询号与池。 |
| `panvk: video queue %p: waiting for %s to reach fence %llu did not finish within %u ms: the fence reads %llu and no submission of this device can move it any more (the job either never ran or its fence signal never executed); the queue is lost and the wait returns a failure instead of hanging` | 解码或编码路径上的一次 CPU 等栅栏（`%s` 是等待点：`job-slot`、`video->3D`、`chain-fence`、`video session`）等满 `PANVK_VIDEO_WAIT_LIMIT_MS`（10 秒）仍未到点。之后队列置丢失，应用的等待拿到 `VK_ERROR_DEVICE_LOST`。同一原因每个进程只写第一次。 |
| `panvk: video queue %p: segment %u: waiting for P>=%u did not finish in time (P reads %llu): the segment is not run and its X is signalled; the queue is lost` | 工作线程等段起点 `P` 等满 10 秒仍未到点：这一段不执行、`X` 照常信号，队列置丢失。同一原因每个进程只写第一次。 |
| `panvk: video queue %p: segment %u: the main context did not reach the segment's application signal in time (A reads %llu): the application's wait for this segment can never be satisfied; the queue is lost` | 工作线程信号 `X = k` 之后等本段的应用信号 `A ≥ k`（主上下文上第 ⑤ 步之后那个包）等满 `PANVK_VIDEO_WAIT_LIMIT_MS`（10 秒）：作业已经跑完、`X` 也已信号，但主上下文没有走到这一段的应用信号，应用停在自己的 `vkWaitForFences`／`vkWaitSemaphores` 上。之后队列置丢失，应用侧那条等待在 `vk_wddm_sync.c` 的片间检查里看到设备丢失，回 `VK_ERROR_DEVICE_LOST`。同一原因每个进程只写第一次。 |
| `panvk: video queue %p: segment %u: GPU signalling the segment's application fence A=%u on the main context 0x%llx failed; the segment is already queued, its X is signalled` | 排第 ⑤ 步之后那个应用信号 `A = k` 失败（排进主上下文时出错）：这一段已入队，`X` 仍由工作线程按序信号，队列置丢失。 |
| `panvk: query pool %p (type %d): video query %u is still unavailable after %llu ms of a VK_QUERY_RESULT_WAIT_BIT read; …` | 带 `WAIT_BIT` 读视频查询满 2 秒仍不可用，只作提示，读取继续等。同一原因每个进程只写第一次。 |
| `vk: panic: …` 一行由 `vk_device_set_lost` 写出，原因是 `query pool %p (type %d): video query %u was still unavailable after %llu ms of a VK_QUERY_RESULT_WAIT_BIT read; the worker segment that writes it has not run and will not run any more` | 带 `WAIT_BIT` 读视频查询等满 `PANVK_QUERY_VIDEO_WAIT_LIMIT`（30 秒）仍不可用：置设备丢失，读取回 `VK_ERROR_DEVICE_LOST`。 |
| `vk_wddm_sync: still waiting after %llu ms for %u synchronization object(s) (%s, %s): no submission of this process moved them; the video queue took %u submission(s) and ran %u segment(s) so far` | 应用侧的一条 CPU 等待（`vkWaitForFences` 或 `vkWaitSemaphores`）等满 `VK_WDDM_WAIT_REPORT_MS`（10 秒）仍未到点，此后每满 10 秒再写一次。第一项是已等的毫秒数，第二项是对象数，第三项是 `all`／`any`，第四项是入口（`the application's VkFence wait`／`the application's VkSemaphore wait`——两种对象在这一行里长得一样，只有入口能分开）；末两项是视频队列到今天收了几次带命令缓冲的提交、工作线程执行了几段：两个数相等且都不再增加 = 应用不再提交，卡在它自己这条等待上。 |
| `vk_wddm_sync:   object %u: waiting for value %llu (handle 0x%x); the highest value submitted to the kernel on it is %llu (0 = no signal was ever scheduled on it)` | 上面那一行之后每个对象一行：等的值、对象的**内核句柄**（`pan_wddm_fence` 的 `hSyncObject`，与内核日志里的栅栏对得上；不是结构副本的地址）、以及本驱动经 CPU 与 GPU 两个信号入口排进这个对象的最大值（`pan_wddm_fence_submitted_max`）。已排进去的最大值**不小于**等的值 = 有人排过这个值（应用的哪一次提交、或某处 CPU 信号），栅栏却没走到它：信号排上了而没被执行，读数往内核一侧看。**小于**（含 0）＝ 没有任何一次提交该发这个值：看应用有没有把那一份提交发出去（上一行的两个视频队列计数），而不是等内核。 |
| `vk_wddm_sync:   the video queue's last submission is segment %u: the application waits %u value(s) (first: object 0x%x >= %llu) and signals %u value(s) (first: object 0x%x = %llu); %s` | 上面对象行之后的第三条读数：视频队列**最近一次带命令缓冲的提交**的快照。段号、应用在这一笔里等的条数与第一条等待对象（内核句柄与值）、信号的条数与第一条信号对象，末尾一句说这一笔走到哪一步：`it stopped in the driver before its packets reached the kernel`（取过段号，主上下文上的包一步也没排上）、`its packets are scheduled on the main context`（等待、`P`、等 `X`、应用的信号与 `A` 都排上了）、`the worker ran that segment`（工作线程执行过这一段）、`a step of it failed, the queue is lost`（某一步失败、队列已置丢失）。为什么要有这一条：卡住时切片只留标准错误输出的末 20 行，逐次提交的行留不下来；而“等的那个值有没有人排进过信号包”只看对象行的账面分不开三种情形——驱动没收到带这个值的提交、收到了但那一笔自己要等的值也没来、收到了且信号包排上了。与对象行按十六进制句柄对上即可：句柄相同、信号的值不小于等的值、而这一句是前两种说法之一 = 那个信号排在这一笔自己的等待之后（同一个主上下文按序执行），谁也不会先走。 |
| `panvk: video queue %p (%s): segment %u queued with %u command buffer(s): the application waits %u value(s) (first: object 0x%x >= %llu) and signals %u value(s) (first: object 0x%x = %llu)` | 排上：一笔带命令缓冲的提交进了驱动，取到段号并记下它的时间线点（`%s` 是 `decode`／`encode` 的种类名；末尾两项是第一条等待与第一条信号的内核句柄与值，条数各写在前面）。每一次这样的提交一行（解码一帧一行，场对的两场各一行）。与下面两条“送出”行、以及上面那条快照行成对：有“排上”而没有对应的“送出” = 停在这一笔排包的路上。 |
| `panvk: video: handed to the kernel: the main context 0x%llx takes %u application wait(s) (first: object 0x%x >= %llu); the kernel answered %d` | 送出：主上下文上的一份应用等待包（第 ① 步）已经交给内核，带第一条对象的句柄、点与内核的返回值。 |
| `panvk: video: handed to the kernel: the main context 0x%llx signals application object 0x%x = %llu; the kernel answered %d` | 送出：主上下文上的一份应用信号包（第 ⑤ 步）已经交给内核，带对象的句柄、值与内核的返回值。应用等的值在对象行里、而对应的这一行不出现（或返回非 0）= 那个值没有排进内核。 |
| `panvk: video queue %p: segment %u: the application waits for object 0x%x to reach %llu and signals the same object to %llu in the same submission; the wait is scheduled on the main context before that signal, so neither of them can run (Vulkan requires the signal to come from a submission made earlier)` | 同一笔提交里既等某个对象到 V、又信号同一个对象到 V' ≤ V：主上下文按序执行，第 ① 步排的等待在前、第 ⑤ 步排的信号在后，两者都在同一个上下文里，等待永远等不到那个信号（别的驱动上同样卡住；Vulkan 要求这种等待由此前提交过的信号满足）。只写一行原因、点名对象与两个值，等待与信号都不改。同一原因每个进程只写第一次。 |

## 参考脚本的期望值

参考脚本按规范与 SDK 头给出下列期望值，模块的数值与之一致。

### 级别

| 编码 | 判定 | 结果 |
|---|---|---|
| H.264 | 8K 单帧的宏块数 `((7680+15)/16) × ((4320+15)/16)` = 129,600；5.2 级的 `MaxFS` 为 36,864，6.0 级为 139,264 | 6.0。5.2 级装不下 8K 单帧。 |
| H.265 | 8K60 的亮度样本率为 1,990,656,000；6.0 级的 `MaxLumaSr` 为 1,069,547,520，6.1 级为 2,139,095,040 | 6.1。 |
| VP9 | 8K60 的亮度样本率为 1,990,656,000；6.1 级的 `MaxLumaSampleRate` 为 2,353,004,544 | 6.1。 |
| AV1 | 4096×2304 的单帧尺寸；60 fps 的显示率为 566,231,040；5.1 级的 `MaxDisplayRate` 为 534,773,760，5.2 级为 1,069,547,520 | 5.1。 |

### DPB 槽与临时号

| 编码 | `maxDpbSlots` | `maxActiveReferencePictures` | 没有重建槽时的临时表面号 |
|---|---|---|---|
| H.264 | 17 | 16 | 17 |
| H.265 | 17 | 15 | 17 |
| VP9 | 9 | 3 | 9 |
| AV1 | 9 | 7 | 9 |

临时号等于 `maxDpbSlots`，因此落在 128 项表面号表的范围内。

### 布局

布局公式为：行距 = 宽度乘每像素字节后按 256 取整；对齐高度 = 高度按 64 取整；平面 1 偏移 = 行距乘对齐高度；层大小 = 亮度平面加其一半后按 4096 取整；单层时层距为 0，总大小 = 层大小乘层数。NV12 的每像素字节为 1，P010 为 2。

### 10 位取值

10 位样值转 P010 的字时为值左移 6 位；参考脚本给出的六例为 0、1、64、512、940、1023，对应的字为 0x0000、0x0040、0x1000、0x8000、0xEB00、0xFFC0。
