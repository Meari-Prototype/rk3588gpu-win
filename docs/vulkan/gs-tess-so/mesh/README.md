---
id: VK-GTS-MESH
title: 网格着色模拟
paths:
  - mesa:src/panfrost/vulkan/panvk_mesh_layout.h
  - mesa:src/panfrost/vulkan/panvk_mesh_plan.h
  - mesa:src/panfrost/vulkan/panvk_mesh_caps.h
  - mesa:src/panfrost/vulkan/panvk_nir_lower_mesh.c
  - mesa:src/panfrost/vulkan/panvk_nir_lower_task.c
  - mesa:src/panfrost/vulkan/panvk_nir_mesh_setup.c
  - mesa:src/panfrost/vulkan/panvk_nir_mesh_plan.h
  - mesa:src/panfrost/vulkan/panvk_nir_mesh_rast.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader_variants.c
  - mesa:src/panfrost/vulkan/panvk_shader_variants.h
  - mesa:src/panfrost/vulkan/panvk_shader.h
  - mesa:src/panfrost/vulkan/panvk_vX_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_internal_gs.c
  - mesa:src/panfrost/vulkan/panvk_device.h
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_mesh.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_query.c
  - mesa:src/panfrost/vulkan/panvk_query_pool.h
  - mesa:src/panfrost/vulkan/panvk_vX_query_pool.c
  - mesa:src/panfrost/vulkan/tests/panvk_mesh_layout_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_mesh_plan_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_mesh_caps_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_nir_lower_mesh_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_nir_lower_task_test.c
  - mesa:src/panfrost/vulkan/tests/panvk_mesh_compile_test.c
  - mesa/tests/vkgeom/vkgeom_mesh.h
  - mesa/tests/vkgeom/vkgeom.c
  - mesa/tests/vkgeom/vkgeom_mesh2.h
---
# 网格着色模拟

Mali GPU 没有网格着色硬件。本模块把应用的网格着色器编成两段：主段在计算上执行，把每个工作组的输出写进 GPU 队列的 poly heap，并记下本组压缩后的顶点数；光栅段是驱动生成的硬件顶点着色器，按顶点号在顶点数数组上二分，从输出槽取值并经 IDVS 画出图元。有任务段时，应用的任务着色器另编成一个计算段，把派生的网格网格、组数与 payload 写进 heap 上的任务记录。

## 职责

- 负责：`VK_EXT_mesh_shader` 的网格段与任务段，包括三段编译、输出槽布局、控制块与 heap 划分、分批与输出压缩、直接绘制 `vkCmdDrawMeshTasksEXT`、两条间接命令、查询与多视图，以及能力属性。
- 负责：网格光栅段的绘制准备，包括输出拓扑、图元重启、阶段掩码、描述符与推送常量、统计口径。
- 不负责：几何与细分的派发链、计算资源与屏障、poly heap 本身，归[几何着色器模拟](../geometry/README.md)（`VK-GTS-GEOM`）。
- 不负责：管线统计的通用机制与查询生命周期，归[管线统计查询](../pipeline-stats/README.md)（`VK-GTS-STATS`）。本模块只决定网格绘制计哪几项、以及任务与网格调用数两位的累加位置。
- 不负责：D3D12 一侧的网格与放大着色器入口、管线状态、`DispatchMesh`、间接执行的网格派发与 `PIPELINE_STATISTICS1`，见[网格与放大着色器](../../../d3d12/advanced/mesh-shaders/README.md)（`D12-ADV-MESH`）。本模块只提供被这些入口调用的模拟。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 输出槽布局 | `VK-GTS-MESH-OUT` | 由输出掩码与上限计算出槽布局、偏移、槽大小、槽内定址与组号还原，并随着色器二进制保存 | `panvk_mesh_layout.h` |
| 控制块与批计划 | `VK-GTS-MESH-CTRL` | 控制区与 heap 划分、控制块字段、批计划、组数规则、压缩查找与任务映射；纯计算，无设备依赖 | `panvk_mesh_plan.h` |
| 主段降低 | `VK-GTS-MESH-MAIN` | 把应用的网格着色器降成计算着色器，输出按布局写进 heap，处理数量、组号（含任务记录查找）、屏障、16 位输出与压缩计数 | `panvk_nir_lower_mesh.c` |
| 任务主段 | `VK-GTS-MESH-TASK` | 把应用的任务着色器降成计算着色器：payload 写 heap 的任务记录，`EmitMeshTasksEXT` 写记录头与两个计数 | `panvk_nir_lower_task.c`、`.h` |
| 输出压缩 | `VK-GTS-MESH-CMP` | 每组写压缩后的顶点数、前缀和、光栅段按累计值二分；被剔除的图元不压掉 | `panvk_mesh_plan.h`、`panvk_nir_mesh_rast.c` |
| 光栅段 | `VK-GTS-MESH-RAST` | 按布局生成硬件顶点着色器，按压缩后的顶点号从输出槽取值并写 varying | `panvk_nir_mesh_rast.c` |
| 准备内核 | `VK-GTS-MESH-SETUP` | 驱动生成的 1×1×1 计算内核：按 `DRAW` 或 `AFTER_TASK` 模式算组数与批计划，编译后缓存在设备上 | `panvk_nir_mesh_setup.c`、`.h`、`panvk_nir_mesh_plan.h` |
| 编译接线 | `VK-GTS-MESH-COMP` | 三段变体、布局与任务形状的存取、序列化、片元的每图元输入、图形 sysval 与推常量 | `panvk_vX_shader.c`、`panvk_vX_shader_variants.c`、`panvk_shader.h` |
| 命令录制与绘制准备 | `VK-GTS-MESH-CMD` | 绑定、三条绘制命令的判定、控制块的写法、批的次序、光栅段绘制准备与统计口径 | `csf/panvk_vX_cmd_mesh.c`、`csf/panvk_vX_cmd_draw.c`、`panvk_cmd_draw.h`、`panvk_cmd_gs_params.h`、`panvk_vX_cmd_meta.c`、`panvk_vX_cmd_push_constant.c`、`panvk_vX_cmd_desc_state.c` |
| GPU 侧批循环与间接绘制 | `VK-GTS-MESH-LOOP` | `cs_while` 里的网格批、任务批与间接绘制的三层循环，状态放命令缓冲内存 | `csf/panvk_vX_cmd_mesh.c` |
| 查询与多视图 | `VK-GTS-MESH-QUERY` | 任务与网格调用数两位、网格图元生成查询、多视图逐视图重放 | `csf/panvk_vX_cmd_mesh.c`、`csf/panvk_vX_cmd_query.c`、`panvk_query_pool.h`、`panvk_cmd_draw.h` |

能力开关的判定与属性取值写在 `panvk_mesh_caps.h`，由 `panvk_vX_physical_device.c` 接入物理设备。

## 能力与开关

缺省报告 `VK_EXT_mesh_shader`，随开关报出 `meshShader`、`taskShader`、`multiviewMeshShader` 与 `meshShaderQueries` 四项特性，并填好属性。设环境变量 `RK_VK_MESH=0` 时关闭，与没有网格支持相同；设备架构不为 10 或几何着色器模拟关闭（`RK_VK_GS=0`）时同样不报告。`primitiveFragmentShadingRateMeshShader` 报假。

任务段的属性取规范的必需下限，payload 上限 16384 字节；`maxMeshMultiviewViewCount` 取设备的 `maxMultiviewViewCount`。开关的取值、属性的逐项数值与日志行见 [reference.md](reference.md)，取值的理由与三段的做法见 [design.md](design.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_mesh_layout.h` | 输出槽布局、偏移、槽大小、槽内定址、组号还原、网格核对与布局的序列化；纯计算，无设备依赖 |
| `src/panfrost/vulkan/panvk_mesh_plan.h` | 控制块、heap 划分、批计划、组数规则、压缩查找、任务映射与记录步长；纯计算，无设备依赖 |
| `src/panfrost/vulkan/panvk_mesh_caps.h` | `RK_VK_MESH` 的判定与 `VkPhysicalDeviceMeshShaderPropertiesEXT` 的取值 |
| `src/panfrost/vulkan/panvk_nir_lower_mesh.c`、`.h` | 主段降低与 sysval 回调的接口 |
| `src/panfrost/vulkan/panvk_nir_lower_task.c`、`.h` | 任务主段的降低与记录格式 |
| `src/panfrost/vulkan/panvk_nir_mesh_setup.c`、`.h` | 准备内核的 NIR 生成 |
| `src/panfrost/vulkan/panvk_nir_mesh_plan.h` | 组数与批计划的 NIR 生成，任务主段与准备内核共用 |
| `src/panfrost/vulkan/panvk_nir_mesh_rast.c`、`.h` | 光栅段的 NIR 生成 |
| `src/panfrost/vulkan/panvk_vX_shader.c`、`panvk_vX_shader_variants.c` | 网格与任务阶段的编译（`compile_variants_task`/`compile_variants_mesh` 与剖析在 `panvk_vX_shader_variants.c`）、I/O 降低、片元每图元输入的改写、sysval 回调、序列化 |
| `src/panfrost/vulkan/panvk_shader.h` | `PANVK_MS_VARIANT_*`、`PANVK_TS_VARIANT_MAIN`、`is_mesh`、`mesh_layout`、`mesh_has_task`、`task_payload_B`、图形 sysval 的 `mesh` 一组 |
| `src/panfrost/vulkan/panvk_vX_device.c`、`panvk_device.h` | 准备内核的生成、编译与设备级缓存 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_mesh.c` | 三条绘制入口、控制块的写法、批的次序、GPU 侧循环、间接绘制、批记录 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | 网格光栅段的绘制准备：变体、拓扑、图元重启、顶点数、统计、IDVS 置脏 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_query.c` | 网格查询的 Begin 与 End、多视图的多报告处理 |
| `src/panfrost/vulkan/panvk_query_pool.h`、`panvk_vX_query_pool.c` | 管线统计的支持位与网格图元生成查询的报告布局 |
| `src/panfrost/vulkan/tests/panvk_mesh_layout_test.c` | 布局、槽内定址、组号、网格核对与序列化的单测 |
| `src/panfrost/vulkan/tests/panvk_mesh_plan_test.c` | 控制块偏移、heap 划分、批计划、组数规则、压缩查找与任务映射的单测 |
| `src/panfrost/vulkan/tests/panvk_mesh_caps_test.c` | 开关组合与属性的单测 |
| `src/panfrost/vulkan/tests/panvk_nir_lower_mesh_test.c`、`tests/mesh_shaders/` | 主段与光栅段的单测；输入是 `glslc` 编出的真实 SPIR-V |
| `src/panfrost/vulkan/tests/panvk_nir_lower_task_test.c` | 任务主段的单测；输入是 `tests/mesh_shaders/task_*.spv` |
| `src/panfrost/vulkan/tests/panvk_mesh_compile_test.c` | 开发板上的网格与任务 SPIR-V 经离线设备走驱动完整编译链的单测 |
| `mesa/tests/vkgeom/vkgeom_mesh.h`、`vkgeom.c` | 测试程序的 `-mesh` 组 |
| `mesa/tests/vkgeom/vkgeom_mesh2.h` | 测试程序的 `-mesh2` 组 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）、[几何、细分与流输出接线](../../../d3d12/gs-tess-so/README.md)（`D12-GTS`）、[图形](../../commands/graphics/README.md)（`VK-CMD-GFX`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：三段的工作原理、输出槽与 heap 划分、控制块与批计划、压缩、降低与录制的流程、设计选择与理由。
- [reference.md](reference.md)：开关、报出的能力与属性、日志行、控制块字段、sysval，以及参考与本机路径。
- [testing.md](testing.md)：离线单测、`vkgeom -mesh` 与 `-mesh2`、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：已知故障的现象、原因与处理。
