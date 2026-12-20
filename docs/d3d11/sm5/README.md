---
id: D11-SM5
title: 着色器模型 5.0 翻译
paths: []
---
# 着色器模型 5.0 翻译

本模块把 D3D 的 SM 5.0 字节码翻成 TGSI，再经 `tgsi_to_nir` 进 panfrost 的 v10 离线编译。SM 4.0 与 4.1 的翻译结果不变。本模块只做翻译，不接 DDI：功能等级缺省报 11_1，报 11_x 的进程会送 SM5 字节码进来；`RK_UMD_FL11=0` 时退到 10_1，那时收不到。

## 翻译链

| 步骤 | 做什么 | 代码位置 |
|---|---|---|
| 1. 字节码 | 运行时交来 D3D 的 token 流，阶段、模型版本与总长在前两个 DWORD | `ShaderParse.c` |
| 2. 解析 | 按操作码表拆出每条指令与操作数；SM5 的新操作数、扩展记号与声明字段填进解析结果；不认识或不支持的项写英文原因 | [解析与操作码表](parse/README.md) |
| 3. SM5 分派 | 编号 113 及以后交给 `Shader_tgsi_sm5_opcode`；按操作码组进 `ShaderTGSI_sm5.c`、`ShaderTGSI_cs.c`、`ShaderTGSI_uav.c`。外壳的四个阶段标记与 8 个声明、域的声明与输入按程序类型交给 `ShaderTGSI_hs.c` | `ShaderTGSI.c` 的翻译循环；`ShaderTGSI_sm5.c` 的 `switch`；`ShaderTGSI_hs.c` |
| 4. TGSI | 用 `ureg` 逐条发出 TGSI，SM4 的寄存器、寻址与流控翻译原样保留 | [翻译框架](framework/README.md) |
| 5. NIR | `tgsi_to_nir` 把 TGSI 落成 NIR；内存、图像、原子、`MEMBAR`、插值与覆盖输入在这里补齐 | [TGSI 到 NIR 的补充](t2n/README.md) |
| 6. Mali | panfrost v10（Mali-G610）把 NIR 编成 Mali 指令；单测用假屏经过同一条链 | [测试基座与语料](test-corpus/README.md) |

- 每一步都能单独回错。翻译失败时只留第一条原因，把字节码落盘，整条着色器作废；不中止进程。
- SM4 与 SM5 共用解析器的操作码表、`ureg` 的操作数翻译和 `tgsi_to_nir`。5.0 的指令翻译放在新文件，SM4 的文件只加分派。

## 下级模块怎么配合

| 小模块 | 职责 | 依赖 | 代码位置 |
|---|---|---|---|
| [解析与操作码表](parse/README.md) | SM5 与 11.1 的操作码表、新操作数与声明；表外与不支持项在解析时回错 | WDK 头 | `ShaderParse.c`、`ShaderParse.h` |
| [测试基座与语料](test-corpus/README.md) | 假屏与整链；77 条 HLSL 语料与 fxc 生成脚本；离线普查 | 解析与翻译入口 | `ShaderTestHarness.*`、`ShaderSM5_test.c`、`ShaderSM5_corpus.h`；`mesa/tests/sm5corpus/`、`mesa/tests/tools/gen-sm5corpus.ps1` |
| [翻译框架](framework/README.md) | 共用翻译状态、SM5 分派入口、按程序类型放行、第一条失败原因 | 解析 | `ShaderTGSI_priv.h`、`ShaderTGSI_sm5.c`、`ShaderTGSI.c` |
| [位运算与类型转换](bits/README.md) | `bfi`、`ubfe`、`countbits`、`firstbit_*`、`f16tof32`、`f32tof16`、`msad`；双精度回错 | 框架 | `ShaderTGSI_sm5.c` |
| [采样、导数与插值](sample-eval/README.md) | 粗细导数、`gather4` 变体、带偏移取数、三种 `eval_*`、覆盖输入与保守深度输出 | 框架 | `ShaderTGSI_sm5.c`、`ShaderTGSI.c` |
| [计算阶段与组内共享内存](compute-stage/README.md) | cs_5_0、线程组、四类线程编号、`sync`、`g#` 的声明、读写与原子；32 KiB 上限，按声明总长申请 | 框架；TGSI 到 NIR | `ShaderTGSI_cs.c`、`ShaderTGSI_uav.c`、`Compute.cpp` |
| [可读写资源的声明与读取](uav-load/README.md) | 原始与结构化 SRV、三种 UAV 的声明；`ld_*` 与 `bufinfo`；槽位约定 | 框架 | `ShaderTGSI_uav.c` |
| [可读写资源的写入与原子](uav-store-atomic/README.md) | 三种写入、21 条原子、追加与消耗计数器；槽位约定沿用上一行；原始与结构化访问与 `g#` 共用一份实现 | 声明与读取 | `ShaderTGSI_uav.c` |
| [几何着色器 5.0 指令](gs5/README.md) | 实例数与实例编号、`dcl_stream` 与三条发射、切断指令；实例数与非 0 流都收下，范围由翻译层核 | 框架；TGSI 到 NIR | `ShaderTGSI_sm5.c`、`ShaderTGSI.c`、`Shader.cpp` |
| [TGSI 到 NIR 的补充](t2n/README.md) | 合并 virtio-win-mesa 的内存、原子、`MEMBAR`、插值与属性增量，保留本项目已有改动 | — | `tgsi_to_nir.c`、`p_shader_tokens.h`、`tgsi_ureg.c`、`tgsi_strings.c` |

- 依赖方向：解析 → 框架 → 各指令组 → 测试。`t2n` 与解析、框架并列，只吃已经成形的 TGSI。
- 各指令组共用一个 `switch`。一组的操作码只在对应模块里实现，别处不重复。

## 按程序类型放行与回错

| 程序类型 | 放行的版本 | 结果 |
|---|---|---|
| 顶点（VS） | 4.0、4.1、5.0 | 走原路径，建 `MESA_SHADER_VERTEX` |
| 像素（PS） | 4.0、4.1、5.0 | 走原路径，建 `MESA_SHADER_FRAGMENT` |
| 几何（GS） | 4.0、4.1、5.0 | 走原路径，建 `MESA_SHADER_GEOMETRY`；5.0 的实例数、`vGSInstanceID`、`dcl_stream` 与三条发射、切断指令翻成 TGSI，见[几何着色器 5.0 指令](gs5/README.md)；实例数与非 0 流都已放行 |
| 计算（CS） | 5.0 | 建 `MESA_SHADER_COMPUTE`；cs_4_0 回错 |
| 外壳（HS） | 5.0 | 建 `MESA_SHADER_TESS_CTRL`；声明与四个阶段折进一个 TGSI 外壳程序，见[外壳着色器的阶段](hull/README.md)；hs_4_x 回错 |
| 域（DS） | 5.0 | 建 `MESA_SHADER_TESS_EVAL`；域坐标、控制点与补丁常量输入、细分因子输入与四个 `TES_*` 属性，见[域着色器与细分参数](domain/README.md)；ds_4_x 回错 |
| 其它 | — | 回错并写程序类型值 |

回错分三层，原因都用英文，带操作码名字与编号：

1. 解析层：表外操作码、保留项、调试指令与反馈类都在这里回错。其余 SM5 操作码都读懂（域、接口与子程序的声明与调用已补上翻译）。游标按指令长度前进，不读操作数。
2. 翻译层：解析已读懂、翻译层没有对应分派的操作码在这里回错。原因写 `no translation dispatch for SM5 opcode <名字> (<编号>) yet`。当前要翻的指令组都已分派。
3. 程序类型：cs_4_0、hs_4_x 与 ds_4_x。

- 同一个着色器只留第一条原因，后面不再覆盖；日志同时打一行 `XXX` 与一行 `shader translation failure`，并把字节码落盘。
- 任何输入都不断言、不 `abort`。解析器遇到坏长度、截断操作数或保留位也回错。

## 槽位约定

D3D11 侧的资源绑定照这四条做，详见[可读写资源的声明与读取](uav-load/README.md)：

- UAV `u#` 接图像槽 `#`。原始与结构化 UAV 是 `R32_UINT` 的缓冲图像，结构步长取自声明。
- 只读的原始与结构化 SRV `t#` 是 `R32_UINT` 的缓冲采样视图，用纹理取数读。`t#` 走采样视图；图像槽在 11_1 设备上留给 `u#` 的 UAV 与计数槽，顶点与几何阶段在几何着色器模拟开着时也有 64 个图像槽（关着时为 0）。
- 追加与消耗计数器接着色器缓冲槽 `#`，一个 32 位计数。11_0 的 8 个 UAV 槽放得下；11_1 的 64 个 UAV 槽里带计数器的那些要把着色器缓冲槽上限提到 32。
- 计数器只收结构化 UAV。DDI 建视图时必须用 `D3D11_BUFFER_UAV_FLAG_APPEND` 或 `COUNTER`。

## 语料与普查

- 语料在 `mesa/tests/sm5corpus/`，共 77 个 HLSL，按 `bits_*`、`sample_*`、`ps_*`、`cs_*`、`vs_*`、`reject_*` 分组。每个文件第一行写 fxc 参数。
- 生成：`pwsh -NoProfile -File mesa\tests\tools\gen-sm5corpus.ps1 -Src mesa\src\mesa-26.0.8`。`-Check` 只比不写。
- 单测：`d3d10umd_shader` 运行 SM4 用例与离线普查，`d3d10umd_shader_sm5` 运行语料。语料的结果是 76 条整链通过（含 18 条外壳与 4 条域）、1 条按计划回错、没有中止（语料 77 条），见[测试基座与语料的测试](test-corpus/testing.md)。
- 普查：`d3d10umd_shader_test` 带文件参数时每个文件一行 `RESULT`。SM5 程序末尾有 `model=<主>_<次>`，计算阶段另有 `group=<x>x<y>x<z>`；翻译失败时 `group=-`。SM4 行不加字段。
- 59 个开发板取的 dwm 着色器重放时 `bin_hash` 与基线逐行相同，证明 SM4 路径没有变化。

## 未实现的功能

- 域着色器与外壳着色器的整链：翻译、`tgsi_to_nir`、poly 改写与 panfrost 离线编译已完成；驱动侧的 DDI 与补丁派发归 `D11-TESS`。
- 几何着色器 5.0 的实例化与多流：翻译、离线编译与前端的建入口都已收下实例数与非 0 流，实例数随翻译元数据记到着色器上，见[几何着色器 5.0 指令](gs5/README.md)。
- 接口的 DDI 绑定已完成：六个 `*SetShaderWithIfaces` 按槽 14 的布局写选择下标与 `this` 指针数据再绑着色器，见[接口与动态链接](interfaces/README.md)。外壳与域的 DDI 阶段（`HSSetShader` / `DSSetShader` 与曲面细分派发）仍归 `D11-TESS`。
- 双精度指令：硬件没有 FP64，按操作码名与编号回错。
- DDI 侧的计算着色器对象、UAV 视图与绑定、派发、功能等级上报。这些不在本模块。

## 术语

- SM5：着色器模型 5.0；11.1 的增量指令单独标出。
- TGSI：Gallium 的中间表示，本项目用它承接 D3D 的寄存器与操作数。
- NIR：mesa 的后端中间表示，`tgsi_to_nir` 之后由 panfrost 编成 Mali 指令。
- UAV：无序访问视图，D3D 的 `u#`。SRV：着色器资源视图，D3D 的 `t#`。
- 普查：`d3d10umd_shader_test` 的文件模式，每个输入给一行 `RESULT`。

## 下级模块

<!-- docs-tree:begin -->
- [解析与操作码表](parse/README.md)（`D11-SM5-PARSE`）：SM5 与 11.1 的操作码表、新操作数与声明；不认识的操作码回错并写名字，不断言。
- [测试基座与语料](test-corpus/README.md)（`D11-SM5-CORP`）：公共单测基座；HLSL 语料与用 fxc 生成字节码的脚本；离线普查。
- [翻译框架](framework/README.md)（`D11-SM5-FRAME`）：共享的翻译状态、SM5 分派入口、按程序类型放行与失败原因。
- [位运算与类型转换](bits/README.md)（`D11-SM5-BITS`）：bfi、ubfe、countbits、firstbit、f16tof32 等指令。
- [采样、导数与插值](sample-eval/README.md)（`D11-SM5-SAMP`）：粗细两种导数、gather4 的新形态、带偏移取数、按采样与质心插值、覆盖输入与保守深度输出。
- [计算阶段与组内共享内存](compute-stage/README.md)（`D11-SM5-CS`）：cs_5_0、线程组声明、线程编号、同步与组内共享内存的读写和原子，上限 32 KiB。
- [可读写资源的声明与读取](uav-load/README.md)（`D11-SM5-ULOAD`）：原始与结构化 SRV；有类型、原始、结构化 UAV 的声明与读取；绑定约定。
- [可读写资源的写入与原子](uav-store-atomic/README.md)（`D11-SM5-UATOM`）：三种写入、各种原子与带返回值的原子；追加与消费计数器。
- [TGSI 到 NIR 的补充](t2n/README.md)（`D11-SM5-T2N`）：合并 virtio-win-mesa 对 tgsi_to_nir 的增量，保留本项目已有改动。
- [外壳着色器的阶段](hull/README.md)（`D11-SM5-HULL`）：外壳着色器的四个阶段翻成 TGSI 外壳阶段；细分因子与补丁常量输出。
- [域着色器与细分参数](domain/README.md)（`D11-SM5-DOM`）：域坐标、控制点与补丁常量输入；域、划分方式与输出拓扑。
- [几何着色器 5.0 指令](gs5/README.md)（`D11-SM5-GS5`）：实例编号与多流的发射、切断指令。
- [子程序](subroutines/README.md)（`D11-SM5-SUBR`）：tgsi_to_nir 支持子程序与调用，SM4 的 call 同时可用。
- [接口与动态链接](interfaces/README.md)（`D11-SM5-IFACE`）：函数表、接口声明与 fcall；按隐藏常量缓冲里的下标分派。
<!-- docs-tree:end -->
