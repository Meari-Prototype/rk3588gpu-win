---
id: D3D-GSSO-VSO
title: 可变输出数量的流输出与邻接条带重启
paths:
  - mesa:src/poly/nir/poly_nir_lower_gs.c
  - mesa:src/panfrost/libpan/geometry.cl
  - mesa:src/poly/geometry.h
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
---
# 可变输出数量的流输出与邻接条带重启

几何着色器每次调用发出几个图元，要到运行时才知道。写流输出时驱动先数一遍，再用前缀和定出每个图元在缓冲里的位置。含图元重启的条带（含邻接条带）由 libpan 的展开内核在 GPU 上展开。

## 职责

- 负责：输出数量不是常数且写流输出时，在派发链上增加 count 着色器与前缀和两级。
- 负责：count 缓冲的分配、步长与下标规则。
- 负责：用预生成程序把 count 缓冲就地累加成包含式前缀和，pre-GS 与 rast 各读其中一项。
- 负责：含图元重启的条带在 GPU 上展开成列表：几何链带索引、图元重启打开时，setup 内核之前先派发展开内核。没有应用几何着色器的邻接绘制经内部直通几何着色器，走同一条链。
- 不负责：pre-GS 的截断公式与偏移推进，归[几何着色器加流输出](../gs-with-so/README.md)（`D3D-GSSO-GSSO-PRE`）。
- 不负责：四段程序的编译、派发次序与整次跳过，归[几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`）。
- 不负责：管线统计各字段的口径，归[查询](../../pipeline/queries/README.md)（`D3D-PIPE-QRY`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| count 着色器与前缀和 | `D3D-GSSO-VSO-CNT` | 生成只数图元的几何着色器副本，把每个调用的输出图元数写进 count 缓冲；用预生成程序把 count 缓冲就地累加成包含式前缀和，供 pre-GS 与 rast 读取 | `poly_nir_lower_gs.c` 的 `create_geometry_count_shader`、`write_xfb_counts`、`lower_gs_count_instr`、`strip_side_effect_from_main`；`pan_gs.c` 的 `panfrost_gs_plan_init` 里 count 与前缀和的开关判断；`src/panfrost/libpan/geometry.cl` 的 `pan_gs_prefix_sum`、`panlib_gs_prefix_sum`；`pan_csf.c` 的 `csf_gs_prefix_sum`；`poly_prefix_sum`（`src/poly/geometry.h`） |
| 条带重启的 GPU 展开 | `D3D-GSSO-VSO-RST` | 按切断值把条带切成段，每段按原拓扑取窗，展开成分解后的列表写进 heap，并写展开后的绘制参数 | `src/panfrost/libpan/geometry.cl` 的 `panlib_gs_unroll_restart`（poly 的 `poly/cl/restart.h`）；`pan_csf.c` 的 `csf_gs_setup`；`pan_gs.c` 的 `pan_gs_index_buffer` |

## 数据流

| 数据 | 谁写 | 谁读 |
|---|---|---|
| count 缓冲 | count 着色器，每个调用写一项 | 前缀和就地累加；pre-GS 读最后一项当总数；rast 读每个调用的起点 |
| `xfb_verts` | pre-GS | rast 的截断 |
| 三个流输出计数 | pre-GS 累加截断后的图元数与发出的图元数 | `SO_STATISTICS`、溢出谓词 |

- 流输出的偏移由 pre-GS 在 GPU 上推进，只有这一份，见[流输出](../stream-output/design.md)（`D3D-GSSO-SO-TGT`）。
- 每个图元在缓冲里的位置算法见[几何着色器加流输出](../gs-with-so/design.md)（`D3D-GSSO-GSSO-RAST`）。
- 条带展开后，setup 内核按展开后的索引数与列表拓扑写各级网格。展开内核读应用索引缓冲的 GPU 地址与可用项数，越界的索引读 0（`poly_load_index`）。

## 哪些绘制形态接进来

| 形态 | 处理 |
|---|---|
| 输出数量可变并写流输出，非索引直接绘制 | 经过本模块的两级；rast 是带图元重启的动态索引绘制 |
| 同上，有索引、实例化或 `DrawAuto` | 同一条链，索引、实例数与网格按[带索引、实例化与 DrawAuto](../indexed-instanced/README.md) |
| 条带含切断索引，有几何着色器 | 先在 GPU 上展开成列表，再经过同一条链 |
| 邻接条带含切断索引，没有几何着色器 | 经内部直通几何着色器，同上一行；直通几何着色器只输出图元本身的顶点 |

其余形态的接入与整次跳过见[几何着色器编译与直接绘制](../gs-compile/README.md)的"哪些绘制形态支持"一节。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/poly/nir/poly_nir_lower_gs.c` | count 着色器的生成与主 GS 的副作用剥离 |
| `src/panfrost/libpan/geometry.cl` | 前缀和程序 |
| `src/poly/geometry.h` | 前缀和的公共实现 `poly_prefix_sum` |
| `src/gallium/drivers/panfrost/pan_csf.c` | `csf_gs_prefix_sum` 的派发与屏障 |
| `src/gallium/drivers/panfrost/pan_cmdstream.c` | 派发链里两级的插入位置 |
| `src/gallium/drivers/panfrost/pan_gs.c` | count 缓冲的分配、步长与数量核对；索引缓冲的 GPU 地址与可用项数 |
| `src/panfrost/libpan/geometry.cl` | 条带重启的展开内核 `panlib_gs_unroll_restart` |

## 开关

- 本模块没有自己的开关。
- `RK_GS` 关闭整条几何着色器路径，见[几何着色器编译与直接绘制](../gs-compile/reference.md)的"开关"一节。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 输出数量固定时的截断、偏移与统计 | [几何着色器加流输出](../gs-with-so/README.md)（`D3D-GSSO-GSSO`） |
| 流输出的声明与目标 | [流输出](../stream-output/README.md)（`D3D-GSSO-SO`） |
| 四段程序的编译、派发链与整次跳过 | [几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`） |
| 几何链的取索引与实例化 | [带索引、实例化与 DrawAuto](../indexed-instanced/README.md)（`D3D-GSSO-INST`） |
| 邻接图元的取顶点窗口 | [邻接图元](../adjacency/README.md)（`D3D-GSSO-ADJ`） |
| 管线统计各字段的口径 | [查询](../../pipeline/queries/README.md)（`D3D-PIPE-QRY`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[着色器翻译](../../shader-translation/README.md)（`D3D-SHD`）
被依赖：[绘制与管线扩展](../../../d3d11/pipeline/README.md)（`D11-PIPE`）、[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：为什么先数一遍、count 缓冲的布局、截断用哪个总数、条带重启为什么在 GPU 上展开。
- [platform.md](platform.md)：D3D 运行时对切断与统计的规则，Mali-G610 一侧的实现事实。
- [testing.md](testing.md)：探针覆盖的内容与开发板验证记录。
- [troubleshooting.md](troubleshooting.md)：两级没派发、邻接条带没展开、缓冲写满时的检查方法。
