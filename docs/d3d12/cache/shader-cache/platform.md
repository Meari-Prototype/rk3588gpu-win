# 运行时着色器缓存的规则

上级：[着色器缓存回调](README.md)。本文件写 Windows 的 D3D12 运行时与驱动之间关于着色器缓存的外部规则：

- 扩展特性表怎样协商"着色器缓存"这一特性。
- 运行时交给驱动的两个缓存回调的约定。
- API 一侧的其它缓存机制与驱动的关系。
- 微软示例驱动与本项目现在的回答。
- 与本项目 D3D11 前端的运行时着色器缓存的对照。

依据来自以下资料。运行时不开源，本文件也没有反汇编运行时。资料没有写明、要靠反汇编或实验才能确定的内容，判定写"查不到"。

- WDK 头 `d3d12umddi.h`、`d3d10umddi.h`（WDK 10.0.26100.6584）与 SDK 头 `d3d12.h`（SDK 10.0.26100.0）。
- 本机的 DDI 说明页（`ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/`）与 API 说明页（`ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/`）。
- 微软的着色器缓存规格（`ext-src/DirectX-Specs/d3d/ShaderCache.md`）与微软示例驱动。
- 开发板实测的调用次序，见[设备创建与销毁](../../loading/device/platform.md)。

判定一列的取值：

- `原文`：资料直接写明。
- `推断`：由结构或几处原文推出，结论一列写出推断链。
- `查不到`：写明查过的文件与搜过的词。

## 扩展特性表与"着色器缓存"特性的协商

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 0096 表的四个函数 | `pfnGetSupportedExtendedFeatures` 的原型是 `(hDevice, HighestAllowedFeatureNumber, UINT32 *puFeatures, D3D12DDI_FEATURE_0020 *pFeatures)`，数组参数是 `_Out_writes_opt_(*puFeatures)`。`pfnGetSupportedExtendedFeatureVersions` 的原型是 `(hDevice, Feature, UINT32 *puFeatureVersions, UINT32 *pFeatureVersions)`。`pfnEnableExtendedFeature` 的原型是 `(hDevice, Feature, UINT32 FeatureVersion)`。`pfnSetExtendedFeatureCallbacks` 的原型是 `(hDevice, D3D12DDI_TABLE_TYPE Table, const void *pTable, SIZE_T TableSize)`。四个函数都返回 `HRESULT`，第一个参数都是驱动的设备句柄 | "typedef struct D3D12DDI_EXTENDED_FEATURES_FUNCS_0096 … pfnSetExtendedFeatureCallbacks;" [SDK: um/d3d12umddi.h:11875-11885]、[SDK: um/d3d12umddi.h:4079-4083]、[SDK: um/d3d12umddi.h:4100-4101] | `原文` |
| 0096 版与 0021 版的差别 | 0096 版仅改了第一个函数：多一个 `HighestAllowedFeatureNumber` 参数。其余三项沿用 0020、0021 版的原型 | [SDK: um/d3d12umddi.h:4103-4109]、[SDK: um/d3d12umddi.h:11875-11885] | `原文` |
| `HighestAllowedFeatureNumber` 的含义 | 运行时用它告诉驱动自己认识的最大特性号。驱动报告的特性号不应超过它 | 头文件只有参数名，没有注释；DDI 说明页目录里没有 `GET_SUPPORTED_EXTENDED_FEATURES` 的页（按 `GET_SUPPORTED_EXTENDED_FEATURES`、`EXTENDED_FEATURES_FUNCS_0096` 搜过）。推断链：参数名是"允许的最大特性号"，枚举里的 `STATE_OBJECTS_EXPERIMENT` 注释写"新运行时不再用" [SDK: um/d3d12umddi.h:4073] | `推断` |
| 调用时机 | 每建一个设备调一次，在建设备之后。开发板实测：`pfnCreateDevice` 之后运行时用 `pfnFillDDITable` 取表类型 27，填完之后立即调 `pfnGetSupportedExtendedFeatures`，入参是设备句柄。一个进程建设备 4 次，每次都重新打开适配器，次序相同 | 开发板实测，见[设备创建与销毁](../../loading/device/platform.md)的"核心级"一节第 17～21 步 | `原文` |
| 报告 `SHADERCACHING` 之后运行时接着调什么 | 先用 `pfnGetSupportedExtendedFeatureVersions` 查这个特性支持哪些版本，再用 `pfnEnableExtendedFeature(hDevice, 4, 版本)` 启用，再用 `pfnSetExtendedFeatureCallbacks(hDevice, 10, 回调表, 大小)` 交回调表。后两步谁先谁后查不到 | 推断链：(1) 规格里另一个扩展特性（驱动报告的消息）写明了"适配器初始化时查询支持的特性，再按设备调 `pfnEnableExtendedFeature`"，运行时与驱动协商双方都认识的最高版本 [参考: ext-src/DirectX-Specs/d3d/D3D12DriverReportedMessages.md:109]；(2) 表类型 10 的名字是"回调"，`pfnSetExtendedFeatureCallbacks` 的参数正是表类型、表指针与表大小 [SDK: um/d3d12umddi.h:4100-4101]。查过运行时调用次序的资料：DDI 说明页、API 说明页、规格 `ShaderCache.md`，都没有写着色器缓存特性的启用次序 | `推断` |
| 着色器缓存特性的版本号 | 三个版本：`D3D12DDI_FEATURE_VERSION_SHADERCACHE_0021_0`（1）、`D3D12DDI_FEATURE_VERSION_SHADERCACHE_0114_0`（2）、`D3D12DDI_FEATURE_VERSION_SHADERCACHE_0118_0`（3）。`0114` 版改的是两张表与 ABI 能力查询，`0118` 版把回调表换成三回调、一次取存两份值 | "#define D3D12DDI_FEATURE_VERSION_SHADERCACHE_0021_0 1u" [SDK: um/d3d12umddi.h:4236-4241]；`0114` 与 `0118` 两节的版本宏 [SDK: um/d3d12umddi.h:21310-21436] | `原文` |
| 表类型 10 的回调表从哪里交进来 | 经 `pfnSetExtendedFeatureCallbacks` 交进来，方向是运行时到驱动。驱动不在 `pfnFillDDITable` 里填表类型 10 | 推断链：(1) 头文件注释写"表类型 10 配版本 `SHADERCACHE_0021_0`"，表的内容是运行时的两个回调 [SDK: um/d3d12umddi.h:4265-4270]；(2) 设置回调的函数带表类型参数 [SDK: um/d3d12umddi.h:4100-4101]；(3) 微软示例驱动的 `FillDdiTable` 对表类型 10 返回 `E_UNEXPECTED` [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:493-509] | `推断` |
| `pfnSetExtendedFeatureCallbacks` 的返回值 | 返回 `HRESULT`。说明页写"不返回值"，与头文件不符，按头文件 | 头文件：`typedef HRESULT ( APIENTRY * PFND3D12DDI_SET_EXTENDED_FEATURE_CALLBACKS_0021 )` [SDK: um/d3d12umddi.h:4100]；说明页："This callback function does not return a value." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_set_extended_feature_callbacks_0021.md:70]。说明页还把 `Table` 写成"视频的实现"（第 58 行），也与表类型 10 不符 | `推断` |
| 驱动拒绝启用时运行时怎样处理 | 查不到 | 查过 DDI 说明页、`ShaderCache.md`、`D3D12DriverReportedMessages.md`；搜过 `EnableExtendedFeature`、`SHADERCACHING`、`SetExtendedFeatureCallbacks` | `查不到` |
| 运行时怎样从版本表里选一版 | 规范只写编译运行时的做法是取双方都认识的最高版 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:571]；D3D12 运行时对着色器缓存特性选哪一版查不到。开发板实测现装运行时不查版本表，直接启用版本 1 | 见本文件"未在开发板上核对的项目" | `查不到` |
| 表类型 30 的 ABI 能力查询 | 表类型 30 的名字是 `D3D12DDI_TABLE_TYPE_0114_SHADERCACHE_FUNCS`，`0114` 与 `0118` 两版各一张函数表；`0118` 版只有一个入口 `pfnShaderCacheGetCaps` | [SDK: um/d3d12umddi.h:2525]、[SDK: um/d3d12umddi.h:21410-21475] | `原文` |
| ABI 能力查询的语义 | 驱动回答一族支持的 ABI 版本范围；插件报告的 ABI 版本要落在这个范围里，预编译的产物才能给这个驱动用；ABI 0 与 `UINT64_MAX` 保留 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:968-982]；结构 [SDK: um/d3d12umddi.h:21445-21452] | `原文` |
| ABI 能力查询的两版结构 | `0118` 版 288 字节（64 位范围、编译器版本、应用配置版本），`0114` 版 264 字节（32 位范围）；两版按运行时给的 `DataSize` 区分 | 头文件的两节 [SDK: um/d3d12umddi.h:21310-21475]；本模块按 `sizeof` 分派，编译期断言钉住两个大小 | `原文` |
| 运行时什么时候要表类型 30 | 查不到。开发板实测现装运行不要这张表 | 见本文件"未在开发板上核对的项目" | `查不到` |

对实现的含义：

- 本驱动在 0096 表的四项上都写成按登记表分派的真函数（`d3d12_ext_features.c`），着色器缓存是登记表里恒报的一行。
  - `pfnGetSupportedExtendedFeatures` 报告 `D3D12DDI_FEATURE_0021_SHADERCACHING`（4）；`HighestAllowedFeatureNumber` 低于 4 时报告 0 个。视频扩展特性（2）报出时同时报告 2，次序 2、4。
  - `pfnGetSupportedExtendedFeatureVersions` 对特性 4 报告两个版本：1 与 3，由旧到新。
  - `pfnEnableExtendedFeature` 对特性 4、版本 1 或 3 返回 `S_OK`，并把设备上的启用标志置真、版本记进设备对象。
  - `pfnSetExtendedFeatureCallbacks` 对表类型 10 按启用的版本核对大小：版本 3 要求正好 24 字节，其余要求不小于 16 字节；复制对应那张表的函数指针进设备。
- 两个查询支持先查个数、再取数组的两次调用；报告 0 个时运行时不会调用后两项。
- 不在登记表里、本设备不报的特性号，版本表之外的版本，以及没有登记行的表类型，都按参数无效返回 `E_INVALIDARG`，各写一行原因（对象、字段与取值），同一原因之后只计数。
- 启用与交回调各写一行，带特性号、版本、表类型与表大小。

## 两个缓存回调的约定

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 取值回调的原型 | `HRESULT pfnShaderCacheGetValueCb(D3D12DDI_HRTDEVICE hRTDevice, D3D12DDI_HRTPIPELINESTATE hRTPSO, _In_ const D3D12DDI_SHADERCACHE_HASH *pPrecomputedHash, _In_reads_bytes_(KeyLen) const void *pKey, SIZE_T KeyLen, _Out_writes_bytes_opt_(*pValueLen) void *pValue, _Inout_ SIZE_T *pValueLen)` | [SDK: um/d3d12umddi.h:4248-4255] | `原文` |
| 存值回调的原型 | `HRESULT pfnShaderCacheStoreValueCb(hRTDevice, hRTPSO, _In_ const D3D12DDI_SHADERCACHE_HASH *pPrecomputedHash, _In_reads_bytes_(KeyLen) const void *pKey, SIZE_T KeyLen, _In_reads_bytes_(ValueLen) const void *pValue, SIZE_T ValueLen)` | [SDK: um/d3d12umddi.h:4256-4263] | `原文` |
| 回调表的布局 | `D3D12DDI_SHADERCACHE_CALLBACKS_0021` 依次是取值、存值两个函数指针 | [SDK: um/d3d12umddi.h:4265-4270] | `原文` |
| `0118` 版的回调表布局 | `D3D12DDI_SHADERCACHE_CALLBACKS_0118` 三个函数指针：取值、存值、未用；取值与存值改为带对象句柄与类型，一次收发两份值（目标代码与编译器元数据） | [SDK: um/d3d12umddi.h:21455-21469] | `原文` |
| 未用回调的调用时机 | 资料只写名字与参数，没有写在哪些情形下调用，也没有写"不应调用"的情形。本驱动按名字推断：一份值取回来了但没有用上时调用，告诉运行时可以释放。"没有用上"包括查验失败（含运行时没有这个键），也包括查验通过之后没有换用（图形两段配对不过或没能判定、取不到摘要、只命中一段，计算管线取不到摘要）；每份值调一次 | 头文件只有原型、标志枚举（只有 `D3D12DDI_SHADER_CACHE_UNUSED_VALUE_FLAG_NONE`）与回调表，没有注释 [SDK: um/d3d12umddi.h:21436-21469]；WDK 28000.2526、28000.1839、28000.1761 预览版与 28000.1 正式版四份 `d3d12umddi.h` 逐字节相同。本机 DDI 说明页快照（`ext-src/windows-driver-docs-ddi/`）按 `unusedvalue`、`UNUSED_VALUE`、`_0118` 搜过，没有命中；规格（`ext-src/DirectX-Specs/`）按 `UnusedValue`、`unused value`、`ShaderCacheUnused` 搜过，没有命中，`D3D12DeviceCacheStatistics.md` 只写运行时按查找结果统计命中与未命中 [参考: ext-src/DirectX-Specs/d3d/D3D12DeviceCacheStatistics.md:38-60]。微软的网页上这一回调、`D3D12DDI_SHADERCACHE_CALLBACKS_0118` 与标志枚举三页都回 404，`d3d12umddi.h` 的索引页只列 `0021` 版的回调 [参考: ext-src/ms-ddi-shadercache-unused/] | `查不到`（按名字与现有语义推断） |
| 元数据里放什么 | 编译器版本一类信息放元数据，不放目标代码，否则两份相同的二进制因版本不同而比较失败 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:360] | `原文` |
| 先取大小、再取值 | 是。`pValue` 为空且 `*pValueLen` 为 0 时，回调写出所需字节数；再以足够大的缓冲调一次取值。说明页这句的措辞不通顺（"should write the number of bytes needed for the data in a second call to it"），SAL 注解与 API 的 `FindValue` 写法支持这一读法 | "If **pValueLen** is set to zero and **pValue** is NULL, **pfnShaderCacheGetValueCb** should write the number of bytes needed for the data in a second call to it."（去掉了链接标记）[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_shadercachegetvalue_cb_0021.md:76]；"Call the function twice. The first time to retrieve the value's size, and the second time to retrieve the data." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12shadercachesession-findvalue.md:47] | `原文` |
| 缓冲不够 | 说明页仅写"缓冲太小时函数应当失败"，没有写返回码 | "Otherwise, if the buffer that **pValue** points to is too small, the function should fail." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_shadercachegetvalue_cb_0021.md:76] | `原文`（返回码 `查不到`） |
| 未命中的返回码 | 查不到。API 一侧应用自建的缓存会话未命中时返回 `DXGI_ERROR_NOT_FOUND`，键的哈希相同而键不同时返回 `DXGI_ERROR_CACHE_HASH_COLLISION`。DDI 回调是否同用这两个码，资料没有写 | 两个回调的说明页只写"成功返回 `S_OK`，否则返回错误码"（取值页第 80 行、存值页第 80 行）；API 侧见 `nf-d3d12-id3d12shadercachesession-findvalue.md` 第 83～84 行。搜过 `NOT_FOUND`、`COLLISION`、`CACHE_FULL` | `查不到` |
| 存值的失败码 | 查不到。API 一侧的 `StoreValue` 列了 `DXGI_ERROR_ALREADY_EXISTS`、`DXGI_ERROR_CACHE_HASH_COLLISION`、`DXGI_ERROR_CACHE_FULL` | [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12shadercachesession-storevalue.md:79-86]；存值回调的说明页没有列错误码 | `查不到` |
| 键与值的大小上限 | 查不到。API 一侧应用自建的缓存会话有上限：内存缓存缺省 1 KB、128 项，磁盘文件缺省 128 MB。运行时替驱动管的缓存用多大的上限，资料没有写 | [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_shader_cache_session_desc.md:67-81]；搜过 `KeyLen`、`MaximumValue`、`limit` | `查不到` |
| `pPrecomputedHash` 由谁算 | 由驱动算，作为回调的输入交给运行时。说明页写它是"用于查找与插入的哈希值"，没有规定算法 | 两个回调的 `pPrecomputedHash` 都是 `_In_` [SDK: um/d3d12umddi.h:4251]、[SDK: um/d3d12umddi.h:4259]；"contains the hash value to use for cache lookup" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_shadercachegetvalue_cb_0021.md:60] | `原文` |
| 与 `ShaderCodeHash` 是否同一个值 | 不要求相同。`D3D12DDIARG_CREATE_SHADER_0026.ShaderCodeHash` 是运行时在建着色器时交给驱动的 16 字节哈希，用途是"供着色器缓存查找"。驱动的键还要包含根签名、编译器版本与管线状态里的变体。因此，`pPrecomputedHash` 一般不能直接取 `ShaderCodeHash`。运行时怎样计算 `ShaderCodeHash` 查不到 | `ShaderCodeHash` 字段 [SDK: um/d3d12umddi.h:5550]；"a hash value to associate with the shader for shader cache lookup" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ns-d3d12umddi-d3d12ddiarg_create_shader_0026.md:77]；哈希结构说明页："a hash value based on the shader code and possibly other relevant data is computed" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ns-d3d12umddi-d3d12ddi_shadercache_hash.md:52]。推断链：两处都是 `D3D12DDI_SHADERCACHE_HASH`，但 `ShaderCodeHash` 只覆盖着色器代码 | `推断` |
| 在哪个调用里调回调 | 在 `pfnCreatePipelineState` 里同步调，`hRTPSO` 取这次调用传入的运行时管线状态句柄。建着色器（`pfnCreateShader`）没有运行时句柄，不能调回调 | 0021 起 `pfnCreatePipelineState` 多一个 `D3D12DDI_HRTPIPELINESTATE` 参数 [SDK: um/d3d12umddi.h:4111]，说明页写它"供驱动回调运行时时使用"："The handle of the pipeline state for the driver to use when it calls back into the runtime." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_create_pipeline_state_0021.md:68]。推断链：回调要 `hRTPSO`，驱动仅在这里得到它 | `推断` |
| 能否在任意线程调 | 查不到。应用可以在任意线程建管线状态，回调就发生在那个线程上（推断）。驱动在后台线程编译时能否调回调，资料没有写 | 搜过 `thread`、`synchron`；两个回调的说明页与规格都没有线程要求 | `查不到` |
| 回调表与 `hRTDevice` 的生存期 | 查不到。按 D3D12 句柄的一般规则，运行时设备句柄在设备销毁之前有效（推断）。回调表的内存是否在 `pfnSetExtendedFeatureCallbacks` 返回后仍有效，资料没有写 | 搜过 `lifetime`、`valid` | `查不到` |

对实现的含义：

- 驱动在 `pfnSetExtendedFeatureCallbacks` 里复制两个函数指针，不保存 `pTable`。这样不依赖回调表内存的生存期。
- 设备保存运行时设备句柄（建设备时已有）。
- 取值、存值仅在 `pfnCreatePipelineState` 里调用，`hRTPSO` 取这次调用的参数。
- 键由驱动定，要包含编译器版本、GPU 号、着色器代码与影响编译的管线状态。`pPrecomputedHash` 取键的摘要。
- 取值按两次调用：先取大小，再分配并取值。
- 任何失败都按未命中处理，仍然编译，不向应用返回错误。运行时对没有的键回 `DXGI_ERROR_NOT_FOUND`、对同键已有条目回 `DXGI_ERROR_ALREADY_EXISTS`，驱动按这两个码分别计未命中与条目已存在；其余失败按查询失败或存入失败计。
- 启用版本 3 时，值取回却没有用上就调未用回调，让运行时释放这份值：查验失败时在查缓存一侧调，查验通过而建管线状态没有换用时在放弃的判定处调，每份值一次。这是按回调名与本驱动的现有语义推断，不是 DDI 的规定。目标代码与元数据两份分开取，元数据里放编译器版本，版本一类的比较不访问目标代码。

## API 一侧的其它缓存机制

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| `SINGLE_PSO`（0x1） | 总是报告，不取决于驱动 | "This is always supported." [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_shader_cache_support_flags.md:63] | `原文` |
| `LIBRARY`（0x2） | 取决于驱动，说明页写"面向 Windows 10 周年更新的驱动支持"。DDI 能力查询里没有对应的位，运行时按什么判断查不到 | [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_shader_cache_support_flags.md:67]；在 `d3d12umddi.h` 搜过 `SHADER_CACHE_SUPPORT`、`LibrarySupport`、`CACHE_SUPPORT`，没有命中。详见[管线库的规则](../pipeline-library/platform.md) | `原文`（判断条件 `查不到`） |
| `AUTOMATIC_INPROC_CACHE`（0x4）、`AUTOMATIC_DISK_CACHE`（0x8） | 这两位表示"由系统管理的着色器缓存"，在内存或磁盘上存驱动的编译结果。驱动收下着色器缓存特性后，运行时才会报告这两位 | 说明页："an OS-managed shader cache that stores compiled shaders in memory"、"… on disk"（第 71、75 行）；规格写系统的着色器缓存组件 D3DSCache 的第一种用途是"替代硬件厂商自建的缓存，存驱动的编译结果" [参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:18-19]。推断链：驱动把编译结果交给系统缓存的唯一途径是表类型 10 的两个回调 | `推断` |
| `DRIVER_MANAGED_CACHE`（0x10） | 与 DDI 的 `DriverManagedShaderCachePresent` 对应：驱动在选项数据里报告真，运行时就报告这一位 | 规格写"给支持标志加一位表示驱动有自己的缓存……为此加 DDI：`DriverManagedShaderCachePresent`" [参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:175-199]；字段见 [SDK: um/d3d12umddi.h:10182]；API 位见 [SDK: um/d3d12.h:2651] | `原文` |
| `SHADER_CONTROL_CLEAR`（0x20）、`SHADER_SESSION_DELETE`（0x40） | 查不到这两位的说明与它们是否取决于驱动 | SDK 头有这两位 [SDK: um/d3d12.h:2652-2653]；API 说明页的枚举只列到 0x8，规格只列到 0x10。搜过 `SHADER_CONTROL_CLEAR`、`SHADER_SESSION_DELETE` | `查不到` |
| `CreateShaderCacheSession` | 不经驱动。应用自建的缓存会话由运行时与 D3DSCache 管理 | 规格："The only changes here will be to hook up the control API for `DRIVER_MANAGED` cache kinds to the driver." [参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:175] | `原文` |
| `ShaderCacheControl` 与 `pfnImplicitShaderCacheControl` | 应用对 `D3D12_SHADER_CACHE_KIND_FLAG_IMPLICIT_DRIVER_MANAGED` 调 `ShaderCacheControl` 时，运行时调驱动的 `pfnImplicitShaderCacheControl`，把关闭、恢复、清除三个标志交给驱动。这些请求是提示。仅在开发者模式下可用 | "The runtime calls **pfnImplicitShaderCacheControl** in response to an application request for cache control. These application requests are considered as hints to the driver." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_implicitshadercachecontrol_0080.md:58]；同页第 60 行："supported only in developer mode" | `原文` |
| `pfnImplicitShaderCacheControl` 的返回值 | 返回 `void`。规格写 `HRESULT`，与头文件不符，按头文件 | 头文件：`typedef void ( APIENTRY* PFND3D12DDI_IMPLICITSHADERCACHECONTROL_0080 )` [SDK: um/d3d12umddi.h:10192-10193]；规格 [参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:209] | `推断` |
| 报告真的条件 | 驱动报告 `DriverManagedShaderCachePresent` 为真时，设备核心表的 `pfnImplicitShaderCacheControl` 必须非空 | "When set TRUE, the driver must provide a non-NULL … callback function." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ns-d3d12umddi-d3d12ddi_d3d12_options_data_0080.md:146] | `原文` |
| 自动缓存是否正是经表类型 10 的回调 | 是。`IMPLICIT_D3D_CACHE_FOR_DRIVER` 一类缓存由 D3D12 管理，存驱动对应用着色器的编译结果；表类型 10 的回调把编译结果存进"驱动的着色器缓存"。两者是同一个缓存 | `KIND_FLAG_IMPLICIT_D3D_CACHE_FOR_DRIVER`："a cache that's managed by Direct3D 12 to store driver compilations of application shaders" [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_shader_cache_kind_flags.md:50]；回调说明页："store and retrieve compiled shader code or other shader-related data in the driver's shader cache" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_shadercachegetvalue_cb_0021.md:84]。推断链：两处说的都是存驱动编译结果、由运行时管理的缓存，资料没有第三种途径 | `推断` |

对实现的含义：

- 本驱动不报告 `DriverManagedShaderCachePresent`。理由：驱动不自己管缓存，编译结果交给运行时的缓存。
  - 选项查询现在先把整块输出清零，这个字段因此是假。
  - `pfnImplicitShaderCacheControl` 保持桩即可。
- `CreateShaderCacheSession` 与应用自建的缓存会话不需要驱动做任何事。
- 要让运行时报告 `AUTOMATIC_INPROC_CACHE`、`AUTOMATIC_DISK_CACHE`，驱动收下着色器缓存特性即可。收下之后运行时是否真的报告这两位，要在开发板上用 `CheckFeatureSupport(D3D12_FEATURE_SHADER_CACHE)` 核对。

## 微软示例驱动与本项目的回答

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 示例驱动填的表 | 示例驱动填的是 0020 版扩展特性表（表类型 8，三项），没有 `pfnSetExtendedFeatureCallbacks`。对表类型 27 落到 `default`，返回 `E_UNEXPECTED` | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:476-512]、[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12ExtendedFeaturesDdi.cpp:46-51] | `原文` |
| 示例驱动的两个查询 | 数组指针为空时把个数写成 0，返回 `S_OK`；给了数组时返回 `E_INVALIDARG` | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12ExtendedFeaturesDdi.cpp:3-36] | `原文` |
| 示例驱动的启用函数 | `pfnEnableExtendedFeature` 返回 `E_NOTIMPL` | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12ExtendedFeaturesDdi.cpp:38-44] | `原文` |
| 示例驱动的回调表 | 对表类型 10 返回 `E_UNEXPECTED`；整个示例没有收下 `SHADERCACHING` 的写法 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:493-503]；在示例目录搜过 `SHADERCACHING`、`ShaderCacheGetValue`、`SetExtendedFeatureCallbacks`，没有命中 | `原文` |
| 示例驱动怎样用 `ShaderCodeHash` | 建着色器时保存 `ShaderCodeHash`，下发计算任务时把它复制进命令，作为着色器的标识，不用于缓存 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Shader.cpp:11]、[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12CommandList.cpp:437] | `原文` |
| 本项目的回答 | 填的是 0096 版（表类型 27，四项）。两个查询在个数指针非空时报告一个特性与两个版本（`SHADERCACHING`、版本 1 与 3），给了数组且容量够时写入列表；个数指针为空时返回 `E_INVALIDARG`。`pfnEnableExtendedFeature` 收下特性 4 的版本 1 与 3，`pfnSetExtendedFeatureCallbacks` 按启用的版本收表类型 10 的 16 字节以上或 24 字节的表，其余特性号、版本与表类型返回 `E_INVALIDARG`。表类型 30 另填 `pfnShaderCacheGetCaps`，回答族名、ABI 范围、编译器版本与应用配置版本 | `d3d12_ext_features.c` 的四个分派函数与登记表里着色器缓存一行（`shader_cache_feature_enable`、`shader_cache_set_callbacks`）；`d3d12_asd.c` 的 `d3d12_asd_get_caps`；做法与取舍见[函数表](../../loading/ddi-tables/design.md)的"扩展特性表（表类型 27）"与"表大小" | `原文` |

对实现的含义：

- 示例驱动只能作为"报告 0 个特性"的参照，不能作为收下着色器缓存特性的参照。
- 收下特性的写法没有微软样例可抄，按上面两节的头文件原型与说明页写。

## 未在开发板上核对的项目

版本 3 的路径没有在开发板上核对。

- 开发板实测：现装运行时 `D3D12Core.dll` `10.0.26100.9457`、`d3d12.dll` 同版本、OS `10.0.26100.0`，对着色器缓存特性不查特性 4 的版本表，直接启用版本 1，`pfnFillDDITable` 也不要表类型 30。驱动报出 `[1, 3]` 之后运行时是否改行为，要在并入本改动的驱动包上运行一次 `-cache` 才能读出。
- 待核项，均在详细档（`RK_D3D12_VERBOSE=1`）的日志里：
  1. `pfnGetSupportedExtendedFeatureVersions` 收到特性 4 时给的容量，即运行时认识几个版本。
  2. `pfnEnableExtendedFeature` 收到的 `FeatureVersion`，是 1 还是 3。
  3. `pfnFillDDITable` 有没有要表类型 30，日志里有没有 `pfnShaderCacheGetCaps` 的行；有这一行时记下族名、ABI 范围与结构大小。
- 运行时启用的仍是 1 时，版本 3 的取值、存值与未用回调留待取得支持它的运行时之后再核对。版本 1 的路径与 `0114` 版结构的分派在电脑上由单测核对，见 [testing.md](testing.md)。

## 与 D3D11 前端的运行时着色器缓存对照

本项目 D3D11 前端已经接了运行时着色器缓存，做法见 [D3D11 着色器缓存的设计](../../../d3d11/optional/shader-cache/design.md)。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| D3D11 的接入方式 | 驱动在能力类型 155（`D3DWDDM2_2DDICAPS_SHADERCACHE`）里报告 `RequestRuntimeShaderCache` 为真。运行时随后经四个设备函数建会话、设当前会话、销毁会话。取值、存值与加减引用四个回调在建设备时交来的 `D3DWDDM2_2DDI_CORELAYER_DEVICECALLBACKS` 里 | [SDK: um/d3d10umddi.h:6299-6302]、[SDK: um/d3d10umddi.h:6985-7034]、[SDK: um/d3d10umddi.h:7612-7616] | `原文` |
| D3D12 的接入方式 | 驱动经扩展特性表报告并启用 `SHADERCACHING`，运行时经 `pfnSetExtendedFeatureCallbacks` 交回调：版本 1 是取值、存值两个，版本 3 另加未用回调。没有会话对象，没有加减引用 | 见本文件"扩展特性表与'着色器缓存'特性的协商"一节 | `推断` |
| 回调的第一个参数 | D3D11 是运行时会话句柄 `hCacheSession`。D3D12 是运行时设备句柄加运行时管线状态句柄 | [SDK: um/d3d10umddi.h:6969-6981]、[SDK: um/d3d12umddi.h:4248-4263] | `原文` |
| 键、值、大小查询 | 相同。哈希都是 16 字节的结构；键都是指针加长度；取值都是 `_Out_writes_bytes_opt_(*pValueLen)` 加 `_Inout_ SIZE_T *pValueLen`，都按"先取大小、再取值"两次调用 | 同上两处头文件；D3D11 的两段式调用见 [D3D11 着色器缓存的设计](../../../d3d11/optional/shader-cache/design.md)的"`pPrecomputedHash` 的要求"一节 | `原文` |
| 返回码 | 两边都只规定成功返回 `S_OK`，未命中与缓冲不够的码都没有规定 | 取值回调说明页第 80 行；D3D11 回调的说明页本机没有，D3D11 一侧的返回码按 `d3d10umddi.h` 的原型与 D3D11 前端的实现推出 | `推断` |
| 能沿用的部分 | 两次调用的取值协议；失败一律按未命中、仍然编译；`pPrecomputedHash` 取键摘要的前 16 字节、完整键作 `pKey` 的做法 | D3D11 前端的 `ShaderCache.cpp` 与 `pan_shader_cache.h` | `推断` |
| 不能沿用的部分 | 会话的建、设、销毁与加减引用：D3D12 没有会话。panfrost 屏上的钩子：D3D12 驱动不经 gallium 的屏编译，而是在 `pfnCreatePipelineState` 里经设备后端表的 `shader_compile` 编译（`d3d12_pipeline.c`）。键的变体部分：D3D11 用的是 `struct panfrost_shader_key`，D3D12 后端没有这个结构。钩子的上下文：D3D12 的回调要正在建的管线状态的运行时句柄，上下文要按每次建管线状态传入，不能按设备登记一次 | `d3d12_pipeline.c` 文件头注释；D3D11 的钩子见 [D3D11 着色器缓存的设计](../../../d3d11/optional/shader-cache/design.md)的"钩子"一节 | `推断` |

对实现的含义：

- D3D12 的着色器缓存另写一层，接在 `pfnCreatePipelineState` 调后端编译的位置：
  - 编译之前先取值，命中时用缓存的二进制。
  - 未命中时编译，再存值。
- 序列化的写法（长度前缀、先核对再分配）参照 D3D11 的 `pan_shader_cache.h`。
- 键与值的内容按后端编译结果的结构重写。
