---
id: D12-ADV-MESH
title: 网格与放大着色器
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_dxil_program.h
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_shader.c
  - mesa:src/panfrost/d3d12/d3d12_shader_link.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_bind.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_device.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_draw.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx_check.c
  - mesa:src/panfrost/d3d12/d3d12_compile_device.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_root.c
  - mesa:src/panfrost/d3d12/d3d12_panvk_backend.h
  - mesa:src/panfrost/d3d12/d3d12_draw_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_device_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_draw.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_istat.c
  - mesa:src/panfrost/d3d12/d3d12_indirect_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_indirect.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_istat.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_signature.c
  - mesa:src/panfrost/d3d12/d3d12_query_heap.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_query.c
  - mesa:src/panfrost/d3d12/d3d12_query_rules.h
  - mesa:src/panfrost/d3d12/d3d12_caps.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
  - mesa:src/panfrost/d3d12/d3d12_caps_rules.h
  - mesa/tests/d3d12probe/d3d12probe_mesh.h
  - mesa/tests/d3d12probe/d3d12probe_mesh_dxil.h
---
# 网格与放大着色器

带网格（mesh）与放大（amplification）段的图形管线：三个着色器入口与网格签名的两组、阶段映射、管线状态的判定、`DispatchMesh` 与间接执行的网格派发、`PIPELINE_STATISTICS1` 的三项计数与网格能力位，绘制经内部设备落到 PanVK 的 `VK_EXT_mesh_shader`。


## 职责

- 负责：设备核心表的三个入口 `pfnCreateAmplificationShader`（下标 118）、`pfnCreateMeshShader`（119）与 `pfnCalcPrivateMeshShaderSize`（120）。网格入口只收程序头种类 13，签名取 DDI 参数联合体的 `IOSignatures.Mesh` 两组（顶点输出、图元输出）；放大入口只收种类 14，签名取 `IOSignatures.Standard` 两组，大小由 `pfnCalcPrivateShaderSize` 计算。
- 负责：网格签名的行数上限：顶点输出组与图元输出组各按寄存器号去重计数，合计不超过 32 行。
- 负责：阶段映射 `kind_to_stage`：DXIL 种类 13 换成翻译库的网格阶段、14 换成放大阶段，两套编号只在这一处交叉。
- 负责：内部设备的图形编译收任务与网格两段、阶段掩码 `0xdf`、像素段与网格段的阶段链接（图元输入）。
- 负责：图形管线状态收网格与放大两段。有网格段时拒绝顶点、外壳、域、几何段与流输出声明，放大段只在有网格段时接受；网格管线不读输入布局、`IBStripCutValue` 与 `PrimitiveTopologyType`；视图实例化只走多视图路径；带网格段的管线不进运行时着色器缓存，管线库按网格系阶段表存网格与放大段并按段换用。
- 负责：`pfnDispatchMesh`（命令列表 3D 表下标 67）的判定次序、绘制准备（跳过输入装配）与绑定，以及根参数对放大与网格两段可见（阶段掩码 `0xdf`）。
- 负责：`ExecuteIndirect` 的 `DISPATCH_MESH`：归图形签名，动作参数 12 字节，不改状态与改列表状态两支各走网格的间接绘制入口。
- 负责：`PIPELINE_STATISTICS1` 的 `ASInvocations`、`MSInvocations` 与 `MSPrimitives`：统计池扩到 13 位，网格图元另建一个查询池，三项落在结果的偏移 88、96、104。
- 负责：网格能力位 `MeshShaderTier`、`MeshShaderSupportsFullRangeRenderTargetArrayIndex`、`MSPrimitivesPipelineStatisticIncludesCulledPrimitives`、`MeshShaderPerPrimitiveShadingRateSupported` 与 `DerivativesInMeshAndAmplificationShaders`，以及内部设备启用的四项网格特性。
- 不负责：Vulkan 一侧的网格与任务着色模拟（主段与任务段降低、输出槽布局、批计划、输出压缩、光栅段与 GPU 侧批循环）。归[网格着色模拟](../../../vulkan/gs-tess-so/mesh/README.md)（`VK-GTS-MESH`）。本模块只经内部设备的接口调用它。
- 不负责：图形管线状态的其余判定与各段对象、图形编译的公共路径。归[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)（`D12-PSO-GPSO`）与[图形阶段编译](../../gfx-shaders/stage-compile/README.md）。
- 不负责：间接执行的签名校验、参数排布、根签名换算与通用录制。归[间接执行的签名与录制](../../queries-indirect/draw-indirect/README.md)与[带状态的间接执行](../../cmd-12x/indirect-state/README.md)。本模块只提供 `DISPATCH_MESH` 的动作类型、12 字节参数与网格的录制入口。
- 不负责：查询堆的建立、池的初始化与结果的通用复制。归[查询堆与解析](../../queries-indirect/query-resolve/README.md)与[管线统计](../../queries-indirect/pipeline-stats/README.md)。本模块只决定多出的两位、网格图元池与三项的偏移。

步骤与理由见 [design.md](design.md)。接口、能力取值与日志行见 [reference.md](reference.md)。测试见 [testing.md](testing.md)。


## 组成

| 部分 | 做什么 | 主要代码 |
|---|---|---|
| 着色器入口 | 三个入口、网格范围的两组签名、行数上限、图元输出组记在对象上 | `d3d12_shader.c`、`d3d12_pipeline_area.c` |
| 阶段映射与翻译 | 种类 13、14 与翻译库阶段的交叉映射，图形翻译入口收这两段，`MeshShadingEXT` 的放行 | `d3d12_shader_dxil.c`、`panvk_d3d12_shader.c` |
| 内部编译与链接 | 任务与网格两段的编译信息、`NO_TASK_SHADER`、掩码 `0xdf`、每图元像素输入、网格到像素的链接 | `panvk_d3d12_gfx_shader.c`、`panvk_d3d12_bind.c`、`d3d12_shader_link.c` |
| 管线状态 | 路由、五类拒绝、不读三项、视图实例化、不进运行时缓存且管线库按段换用、建成行与销毁 | `d3d12_pipeline.c`、`d3d12_pipeline_gfx.c`、`d3d12_compile_device.c` |
| 绘制 | `DispatchMesh` 的判定、绘制准备、七段绑定、根参数 `0xdf` | `d3d12_cmd_draw.c`、`d3d12_cmd_root.c`、`d3d12_draw_panvk.c` |
| 间接执行 | `DISPATCH_MESH` 的签名分类、12 字节参数、无状态与改状态两支的录制 | `d3d12_indirect_rules.h`、`d3d12_cmd_indirect.c`、`d3d12_cmd_istat.c`、`d3d12_cmd_signature.c` |
| 查询 | `PIPELINE_STATISTICS1` 的两个池、13 位掩码、开始与结束、解析的三项偏移 | `d3d12_query_heap.c`、`d3d12_cmd_query.c`、`d3d12_query_rules.h` |
| 能力 | 五项能力位与内部设备的四项特性 | `d3d12_caps.c`、`d3d12_caps_rules.h`、`panvk_d3d12_device.c` |
| 测试程序 | `d3d12probe -mesh` 的 12 项 | `mesa/tests/d3d12probe/d3d12probe_mesh.h` |


## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader.c`、`.h` | 网格与放大共用的建拆入口、网格范围的两组签名、行数上限、图元输出组 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | 三个入口装进设备核心表 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_program.h` | 程序头种类 13（网格）、14（放大） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c`、`.h` | `kind_to_stage` 的唯一映射点，图形翻译入口收七种阶段 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_shader.c` | `MeshShadingEXT` 的放行条件与拒绝原因 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_link.c`、`.h` | 网格到像素的链接、每图元像素输入的位图与寄存器直连对位 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | 两段编译、`NO_TASK_SHADER`、掩码 `0xdf`、每图元标注 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_bind.c` | 描述符集与推送常量的阶段掩码接受 `0x1f` 与 `0xdf` |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_device.h`、`panvk_d3d12_api_shader.h`、`panvk_d3d12_api_draw.h`）、`panvk_d3d12_device.c` | 内部设备的四项网格特性与 `VK_EXT_mesh_shader` |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline.c` | 管线状态的路由 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c`、`src/panfrost/d3d12/d3d12_pipeline_gfx_check.c`、`d3d12_pipeline_gfx.h` | 网格管线的检查（`d3d12_pipeline_gfx_check.c`）、翻译、编译、建成、销毁与摘要 |
| mesa 的 `src/panfrost/d3d12/d3d12_compile_device.c` | 编译设备的网格管线一条：收下并交出 0 个阶段的键 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c` | `DispatchMesh`、绘制准备、七段绑定、根参数入口的选择 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_root.c`、`.h` | 根参数上传的网格掩码入口 `d3d12_root_apply_graphics_mesh` |
| mesa 的 `src/panfrost/d3d12/d3d12_panvk_backend.h`、`d3d12_draw_panvk.c`、`d3d12_device_panvk.c` | 后端表的四个网格绘制入口 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_draw.c` | 直接与两条间接网格绘制入口的检查与转发 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_istat.c` | 改状态的网格间接绘制：按条调用 `vkCmdDrawMeshTasksIndirectEXT` |
| mesa 的 `src/panfrost/d3d12/d3d12_indirect_rules.h`、`d3d12_cmd_indirect.c`、`d3d12_cmd_istat.c`、`d3d12_cmd_signature.c` | `DISPATCH_MESH` 的校验、签名分类与两支录制 |
| mesa 的 `src/panfrost/d3d12/d3d12_query_heap.c`、`d3d12_cmd_query.c`、`d3d12_query_rules.h` | `PIPELINE_STATISTICS1` 的两个池、位与偏移、开始与结束、解析 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps.c`、`src/panfrost/d3d12/d3d12_caps_options.c`、`d3d12_caps_rules.h` | 五项能力位与原因行（1006 的 `MeshShaderTier` 在 `d3d12_caps_options.c`，开关与回答辅助在 `d3d12_caps.c`） |
| mesa 的 `mesa/tests/d3d12probe/d3d12probe_mesh.h`、`d3d12probe_mesh_dxil.h`、`hlsl/mesh_*.hlsl` | `-mesh` 的 12 项、DXIL 容器与源 |


## 设计

- 能力位：适配器在 GPU 架构号 10、几何与网格两个开关打开、报出的着色器模型不低于 6.5 时，`MeshShaderTier` 报 10（`TIER_1`），全范围层号与"网格图元统计含被剔除的图元"随之为真，每图元着色速率报假；导数一项另要 PanVK 报 `meshAndTaskShaderDerivatives` 且着色器模型不低于 6.6。能力按 PanVK 报网格特性的同一判据在适配器上判定，其余情况报 0 并写原因。
- 入口：`CreateMeshShader` 与 `CreateAmplificationShader` 建成对象，`CalcPrivateMeshShaderSize` 按网格范围算大小；网格签名两组合计不超过 32 行。
- 管线：网格、放大与像素三段可建的图形管线状态，网格段与顶点、外壳、域、几何段互斥，流输出不得与网格段同用；视图实例化经多视图路径。
- 绘制：`DispatchMesh(x, y, z)` 每维 1～65535、三维之积不超过 2^22。任一维为 0 时不发，越界时写原因丢弃。
- 间接：只含 `DISPATCH_MESH` 与"根参数 + `DISPATCH_MESH`"的命令签名都能建出与执行。
- 统计：`PIPELINE_STATISTICS1` 的 `ASInvocations`、`MSInvocations` 与 `MSPrimitives` 有值；内部设备没有启用 `meshShaderQueries` 时三项解析为 0。


## 与 Vulkan 一侧

网格与放大的执行全部落在 PanVK 的网格着色模拟上：内部设备启用 `meshShader`、`taskShader`、`meshShaderQueries`，视图实例化另要 `multiviewMeshShader`。D3D12 一侧只做入口、状态、判定与参数换算，经内部设备的接口调用 `vkCmdDrawMeshTasksEXT`、两条间接绘制命令与两类查询池。模拟的原理、输出槽与 heap 划分、任务段与控制块见[网格着色模拟的设计](../../../vulkan/gs-tess-so/mesh/design.md)。


## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-ADV-MESH` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：入口与签名、阶段映射、管线状态、绘制、间接执行、统计与能力，以及与参考实现不同的做法和理由。
- [reference.md](reference.md)：能力位的取值与判定、日志行、参考与本机路径。
- [testing.md](testing.md)：单测、`d3d12probe -mesh`、开发板判据与验证记录。


## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->


## 术语

| 术语 | 含义 |
|---|---|
| 网格段 | 图形管线状态里的 `hMeshShader` 与它对应的着色器对象，程序头种类 13。网格管线必有 |
| 放大段 | 图形管线状态里的 `hAmplificationShader` 与它对应的着色器对象，程序头种类 14。D3D 的放大段即 Vulkan 的任务段，只能与网格段同用 |
| 网格管线 | 有网格段的图形管线状态：网格段、可选的放大段与可选的像素段，没有顶点、外壳、域与几何段 |
| 网格范围 | 网格入口的建对象范围：只接受种类 13，签名取 `IOSignatures.Mesh` |
| 顶点输出组 | 网格签名里每个顶点一份的输出，记在着色器对象的输出组 |
| 图元输出组 | 网格签名里每个图元一份的输出，记在着色器对象的图元组 |
| 每图元输入 | 像素段按图元取值的输入（`PerPrimitiveEXT` 的对应物），由网格段的图元输出组提供 |
| 网格图元 | 网格主段声明的图元，`PIPELINE_STATISTICS1` 的 `MSPrimitives` 计它的个数 |
