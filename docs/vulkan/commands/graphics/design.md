# 图形的设计

本文件写图形绘制中本模块负责的着色器接口实现：阶段之间的 16 位输入输出、片元着色器读 varying 的指令选择、推送描述符在各着色器段的送法、图像越界访问的处理、设备不报的采样数的处理，SPIR-V 解析失败的处理、输入附件读的目标，以及时间戳查询节点链的不变式与节点内存的可见性要求。

- 文档号：`VK-CMD-GFX`。

## 阶段之间的 16 位输入输出

应用打开 `storageInputOutput16` 后，着色器阶段之间的接口变量可以是 16 位的浮点数或整数（`float16_t`、`int16_t`、`uint16_t` 及其向量）。数据在阶段之间经过两种地方：硬件的 varying 缓冲，或 `src/poly` 使用的显存缓冲与临时变量。驱动按这两种地方分别处理。

### 硬件 varying

- 写入方：IDVS 的顶点程序，包括应用的顶点着色器、域着色器的硬件变体、几何着色器的 rast 段。
- 读取方：片元着色器。
- 后端对 16 位输出使用 F16 寄存器格式写 varying 缓冲（`bifrost_compile.c` 的 `bi_emit_store_vary`）。16 位整数也使用 F16 格式，位不变。
- 片元着色器按 F16 源格式读 16 位输入（`bifrost_compile.c` 的 `bi_emit_load_vary`）。
- 每个槽 16 字节，16 位分量按 2 字节排列。

这一路原样支持 16 位，驱动不做转换。

### poly 的内存

几何与细分阶段由 `src/poly` 改写成计算程序。阶段之间的数据经过下表的缓冲与变量：

| 缓冲或变量 | 写入方 | 读取方 |
|---|---|---|
| 顶点输出缓冲 | 顶点着色器的软件变体、域着色器的软件变体 | 几何着色器的主 GS 与 rast 段、外壳着色器 |
| 外壳输出缓冲 | 外壳着色器 | 外壳着色器、域着色器的两个变体 |
| 几何着色器的输出临时变量 | 几何着色器 | rast 段选出各槽，再写硬件 varying |

poly 只按 32 位处理这些读写：

- 写顶点输出缓冲时，poly 断言值为 32 位（`poly_nir_lower_gs.c` 的 `lower_vs_before_gs`）。
- 几何着色器的输出，poly 用 32 位的未定义向量拼接（`poly_nir_lower_gs.c` 的 `lower_store_to_var`）。
- 读写都按"槽 × 16 字节 + 分量 × 4 字节"定址，按指令的位宽读写。

当这一路上出现 16 位的值时，会有两种结果：

- 前两条在编译管线时触发断言：第一条是 poly 自己的断言，第二条是 `nir_builder.c` 的位宽断言。进程以 `0xC0000409` 退出（开发板实测）。
- 一条指令读写 16 位向量时，分量按 2 字节排列，与 4 字节的步长不符，读到相邻分量的半字。

因此，驱动在交给 poly 之前把这一路上的 16 位读写放宽到 32 位（`panvk_nir_lower_poly.c` 的 `panvk_nir_widen_io16`）：

- 写：值按位零扩展成 32 位，分量类型改为 `uint32`。
- 读：按 32 位读，再取低 16 位。

f16 与 16 位整数在两端都只是 16 个位，读出的值与写入的值相同。

各阶段放宽哪一侧由 `panvk_io16.h` 的 `panvk_io16_route_get` 决定：

| 阶段 | 输入 | 输出 |
|---|---|---|
| 顶点着色器的硬件变体 | 不放宽：顶点属性 | 不放宽：硬件 varying |
| 顶点着色器的软件变体 | 不放宽：顶点属性 | 放宽 |
| 外壳着色器 | 放宽 | 放宽，读回自己的输出也放宽 |
| 域着色器的硬件变体 | 放宽 | 不放宽：硬件 varying |
| 域着色器的软件变体 | 放宽 | 放宽 |
| 几何着色器 | 放宽 | 放宽，rast 段写硬件 varying 时收窄 |

调用位置：

- 顶点着色器的软件变体：`panvk_nir_lower_vs_sw_outputs`，在 `poly_nir_lower_vs_before_gs` 之前。
- 外壳着色器：`panvk_vX_shader_variants.c` 的 `compile_variants_tcs`，在 `poly_nir_lower_tcs` 之前。
- 域着色器：`panvk_vX_shader_variants.c` 的 `compile_variants_tes`，每个变体在 `poly_nir_lower_tes` 之前。
- 几何着色器：`panvk_nir_lower_gs.c` 的 `panvk_nir_lower_gs`，在 `poly_nir_lower_gs` 之前。

### 几何着色器 rast 段的收窄

rast 段从输出临时变量选出各槽，再写硬件 varying。片元着色器单独编译，读 16 位输入时按 F16 源格式读。当 rast 段按 32 位写一个原来是 16 位的槽时，片元着色器从分量 1 起读到错位的半字。

因此，驱动在放宽之前记下几何着色器写 16 位值的槽（`panvk_nir_collect_io16_outputs`）。rast 段的输出修正把这些槽的值取低 16 位写回（`panvk_nir_fixup_rast_outputs`）。分量类型按原来的类型写：浮点写 `float16`，整数写 `uint16`（`panvk_io16_rast_src_type`）。片元着色器读到的布局与没有几何着色器时相同。

### 驱动内部的两种几何着色器

没有应用的几何着色器时，驱动要自己生成两种内部几何着色器：直通几何着色器把每个输入图元原样输出，多边形模式几何着色器按填充模式输出线与点（见[几何着色器模拟](../../gs-tess-so/geometry/design.md)）。两者也是几何着色器，走上面同一套放宽与收窄；它们要搬的是顶点（或域）着色器写在顶点输出缓冲里的值，按多少位搬取决于那个阶段的输出声明。因此两种几何着色器的键里带一份"16 位槽"掩码：

- 掩码在绘制时按顶点（或域）着色器硬件变体的 varying 输出表计算（`panvk_io16.h` 的 `panvk_io16_slots_from_varyings`，调用处是 `csf/panvk_vX_cmd_gs.c`）。表的格式由 `pan_nir_collect_varyings` 按每条 `store_output` 的分量类型填；bifrost 一侧按 `PAN_MEDIUMP_VARY_32BIT` 收，仍带 mediump 标记的读写记成 32 位，因此格式的分量为 16 位的槽都是实际按 16 位写的槽。这类槽有两种来源：在 SPIR-V 里声明成 16 位；顶点着色器与片元着色器在同一批里编译时两段约定按 16 位读写的 mediump 浮点槽（见[着色器模型 6.x 编译缺口的设计](../../../umd-common/shader-compiler/sm6-gaps/design.md)的"顶点输出的 16 位 varying"）。后一种在硬件变体与软件变体上是同一组槽。表的项数不能按 `output_count` 划范围：表的下标是输出的驱动位置（`nir_assign_io_var_locations` 按槽号顺序紧凑编号），位置与点大小这类写在一般 varying 之前的内置输出占前面的下标，而 v9+ 的 `output_count` 只数一般 varying 的槽（`pan_compiler.c` 的 `pan_shader_update_info` 按 `outputs_written >> VAR0` 重写）。按 `[0, output_count)` 扫表，扫到的只有位置那一项，一般 varying 的项全部落在范围之外；调用处因此扫整张表（`PAN_MAX_VARYINGS`），没写过的项（格式 `PIPE_FORMAT_NONE`）跳过；v6/v7 的 `output_count` 含全部表项，扫整张表结果相同。
- 生成器对这些槽按 16 位读、按 16 位写：浮点写 `float16`、整数写 `uint16`，其余槽按 32 位。由 varying 表计算的这条路上只会写 `float16`：那张表把 16 位一律记成浮点格式（`pan_nir_collect_varyings.c` 的 auto32 判断，`varying_format` 只命中 16 位 `FLOAT`），整数格式进不了掩码，`float_slots` 与 `slots` 相同。`uint16` 那一支应用几何着色器的槽仍用：rast 段按记下的槽收窄时，分量是浮点还是整数取自几何着色器自己的 `store_output`（`panvk_io16_rast_src_type`）。
- 之后仍是同一条路：交给 poly 之前放宽成 32 位，rast 段写硬件 varying 时按掩码收窄回 16 位。

同一份键带不同的掩码生成不同的着色器，因此掩码参与键的哈希与比较（`panvk_passthrough_gs_key`、`panvk_polygon_mode_gs_key`）。

### 16 位槽在四处的取值

一个 16 位 varying 从顶点（或域）着色器到片元着色器经过四处，四处对"这个槽是 16 位"的取值必须一致：

| 处 | 取值来源 | 每槽字节数 |
|---|---|---|
| 掩码 | 顶点（或域）着色器硬件变体的 varying 输出表，格式的分量为 16 位（`panvk_io16_slots_from_varyings`） | — |
| 生成器 | 掩码里的槽按 16 位读、按 16 位写（`panvk_io16_slot_is16`） | 4 × 2 |
| rast 段收窄 | `panvk_nir_collect_io16_outputs` 在放宽之前记下的槽，分量类型由 `panvk_io16_rast_src_type` 给出 | 4 × 2 |
| 片元着色器读 | 片元着色器自己的 varying 输入表（格式 `R16G16B16A16_FLOAT`），读指令按 F16 源格式 | 4 × 2 |

四处之间没有别的换算：varying 缓冲的槽号与起始字节只由 `panvk_varying_byte_offset` 与编译器的 `bi_varying_base_bytes` 决定，两者是同一个算式（固定槽数 + location），与位宽无关。位宽只要不一致，片元着色器就从分量 1 起读到错位的半字；四处取值一致时，片元着色器读到的位图案与没有几何着色器时相同。

单测覆盖的范围（`src/panfrost/vulkan/tests/`）：顶点着色器硬件变体的表 → 掩码（`panvk_nir_lower_poly_test_io16.c` 的 `test_io16_slots`，输入真实 SPIR-V）；绘制时掩码的整条链（同文件的 `test_io16_variant_table` 传入开发板实测的那张表形状，`test_io16_internal_gs_mask` 把真实顶点着色器变体按驱动次序编一遍、取编译后的 varying 输出表算掩码，交给两种生成器走到 rast 段，逐槽核对位宽与编译后的 varying 表，两种键的哈希对上开发板实测的 `0xcf48e479` 与 `0x61b3be61`）；两种生成器的读写位宽（`panvk_passthrough_gs_test.c` 与 `panvk_polygon_mode_gs_test.c` 的 `test_io16`）；rast 段收窄后的位宽与分量类型（`run_io16_gs_case`）；`VAR0` 一个槽上 rast 段写的字节数与片元着色器读的字节数相等（`test_io16_fs_layout`；掩码取自 `io16_vs_f16vec4_spv` 的 varying 输出表，不是自设的值，片元一侧的表按它自己声明的 `f16vec4` 输入算）。

驱动侧两侧一致，单测只能到 ISA 这一层，剩下的是硬件是否按同一 16 位布局解释：varying 段写 F16 的 `STORE`（`bifrost_compile.c` 的 `bi_emit_store_vary`）与片元着色器取 varying 的 `LD_VAR_BUF`（或 table 61 的属性描述符，`bi_emit_load_vary`）按代码用同一个 16 位布局，槽号与起始字节也出自同一个算式。`vkgfx` 的 `io16poly`、`io16store` 两项失败时打印第一个不符像素的坐标、期望、实际与哪几路分量不符，用于在下一次上板时按分量组合定位。分量组合要先与掩码、rast 段收窄、两边的 varying 表逐处核对，未定位的差别不一律归给硬件。

### 16 位槽掩码的绘制时诊断

掩码只在绘制时才能确定（读顶点或域着色器硬件变体编译后的 varying 输出表），诊断因此写在取掩码处，受既有的 `RK_VK_TESS_DIAG` 控制（与细分诊断同一个开关，不另加环境变量）：`RK_VK_TESS_DIAG=1` 或 `2` 时，每笔绑了内部几何着色器的绘制写一行 `panvk: io16 slots diag:`，前 16 次与之后每 1024 次各一行（`csf/panvk_vX_cmd_gs_bind.c` 的 `io16_slots_diag`）。缺省不写。

```
panvk: io16 slots diag: command buffer 0x…, passthrough geometry shader (key hash 0x…)
from the vertex variant: 16-bit slot mask 0x… (float16 0x…) out of N varying outputs
written by that variant; M colour attachment(s) bound in this draw; … (#1)
```

| 字段 | 含义 |
|---|---|
| 几何着色器 | `passthrough`（直通：流输出、邻接拓扑、顶点着色器写内存）或 `polygon mode`（`VK_POLYGON_MODE_LINE`/`POINT`） |
| key hash | 该次绘制将要用的设备级缓存键的散列；掩码不同的绘制哈希不同，两次读数的散列相同说明命中的是同一个着色器 |
| 变体 | 表来自顶点着色器（`vertex`）还是域着色器（`tess eval`）的硬件变体 |
| 16 位槽掩码 / float16 | 两个位图（`gl_varying_slot` 的位）。由 varying 表得到的这一路只会写 `float16`，两张图相同；两张都为 0 就是"掩码为空" |
| out of N varying outputs | 那个变体写的一般 varying 槽数（v9+ 的 `output_count`，不含位置这类内置输出）。表的下标含位置项，N 与表项数因此不相等：掩码为空而 N 非 0 时，先看 16 位格式的项在不在 N 的范围之外（vkgfx 的 io16poly/io16store 就是这一种：N 为 1，`VAR0` 的项在下标 1）；N 为 0 才说明表本身是空的 |
| colour attachment(s) | 这笔绘制绑了几张颜色附件。为 0 时这一笔不写渲染目标，像素读回不能用来判 16 位 varying 的对错 |

两种取值各指向哪一步：

- 掩码非空：生成器按 16 位搬、rast 段收窄，输出槽 8 字节（`STORE.i64`）。此时若读回仍错，问题在写入 varying 缓冲之后的环节（片元读法或硬件对 16 位布局的解释），不在掩码，也不在 rast 的收窄。
- 掩码为空：两种内部几何着色器把每个槽按 32 位搬，rast 段写 16 字节（`STORE.i128`，槽里是零扩展后的 16 位值按 32 位步长排），片元按 F16 只读到分量 0 对得上，读回 `(255, 0, 0, 0)`。此时缺陷在掩码这一环，不要动 rast 的收窄。掩码来源只有两处：表本身是空的，或扫表的范围没有覆盖到 16 位格式的项（v9+ 上表的下标含位置项而计数不含，见前一条；vkgfx 的 io16poly/io16store 是后一种）。

### 排障

`vkgfx` 的 `io16poly`（`VK_POLYGON_MODE_LINE`，走多边形模式几何着色器）与 `io16store`（顶点着色器写存储缓冲，走直通几何着色器）读回都是 `(255, 0, 0, 0)`、期望 `(255, 0, 128, 255)`，`differing channels BA`。这个读回**只**定到 `testing.md` 错法表第二行（`rast` 段没有收窄回 16 位），定不到成因：掩码为空与收窄没走到在像素上同形，两种情形下槽里都是"零扩展的 16 位值按 32 位步长排"，片元读前四个半字都得到 `0x3C00`、`0x0000`、`0x0000`、`0x0000`。

已经排除的：

- 打包产物之间 `panvk_io16.h`、两种生成器、`panvk_nir_lower_poly.c`、`panvk_nir_lower_gs.c` 与三个单测逐字节相同；`csf/panvk_vX_cmd_gs.c` 除诊断行之外相同，那一行只在 `RK_VK_TESS_DIAG` 下写，不改掩码与收窄。换新包不会改变现象。
- `testing.md` 的验证记录里，含这段代码的自编驱动（未打包，经 `VK_DRIVER_FILES` 加载）得到同样的读数。
- 主机单测通过不构成反证：`panvk_passthrough_gs_test.c` 的 `varyings[]` 是手写表，`panvk_nir_lower_poly_test_io16.c` 的 `run_io16_gs_case` 传入固定掩码，掩码为空时它们同样通过。另有一条主机限制（已解除）：对自建 NIR 直接调 `pan_shader_compile`，得到的 `info.varyings` 曾是空表。原因是 harness 与驱动次序不一致，三处都要照驱动做：`outputs_written` 要在输出变量还在时收（`nir_shader_gather_info`，管线的 `panvk_lower_nir` 在 `nir_lower_io` 之前收）；poly 新建的 rast 编译前要先 `pan_preprocess_nir` 再 `panvk_nir_postprocess`（后者的常量除法降低把 rast 里的 `udiv`/`umod` 降掉，后端不收 `umul_high`）；sysval 与 push 常量要替身（驱动在 `panvk_compile_nir` 里换成 FAU 与 sysval）。`test_io16_internal_gs_mask` 按这个次序取编译后的表，主机与板上的表形状逐项一致（见下）。

分开这两种可能要取两条读数：

1. `RK_VK_TESS_DIAG=1` 运行 `vkgfx`，取 test 7 之后那行 `panvk: io16 slots diag:`：掩码非 0 还是 0，以及 `out of N varying outputs` 的 N。
2. `BIFROST_MESA_DEBUG=shaders,internal` 运行同一次 `vkgfx`，找 test 7 之后 internal 的 `pass gs` / `poly gs` 的 rast 段，在写 varying 的这些 store 里按偏移找 `VAR0` 那一槽（`location 32`，即掩码里置位的那一位），判它的字节数：8 字节、四个 16 位 = 收窄到了；16 字节、四个 32 位 = 没收窄。最后一条 store 通常是位置或其他槽，不能拿它判。
3. 同一次运行的 stderr 没有 `out of device memory`，没有 TDR 与页错误（否则读数不可信）。

两条读数合起来有四种：

| 第 1 条掩码 | 第 2 条 `VAR0` 的字节数 | 指向 |
|---|---|---|
| 0 | 16 字节（四个 32 位） | 掩码来源：表为空，或扫表的范围没有覆盖到 16 位格式的项。`io16poly`/`io16store` 取到的是后一种：v9+ 的 `output_count` 只数一般 varying 的槽，表的下标含位置项，按计数扫表扫到的是位置那项（开发板实测：`out of 1 varying outputs`、`VAR0` 的 `R16G16B16A16_FLOAT` 在下标 1、掩码 `0x0`）。修法在 `csf/panvk_vX_cmd_gs.c` 的 `hw_variant_io16_slots`：扫整张表（`PAN_MAX_VARYINGS`），跳过没写的项 |
| 非 0 | 8 字节（四个 16 位） | 写入缓冲之后：片元读法或硬件对 16 位布局的解释 |
| 非 0 | 16 字节（四个 32 位） | `panvk_nir_lower_gs` 的 rast 收窄没生效（`panvk_nir_fixup_rast_outputs`），或 dump 到的不是这笔绘制命中的着色器 |
| 0 | 8 字节（四个 16 位） | 两者矛盾：先查 dump 与绘制是不是同一笔（键命中了缓存里的旧着色器） |

### 限制

- 流输出捕获按 32 位分量写，16 位输出不在保证范围内。规范要求带 `Offset` 装饰的输出变量的分量至少 32 位，因此合法的应用不会把 16 位向量交给流输出；本实现写的是 poly 放宽后的 32 位值，每个分量 4 字节、偏移按 4 字节对齐，与规范对 32 位分量的要求一致（`nir_xfb_info` 的偏移本来就按 4 字节记）[网页: https://registry.khronos.org/vulkan/specs/latest/html/vkspec.html#vertexpostproc-transform-feedback] [参考: ext-src/vulkan-docs/chapters/vertexpostproc.adoc:161]。一致性测试的变换反馈用例全部用 32 位类型，没有 16 位捕获的用例。

## 片元着色器读 varying 的指令

### varying 缓冲的布局

- 固定槽在前，每个 16 字节。哪些特殊 varying 占固定槽，由应用打开的能力决定（`panvk_viewport_array.h` 的 `panvk_fixed_varying_mask`、`panvk_clip_cull.h`、`panvk_polygon_mode_gs.h`）。
- 一般 varying 按 location 排在固定槽之后：`VARYING_SLOT_VAR0 + n` 的起始字节是 16 × (固定槽数 + n)（`panvk_varying_byte_offset`）。
- 一般 varying 按 location 稀疏排列。没有用到的 location 也占位置。

### 两种读法

| 指令 | 偏移从哪里来 | 片元驱动集 |
|---|---|---|
| `LD_VAR_BUF_IMM` | 槽的起始字节偏移写在指令里，8 位立即数，取值 0～255（Valhall `ISA.xml` 的 `LD_VAR_BUF_IMM` 的 `index` 字段） | 不需要描述符 |
| `LD_VAR` | 属性描述符里的偏移 | 每个输入一个属性描述符 |

当最后一个槽的起始偏移大于 255 时，`LD_VAR_BUF_IMM` 的立即数截掉高位，读到前面的槽。例：CTS 打开多视口、裁剪与剔除距离、非实心多边形，共 8 个固定槽。location 2 的 `float[8]` 输入占 `VAR2`～`VAR9`，末两个元素排在第 256、272 字节，读到的是两个裁剪距离槽（开发板实测）。

因此，片元着色器编译时按"固定槽数 + 读到的最高一般槽"判断（`panvk_viewport_array.h` 的 `panvk_fs_ld_var_buf_imm_fits`）：

- 槽数乘 16 不超过 256 时，用 `LD_VAR_BUF_IMM`。
- 否则整个片元着色器用 `LD_VAR` 与属性描述符。

不按输入个数判断：location 稀疏时，输入个数少的程序也可能排到 256 字节以后。

代价：放不下时，片元驱动集里每个输入多一个属性描述符。

## 推送描述符在各着色器段的送法

### 推送集到达着色器的三步

1. 记录：应用调用 `vkCmdPushDescriptorSet` 或它的模板版本时，驱动把描述符写进命令缓冲里这个集的主机副本，并把这个集标为脏（`panvk_vX_cmd_desc_state.c` 的 `cmd_get_push_desc_set`）。此时推送集还没有显存地址。
2. 上传：绘制或派发时，驱动把脏的推送集拷进命令缓冲的描述符内存，推送集得到显存地址（同文件的 `cmd_prepare_push_descs`）。只上传上传掩码里的集。
3. 建资源表：每个着色器段按自己的集合掩码建一张资源表。第 0 项是驱动集，第 i + 1 项是用户集 i 的地址与大小（同文件的 `prepare_res_table`）。

普通描述符集分配时就有显存地址，不经过第 2 步。

当一个段用到的推送集不在上传掩码里时，这个集的地址是 0，第 3 步拒绝建表项：

- 日志写一行 `rejected descriptor resource table entry (set=<集号>, status=2, address=0x0, …)`。`status=2` 是"地址无效"（`panvk_descriptor_calc.h` 的 `PANVK_RESOURCE_TABLE_ENTRY_INVALID_ADDRESS`）。
- 命令缓冲进入错误状态，`vkEndCommandBuffer` 返回 `VK_ERROR_UNKNOWN`。

### 一次绘制里建资源表的段

| 绘制的情形 | 建资源表的段 |
|---|---|
| 只有顶点与片元着色器，不绑几何着色器 | 顶点着色器的硬件变体、片元着色器 |
| 绑了几何着色器：应用的几何着色器、内部直通几何着色器或多边形模式几何着色器 | 顶点着色器的软件变体（派发链第一步，单独一张）、几何着色器四段（共用一张，rast 段是硬件顶点阶段）、片元着色器 |
| 有细分 | 顶点着色器的软件变体、外壳着色器、域着色器的硬件变体与软件变体、片元着色器；接几何着色器时另加几何着色器四段 |

没有应用的几何着色器时，驱动在以下情形绑定内部直通几何着色器（`csf/panvk_vX_cmd_gs_bind.c` 的 `cmd_gs_bind_passthrough`）：

- 顶点着色器写内存，且应用打开了 `vertexPipelineStoresAndAtomics`。多视图渲染通道里同样绑定，绘制每个视图发一遍（见[几何着色器模拟的多视图渲染通道](../../gs-tess-so/geometry/design.md#多视图渲染通道)）。
- 顶点着色器带流输出。
- 输入拓扑带邻接。
- 有细分时，改看域着色器：域着色器带流输出，或写内存且应用打开了第一条的那项能力。

因此只有顶点与片元着色器的管线，也可能运行顶点着色器的软件变体。

### 上传掩码

上传掩码取这次绘制所有建资源表的段的集合掩码的并集，包括顶点着色器与域着色器的软件变体（`panvk_draw_set_mask.h` 的 `panvk_draw_push_set_mask`，调用处是 `csf/panvk_vX_cmd_draw.c` 的 `prepare_draw`）。

- 这次绘制不运行的变体，它的掩码也计入。多出的集只多拷一次描述符，不影响结果。没有编出的变体掩码为 0。
- 推送集里的所有描述符类型（缓冲、纹素缓冲、采样器、采样图像、存储图像）都在同一个集的描述符数组里，一起上传，按同一个掩码判断。
- 推送常量不经过这三步，每个段单独打包。

例：一致性测试 `robustness.image_robustness.push.*.vert` 的顶点着色器读被测图像，并用 `imageStore` 写结果，两者都在推送集 0。管线打开光栅化丢弃，没有片元着色器。顶点着色器写内存，驱动绑定内部直通几何着色器，它的四段都不读描述符。只有顶点着色器的软件变体读推送集 0。当上传掩码只取硬件顶点阶段、片元与几何、外壳、域的硬件变体时，推送集 0 不上传，软件变体建表被拒（开发板实测）。

## 图像越界访问

- 驱动报 `robustImageAccess` 为真，`robustImageAccess2` 为假（`panvk_vX_physical_device.c`）。
- 驱动不在着色器里为图像越界加判断。图像读写经描述符降低后，各阶段使用同一种图像描述符与同一组指令（`panvk_vX_nir_lower_descriptors.c` 按阶段分支的只有驱动集的布局）。越界的结果由硬件按描述符里的尺寸决定 [推断]。
- 开发板实测：不用推送描述符的图像越界用例，顶点阶段通过；用推送描述符时，计算、片元与顶点阶段都通过。

## 设备不报的采样数

硬件的帧缓冲按固定的采样模式渲染。v10 只有 1、4、8、16 倍四种模式，没有 2 倍（`src/panfrost/genxml/v10.xml` 的 `Sample Pattern` 枚举，`src/panfrost/lib/pan_desc.h` 的 `pan_sample_pattern`）。设备因此不报 2 倍（`panvk_get_sample_counts`），应用按规范不应创建 2 倍的图像。

- 创建图像时，设备对这个格式不报的采样数向上取到设备报的最近一个采样数：v10 上 2 倍取成 4 倍。图像从此按取到的采样数分配、清除、拷贝、采样与解析（`panvk_image.c` 的 `panvk_image_adjust_samples`，在 `panvk_image_init` 的开头）。
- 判定是纯函数 `panvk_image_storage_samples`（`panvk_sample_count.h`）：请求的采样数在设备报的集合里时不变；不在时取集合里比它大的最小一个；集合里没有更大的采样数时不变。设备报的集合由 `panvk_image_format_sample_counts` 给出，查询图像格式属性时用的是同一个函数。
- 压缩格式与 1 倍的图像不处理。
- 每次取整写一行日志，前 4 次与之后每 1024 次各写一行：`panvk: image <指针> (format <格式号>, <宽>x<高>) asks for <n> samples, which this device does not report for the format (reported sample counts 0x<集合>); the image uses <m> samples instead (#<次数>)`。
- 应用读不到多出来的采样点。清除、拷贝与解析对全部采样点一起做，结果与应用请求的采样数一致。
- 限制：管线的光栅化采样数仍按应用给的值使用。应用用 2 倍的管线渲染到这样的图像时，采样数与帧缓冲不一致，结果未定义。设备不报 2 倍，这种用法不符合规范。

这样处理的原因：一致性测试 `dEQP-VK.binding_model.unused_invalid_descriptor.write.invalid.sampled_image` 与 `write.invalid.combined_image_sampler` 不查设备报的采样数，直接创建一张 2 倍的图像，写进描述符数组里着色器不访问的那一项，并对它调用 `vkCmdClearColorImage` [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/binding_model/vktBindingUnusedInvalidDescriptorTests.cpp:177-215、:479-537、:782-788]。用例名里的"无效"指这张图像与着色器声明的 `sampler2D` 不匹配，句柄本身是有效的。清除按图像的采样数建帧缓冲。不取整时，带断言的驱动在 `pan_sample_pattern` 以 `Unsupported sample count` 终止进程（开发板实测，退出码 `0xC0000409`）。写描述符、复制描述符、绑定与派发各步都不读这张图像的采样数。

## SPIR-V 解析失败

应用交来的 SPIR-V 不合法时，创建管线、管线库或着色器对象的调用返回 `VK_ERROR_UNKNOWN`，进程不终止。

- `spirv_to_nir` 解析失败时写原因（`SPIR-V parsing FAILED:`、出错的位置与内容、`<n> bytes into the SPIR-V binary`），返回空指针。`vk_pipeline_shader_stage_to_nir` 再写一行 `spirv_to_nir failed`。
- 带断言的构建里，`spirv_to_nir` 在返回之前先调用 `os_break`（Windows 上是 `__debugbreak`），没有调试器时进程以 `0x80000003` 终止。驱动交给 `spirv_to_nir` 的选项设 `skip_os_break_in_debug_build`，跳过这一步（`panvk_spirv_options.h` 的 `panvk_spirv_options_base`，`panvk_vX_shader.c` 的 `panvk_get_spirv_options` 用它）。开发板上的驱动是带断言的构建。
- 着色器模块在创建时拷一份 SPIR-V。解析只发生在创建管线、管线库或着色器对象的那一次调用里，管线库保留的是序列化后的 NIR。几何着色器的各段、细分的软件变体与各采样数的变体都从同一份 NIR 编出，驱动不在创建之后再读 SPIR-V。

不合法的 SPIR-V 在开发板上出现过，来源是一致性测试自己的着色器缓存文件，见 [testing.md](testing.md) 的"并行运行时着色器缓存文件被写坏"。

## 输入附件读的目标

片元着色器读输入附件（`subpassLoad`）时，驱动要知道读的是哪个附件：颜色附件 i、深度模板附件，或者不是附件（经描述符取图像）。管线状态给了输入附件映射（`vk_input_attachment_location_state`，下称映射）、读的下标是常量时，目标在编译时定下。

- 判定只有一处：`panvk_shader.h` 的 `panvk_input_attachment_static_target`。输入附件降低（`panvk_vX_nir_lower_input_attachment_loads.c`，只生成会走到的那一支）与 sysval 降低（`panvk_vX_shader.c` 的 `load_input_attachment_target_pan`，把目标折成常量）都调用它。
- 下标：0 是不带 `InputAttachmentIndex` 的输入附件，n + 1 是 `InputAttachmentIndex` 为 n 的输入附件；数组再加数组下标。
- 判定次序：
  1. 下标等于深度或模板的下标（映射里不带下标时为 0）：深度模板附件。
  2. 在颜色映射的前 `min(color_attachment_count, 8)` 项里找 `color_map[i] + 1 == 下标` 的一项（跳过 `MESA_VK_ATTACHMENT_UNUSED`）：颜色附件 i。
  3. 都不命中：不是附件，返回 `~0`。
- 上界取 `color_map` 的容量（`MESA_VK_MAX_COLOR_ATTACHMENTS`，8 项）。附件数未知时 `color_attachment_count` 是 `MESA_VK_COLOR_ATTACHMENT_COUNT_UNKNOWN`（0xff），按它的定义表示恒等映射、每个带下标的输入附件都是颜色附件 [参考: src/vulkan/runtime/vk_graphics_state.h 的 `color_attachment_count` 注释]。恒等映射只有 8 项，超出的下标不是颜色附件。
- 以 0xff 作上界会读出 `color_map` 以外的字节，规范允许的输入能走到：
  - 动态渲染的管线不带 `VkRenderingInputAttachmentIndexInfo` 时，运行时把映射初始化为附件数未知的恒等映射（`vk_graphics_state.c` 的 `vk_input_attachment_location_state_init`）。PanVK 报 `dynamicRenderingLocalRead`，动态渲染里可以读输入附件。
  - `InputAttachmentIndex` 只要求小于 `maxPerStageDescriptorInputAttachments` [参考: ext-src/vulkan-docs/appendices/spirvenv.adoc:3581-3589]，PanVK 报 9（`MAX_PER_SET_INPUT_ATTACHMENTS`，即 `MAX_RTS + 1`），没有 `maintenance12`。`InputAttachmentIndex` 取 8 时下标为 9，前 8 项都不命中，循环接着读 `color_map[8]` 以后的字节：同一结构的附件数、深度下标、模板下标，再往后是结构以外，读到等于 8 的字节就误判为颜色附件。
- 附件数已知时不大于 `maxColorAttachments`：`VkRenderingInputAttachmentIndexInfo` 的 `colorAttachmentCount` 不得大于它 [参考: ext-src/vulkan-docs/chapters/interfaces.adoc:939-941]，PanVK 报的值不超过 8（`pan_props.h` 的 `pan_get_max_cbufs`）。这时上界就是 `color_attachment_count`。
- 与上游不同：上游 mesa 的同一判定（在 `panvk_vX_shader.c` 的 sysval 降低里）以 `color_attachment_count` 作上界 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_vX_shader.c:181]；本项目按 `color_map` 的容量限定上界。上游同目录的 `readonly_color_mask` 也按 `ARRAY_SIZE(color_map)` 收上界。
- 下标不是常量时目标在绘制时从 sysval 表取（`panvk_vX_cmd_draw.c` 的 `prepare_iam_sysvals`），附件数未知时那里取 `MAX_RTS` 作上界，不经这个判定。
- 输入附件降低记读到的下标位：`range` 为 0（运行时大小的数组）时取 `9 - 下标`。规范把 `InputAttachmentIndex` 限在 9 以内，数组占用的 `InputAttachmentIndex` 也都小于 9 [参考: ext-src/vulkan-docs/chapters/interfaces.adoc:781-783]，因此下标不大于 9，`range` 不为负，位不超出 `INPUT_ATTACHMENT_MAP_SIZE`（11），这一处无需另收上界。

## 时间戳查询节点链

时间戳查询在命令流里用两条单向链表推迟两件事：渲染通道内的时间戳推迟到片元作业之后再写，所有时间戳查询的可用位推迟到命令缓冲末尾再置。

- 链头在子队列上下文 `struct panvk_cs_subqueue_context` 的 `render.ts_chain` 与 `render.ts_done_chain`（`csf/panvk_cmd_buffer.h`），每个子队列一份，每条链是 `{head, tail}` 两个 64 位地址。上下文在建立队列时分配，初值全 0（`csf/panvk_vX_gpu_queue.c` 建子队列上下文的一处）。此后 CPU 只在 `PANVK_DEBUG=trace` 时改上下文里的描述符环位置与跟踪缓冲地址（`panvk_queue_submit_ioctl`），不改这两条链。
- 节点是 `struct panvk_cs_timestamp_query`：`next`（+0）、`reports`（+8，查询报告的地址，0 表示这个子队列不写时间戳）、`avail`（+0x10，可用位的地址），共 24 字节，按 8 字节对齐。节点从命令缓冲的 `desc` 池分配，CPU 在录制时写入 `next = 0` 与两个地址。
- 时间戳信息子队列 `PANVK_QUERY_TS_INFO_SUBQUEUE` 是计算子队列（`panvk_cmd_ts.h`）。

### 谁挂节点、谁清链

| 链 | 挂节点的路径 | 消费并清链的路径 |
|---|---|---|
| `ts_chain`（各子队列各一条） | `panvk_cs_defer_timestamp`：时间戳写在渲染通道内（已建 tiler 描述符，或继承渲染上下文），且阶段包含片元子队列时延后。阶段对应的每个子队列与信息子队列各挂一个节点；一次延后的节点按子队列号从小到大依次分配，相邻存放 | `handle_deferred_queries`：`CmdEndRendering` 在发出片元作业之后调用。每个子队列沿链写延后的时间戳；信息子队列还把每个节点的 `next` 写 0，转挂到 `ts_done_chain`。遍历结束后 `head` 写 0 |
| `ts_done_chain`（只用信息子队列的一条） | `panvk_add_finished_query`：不延后的时间戳，每个结果一个节点；`handle_deferred_queries` 转来的节点 | `finish_queries`：主命令缓冲的 `EndCommandBuffer`，以及同时使用（`SIMULTANEOUS_USE`）且含时间戳的次级命令缓冲的 `EndCommandBuffer`。先等其它子队列，再沿链置可用位，最后 `head` 写 0 |

- 清链只写 `head`，不写 `tail`。挂链原语 `cs_single_link_list_add_tail`（`src/panfrost/genxml/cs_builder.h`）读出 `{head, tail}`：`head` 为 0 时只写新的 `head` 与 `tail`，不经旧的 `tail` 写内存。残留的 `tail` 因此不影响下一次挂链。`head` 不为 0 时把新节点写进旧 `tail` 的 `next`，`head` 保持原值。
- 不变式：每次提交结束时，各子队列两条链的 `head` 都是 0。
  - 能延后的前提是 tiler 描述符已建。主命令缓冲建 tiler 描述符走 `get_render_ctx`，它同时建帧缓冲描述符，`CmdEndRendering` 因此一定进入发片元作业并调用 `handle_deferred_queries` 的分支（`fbds.gpu` 非 0 或继承渲染上下文）。
  - 暂停的渲染通道（`VK_RENDERING_SUSPENDING_BIT`）不消费 `ts_chain`。按规范，暂停的渲染通道要在同一次提交里由后面的命令缓冲恢复（`get_fb_descs` 的注释引用的 `VUID-VkSubmitInfo2KHR-commandBuffer-06192` 与 `-06010`），链在共享的子队列上下文里，由恢复后的 `CmdEndRendering` 消费。
  - 不是同时使用的次级命令缓冲不调用 `finish_queries`，它挂进 `ts_done_chain` 的节点由执行它的主命令缓冲在结束时消费。
  - 例外：`CmdEndRendering` 在 `get_fb_descs` 或 `wrap_prev_oq` 分配失败时提前返回，跳过 `handle_deferred_queries`。这时命令缓冲已记下错误，`vkEndCommandBuffer` 返回错误，这个命令缓冲不能提交。
- 查询池复位（`CmdResetQueryPool`，时间戳查询走 `panvk_cmd_reset_timestamp_queries`）只清查询报告与可用位，不改节点与链头。
- 节点内存的去处：`desc` 池的块是 64 KiB 的 BO。命令缓冲重置时块放回命令池的 `desc_bo_pool` 空闲表（`panvk_pool_reset`），保持映射与内容，下一个命令缓冲从空闲表取用；命令池销毁时才释放（`panvk_bo_pool_cleanup`）。空闲表不够时新建 BO。

### 节点内存的可见性

- 节点由 CPU 写、GPU 读写。`desc` 池请求 `PAN_KMOD_BO_FLAG_WB_MMAP`，WDDM 后端的 `supported_bo_flags` 不报这一位（`pan_wddm_kmod.c`），`panvk_device_adjust_bo_flags` 把它去掉，CPU 映射是写合并（内核 `driver/alloc.c` 对普通分配报 `Cached = 0`）。`panvk_pool_flush_maps` 对不带 `WB_MMAP` 的池不做任何操作。上游 panthor 后端在内核驱动版本低于 1.7 时同样不报 `WB_MMAP` [参考: ext-src/mesa-main/src/panfrost/lib/kmod/panthor_kmod.c:194-211]。
- 要求：CPU 录制时写下的节点内容，在 GPU 执行这次提交时必须可见。`handle_deferred_queries` 在信息子队列上先读 `next`、再把它写 0：读到的值决定遍历是否继续，读到不为 0 的值就把它当作下一个节点的地址。
- 本机读到的上游用户态路径里，写合并映射的写与提交之间没有显式的写屏障；由哪一步保证这些写在 GPU 读之前到达内存，未查到（搜过 `ext-src/mesa-main/src/panfrost/lib/kmod/panthor_kmod.c` 的 `flush_bo_map_syncs`、`src/panfrost/vulkan/panvk_mempool.c` 的 `panvk_pool_flush_maps`）。
- 与上游的差别：四个函数（`panvk_add_finished_query`、`panvk_cs_defer_timestamp`、`handle_deferred_queries`、`finish_queries`）与挂链原语生成的命令流与上游相同，源码只差 `cs_add_imm64` 改名为 `cs_add64` [参考: ext-src/mesa-main/src/panfrost/genxml/cs_builder.h:3110-3137][参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:5274][参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c:196]。本机没有上游 mesa 的 git 历史，上游是否修过这一段未查。
  - 另一处源码差别：`panvk_cs_defer_timestamp` 求写时间戳的子队列掩码时，上游调用 `vk_stage_to_timestamp_subqueue_mask(dev, stage)`，本树不带 `dev`。一般阶段在上游经 `vk_stages_to_subqueue_mask(dev, …)` 调 `panvk_get_subqueue_stages(dev, sq)`，按设备是否启用 `geometryShader` 映射子队列；本树的这两个函数不带 `dev`，顶点与分块子队列的阶段取自 `panvk_vertex_tiler_stages` [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_query.c:393][参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_cmd_buffer.h:996][参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_cmd_buffer.h:1014]。
  - `TOP_OF_PIPE`、`BOTTOM_OF_PIPE`、`HOST` 三个特殊阶段在进入上述映射之前直接返回，两边的映射相同：`TOP_OF_PIPE` 为顶点与分块子队列加计算子队列，`BOTTOM_OF_PIPE` 为片元子队列加计算子队列，`HOST` 为计算子队列。Zink 写时间戳只用 `TOP_OF_PIPE` 与 `BOTTOM_OF_PIPE`（`zink_query.c`），因此本问题场景生成的命令流与上游相同。

### 已知问题：遍历读到不为 0 的 `next`

开发板实测：Zink 上 `glbench -s fill` 缺省模式，第 4、5 次测量的那次提交，信息子队列在 `handle_deferred_queries` 里以一个不是节点的地址读 `reports`，产生页错误（`CS_BUS_FAULT`，读访问）。这次提交用的 `desc` 块是刚建立、刚映射的。按页错误转储（内核清 GPU 缓存后按页表读出的内存）与这段命令流：

- 已判定：遍历的第一个节点就是本次延后的节点。这个节点的查询报告里，信息子队列的时间戳已写入；这个节点已转挂到 `ts_done_chain`（前一个节点的 `next` 是它）。本次提交里写延后时间戳的只有这条遍历，能把它挂到那个位置的只有遍历的第一次转挂。
- 已判定：页错误发生在这条遍历里。延后时间戳之后的查询结果拷贝没有执行（拷贝的目标内存仍为 0），在这条遍历与那次拷贝之间，读内存的指令只有遍历和上下文、同步对象的读。由此，GPU 读这个节点的 `next` 时读到的不是 CPU 写的 0；转储里 `next` 为 0，是遍历随后自己写的。
- 已判定：不是链头残留。`ts_chain.head` 进入时若不为 0，遍历从旧节点走起，旧节点会先转挂到 `ts_done_chain`，本次节点就不会挂在上一个节点之后。`ts_done_chain.head` 的残留只影响后面的 `finish_queries`，而页错误发生在它之前。源码中也没有找到一次提交结束时链头不为 0 的路径（见上节的不变式）。
- 已判定：这个节点跨两个 64 字节的缓存行，`next` 在前一行的末尾，`reports` 在后一行的开头。GPU 读到的 `reports` 正确，`next` 不正确。
- 未定：这 8 个字节为什么不是 CPU 写的值。可能的来路：CPU 写合并的写没有到达内存；同一缓存行被别的写回盖掉（CPU 或 GPU 缓存里这一行的旧内容写回，或别的 GPU 作业写到这里）；新分配的页没有清零而写入又不可见。区分它们要在开发板上读这次提交执行前该行的内存内容，以及出错时节点前后的内存。

## 多层通道的增量渲染

平铺器堆用满、内核按块数上限回复 0 时，固件调用片元子队列登记的 tiler OOM 异常处理程序（`csf/panvk_vX_exception_handler.c` 的 `cs_emit_tiler_oom_handler`）：先把已分块的部分画完（增量渲染），再交还用过的块，之后顶点与分块子队列接着分块。处理程序与通道末尾的片元作业（`csf/panvk_vX_cmd_draw.c` 的 `issue_fragment_jobs`）共用一个填写暂存帧缓冲描述符的函数 `cs_copy_ir_fbd`。

增量渲染分三轮配置：首次处理（保留结果，不丢弃）、之后各次处理（先载入上一轮的内容、不清除）、通道末尾（载入上一轮的内容，结果按应用的设定处理）。`get_fb_descs` 为这三轮各建一组完整的帧缓冲描述符，与普通描述符数组同样排列：每个启用的层一份（多视图时每个启用的视图一份，层号取同一个视图掩码），三组的地址写进片元子队列的上下文（`tiler_oom_ctx.ir_descs`）。处理程序与通道末尾按层把当前一轮的那一份整份复制到暂存描述符，再从本层的普通描述符取两项：Tiler（平铺器描述符地址；并发使用的命令缓冲里它只写在普通描述符的运行期副本上）与含首发顶点的一个字（首发顶点在录制时不确定的通道，这一位在运行期只补到普通描述符上）。做法同上游 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:2119-2180、panvk_vX_exception_handler.c:28-126]。

增量渲染能推进的前提是每个平铺器描述符建得起多边形列表：一个描述符管的全部层的分块指针表要放得进一个堆块，见下面"分块指针表的预算"。表放不进一块的通道，堆被第 1 个描述符取到上限，增量渲染每一轮都回到原处，提交超过系统的超时（[排障](troubleshooting.md)第 1 节）。本节的不变式与预算由主机单测核对；预算计入描述符层数之后，开发板上还没有运行的记录。

### 分块指针表的预算

- 硬件在一个描述符第一次分块时，为它管的全部层一次分出分块指针表：一段连续的空间，不跨堆块 [推断，依据是开发板的层数扫描，无参考]。
- 表与一个堆块可用空间之比，是 `pan_calc_bins_pointer_size`（v12 之前按每个分块 8 字节）给出的 2 倍 [推断，同上]。
- `get_tiler_desc` 选层级掩码时，给每层的表的预算取"（堆块大小 − 64）÷（描述符的层数 × 2）"（`panvk_csf_tiler_bin_ptr_budget`；描述符的层数是通道层数与 8 的较小者，各描述符共用一份掩码；v12 起不乘 2）。每层的表不小于预算时，`pan_select_tiler_hierarchy_mask` 从最细的一级起逐级去掉。
- 堆块 2 MiB 时的取值：1 层 1,048,544 字节，5 层 209,708，6 层 174,757，8 层 131,068。16384×16384 的表 174,784 字节（掩码 `0x7f8`）在 5 层的预算内、超出 6 层的预算；去掉一级之后是 43,712 字节（掩码 `0x7f0`），8 层共 699,392 字节（按 2 倍计），放得进一块。
- 依据的读数与逐组的推算见[排障](troubleshooting.md)第 1 节的"原因"。

### 平铺器描述符

- 每个平铺器描述符管 8 层（`MAX_LAYERS_PER_TILER_DESC`），通道有 `DIV_ROUND_UP(layerCount, 8)` 个；256 层是 32 个。
- `get_tiler_desc` 建描述符时把多边形列表与两个完成块指针写成 0（"Reset the polygon list"），上游同名函数相同 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:1591-1592]。之后驱动不再写多边形列表，描述符交给 `RUN_IDVS` 分块。
- 硬件在一个描述符第一次分块时从堆里分配多边形列表、把地址写回描述符，多边形列表为 0 即这个描述符还没有分块 [推断]。genxml 的 Tiler Context 只有字段定义，没有写这一行为 [参考: ext-src/mesa-main/src/panfrost/genxml/v10.xml:2040-2056]，上游代码也没有说明。推断的依据：本树与上游都在建描述符时把多边形列表写 0，并在处理程序交还块时把它清零（上游在 `FINISH_FRAGMENT` 之后，本树在之前，见本小节末条），再让分块接着进行 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_exception_handler.c:306-309]；驱动不给它填地址，分块却要用它。
- 每次绘制按描述符依次重放一次 `RUN_IDVS`（`emit_idvs_run`）。
- 处理程序对全部层各发一次片元作业，再对每个描述符先把两个完成块指针装进寄存器并等装载落地，然后把多边形列表与两个完成块指针清成 0、等存储写完、失效其它缓存并等它做完，最后才 `FINISH_FRAGMENT`（交还完成的块，用的是清零之前装进寄存器的首尾指针；装载与清零写的是同一个描述符，LS 单元对同一地址先读后写是否保序没有资料，所以显式等）；循环之后的失效之前同样等存储。按上一条的推断，清零之后的描述符在下一次分块时重新分配 [推断]。这个次序是增量渲染页错误的修复：先交还块、后清零且清零与失效之间不等存储时，开发板上偶有一次清零没有生效，描述符仍指向已被交还又被新的一段取回的旧头块，块链出现自环，片元作业读到数据字当指针用（plr 读页错误）。修复之前的次序与上游 eaf68f744b 的次序留作开发板对照（`PAN_WDDM_COHERENCY_DIAG` 的 `oom_order_old`、`oom_order_a`，诊断用开关、缺省关，见 [设备内存 › design.md › 一致性诊断开关](../../../umd-common/kmod-win/device-memory/design.md#一致性诊断开关)），三种次序各自防什么写在 `cs_emit_tiler_oom_handler` 交接循环上方的注释里。

### 不变式

1. 片元作业只经由多边形列表不为 0 的平铺器描述符读图元。这一条建立在"多边形列表为 0 即未分块"的推断上（依据见上一小节）[推断]；推断不成立时，守卫会丢掉这一层的图元，开发板判据的每层计数会偏少（见[测试](testing.md)的"多层无附件通道的增量渲染"一项）。处理程序与通道末尾的增量渲染路径在改写暂存描述符时，从本层的描述符读 Tiler 一项，再读它指向的平铺器描述符的多边形列表；为 0 时把暂存描述符的 Tiler 写成 0，这一层按没有图元画。没有平铺器描述符的帧缓冲描述符是只清除的通道用的形式（`prepare_fb_desc` 在没有平铺器描述符时写 0），载入、清除与写回仍然进行，因此未分块的层也按当前一轮的配置清除或载入、写回，下一轮载入的内容正确。会遇到多边形列表为 0 的描述符的时机：首次处理时，当前绘制尚未轮到的描述符；处理程序清零之后，当前绘制已经走过、不再分块的描述符（在下一次处理与通道末尾）。
2. 每一层用当前一轮的描述符数组里自己的那一份，处理程序按数组里的份数走。上下文里的层数（`tiler_oom_ctx.layer_count`）是描述符数组的份数：多视图时是启用的视图个数，不是最高视图号加一；暂存描述符紧跟在普通描述符数组之后。平铺器描述符的个数仍按最高层号算。三组增量渲染描述符与普通描述符在处理过程中只读。
3. 以描述符为基址读写时地址不带指针标记。`FBD_POINTER` 是帧缓冲描述符地址加指针标记（低 6 位：Type、ZS CRC Extension present、Render target count，`panvk_fbd_pointer_tag`）；`setup_tiler_oom_ctx` 存进上下文的两个地址、通道末尾增量渲染路径的两个基址都减去标记，交给 `RUN_FRAGMENT` 时再加上。
4. 处理程序改过的寄存器全部复原。处理程序是一个命令流函数，首尾把改过的寄存器存进、取回保存区。`cs_function_end` 为首尾预留的条数比实际少两条，函数体落在 8 条对齐的余量不足两条时，它报的长度不含最后几条恢复指令；`cs_emit_tiler_oom_handler` 按实际写到的位置取长度。每个变体占一格 `PANVK_TILER_OOM_HANDLER_MAX_SIZE`（2048 字节），程序之后填 0（`NOP`），片元子队列按整格执行。

### 增量渲染的诊断记录

`PANVK_DEBUG=tiler_oom_diag` 打开时，处理程序把每一次处理看到的各平铺器描述符的状态记进一块缓冲，拆队列时写进日志。用途：堆用满之后固件反复调用处理程序时，判断处理程序交还的块是不是平铺器用过的全部块、分块有没有向后面的描述符推进。布局与汇总在 `csf/panvk_tiler_oom_diag.h`，驱动与单测共用。

- 缓冲：片元子队列一块（`init_subqueue_tiler_oom_diag`），GPU 一侧按不经缓存映射，CPU 读到的就是 GPU 写的内容。放 64 轮（`PANVK_TILER_OOM_DIAG_ROUNDS`，每轮至多 `PANVK_TILER_OOM_DIAG_MAX_TDS` = 32 个平铺器描述符），每轮 1344 字节：记录头 64 字节（`counter`、`td_count`、`td_base`、`seq`、`pad` 与 `t_entry`、`t_ir_issue`、`t_ir_done`、`t_release`、`reserved`），`entry[32]` 每项 24 字节共 768 字节，`release[32]` 每项 16 字节共 512 字节；64 轮共 86016 字节。轮之后是通道末尾的小环（`PANVK_TILER_OOM_DIAG_LAST_SLOTS` = 64 格）：头 `panvk_tiler_oom_diag_last_hdr` 32 字节，后接 64 个 `panvk_tiler_oom_diag_last` 各 32 字节，共 2080 字节；整个缓冲 `PANVK_TILER_OOM_DIAG_SIZE` = 86016 + 2080 = 88096 字节。
- 处理程序多出的指令：
  1. 入口（片元作业之前）：写本轮记录头（进入时的增量渲染次数 `counter`、描述符个数 `td_count`、第一个描述符的地址 `td_base`、轮序号 `seq`），再对每个描述符写完成块首尾指针与多边形列表，记 `t_entry`。
  2. 每层的 `RUN_FRAGMENT` 发出之后（不等）记 `t_ir_issue`，等完本层的片元作业之后记 `t_ir_done`（多层通道留最后一层的值）。
  3. 交还之前：每个描述符 `FINISH_FRAGMENT` 用的完成块首尾指针（片元作业之后重新读到的值）写进本轮记录的第二段，交还完记 `t_release`。
- 通道末尾（`panvk_vX_cmd_draw.c` 的 `issue_fragment_jobs`，发生过增量渲染的通道最后一遍片元作业前后）：在最后一遍 `RUN_FRAGMENT` 之前记 `t_last_issue`、本层片元作业做完时记 `t_last_done`，带最近一轮的轮序号，写进缓冲末尾的小环（64 格，写满之后回绕覆盖旧的）。
- 64 轮写满之后回绕覆盖最旧的一轮；轮序号 `seq` 从 1 起单调递增（本条片元子队列的增量渲染总次数），拆队列时按轮序号从旧到新写日志。处理程序的其余部分不变。
- 这些记录只读描述符、只写诊断缓冲与上下文里的诊断字段，不改变处理程序对描述符、帧缓冲描述符与寄存器的处理；多用的寄存器仍然由函数首尾保存、复原。
- 开关关闭时处理程序与发片元作业的命令流没有这些指令，缓冲不分配。带诊断的变体最长 1040 字节，放得进一格 2048 字节。
- 日志（`log_subqueue_tiler_oom_diag`，拆队列时）：按轮序号从旧到新每轮一行汇总，前 4 轮与最新一轮另写每个有内容的描述符一行；每轮另写一行四个 GPU 时间戳，通道末尾小环每格一行，最后一行 `min_ir_wait_us`。行形与读法见[测试](testing.md)的"增量渲染的取证"，开发板上的读数与结论见[排障](troubleshooting.md)第 1 节的"已查明的事实"。

### 与上游的不同

| 本树 | 上游 | 理由 |
|---|---|---|
| 多边形列表为 0 的描述符所在的层，暂存描述符的 Tiler 写 0 | 不判，全部层都经由各自的平铺器描述符画 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_exception_handler.c:267-311] | 无参考；做法依据上面的不变式 1 的推断，推断没有经开发板核实。硬件在处理程序读描述符时还没有把多边形列表写回内存的话，这一条会丢图元；诊断记录第 0 轮的多边形列表取值可以核实 |
| 增量渲染的诊断记录（`PANVK_DEBUG=tiler_oom_diag`） | 没有 | 本树的取证手段，见上一小节 |
| 选层级掩码时，每层分块指针表的预算是"（堆块大小 − 64）÷（描述符的层数 × 2）" | 预算是"堆块大小 − 64"，不计描述符的层数，按每个分块 8 字节 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:1541-1543；ext-src/mesa-main/src/panfrost/lib/pan_desc.c:1846-1911] | 无参考，依据是开发板的层数扫描：按上游的预算，边长 4096 以上的 8 层通道、16384×16384 的 6 层通道建不起多边形列表，设备移除。见上面"分块指针表的预算" |
| 平铺器堆的初始块数取 2 | 取 5 [参考: ext-src/mesa-main/src/panfrost/vulkan/panvk_physical_device.c:502-504] | 只影响开始时的占用；块的大小（2 MiB）、上限（64 块）与在途目标（65535）相同 |
| 增量渲染各轮各有一组按层排列的描述符，按层整份复制到暂存描述符；描述符用本树现有的 `pan_fb_info` 与 `pan_emit_fbd` 生成 | 结构相同；描述符用 `pan_fb_layout` 与 `pan_emit_fb_desc` 生成 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:2119-2180、panvk_vX_exception_handler.c:28-126] | 按上游的结构；帧缓冲布局的改写（`pan_fb_layout`，在 `src/panfrost/lib/`，与 gallium 共用）本树不移植 |
| 暂存描述符里含首发顶点的一个字取本层的普通描述符的 | 只取 Tiler，其余各字都用增量渲染描述符的 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_exception_handler.c:28-126] | 首发顶点在录制时不确定的通道，这一位在运行期只补到普通描述符上（上游同样只补普通描述符 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:2346-2368]）；不取的话增量渲染的片元作业按录制时的缺省值取首发顶点 [推断] |
| 暂存描述符在命令缓冲的描述符内存里，紧跟普通描述符数组；通道末尾发生过增量渲染时逐层复制到暂存描述符、片元作业逐层串行 | 暂存描述符每队列一份 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c:739-751]；更新的上游另把末轮的描述符数组做成每队列一份，首次处理时准备，通道末尾的片元作业不再串行（提交标题 `panvk/csf: preserve FBDs across tiler OOM` [参考: ext-src/mesa-upstream-history]） | 暂存描述符放在哪里不影响结果；末轮数组的改法是性能改进，依赖本树没有的命令流构造器接口（不复原指定寄存器的函数），未移植 |
| 帧缓冲描述符的指针标记在读写之前减去、交给 `RUN_FRAGMENT` 时加上 | 相同 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4837-4844、panvk_vX_exception_handler.c:211-214、283] | 按上游 |
| 处理程序每格 2048 字节、程序之后填 `NOP`、按整格执行 | 相同 [参考: ext-src/mesa-main/src/panfrost/vulkan/csf/panvk_vX_exception_handler.c:367-405] | 按上游；本树另按实际写到的位置取程序长度 |
| 处理程序放不进一格时设备创建返回 `VK_ERROR_INITIALIZATION_FAILED` 并写出变体与字节数 | 断言 | 驱动一侧不新增断言 |
| 没有移植上游的 CRC 状态失效（`invalidate_crc_addrs_from_oom_ctx`） | 首次处理时把通道用到的 CRC 头标成无效 | 本树的 CRC 与帧缓冲布局是旧写法，与上游不对应 |

### 未覆盖的情形

- 视图掩码不连续的多视图通道发生增量渲染：处理程序按启用的视图个数走描述符数组，每一份的层号由 `get_fb_descs` 按视图掩码生成（主机单测覆盖掩码 `0x8201`）。开发板上没有运行过这种通道的增量渲染。
- 处理程序每一轮对通道的全部层各发一次片元作业，与这一次处理实际分了多少层无关（上游相同）。层数多、轮数多时，每轮的固定开销相加可能超过系统的作业超时。
- 不发生增量渲染的普通路径不检查多边形列表：每次绘制重放全部描述符，通道末尾时每个描述符都已分块。通道里的绘制全部被条件渲染跳过、或间接绘制的个数为 0 时，描述符没有分块，普通路径的片元作业仍经由它画；这种情形开发板上没有出现过。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 内部两种几何着色器的键带"16 位槽"掩码 | 两种内部几何着色器按槽的位宽读写，唯一需要的信息是顶点（或域）着色器各输出的分量类型；绘制时从硬件变体的 varying 输出表得到 | 生成器一律按 32 位搬、让片元着色器按 32 位读：片元着色器单独编译，读法由应用的声明决定，改不动 | `panvk_io16.h`、`csf/panvk_vX_cmd_gs.c` |
| 16 位读写在交给 poly 之前由驱动放宽 | poly 只按 32 位处理阶段之间的内存读写，本项目不改 poly | 改 `src/poly` 支持 16 位：poly 由 gallium 与 PanVK 共用 | `poly_nir_lower_gs.c`、`poly_nir_lower_tess.c` |
| 放宽用按位零扩展，读回取低 16 位 | f16 与 16 位整数用同一种转换，读写对称，位不变 | 按类型转换（浮点 `f2f32` 与 `f2f16`，整数 `i2i32` 与 `i2i16`）：要分两种写法；浮点转换受非规格数冲零等浮点控制影响，位不一定保持 [推断] | `panvk_nir_lower_poly.c` 的 `widen_io16` |
| 硬件 varying 一路保持 16 位 | 后端与片元着色器已按 F16 读写，片元着色器单独编译，不知道前面有没有几何着色器 | 所有 16 位 varying 一律按 32 位写读：要改片元着色器的读法，影响所有程序 | `bifrost_compile.c` 的 `bi_emit_store_vary`、`bi_emit_load_vary` |
| `LD_VAR_BUF_IMM` 按最高槽的起始偏移判断 | 立即数只有 8 位，一般 varying 按 location 稀疏排在固定槽之后 | 按输入个数不超过 16 判断：固定槽与稀疏的 location 都没有计入 | Valhall `ISA.xml`、开发板实测 |
| 修在驱动的片元着色器编译里，不修编译器 | 编译器由 D3D 驱动与 Vulkan 驱动共用，改它要重新核对 D3D 一侧 | 编译器在偏移放不下时改用寄存器形式的 `LD_VAR_BUF` | `bifrost_compile.c` 的 `bi_emit_load_vary` |
| 推送集的上传掩码取所有段的并集，包括没有运行的变体 | 判断只看已编出的着色器，不需要知道这次绘制走哪条派发链 | 只取这次绘制实际运行的段：要在上传处重复几何、细分、直通与多边形模式几何着色器的选路判断，与派发链不一致时又会漏传 | `panvk_draw_set_mask.h`、`csf/panvk_vX_cmd_draw.c` 的 `prepare_draw` |
| 输入附件目标判定的颜色映射上界取 `color_map` 的容量 | 附件数未知时 0xff 只表示恒等映射，映射本身只有 8 项；判定只此一处，两处降低一起受保护 | 照上游以 `color_attachment_count` 作上界：附件数未知、下标为 9 时读出映射以外 | `panvk_shader.h` 的 `panvk_input_attachment_static_target` |
| 在 `prepare_draw` 里一次上传，不在派发链里补传 | 上传与标脏都在 `cmd_prepare_push_descs` 一处，派发链只建表 | 派发链建软件变体的表之前补传：上传分散到几何链、细分链与间接绘制几处 | `panvk_vX_cmd_desc_state.c`、`csf/panvk_vX_cmd_gs.c` |
