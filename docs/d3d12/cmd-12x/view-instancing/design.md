# 视图实例化的设计

本文件写视图实例化的做法：一条管线状态的多个视图各画进数组的一层、绘制时按掩码选视图。有两条路径：

- 多视图路径（缺省）：照 vkd3d-proton 用 Vulkan 的多视图通道，视图就是数组的一层，视图号就是层号。
- 逐视图展开：带几何段或外壳与域段、同一层号用两次、层号不小于 `min(maxMultiviewViewCount, 8)` 的管线状态，Vulkan 多视图在 PanVK 上表达不了，改为每个视图编一份单视图的着色器、绘制时按视图逐次录绘制，见下面的"逐视图展开"。

判定在 mesa 的 `src/panfrost/d3d12/d3d12_vinst_rules.h`（纯函数，header-only）；建管线状态与绘制一侧在 `d3d12_pipeline_gfx.c`、`d3d12_cmd_draw.c`（间接执行在 `d3d12_cmd_indirect.c`、`d3d12_cmd_istat.c`）；编译选项在 `d3d12_shader_dxil.c`；逐视图展开写层号的一步在 PanVK 的 `panvk_d3d12_gfx_shader.c`。视图带自己的视口号时，PanVK 编译顶点段按视图取视口记录，见下面的"按视图选视口"。

表项、结构、两个特化常量号与全部日志行见 [reference.md](reference.md)；Vulkan 与 PanVK 一侧的外部规则见 [platform.md](platform.md)；管线状态的其余字段见[图形 PSO 组装的设计](../../gfx-pipelines/graphics-pso/design.md)，编译选项的其余部分见[图形阶段编译的设计](../../gfx-shaders/stage-compile/design.md)。

## 三个位置必须一致

一次视图实例化的绘制在三处用到同一组视图：

| 位置 | 用法 |
|---|---|
| 编译 | 各段着色器按视图掩码编译，PanVK 在编译时按通道状态的视图掩码降低多视图（逐视图复制顶点处理，`SV_ViewID` 换成视图号）；每个视图的位置变换按这个视图的视口号取视口记录（见"按视图选视口"） |
| Vulkan 渲染通道 | `VkRenderingInfo.viewMask` 取解码后的有效层掩码，图层号就是视图号 |
| 图形状态 | 交 PanVK 的状态摘要带同一个掩码，编译与通道两处的掩码由它对齐 |

三处的掩码不同时，PanVK 编出的多视图代码与实际画的层不一致，结果是只有第 0 层有内容或画面错位。因此本驱动只有一份层掩码（管线状态摘要里的 `layer_mask`），绘制时按实例掩码计算有效掩码之后同时交给通道与图形状态，见下面的"有效掩码"。

Vulkan 的规则：`viewMask` 非 0 时不读 `layerCount`，图层号就是视图号；`viewMask` 的最高位要小于物理设备的 `maxMultiviewViewCount`，并要启用 `multiview` 特性。规则见 [platform.md](platform.md)。

## 规则头：判定次序

建管线状态时 `d3d12_vinst_plan_make` 按下面的次序判定，只看第一条错误。原因短语、字段名与取值写进计划，日志由调用方写。

| 次序 | 判定 | 结果 |
|---|---|---|
| 1 | `ViewInstanceCount` 为 0 | 不启用视图实例化，计划成功、其余字段为 0（规范规定个数 0 等同 1） |
| 2 | `ViewInstanceCount` 大于 4 | `E_INVALIDARG`（`D3D12_MAX_VIEW_INSTANCE_COUNT` 为 4） |
| 3 | 位置数组为空 | `E_INVALIDARG` |
| 4 | 内部设备没有启用 `multiview` | `E_NOTIMPL`（两条路径的着色器都读 `ViewIndex`，SPIR-V 的 `MultiView` 能力要这项特性） |
| 5 | 选路径：有几何段而物理设备不报 `multiviewGeometryShader`；有外壳与域段而不报 `multiviewTessellationShader`；某个视图的 `RenderTargetArrayIndex` 不小于 `min(maxMultiviewViewCount, 8)`，或与前面的视图重复 | 任一条成立时走逐视图展开（`per_view` 为真，计划里记第一条的原因短语），不算错；都不成立时走多视图路径 |
| 6 | 逐视图展开、没有几何段、某个视图的层号非 0 而内部设备不报 `shaderOutputLayer` | `E_NOTIMPL`（层号由顶点段或域段写，写出视图下标与层号） |
| 7 | 视口表非 0 而内部设备写不出视口号（`shaderOutputViewportIndex` 或 `multiViewport` 不成立） | `E_NOTIMPL` |
| 8 | `Flags` 里 0x1（`ENABLE_VIEW_INSTANCE_MASKING`）以外的位 | 不算错，记进 `unknown_flags`，写一行后仍然建起 |

个数大于 4 先于位置数组为空判定：数组为空而个数非 0 的两个错同时存在时报告个数。

层号本身没有上限：规范的位置是 32 位无符号数，越界的数组下标落到 0 号 [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:133-139]，越界与否要到绘制时按渲染通道的层数才能定（逐视图展开的做法见下面"逐视图展开"）。PanVK 报 `multiviewGeometryShader`、`multiviewTessellationShader` 为真的设备上，带几何段或细分段而层号不同且小于 8 的管线状态仍走多视图路径（与改前相同）。

## 两张表的位布局

本节与下面的"变体""有效掩码"两节写多视图路径；逐视图展开的取值见"逐视图展开"。层掩码 `M` 是各视图的 `RenderTargetArrayIndex` 的 `1 << RenderTargetArrayIndex` 之或。另有两张表：

- 视图号表：第 i 个视图的编号写在 `RenderTargetArrayIndex × 2` 起的两位。翻译库按 Vulkan 给出的层号反查 D3D12 的 `SV_ViewID`。
- 视口表：第 i 个视图的 `ViewportArrayIndex` 写在 `8 × i` 起的八位。翻译库按视图号取这一段，得到 `ViewportIndex` 输出。

两张表都走特化常量（号 1 与号 2，定义在 `d3d12_draw_types.h`）：号 1 恒设；视口表非 0 时设号 2，为 0 时写 `UINT32_MAX`，翻译库于是不写 `ViewportIndex` 输出。全 0 的视口表表示所有视图的视口号都是 0。

样例（探针与单测用的四组，与规则头单测逐值相同）：

| 例 | 视图（`ViewportArrayIndex`、`RenderTargetArrayIndex`） | 层掩码 | 视图号表 | 视口表 | 写视口号 |
|---|---|---|---|---|---|
| a | 视图 0 → 视口 0、层 0；视图 1 → 视口 0、层 1 | `0x3` | `0x00000004` | `0` | 否 |
| b | 视图 0 → 视口 0、层 1；视图 1 → 视口 1、层 0 | `0x3` | `0x00000001` | `0x00000100` | 是 |
| c | 视图 0～3 → 视口 0～3、层 0、2、4、6 | `0x55` | `0x00003210` | `0x03020100` | 是 |
| g | 视图 0 → 视口 0、层 3 | `0x8` | `0` | `0` | 否 |

a 的视图号表读法：视图 1 在层 1，编号 1 写在 `1 × 2 = 2` 起的两位，得 `0x4`。b 的视图 1 在层 0，编号 1 写在 0 起的两位，得 `0x1`。c 的第 4 个视图在层 6，编号 3 写在 12 起的两位，得 `0x3000`。

## 变体

带实例掩码标志（`ENABLE_VIEW_INSTANCE_MASKING`）时，管线状态在建立时按层掩码的全部非空子集各编一份着色器，份数是 `2^位数 - 1`（最多 15）：

- 子集 `E` 的变体下标是把 `E` 按层掩码的位压紧所得的数减 1。下标 0 对应压紧值 1，即层掩码的最低位。层次序取位序由低到高。
- 不带掩码标志时只编一份，视图掩码就是整份层掩码，下标恒 0。
- 变体之间只差编译的视图掩码与图形状态的视图掩码；翻译选项与两张表与变体无关（层掩码取整份）。

样例（层掩码 `0x55`，实例掩码选中视图 0 与 2）：

| 实例掩码 | 有效层掩码 | 压紧值 | 变体下标 |
|---|---|---|---|
| `0x0` | `0x0` | 0 | 跳过这次绘制 |
| `0x5` | `0x11` | 5 | 4 |
| `0x8` | `0x40` | 8 | 7 |
| `0xFFFFFFFF` | `0x55` | 15 | 14 |

份数与下标：层掩码 `0x3` 编 3 份（`0x1`、`0x2`、`0x3`），`0x55` 编 15 份，`0x8` 编 1 份。

带视图实例化的管线状态不进运行时着色器缓存：缓存的键与值按一段一份存，同一份着色器在不同视图掩码下编出的二进制不同。管线库按份存各段的键与序列化字节，并另存 44 字节的视图段；建管线状态时视图段、变体数与各段的键都相符就按份换用（见[管线库的判定次序](../../cache/pipeline-library/design.md)）。

## 有效掩码

绘制前的准备函数在开通道之前算有效层掩码：

- 管线状态不带掩码标志时取整份层掩码（这次绘制画全部视图）。
- 带时取命令列表的实例掩码，只看低 `ViewInstanceCount` 位：选中的视图的层位之或。
- 有效掩码为 0 时这次绘制一个视图都不选，跳过（只写详细行，不算失败、不进入出错态）。
- 有效掩码所需的层数（最高位加 1）大于附件的层数时，写一次原因并跳过。多视图通道的 `viewMask` 指向的数组层必须在附件里。

选中的（管线状态，变体下标）与已交给当前命令缓冲的不同时，重交五段与图形状态（图形状态的 `viewMask` 取有效掩码）。开着的通道的视图掩码与有效掩码不同时先结束再开（加载一律 `LOAD`）。

`pfnSetViewInstanceMask` 存全部 32 位（取有效掩码时只看低位），复位为 0。管线状态带掩码标志时，这个入口清掉（管线状态，变体下标）的记账，使下一次绘制重选变体。

## 按视图选视口

位置表可以给每个视图一个视口号（`ViewportArrayIndex`）。规范规定每个视图实例的位置带一个视口号与一个渲染目标数组层号，视口号同时选中视口与配套的裁剪框 [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:127-131]；光栅化时各视图的图元用所选的视口、裁剪框与层号 [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:334-340]。视图实例化因此仍是一次多视图绘制：翻译库让最后一个光栅化前的阶段（顶点段）按视口表写 `ViewportIndex`（号 2 的特化常量，见上面"两张表的位布局"），PanVK 编译顶点段时让每个视图的位置变换按"同一个视图写下的视口号"取视口记录。做法与 vkd3d-proton 相同 [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5404-5405]。

PanVK 编译器里的做法（`src/panfrost/compiler/pan_nir_lower_viewport_index.c`，由 `pan_nir_lower_viewport_index` 在 `struct pan_nir_viewport_array` 的 `per_view` 为真时执行）：

1. `nir_lower_multiview` 把顶点着色器的函数体包进按视图的循环，每个视图各写一份输出（`store_per_view_output`）。输出转成临时变量之后，位置的拷贝与视口号的拷贝都在程序末尾的同一个块里，位置的在前。
2. 降低收集每个视图的视口号写。每条视口读（`load_viewport_scale` 与 `load_viewport_offset`）顺着使用找到以它为输入的那条位置写，按那条写的视图号取视口号。
3. 视口号的值是程序末尾从函数内的临时数组读出来的，排在视口读之后。临时数组只在循环体里写过，循环这时已经结束；在视口读之前照它的 deref 链再读一次，得到的就是同一个值。把它交给按视图与不分视图两段共用的 `lower_viewport_load` 取记录。
4. 分不出某条视口读以哪条位置写为终点、它属于哪个视图，或那个视图的视口号取不到读之前时，这条读不改，按 0 号视口的系统值降，并写一行原因。取不到的情形包括那条 deref 链的下标不是常量、链里有变量与数组元素以外的形态。

片元段不用改：它按 varying 缓冲固定槽里的视口号取该视口的裁剪框（[着色器输出层号与视口号](../../../vulkan/raster/layer-viewport-output/README.md)），顶点段每个视图各写一份这个槽。

这一项按设备打开：`struct panvk_device` 的 `per_view_viewport_index`（`src/panfrost/vulkan/panvk_device.h`，说明在 `panvk_viewport_array.h`）经 `per_view` 交给降低。为真时降低先收集按视图的视口号写，收集到且不是全部写常量 0 时走按视图的一段；为假时与不分视图的程序走同一段。只有 D3D12 的内部设备打开（`panvk_d3d12_device.c` 建逻辑设备的入口）；Vulkan 驱动建的设备不打开。不分视图的那一段不认按视图的视口号写：没有打开这一项的设备上，写了视口号的多视图顶点程序的全部视图都按 0 号视口变换位置。

编译结果随这一位不同。PanVK 的编译环境（`panvk_shader_compile_env.h`）不含这一位：本驱动带视图实例化的管线状态不进按着色器二进制做键的运行时缓存，现在没有影响；以后给别的设备打开时，要把这一位加进编译环境并递增 `PANVK_SHADER_BINARY_FORMAT_VERSION`。

视口号越界的规则与不分视图时相同，也与规范一致（越界的值落到 0 号 [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:133-139]）：不小于活动视口个数的视口号按 0 号视口取记录。

## Bundle 的继承

规范规定 Bundle 不继承调用方的视图实例掩码、状态从缺省的 0 开始，Bundle 里设过的掩码带出到调用方，继承语义与管线状态对象相同 [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:190-195]。落实：

- 重放开始前把调用方的掩码置 0；调用方还没有分配绘制状态时掩码本来就是 0。
- Bundle 里有 `pfnSetViewInstanceMask` 的包时，重放把掩码写到调用方，重放结束后保留 Bundle 的值。
- Bundle 里没有设掩码时，调用方的掩码留在 0，不恢复执行之前的值：与管线状态、图元拓扑一样，Bundle 开始执行时的值就是执行之后调用方的值。

因此 Bundle 里带掩码标志的管线的绘制，在 Bundle 没设掩码时一个视图都不选、被跳过——与"缺省 0"一致；执行之后调用方不再设掩码就画，同样跳过。

这一条在开发板上还没有判据；运行时不录包、电脑上 NVIDIA 与 Intel 的硬件驱动这样做而 WARP 不同，依据见 [Bundle 的设计](../../draw/bundles/design.md) 的"继承规则"。

## 分段查询的连续槽

Vulkan 规定多视图通道里的一次查询从首槽起按视图写 N 个连续的下标，N 是视图掩码的位数。只占一个槽而视图有多个时，PanVK 会写进相邻的槽、改坏别的查询的结果。

- 遮挡等分段查询的槽在开段时按通道视图掩码的位数取：掩码非 0 时向命令池取 N 个连续槽（同一个池），掩码为 0 时取 1 个。
- 开始与结束按首槽录，N 个槽都进待汇集表；汇集按（堆，下标）分组求和，因此结果是各视图的计数之和。
- 段仅在通道开着时开始，开段时总能读到通道的视图掩码。通道换掩码时先结束再重开，结束通道之前已结束这一段，因此段占的槽数总与所在通道的掩码相符。
- 取不到 N 个连续槽时写一行原因、按后端失败处理（列表进入出错态）。

## 多视图通道里的矩形清除

Vulkan 在多视图通道里清附件只能清 `viewMask` 选中的视图，而 D3D12 的矩形清除覆盖视图的全部数组层。因此通道的视图掩码非 0 时，矩形清除先结束通道，再走清除自己的单视图小通道（掩码 0）。整视图的待清不并入多视图通道，同样走掩码 0 的小通道。

## 逐视图展开

Vulkan 的多视图在 PanVK 上表达不了下面三类（判定第 5 条）：

| 形态 | 多视图路径表达不了的原因 |
|---|---|
| 带几何段或外壳与域段 | PanVK 在 v10 上 `multiviewGeometryShader` 与 `multiviewTessellationShader` 都报告假，多视图通道里的几何与细分段编不出 |
| 同一个 `RenderTargetArrayIndex` 用两次 | Vulkan 的多视图以层号为视图号，两个视图占同一层时没有可用的通道掩码；规范允许这种写法（两个视图画进同一层的不同视口） |
| `RenderTargetArrayIndex` 不小于 `min(maxMultiviewViewCount, 8)` | PanVK 报 `maxMultiviewViewCount` 为 8，更深的层号在 Vulkan 的多视图里用不上 |

这三类按规范层级 1 的字面做法画：绘制级的循环（"View instancing supported by draw level looping only" [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:487]），一次应用的绘制录成选中视图个数那么多次，每次以一个视图的视图号、层号与视口号画。规范允许实现在第一个依赖 `SV_ViewID` 的阶段之前任意处展开，包括在输入装配之前循环整次绘制 [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:291-301、413-450]。vkd3d-proton 对这三类不收（见下面"设计选择"），本驱动与它不同之处就在这一节。

### 着色器：每个视图一份单视图编译

- 每个视图一份，变体下标就是视图号；层号非 0 的视图再编一份层号 0 的（视图号与视口表相同、不写 `Layer`），下标排在全部视图之后、按视图号由小到大（`d3d12_vinst_view_variant`）。份数是 `ViewInstanceCount` 加层号非 0 的视图个数，最多 8 份（`d3d12_vinst_compiled_variants`）；不按层掩码的子集编，带掩码标志时同样按视图编。
- 每一份的参数由 `d3d12_vinst_variant_params` 出（多视图路径的各份也由它出，两条路径的换算只在这一处）：视图掩码 0（不开 Vulkan 多视图）；号 1 特化常量取视图号本身；号 2 取整张视口表；层号取这个视图的 `RenderTargetArrayIndex`，层号 0 的一份取 0。
- 样例（视图 0 → 层 2、视图 1 → 层 0、视图 2 → 层 5）：下标 0～2 是三个视图按自己的层号，下标 3 是视图 0 的层号 0 一份，下标 4 是视图 2 的层号 0 一份，共 5 份。
- `SV_ViewID`：翻译库与多视图路径一样把它降成"按 `ViewIndex` 取号 1 常量的两位"。单视图渲染里 `ViewIndex` 恒为 0（Vulkan 规范；PanVK 在视图掩码为 0 的编译里把 `load_view_index` 换成常数 0，见 `panvk_view_index.h`），取到的是第 0 层的两位，即号 1 的低两位：视图号。着色器一侧因此不加新的取法，各阶段（顶点、外壳、域、几何、像素）读到的都是这一份的视图号。
- 视口号：翻译库让最后一个光栅化前的阶段按视口表写 `ViewportIndex`（与多视图路径同一个选项）。这个阶段按实际的各段定：有几何段时是几何段（每次发顶点时写），否则有域段时是域段，否则顶点段。
- 层号：翻译库只在它的动态路径（要一个专用常量缓冲）上写 `Layer`，特化常量路径不写。逐视图展开的层号因此由 PanVK 的编译入口写：`panvk_d3d12_fixed_layer_apply` 在同一个阶段新建一个 `Layer` 输出，顶点与域段在程序末尾、几何段在每条 `emit_vertex` 之前写成这个视图的层号；层号 0 不改程序。顶点与域段写 `Layer` 要 `shaderOutputLayer`（判定第 6 条）。写入加在 PanVK 的 NIR 预处理之后；PanVK 在 v9 以前由预处理收集层号写入，晚加的写入在那些架构上不生效，本驱动只在架构 10、12、13 上建设备，这个次序不影响结果。
- 翻译库的动态路径：某一段声明了 `SV_RenderTargetArrayIndex` 输出时，翻译库对这一段改走动态路径（`dxil_spv_converter_is_multiview_compatible` 回假），这一段读 `SV_ViewID` 时改读动态视图实例化的常量缓冲，作为最后一个光栅化前的阶段写层号时再加缓冲里的层号偏移 [参考: mesa/src/mesa-26.0.8/subprojects/dxil-spirv/opcodes/dxil/dxil_geometry.cpp:146-160、435-495]、[参考: mesa/src/mesa-26.0.8/subprojects/dxil-spirv/opcodes/dxil/dxil_resources.cpp:515-536]。本驱动不绑这个缓冲：占位元描述符的描述符集号是 `D3D12_SHADER_DXIL_VINST_OFFSETS_SET`（0xFFFF），译出的码流里出现这个集号时，图形翻译入口按"本段不做"拒绝，管线状态回 `E_NOTIMPL`，原因写阶段、语义与是否最后一段。两条路径都受这条保护。只声明这个输出、不读视图号也不是最后一段的程序（例如几何段之前的顶点段把下标交给几何段）仍然收下。`SV_ViewportArrayIndex` 输出只让翻译库不再另写视口号，应用写的视口号由特化常量的视口表加偏移，不读这个缓冲，不拒绝。层级 1 本来就不允许最后一段写这两个输出 [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:487]。
- 渲染通道是单视图的，层数取 `d3d12_cmd_pass_layer_count`：附件层数的最小值，不大于帧缓冲层数上限 256（PanVK 的 `maxFramebufferLayers`；Mali 的层号输出只取低 8 位）。

### 绘制：按视图逐次录

`d3d12_cmd_draw_prepare` 在开通道之前对逐视图展开的管线状态：

1. 选视图：不带掩码标志时全部视图，带时取实例掩码的低 `ViewInstanceCount` 位（`d3d12_vinst_loop_views`）。一个都不选时跳过这次绘制（只写详细行，与多视图路径相同）。
2. 按视图号由小到大定每个选中视图要绑的一份：层号小于这次开出的通道层数（`d3d12_cmd_pass_layer_count`）时取视图自己的一份；不小于时按规范落到 0 号层 [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:133-139]，取它层号 0 的一份，写一次说明（视图下标、层号与通道层数）。例如 512 层的附件上通道开成 256 层，层号 300 的视图画进 0 号层，而不是由硬件截成 44 号层。
3. 通道按单视图开（视图掩码 0）；图形状态的视图掩码同为 0，各份相同，只交一次。
4. 绑第一份着色器；其余各份的下标按次序记进绘制状态的 `view_loop_variant`。

调用方录完一次绘制后调 `d3d12_cmd_draw_next_view`：取下一份、只换五段着色器（`cmd_bind_gfx_shaders`；动态状态、顶点输入与根参数在命令缓冲里照旧有效），回"已绑"时再录同一次绘制，直到回"录完"。换着色器失败时回"失败"（已按后端失败处理），调用方不再写成功行。同一份管线状态的下一次绘制停在上一次的最后一份上，准备函数只换回第一份着色器，不重交图形状态。`SetViewInstanceMask` 对逐视图展开的管线状态不清重交记账（掩码只影响每次画哪几个视图）。

三类绘制入口都按这个次序：

| 入口 | 每个视图录的内容 |
|---|---|
| `DrawInstanced`、`DrawIndexedInstanced` | 同一次直接绘制 |
| `ExecuteIndirect`（不改状态的图形签名） | 同一次 `cmd_draw_indirect`，整张参数缓冲与计数缓冲按视图各执行一遍。规范允许按视图循环整个间接执行 [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:344-348] |
| `ExecuteIndirect`（改状态的图形签名） | 同一次 `cmd_draw_indirect_state`：每条命令自己设它改的状态，按视图重放一遍得到的状态序列相同 |
| Bundle | 重放到调用方列表上的绘制走上面两行，按调用方当时的掩码展开 |

### 查询、谓词与流输出

- 查询：每次绘制都在单视图通道里，遮挡查询与管线统计查询按单槽录，一次应用绘制里各视图的计数累加进同一个查询。规范对层级 1 的要求是"view instances increase all pipeline statistics in the same manner a non-view-instanced draw would" [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:467-468]，即按视图各计一次，与这里相同；多视图路径的连续槽在这条路径上用不到。
- 谓词与条件渲染：谓词区间在第一次绘制之前开、最后一个视图录完之后关，逐视图的各次一并受控。
- 流输出：规范没有写视图实例化下流输出怎样写入（全文没有流输出一节）；逐视图展开时每个视图各录一次绘制，流输出会按视图重复写入。与多视图路径一样，带流输出的视图实例化管线状态建立时回 `E_NOTIMPL` 并写原因。

### 代价

每次应用的绘制变成选中视图个数那么多次绘制，顶点处理（以及几何、细分段）不在视图之间共享；建管线状态时每个视图编一份，层号非 0 的视图多编一份层号 0 的，最多 8 份。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 缺省用 Vulkan 的多视图通道，视图就是数组层 | PanVK 在编译时按通道的视图掩码降低多视图，视图号与层号天然对齐，顶点处理在视图之间共享；与 vkd3d-proton 相同 | 全部按视图逐次绘制（每次绘制重复顶点处理） | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5350-5413] |
| 带掩码标志时按层掩码的全部非空子集预编变体 | 本驱动没有绘制时编译的路径，录制线程上编译要另接缓存；子集最多 15 份，建立时的代价可接受 | 绘制时按需编变体（vkd3d-proton 的做法） | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5505-5540] |
| 视图号表与视口表走特化常量 | 翻译库的选项就按特化常量取两张表，值随管线状态变、不必改着色器代码 | 把表写进 UBO 或推常量 | [参考: ext-src/vkd3d-proton/libs/vkd3d-shader/dxil.c:1388-1419] |
| 视图带自己的视口号时，由着色器写 `ViewportIndex`，多视图一次绘制 | 与 vkd3d-proton 相同；翻译库的选项直接支持；绘制次数、分段查询的槽数、变体与掩码的选择都不变，片元段的逐视口裁剪框仍然生效 | 视口的视口号不全相同时也按视图逐次绘制（顶点处理不按视图合用；逐视图展开只用于多视图表达不了的三类） | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5404-5405] |
| 运行时着色器缓存不收带视图实例化的管线状态；管线库按份存段并按条目换用 | 运行时缓存的键与值按一段一份存，同一份着色器在不同掩码下编出的二进制不同；管线库另存视图段与全部变体的序列化字节，命中时不编译 | 把掩码与两张表加进运行时缓存的键 | 本仓库着色器缓存的键由六个部分组成；条目格式见[管线库的设计](../../cache/pipeline-library/design.md) |
| 多视图表达不了的三类按视图逐次绘制，而不是回 `E_NOTIMPL` | 规范层级 1 的字面做法就是绘制级循环；同一层号用两次在 Vulkan 多视图里表达不了，只在 PanVK 一侧补多视图几何特性补不齐；不收会让应用建管线状态失败、运行时移除设备 | 照 vkd3d-proton 返回不支持（它在这三类上写 `FIXME` 并让建管线状态失败） | [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:487]、[参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:5350-5399] |
| 逐视图展开的视图号与视口号走每个视图一份的特化常量，层号由 PanVK 编译入口写 | 翻译库的特化常量路径原样可用，着色器一侧不加新的取法；本驱动的绑定布局里没有翻译库动态路径要的专用常量缓冲槽 | 一份着色器、视图号与层号放常量缓冲（翻译库的动态路径） | [参考: mesa/src/mesa-26.0.8/subprojects/dxil-spirv/opcodes/dxil/dxil_geometry.cpp:115-144、228-274、435-495] |
| 逐视图展开的层号越出渲染通道层数时画进 0 号层：层号非 0 的视图另编一份层号 0 的着色器，绘制时越界的视图绑它 | 规范规定越界的数组下标落到 0 号；层号编译进着色器，通道层数到绘制时才知道；只给层号非 0 的视图多编，层号 0 的视图本来就画 0 号层 | 越界的视图不画（与规范不符）；层号放进推常量、一份着色器按绘制时的值写（要改编译入口与根参数布局，每次换视图还要推一次常量） | [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:133-139] |
| 声明了 `SV_RenderTargetArrayIndex` 输出、又读 `SV_ViewID` 或作为最后一段写层号的程序回 `E_NOTIMPL` | 翻译库对这种程序改走动态路径，要一个本驱动不绑的常量缓冲；翻译库不改；读到的视图号与层号不对时画面静默错误 | 照译（视图号与层号读自占位缓冲，内容不对） | [参考: mesa/src/mesa-26.0.8/subprojects/dxil-spirv/dxil_converter.cpp:131-138、4949-4956] |
| 掩码为 0 时跳过绘制而不报错 | 规范规定实例掩码缺省为 0、只有带掩码标志的管线看它；应用没设掩码时本来就不该画 | 按参数错误拒绝 | [参考: ext-src/DirectX-Specs/d3d/ViewInstancing.md:176-197] |
