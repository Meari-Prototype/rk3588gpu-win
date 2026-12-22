# D3D12 视频探针的测试

本文件写视频组在电脑上的构建与运行、电脑两块显卡的视频能力、各组的期望来源、开发板上的用法与验证记录。判据的道理见 [design.md](design.md)，输出各行的格式见 [reference.md](reference.md)。

## 构建

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64   -Only d3d12probe -Src <mesa 源码树>
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only d3d12probe -Src <mesa 源码树>
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x86   -Only d3d12probe -Src <mesa 源码树>
```

通过时末行分别是 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64`、`BUILD-TESTS PASS arch=arm64 programs=1 warnings=0 machine=ARM64` 与 `BUILD-TESTS PASS arch=x86 programs=1 warnings=0 machine=X86`。编译以 `/W4 /WX` 进行，任何警告都是失败。

## 电脑上的运行

1. 读适配器的 LUID：`d3d12probe.exe -caps`，取 `D12P-ADAPTER` 行的 `luid=<高>:<低>`。LUID 每次开机可能变。电脑上另有两个说明同为 NVIDIA 的虚拟显示适配器，给 `-Luid` 就不会测到它们。
2. 运行（离屏）：

   ```
   d3d12probe.exe -vcaps -Luid <NVIDIA 的 LUID>
   d3d12probe.exe -vcaps -Luid <Intel 的 LUID>
   d3d12probe.exe -vres
   d3d12probe.exe -vdec -Luid <NVIDIA 的 LUID>
   d3d12probe.exe -vdec -Luid <Intel 的 LUID>
   d3d12probe.exe -vhist -Luid <NVIDIA 的 LUID>
   d3d12probe.exe -vhist -Luid <Intel 的 LUID>
   d3d12probe.exe -venc -Luid <NVIDIA 的 LUID>
   d3d12probe.exe -venc -Luid <Intel 的 LUID>
   d3d12probe.exe -vproc -Luid <NVIDIA 的 LUID>
   d3d12probe.exe -vproc -Luid <Intel 的 LUID>
   d3d12probe.exe -vlut
   d3d12probe.exe -vaux -Luid <NVIDIA 的 LUID>
   d3d12probe.exe -vaux -Luid <Intel 的 LUID>
   d3d12probe.exe -vcaps -vdec -venc -vproc -vaux -Luid <NVIDIA 的 LUID>
   d3d12probe.exe -vpure
   ```

3. 判据：NVIDIA 一份末行 `fail=0`，通用项都 `PASS`，本驱动的取值打 `SKIP reason=driver_specific_value generic=pass`；五个访问 GPU 的组一起在 NVIDIA 上运行一次，末行 `fail=0`；Intel 一份只记录；`-vpure` 末行 `RESULT pass=<n> fail=0 exit=0`。`-vaux` 在 NVIDIA 上六项 `PASS`，读数见下文"`-vaux` 在电脑两块显卡上的读数"。`-vdec` 在别家显卡上的三处约定见下文"`-vdec` 在电脑两块显卡上的读数"。`-venc` 在 NVIDIA 上 `venc_h264_cqp` 的色度 PSNR 低于下限，按本驱动的取值打 `SKIP reason=driver_specific_value generic=pass`；`venc_h264_cbr` 的读数在图样 B 的下限之上，见下文"`-venc` 在电脑两块显卡上的读数"。`-venc` 的后五项（QP 图与统计）在别家显卡上打 `SKIP reason=driver_specific_value`，因为平均 QP、第一帧字节数与统计计数都是本驱动的取值，见同一节。`-vproc` 在 NVIDIA 上十三项 `PASS`，`vproc_procamp` 打 `SKIP reason=driver_specific_value generic=pass`，见下文"`-vproc` 在电脑两块显卡上的读数"。`-vhist` 四项在 NVIDIA 上 `vhist_caps`、`vhist_conv` 打 `SKIP reason=driver_specific_value generic=pass`（直方图的分量只有 Y 一位，转换只报同尺寸），`vhist_h264`、`vhist_hevc10` `PASS`；Intel 上四项都打 `SKIP reason=driver_specific_value generic=pass`（第 1 帧起的直方图与它的计数不同，160×120 越出它报的缩放下限），见下文"`-vhist` 在电脑两块显卡上的读数"；不给 `-Luid` 时四个硬件适配器一次运行完，末行 `RESULT pass=6 fail=0 exit=0`。`-vlut` 四项在电脑上都打 `SKIP reason=runtime_no_lut`（系统的 `D3D12Core.dll` 是 26100 一代，没有 `ID3D12VideoDevice5` 与 `ID3D12VideoProcessCommandList5`，其余三项不运行，单独运行末行 `RESULT pass=0 fail=0 exit=0`），见下文"`-vlut` 在电脑两块显卡上的读数"；`-vres` 不给 `-Luid` 运行一次：四个硬件适配器（三个 NVIDIA 的 LUID 与 Intel）各五项都 `PASS`，末行 `RESULT pass=20 fail=0 exit=0`。

### 电脑检查表

| 命令 | 适配器 | 各项 | 末行 |
|---|---|---|---|
| `-vcaps -Luid <NVIDIA>` | NVIDIA GeForce RTX 4070 SUPER | `vcaps_device`、`vcaps_area`、`vcaps_repeat` `PASS`；`vcaps_decode`、`vcaps_process`、`vcaps_misc`、`vcaps_encode_h264`、`vcaps_encode_hevc` `SKIP reason=driver_specific_value generic=pass` | `RESULT pass=3 fail=0 exit=0` |
| `-vcaps -Luid <Intel>` | Intel UHD Graphics 770 | 与 NVIDIA 相同 | `RESULT pass=3 fail=0 exit=0` |
| `-vdec -Luid <NVIDIA>` | NVIDIA GeForce RTX 4070 SUPER | `vdec_h264`、`vdec_hevc`、`vdec_hevc10`、`vdec_vp9`、`vdec_offset` `PASS`（`vdec_vp9` 的 66×66 一段按名单跳过）；`vdec_vp9p2` `SKIP reason=vendor_small_size_device_removed`；`vdec_av1`、`vdec_av1_10bit` `SKIP reason=driver_specific_value generic=pass`（胶片颗粒一段；`vdec_av1` 的 66×66 一段按名单跳过） | `RESULT pass=5 fail=0 exit=0` |
| `-vdec -Luid <Intel>` | Intel UHD Graphics 770 | `vdec_h264`、`vdec_hevc`、`vdec_hevc10`、`vdec_vp9`、`vdec_offset` `PASS`；`vdec_vp9p2` `SKIP reason=vendor_small_size_device_removed`；`vdec_av1`、`vdec_av1_10bit` `FAIL`（AV1 非颗粒段的输出与向量不同，仅记录） | `RESULT pass=5 fail=2 exit=1` |
| `-vhist -Luid <NVIDIA>` | NVIDIA GeForce RTX 4070 SUPER | `vhist_h264`、`vhist_hevc10` `PASS`；`vhist_caps`、`vhist_conv` `SKIP reason=driver_specific_value generic=pass`（类 18 的分量只有 Y、转换的缩放范围只有解码尺寸） | `RESULT pass=2 fail=0 exit=0` |
| `-vhist -Luid <Intel>` | Intel UHD Graphics 770 | 四项都 `SKIP reason=driver_specific_value generic=pass`（计数位深 24、第 1 帧起的直方图与 CPU 不同、160×120 在缩放下限之外） | `RESULT pass=0 fail=0 exit=0` |
| `-venc -Luid <NVIDIA>` | NVIDIA GeForce RTX 4070 SUPER | `venc_hevc_cqp`、`venc_hevc_cbr`、`venc_nonref` `PASS`；`venc_h264_cqp` `SKIP reason=driver_specific_value generic=pass`（图样 A 的色度低于下限，显卡编码器的行为，见下文）；`venc_h264_cbr` 的各项按图样 B 的下限都不低于，这一次运行按 41～51 档 18 dB 的下限判 `SKIP`；QP 图与统计五项 `SKIP reason=driver_specific_value` | `RESULT pass=3 fail=0 exit=0` |
| `-venc -Luid <Intel>` | Intel UHD Graphics 770 | `venc_h264_cbr` `SKIP reason=encoder_support ... validation=0x10`；其余四项 `FAIL`（`resolved_metadata_not_written`，只记录）；QP 图与统计五项 `SKIP reason=driver_specific_value` | `RESULT pass=0 fail=4 exit=1` |
| `-vproc -Luid <NVIDIA>` | NVIDIA GeForce RTX 4070 SUPER | 前十二项与 `vproc_bob` `PASS`；`vproc_procamp` `SKIP reason=driver_specific_value generic=pass`（滤镜定义不同，见下文） | `RESULT pass=13 fail=0 exit=0` |
| `-vres`（不给 `-Luid`） | NVIDIA GeForce RTX 4070 SUPER 的三个 LUID 与 Intel UHD Graphics 770 | 每个适配器五项都 `PASS`（读数据见下文"`-vres` 在电脑上的读数"） | `RESULT pass=20 fail=0 exit=0` |
| `-vproc -Luid <Intel>` | Intel UHD Graphics 770 | `vproc_scale`、`vproc_rect_bg` `FAIL`（缩到 3/4 时块中心带进邻块的颜色，只记录）；`vproc_procamp` `SKIP reason=driver_specific_value generic=pass`；其余十一项 `PASS` | `RESULT pass=11 fail=2 exit=1` |
| `-vaux -Luid <NVIDIA>` | NVIDIA GeForce RTX 4070 SUPER | 六项 `PASS` | `RESULT pass=6 fail=0 exit=0` |
| `-vlut`（不给 `-Luid`） | NVIDIA GeForce RTX 4070 SUPER 的三个 LUID 与 Intel UHD Graphics 770 | 每个适配器 `vlut_runtime` `SKIP reason=runtime_no_lut`（系统运行时没有 `ID3D12VideoDevice5` 与 `ID3D12VideoProcessCommandList5`），其余三项不运行、各打同一原因的 `SKIP` | `RESULT pass=0 fail=0 exit=0` |
| `-vaux -Luid <Intel>` | Intel UHD Graphics 770 | `vaux_wbi` `SKIP reason=write_buffer_immediate_support`；`vaux_decode_stats` `SKIP reason=driver_specific_value generic=pass`（坏帧的 `Status` 为 0）；`vaux_predication` `FAIL`（视频处理在谓词值 1 时也被跳过，只记录）；其余三项 `PASS` | `RESULT pass=3 fail=1 exit=1` |
| `-vcaps -vdec -venc -vproc -vaux -Luid <NVIDIA>` | NVIDIA GeForce RTX 4070 SUPER | 各项与各组单独运行时相同（`venc_h264_cbr` 按量化噪声下限为 `PASS`） | `RESULT pass=31 fail=0 exit=0` |
| `-vpure` | — | 二十二项 `PASS` | `RESULT pass=22 fail=0 exit=0 skip=0` |
| `-<格式组> -file <码流> -via d3d12 -Luid <NVIDIA>`（经运行脚本，十五段电脑名单） | NVIDIA GeForce RTX 4070 SUPER | 十二段 `pass`；两段按小尺寸护栏 `unsupported`；`RAP_B_Bossen_2` `fail`（该显卡经 D3D11 同样不符） | `RUN-VCONF: DONE mode=d3d12 ran=15 skipped=0 total=15 pass=12 fail=1 unsupported=2 parser=0 other=0` |
| 同上，`-Luid <Intel>` | Intel UHD Graphics 770 | 十三段 `pass`；两段按小尺寸护栏 `unsupported` | `RUN-VCONF: DONE mode=d3d12 ran=15 skipped=0 total=15 pass=13 fail=0 unsupported=2 parser=0 other=0` |

## 电脑两块显卡的视频能力

两块显卡三类视频区域都支持，电脑上的期望值可以以两块显卡为准。读数：

| 项 | NVIDIA GeForce RTX 4070 SUPER | Intel UHD Graphics 770 |
|---|---|---|
| 设备 | `11_0` 建成 | `11_0` 建成 |
| `FEATURE_AREA_SUPPORT` | `hr=0x00000000 decode=1 process=1 encode=1` | `hr=0x00000000 decode=1 process=1 encode=1` |
| QI `ID3D12VideoDevice`、`1`、`2`、`3`、`4` | 全部 `0x00000000` | 全部 `0x00000000` |
| 编码列表：建 `ID3D12VideoEncodeCommandList2`；QI 4 | `0x00000000`；`0x80004002` | `0x00000000`；`0x80004002` |
| 解码 profile 个数 | 17 | 15 |
| 计划内七对 | 都报出，`DecodeTier` 2 | 都报出，`DecodeTier` 2 |
| 解码器堆 `L0`/`L1`（H.264 NV12） | 500376 / 439552 | 0 / 0 |
| 解码转换（H.264 NV12 → B8G8R8A8） | 不支持 | 支持 |
| 解码直方图（H.264 NV12） | Y 分量、256 档、32 位 | Y 分量、256 档、24 位 |
| `PROCESS_SUPPORT` 六组 | 都 `SUPPORTED` | 都 `SUPPORTED` |
| 最大输入路数 | 5 | 16 |
| 运动估计、扩展命令、受保护资源 | 支持；扩展命令 4 条 | 运动估计与受保护资源不支持；扩展命令 2 条 |
| `ARCHITECTURE.IOCoherent` | 1 | 1 |

`ID3D12VideoDevice4` 在两块显卡上都能 QI，`ID3D12VideoEncodeCommandList4` 都不能（`E_NOINTERFACE`）。

编码能力（`vcaps_encode_h264`、`vcaps_encode_hevc` 的读数；两块显卡上每次查询都返回 `S_OK`，`vcaps_repeat` 三条序列 35 次都相同）：

| 项 | NVIDIA GeForce RTX 4070 SUPER | Intel UHD Graphics 770 |
|---|---|---|
| H.264 MAIN、HIGH 的 level 枚举 | 0～19 | 0～16 |
| H.264 输出分辨率 | 160×64～4096×4096，倍数 2/2 | 16×16～4096×4096，倍数 1/1 |
| H.264 切片方式（每帧 N 片、每片 N 行、方块数、字节数、`FULL_FRAME`） | 1、1、1、0、1 | 1、1、0、0、1 |
| H.264 `ENCODER_SUPPORT1` | `support=0xfbdf validation=0x0`，建议 level 11，`SubregionBlockPixelsSize` 16，`QPMapRegionPixelsSize` 16 | `support=0x778d validation=0x0`，建议 level 11，`SubregionBlockPixelsSize` 16，`QPMapRegionPixelsSize` 16 |
| H.264 图像控制 `L0P/L1B/DPB/LTR` | 8 / 7 / 8 / 8 | 2 / 0 / 16 / 1 |
| H.264 配置标志 MAIN / HIGH；去块方式 | `0xf3` / `0xfb`；`0x7` | `0x3f` / `0x3f`；`0x1` |
| H.264 资源要求：码流对齐、元数据对齐、最大元数据 | 1、256、2163712 | 4096、4、65535 |
| HEVC MAIN 的 level 枚举；最大 tier | 0～12；HIGH | 0～12；HIGH |
| HEVC 配置组（第 0 组是本驱动的一组） | 第 0 组不支持，第 1、2 组支持；协商出第 1 组（CU 16～32、TU 4～32、深度 3/3） | 协商出第 5 组（CU 8～64、TU 4～32、深度 2/2） |
| HEVC 输出分辨率 | 160×64～8192×8192，倍数 2/2 | 64×64～16384×16384，倍数 1/1 |
| HEVC `ENCODER_SUPPORT1` | `support=0xfbdf validation=0x0`，建议 level 5，`SubregionBlockPixelsSize` 32，`QPMapRegionPixelsSize` 32 | `support=0x774d validation=0x0`，建议 level 5，`SubregionBlockPixelsSize` 64，`QPMapRegionPixelsSize` 32 |
| P010 输入 | H.264、HEVC MAIN 都不支持 | HEVC MAIN 支持 |
| 码率控制方式五种、帧内刷新两种 | 都支持 | 都支持 |
| H.264 HIGH_10、HEVC MAIN10、AV1 编码 | HIGH_10 不支持；MAIN10 与 AV1 支持 | HIGH_10 与 AV1 不支持；MAIN10 支持 |

### 本驱动的编码能力

`vcaps_encode_h264`、`vcaps_encode_hevc` 在本驱动的适配器上逐项核下表（D3D12 视频的设计中能力查询的编码各行；表在 `d3d12probe_vpure.h` 的 `d12v_enc_own` 与 `d12v_enc_judge` 中）：

| 能力 | H.264（MAIN、HIGH） | HEVC（MAIN） |
|---|---|---|
| `ENCODER_CODEC` | 按 `-expect-h264e` | 按 `-expect-hevce`；AV1 不报 |
| `ENCODER_PROFILE_LEVEL` | level 枚举 0～16（5.2）；HIGH_10 不支持 | level 枚举 0～10（6），最大 tier MAIN；MAIN10 不支持 |
| `ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT` | 0 | 0 |
| `ENCODER_OUTPUT_RESOLUTION` | 64×64～4096×2304，倍数 2/2 | 同左 |
| `ENCODER_INPUT_FORMAT` | NV12 支持，P010 不支持 | 同左 |
| `ENCODER_RATE_CONTROL_MODE` | CQP、CBR、VBR 支持；QVBR 不支持；ABSOLUTE_QP_MAP 与 `ENCODER_SUPPORT1` 的 `RATE_CONTROL_DELTA_QP_AVAILABLE` 一致（驱动按启用的视频特性版本报 QP 图，探针读不到版本，按支持位判） | 同左 |
| `ENCODER_INTRA_REFRESH_MODE` | 只有 NONE | 同左 |
| `ENCODER_FRAME_SUBREGION_LAYOUT_MODE` | 只有 `FULL_FRAME` | 同左 |
| `ENCODER_CODEC_CONFIGURATION_SUPPORT` | MAIN 与 HIGH 报 CABAC；只有 HIGH 报自适应 8×8 变换；去块方式 0～2（`0x7`） | 第 0 组（CU 8～64、TU 4～32、深度 0/0）支持，协商出第 0 组；mesa 六组的回答只打印 |
| `ENCODER_SUPPORT1`（入参见 [reference.md](reference.md) 3.1 节） | `GENERAL_SUPPORT_OK`、`ValidationFlags` 0、不置 `RECONSTRUCTED_FRAMES_REQUIRE_TEXTURE_ARRAYS`；`MaxSubregionsNumber` 1、`SubregionBlockPixelsSize` 16、`QPMapRegionPixelsSize` 在置 `RATE_CONTROL_DELTA_QP_AVAILABLE` 时 16、不置时 0，建议 level 11（4） | 同左，`SubregionBlockPixelsSize` 8、`QPMapRegionPixelsSize` 同左，建议 level 5（4） |
| `ENCODER_CODEC_PICTURE_CONTROL_SUPPORT` | `MaxL0ReferencesForP` 1、`MaxL1ReferencesForB` 0、`MaxDPBCapacity` 2、长期参考 1（`VideoEncodeH264Ltr` 缺省开；`-expect-h264ltr off` 时核 1 与 0） | 同左 |
| `ENCODER_RESOURCE_REQUIREMENTS` | 两个对齐值大于 0 且是 2 的幂；`MaxEncoderOutputMetadataBufferSize` 大于 0 | 同左 |
| `ENCODER_HEAP_SIZE`（最大 level、1920×1080） | 支持，`L0` 大于 0 | 同左 |

- HEVC 的 `SubregionBlockPixelsSize` 必须是 8：mesa 写 HEVC SPS 的编码宽高是按它对齐的宽高（`d3d12_video_encoder_bitstream_builder_hevc.cpp` 的 `build_sps`），硬件按 8 对齐编，报 64 时 1080 行的 SPS 会写成 1088，与硬件编出的 1080 行不一致。
- HEVC 配置组：本驱动只收变换层次深度 0/0，mesa 自带的六组都不是这一组。探针把本驱动的一组放在最前面，电脑显卡与本驱动都能协商出一组。

## `-vres` 在电脑上的读数

`d3d12probe.exe -vres` 不给 `-Luid`，四个硬件适配器（NVIDIA GeForce RTX 4070 SUPER 的三个 LUID 与 Intel UHD Graphics 770）各五项，末行 `RESULT pass=20 fail=0 exit=0`。两块显卡的读数相同，有两处例外（`vres_cpu` 的分配大小与 `vres_refonly` 的大小）：

| 读数 | NVIDIA GeForce RTX 4070 SUPER | Intel UHD Graphics 770 |
|---|---|---|
| `vres_create`：NV12 64×64×1 的分配与足迹 | `alloc=65536 align=65536`；平面 0 `offset=0 row_pitch=512 rows=64 row_bytes=64`，平面 1 `offset=32768 rows=32 row_bytes=64` | 同左 |
| `vres_create`：NV12 1920×1080×1 | `alloc=3145728`；平面 0 `row_pitch=2048 rows=1080 row_bytes=1920`，平面 1 `offset=2211840 rows=540` | 同左 |
| `vres_create`：NV12 320×240×3 | `alloc=393216`；三个层的平面 0 偏移 0、122880、245760，平面 1 偏移 368640、430080、491520；`row_pitch=512`，`rows=240` 与 `120`，`row_bytes=320` | 同左 |
| `vres_create`：P010 64×64×1 与 1920×1080×1 | `alloc=65536`（`row_bytes=128`，平面 1 `offset=32768`）；`alloc=6291456`（`row_pitch=4096 rows=1080 row_bytes=3840`，平面 1 `offset=4423680 rows=540`） | 同左 |
| `vres_create`：P010 320×240×3 | `alloc=786432`；平面 0 偏移 0、245760、491520，平面 1 偏移 737280、860160、983040；`row_pitch=1024`，`row_bytes=640` | 同左 |
| `vres_copy`：六种配置各层的往返 | 逐字节相同（`mismatch=0`），三层的配置每层都比 | 同左 |
| `vres_cpu`：NV12 320×240 的自定义堆 | `uma=0 alloc=131072`；`WriteToSubresource` 与 `ReadFromSubresource` 两个平面都 `S_OK`，`row_pitch=512,512 rows=240,120`，`mismatch=0` | `uma=1 alloc=262144`；其余相同 |
| `vres_views`：三种配置 | 每个配置 24 个读数都相符（`mismatches=0`） | 同左 |
| `vres_refonly`：三张纹理 | 都 `create_hr=0x00000000`；NV12 解码参考 `alloc=3145728`、P010 解码参考 `alloc=6291456`、NV12 编码参考 `alloc=3145728` | 都 `create_hr=0x00000000`；`alloc=3735552`、`7405568`、`3735552` |

- 运行时给出的足迹与驱动内部的布局不同：运行时的行距至少 512 字节、平面之间按 64 KiB 或按整层对齐（NV12 64×64 的平面 1 在 32768），驱动自己的日志里是行距 256、平面 1 在 16384（1920×1080 是 2048 与 2228224，P010 1920×1080 是 3840 与 4177920）。探针不按驱动的内部布局算足迹，只用打印的行对照驱动日志。
- MipLevels 为 1 时子资源号 = 层 + 平面 × 层数，三层纹理因此是 0、1、2 为三个层的亮度平面，3、4、5 为三个层的色度平面；`vres_copy` 每层的明细行把两个平面的子资源号成对写出。
- 自定义堆：两块显卡都建得出 `WRITE_BACK`、`L0` 的堆，`Map(0, NULL)`（`ppData` 传 `NULL`）也成功；Intel 是 UMA 架构，分配大小比 NVIDIA 大一倍。
- 平面视图：单层纹理与三层纹理都按 `TEXTURE2DARRAY`、`ArraySize` 1 建视图，三层纹理取第 1 层，两块显卡的 24 个读数都相符。

## `-vdec` 在电脑两块显卡上的读数

| 段 | NVIDIA GeForce RTX 4070 SUPER | Intel UHD Graphics 770 |
|---|---|---|
| H.264 四段（320×240，13 帧） | 全部相同 | 全部相同 |
| HEVC 8 位两段（22 帧中 16 帧）与 10 位一段（6 帧，P010） | 全部相同 | 全部相同 |
| VP9 `vp9-conf-lf-deltas`（30 个显示帧） | 全部相同 | 全部相同 |
| VP9 `vp9-conf-size-66x66` | `DECODE_SUPPORT` 报 `support=0x1 tier=2`，建解码器堆返回 `0x887a0005`，设备被移除（`0x887a0020`） | 解出，10 个显示帧中 4 帧相同，第一处不符是解码序号 5 |
| VP9 profile 2 `vp9-conf-10bit-yuv420`（160×90） | 同 66×66：`support=0x1 tier=2`，建解码器堆时设备被移除 | 10 个显示帧全部相同 |
| AV1 `av1-1-b8-01-size-66x66` | 同上：建解码器堆时设备被移除，其后五段不再运行 | 两帧都与向量不同 |
| AV1 8 位其余五段 | 跳过 66×66 一段另行运行时：196×196、cdfupdate、mfmv、intrabc 四段全部相同；`film_grain-50` 10 帧都不同 | 只有 1920×1080 的 intrabc 一段相同 |
| AV1 10 位两段 | `quantizer-40` 两帧相同；`film_grain-50` 10 帧都不同 | 两段都不同 |
| `vdec_offset`（偏移 256） | 3 帧全部相同 | 3 帧全部相同 |

上表"66×66"与"160×90"两行与 AV1 66×66 一段是按名单跳过之前的读数；现在这三段在别家显卡上不建对象（见第一条）。

- 小尺寸段：NVIDIA 的 `DECODE_SUPPORT` 对 66×66 与 160×90 都报支持（`SupportFlags` 0x1、`DecodeTier` 2），建解码器成功，而建解码器堆（以及查 `DECODER_HEAP_SIZE`）返回 `0x887a0005`、设备被移除（`0x887a0020`），这是显卡驱动的问题。解码探针经 D3D11 时同一块显卡在 `GetVideoDecoderConfigCount` 一步就回答 0 个配置，不会走到建堆。因此 `vp9-conf-size-66x66`、`vp9-conf-10bit-yuv420`、`av1-1-b8-01-size-66x66` 三段在别家显卡上按段名不建任何对象，打一行 `SKIP segment=<段名> reason=vendor_small_size_device_removed`，其余段照比；`vdec_vp9p2` 只有这一段，整项打 `SKIP reason=vendor_small_size_device_removed`。本驱动上这三段仍然运行并比对。
- 胶片颗粒段：NVIDIA 上把图像参数的 `film_grain.apply_grain` 清 0 后解出的 MD5 与不清时逐帧相同，说明输出层里是未加颗粒的帧。本探针不开解码转换，输出层同时是参考层，这种布局下别家显卡不把颗粒加进输出。因此 `film_grain-50` 的 8 位与 10 位两段只在本驱动上与向量的 MD5 比；别家显卡上仍然解码，相同帧数与第一处不符的 MD5 写进 `INFO driver_specific_value` 一行，该项打 `SKIP reason=driver_specific_value generic=pass`，不计失败。
- `vdec_offset`：`D3D12_VIDEO_DECODE_COMPRESSED_BITSTREAM.Offset` 须按 `D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT`（256 字节）对齐 [SDK: um\d3d12.h:1396]，运行时在 `DecodeFrame` 上校验该对齐（调试层 1110 号消息）。探针取非零对齐偏移 256，使码流不在缓冲起点且符合接口对齐要求；两块显卡上 3 帧全部与向量相同，调试层无错误消息。明细行的 `offset_rule` 写出头文件常量定义与调试层规则原文。
- Intel 的 AV1：除 1920×1080 的 intrabc 一段外，各段的输出都与向量不同，只记录，不作判据。

## `-vhist` 在电脑两块显卡上的读数

| 读数 | NVIDIA GeForce RTX 4070 SUPER | Intel UHD Graphics 770 |
|---|---|---|
| 类 18：H.264 NV12 1920×1080 与 HEVC Main10 P010 1920×1080 | `components=0x1 bins=256 bits=32`（只有 Y） | `components=0x1 bins=256 bits=24`（只有 Y，24 位计数） |
| 类 3：H.264 NV12 1920×1080 → NV12 960×540 | `support=0x1 range=1920x1080..1920x1080 flags=0x0`（只报同尺寸，没有缩放） | `support=0x1 range=128x128..4096x4096 flags=0x2` |
| `DECODE_SUPPORT` 的 `ConfigurationFlags`（H.264 NV12 1920×1080） | `config=0x0` | `config=0x0` |
| `vhist_h264`（baseline 320×240，3 帧） | 3 帧的 Y 直方图与 CPU 逐箱相等 | 第 0 帧相等，第 1、2 帧的直方图与 CPU 不同（`totals` 仍是 76800，读数写进 `INFO`），只记录 |
| `vhist_hevc10`（320×256 P010，6 帧） | 6 帧都逐箱相等 | 第 0 帧相等，其余 5 帧不同，只记录 |
| `vhist_conv`（160×120 输出） | 不运行：160×120 不在 `range=1920x1080..1920x1080` 之内 | 不运行：高 120 小于 `MinHeight=128` |

- 两块显卡都报"直方图只有 Y 分量"，本组因此只比 Y（`mask=0x1`）；本驱动报 0x7，三个分量都比。
- NVIDIA 的 `DECODE_CONVERSION_SUPPORT` 把 `OutputSizeRange` 报成解码尺寸本身，表示只支持不缩放的转换；本组的输出是一半，因此不运行转换。Intel 报的下限是 128×128，本组的 160×120 高度不够。
- Intel 从第 1 帧起直方图不同：`totals` 仍是该分量的样本数，说明缓冲里有计数，只是分布与 CPU 按解码器堆的可见区算的不同（第 0 帧相同）。这一项按本驱动的取值判，别家显卡只记录。
- 本次运行在四个硬件适配器上一次完成：`RESULT pass=6 fail=0 exit=0`（三个 NVIDIA 的 LUID 各 `vhist_h264`、`vhist_hevc10` 两项 `PASS`）。


## `-vdeclegacy`、`-vdecjpeg` 在电脑上的读数

`d3d12probe.exe -vdeclegacy -vdecjpeg` 不给 `-Luid`，四个硬件适配器（NVIDIA GeForce RTX 4070 SUPER 的三个 LUID 与 Intel UHD Graphics 770）各运行两组，末行 `RESULT pass=4 fail=0 exit=0`：`vleg_profiles` 在四个适配器上都是 `PASS`，其余 168 项都 `SKIP`（两组共 4 个适配器 × 43 项，其中 4 个 `vleg_profiles` 通过）。

| 读数 | NVIDIA GeForce RTX 4070 SUPER（a1） | Intel UHD Graphics 770（a2） |
|---|---|---|
| `vleg_profiles` 的六个旧格式 profile | MPEG-2、MPEG-2 and 1、MPEG-4 Part 2 Simple 与 Advanced Simple 报出（`reported=1`），MPEG-1 与 VP8 不报；`expect=none`、`PASS` | 只有 MPEG-2 报出，其余五行不报；`expect=none`、`PASS` |
| `vjpg_profiles` 的六个 MJPEG/JPEG profile | 六个都不报，`SKIP a1 reason=profile_not_reported profiles=6` | 同左（`SKIP a2 ...`） |
| 各段与各图 | 没有 `VDPU121`、`RKJPEGD` 节点：按 `SKIP reason=no_vdpu121_node`、`reason=profile_not_reported` 跳过，不建解码器 | 同左 |
| Escape 0xE08 | `nt=0xc000000d status=0x00000000 bytes=0`（同一块显卡的 a3、a4 两个 LUID 回 `nt=0 status=0 bytes=0`） | `nt=0xc000000d status=0x00000000 bytes=0` |
| 末行 | 两个组一起 `RESULT pass=4 fail=0 exit=0` | 同左 |

- 两组的 profile 期望按节点元数据推。电脑上元数据查得到（明细行写 `node metadata read`），但没有 `VDPU121`、`RKJPEGD` 两个名字，因此别家显卡上不判"该报出"；NVIDIA 报出 MPEG-2 一组是它自己的能力，探针只记录、不核。
- Escape 0xE08 在别家显卡上读不到：它不是那些驱动的私有码，`nt` 或写回的字节数说明这一点。读数写进明细行，作业计数另打 `SKIP reason=video_state_unreadable`；这两组在电脑上没有节点，先按节点跳过。
- 各段的解码在电脑上一次也没有进入：没有 `VDPU121` 节点时在运行前就跳过，不建解码器、不建纹理，与解码探针 `-d3d11legacy` 的判据相同。

## `-venc` 在电脑两块显卡上的读数

| 项 | NVIDIA GeForce RTX 4070 SUPER | Intel UHD Graphics 770 |
|---|---|---|
| `venc_h264_cqp` | 60 帧元数据相符；PSNR 最小值 Y 53.75、U 31.23、V 31.24 dB，7 帧的 U 或 V 低于 33 dB（第一帧是第 10 帧） | 解析后的元数据缓冲没有被写 |
| `venc_h264_cbr` | 码率 4233876 bit/s，误差 +5.85%；PSNR 最小值 Y 17.47、U 24.55、V 24.54 dB（第 59 帧）；38 帧的 Y 低于 18 dB（第一帧是第 22 帧，`AverageQP` 47）；图样 B 的下限按量化噪声算，`AverageQP` 47 为 11.60 dB，各帧都在它之上 | `ENCODER_SUPPORT1` 不给 `GENERAL_SUPPORT_OK`，`ValidationFlags` 0x10 |
| `venc_hevc_cqp` | 配置取 mesa 的第 1 组（CU 16～32、TU 4～32、深度 3/3），`SubregionBlockPixelsSize` 32，编码宽高 1280×736；PSNR 最小值 Y 52.58、U 55.00、V 54.72 dB | 解析后的元数据缓冲没有被写 |
| `venc_hevc_cbr` | 码率 4008272 bit/s，误差 +0.21%；PSNR 最小值 Y 18.56、U 23.18、V 23.18 dB | 解析后的元数据缓冲没有被写 |
| `venc_nonref` | 帧号与 POC 与帧计划相同；PSNR 最小值 Y 51.66、U 36.16、V 34.21 dB | 解析后的元数据缓冲没有被写 |
| QP 图与统计五项 | `SKIP reason=driver_specific_value`：平均 QP、第一帧字节数与统计计数都是本驱动的取值，别家显卡上没有判据 | 同左 |

- `venc_h264_cqp` 的色度：图样 A 的色度整帧一个值、每帧变 4 级，8 帧一循环。NVIDIA 的 H.264 编码器对这种整帧的小幅色度变化有时不编残差：第 10 帧源图样的 U 是 104，解出的 U 平均值是 97.01（相差 7 级，PSNR 31.24 dB）；偏差出自编码器的模式选择，另行读回编码器自己的重建帧核对过。同一图样经 HEVC 编码时三个平面都在 52 dB 以上。该项的 `INFO driver_specific_value` 一行：`psnr_below_floor frames=7 first frame=10 plane=u psnr=31.237 floor=33 avg_qp=26`。
- `venc_h264_cbr` 的亮度：图样 B 是逐像素独立的噪声，4 Mbit/s 下 1920×1080 每像素约 0.07 bit，编码器把 `AverageQP` 推到 47～51，Y 的 PSNR 在 17.5～18.0 dB。图样 B 的下限按量化噪声算（`AverageQP` 47 为 11.60 dB、51 为 7.58 dB），这些读数在它之上，这一项按判据判 `PASS`。上文表里"38 帧的 Y 低于 18 dB"与下引的 `INFO` 行是这一次运行按 41～51 档 18 dB 比较时记下的：`psnr_below_floor frames=38 first frame=22 plane=y psnr=17.996 floor=18 avg_qp=47`。同一图样、同一码率经 HEVC 编码时 Y 最低 18.56 dB。
- D3D12 与 H.264、HEVC 规范都不规定编码质量，`venc_h264_cqp` 的色度偏差是显卡编码器的质量取舍，因此 PSNR 下限只在本驱动上判；别家显卡上低于下限时该项打 `SKIP reason=driver_specific_value generic=pass`，不计失败。
- Intel：`EncodeFrame` 写了码流（`FrameStartOffset` 处是 H.264 的 `00 00 01 25` 与 HEVC 的 `00 00 01 26 01` 片 NAL），但 `ResolveEncoderOutputMetadata` 之后，READBACK 堆上的解析后的元数据缓冲仍是 CPU 预填的 `0xFF`；缓冲加大到 64 KB 时结果相同。没有哪一步返回失败，因此按通用项的元数据不符判 `FAIL`，只记录，不作判据。

## `-vproc` 在电脑两块显卡上的读数

| 读数 | NVIDIA GeForce RTX 4070 SUPER | Intel UHD Graphics 770 |
|---|---|---|
| `VIDEO_PROCESS_SUPPORT` 的 `FeatureSupport` | `0x7f` | `0x3f`（没有 `PIXEL_ASPECT_RATIO`） |
| `ScaleSupport.OutputSizeRange` | 64×64～16384×16384 | 8×8～8192×8192 |
| `DeinterlaceSupport`、`FilterSupport` | `0x80000001`（bob 与自定义）、`0xff` | 同左 |
| 亮度滤镜的范围与乘数 | −101～101，默认 0，乘数 1.0 | −1000～1000，默认 0，乘数 0.1 |
| 对比度滤镜的范围与乘数 | 40～160，默认 100，乘数 1.0 | 0～1000，默认 100，乘数 0.01 |
| `vproc_scale.down`（128×128 → 96×96） | 256 个块中心全部相符 | 144 个超差，例如 (15,3) 期望 (128,128,128)、读到 (122,131,131) |
| `vproc_rect_bg.background`（整帧缩到 3/4） | 368 个点全部相符 | 144 个超差，同上 |
| `vproc_bob` | 两次 `OutputIndex` 的 64 个带中心都是该场的颜色 | 同左 |
| `vproc_procamp` | 两个配置的输出与不加滤镜时相同：亮度级别 32 时 (4,4) 读到 (0,0,0)，对比度级别 160 时 (20,4) 读到 (128,128,128) | 亮度级别 32（实际系数 3.2）时 (4,4) 读到 (2,4,2)；对比度级别 160（实际系数 1.6）时 (20,4) 的灰块读到 (205,204,205)，本驱动的定义期望 (128,128,128)；读数约等于 128 × 1.6，对比度的支点在黑 |

- 两块显卡的 `vproc_bob` 都通过；解码探针 `-d3d11e2e` 在同一块 NVIDIA 显卡上的 `vp_deint_bob` 同样通过（[解码探针的测试](../vdecprobe/testing.md) 的验证记录）。这一项仍只在本驱动上判，因为期望按本驱动的场取样定义。
- `vproc_procamp` 的期望按本驱动的滤镜定义算（滤镜作用在 RGB 上，实际系数是级别 × 乘数），两块显卡的定义不同，这一项只在本驱动上判。
- 缩小一项与源、目标矩形两项的尺寸比解码探针的大（[design.md](design.md) 的设计选择第 14 条）：NVIDIA 报的 `OutputSizeRange` 下限是 64×64，建处理器时目标尺寸范围的下限取 32×32 会被拒（`CreateVideoProcessor` 回 `0x80070057`）；缩小一半时 8×8 块在输出里只长 4 像素，块中心离块边只有 2 个输出像素。
- Intel 在缩到 3/4 时超差：缩放滤波在块中心过冲与下冲，读数超出相邻块颜色的范围（红块 R 期望 191、读到 203；灰块 R 期望 128、读到 122），只记录，不作判据。

## `-vlut` 在电脑两块显卡上的读数

两块显卡上都停在第一项：系统的 `D3D12Core.dll`（`C:\WINDOWS\SYSTEM32\D3D12Core.dll`）是 26100 一代的运行时，`QueryInterface` 对 `ID3D12VideoDevice5` 与 `ID3D12VideoProcessCommandList5` 都回 `0x80004002`（`E_NOINTERFACE`）。因此四项的读数是：

| 项 | NVIDIA GeForce RTX 4070 SUPER | Intel UHD Graphics 770 |
|---|---|---|
| `vlut_runtime` | `SKIP reason=runtime_no_lut video_device5=0x80004002 process_list5=0x80004002 core=C:\WINDOWS\SYSTEM32\D3D12Core.dll sdk=none` | 同左 |
| `vlut_caps`、`vlut_rgb`、`vlut_yuv` | 不运行：`not run: vlut_runtime did not get ...`，`SKIP reason=runtime_no_lut` | 同左 |

- 四个硬件适配器（三个 NVIDIA 的 LUID 与 Intel）一次运行完，末行 `RESULT pass=0 fail=0 exit=0`。
- 这一结果是运行时的版本，不是显卡的取值：带查找表的一代运行时（Agility SDK 1.620.2 以上的 `D3D12Core.dll`）要在测试程序目录按应用本地加载，由 `d3d12probe-agility.exe` 做；开发板上按 [design.md](design.md) 的 `-vlut` 一节与下文"开发板上的用法"运行。
- 电脑上 `d3d12probe-agility.exe -vlut` 的产物目录里没有 `D3D12\D3D12Core.dll`：每个适配器建设备失败，`create device ... hr_11_0=0x887e0003`（`D3D12_ERROR_INVALID_REDIST`），四项 `SKIP reason=create_device hr=0x887e0003`（别家显卡），末行 `RESULT pass=0 fail=0 exit=0`。`d3d12.dll` 不退回系统运行时。
- 其余三项在电脑上无法执行，因此两种插值与 YUV 通道映射的读数只在开发板上取。

## `-vaux` 在电脑两块显卡上的读数

| 读数 | NVIDIA GeForce RTX 4070 SUPER | Intel UHD Graphics 770 |
|---|---|---|
| 时间戳频率：直接、解码、视频处理、编码队列 | 都是 1000000000 Hz | 都是 19200000 Hz |
| 三类队列的空列表、`Signal`、`Wait` CPU 信号的栅栏 | 都成功；CPU 信号之前完成值停在 1（`Wait` 之后的值是 2） | 同左 |
| `WriteBufferImmediateSupportFlags` | `0x7f`（含三类视频列表）；三类各三个双字读回相符 | `0xf`（不含视频列表），按"某一步被拒"打 `SKIP` |
| 一帧工作的两个时间戳之差 | 数十至数百 µs，逐次不同 | 数十至数百 µs，解码偶有约 1 ms，逐次不同 |
| 时间戳换到 CPU 时间轴后与直接队列两次校准的窗 | 都在窗内（未放宽 10 毫秒也在窗内） | 同左 |
| 解码统计：H.264 `main` 三个好帧 | `Status` 0，宏块数、帧率、码率都是 0 | 同左 |
| 解码统计：改坏的第 0 帧（第一片 298 字节，第 141～156 字节取反） | `Status` 2（`CONTINUE_SKIP_DISPLAY`），`NumMacroblocksAffected` 248 | `Status` 0，宏块数 0；坏帧的 `Status` 是本驱动的取值，`vaux_decode_stats` 打 `INFO driver_specific_value` 与 `SKIP reason=driver_specific_value generic=pass` |
| 再解析到偏移 8 与 72 | 时间戳与解码统计都与偏移 0 处逐字节相同 | 同左 |
| 谓词：值 0 | 三类都跳过，输出全是 `0xA5` | 同左 |
| 谓词：值 1 | 解码 CRC `0x6ED24332` 与向量相同；处理 64 个块中心都相符；编码的码流缓冲有 563 字节不再是 `0xA5`，开头 `00 00 00 01 65` | 解码与编码正常执行（编码开头 `00 00 01 25`）；视频处理仍被跳过，输出全是 `0xA5` |

- 时间戳频率在 D3D12 里按队列各自查询；两块显卡上三类视频队列与直接队列的频率都相同。本驱动的各队列频率在开发板上由 `vaux_queue` 的明细行记下。
- 再解析放在同一张列表里：NVIDIA 上另录一张只有 `ResolveQueryData` 的编码列表时，`ResolveQueryData` 调用本身让进程访问冲突退出（解码与视频处理列表上不会），因此探针在最后一张有工作的列表里再解析。
- Intel 的谓词：视频处理列表上谓词值为 1（`EQUAL_ZERO` 不成立）时 `ProcessFrames1` 仍没有执行，解码与编码列表正常执行，只记录，不作判据。

## `-via d3d12` 在电脑两块显卡上的读数

命令、名单与逐段读数写在[一致性码流测试的测试](../conformance/testing.md)的「电脑端到端（D3D12 后端）」。要点：

- 两块显卡的子段 `INFO` 都是 `flags=0x0 tier=2`；不带 `-Luid` 时电脑上没有本驱动的适配器，这一段记 `error`，原因列出枚举到的五个适配器（NVIDIA 的三个 LUID、Intel、Basic Render），退出码 1。
- 与 D3D11 后端同一份清单逐段比 `result`、`frames`、`md5`：不同的只有两段护栏与 NVIDIA 上 D3D11 一侧崩溃的 `av1-1-b8-02-allintra`。
- 改动前后 `-vdec -Luid <NVIDIA>` 的逐行 `TEST` 相同（`RESULT pass=5 fail=0 exit=0 skip=3`），`-vpure` 原有十九项逐行相同。

## 各组的期望来源

| 组 | 通用项的期望来源 | 本驱动的取值 |
|---|---|---|
| `-vcaps` | D3D12 接口规则：查询返回 `S_OK`；报出的 profile 至少一个格式；报出的格式在 1920×1080 上 `SUPPORTED` 且 `DecodeTier` 不为 0；NV12 → B8G8R8A8 的视频处理 `SUPPORTED`；最大输入路数不小于 1；不支持的能力给出回答。编码：编码查询序列里每次查询 `S_OK`（序列末尾另查的几项也收表示"不支持"的错误码）；`OUTPUT_RESOLUTION` 支持且最大分辨率不小于 1920×1080；`ENCODER_SUPPORT1` 给 `GENERAL_SUPPORT_OK` 且 `ValidationFlags` 为 0；图像控制支持且 `MaxDPBCapacity`、`MaxL0ReferencesForP` 不小于 1（mesa 与上游 MFT 缺这些就不报编码）；有一组编码配置支持；NV12 输入与资源要求支持；35 次连查回答逐字节相同 | 本驱动的能力回答（D3D12 视频的设计；编码各项见上文"本驱动的编码能力"）与解码计划（[D3D11 视频能力](../../d3d11-video/caps/reference.md) 第 1 节） |
| `-vdec` | 解码探针的四个向量头：H.264、HEVC、VP9 每帧对裁剪后的 Y 与 UV 平面依次算的 CRC32，AV1 每个显示帧按 Y、U、V 可见区算的 MD5（libaom 的 `.md5`）；向量头的文件头写明口径。这些期望已由解码探针在电脑两块显卡的 D3D11 解码与开发板上核过 | profile 报没报按 `-expect-*`；每段的尺寸都受支持 |
| `-vdeclegacy` | 解码探针的同一批向量：MPEG-1/2 与 MPEG-4 每帧对参照解码器的块样本和（块内逐样本容差 2，CRC32 相同另记逐位相同）；VP8 每个显示帧按 libvpx 的 `.md5`。期望已由解码探针的 `-mpeg2`、`-mpeg1`、`-mpeg4`、`-vp8` 与 `-d3d11legacy` 核过 | profile 报没报按节点元数据（`VDPU121`）；`LegDone` 的增量不少于提交的作业数、`LegFail` 与 `LegTimeout` 不变 |
| `-vdecjpeg` | WIC 的平面 YCbCr 参照：亮度与色度的 PSNR 都不低于 40 dB（`VPJ_PSNR_MIN`，与解码探针 `-jpeg` 同一口径），单分量的图另核色度全为 `0x80` | profile 报没报按节点元数据（`RKJPEGD`）；`JpgDone` 的增量等于图数 |
| `-vproc` | CPU 参照：块色按输入格式的矩阵往返（`vdecprobe_vp.h` 纯逻辑段的颜色矩阵），坐标按目标矩形、缩放比例与方向的逆变换取，逐通道误差不超过 2；与解码探针 `-d3d11vp`、`-d3d11e2e` 的期望同一组函数 | `vproc_bob` 的场取样与 `vproc_procamp` 的滤镜定义（[视频处理器参考](../../d3d11-video/video-processor/reference.md) 的"四项滤镜进颜色矩阵"） |
| `-vhist` | D3D12 接口规则：类 18 的分箱数不小于 64 且是 2 的幂、计数位深不超过 32、偏移按 256 对齐；类 3 的 `SupportFlags`、`OutputSizeRange` 与 `Flags`；`DecodeFrame1` 各步 `S_OK`；CPU 在同一份读回上按同一个范围算的直方图与 2×2 平均 | 256 个分箱、分箱的范围与右移（直方图的口径），转换的 2×2 平均与三个容差 |
| `-vaux` | D3D12 接口规则：各步 `S_OK`；`Wait` 之后的 `Signal` 在 CPU 信号之前不完成；`WriteBufferImmediate` 写入的值；同一队列的后一个时间戳不小于前一个；正常码流的解码统计 `Status` 为 `OK`；同一组查询解析到不同偏移结果相同；谓词值为 0 时 `EQUAL_ZERO` 跳过其后的工作、为 1 时正常执行（正常执行时的输出取 `-vdec` 的向量 CRC 与 `-vproc` 的 CPU 参照） | 时间戳与直接队列校准的 10 毫秒窗；改坏的帧 `Status` 不为 0 |
| `-vlut` | D3D12 接口规则：两个查找表接口的 `QueryInterface`、建队列、建表资源与纹理、建处理器、`ProcessFrames2`、读回各步 `S_OK` | 类 53 的 0x7/1024/0x3/0xF；两种插值与通道映射的 CPU 参照（0x7 与 0x3 的位、1024 项、17³、每通道 2 与 1） |
| `-vres` | D3D12 接口规则：平面格式的一层两个平面与子资源号（SDK 的子资源一页）；`GetCopyableFootprints` 给出的行距与行数是这一层平面的布局，色度平面是亮度的一半宽高；上传、拷进纹理、拷回三段的路由与显式的状态转换；`WriteToSubresource` 与 `ReadFromSubresource` 的往返；UNORM 的读数乘回最大值即纹理里存的整数 | 无（五项都是通用项；自定义堆与参考专用的资源打 `SKIP`，不取本驱动的取值） |
| `-vpure` | 固定输入与手写的期望表（[reference.md](reference.md) 第 4 节）；CRC32 的期望由 Python `zlib.crc32` 计算 | — |

## 开发板上的用法

本程序自身不上板。D3D12 视频的各部分交回、生成驱动包上板时，按下表在开发板上运行：以管理员运行，`$env:RK_D3D12_LEVEL='11_0'`；全部离屏，无可见画面；`-expect-*` 照当时注册表里的视频开关给出。

| 被测部分 | 命令 | 判据 |
|---|---|---|
| 视频能力的回答 | `d3d12probe-arm64.exe -vcaps -expect-h264 <on/off> -expect-hevc <on/off> -expect-av1 <on/off> -expect-h264e <on/off> -expect-hevce <on/off>` | 八项全 `PASS`（本驱动的取值逐项与 [design.md](design.md) 的 `-vcaps` 一节及上文"本驱动的编码能力"一致；两个编码开关都为 `off` 时编码区域为假，编码三项判 `PASS`）；`vcaps_repeat` 三条序列 `identical=35`；`vcaps_device` 的明细行记下 `ID3D12VideoDevice4` 与 `ID3D12VideoEncodeCommandList4` 的 QI 结果 |
| 视频队列 | `d3d12probe-arm64.exe -vaux`，只看 `vaux_queue` | 三类队列建出、空列表执行、`Signal`、`Wait` 与 CPU 等待都过；明细行记下各队列的时间戳频率 |
| 平面格式的资源 | `d3d12probe-arm64.exe -vres` | 五项全 `PASS`：三种尺寸的足迹都符（`vres_create` 的明细行可供与驱动日志对照）、六种配置的往返逐字节相同、平面视图的 24 个读数相符；自定义堆与参考专用的资源在本驱动上不支持时打 `SKIP reason=custom_heap`、`SKIP reason=driver_specific_value`，不算失败；视频开关关、运行时交不出视频设备时五项都记 `SKIP reason=no_video_device`，不算失败 |
| 视频解码 | `d3d12probe-arm64.exe -vdec -expect-h264 <on/off> -expect-hevc <on/off> -expect-av1 <on/off>` | 八项全 `PASS`（每段每帧的 CRC32、MD5 与向量相同，与 `vdecprobe -d3d11dec` 同码流的结果相同） |
| 解码直方图与解码时转换 | `d3d12probe-arm64.exe -vhist -expect-h264 <on/off> -expect-hevc <on/off>` | 四项全 `PASS`：类 18 为 `0x7/256/32`、类 3 置 `SUPPORTED` 且范围 2×2～解码尺寸、`Flags` 0x2、`ConfigurationFlags` 含 0x2；两段每帧的 Y、U、V 直方图与 CPU 逐箱相等；转换输出的亮度最大差不超过 2、平均差不超过 0.5，色度平均差不超过 2。`-expect-h264 off` 时 `vhist_h264` 与 `vhist_conv` 打 `SKIP reason=profile_not_reported`，`-expect-hevc off` 时 `vhist_hevc10` 打同一原因 |
| 旧格式解码 | `d3d12probe-arm64.exe -vdeclegacy` | `vleg_mpeg1-zelda` 为 `SKIP reason=profile_not_reported`（本驱动在 D3D12 一侧不报告 MPEG-1），其余二十八项全 `PASS`：MPEG 各帧的 `crc` 等于行内的 `expected`，VP8 各显示帧的 MD5 与 libvpx 相同，`vleg_counters` 的 `LegDone` 增量不少于提交的作业数、`LegFail` 与 `LegTimeout` 不变。节点不在时各项 `SKIP reason=no_vdpu121_node`，不算失败 |
| JPEG 解码 | `d3d12probe-arm64.exe -vdecjpeg` | 十四项全 `PASS`：各图对 WIC 的亮度与色度 PSNR 不低于 40 dB，灰度图色度全为 `0x80`，YUY2 一项通过，`vjpg_counters` 的 `JpgDone` 增量等于图数。节点不在时各项 `SKIP reason=no_rkjpegd_node`，不算失败 |
| 视频处理 | `d3d12probe-arm64.exe -vproc` | 十六项全 `PASS`（容差同 `vdecprobe -d3d11vp`；与 `-d3d11vp`、`-d3d11e2e` 对应各项的结果相同；后两项 `vproc_deint_custom` 与 `vproc_deint_custom_order` 只在离屏核对 CUSTOM 去隔行与参考帧） |
| 视频处理的一维、三维查找表 | 测试程序目录里的 `d3d12probe-agility.exe -vlut`（ARM64，按应用本地装载同目录 `D3D12\D3D12Core.dll`，Agility SDK 1.620.2） | `D12P loader` 一行与 `vlut_runtime` 行末都是 `D3D12\D3D12Core.dll`、`sdk=620`；四项全 `PASS`：类 53 的两组 CUSTOM 输入回答 0x7/1024/0x3/0xF；三线性与四面体的每通道差不超过 2；NV12 常值经单位映射输出 (192, 64, 128)，每通道差不超过 1。装载的是系统运行时时本驱动上 `vlut_runtime FAIL reason=agility_core_not_loaded`。`d3d12probe-arm64.exe -vlut` 用系统运行时，第一项 `SKIP reason=runtime_no_lut`、其余三项不运行，不算失败 |
| 视频编码 | `d3d12probe-arm64.exe -venc -expect-h264e on -expect-hevce on`（两个编码开关打开） | 十项全 `PASS`。前五项的 PSNR 不低于各段源图样对应的下限（图样 A 按 QP 三档、图样 B 按量化噪声算，取法与 `vencprobe` 相同），CBR 的码率误差在 ±10% 以内。后五项：两张相对图与绝对图的每帧 `AverageQP` 分别为 35 与 34，相对图第一帧的字节数小于不带图的对照帧，`venc_stats_h264` 的 IDR 帧帧内块数 8160、帧间块数 0、P 帧两项之和 8160，`venc_stats_hevc` 的 IDR 帧帧间块数 0 且帧内块数大于 0。本驱动的 `CODEC_CONFIGURATION_SUPPORT` 只收深度 0/0 的一组时，HEVC 两项协商出探针的第 0 组（CU 8～64、TU 4～32、深度 0/0） |
| 一致性码流经 D3D12 解码 | 切片 `VID-TEST-CONF:d3d12-smoke`（[一致性码流测试的测试](../conformance/testing.md)的「开发板短判据（D3D12 后端）」）：二十段以 `decode` 与 `d3d12` 各运行一遍 | 两种方式逐段结论相同（`PAIR DONE same=20 diff=0`），二十段都取本驱动的适配器（`ADAPTER DONE own=20 other=0`），`-vpure` 二十二项全 `PASS` |
| 辅助命令（立即写入、查询、谓词） | `d3d12probe-arm64.exe -vaux -expect-h264 <on/off>` | 六项全 `PASS`；H.264 解码开关为 `off` 时，`vaux_decode_stats` 与 `vaux_resolve` 的解码统计部分不做，两项打 `SKIP reason=profile_not_reported profile=H264`（`vaux_resolve` 的时间戳部分仍然判）。不给 `-expect-h264` 时 GPU 的适配器同样打这一条，明细行 `profile=H264 reported=0 expect=none judge=skip`；虚拟显示器的适配器按别家显卡判，同样打 `SKIP` |
| 纯逻辑 | `d3d12probe-arm64.exe -vpure` | 末行 `fail=0` |

本驱动缺某项功能时各项打的结果：

| 项 | 本驱动缺的功能 | 结果 |
|---|---|---|
| 全部 | 设备建不成 | `FAIL a<n> step=create_device hr=0x...` |
| 全部（除 `-vres`） | 取不到 `ID3D12VideoDevice`（没有报视频扩展） | `FAIL a<n> step=no_video_device hr=0x...` |
| `-vres` | 取不到 `ID3D12VideoDevice`（没有报视频扩展） | 该适配器的五项各一行 `SKIP a<n> reason=no_video_device hr=0x...`，不算失败 |
| 全部 | 一次执行的栅栏等待超过 5 秒 | `FAIL a<n> step=<哪一步> hr=0x80070102 fence wait timed out after 5000 ms`；下一项开始前换设备，明细行 `D12P-DEV a<n> device recreated after <项名>: fence wait timed out at step=<一步>` |
| `vcaps_device` | 取不到 `ID3D12VideoDevice1`～`3` | `FAIL a<n> driver_value qi_video_device<n>=0x...` |
| `vcaps_device` | 编码列表建不成 | `FAIL a<n> step=<哪一步> hr=0x...` |
| `vcaps_area` | 解码区域不报 | `FAIL a<n> driver_value decode=0 want=1` |
| `vcaps_decode` | 解码区域不报 | `FAIL a<n> step=decode_area hr=0x...`（`hr` 是区域查询的返回值） |
| `vcaps_decode` | 开关为 `on` 的格式没报出 | `FAIL a<n> driver_value plan=<profile>/<格式> reported=0 expect=on` |
| `vcaps_decode` | 报出计划外的 profile/格式对 | `FAIL a<n> driver_value unplanned=<n> want=0`；明细行 `unplanned count=<n> pairs=<名单>` 的个数等于其前 `unplanned profile=<名字或 GUID> format=<格式号>` 的行数，逐行读出是哪一对（名单装不下时截断，逐对的行不截断）。两者不等时是探针的记数出错，不是驱动的回答，见 [troubleshooting.md](troubleshooting.md) |
| `vcaps_process` | 视频处理区域不报 | `FAIL a<n> step=process_area hr=0x...`（`hr` 是区域查询的返回值） |
| 编码三项 | 编码区域不报，编码开关有一个给了 `on` | `vcaps_encode_*`：`FAIL a<n> driver_value area encode=0 want=1 (-expect-h264e on)`；`vcaps_repeat`：`SKIP a<n> reason=encode_area area_hr=0x...` |
| 编码三项 | 编码区域不报，编码开关没给 | `SKIP a<n> reason=encode_area area_hr=0x...` |
| 编码三项 | 编码区域不报，编码开关给了 `off` | `vcaps_encode_*`：这一项的开关为 `off` 时 `PASS`；`vcaps_repeat`：两个开关都为 `off` 时 `PASS`，否则 `SKIP a<n> reason=encode_area area_hr=0x...` |
| `vcaps_encode_*` | `ENCODER_CODEC` 与开关不符 | `FAIL a<n> driver_value codec=<H264/HEVC> reported=<0/1> expect=<on/off>` |
| `vcaps_encode_*` | `ENCODER_CODEC` 不报且开关没给 | `SKIP a<n> reason=codec_unsupported codec=<H264/HEVC>` |
| `vcaps_encode_*` | 某次查询返回失败（不是表示"不支持"的码） | `FAIL a<n> <能力名> <codec>/<profile> hr=0x...` |
| `vcaps_encode_*` | profile 不支持 | `FAIL a<n> driver_value ENCODER_PROFILE_LEVEL <codec>/<profile> supported=0 want=1` |
| `vcaps_encode_hevc` | 七组配置都不收 | `FAIL a<n> step=ENCODER_CODEC_CONFIGURATION_SUPPORT HEVC/MAIN no set of 7 supported hr=0x...`（别家显卡上 `SKIP a<n> reason=ENCODER_CODEC_CONFIGURATION_SUPPORT ...`） |
| `vcaps_encode_h264` | 编码配置不收 | `FAIL a<n> step=ENCODER_CODEC_CONFIGURATION_SUPPORT H264/<profile> supported=0 hr=0x...` |
| `vcaps_encode_*` | `OUTPUT_RESOLUTION` 不支持 | `FAIL a<n> step=ENCODER_OUTPUT_RESOLUTION <codec> supported=0 hr=0x...` |
| `vcaps_encode_*` | NV12 输入不支持 | `FAIL a<n> step=ENCODER_INPUT_FORMAT <codec>/<profile> NV12 supported=0 hr=0x...` |
| `vcaps_encode_*` | `RESOURCE_REQUIREMENTS` 不支持 | `FAIL a<n> step=ENCODER_RESOURCE_REQUIREMENTS <codec>/<profile> supported=0 hr=0x...` |
| `vcaps_encode_hevc` | 不收本驱动的一组（深度 0/0） | `FAIL a<n> driver_value HEVC/MAIN negotiated_set=<n> want=0 (driver set)` |
| `vcaps_encode_*` | `ENCODER_SUPPORT1` 拒绝 CBR 首帧（不给 `GENERAL_SUPPORT_OK`） | `FAIL a<n> step=ENCODER_SUPPORT1 <codec>/<profile> support=0x... validation=0x... hr=0x...`（别家显卡上 `SKIP a<n> reason=ENCODER_SUPPORT1 ...`） |
| `vcaps_encode_*` | `ENCODER_SUPPORT1` 给 `GENERAL_SUPPORT_OK` 而 `ValidationFlags` 不为 0 | `FAIL a<n> ENCODER_SUPPORT1 <codec>/<profile> support=0x... validation=0x... want GENERAL_SUPPORT_OK and 0` |
| `vcaps_encode_hevc` | `SubregionBlockPixelsSize` 不是 8 | `FAIL a<n> driver_value HEVC/MAIN max_subregions=<n> subregion_block=<n> qpmap_block=<n> want=1/8/16` |
| `vdec_*` | 解码区域不报 | `FAIL a<n> step=decode_area hr=0x...` |
| `vdec_*` | 开关为 `on` 的格式没报出；VP9 两项在 `VDPU381` 有节点且 `VideoEnable`、`Running` 为 1 时没报出（或不满足时报出） | `FAIL a<n> profile=<名> reported=<0/1> expect=<on/off/VDPU381:on/VDPU381:off>` |
| `vdec_*` | 开关没给的格式没报出 | `SKIP a<n> reason=profile_not_reported profile=<名>` |
| `vdec_*` | `DECODE_PROFILE_COUNT` 或 `DECODE_PROFILES` 查询失败 | `FAIL a<n> step=decode_profiles hr=0x...` |
| `vdec_*` | 某段的尺寸在 `DECODE_SUPPORT` 里不支持，或要求参考专用的分配 | `FAIL a<n> step=<decode_support/reference_only_required> segment=<段名> size=<宽>x<高> support=0x... config=0x...` |
| `vdec_*` | 建解码器、解码器堆或纹理被拒，录制或执行失败 | `FAIL a<n> step=<create_decoder/create_decoder_heap/create_texture/close_list/...> hr=0x...` |
| `vdec_*` | 解出的帧与向量不同 | `FAIL a<n> segment=<段名> frame=<n> layer=<n> crc=0x... want=0x...`（AV1 为 `md5= want=`） |
| `vdec_av1`、`vdec_av1_10bit` | 胶片颗粒段的输出没有加颗粒 | `FAIL a<n> driver_value segment=<段名> pass=<n>/<n> first frame=... md5=... want=...` |
| `vdec_offset` | 非零的 `CompressedBitstream.Offset` 未加到码流起点 | `FAIL a<n> segment=main frame=<n> layer=<n> crc=0x... want=0x...`，或 `FAIL a<n> step=<哪一步> hr=0x...` |
| `vhist_caps` | 能力读数与本驱动的回答不符 | `FAIL a<n> driver_value DECODE_HISTOGRAM ... components=0x.../.../... want=0x7/256/32`、`DECODE_CONVERSION_SUPPORT support=... range=... flags=... want=0x1 2x2..1920x1080 0x2` 或 `DECODE_SUPPORT config=0x... want bit 0x2` |
| `vhist_h264`、`vhist_hevc10` | 本驱动不报直方图 | `FAIL a<n> DECODE_HISTOGRAM profile=<H264/HEVC10> components=0x0 want bit 0x7` |
| `vhist_h264`、`vhist_hevc10` | 有分箱与 CPU 不同 | `FAIL a<n> driver_value segment=<段名> pass=<n>/<n> first frame=<n> layer=<n> component=<y/u/v> bin=<n> got=<n> want=<n>` |
| `vhist_conv` | 本驱动不报转换或不置 `SUPPORTED` | `FAIL a<n> DECODE_CONVERSION_SUPPORT profile=H264 support=0x... want bit 0x1` |
| `vhist_conv` | 转换输出超差 | `FAIL a<n> driver_value segment=baseline pass=<n>/<n> first frame=<n> y_max=<n> y_mean=<n.nn> u_mean=<n.nn> v_mean=<n.nn>` |
| `vhist_*` | 建解码器、直方图缓冲、输出纹理被拒，录制、执行或读回被拒 | `FAIL a<n> step=<create_decoder/hist_buffer/create_output_texture/decode_list1/close_list/...> hr=0x...` |
| `vleg_*` | 节点元数据里没有 `VDPU121`（`VideoLegacy` 关着或单元没有起来） | 各项 `SKIP a<n> reason=no_vdpu121_node` |
| `vleg_*` | 有节点而六行旧格式 profile 没有都报出（或没有节点而报出） | `vleg_profiles`：`FAIL a<n> driver_value legacy_profiles reported=<n> want=<6/0> (VIDEO_STATE names VDPU121 node <n>)`；各运行：`FAIL a<n> driver_value profile=<名> reported=<0/1> want=<0/1> (the VDPU121 node is <n>)` |
| `vleg_*` | Escape 0xE08 读不到 | `vleg_counters`：`SKIP a<n> reason=video_state_unreadable`，明细行写 NTSTATUS、信封状态与写回的字节数 |
| `vleg_*` | 解出的帧与参照不同 | `FAIL a<n> segment=<段名> picture=/vop=/frame= ...`（块样本和超出容差或 MD5 不同） |
| `vjpg_*` | 节点元数据里没有 `RKJPEGD`（`VideoJpeg` 关着或单元没有起来） | 各项 `SKIP a<n> reason=no_rkjpegd_node` |
| `vjpg_*` | 有节点而六行 JPEG profile 没有都报出 | `vjpg_profiles`：`FAIL a<n> driver_value jpeg_profiles reported=<n> want=<6/0> (VIDEO_STATE names RKJPEGD node <n>)` |
| `vjpg_*` | 亮度或色度的 PSNR 低于 40 dB，或单分量图的色度不是 `0x80` | `FAIL a<n> segment=<图名> image=<图名> psnr y <dB> dB, chroma <dB> dB (want both >= 40)`（灰度图为 `luma psnr ... and <n> chroma byte(s) not 0x80`） |
| `vproc_*` | 视频处理区域不报 | `FAIL a<n> step=process_area hr=0x...` |
| `vproc_*` | `VIDEO_PROCESS_SUPPORT` 不置 `SUPPORTED`，或缺所需的能力位、滤镜位、bob | `FAIL a<n> step=<process_support/process_feature/process_filter/process_deinterlace> hr=0x00000000`，明细行写配置名与 `SupportFlags`、`FeatureSupport` 的读数 |
| `vproc_*` | 输出尺寸越出 `OutputSizeRange`，或要求过去帧、将来帧 | `FAIL a<n> step=<process_scale/reference_info> hr=0x...` |
| `vproc_*` | 建处理器、纹理被拒，录制或执行失败 | `FAIL a<n> step=<create_video_processor/create_input_texture/create_output_texture/close_list/...> hr=0x...` |
| 前十二项 | 输出与 CPU 参照超差 | `FAIL a<n> config=<名> step=compare beyond_tolerance=<n>/<n> tolerance=2 first px <x>,<y> want ... got ...` |
| `vproc_procamp` | 滤镜的范围不含级别 32 或 160 | `FAIL a<n> step=filter_range hr=0x00000000` |
| `vproc_procamp`、`vproc_bob` | 滤镜或取场与本驱动的定义不符 | `FAIL a<n> driver_value config=<名> beyond_tolerance=...` 或 `driver_value bob output_index 0 matches top field <n>/64, ...` |
| `vlut_runtime` | 程序要求应用本地的运行时，装载的却是系统目录的 `D3D12Core.dll` 或没有装载 | `FAIL a<n> reason=agility_core_not_loaded core=<全路径或 not-loaded> sdk=<值>`（别家显卡上 `SKIP`）；其余三项各一行 `SKIP a<n> reason=agility_core_not_loaded` |
| `vlut_runtime` | 运行时没有 `ID3D12VideoDevice5` 或 `ID3D12VideoProcessCommandList5` | `SKIP a<n> reason=runtime_no_lut video_device5=0x... process_list5=0x... core=<全路径> sdk=<值>`；其余三项各一行 `SKIP a<n> reason=runtime_no_lut` |
| `vlut_runtime` | 视频处理区域不报 | `FAIL a<n> step=process_area hr=0x...`（别家显卡上 `SKIP`） |
| `vlut_caps` | 本驱动不报查找表，或四个出参不是 0x7/1024/0x3/0xF | `FAIL a<n> PROCESS_SUPPORT1 <组> support=0x... lut=0x... want SUPPORTED and LUT bit 0x1` 或 `FAIL a<n> driver_value PROCESS_SUPPORT1 <组> lut=... want=0x7/1024/0x3/0xF`（别家显卡上不报时 `SKIP reason=lut_not_reported`，读数不同时 `SKIP reason=driver_specific_value generic=pass`） |
| `vlut_rgb`、`vlut_yuv` | 输出与 CPU 参照超差 | `FAIL a<n> driver_value interp=<trilinear/tetrahedral> pixels=<n> beyond=<n> max_diff=... tolerance=2 first=px=<x>,<y> got=...` 或 `FAIL a<n> driver_value input=NV12/128,64,192 pixels=<n> beyond=<n> max_diff=... tolerance=1 want=192,64,128 first=...` |
| `vlut_*` | 建队列、纹理、表资源被拒，建处理器、录制、执行或读回被拒 | `FAIL a<n> step=<create_lut_table/lut_table_layout/lut_upload_.../create_video_processor2/close_list/...> hr=0x...` |
| `venc_*` | 编码开关为 `on` 的 codec 或 profile 没报出 | `FAIL a<n> codec=<H264/HEVC> profile=<名> reported=0 expect=on` |
| `venc_*` | 协商不过（HEVC 七组都不收，或 `ENCODER_SUPPORT1` 不给 `GENERAL_SUPPORT_OK`） | `FAIL a<n> reason=<no_hevc_configuration/encoder_support> ...` |
| `venc_*` | 建对象、编码、解析元数据或解码回读被拒 | `FAIL a<n> step=<哪一步> hr=0x...` |
| `venc_*` | 元数据不符或解析没有写缓冲 | `FAIL a<n> encoder metadata differs in <n> frame(s), first frame=<n> ...` |
| `venc_*` | 解出的帧低于 PSNR 下限 | `FAIL a<n> driver_value psnr_below_floor frames=<n> first frame=<n> plane=<y/u/v> psnr=<dB> floor=<dB> ...` |
| `venc_h264_qpmap`、`venc_hevc_qpmap`、`venc_h264_absmap`、`venc_stats_h264`、`venc_stats_hevc` | `ENCODER_SUPPORT1` 不报 `RATE_CONTROL_DELTA_QP_AVAILABLE` | `SKIP a<n> reason=qpmap_not_reported support=0x... validation=0x... codec=<H264/HEVC>` |
| 同上五项 | 平均 QP、第一帧字节数或统计计数不是本驱动的取值 | `FAIL a<n> driver_value AverageQP differs in <n> frame(s) ...`、`driver_value frame=0 bytes=<n> is not below ...` 或 `driver_value coding unit counts differ in <n> frame(s) ...` |
| `venc_h264_cbr`、`venc_hevc_cbr` | 码率误差超出 ±10% | `FAIL a<n> bitrate <bit/s> differs from 4000000 by <±x.xx>% (window 10%)` |
| `vaux_*` | 三类视频区域都不报 | `FAIL a<n> step=video_area hr=0x...` |
| `vaux_queue` | 某类队列建不成、执行或等待失败 | `FAIL a<n> step=<create_queue/close_list/signal/wait/queue_wait/wait_after_cpu_signal/...> hr=0x...` |
| `vaux_queue` | `Wait` 没有挡住队列 | `FAIL a<n> type=<类> step=queue_wait the value after Wait completed before the CPU signal ...` |
| `vaux_wbi` | `WriteBufferImmediateSupportFlags` 不含某类视频列表 | `FAIL a<n> step=write_buffer_immediate_support hr=0x80004001` |
| `vaux_wbi` | 写入的值不符 | `FAIL a<n> type=<类> dword=<i> got=0x... want=0x...` |
| `vaux_timestamp` | 时间戳查询堆建不成、校准失败或列表被拒 | `FAIL a<n> step=<create_timestamp_heap/get_clock_calibration/close_list/...> hr=0x...` |
| `vaux_timestamp` | 后一个时间戳小于前一个 | `FAIL a<n> type=<类> step=timestamp_order ts=<t0>,<t1> freq=<Hz>` |
| `vaux_timestamp` | 时间戳与直接队列的校准对不上 | `FAIL a<n> driver_value type=<类> cpu_us=<µs>,<µs> outside <µs>..<µs> +-10000` |
| `vaux_decode_stats` | 解码统计查询堆建不成或解码被拒 | `FAIL a<n> step=<create_statistics_heap/close_list/...> hr=0x...` |
| `vaux_decode_stats` | 好帧的 `Status` 不为 0 | `FAIL a<n> query=<n> good frame Status=<n> ...` |
| `vaux_decode_stats` | 截断帧的 `Status` 为 0（没有报码流错误） | `FAIL a<n> driver_value query=4 truncated frame Status=0 NumMacroblocksAffected=<n> want Status!=0` |
| `vaux_decode_stats`、`vaux_resolve` | H.264 解码开关为 `off`（给了 `-expect-h264 off` 或没给 `-expect-h264`） | `SKIP a<n> reason=profile_not_reported profile=H264` |
| `vaux_decode_stats`、`vaux_resolve` | 给了 `-expect-h264 on`，H.264 却没有报出 | `FAIL a<n> profile=H264 reported=0 expect=on` |
| `vaux_resolve` | 解析到偏移 8 或 72 的结果与偏移 0 不同 | `FAIL a<n> <timestamp/decode_statistics> offset=<8/72> byte <i> ...` |
| `vaux_predication` | 谓词值 0 时工作没有跳过，或值 1 时没有正常执行 | `FAIL a<n> type=<类> predicate=0 work was not skipped ...` 或 `predicate=1 work did not run normally ...` |
| `vcaps_repeat` | 回答随调用次数变化 | `FAIL a<n> repeat <codec>/<profile> identical=<n> of 35 first_diff_round=<n> byte=<偏移>`（偏移是探针出参记录 `D12V_ENC_REC` 里的字节偏移） |
| `vres_create` | 子资源数不是层数 × 2，或色度平面的足迹不是亮度的一半宽高 | `FAIL a<n> config=<名> sub=<n> ...` 或 `FAIL a<n> config=<名> layer=<n> plane=1 rows=<n> want half of plane 0 rows=<n>` |
| `vres_copy` | 拷回纹理的字节与图样不同 | `FAIL a<n> config=<名> layer=<n> mismatch=<n> first_byte=<字节>` |
| `vres_cpu` | 自定义 `WRITE_BACK`、`L0` 堆建不成 | `SKIP a<n> reason=custom_heap heap_hr=0x...`（或 `create_hr`、`map_hr`） |
| `vres_views` | 平面视图的读数与图样不同 | `FAIL a<n> config=<名> step=compare mismatches=<n> first point=<x>,<y> component=<luma/cb/cr> got=<n> want=<n>` |
| `vres_refonly` | 参考专用的纹理建不成 | `SKIP a<n> reason=driver_specific_value hr=0x...`（另有一行 `INFO driver_specific_value`） |
| `-vres` 整组 | 取不到 `ID3D12VideoDevice`（视频开关关或适配器不报视频能力） | 五项各一行 `SKIP a<n> reason=no_video_device hr=0x...`，本驱动的适配器上也一样 |

## 验证记录

| 日期 | 驱动包 | 环境 | 结果 |
|---|---|---|---|
| 2026-11-17 | — | 电脑，NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 | `-vcaps` 五项时两块显卡末行 `RESULT pass=2 fail=0 exit=0`；`-vpure` 四项时 `RESULT pass=4 fail=0 exit=0` |
| 2026-11-17 | — | 电脑，同上 | `-vcaps` 八项：两块显卡末行 `RESULT pass=3 fail=0 exit=0`（编码两项 `SKIP reason=driver_specific_value generic=pass`，`vcaps_repeat` `PASS`）；`-vpure` 六项 `RESULT pass=6 fail=0 exit=0` |
| 2026-11-18 | — | 电脑，同上 | `-vdec` 八项：NVIDIA `RESULT pass=4 fail=0 exit=0`，Intel `RESULT pass=4 fail=2 exit=1`（逐段读数见"`-vdec` 在电脑两块显卡上的读数"）；`-vpure` 八项 `RESULT pass=8 fail=0 exit=0` |
| 2026-11-18 | — | 电脑，同上 | `-venc` 五项：NVIDIA `RESULT pass=3 fail=0 exit=0`（H.264 两项 `SKIP reason=driver_specific_value generic=pass`），Intel `RESULT pass=0 fail=4 exit=1`（读数见"`-venc` 在电脑两块显卡上的读数"）；`-vpure` 十三项 `RESULT pass=13 fail=0 exit=0` |
| 2026-11-18 | — | 电脑，同上 | `-vproc` 十四项：NVIDIA `RESULT pass=13 fail=0 exit=0`（`vproc_procamp` `SKIP reason=driver_specific_value generic=pass`），Intel `RESULT pass=11 fail=2 exit=1`（`vproc_scale`、`vproc_rect_bg` 缩到 3/4 时超差，读数见"`-vproc` 在电脑两块显卡上的读数"）；`-vpure` 十四项 `RESULT pass=14 fail=0 exit=0` |
| 2026-11-18 | — | 电脑，同上 | `-vaux` 六项：NVIDIA `RESULT pass=6 fail=0 exit=0`，Intel `RESULT pass=4 fail=1 exit=1`（读数见"`-vaux` 在电脑两块显卡上的读数"）；五个访问 GPU 的组一起在 NVIDIA 上 `RESULT pass=29 fail=0 exit=0`；`-vpure` 十六项 `RESULT pass=16 fail=0 exit=0` |
| 2026-11-18 | — | 电脑，同上 | 判定口径修订后：五个访问 GPU 的组一起运行，NVIDIA `RESULT pass=29 fail=0 exit=0`（各项与修订前相同），Intel `RESULT pass=21 fail=9 exit=1`（与各组单独运行的记录相比只有 `vaux_decode_stats` 由 `PASS` 变为 `SKIP reason=driver_specific_value generic=pass`）；`-vpure` 十六项 `RESULT pass=16 fail=0 exit=0` |
| 2026-11-19 | — | 电脑，同上（四个硬件适配器：NVIDIA 的三个 LUID 与 Intel） | `-vres` 五项：每个适配器都 `RESULT pass=5 fail=0 exit=0`，不给 `-Luid` 时四个适配器一次运行完，末行 `RESULT pass=20 fail=0 exit=0`（读数见"`-vres` 在电脑上的读数"）；`-vcaps -vres -Luid <NVIDIA>` 按 `-vcaps`、`-vres` 的次序运行，末行 `RESULT pass=8 fail=0 exit=0`；`-vres -core` 按参数错误退出，退出码 2 |
| 2026-11-19 | — | 电脑，同上 | 本组取不到视频设备改记 `SKIP`：`-vres` 末行仍 `RESULT pass=20 fail=0 exit=0`，`-vcaps` 末行 `RESULT pass=12 fail=0 exit=0`（两组的运行函数共用一份次序，`-vcaps` 的结论不变）；四个适配器都有视频设备，`SKIP reason=no_video_device` 这一支在电脑上无法触发，开发板上按缺省开关复核（见 [视频资源](../../d3d12-video/resources/testing.md) 的"开发板步骤"第 4 步） |
| 2026-11-27 | — | 电脑，NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 | `-vlut` 四项：四个硬件适配器一次运行完，末行 `RESULT pass=0 fail=0 exit=0`（系统的 `D3D12Core.dll` 是 26100 一代，`vlut_runtime` 的两个 `QueryInterface` 都回 `0x80004002`，四项都打 `SKIP reason=runtime_no_lut`，读数见"`-vlut` 在电脑两块显卡上的读数"）；x64 与 arm64 两份探针 `BUILD-TESTS PASS ... warnings=0`；`-vhist`、`-vdec`、`-vproc` 的结论不变（末行依次 `RESULT pass=6 fail=0 exit=0`、`RESULT pass=20 fail=2 exit=1`、`RESULT pass=50 fail=2 exit=1`） |
| 2026-11-27 | — | 电脑，NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 | `-vhist` 四项：四个硬件适配器一次运行完，末行 `RESULT pass=6 fail=0 exit=0`（三个 NVIDIA 的 LUID 各 `vhist_h264`、`vhist_hevc10` 两项 `PASS`，`vhist_caps` 与 `vhist_conv` 打 `SKIP reason=driver_specific_value generic=pass`；Intel 四项都 `SKIP reason=driver_specific_value generic=pass`，读数见"`-vhist` 在电脑两块显卡上的读数"）；单独给 `-Luid <NVIDIA>` 末行 `RESULT pass=2 fail=0 exit=0`，给 `-Luid <Intel>` 末行 `RESULT pass=0 fail=0 exit=0`；`-vdec` 与 `-vproc` 的结论不变（`-vdec` 末行 `RESULT pass=20 fail=2 exit=1`，两处 `FAIL` 是 Intel 的 AV1 非颗粒段；`-vproc` 末行 `RESULT pass=50 fail=2 exit=1`，两处 `FAIL` 是 Intel 的 `vproc_scale` 与 `vproc_rect_bg`） |
| 2026-11-27 | — | 电脑，NVIDIA GeForce RTX 4070 SUPER 的三个 LUID 与 Intel UHD Graphics 770 | `-venc` 十项：新增的 QP 图与统计五项在四个适配器上都 `SKIP reason=driver_specific_value`（平均 QP、字节数与统计计数是本驱动的取值），现有五项的结论与上文相同，末行 `RESULT pass=12 fail=4 exit=1`（NVIDIA 三个 LUID 各四项 `PASS`，Intel 的四项现有项 `FAIL`，只记录）；x64 与 ARM64 的构建末行 `BUILD-TESTS PASS ... warnings=0` |
| 2026-11-27 | — | 电脑，NVIDIA GeForce RTX 4070 SUPER（a1、a3、a4）与 Intel UHD Graphics 770 | `-vdeclegacy -vdecjpeg`：末行 `RESULT pass=4 fail=0 exit=0`；`vleg_profiles` 四个适配器都 `PASS`，其余 168 项 `SKIP`（读数见"`-vdeclegacy`、`-vdecjpeg` 在电脑上的读数"）；开发板上的判据见"开发板上的用法" |
| 2026-11-28 | — | 电脑，NVIDIA GeForce RTX 4070 SUPER 的三个 LUID 与 Intel UHD Graphics 770 | `vcaps_decode` 的记号数组改按计划行数、计划外的每一对另打一行：`-vcaps` 末行 `RESULT pass=12 fail=0 exit=0`（与改前相同），四个适配器的 `unplanned count=` 依次为 24、12、24、24，各等于 `unplanned profile=` 的行数；`-vpure` 十九项 `RESULT pass=19 fail=0 exit=0`，`vpure_vcaps_seen` 在记号数组仍为 16 个元素时 `FAIL`（`unplanned=1 list_len=1`，与开发板的 `unplanned count=1 pairs=` 相同） |
| 2026-12-03 | — | 电脑，NVIDIA GeForce RTX 4070 SUPER（a1）与 Intel UHD Graphics 770（a2） | `-vaux` 的解码统计改为先查 H.264 报没报：NVIDIA 末行 `RESULT pass=6 fail=0 exit=0`，Intel `RESULT pass=3 fail=1 exit=1`，各项结论与上文相同，`vaux_decode_stats`、`vaux_resolve` 各多一行 `profile=H264 reported=1`；`-vpure` 十九项 `RESULT pass=19 fail=0 exit=0`，其中 `vpure_expect` 的 `0/none=skip` 即开发板上 H.264 开关关闭、不给 `-expect-h264` 时 GPU 适配器的判法。没有报出 H.264 的一支在电脑上触发不了，在开发板上核对 |
| 2026-12-08 | — | 电脑，NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 | `-vpure` 二十二项 `RESULT pass=22 fail=0 exit=0 skip=0`；`-via d3d12` 经运行脚本跑十五段电脑名单：NVIDIA `pass=12 fail=1 unsupported=2`（`RAP_B_Bossen_2` 与经 D3D11 同一个错摘要），Intel `pass=13 fail=0 unsupported=2`（两段是别家显卡的小尺寸护栏）；`-vdec -Luid <NVIDIA>` 与改动前逐行相同 |
| 2026-12-08 | 30.0.1208.532 | 开发板 | `-via d3d12`：切片 `VID-TEST-CONF:d3d12-smoke` 通过，二十段以直通方式与 `d3d12` 各运行一遍逐段相同（`PAIR DONE same=20 diff=0`），二十段都取本驱动的适配器（`ADAPTER DONE own=20 other=0`）；同片 `-vcaps` `RESULT pass=16 fail=0 exit=0`、`-vdec` `RESULT pass=15 fail=0 exit=0 skip=1`、`-vpure` `RESULT pass=22 fail=0 exit=0` |
