# 状态对象的接口

上级：[状态对象](README.md)。步骤与理由见 [design.md](design.md)。

九个入口分三组，声明在 mesa 的 `src/panfrost/d3d12/d3d12_state_objects.h`，实现在 `d3d12_state_objects.c`。按区填表在 `d3d12_pipeline_area.c`，与着色器、管线状态一起填；几何、外壳、域、网格与放大的建着色器入口都已实现（外壳与域见[外壳与域着色器](../../gs-tess-so/tessellation/README.md)，网格与放大见[网格与放大着色器](../../advanced/mesh-shaders/README.md)，管线状态对它们的阶段检查与对象校验见[图形 PSO 组装](../graphics-pso/README.md)）。

## 对照 DDI

参数结构的版本按设备核心表 0109 的成员类型取 [SDK: um/d3d12umddi.h:13461-13471]。

### 混合状态

参数结构是 `D3D12DDI_BLEND_DESC_0010`，字段依次为 `AlphaToCoverageEnable`、`IndependentBlendEnable`、`RenderTarget[D3D12DDI_SIMULTANEOUS_RENDER_TARGET_COUNT]`、`LibraryReference` [SDK: um/d3d12umddi.h:3211-3217]。每个渲染目标项是 `D3D12DDI_RENDER_TARGET_BLEND_DESC`：`BlendEnable`、`LogicOpEnable`、`SrcBlend`、`DestBlend`、`BlendOp`、`SrcBlendAlpha`、`DestBlendAlpha`、`BlendOpAlpha`、`LogicOp`、`RenderTargetWriteMask` [SDK: um/d3d12umddi.h:2808-2820]。

| 设备核心表项 | 原型 | 实现 |
|---|---|---|
| `pfnCalcPrivateBlendStateSize` | `SIZE_T (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDI_BLEND_DESC_0010 *)` [SDK: um/d3d12umddi.h:3219-3220] | `d3d12_blend_state_calc_private_size` |
| `pfnCreateBlendState` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDI_BLEND_DESC_0010 *, D3D12DDI_HBLENDSTATE)` [SDK: um/d3d12umddi.h:3222-3223] | `d3d12_blend_state_create` |
| `pfnDestroyBlendState` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, D3D12DDI_HBLENDSTATE)` [SDK: um/d3d12umddi.h:2969-2971] | `d3d12_blend_state_destroy` |

### 深度模板状态

参数结构是 `D3D12DDI_DEPTH_STENCIL_DESC_0095`，字段依次为 `DepthEnable`、`DepthWriteMask`、`DepthFunc`、`StencilEnable`、`FrontEnable`、`BackEnable`、`FrontFaceStencilReadMask`、`FrontFaceStencilWriteMask`、`FrontFace`、`BackFace`、`LibraryReference`、`DepthBoundsTestEnable`、`BackFaceStencilReadMask`、`BackFaceStencilWriteMask` [SDK: um/d3d12umddi.h:11392-11408]。正反面各是一个 `D3D12DDI_DEPTH_STENCILOP_DESC`：`StencilFailOp`、`StencilDepthFailOp`、`StencilPassOp`、`StencilFunc` [SDK: um/d3d12umddi.h:2847-2853]。

| 设备核心表项 | 原型 | 实现 |
|---|---|---|
| `pfnCalcPrivateDepthStencilStateSize` | `SIZE_T (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDI_DEPTH_STENCIL_DESC_0095 *)` [SDK: um/d3d12umddi.h:11410-11411] | `d3d12_depth_stencil_state_calc_private_size` |
| `pfnCreateDepthStencilState` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDI_DEPTH_STENCIL_DESC_0095 *, D3D12DDI_HDEPTHSTENCILSTATE)` [SDK: um/d3d12umddi.h:11413-11415] | `d3d12_depth_stencil_state_create` |
| `pfnDestroyDepthStencilState` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, D3D12DDI_HDEPTHSTENCILSTATE)` [SDK: um/d3d12umddi.h:2978-2979] | `d3d12_depth_stencil_state_destroy` |

### 光栅化状态

参数结构是 `D3D12DDI_RASTERIZER_DESC_0102`，字段依次为 `FillMode`、`CullMode`、`FrontCounterClockwise`、`DepthBias`、`DepthBiasClamp`、`SlopeScaledDepthBias`、`DepthClipEnable`、`ScissorEnable`、`LineRasterizationMode`、`ForcedSampleCount`、`ConservativeRasterizationMode`、`LibraryReference` [SDK: um/d3d12umddi.h:12494-12508]。它没有旧结构的 `MultisampleEnable` 与 `AntialiasedLineEnable` 两位。

| 设备核心表项 | 原型 | 实现 |
|---|---|---|
| `pfnCalcPrivateRasterizerStateSize` | `SIZE_T (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDI_RASTERIZER_DESC_0102 *)` [SDK: um/d3d12umddi.h:12510-12511] | `d3d12_rasterizer_state_calc_private_size` |
| `pfnCreateRasterizerState` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, _In_ CONST D3D12DDI_RASTERIZER_DESC_0102 *, D3D12DDI_HRASTERIZERSTATE)` [SDK: um/d3d12umddi.h:12512-12513] | `d3d12_rasterizer_state_create` |
| `pfnDestroyRasterizerState` | `VOID (APIENTRY *)(D3D12DDI_HDEVICE, D3D12DDI_HRASTERIZERSTATE)` [SDK: um/d3d12umddi.h:2981-2982] | `d3d12_rasterizer_state_destroy` |

### 枚举取值

| 枚举 | 取值 | 依据 |
|---|---|---|
| `D3D12DDI_FILL_MODE` | `WIREFRAME`=2、`SOLID`=3 | [SDK: um/d3d12umddi.h:753-758] |
| `D3D12DDI_CULL_MODE` | `NONE`=1、`FRONT`=2、`BACK`=3 | [SDK: um/d3d12umddi.h:761-766] |
| `D3D12DDI_CONSERVATIVE_RASTERIZATION_MODE` | `OFF`=0、`ON`=1 | [SDK: um/d3d12umddi.h:768-772] |
| `D3D12DDI_LINE_RASTERIZATION_MODE` | `ALIASED`=0、`ALPHA_ANTIALIASED`=1、`QUADRILATERAL_WIDE`=2、`QUADRILATERAL_NARROW`=3 | [SDK: um/d3d12umddi.h:12486-12492] |
| `D3D12DDI_COMPARISON_FUNC` | `NEVER`=1 到 `ALWAYS`=8 | [SDK: um/d3d12umddi.h:1082-1092] |
| `D3D12DDI_DEPTH_WRITE_MASK` | `ZERO`=0、`ALL`=1 | [SDK: um/d3d12umddi.h:2829-2833] |
| `D3D12DDI_STENCIL_OP` | `KEEP`=1 到 `DECR`=8 | [SDK: um/d3d12umddi.h:2835-2845] |
| `D3D12DDI_BLEND` | 1～11、14～21；12、13 保留 | [SDK: um/d3d12umddi.h:2740-2763] |
| `D3D12DDI_BLEND_OP` | 1～5 | [SDK: um/d3d12umddi.h:2765-2772] |
| `D3D12DDI_LOGIC_OP` | 0～15 | [SDK: um/d3d12umddi.h:2786-2806] |
| `D3D12DDI_COLOR_WRITE_ENABLE` | `RED`=1、`GREEN`=2、`BLUE`=4、`ALPHA`=8、`ALL`=0xf | [SDK: um/d3d12umddi.h:2774-2782] |

`LibraryReference` 是 `D3D12DDI_LIBRARY_REFERENCE_0010`：`hLibrary` 与 `PipelineIndex` [SDK: um/d3d12umddi.h:3192-3196]。

## 私有内存

三个大小入口返回各自对象的固定字节数，与描述的内容无关：

| 函数 | 返回 |
|---|---|
| `d3d12_blend_state_private_size` | `sizeof(struct d3d12_blend_state)`：对象头加 `D3D12DDI_BLEND_DESC_0010` |
| `d3d12_depth_stencil_state_private_size` | `sizeof(struct d3d12_depth_stencil_state)`：对象头加 `D3D12DDI_DEPTH_STENCIL_DESC_0095` |
| `d3d12_rasterizer_state_private_size` | `sizeof(struct d3d12_rasterizer_state)`：对象头加 `D3D12DDI_RASTERIZER_DESC_0102` |

对象头是建成标记与设备对象指针，共 16 字节。`pfnCalcPrivate*Size` 与建立入口用同一个函数算大小，两处不会写出分配范围。三个大小函数本身不校验描述，对任何参数都返回同一个值。

## `pfnCalcPrivate*Size`

| 返回 | 条件 |
|---|---|
| 对应对象的固定字节数 | 任何参数（含描述为空）；描述的内容不影响大小 |

描述为空的调用由建立入口拒绝。

## `pfnCreate*State`

三组走同一份做法，按下面的次序处理：

1. 设备句柄为空：只写一行原因，不建对象，没有回调可调。
2. 对象句柄为空：写一行原因并经 `pfnSetErrorCb` 返回 `E_INVALIDARG`。
3. 描述为空：写一行原因并经 `pfnSetErrorCb` 返回 `E_INVALIDARG`。
4. 清零私有内存，记下建成标记与设备对象指针，把整份描述复制进去，对应的存活计数加一，写建成行。

拒绝的调用不写私有内存。建成行的行格式见 [design.md](design.md) 的"建成行"：混合是一组行，深度模板与光栅化各一行。

## `pfnDestroy*State`

对象头里有建成标记时把对应的存活计数减一，标记清零。对象为空、标记不是建成时的取值（运行时在失败的建立路径上调用，或句柄不对）时只写一行原因，不改计数。销毁不使用 `hDevice`：设备对象指针在对象头里。

## 描述查询

| 函数 | 交出 |
|---|---|
| `d3d12_blend_state_get_desc(const struct d3d12_blend_state *, D3D12DDI_BLEND_DESC_0010 *)` | 描述副本按值写到输出 |
| `d3d12_depth_stencil_state_get_desc(const struct d3d12_depth_stencil_state *, D3D12DDI_DEPTH_STENCIL_DESC_0095 *)` | 同上 |
| `d3d12_rasterizer_state_get_desc(const struct d3d12_rasterizer_state *, D3D12DDI_RASTERIZER_DESC_0102 *)` | 同上 |

对象或输出为空、对象没有建成标记时返回假，输出不动。输出的结构里没有指针，副本在对象销毁后仍然有效。

## 日志行

每一类拒绝有固定的原因键，第一次写全文，之后只计数；汇总行由 `CloseAdapter` 输出。

### 大小入口

| 日志行（原文） | 含义 |
|---|---|
| 深度模板与光栅化同上，成员名分别是 `pfnCreateDepthStencilState` 与 `pfnCreateRasterizerState` |  |

原因键：`size reply`。

### 建立与销毁入口

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCreateBlendState: blend state <地址> created: AlphaToCoverageEnable=<值>, IndependentBlendEnable=<值>, render targets=<项数>, LibraryReference.hLibrary=<指针>, PipelineIndex=<序号>` | 混合对象建成 | 本进程前 8 个混合对象的这一组（本行、八个渲染目标行与下面的复用行）写关键行，之后详细开关下整组写详细行（级别 `V`，文字不变），关闭时整组只计数；组内不拆开判定。计数行 `pfnCreateBlendState:blend state x<次数> so far, …` 与汇总给次数（`d3d12_log_first_n_wanted`，见[日志的参考](../../loading/logging/reference.md)） |
| `pfnCreateBlendState: blend state <地址>: RT[<序号>]: ... WriteMask=0x<值>` | 一个渲染目标的全部字段 | 与建成行同组：八个渲染目标各一行；不被使用的七项照样写出 |
| `pfnCreateBlendState: blend state <地址>: RT[1..7] are not used, IndependentBlendEnable=0 reuses the first render target entry` | 其余七项被第一项复用 | 与建成行同组：独立混合为 0 时一行 |
| `pfnCreateDepthStencilState: depth stencil state <地址> created: ... DepthBoundsTestEnable=<值>, LibraryReference.hLibrary=<指针>, PipelineIndex=<序号>` | 深度模板对象建成 | 每次成功建立一行 |
| `pfnCreateRasterizerState: rasterizer state <地址> created: ... ConservativeRasterizationMode=<值>, LibraryReference.hLibrary=<指针>, PipelineIndex=<序号>` | 光栅化对象建成 | 每次成功建立一行 |
| `pfnCreate<...>: state object <地址> rejected: the description is NULL, E_INVALIDARG (0x80070057) reported to the runtime` | 描述为空 | 第一次 |
| `pfnCreate<...>: invalid argument: hDevice is NULL, ...` | 设备为空 | 第一次 |
| `pfnCreate<...>: invalid argument: pDrvPrivate is NULL, E_INVALIDARG (0x80070057) reported to the runtime` | 对象句柄为空 | 第一次 |
| `pfnCreate<...>: state object <地址> has no created marker (magic=0x<值>, expected 0x<值>), the creation did not succeed and nothing is released` | 销毁未建成的对象 | 第一次 |
| `pfnCreate<...>: invalid argument: the state object handle is NULL, nothing is released` | 销毁时句柄为空 | 第一次 |

`<...>` 取三个建立入口的成员名。销毁入口的日志用建立入口的成员名作调用点，原因键是 `null handle` 与 `not created`。原因键还有 `null device`、`null private memory`、`null description` 与 `no set error callback`。三条建成行的末尾都写 `LibraryReference.hLibrary` 与 `PipelineIndex` 的原值。

## 计数

- 混合、深度模板与光栅化三种存活计数：设备对象八类未释放计数中的三项，由 `d3d12_device_live_objects` 交出的 `blend_states`、`depth_stencil_states` 与 `rasterizer_states` 三个字段。`pfnDestroyDevice` 的未释放行只写原有五项，不含这三项。
- 参数行与计数汇总：建立与大小入口没有参数行输出。
