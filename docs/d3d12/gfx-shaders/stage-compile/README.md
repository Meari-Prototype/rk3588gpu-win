---
id: D12-GSH-COMP
title: 图形阶段编译
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader.c
  - mesa:src/panfrost/d3d12/d3d12_shader.h
  - mesa:src/panfrost/d3d12/d3d12_dxil_program.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_trace.c
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_pipeline_trace_test.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.h
  - mesa:src/panfrost/d3d12/d3d12_gfx_shader_key.h
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c
  - mesa:src/panfrost/vulkan/panvk_d3d12_gfx_shader.c
  - mesa:src/panfrost/vulkan/panvk_d3d12.h
  - mesa:src/panfrost/vulkan/panvk_d3d12_api_shader.h
  - mesa:src/panfrost/d3d12/tests/d3d12_gfx_shader_compile_test.c
---
# 图形阶段编译

顶点、几何与像素三种图形阶段的着色器对象，以及这三种阶段的签名副本。

运行时在 `RK_D3D12_LEVEL=11_0` 上建设备时建一个图形管线，其中的顶点着色器经 `pfnCalcPrivateShaderSize` 与 `pfnCreateVertexShader` 建成。本模块负责这两个入口，以及对应的像素入口与销毁入口：按程序头的种类校验、复制整段代码与两组签名条目、写建成行。着色器对象只保存输入，不翻译。

图形阶段的翻译入口 `d3d12_shader_dxil_translate_gfx` 也在本模块的范围里：阶段按程序头的种类选（像素 0、顶点 1、几何 2、外壳 3、域 4、网格 13、放大 14；外壳与域两段的补丁位置偏移与细分信息归[外壳与域着色器](../../gs-tess-so/tessellation/README.md)，网格段的两组签名与放大段的标准签名归[网格与放大着色器](../../advanced/mesh-shaders/README.md)），计算阶段仍走原来的 `d3d12_shader_dxil_translate`，两者共用同一套翻译选项。变体键给出阶段输入输出的位置号表，同时是编译结果的缓存键。资源按根签名映射：缓冲类与纹理见[资源访问降低](../../shaders/resource-lowering/README.md)，采样器与可见性匹配见[图形资源访问降低](../gfx-lowering/README.md)；映射失败按翻译失败处理。不处理的系统值仍在翻译前写原因拒绝，原因串与返回码的区分见 [reference.md](reference.md) 的"返回码"。翻译库本身的调用与通用选项归 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md)。

图形阶段的翻译、编译与阶段链接不在本模块的着色器对象里做。翻译归 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md)，PanVK 一侧的编译归 [编译接入](../../shaders/compile-hook/README.md)，顶点输出与像素输入的对位归[阶段链接与插值](../linkage/README.md)，顶点输入的元素表归[顶点输入](../input-layout/README.md)。图形管线状态的组装归图形管线状态（`D12-PSO`）。

## 职责

- 负责：`pfnCalcPrivateShaderSize` 按程序头的种类接受像素（0）、顶点（1）、几何（2）、计算（5）与放大（14），回答着色器对象的私有内存字节数（对象头、按 8 字节取整的代码字节数、两组签名条目的副本）。网格（13）由 `pfnCalcPrivateMeshShaderSize` 按网格范围算。其余种类写原因并返回 0。
- 负责：`pfnCreateVertexShader`、`pfnCreatePixelShader` 与 `pfnCreateGeometryShader` 校验程序头与入口种类、复制整段代码与两组签名条目、记下根签名句柄、`Flags`、`ShaderCodeHash`、程序版本与种类，写一行建成行，并把存活着色器数加一。
- 负责：拒绝经核心层回调 `pfnSetErrorCb` 交给运行时：程序头被拒绝、入口种类与程序头种类不符、签名条目数与指针不符时回 `E_INVALIDARG`，`LibraryReference.hLibrary` 非空时回 `E_NOTIMPL`。
- 负责：`pfnDestroyShader` 各阶段共用；对象没有建成标记时只写原因，不改计数。
- 负责：图形阶段的翻译入口 `d3d12_shader_dxil_translate_gfx` 与翻译选项：照 vkd3d-proton 只装只回起始行的顶点输入回调，不装阶段输入输出回调，位置号与分量号取翻译库按 DXIL 元数据起始行与起始列给出的缺省。`SV_Position` 发成 Vulkan 的内建变量，像素的 `SV_Target` 位置号是语义索引。
- 负责：图形阶段变体键的结构与比较函数（`d3d12_gfx_shader_key.h`）：阶段、拓扑类型是否为点、像素的两个输出选项、输入与输出两张表（只取 DDI 签名条目）。表由[阶段链接与插值](../linkage/README.md)填，摘要进图形管线状态对象，不写建成行。
- 负责：把翻译结果交给 PanVK 一侧的图形编译入口 `panvk_d3d12_internal_gfx_shader_compile`：七段（顶点、任务、网格、外壳、域、几何、片元）中给出的各段各译 NIR、一次编译并链接（顶点管线至多五段，网格管线为任务、网格与片元三段），摘要给出顶点段与片元段的二进制字节数与顶点段是否写点大小。缺席的段不编。入口的调用方是图形管线状态的组装。
- 负责：交给图形入口的程序不是像素、顶点、几何、外壳、域、网格与放大七种阶段时拒绝，`unsupported` 置真，管线状态据此返回 `E_NOTIMPL`；系统值的检查在图形管线状态里按 DDI 签名条目做（归 `D12-GSH-PSSV`）。资源按根签名映射（归 `D12-GSH-LOWER`），映射失败按翻译失败处理，不置 `unsupported`。
- 不负责：DXIL 程序到 SPIR-V 的通用翻译步骤、四个资源回调的映射规则与落盘开关。归 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md) 与[资源访问降低](../../shaders/resource-lowering/README.md)。
- 不负责：在内部逻辑设备上把 SPIR-V 编成 Mali 二进制的实现。归 [编译接入](../../shaders/compile-hook/README.md)；本模块只调用它的图形入口。
- 不负责：顶点输出与像素输入的寄存器对位、插值方式、裁剪与剔除距离。归[阶段链接与插值](../linkage/README.md)。
- 不负责：输入布局与顶点输入格式。归[顶点输入](../input-layout/README.md)。
- 不负责：图形管线状态的校验与组装。归图形管线状态（`D12-PSO`）。
- 不负责：外壳与域两种阶段的接线与网格、放大两种阶段的着色器对象。外壳与域的建着色器入口、细分规则头、管线状态的判定归[外壳与域着色器](../../gs-tess-so/tessellation/README.md)；网格与放大的建着色器入口、网格范围的两组签名与行数上限归[网格与放大着色器](../../advanced/mesh-shaders/README.md)。三组入口的对象与私有内存用本模块的同一份实现。

步骤与理由见 [design.md](design.md)。接口、日志行与计数见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader.c` | 着色器对象的十四个设备核心表项、程序头与入口种类的校验、私有内存的布局、签名条目的复制、拒绝与建成行 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader.h` | 着色器对象与内容结构的声明、各建着色器入口与查询函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_dxil_program.h` | 程序头的纯函数：种类、着色器模型、位码魔数与长度 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | `d3d12_ddi_area_pipelines`：填着色器十四项与管线状态三项 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_trace.c`、`.h` | 参数行：代码两种头的解析、两组签名条目的逐条格式化 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_test.c` | 着色器对象的单测，含顶点、像素、几何、外壳、域、网格、放大、带流输出与 DXBC 对象 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_pipeline_trace_test.c` | 参数行的单测，含签名条目的逐条格式 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | 七种图形阶段的翻译入口、阶段回调、系统值的识别与拒绝；计算路径的共用选项 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.h` | `d3d12_shader_dxil_translate_gfx`、结果结构的 `stage` 与 `unsupported` |
| mesa 的 `src/panfrost/d3d12/d3d12_gfx_shader_key.h` | 变体键的结构与比较函数（纯数据） |
| mesa 的 `src/panfrost/d3d12/tests/dxil/` | 图形阶段的 HLSL 语料（顶点五份、几何三份、像素九份）与生成脚本 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_dxil_test.c` | 三种阶段的翻译、变体键与拒绝的单测 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | PanVK 一侧的七段编译与链接入口、按段销毁入口、失败原因行 |
| mesa 的 `src/panfrost/vulkan/panvk_d3d12.h`（本模块的节在子头 `panvk_d3d12_api_shader.h`） | "图形着色器"一节：编译入口、状态子集、摘要与销毁入口 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_gfx_shader_compile_test.c` | 七段中给出的各段编译的单测（假 kmod 设备，输入由图形阶段的翻译入口现译） |

## 本目录的文件

- [design.md](design.md)：为什么多种种类共用一个对象布局、私有内存与签名副本的布局、入口种类的核对、拒绝与返回码、签名条目的字段、图形阶段的位置号与 PanVK 一侧的七段编译与链接、点图元、不支持的写法、变体键、设计选择。
- [reference.md](reference.md)：各建着色器入口对照 DDI 的原型与结构、私有内存、返回码、日志行、参数行与计数，以及图形翻译入口与变体键的接口与拒绝。
- [testing.md](testing.md)：用例的输入与核对、改动的编译单元、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 着色器对象 | 运行时给的私有内存里的一个对象：对象头、代码副本与两组签名条目的副本。`pfnCreateVertexShader`、`pfnCreatePixelShader`、`pfnCreateGeometryShader` 或 `pfnCreateComputeShader` 建，`pfnDestroyShader` 拆 |
| 签名条目 | `D3D12DDIARG_SIGNATURE_ENTRY_0012`：系统值、寄存器号、分量掩码、分量类型与最小精度。运行时按寄存器描述着色器的输入与输出 |
| 签名的项数 | `D3D12DDIARG_STAGE_IO_SIGNATURES` 的 `NumInputSignatureEntries` 与 `NumOutputSignatureEntries`。一组签名是共用该签名的各阶段寄存器的并集，可以是某个着色器实际读写的超集 |
| 程序头 | DXIL 程序开头的 8 字节加 16 字节位码头：程序版本、以双字计的长度、`DXIL`、DXIL 版本、位码偏移与大小 |
| 入口种类 | 建着色器入口自己的阶段：`pfnCreatePixelShader` 收 0、`pfnCreateVertexShader` 收 1、`pfnCreateGeometryShader` 收 2、`pfnCreateComputeShader` 收 5、`pfnCreateMeshShader` 收 13、`pfnCreateAmplificationShader` 收 14、`pfnCalcPrivateShaderSize` 另收 14；外壳与域的入口收 3 与 4，归[外壳与域着色器](../../gs-tess-so/tessellation/README.md)；网格的范围归[网格与放大着色器](../../advanced/mesh-shaders/README.md) |
| 变体键 | 图形阶段翻译与编译的缓存键：阶段、拓扑类型是否为点、像素的两个输出选项、输入与输出的位置号表（外壳与域另带补丁常量一张表）。阶段取 0～4、13 与 14，分别对应像素、顶点、几何、外壳、域、网格与放大 |
| 位置号表 | 每个阶段输入或输出对应的 Vulkan location、component 与标志，由阶段链接按 DDI 签名与 DXIL 元数据计算 |
