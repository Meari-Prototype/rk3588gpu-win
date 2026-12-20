# 格式表与格式能力的参考

上级：[格式表与格式能力](README.md)。换算规则、能力来源与两个入口的判定规则见 [design.md](design.md)。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `d3d12_format_to_pipe` | 换算、视图与缓冲模块 | 入：`DXGI_FORMAT`。返回 `enum pipe_format` | 没有对应项时返回 `PIPE_FORMAT_NONE` |
| `d3d12_format_element_bytes` | 缓冲与建资源模块 | 入：`DXGI_FORMAT`。返回一个块的字节数 | 没有对应项或块位数为 0 时返回 0 |
| `d3d12_format_vertex_pipe` | 顶点输入翻译、顶点缓冲能力判定 | 入：`DXGI_FORMAT`。返回 `enum pipe_format` | 顶点取数格式：47 个允许取值回答取数的 pipe 格式，`B8G8R8X8_UNORM`（88）回答 `PIPE_FORMAT_B8G8R8_UNORM`，表外的取值与 `DXGI_FORMAT_UNKNOWN` 回答 `PIPE_FORMAT_NONE`；允许表见[顶点输入的参考](../../gfx-shaders/input-layout/reference.md) |
| `d3d12_format_vertex_buffer_supported` | `pfnCheckFormatSupport` 的 `VERTEX_BUFFER` 位、图形管线状态建管线时被读取元素的判定 | 入：设备、`DXGI_FORMAT`、入口名（写日志用）。返回真假 | 取数格式为 `PIPE_FORMAT_NONE` 时回答假（不写日志）；经后端表 `format_features` 取取数格式的缓冲特性，含 `VERTEX_BUFFER` 回答真；后端缺项或查询失败回答假并写一次原因（格式、取数格式与返回值） |
| `d3d12_format_resource_pipe` | 建资源、布局与视图模块 | 入：`DXGI_FORMAT`、`bool depth_stencil`。返回 `enum pipe_format` | 无类型与深度格式按族内代表回答 |
| `d3d12_format_rtv_pipe` | 图形管线状态、着色器编译与绘制（后端经 `d3d12_panvk_rtv_vk_format`） | 入：`DXGI_FORMAT`、`bool *listed`（可为空）。返回 `enum pipe_format` | 作渲染目标的 pipe 格式（`color` 列）；`*listed` 为假表示不认识的取值 |
| `d3d12_format_dsv` | 图形管线状态与绘制 | 入：`DXGI_FORMAT`、`struct d3d12_format_dsv_info *`。返回真假 | 填 `pipe`、`depth`、`stencil` 与 `float depth_bias_unit`；不能作深度模板目标时 `pipe` 为 `PIPE_FORMAT_NONE`；`UNKNOWN` 与在表内的取值返回真，不认识的取值返回假 |
| `d3d12_format_family` | 建资源与格式能力 | 入：`DXGI_FORMAT`、`struct d3d12_format_family_info *`。无返回值 | 不在任何族里时族号为 `D3D12_FORMAT_FAMILY_NONE` |
| `d3d12_format_plane_count` | 布局与子资源模块 | 入：`DXGI_FORMAT`。返回平面数 | 两族深度模板 2、视频平面 NV12 与 P010 2、其余平面视频 0、其余 1 |
| `d3d12_format_typeless` | 格式能力 | 入：`DXGI_FORMAT`。返回真假 | 格式表的无类型一列：22 个无类型母格式；四个深度视图格式与表外的数回答假 |
| `d3d12_format_view_plane` | 视图规则、建视图参数、格式能力 | 入：`DXGI_FORMAT`。返回 0、1 或 -1 | 视图格式固定看的平面：两平面资源上只开模板的两个视图格式回 1、只开深度的两个回 0，其余回 -1；按格式表的平面数与深度模板目标的面回答 |
| `d3d12_format_is_video_planar` | 布局、视图与拷贝模块 | 入：`DXGI_FORMAT`。返回真假 | 是不是两个平面的视频格式（NV12、P010），按公共层 `vfmtGetInfo` 的平面数回答 |
| `d3d12_format_video_plane` | 视图与拷贝的规则 | 入：资源格式与视图格式。返回 0、1 或 -1 | 两平面视频格式的资源上，一个视图格式读哪个平面（NV12 的 R8 视图读平面 0、R8G8 读平面 1；P010 的 R16 读平面 0、R16G16 与 R32_UINT 读平面 1），按公共层 `vfmtFindView` 回答；不是两平面视频格式或视图格式不在表里回 -1 |
| `d3d12_format_check_support` | textures 区的按区填表 | 入：`D3D12DDI_HDEVICE`、`DXGI_FORMAT`、`UINT *pFormatSupport` | `pfnCheckFormatSupport` 的实现；没有返回值，输出指针为空时写原因 |
| `d3d12_format_check_multisample_quality_levels` | textures 区的按区填表 | 入：`D3D12DDI_HDEVICE`、`DXGI_FORMAT`、`UINT SampleCount`、`D3D12DDI_MULTISAMPLE_QUALITY_LEVEL_FLAGS`、`UINT *pNumQualityLevels` | `pfnCheckMultisampleQualityLevels` 的实现；没有返回值，输出指针为空时写原因 |
| `d3d12_format_multisample_level` | 单测、族内交集 | 入：颜色特性组、深度特性组（可为空）、采样数。返回 1 或 0 | 单个格式能否在该采样数下当渲染目标或深度模板目标 |
| `d3d12_format_multisample_levels_intersect` | 单测、族内交集 | 入：答案数组与个数。返回 1 或 0 | 全部为 1 时返回 1；个数为 0 时返回 0 |
| `d3d12_format_support_bits` | 单测、格式支持入口 | 入：格式、颜色特性组、深度特性组、4 采样的族内交集答案、顶点缓冲判定（`bool`，调用方经 `d3d12_format_vertex_buffer_supported` 取得）。返回 DDI 位 | 位换算；名单内格式只返回 `NOT_SUPPORTED`；`VERTEX_BUFFER` 位不在规则表里、按参数置位；不含视频位 |
| `d3d12_format_support_video_bits` | 单测、格式支持入口 | 入：格式、三类判定（`struct d3d12_video_classes`，可为 NULL）。返回 DDI 位 | 视频的四个位，按本设备的三类判定回答；判定取自 `d3d12_video_caps_classes`。`classes` 为 NULL 时返回 0 |
| `d3d12_format_support_depth_stencil_bindable` | 入口、单测 | 入：`DXGI_FORMAT`。返回真假 | 该格式要不要另查一组深度资源格式的特性 |
| `d3d12_format_support_depth_view_only` | 入口、单测 | 入：`DXGI_FORMAT`。返回真假 | 只作采样视图的深度视图：`d3d12_format_view_plane` 不回 -1 的四个取值 |

- 八个换算函数与五个纯函数不分配内存、不写日志、不加锁。
- 两个入口在建设备之后、拆逻辑设备之前调用。设备对象为空或后端表没有 `format_features` 时写原因并回答 0。
- 特性由后端表的 `format_features` 一项交回，取值同 `VkFormatFeatureFlags2` 与 `VkSampleCountFlags`。前端头用同值的常量，不引 Vulkan 头。
- 族内交集最多查七个成员；能绑深度模板的成员查颜色与深度两组。两组资源格式相同时只查一次。
- 两个入口的答复按格式记在设备对象的答复表里（`struct d3d12_device` 的 `format_answers`，下标 0～191）：同一设备上同一格式只在第一次被查询时查询后端，之后两个入口都从表里取。表外的格式号每次照逐次计算。规则见 [design.md](design.md) 的"答复表"。

## 位

| DDI 位 | 值 | 报的条件 |
|---|---|---|
| `D3D12DDI_FORMAT_SUPPORT_SHADER_SAMPLE` | `0x1` | 采样图像位与线性过滤位；无类型母格式、深度 DXGI 格式、整数格式与读模板分量的视图不报 |
| `D3D12DDI_FORMAT_SUPPORT_RENDERTARGET` | `0x2` | 颜色附件位或深度模板附件位；无类型母格式与只作采样视图的深度视图不报 |
| `D3D12DDI_FORMAT_SUPPORT_BLENDABLE` | `0x4` | 颜色附件位与颜色混合位；整数格式、无类型母格式与只作采样视图的深度视图不报 |
| `D3D12DDI_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET` | `0x8` | 4 采样的族内交集为 1；无类型母格式与只作采样视图的深度视图不报 |
| `D3D12DDI_FORMAT_SUPPORT_MULTISAMPLE_LOAD` | `0x10` | 同上且采样图像位置位；深度 DXGI 格式另不报 |
| `D3D12DDI_FORMAT_SUPPORT_VERTEX_BUFFER` | `0x100` | 顶点缓冲判定：取数格式在 47 个允许取值里且后端对它报顶点缓冲特性；允许表以外的格式不报（无类型母格式、深度 DXGI 格式、sRGB 视图与表外的数因此都不报） |
| `D3D12DDI_FORMAT_SUPPORT_UAV_WRITES` | `0x200` | 存储图像位且过 Mali 图像格式规则；无类型母格式、深度 DXGI 格式与只作采样视图的深度视图不报；无法建出资源的六个平面视频格式不报，NV12 与 P010 按各自的平面视图回答 |
| `D3D12DDI_FORMAT_SUPPORT_BUFFER` | `0x400` | 缓冲特性位的有类型缓冲位；排除同 `VERTEX_BUFFER` |
| `D3D12DDI_FORMAT_SUPPORT_SHADER_GATHER` | `0x4000` | 采样图像位；无类型母格式与深度 DXGI 格式不报 |
| `D3D12DDI_FORMAT_SUPPORT_MULTIPLANE_OVERLAY` | `0x8000` | 只看格式：`B8G8R8A8`、`B8G8R8X8` 与 `R8G8B8A8` 三族的九个成员 |
| `D3D12DDI_FORMAT_SUPPORT_UAV_READS` | `0x20000` | 与写位同报 |
| `D3D12DDI_FORMAT_SUPPORT_DISPLAY` | `0x200000` | 只看格式：翻页模型交换链的六种缓冲格式 |
| `D3D12DDI_FORMAT_SUPPORT_NOT_SUPPORTED` | `0x80000000` | 只有 `R10G10B10_XR_BIAS_A2_UNORM`，只设这一位 |
| `D3D12DDI_FORMAT_SUPPORT_DECODER_OUTPUT` | `0x20` | NV12 与 P010 按解码类报出；YUY2 另需本设备报出了收 YUY2 的解码 profile（profile 计划里有 `output_format_alt` 为 YUY2 的 JPEG 4:2:2 行）；AYUV 不随解码类置位。判定与各格式取值见[旧格式与 JPEG 解码](../../../video/d3d12-video/legacy/design.md)的"格式能力与报出"与[视频资源的参考](../../../video/d3d12-video/resources/reference.md)的"视频位表" |
| `D3D12DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_OUTPUT` | `0x40` | 本设备报出处理且公共层的视频处理格式表给出（NV12 与五个 RGB 处理格式） |
| `D3D12DDI_FORMAT_SUPPORT_VIDEO_PROCESSOR_INPUT` | `0x80` | 本设备报出处理且公共层的视频处理格式表给出（NV12、P010、YUY2、AYUV 与五个 RGB 处理格式） |
| `D3D12DDI_FORMAT_SUPPORT_VIDEO_ENCODER` | `0x1000` | 本设备报出编码且格式为 NV12 |

`CAPTURE`（`0x800`）不报。`OUTPUT_MERGER_LOGIC_OP`（`0x2000`）按 [design.md](design.md) 位表的同名一行报出（设备的逻辑运算能力为真、格式是纯 UINT 且已报渲染目标）。`TILED`（`0x10000`）由 `d3d12_reserved_format_tiled` 回答，与普通位、视频位按位或：本设备的平铺层级不为 0、不是视频格式、有二维标准块形状、后端的稀疏格式查询接受且块形状等于标准块尺寸时报；颜色一侧优先取 pipe 格式，无类型母格式取族内代表照报，带模板的深度格式与视频格式不报。判法见 [design.md](design.md) 的"TILED 位与平铺质量档"。视频的四位由 `d3d12_format_support_video_bits` 按三类判定回答，与普通位按位或；各格式在三类判定下的取值见[视频资源的参考](../../../video/d3d12-video/resources/reference.md)的"视频位表"。

- 换算是 `d3d12_format_support.c` 的规则表 `d3d12_format_support_rules`，按 vkd3d-proton 的 `d3d12_device_get_format_support` [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:4297-4444]。格式类别与每条规则的依据见 [design.md](design.md) 的"格式支持位"。
- `SHADER_SAMPLE` 的 DDI 定义 "format can be sampled with any filter in shaders" [SDK: um/d3d12umddi.h:673]；`BLENDABLE` "can only be set if format can be renderTarget" [SDK: um/d3d12umddi.h:675]。
- 整数格式不报 `BLENDABLE` 一条的依据是混合规则，不是 vkd3d-proton（它只看混合位）：Vulkan 规范 "Blending is only defined for floating-point, UNORM, SNORM, and sRGB formats" [参考: ext-src/vulkan-docs/chapters/framebuffer.adoc:44]；D3D11.3 功能规范 17.5 与 17.7 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:14715-14740]、[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:14800-14826]。
- 特性位常量 `D3D12_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR` 的值 `0x1000` 同 `VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_FILTER_LINEAR_BIT`。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `format caps: format <号>: support 0x<位> (without video bits), quality levels 2:<档> 4:<档> 8:<档> 16:<档> 32:<档> (device <设备>, first asked by <入口>)` | 一台设备第一次计算这个格式的答复（不含视频位的支持位与五档采样数的族内交集） | 关键行：本进程每个格式只写第一次；别的设备再计算同一格式时只在详细开关下写 |
| `pfnCheckFormatSupport: format <号> -> 0x<位>` | 一次格式支持问答的答案 | 只在详细开关下写，每次查询一行 |
| `pfnCheckMultisampleQualityLevels: format <号> samples <个数> flags 0x<标志> -> <档数>` | 一次多重采样质量问答的答案 | 只在详细开关下写，每次查询一行 |
| `pfnCheckFormatSupport: invalid argument: pFormatSupport is NULL, format <号>, nothing written` | 格式支持的输出指针为空 | 同一原因只写第一次 |
| `pfnCheckMultisampleQualityLevels: invalid argument: pNumQualityLevels is NULL, format <号> samples <个数> flags 0x<标志>, nothing written` | 多重采样质量的输出指针为空 | 同上 |
| `pfnCheckFormatSupport: invalid argument: hDevice is NULL, format <号>, answer 0` 与 `pfnCheckMultisampleQualityLevels: invalid argument: hDevice is NULL, format <号>, answer 0` | 设备句柄为空 | 同上 |
| `pfnCheckFormatSupport: no format features backend: device <设备>, format <号>, answer 0` | 后端表没有格式能力一项 | 同上 |
| `<入口>: format <号>: the backend failed to answer the features of pipe format <pipe 格式>, answer 0` | 后端查询失败 | 同一格式只写第一次 |
| `pfnCheckMultisampleQualityLevels: format <号> samples 2 flags 0x<标志> -> 0: v10 (Mali-G610) has no 2-sample counts (1, 4, 8 and 16 are answered)` | v10 没有 2 采样 | 每个进程只写第一次 |

- 答复表一行的关键行按日志模块的 `d3d12_log_first` 写：调用点名 `format caps`，键是格式号，登记表里每个格式一个键，汇总行列出计数大于 1 的键（多台设备算过同一格式）。每次查询的答复行经 `d3d12_log_verbose` 写，不登记键。规则见 [design.md](design.md) 的"答复的日志"。
- 拒绝原因的键由格式号与用途后缀临时生成，同样交日志模块的"只写一次再计数"登记，汇总行的调用点是展开处的函数名。
- 日志行的前缀由日志模块按级别加，见[日志](../../loading/logging/reference.md)。本模块不写详细行以外的自定义汇总条目。
