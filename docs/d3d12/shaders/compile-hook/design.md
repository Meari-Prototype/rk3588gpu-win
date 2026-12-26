# 编译接入的设计

上级：[编译接入](README.md)。函数与日志行见 [reference.md](reference.md)。

`panvk_d3d12_internal_shader_compile` 做一次编译。输入是内部逻辑设备、阶段、SPIR-V 码流、SPIR-V 的入口名、描述符集布局数组、推常量字节数。输出是 PanVK 的着色器对象，以及二进制字节数、工作组三维与共享内存字节数。

`panvk_d3d12_internal_gfx_shader_compile` 做图形着色器一至五段的一次编译。输入是顶点段的码流与入口名、可选的外壳与域两段（成对）的码流与入口名、可选的几何段与片元段的码流与入口名、同一组描述符集布局、推常量字节数、图形状态子集、可空的流输出表与视图掩码。输出是给出的各段着色器对象（缺席的段为空）与各段的二进制字节数与共享内存字节数，外加顶点段是否写点大小。各段在同一次编译调用里链接：调的是 `panvk_per_arch(compile_shaders_polygon_mode)`（按设备的架构分派），它与 `shader_ops->compile` 走同一个 `compile_shaders`，只多收一项"多边形模式可能非 FILL"，取图形状态子集的 `wireframe`。

## 为什么绕过着色器模块对象与管线对象

Vulkan 里让一段 SPIR-V 变成可执行的路径有两条：`vkCreateShaderModule` 加管线对象，或 `VK_EXT_shader_object` 的 `vkCreateShadersEXT`。两条都要 Vulkan 对象：模块、管线布局、管线状态，还要经过运行时的参数校验与对象注册。

D3D12 前端手里没有这些对象，建出来也没有对应的 D3D12 对象可挂。因此这一节直接调设备的分发表：

| 步骤 | 用的回调 | 与 `vkCreateShadersEXT` 的关系 |
|---|---|---|
| 取 NIR 选项 | `shader_ops->get_nir_options` | 同一个回调 |
| 取 SPIR-V 选项 | `shader_ops->get_spirv_options` | 同一个回调 |
| SPIR-V 译成 NIR | `vk_spirv_to_nir`（`vk_nir.c`） | 同一个函数 |
| 预处理 | `shader_ops->preprocess_nir` | 同一个回调 |
| 编译 | 计算入口：`shader_ops->compile`；图形入口：`panvk_per_arch(compile_shaders_polygon_mode)` | 计算入口是同一个回调；图形入口与回调走同一个 `compile_shaders`，另收填充模式 |

`shader_ops` 是设备的按架构回调表（`panvk_per_arch(device_shader_ops)`），由 PanVK 在建设备时按运行中的 GPU 选好。因此这一份代码不引用任何带架构后缀的符号：它只经设备的回调与 `vk_shader` 的公共部分。

## 步骤

第 3 到第 6 步是计算与图形两个入口共用的前半段 `panvk_d3d12_shader_spirv_to_nir`（`panvk_d3d12_shader.c`）；图形入口对给出的各段各调一次，越界口径与布局就绪检查同样只有一份（`panvk_d3d12_shader_robustness`、`panvk_d3d12_binding_layouts_ready`）。

1. 参数检查：设备、SPIR-V、入口名、布局结构与两个输出非空，且布局结构里的四个句柄都已建出。不满足时写一行原因，返回 `VK_ERROR_INITIALIZATION_FAILED`。
2. 阶段检查：只收 `VK_SHADER_STAGE_COMPUTE_BIT`。其余阶段写一行原因，返回 `VK_ERROR_INITIALIZATION_FAILED`。
3. 码流头检查：长度不小于 20、是 4 的倍数、首字是 `0x07230203`。不满足时写一行原因，返回 `VK_ERROR_INITIALIZATION_FAILED`。`vk_spirv_to_nir` 对这几项用断言把关，不合法的输入要在这里先拦住。随后核对能力：码流开头的每条 `OpCapability` 必须按内部逻辑设备启用的特性与扩展可用，属性与核心版本两类条件仍按物理设备；未启用时写出能力名与物理设备是否也报告它，返回 `VK_ERROR_FEATURE_NOT_PRESENT`（前端折成 `E_NOTIMPL`）。能力集的来源与例外见下面"能力集按逻辑设备计算"。PanVK 只在 v10 且 `RK_VK_GS` 打开时报 `shaderClipDistance` 与 `shaderCullDistance`；`RK_VK_GS=0` 时写或读 `SV_ClipDistance`、`SV_CullDistance` 的图形管线状态在这一步被拒（写出 `ClipDistance` 或 `CullDistance` 能力名），回运行时 `E_NOTIMPL`，这一开关下的设备不满足 D3D 功能等级 11_0 对裁剪与剔除距离的要求。
4. 取 NIR 与 SPIR-V 选项：阶段与鲁棒性状态交给设备的两个回调。SPIR-V 选项的 `skip_os_break_in_debug_build` 设为真（理由见下面"调试版里的解析失败"）。
5. `vk_spirv_to_nir`。回空时写一行原因（阶段、码流字节数、入口名），返回 `VK_ERROR_UNKNOWN`。随后，设备登记了平铺资源的着色器降级回调时调用它（见下面"能力集按逻辑设备计算"的第二项例外）。
6. `preprocess_nir` 非空时调用它。
7. 把描述符集布局句柄换成 PanVK 的布局指针。
8. 填编译信息：阶段取计算、标志取 `VK_SHADER_CREATE_INDEPENDENT_SETS_BIT_MESA`（集合布局各自独立，不要求与管线布局兼容）、NIR 取上一步的结果、鲁棒性取下面那张表、四套布局与套数（`PANVK_D3D12_BINDING_LAYOUT_COUNT`，即 4）、一条推常量范围（阶段即本次阶段、偏移 0、长度是调用方给的字节数）。
9. `shader_ops->compile`，着色器数 1，管线状态传空，启用特性传设备的启用特性表。
10. 成功时从变体取二进制字节数、工作组三维与 `wls_size`（共享内存），经两个输出交出；失败时写一行原因（阶段、入口名、编译器的返回值），返回它的 `VkResult`。

管线状态传空是按 `vk_shader.h` 的约定：没有管线状态时编译器按"全部动态"的最保守口径编，D3D12 的计算管线在编译时还没有图形状态，传空就是想要的口径。启用特性传内部逻辑设备的启用特性表（`&device->vk.enabled_features`），表的内容见[内部设备的启用特性](../../backend/device-mode/design.md)。编译与绘制读同一份表：PanVK 的绘制路径读 `dev->vk.enabled_features`（`csf/panvk_vX_cmd_draw.c`），两条编译路径传的也是它，两边不会因为口径不同各编各的二进制。注意 PanVK 的编译回调把空的启用特性当作全部未启用（与 `vk_shader.h` 对"传空"的保守约定相反），因此传空在这里不是一个可用的口径——裁剪与剔除距离的固定槽、写内存的收集都由这份表决定。

## 能力集按逻辑设备计算

SPIR-V 环境规范把能力可用性的判定放在创建着色器模块的逻辑设备上，而不是物理设备的报告上 [参考: ext-src\vulkan-docs\appendices\spirvenv.adoc:61-96]：

> The application must: not use any of these capabilities in SPIR-V passed to flink:vkCreateShaderModule unless one of the following conditions is met for the slink:VkDevice specified in the pname:device parameter of flink:vkCreateShaderModule:
>   * The corresponding field in the table is blank.
>   * Any corresponding Vulkan feature is enabled.
>   * Any corresponding Vulkan extension is enabled.
>   * Any corresponding Vulkan property is supported.
>   * The corresponding core version is supported (as returned by slink:VkPhysicalDeviceProperties::pname:apiVersion).

公共生成函数 `vk_physical_device_get_spirv_capabilities` 只接受物理设备，读取它的 `supported_features`、`supported_extensions`、属性与实例的应用版本。检查时在堆上复制一份物理设备视图，把前两张表分别换成 `device->vk.enabled_features` 与 `device->vk.enabled_extensions`，再调同一生成函数，用完释放。属性与核心版本条件因此不变。分配失败时写出设备、码流长度与分配大小，返回 `VK_ERROR_OUT_OF_HOST_MEMORY`，不把内存不足当成能力缺失。

`vk_spirv_to_nir` 仍按物理设备取得交给翻译器的能力集，不改公共运行时。这里的检查先于它执行：能放行的能力同时存在于逻辑设备与物理设备两份能力集；物理设备报告但逻辑设备未启用的能力不再漏进后续编译。生成器继续按 `vk.xml` 维护条件，本驱动不另抄一张能力表。

下列能力由物理设备报告，但内部逻辑设备有意不启用，因此从放行变为拒绝：

| 能力 | 不启用的原因 |
|---|---|
| `StorageInputOutput16` | 未打开 `STORAGE_16BIT_INPUT_OUTPUT` 翻译选项 |
| `FloatControls2` | 未打开 `supports_float_controls2` 翻译选项 |
| `ShaderClockKHR` | 只由 NVAPI 扩展指令使用，标准 DXIL 没有；内部设备不启用 `VK_KHR_shader_clock` |

外壳、域、几何与流输出的能力已经启用：`Tessellation` 随内部设备的 `tessellationShader`、`Geometry` 随 `geometryShader`、`TransformFeedback` 与 `GeometryStreams` 随变换反馈的两项特性进入逻辑设备的启用特性表，这几项因此由这一步放行。启用项与条件见[内部设备的启用特性](../../backend/device-mode/design.md)。

`MultiView` 同样由这一步放行：内部设备为视图实例化启用 `multiview`（`VkPhysicalDeviceVulkan11Features`），PanVK 在各架构报告这一特性。1006 的 `ViewInstancingTier` 在 GPU 为第 10 代、`RK_VK_GS` 不为 `0` 且报出的最高着色器模型不低于 6.1 时为 1，否则为 0（`d3d12_caps_view_instancing_for_adapter`）。视图实例化的做法见[视图实例化的设计](../../cmd-12x/view-instancing/design.md)。

`QuadControlKHR` 同样由这一步放行。着色器模型判定到 6.9，其中 6.7 一级要求 `shaderMaximalReconvergence` 与 `shaderQuadControl` 都为真。物理设备同时报告 `VK_KHR_shader_quad_control` 与 `VK_KHR_shader_maximal_reconvergence` 时，内部设备启用这两个特性；前端此时打开翻译选项 `DXIL_SPV_OPTION_QUAD_CONTROL_RECONVERGENCE`（`supports_quad_control` 与 `supports_maximal_reconvergence` 为真），翻译库把 `QuadAny` 与 `QuadAll` 译成 `SPV_KHR_quad_control` 的四元组表决，码流因此声明这一能力。

`Int64ImageEXT` 同样由这一步放行：PanVK 在 Mali 第 9 代起报 `shaderImageInt64Atomics`，内部设备的启用特性表含这一项，`vk_physical_device_get_spirv_capabilities` 按 `vk.xml` 记录的条件回答 `Int64ImageEXT` [参考: ext-src/mesa-main/src/vulkan/registry/vk.xml:35159-35161]。采样器反馈的写入是 `R64ui` 存储图像的一次 64 位原子，翻译库的码流因此声明这一能力。D3D12 前端不再把它改写成 `R32G32_UINT`：Mali 的 `R64_UINT` 图像别名成 `RG32UI`，纹素地址与 64 位原子由编译后端处理，见[采样器反馈的设计](../../advanced/sampler-feedback/design.md)的"着色器一侧的降低与前提"。

以后打开新的翻译选项时，如果它会让翻译库声明新的能力，必须同时把对应特性加入内部设备的启用名单；需要扩展时还要启用扩展。只改翻译选项会让原本能编的着色器在这一步被拒绝。

例外的第一项是 `StencilExportEXT`：模板输出照编，写模板参考值的管线由前端按 1004 判定（[像素着色器系统值](../../gfx-shaders/ps-sysvals/design.md)）。不进签名的系统值（`SV_InnerCoverage`、`SV_ViewID`）与未启用 `shaderClipDistance` 时的裁剪距离都由这一步把关。

例外的第二项是 `SparseResidency`（41）与 `MinLod`（42）两项能力，仅在设备登记了降级回调时放行。PanVK 报 `shaderResourceResidency` 与 `shaderResourceMinLod` 为假，Mali 的纹理单元不给驻留状态、不收逐采样的最小 LOD；翻译库把 DXIL 带状态返回的读与 `_cl` 钳制译成这两项能力。

- 登记：D3D12 前端建设备时为内部逻辑设备登记降级回调（`d3d12_shader_panvk.c` 调 `panvk_d3d12_shader_nir_lowering_register`，回调是 `d3d12_nir_lower_tiled`），拆布局一步撤销。登记失败时建设备失败。
- 取回调：每次编译在开头从登记表取一次回调，能力核对与调用用同一份。与撤销并发时，已在编译中的那一次仍用它开头取到的回调。
- 放行：取到回调时，能力集里另置上这两项再逐条核对 `OpCapability`。`spirv_to_nir` 对物理设备没有报告的这两项只写一行警告，仍然译成 NIR。
- 调用点：`vk_spirv_to_nir` 之后、`preprocess_nir` 之前，传入这次的 SSBO 地址格式。此时 NIR 还是 `spirv_to_nir` 交出的解引用与描述符形式，降级按它读辅助数组与驻留表。
- 没有登记的设备照旧拒绝这两项（`VK_ERROR_FEATURE_NOT_PRESENT`，前端折成 `E_NOTIMPL`）。Vulkan 应用经 PanVK 的 Vulkan 入口编译，不经过这一段，能力集不变。
- 码流里没有带状态返回的读与 `min_lod` 时，回调不改任何指令，编译产物与没有降级时逐字节相同。

降级的算法、保守性与限度见[层级 2 语义的设计](../../tiled/tier2/design.md)的"着色器降级"。

## 越界行为

固定的两项，调用方不选择：

| 资源 | 行为 | 原因 |
|---|---|---|
| 存储缓冲、统一缓冲 | `VK_PIPELINE_ROBUSTNESS_BUFFER_BEHAVIOR_ROBUST_BUFFER_ACCESS_EXT` | D3D12 的越界读写不产生设备丢失，编译期就要把边界检查编进去 |
| 图像 | `VK_PIPELINE_ROBUSTNESS_IMAGE_BEHAVIOR_ROBUST_IMAGE_ACCESS_EXT` | 同上 |

顶点输入一项传 `DISABLED`（与计算阶段无关）；空描述符的两项传真，与 `vk_robustness_disabled` 的默认相同。

Valhall 上存储与统一缓冲都按描述符访问，越界由描述符的大小挡住。根描述符不做越界检查：D3D12 对根描述符不要求。因此这一项在 v10 上只影响 v9 以前的地址格式，取上面两个值是为了与 D3D12 的要求一致，且不受架构影响。

图形入口多一项说明：顶点属性越界不在着色器编译里处理。D3D12 的顶点缓冲视图带大小，越界的顶点读取由输入布局与硬件取零；编译里的 `vertex_inputs` 一项与计算入口相同，取 `DISABLED`。

## 图形各段的编译与链接

图形入口的步骤与计算入口相同，只是对给出的各段各取一次 NIR、各填一份编译信息，然后一次编译：

1. 各段码流各按长度、4 的倍数与魔数检查，与计算入口的检查相同。
2. 顶点段按 `MESA_SHADER_VERTEX`、外壳段按 `MESA_SHADER_TESS_CTRL`、域段按 `MESA_SHADER_TESS_EVAL`、几何段按 `MESA_SHADER_GEOMETRY`、片元段按 `MESA_SHADER_FRAGMENT` 各取一次 NIR 与 SPIR-V 选项，各调一次 `vk_spirv_to_nir`、各调一次 `preprocess_nir`。各段码流的入口名都交给 `vk_spirv_to_nir`（翻译库发出的码流一律是 `main`）。外壳与域两段成对：只给其中一段时按参数不合法拒绝。几何段非空而内部设备没有启用 `geometryShader`、外壳与域两段非空而没有启用 `tessellationShader` 时，在译成 NIR 之前写一行原因并回 `VK_ERROR_FEATURE_NOT_PRESENT`。
3. 按 Vulkan 的阶段次序填一至五份 `vk_shader_compile_info`：`next_stage_mask` 指向实际给出的下一段（顶点段指向外壳、几何或片元，外壳段指向域段，域段指向几何或片元，几何段指向片元，没有下一段时为 0），四套布局同一组，推常量各一条范围（阶段各不同、偏移 0、长度相同）。
4. 给出的段多于一段时，各份编译信息都带 `VK_SHADER_CREATE_LINK_STAGE_BIT_EXT`；只有顶点段时不带。着色器数取 1～5，次序按 `vk_shader_cmp_graphics_stages`：顶点、外壳、域、几何、片元。
5. 一次 `shader_ops->compile` 调用完成各段的编译与链接。PanVK 的 `compile_shaders` 按阶段次序倒着遍历：先编片元段，把片元段编出的静态插值方式（`varyings.noperspective`）作为下一段编译的输入。外壳与域的执行模式也在同一次调用里合并，因此两段必须在一次调用里给出。这样各段的插值方式一致，不需要另建管线对象，也不需要改 `libpanvk` 的源文件。
6. 成功时取各段的变体：顶点段取硬件变体 `variants[0]`（实际绘制的那个；软件变体只在几何链里执行），片元段只有一个变体。摘要的各段二进制字节数与共享内存字节数从各自的变体取，顶点段另取 `info.vs.writes_point_size`。
7. 流输出表非空时，在译成 NIR 之后、编译之前交给 `panvk_d3d12_xfb_apply`，在最后一个光栅化前的阶段（有几何段时是几何段，有域段而没有几何段时是域段，否则是顶点段）建 `nir_xfb_info`。表为空时整条路径与没有流输出时逐条相同，见[流输出的设计](../../gs-tess-so/stream-output/design.md)。

没有片元着色器时只编到片元之前的各段：Vulkan 允许没有片元段的图形管线，PanVK 的 `compile_shaders` 接受少一段的调用（它只是取不到片元段的插值方式，绘制时从图形状态的 sysval 取同一组值）。

### 编译所需的状态子集

PanVK 编图形各段时读 `vk_graphics_pipeline_state` 的以下字段：

| 状态 | PanVK 编译时的用途 | D3D12 的取值 |
|---|---|---|
| 渲染通道状态的 `view_mask` | 顶点段的按视图循环与视图号降低 | 取调用方给的视图掩码：视图实例化时不为 0，单视图为 0 |
| 渲染通道状态的 `color_attachment_count` | 与 `attachments`、`rasterization_samples` 一起决定片元段是否把写渲染目标用的覆盖掩码加宽到全部采样 | 渲染目标格式中非空格式（不是 `VK_FORMAT_UNDEFINED`）的个数 |
| 渲染通道状态的 `attachments` | 覆盖掩码加宽的判别位：仅当取值为 `MESA_VK_RP_ATTACHMENT_INFO_INVALID` 时加宽 | `MESA_VK_RP_ATTACHMENT_INFO_INVALID`。原生 Vulkan 管线的这一项由运行时填成有效值，多重采样管线因此不加宽 |
| 多重采样状态的 `rasterization_samples` | 大于 1 时允许覆盖掩码加宽 | 强制采样数（`forced_sample_count`）大于 1 时取强制采样数，否则取 1；不取渲染目标的采样数 |
| 多重采样状态的 `sample_shading_enable` | 片元段的 `uses_sample_shading` | 假（D3D12 没有 Vulkan 的 `sampleShadingEnable` 开关；按采样执行另由 SPIR-V 前端按 `SampleId` 与 `Sample` 修饰置位，见[像素系统值](../../gfx-shaders/ps-sysvals/design.md)的"按采样执行"） |
| 输入附件位置状态（`ial`） | 深度范围测试的序言经不带下标的输入附件读深度，PanVK 把它映射到深度附件 | 仅在打开深度范围测试（`depth_bounds` 为真）时给出：颜色映射取 0～7，深度与模板附件下标取 `MESA_VK_ATTACHMENT_NO_INDEX`；否则为空 |

本入口按上表构造渲染通道状态与多重采样状态，打开深度范围测试时另给输入附件位置状态，其余子状态指针为空。

视图掩码不为 0 时，本入口在译成 NIR 前后做以下核对，任一项不满足时写一行原因（视图掩码、字段与取值），返回 `VK_ERROR_FEATURE_NOT_PRESENT`，不调 PanVK：

- 内部设备启用了 `multiview`。
- 带几何段时，物理设备报告 `multiviewGeometryShader`。
- 带外壳与域两段时，物理设备报告 `multiviewTessellationShader`。
- 顶点段写内存时，内部设备启用了 `vertexPipelineStoresAndAtomics`。原因：未启用时，PanVK 的多视图降低对写内存的顶点段只有带断言的路径。

`struct panvk_d3d12_gfx_state` 的各字段是否改变编出的二进制，查询结论如下：

| 状态子集字段 | 是否参与编译 | 说明 |
|---|---|---|
| 拓扑 | 否 | 顶点段编出的程序与拓扑无关；点大小不在这里补（见[图形阶段编译](../../gfx-shaders/stage-compile/design.md)） |
| 渲染目标格式 | 仅决定颜色附件个数 | 非空格式的个数填入渲染通道状态的 `color_attachment_count`，用于覆盖掩码加宽；片元编译不读颜色混合状态与附件格式本身 |
| `forced_sample_count`（强制采样数） | 是 | 大于 1 且有非空颜色渲染目标格式时，片元段编成"写渲染目标用的覆盖掩码非零则全 1"的变体；片元段自己写覆盖（`SV_Coverage`）时不加宽；0 与 1 时不加宽 |
| 采样数 | 仅在打开深度范围测试时参与 | 决定深度范围测试序言的形式：单采样时丢弃片元，多重采样时合成覆盖掩码 |
| alpha 转覆盖 | 否 | 片元编译不读这一项 |
| `wireframe`（光栅化描述的填充模式为线框） | 只决定变体个数 | 设备启用 `fillModeNonSolid` 时，线框的顶点段多编一份软件变体（绘制线框时多边形模式几何着色器的派发链从它开始），实心时不编；硬件变体不变 |
| `layer` | 是 | 非 0 时，最后一个光栅化前的阶段把 Layer 输出写成该值（视图实例化逐视图展开的一份，按单视图编译）；0 时不改 |
| `geometry_input_patch_vertices` | 是 | 非 0 时，几何段的输入图元改为补丁，控制点数取该值；0 表示几何段的输入不是补丁 |
| `depth_bounds`、`depth_write_enable` | 是 | `depth_bounds` 为真时片元段加深度范围测试的序言；没有像素着色器时补一份只有序言的空片元着色器。两项都为真且片元段声明了提前深度测试时，变体去掉提前深度测试 |
| `depth_format` | 否 | 仅用于核对有没有深度附件 |
| 光栅化的其余字段、深度模板的其余字段 | 否 | 没有字段进入编译 |

启用特性与计算入口相同，传设备的启用特性表（`&device->vk.enabled_features`）：内部逻辑设备建设备时按物理设备的报告取交集启用九十九项（表的内容见[内部设备的启用特性](../../backend/device-mode/design.md)），绘制读的 `dev->vk.enabled_features` 也是这一份，编译与绘制按同一口径。PanVK 按特性编进的降低因此生效——片元段的裁剪与剔除距离检查、裁剪与剔除距离的固定槽排布都由这份表决定。

`vk_shader_cmp_graphics_stages` 的次序是顶点、外壳、域、几何、任务、网格、片元，因此给出的各段按这个次序排列（只有顶点与片元时顶点在片元之前）。`vk_shader.h` 对 `compile` 的约定也是这样：多段调用只在所有段都带链接位时出现，次序按这个函数。

## 入口名

交给 `vk_spirv_to_nir` 的入口名是 SPIR-V 模块里的那个，不是 DXIL 的入口名：

- 翻译库发出码流时把入口统一写成 `main`（`dxil_converter.cpp` 的 `emit_entry_point`），与 DXIL 的入口名无关。开发板实测的内部着色器 DXIL 入口是 `cs`，译出的 SPIR-V 入口仍是 `main`。
- 翻译入口另报告"编译后的入口名"，那是 DXIL 一侧的名字（同一个内部着色器是 `cs`）。它仅写入日志，管线状态不保存它。
- 因此，D3D12 前端调用本节时传入字面量 `main`（`d3d12_shader_dxil.h` 的 `D3D12_SHADER_DXIL_SPIRV_ENTRY_POINT`）。前端接入别的 SPIR-V 来源时，传入那个来源的入口名。
- 名字不在码流里时，`vk_spirv_to_nir` 以"找不到入口点"的 `vtn_fail` 终止解析 [参考: mesa\src\mesa-26.0.8\src\compiler\spirv\spirv_to_nir.c:7460-7461]；`skip_os_break_in_debug_build` 为真时它返回空而不中断（下一节），编译入口回 `VK_ERROR_UNKNOWN`，前端折成 `E_FAIL`。前端不另扫码流核对入口名。

## 调试版里的解析失败

构建是 `buildtype=debugoptimized`（`NDEBUG` 未定义）。当解析失败时，`spirv_to_nir` 的 `_vtn_fail` 在 longjmp 返回 `NULL` 之前先调用 `os_break`（`__debugbreak`，异常码 `STATUS_BREAKPOINT` `0x80000003`）。没有调试器时，进程停在这个断点上。编译在建设备的路径上：进程停止后，错误无法返回调用方，拆设备也执行不到，未释放行无法写出。

因此，本节把 SPIR-V 选项的 `skip_os_break_in_debug_build` 设为真（`nir_spirv.h` 为这个用途提供的开关）：`_vtn_fail` 跳过 `os_break` 直接 longjmp [参考: mesa\src\mesa-26.0.8\src\compiler\spirv\spirv_to_nir.c:410]，`vk_spirv_to_nir` 返回 `NULL`，本节写一行原因并返回 `VK_ERROR_UNKNOWN`。入口名不在码流里、码流结构不合法都按这一条处理。

## 空程序

两个程序（开发板实测的内部着色器与语料里的空函数）都没有指令。Mesa 的 Valhall 打包器有意让空程序保持零字节：`bi_pack_valhall` 只在真的有指令时补齐到 128 字节对齐，注释写明"空程序可以整个省掉，填成一条全零的指令反而会触发编码错误"。

因此编译成功时二进制字节数是 0，PanVK 的 `panvk_shader_upload` 见到 0 就不上传代码块，也不分配 GPU 内存。这只是这条路径上的正常结果，不是错误：

- 着色器对象照样建出来，阶段与工作组可用。
- 真正派发一个空程序什么也不做，与"编出一条什么都不做的程序"等价。
- 非空程序要有可观察的结果就得写 UAV，并配一个覆盖它的根签名；翻译入口按根签名把 UAV 落到绑定之后才编得出非空二进制（见 [testing.md](testing.md) 的带资源语料）。不访问资源的函数体被编译器整个删掉，仍编出 0 字节。

## 所有权与失败收尾

- `compile` 无论成败都消耗输入的 NIR（`vk_shader.h` 的约定），调用之后不再读写它。两个入口都不保留 NIR，失败时也不释放：编译器已经接管。图形入口在后面的某一段译不成 NIR 时释放此前各段已经译出的 NIR，因为那些段还没有交给编译器。
- 成功时着色器对象与它上传的二进制归调用方。计算入口用 `panvk_d3d12_internal_shader_destroy` 销毁；图形入口用 `panvk_d3d12_internal_gfx_shader_destroy` 按编译的相反次序销毁（片元、几何、域、外壳、顶点），缺席的段跳过。销毁入口都转调 `vk_shader_destroy`，由 PanVK 的销毁回调放掉代码块与描述符内存。
- 失败时不交出对象：输出指针不动，编译器自己收尾。图形入口在编译失败时各段都不交出（PanVK 的失败收尾已经拆掉已编出的段并把输出数组清空）。
- 调用方在拆内部逻辑设备之前先销毁着色器。着色器的代码块在逻辑设备的执行内存池里，逻辑设备先拆会留下悬空的地址。
- SPIR-V 码流只读，返回之后调用方即可释放。

## 编译登记与 `PAN_ARCH`

`panvk_shader.h` 的第一段就是"未定义 `PAN_ARCH` 即报错"。它另外按 `PAN_ARCH` 有条件地定义许多结构与成员。因此这份源文件不能与内部设备那三个文件编在同一份库里：那三个文件按未定义 `PAN_ARCH` 编，两种编法的头文件展开不同，合在一起以后改一处会牵连另一处。

`src/panfrost/d3d12/meson.build` 因此为它单独建一份静态库 `d3d12_panvk_dev_shader`，编译参数是 `-DPAN_ARCH=10`，其余包含路径与依赖照内部设备那份库。图形入口所在的 `panvk_d3d12_gfx_shader.c` 编进同一份库，理由相同。取 10 不影响它读到的字段，三个架构上偏移相同：

| 项 | v10 | v12 | v13 |
|---|---|---|---|
| `sizeof(struct panvk_shader)` | 776 | 776 | 776 |
| `panvk_shader.variants` 的偏移 | 776 | 776 | 776 |
| `panvk_shader_variant.info` 的偏移 | 0 | 0 | 0 |
| `panvk_shader_variant.cs` 的偏移 | 2024 | 2024 | 2024 |
| `panvk_shader_variant.desc_info.used_set_mask` 的偏移 | 2328 | 2328 | 2328 |
| `panvk_shader_variant.bin_size` 的偏移 | 2464 | 2464 | 2464 |
| `sizeof(struct panvk_shader_variant)` | 2584 | 2568 | 2568 |

- 表里是 `x86_64-pc-windows-msvc` 与 `aarch64-pc-windows-msvc` 两个目标的取值（两者相同），由一次性探针按构建目录 `d-d12-x64` 里 `panvk_v10`、`v12`、`v13` 三个库的编译命令（clang-cl）各量一次得到；`i686-pc-windows-msvc` 因指针 4 字节另为一组（`sizeof(struct panvk_shader)` 704、`bin_size` 2460，其余见下面的文件）。
- 除最后一行外，各项连同描述符集与图像视图的偏移由 `src/panfrost/vulkan/panvk_vX_d3d12_layout_check.c` 在每个架构的 PanVK 库里用 `static_assert` 核对（登记在 `vulkan/meson.build` 的 `common_per_arch_files`），v12、v13 的布局一旦与 v10 分化就编译失败；v6、v7（JM）不核对。
- 只有最后一行不同：`code_mem` 无条件存在，`PAN_ARCH` 的条件编译改变它之后的部分——v9 以前是 `rsd` 一个 `panvk_priv_mem`；v9 起 `spd` 与 `spds` 共用一个联合，其中 v10 的 `spds` 是三个 `panvk_priv_mem`，v12 起是两个。按下标取软件变体 `variants[1]`（图形入口的 `vertex_software_variant` 与着色器摘要）的偏移随它变，只在 v10 上对；其余只读 `variants[0]` 里 `code_mem` 之前的字段。
- 断言只在 Windows 档（`_WIN32`，MSVC ABI）执行，条件是 `#if PAN_ARCH >= 10 && defined(_WIN32)`。Linux 档（如 `tools/wsl/build-panvk-linux.ps1` 的 `panthor-linux-guest`，`aarch64-linux-gnu-gcc`）不核对，那里的布局另是一套：`struct pan_earlyzs_state` 的 unsigned/bool 混合位域在 MSVC ABI 下 12 字节、在 Linux 的 gcc 下 4 字节，变体里 `fs.earlyzs_lut` 的 24 项少 192 字节；`nir_alu_type` 是 `ENUM_PACKED` 枚举，gcc 下 1 字节、clang-cl 下仍是 4 字节，`struct panvk_mesh_layout` 的两张 32 项类型表少 192 字节。Linux aarch64 v10 实测 `sizeof(struct panvk_shader)` 584、`desc_info.used_set_mask` 2136、`bin_size` 2272。这份静态库只在 Windows 上编，Linux 档不用这些偏移。
- 内部逻辑设备的架构由 PanVK 按运行中的 GPU 选；开发板与假 kmod 设备都是 v10，因此这一份只编一次。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 直接调设备的 `shader_ops`，不经模块与管线对象 | D3D12 前端没有 Vulkan 的模块、管线布局与管线状态对象，建出来也无处挂 | 建一个 `VkShaderModule` 再建管线取二进制 | `src/vulkan/runtime/vk_shader.h` 的 `vk_device_shader_ops` |
| 单独一份静态库，带 `-DPAN_ARCH=10` | `panvk_shader.h` 不定义 `PAN_ARCH` 就报错；与内部设备那三个文件混编时两种头文件展开互相牵连 | 给整份内部设备库加 `-DPAN_ARCH` | `panvk_shader.h` 开头的 `#error`、`va_pack.c` 的 `bi_pack_valhall` |
| 码流头在本地先检查 | `vk_spirv_to_nir` 对长度与魔数用断言，不合法的输入会把进程停下 | 交给 `vk_spirv_to_nir` 自己拒绝 | `src/vulkan/runtime/vk_nir.c` 的 `vk_spirv_to_nir` |
| 越界行为固定，不由调用方选择 | D3D12 的越界不产生设备丢失，驱动只能在编译期编进检查；开放这个开关会让同一条路径出现两种语义 | 在头文件里加一个鲁棒性参数 | `D12-DXIL` 的设计"做法"第 6 条 |
| 计算入口的管线状态传空 | 计算管线编译时还没有图形状态，按"全部动态"编是最保守的口径；图形入口另传最小状态子集，见上一节 | 计算入口造一份空的 `vk_graphics_pipeline_state` 传进去 | `src/vulkan/runtime/vk_shader.h` 的 `compile` 注释 |
| 两条编译路径的启用特性传设备的启用特性表 | 编译与绘制读同一份表（`dev->vk.enabled_features`），两边口径一致；传空在 PanVK 的编译回调里是"全部未启用"，会让编译出的二进制与绘制分岔（裁剪与剔除距离的固定槽、片元段的距离检查、写内存的收集都由这份表决定） | 启用特性传空 | `src/vulkan/runtime/vk_device.c` 的 `collect_enabled_features`；`panvk_vX_shader.c` 的 `panvk_compile_shader` |
| 推常量按一条全阶段范围交 | 计算只有一个阶段，D3D12 的根常量是连续的一段；分多条范围对编译器没有区别 | 按根签名逐项交范围 | `panvk_d3d12_internal_shader_compile` |
| 空程序的二进制长度为 0，不做补偿 | 打包器有意让空程序保持零字节；填一条全零指令反而会触发编码错误 | 空程序也补一条 `nop` | [参考: mesa\src\mesa-26.0.8\src\panfrost\compiler\bifrost\valhall\va_pack.c:1208] |
| 入口名传入 SPIR-V 的那个（`main`） | 翻译库把码流入口统一写成 `main`；DXIL 的入口名是另一个量，仅写入日志，管线状态不保存它 | 传入翻译库报告的"编译后的入口名" | [参考: ext-src\dxil-spirv\dxil_converter.cpp:9065] |
| 入口名在进入编译器之前按码流核对 | 当名字不在码流里时，`vk_spirv_to_nir` 以 `vtn_fail` 终止解析，调试版先停在断点上，错误无法返回调用方。核对之后，失败表现为一行原因加一个返回码。`vkd3d-proton` 建管线也传入码流里的 `main`（`libs/vkd3d/state.c` 的 `pName`） | 由 `vtn_fail` 自行报告 | `src/compiler/spirv/spirv_to_nir.c` 的 `_vtn_fail`；[参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:3186] |
| 调试版关掉解析失败的系统断点 | 编译在建设备的路径上。进程停在断点上时，错误无法返回调用方，拆设备执行不到。`nir_spirv.h` 的选项为这个用途提供 | 调试版保持 `os_break` | `src/compiler/spirv/nir_spirv.h` 的 `skip_os_break_in_debug_build` |
| 图形各段用一次 `compile` 调用，带链接位、按阶段次序 | 各段要在同一次调用里链接（片元段的插值方式回填下一段，外壳与域的执行模式合并）；分次调用要建 Vulkan 管线对象或改 `libpanvk` 的源文件 | 每段各调一次 `compile` 再在驱动里链接 | `src/vulkan/runtime/vk_shader.h` 的 `compile` 注释；`panvk_vX_shader.c` 的 `compile_shaders` |
| 没有片元段时不补空片元段 | Vulkan 允许只有顶点段的图形管线，PanVK 的编译回调接受着色器数 1；补一个空片元段会多编译一个对象、多一份二进制 | 生成空片元段再链接 | `src/vulkan/runtime/vk_shader.h` 的 `compile` 注释；`panvk_vX_shader.c` 的 `compile_shaders` |
| 图形编译的启用特性传设备的启用特性表 | 与计算入口同一份表；片元段的裁剪与剔除距离检查（`panvk_nir_lower_fs_clip_distances`）由 `shaderClipDistance` 与 `shaderCullDistance` 两位决定，不传就编不进 | 启用特性传空 | `src/vulkan/runtime/vk_device.c` 的 `collect_enabled_features`；`src/panfrost/vulkan/panvk_clip_cull.c` 的 `panvk_fs_wants_clip_cull_checks` |
| 图形状态只给渲染通道与多重采样两份子状态，按视图掩码、颜色附件个数与强制采样数填，附件信息标成 `MESA_VK_RP_ATTACHMENT_INFO_INVALID`；打开深度范围测试时另给输入附件位置状态，其余子状态指针为空 | PanVK 编图形各段只读渲染通道状态的视图掩码、颜色附件个数与附件信息，多重采样状态的 `sample_shading_enable` 与 `rasterization_samples`，以及深度范围测试序言用到的输入附件位置；这几项按上面"编译所需的状态子集"一节的取值填，其余子状态有非空指针时编译器会按它编。`rasterization_samples` 取强制采样数而不取渲染目标的采样数，附件信息取无效值作判别位，原生 Vulkan 的多重采样管线因此不会加宽覆盖掩码 | 把 D3D12 的完整图形状态翻成 `vk_graphics_pipeline_state`；`rasterization_samples` 取渲染目标的采样数 | `panvk_vX_shader.c` 的 `panvk_compile_shader`、`panvk_compile_nir` |
| 点大小不在编译里补 | PanVK 绘制点图元时按顶点段的 `writes_point_size` 判缺省值，为假时取 1.0；后端只在着色器自己写了点大小时夹取 | 在 NIR 里补一条 `gl_PointSize = 1.0` | `csf/panvk_vX_cmd_draw.c` 的 `prepare_tiler_primitive_size`；[参考: mesa\src\mesa-26.0.8\src\panfrost\compiler\pan_compiler.c:185] |

## 术语

术语见 [README.md](README.md) 的术语表。
