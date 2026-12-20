# 翻译框架的设计

本文件写翻译框架的工作原理、流程与设计选择。

## 概述

D3D 的字节码在 `ShaderTGSI.c` 的翻译主体里逐条翻译。4.x 的指令按翻译表 `opcode_xlate` 一条对一条发出 TGSI。5.0 与 11.1 的指令不在那张表里，经独立文件的分派入口处理。本模块提供四样东西：一次翻译的全部状态、判定与分派入口、程序类型的放行与失败原因、翻译返回的元数据。

| 环节 | 做什么 | 失败时 |
|---|---|---|
| 头部放行 | 按程序类型建 `ureg` 程序，分配各子翻译文件的状态，或记下原因 | 释放全部分配，返回空 |
| 分派 | 编号 113 及以后传入 5.0 分派入口 | 记下原因，整条着色器作废 |
| 指令收尾 | 每条指令之后：标量输出与距离寄存器的值搬到输出，外壳的带下标输出写展开 | 第一次失败时把字节码转储进日志一次 |
| 收尾 | 补齐标号、核对 `ureg` 没有进入错误令牌、取 TGSI 令牌、填元数据 | 销毁 `ureg` 程序，返回空 |

依赖的原因：

- 依赖[解析与操作码表](../parse/README.md)（`D11-SM5-PARSE`）：翻译循环逐条取解析结果（`struct Shader_opcode`），分派与放行都以它为输入。哪些操作码回错由解析表的表项决定。没有解析层时翻译没有输入，本模块无法实现，也无法在开发板上验证。

## 翻译状态

### 内容

`ShaderTGSI_priv.h` 放共用的定义：

| 内容 | 用在哪 |
|---|---|
| `struct Shader_xlate` 与 `Shader_call`、`Shader_label`、`Shader_resource`、`Shader_clip_cull` | 翻译主体在栈上建一份，各子翻译文件按指针使用同一份 |
| `SHADER_MAX_*` 容量常量 | 临时寄存器、输入输出、常量缓冲、资源与采样器、可索引临时与立即数的上限 |
| 各子翻译文件的入口原型 | 外壳与域（`ShaderTGSI_hs.c`）、计算（`_cs.c`）、可读写资源（`_uav.c`）、接口（`_iface.c`）、5.0 指令（`_sm5.c`） |
| `Shader_tgsi_translate_dst`、`Shader_tgsi_translate_src` | 各指令组换算操作数 |
| `Shader_tgsi_fatal` 与 `SHADER_FATAL`、`SHADER_FATAL_FMT` | 唯一的失败入口 |

`struct Shader_xlate` 的子状态成员：

| 成员 | 类型（定义所在文件） | 由谁分配 |
|---|---|---|
| `hs` | `struct hs_xlate`（`ShaderTGSI_hs.c`） | `Shader_tgsi_hs_begin` |
| `cs` | `struct cs_xlate`（`ShaderTGSI_cs.c`） | `Shader_tgsi_cs_begin` |
| `uav` | `struct uav_xlate`（`ShaderTGSI_uav.c`） | `Shader_tgsi_uav_begin` |
| `iface` | `struct iface_xlate`（`ShaderTGSI_iface.c`） | `Shader_tgsi_iface_begin` |

### 约束

- 四个 `*_begin` 在建好 `ureg` 之后各调一次，用 `CALLOC_STRUCT` 分配并清零，返回 false 表示分配失败（原因已写）。子状态是平铺的数据，没有再挂别的分配。
- 临时寄存器表、两张可索引临时表、调用与标号表、四份子状态都在翻译主体唯一的出口 `xlate_release` 里释放。
- 各子翻译文件只经 `sx` 访问状态，不用线程局部变量。计数器映射表只经翻译返回的元数据（`Shader_tgsi_info::uav_counter_map`）交给建着色器入口。
- 子状态的类型只在各自的 `.c` 里定义，别的文件不能直接读字段；要交给建着色器入口的值经访问函数（`Shader_tgsi_hs_input_control_points`、`Shader_tgsi_cs_shared_bytes`、`Shader_tgsi_uav_counter_map_get`）取。

## 翻译入口与元数据

### 入口

| 入口（头文件） | 签名 | 用于 |
|---|---|---|
| `Shader_tgsi_translate`（`ShaderParse.h`） | `(code, output_mapping)` | 不要元数据的调用与手写字节码的单测 |
| `Shader_tgsi_translate_info`（`ShaderTGSI.h`） | `(code, output_mapping, info)` | 计算着色器与不带签名的建入口 |
| `Shader_tgsi_translate_sig`（`ShaderTGSI.h`） | `(code, output_mapping, D3D10DDIARG_STAGE_IO_SIGNATURES *, info)` | 顶点、几何、像素着色器 |
| `Shader_tgsi_translate_tess`（`ShaderTGSI.h`） | `(code, output_mapping, D3D11_1DDIARG_TESSELLATION_IO_SIGNATURES *, info)` | 外壳与域着色器 |

### 元数据

`struct Shader_tgsi_info`（`ShaderTGSI.h`）：建着色器入口除 TGSI 之外要记到着色器对象上的信息，都在这一次翻译里求出，入口不再另扫字节码或 TGSI。

| 字段 | 内容 |
|---|---|
| `input_control_points` | 外壳与域的 `dcl_input_control_point_count`，没有声明时为 0 |
| `uses_raster_cb` | 读 rasterizer 的采样数（`sampleinfo`、`samplepos` 取 rasterizer），绑定侧要给这个阶段绑常量缓冲槽 15 |
| `tgsm_bytes` | 组内共享内存（`g#`）各声明的总字节数 |
| `uav_counter_map[64]` | 追加与消耗计数器所在的着色器缓冲槽，未用为 `UAV_COUNTER_SLOT_NONE` |

- `info` 可以为 NULL。翻译开始时各项清零、映射表填 `UAV_COUNTER_SLOT_NONE`；只在翻译成功时填入实际的值。
- `Shader.cpp` 的 `ShaderStoreTranslationInfo` 把元数据记到着色器对象上（计数器映射表、`uses_raster_cb`、`tess_input_cp_count`、`register_mirrors`）。

## SM5 分派入口

### 触发条件

主翻译循环取到一条解析成功的指令后，先调 `Shader_tgsi_hs_before_opcode`（打开挂起的外壳补丁阶段），再按 `Shader_tgsi_opcode_is_sm5` 判断编号是否 113 及以上。

### 流程

1. 编号 113 及以上的指令只经 `translate_sm5_opcode`：外壳与域里的阶段标记、声明与实例数交 `Shader_tgsi_hs_opcode`，其余交 `Shader_tgsi_sm5_opcode`。
2. 解析层置了 `unsupported` 的指令写解析层的原因，不进分派。
3. 4.x 与 5.0 的指令之后都到同一个指令收尾：`flush_pending_outputs`（标量输出与距离寄存器）、`Shader_tgsi_hs_after_opcode`（外壳的带下标输出写），第一次出现失败原因时把字节码转储进日志一次。
4. 目的操作数是 `null` 时，`sm5_dst_operand` 返回空目的，指令不发。`tgsi_to_nir` 不接受空目的寄存器。

### 约束

- 分派入口只做分派与失败原因，不换算操作数，也不发出 TGSI。这些在各指令组里做。
- 双精度指令在分派入口回错，原因写操作码名与编号。

## 按程序类型放行

### 触发条件

`Shader.cpp` 与 `Compute.cpp` 的建着色器入口调用翻译入口。翻译主体在解析头部之后、进入翻译循环之前放行。

### 流程

1. PS、VS、GS 建对应的 `MESA_SHADER_*` 程序，版本不限制。
2. CS 接受 4.0、4.1 与 5.0。别的版本写 `compute shader <主>.<次> is not supported (4.0, 4.1 and 5.0 only)`。
3. HS 与 DS 只接受主版本 5。别的版本写 `<阶段> shader <主>.<次> is not supported (5.0 only)`。
4. 其它类型写 `unsupported shader program type <值>`。
5. 失败时把字节码转储一次，释放全部分配后返回空。

### 约束

- 头部失败与翻译中途失败都返回空，由建着色器入口经 `pfnSetErrorCb` 上报。

## 失败原因

### 流程

1. 失败只经 `Shader_tgsi_fatal`：已有原因时直接返回，不再写日志；否则按 printf 格式在栈上拼好原因，交 `dx10_shader_fatal`。
2. `dx10_shader_fatal`（`ShaderDump.cpp`）把第一条原因的拷贝存在本线程，输出一行 `函数:行号 XXX 原因`，同时输出一行 `shader translation failure` 并把字节码落盘。建着色器入口在翻译返回之后按 `dx10_shader_fatal_reason` 读它。
3. 解析层的原因在 `parser->error` 里，主循环用 `SHADER_FATAL_FMT("%s", ...)` 交出。
4. 分派入口没有对应分支的操作码写 `no translation dispatch for SM5 opcode <名字> (<编号>) yet`。
5. `ureg` 进入错误令牌（立即数超过 4096 个 vec4、输入输出或系统值超出容量、令牌缓冲分配失败）时，收尾在取令牌之前按 `ureg_has_error` 回错。

### 约束

- 原因文字用英文，源码注释用中文。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 5.0 的翻译另起文件，主翻译函数只加分派 | 当 5.0 的指令写进 4.x 的翻译表时，表项与已上板路径共用同一段代码。回归无法与基线逐行比对。因此新指令放进 `ShaderTGSI_sm5.c`，主循环只加一个判定与一个分派入口。 | 把 5.0 的指令补进 `opcode_xlate` 表 | `Shader_tgsi_opcode_is_sm5`、`translate_sm5_opcode` |
| 一次翻译的全部状态在 `Shader_xlate` 里，子状态按指针挂上 | 当各子翻译文件各留一份线程局部状态时，翻译结果之外的信息要在翻译返回之后再从线程局部变量读出，同一线程的下一次翻译会改写它；各文件的原因缓冲与失败函数也各有一份、行为不一致。因此状态随翻译分配与释放，元数据由翻译入口带出，失败入口只留一个。 | 各子翻译文件保留线程局部状态 | `ShaderTGSI_priv.h`、`ShaderTGSI.h` 的 `struct Shader_tgsi_info` |
| 先按程序类型放行，再逐条翻译 | 当阶段不支持时，逐条翻译会先发出半条 TGSI，失败原因还会被后续指令覆盖。因此头部先决定是否继续，不支持时立即返回空。 | 翻译循环里遇到不支持的指令再退出 | 翻译主体的头部 `switch` |
| 头部失败与中途失败都返回空，不中止进程 | 当驱动在 dwm 里中止进程时，整个桌面停止并反复重建。因此两条失败路径都释放已分配的表并返回空，由建着色器入口上报失败。 | 用 `UNREACHABLE` 中止进程 | `xlate_release` |
| 失败原因只留第一条，后续不覆盖也不写日志 | 当后续每条指令都在同一个坏着色器上再失败时，覆盖后看不出根因。因此失败入口在已有原因时直接返回。 | 每条失败都写一行日志 | `Shader_tgsi_fatal` |
