# 帧提交与同步的设计

上级：[帧提交与同步](README.md)。

## 概述

一帧解码经三个入口交给驱动：开始帧、提交缓冲（可调用多次）、结束帧。开始帧与提交缓冲
把应用交来的 DXVA 结构与码流搬进解码器；一帧内的缓冲集合在结束帧复核，并通过结束帧
出写表、提交到视频上下文。

帧提交在视频上下文上执行，同步牵动 3D 上下文与 CPU。驱动的用户态前端只有 gallium 的
pipe_screen、pipe_context、pipe_resource 三种对象，而提交与同步要用的 kmod 设备、分配
句柄、平面在分配里的偏移、3D 上下文在 kmod 层的组句柄与 VM 栅栏都在 panfrost 内部。
本模块开三个 panfrost 私有取数入口把这几项交出：建视频上下文、32 位映射、驻留与提交
都经 kmod 传输表，等待与信号都经监视栅栏与上下文同步口，不另写一套直接的 `D3DKMT*`
调用。

## 公共层

与 D3D 无关的解码一侧收在 `src/rockchip/vcore/vcore_decode.h`、`vcore_decode.cpp` 与按格式分开的结束帧 `vcore_decode_<格式>.cpp`（静态库
`rkvcore`），提交与视频处理绘制一侧收在 `VideoCore.h`、`VideoCore.cpp`（`d3d10umd` 目录），
`VIDEO_STATE` 的信封与解析、能力查询的汇总行在 `src/rockchip/vcore/vcore_state.h`（`VideoCore.h`
包含它）。D3D11 的视频接口与 D3D9 的 DXVA2 解码共用同一份实现：

| 内容 | 入口 |
|---|---|
| 视频节点上下文的建与拆 | `VideoNodeCtxCreate`、`VideoNodeCtxDestroy` |
| 分配与 32 位映射 | `VideoCoreMap32`、`VideoCoreAllocAndMap`、`VideoCoreReleaseBuffer` |
| 写表提交 | `VideoCoreSubmitFrameTable` |
| 3D → 视频、视频 → 3D 的栅栏等待 | `VideoCoreSyncBeforeDecode`、`VideoCoreSyncAfterSubmit` |
| `VIDEO_STATE` 的解析与回填长度门槛 | `VideoCoreParseVideoState` |
| 视频处理的绘制 | `VideoCoreVp.h` 的 `VideoCoreVpChannelsCreate`、`VideoCoreVpPrepareLayer`、`VideoCoreVpEnsureCompositor`、`VideoCoreVpDestroyCompositor`、`VideoCoreVpBlt`（`VideoCoreVp.cpp`） |
| 绘制前后的 pipe 状态保存与还原 | `VideoPipeStateSave`、`VideoPipeStateRestore` |
| 10 位输出（P010）的转换 | `VideoCoreB10Convert`、`VideoCoreB10Destroy`、`VideoCoreB10Desc` |
| 设备丢失的上报口 | `VideoCoreLostSink`（回调加不透明上下文） |

其中五组入口的实现在 kmod 的 C 层 `src/panfrost/lib/kmod/pan_wddm_kmod_video_core.c`
（头文件同名 `.h`，由 `libpankmod_lib` 编译）：视频节点上下文的建与拆
（`VideoNodeCtxCreate`、`VideoNodeCtxDestroy`）、32 位映射（`VideoCoreMap32`）、两个
视频节点之间的接力（`VideoCoreChainFence`）、写表提交（`VideoCoreSubmitFrameTable`
的提交本身）与 CPU 等栅栏（`VideoCoreCpuWait`）。那一层只用 kmod 的单步入口
（`pan_wddm_kmod_video_*`、`pan_wddm_fence_*`）、主仓库的契约头、mesa 的
`util/u_atomic.h`（按调用点计数的原子操作）与 `util/os_time.h`（等待的上限），不包含
gallium 与 `d3d10umd` 的头，D3D12 的 C 外壳与 D3D11、D3D9 共用同一份。

`VideoCore.h` 的同名函数是薄包装，签名与返回值的口径不变。日志不在 C 层直接写：C 层
每一项经调用方给的回调表（写一行、限频、设备丢失上报三项），`VideoCore.cpp` 把
`DebugPrintf("%s", 行)`、`d3d10umd_log_slot` 与 `VideoCoreLostSink` 接上去，格式串在
C 层直接给出格式串，因此输出与本层一致。设备丢失的上报口跟前端的设备
走（`lost_ctx`），调用方没有给上报口时 C 层什么都不做，与回调内判"已上报"同一口径。
作业槽环的记账（`JobSlotCommit` 与它失败时那一行）是 C++ 的 `JobSlotRing`，留在
`VideoCore.cpp`：C 层的提交入口回出本帧的栅栏值，调用方先记作业槽、回出结果，次序与
本层一致。前端的 C++ 文件直接包含 kmod 的轻头（`VideoKmod.h` 只做包含：`pan_wddm_fence.h`、
`pan_wddm_kmod_video.h`、`pan_wddm_kmod_video_core.h` 与 panfrost 的 `pan_wddm_video.h`，都只含
标准头与契约头，带 `extern "C"` 守卫），与 C 层共用节点上下文 `pan_wddm_kmod_video_core_ctx`、
回调表 `pan_wddm_kmod_video_core_log` 等同一份类型与原型；公共层的 `VideoNodeCtx` 与
`pan_wddm_kmod_video_core_ctx` 的字段偏移由 `static_assert` 锁住，栅栏按 `struct pan_wddm_fence` 传。

入参只取 `pipe_screen`、`pipe_context`、`pipe_resource`、kmod 设备、视频节点上下文
（`VideoNodeCtx`，含命令缓冲与监视栅栏）与 kmod 栅栏。D3D 一侧的类型留在调用方：

- D3D11：`VideoDecoder.cpp`、`VideoSubmit.cpp`、`VideoCaps.cpp` 调本层。设备丢失经
  `VideoCoreLostSink` 回调 `VideoSubmit.cpp` 的上报函数（置设备的粘滞位、写一行、
  经 `pfnSetErrorCb` 交 `D3DDDIERR_DEVICEREMOVED`），回调自己判是否已上报。绘制一侧
  由 `VideoProcessorBlt.cpp` 的 `VideoVpBlt` 调：入口把 DDI 的输出视图、输入视图与
  流结构换成 `VideoCoreVpBltDesc`（输出状态、每路的处理器状态、输入视图读数与这一
  路的换算结果），逐层准备、合成器的建与拆、颜色管线与绘制在 `VideoCoreVp.cpp`，
  pipe 状态保存还原在本层。
  10 位输出的转换由 `VideoB10.cpp` 的 `VideoB10ConvertAfterDecode` 调：入口保留原
  签名，核对设备与资源之后把 `VideoResource` 的读数换成 `VideoCoreB10Desc`，转换、
  提交点与计数都在本层。
- D3D9：建解码设备时建视频节点上下文；解码器级块与表面走同一套分配与 32 位映射；
  结束帧走同一份写表提交与两向等待。`VIDEO_STATE` 由适配器层按自己的通道读回后交
  `VideoCoreParseVideoState`，可用性判定用 `VideoCaps.h` 的同一组纯函数。DXVA2 视频
  处理与 DXVA-HD 把 DXVA2 的状态换成同一份 `VideoCoreVpBltDesc`，经同一个绘制入口
  输出；P010 输出把 D3D9 视频格式资源的布局与平面别名换成 `VideoCoreB10Desc`，经
  同一个转换入口转换（尚未接入）。

算法与日志行在本层与 kmod 的 C 层一致（日志经上文的回调写出）。能力门槛（`VIDEO_STATE` 的版本与大小是否相符、
两个视频节点是否可用）在 `VideoCaps.h` 的纯函数里，两侧共用，不在别处另写一份。

## 开始帧

三个入口（11.1、2.4、2.4 RS4_0）收的是同一组信息：输出视图、内容密钥，2.4 起另有两个
版本的直方图槽。判定与动作相同。

- 输出视图：入口从视图的私有区取回资源与层范围，检查资源是带 `BIND_DECODER` 的 NV12
  或 P010 纹理、层范围落在数组内（格式与 profile 的对应在建输出视图时已按能力表核过）。整份分配在视频单元一侧的 32 位地址在建视图时映射过一次；
  建视图时视频上下文尚未建立（延后）时，本入口补映射。映射失败时这一帧没有输出地址，
  入口返回 `E_FAIL` 并写原因。
- 内容密钥：`pContentKey` 非空表示受保护内容。本驱动没有保护通路，入口返回
  `E_INVALIDARG`，日志写字段、指针与大小。
- 上一帧未结束：同一解码器上一次开始帧之后没有结束帧时，入口返回 `E_INVALIDARG`，
  日志写本帧已占用的槽号。开始帧通过后，结束帧之前不再接受新的开始帧。
- 直方图：本驱动不报直方图能力。2.4 的两个版本收到非空的直方图请求时忽略，日志写一次
  原因，不拒绝这一帧。
- 亮度地址：给解码单元的亮度地址等于表面基址加「层距 × 层号」，再加层内偏移。NV12 的
  层内偏移是亮度平面的偏移；P010 是紧凑亮度的偏移（解码单元写紧凑区，见
  [10 位输出](../ten-bit/README.md)）。偏移取 `VideoB10State.h` 的 `b10DecodeTarget`，层距
  取 `VideoFormatLayout.h` 的布局。结束帧用这个地址填当前帧的表面项；输出视图或资源销毁时按
  同一个地址清表面号表的项。
- 作业槽：写码流要用作业槽的码流块，因此槽在开始帧定下。选槽前按视频栅栏的当前值回收
  已完成的槽；四槽都忙时 CPU 等最早完成的那一槽，等到了再回收。等待经公共层的
  `VideoCoreCpuWait`，用无限上限（`OS_TIMEOUT_INFINITE`），不会因超时返回：内核对每个
  视频作业有超时，超时或复位时被中止的作业也按失败报完成，栅栏总会到点或被置成饱和值。
  栅栏读到 `UINT64_MAX` 或等待回 `-ENODEV` 时按设备已移除上报一次并返回
  `DXGI_ERROR_DEVICE_REMOVED`；其它失败写原因（`video: CPU wait failed` 或 `refused`，
  每个调用点各自计数，前 3 次写全，之后限频）并返回 `E_FAIL`。这个入口实现在 kmod 的
  C 层，两类行按调用点的字符串常量指针分 32 格计数，表满之后的调用点共用最后一组；
  拒绝一行写对象、字段、栅栏值、设备与栅栏的指针和调用点，失败一行写调用点、栅栏值、
  当前值与返回值。拆解码器、VP9 的恢复、
  AV1 的 CDF 取回与接力失败后的等待、表面解映射前的等待都经同一个入口。

## 提交缓冲

三个入口（11.1、2.0 的 `DESC1`、2.4 的 `DESC2`）的差异只在字段：11.1 多宏块范围与
宽高行距，2.0 起有子样本映射，2.4 起有两个条带块计数 [SDK: um/d3d10umddi.h]。三者
归一成同一份内部描述，判定与复制只有一份。

拒绝的条件与返回值：

- 类型不在本格式收的几类：返回 `E_INVALIDARG`，日志写类型值。H.264、HEVC、VP9、AV1
  与 VDPU121 的六种旧格式收图像参数、量化矩阵、片控制、码流四类；JPEG 类格式收图像
  参数、量化矩阵、码流与霍夫曼表，不收片控制。`UNKNOWN`（0）与 2、3、4、8、9 属于
  其它编码格式的缓冲。
- 带 IV（`pIV` 非空或 `IVSize` 非零）、带子样本映射、部分加密（11.1 的布尔位或加密块
  信息非零、2.4 的两个条带块计数非零）：返回 `E_INVALIDARG`，日志写对应字段与取值。
  本驱动只收明文短片格式。
- 数据大小为 0：返回 `E_INVALIDARG`。
- 描述的偏移加大小越过源缓冲的字节数：返回 `E_INVALIDARG`，日志写偏移、大小与缓冲
  字节数。
- 数据比驱动内部的落点大：返回 `E_INVALIDARG`，日志写数据大小与容量。

复制：

- 图像参数、量化矩阵、片控制复制进解码器的本帧状态。容量分别是解码库结构的字节数；
  片控制的容量是片数上限乘片结构字节数。
- JPEG 类格式的图像参数、量化矩阵与霍夫曼表复制进本帧状态的另外三块（`DXVA_PicParams_MJPEG`
  64、`DXVA_QMatrix_MJPEG` 512、`DXVA_HuffmanTable_MJPEG` 2,176 字节），容量是三个
  结构的 `sizeof`；片控制没有落点。
- 码流复制进本帧作业槽的码流块，容量是该块的字节数（缓冲信息报告给运行时的同一公式）。
- 每帧只收一份码流：同一帧的第二份码流会覆盖第一份在作业槽码流块里的内容，解码的
  帧就不完整。入口按原因拒绝第二份，返回 `E_INVALIDARG`，日志写已有的份数、帧序号、
  作业槽号与第二份的偏移和大小，不静默覆盖。
- 源缓冲是应用写入、驱动读出的解析缓冲，读映射取 `PIPE_MAP_READ | PIPE_MAP_UNSYNCHRONIZED`。
  码流块的写映射取 `PIPE_MAP_WRITE | PIPE_MAP_UNSYNCHRONIZED`：码流块在建解码器时
  已映射到视频单元的 32 位地址，丢弃式映射会让 gallium 换掉后备 BO，登记过的地址随之
  失效。
- 每份缓冲按类型记账（份数与最近一次的大小）。结束帧按 [解码器状态的设计](../decoder/design.md)
  的缓冲集合规则复核本帧收到的集合：图像参数、片控制、码流各恰好一份，量化矩阵可缺。

### 缓冲集合规则

缓冲集合的判定只有一处（`VideoDecoderState.h` 的 `BufferSetRule`、`CheckBufferSet` 与结束帧复核用的 `CheckFrameBuffersFor`），D3D11 与 D3D9 都经过它；各格式只给自己的规则：

- 图像参数、码流各恰好一份，码流非空。
- 量化矩阵与霍夫曼表：规则的 `qmSize`、`huffSize` 非 0 时收这一类，可缺、至多一份，大小等于本格式的结构；为 0 时本格式没有这一类，带了按不收的类型拒绝（量化矩阵按 `quantMatrix`，霍夫曼表按 `bufferType`）。
- 片控制：`noSlice` 为假时恰好一份，大小是 n × 片单元且片数在 1 与每帧上限之间；`noSlice` 为真时本格式没有片控制（JPEG），带了按不收的类型拒绝，也不要求片控制、不判片数。
- 结束帧的复核按类型记账（`FrameBuffers`）拼出逐描述的清单，交同一份核对判；多份的类按各原因给出份数，大小类给出给定的大小。

JPEG 类格式（rkjpegd 的六个 profile）的规则在 `VideoJpegState.h` 的 `JpegBufferSetRule`：图像参数 64、量化矩阵 512、霍夫曼表 2,176 字节，没有片控制。收哪些类型由解码器的格式定：`SubmitBufferTypeAcceptedFor` 对 JPEG 收图像参数、量化矩阵、码流与霍夫曼表（DDI 类型 10），不收片控制；其余格式沿用 `SubmitBufferTypeAccepted` 的四类。API 一侧的霍夫曼表类型是 9，运行时换算成 DDI 的 10。

拒绝行的字段名：量化矩阵多于一份与大小不符是 `quantMatrix.count`、`quantMatrix.size`；霍夫曼表是 `huffmanTable.count`、`huffmanTable.size`。

日志：前缀 `video:`，拒绝写对象、字段与取值；同一原因每个解码器只写第一次。无法取得
解码器状态（开始帧之前）时退回全局限频。

## 结束帧

入口没有返回值（DDI 的原型如此），成功时不通知运行时。一帧解不了时也不通知：这一帧
跳过，不提交作业，输出表面保持上一次的内容，运行时认为它成功。依据是视频解码结束帧的
DDI 文档：它既没有返回码，也不列出可经 `pfnSetErrorCb` 交回的错误，属于"不应出现任何
错误"的一类；运行时不认的错误一律判为致命，先记 Dr. Watson，再主动移除设备（等同返回
`D3DDDIERR_DEVICEREMOVED`）。原因照旧写一行。设备已移除时仍经 `pfnSetErrorCb` 交
`D3DDDIERR_DEVICEREMOVED`。

依据：[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md
的错误分类表与"运行时判定为致命后丢失设备"一段]。

入口 `VideoSubmitEndFrame` 先做与格式无关的判定（解码器、设备已移除、开始帧已来），
再把本帧收下的缓冲交给解码器公共层的 `VideoCoreDecEndFrame`（`src/rockchip/vcore/vcore_decode.h`），
由它按解码器的编码格式分到 H.264、VP9、AV1 与 HEVC 四条骨架、VDPU121 的六种旧格式
与 rkjpegd 的六个 JPEG 类格式。交过去的是一份
`VideoCoreFrameIn`（作业槽、帧序号、本帧四类缓冲的落点与记账、片数上限）与一份 `VideoCoreFrameSink`（取输出目标、P010 转换、色度填充、记栅栏值、旧格式的两个拷贝回调与设备丢失的上报口）。D3D9 的 DXVA2
解码走同一个入口，各条骨架与日志行只有一份。公共层要用的 gallium 与 kmod 入口不在这里
每帧交，而是建解码器时定下的接点表 `VideoCoreOps`（与解码器对象一起存，表在
`src/gallium/frontends/d3d10umd/video/VideoCoreDecodeOps.cpp` 一份，D3D11 与 D3D9 共用）：
建块与放块、CPU 映射与解映射、读栅栏、CPU 等栅栏、两向等待、写表提交、两个节点之间的
接力、写一行与限频。`VideoCoreFrameSink` 里与 D3D 对象有关的部分每帧交一次：

- 输出目标：建视图时延后的 32 位映射在这里补上，再经 `VideoB10TargetPlanes` 取这一层
  给解码单元的亮度与色度地址、行距与对齐高度：NV12 是它自己的两个平面，P010 解码
  纹理是紧凑区（`compact` = 1），YUY2 是唯一的打包平面（色度地址给 0，库的色度偏移
  固定 0）。当前帧与参考帧的地址、行距与对齐高度都按它取，不取
  资源布局的 `row_pitch`（P010 的 `row_pitch` 是 P010 平面的行距）。公共层要的是纹理
  自己的两个平面时（AV1：后处理器能直接写 P010），两种格式都取纹理的两个平面，
  `compact` = 0。
- P010 转换：视频 → 3D 的等待排上（或 CPU 已等到本帧完成）之后调
  `VideoB10ConvertAfterDecode`，位深与交给库的相同；转换失败时回非 0。
- 色度填充（`chroma_fill`）：JPEG 类格式的 4:0:0 图由硬件只写亮度，这一项在 3D 上下文
  把输出视图那一层的 R8G8 色度别名（`VideoResource::alias[1]`）用 `pipe->clear_texture`
  清成 `(0x80, 0x80)`，清完 flush 并把 3D 上下文 VM 栅栏的提交点记到输出资源
  （`b10_point`）。公共层在 3D → 视频的等待之前调它，填充因而先于视频作业；其它格式
  不调用这一项。
- 记栅栏值：输出资源记本帧的视频栅栏值，并记下写它的视频单元（`fence_unit`，本帧
  解码器的 `CodecHomeUnit`）。视频栅栏按节点各有一份，CPU 访问与解映射按这一项取
  同一份栅栏。

一帧的收尾在公共层只有一份，三段都经接点表的对应项（D3D 一侧的实现就是
`VideoCoreSyncBeforeDecode`、`VideoCoreSubmitFrameTable` 与 `VideoCoreSyncAfterSubmit`）：
3D → 视频的等待（`sync_before`，等不到或
设备丢失时不提交）→ 提交写表（`submit`，栅栏值接在已提交的最高值
之后、记作业槽）→ 视频 → 3D 的等待（`sync_after`；没排上时 CPU 等视频
栅栏到本帧的值）→ 输出目标是紧凑区时转换 → 输出资源记栅栏值。提交本身（栅栏饱和判
设备丢失、栅栏值的算式、提交失败的 NT 码分类与 `video: EndFrame FAIL … field=Submit`
一行）在 kmod 的 C 层，作业槽的记账与"作业栅栏无效"一行留在 `VideoCore.cpp`。提交
之后的两步失败（两种等待都没成立、转换失败）时这一帧报 `FAILED`，应用表面保持上一次
的内容；解码已完成，参考读的是紧凑区，表面号表仍然写回，不置等恢复点。结果分 `OK`、
`REJECTED`、`FAILED`、`OUT_OF_MEMORY` 与 `DEVICE_LOST` 五种，交回运行时的错误由
`VideoCoreEndFrameError` 一处决定（见本节开头）：前四种都不交回，`DEVICE_LOST` 已在公共
层发现的那一步经上报口交过。AV1 的前两段换成节点 2 的绑定，接力到节点 1 之后再走同一
份视频 → 3D 的等待与记栅栏值（见"AV1 的结束帧"）。

### 编码尺寸的界

三种格式在取 colmv 块之前都核本帧的编码尺寸，用 `VideoDecoderState.h` 的
`CheckCodedSize`（按宽高比的一份公共函数，各格式的状态头只从本格式的图像参数取
编码尺寸）。行缓冲块、每号 colmv 块与 VP9 的段图块在建解码器时按描述的样本宽高建，
三种布局函数（`vcodec_layout`、`vcodec_vp9_layout`、`vcodec_hevc_layout`）都先把宽高
按 64 取整，块大小随取整后的宽高单调增。编码宽或高超过取整后的值时，解码单元会写出
这些块的末尾，因此拒绝本帧；等于时收。例如 1920×1080 的解码器收 1920×1088 的编码
尺寸，拒绝 1920×1104。

各格式的编码尺寸：

- H.264：`(wFrameWidthInMbsMinus1 + 1) × 16` 与 `(wFrameHeightInMbsMinus1 + 1) × 16`。
  高是整帧的宏块行数，场图（`field_pic_flag` 为 1）也按整帧算，不减半、不加倍；寄存器
  库（`vcodec_h264.c` 的 `vcodec_layout` 调用与超时分档）同样按整帧算。
- VP9：图像参数的 `width` 与 `height`，逐帧核对。
- HEVC：`PicWidthInMinCbsY`、`PicHeightInMinCbsY` 乘最小 CB（`1 << (log2_min_luma_coding_block_size_minus3 + 3)`）。
- AV1：图像参数的 `width`（超分辨率时是放大后的宽）与 `height`，界是建解码器时的
  布局（`vcodec_av1_layout` 按样本宽高算，不另取整）的 `Width` 与 `Height`：解码器级
  块、每作业块与内部参考面都按这份布局建。字段写 `width` 或 `height`。寄存器库按同一
  界再核一次（`DECODER`）。

H.264 另比 colmv 的字节数。`frame_mbs_only_flag` 为 0（场编码或 MBAFF）时寄存器库关掉
colmv 压缩（`vcodec_h264.c` 写 `COLMV_COMPRESS_EN` 为 0），一帧的 colmv 按场高的块布局再乘 2
（`vcodec_layout_colmv_size(宽, 高, 16, 0)`），比帧编码略大。每号 colmv 块取帧编码与
场编码两种布局中较大的一份（[解码器状态的设计](../decoder/design.md) 的"colmv 块"），
编码尺寸过了上面宽高一关时这一份总放得下：1920×1080 的解码器每号块 2,211,840 字节，
场编码的 1920×1088 要 2,211,840 字节，收；1920×1104 在宽高一关按 `coded height` 拒绝。
结束帧仍按编码尺寸计算场编码要的字节数，超过块的字节数（`SubmitBindings` 的
`colmv_size`）时拒绝，作为最后的检查：块大小与寄存器库的算式日后不一致时，不让解码单元写出
colmv 块的末尾。

拒绝时写一行原因（同一原因每解码器只写第一次）：

```
video: EndFrame REJECT object=video decoder field=<字段> value=<要的值> limit=<界> decoder=<宽>x<高> ...
```

字段是 `coded width`、`coded height` 或 `colmv bytes`（只有 H.264，另写
`frame_mbs_only_flag`）；行尾带帧序号、作业槽与格式标记（VP9 为 `vp9`，HEVC 为
`hevc`）。界为按 64 取整的解码器宽或高，`colmv bytes` 的界为块的字节数。要收更大的
码流，应用侧须按更大的尺寸重建解码器。

H.264 的顺序：

1. 复核本帧收到的缓冲集合（上节的规则，共用的 `CheckFrameBuffersFor`，规则
   `H264BufferSetRule`）。不通过时写原因与四类的份数，本帧不提交。
2. 核编码尺寸（上面"编码尺寸的界"，含场编码的 colmv 字节数）：在建 colmv 块之前，
   超出时写原因拒绝。
3. 更新表面号表：按本帧图像参数的 `CurrPic` 把开始帧记下的输出表面（资源与层折算
   出的亮度、colmv 地址）记到那一号，尺寸与 `field_pic_flag` 一并记入。更新在表的
   一份副本上做，提交成功才写回：失败帧的表面不能留给后续帧当参考。
4. 输出与参考的 32 位映射：输出表面在建视图或开始帧时已映射，这里补齐遗漏的一次；
   参考表面的地址来自表面号表（它们成为当前帧时已映射）。当前表面号的 colmv 块按
   解码器布局首次用时建并映射，库把它的地址写进当前帧的 colmv 基址寄存器。
5. 组库的输入：行距与对齐高度取输出目标（NV12 即资源布局的行距与对齐高度），预留区
   `ResvStart` 与 `ResvSize` 写 0（用户态读不到预留区）；码流块先按片表改排（见
   "片数据的改排"一节），交给库的长度是改排之后的字节数，片表是改排之后的位置与
   字节数；私有表的 GPU 与 CPU 两处地址取本作业槽的那一份。图像参数与
   片控制的存在、量化矩阵的可缺由第 1 步的复核保证。`StreamCapacity` 取本帧映射的
   码流字节数（不超过码流块）：库核对 16 字节对齐后的长度不超过它、填充段为 0。
6. `vcodec_h264_build` 出写表（`RKG_VID_SUB_PRIV`），同时写私有表的 SPS/PPS、
   RPS 与缩放表。库拒绝时写原因码与短名、字段与取值、`reg` 与 `subcode`（写表核对层
   拒绝时是出错条目的寄存器偏移与核对层的原因码，其它为 0）、帧序号、作业槽、写表
   条数、码流长度与容量。
7. 提交：命令缓冲按整块 64 KiB 交（视频单元不读它的内容，系统的提交入口要求非空），
   私有数据是整份写表。提交之后在视频上下文上 GPU 信号视频栅栏到下一个值，这个值
   记给作业槽（环里的在途作业）、输出资源（CPU 访问前等它）与视频上下文（已提交
   作业的最高值，解码表面解映射前等它）。下一个值是"栅栏已完成值与上下文记的
   最高值中较大的一个"加一（`VideoDecoderState.h` 的 `VideoSubmitFenceBase`），
   每个在途作业因此有自己的值。只按已完成值加一时，前一帧尚未解完就提交下一帧，
   两帧会得到同一个值，等这个值只等到前一帧：作业槽会被过早回收，销毁解码器时
   后一帧还在访问的缓冲会被释放。同一设备的各个解码器共用一个视频上下文与一个
   栅栏，最高值记在上下文里，由各解码器的提交共同推进。
8. 设备已移除（两路）：提交前视频栅栏读到 `UINT64_MAX`；或提交失败且 kmod 提交
   入口交出的 NT 码是 `0xC01E0200`（`STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`）、
   `0xC00002B6`（`STATUS_DEVICE_REMOVED`），或提交后视频栅栏读到 `UINT64_MAX`。
   两路都按设备已移除上报一次（置设备的粘滞位），此后本入口只写日志；其余提交
   失败回 `E_FAIL`。提交失败行写提交返回值、NT 码、提交前后的栅栏值、帧序号、
   作业槽与写表条数。

等恢复点：缓冲集合核对之后的任何失败（输出目标、编码尺寸、colmv、映射、地址、组库
输入、库拒绝、3D → 视频的等待、提交与设备丢失）让这一帧既不提交也不写回表面号表，
后续帧会引用没有解出的表面，解码器因此置"等 IDR 帧"：此后只收 IDR（`nal_unit_type`
为 5 的图像，见 ITU-T H.264 的 NAL 单元类型表），非 IDR 帧写 `nal_unit_type` 的取值与已拒帧数拒绝，
IDR 到来时清除等待。`DXVA_PicParams_H264` 没有 IDR 标志，`nal_unit_type` 取第一片的
NAL 头（片控制的位置之后跳过零与起始码，NAL 头第一个字节的低 5 位）。只认 IDR 是
有意的取舍：只在开头有 IDR、之后靠 I 帧加恢复点 SEI 的码流在一次失败之后会一直被
拒，直到下一个 IDR。提交之后的收尾失败不置等待。日志：

```
video: EndFrame h264 waits for an IDR frame (object=video decoder field=recovery value=wait reason=<原因>)
video: EndFrame REJECT object=video decoder field=nal_unit_type value=1 rejected=<n> frame=<帧> slot=<槽> (h264: waiting for an IDR frame after a failed frame)
video: EndFrame h264 recovery (object=video decoder field=nal_unit_type value=5 rejected=<n> frame=<帧>)
```

库对入参的尺寸约束（行距与对齐高度都是 16 的倍数）在组输入前按资源布局核一遍，
不满足时写字段与取值并拒绝本帧。码流块、私有表与行缓冲交给库的地址超过 4 GiB 时
拒绝本帧并写三个地址：视频单元只取 32 位地址，截断后的地址会指向别的内存。

表面号表里有参考号不在表里时（`BuildH264FrameInput` 的缺失计数非 0），库调用成功
之后写一行，带 `error_ref=` 与选中的错误参考类别：`nearest` 是选中的有效参考，
`gray` 是解码器自有的灰色表面，`current` 是当前帧（没有选中又没有灰色表面时）。
库拒绝时不写这一行。

## VP9 的结束帧

VP9 与 H.264 共用结束帧入口、视频上下文、命令缓冲与同步，只在通用判定之后按
解码器的格式分流：VP9 走公共层的 VP9 结束帧。VP9 的一帧
按下面的次序处理。

1. 作业槽：开始帧已经选定，结束帧只用那一槽。VP9 的作业槽与 H.264 相同（每槽
   一块码流块），没有私有表。输出目标取调用方的输出目标回调。
2. 缓冲集合：图像参数、片控制、码流各恰好一份，没有量化矩阵。图像参数 208
   字节（`DXVA_PicParams_VP9`），片控制恰一项 10 字节
   （`DXVA_Slice_VPx_Short`）；量化矩阵与其它类型、片控制多于一项都拒绝，原因
   带类型值或大小。三种"缺份数"的原因不带份数，日志另写出四类的份数。
3. 取帧：片控制给出这一帧在码流缓冲里的位置与字节数；越出缓冲、或
   `wBadSliceChopping` 不是 0 时拒绝，原因带字段名与两个取值。位置不是 0 时把
   这一段移到作业槽码流块的起点——寄存器库只收 `BSNALunitDataLocation` 为 0
   的片。位深取码流（`BitDepthMinus8Luma + 8`：profile 0 为 8，profile 2 为 10）；
   10 位帧而输出目标是 NV12（没有紧凑区）时在缓冲集合核对之前拒绝，原因带
   `BitDepthMinus8Luma` 与 `profile` 的取值。
4. 表面号表：`CurrPic` 与 `ref_frame_map[8]` 的 `Index7Bits` 是应用给表面的号。
   当前帧在表的一份副本上记入（输出目标的亮度地址、这一号的 colmv 地址、输出目标
   的行距与对齐高度、码流位深、本帧宽高；P010 目标记的是紧凑区），提交成功才写回：失败帧的表面不留作后续帧的
   参考。表里没有、但被 `frame_refs` 点名的号按无效参考取当前帧的地址，不拒绝，
   日志写缺项。输出视图或资源销毁时把对应的号从表里清掉。
5. 32 位映射：输出表面在开始帧已映射（视频上下文晚建时在结束帧补一次）；参考
   表面的地址来自表面号表，它们成为当前帧时已经映射。当前帧的 colmv 块首次用
   作当前帧时按 VP9 布局建一块并映射，地址写进当前帧的 colmv 基址寄存器。建
   colmv 块之前先核本帧的 `width`、`height`（"编码尺寸的界"），超出时写原因拒绝。
6. 组库输入：行距与对齐高度取输出目标（带 `BIND_DECODER` 的纹理按 64 行对齐；P010
   是紧凑区的行距 `align(⌈宽 × 10 / 8⌉, 256)`），
   预留区两项写 0，码流块、每帧块、上下文块、段图块与行缓冲块给视频单元的 32
   位地址；每帧块的 CPU 指针交给库写差分表并清计数区。等关键帧的恢复在这一步
   之后、出表之前做（见第 9 点）。
7. 出写表：`vcodec_vp9_build` 一次出五段。库只在成功时更新跨帧状态；库拒绝时
   写原因码、字段与取值、帧序号与作业槽。
8. 收尾：公共层的一帧收尾，与 H.264 同一份——整块 64 KiB 命令缓冲、整份
   写表，提交之后在视频上下文上 GPU 信号视频栅栏到下一个值，并记给作业槽、输出
   资源与视频上下文；P010 目标（profile 2）在视频 → 3D 的等待之后转成 P010，按
   位深 10 拆包。失败行写提交返回值、NT 码、提交前后的栅栏值与写表条数。
9. 等关键帧：作业槽核对之后的任何失败（输出目标、编码尺寸、colmv、地址、映射、组库输入与库拒绝、提交与等待）都让这一帧既不提交也不写回表面号表，解码器因此置成"等关键帧"（缓冲集合不成立与已在等待中的帧除外；
   同一入口，失败原因另写日志）。此后非关键帧写 `frame_type` 的取值拒绝；关键帧到来时清除
   等待，先重写上下文块的缺省表（帧上下文与段图跟着旧分配一起没了）、把跨帧
   状态清成初值，再出这一帧的写表。重写之前 CPU 等本解码器作业槽环里最后提交
   的栅栏：已提交的帧可能还在读这张缺省表。恢复帧被寄存器库拒绝时重新置位；
   恢复帧的提交再次失败时同样重新置位。

同步的四个方向（3D → 视频、视频 → 3D、视频 → CPU、分页 → 视频）与设备丢失的判定都走本文件
已有的入口，不另建原语。H.264 与 VP9 共用同一条视频上下文与栅栏，各自的解码器
只在自己的作业里读写自己的上下文块与段图块。

## AV1 的结束帧

AV1 与其余格式共用开始帧、提交缓冲、结束帧入口与收尾，按解码器的格式分到公共层的 AV1 结束帧（输入是同一份 `VideoCoreFrameIn`）。AV1 的作业提交到视频节点 2（VDPU981）的上下文，其余同步与解码表面的等待沿用节点 1 的视频栅栏。一帧按下面的次序处理。

1. 作业槽：开始帧已经选定，结束帧只用那一槽的码流块（每槽一块，没有私有表）。
2. 输出目标：调用方的输出目标回调（各格式共用，建视图时延后的 32 位映射在这里补上），要纹理自己的两个平面——后处理器直接写解码纹理自己的两个平面：NV12 纹理写 NV12，P010 纹理写 P010；P010 解码纹理的紧凑区不用，结束帧之后也不做 3D 上下文上的转换。
3. 缓冲集合与帧的取舍：图像参数一份 912 字节、tile 控制一份 n × 16 字节（n 取 1～128）、码流一份（共用的 `CheckFrameBuffersFor`，规则 `Av1BufferSetRule`）；`bitdepth` 与输出纹理的格式不符（8 位要 NV12、10 位要 P010）时拒绝；`CurrPicTextureIndex` 不在 0～127 时拒绝。规则见 [解码器状态的设计](../decoder/design.md) 的"AV1 的一帧"。
4. 取回上一个作业的 CDF：本解码器同一时刻只有一个在途作业。上一个作业的节点 2 栅栏值未到时 CPU 等它（无限上限，失败来自设备丢失），再把 CDF 输出表经 `vcodec_av1_cdf_finish` 取回到它的纹理号的 CDF 副本。等待失败时解码器置"等关键帧"、这一帧不出表。
5. 等关键帧：等待中只收关键帧；关键帧到来时清除等待，表面表各项作废后再解（共用的 `RecoveryWait`）。
6. 输出表面的布局：行距与对齐高度取第 2 步的目标（表面布局的行距，带 `BIND_DECODER` 时对齐高度 align(高, 64)），色度起点 = 行距 × 对齐高度，与表面布局的色度平面偏移同一公式。行距不是 16 的倍数、小于亮度一行的字节数（NV12 为宽、P010 为宽 × 2），对齐高度不是 8 的倍数或小于 align(帧高, 8) 时拒绝。
7. 内部参考与 CDF 副本：当前纹理号第一次用作当前帧时建一块内部参考表面并映射、分配 CDF 副本；三个地址写进表面表的当前项（库要求提交前写好）。
8. CDF 输入表：primary ref 那一帧的 CDF 副本（先存一份快照，第 4 步取回时用）或默认表，经 `vcodec_av1_cdf_prepare` 组装进每作业块的输入表。
9. 出写表：`vcodec_av1_build_ex`（建解码器时的布局经 `DecoderLayout` 交给库）一次出单元 2、格式 17 的写表（218 条）与全局运动、tile 信息、颗粒缓冲，并把码流补零到 16 字节对齐；后处理器格式按输出纹理取（NV12 或 P010）；随后 `vcodec_av1_state_derive` 算本帧的跨帧元数据。预留区两项写 0。库拒绝时写字段名、取值、原因码短名、`reg` 与 `subcode`、帧序号、tile 数与解码器布局的宽高、位深与 tile 列数。
10. 3D → 节点 2：`VideoCoreSyncBeforeDecode`（接点表的 `sync_before`）在提交前 flush 3D 上下文的批次，在节点 2 的上下文上 GPU 等 VM 栅栏到它的提交点（与其余格式同一份，绑定里的上下文句柄、命令缓冲与栅栏换成节点 2 的）。
11. 提交到节点 2：`VideoCoreSubmitFrameTable`（接点表的 `submit`）提交整块 64 KiB 命令缓冲与整份写表，提交之后在节点 2 的上下文上把节点 2 的视频栅栏信号到下一个值 A（最高值记在节点 2 的上下文里）。失败与设备丢失两路的判定与其余格式相同；失败时解码器置"等关键帧"。
12. 写表面表：`vcodec_av1_surface_commit` 把本帧的宽高、`frame_type`、order hint 与 `OrderHints[8]` 等写进当前纹理号一项并置有效；CDF 留到下一次结束帧的第 4 步取回。
13. 节点 2 → 节点 1 的接力：在节点 1 的上下文上 GPU 等节点 2 的栅栏到 A，再把节点 1 的视频栅栏信号到 Y（接在节点 1 已提交的最高值之后）。作业槽记 Y，随后走各格式共用的提交之后的收尾（在 3D 上下文上等节点 1 的视频栅栏到 Y，排不上时 CPU 等到 Y；输出资源 `Resource::video` 的 `fence_value` 记 Y；目标不是紧凑区，不转换）：解码表面的 CPU 访问、拷贝、解映射与 3D 的读取沿用节点 1 的同一套等待，不另写一份。节点 1 的上下文按序执行，Y 到点时本帧与之前的 AV1 作业都已完成。接力的 GPU 等待或信号失败时写一行 `video: EndFrame av1 node 2 -> node 1 fence chain failed (…)`（接力本身在 kmod 的 C 层，这一行按调用方的限频位写第一次），退回 CPU 等 A，输出资源记 0（已经完成）；返回 `-ENODEV` 时按设备已移除上报。

每个解码器第一帧提交成功时写一行（取值是示意）：

```
video: EndFrame av1 decoder slot=0 frame=1 fence=1 node1=3 entries=218 tiles=1 stream=36088 texture=0 primaryRef=255 defaultCdf=1 grain=0 bitDepth=8 outputFormat=103 out=0x10400000 stride=512 aligned=320
```

`fence` 是节点 2 的值，`node1` 是接力后的节点 1 的值；`primaryRef`、`defaultCdf`、`grain` 是寄存器库的出参（primary ref 的纹理号、是否用默认 CDF、是否施加胶片颗粒）；`outputFormat` 是 DXGI 格式号（103 NV12、104 P010）。胶片颗粒由后处理器加在输出上，参考不带颗粒，与 `-av1` 组的判据同一口径。

## HEVC 的结束帧

HEVC 与 H.264、VP9 共用结束帧入口、视频上下文、命令缓冲、同步与收尾，按解码器的
格式分到公共层的 HEVC 结束帧。判定都在 `VideoHevcState.h`（见 [解码器状态的设计](../decoder/design.md)
的"HEVC 的一帧"）。一帧的次序：

1. 作业槽：开始帧选定的那一槽，每槽一块码流块与一份私有表（45,056 字节）。
2. 取地址：输出目标（输出目标回调；Main10 的 P010 目标是紧凑区）与
   `CurrPic` 那一号的 colmv 块（首次用作当前帧时建并映射）。码流块、私有表与行
   缓冲的地址超过 4 GiB 时拒绝并写三个地址。`CurrPic` 无效（`Index7Bits` 为 127）
   拒绝。编码尺寸（`PicWidthInMinCbsY`、`PicHeightInMinCbsY` 乘最小 CB）超过建解码器
   时的样本宽高按 64 取整的值时拒绝（"编码尺寸的界"），写字段（`coded width` 或
   `coded height`）、取值、界与解码器尺寸。
3. 组库输入（`PrepareHevcFrame`）：缓冲集合（图像参数 1 份，范围扩展的大小写
   "range extension is not supported"；量化矩阵 0 或 1 份；片控制 1～min(600, CTB 数)
   项；码流 1 份）→ 码流不超过码流块 → 等 IRAP 帧 → 位深与输出目标（10 位码流要
   P010 目标）→ 片的复制计划（各片段首尾相接移到码流块偏移 0，重算片表；片段
   不完整、越界、乱序或重叠拒绝）→ 表面号表在副本上记入并组库的 128 项表面表。
   任一步不通过时码流块与表都不改，写一行原因（字段、取值、四类份数、码流长度）。
   片段真的前移过时写一行（原片表首片的位置、片数、前移前后的长度）；`RefPicList`
   里有效而表里没有的号写一行，由库换成错误参考。
4. `vcodec_hevc_build` 出写表，同时写私有表的 SPS/PPS、参考集与缩放三段；预留区两项
   写 0，超时阈值 0 按像素数分档。库拒绝时写字段、取值、原因码与短名、片数与码流
   长度；库在出参里报出缺失参考（`MissingRefs`）时写一行，带 `error_ref=` 与选中的
   错误参考类别：`nearest` 是最接近 POC 的可用参考，`gray` 是解码器自有的灰色
   表面，`current` 是当前帧（没有可用参考又没有灰色表面时）。
5. 收尾：公共层的一帧收尾（3D → 视频的等待、提交、视频 → 3D 的等待、P010 目标
   按码流位深转成 P010、记栅栏值）。作业槽核对之后的任何失败（输出目标、编码尺寸、colmv、地址、映射、组库输入与库拒绝、提交与等待）都让这一帧既不提交也不写回表面号表，解码器因此置成"等 IRAP 帧"
   （缓冲集合不成立与已在等待中的帧除外）：此后非 IRAP 帧写 `IrapPicFlag` 的取值拒绝，IRAP 帧到来时清除。
6. 提交成功：表面号表写回，当前号记已提交（下一帧把它当参考时 `ColmvValid` 为 1）。
   每解码器第一帧写一行 `video: EndFrame hevc decoder`（作业槽、帧序号、栅栏值、写表
   条数、片数、码流前后长度、pps_id、参考集表写的项、缺失参考位图、表面号、位深、
   是否紧凑区）。

提交缓冲阶段 HEVC 的落点：图像参数按 `DXVA_PicParams_HEVC_RangeExt` 的大小留位（结束帧
才按"范围扩展不支持"拒绝），量化矩阵按 `DXVA_Qmatrix_HEVC`（1000 字节），片控制
`DXVA_Slice_HEVC_Short` 与 H.264 的短片格式同布局、放在同一个落点；每帧片数上限在开始帧按
`HevcSliceControlCap` 定。

## 旧格式（VDPU121）的提交缓冲与结束帧

VDPU121 的六种旧格式与四种已上板格式采用同一条开始帧、提交缓冲与结束帧路径，落点与收尾按
格式分派。缓冲类型仍是图像参数、量化矩阵、片控制与码流四类（VP8 三类，没有量化矩阵），
`CheckSubmitDesc` 的判定不变；类型 10（霍夫曼表）仍拒绝。

落点（`VideoSubmit.cpp` 的 `SubmitState`）：图像参数与量化矩阵是各格式结构共用的一块
联合体，旧格式加上 `DXVA_PictureParameters`（MPEG-1/2）、`DXVA_PicParams_MPEG4_PART2`
与 `DXVA_PicParams_VP8`，量化矩阵加上 `DXVA_QmatrixData`（516 字节）。片控制是一块按
最大单元大小留的存储、按解码器的格式解释，不按格式各留一份数组：H.264 与 HEVC 的短片
格式一项 12 字节、上限 4096，共 49,152 字节；MPEG 系的 `DXVA_SliceInfo` 一项 22 字节、
上限 544，共 11,968 字节；VP8 一项 `DXVA_Slice_VPx_Short`（10 字节）。取较大的一份
（H.264 的 49,152 字节，static_assert 锁定）。每帧片数上限在开始帧按 `VideoDecoderState.h`
的 `SliceControlCapForCodec` 定（MPEG 系 544、VP8 1，不随幅面变；四种已上板格式与起点
相同），片控制一项的字节数按 `SliceControlUnitForCodec`。落点容量（提交缓冲的数据大小
核对）按格式取：旧格式用解码器状态头 `LegacyBufferSetRule` 的图像参数、量化矩阵与片
单元大小，HEVC 用它自己的结构，H.264 与 VP9 沿用 H.264 的上限。

开始帧的旧格式分支：应用表面的 32 位映射不需要（解码单元只写按表面号的原生缓冲，
`VideoDecoderSurfaceMap` 对旧格式直接返回），开始帧改为取输出视图层的 R8 亮度与 R8G8
色度平面别名（`VideoDecoderOutputViewPlanes`；多层数组是建视图时按层另导的单层别名，
见[解码器状态的设计](../decoder/design.md)）留给结束帧的拷贝。结束帧交公共层的回调表
填上旧格式的两个拷贝回调：

- `native_copy`：源是本帧当前号的原生块与布局（公共层给的 `VideoCoreNativeSrc`），目标
  是开始帧取的两个平面别名，画法在公共层（`VideoCoreNativeCopy`，见
  [旧格式解码的设计](../legacy/design.md)）。画完 flush 取 3D 上下文 VM 栅栏的提交点，
  记到输出资源（`Resource::video` 的 `b10_point`）：应用表面最后由 3D 上下文写，CPU 访问
  前的等待取这个点——视频栅栏与 3D 的 VM 栅栏是两条时间线，3D 的提交点不能记进视频
  栅栏值的 `fence_value`，等那个值会等一个到不了的点。
- `block_copy`：MPEG-4 的 N-VOP 把前向参考的原生块整块拷到当前号的原生块（缓冲到缓冲的
  `resource_copy_region`），flush 后的提交点同样记到输出资源。

输出资源记视频栅栏值的回调对旧格式不记（视频单元不写应用表面，`fence_value` 保持没有
视频作业写过它的 0），CPU 访问的等待全部落在 3D 提交点上。销毁输出视图或资源时的清项：
四种已上板格式按亮度地址清表面号表；旧格式的表项存的是按号的原生块地址，按亮度地址
清不到，改按号清（`VideoCoreDecLegacyForget`；D3D11 的表面号与视图层同号，与 D3D9 解码
目标的子资源号同一口径），非旧格式解码器是空操作。

## 片数据的改排

解码单元从码流起点按起始码逐个解析片，不读片表。它要的排法是：各片以三字节起始码
`00 00 01` 开头，按片表次序首尾相接，最后一片之后是零（见
[H.264 寄存器库参考](../../decode-regs/h264/reference.md) 的"码流缓冲"一节）。DXVA 的
短片格式只规定每片在缓冲里的位置（`BSNALunitDataLocation`）与字节数
（`SliceBytesInBuffer`），片与片之间可以有别的字节。结束帧因此在调库之前按片表把
码流块就地改排（`VideoDecoderState.h` 的 `PackSliceData`），片表同时改成新排法里的值。

### 两条调用路径交来的参数

同一段码流经两条路径交给驱动：应用直接调用 D3D11 视频接口，或经 Media Foundation 的
系统 H.264 解码器（`CLSID_CMSH264DecoderMFT`）。两条路径的片数相同，码流缓冲的排法
不同：

| 项 | 直接调用（解码探针的 `-d3d11dec` 组） | 系统 H.264 解码器 |
|---|---|---|
| 一帧一片，片长 298 字节 | 码流 298 字节 | 码流 384 字节（开发板实测） |
| 一帧四片，片长 444、425、484、453 字节 | 码流 1806 字节，四片首尾相接 | 码流 2048 字节（开发板实测） |
| 片的位置 | 0、444、869、1353 | 0、512、1024、1536 [推断] |
| 片与片之间 | 没有别的字节 | 零 [推断] |

- 系统解码器的两个长度都等于"每片各自向上取到 128 字节的倍数"之和：298 → 384；
  444、425、484、453 各取到 512，合计 2048。整帧只在末尾补一次时四片应是 1920 字节，
  与实测不符。片的位置与片间是零由此推出，开发板日志的片表行（见下）用来确认。
- 一帧一片时两种排法只差末尾的零，解码结果相同。一帧多片时系统解码器的排法在片与
  片之间隔着零，改排之前解码单元的输出与期望不符：开发板上 High 档（每帧四片）三帧的
  CRC32 都不对，Main 档（每帧一片）与直接调用的 High 档都对。
- `SliceBytesInBuffer` 是否把补的零计在内，各应用不同；两种写法改排的结果相同。

### 规则

- 一片占 `[位置, 位置 + 字节数)`，终点截到码流末尾。
- 片头：从位置起跳过零，直到 `01`，`01` 之前至少两个零。写出时一律是三字节起始码，
  四字节起始码 `00 00 00 01` 因此也收。
- 片尾：去掉末尾的零。NAL 的最后一个字节不是零（RBSP 以停止位结束，其后的
  `cabac_zero_words` 经防竞争字节转义后以 `03` 结束），去掉的只有补的零。
- 片表之外的字节（第一片之前、片与片之间、最后一片之后）不进新排法。
- 新排法之后直到原码流末尾、以及到 16 字节对齐处的字节清零，不超过码流块：库把码流
  长度向上对齐到 16 交给单元，这一段里不能留下旧帧的起始码。
- 片表的 `BSNALunitDataLocation` 与 `SliceBytesInBuffer` 改成新排法里的值，库的
  "片表之外的片"检查按新排法执行。

片表不能照此改排时，码流块与片表都不动，原样交给库，并写一行原因（每个解码器一次）：

| 字段 | 情形 |
|---|---|
| `bitstream.size` | 没有片，或码流长度为 0 |
| `slice.BSNALunitDataLocation(range)` | 某片的位置不在码流内 |
| `slice.BSNALunitDataLocation(order)` | 某片的位置在前一片的终点之前（片表次序与缓冲里的次序不同，或两片重叠）；就地前移要求片按位置递增 |
| `slice.start_code` | 某片的位置处不是起始码，或起始码之后没有 NAL |

原因行是 `video: EndFrame slice data left as submitted (object=video decoder field=<字段>
value=<那一片的位置> slice=<下标> of <片数> stream=<码流长度> frame=… slot=…)`。库对它自己
能判的情形（第一片的位置不在码流内、片表之外的片）另有拒绝。

改排之前按应用交来的片表核对每一片的片头（H.264 解码寄存器的 `vcodec_h264_check_slices`）。
查出错误时写一行 `video: EndFrame h264 slice header errors 0x<位> (…)`（每个解码器只写第
一次），这一帧仍按原来的写法提交；核对的结果只有 D3D12 的解码统计使用，D3D11 与 D3D9 不读。

### 日志

每个解码器第一帧提交成功时写：

```
video: EndFrame decoder slot=0 frame=1 fence=4 entries=164 slices=4 stream=2048 packed=1806
video: EndFrame slice[0] at 0+512 -> 0+444 chopping=0
```

`stream` 是应用交来的码流字节数，`packed` 是改排之后交给库的字节数。片表行每片一行
（最多八片）：箭头之前是应用交来的位置与字节数，之后是改排之后的值，`chopping` 是
`wBadSliceChopping`。上例的取值是系统解码器把补的零计进字节数时的样子；不计时箭头
之前是 `0+444`。

## 同步

四个方向都不另建同步原语，全部用监视栅栏（`pan_wddm_fence_*`）与 3D 上下文的
同步口（`panfrost_wddm_context_sync`）。3D → 视频与视频 → 3D 两段的实现在公共层
（`VideoCore.cpp` 的 `VideoCoreSyncBeforeDecode`、`VideoCoreSyncAfterSubmit`），由解码器
公共层的一帧收尾调用；视频 → CPU 在
`VideoResource.cpp`。判定是 `VideoDecoderState.h` 的三个纯函数
（`VideoSyncBeforeDecode`、`VideoSyncAfterSubmit`、`VideoSyncBeforeCpu`），电脑上
逐值单测："没有待等的值"（点 0 / 已完成值已到点 / 本帧没有信号值）不等，TDR
饱和值 `UINT64_MAX` 按设备丢失处理，其余有一个尚未满足的点时等待。

- 3D → 视频（结束帧，提交之前）：先 flush 设备的 pipe 上下文，把尚未提交的批次
  排上 3D 上下文的时间线；再经 `panfrost_wddm_context_sync` 的 `QUERY` 取该上下文的
  VM 栅栏最后提交点与已完成值。提交点在前方时，在视频上下文（本次提交的 kmod
  上下文句柄）上 GPU 等 VM 栅栏到提交点；GPU 等待失败时 CPU 等 VM 栅栏到同一点，
  取不到 VM 栅栏或 CPU 等待也不成立时不提交这一帧（写原因，结束帧返回失败）。理由：被覆盖的表面可能正被视频处理器
  或拷贝读取，解码必须在 3D 的工作之后开始。
- 视频 → 3D（结束帧，提交成功之后）：在 3D 上下文的 kmod 组句柄上 GPU 等视频
  栅栏到本帧的值。此后排进 3D 上下文的工作（含尚未 flush 的批次）都在解码完成
  之后执行。等待排不上（取不到 3D 上下文或 GPU 等待失败）时 CPU 等视频栅栏到本帧的
  值，等到之后再排的 3D 工作同样在解码之后；两种等待都没成立时这一帧报失败（已提交，
  不回退）。P010 目标的转换在等待成立之后执行。
- 视频 → CPU（映射、CPU 拷贝、`UpdateSubresourceUP` 之前）：`Resource::video`
  记最后一次写它的视频栅栏值与写它的视频单元（结束帧提交成功时写）。视频栅栏按
  视频节点各有一份，值只在它那一份上有意义：四种已上板格式与 AV1 在 VDPU381，
  JPEG 类格式在 RKJPEGD，因此等待时取 `fence_unit` 那一份栅栏的当前值。每次 CPU
  访问之前 CPU 等
  视频栅栏到该值：等到完成或设备丢失，不设上限（公共层的 `VideoCoreCpuWait`；到点
  照旧访问会读到解码之前的数据），设备丢失交 `CheckDeviceLost` 上报一次。
  `DONOTWAIT` 的映射遇到未满足的点回 `DXGI_DDI_ERR_WASSTILLDRAWING`，不阻塞。
  视频格式资源之间的整份与区域拷贝同样是 CPU 拷贝（panfrost 的
  `resource_copy_region` 是 `util_resource_copy_region`，映射后 memcpy），源与
  目标在分流进视频路径之前各等一次视频栅栏；与暂存资源之间的 CPU 拷贝同样等。
- 3D → CPU（P010 解码纹理，同一组 CPU 访问之前）：P010 的两个平面最后由 3D 上下文的
  转换写。转换画完即 flush，记 3D 上下文 VM 栅栏的提交点（`VideoResource::b10_point`）；
  CPU 访问之前在等视频栅栏之后再等 VM 栅栏到这个点：等到完成或设备丢失，不设上限
  （公共层的 `VideoCoreCpuWait`；到点照旧访问会读到转换之前的数据），`DONOTWAIT`
  的口径同上。
- 分页 → 视频（每一次视频提交之前）：建表面时的驻留（`MakeResident`）与视频映射
  （`MapGpuVirtualAddress`）可能还排在分页队列里，页表项要到分页栅栏到点之后才写好；
  视频单元在这之前访问这些页会出页错误。等的是两类分页点：进程 VM 的分页点（驻留与 3D
  映射，`pan_wddm_kmod_vm_paging_point` 取）与视频映射回的分页栅栏值（命令缓冲的分页
  队列）。前者由 `VideoCoreSyncBeforeDecode` 每一帧经 `panfrost_wddm_video_context_sync`
  交给 kmod 视频层（不论 3D 有没有未完成的点），后者由 kmod 的映射入口自己记下。等待在
  kmod 的提交入口 `pan_wddm_kmod_video_submit` 里：已完成的点不等，其余在本次提交的视频
  上下文上 GPU 等；GPU 等待排不上时 CPU 等，上限 250 ms，超时照旧提交并写一行原因。放在
  kmod 层的理由：D3D11、D3D9 与 D3D12 的视频提交都经这个入口，放在前端只覆盖 D3D11 与
  D3D9；kmod 设备不知道进程 VM，VM 的分页点因此由持有 VM 的 panfrost 驱动交进去。规则、
  判定次序与日志见[提交包与失败处理](../../../umd-common/kmod-win/submission/design.md)
  的"视频提交之前的分页同步"。

清表面号表（输出视图或资源销毁时）不需要另加等待：结束帧已在 CPU 侧按表面号表
组好写表并提交，GPU 不再读主机侧的表；表只在同一调用线程的 Begin/EndFrame 更新。

设备丢失只上报一次（`pfnSetErrorCb` 交 `D3DDDIERR_DEVICEREMOVED`），之后有返回值
的视频入口（开始帧、三个提交缓冲入口、视频处理的绘制入口 `VideoProcessorBlt`）回
`DXGI_ERROR_DEVICE_REMOVED`，无返回值的结束帧只写日志。换码的判定是 `Video.h` 的
`VideoFailureResult`（设备粘滞位为真时把 `E_FAIL` 换成 `DXGI_ERROR_DEVICE_REMOVED`）：
`E_FAIL` 在运行时看来只是这一次入口失败，不会把设备从应用手里摘掉，所以视频处理绘制
入口的设备丢失两路（入口的粘滞检查、执行途中 `VIDEO_DEINT_LOST` 与 `VIDEO_VP_HW_LOST`）
都走它，单测 `d3d10umd_video_core` 的 `test_device_lost_result`。

## panfrost 侧的取数入口

入口在 `drivers/panfrost/pan_wddm_video.c` 与 `pan_wddm_video.h`，前端经 `VideoKmod.h` 包含 `pan_wddm_video.h`、
直接链接（panfrost 档缺了真入口就链接失败）。返回口径与上下文同步口 `panfrost_wddm_context_sync` 一致：
指针型取不到回 NULL，整型回 `-ENOSYS` 或 `-EINVAL`，失败时出参一律清零。三处各取一类
值，逐条写清从屏、从资源、从上下文取的理由与返回内容。

### 由屏取 kmod 设备

`panfrost_wddm_video_kmod_dev` 收 pipe_screen，回 `pan_kmod_dev` 的不透明指针。建视频
上下文、32 位映射、驻留、提交与建拆监视栅栏都以 kmod 设备为第一参（见
[视频上下文](../../../umd-common/kmod-win/submission/design.md)），而这台设备只有 panfrost
从 pipe_screen 内部的 panfrost_device 才拿得到。非 CSF 架构或设备未建时回 NULL，提交
一侧据此走拒绝分支并写原因。

### 由平面别名取分配句柄、分配大小与平面偏移

`panfrost_wddm_video_resource_alloc` 收一个平面别名的 pipe_resource，带出 KMT 分配句柄、
整块分配的字节数与本平面在分配内的起始偏移。一份视频格式资源一份分配，层与平面在分配
内按固定偏移首尾相接，别名指向同一块分配、只有偏移不同。映射一侧按（句柄、大小）指定
要映到视频单元 32 位地址的这块分配、核映射范围不越分配；构造寄存器写表时的表面地址等于
32 位基址加平面偏移。偏移取显式层距导入时记进资源布局的第 0 层起点，即导入侧给的
winsys_handle.offset。别名没有后备 BO 时回 `-EINVAL`。

### 由 pipe 上下文取 3D 上下文句柄与 VM 栅栏

`panfrost_wddm_video_context_sync` 收 pipe_context，带出本上下文在 kmod 层的组句柄与指向
上下文内 VM 栅栏的指针。两条 GPU 时间线的同步不另建原语：3D 到视频方向，被覆盖的表面可能
正被视频处理器或拷贝读取，视频上下文先 GPU 等本 3D 上下文的 VM 栅栏到最后一次提交的点；
视频到 3D 方向，提交之后在 3D 上下文（这个组句柄）上 GPU 等视频栅栏到本帧的值，此后排进
3D 上下文的工作都在解码完成之后执行（调用点见上文"同步"一节）。组句柄与栅栏都在
pipe_context 内的 panfrost_context 里，前端够不到。非 CSF 架构、组未建或已丢失时回
`-ENOSYS`。返回的栅栏指向上下文内的活跃对象，用完即弃，上下文重建后作废。CSF 架构上
（组未建时也一样）本入口另把进程 VM 尚未完成的分页点交给 kmod 视频层，供此后的视频提交
等待（上文"同步"一节的"分页 → 视频"）：只有 panfrost 设备知道 VM。

## 纯软件构建下的空实现

三个入口只在 panfrost 构建里有实现。纯软件构建（panfrost 没编入、前端静态库照样链进
DLL）由 meson 把前端的 `PanfrostStubs.c` 编进去，其中以真入口的名字写的空实现分别回 NULL
或 `-ENOSYS`（包含 `pan_wddm_video.h` 核对签名），与共享表面同步口
`panfrost_wddm_context_sync` 的空实现同在一个文件。panfrost 档不编这个文件。软件屏建设备时
既不交出子对象入口、也不建视频设备，这三个取数入口没有调用者，空实现只保证链接通过。
