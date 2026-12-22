# D3D11 视频能力

上级：[函数表与能力](README.md)。

本文件逐项写运行时向驱动询问视频能力时驱动的回答：可报告的解码 profile、按 profile 报的一项解码配置、解码缓冲的字节大小、能受理的解码尺寸范围，以及能力查询（`QueryVideoCapabilities`）的答复；再写专利开关的名字、位置、取值、读取时机与打开方法。判定与换算集中在纯逻辑头 `VideoCaps.h`，逐值核对见其单测 `VideoCaps_test.cpp`。

## 1. profile 表

一行一个解码 profile。本项目的 H.264、HEVC Main、HEVC Main10、VP9 profile 0、VP9 profile 2 与 AV1 Main 就绪。HEVC Main10 与 VP9 profile 2 的输出是 P010：解码单元写 P010 解码纹理的紧凑区（RK 紧凑 10 位），结束帧之后由 10 位输出模块转成 P010（见 [10 位输出](../ten-bit/README.md)）。AV1 Main 一个 profile 覆盖 8 位与 10 位码流，收两种输出格式：8 位码流写 NV12、10 位码流写 P010，都由 VDPU981 的后处理器直接写纹理的两个平面，不用紧凑区，也没有 3D 上下文上的转换。H.264 同样一个 profile 覆盖 8 位、10 位与单色码流：8 位写 NV12、10 位写 P010（紧凑区 + 3D 上下文转换，与 HEVC Main10 同一条路）、单色写 NV12 并把色度平面填 0x80——Windows 的 H.264 解码 profile 表里没有 High10 的 GUID，位深与色度不进 GUID `[SDK: um/d3d11.h:10035-10044]`。

| 编码格式 | profile GUID | 输出格式 | 开关 | 缺省 | 库就绪 | 输出就绪 |
|---|---|---|---|---|---|---|
| H.264 | `DXVA_ModeH264_E` `[SDK: um/dxva.h:73]` | NV12、P010 | `VideoDecodeH264` | 关 | 是 | 是 |
| HEVC Main | `DXVA_ModeHEVC_VLD_Main` `[SDK: um/dxva.h:98]` | NV12 | `VideoDecodeHevc` | 关 | 是 | 是 |
| HEVC Main10 | `DXVA_ModeHEVC_VLD_Main10` `[SDK: um/dxva.h:99]` | P010 | `VideoDecodeHevc` | 关 | 是 | 是 |
| VP9 Profile 0 | `DXVA_ModeVP9_VLD_Profile0` `[SDK: um/dxva.h:111]` | NV12 | 无 | 报 | 是 | 是 |
| VP9 Profile 2 | `DXVA_ModeVP9_VLD_10bit_Profile2` `[SDK: um/dxva.h:112]` | P010 | 无 | 报 | 是 | 是 |
| AV1 Main | `DXVA_ModeAV1_VLD_Profile0` `[SDK: um/dxva.h:115]` | NV12、P010 | 无 | 报 | 是 | 是 |
| MPEG-2 | `D3D11_DECODER_PROFILE_MPEG2_VLD` `[SDK: um/d3d11.h:10032]` | NV12 | 无 | 报 | 是 | 是 |
| MPEG-1 | `D3D11_DECODER_PROFILE_MPEG1_VLD` `[SDK: um/d3d11.h:10033]` | NV12 | 无 | 报 | 是 | 是 |
| MPEG-2 and 1 | `D3D11_DECODER_PROFILE_MPEG2and1_VLD` `[SDK: um/d3d11.h:10034]` | NV12 | 无 | 报 | 是 | 是 |
| MPEG-4 Part 2 Simple | `D3D11_DECODER_PROFILE_MPEG4PT2_VLD_SIMPLE` `[SDK: um/d3d11.h:10055]` | NV12 | 无 | 报 | 是 | 是 |
| MPEG-4 Part 2 Advanced Simple | `D3D11_DECODER_PROFILE_MPEG4PT2_VLD_ADVSIMPLE_NOGMC` `[SDK: um/d3d11.h:10056]` | NV12 | 无 | 报 | 是 | 是 |
| VP8 | `D3D11_DECODER_PROFILE_VP8_VLD` `[SDK: um/d3d11.h:10072]` | NV12 | 无 | 报 | 是 | 是 |
| MJPEG 4:2:0 | `D3D11_DECODER_PROFILE_MJPEG_VLD_420` `[SDK: um/d3d11.h:10078]` | NV12 | 无 | 报 | 是 | 是 |
| MJPEG 4:2:2 | `D3D11_DECODER_PROFILE_MJPEG_VLD_422` `[SDK: um/d3d11.h:10079]` | NV12、YUY2 | 无 | 报 | 是 | 是 |
| MJPEG 4:4:4 | `D3D11_DECODER_PROFILE_MJPEG_VLD_444` `[SDK: um/d3d11.h:10080]` | NV12 | 无 | 报 | 是 | 是 |
| JPEG 4:2:0 | `D3D11_DECODER_PROFILE_JPEG_VLD_420` `[SDK: um/d3d11.h:10082]` | NV12 | 无 | 报 | 是 | 是 |
| JPEG 4:2:2 | `D3D11_DECODER_PROFILE_JPEG_VLD_422` `[SDK: um/d3d11.h:10083]` | NV12、YUY2 | 无 | 报 | 是 | 是 |
| JPEG 4:4:4 | `D3D11_DECODER_PROFILE_JPEG_VLD_444` `[SDK: um/d3d11.h:10084]` | NV12 | 无 | 报 | 是 | 是 |

后六行在 VDPU121 单元（单元号 4）：寄存器库与两个接口（D3D11 与 D3D9 的 DXVA2）的接线已就绪，库就绪为是；报出与否按可用性判定——VDPU121 的单元有节点时报出，没有节点时按 `node-unavailable` 不报。它们排在已报出的六行之后（按表序），前六行的 GUID 与次序不变。表的下标即 `Codec` 枚举：6 `CODEC_MPEG2`、7 `CODEC_MPEG1`、8 `CODEC_MPEG2AND1`、9 `CODEC_MPEG4_SP`、10 `CODEC_MPEG4_ASP`、11 `CODEC_VP8`。第 3～5 节的按格式事实（配置、缓冲信息、尺寸界）与主上下文单元对这六种格式按格式给出，能力单测逐值核对；VDPU121 没有节点的设备上入口对没报出的行仍按"未报出"拒绝，不会走到这些值。

表尾六行是 rkjpegd 的 JPEG（单元号 5），下标 12～17：`CODEC_MJPEG_420`、`CODEC_MJPEG_422`、`CODEC_MJPEG_444`、`CODEC_JPEG_420`、`CODEC_JPEG_422`、`CODEC_JPEG_444`。GUID 与 `dxva.h` 的 `DXVA_ModeMJPEG_VLD_*`、`DXVA_ModeJPEG_VLD_*` 同值 `[SDK: um/dxva.h:121-127]`。它们只在 D3D11 一侧报出：DXVA2 的缓冲类型只有 0～8（`DXVA2_PictureParametersBufferType` 到 `DXVA2_FilmGrainBuffer`）`[SDK: um/dxva2api.h:550-560]`，D3DDDIFMT 的压缩缓冲止于 `D3DDDIFMT_FILMGRAINBUFFER`（158），没有霍夫曼表的格式，`dxva2api.h` 里也没有 MJPEG 与 JPEG 的 GUID；表里这六行的 `d3d9` 列为假，D3D9 一侧的计划由 `ProfilePlanForD3d9` 把它们标成 `d3d9-unsupported` 并滤出解码组。`MJPEG_VLD_4444` 不报：硬件没有四分量输出。两个 422 行另收 YUY2 输出，见下面的输出格式一段。库就绪为是（D3D11 的接线已就绪）；报出与否只看 RKJPEGD 有没有节点（第 40 行起的第 3 条）。

输出格式 NV12、P010、YUY2 取 DXGI 格式号 103、104、107 `[SDK: shared/dxgiformat.h:116-117]`。每个 profile 只报它收的那一种或两种输出格式：`CheckVideoDecoderFormat` 只对表里的输出格式回真（HEVC Main10 与 VP9 profile 2 只对 P010；H.264 与 AV1 Main 对 NV12 与 P010 都回真；JPEG 的两个 422 行对 NV12 与 YUY2 都回真），`CreateVideoDecoder` 的 `OutputFormat` 与建输出视图的资源格式也须是它收的格式，不符写原因拒绝；判定只在 `VideoCaps.h` 的 `ProfileAcceptsOutput` 一处。两个 422 行收 YUY2 是因为相机管线的源端解码与 FrameServer 要 NV12 或 YUY2。

解码器的主上下文（32 位映射、作业槽环与输出栅栏所在的上下文）按格式取（`VideoCaps.h` 的 `CodecHomeUnit`）：VDPU121 的六行与 rkjpegd 的六行取本单元的上下文，主上下文与作业上下文是同一个，不需要每帧接力栅栏；其余格式的作业单元虽在别的单元（AV1 的作业在 VDPU981，`CodecUnit`），主上下文都取 VDPU381，AV1 由结束帧按帧把输出栅栏接力到主上下文。可用性的判定（第 6 节）随主上下文取法分两支。

一个解码 profile 被报出要同时满足四条，按先后判定，不满足的那条即"每行原因"：

1. 该编码的寄存器库就绪——现在没有停在这里的行；原因写"库未就绪"（`lib-not-ready`）。
2. 该 profile 的输出格式就绪——现在没有停在这里的行；原因写"10 位输出未就绪"（`10bit-output-not-ready`），留给新格式接入期间用。
3. 该格式所在的视频单元有节点——四种已上板格式还要视频在运行（`VideoEnable` = 1、`Running` = 1）且 VDPU381 有节点：H.264、HEVC、VP9 在 VDPU381，AV1 在 VDPU981；MPEG 系与 VP8 六行在 VDPU121、JPEG 六行在 RKJPEGD，这两处的行只看本单元有节点，不看这两个读数（第 6 节的"视频节点的读数"分两支）（profile 表的 `unit` 列）；判定见下面第 6 节的"视频节点的读数"与"节点映射"，不满足原因写"视频节点不可用"。
4. 有开关的 profile 开关为开——H.264 看 `VideoDecodeH264`，HEVC 两行看 `VideoDecodeHevc`，两个开关互不影响；否则原因写"开关关"。VP9、AV1 与 JPEG 没有开关，缺省就报。

D3D9 一侧取同一份计划再过滤一次（`ProfilePlanForD3d9`）：表里 `d3d9` 为假的行改为不报告，原因写"仅在 D3D11 一侧报告"（`d3d9-unsupported`）。解码组的 GUID、配置项计数、压缩缓冲信息与建解码设备都使用过滤后的计划，JPEG 的六个 GUID 因此不进 D3D9 的解码组。D3D12 一侧另取 `ProfilePlanForD3d12`：仅过滤 MPEG-1，原因是 `d3d12-unsupported`，见 [D3D12 视频接口的平台事实](../../d3d12-video/ddi/platform.md#清单包含-mpeg-1-时不返回视频设备)。

`GetVideoDecoderProfileCount` 报被报出 profile 的个数，`GetVideoDecoderProfile` 按序给出它们的 GUID `[SDK: um/d3d10umddi.h:3797-3801]`。每个设备第一次查 profile 时驱动写一行 `video: caps summary`：三个开关的读数与失败原因（两个专利开关与视频处理的 `VideoVpHw`，后者追加在行尾的 `vp-hw=` 一项）、`0xE08` 的读数（读不到写 `read-failed`）、节点映射（格式见第 6 节的"节点映射"）、报出的 profile、没报出的行与逐行原因；上板按这一行对账。

### CheckFormatSupport 的视频位

驱动对四种视频格式的 `CheckFormatSupport` 回答按 `VideoFormat.h` 的 `vfmtCheckFormatSupportForDeviceWithYuy2` 给出（调用点是 `Device.cpp` 的 `CheckFormatSupportCaps`，两个输入都来自这份计划：`ProfileCount` 与 `Yuy2ProfileReported`）。`DECODER_OUTPUT` 位跟着计划走：本设备一个解码 profile 都不报时这一位也不报（NV12 与 P010）；YUY2 的这一位另要求本设备报出收 YUY2 的解码 profile（JPEG 的两个 422 行）。这一位被清时写一行 `CheckFormatSupport: fmt=<格式号> DECODER_OUTPUT not reported (object=device field=<原因字段> value=0 …)`（103 是 NV12、104 是 P010、107 是 YUY2；只写第一次；`<原因字段>` 是 `decode profiles`（一个解码 profile 都没报）或 `decode profiles accepting YUY2`（报出别的解码 profile、没报出收 YUY2 的）；NV12 的一行另写运行时仍置这一位）。

| 格式 | 报出收该格式的解码 profile 时 | 没报出收该格式的解码 profile 时 |
|---|---|---|
| NV12 | `0xE0` | `0xC0` |
| P010 | `0xA0` | `0x80` |
| YUY2 | `0xE0` | `0xC0` |
| AYUV | `0x80`（AYUV 不作解码输出） | `0x80` |

YUY2 在 `VideoFormat.h` 中同时包含 `VIDEO_PROCESSOR_OUTPUT`（`0x40`，供 `CreateSwapChainForCompositionSurfaceHandle` 创建包含 `D3D10_DDI_BIND_RENDER_TARGET` 的 YUY2 合成交换链校验通过）与 `DECODER_OUTPUT`（`0x20`，MJPEG/JPEG 4:2:2 解码输出）：未报告接受 YUY2 的解码 profile 时（rkjpegd 无节点、`VideoJpeg` 未设置），`DECODER_OUTPUT` 位由 `vfmtCheckFormatSupportForDeviceWithYuy2` 清除，返回 `0xC0`；报告 JPEG 六行时返回 `0xE0`。视频处理器枚举与输出视图校验独立读取 `VideoProcessorState.h` 的 `FormatSupportBits`，不接受 YUY2 作为视频处理器输出。

- 限制（结论：保留这一位，写进限制）：`0x40` 对所有 `CheckFormatSupport` 调用都报，因为静态入口分不出"给 YUY2 合成交换链建资源"这一路，而撤掉它会让合成交换链在创建资源前回 `E_INVALIDARG`（`0x80070057`，板上 A/B 实测）。这一位因此按"合成交换链要它"读，不按"视频处理器输出能力"读：视频处理器的格式枚举与输出视图校验（`VideoProcessorState.h` 的 `FormatSupportBits`）与 D3D12 视频格式支持都不收 YUY2 作输出，两者与这一位的不一致就是这条限制；要真正一致只剩"实现 YUY2 作视频处理器输出"（packed 4:2:2 写路径，功能级、要上板），落点见 [格式与能力 › 设计](../formats/design.md) 的"限制（结论）"。`d3d10umd_video_format` 的 `test_vp_output_bit_consistency` 钉住这一差异。

位的含义：`0x20` 是 `DECODER_OUTPUT`，`0x40` 是 `VIDEO_PROCESSOR_OUTPUT`，`0x80` 是 `VIDEO_PROCESSOR_INPUT` `[SDK: um/d3d10umddi.h:431-433]`。

应用经 `ID3D11Device::CheckFormatSupport` 读到的位由 D3D11 运行时合成，不全取自驱动的回答：

- 运行时有一张格式要求表，按功能等级给每种格式的每个能力位记"必需""可选"或"不支持"。硬件适配器上，必需位由运行时直接置上，不看驱动；可选位取驱动回答里对应的 DDI 位（`0x20`、`0x40`、`0x80` 分别对应 `D3D11_FORMAT_SUPPORT_DECODER_OUTPUT`、`VIDEO_PROCESSOR_OUTPUT`、`VIDEO_PROCESSOR_INPUT`，即 `0x08000000`、`0x10000000`、`0x20000000`）`[SDK: um/d3d11.h:6275-6277]`。
- 功能等级 10_0、10_1、11_0、11_1 上，NV12 的三个视频位都是必需位；P010 的三个都是可选位；YUY2 与 AYUV 的 `VIDEO_PROCESSOR_INPUT` 是必需位，`DECODER_OUTPUT` 与 `VIDEO_PROCESSOR_OUTPUT` 是可选位。
- 因此应用读到的 `DECODER_OUTPUT`：NV12 恒带（必需位）；P010、YUY2、AYUV 是可选位，读到的就是驱动的回答——本设备报出收该格式的解码 profile 才带。YUY2 的这一位随 JPEG 的两个 422 行报没报走，即 `VideoJpeg` 开关与 rkjpegd 节点在不在决定应用读到什么。判断硬件解码是否可用看解码 profile（`GetVideoDecoderProfileCount`），不看这一位。

依据：电脑上 `d3d11.dll` 10.0.26100.9711 的反汇编。`CDevice::CheckFormatSupportImpl` 取 `CD3D11FormatHelper::GetRequirementsTable` 选出的表（功能等级 11_0 取 `s_D3D11_WDDM_2_3_FormatRequirements` 或 `s_D3D11_Win8_FormatRequirements`），每种格式 3 个 32 位字，每个能力 2 位，1 为必需、2 为可选；NV12 一项的第二个字是 `0x957ff7d7`（`DECODER_OUTPUT`、`VIDEO_PROCESSOR_INPUT`、`VIDEO_PROCESSOR_OUTPUT` 在第 24～29 位，三格都是 1），P010 是 `0xaa7ff7d7`（三格都是 2）。WARP 与参考设备经过另一条分支，不按必需位置这三位。本机两块显卡旁证实测（`vdecprobe -anyadapter -d3d11caps`，`caps_formats` 一项）：NVIDIA GeForce RTX 4070 SUPER 报 27 个解码 profile、其中没有 MJPEG/JPEG 的 GUID，应用读到的 YUY2 仍带 `DECODER_OUTPUT`（甚至 AYUV 也带，虽然它的解码没有 4:4:4 输出）——别家驱动不按已报的解码配置收这一位，运行时对可选位照单全收驱动的回答；可见运行时不会替驱动决定 YUY2 的这一位，驱动回答什么应用读到什么。开发板实测：视频关掉时驱动对 NV12 返回 `0xC0`，应用读到 `0x3a82c320`（带 `DECODER_OUTPUT`）；对 P010 返回 `0x80`，应用读到 `0x2282c320`（不带）。

## 2. 专利开关

H.264 与 HEVC 的解码受专利授权约束，各设一个开关，缺省关：驱动包的 INF 不写这两个值，值不存在时驱动按关处理。拥有相应授权的用户以管理员写 `1` 打开；开发板测试由上板装包流程补写 `1`（[上板脚本参考](../../../testing/helpers/board-scripts/reference.md)装包一节第 6 步）。

| 项 | 内容 |
|---|---|
| 值名 | `VideoDecodeH264`、`VideoDecodeHevc` |
| 类型 | `REG_DWORD` |
| 位置 | 本机 GPU 适配器的注册表键 `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<NNNN>`，`<NNNN>` 是 `DriverDesc` 指向本 GPU 的那一号（与 `RK_UMD_FL100` 同一处） |
| 取值 | 不存在为关；`1` 为开；`0`、`2`、`0xFFFFFFFF` 等其它值都按关处理 |
| 读取时机 | 每个设备第一次查询 profile 时读一次，记在该设备的视频对象里；改开关之后新建的设备生效，不必重启 GPU 设备 |

驱动经运行时的注册表查询回调读适配器键：`pfnQueryAdapterInfoCb2` 带 `D3DDDI_QUERYREGISTRY_ADAPTERKEY`（值 1）与值名，取回 `D3DDDI_QUERYREGISTRY_INFO::OutputDword` `[SDK: shared/d3dukmdt.h:2028-2064]`。类型不是 `REG_DWORD`、回调缺失或返回错误，都按"值不存在"处理成关，并写一行原因。`VideoCaps.h` 只提供值名常量与"值不存在或不为 1 即关"的判定；注册表读取与解析在视频能力入口的实现里（`VideoCaps.cpp`）。这条读发生在建设设备之后，它天然是"打开适配器之后"的读：仍回 `D3DDDIERR_INVALIDHANDLE` 按键里没这个值记；两个开关的读数与原因都进第一次查询的能力汇总行。

打开方法：以管理员在上述适配器的 `<NNNN>` 键加一个 `VideoDecodeH264`（或 `VideoDecodeHevc`）的 `REG_DWORD`、值为 `1`，不必重启 GPU 设备，之后新建的设备即报出 H.264（或 HEVC Main 与 Main10）；写 `0` 或删掉该值即关。

## 3. 解码配置

`GetVideoDecoderConfigCount` 对被报出的 profile 报一项配置。三个加密 GUID 为 `DXVA_NoEncrypt`，其余字段 0；`ConfigBitstreamRaw` 按格式取：

| 编码格式 | `ConfigBitstreamRaw` | 依据 |
|---|---|---|
| H.264 | 2 | 寄存器库只收短片格式的码流，Chromium 选 H.264 解码配置也要求 2；`[参考: docs/external/rk3588-video/README.md:91]`；寄存器库只收 `DXVA_Slice_H264_Short`，`[参考: rockchip/vcodec/vcodec_h264.h:VCODEC_H264_BUILD_IN]` |
| HEVC | 1 | 片控制是短格式 `DXVA_Slice_HEVC_Short`，寄存器库只收它 `[参考: rockchip/vcodec/vcodec_hevc.h:VCODEC_HEVC_BUILD_IN]`；Chromium 选 HEVC 解码配置要求 `ConfigBitstreamRaw == 1` `[推断：与 VP9、AV1 同一条判定，原文只写了 H.264 要 2]` `[参考: docs/external/rk3588-video/README.md:91]` |
| VP9 | 1 | Chromium 选 VP9 解码配置要求 `ConfigBitstreamRaw == 1`；`[参考: docs/external/rk3588-video/README.md:91]` |
| AV1 | 1 | DXVA AV1 只有一种码流组织：这一帧的 tile 数据加一张 `DXVA_Tile_AV1` 表 `[SDK: um/dxva.h:1796-1804]`；取值同 VP9 `[推断]` |
| VDPU121 的六种格式 | 1 | DXVA 规范：1 表示码流缓冲是原始码流，VLD 配置；六种格式的片控制是短片格式（MPEG 系 `DXVA_SliceInfo`、VP8 `DXVA_Slice_VPx_Short`），码流缓冲按原样收整份码流 `[参考: docs/video/decode-regs/legacy/reference.md]` |
| JPEG 的六种格式 | 1 | 与旧格式同一条：1 表示码流缓冲是原始码流；JPEG 没有片控制，码流从 SOI 起交整份文件，缓冲按原样收 `[参考: docs/video/decode-regs/jpeg/]` |

| 字段 | 值 | 依据 |
|---|---|---|
| `guidConfigBitstreamEncryption` | `DXVA_NoEncrypt` | `[SDK: um/dxva.h:129]` |
| `guidConfigMBcontrolEncryption` | `DXVA_NoEncrypt` | `[SDK: um/dxva.h:129]` |
| `guidConfigResidDiffEncryption` | `DXVA_NoEncrypt` | `[SDK: um/dxva.h:129]` |
| 其余字段 | 0 | `VideoCaps.h` |

`ConfigBitstreamRaw` 与其它字段取自 `D3D11_1DDI_VIDEO_DECODER_CONFIG` `[SDK: um/d3d10umddi.h:3108-3127]`。没有配置支持的 profile（未被报出的行）报 0 项。

## 4. 解码缓冲信息

`GetVideoDecoderBufferTypeCount` 对 H.264、HEVC、VDPU121 的五种 MPEG 系格式（MPEG-2、MPEG-1、MPEG-2 and 1、MPEG-4 Part 2 Simple 与 Advanced Simple）与 JPEG 的六种格式报四类缓冲、对 VP9（两个 profile）、AV1 与 VP8 各报三类；`GetVideoDecoderBufferInfo` 按索引给出类型、字节大小与用法。类型取 `D3D11_1DDI_VIDEO_DECODER_BUFFER_TYPE` 的原值 `[SDK: um/d3d10umddi.h:2133-2146]`，用法取 `D3D10_DDI_USAGE_STAGING`（3，CPU 可读写）`[SDK: um/d3d10umddi.h:329]` `[推断]`（板上以日志核运行时实际建出的用法）。霍夫曼表（值 10）只有 JPEG 报：API 一侧的编号是 9 `[SDK: um/d3d11.h:10126]`，运行时换算成 DDI 的 10。D3D9 一侧没有霍夫曼表的压缩缓冲格式，JPEG 的行在 D3D9 不报出（第 1 节）。

H.264 的索引是 0 图像参数、1 量化矩阵、2 片控制、3 码流：

| 索引 | 类型 | 大小 |
|---|---|---|
| 0 | 图像参数（`PICTURE_PARAMETERS`） | `sizeof(DXVA_PicParams_H264)` |
| 1 | 量化矩阵（`INVERSE_QUANTIZATION_MATRIX`） | `sizeof(DXVA_Qmatrix_H264)` = 224 |
| 2 | 片控制（`SLICE_CONTROL`） | `sizeof(DXVA_Slice_H264_Short)` × 片控制上限 |
| 3 | 码流（`BITSTREAM`） | 码流块大小 |

换算：

- 宏块数 = ⌈宽 ÷ 16⌉ × ⌈高 ÷ 16⌉。
- 片控制上限 = min（宏块数，4096）。
- 码流块 = max（⌈宽 × align16（高）× 152 ÷ 100⌉，2 MiB）向上取整到 64 KiB。每像素 1.52 字节取自 I_PCM 的上限：16 × 16 的一个宏块全部按 I_PCM 编码为 384 字节（256 个亮度样点与 2 × 64 个色度样点，各 8 位），折合 1.5 字节每像素；加上片头与宏块头之后，1920 × 1080 实测为 1.51923 字节每像素。高度按 align16 计，与解码按对齐高度读写一致。整数算术按 152 ÷ 100 先乘后除，除法前加 99 向上取整。

三个 DXVA 结构在 `dxva.h` 里按 1 字节对齐 `[SDK: um/dxva.h:260]`，故 `sizeof(DXVA_Slice_H264_Short)` = 10（4 + 4 + 2）、`sizeof(DXVA_Qmatrix_H264)` = 224（6×16 + 2×64）`[SDK: um/dxva.h:801-812]`。两例手算：

| 尺寸 | 宏块数 | 片控制上限 | 片控制大小 | 码流大小 |
|---|---|---|---|---|
| 176 × 144 | 11 × 9 = 99 | 99 | 10 × 99 = 990 | ⌈176 × 144 × 152 ÷ 100⌉ = 38,523，取 2 MiB = 2,097,152 |
| 1920 × 1080 | 120 × 68 = 8160 | 4096 | 10 × 4096 = 40,960 | 高度对齐到 1088：⌈1920 × 1088 × 152 ÷ 100⌉ = 3,175,220，取整 = 49 × 64 KiB = 3,211,264 |

VP9 的索引是 0 图像参数、1 片控制、2 码流，没有量化矩阵：

| 索引 | 类型 | 大小 |
|---|---|---|
| 0 | 图像参数（`PICTURE_PARAMETERS`） | `sizeof(DXVA_PicParams_VP9)` = 208 |
| 1 | 片控制（`SLICE_CONTROL`） | `sizeof(DXVA_Slice_VPx_Short)` = 10（一帧 1 项） |
| 2 | 码流（`BITSTREAM`） | 与 H.264 同一算式 |

`DXVA_PicParams_VP9` 与 `DXVA_Slice_VPx_Short` 同样按 1 字节对齐，故大小是 208（结构字段逐一相加）与 10（4 + 4 + 2）`[SDK: um/dxva.h:1394-1451]`、`[SDK: um/dxva.h:1522-1526]`。VP9 每帧只交 1 项片控制（`DXVA_Slice_VPx_Short`），片控制大小不乘上限；码流块仍按上面的 H.264 算式取整。

HEVC（Main 与 Main10 相同）的索引是 0 图像参数、1 量化矩阵、2 片控制、3 码流：

| 索引 | 类型 | 大小 |
|---|---|---|
| 0 | 图像参数（`PICTURE_PARAMETERS`） | `sizeof(DXVA_PicParams_HEVC)` = 232 |
| 1 | 量化矩阵（`INVERSE_QUANTIZATION_MATRIX`） | `sizeof(DXVA_Qmatrix_HEVC)` = 1000（6×16 + 6×64 + 6×64 + 2×64 + 6 + 2） |
| 2 | 片控制（`SLICE_CONTROL`） | `sizeof(DXVA_Slice_HEVC_Short)` = 10 × 片段数上限 |
| 3 | 码流（`BITSTREAM`） | 与 H.264 同一算式 |

结构大小见 `[SDK: um/dxva.h:1177-1279]`、`[SDK: um/dxva.h:1315-1332]`。片段数上限 = min（600，CTB 数）`[推断：MPP 的上限]` `[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_com.c:374-375]`；查询能力时还不知道 CTB 大小（在 SPS 里），CTB 数按最小的 16 × 16 算（⌈宽 ÷ 16⌉ × ⌈高 ÷ 16⌉），是各种 CTB 大小下最多的那个。手算：320 × 240 为 20 × 15 = 300 项、片控制 3,000 字节；1280 × 720 起取 600 项、6,000 字节。
AV1 的索引是 0 图像参数、1 tile 控制、2 码流，没有量化矩阵：

| 索引 | 类型 | 大小 |
|---|---|---|
| 0 | 图像参数（`PICTURE_PARAMETERS`） | `sizeof(DXVA_PicParams_AV1)` = 912 |
| 1 | tile 控制（`SLICE_CONTROL`） | `sizeof(DXVA_Tile_AV1)` × 128 = 2048（一帧最多 128 个 tile） |
| 2 | 码流（`BITSTREAM`） | 与 H.264 同一算式 |

两个结构按 1 字节对齐 `[SDK: um/dxva.h:1566-1804]`：`DXVA_Tile_AV1` 是 4 + 4 + 2 + 2 + 2 + 1 + 1 = 16 字节；912 由单测按 `sizeof` 锁定。tile 数上限 128 是 VDPU981 的 tile 信息块的项数（寄存器库 `VCODEC_AV1_MAX_TILES`）。

VDPU121 的六种旧格式（这些行报出与否只差库就绪一列，缓冲信息已按格式给出）的索引，MPEG 系四种（MPEG-2、MPEG-1、MPEG-2 and 1、MPEG-4 Part 2 Simple 与 Advanced Simple）是 0 图像参数、1 量化矩阵、2 片控制、3 码流：

| 索引 | 类型 | 大小 |
|---|---|---|
| 0 | 图像参数（`PICTURE_PARAMETERS`） | `sizeof(DXVA_PictureParameters)` = 44（MPEG 系）；`sizeof(DXVA_PicParams_MPEG4_PART2)` = 62（MPEG-4 两种） |
| 1 | 量化矩阵（`INVERSE_QUANTIZATION_MATRIX`） | `sizeof(DXVA_QmatrixData)` = 516 |
| 2 | 片控制（`SLICE_CONTROL`） | `sizeof(DXVA_SliceInfo)` × 544 = 22 × 544 = 11,968 |
| 3 | 码流（`BITSTREAM`） | 码流块按 1920 × 1088 的上界：3,211,264 |

VP8 的索引是 0 图像参数、1 片控制、2 码流，没有量化矩阵（交了量化矩阵缓冲，提交路径按 `QUANT_MATRIX` 拒）：

| 索引 | 类型 | 大小 |
|---|---|---|
| 0 | 图像参数（`PICTURE_PARAMETERS`） | `sizeof(DXVA_PicParams_VP8)` = 1168 |
| 1 | 片控制（`SLICE_CONTROL`） | `sizeof(DXVA_Slice_VPx_Short)` = 10（一帧 1 项） |
| 2 | 码流（`BITSTREAM`） | 码流块按 1920 × 1088 的上界：3,211,264 |

六个 DXVA 结构在 `dxva.h` 里按 1 字节对齐，大小 44、516、22、62、1168、10 由单测按 `sizeof` 锁定 `[SDK: um/dxva.h:351-543、1106、1470-1526]`。片控制上限 544 是 1920 × 1088 的一幅图的 68 个宏块行 × 每行至多 8 片，与解码器状态头 `LegacyBufferSetRule` 的规则同值（能力表与解码器状态两处逐项相等，由单测锁定）。片控制与码流按 1920 × 1088 的上界给固定值、不随解码器尺寸变：缓冲信息只按 profile 查询、应用在建解码器之前就要按它分配，五种 MPEG 系的片数上限 544 已是最大幅面的上限，码流块与已上板的四种格式取同一算式的同一上界。

JPEG 的六种格式的缓冲信息索引是 0 图像参数、1 量化矩阵、2 码流、3 霍夫曼表，没有片控制：

| 索引 | 类型 | 大小 |
|---|---|---|
| 0 | 图像参数（`PICTURE_PARAMETERS`） | `sizeof(DXVA_PicParams_MJPEG)` = 64 |
| 1 | 量化矩阵（`INVERSE_QUANTIZATION_MATRIX`） | `sizeof(DXVA_QMatrix_MJPEG)` = 512（4 × 64 × 2） |
| 2 | 码流（`BITSTREAM`） | 码流块按 4096 × 4096 的上界：25,559,040 |
| 3 | 霍夫曼表（`HUFFMAN_TABLE`，值 10） | `sizeof(DXVA_HuffmanTable_MJPEG)` = 2,176（交流表与直流表各 4 × (16 + 256)） |

三个结构在 `dxva.h` 里按 1 字节对齐 `[SDK: um/dxva.h:1824-1856]`，大小 64、512、2,176 由单测按 `sizeof` 锁定。码流块 25,559,040 = ⌈4096 × 4096 × 152 ÷ 100⌉ = 25,501,369，按 64 KiB 向上取整得 390 × 65,536。与旧格式同理，码流块按最大幅面给固定值、不随解码器尺寸变。带了片控制提交时由提交路径按类型拒（`SLICE_CONTROL`，值 6）。

## 5. 尺寸核对

H.264 能受理的解码尺寸：宽和高都在 64 到 16384 之间、且都为偶数。上限 16384 取纹理上限与寄存器库允许的 65520 中的小者；H.264 帧尺寸 64 到 65520 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:530-539]`。低于 64、高于 16384、或任一边为奇数都不受理。

VP9 能受理的解码尺寸：宽 64 到 8192、高 64 到 4352，不要求偶数（VP9 的编码尺寸在超块边缘可以不是偶数）。上限取芯片资料的 VP9 8K60（7680 × 4320 是 8K 的一档）`[参考: docs/external/rk3588-video/README.md:17]`，MPP 的段图按 8K 分配 `[推断]`。低于 64 或超出对应上限都不受理。

AV1 能受理的解码尺寸：宽 64 到 4096、高 64 到 2304，不要求偶数。上限是 VDPU981 的尺寸范围，与寄存器库的 `VCODEC_AV1_MIN_DIM`、`VCODEC_AV1_MAX_WIDTH`、`VCODEC_AV1_MAX_HEIGHT` 相同（[AV1 寄存器库的参考](../../decode-regs/av1/reference.md)）。建 AV1 解码器时按这一范围核对。

HEVC 与 VP9 同档：宽 64 到 8192、高 64 到 4352，不要求偶数；这是寄存器库的界（`VCODEC_HEVC_MIN_DIM`、`VCODEC_HEVC_MAX_WIDTH`、`VCODEC_HEVC_MAX_HEIGHT`），芯片资料的 HEVC 8K60 `[推断]`，主线的帧尺寸上限 65472 更宽 `[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:513-529]`。

VDPU121 的六种旧格式（这些行报出与否只差库就绪一列，尺寸界已按格式给出）能受理的解码尺寸：宽 48 到 1920、高 48 到 1088，不要求偶数。这是寄存器库布局层的界，与 `VCODEC_VDPU121_MIN_DIM`、`VCODEC_VDPU121_MAX_WIDTH`、`VCODEC_VDPU121_MAX_HEIGHT` 同值（[旧格式寄存器库的参考](../../decode-regs/legacy/reference.md)）；能力表头的常量与库的常量逐值相等，由单测锁定。建解码器时按同一范围核对。

JPEG 的六种格式能受理的解码尺寸：宽和高都是 16 到 4096，不要求偶数。下限 16 是一个 MCU 的上限（4:2:0 的 16 × 16），上限是 rkjpegd 的幅面上限，与 `VCODEC_JPEG_MIN_DIM`、`VCODEC_JPEG_MAX_DIM` 同值（[JPEG 寄存器库的参考](../../decode-regs/jpeg/)），能力表头的常量与库的常量由单测 `static_assert` 锁定。`QueryVideoCapabilities` 的解码能力一项对界内一律回答 0：没有 rkjpegd 的吞吐数据，`NON_REAL_TIME` 只影响应用是否优先选它 `[推断]`。

`CreateVideoDecoder` 按同一组界核描述的宽高，不符写原因（`field=size`，带该格式的界）拒绝。

## 6. 能力查询（QueryVideoCapabilities）

`QueryVideoCapabilities` 按查询类型答复，类型取 `D3DWDDM2_0DDI_VIDEO_CAPABILITY_QUERY` 的原值 `[SDK: um/d3d10umddi.h:4115-4125]`：

| 类型 | 值 | 答复 |
|---|---|---|
| 下采样 | 2 | `Supported` 写 FALSE，`RealTime` 写 FALSE |
| 建议下采样 | 3 | 不下采样：输出描述与输出色彩空间写回输入的值 [推断]（结构把这两项标为输出，不下采样的建议即输出等于输入；本机没有这一查询的文档） |
| 解码能力 | 4 | 见下 |
| 下采样输出格式 | 5 | `Supported` 写 FALSE |
| 直方图 | 6 | `Components` 写 NONE（0），`BinCount` 与 `CounterBitDepth` 写 0 `[SDK: um/d3d10umddi.h:4584-4590]` |

DDI 枚举只有 2～6。表外的取值（0、1 与 7 及以上）不按任何一种结构解释 `pData`，写原因拒绝。分派在 `VideoCaps.h` 的 `QueryAnswerOf` 一处。

解码能力（`QUERY_DECODER_CAPS`，答复位取 `D3DWDDM2_0DDI_VIDEO_DECODER_CAPS` `[SDK: um/d3d10umddi.h:4127-4133]`）按该 profile 的格式、尺寸与像素率回答：

- 该 profile 未被报出：回答 `UNSUPPORTED`（0x08）。
- 尺寸不在第 5 节该格式的范围里：回答 `UNSUPPORTED`。
- H.264：像素率（宽 × 高 × 帧率，帧率取 `DXGI_RATIONAL`）不超过 7680 × 4320 × 30 帧每秒回答 0，超过回答 `NON_REAL_TIME`（0x02）。
- HEVC 与 VP9：像素率不超过 7680 × 4320 × 60 帧每秒回答 0，超过回答 `NON_REAL_TIME`。
- AV1：像素率不超过 4096 × 2304 × 60 帧每秒回答 0，超过回答 `NON_REAL_TIME`。
- VDPU121 的六种旧格式：像素率不超过 1920 × 1088 × 60 帧每秒回答 0，超过回答 `NON_REAL_TIME`。

7680 × 4320 × 30 与 7680 × 4320 × 60 的界分别来自芯片资料的 H.264 8K30 与 VP9 8K60 `[参考: docs/external/rk3588-video/README.md:17]`；HEVC 取 8K60 `[推断]`；AV1 的 4096 × 2304 × 60 取 VDPU981 的尺寸上限与芯片资料的 AV1 4K60 `[推断]`；旧格式的 1920 × 1088 × 60 取 VDPU121 的最大幅面与帧率。各格式的尺寸与帧率界在 `VideoCaps.h` 的 `LimitsForCodec` 一处。比较用整数乘（宽 × 高 × 帧率分子 与 界 × 帧率分母），不引浮点。

### 视频节点的读数

解码 profile 与解码能力的可用性判据来自内核转义 `0xE08 VIDEO_STATE` 的输出 `rkgpu_video_state`。现行版本是 `RKGPU_VIDEO_STATE_VERSION` = 10，长 1400 字节；各版只在末尾追加，已有字段的偏移不变 `[参考: driver/rk3588gpu_wddm.h 的 RKGPU_VIDEO_STATE_VERSION 与 RKGPU_VIDEO_STATE_SIZE_V1～V10]`。出参容量不够 1400 字节时，内核按容量回能放下的最高旧版（第 9 版 1352 字节、第 8 版 1240 字节、第 7 版 1048 字节、第 6 版 392 字节，再小时第 5 版 264 字节、第 4 版 168 字节、第 3 版 144 字节），`Size` 与 `Version` 照实写。本驱动只用前 20 字节的五项（`Size`、`Version`、`Nodes`、`VideoEnable`、`Running`），它们在各版的偏移相同；回填不少于 64 字节就收下，之后的字段不读。判定只在 `VideoCaps.h` 的 `CodecNodeAvailable` 一处，按格式的主上下文单元（`CodecHomeUnit`）分两支；两种格式共同的前提是读数被认（`VideoStateAbiOk`）：版本 1 恰 64 字节，版本 2 及以上不少于 104 字节，不认的读数一行都不报。

- 四种已上板格式（主上下文在 VDPU381）：`VideoEnable` = 1、`Running` = 1、节点映射里 VDPU381 有节点、该格式所在单元有节点，四条都满足才报。`VideoEnable` 与 `Running` 描述的是 vdec0；`VideoEnable` = 0 时内核不为 vdec0 上电、没有它的节点。
- VDPU121 的六行（与以后进表的 rkjpegd 行，主上下文在本单元）：节点映射里本单元有节点即报。这些格式的解码器以 VDPU121 自己的上下文作主上下文（第 1 节），映射、作业槽环与输出栅栏都在同一个上下文上，可用性不要求 VDPU381 的节点，也不看 `VideoEnable` 与 `Running`——内核随启动设备与 D0 经公共段与低速段为 VDPU121 上电，不要求 vdec0 在运行，vdec0 关掉而 VDPU121 有节点时六行仍可用、四种已上板格式一行都不报。

`Nodes` 不参与判定，汇总行仍写出它的读数。开发板实测（现行内核，VDPU121 还没有接入驱动包）：`VideoEnable` = 0 时读数是 `Nodes` = 1、`Running` = 0，内核日志 `vdec: nodes 1 (video not available): unit not running (VideoEnable=0 …)`，没有视频节点，一个解码 profile 都不报；VDPU121 上电之后（随启动设备与 D0，不要求 vdec0），同一开关下它的节点仍在映射里，六行按上面的分支单独判。`HwSch` 的取值不在门槛里，硬件调度打开时内核不报视频节点，映射全 0。

### 节点映射

内核把起来了的视频单元按下表的次序从节点序 1 起连续编号（节点序 0 是 3D 节点 `"GPU CSF"`），没起来的单元没有节点，后面的单元随之前移。驱动打开适配器时按节点元数据的名字认单元，名字表（`VideoCaps.h` 的 `VIDEO_NODE_NAMES`，名字与单元号同契约头 `rk3588gpu_wddm.h` 的 `RKG_VID_NODE_NAME_STR_*` 与 `RKG_VID_SUB_UNIT_*`，`VideoCaps.cpp` 用 `static_assert` 核对）：

| 单元号 | 节点名 | 期望的 `EngineType` | 解码的格式 |
|---|---|---|---|
| 1 | `VDPU381` | `DXGK_ENGINE_TYPE_VIDEO_DECODE`（2） | H.264、HEVC、VP9 |
| 2 | `VDPU981` | `DXGK_ENGINE_TYPE_VIDEO_DECODE`（2） | AV1 |
| 3 | `VEPU580` | `DXGK_ENGINE_TYPE_VIDEO_ENCODE`（3） | （编码） |
| 4 | `VDPU121` | `DXGK_ENGINE_TYPE_VIDEO_DECODE`（2） | MPEG-1/2、MPEG-4、H.263、VP8 |
| 5 | `RKJPEGD` | `DXGK_ENGINE_TYPE_VIDEO_DECODE`（2） | JPEG |
| 6 | （没有名字） | — | （VEPU121，四核 JPEG 编码；本驱动用户态不用，名字为空的一项永不匹配） |
| 7 | `RGA3` | `DXGK_ENGINE_TYPE_VIDEO_PROCESSING`（4） | （不解码；视频处理的作业上下文） |

单元 7 是 RGA3 节点，内核只在开关 `VideoRga` 打开且两核的上电链完成时报出它（名字 `"RGA3"`，引擎类型"视频处理"）。名字表按单元号 1～7 存，空名一项（单元 6）不写进汇总行的节点部分，也不收任何节点。

引擎类型的取值 `[SDK: shared/d3dkmdt.h:1952-1964]`。查询：对认出的本 GPU 渲染适配器（`ClassifyPvAdapterEntry` 判为本 GPU 的第一个，与半虚拟化识别选中的是同一个），按节点序 1、2、3…… 发 `D3DKMTQueryAdapterInfo(KMTQAITYPE_NODEMETADATA)`（类型值 25 `[SDK: shared/d3dkmthk.h:2394]`），`D3DKMT_NODEMETADATA.NodeOrdinalAndAdapterIndex` 低 16 位是节点序、高 16 位是物理适配器序（取 0）`[SDK: shared/d3dkmdt.h:2283-2287]`，查到第一个失败为止，最多查到节点序 63（一个适配器最多 64 个节点）。`FriendlyName` 是 `WCHAR[32]` `[SDK: shared/d3dkmdt.h:1951]`，截到 32 个字符后按 UTF-8 转成窄字符串，转换失败按空名。

每个答复的节点按下面的次序判定（`VideoNodeMapAdd`），映射按单元号存节点序，0 = 没有该单元的节点：

1. 节点序为 0：不收（3D 节点）。
2. 名字不在名字表：不收，只计数。名字按长度与逐字节比较，区分大小写，不做前缀匹配（`"VDPU3811"`、`"vdpu381"` 都不认）。
3. 引擎类型与名字表不符：拒收，写一行 `video node map REJECT object=node ordinal=<n> name="<名>" field=EngineType value=<t> expected=<期望>`。
4. 该单元已有节点序：保留第一个，写一行 `… field=FriendlyName value=duplicate first-ordinal=<n>`。
5. 记下。

第 3、4 两种行同一原因只写第一次（D3D11 与 D3D9 两侧各一份，行首分别是 `OpenAdapter:` 与 `d3d9ddi:`）。

开发板上常见的几种节点表与映射（映射按单元号 1～7 的次序写，VDPU381、VDPU981、VEPU580、VDPU121、RKJPEGD，最后两项是单元 6（没有名字，恒为 0）与 RGA3）：

| 内核的设置 | 节点表（节点序 1 起） | 映射 | 报出的解码行 |
|---|---|---|---|
| `VideoAv1` = 1、`VideoEnc` = 1 | VDPU381、VDPU981、VEPU580 | 1 2 3 0 0 0 0 | 六行 |
| AV1 关、编码开 | VDPU381、VEPU580 | 1 0 2 0 0 0 0 | AV1 以外的五行 |
| AV1 开、编码关 | VDPU381、VDPU981 | 1 2 0 0 0 0 0 | 六行 |
| AV1 关、编码关（开发板实测：节点 1 `"VDPU381"`，`Nodes` 2） | VDPU381 | 1 0 0 0 0 0 0 | AV1 以外的五行 |
| vdec0 的上电链失败、编码开 | VEPU580 | 0 0 1 0 0 0 0 | 无 |
| `VideoEnable` = 0 或硬件调度 | 无 | 0 0 0 0 0 0 0 | 无 |

上面几种设置下内核不报 RGA3 节点（`VideoRga` 未设），映射的最后一项为 0；它报出时该项是 `"RGA3"` 的节点序，只影响视频处理分流的作业上下文，不改变任何解码行。

汇总行的节点部分：查过时写 `node-map VDPU381=<n> VDPU981=<n> VEPU580=<n> VDPU121=<n> RKJPEGD=<n> RGA3=<n> queried=<k> stop-nt=0x<8 位十六进制>`，`<k>` 是答复了的视频节点个数，`stop-nt` 是停下的那一次查询的返回值（节点序 1 就失败时 `queried=0`，映射全 0）；单元 6 没有名字，这一项不写；没有查（gdi32 缺导出、枚举失败、没有认出本 GPU）时写 `node-map not-read (<原因>)`。查询失败不回退到按 `Nodes` 判。

上表前三行与 `VideoEnable` = 0 一行已在开发板上核对：四种设置下 D3D11 与 D3D9 两侧的汇总行都与表相同，ARM64、x64 与 x86 进程查到的映射相同；越过最后一个节点的那一次查询返回 `STATUS_INVALID_PARAMETER`（`stop-nt=0xc000000d`），`VideoEnable` = 0 时节点序 1 就是这个返回值；内核没有写节点不符的拒绝行。
