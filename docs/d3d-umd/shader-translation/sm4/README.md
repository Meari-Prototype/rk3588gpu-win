---
id: D3D-SHD-SM4
title: 着色器模型 4.0 与 4.1
paths:
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.h
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_priv.h
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/Shader.h
  - mesa:src/gallium/frontends/d3d10umd/ShaderDump.cpp
  - mesa:src/gallium/frontends/d3d10umd/ShaderDump.h
  - mesa:src/gallium/auxiliary/nir/tgsi_to_nir.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_test.c
---
# 着色器模型 4.0 与 4.1

把 D3D 的着色器模型 4.0 与 4.1 字节码经 TGSI 翻译成 NIR，再由 panfrost 编译；无法翻译时返回错误。

## 职责

- 负责：收下顶点、像素和几何三个阶段的字节码，拆成一条条指令，翻译成 TGSI，再由 gallium 建 pipe 着色器。
- 负责：把 D3D 的寄存器、寻址方式、流控和指令翻译成 TGSI 能表达的形式。
- 负责：补 `tgsi_to_nir` 里前端会发出、mesa 上游没有的指令与寻址形式。
- 负责：支持着色器模型 4.1 新增的四条指令、输出掩码、逐采样插值和逐采样取数。
- 负责：无法翻译时记录原因、把字节码落盘，并向运行时报告建着色器失败。
- 不负责：着色器模型 5.0 新增的指令、声明和对应的 NIR 补充，归[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）。
- 不负责：NIR 之后的 Mali 指令生成与调度，归[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）。
- 不负责：几何着色器的模拟执行与流输出的数据流，归[几何着色器与流输出](../../gs-so/README.md)（`D3D-GSSO`）。本模块只把几何着色器字节码翻译成 NIR 几何着色器。
- 不负责：着色器资源视图、采样器对象和常量缓冲的内容与绑定，归[管线状态](../../pipeline/state/README.md)（`D3D-PIPE-STATE`）与[资源与格式](../../resources/README.md)（`D3D-RES`）。本模块只声明着色器用到哪些槽。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 取指与长度 | `D3D-SHD-SM4-FETCH` | 从头部定出字节码的边界，按长度逐条取出指令，推进游标，记下第一条失败原因 | `ShaderParse.c` 的 `Shader_parse_init`、`Shader_parse_opcode` 的头部、长度与末尾校验段、`shader_stage_name`、`shader_parse_error`、`Shader_parse_error` |
| 操作码表与查表 | `D3D-SHD-SM4-OPTAB` | 维护操作码表，按编号查名字、目的与源个数和错误原因，表外的编号与坏表项返回错误 | `ShaderParse.c` 的 `struct dx10_opcode_info`、操作码表 `opcode_info` 的 4.x 项与 `static_assert` 表项校验、`Shader_parse_opcode` 的查表与表项校验段 |
| 控制位与声明字段 | `D3D-SHD-SM4-CTRL` | 按表项的标志读控制位，按目的与源个数填充操作数，读声明的尾部字段 | `ShaderParse.c` 的 `Shader_parse_opcode` 的控制位段、目的与源操作数填充段、声明尾部字段段 |
| 操作数解析 | `D3D-SHD-SM4-PARSE` | 拆出每个操作数的类型、分量选择、下标表示和下标值，校验坏输入 | `ShaderParse.c` 的 `read_token`、`parse_operand`、`parse_relative_operand`、`parse_index`、`parse_operand_index`、`check_operand`、`check_resource_dimension`、`check_resource_return_types`、`Shader_opcode_free` |
| 寄存器与语义映射 | `D3D-SHD-SM4-REGS` | 把 D3D 的寄存器号、系统值名和插值模式换算成 `ureg` 的寄存器 | `ShaderTGSI.c` 的 `dcl_base_input`、`dcl_base_output`、`dcl_vs_input`、`dcl_gs_input`、`dcl_sgv_input`、`dcl_siv_input`、`dcl_ps_input`、`dcl_ps_sgv_input`、`dcl_ps_siv_input`、`translate_system_name`、`translate_interpolation`、`translate_interp_location`、`translate_semantic_index`、`swizzle_reg`、`is_depth_output_type`、`get_sample_mask` |
| 声明与输出映射 | `D3D-SHD-SM4-DECL` | 处理 `dcl_*` 指令，声明寄存器、资源维度、几何着色器属性，填输出映射表 | `ShaderTGSI.c` 的 `Shader_tgsi_translate` 的 `DCL_*` 分支、`trans_dcl_ret_type`、`translate_resource_dimension`、`raster_sample_count` |
| 操作数与寻址 | `D3D-SHD-SM4-OPER` | 把解析出的操作数换成 `ureg` 的源和目的寄存器，支持三种下标表示 | `ShaderTGSI.c` 的 `translate_relative_operand`、`translate_operand`、`translate_src_operand`、`translate_dst_operand`、`translate_indexable_temp`、`translate_input_indirect` |
| 指令分派与展开 | `D3D-SHD-SM4-ALU` | 按翻译表一条对一条发指令，把需要展开的指令发成几条 TGSI | `ShaderTGSI.c` 的 `opcode_xlate` 表、`expand_unary_to_scalarf`、`Shader_tgsi_translate` 的算术与转换分支和默认分派 |
| 采样与取数指令 | `D3D-SHD-SM4-TEX` | 翻译 `sample` 一族、`ld`、`ld_ms`、`resinfo` 和 4.1 的四条新指令 | `ShaderTGSI.c` 的 `sample_ureg_emit`、`resource_src_noswizzle`、`texture_dim_from_tgsi_target`、`Shader_tgsi_translate` 的取数与 4.1 分支 |
| 流控与调用 | `D3D-SHD-SM4-FLOW` | 翻译条件、循环、switch、标号与调用，翻译几何着色器的发射与切断 | `ShaderTGSI.c` 的 `Shader_tgsi_translate` 的流控分支和标号配对、`Shader_add_call`、`Shader_add_label`、`operand_is_scalar`；`tgsi_to_nir.c` 的 `ttn_scan_switch`、`ttn_cont_flag`、`ttn_jump_wrapped` 和 switch 分支 |
| 采样在 NIR 的落地 | `D3D-SHD-SM4-NTEX` | 把 D3D 风格的采样、视图信息和 4.1 的指令落成 NIR 纹理与内在指令 | `tgsi_to_nir.c` 的 `ttn_sample`、`get_sview_var`、`get_bare_sampler_var`、`ttn_sviewinfo`、`ttn_sview_samples`、`ttn_sample_info`、`ttn_sample_pos` |
| 输入与几何着色器在 NIR 的落地 | `D3D-SHD-SM4-NINP` | 补输入寄存器的相对读、立即数数组的相对读和几何着色器的输入与发射 | `tgsi_to_nir.c` 的 `ttn_input_indirect`、`ttn_src_for_indirect`、`ttn_imm_array`、几何着色器输入声明与读取、`EMIT` 与 `ENDPRIM` 分支 |
| 建、绑与毁的入口 | `D3D-SHD-SM4-ENTRY` | 接收字节码、建 pipe 着色器、绑定与销毁，按需绑定采样数常量缓冲 | `Shader.cpp` 的 `CreateVertexShader`、`CreatePixelShader`、`CreateGeometryShader`、`CreateGeometryShaderWithStreamOutput`、`VsSetShader`、`PsSetShader`、`GsSetShader`、`DestroyShader`、`CreateEmptyShader`、`DeleteEmptyShader`、`ShaderStoreTranslationInfo`（记下翻译元数据 `Shader_tgsi_info` 的 `uses_raster_cb`）、`RasterCbBind`、`RasterCbForShader`、`RasterCbUpdate` |
| 失败与字节码落盘 | `D3D-SHD-SM4-FAIL` | 记录第一条失败原因，把字节码落盘，向运行时报告失败 | `Shader.cpp` 的 `ShaderCreateFailed`；`ShaderDump.cpp` 的 `dx10_shader_fatal`、`dx10_shader_dump_save`、`dx10_shader_dump_failure`；`ShaderTGSI.c` 的 `shader_fatal_message` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/ShaderParse.c`、`ShaderParse.h` | 拆字节码的 token 流：操作码表、操作数、下标、声明字段 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/ShaderTGSI.c`、`ShaderTGSI_priv.h` | 逐条翻译成 TGSI（`ureg`）、寄存器映射、4.1 的新指令 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/Shader.cpp`、`Shader.h` | DDI 入口：建、绑、毁着色器，失败上报 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/ShaderDump.cpp`、`ShaderDump.h` | 失败原因与字节码落盘 |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c` | TGSI 到 NIR，本项目补的部分见 [design.md](design.md) 的 `D3D-SHD-SM4-NTEX` 与 `D3D-SHD-SM4-NINP` |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/` | 上游的 `ureg`、`tgsi_scan`、`tgsi_dump`，本模块按上游接口使用 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_test.c` | 主机单元测试与离线普查工具 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[几何着色器与流输出](../../gs-so/README.md)（`D3D-GSSO`）、[着色器模型 5.0 翻译](../../../d3d11/sm5/README.md)（`D11-SM5`）
<!-- docs-tree:deps:end -->

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 每个微模块的触发条件与流程，寄存器与寻址的换算，设计选择 |
| [reference.md](reference.md) | 对外接口、开关、日志行、上限、失败后的对象状态 |
| [platform.md](platform.md) | D3D 运行时、dwm 与 Mali-G610 对本模块的要求 |
| [testing.md](testing.md) | 主机单元测试、离线普查工具、开发板测试、验证记录 |
| [troubleshooting.md](troubleshooting.md) | 栈溢出、进程终止、着色器创建失败的现象与处理 |
