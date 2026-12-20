# 解码直方图与解码时转换的设计

上级：[解码直方图与解码时转换](README.md)。

## 概述

解码单元只输出 NV12 或 P010 的原生画面，本身不出直方图、不做缩放。直方图与转换都在 Mali 上按解码的原生输出做，同在一张 W 专用队列的命令缓冲里、同一帧的解码之后执行。

直方图只读原生输出，按给了缓冲的分量累加计数。转换读原生输出，按视频处理的颜色与几何换算写到应用的输出纹理：本模块拼一份临时的处理器描述，调 `d3d12_video_vp_build_params` 得到两份参数块与绘制计划，再派视频处理的四趟着色器。本模块不含第二份颜色矩阵或缩放算式。

能力回答与录制一帧时的核对取同一份纯逻辑（`d3d12_video_dec_post_rules.h`），回答、收下与拒绝不会各写一份规则。

## 直方图的口径

- 取解码的原生输出（转换之前），各格式相同（见"执行的位置与次序"）。开转换时是 `ConversionArguments.hDrvReferenceTexture2D`，参考纹理为空时是解码器堆自有的原生面；不开转换时是 `hDrvOutputTexture2D`。10 位画面此时已经是 P010：10 位转换在结束帧里先做完。
- 范围是可见区：亮度 `DecodeWidth × DecodeHeight` 个样本，色度 `(DecodeWidth / 2) × (DecodeHeight / 2)` 个样本，U、V 各计一遍。对齐出来的行与列不计入。
- 分箱数 256，计数 32 位，分量 Y、U、V（`Components` 为 0x7）。NV12 与 P010 都不报 A。
- 分箱取存储值右移 `shift`：NV12 的 `shift` 为 0；P010 存的是 `v10 << 6` 的 16 位值，`shift` 为 8，即取 `v10 >> 2`。256 个分箱对 8 位样本逐值一箱，对 10 位样本每 4 个码值一箱。
- 一个分量写 1024 字节（256 个 32 位计数），从应用给的 `Offset` 起。写之前清零，同一缓冲可以每帧复用。`Offset` 按 256 字节对齐，每项从它起留 1024 字节。
- 亮度样本数为解码宽高之积。各格式的尺寸界不同，例如 AV1 宽至多 4096、高至多 2304，HEVC 与 VP9 为 8192 × 4352，H.264 的宽高各至多 16384（`VideoCaps.h` 的 `CodecLimits`）。单帧样本数最大约 2.68 亿个，小于 32 位计数的上限 4,294,967,295，计数不会饱和。
- 解码结局不是 OK 时不算直方图，缓冲内容不改，写一行原因。同一对象与同一原因只写第一次，此后计数。

执行分两趟：清零一趟由一组 64 个调用写 256 个字；累计一趟一组 8 × 8 个调用、一个调用一个样本，先在共享内存的 256 个计数上累加，组末再把每个调用负责的 4 个非 0 计数加进目的缓冲。越出可见区的调用不计数。两趟之间一条"计算写 → 计算读写"的屏障。

为什么取原生输出与这种分箱：能力查询的入参是解码的 profile、宽高与格式，不含转换的输出格式与尺寸，直方图只能按解码一侧的画面定义。分箱数不小于 64 且是 2 的幂、计数位深与饱和规则、偏移 256 字节对齐由 DDI 规定，取哪一幅面与分箱算式没有规定 [SDK: um/d3d12umddi.h:14439-14488] [SDK: um/d3d12umddi.h:19000]。因此本模块取解码的原生输出、可见区与样值的高 8 位 [推断]。API 文档的三处与这一取法一致：直方图能力查询的 `DecodeFormat` 是"the DXGI_FORMAT representing the decode format" [参考: ext-src/ms-sdk-api-d3d12video/sdk-api-src/content/d3d12video/ns-d3d12video-d3d12_feature_data_video_decode_histogram.md:67]；开转换时输出纹理"will contain the post-conversion output" [参考: ext-src/ms-sdk-api-d3d12video/sdk-api-src/content/d3d12video/ns-d3d12video-d3d12_video_decode_output_stream_arguments1.md:51]，参考纹理是"the native decoding output" [参考: ext-src/ms-sdk-api-d3d12video/sdk-api-src/content/d3d12video/ns-d3d12video-d3d12_video_decode_conversion_arguments.md:55]。DirectX-Specs 没有解码直方图与解码时转换的规范文档（`ext-src/DirectX-Specs/d3d/` 只有编码、运动估计、视频处理 LUT 与受保护资源几份视频文档），未查到更明确的规定。

## 解码时转换

输入是解码的原生输出，与直方图同一幅面：格式取解码器堆的格式（NV12 或 P010），颜色空间取 `ConversionArguments.DecodeColorSpace`，尺寸取解码的宽高。

输出是 `hDrvOutputTexture2D` 的 `OutputSubresource`：格式取输出资源，颜色空间取 `OutputColorSpace`，尺寸取 `OutputWidth` 与 `OutputHeight`。这两项只在 `_0041_1` 版的转换参数里有，运行时给的正是这一版 [SDK: um/d3d12umddi.h:16079-16095]。

参考纹理（原生输出）可否为空，API 与 DDI 两侧的规定不同：

- DDI 一侧：`hDrvReferenceTexture2D` 在后续解码需要原生输出时给出，"不需要时给空" [参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3d12umddi\ns-d3d12umddi-d3d12ddi_video_decode_conversion_arguments_0041.md:49-51]。驱动因此收下参考为空的调用，原生输出写进堆内原生面（"两块内存"一节）。
- API 一侧：`pReferenceTexture2D` 只写作"含原生解码输出的资源"，没有写可以为空 [参考: ext-src\ms-sdk-api-d3d12video\sdk-api-src\content\d3d12video\ns-d3d12video-d3d12_video_decode_conversion_arguments1.md:53-55]。D3D12TranslationLayer 与 mesa 的 D3D12 解码开转换时都给非空的参考纹理 [参考: ext-src\D3D12TranslationLayer\src\VideoDecode.cpp:777-783][参考: ext-src\mesa-main\src\gallium\drivers\d3d12\d3d12_video_dec.cpp:651-658]。
- 开发板实测：应用以 `Enable = TRUE`、`pReferenceTexture2D = NULL` 调 `DecodeFrame1` 时，运行时只向驱动查询类 46，不查询类 3 与类 18，也不调 `pfnDecodeFrame`，此后关命令表回 `0x80070057`；同一帧给参考纹理时，运行时先查询类 46、类 3、类 18，再调 `pfnDecodeFrame`。运行时在哪一项核对上拒绝，本机没有运行时源码可查；可能是运行时要按参考纹理的描述填类 3 的查询，参考为空时在这一步之前拒绝 [推断]。应用开转换时因此总要给参考纹理。

判定次序固定，第一处不合即停，与类 3 的能力回答同一份：

1. 输入的格式是 NV12 或 P010（`decode-format`）。
2. 输出的格式是 NV12 或 P010（`output-format`）。
3. 两侧颜色空间与格式对经 `d3d12_video_process_pair_check`（`color-space` 等，见[接口参考](../ddi/reference.md)）。
4. 输出宽高非 0 且都是偶数（`output-size`）。
5. 输出宽高不大于解码宽高（`upscale`）。

缩放只报缩小：`ScaleSupport` 的范围是最小 2 × 2、最大为解码尺寸，`Flags` 为 `EVEN_DIMENSIONS_ONLY`（0x2）。NV12 与 P010 的色度按 2 × 2 取样，输出宽高须为偶数；放大不报。

视频处理的格式表把 P010 列为仅输入（`VideoProcessorState.h` 的 `FormatTableAt`），共用格式对判定对 P010 输出按 `output-format` 拒绝。转换的输出因此实际只落到 NV12。输出着色器对 P010 有打包分支，本驱动不以 P010 作视频处理的输出报出。

换算全部取自视频处理：本模块在栈上拼一份 `struct d3d12_video_processor`（一路输入、无朝向、无滤镜、无 alpha 混合、立体 MONO、输出 alpha 填充 `OPAQUE`），字段与 `d3d12_video_vp_create` 填的相同；一帧的参数里源矩形是 `(0, 0, DecodeWidth, DecodeHeight)`、目标矩形与输出目标矩形都是 `(0, 0, OutputWidth, OutputHeight)`、场类型逐行，平面信息照视频布局填。`d3d12_video_vp_build_params` 交出层参数块、输出参数块与绘制计划。

派发次序与视频处理相同：背景一趟、一层一趟、输出亮度一趟、输出色度一趟；背景、层与输出三类各之后一条"计算写 → 计算读写"的屏障，输出亮度与输出色度之间没有屏障。中间缓冲是 RGBA16F，宽高等于目标矩形的宽高。

两侧颜色空间相同时只换位深：P010 到 NV12 是 `round(v10 / 1023 × 255)`，NV12 到 P010 是 `round(v8 / 255 × 1023)`。2 倍缩小时像素中心的双线性等于 2 × 2 的平均。这两个取值由视频处理的换算给出，本模块不另算。

## 执行的位置与次序

一帧的后处理在工作线程的任务里、结束帧之后、放堆锁之前做一次（`d3d12_video_dec_run` 在结束帧之后调它），此时堆上的工作线程指针有效。记录里既没有直方图也没有转换时不做。次序：

1. 解码结局不是 OK：不做转换与直方图，写一行跳过原因（`field=outcome`），缓冲内容不改。
2. 写关键行（见[接口参考](reference.md)的"日志行"），每种组合第一次写全文。
3. 取原生输出的两个平面。参考纹理为空时取堆内原生面；取不到时结局改 `FAILED`、阶段 `post`。
4. 取一张 W 专用队列的命令缓冲（`d3d12_video_worker_cmdbuf_begin`）。
5. 有转换：派四趟与三条屏障。
6. 有直方图：每个给了缓冲的分量先一趟清零，全部派完再一条屏障；之后每个分量一趟累计。转换与直方图在同一张命令缓冲里，两者之间不需要屏障：直方图读的是原生输出，与转换的输出不相干。
7. 提交并 CPU 等到完成（`d3d12_video_worker_cmdbuf_submit_wait`）。

失败（取命令缓冲、派发、屏障、提交）：结局改 `FAILED`，设备丢失改 `DEVICE_LOST`；阶段改 `post`，写一行原因。解码状态按"已经提交、参考有效"报 `CONTINUE`（`d3d12_video_dec_status_of` 的 `post` 一支），与 10 位转换同一口径。设备丢失另置设备的已移除标记。

各格式的次序相同，都是"先有原生输出，再算直方图、做转换"。原生输出的位置由 `d3d12_video_dec_native_output` 定：开转换时是参考纹理本帧那一层，参考纹理为空时是堆内原生面，不开转换时是输出纹理本帧那一层。解码单元的输出目标、`b10_convert` 的目的、旧格式的拷贝、JPEG 的色度填充、直方图与转换都取它。解码单元的输出目标另要 32 位地址：应用资源取 `d3d12_video_res_va32` 的映射地址，只借用布局与层号；10 位非直写时解码单元写的是紧凑面，不是原生输出，不经它。写这一份的有四条路径，都在后处理之前完成：

| 格式 | 结束帧里写原生输出的方式 |
|---|---|
| H.264、HEVC、VP9、AV1 的 8 位与 AV1 直写 | 解码单元直接写 |
| 10 位非直写 | 解码单元写紧凑面，`b10_convert` 在 W 专用队列上转成 P010 |
| 旧格式（VDPU121） | 解码单元写按表面号的原生缓冲，`native_copy` 在 W 专用队列上按行拷进原生输出，提交并 CPU 等到完成 |
| JPEG | 解码单元直接写；4:0:0 灰度图的色度平面在视频作业之前由 `chroma_fill` 填成 0x80 |

旧格式的拷贝或 JPEG 的填充失败时，结局不是 OK，后处理按第 1 步不做转换与直方图。

直方图与转换放在工作线程上的原因：它们要取 W 专用队列的命令缓冲，而命令缓冲只在工作线程的任务里有效；放进 `ExecuteCommandLists` 的调用线程还要在那里增加一次 CPU 等待。

### 着色器在录制时编好

后处理用到的内部计算着色器在 `pfnDecodeFrame` 追加记录之后、在应用线程上编好（`d3d12_video_dec_post_prepare`）：开转换时编视频处理的背景、层、输出三份，给了直方图缓冲时编 `dec_histogram` 一份。每台设备每份只编一次，之后的帧立即返回。编译不持设备级的锁：编一份的数秒里，同一设备上其他解码器的工作线程仍能取已编好的着色器（查找只取共享锁）。工作线程上的派发只取编好的着色器，持堆锁的这一段只派发并等自己的命令缓冲。

原因：三份视频处理着色器第一次编译在开发板上合计约 8～11 秒（开发板实测：转换的第一帧在工作线程上从 `decode post conv=1` 到 `DecodeFrame exec` 约 11 秒；视频处理第一次 `ProcessFrames` 在应用线程上约 8 秒）。落在工作线程上时整段持着堆锁，同一队列后面的工作都排在它之后，应用对这一批的栅栏等待超过 5000 ms 的上限。录制在 `ExecuteCommandLists` 之前，编译的开销算在录制里，不进栅栏等待。

编译放在第一次带转换的录制里，不放在建解码器与建解码器堆时。建这两个对象时还不知道应用会不会开转换：建解码器的入参只有节点掩码、`D3D12DDI_VIDEO_DECODE_CONFIGURATION_0020`（profile、加密方式、隔行类型）与保护会话，解码器堆的描述也没有转换的字段 [SDK: um/d3d12umddi.h:4417-4422、15312-15330]；转换参数随每帧的 `DecodeFrame1` 给出。在建对象时编译，不开转换的解码器也要多花数秒。

录制时编译失败只写一行原因（`decode post prepare FAIL`），记录仍然追加；工作线程用到时再编一次，仍失败时按"后处理失败"一支改结局与阶段。

## 两块内存

后处理块（`d3d12_video_dec_heap_post_ensure`）保存转换的参数块与中间缓冲，建在解码器堆自有的内存里，CPU 常驻映射。块内三段：

| 偏移 | 内容 | 大小 |
|---|---|---|
| 0 | 层参数块 | 结构 352 字节，前 512 字节留给它 |
| 512 | 输出参数块 | 结构 160 字节，占 256 字节 |
| 768 | 中间缓冲（RGBA16F） | `OutputWidth × OutputHeight × 8` 字节，按 4096 取整 |

第一次转换时建；输出宽或高变大时先 CPU 等这个堆的最后一个作业，再拆旧建新，不缩小。等待失败时旧块与它的 32 位地址都留着，这一帧的后处理失败。拆堆时与其它块一起释放；`keep_va` 为 1 时只摘记录、不解映射。

参数块由 CPU 经常驻映射写入，不经 `cmd_update_buffer`。原因：工作线程上没有命令分配器的临时缓冲；块与堆同寿命，不按帧分配。

堆内原生面（`d3d12_video_dec_heap_native_surface`）是参考纹理为空时解码写入的面。布局与同格式、同尺寸的视频资源相同：行距、对齐高度与平面偏移取视频资源的布局函数，带 32 位地址映射。每个堆一块，第一次要时建，格式与尺寸跟着堆，不随帧变。五处接入：

- 8 位的解码（`dec_sink_target` 的 `direct` 为 0）写它。
- AV1 与 JPEG 的直写（`direct` 为 1，AV1 含 8 位与 10 位）写它。
- 10 位非直写的帧仍写 `CurrPic` 号的紧凑面，由 `b10_convert` 把紧凑面转成它。
- 旧格式的 `native_copy` 把原生缓冲拷进它。
- JPEG 灰度图的 `chroma_fill` 填它的平面 1。

旧格式的这一帧仍可作参考：旧格式的参考按表面号读驱动自有的原生缓冲，与参考纹理无关。其余格式的这一帧不再作参考：应用已经在转换参数里声明不需要参考纹理，解码写的是堆内自有的块，参考改记没有可改记的应用资源。

## 着色器与推常量

`dec_histogram.comp` 是 8 × 8 个调用的一组。推常量 `d3d12_internal_dec_hist_push` 48 字节，偏移为 `src` 0、`dst` 8、`pitch` 16、`width` 20、`height` 24、`mode` 28、`sample_bytes` 32、`sample_stride` 36、`shift` 40、`bins` 44，C 侧与 GLSL 侧逐字段相同，由静态断言锁住。

`mode` 0 清零：只有组 (0, 0) 的 64 个调用参加，第 i 个调用把目的缓冲的第 `4i` 到 `4i + 3` 个字写 0。`mode` 1 累计：一个调用一个样本，样本 `(x, y)` 的字节偏移是 `y × pitch + x × sample_stride`，读 `sample_bytes` 个字节（小端），右移 `shift` 后落进分箱。`bins` 只收 256，其余取值不写。

着色器由 `gen_internal_spirv.py` 离线编成 SPIR-V，码流存进 `d3d12_internal_spirv.h`；推常量的偏移从码流读出，由 `d3d12_internal_shader_test` 核对。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 直方图取解码原生输出（转换之前）的可见区，分箱取样值的高 8 位 | 能力查询的入参是解码一侧的 profile、宽高与格式，不含转换的输出；256 箱对 8 位样本逐值、对 10 位样本每 4 个码值一箱 | 取转换的输出：能力查询给不出那个尺寸与格式；报 64 箱：8 位样本会丢值 | [推断] |
| 解码时转换复用视频处理的换算与着色器 | 视频处理已覆盖 NV12、P010 的格式、颜色空间与缩放换算；解码单元没有直方图与缩放输出 | 为转换另写一份颜色与缩放算式：与视频处理重复，两处结果可能不同；在解码单元里做：硬件没有这一级 | [推断] |
| 参数块与中间缓冲放在解码器堆自有的后处理块里 | 工作线程上没有命令分配器的临时缓冲；块与堆同寿命，不按帧分配 | 每帧从命令分配器分配：工作线程取不到；用 `cmd_update_buffer` 写参数块：工作线程没有列表对象 | — |
| 参考纹理为空时写堆内原生面 | DDI 说明写明参考不需要时给空，驱动按 DDI 的约定收下这种调用，不因此让这一帧失败。应用一侧不能这样调：API 说明没有写 `pReferenceTexture2D` 可以为空，开发板上运行时对参考为空的 `DecodeFrame1` 不调驱动，关命令表回 `E_INVALIDARG`（见"解码时转换"一节） | 参考为空即拒绝这一帧：运行时按 DDI 的约定给空时会被误拒 | [参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3d12umddi\ns-d3d12umddi-d3d12ddi_video_decode_conversion_arguments_0041.md:49-51] |
| 后处理的着色器在第一次带后处理的录制时编好 | 第一次编译要数秒，放在持堆锁的工作线程上会让应用的栅栏等待超时；建对象时不知道会不会开转换 | 工作线程用到时才编：开发板上转换的第一帧超时；建解码器时编：不开转换的解码器也多花数秒；放宽探针的等待上限：驱动一帧的后处理仍停数秒 | 开发板实测 |
| 转换与直方图在同一张命令缓冲里，两者之间不加屏障 | 直方图读原生输出，转换写另一个资源，两者没有读写同一块内存 | 每条派发之间都加屏障：多余的屏障增加每帧开销 | — |
| 直方图在 GPU 上做 | 解码单元没有直方图输出 | 在 CPU 上读回原生面统计：要 CPU 可读的映射，且每帧读回整幅画面 | — |
| 缩放只报缩小、宽高须为偶数 | NV12 与 P010 的色度按 2 × 2 取样，奇数宽高的输出没有完整的色度平面；转换能力的说明把这一项叫 down sampling | 报放大：Mali 一侧能做，但驱动的能力面按解码的用途只报缩小 | [SDK: um/d3d12umddi.h:5102-5104] |
