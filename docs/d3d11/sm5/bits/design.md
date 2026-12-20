# 位运算与类型转换的设计

本文件写位运算与类型转换的换算、流程与设计选择。

## 概述

分派入口 `Shader_tgsi_sm5_opcode` 按操作码编号把本组的指令交给三个微模块。每条指令在一个 `case` 里换算，展开成多条 TGSI 的几条各有自己的函数。

三条约定适用于本组全部指令：

- 每条指令逐分量运算。目的写掩码由操作数翻译层带到 TGSI 的 `dst`。
- 目的操作数是 `null` 时整条不发。`sm5_dst_operand` 返回空目的，`tgsi_to_nir` 不为 `TGSI_FILE_NULL` 的目的寄存器做处理。各展开函数的临时寄存器在 null 目的判断之后申请，提前返回时不留下没交还的寄存器。
- 分派入口 `Shader_tgsi_sm5_opcode` 的各项按有没有记下失败原因返回（`!dx10_shader_fatal_reason()`）；失败时整条着色器作废，字节码在指令收尾转储一次。
- 操作数的寄存器、立即数、常量缓冲、相对寻址、swizzle 与修饰符与 4.x 共用一份实现，经 `Shader_tgsi_translate_dst`、`Shader_tgsi_translate_src` 两个导出入口调用。

依赖的原因：

- 依赖[翻译框架](../framework/README.md)（`D11-SM5-FRAME`）：框架没有把编号 113 及以后的操作码送进分派时，程序不会进入本组的 `case`，指令无法翻译，也无法核对。
- 依赖[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/sm4/README.md)（`D3D-SHD-SM4`）：本组不自己拆操作数，也不自己声明临时寄存器。操作数翻译不可用时本组每条指令都发不出 TGSI。
- 依赖[Mali 编译器](../../../umd-common/shader-compiler/compiler/README.md)（`UMC-CC-COMP`）：单测要求 panfrost 编出非空二进制。编译链不通时用例判失败，换算结果无法确认。

## D11-SM5-BITS-FIELD 位域与条件交换

### 触发条件

分派入口读到 `countbits`、`bfrev`、`firstbit_lo`、`firstbit_hi`、`firstbit_shi`、`ubfe`、`ibfe`、`bfi`、`swapc` 时进入本节。

### 指令

| D3D 指令 | D3D 语义 | TGSI 落法 |
|---|---|---|
| `countbits` | 数 1 的个数 | `POPC` |
| `bfrev` | 32 位反转 | `BREV` |
| `firstbit_lo` | 从最低位数起，第一个 1 的下标；没有 1 时 -1 | `LSB` |
| `firstbit_hi` | 从最高位数起，第一个 1 的下标；没有 1 时 -1 | `UMSB` 加换算 |
| `firstbit_shi` | 带符号：从最高位数起，第一个与符号位不同的位；全同（0 或 -1）时 -1 | `IMSB` 加换算 |

### 流程

1. `expand_firstbit_hi` 按是否带符号发 `UMSB` 或 `IMSB`，结果存进临时寄存器。
2. 换算 `adjusted = 0 - raw + 31`，即 `31 - raw` 的无符号回绕。
3. `raw` 为 `0xffffffff` 时结果取 `0xffffffff`，否则取 `adjusted`。用 `USEQ` 判等、`UCMP` 选择。
4. 三个临时寄存器用完交还。
5. `emit_bfe` 把位宽与偏移各与 `31` 相与，结果存进两个临时寄存器；再把位宽夹到 `min(位宽, 32 - 偏移)`（`sm5_clamp_bitfield_width`：`INEG`、`UADD 32`、`UMIN`）。
6. `emit_bfe` 发 `UBFE` 或 `IBFE`，源依次是值、偏移、位宽。
7. `emit_bfi` 同样先取低 5 位、夹位宽，再发 `BFI`。源依次是底值、插入值、偏移、位宽。
8. `emit_swapc` 把两个源先抄进临时寄存器，再按条件发两条 `UCMP`。目的与源同寄存器时，后一条仍读到原值。

### 约束

- D3D 从最高位数起：位 31 是 0，位 0 是 31。TGSI 的 `UMSB`、`IMSB` 从最低位数起，无位可数时得 `0xffffffff`。
- `IMSB` 本身已按“最高的与符号位不同的位”定义，与 D3D 的带符号 `firstbithigh` 相同。因此 `firstbit_shi` 与 `firstbit_hi` 只差 `IMSB` 与 `UMSB` 这一步。
- D3D 只取位宽与偏移的低 5 位，偏移 33 因此等同偏移 1。
- `ubfe`、`ibfe` 位宽为 0 时结果是 0，这是 `UBFE`、`IBFE` 的定义。
- `bfi` 位宽为 0 时掩码为 0，结果是底值。D3D 的掩码公式 `(((1 << width) - 1) << offset) & 0xffffffff` 在 `width = 0` 时同样为 0。
- 偏移与位宽之和超过 32 时 D3D 有定义：`ubfe`、`ibfe` 取 `src >> offset`，位宽超出剩余位数时只含剩下的位；`bfi` 的掩码截在 32 位 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/ubfe--sm5---asm-；https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/ibfe--sm5---asm-；https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/bfi---sm5---asm-]`。
- D3D11 功能规范的伪代码（22.11.6 `ibfe`，`ubfe` 同形）：“`if( width == 0 ) { dest = 0 } else if( width + offset < 32 ) { shl dest, src2, 32-(width+offset); ishr dest, dest, 32-width } else { ishr dest, src2, offset }`”；22.11.2 `bfi`：“`bitmask = (((1 << width)-1) << offset) & 0xffffffff`”。
- TGSI 在 `offset + bits > 32` 时未定义 `[参考: mesa/src/mesa-26.0.8/docs/gallium/tgsi.rst:1597-1639]`，`tgsi_to_nir` 把三条指令落成 NIR 的 `ibitfield_extract`、`ubitfield_extract`、`bitfield_insert`，同样未定义。位宽夹到 `32 - 偏移` 之后两者之和不超过 32：位宽 0 仍得 0（`bfi` 得底值），位宽 + 偏移 < 32 时不变，否则恰好取到第 31 位，`ibfe`/`ubfe` 的结果就是 `src >> offset`（算术或逻辑右移），`bfi` 的掩码就是截在第 31 位的那一段，与 D3D 一致。
- 例（期望值按规范伪代码用脚本计算）：`ibfe(16, 24, 0x80123456) = 0xffffff80`、`ubfe(16, 24, 0x80123456) = 0x80`、`bfi(16, 24, 0xab, 0x12345678) = 0xab345678`。不夹位宽时 `ibfe` 一例在 NIR 常量折叠里得 `0x00005600`。
- `ibfe` 按位宽做符号扩展：`0xffffff00` 取 bit 8..15 得 `0xffffffff`。
- `swapc` 的条件非 0 时交换两个目的，0 时按原值写入。

## D11-SM5-BITS-CARRY 带进位加减与字节差和

### 触发条件

分派入口读到 `uaddc`、`usubb` 或 11.1 的 `msad` 时进入本节。

### 流程

1. `emit_uaddc` 用 `UADD` 求和，用 `USLT(和, 被加数)` 求进位，再用 `UCMP` 折成 0 或 1。
2. `emit_usubb` 用 `INEG` 取 `-b`，用 `UADD(a, -b)` 求差，用 `USLT(a, b)` 求借位，再折成 0 或 1。
3. 两个目的都先计算并存入临时寄存器，再写入目的。
4. `emit_msad` 按字节展开，4 个分量一起算：对字节号 j = 0..3，参考值与源值各右移 `8j` 位再取低 8 位，用 `UMAX` 减 `UMIN` 求绝对差，参考字节为 0 时用 `USNE` 得到的掩码清零，再累加到临时寄存器。
5. 4 个字节都加完后，临时寄存器一次写入目的。

### 约束

- TGSI 没有整数减法。差用 `UADD(a, INEG(b))` 得到，与模 2^32 的减法结果相同。
- 字节码里的 `msad` 逐分量运算，3 个源是参考值、源值、累计值，目的第 c 个分量只看三个源的第 c 个分量：`ref[c][j] = (src0.c >> (8j)) & 0xff`，`src[c][j] = (src1.c >> (8j)) & 0xff`，`dst.c = src2.c + Σ(j = 0..3) 掩码项`。掩码项在 `ref[c][j] == 0` 时是 0，否则是 `|src[c][j] - ref[c][j]|`。
- HLSL 的 `msad4(reference, source, accum)` 与字节码的 `msad` 不是同一层语义：`source` 是 `uint2` 共 8 个字节，结果的第 c 个分量取第 c 到 c+3 个字节。fxc 先把 `source.xy` 拼成 4 个 32 位窗口 `window[c] = (source.x >> 8c) | (source.y << (32 - 8c))`（c = 0 时就是 `source.x`），把参考值复制到 4 个分量，再发一条逐分量的 `msad`。fxc 10.1 对探针 `sm5_bits` 编出的形状是 `msad r1.xyzw, r1.xxxx, r3.xyzw, r5.xyzw`。
- 当翻译层按 HLSL 的语义把源 1 再当成 8 个字节取时，窗口被错开两次，第 1 到 3 个分量全错。开发板实测：这样翻译时探针 `sm5_bits` 第 17 个字（线程 0 的第 1 个分量）得 `0x7f`，WARP 得 `0x32`。
- 目的常与某个源同寄存器，例如上面的形状里目的与参考值都是 `r1`。因此结果先放临时寄存器，最后一次写目的；逐分量写目的会让后面的分量读到改过的源。
- `ref[c][j] == 0` 的那一项完全不计差，不是把差当成 0 再相加。这是 D3D 文档的 masked 规则 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-msad4]`。
- HLSL 文档的示例：参考 `0xA100B2C3`、源 `0xD7B0C372` 与 `0x4F57C2A3`、累计 `{1,2,3,4}` 得 `{153,6,92,113}`。字节码一层的输入是参考值复制到 4 个分量、源是 4 个窗口 `{0xD7B0C372, 0xA3D7B0C3, 0xC2A3D7B0, 0x57C2A3D7}`，单测按这组值核对。
- 字节按无符号数处理。返回值只保证 65535 以内的结果，超过时 D3D 说未定义，本模块不做额外检查。
- 一条 `msad` 约 42 条 TGSI 指令：4 个字节各 10 条，加首尾两条 `MOV`。

## D11-SM5-BITS-FP16 浮点倒数与半精度转换

### 触发条件

分派入口读到 `rcp`、`f16tof32`、`f32tof16` 时进入本节。

### 流程

1. `emit_rcp` 把源抄进临时寄存器，再对 4 个分量各发一条标量 `RCP`。目的写掩码为空的份不发。
2. `expand_f16tof32` 只取源的低 16 位，拆出符号、指数、尾数三部分。
3. 正规数的 float 指数是半精度指数加 112，尾数左移 13 位。
4. 次正规数的值是尾数乘 2^-24。用 `UMSB` 找尾数最高位，再用整数移位与加法拼出 float 的指数与尾数，不经过浮点运算。
5. 指数 0 且尾数为 0 时结果是 ±0；指数 31 且尾数为 0 时结果是 ±Inf；尾数非 0 时结果是 NaN，保留尾数并置静默位。
6. `expand_f32tof16` 把源抄进临时寄存器后按位取符号、指数、尾数，再按指数分档写入结果。

### 约束

- `rcp` 对 0 得 `+Inf`，对 -0 得 `-Inf`，对 `+Inf` 得 `+0`，符号跟随源。`tgsi_to_nir` 把 `RCP` 映成 `nir_op_frcp`，常量折叠按 `1.0f / x` 算。
- `f32tof16` 按 D3D 的规则向零舍入：尾数直接截掉低 13 位，不做四舍五入 `[网页: https://microsoft.github.io/DirectX-Specs/d3d/archive/D3D11_3_FunctionalSpec.htm]`。
- float 指数 113..142 对应 f16 指数 1..30。指数小于 113 的数得 ±0，符号保留，2^-24 这类 f16 次正规数因此是 0。
- 向零舍入的截断点：`1.0 + 3×2^-11` 给 `0x3c01`。
- 超出 f16 范围的有限数得 ±Inf。D3D 允许 ±Inf 或 ±MAX_FLOAT16 两种结果。
- 输入 ±Inf 时结果是 ±Inf；输入 NaN 时结果是静默 NaN（`0x7e00`），符号位保留。
- 结果只写低 16 位，高 16 位清 0。D3D 只定义低 16 位，清高位是合法选择。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `firstbit_hi` 与 `firstbit_shi` 用 `UMSB`、`IMSB` 加一次换算 | 当把 TGSI 的扫描结果原样写入目的时，D3D 要的下标从最高位数起，与 TGSI 的方向相反。因此先算 `31 - raw`，再在 `raw` 为 `0xffffffff` 时保留该值。 | 在 TGSI 里新增一条从最高位数起的扫描指令 | `expand_firstbit_hi` |
| 位宽与偏移先取低 5 位 | 当字节码给出超过 31 的位宽或偏移时，TGSI 的位域指令按未定义处理，D3D 按低 5 位取值。因此先把两者各与 `31` 相与，再把结果送进指令。 | 原样传进位宽与偏移 | `emit_bfe`、`emit_bfi` |
| 进位与借位用无符号比较后折成 0 或 1 | 当 `uaddc` 的结果写成 `USLT` 的布尔值时，后端看到的是全 1 或 0，D3D 要的是 1 或 0。因此再发一条 `UCMP` 把布尔值折成 0 或 1。 | 直接写入 `USLT` 的结果 | `emit_uaddc`、`emit_usubb` |
| `msad` 展开成整数运算，不新增 TGSI 操作码 | 当一条 `msad` 走新增操作码时，`tgsi_to_nir` 与 panfrost 都要各加一段实现，而这条指令在语料里很少出现。因此按字节展开成已有的整数指令，代价是约 42 条 TGSI。 | 给 TGSI 与 NIR 各加一条字节差和指令 | `emit_msad` |
| `msad` 按字节码的逐分量语义翻译，4 个分量一起算 | 当按 HLSL `msad4` 的 8 字节语义翻译字节码时，fxc 已经拼好的窗口会再错开一次，第 1 到 3 个分量与 WARP 不同。因此每个分量只取三个源的同一分量，用向量指令一次算 4 个分量，结果经临时寄存器写入目的。 | 按 HLSL 语义取 `src1.xy` 的 8 个字节、逐分量写目的 | `emit_msad`；探针 `sm5_bits` 与 WARP 逐位比 |
| 半精度转换按位拆分，不走浮点运算 | 当用浮点乘 2^-24 换算次正规数时，结果依赖后端的浮点行为，而 TGSI 不保证这一点。因此用 `UMSB` 与整数移位拼出 float 的位型。 | 用 `F16` 一类浮点指令换算 | `expand_f16tof32` |
| `f32tof16` 向零舍入并清高 16 位 | 当按就近舍入换算时，结果的低位与 D3D 的规定不同。因此截掉低 13 位，并把高 16 位清 0。 | 就近舍入；保留高位 | `expand_f32tof16` `[网页: https://microsoft.github.io/DirectX-Specs/d3d/archive/D3D11_3_FunctionalSpec.htm]` |
| 双精度指令一律回错 | 当把双精度拆成两条 32 位指令时，结果与 D3D 的 64 位语义不同，应用会得到错误的数值。因此整条回错，原因写明硬件没有 FP64。 | 拆成两条 32 位指令近似 | `sm5_reject_double` |
| 目的为 `null` 时整条不发 | 当把 `TGSI_FILE_NULL` 的目的寄存器发给 `tgsi_to_nir` 时，它不做处理，翻译会失败。因此整条不发，结果本来就丢弃。 | 发到临时寄存器 | `sm5_dst_operand` |
