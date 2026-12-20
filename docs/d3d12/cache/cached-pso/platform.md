# 缓存的管线状态的规则

上级：[缓存的管线状态](README.md)。本文件写 Windows 的 D3D12 运行时在以下两种情况下怎样调用驱动，以及哪些部分资料没有写明：

- 应用取单个管线状态的缓存数据（`ID3D12PipelineState::GetCachedBlob`）。
- 应用建管线状态时给出缓存数据（`D3D12_CACHED_PIPELINE_STATE`，即描述里的 `CachedPSO` 字段）。

依据来自以下资料。运行时不开源，本文件也没有反汇编运行时。资料没有写明、要靠反汇编或实验才能确定的内容，判定写"查不到"。

- WDK 头 `d3d12umddi.h`（WDK 10.0.26100.6584）与 SDK 头 `d3d12.h`、`winerror.h`（SDK 10.0.26100.0）。
- 本机的 DDI 说明页（`ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/`）与 API 说明页（`ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/`）。
- vkd3d-proton 的 `libs/vkd3d/`：它在 API 层实现缓存的管线状态，能说明 API 语义要求什么，不能证明 DDI 的行为。

API 说明页写的是应用看到的行为，不等于有一个对应的 DDI。本文件把两者分开写。

判定一列的取值：

- `原文`：资料直接写明。
- `推断`：由结构或几处原文推出，结论一列写出推断链。
- `查不到`：写明查过的文件与搜过的词。

管线库六个 DDI 的原型与语义见[管线库的规则](../pipeline-library/platform.md)。

## 取缓存数据（`GetCachedBlob`）落到哪个 DDI

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 应用看到的行为 | `GetCachedBlob` 返回一份代表管线状态的数据。数据与硬件、驱动和机器有关，用于以后建同一个管线状态时加快编译 | "Gets the cached blob representing the pipeline state." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12pipelinestate-getcachedblob.md:53]；"This cached PSO contains data specific to the hardware, driver, and machine that it was retrieved from." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_cached_pipeline_state.md:69] | `原文` |
| 是否有专门的取缓存函数 | 没有。DDI 0010 起的各版设备核心表里，唯一由驱动写出序列化字节的函数是管线库的 `pfnSerializeLibrary` | 在 `d3d12umddi.h` 里搜过 `blob`、`cached`（不分大小写）：命中的只有 0003 版通用序列化函数的参数 [SDK: um/d3d12umddi.h:1794-1818] 与 `pfnSerializeLibrary` 的 `pBlob` [SDK: um/d3d12umddi.h:3346-3349]。DDI 说明页目录里搜过 `GetCachedBlob`、`CachedPSO`，没有命中 | `原文` |
| 0003 版的通用序列化函数 | DDI 0003 的设备核心表有 `pfnSerializeObject` 一组四项，按句柄类型序列化对象，句柄类型里有管线状态（21）。0010 版起这一组从表里消失，同版加入了管线库的六个函数。本驱动所用的 0109 版表没有这一组 | [SDK: um/d3d12umddi.h:1794-1818]、[SDK: um/d3d12umddi.h:3134-3137]、[SDK: um/d3d12umddi.h:334]；在 0010 以后各版设备核心表里搜过这四个成员名，没有命中 | `原文` |
| 运行时怎样取得驱动的数据 | 由运行时经管线库实现：运行时在内部建库、把这个管线状态加入库、再序列化，把结果作为缓存数据的一部分 | 推断链：(1) 没有专门的取缓存函数（上一行）；(2) 驱动写出管线状态字节的唯一途径是 `pfnAddPipelineStateToLibrary` 加 `pfnSerializeLibrary`；(3) 0010 版用管线库一族替换了按对象序列化的一组函数 | `推断` |
| 库的生存期、`PipelineIndex` 由谁定 | 查不到。按上一行的推断它们由运行时定，但运行时是每次调用建一个临时库，还是每个设备共用一个库，资料没有写 | 查过 `GetCachedBlob`、`D3D12_CACHED_PIPELINE_STATE` 的说明页与 `d3d12umddi.h`，搜过 `PipelineIndex`、`hLibrary` | `查不到` |
| 驱动不支持管线库时 | 查不到。`SINGLE_PSO` 一位"总是支持"，不取决于驱动；管线库那一位取决于驱动。驱动没有实现管线库时，`GetCachedBlob` 是否仍然成功、返回的数据里有没有驱动的内容，资料没有写 | "This is always supported."、"This is supported by drivers targetting the Windows 10 Anniversary Update." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_shader_cache_support_flags.md:63-67] | `查不到` |
| 对照：vkd3d-proton | vkd3d-proton 在 API 层把管线状态序列化成自己的格式，先取大小、再分配、再写入。它不经 DDI，不能说明运行时与驱动之间的调用 | [参考: ext-src/vkd3d-proton/libs/vkd3d/state.c:2977-3002] | `原文`（仅说明 API 语义） |

对实现的含义：

- 驱动不为 `GetCachedBlob` 装专门的入口。驱动实现管线库的六个入口，`GetCachedBlob` 能否带上驱动的编译结果取决于管线库。
- 开发板上要核对两点：
  - 运行时对 `GetCachedBlob` 是否调用 `pfnCreatePipelineLibrary`、`pfnAddPipelineStateToLibrary`、`pfnCalcSerializedLibrarySize`、`pfnSerializeLibrary`，各调几次，下标取什么。
  - 这几个入口返回失败时，`GetCachedBlob` 返回什么。
- 核对的办法：六个入口各写一行日志（库句柄、下标、大小、返回值），测试程序建一个计算管线状态后调 `GetCachedBlob`。

## 建管线状态时给出缓存数据（`CachedPSO`）

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 应用看到的行为 | 用缓存数据建管线状态"应当比不用更快"。描述的其余部分必须仍然有效，并且与缓存数据一致，否则可能返回 `E_INVALIDARG`。驱动升级之后可能返回 `D3D12_ERROR_DRIVER_VERSION_MISMATCH`；换了 GPU 可能返回 `D3D12_ERROR_ADAPTER_NOT_FOUND` | [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_cached_pipeline_state.md:69-71] | `原文` |
| 两个错误码的值与含义 | `D3D12_ERROR_ADAPTER_NOT_FOUND` 是 0x887E0001："The blob provided does not match the adapter that the device was created on."。`D3D12_ERROR_DRIVER_VERSION_MISMATCH` 是 0x887E0002："The blob provided was created for a different version of the driver, and must be re-created." | [SDK: shared/winerror.h:59832-59847] | `原文` |
| 结构里的字段 | `D3D12_CACHED_PIPELINE_STATE` 只有数据指针与字节数，出现在图形与计算两种管线状态描述里 | [SDK: um/d3d12.h:2232-2236]、[SDK: um/d3d12.h:2269]、[SDK: um/d3d12.h:2278] | `原文` |
| 运行时交给驱动什么 | 运行时从缓存数据建一个内部的库，再按普通方式建着色器、子状态与管线状态，在各结构的 `LibraryReference` 里填这个库与下标 | 推断链：(1) 建管线状态的各版结构里没有缓存数据的指针与大小字段，只有 `LibraryReference`（结构清单见[管线库的规则](../pipeline-library/platform.md)的"建对象时的库引用"一节）；(2) 缓存数据由管线库序列化得来（上一节的推断）。运行时是否真这样做，资料没有写 | `推断` |
| `LibraryReference` 何时非空 | 查不到。按上一行的推断，带缓存数据建管线状态时非空；不带时为空。运行时是否把缓存数据里的着色器、子状态也引向同一个库，资料没有写 | 查过各版 `D3D12DDIARG_CREATE_PIPELINE_STATE_*` 与 `D3D12DDIARG_CREATE_SHADER_*` 的说明页，搜过 `CachedPSO`、`cached` | `查不到` |
| 描述与缓存数据不符由谁判 | 查不到。API 写的是"可能返回 `E_INVALIDARG`"，没有写由运行时还是驱动判。管线库的载入函数写明"输入的描述与库里的数据对照"，这一核对在运行时一侧（驱动看不到描述的原文） | [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12pipelinelibrary-loadgraphicspipeline.md:85]；DDI 说明页与 `d3d12umddi.h` 里搜过 `E_INVALIDARG`、`mismatch`，与缓存无关 | `查不到` |
| 驱动版本、适配器不符由谁判 | 查不到。运行时与驱动都有条件判：运行时可以在自己的头里记适配器与驱动版本；驱动可以在 `pfnCreatePipelineLibrary` 里核对自己的头。驱动建库失败时返回哪个码、运行时是否原样转给应用，资料没有写 | 搜过 `DRIVER_VERSION_MISMATCH`、`ADAPTER_NOT_FOUND` 在 DDI 说明页与 `d3d12umddi.h` 中的出现，都没有命中 | `查不到` |
| 对照：vkd3d-proton 怎样判 | 头的大小或版本不对时返回 `D3D12_ERROR_DRIVER_VERSION_MISMATCH`（注释写"避免返回 `E_INVALIDARG` 以免让游戏误判"）；厂商号或设备号不符时返回 `D3D12_ERROR_ADAPTER_NOT_FOUND`；构建版本、缓存 UUID 或校验和不符时返回 `D3D12_ERROR_DRIVER_VERSION_MISMATCH`；管线状态描述、根签名或着色器的哈希不符时返回 `E_INVALIDARG` | [参考: ext-src/vkd3d-proton/libs/vkd3d/cache.c:348-482] | `原文`（仅说明 API 语义） |

对实现的含义：

- 驱动不为 `CachedPSO` 装专门的入口。它经管线库的入口与各结构的 `LibraryReference` 到达驱动（推断）。
- 驱动的序列化数据带自己的头，`pfnCreatePipelineLibrary` 按[管线库的规则](../pipeline-library/platform.md)的"对实现的含义"一节返回三种码。这样运行时不替驱动核对时，应用仍能得到 API 约定的码。
- 本驱动建管线状态时接受 `hLibrary` 非空的参数：按库句柄与 `PipelineIndex` 取条目，键与阶段都对时反序列化并跳过编译；取不到或键不同时写一行原因、按普通建管线编译（`d3d12_pipeline.c` 与 `d3d12_pipeline_gfx.c`）。
- 开发板上要核对：带 `CachedPSO` 建管线状态时运行时调了哪些入口、`LibraryReference` 填了什么；把缓存数据改一个字节、或驱动的头改一个版本号时，应用得到的返回码。
