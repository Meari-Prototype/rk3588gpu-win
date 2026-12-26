---
id: VK-RAST-LVOUT
title: 着色器输出层号与视口号
paths:
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_cmd_buffer.h
  - mesa:src/panfrost/vulkan/panvk_cmd_gs_params.h
  - mesa:src/panfrost/vulkan/panvk_lvout.h
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_fb_preload.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/panvk_view_index.h
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/tests/panvk_lvout_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_nir_lower_poly_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_nir_lower_poly_test_expand.c
---
# 着色器输出层号与视口号

上级：[光栅化补齐](../README.md)。

本模块让最后的预光栅化阶段（顶点、几何或域着色器）把图元送进帧缓冲的指定层与指定视口：层号对应 `gl_Layer`，能力位是 `shaderOutputLayer`；视口号对应 `gl_ViewportIndex`，能力位是 `shaderOutputViewportIndex`。两项合起来等价于 `VK_EXT_shader_viewport_index_layer` 扩展，Vulkan 1.2 起是核心能力。

## 职责

- 负责：两个能力位的报告。
- 负责：分层的间接绘制：帧缓冲层数超过一个 tiler 描述符的容量时，按描述符循环发硬件顶点作业。
- 负责：硬件层号置位（`Layer index enable`）随顶点段的输出开关；空顶点着色器的绘制跳不跳过。
- 负责：不知道帧缓冲层数的次级命令缓冲里，绘制与帧缓冲屏障按运行期的 tiler 描述符个数发。
- 负责：分层帧缓冲的预载（`LOAD_OP_LOAD`）按视图类型取像素：一维数组与立方体两种的层号寻址。
- 负责：非多视图渲染里着色器读到的视图号（`gl_ViewIndex`）是 0，分层渲染里不把层号当成视图号。
- 负责：该模块依赖的 SPIR-V capability 对照与编译诊断。
- 不负责：视口号的视口变换、逐视口裁剪框与视口号越界的取值，归[多视口与裁剪数组](../viewports/README.md)（`VK-RAST-VPORT`）。视口号的着色器侧处理与多视口是同一套代码。
- 不负责：几何着色器输出的绘制与派发链，归[几何着色器模拟](../../gs-tess-so/geometry/README.md)（`VK-GTS-GEOM`）。
- 不负责：多视图渲染通道里的视图号（`viewMask` 非 0 时的 `gl_ViewIndex`）与按视图的绘制，归上级与 Vulkan 命令执行；本模块只保证多视图的层数装得进一个 tiler 描述符。非多视图渲染（`viewMask` 为 0）里视图号恒为 0，由本模块保证，见"非多视图渲染里的视图号"一节。

边界：视口号的着色器侧处理与[多视口与裁剪数组](../viewports/README.md)（`VK-RAST-VPORT`）共用同一套；几何着色器路径的 rast 段与[几何着色器模拟](../../gs-tess-so/geometry/README.md)（`VK-GTS-GEOM`）调用同一个 `emit_idvs`。本模块的做法由 `vkgeom -raster` 组的分层三项用例判（[testing.md](testing.md)）。

## 设备能力

| 报出项 | 打开时 | 未打开时 |
|---|---|---|
| `VkPhysicalDeviceVulkan12Features.shaderOutputLayer` | 真 | 假 |
| `VkPhysicalDeviceVulkan12Features.shaderOutputViewportIndex` | 真 | 假 |
| 扩展 `VK_EXT_shader_viewport_index_layer` | 报出 | 不报 |

- 三项同时打开、同时关闭。判定是纯函数 `panvk_lvout_caps(arch, gs_enabled)`：只有 v10 且几何着色器总开关打开时三项都为真（`panvk_lvout.h`）。
- 驱动把判定结果填进两处：特性结构体与扩展表（`panvk_vX_physical_device.c`）。
- 几何着色器总开关在 `panvk_gs_enabled_init` 里决定：v10 且环境变量 `RK_VK_GS` 不是 `0` 时打开，不设也算打开（同一文件）。
- 三项报出项为假时，应用写 `gl_Layer` 或 `gl_ViewportIndex` 是规范禁止的用法，校验层会报。驱动不做额外的拦截。

### 报出项与 SPIR-V capability

驱动编译着色器时走 `vk_spirv_to_nir`。该函数把驱动填的 `spirv_to_nir_options.capabilities` 整个换成生成函数的结果，驱动填的值不生效（`src/vulkan/runtime/vk_nir.c`）。生成函数 `vk_physical_device_get_spirv_capabilities()` 由脚本按 Vulkan 注册表生成（`src/vulkan/util/vk_physical_device_spirv_caps_gen.py`）。它除设备报出的特性与扩展外，还读属性与实例的 API 版本。例如 `StorageImageReadWithoutFormat` 按 API 1.3 打开，`GroupNonUniform` 那一组按 `subgroupSupportedOperations` 打开。本节这几项只由报出的特性与扩展决定，判定只有生成函数这一处。

| 报出项 | 打开的 SPIR-V capability |
|---|---|
| `shaderOutputLayer` | `ShaderLayer`（69） |
| `shaderOutputViewportIndex` | `ShaderViewportIndex`（70） |
| 扩展 `VK_EXT_shader_viewport_index_layer` | `ShaderViewportIndexLayerEXT`（5254） |

- `ShaderLayer` 与 `ShaderViewportIndex` 是 SPIR-V 1.5 的核心 capability。应用按 Vulkan 1.2 及以上编译时带这两条（`src/compiler/spirv/spirv.h`）。
- 应用按 Vulkan 1.1 及以下编译时，写层号与视口号要开 `GL_ARB_shader_viewport_layer_array`，编出的着色器带 `ShaderViewportIndexLayerEXT`（`mesa/tests/vkgeom/rast_vp_vs.vert`）。
- 两种编法都要认，因此三项一起开。缺扩展那一项时，顶点着色器先报 `Unsupported SPIR-V capability: SpvCapabilityShaderViewportIndexLayerEXT (5254)`，随后在顶点阶段拒绝 `SpvBuiltInViewportIndex`，`vkgeom -raster` 在建设备资源时崩溃。

### 其余光栅化能力的 SPIR-V capability 对照

光栅化补齐与流输出报出的其余能力逐项对照如下。有对应 capability 的都从报出的特性或扩展自动打开，判定同样在生成函数里。

| 报出的能力 | SPIR-V capability |
|---|---|
| `multiViewport` | `MultiViewport`（57） |
| `shaderClipDistance` | `ClipDistance` |
| `shaderCullDistance` | `CullDistance` |
| `geometryShader` | `Geometry` |
| `shaderTessellationAndGeometryPointSize` | `GeometryPointSize`、`TessellationPointSize` |
| `transformFeedback`（`VK_EXT_transform_feedback` 的特性） | `TransformFeedback`（53） |
| `geometryStreams`（同一扩展的特性） | `GeometryStreams`（54） |
| `fillModeNonSolid`、`pipelineStatisticsQuery`、`vertexPipelineStoresAndAtomics`、`VK_EXT_sample_locations` | 无对应 |

- "无对应"的意思是注册表的 capability 一节（`<spirvcapabilities>`）里没有任何一项的 `enable` 提到该名字（`src/vulkan/registry/vk.xml`）。这四项不经过 `spirv_to_nir` 的能力检查。
- 填充模式是管线状态；管线统计是查询；顶点阶段写存储缓冲与原子是否合法由 Vulkan 特性层面判；采样位置只影响帧缓冲参数与 `gl_SamplePosition` 读的那张表。

## 硬件前提

- 层号由硬件直接支持。图元描述符里有一位 `Layer index enable`，顶点段写了 `gl_Layer` 时驱动置位（`csf/panvk_vX_cmd_draw.c`）。编译器把层号写进扩展位置 FIFO 的第 2 字节（`bifrost_compile.c`）。
- v10 的 tiler 描述符第 4 字有 `Layer count`（8 位，存编码值，实际层数是值加 1）与 `Layer offset`（9 位）两个字段（`genxml/v10.xml`）。一个描述符最多管 `MAX_LAYERS_PER_TILER_DESC`（8）层（`csf/panvk_cmd_buffer.h`）。
- 帧缓冲层数取自动态渲染的 `layerCount`；多视图渲染通道取视图号的最高位加一（`panvk_vX_cmd_draw.c`）。多视图最多 8 个视图（`maxMultiviewViewCount`）（`panvk_vX_physical_device.c`），一个描述符装得下。
- 视口号没有对应的硬件字段，编译器把它当普通 varying 输出；视口变换按号选参数、各视口的裁剪框在片元着色器里判，做法见[多视口与裁剪数组](../viewports/README.md)。

## 分层绘制的命令流

层数不超过 8 时，一次绘制发一次硬件顶点作业（RUN_IDVS）。层数超过 8 时，按"层数 ÷ 8"向上取整的个数循环发，每发一次把 `TILER_CTX` 寄存器拨到下一个 tiler 描述符，循环结束拨回第一个（`csf/panvk_vX_cmd_draw.c`）。

这套循环在函数 `emit_idvs` 里，三种绘制共用：

- 直接绘制。
- 几何着色器路径的 rast 段。
- 间接绘制（五种入口：`vkCmdDrawIndirect`、`vkCmdDrawIndexedIndirect`、`vkCmdDrawIndirectCount`、`vkCmdDrawIndexedIndirectCount`、`vkCmdDrawIndirectByteCountEXT`，都进 `panvk_cmd_draw_indirect`）。`vkCmdDrawIndirectByteCountEXT` 是变换反馈的按字节数绘制，`transformFeedbackDraw` 跟随 `RK_VK_GS` 开关报真，这条路径同样可达（`panvk_vX_physical_device.c`）。

两点实现约束：

- tiler 描述符的个数在渲染通道第一次绘制时按帧缓冲层数分配，一次分配整个渲染通道共用（`csf/panvk_vX_cmd_draw.c`）。
- 间接绘制的循环体里，绘制参数地址、画号等暂存寄存器横跨 RUN_IDVS 存活（发完作业还要推进到下一条绘制命令），因此按描述符循环的计数用 17 号暂存寄存器、追踪暂存用 10～13 号；直接绘制两处用 17 号与 0～3 号。下标由调用方传给 `emit_idvs`（同一文件）。

层数到描述符的换算是 `panvk_lvout.h` 的两个纯函数：

| 函数 | 结果 | 例 |
|---|---|---|
| `panvk_lvout_td_count(层数)` | 层数 ÷ 8 向上取整 | 6 层 1 个，12 层 2 个，0 层 0 个 |
| `panvk_lvout_last_td_layer_mask(层数)` | 最后一个描述符的层掩码，前面的描述符都管满 8 层 | 12 层 `0x0f`，16 层 `0xff` |

帧缓冲屏障（`VK_DEPENDENCY_BY_REGION_BIT` 的渲染通道内屏障）发的是全屏绘制 RUN_FULLSCREEN，它的图元标志里的 `View mask` 选中当前描述符上的哪几层。层数是 8 的倍数时最后一个描述符也是满的；按"层数除以 8 的余数"取掩码，16 层时得 0，第二个描述符上一层也不选。

## 不知道帧缓冲层数的次级命令缓冲

带 `VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT` 的次级命令缓冲在下面两种情形下记录时不知道帧缓冲层数，驱动记下的层数是 0：

- 继承信息 `VkCommandBufferInheritanceInfo::framebuffer` 为空（规范允许）。
- 按动态渲染继承（`VkCommandBufferInheritanceRenderingInfo` 没有层数字段）。

多视图时层数取自 `viewMask`，记录时已知，不在此列。

层数为 0 时，按记录时的值发命令有两处错：

- 帧缓冲屏障的掩码按 0 层取，是 0，全屏绘制选不中 1 层及以后的层。CTS `dEQP-VK.geometry.layered.*.secondary_cmd_buffer` 在两次绘制之间用这种屏障，片元着色器按 `gl_Layer` 读写存储图像：0 层对，1 层起读到的是前一次绘制写之前的值（开发板实测：五种图像都是 0 层 `Image is valid.`、1 层起失败，`secondary_cmd_buffer_inherit_framebuffer` 全过）。
- 绘制只发一次 RUN_IDVS，图元只进第一个 tiler 描述符，8 层以后的层收不到（立方体数组 12 层会走到）。

现在主命令缓冲建 tiler 描述符时，把描述符个数与最后一个描述符的全屏绘制图元标志两个字写进顶点与 tiler 子队列的上下文（`panvk_cs_subqueue_context` 的 `render.layered`）。次级命令缓冲在主命令缓冲之后执行，判定为"不知道层数"（`layer_count_unknown`，`csf/panvk_cmd_buffer.h`）时：

- `emit_idvs` 在运行期读描述符个数，逐个发 RUN_IDVS、逐个拨 `TILER_CTX`；发完再读一次个数，逐个拨回第一个描述符。拨回不另占暂存寄存器，因为间接绘制的循环体里 0～9 号与 16 号横跨这里存活。
- 帧缓冲屏障同样按运行期的个数循环：前面的描述符用满掩码，最后一个从上下文读那个图元标志。

记录时知道层数的命令缓冲（主命令缓冲、继承信息带帧缓冲的次级命令缓冲、恢复渲染的命令缓冲）命令流与不按层数分支时相同。

## 分层帧缓冲的预载

附件的加载操作是 `LOAD_OP_LOAD` 时，片元作业先运行一段预载着色器，把附件原来的内容按像素取进分块缓冲（`panvk_vX_cmd_fb_preload.c`）。帧缓冲有多层时，层号取自硬件给片元的层号，坐标按视图类型排，排法是纯函数 `panvk_lvout_preload_fetch`（`panvk_lvout.h`）：

| 附件视图 | 取像素的方式 | 坐标 |
|---|---|---|
| 一维 | 一维 | x |
| 一维数组 | 一维数组 | x、层号 |
| 二维 | 二维 | x、y |
| 二维数组 | 二维数组 | x、y、层号 |
| 立方体、立方体数组 | 二维数组，纹理描述符改成二维数组 | x、y、层号 |

两种类型原来取错：

- 一维数组原来按二维数组那样把层号放在第 3 个分量，取像素指令把第 2 个分量 y（恒为 0）当层号，所有层都预载成 0 层的内容。CTS `dEQP-VK.geometry.layered.1d_array.*.readback` 两遍渲染都是 `LOAD_OP_LOAD`，颜色、深度、模板从 1 层起全错（开发板实测，0 层 `Image is valid.`）。
- 立方体原来按立方体取。编译器对立方体一律把坐标当方向向量换算面号与面内坐标（`bifrost_compile.c` 的 `bi_emit_tex_valhall` 对 `GLSL_SAMPLER_DIM_CUBE` 走 `bi_emit_texc_cube_coord`），整数像素坐标经这一步全错，0 面也错。CTS `cube.*.readback` 与 `cube_array.*.readback` 颜色、深度、模板从 0 面起全错（开发板实测）。SPIR-V 不允许对立方体按整数坐标取像素（`OpImageFetch`），这条路只有预载会走到。

立方体按二维数组取时，层号就是"立方体号 × 6 + 面号"，与帧缓冲的层号一致。附件视图的纹理描述符是立方体维数、数组长度按立方体个数计，交给预载着色器之前改成二维、数组长度乘 6（`panvk_lvout_cube_tex_as_2d_array`）。v7 起纹理描述符的载荷把立方体的面当作额外的层排（`pan_texture.c` 的 `pan_emit_iview_texture_payload`）；v6 按"层、级、面"排，附件视图只有一级，排法同样逐层连续；载荷不用动。

## 顶点着色器什么也不写的分层绘制

几何着色器可以不读顶点段的任何输出，自己按常数位置生成图元。CTS `dEQP-VK.geometry.layered` 全组就是这样：顶点着色器是空的 `main`，几何着色器发一条 4 顶点的三角形带，写或不写 `gl_Layer`（`vktGeometryLayeredRenderingTests.cpp` 的 `initPrograms`）。

这种顶点着色器的硬件变体编出 0 字节，SPD 不分配（离线按驱动次序编译实测，见 [testing.md](testing.md)）。绘制入口按 `panvk_draw_skip_without_vs` 判定是否跳过，见下一段。

现在的判定是纯函数 `panvk_draw_skip_without_vs`：硬件顶点变体没有二进制、又没有绑应用的几何着色器时才跳过（`panvk_cmd_gs_params.h`）。直接绘制在绑内部几何着色器之前取绑定（那时绑着的内部几何着色器只可能是上一次绘制留下的，按 `is_passthrough` 排除），走几何路径的间接绘制按当前绑的几何着色器判（`csf/panvk_vX_cmd_draw.c`）。绑了应用几何着色器时，派发链用软件顶点变体与几何着色器的 rast 段，不读硬件顶点变体的 SPD。内部的直通与多边形模式几何着色器只移动顶点段的输出，顶点段什么也没写时仍跳过。

## 不用新能力的绘制

- 能力位为假时应用写不了 `gl_Layer` 与 `gl_ViewportIndex`，帧缓冲层数是 1，命令流与能力加入之前相同。
- 层数不超过 1 的间接绘制走 `emit_idvs` 的单次分支：同一个 RUN_IDVS、同样的暂存寄存器与画号，命令流逐条相同（`csf/panvk_vX_cmd_draw.c`）。删去的只有录制期的一条断言。
- `RK_VK_GS=0` 时两个能力位仍为假，行为与本节相同。

## SPIR-V 编译诊断

设置 `MESA_SPIRV_DUMP_PATH` 后，PanVK 在任何本地 NIR 修改之前，为每次 `panvk_compile_shader` 输出一行 `panvk: compiling shader`，字段包含 `stage`、`name` 与 `source_blake3=0x…`。哈希直接取 `nir->info.source_blake3`，与 SPIR-V dump 的 `0x<hash>` 文件名一致；断言前最后一条日志因此能对应到存下的着色器。未设置 dump 路径时不输出这些逐着色器日志（`panvk_vX_shader.c`）。

读 `gl_FrontFacing` 的片元着色器在同一管线里出现断言时，原因是 `panvk_nir_lower_fs_polygon_facing` 把朝向替换放在旧值之前、还引用旧值，改写时往回找旧定义穿过块头（见[线框与点填充](../fill-mode/README.md)）。顶点着色器没有编译行是因为着色器并行编译，进程在片元着色器上中止时它没有排到。这条路径上没有 pass 使用 `NIR_SKIP`。修复与回归单测 `panvk_godot_spv`（输入是开发板上存下的 Godot SPIR-V 按原样转的字数组）见 `src/panfrost/vulkan/tests/panvk_godot_spv_test.c`。

## 非多视图渲染里的视图号

Vulkan 规范：渲染没有打开多视图（`viewMask` 为 0）时，着色器读到的 `ViewIndex` 是 0。

后端对 `load_view_index` 按架构取数。v9 起它与 `load_layer_id` 是同一条指令，读片元的层号寄存器（`src/panfrost/compiler/bifrost/bifrost_compile.c`）；v9 之前由驱动换成层号 sysval。这两种取法只在多视图渲染里成立：那里每个视图画进编号相同的层，层号等于视图号。非多视图的分层渲染里层号由着色器写的 `gl_Layer` 决定，与视图无关。

驱动因此在交给后端之前处理这条指令（`panvk_view_index.h` 的 `panvk_nir_lower_view_index`）：

- 编译时渲染的 `viewMask` 为 0：把程序里全部 `load_view_index` 换成常数 0。
- `viewMask` 非 0：一条指令都不改，照原来的取法。
- 没有管线状态的编译（驱动内部的着色器）按 `viewMask` 为 0 处理。本驱动不报 `VK_EXT_shader_object`，应用的着色器都随管线状态编译。

调用点在 `panvk_vX_shader.c` 的 `panvk_compile_nir` 里，排在后处理之后、图形 sysval 的降低之前。每个图形阶段的每个变体都经过这个函数，各架构是同一份代码；v9 之前的 sysval 降低只剩多视图那一支。

`viewMask` 是着色器哈希的输入（`panvk_hash_state`），同一个着色器在多视图与非多视图的管线里各编一份，不会共用二进制。

不处理时的现象：非多视图的分层渲染里，画进第 n 层的片元读到的 `gl_ViewIndex` 是 n。一致性测试 `dEQP-VK.renderpasses.dynamic_rendering.*.random.*_geometry*_multiview` 的片元着色器写 `fsColor.z = 0.15f * gl_ViewIndex`，几何着色器写层号 1～3 的管线画出的蓝色因此多出 0.15 的 1～3 倍。

## 限制

- 多视图与写 `gl_Layer` 不能同用：动态渲染里 `viewMask` 非 0 时 `layerCount` 必须为 1（规范要求），两者互斥。
- 帧缓冲层数大于 1、而着色器没写层号时，规范要求全部图元画进 0 层。层数不超过 8 时只发一次硬件顶点作业；超过 8 时命令流按描述符循环发，其余描述符对 0 层图元怎么处理未核对（CTS `geometry.layered.cube_array.*.render_to_default_layer` 是 12 层，会走到这一支）；着色器写了层号的情形已由用例覆盖（[testing.md](testing.md)）。
- 层号越界（不小于帧缓冲层数）的行为规范留给实现定义，本项目未核对硬件按哪种处理；测试也没有越界用例，见 [testing.md](testing.md) 的"已知限制"。
- 层数大于 8 的按描述符循环分支未验证：`vkgeom` 的分层用例全是 4 层，只走单描述符分支，无用例覆盖（[testing.md](testing.md)）。
- 只有 v10 打开这一档能力。v9 及以前、v12 及以后三项报出项都是假（`panvk_vX_physical_device.c`）。
- 域着色器与几何着色器写层号走 `emit_idvs` 的 rast 段分支，与顶点段同一条命令流路径；几何着色器写层号的用例由 `vkgeom -gs` 组的 `gs-layer` 覆盖。

## 代码位置

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | `emit_idvs`：按 tiler 描述符循环发 RUN_IDVS；`Layer index enable` 的置位；间接绘制的接入；空顶点着色器的绘制跳不跳过；`store_layered_ctx`：主命令缓冲写 `render.layered`；`cmd_run_fullscreen`：帧缓冲屏障按描述符循环 |
| `src/panfrost/vulkan/csf/panvk_cmd_buffer.h` | 子队列上下文的 `render.layered` 两个字；`layer_count_unknown()`：记录时不知道帧缓冲层数 |
| `src/panfrost/vulkan/panvk_cmd_gs_params.h` | 纯函数 `panvk_draw_skip_without_vs()`：空顶点着色器时这次绘制跳不跳过 |
| `src/panfrost/vulkan/panvk_lvout.h` | 纯函数 `panvk_lvout_caps()`：三项报出项的唯一判定；`panvk_lvout_td_count()`、`panvk_lvout_last_td_layer_mask()`：层数到 tiler 描述符；`panvk_lvout_preload_fetch()`、`panvk_lvout_cube_tex_as_2d_array()`：预载取像素 |
| `src/panfrost/vulkan/panvk_vX_cmd_fb_preload.c` | 预载着色器按 `panvk_lvout_preload_fetch` 排坐标；立方体附件的描述符改成二维数组 |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | `shaderOutputLayer`、`shaderOutputViewportIndex` 两个能力位与 `VK_EXT_shader_viewport_index_layer` 扩展的报出 |
| `src/panfrost/vulkan/panvk_vX_cmd_draw.c` | 帧缓冲层数的取值（多视图与普通分层） |
| `src/panfrost/vulkan/panvk_view_index.h` | `panvk_nir_lower_view_index()`：非多视图渲染里把 `load_view_index` 换成 0 |
| `src/panfrost/vulkan/panvk_vX_shader.c` | `panvk_compile_nir` 调上一项；`panvk_lower_sysvals` 里 v9 之前多视图的视图号取层号 sysval |
| `src/panfrost/vulkan/tests/panvk_lvout_test.c` | 报出项与分层帧缓冲换算的离线单测（[testing.md](testing.md)） |
| `src/panfrost/vulkan/tests/panvk_nir_lower_poly_test_expand.c` | `test_view_index_non_multiview`：视图号降低的离线单测（[testing.md](testing.md)） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panvk_lvout` | 分层的写入与读取单测 | `meson test -C <构建目录> panvk_lvout` |
| L1 | `vkgeom -raster` | 多视口与分层输出用例 | `mesa\tests\out\x64\vkgeom.exe -raster -d <设备号> --validate -t 10000` |

## 本目录的文件

- 本文件：职责、能力、命令流、限制与代码位置。
- [testing.md](testing.md)：`vkgeom -raster` 里分层绘制的用例、判据与验证记录。
