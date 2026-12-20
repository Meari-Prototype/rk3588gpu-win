# 细分器内核与预编译的设计

本文件写细分器内核的来源与 gallium 一侧的参数换算。派发次序与段间等待归[补丁派发链](../dispatch-chain/README.md)。

- 文档号：`D11-TESS-TESS`。

## 内核与预编译产物

细分器是微软的 D3D11 参考实现，源码在 `src/poly/cl/tessellator.h` 的 `CHWTessellator`，按域分三个入口：等值线、三角、四边形。同一份实现给 Vulkan 细分用：libpan 的 `tessellation.cl` 把它连同前缀和与间接绘制 setup 包成五个内核，编译产物在主仓库的 `mesa/pregen/`（程序编号 52～56，只有架构 10 及以上有）[参考: src/panfrost/libpan/tessellation.cl:1-30]。

参数结构与派发宏随产物一起在 `mesa/pregen/libpan_shaders_v10.h`。每个细分内核收两个参数：`struct poly_tess_params` 的设备地址，与模式（只数每个补丁的索引数，或按前缀和写索引）[参考: mesa/pregen/libpan_shaders_v10.h:254-280]。

gallium 一侧不另有内核、不重新生成产物：本模块用主仓库那一份，构建时经 `pan-precomp-dir` 指到该目录。

## D11-TESS-TESS-PARAMS 参数换算

### 触发条件

每笔补丁绘制的计划阶段调 `pan_tess_fill_static_params`（`pan_tess_params.h`），入参是两个阶段建状态时记下的声明。

### 流程

1. 域选内核：等值线、三角、四边形各一个内核。未指定与保留值没有内核，返回原因。
2. 划分换算：NIR 的等值与未指定落整数划分，奇分数与偶分数各落自己的一档。2 的幂划分在前端已经落成等值，按整数划分细分，这里没有单独的一档。
3. 输出拓扑换算：点模式落 `points_mode`；等值线域落 `isolines`；逆时针三角落 `ccw`。
4. 计数的边界：输出控制点数取 0～32（0 是 D3D11 功能规范第 22.3.19 节允许的"外壳不输出控制点"），补丁常量槽数取 0～32，越界返回原因，不夹到邻近的合法值。

第 2、3 步与填字段的算式与 PanVK 共用一份纯函数（`src/panfrost/lib/pan_tess_draw.h` 的 `pan_tess_partitioning`、`pan_tess_winding_swap`、`pan_tess_fill_static_fields`）。两个驱动只在两处取值不同，作为参数传进去：划分未指定时的缺省（gallium 取整数，与 GLSL 的缺省 `equal_spacing` 相同；Vulkan 照 hk 取偶分数），域原点（gallium 恒为 UPPER_LEFT，Vulkan 可取 LOWER_LEFT，绕向与它异或）。
5. 填 `poly_tess_params` 的六个静态字段：`partitioning`、`points_mode`、`isolines`、`ccw`、`output_patch_size`、`tcs_patch_constants`。

### 输入与落点

| 输入（`struct pan_tess_declaration`） | 来源 | 落到的字段 | 取值 |
|---|---|---|---|
| `domain` | 外壳的 NIR `info.tess._primitive_mode`（真实管线的域着色器只声明域，外壳与域各声明一份，两边同值） | 选内核；`isolines` | 三角 1、四边形 2、等值线 3；未指定 0 与保留值拒绝 |
| `spacing` | 外壳的 NIR `info.tess.spacing` | `partitioning` | 等值 1 与未指定 0 → 整数划分；奇分数 2；偶分数 3 |
| `point_mode` | 外壳的 NIR `info.tess.point_mode` | `points_mode` | 0 或 1 |
| `ccw` | 外壳的 NIR `info.tess.ccw` | `ccw` | 只在三角图元上为 1 |
| `output_cp_count` | 外壳的 NIR `info.tess.tcs_vertices_out` | `output_patch_size` | 0～32 |
| `patch_constants` | 编外壳的计算变体时记下的布局：poly 改写之前外壳 NIR `patch_outputs_written` 的最高位序号（`util_last_bit`），与 PanVK 的 `panvk_tess_layout::nr_patch_outputs` 同一取法 | `tcs_patch_constants` | 0～32 |

外壳与域各声明一份。外壳的翻译末尾（`hs_emit_tes_properties` 传 `hull=true`）按外壳自己的声明发 `TGSI_PROPERTY_TES_PRIM_MODE`、`TGSI_PROPERTY_TES_SPACING`、`TGSI_PROPERTY_TES_POINT_MODE`、`TGSI_PROPERTY_TES_VERTEX_ORDER_CW`；`tgsi_to_nir` 对 `MESA_SHADER_TESS_CTRL` 与 `MESA_SHADER_TESS_EVAL` 都收这四个属性，`info.tess` 是两阶段共用的一组字段。真实管线的 `ds_5_0` 只声明域：`spacing`、`point_mode` 与 `ccw` 从外壳的 NIR 取，`domain` 两边是同一份。外壳没声明某项时不发该属性，NIR 保持未指定（`spacing` 与 `_primitive_mode` 为 0，两个位段为假）：划分的未指定按整数划分落位，域的未指定没有内核。

### 约束

- 只填由声明定死的字段。输入补丁顶点数、补丁数、因子与各类缓冲地址每笔绘制才定，由派发链填。调用方先把整份结构清零：细分器读的是整份结构，本函数之外的字段留旧值会让内核按上一笔的地址取数。
- 失败时两个出参都不改动。调用方丢弃这次绘制，把原因与不合法字段的取值写进日志；原因与取值的取法见 `pan_tess_params_status_str` 与 `pan_tess_params_fail_value`。拒绝只写结论时，开发板上要多执行一轮才能查到是哪一个声明不合法。
- 域不按三角域回退。内核选错时画出的图元与声明的域不符，比不画更难查。
- 未指定与保留值不同处理：外壳没声明域时是 NIR 的零值，没有内核，拒绝；划分的未指定按 D3D 的缺省取整数划分，等值线域不看间隔方式。
- `ccw` 只在三角图元上落位。点与等值线没有面朝向；这一位置 1 时域着色器按三角形交换顶点，线段与点的次序跟着变。
- 2 的幂划分没有单独一档，按整数划分细分，外壳不改因子。D3D11 的固定功能细分器同样把 2 的幂划分当作整数划分（微软参考细分器 `src/gallium/auxiliary/tessellator/tessellator.cpp` 的 `TessellateTriDomain`、`TessellateQuadDomain`），参照设备 WARP 的产出点数与整数划分相同。poly 的枚举里只有整数、奇分数与偶分数三个值。
- 输出控制点数与补丁常量数不夹值。前者决定外壳计算程序的工作组宽度与输出缓冲的步长，后者决定每个补丁的补丁常量区大小；夹值等于按另一套大小分配缓冲与派发。

### 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 换算放进头文件的静态函数，驱动与单测共用 | 电脑上没有能执行细分的设备；单测是本机唯一能核这条换算的途径，两份实现会分叉 | 只在驱动里写一份，单测另写一份替身：替身核的是替身自己 | `pan_tess_caps.h` 的判定同一做法 |
| 用域选内核，不用补丁控制点数或因子选 | 三个域是三个不同的内核，改了域就换程序；控制点数与因子每次绘制都可能不同，进不了程序的选择 | 按补丁大小合成一个内核：三个域的连接算法不同，合并等于把参考实现重写一遍 | `src/poly/cl/tessellator.h` 的三个入口 |
| 落成 `poly_tess_params` 的字段，不另设中间结构 | 内核按固定偏移读这个结构；多一层转换要跟着改两处 | 驱动侧另设参数结构，派发时逐字段复制：偏移与字段名各维护一份 | `[参考: src/poly/tessellator.h:31-105]` |
| 越界返回原因，不夹到合法值 | 两个计数都参与缓冲大小与派发网格的计算；夹值后画错的位置比建不成难查 | 夹到 32 或 1：绘制仍然发生，错在别处 | 建状态已经按 1～32 校验过，到这里还越界说明上游取值有误 |
| 绕向只在三角图元上落位 | 点与等值线没有面朝向，交换顶点只改点与线段的次序 | 原样传 `ccw`：点模式与等值线域下会改掉图元次序，探针比对不上 | Vulkan 侧的同一判定 [参考: src/panfrost/vulkan/panvk_cmd_tess_params.h:249-256] |

## D11-TESS-TESS-DISPATCH 内核派发

### 入口

两个函数（声明在 `pan_tess.h` 的按架构守卫段，实现在 `pan_csf.c`——按架构编译：包装要展开 `pan_precomp.h` 里随产物给出的派发宏，而中性的 `pan_tess.c` 不带 `-DPAN_ARCH`，`#if PAN_ARCH >= 10` 的段放进中性库会被整段排除，产物里没有符号。名字经 `GENX` 带架构后缀，`pan_csf.c` 按 v10、v12、v13 编三份，普通名字会在最终链接时撞成重复符号）：

| 入口 | 做什么 | 派发的程序 |
|---|---|---|
| `GENX(panfrost_tess_launch_kernel)(batch, kernel, mode, nr_patches, params)` | 按域选程序，派发一次细分器内核 | `panlib_tess_isoline`、`panlib_tess_tri`、`panlib_tess_quad`，各由 `mode` 分两种 |
| `GENX(panfrost_tess_launch_prefix_sum)(batch, params, c_prims, c_invs, increment_stats)` | 派发一次前缀和 | `panlib_tess_prefix_sum` |

`params` 是 `poly_tess_params` 的 GPU 地址，不是主机指针：内核按固定偏移整份读取这个结构。参数结构与派发宏集中在主仓库 `mesa/pregen/libpan_shaders_v10.h`，宏把字段按产物布局打包后交给 `panfrost_launch_precomp`；本模块与这一份产物同时换，不另写一份布局。`mode` 是 `enum poly_tess_mode`：`POLY_TESS_MODE_COUNT` 只数每个补丁的索引数，`POLY_TESS_MODE_WITH_COUNTS` 按前缀和写下的位置生成域点与索引。

### 网格

| 段 | 网格 | 为什么 |
|---|---|---|
| 三个域内核 | 每补丁一个线程，工作组宽度 64（`PAN_TESS_KERNEL_WG_SIZE`，与内核源码里的 `PAN_TESS_PATCH_WG_SIZE` 同值） | 每个补丁的细分互不相干，一个线程处理一个补丁；最后一个工作组多出来的线程由内核按 `p->nr_patches` 挡掉 |
| 前缀和 | 1×1×1 | 内核自己按 `p->nr_patches` 扫描计数，再由 0 号线程从 heap 分索引缓冲、写输出绘制参数 |

派发只给工作组数，组内线程数编在预编译程序里。`nr_patches` 是展开实例后的补丁总数（每实例补丁数乘实例数），与 Vulkan 侧直接绘制第 3、5 段同一个数；0 个补丁不派发，因为没有任何输入要细分，绘制本身也没有输出。

### 线程栈

线程栈不在这两个入口里算。`panfrost_launch_precomp` 调 `pan_precomp.c` 的 `emit_tls`：按预编译程序信息里的 `tls_size` 与 `wls_size` 编一份 `LOCAL_STORAGE` 描述符，线程栈向本批次的 scratchpad 取（`panfrost_batch_get_scratchpad`）。三角形域内核的 `tls_size` 是 3600 字节、四边形域 6032 字节，按 16 字节对齐取 2 的幂后是每线程 4 KiB 与 8 KiB；等值线、前缀和与间接绘制 setup 不用线程栈[参考: mesa/pregen/libpan_shaders_v10.c 各程序数组开头的 `pan_shader_info`]。

**与 Vulkan 侧相同**：每核 TLS 实例数取 `pan_query_thread_tls_alloc`，它返回 `max_tls_instance_per_core`，WDDM 后端把这个字段设为每核最大线程数（`pan_wddm_kmod.c` 的 `wddm_dev_query_props`），故取 2048[参考: src/panfrost/lib/kmod/pan_wddm_kmod.c:630]。Vulkan 侧的 `emit_tls` 取同一个值，硬件按这个数分区的开发板实测见[细分的设计](../../../vulkan/gs-tess-so/tessellation/design.md)的"VK-GTS-TESS-TLS 细分器的线程栈"一节。

在开发板上运行细分组时，若出现读线程栈的页错误，先用 Vulkan 侧的办法（`panvk_tls_locate` 的换算步骤）判断是分区还是内核算错偏移。

**批次大小**：细分链的三段都在写入绘制之前的计算段，绘制侧的 scratchpad 按 `batch->stack_size` 取（`pan_cmdstream.c` 的 IDVS 绘制入口）。派发链在派发这三个内核之前要把它们的 `tls_size` 一并计入批次的大小（对照几何着色器那几段程序的做法，`pan_cmdstream.c` 的 GS 绘制入口按 `progs[]` 逐个取最大值）；否则先建的小块会让后面的请求触发断言。本模块只提供派发，不改批次的大小。

### 段间等待

派发入口不插屏障：上一段写完、下一段读同一块缓冲之间的等待与缓存维护由派发链按 `csf_xfb_barrier` 的口径补（细分器计数之后的前缀和、前缀和之后的写域点、写域点之后的 rast 各一处）。放在派发入口里会把屏障插到链首之外的位置，也会让同一段在链里被跳过时留下多余的等待。

### 失败与越界

| 情况 | 处理 | 日志写出 |
|---|---|---|
| `params` 为 0（没有可用的参数缓冲） | 不派发 | 内核名或"前缀和"、模式、补丁数 |
| `mode` 超出 `POLY_TESS_MODE_WITH_COUNTS` | 不派发 | 内核名、模式取值与合法取值 |
| `kernel` 没有对应的预编译程序 | 不派发 | 内核编号、模式、补丁数 |

同一原因只在头 16 次与之后每 64 次写一行。写原因的理由与建状态处相同：开发板测试串行进行，日志只写结论时，要多上板一轮才能查到是哪个内核、哪个取值。

### 与 Vulkan 细分的关系

内核与产物归 Vulkan 细分那一支：本模块用同一份产物（`mesa/pregen/pregen-info.txt` 的 mesa 行，共五个程序）。参数结构变动时，本模块打包的字段会与内核读的偏移不一致，表现为画错，而不是无法编译；需与产物同步，本分支不另写一份布局。点模式与绕向怎么落到绘制图元见[域着色器绘制](../ds-draw/design.md)的“输出拓扑与绕向”：细分器按自己的顺时针次序写三角形的索引，硬件那一侧由面朝向位补这一次换序。
