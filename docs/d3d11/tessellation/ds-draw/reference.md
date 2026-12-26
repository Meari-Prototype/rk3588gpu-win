# 域着色器绘制的参考

本文件写 rast 段（域着色器当顶点着色器绘制）的进入条件、绘制状态与统计结果的取值、日志行与代码位置。为什么这样换算、为什么换一份光栅化状态副本，见[设计](design.md)。

## 进入条件

驱动一侧的开关只有一个：`RK_GS`（与几何着色器共用，口径见[panfrost 的外壳与域阶段](../pan-stages/reference.md)的"开关"）。功能等级那一层由前端把关：缺省报告 11_1，外壳与域建得出；进程设 `RK_UMD_FL11=0` 时退到 10_1，10_x 设备上这些入口不会被调到。

| 条件 | 结果 |
|---|---|
| 拓扑是补丁列表、`RK_GS` 不为 `0`、架构 v10 及以上、外壳与域都绑着、没有几何着色器 | 五段计算派发之后画 rast 段：域着色器的硬件变体作 IDVS 的顶点着色器，按细分器写下的 u32 索引与 GPU 写下的输出绘制参数画 |
| 同上，但绑着几何着色器 | rast 段换成几何链自己的 rast 段，域按软件变体编（[细分接几何着色器](../tess-gs-so/README.md)） |
| 光栅化被丢弃（`rasterizer_discard`，或剪裁掉整个目标） | 整笔不画，不写原因（其他绘制路径同一口径）；写流输出的绘制不受这一条，判断在几何链那一路 |
| `RK_GS=0` 或架构低于 v10 | 不画，限频写原因：`the tessellation stages are not enabled (v10+ with RK_GS only)` |
| 没绑外壳、没绑域、没绑顶点着色器 | 不画，限频写原因，分别是 `no hull shader is bound`、`no domain shader is bound`、`no vertex shader is bound` |
| 域硬件变体编成空二进制 | 整笔不画，限频写原因（见"日志行"第一条） |

补丁拓扑以外的绘制不进这一路：分流在 `panfrost_draw_vbo` 的入口，只接管 `MESA_PRIM_PATCHES`（见[派发链](../dispatch-chain/design.md)的"绘制接线"）。

## 绘制状态

`pan_tess_chain.h` 的纯函数 `pan_tess_rast_state` 由三个声明字段与光栅化状态算 rast 段要的三项：

| 入参 | 取值来源 |
|---|---|
| `point_mode` | 外壳的 NIR（`nir->info.tess.point_mode`）。真实 `ds_5_0` 只声明域，输出拓扑写在外壳里 |
| `ccw` | 外壳的 NIR（输出拓扑是逆时针三角时为真），接不接几何着色器同值（[细分接几何着色器](../tess-gs-so/design.md)的"几何着色器看到的输入"） |
| `domain` | 域自己的声明（`nir->info.tess._primitive_mode`：等值线、三角、四边形） |
| `front_counter_clockwise` | 当前光栅化状态的面朝向位 `DCD_FLAGS_0.front_face_ccw`（前端把 `FrontCounterClockwise` 原样落成这一位） |

| 出参 | 取值 |
|---|---|
| `prim` | 点模式给 `MESA_PRIM_POINTS`；等值线域给 `MESA_PRIM_LINES`；三角与四边形域给 `MESA_PRIM_TRIANGLES`（`pan_tess_rast_prim` 同一份判定） |
| `front_ccw` | `front_counter_clockwise` 与"声明的输出拓扑是逆时针三角"的异或；点与线原样传（这一位不读） |
| `point_size` | `PAN_TESS_POINT_SIZE`，值 1.0f。D3D 的细分输出点是 1 像素见方，外壳与域都没有点大小的声明 |

八种组合（绕向两种 × 剔除正面与背面 × `FrontCounterClockwise` 两值）落成画与不画的结果表在[设计](design.md)的"与剔除方式的组合"一节：正好四种画。

面朝向位与点大小只在 rast 段这一笔生效：`panfrost_tess_single_draw` 复制一份当前的光栅化状态、改这两个字段、把 `ctx->rasterizer` 临时指向副本，派发之后指回。CSO 与 `csf_emit_draw_state` 都不改。

## 只有 GPU 知道的计数

rast 段不读回任何计数：索引数、实例数、首个索引与顶点偏移都由前缀和写进输出绘制参数（五个字，照 `VkDrawIndexedIndirectCommand` 排）。`csf_launch_tess_rast` 把前四个字一起装进 `INDEX_COUNT` 起的四个寄存器，第五个字（首个实例）不装、`INSTANCE_OFFSET` 显式写 0。索引缓冲取细分 heap 的基址、大小取整块（128 MiB）、宽度 32 位、图元重启关。

实例数那一格是 1：细分器把每个实例的每个补丁都写进同一份索引缓冲，索引数已含全部实例（[派发链](../dispatch-chain/design.md)的"实例化"一节）。

## 管线统计

五个字段都是计数缓冲（`pan_tess_stats.h` 的 `struct panfrost_gs_stats`）里的 32 位格，查询结果是开始与结束两份快照之差（`pan_pipeline_stats_convert`，按无符号回绕相减）：

| 字段 | 计数缓冲的格 | 谁累加 |
|---|---|---|
| `HSInvocations` | `hs_invocations` | 输入装配统计内核（`panfrost_ia_stats`，补丁绘制的路径 `PAN_IA_STATS_PATCHES`） |
| 补丁拓扑的 `IAPrimitives` | `ia_primitives` | 同上，同一个数 |
| `DSInvocations` | `ds_invocations` | 细分器（`poly_tess_params::statistic`） |
| `CInvocations` | `c_invocations` | 后面没有几何着色器时细分前缀和，有时几何链的 pre-GS |
| `CPrimitives` | `c_primitives` | 同上 |

- 查询换算的读点是 `panfrost_get_query_result`；11_0 的结果结构由前端 `Query.cpp` 填（D3D10 的结构里没有 `hs_invocations`、`ds_invocations` 两项）。
- 计数缓冲与几何链、输入装配统计内核共用一份，按格分开；两格 C 每笔绘制只有一个写者。

## 日志行

前导名与限频口径同几何着色器与细分链的其他行：程序输出的字符串用英文，同一原因前若干次全写、之后按固定间隔一行。两行的 `#%u` 不是同一件事：第一行的 `domain shader #%u` 是域着色器的序号（建状态时取的序号，外壳与域共用一个计数器）；第二行行尾的 `#%u of this kind` 是限频计数。

```
panfrost: tessellation draw skipped: domain shader #7 has no hardware variant binary (nothing to draw)
panfrost: draw with patch topology (MESA_PRIM_PATCHES = 14) skipped: no domain shader is bound (64 vertices x 1 instances; #1 of this kind)
hull shader: output primitive=2 (line) on domain=2 (tri): this domain has no line output, the patch is drawn as triangles (count=1 of this kind)
```

第一行是域硬件变体编成空二进制（域一个输出都没有）：WARNING 级，前 16 次与之后每 64 次一行；这一行只写域着色器的序号，不写限频的计数值。第二行是补丁拓扑的跳过行，带拓扑取值、原因、顶点数与实例数；前 4 次与之后每 1024 次一行，每种原因各自计数。第三行由前端在外壳翻译的末尾写（`ShaderTGSI_hs.c` 的 `Shader_tgsi_hs_end`）：三角与四边形域上声明 `LINE` 输出拓扑时画不出线，按三角形画；写阶段、输出拓扑与域类型，行尾另写这条原因的次数（`count=%u of this kind`，与其它限频行同一口径）；前 3 次全写、之后按详细开关的间隔一行（`d3d10umd_log_slot`）。

rast 段的面朝向来源另有一行，每个（外壳，域）组合第一次绘制时写一次（同一个组合的重复绘制不再写；换域、同一个外壳也另写一行）：

```
panfrost: tess rast state: hull #9, domain #10, point mode 0, declared ccw 1, domain 2 -> MESA_PRIM_TRIANGLES, front face ccw (rasterizer FrontCounterClockwise 0), point size 1
```

从左到右是被判的值与判出来的结果：外壳声明的点模式与输出拓扑、域声明的域、`pan_tess_rast_prim` 选出的绘制图元、`pan_tess_rast_state` 给出的面朝向位（`ccw` 或 `cw`，再往下进 `DCD_FLAGS_0` 的 `front_face_ccw`）、光栅化状态的 `FrontCounterClockwise` 原值与点大小。像素不符时先核这一行：声明的输出拓扑与外壳 NIR 记下的绕向对不上是转换层的事，两者一致而面朝向与预期相反则是换算的事（[设计](design.md)的"输出拓扑与绕向"）。

每笔绘制的摘要行（补丁数、网格与各缓冲地址）由派发链写，不在本模块。

## 代码位置

| 内容 | 位置 |
|---|---|
| 绘制图元的换算（点 / 线 / 三角形） | `src/gallium/drivers/panfrost/pan_tess_chain.h` 的 `pan_tess_rast_prim` |
| 面朝向与点大小的换算、点大小常量 | 同文件的 `pan_tess_rast_state`、`PAN_TESS_POINT_SIZE`（结构 `pan_tess_rast_state`） |
| 换入一份光栅化状态副本、rast 段的选择与收尾 | `src/gallium/drivers/panfrost/pan_cmdstream_tess.c` 的 `panfrost_tess_single_draw` |
| 派发 rast 段（按架构编译） | `src/gallium/drivers/panfrost/pan_csf.c` 的 `GENX(csf_launch_tess_rast)`，声明在 `pan_csf.h` |
| 图元编号位的打包与位置流格式 | 同文件的 `csf_emit_draw_state`（`PRIMITIVE_FLAGS`、`needs_extended_fifo`） |
| 域硬件变体的编译入口（按编译键、点模式、像素着色器读不读图元编号缓存） | `src/gallium/drivers/panfrost/pan_tess.c` 的 `panfrost_tes_compile`，缓存 `panfrost_tess_programs::vs_hw` 在 `pan_tess.h` |
| 图元编号的 flat 输出与固定槽掩码 | `src/panfrost/compiler/pan_nir_poly.h` 的 `pan_nir_add_primitive_id_output`、`pan_tess.h` 的 `pan_tess_varying_fixed_mask` |
| 计数缓冲的布局、输入装配统计内核写哪几格、查询结果的换算 | `src/gallium/drivers/panfrost/pan_tess_stats.h` 的 `struct panfrost_gs_stats`、`pan_ia_stats_addrs`、`pan_pipeline_stats_convert`；派发在 `pan_cmdstream_gs.c` 的 `panfrost_ia_stats` 与 `pan_csf.c` 的 `csf_launch_ia_stats` |
| 统计地址的填写（查询进行中才填） | `pan_tess.c` 的 `panfrost_tess_chain_vs_hull` |
| 查询结果的换算与 11_0 结果结构 | `src/gallium/drivers/panfrost/pan_context.c` 的 `panfrost_get_query_result`；`src/gallium/frontends/d3d10umd/Query.cpp` |
| 单元测试 | `pan_tess_chain_test.c`（绘制图元与八种组合）、`pan_tess_stats_test.c`（布局、地址分配与换算） |
