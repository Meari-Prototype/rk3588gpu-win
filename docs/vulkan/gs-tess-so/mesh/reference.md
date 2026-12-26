# 网格着色模拟的接口与参考

本文件写网格着色模拟的开关、报出的能力与属性、日志行、控制块字段、sysval，以及本模块依据的规范与本机路径。

- 文档号：`VK-GTS-MESH`。

## 开关

| 开关 | 取值 | 缺省 | 生效时机 | 作用 |
|---|---|---|---|---|
| `RK_VK_MESH` | `0` 关闭，其余取值与未设一样打开 | 打开 | 建物理设备时读一次（`util_call_once`） | 与本模块的架构、几何着色器开关同时成立时报告 `VK_EXT_mesh_shader` 与四个特性 |
| `RK_VK_GS` | `0` 关闭，其余打开 | 打开 | 建物理设备时读一次 | 网格的两段与任务段复用几何链的计算派发与每队列 heap，关闭时网格不报告 |
| `PANVK_MESH_TRACE` | 正好是 `1` | 未设 | 第一次网格绘制时读一次 | 调试档每批写一行批记录，只写 CPU 知道的三项；发布档不读，也不编译这段代码 |

报告条件：`RK_VK_MESH` 不是 `"0"`、架构为 10、`RK_VK_GS` 不为 `0`。三项缺一不报告，扩展表、特性、属性与子组阶段四处一起关。

## 报出的能力

判定为真时：

| 项 | 值 |
|---|---|
| `VK_EXT_mesh_shader` | 进扩展表 |
| `meshShader`、`taskShader`、`multiviewMeshShader`、`meshShaderQueries` | `true` |
| `primitiveFragmentShadingRateMeshShader` | `false` |
| `meshAndTaskShaderDerivatives` | `true` |
| 子组 `supportedStages` | 加 `VK_SHADER_STAGE_MESH_BIT_EXT` 与 `VK_SHADER_STAGE_TASK_BIT_EXT` |

`VkPhysicalDeviceMeshShaderPropertiesEXT` 的取值：

| 字段 | 值 |
|---|---|
| `maxTaskWorkGroupTotalCount` | 4194304 |
| `maxTaskWorkGroupCount` | `(65535,65535,65535)` |
| `maxTaskWorkGroupInvocations` | 128 |
| `maxTaskWorkGroupSize` | `(128,128,128)` |
| `maxTaskPayloadSize` | 16384 |
| `maxTaskSharedMemorySize`、`maxTaskPayloadAndSharedMemorySize` | 32768、32768 |
| `maxPreferredTaskWorkGroupInvocations` | 128 |
| `maxMeshWorkGroupTotalCount` | 4194304 |
| `maxMeshWorkGroupCount` | `(65535,65535,65535)` |
| `maxMeshWorkGroupInvocations` | 128 |
| `maxMeshWorkGroupSize` | `(128,128,128)` |
| `maxMeshSharedMemorySize`、`maxMeshPayloadAndSharedMemorySize` | 28672 |
| `maxMeshOutputMemorySize` | 32768 |
| `maxMeshPayloadAndOutputMemorySize` | 48128 |
| `maxMeshOutputComponents` | 128 |
| `maxMeshOutputVertices`、`maxMeshOutputPrimitives` | 256、256 |
| `maxMeshOutputLayers` | `maxFramebufferLayers` |
| `maxMeshMultiviewViewCount` | `maxMultiviewViewCount` |
| `meshOutputPerVertexGranularity`、`meshOutputPerPrimitiveGranularity` | 32、32 |
| `maxPreferredMeshWorkGroupInvocations` | 128 |
| `prefersLocalInvocationVertexOutput`、`prefersLocalInvocationPrimitiveOutput`、`prefersCompactVertexOutput`、`prefersCompactPrimitiveOutput` | `false` |

判定为假时这些属性保持运行时的缺省 0，扩展表与特性表与不设开关时相同。

## 控制块

每条 GPU 队列 heap 的起点 4096 字节是控制区。控制块 `struct panvk_mesh_ctrl` 的字段除三个查询地址是 64 位之外都是 32 位；命令流在每批之前写当前批的字段，着色器用 `load_global(heap 起点 + 偏移)` 读。偏移只在 `panvk_mesh_plan.h` 里定义。

| 组 | 字段 | 位宽 | 写者 | 含义 |
|---|---|---|---|---|
| 本次绘制 | `grid[3]` | 32 × 3 | 命令流 | 派发的三轴组数：有任务段时是任务网格，否则是网格网格 |
| | `total` | 32 | 命令流（直接绘制）或准备内核 | 组数规则计算出的三轴之积，0 表示不派发 |
| | `draw_id` | 32 | 命令流 | 绘制号，即 `gl_DrawID`；间接绘制每轮写轮号 |
| | `view_index` | 32 | 命令流 | 视图号，即 `gl_ViewIndex`；多视图每遍写这一位 |
| heap 划分 | `task_off`、`task_stride`、`task_batch` | 32 × 3 | 命令流（录制时一次） | 任务区起点、记录步长、一批的任务组数 `T`；无任务段时前两项为 0 |
| | `vcount_off`、`slots_off`、`slot_B`、`mesh_batch` | 32 × 4 | 命令流（录制时一次） | 顶点数数组起点、槽区起点、槽大小、一批的网格组数 `B` |
| 当前批 | `task_first`、`task_groups` | 32 × 2 | 命令流（每任务批） | 本任务批的起始任务线性组号与组数 |
| | `mesh_first`、`mesh_groups` | 32 × 2 | 命令流（每网格批） | 本网格批的起始网格线性组号与组数 |
| 准备内核 | `mode` | 32 | 命令流 | `PANVK_MESH_SETUP_DRAW` 或 `PANVK_MESH_SETUP_AFTER_TASK` |
| | `plan_B` | 32 | 命令流 | 准备内核按哪一批的组数算批计划，`T` 或 `B` |
| | `plan_n`、`plan_last` | 32 × 2 | 准备内核 | 批数与末批组数 |
| GPU 写的计数 | `mesh_total` | 32 | 任务主段 | 本任务批派生的网格组数之和 |
| | `rast_vertices` | 32 | 网格主段 | 本网格批压缩后的顶点数 |
| 查询地址 | `task_inv_addr`、`mesh_inv_addr`、`mesh_prims_addr` | 64 × 3 | 命令流 | 任务调用数、网格调用数与网格图元生成查询的地址，0 表示不计 |

记录头与 payload 的偏移：任务记录的头 16 字节，`PANVK_MESH_TASK_COUNT_OFF` 为 12（第 3 字，前缀和之后就地为累计组数），`PANVK_MESH_TASK_PAYLOAD_OFF` 为 16。

控制区里另有两处前缀和参数的偏移 `PANVK_MESH_PREFIX_VCOUNT_OFF`（256）与 `PANVK_MESH_PREFIX_TASK_OFF`（768）。两份参数实际放在命令缓冲内存里，这两处偏移没有使用者；原因见[设计](design.md#VK-GTS-MESH-CTRL%20控制块与批计划)。

## 日志行

| 时机 | 级别 | 内容 |
|---|---|---|
| 建物理设备的开关判定 | 信息 | `panvk: mesh shader support <结论> (v<n>, RK_VK_MESH=<值或 unset>, geometry shaders <enabled/disabled>); meshShader=<0/1>, taskShader=<0/1>, multiviewMeshShader=<0/1>, meshShaderQueries=<0/1>, primitiveFragmentShadingRateMeshShader=0`；结论是 `enabled`、`disabled` 或 `not supported` |
| 网格着色器编译被拒 | 错误 | 着色器名与被拒原因：输出上限、工作组调用数、读自己的输出、NV 网格的图元数输出、输出图元类型、槽数、分量位宽 |
| 任务着色器编译被拒 | 错误 | 着色器名与被拒原因：payload 超过 16384 字节、工作组超过 128 个调用、读写自己的输出变量 |
| 准备内核编译失败 | 错误 | 设备指针与返回值；每次设备只写一行，失败的结果也缓存 |
| 序列化二进制被拒 | 错误 | 设备指针与原因；布局的槽大小为 0 时出现 |
| 网格绘制被丢弃 | 警告 | `panvk: mesh draw on command buffer <指针> skipped: <命令名> ...`，后接原因与取值 |
| 间接绘制缓冲地址为 0 | 警告 | 命令名、是绘制命令缓冲还是计数缓冲、绘制数或最大绘制数、步长 |
| 同一输出槽出现两种分量类型 | 详细 | 槽号与两种类型；保留第一次的类型 |
| 每批的批记录 | 信息 | 调试档、`PANVK_MESH_TRACE=1` 时：命令缓冲与网格批的批号、起始组号、组数；或任务批的批号、起始任务组号、任务组数 |

绘制被丢弃的原因与写出的字段：

| 原因 | 写出的字段 |
|---|---|
| 没有绑网格着色器 | 命令名、三个组数 |
| 任务段与网格段的形状不一致 | 两段的形状、三个组数 |
| 网格不合法 | 三个组数、三轴之积、原因串（`no workgroups: one dimension is zero`、`workgroup count exceeds 65535 in a dimension`、`total workgroup count exceeds 4194304`） |
| 没有按视图重放（绘制时渲染通道的视图掩码不是本次重放的那一位） | 命令名、渲染通道的视图掩码、三个组数 |
| heap 初始化失败 | heap 字节数、初始化结果、三个组数 |
| 主段的二进制或布局缺失 | 缺的是二进制还是布局、三个组数 |
| 任务段的二进制缺失 | 任务段二进制字节数、payload 字节数、三个组数 |
| 任务记录步长或输出槽布局算不出组数 | 步长、槽大小、三个组数 |
| 主段或任务段的描述符、推常量准备失败 | 结果码、三个组数；推常量另有批号 |
| 准备内核取不到或无法创建 | 结果码、三个组数 |
| 命令缓冲内存不足 | 三个组数 |

同一原因每个命令缓冲只写第一次。

## sysval

图形 sysval 的 `mesh` 一组只有一项：

| 字段 | 位宽 | 含义 |
|---|---|---|
| `heap_cell` | 64 | 本队列 poly heap 描述单元的 GPU 地址。描述单元的 `base` 字段（偏移 0）是 heap 本体起点，命令流在执行时补写 |

主段、任务主段、光栅段与准备内核都从 heap 起点的控制块取其余参数。它们的降低函数通过回调 `panvk_mesh_sysval_loader` 取 `heap_cell`，不直接引用 `panvk_graphics_sysvals`。

## 依据与参考

### Vulkan 规范与扩展

- `ext-src\vulkan-docs\proposals\VK_EXT_mesh_shader.adoc`：扩展的整体说明与各特性的要求，含任务段的 payload 与派发规则。
- `ext-src\vulkan-docs\chapters\VK_NV_mesh_shader\mesh.adoc`：`OpSetMeshOutputsEXT`、三种索引修饰、输出内存算式、`OpEmitMeshTasksEXT` 的组数上限。
- `ext-src\vulkan-docs\appendices\spirvenv.adoc`：VUID-07106～07109（先设数量再写输出、网格段的输出变量不得读取、图元数组下标必须小于图元数）与 VUID-07118（`OpSetMeshOutputsEXT` 在动态一致的条件下至多调用一次）。
- `ext-src\vulkan-docs\chapters\limits.adoc`：`VkPhysicalDeviceMeshShaderPropertiesEXT` 各属性的定义与必需下限；任务段各项的规范下限。
- `ext-src\vulkan-docs\chapters\queries.adoc`：多视图渲染通道里一条查询占视图数个连续结果，只有第一条有意义；多个视图时计数如何分摊允许实现自行决定。
- `ext-src\khronos-mesh-ext\GLSL_EXT_mesh_shader.txt`：`SetMeshOutputsEXT`、`EmitMeshTasksEXT`、`gl_MeshVerticesEXT`、`gl_MeshPrimitivesEXT`、`gl_PrimitiveTriangleIndicesEXT`、`gl_CullPrimitiveEXT`、`perprimitiveEXT` 的 GLSL 写法；未写的 `gl_CullPrimitiveEXT` 缺省为 false。
- `ext-src\khronos-mesh-ext\SPV_EXT_mesh_shader.asciidoc`：`PerPrimitiveEXT`、`CullPrimitiveEXT`、`TaskPayloadWorkgroupEXT` 与三种索引内置量的 SPIR-V 语义。

### DirectX 规范

- `ext-src\DirectX-Specs\d3d\MeshShader.md`：无放大段时组与组之间的光栅化次序、组内按图元次序；输出上限（128 个线程、256 个顶点、256 个图元）；`DispatchMesh` 每维小于 64k、三维之积不超过 2^22；`SetMeshOutputCounts`（对应 Vulkan 的 `OpSetMeshOutputsEXT`）未调用时不输出、只用第一个活动线程的输入值；图元的第一个索引是 provoking vertex；`SV_PrimitiveID` 与 `SV_CullPrimitive` 的语义。D3D12 一侧的接线是第三阶段，本阶段按它确定次序与上限。

### mesa 运行时的规则

下表中的路径相对 mesa 源码树（`mesa\src\mesa-26.0.8`）：

- `src\vulkan\runtime\vk_pipeline.c`、`vk_graphics_state.c`：图形管线与图形状态已认网格与任务阶段；`vk_device_supports_stage` 在 `vk_pipeline.c`，`MESA_SHADER_MESH` 取 `meshShader` 特性，`MESA_SHADER_TASK` 取 `taskShader`，绑定循环只在它为真时把这两个阶段交给 `cmd_bind_shaders`。管线没有任务段时给网格段加 `VK_SHADER_CREATE_NO_TASK_SHADER_BIT_EXT`。
- `src\vulkan\runtime\vk_query_pool.c`、`vk_physical_device_spirv_caps_gen.py`：查询池的通用做法（清零、可用位、复制）；`MeshShadingEXT` 按扩展表置位，不看 `meshShader` 特性。
- `src\compiler\nir\nir_intrinsics.py`：`store_per_vertex_output`、`store_per_primitive_output`、`set_vertex_and_primitive_count`、`load_per_primitive_input`、`load_task_payload`、`store_task_payload`、`launch_mesh_workgroups` 的定义。
- `src\compiler\nir\nir_lower_task_shader.c`：任务段的 payload 与 `launch_mesh_workgroups` 的降低，三个选项决定 payload 放共享内存还是全局内存；本模块三项都取 0、`false`。
- `src\compiler\shader_enums.h`：`gl_varying_slot` 的槽号（`VARYING_SLOT_PRIMITIVE_INDICES`、`CULL_PRIMITIVE`、`VAR0` 等）。

### mesa 上游的参考实现

同上，路径相对 mesa 源码树：

- `src\amd\common\nir\ac_nir_lower_ngg_mesh.c`：`lower_ms_set_vertex_and_primitive_count`（两个数量用第一个调用取，任一个为 0 时两个都置 0）；`ms_store_arrayed_output`（按“数组下标 × 输出个数 + 映射后的位置”写内存，位置是掩码里该位以下的位数）；`ms_out_mode` 的几种输出模式与压缩后的绘制参数。
- `src\amd\common\nir\ac_nir_lower_taskmesh_io_to_mem.c`：RADV 调用 `nir_lower_task_shader` 的次序与选项；把 payload 的原子放进共享内存；`launch_mesh_workgroups` 的记录写入与两个计数。
- `src\amd\vulkan\radv_shader.c`：RADV 任务段与网格段的编译接线。
- `src\intel\compiler\brw\brw_compile_mesh.cpp`：`brw_nir_lower_mue_outputs`，把网格输出降成按映射表定址的写。
- `src\gallium\drivers\llvmpipe\lp_state_cs.c`：`lp_mesh_call_draw` 与 `llvmpipe_draw_mesh_tasks`，每个网格工作组一段输出区，顶点区之后是图元区，每图元的索引展开成顶点列表。
- `src\gallium\auxiliary\draw\draw_mesh_prim.c`：按剔除位丢弃图元，把每顶点与每图元数据组装成不带索引的绘制顶点。

PanVK 的几何着色器模拟是本模块的直接参考：

- `src\panfrost\vulkan\panvk_vX_shader_variants.c` 的 `compile_variants_gs`：变体标志、拆段之前的降低、光栅段重新预处理。
- `src\panfrost\vulkan\panvk_nir_lower_gs.c`、`panvk_nir_lower_poly.c`：`panvk_nir_fixup_rast_outputs` 的 `num_slots`、按位置排的 base、层号、视口号、图元号只留 `.x`；`panvk_nir_lower_poly_to_compute` 的降成计算。
- `src\panfrost\vulkan\panvk_passthrough_gs.c`、`panvk_nir_mesh_setup.c`：用 `nir_builder` 生成内部着色器的写法。
- `src\panfrost\vulkan\panvk_io16.h`：`panvk_io16_rast_src_type`，16 位槽收窄后的类型。
- `src\panfrost\vulkan\csf\panvk_vX_cmd_gs.c`：`cmd_gs_launch_compute`、`cmd_gs_compute_barrier`、`cmd_gs_compute_reset_idvs`、`cmd_gs_launch_chain`、`panlib_gs_prefix_sum` 的调用。
- `src\panfrost\vulkan\csf\panvk_vX_cmd_draw.c`：`prepare_vs`、`prepare_draw`、`panvk_cmd_draw`、`panvk_cmd_draw_indirect_body`；`panvk_cmd_gs_params.h` 的 `panvk_vertex_tiler_stages`。
- `src\panfrost\vulkan\csf\panvk_cmd_buffer.h` 的 `poly_heap_state`、`poly_heap_buffer`；`src\panfrost\vulkan\panvk_device.h` 的 `PANVK_POLY_HEAP_SIZE`；`src\panfrost\vulkan\csf\panvk_vX_cmd_poly_heap.c` 的 `cmd_init_poly_heap`、`cmd_poly_heap_cell`。
- `src\panfrost\vulkan\csf\panvk_vX_cmd_query.c`：计数器的 Begin 清零、End 等全部 iter 槽、刷缓存与置可用位，以及多视图的多报告处理。
- `src\panfrost\vulkan\csf\panvk_vX_cmd_mesh.c`：三条绘制命令、控制块的写法、GPU 侧的批循环与间接绘制。

### CTS

- `vk-gl-cts\src\external\vulkancts\modules\vulkan\mesh_shader\`：`vktMeshShaderSmokeTestsEXT.cpp`、`vktMeshShaderBuiltinTestsEXT.cpp`、`vktMeshShaderInOutTestsEXT.cpp`、`vktMeshShaderMiscTestsEXT.cpp`、`vktMeshShaderPropertyTestsEXT.cpp`、`vktMeshShaderProvokingVertexTestsEXT.cpp`、`vktMeshShaderQueryTestsEXT.cpp`、`vktMeshShaderConditionalRenderingTestsEXT.cpp`、`vktMeshShaderSyncTestsEXT.cpp`、`vktMeshShaderApiTestsEXT.cpp`。`vkgeom -mesh2` 的用例形状参照这些组；`dEQP-VK.mesh_shader.ext.*` 不在开发板判据内，是否另行运行另行安排。

### 本模块的代码与测试

- `src\panfrost\vulkan\panvk_mesh_layout.h`、`panvk_mesh_plan.h`、`panvk_mesh_caps.h`、`panvk_nir_lower_mesh.c`、`panvk_nir_lower_task.c`、`panvk_nir_mesh_setup.c`、`panvk_nir_mesh_plan.h`、`panvk_nir_mesh_rast.c`、`csf\panvk_vX_cmd_mesh.c`：见[设计](design.md)。
- `src\panfrost\vulkan\tests\panvk_mesh_layout_test.c`、`panvk_mesh_plan_test.c`、`panvk_mesh_caps_test.c`、`panvk_nir_lower_mesh_test.c`、`panvk_nir_lower_task_test.c`、`tests\mesh_shaders\`：离线单测与真实 SPIR-V 输入；任务段的输入是 `mesh_shaders\task_*.spv`。
- `mesa\tests\vkgeom\vkgeom_mesh.h`：`vkgeom -mesh` 的 16 项。
- `mesa\tests\vkgeom\vkgeom_mesh2.h`：`vkgeom -mesh2` 的 17 项。
