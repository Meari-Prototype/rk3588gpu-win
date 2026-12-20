# 细分器内核与预编译的测试

本文件写细分器参数换算的单元测试、本机能核到什么程度，以及开发板上由哪些用例覆盖。取值与原因见[参考](reference.md)与[设计](design.md)。

- 文档号：`D11-TESS-TESS`。

## 单元测试

`pan_tess_params`（`src/gallium/drivers/panfrost/pan_tess_params_test.c`）。换算本身是 `pan_tess_params.h` 的静态函数，只依赖标准头、`compiler/shader_enums.h` 与 poly 的参数结构，单测直接包含它，与驱动用的是同一份。

CPU 参照是 gallium 的微软参考细分器（`src/gallium/auxiliary/tessellator/` 的 `tessellator.cpp` 与 `p_tessellator.cpp`）。Windows 档的 libgallium 只在带 LLVM 时编它们（`src/gallium/auxiliary/meson.build` 的 llvm 分支），主机单测因此把两份源直接编进测试目标。同一份参考实现也是 libpan 细分内核的来源，按它核对换出来的参数得出的索引数。

运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d11-tess-x64
```

x64 档注册在两处：`src/panfrost/lib/kmod/meson.build`（默认 x64 档不进 gallium panfrost 目录）与 `src/gallium/drivers/panfrost/meson.build`，套件 `panfrost`。末行是 `pan_tess_params_test: all checks passed`。

| 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| 布局 | `poly_tess_params` 的大小与八个字段的偏移 | 35 个字；`input_patch_size` 24、`output_patch_size` 25、`tcs_patch_constants` 26、`partitioning` 30、`points_mode` 31、`isolines` 32、`ccw` 33、`flip_v` 34 字，与 Vulkan 侧的单测同值；预编译产物换了结构时这里先失败 |
| 域选内核 | 三个域各一遍；未指定 0 与保留值 4、5、255、`0xFFFFFFFF` | 三角、四边形、等值线各落到自己的内核与 `isolines`；其余返回 `PAN_TESS_PARAMS_DOMAIN`，两个出参不改动 |
| 划分换算 | 未指定 0、等值 1、奇分数 2、偶分数 3；保留值 4、5、6、255、`0xFFFFFFFF` | 0 与 1 落整数划分，2 落奇分数，3 落偶分数；其余返回 `PAN_TESS_PARAMS_SPACING` |
| 输出拓扑 | 点、线、顺时针三角、逆时针三角四种声明 × 三角、四边形、等值线三种域 | `points_mode` 与声明一致；`isolines` 只随域；`ccw` 只在三角图元且不是点输出时为 1 |
| 输出控制点数 | 0～32 逐值；33、64、255、`0xFFFFFFFF` | 合法值原样落 `output_patch_size`（0 是 D3D11 功能规范第 22.3.19 节允许的"外壳不输出控制点"）；其余返回 `PAN_TESS_PARAMS_OUTPUT_CP_COUNT` |
| 与 PanVK 共用的纯函数（`src/panfrost/lib/pan_tess_draw.h`） | 划分换算的两种未指定缺省（整数、偶分数）× 四个枚举值与越界值 4；绕向的声明 × 域原点 × 点模式与等值线域；尺寸：4 控制点补丁、外壳步长 10 个字、8 个顶点 × 3 个实例，3 个顶点（不足一个补丁），`0xFFFFFFFF` 个补丁 × 2 个实例 | 未指定与越界落调用方给的缺省，其余与上面"划分换算"同；绕向是声明与域原点异或，点模式与等值线域恒不换；尺寸为 6 个补丁、外壳输出 240 字节、坐标分配表与计数各 24 字节、输出绘制参数 20 字节，不足一个补丁时 0 个补丁且不算失败，补丁数超过 32 位时报 `PAN_TESS_SIZE_PATCHES`、失败取值 8589934590 |
| 补丁常量数 | 0～32 逐值；33、64、255、`0xFFFFFFFF` | 合法值原样落 `tcs_patch_constants`；其余返回 `PAN_TESS_PARAMS_PATCH_CONSTANTS` |
| 失败不写出参 | 域、划分、计数各一条非法输入 | 出参保持调用前的值：内核是哨兵值，参数字段全 0 |
| 原因字符串 | 五个状态与一个未知取值 | 各有非空字符串；未知取值返回 `unknown reason` |

## 真实输入

换算结果交给 CPU 参照，按索引数与域点数核对。`tri integer 4`、`quad integer 4`、`quad integer 5.4` 三行的索引数取自开发板实测的输出绘制参数（其中 `quad integer 5.4` 那一笔是绘制级的点拓扑 `tess-point-equal`），来源是 [Vulkan 细分 › 测试](../../../vulkan/gs-tess-so/tessellation/testing.md)的"细分器输出快照的参照""四边形域的参照"两节；`tri integer 5.4` 一行是 Vulkan 侧记的 CPU 参照，两个分数划分的行按段数推导、不是实测；点输出拓扑的一行是探针在 WARP 上实测的每条记录数。

| 用例 | 域 | 划分 | 输出拓扑 | 级别 | 索引数 | 域点数 |
|---|---|---|---|---|---|---|
| `tri integer 4` | 三角 | 整数 | 三角形 | 4 | 72（开发板实测 `{72, 1, 0, 0, 0}`） | 19 |
| `quad integer 4` | 四边形 | 整数 | 三角形 | 4 | 96（开发板实测 `{96, 1, 0, 0, 0}`） | 25 |
| `quad integer 5.4` | 四边形 | 整数 | 三角形 | 5.4 | 216（开发板实测 `{216, 1, 0, 0, 0}`；那一笔是绘制级点拓扑，引擎侧 `points_mode=0`，索引数与三角形相同） | 49 |
| `tri integer 5.4` | 三角 | 整数 | 三角形 | 5.4 | 162（CPU 参照） | 不核 |
| `quad point 4` | 四边形 | 整数 | 点 | 4 | 25（WARP 实测记录数） | 25 |
| `isoline 4` | 等值线 | 整数 | 线 | 4 | 32（16 条线段） | 20 |
| `quad frac even 5.4` | 四边形 | 偶分数 | 三角形 | 5.4 | 216（偶分数 6 段，按段数推导，非实测） | 49 |
| `quad frac odd 5.4` | 四边形 | 奇分数 | 三角形 | 5.4 | 294（奇分数 7 段，按段数推导，非实测） | 64 |
| `quad integer 4 ccw` | 四边形 | 整数 | 逆时针三角形 | 4 | 96 | 25 |

整数划分把级别向上取整：5.4 取到 6 段，四边形域每边 6 段的索引数是 `2 × 6² × 3 = 216`。两个分数划分的段数由 Vulkan 侧测试文档的"级别与间隔的取值"一表给：级别 5.4 下偶分数是 6 段、奇分数是 7 段。域点数为 0 的一行只核索引数：三角域的参照在三边拼环时会补点，文档只给了级别 4 的 19 个。

四种输出拓扑、四个计数边界与两组保留值按 SDK 头逐值输入，每个取值落到 NIR 的哪个字段写在测试的逐组注释里（SDK 的 `D3D11_SB_TESSELLATOR_*` 与 NIR 的 `tess_primitive_mode`、`gl_tess_spacing`、`point_mode`、`ccw` 的对应）。

## 本机自测

| 项 | 判据 | 结果 |
|---|---|---|
| x64 单测 | `meson test` 0 失败，条数比改动前多一条（`pan_tess_params`） | `Ok: 102  Fail: 0  Skipped: 1` |
| 单测本身 | 末行 `pan_tess_params_test: all checks passed` | 通过 |
| 两个新编进测试目标的 C++ 源 | 0 警告 | 通过 |
| ARM64 用户态驱动 | 退出码 0、`FAILED 行：共 0`；改动文件 0 新警告（`pan_tess.c`、`pan_screen.c` 只有上游 `nir_builder.h` 的既有 `-Wmisleading-indentation`，与改动前同数；`pan_shader.c` 的上游 `NIR_PASS` 噪声与改动前同数） | 通过 |

## 派发入口

派发入口（`panfrost_tess_launch_kernel`、`panfrost_tess_launch_prefix_sum`）没有单测：它们要一个批次、一条命令流与能执行细分的设备，电脑上都没有。本机能核的只有编译：三种构建（ARM64、x64、x86 的 D3D 用户态驱动）里 `pan_tess.c` 都编过，且除上游 `nir_builder.h` 的既有警告外 0 警告。派发本身由开发板上的细分组验证（见下一节）。

派发入口依赖的两件事在本机也核不到，留给上板：一是线程栈的每核实例数（两侧都取每核最大线程数，见[设计](design.md)的"D11-TESS-TESS-DISPATCH 内核派发"）；二是三个内核与内核源码里工作组宽度的一致性（`PAN_TESS_KERNEL_WG_SIZE` 与 `tessellation.cl` 的 `PAN_TESS_PATCH_WG_SIZE` 同值，改了源码要同时改这里，本分支没有编译期的核对手段）。

## 开发板测试

换算本身没有独立的开发板用例：它产出的字段由细分器的执行结果体现。探针的细分组（[曲面细分 › 探针](../../validation/probe-tess-gs/README.md)）按三种域 × 四种划分 × 四种输出拓扑各画一遍，`tess_domain_so` 比对域坐标与记录数，`tess_winding` 比对绕向。域、划分或点模式换算错时，这些项会在记录数或画面的分区上体现出来。
