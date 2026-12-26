# 补丁派发链的参考

本文件写每笔绘制的计划的输入、输出字段、结论与代码位置，顶点与外壳两段的入口与参数填法，细分器三段的派发入口，绘制接线的入口与形态，以及细分 heap 的入口、取值、开关与日志。

- 文档号：`D11-TESS-CHAIN`。

## 入口

`pan_tess_plan.h` 的纯函数：

```c
enum pan_tess_plan_status
pan_tess_plan_draw(struct pan_tess_draw_plan *out,
                   const struct pan_tess_draw_info *in);
```

驱动侧的入口在 `pan_tess.h` 声明、`pan_tess.c` 实现：

```c
struct pan_tess_draw_plan
panfrost_tess_plan_draw(struct panfrost_context *ctx,
                        struct panfrost_uncompiled_shader *hull,
                        uint64_t vertex_outputs, uint32_t vertex_count,
                        uint32_t instance_count);
```

它从上下文取每补丁控制点数（`patch_vertices`），从外壳状态取输出控制点数与输出步长，其余由调用方传入。拒绝时写一条限频的日志，行首为 `panfrost: tessellation draw skipped:`，写出结论、外壳序号、顶点数、实例数、两个控制点数、输出步长与失败取值；没有绑外壳着色器（`NO_HULL`）时没有外壳序号、输出控制点数与输出步长，只写结论、顶点数、实例数与每补丁控制点数。

## 输入

| 字段 | 含义 | 来源 |
|---|---|---|
| `vertex_count` | 每实例的顶点数，带索引绘制时是索引数 | 绘制的数量，不含实例 |
| `instance_count` | 实例数 | 绘制本身 |
| `input_cp_count` | 每补丁的输入控制点数，1～32 | 上下文的 `patch_vertices`（pipe 的 `set_patch_vertices` 记下） |
| `output_cp_count` | 外壳声明的输出控制点数，0～32（0 是 D3D11 允许的"外壳不输出控制点"，外壳工作组宽度取 1） | 外壳 NIR 的 `info.tess.tcs_vertices_out`，记在外壳状态上 |
| `output_stride` | 每个补丁在外壳输出缓冲里的字节步长，4 的倍数 | `poly_tcs_output_stride`，编外壳的计算变体时记在外壳状态上 |
| `vertex_outputs` | 软件顶点着色器写出的输出掩码 | 编软件顶点变体时记下的 `outputs_written`（`panfrost_uncompiled_shader::vs_sw_outputs`） |

## 输出

| 字段 | 含义 |
|---|---|
| `patches_per_instance` | 每实例补丁数，顶点数 ÷ 输入控制点数，余数丢弃 |
| `patch_count` | 补丁总数，每实例补丁数 × 实例数 |
| `vertex_output_bytes` | 软件顶点输出缓冲的字节数 |
| `tcs_output_bytes` | 外壳输出缓冲的字节数 |
| `coord_alloc_bytes` | 坐标分配表的字节数 |
| `count_bytes` | 计数缓冲的字节数 |
| `out_draw_bytes` | 输出绘制参数的字节数，固定 20 |
| `param_block_bytes` | 外壳输出、坐标分配表、计数与输出绘制参数四块之和 |
| `vs_grid[3]` | 软件顶点着色器的工作组数（顶点数，实例数，1），组内 1×1×1 |
| `hull_grid[3]` | 外壳的工作组数（每实例补丁数，实例数，1） |
| `hull_wg[3]` | 外壳的组内大小（输出控制点数，1，1） |
| `tess_threads` | 细分器的线程数，等于补丁总数；组宽 64（`PAN_TESS_KERNEL_WG_SIZE`） |

## 与 `poly_tess_params` 的对应

计划不填 `poly_tess_params`；顶点与外壳两段的准备（`panfrost_tess_chain_vs_hull`）分配之后按下列对应填每笔绘制才定的字段（`pan_tess_chain.h` 的 `pan_tess_chain_fill_params`，驱动与单测共用一份）：

| 计划的字段 | `poly_tess_params` 的字段 |
|---|---|
| `input_cp_count`（上下文的 `patch_vertices`） | `input_patch_size` |
| `output_cp_count`（外壳声明） | `output_patch_size` |
| `patches_per_instance` | `patches_per_instance` |
| `patch_count` | `nr_patches` |
| `output_stride / 4` | `tcs_stride_el`（按 4 字节字） |
| 四块缓冲分配后的地址 | `tcs_buffer`、`coord_allocs`、`counts`、`out_draws` |
| heap 描述符与缓冲基址 | `heap`、`patch_coord_buffer` |

除了表里的字段，`pan_tess_chain_fill_params` 还填两件：外壳的逐顶点输出掩码进 `tcs_per_vertex_outputs`（编译外壳的计算变体时从 poly 的布局记下，与 `poly_tcs_output_stride` 同一次编译）；入口先清零整份结构，落定三类本驱动不填的字段——`index_buffer`（前缀和内核从 heap 分出来后自己写）、两份缺省因子（D3D 的因子全部由外壳写进输出缓冲）与 `flip_v`（只在 Vulkan 的域原点为左下角时为 1，D3D11 恒为 0）。`statistic` 不留在 0 上：它取 `pan_tess_chain::statistic`，管线统计查询进行中时指向上下文计数缓冲里累加域点数的那一格，没有查询时才是 0（内核据此不累加，见[域着色器绘制](../ds-draw/design.md)的"调用数统计"）。

声明决定的静态字段（`partitioning`、`points_mode`、`isolines`、`ccw`、`tcs_patch_constants`）由 `pan_tess_params.h` 的换算填，见[细分器](../tessellator/reference.md)。

## 顶点与外壳两段

### 入口

`pan_context.h` 声明、`pan_tess.c` 实现：

```c
bool panfrost_tess_chain_vs_hull(struct panfrost_batch *batch,
                                 const struct pan_tess_draw_plan *plan,
                                 struct panfrost_uncompiled_shader *vs,
                                 struct panfrost_compiled_shader *vs_sw,
                                 struct panfrost_uncompiled_shader *hull,
                                 struct panfrost_compiled_shader *hull_cs,
                                 struct panfrost_compiled_shader *tes_prog,
                                 struct panfrost_uncompiled_shader *domain,
                                 const struct pipe_draw_info *info,
                                 const struct pipe_draw_start_count_bias *draw,
                                 bool count_only, uint64_t out_draws,
                                 struct pan_tess_chain *chain);
```

`vs_sw` 是顶点着色器接外壳的软件变体（槽 `vs_sw_tcs`），调用方先经 `pan_gs.c` 的 `panfrost_gs_compile_vs_sw(ctx, vs, MESA_SHADER_TESS_CTRL)` 取到：第一次细分绘制时从建 CSO 时保存的未后处理 NIR（`vs_sw_nir`）克隆编出，之后复用；接几何链的那一份在另一个槽（`vs_sw`），两者互不替换。

`panfrost_tess_chain_vs_hull` 按次序做：`panfrost_tess_batch_heap` → 拼声明（域取域自己声明的域，其余四项取外壳的 NIR，补丁常量数取编译外壳时记下的布局）→ 带索引时取索引缓冲的 GPU 地址与可用项数（`panfrost_tess_index_buffer`，见下节）→ 分配软件顶点输出缓冲与四块参数缓冲 → 填两份参数 → 上传并把地址记进 `ctx->poly`。不计入、也不取线程栈。返回真表示参数已就位；返回假表示这一笔不画，`*chain` 清零。每笔一行摘要日志（前 16 次、之后每 256 次）写两个阶段的序号、补丁数与实例数、两段网格与各缓冲地址。

线程栈块在它之后、第一个作业派发之前由 `pan_csf.h` 声明的入口一次取到：

```c
bool GENX(csf_tess_take_stack)(struct panfrost_batch *batch,
                               const struct pan_tess_chain *chain,
                               unsigned draw_tls);
```

细分内核（`chain->kernel` 选的细分器与前缀和）的 `tls_size` 读预编译程序信息，`draw_tls` 是三个派发程序（软件顶点变体、外壳计算变体与域那一段）中最大的 `tls_size`，整链那一遍还连几何链各级程序。两者大的一个先计入 `batch->stack_size`，再经 `panfrost_batch_get_scratchpad` 取块；已有块小于所需时按 `pan_batch_mem.h` 另建一块换上。所需为 0 时不取块、返回真；取不到时 `stack_size` 退回、写原因（[线程栈块取不到](#线程栈块取不到)）并返回假。

`info` 与 `draw` 是这次绘制的参数：带索引时按它们读索引段（`info->index_size`、`info->has_user_indices`、`info->index`、`draw->start`、`draw->count`、`draw->index_bias`），不带索引时只用到 `info->index_size` 一个字段（为 0 即不建表）。

`pan_csf.h` 声明、`pan_csf.c` 实现（按架构编译）：

```c
void GENX(csf_launch_tess_vs_hull)(struct panfrost_batch *batch,
                                   const struct pan_tess_draw_plan *plan,
                                   uint64_t vs_shader, unsigned vs_regs,
                                   uint64_t hull_shader, unsigned hull_regs,
                                   bool hull_merging,
                                   unsigned attribute_offset);
```

两个程序的着色器描述符与常量由调用方发好（同 `csf_launch_gs_compute` 的分工），资源表在派发时发、各取本段的阶段绑定：软件顶点着色器取 `MESA_SHADER_VERTEX` 的绑定，外壳取 `MESA_SHADER_TESS_CTRL` 的绑定。`vs_shader` 为 0（顶点着色器没有输出、二进制为空）时第一段跳过。

### 交给后面各段的结构

`pan_tess_chain.h` 的 `struct pan_tess_chain`：

| 字段 | 含义 |
|---|---|
| `params` | `poly_tess_params` 的 GPU 地址；0 表示这一笔没有派发 |
| `vertex_output` | 软件顶点输出缓冲 |
| `tcs_buffer` / `coord_allocs` / `counts` / `out_draws` | 四块参数缓冲（一段，依次排布） |
| `heap_desc` / `heap_base` | 细分 heap 的描述符与缓冲基址 |
| `kernel` | 参数换算选出的细分内核 |

### `poly_vertex_params` 的填法

`pan_tess_chain.h` 的 `pan_tess_chain_fill_vertex_params`：

| 字段 | 取值 |
|---|---|
| `outputs` | 软件变体记下的输出掩码（`panfrost_uncompiled_shader::vs_sw_outputs`；与计划的软件顶点输出缓冲字节数、外壳读控制点的位置三处同值） |
| `verts_per_instance`、`grid[0..1]` | 顶点数、实例数（计划的 `vs_grid`） |
| `grid[2]` | 1 |
| `grid[3..5]` | 工作组 1×1×1（poly 的"indirect local"格式，直绘也照填） |
| `output_buffer` | 软件顶点输出缓冲 |
| `index_buffer` | 应用索引缓冲在起始索引处的 GPU 地址，用户索引是上传到批内存池的那一段（`panfrost_tess_index_buffer`）；起始索引越过缓冲末尾时取缓冲起点；不带索引时为 0 |
| `index_size_B` | 索引宽度 1、2 或 4 字节；不带索引时为 0 |
| `index_buffer_range_el` | 从起始索引起的可用项数，按索引缓冲的大小夹过（`pan_index_range.h`），可以为 0；不带索引时为 0 |
| `_pad` | 0（几何着色器路径的 RasterizedStream） |

### 带索引的取数（panfrost_tess_index_buffer）

`pan_tess.c` 的 static 函数，由 `panfrost_tess_chain_vs_hull` 在计划之后、分配之前调，只用于直接绘制；间接绘制取缓冲起点与整个缓冲的项数，首个索引由 setup 内核在 GPU 上加。

```c
/* pan_tess.c（static） */
static bool panfrost_tess_index_buffer(struct panfrost_batch *batch,
                                       const struct pipe_draw_info *info,
                                       const struct pipe_draw_start_count_bias *draw,
                                       uint64_t *ib_gpu, unsigned *range_el);
```

| 项 | 取值 |
|---|---|
| 缓冲索引 | `*ib_gpu` = 资源基址 + `draw->start × index_size`，`*range_el` = `pan_index_range_el(width0, 偏移, index_size)`；起始索引越过末尾时项数 0、地址取资源基址；记本批对资源的读访问（`panfrost_batch_read_rsrc`） |
| 用户索引 | 上传 `draw->count × index_size` 字节到批内存池（4 字节对齐），`*range_el` = `draw->count` |
| 取索引 | 软件变体的 `poly_load_index_buffer` 按 `index_size_B` 取 8、16 或 32 位；越界的索引读第 0 项以免越界访问，结果置 0 |
| 基准顶点 | 软件变体取到索引后加 `load_first_vertex`（`draw->index_bias`），派发时的属性偏移给 0 |
| 图元重启 | 不认：补丁拓扑是列表，`0xFFFF`、`0xFFFFFFFF` 是普通索引值（D3D 的规则 [推断]，探针 `tess_idx` 只实测了起始索引 4、基准顶点 -2 那一笔，重启值未在开发板上核对） |
| 返回假 | 只有用户索引上传失败（或索引数为 0）一种，整笔不画并写原因 |

### 拒绝与日志

| 行首 | 何时写 | 字段 |
|---|---|---|
| `panfrost: tessellation draw skipped: <原因>` | 带用户索引的绘制上传不了索引（`no room in the batch pool for the user indices`）或不要索引（`the draw asks for no indices`）（[带索引的取数](#带索引的取数panfrost_tess_index_buffer)） | 原因、起始索引、索引数、索引宽度、基准顶点、可用项数；头 16 次与之后每 64 次 |
| `panfrost: tessellation buffers NOT allocated` | 批内存池装不下软件顶点输出缓冲、安全页、参数块或两份参数结构之一 | 失败序号、批次序号、哪一块与字节数 |
| `panfrost: tessellation draw skipped: <换算原因>` | 外壳的声明换算不出内核（外壳没声明域） | 两个阶段的序号、失败取值 |
| `panfrost: tessellation draw #…` | 每笔一行的摘要（前 16 次、之后每 256 次；另加每个外壳着色器的第一笔——探针 `-tess` 的前几项就把前 16 次用完，带索引与实例化的那几笔靠这一条留下自己的行） | 两个阶段的序号、补丁数 × 实例数（含起始实例与实例数）、每实例补丁数、每补丁控制点数、外壳输出的字节步长、外壳的补丁常量数与逐顶点输出掩码、两段网格、四个缓冲地址 |

细分计划与 heap 的拒绝日志见上面两节；两段的派发没有新的拒绝：计划为 `OK` 才到这里，网格三维都不为 0 由计划保证。

### 取块的日志

线程栈块与共享内存块的取块在 `pan_job.c`（`panfrost_batch_get_scratchpad`、`panfrost_batch_get_shared_memory`），判定是 `pan_batch_mem.h` 的 `pan_batch_mem_decide`（沿用、新建或换块）。两种块各写两类日志：

| 行首 | 何时写 | 字段 |
|---|---|---|
| `panfrost: batch #…: thread local storage block created` | 本批还没有线程栈块，按这一步的需求新建一块（信息级） | 批次序号、这一步的每线程请求、批次的 `stack_size`（每线程字节数）、整块字节数（十进制与十六进制）、序号；每线程不小于 4 KiB 的块不限次，更小的块头 16 次与之后每 256 次 |
| `panfrost: batch #…: thread local storage block replaced` | 已有的线程栈块小于这一步的需求，另建一块换上（信息级） | 批次序号、旧块字节数、这一步要的整块字节数、这一步的每线程请求、批次的 `stack_size`、序号；头 16 次与之后每 256 次 |
| `panfrost: batch #…: workgroup shared memory block replaced` | 已有的共享内存块小于这一次派发的需求，另建一块换上（信息级） | 批次序号、旧块字节数、这一次要的整块字节数、序号；头 16 次与之后每 256 次 |
| `panfrost: batch #…: <块名> block NOT allocated` | 新建或换块时 BO 无法创建；块名是 `Thread local storage` 或 `Workgroup shared memory` | 批次序号、请求字节数、已有块字节数、失败序号；头 16 次与之后每 64 次。批次上记的块不变，取块返回空 |

第一行的整块字节数按这一步的每线程请求与批次的 `stack_size` 中大的一个换算（`pan_get_total_stack_size`）：开发板上三角形域的细分批次是 `159383552` 字节（`0x9800000`，152 MiB），四边形域是 `318767104` 字节（`0x13000000`，304 MiB）。上板时据这一行确认域与整块大小，[设计](design.md)的"线程栈块"写了取值来源。

细分绘制取块是本笔第一个作业派发之前的那一次（[设计](design.md)的"调用次序"），本笔各作业沿用那一块。换块那一行出现在同批先前已有更小的块时：同批先画三角形域、后画四边形域，或同批先前的普通绘制建了更小的块。

### 线程栈块取不到

| 行首 | 何时写 | 字段 |
|---|---|---|
| `panfrost: tessellation draw skipped: batch #… thread local storage block NOT allocated` | `GENX(csf_tess_take_stack)` 取块失败（显存不足），这一笔不画（错误级） | 批次序号、细分内核的每线程字节数、派发程序的每线程字节数、批次原有的 `stack_size`、整块字节数、失败序号；头 16 次与之后每 64 次。建分配失败的返回码在 `pan_job.c` 的 `panfrost_batch_get_temp_mem` 写的那一行 |

取不到时批次的 `stack_size` 退回本笔之前的值：这一笔没有作业进批次，批提交不必再按本笔的大块取块。

## 细分器三段

### 入口

`pan_csf.h` 声明、`pan_csf.c` 实现（按架构编译）：

```c
void GENX(csf_launch_tess_tessellator)(struct panfrost_batch *batch,
                                       const struct pan_tess_draw_plan *plan,
                                       const struct pan_tess_chain *chain);
```

由绘制接线在 `GENX(csf_launch_tess_vs_hull)` 之后调。依次派发三段：细分器计数（`POLY_TESS_MODE_COUNT`）→ 前缀和 → 细分器写域点（`POLY_TESS_MODE_WITH_COUNTS`），前两个细分器段经 `GENX(panfrost_tess_launch_kernel)`、前缀和经 `GENX(panfrost_tess_launch_prefix_sum)`（两个包装也实现在 `pan_csf.c`，声明在 `pan_tess.h` 的按架构守卫段，见[细分器](../tessellator/reference.md)的"内核派发"）；程序取 `chain` 的 `kernel`，参数缓冲取 `chain` 的 `params`。每段派发前 `csf_xfb_barrier` 等上一段写完并失效缓存、派发后记 `xfb_unsynced`（照 `csf_launch_gs_compute` 的口径）。

### 交给各段的取值

| 段 | 取值 |
|---|---|
| 细分器计数与写域点 | 网格 = 补丁总数个线程（`plan` 的 `patch_count`，组宽 64 在包装里换算成工作组数）；程序 = `chain` 的 `kernel`；参数 = `chain` 的 `params` |
| 前缀和 | 网格恒 1×1×1；`c_prims`、`c_invs` 与 `increment_stats` 取 `pan_tess_chain` 的三格（查询进行中才有地址；没有几何着色器时 `increment_stats` 为 1，带几何着色器时由几何链的 pre-GS 数，取 0） |

### 跳过与拒绝

| 情况 | 处理 |
|---|---|
| 补丁总数为 0 | 三段连前缀和一起跳过：前缀和的包装没有补丁数参数，单调用会写输出绘制参数；这条在入口判，包装里的 0 补丁判定挡不住它 |
| `chain` 的 `params` 为 0 | 调用方不该调到这里（准备返回假时 `*chain` 清零、整笔跳过）；包装会各写一条限频原因行 |
| 模式越界、内核无程序 | 包装里拒绝并限频写原因，取值见[细分器](../tessellator/reference.md)的"失败与越界" |

细分器三段的派发本身没有新的拒绝：补丁总数与程序由计划与参数换算保证，包装的两条旧拒绝是最后一道挡板。

## 绘制接线（panfrost_draw_vbo 的补丁转接）

### 入口

`pan_cmdstream.c` 实现（static，声明即定义处）：

```c
static void panfrost_tess_draw_vbo(struct pipe_context *pipe,
                                   const struct pipe_draw_info *info,
                                   unsigned drawid_offset,
                                   const struct pipe_draw_indirect_info *indirect,
                                   const struct pipe_draw_start_count_bias *draws,
                                   unsigned num_draws);
```

`panfrost_draw_vbo` 对 `MESA_PRIM_PATCHES` 整类分流到这里（计数 `ctx->draw_calls` 一次），形态检查与几何槽的换入（`panfrost_tess_draw_pass`；线框时分一遍或两遍，见 `pan_sidefx.h` 的 `pan_wireframe_passes`）后对每个非 0 顶点数的 draw 调 `panfrost_tess_single_draw`（`#if PAN_ARCH >= 10`）：编外壳的计算变体 → 取顶点着色器接外壳的软件变体（`panfrost_gs_compile_vs_sw`）→ 算计划 → 编域那一段的变体（没有几何着色器取硬件变体，有则取软件变体）→ 有几何着色器时先算几何链的计划 → `prepare_draw`（收 rast 的绘制参数）→ `panfrost_tess_chain_vs_hull` → `GENX(csf_tess_take_stack)` 取本笔的线程栈块 → 发两段的描述符与常量 → `GENX(csf_launch_tess_vs_hull)` → `GENX(csf_launch_tess_tessellator)` → 没有几何着色器时发 rast 的描述符与常量、`GENX(csf_launch_tess_rast)`，有则把前缀和写的输出绘制参数交给 `panfrost_gs_dispatch_chain`。派发的记账：每段计算作业记 `compute_count`（软件顶点段在二进制为空时跳过、不计），rast 段整笔记一次 `draw_count`——批次的第一笔在 `csf_emit_draw_state` 里发 tiler 的 OOM 上下文并起 VT 上下文，批尾 fragment 作业按 `draw_count > 0` 收尾。

### 接上的形态

接带索引或不带索引、直接或间接（含实例化与起始实例、DrawAuto）、有没有几何着色器与流输出的补丁绘制，接法见[补丁的带索引、实例化与间接](../patch-forms/design.md)与[细分接几何着色器](../tess-gs-so/design.md)。带索引时软件顶点着色器在 GPU 上取索引（`pan_tess.c` 的 `panfrost_tess_index_buffer`）；间接绘制由 setup 内核在 GPU 上算补丁数与网格；笔数在 GPU 缓冲里的间接绘制在 `panfrost_draw_vbo` 开头回退成直接绘制。rast 段（第 6 段，域着色器绘制）按细分输出的图元以 IDVS 画细分器写出的 u32 索引，计数与索引缓冲都来自 GPU 写的输出绘制参数与细分 heap（见下节"rast 段"）。光栅化被丢弃（`rasterizer_discard` 或剪裁掉整个目标）时整笔不画。

### 拒绝与日志

| 行首 | 何时写 | 字段 |
|---|---|---|
| `panfrost: draw with patch topology (MESA_PRIM_PATCHES = …) skipped: <原因>` | 形态这一步不接（原因见下表） | 拓扑取值、原因、序号；数量写顶点数与实例数，间接绘制与 DrawAuto 改写参数缓冲与偏移、`count_from_stream_output` 是否非空；头 4 次与之后每 1024 次 |
| `panfrost: tessellation draw skipped: domain shader #… has no hardware variant binary (nothing to draw)` | 域硬件变体编出来是空二进制（域一个输出都没有） | 域的序号；头 16 次与之后每 64 次 |
| `panfrost: tessellation draw #…` | 每笔一行的摘要，在 `panfrost_tess_chain_vs_hull` 里，接线层不重复打 | 见[顶点与外壳两段](#顶点与外壳两段)的"拒绝与日志" |

形态不接的原因（`pan_tess_draw_skip` 的枚举，行内英文原文）：

| 原因（英文原文） | 形态 | 说明 |
|---|---|---|
| `the tessellation stages are not enabled (v10+ with RK_GS only)` | 架构低于 v10 或 `RK_GS` 为 0 | 开关不开时的挡板（前端在建外壳处已拒绝） |
| `no vertex shader is bound` / `no hull shader is bound` / `no domain shader is bound` | 三个阶段的绑定缺失 | 前端的绘制前检查已挡，防御挡板 |

补丁拓扑下的 DrawAuto 不进这张表：`count_from_stream_output` 非空且没有参数缓冲时，顶点数在 CPU 上按 0 号流输出目标已写到的字节计算，之后按直接绘制经过同一条路径；顶点数为 0 时整笔不画，不写原因。

### rast 段（域着色器绘制）

接在 `GENX(csf_launch_tess_tessellator)` 之后，`pan_csf.h` 声明、`pan_csf.c` 实现：

```c
void GENX(csf_launch_tess_rast)(struct panfrost_batch *batch,
                                const struct pipe_draw_info *info,
                                unsigned drawid_offset,
                                const struct pan_tess_chain *chain);
```

| 项 | 取值 | 依据 |
|---|---|---|
| 入口等待 | `csf_xfb_barrier` | 第 5 段出口记了 `xfb_unsynced`，域点与 u32 索引刚写完，读之前等它并失效缓存 |
| 顶点着色器 | 域着色器的硬件变体（`panfrost_tes_compile`，按编译键、点模式与像素着色器读不读图元编号缓存；读图元编号的这一份多写补丁号的 flat 输出，见[域着色器绘制](../ds-draw/design.md)），调用方换进 VERTEX 程序槽 | 程序描述符与位置 / varying 两个程序的选择照普通绘制（`csf_emit_draw_state` 按 `info->mode` 取） |
| 资源表 | `MESA_SHADER_TESS_EVAL` 阶段的绑定（`csf_emit_draw_state` 的 `vs_res_stage`） | 域着色器的 UBO / 纹理 / 采样器绑在 TESS_EVAL；几何链的 rast 取 `GEOMETRY`，普通绘制取 `VERTEX`，同一函数的三种阶段参数 |
| 绘制图元 | 点模式输出点、等值线域输出线、其余输出三角形（`pan_tess_chain.h` 的 `pan_tess_rast_prim`） | `info` 是调用方按输出图元填的 rast 绘制；FS 变体与批次三态按它取 |
| 索引缓冲 | 基址 `chain.heap_base`（细分 heap 缓冲基址，`pan_tess.c` 的 `panfrost_tess_batch_heap`）、大小 `PANFROST_TESS_HEAP_SIZE` 整块、宽度 32 位、图元重启关 | 索引缓冲在 heap 里的偏移由首个索引（按 u32 元素计）给出，从 heap 起点起算不会越过末尾；细分器写的索引里没有分隔值 |
| 计数寄存器 | `chain.out_draws` 的前四个字（索引数、实例数、首个索引、顶点偏移）一起装进 `INDEX_COUNT` 起的四个寄存器，`cs_wait_slot` 等装载完成 | 索引总数与索引缓冲在 heap 里的偏移只有 GPU 知道，照 `csf_launch_gs_rast` 的 `draw_params` 一支读；实例数那一格是 1，索引数那一格已含全部实例的补丁（[设计](design.md)的"实例化"一节） |
| 图元编号位 | `PRIMITIVE_FLAGS` 的 `Primitive Index Enable` / `Override` 由 `csf_emit_draw_state` 按着色器声明置（片段着色器读、域硬件变体写补丁号），位置流按 `needs_extended_fifo` 取扩展格式 | tiler 把顶点着色器写的图元编号装进片段阶段读的寄存器；两个位与格式不涉图元编号的绘制不置，落法见[域着色器绘制](../ds-draw/design.md) |
| 其余寄存器 | `INSTANCE_OFFSET` 写 0（前缀和写下的第 5 个字也是 0）、FS 状态与 varying 描述符由调用方在换程序后重发（`panfrost_update_shader_state(FRAGMENT)` + `panfrost_clean_state_3d`） | 起始实例在 rast 段没有消费者：它只改软件顶点着色器的逐实例取数偏移（经 `panfrost_set_base_instance` 加在属性描述符的偏移上）；域硬件变体不取逐实例属性，域着色器读到的 `SV_InstanceID` 恒 0（未接项，见[设计](design.md)的"实例化"一节）；其余同几何着色器链的 rast 段 |

非细分绘制与 `csf_emit_draw_state` 的关系：普通绘制、几何链 rast 与本段走同一个函数，函数不收细分特有的参数、没有细分特有的分支；`PRIMITIVE_FLAGS` 的图元编号两位与位置流格式按着色器声明判定，两位与格式不涉图元编号的绘制发射逐项不变（着色器二进制一半由 59 个 `bin_hash` 覆盖；两位与格式的判定由代码读出，未在开发板上核对，见[测试](testing.md)）。

## 细分 heap

### 入口

`pan_tess.h` 声明、`pan_tess.c` 实现：

```c
bool panfrost_tess_batch_heap(struct panfrost_batch *batch, uint64_t *desc,
                              uint64_t *base);
```

每笔细分绘制调一次：

- 本批第一次调用：建上下文那块缓冲（`PANFROST_TESS_HEAP_SIZE`，`pipe_buffer_create`）、在批内存池建 `struct poly_heap`、把缓冲按写访问记在批次上（`panfrost_batch_write_bo`）。线程栈不在这里计入（[顶点与外壳两段](#顶点与外壳两段)的 `GENX(csf_tess_take_stack)`）。之后命中，返回同一对地址。
- `desc` 填 `poly_tess_params::heap`，`base` 填 `poly_tess_params::patch_coord_buffer`。
- 缓冲无法创建或批内存池分配不出描述符时返回 false 并写原因，调用方不派发。

### 描述符与缓冲

| 项 | 取值 |
|---|---|
| 整块大小 | 128 MiB（`PANFROST_TESS_HEAP_SIZE`） |
| 描述符 `base` | 缓冲基址 |
| 描述符 `bottom` | 0（每批新建） |
| 描述符 `size` | 整块 |
| 溢出位 | `bottom` 第 31 位（`PANFROST_TESS_HEAP_OVERFLOW`） |

### 开关

| 环境变量 | 取值 | 作用 | 读的时机 |
|---|---|---|---|
| `RK_TESS_DEBUG` | 数值位掩码：位 0（值 1）在每次 flush 之后为每批写一行 `tessellation heap usage`，并读回 heap 的溢出位写原因；不设或 0 关闭 | 排障 | 建上下文时读一次，只在外壳与域打开时 |

### 上界与换批

每笔派发之前的判定，相关入口在 `pan_tess_plan.h`（纯函数，单测与驱动共用）：

| 函数 | 做什么 |
|---|---|
| `pan_tess_heap_patch_counts(域, 点模式, 因子)` | 一个补丁在 heap 里的点数与索引数，照 `src/poly/cl/tessellator.h` 的算式；因子按整数划分的奇偶取算式 |
| `pan_tess_heap_patch_bound(域, 点模式)` | 一个补丁的字节数上界：`align16(8 × 点数) + 4 × 索引数`，因子取 `PAN_TESS_HEAP_MAX_FACTOR`（64） |
| `pan_tess_heap_draw_bound(域, 点模式, 补丁数)` | 一笔的上界：补丁数 × 每补丁上界 + 12，按 64 位算；补丁数 0 时回 0 |
| `pan_tess_heap_decide(已用, 上界, 整块)` | `PAN_TESS_HEAP_HANDOVER`（先交出本批）或 `PAN_TESS_HEAP_KEEP`（本批画）；已用为 0 时取后者 |
| `pan_tess_heap_account(已用, 上界, 整块)` | 新的已用值：加上 `min(上界, 整块)`，结果不超过整块 |

驱动侧：`pan_cmdstream_tess.c` 的 `panfrost_tess_single_draw` 在取到批次、剔除判定之后算上界并判定；交出本批时调 `panfrost_get_fresh_batch_for_fbo` 之后重取 `prepare_draw`（与 `panfrost_gs_single_draw` 的同一做法）。累计值两个字段在 `pan_job.h` 的 `struct panfrost_batch::tess`：`bound_used`（字节）与 `patches`（补丁总数，间接绘制不计）。间接绘制与接几何着色器的细分绘制按整块算上界（数量在 GPU 上）。

### 日志

| 行首 | 何时写 | 字段 |
|---|---|---|
| `panfrost: tessellation heap NOT created` | 缓冲无法创建 | 失败序号、字节数、批次序号 |
| `panfrost: tessellation heap descriptor NOT allocated` | 批内存池分配不出描述符 | 失败序号、批次序号、描述符字节数 |
| `panfrost: tessellation heap draw bound exceeds the whole heap` | 这一笔的上界超过整块（这一笔独占本批）。只有直接绘制且不接几何着色器时才写：间接绘制与接几何着色器时上界直接取整块，`上界 > 整块` 永不成立，因此这一行不由这类绘制写出（代码里 `if (indirect)` 那条分支按现在口径不可达，间接绘制只在下面那行用量里报一次整块占用） | 失败序号、批次序号、补丁数（只有直接绘制路径写得出，不存在 `patch count unknown` 的写法）、域、输出拓扑、上界、整块字节数 |
| `panfrost: tessellation heap usage` | 开关位 0 打开、flush 之后每批一行 | 批次序号、本批细分笔数、补丁数、累计上界、读回的用量（`bottom` 低 31 位） |
| `panfrost: tessellation heap overflow` | 开关打开、flush 之后读到溢出位 | 失败序号、批次序号、本批细分笔数、heap 大小、`bottom` |
| `panfrost: RK_TESS_DEBUG=` | 设了开关 | 取值，以及是否启用了读回 |

### 代码位置

| 内容 | 位置 |
|---|---|
| heap 入口、诊断读回与上下文清理 | `src/gallium/drivers/panfrost/pan_tess.c` 的 `panfrost_tess_batch_heap`、`panfrost_tess_heap_diag_check`、`panfrost_tess_context_cleanup` |
| 上界、判定与记账的纯函数 | `src/gallium/drivers/panfrost/pan_tess_plan.h` 的 `pan_tess_heap_patch_counts`、`pan_tess_heap_patch_bound`、`pan_tess_heap_draw_bound`、`pan_tess_heap_decide`、`pan_tess_heap_account` |
| 上界的单测 | `src/gallium/drivers/panfrost/pan_tess_plan_test.c`（`meson test` 的 `pan-gallium` 套件） |
| 判定与换批的接线 | `src/gallium/drivers/panfrost/pan_cmdstream_tess.c` 的 `panfrost_tess_single_draw` |
| 常量（整块大小、溢出位、因子上限） | `src/gallium/drivers/panfrost/pan_tess.h`、`pan_tess_plan.h` |
| 每批的描述符与本批上界字段 | `src/gallium/drivers/panfrost/pan_job.h` 的 `struct panfrost_batch::tess` |
| 上下文缓冲与诊断表 | `src/gallium/drivers/panfrost/pan_context.h` 的 `struct panfrost_context::tess`、`struct pan_tess_heap_diag` |
| 开关读取与 flush 之后的读回点 | `src/gallium/drivers/panfrost/pan_context.c` 的 `panfrost_create_context`、`panfrost_flush` |
| 批次的 BO 写访问与提交时的同步点 | `pan_job.c` 的 `panfrost_batch_write_bo`、`pan_csf_wddm.c` 的 `csf_submit_collect_wait_ops`（DRM 版在 `pan_csf.c`） |
| `poly_heap` 的布局与分配 | `src/poly/geometry.h`、`src/poly/cl/tessellator.h` 的 `poly_heap_alloc_points` |

## 结论

| 结论 | 失败取值 | 含义 | 处理 |
|---|---|---|---|
| `PAN_TESS_PLAN_OK` | — | 有补丁可画 | 按各字段分配与派发 |
| `PAN_TESS_PLAN_NO_PATCHES` | — | 顶点数不足一个补丁，或实例数为 0 | 不分配、不派发、不写日志 |
| `PAN_TESS_PLAN_INPUT_CP_COUNT` | 收到的控制点数 | 每补丁控制点数不在 1～32 | 丢弃这次绘制 |
| `PAN_TESS_PLAN_OUTPUT_CP_COUNT` | 收到的控制点数 | 输出控制点数超过 32 | 丢弃这次绘制 |
| `PAN_TESS_PLAN_HULL_LAYOUT` | 输出步长 | 输出步长为 0 或不是 4 的倍数 | 丢弃这次绘制 |
| `PAN_TESS_PLAN_PATCH_COUNT` | 补丁总数 | 补丁总数超过 32 位 | 丢弃这次绘制 |
| `PAN_TESS_PLAN_VERTEX_OUTPUT_SIZE` | 字节数 | 软件顶点输出缓冲超过 32 位 | 丢弃这次绘制 |
| `PAN_TESS_PLAN_PARAM_BUFFERS` | 字节数 | 坐标分配表或计数缓冲超过 32 位 | 丢弃这次绘制 |
| `PAN_TESS_PLAN_TCS_OUTPUT_SIZE` | 字节数 | 外壳输出缓冲超过 32 位 | 丢弃这次绘制 |
| `PAN_TESS_PLAN_PARAM_BLOCK_SIZE` | 字节数 | 四块参数缓冲之和超过 32 位 | 丢弃这次绘制 |
| `PAN_TESS_PLAN_NO_HULL` | — | 没有绑外壳着色器 | 丢弃这次绘制并写原因 |

除 `OK` 外，所有输出字段为 0。`NO_PATCHES` 不是错误：不足一个补丁的顶点按 D3D 的定义被丢弃，没有输出。

## 代码位置

| 内容 | 位置 |
|---|---|
| 纯函数、输入与输出结构、结论字符串 | `src/gallium/drivers/panfrost/pan_tess_plan.h`；补丁数与四块参数缓冲的尺寸核对调与 PanVK 共用的 `src/panfrost/lib/pan_tess_draw.h` 的 `pan_tess_draw_sizes` |
| 驱动侧入口与拒绝日志 | `src/gallium/drivers/panfrost/pan_tess.c` 的 `panfrost_tess_plan_draw` |
| 入口声明 | `src/gallium/drivers/panfrost/pan_tess.h` |
| 单测 | `src/gallium/drivers/panfrost/pan_tess_plan_test.c` |
| 绘制接线的分流、形态检查与一笔的次序 | `src/gallium/drivers/panfrost/pan_cmdstream_tess.c` 的 `panfrost_tess_draw_vbo`、`panfrost_tess_single_draw`、`pan_tess_draw_skip` |
| rast 段的派发入口 | `src/gallium/drivers/panfrost/pan_csf.c` 的 `GENX(csf_launch_tess_rast)`（声明在 `pan_csf.h`） |
| rast 段的绘制图元与两段参数填法 | `src/gallium/drivers/panfrost/pan_tess_chain.h` 的 `pan_tess_rast_prim`、`pan_tess_chain_fill_params`、`pan_tess_chain_fill_vertex_params` |
| 带索引的取数 | `src/gallium/drivers/panfrost/pan_tess.c` 的 `panfrost_tess_index_buffer`；填参数在 `pan_tess_chain.h` 的 `pan_tess_chain_fill_vertex_params`；越界规则在 `pan_index_range.h`；取索引在 `src/poly/geometry.h` 的 `poly_load_index`（几何着色器路径同用） |
| 域硬件变体的编译入口 | `src/gallium/drivers/panfrost/pan_tess.c` 的 `panfrost_tes_compile`（原型也在 `pan_context.h`） |
| 图元编号位的打包与像素着色器读法的判定 | `src/gallium/drivers/panfrost/pan_csf.c` 的 `csf_emit_draw_state`（`PRIMITIVE_FLAGS`）、`src/gallium/drivers/panfrost/pan_cmdstream_tess.c` 的 `panfrost_tess_single_draw`（`fs_reads_primid` 取绑定像素着色器编译产物的 `info.fs.reads_primitive_id`，与 `csf_emit_draw_state` 装 tiler 两位用的是同一份判据，两处不会分叉） |
| 外壳输出步长与逐顶点输出掩码 | `src/poly/nir/poly_nir_lower_tess.c` 的 `poly_tcs_output_stride`、`poly_tcs_per_vertex_outputs` |
| 软件顶点输出缓冲的布局 | `src/poly/geometry.h` 的 `poly_tcs_in_size` |
