# 旧格式解码的设计

上级：[旧格式解码](README.md)。

## 概述

VDPU121 单元的 MPEG-1/2、MPEG-4 Part 2 与 VP8（下称三种旧格式）经 D3D11 视频接口与 D3D9 的 DXVA2 接入。两种接口的差别只在 DDI 一层（收缓冲、取输出目标、3D 拷贝回调的实现），格式的判定与状态在解码器公共层只有一份：纯逻辑在 `VideoLegacyState.h`（`src/rockchip/vcore/`，D3D11、D3D9 与 D3D12 三侧共用的目录），建块与日志在 `vcore_decode.cpp`，结束帧（组库输入、提交、N-VOP 的拷贝）在 `vcore_decode_legacy.cpp`，3D 上下文上的拷贝在 `d3d10umd/video/VideoCore.cpp`。

VDPU121 没有行距与色度地址寄存器，输出与参考按"行距 = 宏块宽 × 16、色度紧接亮度"的隐含布局读写（[解码寄存器库：旧格式](../../decode-regs/legacy/design.md)）。解码因此写进按 DXVA 表面号的私有原生缓冲（`PIPE_BUFFER`，字节布局与隐含布局一一对应），作业完成之后由 3D 上下文把原生布局拷进应用的 NV12 表面。旧格式解码器的主上下文与作业上下文是同一个（VDPU121 单元的上下文）：32 位映射、作业槽环与输出栅栏都在它上面，不需要跨单元的接力栅栏。

## 解码器状态

`VideoLegacyState.h` 是三种格式共用的纯逻辑头，不分配内存、不写日志、没有全局可写状态；判定只在成功时改调用方给的表面号表与"等关键帧"状态，拒绝时出参给出字段名与取值。入口按六件事使用它：

- 一帧的缓冲集合：`LegacyBufferSetRule` 给各格式的规则（图像参数、量化矩阵、片控制的单元与每帧上限），判定本身用三种格式共用的 `CheckBufferSet`（`VideoDecoderState.h`）。MPEG-1、MPEG-2 与 MPEG-2 and 1 共用 DXVA 1.0 的三个结构；MPEG-4 换图像参数结构；VP8 换图像参数与片控制结构、没有量化矩阵。
- 图像参数的读取：`MpegPicInfo`、`Mpeg4PicInfo` 与 `Vp8PicInfo` 把三种格式的图像参数归一成一份 `LegacyPicInfo`——当前与参考表面号、关键帧、N-VOP、帧宽高与号越界。
- 库的 128 项表面表：就是寄存器库的 `VCODEC_VDPU121_SURFACE[128]`，不另立镜像。写入、MPEG-4 的 VopType 记录、按 Luma 清项与按号清项都在本头。
- "等关键帧"：`LegacyAdmit` 用四种已上板格式共用的 `RecoveryWait` 状态机（`VideoDecoderState.h`）。
- 各块大小：`LegacyBlockSizes` 调 `vcodec_vdpu121_layout` 取它的出参，不在本头另写算式。
- 组库输入：`PrepareMpeg2Build`、`PrepareMpeg4Build` 与 `PrepareVp8Build` 由本帧的 DXVA 结构、码流块与辅助块的地址、表面表与解码器级块填寄存器库的三个 BUILD_IN。
- 复位窗口内延迟完成的判定：`LegacyV121JobJudge` 比对提交前与栅栏完成后的 `0xE08` VDPU121 计数快照，识别"前序失败作业正在后台复位单元、本次提交被内核按不执行延迟完成跳过"的情形。

### 缓冲集合规则

片控制的每帧上限 544：1920 × 1088 的一幅图有 68 个宏块行，每行至多 8 片。VP8 的片控制一帧恰 1 项 `DXVA_Slice_VPx_Short`。VP8 交了量化矩阵按 `QUANT_MATRIX` 拒，不忽略：VP8 的 DXVA 规范没有量化矩阵缓冲，收到说明宿主走错了格式。量化矩阵对 MPEG 系可缺、至多一份——DXVA 只在矩阵变化时下发（`DXVA_QmatrixData` 的 `bNewQmatrix`），不交沿用上一份，跨帧状态在寄存器库的 `VCODEC_MPEG2_STATE` 里（[解码寄存器库：旧格式](../../decode-regs/legacy/design.md)）。

### 图像参数的读取与表面号

三种格式的表面号口径不同，归一时统一为"号在 0～127 之内有效"：MPEG 系与 MPEG-4 的表面号是 WORD，0xFFFF 表示没有这个参考，128 以上的取值都视为无效；VP8 的号是 `DXVA_PicEntry_VPx` 的 `Index7Bits`（7 位），127 是 DXVA 约定的无效号（`bPicEntry` 为 0xFF 或 0x7F，两种写法同判）。无效的当前号由提交路径拒绝，无效的参考号按库的规则当无效参考。关键帧的判定字段各格式不同：MPEG 系 `bPicIntra` 为 1，MPEG-4 `vop_coding_type` 为 0，VP8 `frame_type` 为 0。N-VOP（MPEG-4 的 `vop_coded` 为 0）不调库——寄存器库对 N-VOP 拒 `NOT_CODED`，硬件没有"复制参考"的作业，结束帧改为在 3D 上下文把前向参考的原生块拷到当前号的原生块。

### 表面号表

表项的 `Luma` 是这一号的原生缓冲的 32 位 GPU 地址，0 表示这个号没有块。清项有两支，口径不同的原因是表项存的不是应用表面的地址：

- 按 Luma 清项：把 Luma 等于给定地址的项整项清 0，与四种已上板格式共用的 `VideoCoreDecSurfaceClearLuma` 同一口径；公共层的这个入口对旧格式解码器不改表（旧格式的表项存的是原生块地址，按应用表面的亮度地址清不到，而且原生块的地址与别的资源的地址可能相同）。
- 按号清项（forget）：公共层入口 `VideoCoreDecLegacyForget`，应用销毁这一号的输出视图或解码目标时调用。旧格式的表项存的是原生块地址，按应用表面的亮度地址清不到；清项因此按号进行。表项清 0，原生块保留：它的内容只被本解码器的表面表引用，同一号复用时下一帧作当前帧整块重写。

MPEG-4 的 `VopType` 在作业提交成功之后由结束帧记到当前表面号（库不写表面表），供后续帧读参考表面的 VopType（寄存器 136 的 `PREV_PIC_TYPE`，[解码寄存器库：旧格式的参考](../../decode-regs/legacy/reference.md)）。

### 等关键帧

提交失败、拒绝或设备丢失之后置位；等待中只收关键帧，收到后清除。旧格式恢复不做"重写缺省表、清跨帧状态"两个动作（VP9 与 AV1 的恢复要做）：MPEG-1/2 的量化表状态由库只在成功时更新，失败后的状态仍是上一个成功帧的；VP8 的分段图由库在关键帧整块清 0，关键帧之前调用方 CPU 等本解码器上一个作业完成；MPEG-4 没有跨帧状态。等待中拒绝非关键帧的原因字段是 `wait-key`，取值是本帧关键帧字段的值，字段本身的 DXVA 名按格式另给（`bPicIntra` / `vop_coding_type` / `frame_type`）。

### 块大小与组库输入

原生块、VP8 分段图、MPEG-4 直接模式缓冲的大小全部来自 `vcodec_vdpu121_layout` 的出参；越界（宽或高小于 48、宽大于 1920、高大于 1088）透传布局层的 `VCODEC_VDPU121_REJ_SIZE`。作业槽辅助块一档 4,096 字节：MPEG-1/2 的量化表 256、MPEG-4 的量化表 128、VP8 的概率表 1,208 字节都放偏移 0；同一解码器的多个在途帧各用各的槽，作业槽环在重用槽之前已等过该槽的栅栏。

组库输入的码流口径：两侧都把整份码流缓冲原样复制到作业槽码流块的偏移 0，`StreamGpu` 取码流块的 32 位地址（8 字节对齐，页对齐的块自然满足），`StreamLength` 取本帧复制的字节数；VP8 另给 `StreamCpu`（码流块的 CPU 映射，库在 CPU 上解帧头）。片位置相对码流缓冲起点，不改。MPEG-1/2 的 `Mode` 按解码器的 profile 映射：MPEG-2、MPEG-1 与 MPEG-2 and 1 三种 profile 分别对应库的 `VCODEC_MPEG2_MODE_MPEG2`、`_MPEG1` 与 `_BOTH`。

## 公共层的块与建立

解码器公共层给旧格式一份跨帧状态：MPEG-1/2 的量化矩阵（库只在成功时更新）、按解码器宽高算的布局（行距、色度偏移与原生块大小），按 DXVA 表面号的原生缓冲与库的表面号表，VP8 的分段图与 MPEG-4 的直接模式缓冲（解码器级各一块），"等关键帧"与最近一次提交的栅栏值（VP8 关键帧之前 CPU 等本解码器上一个作业用）。

建立走与四种已上板格式同一条作业槽路径：先用 `LegacyBlockSizes` 核尺寸（越界写一行原因），四个作业槽各一块码流（大小照 H.264 的公式）与一块 4,096 字节的辅助块（量化表与概率表每帧整段重写，没有静态首写），VP8 另建一块分段图、MPEG-4 另建一块直接模式缓冲，MPEG-1/2 的量化矩阵状态写缺省表。作业就落在主上下文（VDPU121 单元的上下文）上：建立要求作业上下文与主上下文是同一份（字段 `node_job`），与 AV1 的要求相反。

原生缓冲按 DXVA 表面号懒建（公共层入口 `VideoCoreDecLegacyNativeFor`）：第一次作当前帧时按布局的 FrameSize 建一块，之后一直用这一块，随解码器释放；块的 32 位地址同时记进表面号表的这一项——库按表项的 Luma 核对当前帧与参考的原生缓冲，提交之前就要写好（AV1 的内部参考面同一做法）；表项被 forget 清过时重记。解码器堆的大小按上界给：辅助块 × 4 + 码流块 × 4 + 解码器级块 + 128 × FrameSize（D3D12 的堆大小取同一入口）。

结束帧把原生布局拷进应用表面的两件事经回调表交还两侧（四种已上板格式不调用）：`native_copy` 按隐含布局把源块拷进本帧的输出表面（源见 `VideoCoreNativeSrc`：源块资源、FrameSize、Pitch、ChromaOffset 与本帧像素宽高），`block_copy` 做缓冲到缓冲的整段拷贝（MPEG-4 的 N-VOP 把前向参考的原生块拷到当前号）。两次拷贝都排在 3D 上下文上，执行次序与调用次序相同。

## 公共层的结束帧

旧格式的结束帧（`vcore_decode_legacy.cpp` 的 `core_end_frame_legacy`）按下面的次序走，与四种已上板格式同一骨架（主体、外壳、置等待三个函数）：

缓冲集合核对（`LegacyBufferSetRule` 与共用的 `CheckFrameBuffersRule`，`pic`、`qm`、`slices` 是两侧交来的本帧副本）→ 等关键帧判定（`LegacyAdmit`）→ 当前号有效 → 本帧尺寸不大于解码器 → N-VOP 分支 → 当前号的原生块（`VideoCoreDecLegacyNativeFor`）→ VP8 关键帧 CPU 等待 → 32 位地址与码流长度核对 → 映射 → 组库输入（`PrepareMpeg2Build`、`PrepareMpeg4Build`、`PrepareVp8Build`）→ 调库（`vcodec_mpeg2_build`、`vcodec_mpeg4_build`、`vcodec_vp8_build`）→ `sync_before` → 提交 → CPU 等本帧栅栏（见"公共层的结束帧"末段的分路说明）之后 `native_copy` → `record` → 表面表写回。辅助块取本作业槽的 `slot[i].priv`（CPU 指针经 `ops.map`，量化表与概率表放偏移 0）；MPEG-1/2 与 MPEG-4 不映射码流块（库只收码流的 32 位地址），VP8 另映射码流块（库在 CPU 上解帧头）与分段图（关键帧时库经 CPU 指针整块清 0）。

N-VOP（MPEG-4 的 `vop_coded` = 0）不调库、不提交：寄存器库对 N-VOP 拒 `NOT_CODED`，硬件没有"复制参考"的作业。前向参考没有原生块时按 REJECTED 拒（字段 `wForwardRefPictureIndex`）；否则在 3D 上下文把前向参考的原生块整块拷到当前号的原生块（`block_copy`，字节数是布局的 FrameSize），再 `native_copy`、`record`（栅栏值 0，没有要等的作业）。3D 上下文的拷贝排在前一帧的视频 → 3D 等待之后，读到的是已解完的参考。当前号的 `VopType` 记前向参考的值（内容即前向参考的内容）。

VP8 的关键帧在调库之前 CPU 等本解码器最近一次提交完成（`ops.cpu_wait`，等待点是跨帧状态里的最近提交栅栏值）：库在关键帧经 CPU 指针整块清 0 分段图，上一个作业可能还在读它。等待失败报 FAILED（stage `vp8-key-wait`）或设备丢失；失败发生在调库之前，分段图未被清。

提交与收尾走各格式共用的 `core_finish`；`core_after_decode` 在视频 → 3D 的等待之后调用 `sink->native_copy`（源是当前号的原生块与解码器布局的 Pitch、ChromaOffset、FrameSize，宽高是本帧的像素尺寸；MPEG 系的场图按整帧算高）。拷贝失败这一帧报 FAILED、stage `native-copy`：原生块是对的，表面表仍然写回、不置等待（照 P010 转换失败的口径）。

旧格式的拷贝不走上下文档的 GPU 等待（`ops.sync_after`），在提交之后直接 CPU 等本帧的视频栅栏到点再排拷贝（`core_after_decode` 里按 native 是否为 NULL 分路，只有旧格式传 native）。原因：开发板实测（总包 30.0.1121.58，`-d3d11legacy` 与 `-d3d9mpeg2`）HwSch = 0 时上下文档的 GPU 等待（`D3DKMTWaitForSynchronizationObjectFromGpu`）回 0 而没有挡住同一 3D 队列上其后的拷贝批次，拷贝在 VDPU121 作业写完原生块之前读块，读出的输出整帧近全 0（上一轮第三方码流的读数：`d11_mpeg2-sony-ct3` 的第 1、2、3、5、8、9 幅与 `d11_mpeg1-zelda` 第 0 幅；同一码流直接提交逐位正确，x64 探针因模拟层变慢而不复现，`zelda-both` 与 `japad` 各帧因前一作业早已完成也不复现）。CPU 等到点之后才排的工作没有这条竞态，与直接提交一侧"CPU 等栅栏到点再读块"同一口径。四种已上板格式的 P010 转换继续走 GPU 等待（native 为 NULL，行为不变）。

成功之后：表面表写当前号的 Luma（`VideoCoreDecLegacyNativeFor` 在提交前已记，成功路径再写一次使"成功才写回"成立）、MPEG-4 记库出参的 `VopType`、跨帧状态记最近一次提交的栅栏值。提交失败、拒绝（缓冲集合不成立、回调缺失与已在等待中的除外）或设备丢失之后置"等关键帧"，表面表保持提交前的样子。

VDPU121 复位窗口内的延迟完成与原位补提：前序作业在硬件侧报错误位（例如坏码流触发 `0x4DC` bit12 码流错）或超时后，内核 DPC 先上报该作业的完成栅栏、再把单元复位排进系统工作项（`PASSIVE_LEVEL`，含软复位轮询、CRU 复位与重开一组 IOMMU 分页，耗时约百毫秒）。前序解码器销毁时只等它自己已完成的末帧栅栏，紧接新建的下一段解码器首帧若在后台复位完成之前提交，内核提交入口看到本引擎"复位待处理"（`VidResetAsk = 1`）会将该次提交登记为"不执行的延迟完成"（`LegSubmit` 与完成时的 `LegDone` 递增，`LegOk`、`LegStart` 与 `LegReject` 都不变），待后台复位走完放行步后再补报它的栅栏。若前端按栅栏到点直接排 `native_copy`，拷出的就是新建的全 0 原生缓冲（开发板实测：`matrixbench` 末帧报错 `0x4dc = 0x00001001` 之后，`sony-ct3` 首帧 I 场作业 11 与 `zelda` 首帧 I 帧作业 39 均被记为 `0 entry(ies), 0 us, not executed`，前者次场 P 预测读全 0 顶场得 `crc 0x4CBB8C5E`，后者整帧得 `crc 0x837185A0`；两个 CRC 是上一轮第三方码流上的，自制码流换了以后同一现象要按新的期望值核对）。公共层在旧格式每次提交前与 CPU 等完本帧栅栏后经 `VideoCoreOps::v121_counts`（`0xE08` `VIDEO_STATE`）各取一次 VDPU121 计数快照：由 `LegacyV121JobJudge` 判出 `LEGACY_V121_JOB_DEFERRED`（`LegOk`、`LegStart`、`LegReject` 三项增量均为 0）时，说明本次提交未执行且栅栏补报代表后台复位已收尾，当场原位重提同一份写表（上限 `LEGACY_RESET_RETRY_MAX` = 4 次），等到真正执行完成后再做 `native_copy` 与 `record`。连续重提达到上限仍未执行（例如整卡持续处于复位态）时按提交失败返回并置"等关键帧"，不把全 0 原生缓冲拷进应用表面。硬件自身报错的帧（`LEGACY_V121_JOB_FAILED`，`LegFail` / `LegTimeout` / `LegFault` 增长）写一行诊断日志，不让 `EndFrame` 返错（与 DXVA / D3D11 对码流内错误不中断 `EndFrame` 的约定及四种已上板格式一致）。

本帧大于解码器的核对在调库之前：原生块按建解码器时的宽高建，硬件按本帧自己的宏块布局写，按本帧宽高由 `vcodec_vdpu121_layout` 计算的 FrameSize 大于解码器的就拒（字段 `size`，四种已上板格式的 `CheckCodedSize` 同一目的）。回调表缺 `native_copy` 或 `block_copy` 时旧格式的帧拒绝并写原因（不置等待——这是调用方的配置问题，不是帧内容问题；四种已上板格式不调用这两项，不受影响）。

## 拷贝的纯逻辑与着色器

原生块到应用表面的拷贝（公共层经回调 `native_copy` 调起，3D 上下文画两次）的取样算式与绘制规划在 `VideoNativeState.h`（`src/rockchip/vcore/`），片元着色器的 NIR 在 `VideoNativeNir.h`（`src/gallium/frontends/d3d10umd/video/`），两者与 `VideoB10State.h`、`VideoB10Nir.h` 的分法相同：纯逻辑与 CPU 参照在 vcore 的纯头里，只依赖标准头；着色器只用 nir_builder。

源的下标一律按线性字节算，不按二维坐标：原生块是 `PIPE_BUFFER`，字节排布与隐含布局逐字节一一对应（行距 = Pitch，色度紧接亮度），二维别名要另按分配句柄导入资源、还要处理对齐出来的行，线性下标与它一一对应就没有这两件事。`nativeByteIndex` 给出算式——亮度 `y × Pitch + x`、色度 `ChromaOffset + y × Pitch + 2x`（第 0 字节 Cb、其后一字节 Cr，色度的 x、y 是应用色度平面的坐标）；`nativeSample` 是同一算式的 CPU 参照（亮度回 1 字节、色度回 Cb 与 Cr 两个字节），只给单测与排障用。

`nativePlanLayer` 规划一次拷贝的两次绘制：亮度按 R8 目标画宽 × 高，色度按 R8G8 目标画 (宽+1)/2 × (高+1)/2（4:2:0 的有效区域按向上取整，与直接提交一侧读回参照的 `Vp8hI420Md5` 同一口径），目标像素 (x, y) 从 `nativeByteIndex` 的下标起取 1 或 2 个字节。宽与高可以不是宏块对齐的（VP8 的 175 × 143，布局与应用表面按对齐后的 176 × 144 收，图像尺寸只决定画到的有效区域）。核对有两道：宽或高为 0 拒绝；源块装不下着色器会读到的最大下标（色度末像素的 Cr，`ChromaOffset + ((高+1)/2 − 1) × Pitch + 2 × ((宽+1)/2) − 1`，宽高为偶数时与 `(高/2 − 1) × Pitch + 宽 − 1` 相等，布局的色度紧接亮度，这一项大于其余所有下标）按源大小拒绝，拒绝时给出需要的大小与源大小，供拒绝日志写取值。

着色器每个平面一个变体（亮度、色度共 2 个），取字节是对源块 texel buffer 视图的 `txf`（`GLSL_SAMPLER_DIM_BUF`、`R8_UINT`，buffer 维的坐标就是一个线性字节号），输出 uvec4、写 `FRAG_RESULT_DATA0`——亮度第 0 分量是字节，色度第 0、1 分量是 Cb、Cr，未用的分量为 0（P010 转换的着色器同一写法）。下标算式与 `nativeByteIndex` 同式。`Pitch` 与 `ChromaOffset` 不编进着色器：它们随解码器尺寸变，编进去就是一份尺寸一个变体；两个常量从 0 号常量缓冲读（`nir_load_ubo` 块 0 的字节偏移 0 与 4，内容 `{Pitch, ChromaOffset}`），panfrost 按 GL 的约定把 0 号 UBO 当缺省 uniform 块，常数下标的 UBO0 读在编译期推入 FAU 常量（编完的 `info.push` 里就是这两项），不留内存读，也不用一份尺寸编一份着色器。拷贝落在应用的帧之间，常量缓冲的绑定在 `VideoPipeStateSave`/`VideoPipeStateRestore` 之间（panfrost 的视频状态快照含片元常量缓冲），应用的常量缓冲不受影响。取字节与取常量两步在着色器头里都走回调：驱动里是 `txf` 与 UBO 读，单测里换成查表立即数，经 nir_builder 的常量折叠把整段算式折成常量，与 `nativeSample` 逐点比较。片元坐标取 `load_pixel_coord`（整数像素坐标），不取 `load_frag_coord` 再截断。

着色器的算式与规划的下标算式是同一份的两处实现，靠单测锁住：`VideoNativeState_test.cpp` 用参考脚本给的四点下标与布局逐值核对，`VideoNativeNir_test.c` 把 176 × 144 一块假数据（每字节取下标的低 8 位）的亮度 144 行、色度 72 行逐像素与 `nativeSample` 比较，并把 2 个变体照 gallium panfrost 建状态与编缺省变体的次序编出机器码。

## 3D 上下文上的拷贝

拷贝在公共层（`d3d10umd/video/VideoCore.cpp`）实现，入口 `VideoCoreNativeCopy`：一次拷贝的资源读数是 `VideoCoreNativeDesc`（源块资源、布局的 FrameSize、Pitch、ChromaOffset 与本帧的像素宽高，加两个目标平面别名——R8 亮度、R8G8 色度，D3D11 取输出视图层的平面别名、D3D9 取解码目标的平面别名，都由调用方给），画完 flush 并回 3D 上下文 VM 栅栏的提交点（调用方拿它记输出资源的栅栏）。写法与 10 位输出的转换（`VideoCoreB10Convert`）同构，状态对象与计数单独一份（`VideoCoreNative`）：两者的源（紧凑区纹理与 texel buffer）、目标格式（R16/R16G16 与 R8/R8G8）与着色器都不同，合一份要在每个分支判种类，计数也会混在一起。

一次拷贝的次序：规划（`nativePlanLayer`，拒绝时写 `nativePlanFieldText` 的字段与取值，源装不下时另写需要的大小与源大小）→ 源块建 texel buffer 采样视图（`target` = `PIPE_BUFFER`、`format` = `R8_UINT`、`u.buf.offset` 0、`u.buf.size` = FrameSize）→ 着色器与五个状态对象（第一次要画时一次建齐，混合、深度模板、光栅化、顶点元素与采样器的参数和 10 位转换同一份；顶点着色器是只传位置的直通程序）→ `VideoPipeStateSave` → 绑定 0 号常量缓冲 `{Pitch, ChromaOffset}`（经上传器给 8 字节；panfrost 的视频状态快照含片元常量缓冲，还原时写回应用的绑定）→ 两次绘制（亮度画 R8 目标画宽 × 高、色度画 R8G8 目标画宽 / 2 × 高 / 2，两个三角形铺满平面，顶点经上传器交给 0 号顶点缓冲）→ 解绑顶点缓冲 → `VideoPipeStateRestore` → `flush` → 取提交点。

拷贝发生在应用的帧之间，任何遗漏的状态都会改坏应用下一次绘制：状态快照覆盖纹理、帧缓冲、片元状态与片元常量缓冲（与视频处理和 10 位转换同一份快照范围），顶点、外壳、域、几何四个阶段与流输出目标在保存段解绑、还原段写回；顶点缓冲在还原前先解绑（应用一个都没绑时，上传的那块不能留在 0 号槽）。目标平面按第 0 层画满整个别名：调用方给"这一层"的平面别名（D3D11 的输出视图层、D3D9 的解码目标子资源），公共层不取层号。拷贝失败时目标平面保持拷贝前的内容（应用表面保持旧内容，原生块与参考是对的）。

## D3D11 一侧的接线

D3D11 一侧的接线（`VideoDecoder.cpp`、`VideoSubmit.cpp`、`VideoResource.cpp`）与四种已上板格式采用同一条路径，按格式分派，判定的公共部分都在公共层与纯逻辑头：

- 主上下文：建解码器按 `CodecHomeUnit` 取主上下文——VDPU121 的六行取本单元的上下文（`vd_unit_ctx_get`），主上下文与作业上下文是同一个对象；其余格式取 VDPU381 的那一份。节点映射里没有该单元时不建，写对象 decoder、字段单元名、取值 0。
- 应用表面的 32 位映射不需要：解码单元只写按表面号的原生缓冲，应用表面由 3D 上下文写，`VideoDecoderSurfaceMap` 对旧格式直接返回，输出资源的 `fence_value` 也不记视频栅栏值（两种栅栏是两条时间线）；CPU 访问与销毁时的等待取拷贝记下的 3D 提交点（`Resource::video` 的 `b10_point`，与 P010 转换同一字段）。
- 拷贝的目标平面：多层数组资源的资源级别名按第 0 层画，画不到视图指定的层；按旧格式 profile 建在多层数组上的视图在建视图时经 `VideoResourceLayerPlanes` 另导一份这一层的单层平面别名（R8 亮度、R8G8 色度，按层的平面偏移导入，同一分配按句柄去重为同一个 BO），记在视图私有区、随视图放掉；单层资源直接用资源级别名。开始帧经 `VideoDecoderOutputViewPlanes` 取这两个别名，结束帧的 `native_copy` 回调交给 `VideoCoreNativeCopy`，画完的提交点记到输出资源；无法获得平面别名（视图不是按旧格式 profile 建的数组视图）时拷贝拒绝并写原因。
- 收缓冲：缓冲类型与判定不变（图像参数、量化矩阵、片控制、码流四类，VP8 三类）。片表落点与每帧片数上限按格式分派，落点容量用 `LegacyBufferSetRule` 的图像参数、量化矩阵与片单元大小，见[帧提交与同步的设计](../submit/design.md)的旧格式一节。
- `block_copy` 回调：MPEG-4 的 N-VOP 把前向参考的原生块整块拷到当前号的原生块（缓冲到缓冲的 `resource_copy_region`），flush 后的提交点记到输出资源；随后的 `native_copy` 在同一条 3D 时间线上，次序与公共层的调用次序一致。
- 销毁输出视图或资源时的清项：旧格式的表面号表存按号的原生块地址，按应用表面的亮度地址清不到，改按号清（`VideoCoreDecLegacyForget`；D3D11 的表面号与视图层同号，与 D3D9 解码目标的子资源号同一口径）。清项只去掉一个参考项，原生块保留且地址有效——没有清到的项不会吊起已释放的地址，同一号复用作当前帧时下一帧整块重写。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 三种格式共用一个状态头，不分三个格式头 | 表面号表、块大小与"等关键帧"三件事三种格式相同，分开写会写三遍 | 每个格式一个头 | DXVA 1.0 的结构与 VPx 的结构在 DXVA 规范里也是共用一套表面号语义 |
| 表面号表直接用库的 `VCODEC_VDPU121_SURFACE[128]`，不另立镜像 | 库与前端各存一份镜像迟早不同步；库的项只有 Luma 与 VopType 两个有效字段，前端没有要附加的量 | 前端另立一份带 used 位与宽高的表 | `vcodec_vdpu121.h` 的 `VCODEC_VDPU121_SURFACE` |
| 按号清项（forget）与按 Luma 清项两支并存 | 旧格式的表项存的是原生块地址，应用销毁输出视图时按亮度地址清不到 | 只留按 Luma 一支，销毁输出视图时不清项 | 表项语义（本文件"表面号表"一节） |
| 等关键帧复用 `RecoveryWait`，不加重写缺省表与清状态两个动作 | 三种旧格式的跨帧状态都在库或解码器级块里，失败后要么未更新（库只在成功时更新）、要么由库在关键帧整块清 0 | 照 VP9 加 `rewriteDefaults`、`resetState` 两个出参 | `vcodec_mpeg2.h` 的状态更新规则；`vcodec_vp8.h` 的分段图清 0 规则 |
| 块大小只取 `vcodec_vdpu121_layout` 的出参，本头不写算式 | 布局算式与它的依据已写在寄存器库一处；另写一份会漂移 | 本头重算一遍 | `vcodec_vdpu121.h` 的 `VCODEC_VDPU121_LAYOUT` |
| 辅助块一档 4,096 字节、三张表都放偏移 0 | 同一解码器可能有多个在途帧，各槽各用各的；4,096 大于三张表的最大值（1,208），对齐要求（64 字节）由块的分配保证 | 按格式给不同档的辅助块 | `VCODEC_MPEG2_QTABLE_SIZE`、`VCODEC_MPEG4_QTABLE_SIZE`、`VCODEC_VP8_PROBS_SIZE` |
| 组库输入按值返回，不填出参结构 | 三个 BUILD_IN 都是纯 POD，字段指向调用方的数据；按值返回使调用方不用先声明变量 | 填出参指针并回状态码 | `VCODEC_MPEG2_BUILD_IN` 等三个结构的字段构成 |
| 原生缓冲按 DXVA 表面号懒建：首次作当前帧时建、随解码器释放 | 参考关系由 DXVA 表面号表达，按号一块不需要淘汰逻辑；AV1 的内部参考面是同一做法 | 建立时按 128 个号全建（1080p 一块 3,133,440 字节，128 块约 0.4 GiB，大部分号用不到） | `vcore_decode.cpp` 的 `VideoCoreDecLegacyNativeFor` |
| 表面号表按号清项不放原生块 | 原生块的内容只被本解码器的表面表引用，同一号复用作当前帧时下一帧整块重写 | forget 时连原生块一起放，同一号再用时重建 | 本文件"表面号表"一节 |
| 作业就落在主上下文，建立要求作业上下文与主上下文是同一份 | 映射、作业槽环与输出栅栏都在主上下文上，不需要 AV1 那样的跨节点接力栅栏，也没有跨节点的等待 | 照 AV1：主上下文仍是 VDPU381、每帧接力栅栏 | `VideoCoreDecBuild` 的 `node_job` 核对 |
| 解码器堆的大小按 128 个号取上界，不按堆描述的 MaxDecodePictureBufferCount | 原生缓冲按 DXVA 表面号懒建，用到的号数建堆时未知；上界一次算定 | 按 max_dpb 折算 | `VideoCoreDecHeapBytes` 的旧格式一支 |
| 拷贝的源直接用原生块的 texel buffer 视图，按线性字节下标取样，不另建 4096 宽的二维别名 | 原生块已是 `PIPE_BUFFER`、`R8_UINT`，texel buffer 上限（1 << 27 个元素）远大于 1080p 一块的 3,133,440 字节；二维别名要按分配句柄再导入一份资源，还要处理线性纹理行距对齐出来的行 | 按原生布局另建 R8、宽 4096 的二维纹理别名，着色器取 `(i & 4095, i >> 12)` | `VideoCoreAllocBuffer` 建块参数；pan_screen.c 的 `max_texel_buffer_elements` |
| 下标算式放 `VideoNativeState.h` 一处，着色器与 CPU 参照都按它写 | 原生布局的行距与色度起点是隐含的（无寄存器），线性下标与字节排布一一对应；两处实现靠逐点比较的单测锁住 | 着色器与 CPU 参照各写一份算式 | `vcodec_vdpu121.h` 文件头的隐含布局说明 |
| `Pitch`、`ChromaOffset` 经 0 号常量缓冲给着色器，不编进着色器 | 两常量随解码器尺寸变，编进去一份尺寸一个变体；常数下标的 UBO0 读在编译期推入 FAU，机器码没有内存读，也不按尺寸变体 | 按尺寸编着色器变体（P010 转换按位深与是否数组编 8 个变体的做法） | `pan_compile_inputs` 的 `pushable_ubos`；编完 `info.push` 的两字 |
| 每个平面一个着色器变体（亮度、色度共 2 个） | 两个平面的下标算式与输出分量数不同；位深恒 8、源恒不是数组，没有别的维度 | 照 P010 转换按平面 × 位深 × 是否数组编 8 个变体 | `VideoB10Nir.h` 的变体维度 |
| N-VOP 走 3D 拷贝，不提交"空作业" | 库对 N-VOP 拒 `NOT_CODED`，硬件没有"复制参考"的作业；3D 的缓冲拷贝排在前一帧的视频 → 3D 等待之后，次序正确 | 提交一个不解任何内容的占位作业，或在 CPU 上等上一帧完成后整块 memcpy | `vcodec_mpeg4.h` 的 `VCODEC_MPEG4_REJ_NOT_CODED` |
| 拷贝的状态对象与 P010 转换分开一份（`VideoCoreNative`），不扩展 `VideoCoreB10` | 两者的源（紧凑区纹理与 texel buffer）、目标格式（R16/R16G16 与 R8/R8G8）与着色器都不同，合一份要在每个分支判种类，计数也会混在一起 | 共用一份状态对象，每个分支按种类判 | `VideoCore.cpp` 的 `VideoCoreNativeCopy` 与 `VideoCoreB10Convert` |
| VP8 关键帧之前 CPU 等本解码器上一个作业，不做两块分段图轮换 | 关键帧少；库在关键帧经 CPU 指针整块清 0 分段图，上一个作业可能还在读它；轮换要两块分段图与一轮换逻辑 | 每解码器两块分段图轮换，关键帧写另一块 | `vcodec_vp8.h` 的 `VCODEC_VP8_BUILD_IN` 对 `SegmapCpu` 的说明 |
| 旧格式的拷贝在 CPU 等本帧栅栏到点之后排队，不走上下文档的 GPU 等待 | 3D 上排队的拷贝要读到本帧解完的原生块；开发板实测 HwSch = 0 时上下文档的 GPU 等待没有挡住其后的拷贝批次（上一轮码流上 sony-ct3 与 zelda 的近全 0 帧），CPU 等到点再排没有这条竞态 | 拷贝继续排在上下文档的 GPU 等待之后（板上复现近全 0 输出）；提交之前或同时拷贝（读到旧内容） | `core_after_decode` 的 native 分路；开发板判据 `-d3d11legacy` 的逐帧比对 |
| 提交前后比对 `0xE08` VDPU121 计数，判出复位窗口延迟完成时原位补提写表 | 前序坏码流作业报错后内核先报栅栏再后台复位单元，窗口内到达的下一段首帧被内核按不执行延迟完成跳过；栅栏补报时后台复位已收尾，按 `LegOk`/`LegStart`/`LegReject` 零增量精确识别并重提即可隔离跨段影响，正常帧不增额外提交 | 每次提交前固定轮询休眠（拖慢正常帧且无确定界）；坏码流帧直接令 `EndFrame` 返错（违背 DXVA 码流错不中断提交的约定，且首帧报错后拆解码器仍留下后台复位窗口） | `VideoLegacyState.h` 的 `LegacyV121JobJudge`；`vcore_decode.cpp` 的 `core_finish` |
| 回调表缺两项在结束帧拒绝，不置等待 | 回调表是结束帧的入参（`VideoCoreFrameSink`），建解码器时无法获得；缺回调是配置问题，置等待会冤枉后续帧 | 建解码器时拒绝；或置"等关键帧" | `vcore_decode.h` 的 `VideoCoreFrameSink` 两项注释 |
| 本帧尺寸大于解码器在调库前按 `size` 拒 | 原生块按解码器宽高建，硬件按本帧自己的宏块布局写，大的帧会写出块外 | 只靠库的 48～1920 × 48～1088 上界（不拦"小于上界、大于解码器"的帧） | 四种已上板格式的 `CheckCodedSize` |
