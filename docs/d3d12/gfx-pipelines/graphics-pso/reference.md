# 图形 PSO 组装的接口

上级：[图形 PSO 组装](README.md)。步骤与理由见 [design.md](design.md)。

三个入口与计算管线状态共用，声明在 mesa 的 `src/panfrost/d3d12/d3d12_pipeline.h`，分路与计算路径在 `d3d12_pipeline.c`，图形路径在 `d3d12_pipeline_gfx.c`（校验与格式/采样判定已拆到 `d3d12_pipeline_gfx_check.c`）。两个入口的图形部分由 `d3d12_pipeline_gfx.h` 声明，按区填表在 `d3d12_pipeline_area.c`。

## 对照 DDI

三个入口的类型与原型一一对应，口径是 0099 版。参数结构是 `D3D12DDIARG_CREATE_PIPELINE_STATE_0099`，字段依次为 `hComputeShader`、`hVertexShader`、`hPixelShader`、`hDomainShader`、`hHullShader`、`hGeometryShader`、`hRootSignature`、`hBlendState`、`SampleMask`、`hRasterizerState`、`hDepthStencilState`、`hElementLayout`、`IBStripCutValue`、`PrimitiveTopologyType`、`NumRenderTargets`、`RTVFormats[8]`、`DSVFormat`、`SampleDesc`、`NodeMask`、`LibraryReference`、`ViewInstancingDesc`、`hMeshShader`、`hAmplificationShader`、`Flags` [SDK: um/d3d12umddi.h:11952-11978]。

| 设备核心表项 | 原型 | 实现 |
|---|---|---|
| `pfnCalcPrivatePipelineStateSize` | `SIZE_T (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_PIPELINE_STATE_0099*)` [SDK: um/d3d12umddi.h:11981] | `d3d12_pipeline_calc_private_size` |
| `pfnCreatePipelineState` | `HRESULT (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_PIPELINE_STATE_0099*, D3D12DDI_HPIPELINESTATE, D3D12DDI_HRTPIPELINESTATE)` [SDK: um/d3d12umddi.h:11980] | `d3d12_pipeline_create` |
| `pfnDestroyPipelineState` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, D3D12DDI_HPIPELINESTATE)` [SDK: um/d3d12umddi.h:2267] | `d3d12_pipeline_destroy` |
| `pfnRetrieveShaderComment`（设备核心表第 83 项） | `HRESULT (APIENTRY *)(D3D12DDI_HDEVICE, D3D12DDI_HPIPELINESTATE, WCHAR *, SIZE_T *)` [SDK: um/d3d12umddi.h:2726-2727] | `d3d12_shader_comment_retrieve`；交出管线状态各段的散列、可执行文件统计与反汇编，见[抓帧与回放的参考](../../integration/capture-replay/reference.md) |

图形路径用到的枚举与取值：

| 枚举 | 取值 | 依据 |
|---|---|---|
| `D3D12DDI_PRIMITIVE_TOPOLOGY_TYPE` | 0 未指定、1 点、2 线、3 三角形、4 补片 | [SDK: um/d3d12umddi.h:2224-2231] |
| `D3D12DDI_INDEX_BUFFER_STRIP_CUT_VALUE` | 0 关、1 `0xffff`、2 `0xffffffff` | [SDK: um/d3d12umddi.h:2233-2238] |
| `D3D12DDI_PIPELINE_STATE_FLAGS` | 0 无、`0x4` 动态深度偏移、`0x8` 动态索引缓冲裁剪值 | [SDK: um/d3d12umddi.h:11922-11924] |
| `D3D12DDI_FILL_MODE` | 2 线框、3 实心 | [SDK: um/d3d12umddi.h:753-758] |
| `D3D12DDI_CULL_MODE` | 1 不剔除、2 剔正面、3 剔背面 | [SDK: um/d3d12umddi.h:761-767] |

后两个枚举由[光栅化](../rasterizer/reference.md)翻译。`LibraryReference` 是 `D3D12DDI_LIBRARY_REFERENCE_0010`（`hLibrary` 与 `PipelineIndex`）。`ViewInstancingDesc` 是 `D3D12DDI_VIEW_INSTANCING_DESC`（三项：实例数、位置数组与标志）[SDK: um/d3d12umddi.h:6269-6274]。

- 第 83 项不是建拆入口：它读建成的管线状态，取各段的散列与统计，按两次调用约定交出文本；段表由本模块从对象摘要与各段查询填好，文本格式与开关见[抓帧与回放的参考](../../integration/capture-replay/reference.md)。

## 分路

| `hComputeShader` | `hVertexShader` | 路径 | `pfnCalcPrivatePipelineStateSize` 的返回 |
|---|---|---|---|
| 非空 | 空 | 计算 | `d3d12_pipeline_private_size()` |
| 空 | 非空 | 图形 | `d3d12_pipeline_gfx_private_size()` |
| 非空 | 非空 | 拒绝 `E_INVALIDARG` | 0 |
| 空 | 空 | 拒绝 `E_INVALIDARG` | 0 |

原因键是 `shader route`。计算路径的拒绝见[计算管线的参考](../../shaders/compute-pso/reference.md)。

## 私有内存

`d3d12_pipeline_gfx_private_size()` 返回 `sizeof(struct d3d12_pipeline_gfx)`：对象头（建成标记、设备指针与各段编译结果指针）与一份定长摘要。摘要里按值放三组 Vulkan 状态与顶点输入的三组数组（绑定、属性各 32 项，divisor 32 项，渲染目标格式 8 项），两至五份变体键只放摘要不放整份键，因此大小与参数无关，两个入口不需要翻译或编译就能返回。图形对象比计算对象大，计算对象只有指针与定长摘要。

校验拒绝时回 0，运行时不分配私有内存，随后的创建入口用同一份判断拒绝并回同一个码。

## 校验与拒绝

`d3d12_pipeline_gfx_check` 供两个入口共用，条件与返回码如下。原因串第一次写全文，之后按原因键计数。

| 条件 | 回给运行时的码 | 原因键 |
|---|---|---|
| `pArgs` 为空 | `E_INVALIDARG` | `arguments` |
| `LibraryReference.hLibrary` 非空 | `E_NOTIMPL` | `pipeline library` |
| `NodeMask` 不是 0 或 1 | `E_INVALIDARG` | `node mask` |
| `Flags` 有 `0x4`、`0x8` 之外的位 | `E_INVALIDARG` | `pipeline flags` |
| 有放大段而没有网格段 | `E_INVALIDARG` | `graphics stages`、`mesh pipeline` |
| 网格段与顶点、外壳、域或几何段同用 | `E_INVALIDARG` | `graphics stages` |
| 网格段与带流输出声明的句柄同用 | `E_INVALIDARG` | `graphics stages` |
| 网格句柄的种类不是 13、放大句柄的种类不是 14 | `E_INVALIDARG` | `mesh shader object`、`amplification shader object` |
| 外壳与域两段不成对（只有一段） | `E_INVALIDARG` | `tess stages` |
| 有外壳与域段而 `PrimitiveTopologyType` 不是补片（4） | `E_INVALIDARG` | `tess stages` |
| `PrimitiveTopologyType` 是补片而没有外壳与域段 | `E_NOTIMPL` | `tess stages` |
| 外壳或域着色器句柄非空但不能取出对象 | `E_INVALIDARG` | `hull shader object`、`domain shader object` |
| 外壳着色器对象的种类不是 3、域着色器对象的种类不是 4 | `E_INVALIDARG` | `hull shader object`、`domain shader object` |
| 几何着色器句柄非空但不能取出对象 | `E_INVALIDARG` | `geometry shader object` |
| 几何着色器对象的种类不是 2 | `E_INVALIDARG` | `geometry shader object` |
| `ViewInstancingDesc.ViewInstanceCount` 大于 4，或个数非 0 而位置数组为空 | `E_INVALIDARG` | `view instancing` |
| `ViewInstancingDesc.ViewInstanceCount` 非 0，而多视图表达不了的形态（未启用 `multiview`、带几何或细分段而 PanVK 不报相应的多视图特性、层号重复或不小于 8、视口表非 0 而写不出视口号） | `E_NOTIMPL` | `view instancing` |
| `hRootSignature` 为空 | `E_INVALIDARG` | `root signature` |
| `PrimitiveTopologyType` 在五个取值之外 | `E_INVALIDARG` | `topology type` |
| `IBStripCutValue` 越过三个取值 | `E_INVALIDARG` | `strip cut` |
| `NumRenderTargets` 越过 8 | `E_INVALIDARG` | `render targets` |
| 顶点着色器句柄不是建成的对象 | `E_INVALIDARG` | `vertex shader object` |
| 顶点着色器对象的种类不是 1 | `E_INVALIDARG` | `vertex shader object` |
| 像素着色器句柄非空但不能取出对象 | `E_INVALIDARG` | `pixel shader object` |
| 像素着色器对象的种类不是 0 | `E_INVALIDARG` | `pixel shader object` |
| 各段着色器与 `hRootSignature` 的根签名不是同一个 | `E_INVALIDARG` | `root signature mismatch` |
| 混合、光栅化、深度模板任一不是建成的对象 | `E_INVALIDARG` | `blend state object`、`rasterizer state object`、`depth stencil state object` |
| 输入布局句柄非空但不是建成的对象 | `E_INVALIDARG` | `element layout object` |
| 四种对象任一的 `LibraryReference.hLibrary` 非空 | `E_NOTIMPL` | `state object library` |
| 渲染目标格式不在格式表内 | `E_INVALIDARG` | `render target format` |
| 深度格式不在格式表内 | `E_INVALIDARG` | `depth format` |
| `SampleDesc.Count`（取 0 时按 1）不是 1、2、4、8、16，或有附件的格式在这一采样数下没有质量档 | `E_NOTIMPL` | `sample description` |

不拒绝的情形：`UNKNOWN` 与在表内而不能作附件的渲染目标格式当空附件；不能作深度模板目标的深度格式按没有深度附件；`SampleDesc.Quality` 不校验。这三种都写一行说明（原因键 `null attachment`、`sample quality`），管线状态照建。

分路（`d3d12_pipeline_route`）：计算与顶点着色器都有、或都没有也没有网格与放大着色器时回 `E_INVALIDARG`；有网格段时进图形路径（网格管线），只有放大段时回 `E_INVALIDARG`；计算与网格或放大都给时交计算路径的检查拒绝。

分路失败发生在上述判断之前。创建设置阶段另有几类失败：几何段非空而内部设备的图形能力 `geometry_shader` 为假（`E_NOTIMPL`，原因键 `geometry unsupported`）、外壳与域两段存在而 `tessellation_shader` 为假（`E_NOTIMPL`，原因键 `tessellation unsupported`）、翻译之后两段细分信息不一致或几何段输入不相容（`E_INVALIDARG`，原因键 `tess stages incompatible`）、有网格段、有外壳与域段、有流输出、有视图实例化或深度范围测试补空片元段时不进运行时着色器缓存（各写一次说明行；管线库另按段存与换用）、阶段链接失败（签名元数据取不到时 `E_NOTIMPL`，其余 `E_INVALIDARG`）、取内部设备的图形能力失败（后端表没有 `gfx_caps` 一项或逻辑设备不在，`E_FAIL`）、三种状态或顶点输入的翻译失败（`unsupported` 为真时 `E_NOTIMPL`，例如线框缺 `fillModeNonSolid`、逻辑运算缺 `logicOp`；其余 `E_INVALIDARG`）、各段翻译失败（本段不做的写法 `E_NOTIMPL`，其余 `E_INVALIDARG`）。编译失败时内存不足返回 `E_OUTOFMEMORY`，其余返回 `E_FAIL`；设备没有图形编译入口返回 `E_FAIL`。

编译成功之后、写对象之前还有两项：像素段写模板参考值（`compiled.fragment_writes_stencil` 为真）而 1004 的 `ShaderSpecifiedStencilRef` 报假时返回 `E_NOTIMPL`，各段编译结果一起交回后端表的 `gfx_shader_destroy` 后返回，设备上不留半个对象；顶点段写内存（`compiled.vertex_writes_memory` 为真）而内部设备没有启用 `vertexPipelineStoresAndAtomics`（`compiled.vertex_stores_and_atomics` 为假）时同样返回 `E_NOTIMPL` 并一起交回。1004 报真时仍然建成；像素段写深度而 `DSVFormat` 是 `DXGI_FORMAT_UNKNOWN` 时照建，不拒绝；像素段写内存不因顶点阶段这一项拒绝。规则见 [design.md](design.md) 的"像素输出选项与片元段摘要"与[所有阶段的 UAV 的设计](../uav-all-stages/design.md)。

## DDI 字段到 Vulkan 状态的对照

图形路径把参数结构与三种状态对象的描述翻成可交给绘制的普通结构，不建 Vulkan 对象。换算分两处：前端翻状态与顶点输入，后端在编译入口里翻格式与拓扑。

| DDI 字段 | 翻成 | 做在哪 |
|---|---|---|
| `hBlendState` 的描述 | `d3d12_vk_color_blend_state`：8 个附件的因子、运算与写掩码，共用混合与独立混合，逻辑运算，双源混合，`AlphaToCoverageEnable` | 前端，[混合](../blend/reference.md) |
| `hRasterizerState` 的描述 + `DSVFormat` | `d3d12_vk_raster_state`：填充与剔除、正面朝向、深度偏移与按深度格式换算的单位、深度裁剪、线光栅化、强制采样数 | 前端，[光栅化](../rasterizer/reference.md) |
| `hDepthStencilState` 的描述 | `d3d12_vk_depth_stencil_state`：深度测试与写入、比较函数、正反面模板、深度范围测试 | 前端，[深度模板](../depth-stencil/reference.md) |
| `hElementLayout` + 顶点输入签名 + 顶点键 | `d3d12_vk_vertex_input`：绑定、属性与 divisor 三组数组，读 0 的输入条数 | 前端，[输入布局与顶点输入](../../gfx-shaders/input-layout/reference.md) |
| `hVertexShader`、`hHullShader`、`hDomainShader`、`hGeometryShader`、`hPixelShader` 的代码副本 | 各段的 SPIR-V 与位置号表（外壳段翻完取补丁位置偏移交给域段） | 前端，[图形阶段编译](../../gfx-shaders/stage-compile/reference.md) |
| `hRootSignature` | 推常量双字数；根签名布局四项进摘要 | 前端，[描述符与根签名](../../binding/root-signature/README.md) |
| `PrimitiveTopologyType` | `VkPrimitiveTopology` | 后端 `d3d12_panvk_gfx_topology`，编进编译入口 |
| `RTVFormats[0..NumRenderTargets-1]` | `VkFormat` 数组；空附件为 `VK_FORMAT_UNDEFINED` | 前端 `d3d12_format_rtv_pipe` 换成 pipe 格式，后端 `d3d12_panvk_rtv_vk_format` 换成 VkFormat |
| `SampleDesc.Count` | `VkSampleCountFlagBits` | 后端 `d3d12_panvk_sample_count`；对象里存原值 |
| `DSVFormat` | 深度附件的 `VkFormat`（绘制时用）；深度、模板两个面；深度偏移单位 | 前端 `d3d12_format_dsv` 一处换算，后端 `d3d12_panvk_vk_format` 换成 VkFormat；对象里存原值 |
| `SampleMask` | 原值 | 对象里存，绘制与命令列表用 |
| `IBStripCutValue` | 原值 | 对象里存，绘制时用 |
| `Flags` | 原值 | 对象里存；两位动态状态的取值由命令列表给出 |
| `LibraryReference`、`ViewInstancingDesc`、`NumRenderTargets` 的上限、各段格式 | 只参与校验 | 本模块 |

`AlphaToCoverageEnable` 取自混合描述，交给编译入口，因为它影响多重采样的编译。`DSVFormat` 不进编译入口：各段编译只按渲染目标格式与采样数决定结果，深度附件在绘制时绑定。

## 两条编译路径

三个入口的后端调用按路径分两种：

| 项 | 计算路径 | 图形路径 |
|---|---|---|
| 翻译 | `d3d12_shader_dxil_translate`，一份 SPIR-V | `d3d12_shader_dxil_translate_gfx`，各段一份：顶点必有，几何与像素只在有对应着色器时翻译 |
| 编译入口 | 后端表 `shader_compile` | 后端表 `gfx_shader_compile` |
| 交给编译的码流 | 一份，入口名 `main` | 一至五份，入口名都是 `main`；缺席段的码流、大小与入口名三项为空（外壳与域成对） |
| 编译所需状态 | 推常量字节数、四套内部绑定布局 | 推常量字节数、拓扑类型、渲染目标格式、采样数、alpha 转覆盖、填充模式是否线框 |
| PanVK 一侧 | `d3d12_panvk_shader_compile` | `d3d12_panvk_gfx_shader_compile` |
| 交回的摘要 | `d3d12_device_shader_info`：二进制、工作组、共享内存 | `d3d12_device_gfx_shader_info`：顶点与片元段的二进制与共享内存、是否有片元段、顶点段是否写点大小、两个阶段是否写内存、顶点段是否多编了软件变体、编译所用设备的 `vertexPipelineStoresAndAtomics`、片元段五项（写深度、写模板、写覆盖、按采样执行、提前深度测试）。这个结构没有几何段字段；几何段的有无记在图形管线状态的摘要 `d3d12_pipeline_gfx_info` 的 `has_geometry`，按参数 `hGeometryShader` 是否为空置位 |
| 编译结果 | 一个 PanVK 着色器对象 | 各段一个，没有的段为空 |
| 销毁 | 后端表 `shader_destroy` | 后端表 `gfx_shader_destroy`，各段一起交回 |

两条路径的入口名都是 SPIR-V 码流里的 `main`（`D3D12_SHADER_DXIL_SPIRV_ENTRY_POINT`），编译器按它在码流里查找入口。图形路径的 PanVK 入口另核对每一份给出的码流里确有这个入口，并核对各段链接所需的输入，失败写原因并返回 `E_FAIL`。

## 建成行

```
pfnCreatePipelineState: pipeline state <地址> created: graphics vs_6_0 (0x<程序版本>) <字节数> bytes, <ps_6_0 (0x<程序版本>) <字节数> bytes 或 no pixel shader>, gs=<32 位十六进制 或 none>, position table vs in=<条数> out=<条数> ps in=<条数> out=<条数> linked=<条数> unwritten=<条数>, blend logic=<0 或 1>/<运算> a2c=<0 或 1> independent=<0 或 1> dual=<0 或 1> rt0-blend=<0 或 1> mask=0x<掩码>, raster fill=<填充>/cull=0x<剔除> front=<cw 或 ccw> bias=<常数>/<限幅>/<斜率> line=<方式> forced-samples=<采样数>, depth test=<0 或 1> write=<0 或 1> compare=<比较函数> bounds=<0 或 1> stencil test=<0 或 1> front=<比较函数>/mask 0x<写掩码> back=<比较函数>/mask 0x<写掩码>, uav vertex=<0 或 1> sw-variant=<0 或 1> fragment=<0 或 1>, fragment depth=<0 或 1> stencil=<0 或 1> coverage=<0 或 1> per-sample=<0 或 1> early-depth=<0 或 1>, render targets <个数>: <格式… 或 none>, depth <格式 或 none>, samples <采样数>/<质量> mask 0x<掩码>, topology <点/线/三角形…>, strip cut <值>, vertex input <绑定数> bindings <属性数> attributes <除数项数> divisors zero-filled=<条数>, shared <顶点段>/<片元段> bytes, push <双字数> dwords, translate <微秒> us, compile <微秒> us
```

- 出现条件：本进程前 8 个图形管线状态写关键行；之后详细开关打开时写详细行（级别 `V`，文字不变），关闭时只计数。累计到 16、32、64……个时写一行计数行 `pfnCreatePipelineState:graphics pso x<次数> so far, only the first 8 are written as key lines (the verbose switch writes each one)`，汇总里的 `pfnCreatePipelineState:graphics pso x<次数>` 给总数（`d3d12_log_first_n`，见[日志的参考](../../loading/logging/reference.md)）。原因：游戏一局建几百个图形管线状态，文明 6 一局 288 行占满 1 MiB 日志的四分之一。视图实例化的逐视图行不随建成行降级，每个对象都写。
- 顶点与像素段的字节数是着色器对象的代码副本字节数，不是编译结果的二进制字节数。没有像素着色器时写 `no pixel shader`。几何段只写程序散列，不写字节数。
- `gs=` 写几何着色器对象的 `ShaderCodeHash`（32 位小写十六进制），没有几何段时写 `none`；它与拒绝行里的 `geometry shader hash` 是同一份。
- `so=` 一段排在 `tess=` 之后，写源阶段（`vs`、`gs`、`ds` 或 `none`）、流输出表的项数、四个步长、送光栅化的流号（不光栅化写 `none`）与带流输出的对象所在的句柄（`vs`、`gs`、`ds` 或 `none`）。没有流输出时写 `so=none items=0 strides=0,0,0,0 rasterized=none carrier=none`。`carrier` 供上板确认运行时把"有流输出而没有几何着色器"的程序放在哪个句柄，见[流输出的平台规则](../../gs-tess-so/stream-output/platform.md)。
- `position table` 只含顶点与像素两份键的输入输出条数与阶段链接的各项（`linked`/`unwritten`），几何键的条数不进建成行。
- `blend`、`raster` 与 `depth` 三段的取值是翻出的 Vulkan 状态与原描述摘要。`raster` 的 `fill` 与 `cull` 记的是 D3D 的 `D3D12DDI_FILL_MODE` 与 `D3D12DDI_CULL_MODE` 取值（缺省是 `fill=3`、`cull=0x3`），不是 Vulkan 的位标志；`front` 取翻出的正面朝向。
- 渲染目标写 DXGI 格式的原值，未用到时不写；深度为空时写 `depth none`。
- 编译结果的二进制与共享内存字节数、顶点段是否写点大小只进摘要，由查询函数给出，不写进建成行。写内存的三位（顶点段写内存、顶点段的软件变体、片元段写内存）同时进建成行与摘要；设备特性一位只用来判定，判定通过的管线建成时它必然为真，不进建成行。片元段的五项同时进建成行与摘要：写深度、写模板、写覆盖、按采样执行、提前深度测试，没有像素着色器时五项全为 0。
- `dual=<0 或 1>` 是混合状态目标 0 是否用双源混合因子，它同时进像素键的 `dual_source_blending`；采样数另在 `samples` 一栏写 `SampleDesc.Count` 的原值，并进像素键的 `sample_count`。

详细开关打开时，建成行之后另写一行混合附件的详细行（建成行装不下这些字段）：

```
pfnCreatePipelineState: pipeline state <地址> blend attachments (Vulkan values, <independent 或 all 8 equal to RT[0]>): RT[0] blend=<0 或 1> color=<源因子>/<目的因子>/op<运算> alpha=<源因子>/<目的因子>/op<运算> mask=0x<写掩码>, RT[1] …
```

- 独立混合时写八个附件，否则只写 `RT[0]`（八个附件相同）。
- 因子与运算写 Vulkan 的数值（`VkBlendFactor`、`VkBlendOp`），映射见[混合与逻辑运算](../blend/reference.md)的映射表。例：颜色 `SRC_ALPHA_SAT` / `ONE` / `MIN`、alpha `INV_SRC_ALPHA` / `SRC_ALPHA` / `ADD` 写成 `color=14/1/op3 alpha=7/6/op0`。

## 日志行

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: <原因>, device <设备>, hVertexShader=<句柄>, hPixelShader=<句柄>, hRootSignature=<句柄>, return 0x<码>; nothing is translated and no count changes` | 校验拒绝 | 每类原因第一次 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: <原因>, device <设备>, vertex hash <哈希>, pixel hash <哈希>, return 0x<码>; nothing is translated and no count changes` | 阶段链接拒绝 | 每类原因第一次 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: hGeometryShader=<句柄> (geometry shader hash <32 位十六进制>) is set but the internal device reports geometryShader=FALSE in gfx_caps, E_NOTIMPL (0x80004001) returned to the runtime; nothing is translated` | 有几何段而内部设备没有启用 `geometryShader` | 第一次 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: stream output in the vertex, geometry and domain handles (<p>, <p>, <p>) of kinds <u>, <u> and <u>: <原因>` | 流输出所在的句柄与种类不相容 | 每类原因第一次 |
| `pfnCreatePipelineState: pipeline state <地址>: stream output entry <条目号> <字段>=<取值>: <原因短语> (declarations <条数>, strides <条数>, buffer end offsets <a>/<b>/<c>/<d>, stage <源阶段>, carrier <句柄>), <E_INVALIDARG 或 E_NOTIMPL> (0x<码>) returned to the runtime; nothing is translated` | 流输出声明不合格或设备能力不足 | 每份声明第一次 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: <状态> translate failed: <原因>, return 0x<码>` | 混合、光栅化、深度模板或顶点输入翻译拒绝 | 每类原因第一次 |
| `pfnCreatePipelineState: translate failed: <原因>, pipeline state <地址>, <vertex、geometry 或 pixel> shader, hash <哈希>, E_INVALIDARG (0x80070057) returned to the runtime` | 着色器代码副本读不出程序 | 第一次 |
| `pfnCreatePipelineState: translate failed: <原因>, pipeline state <地址>, <vertex、geometry 或 pixel> shader, hash <哈希>, <E_NOTIMPL 或 E_INVALIDARG> (0x<码>) returned to the runtime` | 图形阶段翻译失败 | 每类原因第一次 |
| `pfnCreatePipelineState: device <设备> has no graphics shader compiler (backend is <指针>), graphics pipeline state <地址>, vertex SPIR-V <字节数> bytes, geometry SPIR-V <字节数> bytes, pixel SPIR-V <字节数> bytes, E_FAIL (0x80004005) returned to the runtime` | 设备没有图形编译入口 | 第一次 |
| `pfnCreatePipelineState: graphics compile failed: the shader compiler returned 0x<码>, pipeline state <地址>, vertex hash <哈希>, geometry hash <哈希 或 (none)>, pixel hash <哈希 或 (none)>, SPIR-V <顶点>+<几何>+<片元> bytes, push <双字数> dwords, compile <微秒> us, return <E_OUTOFMEMORY 或 E_FAIL> (0x<码>)` | 各段编译失败 | 每类返回码第一次 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: pixel shader hash <哈希> writes SV_StencilRef (fragment_writes_stencil=1) but capability 1004 ShaderSpecifiedStencilRef=FALSE, E_NOTIMPL (0x80004001) returned to the runtime` | 像素段写模板参考值而 1004 报假 | 每类原因第一次 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: vertex shader hash <哈希> writes memory (vertex_writes_memory=1) but the internal device does not enable feature vertexPipelineStoresAndAtomics (reported value FALSE by the physical device), E_NOTIMPL (0x80004001) returned to the runtime` | 顶点段写内存而内部设备没有启用 `vertexPipelineStoresAndAtomics` | 每类原因第一次 |
| `pfnCreatePipelineState: pipeline state <地址> rejected: <原因>, device <设备>, hComputeShader=<句柄>, hVertexShader=<句柄>, return 0x<码>; nothing is translated and no count changes` | 分路拒绝 | 每类原因第一次 |
| `pfnCreatePipelineState: graphics pipeline state <地址> Flags=0x<值> (dynamic depth bias 0x4, dynamic index buffer strip cut 0x8), the bits are recorded in the pipeline state; the values themselves come from the command list` | 图形 `Flags` 的两位 | 第一次非零 |
| `pfnCreatePipelineState: graphics pipeline state <地址>: shader Flags=0x<值>/0x<值> (known flags are 0x1 shader tracing and 0x2 disable optimization), the flags are recorded and ignored` | 顶点段或像素段着色器对象的 `Flags` | 第一次非零 |
| `pfnCalcPrivatePipelineStateSize: the arguments are rejected (<原因>), return 0 as the private size; pfnCreatePipelineState rejects the same call and returns 0x<码>` | 大小入口拒绝 | 每类原因第一次 |
| `pfnDestroyPipelineState: graphics pipeline state <地址> cannot release the compiled shaders <指针>/<指针>/<指针>: the backend of device <设备> has no graphics shader destroy entry, the GPU memory stays allocated` | 后端没有图形销毁入口 | 第一次 |
| `pfnDestroyPipelineState: pipeline state <地址> has no created marker (magic=0x<值>), the creation did not succeed and nothing is released` | 销毁未建成的对象 | 第一次 |

绘制时的格式比对由绘制入口写（`d3d12_cmd_draw.c`），按本模块摘要里应用声明的格式（`declared_render_target_formats`）：

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `<入口>: command list <指针>: render target slot <槽号> has format <绑定的格式> but pipeline state <指针> declares format <声明的格式>, the contents are undefined (D3D12 leaves this combination undefined)` | 有像素着色器的管线状态，绑定的渲染目标格式与声明的格式不同；仍然绘制 | 关键行，第一次（原因键 `draw render target format mismatch`） |
| `<入口>: command list <指针>: render target slot <槽号> has format <绑定的格式> and pipeline state <指针> declares format <声明的格式>, the pipeline state has no pixel shader and does not write render targets, the formats are not compared` | 没有像素着色器的管线状态，绑定的格式与声明的格式不同；不比对、仍然绘制 | 详细行，详细开关打开时每个管线状态第一次（计数键 `draw render target format without pixel shader <管线状态地址>`） |

原因键：`shader route`、`arguments`、`pipeline library`、`node mask`、`pipeline flags`、`graphics stages`、`view instancing`、`root signature`、`topology type`、`strip cut`、`render targets`、`sample description`、`vertex shader object`、`geometry shader object`、`pixel shader object`、`root signature mismatch`、`blend state object`、`rasterizer state object`、`depth stencil state object`、`element layout object`、`state object library`、`render target format`、`depth format`、`no graphics caps`、`geometry unsupported`、`mesh pipeline`、`graphics flags`、`shader flags`、`graphics link unsupported`、`graphics link failed`、`blend state`、`rasterizer state`、`depth stencil state`、`vertex input`、`graphics shader unsupported`、`translate failed: graphics`、`translate failed: program`、`no graphics compiler`、`graphics compile failed`、`stencil ref unsupported`、`vertex uav unsupported`、`no graphics shader destroy`、`not created`。

## 内容查询

`d3d12_pipeline_gfx_get_info(const void *, struct d3d12_pipeline_gfx_info *)` 交出对象里的摘要，字段见 [design.md](design.md) 的对象内容表。对象为空或不是建成的图形对象时返回假，输出不动。计算路径的 `d3d12_pipeline_get_info` 不认图形对象，返回假。

`d3d12_pipeline_gfx_get_vertex_shader(const void *)`、`d3d12_pipeline_gfx_get_geometry_shader(const void *)` 与 `d3d12_pipeline_gfx_get_fragment_shader(const void *)` 交出各段编译结果（PanVK 着色器对象的不透明指针），绘制绑定时用。没有几何段时几何段返回空，没有像素段时片元段返回空；对象为空或没有建成标记时都返回空。三者都不指向对象之外的内存。

## 参数行

三个入口的参数行与计算路径同一套格式（`d3d12_trace_pso_lines`），字段次序与 `D3D12DDIARG_CREATE_PIPELINE_STATE_0099` 的声明次序相同。详细开关打开时每项前 8 次调用写参数全文，之后只计数。图形路径的分路结果与拒绝原因只写日志行，不写参数行。

## 计数

- 参数行与计数汇总：调用点 `ddi_trace`，原因键是成员名；汇总行写成 `summary CloseAdapter: ddi_trace:<成员名> x<次数>`。
- 存活管线状态：计算与图形两条路径共用设备的一项计数。`pfnDestroyDevice` 的行里写作 `pipeline states=<个数>`，拆完设备之后应为 0。
