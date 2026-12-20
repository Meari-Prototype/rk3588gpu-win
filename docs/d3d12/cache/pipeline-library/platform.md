# 管线库的规则

上级：[管线库](README.md)。本文件写 Windows 的 D3D12 运行时与驱动之间关于管线库（`ID3D12PipelineLibrary`）的外部规则：

- 管线库的六个 DDI 的原型与语义。
- 建着色器、建管线状态与建子状态对象的各版结构里，库引用 `LibraryReference` 出现在哪里。
- 序列化数据的内容、版本不符时的返回码。
- 容易混淆的光线追踪加速结构序列化为什么与管线库无关。

依据来自以下资料。运行时不开源，本文件也没有反汇编运行时。资料没有写明、要靠反汇编或实验才能确定的内容，判定写"查不到"。

- WDK 头 `d3d12umddi.h`（WDK 10.0.26100.6584）与 SDK 头 `d3d12.h`、`winerror.h`（SDK 10.0.26100.0）。
- 本机的 DDI 说明页（`ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/`）与 API 说明页（`ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/`）。
- 微软示例驱动。
- vkd3d-proton 的 `libs/vkd3d/cache.c`：它在 API 层实现管线库，能说明 API 语义要求什么，不能证明 DDI 的行为。

判定一列的取值：

- `原文`：资料直接写明。
- `推断`：由结构或几处原文推出，结论一列写出推断链。
- `查不到`：写明查过的文件与搜过的词。

## 六个 DDI 的原型

六个函数从 DDI 0010 起在设备核心表里，此后各版设备核心表都保留，直到本驱动所用的 0109 版 [SDK: um/d3d12umddi.h:3463-3469]。

| 函数 | 原型 | 依据 |
|---|---|---|
| `pfnCalcPrivatePipelineLibrarySize` | `SIZE_T (D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_PIPELINE_LIBRARY_0010 *)` | [SDK: um/d3d12umddi.h:3334] |
| `pfnCreatePipelineLibrary` | `HRESULT (D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_PIPELINE_LIBRARY_0010 *, D3D12DDI_HPIPELINELIBRARY)` | [SDK: um/d3d12umddi.h:3335] |
| `pfnDestroyPipelineLibrary` | `VOID (D3D12DDI_HDEVICE, D3D12DDI_HPIPELINELIBRARY)` | [SDK: um/d3d12umddi.h:3336] |
| `pfnAddPipelineStateToLibrary` | `HRESULT (hDevice, hLibrary, D3D12DDI_HPIPELINESTATE hPipelineState, UINT PipelineIndex)` | [SDK: um/d3d12umddi.h:3338-3342] |
| `pfnCalcSerializedLibrarySize` | `SIZE_T (hDevice, hLibrary)` | [SDK: um/d3d12umddi.h:3343-3345] |
| `pfnSerializeLibrary` | `HRESULT (hDevice, hLibrary, _Out_ VOID *pBlob)` | [SDK: um/d3d12umddi.h:3346-3349] |

建库的参数结构 `D3D12DDIARG_CREATE_PIPELINE_LIBRARY_0010` 只有两个字段：`InitialDataSize` 与 `pInitialData` [SDK: um/d3d12umddi.h:3328-3332]。库对象的句柄类型是 `D3D12DDI_HT_0010_PIPELINE_LIBRARY`（29）[SDK: um/d3d12umddi.h:341]。

## 六个 DDI 的语义

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 说明页写了什么 | 六页都只有一句描述与参数名，没有返回码、调用次序与数据格式的规定。建库参数结构没有说明页 | 例："Implemented by the client driver to serialize the library." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_serialize_library_0010.md:47]；`pfnCalcPrivatePipelineLibrarySize` 的第二个参数一节为空（同目录 `nc-d3d12umddi-pfnd3d12ddi_calc_private_pipeline_library_size_0010.md` 第 55 行）。按 `d3d12ddiarg_create_pipeline_library` 搜过，没有页 | `原文` |
| `pInitialData` 是否只有驱动写的字节 | 查不到。API 一侧写明运行时会"核对完整性并解析"应用给的库数据，传空指针时运行时"仍然核对"。这说明运行时认识这份数据的格式，很可能在驱动的字节外面加了自己的头。运行时交给驱动的 `pInitialData` 是整份数据还是去掉头之后的部分，资料没有写 | "If the input library blob is not empty, then it is validated for integrity, parsed, and the pointer is stored." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12device1-createpipelinelibrary.md:60]；"If you pass `nullptr` for *pPipelineLibrary* then the runtime still performs the validation of the blob"（同页第 86 行）。搜过 `header`、`checksum`、`InitialData` | `查不到` |
| 名字与下标的对应由谁维护 | 由运行时维护。应用按名字存取（`StorePipeline`、`Load*Pipeline`），DDI 只有整数下标 `PipelineIndex`，没有名字参数 | `pfnAddPipelineStateToLibrary` 只有 `UINT PipelineIndex` [SDK: um/d3d12umddi.h:3338-3342]；"Adds the input PSO to an internal database with the corresponding name." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12pipelinelibrary-storepipeline.md:53]。推断链：驱动看不到名字，只能按下标存取 | `推断` |
| 载入时描述是否相符由谁判、不符时返回什么 | 由运行时判。运行时按名字找到条目，把应用给的描述与 `StorePipeline` 时记下的描述比对；名字不存在或描述不符时，运行时直接向应用返回 `E_INVALIDARG`，不调用驱动。开发板实测：硬件适配器上，库里以名字存入带几何段的图形管线状态，再以同名、去掉几何段的描述 `LoadGraphicsPipeline`，应用收到 `0x80070057`；驱动日志在这次存入（段组成 `0x1` 的按段条目）之后、`pfnDestroyPipelineLibrary` 之前，没有 `pfnCalcPrivatePipelineStateSize`，也没有带库引用的 `pfnCreatePipelineState` | "E_INVALIDARG if the name doesn’t exist, or if the input description doesn’t match the data in the library" [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12pipelinelibrary-loadgraphicspipeline.md:85]；`LoadComputePipeline` 同文（`nf-d3d12-id3d12pipelinelibrary-loadcomputepipeline.md` 第 85 行）。DDI 没有"载入"入口，`pfnAddPipelineStateToLibrary` 也没有名字参数 [SDK: ext-src/wdk-arm64-10.0.28000.1839/extracted/c/Include/10.0.28000.0/um/d3d12umddi.h:3348-3352]。推断链：比对要用名字找到条目，名字只在运行时一侧；开发板实测确认不符的载入不到达驱动 | `推断` |
| 驱动收到带库引用的建管线调用时 | 运行时已认定描述相符。条目里没有可复用的段（阶段数不符、阶段号或键不同）只说明这一条在驱动内部不能换用，不是描述不符：驱动写一行原因、按普通建管线编译、返回 `S_OK`。这时返回 `E_INVALIDARG` 会让描述相符的载入失败 | 上一行；`D3D12DDI_LIBRARY_REFERENCE_0010` 只有 `hLibrary` 与 `PipelineIndex` [SDK: ext-src/wdk-arm64-10.0.28000.1839/extracted/c/Include/10.0.28000.0/um/d3d12umddi.h:3202-3206]，驱动无法获得应用的名字与存入时的描述，无从判"描述不符" | `推断` |
| 下标的范围与是否连续 | 查不到 | 说明页只写"The pipeline index in the pipeline stack." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ns-d3d12umddi-d3d12ddi_library_reference_0010.md:54] | `查不到` |
| 序列化的调用次序 | 先调 `pfnCalcSerializedLibrarySize` 取大小，再按这个大小调 `pfnSerializeLibrary` 写入。`pfnSerializeLibrary` 没有大小参数，驱动写入的字节数不能超过刚报告的大小 | DDI 原型 [SDK: um/d3d12umddi.h:3343-3349]；API：`Serialize` 的缓冲"至少是 `GetSerializedSize` 返回的大小"（`nf-d3d12-id3d12pipelinelibrary-serialize.md` 第 67 行），缓冲不够时返回 `E_INVALIDARG`（同页第 73 行）。推断链：`pBlob` 没有长度，只能依赖前一次报告的大小；API 的大小查询是否只是驱动大小加运行时的头，查不到 | `推断` |
| 两次调用之间库能否变化 | 查不到。API 写明库对多线程安全，"运行时内部按需同步"；运行时是否在取大小与写入之间持锁，资料没有写 | "The pipeline library is thread-safe to use, and will internally synchronize as necessary" [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12device1-createpipelinelibrary.md:105] | `查不到` |
| 数据失效的条件 | 运行时或驱动更新之后，序列化数据失效；换了硬件或设备也不能用 | "The data becomes invalidated if the runtime or driver is updated, and is not portable to other hardware or devices." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12pipelinelibrary-serialize.md:61] | `原文` |
| 应用看到的错误码 | 数据损坏或不认识：`E_INVALIDARG`。数据来自旧的驱动或运行时：`D3D12_ERROR_DRIVER_VERSION_MISMATCH`（0x887E0002）。数据来自别的硬件：`D3D12_ERROR_ADAPTER_NOT_FOUND`（0x887E0001）。设备不支持管线库：`DXGI_ERROR_NOT_SUPPORTED` | [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12device1-createpipelinelibrary.md:52]、[参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12device1-createpipelinelibrary.md:84]；两个码的值与说明见 `winerror.h` 第 59832～59847 行 | `原文` |
| 版本不符由谁判 | 查不到。运行时有能力自己判（它核对数据并且有自己的头），驱动也可以在 `pfnCreatePipelineLibrary` 里判。驱动建库失败时应返回哪个码、运行时是否原样转给应用，资料没有写 | 搜过 `DRIVER_VERSION_MISMATCH`、`ADAPTER_NOT_FOUND` 在 DDI 说明页与 `d3d12umddi.h` 中的出现，都没有命中 | `查不到` |
| 对照：vkd3d-proton 怎样判 | vkd3d-proton 在 API 层自己写一个头（版本、厂商号、设备号、校验和、缓存 UUID）。厂商号或设备号不符时返回 `D3D12_ERROR_ADAPTER_NOT_FOUND`；版本、UUID 或校验和不符时返回 `D3D12_ERROR_DRIVER_VERSION_MISMATCH`；描述不符时返回 `E_INVALIDARG` | [参考: ext-src/vkd3d-proton/libs/vkd3d/cache.c:241-261]、[参考: ext-src/vkd3d-proton/libs/vkd3d/cache.c:2215-2245] | `原文`（仅说明 API 语义，不说明 DDI） |

对实现的含义：

- 驱动装六个入口，用于 `ID3D12PipelineLibrary`。
- 驱动的序列化数据自己带一个头：格式版本、编译器版本串（与着色器缓存的键同一来源）、GPU 号与校验和。
  - 理由：运行时会不会替驱动核对驱动版本，查不到。驱动自己核对不依赖这一点。
- `pfnCreatePipelineLibrary` 遇到头不符时，按 API 一侧的约定返回：
  - GPU 号不符：返回 `D3D12_ERROR_ADAPTER_NOT_FOUND`。
  - 版本串不符或校验和错：返回 `D3D12_ERROR_DRIVER_VERSION_MISMATCH`。
  - 结构损坏：返回 `E_INVALIDARG`。
- 运行时是否原样转出这些码，在开发板上用一份改过版本串的数据核对。
- `pInitialData` 的指针在库的生存期内有效（API 要求应用保持数据有效，"不复制"）。驱动可以只保存指针，不复制数据。
- `pfnCalcSerializedLibrarySize` 与 `pfnSerializeLibrary` 必须对同一个库内容给出一致的大小。

## 建对象时的库引用 `LibraryReference`

`D3D12DDI_LIBRARY_REFERENCE_0010` 有两个字段：库句柄 `hLibrary` 与下标 `PipelineIndex` [SDK: um/d3d12umddi.h:3192-3196]。它出现在下列结构里：

| 结构 | 版本 | 依据 |
|---|---|---|
| `D3D12DDIARG_CREATEELEMENTLAYOUT_0010`（输入布局） | 0010 | [SDK: um/d3d12umddi.h:3202] |
| `D3D12DDI_BLEND_DESC_0010`（混合状态） | 0010 | [SDK: um/d3d12umddi.h:3216] |
| `D3D12DDI_DEPTH_STENCIL_DESC_0010`（深度模板状态） | 0010 | [SDK: um/d3d12umddi.h:3237] |
| `D3D12DDI_RASTERIZER_DESC_0010`（光栅化状态） | 0010 | [SDK: um/d3d12umddi.h:3260] |
| `D3D12DDIARG_CREATE_SHADER_0010`（着色器） | 0010 | [SDK: um/d3d12umddi.h:3279] |
| `D3D12DDIARG_CREATE_PIPELINE_STATE_0010`（管线状态） | 0010 | [SDK: um/d3d12umddi.h:3322] |
| `D3D12DDI_DEPTH_STENCIL_DESC_0025` | 0025 | [SDK: um/d3d12umddi.h:5321] |
| `D3D12DDIARG_CREATE_SHADER_0026`（另有 `ShaderCodeHash`） | 0026 | [SDK: um/d3d12umddi.h:5549-5550] |
| `D3D12DDIARG_CREATE_PIPELINE_STATE_0033` | 0033 | [SDK: um/d3d12umddi.h:6297] |
| `D3D12DDIARG_CREATE_PIPELINE_STATE_0075` | 0075 | [SDK: um/d3d12umddi.h:9917] |
| `D3D12DDI_DEPTH_STENCIL_DESC_0095` | 0095 | [SDK: um/d3d12umddi.h:11404] |
| `D3D12DDI_RASTERIZER_DESC_0099` | 0099 | [SDK: um/d3d12umddi.h:11943] |
| `D3D12DDIARG_CREATE_PIPELINE_STATE_0099` | 0099 | [SDK: um/d3d12umddi.h:11973] |
| `D3D12DDI_RASTERIZER_DESC_0102` | 0102 | [SDK: um/d3d12umddi.h:12507] |

0021 版的建管线状态函数沿用 0010 版的参数结构，多一个运行时管线状态句柄 [SDK: um/d3d12umddi.h:4111]。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 何时非空 | 应用从库里载入管线状态（`LoadGraphicsPipeline`、`LoadComputePipeline`、`LoadPipeline`）时，运行时重建着色器、子状态与管线状态，在各结构里填载入的库与下标。不经库建对象时 `hLibrary` 为空 | 推断链：(1) 每个参与管线状态的子对象都有这个字段，字段说明是"描述一个管线库"（`ns-d3d12umddi-d3d12ddiarg_create_shader_0026.md` 第 73 行）；(2) DDI 没有"从库里取出管线状态"的函数，驱动只能在建对象时经这个字段知道对象来自库里的哪一项。查过六个管线库函数与各版设备核心表，搜过 `Load`、`Retrieve` | `推断` |
| 从缓存的管线状态建管线时是否也非空 | 见[缓存的管线状态的规则](../cached-pso/platform.md) | — | — |
| 下标与 `pfnAddPipelineStateToLibrary` 的下标是否同一套 | 推断是同一套：同一个库里，加入时的 `PipelineIndex` 就是载入时 `LibraryReference.PipelineIndex` 所指的项 | 两处字段同名、同类型（`UINT PipelineIndex`）[SDK: um/d3d12umddi.h:3192-3196]、[SDK: um/d3d12umddi.h:3338-3342]。说明页没有写 | `推断` |
| 示例驱动怎样处理 | 示例驱动的六个管线库函数都是"不应被调用"的桩，返回 `E_NOTIMPL` 或 0；建着色器时保存 `LibraryReference`，没有使用 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12DeviceDDI.cpp:1268-1321]、[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Shader.cpp:10] | `原文` |

对实现的含义：

- 六项装进设备核心表（表内下标 85～90），由 `d3d12_pipeline_area.c` 的 `pipelines` 区换成实现。
- 建管线状态与建着色器时遇到 `hLibrary` 非空：
  - `d3d12_pipeline.c` 与 `d3d12_pipeline_gfx.c` 按库句柄与 `PipelineIndex` 在库里找编译结果，条目的阶段号与键都对时反序列化并跳过编译。
  - 找不到、阶段不符或键不同时写一行原因，按普通方式编译，返回 `S_OK`，不拒绝。理由：描述是否相符由运行时判，不符的载入由运行时返回 `E_INVALIDARG`、不到达驱动；到达驱动的载入都已被运行时认定相符（见"六个 DDI 的语义"表的"载入时描述是否相符由谁判"一行）。
  - 有几何段、外壳与域段或流输出（及其组合）的按条目换用：条目存下全部各段与一块链接块，比对相符就跳过翻译与编译。
  - 第 5 版按段存三类：视图实例化按份、深度范围测试补出的空片元段用合成键、网格按网格系阶段表，条目存下全部各段的键与序列化字节（视图实例化另存视图比对段）。三类与顶点系的各段组成一样，建管线状态时都查库并按段换用：段组成、阶段表、链接块（视图段）、变体数与各段的键相符就按份反序列化、读摘要并跳过翻译与编译。
  - 驱动不为"描述不符"返回 `E_INVALIDARG`：它看不到应用的名字与存入时的描述，没有判定的依据。
  - `d3d12_shader.c` 的建着色器入口、`d3d12_element_layout.c` 以及混合、光栅化、深度模板三个子状态：库只存管线状态，没有这些对象的条目；各处写一行原因后按对象自己的副本建，引用被忽略。
- 运行时是否报告 `D3D12_SHADER_CACHE_SUPPORT_LIBRARY` 一位，在开发板上用 `CheckFeatureSupport(D3D12_FEATURE_SHADER_CACHE)` 核对。

## 与光线追踪加速结构的序列化无关

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| `D3D12DDI_SERIALIZED_DATA_TYPE` 与驱动匹配标识 | 不相关。枚举只有一个值：光线追踪加速结构。驱动匹配标识（GUID 加 16 字节版本数据）与 `pfnCheckDriverMatchingIdentifier` 用于核对加速结构的序列化数据 | [SDK: um/d3d12umddi.h:8105-8128]；"A ray tracing acceleration structure whose data has been serialized." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ne-d3d12umddi-d3d12ddi_serialized_data_type.md:47] | `原文` |
| `pfnCalcPrivateDeserializedObjectSize` 一组 | 不相关，但理由不是光线追踪。`pfnSerializeObject`、`pfnDestroyObjectSerialization`、`pfnCalcPrivateDeserializedObjectSize`、`pfnCreateDeserializedObject` 是按句柄类型序列化任意对象的通用函数，只在 0003 版设备核心表里。0010 版起这四项从设备核心表消失，换成了管线库的六个函数。本驱动用 0109 版表，没有这四项 | 原型 [SDK: um/d3d12umddi.h:1794-1818]；只在 `D3D12DDI_DEVICE_FUNCS_CORE_0003` 里 [SDK: um/d3d12umddi.h:3134-3137]；在 0010 及以后各版设备核心表里搜过这四个成员名，没有命中。说明页："called to get the size of the private driver data that the runtime should allocate for the driver to instantiate an object from serialized form" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_calcprivatedeserializedobjectsize.md:44] | `原文` |

对实现的含义：管线库与缓存的管线状态都不使用这两组定义。
