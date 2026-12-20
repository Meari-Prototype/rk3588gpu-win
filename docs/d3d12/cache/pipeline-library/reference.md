# 管线库的接口

上级：[管线库](README.md)。本文件列六个 DDI 的下标与原型、建库参数、库对象字段、库头与条目的偏移、返回码、日志行与上限。做法与理由见 [design.md](design.md)，外部规则见 [platform.md](platform.md)。

## 六个 DDI

| 下标 | 函数 | 原型 |
|---|---|---|
| 85 | `pfnCalcPrivatePipelineLibrarySize` | `SIZE_T (D3D12DDI_HDEVICE, _In_ const D3D12DDIARG_CREATE_PIPELINE_LIBRARY_0010 *)` |
| 86 | `pfnCreatePipelineLibrary` | `HRESULT (D3D12DDI_HDEVICE, _In_ const D3D12DDIARG_CREATE_PIPELINE_LIBRARY_0010 *, D3D12DDI_HPIPELINELIBRARY)` |
| 87 | `pfnDestroyPipelineLibrary` | `VOID (D3D12DDI_HDEVICE, D3D12DDI_HPIPELINELIBRARY)` |
| 88 | `pfnAddPipelineStateToLibrary` | `HRESULT (hDevice, hLibrary, D3D12DDI_HPIPELINESTATE hPipelineState, UINT PipelineIndex)` |
| 89 | `pfnCalcSerializedLibrarySize` | `SIZE_T (hDevice, hLibrary)` |
| 90 | `pfnSerializeLibrary` | `HRESULT (hDevice, hLibrary, _Out_ VOID *pBlob)` |

- 原型 [SDK: um/d3d12umddi.h:3334-3349]；下标由 `d3d12_ddi_members.h` 的名单给出，本驱动用 0109 版设备核心表。
- 建库参数结构只有两个字段：`InitialDataSize`（`SIZE_T`）与 `pInitialData`（`const void *`）[SDK: um/d3d12umddi.h:3328-3332]。
- 库对象的句柄类型是 `D3D12DDI_HT_0010_PIPELINE_LIBRARY`。

装表在 `d3d12_pipeline_area.c` 的 `pipelines` 区；表内第 91 项（`pfnGetDebugAllocationInfo`）仍是桩，第 84 项由 `memory` 区装成实现，本包装不修改。

## 库对象

| 字段 | 内容 |
|---|---|
| `magic` | `0x4C4C3244`，字节依次为 `D`、`2`、`L`、`L`；为 0 表示对象没有建成 |
| `compiler` | `struct d3d12_cache_compiler_id`，建立时算一次 |
| `device` | `struct d3d12_cache_device_id`，取自设备的 GPU 参数 |
| `entries` | 条目表，进程堆上，按下标升序 |
| `entry_count`、`entry_capacity` | 条目数与容量，容量按 4、8、16 倍增，上限 `D3D12_CACHE_LIBRARY_MAX_ENTRIES` |

`pfnCalcPrivatePipelineLibrarySize` 返回 `sizeof(struct d3d12_pipeline_library)`，与初始数据无关。

## 库头

总长 72 字节：

| 偏移 | 宽度 | 字段 |
|---|---|---|
| 0 | 4 | 魔数 `0x314C3244`（`D`、`2`、`L`、`1`） |
| 4 | 4 | 格式版本（`D3D12_CACHE_LIBRARY_VERSION`，当前 5；与条目头的 `D3D12_CACHE_FORMAT_VERSION` 独立，缓存键或库条目的格式改动时加一） |
| 8 | 32 | 编译器标识的构建串 |
| 40 | 12 | dxil-spirv 版本（主、次、修订） |
| 52 | 4 | 架构号（10、12、13） |
| 56 | 4 | GPU 号（内核报的 32 位原值，含 rev 位） |
| 60 | 4 | GPU 变体号 |
| 64 | 4 | 保留（写 0，校验时按 0 比对） |
| 68 | 4 | 条目数 |

## 条目格式

条目 = 8 字节长度前缀 + 内容：

| 段 | 偏移 | 宽度 | 字段 |
|---|---|---|---|
| 条目 | 0 | 8 | 内容的字节数（u64） |
| 内容 | 0 | 4 | `PipelineIndex` |
| 内容 | 4 | 4 | 阶段数（1～5；计算条目 1） |
| 内容 | 8 | 4 | 段组成（各位见下面"段组成"一表） |
| 内容 | 12 | 4 | 变体数（1～15；不带视图实例化时 1） |
| 内容 | 16 | 8 | 条目校验和（FNV-1a 64，覆盖内容的 [0,16) 与 [24,末尾)） |
| 内容 | 24 | 112 + 12n | 链接块（段组成非 0 时有；布局见下面"链接块"一节） |
| 内容 | 24 或链接块之后 | 第 0 份各段 | 下面几行 |
| 第 0 份阶段 | 0 | 4 | 阶段号（像素 0、顶点 1、几何 2、外壳 3、域 4、网格 13、放大 14、计算 `0xFF`） |
| 第 0 份阶段 | 4 | 4 | 保留（写 0） |
| 第 0 份阶段 | 8 | 8 | 序列化着色器的字节数（u64） |
| 第 0 份阶段 | 16 | 1884 | 键 |
| 第 0 份阶段 | 1900 | 变长 | 序列化着色器的字节 |
| 第 1 份起阶段 | 0 | 4 | 阶段号（等于第 0 份同一位置的阶段号） |
| 第 1 份起阶段 | 4 | 4 | 变体号（1～14） |
| 第 1 份起阶段 | 8 | 8 | 序列化着色器的字节数（u64） |
| 第 1 份起阶段 | 16 | 变长 | 序列化着色器的字节（不重复键） |

阶段次序固定为顶点、[外壳、域]、[几何]、[像素]；网格管线是 [放大 14]、网格 13、[像素 0]；没有像素着色器时最后一段不是像素。条目长度 = 24 + 链接块 + 第 0 份 Σ(1900 + 字节数) + 第 1 份起 Σ(16 + 字节数)。

段组成（`d3d12_pipeline_library.h` 的 `D3D12_PIPELINE_LIBRARY_COMPOSITION_*`）：

| 位 | 常量 | 含义 | 条目 |
|---|---|---|---|
| `0x1` | `_GEOMETRY` | 有几何段 | 按段存，带链接块 |
| `0x2` | `_TESSELLATION` | 有外壳与域段 | 按段存，带链接块 |
| `0x4` | `_STREAM_OUTPUT` | 有流输出 | 按段存，带链接块 |
| `0x8` | `_VIEW_INSTANCING` | 有视图实例化 | 按段存，按份存，链接块带视图段 |
| `0x10` | `_DEPTH_BOUNDS_EMPTY_PIXEL` | 深度范围测试而应用没有像素着色器，后端补了空片元段 | 按段存，像素键的码流字节数为 0 |
| `0x20` | `_MESH` | 有网格段 | 按段存（网格系阶段表），带链接块 |

几何、细分与流输出三位可以同时出现（例如 `0x3`、`0x5`、`0x7`），视图实例化可与几何、细分、补空片元段、网格同现（例如 `0x9`、`0xa`、`0x28`）。网格与几何、细分、流输出同在，或视图实例化与流输出同在，读库时丢弃；其余位未定义，带未定义位的条目也丢弃。

## 链接块

段组成非 0 的条目在 24 字节头之后、各阶段之前有一块第 5 版链接块。小端；固定部分 112 字节（前 68 字节与第 4 版相同，68～111 是视图实例化段），其后每个流输出表项 12 字节，总长 `112 + 12n`（n 为表项数，0～512）。比对字段在载入时与本次请求算出的值比对，派生字段只存不比，用途见 [design.md](design.md) 的"按段存取的管线状态与链接块"。

| 偏移 | 字段 | 类别 | 取值 |
|---|---|---|---|
| 0 | 链接块字节数 | — | `112 + 12n` |
| 4 | 拓扑类型 | 比对 | 顶点管线 0～4（`UNDEFINED` 0 接受），带细分时必须是 4；网格管线写 0 |
| 8 | 几何段输入补丁的控制点数 | 派生 | 只有几何段、没有细分时取翻译结果，其余 0 |
| 12 | 外壳的输入控制点数 | 派生 | 有细分时 1～32，其余 0 |
| 16 | 外壳的输出控制点数 | 派生 | 有细分时 1～32，其余 0 |
| 20 | 细分域 | 派生 | 本驱动枚举 1～3；没有细分时 0 |
| 24 | 划分 | 派生 | 本驱动枚举 0～3；没有细分时 0 |
| 28 | 输出拓扑 | 派生 | 本驱动枚举 1～4 且与域相容；没有细分时 0 |
| 32 | 流输出源阶段 | 比对 | 阶段号 1、2 或 4；没有流输出时 0 |
| 36 | `RasterizedStream` 原值 | 比对 | 0～3 或 `0xFFFFFFFF`；没有流输出时 0 |
| 40 | 表项数 n | 比对 | 有流输出时 1～512，没有时 0 |
| 44 | 四个步长 | 比对 | 每个不大于 2048 |
| 60 | 裁剪距离个数 | 比对 | 不大于 8 |
| 64 | 剔除距离个数 | 比对 | 不大于 8，且与裁剪距离个数之和不大于 8 |
| 68 | 视图数 | 比对 | 不带 `0x8` 时 0；带时 1～4 |
| 72 | 掩码标志 | 比对 | 0 或 1（`ENABLE_VIEW_INSTANCE_MASKING` 位） |
| 76 | 逐视图展开 | 比对 | 0 或 1；网格管线必须 0 |
| 80 | 层掩码 | 比对 | 多视图路径等于各层号的位之或；逐视图展开 0 |
| 84 | 视图号表 | 比对 | 多视图路径等于 Σ 视图号 << (层号 × 2)；逐视图展开 0 |
| 88 | 视口表 | 比对 | 第 i 个视图的视口号在 8i 起的八位；高于 8 × 视图数的位为 0 |
| 92 | 写视口号 | 比对 | 视口表非 0 时 1，否则 0 |
| 96 | 四个层号 | 比对 | 各视图的 `RenderTargetArrayIndex` 原值；视图数之后的项为 0 |
| 112 | n 个表项 | 比对 | 每项 `u32 offset`、`u16 index`、`u8 buffer`、`u8 stream`、`u8 target`、`u8 first_component`、`u8 count`、`u8 保留（0）` |

- 表项字段与 `struct d3d12_so_plan_item`（`d3d12_so_rules.h`）一一对应，`target` 取 `enum d3d12_so_target` 的值。
- 读校验与结构定义见 `d3d12_cache_link.h` 的文件头。条目头的变体数必须等于按视图段算出的实际份数（`d3d12_cache_link_view_variants`），不带 `0x8` 时视图段必须全 0。

## 返回码

库头的第一处不符：

| 第一处不符 | 返回码 |
|---|---|
| 设备标识（架构、GPU 号、变体、保留位） | `D3D12_ERROR_ADAPTER_NOT_FOUND`，0x887E0001 |
| 头放不下、魔数、格式版本、编译器标识 | `D3D12_ERROR_DRIVER_VERSION_MISMATCH`，0x887E0002 |
| 数据指针为空、期望的标识为空、条目数超过上限 | `E_INVALIDARG`，0x80070057 |

其余失败：

| 情形 | 返回码 |
|---|---|
| 建库、销毁、加入、序列化收到空句柄或空参数 | `E_INVALIDARG` |
| 建设备取不到 GPU 参数（算不出设备标识） | `E_FAIL`，0x80004005 |
| 加入时取不到键或着色器、设备没有 PanVK 逻辑设备、序列化失败 | `E_FAIL` |
| 加入时下标的条目已存在 | `E_INVALIDARG` |
| 加入时条目表满 | `E_OUTOFMEMORY`，0x8007000E |
| `pfnCalcSerializedLibrarySize` 的句柄无效或总长按 64 位溢出 | 返回 0 |
| `pfnSerializeLibrary` 的总长溢出或写头失败 | `E_FAIL` |
| `pfnSerializeLibrary` 的 `pBlob` 为空 | `E_INVALIDARG` |
| 建管线带库引用，而条目里没有可复用的段（没有这个下标、段组成、阶段表、变体数、链接块或键不同，或某一份反序列化/摘要失败） | 写一行原因，按普通建管线编译，`S_OK` |

- 应用在 `LoadGraphicsPipeline`、`LoadComputePipeline` 收到的"名字不存在或描述不符"的 `E_INVALIDARG` 由运行时给出，这类载入不调用驱动；驱动不返回这个码，依据见 [platform.md](platform.md) 的"载入时描述是否相符由谁判"一行。

- 0x887E0001 与 0x887E0002 的说明见 [SDK: shared/winerror.h:59832-59847]；依据的对应关系见 [platform.md](platform.md) 的"应用看到的错误码"一行。

## 只读接口

| 函数 | 作用 | 返回 |
|---|---|---|
| `d3d12_pipeline_library_entry_count(library)` | 库里的条目数（不含被丢弃的损坏条目） | `library` 为空或不是建成的库时返回 0 |
| `d3d12_pipeline_library_get_entry(library, pipeline_index, out)` | 按 `PipelineIndex` 取条目，填下标、阶段数、段组成（`composition`）、变体数（`variant_count`）、链接块（`link`）与第 0 份各阶段（阶段号、键的指针、序列化字节的指针与长度） | 找到时回真；没有这个下标、`library` 为空、不是建成的库或 `out` 为空时回假，`out` 不动 |
| `d3d12_pipeline_library_get_variant_stage(library, pipeline_index, variant, index, out)` | 取第 `variant` 份（0～`variant_count`−1）阶段表第 `index` 段的阶段号与序列化字节（键只在第 0 份的 `stages` 里） | 同上；`variant` 或 `index` 越界时也回假 |

- 交出的指针指向库内的存储，归库所有、只读，在下一次 `pfnAddPipelineStateToLibrary` 或销毁之后失效。
- 图形条目按阶段表给阶段：顶点系是顶点、[外壳、域]、[几何]、[像素]，网格系是 [放大]、网格、[像素]。段组成非 0 的条目 `link` 指向第 5 版链接块；第 1 份起的各段用 `get_variant_stage` 取，字节与直接建的第 v 份同一段相同。

## 日志行

| 行 | 何时写 | 关键字段 |
|---|---|---|
| `pfnCreatePipelineLibrary: empty library <地址> built for device <地址> …` | 建成空库（详细行） | 库、设备、初始数据为空或大小为 0 |
| `pfnCreatePipelineLibrary: the library header is rejected: …` | 头不符时第一次 | 设备、初始数据长度、数据里的魔数、版本、构建串前 8 字节、架构号、GPU 号、变体号、条目数、期望的格式版本、编译器与设备标识、返回码 |
| `pfnCreatePipelineLibrary: entry <序号> is truncated: …` | 条目截断，第一次 | 序号、长度前缀声明的字节数、剩余字节数、库、数据长度、保留的条目数 |
| `pfnCreatePipelineLibrary: entry <序号> is dropped (…), …` | 条目内容损坏，第一次 | 序号、原因（哪一段、取值与期望）、库、数据长度；链接块的原因行写字段名与块长、表项数、裁剪与剔除距离个数、剩余字节 |
| `pfnCreatePipelineLibrary: entry <序号> repeats PipelineIndex <n> …` | 下标重复 | 序号、下标、库、数据长度 |
| `pfnCreatePipelineLibrary: <n> bytes follow the <m> entr(ies) …` | 有剩余字节 | 剩余字节数、读到的条数、库、数据长度 |
| `pfnCreatePipelineLibrary: the library header declares <n> entr(ies), the data holds <m> …` | 读到的条目少于声明 | 声明数、读到数、库、数据长度 |
| `pfnCreatePipelineLibrary: entry <序号> read: …` | 读入一条（详细行） | 序号、下标、阶段数、段组成、变体数、链接块字节数、第一段的序列化字节数 |
| `pipeline library hit: stage composition 0x<位>, topology type <拓扑>, stages <阶段名>` | 建管线时从多段条目换用 | 段组成、拓扑类型、阶段名以 `+` 相接 |
| `pfnCreatePipelineState: graphics pipeline state <地址>: pipeline library <地址> PipelineIndex <n> not used: <字段名> differs (entry <取值>, request <取值>); the stages are translated and compiled` | 条目与本次不符、按未命中编译 | 管线状态、库、下标、字段名与两边的取值；字段名取链接块的英文名、`stage composition`、`stage table`、某一阶段的键或 `did not deserialize` |
| `pfnAddPipelineStateToLibrary: pipeline state <地址> stored as PipelineIndex <n> in library <地址>: …` | 第一次加入成功 | 管线状态、下标、库、阶段数、段组成、变体数、第 0 份各段序列化字节总数、键长、链接块字节数 |
| `pfnAddPipelineStateToLibrary: the graphics pipeline state <地址> is stored by stage with stage composition 0x<位>: <n> stages (<阶段名>), a <n>-byte link block, <n> stream output item(s), <n> variant(s)` | 第一次存入一种段组成的按段条目 | 管线状态、段组成、阶段数与阶段名、链接块字节数、流输出表项数、变体数 |
| `pfnAddPipelineStateToLibrary: PipelineIndex <n> is already in the library …` | 下标已存在，第一次 | 下标、库、条目数、设备、返回码 |
| `pfnCalcSerializedLibrarySize: invalid argument: …`、`size overflow …` | 句柄无效或溢出，第一次 | 句柄、设备、条目数、返回 0 |
| `pfnSerializeLibrary: …` 一类原因行 | 句柄无效、`pBlob` 为空或写头失败，第一次 | 库、条目数、设备、总长、返回码 |
| `pfnDestroyPipelineLibrary: library <地址> released <n> entr(ies) …` | 销毁（详细行） | 库、释放的条目数、设备 |

- "第一次"的行由 `d3d12_log_once` 或 `d3d12_log_first` 写：同一原因只写第一次，之后只计数；详细行只在详细开关打开时写出。

## 上限

| 项 | 取值 | 用途 |
|---|---|---|
| 条目数 | 65535 | 库头记的条目数超过它按数据损坏拒绝；条目表也按它封顶 |
| 一个阶段的序列化字节 | 16 MiB | 挡住损坏的长度；本驱动的 Mali 二进制在几 KB 量级 |
| 一个链接块 | 112 + 12 × 512 = 6256 字节 | 流输出表最多 512 项；读校验按 512 判表项数上限 |
| 一个条目 | 24 + 链接块 + 第 0 份各段 + 第 1 份起各段 | 视图实例化最多 15 份 × 5 段；单条可达约 100 KiB |
| 长度与偏移 | 64 位 | 初始数据来自进程外，长度可以是任意 64 位数 |
