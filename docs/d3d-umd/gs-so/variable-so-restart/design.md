# 可变输出数量的流输出与邻接条带重启的设计

本文件写 count 着色器、前缀和与邻接条带展开的工作原理与设计选择。职责与数据流见 [README.md](README.md)。

## 概述

输出数量可变时，一次调用发出几个图元要到 GPU 上运行完才能确定。派发链因此在主 GS 之前插入两级。count 着色器数出每个调用的输出图元数，前缀和把它累加成包含式前缀和。pre-GS 读前缀和的最后一项当总数，rast 读每个调用的起点。含图元重启的条带（含邻接条带）由 libpan 的展开内核在 GPU 上按段取窗，展开成列表，CPU 不读索引。

## D3D-GSSO-VSO-CNT count 着色器与前缀和

### 触发条件

当几何着色器的输出数量不是常数、并且这次绘制写流输出时，派发 count 着色器与前缀和。两个条件缺一个都不派发：数量在编译时已知时没有 count 着色器；不写流输出时没人读计数。两级在同一条链上依次派发，前缀和在 count 着色器之后。

### count 着色器的流程

1. `create_geometry_count_shader` 复制一份几何着色器程序。
2. `lower_gs_count_instr` 去掉写输出、选顶点与发图元的指令，只留控制流与计数。
3. `write_xfb_counts` 把每个调用发出的图元数写进 count 缓冲，下标是调用号。
   每项 1 个字：`count_words` 为 1，因为 D3D 只有流 0。缓冲步长 `count_buffer_stride` 是 `count_words × 4` 字节。代码在 `pan_gs.c` 的 `panfrost_gs_plan_init`。
4. `strip_side_effect_from_main` 把只在数图元时才需要的部分从主 GS 里剥掉，两条路径数出的数量相同。
5. 网格与主 GS 相同：（图元数，实例数），工作组 64。

### 前缀和的流程

1. `csf_gs_prefix_sum` 派发 libpan 的预生成程序 `panlib_gs_prefix_sum`。
2. 网格 x 是 count 字数，一个工作组扫描一列，就地改 count 缓冲。
3. `pan_gs_prefix_sum` 用子组与工作组两级扫描累加，结果是包含式：第 i 项等于第 0 到 i 项之和。
4. pre-GS 用 `input_primitives` 当调用号读最后一项，作为总数。
5. rast 读第（调用号 − 1）项作为该调用的起点；调用号为 0 时取 0。

### 前缀和的参数与屏障

- 这个程序不读资源表，参数从 FAU 取，线程本地存储与工作区本地存储按程序自身大小取，因此不占用驱动的程序槽位，也不需要 geometry 阶段的资源。代码在 `csf_gs_prefix_sum`。
- 派发前补一次上一次作业的等待与缓存失效。这条链里只有前缀和这一处不是由 `csf_launch_gs_*` 发出，屏障要单独补。
- 次序不能调整：前缀和要读到 count 的全部结果，pre-GS 读最后一项，rast 读 `xfb_verts`。

### 不派发时

当输出数量可变但不写流输出时，count 着色器与前缀和都不派发，日志输出一行 `has a count shader but no stream output …`。此时管线统计里 GSPrimitives 与 C 两个字段记 0，GSInvocations 仍然统计。不派发的理由：写流输出的路径才按图元位置写缓冲，不写流输出时没人读计数。

## D3D-GSSO-VSO-RST 条带重启的 GPU 展开

### 触发条件

当几何链的绘制带索引、并且置了图元重启时展开（照 asahi 的 `agx_draw_without_restart`：几何着色器、图元重启与带索引同时成立即展开）。D3D 用户态驱动对带索引的绘制一律置切断标志，功能规范 8.12 节规定切断值对列表拓扑同样生效，所以列表拓扑也展开。索引里没有切断值时，展开结果与直接按拓扑取窗相同。没有应用几何着色器的邻接绘制经内部直通几何着色器，走同一条链。

### 展开规则

1. `csf_gs_setup`（`pan_csf.c`）在 setup 内核之前派发 libpan 的 `panlib_gs_unroll_restart`（一个工作组）。它读这一笔的绘制命令（索引数、实例数、首个索引、基准顶点、起始实例；直接绘制由 CPU 写，间接绘制就是应用的参数缓冲）与应用索引缓冲的 GPU 地址、可用项数。
2. 按切断值把索引切成段，每段按原拓扑取窗（poly 的 `poly/cl/restart.h`），展开成分解后的列表写进 heap，并写展开后的绘制参数（索引数、实例数、首个索引的偏移、基准顶点）。段内图元号从 0 重新计算，奇偶从段首重数；短于一个图元的段不贡献图元。
3. D3D 恒用首个顶点着色，按 `flatshade_first` 为真取窗。
4. 越过缓冲末尾的索引读 0（`poly_load_index`：越界时为不越界访问读第 0 项，结果置 0）。
5. setup 内核读展开后的索引与参数，按整段 heap 的项数限界，写各级网格与缓冲。

## 依赖的原因

- 依赖 `src/poly` 的拆分（无文档号）：count 着色器由几何着色器复制而来，形状信息决定要不要派发这两级。
- 依赖 libpan 的前缀和程序（无文档号）：Mali 没有硬件前缀和，累加要由计算作业完成；驱动只负责派发与补屏障。
- 依赖[流输出](../stream-output/README.md)（`D3D-GSSO-SO`）的目标与偏移槽：pre-GS 推进偏移、累加计数都写在这套目标上；没有目标时截断无从计算起。
- 被[几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`）依赖：派发链按本模块的条件多派发两级，判断在 `panfrost_gs_plan_init`。
- 被[查询](../../pipeline/queries/README.md)（`D3D-PIPE-QRY`）依赖：流输出统计与管线统计读 pre-GS 写的计数；缺了这些计数，`SO_STATISTICS` 的写出数在开发板上无法核对。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 先数一遍再做前缀和 | 每个图元在缓冲里的起点是它前面所有调用的输出图元数之和。用原子累加抢缓冲空间时，写入顺序不定，位置无法在派发前定下来。因此先数、再前缀和，位置派发前就确定。 | 让每个调用原子地抢缓冲空间 | `src/poly/cl/geometry.cl` 的 `poly_previous_xfb_primitives` |
| 前缀和就地改 count 缓冲 | count 缓冲只为这条路径存在，另开一块输出缓冲要多占每批 heap。 | 另开一块前缀和输出缓冲 | `src/panfrost/libpan/geometry.cl` 的 `panlib_gs_prefix_sum` |
| 前缀和用预生成程序 | 这个程序不读资源表，参数从 FAU 取，不占用驱动的程序槽位，省掉一次编译与一次资源表上传。 | 编成普通计算程序 | `pan_csf.c` 的 `csf_gs_prefix_sum` |
| 两级只在写流输出时派发 | 只有写流输出的路径按图元位置写缓冲。不写流输出时没人读 count 缓冲，派发只是多花一次作业。 | 一律派发 | `pan_gs.c` 的 `panfrost_gs_plan_init` |
| 条带重启在 GPU 上展开 | 照 asahi 与 PanVK：几何链的数量本来就由 setup 内核在 GPU 上写，展开内核写的绘制参数直接交给它；CPU 不读索引，也不必等写索引缓冲的批次。 | CPU 读索引后展开 | `src/panfrost/libpan/geometry.cl` 的 `panlib_gs_unroll_restart` |
| 每段单独按条带取窗 | 切断处不连出图元，奇偶要从段首重数。整段展开后再切开时，段间的图元还会连着计算。 | 整段展开后再切开 | `poly_unroll_restart`（`src/poly/cl/restart.h`） |
