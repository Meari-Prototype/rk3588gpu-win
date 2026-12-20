# 细分模拟的参考

本文件写细分两个阶段从驱动取值的接口：图形 sysval 的字段、`*_poly` 内部指令的对应、`poly_tess_params` 的填法与地址布局、两阶段的资源表与推常量、动态补丁控制点数的来路；另写丢弃日志。三段怎么分工、外壳与域着色器编成什么见 [design.md](design.md)。

- 文档号：`VK-GTS-TESS`。

## 1. 图形 sysval 的字段

外壳与域着色器都从图形 sysval 取值，即使外壳着色器编成计算程序、域着色器的软件变体也编成计算程序。新增字段在 v10 下位于 `struct panvk_graphics_sysvals` 的 `poly` 子块末尾（`vertex_params`、`geometry_params` 之后）[参考: src/panfrost/vulkan/panvk_shader.h:178-188]，后面 `stat_query`、`rast`、`viewport_array` 等字段的 FAU 偏移因此各后移一个字。这些着色器由驱动在运行时编译，与旧版程序的偏移不一致不构成兼容问题。

| 字段 | 大小 | 用途 | 谁填 |
|---|---|---|---|
| `poly.tess_params` | 8 字节 | `poly_tess_params` 的 GPU 地址：poly heap、补丁坐标、外壳输出缓冲、计数、索引缓冲、统计地址与补丁信息 | 直接绘制由驱动在命令缓冲内存里填好参数后写这个字段；间接绘制由 setup 内核填的那一份同一地址字段 |

字段定义见 `panvk_shader.h` 的 `struct panvk_graphics_sysvals` [参考: src/panfrost/vulkan/panvk_shader.h:178-188]。直接绘制时，`cmd_tess_upload_direct_params` 在写完参数缓冲之后把地址写进 `state.gfx.sysvals.poly.tess_params`；随后 `prepare_tess` 按这个值打包两阶段的推常量 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:892；src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:745-790]。

## 2. `*_poly` 内部指令的对应

| 内部指令 | 降低成 |
|---|---|
| `load_tess_param_buffer_poly` | `poly.tess_params` |
| `load_ro_sink_address_poly` | 常数 `PAN_SHADER_OOB_ADDRESS`，即 `0x8000000000000000` |
| `ro_to_rw_poly` | 原样返回源地址 |

`load_tess_param_buffer_poly` 在驱动的 sysval 降低里换掉（`panvk_vX_shader.c` 的 sysval 降低），后两条在通用降低里处理（`panvk_nir_lower_poly_intrinsics`）。

补丁相关的取数不是单独的 sysval：`gl_PatchVerticesIn`、`gl_TessCoord`、`gl_PrimitiveID`、`gl_TessLevelOuter` 与 `gl_TessLevelInner` 由 poly 的 `poly_nir_lower_tcs` / `poly_nir_lower_tes` 改成对参数缓冲的全局读写。外壳着色器读 `input_patch_size`，域着色器读 `output_patch_size`；补丁坐标读 `patch_coord_buffer` 加 `coord_allocs` 里的偏移 [参考: src/poly/tessellator.h:31-105]。因此驱动只接一条地址，补丁控制点数本身由驱动填进参数缓冲。

## 3. `poly_tess_params` 的填法

结构见 `src/poly/tessellator.h`：34 个 4 字节字，字段按字排 [参考: src/poly/tessellator.h:104-105]。驱动在 `panvk_cmd_tess_params.h` 的 `panvk_tess_fill_direct_params` 里按直接绘制的数量计算字段与四块缓冲的尺寸（尺寸核对、划分、绕向与静态字段的算式与 gallium 驱动共用 `src/panfrost/lib/pan_tess_draw.h`；Vulkan 自己只加补丁控制点数为 0、没有外壳着色器两条拒绝，划分未指定取偶分数），`csf/panvk_vX_cmd_gs.c` 的 `cmd_tess_upload_direct_params` 再分配内存并填地址 [参考: src/panfrost/vulkan/panvk_cmd_tess_params.h:165-259；src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:804-912]。填法按 Asahi 的 Vulkan 驱动（`src/asahi/vulkan/hk_cmd_draw.c` 的 `hk_upload_tess_params`）[参考: src/asahi/vulkan/hk_cmd_draw.c:1244-1322]。

| 字段 | 直接绘制的取值 |
|---|---|
| `heap` | 设备级 poly heap 描述符的地址 |
| `patch_coord_buffer` | poly heap 的起点：每个补丁的域点由细分器从堆里分，读的时候按这个基址加 `coord_allocs` 里的偏移 |
| `coord_allocs` | 命令缓冲内存里每补丁一个 u32 |
| `out_draws` | 命令缓冲内存里一份五个字：数量、实例数、首个索引、顶点偏移、首个实例，本路径的顶点偏移写 0。细分前缀和写这一份 |
| `tcs_buffer` | 命令缓冲内存里每补丁一段，步长是 `tcs_stride_el` 个字 |
| `counts` | 命令缓冲内存里每补丁一个 u32；细分器先写数量，前缀和那一步就地改成前缀和 |
| `index_buffer` | 由细分前缀和从 poly heap 分，驱动不填 |
| `statistic` | 细分求值着色器调用（域着色器调用）计数器的地址；没有活动的统计查询，或活动的查询池没启用 `TESSELLATION_EVALUATION_SHADER_INVOCATIONS_BIT` 时为 0，细分器不累加 |
| `tcs_per_vertex_outputs` | 外壳着色器的逐顶点输出位图 |
| `tess_level_outer_default`、`tess_level_inner_default` | 0。Vulkan 没有细分级别缺省值，那是 OpenGL 的 |
| `input_patch_size` | 动态图形状态里的 `patchControlPoints` |
| `output_patch_size` | 外壳着色器的 `layout(vertices = N) out` |
| `tcs_patch_constants` | 补丁常量占的槽数 |
| `patches_per_instance` | 顶点数 ÷ 补丁控制点数 |
| `tcs_stride_el` | 外壳输出缓冲每补丁的步长，按 4 字节字；就是输出布局的字节步长 ÷ 4 |
| `nr_patches` | 每实例补丁数 × 实例数 |
| `partitioning` | 等距间隔取整数，分数奇数取对应值，其余（含未指定）取分数偶数 [参考: src/panfrost/vulkan/panvk_cmd_tess_params.h:146-160] |
| `points_mode` | 域着色器声明 `point_mode` 时 1 |
| `isolines` | 域是等值线时 1 |
| `ccw` | 不是点、也不是等值线时，取域着色器的绕向并按域原点翻转一次（`VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT` 时翻转）；点与等值线不读写向，取 0 [参考: src/panfrost/vulkan/panvk_cmd_tess_params.h:254-256] |

命令缓冲内存里按下列次序分四块，尺寸都以「每实例补丁数 × 实例数」为基数：

| 缓冲 | 大小 |
|---|---|
| 外壳输出缓冲 | 补丁数 × `tcs_stride_el` × 4 |
| 坐标分配表 | 补丁数 × 4 |
| 计数 | 补丁数 × 4 |
| 输出绘制参数 | 5 × 4 |

乘积先按 64 位算。任一项或四项之和超过 32 位时丢弃这次绘制并限次写日志，原因字符串见第 6 节。补丁控制点数为 0、外壳输出补丁顶点数为 0（没有外壳着色器的布局）时同样丢弃。

Vulkan 允许管线里只有域着色器，外壳着色器是可选的。只有域着色器的管线在本次实现里丢弃并写原因：没有外壳着色器时，它的信息与输出布局取零值，`output_patch_size` 因此为 0，`panvk_tess_fill_direct_params` 返回 `PANVK_TESS_DIRECT_OUTPUT_PATCH_SIZE`，日志写 `output patch size is zero`。

## 4. 资源表与推常量

两个阶段各绑一份资源表与推常量。外壳着色器只有一个变体；域着色器有硬件与软件两个变体，两者共用一张资源表（描述符降低在 poly 降低之前只做一次，两个变体的收集结果相同）。

| 项 | 外壳着色器 | 域着色器 |
|---|---|---|
| 资源表 | `gfx.tcs.desc.res_table` | `gfx.tes.desc.res_table`，两个变体共用 |
| 推常量 | `gfx.tcs.push_uniforms` | `gfx.tes.push_uniforms[变体]`：硬件变体是 0、软件变体是 1 |
| 驱动集（资源表第 0 项） | 哑采样器在 0 号、动态缓冲从 1 号起 | 同左 |
| 写进哪个 FAU 寄存器 | 不写：外壳着色器作计算程序派发，推常量地址由派发时给 | 硬件变体写 `VERTEX_FAU`（它就是 IDVS 的顶点阶段）；软件变体作计算程序派发，地址由派发时给 |

推常量每绘制重打包。参数缓冲地址与统计地址每绘制都变，缓存地址没有意义；打包按变体上的 `is_poly_tcs` / `is_poly_tes` 选图形 sysval 与各自的槽，不按 `info.stage` 选（外壳与域着色器的软件变体的 `info.stage` 是计算）。一段程序实际用到的 sysval 加用户推常量不超过 64 个 FAU（`FAU_WORD_COUNT`），超过时构建里的断言报错 [参考: src/panfrost/vulkan/panvk_vX_shader.c:62、:816-821]。

有细分、没有几何着色器时，硬件顶点阶段是域着色器的硬件变体：`VERTEX_SRT` 取域着色器的资源表，`VERTEX_POS_SPD` / `VERTEX_VARY_SPD` 取硬件变体的 SPD，`VERTEX_FAU` 取硬件变体那一份推常量 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:2363-2383]。画点还是画三角形按合并后的点模式判 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:454-466]。

## 5. 动态补丁控制点数与能力耦合

补丁控制点数是动态状态，不在着色器里。驱动的取值路径有三段：

1. `panvk_cmd_tess_params.h` 从 `vk_dynamic_graphics_state.ts.patch_control_points` 取数，填 `poly_tess_params::input_patch_size`（外壳着色器读）与 `patches_per_instance`（细分器与派发链用来算补丁数）。
2. 域着色器的 `gl_PatchVerticesIn` 读 `output_patch_size`，与输入补丁大小无关。
3. 每实例补丁数 = 顶点数 ÷ 补丁控制点数，供后面的派发网格与统计使用。

能力位 `extendedDynamicState2PatchControlPoints` 与细分一起报（`has_gs`：v10 且 `RK_VK_GS` 不为 0 时为 true）[参考: src/panfrost/vulkan/panvk_vX_physical_device.c:610]，应用可以用 `vkCmdSetPatchControlPointsEXT` 改补丁控制点数。驱动每一次绘制都从动态图形状态取当前值，取值路径与参数填法不依赖管线里的静态值，因此打开这一位不用另做。

## 6. 日志行

绘制被丢弃时的日志以 `panvk: tessellation draw on command buffer <地址> skipped:` 开头，直接与间接绘制共用这一条前缀，写原因字符串与字段取值，同一原因前 4 次、之后每 1024 次写一行，行末 `#N of this kind` 是这种原因的第几次；只有间接绘制的 `indirect draw state` 分配失败一行以 `panvk: indirect tessellation draw on command buffer <地址> skipped:` 开头 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:1474-1568；src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4643-4657]。

| 原因字符串 | 含义 |
|---|---|
| `patch control points is zero` | 动态状态里的补丁控制点数为 0 |
| `output patch size is zero` | 外壳着色器的输出补丁顶点数为 0；管线里没有外壳着色器时也落到这一条 |
| `patch count exceeds 32 bits` | 每实例补丁数 × 实例数超过 32 位 |
| `TCS output buffer size exceeds 32 bits` | 外壳输出缓冲的字节数超过 32 位 |
| `coordinate allocation or count buffer size exceeds 32 bits` | 坐标分配表或计数缓冲的字节数超过 32 位 |
| `total tessellation parameter block size exceeds 32 bits` | 四块之和超过 32 位 |
| `the poly heap could not be created` | 设备级 poly heap 无法创建；行里另有堆大小与初始化返回值 |
| `command buffer memory allocation failed` | 命令缓冲内存分不出来；行里另有哪一块（`tessellation buffers`、`poly_tess_params`、`software vertex output buffer` 或间接绘制的 `indirect draw state`）与请求的字节数 |
| `shader state preparation failed` | 间接绘制里软件顶点着色器的资源表或推常量准备失败；行里另有哪一块（`software vertex resource table` 或 `software vertex push uniforms`）与返回码 |

前几种原因的行里另有 `vertices`、`instances` 与 `value`：前两个是这次绘制的顶点数与实例数，`value` 是出问题的那一项的 64 位取值。分配失败与间接绘制的几行没有这三项，字段按各自的行。poly heap 的溢出与细分器中止另见[排障](../geometry/troubleshooting.md)。

间接绘制同时有细分与几何着色器不在上面的表里：这类绘制不丢弃，细分派发链的第 5 段之后接几何链，应用的、内部直通的与多边形模式的几何着色器都接这一条，因此没有对应的原因行 [参考: src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c:4707-4747；src/panfrost/vulkan/csf/panvk_vX_cmd_gs.c:2860-2888]。
