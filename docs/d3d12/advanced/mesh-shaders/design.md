# 网格与放大着色器的设计

上级：[网格与放大着色器](README.md)。接口、能力取值与日志行见 [reference.md](reference.md)。

Mali-G610 没有网格着色硬件。PanVK 把网格着色器编成两段执行：主段在计算上运行并写 poly heap，光栅段由驱动生成的硬件顶点着色器按压缩后的顶点号取输出；放大段另编成一个计算段（原理见[网格着色模拟的设计](../../../vulkan/gs-tess-so/mesh/design.md)）。D3D12 前端负责把 D3D 的入口、管线状态、绘制、间接执行、查询与能力位映射到这套模拟上，全部经内部设备（`panvk_d3d12_*`）前进，不直接调用 Vulkan。

## 入口与签名

设备核心表三个入口的实现与顶点、像素、几何、计算、外壳、域共用同一份对象与校验（`d3d12_shader.c` 的 `shader_create` 与 `shader_read_code`），装表在 `d3d12_pipeline_area.c`：

| 入口 | 下标 | 接受的范围 | 签名 |
|---|---|---|---|
| `pfnCreateMeshShader` | 119 | 网格：只接受程序头种类 13 | `IOSignatures.Mesh`：顶点输出与图元输出两组 [SDK: um/d3d12umddi.h:2182-2210] |
| `pfnCreateAmplificationShader` | 118 | 放大：只接受种类 14 | `IOSignatures.Standard`：输入与输出两组 |
| `pfnCalcPrivateMeshShaderSize` | 120 | 网格：接受种类 13 并核对两组签名的行数 | 同网格入口 |

放大段没有专用的大小入口：设备核心表只有 `pfnCalcPrivateMeshShaderSize` 一个新增的大小入口，放大段的大小因此由 `pfnCalcPrivateShaderSize` 按标准范围计算（`shader_scope_accepts` 的标准范围收像素、顶点、几何、计算与放大）。这是 DDI 表的形状决定的，不是选择。

网格段的两组签名各有条目上限，且合计不超过 32 行 [参考: ext-src\DirectX-Specs\d3d\MeshShader.md:1134]。行数按寄存器号去重计算：同一寄存器上的几个元素占一行；`Register` 为全 1 的系统值（例如 `SV_CullPrimitive`，dxc 的签名把它记作 special）不占行，跳过不计 [参考: ext-src\DirectX-Specs\d3d\MeshShader.md:1212]。顶点组与图元组的寄存器号各自从 0 起编，因此两组可以各用到 0～3 而不超限。超出时入口在 `pfnSetErrorCb` 上报 `E_INVALIDARG`，原因串写出组名、第几项、寄存器号与上限。

网格段的对象把顶点输出签名记在输出组、图元输出签名记在图元组（对象里同一块存储的另一组，`primitive_count`）。放大段按普通对象记输入与输出两组。

## 阶段映射

程序头的种类与翻译库的阶段枚举各有一套编号，方向相反：

| 阶段 | DXIL 程序头 | 翻译库 `dxil_spv_shader_stage` | 内部设备的阶段位 |
|---|---|---|---|
| 网格 | 13 | `DXIL_SPV_STAGE_MESH`（14） | `VK_SHADER_STAGE_MESH_BIT_EXT`（0x80） |
| 放大 | 14 | `DXIL_SPV_STAGE_AMPLIFICATION`（13） | `VK_SHADER_STAGE_TASK_BIT_EXT`（0x40） |

两套编号只在 `d3d12_shader_dxil.c` 的 `kind_to_stage` 交叉一次，其余各处一律用名字或 `MESA_SHADER_*`、Vulkan 阶段位。翻译库按 DXIL 模块里的种类选执行模型（网格译成 `MeshEXT`、放大译成 `TaskEXT`），传进去的阶段只用于资源重映射；映射写错时资源映射会落到错的阶段，因此这一处同时由单测对两个方向各断言一次。

图形翻译入口的关卡收像素、顶点、几何、外壳、域、网格与放大七种阶段；DXBC 与 DXIL 共用这一处关卡，网格与放大只出现在 DXIL 程序里（着色器模型 6.5 起）。

翻译之前，`panvk_d3d12_spirv_caps_supported` 按码流的 `MeshShadingEXT` 能力与内部设备启用的特性核对：网格段要 `meshShader`，任务段（放大段）另要 `taskShader`。没有启用时在译成 NIR 之前返回 `VK_ERROR_FEATURE_NOT_PRESENT`，原因串写出两个特性在内部设备上的启用值。

## 内部编译、阶段掩码与链接

后端表的图形编译、销毁与绑定三项收七段：顶点、任务、网格、外壳、域、几何、片元。顶点管线交五段、任务与网格两项为空；网格管线交任务（可空）、网格与片元三段，顶点、外壳、域、几何为空。缺席的阶段传空指针，编译交回的对应句柄也为空。

PanVK 一侧（`panvk_d3d12_internal_gfx_shader_compile`）把给出的各段按 Vulkan 的阶段次序排（顶点、外壳、域、几何、任务、网格、片元）；网格管线给出的三段是任务、网格与片元，次序成立。每段带连接位，`next_stage_mask` 指向实际给出的下一段；没有任务段时网格主段带 `VK_SHADER_CREATE_NO_TASK_SHADER_BIT_EXT`，PanVK 按这一位选择网格主段的编法。

两处阶段掩码只在网格管线上改变：

- 描述符集与推送常量的阶段掩码由 `ALL_GRAPHICS`（`0x1f`）改为 `ALL_GRAPHICS | 任务 | 网格`（`0xdf`）。五个图形阶段加任务一位的 `0x5f`、只含任务或网格一位的 `0x40`、`0x80` 都没有对应的绑定点，内部绑定入口一律拒绝。
- 根参数上传改用 `d3d12_root_apply_graphics_mesh`（`0xdf`）；顶点管线仍用 `d3d12_root_apply_graphics`（`0x1f`）。根签名的可见性 6（放大）与 7（网格）在根签名校验里已经接受，两段因此读到与顶点、像素相同的描述符集与推常量。

像素段与网格段按寄存器号与掩码对位。网格段的图元输出组与顶点输出组先对像素段的输入：对上图元组的项记进 `primitive_inputs` 位图，编译入口在像素段 NIR 上把它们标成 `per_primitive`（`panvk_d3d12_gfx_mark_primitive_inputs`）；`SV_PrimitiveID` 同样按图元取值，也记进位图。对上顶点组的项是普通输入。对不上的项按 D3D 规则值未定义，驱动不填，写一次原因。

对位用寄存器号与掩码，不用语义名：`D3D12DDIARG_SIGNATURE_ENTRY_0012` 只有系统值、寄存器、掩码、流、分量类型与精度六项，没有语义名字段 [SDK: um/d3d12umddi.h:2089-2098]，前端无法获得语义名。翻译库也没有装阶段输入输出回调，位置号与分量号由 DXIL 元数据的起始行与起始列决定，与按寄存器号计算的位置号与分量号一致，两侧都不经语义名。

限制：两个输出组的寄存器号各自从 0 起编，两组可能在同一寄存器上放不同的语义。对位先查图元组、再查顶点组；像素段读的是顶点组的语义而图元组恰有同号不同语义的一项时，这一项会被误标成每图元。现有网格语料的两组用到不同寄存器，不触发。

## 管线状态

### 路由

两个入口（`pfnCalcPrivatePipelineStateSize`、`pfnCreatePipelineState`）共用同一份分路：有计算着色器走计算路径，有顶点或网格着色器走图形路径。

| 给出的段 | 路径与结果 |
|---|---|
| 计算与顶点都有 | 拒绝，`E_INVALIDARG`，原因写出两个句柄 |
| 计算与网格或放大都有 | 交计算路径的检查拒绝，`E_NOTIMPL`，原因写出各句柄 |
| 只有放大段 | 拒绝，`E_INVALIDARG`：放大段只与网格段一起编译 |
| 有网格段 | 图形路径 |
| 无计算、无顶点、无网格 | 拒绝，`E_INVALIDARG`，原因列出全部句柄 |

网格管线没有顶点段，因此"有网格段"与"有顶点段"一样进图形路径。

### 拒绝的五类组合

图形路径在取各段状态之前判网格与放大两段的组合。每一类都写对象、字段与取值：

| 次序 | 条件 | 返回 |
|---|---|---|
| 1 | 有放大段而没有网格段 | `E_INVALIDARG` |
| 2 | 有网格段，而顶点、几何或域句柄携带流输出声明 | `E_INVALIDARG`，原因写句柄与声明条数 |
| 3 | 有网格段，同时有顶点、外壳、域或几何段之一 | `E_INVALIDARG`，原因列出全部句柄 |
| 4 | 网格句柄不是建成的对象，或程序头种类不是 13 | `E_INVALIDARG` |
| 5 | 放大句柄不是建成的对象，或种类不是 14 | `E_INVALIDARG` |

第 2 类里流输出声明只能挂在顶点、几何、域三个句柄上，这三个句柄在有网格段时本来就被第 3 类拒绝。先查流输出声明，是为了在日志里直接看出原因（流输出不得与网格段同用）。

### 不读输入布局、条带切断与拓扑类型

网格管线不读三项：

- 输入布局：有句柄也不校验、不复制，编译时顶点输入表为空。
- `IBStripCutValue`：不判取值。
- `PrimitiveTopologyType`：不判点、线、三角之分，也不拒表外取值。拓扑由网格段的输出决定，网格绘制不绑索引缓冲。

输入布局的理由：规范明文规定索引缓冲与输入布局不得在管线状态里给出，网格管线没有输入装配 [参考: ext-src\DirectX-Specs\d3d\MeshShader.md:109-110]。条带切断与拓扑类型的理由：规范对这两项没有规定；拓扑由网格段的输出决定，网格绘制不绑索引缓冲，按"网格管线不读"处理 [推断]。

编译时拓扑类型交给内部设备的是 0（`UNDEFINED`），其余管线传原值（细分管线传补丁）。

没有像素段的网格管线仍然建成：网格段与放大段仍然编译，片元段为空。

### 视图实例化

网格管线的视图实例化只走多视图（`view_mask`）路径，不走逐视图展开：

- 逐视图展开给每份编译交一个非 0 的层号，而内部编译入口按 `state->layer != 0` 拒绝网格段（网格段没有固定的层号写）。计划选到逐视图时返回 `E_INVALIDARG`，原因写出视图数、层掩码与逐视图的原因。
- 多视图路径要求内部设备启用 `multiviewMeshShader`。前端取不到这一位，按 PanVK 启用它的同一组条件判：`meshShader`（有网格段即需要）、`multiview`、`shaderOutputViewportIndex` 与 `multiViewport` 都启用 [推断]。网格管线能编译本身就说明 `meshShader` 已启用。任一项不满足时返回 `E_INVALIDARG`，原因写出四个取值。
- 设备缺 `multiview`、`shaderOutputLayer` 或 `ViewportIndex` 能力时，共享的计划函数 `d3d12_vinst_plan_make` 先返回 `E_NOTIMPL`。网格管线同样落到这一处，实际返回码是 `E_NOTIMPL` 而不是上一条的 `E_INVALIDARG`；改这一处要动全部管线的公共规则，因此保留。

### 不进运行时着色器缓存，管线库按段存与换用

带网格段的管线状态不进运行时的着色器缓存，管线库按段存并按条目换用：

- 运行时缓存的键与值按一段一份存，网格、放大与像素三段在同一次链接编译里编出，没有可换用的段；缓存规则头不认识网格段，因此 `d3d12_cache_pso_stages_cacheable` 之外单独把网格管线关掉。
- 编译设备对网格管线交出 0 个阶段的键、`stages_cacheable` 为假，编译器插件不为它存段条目。
- 管线库的条目按网格系阶段表存放大（14，可缺）、网格（13）与像素（0）各段，键只在第 0 份记录；链接块的拓扑类型写 0。建管线状态时按段组成、阶段表、各段的键与变体数比对，相符就换用各段、不翻译不编译；视图实例化另按份存（段组成 `0x28` 的命中行在阶段名之后带 ` with <N> variant(s)`）。
- 第一次遇到时写一行原因（管线地址、网格与放大段的程序散列），写明运行时着色器缓存不收、管线库按段存。

### 对象、建成行与销毁

对象记两段句柄与摘要：网格与放大段的程序版本、散列、两段变体句柄；摘要里的 `has_mesh` 供绘制与间接执行判断。网格管线没有顶点段，顶点两项为 0，几何、外壳与域三项也为 0，像素两项仍然写入。

建成行以 `graphics mesh` 开头，先写网格段与放大段（没有放大段写 `none`），其余各段与顶点管线同一写法：

```
pfnCreatePipelineState: pipeline state <地址> created: graphics mesh ms=<程序> (0x<版本>) <字节数> bytes, as=<程序 或 none>, <像素程序 或 no pixel shader>, gs=none, hs=none ds=none, ...
```

销毁把各段成对交回后端，后端按片元、几何、域、外壳、网格、任务、顶点的次序收回，缺席段传空。

## 绘制

`DispatchMesh(x, y, z)` 是命令列表 3D 表下标 67，按以下次序处理：

1. 没有设置管线状态、不是建成的图形管线状态，或不是网格管线：写原因丢弃，同一原因在进程内只写第一次。
2. 任一维为 0：合法的空绘制，什么也不录（只写详细档一行）。
3. 任一维超过 65535，或三维之积超过 2^22（4194304）：写原因丢弃，原因写出三个数与乘积。取值见 `d3d12probe -mesh` 的组数用例，上限出自 `MeshShader.md` 第 691～699 行。
4. 其余：开谓词区间，做绘制准备，录一次网格绘制，关谓词区间。

组数上限出自 `MeshShader.md`：每维小于 64k、三维之积不超过 2^22（`DispatchMesh` 一节）[参考: ext-src\DirectX-Specs\d3d\MeshShader.md:691-699]。放大段内部的 `DispatchMesh` 受同样限制，由 PanVK 一侧按自己的路径处理；本驱动不在 D3D12 一侧预判放大段内部的组数。

绘制准备与其余绘制共用 `d3d12_cmd_draw_prepare`，网格管线跳过输入装配：

- 跳过：拓扑与条带切断（含补丁控制点数）、顶点缓冲绑定与未绑定槽的格式替换、索引缓冲绑定。
- 照做：根签名摘要核对、描述符集与推送常量（网格掩码 `0xdf`）、渲染目标与视口、深度模板与混合、谓词、视图实例化、七段着色器绑定。

七段绑定一次交全：网格管线交任务、网格与片元（任务与片元可空），顶点、外壳、域、几何传空。绘制准备的绘制状态按需分配：网格管线不读拓扑，不会因"没有拓扑"把空状态挡在前面。

网格绘制经后端表的 `cmd_draw_mesh` 落到 `panvk_d3d12_internal_cmd_draw_mesh`，后者原样调用 `vkCmdDrawMeshTasksEXT`，组数上限由前端核对。

## 间接执行

`ExecuteIndirect` 的 `DISPATCH_MESH` 在 `d3d12_indirect_rules.h` 里归动作参数（一条命令的最后一项），并按图形签名分类：

- 尺寸：`D3D12DDI_DISPATCH_MESH_ARGUMENTS` 为三个 32 位组数，12 字节，与 `VkDrawMeshTasksIndirectCommandEXT` 相同 [SDK: um/d3d12umddi.h:2401-2406]。
- 签名种类：只有 `DISPATCH` 与 `DISPATCH_RAYS` 走计算签名；`DISPATCH_MESH` 走图形签名（`d3d12_cmd_signature.c` 一处按动作类型推种类）。
- 校验：签名不得带顶点或索引缓冲项（网格管线没有输入装配）；带索引缓冲的签名只能是 `DRAW_INDEXED`；光线追踪派发建立时拒绝，网格派发收下。
- 无状态的签名（只含动作参数）：`indirect_draw_record` 一支录制，有计数缓冲时走 `cmd_draw_mesh_indirect_count`（`vkCmdDrawMeshTasksIndirectCountEXT`），否则走 `cmd_draw_mesh_indirect`（`vkCmdDrawMeshTasksIndirectEXT`），步长取签名的 `ByteStride`。录制之前核对列表上的管线状态是网格管线（与 `DispatchMesh` 同一判定）。
- 改列表状态的签名（根常量、根视图、递增常量）：复用图形补丁表在内部逐条展开，后端换成 `cmd_draw_mesh_indirect_state`，PanVK 一侧按条调用 `CmdDrawMeshTasksIndirectEXT(…, 1, 0)`，每条命令的根参数写进它自己的块。补丁表只含根参数（网格管线没有顶点与索引缓冲），执行之后只把推常量置脏。

改状态的路径在 CPU 上不判断组数，也不逐条调用 `DispatchMesh`：组数在参数缓冲里、由 GPU 读取，CPU 读不到。这与既有的 `DRAW`、`DRAW_INDEXED` 改状态路径一致。代价：组数越界时不在录制期拒绝，由 GPU 按参数值执行。

## 管线统计

`PIPELINE_STATISTICS1` 的结果是 14 个 `UINT64`（112 字节），前 11 个与 `PIPELINE_STATISTICS` 相同 [SDK: um/d3d12umddi.h:2335-2351]：

| 字段 | 偏移 | 来源 |
|---|---|---|
| 前 11 项 | 0～80 | 统计池的 11 位 |
| `ASInvocations` | 88 | 统计池的位 11（任务段调用数） |
| `MSInvocations` | 96 | 统计池的位 12（网格段调用数） |
| `MSPrimitives` | 104 | 网格图元生成查询池 |

这类堆建两个内部查询池，槽数相同：

- 管线统计池：前 11 位，内部设备启用 `meshShaderQueries` 且网格图元池建成时扩到 13 位（`0x1fff`）。
- 网格图元生成池：`VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT`。Vulkan 的管线统计没有"网格图元"一位，网格图元生成是独立的查询类型，另建池是唯一的选择。

建堆次序：先建网格图元池；建成时统计池用 13 位，无法创建时统计池退回 11 位，写一次原因并写明三项按 0 解析。池无法创建时不拒绝建堆：`PIPELINE_STATISTICS1` 的其余字段仍有值。`PIPELINE_STATISTICS` 的堆与解析逐字未变。

开始与结束对两个池各录一次。解析时先按一项结果的字节数（112）把目的区间填 0 并插屏障，再从统计池按同一步长复制（13 位时每项写 104 字节，正好落到 `ASInvocations` 与 `MSInvocations`），最后从网格图元池按同一步长、目的偏移加 104 复制 8 字节。三项里没有来源的项留着填充的 0。

内部设备一侧补上了 `meshShaderQueries` 的检查遗漏：统计池的两位与网格图元池的建立都要这一特性，没有启用时按 Vulkan 的 VUID 拒绝建池并写原因。

## 能力

能力回答在适配器上，回答时不一定建过设备，因此取不到内部设备的启用特性；按 PanVK 报网格特性的同一判据得出结果（`d3d12_caps_rules.h` 的 `d3d12_caps_mesh_for_adapter`）：

| 能力位 | 取值 | 条件 |
|---|---|---|
| `MeshShaderTier`（`_0073` 起） | 10（`TIER_1`） | GPU 号换算出的架构号是 10，几何着色器开关与网格开关都打开，报出的最高着色器模型不低于 6.5 |
| `MeshShaderSupportsFullRangeRenderTargetArrayIndex`（`_0081` 起） | 真 | 层级为 10，且 PanVK 的 `maxMeshOutputLayers` 不小于 `maxFramebufferLayers`（两个表值都是 256） |
| `MSPrimitivesPipelineStatisticIncludesCulledPrimitives`（`_0086` 起） | 真 | 层级不为 0 |
| `MeshShaderPerPrimitiveShadingRateSupported`（`_0083` 起） | 假 | 不报可变速率着色 |
| `DerivativesInMeshAndAmplificationShaders`（1004 的 `_0082` 起） | 真 | 层级为 10，报出的最高着色器模型不低于 6.6，且 PanVK 报 `meshAndTaskShaderDerivatives` |

判定次序与理由：

1. 没有硬件事实（适配器私有信息里没有 GPU 号）、架构不是 10、几何着色器开关关闭或网格开关关闭时，PanVK 不报网格特性，层级为 0，其余三项为假；原因行按这四种依据各写一句。
2. 层级要 `meshShader` 与 `taskShader` 都为真：D3D12 的网格层级 1 包含放大段，缺任务段不能报（照参考实现 `d3d12_device_determine_mesh_shader_tier`）。
3. 报出的最高着色器模型低于 6.5 时层级为 0。运行时建设备时核对"支持网格着色器 1.0 的驱动必须报着色器模型 6.5"，低于 6.5 而报层级 1 会让建设备失败。
4. 导数的 6.6 门槛同样出自运行时的核对（网格导数与波矩阵乘要求 6.6）。`meshAndTaskShaderDerivatives` 是 PanVK 按网格开关报出的物理设备属性（`panvk_vX_physical_device.c` 按 `has_mesh` 填写），内部设备没有这一项；适配器按同一网格开关判定这一项。
5. 每图元着色速率恒假：本驱动不报可变速率着色，网格段不能按图元改着色速率。

只写结构里有的字段：`MeshShaderTier` 在 `DataSize` 装得下 `_0073` 版（与 `SamplerFeedbackTier` 同版）时才写，其余三项各按 `_0081`、`_0083`、`_0086` 版的 `DataSize` 写。层级为 0 时写原因；摘要另写 ` MeshShaderTier=<0 或 10>`。

内部设备启用四项网格特性：`meshShader`、`taskShader`、`meshShaderQueries`、`multiviewMeshShader`，随 `VkPhysicalDeviceMeshShaderFeaturesEXT` 交，只在物理设备报 `VK_EXT_mesh_shader` 时启用。`multiviewMeshShader` 另要 `meshShader`、`multiview`、`shaderOutputViewportIndex` 与 `multiViewport` 都启用，否则收成假并写一行原因。

## 与参考实现不同的做法

| 做法 | 理由 |
|---|---|
| 网格段与像素段按寄存器号与掩码对位，不用语义名 | DDI 签名条目没有语义名字段，前端无法获得语义名；翻译库也没有装阶段输入输出回调，位置号与分量号由 DXIL 元数据决定，与寄存器号对位同源。被否决的做法：维护跨阶段语义表或在翻译层加 remapper，属着色器编译模块且超出本模块范围。限制见"内部编译、阶段掩码与链接" |
| 带网格段的管线不进运行时缓存，管线库按段存与换用 | 运行时缓存的键与条目是顶点、像素两段成对换用，网格管线是三段（网格、放大、像素）一起链接编出的，没有可换用的段；管线库另存链接块与网格系阶段表，命中时不编译。被否决的做法：本模块单独给网格管线补运行时缓存键，属缓存模块的一张单 |
| 改状态的网格间接绘制在 CPU 上不判组数，按条交给 GPU 读取 | 组数在参数缓冲里，CPU 读不到；D3D12 的参数缓冲由 GPU 读。与既有 `DRAW`、`DRAW_INDEXED` 改状态路径一致。被否决的做法：CPU 逐条读组数后调用 `DispatchMesh`，参数缓冲不可读时无法执行 |
| 视图实例化只走多视图路径 | 逐视图展开给每份编译交非 0 的层号，内部编译入口拒绝网格段的非 0 层号。多视图路径由 PanVK 的 `multiviewMeshShader` 完成逐视图重放 |
| `PIPELINE_STATISTICS1` 另建网格图元生成池 | Vulkan 的管线统计没有"网格图元"一位，网格图元生成是独立的查询类型；参考实现 vkd3d-proton 没有实现 `PIPELINE_STATISTICS1`，无参考。被否决的做法：把网格图元计入统计池的某一位，位的语义对不上 |
| 能力回答按 PanVK 报网格特性的判据在适配器上得出 | 能力回答在适配器上，回答时不一定建过设备，取不到内部设备的启用特性。判据与 PanVK 的 `panvk_mesh_shader_enabled` 相同，内部设备按交集启用，两边结果一致 |
| 放大段的大小由 `pfnCalcPrivateShaderSize` 按标准范围算 | DDI 表没有放大段专用的大小入口；放大段的签名就是标准范围的两组 |
| 网格签名的顶点组与图元组合计不超过 32 行 | `MeshShader.md` 的连接规则：顶点元素在前、图元元素从下一行开始，合计不超过 32 行。行数按寄存器号去重，不占寄存器的系统值不计 |
| 网格绘制准备跳过三项输入状态，其余照做 | 网格管线没有输入装配，输入布局、条带切断与拓扑类型不参与；根参数、描述符、渲染目标、视口、谓词与视图实例化与顶点管线相同 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 网格段只收种类 13，放大段只收种类 14 | 两种程序各有自己的签名形状与执行模型，混收会让签名取错组 | 一个入口按程序头种类分派 | DDI 表的三个入口与 `IOSignatures.Mesh` |
| 阶段编号只在 `kind_to_stage` 交叉 | 两套编号方向相反，同一文件里只保留一处换算，其余用名字 | 各处按数值比较 | DXIL 种类表与翻译库的阶段枚举 |
| 网格管线的根参数与描述符集掩码用 `0xdf` | 放大与网格两段要读到同样的根参数；`0x1f` 不带这两位 | 两段各绑一次描述符集 | 根签名可见性 6、7 与 Vulkan 的阶段位 |
| 直接绘制的组数上限在录制期核对 | 规范规定越界是无效调用，录制期丢弃可避免把非法组数交给 GPU | 交给 GPU 判 | `MeshShader.md` 的 `DispatchMesh` 一节 |
| `DISPATCH_MESH` 归图形签名 | 它执行网格管线、用图形根签名、走绘制一支；归计算签名会要求计算根签名与计算管线 | 归派发类（计算签名） | 规范与参考实现的签名大小、分类 |
| 统计池先建网格图元池，无法创建时退回 11 位 | 三项里两项在统计池、一项在独立池；网格图元池无法创建时其余两项仍可由统计池给出 | 网格图元池无法创建时拒绝建堆 | Vulkan 的查询类型与 `meshShaderQueries` 的要求 |
| `MeshShaderTier` 要 `meshShader` 与 `taskShader` 都为真 | D3D12 的网格层级 1 包含放大段；缺任务段时应用用不了放大，层级不能报 1 | 只看 `meshShader` | 参考实现的 `d3d12_device_determine_mesh_shader_tier` |
| 全范围层号与含剔除图元随层级为真 | 两个表值都是 256，网格段能写出的层号与帧缓冲相同；网格图元计数在剔除之前累加，含被剔除的图元 | 逐项另查设备属性 | PanVK 的属性表与网格图元查询的累加位置 |
