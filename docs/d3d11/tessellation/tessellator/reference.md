# 细分器内核与预编译的参考

本文件写细分器的参数结构、换算函数逐项取值、内核与程序名、失败原因与代码位置。为什么这样换算见[设计](design.md)。

- 文档号：`D11-TESS-TESS`。

## 参数结构

细分器的参数是 `struct poly_tess_params`，35 个字。字段分两类：由声明定死的静态字段（本模块的换算填），与每笔绘制才定的字段（派发链填）。静态字段的字号与偏移如下，名字与注释照 `src/poly/tessellator.h`：

| 字号 | 字段 | 本模块填 | 含义 |
|---|---|---|---|
| 24 | `input_patch_size` | 否 | 输入补丁的控制点数，由补丁拓扑给 |
| 25 | `output_patch_size` | 是 | 外壳声明的输出控制点数 |
| 26 | `tcs_patch_constants` | 是 | 外壳写出的补丁常量槽数 |
| 30 | `partitioning` | 是 | 划分方式，`enum poly_tess_partitioning` |
| 31 | `points_mode` | 是 | 输出点而不是图元时为 1 |
| 32 | `isolines` | 是 | 等值线域时为 1 |
| 33 | `ccw` | 是 | 送给几何着色器时三角形取逆时针时为 1 |
| 34 | `flip_v` | 否 | 域点的 v 轴是否翻转。只在 Vulkan 的域原点为左下角时为 1，D3D11 恒为 0 |

`poly_tess_params` 的其余字段是地址与每笔绘制的数量：`heap`、`patch_coord_buffer`、`coord_allocs`、`out_draws`、`tcs_buffer`、`counts`、`index_buffer`、`statistic`、六个 `tess_level_*_default`、`patches_per_instance`、`tcs_stride_el`、`nr_patches` 与 `tcs_per_vertex_outputs`[参考: src/poly/tessellator.h:31-112]。

## 换算函数

`pan_tess_fill_static_params`（`pan_tess_params.h`）：收声明，填参数的静态字段并选出内核。

```
enum pan_tess_params_status
pan_tess_fill_static_params(const struct pan_tess_declaration *decl,
                            struct poly_tess_params *params,
                            enum pan_tess_kernel *kernel);
```

返回 `PAN_TESS_PARAMS_OK` 时两个出参都写好；其他取值表示一个声明不合法，两个出参都不改动。调用方传入的 `params` 先清零。域与划分的合法性在这里判，字段的算式调与 PanVK 共用的 `src/panfrost/lib/pan_tess_draw.h` 的 `pan_tess_fill_static_fields`（划分未指定传整数划分、域原点传 UPPER_LEFT）。

`pan_tess_params_fail_value`（同一文件）：按返回的原因取声明里对应字段的值，供调用方写日志。成功与未知原因返回 0。

```
unsigned
pan_tess_params_fail_value(const struct pan_tess_declaration *decl,
                           enum pan_tess_params_status status);
```

### 声明字段

| 字段 | 类型 | 取值 | 来源 |
|---|---|---|---|
| `domain` | `unsigned` | 未指定 0、三角 1、四边形 2、等值线 3；4 以上是保留值 | 外壳的 NIR `info.tess._primitive_mode`（外壳与域各声明一份，两边同值，实际取外壳） |
| `spacing` | `unsigned` | 未指定 0、等值 1、奇分数 2、偶分数 3；4 以上是保留值 | 外壳的 NIR `info.tess.spacing`（真实管线只在外壳里声明；域 NIR 的 `spacing` 是域翻译自己补的等值缺省） |
| `point_mode` | `bool` | 输出拓扑为点 | 外壳的 NIR `info.tess.point_mode` |
| `ccw` | `bool` | 输出拓扑为逆时针三角形 | 外壳的 NIR `info.tess.ccw` |
| `output_cp_count` | `unsigned` | 0～32 | 外壳的 NIR `info.tess.tcs_vertices_out` |
| `patch_constants` | `unsigned` | 0～32 | 编外壳的计算变体时记下的布局（`panfrost_tcs_layout::nr_patch_outputs`：poly 改写之前 `patch_outputs_written` 的 `util_last_bit`） |

## 域到内核

三个域各一个内核，名字与预编译程序的派发宏相同：

| 域（NIR） | 内核（`enum pan_tess_kernel`） | 程序 |
|---|---|---|
| `TESS_PRIMITIVE_ISOLINES`(3) | `PAN_TESS_KERNEL_ISOLINE` | `panlib_tess_isoline` |
| `TESS_PRIMITIVE_TRIANGLES`(1) | `PAN_TESS_KERNEL_TRI` | `panlib_tess_tri` |
| `TESS_PRIMITIVE_QUADS`(2) | `PAN_TESS_KERNEL_QUAD` | `panlib_tess_quad` |

未指定 0 与 4 以上返回 `PAN_TESS_PARAMS_DOMAIN`。

## 划分换算

前端先把 SDK 的划分换算成 TGSI 的间隔属性，`tgsi_to_nir` 落成 NIR 的 `gl_tess_spacing`，本模块再落成 poly 的三档：

| SDK（`D3D11_SB_TESSELLATOR_PARTITIONING_*`） | NIR（`gl_tess_spacing`） | poly（`poly_tess_partitioning`） |
|---|---|---|
| `INTEGER`(1) | `TESS_SPACING_EQUAL`(1) | `POLY_TESS_PARTITIONING_INTEGER` |
| `POW2`(2) | `TESS_SPACING_EQUAL`(1) | `POLY_TESS_PARTITIONING_INTEGER` |
| `FRACTIONAL_ODD`(3) | `TESS_SPACING_FRACTIONAL_ODD`(2) | `POLY_TESS_PARTITIONING_FRACTIONAL_ODD` |
| `FRACTIONAL_EVEN`(4) | `TESS_SPACING_FRACTIONAL_EVEN`(3) | `POLY_TESS_PARTITIONING_FRACTIONAL_EVEN` |
| 未声明 | `TESS_SPACING_UNSPECIFIED`(0) | `POLY_TESS_PARTITIONING_INTEGER`（D3D 的缺省） |

4 以上返回 `PAN_TESS_PARAMS_SPACING`。SDK 的 `UNDEFINED`(0) 与保留值在外壳一路由翻译层回错，到不了这里。

## 输出拓扑换算

| SDK（`D3D11_SB_TESSELLATOR_OUTPUT_*`） | 声明的位 | `points_mode` | `isolines` | `ccw` |
|---|---|---|---|---|
| `POINT`(1) | `point_mode` 真 | 1 | 域是等值线时为 1 | 0 |
| `LINE`(2) | 不发属性，两位都是假 | 0 | 域是等值线时为 1 | 0 |
| `TRIANGLE_CW`(3) | `ccw` 假 | 0 | 域是等值线时为 1 | 0 |
| `TRIANGLE_CCW`(4) | `ccw` 真 | 0 | 域是等值线时为 1 | 域是三角或四边形时为 1 |

`UNDEFINED`(0) 与保留值在外壳一路由翻译层回错，到不了这里。

## 失败原因

| 状态 | 含义 | 打印的字符串 |
|---|---|---|
| `PAN_TESS_PARAMS_OK` | 换算成功 | `ok` |
| `PAN_TESS_PARAMS_DOMAIN` | 域未指定或保留值，没有内核 | `the declared tessellation domain has no kernel` |
| `PAN_TESS_PARAMS_SPACING` | 划分是保留值 | `the declared partitioning is out of range` |
| `PAN_TESS_PARAMS_OUTPUT_CP_COUNT` | 输出控制点数不在 1～32 | `the output control point count is out of range` |
| `PAN_TESS_PARAMS_PATCH_CONSTANTS` | 补丁常量槽数超过 32 | `the patch constant count is out of range` |

`pan_tess_params_status_str` 把状态换成上表的字符串，未知取值返回 `unknown reason`。日志由调用方写，含原因与不合法字段的取值。

## 预编译程序的参数

五个细分相关程序在主仓库 `mesa/pregen/libpan_shaders_v10.h`：

| 编号 | 程序 | 用途 | 本模块派发 |
|---|---|---|---|
| 52 | `panlib_tess_setup_indirect` | 间接绘制在 GPU 上算数量与分配各块 | 是（间接补丁绘制先派发它，`pan_csf.c` 的 `csf_launch_tess_vs_hull`） |
| 53 | `panlib_tess_prefix_sum` | 计数改成包含式前缀和，分索引缓冲，写输出绘制参数 | 是 |
| 54 | `panlib_tess_isoline` | 等值线域细分 | 是 |
| 55 | `panlib_tess_tri` | 三角域细分 | 是 |
| 56 | `panlib_tess_quad` | 四边形域细分 | 是 |

三个细分内核的派发宏收 `p`（`struct poly_tess_params` 的地址）与 `mode`（`enum poly_tess_mode`：`POLY_TESS_MODE_COUNT` 只数索引，`POLY_TESS_MODE_WITH_COUNTS` 按前缀和写索引），参数结构的偏移断言在同一个文件里。前缀和的宏收 `p`、`c_prims`、`c_invs` 与 `increment_stats` 四个参数[参考: mesa/pregen/libpan_shaders_v10.h:241-280]。

## 派发入口

两个函数（声明在 `pan_tess.h` 的按架构守卫段，实现在按架构编译的 `pan_csf.c`——中性库 `pan_tess.c` 不带 `-DPAN_ARCH`，`#if PAN_ARCH >= 10` 的段放进中性库会被整段排除；名字经 `GENX` 带架构后缀）：

```
void
GENX(panfrost_tess_launch_kernel)(struct panfrost_batch *batch,
                                  enum pan_tess_kernel kernel,
                                  enum poly_tess_mode mode, unsigned nr_patches,
                                  uint64_t params);

void
GENX(panfrost_tess_launch_prefix_sum)(struct panfrost_batch *batch,
                                      uint64_t params, uint64_t c_prims,
                                      uint64_t c_invs, uint32_t increment_stats);
```

| 参数 | 取值与来源 |
|---|---|
| `kernel` | `pan_tess_fill_static_params` 按域选出的 `PAN_TESS_KERNEL_ISOLINE`、`PAN_TESS_KERNEL_TRI`、`PAN_TESS_KERNEL_QUAD` |
| `mode` | `POLY_TESS_MODE_COUNT`（计数段）或 `POLY_TESS_MODE_WITH_COUNTS`（写域点与索引段） |
| `nr_patches` | 展开实例后的补丁总数（每实例补丁数乘实例数）；网格按每补丁一个线程、工作组宽 `PAN_TESS_KERNEL_WG_SIZE`（64）算 |
| `params` | `poly_tess_params` 的 GPU 地址；0 时不派发并写原因 |
| `c_prims`、`c_invs` | 裁剪统计的两个地址；没有几何着色器时由前缀和累加 |
| `increment_stats` | 0 不累加（后面接几何着色器时由几何链数，避免重复计数） |

网格与线程栈的取法见[设计](design.md)的"D11-TESS-TESS-DISPATCH 内核派发"。`nr_patches` 为 0 时内核入口直接返回，不派发：没有输入要细分。

## 代码位置

| 内容 | 位置 |
|---|---|
| 声明结构、内核与状态枚举、换算函数 | mesa `src/gallium/drivers/panfrost/pan_tess_params.h` |
| 驱动侧带进换算的入口 | mesa `src/gallium/drivers/panfrost/pan_tess.h`（含 `pan_tess_params.h`） |
| 三个域内核与前缀和的派发 | mesa `src/gallium/drivers/panfrost/pan_csf.c` 的 `panfrost_tess_launch_kernel`、`panfrost_tess_launch_prefix_sum`（按架构编译；三段的派发次序在 `csf_launch_tess_tessellator`，见[补丁派发链](../dispatch-chain/reference.md)） |
| 预编译程序的派发与线程栈 | mesa `src/gallium/drivers/panfrost/pan_precomp.c` 的 `panfrost_launch_precomp`、`emit_tls` |
| 单测 | mesa `src/gallium/drivers/panfrost/pan_tess_params_test.c` |
| 单测的注册（两处，默认 x64 档与开 gallium panfrost 的档） | `src/panfrost/lib/kmod/meson.build`、`src/gallium/drivers/panfrost/meson.build` |
| 参数结构与三个内核 | mesa 树的 `src/poly/tessellator.h` |
| 内核源（在 mesa 的 `vk-gts.t1-t10` 分支上） | mesa `src/panfrost/libpan/tessellation.cl` |
| 预编译程序、参数结构的偏移断言与派发宏 | 主仓库 `mesa/pregen/libpan_shaders_v10.h`、`libpan_shaders_v10.c` |
