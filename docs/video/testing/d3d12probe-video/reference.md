# D3D12 视频探针的输出格式

本文件写视频组的开关、输出各行的格式、`TEST` 行名、API 与 DDI 的能力号对照、依赖的纯逻辑头与公共解码路径的函数。做法与判据见 [design.md](design.md)。

## 1. 开关

| 开关 | 取值 | 说明 |
|---|---|---|
| `-vcaps` | — | 能力组，八项 |
| `-vres` | — | 平面格式资源组，五项（第 12 节）；不用 `-expect-*` |
| `-vdec` | — | 解码组，八项（第 7 节） |
| `-vhist` | — | 解码直方图与解码时转换组，四项（第 13 节） |
| `-vdeclegacy` | — | 旧格式组，二十九项（第 14 节）；不用 `-expect-*`（profile 报没报按节点元数据判） |
| `-vdecjpeg` | — | JPEG 组，十四项（第 15 节）；不用 `-expect-*` |
| `-venc` | — | 编码组，十一项（第 9 节，含 `venc_h264_ltr`）；可单独与 `-only <子测试名>` 同用以只运行一项（其余项打 `SKIP reason=not_selected`） |
| `-vproc` | — | 视频处理组，十六项（第 10 节）；不用 `-expect-*` |
| `-vaux` | — | 队列与辅助命令组，六项（第 11 节）；`-expect-*` 只用 `-expect-h264`（解码统计判 H.264 报没报） |
| `-vpure` | — | 纯逻辑核对，不建设备，二十二项（第 4 节） |
| `-vlut` | — | 视频处理的一维、三维查找表组，四项 |
| `-via` | `d3d12` | 一段一致性码流经 D3D12 解码，写一行 `CONF`（第 16 节）；要 `-file` 与恰好一个格式组 |
| `-file` | 码流路径 | 只与 `-via d3d12` 同用 |
| `-h264`、`-hevc`、`-vp9`、`-av1` | — | 格式组，只与 `-via d3d12` 同用，恰好一个 |
| `-md5`、`-md5all`、`-save` | 逐帧清单、整段摘要、存错帧的目录 | 只与 `-via d3d12` 同用，含义与解码探针的 `-file` 相同 |
| `-obu` | `annexb`、`section5` | 只与 `-via d3d12 -av1` 同用；文件是 IVF 或 Matroska 时为参数错误 |
| `-Luid` | `<高>:<低>`，两段十六进制，可带 `0x` | 只测这个适配器；缺冒号、有一段为空、含非十六进制字符或一段超过 32 位时按参数错误退出 |
| `-expect-h264`、`-expect-hevc`、`-expect-av1`、`-expect-h264e`、`-expect-hevce` | `on`、`off` | 本驱动视频开关应有的状态；缺取值或取值不是 `on`、`off` 时按参数错误退出 |

参数错误（退出码 2）的情形：视频组与其它组开关、`-warp`、`-core` 同给；`-via d3d12` 的各条（第 16 节）；`-Luid` 或 `-expect-*` 不与 `-vcaps`、`-vres`、`-vdec`、`-vhist`、`-vdeclegacy`、`-vdecjpeg`、`-venc`、`-vproc` 或 `-vaux` 同给；`-Luid`、`-expect-*` 的取值不合法。

## 2. 公共行形

| 行 | 格式 | 何时 |
|---|---|---|
| 组 | `INFO group <开关>` | 每组之前 |
| 适配器 | `D12P-VID a<n> adapter desc="<说明>" ven=0x<厂商号> type_status=0x<NTSTATUS> type_bits=0x<类型位> own=<0或1> expect h264=<on/off/none> hevc=... av1=... h264e=... hevce=...` | 每个目标适配器一次 |
| 设备 | `D12P-VID a<n> test=<create或项名> device fl=<11_0/1_0_core/none> hr_11_0=0x... hr_1_0_core=0x... removed=0x... qi_video_device=0x... area_hr=0x... decode=<0/1> process=<0/1> encode=<0/1>` | 建设备时；换设备时 `test=` 写要运行的项。`removed` 是新设备的 `GetDeviceRemovedReason`，不是 0 时按建设备失败处理（`fl=none`） |
| 移除 | `D12P-DEV a<n> device removed by <上一项> reason=0x...` | 项开始前发现设备已被移除 |
| 超时后换设备 | `D12P-DEV a<n> device recreated after <上一项>: fence wait timed out at step=<一步>` | 上一项有栅栏等待超时，项开始前换设备 |
| 换不成设备 | `TEST <项名> FAIL a<n> no usable device after <上一项>: create hr=0x... qi hr=0x...` | 换设备失败；下一项开始前再试一次 |
| 明细 | `D12P-VID a<n> test=<项名> <键>=<值> ...` | 各项的读数 |
| 本驱动取值的读数 | `D12P-VID a<n> test=<项名> INFO driver_specific_value <字段与读数>` | 别家显卡上本驱动的取值不符时 |
| 通过 | `TEST <项名> PASS` | |
| 失败 | `TEST <项名> FAIL a<n> <原因>` | 原因是 `step=<哪一步> hr=0x...`（某一步被拒；本驱动的适配器上建不成设备是 `step=create_device`，取不到视频接口是 `step=no_video_device`）、`step=<哪一步> hr=0x80070102 fence wait timed out after 5000 ms`（栅栏等待超时，两层都判）、`driver_value <字段与读数>`（本驱动的取值）、通用项的读数，或 `device removed during the subtest reason=0x...` |
| 跳过 | `TEST <项名> SKIP a<n> reason=<原因> ...` | `reason=create_device hr=`、`reason=no_video_device hr=`、`reason=<哪一步> hr=`（别家显卡上某一步被拒）、`reason=decode_area hr=`、`reason=process_area hr=`（别家显卡上区域不支持）、`reason=encode_area area_hr=`（编码区域不支持；本驱动上编码开关给了 `off` 时不打，判 `PASS`）、`reason=<编码查询名> <codec>/<profile> <读数> hr=`（`-vcaps` 编码两项，别家显卡不收探针的入参：`ENCODER_CODEC_CONFIGURATION_SUPPORT`、`ENCODER_OUTPUT_RESOLUTION`、`ENCODER_SUPPORT1`、`ENCODER_INPUT_FORMAT`、`ENCODER_RESOURCE_REQUIREMENTS`；本驱动上同样的情况是 `FAIL step=<查询名> ...`）、`reason=codec_unsupported codec=<H264/HEVC>`（`ENCODER_CODEC` 不报且无从核对）、`reason=profile_unsupported codec= profile=`（别家显卡不支持该 profile）、`reason=driver_specific_value generic=pass fields=<字段与读数>`；`-vres` 的 `reason=no_video_device hr=` 在本驱动的适配器上也记 SKIP（第 12 节）；`-vdec` 另有 `reason=profile_not_reported profile=<名>` 与 `reason=decode_support segments=<段与读数,...>`（第 7 节）；`-vhist` 另有 `reason=hist_not_reported profile=<H264/HEVC10> components=<掩码>`、`reason=conv_not_reported profile=H264 out=<宽>x<高>` 与 `reason=profile_not_reported profile=<名>`（第 13 节）；`-venc` 另有 `reason=codec_not_reported`、`reason=no_hevc_configuration`、`reason=encoder_support`、`reason=qpmap_not_reported`（第 9 节）；`-vproc` 另有 `reason=process_support`、`process_feature`、`process_filter`、`process_deinterlace`、`process_scale`、`filter_range`、`max_input_streams`、`reference_info`、`custom_deinterlace_not_reported` 与 `bob_deinterlace_not_reported`（第 10 节）；`-vaux` 另有 `reason=video_area`、`reason=write_buffer_immediate_support`、`reason=no_work`、`reason=profile_not_reported profile=H264`（第 11 节）；`-vres` 另有 `reason=custom_heap heap_hr=/create_hr=/map_hr=`、`reason=driver_specific_value hr=`（第 12 节）；`-vdeclegacy`、`-vdecjpeg` 另有 `reason=profile_not_reported profile=`、`reason=no_vdpu121_node`、`reason=no_rkjpegd_node`、`reason=node_metadata_unreadable`、`reason=video_state_unreadable`、`reason=kmt_adapter hr=`（第 14、15 节） |
| 纯逻辑 | `D12P-VPURE test=<项名> <读数>` | `-vpure` 每项一行；有不符时读数开头是第一处不符 |
| 末行 | `RESULT pass=<n> fail=<n> exit=<0或1>` | 程序末行，全部组合计 |

`TEST` 行的项名按 12 个字符左对齐，比它长的不截断。

## 3. `-vcaps`

| 项 | 明细行（`test=<项名>` 之后） |
|---|---|
| `vcaps_device` | `fl=<等级> qi_video_device=0x... qi_video_device1=0x... qi_video_device2=0x... qi_video_device3=0x... qi_video_device4=0x...`；`encode_list hr=0x... step=<失败的一步或 -> qi_encode_list2=0x... qi_encode_list4=0x...`，编码区域不支持时 `encode_list skipped area_encode=0` |
| `vcaps_area` | `FEATURE_AREA_SUPPORT hr=0x... decode=<0/1> process=<0/1> encode=<0/1>` |
| `vcaps_decode` | `DECODE_PROFILE_COUNT hr=0x... count=<n>`；每个 profile `DECODE_PROFILES index=<i> profile=<名字或 GUID>` 与 `DECODE_FORMATS profile=<名> count=<n> hr=0x... formats=<格式,...>`；每个格式 `DECODE_SUPPORT profile=<名> format=<格式> size=<宽>x<高> hr=0x... support=0x... config=0x... tier=<n>` 与 `DECODER_HEAP_SIZE1 profile=<名> format=<格式> size=1920x1080 dpb=17 hr=0x... l0=<字节> l1=<字节>`；计划的每一对 `plan profile=<名> format=<格式> reported=<0/1> expect=<on/off/none/always> judge=<pass/fail/check/skip>`；每个计划外的一对一行 `unplanned profile=<名字或 GUID> format=<DXGI_FORMAT 的数值>`；`unplanned count=<n> pairs=<profile/格式,...>`（名单装不下时末尾带 ` ...(truncated)`）；`DECODE_POST profile=H264 available=<0/1> reported=<0/1> expect=<on/off/none>`（后处理两项按 H.264 是否可用判，见 [design.md](design.md) 的 `vcaps_decode` 一节）；`DECODE_HISTOGRAM profile=H264 format=NV12 size=1920x1080 hr=0x... components=0x... bins=<n> bits=<n>`；`DECODE_CONVERSION_SUPPORT profile=H264 NV12->NV12 size=1920x1080 hr=0x... support=0x... range=<最小宽>x<最小高>..<最大宽>x<最大高> flags=0x...`；`DECODE_CONVERSION_SUPPORT profile=H264 NV12->B8G8R8A8_UNORM size=1920x1080 hr=0x... support=0x...` |
| `vcaps_process` | 六组 `PROCESS_SUPPORT in=<格式> out=<格式> size=1920x1080 hr=0x... support=0x... feature=0x... deinterlace=0x... filter=0x... auto=0x... scale_out=<最小>..<最大> scale_flags=0x...`；`PROCESS_MAX_INPUT_STREAMS hr=0x... max=<n>`；`PROCESS_REFERENCE_INFO deinterlace=BOB hr=0x... past=<n> future=<n>`；`PROCESSOR_SIZE1 in=NV12 out=B8G8R8A8_UNORM size=1920x1080 hr=0x... l0=<字节> l1=<字节>` |
| `vcaps_misc` | `MOTION_ESTIMATOR format=NV12 hr=0x... block_sizes=0x... precision=0x... range=<最小>..<最大>`；`EXTENSION_COMMAND_COUNT hr=0x... count=<n>`；`DECODE_PROTECTED_RESOURCES profile=H264 hr=0x... support=0x...`；`PROCESS_PROTECTED_RESOURCES hr=0x... support=0x...`；`ARCHITECTURE hr=0x... io_coherent=<0/1>` |
| `vcaps_encode_h264`、`vcaps_encode_hevc` | 每条查询序列按 3.1 节的次序每次查询一行（下表）；本驱动的适配器上另有 `codec=<H264/HEVC> reported=<0/1> expect=<on/off/none> judge=<pass/fail/check/skip>`；每条序列末尾一行 `negotiated ...`（协商出的配置）；编码区域不支持时 `skipped area_encode=0 area_hr=0x...` |
| `vcaps_repeat` | 每条序列一行 `repeat codec=<名> profile=<名> rounds=35 identical=<n> stop=<n> first_diff_round=<n> first_diff_byte=<n>`（`stop` 见 3.1 节；没有不同时后两项为 0） |

profile 名取 SDK 的 `D3D12_VIDEO_DECODE_PROFILE_` 之后的部分（例如 `H264`、`HEVC_MAIN10`、`AV1_PROFILE0`）；格式名取 `DXGI_FORMAT_` 之后的部分，表外的格式写 `fmt<格式号>`。

### 3.1 编码的查询序列

一条序列查一个 codec 的一个 profile：`vcaps_encode_h264` 查 H.264 MAIN 与 HIGH 两条，`vcaps_encode_hevc` 查 HEVC MAIN 一条。次序照 mesa d3d12 驱动的 `d3d12_has_video_encode_support` [参考: mesa\src\mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_screen.cpp:1458-1945]：

| # | H.264 | HEVC |
|---|---|---|
| 1 | `ENCODER_CODEC` | `ENCODER_CODEC` |
| 2 | `ENCODER_PROFILE_LEVEL` | `ENCODER_PROFILE_LEVEL` |
| 3 | `ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT`、`ENCODER_OUTPUT_RESOLUTION` | `ENCODER_FRAME_SUBREGION_LAYOUT_MODE` 四种 |
| 4 | `ENCODER_FRAME_SUBREGION_LAYOUT_MODE` 四种 | `ENCODER_CODEC_PICTURE_CONTROL_SUPPORT` |
| 5 | `ENCODER_SUPPORT1` | `ENCODER_CODEC_CONFIGURATION_SUPPORT` 七组 |
| 6 | `ENCODER_CODEC_PICTURE_CONTROL_SUPPORT` | `ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT`、`ENCODER_OUTPUT_RESOLUTION` |
| 7 | `ENCODER_CODEC_CONFIGURATION_SUPPORT` | `ENCODER_SUPPORT1` |
| 8 | `ENCODER_INPUT_FORMAT`（NV12，另查 P010） | 同左 |
| 9 | `ENCODER_RESOURCE_REQUIREMENTS` | 同左 |
| 10 | `FRAME_SUBREGION_LAYOUT_MODE` 的 `FULL_FRAME`、`ENCODER_INTRA_REFRESH_MODE` 两种、`ENCODER_HEAP_SIZE` | 同左 |
| 11 | 第一条序列另查：`ENCODER_RATE_CONTROL_MODE` 五种、`ENCODER_PROFILE_LEVEL` 的 HIGH_10 | 另查：`ENCODER_RATE_CONTROL_MODE` 五种、`ENCODER_PROFILE_LEVEL` 的 MAIN10、AV1 的 `ENCODER_CODEC` |

- 切片方式四种的次序照 mesa：`UNIFORM_PARTITIONING_SUBREGIONS_PER_FRAME`、`UNIFORM_PARTITIONING_ROWS_PER_SUBREGION`、`SQUARE_UNITS_PER_SUBREGION_ROW_UNALIGNED`、`BYTES_PER_SUBREGION`；明细行写 `SUBREGIONS_PER_FRAME`、`ROWS_PER_SUBREGION`、`SQUARE_UNITS_ROW_UNALIGNED`、`BYTES_PER_SUBREGION`、`FULL_FRAME`。
- 第 8、9 步 mesa 在别处查：`ENCODER_INPUT_FORMAT` 在上面一串通过后由 `is_d3d12_video_encode_format_supported` 查；`ENCODER_RESOURCE_REQUIREMENTS` 在建编码器时查 [参考: mesa\src\mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_screen.cpp:2823-2881、d3d12_video_enc.cpp:2703-2728]。第 10、11 步不在 mesa 这一串里，是本驱动取值表要核的几项。
- 序列在三处停下：`ENCODER_CODEC` 失败或不报（`stop=1`）、`ENCODER_PROFILE_LEVEL` 失败或不支持（`stop=2`）、HEVC 七组配置都不支持（`stop=3`）。与 mesa 停下的地方相同。
- SDK 26100 没有 `ENCODER_SUPPORT2` 与 `ENCODER_RESOURCE_REQUIREMENTS1`；mesa 先查这两个，失败时回退到 `ENCODER_SUPPORT1` 与 `ENCODER_RESOURCE_REQUIREMENTS`，探针直接查后两个。
- `ENCODER_SUPPORT1` 的入参：1920×1080、NV12、帧率 30/1、CBR 目标码率 4000000、`FULL_FRAME`、帧内刷新 NONE、DPB 1 帧；GOP 长 60、P 帧间隔 1，H.264 另有 `pic_order_cnt_type` 2、`log2_max_frame_num_minus4` 4、`log2_max_pic_order_cnt_lsb_minus4` 5，HEVC `log2_max_pic_order_cnt_lsb_minus4` 4。这是上游 MFT 编码一路首帧的形状；mesa 的能力查询用的是 CQP、60/1、最大分辨率与全帧内。H.264 的编码配置照 mesa 的能力查询全填 0；HEVC 取协商出的一组，标志 `DISABLE_LOOP_FILTER_ACROSS_SLICES`（该组要求 AMP 时另加 `USE_ASYMETRIC_MOTION_PARTITION`）。
- HEVC 的七组配置：第 0 组是本驱动收的一组（CU 8～64、TU 4～32、变换层次深度 0/0），第 1～6 组照 mesa 的 `hevcConfigurationSets` [参考: mesa\src\mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_screen.cpp:828-885]。取第一组 `IsSupported` 的，其后各组照样查并打印。

明细行（`test=<项名>` 之后）：

| 查询 | 行 |
|---|---|
| `ENCODER_CODEC` | `ENCODER_CODEC codec=<名> hr=0x... supported=<0/1>` |
| `ENCODER_PROFILE_LEVEL` | `ENCODER_PROFILE_LEVEL codec= profile= hr=0x... supported= min_level=<枚举>(idc <level_idc>) max_level=<枚举>(idc <n>) min_tier=<n> max_tier=<n>`；另查的不支持的 profile 只写到 `supported=` |
| `ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT` | `... codec= hr=0x... count=<n>` |
| `ENCODER_OUTPUT_RESOLUTION` | `... codec= hr=0x... supported= min=<宽>x<高> max=<宽>x<高> multiple=<宽倍数>/<高倍数>` |
| `ENCODER_FRAME_SUBREGION_LAYOUT_MODE` | `... codec= profile= mode=<方式> hr=0x... supported=` |
| `ENCODER_CODEC_PICTURE_CONTROL_SUPPORT` | `... codec= profile= hr=0x... supported= l0_p=<n> l0_b=<n> l1_b=<n> ltr=<n> dpb=<n>` |
| `ENCODER_CODEC_CONFIGURATION_SUPPORT` | H.264：`... codec=H264 profile= hr=0x... supported= flags=0x... deblocking_modes=0x...`；HEVC 每组：`... codec=HEVC profile= set=<n>(driver 或 mesa) cu=<最小>..<最大> tu=<最小>..<最大> depth=<inter>/<intra> hr=0x... supported= flags=0x...` |
| `ENCODER_SUPPORT1` | `... codec= profile= size=1920x1080 rc=CBR bitrate=4000000 fps=30/1 gop=60 p_period=1 layout=FULL_FRAME hr=0x... support=0x... validation=0x... suggested_profile=<n> suggested_level=<枚举> suggested_tier=<n> max_subregions=<n> subregion_block=<n> qpmap_block=<n> max_ir_frames=<n> max_quality_vs_speed=<n>` |
| `ENCODER_INPUT_FORMAT` | `... codec= profile= format=<NV12/P010> hr=0x... supported=` |
| `ENCODER_RESOURCE_REQUIREMENTS` | `... codec= profile= format=NV12 size=1920x1080 hr=0x... supported= bitstream_align=<n> metadata_align=<n> max_metadata=<字节>` |
| `ENCODER_INTRA_REFRESH_MODE` | `... codec= profile= mode=<NONE/ROW_BASED> hr=0x... supported=` |
| `ENCODER_HEAP_SIZE` | `... codec= profile= level=max size=1920x1080 hr=0x... supported= l0=<字节> l1=<字节>` |
| `ENCODER_RATE_CONTROL_MODE` | `... codec= mode=<ABSOLUTE_QP_MAP/CQP/CBR/VBR/QVBR> hr=0x... supported=` |
| 协商结果 | H.264：`negotiated codec=H264 profile= config_flags=0x0 direct=DISABLED deblocking=0 level=<最小>..<最大> suggested_level= support=0x... subregion_block=`；HEVC：`negotiated codec=HEVC profile= set=<n> cu= tu= depth= set_flags=0x... level= suggested_level= support=0x... subregion_block=`，没有一组支持时 `negotiated codec=HEVC profile=MAIN none` |

level 写 SDK 的 `D3D12_VIDEO_ENCODER_LEVELS_H264`、`_HEVC` 枚举值（表的下标），括号里是对应的 `level_idc`（H.264）或 `general_level_idc`（HEVC，level 的 30 倍）。

## 4. `-vpure`

| 项 | 输入 → 期望 |
|---|---|
| `vpure_own_adapter` | 类型位"支持渲染"：`"RK3588 GPU"`、`0x50434b52` → 是；`"NVIDIA GeForce RTX 4070 SUPER"`、`0x10de` → 否；`"RK3588 GPU"`、`0x10de` → 否；空说明、`0x50434b52` → 否；`"RK3588 GPU"`、`0x50434b52`、类型位另带"间接显示" → 否；开发板实测的 GPU 适配器 `"RK3588 Mali-G610 GPU (WDDM render-only)"`、`0x50434b52`、类型位 `0x010b` → 是；开发板实测的虚拟显示器（说明与厂商号同 GPU）类型位 `0x0342` → 否；INF 现行的说明 `"RK3588 Mali-G610 GPU"`、`0x50434b52`，GPU 类型位 `0x030b`（驱动包 30.0.1120.4 的开发板实测值）→ 是，虚拟显示器类型位 `0x0342` → 否；电脑实测的 `"NVIDIA GeForce RTX 4070 SUPER"`、`0x10de`、类型位 `0x031b` → 否 |
| `vpure_expect` | （报出/没报出）×（`on`/`off`/没给）：报出 + `on` → 通过；报出 + `off` → 失败；报出 + 没给 → 仍然核；没报出 + `on` → 失败；没报出 + `off` → 通过；没报出 + 没给 → 不判 |
| `vpure_luid` | `"0:146f4"`、`"0x00000000:0x000146f4"` → 高 0、低 `0x146f4`；`"146f4"`、`"0:"`、`"0:xyz"` → 参数错误 |
| `vpure_decode_plan` | 本驱动的解码计划：十八个 profile、二十一个 profile/格式对，逐行与独立写出的表比（H.264、HEVC 两行、VP9 两行、AV1 两种格式、五种 MPEG 与 VP8、MJPEG 与 JPEG 各三行且 4:2:2 另收 YUY2，以及各行的期望来源：`-expect-*`、视频单元 `VDPU381`、`VDPU121`、`RKJPEGD`，MPEG-1 一行始终不报告） |
| `vpure_vcaps_seen` | `-vcaps` 解码一项的记数：按开发板实测的回答（十八个 profile、二十一对，正好是计划的二十一行）逐对记 → 二十一行都记为报出、计划外 0 对、名单为空；再记 HEVC Main 报 `DXGI_FORMAT_UNKNOWN`（格式号 0，枚举里"未指定"的取值）与一个不在 SDK 名表里的 GUID 报 NV12 → 两对都记为计划外、计数 2、计划内的标记不变 |
| `vpure_level` | level 枚举 → `level_idc`：H.264 0→10、1→11、16→52、19→62；HEVC 0→30、5→120、10→180、12→186。按尺寸取最小 level（30/1）：H.264 1920×1080 → 11（4）、4096×2304 → 16（5.2）；HEVC 1920×1080 → 5（4）、4096×2304 → 10（6）。H.264 按表 A-1 的 MaxFS、MaxMBPS 与 sqrt(8×MaxFS)，不取 1b；HEVC 宽高先按 8 对齐，按表 A.8 的 MaxLumaPs 与表 A.9 Main 档次的 MaxLumaSr |
| `vpure_subresource` | NV12 数组 17 层、1 级 mip，子资源号 = `MipSlice + ArraySlice × MipLevels + PlaneSlice × MipLevels × ArraySize`：层 0、5、16 的平面 0 → 0、5、16，平面 1 → 17、22、33 |
| `vpure_crc_layout` | 64×64 全 0 按向量的口径（Y 64 行、再 UV 32 行）算 CRC32：NV12（每行 64 字节）→ `0xCAFEC33F`，P010（每行 128 字节）→ `0x8A258AEC`；算法的标准校验值 `"123456789"` → `0xCBF43926`。期望由 Python `zlib.crc32` 计算 |
| `vpure_encode_caps` | 本驱动的编码取值表（[testing.md](testing.md) 的"本驱动的编码能力"）自洽：最小 level 不大于最大 level，最大 level 的 `level_idc` 是 52（H.264）与 180（HEVC）；分辨率下限不大于上限、上限不小于 1920×1080；`SubregionBlockPixelsSize`（16 与 8）能整除 1920；`QPMapRegionPixelsSize` 是 2 的幂；建议的 level 等于 1920×1080@30 所需的最小 level |
| `vpure_h264_plan` | `venc_nonref` 的帧计划（十帧，第 5 帧不作参考，`log2_max_frame_num_minus4` 4）：`frame_num` 依次 0 1 2 3 4 5 5 6 7 8，POC 依次 0 2 4 6 8 9 10 12 14 16，第 5 帧不作参考，第 6 帧参考第 4 帧；期望按 [design.md](design.md) "`-venc`"一节第 5 步的规则推出：非 IDR 帧的 `frame_num` 是上一个作参考的帧的 `frame_num` 加 1（H.264 7.4.3），POC 是 2 ×（不取模的 `frame_num`）、不作参考的帧再减 1（8.2.1.3） |
| `vpure_psnr_floor` | 图样 A 在 QP 26、30、31、40、41、51 → 33、33、26、26、18、18 dB，与 `VpcPsnrFloor(VPC_PATTERN_A, qp)` 相同；图样 B 在 QP 30、31、40、41 → 28.65、27.65、18.62、17.62 dB，与 `VpcPsnrFloor(VPC_PATTERN_B, qp)` 相同；`AverageQP` 0 取 QP 40 的下限：图样 A 26 dB、图样 B 18.62 dB |
| `vpure_cbr_window` | 60 帧、30/1、目标 4 Mbit/s：总字节 1,000,000 → 4.0 Mbit/s、误差 0%；1,100,000 → +10%，在窗内；1,100,001 与 899,999 → 超出 ±10%；900,000 → −10%，在窗内（边界按"不超过 ±10%"） |
| `vpure_headers` | 探针写的参数集交给解码探针的解析器读回，与 D3D12 视频编码规范第 6.0.0、6.0.1 节期望值表逐字段比（共 282 个字段）：`h264_cqp`（High、CABAC、自适应 8×8、POC 类型 2、1280×720、`level_idc` 31）与 `h264_cbr`（Main、CAVLC、受限帧内预测、POC 类型 0、长度位 0/2、PPS 编号 1、1920×1080、`level_idc` 40、下边裁 4 个裁剪单位）用 `VphParseSps`、`VphParsePps`；`hevc_cqp`（Main、SAO 开、CU 8～64、TU 4～32、深度 0/0、`SubregionBlockPixelsSize` 8、1280×720、`general_level_idc` 93）与 `hevc_cbr`（SAO 关、关闭跨片环路滤波、CU 16～32、深度 3/3、AMP、`SubregionBlockPixelsSize` 32、1920×1080 编成 1088 行、下边一致性窗口 4、`general_level_idc` 120）用 `HpheParseSpsNal`、`HpheParsePpsNal`，VPS 用 `vdecprobe_hevc.h` 的位读取函数逐字段读 |
| `vpure_metadata` | `sizeof(D3D12_VIDEO_ENCODER_OUTPUT_METADATA)` 72、`sizeof(D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA)` 24，`FULL_FRAME` 时解析后的元数据共 96 字节 |
| `vpure_vp_reference` | 白块 (255,255,255) 与 75% 红块 (191,0,0) 的 NV12 → BGRA 参照（RGB → YCbCr → RGB）：BT.601 有限范围 白 → (235,128,128) → (255,255,255)、红 → (65,100,212) → (191,0,1)；BT.709 有限范围 白 → (235,128,128) → (255,255,255)、红 → (51,109,212) → (191,0,1)；BT.601 全幅 白 → (255,128,128) → (255,255,255)、红 → (57,96,224) → (192,0,0)。期望与解码探针单测 `vdecprobe_test.c` 的 `TestVpMatrix601Limited`、`TestVpMatrix709Limited`、`TestVpMatrixFullRange`、`TestVpMatrix601Full` 同名用例相同。另按参照函数核两个配置的块中心：`vproc_nv12_bgra_601` 的 (12,4) → (255,255,255)、(28,4) → (191,0,1)、(8,4) 在块边上不判；`vproc_nv12_out` 的 (28,4) → (65,100,212) |
| `vpure_stats_layout` | `sizeof(D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS)` 32，`NumMacroblocksAffected`、`FrameRate`、`BitRate` 的偏移 8、16、24（按 C 的对齐规则推出：`Status` 4 字节后补 4 字节）；`D3D12_VIDEO_DECODE_STATUS` 的 `OK`、`CONTINUE`、`CONTINUE_SKIP_DISPLAY`、`RESTART`、`RATE_EXCEEDED` 依次是 0～4 |
| `vpure_h264_bad` | 解码统计的坏帧构造：`main` 第 0 帧（一片 298 字节）五种、`high` 第 0 帧（四片 1806 字节）七种，逐种核对码流字节数、片数与改动处的字节，并打印改动 |
| `vpure_ts_window` | 频率 24,000,000 Hz：时间戳 1,000 → 25,000 为 1000 µs，1,000 → 1,000 为 0 µs，25,000 → 1,000 判失败；窗 [5,000,000, 5,020,000] µs、容差 10,000 µs：4,990,000 与 5,030,000 在窗内，4,989,999 与 5,030,001 在窗外；校准点 GPU 1,000（24 MHz）与 CPU 50,000,000（10 MHz，即 5,000,000 µs）：GPU 25,000 → 5,001,000 µs，GPU 1,000 而校准点 25,000 → 4,999,000 µs |
| `vpure_vconf_readback` | `-via d3d12` 的读回口径：NV12 解码 66×66、HEVC NV12 编码 320×256（可见 320×240）、P010 640×360 三例，按 `d12v_pure_tex_size` 与"高度按 32 对齐"（`ConfigurationFlags` 0x3）算纹理尺寸，按 `d12v_dec_read` 的紧凑排法（行字节数 = 纹理宽 × 每样本字节数，色度在 `纹理高 × 行字节数`）造一层图样，经帧循环的 `VdcFrameCrop` 与 `VdcHashFrame` → 纹理高 96、256、384，MD5 `2d0cb6479581e9cb327ed01d9bbef6fc`、`fa02ccc1ef2404ae319fbb686bccf2cb`、`e26427c2a65749d146baed480f878402`；两个平面行字节数 66 与 68 → 不交出 |
| `vpure_vconf_guard` | `-via d3d12` 的小尺寸护栏，(宽, 高, 是不是本驱动)：(66, 66, 否)、(160, 90, 否)、(320, 180, 否)、(195, 4096, 否) → 拒绝，原因含尺寸与 196；(196, 196, 否)、(352, 240, 否)、(66, 66, 是)、(160, 90, 是) → 放行 |
| `vpure_vconf_profile` | 帧循环的六种选择（`VcrPickProfile`：H.264 8 位、HEVC 8 位与 10 位、VP9 profile 0 与 profile 2、AV1 8 位与 10 位）→ D3D12 profile GUID 第一段 `0x1b81be68`、`0x5b11d51b`、`0x107af0e0`、`0x463707f8`、`0xa4c749ef`、`0xb8be4ccb`（AV1 两行相同）与 NV12、NV12、P010、NV12、P010、NV12、P010；没有选上的 profile、格式号 7 → 不映射 |
| `vpure_arch_iocoherent` | 本驱动适配器上 `D3D12_FEATURE_VIDEO_ARCHITECTURE.IOCoherent` 按 `(进程机器码, 宿主机器码)` 的期望：`arm64/arm64`、`i386/arm64`、`amd64/arm64`、`amd64/amd64`、`i386/amd64`、`armnt/arm64` 均期望 `1`（本驱动三个架构实体在第 46 类均返回 `IOCoherent = TRUE`，见[D3D12 视频接口的平台事实](../../d3d12-video/ddi/platform.md)） |

## 5. API 与 DDI 的能力号

探针调用 API 的 `ID3D12VideoDevice::CheckFeatureSupport`，能力号是 SDK 的 `D3D12_FEATURE_VIDEO_*` [SDK: um\d3d12video.h:302-343]；驱动收到的是 DDI 的 `D3D12DDICAPS_TYPE_VIDEO_*`。两套号在架构与编码各项上不同：

| 能力 | API | DDI |
|---|---|---|
| `DECODE_SUPPORT` | 0 | 0 |
| `DECODE_PROFILES` | 1 | 1 |
| `DECODE_FORMATS` | 2 | 2 |
| `DECODE_CONVERSION_SUPPORT` | 3 | 3 |
| `PROCESS_SUPPORT` | 5 | 5 |
| `PROCESS_MAX_INPUT_STREAMS` | 6 | 6 |
| `PROCESS_REFERENCE_INFO` | 7 | 7 |
| `DECODER_HEAP_SIZE` | 8 | 8 |
| `PROCESSOR_SIZE` | 9 | 9 |
| `DECODE_PROFILE_COUNT` | 10 | 10 |
| `DECODE_FORMAT_COUNT` | 11 | 11 |
| `ARCHITECTURE` | 17 | 46 |
| `DECODE_HISTOGRAM` | 18 | 18 |
| `FEATURE_AREA_SUPPORT` | 19 | 19 |
| `MOTION_ESTIMATOR` | 20 | 20 |
| `MOTION_ESTIMATOR_SIZE` | 21 | 21 |
| `EXTENSION_COMMAND_COUNT` | 22 | 22 |
| `EXTENSION_COMMANDS` | 23 | 23 |
| `EXTENSION_COMMAND_PARAMETER_COUNT` | 24 | 24 |
| `EXTENSION_COMMAND_PARAMETERS` | 25 | 25 |
| `EXTENSION_COMMAND_SUPPORT` | 26 | 无 |
| `EXTENSION_COMMAND_SIZE` | 27 | 27 |
| `DECODE_PROTECTED_RESOURCES` | 28 | 28 |
| `PROCESS_PROTECTED_RESOURCES` | 29 | 29 |
| `MOTION_ESTIMATOR_PROTECTED_RESOURCES` | 30 | 30 |
| `DECODER_HEAP_SIZE1` | 31 | 无 |
| `PROCESSOR_SIZE1` | 32 | 无 |
| `ENCODER_CODEC` | 33 | 31 |
| `ENCODER_PROFILE_LEVEL` | 34 | 32 |
| `ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT` | 35 | 33 |
| `ENCODER_OUTPUT_RESOLUTION` | 36 | 34 |
| `ENCODER_INPUT_FORMAT` | 37 | 35 |
| `ENCODER_RATE_CONTROL_MODE` | 38 | 36 |
| `ENCODER_INTRA_REFRESH_MODE` | 39 | 37 |
| `ENCODER_FRAME_SUBREGION_LAYOUT_MODE` | 40 | 38 |
| `ENCODER_HEAP_SIZE` | 41 | 39 |
| `ENCODER_CODEC_CONFIGURATION_SUPPORT` | 42 | 40 |
| `ENCODER_SUPPORT` | 43 | 41 |
| `ENCODER_CODEC_PICTURE_CONTROL_SUPPORT` | 44 | 42 |
| `ENCODER_RESOURCE_REQUIREMENTS` | 45 | 43 |
| `ENCODER_FRAME_SUBREGION_LAYOUT_CONFIG` | 46 | 44 |
| `ENCODER_SUPPORT1` | 47 | 45 |

DDI 号取自 WDK 的 `d3d12umddi.h`。DDI 一栏写"无"的三项（`DECODER_HEAP_SIZE1`、`PROCESSOR_SIZE1` 与 `EXTENSION_COMMAND_SUPPORT`）在 DDI 里没有同名的能力号。

## 6. 依赖的头

| 头 | 用途 |
|---|---|
| SDK `um\d3d12video.h` | 视频接口（C 接口）、`D3D12_FEATURE_VIDEO_*`、能力结构、`D3D12_VIDEO_DECODE_PROFILE_*` |
| `mesa\tests\common\adapterpick.h` | 本驱动适配器的判别（`adpick_select`） |
| mesa 自带的 DirectX-Headers `d3d12video.h` | SDK 没有的 `IID_ID3D12VideoDevice4`、`IID_ID3D12VideoEncodeCommandList4`，在 `d3d12probe_video.h` 本地固化 [参考: mesa\src\mesa-26.0.8\subprojects\DirectX-Headers-1.0\include\directx\d3d12video.h:10709-10710] |
| `mesa\tests\vdecprobe\vdecprobe_h264.h` | H.264 的 NAL 切分、SPS、PPS、片头、POC、DPB 与 DXVA 填写（`d12v_h264_walk` 调用） |
| `mesa\tests\vdecprobe\vdecprobe_vp9.h` | VP9 的非压缩头（`Vpp9ParseHeader`）与 DXVA 填写（`Vpp9FrameBuild`） |
| `mesa\tests\vdecprobe\vdecprobe_hevc.h` | HEVC 的表面池上限（`-vdec` 的 HEVC 两项用向量头预填的 DXVA）；`-venc` 的 HEVC 解码回读用它的 NAL 切分、参数集与片头解析、POC、参考集、DPB、DXVA 填写与片排列；`vpure_headers` 用它读回 HEVC 参数集 |
| `mesa\tests\vdecprobe\vdecprobe_vp.h` | 定义 `VDECPROBE_VP_PURE` 后只展开纯逻辑段：图样块色 `VprBlockRgb`、颜色矩阵 `VprRgbToYuv`、`VprYuvToRgb`、`VprRgbToYuv10`、`VprYuv10ToRgb`、块中心 `VprIsBlockCenter`、坐标逆变换 `VprMapBackRect`、滤镜 `VprFilterRgb`（`-vproc`）。段内另有半浮点、10 位 RGB 与线性光的换算，`-vproc` 用不到，包含处关掉 clang 的未用函数警告 |
| `mesa\tests\vencprobe\vencprobe_core.h` | 编码探针的纯逻辑：源图样 `VpcFillFrame`、`VpcPsnr` 与 PSNR 下限 `VpcPsnrFloor`（`-venc`；`-vaux` 的编码工作用 `VpcFillFrame`）；它另包含 `vdecprobe_gen.h` |
| `mesa\tests\vdecprobe\vdecprobe_av1dec.h` | 定义 `VDECPROBE_AV1DEC_PURE` 后只展开纯逻辑段：AV1 的 IVF、OBU、序列头、帧头与 tile 组的遍历 `Vpda1Walk`；它包含 `vdecprobe_av1.h`（DXVA 填写与 MD5）与 `vdecprobe_av1_vectors.h` |
| `mesa\tests\vdecprobe\vdecprobe_vectors.h`、`vdecprobe_hevc_vectors.h`、`vdecprobe_vp9_vectors.h`、`vdecprobe_av1_vectors.h` | 四种格式的内置码流与逐帧期望（文件头写明期望的口径）；`-vaux` 的解码工作与解码统计用 `vdecprobe_vectors.h` 的 `main` 一段 |
| `mesa\tests\vdecprobe\vdecprobe_mpeg2.h`、`vdecprobe_mpeg4.h`、`vdecprobe_mpeg2_vectors.h`、`vdecprobe_mpeg4_vectors.h` | 旧格式组：MPEG-1/2 与 MPEG-4 的宿主走读、DXVA 填写与块样本和的比对（`Vlm2Next`、`Vlm4Next`、`VlmCheck`），五段 MPEG-1/2 与两段 MPEG-4 的码流与逐帧期望；向量头另带一份生成期用的 PSNR 函数，包含处关掉 clang 的未用函数警告 |
| `mesa\tests\vdecprobe\vdecprobe_vp8.h`（定义 `VDECPROBE_VP8_PURE`）、`vdecprobe_vp8_vectors.h` | 旧格式组：VP8 的帧头解析、DXVA 填写与 I420 的 MD5，十八段的码流与 libvpx 的 `.md5`；设备段（寄存器库）不展开 |
| `mesa\tests\vdecprobe\vdecprobe_jpeg.h`（定义 `VDECPROBE_JPEG_PURE` 与 `VDECPROBE_JPEG_WIC`） | JPEG 组：标记走读（`VpjParse`）、采样与 profile 的对应（`VpjProfileSampling`）、WIC 的平面参照（`VpjWicDecode`）与 PSNR 口径（`VpjSse`、`VpjPsnr`、`VPJ_PSNR_MIN`）；直接提交一侧（含寄存器库）不展开 |
| `driver\rk3588gpu_wddm.h` | 旧格式组与 JPEG 组：Escape 0xE08 的信封（`rkgpu_esc_hdr`、`RKGPU_ESC_VIDEO_STATE`、`RKGPU_ESC_ARGS_OFFSET`）与 `rkgpu_video_state` 的两段作业计数；只读包含 |

这些头按相对路径包含（`#include "../vdecprobe/..."`、`#include "../vencprobe/vencprobe_core.h"`），次序照 `vdecprobe_test.c`。它们改了不会触发 d3d12probe 重编：构建脚本只看程序目录里的文件。

## 7. `-vdec`

八项。每项先写一行 profile 的判定，再每段一行明细，项末另有跳过的段（别家显卡上）：

| 行（`test=<项名>` 之后） | 说明 |
|---|---|
| `profile=<名> reported=<0/1>` | 别家显卡：profile 在 `DECODE_PROFILES` 里有没有 |
| `profile=<名> reported=<0/1> expect=<on/off/none 或 VDPU381:on/off/none> judge=<pass/fail/check/skip>` | 本驱动的适配器：按 `-expect-*` 判；VP9 两项按视频单元推，写 `VDPU381:<期望>`；`-vcaps` 计划中的 MPEG-1 始终不应报告，写 `never:off` |
| `segment=<段名> size=<宽>x<高> format=<NV12/P010> tex_height=<纹理高> frames=<提交解码的帧数> compared=<比过输出的帧数> pass=<与向量相同的帧数> first_mismatch=<第一处不符或 none>[ broken=<原因>]` | 每段一行。`size` 是解码尺寸（编码宽高；AV1 取这一段提交帧的最大宽高），`tex_height` 在 `DECODE_SUPPORT` 要求高度按 32 对齐时是对齐后的高。`first_mismatch` 的写法：CRC32 一类 `frame=<解码序号> layer=<层> crc=0x... want=0x...`（HEVC 另有 `poc=`，VP9 的 `show_existing_frame` 帧另有 `show_existing`）；AV1 `frame=<解码序号> display=<显示序号> layer=<层> md5=<32 位十六进制> want=<...>`。`broken=` 是探针自己的数据不成立（码流解析失败、表面号越界、向量缺这一帧） |
| `segment=<段名> skip=<decode_support/reference_only_required> size=<宽>x<高> support=0x... config=0x... tier=<n>` | 这一段的尺寸在 `DECODE_SUPPORT` 里没有置 `SUPPORTED`，或要求 `REFERENCE_ONLY_ALLOCATIONS_REQUIRED` |
| `segment=<段名> size=<宽>x<高> support=0x... config=0x... tier=<n> step=<哪一步> hr=0x...` | 打开解码会话时某一步失败（第 8 节的步名） |
| `segment=<段名> step=<哪一步> hr=0x...` | 解码或读回时某一步失败 |
| `segment=main stream_offset=256 offset_rule="<规则原文>" (<出处>)` | 仅在 `vdec_offset` 输出：码流放在缓冲的偏移 256 处；`offset_rule` 写出 `#define D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT ( 256 )` [SDK: um\d3d12.h:1396] 与调试层 1110 号规则原文 `ID3D12VideoDecodeCommandList::DecodeFrame: The resource in D3D12_VIDEO_DECODE_COMPRESSED_BITSTREAM::Offset must be D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT byte aligned.` |
| `SKIP segment=<段名> reason=vendor_small_size_device_removed (...)` | 别家显卡上按名单不建对象的段（`vp9-conf-size-66x66`、`vp9-conf-10bit-yuv420`、`av1-1-b8-01-size-66x66`），括号里写原因 |
| `INFO driver_specific_value segment=<胶片颗粒段> pass=<相同帧数>/<比过的帧数> first frame=... md5=... want=... (...)` | 别家显卡上胶片颗粒段与向量的 MD5 不同时（运行函数在项末写出） |
| `skipped_segments=<n> list=<段:原因(读数),...>` | 别家显卡上跳过的段 |

| 项 | 段（向量头） | profile / 输出格式 / 层数 | 期望 |
|---|---|---|---|
| `vdec_h264` | `vdecprobe_vectors.h` 的 `baseline`、`main`、`high`、`main-b`（320×240） | `H264` / NV12 / 17 | 每帧 CRC32 与向量头同一解码序号的那一行相同 |
| `vdec_hevc` | `vdecprobe_hevc_vectors.h` 的 8 位两段：`hevc-main-320x240`（编码 320×256）、`hevc-main-1280x720` | `HEVC_MAIN` / NV12 / 17 | 每个显示帧的 CRC32（裁剪到可见尺寸） |
| `vdec_hevc10` | 10 位一段 `hevc-main10-320x240` | `HEVC_MAIN10` / P010 / 17 | 同上，按 P010 的 16 位小端字节 |
| `vdec_vp9` | `vdecprobe_vp9_vectors.h` 的 profile 0 两段：`vp9-conf-lf-deltas`（352×240，32 帧、30 个显示帧）、`vp9-conf-size-66x66`（11 帧、10 个显示帧） | `VP9` / NV12 / 10 | 每个显示帧的 CRC32；隐藏帧只提交；`show_existing_frame` 不提交，读回所指槽的层 |
| `vdec_vp9p2` | profile 2 一段 `vp9-conf-10bit-yuv420`（160×90） | `VP9_10BIT_PROFILE2` / P010 / 10 | 同上，按 P010 的 16 位小端字节 |
| `vdec_av1` | `vdecprobe_av1_vectors.h` 的 8 位六段 | `AV1_PROFILE0` / NV12 / 10 | 每个显示帧按 Y、U、V 可见区的 MD5 |
| `vdec_av1_10bit` | 10 位两段 | `AV1_PROFILE0` / P010 / 10 | 同上，10 位取 P010 样本右移 6 位的样值 |
| `vdec_offset` | `vdecprobe_vectors.h` 的 `main` | `H264` / NV12 / 17 | 同 `vdec_h264`；每帧的码流放在码流缓冲的非零对齐偏移 256 处 |

`TEST` 行：

- `PASS`：每段每个比过的帧都与向量相同；本驱动的适配器上 `-expect-*` 给了 `off` 且 profile 没报出时也是 `PASS`（不解码）。
- `FAIL a<n> segment=<段名> <第一处不符>`：解出的帧与向量不同（两层都判）。
- `FAIL a<n> segment=<段名> <原因>`：探针自己的数据不成立。
- `FAIL a<n> profile=<名> reported=<0/1> expect=<...>`：本驱动的 profile 报没报与 `-expect-*` 不符。
- `FAIL a<n> step=<decode_support/reference_only_required> segment= size= support= config=`：本驱动的适配器上这一段的尺寸不受支持。
- `FAIL a<n> step=<哪一步> hr=0x...`（本驱动）或 `SKIP a<n> reason=<哪一步> hr=0x...`（别家显卡）：某一步被拒，该项停在这一步。
- `SKIP a<n> reason=profile_not_reported profile=<名>`：别家显卡没有报这个 profile，或本驱动没有报且没给 `-expect-*`。
- `SKIP a<n> reason=<decode_support/vendor_small_size_device_removed> segments=<...>`：别家显卡上这一项的每一段都跳过了，原因取第一个跳过的段的原因。
- `SKIP a<n> reason=driver_specific_value generic=pass fields=segment=<胶片颗粒段> ...`：别家显卡上胶片颗粒段与向量不同，其余段都相同；本驱动上同样的不符是 `FAIL a<n> driver_value segment=<段名> ...`。
- `SKIP a<n> reason=decode_area hr=0x...`（别家显卡）或 `FAIL a<n> step=decode_area hr=0x...`（本驱动）：解码区域不支持。
- `SKIP a<n> reason=decode_profiles hr=0x...`（别家显卡）或 `FAIL a<n> step=decode_profiles hr=0x...`（本驱动）：`DECODE_PROFILE_COUNT` 或 `DECODE_PROFILES` 查询失败（不当作没有报出）。

## 8. 公共解码路径

在 `d3d12probe_vdec.h`，供 `-vdec`、编码组的解码回读与辅助组的解码统计、谓词共用。码流到 DXVA 的驱动循环本头只有 H.264 的（`d12v_h264_walk`）；HEVC 码流的驱动循环在 `d3d12probe_venc.h`（`d12v_venc_hevc_walk`，第 9 节）。一个解码会话是一组对象：解码器、解码器堆、输出与参考共用的纹理数组（层号 = DXVA 表面号）、解码队列、复制队列（码流拷贝与读回）、DEFAULT 堆的码流缓冲与常驻映射的上传缓冲。

会话结构的字段（调用方读写的部分；全部字段见 `d3d12probe_vdec.h`）：

| 字段 | 类型 | 内容 |
|---|---|---|
| `dev` | `ID3D12Device *` | 会话所在的设备 |
| `cfg` | `D3D12_VIDEO_DECODE_CONFIGURATION` | profile、不加密、逐行 |
| `fmt` | `DXGI_FORMAT` | 输出格式（NV12 或 P010） |
| `width`、`height` | `UINT` | 解码尺寸（编码宽高） |
| `tex_height` | `UINT` | 纹理高：要求高度按 32 对齐时向上取整，否则等于 `height` |
| `layers` | `UINT` | 纹理数组的层数，也是解码器堆的 `MaxDecodePictureBufferCount` |
| `support` | `D3D12_FEATURE_DATA_VIDEO_DECODE_SUPPORT` | 打开时查到的 `DECODE_SUPPORT` 回答 |
| `dec`、`heap` | `ID3D12VideoDecoder *`、`ID3D12VideoDecoderHeap *` | 解码器与解码器堆 |
| `tex` | `D12V_TEX` | 输出与参考共用的纹理数组（层号 = DXVA 表面号） |
| `lay` | `D12V_LAYOUT` | 一层的读回布局：`planes`、每平面的 `rows[]` 与 `row_bytes[]`、紧凑排列的总字节数 `packed_bytes` |
| `dq` | `D12V_QUEUE` | 解码队列；`dq.dec` 是解码命令列表（`ID3D12VideoDecodeCommandList`），在 `d12v_dec_begin` 与 `d12v_dec_end` 之间可以直接录查询、谓词等命令，`dq.queue` 是这条队列 |
| `cq` | `D12V_QUEUE` | 复制队列：码流拷贝与读回（只录拷贝，核心级设备上也建得出来） |
| `stream`、`upload`、`upload_map`、`stream_cap` | | DEFAULT 堆的码流缓冲、常驻映射的上传缓冲与两者的大小 |
| `ref_tex[]`、`ref_sub[]`、`ref_heap[]` | | 参考帧表：第 i 项是纹理数组第 i 层的平面 0 与本会话的解码器堆 |
| `step`、`hr` | `const char *`、`HRESULT` | 第一次失败的一步与返回值；全成功时 `step` 为 `NULL` |

```c
typedef struct D12V_DEC_FRAME {
   const void *pic;         UINT pic_bytes;     /* DXVA 图像参数（必有） */
   const void *qm;          UINT qm_bytes;      /* 量化矩阵，可为 NULL */
   const void *slices;      UINT slice_bytes;   /* 片控制（AV1 为 tile 表），可为 NULL */
   const uint8_t *stream;   UINT stream_bytes;  /* 这一帧的码流 */
   UINT64 offset;                               /* 码流在码流缓冲里的偏移 */
   UINT layer;                                  /* 输出层 = 这一帧的 DXVA 表面号 */
} D12V_DEC_FRAME;

int     d12v_dec_open(D12V_CTX *c, const GUID *profile, DXGI_FORMAT fmt, UINT width, UINT height,
                      UINT layers, UINT64 stream_cap, D12V_DEC *d);
HRESULT d12v_dec_frame(D12V_DEC *d, const D12V_DEC_FRAME *f);
HRESULT d12v_dec_stage(D12V_DEC *d, const uint8_t *data, UINT bytes, UINT64 offset);
HRESULT d12v_dec_begin(D12V_DEC *d);
void    d12v_dec_record(D12V_DEC *d, const D12V_DEC_FRAME *f);
HRESULT d12v_dec_end(D12V_DEC *d);
HRESULT d12v_dec_read(D12V_DEC *d, UINT layer, void *out);
HRESULT d12v_dec_crc(D12V_DEC *d, UINT layer, uint8_t *buf, UINT w, UINT h, UINT bps, uint32_t *crc);
const uint8_t *d12v_dec_uv(const D12V_DEC *d, const uint8_t *buf);
void    d12v_dec_close(D12V_DEC *d);

typedef struct D12V_H264_PIC {
   DXVA_PicParams_H264 pic;  DXVA_Qmatrix_H264 qm;
   DXVA_Slice_H264_Short slices[VPH_MAX_SLICES];  UINT slice_count;
   const uint8_t *data;      UINT bytes;         /* 这一帧的码流（只有这一帧的片） */
   UINT index;                                   /* 解码顺序的帧号 */
   UINT layer;                                   /* 输出层 = CurrPic.Index7Bits */
} D12V_H264_PIC;
typedef int (*D12V_H264_VISIT)(void *ctx, const D12V_H264_PIC *p);  /* 返回 1 = 继续，0 = 停止 */
int     d12v_h264_walk(const uint8_t *data, size_t bytes, UINT layers, D12V_H264_VISIT visit, void *ctx,
                       char *why, size_t cap);
```

| 函数 | 做什么 | 失败时 |
|---|---|---|
| `d12v_dec_open` | 查 `DECODE_SUPPORT`（`FrameRate` 30/1、不加密、逐行），建解码器、解码器堆（`MaxDecodePictureBufferCount` = `layers`，最多 17）、`layers` 层的纹理数组（宽高按输出格式的色度下采样向上取整：NV12、P010 宽高取偶数，YUY2 宽取偶数，见 `d12v_pure_tex_size`；要求高度按 32 对齐时纹理高再向上取整；解码区域仍按码流尺寸）、两条队列、两块各 `stream_cap` 字节的缓冲；参考帧表的第 i 项是数组第 i 层的平面 0，每项的解码器堆是本会话的堆 | 返回 `D12V_DEC_UNSUPPORTED`（没有置 `SUPPORTED`）、`D12V_DEC_REF_ONLY`（要求 `REFERENCE_ONLY_ALLOCATIONS_REQUIRED`）或 `D12V_DEC_FAILED`（`d->step`、`d->hr` 写第一次失败的一步：`decode_support`、`create_decoder`、`create_decoder_heap`、`create_texture`、队列的各步、`stream_buffer`、`upload_buffer`、`upload_map`）。不论结果都以 `d12v_dec_close` 收尾 |
| `d12v_dec_frame` | 一帧：`d12v_dec_stage`、`d12v_dec_begin`、`d12v_dec_record`、`d12v_dec_end` | 返回失败的 `hr`，`d->step` 写那一步（`layer_range`、`stream_capacity`、`stream_copy`、`decode_begin`、`close_list`、`signal`、`wait` 等） |
| `d12v_dec_stage` | 码流写进上传缓冲的 `offset` 处，在复制队列上 `CopyBufferRegion` 到码流缓冲的同一偏移并等完 | 同上 |
| `d12v_dec_begin`、`d12v_dec_end` | 解码列表开始录制；关列表、执行、`Signal` 并在 CPU 上等（5 秒） | 同上 |
| `d12v_dec_record` | 录一帧：码流 `COMMON → VIDEO_DECODE_READ`，输出层两个平面 `COMMON → VIDEO_DECODE_WRITE`，其余各层 `COMMON → VIDEO_DECODE_READ`；`DecodeFrame`（帧参数按图像参数、片控制、量化矩阵的次序；不开转换）；再全部转回 `COMMON`。要在 `DecodeFrame` 前后插命令（查询、谓词）的调用方在 `d12v_dec_begin` 与本函数之间、本函数与 `d12v_dec_end` 之间录 | — |
| `d12v_dec_read` | 把一层读回成紧凑排列（`d->lay.packed_bytes` 字节：Y 平面 `d->lay.rows[0]` 行、每行 `d->lay.row_bytes[0]` 字节，其后 UV 平面） | 同上（`readback` 等） |
| `d12v_dec_crc` | 读回一层，按向量的口径算可见区 w×h 的 CRC32（`bps` 为每样本字节数） | 同上 |
| `d12v_h264_walk` | 一段 H.264 Annex B 码流逐帧回调：解析参数集与片头，按帧界收齐一帧的片，`VphDecodePicture` 填 DXVA 并更新 DPB，`VphPackPicture` 把这一帧的片排成它自己的码流；输出层取 DPB 里没有作参考的最小层号（不超过 `layers`）。回调取得的 `D12V_H264_PIC` 有 DXVA 的三种结构、片数、这一帧的码流、解码序号与输出层 | 返回 0 并在 `why` 写原因（码流解析失败、没有空闲层）；回调返回 0 时停止遍历、返回 1 |

## 9. `-venc`

十一项（`venc_h264_cqp`、`venc_h264_cbr`、`venc_hevc_cqp`、`venc_hevc_cbr`、`venc_nonref`、`venc_h264_qpmap`、`venc_hevc_qpmap`、`venc_h264_absmap`、`venc_stats_h264`、`venc_stats_hevc`、`venc_h264_ltr`），支持单独与 `-only <子测试名>` 同用（未选中的项打 `SKIP a<n> reason=not_selected`，与 `-rtp`/`-rtas`/`-rq` 的 `-only` 口径相同），配置见 [design.md](design.md) 的"`-venc`"一节。每项的明细行依次是：

| 行（`test=<项名>` 之后） | 说明 |
|---|---|
| `ENCODER_CODEC codec=<H264/HEVC> hr=0x... supported=<0/1> PROFILE_LEVEL profile=<名> hr=0x... supported=<0/1>` | 别家显卡：codec 与 profile 有没有报出 |
| 同上，另有 `reported=<0/1> expect=<on/off/none> judge=<pass/fail/check/skip>` | 本驱动的适配器：按 `-expect-h264e`、`-expect-hevce` 判 |
| `skipped area_encode=0 area_hr=0x...` | 编码区域不支持 |
| `CODEC_CONFIGURATION_SUPPORT codec=HEVC set=<k>(driver/mesa) cu=<最小>..<最大> tu=<最小>..<最大> depth=<inter>/<intra> hr=0x... supported=<0/1> flags=0x...` | HEVC：每试一组一行，第 0 组是本驱动的一组，其后是 mesa 的六组，试到第一组 `IsSupported` 为止 |
| `config codec=H264 flags=0x... direct=0 deblocking_mode=0`；`config codec=HEVC set=<k> flags=0x...` | 协商出的编码配置 |
| `ENCODER_SUPPORT1 size=<宽>x<高> rc=<CQP/CBR/ABS> level=<枚举值> hr=0x... support=0x... validation=0x... subregion_block=<n> suggested_level=<n> texture_arrays=<0/1> readable_recon=<0/1>` | 协商结果；`subregion_block` 是 `SubregionBlockPixelsSize` |
| `ENCODER_RESOURCE_REQUIREMENTS hr=0x... supported=<0/1> bitstream_align=<n> metadata_align=<n> max_metadata=<字节>` | 码流对齐与不透明元数据的大小 |
| `headers SPS+PPS bytes=<n> profile_idc= level_idc= pps_id= poc_type= log2_max_frame_num_minus4= log2_max_poc_lsb_minus4= cabac= constrained_intra= transform_8x8=` | H.264：宿主写的参数集 |
| `headers VPS+SPS+PPS bytes=<n> coded=<宽>x<高> conformance_window=<右>/<下> level_idc= cu= tu= depth= amp= sao= loop_filter_across_slices=` | HEVC：宿主写的参数集；`coded` 按 `SubregionBlockPixelsSize` 对齐 |
| `objects encoder=ok heap=ok recon=<separate_textures/texture_array> recon_flags=0x... bitstream=<字节> bytes metadata=<字节> bytes` | 对象都建成 |
| `plain_reference codec=<H264/HEVC>: the same item without a QP map, one frame`；`plain_reference bytes=<字节>` | 两项相对图在正式编码前编一帧同配置不带图的 IDR，作第一帧字节数的对照 |
| `open step=<哪一步> hr=0x...`；`encode frame=<n> step=<哪一步> hr=0x...` | 建对象或编某一帧时某一步失败 |
| `frame=<n> type=<IDR/P> ref=<0/1> ref_frame=<n> frame_num=<n> poc=<n> start=<FrameStartOffset> bytes=<字节> avg_qp=<n> subregions=<n> bSize=<n> bStartOffset=<n> error_flags=0x...` | 第 0 帧、元数据不符的帧与 `venc_nonref` 的每帧 |
| `metadata_mismatch frame=<n> error_flags=0x... bytes= subregions= bSize= bStartOffset=` | 元数据不符的帧（每项最多 5 行） |
| `metadata_mismatch frame=<n> resolved_metadata_not_written (buffer still 0xFF after ResolveEncoderOutputMetadata) bitstream_first_bytes=<12 位十六进制>` | 解析后的元数据缓冲仍是 CPU 预填的 `0xFF`；后一段是码流缓冲 `FrameStartOffset` 处的前 6 字节，是片 NAL 的起始码与 NAL 头时说明编码写了码流 |
| `encoded frames=<n> stream_bytes=<n> metadata_mismatch=<n>` | 编码小结 |
| `qpmap frame=<n> type=<IDR/P> avg_qp=<n> want=<n> bytes=<字节>` | 三项 QP 图的每帧平均 QP 与字节数 |
| `stats frame=<n> type=<IDR/P> intra=<n> inter=<n> skip=<n> me_x=<n> me_y=<n> avg_qp=<n> bytes=<字节>` | 两项统计的每帧两项计数、跳过块数、两个运动矢量均值、平均 QP 与字节数 |
| `bitrate total_bytes=<n> frames=60 seconds=2.000 actual=<bit/s> target=4000000 error=<±x.xx>% window=10% <in/out>` | CBR 两项；别家显卡上括号注明只在本驱动上判 |
| `decode_open rc=<n> size=<宽>x<高> support=0x... config=0x... tier=<n> step=<哪一步> hr=0x...` | 解码回读打不开解码会话 |
| `psnr_below_floor frame=<n> layer=<层> y= u= v= floor=<dB> avg_qp=<n> mean y=<源>/<解出> u=<源>/<解出> v=<源>/<解出> (source/decoded)` | 低于下限的帧（每项最多 5 行，两层都打印）；三个平面的平均值用来区分整体偏移与局部失真 |
| `decoded frame=<n> frame_num=<n> poc=<n> want <frame_num>/<POC>[ (non-reference)] psnr y= u= v=` | 只在 `venc_nonref`：每帧解析出的帧号与 POC 和帧计划 |
| `decoded size=<宽>x<高> layers=<n> frames=<解出>/<应有> psnr_min y=<dB>(frame <n>) u=... v=... floor=<dB/per_frame_average_qp/per_frame_average_qp_minus_3> below_floor=<n> order_mismatch=<n>` | 解码回读小结；`size` 是解码尺寸（编码宽高）；QP 图项的下限按这一帧 `AverageQP` 再放宽 3 dB |

`TEST` 行：

- `PASS`：每帧元数据相符；解出的帧数与编码帧数相同；每帧三个平面的 PSNR 都不低于下限（下限按这一项的源图样取：图样 A 按 QP 三档、图样 B 按量化噪声算，QP 图项按这一帧 `AverageQP` 再放宽 3 dB，见 [design.md](design.md) 的"判定"一节）；H.264 各项的帧号与 POC 与帧计划相同；本驱动上 CBR 两项的码率误差在 ±10% 以内；三项 QP 图的每帧 `AverageQP` 为 35（两项相对图）或 34（绝对图），两项相对图的第一帧字节数小于不带图的对照帧；两项统计的计数符合 [design.md](design.md) 的判据。
- `FAIL a<n> driver_value AverageQP differs in <n> frame(s): first frame=<n> avg_qp=<n> want=<n>`：本驱动上 QP 图的平均 QP 不符（本驱动取值）。
- `FAIL a<n> driver_value frame=0 bytes=<n> is not below the same frame without a QP map (<n>)`：本驱动上带图的第一帧不小于对照帧（本驱动取值）。
- `FAIL a<n> driver_value coding unit counts differ in <n> frame(s): first frame=<n> intra= inter= skip= me_x= me_y= want blocks=<n> ...`：本驱动上统计计数不符（本驱动取值）。
- `FAIL a<n> encoder metadata differs in <n> frame(s), first frame=<n> ...`：元数据不符（两层都判）。
- `FAIL a<n> driver_value psnr_below_floor frames=<n> first frame=<n> plane=<y/u/v> psnr=<dB> floor=<dB> avg_qp=<n> (y= u= v=)`：本驱动上解出的帧低于下限；`frames` 是低于下限的帧数，`plane` 与 `psnr` 是首个低于下限的帧里第一个低于下限的平面与读数，括号里是这一帧三个平面的读数。
- 别家显卡上低于下限：先打一行 `D12P-VID a<n> test=<名> INFO driver_specific_value psnr_below_floor frames=<n> first frame=<n> plane=... psnr=... floor=... avg_qp=... (y= u= v=)`，通用项都通过时该项打 `SKIP a<n> reason=driver_specific_value generic=pass fields=<同一段文字>`。
- `FAIL a<n> frame_num/POC differ from the plan in <n> frame(s), first ...`：帧号或 POC 与帧计划不同（两层都判）。
- `FAIL a<n> bitrate <bit/s> differs from 4000000 by <±x.xx>% (window 10%)`：只在本驱动上。
- `FAIL a<n> step=decode_parse <原因>`、`step=decode_readback <原因>`、`step=decode decoded <n> of <n> frames`、`step=write_headers ...`：探针自己的数据不成立或解码少了帧。
- `FAIL a<n> codec=<...> profile=<...> reported=<0/1> expect=<...>`：本驱动的 codec 或 profile 报没报与 `-expect-*` 不符。
- `FAIL a<n> reason=<no_hevc_configuration/encoder_support> ...`（本驱动）或 `SKIP a<n> reason=<...> ...`（别家显卡）：协商不过，写 `ValidationFlags`。
- `FAIL a<n> step=<哪一步> hr=0x...`（本驱动）或 `SKIP a<n> reason=<哪一步> hr=0x...`（别家显卡）：某一步被拒，该项停在这一步。
- `SKIP a<n> reason=codec_not_reported codec=<...> profile=<...>`：别家显卡没有报，或本驱动没有报且没给 `-expect-*`。
- `SKIP a<n> reason=qpmap_not_reported support=0x... validation=0x... codec=<H264/HEVC>`：`ENCODER_SUPPORT1` 不报 `RATE_CONTROL_DELTA_QP_AVAILABLE`，QP 图与统计五项都打这一行，不判失败。相对 QP 图两项的行写 `support=0x... validation=0x... with ENABLE_DELTA_QP, support=0x... without it, codec=<H264/HEVC>`，前一行是 `ENCODER_SUPPORT1 without ENABLE_DELTA_QP hr=0x... support=0x... validation=0x...`。
- `SKIP a<n> reason=absolute_qp_map_not_reported hr=0x... codec=<H264/HEVC>`：`venc_h264_absmap` 的 `ENCODER_RATE_CONTROL_MODE` 不报 `ABSOLUTE_QP_MAP`（明细行 `ENCODER_RATE_CONTROL_MODE mode=ABSOLUTE_QP_MAP hr=0x... supported=<0/1>`），不判失败。
- `SKIP a<n> reason=driver_specific_value codec=<H264/HEVC> AverageQP and the coding unit counts are values of this driver`：QP 图与统计五项在别家显卡上不运行（本驱动的取值，没有通用判据）。

## 10. `-vproc`

十六项，配置见 [design.md](design.md) 的"`-vproc`"一节。一项有几个配置时，配置名写成 `<项>.<后缀>`：`vproc_scale.down`、`.up`；`vproc_rotate_mirror.rot90`、`.rot180`、`.rot270`、`.flip_h`、`.flip_v`；`vproc_rect_bg.src_dst_rect`、`.background`；`vproc_alpha_blend.multi_stream`、`.plane_0.5`；`vproc_procamp.brightness`、`.contrast`；`vproc_deint_custom` 在查询 `BOB` 对照参考帧数时配置名记为 `vproc_deint_custom.bob`。每个配置的明细行依次是：

| 行（`test=<项名>` 之后） | 说明 |
|---|---|
| `config=<名> in=<格式> cs_in=<颜色空间号> out=<格式> cs_out=<颜色空间号> size=<宽>x<高>-><宽>x<高> field=<场类型> support_hr=0x... flags=0x... feature=0x... need=0x... deinterlace=0x... filter=0x... need_filter=0x... out_range=<最小宽>x<最小高>..<最大宽>x<最大高>` | `VIDEO_PROCESS_SUPPORT` 的入参与回答：`flags` 是 `SupportFlags`，`feature` 是 `FeatureSupport`，`need` 是这个配置要求的能力位，`filter` 是 `FilterSupport`，`need_filter` 是要求的滤镜位，`out_range` 是 `ScaleSupport.OutputSizeRange`；颜色空间号是 `DXGI_COLOR_SPACE_TYPE` 的值 |
| `config=<名> reference_info deinterlace=0x... hr=0x... past=<n> future=<n>` | 两项自定义去隔行：`VIDEO_PROCESS_REFERENCE_INFO` 报出的过去与将来参考帧数 |
| `config=<名> filter=<brightness/contrast> range min= max= default= multiplier= level=<级别> actual=<实际系数>` | `vproc_procamp`：`FilterRangeSupport` 的范围与换算出的实际系数 |
| `config=<名> max_input_streams hr=0x... count=<n> need=<n>` | 两路的配置：`VIDEO_PROCESS_MAX_INPUT_STREAMS` |
| `config=<名> px=<x>,<y> want=<R,G,B> got=<R,G,B> diff=<±d,±d,±d> alpha=<A>[ alpha_mismatch]`；NV12 输出时 `yuv=<x>,<y>`，三个分量是 Y、Cb、Cr | 超差的块中心，每个配置最多 3 行 |
| `config=<名> result=<matches/differs/no_block_center> compared=<n> beyond_tolerance=<n> tolerance=2` | 一个配置的比对小结 |
| `config=<名> result=not_drawn step=<哪一步> hr=0x... <读数>` | 没有画成：能力不报或某一步被拒 |
| `skipped area_process=0 area_hr=0x...`；`video_process queue step= hr=`；`copy queue step= hr=` | 视频处理区域不支持；两条队列建不成 |
| `output_index=<0/1> (<top/bottom> field) band_centers=64 match_this_field=<n> match_other_field=<n> px=4,4 got=<R,G,B> (top field 0,0,0 bottom field 255,255,255)` | `vproc_bob`：每次处理后，带中心与这一场、另一场的相符点数，以及 (4,4) 的读数 |
| `config=vproc_deint_custom OutputIndex=<0/1> row=<行> x=<列> custom=<Y> bob=<Y> orig=<Y>` | `vproc_deint_custom`：自适应与原值之差超过 `BOB` 之半的超差点（最多 6 行） |
| `config=vproc_deint_custom judged=<n> bad_custom=<n> bob_near_orig=<n> row1_custom=<8点> row1_bob=<8点>` | `vproc_deint_custom`：有效点数、超差点数、`BOB` 近原值点数与第 1 行 8 点样本 |
| `config=vproc_deint_custom_order frame=3 out0_x=<质心> px=<点数> want=62..66 out1_x=<质心> px=<点数> want=70..74` | `vproc_deint_custom_order`：第 3 帧顶场与底场输出亮块的横向质心与像素数 |

没有画成时 `step` 的取值：`process_support`（`CheckFeatureSupport` 失败或不置 `SUPPORTED`）、`process_feature`（缺能力位）、`process_filter`（缺滤镜位）、`process_deinterlace`（不报 bob）、`process_scale`（输出尺寸越出 `OutputSizeRange`）、`filter_range`（级别越出范围）、`max_input_streams`、`reference_info`（查询失败，或前十四项要求过去帧、将来帧）、`reference_array`、`barrier`、`create_video_processor`、`create_input_texture`、`input_layout`、`input_pattern`、`create_output_texture`、`output_layout`，以及队列与拷贝的各步（`reset_allocator`、`reset_list`、`close_list`、`signal`、`set_event`、`wait`、`upload_buffer`、`upload_map`、`readback_buffer`、`readback_map`）。

`TEST` 行：

- `PASS`：每个配置都画成，比过的块中心、自定义去隔行点差或亮块质心都在容差之内。
- `SKIP a<n> reason=custom_deinterlace_not_reported DeinterlaceSupport=0x...` 或 `reason=bob_deinterlace_not_reported DeinterlaceSupport=0x...`：两项自定义去隔行在 `PROCESS_SUPPORT` 不报 `CUSTOM`（或 `vproc_deint_custom` 缺 `BOB`）时两层都打。
- `FAIL a<n> config=<名> step=compare beyond_tolerance=<超差数>/<比过的数> tolerance=2 first <px/yuv> <x>,<y> want <分量> got <分量> alpha <A>`：前十二项超差（两层都判）。
- `FAIL a<n> config=<名> step=compare no block center was compared (a defect of this config)`：配置写错，一个块中心都没有比。
- `FAIL a<n> driver_value <字段与读数>`：本驱动上 `vproc_procamp`、`vproc_bob`、`vproc_deint_custom`、`vproc_deint_custom_order` 超差（各写其 `config=` / `bob` 读数）。别家显卡上同一段文字写进 `INFO driver_specific_value`，该项打 `SKIP a<n> reason=driver_specific_value generic=pass fields=<同一段文字>`。
- `FAIL a<n> step=<哪一步> hr=0x...`（本驱动）或 `SKIP a<n> reason=<哪一步> hr=0x...`（别家显卡）：能力不报或某一步被拒，取第一个没有画成的配置的原因。

## 11. `-vaux`

六项（`vaux_queue`、`vaux_wbi`、`vaux_timestamp`、`vaux_decode_stats`、`vaux_resolve`、`vaux_predication`），做法见 [design.md](design.md) 的"`-vaux`"一节。`type=` 取 `video_decode`、`video_process`、`video_encode`（取时钟校准的参考队列写 `compute`）。明细行（`test=<项名>` 之后）：

| 项 | 行 | 说明 |
|---|---|---|
| 各项 | `skipped area_decode=0 area_process=0 area_encode=0 area_hr=0x...` | 三类视频区域都不支持（这一项按 `video_area` 被拒） |
| 各项 | `type=<类> skipped area=0` | 这一类的视频区域不支持，这一类不做 |
| `vaux_queue` | `type=compute timestamp_frequency=<Hz> hr=0x...` | 参考队列（计算队列）的时间戳频率 |
| `vaux_queue` | `type=<类> empty_list=<ok/failed> wait_cpu_fence=<ok/failed> completed_before_cpu_signal=<n> timestamp_frequency=<Hz> freq_hr=0x... step=<第一次失败的一步或 none> hr=0x...` | 每类一行。`completed_before_cpu_signal` 是 CPU 给栅栏信号之前、这条队列自己的栅栏的完成值，须小于 `Wait` 之后 `Signal` 的值；`timestamp_frequency` 即开发板上要记下的各队列时间戳频率 |
| `vaux_wbi` | `OPTIONS3 hr=0x... WriteBufferImmediateSupportFlags=0x...` | 能力位：`0x10` 解码、`0x20` 视频处理、`0x40` 编码 |
| `vaux_wbi` | `type=<类> step=write_buffer_immediate_support flags=0x... lacks 0x...` | 这一类不报立即写入 |
| `vaux_wbi` | `type=<类> writes=2 values=0x<值>/default,0x<值>/marker_in;0x<值>/marker_out offset=<字节> step=<...> hr=0x...` | 两次 `WriteBufferImmediate` 的值与模式；值是 `0xD12A0000` 加类号 × `0x100` 加序号（类号 0 解码、1 处理、2 编码；序号 0～2） |
| `vaux_wbi` | `type=<类> readback=0x...,0x...,0x... mismatches=<n>` | 读回的三个双字 |
| `vaux_wbi` | `copy step=<...> hr=0x...` | 拷进回读缓冲失败 |
| 工作 | `type=<类> work=<工作的说明>`；`type=<类> work=none reason="<原因>"` | 一帧工作建成；建不成时的原因（解码会话的 `rc`、`step`、`hr`，处理器的 `step` 与读数，编码的 `ENCODER_CODEC` 回答或协商、建对象的一步）。建立期间另有 `-vproc`、`-venc` 的明细行（`config=...`、`ENCODER_SUPPORT1 ...`、`objects ...`） |
| `vaux_timestamp`、`vaux_resolve` | `type=<类> work=<frame/none> freq=<Hz> ts=<t0>,<t1> elapsed_us=<µs> calib_gpu=<n> calib_cpu=<n> refq_freq=<Hz> qpc_freq=<Hz> cpu_us=<µs>,<µs> refq_window_us=<µs>..<µs> tolerance_us=10000 <in_window/out_of_window>` | 两个时间戳、这条视频队列的校准、换到 CPU 时间轴的微秒与参考队列（计算队列）两次校准的窗 |
| `vaux_timestamp`、`vaux_resolve` | `type=<类> step=<哪一步> hr=0x...` | 某一步失败：`create_timestamp_heap`、`readback_buffer`、`resolve_buffer`、`get_timestamp_frequency`、`reference_clock_calibration`、`get_clock_calibration`、`stage`、队列的各步、`readback_map` |
| `vaux_decode_stats`、`vaux_resolve` | `segment=<段> query=<n> frame=<坏帧名/good_after> slices=<n> stream_bytes=<n> crc=0x<CRC32> <改动>` | 一种坏帧：交出的片数与码流字节数、输出的 CRC32、改动的字节（`inverted=<起>..<止>`、`slice_bytes=<n> kept=<n> table=<n>`、`inserted=<起>..<止> bytes=00 96 first_mb_in_slice=300`、`byte=<n> 0x88->0x8b slice_type=10`、`slice=<n> of <n> was <n> byte(s), kept=<n>; …`、`byte=<n> 0x01->0x00 start code of slice 1`） |
| `vaux_decode_stats`、`vaux_resolve` | `segment=<段> query=<n> frame=<good/坏帧名/good_after> Status=<n> NumMacroblocksAffected=<n> FrameRate=<分子>/<分母> BitRate=<n>`，只打印不判的坏帧行末带 ` (print only)` | 每个查询的结果 |
| `vaux_decode_stats`、`vaux_resolve` | `decode_statistics skipped -expect-h264 off` | 本驱动上给了 `-expect-h264 off`，不解码 |
| `vaux_decode_stats`、`vaux_resolve` | `profile=H264 reported=<0/1> expect=<on/off/none> judge=<pass/fail/check/skip>`（本驱动）；`profile=H264 reported=<0/1>`（别家显卡）；查询失败时 `DECODE_PROFILE_COUNT hr=0x... count=<n>` 或 `DECODE_PROFILES hr=0x...` | 解码之前查 H.264 在 `DECODE_PROFILES` 里有没有，写法与判法同 `-vdec`（第 7 节）；本驱动上给了 `-expect-h264 off` 时不查，只有上一行 |
| `vaux_timestamp`、`vaux_decode_stats` | `INFO driver_specific_value <字段与读数>` | 别家显卡上本驱动的取值不符（运行函数在项末写出）：时间戳是 `type=<类> cpu_us=<µs>,<µs> outside <µs>..<µs> +-10000`，坏帧是 `segment=<段> query=<n> <坏帧> frame Status=0 NumMacroblocksAffected=<n> want Status!=0` |
| `vaux_decode_stats`、`vaux_resolve` | `segment=<段> decoder rc=<n> step=<...> hr=0x... support=0x... config=0x...`；`segment=<段> step=<哪一步> hr=0x... queries=<n>` | 解码会话打不开；某一步失败（`create_statistics_heap`、`readback_buffer`、`resolve_buffer`、解码路径的各步） |
| `vaux_resolve` | `<timestamp/decode_statistics> queries=<n> bytes=<n> offset=<8/72> <identical_to_offset_0/differs>` | 再解析的比对 |
| `vaux_predication` | `type=<类> predicate=<0/1> op=EQUAL_ZERO expect=<skipped/performed> bytes_not_0xA5=<n> <读数>` | 读数：解码 `crc=0x... want=0x...`，处理 `block_centers=<n> beyond_tolerance=<n>`，编码 `bitstream_first_bytes=<12 位十六进制>` |
| `vaux_predication` | `type=<类> predicate=<0/1> step=<哪一步> hr=0x...` | 某一步失败：`prefill`、`stage`、队列的各步、`readback` |

`TEST` 行：

- `PASS`：各类的各步成功、读数相符；`vaux_timestamp` 在本驱动上另要两个时间戳都在窗内，`vaux_decode_stats` 在本驱动上另要截断帧的 `Status` 不为 0。
- `FAIL a<n> type=<类> step=queue_wait the value after Wait completed before the CPU signal (completed=<n> value=<n>)`：`Wait` 没有挡住队列。
- `FAIL a<n> type=<类> dword=<i> got=0x... want=0x...`：立即写入的值不符。
- `FAIL a<n> type=<类> step=timestamp_order ts=<t0>,<t1> freq=<Hz>`：后一个时间戳小于前一个。
- `FAIL a<n> driver_value type=<类> cpu_us=<µs>,<µs> outside <µs>..<µs> +-10000`：本驱动上时间戳不在窗内。
- `FAIL a<n> query=<n> good frame Status=<n> NumMacroblocksAffected=<n>`：好帧的 `Status` 不为 0。
- `FAIL a<n> driver_value query=<n> truncated frame Status=0 NumMacroblocksAffected=<n> want Status!=0`：本驱动上截断帧的 `Status` 为 0。
- `SKIP a<n> reason=driver_specific_value generic=pass fields=<字段与读数>`：别家显卡上时间戳不在窗内或截断帧的 `Status` 为 0（字段同上两条的 `driver_value` 之后），通用项都通过。
- `FAIL a<n> segment=main walk stopped: <原因>`：`vaux_decode_stats` 的码流中途解析失败或解码失败（已解的帧数不论多少）。
- `SKIP a<n> reason=profile_not_reported profile=H264`：本驱动上给了 `-expect-h264 off`；或 `DECODE_PROFILES` 里没有 H.264，且是别家显卡或本驱动上没给 `-expect-h264`。`vaux_decode_stats` 与 `vaux_resolve` 的解码统计部分不做（`vaux_resolve` 的时间戳部分仍然判，不符的 `FAIL` 高于这一条 `SKIP`）。
- `FAIL a<n> profile=H264 reported=0 expect=on`：本驱动上给了 `-expect-h264 on`，`DECODE_PROFILES` 里却没有 H.264。
- `FAIL a<n> step=decode_profiles hr=0x...`（本驱动）或 `SKIP a<n> reason=decode_profiles hr=0x...`（别家显卡）：`DECODE_PROFILE_COUNT` 或 `DECODE_PROFILES` 查询失败（不当作没有报出）。
- `FAIL a<n> step=decode_support hr=0x00000000`（本驱动）或 `SKIP a<n> reason=decode_support hr=0x00000000`（别家显卡）：H.264 已报出，某段的尺寸在 `DECODE_SUPPORT` 里却没有置 `SUPPORTED`（明细行 `segment=<段> decoder rc=<n> ...`）。
- `FAIL a<n> <timestamp/decode_statistics> offset=<8/72> byte <i> got 0x.. want 0x.. (offset 0)`：再解析的结果与偏移 0 处不同。
- `FAIL a<n> type=<类> predicate=0 work was not skipped: <n> byte(s) differ from 0xA5 (<读数>)`；`FAIL a<n> type=<类> predicate=1 work did not run normally: <读数> bytes_not_0xA5=<n>`：谓词不符。
- `FAIL a<n> step=<哪一步> hr=0x...`（本驱动）或 `SKIP a<n> reason=<哪一步> hr=0x...`（别家显卡）：某一步被拒，含 `reason=video_area`（三类视频区域都不支持）与 `reason=write_buffer_immediate_support hr=0x80004001`（`WriteBufferImmediateSupportFlags` 不含这一类，`hr` 固定写 `E_NOTIMPL`）。
- `SKIP a<n> reason=no_work (no decode, process or encode work could be set up)`：`vaux_predication` 三类都没有一帧工作。

## 12. `-vres`

五项（`vres_create`、`vres_copy`、`vres_cpu`、`vres_views`、`vres_refonly`），做法见 [design.md](design.md) 的"`-vres`"一节。配置名写成格式与尺寸：`nv12_64x64x1`、`nv12_1920x1080x1`、`nv12_320x240x3`、`p010_64x64x1`、`p010_1920x1080x1`、`p010_320x240x3`；`vres_views` 另用 `nv12_1920x1080x1`、`p010_1920x1080x1`、`nv12_320x240x3`（第 1 层），`vres_refonly` 用 `decode_nv12`、`decode_p010`、`encode_nv12`。明细行（`test=<项名>` 之后）：

| 项 | 行 | 说明 |
|---|---|---|
| `vres_create` | `config=<名> fmt=<NV12/P010> size=<宽>x<高> layers=<n> subresources=<2n> create_hr=0x... alloc=<字节> align=<字节>` | 一张纹理的建立、`GetResourceAllocationInfo` 的大小与对齐 |
| `vres_create` | `config=<名> sub=<子资源号> layer=<n> plane=<0/1> offset=<字节> row_pitch=<字节> rows=<n> row_bytes=<字节> format=<格式>` | `GetCopyableFootprints` 的足迹，每个子资源一行 |
| `vres_create` | `config=<名> subresources=<2n> layers=<n> planes=2 footprint_total=<字节>` | 一张纹理的小结；`footprint_total` 是 `GetCopyableFootprints` 写出的总字节数 |
| `vres_copy` | `config=<名> fmt=<格式> size=<宽>x<高> layers=<n> row_pitch=<字节>,<字节> rows=<n>,<n> row_bytes=<字节>,<字节> packed=<字节>` | 两个平面的足迹与紧凑排列的字节数 |
| `vres_copy` | `config=<名> layer=<n> subresources=<亮度>,<色度> mismatch=<n> first_byte=<字节>` | 一层往返拷贝的比对 |
| `vres_cpu` | `config=nv12_320x240x1 arch_hr=0x... uma=<0/1> alloc=<字节> align=<字节>` | 架构回答与分配信息 |
| `vres_cpu` | `write_hr=0x...,0x... read_hr=0x...,0x... row_pitch=<字节>,<字节> rows=<n>,<n> mismatch=<n> first_byte=<字节>` | 两个平面的写入与读回、逐字节比对 |
| `vres_views` | `config=<名> fmt=<格式> size=<宽>x<高> layer=<n> of <层数> luma=<格式> plane=0 chroma=<格式> plane=1 maxv=<255/65535>` | 两个平面视图的格式与 UNORM 的最大值 |
| `vres_views` | `config=<名> result=<matches/differs> compared=24 mismatches=<n>`，不符时另有一行 `config=<名> point=<x>,<y> component=<luma/cb/cr> got=<n> want=<n>` | 八个坐标、每个三个分量的比对 |
| `vres_refonly` | `config=<名> fmt=<格式> size=1920x1080 flags=0x... (<标志>|DENY_SHADER_RESOURCE) create_hr=0x... alloc=<字节> align=<字节>` | 参考专用纹理的建立与分配 |
| `vres_refonly` | `config=<名> INFO driver_specific_value hr=0x...` | 建不成时的读数（项末由运行函数打 `SKIP`） |

建立或某一步失败时另有 `config=<名> step=<哪一步> hr=0x...`，`step` 的取值：`create_texture`、`create_queue`、`create_copy_queue`、`create_direct_queue`、`heap`、`uav_buffer`、`readback_buffer`、`root_signature`、`pipeline_state`、`pattern`、`readback`，以及队列与拷贝的各步（`reset_allocator`、`reset_list`、`close_list`、`signal`、`set_event`、`wait`、`copy_upload_buffer`、`copy_readback_buffer`、`copy_upload_map`、`copy_readback_map`）。

`TEST` 行：

- `PASS`：每个配置都建成、足迹与判据相符、往返的字节与视图的读数都相同。
- `SKIP a<n> reason=no_video_device hr=0x...`：运行时交不出视频设备（视频开关关，或适配器不报视频能力），整个适配器的五项各一行，本驱动的适配器上也记 `SKIP`，不算失败；建不成设备另记 `reason=create_device hr=`，本驱动的适配器上判 `FAIL`（与其他组相同）。
- `FAIL a<n> config=<名> sub=<子资源号> rows=<n> row_pitch=<n> row_bytes=<n>`；`FAIL a<n> config=<名> layer=<n> plane=1 rows=<n> want half of plane 0 rows=<n>`；`FAIL a<n> config=<名> layer=<n> plane=1 row_bytes=<n> want <n> for a half width chroma plane`；`FAIL a<n> config=<名> sub=<n> offset=<n> is below sub=<n> offset=<n>`：足迹不符。
- `FAIL a<n> config=<名> layer=<n> mismatch=<n> first_byte=<字节>`：往返的字节不同。
- `FAIL a<n> config=<名> step=<哪一步> hr=0x...`（本驱动）或 `SKIP a<n> reason=<哪一步> hr=0x...`（别家显卡）：建对象、录制、执行或读回被拒，这一项停在这一步。
- `FAIL a<n> step=write_subresource plane=<0/1> hr=0x...`；`FAIL a<n> step=read_subresource plane=<0/1> hr=0x...`；`FAIL a<n> step=compare mismatch=<n> first_byte=<字节>`：自定义堆上的 CPU 读写失败或读回不同。
- `FAIL a<n> config=<名> step=compare mismatches=<n> first point=<x>,<y> component=<luma/cb/cr> got=<n> want=<n>`：平面视图的读数与图样不同。
- `SKIP a<n> reason=custom_heap heap_hr=0x...`、`reason=custom_heap create_hr=0x...`、`reason=custom_heap map_hr=0x...`、`reason=custom_heap alloc=<字节> align=<字节>`：自定义堆这一项的前提不成立。
- `SKIP a<n> reason=driver_specific_value hr=0x...`：参考专用的纹理建不成（另有一行 `INFO driver_specific_value`）。

## 13. `-vhist`

四项（`vhist_caps`、`vhist_h264`、`vhist_hevc10`、`vhist_conv`），做法见 [design.md](design.md) 的"`-vhist`"一节。解码路径复用第 8 节的公共部分；一帧的录制在本组另有一份，用 `ID3D12VideoDecodeCommandList1::DecodeFrame1` 交转换参数与直方图缓冲。全部离屏。

明细行（`test=<项名>` 之后）：

| 项 | 行 |
|---|---|
| `vhist_caps` | `DECODE_HISTOGRAM profile=<H264/HEVC10> format=<NV12/P010> size=1920x1080 hr=0x... components=0x... bins=<n> bits=<n>` |
| `vhist_caps` | `DECODE_CONVERSION_SUPPORT profile=H264 NV12->NV12 size=1920x1080 out=<宽>x<高> hr=0x... support=0x... range=<最小宽>x<最小高>..<最大宽>x<最大高> flags=0x...` |
| `vhist_caps` | `DECODE_SUPPORT profile=H264 format=NV12 size=1920x1080 hr=0x... support=0x... config=0x... tier=<n>` |
| `vhist_caps` | `skipped area_decode=0 area_hr=0x...` |
| `vhist_*` | `profile=<H264/HEVC10> reported=<0/1> expect=<on/off/none> judge=<pass/fail/check/skip>`（本驱动）；`profile=<名> reported=<0/1>`（别家显卡） |
| `vhist_h264`、`vhist_hevc10` | `DECODE_HISTOGRAM profile=<H264/HEVC10> format=<NV12/P010> size=<宽>x<高> hr=0x... components=0x... bins=<n> bits=<n>`，尺寸取这一段（320×240 与 320×256） |
| `vhist_h264`、`vhist_hevc10` | 每帧 `frame=<解码序号> layer=<层> mask=0x<掩码> totals=<Y>,<U>,<V> mismatched_bins=<n> first=<第一处不符或 none>`；`first` 的写法是 `frame=<n> layer=<n> component=<y/u/v> bin=<n> got=<n> want=<n>` |
| `vhist_h264`、`vhist_hevc10` | 段末 `segment=<段名> size=<宽>x<高> format=<NV12/P010> frames=<提交帧数> compared=<比过帧数> pass=<相同帧数> mask=0x<掩码> first_mismatch=<第一处不符或 none>[ broken=<原因>]` |
| `vhist_conv` | `DECODE_CONVERSION_SUPPORT profile=H264 NV12->NV12 size=320x240 out=160x120 hr=0x... support=0x... range=<...> flags=<...>` |
| `vhist_conv` | 每次比较 `frame=<解码序号> out=<宽>x<高> y_max=<n> y_mean=<n.nn> u_mean=<n.nn> v_mean=<n.nn> tolerance=2/0.5/2.0` |
| `vhist_conv` | 段末 `segment=<段名> size=<宽>x<高> out=<宽>x<高> frames=<n> compared=<n> pass=<n> y_max=<n> y_mean=<n.nn> uv_mean=<n.nn> first_mismatch=<第一处不符或 none>[ broken=<原因>]` |
| `vhist_*` | `segment=<段名> size=<宽>x<高> support=0x... config=0x... tier=<n> step=<哪一步> hr=0x...`：打开解码会话时某一步失败 |
| `vhist_*` | `segment=<段名> skip=<decode_support/reference_only_required> size=<宽>x<高> support=0x... config=0x... tier=<n>`：这一段的尺寸不受支持，或要求参考专用的分配 |
| `vhist_*` | `segment=<段名> step=<哪一步> hr=0x...`：解码或读回时某一步失败 |

`step` 的取值是第 8 节的一组，另有本组的 `hist_buffer`、`hist_readback_buffer`、`hist_readback`、`hist_readback_map`、`decode_list1`、`create_output_texture` 与 `conv_readback`。

`TEST` 行：

- `PASS`：能力读数相符；两段每帧的 Y、U、V 直方图逐箱相等；转换每次比较都在三个容差之内（亮度最大差 2、平均差 0.5、色度平均差 2），且至少比较过一帧。
- `FAIL a<n> DECODE_HISTOGRAM profile=<H264/HEVC10> hr=0x...`、`FAIL a<n> DECODE_CONVERSION_SUPPORT profile=H264 hr=0x...`、`FAIL a<n> DECODE_SUPPORT hr=0x...`：查询失败且不是表示"不支持"的错误码。
- `FAIL a<n> driver_value DECODE_HISTOGRAM profile=<名> components=0x.../.../... want=0x7/256/32`：`vhist_caps` 的能力读数不符。
- `FAIL a<n> driver_value DECODE_CONVERSION_SUPPORT profile=H264 support=0x... range=<...> flags=<...> want=0x1 2x2..1920x1080 0x2`；`FAIL a<n> driver_value DECODE_SUPPORT config=0x... want bit 0x2`：`vhist_caps` 的转换与配置位不符。
- `FAIL a<n> DECODE_HISTOGRAM profile=<H264/HEVC10> components=0x0 want bit 0x7`：本驱动不报直方图。
- `FAIL a<n> driver_value DECODE_HISTOGRAM profile=<名> bins=<n> want=256 (the probe reads 256 bins)`：分箱数不是 256。
- `FAIL a<n> DECODE_CONVERSION_SUPPORT profile=H264 support=0x... want bit 0x1`：本驱动不报转换。
- `FAIL a<n> driver_value DECODE_CONVERSION_SUPPORT out=<宽>x<高> outside range=<...>`：这一段的输出尺寸在本驱动报的范围之外。
- `FAIL a<n> driver_value segment=<段名> pass=<相同帧数>/<比过帧数> first <第一处不符>`：直方图有分箱不同，或转换超差。
- `FAIL a<n> segment=<段名> no frame was compared`：转换一帧都没有比。
- `FAIL a<n> segment=<段名> <原因>`：探针自己的数据不成立（`broken=` 之后的文字，例如读回缓冲的分配失败、码流遍历中途停止）。
- `FAIL a<n> step=<decode_support/reference_only_required> segment=<段名> size=<宽>x<高> support=0x... config=0x...`：本驱动上这一段的尺寸不受支持。
- `FAIL a<n> step=<哪一步> hr=0x...`（本驱动）或 `SKIP a<n> reason=<哪一步> hr=0x...`（别家显卡）：某一步被拒，这一项停在这一步。
- `SKIP a<n> reason=driver_specific_value generic=pass fields=<字段与读数>`：别家显卡上能力读数、直方图逐箱或转换差值与本驱动不同，通用项都通过。
- `SKIP a<n> reason=hist_not_reported profile=<H264/HEVC10> components=<掩码>`：别家显卡不报直方图的分量。
- `SKIP a<n> reason=conv_not_reported profile=H264 out=<宽>x<高>`：别家显卡不报解码时转换。
- `SKIP a<n> reason=profile_not_reported profile=<名>`：别家显卡没有报这个 profile，或本驱动没有报且没给 `-expect-*`；本驱动给了 `-expect-h264 off` 时 `vhist_h264` 与 `vhist_conv` 打这一条，`-expect-hevc off` 时 `vhist_hevc10` 打这一条。
- `SKIP a<n> reason=decode_area hr=0x...`（别家显卡）或 `FAIL a<n> step=decode_area hr=0x...`（本驱动）：解码区域不支持。

## 14. `-vdeclegacy`

二十九项（`vleg_profiles`、九次运行的九项、VP8 十八段各一项、`vleg_counters`）。项名是 `vleg_` 加运行名或段名；运行名取解码探针的运行表（`vleg_mpeg2-matrixbench-both` 与 `vleg_mpeg1-zelda-both` 各用 `mpeg2-matrixbench` 与 `mpeg1-zelda` 的码流，profile 是 `MPEG1_AND_MPEG2`；`vleg_mpeg1-japad` 的 profile 也是 `MPEG1_AND_MPEG2`；`vleg_mpeg1-zelda` 使用 MPEG-1 的 profile，在本驱动上记为 `SKIP reason=profile_not_reported`）。做法见 [design.md](design.md) 的"`-vdec`"一节（公共解码路径）与 [vdecprobe 的测试](../vdecprobe/testing.md)。

MPEG-2 与 MPEG-4 Part 2 的图像参数由解码探针的公共宿主按 D3D11 一路的写法填出（MPEG-2 的去块输出号为 0，MPEG-4 为当前表面号）。D3D12 运行时在 `DecodeFrame` 里把去块输出号不是 `0xFFFF`、或去块与后处理位置位的图像参数判为要求后处理，不把这一帧交给驱动，关命令表返回 `E_INVALIDARG`。本组在交出之前按 D3D11On12 改写同一结构的做法改写这几项：去块输出号写 `0xFFFF`，清 `bPicDeblocked` 的 `0x2C` 三位与 `bPicOBMC`、`bPicBinPB`（MPEG-2），清 `unPicPostProc`（MPEG-4）[参考: ext-src/D3D12TranslationLayer/src/VideoDecode.cpp:697-728]。驱动不读这几项，解出的结果不变。运行时的规则见[旧格式与 JPEG 解码的设计](../../d3d12-video/legacy/design.md)的"运行时对图像参数中后处理项的核对"。

VP8 的奇数尺寸码流（`vp8-own-006`、`014`，175×143）：输出纹理按 NV12 的 2×2 下采样把宽高向上取偶数（`d12v_dec_open`），解码器、解码器堆与读回比对仍按码流尺寸。

明细行（`test=<项名>` 之后）：

| 行 | 说明 |
|---|---|
| `VIDEO_STATE <read/unreadable> version=<n> LegNode=<n> JpgNode=<n>; node metadata <read/unreadable> leg_node=<n> jpg_node=<n> type_st=0x...` | `vleg_profiles` 一行：Escape 0xE08 读到的版本与两段的节点序、节点元数据里查到的两个节点序 |
| `VIDEO_STATE unreadable: Escape 0xE08 nt=0x... status=0x... bytes=<n> (a version 5 or later answer of at most 1400 byte(s) is needed)` | 0xE08 读不到（不是本驱动，或驱动回的版本早于 5）；此时作业计数不判 |
| `profile=<名> reported=<0/1> expect=<1/0/none>` | 六个旧格式 profile 各一行；`expect` 只在本驱动且节点元数据可读时按节点给，其余写 `none` |
| `profile=<名> reported=<0/1> node=<n>` | 各运行开头一行：这一行的 profile 报没报、`VDPU121` 的节点序 |
| `segment=<运行名> picture=<n> type=<I/P/B> structure=<n> second=<n> surface=<n> forward=0x... backward=0x... slices=<n> bytes=<n>` | MPEG-1/2 每幅提交的图像一行（`structure` 1 顶场、2 底场、3 帧图） |
| `segment=<运行名> picture=<n> frame=<n> surface=<n> crc 0x... expected 0x... (<bit-exact/differs>); <n> of <n> block(s) beyond the tolerance (2 per sample); worst block <平面> (<列>,<行>): sum <n> expected <n> over <n> sample(s)` | 完成一帧的图像读回后的比对（`VlmCheckText` 原文）：CRC32、是否逐位相同、超差块数与最差的一块 |
| `segment=<运行名> picture=<n> first field: no output compared` | 场对的第一场（不完成一帧） |
| `segment=<运行名> picture=<n> type=<I/P/B> skipped: no forward reference in an open GOP` | MPEG-1/2 里不封闭 GOP 开头没有前向参考的 B，不提交 |
| `segment=<运行名> vop=<n> type=<I/P/B> surface=<n> forward=0x... backward=0x... trb=<n> trd=<n> bytes=<n>` | MPEG-4 每个编码的 VOP 一行 |
| `segment=<运行名> vop=<n> type=<...> not-coded VOP: output frame <n> is the forward reference (the driver copies that buffer)` | MPEG-4 的 N-VOP（也提交，不起作业） |
| `segment=<运行名> vop=<n> type=<...> B-VOP skipped: no two references or the TRB/TRD order does not hold` | MPEG-4 里不提交的 B-VOP |
| `segment=<运行名> vop=<n> frame=<n> surface=<n> crc 0x... expected 0x... (...)` | MPEG-4 完成一帧（含 N-VOP）的比对，写法同 MPEG-1/2 |
| `segment=<段名> frame=<n> layer=<n> md5 <32 位十六进制> expected <32 位十六进制>` | VP8 每个显示帧 |
| `segment=<段名> frame=<n> hidden frame submitted to layer <n>; output not compared` | VP8 的隐藏帧 |
| `segment=<段名> size=<宽>x<高> format=NV12 tex_height=<n> frames=<n> compared=<n> pass=<n> first_mismatch=<...>` | 每次运行、每段 VP8 末尾一行（与 `-vdec` 同形） |
| `counters=Leg version=<n> LegDone <a>-><b> LegFail <a>-><b> LegTimeout <a>-><b> jobs=<n>` | `vleg_counters`：VDPU121 一段的前后读数与提交的作业数 |

`TEST` 行：

- `PASS`：各段的输出都在参照的容差之内（VP8 的显示帧 MD5 全部相同），profile 报没报与节点相符，作业计数的增量足够、`LegFail` 与 `LegTimeout` 不变；别家显卡上这些 profile 一个也没报时 `vleg_profiles` 打 `SKIP`，报出的不判报没报。
- `FAIL a<n> driver_value profile=<名> reported=<0/1> want=<0/1> (the VDPU121 node is <n>)`：本驱动上 profile 报没报与节点不符。
- `FAIL a<n> driver_value LegDone <a>-><b> (<n> job(s) submitted), LegFail <a>-><b>, LegTimeout <a>-><b>`：`vleg_counters` 的增量不够或 `LegFail`、`LegTimeout` 动了。
- `FAIL a<n> segment=<段名> <第一处不符>`：解出的帧与参照不同（MPEG 写 `picture=`/`vop=` 与 `VlmCheckText` 的读数，VP8 写 `frame= md5= want=`）。
- `FAIL a<n> step=<decode_support/reference_only_required> segment=<段名> size=<宽>x<高> support=0x... config=0x... tier=<n>`：本驱动上这一段的尺寸不受支持（别家显卡上只跳过这一段）。
- `FAIL a<n> step=<哪一步> hr=0x...`（本驱动）或 `SKIP a<n> reason=<哪一步> hr=0x...`（别家显卡）：建对象、提交、执行或读回被拒（步名与 `-vdec` 相同）。
- `SKIP a<n> reason=profile_not_reported profile=<名>`：这一行的 profile 没有报出。
- `SKIP a<n> reason=no_vdpu121_node`：节点元数据里没有 `VDPU121`（`VideoLegacy` 关着或单元没有起来），各项不解。
- `SKIP a<n> reason=node_metadata_unreadable`：节点元数据查不到，无从定期望。
- `SKIP a<n> reason=video_state_unreadable`（`vleg_counters`）：0xE08 读不到，作业计数不判。
- `SKIP a<n> reason=kmt_adapter hr=0x...`：本适配器的 KMT 句柄开不成。

## 15. `-vdecjpeg`

十四项（`vjpg_profiles`、十张内置图各一项、`vjpg_testorig-jpeg420`、`vjpg_ticket267-yuy2`、`vjpg_counters`）。项名是 `vjpg_` 加图名；十张图的 profile 按图的采样取 MJPEG 的 4:2:0、4:2:2、4:4:4（单分量按 4:2:0），另两项分别固定用 `JPEG_VLD_420` 与 `MJPEG_VLD_422`（后者输出 YUY2）。做法见 [design.md](design.md) 的"`-vdec`"一节与 [vdecprobe 的测试](../vdecprobe/testing.md)。

明细行（`test=<项名>` 之后）：

| 行 | 说明 |
|---|---|
| `VIDEO_STATE <read/unreadable> version=<n> JpgNode=<n>; node metadata <read/unreadable> jpg_node=<n> type_st=0x...` | `vjpg_profiles` 一行 |
| `VIDEO_STATE unreadable: Escape 0xE08 nt=0x... status=0x... bytes=<n> (...)` | 0xE08 读不到；此时作业计数不判 |
| `profile=<名> reported=<0/1> expect=<1/0/none>` | 六个 JPEG profile 各一行 |
| `profile=<名> reported=<0/1> node=<n>` | 每张图开头一行 |
| `image=<图名> size=<宽>x<高> sampling=<4:2:0/4:2:2/4:4:4/gray/other> profile=<名> output=<NV12/YUY2>` | 每张图一行；单分量的图末尾另有 `(one component)` |
| `image=<图名> psnr y <dB> dB, chroma <dB> dB (WIC chroma <宽>x<高> averaged to 4:2:0) against WIC planar Y/Cb/Cr` | 三份量的图对 WIC 的 PSNR（色度取平均与取左上两法里较高的一法） |
| `image=<图名> psnr y <dB> dB against WIC (8bppGray); chroma bytes not 0x80: <n>[ (YUY2, chroma not checked)]` | 单分量的图：亮度的 PSNR 与色度不是 `0x80` 的字节数。WIC 对单分量的图只给亮度参照，不比色度的 PSNR；YUY2 输出没有独立的色度平面，只判亮度 |
| `segment=<图名> size=<宽>x<高> format=<NV12/YUY2> tex_height=<n> frames=<n> compared=<n> pass=<n> first_mismatch=<...>` | 每张图末尾一行（与 `-vdec` 同形；`size` 是解码器与纹理的尺寸，NV12 时宽高按 2 对齐） |
| `counters=Jpg version=<n> JpgDone <a>-><b> JpgFail <a>-><b> JpgTimeout <a>-><b> jobs=<n>` | `vjpg_counters`：rkjpegd 一段的前后读数与图数 |

`TEST` 行：

- `PASS`：各图的亮度与色度 PSNR 都不低于 40 dB（单分量的图另核色度全为 `0x80`），profile 报没报与节点相符，`JpgDone` 的增量等于图数、`JpgFail` 与 `JpgTimeout` 不变；别家显卡上没有这些 profile 时 `vjpg_profiles` 打 `SKIP`。
- `FAIL a<n> driver_value profile=<名> reported=<0/1> want=<0/1> (the RKJPEGD node is <n>)`：本驱动上 profile 报没报与节点不符。
- `FAIL a<n> driver_value JpgDone <a>-><b> (<n> job(s) submitted), JpgFail <a>-><b>, JpgTimeout <a>-><b>`：`vjpg_counters` 的增量不等于图数或 `JpgFail`、`JpgTimeout` 动了。
- `FAIL a<n> segment=<图名> image=<图名> <读数>`：PSNR 低于下限或色度不是 `0x80`（读数见上一节的 `psnr y ...` 行）。
- `FAIL a<n> image=<图名> <原因>`：探针自己的参照不成立（JPEG 标记走读失败、WIC 解不出、WIC 的尺寸与 SOF 不同）。
- `FAIL a<n> step=<decode_support/reference_only_required> segment=<图名> size=<宽>x<高> support=0x... config=0x... tier=<n>`：本驱动上这张图的尺寸或输出格式不受支持。
- `FAIL a<n> step=<哪一步> hr=0x...`（本驱动）或 `SKIP a<n> reason=<哪一步> hr=0x...`（别家显卡）：建对象、提交、执行或读回被拒（步名与 `-vdec` 相同）。
- `SKIP a<n> reason=profile_not_reported profile=<名>`、`reason=no_rkjpegd_node`、`reason=node_metadata_unreadable`、`reason=video_state_unreadable`、`reason=kmt_adapter hr=0x...`：与第 14 节同名。

## 16. `-via d3d12`

一段磁盘上的一致性码流经 D3D12 视频解码，写一行 `CONF`。用法、互斥、结论与原因串写在[一致性码流测试的接口](../conformance/reference.md)的「`-via d3d12` 的用法」，后端的写法见[一致性码流测试的设计](../conformance/design.md)的「D3D12 后端」与本模块[设计](design.md)的「一致性码流经 D3D12 解码」。本程序特有的行：

```
INFO <段名>: via d3d12 adapter "<说明>" luid=0x<高>:0x<低> this-driver=<0|1>
D12P-VID a<n> test=vconf device fl=<11_0|1_0_core> hr_11_0=0x… hr_1_0_core=0x… removed=0x… qi_video_device=0x… area_hr=0x… decode=<0|1> process=<0|1> encode=<0|1>
INFO <段名>: sub <k> frames <首>-<末>: <profile> <NV12|P010> decoder <宽>x<高> texture <宽>x<高>x<层数> flags=0x<ConfigurationFlags> tier=<DecodeTier> stream_cap=<字节>
TEST <段名>-init|<段名>-<输出序号>|<段名>-whole PASS|FAIL|SKIP <原因>
CONF <段名> codec=<格式> result=<结论> frames=<输出>/<期望> first_bad=<序号> md5=<算得>/<期望> reason=<原因>
RESULT pass=<n> fail=<n> exit=<0|1> skip=<n>
```

- `a<n>` 与 `D12P-ADAPTER` 行的序号相同；`this-driver` 与 `-vdec` 的 `own` 是同一个判别。
- `TEST` 行由共用帧循环写：建段或建对象被拒写 `<段名>-init`（能力之外 `SKIP`，其余 `FAIL`），逐帧不符写 `<段名>-<输出序号>` 的 `FAIL`（前 8 行），整段不符而逐帧都过时补 `<段名>-whole` 的 `FAIL`；退出码随之为 1。
