# 深度模板的接口

上级：[深度模板](README.md)。步骤与理由见 [design.md](design.md)。

## 翻译入口

```c
const char *
d3d12_depth_stencil_vk_translate(
   const D3D12DDI_DEPTH_STENCIL_DESC_0095 *desc,
   struct d3d12_vk_depth_stencil_state *out);
```

声明在 mesa 的 `src/panfrost/d3d12/d3d12_depth_stencil_vk.h`，实现在 `d3d12_depth_stencil_vk.c`。

| 返回 | 条件 |
|---|---|
| `NULL` | 翻译成功。`out->reason` 是空串，`out->unsupported` 为假 |
| `out->reason` 的指针 | 描述为空，或描述里有不合法的字段与组合。`unsupported` 为假 |
| 一句固定原因 | `out` 为空指针（`depth-stencil: the output structure is NULL`）。此时没有可写的输出结构 |

深度范围测试不再拒绝：`DepthBoundsTestEnable` 非 0 按真收下，测试由片元着色器的序言做（见 [design.md](design.md) 的"深度范围测试"）。

入口不写日志、不分配内存、不读设备；同一份输入总得到同一份输出。失败时输出里只保留出错项之前已经写好的字段，调用方不得使用。

## 输入

`D3D12DDI_DEPTH_STENCIL_DESC_0095` [SDK: um/d3d12umddi.h:11392-11408]，字段依次为：

| 字段 | 类型 | 用途 |
|---|---|---|
| `DepthEnable` | `BOOL` | 非 0 即开深度测试，输出 `depth_test_enable` |
| `DepthWriteMask` | `D3D12DDI_DEPTH_WRITE_MASK` | `DepthEnable` 非 0 且取 `ALL` 时打开深度写入；`DepthEnable` 为 0 时被忽略 |
| `DepthFunc` | `D3D12DDI_COMPARISON_FUNC` | 深度比较，输出 `depth_compare_op` |
| `StencilEnable` | `BOOL` | 非 0 即开模板测试，输出 `stencil_test_enable` |
| `FrontEnable` | `BOOL` | 非 0 即正面参与模板测试 |
| `BackEnable` | `BOOL` | 非 0 即背面参与模板测试 |
| `FrontFaceStencilReadMask` | `UINT8` | 正面的 `compareMask` |
| `FrontFaceStencilWriteMask` | `UINT8` | 正面的 `writeMask` |
| `FrontFace` | `D3D12DDI_DEPTH_STENCILOP_DESC` | 正面的三项运算与比较 |
| `BackFace` | `D3D12DDI_DEPTH_STENCILOP_DESC` | 背面的三项运算与比较 |
| `DepthBoundsTestEnable` | `BOOL` | 非 0 即打开深度范围测试，输出 `depth_bounds_test_enable` |
| `BackFaceStencilReadMask` | `UINT8` | 背面的 `compareMask` |
| `BackFaceStencilWriteMask` | `UINT8` | 背面的 `writeMask` |

`LibraryReference` 不参与翻译，由图形管线状态判（非空时回 `E_NOTIMPL`）。

`D3D12DDI_DEPTH_STENCILOP_DESC` 的四项 [SDK: um/d3d12umddi.h:2847-2853]：`StencilFailOp`、`StencilDepthFailOp`、`StencilPassOp` 与 `StencilFunc`。枚举的取值：`D3D12DDI_COMPARISON_FUNC` 1～8 [SDK: um/d3d12umddi.h:1082-1092]；`D3D12DDI_STENCIL_OP` 1～8 [SDK: um/d3d12umddi.h:2835-2845]；`D3D12DDI_DEPTH_WRITE_MASK` 0 与 1 [SDK: um/d3d12umddi.h:2829-2833]。

D3D12 的公开描述 `D3D12_DEPTH_STENCIL_DESC` [SDK: um/d3d12.h:1557-1567] 只有一对共用掩码，没有 `FrontEnable`、`BackEnable` 与两对分开的掩码；DDI 的 0095 是这一结构的扩展版本。基础字段的缺省值按 `d3dx12.h` 的 `CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT)` 构造 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/cd3dx12-depth-stencil-desc]：`DepthEnable=TRUE`、`DepthWriteMask=ALL`、`DepthFunc=LESS`、`StencilEnable=FALSE`，读写掩码是 `D3D12_DEFAULT_STENCIL_READ_MASK` 与 `D3D12_DEFAULT_STENCIL_WRITE_MASK`（都是 0xff）[SDK: um/d3d12.h:818-822]，两面的四项是 `KEEP/KEEP/KEEP/ALWAYS`，同一个构造。`DepthBoundsTestEnable` 在 `D3D12_DEPTH_STENCIL_DESC1` 里 [SDK: um/d3d12.h:1569-1580]，`FrontEnable` 与 `BackEnable` 不在公开描述里；这三项在用例里按设想值取 0 与 1/1，开发板上待记。

## 输出

`struct d3d12_vk_depth_stencil_state`：

| 字段 | 类型 | 对应 Vulkan | 含义 |
|---|---|---|---|
| `depth_test_enable` | `bool` | `VkPipelineDepthStencilStateCreateInfo::depthTestEnable` | `DepthEnable` |
| `depth_write_enable` | `bool` | 同结构的 `depthWriteEnable` | 深度测试开着且 `DepthWriteMask=ALL` |
| `depth_compare_op` | `enum d3d12_vk_compare_op` | 同结构的 `depthCompareOp` | `DepthFunc` 的映射；深度测试关闭时为 `NEVER` |
| `depth_bounds_test_enable` | `bool` | 无（Vulkan 的 `depthBoundsTestEnable` 恒为假） | `DepthBoundsTestEnable` 非 0 |
| `min_depth_bounds` | `float` | 无（固定功能的界限由动态状态给） | 恒为 0 |
| `max_depth_bounds` | `float` | 同上 | 恒为 1 |
| `stencil_test_enable` | `bool` | 同结构的 `stencilTestEnable` | `StencilEnable` |
| `front` | 结构 | 同结构的 `front`（`VkStencilOpState`） | `FrontFace` 与正面的两个掩码 |
| `back` | 结构 | 同结构的 `back` | `BackFace` 与背面的两个掩码 |
| `stencil_reference_dynamic` | `bool` | 无 | 模板测试开着时为真，调用方据此设动态的模板参考值 |
| `face_flag_off` | `bool` | 无 | `StencilEnable` 非 0 而 `FrontEnable` 或 `BackEnable` 为 0；图形管线状态据此写一行原值 |
| `note` | `char[256]` | 无 | 第一个越出枚举而按缺省值翻译的字段，没有时为空串 |
| `unsupported` | `bool` | 无 | 保留给"能力缺失"的拒绝；当前没有这一情形，恒为 0 |
| `reason` | `char[256]` | 无 | 失败原因；成功时为空串 |

`struct d3d12_vk_stencil_face`：

| 字段 | 类型 | 对应 `VkStencilOpState` |
|---|---|---|
| `fail_op` | `enum d3d12_vk_stencil_op` | `failOp` |
| `pass_op` | 同上 | `passOp` |
| `depth_fail_op` | 同上 | `depthFailOp` |
| `compare_op` | `enum d3d12_vk_compare_op` | `compareOp` |
| `compare_mask` | `uint32_t` | `compareMask` |
| `write_mask` | `uint32_t` | `writeMask` |
| `reference` | `uint32_t` | `reference`；恒为 0，由动态状态给 |

`StencilEnable` 为假时 `front` 与 `back` 全为零。`FrontEnable` 或 `BackEnable` 为假时，对应面的三个运算都取 `KEEP`、比较是 `ALWAYS`，两个掩码与参考值仍按描述填。

输出结构不依赖 `vulkan.h`。`D3D12_VK_*` 常量的数值与 Vulkan 相同，仅作描述：比较函数 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2244-2254]，模板运算 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2501-2511]，模板面的字段 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:4182-4191]。

## 映射表

### 比较函数

八种 `D3D12DDI_COMPARISON_FUNC` 取值到 `VkCompareOp`，深度比较与模板比较共用。期望值的来源是 vkd3d-proton 的同名映射 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3900-3924]。

| D3D12 取值 | 名字 | Vulkan 取值 | 名字 |
|---|---|---|---|
| 1 | `NEVER` | 0 | `VK_COMPARE_OP_NEVER` |
| 2 | `LESS` | 1 | `VK_COMPARE_OP_LESS` |
| 3 | `EQUAL` | 2 | `VK_COMPARE_OP_EQUAL` |
| 4 | `LESS_EQUAL` | 3 | `VK_COMPARE_OP_LESS_OR_EQUAL` |
| 5 | `GREATER` | 4 | `VK_COMPARE_OP_GREATER` |
| 6 | `NOT_EQUAL` | 5 | `VK_COMPARE_OP_NOT_EQUAL` |
| 7 | `GREATER_EQUAL` | 6 | `VK_COMPARE_OP_GREATER_OR_EQUAL` |
| 8 | `ALWAYS` | 7 | `VK_COMPARE_OP_ALWAYS` |

0 是 `NEVER` 之外的保留值（D3D12 的 DDI 枚举从 1 起；SDK 的 `D3D12_COMPARISON_FUNC_NONE` 是 0），被使用时按 `NEVER` 翻译。

### 模板运算

八种 `D3D12DDI_STENCIL_OP` 取值到 `VkStencilOp` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3874-3898]。两个枚举的次序不同。

| D3D12 取值 | 名字 | Vulkan 取值 | 名字 |
|---|---|---|---|
| 1 | `KEEP` | 0 | `VK_STENCIL_OP_KEEP` |
| 2 | `ZERO` | 1 | `VK_STENCIL_OP_ZERO` |
| 3 | `REPLACE` | 2 | `VK_STENCIL_OP_REPLACE` |
| 4 | `INCR_SAT` | 3 | `VK_STENCIL_OP_INCREMENT_AND_CLAMP` |
| 5 | `DECR_SAT` | 4 | `VK_STENCIL_OP_DECREMENT_AND_CLAMP` |
| 6 | `INVERT` | 5 | `VK_STENCIL_OP_INVERT` |
| 7 | `INCR` | 6 | `VK_STENCIL_OP_INCREMENT_AND_WRAP` |
| 8 | `DECR` | 7 | `VK_STENCIL_OP_DECREMENT_AND_WRAP` |

0 与 9 及以上是保留值，被使用时按 `KEEP` 翻译。

## 不拒绝的情形与输出

| 情形 | 输出与 `note` |
|---|---|
| `DepthEnable=0` | 不读 `DepthWriteMask` 与 `DepthFunc`，测试与写入都假、比较 `NEVER`，不记 `note` |
| `DepthEnable` 非 0 而 `DepthWriteMask` 不在 0、1 | 写入取 `ALL` 位；`note`：`DepthWriteMask=<原值> is not ZERO (0) or ALL (1), only the ALL bit is used` |
| `DepthEnable` 非 0 而 `DepthFunc` 不在 1～8 | 比较取 `NEVER`；`note`：`DepthFunc=<原值> is not a D3D12DDI_COMPARISON_FUNC value (valid: 1 to 8), translated as NEVER` |
| `StencilEnable=0` | 不读两面，正反面结构全零 |
| `StencilEnable` 非 0 而某面的运算不在 1～8 | 取 `KEEP`；`note`：`<面>.<字段>=<原值> is not a D3D12DDI_STENCIL_OP value (valid: 1 to 8), translated as KEEP` |
| `StencilEnable` 非 0 而某面的比较不在 1～8 | 取 `NEVER`；`note`：`<面>.StencilFunc=<原值> is not a D3D12DDI_COMPARISON_FUNC value (valid: 1 to 8), translated as NEVER` |
| `StencilEnable` 非 0 而 `FrontEnable` 或 `BackEnable` 为 0 | 关的一面取 `KEEP` 与 `ALWAYS`，`face_flag_off` 为真 |

## 拒绝规则

逐项校验按下面的次序做，命中第一条即返回。

| 条件 | 原因串 |
|---|---|
| 描述为空 | `depth-stencil: the description is NULL` |
| `DepthWriteMask` 不在 0、1 | `depth-stencil: DepthWriteMask=<原值> is not ZERO (0) or ALL (1)` |
| `DepthFunc` 不在 1～8 | `depth-stencil: DepthFunc=<原值> is not a D3D12DDI_COMPARISON_FUNC value (valid: <合法范围>)` |
| 正面的运算不在 1～8 | `depth-stencil: FrontFace.<字段>=<原值> is not a D3D12DDI_STENCIL_OP value (valid: <合法范围>)`；字段是 `StencilFailOp`、`StencilDepthFailOp` 或 `StencilPassOp` |
| 正面的比较不在 1～8 | `depth-stencil: FrontFace.StencilFunc=<原值> is not a D3D12DDI_COMPARISON_FUNC value (valid: <合法范围>)` |
| 背面的运算不在 1～8 | `depth-stencil: BackFace.<字段>=<原值> is not a D3D12DDI_STENCIL_OP value (valid: <合法范围>)` |
| 背面的比较不在 1～8 | `depth-stencil: BackFace.StencilFunc=<原值> is not a D3D12DDI_COMPARISON_FUNC value (valid: <合法范围>)` |

两面的四项状态无论 `StencilEnable` 为真还是假都校验；`DepthEnable` 为假时 `DepthFunc` 与 `DepthWriteMask` 也校验。原因串在一次调用里只写一条。

表里只有取值越出枚举一类拒绝。关着的功能的字段取合法值时不拒绝：`DepthEnable=FALSE` 时 `DepthWriteMask` 取 `ZERO` 或 `ALL` 都接受，输出的 `depth_write_enable` 都为假。

## 标志的用法

| 标志 | 为真时调用方的动作 |
|---|---|
| `stencil_reference_dynamic` | 管线布局加 `VK_DYNAMIC_STATE_STENCIL_REFERENCE`，绘制段按 `OMSetStencilRef` 上送参考值 |
| `unsupported` | 为 1 时拒绝码取 `E_NOTIMPL`，为 0 时取 `E_INVALIDARG`；当前没有置真的情形，拒绝一律回 `E_INVALIDARG` |

## 计数与日志

本模块不写日志、不计数、不分配内存。翻译失败的记录由调用方写：图形管线状态在拒绝行里带上本模块交出的原因串，并写清楚是哪个描述字段。
