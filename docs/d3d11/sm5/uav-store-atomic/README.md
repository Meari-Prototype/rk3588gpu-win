---
id: D11-SM5-UATOM
title: 可读写资源的写入与原子
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_cs.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa/tests/sm5corpus/ps_uav_write.hlsl
  - mesa/tests/sm5corpus/cs_rwtexture.hlsl
  - mesa/tests/sm5corpus/cs_raw_buffer.hlsl
  - mesa/tests/sm5corpus/cs_atomics.hlsl
  - mesa/tests/sm5corpus/cs_atomics_imm.hlsl
  - mesa/tests/sm5corpus/cs_atomics_plain.hlsl
  - mesa/tests/sm5corpus/cs_tgsm_atomics.hlsl
  - mesa/tests/sm5corpus/cs_append_consume.hlsl
---
# 可读写资源的写入与原子

把 SM 5.0 的三种写入、`u#` 上的 21 条原子与追加与消耗计数器翻成 TGSI 的图像写入、图像原子与着色器缓冲原子。

## 职责

- 负责：把 `store_uav_typed`、`store_raw`、`store_structured` 翻成图像写入。
- 负责：校验写掩码，并按 32 位字拆成多条写入。
- 负责：把 `u#` 上的 9 条 `atomic_*` 与 12 条 `imm_atomic_*` 翻成图像原子。
- 负责：把 `imm_atomic_alloc` 与 `imm_atomic_consume` 翻成着色器缓冲上的原子。
- 不负责：声明与读取，归[可读写资源的声明与读取](../uav-load/README.md)（`D11-SM5-ULOAD`）。本模块用它的声明状态判断种类与步长。
- 不负责：`g#` 的写入与原子，归[计算阶段与组内共享内存](../compute-stage/README.md)（`D11-SM5-CS`）。本模块只在 `g#` 被当成计数器目标时返回错误。
- 不负责：DDI 侧的 UAV 视图、绑定与计数器初值，归[可读写资源](../../uav/README.md)（`D11-UAV`）。本模块只翻译。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 写入 | `D11-SM5-UATOM-WR` | 三种写入：写掩码校验、地址换算、按 32 位字拆分（原始与结构化与 `g#` 共用一份实现） | `ShaderTGSI_uav.c` 的 `Shader_tgsi_mem_store`、`Shader_tgsi_uav_store_typed`、`mem_base_address`、`mem_dword_address`、`uav_check_store_mask` |
| 原子与计数器 | `D11-SM5-UATOM-ATOM` | 21 条原子按目标分有类型、原始、结构化与 `g#`；追加与消耗计数器接着色器缓冲槽 | `ShaderTGSI_uav.c` 的 `Shader_tgsi_mem_atomic`、`uav_typed_atomic`、`uav_atomic_tgsi_op`、`uav_counter_atomic`；操作码名取 `ShaderTGSI_sm5.c` 的 `Shader_tgsi_sm5_opcode_name` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.c` | 三种写入、21 条原子的分类与地址换算、追加与消耗计数器 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c` | 分派 `STORE_UAV_TYPED`、`STORE_RAW`、`STORE_STRUCTURED` 与 21 条原子；按目标操作数类型在 `g#` 与 `u#` 之间选择 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_cs.c` | `g#` 的声明参数（`Shader_tgsi_cs_tgsm_target`），`g#` 的写入与原子走 `ShaderTGSI_uav.c` 的同一份实现 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c` | 语料的 NIR 核对、原子矩阵、计数器语义与返回错误的边界 |
| `mesa/tests/sm5corpus/ps_uav_write.hlsl`、`cs_rwtexture.hlsl`、`cs_raw_buffer.hlsl`、`cs_atomics.hlsl`、`cs_atomics_imm.hlsl`、`cs_atomics_plain.hlsl`、`cs_tgsm_atomics.hlsl`、`cs_append_consume.hlsl` | 三种写入、四种目标上的原子与追加与消耗计数器的语料 |

## 槽位与地址

槽位约定与[可读写资源的声明与读取](../uav-load/README.md)的"槽位约定"一节相同，不另起一套：

- `u#` 接 `TGSI_FILE_IMAGE` 的 `#` 号槽。原始与结构化 UAV 是 `R32_UINT` 的缓冲图像，有类型 UAV 的格式取自声明。
- `t#` 是只读的缓冲采样视图。写 `t#` 返回错误。
- 追加与消耗计数器接 `TGSI_FILE_BUFFER` 的一个紧排槽，一个 32 位计数。槽号按程序次序从 0 起分，与 `u#` 无关；一个着色器最多 32 个，映射表随翻译结果交给着色器对象。
- 地址的单位是 32 位字。D3D 的字节地址先换成字下标：

| D3D 指令 | 字下标 | 依据 |
|---|---|---|
| `store_raw u#, byteOffset, value` | `byteOffset / 4 + 分量号` | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/store-raw--sm5---asm-]` |
| `store_structured u#, index, byteOffset, value` | `(index * stride + byteOffset) / 4 + 分量号` | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/store-structured--sm5---asm-]` |
| `store_uav_typed u#, coord, value` | 坐标原样，单位是元素 | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/store-uav-typed--sm5---asm-]` |
| 原子的原始目标 | `src0.x / 4` | 与 `store_raw` 相同 |
| 原子的结构化目标 | `(src0.x * stride + src0.y) / 4` | 与 `store_structured` 相同 |
| 原子的有类型目标 | 坐标原样 | 与 `store_uav_typed` 相同 |
| `imm_atomic_alloc`、`imm_atomic_consume` | 计数器的偏移 0 | 计数器只占一个字 |

- 结构化步长来自 `dcl_uav_structured`，不是固定值。单测用步长 16、元素 1 核字 4～7，用步长 8、元素 1、字节偏移 4 核字 3。
- 原始与结构化写入的源操作数有 swizzle 时，取的是 swizzle 之后的分量。

## 测试

- 语料共 77 条，原子的 4 个语料与 `cs_append_consume` 都整链通过，从 panfrost 编出非空二进制；总汇见[测试基座与语料](../test-corpus/testing.md)（76 条整链通过、`reject_double` 按计划回错）。
- 原子矩阵：9 条 `atomic_*` 与 10 条有返回值的 `imm_atomic_*`，各有有类型、原始、结构化与 TGSM 四种目标的用例。HLSL 编不出的 6 个组合与 TGSM 上的 `atomic_cmp_store` 用手写 token 流补。
- 单测核 NIR 的 `image_atomic`、`ssbo_atomic`、`shared_atomic` 条数与 `nir_atomic_op` 的分类。比较交换的源值分两套：fxc 语料是比较值 8、写入值 9，手写 token 流是 9 与 8。
- 计数器：`cs_append_consume` 的 4 条 `ATOMUADD` 落在缓冲槽 0、1、0、2，增减量是 `+1`、`-1`、`+1`、`+1`。alloc 的下一条是 `MOV`（旧值），consume 的下一条是 `UADD -1`（新值）。映射表里 `u0`、`u1`、`u2` 分别是 0、1、2，其余未用。
- 第一个目的是 `null` 的原子（`run_uav_null_dst_tests`）：原始 UAV 上的 `imm_atomic_exch`、有类型 UAV 上的 `imm_atomic_iadd`、组内共享内存上的 `imm_atomic_cmp_exch`（比较值 9、写入值 8）、结构化计数器上的 `imm_atomic_consume`，各发 1 条对应的 NIR 原子并编过 panfrost；consume 的增减量是 `-1`，后面没有写回结果的 `UADD`。
- 计数器槽的紧排：0、1、32、33 个计数器各一条手写用例，TGSI 的缓冲槽按程序次序从 0 起，映射表 64 项逐项核；`u7`、`u2`、`u7` 依次用得到 0、1、0；`u63` 取到槽 0。
- 返回错误的边界用合成 token 流核对：计数器用在原始与有类型 UAV 上、第 33 个计数器、`u#` ≥ 64、`g#` 上的计数器、有类型 `FLOAT` UAV 上的原子、未声明的槽位、原子目标不是 UAV。
- 59 个 dwm 的 SM4 着色器重放，`bin_hash` 与基线逐个相同。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 每个微模块的触发条件、流程与约束，原子与计数器的映射，设计选择 |

## 术语

- UAV：无序访问视图，D3D 的 `u#`。
- 写掩码：目的操作数选哪几个分量写入。写入的每个分量是一个 32 位字。
- 结构步长：结构化缓冲里一个结构的字节数。
- 追加与消耗计数器：UAV 附带的一个 32 位计数，alloc 加 1、consume 减 1，接着色器缓冲槽。
