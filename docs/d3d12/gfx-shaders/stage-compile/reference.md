# 图形阶段编译的接口

上级：[图形阶段编译](README.md)。步骤与理由见 [design.md](design.md)。

各建着色器入口的声明在 mesa 的 `src/panfrost/d3d12/d3d12_shader.h`、实现在 `d3d12_shader.c`。按区填表在 `d3d12_pipeline_area.c`。

## 对照 DDI

### 建着色器入口

| 设备核心表项 | 原型 | 实现 | 接受的程序头种类 |
|---|---|---|---|
| `pfnCalcPrivateShaderSize` | `SIZE_T (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_SHADER_0026*)` [SDK: um/d3d12umddi.h:5563-5564] | `d3d12_shader_calc_private_size` | 像素 0、顶点 1、几何 2、计算 5 |
| `pfnCreateVertexShader` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_SHADER_0026*, D3D12DDI_HSHADER)` [SDK: um/d3d12umddi.h:5565-5566] | `d3d12_shader_create_vertex` | 顶点 1 |
| `pfnCreatePixelShader` | 同上 | `d3d12_shader_create_pixel` | 像素 0 |
| `pfnCreateGeometryShader` | 同上 | `d3d12_shader_create_geometry` | 几何 2 |
| `pfnCreateComputeShader` | 同上 | `d3d12_shader_create_compute` | 计算 5 |
| `pfnDestroyShader` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, D3D12DDI_HSHADER)` [SDK: um/d3d12umddi.h:2267] | `d3d12_shader_destroy` | 各建着色器入口的对象 |

参数结构是 `D3D12DDIARG_CREATE_SHADER_0026`：`hRootSignature`、`pShaderCode`、`IOSignatures`（共用体：标准、细分、网格三份签名）、`Flags`、`LibraryReference`、`ShaderCodeHash` [SDK: um/d3d12umddi.h:5538-5560]。图形阶段的顶点、几何与像素着色器用共用体里的标准签名 `D3D12DDIARG_STAGE_IO_SIGNATURES` [SDK: um/d3d12umddi.h:2089-2125]；条目是 `D3D12DDIARG_SIGNATURE_ENTRY_0012` [SDK: um/d3d12umddi.h:2078-2087]。

`Flags` 的取值：`D3D12DDI_CREATE_SHADER_FLAG_NONE`（0）、`D3D12DDI_CREATE_SHADER_FLAG_ENABLE_SHADER_TRACING`（0x1）、`D3D12DDI_CREATE_SHADER_FLAG_DISABLE_OPTIMIZATION_0024`（0x2）[SDK: um/d3d12umddi.h:2201-2206]。`LibraryReference` 是 `D3D12DDI_LIBRARY_REFERENCE_0010`，`ShaderCodeHash` 是 16 字节。

错误经核心层回调 `pfnSetErrorCb(D3D10DDI_HRTDEVICE, HRESULT)` 交给运行时 [SDK: um/d3d12umddi.h:2602]、[SDK: um/d3d12umddi.h:2626]；设备对象存着运行时句柄与这份回调表。

### 其余建着色器入口

网格与放大的建着色器入口已实现（`pfnCalcPrivateMeshShaderSize`、`pfnCreateMeshShader`、`pfnCreateAmplificationShader`）：网格入口只收种类 13、签名取网格联合体的两组，放大入口只收种类 14、签名取标准两组，接口见[网格与放大着色器](../../advanced/mesh-shaders/reference.md)。带流输出的两个建着色器入口已实现（`pfnCalcPrivateGeometryShaderWithStreamOutput`、`pfnCreateGeometryShaderWithStreamOutput`）：接受顶点、几何与域三种程序头，把声明、步长条数与 `RasterizedStream` 复制进对象，对象比普通着色器多一段流输出段；声明与步长不在这里校验，建管线状态时判。查询入口是 `d3d12_shader_get_stream_output`，接口见[流输出](../../gs-tess-so/stream-output/reference.md)。外壳与域的建着色器入口已实现（`pfnCalcPrivateTessellationShaderSize`、`pfnCreateHullShader`、`pfnCreateDomainShader`），对象与校验用本模块的同一份实现，签名取细分联合体的三组，接口见[外壳与域着色器](../../gs-tess-so/tessellation/reference.md)。

## 私有内存

```c
SIZE_T d3d12_shader_private_size_with_signatures(unsigned code_size,
                                                 unsigned input_entries,
                                                 unsigned output_entries);
SIZE_T d3d12_shader_private_size(unsigned code_size);
```

前者回答对象头、按 `D3D12_SHADER_CODE_ALIGN`（8）向上取整的代码字节数，以及两组条目数乘 `sizeof(D3D12DDIARG_SIGNATURE_ENTRY_0012)`（每条 20 字节）。后者是两组条目为 0 的写法，与计算着色器的私有大小相同。

| 部分 | 偏移 | 大小 |
|---|---|---|
| 对象头 | 0 | `sizeof(struct d3d12_shader)`，8 的倍数 |
| 代码副本 | 对象头之后 | 按 8 字节取整的代码字节数 |
| 输入签名条目 | 代码副本之后 | 输入条目数乘 20 字节 |
| 输出签名条目 | 输入签名条目之后 | 输出条目数乘 20 字节 |

两组条目的起点按 4 字节对齐：对象头与代码副本各按 8 字节取整，因此条目的字段可以直接读。

## `pfnCalcPrivateShaderSize`

| 返回 | 条件 |
|---|---|
| `d3d12_shader_private_size_with_signatures(code_size, in, out)` | 程序头被 `d3d12_dxil_program_read` 接受，种类是像素（0）、顶点（1）、几何（2）或计算（5）。DXBC 容器取容器头的总大小，DXIL 程序取程序头的长度；`in` 与 `out` 来自 `IOSignatures.Standard` 的两项条目数 |
| 0 | 参数为空、程序头被拒绝、种类不在 0、1、2、5 之内、签名条目数与指针不符。写一行原因，运行时不分配私有内存 |

种类不在 0、1、2、5 之内时，原因串写 `shader kind=<种类> is not pixel (0), vertex (1), geometry (2) or compute (5), program_version=0x<值>`。`Flags` 与 `LibraryReference` 不影响大小。

详细开关打开时写参数行，末尾是 `return <字节数>`。

## `pfnCreateVertexShader`、`pfnCreatePixelShader` 与 `pfnCreateGeometryShader`

进入时先按上一节判断程序头，再核对入口种类：

- 顶点入口要求程序头种类 1；像素入口要求 0；几何入口要求 2。不符时原因串写 `shader kind=<程序头种类> does not match entry kind=<入口种类>, program_version=0x<值>`。
- `LibraryReference.hLibrary` 非空时回 `E_NOTIMPL`；`Flags` 非 0 时写一行已知两位被忽略，继续。
- 接受时清零私有内存、复制整段代码与两组签名条目、记下参数、存活着色器数加一、写建成行。

设备句柄为空时只写一行原因，没有回调可调；对象句柄为空时经回调回 `E_INVALIDARG`。

建成行：

```
pfnCreateVertexShader: shader <地址> created: vs_6_0 (0x00010060), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>
pfnCreatePixelShader: shader <地址> created: ps_6_0 (0x00000060), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>
pfnCreateGeometryShader: shader <地址> created: gs_6_0 (0x00020060), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>
```

程序版本按类型与模型写成 `vs_6_0`、`ps_6_0` 或 `gs_6_0`；括号里是程序头第 1 个双字。哈希是参数结构里的 `ShaderCodeHash`，不从代码计算。计算着色器入口（`pfnCreateComputeShader`）的建成行仍是 `cs_6_0, <字节数> bytes, hash <...>`，不含程序版本与项数。

## `pfnDestroyShader`

对象头里有建成标记时把存活着色器数减一，标记清零。对象为空、标记不是建成时的取值时只写一行原因，不改计数。各建着色器入口的对象共用这一份做法；对象头里的种类不参与销毁。

## 内容查询

`d3d12_shader_get_info(const struct d3d12_shader *, struct d3d12_shader_info *)` 交出对象里的内容：

| 字段 | 含义 |
|---|---|
| `root_signature` | 创建时的根签名句柄 |
| `flags` | 创建时的 `Flags` |
| `hash` | 创建时的 `ShaderCodeHash` |
| `kind` | 程序头高 16 位：0 像素、1 顶点、2 几何、3 外壳、4 域、5 计算 |
| `program_version` | 程序头第 1 个双字 |
| `code_size` | 代码副本的字节数 |
| `code` | 代码副本的指针 |
| `input_count`、`input_signature` | 输入签名条目数与条目副本的指针；项数为 0 时指针为空 |
| `output_count`、`output_signature` | 输出签名条目数与条目副本的指针；项数为 0 时指针为空 |

对象为空或没有建成标记时返回假，输出不动。三个指针在对象销毁后失效。

## 图形三阶段的翻译入口

声明在 `d3d12_shader_dxil.h`，实现在 `d3d12_shader_dxil.c`：

```c
const char *
d3d12_shader_dxil_translate_gfx(const struct d3d12_dxil_program *program,
                                const struct d3d12_root_signature *root_signature,
                                bool dual_source_blending,
                                unsigned sample_count,
                                struct d3d12_shader_dxil_output *out);
```

DXBC 的同形入口是 `d3d12_shader_dxbc_translate_gfx`（多带着色器对象的内容，合成容器要用两组签名条目）。

- `program` 是 `d3d12_dxil_program_read` 成功的结果，种类须是像素（0）、顶点（1）或几何（2）。
- `root_signature` 与计算路径相同：空或创建的根签名句柄。根签名决定推常量的声明与资源的映射（各阶段按可见性匹配，规则见[图形资源访问降低](../gfx-lowering/design.md)）。
- `dual_source_blending` 与 `sample_count` 是像素阶段的两个输出选项，取值与变体键的同名字段一致；顶点阶段忽略。阶段输入输出的位置号取翻译库的缺省（DXIL 元数据的起始行与起始列），不按键查表。
- `out` 不可为空。成功返回 NULL；失败返回 `out->reason`。
- 计算阶段仍用 `d3d12_shader_dxil_translate`，两处共用同一套选项与结果结构。

### 结果结构

`d3d12_shader_dxil_output` 的字段：

| 字段 | 含义 |
|---|---|
| `spirv`、`spirv_size` | 复制出的 SPIR-V。失败时为空 |
| `entry_point` | DXIL 一侧的入口名，只进日志。成功时可以是空串（运行时转出的、没有控制点阶段的 fxc 外壳）；失败时为空指针 |
| `stage` | 程序头高 16 位的种类：0 像素、1 顶点、2 几何、5 计算 |
| `unsupported` | 真表示交给图形入口的程序不是像素、顶点与几何阶段；假表示参数或代码本身无效（资源映射失败同属这一类）。计算路径恒为假 |
| `srv`、`uav`、`cbv`、`sampler`、`uav_counter` | 映射成功的资源个数，按类别（四个回调在映射成功时累计）；`uav_counter` 已计入 `uav`。失败时为 0 |
| `workgroup_x`、`workgroup_y`、`workgroup_z` | 计算的工作组；图形阶段恒为 0 |
| `reason` | 第一条错误的全文，上限 `D3D12_SHADER_DXIL_REASON_MAX` |

### 返回码

管线状态（`D12-PSO`）按 `unsupported` 决定回给运行时的码：

| `unsupported` | 情形 | 回给运行时 |
|---|---|---|
| 真 | 阶段不是像素、顶点与几何 | `E_NOTIMPL` |
| 假 | 程序为空、程序头已被拒绝、位码为空、根签名推常量超限、解析或转换失败（含资源映射失败：没有根参数覆盖、越过范围、类别不符，原因串与映射函数相同）、结果为空 | `E_INVALIDARG` |

映射失败的原因串以 `resource: ` 开头，对象、类别、种类、空间与寄存器齐全，可见性不符时另写阶段与命中参数的可见性，例如：

```
resource: class=CBV, kind=13 (CONSTANT_BUFFER), space=0, register=0, range_size=1, alignment=16, has_counter=0; no root parameter covers it for stage=5 (PIXEL); parameter[0] covers the register with visibility=1 (VERTEX)
```

系统值的原因写名字与归属模块：

```
graphics shader: system value "SV_Coverage" is not handled by this segment; pixel shader system values other than SV_Position, SV_IsFrontFace, SV_PrimitiveID and SV_Target are lowered by D12-GSH-PSSV
```

阶段种类的原因：

```
graphics shader: stage kind=5 is not built by this segment (pixel 0, vertex 1, geometry 2, hull 3 and domain 4)
```

日志行：

```
d3d12_shader_dxil_translate: graphics shader rejected: kind=<种类>, hash=<32 位十六进制>, reason=<原因全文>
```

资源映射失败按类别、种类、空间与寄存器只写第一次；翻译失败行按阶段与原因串只写第一次，原因不同的各写一行；阶段的拒绝按一类计。

## 变体键

`d3d12_gfx_shader_key.h` 是纯数据头，不依赖设备：

```c
struct d3d12_gfx_shader_io {
   unsigned system_value;          /* D3D10_SB_NAME，0 表示没有系统值 */
   unsigned reg, mask, register_component_type, min_precision;
   unsigned location, component;
};
struct d3d12_gfx_shader_key {
   unsigned stage;
   bool point_topology;
   bool dual_source_blending;
   unsigned sample_count;
   unsigned input_count;
   struct d3d12_gfx_shader_io input[32];
   unsigned output_count;
   struct d3d12_gfx_shader_io output[32];
};
```

| 函数 | 作用 |
|---|---|
| `d3d12_gfx_shader_key_init(key, stage, point_topology)` | 清空键并设阶段与点拓扑。阶段取 0、1、2，分别对应像素、顶点与几何 |
| `d3d12_gfx_shader_key_equal(a, b)` | 逐字段比较两个键 |

有几何段时，图形管线状态另持一份几何键：输入与输出两组表按几何着色器的两组签名填，阶段为 2，没有几何段时留空。有外壳与域段时另有外壳键、域键与补丁常量表（阶段 3 与 4），见[外壳与域着色器](../../gs-tess-so/tessellation/reference.md)。各段键的摘要都只写进图形管线状态对象摘要，建成行不写键摘要；建成行里的 `gs=` 是几何程序的 `ShaderCodeHash`，不是键摘要。

## 翻译选项

图形三阶段与计算阶段用同一套八个选项，取值相同：`PHYSICAL_STORAGE_BUFFER` 真、`SSBO_ALIGNMENT` 4、`SCALAR_BLOCK_LAYOUT` 真（逐分量鲁棒性关）、`BINDLESS_TYPED_BUFFER_OFFSETS` 真、`BINDLESS_OFFSET_BUFFER_LAYOUT`（`D3D12_DXIL_BINDING_AUX_*`）、`PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING`（同一套辅助数组布局）、`SUBGROUP_PROPERTIES` 上下限都是 16、`TYPED_UAV_READ_WITHOUT_FORMAT` 真（PanVK 的 v10 报告 `shaderStorageImageReadWithoutFormat`，内部逻辑设备的启用特性表按报告取交集后打开）。没有点大小或像素输出位置号的选项：见 [design.md](design.md) 的"点图元与点大小"与"三种阶段的位置号"。

## 日志行

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCreateVertexShader: shader <地址> created: vs_6_0 (0x<程序版本>), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>` | 顶点着色器对象建成 | 每次成功创建一行 |
| `pfnCreatePixelShader: shader <地址> created: ps_6_0 (0x<程序版本>), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>` | 像素着色器对象建成 | 每次成功创建一行 |
| `pfnCreateGeometryShader: shader <地址> created: gs_6_0 (0x<程序版本>), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>` | 几何着色器对象建成 | 每次成功创建一行 |
| `pfnCreate<阶段>Shader: shader <地址> rejected: <原因>, hRootSignature=<句柄>, pShaderCode=<指针>, Flags=0x<值>, readable=<字节数>, E_INVALIDARG (0x80070057) reported to the runtime` | 程序头、入口种类或签名条目被拒绝 | 每类原因第一次；原因串含对象、种类、程序版本或签名的方向与项数 |
| `pfnCreate<阶段>Shader: shader <地址> rejected: LibraryReference.hLibrary=<句柄> PipelineIndex=<序号> is not supported, E_NOTIMPL (0x80004001) reported to the runtime` | 库引用 | 第一次 |
| `pfnCreate<阶段>Shader: shader <地址> Flags=0x<值> (known flags are 0x1 shader tracing and 0x2 disable optimization), the flags are recorded and ignored` | 着色器 `Flags` | 第一次非零 |
| `pfnCreate<阶段>Shader: invalid argument: hDevice is NULL, ...` | 设备为空 | 第一次 |
| `pfnCreate<阶段>Shader: invalid argument: hShader.pDrvPrivate is NULL, E_INVALIDARG (0x80070057) reported to the runtime` | 对象句柄为空 | 第一次 |
| `pfnCalcPrivateShaderSize: pArgs is <NULL 或 valid>, the code is rejected (<原因>), readable=<字节数>, return 0 as the private size; the create entry for the same stage rejects the same call and reports E_INVALIDARG (0x80070057) or E_NOTIMPL (0x80004001)` | 私有内存回 0 | 第一次拒绝 |
| `pfnDestroyShader: shader <地址> has no created marker (magic=0x<值>), the creation did not succeed and nothing is released` | 销毁未建成的对象 | 第一次 |
| `pfnDestroyShader: invalid argument: hShader is NULL, nothing is released` | 句柄为空 | 第一次 |

原因键：`shader code: null pointer`、`shader code: program header`、`shader code: token stream`、`shader code: container header`、`shader code: container`、`shader code: program type`、`shader code: shader model`、`shader code: bitcode magic`、`shader code: signatures`、`shader code: arguments`、`pipeline library`、`shader flags`、`null device`、`null private memory`、`size reply`、`not created`、`null handle`、`no set error callback`。四个创建入口以各自的成员名作原因键。

## 参数行

详细开关（`RK_D3D12_VERBOSE` 恰为 `1`，或日志目录有 `rk_d3d12_verbose.txt`）打开时，各建着色器入口每项前 8 次调用写参数全文，之后只计数：

```
ddi trace: device core <成员名>: call <N> device=<句柄> [hShader=<句柄>] hRootSignature=<句柄> pShaderCode=<指针> Flags=0x<值> LibraryReference.hLibrary=<句柄或 NULL> PipelineIndex=<序号> ShaderCodeHash=<32 位十六进制> IOSignatures=<指针或 NULL> [in=<项数> out=<项数>] [in[<i>]=SystemValue=<值> Register=<值> Mask=0x<值> RegisterComponentType=<值> MinPrecision=<值> ...] [out[<i>]=...] <代码段> [first64=<十六进制>] [-> <结果>]
```

两份签名各有条目时逐条写出：组名与序号，其后依次是系统值、寄存器、掩码、分量类型与最小精度。项数为 0 或指针为空时不写该组的条目段，项数一段仍写。代码段与续行规则见[函数表](../../loading/ddi-tables/reference.md)。

## 计数

存活着色器是设备对象的五类未释放计数之一。四个创建入口各把这一项加一，`pfnDestroyShader` 减一；`pfnDestroyDevice` 的行里写作 `shaders=<个数>`。计数只用于这条日志，不参与返回码。
