# 深度模板的设计

上级：[深度模板](README.md)。字段对照、映射表与原因串见 [reference.md](reference.md)。

本模块只有一个纯函数 `d3d12_depth_stencil_vk_translate`。输入是深度模板状态对象里存的 `D3D12DDI_DEPTH_STENCIL_DESC_0095` 副本，输出是逐字段对应 `VkPipelineDepthStencilStateCreateInfo` 的结构。函数不建设备、不建 Vulkan 管线、不写日志、不分配内存，也没有返回值之外的状态。

## 为什么做成纯函数

运行时的次序是：建深度模板状态对象 → 建图形管线状态 → 建完之后立即销毁状态对象与着色器对象（[状态对象](../state-objects/design.md)）。深度模板描述要在建图形管线状态时翻译，那时运行时给的描述缓冲可能已经释放。因此状态对象里存整份描述副本，翻译从副本出发。

翻译结果只用于填 Vulkan 的深度模板状态。建 Vulkan 管线要设备、管线布局与渲染通道，这些归图形管线状态的建立入口。把它们放进本模块会让翻译依赖设备，单测也就不能只用一个描述结构运行。

因此本模块的交界是一份描述与一份普通结构：调用方在图形管线状态里接线，单测直接调函数。代价：每次建图形管线状态都要重新翻译一次；管线缓存归 `D12-CACH`。

## 输出结构

| 结构 | 字段 | 对应 Vulkan |
|---|---|---|
| `d3d12_vk_depth_stencil_state` | `depth_test_enable`、`depth_write_enable`、`depth_compare_op` | `VkPipelineDepthStencilStateCreateInfo` 的 `depthTestEnable`、`depthWriteEnable`、`depthCompareOp` |
| 同上 | `depth_bounds_test_enable`、`min_depth_bounds`、`max_depth_bounds` | 同结构的 `depthBoundsTestEnable`、`minDepthBounds`、`maxDepthBounds` |
| 同上 | `stencil_test_enable` | 同结构的 `stencilTestEnable` |
| 同上 | `front`、`back` | 同结构的 `front`、`back`（`VkStencilOpState`） |
| 同上 | `stencil_reference_dynamic` | Vulkan 的模板参考值靠动态状态给，结构里没有对应字段 |
| 同上 | `unsupported`、`reason` | 拒绝的类别与原因，不是 Vulkan 字段 |
| `d3d12_vk_stencil_face` | `fail_op`、`pass_op`、`depth_fail_op`、`compare_op` | `VkStencilOpState` 的同名字段 |
| 同上 | `compare_mask`、`write_mask`、`reference` | `VkStencilOpState` 的 `compareMask`、`writeMask`、`reference` |

`vulkan.h` 不包含在本模块里。头文件把 `VkCompareOp` 与 `VkStencilOp` 的取值声明成 `D3D12_VK_*` 常量，数值与 Vulkan 相同，仅作描述。这样单测与前端可以不链 Vulkan 头，也避免同一个枚举名在 C 里定义两次。数值的依据是 mesa 的 `include/vulkan/vulkan_core.h`：比较函数 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2244-2254]，模板运算 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:2501-2511]，模板面的字段 [参考: mesa/src/mesa-26.0.8/include/vulkan/vulkan_core.h:4182-4191]。

## 深度测试与写掩码

`DepthEnable` 为真时 `depthTestEnable` 为真；为假时深度测试与写入都关闭，`depthWriteEnable` 为假，`depthCompareOp` 输出 `NEVER`。后一项与 vkd3d-proton 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3946-3955]：Vulkan 在深度测试关闭时忽略比较函数，输出一个固定值让结构完整。

`DepthEnable` 为真时 `depthWriteEnable` 取 `DepthWriteMask`：`ALL` 为真，`ZERO` 为假。vkd3d-proton 用按位与取出这一位 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3948]，本模块按枚举的两种取值直接判断。

`DepthEnable` 为假时 `DepthWriteMask` 被忽略：`ZERO` 与 `ALL` 都接受，`depthWriteEnable` 都为假。D3D12 在深度测试关闭时不写深度，写掩码不起作用，这一组合是合法的描述。运行时自己就这样用：开发板实测，运行时在 `11_0` 等级建设备时建一个内部图形管线，它的深度模板描述是 `DepthEnable=0`、`DepthWriteMask=1`、`DepthFunc=2`、`StencilEnable=0`；驱动拒绝这个管线时运行时销毁设备，`D3D12CreateDevice` 回 `0x887a0005`。vkd3d-proton 同样在深度测试关闭时把写入置假、不看写掩码 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3951-3955]。

## 只读被使用的字段

写法按 vkd3d-proton 的 `ds_desc_from_d3d12` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3937-3968]：关着的功能的字段不读，不作为拒绝的理由；被使用的字段越出枚举时取 vkd3d-proton 的缺省值，第一条写进 `note`，由图形管线状态写一行日志，不拒绝。原因：开发板实测运行时对建管线状态的任何拒绝都以 `0x887A0020` 移除设备。

| 关着的功能 | 不读的字段 | 输出 |
|---|---|---|
| 深度测试（`DepthEnable=0`） | `DepthWriteMask`、`DepthFunc` | 测试与写入都假，比较 `NEVER` |
| 模板测试（`StencilEnable=0`） | 两面的开关、四个掩码、两面的三项运算与比较 | 正反面结构全零 |

被使用的字段越出枚举时：比较函数（含 0，即 SDK 的 `D3D12_COMPARISON_FUNC_NONE` [SDK: um/d3d12.h:1586]；DDI 的枚举从 1 起 [SDK: um/d3d12umddi.h:1084]）取 `NEVER`，模板运算取 `KEEP` [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3874-3924]；`DepthWriteMask` 只看 `ALL` 位（同 vkd3d-proton 的 `DepthWriteMask & D3D12_DEPTH_WRITE_MASK_ALL`）。

## 比较函数与模板运算的映射

八种 `D3D12DDI_COMPARISON_FUNC` 与八种 `D3D12DDI_STENCIL_OP` 逐项映射，两张表在 [reference.md](reference.md) 的"映射表"一节；枚举的取值见 [SDK: um/d3d12umddi.h:1082-1092]、[SDK: um/d3d12umddi.h:2835-2845]。深度比较与模板比较共用一个函数，正反面的 `StencilFunc` 用同一张表。

模板运算的两个枚举次序不同，不能按序号平移：D3D12 的 `KEEP` 是 1、Vulkan 的 `KEEP` 是 0；D3D12 的 `INCR_SAT` 是 4，Vulkan 的 `INCREMENT_AND_CLAMP` 是 3。八个取值逐项写出。表外的取值（0 与 9 及以上）按上一节取缺省值。

映射规则与 vkd3d-proton 一致（只读规则，不复制代码）：比较函数 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3900-3924]，模板运算 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3874-3898]。

## 模板测试与正反面

`StencilEnable` 为假时 `stencilTestEnable` 为假，输出里的正反面结构全为零，参考值的动态标志也为假。Vulkan 在模板测试关闭时忽略这两个结构，与 vkd3d-proton 的做法相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3957-3966]。

`StencilEnable` 为真时 `stencilTestEnable` 为真，正反面各用自己的四项状态与掩码：

- `FrontFace` 的三项运算与 `StencilFunc` 映射进 `front`；
- `BackFace` 的同四项映射进 `back`；
- `FrontFaceStencilReadMask`、`FrontFaceStencilWriteMask` 分别进 `front.compareMask`、`front.writeMask`；
- `BackFaceStencilReadMask`、`BackFaceStencilWriteMask` 分别进 `back.compareMask`、`back.writeMask`。

两个掩码在 DDI 的结构里与两面的四项状态分开存放：正面掩码在正面结构之前，背面掩码在 `DepthBoundsTestEnable` 之后 [SDK: um/d3d12umddi.h:11392-11408]。D3D12 的公开描述 `D3D12_DEPTH_STENCIL_DESC` 只有一对共用掩码 [SDK: um/d3d12.h:1557-1567]，DDI 的 0095 拆成两对，翻译按 DDI 的两对填。

## 按面关闭模板

D3D12 的 `FrontEnable` 与 `BackEnable` 按面关闭模板：为假的那一面不做模板测试，也不写模板。Vulkan 只有一个 `stencilTestEnable`，没有按面的开关。

本模块把关闭的那一面翻成"三个运算都是 KEEP、比较是 ALWAYS"，掩码仍按输入保留，参考值仍为 0。这一份状态与 D3D12 的语义等价：

- 比较 `ALWAYS` 恒成立，不丢弃片元，与"不做模板测试"相同；
- 三个运算都是 `KEEP`，无论比较与深度测试的结果如何都不改模板，与"不写模板"相同；
- 掩码在运算为 `KEEP` 时不起作用，保留它们是为了输出与描述逐字段对应，也供建成行核对。

`StencilEnable` 为真而两面都关闭时，`stencilTestEnable` 仍为真，两面都不写模板：D3D12 的模板测试开着但没有一面参与，效果与不做模板测试相同。

vkd3d-proton 的 `ds_desc_from_d3d12` 不读 `FrontEnable` 与 `BackEnable`，两面一律按描述映射 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3957-3966]。这两个字段的语义没有参考：DDI 头 [SDK: um/d3d12umddi.h:11392-11408] 与公开文档都没有说明，D3D12 的公开描述里也没有这两项。本模块按 DDI 的字段处理，两面都为真时与 vkd3d-proton 的输出相同；`StencilEnable` 为真而任一面开关为 0 时置 `face_flag_off`，图形管线状态写一行（深度模板状态对象与两个开关的原值），这一处理由开发板上的实收值定论。

## 动态参考值

模板参考值不在描述里，Vulkan 用动态状态 `VK_DYNAMIC_STATE_STENCIL_REFERENCE` 在命令上给。本模块把 `front.reference` 与 `back.reference` 都置 0，模板测试开着时把 `stencil_reference_dynamic` 置真，调用方据此设动态状态；绘制段按 `OMSetStencilRef` 上送取值。模板测试关闭时不置这个标志，参考值不参与。

vkd3d-proton 同样把 `reference` 置 0，由 `OMSetStencilRef` 设动态状态 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3935-3936]。

## 深度范围测试

`DepthBoundsTestEnable` 非 0 按真收下，置 `depth_bounds_test_enable`；转换结果里的 `min_depth_bounds` 与 `max_depth_bounds` 保留缺省 0 与 1，两个界限由 `OMSetDepthBounds` 在命令上给出，绘制前经后端表交进命令缓冲（见[动态状态](../../draw/dynamic-state/design.md)）。

Vulkan 固定功能的 `depthBoundsTestEnable` 仍为假：PanVK 的物理设备报 `depthBounds = false`，打开它会被校验层拒绝。测试改由片元着色器的序言做，序言读已存深度并丢弃不通过的样本。开关为假时不置位、不加序言，编译结果与没有这一项时逐条相同。做法与取舍见[深度范围测试的设计](../../advanced/depth-bounds/design.md)。

## 拒绝与 `unsupported`

翻译入口成功时返回空指针，`reason` 为空串；失败时把原因写进 `reason`，返回它的指针，调用方据此拒绝建图形管线状态。原因串写出对象、字段与原值，例：

```
depth-stencil: the description is NULL
```

拒绝只有一种：描述为空（`unsupported` 为 0，`E_INVALIDARG`）。表外取值不拒绝，见"只读被使用的字段"一节。深度范围测试不再拒绝。

失败时输出结构里可能带上出错项之前已经翻译好的字段。调用方必须先看返回值，非空时不得使用输出。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 纯函数，只收描述副本 | 运行时在建图形管线状态之前可能释放描述缓冲；单测可以不建设备 | 在翻译里查能力、建 Vulkan 对象 | [状态对象](../state-objects/design.md)的复制规则 |
| 输出普通结构，不输出 `VkPipeline` | Vulkan 管线要设备、管线布局与渲染通道，归图形管线状态 | 翻译里建管线 | 运行时的次序 |
| 自声明 Vulkan 常量镜像 | 前端与单测不链 Vulkan 头；避免枚举名重复定义 | 包含 `vulkan.h` | mesa 的 `vulkan_core.h` 数值 |
| 深度关闭时比较输出 `NEVER` | Vulkan 忽略这一项，固定值让结构完整 | 保留 `DepthFunc` 的映射 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3951-3955] |
| 深度关闭时忽略写掩码，写入置假 | D3D12 在深度测试关闭时不写深度；运行时的内部图形管线带 `DepthEnable=0`、`DepthWriteMask=1`，拒绝它会让 `11_0` 等级无法创建设备 | 写掩码不是 `ZERO` 时拒绝 | 开发板实测；[参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3951-3955] |
| 模板关闭时两面结构全零 | Vulkan 忽略，与 vkd3d-proton 相同 | 照描述填出两面 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3962-3966] |
| 关闭的一面用 KEEP 与 ALWAYS | 与 D3D12 的按面关闭在效果上等价 | 忽略这两个开关 | D3D12 的按面语义 |
| 关闭的一面保留掩码 | 输出与描述逐字段对应，供建成行核对 | 把掩码清零 | 同上 |
| 参考值置 0 并记动态标志 | 参考值由 `OMSetStencilRef` 给，不在描述里 | 把参考值当静态状态填 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3935-3936] |
| 深度范围测试收下开关，测试放到片元序言 | PanVK 报 `depthBounds = false`，Vulkan 的固定功能不能用；D3D12 的界限在命令上给，管线状态只存开关 | 按能力拒绝（运行时把 `DepthBoundsTestEnable` 的管线状态当成不支持） | [深度范围测试的设计](../../advanced/depth-bounds/design.md) |
| 只读被使用的字段，表外取值取缺省值并写一行 | 关着的功能里常是 0 或表外值；拒绝会移除设备 | 先查全部字段的枚举再看开关 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:3937-3968] |
