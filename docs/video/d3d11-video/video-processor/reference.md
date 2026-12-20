# 视频处理器参考

上级：[视频处理器](README.md)。本文列枚举器、能力、格式、颜色空间、矩形规则、状态缺省值与滤镜范围；原理见 [视频处理器的设计](design.md)。

## 枚举器

运行时按内容描述建枚举器（`CreateVideoProcessorEnum`），之后的格式查询、能力查询与处理器对象的建立都用它。

- `CalcPrivateVideoProcessorEnumSize` 回一个内容描述结构的大小。私有区只放这份描述，创建枚举器没有别的分配。
- `CreateVideoProcessorEnum` 核对描述，不符回 `E_INVALIDARG`，日志写对象、字段、读数与限值：
  - 四个边长（输入宽高、输出宽高）非零，且不超过本设备的两维纹理上限（`max_texture_2d_size`；处理器只在纹理上绘制）。屏没有给出上限时只核非零。
  - 输入帧率与输出帧率的分子、分母都非零。
  - `InputFrameFormat` 在三个枚举值之内，`Usage` 在三个枚举值之内。
  - 设备上没有视频对象时拒绝（软件屏不建视频对象）。
- 建成后把描述存进私有区。处理器对象与输入输出视图从这里取输入输出的格式、尺寸、帧率与用法，不再查询运行时。建成时写一行日志（四个边长、两个帧率、用法与帧格式），供板上核对运行时实际送来的描述。
- `DestroyVideoProcessorEnum` 清掉私有区。

## 状态入口

处理器对象由枚举器建立。`CalcPrivateVideoProcessorSize` 回私有区的大小（内容描述的副本、输出与 8 路输入的状态、建处理器时用的速率转换项、8 个 IEP2 会话指针、按对象计的原因位图）。`CreateVideoProcessor` 核 `hVideoProcessorEnum` 的私有区非空、`RateConversionCapsIndex` 小于 `RateConversionCapsCount`（没有 IEP2 时 1，有 IEP2 时 2），把枚举器的内容描述拷进私有区并写入全部缺省值与这一项的做法（自适应还是 bob）；不符写字段与取值，回 `E_INVALIDARG`。`DestroyVideoProcessor` 逐个销毁 IEP2 会话（先 CPU 等最后一个作业）后清掉私有区。状态入口只记值，绘制入口读取这些值。

### 输出

| 入口 | 记录的状态 | 核对 |
|---|---|---|
| `VideoProcessorSetOutputTargetRect` | 启用位与矩形 | 启用时矩形非空、非反向；按输出尺寸核对，超出部分绘制时裁掉 |
| `VideoProcessorSetOutputBackgroundColor` | 是否设置、YCbCr 或 RGBA、四个分量 | 指针非空 |
| `VideoProcessorSetOutputColorSpace` | 11.1 版颜色空间的 32 位值 | 指针非空；`Nominal_Range` 不得为保留值 3 |
| `VideoProcessorSetOutputAlphaFillMode` | 模式与流号 | 模式在 0～3；`SOURCE_STREAM` 时流号小于 8 |
| `VideoProcessorSetOutputConstriction` | 启用位、宽高 | 启用时宽高都大于 0 |
| `VideoProcessorSetOutputStereoMode` | 启用位 | 无；立体不报，照收 |
| `VideoProcessorSetOutputExtension` | 扩展已设置 | 指针非空；回 `S_OK`，不实现任何扩展 |
| `VideoProcessorGetOutputExtension` | 无 | 指针非空；出参清零，回 `E_NOTIMPL` |
| `VideoProcessorSetOutputColorSpace1`（2.0） | DXGI 色彩空间原值 | 保留值 4、自定义值与表外值拒绝 |
| `VideoProcessorSetOutputShaderUsage`（2.0） | 布尔值 | 无 |
| `VideoProcessorSetOutputHDRMetaData`（2.1） | 是否设置 | 类型在 0～2；大小为正是指针非空；HDR 不报，照收 |

### 每路输入

流号不小于 8 时经运行时的错误回调报 `E_INVALIDARG`，日志写入口、流号与上限。

| 入口 | 记录的状态 | 核对 |
|---|---|---|
| `VideoProcessorSetStreamFrameFormat` | 帧格式 | 枚举值 0～2 |
| `VideoProcessorSetStreamColorSpace` | 11.1 版颜色空间的 32 位值 | 指针非空；`Nominal_Range` 不得为保留值 3 |
| `VideoProcessorSetStreamOutputRate` | 输出速率、是否重复帧、自定义速率 | 枚举值 0～2；`CUSTOM` 时指针非空；`HALF` 与 `CUSTOM` 属帧率转换，照收不绘制 |
| `VideoProcessorSetStreamSourceRect` | 启用位与矩形 | 启用时矩形非空、非反向；是否越过输入表面在绘制时按该路输入视图的尺寸核对 |
| `VideoProcessorSetStreamDestRect` | 启用位与矩形 | 启用时矩形非空、非反向；按输出尺寸核对，超出部分绘制时裁掉 |
| `VideoProcessorSetStreamAlpha` | 启用位、平面 alpha | 值裁到 [0, 1]，非数按 1.0；原值越界时写一次 |
| `VideoProcessorSetStreamPalette` | 项数与项值 | 项数不超过 256；项数为正时指针非空；调色板不报，照收 |
| `VideoProcessorSetStreamPixelAspectRatio` | 启用位、源与目标比例 | 启用时两个指针非空且分子、分母都非零 |
| `VideoProcessorSetStreamLumaKey` | 启用位、下界与上界 | 启用时下界不大于上界；亮度键不报，照收 |
| `VideoProcessorSetStreamStereoFormat` | 启用位、格式、两个视图标志、翻转模式、单眼偏移 | 格式 0～7、翻转模式 0～2；立体不报，照收 |
| `VideoProcessorSetStreamAutoProcessingMode` | 布尔值 | 无 |
| `VideoProcessorSetStreamFilter` | 启用位与整数取值 | 序号小于 8；取值在范围外时记录原值并写范围，绘制时按范围裁；未报的滤镜照收 |
| `VideoProcessorSetStreamExtension` | 扩展已设置 | 指针非空；回 `S_OK`，不实现任何扩展 |
| `VideoProcessorGetStreamExtension` | 无 | 指针非空；出参清零，回 `E_NOTIMPL` |
| `VideoProcessorSetStreamRotation` | 启用位与旋转 | 枚举值 0～3 |
| `VideoProcessorSetStreamMirror`（2.0） | 启用位、水平翻转、垂直翻转 | 无 |
| `VideoProcessorSetStreamColorSpace1`（2.0） | DXGI 色彩空间原值 | 保留值 4、自定义值与表外值拒绝 |
| `VideoProcessorSetStreamHDRMetaData`（2.1） | 是否设置 | 类型在 0～2；大小为正是指针非空；HDR 不报，照收 |

能力不报的项（输出的立体模式，输入的调色板、亮度键、立体格式、HDR 元数据，输出速率的半速与自定义速率，未报的四个滤镜）每只视频处理器对象第一次出现时写一行原因，之后只计数；值照记，绘制时不使用。

## 能力

`GetVideoProcessorCaps` 按下面的值回答。位名取 `D3D11_1DDI_VIDEO_PROCESSOR_*_CAPS` [SDK: um/d3d10umddi.h:3229-3268]。

| 成员 | 取值 | 含义 |
|---|---|---|
| `DeviceCaps` | `0x1C` | RGB 范围转换 `0x4`、YCbCr 矩阵转换 `0x8`、标称范围 `0x10`；不报线性空间与 xvYCC |
| `FeatureCaps` | `0x2C1` | alpha 填充 `0x1`、旋转 `0x40`、流 alpha `0x80`、镜像 `0x200` |
| `FilterCaps` | `0xF` | 亮度、对比度、色调、饱和度 |
| `InputFormatCaps` | 0 | 不报 RGB 隔行、RGB 处理、RGB 亮度键与调色板隔行 |
| `AutoStreamCaps` | 0 | 不报自动流的降噪、去环、边缘增强等项 |
| `StereoCaps` | 0 | 不报立体 |
| `RateConversionCapsCount` | 1，IEP2 可用时 2 | 没有 IEP2 时一项 bob；有 IEP2 时第 0 项自适应、第 1 项 bob |
| `MaxInputStreams` | 8 | 最多 8 路输入 |
| `MaxStreamStates` | 8 | 最多 8 路流状态 |

### 查询入口

- `GetVideoProcessorCaps`：按上面的表回答。`pCaps` 为空时只写原因。
- `GetVideoProcessorRateConversionCaps`：没有 IEP2 时下标 0 回答 `PastFrames` 0、`FutureFrames` 0、`ConversionCaps` `0x2`（bob 去隔行）、`ITelecineCaps` 0、`CustomRateCount` 0；IEP2 可用时下标 0 回答 `PastFrames` 1、`FutureFrames` 1、`ConversionCaps` `0xE`（bob `0x2` | 自适应 `0x4` | 运动补偿 `0x8`），下标 1 回答起点的 bob 项（0、0、`0x2`）。下标不小于 `RateConversionCapsCount` 时出参清零并写原因，经运行时的错误回调报 `E_INVALIDARG`（入口本身无返回值）。IEP2 是否可用按 0xE08 读数、节点映射里的 `IEP2` 节点与 `VideoVpHw` 开关判定（`VideoCaps.h` 的 `Iep2Available`）；三个能力入口与 `CreateVideoProcessor` 共用同一个判定，设备首次查询时入口补一次与解码 profile 同一次的读，能力答复的项数与建处理器可接受的项数因此一致。
- `GetVideoProcessorCustomRate`：本驱动的 `CustomRateCount` 为 0，没有自定义速率。速率转换下标按与 `GetVideoProcessorCaps` 同一个计数核（越界时出参清零并报 `E_INVALIDARG`）；速率转换下标合法时，自定义速率下标一律不小于计数，出参清零、写一行原因，经运行时的错误回调报 `E_INVALIDARG`（入口本身无返回值）。
- `GetVideoProcessorFilterRange`：按下面的滤镜范围表回答。序号大于 7 时出参清零并报 `E_INVALIDARG`；四个不报的滤镜出参清零并写原因。
- `CheckVideoProcessorFormat`：按格式表回答支持位，表外格式回答 0 并写原因。
- `CheckVideoProcessorFormatConversion`（2.0）：两侧格式的方向相符、两侧色彩空间都能对照、色彩空间的类型与所在侧的格式一致时回答 `TRUE`，否则回答 `FALSE` 并写原因（格式、两个色彩空间与原因名）。
- `VideoProcessorGetBehaviorHints`（2.0）：回 0，即不报多平面叠加的旋转、缩放与颜色空间转换提示。`pBehaviorHints` 为空、或有输入流时 `pStreams` 为空，回 `E_INVALIDARG`。

拒绝行以 `video:` 开头，写入口、对象、字段与取值；同一原因只在首次与采样点写出。无返回值的入口经 `pfnSetErrorCb` 交 `E_INVALIDARG`，出参一律先清零。

## 滤镜范围

`GetVideoProcessorFilterRange` 对四个可调滤镜回答下面的范围；其余四个滤镜不报，范围全 0。

| 滤镜 | 支持 | 最小 | 最大 | 缺省 | 乘数 | 实际系数 |
|---|---|---|---|---|---|---|
| 亮度 `0` | 是 | -100 | 100 | 0 | 0.01 | -1.0～1.0 |
| 对比度 `1` | 是 | 0 | 200 | 100 | 0.01 | 0.0～2.0 |
| 色调 `2` | 是 | -180 | 180 | 0 | 1 | -180～180 度 |
| 饱和度 `3` | 是 | 0 | 200 | 100 | 0.01 | 0.0～2.0 |
| 降噪 `4` | 否 | 0 | 0 | 0 | 0 | — |
| 边缘增强 `5` | 否 | 0 | 0 | 0 | 0 | — |
| 变形缩放 `6` | 否 | 0 | 0 | 0 | 0 | — |
| 立体调整 `7` | 否 | 0 | 0 | 0 | 0 | — |

`SetStreamFilter` 的取值在闭区间内有效，越界的取值记录原值并写范围，绘制时按范围裁。未报的滤镜与大于 7 的滤镜序号写原因，绘制时不起作用。关闭滤镜（`Enable` 为 `FALSE`）时只清启用位：按运行时的文档，此时 `Level` 被忽略，既不核对也不记入状态。

## 格式表

格式值取 `DXGI_FORMAT` 的原值 [SDK: shared/dxgiformat.h:23、37、41、100-101、113、116-117、120]。

| 格式 | DXGI 值 | 输入 | 输出 | 类型 | 缺省范围类别 |
|---|---|---|---|---|---|
| `NV12` | 103 | 是 | 是 | YCbCr 4:2:0 平面 | 16～235 |
| `P010` | 104 | 是 | 否 | YCbCr 4:2:0 平面 | 16～235 |
| `YUY2` | 107 | 是 | 否 | YCbCr 4:2:2 打包 | 16～235 |
| `AYUV` | 100 | 是 | 否 | YCbCr 4:4:4 打包 | 16～235 |
| `B8G8R8A8_UNORM` | 87 | 是 | 是 | RGB 打包 | 全范围 |
| `B8G8R8X8_UNORM` | 88 | 是 | 是 | RGB 打包 | 全范围 |
| `R8G8B8A8_UNORM` | 28 | 是 | 是 | RGB 打包 | 全范围 |
| `R10G10B10A2_UNORM` | 24 | 是 | 是 | RGB 打包 | 全范围 |
| `R16G16B16A16_FLOAT` | 10 | 是 | 是 | RGB 浮点 | 由颜色空间决定 |

“缺省范围类别”是未设置颜色空间时的取值：YCbCr 按标称 16～235，定点 RGB 按全范围，浮点格式不预先固定，取设置的颜色空间。`SetStreamColorSpace1` 与 `SetOutputColorSpace1` 给出的范围覆盖这个类别。

`CheckVideoProcessorFormat` 的支持位由表里的输入与输出两列得出：只在输入列回 `0x1`，只在输出列回 `0x2`，两列都有回 `0x3`，表外格式回 0。

## 颜色空间对照

### 11.1 版结构

`D3D11_1DDI_VIDEO_PROCESSOR_COLOR_SPACE` 是一个 32 位字，低位起依次是 `Usage`（1 位）、`RGB_Range`（1 位）、`YCbCr_Matrix`（1 位）、`YCbCr_xvYCC`（1 位）、`Nominal_Range`（2 位）、保留（26 位）[SDK: um/d3d10umddi.h:3449-3457]。各字段的缺省是 0 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_video_processor_color_space]。

| 位段 | 取值 | 含义 | 对照到 vl |
|---|---|---|---|
| `Usage` | 0 / 1 | 播放 / 视频处理 | 只记录，不改变矩阵与范围 |
| `RGB_Range` | 0 / 1 | 全范围 0～255 / 限范围 16～235 | `RGB` 时取 `FULL` / `REDUCED` |
| `YCbCr_Matrix` | 0 / 1 | ITU-R BT.601 / BT.709 | `SMPTE170M` / `BT709` |
| `YCbCr_xvYCC` | 0 / 1 | 常规 / 扩展 YCbCr | 记下该位；能力不报 xvYCC，按常规处理 |
| `Nominal_Range` | 0 | 未定，按 16～235 | `REDUCED` |
| `Nominal_Range` | 1 | 16～235 | `REDUCED` |
| `Nominal_Range` | 2 | 0～255 | `FULL` |
| `Nominal_Range` | 3 | 保留 | 写原因拒绝；RGB 格式同样拒绝 |

11.1 版结构没有原色与传输特性字段。YCbCr 的原色按矩阵取 BT.601 或 BT.709，RGB 取 BT.709；传输特性都取 GAMMA22。YCbCr 的色度采样位置取水平左、垂直居中。

色度采样位置在取样时的用法见"色度采样位置与取样"。

### 2.0 的 DXGI 色彩空间

`D3DDDI_COLOR_SPACE_TYPE` 的原值 [SDK: shared/d3dukmdt.h:938-966]。矩阵栏里的“BT601”对应 vl 的 `SMPTE170M`，“BT2020-NCL”对应 `BT2020_NCL`；“PQ”是 `SMPTE2084`，“HLG”是 `ARIB_STD_B67`，“G24”取 vl 的 `BT709` 一档。

颜色管线把 vl 的 `BT709` 一档按 BT.1886 换算（2.4 次幂），正是 G24 的曲线；G22 取 `GAMMA22`。两侧都是 2.0 版色彩空间、有效原色或传输特性不同时，颜色管线做原色与传输特性的换算；有效原色把 `SMPTE170M` 按 `BT709` 取，BT.601 与 BT.709 之间只换矩阵系数与范围、不换原色。有一侧是 HLG 时写原因拒绝（`reason=7`，见 [视频处理器的设计](design.md) 的"颜色管线"）。

原色栏里的“BT601”同样取 vl 的 `SMPTE170M`，与矩阵栏一致。vl 的原色矩阵（`vl_csc_get_primaries_matrix`）只处理 `SMPTE170M`、`SMPTE240M`、`BT709` 与 `BT2020`，没有 `BT470BG`。画原色换算时 `SMPTE170M` 按有效原色当 `BT709` 取（BT.601 与 BT.709 之间不换原色），两两之间的矩阵见 [视频处理器的设计](design.md) 的"颜色管线"。

采样位置栏的“中、中（图像采样）”即枚举名里的 `NONE`：U、V 平面相对 Y 不偏移，水平与垂直都居中，用于 MPEG1 与 JPG；`LEFT` 是水平左、垂直居中，`TOPLEFT` 是水平左、垂直上 [网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgicommon/ne-dxgicommon-dxgi_color_space_type]。

| 值 | 名称（去掉 `D3DDDI_COLOR_SPACE_` 前缀） | 类型 | 范围 | 矩阵 | 原色 | 传输 | 采样位置 |
|---|---|---|---|---|---|---|---|
| 0 | `RGB_FULL_G22_NONE_P709` | RGB | 全 | RGB | BT709 | G22 | — |
| 1 | `RGB_FULL_G10_NONE_P709` | RGB | 全 | RGB | BT709 | 线性 | — |
| 2 | `RGB_STUDIO_G22_NONE_P709` | RGB | 限 | RGB | BT709 | G22 | — |
| 3 | `RGB_STUDIO_G22_NONE_P2020` | RGB | 限 | RGB | BT2020 | G22 | — |
| 4 | `RESERVED` | — | — | — | — | — | 拒绝 |
| 5 | `YCBCR_FULL_G22_NONE_P709_X601` | YCbCr | 全 | BT601 | BT709 | G22 | 中、中（图像采样） |
| 6 | `YCBCR_STUDIO_G22_LEFT_P601` | YCbCr | 限 | BT601 | BT601 | G22 | 左、中 |
| 7 | `YCBCR_FULL_G22_LEFT_P601` | YCbCr | 全 | BT601 | BT601 | G22 | 左、中 |
| 8 | `YCBCR_STUDIO_G22_LEFT_P709` | YCbCr | 限 | BT709 | BT709 | G22 | 左、中 |
| 9 | `YCBCR_FULL_G22_LEFT_P709` | YCbCr | 全 | BT709 | BT709 | G22 | 左、中 |
| 10 | `YCBCR_STUDIO_G22_LEFT_P2020` | YCbCr | 限 | BT2020-NCL | BT2020 | G22 | 左、中 |
| 11 | `YCBCR_FULL_G22_LEFT_P2020` | YCbCr | 全 | BT2020-NCL | BT2020 | G22 | 左、中 |
| 12 | `RGB_FULL_G2084_NONE_P2020` | RGB | 全 | RGB | BT2020 | PQ | — |
| 13 | `YCBCR_STUDIO_G2084_LEFT_P2020` | YCbCr | 限 | BT2020-NCL | BT2020 | PQ | 左、中 |
| 14 | `RGB_STUDIO_G2084_NONE_P2020` | RGB | 限 | RGB | BT2020 | PQ | — |
| 15 | `YCBCR_STUDIO_G22_TOPLEFT_P2020` | YCbCr | 限 | BT2020-NCL | BT2020 | G22 | 左、上 |
| 16 | `YCBCR_STUDIO_G2084_TOPLEFT_P2020` | YCbCr | 限 | BT2020-NCL | BT2020 | PQ | 左、上 |
| 17 | `RGB_FULL_G22_NONE_P2020` | RGB | 全 | RGB | BT2020 | G22 | — |
| 18 | `YCBCR_STUDIO_GHLG_TOPLEFT_P2020` | YCbCr | 限 | BT2020-NCL | BT2020 | HLG | 左、上 |
| 19 | `YCBCR_FULL_GHLG_TOPLEFT_P2020` | YCbCr | 全 | BT2020-NCL | BT2020 | HLG | 左、上 |
| 20 | `RGB_STUDIO_G24_NONE_P709` | RGB | 限 | RGB | BT709 | G24 | — |
| 21 | `RGB_STUDIO_G24_NONE_P2020` | RGB | 限 | RGB | BT2020 | G24 | — |
| 22 | `YCBCR_STUDIO_G24_LEFT_P709` | YCbCr | 限 | BT709 | BT709 | G24 | 左、中 |
| 23 | `YCBCR_STUDIO_G24_LEFT_P2020` | YCbCr | 限 | BT2020-NCL | BT2020 | G24 | 左、中 |
| 24 | `YCBCR_STUDIO_G24_TOPLEFT_P2020` | YCbCr | 限 | BT2020-NCL | BT2020 | G24 | 左、上 |
| `0xFFFFFFFF` | `CUSTOM` | — | — | — | — | — | 拒绝 |

表外的值写原因拒绝。2.0 的 `CheckVideoProcessorFormatConversion` 在两侧格式支持方向相符、两侧颜色空间都能对照、颜色空间的类型（YCbCr 或 RGB）与所在侧的格式相符时回答支持；类型不符的（例如 NV12 配 RGB 色彩空间）按原因拒绝。矩阵、原色与传输特性的组合不另设限制。绘制与能力查询的口径不同：绘制对类型不符不拒绝，按该格式 11.1 版缺省画（见 [视频处理器的设计](design.md) 的"颜色空间"），每个进程第一次画写一行说明。

## 矩形规则

| 矩形 | 未启用时 | 启用时的要求 | 越界处理 |
|---|---|---|---|
| 源矩形 | 读整幅输入表面 | 非空、四个边都在输入表面内 | 空、反向、越界写原因拒绝 |
| 目标矩形 | 空矩形，不向输出写数据 | 非空 | 超出输出表面的部分裁掉；整块在外时不绘制 |
| 输出目标矩形 | 写整幅输出表面 | 非空 | 超出输出表面的部分裁掉；整块在外时不绘制 |

- 源矩形按旋转前的坐标给出；目标矩形按旋转后的坐标给出。
- 90 度与 270 度旋转交换这一路输出的宽高（目标矩形的宽高），输出表面的尺寸不变。
- 次序是旋转、镜像、源矩形裁剪；镜像在输出坐标下定义。
- 目标矩形裁剪后是缩放区域（整幅源缩放到它），输出目标矩形当裁剪框；两者不相交时不绘制。
- 源矩形换算成归一化取样坐标时以被采样纹理第一个平面的宽高为分母；带 `BIND_DECODER` 的纹理按 16 行对齐，分母是对齐后的高度（1080 行的内容为 1088）。翻转按旋转换轴：0 度与 180 度时水平翻转交换 `u` 的两端、垂直翻转交换 `v` 的两端；90 度与 270 度时输出水平轴对应输入垂直轴，水平翻转交换 `v` 的两端、垂直翻转交换 `u` 的两端。

## 绘制时的换算

### 四项滤镜进颜色矩阵

四个可调滤镜不单独占一趟绘制，而是并进这一路的颜色矩阵：矩阵先做颜色空间与范围的换算，滤镜作用在它输出的 RGB 上。次序是色调、饱和度、对比度、亮度。

- 色调与饱和度在 BT.601 的亮度与色差上做：`Y = 0.299R + 0.587G + 0.114B`，`Cb = (B − Y) / 1.772`，`Cr = (R − Y) / 1.402`。色调把 `(Cb, Cr)` 按角度旋转（`Cb' = Cb·cosθ − Cr·sinθ`，`Cr' = Cb·sinθ + Cr·cosθ`），饱和度以亮度为轴缩放（`C' = L + s·(C − L)`），都换回 RGB。
- 对比度以 0.5 为中心缩放：`out = contrast·in + 0.5·(1 − contrast)`。
- 亮度直接加到三个分量上：`out = in + brightness`。
- 亮度权重固定取 BT.601，与这一路的矩阵系数无关。滤镜的幅度由驱动自定（见上面的范围表），固定一套权重使同一取值在任何输入上得到同样的画面变化。
- 例：纯红 `(1, 0, 0)` 在饱和度 0 时变成 `(0.299, 0.299, 0.299)`；色调 90 度时变成 `(0.0625, 0.5915, -0.5870)`，色调 180 度时变成 `(-0.402, 0.598, 0.598)`。超出 [0, 1] 的分量由输出格式换算时夹到范围。
- 未启用或未报的滤镜取中性值（亮度 0、对比度 1、色调 0、饱和度 1）；未报的四个滤镜记下启用状态但不参与。

### 去隔行与选场

按建处理器时的速率转换项（第 0 项自适应、第 1 项 bob；没有 IEP2 时只有一项 bob）、每路输入的帧格式、本次调用的 `OutputIndex` 与参考帧数选，判定在公共层（`VideoProcessorState.h` 的 `ResolveDeinterlaceHw`）。

按 bob 项建（或按自适应项建但这一帧退回 bob）：

| 帧格式 | `OutputIndex` 0 | `OutputIndex` 1 |
|---|---|---|
| 逐行 | 不处理 | 拒绝（第二场不存在） |
| 顶场优先 | 取顶场 | 取底场 |
| 底场优先 | 取底场 | 取顶场 |

- 按 bob 项建时 `PastFrames` 或 `FutureFrames` 非 0 按原因拒绝（这一项没有多帧去隔行）；按自适应项建时不拒绝（退回 bob 时参考帧不参与绘制，`OutputIndex` 仍不能大于 1）。
- 帧格式不在三个值之内、`OutputIndex` 大于 1 都按原因拒绝。
- 按自适应项建、隔行、过去与将来帧数都不小于 1、IEP2 可用、输入是 NV12、宽高在 1～1920 × 1～1088 之内时交 IEP2：一次作业读上一帧、当前帧、下一帧，写顶场帧与底场帧，`OutputIndex` 0、1 各取一块（底场优先时对调，与 bob 的取场规则相同）；过去帧取 `pPastSurfaces` 的最后一项、将来帧取 `pFutureSurfaces` 的第一项。其余隔行情形退回 bob，原因写 `video: deint fallback stream=<n> reason=<refs-missing | hw-unavailable | format | size> …`。作业本身失败时这一帧按 bob 画，不回错。
- 取一场时只取这一场的行，在场内线性插值补出整帧。场号 `f`：顶场 0，底场 1。九种输入格式都按场取行。

| 量 | 取值 |
|---|---|
| 这一场序号 k 的行 | 帧里的第 `2k + f` 行，行中心在帧行坐标 `2k + f + 0.5` |
| 输出像素在场里的位置 | `q = (p − f − 0.5) / 2`，`p` 是它的帧行坐标 |
| 取的两行 | 序号 `floor(q)` 与 `floor(q) + 1`，后一行的权重是 `q` 的小数部分 |
| 序号的范围 | `[0, floor((有内容的行数 − 1 − f) / 2)]`，越界的序号夹到边界 |
| 色度 | 用色度所在平面的行数另算一遍。4:2:0 的色度第 c 行属于第 `c & 1` 场 |

| 输入（内容行数） | 场 | 可取的行 | 最后一行 |
|---|---|---|---|
| 64 行，亮度 | 顶场 | 0、2、…、62 | 62 |
| 64 行，亮度 | 底场 | 1、3、…、63 | 63 |
| 64 行的 NV12，色度 32 行 | 顶场 / 底场 | 0、2、…、30 / 1、3、…、31 | 30 / 31 |
| 1080 行（纹理 1088 行），亮度 | 顶场 / 底场 | 到 1078 / 到 1079 | 1078 / 1079 |
| 1080 行的 NV12，色度 540 行（纹理 544 行） | 顶场 / 底场 | 到 538 / 到 539 | 538 / 539 |

### 色度采样位置与取样

颜色空间对照出的色度采样位置决定 NV12、P010 输入的色度取样坐标相对亮度的偏移（按纹理坐标）：

| 采样位置 | 水平偏移 | 垂直偏移 |
|---|---|---|
| 水平左、垂直居中（11.1 版颜色空间；2.0 色彩空间里带 `_LEFT_` 的各值） | `0.5 / 纹理宽` | 0 |
| 水平左、垂直上（带 `_TOPLEFT_` 的各值） | `0.5 / 纹理宽` | `0.5 / 纹理高` |
| 水平与垂直都居中（值 5，图像采样） | 0 | 0 |

- `0.5 / 纹理宽` 是四分之一个色度纹素：色度样本与偶数列的亮度样本重合时，比居中靠左半个亮度像素。
- YUY2、AYUV 与 RGB 输入不偏移。
- 隔行输入只用水平偏移。
- 偏移为 0 与不为 0 的逐行输入用同一个图层着色器，偏移经常量缓冲的第 9 项传入。
- 输出是 NV12 时，色度一趟从中间表面取样的位置按输出颜色空间的采样位置偏移（`OutputChromaSampling`），水平左时取到偶数列与它右边一列的中点偏左半个像素的位置。

取样坐标的分母是第一个分量所在纹理这一级的宽高（一个纹素一个像素）：

| 输入格式 | 第一个平面 | 分母的宽 | 分母的高 |
|---|---|---|---|
| `NV12`、`P010` | 亮度平面，一个纹素一个像素 | 平面的纹素数 | 平面的行数（解码表面含对齐行） |
| `YUY2` | 全宽的 `R8G8_R8B8_UNORM` 取样别名，一个纹素一个像素 | 别名的宽（等于像素宽） | 别名的行数 |
| `AYUV` 与五种 RGB | 一个纹素一个像素 | 平面的纹素数 | 平面的行数 |

### 输入分量的取法

绘制层把一个输入拆成三个分量交给颜色矩阵。每个分量是一张采样视图，只看输入视图指到的那一层（`FirstArraySlice`）；输入视图跨多层时按原因拒绝：

| 输入格式 | 第一个分量（Y 或 R） | 第二个（U 或 G） | 第三个（V 或 B） |
|---|---|---|---|
| `NV12`、`P010` | 平面 0，通道 x | 平面 1，通道 x | 平面 1，通道 y |
| `AYUV` | 平面 0，通道 z | 平面 0，通道 y | 平面 0，通道 x |
| `YUY2` | 全宽别名，通道 y（这个像素的亮度） | 全宽别名，通道 z（Cb） | 全宽别名，通道 x（Cr） |
| `B8G8R8A8_UNORM`、`B8G8R8X8_UNORM` | 平面 0，通道 x | 通道 y | 通道 z |
| `R8G8B8A8_UNORM`、`R10G10B10A2_UNORM`、`R16G16B16A16_FLOAT` | 平面 0，通道 x | 通道 y | 通道 z |

`YUY2` 的取样别名是 `R8G8_R8B8_UNORM`（panfrost 按 YUYV8 做 4:2:2 还原色度），取样返回的次序由硬件的 YUV swizzle 决定：开发板实测是 x=Cr、y=Y、z=Cb，不按内存字节序的 Y0、U、V，表里的通道按实测次序取。

### 输出

- RGB 输出（`B8G8R8A8`、`B8G8R8X8`、`R8G8B8A8`、`R10G10B10A2`、`R16G16B16A16_FLOAT`）：背景层铺满输出目标矩形并按填充模式写输出 alpha，然后按流号把每一路叠上去，最多 8 路；`SOURCE_STREAM` 指定的一路带 alpha 时再画一遍只写 alpha。输出 alpha 的取值见 [视频处理器的设计](design.md) 的"alpha 填充"。
- `NV12` 输出：背景与各路（最多 8 路）先合成到与输出目标矩形同尺寸的 `R16G16B16A16_FLOAT` 中间表面（与输出同原色、同传输特性的全范围 RGB），再按输出颜色空间的矩阵系数与范围画亮度、色度两趟。全部输入格式都经两侧的矩阵与范围换算。NV12 没有 alpha 通道，按不透明显示：平面 alpha 仍然混合，要写小于 1 的 alpha 填充不生效，写一次原因；要写 1 的填充（缺省的 `OPAQUE` 即是）与 `DESTINATION` 不计。
- `SOURCE_STREAM` 的流号按固定 8 项流状态判，小于 `MaxStreamStates`（8）即合法。该流不在本次调用的流数组内时按"这一路本次没有画"处理，输出目标矩形里的 alpha 不改；流号不小于 8 时整帧按原因拒绝。
- 背景色两种形式都接受，都换成绘制目标一侧的颜色（`BackgroundTargetColor`）：`YCbCr` 背景按背景色所在 YCbCr 侧的矩阵系数与标称范围换成全范围 RGB，RGBA 背景按全范围 RGB 取，再按绘制目标的范围编码（NV12 输出的绘制目标是中间表面，随后与各路一起写成 Y、Cb、Cr）。颜色空间字给不出 YCbCr 系数时按 11.1 版缺省 BT.601 限范围换算，并写一次说明。驱动自行换算，不按输出类型拒绝。
- 颜色空间选一版：取应用最后一次设的那一版（11.1 版的 `SetOutputColorSpace`、`SetStreamColorSpace` 或 2.0 版的 `SetOutputColorSpace1`、`SetStreamColorSpace1`）；两版都没设过时按 11.1 版的缺省（全 0）。
- 滤镜在全部输入与输出组合上生效：并在颜色管线的解码半之后，作用在全范围的 RGB 上（见 [视频处理器的设计](design.md) 的"颜色管线"）。
- 日志：每个拒绝写对象、字段与取值，同一原因只写第一行、之后计数；每种输入格式、输出格式、趟与着色器的组合第一次绘制写一行 `draw`；2.0 版色彩空间的类型与所在侧格式不符时按该格式 11.1 版缺省画、不拒绝，每个进程第一次画写一行 `ColorSpace1 0x… is an <RGB|YCbCr> type on format <f>: drawn with the 11.1 default of the format`（流一侧带 `stream=<流号>`，输出一侧写 `output`），此后只计数；`DestroyVideoDevice` 写一行合计，含各拒绝原因的次数、未生效的次数与实际发出的背景层、图层趟数。字段见 [视频处理器](README.md) 的"排障"。

## 状态缺省值

值取自运行时文档；文档没有写缺省的字段按零值或本文档的取值，标 `[推断]`。

### 输出

| 状态 | 缺省 | 依据 |
|---|---|---|
| 目标矩形 | 未启用，写整幅输出表面 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetoutputtargetrect] |
| 背景色 | 未设置；按黑色不透明 `(0, 0, 0, 1)` | 运行时文档没有写缺省颜色，本文档取值 `[推断]` |
| 输出颜色空间 | 全 0：播放、RGB 全范围、BT.601、常规 YCbCr、标称未定 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_video_processor_color_space] |
| alpha 填充模式 | `OPAQUE`（0）；流号 0 `[推断]` | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetoutputalphafillmode] |
| 收缩 | 未启用 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetoutputconstriction] |
| 立体模式 | 单眼 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetoutputstereomode] |
| 输出颜色空间 1（2.0） | `RGB_FULL_G22_NONE_P709`（0） | 文档没有单列缺省 `[推断]` |
| 着色器用途（2.0） | 假 | 文档没有单列缺省 `[推断]` |
| HDR 元数据（2.1） | 未设置 | 能力不报 HDR `[推断]` |
| 扩展状态 | 未设置 | 文档没有单列缺省 `[推断]` |

### 每路输入

| 状态 | 缺省 | 依据 |
|---|---|---|
| 帧格式 | `PROGRESSIVE`（0） | 文档没有单列缺省，按枚举 0 `[推断]` |
| 输入颜色空间 | 全 0，与输出的颜色空间结构相同 | 文档没有单列缺省，按全 0 `[推断]`；结构见 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreamcolorspace] |
| 输出速率 | `NORMAL`（0），不重复帧，自定义速率 0/0 | 文档没有单列缺省 `[推断]` |
| 源矩形 | 未启用，读整幅输入 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreamsourcerect] |
| 目标矩形 | 未启用，空矩形，不写数据 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreamdestrect] |
| 平面 alpha | 未启用；值 1.0 `[推断]` | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreamalpha] |
| 调色板 | 0 项 | 文档没有单列缺省 `[推断]` |
| 像素宽高比 | 未启用，源与目标都 1:1 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreampixelaspectratio] |
| 亮度键 | 未启用，下界 0、上界 1 | 文档没有单列缺省 `[推断]` |
| 立体格式 | 未启用，`MONO`（0） | 文档没有单列缺省；实际收到 0 `[推断]` |
| 自动处理 | 真 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreamautoprocessingmode] |
| 滤镜 | 未启用 `[推断]`；亮度 0、对比度 100、色调 0、饱和度 100 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11videocontext-videoprocessorsetstreamfilter] 与本页滤镜范围 |
| 旋转 | 未启用，`IDENTITY`（0） | 文档没有单列缺省；实际收到 0 `[推断]` |
| 镜像（2.0） | 未启用，不翻转 | [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11_1/nf-d3d11_1-id3d11videocontext1-videoprocessorsetstreammirror] 没有单列缺省 `[推断]` |
| 输入颜色空间 1（2.0） | `RGB_FULL_G22_NONE_P709`（0） | 文档没有单列缺省 `[推断]` |
| HDR 元数据（2.1） | 未设置 | 能力不报 HDR `[推断]` |
| 扩展状态 | 未设置 | 文档没有单列缺省 `[推断]` |

## 易错的口径

- **AYUV 的字节序**：`DXGI_FORMAT_AYUV` 在内存里的顺序是 V、U、Y、A；按 `R8G8B8A8_UNORM` 视图读出时 V 在 R、U 在 G、Y 在 B、A 在 A。按 A、Y、U、V 或 Y、U、V、A 排列读写都会得到错误的通道；驱动按 DXGI 的定义处理。依据是微软 `Recommended 8-Bit YUV Formats` 的 AYUV 内存布局图 [网页: https://learn.microsoft.com/en-us/windows/win32/medfound/recommended-8-bit-yuv-formats-for-video-rendering] 与 D3D11.3 功能规范 §5.3.11 的视图映射（V→R8、U→G8、Y→B8、A→A8）[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:3453]。YUY2 的打包顺序是 Y0、U、Y1、V。
- **FP16 的标称范围**：`R16G16B16A16_FLOAT` 不按固定的全范围处理。范围由设置的颜色空间决定：RGB 全范围时值 0～1 对应该范围的起止，限范围时按 16～235 换算。未设置颜色空间时按缺省的全范围。
- **FP16 输出的线性化**：驱动收到的两侧颜色空间都是 2.0 版、输出为 `RGB_FULL_G10_NONE_P709` 时，片元着色器按输入的传输特性解码（`G22` 按 2.2 次幂）、再按线性编码，输出线性光（`ToneConversionNeeded`，日志 `shader=frame-tone`）；输出为 `G22` 或任一侧是 11.1 版颜色空间时不线性化。应用只调用 11.1 版 `VideoProcessorSetOutputColorSpace` 时，驱动收到的输出颜色空间由 D3D11 运行时决定：开发板实测只设 11.1 版颜色空间时 FP16 输出读到线性光（128 读到 56、191 读到 135），驱动日志写 `shader=frame-tone`，即驱动收到的是 2.0 版的 `RGB_FULL_G10_NONE_P709`；本机查不到微软对这一换算的原文。两侧显式设 2.0 版颜色空间时结果由输出的传输特性决定，开发板实测输出 `G22` 不线性化、输出 `G10` 按 2.2 次幂线性化（vdecprobe 的 `vp_fp16_out` 与 `vp_fp16_out_g10` 都通过）。
