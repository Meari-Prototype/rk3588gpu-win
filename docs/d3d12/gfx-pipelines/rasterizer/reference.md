# 光栅化的接口

上级：[光栅化](README.md)。步骤与理由见 [design.md](design.md)。

## 翻译入口

```c
const char *
d3d12_rasterizer_vk_translate(const D3D12DDI_RASTERIZER_DESC_0102 *desc,
                              float depth_bias_unit,
                              const struct d3d12_gfx_caps *caps,
                              struct d3d12_vk_raster_state *out);
```

声明在 mesa 的 `src/panfrost/d3d12/d3d12_rasterizer_vk.h`，实现在 `d3d12_rasterizer_vk.c`。

| 返回 | 条件 |
|---|---|
| `NULL` | 翻译成功。`out->reason` 是空串，`out->unsupported` 为假 |
| `out->reason` 的指针 | 描述或能力为空、字段取值不在枚举范围，或内部设备缺少对应能力（线框、保守光栅化）。`unsupported` 区分后两种 |
| 一句固定原因 | `out` 为空指针（`rasterizer: the output structure is NULL`）。此时没有可写的输出结构 |

入口不写日志、不分配内存、不读设备；同一份输入总得到同一份输出。失败时输出里只保留出错项之前已经写好的字段，调用方不得使用。

## 输入

`D3D12DDI_RASTERIZER_DESC_0102` [SDK: um/d3d12umddi.h:12494-12508]，字段依次为：

| 字段 | 类型 | 用途 |
|---|---|---|
| `FillMode` | `D3D12DDI_FILL_MODE` | `WIREFRAME`（2）与 `SOLID`（3），输出 `polygon_mode` |
| `CullMode` | `D3D12DDI_CULL_MODE` | `NONE`（1）、`FRONT`（2）、`BACK`（3），输出 `cull_mode` |
| `FrontCounterClockwise` | `BOOL` | 非 0 即逆时针为正面，输出 `front_face` |
| `DepthBias` | `FLOAT` | 常数深度偏移，以 r 为单位 |
| `DepthBiasClamp` | `FLOAT` | 偏移的限幅 |
| `SlopeScaledDepthBias` | `FLOAT` | 按深度斜率的偏移倍数 |
| `DepthClipEnable` | `BOOL` | 为假时输出深度钳制与关闭的深度裁剪 |
| `ScissorEnable` | `BOOL` | 输出 `scissor_enable`，留给绘制段 |
| `LineRasterizationMode` | `D3D12DDI_LINE_RASTERIZATION_MODE` | 四种取值映射到线光栅化方式 |
| `ForcedSampleCount` | `UINT` | 0、1、4、8、16，原样交出 |
| `ConservativeRasterizationMode` | `D3D12DDI_CONSERVATIVE_RASTERIZATION_MODE` | `OFF`（0）接受，`ON`（1）拒绝 |
| `LibraryReference` | `D3D12DDI_LIBRARY_REFERENCE_0010` | 翻译不读；非空时状态对象的建立入口已经回 `E_NOTIMPL` |

枚举的取值：填充 [SDK: um/d3d12umddi.h:753-758]，剔除 [SDK: um/d3d12umddi.h:761-766]，保守光栅化 [SDK: um/d3d12umddi.h:768-772]，线光栅化方式 [SDK: um/d3d12umddi.h:12486-12492]。

这个版本用 `LineRasterizationMode`，没有 `D3D12DDI_RASTERIZER_DESC` 里旧的 `MultisampleEnable` 与 `AntialiasedLineEnable` 两位。公开 API 的旧两位与四种线算法的对应是：两位都假为 `ALIASED`，只开 `AntialiasedLineEnable` 为 `ALPHA_ANTIALIASED`，开 `MultisampleEnable` 为四边形线 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_rasterizer_desc]；`D3D12_RASTERIZER_DESC2` 与 DDI 的 0102 都改成单一的 `LineRasterizationMode` [SDK: um/d3d12.h:1728-1749]，vkd3d-proton 按这张表把旧结构提升成新结构 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:2303-2323]。运行时传给驱动的是提升后的描述，因此翻译不读旧两位。

### DSV 格式

第二个参数是图形管线状态的深度格式，取 `DXGI_FORMAT`：

| 取值 | 情形 |
|---|---|
| `DXGI_FORMAT_UNKNOWN`（0） | 没有深度附件 |
| `DXGI_FORMAT_D16_UNORM`（55） | 16 位 UNORM 深度 |
| `DXGI_FORMAT_D24_UNORM_S8_UINT`（45） | 24 位 UNORM 深度加 8 位模板 |
| `DXGI_FORMAT_D32_FLOAT`（40） | 32 位浮点深度 |
| `DXGI_FORMAT_D32_FLOAT_S8X24_UINT`（20） | 32 位浮点深度加 8 位模板 |

其余取值（例如 `DXGI_FORMAT_R32_FLOAT`，41）写原因拒绝。格式表的条目见 [参考: mesa/src/mesa-26.0.8/src/panfrost/d3d12/d3d12_format.c:203-208]。

## 输出

`struct d3d12_vk_raster_state`：

| 字段 | 类型 | 对应 Vulkan | 含义 |
|---|---|---|---|
| `polygon_mode` | `enum d3d12_vk_polygon_mode` | `VkPipelineRasterizationStateCreateInfo::polygonMode` | 填充模式 |
| `cull_mode` | `uint32_t` | 同结构的 `cullMode` | 剔除位 |
| `front_face` | `enum d3d12_vk_front_face` | 同结构的 `frontFace` | 正面朝向 |
| `depth_clamp_enable` | `bool` | 同结构的 `depthClampEnable` | 恒为真；内部设备没有启用 `depthClamp` 时为假；没有启用 `depthClipEnable` 时为 `DepthClipEnable` 的反 |
| `depth_clip_state` | `bool` | 无 | 为真时挂 `VkPipelineRasterizationDepthClipStateCreateInfoEXT`；内部设备没有启用 `depthClipEnable` 时为假 |
| `depth_clip_enable` | `bool` | `VkPipelineRasterizationDepthClipStateCreateInfoEXT::depthClipEnable` | `DepthClipEnable` |
| `rasterizer_discard_enable` | `bool` | `VkPipelineRasterizationStateCreateInfo::rasterizerDiscardEnable` | 本函数恒置假，由图形管线状态按流输出的 `RasterizedStream` 置真 |
| `rasterization_stream` | `uint32_t` | `VkPipelineRasterizationStateStreamCreateInfoEXT::rasterizationStream` | 本函数恒写 0，由图形管线状态按流输出的 `RasterizedStream` 填；不为 0 时挂这个结构 |
| `depth_bias_enable` | `bool` | 同结构的 `depthBiasEnable` | `DepthBias` 或 `SlopeScaledDepthBias` 非零 |
| `depth_bias_constant_factor` | `float` | 同结构的 `depthBiasConstantFactor` | `DepthBias` 原值 |
| `depth_bias_clamp` | `float` | 同结构的 `depthBiasClamp` | `DepthBiasClamp` 原值 |
| `depth_bias_slope_factor` | `float` | 同结构的 `depthBiasSlopeFactor` | `SlopeScaledDepthBias` 原值 |
| `depth_bias_unit` | `float` | 无 | 按 DSV 格式计算的 r，供建成行与核对 |
| `line_width` | `float` | `VkPipelineRasterizationStateCreateInfo::lineWidth` | 1.0 或 1.4 |
| `line_rasterization_mode` | `enum d3d12_vk_line_rasterization_mode` | `VkPipelineRasterizationLineStateCreateInfoEXT::lineRasterizationMode` | 缺省或矩形 |
| `line_rasterization_state` | `bool` | 无 | 为真时挂线状态结构；本函数恒置假，由图形管线状态按拓扑与填充模式填 |
| `note` | `char[256]` | 无 | 被退回缺省值的一项（平滑线、缺能力的矩形线与宽线、深度钳制与裁剪），没有时为空串 |
| `conservative_rasterization_mode` | `enum d3d12_vk_conservative_rasterization_mode` | `VkPipelineRasterizationConservativeStateCreateInfoEXT::conservativeRasterizationMode` | `NONE`（-1）表示不挂 |
| `forced_sample_count` | `uint32_t` | 无 | `ForcedSampleCount` 原值 |
| `scissor_enable` | `bool` | 无 | `ScissorEnable` 原值，留给绘制段 |
| `summary` | `struct d3d12_vk_raster_summary` | 无 | 描述的原值，供建成行 |
| `unsupported` | `bool` | 无 | 拒绝是能力缺失（1）还是字段不合法（0） |
| `reason` | `char[256]` | 无 | 失败原因；成功时为空串 |

`struct d3d12_vk_raster_summary`：

| 字段 | 类型 | 含义 |
|---|---|---|
| `fill_mode`、`cull_mode` | `uint32_t` | D3D12 枚举原值 |
| `front_counter_clockwise` | `bool` | `FrontCounterClockwise` 的原值（非 0 即真） |
| `depth_bias`、`depth_bias_clamp`、`slope_scaled_depth_bias` | `float` | 三个深度偏移项原值 |
| `line_rasterization_mode` | `uint32_t` | `LineRasterizationMode` 原值 |
| `forced_sample_count` | `uint32_t` | `ForcedSampleCount` 原值 |

输出结构不依赖 `vulkan.h`。`D3D12_VK_*` 常量的数值除保守光栅化的 `NONE` 哨兵外与 Vulkan 相同，仅作描述：填充模式 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2494-2495]，剔除位 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:3165-3167]，正面朝向 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2467-2468]，线光栅化方式 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:8063-8075]，深度偏移表示 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:18251-18254]。

## 映射表

### 填充、剔除与正面

| D3D12 | 值 | Vulkan | 值 |
|---|---|---|---|
| `D3D12DDI_FILL_MODE_SOLID` | 3 | `VK_POLYGON_MODE_FILL` | 0 |
| `D3D12DDI_FILL_MODE_WIREFRAME` | 2 | `VK_POLYGON_MODE_LINE` | 1 |
| `D3D12DDI_CULL_MODE_NONE` | 1 | `VK_CULL_MODE_NONE` | 0 |
| `D3D12DDI_CULL_MODE_FRONT` | 2 | `VK_CULL_MODE_FRONT_BIT` | 0x1 |
| `D3D12DDI_CULL_MODE_BACK` | 3 | `VK_CULL_MODE_BACK_BIT` | 0x2 |
| `FrontCounterClockwise` 非 0 | — | `VK_FRONT_FACE_COUNTER_CLOCKWISE` | 0 |
| `FrontCounterClockwise` 为 0 | — | `VK_FRONT_FACE_CLOCKWISE` | 1 |

期望值的来源是 vkd3d-proton 的同名映射 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3729-3757]。

### 深度偏移

`depth_bias_unit` 由调用方经 `d3d12_format_dsv` 换算后传入，原样记下：

| 深度模板附件 | `depth_bias_unit` | 三个偏移字段 |
|---|---|---|
| 16 位深度（`D16_UNORM`、`R16_TYPELESS`、`R16_UNORM`） | 1/65535 | 原值 |
| 24 位深度（`D24_UNORM_S8_UINT`、`R24G8_TYPELESS` 等） | 1/16777215 | 原值 |
| 浮点深度（R32 与 R32G8X24 两族） | 0（随图元深度变化） | 原值 |
| 没有深度附件，或格式不能作深度模板目标 | 0 | 原值 |

`depth_bias_enable` 为 `DepthBias != 0 || SlopeScaledDepthBias != 0`。

### 线光栅化

| D3D12 | 值 | `line_rasterization_mode` | `line_width` | `line_rasterization_state` |
|---|---|---|---|---|
| `ALIASED` | 0 | `DEFAULT`（0） | 1.0 | 假（由图形管线状态按拓扑填） |
| `ALPHA_ANTIALIASED` | 1 | `DEFAULT`（0）（要 `RECTANGULAR_SMOOTH`，驱动不报平滑线，退回缺省线并记 `note`） | 1.0 | 同上 |
| `QUADRILATERAL_WIDE` | 2 | `RECTANGULAR`（1）；缺 `rectangularLines` 时 `DEFAULT` | 1.4；缺 `wideLines` 时 1.0 | 同上 |
| `QUADRILATERAL_NARROW` | 3 | `RECTANGULAR`（1）；缺 `rectangularLines` 时 `DEFAULT` | 1.0 | 同上 |

Vulkan 的四种方式是 `DEFAULT`（0）、`RECTANGULAR`（1）、`BRESENHAM`（2）、`RECTANGULAR_SMOOTH`（3）[参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:8063-8075]。头文件把四种都声明成镜像常量；`BRESENHAM` 与 `RECTANGULAR_SMOOTH` 本驱动目前不输出。

### 强制采样数与保守光栅化

| D3D12 | 输出 |
|---|---|
| `ForcedSampleCount` 0、1、4、8、16 | 原值 |
| 其余 | 0，`note` 写出原值 |
| `ConservativeRasterizationMode=OFF`（0） | `conservative_rasterization_mode=NONE`（-1） |
| `ConservativeRasterizationMode=ON`（1） | 拒绝，`unsupported` 为真 |
| 其余 | 拒绝 |

## 拒绝规则

按下表的次序校验，命中第一条即返回。`unsupported` 一列写明该项置真还是假。

| 条件 | `unsupported` | 原因串 |
|---|---|---|
| `desc` 为空 | 假 | `rasterizer: the description is NULL` |
| `caps` 为空 | 假 | `rasterizer: the graphics capabilities are NULL` |
| `FillMode=2` 而内部设备没有启用 `fillModeNonSolid` | 真 | `rasterizer: FillMode=2 (WIREFRAME) needs the fillModeNonSolid feature; the internal device does not enable it (PanVK reports it only on v10 with the geometry shader switch RK_VK_GS on)` |
| `ConservativeRasterizationMode` 不是 0 或 1 | 假 | `rasterizer: ConservativeRasterizationMode=<原值> is not OFF (0) or ON (1)` |
| `ConservativeRasterizationMode=1` | 真 | `rasterizer: ConservativeRasterizationMode=1 (ON) needs conservative rasterization; this driver does not report VK_EXT_conservative_rasterization` |

下列表外取值不拒绝，退回缺省值并在 `note` 写一行（几项都退回时只留最后一项）：

| 条件 | 输出 | `note` |
|---|---|---|
| `FillMode` 不是 2 或 3 | `polygon_mode=FILL` | `rasterizer: FillMode=<原值> is not WIREFRAME (2) or SOLID (3), SOLID is used` |
| `CullMode` 不是 1、2、3 | `cull_mode=NONE` | `rasterizer: CullMode=<原值> is not NONE (1), FRONT (2) or BACK (3), NONE is used` |
| `LineRasterizationMode` 不是 0～3 | 缺省线，线宽 1 | `rasterizer: LineRasterizationMode=<原值> is not ALIASED (0), ALPHA_ANTIALIASED (1), QUADRILATERAL_WIDE (2) or QUADRILATERAL_NARROW (3), the default line rasterization is used` |
| `ForcedSampleCount` 不是 0、1、4、8、16 | `forced_sample_count=0` | `rasterizer: ForcedSampleCount=<原值> is not 0, 1, 4, 8 or 16, it is ignored` |

同一个原因串在一次调用里只写一次；入口没有日志，原因串由调用方读走，因此不另做去重。

## 五个标志与调用方的动作

| 标志 | 为真时图形管线状态的动作 |
|---|---|
| `depth_clip_state` | 挂 `VkPipelineRasterizationDepthClipStateCreateInfoEXT`，`depthClipEnable` 取 `depth_clip_enable` |
| `depth_bias_enable` | 填三个偏移字段，表示用 Vulkan 的缺省（不挂 `VkDepthBiasRepresentationInfoEXT`） |
| `line_rasterization_state` | 挂 `VkPipelineRasterizationLineStateCreateInfoEXT`，填 `lineRasterizationMode` |
| `conservative_rasterization_mode` 不是 `NONE`（-1） | 挂 `VkPipelineRasterizationConservativeStateCreateInfoEXT`；本模块只输出 `NONE` |
| `scissor_enable` | 绘制段按它选剪刀框：假时整张渲染目标，真时用命令里的范围 |
| `unsupported` | 为 1 时拒绝码取 `E_NOTIMPL`，为 0 时取 `E_INVALIDARG` |

## 计数与日志

本模块不写日志、不计数、不分配内存。翻译失败的记录由调用方写：图形管线状态在拒绝行里带上本模块交出的原因串，并写清楚是哪个状态字段。建成行用 `summary` 的原值写填充、剔除、正面、三个深度偏移项、线模式与强制采样数。
