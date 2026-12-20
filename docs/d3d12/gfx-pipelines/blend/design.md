# 混合与逻辑运算的设计

上级：[混合与逻辑运算](README.md)。字段对照、映射表与原因串见 [reference.md](reference.md)。

本模块只有一个纯函数 `d3d12_blend_vk_translate`。输入是混合状态对象里存的 `D3D12DDI_BLEND_DESC_0010` 副本、被使用的附件个数、空附件掩码与内部设备的图形能力，输出是逐字段对应 `VkPipelineColorBlendStateCreateInfo` 与 `VkPipelineColorBlendAttachmentState` 的结构。函数不建设备、不建 Vulkan 管线、不写日志、不分配内存，也没有返回值之外的状态。

## 为什么做成纯函数

运行时的次序是：建混合状态对象 → 建图形管线状态 → 建完之后立即销毁状态对象与着色器对象（[状态对象](../state-objects/design.md)）。混合描述要在建图形管线状态时翻译，那时运行时给的描述缓冲可能已经释放。因此状态对象里存整份描述副本，翻译从副本出发。

翻译结果只用于填 Vulkan 的颜色混合状态。建 Vulkan 管线要设备、管线布局与渲染通道，这些归图形管线状态的建立入口。内部设备的能力由调用方取好（后端表的 `gfx_caps` 一项，见 [内部设备](../../backend/device-mode/design.md)）再传进来，本模块不查设备，单测只用一个描述结构与一份能力结构就能运行。

## 写法的来源

写法按 vkd3d-proton 的 `blend_attachment_from_d3d12`、`blend_desc_from_d3d12`、建管线状态时的渲染目标循环与双源处理 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4082-4108, 4190-4217, 5539-5603, 5719-5730]：只翻被使用的附件与被使用的字段；被使用的字段越出枚举时取 vkd3d-proton 的缺省值，不拒绝。原因：开发板实测运行时对建管线状态的任何拒绝（`E_INVALIDARG` 或 `E_NOTIMPL`）都以 `0x887A0020` 移除设备，过严的拒绝直接使应用失去设备。

## 输出结构

| 结构 | 字段 | 对应 Vulkan |
|---|---|---|
| `d3d12_vk_color_blend_state` | `logic_op_enable`、`logic_op` | `VkPipelineColorBlendStateCreateInfo` 的 `logicOpEnable`、`logicOp` |
| 同上 | `attachment_count`、`attachments[8]` | 同结构的 `attachmentCount`、`pAttachments` |
| 同上 | `alpha_to_coverage_enable` | `VkPipelineMultisampleStateCreateInfo` 的 `alphaToCoverageEnable`，不属颜色混合状态 |
| 同上 | `independent_blend_enable`、`dual_source`、`uses_blend_factor` | 前两项写进建成行与说明，后者决定是否设动态 blend constants；Vulkan 的颜色混合状态里没有这三个字段 |
| 同上 | `note` | 第一个越出枚举而按缺省值翻译的字段，由图形管线状态写一行日志 |
| 同上 | `unsupported`、`reason` | 拒绝的类别与原因，不是 Vulkan 字段 |
| `d3d12_vk_blend_attachment` | `blend_enable`、四个因子、两个运算、`color_write_mask` | `VkPipelineColorBlendAttachmentState` 的同名字段 |

`attachment_count` 是调用方给的渲染目标个数（管线状态的 `NumRenderTargets`，不大于 8），只有前 `attachment_count` 个附件被填写，其余为零。`NumRenderTargets` 为 0 的管线（运行时建内部图形管线时就是这样）一个附件也不读。

`vulkan.h` 不包含在本模块里。头文件把 `VkBlendFactor`、`VkBlendOp`、`VkLogicOp` 与 `VkColorComponentFlagBits` 的取值声明成 `D3D12_VK_*` 常量，数值与 Vulkan 相同，仅作描述。数值的依据是 mesa 的 `include/vulkan/vulkan_core.h`：因子 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2294-2315]，运算 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2317-2322]，逻辑运算 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2513-2531]，写掩码位 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:3155-3161]。

## 被使用的附件

只翻前 `NumRenderTargets` 个附件。`IndependentBlendEnable` 为真时附件 i 取 `RenderTarget[i]`；为假时都取 `RenderTarget[0]`，`RenderTarget[1..7]` 的取值不读，可以是任意值 [SDK: um/d3d12umddi.h:2825]。独立混合、`NumRenderTargets=2` 而 RT2～7 全 0（因子与运算都是表外的 0）时照样翻译成功。

空附件（渲染目标格式为 `UNKNOWN`、格式不能作颜色附件，或管线没有像素着色器，见 [图形管线状态](../graphics-pso/design.md)）由调用方经空附件掩码交下。这样的附件按 vkd3d-proton 清零：不混合、写掩码 0 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5600-5601]。

## 一个附件的翻译

`BlendEnable` 与写掩码都非 0 时才映射四个因子与两个运算，否则整个附件不混合 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4085-4108]。不混合的附件交出固定的 `ONE`/`ZERO`/`ADD`，不交 D3D12 填的因子：Vulkan 规定设备没开 `dualSrcBlend` 特性时任何附件都不能用 SRC1 系列因子，这条不看 `blendEnable` [参考: ext-src/vulkan-docs/chapters/framebuffer.adoc:229-256]；不混合的附件不读因子与运算 [参考: ext-src/vulkan-docs/chapters/framebuffer.adoc:206-209]，换成固定值不改变画面。写掩码只取低 4 位，逐位映射到 `colorWriteMask`。

19 个 `D3D12DDI_BLEND` 因子、5 个 `D3D12DDI_BLEND_OP` 运算与 16 个 `D3D12DDI_LOGIC_OP` 逻辑运算逐项映射，三张表在 [reference.md](reference.md)。两个枚举的次序不同，不能按序号平移：例如 D3D12 的 `DEST_COLOR` 是 9，Vulkan 的 `DST_COLOR` 是 4。被使用的字段越出枚举（因子 0、12、13、22 及以上，运算 0、6 及以上，逻辑运算 16 及以上）时按 vkd3d-proton 取缺省值：因子 `ZERO`、运算 `ADD`、逻辑运算 `NO_OP` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4054-4106, 4184-4187]，第一条写进 `note`。

颜色与 alpha 的两个运算各自映射、按原样交出。D3D12 与 Vulkan 核心规范都允许两路用不同的运算，"两个运算必须相同"只对 `VK_EXT_blend_operation_advanced` 的高级运算成立 [参考: ext-src/vulkan-docs/chapters/framebuffer.adoc:258-261]。PanVK 两路分开处理：混合方程的 `rgb_func` 与 `alpha_func` 各取一个运算 [参考: mesa 的 src/panfrost/vulkan/panvk_vX_blend.c:343-350]，任一路是 MIN 或 MAX 时这个渲染目标改用混合着色器 [参考: mesa 的 src/panfrost/lib/pan_blend.c:64-74]。

## 逻辑运算

`logicOpEnable` 取 `RenderTarget[0]` 的 `LogicOpEnable`；`LogicOp` 只在开着时读，不开时 `logic_op` 为 `NO_OP` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4196-4197]。Vulkan 的逻辑运算对全部颜色附件生效，没有逐附件的开关。

拒绝只保留 vkd3d-proton 也拒绝的两条，都对被使用的附件判 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5585-5597]：

- 同一附件的 `BlendEnable` 与 `LogicOpEnable` 同时为真 [SDK: um/d3d12umddi.h:2811]；
- `IndependentBlendEnable` 为真而被使用的渲染目标开逻辑运算。

## 双源混合

四个 SRC1 因子取像素着色器的第二个输出，映射到 Vulkan 的 `SRC1_COLOR` 等四个因子。识别条件同 vkd3d-proton 的 `is_dual_source_blending`：`RenderTarget[0]` 开混合、写掩码非 0，且四个因子中任一为 SRC1 因子 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4204-4217]。

双源时只有附件 0 能写：附件 1 起置为不混合、写掩码 0，不拒绝 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5719-5730]。D3D11 功能规范把双源时写其它输出定为结果未定义，不是参数错误。`RenderTarget[0]` 不是双源时，其它开着混合的附件用 SRC1 因子照样翻译。

## 内部设备的能力

三项写法要内部设备启用对应的特性，没有启用时写原因拒绝并置 `unsupported`（图形管线状态回 `E_NOTIMPL`），不翻成 Vulkan 的无效用法：

| 写法 | 特性 | 依据 |
|---|---|---|
| 开逻辑运算 | `logicOp` | vkd3d-proton 在设备不支持时同样拒绝 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5610-5615] |
| 开着混合的附件用 SRC1 因子 | `dualSrcBlend` | VUID-VkPipelineColorBlendAttachmentState-srcColorBlendFactor-00608 至 -00611 [参考: ext-src/vulkan-docs/chapters/framebuffer.adoc:229-256] |
| 被使用的附件之间不相同（含空附件清零、双源时附件 1 起不写） | `independentBlend` | VUID-VkPipelineColorBlendStateCreateInfo-pAttachments-00605 |

PanVK 报告这三项，内部设备都启用（[内部设备](../../backend/device-mode/design.md)的启用名单）。

## alpha 转覆盖

`AlphaToCoverageEnable` 只交出布尔值，不改变任何附件字段。Vulkan 的同名字段在多重采样状态里；图形管线状态把它与采样数、采样掩码一起填。

## 动态混合因子

`BLEND_FACTOR`、`INVBLEND_FACTOR`、`ALPHA_FACTOR` 与 `INV_ALPHA_FACTOR` 映射到 Vulkan 的四个 CONSTANT 因子，与 vkd3d-proton 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4040-4055]。取值来自命令上的 blend constants，本模块只把"开着混合的附件用到了动态因子"记进 `uses_blend_factor`。

## 拒绝与 `unsupported`

翻译入口成功时返回空指针，`reason` 为空串；失败时把原因写进 `reason`，返回它的指针。拒绝的情形：上面两条逻辑运算的组合（`unsupported` 为 0，`E_INVALIDARG`）、三项能力缺失（`unsupported` 为 1，`E_NOTIMPL`），以及描述或能力为空、附件个数越过 8（调用方不会交下）。原因串写出对象、字段与原值，例：

```
blend: RenderTarget[0].BlendEnable=1 and LogicOpEnable=1 cannot both be true
```

失败时输出结构里可能带上出错项之前已经翻译好的字段。调用方必须先看返回值，非空时不得使用输出。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 纯函数，只收描述副本与能力结构 | 运行时在建图形管线状态之前可能释放描述缓冲；单测可以不建设备 | 在翻译里查设备、建 Vulkan 对象 | [状态对象](../state-objects/design.md)的复制规则 |
| 只翻前 `NumRenderTargets` 个附件、只读被使用的字段 | 未用的槽与关闭的功能里常是 0 或表外值；拒绝会移除设备 | 八个附件、全部字段先查枚举 | vkd3d-proton 的渲染目标循环 |
| 表外取值取缺省值并写一行 | 同上；vkd3d-proton 只写 FIXME | 拒绝 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4054-4106] |
| 写掩码为 0 的附件按不混合 | 与 vkd3d-proton 一致；不写入的附件不需要混合 | 保留因子 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:4085-4108] |
| 双源时附件 1 起不写，不拒绝 | Vulkan 的双源只写第一个颜色附件；D3D 把写其它输出定为未定义结果 | 拒绝其余附件开混合 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5719-5730] |
| 颜色与 alpha 运算各自原样交出 | 两路互不约束；PanVK 两路分开处理 | 要求两路同类 | [参考: ext-src/vulkan-docs/chapters/framebuffer.adoc:258-261] |
| 缺能力时拒绝 | 不翻成 Vulkan 的无效用法 | 照交 | 上表 |
