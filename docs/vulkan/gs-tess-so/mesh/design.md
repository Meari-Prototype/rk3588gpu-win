# 网格着色模拟的设计

本文件写网格着色模拟的两段与任务段、输出槽布局、控制块与批计划、输出压缩、光栅段、准备内核、编译接线、命令录制与能力开关，并写出每一处与其他实现不同的做法及其理由。

- 文档号：`VK-GTS-MESH`。

## 概述

Mali GPU 没有网格着色硬件。网格与任务着色器在 PanVK 上编成三个变体：

| 变体 | 阶段 | 做什么 |
|---|---|---|
| `PANVK_MS_VARIANT_RAST`（0 号） | 硬件顶点着色器，经 IDVS | 每个顶点按顶点号在顶点数数组上二分，还原出组、图元与角，从本组的输出槽取值，写 varying |
| `PANVK_MS_VARIANT_MAIN`（1 号） | 计算着色器 | 应用的网格着色器降成计算：每个工作组写数量、索引、剔除位与输出，末尾记下本组压缩后的顶点数 |
| `PANVK_TS_VARIANT_MAIN`（任务段） | 计算着色器 | 应用的任务着色器降成计算：每个任务工作组把派生的网格网格与组数写进任务记录，payload 写进记录 |

次序照几何着色器模拟，把硬件顶点阶段排在 0 号：`get_vs_variant` 依次判网格、几何、域、顶点，绑网格时取 0 号变体；varying 链接也按这一段取。

一次网格绘制按批进行。无任务段时，网格批的批数在 CPU 上已知；有任务段时，任务批的批数在 CPU 上已知，每批派生的网格组数只有 GPU 知道，网格批由命令流在 GPU 上循环。每个网格批先由主段把这一批的输出写进本队列的 poly heap，命令流随后对顶点数数组做前缀和，再由一次 IDVS 绘制按压缩后的顶点数画出来。两段与命令录制之间只有两份约定：`panvk_mesh_layout.h` 的输出槽布局，以及 `panvk_mesh_plan.h` 的控制块、heap 划分与查找。任务主段、准备内核与网格主段共用同一份控制块。

## 依赖

- 依赖 Vulkan 命令执行（`VK-CMD`）：三个绘制入口与全部作业都在顶点/分块子队列上录制，需要它提供命令流、屏障、条件渲染的谓词包装与子队列提交。
- 依赖几何着色器模拟（`VK-GTS-GEOM`）的机制：`cmd_gs_launch_compute` 发计算作业、`cmd_gs_compute_barrier` 等全部 iter 槽、`cmd_gs_compute_reset_idvs` 把暂存寄存器置脏、每队列一块的 poly heap 与 `cmd_init_poly_heap`，以及预编译的 `panlib_gs_prefix_sum` 内核。
- 依赖管线统计查询（`VK-GTS-STATS`）：任务与网格调用数两位、网格图元生成查询共用它的结果缓冲、压缩寻址与可用位。
- D3D12 的网格与放大着色器入口（第三阶段）依赖本模块的 Vulkan 一侧。

## VK-GTS-MESH-OUT 输出槽布局与分批

### 输出槽

一个网格工作组对应 heap 上的一个输出槽，槽内全部是 32 位字，分三段：

| 区 | 起点 | 大小 | 内容 |
|---|---|---|---|
| 槽头 | 0 | 16 字节 | 第 0 字顶点数，第 1 字图元数，第 2、3 字为 0 |
| 顶点区 | 16 | `16 × 每顶点输出槽数 × 最大顶点数` | 每个顶点一个 16 字节的槽，按槽号从小到大排 |
| 图元区 | `16 + 最大顶点数 × 顶点步长` | `16 × (1 + 每图元输出槽数) × 最大图元数` | 每个图元头 16 字节放索引与剔除位，其后是每图元输出槽 |

- 每顶点输出槽 = `outputs_written & ~per_primitive_outputs` 的各位，按槽号从小到大排；每图元输出槽 = `per_primitive_outputs` 去掉 `VARYING_SLOT_PRIMITIVE_INDICES`（索引数组）与 `VARYING_SLOT_CULL_PRIMITIVE`（剔除位）两槽，同样按槽号从小到大排。
- 槽内第 `sv` 个槽的序号是掩码里比它小的已用位数。定址照 RADV 的 `ms_out_mode_scratch_ring`。
- 图元头的索引槽：点用第 0 字，线用第 0～1 字，三角用第 0～2 字；第 3 字是剔除位（0 或 1）。索引与剔除位同放一个 16 字节。原因：三角索引最多用 3 个字，第 4 个字放剔除位不增加图元步长。
- 槽大小 = 三段之和按 64 字节向上取整。原因：各组的槽在 heap 上首尾相接，64 字节对齐使每组的起点落在缓存行边界上。
- 每个槽记下 `nir_alu_type` 分量类型（含位宽）与 16 位位掩码，光栅段按记下的类型写 varying。
- 顶点区在前、图元区在后照 llvmpipe 的 `lp_mesh_call_draw`。

头 16 字节的两项为 0 没有参考。原因：槽头占满一个 `vec4`，图元区的起点因此仍是 16 的倍数，偏移算式统一按 16 字节计算；两个 0 字不用另建变量记录槽头长度。

### 槽区

- 一条队列的 heap 是 64 MiB。控制区、任务区、顶点数数组与槽区的划分见[控制块与批计划](#VK-GTS-MESH-CTRL%20控制块与批计划)。
- 网格区里先是每组一个 32 位顶点数的数组，按 64 字节取整；其后是这一批的 B 个输出槽。第 g 组（批内号）的槽在 `heap 起点 + slots_off + g × slot_B`，`slots_off` 与 `slot_B` 都由控制块给出或按布局计算。
- heap 起点在执行时才确定：三段与命令录制都从本命令缓冲自己的 heap 描述单元（`struct poly_heap` 的 `base` 字段，偏移 0）读，录制时不写死地址。
- 不使用、不修改 heap 的 `bottom`。几何与细分链用 `bottom` 分块；网格的槽从固定起点排起，与它们的汇点不冲突。原因：网格的输出量随组数增长，需要整个 heap 按批复用；参与 `bottom` 的分块会把网格的可用起点推到链上已经用掉的位置。

取值示例：最大 256 顶点、256 图元、每顶点 8 个槽、31 个分量的着色器，槽大小 36928 字节，一批 1816 组，顶点数数组 7296 字节，槽区从 11392 字节起。4096 组的绘制分成 3 批：1816、1816、464 组。

### 线性组号与网格核对

- 线性组号还原成应用的三轴组号：`x = lin mod gx`、`y = (lin ÷ gx) mod gy`、`z = lin ÷ (gx × gy)`，`lin = 起始组号 + 派发的工作组号.x`。按次序除，避免 `gx × gy` 在 32 位溢出。
- `panvk_mesh_check_grid` 的判定次序：任一维为 0 → `NOOP`（没有工作组，绘制仍然录制但不派发主段）；任一维超过 65535 → `BAD_DIM`；三轴之积超过 2^22（按 64 位乘）→ `BAD_TOTAL`；其余 `OK`。原因：65535 与 2^22 是 `maxMeshWorkGroupCount` 与 `maxMeshWorkGroupTotalCount` 的上限 [参考: ext-src\vulkan-docs\chapters\limits.adoc:2411-2425、7199-7200]。
- 同一个规则另有一份纯计算 `panvk_mesh_emit_count` 与一份 NIR 生成 `panvk_nir_mesh_emit_count`：前者给 CPU 算直接绘制的组数，后者给任务主段算 `EmitMeshTasksEXT` 派生的组数，准备内核也用它。三处的判定逐项相同，单测逐值对照。
- 每种结果有一句英文原因串，供日志写出。

### 多组派发的组号与寻址

应用派发 `(gx, gy, gz)` 个组时，主段每批按一维派发 `(B_n, 1, 1)` 个组，`B_n` 是第 n 批的组数。同一个组在几处用不同的号：

| 用处 | 取值 | 理由 |
|---|---|---|
| 槽地址 | heap 起点 + `slots_off` + 批内组号 `d` × `slot_B`（`d` 是这一批里的组号，从 0 起） | 每批从槽区起点复用，槽按批内号排 |
| 顶点数数组项 | 第 `d` 项，写本组压缩后的顶点数 | 光栅段按累计值把顶点号还原成批内组号 |
| `gl_WorkGroupID` | 无任务段：线性号 `lin = mesh_first + d` 按 `grid` 还原成三维；有任务段：`lin` 先在任务记录的累计组数上二分查找，组号取命中记录的 `x`、`y` 还原 | 规范规定它是这个组在整个派发里的三维组号 [参考: ext-src\khronos-mesh-ext\GLSL_EXT_mesh_shader.txt:745-747] |
| `gl_NumWorkGroups` | 无任务段：控制块的 `grid`；有任务段：命中记录的 `x`、`y`、`z` | 规范规定它是整个派发每一维的组数 [参考: ext-src\khronos-mesh-ext\GLSL_EXT_mesh_shader.txt:737-740] |

全局调用号按还原后的 `gl_WorkGroupID` 计算：`gl_WorkGroupID × gl_WorkGroupSize + gl_LocalInvocationID` [参考: ext-src\khronos-mesh-ext\GLSL_EXT_mesh_shader.txt:754-759]。

取值示例：`vkgeom` 的 `mesh-grid` 派发 `(4, 2, 3)`，布局为每组 4 顶点、2 个三角，槽 192 字节。24 组放进一批 `(0, 24)`，光栅段画 144 个顶点。批内第 23 组的槽是槽区起点之后 `[4416, 4608)` 字节，它的应用组号是 `(3, 1, 2)`；`gl_NumWorkGroups` 对全部 24 组都是 `(4, 2, 3)`。离线单测把派发组号与本地调用号代成常数后逐组核对这几处，见 [testing.md](testing.md)。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每组一个槽，顶点区在前、图元区在后 | 与 llvmpipe 的读法一致，光栅段的地址算式只需组号、图元号与角 | 顶点与图元交错按图元排 | llvmpipe 的 `lp_mesh_call_draw` |
| 槽号按掩码位数定址 | 与 RADV 的写内存做法一致，槽内不需要保存槽号 | 在槽里写槽号再查表 | RADV 的 `ms_out_mode_scratch_ring` |
| 索引与剔除位同放 16 字节 | 三角索引用 3 个字，第 4 个字放剔除位不增加图元步长 | 剔除位另占一个 16 字节的槽 | 本包自定 |
| 槽大小按 64 字节取整 | 组与组首尾相接，起点对齐缓存行 | 按 16 字节取整 | 本包自定 |
| 槽区之前放每组 4 字节的顶点数数组 | 光栅段要按组读取本组压缩后的顶点数；数组与槽在同一块 heap 里，前缀和就地改它 | 顶点数另放一块缓冲 | 本包自定 |
| 槽从网格区起点排起，不用 `bottom` | 网格的输出量随组数增长，整块 heap 按批复用 | 与几何链一起用 `bottom` 分块 | 几何链的 heap 用法 |

## VK-GTS-MESH-CTRL 控制块与批计划

### 控制区与 heap 划分

每条 GPU 队列的 heap 是 64 MiB。heap 起点 4096 字节是控制区，放网格控制块 `struct panvk_mesh_ctrl`；控制区里另按 256 字节对齐预留了两份 `struct poly_geometry_params` 的位置。控制块只有一百多字节，其余留作余量。这些常数、偏移与断言都在 `panvk_mesh_plan.h` 里定下。两份前缀和参数实际放在命令缓冲内存里（见下文），预留的两处偏移没有使用者。

无任务段时，网格区从 4096 起：先是每组 4 字节的顶点数数组（按 64 字节取整），再是 B 个输出槽。B 取满足 `4096 + align(4 × B, 64) + B × slot_B ≤ 64 MiB` 的最大值，不超过 65535。

有任务段时，控制区之后是任务区：每个任务工作组一条记录，步长 = 16 + align(payload 字节数, 16)；记录头 16 字节是派生的网格网格 `x`、`y`、`z` 与组数（前缀和之后第 3 字改为累计值），其后是 payload。一批的任务组数 `T = min(1023, 16 MiB ÷ 步长)`；网格区从 `4096 + align(T × 步长, 64)` 起，B 同上。

`T` 的上限 1023 的理由：每个任务组派生的组数不超过 2^22（规范），1023 × 2^22 < 2^32，任务批内的累计值与 `mesh_total` 不会在 32 位溢出；payload 取上限 16384 字节时 16 MiB ÷ 16400 恰为 1023。

取值示例（用例 A 的 192 字节槽）：

| payload 字节数 | 记录步长 | T | 网格区起点 | 一批的网格组数 B |
|---|---|---|---|---|
| 无任务段 | 0 | 0 | 4096 | 65535 |
| 0 | 16 | 1023 | 20480 | 65535 |
| 4 | 32 | 1023 | 36864 | 65535 |
| 100 | 128 | 1023 | 135040 | 65535 |
| 16384 | 16400 | 1023 | 16781312 | 65535 |

用 36928 字节槽的用例，无任务段时 B 为 1816；payload 4 字节时网格区起点同样为 36864，B 仍为 1816。

### 控制块字段

`struct panvk_mesh_ctrl` 的字段除三个查询地址是 64 位之外都是 32 位。命令流在每批之前写当前批的字段，写完 `cs_flush_stores` 并等写完成；作业用 `load_global(heap 起点 + offsetof)` 读。

| 组 | 字段 | 谁写 | 含义 |
|---|---|---|---|
| 本次绘制 | `grid[3]` | 命令流 | 派发的三轴组数：有任务段时是任务网格，否则是网格网格 |
| | `total` | 命令流（直接绘制）或准备内核 | 组数规则计算出的三轴之积，0 表示不派发 |
| | `draw_id` | 命令流 | 绘制号，即 `gl_DrawID`；间接绘制每轮写轮号 |
| | `view_index` | 命令流 | 视图号，即 `gl_ViewIndex`；多视图每遍写这一位 |
| heap 划分 | `task_off`、`task_stride`、`task_batch` | 命令流（录制时一次） | 任务区起点、记录步长、一批的任务组数 `T`；无任务段时前两项为 0 |
| | `vcount_off`、`slots_off`、`slot_B`、`mesh_batch` | 命令流（录制时一次） | 顶点数数组起点、槽区起点、槽大小、一批的网格组数 `B` |
| 当前批 | `task_first`、`task_groups` | 命令流（每任务批） | 本任务批的起始任务线性组号与组数 |
| | `mesh_first`、`mesh_groups` | 命令流（每网格批） | 本网格批的起始网格线性组号与组数 |
| 准备内核 | `mode` | 命令流 | `PANVK_MESH_SETUP_DRAW` 或 `PANVK_MESH_SETUP_AFTER_TASK` |
| | `plan_B` | 命令流 | 准备内核按哪一批的组数算批计划，`T` 或 `B` |
| | `plan_n`、`plan_last` | 准备内核 | 批数与末批组数 |
| GPU 写的计数 | `mesh_total` | 任务主段 | 本任务批派生的网格组数之和 |
| | `rast_vertices` | 网格主段 | 本网格批压缩后的顶点数 |
| 查询地址 | `task_inv_addr`、`mesh_inv_addr`、`mesh_prims_addr` | 命令流 | 任务调用数、网格调用数与网格图元生成查询的地址，0 表示不计 |

主段、光栅段、任务主段与准备内核都只从控制块读这些值，sysval 只留 `heap_cell`。理由：间接绘制与任务段的批参数只在 GPU 上知道，录制时写进推常量的做法不再适用；控制块让直接绘制与 GPU 侧循环共用同一份着色器。代价：每个参数多一次全局内存读（每个工作组一次，读后放寄存器）。

### 前缀和参数的位置

两份 `struct poly_geometry_params` 最终没有放在控制区。`panlib_gs_prefix_sum` 的入参是录制期的常量指针，而 heap 地址执行时才由命令流从 heap 描述单元读出，录制期指不到控制区里的那一份。命令流因此把两份参数放在命令缓冲内存里，每批填 `count_buffer`、`input_primitives` 与 `count_buffer_stride` 三项，其余字段留 0；`panvk_mesh_plan.h` 里的 `PANVK_MESH_PREFIX_VCOUNT_OFF` 与 `PANVK_MESH_PREFIX_TASK_OFF` 两处偏移没有使用者。

`panlib_gs_prefix_sum` 只读这三项，且不要求项数是工作组大小的倍数。网格一方按顶点数数组派发，`count_buffer` 指数组起点、项数是本批组数、步长 4；任务一方按记录第 3 字派发，`count_buffer` 指 `task_off + 12`、步长是记录步长。

### 批计划

批计划只有两个数：批数 `plan_n` 与末批的组数 `plan_last`。总数按一批的组数相除；总数为 0、或一批为 0 时两个都写 0。命令流的循环只做“减 1 判 0”与“末批换组数”，全程是无符号比较。

直接绘制与无任务段的网格绘制，批数在 CPU 上已知：命令流按批展开，`panvk_mesh_batch_plan` 算同一份值，不派发准备内核。间接绘制与任务批之后的网格批，总数只在 GPU 上知道：准备内核写这两个值，命令流从控制块读。

### 与参考的关系

- RADV 把每绘制的参数放在着色器参数与每队列的 ring buffer，绘制由 CPU 逐条发。本包只有一条命令流，间接绘制与任务段的批参数要到执行时才知道，因此放在 heap 起点的控制块里，由命令流在每批之前写。代价是每个参数每个工作组一次全局内存读；收益是直接绘制与 GPU 侧循环共用同一份着色器。
- RADV 的批边界由 `ms_out_mode` 与每组的 scratch ring 决定，本包的批由 heap 划分固定：槽区必须在 64 MiB 内，任务区按 16 MiB 与 1023 组封顶。
- 前缀和沿用几何链已有的 `panlib_gs_prefix_sum`，不新写内核。原因：它已编进 `mesa/pregen`，不用重出预编译产物。

## VK-GTS-MESH-MAIN 主段降低

`panvk_nir_lower_mesh_main` 把 `nir_lower_io` 之后的网格着色器降成计算着色器。判定与次序：

1. 拒绝（返回假，原因串写进日志）：最大顶点数或最大图元数为 0 或超过 256；工作组大小之积超过 128；有读自己输出的指令（`load_per_vertex_output`、`load_per_primitive_output`、`load_output`）；有 NV 网格的 `VARYING_SLOT_PRIMITIVE_COUNT` 输出；输出图元类型不是点、线、三角；任一侧输出槽超过 32 个；输出分量超过 32 位。
2. 记下每个输出槽的分量类型。同一槽出现两种类型时保留第一次的，并写一行详细档日志。
3. 两个数量：照 RADV 的 `lower_ms_set_vertex_and_primitive_count`，两个数用 `nir_read_first_invocation` 取；任一个为 0 时两个都置 0，存进共享内存里的两个 32 位字。
4. 组号：程序开头保留一条派发的工作组号（一维批内的组号），槽地址取它的 `.x`。无任务段时，应用可见的 `load_workgroup_id` 换成按 `mesh_first + 派发组号` 还原的三轴组号，`load_num_workgroups` 换成控制块的 `grid`；有任务段时，线性号先在 `[0, task_groups)` 的任务记录第 3 字（累计值）上二分查找累计值大于它的第一条记录，本地号 = 线性号 − 前一条的累计值，组号按命中记录的 `x`、`y` 还原，`load_num_workgroups` 取记录的三个数，payload 读记录里的那一份。二分查找最多 10 轮（`T ≤ 1023`）。全局调用号按还原后的组号与工作组大小重算。
5. 输出写：`store_per_vertex_output`、`store_per_primitive_output` 换成全局内存写，地址 = heap 起点 + `slots_off` + 组号 × 槽大小 + 布局偏移 + 间接偏移 × 16 + 分量 × 4。索引写进图元头的索引字，剔除位写 0 或 1。16 位的值按位零扩展成 32 位再写，布局里记下该槽为 16 位。
6. 屏障：应用的工作组屏障里带 `nir_var_shader_out` 的，模式加上 `nir_var_mem_global`，作用域至少到工作组。原因：降低之后输出数组在全局内存里，组内线程之间的写读次序要由全局内存的屏障保证。
7. 降完之后阶段改为计算，清掉输入输出信息，重新收集一次。

两段工作组的次序与清槽放在程序首尾：

- 开头：本地调用号 0 把两个共享计数字清 0，并把本组 `[0, 最大图元数)` 的剔除字写 0，接一条工作组屏障。
- 末尾（`nir_lower_returns` 之后，所有调用都到达）：接一条工作组屏障，再由本地调用号 0 把两个数量一次写进槽头，后两个字写 0；随后写本组的压缩顶点数、`rast_vertices` 与两条查询计数（见[输出压缩](#VK-GTS-MESH-CMP%20输出压缩)）。

理由与代价：

- 未调用 `SetMeshOutputsEXT` 的组必须输出 0 个图元 [参考: ext-src\vulkan-docs\chapters\VK_NV_mesh_shader\mesh.adoc:150-156]，而 heap 上的槽是上一批留下的。开头由调用号 0 清数量、末尾统一写，避免不同调用对同一份计数器的清零与设数量互相覆盖。代价：每组多两条工作组屏障与 8 字节共享内存。
- 剔除位在开头清 0 后写，原因是 heap 是每条队列一块、不复位；应用没写 `gl_CullPrimitiveEXT` 时该位按规范为 false [参考: ext-src\khronos-mesh-ext\GLSL_EXT_mesh_shader.txt:820-822]，而光栅段无条件读这一字，不清零就会读到上一次留下的 1，丢掉本应画出的图元。
- 两个计数字直接写共享内存的显式偏移（应用共享内存之后的 8 字节），不新建 NIR 共享变量。原因：降低在 `panvk_lower_nir` 之后执行，后加的共享变量不会再被降成显式地址。报出的 `maxMeshSharedMemorySize` 已留出这 8 字节的余量。
- 计数字的偏移写在 `load_shared`、`store_shared` 的地址源里，`base` 为 0。原因：bifrost 后端发共享内存读写与原子时只取地址源，不读 `nir_intrinsic_base`（`bifrost_compile.c` 的 `bi_emit_load`、`bi_emit_store`），偏移写在 `base` 里的访问落到地址源给的位置，与应用的共享变量重叠。
- 保留一条派发的工作组号，不改。原因：应用的组号由它还原，而槽地址要用它作批内组号；把全局调用号直接降到“应用的组号 × 大小 + 本地号”会丢掉批内组号。
- 全局调用号只换里层，驱动预处理加过的 `base_workgroup_id × 工作组大小` 一项不动。原因：`has_cs_global_id` 为真时 PanVK 的 `nir_lower_compute_system_values` 不降这一条。

与参考的关系：RADV 把输出写进每工作组的 scratch，屏障只需工作组作用域，也不需要按固定大小的堆分批；PanVK 为放进 64 MiB 的每队列 heap 按批改成线性派发，输出在全局内存，因此多出组号还原、全局内存模式与首尾屏障。llvmpipe 在 CPU 上按组展开，没有这些约束。

## VK-GTS-MESH-TASK 任务主段

应用的任务着色器编成一个计算变体 `PANVK_TS_VARIANT_MAIN`，与网格主段一样按一维派发。payload 全部放在 heap 的任务记录里：`nir_lower_task_shader` 的三个选项都取 0、`false`，payload 的读、写与原子操作都换成全局内存访问，地址 = heap 起点 + `task_off` + 批内任务组号 × `task_stride` + 16 + 偏移。

理由：放进共享内存时 `nir_lower_task_shader` 按 16 字节对齐接在应用的共享内存之后，应用用满规范允许的 32768 字节时会超过硬件的 32768 字节；全局内存的 32 位原子与 8、16 位读写硬件都支持。与 RADV 的不同：RADV 把 payload 的原子放进共享内存，是因为它的 payload 环在别的队列上，本包只有一条命令流。

`launch_mesh_workgroups(x, y, z)`（`EmitMeshTasksEXT`）的降低，次序照 RADV [参考: ext-src\mesa-main\src\amd\common\nir\ac_nir_lower_taskmesh_io_to_mem.c:337-343]：

1. 工作组屏障，模式含全局内存（payload 写完）；
2. 0 号调用按组数规则算组数 `n`：任一维为 0、任一维超过 65535 或之积（按 64 位乘）超过 2^22 时为 0，否则为之积；`n` 为 0 时 `x, y, z` 也写 0；写记录的第 0～2 字与第 3 字，并把 `n` 原子加到控制块的 `mesh_total`；
3. 0 号调用在 `task_inv_addr` 不为 0 时把工作组的调用数原子加到该地址（64 位）；
4. 返回（`nir_lower_task_shader` 已删去其后的代码，`EmitMeshTasksEXT` 之后的代码不执行）。

任务工作组号：线性号 = `task_first` + 派发的工作组号 `.x`，按控制块的 `grid` 还原成 `(x, y, z)`（与第一阶段的 `app_workgroup_id` 同一算式）；`load_num_workgroups` 取 `grid`；`gl_DrawID`、`gl_ViewIndex` 取控制块的字段。payload 的地址用还原前的批内组号。

拒绝（写原因、返回失败）：payload 超过 16384 字节；工作组调用数超过 128；有读写输出变量的指令。三项都在 payload 显式化之后判，因为变量形式的 payload 大小在显式化前为 0。

记录头 16 字节是派生的 `x`、`y`、`z` 与组数。任务批之后命令流对第 3 字派发 `panlib_gs_prefix_sum`，它就地变成包含本组的累计值；网格主段按它二分查找；`mesh_total` 是同一批记录的组数之和，准备内核按它算网格的批计划。组数上限 1023 保证累计值在 32 位内。

降低之前先 `nir_opt_dce` 并删掉 `nir_var_mem_task_payload` 变量，否则对已降过的 NIR 再显式化会把 16388 字节算成 32772。插入屏障与 if 块之后要 `nir_metadata_invalidate`。

## VK-GTS-MESH-CMP 输出压缩

第一阶段按最大图元数占位：光栅段画“组数 × 最大图元数 × 每图元顶点数”个顶点，超出图元数与被剔除的图元由位置放到裁剪空间之外。开发板实测 `mesh-batch` 一项的 `submit+wait` 在两个架构上为 68.578 ms 与 66.236 ms，超过第一阶段定的 50 ms 门槛，因此压缩输出。

做法：

1. 网格主段的末尾，本地调用号 0 在槽头之后把本组的顶点数 `np × k` 写进顶点数数组的第 `d` 项（`d` 是批内组号，`nv` 或 `np` 为 0 时写 0，`k` 是每图元顶点数），并把同一个值原子加到控制块的 `rast_vertices`。
2. 命令流对顶点数数组派发 `panlib_gs_prefix_sum`（`count_buffer` = 数组起点，`input_primitives` = 本批组数，`count_buffer_stride` = 4，网格 x = 1），数组就地变成包含本组的累计值。
3. 命令流把控制块的 `rast_vertices` 抄进命令缓冲内存的一个字，光栅段的绘制入口从那里装 IDVS 的顶点数寄存器。
4. 光栅段的顶点号 `v`：在 `[0, mesh_groups)` 的顶点数数组上二分查找累计值大于 `v` 的第一组 `g`（最多 16 轮），本地号 = `v` − 前一组的累计值，图元 `p` = 本地号 ÷ `k`、角 `c` = 本地号 mod `k`；槽地址 = heap 起点 + `slots_off` + `g × slot_B`。

被剔除的图元不压掉。理由：剔除位是逐图元的，压掉要再加一次按图元的前缀和；剔除的图元在光栅段只多几个顶点。

次序：前缀和按批内组号从小到大、组内按图元号从小到大排列，低号任务组派生的网格组先于高号任务组，D3D 要求的组间与组内次序都保持 [参考: ext-src\DirectX-Specs\d3d\MeshShader.md:321-322、329-342]。

与参考的关系：llvmpipe 在 CPU 上把每图元的索引展开成不带索引的顶点列表，并按剔除位丢弃图元（`draw_mesh_prim.c`）；本模块在 GPU 上做同一件事，用顶点数数组与前缀和代替 CPU 展开。RADV 由网格段直接写间接绘制参数，把压缩后的顶点数放进绘制包；Mali 的 IDVS 顶点数由命令流写寄存器，因此命令流把 `rast_vertices` 抄进绘制参数。代价：每批多一次前缀和派发，每个光栅段顶点最多 16 轮二分。

## VK-GTS-MESH-RAST 光栅段

`panvk_nir_build_mesh_rast` 用 `nir_builder` 生成一个顶点着色器，名字 `mesh-rast`。生成后不做驱动的预处理；编译前由调用方对它执行 `pan_preprocess_nir`，与几何着色器的 rast 段相同。

### 按顶点号取值

1. 从 `PANVK_MESH_SYSVAL_HEAP_CELL` 读 heap 描述单元，再按 `struct poly_heap` 的 `base` 字段读 heap 本体起点。
2. 在顶点数数组上二分查找，还原组、图元与角（见[输出压缩](#VK-GTS-MESH-CMP%20输出压缩)）。除数用 `nir_udiv`、`nir_umod` 配常数源，不用 `nir_udiv_imm`、`nir_umod_imm`。原因：后两个会把 2 的幂的除数折成移位与掩码，单测看不到 `P × k` 与 `k` 的立即数；生成的算术与折过的相同。
3. 读槽头的顶点数 `nv` 与图元数 `np`。
4. 有效 = `p < min(np, P)` 且 `nv > 0` 且剔除位为 0。
5. 本角的顶点下标 = `min(索引[c], 最大顶点数 − 1)`。越界的索引在规范里是未定义行为 [参考: ext-src\vulkan-docs\chapters\interfaces.adoc:4510-4513、4551-4554、4591-4595]，钳到槽内，避免读到别的组。
6. 每顶点槽从钳制后的顶点读，每图元槽从图元 `p` 读，按布局记下的类型与位宽写 `store_output`：`num_slots` 为 1，`base` 按槽号次序排，`src_type` 为记下的类型。16 位的槽读 32 位后取低 16 位。

### 无效图元与标量槽

- 位置无效时写 `(2, 2, 2, 1)`，点大小无效时写 1.0；其余槽仍然从槽内地址读。理由：三个角都在 `x > w` 一侧，图元整个落在裁剪体之外，点、线、三角都不产生片元，与深度裁剪开关无关；用 NaN 或 `w = 0` 时各硬件的结果未定义。
- `gl_PrimitiveID`、`gl_Layer`、`gl_ViewportIndex`、`gl_PointSize` 只写 `.x`。原因：硬件只读第一个分量，与 PanVK 的 `panvk_nir_fixup_rast_outputs` 对层号、视口号、图元号的处理一致。
- 每图元输出作为平面（flat）varying 写到图元的每个角，三个角的值相同，与 provoking vertex 的选择无关；每顶点的 `flat` 输出取第一个角，D3D 与 Vulkan 缺省的 provoking vertex 都是第一个顶点 [参考: ext-src\DirectX-Specs\d3d\MeshShader.md:194-196]。
- 布局里没有位置槽时补写一个 NaN 位置，并把其余槽的 `base` 后移一位。原因：光栅段的硬件位置 FIFO 没有合法写入时 tiler 会报 `DATA_INVALID_FAULT`；现有用例不触发这一支。

与几何链的不同：几何链的光栅段输出修正由 `panvk_nir_fixup_rast_outputs` 做；网格的光栅段在自己的生成函数里按布局的槽次序写 `base` 与 `num_slots`。原因：网格的槽集合与掩码来自布局，且要按记下的分量类型与 16 位位写，无法直接套用只认几何输出集合的修正。

## VK-GTS-MESH-SETUP 准备内核

驱动用 `nir_builder` 生成一个计算着色器（工作组 1×1×1，只有一个调用），设备第一次用到时编译并缓存在设备上，照直通几何着色器。两种模式由控制块的 `mode` 字决定：

- `PANVK_MESH_SETUP_DRAW`：读 `grid`，按组数规则（`panvk_nir_mesh_emit_count`；任务网格与网格网格用同一规则，任务网格的上限取 `maxTaskWorkGroupCount` 与 `maxTaskWorkGroupTotalCount`，数值相同）写 `total`，再按 `plan_B`（命令流写进的一批大小，`T` 或 `B`）写 `plan_n = ceil(total ÷ plan_B)` 与 `plan_last = total − (plan_n − 1) × plan_B`（`total` 为 0 时两个都写 0）。
- `PANVK_MESH_SETUP_AFTER_TASK`：读 `mesh_total`，按 `B` 写批计划。

理由：命令流没有乘法与除法。批计划用“批数与末批组数”两个值，命令流的循环只做“减 1 判 0”与“末批换组数”，全程是无符号比较。直接绘制的本次组数与批计划在 CPU 上算同一份，不派发 `DRAW` 模式的内核；间接绘制与任务批之后的批计划只在 GPU 上知道。

内核只读一个 8 字节的推常量（`heap_cell`），`fau.total_count` 与 `fau.sysval_count` 都是 1；其余参数都是控制块的字段。生成的 NIR 因此不依赖 `PAN_ARCH`，离线单测可以在主机上编；生成后不做驱动的预处理，编译前执行一次 `preprocess_nir`。

编译失败的结果也缓存，第一次失败写一行原因（设备指针与返回值），之后直接返回同一个结果。已知限制：一次瞬时失败会让这个设备的生命周期内所有网格绘制都被丢弃。理由：编译失败不随绘制变，每次绘制重编只会重复耗时与日志。

任务主段与网格主段共用主段的推常量槽（`ms.push_uniforms[PANVK_MS_VARIANT_MAIN]`）。两段都在发起前重打包、发起语句随即取走地址，因此不看脏位。任务段与网格段各建一张资源表，推描述符集按两段掩码的并集。

## VK-GTS-MESH-COMP 编译接线

`compile_shader_variants` 对 `MESA_SHADER_MESH` 与 `MESA_SHADER_TASK` 按以下次序处理：

1. 裁剪与剔除距离降成 `CLIP_DIST0/1` 与 `CULL_DIST0/1` 的 `vec4` 槽（`panvk_nir_lower_clip_cull_distance_to_vec4s`），再另写一份“在内侧”的剔除插值量到 `PANVK_CULL_INSIDE_SLOT0/1`（`panvk_nir_lower_vs_cull_distances`）。两个距离的个数记在着色器上，绘制准备填片元端判距离的个数时取它。
2. `panvk_lower_nir_io_mesh`：描述符、推送常量与共享变量，两段共用一份 `desc_info`。它与 `panvk_lower_nir_io` 只差一条：不执行 `nir_lower_indirect_derefs_to_if_else_trees`。原因：网格段对 `gl_MeshVerticesEXT[i]` 的动态下标被这一遍展开成 256 条常量下标分支，`mesh-batch` 的 NIR 从 2030 条涨到 28558 条，后端耗时 3505 ms；去掉这一遍之后 14 ms。网格输出由布局降低按显式偏移写，不需要这一遍。描述符降低在网格阶段上执行（此时 `nir->info.stage` 仍是 `MESA_SHADER_MESH`）；哑采样器与动态缓冲的下标按该阶段驱动描述符集的排法确定，不按是否为图形阶段确定（`panvk_vX_nir_lower_descriptors.c` 的 `create_copy_table`）。网格与任务阶段与计算、几何、细分同归“哑采样器在最前”一组，哑采样器为 0 号，动态缓冲从 1 号起。这与命令录制建的驱动表一致：`mesh_prepare_driver_set` 把第 0 个描述符写成哑采样器，动态缓冲从第 1 个起写；归到顶点一组会让动态缓冲的下标与驱动表错开。
3. 应用没写视口号而固定槽要求时补写视口号 0（`panvk_nir_init_mesh_viewport_index`）。写成每图元输出，落在全部可能图元上，由调用号 0 写、末尾屏障保证可见。原因：网格没有“发射顶点”的指令，一个组会输出哪些图元到末尾才知道；原函数只认顶点、细分与几何，且写逐顶点输出，网格不能照用。
4. `panvk_lower_nir_io`：输出写在 I/O 降低之后才是 `store_per_vertex_output` / `store_per_primitive_output` 的形状。输出不重排 location，布局的槽号就是 `gl_varying_slot` 的号。
5. 网格段按有无任务段编两种，由编译时的 `VK_SHADER_CREATE_NO_TASK_SHADER_BIT_EXT` 决定：运行时在管线没有任务段时给网格段加这一位，着色器对象由应用给出。有任务段的一版从任务记录还原组号并读 payload，没有的一版按控制块的 `grid` 还原、payload 读成 0。`panvk_nir_lower_mesh_main` 失败时按返回的原因写一行错误档日志（着色器名、原因），返回 `VK_ERROR_UNKNOWN`。
6. 任务段在 `panvk_lower_nir_io_mesh` 之后走 `panvk_nir_lower_task_main`：payload 显式化、组号还原、`EmitMeshTasksEXT` 降低，得到 payload 字节数。随后把代计算状态的 sysval 常数换成图形 sysval，再编计算变体。任务段不能声明网格的输出布局。
7. 降低新生成的基础工作组号与工作组大小两条读取，在编译之前代成常数：基础工作组号为 0，工作组大小为应用的值。原因：图形 sysval 结构里没有这两项。常数插在被替换的读取之前：`nir_shader_intrinsics_pass` 不替回调设插入点，回调自己设。
8. 编主段（计算）、准备内核与光栅段。光栅段执行 `pan_preprocess_nir` 后编顶点，经 IDVS 拆分。各段的 `is_mesh` 与 `own_bin` 都为真，`desc_info` 相同。

### 测试着色器的目标环境

`src\panfrost\vulkan\tests\mesh_shaders\` 的网格 GLSL 用 `glslc --target-env=vulkan1.2` 编成 `.spv`，命令写在各文件头。原因：`mesa\tests\vkgeom\vkgeom.c` 建实例时的 API 版本取 `inst_api`，最高为 Vulkan 1.2；`vulkan1.3` 目标编出的 SPIR-V 1.6 在 Vulkan 1.2 实例下触发两条校验错误。限制：这些着色器不使用 Vulkan 1.3 起才有的 SPIR-V 能力。

### 变体与序列化

- `enum panvk_ms_variant`：`PANVK_MS_VARIANT_RAST`（0）、`PANVK_MS_VARIANT_MAIN`（1）、`PANVK_MS_VARIANTS`；变体名为 `Rasterization` 与 `Main`；`panvk_shader_num_variants` 对网格返回 2，对任务返回 1（`PANVK_TS_VARIANT_MAIN`）。
- `struct panvk_shader` 记 `struct panvk_mesh_layout mesh_layout`、`mesh_has_task` 与 `task_payload_B`。
- 序列化在阶段号与编译环境之后写整个布局结构，连同片元端的裁剪与剔除距离个数；网格段另写一个字节的 `mesh_has_task`，任务段写 4 个字节的 `task_payload_B`。反序列化读回后校验 `slot_B` 不为 0，为 0 表示这段二进制里的布局无效（非网格着色器或写入被截断），拒绝并写原因。
- 着色器二进制的格式版本递增到 12。原因：布局、两个距离个数、`mesh_has_task` 与 `task_payload_B` 进入了二进制，旧版本按新结构解释会读错字段；图形 sysval 的 `mesh` 一组同时收窄为只剩 `heap_cell`，系统值的 FAU 位图随之变小。

### 图形 sysval 与推常量

`struct panvk_graphics_sysvals` 的 `mesh` 一组只剩 `heap_cell`（64 位，本队列 heap 描述单元的 GPU 地址）。本次绘制与当前批的其余参数都在 heap 起点的控制块里。

任务主段与网格主段是计算变体，光栅段是顶点变体，推常量都按图形 sysval 打包，不按 `info.stage` 选状态。`panvk_shader_variant_uses_gfx_sysvals()` 把任务段与网格段同等对待；命令录制与 `istat_patch_push_uniforms` 用同一判据。任务主段与网格主段共用主段推常量槽，每次发起前重打包（见[准备内核](#VK-GTS-MESH-SETUP%20准备内核)）。

主段、任务主段、准备内核与光栅段的生成函数都收一个回调 `panvk_mesh_sysval_loader`，不直接引用每架构编译的 `panvk_graphics_sysvals`。原因：各降低文件不依赖每架构编译的结构，离线单测可以在主机上单独链接（策略与机制分离）。

### 片元着色器的每图元输入

`load_per_primitive_input` 换成同 base、同分量、同 `io_semantics` 的 `load_input`，该输入按平面插值处理。理由：光栅段把每图元输出写成平面 varying，一个图元的各个角上的值相同，按普通输入读到的值与规范要求的每图元输入相同。没有这种指令的片元着色器一条不改，因此不含网格着色器的着色器编出的二进制逐字不变。

### 与参考的关系

- RADV 与 ANV 的网格降低把布局放在各自的每架构着色器结构里，随编译结果一起留在内存；本模块的布局与任务记录的形状随二进制保存。原因：着色器缓存命中时，驱动从二进制反序列化出一份新的着色器结构；命令录制要靠布局与 `task_payload_B` 计算批的组数与记录步长，绘制准备要靠两个距离个数，不写进二进制时缓存命中后的副本没有它们。
- 布局与槽号不重排，直接用 `gl_varying_slot`。原因：`nir_lower_io_vars_to_temporaries` 对网格是空操作，不需要数组拆分；重排只会让片元端多一层对应关系。
- v10 的 `link_shaders` 是空操作，varying 按 location 取偏移，两段不需要对齐 `base`。因此网格的光栅段不需要像低架构那样另建链接表。
- 片元按普通输入读每图元值，而不是在硬件上生成“每图元”插值：Mali 的 IDVS 没有这个概念，光栅段写出平面 varying 后两者的值相同。
- 任务段的 NIR 形状照 RADV：`spirv_to_nir` 之后 payload 是 `nir_var_mem_task_payload` 变量，`EmitMeshTasksEXT` 是 `launch_mesh_workgroups_with_payload_deref`；经 `nir_lower_vars_to_explicit_types` 与 `nir_lower_explicit_io` 之后是 `load_task_payload`、`store_task_payload`、`task_payload_atomic(_swap)` 与 `launch_mesh_workgroups(x, y, z)`。RADV 的调用次序见 [参考: ext-src\mesa-main\src\amd\common\nir\ac_nir_lower_taskmesh_io_to_mem.c:337-343]；不同之处见[任务主段](#VK-GTS-MESH-TASK%20任务主段)。

## VK-GTS-MESH-CMD 命令录制与绘制准备

### 绑定

`panvk_cmd_bind_shader` 的网格分支置网格着色器的指针与 `MS` 脏位，并把顶点、外壳、域、几何四段视为未绑（规范不允许网格与它们同时绑）。任务阶段的分支另存任务着色器的指针。网格着色器绑定时，硬件顶点阶段取光栅段。

元操作（`vk_meta`）期间的网格与任务着色器一律视为未绑：`get_ms`、`get_task` 遇到 `vk_meta` 返回 NULL，绑定处也跳过这两个阶段。原因：元操作内部的图形管线没有网格阶段，这样应用的指针在整个元操作期间不被改动，结束时无需恢复。

### 三条绘制命令的判定次序

`vkCmdDrawMeshTasksEXT` 与两条间接命令共用 `mesh_draw_common` 的判定：

1. 没有绑网格着色器：写一行原因（命令缓冲、命令名、三个组数），丢弃。
2. 绑定的任务段与网格段的形状不一致（网格段的 `mesh_has_task` 与有没有任务段不同）：写一行原因，丢弃。两份记录格式对不上。
3. 直接绘制再判 `panvk_mesh_check_grid`：`NOOP` 什么都不发；`BAD_DIM`、`BAD_TOTAL` 写一行原因（三个组数、总数与原因串），丢弃。间接绘制的组数在 GPU 上才读到，由准备内核算成 0 时不进任何批。
4. heap 第一次使用时初始化（与几何链同一函数 `cmd_init_poly_heap`），取本命令缓冲的 heap 描述单元。
5. 主段的二进制与输出槽布局、任务段的二进制与记录步长、heap 划分、命令缓冲内存。任一项不成立时写原因并丢弃。

同一原因每个命令缓冲只写第一次。原因：一次上板只得到一份日志，同一原因重复写会占满日志、掩盖其它原因；对象、字段与取值在第一次已写全。

### 一次绘制的次序

1. 写控制块：划分字段、`grid`、`total`（直接绘制）、`draw_id` 为 0、`view_index`、三个查询地址；`cs_flush_stores`。写之前先等上一次用到 heap 的绘制读完它。
2. 间接绘制：从间接缓冲（游标）把 3 个字拷进 `grid`，写 `draw_id`，写准备内核的模式 `DRAW` 与 `plan_B`，派发准备内核，屏障。直接绘制在 CPU 上算 `total` 与批计划，不派发准备内核。
3. 无任务段：网格批循环以 `total` 为总数；批数在 CPU 上已知时按批展开，否则用 GPU 侧循环。
4. 有任务段：任务批循环；每一批：写 `task_first`、`task_groups`，`mesh_total` 清 0 → 等全部 iter 槽 → 任务主段 `RUN_COMPUTE`（网格 `task_groups`）→ 屏障 → 任务记录第 3 字的前缀和 → 屏障 → 准备内核（`AFTER_TASK`，`plan_B = B`）→ 屏障 → 网格批循环（GPU 侧批计划）。
5. 网格批的每一批：等全部 iter 槽 → 写 `mesh_first`、`mesh_groups`，`rast_vertices` 清 0 → 主段 `RUN_COMPUTE` → 屏障 → 顶点数数组的前缀和 → 屏障 → 光栅段 IDVS（顶点数取控制块的 `rast_vertices`）→ 置 `gs_compute_unsynced`。

主段的描述符、驱动集与资源表在第一批之前建一次（`MS` 或 `DESC_STATE` 脏时重建）。有任务段时任务段与网格段各建一张 `res_table`，推描述符集按两段掩码的并集。两段的 `RUN_COMPUTE` 与 `RUN_IDVS` 都套几何链已用的谓词包装（`csf/panvk_cond_render.h`）。

推常量每批重打包，不看脏位。原因：`mesh_first` 与 `mesh_groups` 每批都变，按脏位跳过时第二批会沿用第一批的值。两段的推常量地址按变体分开存：主段在每批派发之前写，光栅段在绘制准备里写。

### 光栅段的绘制准备

光栅段的绘制经 `panvk_cmd_draw` 发，带“网格光栅段”标志。原因：这个入口负责条件渲染的谓词包装与按视图拆分；把标志交给它，与普通绘制共用同一条路径。几何链的光栅段由应用的绘制入口在计算之后发；网格的光栅段是一次驱动发起的绘制，经单独的包装 `cmd_draw_mesh_rast` 交给 `panvk_cmd_draw`。原因：`panvk_cmd_draw` 是文件内部的函数，且它的“没有顶点着色器就跳过”、多边形模式与直通几何着色器的选路都只适用于应用绘制；包装只填绘制参数与网格标志，不动这些判据。

| 项 | 取值 | 理由 |
|---|---|---|
| 硬件顶点变体 | 网格光栅段（`PANVK_MS_VARIANT_RAST`） | 网格没有应用的顶点着色器；`TILER_FLAGS`、点线判定、varying 大小都按这一段判 |
| 输出拓扑 | 网格的输出拓扑（点列、线列、三角列） | 画的是光栅段输出的图元，与应用设的输入拓扑无关 |
| 图元重启 | 关 | 网格管线没有输入装配，也不取索引 |
| 顶点缓冲与属性 | 不准备 | 光栅段只按顶点号读输出槽，不读顶点属性，也不读描述符 |
| 顶点数 | 命令流把控制块的 `rast_vertices` 抄进命令缓冲内存的一个字，绘制入口从那里装 IDVS 的顶点数寄存器 | 压缩后的顶点数只有 GPU 知道 |
| 顶点阶段的 sysval | `vs.first_vertex`、`vs.base_instance` 为 0 | 绘制不带索引、只有一个实例、首个顶点为 0 |
| 推常量的脏位判定 | 公共的 `cmd_prepare_draw_sysvals` 按光栅段读的 sysval 位图判 `VS_PUSH_UNIFORMS`（`panvk_draw_vertex_sysvals.h`） | 网格管线没有顶点着色器，命令缓冲里的顶点着色器指针是空指针；按顶点着色器取位图会读空指针，录制第一批光栅段时进程访问违例。光栅段的推常量另由 `prepare_ms` 每批重打包，判定只需不读空指针，并与实际运行的那一段一致 |
| 视口数组 | 绑网格着色器时，网格着色器的两段也当作视口数组的读者查 sysval 位图（`gfx_uses_viewport_array`、`panvk_viewport_array_draw_stages`） | 网格着色器写逐图元视口号时，光栅段按视口号读视口数组。只有 1 个视口时，判定只看读者；漏算网格阶段时数组不分配，地址留 0，光栅段按 0 地址读全局内存，GPU 页错误 |
| 资源表 | 复用主段那一张（`VERTEX_SRT`） | 两段共用一份 `desc_info`；光栅段没有自己的驱动集，另建会空指针 |
| 每批绘制之前 | `cmd_gs_compute_reset_idvs` | 主段的计算作业与统计内核写过 IDVS 的 0～39 号暂存寄存器，不置脏会沿用旧状态 |

### 间接绘制与调试记录

- `vkCmdDrawMeshTasksIndirectEXT` 与 `vkCmdDrawMeshTasksIndirectCountEXT` 照 `panvk_cmd_draw_indirect` 的外层循环录制；细节见[GPU 侧批循环与间接绘制](#VK-GTS-MESH-LOOP%20GPU%20侧批循环与间接绘制)。缓冲地址为 0 时写一行原因（命令名、缓冲、绘制数或最大绘制数、步长）后丢弃。
- 调试档（`#ifndef NDEBUG`）读环境变量 `PANVK_MESH_TRACE`，值为 `1` 时每批写一行，只写 CPU 知道的三项：网格批写批号、起始组号与组数；任务批写批号、起始任务组号与任务组数。GPU 侧展开的批不写：CPU 不知道它的起点与组数。发布档不读这个变量。

### 统计口径

`update_ia_stats_query` 对网格光栅段的绘制：

- 不按绘制参数累加输入装配的顶点数、图元数与顶点调用数。
- 裁剪两项按光栅段执行的顶点数与网格的输出拓扑计数，传给内核的顶点数是上界：每批按“本批组数 × 每图元顶点数 × 最大图元数”换算，GPU 侧批按 `B` 换算，末批与剔除的图元都多算；多视图重放时按视图数累加。
- 片元调用仍按硬件计数。

原因：光栅段的顶点号是驱动按输出槽编出来的位置，前两项与顶点调用不是应用的输入；裁剪两项按硬件实际处理的顶点数计，但驱动只知道上界。任务调用、网格调用与网格图元生成三项由主段的原子加写，口径在[查询与多视图](#VK-GTS-MESH-QUERY%20查询与多视图)与[管线统计的设计](../pipeline-stats/design.md)里。

### 阶段掩码、元操作、描述符与推送常量

- `panvk_vertex_tiler_stages` 加 `VK_PIPELINE_STAGE_2_MESH_SHADER_BIT_EXT` 与 `VK_PIPELINE_STAGE_2_TASK_SHADER_BIT_EXT`。原因：这些阶段都在顶点/分块子队列上执行，屏障的阶段掩码要覆盖它们。
- 元操作不另存网格绑定：`vk_meta` 为真时网格视为未绑（见“绑定”），结束后把描述符状态置脏。行为与保存再恢复相同。
- 描述符状态与推送常量按阶段遍历的地方认网格与任务阶段。原因：`VK_SHADER_STAGE_ALL_GRAPHICS` 是五个图形阶段位的合成，不含网格与任务；遗漏时应用的推送常量与描述符收不到更新。
- 推送常量的封包在计算分支与脏位判断之前加 `is_mesh` / `is_task` 分支，按变体写 `ms.push_uniforms`。原因：主段的 `info.stage` 是计算、光栅段是顶点，按 `info.stage` 会落到别的槽；两段每批或每绘制重打包，不能按脏位跳过。
- 片元端的裁剪与剔除距离个数由 `get_clip_cull_count_shader` 取，绑网格时返回网格着色器的两个个数。原因：片元距离判断的个数来自最后一个光栅化前的阶段；不认网格时取到空指针、个数为 0，整段距离判断被跳过。

## VK-GTS-MESH-LOOP GPU 侧批循环与间接绘制

### 批状态放命令缓冲内存

GPU 侧的网格批循环、任务批循环与间接绘制的状态都放在命令缓冲内存里，不放在暂存寄存器里。原因：循环体里的各段会重写 0～15 号暂存寄存器。批体开头的屏障用 0 号存刷新编号；绘制准备往 6～9 号装 tiler heap 的四个字，把 10、12、14 号起的六对清零（`panvk_vX_cmd_draw.c` 的 `get_tiler_desc`）；光栅段的 IDVS 另用 17 号，16 号被条件渲染用作谓词值，13、14 号给谓词。没有一个寄存器能跨一次循环体存活，因此跨批的值一律在循环体之后从内存重装。

### 三层循环的寄存器

| 循环 | 状态 | 寄存器 | 说明 |
|---|---|---|---|
| 间接绘制外层 | 剩余绘制数、游标、轮号 | r6 计数、r2/r3 游标、r7 轮号、r10 `maxDrawCount` | 每轮把 3 个组数拷进控制块的 `grid`，写 `draw_id`，派发 `DRAW` 模式的准备内核，再进任务批或网格批循环 |
| 任务批 | 剩余批次数、起始任务组号、本批组数 | r2 计数、r4 起始、r5 组数、r12 派发网格槽 | 每轮减 1，减后为 0 的一批取 `plan_last`，其余取 `T`；状态槽在批体之后从内存重装 |
| 网格批 | 剩余批次数、起始网格组号、本批组数 | r2 计数、r4 起始、r5 组数、r12 派发网格槽 | 同上，一批的组数取 `B` 与 `plan_last` |

### 网格批循环

准备内核按 `B` 写了 `plan_n` 与 `plan_last`。循环从控制块装 `plan_n` 作计数，每轮先减 1 并写回；减 1 后为 0 的这一批是末批，组数取 `plan_last`，其余批取 `B`。本批的起始组号每轮加 `B`：批体之后从内存重装，加 `B` 再写回，不依赖批前装在寄存器里的值。`plan_n` 为 0（本任务批没有派生网格组）时一次都不进。

主段的派发网格从命令缓冲内存的 3 字槽取：x 是本批的组数，y、z 是 1。这个槽在每次绘制开头初始化，之后每轮只改 x。

统计的顶点数按 `B` 换算：本批的组数只有 GPU 知道，末批可以少于 `B`，末批的统计值因此是上界。

### 任务批循环

间接绘制的任务组数只有 GPU 知道，准备内核按 `T` 写了本次绘制的批计划。循环的计数与起始组号处理与网格批相同，组数取 `T` 与 `plan_last`，起始任务组号每轮加 `T`（末批可以少于 `T`，起始号仍按整批推进）。

每个任务批之后依次：任务主段 → 屏障 → 任务记录第 3 字的前缀和 → 屏障 → 准备内核 `AFTER_TASK` → 屏障 → 网格批循环。任务段的描述符表在这一批开头重建，网格段的表在网格批之前重建；任务段的表到那时不再被读。

### 间接绘制

两条间接命令照 `panvk_cmd_draw_indirect_body`：

- 绘制数取 `drawCount`，带计数缓冲时取 `min(计数, maxDrawCount)`（`cs_umin32`）。`drawCount` 或 `maxDrawCount` 为 0 时入口直接返回。
- 游标、剩余绘制数与轮号在执行期写：游标取间接缓冲的起点，轮号从 0 起。同一命令缓冲可以提交多次，内存里留的是上一次提交推进后的值，不能沿用。
- 每轮把间接缓冲里的 3 个组数拷进控制块的 `grid`，写 `draw_id`；写准备内核的模式 `DRAW` 与 `plan_B`（有任务段取 `T`，否则取 `B`），派发准备内核并屏障，之后进任务批或网格批循环。
- `drawCount ≤ 1` 时不推进步长（规范）；推进时游标加步长、轮号加 1、剩余绘制数减 1，三者都从内存重装再改。
- 进入循环之前先发一次顶点数为 0 的光栅段绘制（`mesh_emit_rast_state`），有任务段的直接绘制同样如此。原因：光栅段的绘制录在 `cs_while` 的循环体里，绘制准备里只在录制时发一次的命令（帧内第一次绘制建分块器上下文、只在状态置脏时写的 IDVS 寄存器）在循环一轮都不执行时同样不执行，分块器上下文没有初始化，片元作业照内存里上一次渲染留下的图元表画。上游 `panvk_cmd_draw_indirect` 同样在循环之外做绘制准备，循环里只发 `RUN_IDVS`。顶点数取自一个写 0 的字，不复用每批之前由命令流写的顶点数字：同一命令缓冲再次提交时那个字留着上一次的值。

### 与参考的关系

- `panvk_cmd_draw_indirect_body` 与 `panvk_cmd_draw_gs_indirect` 是两个范例：计数寄存器初值来自间接缓冲或计数缓冲，`cs_while` 每轮从间接缓冲装参数、发作业、推进游标与计数。本包的循环与它们同形，多出的两层是任务批与网格批。
- 状态放内存而不放寄存器，是渲染通道里的绘制准备会清空 0～15 号寄存器所决定的；几何链的间接循环因此也只把计数放 16 号。本包的三层循环嵌套在同一条命令流里，没有空闲寄存器可用。

## VK-GTS-MESH-QUERY 查询与多视图

### 管线统计的任务与网格调用数

查询池支持位扩到 `0x1fff`：位 11 是任务调用数、位 12 是网格调用数，次序与 `VkQueryPipelineStatisticFlagBits` 一致；位 13（簇剔除）不实现，请求它的池子创建失败。结果仍按启用的位压缩，槽号 = 比它低的启用位数。

网格绘制开着统计查询时，命令流把两位的地址写进控制块的 `task_inv_addr` 与 `mesh_inv_addr`；没启用的位给 0，着色器按“0 表示不计”跳过。任务调用数只在有任务段时给地址（没有任务段就没有调用）。计数由着色器原子加：

- 任务主段：每个工作组加一次工作组的调用数（工作组大小之积）。
- 网格主段：每个工作组加一次调用数，另把本组声明的图元数 `np` 加到网格图元生成查询的地址（含被剔除的图元，口径照 RADV 的 `ms_prim_gen_query`）。

计数器的存放与收尾照查询池现有的做法：Begin 清零、累加；End 等全部 iter 槽，刷缓存，再置可用位。与 RADV 的不同：RADV 由着色器加到一个硬件计数寄存器，本包加到查询池的内存。

### 网格图元生成查询

`VK_QUERY_TYPE_MESH_PRIMITIVES_GENERATED_EXT` 一条查询一个 8 字节报告，可用位另占查询池的 16 字节同步对象。它用图形状态里独立的 `mesh_prims_query` 槽记报告地址，不与 `VK_QUERY_TYPE_PRIMITIVES_GENERATED_EXT` 共用：两种查询同时活动是合法用法。没有活动的查询时地址是 0，着色器按 0 判不计。

- Begin：记下报告地址，按视图数清零（多视图的其余结果没有计数写，不清会读到上一次提交留下的值）。
- 绘制：网格主段 0 号调用以 64 位原子加本组的 `np`。报告由顶点/分块子队列上的原子写，End 的收尾同样在这条流上。
- End：补一次计算屏障（等网格主段写完），多视图的其余结果清 0 并逐条置可用位，第一条置可用位。
- 多视图：每一遍绘制写同一个地址，计数按视图累加，规范允许这样取。

### 多视图

视图掩码不为 0 时，整次网格绘制（任务批、任务主段、前缀和、准备内核、网格批、主段、光栅段与间接绘制的循环）按掩码的每一位重放一次：

- 写控制块的 `view_index`；任务段与网格段的 `load_view_index` 取这一项。
- 分块器的视图掩码保持渲染通道的整个掩码，与普通多视图绘制相同，不收窄。
- 光栅段在多视图渲染里编成按视图的输出：对掩码的每一位、每个输出各写一条 `store_per_view_output`（视图号源是绝对视图号），与普通顶点着色器经 `nir_lower_multiview`（`allowed_per_view_outputs` 取全部）之后的形状相同。位置只在视图号等于控制块 `view_index` 的那一份取槽里的值，其余视图写 (2,2,2,1)，落在裁剪体之外。

理由：

- 网格段可以读视图号并按视图输出不同的图元，同一次执行只能给出一个视图的图元，必须逐视图重新执行。与 RADV 对视图掩码的每一位重复发包相同。
- 后端按“视图号 × 步长”决定每一份位置在位置 FIFO 里的位置（`bifrost_compile.c` 的 `bi_emit_store_vary`；panfrost 不设 `compact_view_index`，视图号源是绝对视图号），分块器按 `PRIMITIVE_FLAGS` 的视图掩码逐位取。只写一份位置时，视图号不为 0 的视图读到没有写过的项；因此光栅段为掩码的每一位都写一份，掩码保持不变，与上游 panvk 的顶点着色器相同。`maxMeshMultiviewViewCount` 取 `maxMultiviewViewCount`（设备为 8）：每次网格绘制逐视图重放，一次能画的视图数与普通绘制相同。

## 能力与开关

开关的判定：

- 环境变量 `RK_VK_MESH` 在建物理设备时经 `util_call_once` 读一次。缺省报告；只有取值正好是 `"0"` 时关闭，其余取值（包括 `"1"`、空字符串与带空格的写法）与未设一样打开。
- 报告的另外两个条件：设备架构为 10、几何着色器模拟打开（`RK_VK_GS` 不为 `0`）。三个条件同时成立才报告 `VK_EXT_mesh_shader`。
- 判定为真时写一行信息档日志：结论、架构、开关取值、几何着色器状态，以及随之报出的四个特性。
- 四个特性随开关报出：`meshShader`、`taskShader`、`multiviewMeshShader`、`meshShaderQueries`。`primitiveFragmentShadingRateMeshShader` 报假。
- 子组的 `supportedStages` 在为真时加 `VK_SHADER_STAGE_MESH_BIT_EXT` 与 `VK_SHADER_STAGE_TASK_BIT_EXT`。原因：任务主段与主段都是计算作业，子组操作与计算着色器相同。
- `meshAndTaskShaderDerivatives` 报真：两段都是普通计算作业，导数可用；网格输出按显式偏移写，局部调用号 0 重排后仍命中 0 号，`GlobalInvocationID` 用重排后的局部号，几处冲突点逐条核对后成立。

只在架构 10 的理由：两段与任务段复用几何链的计算派发与每队列 heap，这两套机制只在 v10 打开几何着色器模拟时存在；v12、v13 能编过但不报。要求几何着色器模拟打开的理由与此相同。

属性的取值：

| 项 | 取值 | 理由 |
|---|---|---|
| `maxTaskWorkGroupTotalCount`、`maxTaskWorkGroupInvocations` | 4194304、128 | 与网格段同一规则，任务主段是普通计算作业；Mali 的子组宽 16，128 个调用正好是 8 个子组 |
| `maxTaskWorkGroupCount`、`maxTaskWorkGroupSize` | `(65535,65535,65535)`、`(128,128,128)` | 规范的必需下限 [参考: ext-src\vulkan-docs\chapters\limits.adoc:2367-2410] |
| `maxTaskPayloadSize` | 16384 | 降低时的拒绝上限；payload 放 heap，不受共享内存限制 |
| `maxTaskSharedMemorySize`、`maxTaskPayloadAndSharedMemorySize` | 32768、32768 | 硬件共享内存的上限；payload 不在共享内存里，两项合计与共享内存相同 |
| `maxMeshWorkGroupTotalCount`、`maxMeshWorkGroupCount` | 4194304、每维 65535 | 与 `panvk_mesh_check_grid` 的拒绝上限相同 |
| `maxMeshWorkGroupInvocations`、`maxMeshWorkGroupSize` | 128、每维 128 | 主段是普通计算作业，受 `maxComputeWorkGroupInvocations` 限制；Mali 的子组宽 16，128 个调用正好是 8 个子组 |
| `maxMeshSharedMemorySize`、`maxMeshPayloadAndSharedMemorySize` | 28672 | 硬件共享内存 32768，留 4 KiB 给主段自己的两个计数字；报出值与 `nir->info.shared_size` 的断言一致 |
| `maxMeshOutputMemorySize`、`maxMeshPayloadAndOutputMemorySize` | 32768、48128 | 一个工作组最多 256 顶点、每顶点 8 个 `vec4`，按粒度 32 计算正好 32768 字节；两项按最低要求分别报 |
| `maxMeshOutputComponents` | 128 | 32 个 `vec4`，与本驱动的 `maxVertexOutputComponents` 相同 |
| `maxMeshOutputVertices`、`maxMeshOutputPrimitives` | 256、256 | 与布局的上限相同 |
| `maxMeshOutputLayers` | `maxFramebufferLayers` | 每图元层号由光栅段写成 varying，能画到多少层与普通绘制的帧缓冲上限相同 |
| `maxMeshMultiviewViewCount` | `maxMultiviewViewCount` | 多视图的每次网格绘制逐视图重放，一次能画的视图数与普通绘制相同 |
| `meshOutputPerVertexGranularity`、`meshOutputPerPrimitiveGranularity` | 32、32 | D3D 的网格输出也按 32 对齐 [参考: ext-src\DirectX-Specs\d3d\MeshShader.md:260-274]，32 是规范允许的上限 [参考: ext-src\vulkan-docs\chapters\limits.adoc:7212-7213] |
| `maxPreferredTaskWorkGroupInvocations`、`maxPreferredMeshWorkGroupInvocations` | 128、128 | 两段都是普通计算作业，128 个调用是 8 个子组，不另行偏好 |
| 四个 `prefers*` | 假 | 两段就是普通计算作业，没有偏好 |

属性由纯函数 `panvk_mesh_fill_properties` 填进 `VkPhysicalDeviceMeshShaderPropertiesEXT`，驱动再逐项抄进运行时平铺的属性字段。原因：运行时把各扩展属性按字段平铺，没有扩展属性的 `pNext` 链；取值只保留在纯函数一处，单测直接核对。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 主段在计算上执行，光栅段是驱动生成的硬件顶点着色器 | Mali 没有网格硬件；复用几何链的计算派发与 IDVS | 在 CPU 上执行网格段 | PanVK 的几何着色器模拟 |
| 任务段也编成计算变体 | 任务段只输出记录与计数，没有光栅化 | 在 CPU 上执行任务段 | Vulkan 的任务段语义 |
| 绘制参数放 heap 起点的控制块 | 间接绘制与任务批的参数只在 GPU 上知道，直接绘制与 GPU 侧循环共用同一份着色器 | 每批重写推常量 | 本包自定 |
| 输出写每队列的 poly heap，按批复用 | heap 已是每条队列一块；避免输出量随组数增长占满命令缓冲内存 | 输出放命令缓冲内存 | 几何链的 heap 用法 |
| 两段之间只调 `panvk_mesh_layout.h`，控制块只调 `panvk_mesh_plan.h` | 布局、偏移、划分与查找只有一份算式；三段与命令录制不会各自重写 | 每处各写一份算式 | 本包自定 |
| 压缩输出：顶点数数组加前缀和，光栅段二分 | 不压缩时 `mesh-batch` 超过时间门槛；压缩后只画实际输出的顶点 | 按最大图元数占位 | 开发板实测 68.578 ms 与 66.236 ms 超过 50 ms 门槛 |
| 被剔除的图元不压掉 | 剔除位逐图元，压掉要再加一次按图元的前缀和 | 按图元前缀和压掉 | 本包自定 |
| payload 放 heap 的任务记录 | 放共享内存时与应用共享内存相加会超过硬件的 32768 字节；全局内存的原子与 8、16 位读写硬件都支持 | 放共享内存（RADV 的做法） | Vulkan 的共享内存上限 |
| 准备内核用 NIR 生成，编译一次缓存在设备上 | 批数只在 GPU 上知道，命令流没有乘除法；生成的内核与任务段共用组数规则 | 命令流里做除法 | 命令流原语 |
| 批状态放命令缓冲内存 | 循环体会写遍 0～15 号暂存寄存器，没有寄存器能跨批存活 | 放暂存寄存器 | 绘制准备的寄存器占用 |
| 多视图逐视图重放整次绘制，光栅段按视图写位置 | 网格段可按视图号输出不同图元；分块器按掩码逐位取按视图的位置 | 一次执行画全部视图；收窄分块器掩码、只写一份位置 | RADV 的逐视图发包；上游 panvk 的按视图输出 |
| 数量与剔除位由调用号 0 在首尾统一处理 | 未调用 `SetMeshOutputsEXT` 时输出 0 个图元；不复位的 heap 上不残留旧剔除位 | 每个调用各写槽头 | Vulkan 规范与 GLSL 扩展 |
| 光栅段无效图元的位置写 `(2,2,2,1)` | 三个角都在 `x > w` 一侧，任何拓扑都不产生片元 | NaN 或 `w = 0` | 硬件行为未定义 |
| 片元按平面普通输入读每图元值 | 光栅段把每图元值写到每个角，值相同 | 在硬件上生成每图元插值 | Mali 的 IDVS 没有每图元输入 |
| 布局与任务形状随二进制保存，格式版本 12 | 管线缓存命中后命令录制仍要算批的组数与记录步长 | 只放内存结构 | 本包自定 |
| 网格绘制不计输入装配与顶点调用 | 光栅段顶点是压缩后的输出顶点，不是应用输入 | 按绘制参数计数 | 管线统计的口径 |
| 开关缺省报告，`RK_VK_MESH=0` 关闭 | 三条绘制命令、任务段、查询与多视图都已实现；关闭留给排查与对照 | 缺省关闭 | 本包的结果 |
