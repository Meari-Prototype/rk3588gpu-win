# 视频编码的平台规则

本文件列本模块引用的 Vulkan 规范条目与原文、这些文件在本机的路径，以及编码库与内核共享头的硬件事实。规则原文用英文摘录，结论用中文写在各节之前。本模块自己的设计见 [design.md](design.md)。

## 本机路径

| 内容 | 路径 |
|---|---|
| Vulkan 规范源码（AsciiDoc 章节） | `ext-src\vulkan-docs` |
| 视频编码的通用章节 | `ext-src\vulkan-docs\chapters\video\encode.adoc` |
| H.264 编码章节 | `ext-src\vulkan-docs\chapters\video\h264_encode.adoc` |
| H.265 编码章节 | `ext-src\vulkan-docs\chapters\video\h265_encode.adoc` |
| 视频编解码的通用章节 | `ext-src\vulkan-docs\chapters\videocoding.adoc` |
| 查询章节 | `ext-src\vulkan-docs\chapters\queries.adoc` |
| 查询结果的公共 VUID | `ext-src\vulkan-docs\chapters\commonvalidity\query_results_common.adoc` |
| 资源创建章节（图像用途的 VUID） | `ext-src\vulkan-docs\chapters\resources.adoc` |
| Vulkan 命令与队列属性（`vk.xml`） | `mesa\src\mesa-26.0.8\src\vulkan\registry\vk.xml` |
| 编码库的公共头（`src/rockchip/venc`） | `mesa\src\mesa-26.0.8\src\rockchip\venc\venc_h264.h`、`venc_h265.h`、`venc_rc.h`、`venc_wtab.h` |
| 视频提交与结果的共享契约头 | `driver\rk3588gpu_wddm.h`、`driver\video_wtab.h`、`driver\video_calc.h` |
| 内核在每个 Mali 作业开头的清缓存 | `driver\jobseq.c` 的 `JsPrepare` |
| 用户态刷新号 | `mesa\src\mesa-26.0.8\src\panfrost\lib\kmod\pan_wddm_kmod.c` 的 `panthor_kmod_get_flush_id` |

## 参数集的覆盖

规范允许实现覆盖编码参数集的字段，条件是改后的码流仍合规。H.264 的覆盖范围：

> Implementations may: override, unless otherwise specified, any of the H.264 encode parameters specified in the following Video Std structures:
>
> * code:StdVideoH264SequenceParameterSet
> * code:StdVideoH264PictureParameterSet
> * code:StdVideoEncodeH264PictureInfo
> * code:StdVideoEncodeH264SliceHeader
> * code:StdVideoEncodeH264ReferenceInfo
>
> All such H.264 encode parameter overrides must: fulfill the conditions defined in the <<encode-overrides,Video Encode Parameter Overrides>> section.
>
> [参考: ext-src\vulkan-docs\chapters\video\h264_encode.adoc:66-77]

不得覆盖的字段：

> In addition, implementations must: not override any of the following H.264 encode parameters:
>
> * code:StdVideoEncodeH264PictureInfo::code:primary_pic_type
> * code:StdVideoEncodeH264SliceHeader::code:slice_type
>
> [参考: ext-src\vulkan-docs\chapters\video\h264_encode.adoc:79-85]

维护 2 打开时另有一组不得覆盖的字段（`profile_idc`、`level_idc`、`chroma_format_idc`、VUI 各项）：

> If the <<features-videoMaintenance2,pname:videoMaintenance2>> feature is enabled, implementations must: not override any of the following H.264 encode parameters:
>
> * the following parameters specified in code:StdVideoH264SequenceParameterSet:
> ** code:flags.vui_parameters_present_flag
> ** code:profile_idc
> ** code:level_idc
> ** code:chroma_format_idc
>
> [参考: ext-src\vulkan-docs\chapters\video\h264_encode.adoc:87-96]

改过参数集的应用要用取回的命令拿回覆盖后的码流：

> In case of H.264 encode parameters stored in <<encode-h264-parameter-sets,video session parameters>> objects, applications need to use the flink:vkGetEncodedVideoSessionParametersKHR command to determine whether any implementation overrides happened. If the query indicates that implementation overrides were applied, then the application needs to retrieve and use the encoded H.264 parameter sets in the bitstream in order to be able to produce a compliant H.264 video bitstream using the H.264 encode parameters stored in the video session parameters object.
>
> [参考: ext-src\vulkan-docs\chapters\video\h264_encode.adoc:121-131]

H.265 的范围与禁止项同形：

> Implementations may: override, unless otherwise specified, any of the H.265 encode parameters specified in the following Video Std structures …
>
> In addition, implementations must: not override any of the following H.265 encode parameters:
>
> * code:StdVideoEncodeH265PictureInfo::code:pic_type
> * code:StdVideoEncodeH265SliceSegmentHeader::code:slice_type
>
> [参考: ext-src\vulkan-docs\chapters\video\h265_encode.adoc:69-90]

覆盖的四条硬条件（本模块的覆盖表逐条满足）：

> … the codec-specific parameters resulting from the process of implementation overrides must: also adhere to the same requirements and rules, and any video bitstream produced using the overridden parameters must: also be compliant.
>
> The overridden codec-specific parameter values must: not have an impact on the codec-independent behaviors defined for video encode operations.
>
> …
>
> The overridden codec-specific parameter values must: not have an impact on the codec-specific picture data access semantics.
>
> [参考: ext-src\vulkan-docs\chapters\video\encode.adoc:155-171]

本模块的含义：只改硬件不能照办的字段，改后的参数集与片头互相自洽；不覆盖应用的参考列表（那会改变应用取得的图像数据的语义，见"参考核对"），覆盖表的每一项都对编码库自写参数集的取值或外部参数集入口的核对。

## 编码的码流与重建帧

`dstBufferOffset` 是实现写码流的起点，参数集由应用写在它之前：

> pname:dstBufferOffset is the starting offset in bytes from the start of pname:dstBuffer to write the encoded bitstream to.
>
> pname:dstBufferRange is the maximum bitstream size in bytes that can: be written to pname:dstBuffer, starting from pname:dstBufferOffset.
>
> [参考: ext-src\vulkan-docs\chapters\video\encode.adoc:2248-2253]

`dstBufferOffset` 与 `dstBufferRange` 都按能力的两个对齐（本模块报 8）：

> pname:pEncodeInfo->dstBufferOffset must: be an integer multiple of slink:VkVideoCapabilitiesKHR::pname:minBitstreamBufferOffsetAlignment …
>
> [参考: ext-src\vulkan-docs\chapters\video\encode.adoc:1136-1140]

有 DPB 槽的会话每帧必须给重建槽：

> Specifying a valid slink:VkVideoReferenceSlotInfoKHR structure in pname:pEncodeInfo->pSetupReferenceSlot is always required, unless the video session was created with slink:VkVideoSessionCreateInfoKHR::pname:maxDpbSlots equal to zero.
>
> [参考: ext-src\vulkan-docs\chapters\video\encode.adoc:858-863]

本模块的含义：`maxDpbSlots` 为 0 的会话报一项会话内存绑定（重建帧写到那里），其余会话要求每帧给 setup 槽；一帧的输入、重建帧四块与参考帧四块都从应用给的图像层取地址。

能力查询必须带编码能力结构，反馈至少要报偏移与字节数：

> When calling flink:vkGetPhysicalDeviceVideoCapabilitiesKHR with pname:pVideoProfile->videoCodecOperation specifying an encode operation, the slink:VkVideoEncodeCapabilitiesKHR structure must: be included in the pname:pNext chain of the slink:VkVideoCapabilitiesKHR structure to retrieve capabilities specific to video encoding.
>
> [参考: ext-src\vulkan-docs\chapters\video\encode.adoc:241-245]

> Implementations must: include support for at least ename:VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BUFFER_OFFSET_BIT_KHR and ename:VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BYTES_WRITTEN_BIT_KHR in pname:supportedEncodeFeedbackFlags.
>
> [参考: ext-src\vulkan-docs\chapters\video\encode.adoc:278-280]

## 编码反馈查询

值按启用位的次序写，之后才是状态或可用位：

> When retrieving the results of video encode feedback queries, the values corresponding to each enabled video encode feedback are written in the order of the bits defined above, followed by an optional value indicating availability or result status if ename:VK_QUERY_RESULT_WITH_AVAILABILITY_BIT or ename:VK_QUERY_RESULT_WITH_STATUS_BIT_KHR is specified, respectively.
>
> [参考: ext-src\vulkan-docs\chapters\queries.adoc:3389-3395]

`encodeFeedbackFlags` 是"零位或多位"的掩码，因此 0 合法：

> tname:VkVideoEncodeFeedbackFlagsKHR is a bitmask type for setting a mask of zero or more elink:VkVideoEncodeFeedbackFlagBitsKHR.
>
> [参考: ext-src\vulkan-docs\chapters\queries.adoc:3418-3420]

`WITH_STATUS` 对编码反馈查询合法，且不得与可用位同用：

> If the pname:queryType used to create pname:queryPool was not ename:VK_QUERY_TYPE_RESULT_STATUS_ONLY_KHR or ename:VK_QUERY_TYPE_VIDEO_ENCODE_FEEDBACK_KHR, then pname:{flags} must: not include ename:VK_QUERY_RESULT_WITH_STATUS_BIT_KHR
>
> [参考: ext-src\vulkan-docs\chapters\commonvalidity\query_results_common.adoc:38-46]

> If pname:{flags} includes ename:VK_QUERY_RESULT_WITH_STATUS_BIT_KHR, then it must: not include ename:VK_QUERY_RESULT_WITH_AVAILABILITY_BIT
>
> [参考: ext-src\vulkan-docs\chapters\commonvalidity\query_results_common.adoc:50-53]

`vkCmdCopyQueryPoolResults` 要求查询已经可用：

> All queries used by the command must: have been made _available_ by prior executed commands
>
> [参考: ext-src\vulkan-docs\chapters\queries.adoc:1971-1973]

读多条查询时每条结果相隔 `stride` 字节，`stride` 不够一条结果时写入的值未定义：

> The first query's result is written starting at the first byte requested by the command, and each subsequent query's result begins pname:stride bytes later.
>
> If more than one query is retrieved and pname:stride is not at least as large as the size of the array of values corresponding to a single query, the values written to memory are undefined:.
>
> [参考: ext-src\vulkan-docs\chapters\queries.adoc:1205-1207, 1307-1309]

带 `WITH_STATUS` 时每条查询都写状态，0 表示结果还不可用：

> If ename:VK_QUERY_RESULT_WITH_STATUS_BIT_KHR is set, results for all queries in pname:queryPool identified by pname:firstQuery and pname:queryCount are copied to pname:pData, along with an extra status value written directly after the results of each query and interpreted as a signed integer. A value of zero indicates that the results are not yet available.
>
> [参考: ext-src\vulkan-docs\chapters\queries.adoc:1356-1360]

结果状态为负时其余反馈值未定义，本模块写 0：

> If the result status of a video encode feedback query is negative, then the results of all enabled video encode feedback values will be undefined:
>
> [参考: ext-src\vulkan-docs\chapters\queries.adoc:3403-3405]

## 图像与 profile

带 `ENCODE_DPB` 用途的图像不得同时带与 profile 无关的创建位：

> If pname:flags includes ename:VK_IMAGE_CREATE_VIDEO_PROFILE_INDEPENDENT_BIT_KHR, then pname:usage must: not include … ename:VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR
>
> [参考: ext-src\vulkan-docs\chapters\resources.adoc:2963-2972]

带编码用途的图像要有 profile 列表：

> If `usage` includes `VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR`, … and `flags` does not include `VK_IMAGE_CREATE_VIDEO_PROFILE_INDEPENDENT_BIT_KHR`, then the `pNext` chain must: include a `VkVideoProfileListInfoKHR` structure with `profileCount` greater than `0` and `pProfiles` including at least one `VkVideoProfileInfoKHR` structure with a `videoCodecOperation` member specifying an encode operation
>
> [参考: ext-src\vulkan-docs\chapters\resources.adoc:2931-2948]

## 建实例时的 `ID3D12DeviceFactory::CreateDevice failed`

开发板上每次运行 `vkvenc` 或其它 Vulkan 程序，开头都有若干行 `MESA: error: ID3D12DeviceFactory::CreateDevice failed`。这些行不是本驱动写的，结果不受影响：

- 来源：开发板装有 OpenCL、OpenGL 与 Vulkan 兼容包（`Microsoft.D3DMappingLayers`），包里的 Dozen（`vulkan_dzn.dll`，建在 D3D12 上的 Vulkan 驱动）也是一个 ICD。本项目的构建只编 `panfrost` 一个 Vulkan 驱动，不含 Dozen。
- 触发：加载器为每个 `VkInstance` 枚举各 ICD 的物理设备。Dozen 的枚举先走 DXCore：列出带 D3D12 图形属性的适配器，对每个适配器调 `dzn_physical_device_create`，其中 `d3d12_create_device` 调 `ID3D12DeviceFactory::CreateDevice`，失败时写这一行 [参考: mesa\src\mesa-26.0.8\src\microsoft\vulkan\dzn_dxcore.cpp:32-90]、[参考: mesa\src\mesa-26.0.8\src\microsoft\vulkan\dzn_device.c:1132-1139]、[参考: mesa\src\mesa-26.0.8\src\microsoft\vulkan\dzn_util.c:373-381]。DXCore 一路失败后再走 DXGI 枚举，同一个适配器再失败一次 [参考: mesa\src\mesa-26.0.8\src\microsoft\vulkan\dzn_device.c:1743-1751]。兼容包里的 Dozen 版本与这份源码不一定相同，次数按这份源码推断 `[推断]`。
- 失败原因：本项目的 D3D12 用户态驱动只在 D3D12 开关打开的进程里受理 `OpenAdapter12`：环境变量 `RK_D3D12=1`，或 `C:\rock5t\rk_d3d12_on.txt` 存在。两者都没有时拒绝，写一行 `OpenAdapter12: REFUSE process <进程名> (d3d12 off)`，D3D12 运行时因此返回失败。开关与这一行的含义见 [开关与放行的参考](../../../d3d12/loading/policy/reference.md) 的"开关"与"日志行"两表。
- 次数：每次重试两行（DXCore 与 DXGI 各一次）。Mesa 运行时只在枚举成功后才记"已枚举"，失败时下一次调用重新枚举 [参考: mesa\src\mesa-26.0.8\src\vulkan\runtime\vk_instance.c:476-488]；加载器在同一个实例里多次调用 Dozen 的 `vkEnumeratePhysicalDevices` 与按适配器枚举的 `vk_icdEnumerateAdapterPhysicalDevices`（同一文件第 519-543 行，每次都走同一个重新枚举），因此每次调用都重试、每次都失败。`vkvenc` 一次运行只建一个实例，开发板上一次运行 16～32 行，即加载器调用了 8～16 次 `[推断]`。
- 处理：不属于本驱动，本模块不改。卸掉兼容包，或打开 D3D12 开关让 D3D12 设备建成，这些行就不再出现。装有兼容包、开关保持缺省（不设）的进程里，这些行仍会出现。

## 编码库与内核共享头的事实

### 地址上限

编码库与内核的写表校验用同一个常量 `RKG_VID_VALID_IOVA_LIMIT`，取值 `0xFFE00000`：写进表的地址必须小于它（最上 2 MiB 留给以后的 SRAM 行缓冲）。编码库一侧的同一个值是 `VENC_WTAB_IOVA_LIMIT`（`venc_wtab.h`），内核一侧的校验函数是 `RkgVidValidVepu580Iova`（`driver/video_wtab.h`）。本模块的执行一侧按这个上限判全部地址，并与库的常量在编译期断言相等。

内核把视频 32 位映射的上界定在同一个值，因此正常的 32 位映射到不了保留区；写表里的 `entry.value` 是最后一道校验。

### 提交私有数据与 0xE0A

编码节点的提交私有数据是 `RKG_VID_SUB_ENC_PRIV`，16408 字节：16400 字节的 VEPU580 写表之后是 8 字节用户序号（`rk3588gpu_wddm.h` 的 `RKG_VID_SUB_ENC_PRIV_SIZE` 与结构定义）。解码与视频处理的私有数据是 `RKG_VID_SUB_PRIV`，3088 字节；`pan_wddm_kmod_video_core_submit` 的 `table_bytes` 按单元号给出长度（编码单元 3 是 16408）。

结果经 Escape 0xE0A 按用户序号取回。用户序号 0 表示"不取结果"：内核的结果环按原样写，但 0xE0A 不受理序号 0，因此提交之前必须写进私有数据。结果环每个编码上下文 16 项，每帧提交之后立即取，不会被覆盖。出参是 64 字节的 `rkgpu_video_enc_result`，含判定、完成位、字节数、QP 和与寄存器读数；`pan_wddm_kmod_video_enc_result` 之后由 `pan_wddm_kmod_video_enc_result_check` 核对大小、版本与用户序号。判定 1 为完成、2 失败、3 超时、4 页错误。

### 码流的起点

编码库的外部参数集入口要求参数集由调用方写在码流缓冲的开头：

> Stream 是缓冲地址加本帧的 FrameStartOffset：参数集由调用方写在它之前。因此本帧的 HeaderLen 恒为 0 …
>
> [参考: mesa\src\mesa-26.0.8\src\rockchip\venc\venc_h264.h:845-848]

本模块把 `Stream` 取成"码流的 32 位地址加 `dstBufferOffset`"，参数集由应用用取回的值写在 `dstBufferOffset` 之前；`HeaderLen` 恒 0，反馈的字节数只算片 NAL。

### 重建帧的布局

重建帧的四块来自 `venc_h264_layout` 与 `venc_h265_layout`：FBC 头、FBC 体、缩略帧，H.265 另有同位运动矢量。体紧跟头（体的偏移等于头的大小，头的大小本身按 8 KiB 对齐）；缩略帧与同位运动矢量按 4 KiB 对齐，合计按 4 KiB 补齐；行距按宽取 16 的倍数。DPB 图像把这一份合计按 64 KiB 取整作层距。

### 结果的 L2 可见性

内核在每个 Mali 作业的 `CALL` 之前无条件清并失效 L2（`driver/jobseq.c` 的 `JsPrepare`：先 `FLUSH_CACHE2.clean_inv_all` 与 `WAIT(0)`，再 `CALL`），用户态的刷新号恒为 0（`panthor_kmod_get_flush_id`，0 表示提交前无条件清缓存）。工作线程写的反馈与编码核写出的码流因此不需要另做缓存维护；读结果的提交在 GPU 等待满足之后才进环。不变式：刷新号恒为 0。改用非零刷新号时，视频单元与工作线程的外部写入之后要补 L2 失效。

## H.264 的 POC 类型

硬件只按类型 0 写片头（`0x3B4` 没有 POC 类型字段，`venc_h264_ext_ps` 收 0 与 2）。类型 2 的 POC 等于显示次序，FFmpeg 在类型 2 下把显示序号乘 2 填 `PicOrderCnt`，片头不带 POC 字段（H.264 7.3.3：`pic_order_cnt_lsb` 只在 `pic_order_cnt_type` 为 0 时出现）。类型 2 不覆盖：结果判定之后用编码库的 `venc_h264_slice_poc2` 把硬件的片 NAL 改写成类型 2 的片头（做法见 [design.md](design.md) 的"POC 类型 2 的片头改写"）。原因是应用不一定换用驱动取回的 SPS：FFmpeg 只取回 PPS 的覆盖 [参考: ext-src/ffmpeg-libavcodec/libavcodec/vulkan_encode_h264.c:1075-1083]，按自己的类型 2 SPS 解码类型 0 的片头会错位。

类型 1 的片头另有 `delta_pic_order_cnt`，外部入口不收，仍覆盖为类型 0。推导：

1. 位宽取 `log2_max_pic_order_cnt_lsb_minus4 = min(12, max(应用值, log2_max_frame_num_minus4 + 1))`。上限 12 是外部参数集入口收的界，也是库自写参数集的取值；下限 `log2_max_frame_num_minus4 + 1` 让 POC 的 LSB 周期至少是 `frame_num` 周期的两倍，`frame_num` 绕回时 POC 不会跟着绕回。
2. 片头的 `pic_order_cnt_lsb` 取应用 `PicOrderCnt` 的低位（`MaxPicOrderCntLsb = 2^(log2_max_pic_order_cnt_lsb_minus4 + 4)`）。
3. 解码端按 8.2.1.1 从 `prevPicOrderCntLsb`、`prevPicOrderCntMsb` 与这一个 LSB 解出 POC。单帧的 POC 增量在覆盖 `max_num_ref_frames` 为 1 之后不超过 2（P 帧加 2，不作参考的帧加 1），小于 `MaxPicOrderCntLsb / 2`；而 `MaxPicOrderCntLsb` 至少 32，帧数在 LSB 周期内也不会跨过半周。解出的 POC 因此逐帧等于应用给的值。
4. 参考脚本第 4 节用三组序列按同一解法定过：全参考的 IPPP（GOP 30、70 帧，LSB 位宽 0 改成 1、`MaxPicOrderCntLsb` 32）、隔帧非参考（同参数）、长 GOP（GOP 300、`log2_max_frame_num_minus4` 4，位宽改成 5、`MaxPicOrderCntLsb` 512、400 帧）；三组逐帧相同，位宽上限 12 另有一例。

H.265 没有 POC 类型 1、2（标准头只有完整的 `PicOrderCntVal` 与 LSB 位宽），覆盖表不改 POC 相关的语法。

## H.265 的编码尺寸与一致性窗口

H.265 7.4.3.2.1：`pic_width_in_luma_samples`、`pic_height_in_luma_samples` "shall be an integer multiple of MinCbSizeY"；一致性窗口的四个偏移以 SubWidthC、SubHeightC 为单位指定解码输出的矩形，`conformance_window_flag` 为 0 时按 0 计 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf 7.4.3.2.1]。Vulkan 规范没有规定 SPS 尺寸与 `codedExtent` 的关系，只规定编码访问的图像范围是 `codedExtent` 取到 `pictureAccessGranularity` 的整数倍 [参考: ext-src/vulkan-docs/chapters/video/h265_encode.adoc:192-221]，编码输入按 `encodeInputPictureGranularity` 取数 [参考: ext-src/vulkan-docs/chapters/video/encode.adoc:284-322]。本驱动两个粒度都报 64，编码尺寸取 SPS 尺寸（判据见 [design.md](design.md) 的"编码尺寸"）。
