# 可读写资源的写入与原子的设计

本文件写可读写资源的写入与原子翻译的工作原理、流程、约束与设计选择。

## 概述

本模块与[可读写资源的声明与读取](../uav-load/README.md)（`D11-SM5-ULOAD`）在同一个文件里，共用同一份翻译状态（`struct uav_xlate`，`ShaderTGSI_uav.c`，挂在 `Shader_xlate.uav` 上）：

- 声明与读取归 `D11-SM5-ULOAD`。它记下每个 `u#` 的种类、纹理目标、格式与结构步长。
- 本模块按种类选地址算法与 TGSI 原子操作码，按格式判断能否做原子；追加与消耗计数器另在这份状态里记下紧排的槽号与映射表。

分界只有一条：`dcl_*` 与 `ld_*`、`bufinfo` 归上一模块；`store_*` 与原子归本模块。

依赖的原因：

- 依赖 `D11-SM5-ULOAD`：写入与原子要靠声明状态判断种类、格式与步长。没有声明时每个 `u#` 都返回 `u1 is not declared` 一类错误，写入无法完成，也无法在开发板上验证。
- 依赖 `D11-UAV-CNT`：追加与消耗计数器的初值由资源侧写入。没有它时计数器的起点不确定，取回的位置无法在开发板上判断对错。

## D11-SM5-UATOM-WR 写入

### 触发条件

读到 `store_uav_typed`、`store_raw` 或 `store_structured` 时进入本节。

### 指令对照

| D3D 指令 | 写掩码 | TGSI | NIR |
|---|---|---|---|
| `store_uav_typed u#, coord, value` | 必须是 `.xyzw` | 一条 `STORE`，源是坐标与整个值 | 一条 `image_store` |
| `store_raw u#.mask, byteOffset, value` | `.x`、`.xy`、`.xyz`、`.xyzw` | 每个选中分量一条 `STORE`，目的掩码 `.x` | 每个分量一条 `image_store`，`num_components = 1` |
| `store_structured u#.mask, index, byteOffset, value` | 同上 | 同上，坐标先算 `index * stride + byteOffset` 再右移 2 位 | 同上 |

### 流程

1. 目标是 `t#` 时返回错误：SRV 只读。
2. 目标不是 `u#`、阶段不是顶点、几何、像素与计算之一、槽位不是立即数、槽位未声明、声明种类不符时，各返回一条错误。顶点与几何阶段的放行覆盖写入与原子。
3. 校验写掩码。`store_raw` 与 `store_structured` 只允许无空隙的四种掩码；`store_uav_typed` 只允许 `.xyzw`。
4. 字节地址换成字下标，算法与读取相同。
5. 原始与结构化：每个选中分量发一条 `STORE`。目的是图像槽，掩码 `.x`，坐标是字下标加分量号。
6. 有类型：一条 `STORE` 写整个元素，掩码 `.xyzw`。

### 约束

- 三种写入都不做读改写。有类型写入一条 `STORE` 写整个元素，指令带 `PIPE_FORMAT_NONE`，四个分量按视图的格式转换（规则见[有类型 UAV 的格式](../../uav/design.md)）；原始与结构化的每个分量本身就是一个 32 位字。
- 原始与结构化写入与 `g#` 共用 `Shader_tgsi_mem_store`：写掩码检查、地址换算与逐字拆分只有一份，`g#` 按字节寻址并夹在声明总长之内（见[计算阶段与组内共享内存](../compute-stage/design.md)）。
- `u#` 的写入与原子带 `uav_qualifier` 给的限定符：声明带 `globallycoherent` 或在图形阶段时是 `TGSI_MEMORY_COHERENT`（见[可读写资源的读取](../uav-load/design.md)的“访问的一致性”）。
- 原子的比较值与写入值都取各自源的 `.x`，`g#` 与 `u#` 相同。
- 原始与结构化写入的源操作数有 swizzle 时，按 swizzle 之后的分量取。
- 缓冲图像在 panfrost 上由 `lower_buf_image_access` 换成纹素地址加 `nir_store_converted_mem_pan`（`bifrost_compile.c`）。该 pass 只认非 deref 的 intrinsic，`tgsi_to_nir` 因此把 `src[0]` 换成图像下标。
- 写入的数据类型从 TGSI 的内存记号落进 intrinsic 的 `src_type`，缺了 panfrost 就断言。Valhall 的图像写入只核它是 32 位，寄存器格式用 AUTO，按图像描述符转换。

| 情形 | 原因里的关键内容 |
|---|---|
| 写 `t#` | 槽位、`read-only`、`store needs a UAV` |
| 目标操作数不是 UAV | 操作码名与编号、操作数类型值 |
| 外壳、域阶段写 UAV | 阶段名、操作码名与编号、`no UAV image slots` |
| 槽位不是一维立即数 | 操作码名与编号 |
| UAV 槽位 ≥ 64 | `u64` 与 `64 image slots` |
| 写未声明的槽位 | `u1 is not declared` |
| 写有类型 UAV 的指令用在缓冲 UAV 上 | `not a raw or structured buffer` |
| `store_raw` 与 `store_structured` 用错声明 | 声明是 raw 还是 structured |
| 写掩码有空洞 | 操作码名、槽位、掩码值、`(no gaps)` |
| `store_uav_typed` 的掩码不是 `.xyzw` | 槽位、掩码值、`all four components are written` |
| `store_uav_typed` 写缓冲 UAV | `not a typed image` |

## D11-SM5-UATOM-ATOM 原子与计数器

### 触发条件

读到 21 条原子中的一条时进入本节。有返回值的原子有两个目的，目标操作数是第二个。

### 操作清单

WDK 头里共 21 条原子：9 条 `atomic_*`（169～177）与 12 条 `imm_atomic_*`（178～189）`[SDK: um/d3d11TokenizedProgramFormat.hpp:323-343]`。`atomic_exch` 不存在，交换只有 `imm_atomic_exch` 一种形式。

| D3D 操作码 | 编号 | TGSI | NIR |
|---|---|---|---|
| `atomic_and`、`atomic_or`、`atomic_xor` | 169～171 | `ATOMAND`、`ATOMOR`、`ATOMXOR` | `image_atomic`，`iand`／`ior`／`ixor` |
| `atomic_cmp_store` | 172 | `ATOMCAS`，先比较值后写入值 | `image_atomic_swap`，`cmpxchg` |
| `atomic_iadd` | 173 | `ATOMUADD`，数据按有符号整数解释 | `image_atomic`，`iadd` |
| `atomic_imax`、`atomic_imin` | 174～175 | `ATOMIMAX`、`ATOMIMIN` | `image_atomic`，`imax`／`imin` |
| `atomic_umax`、`atomic_umin` | 176～177 | `ATOMUMAX`、`ATOMUMIN` | `image_atomic`，`umax`／`umin` |
| `imm_atomic_alloc`、`imm_atomic_consume` | 178～179 | 见"计数器" | `ssbo_atomic`，`iadd` |
| `imm_atomic_iadd` | 180 | `ATOMUADD` | `image_atomic`，`iadd` |
| `imm_atomic_and`、`imm_atomic_or`、`imm_atomic_xor` | 181～183 | `ATOMAND`、`ATOMOR`、`ATOMXOR` | `image_atomic`，`iand`／`ior`／`ixor` |
| `imm_atomic_exch` | 184 | `ATOMXCHG` | `image_atomic`，`xchg` |
| `imm_atomic_cmp_exch` | 185 | `ATOMCAS` | `image_atomic_swap`，`cmpxchg` |
| `imm_atomic_imax`、`imm_atomic_imin` | 186～187 | `ATOMIMAX`、`ATOMIMIN` | `image_atomic`，`imax`／`imin` |
| `imm_atomic_umax`、`imm_atomic_umin` | 188～189 | `ATOMUMAX`、`ATOMUMIN` | `image_atomic`，`umax`／`umin` |

### 目标与映射

| 目标 | 声明 | 地址 | TGSI 内存目标 | NIR |
|---|---|---|---|---|
| 有类型图像 | `dcl_uav_typed` | 元素坐标，原样 | 声明的纹理目标与格式 | `image_atomic`／`image_atomic_swap` |
| 原始缓冲图像 | `dcl_uav_raw` | `src0.x / 4` | `TGSI_TEXTURE_BUFFER`、`R32_UINT` | 同上 |
| 结构化缓冲图像 | `dcl_uav_structured` | `(src0.x * stride + src0.y) / 4` | 同上 | 同上 |
| 组内共享内存 | `dcl_tgsm_*` | 计算阶段换算 | `TGSI_FILE_MEMORY` | `shared_atomic`／`shared_atomic_swap` |
| 计数器 | `dcl_uav_structured` | 偏移 0 | `TGSI_FILE_BUFFER` | `ssbo_atomic` |

### 流程

1. 目标是 `g#` 时返回错误：组内共享内存的原子归计算阶段。
2. 目标是 `imm_atomic_alloc` 或 `imm_atomic_consume` 时用计数器，见下一节。
3. 其余原子要求目标是 `u#`，且阶段是顶点、几何、像素或计算、槽位是立即数、槽位已声明。
4. 换算地址。有类型目标的坐标原样；原始目标右移 2 位；结构化目标先算 `index * stride + byteOffset` 再右移 2 位。
5. 有类型目标的返回类型只允许 `UINT` 与 `SINT`，指令带 `R32_UINT` 或 `R32_SINT`。其他返回类型返回错误，原因写槽位与返回类型。
6. 发 TGSI 原子。有返回值的写第一个目的；没有返回值的、以及 `imm_atomic_*` 的第一个目的是 `null` 的（着色器不要旧值，例如 HLSL 的 `InterlockedExchange` 不取原值），旧值先落临时寄存器，随后释放。原子写内存照做；dxbc-spirv 的 `handleAtomic` 同样照发原子、只跳过 `null` 目的的写回 `[参考: ext-src/dxbc-spirv/dxbc/dxbc_converter.cpp 的 handleAtomic 与 storeDstModified]`。
7. 比较交换的次序不换：D3D 的 `src[1]` 是比较值、`src[2]` 是写入值，TGSI 的 `ATOMCAS` 同序。NIR 的 `image_atomic_swap` 把比较值放在 `src[3]`、写入值放在 `src[4]`。

### 计数器

1. `imm_atomic_alloc` 把计数器加 1，返回加之前的旧值。`imm_atomic_consume` 把计数器减 1，返回减之后的新值。
2. 落法是 `TGSI_FILE_BUFFER` 的 `ATOMUADD`，源 2 分别是 `+1` 与 `-1`，偏移 0。结果先取旧值。
3. alloc 把旧值 `MOV` 到目的。consume 再用 `UADD` 减 1 得到新值。目的是 `null` 时计数器照样加减，不写回结果。
4. 计数器只收结构化 UAV。追加缓冲的声明可以没有 `D3D11_SB_UAV_HAS_ORDER_PRESERVING_COUNTER` 标志。因此，只核声明是结构化的 `[SDK: um/d3d11TokenizedProgramFormat.hpp:2321-2345]`。
5. 计数器槽按程序次序紧排：第一次遇到一个 `u#` 时取下一个空槽（0、1、2……），同一个 `u#` 反复用同一个槽。槽号与 `u#` 无关，因为着色器缓冲槽只有 32 个（`PIPE_MAX_SHADER_BUFFERS`）而 `u#` 有 64 个。
6. 一个着色器最多 32 个计数器。第 33 个 `u#` 使建着色器失败，原因写着色器类型、`u#` 与上限。11_0 的 8 个 UAV 全部配计数器也放得下。
7. 映射表按 `u#` 定长 64 项，未用为 `UAV_COUNTER_SLOT_NONE`（`0xFF`），随翻译结果交给着色器对象。绑定侧按它把 `u#` 的隐藏计数缓冲绑到对应槽，换着色器时重绑。
8. NIR 侧是 `ssbo_atomic`。panfrost 的 `nir_lower_ssbo` 把它换成 `global_atomic`，再按 Valhall 的全局原子发指令。

### 约束

| 情形 | 原因里的关键内容 |
|---|---|
| 有类型 UAV 的返回类型不是 `UINT` 或 `SINT` | 槽位、返回类型、`not R32_UINT or R32_SINT` |
| 计数器用在原始或有类型 UAV 上 | 槽位、`need a structured UAV`、声明的种类 |
| 计数器超过 32 个 | 阶段、`u#`、`more than 32`、`32 shader buffer slots` |
| 计数器槽位 ≥ 64 | `u64` 与 `64 image slots` |
| 计数器没有结果寄存器 | 槽位、`append/consume needs a result register` |
| `g#` 上的计数器 | `append/consume counters belong to a UAV` |
| `g#` 原子进入 UAV 路径 | 操作码名与编号、`group shared memory atomics are translated by the compute path` |
| 原子目标不是 UAV | 操作码名与编号、操作数类型值 |
| 原子目标未声明 | `u1 is not declared` |

- 图像原子在 panfrost 上先由 `nir_lower_image_atomics_to_global` 换成 `image_texel_address` 加全局原子（`bifrost_compile.c`），再由 `lower_buf_image_access` 处理缓冲图像。
- 返回错误只记第一条原因，后续失败不改写文字。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 写掩码逐字拆成多条 `STORE`，每条目的掩码 `.x` | 当一条写入有多个分量时，NIR 的 `image_store` 分量数与写入的字对不上，单测核不出条数与字下标。因此一个分量发一条。 | 用整向量的目的掩码 | `Shader_tgsi_mem_store` |
| 写掩码必须有空洞检查 | 当掩码是 `.y` 或 `.xz` 时，D3D 不允许这种写法；只取掩码位会静默写到错位置。因此只接受无空隙的四种掩码。 | 只取掩码位 | `uav_check_store_mask` |
| `store_uav_typed` 拒绝非 `.xyzw` 掩码 | 当掩码少于四个分量时，D3D 规定四个分量都必须写，忽略掩码会静默接受坏输入。因此返回错误。 | 忽略掩码 | `Shader_tgsi_uav_store_typed` |
| `t#` 写入返回错误 | 当写的是只读 SRV 时，按 UAV 处理会写到错误的槽。因此返回错误。 | 按 UAV 处理 | `mem_resolve` |
| 计数器按程序次序接着色器缓冲槽，槽号不取 `u#` | 着色器缓冲槽只有 32 个，`u#` 有 64 个。按 `u#` 做槽号时 `u32`～`u63` 不能带计数器，是功能缺口；紧排后 64 个 UAV 里最多 32 个能带计数器，映射表随翻译结果交给绑定侧。 | 用隐藏的计数器图像；把上限提到 32 但仍保持槽号即 `u#` | `uav_counter_slot` |
| 有类型原子只收 `R32_UINT` 与 `R32_SINT` | 当格式是 `R32_FLOAT` 或归一化格式时，NIR 的校验不接受这种原子。因此返回错误。 | 不查格式 | `uav_typed_atomic` |
