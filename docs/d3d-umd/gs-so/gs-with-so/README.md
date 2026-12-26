---
id: D3D-GSSO-GSSO
title: 几何着色器加流输出
paths:
  - mesa:src/poly/nir/poly_nir_lower_gs.c
  - mesa:src/poly/cl/geometry.cl
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_tess.c
---
# 几何着色器加流输出

几何着色器发出的图元写进流输出缓冲，同一次绘制同时完成光栅化。缓冲里每个顶点的位置由图元序号决定。

## 职责

- 负责：把几何着色器发出的顶点按发出顺序写进流输出缓冲。
- 负责：只写整图元。缓冲放不下一个整图元时，该图元一个顶点也不写。
- 负责：写出位置按图元计算：一个图元占连续的"每图元顶点数"个位置，条带内共用的顶点写多份。
- 负责：光栅化与流输出在同一次绘制里完成，不复制顶点。
- 负责：rast 只为本调用真正发出的顶点写缓冲；设置开关后记录每一次写入尝试。
- 不负责：流输出的 DDI 入口、目标绑定与偏移同步，归[流输出](../stream-output/README.md)（`D3D-GSSO-SO`）。
- 不负责：输出数量可变时 count 着色器与前缀和的派发，归[可变输出数量的流输出与邻接条带重启](../variable-so-restart/README.md)（`D3D-GSSO-VSO`）。
- 不负责：没有几何着色器的流输出，归[流输出](../stream-output/README.md)（`D3D-GSSO-SO`）。
- 不负责：四段程序的编译与派发次序，归[几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| rast 的写出、顶点选择与条带内的位置算法 | `D3D-GSSO-GSSO-RAST` | 生成 rast 程序：每个输出顶点重新运行几何着色器，选出该顶点的输出，写流输出与光栅化输出；只让真正发出的顶点写；算出每个输出顶点在缓冲里的下标，含条带内共用顶点的份数与奇偶换序 | `poly_nir_lower_gs.c` 的 `lower_to_gs_rast`、`create_gs_rast_shader`、`calc_unrolled_index_id`；`src/poly/cl/geometry.cl` 的 `poly_xfb_vertex_offset`、`poly_xfb_vertex_copy_in_strip`、`poly_vertex_id_for_tri_class`、`poly_xfb_vertex_address` |
| pre-GS 的截断与偏移推进 | `D3D-GSSO-GSSO-PRE` | 按缓冲剩余空间计算能写几个整图元，把流输出偏移推进到 GPU 上的偏移槽，累加统计 | `src/poly/cl/geometry.cl` 的 `poly_pre_gs`、`setup_xfb_buffer`、`poly_previous_xfb_primitives`；`poly_nir_lower_gs.c` 的 `create_pre_gs` |

## 四个程序

几何着色器在硬件上没有对应单元，拆成四段，按顺序派发。编译与派发次序见[几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`）。

| 程序 | 何时派发 | 做什么 |
|---|---|---|
| 主 GS | 拓扑在编译时定不下来时 | 执行一遍几何着色器，写索引缓冲与每个调用的输出图元数 |
| count | 输出数量要前缀和时 | 只执行数图元的部分，把每个调用的输出图元数写进 count 缓冲 |
| pre-GS | 每次绘制一次 | 计算能写几个整图元，把流输出偏移推进到 GPU 上的偏移槽 |
| rast | 最后 | 每个输出顶点执行一遍几何着色器，选出该顶点的输出，写流输出与光栅化输出 |

主 GS 与 count 的网格都是（图元数，实例数）。rast 经过 IDVS 绘制，数量从几何参数缓冲读取。

## 只写整图元

pre-GS 按缓冲剩余空间计算能写几个整图元：

- 剩余空间 = 缓冲大小 + 步长 − 输出末尾偏移 − 当前偏移。
- 能写的图元数 = 剩余空间 /（步长 × 每图元顶点数）。
- 输出顶点数上限 = 能写的图元数 × 每图元顶点数。

rast 写每个顶点前判断"位置小于上限"，不满足就不写。缓冲末尾不会出现不完整的图元。

## 流输出只在位置段写一次

rast 编译成 IDVS 的位置段与 varying 段，两段执行同一份程序。流输出的全局写放在位置段执行，varying 段把它折叠成常量。代码在 `pan_gs.c` 的 `guard_rast_xfb_stage`。

PanVK 一侧把同一个位置段判断也套在几何着色器自己的存储缓冲写、图像写与结果没用到的原子上：这几类写不写 shader output，两段会各执行一遍。D3D 一侧的 `guard_rast_xfb_stage` 只包 `store_global`，D3D10 的几何着色器没有可读写资源，这类写不出现。哪些顶点会执行这些写，判据与流输出写相同，见 [design.md](design.md) 的"哪些顶点会写流输出"。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/poly/nir/poly_nir_lower_gs.c` | 把几何着色器拆成四个程序；rast 末尾写流输出；写入记录的生成 |
| `src/poly/cl/geometry.cl` | pre-GS 计算截断与推进偏移；读前缀和；条带内下标算法 |
| `src/gallium/drivers/panfrost/pan_gs.c` | 建时降级、参数准备、派发前的检查、写入记录的读回与输出 |
| `src/gallium/drivers/panfrost/pan_cmdstream.c` | 派发链、各级之间的屏障、线程本地存储大小 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[着色器翻译](../../shader-translation/README.md)（`D3D-SHD`）
被依赖：[绘制与管线扩展](../../../d3d11/pipeline/README.md)（`D11-PIPE`）、[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：位置算法、索引缓冲的编码、哪些顶点会写流输出、fence 顶点与设计选择。
- [troubleshooting.md](troubleshooting.md)：流输出缓冲内容不对时的现象、检查方法与板上取到的写入记录。
- [testing.md](testing.md)：开发板验证记录。
