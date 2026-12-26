# 视频前端公共层的设计

上级：[视频前端公共层](README.md)。

本文件写公共层的库边界与包含路径、解码器公共层的接点表、kmod 的视频一层、日志回调的接法、
C 外壳、编码的码率状态与 POC 类型 2 改写、构建次序与设计选择。各入口逐项一句用途见 [reference.md](reference.md)，单测见
[testing.md](testing.md)。

## 库的边界

`rkvcore` 是一份静态库，放解码器公共层的实现 `vcore_decode.cpp`（结束帧的分派在 `vcore_decode_endframe.cpp`，各格式的结束帧在 `vcore_decode_<格式>.cpp`，共用声明在私有头 `vcore_decode_priv.h`）、C 外壳的实现 `vcore_c.cpp`、
RGA3 分流判定 `vcore_rga3_route.c`、IEP2 一次运行的编排 `vcore_iep2_runner.c` 与编码的公共层
`vcore_encode.c`；同目录其余文件是仅含类型与内联函数的头。库的包含与依赖仅有下列几项：

| 类别 | 内容 |
|---|---|
| 标准头 | `<stdint.h>`、`<stddef.h>`、`<stdio.h>`、`<string.h>`、`<errno.h>`、`<stdarg.h>`、`<stdlib.h>` |
| Windows SDK | `<windows.h>` 与 `<dxva.h>`；`VideoCaps.h` 用 `dxva.h` 的枚举与结构，包含它之前先有 `<windows.h>` |
| 主仓库契约头 | `rk3588gpu_wddm.h`：转义信封、`rkgpu_video_state` 与写表的 `RKG_VID_SUB_PRIV` |
| 寄存器库的公开头 | `rockchip/vcodec/vcodec_layout.h`、`vcodec_h264.h`、`vcodec_vp9.h` 等，由 `idep_rkvcodec` 提供 |
| 编码库的公开头 | `venc_rc.h`、`venc_h264.h`（`vcore_encode.h` 用），由 `idep_rkvenc` 提供 |

库不包含 gallium 的 `pipe/*` 与 `util/u_inlines.h`、kmod 的 `pan_wddm_*`、d3d10umd 的任何头
（如 `Debug.h`、`VideoCore.h`、`VideoKmod.h`）。当公共层直接调用这些头里的函数时，库就要求链接
gallium 与 kmod，而 D3D12 的前端不链 gallium、视频分配经 kmod、绘制经 PanVK。因此，与 gallium
和 kmod 的全部接点改由调用方填一张接点表，库本身不链这两个库。

代价：调用方要为每个解码器填一张表，并为表准备自己的上下文；库里少一层直连的便利。

## 包含路径

库的包含目录取四项：本目录；`src/rockchip/vcodec`；`src`（源文件里的包含写成
`rockchip/vcodec/…`）；契约头目录（`-I` 加根 `meson.build` 的 `rk3588gpu_drv_dir`）。单测取
三项：本目录；`src/rockchip/vcodec`（寄存器库的向量数据头按裸名包含）；契约头目录。

`idep_rkvcore` 导出本体（`link_with`）、本目录与 `idep_rkvcodec`、`idep_rkrga3`、`idep_rkiep2`、
`idep_rkvenc`：`vcore_rga3_route.h` 包含 RGA3 库的公开头，`vcore_iep2_runner.h` 包含 IEP2 库的
两个公开头，`vcore_encode.h` 包含编码库的两个公开头，链接分别要 `lib_rkrga3`、`lib_rkiep2`、
`lib_rkvenc`。公共层的头不含 d3d10umd 的头，使用者不需要 d3d10umd 的目录；开关读数到种类的
换算在 d3d10umd 的 `VideoCapsWire.h`。

## 回调表与每帧的接点

解码器公共层要用的外部入口分两份，寿命不同。

**接点表 `VideoCoreOps`**（`vcore_decode.h`）在调用方建解码器时定下，与一个解码器的寿命相同，
一份值存在 `VideoCoreDecoder::ops` 里。内容是与资源、栅栏和日志有关的十四项函数指针加一个
`void *ctx`：建一块并做 32 位映射、放一块、CPU 映射与解映射、读某个节点上下文的视频栅栏、
CPU 等栅栏（按节点一份、按提交绑定一份）、3D → 视频与视频 → 3D 两向等待、写表提交、两个视频
节点之间的栅栏接力、写一行日志与限频。表里仅有函数指针、`void *` 与 `stdint` 类型：本层
不认 gallium 的 pipe、kmod 设备与 D3D 设备，D3D12 的 C 前端可以原样填一张表传进来。

**每帧的 `VideoCoreFrameSink`** 由调用方在每次结束帧时给出，装的是这一帧才成立的 D3D 对象：
取输出目标（D3D11 取解码器输出视图的资源与层，D3D9 取 `SetDecodeRenderTarget` 设的资源与
子资源号）、P010 紧凑区转 P010、输出资源记本帧的栅栏值，另带设备丢失的上报口。旧格式另收
两项（其余格式不调用，可以不填；为空时旧格式的帧拒绝，原因已写）：`native_copy` 在
3D 上下文把按表面号的原生块照隐含布局拷进本帧的输出表面（源块与布局见 `VideoCoreNativeSrc`），
`block_copy` 在 3D 上下文做缓冲到缓冲的整段拷贝（MPEG-4 的 N-VOP 把前向参考的原生块拷到
当前号）。JPEG 类格式另收一项 `chroma_fill`：在 3D 上下文把本帧输出的 NV12 色度平面填成
`0x80`，为空时 JPEG 类格式的帧拒绝。

两者分开的理由：接点表是解码器寿命内的资源与同步接点，`VideoCoreFrameSink` 是每帧不同的
D3D 对象。合并成一份时，D3D9 与 D3D11 每帧要多填一组不变的指针，且 C 前端要在一张表里
混放两种寿命的对象。代价：一次结束帧要传两份结构。

并发：同一个解码器对象的调用由调用方串行。D3D11 由运行时按设备串行，D3D9 在设备的 pipe 锁
内。公共层不加锁，也不建自己的线程。

## 主上下文按格式取与旧格式的块

解码器的主上下文（`node_home`）按格式取单元（`VideoCaps.h` 的 `CodecHomeUnit`）：H.264、
HEVC 与 VP9 在 VDPU381 上，VDPU121 的六种旧格式在 VDPU121 上；32 位映射、作业槽环、提交
绑定与输出资源的栅栏值一律按它做。作业上下文（`node_job`）是作业所在单元的上下文：
H.264、HEVC、VP9 与六种旧格式的作业就落在主单元上，两份是同一个对象；AV1 在 VDPU981 上，
作业经接力栅栏接到主上下文。建立时按格式核对：AV1 要求两份不同，旧格式要求两份是同一份
（字段 `node_job`），不符拒绝。

旧格式（MPEG-1/2、MPEG-4 Part 2 与 VP8）的块走与四种已上板格式同一条 `core_build_slots`
路径：四个作业槽各一块码流（大小照 H.264 的公式）与一块 4,096 字节的辅助块（MPEG-1/2 的
量化表 256、MPEG-4 的量化表 128、VP8 的概率表 1,208 字节都放偏移 0，每帧整段重写，没有
静态首写）；VP8 另建一块分段图，MPEG-4 另建一块直接模式缓冲（解码器级各一块）；没有行
缓冲与 colmv 块。块大小取 `VideoLegacyState.h` 的 `LegacyBlockSizes`（`vcodec_vdpu121_layout`
的出参），越界拒绝并写原因。

按 DXVA 表面号的原生缓冲不在建立时建：第一次作当前帧时由 `VideoCoreDecLegacyNativeFor`
建（大小取布局的 FrameSize，照 AV1 内部参考面的懒建），块的 32 位地址同时记进库的表面
号表——库按表项的 Luma 核对当前帧与参考的原生缓冲，提交之前就要写好；表项被
`VideoCoreDecLegacyForget` 清过时重记。释放照建立与懒建的逆序。

解码器堆的块大小之和（`VideoCoreDecHeapBytes`，D3D12 一侧的 DECODER_HEAP_SIZE 与建堆用）
对旧格式给一个值：辅助块 × 4 + 码流块 × 4 + 解码器级块 + 128 × FrameSize（上界）。原生
缓冲不按堆描述的 MaxDecodePictureBufferCount：参考由 DXVA 表面号表达，块随用到的号懒建，
按 128 个号取上界。

旧格式的表面号表存的是原生块地址，不是应用表面的亮度地址：按亮度地址清项的
`VideoCoreDecSurfaceClearLuma` 对旧格式解码器不改表，销毁输出视图或解码目标时改调按号
清项的 `VideoCoreDecLegacyForget`——表项的 Luma 与 MPEG-4 的 VopType 清 0，原生块保留
（同一号复用作当前帧时整块重写）。

## 视频单元表

各视频单元按单元号存（`VideoCaps.h` 的 `VideoUnit`，个数 `VIDEO_UNIT_COUNT` = 8，下标 = 单元号 − 1）。按单元号的数组都按这个个数定长：设备上的上下文槽（`VideoDevice::unit_ctx`）、适配器上的节点映射（`Adapter::video_node_ordinal`、`D3D9VideoCaps::node_ordinal`）、C 外壳的节点映射（`vcore_c.h` 的 `VCORE_C_UNIT_COUNT`）与 D3D12 的读数（`D3D12_VIDEO_UNIT_COUNT`）；使用处的 `static_assert` 与这个个数锁住。

| 单元号 | 单元 | 本驱动怎样用 | 节点名 |
|---|---|---|---|
| 1 | VDPU381 | H.264、HEVC、VP9 的解码作业与主上下文（32 位映射、作业槽环、输出栅栏） | `VDPU381` |
| 2 | VDPU981 | AV1 的解码作业 | `VDPU981` |
| 3 | VEPU580 | 编码核 0 | `VEPU580` |
| 4 | VDPU121 | MPEG-1/2、MPEG-4、H.263、VP8 解码；主上下文在本单元 | `VDPU121` |
| 5 | RKJPEGD | JPEG、MJPEG 解码；主上下文在本单元 | `RKJPEGD` |
| 6 | VEPU121 | 四核 JPEG 编码：用户态不用，名字表里没有名字 | （没有名字） |
| 7 | RGA3 | 视频处理分流：作业上下文按本单元的节点建，表面映射与栅栏按它 | `RGA3` |
| 8 | IEP2 | 硬件去隔行：作业上下文按本单元的节点建，单帧的输入三帧与输出去隔行 | `IEP2` |

单元 6、7、8 不进任何解码或编码的路径：主上下文与作业单元都从能力表的 `unit` 列取（`CodecHomeUnit`、`CodecUnit`），解码器只用 1～5 的两份上下文，编码一侧只用 VEPU580。单元 6 在名字表里没有名字，任何节点都不会映射到它。RGA3 与 IEP2 的上下文只在视频处理第一次用到时建，与解码器共用同一组按单元的槽。

## 去隔行判定与速率转换能力

视频处理的去隔行有两种做法：bob（绘制层在 GPU 上按场取行，一个输入帧出一个输出帧）与
IEP2 的硬件去隔行（I5O2 运动自适应：一次读上一帧、当前帧、下一帧三帧，写顶场帧与底场帧
两个逐行输出）。纯逻辑在 `VideoProcessorState.h` 的 `GetCapsFor`、`GetRateConversionCapsAt`、
`RateConversionKindAt` 与 `ResolveDeinterlaceHw`。

能力表：IEP2 不可用时只有一项速率转换（起点的 bob 项，过去与将来帧数都是 0，`GetCaps`
原样返回）。IEP2 可用时 `GetCapsFor(true)` 的 `rate_conversion_caps_count` = 2：

- 第 0 项自适应：过去 1 帧、将来 1 帧，`conversion_caps` = `kConversionBob |
  kConversionAdaptive | kConversionMotionCompensation`（0xE）。BOB 位表示参考帧不够时用
  bob，DDI 原文规定参考帧不够时用 bob。
- 第 1 项 bob：与起点的一项逐字段相同（过去 0 帧、将来 0 帧、`kConversionBob`）。

`RateConversionKindAt` 给出某一项的做法（有 IEP2 时第 0 项自适应、其余 bob）。调用方建
处理器时记下用的是第几项，判定时经 `DeinterlaceHwRequest` 的 `kind` 传回。

IEP2 可用（`VideoCaps.h` 的 `Iep2Available`）看三条：`0xE08` 读数被认
（`VideoStateAbiOk`）、节点映射里单元 8 有节点序、`VideoVpHw` 的读数不关
（`VpHwAllowed`：只有读到 DWORD 且值为 0 时为关）。不要求 `VideoEnable` 与 `Running`：
这两个读数描述 vdec0，IEP2 的上电链有自己的开关，只在链完成后报节点。

`ResolveDeinterlaceHw` 的判定次序固定：

1. `kind` 不是自适应（按 bob 项建的处理器）：转调起点的 `ResolveDeinterlace`，给了参考帧
   就按 `kDeinterlaceExtraFrames` 拒绝，结果与起点逐字段相同。
2. 自适应：帧格式不在三个值之内拒绝（`kDeinterlaceBadFrameFormat`）；输出帧号超过 1，
   或逐行而输出帧号非 0，拒绝（`kDeinterlaceBadOutputIndex`）；逐行不处理，给了参考帧
   也不拒绝。
3. 隔行：过去或将来帧数为 0 退回 bob（`refs-missing`）；IEP2 不可用
   （`hw-unavailable`）；输入不是 NV12（`format`）；宽或高为 0 或超出 1920 × 1088
   （`size`）；其余交 IEP2。
4. 交 IEP2 时确定场序与输出：顶场优先的输出帧号 0、1 取顶场帧、底场帧，底场优先对调；
   场序寄存器顶场优先写 0、底场优先写 1；参考帧数组按时间次序排列，过去帧取最后一项、
   将来帧取第一项。`base` 的 `interlaced` 为假、`mode` 为 `kBltDeinterlaceNone`，因为
   IEP2 的输出是逐行帧。

退回 bob 时 `base` 等于 `ResolveDeinterlace(frame_format, output_index, 0)`：bob 的场选择
不受参考帧数影响，与起点的结果逐字段相同。退回原因各有一个枚举值（`DeinterlaceFallback`）
与短词（`DeinterlaceFallbackText`）：`refs-missing`、`hw-unavailable`、`format`、`size`；
没有退回时为 `kFallbackNone`。

尺寸上界取 1920 × 1088，与 IEP2 写表库的 `IEP2_MAX_WIDTH`、`IEP2_MAX_HEIGHT` 同值；本头
不包含那个库的头。

给 D3D12 一层的 C 入口是 `vcore_c_vp_get_caps_for`、`vcore_c_vp_rate_caps_at`、
`vcore_c_vp_deint_plan` 与 `vcore_c_iep2_available`。`VcoreCRateCaps` 与
`RateConversionCaps` 同字段；`VcoreCDeintPlan` 把 `DeinterlaceHwPlan` 的 `base` 平铺，
取值与 C++ 一侧同值。判定与取场都在 C++ 一侧，外壳只搬字段。

## rkjpegd 的块与结束帧

JPEG 类格式的主上下文就是 rkjpegd 的上下文，作业上下文与它必须是同一份（字段 `node_job`，
与旧格式同一要求）。块只有四个作业槽：每槽一块码流与一块 4,096 字节辅助块。码流块取缓冲
信息报的码流大小（4096 × 4096 的上界）加 16 字节，余量供库补 `FF D9` 与清 0 到 16 字节
对齐；辅助块的偏移 0 起是 1,280 字节的表缓冲。没有行缓冲、colmv、原生缓冲与跨帧状态，库
每帧独立，参考与当前帧都由应用表面表达，建块因此没有静态首写。尺寸按 `LimitsForCodec`
的 16～4096 核一次。释放走四个作业槽的通用路径。

堆大小（`VideoCoreDecHeapBytes`）对六行给"码流块 + 辅助块，各四份"的和；尺寸越界时返回
失败，与建解码器同一口径。

结束帧（`core_end_frame_jpeg_body`）在公共层独有的两步是：

- 输出目标取 `direct` = 1 的那一层，输出描述由 `JpegOutputDesc` 填并按库的对齐要求先核
  一遍；码流块与辅助块各映射一次。
- `Gray` 为 1（4:0:0 图）时在 `sync_before` 之前调 `chroma_fill`。填充在 3D 上下文上提交，
  `sync_before` 让视频作业等 3D 已提交的工作，次序因此是"先填色度、再执行视频作业"。填充
  失败时报 FAILED、stage `chroma-fill`，不提交。

库没有跨帧状态：失败不置等待，也没有表面号表要写回。回调表缺 `chroma_fill` 时每一帧都
拒绝——本帧是不是灰度图要在调库之后才知道，逐帧判断会让同一解码器的行为随帧变化。

## kmod 的视频一层

`pan_wddm_kmod_video_core.c/.h` 在 `src/panfrost/lib/kmod/`，编进 `libpankmod_lib`，内容是五组
入口：视频节点上下文的建与拆（指定节点上建上下文、命令缓冲与监视栅栏，失败按已建的部分
逆序回退）、分配映射到 32 位视频地址、两个视频节点之间的栅栏接力（GPU 等前一个节点的栅栏，
再在同一上下文上把后一个节点的栅栏信号到接在已提交最高值之后的值）、写表提交（栅栏饱和判
设备丢失、本帧的栅栏值接在已提交作业的最高值之后、提交失败的 NT 码分类）、CPU 等栅栏（按
调用点限频的拒绝与失败两类行）。

日志与设备丢失经调用方给的三项回调：写一行、限频、设备丢失上报。`line` 与 `slot` 用 `ctx`，
`lost` 用 `lost_ctx`：日志口是进程级的，上报口随调用方的设备，两者对象不同。

作业槽环的记账留在 C++ 一侧。`JobSlotRing` 是 `VideoDecoderState.h` 的 C++ 类型，视频一层
回出本帧的栅栏值，由调用方记账，次序是先提交、再记账、最后回本帧的栅栏值。C 层因此不需要
认识作业槽，D3D12 一侧用同一份记账。

这一层单独成文件、不并进 `pan_wddm_kmod_video.c`：那一个文件是经传输表的单步入口，一次仅做
一次内核调用；本层是"几步合成一步、失败怎样回退、写哪一行日志"。分开之后两者的单测边界
清楚：单步入口的单测输入判定与结构，本层的单测整组换掉单步入口，覆盖每一条失败路径。

栅栏值的算式与"同一原因仅写第一次"在两侧各有一份 C 实现（`pan_wddm_kmod_video_core_fence_base`、
`pan_wddm_kmod_video_core_log_once`）与一份 C++ 实现（`VideoSubmitFenceBase`、`VideoLogOnce`）。
C 层不包含那个 C++ 头，两份由单测逐值对照。

## 日志回调的接法

公共层与 kmod 的视频一层都不直接写日志，经调用方给的两项：写一行（已格式化的文字，带结尾
换行）与限频（入参是调用点的计数器，返回这一次写不写）。

- D3D11、D3D9 一侧的写一行接 `DebugPrintf("%s", line)`，限频接 `d3d10umd_log_slot`，写出的行
  因此与该驱动其它日志同一格式、同一开关。
- 解码公共层在私有头 `vcore_decode_priv.h` 里用两个局部宏（公共层各 `.cpp` 共用），把两个写日志的调用点指到表里的两项：
  `DebugPrintf` 改为经 `core_log` 格式化后交 `ops.log`，`d3d10umd_log_slot` 改为交
  `ops.log_slot`。格式串一字不改，格式化缓冲取 4 KiB，与 `DebugPrintf` 的截断口径相同。
- 每原因一位的限频（`VideoLogOnce`）留在公共层；按调用点分格的限频表在 kmod 的视频一层，
  32 格，表满之后的调用点共用最后一组计数。

这样做的理由：公共层不认 D3D 的日志模块，D3D12 有自己的 `d3d12_log`。代价：每条日志多一次
格式化缓冲，两个调用点各多一层间接调用；日志的开关与采样由调用方定，公共层不再统一。

## C 外壳

`vcore_c.h` 用 `extern "C"` 与纯 C 类型给出四组入口：能力（`0xE08` 的信封与读数、节点映射、
专利开关、profile 计划、按格式的尺寸界与像素率界、汇总行）、视频处理（格式表、能力与
速率转换两项、滤镜范围、颜色空间与转换核对、去隔行判定与 IEP2 可用判定）、解码器（建、
拆、选作业槽、结束帧与对象字节数）、格式布局。

`vcore_c.cpp` 的每个函数仅转调 C++ 一侧的同名入口，不加判定：门槛、取舍与次序都在那些头里，
C 一侧与 D3D11、D3D9 经过同一套判定。出参是本层自有的 C 结构，字段与 C++ 一侧同值同序；
`vcore_c.cpp` 用 `static_assert` 核对枚举取值、节点映射的布局、`0xE08` 缓冲的字数与解码结果，
对不上就编不过。

格式布局不另包一层：`VideoFormat.h` 仅用标准头与 `static inline`，按 C 编得过，C 外壳的注释
写明直接包含它。D3D12 的视频纹理布局也取自它：`vfmtComputeD3d12Layout` 与解码布局走同一处
公式（`vfmtFillLayout`），对齐高度取 64 行、紧凑行距传 0，D3D12 前端与三个 D3D 前端的布局因此
只有一份算式（用法见 [视频资源](../../d3d12-video/resources/design.md) 的"布局"）。

解码器一组的入参是不透明指针：`VideoCoreDecoder`、`VideoCoreFrameIn` 与 `VideoCoreFrameSink`
里有 C++ 类型（作业槽环、缓冲集合），由调用方的 C++ 一侧建好并填好后传进来，外壳仅转。
接点表直接复用 `vcore_decode.h` 的 `VideoCoreOps`（已经是纯 C 类型），外壳不另订一份。

代价：C 结构要靠人工与 C++ 一侧保持同值同序。一处取值改动忘了同步时，编译期的
`static_assert` 报出，运行期不报。

## 编码的码率状态与 POC 类型 2 改写（vcore_encode）

`vcore_encode.{h,c}` 是 D3D12 编码与 PanVK（Vulkan Video）编码共用的一层：纯 C，只包含 C 标准头
与编码库的两个公开头 `venc_rc.h`、`venc_h264.h`；不分配内存、不访问设备、不写日志、不加锁。
两端各自保留参数映射（应用的码率参数换成 `VENC_RC_CFG`）、线程判定、日志原文与整份回退。
各入口的入参与返回值见 [reference.md](reference.md) 的"编码的码率状态与 POC 类型 2"。

**两份结构。** `struct vcore_enc_rc` 是一路编码的模型：编码库的 `VENC_RC_STATE`（第一个成员，
偏移 0）加 `configured`。`struct vcore_enc_rc_frame` 是一帧的进度：本帧决定
`VENC_RC_FRAME decision`（交给 `*_ENCODE_EXT` 的 `Rc`、重编与帧结束）加 `started`、`reencoded`
两个标志。模型与本帧进度分开，是因为两端的寿命不同：D3D12 的本帧进度只活一次执行，PanVK
的要跨接点留在会话里。

**状态表。**

| 入口 | 前提与结果 |
|---|---|
| `vcore_enc_rc_configure` | 没配过走 `venc_rc_init`，配过走 `venc_rc_reinit`（保留 `NextIRatio`）；通过置 `configured`、回 `OK`；库拒绝回 `REJECTED`，整份不动 |
| `vcore_enc_rc_frame_start` | 先清 `started`、`reencoded`；没配过回 `NOT_CONFIGURED`（`err` 为 `{REJ_INPUT, "configured"}`）；库拒绝回 `REJECTED`（库把 `decision` 清零）；通过置 `started`、回 `OK` |
| `vcore_enc_rc_reencode` | 没开始回 `NOT_STARTED`（`err` 为 `{REJ_INPUT, "started"}`，原因码不是 0）；已重编过一次回 `LIMIT`；库拒绝回 `REJECTED`，`decision` 不动；不重编回 `OK`；要重编时置 `reencoded`、回 `REENCODE`，`decision` 的 `Qp`、`Ratio`、`CurScaleQp` 已更新 |
| `vcore_enc_rc_frame_end` | 没开始回 `NOT_STARTED`；否则把 `extra_bits` 加进结果的 `FrameBits` 交给 `venc_rc_frame_end`，无论通过与否都清 `started`；库拒绝回 `REJECTED`，模型不动 |
| `vcore_enc_rc_skip` | 本帧已开始时清 `started`、回真（这一帧不进模型）；否则回假 |

**两端把结构放在哪、锁归谁。**

- D3D12：模型在编码器对象 `struct d3d12_video_enc` 的 `rc` 里，旁边的 `rc_cfg` 记它按哪一份
  配置初始化（要不要重配仍由 `d3d12_video_enc_rc_frame_start` 判定）。三个包装
  `d3d12_video_enc_rc_frame_start`、`_reencode`、`_frame_end` 在编码器的 `SRWLOCK lock` 里取独占锁调，
  `d3d12_video_enc_rc_progress` 取共享锁。本帧进度是工作线程栈上的 `struct vcore_enc_rc_frame`，
  一帧执行完即作废；失败的帧只写一行日志，不调 `vcore_enc_rc_skip`。重编判定只在第一遍做
  （`D3D12_VIDEO_ENC_MAX_PASSES` 为 2），`LIMIT` 与 `NOT_STARTED` 在这一侧只是防御。
- PanVK：两份结构按字节内嵌在会话码率状态 `struct panvk_video_enc_rc_state` 的 `model[]` 里：
  模型在前，本帧进度按 8 字节对齐在后。x64、arm64 与 x86 上都是 8,496 + 64 = 8,560 字节，
  容量 `PANVK_VIDEO_ENC_RC_MODEL_BYTES` 为 8,576；`panvk_video_enc_rc.c` 用编译期核对守住容量、
  对齐与模型的偏移 0（单测把这块字节直接当 `VENC_RC_STATE` 读）。CONTROL、帧开始、帧结束、
  重编与丢帧五个接点在会话的编码锁内、工作线程上调。

**`extra_bits` 的两种取值。** PanVK 传应用写在本帧之前的外部编码字节数乘 8
（`precedingExternallyEncodedBytes`）；D3D12 传 0，结果换算已经给出本帧的全部位数。

**POC 类型 2 改写的主机侧。** 码流缓冲（D3D12 是暂存块）的 CPU 映射是写合并、不经缓存，
`venc_h264_slice_poc2` 逐位读片头与片数据，直接在映射上做每字节要多次不经缓存的读。
`vcore_enc_h264_poc2` 因此把片拷进调用方分配的主机工作区，在工作区上改写，通过后整段拷到
目标。工作区按 `vcore_enc_h264_poc2_host_bytes(src_len, dst_cap)` 取，等于 `src_len` 加上界
`min(dst_cap, src_len + src_len / 2 + 16)`：去掉 `pic_order_cnt_lsb` 后 RBSP 不会变长，重新转义时
每个防竞争字节前面至少有两个零字节，`n` 字节的 RBSP 转义后不超过 `n + n / 2 + 1` 字节；超过
目标容量的结果本来就装不下。三种情形：

| 工作区 | 做法 |
|---|---|
| 非空且不小于片长 | 片拷进前段，在后段改写（容量取上界与后段大小中较小的一个），通过后拷到 `dst`；`dst` 可以与 `src` 是同一块 |
| 非空但小于片长 | 回 `REJ_BUFFER`，`Field` 为 `"host"`，`Value` 为工作区的字节数 |
| 空 | 直接调 `venc_h264_slice_poc2`；`src` 与 `dst` 重叠时库按 `REJ_INPUT` 拒绝 |

两端：D3D12 的 `enc_exec_poc2_on_host` 分配工作区，分配失败时交空工作区，在暂存块的前后两半上
直接改写（结果相同，只是慢）；PanVK 的 `enc_slice_rewrite` 分配工作区（超过 32 位或分配失败时
这一帧失败），格式的 `h264_rewrite` 以码流映射同时作 `src` 与 `dst` 调 `vcore_enc_h264_poc2`。

**第二期。** 逐帧的 runner（写表 → 提交 → `0xE0A` 取结果 → 判定 → 重编循环 → 收尾，整改计划
里的 `VcoreEncOps`）叠在这一层上：每一遍调本层的帧开始、重编、帧结束、丢帧与
`vcore_enc_h264_poc2`，映射与缓存维护经回调。两端现有的行为差异（结果判定的闸门、结果换算
失败、用户序号的分配时机、超时语义）在那时统一，本层不改。

代价：PanVK 一侧要靠编译期核对守住按字节内嵌的容量与偏移 0；D3D12 一侧多一层间接调用。

## 构建次序

`src/meson.build` 里，`rockchip/vcodec`、`rockchip/venc`、`rockchip/rga3`、`rockchip/iep2`、
`rockchip/vcore` 五个子目录排在 `panfrost` 之前，条件是 Windows 且至少一档 panfrost 开着：

```
if host_machine.system() == 'windows' and (with_gallium_panfrost or with_panfrost_vk)
  subdir('rockchip/vcodec')
  subdir('rockchip/venc')
  subdir('rockchip/rga3')
  subdir('rockchip/iep2')
  subdir('rockchip/vcore')
endif
```

meson 按书写次序处理 `subdir`，一个目录里声明的依赖仅能被之后的目录取用。而 kmod 视频一层
的单测、`src/panfrost/lib/kmod/meson.build`、D3D12 前端与 d3d10umd 都要取 `idep_rkvcodec`、
`idep_rkvenc`、`idep_rkvcore`。五个目录本身仅引用根 `meson.build` 的 `rk3588gpu_drv_dir` 与
`with_tests`，不引用 panfrost 的任何对象，因此可以提前。

`rockchip/vcore` 排在另外四个之后是硬依赖：`lib_rkvcore` 与 `idep_rkvcore` 要取 `idep_rkvcodec`、
`idep_rkrga3`、`idep_rkiep2` 与 `idep_rkvenc`（`vcore_encode.c` 链编码库），把 vcore 挪到 venc
之前就配置不过。编码库不引用 vcore，两者之间不成环。

代价：这五个库在 Vulkan 主档（panfrost 任一档开着即满足条件）也会配置与编译。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 文档号用新小模块 `VID-D11V-CORE`，归 D3D11 视频接口之下 | 公共层由三侧共用，且从 D3D11 视频接口里抽出，D3D11 是最早的使用者 | 其他做法：用中模块号登记，不必先加一行，但新目录与文档没有归属的小模块。代价：注册表要先加一行并刷新文档树 | [推断] |
| `0xE08` 的请求与解析、能力汇总行的拼法原样移进 `vcore_state.h`，`VideoCore.h` 改为包含它 | 三侧读 `0xE08` 要同一份信封与门槛；汇总行的节点部分三侧同一格式，开发板判读仅认一种；移入不改一字 | 其他做法：D3D12 一侧照 D3D9 的做法另抄信封与拼行（约 80 行两份），以后改一处要记得改另一处 | [推断] |
| 纯逻辑头迁移时不改内容，注释里过时的路径另写一次，迁移本身以逐字相同与重命名相似度核对 | 迁移与改注释混在一起时，无法证明内容未动；注释留旧路径会让读者按旧位置找文件 | 代价：迁移与改注释分两次做，另多一次注释比对 | [推断] |
| 公共层放进不链 gallium 与 kmod 的静态库，接点全经回调表 | D3D12 的 C 前端不链 gallium，视频分配经 kmod、绘制经 PanVK；D3D11、D3D9 一侧的回调实现就是各自的 pipe 与 kmod 调用 | 代价：调用方每个解码器填一张表。其他做法：公共层直接调 gallium 与 kmod，仅 D3D 一侧能用 | [推断] |
| 读数换算放前端一侧（`src/gallium/frontends/d3d10umd/video/VideoCapsWire.h`）、公共层只认种类 | 开关读数的类型 `RegSwitchRead` 属于 d3d10umd，公共层包含它就成了公共层到前端的反向依赖，`src/rockchip/` 与 `libpanvk` 都要带 d3d10umd 的目录；搬走换算的一个函数后公共层只含标准头、Windows SDK 与契约头 | 代价：D3D12 暂借 d3d10umd 的这个头，以后再移入 `win32_umd_common/`。其他做法：把读数类型移进公共层，读数与解析又要跟着搬，牵动三侧前端 | [推断] |
| 三个 rockchip 子目录排到 `panfrost` 之前 | meson 按次序处理 `subdir`，而 kmod 的视频一层、D3D12 与 d3d10umd 要取这三个库 | 代价：Vulkan 主档也会配置这三个库。其他做法：留在 panfrost 之后，kmod 的单测与 D3D12 前端取不到依赖 | [推断] |
| 行为以三条核对：不改期望的单测即过、日志格式串逐字相同、导出表相同 | 三侧共用一条解码路径，能观察到的行为仅有这三类 | 代价：日志行要按原来的格式串逐字写进新单测；导出表要在三个架构上各比对一次 | [推断] |
| 日志经两项回调，格式串不改 | 公共层不认 D3D 的日志模块，D3D12 有自己的 `d3d12_log` | 代价：每条日志多一次格式化缓冲与一层间接调用。其他做法：公共层包含 `Debug.h`，D3D12 无法链接 | [推断] |
| 编码的码率帧级状态机与 POC 类型 2 的主机侧改写收进 `vcore_encode`，参数映射留在两端 | D3D12 与 PanVK 各写过一份同样的 init/reinit、帧开始、重编最多一次、帧结束与丢帧，以及拷进拷出主机内存的改写；两端的参数来自不同的 API 结构，换算各不相同 | 代价：PanVK 一侧按字节内嵌两份结构，要靠编译期核对守容量与偏移 0。其他做法：把换算也收进来，要认 D3D12 与 Vulkan 两套结构 | [推断] |
| 接点表仅用 C 类型，函数与类型保留原名 | C 外壳要原样把表转给 C 前端；保留原名时 D3D11 与 D3D9 的调用点不改名，差异仅在包含行，逐字相同好核 | 代价：类型的名字里仍带 `d3d10umd_viddec` 一类命名空间前缀，读者要靠注释知道它已与 D3D 无关 | [推断] |
