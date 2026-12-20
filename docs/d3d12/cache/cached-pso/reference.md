# 缓存的管线状态的接口

上级：[缓存的管线状态](README.md)。本文件列 API 一侧的字段与错误码、DDI 一侧的入口、`LibraryReference` 出现的位置、与管线库格式的对照、日志行与判不了的部分。做法与理由见 [design.md](design.md)。

## API 一侧

| 项 | 内容 | 依据 |
|---|---|---|
| `ID3D12PipelineState::GetCachedBlob` | 返回一份代表管线状态的数据；数据与硬件、驱动和机器有关 | [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12pipelinestate-getcachedblob.md:53]、[参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_cached_pipeline_state.md:69] |
| `D3D12_CACHED_PIPELINE_STATE` | 两个字段：数据指针与字节数；出现在图形与计算两种管线状态描述里 | [SDK: um/d3d12.h:2232-2236]、[SDK: um/d3d12.h:2269]、[SDK: um/d3d12.h:2278] |
| 用 `CachedPSO` 建管线状态 | 描述的其余部分仍须有效，并且与缓存数据一致，否则可能返回 `E_INVALIDARG`；驱动升级后可能返回 `D3D12_ERROR_DRIVER_VERSION_MISMATCH`，换 GPU 后可能返回 `D3D12_ERROR_ADAPTER_NOT_FOUND` | [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_cached_pipeline_state.md:69-71] |

应用看到的码：

| 码 | 取值 | 含义 |
|---|---|---|
| `E_INVALIDARG` | 0x80070057 | 数据损坏、不认识，或描述与数据不符 |
| `D3D12_ERROR_ADAPTER_NOT_FOUND` | 0x887E0001 | 数据来自别的硬件（"The blob provided does not match the adapter that the device was created on."） |
| `D3D12_ERROR_DRIVER_VERSION_MISMATCH` | 0x887E0002 | 数据由别的驱动版本生成，须重建（"The blob provided was created for a different version of the driver, and must be re-created."） |
| `DXGI_ERROR_NOT_SUPPORTED` | 0x887A0004 | 设备不支持管线库 |

- 两个 D3D12 码的取值与说明见 [SDK: shared/winerror.h:59832-59847]。
- 缓存数据的生存期由应用管理；运行时据此建内部库。驱动在自己的库里逐段复制条目，建库返回之后不再引用这份数据。

## DDI 一侧

没有专门的入口。驱动参与的只有设备核心表的六个管线库函数与建管线状态参数里的 `LibraryReference`：

| API 一侧的动作 | 驱动收到的调用（推断） |
|---|---|
| `GetCachedBlob` | `pfnCalcPrivatePipelineLibrarySize`、`pfnCreatePipelineLibrary`、`pfnAddPipelineStateToLibrary`、`pfnCalcSerializedLibrarySize`、`pfnSerializeLibrary` |
| 用 `CachedPSO` 建管线状态 | `pfnCalcPrivatePipelineLibrarySize`、`pfnCreatePipelineLibrary`、`pfnDestroyPipelineLibrary`；建管线状态的各结构里 `LibraryReference` 非空 |

`D3D12DDI_LIBRARY_REFERENCE_0010` 有两个字段：`hLibrary` 与 `PipelineIndex` [SDK: um/d3d12umddi.h:3192-3196]。它出现在下列结构里：

| 结构 | 版本 | 依据 |
|---|---|---|
| `D3D12DDIARG_CREATEELEMENTLAYOUT_0010` | 0010 | [SDK: um/d3d12umddi.h:3202] |
| `D3D12DDI_BLEND_DESC_0010` | 0010 | [SDK: um/d3d12umddi.h:3216] |
| `D3D12DDI_DEPTH_STENCIL_DESC_0010` | 0010 | [SDK: um/d3d12umddi.h:3237] |
| `D3D12DDI_RASTERIZER_DESC_0010` | 0010 | [SDK: um/d3d12umddi.h:3260] |
| `D3D12DDIARG_CREATE_SHADER_0010`、`_0026` | 0010、0026 | [SDK: um/d3d12umddi.h:3279]、[SDK: um/d3d12umddi.h:5549-5550] |
| `D3D12DDIARG_CREATE_PIPELINE_STATE_0010`、`_0033`、`_0075`、`_0099` | 0010 起 | [SDK: um/d3d12umddi.h:3322]、[SDK: um/d3d12umddi.h:6297]、[SDK: um/d3d12umddi.h:9917]、[SDK: um/d3d12umddi.h:11973] |
| `D3D12DDI_DEPTH_STENCIL_DESC_0025`、`_0095` | 0025、0095 | [SDK: um/d3d12umddi.h:5321]、[SDK: um/d3d12umddi.h:11404] |
| `D3D12DDI_RASTERIZER_DESC_0099`、`_0102` | 0099、0102 | [SDK: um/d3d12umddi.h:11943]、[SDK: um/d3d12umddi.h:12507] |

- 只有顶层建管线状态结构里的 `LibraryReference` 用于取库条目。
- 建着色器与三个子状态对象里的引用：库只存管线状态，没有这些对象的条目；驱动写一行原因后按对象自己的副本建，引用被忽略。
- 输入布局（`d3d12_element_layout.c`）保存这个字段，不使用。

## 与管线库格式的对照

| 项 | 内容 |
|---|---|
| 一份缓存的管线状态 | 库里的一个条目：`PipelineIndex` 下标一条，含该管线各阶段的键、序列化着色器与（段组成非 0 时）一块链接块 |
| 条目格式 | 见[管线库的接口](../pipeline-library/reference.md)的"条目格式"一节：长度前缀、下标、阶段数、段组成、链接块、各阶段的阶段号、保留字、序列化字节数、键与字节 |
| 链接块 | 比对字段（拓扑类型、流输出源阶段、`RasterizedStream`、流输出表，以及 44 字节的视图实例化段：视图数、掩码标志、逐视图展开、层掩码、视图号表、视口表、写视口号与四个层号）与派生字段（几何段输入补丁的控制点数、外壳的输入与输出控制点数、细分的域、划分与输出拓扑）；布局与读校验见[管线库的接口](../pipeline-library/reference.md)的"链接块"一节 |
| 库头 | 魔数 `D2L1`、格式版本、编译器标识、设备标识、条目数；校验见[管线库的设计](../pipeline-library/design.md)的"建库"一节 |
| 返回码 | 头不符时 `0x887E0002` 或 `0x887E0001`；条目损坏只丢那一条 |

- 本模块不另写格式、不另设版本号：格式与版本只在 [管线库](../pipeline-library/reference.md) 一处。

## 日志行

本模块没有自己的日志行，用管线库与建管线的行：

| 行 | 何时写 |
|---|---|
| `pfnCreatePipelineLibrary: the library header is rejected: …` | `GetCachedBlob` 的数据或 `CachedPSO` 的数据头不符 |
| `pfnAddPipelineStateToLibrary: pipeline state … stored as PipelineIndex …` | 运行时把管线状态加入内部库（`GetCachedBlob` 一侧） |
| `pfnAddPipelineStateToLibrary: the graphics pipeline state … is stored by stage with stage composition 0x…: N stages (…), a N-byte link block, N stream output item(s)` | 运行时把多段管线状态加入内部库（`GetCachedBlob` 一侧） |
| `pfnCreatePipelineLibrary: entry … is dropped (…), …` | 载入时条目损坏 |
| `pipeline library hit: stage compute key …`、`pipeline library hit: stage vertex key …, stage pixel key …` | 建管线状态时从段组成为 0 的条目取回 |
| `pipeline library hit: stage composition 0x…, topology type …, stages …` | 建管线状态时从按段存的条目取回；`stages` 是阶段名以 `+` 相接，例如 `vertex+hull+domain+geometry+pixel`；视图实例化在阶段名之后加 ` with <N> variant(s)` |
| `pfnCreatePipelineState: graphics pipeline state …: pipeline library … PipelineIndex … not used: <字段名> differs (entry …, request …); the stages are translated and compiled` | 条目的段组成、阶段表、链接块的比对字段、变体数、某一段的键、几何补丁、某一份反序列化失败或某一份摘要读不回时与本次不符 |
| 建成行的 `, pipeline library hit in <N> us` 后缀 | 用库条目建成的管线状态；`N` 是从取条目到读回摘要的总耗时。这一段写在流输出段与视图实例化段之后、位置号表之前，不在行末：建成行受 1024 字节单行上限，网格加视图实例化的整行在行末会截掉它 |

- 行的原文与字段见[管线库的接口](../pipeline-library/reference.md)的"日志行"一节。

## 判不了的部分

- 运行时建几个库、`PipelineIndex` 取什么、是否每次 `GetCachedBlob` 都新建一个库：资料没有写明，驱动不依赖。
- 描述与缓存数据不符由运行时还是驱动判：驱动看不到描述的原文（只有 `LibraryReference` 与各结构的字段），无法比对；API 只写"可能返回 `E_INVALIDARG`"。
- 驱动建库失败时运行时是否原样把码转给应用：资料没有写明，驱动按 API 一侧的约定返回。
- 驱动不实现管线库时 `GetCachedBlob` 是否仍然成功：资料没有写明；本驱动实现了管线库，这一情形不出现。
