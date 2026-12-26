---
id: D12-PSO-GPSO
title: 图形 PSO 组装
paths:
  - mesa:src/panfrost/d3d12/d3d12_pipeline.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx_check.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx_priv.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.h
  - mesa:src/panfrost/d3d12/d3d12_so_rules.h
  - mesa:src/panfrost/d3d12/d3d12_shader_link.c
  - mesa:src/panfrost/d3d12/d3d12_element_layout.h
  - mesa:src/panfrost/d3d12/d3d12_blend_vk.c
  - mesa:src/panfrost/d3d12/d3d12_rasterizer_vk.c
  - mesa:src/panfrost/d3d12/d3d12_depth_stencil_vk.c
  - mesa:src/panfrost/d3d12/d3d12_vertex_input_vk.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_shader_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device.h
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
  - mesa:src/panfrost/d3d12/d3d12_shader_backend.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_pipeline_gfx_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend.c
  - mesa:src/panfrost/d3d12/tests/d3d12_fake_backend_shader.c
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
---
# 图形 PSO 组装

图形管线状态：分路、校验与拒绝、两至五份变体键、三种状态与顶点输入的翻译、一至五段一起编译、对象内容与销毁。

图形管线状态没有 Vulkan 管线对象，也没有渲染通道。顶点、成对的外壳与域、可选的几何与可选的像素一至五段由 PanVK 的内部编译入口一起链接，缺席的段不编。几何段存在时前端只交各段的 SPIR-V，几何段由 PanVK 降成计算作业；内部设备的图形能力 `geometry_shader` 为假时带几何段的管线被拒绝，`tessellation_shader` 为假时带外壳与域段的管线同样被拒绝（外壳与域两段的判定见[外壳与域着色器](../../gs-tess-so/tessellation/README.md)）。三种状态、输入布局与各份变体键在创建时译成 Vulkan 的普通结构，编译结果与这些结构按值存在运行时给的私有内存里。运行时在管线状态建成之后立即销毁着色器对象与三种状态对象，因此对象不引用它们的内存，也不引用运行时的代码缓冲。

三个入口与计算管线状态共用：只有计算着色器时走[计算管线](../../shaders/compute-pso/README.md)（`D12-DXIL-CPSO`）的计算路径，行为不变；只有顶点着色器时走本模块的图形路径；两者都有或都没有时回 `E_INVALIDARG` 并写原因。销毁入口按对象头里的建成标记选路径。

## 职责

- 负责：`pfnCalcPrivatePipelineStateSize` 与 `pfnCreatePipelineState` 先分路再校验。分路看 `hComputeShader`、`hVertexShader` 与 `hMeshShader` 是否为空：有网格段与有顶点段一样进图形路径，只有放大段返回 `E_INVALIDARG`。图形路径的私有内存是 `d3d12_pipeline_gfx_private_size()`，与参数无关。
- 负责：图形路径的校验与拒绝。库引用返回 `E_NOTIMPL`；视图实例化按规则头判定，个数大于 4 或位置数组为空返回 `E_INVALIDARG`，多视图表达不了的形态返回 `E_NOTIMPL`；网格与放大两段按网格管线收下，判定见[网格与放大着色器](../../advanced/mesh-shaders/README.md)；补丁拓扑类型没有外壳与域段、也没有几何段与流输出时返回 `E_INVALIDARG`；带几何段而内部设备没有启用 `geometryShader`、带外壳与域段而内部设备没有启用 `tessellationShader` 时同样返回 `E_NOTIMPL` 并写原因；外壳与域两段的成对、拓扑类型、两段一致与几何段输入的判定见[外壳与域着色器](../../gs-tess-so/tessellation/README.md)，不一致时返回 `E_INVALIDARG`；节点掩码、标志位、根签名、各段着色器对象的种类与根签名、三种状态对象、输入布局、渲染目标与深度格式、采样描述、渲染目标个数、条带切断值返回 `E_INVALIDARG`。条件、返回码与原因键见 [reference.md](reference.md) 的拒绝表。
- 负责：调用[阶段链接与插值](../../gfx-shaders/linkage/README.md)（`D12-GSH-LINK`）的 `d3d12_shader_link_gfx_stages` 算两至五份变体键（带细分段时另有外壳键、域键与补丁常量表），把顶点输出对几何输入、几何输出对像素输入按寄存器与掩码对上位置号，并把元素表填进顶点键的输入表。点拓扑进各份键，因为 D3D 没有点大小，点图元要写点大小。
- 负责：调用混合、光栅化与深度模板三个翻译入口（[混合](../blend/README.md)、[光栅化](../rasterizer/README.md)、[深度模板](../depth-stencil/README.md)），把三种状态对象的描述副本翻成 Vulkan 状态；调用[输入布局与顶点输入](../../gfx-shaders/input-layout/README.md)（`D12-GSH-INPUT`）把元素表加顶点输入签名翻成 Vulkan 顶点输入。
- 负责：调用[图形阶段编译](../../gfx-shaders/stage-compile/README.md)（`D12-GSH-COMP`）的翻译入口把各段各译一份 SPIR-V（外壳段翻完取补丁位置偏移交给域段），再调设备后端表的 `gfx_shader_compile` 把给出的各段一起编译并链接（顶点管线至多五段，网格管线为任务、网格与像素三段）。缺席段的码流、大小与入口名传空，只编给出的段。
- 负责：对象内容与所有权。对象只存各段编译结果的不透明指针、翻出的三组 Vulkan 状态、顶点输入的三组数组、渲染目标与深度格式、采样与掩码、拓扑类型、条带切断值、标志位、节点掩码与一份摘要；摘要里有顶点、几何、外壳、域、网格与放大段的程序版本、哈希与键摘要；不存着色器对象、状态对象、元素布局或运行时代码的指针。
- 负责：建成行与销毁。建成行写出顶点与像素段的程序版本与代码字节数（网格管线写网格与放大段）、几何段与外壳、域两段的程序散列、带细分段时的 `tess=` 一段、顶点与像素两份位置号表的条数、三种状态的摘要、写内存的三位、片元段的五项、渲染目标、深度格式、采样、拓扑与顶点输入；销毁时各段一起交回后端表的 `gfx_shader_destroy`，存活管线状态数减一。
- 负责：像素键的两个输出选项按混合状态与 `SampleDesc.Count` 填；编译结果交回的片元段五项写进对象与建成行；像素段写模板参考值而 1004 的 `ShaderSpecifiedStencilRef` 报假时回 `E_NOTIMPL` 并写原因，写深度而管线没有深度格式时照建；顶点段写内存而内部设备没有启用 `vertexPipelineStoresAndAtomics` 时回 `E_NOTIMPL` 并写原因。规则见 [design.md](design.md) 的"像素输出选项与片元段摘要"与[所有阶段的 UAV 的设计](../uav-all-stages/design.md)。
- 负责：收下流输出。带流输出声明的程序由[流输出](../../gs-tess-so/stream-output/README.md)（`D12-GTS-SO`）的入口建成；本模块在顶点、几何、域三个句柄里定源阶段与取字节码的句柄，按内部设备的变换反馈能力校验声明并计算流输出表，交给编译；`RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM` 时去掉片元段、置光栅化丢弃，为 1～3 时把流号交光栅化状态。带流输出的管线状态不查、不存运行时着色器缓存，管线库按条目换用。建成行另写 `so=`、`items=`、`strides=`、`rasterized=` 与 `carrier=`。
- 不负责：计算路径的行为、着色器对象与三种状态对象的建立、各份变体键的内容、各状态的字段映射。归 [计算管线](../../shaders/compute-pso/README.md)、[图形阶段编译](../../gfx-shaders/stage-compile/README.md)、[状态对象](../state-objects/README.md)与上面三个翻译模块。
- 不负责：图形绘制与命令列表的状态。本模块只建管线状态，不画；动态深度偏移与动态裁剪值的取值归 `D12-DRAW`。
- 不负责：渲染目标与渲染通道的建立、管线库与缓存的管线状态。归 `D12-RT` 与 `D12-CACH`；库引用非空时本模块拒绝。

步骤与理由见 [design.md](design.md)。入口、字段对照、拒绝表、日志行与两条编译路径见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline.c` | 三个设备核心表项、分路 `pipeline_route`、计算路径的实现、销毁按标记选路径 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c`、`src/panfrost/d3d12/d3d12_pipeline_gfx_check.c`、`src/panfrost/d3d12/d3d12_pipeline_gfx_priv.h` | 图形路径的校验与格式/采样判定（`d3d12_pipeline_gfx_check.c`）、共用私有内联 `gfx_caps_read`（`d3d12_pipeline_gfx_priv.h`）、两级细分判定、阶段链接与变体键接线、三种状态与顶点输入的翻译、一至五段翻译与一次编译、对象组装、建成行与销毁（`d3d12_pipeline_gfx.c`） |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.h` | 图形对象与摘要结构的声明、校验与创建入口、两个编译结果的查询函数、几何段查询函数与流输出摘要 |
| mesa 的 `src/panfrost/d3d12/d3d12_so_rules.h` | 流输出的声明校验、流输出表与三个句柄的路由（只读使用） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_link.c`、`.h` | 两至五份变体键与位置号表 `d3d12_shader_link_gfx_stages`（只读使用） |
| mesa 的 `src/panfrost/d3d12/d3d12_element_layout.h` | 顶点键输入表的填充 `d3d12_element_layout_vertex_key_inputs`（只读使用） |
| mesa 的 `src/panfrost/d3d12/d3d12_blend_vk.c`、`d3d12_rasterizer_vk.c`、`d3d12_depth_stencil_vk.c` | 三种状态的翻译入口（只读使用） |
| mesa 的 `src/panfrost/d3d12/d3d12_vertex_input_vk.c` | 顶点输入的翻译入口（只读使用） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | 图形阶段的翻译 `d3d12_shader_dxil_translate_gfx`（只读使用） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_panvk.c` | 后端表的两个图形入口 `d3d12_panvk_gfx_shader_compile`、`d3d12_panvk_gfx_shader_destroy` |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_backend.h`、`d3d12_device.h` | 后端表 shader 子表的两个图形入口（前者）与编译结果结构 `d3d12_device_gfx_shader_info`（后者） |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | 三个入口已换实现（与计算路径同一组） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_pipeline_gfx_test.c` | 本模块的单测 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_fake_backend.c`、`d3d12_fake_backend_shader.c`、`d3d12_fake_backend.h` | 假后端的图形编译与销毁入口、失败注入与调用记录（实现已拆到 `d3d12_fake_backend_shader.c`，原型留在总头 `d3d12_fake_backend.h`） |
| mesa 的 `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | 源文件登记（父级 `meson.build`）与单测登记（`tests/meson.build`） |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `gfx_caps` |

## 本目录的文件

- [design.md](design.md)：三个入口的分路、图形路径的校验次序与理由、两至五份变体键、组装五步、几何段与外壳域两段的检查、像素输出选项与片元段摘要、对象内容与所有权、失败收尾与销毁次序、计数。
- [reference.md](reference.md)：DDI 对照、分路表、私有内存、校验与拒绝表、DDI 字段到 Vulkan 状态的对照、两条编译路径、建成行、日志行、参数行与计数。
- [testing.md](testing.md)：用例的输入出处与核对、设备与假后端、改动的编译单元与验证记录。
- [troubleshooting.md](troubleshooting.md)：已知故障的现象、原因与处理。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）
被依赖：[缓存与管线库](../../cache/README.md)（`D12-CACH`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 分路 | 按参数结构的两个着色器句柄选计算路径或图形路径。两者都有或都没有时拒绝 |
| 图形对象 | 运行时给的私有内存里的一个对象：对象头（建成标记、设备指针、各段编译结果指针）与一份定长摘要 |
| 变体键 | 一份着色器的编译输入摘要：阶段、是否点拓扑、输入输出的位置号表（外壳与域另带补丁常量表）。两至五份键的字节摘要进对象，整份键不进 |
| 位置号表 | 阶段链接给出的顶点输入与输出、外壳与域的控制点与补丁常量、几何的输入与输出、像素输入的位置号。各段翻译按它排 Vulkan 的变量位置 |
| 内部编译 | PanVK 在不建 `VkPipeline` 与渲染通道的前提下把一至五段 SPIR-V 编成 Mali 二进制并链接；几何段降成计算作业 |
| 各段编译结果 | 顶点、外壳、域、几何与片元各一个 PanVK 着色器对象（缺席的段为空），持有内部逻辑设备上的 GPU 内存。前端只存不透明指针，拆管线状态时一起交回 |
