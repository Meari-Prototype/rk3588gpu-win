# 多视口与裁剪距离的参考

上级：[多视口与裁剪距离](README.md)。步骤与理由见 [design.md](design.md)。

## 函数

| 函数 | 位置 | 参数与返回 |
|---|---|---|
| `d3d12_draw_viewport_limit(const struct d3d12_gfx_caps *caps, uint32_t cap)` | `src/panfrost/d3d12/d3d12_draw_rules.h` | 纯函数。`caps` 为空或 `multi_viewport` 为假时返回 1；`max_viewports` 为 0 时返回 1；否则返回 `max_viewports` 与 `cap` 中较小者。`cap` 传 `D3D12_CMD_DRAW_MAX_VIEWPORTS`（16） |
| `d3d12_caps_gs_switch_from_text(const char *text)` | `src/panfrost/d3d12/d3d12_caps_rules.h` | 纯函数。开关原文为空或不是 `"0"` 时返回 1，等于 `"0"` 时返回 0 |
| `d3d12_caps_vp_rt_index_for_adapter(const struct d3d12_caps_adapter_hw *hw, int gs_switch_on, struct d3d12_caps_vp_rt_result *out)` | 同上 | 纯函数。按判定次序填 `supported`、`basis` 与 `arch`：没有硬件事实、架构号不是 10、开关关闭依次返回假，其余返回真 |
| `d3d12_caps_gs_switch_on(void)` | `src/panfrost/d3d12/d3d12_caps.c` | 读环境变量 `RK_VK_GS` 并交给上一行的纯函数判定。单测钩子 `d3d12_caps_set_test_gs_switch(int on)` 可替换读到的值，驱动代码不使用 |
| `d3d12_device_check_vp_rt_index(struct d3d12_device *dev)` | `src/panfrost/d3d12/d3d12_device.c` | 建设备之后核对适配器与设备两侧的回答；只写日志，不改变回答与返回码 |

`d3d12_caps_vp_rt_result` 的三个字段：

| 字段 | 含义 |
|---|---|
| `supported` | 适配器对这一位的回答，1 为真、0 为假 |
| `basis` | 得出回答的依据：`D3D12_CAPS_VP_RT_SUPPORTED`、`_NO_HW`、`_ARCH`、`_GS_OFF` |
| `arch` | GPU 号换计算的架构号；没有硬件事实时为 0 |

## 图形能力字段

| 字段 | 取值 | 用途 |
|---|---|---|
| `multi_viewport` | 内部逻辑设备的启用特性 `multiViewport` | 决定有效上限：假为 1 |
| `max_viewports` | 启用多视口时取物理设备的 `maxViewports`，否则为 1 | 有效上限的上界，另截到 16 |
| `shader_output_viewport_index` | 启用特性 `shaderOutputViewportIndex` | 顶点段等非几何段的输出写 `SV_ViewportArrayIndex` 时要求（同译出的 `ShaderViewportIndexLayerEXT`）；几何段的输出不要求；建设备后的核对读它 |
| `shader_output_layer` | 启用特性 `shaderOutputLayer` | 顶点段等非几何段的输出写 `SV_RenderTargetArrayIndex` 时要求（同译出的 `ShaderViewportIndexLayerEXT`）；几何段的输出不要求；建设备后的核对读它 |

后两项与 `geometryShader` 同一条开关：PanVK 只在架构 10 且 `RK_VK_GS` 不为 `0` 时报告。启用的五项特性见[设备模式的设计](../../backend/device-mode/design.md)的"启用特性"。

## 命令列表入口

两个入口只读上限并截断，不写命令缓冲；换算、脏位与刷新见[动态状态的参考](../../draw/dynamic-state/reference.md)。

| 入口 | 个数为 0 | 个数超过有效上限 | 存下的数组 |
|---|---|---|---|
| `pfnRsSetViewports`（25） | 记未设，置视口与裁剪框两位脏位 | 写一行原因，仅存前上限个 | `viewport[]`，定长 16 |
| `pfnRsSetScissorRects`（26） | 记未设，置裁剪框脏位 | 写一行原因，仅存前上限个 | `scissor[]`，定长 16 |

有效上限记在绘制状态的 `viewport_limit`：第一次用到时计算并写入，之后两个入口都读它。状态没有分配、`pViewports` 或 `pRects` 为空而个数大于 0 时的行为与动态状态同一份。

## 开关

| 名称 | 位置 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|---|
| `RK_VK_GS` | 进程的环境变量 | `"0"` 关闭几何着色器与视口号、层号输出；未设、空串与其它的取值都打开 | 打开 | D3D12 一侧每次回答 1006 与建设备后的核对时读一次；PanVK 一侧在枚举物理设备时读一次（`panvk_gs_enabled_init`），`panvk_sample_locations.c` 另读同一个开关。两边要同时改 |

开关对 1006 这一位的影响：关闭时回答假并写一行原因；打开且架构号为 10 时回答真。它同时决定 `shaderClipDistance`、`shaderCullDistance` 与两项视口输出特性的报告。

## 日志行

视口与裁剪框的上限：

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `<入口名>: command list <列表>: Count=<个数> exceeds the limit <上限>, only the first <上限> are stored` | 个数超过有效上限，仅存前上限个 | 两个入口各按原因键只写第一次 |
| `<入口名>: command list <列表>: multiViewport is not enabled in the internal device's gfx caps (maxViewports=<值>), the viewport and scissor limit is 1` | 多视口未启用，上限为 1 | 每个入口只写第一次 |
| `<入口名>: command list <列表>: multiViewport is enabled but maxViewports=<值>, the viewport and scissor limit is 1` | 多视口已启用而 `maxViewports` 计算 1 | 每个入口只写第一次 |
| `<入口名>: command list <列表>: the device or the backend table has no gfx caps entry, so the viewport and scissor limit stays 1 and draws with an adjacency topology are skipped (geometryShader cannot be read)` | 设备或后端表没有图形能力一项（图形能力在每个命令列表的绘制状态上取一次，与带邻接拓扑的核对共用） | 每个入口只写第一次 |
| `<入口名>: command list <列表>: the backend gfx caps entry returned false, so the viewport and scissor limit stays 1 and draws with an adjacency topology are skipped (geometryShader cannot be read)` | 图形能力一项返回假 | 每个入口只写第一次 |

`<入口名>` 是 `pfnRsSetViewports` 或 `pfnRsSetScissorRects`，上限的原因以各自的入口名登记，因此两个入口各写一次。

1006 这一位的原因行与建设备核对的原因行原文见[能力回答的参考](../../loading/caps/reference.md)的"日志行"：回答时按依据写其中一行，建设备后只在两侧不同或取不到图形能力时写一行。
