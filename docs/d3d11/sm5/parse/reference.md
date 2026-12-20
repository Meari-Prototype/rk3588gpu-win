# 解析与操作码表的参考

## 操作数类型

解析器不按操作数类型采用不同的读法。类型只做范围校验，再按分量个数与选择方式取字段。5.0 与 11.x 新增的类型如下。

| 操作数 | 类型值 | 说明 |
|---|---|---|
| `g#` | 31 | 组内共享内存。声明里是 0 分量，读写指令里是 4 分量加一维下标。 |
| `u#` | 30 | 可读写资源。声明里是 0 分量，读写与原子指令里是 1 到 4 分量加一维下标。 |
| `vThreadID` | 32 | 线程编号。0 维下标，4 分量。 |
| `vThreadGroupID` | 33 | 线程组编号。0 维下标，4 分量。 |
| `vThreadIDInGroup` | 34 | 组内线程编号。0 维下标，4 分量。 |
| `vThreadIDInGroupFlattened` | 36 | 展平成一维的组内线程编号。0 维下标。 |
| `vCoverage` | 35 | 像素阶段的覆盖掩码输入。1 分量。 |
| `oDepthGE`、`oDepthLE` | 38、39 | 强制大于等于、小于等于当前深度的深度输出。1 分量。 |
| `oMask` | 15 | 覆盖掩码输出。1 分量。 |
| 函数体、函数表 | 17、18 | 第二部分才用，0 分量。 |
| 接口、`this` | 19、29 | 第二部分才用，0 分量。 |
| 控制点、补丁常量、域坐标 | 22-28 | 外壳与域阶段才用。解析器仍然读类型与下标。 |
| 几何着色器实例编号 | 37 | `vGSInstanceID`。声明是 0 分量、0 维下标，读取是 4 分量或 1 分量、0 维下标。 |
| 流号 | 16 | `dcl_stream` 与三条发射、切断指令的操作数。0 分量、一维立即数下标，下标就是流号。 |

- 0 分量只允许出现在资源、采样器、标号、光栅器、函数体与函数表、接口、`this`、可读写资源、组内共享内存、流号上。别的类型用 0 分量回错。
- 类型值 40（周期计数器）是 D3D11 版 SDK 头定义的最后一个 `[SDK: um/d3d11TokenizedProgramFormat.hpp:903-949]`；41 是模板参考值输出 `oStencilRef`，取自 D3D12 版令牌头 `[SDK: um/d3d12TokenizedProgramFormat.hpp:959]`。42 以上回错并写类型值。
- 下标表示只实现立即数、相对、立即数加相对三种。64 位的两种回错并写表示编号。

## 扩展操作码记号

一个记号占一个 DWORD。记号里的 [31] 表示后面还有一个，链最长 3 个 `[SDK: um/d3d11TokenizedProgramFormat.hpp:525-571]`。

| 记号类型 | 字段 | 存到 |
|---|---|---|
| 0（EMPTY） | 无 | 只计数 |
| 1（SAMPLE_CONTROLS） | 第 12～9、16～13、20～17 位各 4 位有符号纹理偏移 | `imm_texel_offset` 的 u、v、w |
| 2（RESOURCE_DIM） | 第 10～6 位的资源维度，第 22～11 位的结构步长 | `ext_resource_dim`、`ext_structured_stride`、`has_ext_resource_dim` |
| 3（RESOURCE_RETURN_TYPE） | 四个 4 位返回类型 | `dcl_resource_ret_type[4]`、`has_ext_return_type` |

## 声明字段

| 声明 | 字段 | 结构成员 |
|---|---|---|
| `dcl_thread_group` | x、y、z 三个 DWORD | `dx10_thread_group` |
| `dcl_tgsm_raw` | 字节数 | `dx10_tgsm.byte_count` |
| `dcl_tgsm_structured` | 结构步长、结构个数、两者乘积 | `dx10_tgsm` 三个字段 |
| `dcl_uav_typed` | 资源维度、`glc` 标志、四个分量的返回类型 | `specific.dcl_resource_dimension`、`dcl_uav_glc`、`dcl_resource_ret_type` |
| `dcl_uav_raw` | `glc` 标志 | `dcl_uav_glc` |
| `dcl_uav_structured` | `glc` 标志、计数标志、结构步长 | `dcl_uav_glc`、`dcl_uav_counter`、`dcl_structured_stride` |
| `dcl_resource_raw` | 无额外字段 | — |
| `dcl_resource_structured` | 结构步长 | `dcl_structured_stride` |
| `dcl_globalFlags` | 8 个位：重构允许、双精度、提前深度、原始与结构化缓冲、跳过优化、最小精度、11.1 双精度扩展、11.1 着色器扩展 | `dx10_global_flags` |
| `dcl_gs_instance_count` | 操作码记号后面一个 DWORD，实例个数 | `specific.dcl_gs_instance_count` |
| `dcl_input vCoverage`、四类线程编号 | 类型在操作数里 | `Shader_operand.type` |
| `dcl_output oDepthGE`、`oDepthLE`、`oMask` | 类型在操作数里 | `Shader_operand.type` |
| `sync` | 第 14～11 位为四个同步范围位 | `specific.sync_flags` |

- `dcl_uav_*` 的 [16] 是 `glc` 标志。结构化 UAV 的 [23] 是计数标志。其余保留位在解析时校验 `[SDK: um/d3d11TokenizedProgramFormat.hpp:2275-2362]`。
- 全局标志的第 23～19 位保留。解析 5.0 的着色器时置位回错，4.x 不校验 `[SDK: um/d3d11TokenizedProgramFormat.hpp:1162-1194]`。

## 仍回错的操作码

第二部分的项与永不做项在解析时就回错。原因字符串前面还加一段 `unsupported opcode <名字> (<编号>) in <阶段>_<主>_<次>: `。

| 操作码 | 原因原文 |
|---|---|
| 207、208 调试指令 | `abort and debug_break are debug opcodes and are not supported` |
| 219-234 WDDM 1.3 反馈类 | `tiled-resource feedback (Tier 2) is not supported` |
| 112、209、218、235 保留项 | `reserved opcode`。`D3D10_SB_OPCODE_RESERVED0` 按原有分支处理，只写原因、不置 `unsupported`。 |

- 113-116、147-154 的外壳阶段与声明由 `ShaderTGSI_hs.c` 折进一个 TGSI 程序；域用同一批声明。
- 117-119、143 的几何着色器流与 206 的实例数见[几何着色器 5.0 指令](../gs5/README.md)；流号按普通源操作数读，实例数在尾部 DWORD。
- 120、144-146 的接口与动态链接指令见[接口与动态链接](../interfaces/design.md)。四条都可以用操作码记号之后的 DWORD 给出指令长度（[31] 置位时）。
- 其余 5.0 与 11.1 的组（位运算、类型转换、导数与采样变体、插值、计算阶段、组内共享内存、UAV 读写与原子、计数器、双精度）解析结果完整，`parser->error` 为空，`unsupported` 为假，由翻译器的 5.0 分派入口翻译或写原因。

## customdata

| 类 | 处理 |
|---|---|
| 3（立即数常量缓冲） | 复制数据，翻译成 TGSI 的立即数块；超过 4096 个 vec4 时翻译层回错写大小 `[SDK: um/d3d11.h:902]` |
| 0、1、2、4、5（注释、调试信息、不透明数据、着色器消息、9 级裁剪平面映射） | 按总长跳过 |

- 各类的第二个 DWORD 都是含头在内的总长，最小为 2 `[SDK: um/d3d11TokenizedProgramFormat.hpp:652-668]`。小于 2 或越过程序末尾时回错，原因写 `customdata class <类> ... has an invalid length <值>`。
