# 视频解码的参考

本文件写视频解码对外的入口、日志行的原文、原因短词与解码状态的映射。设计与执行次序见 [design.md](design.md)。旧格式与 JPEG 的格式名、原因短词与日志行另见[旧格式与 JPEG 解码的参考](../legacy/reference.md)。

## 入口

设备视频表的两对入口由视频区装上：

| 表项 | 函数 | 内容 |
|---|---|---|
| `pfnCalcPrivateVideoDecoderSize` | `d3d12_video_dec_calc_private_decoder_size` | 解码器对象的字节数 |
| `pfnCreateVideoDecoder` | `d3d12_video_dec_create_decoder` | 核对配置，存 profile、编码格式号与隔行类型 |
| `pfnDestroyVideoDecoder` | `d3d12_video_dec_destroy_decoder` | 清魔数 |
| `pfnCalcPrivateVideoDecoderHeapSize` | `d3d12_video_dec_calc_private_heap_size` | 对象头、公共层对象存放区与紧凑面表三段的和 |
| `pfnCreateVideoDecoderHeap` | `d3d12_video_dec_create_heap` | 核对配置，初始化存放区与锁，挂登记链 |
| `pfnDestroyVideoDecoderHeap` | `d3d12_video_dec_destroy_heap` | 持锁拆公共层的块与紧凑面，摘链 |

解码列表的录制入口是 `pfnDecodeFrame`（`d3d12_video_dec_decode_frame`）。执行器表里 `DECODE_FRAME` 那一行由 `d3d12_video_dec_exec_execute` 实现。

给后续模块与队列的入口：

| 函数 | 内容 |
|---|---|
| `d3d12_video_dec_queue_gone(queue)` | 队列销毁时解绑并丢掉"最近一帧"，由队列销毁函数在排空延后段之后调 |
| `d3d12_video_dec_last_result(queue, out)` | 队列上最近一帧结果的副本；没有执行过解码帧的队列回 0 |
| `d3d12_video_dec_result_store(queue, result)` | 记"最近一帧"（执行一侧调） |
| `d3d12_video_dec_result_drop(queue)` | 丢掉"最近一帧"（队列销毁时调） |

公共层新增的三个入口（`vcore_decode.h`，另有 `vcore_c.h` 的同名 C 外壳）：

| 函数 | 内容 |
|---|---|
| `VideoCoreDecRebind(core, home, job)` | 换两份上下文句柄或解绑；换之前等旧上下文上的最后一个作业 |
| `VideoCoreDecSurfaceSetLuma(core, index, luma)` | 改表面号表里一项的亮度地址 |
| `VideoCoreDecVp9Query(core, index, …)` | 取 VP9 表里一项的亮度地址、宽高、行距、对齐高度与位深 |
| `VideoCoreDecVp9Import(core, index, …)` | 把那一项记进本堆的 VP9 表（不带 colmv） |

`VideoCoreDecVp9Query` 与 `VideoCoreDecVp9Import` 对不是 VP9 的解码器、没建成、号越界或这一号没有记入时回 `-EINVAL`，表不变。

给辅助命令模块（查询与谓词）的谓词插入点：在 `d3d12_video_dec_run`（`d3d12_video_dec_exec.c` 里的静态任务函数）的开头插入"按谓词跳过"的一支。跳过时只写 `struct d3d12_video_dec_result`（`status` 不变、`outcome` 记跳过），不取堆锁、不访问公共层。X 由延后段在工作线程返回之后信号一次，那一支不需要另调；同一队列上的后续条目因此仍在 X 之后执行。

## 日志的关键行

每帧第一次执行写一行（此后按限频）：

```
video: DecodeFrame exec codec=<名> frame=<号> slot=<槽> bytes=<字节数> out=<资源>:<子资源> heap=<堆> queue=<队列> result=<结局码> status=<解码状态> mb=<宏块数> fence=<作业值>
```

C 语言、DDI 与公共层的入口名与对象名：

| 入口名 | 对象名 |
|---|---|
| `CreateVideoDecoderHeap` | `video decoder heap` |
| `DestroyVideoDecoderHeap` | 同上 |
| `DecodeFrame` | 同上 |
| `video decoder heap` | 同上（解绑与拆堆的行） |

失败行以 `video: DecodeFrame FAIL object=video decoder heap heap=…` 开头，写出字段与取值；建参拒绝行以 DDI 名开头（`pfnCreateVideoDecoderHeap: reject field=<短词> value=<取值> profile=<名> <宽>x<高> fmt=<值>, return E_INVALIDARG (0x80070057)`）。公共层原有的日志行（`video: EndFrame …`、`video: CreateVideoDecoderHeap …`）原样经 `log` 写出。

旧格式与 JPEG 另有四类行，原文与取值见[旧格式与 JPEG 解码的参考](../legacy/reference.md)的"日志行"：

```
video: DecodeFrame native copy luma=%ux%u chroma=%ux%u words (object=…)
video: DecodeFrame block copy bytes=%llu (object=…)
video: DecodeFrame chroma fill words=%u dst=0x%llx (object=…)
video: DecodeFrame FAIL object=queue queue=%p field=role value=%s codec=%s frame=%u (…)
```

## 编码格式名

`codec=<名>` 取 `d3d12_video_dec_codec_name` 的取值，与 `VideoCaps.h` 的 profile 表同字：

| 格式名 | 格式名 |
|---|---|
| `H.264` | `HEVC Main` |
| `HEVC Main10` | `VP9 Profile 0` |
| `VP9 Profile 2` | `AV1 Main` |
| `MPEG-2` | `MPEG-1` |
| `MPEG-2 and 1` | `MPEG-4 Part 2 Simple` |
| `MPEG-4 Part 2 Advanced Simple` | `VP8` |
| `MJPEG 4:2:0` | `MJPEG 4:2:2` |
| `MJPEG 4:4:4` | `JPEG 4:2:0` |
| `JPEG 4:2:2` | `JPEG 4:4:4` |

表外的格式号写 `unknown`。

## 建参与录制的拒绝

原因短词进日志与单测，判定次序固定、第一处不合即停。

| 短词 | 含义 |
|---|---|
| `node-mask` | `NodeMask` 不是 0 或 1 |
| `protected-session` | 收了受保护会话（本驱动不报） |
| `profile-not-reported` | profile 不在能力回答的计划里或没有报出 |
| `encryption` | 加密不是 `D3D12DDI_VIDEO_DECODE_BITSTREAM_ENCRYPTION_NONE` |
| `interlace` | 隔行不是逐行 |
| `size` | 尺寸被库的界拒绝 |
| `format` | 输出格式不是该 profile 的主格式或第二种格式 |
| `dpb-count` | `MaxDecodePictureBufferCount` 不在 1～128 |
| `input-args`、`output-args` | 两个参数块为空 |
| `decoder`、`heap` | 句柄为空或魔数不对 |
| `profile` | 解码器与堆的 profile 不同 |
| `codec` | 编码格式没有帧参数的结构大小 |
| `arg-count`、`arg-type`、`arg-data` | 帧参数个数、种类、数据指针 |
| `pic-size`、`qm-size`、`slice-size`、`huff-size` | 四类帧参数的字节数与结构大小不合 |
| `pic-count`、`slice-count`、`huff-count` | 图像参数、片控制或霍夫曼表不是恰好一份（霍夫曼表至多一份） |
| `bitstream`、`bitstream-range` | 码流不是缓冲、大小为 0 或越出缓冲 |
| `output`、`output-format`、`output-plane` | 输出资源、格式或子资源（平面 0 的 mip 0） |
| `ref-count`、`ref-resource`、`ref-heap` | 参考个数超过 DPB、资源为空、给了堆的项不是本模块的解码器堆 |
| `conversion`、`histogram`、`decryption` | 解码转换、直方图、解密（能力回答不支持） |

录制拒绝经 `d3d12_video_list_fail(list, E_INVALIDARG, …)` 让列表进入出错态，同一句话只写第一次。

## 执行前的角色核对

本帧所需的两个角色由 `d3d12_video_dec_roles_of` 给出。队列的上下文组里缺一个时，这一帧不进公共层、不绑定堆，结果记失败：

```
video: DecodeFrame FAIL object=queue queue=%p field=role value=%s codec=%s frame=%u (the decode queue has no context on that unit, so the frame is not decoded)
```

格式号在角色表之外时写 `field=codec` 与格式号取值，同一原因只写第一次。

## 执行与转换的失败

| 短词 | 含义 |
|---|---|
| `argument` | 调用的指针为空（编程错误） |
| `ref-resource`、`ref-va32`、`ref-layout`、`ref-subresource` | 参考资源的描述、32 位地址、布局或子资源 |
| `ref-heap` | 跨堆参考不能带过来（非 VP9，或源堆取不到那一号） |
| `slot-wait`、`lost` | 选作业槽的 CPU 等待失败、等待时设备丢失 |
| `bitstreamBlock`、`bitstreamSize`、`bitstreamBuffer` | 作业槽没有码流块、这一帧超过块大小、应用码流没有后端缓冲 |
| `cmdbuf`、`copy`、`copySubmit` | W 专用队列上取命令缓冲、录拷贝、提交或等完成失败 |
| `frame` | 结束帧的入口失败（片控制的工作副本分配不出） |
| `worker`、`current-surface`、`compact-surface`、`backend`、`geometry` | 转换取不到工作线程、当前帧、紧凑面、后端入口或尺寸 |
| `native-copy`、`block-copy`、`chroma-fill` | 旧格式的原生缓冲复制、MPEG-4 的整块复制、JPEG 的色度填充失败；短词写在 `field=` 里，取值另写（见[旧格式与 JPEG 解码的参考](../legacy/reference.md)） |
| `v121Counts` | VDPU121 的七项计数读不到；取值 `device`、`no-backend` 或 `read` |

`target` 的回调另有 `output`、`format`、`surface`、`layout`、`subresource`、`va32`，`convert` 另有 `dispatch-luma`、`dispatch-chroma`、`submit`、`lost`。每一行写对象、字段与取值，同一原因每个堆只写第一次。

## 建块与绑定的失败

建一块驱动自有的块时写一行 `video: <入口> FAIL: a block was not created (object=video decoder heap heap=… field=<短词> value=<字节数> bytes codec=… <宽>x<高>)`，短词按建到哪一步：

| 短词 | 含义 |
|---|---|
| `block-size` | 请求的字节数为 0 |
| `host-memory` | 块记录与堆对象的私有内存分配不出 |
| `heap` | 驱动自有的堆无法创建（`d3d12_heap_create` 返回失败） |
| `buffer` | 覆盖整块的缓冲无法创建（后端没有建缓冲的入口，或它返回失败、交回的缓冲为空） |
| `map` | 块的 CPU 映射无法取得 |
| `va32` | 32 位视频地址无法取得（映射失败、为 0 或超过 4 GiB） |
| `surface` | 紧凑参考面的表项不在私有区、或表面号越界（10 位格式的 `CurrPic`） |

紧凑参考面在第一次作 `CurrPic` 时建，`surface` 与 `host-memory` 也经这一行报出。

堆的绑定与重绑（每帧的第 4 步）失败时由执行一侧写 `video: DecodeFrame FAIL object=video decoder heap heap=… field=<短词> value=<HRESULT 或取值> codec=… frame=… slot=… queue=…`：

| 短词 | 含义 |
|---|---|
| `argument` | 堆为空、堆的魔数不对或队列为空 |
| `queue-type` | 堆绑到的不是视频解码队列；另有一行 `video: DecodeFrame rejected (object=… field=queue-type value=0x…)`，取值是队列的类型位 |
| `queue-device` | 队列属于另一台设备；那一行的 `value` 是队列的设备指针、`device` 是队列指针，堆自己的设备写在句末 `the heap belongs to the device …` |
| `rebind-lost` | 首次绑定（或解绑之后再绑）换上下文句柄时发现设备丢失，结果记设备丢失 |
| `rebind-wait` | 换到另一条队列时没有等到旧队列上的最后一个作业，堆留在旧队列上；另有一行 `field=rebind … value=kept` |
| `build` | 建块失败，下一帧重试；另有一行 `field=build value=build` |

## 解码状态

`D3D12DDI_VIDEO_DECODE_STATUS_0020` 的取值 [SDK: um/d3d12umddi.h:4396-4400]：

| 值 | 名称 | 含义 [参考: ext-src/ms-sdk-api-d3d12video/sdk-api-src/content/d3d12video/ne-d3d12video-d3d12_video_decode_status.md:46-60] |
|---|---|---|
| 0 | `OK` | 成功 |
| 1 | `CONTINUE` | 数据格式有轻微问题，宿主继续处理 |
| 2 | `CONTINUE_SKIP_DISPLAY` | 数据格式有严重问题，继续处理但不显示这一帧 |
| 3 | `RESTART` | 数据格式有严重问题，从头（序列或随机访问点）重新解码 |
| 4 | `RATE_EXCEEDED` | 超出帧率（本模块不产生） |

本模块的映射（设计与理由见 [design.md](design.md) 的"结果码与设备丢失"）：

| 结局码 | 阶段 | 状态 |
|---|---|---|
| `OK` | — | `OK` |
| `REJECTED` | — | `CONTINUE_SKIP_DISPLAY` |
| `FAILED` | `P010`、`video->3D`、`native-copy` | `CONTINUE` |
| `FAILED` | `chroma-fill` 与其它 | `CONTINUE_SKIP_DISPLAY` |
| `OUT_OF_MEMORY` | — | `RESTART` |
| `DEVICE_LOST` | — | 没有状态（`D3D12_VIDEO_DEC_STATUS_NONE`），设备置已移除 |

## 一帧的结果

```c
struct d3d12_video_dec_result {
   uint32_t status;    /* D3D12DDI_VIDEO_DECODE_STATUS_0020 的取值，设备丢失时为 NONE */
   uint64_t mb_count;  /* 16×16 块的个数；失败时为整帧的同一数 */
   uint64_t fence;     /* 作业在影子上下文上的作业值 */
   uint32_t outcome;   /* 公共层的结局码 */
};
```

宏块数：H.264 取图像参数的宏块宽高；MPEG-1/2 取 `wPicWidthInMBminus1 + 1` 与 `wPicHeightInMBminus1 + 1`；HEVC 取 `PicWidthInMinCbsY`、`PicHeightInMinCbsY` 乘最小编码块边长再按 16 取整；VP9、AV1、MPEG-4 Part 2、VP8 与 JPEG 取像素宽高再按 16 取整。1920×1080 是 120 × 68 = 8160。JPEG 的 `width` 为 0 时编码尺寸不可得，回 0。

## 单测入口

只供单测、驱动代码不用的入口：建块与重绑的计数（`d3d12_video_dec_core_counts`，含跨堆参考导入的次数）、绑定字段的核对、作业槽标记、等待失败注入、接力形态、H.264 表面号表的亮度地址、往作业槽码流块写字节、输出目标的取法、紧凑面表的查询、格式到角色的表（`d3d12_video_dec_roles_of`）与四份结构大小的取法，以及把第二个堆对象接成第一个堆的"另一个堆"的 `d3d12_video_dec_core_test_alias`。
