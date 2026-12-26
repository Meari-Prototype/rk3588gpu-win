# 多重采样解析的设计

本文件写多重采样解析（`D12-RT-RSLV`）的设计：从 D3D12 的两个表项到 `vk_meta` 的分层、解析方式的分派、采样器反馈的转码、请求的判定次序、格式族与 sRGB 的规则、整数与模板不取平均，以及设计选择。

## 背景

D3D12 的解析把多重采样纹理的一个子资源合成单采样：`ResolveSubresource` 解析整个子资源、按平均合成；`ResolveSubresourceRegion` 可以只解析源的一个矩形、写到目的的指定坐标，方式可选最小、最大、平均或解压 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12graphicscommandlist1-resolvesubresourceregion.md:111-131]。`ResolveSubresource` 等于"整个子资源、目的坐标 (0,0)、方式平均"的 `ResolveSubresourceRegion`，且要求两端尺寸相同 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12graphicscommandlist-resolvesubresource.md:91]。

## 分层

| 层 | 所在 | 做什么 |
|---|---|---|
| 前端规则 | `d3d12_resolve_rules.h` 的 `d3d12_resolve_plan_make` | 纯函数：把一次请求判成四条路之一，并填好后端要的区域结构；不分配内存、不写日志、不访问设备 |
| 入口 | `d3d12_cmd_resolve.c` 的 `resolve_record`（两个表项共用） | 写关键行，经公共解析核对录制态，核对两端资源，调规则，按路径调后端表，写拒绝行与详细行 |
| 后端项 | `d3d12_cmd_backend.h` 的 `cmd_resolve_image` | 前端结构 `struct d3d12_draw_image_resolve`（`d3d12_draw_types.h`）交给后端；前端不包含 Vulkan 头 |
| 转接 | `d3d12_draw_panvk.c` 的 `d3d12_panvk_cmd_resolve_image` | 换成 `VkResolveImageInfo2`（两端布局 `VK_IMAGE_LAYOUT_GENERAL`、一个区域），方式与转换位挂在 `VkResolveImageModeInfoKHR` 上 |
| PanVK 一侧 | `panvk_d3d12_draw.c` 的 `panvk_d3d12_internal_cmd_resolve_image` | 核对参数后经设备分发表录 `CmdResolveImage2` |
| `vk_meta` | PanVK 的 `CmdResolveImage2` 调 `vk_meta_resolve_image2` | 用片元着色器逐像素读源的样本、按方式合成后写进目的 [参考: mesa 的 src/panfrost/vulkan/panvk_vX_cmd_meta.c:286-296] |

两个表项之外，解析的公共主体 `d3d12_cmd_resolve_record` 也供显式渲染通道的结束时逐项调用（`pfnEndRenderPass`，见[渲染通道接口的设计](../../cmd-12x/render-pass-ddi/design.md)）：那一路的谓词参数传假，读都不读谓词状态，与没有谓词时录进后端的调用相同。两个表项本身按下面的规则受谓词控制。

入口经公共解析 `d3d12_cmd_list_recording_target` 取设备与当前命令缓冲。公共解析在回真之前结束开着的渲染通道并兑现全部待清（[渲染通道推断](../pass-inference/design.md)）：`CmdResolveImage2` 不能录在渲染通道里，被解析的源若有待清的清除，清除必须先落在命令缓冲里。

## 方式的分派

`D3D12DDI_RESOLVE_MODE` 有六个取值 [SDK: um/d3d12umddi.h:5734-5743]。分派如下：

| 方式 | 路径 | 说明 |
|---|---|---|
| `MIN`（1）、`MAX`（2）、`AVERAGE`（3） | 解析：经后端项 `cmd_resolve_image` | 方式换成 `D3D12_DRAW_RESOLVE_MODE_MIN`、`_MAX`、`_AVERAGE`（取值与 `VkResolveModeFlagBits` 相等） |
| `DECOMPRESS`（0），原地 | 什么也不录 | 条件：源与目的是同一资源对象、同一子资源、源矩形起点等于目的坐标 |
| `DECOMPRESS`（0），非原地 | 图像拷贝：经后端项 `cmd_copy_image` | 两端采样数相同，按逐样本拷贝 |
| `ENCODE_SAMPLER_FEEDBACK`（4）、`DECODE_SAMPLER_FEEDBACK`（5） | 转码：经内部计算着色器 | 反馈图与 `R8_UINT` 纹理或缓冲互相转码，见"采样器反馈的转码"一节 |
| 表外的值（6 及以上） | 不做：写原因、跳过 | — |

`DECOMPRESS` 的语义：两端采样数可以大于 1，但必须相等；同一资源时源矩形与目的坐标对齐即原地解压 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12graphicscommandlist1-resolvesubresourceregion.md:129]。本驱动的纹理没有需要应用显式解压的压缩状态：PanVK 的图像按 Vulkan 的规则读写，AFBC 等压缩布局对读写方不可见 [推断]。因此原地解压什么也不录；非原地时内容按原样复制，结果与解压后复制相同。原地判定与非原地按拷贝的做法照 vkd3d-proton 的 `d3d12_command_list_ResolveSubresourceRegion` [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19884-19896]。

## 采样器反馈的转码

方式 4 的反馈图是目的，方式 5 的反馈图是源；另一端是同尺寸的 `R8_UINT` 纹理，或 MinMip 单层时的缓冲。规则与限制见[采样器反馈的设计](../../advanced/sampler-feedback/design.md)的"四种操作"与"转码两端要求 UAV 的限制"。

两端的描述、子资源与源矩形交给 `d3d12_feedback_transcode_valid` 核对。它拒绝的第一项（字段、原值与原因）随计划一起返回，入口据此写一行拒绝行，写出两端对象、格式、子资源、目的坐标、矩形、`Format` 与方式。拒绝之后不派发。

派发次数由计划给出：

- MinMip：每一层一趟。
- MipRegionUsed：每一层的每一级一趟。级与级之间插一次计算屏障，因为下一级要读上一级写的纹素。
- 子资源号为 `UINT_MAX` 时按层与级展开；矩形与目的坐标在解码坐标系里。

每一趟派发六份内部着色器中的一份：编码三份（MinMip 的纹理源与缓冲源、MipRegionUsed），解码三份（MinMip 到纹理、MinMip 到缓冲、MipRegionUsed）。派发助手按固定次序绑内部着色器、推常量、派发；工作组 8×8×1，组数按解码宽高除以 8 向上取整，层号作 z。

资源状态：反馈图在 `RESOLVE_DEST` 与 `RESOLVE_SOURCE` 之外照普通纹理换算，这两个状态另补计算阶段与访问（`RESOLVE_DEST` 读改写、`RESOLVE_SOURCE` 只读），因为转码是计算着色器的存储图像访问。图像始终在 `GENERAL` 布局，布局一项不产生动作。

限制：两端都要带 `ALLOW_UNORDERED_ACCESS`。反馈图本身由描述校验要求这一位；另一端的 `R8_UINT` 纹理也必须带，否则方式 4、5 按 `Flags` 一项拒绝。

## 判定次序

`d3d12_resolve_plan_make` 按下面的十四小步执行。第 2～13 步是十二条判定，任一条不合格立即返回该条的错误（单测的期望依赖这个次序）；第 14 步选取路径并填区域。函数注释不给第 1 步（清零）编号，并把第 2、3 两步合为"方式"一步，因此共写成十二步：注释的第 1 步对应本节第 2～3 步，第 2～11 步对应本节第 4～13 步，第 12 步对应本节第 14 步。

1. 把计划清零。
2. 方式大于 5：拒绝，原因 `resolve mode out of range`。
3. 方式是采样器反馈的两种（4、5）：交给转码计划（`d3d12_resolve_feedback_plan_make`），它的第一条拒绝作为原因 `sampler feedback transcode`；随后各步的核对都由它完成，不再经过第 4～14 步。
4. 两端不都是二维纹理：拒绝，原因 `resolve dimension`。
5. 两端子资源下标各自按 `Subresource = mip + 层 × MipLevels + 平面 × MipLevels × 层数` 拆开（`d3d12_tcopy_rules.h` 的 `d3d12_tcopy_subresource_plan`）；下标越界，或描述的 mip 级数、层数、平面数为 0：拒绝，原因 `resolve subresource`。
6. 两端的平面（aspect）不同：拒绝，原因 `resolve plane mismatch`。平面 1 是带模板深度格式的模板平面。
7. 采样数：`DECOMPRESS` 要求两端相等；其余方式要求源至少 2、目的为 1。不合格时拒绝，原因 `resolve sample count`。
8. `Format` 是 `DXGI_FORMAT_UNKNOWN` 或无类型母格式（`d3d12_format_typeless` 为真）：拒绝，原因 `resolve format`。
9. 格式族不合（下一节）：拒绝，原因 `resolve format family`。
10. 方式是 `AVERAGE`，且平面是模板或 `Format` 是纯整数格式：拒绝，原因 `resolve integer average`。
11. 源矩形：为空时取整个源 mip；否则负坐标、空矩形（右不大于左或下不大于上）或越出源 mip 时拒绝，原因 `resolve source rect`。
12. `ResolveSubresource` 一路（请求的 `whole` 为真）两端子资源的宽高不同：拒绝，原因 `resolve extent mismatch`。
13. 目的坐标加区域宽高按 64 位计算，越出目的 mip（含坐标回绕）：拒绝，原因 `resolve destination range`。
14. 选取路径：`DECOMPRESS` 按原地条件选"什么也不录"或"图像拷贝"并填拷贝区域；其余三种方式选"解析"，填解析区域、两种方式与转换位（下面两节）。

两端各解析一个子资源：区域的层数恒为 1，z 偏移为 0、深度为 1。

## 格式族与 sRGB

格式族的规则：`Format`、源资源格式与目的资源格式三者属于同一个格式族（`d3d12_format.h` 的 `d3d12_format_family` 的 `id` 相同）。`Format` 不属于任何族时，三者必须是同一个值。

API 页按"两端都有类型""一端有类型一端无类型""两端都无类型"三种情形规定格式 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12graphicscommandlist-resolvesubresource.md:91-117]。本驱动的规则比 API 页宽一档：两端都有类型、格式不同但同族时也接受。理由：解析在两端图像各自的格式下进行，同族格式的位布局相同，结果只差 sRGB 换算一项，由下面的 sRGB 规则处理。

sRGB 有两个方向。后端只能表达"两端都按线性格式解析"一个方向，即转换位 `D3D12_DRAW_RESOLVE_SKIP_TRANSFER_FUNCTION`（取值与 `VK_RESOLVE_IMAGE_SKIP_TRANSFER_FUNCTION_BIT_KHR` 相等）。源图像格式按 `d3d12_format_resource_pipe`（带源的深度模板标志）取；无类型资源的图像取族内代表，例如 `R8G8B8A8_TYPELESS` 的图像是 `R8G8B8A8_UNORM`。

| 源图像格式 | `Format` | 处理 |
|---|---|---|
| sRGB | 不是 sRGB | 置 `SKIP_TRANSFER_FUNCTION`：两端按线性格式解析，与 `Format` 的线性解释一致 |
| 不是 sRGB | sRGB | 仍然解析，结果按线性空间平均；入口写一行说明（`linear space` 一行，只写第一次） |
| 两端一致 | — | 正常解析，转换位为 0 |

第二行的差别：API 语义是按 sRGB 解码后平均再编码，本驱动按线性值平均。后端的解析不处理"打开转换"一位，两者的差别只在边缘像素的混合值，本驱动接受这一项差别 [推断]。

## 整数与模板不取平均

平均只能用于非整数的渲染目标格式（含深度平面），不能用于整数格式（含模板平面）；最小与最大可用于任何渲染目标或深度模板格式 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_resolve_mode.md:63-71]。`vk_meta` 的平均着色器只对浮点成立：生成平均的着色器时断言源是浮点类型，发布构建里断言不生效，整数格式取平均会得到错误的值 [参考: mesa 的 src/vulkan/runtime/vk_meta_blit_resolve.c:143-144]。因此前端第 10 步拒绝整数与模板的平均，PanVK 一侧再核一次（源是整数格式时 `resolveMode` 不得是平均）。

模板平面的方式放在模板一面：平面是模板时，`stencil_mode` 取换算的方式、`mode`（颜色与深度一面）取 `SAMPLE_ZERO`；其余平面 `mode` 取换算的方式、`stencil_mode` 取 `NONE`。

## 失败处理

参数不合法（两端资源不合格、规则拒绝）写一行原因、忽略这一次调用，不进出错态：D3D12 的这两个表项没有返回值，应用的编程错误不应作废整张列表。后端缺失与后端失败按录制中的失败处理（`d3d12_cmd_list_backend_failed`）：列表进入出错态并经 `pfnSetCommandListErrorCb` 报告一次。每个原因只写第一次，之后计数。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 不做通道末的解析附件，解析一律在通道之外经 `CmdResolveImage2` 录 | PanVK 的解析附件同样在结束通道之后由 `vk_meta` 另画一遍（`CmdEndRendering` 末尾调 `cmd_meta_resolve_attachments`），没有带宽收益；且 D3D12 的解析调用出现在通道开始之后，开通道时还不知道要不要解析 | 推断出解析之后回头给通道挂解析附件 | [参考: mesa 的 src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:6266-6268]（`CmdEndRendering`） |
| 格式规则比 API 页宽一档（同族即接受） | 解析在两端图像各自的格式下进行，同族格式位布局相同，结果只差 sRGB 换算，由 sRGB 规则处理 | 按 API 页的三种情形逐一核对 | [推断] |
| `Format` 是 sRGB 而源图像不是时仍然按线性解析并写一行 | 后端只能表达"按线性解析"一个方向；差别只在边缘像素的混合值 | 拒绝这种请求（应用的写法合法，拒绝会丢失整次解析） | [推断] |
| 判定收在纯函数头 | 判定次序固定、可逐值单测；入口只做解引用、日志与调后端 | 判定写在入口里 | [推断] |
| `DECOMPRESS` 非原地按图像拷贝、原地不录 | 本驱动的纹理没有需要显式解压的状态；与 vkd3d-proton 的同一判定一致 | 对 `DECOMPRESS` 写原因拒绝 | [参考: ext-src/vkd3d-proton/libs/vkd3d/command.c:19884-19896] |
| 参数不合法不进出错态 | 表项没有返回值；只跳过这一次调用，列表继续录制 | 进入出错态（整张列表作废） | [推断] |
| 两侧都核整数平均 | 前端按 D3D12 的格式拒绝并写对象与取值；PanVK 一侧按 Vulkan 格式再核，保护 `vk_meta` 的断言不在发布构建里失效 | 只在前端核 | [参考: mesa 的 src/vulkan/runtime/vk_meta_blit_resolve.c:143-144] |
