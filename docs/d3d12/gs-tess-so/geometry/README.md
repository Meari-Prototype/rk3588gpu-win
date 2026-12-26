---
id: D12-GTS-GEOM
title: 几何着色器
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_shader_link.c
  - mesa:src/panfrost/d3d12/d3d12_gfx_shader_key.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx_check.c
  - mesa:src/panfrost/d3d12/d3d12_panvk_backend.h
  - mesa:src/panfrost/d3d12/d3d12_shader_panvk.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_test.c
---
# 几何着色器

带几何段的图形管线：几何着色器对象、图形阶段的翻译、两段对位的链接，以及 PanVK 一侧把几何段降成计算作业的一次编译（几何段随顶点、外壳、域与片元各段一起编，见[外壳与域着色器](../tessellation/README.md)）。

## 职责

- 负责：`pfnCreateGeometryShader` 与顶点、像素入口共用同一份实现，接受的程序头种类是几何（2）。对象保存代码副本、两组签名条目、根签名句柄、`Flags`、`ShaderCodeHash`、程序版本与种类；`pfnCalcPrivateShaderSize` 与 `pfnDestroyShader` 按同一种对象处理它。
- 负责：图形翻译入口接受像素（0）、顶点（1）与几何（2）三种阶段的程序；外壳（3）与域（4）两种阶段由同一份入口接受，归[外壳与域着色器](../tessellation/README.md)（`D12-GTS-TESS`）；网格（13）与放大（14）两种阶段也由同一份入口接受，归[网格与放大着色器](../../advanced/mesh-shaders/README.md)（`D12-ADV-MESH`）。
- 负责：三段链接（`d3d12_shader_link_gfx_with_geometry`）。顶点输出对几何输入、几何输出对像素输入分两段对位，几何键记几何的输入与输出两组表，两段的条数分开统计。几何段为空时，结果与两段的 `d3d12_shader_link_gfx` 相同。
- 负责：把各段的翻译结果交给后端表的 `gfx_shader_compile`，一次编译并链接。几何段存在时传入几何码流、大小与入口名，并取得几何句柄；`gfx_shader_destroy` 与 `cmd_bind_gfx_shaders` 都收几何句柄。
- 负责：图形管线状态在有几何段时按内部设备的图形能力 `geometry_shader` 判断能否建成。能力为假时返回 `E_NOTIMPL` 并写原因。有几何段时链接、翻译与编译都携带几何段，对象记几何句柄，建成行写 `gs=<程序散列>` 或 `gs=none`。
- 不负责：外壳与域着色器的接线。归[外壳与域着色器](../tessellation/README.md)（`D12-GTS-TESS`）：三种细分入口、细分规则头、管线状态的判定与补丁拓扑的绘制都在该模块；几何段与细分段的组合（细分输出作几何段输入、细分之后的图元号）也归该模块。
- 不负责：流输出的声明、捕获窗口、填充大小与统计。归[流输出](../stream-output/README.md)（`D12-GTS-SO`）：带流输出的着色器对象由该模块的两个入口建出，声明在那里换算成流输出表。本模块只说明几何段可以带流输出声明，表按几何段的输出签名计算并加在几何段上。
- 不负责：网格与放大着色器。两者的建着色器入口、管线状态与绘制归[网格与放大着色器](../../advanced/mesh-shaders/README.md)（`D12-ADV-MESH`）。
- 不负责：视口个数、多视口能力位、裁剪与剔除距离。归[多视口与裁剪距离](../viewports-clip/README.md)（`D12-GTS-VPCLP`）。
- 不负责：几何程序声明的输入图元、最大输出顶点数与输出拓扑。这些由程序头与译出的 SPIR-V 执行模式给出，前端不另算；`SV_ViewportArrayIndex` 与 `SV_RenderTargetArrayIndex` 的输出由翻译库发出。

步骤与理由见 [design.md](design.md)。接口与日志行见 [reference.md](reference.md)。测试见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader.c`、`.h` | 四种种类共用的建拆入口，包括 `d3d12_shader_create_geometry` |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | `pfnCreateGeometryShader` 装进设备核心表 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c`、`.h` | 图形翻译入口接受的三种阶段、几何段的失败与拒绝 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_link.c`、`.h` | 三段链接、几何键与两段的条数 |
| mesa 的 `src/panfrost/d3d12/d3d12_gfx_shader_key.h` | 变体键的阶段枚举（几何为 2） |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c`、`src/panfrost/d3d12/d3d12_pipeline_gfx_check.c`、`d3d12_pipeline_gfx.h` | 几何句柄的校验（`d3d12_pipeline_gfx_check.c`）、能力判断、三段翻译与编译、`gs=` 建成行、销毁与查询 |
| mesa 的 `src/panfrost/d3d12/d3d12_panvk_backend.h`、`d3d12_shader_panvk.c` | 后端表 `gfx_shader_compile`、`gfx_shader_destroy`、`cmd_bind_gfx_shaders` 的几何参数 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | 一至五段的一次编译与链接、几何段的能力拒绝、按段销毁 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_shader.h`） | "图形着色器"一节：编译入口、摘要与销毁入口 |
| mesa 的 `src/panfrost/d3d12/tests/dxil/`、`dxbc/` | 几何着色器语料（`gfx_gs_passthrough`、`gfx_gs_point_quad`、`gfx_gs_viewport`、`gs_5_0`）与生成脚本 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_test.c` 等 | 各入口的单测，逐项见 [testing.md](testing.md) |

## 本目录的文件

- [design.md](design.md)：三段编译与链接、几何段经 PanVK 的计算模拟、启用特性的影响、几何段的语义与边界、设计选择。
- [reference.md](reference.md)：建拆入口、翻译入口、链接函数与结果结构、后端表的几何参数、返回码与日志行。
- [testing.md](testing.md)：单测名与覆盖内容、开发板上要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）
被依赖：无
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 几何段 | 图形管线状态里的 `hGeometryShader` 与它对应的着色器对象。空句柄表示管线没有几何着色器 |
| 三段 | 顶点、几何与片元三个阶段。几何段与片元段都可以缺席，此时编译的段数为 2 或 1 |
| 几何键 | 变体键的一份，阶段为 2，记几何着色器的输入与输出两组表 |
| 程序散列 | 运行时在建着色器时给出的 `ShaderCodeHash`，16 字节；建成行写它的 32 位小写十六进制 |
| 计算模拟 | PanVK 把几何段降成计算作业执行的路径（`panvk_nir_lower_gs.c`） |
