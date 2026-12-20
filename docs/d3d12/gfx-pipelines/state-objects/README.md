---
id: D12-PSO-STOBJ
title: 状态对象
paths:
  - mesa:src/panfrost/d3d12/d3d12_state_objects.c
  - mesa:src/panfrost/d3d12/d3d12_state_objects.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_device.c
  - mesa:src/panfrost/d3d12/tests/d3d12_state_objects_test.c
---
# 状态对象

混合、深度模板与光栅化三种状态对象的建立与销毁。

运行时在 `RK_D3D12_LEVEL=11_0` 上建设备时建一个图形管线，其中按次序建立混合、深度模板与光栅化三种状态对象。本模块负责这三组共九个设备核心表项：回答私有内存的大小、建立对象与销毁对象。建立时只校验描述的取值、把整份描述复制进运行时给的私有内存、写一行建成行，不翻译，也不建后端对象。

三种描述翻成 Vulkan 状态不在本模块做。混合归[混合与逻辑运算](../blend/README.md)，光栅化归[光栅化](../rasterizer/README.md)，深度模板归[深度模板](../depth-stencil/README.md)；三者的组合归图形管线状态（`D12-PSO`）。翻译模块与图形管线状态按[描述查询](#描述查询)取对象里的描述副本，不读运行时的描述缓冲。

## 职责

- 负责：`pfnCalcPrivateBlendStateSize`、`pfnCalcPrivateDepthStencilStateSize` 与 `pfnCalcPrivateRasterizerStateSize` 回答各类对象固定的私有内存字节数（对象头加整份描述副本）。描述为空或不合法时返回 0 并写一行原因。
- 负责：`pfnCreateBlendState`、`pfnCreateDepthStencilState` 与 `pfnCreateRasterizerState` 按 DDI 与 D3D12 公开规范的规则校验描述，把整份描述复制进私有内存，记下建成标记与设备对象指针，写一行建成行，并把对应的存活计数加一。
- 负责：拒绝经核心层回调 `pfnSetErrorCb` 交给运行时：描述为空或不合法时返回 `E_INVALIDARG`，`LibraryReference.hLibrary` 非空时返回 `E_NOTIMPL`。建立状态对象没有返回值，这是唯一的报错路径。
- 负责：`pfnDestroyBlendState`、`pfnDestroyDepthStencilState` 与 `pfnDestroyRasterizerState` 按建成标记把对应的存活计数减一；对象没有建成标记时只写原因，不改计数。
- 负责：为设备记混合、深度模板与光栅化三种存活计数，供 `d3d12_device_live_objects` 查询。
- 不负责：把描述翻成 Vulkan 的颜色混合、光栅化与深度模板状态。归[混合与逻辑运算](../blend/README.md)、[光栅化](../rasterizer/README.md)与[深度模板](../depth-stencil/README.md)。
- 不负责：保守光栅化与深度范围测试的可支持性判定。本模块只收下描述；翻译模块不报这两项能力时由它拒绝。
- 不负责：图形管线状态的校验与组装，也不负责渲染目标格式、采样描述与图元拓扑。归图形管线状态（`D12-PSO`）。
- 不负责：管线库。`LibraryReference.hLibrary` 非空时本模块拒绝，库本身归`D12-CACH`。

步骤与理由见 [design.md](design.md)。接口、日志行与计数见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_state_objects.c` | 三组九个设备核心表项、描述的合法性规则、私有内存的布局、拒绝与建成行 |
| mesa 的 `src/panfrost/d3d12/d3d12_state_objects.h` | 三个不透明对象的声明、九项入口与三个描述查询函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | `d3d12_ddi_area_pipelines`：填着色器五项、管线状态三项与三种状态对象九项，共十七项 |
| mesa 的 `src/panfrost/d3d12/d3d12_device.c`、`.h` | 八类对象未释放计数的三个状态对象项与 `d3d12_device_live_objects` |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_state_objects_test.c` | 三种状态对象的单测 |

## 本目录的文件

- [design.md](design.md)：为什么不翻译、三种对象的私有内存布局、描述的合法性规则、拒绝与返回码、建成行的写法、计数与设计选择。
- [reference.md](reference.md)：九项入口对照 DDI 的原型与结构、枚举取值、私有内存、描述查询、日志行与计数。
- [testing.md](testing.md)：用例的输入与核对、改动的编译单元、验证记录。

## 描述查询

三个查询函数各交出一份整份描述副本，图形管线状态用它取三种状态：

| 函数 | 交出 |
|---|---|
| `d3d12_blend_state_get_desc` | `D3D12DDI_BLEND_DESC_0010` 的副本 |
| `d3d12_depth_stencil_state_get_desc` | `D3D12DDI_DEPTH_STENCIL_DESC_0095` 的副本 |
| `d3d12_rasterizer_state_get_desc` | `D3D12DDI_RASTERIZER_DESC_0102` 的副本 |

对象为空或没有建成标记时返回假，输出不动。副本按值复制，对象销毁之后仍然有效。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[图形着色器](../../gfx-shaders/README.md)（`D12-GSH`）
被依赖：[缓存与管线库](../../cache/README.md)（`D12-CACH`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 状态对象 | 运行时给的私有内存里的一个对象：对象头（建成标记与设备对象指针）之后紧跟整份描述副本。三组入口之一建立，对应的销毁入口拆除 |
| 描述副本 | 建立时从运行时给的描述结构整份复制到对象里的数据。翻译模块与图形管线状态按查询函数取它 |
| 独立混合 | `D3D12DDI_BLEND_DESC_0010` 的 `IndependentBlendEnable`。非 0 时八个渲染目标各用自己的混合描述；为 0 时第一项复用到其余七项 |
| 写掩码 | `RenderTargetWriteMask`，取值是 `D3D12DDI_COLOR_WRITE_ENABLE` 的位组合，只有低 4 位有效 |
| 库引用 | 描述里的 `LibraryReference.hLibrary`。非空表示描述取自管线库，本驱动不支持 |
