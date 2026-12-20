# 可读写资源的声明与读取的设计

本文件写可读写资源的声明与读取的工作原理、流程、约束与设计选择。

## 概述

一次翻译共用三个结构和一个原因缓冲，都在 `ShaderTGSI_uav.c`：

- `struct uav_xlate`：本模块的状态，含 `ureg` 程序、程序类型、64 个图像声明与 128 个采样视图声明。
- `struct uav_image`：一个 UAV 声明的种类（有类型、原始、结构化）、纹理目标、格式、结构步长、`glc`、计数标志与 `ureg` 寄存器。
- `struct uav_resource`：一个 SRV 声明的种类与结构步长。
- 状态挂在 `Shader_xlate.uav` 上，`Shader_tgsi_uav_begin` 每次翻译分配；返回错误经 `SHADER_FATAL_FMT`，没有本模块自己的原因缓冲。

微模块的配合顺序：`STATE` 放行并校验，`DCL` 建声明并记下步长，`RD` 与 `BUF` 用声明取数。

依赖的原因：

- 依赖 `D11-SM5-FRAME`：本模块的入口由 `Shader_tgsi_sm5_opcode` 分派。分派入口不存在时，声明与取数都不会被调用，也无法在开发板上验证。
- 依赖 `D11-UAV-VIEW`：开发板上的判据是取数结果。没有 UAV 视图对象时，缓冲绑不上图像槽，取数无法验证。
- 依赖 `D11-UAV-BIND`：绑定不存在时图像槽里没有资源。取数读到的内容没有意义，无法在开发板上验证。

## D11-SM5-ULOAD-STATE 翻译状态与校验

### 触发条件

每次翻译开始时调用 `Shader_tgsi_uav_begin`。之后每条声明与每条取数先经过本节的位置校验。

### 流程

1. `Shader_tgsi_uav_begin` 把状态清零，记下 `ureg` 与程序类型。
2. `uav_stage_has_images` 放行顶点、几何、像素与计算四个阶段。外壳与域返回错误，原因写阶段名与操作码。
3. `uav_immediate_index` 要求槽位是一维立即数下标，并取出槽位号。
4. 槽位号按用途比上限：图像 64、采样视图 128；计数器不按 `u#` 取槽，按程序次序紧排成 0～31（最多 32 个，超过时建着色器失败，见[计数器](../uav-store-atomic/design.md#计数器)）。
5. `uav_texture_target` 把资源维度换成纹理目标。`uav_image_format` 把返回类型换成图像格式。
6. `uav_fatal` 只写第一条原因。已有原因时直接返回，后面的失败不改写文字。

### 约束

| 情形 | 原因里的关键内容 |
|---|---|
| 外壳、域阶段声明或读取 UAV | 阶段名、操作码名与编号、`no UAV image slots` |
| 槽位不是一维立即数 | 操作码名与编号 |
| UAV 槽位 ≥ 64 | `u64` 与 `64 image slots` |
| SRV 槽位 ≥ 128 | `t#` 与 `128 resource slots` |
| 结构化步长为 0 或不是 4 的倍数 | 槽位、步长、`nonzero multiple of 4` |
| 同一槽位重复声明 | 操作码名与槽位 |
| 读取未声明的槽位 | `u1 is not declared` 一类 |
| `ld_raw` 读有类型缓冲 SRV | `not declared as a raw or structured buffer` |
| `ld_raw` 与 `ld_structured` 用错声明 | 声明是 raw 还是 structured |
| `ld_uav_typed` 读非有类型 UAV | `not a typed image` |
| `bufinfo` 用在纹理 UAV 上 | 槽位与 `is not a buffer` |
| 有类型 UAV 的返回类型不支持 | 槽位与返回类型值 |
| 有类型 UAV 的四个返回类型不一致 | 槽位、分量号与两个取值 |
| UAV 的维度不是 D3D 允许的六种 | 槽位与维度值 |

- 原因都是英文，含操作码名与编号。
- 着色器整体失败由 `Create*Shader` 计数并上报运行时。翻译层不中止进程。

## D11-SM5-ULOAD-DCL 声明

### 触发条件

读到 `dcl_resource_raw`、`dcl_resource_structured`、`dcl_uav_typed`、`dcl_uav_raw` 或 `dcl_uav_structured` 时进入本节。

### 指令对照

| D3D 操作码 | 编号 | TGSI 落法 | 校验 |
|---|---|---|---|
| `dcl_resource_raw t#` | 161 | `ureg_DECL_sampler_view`，`TGSI_TEXTURE_BUFFER`，四个 `TGSI_RETURN_TYPE_UINT` | 槽位是一维立即数；不重复声明 |
| `dcl_resource_structured t#, stride` | 162 | 同上，另记步长 | 同上；步长非 0 且是 4 的倍数 |
| `dcl_uav_typed u# (ret,ret,ret,ret)` | 156 | `ureg_DECL_image`，目标取自维度，格式取自第一个返回类型 | 只允许缓冲、1D、1D 数组、2D、2D 数组、3D；返回类型只允许 `UNORM`、`SNORM`、`SINT`、`UINT`、`FLOAT` |
| `dcl_uav_raw u#` | 157 | `ureg_DECL_image`，`TGSI_TEXTURE_BUFFER`，`PIPE_FORMAT_R32_UINT` | 槽位与重复声明；记录 `glc` |
| `dcl_uav_structured u#, stride` | 158 | 同上，另记步长 | 步长非 0 且是 4 的倍数；记录 `glc` 与计数标志 |

### 流程

1. SRV 先校验槽位、步长与重复声明。通过后写 `sx->resources[slot].target` 与 `sx->sv[slot]`。
2. UAV 先校验阶段、槽位与重复声明。有类型时再核四个返回类型一致、维度与格式；结构化时核步长。
3. 记下 `glc` 与计数标志，再用 `ureg_DECL_image` 声明图像。

### 约束

- SRV 与 UAV 的声明写 SM4 已有的状态（`sx->resources`、`sx->sv`）。取数与 `bufinfo` 因此不用区分是不是 5.0 的声明。
- `glc`（`globallycoherent`）决定 `u#` 访问的限定符，见下面的“访问的一致性”；计数标志不看：追加与消耗计数器只核声明是结构化的。
- 图像声明的 `wr` 恒为 true，`raw` 恒为 false。`raw` 表示按字节访问的图像，本项目的缓冲图像都按 `R32_UINT` 的纹素访问。
- 操作码编号与 WDK 头的枚举逐个同值 `[SDK: um/d3d11TokenizedProgramFormat.hpp:261-321]`。
- 步长的单位是字节。读写单位是 32 位字。因此，D3D 要求步长是 4 的倍数。
- 有类型 UAV 的声明只记返回类型，`DCL IMAGE` 带 `PIPE_FORMAT_NONE`。`ld_uav_typed` 按返回类型带格式：`FLOAT`、`UINT`、`SINT` 带 `R32_FLOAT`、`R32_UINT`、`R32_SINT`，`UNORM`、`SNORM` 带 `R8G8B8A8_UNORM`、`R8G8B8A8_SNORM`（`ShaderTGSI_uav.h` 的 `uav_typed_format`）。
- D3D 的声明只写返回类型，实际格式由绑定的图像视图提供。三种用法的格式规则与依据见[有类型 UAV 的格式](../../uav/design.md)。

### 访问的一致性

规范规定没有声明 `globallycoherent` 的 UAV，写入只保证在本线程组内可见；声明了的跨线程组可见；图形阶段的 UAV 一律按 globally coherent 处理 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 22.17.7 节 sync 的 _uglobal 说明]`。`uav_qualifier` 据此给 `u#` 的读、写与原子（原始、结构化与有类型三种）带 `TGSI_MEMORY_COHERENT`：声明带 `glc`，或阶段不是计算阶段。`tgsi_to_nir` 把它落成 `ACCESS_COHERENT`。dxbc-spirv 同样把 `globallycoherent` 落成一致性标志 `[参考: ext-src/dxbc-spirv/dxbc/dxbc_resources.cpp:955-956]`。panfrost 的编译器目前不读 `ACCESS_COHERENT`，带上标志不改变生成的代码，只让 NIR 的语义完整。追加与消耗计数器的着色器缓冲访问本身是原子，不另带限定符。

## D11-SM5-ULOAD-RD 读取

### 触发条件

读到 `ld_raw`、`ld_structured` 或 `ld_uav_typed` 时进入本节。

### 指令对照

| D3D 指令 | 字下标 | TGSI | NIR |
|---|---|---|---|
| `ld_raw dst, srcByteOffset, t#` | `srcByteOffset / 4 + swizzle[i]` | 每个目的分量一条 `SAMPLE_I` | `nir_texop_txf` |
| `ld_raw dst, srcByteOffset, u#` | 同上 | 每个目的分量一条 `LOAD` | `image_load` |
| `ld_structured dst, srcAddress, srcByteOffset, t#` | `(srcAddress * stride + srcByteOffset) / 4 + swizzle[i]` | 同 `ld_raw` 的 `t#` | 同 `ld_raw` 的 `t#` |
| `ld_structured dst, srcAddress, srcByteOffset, u#` | 同上 | 同 `ld_raw` 的 `u#` | 同 `ld_raw` 的 `u#` |
| `ld_uav_typed dst, coord, u#` | 坐标原样 | 一条 `LOAD` | `image_load` |

### 流程

1. 目标操作数是 `t#` 时按 SRV 校验，是 `u#` 时按 UAV 校验。种类不符时返回错误。
2. 原始：字下标是 `srcByteOffset` 右移 2 位。结构化：先计算 `index * stride + byteOffset`，再右移 2 位。
3. 每个写到的分量发一条取数。坐标是字下标加 `swizzle[chan]`，结果先落临时寄存器。
4. `t#` 用 `ureg_tex_insn` 发 `SAMPLE_I`，`u#` 用 `ureg_memory_insn` 发 `LOAD`。取到的值用 `MOV` 写进目的的那个分量。
5. `ld_uav_typed` 用元素坐标发一条 `LOAD`，再用 `MOV` 写目的；`MOV` 的源按 `u#` 操作数的分量选择排 `LOAD` 读出的四元组。
6. 目的是 `null` 时三条读指令都不发：读没有副作用。

### 约束

- `ld_uav_typed` 的 `srcUAV[.swizzle]` 决定读出的四元组怎样排到目的的各分量，与 `ld` 的 `srcResource` 同一规则。D3D11 功能规范 22.4.8：“the behavior is identical to the ld instruction if called as: ld dst0[.mask], srcAddress[.swizzle], srcUAV[.swizzle]”。fxc 把单分量的读结果放进 `r#.y` 时写成 `ld_uav_typed r0.y, …, u0.xxxx`，不按分量选择排就把 `.y` 填成读出值的 `.y`（单分量格式为 0）。
- D3D 的 `src0[.swizzle]` 选 16 字节窗口里的第几个 32 位字。目的写掩码只决定写哪几个分量。
- 地址算法照 D3D 文档的伪代码：`ReadLocation = BufferContents + BufferStride * srcAddress + srcByteOffset`，再对 16 字节窗口应用 `src0[.swizzle]`。因此，第 i 个目的分量的字下标是基址加 `swizzle[i]`。
- 例：`dcl_uav_structured u0, 16` 加 `ld_structured r0.xyzw, l(1), l(0), u0.xyzw` 读字 4、5、6、7。单测核 NIR 的四条取数坐标正是这四个值。
- 目的写掩码稀疏时只取写到的分量。
- 缓冲图像在 panfrost 上先由 `lower_buf_image_access` 换成纹素地址加内存读写（`bifrost_compile.c`）。该 pass 只认非 deref 的 intrinsic，`tgsi_to_nir` 因此把图像的 `src[0]` 换成图像下标。

## D11-SM5-ULOAD-BUF 缓冲尺寸查询

### 触发条件

读到 `bufinfo`，且源是缓冲 SRV 或缓冲 UAV 时进入本节。

### 流程

1. UAV 用 `RESQ` 取图像尺寸。SRV 用 `SVIEWINFO` 取视图尺寸。
2. 原始缓冲把字数乘 4 得字节数。结构化缓冲把字数除以 `stride / 4` 得结构数。有类型缓冲原样。
3. 结果写进 `.x`，四个分量同值。

### 约束

| 缓冲 | 返回值 |
|---|---|
| 有类型缓冲 | 元素个数 |
| 原始缓冲 | 字节数 |
| 结构化缓冲 | 结构数 |

- `bufinfo` 只收缓冲。纹理 UAV 的 `GetDimensions` 由 `resinfo` 翻。
- HLSL 的 `GetDimensions` 取的结构步长不来自 `bufinfo`。fxc 把步长写成立即数。因此，本模块不把步长放进 `.y`。
- panfrost 对 `PIPE_BUFFER` 的 `txs` 与缓冲图像的尺寸系统值都用 `u.buf.size / blocksize` 计算（`pan_cmdstream.c`）。
- 缓冲图像的 `RESQ` 已验证可用。语料 `ps_uav_raw_read` 的两条 `bufinfo` 在 NIR 里是两条 `image_size`，槽位 1 与 2，整链编出非空二进制。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| `bufinfo` 四个分量写同一个数 | 当四个分量写不同的数时，着色器读到的值违反 D3D 的规定。因此四个分量写同一个数，步长由 fxc 写成立即数。 | 按参考实现写（结构数、步长、0、1） | `uav_bufinfo_value`；`[网页: https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/bufinfo---sm5---asm-]` |
| 缓冲 UAV 的尺寸用 `RESQ` | 当 `bufinfo` 改用动态做法时，DDI 侧要每帧往常量缓冲写记录。因此用 `RESQ`，panfrost 对缓冲图像有尺寸系统值，单测已编过。 | 动态 `bufinfo`：由 DDI 每帧写常量缓冲 | `Shader_tgsi_uav_bufinfo_uav` |
| `ld_raw` 也按 `src0[.swizzle]` 取字 | 当源 swizzle 不是 `xyzw` 时，按目的分量顺序取会读到别的字。因此第 i 个分量取基址加 `swizzle[i]`。 | 按目的分量顺序取 | `Shader_tgsi_mem_ld`、`mem_dword_address` |
| `g#`、`u#`、`t#` 的原始与结构化访问共用一份 | 三种存储各写一遍地址换算时，写掩码检查、原子源的取法与寻址单位已经出现差异。因此只留一份地址换算与逐字读写，存储类别只决定寻址单位（`g#` 按字节、`u#`、`t#` 按 32 位字）与指令。 | 每种存储各写一份 | `mem_resolve`、`mem_base_address`、`mem_dword_address` |
| 原始与结构化 SRV 在顶点阶段用采样视图 | `t#` 是采样视图绑定；图像槽在 11_1 设备上留给 `u#` 的 UAV 与计数槽。因此这两类 SRV 声明成缓冲采样视图。 | 也声明成图像 | `Shader_tgsi_uav_dcl_resource`、`panfrost_init_screen_caps`（`pan_screen.c`） |
| 外壳、域阶段的 UAV 返回错误 | 当 panfrost 对这两个阶段报 0 个图像槽与 0 个着色器缓冲槽、输出合并侧也没有把它们接进绑定时，声明与取数都绑不上。因此返回错误。 | 不连同曲面细分的几何链就放开外壳与域 | `uav_stage_has_images` |
| 顶点与几何阶段的 UAV 按 11_1 放行 | 当设备是 11_1 时，输出合并侧把同一批 `u#` 与计数槽绑给顶点、几何与像素三个阶段，翻译按像素阶段的同一套规则放行声明、取数、写入与原子；驱动侧对这两个阶段的图像槽与着色器缓冲槽另行报告。 | 顶点与几何继续只按像素与计算放行；把外壳与域也在这一段一并放开 | `uav_stage_has_images`、`UavBindOutputMerger` |
