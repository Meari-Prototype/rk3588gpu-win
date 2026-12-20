# 网格与放大着色器的接口与参考

上级：[网格与放大着色器](README.md)。步骤与理由见 [design.md](design.md)。

本文件写三个 DDI 入口、管线状态与绘制的接口要点、五项能力位的取值与判定、后端表与内部入口、日志行的关键词，以及本模块依据的规范与本机路径。

## 设备核心表的三个入口

三个入口的声明在 mesa 的 `src/panfrost/d3d12/d3d12_shader.h`，实现在 `d3d12_shader.c`，装表在 `d3d12_pipeline_area.c`：

| 设备核心表项 | 下标 | 实现 | 接受的程序头种类 | 签名 |
|---|---|---|---|---|
| `pfnCreateAmplificationShader` | 118 | `d3d12_shader_create_amplification` | 放大 14 | `IOSignatures.Standard` 两组 |
| `pfnCreateMeshShader` | 119 | `d3d12_shader_create_mesh` | 网格 13 | `IOSignatures.Mesh` 两组 |
| `pfnCalcPrivateMeshShaderSize` | 120 | `d3d12_shader_calc_private_mesh_size` | 网格 13 | 同网格入口 |

- 参数结构是 `D3D12DDIARG_CREATE_SHADER_0026`，联合体里的 `IOSignatures.Mesh` 指向 `D3D12DDIARG_MESH_IO_SIGNATURES`：顶点输出签名与图元输出签名各一组，条目类型是 `D3D12DDIARG_SIGNATURE_ENTRY_0012` [SDK: um/d3d12umddi.h:5559-5572]。
- 签名条目只有系统值、寄存器、掩码、流、分量类型与精度六项，没有语义名 [SDK: um/d3d12umddi.h:2089-2098]。
- 网格段两组签名的行数合计不超过 32；单个寄存器号不超过 31；不占寄存器行的系统值不计 [参考: ext-src\DirectX-Specs\d3d\MeshShader.md:1134]。
- 放大段没有专用的大小入口，大小由 `pfnCalcPrivateShaderSize` 按标准范围计算。
- 入口种类与程序头种类不符时写原因并经 `pfnSetErrorCb` 报 `E_INVALIDARG`；`LibraryReference.hLibrary` 非空时写一行原因并忽略该引用。
- 私有内存的字节数按（代码、输入条数、输出条数、第三组条数）计算。网格范围的第三组是图元输出，其余范围是补丁常量组。

建成行：

```
pfnCreateMeshShader: shader <地址> created: kind13_6_5 (0x<程序版本>), <字节数> bytes, vertex out=<项数> primitive out=<项数>, hash <32 位十六进制>
pfnCreateAmplificationShader: shader <地址> created: kind14_6_5 (0x<程序版本>), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>
```

程序版本的文本按种类编号写（程序版本文本的对照表只到种类 5，网格与放大因此写成 `kind13_6_5` 与 `kind14_6_5`）。`hash` 是参数结构里的 `ShaderCodeHash`。

## 后端表与内部入口

`src/panfrost/d3d12/d3d12_device.h` 与 `d3d12_panvk_backend.h` 里与本模块有关的项：

| 项 | 签名要点 |
|---|---|
| `gfx_shader_compile` | 七份 SPIR-V 与入口名：顶点、任务、网格、外壳、域、几何、片元；两类管线互斥，缺席段传空 |
| `gfx_shader_destroy` | 七段句柄，按 PanVK 建出的次序收回（片元、几何、域、外壳、网格、任务、顶点），缺席段传空 |
| `cmd_bind_gfx_shaders` | 七段句柄绑进命令缓冲；顶点管线交五段，网格管线交任务、网格与片元三段 |
| `cmd_draw_mesh` | 三个组数，落 `vkCmdDrawMeshTasksEXT` |
| `cmd_draw_mesh_indirect` | 参数缓冲、偏移、条数、步长，落 `vkCmdDrawMeshTasksIndirectEXT` |
| `cmd_draw_mesh_indirect_count` | 另收计数缓冲与偏移，落 `vkCmdDrawMeshTasksIndirectCountEXT` |
| `cmd_draw_mesh_indirect_state` | 参数缓冲、步长、动作偏移、条数、计数缓冲与补丁表，PanVK 一侧按条调用 `vkCmdDrawMeshTasksIndirectEXT` |
| `query_pool_create` | 网格图元生成池用 `D3D12_QUERY_KIND_MESH_PRIMITIVES_GENERATED`（Vulkan 的 `VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT`，1000328000） |

内部入口：`panvk_d3d12_internal_gfx_shader_compile`（七段）、`panvk_d3d12_internal_cmd_bind_gfx_shaders`、`panvk_d3d12_internal_cmd_draw_mesh`、`panvk_d3d12_internal_cmd_draw_mesh_indirect`、`panvk_d3d12_internal_cmd_draw_mesh_indirect_count`、`panvk_d3d12_internal_cmd_draw_mesh_indirect_state`。

## 能力位的取值与判定

能力回答是查询类型 1006（`D3D12DDI_D3D12_OPTIONS_DATA_*`）与 1004（`D3D12DDI_SHADER_CAPS_*`）。适配器按 PanVK 报网格特性的同一判据判定，结果如下：

| 字段 | 结构版本 | 本驱动的取值 | 条件 |
|---|---|---|---|
| `MeshShaderTier` | `_0073` 起（92 字节处） | 10（`D3D12DDI_MESH_SHADER_TIER_1`）或 0 | 架构号 10、`RK_VK_GS` 与 `RK_VK_MESH` 都不为 `0`、报出的最高着色器模型不低于 6.5 时为 10；否则 0 |
| `MeshShaderSupportsFullRangeRenderTargetArrayIndex` | `_0081` 起 | 真或假 | 层级为 10 且 `maxMeshOutputLayers >= maxFramebufferLayers`（两个表值都是 256） |
| `MeshShaderPerPrimitiveShadingRateSupported` | `_0083` 起 | 假 | 不报可变速率着色 |
| `MSPrimitivesPipelineStatisticIncludesCulledPrimitives` | `_0086` 起 | 真或假 | 层级不为 0 时为真 |
| `DerivativesInMeshAndAmplificationShaders` | 1004 的 `_0082` 起 | 真或假 | 层级为 10、最高着色器模型不低于 6.6、PanVK 报 `meshAndTaskShaderDerivatives` 时为真 |

取值与判定依据：`MeshShaderTier` 的枚举只有 0 与 10 [SDK: um/d3d12umddi.h:9506-9510]；层级要 `meshShader` 与 `taskShader` 都为真，照参考实现的 `d3d12_device_determine_mesh_shader_tier` [参考: ext-src\vkd3d-proton\libs\vkd3d\device.c:9190]。全范围层号照参考实现按两个属性的比较 [参考: ext-src\vkd3d-proton\libs\vkd3d\device.c:9510]。网格图元统计含被剔除的图元：PanVK 的网格主段把整组的图元数加到报告，剔除在其后（照 RADV）。每图元着色速率恒假。

运行的核对：层级大于 0 而报出的着色器模型低于 6.5 时，运行时建设备失败（`0x887a0020`）；`DerivativesInMeshAndAmplificationShaders` 与 `WaveMMATier` 为真而低于 6.6 时同样失败。驱动在报 0 时各写一行原因；报 10 时摘要写 ` MeshShaderTier=10`。

只写结构装得下的字段：各项按 `DataSize` 分别判，`MeshShaderTier` 要装得下 `_0073`，其余三项各要装得下 `_0081`、`_0083`、`_0086`。

内部设备启用的四项特性：

| 特性 | 名单序号 | 启用条件 | 用途 |
|---|---|---|---|
| `meshShader` | 第 102 项 | 物理设备报 `VK_EXT_mesh_shader` 且报该特性 | 网格段的编译与网格绘制 |
| `taskShader` | 第 103 项 | 同上 | 放大段（任务段）的编译 |
| `meshShaderQueries` | 第 104 项 | 同上 | 任务与网格调用数的统计位、网格图元生成查询 |
| `multiviewMeshShader` | 第 105 项 | 同上，另要 `meshShader`、`multiview`、`shaderOutputViewportIndex` 与 `multiViewport` 都启用 | 带视图掩码的网格绘制（视图实例化） |

四项随 `VkPhysicalDeviceMeshShaderFeaturesEXT` 交，排在光线追踪五项之后；`VK_EXT_mesh_shader` 进设备扩展名单。

## 日志行的关键词

### 能力与内部设备

| 日志关键词 | 出现条件 |
|---|---|
| `pfnGetCaps: Type=1006 MeshShaderTier=10 (TIER_1): GPU id` | 层级报 10（第一次） |
| `pfnGetCaps: Type=1006 MeshShaderTier=0:` + `the adapter private info carries no GPU id` | 适配器私有信息里没有 GPU 号 |
| 同上 + `PanVK reports meshShader and taskShader on arch 10 only` | GPU 号换算出的架构号不是 10 |
| 同上 + `RK_VK_GS=0 turns off geometry shaders` | 几何着色器开关关闭 |
| 同上 + `RK_VK_MESH=0 turns off meshShader and taskShader in PanVK` | 网格开关关闭 |
| 同上 + `the reported shader model is below 6.5` | 着色器模型低于 6.5 |
| `pfnGetCaps: Type=1004 DerivativesInMeshAndAmplificationShaders=FALSE:` + `below shader model 6.6` | 导数一项为假且层级不为 0（6.6 门槛） |
| `panvk_d3d12: feature multiviewMeshShader is not enabled:` + `needs meshShader` | 内部设备收窄 `multiviewMeshShader`（写四个取值） |
| `panvk_d3d12: feature meshShaderQueries is not reported by the physical device` | 内部设备没有启用这一项 |

### 着色器与编译

| 日志关键词 | 出现条件 |
|---|---|
| `shader code: shader kind=` + `is not mesh (13)` | 网格入口收到非网格程序 |
| `shader code: shader kind=` + `pixel (0), vertex (1), geometry (2), compute (5) or amplification (14)` | 标准范围收到表外种类 |
| `shader code: the mesh signature uses` + `rows in total` | 两组签名合计超过 32 行 |
| `vertex output signature entry` + `has Register=` | 顶点组的寄存器号越界 |
| `primitive output signature entry` + `has Register=` | 图元组的寄存器号越界 |
| `graphics shader: stage kind=` + `is not built by this segment (pixel 0, vertex 1, geometry 2, hull 3, domain 4, mesh 13 and amplification 14)` | 图形翻译入口收到表外种类（原因串列出七种阶段） |
| `panvk_d3d12: shader compile rejected:` + `needs meshShader` | 码流声明 `MeshShadingEXT` 而内部设备没有启用对应特性 |

### 管线状态

| 日志关键词 | 出现条件 |
|---|---|
| `is set without hMeshShader, an amplification stage is only compiled together with a mesh stage` | 只有放大段（路由写这一句，图形检查另写一句同义的原因） |
| `set with hMeshShader=` + `a mesh pipeline takes a mesh stage, an optional amplification stage and an optional pixel stage` | 网格段与顶点、外壳、域或几何段同用 |
| `carries` + `stream output declaration(s), a mesh pipeline has no stream output stage` | 网格段与带流输出声明的句柄同用 |
| `a mesh pipeline state needs kind 13` | 网格句柄的种类不是 13 |
| `a mesh pipeline state needs kind 14 there` | 放大句柄的种类不是 14 |
| `graphics mesh ms=` + `as=` | 网格管线建成（建成行） |
| `mesh stage present (mesh shader hash` + `the shader cache is not used (the pipeline library stores these stages by entry)` | 网格管线不进运行时缓存、管线库按段换用（第一次） |
| `is drawn per view` + `a mesh pipeline is compiled once per view through the multiview path and cannot write a fixed layer` | 视图实例化计划选了逐视图展开 |
| `needs multiviewMeshShader, the internal device enables it only with meshShader` | 视图实例化缺多视图网格能力 |
| `compute pipeline state only:` + `hMeshShader=` | 计算与网格或放大同时给出，交计算路径拒绝 |

### 绘制与间接执行

| 日志关键词 | 出现条件 |
|---|---|
| `no created graphics pipeline state is set` + `the dispatch is skipped` | `DispatchMesh` 时没有建成的图形管线状态 |
| `has no mesh shader` + `DispatchMesh needs a mesh pipeline, the dispatch is skipped` | 管线状态不是网格管线 |
| `DispatchMesh group counts` + `are outside the limits: each count must be at most 65535 and the product must be at most 4194304` | 组数越界（写出三个数与乘积） |
| `this build has no mesh draw backend, the dispatch is not recorded` | 后端表缺 `cmd_draw_mesh` |
| `backend cmd_draw_mesh returned HRESULT` | 后端录制失败 |
| `a DISPATCH_MESH command signature needs a mesh pipeline, the indirect execution is skipped` | 间接执行时列表上的管线不是网格管线 |
| `this build has no indirect mesh draw backend, the indirect execution is not recorded` | 后端表缺网格的间接绘制项 |
| `backend cmd_draw_mesh_indirect` + `returned HRESULT` | 网格间接绘制失败（有计数缓冲时入口名带 `_count`） |
| `for command signatures that change list state` | 改状态的网格间接绘制缺后端项 |
| `panvk_d3d12: indirect mesh draw rejected:` | PanVK 一侧拒绝（参数为空、缓冲为空、条数大于 1 而没启用 `multiDrawIndirect`、偏移或步长不是 4 的倍数、步长小于 12） |
| `panvk_d3d12: indirect state mesh draw rejected:` | 改状态入口的参数检查失败 |

### 查询

| 日志关键词 | 出现条件 |
|---|---|
| `the mesh primitives query pool is not created` + `the internal device does not enable meshShaderQueries; statistics mask=` + `so ASInvocations, MSInvocations and MSPrimitives resolve as 0` | 网格图元池无法创建，统计池退回 11 位 |
| `backend begin mesh primitives query failed`、`backend end mesh primitives query failed` | 两个池的开始或结束失败 |
| `backend copy mesh primitives query results failed` | 网格图元池的解析复制失败 |
| `panvk_d3d12: query pool create rejected:` + `does not enable meshShaderQueries` | PanVK 一侧因缺特性拒绝建池 |

## 依据与参考

### DirectX 规范与 SDK 头

- `ext-src\DirectX-Specs\d3d\MeshShader.md`：索引缓冲与输入布局不得在管线状态里给出（第 109～110 行）；网格签名按语义名加索引对位、顶点与图元元素不共用一行、合计不超过 32 行（第 1115～1136 行）；`SV_CullPrimitive` 不占签名空间（第 1212 行）；`DispatchMesh` 每维小于 64k、三维之积不超过 2^22（第 691～699 行）；`ExecuteIndirect` 的网格参数（第 140～142、701～735 行）；`PIPELINE_STATISTICS1` 与网格图元（第 359～515 行）；`MeshShaderTier`（第 612～640 行）。
- WDK 头 `ext-src\wdk-arm64-10.0.28000.1839\extracted\c\Include\10.0.28000.0\um\d3d12umddi.h`：`D3D12DDIARG_MESH_IO_SIGNATURES`（第 2182～2210 行）；签名条目 `D3D12DDIARG_SIGNATURE_ENTRY_0012`（第 2089～2098 行）；`D3D12DDI_DISPATCH_MESH_ARGUMENTS`（第 2401～2406 行）；`D3D12DDI_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH`（第 2420 行）；`D3D12DDI_QUERY_DATA_PIPELINE_STATISTICS1`（第 2335～2351 行）；`D3D12DDI_MESH_SHADER_TIER`（第 9506～9510 行）；四个选项结构的字段（第 9545、10537～10566、10625～10656、10707～10739 行）；可见性 6、7（第 1342～1343 行）。
- API 头 `ext-src\ms-directx-headers\repo\include\directx\d3d12.h`：状态流子对象 `AS = 24`、`MS = 25`（第 2384～2385 行）；`MeshShaderTier` 在 OPTIONS7（第 2853 行）；`MeshShaderPipelineStatsSupported` 在 OPTIONS9（第 2881 行）；`MSPrimitivesPipelineStatisticIncludesCulledPrimitives` 在 OPTIONS12（第 2910 行）。

### 参考实现与翻译库

- vkd3d-proton `ext-src\vkd3d-proton\`：`libs/vkd3d/device.c` 的 `d3d12_device_determine_mesh_shader_tier`（第 9190 行）与全范围层号的判定（第 9510 行）；`libs/vkd3d/state.c` 的网格段阶段位与管线建法（第 2497～2514、2574～2575、2605～2625、5417～5466 行）；`libs/vkd3d/command.c` 的 `d3d12_command_list_DispatchMesh`（第 22068 行）与 `ExecuteIndirect` 的网格派发（第 18748～18769 行）；测试 `tests/d3d12_mesh_shader.c`（探针的 API 用法参照）。`PIPELINE_STATISTICS1` 未实现（`libs/vkd3d/resource.c` 只处理 `PIPELINE_STATISTICS`）。
- dxil-spirv `ext-src\dxil-spirv\`（与本地子项目同一提交）：`dxil_converter.cpp` 按 DXIL 的种类选执行模型（第 4259～4262 行）、`SV_CullPrimitive` 与 `PerPrimitiveEXT`（第 4711、5370～5375、5832 行）；`dxil_spirv_c.h` 的阶段枚举（放大 13、网格 14）。

### 本模块的代码与测试

- `src/panfrost/d3d12/d3d12_shader.c`、`d3d12_shader_dxil.c`、`d3d12_shader_link.c`、`d3d12_pipeline.c`、`d3d12_pipeline_gfx.c`、`d3d12_cmd_draw.c`、`d3d12_cmd_root.c`、`d3d12_cmd_indirect.c`、`d3d12_cmd_istat.c`、`d3d12_cmd_signature.c`、`d3d12_query_heap.c`、`d3d12_cmd_query.c`、`d3d12_caps.c`：见[设计](design.md)与[代码位置](README.md#代码位置)。
- `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c`、`panvk_d3d12_bind.c`、`panvk_d3d12_draw.c`、`panvk_d3d12_istat.c`、`panvk_d3d12_device.c`、`panvk_d3d12_cmd.c`：内部设备一侧七段编译中的任务与网格两段、阶段掩码、绘制与查询。
- `mesa/tests/d3d12probe/d3d12probe_mesh.h`：`-mesh` 的 12 项；`d3d12probe_mesh_dxil.h` 与 `hlsl/mesh_*.hlsl` 是它的 DXIL 容器与源。
