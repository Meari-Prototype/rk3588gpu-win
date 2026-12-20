---
id: D12-GSH-DBSPV
title: DXBC 翻译接入
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader_dxbc.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxbc.h
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.c
  - mesa:src/panfrost/d3d12/d3d12_shader_dxil.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline.c
  - mesa:src/panfrost/d3d12/d3d12_pipeline_gfx.c
  - mesa:src/panfrost/d3d12/tests/dxbc/gen_dxbc_corpus.py
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_dxbc_test.c
---
# DXBC 翻译接入

把 DXBC 令牌流译成 SPIR-V。着色器对象只存令牌流与两组 DDI 签名条目，翻译库的 DXBC 入口要的是 DXBC 容器，因此翻译前由本模块合成一个临时容器，取到解析结果之后的步骤与 DXIL 完全相同（同一份代码、同一套选项、同一份根签名设置与四个重映射回调）。翻译库是 [DXIL 转 NIR](../../shaders/dxil-to-nir/README.md) 也在用的 dxil-spirv，其中的 dxbc-spirv 前端负责把 SM 4/5 的令牌流转成翻译库的模块；并入方式与版本见 [DXIL 翻译库的接入](../../shaders/dxil-spirv/README.md)。

- 代码在 mesa 的 `src/panfrost/d3d12/d3d12_shader_dxbc.c`、`.h`（合成容器与两个阶段的入口）与 `d3d12_shader_dxil.c`（两条字节码共用的那一段）。

DXBC 令牌流与容器的格式、DDI 签名条目合成签名部件的规则归 [DXBC 容器与签名](../dxbc-container/README.md)（`D12-GSH-DXBC`）。本模块只做翻译：把令牌流与那两份部件装进容器，交翻译库，再走与 DXIL 相同的转换步骤。

## 职责

- 负责：合成临时 DXBC 容器。`d3d12_shader_dxbc_build` 把令牌流与 `d3d12_dxbc_signature_write` 写出的 `ISG1`、`OSG1` 部件装进一个容器（头 32 字节、三份部件的偏移表、两份签名部件、程序数据部分；程序数据的标签按令牌流主版本取 `SHEX` 或 `SHDR`，头里的摘要写 DDI 的 `ShaderCodeHash`）。容器在堆上分配，翻译结束即释放，不进着色器对象。
- 负责：计算阶段的翻译入口 `d3d12_shader_dxbc_translate` 与图形阶段（顶点、像素）的翻译入口 `d3d12_shader_dxbc_translate_gfx`。前者与计算阶段的 DXIL 入口 `d3d12_shader_dxil_translate` 同形，后者与图形阶段的 DXIL 入口 `d3d12_shader_dxil_translate_gfx` 同形（多带像素阶段的两个输出选项），两者都多带着色器对象的内容（两组签名条目）。字节码不是 DXBC、程序种类与入口不符、缺少签名条目时拒绝并写原因。
- 负责：解析之后的共用部分。转换器的建立、通用选项、根签名设置、四个重映射回调、顶点输入的位置号回调（回输入寄存器号）、SPIR-V 与入口名的提取、计算工作组的三维、失败行与落盘，全部与 DXIL 走同一份代码（`d3d12_shader_dxil_translate_dxbc` 与 `d3d12_shader_dxil_translate_dxbc_gfx` 是两个阶段的 DXBC 入口转交进来的那两条）。
- 负责：失败行与落盘。失败行与 DXIL 同格式，另写 `bytecode=DXBC`、SM 版本与翻译库的第一条错误；落盘开关打开时写这次合成的容器（`<哈希>.dxbc`），DXIL 写整段程序（`<哈希>.dxil`），两者都另写 SPIR-V。
- 不负责：令牌流与容器的识别、着色器对象收 DXBC、签名部件的合成。归 [DXBC 容器与签名](../dxbc-container/README.md)。
- 不负责：图形阶段的系统值检查。图形管线状态在翻译之前按 DDI 条目的 `SystemValue` 调 `d3d12_shader_dxil_check_gfx_sysvals`，DXIL 与 DXBC 同一张表（[像素着色器的系统值](../ps-sysvals/README.md)）。
- 限制：开发板上运行时把 SM 5.x 转成 DXIL 再交，本模块的 DXBC 翻译在开发板上没有被调到（[DXBC 容器与签名的 platform.md](../dxbc-container/platform.md)）；识别对令牌流与容器两种形式都收，翻译只看令牌流。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxbc.c` | `d3d12_shader_dxbc_build`（合成临时容器）、`d3d12_shader_dxbc_free`、两个阶段的入口 `d3d12_shader_dxbc_translate` 与 `d3d12_shader_dxbc_translate_gfx` |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxbc.h` | 上面四个函数的声明与拒绝条件 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.c` | `translate_impl`：按字节码种类取解析结果（DXIL 直接解析，DXBC 合成容器后走翻译库的 DXBC 入口），之后是两条字节码共用的步骤；DXBC 的失败行与 `.dxbc` 落盘；图形阶段的系统值检查 `d3d12_shader_dxil_check_gfx_sysvals`（两种字节码同一张表，由图形管线状态在翻译之前调） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_dxil.h` | `d3d12_shader_dxil_translate_dxbc` 与 `d3d12_shader_dxil_translate_dxbc_gfx`（DXBC 入口转交进来的共用驱动） 的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline.c` | 计算管线状态按着色器对象的字节码种类选翻译入口；翻译带上着色器对象的内容（DXBC 合成容器要用两组签名条目） |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_gfx.c` | 图形管线状态的两段各按字节码种类选入口：DXIL 用 `d3d12_shader_dxil_translate_gfx`，DXBC 用 `d3d12_shader_dxbc_translate_gfx` |
| mesa 的 `src/panfrost/d3d12/tests/dxbc/` | 语料的 HLSL 与生成脚本 `gen_dxbc_corpus.py`（fxc 编出，参数 `--fxc`） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_dxbc_test.c` | 两个阶段的翻译单测（套件 `d3d12`，名称 `D12-GSH-DBSPV`） |

## 本目录的文件

- [design.md](design.md)：为什么合成临时容器、容器里放什么、与 DXIL 共用的那一段的边界、图形入口的签名与顶点输入的位置号回调、DXBC 的系统值检查、拒绝、失败行与落盘。
- [reference.md](reference.md)：四个函数（合成容器、释放、两个阶段的入口）的接口、拒绝条件、日志行与落盘开关。
- [testing.md](testing.md)：两个阶段的单测用例与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
<!-- docs-tree:deps:end -->
