# 图形 PSO 组装的测试

上级：[图形 PSO 组装](README.md)。步骤与理由见 [design.md](design.md)。

一个用例，套件是 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-PSO-GPSO` | `d3d12_pipeline_gfx_test` | `d3d12_pipeline.c` 的分路与销毁选路、`d3d12_pipeline_gfx.c`、`d3d12_pipeline_gfx_check.c`、`d3d12_pipeline_area.c` 的三项 |

用例随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时末行是：

```
d3d12_pipeline_gfx_test: PASS (0 checks failed)
```

退出码非 0 表示失败。

## 设备与假后端

图形管线状态的创建要调设备后端表的图形编译入口，因此设备经假后端建出：`d3d12_fake_backend_install` 装表，`d3d12_device_create` 按五步建出设备对象。假后端的 `gfx_shader_compile` 记下一次调用与全部参数，交回固定结果：顶点段 2048 字节、片元段 1024 字节、顶点与片元段的共享内存都是 0、顶点段不写点大小；有几何段时另交回几何句柄，没有几何段或像素段时不交回对应的句柄。`d3d12_fake_backend_set_gfx_caps_no_geometry` 让图形能力不报 `geometryShader`，用于 6f 的拒绝。`d3d12_fake_backend_fail_gfx_shader_compile` 让之后的图形编译返回指定的码且不交回任何结果，直到恢复为 `S_OK`；`d3d12_fake_backend_set_gfx_fragment_summary` 换掉编译结果里的片元段五项（写深度、写模板、写覆盖、按采样执行、提前深度测试），`d3d12_fake_backend_set_gfx_vertex_summary` 换掉写内存三位与设备特性一位，`d3d12_fake_backend_reset` 恢复缺省（片元段五项全假、写内存三位全假、特性一位为真、图形能力报 `geometryShader`）。`d3d12_fake_backend_gfx_shader_call` 按次序取回调用记录，编译与销毁各一条，记录上限是 24 条。

假后端替各段编译结果合记一笔存活着色器（真后端记的是 PanVK 的着色器对象）。用例因此在一处写成"本用例的着色器对象一笔，假后端替各段编译结果合记的一笔"两项。

三种状态对象、输入布局与根签名都经真实现建出：根签名是开发板实测的空签名（1.2 版、0 个参数、0 个静态采样器、`Flags=0`、`NodeMask=1`）；三种状态取 D3D12 的缺省描述；输入布局是两元素，POSITION `R32G32B32_FLOAT` 在槽 0 偏移 0、寄存器 0，TEXCOORD `R32G32_FLOAT` 在槽 0 偏移 12、寄存器 1。翻译、阶段链接、顶点输入翻译与格式校验走真实现，只有编译由假后端代替。日志经 `d3d12_log_set_sink` 换成收集钩子，不写真实日志文件。

## 输入与核对

### 1. 分路

| 输入 | 核对 |
|---|---|
| 三个入口赋给 `PFND3D12DDI_CALC_PRIVATE_PIPELINE_STATE_SIZE_0099`、`PFND3D12DDI_CREATE_PIPELINE_STATE_0099`、`PFND3D12DDI_DESTROY_PIPELINE_STATE` | 类型在编译期对上 |
| 只有顶点着色器 | 私有内存 = `d3d12_pipeline_gfx_private_size()`，比计算对象大，且不超过用例的 16 KiB 私有内存 |
| 只有计算着色器 | 私有内存 = `d3d12_pipeline_private_size()`，与图形对象不同 |

### 2. 开发板实测的内部图形管线

参数取开发板实测值（`RK_D3D12_LEVEL=11_0` 建设备时的 `pfnCalcPrivatePipelineStateSize` 与 `pfnCreatePipelineState`）：`hComputeShader=NULL`、`hVertexShader` 非空、其余五个阶段句柄为 NULL、`hRootSignature` 为空签名、`SampleMask=0x00000000`、`hBlendState`、`hRasterizerState`、`hDepthStencilState` 都是缺省描述、`hElementLayout=NULL`、`IBStripCutValue=0`、`PrimitiveTopologyType=1`（点）、`NumRenderTargets=0`、`RTVFormats` 全 0、`DSVFormat=0`、`SampleDesc=1/0`、`NodeMask=0x1`、`LibraryReference.hLibrary=NULL`、`PipelineIndex=0`、`ViewInstanceCount=0`、`Flags=0x0`。

| 输入 | 核对 |
|---|---|
| 同形顶点着色器 `gfx_vs_position`（`vs_6_0`、没有输入、一个 `SV_Position` 输出）；`ShaderCodeHash` `d4d971d33763af7a2354fa0e1614dc04`（开发板实测） | 建成、没有错误回调、存活管线状态 1、存活着色器 2（对象一笔、假后端替各段合记一笔） |
| 建成行 | 顶点段程序版本 `0x00010060` 与代码字节数、`no pixel shader`、`gs=none`、`position table vs in=0 out=1 ps in=0 out=0 linked=0 unwritten=0`、`raster fill=3 cull=0x3 front=cw …`、`depth test=1 write=1 compare=1`、`render targets 0: none, depth none, samples 1/0 mask 0x00000000, topology point(1), strip cut 0, vertex input 0 bindings 0 attributes 0 divisors zero-filled=0`、`shared 0/0 bytes, push 0 dwords`；没有 `ddi stub` 行 |
| 假后端收到的参数 | 只有一次图形编译、没有计算编译；顶点 SPIR-V 非空且字节数是 4 的倍数、入口名 `main`；片元段与入口名都为空；拓扑是点、渲染目标 0 个、采样数 1、alpha 转覆盖关、推常量 0 字节 |
| 摘要（`d3d12_pipeline_gfx_get_info`） | 顶点程序版本 `0x00010060`、像素版本 0、顶点哈希等于 `ShaderCodeHash`、点拓扑、没有几何段与像素段、三段键摘要都非 0（没有几何段时几何键为空键，摘要同样非 0）、顶点二进制 2048、片元 0、顶点共享内存 0、不写点大小、渲染目标 0、深度 `DXGI_FORMAT_UNKNOWN`、采样 1/0、掩码 0、拓扑点、条带切断值关、节点掩码 1、标志位 0、顶点输入两组数组都空；各段查询交出后端交回的指针；计算路径的查询不认这个对象 |
| 开发板实测的销毁次序 | 先拆着色器对象，再把它的整块私有内存改写成 `0x5a`，摘要逐字节不变 |
| 销毁 | 存活管线状态 0；后端收到 `gfx_shader:destroy`，顶点段是编译时交回的指针，几何段与片元段为空；查询与各段指针此后返回假或空；再拆一次只写 `has no created marker`，后端调用次数不变 |

### 3. 顶点加像素

| 输入 | 核对 |
|---|---|
| `gfx_vs_position` 加 `gfx_ps_constant`（`ps_6_0`，只写常量颜色）；输入布局两元素；一个 `R8G8B8A8_UNORM` 渲染目标；三角形拓扑 | 建成；建成行含 `ps_6_0 (0x00000060)`、`position table vs in=2 out=1 ps in=0 out=0 linked=0 unwritten=0`、`render targets 1: 28, depth none, samples 1/0`、`topology triangle(3)`、`vertex input 1 bindings 2 attributes 0 divisors zero-filled=0` |
| 假后端收到的参数 | 片元 SPIR-V 非空、入口名 `main`；拓扑三角形；渲染目标 1 个、格式 `R8G8B8A8_UNORM`；采样数 1 |
| 摘要 | 有像素段、像素程序版本 `0x00000060`、像素键摘要非 0、片元二进制 1024；渲染目标数组；顶点输入的绑定步进 20 字节、两个属性的位置号 0 与 1、偏移 0 与 12、没有读 0 的输入；混合的写掩码 `0xf`；光栅化是实心、剔除背面（Vulkan 的 `D3D12_VK_CULL_MODE_BACK_BIT`）；深度测试开 |
| 销毁 | 各段一起交回，片元段是编译时交回的指针 |

### 3b. 开发板实测的独立混合描述

| 输入 | 核对 |
|---|---|
| 混合状态对象取开发板实测的 `pfnCreateBlendState` 原值：`IndependentBlendEnable=1`；`RT[0]` 开混合 5/6/1、2/1/1；`RT[1]` 开混合 2/2/1、2/2/5；`RT[2]` 开混合 11/2/4、6/5/1（颜色 `MIN`、alpha `ADD`）；其余为缺省值。`gfx_vs_position` 加 `gfx_ps_constant`，一个 `R8G8B8A8_UNORM` 渲染目标，三角形拓扑；详细开关经环境变量 `RK_D3D12_VERBOSE=1` 打开 | 建成，没有拒绝行；详细行为 `… blend attachments (Vulkan values, independent): RT[0] blend=1 color=6/7/op0 alpha=1/0/op0 mask=0xf, RT[1] blend=1 color=1/1/op0 alpha=1/1/op4 mask=0xf, RT[2] blend=1 color=14/1/op3 alpha=7/6/op0 mask=0xf, RT[3] blend=0 …`。改动前的源文件上这一份以混合翻译失败拒绝，用例失败 |

### 4. 像素段的五项摘要与两个输出选项

`d3d12_fake_backend_set_gfx_fragment_summary` 换掉假后端交回的片元段五项；`d3d12_caps_set_test_internal_flags` 换掉 1004 的回答，负数恢复缺省。同一个顶点着色器配上不同的像素着色器，各建一次：

| 输入 | 核对 |
|---|---|
| 写 `SV_Depth` 的像素着色器，`DSVFormat=DXGI_FORMAT_UNKNOWN` | 建成；建成行含 `depth none, samples 1/0` 与 `fragment depth=1 stencil=0 coverage=0 per-sample=0 early-depth=0`；摘要的 `fragment_writes_depth` 为真、`dsv_format` 是 `DXGI_FORMAT_UNKNOWN` |
| 写覆盖、按采样执行各一份 | 摘要与建成行各写对应的一位 |
| 目标 0 用 `SRC1_COLOR` 的双源混合状态，与非双源各建一次 | 建成行 `dual=0` 与 `dual=1`；摘要的 `blend.dual_source` 随混合状态变；两份 `pixel_key_digest` 不同 |
| 写 `SV_StencilRef`，1004 报假 | 返回 `E_NOTIMPL`；原因写出管线状态地址、像素哈希、`fragment_writes_stencil=1`、`ShaderSpecifiedStencilRef=FALSE` 与返回码；存活管线状态 0；假后端收到编译与销毁各一笔，各段一起交回 |
| 同一份参数，1004 报真（缺省） | 建成；建成行与摘要写出 `stencil=1` |

五项由假后端注入，取值依据见[像素着色器系统值的设计](../../gfx-shaders/ps-sysvals/design.md)的"片元段摘要"；像素着色器语料由 dxc 实编。用例的核对还覆盖 `d3d12_pipeline_gfx_get_info` 交出的摘要副本与两个键项的摘要。

### 4b. 写内存的两个阶段

`d3d12_fake_backend_set_gfx_vertex_summary` 换掉假后端交回的写内存三位与设备特性一位（顶点段写内存、顶点段的软件变体、设备是否启用 `vertexPipelineStoresAndAtomics`、片元段写内存）。根签名换成一张 UAV 表（`u0`、space0、1 个描述符、可见性 ALL），覆盖 `gfx_ps_uav` 读写的 `u0`：

| 输入 | 核对 |
|---|---|
| 顶点段写内存、设备特性报真 | 建成；建成行含 `, uav vertex=1 sw-variant=1 fragment=0`；摘要的 `vertex_writes_memory` 与 `vertex_software_variant` 为真、`fragment_writes_memory` 为假 |
| 像素段写内存、设备特性报假 | 建成（像素段写内存不拒绝）；建成行含 `, uav vertex=0 sw-variant=0 fragment=1`；摘要的 `fragment_writes_memory` 为真 |
| 顶点段写内存、设备特性报假 | 回 `E_NOTIMPL`；原因写出管线状态地址、顶点哈希、`vertex_writes_memory=1`、`vertexPipelineStoresAndAtomics` 与报告值 `FALSE`；存活管线状态 0；假后端收到编译与销毁各一笔 |

三位的取值依据见[所有阶段的 UAV 的设计](../uav-all-stages/design.md)，字段见同一目录的 [reference.md](../uav-all-stages/reference.md)。

### 5. 编译失败

| 输入 | 核对 |
|---|---|
| 假后端让图形编译返回 `E_OUTOFMEMORY` | 创建回 `E_OUTOFMEMORY`；日志 `graphics compile failed:` 写出返回码，`return E_OUTOFMEMORY (0x8007000e)`；存活管线状态 0 |
| 返回 `E_FAIL` | 创建回 `E_FAIL`；日志 `return E_FAIL (0x80004005)`；计数 0 |
| 恢复成功路径 | 同一份参数建成，计数 1；失败的两次没有留下对象 |

### 6. 拒绝项

| 输入 | 核对 |
|---|---|
| 计算与顶点着色器都给（计算对象用语料的空计算着色器 `cs_empty`，种类 5）；两个都不给 | 回 `E_INVALIDARG`；原因串分别是 `are both set` 与 `neither hComputeShader nor hVertexShader is set` |
| `hGeometryShader` 非空（几何段已接入，见 6f）；`hDomainShader` 与 `hHullShader` 非空；`hMeshShader` 与 `hAmplificationShader` 非空（同时给出顶点着色器）；只有 `hAmplificationShader` | 几何句柄按 6f 建成或拒绝；外壳与域按两段成对判定；网格段与顶点段同用、只有放大段各回 `E_INVALIDARG`，原因串写出对应的句柄（网格管线的用例见 `d3d12_pipeline_gfx_test` 的 `case_mesh`） |
| `ViewInstanceCount=1` 而位置数组为空 | 回 `E_INVALIDARG`，原因串写 `ViewInstanceCount=1` 与 `the location array is NULL` |
| `LibraryReference.hLibrary` 非空 | 回 `E_NOTIMPL`，原因串写 `pipeline libraries are not implemented` |
| 补片拓扑而没有细分、几何段与流输出 | 回 `E_INVALIDARG`，原因串写 `needs a geometry shader or stream output`（有几何段或流输出时建成，见 `case_untessellated_patch`） |
| 带 CBV 的像素着色器 `gfx_ps_cbv` | 回 `E_INVALIDARG`；日志写 `no root parameter covers it`（空根签名没有覆盖该 CBV） |
| 渲染目标格式 `R1_UNORM`（66，不在格式表内）；深度格式 `0x7fffffff` | 回 `E_INVALIDARG`，原因串写 `is not a DXGI format this driver knows` |
| 采样数 2（假后端只报 1 与 4 采样）；采样数 3 | 回 `E_NOTIMPL`，原因串分别写 `SampleDesc.Count=2 is not supported for format 28` 与 `is not 1, 2, 4, 8 or 16` |
| `NumRenderTargets=9`；`IBStripCutValue=3`；`NodeMask=2`；`Flags=0x10` | 各回 `E_INVALIDARG`，原因串写出字段与原值 |
| 混合状态带库引用（`0x1234`、序号 7）；输入布局带库引用（`0x5678`、序号 2） | 两个对象都建成；管线状态回 `E_NOTIMPL`，原因串写出对象、库句柄与序号 |
| 输入布局、混合、光栅化、深度模板各用一个不是建成的对象 | 各回 `E_INVALIDARG`，原因串写对应对象 |
| 顶点着色器用另一个根签名建出 | 回 `E_INVALIDARG`，原因串写 `differs from the root signature the shaders were created with`；另有一行 `root signature differs`，写出管线状态、顶点与像素着色器三个根签名句柄 |
| 顶点句柄不是建成的对象；像素句柄装的是顶点对象 | 各回 `E_INVALIDARG`，原因串分别是 `is not a created shader object` 与 `needs kind 0` |

每一类拒绝都核对：大小入口返回 0、创建入口返回上表的码、原因串出现在日志里、存活管线状态不变、编译一次也没有调。原因串的键见 [reference.md](reference.md)。

### 6b. 空附件、深度格式与多重采样

| 输入 | 核对 |
|---|---|
| `RTVFormats={UNKNOWN, R8G8B8A8_UNORM}`，有像素着色器 | 建成；个数 2、`null_attachment_mask=0x1`；槽 0 的写掩码为 0；编译收到两个格式，槽 0 是 `UNKNOWN` |
| 没有像素着色器，`RTVFormats[0]=BC1_UNORM` | 建成；槽 0 当空附件，声明的格式记 `BC1_UNORM` |
| 没有像素着色器，`NumRenderTargets=1`、`RTVFormats[0]=28`（开发板实测） | 建成；声明的格式是 28，`render_target_formats[0]` 是 0，`null_attachment_mask=0x1`，编译收到 `UNKNOWN` |
| 有像素着色器，`RTVFormats[0]=D32_FLOAT` | 建成；槽 0 当空附件，日志写 `has no color format, it is treated as a null attachment` |
| 清掉后端的颜色附件位后，一个 `R8G8B8A8_UNORM` 渲染目标 | 建成；槽 0 当空附件，日志写 `is not supported as a render target` |
| `RTVFormats={R8G8B8A8_TYPELESS, B8G8R8X8_UNORM, R24G8_TYPELESS}`，`DSVFormat=R24G8_TYPELESS` | 建成；空附件掩码 0；编译收到同样三个格式；摘要的深度格式是 `R24G8_TYPELESS` |
| `DSVFormat=R32G32B32A32_FLOAT` | 建成；摘要的深度格式是 `UNKNOWN`，深度测试关；日志写 `is not bindable as a depth stencil target, it is treated as no depth stencil attachment` |
| 4 采样，`Quality` 取 0、`0xFFFFFFFF`、`0xFFFFFFFE` | 三次都建成；摘要与编译的采样数是 4，摘要的质量是原值 |

绘制时的格式比对在绘制模块的单测（mesa 的 `src/panfrost/d3d12/tests/d3d12_cmd_draw_test.c`，套件 `d3d12-draw`）里核对：

| 输入 | 核对 |
|---|---|
| 有像素着色器，声明 `R8G8B8A8_UNORM`（28），绑定 `B8G8R8A8_UNORM`（87） | 写一行格式不符，行内 `has format 87` 与 `declares format 28`；仍然绘制 |
| 没有像素着色器，声明 28，绑定 28（开发板实测） | 不写格式行；仍然绘制 |
| 没有像素着色器，声明 28，绑定 87，详细开关关闭 | 不写格式行；仍然绘制 |
| 同上，详细开关打开，同一管线状态绘制两次 | 只写一行详细说明（`has format 87`、`declares format 28`、`the formats are not compared`），不写格式不符行；两次都绘制 |

### 6c. 深度钳制与线光栅化结构

十组（填充、线方式、深度裁剪、拓扑）组合：实心三角形与点不挂线状态结构；线拓扑、线框三角形与未指定拓扑的线框挂；深度钳制每组都为真；`ALPHA_ANTIALIASED` 的三角形与线管线都建成。交给后端编译的 `wireframe` 一位：`FillMode=WIREFRAME`（2）为真，`SOLID`（3）与表外取值 0、4（翻译退回 FILL）为假。

### 6d. 内部设备的图形能力

| 输入 | 核对 |
|---|---|
| 去掉 `fillModeNonSolid`，线框三角形；再换成实心 | 线框回 `E_NOTIMPL`，日志写 `needs the fillModeNonSolid feature`；实心建成 |
| 去掉 `logicOp`，混合开逻辑运算 | 回 `E_NOTIMPL`，日志写 `needs the logicOp feature` |
| 去掉 `independentBlend`，独立混合两个附件取值不同 | 回 `E_NOTIMPL`，日志写 `needs the independentBlend feature` |
| 后端表的 `gfx_caps` 一项为空 | 回 `E_FAIL`，日志写 `has no graphics capabilities` 与 `gfx_caps entry missing`；没有调用编译；计数不变 |

### 6e. 顶点输入到 32 个槽与 32 个属性

| 输入 | 核对 |
|---|---|
| 32 个元素，槽 0～31 与寄存器 0～31 各一个，能力取假后端缺省（32 个绑定、32 个属性） | 翻成 32 条绑定与 32 条属性，绑定号即槽号 |
| 一个元素用槽 32 | 合法性规则拒绝，原因写 `elements[0].InputSlot=32 is not below 32` |
| 两元素布局放在槽 30 与 31，整条管线 | 建成；两条绑定号是 30 与 31 |

### 6f. 几何段

| 输入 | 核对 |
|---|---|
| 顶点、几何、像素三份着色器，几何段取 `gfx_gs_passthrough` 形状的语料 | 建成；建成行含 `gs=<32 位散列>`；假后端收到几何 SPIR-V 非空、入口名 `main`、几何句柄非空；摘要的 `has_geometry` 为真、几何程序版本与哈希、几何键的输入与输出各 3 项、`linked_geometry_inputs` 2、`unwritten_geometry_inputs` 0；`d3d12_pipeline_gfx_get_geometry_shader` 交出编译时的几何句柄；销毁时 `gfx_shader_destroy` 收到三段指针 |
| 假后端报图形能力的 `geometry_shader` 为假，同一组参数 | 返回 `E_NOTIMPL`；原因写出管线状态、`hGeometryShader=`、几何哈希、`geometryShader=FALSE in gfx_caps`；没有调用编译；计数不变 |
| 恢复能力，去掉几何句柄 | 建成；建成行写 `gs=none`；假后端收到的几何三项为空、几何句柄为空；摘要的 `has_geometry` 为假、几何键两表为空；几何查询返回空 |

### 7. 计算路径经同一入口

| 输入 | 核对 |
|---|---|
| `cs_empty` 计算着色器、空根签名、`SampleMask=0xffffffff`、`IBStripCutValue=0`、`NodeMask=1` | 建成；建成行含 `created: CS sm 6.0, hash`；没有图形编译调用，计算编译一次；摘要的程序版本 `0x00050060`、工作组 8×8×1、共享内存 1024；销毁后计数 0 |

## 真实输入的出处

- 第 2 条的参数逐字段取自开发板日志的 `pfnCalcPrivatePipelineStateSize` 与 `pfnCreatePipelineState` 一行，包括 `SampleMask=0x00000000`、拓扑类型 1（点）与三个状态对象非空。开发板上两个架构、两个适配器、请求核心级与普通级共四次调用的取值相同。
- 第 2 条的顶点着色器用同形语料：`gen-pso-dxil.ps1` 以 dxc 编出的 `vs_6_0` 程序，没有输入、只输出 `SV_Position`，程序头与签名形状与开发板上运行时交的那份相同。哈希取开发板日志的 `d4d971d33763af7a2354fa0e1614dc04`。
- 三种状态取 `CD3DX12_*_DESC(D3D12_DEFAULT)` 的取值：混合的八个附件源因子 2、目标因子 1、运算 1、逻辑运算 4、写掩码 `0xf`；深度开、写掩码 1、比较函数 2、模板掩码 `0xff`、正反面比较函数 8；光栅化 `FillMode=3`、`CullMode=3`、`DepthClipEnable=1`、线光栅化 0。
- 第 3 条的渲染目标、输入布局与像素着色器尚未在开发板上出现（开发板实测的内部图形管线没有渲染目标、没有输入布局、没有像素着色器）。格式与语义按 SDK 头构造，像素着色器由 dxc 编出；开发板上出现带渲染目标与输入布局的管线后，取值可照实回填。
- 第 4 条的像素系统值语料由 `tests/dxil/` 下的 HLSL 经 dxc 实编，五项摘要由假后端按编译结果注入；开发板上还没有带这些系统值的图形着色器被调到。
- 第 6 条带 CBV 的像素着色器同样按 SDK 头构造，用来核对空根签名下资源映射失败的拒绝。

## 对照 DDI

用例把三个入口赋给 DDI 的函数指针类型（`PFND3D12DDI_CALC_PRIVATE_PIPELINE_STATE_SIZE_0099`、`PFND3D12DDI_CREATE_PIPELINE_STATE_0099`、`PFND3D12DDI_DESTROY_PIPELINE_STATE`），赋值在编译期核对类型。枚举取值按 WDK 头使用：拓扑类型 0 到 4、条带切断值 0 到 2、标志位 0、`0x4`、`0x8`、`0x10`。建成行里光栅化一栏的 `fill` 与 `cull` 是 D3D 的原值（实心 3、剔背面 3），另在摘要里核对翻出的 Vulkan 剔除位 `D3D12_VK_CULL_MODE_BACK_BIT`。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。按 `ninja -t commands` 取原命令、末尾加 `/WX` 另编改动的单元：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_pipeline.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_pipeline_gfx.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_shader_panvk.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_device_panvk.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_pipeline_gfx_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_pipeline_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_fake_backend.c` | x64 | 退出码 0、`warning:` 0 行 |

带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录（`um` 与 `shared`）。缺了它报 `d3d12umddi.h file not found`，与警告无关。ARM64 的命令另把 `vcvarsall` 的架构换成 `x64_arm64`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-12 | —（未上板） | 图形管线状态接入共用入口：只有顶点着色器走图形路径，只有计算着色器仍走计算路径，两者都给或都不给回 `E_INVALIDARG`。开发板实测的内部图形管线参数（点拓扑、没有渲染目标与深度、`SampleMask=0`、没有输入布局）建成，两段编译由假后端替代；顶点加像素、一个 `R8G8B8A8_UNORM` 渲染目标与两元素输入布局的管线也建成。x64 单测 212 OK、0 fail、1 skip，`d3d12` 套件 63 条（新增 `D12-PSO-GPSO` 一条）。ARM64 的 `-D3d12` 档退出码 0，`rk3588gpu_umd12.dll` 19,759,616 字节，仍只导出 `OpenAdapter12`；改动的编译单元按原命令加 `/WX` 另编，x64 与 ARM64 共 11 次，退出码 0、`warning:` 0 行。`-device`、`-pso`、`-compute` 三组 WARP 探针的末行与改动前相同（`pass=1`、`pass=8`、`pass=8`，`fail=0`）。 |
| 2026-11-29 | —（未上板） | 摘要另存应用在 DDI 上声明的渲染目标格式，绘制时的格式比对与格式不符行改用它；没有像素着色器的管线状态不比对，声明与绑定不同时只在详细开关下写一行说明。x64 的 `d3d12-pso` 与 `d3d12-draw` 两个套件 10 OK、0 fail；`d3d12_pipeline_gfx.c` 与 `d3d12_cmd_draw.c` 在 x64 与 ARM64 上单文件编译 0 警告；ARM64 的 `rk3588gpu_umd12.dll` 链接退出码 0。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
