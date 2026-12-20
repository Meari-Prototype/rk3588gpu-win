# 解析与操作码表的设计

本文件写解析与操作码表的工作原理、流程与设计选择。

## 概述

解析器与着色器模型 4.0、4.1 共用同一份代码：`ShaderParse.c` 与 `ShaderParse.h`。4.x 的部分见[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/sm4/design.md)（`D3D-SHD-SM4`）的 `FETCH`、`OPTAB`、`CTRL`、`PARSE` 四节。本文件只写 5.0 与 11.1 加进去的部分。

一次解析的结果是一个 `struct Shader_opcode`：操作码编号、目的与源操作数、声明字段、`unsupported` 标志。`unsupported` 只表示解析失败，原因在 `Shader_parse_error` 返回的第一条里，翻译器据此丢掉整条着色器。解析成功的指令（含全部 5.0 指令）都交给翻译器的分派。

| 微模块 | 加到共用解析器上的部分 |
|---|---|
| `OPTAB` | 编号 113 起的操作码常量、表项与编译期核对 |
| `DCL` | 声明的控制位、尾部字段与保留位校验 |
| `OPND` | 5.0 新增的操作数类型与 0 分量的允许表 |
| `EXTOK` | 扩展记号链、资源维度与返回类型 |
| `LEN` | customdata 的总长与接口指令的长度 DWORD |

77 条语料逐条解析到末尾：游标停在 `header.size`；其中 76 条 `parser->error` 为空，`reject_double` 按计划记 `unsupported opcode`。用例在 `ShaderSM5_test.c` 的 `run_parse_only_tests`，判据归[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`）。

依赖的原因：

- 本模块没有模块外的依赖。输入是字节码的 token 流，操作码常量与格式定义取自 WDK 头，属 SDK 依据。与 4.x 共用的解析代码已经存在，本模块只在其上补 5.0 与 11.1 的表项与校验。

## D11-SM5-PARSE-OPTAB 操作码表与常量

### 触发条件

`Shader_parse_opcode` 解出操作码编号后按编号查表。常量在编译期核对。

### 流程

1. 头文件为 10.1 的保留项与 5.0、11.1、WDDM 1.3 的操作码各定义一个常量，数值照 WDK 头的同名枚举写，注释记 WDK 的行号。
2. 表 `opcode_info` 按编号下标初始化，列满 `D3D10_SB_NUM_OPCODES` 项。5.0 起的表项用两个宏写：`OP5` 提供目的与源个数和控制位标志，`OP5R` 另提供一句回错原因。
3. 编译期用 126 条静态断言核对：124 条把每个常量与 WDK 枚举名同值比对，另 2 条核对表长与表尾。
4. 查表时核对四件事：编号是否超出表尾、表项名字是否为空、表项类型是否与编号一致、目的与源个数是否超上限。任一项不成立就写原因并按长度跳过。
5. 表项有回错原因时写 `unsupported opcode <名字> (<编号>) in <阶段>_<主>_<次>: <原因>`，置 `unsupported`，游标按长度前进。
6. 其余表项填完操作数与声明字段后交给翻译器。编号 113 起的操作码由翻译器的 5.0 分派入口翻译，外壳的前后钩子与 4.x 的指令走同一个指令收尾。

### 约束

- 常量按 WDK 的来源分四组前缀：`DX10_SM5_`、`DX11_SM5_`、`DX11_1_SM5_`、`DXWDDM1_3_SM5_`。四个别名把参考实现的短名字接到 WDK 名上，翻译代码按别名写。
- 表项的名字用 WDK 的枚举名，日志可以直接与 SDK 对照。
- 分派翻不了的 5.0 指令由分派入口写原因，解析层不为它置 `unsupported`。

## D11-SM5-PARSE-DCL 声明字段

### 触发条件

查表通过后，`Shader_parse_opcode` 读这条指令的第一个 DWORD 与操作数之后的尾部 DWORD。

### 流程

1. 第一个 DWORD 的控制位按操作码分支读：UAV 声明的维度与 `glc` 标志、结构化 UAV 的计数标志、全局标志的 8 个位、`sync` 的四个范围位。
2. 尾部 DWORD 按操作码读：`dcl_thread_group` 的三个维度、`dcl_tgsm_raw` 的字节数、`dcl_tgsm_structured` 的结构步长与结构个数、结构化声明的结构步长。
3. 结构化共享内存的字节数按结构步长乘结构个数计算。相乘溢出时回错，不写字节数。
4. 保留位在解析时校验：UAV 声明的第 22～17 位（结构化 UAV 的第 23 位是计数标志）、线程组与共享内存声明的第 23～11 位、全局标志与 `sync` 的第 23～19 位。置位就回错并写掩码。
5. 字段填进 `struct Shader_opcode`：声明类的字段在 `specific` 联合里，结构化步长、`glc` 与计数标志在联合之外。

### 约束

- 维度、`glc`、计数标志与结构步长在同一时刻都要有效，因此后三个放在联合之外。
- 全局标志的保留位只在 5.0 起校验。4.x 的着色器不校验，保持已上板路径的结果。
- 声明总量超过 32 KiB、线程组超过硬件上限这类语义检查在翻译层，本模块只填字段。

## D11-SM5-PARSE-OPND 操作数类型

### 触发条件

`Shader_parse_opcode` 每读一个操作数，`parse_operand` 解出类型与分量个数之后调用 `check_operand`。

### 流程

1. `check_operand` 先核对类型值不超过 `D3D11_SB_OPERAND_TYPE_CYCLE_COUNTER`，再核对每一维的下标表示是立即数、相对、立即数加相对之一。
2. 源操作数的分量个数为 0 时，`operand_type_is_zero_component` 核对类型在允许表里。表里含 5.0 新增的可读写资源与组内共享内存，以及 11.x 的函数体、函数表、接口与 `this`。
3. 其余分量个数按 4 分量与 1 分量两条路填分量来源。5.0 的操作数不改变填法。

### 约束

- 类型值到 41（模板参考值输出 `oStencilRef`，D3D12 版令牌头定义）为止，42 以上回错并写类型值。
- 下标表示的 64 位两种没有实现，回错并写表示编号。下标表示字段只有两位，SDK 头的 `IMMEDIATE64_PLUS_RELATIVE`（4）编码时被截成两位，与 0 同形。
- 操作数的拆解、相对下标的形式与立即数的读取与 4.x 共用，见 `D3D-SHD-SM4` 的 `PARSE` 一节。

## D11-SM5-PARSE-EXTOK 扩展记号与资源类型

### 触发条件

指令第一个 DWORD 的 [31] 置位时，`Shader_parse_opcode` 在操作数之前调用 `parse_extended_opcode_tokens`。资源与 UAV 的声明另在尾部读一个返回类型 DWORD。

### 流程

1. 每个记号读一个 DWORD，[31] 表示后面还有一个。记号个数超过 `D3D11_SB_MAX_SIMULTANEOUS_EXTENDED_OPCODES`（3）时回错。
2. 记号类型 0（EMPTY）只计数。类型 1（SAMPLE_CONTROLS）读 u、v、w 三个 4 位有符号纹理偏移，存进 `imm_texel_offset`。
3. 类型 2（RESOURCE_DIM）读资源维度与结构步长，置 `has_ext_resource_dim`。类型 3（RESOURCE_RETURN_TYPE）读四个 4 位返回类型，置 `has_ext_return_type`，再按 `check_resource_return_types` 校验。
4. `check_resource_dimension` 只接受缓冲到结构化缓冲之间的维度。维度 0 与更大的保留值回错，原因里写 `undefined` 或 `reserved`。
5. `check_resource_return_types` 接受 `UNORM` 到 `DOUBLE` 之间的值与 `UNUSED`。`CONTINUED` 与更大的保留值回错。

### 约束

- 取数指令的 `ld`、`gather4`、`bufinfo` 会携带两到三个记号。资源维度供翻译时选纹理目标，返回类型供翻译时选分量类型。
- 记号的类型无法识别、记号被指令长度截断时回错，原因写操作码名字与编号。
- 声明里的维度与返回类型只在 5.0 起校验。4.x 的 `dcl_resource` 保持原样。

## D11-SM5-PARSE-LEN 指令长度的两种特殊形式

### 触发条件

`Shader_parse_opcode` 读到 customdata 块，或读到 `dcl_function_body`、`dcl_function_table`、`dcl_interface`、`fcall` 且操作码记号的 [31] 置位。

### 流程

1. customdata 的第二个 DWORD 是含头两个 DWORD 在内的总长，最小为 2，各类相同 [SDK: um/d3d11TokenizedProgramFormat.hpp:652-668]。长度小于 2 或越过程序末尾时回错写取值，游标放到末尾。
2. 立即数常量缓冲复制数据交给翻译器；注释、调试信息、不透明数据、着色器消息与 9 级的裁剪平面映射按总长跳过，不回错。dxbc-spirv 对这几类同样只跳过 [参考: ext-src/dxbc-spirv/dxbc/dxbc_converter.cpp:661-665]。
3. 四条接口指令的 [31] 置位时，下一个 DWORD 是实际的指令长度（7 位的长度字段放不下时用），不是扩展操作码记号 [SDK: um/d3d11TokenizedProgramFormat.hpp:2149-2153、:2167-2171、:2189-2193、:2235-2239]。长度小于 2 时回错。
4. 函数表的函数体号与接口的函数表号按个数堆分配，个数只受指令长度限制；`Shader_opcode_free` 释放。

### 约束

- 翻译器的接口状态对每张函数表与每个接口的列表另有 120 项的容量，超出时写原因回错（见[接口与动态链接](../interfaces/design.md)）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 不支持的操作码在解析时就回错 | 当外壳、域与接口的指令进入翻译循环时，4.x 的翻译表里没有这些下标。表项未初始化，翻译会发出错误的 TGSI。因此表项里有回错原因，解析时返回错误并按长度跳过。 | 在翻译层按操作码编号逐个判断 | `opcode_info` 的 `reject` 列（`ShaderParse.c`） |
| 5.0 的操作码常量另起一套名字，与 WDK 枚举名同值核对 | 当移植来的常量数值与 WDK 头不一致时，整张表会错位到别的指令上。症状与坏字节码相同。因此编译期逐个同值比对，不一致时编译失败。 | 代码里直接用 WDK 的枚举名 | `ShaderParse.c` 的 `static_assert` 段 `[SDK: um/d3d11TokenizedProgramFormat.hpp:262-411]` |
| `unsupported` 只表示解析失败，5.0 指令只经一条分派入口 | 当解析层用同一个标志同时表示"解析失败"与"待分派"时，翻译器要走两条分派路径，其中一条不调外壳的前后钩子：补丁阶段的第一条若是 5.0 指令，指令落在阶段打开之前；带下标的输出写拖到下一条指令之后才展开。因此只留一条入口与一个指令收尾。 | 解析层给已读懂的 5.0 指令另置待分派标志 | `ShaderTGSI.c` 的 `translate_sm5_opcode` |
| 双精度指令在解析层正常读，回错放翻译层 | 当解析层拒绝双精度操作码时，语料无法解析到末尾，“每条语料都解析完”的判据不成立。因此解析仍然读操作数，由翻译层统一写操作码名与编号。 | 解析层直接拒绝双精度操作码 | `opcode_info` 的双精度项（`ShaderParse.c`） |
| 保留位与返回类型的校验按主版本分流 | 当 4.x 的着色器也校验时，已上板路径的解析结果会变，回归无法与基线逐行比对。因此校验只对 5.0 起的着色器生效。 | 所有版本统一校验 | `Shader_parse_opcode` 的 `dcl_resource` 分支（`ShaderParse.c`） |
