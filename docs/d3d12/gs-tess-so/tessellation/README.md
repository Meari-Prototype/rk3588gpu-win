---
id: D12-GTS-TESS
title: 外壳与域着色器
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_tess_rules.h
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxbc.c
  - mesa:src/panfrost/d3d12/d3d12_shader_link.c
  - mesa:src/panfrost/d3d12/d3d12_gfx_shader_key.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx_check.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_draw.c
  - mesa:src/panfrost/d3d12/d3d12_panvk_backend.h
  - mesa:src/panfrost/d3d12/d3d12_shader_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_device.c
  - mesa:src/panfrost/vulkan/panvk_vX_shader.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c
  - mesa:src/panfrost/d3d12/tests/d3d12_tess_rules_test.c
---
# 外壳与域着色器

带外壳与域段的图形管线：三种细分着色器入口的对象与三组签名、细分规则头、五段一次编译与链接、管线状态的判定、补丁拓扑的绘制，以及细分之后图元号、间接细分接几何链与每条 GPU 队列一块 poly heap 三处 PanVK 一侧的行为。

## 职责

- 负责：设备核心表的三个细分入口 `pfnCalcPrivateTessellationShaderSize`（下标 22）、`pfnCreateHullShader`（23）与 `pfnCreateDomainShader`（24）。外壳只收程序头种类 3，域只收 4；对象与顶点、像素、几何、计算五种共用同一份布局，外壳与域的签名取 DDI 参数联合体的 `IOSignatures.Tessellation` 三组（输入、输出、补丁常量），其余阶段取 `Standard` 两组。
- 负责：细分规则头 `d3d12_tess_rules.h`：补丁拓扑原值换每补丁控制点数、从译出的 SPIR-V 读外壳与域的执行模式和几何段的输入图元、图形管线状态的细分判定（纯函数）。
- 负责：图形管线状态收外壳与域两段。两段成对（都给或都不给），有细分段时 `PrimitiveTopologyType` 必须是补丁（4）；翻译按顶点、外壳、域、几何、像素的次序，外壳段翻完取补丁位置偏移交给域段；五段交给后端表一次编译并链接；建成行写 `hs=`、`ds=` 与 `tess=` 两段。
- 负责：绘制收 32 种补丁拓扑（原值 33～64）。补丁控制点数取拓扑（拓扑减 32），经后端表 `cmd_set_patch_control_points` 设成动态状态；补丁拓扑换成 Vulkan 的 `PATCH_LIST`、图元重启为假；拓扑类与管线状态的拓扑类型不符时沿用"类型不符"的跳过。
- 负责：三处 PanVK 一侧行为对本模块结果的约束：细分之后像素段与几何段读到的 `SV_PrimitiveID` 是补丁号；间接细分绘制接几何链（应用的、内部直通的、多边形模式的几何着色器经过同一条链）；细分与几何链用的 poly heap 每条 GPU 队列一块，多条直接队列同时画细分互不覆盖。
- 负责：启用特性 `tessellationShader` 与 `extendedDynamicState2PatchControlPoints`、扩展 `VK_EXT_extended_dynamic_state2`；内部设备的图形能力 `tessellation_shader`、`max_tess_patch_size`、`max_tess_generation_level` 三项由它们得出。
- 不负责：外壳与域的细分模拟本身（外壳编成计算程序、细分器内核、域着色器的硬件与软件变体、细分链的命令流）。归 Vulkan 驱动的[细分模拟](../../../vulkan/gs-tess-so/tessellation/README.md)（`VK-GTS-TESS`）。
- 不负责：流输出。带流输出声明的顶点、几何与域程序、流输出目标、填充大小与统计归[流输出](../stream-output/README.md)（`D12-GTS-SO`）。
- 不负责：未细分的补丁作几何段输入或直送流输出，分别归[几何着色器](../geometry/README.md)与[流输出](../stream-output/README.md)。拓扑类型为补丁而没有外壳与域段、也没有几何段与流输出的管线状态拒绝（`E_INVALIDARG`），见 [design.md](design.md) 的判定表。
- 不负责：网格与放大着色器。两者的建着色器入口、管线状态与绘制归[网格与放大着色器](../../advanced/mesh-shaders/README.md)（`D12-ADV-MESH`）。
- 不负责：多视口与裁剪距离。归[多视口与裁剪距离](../viewports-clip/README.md)（`D12-GTS-VPCLP`）；域段输出 `SV_ViewportArrayIndex` 的写法与能力要求和几何段相同。
- 不负责：细分因子的钳制、取整与剔除。这些由细分器按规范执行，本模块只把外壳程序写出的因子原样交给细分链；规则与取值见 [design.md](design.md) 的"因子的钳制与剔除"。

步骤与理由见 [design.md](design.md)。接口与日志行见 [reference.md](reference.md)。运行时交来的字节码形式见 [platform.md](platform.md)。测试见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader.c`、`.h` | 外壳与域共用的建拆入口：`d3d12_shader_calc_private_tessellation_size`、`d3d12_shader_create_hull`、`d3d12_shader_create_domain`，三组签名条目的副本 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | 三个细分入口装进设备核心表 |
| mesa 的 `src/panfrost/d3d12/d3d12_tess_rules.h` | 细分规则头：拓扑换算、SPIR-V 执行模式读取、管线状态的两级判定与结果码 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c`、`.h` | 图形翻译入口接受外壳（3）与域（4）；补丁位置偏移的取出与交入；`d3d12_tess_info_from_spirv` 读细分信息 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxbc.c`、`.h` | DXBC 一路的翻译与 `PSG1` 部件的合成；DXBC 域段的输入控制点数契约 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_link.c`、`.h` | 五段链接 `d3d12_shader_link_gfx_stages`：补丁常量的对位与补丁位置偏移 |
| mesa 的 `src/panfrost/d3d12/d3d12_gfx_shader_key.h` | 变体键的阶段枚举（外壳 3、域 4）与补丁常量表 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c`、`src/panfrost/d3d12/d3d12_pipeline_gfx_check.c`、`d3d12_pipeline_gfx.h` | 外壳与域句柄的校验（`d3d12_pipeline_gfx_check.c`）、两级判定、能力判断、五段翻译与编译、`hs=`/`ds=`/`tess=` 建成行、缓存跳过、销毁与查询 |
| mesa 的 `src/panfrost/d3d12/d3d12_cmd_draw.c` | 补丁拓扑的换算与刷新、补丁控制点数的设置与不符原因、外壳与域句柄的绑定 |
| mesa 的 `src/panfrost/d3d12/d3d12_panvk_backend.h`、`d3d12_shader_panvk.c` | 后端表五段的编译、销毁与绑定，`cmd_set_patch_control_points` 的转接 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | 五段一次编译与链接、外壳输出 0 个控制点按 1 个编、能力拒绝 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_device.c` | 启用特性表的第 79、80 项与扩展 `VK_EXT_extended_dynamic_state2` |
| mesa 的 `src/panfrost/vulkan/panvk_vX_shader.c` | 细分之后的图元号：域段写补丁号、像素段一路的补丁号输出 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c`、`panvk_vX_cmd_gs.c` | 间接细分接几何链；细分链与几何链的派发 |
| mesa 的 `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c`、`panvk_cmd_buffer.h`、`panvk_vX_gpu_queue.c` | poly heap 每条 GPU 队列一块：分配、子队列上下文与命令流执行期取址 |
| mesa 的 `src/panfrost/d3d12/tests/dxil/`、`dxbc/` | 外壳与域的语料（`gfx_hs_*`、`gfx_ds_*` 六对）与生成脚本 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_tess_rules_test.c` 等 | 各入口的单测，逐项见 [testing.md](testing.md) |

## 本目录的文件

- [design.md](design.md)：五段编译与链接、补丁位置偏移的两端、细分信息的来源、管线状态的判定次序、补丁控制点数、因子的钳制与剔除、细分之后的图元号、间接细分接几何链、poly heap、与几何着色器和流输出的组合、设计选择。
- [reference.md](reference.md)：三个 DDI 入口、后端表各项、建成行与原因行原文、启用特性与扩展、规则头的结果码。
- [platform.md](platform.md)：运行时交来的字节码形式；开发板上的取值未确认，核对方法写在该文件。
- [testing.md](testing.md)：单测名与覆盖内容、探针十四项与 `vkgeom` 三项、开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）
被依赖：无
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 外壳段 | 图形管线状态里的 `hHullShader` 与它对应的着色器对象，程序头种类 3。空句柄表示没有 |
| 域段 | 图形管线状态里的 `hDomainShader` 与它对应的着色器对象，程序头种类 4。空句柄表示没有 |
| 成对 | 外壳与域两段都给或都不给。只有其中一段时 D3D 规定行为未定义，本驱动拒绝 |
| 补丁常量 | 外壳段每个补丁算一次、交给域段读的那组输出。DDI 签名的第三组：外壳是输出，域是输入 |
| 补丁控制点数 | 每个补丁的输入控制点个数（1～32）。补丁拓扑原值 33～64 各减 32 |
| 补丁位置偏移 | 域段翻译时补丁常量变量的起始位置号。外壳段翻完由翻译库计算，调用方交给域段的翻译 |
| 细分信息 | 域、划分、输出拓扑与输出控制点数，从译出的 SPIR-V 执行模式读 |
| IDVS | 索引驱动的顶点着色：硬件顶点阶段按细分器写出的索引逐域点执行域着色器的硬件变体 |
| poly heap | 细分三段与几何链共用的输出缓冲（每条 GPU 队列一块，64 MiB） |
| 程序散列 | 运行时在建着色器时给出的 `ShaderCodeHash`，16 字节；建成行写它的 32 位小写十六进制 |
