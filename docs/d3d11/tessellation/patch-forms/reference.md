# 补丁的带索引、实例化与间接的参考

本文件写三种绘制形态的开关、参数与结构的取值、日志行与代码位置。为什么这样做、为什么不改成别的做法，见[设计](design.md)。

## 开关

| 开关 | 取值 | 生效时机 | 作用 |
|---|---|---|---|
| `RK_GS` | 不设或不等于字符串 `0` | 进程启动时读（每次查询环境变量，不缓存） | 打开 panfrost 的外壳与域两个阶段；关掉时补丁绘制整次不画并写原因，三种形态都到不了 |
| `RK_UMD_FL11` | `1` | 进程启动时读 | 前端报 11_0 并建外壳与域；10_x 设备上这些绘制入口不会被调到 |

拓扑由 `IaSetTopology` 决定：只有补丁列表（1～32 个控制点）进细分这一路，其余拓扑在本模块之外。间接绘制的参数缓冲由前端原样交给驱动，与上面两个驱动开关无关。

## 带索引的参数

| 项 | 取值 |
|---|---|
| 表项 | `顶点号 = 索引 + (uint32_t)基准顶点`，32 位无符号回绕（索引 0 加基准顶点 −2 得 `0xFFFFFFFE`，索引 1 加 −1 得 0） |
| 索引宽度 | 1、2、4 字节三种取法；D3D 只给 16 位与 32 位（`R16_UINT`、`R32_UINT`），8 位留给其它前端的同一份代码 |
| 表项数 | 这次绘制的索引数，缓冲索引一路先夹到缓冲剩余项数；表项数上限 2^28（1 GiB 的 u32 表） |
| `poly_vertex_params::index_buffer` | 表在批内存池的地址；不带索引时为 0 |
| `poly_vertex_params::index_size_B` | 带索引时恒 4（表是 u32），不带索引时 0。只作"是否带索引"的判据 |
| `poly_vertex_params::index_buffer_range_el` | 表项数；不带索引时 0 |
| 属性偏移 | 带索引时给 0（表项里已含起始索引与基准顶点）；不带索引时取绘制的起始顶点 |
| 图元重启 | 关：`0xFFFF` 与 `0xFFFFFFFF` 与其它索引一样加基准顶点 |

## 实例化的参数

| 项 | 取值 |
|---|---|
| 每实例补丁数 | 顶点数（带索引时是索引数）÷ 每补丁控制点数，余数丢弃 |
| 补丁总数 | 每实例补丁数 × 实例数 |
| 软件顶点的网格 | 工作组数（顶点数，实例数，1），工作组 1×1×1 |
| 外壳的网格 | 工作组数（每实例补丁数，实例数，1），工作组宽度取输出控制点数 |
| 细分器的线程数 | 补丁总数（每补丁一个线程，工作组宽度 64） |
| 逐实例数据的取数偏移 | 属性描述符的偏移加上起始实例 × 步长（`panfrost_set_base_instance` 记原绘制的 `start_instance`，间接绘制由命令流补） |
| rast 段的实例数与起始实例 | 1 与 0（读前缀和写下的输出绘制参数，`INSTANCE_OFFSET` 由 CPU 写 0） |
| 域着色器读到的实例号 | 恒 0（域硬件变体不取逐实例属性） |
| 实例数或每实例补丁数为 0 | 合法的空绘制：不分配、不派发、不写原因 |

## 间接的参数

两种间接绘制的参数结构：非索引四字（顶点数、实例数、起始顶点、起始实例，16 字节）、索引五字（多一个有符号的基准顶点，20 字节），偏移按 4 字节对齐。带补丁拓扑时前端不读参数、不分流，参数缓冲与偏移原样交给驱动（[间接绘制](../../pipeline/indirect-draw/reference.md)）。

## 日志行

程序输出的字符串用英文。

```
panfrost: tessellation draw skipped: no room in the batch pool for the user indices (start index 4, 8 indices, 16-bit indices, base vertex -2, 8 usable indices; #1 of this kind)
DrawInstancedIndirect #1: args buffer unusable - offset=6 buffer=64 B, the byte offset is not a multiple of 4, hArgs=0x7f0055667788 skipped
```

第一条是带用户索引的绘制上传不了索引（批内存池放不下）的失败行：原因、起始索引、索引数、索引宽度、基准顶点、可用项数，前 16 次与之后每 64 次一行。缓冲索引由 GPU 取，CPU 不读，没有失败行；起始索引越过缓冲末尾时照常画，越界的索引读到 0。第二条是前端拒绝参数缓冲：偏移、缓冲字节数、原因串（`the byte offset is not a multiple of 4` 或 `the args structure does not fit between the offset and the end of the buffer`），前 3 次全写。

## 代码位置

| 内容 | 位置 |
|---|---|
| 索引缓冲的地址、可用项数与用户索引上传 | `src/gallium/drivers/panfrost/pan_tess.c` 的 `panfrost_tess_index_buffer`；越界规则在 `pan_index_range.h` |
| 取索引与加基准顶点（GPU 上） | 软件变体的 `poly_load_index_buffer` 与 `load_first_vertex`（`src/poly/geometry.h`、`pan_gs.c` 的 `panfrost_gs_vs_sw_nir`） |
| 三件套的填法 | `pan_tess_chain.h` 的 `pan_tess_chain_fill_vertex_params` |
| 实例数的展开（计划） | `src/gallium/drivers/panfrost/pan_tess_plan.h` 的 `pan_tess_plan_draw`（`patches_per_instance`、`patch_count`、`vs_grid`、`hull_grid`） |
| 逐实例数据的取数偏移 | `src/gallium/drivers/panfrost/pan_cmdstream.c` 的 `panfrost_set_base_instance`、`panfrost_emit_vertex_data`；`pan_csf.c` 的 `csf_launch_tess_vs_hull`（间接） |
| rast 段的实例数与起始实例 | `src/gallium/drivers/panfrost/pan_csf.c` 的 `GENX(csf_launch_tess_rast)` |
| 间接参数缓冲的判定（纯逻辑，前端单测） | `src/gallium/frontends/d3d10umd/d3d11/IndirectDrawPolicy.h` 的 `CheckArgsRange` |
| 间接绘制的入口 | `src/gallium/frontends/d3d10umd/Draw.cpp` 的 `DrawIndirectArgs` |
| 驱动侧对带补丁拓扑的间接绘制的拒绝 | `pan_cmdstream_tess.c` 的 `panfrost_tess_draw_vbo` 与 `pan_tess_draw_skip`（`PAN_TESS_DRAW_SKIP_INDIRECT`） |
| 单元测试 | `pan_tess_chain_test.c`（索引的取法与加法）、`pan_tess_plan_test.c`（实例维）、`IndirectDrawPolicy_test.cpp`（对齐与范围） |
