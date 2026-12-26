# 其它 12_x 选项的参考

上级：[其它 12_x 选项](README.md)。做法与理由见 [design.md](design.md)；外部规则见 [platform.md](platform.md)；测试见 [testing.md](testing.md)。

## 表项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c`，命令列表表的填表在 `d3d12_cmd_area.c`。三个入口都返回 `VOID`：

| 下标 | 入口 | 原型 | 参数 |
|---|---|---|---|
| 69 | `pfnOmSetAlphaBlendFactor` | `PFND3D12DDI_OM_SETALPHABLENDFACTOR_0092` | 不实施，保持通用的桩 [SDK: um/d3d12umddi.h:11242] |
| 70 | `pfnOmSetFrontAndBackStencilRef` | `PFND3D12DDI_OM_SETFRONTANDBACKSTENCILREF_0095` | `hCommandList`、`FrontStencilRef`、`BackStencilRef` [SDK: um/d3d12umddi.h:11583-11584] |
| 71 | `pfnRSSetDepthBias` | `PFND3D12DDI_SET_DEPTH_BIAS_STATE_0099` | `hCommandList`、`DepthBias`、`DepthBiasClamp`、`SlopeScaledDepthBias`，三个 `FLOAT` [SDK: um/d3d12umddi.h:12151-12152] |
| 72 | `pfnIASetIndexBufferStripCutValue` | `PFND3D12DDI_SET_INDEX_BUFFER_STRIP_CUT_VALUE_0099` | `hCommandList`、`IBStripCutValue` [SDK: um/d3d12umddi.h:12154-12155] |

三个入口在下标 70～72，命令列表表 0108 版的结构里也在这个位置 [SDK: um/d3d12umddi.h:13382-13384]。头文件的 `PFND3D12DDI_SET_DEPTH_BIAS_STATE_0099` 只给出三个 `FLOAT`、没有参数名，次序按 SDK 的 `RSSetDepthBias(Bias, BiasClamp, SlopeScaledBias)` 取常数项、钳位、斜率项。

### 命令列表的状态

三个入口写进命令列表内嵌的绘制状态（`struct d3d12_cmd_draw_state`，`d3d12_cmd_draw.h`）：

| 字段 | 类型 | 写入入口 | 含义 |
|---|---|---|---|
| `stencil_ref_front`、`stencil_ref_back` | `uint32_t` | `pfnOmSetStencilRef`（两值相同）、`pfnOmSetFrontAndBackStencilRef` | 正反两面的模板参考值 |
| `depth_bias_set` | `bool` | `pfnRSSetDepthBias` 置真，`pfnSetPipelineState` 置假 | 自上一次设管线状态以来列表设过深度偏移 |
| `depth_bias_constant`、`depth_bias_clamp`、`depth_bias_slope` | `float` | `pfnRSSetDepthBias` | 三个浮点原值 |
| `strip_cut_set` | `bool` | `pfnIASetIndexBufferStripCutValue` 置真，`pfnSetPipelineState` 置假 | 自上一次设管线状态以来列表设过条带切断 |
| `strip_cut_value` | `uint32_t` | `pfnIASetIndexBufferStripCutValue` | DDI 原值 0～2，表外取值照存 |

### 脏位

`d3d12_cmd_draw.h` 的脏位：

| 宏 | 值 | 由谁置上 |
|---|---|---|
| `D3D12_CMD_DRAW_DIRTY_STENCIL_REFERENCE` | 0x40 | 两个模板参考值入口 |
| `D3D12_CMD_DRAW_DIRTY_DEPTH_BIAS` | 0x80 | `pfnRSSetDepthBias`；换管线状态（`pfnSetPipelineState`）、重交图形状态、复位 |
| `D3D12_CMD_DRAW_DIRTY_TOPOLOGY` | 0x1 | `pfnIASetIndexBufferStripCutValue`（条带切断在绘制前的拓扑一步判） |
| `D3D12_CMD_DRAW_DIRTY_ALL` | 0xff | 复位与设管线状态 |

刷新在 `d3d12_cmd_draw_flush_dynamic`（动态状态三项）与准备函数的拓扑一步（条带切断）。

### 命令包

三个入口在 Bundle 上录成命令包（`d3d12_cmd_bundle.h`）：

| 类型号 | 命令包 | 参数 |
|---|---|---|
| 27 | `OM_SET_FRONT_AND_BACK_STENCIL_REF` | 正面与背面的参考值 |
| 28 | `RS_SET_DEPTH_BIAS` | 常数项、钳位、斜率项 |
| 29 | `IA_SET_INDEX_BUFFER_STRIP_CUT_VALUE` | 条带切断的原值 |

重放时三种命令包各调一次与直接列表相同的入口，因此参数核对只有一份。三个入口都在 Bundle 的允许清单里（`d3d12_cmd_list_state.c` 的 `cmd_list_entry_on_bundle`）；`pfnOmSetAlphaBlendFactor` 不在清单里。

## 日志行

原因只写第一次、之后计数；详细行只在详细档写。

### 原因行

| 触发 | 原文 |
|---|---|
| 条带切断的值在 0～2 之外 | `pfnIASetIndexBufferStripCutValue: command list <列表>: IBStripCutValue=<值> is outside the table (0 disabled, 1 0xFFFF, 2 0xFFFFFFFF), it is stored as is and primitive restart stays off` |
| 带索引绘制的条带切断与拓扑或索引格式不符 | `<绘制入口>: command list <列表>: IBStripCutValue=<值> (<set by pfnIASetIndexBufferStripCutValue|from the pipeline state>) but topology <拓扑> with <16|32>-bit indices cannot use it, primitive restart stays off` |
| 深度偏移的后端失败 | `d3d12_cmd_draw_flush_dynamic: command list <列表>: backend cmd_set_depth_bias returned HRESULT 0x<码> (enable <0|1>, constant <g>, clamp <g>, slope <g>)` |
| 模板参考值的后端失败 | `d3d12_cmd_draw_flush_dynamic: command list <列表>: backend cmd_set_stencil_reference returned HRESULT 0x<码>` |

PanVK 一侧还有两条：钳位非 0 而内部设备没有启用 `depthBiasClamp` 时按 0 设并写一行（`panvk_d3d12: set depth bias: depthBiasClamp <g> is not applied (device->vk.enabled_features.depthBiasClamp is 0), the clamp is set to 0; constant <g>, slope <g> and enable <u> are set as given`）；两面参考值的参数为空时写一行并回 `VK_ERROR_INITIALIZATION_FAILED`。

### 详细行

| 触发 | 原文 |
|---|---|
| 存两面参考值 | `pfnOmSetFrontAndBackStencilRef: command list <列表>: stencil reference stored: front <n>, back <n>` |
| 存深度偏移 | `pfnRSSetDepthBias: command list <列表>: depth bias stored: constant <g>, clamp <g>, slope <g>` |
| 存条带切断 | `pfnIASetIndexBufferStripCutValue: command list <列表>: index buffer strip cut value stored: <值>` |
| 设模板参考值 | `d3d12_cmd_draw_flush_dynamic: command list <列表>: stencil reference set: front <n>, back <n>` |
| 设深度偏移 | `d3d12_cmd_draw_flush_dynamic: command list <列表>: depth bias set: enable <0|1>, constant <g>, clamp <g>, slope <g> (list <0|1>)`；末尾的 `list` 是值的来处（1 表示列表设过，0 表示取管线状态的值） |

## 能力位

三项能力由运行时按协商到的 DDI 版本回答，驱动的 1006 没有这三项字段：

| 应用侧查询 | 字段 | 驱动侧依据 |
|---|---|---|
| `D3D12_FEATURE_D3D12_OPTIONS14` | `IndependentFrontAndBackStencilRefMaskSupported` | DDI 版本不低于 0095（入口 70 与 `D3D12DDI_DEPTH_STENCIL_DESC_0095` 的背面掩码） |
| `D3D12_FEATURE_D3D12_OPTIONS15` | `DynamicIndexBufferStripCutSupported` | DDI 版本不低于 0099（入口 72） |
| `D3D12_FEATURE_D3D12_OPTIONS16` | `DynamicDepthBiasSupported` | DDI 版本不低于 0099（入口 71） |

本驱动报 0110，三项都由运行时回答为真。探针的能力行打印这三项的取值，上板时应都为 1。

## 开关

本模块没有开关。深度偏移与条带切断的取值规则由管线状态与命令列表的状态决定，没有环境变量；诊断用的 `RK_VK_GS` 影响几何着色器与视口号输出，与本模块无关。
