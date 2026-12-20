# 混合与逻辑运算的接口

上级：[混合与逻辑运算](README.md)。步骤与理由见 [design.md](design.md)。

## 翻译入口

```c
const char *
d3d12_blend_vk_translate(const D3D12DDI_BLEND_DESC_0010 *desc,
                         unsigned render_target_count,
                         unsigned null_attachment_mask,
                         const struct d3d12_gfx_caps *caps,
                         struct d3d12_vk_color_blend_state *out);
```

声明在 mesa 的 `src/panfrost/d3d12/d3d12_blend_vk.h`，实现在 `d3d12_blend_vk.c`。

| 返回 | 条件 |
|---|---|
| `NULL` | 翻译成功。`out->reason` 是空串，`out->unsupported` 为假 |
| `out->reason` 的指针 | 描述或能力为空、附件个数越过 8、两条逻辑运算的组合（`unsupported` 为假），或内部设备缺 `logicOp`、`dualSrcBlend`、`independentBlend`（`unsupported` 为真） |
| 一句固定原因 | `out` 为空指针（`blend: the output structure is NULL`）。此时没有可写的输出结构 |

入口不写日志、不分配内存、不读设备；同一份输入总得到同一份输出。失败时输出里只保留出错项之前已经写好的字段，调用方不得使用。

## 输入

`D3D12DDI_BLEND_DESC_0010` [SDK: um/d3d12umddi.h:3211-3217]，字段依次为 `AlphaToCoverageEnable`、`IndependentBlendEnable` 与 `RenderTarget[8]`。每个渲染目标项是 `D3D12DDI_RENDER_TARGET_BLEND_DESC` [SDK: um/d3d12umddi.h:2808-2820]：

| 字段 | 类型 | 用途 |
|---|---|---|
| `BlendEnable` | `BOOL` | 非 0 即开混合，输出 `blend_enable` |
| `LogicOpEnable` | `BOOL` | 非 0 即开逻辑运算；第一项的值输出 `logic_op_enable` |
| `SrcBlend`、`DestBlend` | `D3D12DDI_BLEND` | 颜色源、目的因子 |
| `BlendOp` | `D3D12DDI_BLEND_OP` | 颜色运算 |
| `SrcBlendAlpha`、`DestBlendAlpha` | `D3D12DDI_BLEND` | alpha 源、目的因子 |
| `BlendOpAlpha` | `D3D12DDI_BLEND_OP` | alpha 运算 |
| `LogicOp` | `D3D12DDI_LOGIC_OP` | 逻辑运算；第一项的值输出 `logic_op` |
| `RenderTargetWriteMask` | `UINT8` | 四位写掩码，低 4 位有效 |

`D3D12DDI_BLEND_DESC_0010` 与 D3D12 公开 API 的 `D3D12_BLEND_DESC` 字段相同 [SDK: um/d3d12.h:1668-1687]。枚举的取值：`D3D12DDI_BLEND` 1～11 与 14～21，12、13 保留 [SDK: um/d3d12umddi.h:2740-2763]；`D3D12DDI_BLEND_OP` 1～5 [SDK: um/d3d12umddi.h:2765-2772]；`D3D12DDI_LOGIC_OP` 0～15 [SDK: um/d3d12umddi.h:2786-2806]；`D3D12DDI_COLOR_WRITE_ENABLE` 的四个位是 1、2、4、8，全部是 0xf [SDK: um/d3d12umddi.h:2774-2782]。

## 输出

`struct d3d12_vk_color_blend_state`：

| 字段 | 类型 | 对应 Vulkan | 含义 |
|---|---|---|---|
| `logic_op_enable` | `bool` | `VkPipelineColorBlendStateCreateInfo::logicOpEnable` | 第一项的 `LogicOpEnable` |
| `logic_op` | `enum d3d12_vk_logic_op` | 同结构的 `logicOp` | 第一项的 `LogicOp` 映射 |
| `attachment_count` | `uint32_t` | 同结构的 `attachmentCount` | 调用方给的渲染目标个数（`NumRenderTargets`），其后的附件为零 |
| `attachments[8]` | 结构数组 | 同结构的 `pAttachments` | 每个渲染目标一项 |
| `alpha_to_coverage_enable` | `bool` | `VkPipelineMultisampleStateCreateInfo::alphaToCoverageEnable` | `AlphaToCoverageEnable`，不进颜色混合状态 |
| `independent_blend_enable` | `bool` | 无 | `IndependentBlendEnable`；为假时各附件都取 `RenderTarget[0]` |
| `dual_source` | `bool` | 无 | 第一项开着混合且用了 SRC1 因子 |
| `uses_blend_factor` | `bool` | 无 | 被使用的附件开着混合且用了动态混合因子 |
| `note` | `char[256]` | 无 | 第一个越出枚举而按缺省值翻译的字段，没有时为空串 |
| `unsupported` | `bool` | 无 | 拒绝是能力缺失（1）还是组合不合法（0） |
| `reason` | `char[256]` | 无 | 失败原因；成功时为空串 |

`struct d3d12_vk_blend_attachment`：

| 字段 | 类型 | 对应 `VkPipelineColorBlendAttachmentState` |
|---|---|---|
| `blend_enable` | `bool` | `blendEnable` |
| `src_color_blend_factor` | `enum d3d12_vk_blend_factor` | `srcColorBlendFactor` |
| `dst_color_blend_factor` | 同上 | `dstColorBlendFactor` |
| `color_blend_op` | `enum d3d12_vk_blend_op` | `colorBlendOp` |
| `src_alpha_blend_factor` | `enum d3d12_vk_blend_factor` | `srcAlphaBlendFactor` |
| `dst_alpha_blend_factor` | 同上 | `dstAlphaBlendFactor` |
| `alpha_blend_op` | `enum d3d12_vk_blend_op` | `alphaBlendOp` |
| `color_write_mask` | `uint32_t` | `colorWriteMask`（`VK_COLOR_COMPONENT_*_BIT` 的组合） |

输出结构不依赖 `vulkan.h`。`D3D12_VK_*` 常量的数值与 Vulkan 相同，仅作描述：因子 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2294-2315]，运算 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2317-2322]，逻辑运算 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2513-2531]，写掩码位 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:3155-3161]。

## 映射表

### 混合因子

`D3D12DDI_BLEND` 19 个取值到 `VkBlendFactor`。期望值的来源是 vkd3d-proton 的同名映射 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4014-4060]。

| D3D12 取值 | 名字 | Vulkan 取值 | 名字 |
|---|---|---|---|
| 1 | `ZERO` | 0 | `VK_BLEND_FACTOR_ZERO` |
| 2 | `ONE` | 1 | `VK_BLEND_FACTOR_ONE` |
| 3 | `SRC_COLOR` | 2 | `VK_BLEND_FACTOR_SRC_COLOR` |
| 4 | `INV_SRC_COLOR` | 3 | `VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR` |
| 5 | `SRC_ALPHA` | 6 | `VK_BLEND_FACTOR_SRC_ALPHA` |
| 6 | `INV_SRC_ALPHA` | 7 | `VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA` |
| 7 | `DEST_ALPHA` | 8 | `VK_BLEND_FACTOR_DST_ALPHA` |
| 8 | `INV_DEST_ALPHA` | 9 | `VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA` |
| 9 | `DEST_COLOR` | 4 | `VK_BLEND_FACTOR_DST_COLOR` |
| 10 | `INV_DEST_COLOR` | 5 | `VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR` |
| 11 | `SRC_ALPHASAT` | 14 | `VK_BLEND_FACTOR_SRC_ALPHA_SATURATE` |
| 14 | `BLEND_FACTOR` | 10 | `VK_BLEND_FACTOR_CONSTANT_COLOR` |
| 15 | `INVBLEND_FACTOR` | 11 | `VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR` |
| 16 | `SRC1_COLOR` | 15 | `VK_BLEND_FACTOR_SRC1_COLOR` |
| 17 | `INV_SRC1_COLOR` | 16 | `VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR` |
| 18 | `SRC1_ALPHA` | 17 | `VK_BLEND_FACTOR_SRC1_ALPHA` |
| 19 | `INV_SRC1_ALPHA` | 18 | `VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA` |
| 20 | `ALPHA_FACTOR` | 12 | `VK_BLEND_FACTOR_CONSTANT_ALPHA` |
| 21 | `INV_ALPHA_FACTOR` | 13 | `VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA` |

12、13 是保留值，不在表内。开着混合的附件用到表外因子时按 `ZERO` 翻译，记进 `note`；表外运算按 `ADD`，开着逻辑运算时表外的 `LogicOp` 按 `NO_OP`（vkd3d-proton 的缺省值）。

### 混合运算

5 个 `D3D12DDI_BLEND_OP` 取值到 `VkBlendOp` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4062-4080]。

| D3D12 取值 | 名字 | Vulkan 取值 | 名字 |
|---|---|---|---|
| 1 | `ADD` | 0 | `VK_BLEND_OP_ADD` |
| 2 | `SUBTRACT` | 1 | `VK_BLEND_OP_SUBTRACT` |
| 3 | `REV_SUBTRACT` | 2 | `VK_BLEND_OP_REVERSE_SUBTRACT` |
| 4 | `MIN` | 3 | `VK_BLEND_OP_MIN` |
| 5 | `MAX` | 4 | `VK_BLEND_OP_MAX` |

### 逻辑运算

16 个 `D3D12DDI_LOGIC_OP` 取值到 `VkLogicOp` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4148-4188]。两个枚举的次序不同。

| D3D12 取值 | 名字 | Vulkan 取值 | 名字 |
|---|---|---|---|
| 0 | `CLEAR` | 0 | `VK_LOGIC_OP_CLEAR` |
| 1 | `SET` | 15 | `VK_LOGIC_OP_SET` |
| 2 | `COPY` | 3 | `VK_LOGIC_OP_COPY` |
| 3 | `COPY_INVERTED` | 12 | `VK_LOGIC_OP_COPY_INVERTED` |
| 4 | `NOOP` | 5 | `VK_LOGIC_OP_NO_OP` |
| 5 | `INVERT` | 10 | `VK_LOGIC_OP_INVERT` |
| 6 | `AND` | 1 | `VK_LOGIC_OP_AND` |
| 7 | `NAND` | 14 | `VK_LOGIC_OP_NAND` |
| 8 | `OR` | 7 | `VK_LOGIC_OP_OR` |
| 9 | `NOR` | 8 | `VK_LOGIC_OP_NOR` |
| 10 | `XOR` | 6 | `VK_LOGIC_OP_XOR` |
| 11 | `EQUIV` | 9 | `VK_LOGIC_OP_EQUIVALENT` |
| 12 | `AND_REVERSE` | 2 | `VK_LOGIC_OP_AND_REVERSE` |
| 13 | `AND_INVERTED` | 4 | `VK_LOGIC_OP_AND_INVERTED` |
| 14 | `OR_REVERSE` | 11 | `VK_LOGIC_OP_OR_REVERSE` |
| 15 | `OR_INVERTED` | 13 | `VK_LOGIC_OP_OR_INVERTED` |

### 写掩码

四位逐位映射，两个枚举的数值相同：

| D3D12 位 | Vulkan 位 |
|---|---|
| `D3D12DDI_COLOR_WRITE_ENABLE_RED`（1） | `VK_COLOR_COMPONENT_R_BIT`（0x1） |
| `D3D12DDI_COLOR_WRITE_ENABLE_GREEN`（2） | `VK_COLOR_COMPONENT_G_BIT`（0x2） |
| `D3D12DDI_COLOR_WRITE_ENABLE_BLUE`（4） | `VK_COLOR_COMPONENT_B_BIT`（0x4） |
| `D3D12DDI_COLOR_WRITE_ENABLE_ALPHA`（8） | `VK_COLOR_COMPONENT_A_BIT`（0x8） |

## 拒绝规则

按下面的次序判，命中第一条即返回。`i` 是被使用的附件序号（小于 `render_target_count`）；`IndependentBlendEnable` 为假时附件都取 `RenderTarget[0]`，原因串里的序号是 0。

| 条件 | 原因串 | `unsupported` |
|---|---|---|
| 描述为空 | `blend: the description is NULL` | 0 |
| 能力为空 | `blend: the graphics capabilities are NULL` | 0 |
| 附件个数越过 8 | `blend: render target count <n> exceeds the 8 render target slots` | 0 |
| 独立混合且附件 `i` 的 `LogicOpEnable` 非 0 | `blend: RenderTarget[<i>].LogicOpEnable=<原值> with IndependentBlendEnable=1; D3D12 requires IndependentBlendEnable=FALSE when logic operations are enabled` | 0 |
| 附件 `i` 的 `BlendEnable` 与 `LogicOpEnable` 同时非 0 | `blend: RenderTarget[<i>].BlendEnable=<原值> and LogicOpEnable=<原值> cannot both be true` | 0 |
| 开逻辑运算而内部设备没有启用 `logicOp` | `blend: RenderTarget[0].LogicOpEnable=1 needs the logicOp feature; the internal device does not enable it` | 1 |
| 开着混合的附件用 SRC1 因子而没有启用 `dualSrcBlend` | `blend: attachment <i> uses a dual-source (SRC1) factor, which needs the dualSrcBlend feature; the internal device does not enable it` | 1 |
| 附件之间不相同而没有启用 `independentBlend` | `blend: attachment <i> differs from attachment 0 (...), which needs the independentBlend feature; the internal device does not enable it` | 1 |

不拒绝的情形：表外取值（取缺省值，见映射表）、写掩码高于低 4 位（只取低 4 位）、双源时其余附件开混合（置为不混合、写掩码 0）、不是双源时其余附件用 SRC1 因子、未被使用的附件与关闭的功能里的任何取值。

## 三个标志的用法

| 标志 | 为真时调用方的动作 |
|---|---|
| `alpha_to_coverage_enable` | 填 `VkPipelineMultisampleStateCreateInfo::alphaToCoverageEnable` |
| `independent_blend_enable` | 为假时各附件取同一项描述；为真时逐项翻译 |
| `dual_source` | 只启用第一个颜色附件，`NumRenderTargets` 按 1 处理 |
| `uses_blend_factor` | 管线布局加 `VK_DYNAMIC_STATE_BLEND_CONSTANTS`，绘制段上送四个 blend constants |
| `unsupported` | 为 1 时拒绝码取 `E_NOTIMPL`，为 0 时取 `E_INVALIDARG` |

## 计数与日志

本模块不写日志、不计数、不分配内存。翻译失败的记录由调用方写：图形管线状态在拒绝行里带上本模块交出的原因串，并写清楚是哪个描述字段、哪个渲染目标。
