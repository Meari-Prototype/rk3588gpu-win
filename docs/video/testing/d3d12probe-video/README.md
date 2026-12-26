---
id: VID-TEST-D12V
title: D3D12 视频探针
paths:
  - mesa/tests/d3d12probe/d3d12probe.c
  - mesa/tests/d3d12probe/d3d12probe_core.c
  - mesa/tests/d3d12probe/d3d12probe_vpure.h
  - mesa/tests/d3d12probe/d3d12probe_vconf.h
  - mesa/tests/d3d12probe/d3d12probe_video.h
  - mesa/tests/d3d12probe/d3d12probe_vcaps.h
  - mesa/tests/d3d12probe/d3d12probe_vres.h
  - mesa/tests/d3d12probe/hlsl/vres_planes_cs.hlsl
  - mesa/tests/d3d12probe/d3d12probe_vres_dxil.h
  - mesa/tests/d3d12probe/gen-pso-dxil.ps1
  - mesa/tests/d3d12probe/d3d12probe_vdec.h
  - mesa/tests/d3d12probe/d3d12probe_vhist.h
  - mesa/tests/d3d12probe/d3d12probe_vleg.h
  - mesa/tests/d3d12probe/d3d12probe_venc.h
  - mesa/tests/d3d12probe/d3d12probe_vproc.h
  - mesa/tests/d3d12probe/d3d12probe_vlut.h
  - mesa/tests/d3d12probe/d3d12probe_vaux.h
  - mesa/tests/build-tests.ps1
---
# D3D12 视频探针

d3d12probe 的视频组：经 D3D12 运行时的视频接口核对本驱动的视频能力、视频解码、视频编码与视频处理，另有一组核对平面格式纹理的资源、拷贝与平面视图，一组不访问 GPU 的纯逻辑核对；全部离屏。

视频组是 d3d12probe（[探针：计算](../../../d3d12/testing/probe-compute/README.md)）的一组子命令，只在显式给出时运行，不进缺省组。访问 GPU 的组在 DXGI 枚举到的每个硬件适配器上建一次设备，通过 `ID3D12VideoDevice` 查询能力、建解码器并解码、建编码器并编码、建视频处理器并处理；`-vpure` 不建设备，只核对纯逻辑。程序不开窗口，屏幕上不绘制任何内容，输出英文。

## 职责

- `-vcaps`：D3D12 视频能力。QI `ID3D12VideoDevice`、`1`、`2`、`3` 与 `ID3D12VideoDevice4`，编码区域支持时建一张视频编码命令列表；按 mesa d3d12 驱动的查询写法查区域支持、解码 profile 与输出格式、解码支持与解码器堆大小、视频处理的六组格式与路数、运动估计、扩展命令、受保护资源与架构；按 mesa 的编码能力查询次序查 H.264（MAIN、HIGH）与 HEVC（MAIN）的编码能力，再把这几条查询序列各连查 35 次核对回答不变。八项：`vcaps_device`、`vcaps_area`、`vcaps_decode`、`vcaps_process`、`vcaps_misc`、`vcaps_encode_h264`、`vcaps_encode_hevc`、`vcaps_repeat`。
- `-vres`：平面格式视频纹理的资源、拷贝与平面视图。NV12 与 P010 各建 64×64 单层、1920×1080 单层、320×240 三层三种尺寸，打印分配信息与全部子资源的足迹；按运行时的足迹填图样后在直接队列上拷进纹理的每一层再拷回，逐字节比；NV12 320×240 建在 `WRITE_BACK`、`L0` 的自定义堆上，用 `WriteToSubresource` 与 `ReadFromSubresource` 读写两个平面；建平面 SRV（亮度 `R8_UNORM`/`R16_UNORM`、色度 `R8G8_UNORM`/`R16G16_UNORM`）由一份计算着色器读八个固定坐标，与图样比；建解码与编码参考专用的纹理并打印 `hr`。五项：`vres_create`、`vres_copy`、`vres_cpu`、`vres_views`、`vres_refonly`。
- `-vdec`：D3D12 视频解码。用解码探针的内置码流（H.264 四段、HEVC 8 位两段与 10 位一段、VP9 profile 0 两段与 profile 2 一段、AV1 8 位六段与 10 位两段），每帧解进纹理数组里与 DXVA 表面号相同的那一层，读回后与向量的逐帧 CRC32（AV1 为 MD5）比；另有一项把 H.264 的码流放在缓冲的非零对齐偏移 256 处解。八项：`vdec_h264`、`vdec_hevc`、`vdec_hevc10`、`vdec_vp9`、`vdec_vp9p2`、`vdec_av1`、`vdec_av1_10bit`、`vdec_offset`。
- `-vhist`：D3D12 的解码直方图与解码时转换。类 18 对 H.264 NV12 与 HEVC Main10 P010 的分量、分箱与计数位深，类 3 对 H.264 NV12 → NV12 的支持、缩放范围与偶数尺寸位，`DECODE_SUPPORT` 的配置位；解第一段 H.264 baseline 320×240 与 HEVC Main10，每帧 Y、U、V 三个分量的直方图与 CPU 按同一幅原生输出算的逐箱比；再开解码转换、输出宽高各一半，与 CPU 对原生输出的 2×2 平均比。四项：`vhist_caps`、`vhist_h264`、`vhist_hevc10`、`vhist_conv`。全部离屏。
- `-vdeclegacy`：D3D12 视频的旧格式解码。用解码探针的同一批内置码流：MPEG-2、MPEG-1、MPEG-1/2、MPEG-4 Part 2 的 Simple 与 Advanced Simple 九次运行（段与 `-mpeg2`、`-mpeg1`、`-mpeg4` 三组相同；`mpeg1-japad` 经 `MPEG1_AND_MPEG2` 解码，`mpeg1-zelda` 使用 MPEG-1 的 profile，本驱动不报告它，记为 SKIP），每幅图像解进与 DXVA 表面号相同的那一层，完成一帧的图像与参照解码器比块样本和（CRC32 相同时另记逐位相同），MPEG-4 的 N-VOP 也交、输出应等于前向参考；VP8 十八段每段的显示帧与 libvpx 的 MD5 比；profile 报没报按节点元数据（KMTQAITYPE_NODEMETADATA 的 `VDPU121` 节点）判；前后各读一次 Escape 0xE08 判 VDPU121 的 `LegDone`、`LegFail`、`LegTimeout`。二十九项：`vleg_profiles`、`vleg_mpeg2-matrixbench`、`vleg_mpeg2-sony-ct3`、`vleg_mpeg2-field`、`vleg_mpeg2-matrixbench-both`、`vleg_mpeg1-zelda`、`vleg_mpeg1-japad`、`vleg_mpeg1-zelda-both`、`vleg_mpeg4-demo`、`vleg_mpeg4-packed`、`vleg_vp8-own-001`～`018`、`vleg_counters`。
- `-vdecjpeg`：D3D12 视频的 JPEG 解码。用解码探针的十张内置 JPEG（按图的采样选 MJPEG 的 profile：4:2:0、4:2:2、4:4:4，单分量按 4:2:0），另有一张经 `JPEG_VLD_420`、一张 4:2:2 以 YUY2 输出；每张图解一帧后读回，对 WIC 的平面 Y/Cb/Cr 参照算亮度与色度的 PSNR（都不低于 40 dB），单分量的图另核色度全为 `0x80`；profile 报没报按节点元数据的 `RKJPEGD` 节点判；前后各读一次 Escape 0xE08 判 rkjpegd 的 `JpgDone`、`JpgFail`、`JpgTimeout`。十四项：`vjpg_profiles`、`vjpg_jpeg-testorig`、`vjpg_jpeg-ticket267`、`vjpg_jpeg-image-small`、`vjpg_jpeg-mjpeg-field`、`vjpg_jpeg-landscape5`、`vjpg_jpeg-20242`、`vjpg_jpeg-ycbcr444`、`vjpg_jpeg-ycbcr420-dri4`、`vjpg_jpeg-gray`、`vjpg_jpeg-crtab0`、`vjpg_testorig-jpeg420`、`vjpg_ticket267-yuy2`、`vjpg_counters`。
- `-venc`：D3D12 视频编码。探针自己写参数集，按 mesa d3d12 驱动的写法建编码器、在一条编码队列上录 `EncodeFrame`、在另一条上等它并解析元数据；编出的码流在同一适配器上按 `-vdec` 的解码路径解码，逐帧读回与编码探针的源图样比三个平面的 PSNR。元数据、解码回读的帧数与 H.264 的帧号和 POC 在所有适配器上判；PSNR 下限（按各段的源图样取）与 CBR 的码率误差是编码质量与码率控制的期望，只在本驱动上判：别家显卡上 PSNR 低于下限时打一行 `INFO`、该项打 `SKIP reason=driver_specific_value`，码率误差只打印。十项：`venc_h264_cqp`、`venc_h264_cbr`、`venc_hevc_cqp`、`venc_hevc_cbr`、`venc_nonref`、`venc_h264_qpmap`、`venc_hevc_qpmap`、`venc_h264_absmap`、`venc_stats_h264`、`venc_stats_hevc`。后五项中，三张 QP 图（两张相对图与一张绝对图）都每帧核 `AverageQP`，两张相对图另比第一帧字节数与不带图的对照；统计项核帧内与帧间块数。别家显卡上这五项按 `SKIP reason=driver_specific_value` 跳过。
- `-vproc`：D3D12 视频处理。输入是 8×8 平坦块组成的图样（黑、白、灰与六种饱和色），按 mesa d3d12 驱动的写法查 `VIDEO_PROCESS_SUPPORT`、建视频处理器，在视频处理队列上录 `ProcessFrames1`，读回输出后逐块中心与 CPU 按同一颜色矩阵算的参照比，逐通道误差不超过 2；配置与判据照解码探针的 `-d3d11vp`、`-d3d11e2e`。颜色矩阵、缩放、旋转与镜像、源与目标矩形和背景色、四种输入格式、NV12 输出、多路叠层与平面 alpha 在所有适配器上判；bob 去隔行与亮度、对比度滤镜的期望按本驱动的定义算，只在本驱动上判。十四项：`vproc_nv12_bgra_601`、`vproc_nv12_bgra_709`、`vproc_full_range`、`vproc_scale`、`vproc_rotate_mirror`、`vproc_rect_bg`、`vproc_p010_in`、`vproc_yuy2_in`、`vproc_ayuv_in`、`vproc_rgb_in`、`vproc_nv12_out`、`vproc_alpha_blend`、`vproc_bob`、`vproc_procamp`。
- `-vlut`：D3D12 视频处理的一维、三维查找表。`vlut_runtime` 查运行时有没有 `ID3D12VideoDevice5` 与 `ID3D12VideoProcessCommandList5`，行末写所用运行时的 `core=` 与 `sdk=`；`vlut_caps` 查类 53 对两组 `CUSTOM` 输入的 `0x7`/`1024`/`0x3`/`0xF`；`vlut_rgb` 用 64×64 渐变经单位阵 CSC、`(i/1023)^2.2` 的一维表与 17³ 三维表，三线性与四面体各一次，与 CPU 参照每通道差不超过 2；`vlut_yuv` 用常值 NV12 经两张单位映射的表，输出 `(192, 64, 128)`，每通道差不超过 1。四项：`vlut_runtime`、`vlut_caps`、`vlut_rgb`、`vlut_yuv`。全部离屏。
- `-vaux`：D3D12 视频的队列与辅助命令。解码、视频处理、编码三类视频队列各建一条，核对空列表的执行、`Signal` 与 `Wait`，打印各队列与参考队列的时间戳频率；三类视频列表各录 `WriteBufferImmediate`（三种模式）；在一帧工作（解码一帧 H.264、处理一帧、编码一帧）前后写时间戳，与参考队列（计算队列）的时钟校准比；H.264 四段向量逐帧的解码统计查询，另解十二帧各种坏帧（五种要求报错，其余只打印）；查询再解析到非零偏移；`SetPredication` 包住一帧工作。时间戳的 10 毫秒窗与坏帧的 `Status` 是本驱动的取值，别家显卡上读数不符时打一行 `INFO`、该项打 `SKIP reason=driver_specific_value`；两项解码统计（`vaux_decode_stats` 与 `vaux_resolve` 的解码统计部分）在本驱动上 `-expect-h264 off` 时，以及没有报出 H.264 而没给 `-expect-h264`（别家显卡不看开关）时，打 `SKIP reason=profile_not_reported`；本驱动上给了 `on` 而没有报出时判 `FAIL`。六项：`vaux_queue`、`vaux_wbi`、`vaux_timestamp`、`vaux_decode_stats`、`vaux_resolve`、`vaux_predication`。
- `-vpure`：视频组的纯逻辑核对，不建设备。按固定输入核对本驱动适配器的判别、`-expect-*` 的判定、`-Luid` 的解析、本驱动的解码计划表、编码 level 的换算、本驱动编码取值表的自洽、平面格式的子资源号、解码输出的 CRC32 口径，以及编码组的帧计划、PSNR 下限、码率窗、宿主写的参数集与编码元数据的布局，视频处理的 CPU 参照，解码统计结果的布局、坏帧的构造、时间戳的换算，以及本驱动适配器上视频架构 `IOCoherent` 按进程与宿主机器码的期望，`-vcaps` 解码一项对报出的 profile/格式对的记数。十九项。
- `-via d3d12`：一段磁盘上的一致性码流（H.264、HEVC、VP9、AV1）经 `DecodeFrame` 逐帧解码、读回，与解码探针直通方式同一口径算 MD5，写一行 `CONF`。帧循环是解码探针的共用帧循环，本程序只做后端（[一致性码流测试](../conformance/README.md)）；只用一个适配器，缺省第一个本驱动的适配器。
- 判定分两层：通用项（D3D12 接口规则给出的结果）在所有目标适配器上判，建对象或某一步被拒时本驱动判 `FAIL`、别家显卡打 `SKIP reason=<哪一步> hr=`；本驱动的取值只在本驱动的适配器上判，别家显卡上打一行 `INFO` 并打 `SKIP reason=driver_specific_value`（CBR 的码率误差只打印，不打 `SKIP`）。栅栏等待超时（5 秒）在所有适配器上判 `FAIL`，运行函数在下一项前换设备。`-expect-*` 只在本驱动的适配器上起作用。两层的规则见 [design.md](design.md)。

## 用法

```
d3d12probe.exe -vcaps [-Luid <高>:<低>] [-expect-h264 on|off] [-expect-hevc on|off] [-expect-av1 on|off]
               [-expect-h264e on|off] [-expect-hevce on|off] [-debuglayer]
d3d12probe.exe -vres [-Luid <高>:<低>]
d3d12probe.exe -vdec [-Luid <高>:<低>] [-expect-h264 on|off] [-expect-hevc on|off] [-expect-av1 on|off]
d3d12probe.exe -vhist [-Luid <高>:<低>]
d3d12probe.exe -vdeclegacy [-Luid <高>:<低>]
d3d12probe.exe -vdecjpeg [-Luid <高>:<低>]
d3d12probe.exe -venc [-only <子测试名>] [-Luid <高>:<低>] [-expect-h264e on|off] [-expect-hevce on|off]
d3d12probe.exe -vproc [-Luid <高>:<低>]
d3d12probe.exe -vlut [-Luid <高>:<低>]
d3d12probe.exe -vaux [-Luid <高>:<低>] [-expect-h264 on|off]
d3d12probe.exe -vpure
d3d12probe.exe -vcaps -vres -vdec -vdeclegacy -vdecjpeg -venc -vproc -vaux -vpure ...
d3d12probe.exe -h264|-hevc|-vp9|-av1 -file <码流> -via d3d12 [-md5 <逐帧清单>] [-md5all <整段摘要>] [-obu annexb|section5]
               [-save <目录>] [-Luid <高>:<低>] [-debuglayer]
```

| 开关 | 作用 |
|---|---|
| `-vcaps` | 运行能力组的八项 |
| `-vres` | 运行平面格式资源组的五项 |
| `-vdec` | 运行解码组的八项 |
| `-vhist` | 运行解码直方图与解码时转换组的四项 |
| `-vdeclegacy` | 运行旧格式组的二十九项（不用 `-expect-*`：profile 报没报按节点元数据判） |
| `-vdecjpeg` | 运行 JPEG 组的十四项（不用 `-expect-*`） |
| `-venc` | 运行编码组的十一项（含 `venc_h264_ltr`）；可单独与 `-only <子测试名>` 同用 |
| `-vproc` | 运行视频处理组的十四项 |
| `-vlut` | 运行视频处理查找表组的四项 |
| `-vaux` | 运行队列与辅助命令组的六项 |
| `-vpure` | 运行纯逻辑核对，不建设备 |
| `-via d3d12` | 与 `-file <码流>` 和 `-h264`、`-hevc`、`-vp9`、`-av1` 之一同给：一段一致性码流经 D3D12 解码，写一行 `CONF`；`-md5`、`-md5all`、`-obu`、`-save` 的含义与解码探针的 `-file` 相同。与其余各组、`-warp`、`-core`、`-expect-*` 互斥，可带 `-Luid`、`-debuglayer`；用法与原因见[一致性码流测试的接口](../conformance/reference.md)的「`-via d3d12` 的用法」 |
| `-Luid <高>:<低>` | 只测这个 LUID 的适配器。两段都是十六进制，带不带 `0x` 都收；写法与 `-caps` 的 `D12P-ADAPTER ... luid=<高>:<低>` 相同。要与 `-vcaps`、`-vres`、`-vdec`、`-vhist`、`-vdeclegacy`、`-vdecjpeg`、`-venc`、`-vproc`、`-vlut` 或 `-vaux` 同给 |
| `-expect-h264`、`-expect-hevc`、`-expect-av1` | 本驱动的 H.264、HEVC、AV1 解码开关应有的状态，取 `on` 或 `off`。只在本驱动的适配器上起作用：给了时按它判该格式报没报；不给时只核报出的格式。要与 `-vcaps`、`-vdec`、`-venc`、`-vproc` 或 `-vaux` 同给；`-vres` 与 `-vproc` 不用它们，`-vaux` 只用 `-expect-h264`（给了 `off` 时两项解码统计打 `SKIP`，给了 `on` 而没有报出 H.264 时判 `FAIL`） |
| `-expect-h264e`、`-expect-hevce` | 本驱动的 H.264、HEVC 编码开关应有的状态，规则同上；`-vcaps` 用它判编码区域支持与 `ENCODER_CODEC` 的回答（编码区域为假时：给了 `on` 判 `FAIL`，给了 `off` 判 `PASS`；`vcaps_repeat` 在两个编码开关都给了 `off` 时判 `PASS`），`-venc` 用它判 codec 与 profile 报没报 |
| `-debuglayer` | 视频组建设备之前打开 D3D12 调试层（`D3D12GetDebugInterface` 加 `EnableDebugLayer`）。每个子项结束时把设备 `ID3D12InfoQueue` 里存着的消息逐条打一行 `D12P-DBG <严重级> <ID> <文字>`（严重级是 `D3D12_MESSAGE_SEVERITY` 的数值：0=CORRUPTION、1=ERROR、2=WARNING、3=INFO、4=MESSAGE），打印后清空队列；换设备之前也排空一次。没有调试层运行时（缺 `d3d12SDKLayers.dll`）打一行 `D12P-DBG debug_layer=unavailable ...` 并继续运行。排空行不判 `pass`/`fail`，只供读。要与 `-vcaps`、`-vres`、`-vdec`、`-vhist`、`-vdeclegacy`、`-vdecjpeg`、`-venc`、`-vproc`、`-vlut` 或 `-vaux` 同给；不带视频组时也可与 `-sm6` 同给，见[探针：图形](../../../d3d12/testing/probe-graphics/README.md) |

- 几个视频组同时给出时按 `-vcaps`、`-vres`、`-vdec`、`-vhist`、`-vdeclegacy`、`-vdecjpeg`、`-venc`、`-vproc`、`-vlut`、`-vaux`、`-vpure` 的次序运行，每组之前一行 `INFO group <开关>`；程序末行是全部组合计的 `RESULT pass=<n> fail=<n> exit=<n>`。
- 视频组与其它组开关（`-device`、`-mem`、`-draw` 等）、`-warp`、`-core` 同给时按参数错误退出，退出码 2。WARP 没有视频。
- 退出码：0 = `fail=0`；1 = 有失败或探针自身的错误（例如 `-Luid` 找不到硬件适配器）；2 = 参数错误。
- 输出各行的格式见 [reference.md](reference.md)；电脑上与开发板上的运行方法见 [testing.md](testing.md)。

## 边界

- 本驱动视频能力的回答、解码、编码与视频处理的实现归各 D3D12 视频模块；探针只经 D3D12 运行时调用并核对结果。
- 本驱动的解码 profile 计划与视频开关归 [D3D11 视频能力](../../d3d11-video/caps/reference.md)（D3D11 与 D3D12 同一份计划）。
- 本驱动适配器的判别规则取图形探针共用的选法 `mesa\tests\common\adapterpick.h`。
- 不经 D3D 运行时、直接提交寄存器写表的视频测试归[解码探针](../vdecprobe/README.md)与[编码探针](../vencprobe/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa\tests\d3d12probe\d3d12probe.c` | 开关、参数解析、互斥判断与分派 |
| `mesa\tests\d3d12probe\d3d12probe_vpure.h` | 纯逻辑与 `-vpure` 的核对项（不调系统接口、不分配、不写输出）；包含解码探针的建段与共用帧循环的纯逻辑头 |
| `mesa\tests\d3d12probe\d3d12probe_vconf.h` | `-via d3d12`：共用帧循环的 D3D12 后端、适配器的选法与 `CONF` 行 |
| `mesa\tests\d3d12probe\d3d12probe_video.h` | 视频组的框架：运行参数（`-debuglayer` 的打开与 `D12P-DBG` 排空在 `d3d12probe_core.c`，与 `-sm6` 共用）、运行函数、判定的两层、`-vpure` 的运行函数、视频队列与命令列表、视频纹理的建立与按平面上传、读回 |
| `mesa\tests\d3d12probe\d3d12probe_vcaps.h` | `-vcaps` 的八项 |
| `mesa\tests\d3d12probe\d3d12probe_vres.h` | `-vres` 的五项：平面格式纹理的建立与足迹、图样与直接队列上的往返拷贝、自定义堆上的 CPU 读写、平面视图与一份计算着色器、参考专用的资源 |
| `mesa\tests\d3d12probe\hlsl\vres_planes_cs.hlsl` | `-vres` 的计算着色器（容器在 `d3d12probe_vres_dxil.h`，由 `gen-pso-dxil.ps1 -Set vres` 生成） |
| `mesa\tests\d3d12probe\d3d12probe_vdec.h` | 公共解码路径（解码会话、一帧的解码与读回、H.264 的码流遍历）与 `-vdec` 的八项 |
| `mesa\tests\d3d12probe\d3d12probe_vhist.h` | `-vhist` 的四项：直方图与解码时转换的能力查询、逐箱计数与转换读回 |
| `mesa\tests\d3d12probe\d3d12probe_vleg.h` | `-vdeclegacy` 与 `-vdecjpeg`：本适配器的 KMT 节点名与 Escape 0xE08 计数、JPEG 的一帧、MPEG-1/2 与 MPEG-4 的九次运行、VP8 的十八段、JPEG 的十张图与两项专图 |
| `mesa\tests\d3d12probe\d3d12probe_venc.h` | `-venc` 的十项：编码配置的协商、编码会话、一帧的编码与元数据解析、HEVC 码流的解码遍历与 PSNR 比对 |
| `mesa\tests\d3d12probe\d3d12probe_vproc.h` | `-vproc` 的十四项：一个配置的能力查询、处理器与纹理的建立、`ProcessFrames1`、读回与逐块中心比对 |
| `mesa\tests\d3d12probe\d3d12probe_vlut.h` | `-vlut` 的四项：运行时的查找表接口、类 53 的能力查询、一维与三维表的处理与读回 |
| `mesa\tests\d3d12probe\d3d12probe_vaux.h` | `-vaux` 的六项：三类视频列表的同名命令、一帧工作（复用解码、处理与编码组的建法）、查询与再解析、谓词 |

构建：`mesa\tests\build-tests.ps1 -Arch x64|arm64|x86 -Only d3d12probe`。

## 本目录的文件

- [design.md](design.md)：框架、判定的两层、各组的做法与设计选择。
- [reference.md](reference.md)：开关、`TEST` 行名、明细行、API 与 DDI 的能力号对照、依赖的纯逻辑头。
- [testing.md](testing.md)：电脑上的检查表、各组的期望来源、上板用法与验证记录。
- [troubleshooting.md](troubleshooting.md)：输出异常的现象、原因与处理。

## 依赖

- SDK `um\d3d12video.h`（C 接口）；SDK 没有的 `ID3D12VideoDevice4` 与 `ID3D12VideoEncodeCommandList4` 的 IID 取自 mesa 自带的 DirectX-Headers，本地固化。
- SDK `um\d3d12sdklayers.h`（`-debuglayer` 的 `ID3D12InfoQueue`、`D3D12_MESSAGE` 与 IID）。
- `mesa\tests\common\adapterpick.h`（本驱动适配器的判别）。
- 解码探针的纯逻辑头与向量头（`mesa\tests\vdecprobe\`）与编码探针的纯逻辑头 `mesa\tests\vencprobe\vencprobe_core.h`（解码探针的 `vdecprobe_vp.h` 只取纯逻辑段），按相对路径只读包含；清单见 [reference.md](reference.md) 第 6 节。
- 驱动头 `driver\rk3588gpu_wddm.h`（Escape 0xE08 的信封与 `rkgpu_video_state`），同样只读包含。
- WIC（`CLSID_WICImagingFactory`）作 JPEG 的参照，只经 COM 接口调用，链 `ole32`。
