# Mali 编译器在本项目的改动

- 文档号：`UMC-CC-COMP`。

本文件逐项说明本项目对 Mali 编译器做的可移植性改动、D3D 需要的两个 NIR pass 与多视口一组 pass：为什么改、改成什么样；另记一项保持上游原样的字段（顶点输入掩码的宽度）为什么不改。寄存器分配、溢出、调度与 shuffle 编法的改动写在[计算性能修复的设计](../../../compute/ai-inference/perf-fixes/design.md)，各项的位置见 [README.md](README.md) 的"本项目改了什么"。代码路径相对 mesa 源码树的 `src/panfrost/compiler/`。

## MSVC ABI 下的位域类型

clang-cl 按 MSVC ABI 处理位域，与 GCC 的规则有两点不同：

- 枚举位域按 int 处理，是有符号的。`enum X f : 3` 存 4～7 读回 -4～-1，`==`、switch、查表全错。
- 声明类型大小不同的相邻位域不共用存储单元。1 字节类型（bool）的位域不和 4 字节类型的共用，会把 packed 结构拆散。

本项目加两个宏，MSVC ABI 下把这些位域换成无符号整数类型，Linux 的 GCC/clang 下保持原类型：

- `BI_BF(type)`：MSVC ABI 下展开成 `unsigned`。用于指令表与硬件编码结构，见 `bifrost/bifrost.h`。
- `BI_INDEX_BF(type)`：MSVC ABI 下展开成 `uint32_t`。用于 `bi_index`（中间表示的寄存器引用），这个结构要求整体 8 字节，`bi_index_to_key` 的 static_assert 卡着，见 `bifrost/compiler.h`。

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 枚举位域换 `unsigned`，bool 位域也换 `unsigned` 或 `uint32_t` | 宽度不变；枚举（int）与 unsigned 同为 4 字节，MSVC 的存储单元划分不变；那几个 bool 只被赋 0/1，按无符号读不变号 | 保留上游类型：Windows 上值变负、结构变大，编译器算错；改手工移位掩码：改动大，还丢位域的可读性 | `bifrost/bifrost.h`、`bifrost/compiler.h` |

用到这两个宏的位置：

| 文件 | 结构 |
|---|---|
| `bifrost/bifrost.h` | 指令包头 `bifrost_header`、纹理操作 `bifrost_texture_operation`、双纹理操作 |
| `bifrost/bi_opcodes.h.py` | 指令属性表 `bi_op_props`（脚本生成指令表头） |
| `bifrost/valhall/valhall.h` | Valhall 指令表 `va_src_info`、`va_opcode_info` |
| `bifrost/compiler.h` | `bi_index`（`BI_INDEX_BF`） |

## POSIX 可移植

| 位置 | 改动 | 原因 |
|---|---|---|
| `midgard/midgard_compile.c` | Windows 下不包含 `<err.h>` | BSD 头，Windows 没有；本文件也没用到 `err()`/`warn()` |
| `bifrost/bi_spill_ssa.c` | 补包含 `c99_alloca.h` | `alloca` 在 Windows 的 `<malloc.h>`；x64 上碰巧经 SSE 头带进来，ARM64 没有 |

## Windows 上不编的测试

两组 C++ 编译器测试（`bifrost/test`、`bifrost/valhall/test`）用 POSIX 的 `open_memstream`，且 MSVC ABI 下枚举底层类型是 int，`compiler.h` 里 `.value = <枚举>` 成了收窄错误。只在 Windows 上不编，测试本身不改，见 `meson.build`。Valhall 反汇编测试（`test-disassembler.c`）同样不编；Python 的 `valhall_asm` 汇编测试与平台无关，仍编，见 `bifrost/valhall/meson.build`。本项目加的 C 单测与重放工具在 Windows 上也编，见 [testing.md](testing.md)。

## 顶点输入掩码：attributes_read 与 attributes_read_count

- 含义：`struct pan_shader_info`（`pan_compiler.h`）的这两项只对顶点着色器有值，由 `pan_shader_update_info`（`pan_compiler.c`）写入。`attributes_read` 是 NIR 的 `info.inputs_read`，第 n 位是位置号 n（`gl_vert_attrib`）；`attributes_read_count` 是其中置位的个数；`attribute_count` 由它起算，v5 及以前再按顶点号、实例号的特殊槽取大，各阶段再加图像与（v6～v8）纹理缓冲的个数。
- 位号：通用输入 i 的位置号是 `VERT_ATTRIB_GENERIC0 + i`，`VERT_ATTRIB_GENERIC0` 是 15（`src/compiler/shader_enums.h`）。D3D11 前端（`tgsi_to_nir.c`）与 Vulkan 的 `spirv_to_nir` 都这样记，输入 i 在第 15 + i 位：输入 0～16 在第 15～31 位，输入 17～31 在第 32～46 位。
- 宽度：`info.inputs_read` 是 64 位，这两项是 32 位的 `unsigned`。写入时第 32 位及以上丢掉，计数按截断后的值求。上游 mesa 26.0.8 同为 32 位 `[参考: mesa 26.0.8/src/panfrost/compiler/pan_compiler.h 的 struct pan_shader_info]`。
- 读者：都只在 v7 及以前编译。这些架构的顶点输入上限是 16（gallium 的 `pan_screen.c` 报 `max_inputs` 为 16；PanVK 的 `MAX_VS_ATTRIBS` 为 16），最高位号是 15 + 15 = 30，不截断。

| 读者 | 读的字段 | 编译的架构 |
|---|---|---|
| gallium `pan_cmdstream.c` 的 `panfrost_emit_vertex_data`（顶点缓冲按属性逐个发） | `attributes_read_count`、`attribute_count` | v4～v7 |
| gallium `pan_cmdstream.c` 的 `panfrost_update_state_3d`（按起始实例重发属性的判断） | `attributes_read_count` | v4～v7 |
| gallium `pan_cmdstream.c` 的 `panfrost_emit_image_texbuf_attribs` | `attribute_count` | v4～v7 |
| PanVK `panvk_vX_shader.c` 的 `panvk_compile_nir`（`PAN_ARCH < 9` 一段，经 `panvk_vs_attribs_mask` 改写 `attribute_count`） | `attributes_read` | v6～v7 |
| `pan_shader_prepare_rsd`（`src/panfrost/lib/pan_shader.h`，填 Renderer State 描述符，该描述符只在 v4～v7 的 genxml 中定义） | `attribute_count` | v4～v7 |

- Windows 构建：gallium 只编 v10、v12、v13（`src/gallium/drivers/panfrost/meson.build` 的 `panfrost_versions`），上表 gallium 的读者不进 D3D 用户态驱动；PanVK 编 v6、v7、v10、v12、v13（`src/panfrost/vulkan/meson.build`），v6、v7 一段只在 Bifrost 的 GPU 上运行，RK3588 的 Mali-G610 是 v10（`src/panfrost/model/pan_model.c` 中 GPU 号为 0xa807，架构号是其最高 4 位）。
- v9 起不读：v9 起 gallium 的顶点属性描述符在建顶点元素 CSO 时按元素逐个打好，绘制时按 `num_elements` 上传；PanVK 与 D3D12（经 PanVK）按 `vk_vertex_input_state` 与 `panvk_vs_input_attrib` 的换算取属性号，不经这两项。D3D 用户态驱动走 gallium。v9 起输入 17～31 被截断，没有读者用到截断后的值，结果不受影响；这两项保持上游的宽度。
- 以后在 v9 起读这两项时，先把 `attributes_read` 改为 `uint64_t`、计数按 64 位求，并按 `panvk_cache_uuid.h` 的规则同步 PanVK 管线缓存的布局登记。

## 梯度采样的采样器偏置

- 规范要求：采样器偏置加在 LOD 的基值上，基值是着色器给的显式 LOD 或由梯度计算的 LOD。Vulkan 的公式为 `λ' = λbase + clamp(sampler.bias + shaderOp.bias, …)`，`λbase` 含显式 LOD 与梯度 `[参考: ext-src/vulkan-docs/chapters/textures.adoc:1683-1730]`；D3D11 功能规范写为"Given an LOD specified either from the shader or calculated from derivatives, MipLODBias … are applied to it" `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:8318-8323]`。
- Valhall 的编法（`bifrost/bifrost_compile.c` 的 `bi_emit_tex_valhall`）：带梯度的采样（`txd`）先发一条 `TEX_GRADIENT` 由梯度求梯度描述，主指令 `TEX_SINGLE` 用 `GRDESC` 模式读这份描述。求梯度描述的 `TEX_GRADIENT` 不置 `lod_bias_disable`（指令字位 13，`bifrost/valhall/va_pack.c`），由它把采样器描述符的偏置加进描述；`lod_clamp_disable` 仍置位。LOD 查询（`nir_texop_lod`）发的 `TEX_GRADIENT` 同样不置 `lod_bias_disable`。显式 LOD（`txl`）的偏置由 `TEX_SINGLE` 加，不经 `TEX_GRADIENT`。立方体的梯度采样在 NIR 上已降成显式 LOD（`lower_txd_cube_map`），不经过这一支。
- 修饰符的含义没有公开文档，现行做法是开发板实测的推断 `[推断]`：
  - LOD 查询的 `TEX_GRADIENT` 不置该位。采样器偏置为 1 时三轮读数为 `3,3,3`、`0,0,0`、`9,6,6`，偏置为 0 时为 `2,2,2`、`-1,0,0`、`8,6,6`，前两列各大 1，与 WARP 相同。因此不置该位时 `TEX_GRADIENT` 加采样器描述符的偏置。
  - 求梯度描述的 `TEX_GRADIENT` 置该位时，采样器偏置为 1 的 `SampleCmpGrad` 与 `SampleGrad` 读数与不含偏置的读数相同，同一项里显式 LOD 的 `SampleCmpLevel` 读数含偏置。因此 `GRDESC` 模式的 `TEX_SINGLE` 不再加偏置。
  - 两条合起来：不置该位时偏置只加一次。
- 换驱动包后不会用到旧的二进制，着色器缓存的格式版本不用改：D3D12 缓存值里的 PanVK 序列化头带 `shaderBinaryUUID`，Windows 上它计入 `init_shader_caches` 所在模块文件的最后写入时间（`src/panfrost/vulkan/panvk_physical_device.c`），新包的模块写入时间不同，反序列化（`src/vulkan/runtime/vk_shader.c` 的 `vk_shader_deserialize`）按 UUID 不符拒绝，缓存按未命中处理并重编；PanVK 的盘上缓存以同一模块标识区分驱动。
- Bifrost（架构 7 及以下，`bi_emit_texc`）不改：梯度一支发 `TEXC` 的 `GRDESC_DER` 操作，`offset_or_bias_disable` 置位，再以显式 LOD 模式采样；这一支没有开发板读数。

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 求梯度描述的 `TEX_GRADIENT` 不置 `lod_bias_disable` | 三份规范都要求偏置加在由梯度计算的 LOD 上；按上面两组读数，偏置只加一次 | 照上游置该位：上游 `build_va_gradient_desc` 同样置该位，梯度采样不含采样器偏置，与规范不符 | `[参考: ext-src/mesa-main/src/panfrost/compiler/pan_nir_lower_tex.c:770-780]` |
| 不在着色器里自己算 LOD | 硬件已按梯度算 LOD，含各向异性与取整 | NIR 上把 `txd` 都降成显式 LOD：要在着色器里复现硬件的各向异性与取整，并按描述符取采样器偏置；D3D12 绑定层级 3 下采样器来自描述符堆，编译时不知道偏置的取值 | — |
| `lod_clamp_disable` 保持置位 | 钳位只影响超出 `MinLOD`、`MaxLOD` 的情形，没有读数说明现行做法错 | — | — |

## D3D 着色器需要的两个 NIR pass

### SV_VertexID：pan_nir_lower_vertex_id_zero_base

- 背景：D3D10 的 `SV_VertexID`（TGSI `VERTEXID_NOBASE`）经 tgsi_to_nir 变成 `load_vertex_id_zero_base`。Mali 后端都不实现这个 intrinsic（驱动没设 `vertex_id_zero_based`），Valhall 上直接 abort，见 `pan_nir_lower_vertex_id.c`。
- 做法：把 `load_vertex_id_zero_base` 改写成 `load_vertex_id − load_first_vertex`。`first_vertex` 由驱动经系统值 `PAN_SYSVAL_VERTEX_INSTANCE_OFFSETS` 的第 4 分量提供：带索引的绘制是 index bias，不带索引是起始顶点，见 `pan_cmdstream.c`。
- 时序：Bifrost 与 Midgard 的预处理里都插在 `pan_nir_lower_vertex_id` 之前，让改写新生出的 `load_vertex_id` 也被降到硬件认的形式，见 `bifrost/bifrost_compile.c`、`midgard/midgard_compile.c`。
- 声明加在 `pan_nir.h`。

## 多视口：pan_nir_lower_viewport_index.c

Mali 没有视口结构。后处理（`bifrost_postprocess_nir`）用 `nir_lower_viewport_transform` 把顶点程序的位置输出改成屏幕坐标，读 `load_viewport_scale` 与 `load_viewport_offset` 两条系统值，驱动把它们降成 0 号视口的一组值。程序写了视口号（`VARYING_SLOT_VIEWPORT`）时每个图元的视口可以不同，驱动在内存里放一张视口数组，这两条读改成按视口号取一条记录。D3D11 功能规范 15.8.1 与 Vulkan 规范只规定越界的视口号怎样处理，不限制着色器怎样求得视口号 `[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13481-13489]`。Vulkan 驱动与 gallium 驱动共用这一份。

### 视口号先于位置：pan_nir_order_position_after_viewport_index

- 调用：后处理的顶点分支，在 `nir_opt_sink`/`nir_opt_move` 之后、`nir_lower_viewport_transform` 之前。`nir_opt_sink` 会把视口号的计算（含 `load_ssbo`）挪到它唯一的使用者旁边；这一步在它之后，排好的次序才不再被它打乱。
- 做法：位置与视口号两项输出改成"函数内临时变量 + 程序末尾一次写"，末尾先写视口号、再写位置；临时变量随即化成 SSA 值，分支里的写在汇合处成为 phi。视口号的临时变量开头写 0：没有走到视口号写的路径按 0 号视口。视口变换插在位置的写之前，读视口参数时视口号已经求得，与视口号的来源无关。位置的写排在最后与 `nir_move_output_stores_to_end` 的做法相同 `[参考: src/compiler/nir/nir_move_output_stores_to_end.c]`。
- 不改的程序：没写视口号、没写位置（例如只做流输出）、视口号的写全是常数 0。
- 不认识的形态：位置或视口号的写不是常量偏移 0、不是 32 位、写高 16 位，或视口号不是一个分量时，次序不改，日志写一行 `pan: vertex shader <名字> writes the position or the viewport index with a non-zero slot offset, ...`，同一原因按次数限量。

### 按视口号取视口参数：pan_nir_lower_viewport_index

- 调用：驱动在 `pan_postprocess_nir` 之后、把两条视口系统值降成驱动的系统值之前。数组的设备地址（64 位）与活动条数（32 位）怎样读取由驱动以回调给出（`struct pan_nir_viewport_array`）：Vulkan 驱动读推常量，gallium 驱动读系统值。
- 记录：一个视口 32 字节，前 16 字节是 scale 的 x、y、z，后 16 字节是 offset 的 x、y、z（`PAN_NIR_VIEWPORT_RECORD_*`，`pan_nir.h`）。每条读按 16 字节对齐读四个分量、取前三个。
- 下标：视口号按无符号数小于活动条数时取它自己，否则取 0（`pan_nir_viewport_array_index`）。按视口号取数的各处都调这一个函数。
- 视口号：末尾那条视口号写的源值。视口号恒为常数 0 时不改程序，剩下的两条读按 0 号视口的系统值降。
- 拒绝：末尾的视口号写不是一条时，日志写 `pan: vertex shader <名字> has <n> viewport index stores ...`；某条视口读不被视口号支配（后处理排好的次序被后面的某一步打乱）时那一条不换，日志写 `... is not dominated by the viewport index (compiler output order broken) ...`。两者都是编译器的缺陷，现有流水线里不出现。

### 片元阶段按视口号判框：pan_nir_lower_fs_viewport_scissor

- 调用：驱动在要按视口判框的片元变体上调用，回调给出视口号输入（平面插值的 32 位整数）、数组地址与条数的读法（`struct pan_nir_viewport_scissor`）。
- 做法：在程序开头读视口号、条数与地址；条数为 0 时整段跳过；按 `pan_nir_viewport_array_index` 取 16 字节的记录（`min_x`、`min_y`、`max_x`、`max_y`，闭区间）；像素坐标落在框外时丢弃；置 `fs.uses_discard`。

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 视口号先于位置由后处理的输出次序保证 | 视口变换插在位置的写之前；视口号写在位置之后、经内存读或分支求得时，取数之前视口号还没有定义。改输出次序之后任何写法都成立 | 在已经改写好的视口变换里回填视口号，按出现的形态补支配判定、同块重算与保留 0 号视口三类分支：每类只覆盖一种写法 | `nir_move_output_stores_to_end.c` |
| 一份实现，数组地址与条数的读法以回调传入 | 两个驱动的记录格式与取法相同，只有系统值的存放不同；各写一份时同一修复只落在一侧 | Vulkan 与 gallium 各写一份 | — |
