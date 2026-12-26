# 着色器缓存回调的接口

上级：[着色器缓存回调](README.md)。本文件列设备上的状态、扩展特性表与回调表的入口、键与条目头的字段、原因码、查与存的函数、日志行。做法与理由见 [design.md](design.md)，外部规则见 [platform.md](platform.md)。

## 设备上的状态

`d3d12_device.h` 的设备结构末尾有两项：

| 字段 | 类型 | 内容 |
|---|---|---|
| `shader_cache_enabled` | `bool` | 已启用时为真；建设备时随对象清零，只由扩展特性登记表里着色器缓存一行的启用函数写（收下特性 4 版本 1 或 3 时调） |
| `shader_cache_callbacks` | `D3D12DDI_SHADERCACHE_CALLBACKS_0021` | 版本 1 的回调表按值副本（两个函数指针） |
| `shader_cache_callbacks_0118` | `D3D12DDI_SHADERCACHE_CALLBACKS_0118` | 版本 3 的回调表按值副本（三个函数指针，含未用回调） |
| `ext_feature_version[4]` | `UINT32` | 启用的着色器缓存特性版本：0 未启用、1 版本 1、3 版本 3 |

- 扩展特性表的四个函数与登记表在 `d3d12_ext_features.c`；启用调用把版本记进 `ext_feature_version[4]`，查与存按它选回调表。
- 三项只由扩展特性表的两个函数写，运行时在建出设备之后各调用一次，此后不再调用，因此不加锁。
- 没交来回调表时函数指针为空，即使启用标志为真也不会调空指针；查与存都按未命中处理。启用版本 3 时三项回调缺一项，缓存即按不可用处理。

## 扩展特性表（表类型 27，0096 版）

原型 [SDK: um/d3d12umddi.h:11875-11885]、[SDK: um/d3d12umddi.h:4079-4101]。四个函数按扩展特性登记表分派，着色器缓存是其中一行（特性 4，版本表 `[1, 3]`，恒报，回调表类型 10）；登记表的通用规则见[函数表](../../loading/ddi-tables/design.md)的"扩展特性表（表类型 27）"。下表是着色器缓存相关的答复：

| 入口 | 收到的参数 | 行为 |
|---|---|---|
| `pfnGetSupportedExtendedFeatures` | `hDevice`、`HighestAllowedFeatureNumber`、`puFeatures`、`pFeatures` | `puFeatures` 为空时返回 `E_INVALIDARG`。上限低于 4 时把个数写 0、返回 `S_OK`。`pFeatures` 为空时把个数写 1、返回 `S_OK`。容量小于个数时返回 `E_INVALIDARG`。其余情形写入特性号 4、个数 1、返回 `S_OK`。视频扩展特性（特性 2）报出时个数是 2，次序 2、4 |
| `pfnGetSupportedExtendedFeatureVersions` | `hDevice`、`Feature`、`puFeatureVersions`、`pFeatureVersions` | 个数指针为空时返回 `E_INVALIDARG`。特性号不是 4 时把个数写 0、返回 `S_OK`。数组为空时把个数写 2、返回 `S_OK`。容量小于 2 时返回 `E_INVALIDARG`。其余情形写入 `D3D12DDI_FEATURE_VERSION_SHADERCACHE_0021_0`（1）与 `D3D12DDI_FEATURE_VERSION_SHADERCACHE_0118_0`（3），由旧到新，个数 2、返回 `S_OK` |
| `pfnEnableExtendedFeature` | `hDevice`、`Feature`、`FeatureVersion` | 特性 4 收版本 1 与 3。特性号不在登记表里、本设备不报或版本不在版本表里时返回 `E_INVALIDARG`。设备为空返回 `E_INVALIDARG`。收下时把版本记进 `ext_feature_version[4]`、置 `shader_cache_enabled`、返回 `S_OK` |
| `pfnSetExtendedFeatureCallbacks` | `hDevice`、`Table`、`pTable`、`TableSize` | 只有表类型 10 有登记行，其余表类型返回 `E_INVALIDARG`。设备为空返回 `E_INVALIDARG`。启用版本 3 时 `pTable` 为空或 `TableSize` 不等于 `sizeof(D3D12DDI_SHADERCACHE_CALLBACKS_0118)`（24 字节）返回 `E_INVALIDARG`；否则按版本 1 的规则收 `TableSize` 不小于 `sizeof(D3D12DDI_SHADERCACHE_CALLBACKS_0021)`（16 字节）的表。收下时把整张表复制进设备、返回 `S_OK` |

- 两个查询都支持"先取个数、再取列表"的两次调用。报告 0 个或 0 个版本时运行时不会调用后两项。
- 拒绝的次序：特性号、版本或表类型先判，设备指针后判；几种拒绝都返回 `E_INVALIDARG`，原因写在各自的日志行里。
- 开发板实测：现装运行时（`D3D12Core.dll` `10.0.26100.9457`）不查特性 4 的版本表，直接启用版本 1，只交表类型 10 的 16 字节以上回调表，也不要求表类型 30 的函数表。版本 3 的路径因此在现装运行时上走不到，判定与待核项见 [platform.md](platform.md) 的"未在开发板上核对的项目"。`E_INVALIDARG` 的几个分支在开发板上同样走不到。
- 拒绝只写一行原因（对象、字段与取值），同一原因之后只计数。

## ABI 能力查询（表类型 30）

表类型 30（`D3D12DDI_TABLE_TYPE_0114_SHADERCACHE_FUNCS`，取值 30）是着色器缓存的函数表，`0118` 版是 `D3D12DDI_SHADERCACHE_FUNCS_0118`，一个入口 `pfnShaderCacheGetCaps`，8 字节 [SDK: um/d3d12umddi.h:2525]、[SDK: um/d3d12umddi.h:21471-21475]。填表不看特性 4 的启用状态：运行时先要表还是先启用特性，两种次序都能工作。

| 项 | 内容 |
|---|---|
| 入参 | `D3D12DDIARG_SHADERCACHE_GETCAPS`：`Type`、`pInfo`、`pData`、`DataSize`，64 位下 32 字节 |
| `Type` 的取值 | 只有 `D3D12DDICAPS_TYPE_SHADERCACHE_ABI_SUPPORT`（0） |
| `DataSize` 的两版 | `D3D12DDI_SHADERCACHE_ABI_SUPPORT_DATA_0118` 288 字节；`D3D12DDI_SHADERCACHE_ABI_SUPPORT_DATA`（`0114` 版）264 字节 |
| `0118` 版回答 | 族名（128 个 `WCHAR`）、64 位的 ABI 最小与最大版本、编译器版本、应用配置版本 |
| `0114` 版回答 | 族名、32 位的 ABI 最小与最大版本；这一版的结构没有编译器版本与应用配置版本 |
| 拒绝 | 设备为空、参数为空、`Type` 不是 0、`DataSize` 不是两版之一、`pData` 为空：`E_INVALIDARG`。设备没有适配器硬件事实，或产品号不在族名表里：`E_FAIL`，原因行写出 GPU 号与产品号 |
| 回答的取值 | 族名按 GPU 号的产品号查表（`0xa867` 为 `Mali-G610`，表里只有这一项）；ABI 最小与最大都等于缓存值的头格式版本；编译器版本取 `d3d12_version.h` 的四段；应用配置版本 0 |

- 两版结构都回答的理由：只认识 `0114` 版的运行时不交 288 字节，交 264 字节；按 `DataSize` 分派，两种运行时的答复各自完整。
- 原因行按"同一原因只写第一次"，写在 `d3d12umd-<进程号>.log` 里，行首 `pfnShaderCacheGetCaps:`。

## 回调表（表类型 10）

按启用的版本交来两张表之一。

版本 1 的表 `D3D12DDI_SHADERCACHE_CALLBACKS_0021` 依次是取值、存值两个函数指针 [SDK: um/d3d12umddi.h:4265-4270]：

| 字段 | 原型 |
|---|---|
| `pfnShaderCacheGetValueCb` | `HRESULT (hRTDevice, hRTPSO, _In_ const D3D12DDI_SHADERCACHE_HASH *pPrecomputedHash, _In_reads_bytes_(KeyLen) const void *pKey, SIZE_T KeyLen, _Out_writes_bytes_opt_(*pValueLen) void *pValue, _Inout_ SIZE_T *pValueLen)` [SDK: um/d3d12umddi.h:4248-4255] |
| `pfnShaderCacheStoreValueCb` | `HRESULT (hRTDevice, hRTPSO, _In_ const D3D12DDI_SHADERCACHE_HASH *pPrecomputedHash, _In_reads_bytes_(KeyLen) const void *pKey, SIZE_T KeyLen, _In_reads_bytes_(ValueLen) const void *pValue, SIZE_T ValueLen)` [SDK: um/d3d12umddi.h:4256-4263] |

版本 3 的表 `D3D12DDI_SHADERCACHE_CALLBACKS_0118` 24 字节，取值与存值两个回调换成带对象句柄与类型的原型，一次取或存两份值，另加未用回调 [SDK: um/d3d12umddi.h:21455-21469]：

| 字段 | 原型 |
|---|---|
| `pfnShaderCacheGetValueCb` | `HRESULT (hRTDevice, D3D12DDI_HANDLE_AND_TYPE hRTObject, _In_reads_bytes_(KeyLen) const void *pKey, SIZE_T KeyLen, D3D12DDI_SHADER_CACHE_GET_VALUE_FLAGS Flags, D3D12DDI_SHADER_CACHE_VALUE *pObjectCode, D3D12DDI_SHADER_CACHE_VALUE *pCompilerMetadata, PFND3D12DDI_SHADERCACHEALLOCATIONFUNC pCallbackFunc, void *pContext)` |
| `pfnShaderCacheStoreValueCb` | `HRESULT (hRTDevice, D3D12DDI_HANDLE_AND_TYPE hRTObject, const void *pKey, SIZE_T KeyLen, const D3D12DDI_SHADER_CACHE_VALUE *pObjectCode, const D3D12DDI_SHADER_CACHE_VALUE *pCompilerMetadata)` |
| `pfnShaderCacheUnusedValueCb` | `HRESULT (hRTDevice, D3D12DDI_HANDLE_AND_TYPE hRTObject, const void *pKey, SIZE_T KeySize, D3D12DDI_SHADER_CACHE_UNUSED_VALUE_FLAGS Flags)` |

- 版本 3 的两份值各按"先空指针取长度、再取值"两步取：一次调用把两份的长度都取回，再一次取两份值。`pCallbackFunc` 与 `pContext` 传空，缓冲由驱动自己分配。
- 未用回调在取回的值没有用上时调用，每份值一次，标志只有一个取值 `NONE`。调用时机有两处：查缓存时值查验失败（含运行时没有这个键），在 `d3d12_shader_cache_lookup` 内部调；值查验通过而建管线状态没有换用（图形两段配对不过或没能判定、取不到摘要、只命中一段，计算管线取不到摘要），在建管线状态的判定处经 `d3d12_shader_cache_note_value_unused` 调。版本 1 不调。调用条件见 [design.md](design.md) 的"0118 版的两份值"。

驱动调用时交给运行时的四项（版本 1）：

| 参数 | 取值 |
|---|---|
| `hRTDevice` | 建设备时保存的运行时设备句柄 |
| `hRTPSO` | 建着色器时还没有运行时管线状态对象，按空值传（全 0 的结构） |
| `pPrecomputedHash` | 键的前 16 字节，即 `ShaderCodeHash` |
| `pKey`、`KeyLen` | 整份 1884 字节的键与它的长度 |

版本 3 的 `hRTObject` 填建管线状态的运行时句柄与 `D3D12DDI_HT_PIPELINE_STATE`；建着色器阶段还没有这个句柄，缓存也只在建管线状态时接入。

## 回调的返回码

运行时的两个回调按应用接口 `ID3D12ShaderCacheSession::FindValue` 与 `StoreValue` 的说明分两类：没有这个键与键已有条目是正常结果，其余才是失败 [参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:140-141]、[参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12shadercachesession-findvalue.md]、[参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12shadercachesession-storevalue.md]。

| 回调 | 返回码 | 驱动的处理 | 计数 |
|---|---|---|---|
| `pfnShaderCacheGetValueCb`（第一次，无缓冲） | `DXGI_ERROR_NOT_FOUND`（`0x887A0002`，开发板实测） | 普通的未命中，不写原因行，不再调用第二次 | `misses` |
| `pfnShaderCacheGetValueCb`（第二次，带缓冲） | `DXGI_ERROR_NOT_FOUND`（第一次报出了长度、取值时没有这个键） | 与第一次同一条规则：按未命中返回，不再核头、不写原因行 | `misses` |
| `pfnShaderCacheGetValueCb`（任一次） | 其余失败码（例如 `E_FAIL` `0x80004005`） | 未命中，写一行原因 | `lookup_failures` |
| `pfnShaderCacheStoreValueCb` | `S_OK` | 存入成功 | `stores` |
| `pfnShaderCacheStoreValueCb` | `DXGI_ERROR_ALREADY_EXISTS`（`0x887A0036`，开发板实测；同键的条目已存在） | 条目已存在，本次的值不写入，不写原因行 | `stores` |
| `pfnShaderCacheStoreValueCb` | 其余失败码 | 返回失败，写一行原因 | `store_failures` |
| `pfnShaderCacheUnusedValueCb`（版本 3） | `S_OK` 或其余失败码 | 返回值只进日志；失败时写一行原因（`hr`、设备与键长，查验失败与命中后放弃两处共用同一原因，只写第一次），未用通知不影响本次按未命中编译 | 不计数 |

- `DXGI_ERROR_NOT_FOUND` 与 `DXGI_ERROR_ALREADY_EXISTS` 的取值见 [SDK: shared/winerror.h:58957-58963、59299-59305]。
- 回调成功而报出的长度是 0 也按普通的未命中计（`misses`），不写原因行；真实运行时对没有的键回 `DXGI_ERROR_NOT_FOUND`。
- 详细档（`RK_D3D12_VERBOSE=1`）下，每次查询与每次存入各写一行 `d3d12_shader_cache_lookup: stage <n> key digest <16 位十六进制>` 或 `d3d12_shader_cache_store: stage <n> key digest <…>`（见 [design.md](design.md) 的"查缓存"一节）。

## 键

键总长 1884 字节，七部分按固定次序拼。段与偏移：

| 偏移 | 宽度 | 内容 |
|---|---|---|
| 0 | 16 | `ShaderCodeHash` |
| 16 | 8 | 码流字节数 |
| 24 | 8 | 根签名布局的哈希 |
| 32 | 1 | 阶段（0 像素、1 顶点、`0xFF` 计算） |
| 33 | 1 | 点拓扑（1/0） |
| 34 | 1 | 双源混合（1/0） |
| 35 | 1 | 填充模式（线框 1、实心 0；计算写 0）、覆盖掩码加宽（0x80）、深度范围测试（0x40）、深度范围测试且深度写打开（0x20） |
| 36 | 4 | 采样数 |
| 40 | 4 | 输入项数 |
| 44 | 896 | 输入表（32 项 × 28 字节） |
| 940 | 4 | 输出项数 |
| 944 | 896 | 输出表（32 项 × 28 字节） |
| 1840 | 32 | 编译器标识的构建串 |
| 1872 | 12 | dxil-spirv 版本（主、次、修订） |

- 一项输入或输出占 28 字节：7 个 32 位字段（系统值、寄存器、掩码、分量类型、最小精度、位置号、分量）。
- 图形阶段的两个枚举值是像素 0、顶点 1，计算着色器记 `0xFF`，三者不重复。
- 填充模式一位属于图形阶段的状态段（32～39）：图形两段的键都按管线状态的 `FillMode` 写，计算着色器写 0。同一字节的 0x80 是覆盖掩码加宽，0x40 是深度范围测试，0x20 是深度范围测试且深度写打开（只在 0x40 置位时出现）；计算着色器这一字节写 0。
- 键的总长由编译期断言钉住；改格式时版本号加一并同时改断言与本文。

## 条目头

| 偏移 | 宽度 | 内容 |
|---|---|---|
| 0 | 4 | 魔数 `0x314B3244`（`D`、`2`、`K`、`1`） |
| 4 | 4 | 格式版本（当前 6，`D3D12_CACHE_FORMAT_VERSION`） |
| 8 | 4 | 键长（1884） |
| 12 | 1884 | 键的完整副本 |
| 1896 | 4 | 配对记录的种类（`D3D12_CACHE_HEADER_OFF_PAIR_KIND`） |
| 1900 | 4 | 配对记录的 noperspective 掩码（`D3D12_CACHE_HEADER_OFF_PAIR_NOPERSPECTIVE`） |

头总长 1904 字节，所有字段小端。管线库的头用另一个魔数 `0x314C3244`（`D`、`2`、`L`、`1`），两者不能互相认作对方的头；库的格式版本 `D3D12_CACHE_LIBRARY_VERSION` 是 3，与条目头的版本各自独立（见[管线库的设计](../pipeline-library/design.md)）。

| 写入函数 | 写出的配对记录 |
|---|---|
| `d3d12_cache_header_write_pair(dst, size, key, record)` | 按 `record`；`record` 为空时种类 0、掩码 0 |
| `d3d12_cache_header_write(dst, size, key)` | 种类 0、掩码 0 |
| `d3d12_cache_metadata_write_pair(…, record)` | 同 `d3d12_cache_header_write_pair`，后接编译器版本 |
| `d3d12_cache_metadata_write(…)` | 种类 0、掩码 0（编译器插件与本驱动都不用它写顶点段，两处都用 `d3d12_cache_metadata_write_pair`） |

`d3d12_cache_header_read_pair` 读回记录；`d3d12_cache_header_check` 不核记录。

`0118` 版的元数据值 = 同一个条目头加编译器版本 8 字节（小端），总长 1912 字节。目标代码另存一份值，只有 PanVK 的序列化字节，不带条目头。

| 值 | 偏移 | 宽度 | 内容 |
|---|---|---|---|
| 元数据 | 0 | 1904 | 条目头（魔数、格式版本、键长、键的完整副本、配对记录） |
| | 1904 | 8 | 编译器版本（`d3d12_asd_compiler_version` 的四段数） |
| 目标代码 | 0 | 序列化长度 | PanVK 的序列化字节 |

## 原因码

`d3d12_cache_check` 的 13 个取值与日志里的英文写法：

| 值 | 枚举名 | 日志里的写法 | 含义 |
|---|---|---|---|
| 0 | `D3D12_CACHE_CHECK_OK` | `ok` | 通过 |
| 1 | `D3D12_CACHE_CHECK_NO_DATA` | `data is NULL` | 数据指针为空 |
| 2 | `D3D12_CACHE_CHECK_NO_KEY` | `key is NULL` | 期望的键为空 |
| 3 | `D3D12_CACHE_CHECK_NO_IDENTITY` | `compiler or device identity is NULL` | 期望的编译器或设备标识为空 |
| 4 | `D3D12_CACHE_CHECK_SHORT_HEADER` | `header is shorter than the fixed fields` | 连头本身都不满 |
| 5 | `D3D12_CACHE_CHECK_BAD_MAGIC` | `magic is not the driver's` | 魔数不是本驱动的 |
| 6 | `D3D12_CACHE_CHECK_BAD_VERSION` | `format version differs` | 格式版本不同 |
| 7 | `D3D12_CACHE_CHECK_BAD_KEY_LENGTH` | `key length differs` | 头里记的键长不同 |
| 8 | `D3D12_CACHE_CHECK_SHORT_KEY` | `key copy is truncated` | 头满，但键的副本被截断 |
| 9 | `D3D12_CACHE_CHECK_KEY_MISMATCH` | `key differs` | 键的副本与期望的键不同 |
| 10 | `D3D12_CACHE_CHECK_BAD_COMPILER` | `compiler identity differs` | 编译器标识不同 |
| 11 | `D3D12_CACHE_CHECK_BAD_DEVICE` | `device identity differs` | 设备标识不同 |
| 12 | `D3D12_CACHE_CHECK_BAD_ENTRY_COUNT` | `entry count is out of range` | 条目数超过上限 |

- 条目头的校验用到 0～9：`NO_DATA`、`NO_KEY`，以及长度、魔数、格式版本、键长、键的副本与整份键的比对；10～12 只由管线库的头用到。
- 校验次序固定：魔数、格式版本、键长、键的完整副本（先查副本是否被截断，再逐字节比对）。魔数与版本同时不符时返回魔数那一项。

## 配对记录与配对判定

`d3d12_cache_rules.h` 的定义：

| 名称 | 取值或字段 | 含义 |
|---|---|---|
| `D3D12_CACHE_PAIR_NONE` | 0 | 没有配对记录：像素段、计算着色器、不记配对的写入方 |
| `D3D12_CACHE_PAIR_VERTEX_DYNAMIC` | 1 | 顶点段，编译时没有片元段，noperspective 掩码未固化 |
| `D3D12_CACHE_PAIR_VERTEX_FIXED` | 2 | 顶点段，掩码按一起编的片元段固化，取值在记录的掩码里 |
| `struct d3d12_cache_pair_record` | `kind`、`noperspective` | 条目头偏移 1896 起的 8 字节；掩码第 i 位是 `VARYING_SLOT_VAR0 + i` |
| `D3D12_CACHE_PAIR_SLOTS` | 32 | 判定看的一般 varying 槽数 |
| `struct d3d12_cache_stage_interface` | `vertex_written`、`pixel_read`、`vertex_bits[32]`、`pixel_bits[32]`、`pixel_noperspective`、`has_pixel` | 一对着色器对象的接口：两段用到的槽、每槽的分量位宽（16 或 32，不用时 0）、像素段的掩码、有没有片元段 |
| `struct d3d12_cache_pair_result` | `check`、`slot`、`vertex_value`、`pixel_value` | 判定结果：结果码、槽号（仅 `SLOT_WIDTH`）、两边的取值 |

`d3d12_cache_pair_check(vertex_record, iface)` 的结果码（`d3d12_cache_pair_check_name` 给出英文写法）：

| 值 | 枚举名 | 英文写法 | 含义 | 两边的取值 |
|---|---|---|---|---|
| 0 | `D3D12_CACHE_PAIR_OK` | `ok` | 相容 | 0 |
| 1 | `D3D12_CACHE_PAIR_NO_INPUT` | `no record or interface` | 记录或接口为空 | 0 |
| 2 | `D3D12_CACHE_PAIR_NOPERSPECTIVE` | `NOPERSPECTIVE` | 固化的掩码与像素段的掩码不同 | 顶点段的掩码、像素段的掩码 |
| 3 | `D3D12_CACHE_PAIR_SLOT_WIDTH` | `SLOT_WIDTH` | 两段都用到的槽，分量位宽不同 | 两边的位宽；`slot` 是 `VAR` 的序号 |
| 4 | `D3D12_CACHE_PAIR_BAD_RECORD` | `BAD_RECORD` | 记录的种类不在 0～2 之内 | 顶点一项是记录的种类 |

- 判定次序：空参数、种类越界、没有片元段（相容）、`VERTEX_FIXED` 时比掩码、从 `VAR0` 起逐槽比位宽。两处都不符时报 `NOPERSPECTIVE`；多个槽不符时报槽号最小的。

## 编译器标识与设备标识

| 结构 | 字段 | 取值 |
|---|---|---|
| `d3d12_cache_compiler_id` | `build_id[32]` | `PACKAGE_VERSION`（mesa 根 `meson.build` 的全局 `-D`，内容为 `VERSION` 文件），定长区尾部写 0 |
|  | `dxil_spirv_version[3]` | 取自生成头 `d3d12_dxil_spirv_version.h` 的 `D3D12_DXIL_SPV_API_VERSION_MAJOR`、`MINOR`、`PATCH`（`d3d12/meson.build` 配置时从翻译库头 `dxil_spirv_c.h` 的三个 `DXIL_SPV_API_VERSION_*` 宏取出；本档 2、77、0） |
| `d3d12_cache_device_id` | `arch`、`gpu_id`、`variant`、`reserved` | 建设备时读下的 GPU 参数；架构号由 `d3d12_arch_from_gpu_id` 换算；保留位写 0 |

- 编译器标识的两项任何一项变化都不命中。PanVK 着色器二进制自己的格式版本不在这一项：序列化的着色器前面有运行时的头，读回时另核一遍。
- `build_id` 的取值是 mesa 的 `VERSION` 文件（本档 `26.0.8`），mesa 根 `meson.build` 的 `-DPACKAGE_VERSION` 用 `meson.project_version()`；驱动包的构建号不在其中，`dxil_spirv_version` 也不随生成的驱动包变化。只换驱动包的构建号时编译器标识不变，同一个键仍指向旧条目。
- 运行时的隐式驱动缓存另有按驱动版本的划分：`D3D12_SHADER_CACHE_FLAG_DRIVER_VERSIONED` 的说明是缓存按所用驱动分开存放、在多 GPU 的每块适配器上并排保存 [参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:121]。编译器标识的两项是编译期取值（mesa 的 `VERSION` 文件为 `26.0.8`、dxil-spirv 的 API 版本为 `2.77.0`），两个构建号不同的驱动包相同。开发板实测换包后第一次仍全部未命中：这项未命中不能由编译器标识解释，要看运行时是否按驱动版本另起一份缓存。
- 设备标识只由管线库的头使用：着色器缓存的值不带设备标识，运行时的缓存按设备分开。

## 查、存与计数

原型见 `d3d12_shader_cache.h`。

| 函数 | 作用 | 返回 |
|---|---|---|
| `d3d12_shader_cache_lookup(dev, key, out_shader)` | 启用缓存时先取长度再取值，核条目头与键，再把后面的序列化字节读回成着色器对象；启用版本 3 时一次查询两份长度、取两份值，先核元数据的头、键与编译器版本，再反序列化目标代码 | 读出对象时回真并经 `out_shader` 交出（对象归调用方，用 `panvk_d3d12_internal_shader_destroy` 拆）；没有启用、没有这个键（含运行时回 `DXGI_ERROR_NOT_FOUND`）或任一失败回假并把 `out_shader` 写空；版本 3 的每一处未命中另调一次未用回调 |
| `d3d12_shader_cache_store(dev, key, shader)` | 在调用线程序列化与加 `D2K1` 条目头后，经 `d3d12_bgp_submit` 交运行时后台线程调存值回调，未排队时在调用线程同步执行；版本 3 另写一份元数据，一次回调交两份值 | 成功排队到后台处理时回真（并计入 `deferred_stores`，后续由后台线程计 `stores` 或 `store_failures`）；同步执行时回调成功或回 `DXGI_ERROR_ALREADY_EXISTS`（同键条目已存在）回真；其余失败或未启用回假 |
| `d3d12_shader_cache_lookup_paired(dev, hRTPipelineState, key, out_shader, out_record)` | 同 `d3d12_shader_cache_lookup`，命中时另经 `out_record` 交出条目头里的配对记录；图形路径的顶点段用它 | 同上；未命中时记录写成种类 0、掩码 0 |
| `d3d12_shader_cache_store_paired(dev, hRTPipelineState, key, shader, record)` | 同 `d3d12_shader_cache_store`，条目头写 `record`；图形路径的顶点段用它 | 同上 |
| `d3d12_shader_cache_note_hits_discarded(dev, stage_hits, pair_mismatch)` | 图形两段都命中却没有换用、按未命中重编时调用（配对不相容，或取不到接口、`NO_INPUT`、`BAD_RECORD` 等没能判定）：把已计的 `stage_hits` 次命中移到 `misses`；`pair_mismatch` 为真（判定为不相容）时 `pair_mismatches` 再加一 | 无；这台设备还没有计数表项时什么也不做 |
| `d3d12_shader_cache_note_value_unused(dev, hRTPipelineState, key)` | 查询命中、建管线状态却没有换用这份值时调用（图形两段配对不过或没能判定、取不到摘要、只命中一段，计算管线取不到摘要），每份被放弃的值一次：启用版本 3 且三项回调齐全时调一次未用回调，`hRTObject` 为 `{hRTPipelineState.handle, D3D12DDI_HT_PIPELINE_STATE}`、`Flags` 为 `NONE` | 无；版本 1、未启用缓存、`dev` 或 `key` 为空时什么也不做；回调失败时写一行原因，不计数 |
| `d3d12_shader_cache_counts(dev, out)` | 取一台设备的计数快照 | `dev` 为空或没有这台设备时清零 |
| `d3d12_shader_cache_finish(dev)` | 设备销毁路径调用（在 `d3d12_bgp_finish` 之后）：这台设备有过缓存活动时写一行汇总，随后清零 | 无 |
| `d3d12_shader_cache_live_items_for_test()` | 单测辅助：返回当前尚未释放的存入项与值缓冲堆分配块总数 | 非负 `int32_t` 计数 |

计数的 9 项（均按 64 位原子原语维护）：

| 字段 | 含义 |
|---|---|
| `lookups` | 咨询过运行时的查询次数（含命中、未命中与查失败） |
| `hits` | 命中并读出着色器对象的次数 |
| `misses` | 没有读出对象的次数：普通未命中，含运行时回 `DXGI_ERROR_NOT_FOUND` 的键；另含图形两段都命中却没有换用（配对不符或没能判定）而从 `hits` 移来的段 |
| `stores` | 存入成功（回调返回成功，或回 `DXGI_ERROR_ALREADY_EXISTS` 表示同键的条目已存在）的次数 |
| `lookup_failures` | 取值、校验或反序列化失败的次数（`DXGI_ERROR_NOT_FOUND` 不计入） |
| `store_failures` | 序列化或存值回调失败的次数（`DXGI_ERROR_ALREADY_EXISTS` 不计入） |
| `disabled` | 未启用缓存或没有交回调、按未命中跳过的次数 |
| `deferred_stores` | 经 `d3d12_bgp_submit` 成功提交给运行时后台处理队列的存入次数 |
| `pair_mismatches` | 图形两段都命中、配对判定不相容（`NOPERSPECTIVE` 或 `SLOT_WIDTH`）而重编的管线状态个数（这些段的命中已移到 `misses`）；取不到接口、`NO_INPUT` 与 `BAD_RECORD` 不计 |

## 后端表的三个入口

命中时着色器对象由反序列化建出，编译摘要要另取；两段的接口供配对判定用。设备后端表的 shader 子表有三项（`d3d12_shader_backend.h`）：

| 入口 | 作用 | 返回 |
|---|---|---|
| `shader_cache_info(dev, shader, out_info)` | 从读回的 PanVK 着色器取回计算路径的摘要（工作组、共享内存、二进制字节数） | 取到 `S_OK`；设备或逻辑设备不在、着色器为空、阶段不对、出参为空时 `E_FAIL`（原因由 PanVK 一侧写） |
| `gfx_shader_cache_info(dev, vertex_shader, fragment_shader, out_info)` | 从读回的两段着色器取回图形路径的摘要（两段二进制与共享内存、有没有片元段、写点大小、写内存的各位、片元段的五项） | 同上 |
| `gfx_shader_pair_interface(dev, vertex_shader, fragment_shader, out)` | 从一对着色器（刚编出的或读回的）取 `struct d3d12_cache_stage_interface`：顶点段硬件变体写的一般 varying 槽与位宽、片元段读的槽与位宽、片元段的 noperspective 掩码；`fragment_shader` 可为空，此时 `has_pixel` 为假 | 取到 `S_OK`；设备或逻辑设备不在、顶点段为空、阶段不对、出参为空时 `E_FAIL` 并写一行原因 |

- 前端不读 PanVK 的结构，摘要与接口只经这三项取回。前两项缺席或返回失败时该条目按未命中处理，原因由调用方写一行；第三项缺席或失败时，查缓存一侧两段按未命中，存缓存一侧两段都不存，原因行见"日志行"。
- 图形一项的 `vertex_stores_and_atomics` 取内部逻辑设备当前的启用特性：反序列化已核过编译环境，命中时与编译那一刻相同。

## 日志行

| 行 | 何时写 | 关键字段 |
|---|---|---|
| `pfnGetSupportedExtendedFeatures: device <地址> HighestAllowedFeatureNumber=<号> *puFeatures in=<个数>: report <个数> feature(s), first=<特性号> (count only)` 与同形的 `wrote <个数> feature(s), first=<特性号>` | 第一次报告特性（两段式的两段） | 设备、上限、个数、第一个特性号 |
| `pfnGetSupportedExtendedFeatureVersions: device <地址> Feature=4: 1 version(s), first=1 (count only)` 与同形的 `wrote 1 version(s), first=1` | 第一次报告版本 | 设备、特性号、个数、版本 |
| `pfnEnableExtendedFeature: device <地址> Feature=4 Version=1: enabled` 与 `pfnEnableExtendedFeature: shader caching feature (4) version 1 enabled on device <地址>, the shader cache callbacks come next` | 第一次收下特性 | 设备、特性号、版本 |
| `pfnSetExtendedFeatureCallbacks: device <地址> Table=10 TableSize=<字节数>: passed to feature 4` | 回调表交给着色器缓存一行 | 设备、表类型、表大小 |
| `pfnSetExtendedFeatureCallbacks: device <地址> stored D3D12DDI_SHADERCACHE_CALLBACKS_0021: …` | 第一次收下版本 1 的回调表 | 设备、两个函数指针是否为空、表类型、表大小 |
| `pfnSetExtendedFeatureCallbacks: device <地址> stored D3D12DDI_SHADERCACHE_CALLBACKS_0118: pfnShaderCacheGetValueCb=<set 或 NULL> pfnShaderCacheStoreValueCb=<set 或 NULL> pfnShaderCacheUnusedValueCb=<set 或 NULL>, Table=10 TableSize=24` | 第一次收下版本 3 的回调表 | 设备、三个函数指针是否为空、表类型、表大小 |
| `pfnShaderCacheGetCaps: device <地址> gpu_id=0x<号>: family "Mali-G610", ABI <数>..<数>, compiler version 0x<版本>, application profile 0 (0118 structure, <字节数> bytes)` 与 `0118 structure` 换成 `0114 structure` 的同形行 | 第一次回答 ABI 能力，两版结构各一行 | 设备、GPU 号、族名、ABI 范围、编译器版本、结构大小 |
| `pfnEnableExtendedFeature: device <地址> Feature=<号> Version=<版本>: feature is not registered`（另有 `feature is not reported by this device`、`version is not one of the supported versions`）、`pfnSetExtendedFeatureCallbacks: device <地址> Table=<表类型> TableSize=<字节数> pTable=<指针>: no feature registers this callback table type`、`pfnSetExtendedFeatureCallbacks: invalid argument: device <地址> Table=10 … Expected>=(<字节数>) …`，都以 `return E_INVALIDARG (0x80070057)` 结尾 | 拒绝时同一原因第一次 | 特性号、版本、表类型、表大小、返回值 |
| `shader cache hit: stage compute key <…>`、`shader cache miss: stage compute key <…>` | 计算路径建管线状态：每个"阶段 + 结果"的键本进程前 8 次写关键行，之后详细开关下写详细行，计数行 `shader cache:compute hit x<次数> so far, …` 一类与汇总给次数（`d3d12_log_first_n`） | 阶段、键的前 8 字节（16 位十六进制） |
| `shader cache hit: stage vertex key <…>`、`shader cache hit: stage pixel key <…>`；`shader cache miss: stage vertex key <…>`、`shader cache miss: stage pixel key <…>` | 图形路径建管线状态：同上，键是 `vertex hit`、`vertex miss`、`pixel hit`、`pixel miss` | 同上 |
| `pfnCreatePipelineState: graphics pipeline state <管线状态>: the cached vertex stage (key <…>) and pixel stage (key <…>) do not pair: NOPERSPECTIVE, noperspective vertex 0x<掩码> pixel 0x<掩码> (the vertex stage was compiled with another pixel stage); treated as a cache miss, both stages are translated and compiled together` | 两段都命中、顶点段固化的掩码与像素段的不同，第一次 | 管线状态、两段键的前 8 字节、两边的掩码 |
| `pfnCreatePipelineState: graphics pipeline state <管线状态>: the cached vertex stage (key <…>) and pixel stage (key <…>) do not pair: SLOT_WIDTH, slot VAR<n> vertex <位宽>-bit pixel <位宽>-bit; treated as a cache miss, both stages are translated and compiled together` | 两段都命中、共用槽的位宽不同，第一次 | 管线状态、两段键的前 8 字节、槽号、两边的位宽 |
| `pfnCreatePipelineState: graphics pipeline state <管线状态>: the pairing record of the cached vertex stage (key <…>, pixel stage key <…>) has pairing kind <十进制> (0x<十六进制>), not one of 0 (none), 1 (dynamic mask) or 2 (fixed mask), noperspective 0x<掩码>; BAD_RECORD, the entry is damaged or from another format, treated as a cache miss, both stages are translated and compiled together` | 判定返回 `BAD_RECORD`，第一次 | 管线状态、两段键、记录里的种类与掩码 |
| `pfnCreatePipelineState: graphics pipeline state <管线状态>: the pairing check of the cached stages (keys <…>/<…>) returned <英文写法> (<值>), slot <n>, vertex value 0x<值>, pixel value 0x<值> (vertex record <地址>, pairing kind <n>); treated as a cache miss, both stages are translated and compiled together` | 判定返回 `NO_INPUT` 或其它未列出的结果码，第一次 | 管线状态、两段键、结果码、槽号与两边取值、记录地址与种类 |
| `pfnCreatePipelineState: graphics pipeline state <管线状态>: the cached vertex stage (key <…>) carries no pairing record (pairing kind 0, the writer of the entry did not record the pairing), so its noperspective mask cannot be compared with the pixel stage (key <…>, noperspective 0x<掩码>); only the varying widths are checked` | 两段都命中、顶点段的记录种类为 0 且有片元段，第一次 | 管线状态、两段键、像素段的掩码 |
| `pfnCreatePipelineState: graphics pipeline state <管线状态> cannot read the interface of the shaders <地址>/<地址> <时机> (backend <地址>, gfx_shader_pair_interface entry <present 或 missing>); the two stages are not taken from or put into the shader cache` 与不带括号一段的同形行 | 后端表缺 `gfx_shader_pair_interface`，或它返回失败，第一次；时机是 `after both stages were cache hits`（查缓存）或 `before the cache store`（存缓存） | 管线状态、两段着色器、后端表 |
| `shader cache summary: device <地址> lookups=… hits=… misses=… stores=… lookup failures=… store failures=… disabled=… deferred stores=… pair mismatches=…` | 设备销毁且有过任一缓存活动（含 `deferred_stores` 非零） | 9 项计数 |
| `d3d12_shader_cache_lookup: …` 一类原因行 | 查失败时第一次。版本 1 上运行时回 `DXGI_ERROR_NOT_FOUND`（没有这个键）是普通的未命中，不写。版本 3 的行首是 `d3d12_shader_cache_lookup: shader cache 0118: `；`DXGI_ERROR_NOT_FOUND` 在版本 3 上也写一次 `d3d12_shader_cache_lookup: shader cache 0118: the runtime has no value for the key (hr=0x887a0002, DXGI_ERROR_NOT_FOUND), device <地址>, key <字节数> bytes: miss, the shader is compiled`（原因键 `shader cache 0118: no value`），随后调一次未用回调。未用回调返回失败时第一次写 `d3d12_shader_cache 0118: the unused-value callback failed (hr=0x<返回值>), device <地址>, runtime pipeline state hRTObject.Handle=<句柄>, key <字节数> bytes: …`（原因键 `shader cache 0118: unused callback failed`）；查缓存与建管线状态的判定处两处调用共用这一行，行首不写调用位置 | 设备、键长、值长、原因码、返回值；未用回调一行另有运行时管线状态句柄 |
| `d3d12_shader_cache_store: …` 一类原因行 | 存失败时第一次（`DXGI_ERROR_ALREADY_EXISTS` 不写）；调用线程准备或内联回调失败带 `, inline, `（原因键含 `"store value failed (inline)"`），后台线程回调失败带 `, on the background thread, `（原因键 `"store value failed (background)"`） | 设备、键长、总长、头长、返回值、执行路径后缀 |
| `d3d12_shader_cache_lookup: stage <n> key digest <…>`、`d3d12_shader_cache_store: stage <n> key digest <…>` | 详细档下每次查询、每次存入各一行 | 阶段（0 像素、1 顶点、255 计算）与整份 1884 字节键的 64 位 FNV-1a 值 |

- 原因行按 `d3d12_log_once` 写：同一原因只写第一次，之后只计数；同步内联存值失败与后台线程存值失败采用独立原因键，互不屏蔽首次输出；汇总行由日志模块在 `CloseAdapter` 一类位置写出次数。
- 原因行的原文与触发条件见 [design.md](design.md) 的"查缓存"与"存缓存"两节的表。
- 阶段键的命中与未命中行只写键的前 8 字节（`ShaderCodeHash` 的前半），同一份着色器配不同根签名时两行看起来相同；详细档的摘要行按整份键算，用来判断查询与存入两侧是不是同一个键。
- 控制存入是否向后台排队的回退开关 `RK_D3D12_BGP=0` 归[后台处理](../../loading/background/reference.md)（`D12-LOAD-BGP`）：设为 `"0"` 时跳过后台排队，全部存盘走同步内联路径（`deferred_stores=0`）。
