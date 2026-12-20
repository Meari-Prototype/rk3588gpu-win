# 视频队列与解码的平台规则

本文件列本模块引用的 Vulkan 规范条目与原文，以及这些文件在本机的路径。规则原文用英文摘录，结论用中文写在各节之前。

## 本机路径

| 内容 | 路径 |
|---|---|
| Vulkan 规范源码（AsciiDoc 章节） | `ext-src\vulkan-docs` |
| 视频编解码的通用章节 | `ext-src\vulkan-docs\chapters\videocoding.adoc` |
| 视频解码的通用章节 | `ext-src\vulkan-docs\chapters\video\decode.adoc` |
| H.264 解码章节 | `ext-src\vulkan-docs\chapters\video\h264_decode.adoc` |
| H.265 解码章节 | `ext-src\vulkan-docs\chapters\video\h265_decode.adoc` |
| VP9 解码章节 | `ext-src\vulkan-docs\chapters\video\vp9_decode.adoc` |
| AV1 解码章节 | `ext-src\vulkan-docs\chapters\video\av1_decode.adoc` |
| 查询章节 | `ext-src\vulkan-docs\chapters\queries.adoc` |
| 格式章节 | `ext-src\vulkan-docs\chapters\formats.adoc` |
| 资源创建章节（含图像用途的 VUID） | `ext-src\vulkan-docs\chapters\resources.adoc` |
| Vulkan 命令与队列属性（`vk.xml`） | `mesa\src\mesa-26.0.8\src\vulkan\registry\vk.xml` |
| DXVA 结构定义 | `C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\um\dxva.h` |

## profile 与布局

### H.264

`STD_VIDEO_H264_PROFILE_IDC_BASELINE` 在 Vulkan 里指 Constrained Baseline，不是 H.264 附录 A 的 Baseline。规范原文：

> `STD_VIDEO_H264_PROFILE_IDC_BASELINE` identifies the Constrained Baseline profile as defined in A.2.1.1 of the ITU-T H.264 Specification, and all other values correspond to profiles defined in section A.2 of the ITU-T H.264 Specification.
>
> [参考: ext-src\vulkan-docs\chapters\video\h264_decode.adoc:193]

`pictureLayout` 的取值定义。本实现收逐行与交错行，不收交错分平面：

> `VK_VIDEO_DECODE_H264_PICTURE_LAYOUT_PROGRESSIVE_KHR` specifies support for progressive content.
>
> `VK_VIDEO_DECODE_H264_PICTURE_LAYOUT_INTERLACED_INTERLEAVED_LINES_BIT_KHR` specifies support for or use of a picture layout for interlaced content where all lines belonging to the top field are decoded to the even-numbered lines of the frame, and all lines belonging to the bottom field are decoded to the odd-numbered lines of the frame.
>
> [参考: ext-src\vulkan-docs\chapters\video\h264_decode.adoc:203-215]

### H.265

`stdProfileIdc` 按 H.265 规范 A.3 节的 profile 定义：

> `stdProfileIdc` is a `StdVideoH265ProfileIdc` value specifying the H.265 codec profile IDC, as defined in section A.3 of the ITU-T H.265 Specification.
>
> [参考: ext-src\vulkan-docs\chapters\video\h265_decode.adoc:139]

码流范围必须含整帧的 VCL NAL 单元，`pSliceOffsets` 指向片头：

> The video bitstream buffer range should: contain a VCL NAL unit comprised of the slice headers and data of a picture representing an entire frame, as defined in sections 7.3.3 and 7.3.4, and this data is interpreted as defined in sections 7.4.3 and 7.4.4 of the ITU-T H.265 Specification, respectively.
>
> The offsets provided in `VkVideoDecodeH265PictureInfoKHR::pSliceOffsets` should: specify the starting offsets corresponding to each slice header within the video bitstream buffer range.
>
> [参考: ext-src\vulkan-docs\chapters\video\h265_decode.adoc:67-76]

### VP9

三个偏移各自指向非压缩头、压缩头与 tile 数据，都必须小于码流范围的字节数：

> The offset specified in `VkVideoDecodeVP9PictureInfoKHR::uncompressedHeaderOffset` should: specify the starting offset of the uncompressed header of the frame, as defined in section 6.2 of the VP9 Specification.
>
> The offset specified in `VkVideoDecodeVP9PictureInfoKHR::compressedHeaderOffset` should: specify the starting offset of the compressed header of the frame, as defined in section 6.3 of the VP9 Specification.
>
> The offset specified in `VkVideoDecodeVP9PictureInfoKHR::tilesOffset` should: specify the starting offset of the frame tile data, as defined in section 6.4 of the VP9 Specification.
>
> [参考: ext-src\vulkan-docs\chapters\video\vp9_decode.adoc:58-72]

`referenceNameSlotIndices` 是三个参考名到 DPB 槽号的表，下标是参考名减 `STD_VIDEO_VP9_REFERENCE_NAME_LAST_FRAME`：

> `referenceNameSlotIndices` is an array of three (`VK_MAX_VIDEO_VP9_REFERENCES_PER_FRAME_KHR`, which is equal to the Video Std definition `STD_VIDEO_VP9_REFS_PER_FRAME`) signed integer values specifying the index of the DPB slot or a negative integer value for each VP9 reference name used for inter coding. In particular, the DPB slot index for the VP9 reference name `frame` is specified in `referenceNameSlotIndices[frame - STD_VIDEO_VP9_REFERENCE_NAME_LAST_FRAME]`.
>
> [参考: ext-src\vulkan-docs\chapters\video\vp9_decode.adoc:207-215]

### AV1

`stdProfile` 按 AV1 规范 A.2 节；`filmGrainSupport` 为真时会话可以解打开胶片颗粒的帧：

> `stdProfile` is a `StdVideoAV1Profile` value specifying the AV1 codec profile, as defined in section A.2 of the AV1 Specification.
>
> `filmGrainSupport` specifies whether AV1 film grain, as defined in section 7.8.3 of the AV1 Specification, can: be used with the video profile. When this member is `VK_TRUE`, video session objects created against the video profile will be able to decode pictures that have film grain enabled.
>
> [参考: ext-src\vulkan-docs\chapters\video\av1_decode.adoc:182-193]

## 输出与 DPB

规范只要求实现支持 `DPB_AND_OUTPUT_COINCIDE` 与 `DPB_AND_OUTPUT_DISTINCT` 之一，应用应当两种都处理：

> Implementations are only required: to support one of `VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_COINCIDE_BIT_KHR` and `VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_DISTINCT_BIT_KHR`. Accordingly, applications should: handle both cases to maximize portability.
>
> [参考: ext-src\vulkan-docs\chapters\video\decode.adoc:225-229]

打开胶片颗粒的 AV1 帧，输出图像必须与重建图像不同，即使实现只报重合：

> Even if the implementation only reports coincide, the decode output picture for film grain enabled frames must: be a different video picture resource from the reconstructed picture because film grain is applied outside of the coding loop.
>
> [参考: ext-src\vulkan-docs\chapters\video\decode.adoc:218-222]

AV1 章节对这一条的展开：

> When film grain is enabled for the decoded frame, the application is required to specify a different decode output picture resource in `VkVideoDecodeInfoKHR::dstPictureResource` compared to the reconstructed picture specified in `VkVideoDecodeInfoKHR::pSetupReferenceSlot->pPictureResource` even if the implementation does not report support for `VK_VIDEO_DECODE_CAPABILITY_DPB_AND_OUTPUT_DISTINCT_BIT_KHR` in `VkVideoDecodeCapabilitiesKHR::flags` for the video decode profile.
>
> [参考: ext-src\vulkan-docs\chapters\video\av1_decode.adoc:490-498]

解码操作失败时，输出图像与重建图像的内容未定义：

> A video decode operation may: complete unsuccessfully. In this case the decode output picture will have undefined: contents. Similarly, if reference picture setup is requested, the reconstructed picture will also have undefined: contents, and the activated DPB slot will have an invalid picture reference.
>
> [参考: ext-src\vulkan-docs\chapters\video\decode.adoc:82-88]

## 视频图像与格式

图像与 video profile 的兼容条件：`pNext` 上有 `VkVideoProfileListInfoKHR`，且用途含至少一位视频编码用途：

> A `VkImage` is compatible with a video profile if it was created with the `VkImageCreateInfo::pNext` chain including a `VkVideoProfileListInfoKHR` structure with its `pProfiles` member containing an element matching the `VkVideoProfileInfoKHR` structure chain describing the video profile, and `VkImageCreateInfo::usage` including at least one bit specific to video coding usage.
>
> [参考: ext-src\vulkan-docs\chapters\videocoding.adoc:1911-1915]

维护 1 的与 profile 无关的图像另有兼容条件。规范建议实现在任何视频格式的 `imageCreateFlags` 里都不报 `VIDEO_PROFILE_INDEPENDENT`：

> Specifying `VK_IMAGE_CREATE_VIDEO_PROFILE_INDEPENDENT_BIT_KHR` when creating decode output pictures is always supported when the videoMaintenance1 feature is enabled, regardless of the supported `VkImageCreateFlags` reported in `VkVideoFormatPropertiesKHR::imageCreateFlags`. Accordingly, implementations should: not report `VK_IMAGE_CREATE_VIDEO_PROFILE_INDEPENDENT_BIT_KHR` in `VkVideoFormatPropertiesKHR::imageCreateFlags` for any video format.
>
> [参考: ext-src\vulkan-docs\chapters\videocoding.adoc:1959-1974]

本实现仍报这一位，理由见 [design.md](design.md) 的"与参考不同之处"。

带解码用途的图像，`pNext` 上要有 profile 表，除非图像带与 profile 无关的标志：

> If `usage` includes `VK_IMAGE_USAGE_VIDEO_DECODE_SRC_BIT_KHR`, `VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR`, or `VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR`, and `flags` does not include `VK_IMAGE_CREATE_VIDEO_PROFILE_INDEPENDENT_BIT_KHR`, then the `pNext` chain must: include a `VkVideoProfileListInfoKHR` structure with `profileCount` greater than `0` and `pProfiles` including at least one `VkVideoProfileInfoKHR` structure with a `videoCodecOperation` member specifying a decode operation.
>
> [参考: ext-src\vulkan-docs\chapters\resources.adoc:2920-2932]

视频格式查询的 `pNext` 必须有 `VkVideoProfileListInfoKHR` 且 `profileCount` 大于 0：

> The `pNext` chain of `pVideoFormatInfo` must: include a `VkVideoProfileListInfoKHR` structure with `profileCount` greater than `0`.
>
> [参考: ext-src\vulkan-docs\chapters\videocoding.adoc:1144-1147]

查询里的任一 profile 不受支持时，整个查询返回视频 profile 专用的错误码：

> If any of the video profiles specified via `VkVideoProfileListInfoKHR::pProfiles` are not supported, then this command returns one of the video-profile-specific error codes.
>
> [参考: ext-src\vulkan-docs\chapters\videocoding.adoc:987-990]

10 位的两个平面格式 `R10X6` 与 `R10X6G10X6` 没有必需的格式特性，因此按硬件的 16 位格式取样：

> `VK_FORMAT_R10X6_UNORM_PACK16` specifies a one-component, 16-bit unsigned normalized format that has a single 10-bit R component in the least significant 10 bits of a 16-bit word.
>
> [参考: ext-src\vulkan-docs\chapters\formats.adoc:966]

格式特性表里 `R10X6_UNORM_PACK16` 与 `R10X6G10X6_UNORM_2PACK16` 的必需特性各列为空：

> [参考: ext-src\vulkan-docs\chapters\formats.adoc:3566-3567]

## 会话与内存

会话内存查询：`pMemoryRequirements` 为 NULL 时只返回绑定个数。本实现报 0 个绑定，块由驱动自己分配：

> If `pMemoryRequirements` is `NULL`, then the number of memory bindings required for the video session is returned in `pMemoryRequirementsCount`.
>
> [参考: ext-src\vulkan-docs\chapters\videocoding.adoc:1747-1749]

## 查询与结果

结果状态查询只写完成状态，不维护其它数据。支持与否由队列族的属性给出：

> Unlike other query types, result status queries do not track or maintain any other data beyond the completion status, thus no other data is written when retrieving their results.
>
> Support for result status queries is indicated by `VkQueueFamilyQueryResultStatusPropertiesKHR::queryResultStatusSupport`, as returned by `vkGetPhysicalDeviceQueueFamilyProperties2` for the queue family in question.
>
> [参考: ext-src\vulkan-docs\chapters\queries.adoc:3190-3198]

结果状态的取值：

> `VK_QUERY_RESULT_STATUS_NOT_READY_KHR` specifies that the query result is not yet available.
>
> `VK_QUERY_RESULT_STATUS_ERROR_KHR` specifies that operations did not complete successfully.
>
> `VK_QUERY_RESULT_STATUS_COMPLETE_KHR` specifies that operations completed successfully and the query result is available.
>
> [参考: ext-src\vulkan-docs\chapters\queries.adoc:1594-1600]

## 视频解码队列上允许录的命令

`vk.xml` 里 `queues` 属性含 `VK_QUEUE_VIDEO_DECODE_BIT_KHR` 的命令共 25 条。本模块的入口层装 1.0 与 2 版的对应写法，四条视频命令直接按本模块录制：

| 命令 | 层级 | 编码范围 |
|---|---|---|
| `vkCmdSetEvent`、`vkCmdResetEvent`、`vkCmdWaitEvents`、`vkCmdPipelineBarrier` | 主要与次级 | 内外都可以 |
| `vkCmdSetEvent2`、`vkCmdResetEvent2`、`vkCmdWaitEvents2`、`vkCmdPipelineBarrier2` | 主要与次级 | 内外都可以 |
| `vkCmdBeginQuery`、`vkCmdEndQuery` | 主要与次级 | 内外都可以 |
| `vkCmdBeginQueryIndexedEXT`、`vkCmdEndQueryIndexedEXT` | 主要与次级 | 不限 |
| `vkCmdResetQueryPool` | 主要与次级 | 不限 |
| `vkCmdWriteTimestamp`、`vkCmdWriteTimestamp2` | 主要与次级 | 内外都可以 |
| 六条调试标签命令 | 主要与次级 | 内外都可以 |
| `vkCmdBeginVideoCodingKHR` | 主要 | 范围外 |
| `vkCmdControlVideoCodingKHR`、`vkCmdEndVideoCodingKHR`、`vkCmdDecodeVideoKHR` | 主要 | 范围内 |

队列上没有 `vkCmdExecuteCommands`，因此视频命令缓冲不能录次级命令缓冲。

## 本模块报出的标准头版本

`stdHeaderVersion` 取各扩展在 `vk.xml` 里的 `VK_STD_VULKAN_VIDEO_CODEC_*_DECODE_SPEC_VERSION`。建会话时必须提供同名、同版本的标准头版本结构，否则返回 `VK_ERROR_VIDEO_STD_VERSION_NOT_SUPPORTED_KHR`。
