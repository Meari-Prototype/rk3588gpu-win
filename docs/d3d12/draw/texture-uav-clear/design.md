# 纹理 UAV 清除的设计

本文件写带 UAV 标志的纹理的清除怎样交给 PanVK：两种清除的分支、清除值按视图格式的换算、矩形所用的临时通道、颜色附件用途，以及这一组做法被否决的替代做法。表项与日志行见 [reference.md](reference.md)。

## 职责划分

一次纹理 UAV 清除从 D3D12 的入口走到 PanVK 的命令缓冲，分五层：

| 层 | 做什么 | 位置 |
|---|---|---|
| 入口 | 两个清除入口按视图类别分派：`UAV_TEXTURE` 走纹理一支，原始、结构化与类型化视图走缓冲一支 | `src/panfrost/d3d12/d3d12_cmd_clear.c` 的 `d3d12_cmd_clear_run` |
| 规则头 | 由视图参数与四个值给出清除值：整数清除按格式逐分量截断再解码，浮点清除收 `FLOAT`、`UNORM`、`SNORM` 格式 | `src/panfrost/d3d12/d3d12_uav_clear_rules.h` 的 `d3d12_uav_clear_texture_value` |
| 前端 | 核对视图的 mip 与层范围、按分支录命令；整张清除经后端表，带矩形时开小通道 | `d3d12_cmd_clear.c` 的 `d3d12_cmd_clear_texture` |
| 后端表与转接 | 整张清除一项：四个 32 位值与子资源范围换成 `VkClearColorValue` 与 `VkImageSubresourceRange`，布局写 `GENERAL` | `d3d12_cmd_backend.h` 的"绘制"一节与 `d3d12_draw_panvk.c` 的 `d3d12_panvk_cmd_clear_color_image` |
| PanVK 一侧 | 核对布局与 aspect 后经设备分发表录 `CmdClearColorImage` | `src/panfrost/vulkan/panvk_d3d12_draw.c` 的 `panvk_d3d12_internal_cmd_clear_color_image` |

前端不读写 PanVK 对象的字段，也不引 Vulkan 头；PanVK 一侧不改写前端算好的清除值与范围。

## 背景

D3D12 的纹理 UAV 清除有两种：`ClearUnorderedAccessViewUint` 按位精确地写，`ClearUnorderedAccessViewFloat` 按浮点写且只对 `FLOAT`、`UNORM`、`SNORM` 的 UAV 有效 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:2118-2123]。两个入口的 DDI 原型相同，参数是视图的 GPU 与 CPU 句柄、资源、四个值、矩形个数与矩形数组 [SDK: um/d3d12umddi.h:2005-2021]。视图参数里没有纹理视图的格式与尺寸，格式、mip 与层范围从 16 字节的视图参数读出（[描述符堆的设计](../../binding/descriptor-heaps/design.md#视图参数)）：`element_bytes` 的低 8 位是起始 mip、高 8 位是级数，`first_element` 与 `element_count` 是层范围。

D3D12 的清除矩形是 `RECT`（左、上、右、下）[SDK: um/d3d12umddi.h:806]，按该 mip 的像素计，没有层；一次清除覆盖视图的全部层。

## 两种清除

按矩形个数分两支：

- 矩形个数为 0：整张清。经后端表的 `cmd_clear_color_image` 一次清视图的 mip 与层范围，布局 `GENERAL`。二维与一维的层范围取视图的层；三维的层范围是 z 片，整张清除只能清整个 mip 的全部 z 片，视图只覆盖一部分时写原因跳过。
- 矩形个数大于 0：先临时开一个只含该视图的小通道，再按矩形经后端表的 `cmd_clear_attachments` 清一次，随即结束通道。通道的加载方式是 `LOAD`，矩形之外的像素保留。

整张清除用 `CmdClearColorImage`，带矩形用 `CmdClearAttachments`：两条命令 PanVK 都已实现（`src/panfrost/vulkan/panvk_vX_cmd_meta.c` 的 `panvk_per_arch(CmdClearColorImage)` 与 `panvk_per_arch(CmdClearAttachments)`，都经 `vk_meta` 的清除着色器）[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_cmd_meta.c:299-328]、[参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_cmd_meta.c:348-364]。因此不必新写、编译与登记内部着色器。

## 清除值的换算

清除值先由规则头换成一个类别与四个 32 位字。四个字按 32 位交给后端，类别决定这四个字按 `uint32`、`int32` 还是 `float32` 读：

- 整数清除：第 i 个值放进第 i 个逻辑分量，超出该分量位宽的高位截掉；随后按视图格式的通道类别解码——`UINT` 格式原值放进 `uint32`，`SINT` 格式符号扩展后放进 `int32`，`UNORM`、`SNORM`、半精度与单精度浮点解码成 `float32`。`R8G8B8A8_UNORM` 的 `0x40` 因此换成 `64/255`。
- 浮点清除：只收 `FLOAT`、`UNORM`、`SNORM` 格式，四个值按浮点原样交出；`UNORM` 与 `SNORM` 的钳位交给硬件的清除。纯整数格式的浮点清除在 D3D12 里无效，运行时不会交下来；交下来时写原因跳过。

格式必须是未压缩的 RGBA 格式，通道的类别与位宽须能换算：11 位浮点分量、共享指数格式与压缩格式写原因拒绝。同一个清除值的四个分量只有一种类别；格式里混着整数与浮点分量时（例如 `R11G11B10_FLOAT`）换算不出统一读法的四个字，同样拒绝。

PanVK 一侧与转接不做格式转换：四个字按位复制进 `VkClearColorValue` 的 `uint32` 分量。`vk_meta` 按图像格式把 `VkClearColorValue` 写进图像，整数格式读 `uint32` 分量，浮点与规格化格式读 `float` 分量。

## 矩形

矩形按起始 mip 的宽高求交：负的左上角钳到 0，越界的右下角截断，右不大于左或下不大于上的项跳过；全部项为空时什么也不录。求交之后的矩形覆盖视图的全部层（起始层 0、层数等于视图的层数），与 D3D12 的清除矩形没有层一致。

带矩形的清除要绑定一个颜色附件，因此临时开一个只含该视图的小通道：附件是视图缓存里同键的一份 UAV 视图（`D3D12_TEXTURE_VIEW_CLASS_UAV`，格式与 mip、层范围取视图参数），附件槽 0，aspect 是颜色，清除值就是上面四个字。开通道之前公共解析已结束开着的通道并兑现全部待清（[渲染通道推断](../../render-targets/pass-inference/design.md)）。

## 颜色附件用途

带 `UNORDERED_ACCESS` 标志的纹理在格式有颜色附件特性、且不是深度模板资源、不是压缩格式时，另加 `COLOR_ATTACHMENT` 用途（`d3d12_layout_rules_image_params`）。理由是用途在建图像时定下，而带矩形的清除要把图像当颜色附件绑定；布局类别掩码不因此改变。

格式没有颜色附件特性时不加用途、也不报错：带矩形的清除写原因跳过这一次，整张清除走传输方向的 `CmdClearColorImage`，不受这一项限制。深度模板资源与压缩格式各自另判：前者建出的图像是深度模板图像，Vulkan 没有这样的颜色附件用途；后者的格式表只有采样位、没有渲染目标位。

## 不做的事

- 不用计算着色器清纹理。整张与带矩形两支都有现成的 Vulkan 命令；计算着色器要新写、编译并在内部着色器表里登记。
- 不按 z 片拆整张清除的范围。`CmdClearColorImage` 的范围按层清，拆范围不会缩小它清到的 z 片。
- 不插屏障。D3D12 的资源状态转换由应用的 `ResourceBarrier` 录，清除本身只录清除。
- 不在 PanVK 一侧换算格式。清楚语义要求没有格式转换，换算在前端一次完成。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 整张走 `cmd_clear_color_image`，带矩形开小通道 | 整张一次覆盖视图的 mip 与层；矩形只能经附件清除。两条命令 PanVK 都已实现 | 所有清除都开通道 | [推断] |
| 用 Vulkan 的清除命令，不写内部计算着色器 | 省去着色器的编写、编译与登记；纹理的用途里 `TRANSFER_DST` 恒有，图像总能接清除 | 写一个逐层逐像素的清除着色器 | [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_cmd_meta.c:299-364] |
| 带 UAV 标志的纹理加颜色附件用途 | 用途在建图像时定下，矩形分支之后才能绑定；判据与渲染目标相同 | 在清除时改图像用途（Vulkan 的用途不可变） | [推断] |
| 清除值在前端换算成四个 32 位字 | 两个清除入口的语义是"没有格式转换"，后端只收四个字；换算只此一处 | 把视图格式交给后端，在 PanVK 一侧换算 | [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:2118-2120] |
| 三维的整张清除只接受覆盖整个 mip 的视图 | `CmdClearColorImage` 的范围按层清，清部分 z 片会写到视图之外 | 把 z 片范围换算成多个层范围 | [推断] |
| 矩形覆盖视图的全部层 | D3D12 的清除矩形只有左右上下，没有层 | 按矩形另加层范围（D3D12 没有对应的输入） | [SDK: um/d3d12umddi.h:806] |
