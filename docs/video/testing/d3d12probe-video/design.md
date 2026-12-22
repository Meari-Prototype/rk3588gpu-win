# D3D12 视频探针的设计

本文件写视频组的框架、判定的两层、各组的做法与设计选择。用法见 [README.md](README.md)，输出各行的格式见 [reference.md](reference.md)。

## 框架

### 目标适配器与设备

- 目标是 DXGI 枚举到的全部硬件适配器（软件适配器不是目标；WARP 没有视频）。给了 `-Luid` 时只取 LUID 相同的那一个；一个目标都没有时向标准错误写一行原因，记一次失败。
- 每个适配器先写一行 `adapter`：说明、厂商号、适配器类型位与"是不是本驱动的适配器"的判别结果、五个 `-expect-*` 的取值。
- 每个适配器建一次设备：先按 `11_0`，建不成再按 `1_0_CORE`。建成的设备先查 `GetDeviceRemovedReason`，不是 `S_OK` 时按建设备失败处理（运行时对同一适配器只保留一台设备，旧设备没有销毁时交回的设备已被移除）。建成后 QI `ID3D12VideoDevice`，再查一次 `FEATURE_AREA_SUPPORT`（`NodeIndex` 0），供各项判断"这一类视频区域支持不支持"。这一步写一行 `device`（功能等级、两次建设备的 `hr`、新设备的移除原因、QI 的 `hr` 与区域支持的三类）。
- 建不成设备时这个适配器上每项一行：本驱动的适配器上判 `FAIL step=create_device`，别家显卡上打 `SKIP reason=create_device`。取不到 `ID3D12VideoDevice` 时同样每项一行：本驱动的适配器上判 `FAIL step=no_video_device hr=...`，别家显卡上打 `SKIP reason=no_video_device hr=...`。

### 运行函数

写法照图形组的运行函数：

1. 每项开始前查 `GetDeviceRemovedReason`。设备已被移除时写一行 `D12P-DEV a<n> device removed by <上一项> reason=...`；上一项有栅栏等待超时时写一行 `D12P-DEV a<n> device recreated after <上一项>: fence wait timed out at step=<一步>`。这两种情况与上一次没有换成设备时，释放旧设备，按同一适配器重建设备与视频接口，这一项仍然运行；重建不成时这一项判 `FAIL`，下一项开始前再试一次，每一项都有 `TEST` 行。
2. 子测试只经上下文记下结论（通用项不符、某一步被拒、本驱动的取值不符、前提不成立），不自己打 `TEST` 行。
3. 每项结束时查设备：被移除时这一项判 `FAIL`（原因写移除码）；否则按记下的结论打一行 `TEST`。

### 判定的两层

| 层 | 在哪里判 | 不符时 |
|---|---|---|
| 通用项：D3D12 接口的规则给出的结果，对任何显卡都成立 | 所有目标适配器 | `FAIL`，原因写哪一步、`hr` 与读数 |
| 通用项里的"建对象或某一步被拒"（`E_NOTIMPL`、`E_INVALIDARG` 等） | 所有目标适配器 | 本驱动的适配器上 `FAIL step=<哪一步> hr=...`；别家显卡上 `SKIP reason=<哪一步> hr=...` |
| 本驱动的取值 | 只在本驱动的适配器上判 | 本驱动的适配器上 `FAIL driver_value <字段与读数>`；别家显卡上写一行 `INFO driver_specific_value <字段与读数>`，通用项都通过时打 `SKIP reason=driver_specific_value generic=pass fields=...`；字段与读数装不下时末尾带 ` ...(truncated)` |

- 结论的轻重：`FAIL` 高于 `SKIP`，`SKIP` 高于 `PASS`；同一级只记第一条原因。
- 栅栏等待超时（CPU 等一次执行超过 5 秒）不是"被拒"：两层都判 `FAIL`，原因写超时的一步与 `hr=0x80070102`（`HRESULT_FROM_WIN32(WAIT_TIMEOUT)`）。超时后 GPU 可能仍在用这一项的对象，设备记为须重建：这一项不再在这台设备上运行其余的配置或类别，运行函数在下一项前换设备。
- 本驱动的适配器：规则取图形探针共用的选法（`mesa\tests\common\adapterpick.h`）。适配器类型查询成功时，间接显示设备与不支持渲染的适配器不算；再要求说明里含 `RK3588`（不分大小写）且厂商号是 `0x50434b52`。开发板上虚拟显示器的适配器说明与厂商号与 GPU 相同，只靠类型位排除。
- `-expect-*` 只在本驱动的适配器上起作用，按下表判一种格式"报没报"：

  | 报没报 | `on` | `off` | 没给 |
  |---|---|---|---|
  | 报出 | 通过 | 失败 | 仍然核这一格式的各项 |
  | 没报出 | 失败 | 通过 | 无从核对，不判 |

### 公共函数

供各视频组共用：

- 视频队列与命令列表（`D12V_QUEUE`）：一条队列、一个分配器、一张命令列表、一个栅栏与一个事件。命令列表经 `ID3D12Device4::CreateCommandList1` 建成关闭状态（照 mesa d3d12 驱动建编码列表的写法），每次录制前复位分配器与列表；执行后 `Signal` 并在 CPU 上等待，上限 5 秒。列表接口按类型取：直接与复制用 `ID3D12GraphicsCommandList`，解码用 `ID3D12VideoDecodeCommandList`，处理用 `ID3D12VideoProcessCommandList1`，编码用 `ID3D12VideoEncodeCommandList2`。各步的返回值记下第一次失败的一步与 `hr`。
- 视频纹理（`D12V_TEX`）：默认堆上的二维纹理，一级 mip，初始状态 `COMMON`。平面格式（NV12、P010）每层两个平面，子资源号 = 层 + 平面 × 层数。上传须经复制队列，读回可经直接队列或复制队列，CPU 一侧用紧凑排列：各平面依次排列，每平面 `NumRows` 行、每行 `RowSizeInBytes` 字节（取自 `GetCopyableFootprints`），行间无填充。拷贝时纹理由 `COMMON` 隐式提升到 `COPY_DEST` 或 `COPY_SOURCE`（D3D12 的隐式提升对任何纹理都允许这两种拷贝状态）。执行完毕后的衰减规则：在复制队列上访问过的资源一律衰减回 `COMMON`；在直接队列上，提升到只读的 `COPY_SOURCE` 衰减回 `COMMON`，提升到写状态 `COPY_DEST` 的纹理（不带 `SIMULTANEOUS_ACCESS`）不衰减。因此此后要在视频列表上按 `COMMON` 转换的纹理，上传经复制队列：`-venc` 的输入纹理、`-vproc` 的输入与输出纹理、`-vaux` 预填 `0xA5` 的解码输出层都这样做，上传函数给了别的队列时按探针自身的错误处理（向标准错误写一行，计入 `fail`）；读回可以经直接队列（解码路径，提升到只读的 `COPY_SOURCE`，执行完衰减）或复制队列（`-vproc`）。

### `-vpure`

纯逻辑放在 `d3d12probe_vpure.h`：不调系统接口、不分配内存、不写输出，视频组与 `-vpure` 调用同一份函数。`-vpure` 的每一项按固定输入调用一个函数，读数与第一处不符写进一行 `D12P-VPURE`，再打一行 `TEST`。

## `-vcaps`

只调 `ID3D12VideoDevice::CheckFeatureSupport` 与 `QueryInterface`，另建一张视频编码命令列表；不建解码器、处理器与编码器，不提交工作。能力号用 API 的 `D3D12_FEATURE_VIDEO_*`，明细行写 API 的名字（与 DDI 能力号的对照见 [reference.md](reference.md)）。

### `vcaps_device`

- QI `ID3D12VideoDevice`、`1`、`2`、`3` 与 `ID3D12VideoDevice4`，打印每个 `hr`。
- 编码区域支持时，经 `ID3D12Device4::CreateCommandList1` 建一张 `VIDEO_ENCODE` 列表、接口取 `ID3D12VideoEncodeCommandList2`，再 QI `ID3D12VideoEncodeCommandList4`，打印 `hr`。mesa d3d12 驱动的编码器照这个写法建两张列表，取到 4 时走 `EncodeFrame1` [参考: mesa\src\mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_enc.cpp:2450-2475]。
- 通用：`ID3D12VideoDevice` 取得；建编码列表被拒按"某一步被拒"判。
- 本驱动：`1`～`3` 都取得（mesa d3d12 驱动的编码能力查询要 `ID3D12VideoDevice3`）。`ID3D12VideoDevice4` 与编码列表 4 只打印。

### `vcaps_area`

- `FEATURE_AREA_SUPPORT`（`NodeIndex` 0）。
- 通用：查询返回 `S_OK`。
- 本驱动：解码一类为真；`-expect-h264e` 与 `-expect-hevce` 任一为 `on` 时编码一类为真，两个都给了 `off` 时为假，其余情况不判。视频处理一类只打印。

### `vcaps_decode`

- 解码区域不支持时，本驱动的适配器上判 `FAIL step=decode_area hr=0x...`，别家显卡上打 `SKIP reason=decode_area hr=0x...`（`hr` 是区域查询的返回值）。
- `DECODE_PROFILE_COUNT` 与 `DECODE_PROFILES`，每个 profile 按 SDK 的 `D3D12_VIDEO_DECODE_PROFILE_*` 打名字，无法识别的打 GUID 原文。
- 每个 profile 查 `DECODE_FORMAT_COUNT` 与 `DECODE_FORMATS`；每个格式在 1920×1080 查 `DECODE_SUPPORT`（AV1 的 profile 另在 64×64 查一次；`FrameRate` 30/1、`BitRate` 0、`InterlaceType` NONE、不加密），打印 `SupportFlags`、`ConfigurationFlags`、`DecodeTier`；再查 `DECODER_HEAP_SIZE1`（1920×1080、`MaxDecodePictureBufferCount` 17、30/1）。
- 通用：每个列出的 profile 至少一个格式；每个列出的格式 `DECODE_SUPPORT` 返回 `S_OK`、`SupportFlags` 含 `SUPPORTED`、`DecodeTier` 不为 0；堆大小查询返回 `S_OK`。
- 本驱动：
  - profile 与格式与解码计划相同（十八个 profile、二十一个 profile/格式对：H.264 → NV12，HEVC Main → NV12，HEVC Main10 → P010，VP9 profile 0 → NV12，VP9 profile 2 → P010，AV1 profile 0 → NV12 与 P010；MPEG-2、MPEG-1（DXVA 的 MPEG1_VLD）、MPEG-2 and 1、MPEG-4 Part 2 Simple 与 Advanced Simple、VP8 → NV12；MJPEG 与 JPEG 的 4:2:0、4:4:4 → NV12，4:2:2 → NV12 与 YUY2；见 [旧格式与 JPEG 解码的设计](../../d3d12-video/legacy/design.md) 与 [D3D11 视频能力](../../d3d11-video/caps/reference.md) 第 1 节）。H.264、HEVC、AV1 按 `-expect-*` 判报没报；没有开关的格式按所在视频单元推，规则同驱动的 profile 计划：VP9 两行在节点元数据有 `VDPU381`、且 Escape 0xE08 读到的 `VideoEnable` 与 `Running` 都为 1 时应报，旧格式除 MPEG-1 外的五行在有 `VDPU121` 时应报，MPEG-1 在本驱动上始终不应报告（D3D12 未定义它），JPEG 六行在有 `RKJPEGD` 时应报；节点元数据或 0xE08 读不到时三种单元都不判（驱动对每个格式都先要求 0xE08 的读数被认）。计划外的 profile/格式对一个都不报。
  - 计划内的每一对：`DecodeTier` 为 1；`ConfigurationFlags` 不含 `REFERENCE_ONLY_ALLOCATIONS_REQUIRED`；堆大小 L0 大于 0、L1 为 0。
  - 解码后处理两项（`DECODE_CONVERSION_SUPPORT` 与 `DECODE_HISTOGRAM`）查的都是 H.264，期待跟随本适配器 H.264 解码是否可用。"可用"与解码计划 H.264/NV12 一行用同一个判定：给了 `-expect-h264` 时按开关（`on` 为可用、`off` 为不可用）；没给时按这一行报没报（`reported=1` 为可用）。判定写在明细行 `DECODE_POST profile=H264 available=<0/1> reported=<0/1> expect=<on/off/none>`。
  - H.264 可用时：H.264 1920×1080 NV12 → NV12（两侧 BT.709 有限范围）的 `DECODE_CONVERSION_SUPPORT` 回答支持：`SupportFlags` 1、`ScaleSupport.OutputSizeRange` 2×2～1920×1080、`Flags` 0x2（只收偶数尺寸）；H.264 NV12 1920×1080 的 `DECODE_HISTOGRAM` 回答分量 0x7、256 个分箱、32 位计数。
  - H.264 不可用时（例如关了 `VideoEnable` 的配置，驱动不报 H.264）：`DECODE_HISTOGRAM` 的 `Components` 为 0（`BinCount` 与 `CounterBitDepth` 不判），`DECODE_CONVERSION_SUPPORT` 的 `SupportFlags` 不含 `SUPPORTED`。依据：`ID3D12VideoDevice::CheckFeatureSupport` 只在数据类型不认识或大小不符时返回 `E_INVALIDARG`，其余返回 `S_OK` [参考: ext-src\ms-sdk-api-d3d12video\sdk-api-src\content\d3d12video\nf-d3d12video-id3d12videodevice-checkfeaturesupport.md 的 Returns 一节]；两项"不支持"的写法是分量 `D3D12_VIDEO_DECODE_HISTOGRAM_COMPONENT_FLAG_NONE`（0）与 `D3D12_VIDEO_DECODE_CONVERSION_SUPPORT_FLAG_NONE`（"isn't supported"）[SDK: um\d3d12video.h:1027、1053] [参考: 同目录 ne-d3d12video-d3d12_video_decode_conversion_support_flags.md:46-48]。说明页没有逐字写出"profile 不支持时置 0"，按上述返回值约定推断 [推断]。驱动的回答与此一致：返回 `S_OK`、出参全 0，并写一行原因。返回表示"不支持"的错误码同样不判失败。
  - 输出为 `B8G8R8A8_UNORM` 的组合回答不支持（`SupportFlags` 0），因为解码原生输出只有 NV12 与 P010。`DECODE_SUPPORT` 的 `ConfigurationFlags` 读数为 0x3，其中 0x2 是 `POST_PROCESSING_SUPPORTED`，由 `-vhist` 的 `vhist_caps` 判。
  - 解码转换与解码直方图两项的通用判定与 `vcaps_misc` 相同：返回 `S_OK` 或表示"不支持"的错误码（`E_INVALIDARG`、`E_NOTIMPL`、`DXGI_ERROR_UNSUPPORTED`），其它失败的 `hr` 判 `FAIL`。
  - 别家显卡报的计划外 profile 只记个数与名字，不逐项核本驱动的取值。名字只写在明细行 `unplanned count=<n> pairs=<名单>`，不符字段只写 `unplanned=<n> want=0`，以免长名单挤掉其后的字段。名单装不下时截断；每个计划外的一对在记数处另打一行 `unplanned profile=<名字或 GUID> format=<格式号>`，截断后仍能逐对读出。
  - 报出的一对按计划的下标记下，记号数组的长度取计划的行数；格式按原值与计划比，计划表里没有 `DXGI_FORMAT_UNKNOWN` 的行，驱动报 `DXGI_FORMAT_UNKNOWN` 时记为计划外。

### `vcaps_process`

- 视频处理区域不支持时，本驱动的适配器上判 `FAIL step=process_area hr=0x...`，别家显卡上打 `SKIP reason=process_area hr=0x...`（`hr` 是区域查询的返回值）。
- `PROCESS_SUPPORT` 六组，1920×1080、帧率 30/1、逐行、非立体：NV12 → B8G8R8A8，NV12 → NV12，P010 → B8G8R8A8，YUY2 → B8G8R8A8，AYUV → B8G8R8A8，B8G8R8A8 → NV12。YUV 格式的颜色空间取 BT.709 有限范围（`YCBCR_STUDIO_G22_LEFT_P709`），RGB 格式取 BT.709 全幅（`RGB_FULL_G22_NONE_P709`）。
- `PROCESS_MAX_INPUT_STREAMS`；`PROCESS_REFERENCE_INFO`（去隔行 BOB，不开滤镜与特性，入参照 mesa d3d12 驱动建处理器前的查询 [参考: mesa\src\mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_proc.cpp:623-644]）；`PROCESSOR_SIZE1`（一路 NV12 1920×1080 → B8G8R8A8）。
- 通用：六组查询返回 `S_OK`；NV12 → B8G8R8A8 一组 `SUPPORTED`；最大输入路数不小于 1。
- 本驱动：六组都 `SUPPORTED`；NV12 → B8G8R8A8 一组的 `FeatureSupport` 含 `ALPHA_FILL`、`ALPHA_BLENDING`、`ROTATION`、`FLIP`，`DeinterlaceSupport` 含 `BOB`，`FilterSupport` 含亮度、对比度、色调、饱和度；最大输入路数 8；参考帧需求查询成功且 `PastFrames`、`FutureFrames` 都为 0；`PROCESSOR_SIZE1` 查询成功。

### `vcaps_misc`

- `MOTION_ESTIMATOR`（NV12）、`EXTENSION_COMMAND_COUNT`、`DECODE_PROTECTED_RESOURCES`（H.264）、`PROCESS_PROTECTED_RESOURCES`、`ARCHITECTURE`。
- 通用：每项查询给出回答：返回 `S_OK`，或返回表示"不支持"的错误码（`E_INVALIDARG`、`E_NOTIMPL`、`DXGI_ERROR_UNSUPPORTED`）。
- 本驱动：运动估计的块大小与精度位都为 0；扩展命令查询成功且 0 条；两项受保护资源的支持位为 0；架构查询成功，且 `IOCoherent` 等于纯函数 `d12v_pure_arch_iocoherent` 按编译期进程机器码与 `IsWow64Process2` 宿主机器码计算的期望：因本驱动三个架构实体在第 46 类均返回 `IOCoherent = TRUE`（全部 CPU 可见堆均按写合并映射，满足 `D3D12Core.dll` 对 `READBACK` 编码码流与解析缓冲的校验，见[D3D12 视频接口的平台事实](../../d3d12-video/ddi/platform.md)），三种进程（原生 ARM64、ARM64 宿主上的 32 位 x86、64 位 x64 仿真）均期望 `1`。未签名的 32 位探针自行调用 `GetNativeSystemInfo` 会被 `SysWOW64\KernelBase.dll` 伪装为 `AMD64`，因此探针仍不调用 `GetNativeSystemInfo`。运动估计与受保护资源两类能力，返回表示不支持的错误码也视为"报告不支持"。

## `-vres`

平面格式（NV12、P010）的纹理是视频各组共用的资源形状：一层两个平面、子资源号按平面排。本组不调视频接口，只用 D3D12 的资源、拷贝与视图核对这种纹理的建立、拷贝布局与 CPU 读写。五项，尺寸取 64×64、1920×1080、320×240 三种，后一种取三层。

### 五项

| 项 | 做法 | 判据（层） |
|---|---|---|
| `vres_create` | NV12 与 P010 各建三种尺寸（见上）。每张纹理打印 `GetResourceAllocationInfo` 的大小与对齐，再调一次 `GetCopyableFootprints` 取全部 `层数 × 2` 个子资源的足迹，逐个打印偏移、行距、行数与格式 | 建立 `S_OK`；子资源数 = 层数 × 2；每个子资源的行数与行距都大于 0；色度平面的足迹宽高是亮度平面的一半（色度行距 = 宽 ÷ 2 × 一个色度采样点的字节数，色度行数 = 亮度行数 ÷ 2）；偏移随子资源号递增（通用）。打印的读数供本驱动的日志对照 |
| `vres_copy` | 按运行时的足迹把两个平面填成按坐标计算的图样（亮度 `(x + 3y) & 掩码`，色度 Cb 与 Cr 各一式，P010 取 10 位存进 16 位的高 10 位、低 6 位为 0），在直接队列上把上传缓冲拷进纹理的每一层、再拷回回读缓冲 | 逐字节相同（通用） |
| `vres_cpu` | NV12 320×240 建在 `WRITE_BACK`、内存池 `L0` 的自定义堆上：先 `Map(0, NULL)`（`ppData` 传 `NULL`：未知布局的纹理不交出虚拟地址），再用 `WriteToSubresource` 写两个平面、`ReadFromSubresource` 读回 | 逐字节相同（通用）；堆、放置资源建不成或 `Map` 不成功时打 `SKIP reason=custom_heap` |
| `vres_views` | 对 `vres_copy` 的图样建平面 SRV（亮度 `R8_UNORM`/`R16_UNORM`、`PlaneSlice` 0，色度 `R8G8_UNORM`/`R16G16_UNORM`、`PlaneSlice` 1），计算着色器 `vres_planes_cs` 从八个固定坐标 `Load` 亮度与色度，按 UNORM 的最大值（根常量 `b0`）量化成整数写进 UAV 缓冲 | 三种配置（NV12 1920×1080 单层、P010 1920×1080 单层、NV12 320×240 三层的第 1 层）的 24 个读数与图样相同（通用；UNORM 按量化后的整数比） |
| `vres_refonly` | 建 NV12 1920×1080 带 `VIDEO_DECODE_REFERENCE_ONLY`、P010 1920×1080 带同一标志、NV12 1920×1080 带 `VIDEO_ENCODE_REFERENCE_ONLY` 三张纹理，打印 `hr` 与分配大小 | 建立 `S_OK`（通用）；建不成时打 `INFO driver_specific_value` 与 `SKIP reason=driver_specific_value`，字段写 `hr` |

### 图样与拷贝

- 图样按运行时给的足迹填：紧凑排列的一块内存（各平面依次排列，每个平面 `NumRows` 行、每行 `RowSizeInBytes` 字节，行间无填充），行距的填充与超出图像高度的对齐行都是 0。上传时按 `RowPitch` 逐行拷进上传缓冲，读回时逐行取出，因此比的是纹理里的有效字节与对齐后的整行。
- 拷贝在直接队列上录：纹理 `COMMON → COPY_DEST`、`CopyTextureRegion` 进纹理、`COPY_DEST → COPY_SOURCE`、`CopyTextureRegion` 拷进回读缓冲、`COPY_SOURCE → COMMON`。状态不靠隐式提升：直接队列上隐式提升到写状态 `COPY_DEST` 的纹理执行完不衰减回 `COMMON`，第二次拷贝的前状态会与实际不符。副本经复制队列上传（`d12v_tex_upload`），执行完衰减回 `COMMON`。
- 平面视图与 `-vproc` 的上传同样先经复制队列，再在直接队列上 `COMMON → NON_PIXEL_SHADER_RESOURCE` 后派发。

### 视图与计算着色器

- 两个 SRV 都取数组视图（`TEXTURE2DARRAY`、`FirstArraySlice` 为要读的层、`ArraySize` 1）：单层纹理同样可以按数组视图读，一份着色器就够读单层与三层两种纹理。色度在色度自己的坐标系里取 `(x ÷ 2, y ÷ 2)`。
- 八个坐标写死在着色器与 `d12v_res_points` 两处，都在 320×240 与 1920×1080 之内。`b0` 是 UNORM 的最大值（8 位 255、10 位 65535）：SRV 读出的是 0～1 的浮点数，乘回最大值并四舍五入即纹理里存的整数。
- 根签名是三张单范围描述符表（`t0` 亮度、`t1` 色度、`u0` UAV）加一个根常量 `b0`；UAV 是原始缓冲（`R32_TYPELESS`、`BUFFER_UAV_FLAG_RAW`），每个坐标写亮度一个双字、色度两个，共 24 个双字。

### 参考专用的资源

`D3D12_RESOURCE_FLAG_VIDEO_DECODE_REFERENCE_ONLY` 与 `VIDEO_ENCODE_REFERENCE_ONLY` 的帧只能由视频的解码或编码读写，因此两者都同 `DENY_SHADER_RESOURCE` 一起给，照 mesa d3d12 驱动建重建帧与 DPB 资源的标志 [参考: mesa\src\mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_enc.cpp:874] [参考: mesa\src\mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_dec_references_mgr.cpp:172]。这类资源各家驱动给的取值不同（编码重建帧是否可以不要求参考专用、解码 Tier 3 是否还要求这个标志），因此建不成时只打印 `hr` 并打 `SKIP reason=driver_specific_value`，不判通用项。

### 判定

- 五项都以 `d12v_run_group` 运行，判定的两层见"框架"一节：子资源数、半宽半高的足迹、逐字节的往返拷贝与视图的读数在所有适配器上判；自定义堆与参考专用的资源按上表打 `SKIP`，不计失败。
- 建纹理、建队列、建管线状态被拒时按"某一步被拒"判，明细行写哪一步与 `hr`。

## `-vdec`

### 公共解码路径

函数与失败时的步名见 [reference.md](reference.md) 第 8 节。

- 一个解码会话：`DECODE_SUPPORT` 查这一组 (profile, 输出格式, 解码尺寸)，再建解码器、解码器堆、纹理数组、解码队列、复制队列、码流缓冲与上传缓冲。`DECODE_SUPPORT` 没有置 `SUPPORTED` 或要求 `REFERENCE_ONLY_ALLOCATIONS_REQUIRED` 时不建对象（本探针只按"输出即参考"的布局建）；要求 `HEIGHT_ALIGNMENT_MULTIPLE_32_REQUIRED` 时纹理高按 32 向上取整，期望只算可见区。
- 输出与参考共用一块纹理数组：每帧解进与它的 DXVA 表面号相同的那一层；参考帧表列出整个数组，第 i 项是第 i 层的平面 0，表的下标就是 DXVA 的表面号。层数：H.264 与 HEVC 17（16 个参考加当前帧），VP9 与 AV1 10（八个参考槽、当前帧与一个余量）；解码器堆的 `MaxDecodePictureBufferCount` 取同一个数。
- 一帧：码流写进上传缓冲，在复制队列上 `CopyBufferRegion` 进 DEFAULT 堆的码流缓冲并等完；解码列表上码流转 `VIDEO_DECODE_READ`、输出层的两个平面转 `VIDEO_DECODE_WRITE`、其余各层转 `VIDEO_DECODE_READ`，`DecodeFrame`，再全部转回 `COMMON`；关列表、执行、等栅栏。读回在复制队列上经 `COMMON` 的隐式提升拷进回读缓冲。一帧解完立即读回比较，不攒到段末；失败时写第一处不符的帧号与读数。
- 帧参数：图像参数、片控制（AV1 为 tile 表）、量化矩阵（H.264 总有，HEVC 在这一帧有缩放表时有，VP9 与 AV1 没有）。

### 各格式的 DXVA 与期望

| 格式 | DXVA 从哪里来 | 期望 |
|---|---|---|
| H.264 | 探针从码流解析：`vdecprobe_h264.h` 的 NAL 切分、SPS、PPS、片头，`VphDecodePicture`（POC、DPB、三种 DXVA 结构）与 `VphPackPicture`（这一帧的片排成它自己的码流，片表的位置改为在这份码流里的位置）。输出层取 DPB 里没有作参考的最小层号 | 向量头每帧的 CRC32：裁剪后的 Y 平面与 UV 平面依次算 |
| HEVC | 向量头里每帧预填的图像参数、量化矩阵（可空）与片表（由 `vdecprobe_hevc.h` 的主机侧填出），按 `sizeof` 重组；码流是向量头里这一帧的片段 NAL | 每个显示帧的 CRC32；10 位按 P010 的 16 位小端字节 |
| VP9 | `vdecprobe_vp9.h` 的 `Vpp9ParseHeader` 与 `Vpp9FrameBuild`（表面号取没有被参考槽占用的最小号）；码流是整帧 | 每个显示帧的 CRC32；隐藏帧只提交；`show_existing_frame` 不提交，读回所指槽的层 |
| AV1 | `vdecprobe_av1dec.h` 纯逻辑段的 `Vpda1Walk`（IVF、OBU、序列头、帧头、tile 组与 DXVA）；码流是这一帧的 tile 组载荷 | 每个显示帧按 Y、U、V 可见区的 MD5（libaom 的 `.md5` 口径，含胶片颗粒）；`show_existing_frame` 读回所指层，宽高取那一层最近一次写出的显示宽高 |

AV1 先把一段走一遍取提交帧的最大宽高，解码会话按它建。

### 判定

- 解出的帧与向量不同：通用项，所有适配器上判 `FAIL`。
- profile：本驱动的适配器上按 `-expect-*` 判报没报（VP9 两项没有开关，按上面 `vcaps_decode` 一条的视频单元规则推：配置 B 关了 `VideoEnable` 时不应报出）；给了 `off` 且没有报出时这一项 `PASS`、不解码。别家显卡没有报出时打 `SKIP reason=profile_not_reported`。`DECODE_PROFILE_COUNT` 或 `DECODE_PROFILES` 查询失败时不当作没有报出，按"某一步被拒"判（`decode_profiles`）。
- 某段的尺寸不受支持（`DECODE_SUPPORT` 没有置 `SUPPORTED`，或要求参考专用的分配）：本驱动的适配器上判 `FAIL`；别家显卡上只跳过这一段，其余段照比，每一段都跳过时这一项打 `SKIP reason=decode_support`。
- 小尺寸段在别家显卡上不建对象：`vp9-conf-size-66x66`、`vp9-conf-10bit-yuv420`（160×90）、`av1-1-b8-01-size-66x66` 三段按段名列在 `d3d12probe_vdec.h` 的名单里（不按尺寸推断），别家显卡上不建任何对象，打一行 `SKIP segment=<段名> reason=vendor_small_size_device_removed`，其余段照比；一项的每一段都这样跳过时整项打同一原因的 `SKIP`。本驱动上仍然运行并比对。
- 胶片颗粒段只在本驱动上判：`av1-1-b8-23-film_grain-50` 与 `av1-1-b10-23-film_grain-50` 两段的 MD5 不符按"本驱动的取值"判：本驱动上 `FAIL driver_value`；别家显卡上仍然解码，读数写进 `INFO driver_specific_value`，该项打 `SKIP reason=driver_specific_value`。
- 建对象、录制、执行或读回被拒：按"某一步被拒"判，这一项停在这一步。`vdec_offset` 的非零对齐偏移 256 在其他显卡上被拒时输出 `SKIP reason=close_list`，本驱动上判 `FAIL`。
- `vdec_offset` 将 H.264 `main` 一段的每帧码流放在缓冲的非零对齐偏移 256（`D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT`）处，核对本驱动在码流起点不在缓冲零偏移时的处理。

## `-vhist`

解码之后的两项后处理：解码直方图与解码时转换。四项都离屏；解码路径复用 `-vdec` 的公共部分（`d12v_dec_open`、`d12v_dec_stage`、`d12v_dec_begin`、`d12v_dec_end` 与读回）。一帧的录制在本组另有一份：用 `ID3D12VideoDecodeCommandList1::DecodeFrame1` 交转换参数与直方图缓冲，输出纹理可以不是解码写的那一层。

### 四项

| 项 | 做法 | 判据（层） |
|---|---|---|
| `vhist_caps` | 类 18（`DECODE_HISTOGRAM`）对 H.264 NV12 与 HEVC Main10 P010 的 1920×1080 各查一次，输入时 `Components` 先置 Y、U、V 三位；类 3（`DECODE_CONVERSION_SUPPORT`）查 H.264 NV12 1920×1080 → NV12 960×540，两侧颜色空间都是 BT.709 有限范围；`DECODE_SUPPORT` 查 H.264 NV12 1920×1080 | 本驱动的取值：类 18 为 0x7、256、32；类 3 置 `SUPPORTED`、`OutputSizeRange` 为 2×2～1920×1080、`Flags` 为 0x2；`ConfigurationFlags` 含 0x2。查询本身失败的 `hr` 按通用项判 |
| `vhist_h264` | 第一段 H.264（baseline 320×240，3 帧）：每帧给能力回答报出的分量各一块直方图缓冲，`DecodeFrame1` 之后读回原生输出那一层与直方图缓冲，CPU 在同一份读回上重算 | 各分量逐箱相等（本驱动的取值，口径见下） |
| `vhist_hevc10` | HEVC Main10 的一段（编码 320×256、显示区 320×240，P010，6 帧），同上；分箱是 16 位存储值右移 8 位 | 同上 |
| `vhist_conv` | 第一段 H.264 每帧开转换：参考纹理是数组的同一层，输出是另一张 160×120 的 NV12 纹理 | 亮度最大差不超过 2、平均差不超过 0.5，色度平均差不超过 2（本驱动的取值） |

### 直方图的口径

- 范围是解码器堆的 `DecodeWidth × DecodeHeight`：H.264 一段是 320×240，HEVC 一段是 320×256（编码尺寸，含一致性窗口裁掉的 16 行）；色度是（宽 ÷ 2）×（高 ÷ 2）。不计对齐出来的行与列，纹理高按 32 向上取整多出来的行不参与。
- 一个分量一块 1024 字节：256 个 32 位计数，缓冲内三个分量的偏移是 0、1024、2048（都按 256 对齐）。分箱是样值右移：NV12 不移，P010 的 16 位存储值右移 8 位（10 位码值的低 2 位舍去）。驱动每帧清零，本组每帧都比，不跨帧累积。
- 只要求能力回答报出的分量（与 Y、U、V 取交）：别家显卡报得少时按报出的分量比，本驱动报三位。
- CPU 一侧用运行时 `GetCopyableFootprints` 给的行距读回原生输出，按同一个范围与同一个右移算直方图，逐箱比。

### 转换的口径

- 输出尺寸取解码尺寸的一半（320×240 → 160×120），两侧颜色空间都是 BT.709 有限范围，只换尺寸不换颜色空间。输出尺寸须在类 3 报出的 `OutputSizeRange` 之内才会运行；别家显卡的缩放下限可能比一半大，这时读数写范围并打 `SKIP reason=driver_specific_value`。
- 期望取 CPU 对原生输出做的 2×2 平均、四舍五入：2 倍缩小、像素中心的双线性取样正好落在 4 个源像素的正中，权重各 1/4。色度按（宽 ÷ 4）×（高 ÷ 4）个输出样本，每个是 2×2 个源色度样本的平均。依据：视频处理的缩放与颜色换算复用同一份着色器。
- 参考纹理每次都给，不给空：
  - API 说明对 `pReferenceTexture2D` 只写"含原生解码输出的资源"，没有写它可以为空 [参考: ext-src\ms-sdk-api-d3d12video\sdk-api-src\content\d3d12video\ns-d3d12video-d3d12_video_decode_conversion_arguments1.md:53-55]；"不需要时给空"只写在 DDI 一侧的 `hDrvReferenceTexture2D` [参考: ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3d12umddi\ns-d3d12umddi-d3d12ddi_video_decode_conversion_arguments_0041.md:49-51]，那是运行时与驱动之间的约定。
  - 两份参考实现开转换时都给非空的参考纹理 [参考: ext-src\D3D12TranslationLayer\src\VideoDecode.cpp:777-783][参考: ext-src\mesa-main\src\gallium\drivers\d3d12\d3d12_video_dec.cpp:651-658]。
  - 开发板实测：同一帧按参考为空录制时，运行时既不向驱动查询类 3 与类 18，也不调驱动的 `pfnDecodeFrame`，关命令表回 `0x80070057`；按参考为同一层录制时运行时先查这两类再调 `pfnDecodeFrame`，转换输出在容差之内。
- 状态：转换输出的两个平面与直方图缓冲整块在解码列表上从 `COMMON` 转到 `VIDEO_DECODE_WRITE`，`DecodeFrame1` 之后转回 `COMMON`；数组里这一帧的那一层转到 `VIDEO_DECODE_WRITE`，其余各层是 `VIDEO_DECODE_READ`。直方图缓冲的状态转换照 D3D12TranslationLayer 的 `VideoDecode.cpp`。

### 输出行

明细行与其他视频组同形（`D12P-VID a<n> test=<项名> <内容>`）：能力查询写 `DECODE_HISTOGRAM ...`、`DECODE_CONVERSION_SUPPORT ...` 与 `DECODE_SUPPORT ...`；直方图每帧一行 `frame=<n> layer=<n> mask=<位> totals=<Y>,<U>,<V> mismatched_bins=<n> first=<第一处不符>`，段末一行 `segment=<段名> size= format= frames= compared= pass= mask= first_mismatch=`；转换每次比较一行 `frame=<n> out=<宽>x<高> y_max= y_mean= u_mean= v_mean= tolerance=2/0.5/2.0`，段末一行 `segment=<段名> size= out= frames= compared= pass= y_max= y_mean= uv_mean= first_mismatch=`。

### 判定

- 能力读数、直方图逐箱计数与转换差值是本驱动的取值：本驱动的适配器上判 `FAIL`，别家显卡写一行 `INFO driver_specific_value` 并打 `SKIP reason=driver_specific_value generic=pass`。
- 本驱动不报直方图或转换时判 `FAIL`；别家显卡打 `SKIP reason=hist_not_reported` 或 `reason=conv_not_reported`。分箱位置、256 个分箱与 2×2 平均的缩放滤波是本驱动执行的口径，别家显卡可以不同。
- 解码区域、profile、`DECODE_SUPPORT`、建对象、录制、执行或读回被拒：与 `-vdec` 的公共解码路径同一口径，按"某一步被拒"判，明细行写哪一步与 `hr`。
- 给了 `-expect-h264 off` 时 `vhist_h264` 与 `vhist_conv` 打 `SKIP reason=profile_not_reported`，给了 `-expect-hevc off` 时 `vhist_hevc10` 打同一原因。

## `-venc`

### 十项

| 项 | 格式与配置 | 帧与源图样 | 码率控制与图 |
|---|---|---|---|
| `venc_h264_cqp` | H.264 High、CABAC、自适应 8×8 变换、POC 类型 2、`log2_max_frame_num_minus4` 4、PPS 编号 0 | 1280×720，60 帧，IDR 后全 P，图样 A | CQP，I 与 P 的 QP 都是 26 |
| `venc_h264_cbr` | H.264 Main、CAVLC、受限帧内预测、POC 类型 0、`log2_max_frame_num_minus4` 0、`log2_max_pic_order_cnt_lsb_minus4` 2、PPS 编号 1 | 1920×1080，60 帧，图样 B | CBR 4 Mbit/s、30/1 |
| `venc_hevc_cqp` | HEVC Main、SAO 开、协商出的 CU/TU/变换层次深度、`log2_max_pic_order_cnt_lsb_minus4` 4 | 1280×720，60 帧，图样 A | CQP 26 |
| `venc_hevc_cbr` | HEVC Main、SAO 关、`DISABLE_LOOP_FILTER_ACROSS_SLICES` | 1920×1080，60 帧，图样 B | CBR 4 Mbit/s |
| `venc_nonref` | 同 `venc_h264_cqp`；第 5 帧不作参考（不置 `USED_AS_REFERENCE_PICTURE`、不给重建帧），第 6 帧参考第 4 帧 | 352×288，10 帧，图样 A | CQP 26 |
| `venc_h264_qpmap` | 同 `venc_h264_cqp` | 1920×1080，10 帧，图样 A | CQP 30 加 `ENABLE_DELTA_QP`；图每 16×16 一块，块列 0～59 取 +10、其余 0 |
| `venc_hevc_qpmap` | 同 `venc_hevc_cqp` | 1920×1080，10 帧，图样 A | 同 `venc_h264_qpmap`；块大小取能力回答的 `QPMapRegionPixelsSize`（本驱动 16），块列 0～59 取 +10 |
| `venc_h264_absmap` | 同 `venc_h264_cqp` | 1280×720，10 帧，图样 A | 码率模式 `ABSOLUTE_QP_MAP`；图每块取 34 |
| `venc_stats_h264` | 同 `venc_h264_cqp` | 1920×1080，10 帧，图样 A | CQP 26，不带图；核对统计字段 |
| `venc_stats_hevc` | 同 `venc_hevc_cqp` | 1920×1080，10 帧，图样 A | CQP 26，不带图；核对统计字段 |

图样 A 与图样 B 取编码探针的 `VpcFillFrame`（`vencprobe_core.h`）：A 是平滑渐变的亮度加一块每帧平移的亮方块，色度整帧一个值、每帧变 4 级；B 是逐像素独立的伪随机纹理，每帧水平平移 4 像素。图样只写进内存再上传，不显示。

QP 图按 `QPMapRegionPixelsSize` 向上取整的块数生成（本驱动 16：1920×1080 为 120 × 68 = 8160 项，1280×720 为 80 × 45 = 3600 项），行优先。相对图的块列 0～59 取 +10、其余取 0；绝对图全部取 34。两项相对图先编一帧同配置不带图的 IDR，作为第一帧字节数的对照。两项统计不带图，只核对元数据的 `EncodeStats`。

### 步骤

1. 编码区域、`ENCODER_CODEC` 与这一项 profile 的 `ENCODER_PROFILE_LEVEL` 有没有报出。
2. 协商一次编码配置：H.264 取这一项的标志；HEVC 依次试 `d3d12probe_vcaps.h` 的七组（本驱动的一组 CU 8～64、TU 4～32、深度 0/0 在前，mesa 的六组在后），取第一组 `IsSupported` 的，另加这一项的标志，这一组要求 AMP 时加 `USE_ASYMETRIC_MOTION_PARTITION`。再查 `ENCODER_SUPPORT1`（这一项的尺寸、码率控制、GOP、`FULL_FRAME`、参考帧 1 个），取 `SubregionBlockPixelsSize`、`QPMapRegionPixelsSize` 与两个资源标志；查 `ENCODER_RESOURCE_REQUIREMENTS` 取码流对齐与不透明元数据的大小。level 取这一尺寸 30/1 所需的最小 level。QP 图与统计五项另看 `SupportFlags` 的 `RATE_CONTROL_DELTA_QP_AVAILABLE`（0x40）：不报时这五项打 `SKIP reason=qpmap_not_reported`，不判失败。
3. 建编码器、编码器堆、NV12 输入纹理、两个重建帧槽（`ENCODER_SUPPORT1` 置 `RECONSTRUCTED_FRAMES_REQUIRE_TEXTURE_ARRAYS` 时是一块两层的纹理数组，否则两张单独的纹理；不置 `READABLE_RECONSTRUCTED_PICTURE_LAYOUT_AVAILABLE` 时加 `VIDEO_ENCODE_REFERENCE_ONLY` 与 `DENY_SHADER_RESOURCE`）、码流缓冲（`GetCustomHeapProperties(READBACK)` 的自定义堆，CPU 可写可读，常驻映射）、不透明元数据缓冲（DEFAULT 堆）、解析后的元数据缓冲（READBACK 堆）与三条队列（两条编码队列、一条上传用的复制队列）。上传用复制队列的原因：输入纹理不带 `SIMULTANEOUS_ACCESS`，在直接队列上隐式提升到 `COPY_DEST` 这一写状态后，执行完不衰减回 `COMMON`；在复制队列上访问过的资源执行完一律衰减回 `COMMON`，队列 A 的 `COMMON → VIDEO_ENCODE_READ` 转换才成立（D3D12 的隐式状态提升与衰减规则）。
4. 逐帧：源图样上传到输入纹理；第 0 帧把宿主写的参数集放在码流缓冲开头、补零到 `CompressedBitstreamBufferAccessAlignment` 的倍数，长度作 `FrameStartOffset` 与 `CurrentFrameBitstreamMetadataSize`，其后各帧的 `FrameStartOffset` 为 0。解析后的元数据缓冲的前 96 字节先由 CPU 填 `0xFF`，解析之后仍全是 `0xFF` 说明 `ResolveEncoderOutputMetadata` 没有写这块缓冲，与"写了全 0"区分开。队列 A：输入转 `VIDEO_ENCODE_READ`、不透明元数据转 `VIDEO_ENCODE_WRITE`、参考帧转 `VIDEO_ENCODE_READ`、重建帧转 `VIDEO_ENCODE_WRITE`，`EncodeFrame`，参考与重建帧转回 `COMMON`，执行后信号栅栏。队列 B：等队列 A 的栅栏；不透明元数据转 `VIDEO_ENCODE_READ`、输入转回 `COMMON`，`ResolveEncoderOutputMetadata`，元数据转回 `COMMON`；CPU 等队列 B。读解析后的元数据，把这一帧的码流接到整段码流之后。
5. 图像控制：IDR 后全 P，`List0` 只有一个参考，即上一个作参考的帧；参考帧描述符列出这一个参考（POC 与 H.264 的 `FrameDecodingOrderNumber`）。`ReferenceFrames.pSubresources` 在每帧一张单独的纹理时给 `NULL`，在纹理数组时给层号（照 mesa 的 DPB 管理器：`NULL` 表示"纹理的数组"）。H.264 的 `frame_num` 与 POC 按帧计划（`d12v_pure_h264_plan`）：非 IDR 帧的 `frame_num` 是上一个作参考的帧的 `frame_num` 加 1（H.264 7.4.3），按 `MaxFrameNum` 取模；POC 是 2 ×（不取模的 `frame_num`），不作参考的帧再减 1（8.2.1.3）。HEVC 的 POC 是帧号。QP 图项在图像控制的 codec data 里填 `QPMapValuesCount` 与 `pRateControlQPMap`，图由 CPU 按块生成：相对图用 CQP 加 `ENABLE_DELTA_QP`，绝对图的码率模式为 `ABSOLUTE_QP_MAP`、配置参数是 `D3D12_VIDEO_ENCODER_RATE_CONTROL_ABSOLUTE_QP_MAP`。
6. 解码回读：整段码流交给公共解码路径，在同一适配器上解码。H.264 用 `d12v_h264_walk`；HEVC 用本组的 `d12v_venc_hevc_walk`：按 `vdecprobe_hevc.h` 切 NAL、解析参数集与片头，逐帧推 POC，DPB 只留这一帧短期参考集列出的图（8.3.2），推参考集，取 DPB 不用的最小层号作输出层，填 DXVA，把这一帧的片排成它自己的码流。解码尺寸是编码宽高（H.264 按 16 对齐，HEVC 按 `SubregionBlockPixelsSize` 对齐）。每帧读回后与 `VpcFillFrame` 重新生成的同一帧比左上角可见区的 Y、U、V 三个平面的 PSNR。

### 宿主写的参数集

参数集由探针写，字段照 D3D12 视频编码规范第 6.0.0、6.0.1 节的期望值表（`DirectX-Specs\d3d\D3D12_Video_Encoding_H264_HEVC.md`），写法照 mesa d3d12 驱动的 `d3d12_video_encoder_nalu_writer_h264.cpp` 与 `_hevc.cpp`：先写 RBSP 与 `rbsp_trailing_bits`，再加起始码 `00 00 00 01` 与 NAL 头，按 H.264 7.4.1 插防竞争字节。不写 AUD、SEI 与 VUI。

- H.264：`max_num_ref_frames` 1；`pic_width_in_mbs_minus1` 与 `pic_height_in_map_units_minus1` 按 16 向上取整；编码宽高不是 16 的倍数时裁剪，裁剪量写在右边与下边。期望值表把高度的裁剪写在 `frame_cropping_rect_top_offset`；编码器把图像放在编码宽高的左上角，裁上边会丢掉图像的头几行，因此探针写在下边（`frame_cropping_rect_bottom_offset`，H.264 7.4.2.1.1 的裁剪矩形）。PPS 的 `num_ref_idx_l0_default_active_minus1` 是 0，`deblocking_filter_control_present_flag` 是 1，High 档次另写 `transform_8x8_mode_flag`。
- HEVC：VPS、SPS、PPS 三段；`general_profile_compatibility_flag[general_profile_idc]` 置 1；编码宽高按 `ENCODER_SUPPORT1` 回答的 `SubregionBlockPixelsSize` 向上对齐，对齐后不等于原尺寸时开一致性窗口，右边与下边的偏移是差值的一半；`vps_max_dec_pic_buffering_minus1` 与 `sps_max_dec_pic_buffering_minus1` 是参考帧数 1；`vps_max_latency_increase_plus1` 是 1；`num_short_term_ref_pic_sets` 是 0（参考集写在片头）；PPS 的 `cabac_init_present_flag`、`cu_qp_delta_enabled_flag`、`pps_slice_chroma_qp_offsets_present_flag`、`deblocking_filter_control_present_flag` 是 1，`pps_loop_filter_across_slices_enabled_flag` 在置 `DISABLE_LOOP_FILTER_ACROSS_SLICES` 时为 0。

### 判定

- 元数据（通用项）：每帧 `EncodeErrorFlags` 为 0、`EncodedBitstreamWrittenBytesCount` 大于 0、`WrittenSubregionsCount` 为 1、子区域的 `bSize` 等于字节数、`bStartOffset` 为 0。解析后的元数据缓冲仍是 CPU 预填的 `0xFF` 时同样判不符，原因写 `resolved_metadata_not_written`，并带码流缓冲 `FrameStartOffset` 处的前 6 字节，用来区分编码与解析哪一步没有做。
- 解码回读（通用项）：解出的帧数等于编码的帧数，每帧解码与读回都成功。
- PSNR（只在本驱动上判）：每帧三个平面都不低于这一项的源图样对应的下限（`vencprobe_core.h` 的 `VpcPsnrFloor`）。`venc_h264_cqp`、`venc_hevc_cqp`、`venc_nonref` 编图样 A，下限按 QP 分三档：30 及以下 33 dB、31～40 为 26 dB、41～51 为 18 dB。`venc_h264_cbr`、`venc_hevc_cbr` 编图样 B，下限按量化噪声算：10 × log10(255² / (Δ² × 7/36)) − 0.5，Δ = 2^((QP − 4) / 6) 是量化步长，按 0.01 dB 四舍五入，QP 30 为 28.65 dB、QP 40 为 18.62 dB（推导见 [编码探针的设计](../vencprobe/design.md) 的"段表与三个判据"一节）。三项 CQP 按 QP 26；两项 CBR 按这一帧元数据的 `AverageQP`，`AverageQP` 为 0（显卡不报平均 QP）时取 31～40 一档的边界 QP 40 的下限（图样 A 26 dB、图样 B 18.62 dB）。三项 QP 图按这一帧 `AverageQP` 所在档的下限再放宽 3 dB。别家显卡上低于下限时，`INFO driver_specific_value` 一行写首个低于下限的帧号、平面、读数、下限、`AverageQP` 与低于下限的帧数，通用项都通过时该项打 `SKIP reason=driver_specific_value generic=pass`；达到下限时判 `PASS`。每项都打印三个平面的 PSNR 最小值。
- 平均 QP 与第一帧字节数（只在本驱动上判）：`venc_h264_qpmap` 与 `venc_hevc_qpmap` 每帧的 `AverageQP` 为 35；`venc_h264_absmap` 每帧为 34。两项相对图的第一帧（IDR）字节数小于同配置不带图的第一帧字节数。不符时本驱动判 `FAIL driver_value`。
- 统计（只在本驱动上判）：`venc_stats_h264` 的 IDR 帧 `IntraCodingUnitsCount` 等于宏块数 8160、`InterCodingUnitsCount` 为 0，P 帧两项之和等于 8160，`SkipCodingUnitsCount` 与 `AverageMotionEstimationXDirection`、`AverageMotionEstimationYDirection` 都是 0；`venc_stats_hevc` 的 IDR 帧 `InterCodingUnitsCount` 为 0 且 `IntraCodingUnitsCount` 大于 0。每帧的明细行写 `AverageQP`、两项计数与字节数。
- 帧号与 POC（通用项，H.264 各项）：解码一侧解析出的每帧 `frame_num` 与 POC 与帧计划相同。
- 码率（只在本驱动上判）：CBR 两项 60 帧的总字节（参数集加各帧的片）× 8 ÷ 2 秒与 4 Mbit/s 之差不超过 ±10%；别家显卡上只打印。
- QP 图与统计五项在本驱动的适配器之外不运行：平均 QP、字节数与统计计数都是本驱动的取值，别家显卡上没有判据，打 `SKIP reason=driver_specific_value`。
- `RATE_CONTROL_DELTA_QP_AVAILABLE` 不报：QP 图与统计五项打 `SKIP reason=qpmap_not_reported`，写 `SupportFlags` 与 `ValidationFlags`，不判失败。驱动只在设备启用的视频特性版本不低于 41 时报 QP 图（低于 41 时 D3D12 运行时在驱动之前拒绝带 QP 图的帧，见 [D3D12 视频编码扩展的平台规则](../../d3d12-video/encode-ext/platform.md)）。相对 QP 图两项带 `ENABLE_DELTA_QP` 查询时驱动判码率配置不支持；探针去掉这一标志再查一次，同一配置支持且不置该位时打 `qpmap_not_reported`，置了该位时按协商不过判。`venc_h264_absmap` 先查 `ENCODER_RATE_CONTROL_MODE` 的 `ABSOLUTE_QP_MAP`，不报时打 `SKIP reason=absolute_qp_map_not_reported`。
- codec 与 profile 没有报出：本驱动按 `-expect-h264e`、`-expect-hevce` 判；别家显卡打 `SKIP reason=codec_not_reported`。
- 协商不过（HEVC 七组都不收，或 `ENCODER_SUPPORT1` 不给 `GENERAL_SUPPORT_OK`）：本驱动判 `FAIL`；别家显卡打 `SKIP reason=no_hevc_configuration` 或 `reason=encoder_support`，写 `ValidationFlags`。
- 建对象、录制、执行、解码或读回被拒：按"某一步被拒"判，这一项停在这一步。队列 A 已执行并信号之后，队列 B 一侧任何一步失败，都先在 CPU 上等队列 A 的栅栏（上限 5 秒，超时按栅栏等待超时判）再返回。

## `-vproc`

### 十六项

前十四项的配置、图样与判据照解码探针的 `-d3d11vp`、`-d3d11e2e`（`mesa\tests\vdecprobe\vdecprobe_vp.h`），后两项按 D3D12 自定义去隔行（`D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_CUSTOM`）与参考帧接口对照自适应去隔行两项重做。一项有几个配置时合成一行 `TEST`，配置名写成 `<项>.<后缀>`。全部十六项都离屏运行，只读回输出纹理比对，不建窗口，不在屏幕上绘制。

| 项 | 对应解码探针的项 | 配置 | 层 |
|---|---|---|---|
| `vproc_nv12_bgra_601` | `vp_nv12_bgra_601` | NV12 64×64 → B8G8R8A8 64×64，BT.601 有限范围 | 通用 |
| `vproc_nv12_bgra_709` | `vp_nv12_bgra_709` | 同上，BT.709 有限范围 | 通用 |
| `vproc_full_range` | `vp_full_range` | 同上，BT.709 全幅 | 通用 |
| `vproc_scale` | `vp_scale_down`、`vp_scale_up` | `.down`：128×128 → 96×96；`.up`：64×64 → 128×128 | 通用 |
| `vproc_rotate_mirror` | `vp_rotate`、`vp_mirror` | 64×64，顺时针 90°、180°、270°，水平镜像、垂直镜像，五个配置 | 通用 |
| `vproc_rect_bg` | `vp_src_dst_rect`、`vp_background` | 128×128 → 128×128。`.src_dst_rect`：源矩形 (0,0)-(64,64) → 目标矩形 (32,32)-(96,96)，矩形之外不判；`.background`：整帧缩到 3/4 放进目标矩形 (16,16)-(112,112)，背景色 (128,0,128) 按 RGBA 给，alpha 填充取背景色，矩形之外每 8 像素取一点比背景色，A 通道判 255 | 通用 |
| `vproc_p010_in`、`vproc_yuy2_in`、`vproc_ayuv_in`、`vproc_rgb_in` | `vp_p010_in`、`vp_yuy2_in`、`vp_ayuv_in`、`vp_rgb_in` | 四种输入格式 64×64 → B8G8R8A8，YCbCr 输入取 BT.601 有限范围 | 通用 |
| `vproc_nv12_out` | `vp_nv12_out` | B8G8R8A8 64×64 → NV12，输出取 BT.601 有限范围 | 通用 |
| `vproc_alpha_blend` | `vp_multi_stream`、`vp_alpha` 的平面 alpha 0.5 | `.multi_stream`：两路，第 0 路铺满，第 1 路块色错一位、源矩形与目标矩形都是右半幅 (32,0)-(64,64)；`.plane_0.5`：一路，平面 alpha 0.5 与黑色背景混合 | 通用 |
| `vproc_bob` | `vp_deint_bob` | 一帧顶场优先的隔行 NV12，8 行一条带、带内两场各一种颜色，色度按场排；`OutputIndex` 取 0、1 各处理一次 | 本驱动 |
| `vproc_procamp` | `vp_procamp` | `.brightness`：亮度级别 32；`.contrast`：对比度级别 160 | 本驱动 |
| `vproc_deint_custom` | `vp_deint_adaptive` | 128×64 NV12 → NV12（BT.601 有限范围、顶场优先），静止 4 行周期条纹（第 `4k`、`4k+1` 行亮度 64，第 `4k+2`、`4k+3` 行 192，色度 128）；三张内容相同的输入纹理，按 `REFERENCE_INFO(CUSTOM)` 答复的个数给过去与将来参考帧；连续 5 帧、每帧 `OutputIndex` 0、1，取第 5 帧输出与同一帧按 `BOB` 建处理器的输出比补出行的亮度差 | 本驱动 |
| `vproc_deint_custom_order` | `vp_deint_adaptive_order` | 128×64 NV12 → NV12（BT.601 有限范围、顶场优先），灰底（亮度 64、色度 128）上每帧移动一个 16×16 亮块（亮度 192），第 `k` 帧顶场在偶行（24～38）`x = 8 + 16k`、底场在奇行（25～39）`x = 16 + 16k`；共 5 帧纹理，每帧按 `REFERENCE_INFO(CUSTOM)` 依次给过去与将来参考帧（首尾夹在边界），每帧 `OutputIndex` 0、1，判第 3 帧（0 起）两次输出亮块的横向质心 | 本驱动 |

图样：前十四项的常规图样是 8×8 平坦块，块色按行主序循环黑、白、灰 128、75% 的红绿蓝青洋红黄与暗灰 64（`vdecprobe_vp.h` 的 `VprBlockRgb`）。两项自定义去隔行分别为 4 行周期静止条纹和每帧只平移一个 16×16 亮块的灰底图样，所有图样只写进内存再上传、读回比对，不在屏幕上显示。

### 一个配置的步骤

写法照 mesa d3d12 驱动的 `d3d12_video_proc.cpp`（`d3d12_video_processor_check_caps_and_create_processor` 与 `d3d12_video_processor_end_frame`）：

1. 视频处理区域不支持时这一项按"某一步被拒"停下（`reason=process_area`）。
2. `CheckFeatureSupport(VIDEO_PROCESS_SUPPORT)`：输入的尺寸、格式与颜色空间、场类型、帧率 30/1，输出的格式与颜色空间、帧率 30/1。前十四项须置 `SUPPORTED`，并报出配置用到的能力位（旋转 `ROTATION`、镜像 `FLIP`、平面 alpha `ALPHA_BLENDING`、背景色的 alpha 填充 `ALPHA_FILL`）、滤镜位与 `BOB`；后两项额外核 `DeinterlaceSupport` 是否置 `CUSTOM`（`vproc_deint_custom` 另核是否置 `BOB` 以作对照），不报时两层均直接判 `SKIP`。输出尺寸须在 `ScaleSupport.OutputSizeRange` 之内。滤镜的级别须在 `FilterRangeSupport` 报的范围之内，实际系数 = 级别 × `Multiplier`。两路的配置另查 `VIDEO_PROCESS_MAX_INPUT_STREAMS`。
3. `CheckFeatureSupport(VIDEO_PROCESS_REFERENCE_INFO)` 取过去帧与将来帧的个数：前十四项都应为 0；两项自定义去隔行按该查询报出的 `PastFrames`、`FutureFrames` 构造参考帧数组（在需要多张过去参考帧时，过去数组按时间从早到近排列，即 `ppPastFrames[NumPastFrames - 1]` 为上一帧，将来数组从近到远排列）。
4. `CreateVideoProcessor`：每路一份输入描述（格式、颜色空间、宽高比 1:1、帧率、源与目标尺寸范围、`EnableOrientation`、滤镜位、场类型、去隔行方式、`EnableAlphaBlending` 以及 `NumPastFrames`、`NumFutureFrames`）；输出描述定下格式、颜色空间、alpha 填充方式（要背景色时 `BACKGROUND`，否则 `OPAQUE`）与背景色。源与目标尺寸范围取 `OutputSizeRange`（照 mesa），这一路的矩形比它的下限小时，下限改取矩形的尺寸。两项自定义去隔行例外：去隔行不缩放，源与目标尺寸范围的上下限都只写这一帧的宽高。运行时建处理器时按源尺寸范围的上限再查一次 `PROCESS_SUPPORT`；本驱动只在上限不超过 1920×1088（IEP2 的尺寸上限）时报 `CUSTOM`，上限取 `OutputSizeRange` 的 16384×16384 时答复里没有 `CUSTOM`，`CreateVideoProcessor` 回 `E_INVALIDARG`（开发板实测：两次查询分别答 `deint=0x80000001` 与 `deint=0x1`）。
5. 输入纹理（默认堆），按紧凑排列上传图样；输出纹理带 `ALLOW_RENDER_TARGET`（与解码探针 D3D11 一侧的 `BIND_RENDER_TARGET` 对应）。上传与读回经复制队列：输入纹理不带 `SIMULTANEOUS_ACCESS`，在直接队列上隐式提升到 `COPY_DEST` 后执行完不衰减回 `COMMON`，在复制队列上访问过的资源一律衰减回 `COMMON`，视频处理列表上的 `COMMON → VIDEO_PROCESS_READ` 转换才成立。
6. 视频处理列表：输出 `COMMON → VIDEO_PROCESS_WRITE`、各路当前输入与去重后的参考帧纹理 `COMMON → VIDEO_PROCESS_READ`（当首尾帧夹到同一纹理时避免对同一资源发出重复屏障），`ProcessFrames1`，再转回 `COMMON`；关列表、执行、等栅栏。每路的源矩形、目标矩形、方向、平面 alpha、滤镜级别、场类型、`OutputIndex` 与参考帧集合 `ReferenceSet` 在每帧的输入参数里给，目标区域 `TargetRectangle` 取整幅输出。
7. 输出读回，逐个块中心或按亮度采样点、质心与参照比。每个配置用新建的两条队列：一个配置的列表关闭失败后，那张列表与分配器不能再复位。

颜色空间：YCbCr 输入取 2.0 版的 `YCBCR_STUDIO_G22_LEFT_P601`、`_P709` 或 `YCBCR_FULL_G22_LEFT_P709`；RGB 输入与 RGB 输出取 `RGB_FULL_G22_NONE_P709`；NV12 输出取 `YCBCR_STUDIO_G22_LEFT_P601`。两侧的传输特性相同，处理器只做矩阵换算。

### 参照与比对

前十四项纯逻辑在 `d3d12probe_vpure.h`（`d12v_pure_vp_*`），块色、颜色矩阵、块中心、坐标逆变换与滤镜调 `vdecprobe_vp.h` 纯逻辑段的函数：

- 参照：块色先按输入格式的矩阵转成 YCbCr 再转回 RGB（处理器收到的是 YCbCr，参照带上这一次往返的舍入）；P010 走 10 位的往返。NV12 输出时再把参照按 BT.601 有限范围转成 YCbCr，与输出的 Y、Cb、Cr 比。
- 取点：只比每块在输出里的中心像素。块在输出里长 8 × 目标尺寸 ÷ 源尺寸，中心在它的一半处；块在输出里不足 2 像素时不比。从最上面一路往下找盖住这个像素的那一路，依次减目标矩形的起点、按比例回到源矩形的坐标、做镜像与旋转的逆变换、加源矩形的起点，再取块色。背景色只在各路目标矩形之外每 8 像素取一点。
- 平面 alpha：参照 = 块色 × alpha + 背景色 × (1 − alpha)，没有设背景色时背景是黑。
- 滤镜（本驱动的定义）：作用在颜色矩阵输出的 RGB 上，分量按 0～1 计；先对比度 `out = c × in + 0.5 × (1 − c)`，再亮度 `out = in + b`，最后夹到 0～1（`VprFilterRgb`）。
- bob（本驱动的场取样）：`OutputIndex` 0 的每个带中心是顶场的颜色，1 的是底场的颜色，各 64 点全部相符。同一条带里同一场的各行同色，带中心那一行的期望与补行的算法无关。
- 前十四项逐通道误差不超过 2。
- `vproc_deint_custom`：第 5 帧 `OutputIndex` 0 只检查由其插出的底场行（`4k+1`、`4k+3`），`OutputIndex` 1 只检查插出的顶场行（`4k`、`4k+2`），每行取 8 点（`x = 8 + 16j`）。先跳过 `BOB` 读数与原值之差小于 16 的点，对其余有效点要求 `CUSTOM` 输出与原值之差的两倍不大于 `BOB` 与原值之差，且至少存在 1 个有效点。
- `vproc_deint_custom_order`：第 3 帧（0 起）两次输出扫描全部亮度 ≥ 128 的像素计算横向质心，要求非空且 `OutputIndex` 0 落在顶场位置 `8 + 16 × 3 + 8 = 64 ± 2`，`OutputIndex` 1 落在底场位置 `16 + 16 × 3 + 8 = 72 ± 2`。

### 判定

- 能力不报（不置 `SUPPORTED`、缺能力位、滤镜级别越出范围、输出尺寸越出 `OutputSizeRange`、前十四项需要过去帧或将来帧）与建对象、录制、执行、读回被拒：按"某一步被拒"判，原因写哪一步与 `hr`，明细行写配置名与读数。两项自定义去隔行在 `PROCESS_SUPPORT` 不报 `CUSTOM`（或 `vproc_deint_custom` 缺 `BOB`）时两层均判 `SKIP`（在本驱动关闭硬件处理或禁用节点时同样 `SKIP`）。
- 画出来但超差：前十二项两层都判 `FAIL`，原因写配置名、超差的块中心数与第一处读数；`vproc_bob`、`vproc_procamp`、`vproc_deint_custom` 与 `vproc_deint_custom_order` 按本驱动的取值判（别家显卡打 `INFO driver_specific_value` 与 `SKIP reason=driver_specific_value`）。
- 一项有几个配置时：有一个配置超差按上一条判；否则有一个没有画成，按第一个没有画成的原因判；全部相符判 `PASS`。第一个以后的配置开不成队列时，这个配置记为没有画成，其后的配置不再运行，前面已比过的配置仍然判超差（超差的 `FAIL` 高于被拒的 `SKIP`）。
- 开发板硬件开关对照（`VideoVpHw = 0` 与缺省）：关闭硬件处理开关（或未启用对应节点）时，前十四项与上一包结论相同、两项自定义去隔行均判 `SKIP`；打开硬件处理且节点可用时，两项自定义去隔行均判 `PASS`，前十四项结论不变。

## `-vlut`

视频处理的一维与三维查找表，四项全部离屏。处理器经 `ID3D12VideoDevice5::CreateVideoProcessor2` 建成 `ID3D12VideoProcessor2`，输入流描述是 `D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC1`（表尾多出 `ConfigurationLUT`）；一帧在 `ID3D12VideoProcessCommandList5::ProcessFrames2` 上录，每路的查找表参数是 `D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS2.LUTMode`（配置、CSC、两张表与三维表的输出空间）。本组只做一路输入，不做混合与缩放。

### 四项

| 项 | 做法 | 判据（层） |
|---|---|---|
| `vlut_runtime` | `QueryInterface` 取 `ID3D12VideoDevice5` 与 `ID3D12VideoProcessCommandList5`（后者在一张新建的视频处理命令列表上取），打印两个 `hr` 与所用运行时 | 要求本地运行时而装载的是系统运行时：本驱动 `FAIL reason=agility_core_not_loaded`；取不到两个接口时 `SKIP reason=runtime_no_lut`，其余三项不运行。运行时版本不是显卡能力，两层都打 `SKIP`。次序见下文"判定" |
| `vlut_caps` | 类 53（`D3D12_FEATURE_VIDEO_PROCESS_SUPPORT1`）对两组 CUSTOM 输入各查一次：R10G10B10A2 → R8G8B8A8（三维表的输出空间 RGB 全范围 BT.709）、P010 → R10G10B10A2（RGB 全范围 G2084 BT.2020）；两张表的格式依次是 R10G10B10A2 与 R8G8B8A8 | 置 `SUPPORTED`，查找表的四个出参为 0x7、1024、0x3、0xF（本驱动的取值） |
| `vlut_rgb` | 64×64 R8G8B8A8 输入，每像素 (4x, 4y, 128) 的慢速渐变；CSC 单位阵、一维表 `(i/1023)^2.2`、三维表 17³ 的 `(r², g·b, (r+g+b)/3)`，三线性与四面体各处理一次，读回与 CPU 参照比 | 每通道差不超过 2（8 位，本驱动的取值） |
| `vlut_yuv` | 64×64 NV12 常值，Y 128、U 64、V 192，输入颜色空间取 `CUSTOM`；CSC 单位阵、两张表单位映射，三维表的输出空间是 RGB 全范围 BT.709，输出 R8G8B8A8 | 每像素 (192, 64, 128)，每通道差不超过 1。通道映射 R = V、G = U、B = Y 与"复合级不做颜色空间换算"由规范规定 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Processing_LUT.md:18、367]；容差 1 是本驱动的取值 |

### 接口与结构

26100 的 SDK 头没有查找表这一代的类型与两个接口（接口止于 `ID3D12VideoDevice3`、能力号止于 47）。本组自带声明，逐字取自 `ext-src\ms-directx-headers-video-lut\d3d12video.h`（DirectX-Headers 的 `main`），整段包在 `__ID3D12VideoDevice5_INTERFACE_DEFINED__` 一项守卫里：有这一项的 SDK 也给出这一代全部类型，整段跳过。这与主程序自带 DXCore 接口定义是同一做法。设备接口的 `CreateVideoEncoderHeap1` 一个槽位以 `const void *` 收描述指针，因为 26100 没有这个槽位在来源中的参数类型 `D3D12_VIDEO_ENCODER_HEAP_DESC1`；其余槽位照来源的签名，槽位次序与个数不变。

查找表资源带 `VIDEO_PROCESS_1DLUT_ONLY`、`VIDEO_PROCESS_3DLUT_ONLY`：应用侧取值是 0x800 与 0x200（Agility SDK 的 `um\d3d12.h`），驱动一侧的 DDI 标志是 0x10000 与 0x4000（WDK 28000 的 `um\d3d12umddi.h`），运行时在两套之间换算。

### 图样、表与参照

- 输入图样只写进内存再上传：RGB 一项是渐变色块，YUV 一项是常值色块，都不建窗口、不在屏幕上绘制。
- 一维表 1024 项、三维表 17³ 个顶点；RGB 一项两张表都用 `R16G16B16A16_FLOAT`，YUV 一项都用 `R8G8B8A8_UNORM`。表按 `GetCopyableFootprints` 给的行距与片距排进上传缓冲（行距 256），一维表一行、三维表 17 层各 17 行；资源建好经复制队列上传，处理时在视频处理列表上转进 `VIDEO_PROCESS_READ`。
- 参照是探针内的同式函数：通道映射、CSC、一维表的均匀间隔插值、三维表的三线性与四面体，逐式照驱动的 `d3d12_video_lut_rules.h`。参照用的表值取上传到资源里的同一组字节（半精度的项按上传时的舍入读回），因此量化误差不计入容差。YUV 一项的两张表是单位映射，期望直接取 (192, 64, 128)。
- 两种插值各建一个处理器：插值模式在 `ConfigurationLUT` 里，建处理器时定下，每帧的配置必须与它逐字段相同。

### 一帧的步骤

1. 视频处理区域不支持：`vlut_runtime` 打 `SKIP reason=process_area hr=...` 并停止，两个接口没有取到，其余三项因 `g_vlut_rt=0` 各打一行说明与 `SKIP reason=runtime_no_lut`。类 53 没报出查找表：本驱动判 `FAIL`，别家显卡打 `SKIP reason=lut_not_reported`，这一项停止。`lut_not_reported` 只用在这一种情况。
2. 建视频处理与复制两条队列、输入与输出纹理、两张表（上传）。
3. `CreateVideoProcessor2`：输入流 `CUSTOM`、`ConfigurationLUT` 开 `ENABLE`、源与目标尺寸范围取能力回答的缩放范围（下限不超过实际尺寸）；输出流的格式与颜色空间按这一项给。
4. 视频处理列表：输出 `COMMON → VIDEO_PROCESS_WRITE`、输入与两张表 `COMMON → VIDEO_PROCESS_READ`；`ProcessFrames2`（`LUTMode` 的配置与建处理器时相同，CSC 单位阵，`UpdateFlags` 三个修改位全给）；各资源转回 `COMMON`；关列表、执行、等栅栏。
5. 输出经复制队列读回，逐像素与参照比。

### 输出行

明细行与其他视频组同形：`vlut_runtime` 一行 `ID3D12VideoDevice5 hr=... ID3D12VideoProcessCommandList5 hr=... core=<D3D12Core.dll 的全路径> sdk=<导出值或 none>`（`core=` 与 `sdk=` 取自建设备入口打印的 `D12P loader` 一行，不另取；视频处理区域不支持时先打 `skipped area_process=0 area_hr=...`）；`vlut_caps` 每组一行 `PROCESS_SUPPORT1 <组名> <格式>/CUSTOM <宽>x<高> -> <格式>/<空间> tables=<格式>/<格式> cs3d=<空间> hr=... support=... lut=0x.../<项数>/0x.../0x...`；`vlut_rgb` 与 `vlut_yuv` 各打一组 `table 1d format=... entries=... row=... bytes=...` 与 `table 3d format=... n=... row=... slice=... bytes=...`（`d12v_lut_data_open` 每项只建一次表，两行各只打印一次，不在插值的循环里），每次建处理器一行 `processor in=... out=... interp=...`（`vlut_rgb` 两个插值各建一次，共两行）。比对读数由 `d12v_own` 写出，只在判为不符时打印，相符（`PASS`）时不打印：`vlut_rgb` 是 `interp=<trilinear/tetrahedral> pixels=... beyond=... max_diff=... tolerance=... first=...`，`vlut_yuv` 是 `input=NV12/128,64,192 pixels=... beyond=... max_diff=... tolerance=... want=192,64,128 first=...`。

### 判定

- 判定次序：
  1. 程序要求应用本地的运行时（`d3d12probe-agility.exe` 编进了 `D3D12SDKVersion` 导出，或给了 `-agility`），而建设备入口记下的 `D3D12Core.dll` 是系统目录（`GetSystemDirectoryW`）下的那一份或没有装载：本驱动的适配器上 `vlut_runtime` 判 `FAIL reason=agility_core_not_loaded core=... sdk=...`，别家显卡上 `SKIP` 同一原因；其余三项不运行，`SKIP` 同一原因。这是生成驱动包或复制文件的错误，不能记成运行时不支持。应用本地的 `D3D12Core.dll` 缺失时 `d3d12.dll` 通常直接让建设备失败（`D3D12_ERROR_INVALID_REDIST`，0x887E0003），四项按建设备失败判，走不到这一条。
  2. 装上了要求的运行时（或程序本来就用系统运行时），两个接口取不到：`vlut_runtime` 与其余三项都打 `SKIP reason=runtime_no_lut`，明细行写两个 `hr` 与 `core=`、`sdk=`。这是运行时的版本，不是显卡的能力。
  3. 两个接口都取到：`PASS`，其余三项照下面的判定。
- 本驱动不报查找表：判 `FAIL`；别家显卡打 `SKIP reason=lut_not_reported`。
- 能力读数、两种插值与通道映射的读数是本驱动的取值：本驱动的适配器上判 `FAIL`，别家显卡写一行 `INFO driver_specific_value` 并打 `SKIP reason=driver_specific_value`。
- 建队列、建纹理、建表资源、建处理器、录制、执行或读回被拒：本驱动的适配器上 `FAIL`，别家显卡上 `SKIP`，明细行写哪一步与 `hr`。

## `-vaux`

D3D12 视频设计要求解码队列支持谓词、时间戳查询与历史缓冲，编码列表支持谓词、标记与时间戳。本组在解码、视频处理、编码三类视频队列上核对这些命令。某一类的视频区域不支持时这一类只打印、不判；三类都不支持时按"某一步被拒"判（`reason=video_area`）。

### 六项

| 项 | 做法 | 判据（层） |
|---|---|---|
| `vaux_queue` | 三类视频队列各建一条：空列表 `Close` 与执行、队列 `Signal` 后 CPU 等（5 秒）；队列 `Wait` 一个由 CPU 信号的栅栏后再 `Signal` 自己的栅栏，CPU 先等 50 毫秒、读完成值，再给那个栅栏信号并等（5 秒）；`Wait` 入队之后任何一步失败，都先给那个栅栏信号、等队列执行完再释放；打印各队列与参考队列（计算队列）的 `GetTimestampFrequency` | 各步 `S_OK`、等待在时限内、CPU 信号之前 `Wait` 之后的值没有完成（通用）；频率只打印 |
| `vaux_wbi` | 三类视频列表各录两次 `WriteBufferImmediate`：第一次两个值，模式 `DEFAULT` 与 `MARKER_IN`；第二次一个值，模式 `MARKER_OUT`。目的是一块 DEFAULT 堆缓冲（每类 16 字节一段），三类做完后在复制队列上拷进回读缓冲，逐个双字比。`D3D12_OPTIONS3` 的 `WriteBufferImmediateSupportFlags` 不含这一类时按"某一步被拒"判（`reason=write_buffer_immediate_support`） | 写入的值（通用） |
| `vaux_timestamp` | 三类列表各在一帧工作前后 `EndQuery(TIMESTAMP)`，同一张列表里解析到回读缓冲；执行前取参考队列（计算队列）与这条视频队列的 `GetClockCalibration`，执行后再取一次参考队列的。工作建不成的类别在空列表里写两个连续的时间戳 | 后一个不小于前一个（通用）；两个时间戳按视频队列的校准换到 CPU 时间轴后，落在执行前后两次参考队列校准的 CPU 时刻之间、误差不超过 10 毫秒（本驱动的取值；别家显卡上不符时打 `INFO driver_specific_value` 与 `SKIP reason=driver_specific_value`，字段写 `type=<类> cpu_us=<两值> outside <窗> +-10000`） |
| `vaux_decode_stats` | H.264 的四段向量（320×240）逐帧解码，每帧在 `DecodeFrame` 之后 `EndQuery(VIDEO_DECODE_STATISTICS)`，随即在同一张解码列表上解析；`main`（每帧一片，CABAC）与 `high`（每帧四片，CAVLC）两段再由第 0 帧造各种坏帧各解一次，最后解一次好的第 0 帧（`frame=good_after`）。坏帧的造法是纯逻辑 `d12v_pure_h264_bad`（`-vpure` 的 `vpure_h264_bad` 核对），每种坏帧解之前把码流缓冲里它之后的字节写 0，解之后打印输出的 CRC32。`main`：`inverted`、`truncated`、`first_mb`、`slice_type`、`slice_bytes`；`high`：`inverted`、`truncated`、`drop_first`、`drop_middle`、`drop_last`、`start_code`、`cut_middle` | 好帧与 `good_after` 的 `Status` 为 0（通用）；错误在片表或片头上、提交之前就能判出的五种（`first_mb`、`slice_type`、`slice_bytes`、`drop_first`、`start_code`）`Status` 不为 0（本驱动的取值；别家显卡上不符时打 `INFO driver_specific_value` 与 `SKIP reason=driver_specific_value`，字段写 `segment=<段> query=<n> <坏帧> frame Status=0 NumMacroblocksAffected=<n> want Status!=0`）；其余坏帧片头完好，能不能检出由解码核决定，只打印；码流中途解析失败判 `FAIL`。本驱动上给了 `-expect-h264 off` 时不解码，打 `SKIP reason=profile_not_reported profile=H264`。其余情形解码之前先查 `DECODE_PROFILES` 里有没有 H.264，判法同 `-vdec` 的 profile 一条：没有报出、且是别家显卡或本驱动上没给 `-expect-h264` 时不解码，打 `SKIP reason=profile_not_reported profile=H264`；本驱动上给了 `on` 而没有报出时判 `FAIL`。报出之后某段的 `DECODE_SUPPORT` 不支持，按"某一步被拒"判（`decode_support`）。不先查 profile 时，没有报出的 H.264 走到 `DECODE_SUPPORT` 不支持，同一读数在本驱动的适配器上判 `FAIL`、在别家显卡（含开发板上虚拟显示器的适配器）上判 `SKIP` |
| `vaux_resolve` | 重做前两项的工作，在最后一张列表里偏移 0 的解析之后，把全部查询再解析到另两块回读缓冲的偏移 8 与 72 处 | 与偏移 0 处的结果逐字节相同（通用）；时间戳与 `Status` 只打印。解码统计部分报没报 H.264 的判法同上一项：本驱动上给了 `-expect-h264 off`，或没有报出 H.264 而没给 `-expect-h264`（别家显卡不看开关）时打 `SKIP reason=profile_not_reported`，本驱动上给了 `on` 而没有报出时判 `FAIL` |
| `vaux_predication` | 三类列表：`SetPredication`（上传堆缓冲里的 64 位值 0 与 1，操作 `EQUAL_ZERO`）包住一帧工作，其后 `SetPredication(NULL)`；输出预先填 `0xA5` | 值 0 时工作被跳过、输出仍全是 `0xA5`；值 1 时正常执行：解码的 CRC 与向量相同，处理的块中心与 CPU 参照相符，编码写了码流（通用）。三类都没有工作时打 `SKIP reason=no_work` |

### 一帧工作

一帧工作复用各组的建法，录制在本组：

- 解码：公共解码路径打开 H.264 `main` 一段的会话，`d12v_h264_walk` 取第 0 帧（IDR）的 DXVA 与码流；码流在录制前经 `d12v_dec_stage` 拷入，列表上 `d12v_dec_record`。期望 CRC 取向量头第 0 帧的值。
- 视频处理：`-vproc` 的建法建一个 64×64 NV12 → B8G8R8A8（BT.601 有限范围）的处理器与纹理，录制照 `-vproc` 的一次 `ProcessFrames1`（一路输入、不旋转、无滤镜）。
- 编码：`-venc` 的协商与建对象（352×288、H.264 Main、CQP 26、CAVLC、POC 类型 2），输入纹理经复制队列上传第 0 帧的源图样；列表上照 `-venc` 的屏障录一次 IDR 的 `EncodeFrame`，码流从偏移 0 写，不写参数集，不解析元数据，不透明元数据在同一张列表里转回 `COMMON`。

工作建不成（例如别家显卡不报 H.264 编码，或协商不过）时，这一类写一行 `work=none reason="..."`，建立期间各组函数记下的结论撤回（工作本身由 `-vdec`、`-vproc`、`-venc` 判）：`vaux_timestamp` 与 `vaux_resolve` 改用空列表，`vaux_predication` 跳过这一类。

### 写法

- 查询解析的目的缓冲取回读堆：回读堆的资源始终处于 `COPY_DEST`，即 `ResolveQueryData` 要求的状态；目的偏移须是 8 的倍数 [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12graphicscommandlist-resolvequerydata.md:84-93]。解码统计每帧 `EndQuery` 后随即在同一张列表上解析，照 D3D12TranslationLayer 的 `VideoDecodeStatistics::EndQuery` [参考: ext-src\D3D12TranslationLayer\src\VideoDecodeStatistics.cpp:61-81]。
- 再解析放在同一张列表里，不另录一张只有 `ResolveQueryData` 的列表：电脑上的 NVIDIA 显卡在只录了 `ResolveQueryData` 的编码列表上，这一调用让进程访问冲突退出（解码与视频处理列表上不会）。
- `WriteBufferImmediate` 的目的要处于 `COPY_DEST` [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12graphicscommandlist2-writebufferimmediate.md:73]：DEFAULT 堆的缓冲由 `COMMON` 隐式提升，缓冲在任何队列上执行完都衰减回 `COMMON`，之后在直接队列上提升到 `COPY_SOURCE` 拷出。
- 谓词缓冲放上传堆："The source buffer can be in any heap type (default, upload, readback, custom)" [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\predication.md:33]；上传堆的资源处于 `GENERIC_READ`，其中含 `PREDICATION`（即 `INDIRECT_ARGUMENT`）。`EQUAL_ZERO`：缓冲值为 0 时其后的命令不执行。
- 预填 `0xA5`：解码输出层与处理输出纹理经复制队列上传；编码的码流缓冲是 CPU 常驻映射的自定义堆，由 CPU 直接填写。
- 时间戳换到 CPU 时间轴：`cpu_us = 校准的 CPU 计数 ÷ QPC 频率 × 10⁶ + (时间戳 − 校准的 GPU 计数) ÷ 队列频率 × 10⁶`（`d12v_pure_ts_cpu_us`）；参考队列两次校准的 CPU 计数换成微秒作窗的两端，两端各放宽 10 毫秒（`d12v_pure_ts_in_window`）。

## 一致性码流经 D3D12 解码

`-via d3d12` 把解码探针的共用帧循环（`vdecprobe_confrun.h`）接到本程序的公共解码路径上：建段、逐帧准备 DXVA、输出过程、裁剪与 MD5 都是帧循环的，本程序只做"建会话、提交一帧、读回一层"（`d3d12probe_vconf.h`）。帧循环要的建段与解析头在 `d3d12probe_vpure.h` 里按解码探针单测程序的次序包含纯逻辑区，本程序不链寄存器库、不用 D3DKMT 提交。

### 适配器

一次运行只用一个适配器：缺省取枚举次序里第一个本驱动的适配器，给了 `-Luid` 时取这个 LUID 的硬件适配器，都没有时这一段记 `error`，原因列出枚举到的各适配器（说明、厂商号、LUID、类型位、是不是本驱动）。

- 开发板上枚举到两个说明相同的 RK3588 适配器：一个是虚拟显示器的适配器（类型位 `0x342`，不支持渲染），一个是本驱动（类型位 `0x30b`）。本驱动的判别与 `-vdec` 相同（`d12v_pure_own_adapter`：说明含 RK3588、厂商号 `0x50434b52`、类型位不是间接显示且支持渲染），所以取到的是后一个。
- 不走 `-vdec` 的"每个硬件适配器各运行一次"：一次运行只写一行 `CONF`，运行脚本按一段一个进程取那一行。

### 资源模型

| 对象 | 怎样建 | 理由 |
|---|---|---|
| 解码会话 | 每个子段一个 `D12V_DEC`（`d12v_dec_open`），子段的会话留到段末 | 撞出可以跨子段读旧子段的表面（与直通方式相同） |
| 解码器堆 | 按子段内最大编码尺寸建，段内不重建；`MaxDecodePictureBufferCount` 是层数（H.264 子段帧数与 16 取小、HEVC 17、VP9 与 AV1 10） | 本驱动不置 `ALLOW_RESOLUTION_CHANGE_ON_NON_KEY_FRAME`（开发板实测 `config=0x3`），这时参考用的堆要与当前帧的堆是同一个；本驱动虽为 VP9 实现了跨堆参考，这里不依赖它。mesa 上游在这种情形下"只增不减"，用大的堆解小的帧 [参考: ext-src/mesa-main/src/gallium/drivers/d3d12/d3d12_video_dec.cpp:1218-1228] |
| 输出与参考 | 一块纹理数组，层号 = DXVA 表面号；参考表列出整个数组，`ppHeaps` 都是本子段的堆；输出子资源是表面号那一层 | 本驱动只报 Tier 1（开发板实测 `tier=1`），Tier 1 要求参考是纹理数组 [SDK: um\d3d12video.h 的 D3D12_VIDEO_DECODE_TIER_1]；与 `-vdec` 同一种组织 |
| 纹理尺寸 | 宽高按色度下采样取整，要求高度按 32 对齐（`ConfigurationFlags` 含 0x1）时纹理高再向上取整到 32 | 与 `-vdec` 相同（开发板实测 66 → 96、240 → 256、360 → 384、720 → 736）；读回后帧循环按这一帧的裁剪矩形取可见区 |
| 码流缓冲 | 子段内最大一帧的字节数向上取整到 256，每帧从偏移 0 放 | `CompressedBitstream.Offset` 要按 256 对齐 |
| 解码时转换 | 不开（`ConversionArguments.Enable` 为 `FALSE`），输出层就是参考层 | 本驱动不要求参考专用分配，输出与参考共用能直接读回；解码时转换由 `-vhist` 测，不在一致性测试里 |

场对的第二场与第一场是同一层：两次 `DecodeFrame` 写同一个输出子资源，第二场之后才读回。

### 别家显卡的小尺寸护栏

不是本驱动的适配器上，子段的解码宽或高小于 196 时不建任何对象，这一段记 `unsupported`，原因写尺寸与 196。`-vdec` 在电脑上的读数：NVIDIA GeForce RTX 4070 SUPER 对 66×66、160×90 在 `DECODE_SUPPORT` 里报支持，建解码器堆时设备被移除；能建堆的最小一段是 196×196。`-vdec` 的护栏是按段名的名单，文件码流的段名任意，名单覆盖不了，所以按尺寸判。本驱动的适配器上不设护栏（开发板上 66×66、160×90 都能解）。电脑名单因此有两段在两块显卡上都记 `unsupported`（176×144 的 `MR1_BT_A` 与最大 320×180 的 `vp90-2-21-resize_inter_320x180_5_1-2`）。

## 设计选择

| # | 本探针 | 参考的做法 | 理由 |
|---|---|---|---|
| 1 | 不访问 GPU 的纯逻辑核对放在组 `-vpure` 里 | 解码探针、编码探针各有单测程序 | 另建单测程序要改构建脚本的三处（程序表、只编 x64 的名单、编完即运行的名单）；纯逻辑规模小。代价：单测不在构建时自动运行，靠显式运行 `-vpure` |
| 2 | 判据用探针，不用上游 MFT 的单测 | 上游 MFT 自带单测 | 上游两个 MFT 单测要功能等级 12_1 与切片模式，本驱动不满足 |
| 3 | 能力的查询只用 1920×1080（AV1 另加 64×64）一种尺寸 | mesa 从 8K 到 64×64 逐档查，取支持的最大与最小尺寸 | 探针核的是"报出的格式在常用尺寸上可用"与本驱动的取值；尺寸上下限归各模块自己的测试 |
| 4 | 每帧解进一个纹理数组的一层，层号取 DXVA 的表面号，参考帧表列出整个数组 | mesa 按自己的 DPB 管理器分配；D3D12TranslationLayer 按应用给的表面 | 与解码探针 `-d3d11dec` 的数组组织同一口径，逐帧的期望可以直接复用；本驱动只报解码 Tier 1（参考帧须在纹理数组里） |
| 5 | HEVC 的 DXVA 取向量头里预填的结构 | 解码探针 `-d3d11dec` 同样取预填的结构 | 预填的结构就是 `vdecprobe_hevc.h` 的主机侧填出的，两条路交给驱动的 DXVA 相同 |
| 6 | 小尺寸段在别家显卡上不建对象（按段名的名单） | 解码探针 `-d3d11dec` 在别家显卡上无法创建解码器时跳过那一段 | 电脑上的 NVIDIA 显卡对 66×66 与 160×90 在 `DECODE_SUPPORT` 里报支持，建解码器堆时却移除设备；设备被移除会让整项判 `FAIL`、其后的段不再运行，而原因在显卡驱动。名单按段名列出，不按尺寸阈值推断，以免把别的尺寸一并略过 |
| 7 | 胶片颗粒段只在本驱动上判 | 解码探针的颗粒段在 D3D9、D3D11 上对别家显卡同样比 MD5 | 本探针的输出层即参考层、不开解码转换，这种布局下别家显卡把未加颗粒的帧写进输出层，向量的 MD5 含颗粒；本驱动上仍按向量的 MD5 判，与解码探针 `-av1` 组同一口径 |
| 8 | `-venc` 的解码回读用本程序的 D3D12 解码 | D3D12 视频的设计写经 D3D11 解码回读；编码探针 `-verify` 经 MF | 回读要按码流填 DXVA，解码组已经把解码探针的纯逻辑解析接到 D3D12 解码上，编码出的码流照同一条路解；不必另写 D3D11 设备与解码，也不必给构建脚本加 `d3d11.lib`。编码与解码是两个硬件单元，两边同错而互相抵消的可能可以不计 |
| 9 | 宿主的参数集不写 AUD 与 SEI | mesa 写 AUD、SEI、SPS、PPS（HEVC 另有 VPS） | AUD 与 SEI 不参与解码；`FrameStartOffset` 前只放参数集，解码回读的码流更短 |
| 10 | 编码配置只协商一次：本驱动的一组（CU 8～64、TU 4～32、深度 0/0）在前，mesa 的六组在后，取第一组 `IsSupported` 的 | mesa 只试它的六组 | 本驱动只收深度 0/0；先试它，电脑显卡与本驱动都能走到 |
| 11 | CBR 的码率误差只在本驱动上判，别家显卡打印 | — | 各家码率控制的算法不同，60 帧的短序列偏差没有通用的界；判据取本驱动码率控制的 ±10% |
| 12 | PSNR 下限只在本驱动上判，别家显卡上低于下限时打 `INFO driver_specific_value` 与 `SKIP reason=driver_specific_value` | 编码探针 `-verify` 对任何显卡都判 | D3D12 与 H.264、HEVC 规范都不规定编码质量；电脑 NVIDIA 显卡的 H.264 编码器对整帧小幅的色度变化有时不编残差（`venc_h264_cqp` 第 10 帧源图样的 U 是 104，解出的是 97.01），低于图样 A 的三档下限；偏差出自编码器，另行读回编码器自己的重建帧核对过 |
| 13 | `vproc_procamp`、`vproc_bob`、`vproc_deint_custom`、`vproc_deint_custom_order` 四项只在本驱动上判 | 解码探针 `-d3d11vp`、`-d3d11e2e` 对别家显卡同样判 `FAIL` | 前两项的期望按本驱动的滤镜定义与场取样算，电脑显卡的滤镜定义不同（解码探针 [testing.md](../vdecprobe/testing.md) 的电脑记录）；后两项所测的 `CUSTOM` 去隔行按定义属于实现专有模式（电脑上不同显卡报出的 `REFERENCE_INFO` 过去/将来帧数与插值算法各异）；判 `FAIL` 会让电脑上的结果混进与探针无关的失败 |
| 14 | 缩小一项取 128×128 → 96×96，源与目标矩形两项取 128×128、矩形边长 64 与 96 | 解码探针取 64×64 → 32×32，矩形边长 32 | 输出尺寸须在 `ScaleSupport.OutputSizeRange` 之内，电脑 NVIDIA 显卡报的下限是 64×64，建处理器时目标尺寸范围的下限取 32×32 时 `CreateVideoProcessor` 回 `E_INVALIDARG`（0x80070057）；缩小一半时 8×8 块在输出里只长 4 像素，块中心离块边只有 2 个输出像素，取样核比双线性宽的缩放器会把邻块的颜色带进块中心；缩到 3/4 时块长 6 像素，块中心离块边 3 个输出像素 |
| 17 | `-venc` 回读的 HEVC 片头解析（`d12v_venc_hevc_slice`）在本程序里按解码探针 `vdecvecgen_hevc.h` 的 `VdvhParseSlice` 重写 | 解码探针的向量生成器用 `VdvhParseSlice` | `vdecvecgen_hevc.h` 依赖 MF 与 D3D11，不能包含 |
| 18 | `-vres` 的平面视图一律取数组视图（`TEXTURE2DARRAY`、`ArraySize` 1），一份着色器同时读单层与三层纹理 | 单层纹理按 `TEXTURE2D` 建视图 | 三层纹理只能用数组视图读；单层纹理按数组视图读（`ArraySize` 1）同样成立，不必为两种形状各写一份着色器 |
| 19 | `vres_cpu` 与 `vres_refonly` 打 `SKIP` 而不判 `FAIL` | 通用项一律两层都判 | 自定义 `L0` 堆要求显存与系统内存在同一地址空间，本项核的是 CPU 读写的往返而不是堆本身的支持；参考专用的标志各家驱动取值不同（编码重建帧与解码 Tier 3 是否仍要求这个标志） |
| 15 | 视频处理的配置、图样与参照在 `d3d12probe_vpure.h` 里按 D3D12 的读写布局重写 | 解码探针的 `VppCfg`、`VppFillBuffer`、`VppExpect` 在 `vdecprobe_vp.h` 的 GPU 部分 | 那一部分依赖 D3D11，不能包含；块色、颜色矩阵、块中心、坐标逆变换与滤镜仍调纯逻辑段的同一组函数 |
| 16 | H.264 SPS 的高度裁剪写在 `frame_cropping_rect_bottom_offset` | D3D12 视频编码规范第 6.0.0 节的期望值表写在 `frame_cropping_rect_top_offset`，`bottom_offset` 为 0 [参考: ext-src\DirectX-Specs\d3d\D3D12_Video_Encoding_H264_HEVC.md:2607-2608] | 编码器把图像放在编码宽高的左上角，裁上边会丢掉图像的头几行；H.264 7.4.2.1.1 的裁剪矩形按下边裁才留下图像本身 |
| 20 | 直方图的分箱与范围取本驱动的口径：256 箱、解码器堆的 `DecodeWidth × DecodeHeight`、分箱取样值的高 8 位 | SDK 只说分箱数不小于 64 且是 2 的幂、计数位深不超过 32，没有写取哪一幅面与分箱算式 | 能力查询的入参是解码一侧的 profile、尺寸与格式，不含转换的输出；256 个分箱对 8 位样值是逐值一箱、对 10 位样值是每 4 个码值一箱。因此直方图的判据只在本驱动上判 |
| 21 | 转换的期望取原生输出的 2×2 平均、四舍五入 | 解码探针 `-d3d11e2e` 只比缩小后的块中心 | 2 倍缩小、像素中心的双线性取样等于 4 个源像素的等权平均；亮度容差 2/0.5、色度 2 覆盖经 RGB16F 中间缓冲往返一次的误差。缩放滤波是驱动的实现选择，这一项也只在本驱动上判 |
| 22 | 转换的参考纹理每次都给，不运行参考为空的一次 | DDI 说明写明参考不需要时可以给空 | DDI 说明约定的是运行时与驱动之间；API 说明没有写参考可以为空，运行时拒绝参考为空的 `DecodeFrame1`（见"转换的口径"）。驱动对参考为空的处理由驱动单测 `d3d12_video_dec_test` 核对 |
| 23 | `-vlut` 的接口与结构在探针里自带声明，应用侧的查找表资源标志写成 0x200 与 0x800 | 安装的运行时与 SDK 的头直接给出这些类型 | 26100 的 SDK 头没有 `ID3D12VideoDevice5`、`ID3D12VideoProcessCommandList5` 与查找表结构；头文件来自 DirectX-Headers（MIT），照来源逐字声明，守卫与主程序自带 DXCore 接口定义同一做法。资源标志的两套取值不同：应用侧 0x200、0x800，DDI 侧 0x4000、0x10000 |
| 24 | `-via d3d12` 每个子段一个解码器堆，按子段最大编码尺寸建 | FFmpeg 的 d3d12va 按帧的编码尺寸建堆，并要求 Tier 2 以上 [参考: ext-src/ffmpeg-libavcodec/libavcodec/d3d12va_decode.c:318-330 与 368-370] | 本驱动只报 Tier 1、不置非关键帧换分辨率，参考用的堆要与当前帧的堆是同一个 |
| 25 | `-via d3d12` 一次运行只用一个适配器，别家显卡按尺寸设护栏 | `-vdec` 对每个硬件适配器各运行一次，别家显卡的小尺寸按段名不建对象 | 一次运行只写一行 `CONF`；文件码流的段名任意，按名单覆盖不了 |

照参考、不另写理由的：能力查询的结构与入参照 mesa d3d12 驱动的 `d3d12_video_screen.cpp` 与 `d3d12_video_proc.cpp`；编码命令列表经 `ID3D12Device4::CreateCommandList1` 建 `ID3D12VideoEncodeCommandList2`（`d3d12_video_enc.cpp`）；解码的码流缓冲放 DEFAULT 堆、经上传缓冲拷入，屏障与帧参数的次序照 `d3d12_video_dec.cpp`；参考帧表的写法照 D3D12TranslationLayer 的 `VideoDecode.cpp` 与 `VideoReferenceDataManager.cpp`；编码的两条队列（一条 `EncodeFrame` 后信号，另一条等它、`ResolveEncoderOutputMetadata`）、`EncodeFrame` 前后的屏障、码流缓冲放 `GetCustomHeapProperties(READBACK)` 的自定义堆、不透明元数据放 DEFAULT 堆、解析后的元数据放 READBACK 堆照 `d3d12_video_enc.cpp` 与 `d3d12_bufmgr.cpp`，重建帧的资源标志照 `d3d12_video_buffer.cpp`；视频处理的能力查询、过去帧与将来帧的查询、建处理器的输入输出描述、`ProcessFrames1` 与它前后的 `VIDEO_PROCESS_READ`、`VIDEO_PROCESS_WRITE` 屏障照 `d3d12_video_proc.cpp`；解码统计查询每帧在 `DecodeFrame` 之后 `EndQuery` 一次、随即在同一张解码列表上解析照 D3D12TranslationLayer 的 `VideoDecodeStatistics.cpp`；平面格式的平面数与子资源号照 SDK 的子资源一页 [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\subresources.md:54-72]，拷贝布局取 `GetCopyableFootprints` 的回答。解码直方图与解码时转换的 `DecodeFrame1`、直方图缓冲从 `COMMON` 到 `VIDEO_DECODE_WRITE` 的转换与参考纹理的转换照 D3D12TranslationLayer 的 `VideoDecode.cpp` 第 776～813 行；直方图缓冲的允许资源标志与偏移 256 对齐照 SDK 的 `D3D12_VIDEO_DECODE_OUTPUT_HISTOGRAM` 一页。`-vres` 的自定义堆与 `WriteToSubresource` 的用法照 `-tex` 的 `tex_cpu`（同一种 `WRITE_BACK`、`L0` 堆，先 `Map` 再读写）。

## 没有可见画面

视频组全部离屏：不建窗口，不建交换链，不在屏幕上绘制任何内容。
