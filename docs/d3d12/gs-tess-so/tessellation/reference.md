# 外壳与域着色器的接口

上级：[外壳与域着色器](README.md)。步骤与理由见 [design.md](design.md)。

## 设备核心表的三个细分入口

三个入口的实现与顶点、像素、几何、计算共用同一份对象与校验，声明在 mesa 的 `src/panfrost/d3d12/d3d12_shader.h`，装表在 `d3d12_pipeline_area.c`：

| 设备核心表项 | 下标 | 实现 | 接受的程序头种类 |
|---|---|---|---|
| `pfnCalcPrivateTessellationShaderSize` | 22 | `d3d12_shader_calc_private_tessellation_size` | 外壳 3、域 4 |
| `pfnCreateHullShader` | 23 | `d3d12_shader_create_hull` | 外壳 3 |
| `pfnCreateDomainShader` | 24 | `d3d12_shader_create_domain` | 域 4 |

- 签名取参数结构联合体的 `IOSignatures.Tessellation`：输入、输出与补丁常量三组（`D3D12DDIARG_TESSELLATION_IO_SIGNATURES`）[SDK: um/d3d12umddi.h:2127-2169]。外壳的输入是控制点输入、输出是控制点输出、补丁常量是补丁常量输出；域的输入是控制点输入（外壳的输出）、输出是域输出、补丁常量是补丁常量输入。
- 私有内存的字节数由 `d3d12_shader_private_size_with_signatures` 按（代码、输入条数、输出条数、补丁常量条数）计算；条数上限 32，越界按组核对并拒绝。
- 入口种类与程序头种类不符时写原因并经 `pfnSetErrorCb` 回 `E_INVALIDARG`；`LibraryReference.hLibrary` 非空时写一行原因并忽略该引用。
- `pfnCalcPrivateShaderSize` 对外壳与域的程序写原因并返回 0（它们归 `pfnCalcPrivateTessellationShaderSize`）。

建成行（域的行把 `hs_6_0` 换成 `ds_6_0`）：

```
pfnCreateHullShader: shader <地址> created: hs_6_0 (0x<程序版本>), <字节数> bytes, in=<项数> out=<项数> patch=<项数>, hash <32 位十六进制>
```

程序版本写成 `hs_6_0`，括号里是程序头第 1 个双字；哈希是参数结构里的 `ShaderCodeHash`。DXBC 程序的建成行在程序版本后另有 ` bytecode=DXBC`。

## 图形翻译入口

`d3d12_shader_dxil_translate_gfx_caps_patch` 与 DXBC 的对应入口接受的程序头种类是像素（0）、顶点（1）、几何（2）、外壳（3）与域（4）；网格（13）与放大（14）由同一入口接受（归[网格与放大着色器](../../advanced/mesh-shaders/reference.md)），其余种类被拒绝，原因串原文：

```
graphics shader: stage kind=<种类> is not built by this segment (pixel 0, vertex 1, geometry 2, hull 3, domain 4, mesh 13 and amplification 14)
```

- 外壳段（3）翻完经 `patch_location_offset_out` 取出翻译库算好的补丁位置偏移。
- 域段（4）必须由调用方经 `patch_location_offset_in` 交入同一个值；交"未设"标记（`D3D12_SHADER_DXIL_PATCH_OFFSET_NONE`）时拒绝。
- 翻译结果带细分信息（`tess` 字段）：域、划分、输出拓扑与输出控制点数由 `d3d12_tess_info_from_spirv` 从译出的 SPIR-V 读，输入控制点数取翻译库的 `dxil_spv_converter_get_patch_vertex_count`。
- DXBC 域段的 `tess.input_control_points` 是翻译库的占位值 32，调用方按外壳段的输出控制点数覆盖后再判一致性（契约写在 `d3d12_shader_dxil.h`）。

系统值检查 `d3d12_shader_dxil_check_gfx_sysvals` 对输入、输出与补丁常量三组条目都查（补丁常量一组的方向随阶段：外壳是输出、域是输入）；细分因子、`SV_DomainLocation`、`SV_OutputControlPointID` 与 `SV_PrimitiveID` 都不在拒绝表里。

## 阶段链接

五段入口 `d3d12_shader_link_gfx_stages`（声明在 `d3d12_shader_link.h`），输入结构按顶点、外壳、域、几何、像素五段各给一份 `d3d12_shader_info`（外壳与域成对，几何与像素可空）。结果结构的细分字段：

| 字段 | 含义 |
|---|---|
| `hull`、`domain` | 外壳键与域键：阶段 3 与 4，各带控制点输入、控制点输出与补丁常量三张表 |
| `has_tessellation` | 是否有外壳与域段 |
| `patch_location_offset` | 外壳控制点输出签名里"寄存器 + 1"的最大值；没有控制点输出时为 0。与翻译库对外壳段取出的是同一个数 |
| `linked_hull_inputs`、`unwritten_hull_inputs` | 顶点输出对外壳控制点输入一侧的计数 |
| `linked_patch_inputs`、`unwritten_patch_inputs` | 外壳补丁常量输出对域补丁常量输入一侧的计数 |

细分因子是系统值，不进用户量的对位。拒绝条件与返回码沿用链接模块的同一张表：外壳与域只给了一段、种类不符、任一表的条目数超过 32，返回原因并由管线状态回 `E_INVALIDARG`。旧的带几何段入口 `d3d12_shader_link_gfx_with_geometry` 保留：它以空外壳与空域转交五段入口，没有外壳与域段时两份结果的键逐项相同。

## 后端表

`src/panfrost/d3d12/d3d12_panvk_backend.h` 里与本模块有关的项：

| 项 | 签名要点 |
|---|---|
| `gfx_shader_compile` | 顶点、外壳、域、几何、片元五份 SPIR-V 与入口名；外壳与域成对，缺席段传空；另收推常量、拓扑类型、渲染目标格式与个数、采样数、alpha 转覆盖、线框；交回五个段句柄与摘要 |
| `gfx_shader_destroy` | 五段句柄，按 PanVK 建出的次序收回（片元、几何、域、外壳、顶点），缺席段传空 |
| `cmd_bind_gfx_shaders` | 五段句柄绑进命令缓冲；顶点段必须非空，外壳、域、几何与片元可为空 |
| `cmd_set_patch_control_points` | 补丁控制点数（1 到 `maxTessellationPatchSize`，PanVK 报 32）；范围之外由 PanVK 一侧写原因拒绝 |
| `gfx_caps` | `tessellation_shader`、`max_tess_patch_size`、`max_tess_generation_level` 三项随启用表回答，未启用时后两项为 0 |

PanVK 一侧的编译入口 `panvk_d3d12_internal_gfx_shader_compile` 收同形的五段；外壳与域两段非空而内部设备未启用 `tessellationShader` 时在译成 NIR 之前返回 `VK_ERROR_FEATURE_NOT_PRESENT`，PanVK 的编译回调一次也不调。外壳段译成 NIR 之后输出控制点数为 0 时改按 1 编，写一行详细档日志：

```
panvk_d3d12: graphics shader compile: the hull stage entry_point "<名>" declares 0 output control points, compiling 1 (the control-point phase writes no output)
```

## 启用特性与扩展

| 项 | 名单序号 | 启用条件 | 用途 |
|---|---|---|---|
| `tessellationShader` | 第 79 项 | 物理设备报告即启用；报告与 `geometryShader` 同一开关（架构 10 且几何着色器开关打开） | 放行外壳与域两段的编译 |
| `extendedDynamicState2PatchControlPoints` | 第 80 项 | 还要求扩展 `VK_EXT_extended_dynamic_state2` 被物理设备报告，不报告时收成假并写一行 | 放行第十项动态状态（补丁控制点数） |
| `VK_EXT_extended_dynamic_state2` | 设备扩展 | 物理设备报告时进启用名单 | 上一项的载体 |

启用名单的总数是一百零六项（名单与交集的规则见[设备模式](../../backend/device-mode/design.md)）。内部设备的图形能力随启用表回答：`tessellation_shader` 取 `tessellationShader`，`max_tess_patch_size` 与 `max_tess_generation_level` 在启用时取物理设备的 `maxTessellationPatchSize`（32）与 `maxTessellationGenerationLevel`（64），未启用时为 0。

## 管线状态的建成行与拒绝行

建成行在几何段一段之后加外壳、域与细分三段（没有细分段时 `hs=none ds=none`）：

```
pfnCreatePipelineState: pipeline state <地址> created: graphics <顶点程序> …, gs=<散列 或 none>, hs=<散列 或 none> ds=<散列 或 none>, tess=<域>/<划分>/<输出拓扑>/<输入控制点>/<输出控制点>, position table …
```

`tess=` 段只在外壳与域段存在时写出，五个取值来自外壳段译出的细分信息；域与划分写 `tri`、`quad`、`isoline` 与 `integer`、`fractional_odd`、`fractional_even`，输出拓扑写 `point`、`line`、`triangle_cw`、`triangle_ccw`，未写时写 `unspecified`。

原因行原文（同一类只写第一次）：

| 日志行（原文） | 出现条件 |
|---|---|
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: exactly one of the hull and domain shaders is set (<两段句柄>), the presence of both a Hull Shader and a Domain Shader enables tessellation and a single stage is undefined, E_INVALIDARG (0x80070057) returned to the runtime; nothing is translated` | 只有外壳段或只有域段 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: hull and domain shaders are set but PrimitiveTopologyType=<值> is not patch (4), a tessellating pipeline state needs the patch topology type, E_INVALIDARG (0x80070057) returned to the runtime; nothing is translated` | 有两段而拓扑类型不是补丁 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: PrimitiveTopologyType=<值> (patch) without the hull and domain stages needs a geometry shader or stream output; an untessellated patch that reaches the rasterizer is undefined (D3D11.3 functional specification 11.8.1.3), E_INVALIDARG (0x80070057) returned to the runtime; nothing is translated` | 补丁类型没有两段，也没有几何段与流输出 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: geometry input primitive: PrimitiveTopologyType=<值>, the geometry shader (hash <散列>) takes <a patch of N control points 或 0 (not a patch)>; a patch topology type needs a geometry input patch and any other type needs a non-patch input, E_INVALIDARG (0x80070057) returned to the runtime; the translated stages are released` | 没有细分时几何段的输入是不是补丁与拓扑类型不符（翻译之后判） |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: hHullShader=<句柄> (hull shader hash <散列>) and hDomainShader=<句柄> are set but the internal device reports tessellationShader=FALSE in gfx_caps, E_NOTIMPL (0x80004001) returned to the runtime; nothing is translated` | 两段存在而内部设备未启用 `tessellationShader` |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: <字段>: hull domain=<域> partitioning=<划分> output=<拓扑> output control points=<数> input control points=<数>, domain domain=<域> input control points=<数>, geometry input primitive=<值>, hull hash <散列>, domain hash <散列>, E_INVALIDARG (0x80070057) returned to the runtime; the translated stages are released` | 翻译之后两段不一致或几何段输入不相容（字段名取判定的那项：`domain`、`control point count`、`output topology`、`geometry input primitive`） |
| `pfnCreatePipelineState: graphics pipeline state <地址>: tessellation stages present (hull shader hash <散列>, domain shader hash <散列>): the shader cache is not used (the pipeline library stores these stages by entry), the vertex, hull, domain, geometry and pixel stages are translated and compiled together` | 有外壳与域段，不查、不存运行时着色器缓存（第一次）；管线库按条目换用 |
| `pipeline library hit: stage composition <段组成>, topology type <拓扑类型>, stages vertex+hull+domain[+geometry][+pixel]` | 一条细分管线状态从库条目换用；链接块的派生字段写进摘要 |
| `panvk_d3d12: graphics shader compile rejected: the hull stage entry_point "<名>" and the domain stage entry_point "<名>" are given, device->vk.enabled_features.tessellationShader is 0 (the physical device reported tessellationShader=<0 或 1> and the internal device enabled it <yes 或 no>), PanVK is not called` | 同能力拒绝，PanVK 一侧在译成 NIR 之前 |

## 绘制的原因行

| 日志行（原文） | 出现条件 |
|---|---|
| `<入口>: command list <地址>: topology <原值> is a patch topology but pipeline state <地址> declares topology type <值>, the draw is skipped` | 补丁拓扑配非细分管线状态，或非补丁拓扑配细分管线状态（类型不符，类别标签写 `patch`、`point`、`line` 或 `triangle`） |
| `<入口>: command list <地址>: topology <原值> has <数> control points, the hull shader declares <数>; the draw uses the topology` | 补丁控制点数与外壳段声明的输入控制点数不同（第一次；绘制仍然执行） |
| `<入口>: command list <地址>: this build has no patch control points backend, the draw is not recorded` | 后端表缺 `cmd_set_patch_control_points` |
| `<入口>: command list <地址>: backend cmd_set_patch_control_points returned HRESULT 0x<码> (topology <原值>, control points <数>), the draw is not recorded` | 后端项失败 |

补丁拓扑本身不出现在"拓扑不绘制"一行的原因里；只有表外取值按那一行拒绝，带邻接的拓扑配细分管线状态按"拓扑类型不符"拒绝（原文见[绘制的接口](../../draw/draws/reference.md)）。

## 细分规则头的结果码

`d3d12_tess_rules.h` 的两个枚举。SPIR-V 读取的原因码（`d3d12_tess_info_from_spirv` 与 `d3d12_tess_geometry_input_from_spirv`）：

| 码 | 含义 |
|---|---|
| `D3D12_TESS_INFO_OK`（0） | 成功 |
| `D3D12_TESS_INFO_BAD_LENGTH` | 字节长度不是 4 的倍数，或不足 5 个字的头 |
| `D3D12_TESS_INFO_BAD_MAGIC` | 魔数不是 `0x07230203` |
| `D3D12_TESS_INFO_BAD_INSTRUCTION` | 指令字数为 0 或越过码流末尾 |
| `D3D12_TESS_INFO_NO_ENTRY` | 没有要找的执行模型的入口点 |
| `D3D12_TESS_INFO_MULTIPLE_ENTRIES` | 这样的入口点有两个以上 |
| `D3D12_TESS_INFO_CONFLICTING_MODE` | 同一类执行模式出现两个不同值 |

管线状态判定的结果码与返回码（`d3d12_tess_check_stages` 与 `d3d12_tess_check_compat`，结果带 `HRESULT` 与原因串用的字段名）：

| 码 | 含义 | hr |
|---|---|---|
| `D3D12_TESS_CHECK_OK`（0） | 成功 | `S_OK` |
| `D3D12_TESS_CHECK_UNPAIRED_STAGE` | 只有外壳段或只有域段 | `E_INVALIDARG` |
| `D3D12_TESS_CHECK_TOPOLOGY_NOT_PATCH` | 有两段而拓扑类型不是补丁 | `E_INVALIDARG` |
| `D3D12_TESS_CHECK_PATCH_WITHOUT_TESS` | 补丁类型没有两段，也没有几何段与流输出（`d3d12_tess_check_patch_consumer`） | `E_INVALIDARG` |
| `D3D12_TESS_CHECK_GEOMETRY_PATCH_MISMATCH` | 没有细分时几何段以补丁为输入与拓扑类型是补丁不同时成立（`d3d12_tess_check_geometry_patch`） | `E_INVALIDARG` |
| `D3D12_TESS_CHECK_DOMAIN_MISMATCH` | 外壳段与域段的域不同 | `E_INVALIDARG` |
| `D3D12_TESS_CHECK_CONTROL_POINTS_MISMATCH` | 输出与输入控制点数不同 | `E_INVALIDARG` |
| `D3D12_TESS_CHECK_OUTPUT_TOPOLOGY_MISMATCH` | 输出拓扑与域不相容 | `E_INVALIDARG` |
| `D3D12_TESS_CHECK_GEOMETRY_INPUT_MISMATCH` | 几何段输入图元与细分输出不相容 | `E_INVALIDARG` |
