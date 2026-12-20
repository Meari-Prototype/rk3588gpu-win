# 着色器模型 4.0 与 4.1 的参考

本文件写对外接口、开关、日志行、上限和失败后的对象状态。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `CalcPrivateShaderSize` | 运行时 | 字节码与签名；返回 `sizeof(Shader)` | 不翻译 |
| `CreateVertexShader` | 运行时 | 字节码、对象句柄与签名；返回 `VOID` | 翻译字节码，建 pipe 顶点着色器 `[SDK: um/d3d10umddi.h:1545-1551]` |
| `CreatePixelShader` | 运行时 | 字节码、对象句柄与签名；返回 `VOID` | 翻译字节码，建 pipe 像素着色器 |
| `CreateGeometryShader` | 运行时 | 字节码、对象句柄与签名；返回 `VOID` | 翻译字节码，建 pipe 几何着色器；后端没有 `create_gs_state` 时直接返回错误 |
| `CreateGeometryShaderWithStreamOutput` | 运行时 | 字节码、流输出声明与裁剪输出 | 包含流输出声明的几何着色器；字节码为空或提供的是顶点着色器字节码时只保留流输出声明 |
| `VsSetShader`、`PsSetShader`、`GsSetShader` | 运行时 | 对象句柄 | 绑定到 pipe。对象没有 TGSI 时绑设备上那份空着色器 |
| `DestroyShader` | 运行时 | 对象句柄 | 删 pipe 着色器并释放 TGSI 令牌 |
| `Shader_tgsi_translate` | 上面三个建着色器入口 | 字节码指针与输出映射表；返回 TGSI 令牌或空 | 前端翻译的入口，见 design.md 的 `D3D-SHD-SM4-ENTRY` |
| `tgsi_to_nir` | panfrost 的 `panfrost_create_shader_state` | TGSI 令牌与 pipe 屏；返回 NIR 或空 | 返回空时 pipe 着色器创建失败 |

- 建着色器的入口返回 `VOID`，失败经 `pfnSetErrorCb` 上报 `[SDK: um/d3d10umddi.h:1545-1551]`。
- 建失败后着色器对象留空：没有 TGSI 令牌，没有 pipe 句柄。之后绑定、绘制和删除都不出错。

## 开关

| 名称 | 取值 | 缺省值 | 生效时机 | 说明 |
|---|---|---|---|---|
| `C:\rock5t\tmp\rk_umd_dump_shaders.txt` | 文件不存在：关；存在：转储翻译失败的着色器；内容以 `all` 开头：另外转储每一个建出的着色器 | 关 | 进程内第一次建着色器时读一次 | 失败转储、全部转储与 abort 钩子的转储都经这一个开关；关着时只写日志行（`dump=off`），不建目录、不写文件 |
| `ST_DEBUG` | `tgsi`：把字节码与 TGSI 写入日志；`oldtexops`：纹理指令改用旧的 TGSI 形式 | 都不开 | 建设备时读一次 | 只在包含 `MESA_DEBUG` 的构建里有 |
| `RK_GS` | `0` 关闭几何着色器阶段 | 打开 | 创建 pipe 屏时读一次 | 钩子为空时 `CreateGeometryShader` 直接返回错误，不翻译 |

- 落盘位置是 `C:\rock5t\tmp\shaders\<sha1>.dxbc`，文件名是字节码的 SHA1，同内容只落一次。
- 落盘有两个上限：单个着色器 64 KiB，每个进程新写 512 个文件。超过时分别记 `size-limit` 与 `count-limit`，不写盘。写之前不枚举目录。
- 落盘前等待一个跨进程的命名互斥体，等待 1 秒无法获得就记 `mutex-error`。
- 落下来的文件是运行时传入驱动的裸 token 流，可以直接输入离线普查工具重放，见 [testing.md](testing.md)。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `shader create failed #N: hShader=P stage=… hash=… dwords=… reason=… -> SetError(E_OUTOFMEMORY)` | 建着色器失败，已报告运行时 | 建着色器失败。前 8 次每次都记，之后每 64 次记 1 次 |
| `shader translation failure: stage=… at 函数:行号 (原因); dump=… path=…` | 翻译遇到无法翻译的东西；转储开关打开时同时把字节码落盘，关着时 `dump=off`、没有 `path=` | `dx10_shader_fatal` 或 `tgsi_to_nir` 返回错误 |
| `函数:行号 XXX 原因` | 同一件事的一行短原因 | 翻译遇到无法翻译的东西 |
| `shader dump: stage=… path=…` | 已落盘一份字节码 | 转储开关打开时每建一个着色器 |
| `warning: unexpected opcode-specific control in opcode …` | 指令的控制位里有未预期的位 | 操作码表的该项没有标志 |
| `geometry shader created #N: stage=… hash=… dwords=… stream_outputs=…` | 后端接受了几何着色器 | 前 8 次每次都记，之后每 64 次记 1 次 |

- `reason=` 的取值来自三处：前端翻译记下的原因（如 `unsupported D3D10 opcode`）、`tgsi_to_nir` 记下的原因（如 `unsupported TGSI opcode`）、入口自己记的原因（如 `geometry shader not supported by this driver`）。
- 同一个着色器只记第一个原因，之后的失败不再覆盖。
- 板上真实的一行：`shader create failed #1: stage=geometry hash=0208724b dwords=106 reason=geometry shader not supported by this driver -> SetError(E_OUTOFMEMORY)`。

## 上限

| 项 | 值 | 依据 |
|---|---|---|
| 临时寄存器 | 4096，与 D3D 的上限相同 | `ShaderTGSI_priv.h` 的 `SHADER_MAX_TEMPS` `[SDK: um/d3d10umddi.h:8132]` |
| 可索引临时 | 4096 项，数组最多 256 个 | `SHADER_MAX_INDEXABLE_TEMPS`；数组个数受 `ureg` 限制 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_ureg.c:90]` |
| 输入、输出寄存器 | 各 32 | `SHADER_MAX_INPUTS`、`SHADER_MAX_OUTPUTS` |
| 常量 | 4096 个四分量 | `SHADER_MAX_CONSTS` |
| 资源与采样器 | 128 个资源、32 个采样器 | `SHADER_MAX_RESOURCES`、`SHADER_MAX_SAMPLERS` 取自 Gallium `[参考: mesa/src/mesa-26.0.8/src/gallium/include/pipe/p_state.h:68、:71]` |
| 流控嵌套 | 64 层 | `[SDK: um/d3d10umddi.h:8113]`、`tgsi_to_nir.c` 的 `TTN_MAX_BLOCK_NESTING` |
| 一条指令的操作数 | 目的 2 个、源 5 个 | `ShaderParse.h` 的 `SHADER_MAX_DST_OPERANDS`、`SHADER_MAX_SRC_OPERANDS` |
| 标号与调用表 | 各 64 项 | `Shader_tgsi_translate` 的分配 |

- 采样器上限 32 大于 D3D 的 16，资源上限 128 与 D3D 相同 `[SDK: um/d3d10umddi.h:8123、:8128]`。
- 子程序调用：前端翻成 `CAL`，`tgsi_to_nir` 支持子程序（`label`、`call`、`callc`），整条着色器可以创建。
