# 计算管线的接口

上级：[计算管线](README.md)。步骤与理由见 [design.md](design.md)。

八个入口分两处：着色器对象的五个声明在 mesa 的 `src/panfrost/d3d12/d3d12_shader.h`、实现在 `d3d12_shader.c`；计算管线状态的三个声明在 `d3d12_pipeline.h`、实现在 `d3d12_pipeline.c`。按区填表在 `d3d12_pipeline_area.c`，八项一起换。几何、外壳、域、网格、放大的建着色器入口也已实现（网格与放大见[网格与放大着色器](../../advanced/mesh-shaders/reference.md)）。

## 对照 DDI

### 着色器对象

五个入口的类型与原型一一对应。参数结构是 `D3D12DDIARG_CREATE_SHADER_0026`，字段依次为 `hRootSignature`、`pShaderCode`、`IOSignatures`（共用体：标准、细分、网格三份签名）、`Flags`、`LibraryReference`、`ShaderCodeHash` [SDK: um/d3d12umddi.h:5538-5560]。三个创建入口的原型相同，只有接受的程序头种类不同。

| 设备核心表项 | 原型 | 实现 |
|---|---|---|
| `pfnCalcPrivateShaderSize` | `SIZE_T (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_SHADER_0026*)` [SDK: um/d3d12umddi.h:5563-5564] | `d3d12_shader_calc_private_size` |
| `pfnCreateVertexShader` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_SHADER_0026*, D3D12DDI_HSHADER)` [SDK: um/d3d12umddi.h:5565-5566] | `d3d12_shader_create_vertex` |
| `pfnCreatePixelShader` | 同上 | `d3d12_shader_create_pixel` |
| `pfnCreateComputeShader` | 同上 | `d3d12_shader_create_compute` |
| `pfnDestroyShader` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, D3D12DDI_HSHADER)` [SDK: um/d3d12umddi.h:2267] | `d3d12_shader_destroy` |

`Flags` 的取值：`D3D12DDI_CREATE_SHADER_FLAG_NONE`（0）、`D3D12DDI_CREATE_SHADER_FLAG_ENABLE_SHADER_TRACING`（0x1）、`D3D12DDI_CREATE_SHADER_FLAG_DISABLE_OPTIMIZATION_0024`（0x2）[SDK: um/d3d12umddi.h:2201-2206]。

### 计算管线状态

三个入口的类型与原型一一对应，口径是 0099 版。参数结构是 `D3D12DDIARG_CREATE_PIPELINE_STATE_0099`，字段依次为 `hComputeShader`、`hVertexShader`、`hPixelShader`、`hDomainShader`、`hHullShader`、`hGeometryShader`、`hRootSignature`、`hBlendState`、`SampleMask`、`hRasterizerState`、`hDepthStencilState`、`hElementLayout`、`IBStripCutValue`、`PrimitiveTopologyType`、`NumRenderTargets`、`RTVFormats[8]`、`DSVFormat`、`SampleDesc`、`NodeMask`、`LibraryReference`、`ViewInstancingDesc`、`hMeshShader`、`hAmplificationShader`、`Flags` [SDK: um/d3d12umddi.h:11952-11978]。

| 设备核心表项 | 原型 | 实现 |
|---|---|---|
| `pfnCalcPrivatePipelineStateSize` | `SIZE_T (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_PIPELINE_STATE_0099*)` [SDK: um/d3d12umddi.h:11981] | `d3d12_pipeline_calc_private_size` |
| `pfnCreatePipelineState` | `HRESULT (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDIARG_CREATE_PIPELINE_STATE_0099*, D3D12DDI_HPIPELINESTATE, D3D12DDI_HRTPIPELINESTATE)` [SDK: um/d3d12umddi.h:11980] | `d3d12_pipeline_create` |
| `pfnDestroyPipelineState` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, D3D12DDI_HPIPELINESTATE)` [SDK: um/d3d12umddi.h:2267] | `d3d12_pipeline_destroy` |

`Flags` 的取值是 `D3D12DDI_PIPELINE_STATE_FLAGS`：`D3D12DDI_PIPELINE_STATE_FLAG_NONE`（0）、`D3D12DDI_PIPELINE_STATE_FLAG_DYNAMIC_DEPTH_BIAS`（0x4）、`D3D12DDI_PIPELINE_STATE_FLAG_DYNAMIC_INDEX_BUFFER_STRIP_CUT`（0x8）[SDK: um/d3d12umddi.h:2198-2206]。后两位只对图形管线有意义，计算管线上记下后忽略。

`LibraryReference` 是 `D3D12DDI_LIBRARY_REFERENCE_0010`：`hLibrary` 与 `PipelineIndex` [SDK: um/d3d12umddi.h:3192-3196]。`ShaderCodeHash` 是 16 字节的 `D3D12DDI_SHADERCACHE_HASH` [SDK: um/d3d12umddi.h:4243-4246]。

着色器对象的错误经核心层回调 `pfnSetErrorCb(D3D10DDI_HRTDEVICE, HRESULT)` 交给运行时 [SDK: um/d3d12umddi.h:2602]、[SDK: um/d3d12umddi.h:2626]；设备对象存着运行时句柄与这份回调表。管线状态的三个入口有返回值，错误直接作为返回值。

## 私有内存

### 着色器对象

`d3d12_shader_private_size_with_signatures(unsigned code_size, unsigned input_entries, unsigned output_entries)` 回答字节数：对象头、按 `D3D12_SHADER_CODE_ALIGN`（8）向上取整的代码字节数，以及两组签名的条目数乘 `sizeof(D3D12DDIARG_SIGNATURE_ENTRY_0012)`（每条 20 字节）。`pfnCalcPrivateShaderSize` 与三个创建入口用同一个函数，两处不会写出分配范围。`d3d12_shader_private_size(code_size)` 是两组条目为 0 时的写法，计算着色器与只算代码时的取值相同。

| 部分 | 偏移 | 大小 |
|---|---|---|
| 对象头 | 0 | `sizeof(struct d3d12_shader)`，8 的倍数 |
| 代码副本 | 对象头之后 | 按 8 字节取整的代码字节数 |
| 输入签名条目 | 代码副本之后 | 输入条目数乘 `sizeof(D3D12DDIARG_SIGNATURE_ENTRY_0012)` |
| 输出签名条目 | 输入签名条目之后 | 输出条目数乘 `sizeof(D3D12DDIARG_SIGNATURE_ENTRY_0012)` |

### 计算管线状态

`d3d12_pipeline_private_size()` 回答 `sizeof(struct d3d12_pipeline)`：对象里只有指针与定长摘要，编译结果在堆上由 PanVK 一侧分配。因此私有内存的大小与参数无关，`pfnCalcPrivatePipelineStateSize` 不需要翻译或编译就能回答。

## `pfnCalcPrivateShaderSize`

| 返回 | 条件 |
|---|---|
| `d3d12_shader_private_size_with_signatures(code_size, in, out)` | 字节码被 `d3d12_dxil_program_read` 接受，且种类是像素（0）、顶点（1）或计算（5）。DXIL 程序取程序头的长度，DXBC 取令牌流的长度（直接传入的令牌流，或容器里 `SHEX`/`SHDR` 部分的数据）；`in` 与 `out` 是 `IOSignatures.Standard` 的两项条目数 |
| 0 | 字节码被拒绝（空指针、长度、种类不在 0、1、5 之内、着色器模型、位码魔数；DXBC 令牌流的种类、主版本与长度）、签名条目数与指针不符，或参数为空。写一行原因，运行时不分配私有内存 |

`Flags` 与 `LibraryReference` 不影响大小：前者的两位记下后忽略，后者在创建时拒绝。

种类不在 0、1、5 之内时，原因串写 `shader kind=<种类> is not pixel (0), vertex (1) or compute (5), program_version=0x<值>`。开发板实测运行时在 `RK_D3D12_LEVEL=11_0` 建设备时用它查一个 `vs_6_0` 程序的大小，因此本入口按字节码的种类回答，不假定计算阶段。

详细开关打开时写参数行，末尾是 `return <字节数>`。

## 三个建着色器入口

`pfnCreateVertexShader`、`pfnCreatePixelShader` 与 `pfnCreateComputeShader` 走同一份做法，入口的种类分别是 1、0 与 5。按下面的次序处理：

1. 校验字节码（与上一节同一份判断），并核对入口种类与字节码的种类。种类不符时原因串写 `shader kind=<字节码种类> does not match entry kind=<入口种类>, program_version=0x<值>`。拒绝时写原因并经 `pfnSetErrorCb` 回 `E_INVALIDARG`。
2. `LibraryReference.hLibrary` 非空：写原因并经 `pfnSetErrorCb` 回 `E_NOTIMPL`。
3. `Flags` 非 0：写一行已知两位被忽略，继续。
4. 清零私有内存，复制代码（DXIL 整段，DXBC 令牌流）与两组签名条目，记下参数（含字节码种类），存活着色器数加一，写建成行。

设备句柄为空时只写一行原因，没有回调可调。对象句柄为空时经回调回 `E_INVALIDARG`。

建成行：

```
pfnCreateComputeShader: shader <地址> created: cs_6_0, <字节数> bytes, hash <32 位十六进制>
pfnCreateVertexShader: shader <地址> created: vs_6_0 (0x00010060), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>
pfnCreatePixelShader: shader <地址> created: ps_6_0 (0x00000060), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>
pfnCreateComputeShader（DXBC）: shader <地址> created: cs_5_0 (0x00050050), bytecode=DXBC, <字节数> bytes, hash <32 位十六进制>
pfnCreateVertexShader（DXBC）: shader <地址> created: vs_5_0 (0x00010050), bytecode=DXBC, <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>
```

计算着色器的建成行与只收计算着色器时逐字相同。顶点与像素的建成行另写程序版本与两组签名的项数，因为这两种对象的签名决定阶段链接（[阶段链接与插值](../../gfx-shaders/linkage/README.md)）。DXBC 字节码的建成行加 `bytecode=DXBC` 与版本令牌（[DXBC 容器与签名](../../gfx-shaders/dxbc-container/reference.md)）。程序版本按类型与模型写成 `ps_6_0`、`vs_6_0` 或 `cs_6_0`（[程序版本文本](../../loading/ddi-tables/reference.md)的规则相同，DXBC 的 `cs_5_0` 同一写法）；哈希是参数结构里的 `ShaderCodeHash`，不从代码计算。

## `pfnDestroyShader`

对象头里有建成标记时把存活着色器数减一，标记清零。对象为空、标记不是建成时的取值（运行时在失败的创建路径上调用，或句柄不对）时只写一行原因，不改计数。

## `pfnCalcPrivatePipelineStateSize`

| 返回 | 条件 |
|---|---|
| `d3d12_pipeline_private_size()` | 参数结构通过校验 |
| 0 | 校验拒绝（下一节的条件表）。写一行原因，运行时不分配私有内存 |

详细开关打开时写参数行，末尾是 `return <字节数>`。

## `pfnCreatePipelineState`

先按着色器句柄分路：有顶点或网格着色器时走图形路径（[图形 PSO 组装](../../gfx-pipelines/graphics-pso/reference.md)）；计算与顶点着色器都给时回 `E_INVALIDARG`；只有放大着色器时回 `E_INVALIDARG`（放大段只与网格段一起编译）；三者都不给时回 `E_INVALIDARG`。下面的步骤与条件表只适用于计算路径。

按下面的次序处理：

1. 校验参数结构，与 `pfnCalcPrivatePipelineStateSize` 用同一个函数。拒绝时按下面的条件表回码。
2. `Flags` 带图形专用的两位：写一行，继续。着色器对象的 `Flags` 非 0：写一行，继续。
3. 从着色器对象取代码副本，用 `d3d12_dxil_program_read` 再读一次程序头。失败按翻译失败处理。
4. 按着色器对象的字节码种类选翻译入口：DXIL 用 `d3d12_shader_dxil_translate`，DXBC 用 `d3d12_shader_dxbc_translate`（另要两组签名条目合成容器）。资源的根参数覆盖由翻译时的回调核对，失败回 `E_INVALIDARG`。译成 SPIR-V 之后取编译后的入口名（DXIL 一侧，仅写入日志，管线状态不保存它）、工作组三维与按类别的资源个数。随后用 `d3d12_dxil_program_check_limits` 判工作组的三个维度与乘积。
5. 调设备后端表的 `shader_compile`，交 SPIR-V、入口名（码流里的 `main`，编译器按它在码流里查找入口）、推常量的字节数与四套内部绑定布局。随后再判一次上限，这次包含编译结果的共享内存。
6. 清零私有内存、记下摘要与 PanVK 着色器对象、存活管线状态数加一、写建成行。

| 条件 | 回给运行时的码 |
|---|---|
| `pArgs` 为空、`hRootSignature` 为空、`NodeMask` 不是 0 或 1、`Flags` 有已知位之外的位 | `E_INVALIDARG` |
| `hComputeShader` 不是建成的着色器对象 | `E_INVALIDARG` |
| 资源映射失败（没有根参数覆盖、越过范围、类别不符；翻译时由回调判） | `E_INVALIDARG` |
| 码流声明了内部设备不报告的 SPIR-V 能力 | `E_NOTIMPL` |
| 翻译失败（程序头、推常量超出 64 双字） | `E_INVALIDARG` |
| 工作组任一维或乘积超过上限 | `E_INVALIDARG` |
| 编译结果的工作组或共享内存超过上限 | `E_INVALIDARG` |
| 编译失败，内存不足 | `E_OUTOFMEMORY` |
| 编译失败，其余原因 | `E_FAIL` |
| `LibraryReference.hLibrary` 非空、计算路径上像素或域或外壳或几何或网格或放大着色器句柄非空 | `E_NOTIMPL` |
| 设备句柄为空 | `E_FAIL`（只写日志） |
| 对象句柄为空 | `E_INVALIDARG` |

失败时按相反次序收尾：校验失败不写私有内存；翻译失败放掉翻译入口建的中间结果；编译前或编译后的上限失败，先放掉已经取得的结果（编译后的失败先交回 PanVK 着色器对象）；编译失败先放掉 SPIR-V 与入口名再回码。设备上不留半个对象。

建成行：

```
pfnCreatePipelineState: pipeline state <地址> created: CS sm 6.0, hash <32 位十六进制>, workgroup <x>x<y>x<z>, shared <字节数> bytes, binary <字节数> bytes, push <双字数> dwords, resources srv=<个数> uav=<个数> cbv=<个数> sampler=<个数>, translate <微秒> us, compile <微秒> us
```

DXBC 字节码的着色器把 `CS sm 6.0` 换成版本令牌的模型，并在其后写 `bytecode=DXBC`：

```
pfnCreatePipelineState: pipeline state <地址> created: CS sm 5.0, bytecode=DXBC, hash <32 位十六进制>, workgroup <x>x<y>x<z>, shared <字节数> bytes, binary <字节数> bytes, push <双字数> dwords, resources srv=<个数> uav=<个数> cbv=<个数> sampler=<个数>, translate <微秒> us, compile <微秒> us
```

- 哈希是着色器对象的 `ShaderCodeHash`，不从代码计算。
- 工作组、共享内存与二进制来自编译结果；空程序的二进制是 0 字节。
- `push` 是根签名的推常量双字数，交给编译的字节数是它的 4 倍。
- `resources` 四项是翻译时四个回调映射成功的资源个数，按类别；采样器按根签名核对覆盖（表内采样器与静态采样器）后计入。
- 两段耗时各用性能计数器量一次，只进日志。
- 出现条件：两种写法（未命中与缓存命中）共用一个键，本进程前 8 个计算管线状态写关键行；之后详细开关打开时写详细行（级别 `V`，文字不变），关闭时只计数。累计到 16、32、64……个时写一行计数行 `pfnCreatePipelineState:compute pso x<次数> so far, …`，汇总里的 `pfnCreatePipelineState:compute pso x<次数>` 给总数（`d3d12_log_first_n`，见[日志的参考](../../loading/logging/reference.md)）。

## `pfnDestroyPipelineState`

对象头里有建成标记时：

1. 把 PanVK 着色器对象交回后端表的 `shader_destroy`（它持有内部逻辑设备上的 GPU 内存）。
2. 存活管线状态数减一，建成标记清零。

对象为空、标记不是建成时的取值时只写一行原因，不改计数。后端的销毁入口缺席时写一行原因，GPU 内存留在设备上，计数照减。

## 内容查询

`d3d12_shader_get_info(const struct d3d12_shader *, struct d3d12_shader_info *)` 交出着色器对象里的内容：

| 字段 | 含义 |
|---|---|
| `root_signature` | 创建时的根签名句柄 |
| `flags` | 创建时的 `Flags` |
| `hash` | 创建时的 `ShaderCodeHash` |
| `kind` | 程序头高 16 位：0 像素、1 顶点、5 计算 |
| `program_version` | 程序头第 1 个双字 |
| `code_size` | 代码副本的字节数 |
| `code` | 代码副本的指针 |
| `input_count`、`input_signature` | 输入签名条目数与条目副本的指针；项数为 0 时指针为空 |
| `output_count`、`output_signature` | 输出签名条目数与条目副本的指针；项数为 0 时指针为空 |

`d3d12_pipeline_get_info(const struct d3d12_pipeline *, struct d3d12_pipeline_info *)` 交出管线状态里的摘要：

| 字段 | 含义 |
|---|---|
| `program_version` | 程序头第 1 个双字 |
| `hash` | 着色器对象的 `ShaderCodeHash` |
| `workgroup[3]` | 编译结果里的工作组三维 |
| `shared_size` | 编译结果里的共享内存字节数 |
| `binary_size` | 编译结果里的二进制字节数 |
| `push_constant_dwords` | 交给编译的推常量双字数 |
| `root_signature` | 根签名布局的摘要：版本、参数个数、静态采样器个数、推常量双字数 |

两个查询函数在对象为空或没有建成标记时返回假，输出不动。`code` 在着色器对象销毁后失效；管线状态的摘要不指向任何别处。

管线状态另有两个只读查询，派发（[派发的参考](../../commands/dispatch/reference.md)）取编译结果与核对根签名用：

`d3d12_pipeline_get_shader(const struct d3d12_pipeline *,)` 交出编译结果（PanVK 着色器对象的不透明指针，派发经后端表的 `cmd_bind_compute_shader` 绑定）。`d3d12_pipeline_get_root_signature(const struct d3d12_pipeline *, struct d3d12_pipeline_root_signature *)` 交出根签名摘要四项（版本、参数个数、静态采样器个数、推常量双字数）。前者在对象为空或没有建成标记时返回空指针，后者在同一条件下返回假、输出不动；两者都不指向任何别处。

## 日志行

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后只计数；计数由 `CloseAdapter` 的汇总行写出。

### 着色器对象

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCreateComputeShader: shader <地址> created: <类型>_<主>_<次>, <字节数> bytes, hash <32 位十六进制>` | 计算着色器对象建成 | 每次成功创建一行 |
| `pfnCreateVertexShader: shader <地址> created: vs_6_0 (0x<程序版本>), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>` | 顶点着色器对象建成 | 每次成功创建一行 |
| `pfnCreatePixelShader: shader <地址> created: ps_6_0 (0x<程序版本>), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>` | 像素着色器对象建成 | 每次成功创建一行 |
| `pfnCreate<阶段>Shader: shader <地址> rejected: <原因>, hRootSignature=<句柄>, pShaderCode=<指针>, Flags=0x<值>, readable=<字节数>, E_INVALIDARG (0x80070057) reported to the runtime` | 程序头、入口种类或签名条目被拒绝 | 每类原因第一次；原因串来自 `d3d12_dxil_program_read` 与本模块的签名核对 |
| `pfnCreate<阶段>Shader: shader <地址> rejected: LibraryReference.hLibrary=<句柄> PipelineIndex=<序号> is not supported, E_NOTIMPL (0x80004001) reported to the runtime` | 库引用 | 第一次 |
| `pfnCreate<阶段>Shader: shader <地址> Flags=0x<值> (known flags are 0x1 shader tracing and 0x2 disable optimization), the flags are recorded and ignored` | 着色器 `Flags` | 第一次非零 |
| `pfnCreate<阶段>Shader: invalid argument: hDevice is NULL, ...` | 设备为空 | 第一次 |
| `pfnCreate<阶段>Shader: invalid argument: hShader.pDrvPrivate is NULL, E_INVALIDARG (0x80070057) reported to the runtime` | 对象句柄为空 | 第一次 |
| `pfnCalcPrivateShaderSize: pArgs is <NULL 或 valid>, the code is rejected (<原因>), readable=<字节数>, return 0 as the private size; the create entry for the same stage rejects the same call and reports E_INVALIDARG (0x80070057) or E_NOTIMPL (0x80004001)` | 私有内存回 0 | 第一次拒绝 |
| `pfnDestroyShader: shader <地址> has no created marker (magic=0x<值>), the creation did not succeed and nothing is released` | 销毁未建成的对象 | 第一次 |
| `pfnDestroyShader: invalid argument: hShader is NULL, nothing is released` | 句柄为空 | 第一次 |

原因键：`shader code: null pointer`、`shader code: program header`、`shader code: token stream`、`shader code: container header`、`shader code: container`、`shader code: program type`、`shader code: shader model`、`shader code: bitcode magic`、`shader code: signatures`、`shader code: arguments`、`pipeline library`、`shader flags`、`null device`、`null private memory`、`size reply`、`not created`、`null handle`、`no set error callback`。三个创建入口以各自的成员名作原因键，互不占用对方的行。

### 计算管线状态

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCreatePipelineState: pipeline state <地址> created: CS sm 6.0, hash <32 位十六进制>, workgroup <x>x<y>x<z>, shared <字节数> bytes, binary <字节数> bytes, push <双字数> dwords, resources srv=<个数> uav=<个数> cbv=<个数> sampler=<个数>, translate <微秒> us, compile <微秒> us`（DXBC 的着色器是 `CS sm 5.0, bytecode=DXBC`，见上面第二段原文） | 对象建成 | 本进程前 8 个写关键行，之后详细开关下写详细行，计数行与汇总给次数（`pfnCreatePipelineState:compute pso`） |
| `pfnCreatePipelineState: pipeline state <地址> rejected: <原因>, device <设备>, hComputeShader=<句柄>, hRootSignature=<句柄>, return <码>; nothing is translated and no count changes` | 校验拒绝 | 每类原因第一次；原因串见下面的原因键 |
| `pfnCreatePipelineState: pipeline state <地址> rejected: <上限的原因>, hash <32 位十六进制>, hComputeShader=<句柄>, E_INVALIDARG (0x80070057) returned to the runtime; nothing is compiled and no count changes` | 编译前的工作组上限 | 第一次 |
| `pfnCreatePipelineState: pipeline state <地址> rejected after compile: <上限的原因>, hash <32 位十六进制>, hComputeShader=<句柄>, entry point "<字节码一侧的入口名>" (<DXIL 或 DXBC>), SPIR-V entry "<码流入口名>", binary <字节数> bytes, E_INVALIDARG (0x80070057) returned to the runtime; the compiled shader is released and no count changes` | 编译后的上限 | 第一次 |
| `pfnCreatePipelineState: pipeline state <地址> Flags=0x<值> (graphics-only bits: 0x4 dynamic depth bias, 0x8 dynamic index buffer strip cut), the bits are recorded and ignored on a compute pipeline state` | 图形专用的 `Flags` 两位 | 第一次 |
| `pfnCreatePipelineState: pipeline state <地址>: shader Flags=0x<值> (known flags are 0x1 shader tracing and 0x2 disable optimization), the flags are recorded and ignored` | 着色器对象的 `Flags` | 第一次非零 |
| `pfnCreatePipelineState: translate failed: <原因>, pipeline state <地址>, hComputeShader=<句柄>, hRootSignature=<句柄>, hash <32 位十六进制>, translate <微秒> us, E_INVALIDARG (0x80070057) returned to the runtime` | 翻译失败 | 每类原因第一次；原因串来自翻译入口 |
| `pfnCreatePipelineState: translate failed: <原因>, pipeline state <地址>, hComputeShader=<句柄>, hash <32 位十六进制>, E_INVALIDARG (0x80070057) returned to the runtime` | 着色器对象里的代码副本读不出程序 | 第一次 |
| `pfnCreatePipelineState: compile failed: the shader compiler returned 0x<码>, pipeline state <地址>, hComputeShader=<句柄>, entry point "<字节码一侧的入口名>" (<DXIL 或 DXBC>), SPIR-V entry "<码流入口名>", SPIR-V <字节数> bytes, push <双字数> dwords, compile <微秒> us, return <E_OUTOFMEMORY 或 E_FAIL> (0x<码>)` | 编译失败 | 每类返回码第一次 |
| `pfnCreatePipelineState: device <设备> has no shader compiler (backend is <指针>), pipeline state <地址>, SPIR-V <字节数> bytes, E_FAIL (0x80004005) returned to the runtime` | 设备没有后端表或没有编译入口 | 第一次 |
| `pfnCreatePipelineState: invalid argument: hDevice is NULL, ...` | 设备为空 | 第一次 |
| `pfnCreatePipelineState: invalid argument: hPipelineState.pDrvPrivate is NULL, ...` | 对象句柄为空 | 第一次 |
| `pfnCalcPrivatePipelineStateSize: the arguments are rejected (<原因>), return 0 as the private size; pfnCreatePipelineState rejects the same call and returns 0x<码>` | 私有内存回 0 | 第一次拒绝 |
| `pfnDestroyPipelineState: pipeline state <地址> has no created marker (magic=0x<值>), the creation did not succeed and nothing is released` | 销毁未建成的对象 | 第一次 |
| `pfnDestroyPipelineState: invalid argument: hPipelineState is NULL, nothing is released` | 句柄为空 | 第一次 |
| `pfnDestroyPipelineState: pipeline state <地址> cannot release the compiled shader <指针>: the backend of device <设备> has no shader destroy entry, the GPU memory stays allocated` | 后端没有销毁入口 | 第一次 |

原因键：`arguments`、`pipeline library`、`node mask`、`pipeline flags`、`compute shader`、`graphics shaders`、`root signature`、`compute shader object`、`translate failed: program`、`translate failed`、`workgroup limits`、`limits after compile`、`no shader compiler`、`compile failed`、`graphics flags`、`shader flags`、`null device`、`null private memory`、`not created`、`null handle`、`no shader destroy`。

## 参数行

详细开关（`RK_D3D12_VERBOSE` 恰为 `1`，或日志目录有 `rk_d3d12_verbose.txt`）打开时，八个入口每项前 8 次调用写参数全文，之后只计数。字段次序与措辞与桩时期相同：

```
ddi trace: device core <成员名>: call <N> device=<句柄> [hShader=<句柄>] hRootSignature=<句柄> pShaderCode=<指针> Flags=0x<值> LibraryReference.hLibrary=<句柄或 NULL> PipelineIndex=<序号> ShaderCodeHash=<32 位十六进制> IOSignatures=<指针或 NULL> [in=<项数> out=<项数>] [in[<i>]=SystemValue=<值> Register=<值> Mask=0x<值> RegisterComponentType=<值> MinPrecision=<值> ...] [out[<i>]=...] <代码段> [first64=<十六进制>] [-> <结果>]
```

上面是着色器的五个入口。两份签名各有条目时，每一条写成一个段：`in[<i>]` 与 `out[<i>]` 是组名与序号，其后依次写系统值、寄存器、掩码、分量类型与最小精度；项数为 0 或指针为空时不写该组的条目段。管线状态的三个入口按 `D3D12DDIARG_CREATE_PIPELINE_STATE_0099` 的字段次序写：七个着色器句柄、`hRootSignature`、`hBlendState`、`SampleMask`、`hRasterizerState`、`hDepthStencilState`、`hElementLayout`、`IBStripCutValue`、`PrimitiveTopologyType`、`NumRenderTargets`、`RTVFormats`、`DSVFormat`、`SampleDesc`、`NodeMask`、`LibraryReference` 的两项、`ViewInstancingDesc` 的三项、`hMeshShader`、`hAmplificationShader` 与 `Flags`，句柄占位项在有值时写 `<-句柄>`。代码段见[函数表](../../loading/ddi-tables/reference.md)。一行装不下时在段的边界换续行，续行以同一开头加 ` (continued):` 起头。销毁入口的行只有设备句柄与对象句柄。

## 计数

- 参数行与计数汇总：调用点 `ddi_trace`，原因键是成员名；汇总行写成 `summary CloseAdapter: ddi_trace:<成员名> x<次数>`。
- 存活着色器与存活管线状态：设备对象的五类未释放计数中的两项。`pfnDestroyDevice` 的行里写作 `shaders=<个数>` 与 `pipeline states=<个数>`；拆完设备之后都应为 0。
