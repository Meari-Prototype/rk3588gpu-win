# 补丁的带索引、实例化与间接的测试

本文件写三种绘制形态的单测、探针与本机能核到什么程度。取值见[参考](reference.md)，理由见[设计](design.md)。

## 单元测试

三个目标：两个在 `src/gallium/drivers/panfrost/`（注册在 `src/gallium/drivers/panfrost/meson.build` 与 `src/panfrost/lib/kmod/meson.build`，用 `not with_gallium_panfrost` 避免同名注册两次），一个在前端（`d3d10umd_indir_draw`，只注册在 `src/panfrost/lib/kmod/meson.build`）。套件都是 `panfrost`。先编 `-Dbuild-tests=true` 的 x64 档再运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d11-tess-x64
` | 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| `pan_tess_chain_test` 的带索引 | 16 位与 32 位两种宽度同一笔绘制（起始索引 4、基准顶点 −2）；8 位一路的取法；基准顶点为负与 32 位全 1 的回绕；补丁表里的 `0xFFFF` 与 `0xFFFFFFFF` 两种取值、加与不加基准顶点 | 两种宽度给出同一张表（表项 2、3、4、5）；四个控制点的 z 和恰 18.0（探针判据的复算）；回绕按 32 位无符号；重启值原样加基准顶点（`0xFFFF` 加 −2 得 `0xFFFD`） |
| `pan_tess_plan_test` 的实例化 | 探针 `tess_inst` 的真实输入（四边形域、每实例 8 个顶点、每补丁 4 个控制点、实例数 3、起始实例 1）；同一形状改成单实例；实例数 0、1、2 与 3 | 每实例 2 个补丁、展开 6 个；软件顶点与外壳网格的实例维是 3；补丁数与各块字节数乘实例数；单实例时只有实例维与乘出来的字节数变；实例数 0 判 `NO_PATCHES` |
| `d3d10umd_indir_draw` 的对齐与范围 | 偏移 0、4、8、12、16 与 2、3、5、6、7、10、`0xFFFFFFFF`、`0xFFFFFFFC`；非索引要放 16 字节、索引要放 20 字节，各含恰好放下、差 1 字节、空缓冲、偏移等于缓冲大小 | 对齐先于范围判（既不对齐又越界回对齐）；边界的回绕用减法判，不出现回绕后放行 |

真执行绘制要批次、命令流与能执行细分的设备，电脑上都没有：GPU 取索引、`panfrost_tess_index_buffer` 与两条间接入口不在单测里执行，本机核的是索引缓冲三项的填法、计划与参数缓冲的判定。

## 真实输入

索引与实例的数取自探针在本机 WARP 的实测读数（[探针 › 曲面细分](../../validation/probe-tess-gs/testing.md)的实测表）。`-swdll -tess` 在本机整组记 SKIP（`CreateHullShader hr=0x8007000e`），三条的驱动侧路径在电脑上没有执行；开发板上的读数见本文件的验证记录。

| 子测试 | 负载 | 读数 |
|---|---|---|
| `tess_idx` | `DrawIndexed`，4 控制点补丁，起始索引 4、基准顶点 −2，16 位与 32 位索引各一遍（索引缓冲内容是 `e` 本身） | 两遍各 96 条记录，控制点 z 的和恰 18.0；两边排序后逐位一致 |
| `tess_inst` | `DrawInstanced(8, 3, 0, 1)` 与 `DrawIndexedInstanced` 同一参数：3 个实例、起始实例 1，逐实例值 20、30、40 经控制点进域输出 | 两个绘制各 576 条记录；起始实例使逐实例取数从槽 1 起；`NOTE` 读数 `val 20: pid 0..1, val 30: pid 0..1, val 40: pid 0..1` |
| `tess_indirect` | `DrawInstancedIndirect` 参数 `{8, 3, 0, 1}` 与 `DrawIndexedInstancedIndirect` 参数 `{8, 3, 0, 0, 1}`，参数由计算着色器经 UAV 写入（创建时不给初始数据，派发之后再画） | 四个绘制各 576 条记录；间接与同参数的直接绘制逐位相同，两边也一致 |

`tess_idx` 的 96 条与 `tess_inst`、`tess_indirect` 的 576 条同源：每实例 2 个补丁、四边形域整数划分因子 4（每补丁 96 条记录），3 个实例展开成 6 个补丁；`tess_idx` 只画 1 个补丁。

## 探针

进程里设 `RK_UMD_ALLOW=fl11probe.exe` 与 `RK_UMD_FL11=1`；本机只能对参照设备（`-warp`）验证探针自身。三项的判据都是两边排序后逐位一致，另加各自的细节：

| 子测试 | 判据 |
|---|---|
| `tess_idx` | 两个索引宽度各一遍，排序后逐位一致；每条记录的控制点 z 和恰 18.0（起始索引或基准顶点没生效时这个和会变） |
| `tess_inst` | 两个绘制各自与参照比、互相也比；起始实例的取数槽位逐值核（`NOTE` 那一行的 `pid` 范围）；补丁号逐实例从 0 起算 |
| `tess_indirect` | 间接与同参数的直接绘制在同侧逐位相同，两侧再互相比；参数真由计算着色器经 UAV 写入（`DRAWINDIRECT_ARGS` 不与结构化、原始视图的杂项组合） |

## 本机自测

| 项 | 判据 |
|---|---|
| x64 单测 | `meson test` 0 失败，条数不比改动前少 |
| 单测本身 | 末行 `pan_tess_chain_test: all checks passed`、`pan_tess_plan_test: all checks passed`、`d3d10umd_indir_draw: all checks passed (instance limit incl.)` |
| ARM64 用户态驱动 | 退出码 0、`FAILED 行：共 0`，改动文件 0 新警告 |
| 桌面合成的着色器重放 | 59 个 `.dxbc` 的 `bin_hash` 与基线逐条相同——索引的取法与加法和几何着色器路径共用一份，改一处两条路都受影响 |
| 几何着色器与流输出 | 现有单测与离线编译用例结果不变（着色器路径删掉了自己的索引取值、改调同一份共用函数） |
| 非补丁绘制 | 不进细分这一路：分流在 `panfrost_draw_vbo` 的入口按拓扑判，间接绘制的分流只多一条补丁拓扑的条件 |

## 读数怎么读

`NOTE tess_inst per-instance TW and pid range` 一行里的 `pid 4294967295..0` 不是补丁号的取值：探针按 TW 的三个值分桶统计补丁号范围，三个桶的最小值初值是 `0xFFFFFFFF`、最大值初值是 0，没有一条记录的 TW 命中 20、30、40 时两组初值都不更新，打印出来就是 `4294967295..0`。本机 WARP 上同一行是 `val 20: pid 0..1`，三个桶都有值（实测）。开发板上那一行因此说明的是逐实例值没有取到 20、30、40，不是补丁号从负一算起。

`tess_inst` 的记录数 1023 是流输出缓冲的整图元上限（16384 字节 ÷ 一条记录 16 字节 = 1024 条），不是这一笔画出来的记录数。真正的大小看绘制日志的 `tessellation input` 三个数：开发板上 `ninst=3` 的那一笔是 `10296 indices read back, 3432 primitives`，参照是 192 个图元（6 个补丁 × 每个补丁 32 个三角形）。查这一项先比图元数，记录数只在低于上限时才有意义。

## 记录数对不上时先看哪几个数

`tess_inst`、`tess_indirect` 的 `ninst=3 startinst=1` 那一笔在被测设备上是 `10296 indices read back, 3432 primitives`，参照是 192 个图元（6 个补丁 × 每个补丁 32 个三角形）。3432 与 192 的比值不是整数（3432 ÷ 192 = 17.875），按补丁平摊是每个补丁 572 个三角形；同一个四边形、全 4 因子的补丁在单实例时（`tess_idx`）给出 32 个三角形。两处相比，这不是"补丁数算多了十八倍"，而是每个补丁读到的因子与参照不同。

下一轮上板先核下面三个数，都在 `panfrost: tessellation draw #…` 这一行（每个外壳着色器至少留一行）：

1. `6 patches x 3 instances (start 1 of 3), per instance 2 patches`：补丁总数 6、每实例 2 个、起始实例 1。这一组对不上就是实例这一段的事，与因子无关。
2. `4 input control points`：每补丁控制点数，取上下文的 `patch_vertices`（拓扑 `4_CONTROL_POINT_PATCHLIST` 减 32）。它不是步长；对不上时是绘制入口或 `IaSetTopology` 的换算，与因子无关。
3. `tcs stride …`：外壳输出的每补丁**字节**步长（`hull->tess->output_stride`）。细分器按 `tcs_buffer + 补丁号 × 步长` 取因子，步长与外壳写下的那一份不同就会读到相邻补丁的数据。
4. `vertex grid 8 x 3`：软件顶点着色器的网格，8 个顶点乘 3 个实例。逐实例数据的取数偏移由起始实例给，网格里的第二个数是实例数。

四个数都对而图元数仍是 3432，就只剩"外壳写下的因子本身不对"一项。这一项**没有现成的读数**：外壳输出缓冲在批内存池里，地址由同一次交批里的外壳写、细分器读，CPU 侧读不到没交批的内容。这处读数已由 `RK_TESS_FACTORS=1` 实现：算数一遍交批并等完 GPU 之后，驱动读回 `tcs_buffer + 补丁号 × 步长` 的前六个 float（outer 的四个、inner 的两个），逐补丁打一行；判据是每个补丁的六个数都与外壳按常量缓冲写下的值相同（本探针是四个 4.0 加两个 4.0）。不同则问题在外壳写因子（`ShaderTGSI_hs.c` 的因子落点或 `poly` 的补丁偏移），相同则问题在细分器读因子。

**排除项：不是细分算法、也不是补丁数。** 单测 `pan_tess_params_test` 的 `quad integer 4` 一行用同一份 poly 细分器源码（CPU 参照）对 outer `[4,4,4,4]`、inner `[4,4]` 给出 **96 个索引、25 个域点**；`pan_tess_plan_test` 的实例化一行对探针 `tess_inst` 的真实输入给出 6 个补丁、每实例 2 个。两处与驱动侧的计划一致。因此板上每补丁 1716 个索引（10296 ÷ 6）不是补丁数或细分算法，而是细分器读到的六个因子不是 `[4,4,4,4]/[4,4]`。不根据推测修改；`RK_TESS_FACTORS` 的读数留待开发板取用。

`tess_cull` 同一形态可交叉核对：单实例、4 个补丁，因子 `0/-1/NaN/4` 只有第 4 个补丁该出 24 个图元（72 条记录），板上 `tessellation input` 是 `324 indices read back, 108 primitives`，即 4 个补丁都出了几何。这条与 `tess_inst` 的"每补丁因子不对"是同一条：不是实例展开，而是补丁号大于 0 时读到相邻补丁或未初始化区域的因子。

## 开发板测试

在开发板上按[探针 › 曲面细分](../../validation/probe-tess-gs/README.md)的 `-tess` 组验，进程里设 `RK_UMD_FL11=1`，判 `RESULT … fail=0 skip=0`。与本模块直接相关的是上表三项，另有两处只能上板核：

- 补丁表里的 `0xFFFF` 与 `0xFFFFFFFF`：探针没有这一笔（`tess_idx` 只画起始索引 4、基准顶点 −2），两值按 D3D 的规则落成普通索引，需另起一笔核对。
- 间接补丁绘制的 setup 内核与动态网格：本机没有能执行细分的设备，只在开发板上核（探针 `tess_indirect` 与同参数的直接绘制逐位相同）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-06 | 开发板，包 30.0.1106.355，`RK_UMD_FL11=1` | `tess_idx` 16 位索引第 0 条记录第 2 字不符；`tess_inst`、`tess_indirect` 记录数 1023，参照 576 |
| 2026-11-06 | 开发板，包 30.0.1106.1134，`RK_UMD_FL11=1` | `tess_idx` 16 位索引第 0 条记录第 2 字 `0x80`，参照 0；`tess_inst`、`tess_indirect` 记录数 1023，参照 576。`ninst=3` 的绘制日志是 3432 个图元，参照是 192 个；`NOTE` 的 `pid 4294967295..0` 是三个桶都没有记录命中（见[读数怎么读](#读数怎么读)），即逐实例值没有取到 20、30、40 |
| 2026-11-07 | 开发板，包 30.0.1107.944，`RK_UMD_FL11=1` | `tess_inst`/`tess_indirect` 仍是 1023 条（缓冲上限）、`tessellation input` 仍是 3432 个图元；`tess_primid` 是 864 个图元、2592 条记录（参照 432 条 = 6 个补丁各 24 个三角形）。摘要行 `6 patches x 2 instances… per instance 3 patches`、`6 patches x 3 instances… per instance 2 patches`、两条 `tcs stride 136/152` 与 `hull workgroups 3 x 2 / 2 x 3` 都与计划一致。`tess_inst` 的 `NOTE` 只剩 `val 20: pid 0..0`，`val 30/val 40` 仍是初值——写出的记录只带第一个实例的值。CPU 参照对全 4 的四边形补丁是 96 个索引，板上是每补丁 1716，排除"补丁数/算法" |
| 2026-11-07 | 开发板，包 30.0.1107.1908，`RK_UMD_FL11=1` | `tess_primid` 是 `dut 2592 / ref 432`；`tess_inst`、`tess_indirect` 仍是 `dut 1023 / ref 576`（1023 是缓冲上限），`tessellation input` 与上一轮相同；`tess_inst` 的 `NOTE` 是 `val 20: pid 0..0`、`val 30/val 40: pid 4294967295..0`。<br>`RK_TESS_FACTORS=1` 已实现（见"记录数对不上时先看哪几个数"第 4 条）；这一行读数不包含位置复制与因子读数的改动，条数与每补丁因子取下一次开发板读数 |
| 2026-11-08 | 开发板，包 30.0.1108.543，`RK_UMD_FL11=1` | `tess_inst`、`tess_indirect`、`tess_primid` 的流输出记录与参照一致：按下标写的细分因子改取 `.x` 广播后，每个补丁的因子都是 4 |
