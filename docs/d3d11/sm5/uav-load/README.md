---
id: D11-SM5-ULOAD
title: 可读写资源的声明与读取
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa/tests/sm5corpus/ps_uav_read.hlsl
  - mesa/tests/sm5corpus/ps_uav_raw_read.hlsl
  - mesa/tests/sm5corpus/vs_bufinfo.hlsl
  - mesa/tests/sm5corpus/vs_buffers.hlsl
---
# 可读写资源的声明与读取

把 SM 5.0 的原始与结构化缓冲 SRV、三种 UAV 的声明，以及 `ld_raw`、`ld_structured`、`ld_uav_typed` 与 `bufinfo` 翻成 TGSI。

## 职责

- 负责：把原始与结构化 SRV 声明成缓冲采样视图。
- 负责：把有类型、原始与结构化的 UAV 声明成图像。
- 负责：把 `ld_raw`、`ld_structured` 翻成按 32 位字的逐分量取数。
- 负责：把 `ld_uav_typed` 翻成按元素坐标的一次取数。
- 负责：把 `bufinfo` 翻成缓冲的字数，再换成字节数、结构数或元素数。
- 负责：阶段、槽位、步长与声明种类不合时返回错误，只留第一条原因。
- 不负责：写入、原子与计数器，归[可读写资源的写入与原子](../uav-store-atomic/README.md)（`D11-SM5-UATOM`）。
- 不负责：`g#` 的读写与原子，归[计算阶段与组内共享内存](../compute-stage/README.md)（`D11-SM5-CS`）。
- 不负责：DDI 侧的 SRV、UAV 视图与绑定，归[可读写资源](../../uav/README.md)（`D11-UAV`）。本模块只翻译。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 翻译状态与校验 | `D11-SM5-ULOAD-STATE` | 每次翻译从空状态开始；按阶段、槽位、维度与格式放行，返回错误只留第一条 | `ShaderTGSI_uav.c` 的 `Shader_tgsi_uav_begin`、`uav_fatal`、`uav_stage_name`、`uav_stage_has_images`、`uav_texture_target`、`uav_image_format`、`uav_immediate_index`、`uav_check_stride` |
| 声明 | `D11-SM5-ULOAD-DCL` | 把 SRV 与三种 UAV 声明成采样视图与图像，记下步长、`globallycoherent`（`glc`）与计数标志 | `ShaderTGSI_uav.c` 的 `Shader_tgsi_uav_dcl_resource`、`Shader_tgsi_uav_dcl_uav` |
| 读取 | `D11-SM5-ULOAD-RD` | `ld_raw`、`ld_structured` 换成字下标后逐分量取数（与 `g#` 共用一份实现）；`ld_uav_typed` 取一个元素；`u#` 访问的一致性限定符 | `ShaderTGSI_uav.c` 的 `mem_resolve`、`mem_base_address`、`mem_dword_address`、`mem_load_dword`、`Shader_tgsi_mem_ld`、`Shader_tgsi_uav_ld_typed`、`uav_qualifier` |
| 缓冲尺寸查询 | `D11-SM5-ULOAD-BUF` | `bufinfo` 取缓冲的字数，按声明换成字节数、结构数或元素数 | `ShaderTGSI_uav.c` 的 `Shader_tgsi_uav_bufinfo_uav`、`Shader_tgsi_uav_bufinfo_srv`、`uav_bufinfo_value`、`enum uav_bufinfo_kind` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.c` | 本模块的全部翻译：状态、声明、取数与 `bufinfo` 的换算 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c` | 分派 `DCL_RESOURCE_RAW`、`DCL_RESOURCE_STRUCTURED`、`DCL_UNORDERED_ACCESS_VIEW_TYPED`、`DCL_UAV_RAW`、`DCL_UAV_STRUCTURED`、`LD_UAV_TYPED`、`LD_RAW`、`LD_STRUCTURED` 与 `BUFINFO`；`bufinfo` 按操作数类型分类 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/ShaderTGSI.c` | 建好 `ureg` 之后调用 `Shader_tgsi_uav_begin`，每次翻译清零状态 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c` | 语料的 NIR 核对与返回错误的边界 |
| `mesa/tests/sm5corpus/ps_uav_read.hlsl`、`ps_uav_raw_read.hlsl`、`vs_bufinfo.hlsl`、`vs_buffers.hlsl` | 有类型 UAV 读取；原始与结构化 UAV 的读取与 `bufinfo`；顶点阶段的原始与结构化 SRV |

## 槽位约定

四条约定是定稿。写入、原子、计数器与 D3D11 侧的资源绑定都照它做。

| 编号 | 约定 |
|---|---|
| 1 | UAV `u#` 接图像槽 `#`。原始与结构化 UAV 是 `R32_UINT` 的缓冲图像，步长取自声明。 |
| 2 | 只读的原始与结构化 SRV `t#` 是 `R32_UINT` 的缓冲采样视图，用整数坐标的纹理取数读。 |
| 3 | 追加与消耗计数器按程序次序分一个紧排的着色器缓冲槽 `0`、`1`、`2`……，一个着色器最多 32 个；同一个 `u#` 反复用同一个槽。映射表（64 项，未用为 `0xFF`）随翻译结果交给着色器对象。 |
| 4 | D3D 的槽位号原样用作 TGSI 的槽位号。`t#` 用采样视图的 `#`，`u#` 用图像的 `#`。计数器不在此列，见第 3 条。 |

| D3D 资源 | TGSI 文件 | 槽位号 | 读取方式 | NIR |
|---|---|---|---|---|
| `t#` 原始、结构化 | `TGSI_FILE_SAMPLER_VIEW` | `#` | `SAMPLE_I`（整数坐标的纹理取数） | `nir_texop_txf`，`sampler_dim = GLSL_SAMPLER_DIM_BUF` |
| `t#` 有类型缓冲 | 同上 | `#` | `SAMPLE_I` | 同上 |
| `u#` 有类型、原始、结构化 | `TGSI_FILE_IMAGE` | `#` | `LOAD`／`RESQ` | `nir_intrinsic_image_load`／`image_size` |
| 计数器 | `TGSI_FILE_BUFFER` | 紧排的 `0`～`31`，与 `u#` 无关 | 原子加、减 1 | `ssbo_atomic`，`atomic_op = iadd` |

- `t#` 与 `u#` 是两个寄存器文件。D3D 的 `t0` 与 `u0` 在 TGSI 里都是 0 号槽，互不覆盖。SRV 有 128 个槽，11_0 的 UAV 有 8 个，11_1 是 64 个 `[SDK: um/d3d11.h:408、:842、:1054]`。
- 缓冲分成两种落法。panfrost 的 `panfrost_init_shader_caps` 在几何着色器模拟开着时（缺省，`RK_GS=0` 关闭）给顶点与几何阶段报 64 个图像槽与 32 个着色器缓冲槽，关着时这两个阶段为 0；像素与计算阶段一直有。顶点阶段读结构化与原始 SRV 只能用纹理取数。
- 图像槽上限取 `PIPE_MAX_SHADER_IMAGES`（64），覆盖 11_1 的 64 个 UAV。11_0 的 8 个用其中前 8 个。
- 计数器用紧排的着色器缓冲槽，一个着色器最多 32 个（`PIPE_MAX_SHADER_BUFFERS`）。像素与计算阶段都可用；11_0 的 8 个 UAV 全部配计数器也放得下，11_1 的 64 个 UAV 里最多 32 个能带计数器。
- 采样视图槽上限取 `SHADER_MAX_RESOURCES`（128），与已有的 SRV 共用（`ShaderTGSI_priv.h`）。
- 有类型 UAV 的读按返回类型带 `R32_FLOAT`、`R32_UINT` 或 `R32_SINT`，11_0 的视图只能是这三种；写入不带格式，按视图的格式转换。规则见[有类型 UAV 的格式](../../uav/design.md)。

## 测试

- 语料 `ps_uav_read`、`ps_uav_raw_read` 与 `vs_bufinfo` 整链通过；`vs_buffers` 从返回错误变为整链通过。
- 单测核对 NIR 的取数条数、槽位、格式与维度。有类型读是 1 条 `image_load`，槽位 1、`R32_FLOAT`、2D；原始与结构化读是 5 条 `image_load`（槽位 1 与 2、`R32_UINT`、缓冲）加 2 条 `image_size`，取数字下标是 1 与 4～7。
- 原始与结构化 SRV 的 `bufinfo` 另核两条缓冲 `txs`（槽位 0、1）与 TGSI 的换算：`SVIEWINFO` 之后接 `UMUL 4`（原始）与 `UDIV 2`（结构化、步长 8）。
- 手写用例核步长 8 的字下标 2～5，以及 `u0.yzwx` 的字下标 1、2、3、0。
- `uav_ld_typed_swizzle`：像素着色器 `ld_uav_typed r0.y, l(0,0,0,0), u0.xxxx`（`u0` 是 float 的 2D 图），`LOAD` 之后写 `r0` 的 `MOV` 写掩码只有 `y`、`y` 取读出值的 `x`，整链编过 panfrost v10。
- `ld_null`：`ld_raw null, l(0), u0.xxxx` 与 `ld_uav_typed null, l(0,0,0,0), u1.xyzw` 翻译成功，NIR 里没有图像读。
- 计数器槽的紧排用手写 token 流核 0、1、32、33 个计数器：TGSI 的缓冲槽按程序次序从 0 起，映射表 64 项逐项核（未用为 `UAV_COUNTER_SLOT_NONE`），同一个 `u#` 反复用同一个槽，超过 32 个时回错写着色器类型、`u#` 与上限。
- 返回错误的边界用合成 token 流逐项核对：顶点阶段读 UAV、未声明的槽位、槽位越界、步长 6、`ld_raw` 读有类型 SRV、`ld_uav_typed` 读原始 UAV、`bufinfo` 用在纹理 UAV 上。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 每个微模块的触发条件、流程与约束，槽位与格式的换算，设计选择 |

## 术语

- UAV：无序访问视图，D3D 的 `u#`。
- SRV：着色器资源视图，D3D 的 `t#`。
- 缓冲图像：`TGSI_TEXTURE_BUFFER` 的 `TGSI_FILE_IMAGE` 声明，格式是 `R32_UINT` 时按 32 位纹素访问。
- 缓冲采样视图：`TGSI_TEXTURE_BUFFER` 的 `TGSI_FILE_SAMPLER_VIEW` 声明，用整数坐标的纹理取数读。
- 结构步长：结构化缓冲里一个结构的字节数。
