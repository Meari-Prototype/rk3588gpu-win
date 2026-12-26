# 管线统计查询的测试

本文件写管线统计在电脑上的测试程序、单测、开发板上的一致性测试判据与验证记录。

- 文档号：`VK-GTS-STATS`。

## 测试程序 vkgeom 的 -stats 组

`mesa\tests\vkgeom\vkgeom.c` 的 `-stats` 组共 8 项 `TEST`。`-xfb` 选变换反馈组，`-stats` 选统计组；不给选择开关时运行全部已实现的组。命令与选择开关的完整说明见[几何着色器模拟的测试](../geometry/testing.md)。

Vulkan 的 `VkQueryPipelineStatisticFlagBits` 一共 11 位：输入装配顶点、输入装配图元、顶点调用、几何调用、几何图元、裁剪调用、裁剪图元、片元调用、细分控制着色器补丁数、细分求值着色器调用、计算调用。`-stats` 组把前 8 位与计算调用位逐位各单独打开一次，再把这 9 位全部打开一次；细分两位由 `-tess` 组的 `tess-stats` 覆盖（见下面"细分的两个计数器"）。每条结果里的计数器按位的次序排列，逐位打开时一条结果只有 1 个 `uint64`，全部打开时一条结果有 9 个。

| 项 | 覆盖什么 | 判据 |
|---|---|---|
| `stats-ia` | 不带索引的三角形列表，1 个实例与 2 个实例各一次 | 输入装配顶点与图元按精确值判：3 个顶点、1 个图元；2 个实例是 6 个顶点、2 个图元 |
| `stats-heavy-first` | 同一渲染通道里先画一次 100000 个实例的三角形（不开查询；顶点着色器按实例号右移，只有最后一个实例落进画布左上，红色），再开输入装配两位的查询画一个绿色三角形。开着输入装配统计时 PanVK 在每次绘制之前往顶点/分块命令流上发一个计数内核，本项核对它之前的重绘制在片元阶段开始前已全部分块 | 两个三角形都按"到三条边都 ≥1 像素"逐像素判，其余是清屏色；查询按精确值：3 个顶点、1 个图元。红色三角形缺失或残缺说明分块没做完片元阶段就开始了 |
| `stats-index` | `UINT16` 三角形条带带图元重启（8 个索引、1 个重启值）；`UINT32` 三角形列表（6 个索引） | 精确值：条带是 7 个顶点、3 个图元（重启值不计）；列表是 6 个顶点、2 个图元 |
| `stats-index-u8` | `UINT8` 索引的三角形列表 | 精确值：3 个顶点、1 个图元 |
| `stats-gs` | 2 个输入三角形，几何着色器每个发 1 个三角形 | 输入装配两项按精确值；顶点调用、几何调用、几何图元、裁剪调用按范围 |
| `stats-fs` | 2 个 12×12 的三角形 | 顶点调用按 6～64 判；片元调用的下界是"内缩 1 像素"的覆盖像素数（72），上界是两个包围盒的 4 倍 |
| `stats-cs` | 计算管线派发 1 个工作组 × 64 线程 | 精确值 64 |
| `stats-bits` | 9 个统计位逐位各一个查询池，再全部打开一次；每次的工作负载是 2 个三角形（带几何着色器）加 1 个工作组 | 逐位与全部打开都按下面那张范围表判；全部打开时另打一行 9 个实测值 |

范围表（`stats_check`）：

| 计数器 | 范围 | 为什么不是精确值 |
|---|---|---|
| 输入装配顶点、输入装配图元 | 精确值 | 规范定义得明确，重启值不计入顶点 |
| 顶点调用 | 6～64 | 实现可以为越界线程或多执行的顶点多调用几次 |
| 几何调用、几何图元 | 2～32、2～64 | 每个输入图元一次调用、每次发 1 个图元；实现可以多算 |
| 裁剪调用、裁剪图元 | 2～256 | 一个图元进裁剪时可以分成多个裁剪调用 |
| 片元调用 | 1～16384 | 含辅助调用，只在图元边缘多几个；上界取整幅 64×64 的 4 倍 |
| 计算调用 | 精确值 64 | 工作组数 × 工作组大小 |

电脑上的实测：

- NVIDIA GeForce RTX 4070 SUPER 的 `stats-bits` 一行是 `ia 6/2 vs 6 gs 2/2 clip 2/2 fs 132 cs 64`，`stats-fs` 是 `vertex invocations 6, fragment invocations 156 (covered pixels 72)`。
- Intel UHD Graphics 770 的 `stats-bits` 一行是 `ia 6/2 vs 6 gs 2/2 clip 2/2 fs 168 cs 64`，`stats-fs` 是 `vertex invocations 6, fragment invocations 168 (covered pixels 72)`。

片元调用两台设备不同（132 与 168），说明这一项只能按范围判。

`stats-ia`、`stats-index`、`stats-gs`、`stats-fs` 的查询在渲染通道里开与关；`stats-cs` 与 `stats-bits` 的计算部分在渲染通道外开与关。管线统计查询池每次用完就删，下一次新建，不做复用。

## 细分的两个计数器

细分两位不在 `-stats` 组里，由 `-tess` 组的 `tess-stats` 覆盖（`mesa\tests\vkgeom\vkgeom.c` 的 `run_tess_stats`）：

| 项 | 覆盖什么 | 判据 |
|---|---|---|
| `tess-stats` | 两次查询：第一次 1 个补丁、级别 1；第二次 2 个补丁 × 2 个实例、级别 4 | 外壳补丁数按精确值：1 与 4（第二次乘了实例数）；域着色器调用数按范围：3 与 60 的 1～4 倍（规范允许实现多执行） |

这一项同时判两条链的地址与数量：第一次只有一个实例，第二次有两个实例，外壳补丁数只有乘了实例数才是 4。间接绘制的两项没有单独的用例；`tess-indirect` 只判画面。

## 能力与跳过

| 缺什么 | 结果 |
|---|---|
| `pipelineStatisticsQuery` 特性 | 8 项全记 `skip`，原因写 `pipelineStatisticsQuery is missing` |
| `VK_EXT_index_type_uint8` 或 `indexTypeUint8` | 只跳过 `stats-index-u8` |
| `geometryShader`（`stats-gs` 与 `stats-bits` 的负载带几何着色器） | 只跳过 `stats-gs`、`stats-bits` |

## 单测

`panvk_nir_lower_poly` 的单测覆盖两处：

- 统计地址：11 个计数器逐位单独打开、两位一起打开、全部打开各算一遍，核对压缩寻址。`api_gs` 为 0 时只有几何调用与几何图元两项指汇点，裁剪两项的地址不变。
- 片元调用：同一个片元着色器在能力打开与不打开时各编一遍。打开时多一条原子加与一条取 `sample_mask_in`；不打开时二进制与起点逐字节相同，单测里存了那 128 字节的原文。

用例在 `<mesa 源码树>\src\panfrost\vulkan\tests\panvk_nir_lower_poly_test_gs.c`，片元着色器的源码在 `tests\poly_shaders\fs_stats.frag`，编出的 SPIR-V 在 `tests\poly_shaders\fs_stats.spv`。

`panvk_query_pool_create` 的单测（`src\panfrost\vulkan\tests\panvk_query_pool_create_test.c`）经离线设备调用驱动的 `CreateQueryPool`，核对拒绝创建时返回 `VK_ERROR_VALIDATION_FAILED`、不交出池子句柄。输入：`pipelineStatistics` 为 0；驱动不支持的三位（任务着色器 `0x800`、网格着色器 `0x1000`、簇剔除着色器 `0x2000`，取值见 `vulkan_core.h`）各单独请求一次；支持的全部位加任务着色器一位。

`panvk_query_copy` 的单测（`src\panfrost\vulkan\tests\panvk_query_copy_test.c`）核对复制结果的布局（`panvk_query_copy.h`），遮挡、图元生成与流输出查询共用这份布局：

- 四个结果标志位（64 位、等待、可用位、部分结果）的 16 种组合，各配 1、2、3、5、11 个结果，核对字宽、可用位的偏移、要不要读与写可用位、结果值是否只在可用时写。
- 按布局写出的目标缓冲与按规范直接写出的逐字节相同；目标缓冲先填 `0xff`，没写到的字节保持 `0xff`。
- 一致性测试的形状：`reset_before_copy`（64 位加可用位，每条 16 字节，目标偏移 0 与 16，步长 16 与 0）复位后可用位整个 64 位字为 0、结果值不写；`multiple_queries` 的三种失败形状（步长 0 带目标偏移；部分结果 2 条，第 2 条从未开始）。
- 一批的条数：每种标志位、1～11 个结果与 17 种步长，最后一条的写入偏移不超过 32767，再多一条就超出或已到暂存寄存器上限；步长 4096、每条 1 个寄存器时是 8 条。

图元生成查询的单测在 `panvk_cmd_gs_params` 里（`src\panfrost\vulkan\tests\panvk_cmd_gs_params_test.c`），核对 `panvk_cmd_gs_params.h` 的三个纯函数。输入取一致性测试 `vktPrimitivesGeneratedQueryTests.cpp` 的取值：每次绘制 32 个图元，流输出缓冲只放得下 29 个，流号 0 与 1。

| 用例 | 核对什么 |
|---|---|
| `test_prims_generated_source` | 计数来源：没开查询、只有顶点着色器（含内部直通与多边形模式几何着色器）、只有细分、应用的几何着色器、细分加应用的几何着色器，各配 0 号流、非 0 流与两个流都开。另核换算：10 种拓扑按一致性测试给的顶点数都换算成 32 个图元，细分器输出的 96 个索引按三角形换算成 32 个 |
| `test_gs_count_needed` | 几何着色器不带流输出、没开统计时，图元生成查询从 poly 的计数器取数就要发记账三段；走另两种来源时不为它发；原有的流输出、几何统计、裁剪统计三项照旧 |
| `test_prims_counter_plan` | 一个流的计数器接到哪里：都没开指汇点，只开一种直接指报告，两种都开经计数槽。再按命令流的步骤在主机内存里走两个序列：同一个流上两种查询、两次绘制，两份报告都是 64、写入数 29、槽回到 {0, 1}；图元生成查询在 0 号流、流输出查询在 1 号流、五次绘制，图元生成 160、两条流输出查询需要的图元数各 32，不经槽 |

把三个纯函数改回"有几何着色器也按输入拓扑估算、记账三段不为查询而发、两种查询同流时计数器只指流输出报告"时，这三个用例共 8 处判定失败。

poly heap 描述符单元的分发与清零的单测在 `panvk_poly_heap` 里（`src/panfrost/vulkan/tests/panvk_poly_heap_test.c`），核对 `csf/panvk_poly_heap.h` 的两个纯函数：首次用到 heap、`force` 的每次绘制与已用过的绘制，在主命令缓冲与次级命令缓冲上各要不要分单元、在哪儿清零；再按驱动的 `uses_poly_heap` 与 `poly_heap_cell` 走一遍"次级命令缓冲里开查询并直接绘制 → 主命令缓冲执行它"，核对结束录制不报 `VK_ERROR_OUT_OF_DEVICE_MEMORY`、清零落在次级的单元上。它只覆盖状态机一层，`cmd_reset_poly_heap_cell` 发出的命令流与板上执行要上板验（一致性测试的 `concurrent.pgq_secondary_cmd_buffers.*` 就是这一层）。把 `panvk_poly_heap_init_plan` 改回"次级不分单元"时，这个用例 7 处判定失败。

## 一致性测试

图元生成查询的一致性测试是 `dEQP-VK.transform_feedback.primitives_generated_query.*`。开发板上的判据：

| 组 | 用例 | 判据 |
|---|---|---|
| 顶点着色器与细分 | `get.queue_reset.32bit.{vert,tese}.*` 中以 `.single_draw.pqg_first.after` 结尾的 112 条 | 没有 `Fail`、`Crash` |
| 应用的几何着色器 | `get.queue_reset.32bit.geom.*` 中以 `.pgq_0.single_draw.pqg_first.after` 结尾的 80 条 | 同上 |
| 与其它查询同时活动 | `concurrent.*` 400 条 | 同上；其中 `pgq_secondary_cmd_buffers.*.draw` 的 40 条（次级命令缓冲里开查询并直接绘制）按 `Pass` 判 |

`dEQP-VK.query_pool.*` 在开发板上的判据（运行方法见[一致性测试](../../../testing/conformance/cts/README.md)，不装包换驱动的办法见[排障](troubleshooting.md)的"在开发板上换用自己编的驱动"）：

| 组 | 用例 | 判据 |
|---|---|---|
| 复位后复制 | `statistics_query.reset_before_copy.*` 中没报"不支持"的 1,200 条，加 `statistics_query.multiple_queries` 中不带等待位的 3 条复制用例 | 全部 `Pass` |
| 整组对比 | 三分之一抽样里 `dEQP-VK.query_pool.*` 的全部用例 | 与上一次结果逐条对比，没有新的失败 |

## 在电脑上运行

1. 编 x64 版并运行校验层：

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch x64 -Validate -Src <mesa 源码树>
   ```

   结果：`BUILD-TESTS PASS arch=x64 programs=13 warnings=0 machine=X64`，且 `vkgeom.exe --validate -t 10000` 一行是 `exit 0 与 VALIDATION errors=0 warnings=1`。

2. 在两个设备上各执行一次：

   ```
   mesa\tests\out\x64\vkgeom.exe -stats -d 0 --validate
   mesa\tests\out\x64\vkgeom.exe -stats -d 1 --validate
   ```

   结果：两次都是 7 项 `PASS`、`VALIDATION errors=0 warnings=1 perf=0`、`RESULT pass=7 fail=0 skip=0 exit=0`。

## 开发板测试

| 测试 | 命令 | 判据 |
|---|---|---|
| 统计组 | 驱动包根目录的 `vkgeom.exe -stats` | `RESULT pass=8 fail=0 skip=0 exit=0` |
| 渲染通道中途的计数内核 | 循环 20 次运行 `vkgeom.exe -stats`，每次看 `stats-heavy-first` | 20 次都是 `PASS`。出现像素不符（红色三角形缺失或残缺）时，说明计数内核在顶点/分块命令流上推进迭代计分板槽之后，旧槽上的重绘制不在分块收尾的等待范围内；改法是顶点/分块流上的预编译内核派发不推进迭代计分板槽（与几何链各段的派发一致） |
| 能力关掉时 | 设 `RK_VK_GS=0` 再运行 `vkgeom.exe -stats` | 8 项都是 `SKIP`，原因写着缺 `pipelineStatisticsQuery`；`RESULT pass=0 fail=0 skip=8 exit=0` |
| 与其它程序一起 | 回归脚本 `tools\run-stage2-t4b.ps1`（文件名为历史名） | `vkgeom` 不进回归脚本 |

开发板只看 ARM64 版。全部离屏，不进屏幕，不涉及闪烁规则。

## 开发板判据

判据文件是 [board-checks.psd1](board-checks.psd1)，两个切片都离屏运行，无人值守。期望值取自"开发板测试"与"一致性测试"两节，不另立门槛。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `stats` | "开发板测试"表的"统计组"与"渲染通道中途的计数内核"两行：ARM64 上运行 `vkgeom.exe -stats` 20 次 | 每次末行都是 `RESULT pass=8 fail=0 skip=0 exit=0`，`stats-heavy-first` 都是 `PASS`，没有 `FAIL` 与 `SKIP`；每次的内核日志都干净 |
| `cts-pgq` | "一致性测试"一节图元生成查询的三组，共 592 条，清单前加 `dEQP-VK.info.device` 一条 | 三组的条数分别是 112、80、400，每条都有结果；没有 `Fail`、`Crash`、`Timeout`、`DeviceLost`、`InternalError`、`ResourceError`；运行脚本退出码 0；`dEQP-VK.info.device` 记下的设备名是 Mali；内核日志干净。`NotSupported` 只记录 |

- `cts-pgq` 按驱动名选设备：步骤设 `VK_LOADER_DRIVERS_SELECT=*panfrost*`，加载器只装本驱动的清单，开发板上另装的 Dozen 不进来。开发板的 `C:\cts` 下没有 CTS 产物时整片记 `SKIP`。
- "能力关掉时"一行与 `dEQP-VK.query_pool.*` 的两项对比不在判据文件里：前者要设 `RK_VK_GS=0`，后者要与上一次的结果逐条对比。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-GTS-STATS[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/panvk_query_pool.h`、`mesa:src/panfrost/vulkan/panvk_vX_query_pool.c`、`mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_query.c`、`mesa:src/panfrost/vulkan/panvk_query_copy.h`、`mesa:src/panfrost/vulkan/panvk_cmd_gs_params.h`、`mesa:src/panfrost/vulkan/panvk_cmd_tess_params.h`、`mesa:src/panfrost/libpan/statistics.cl` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panvk` | `^meson test 退出码 0（` |
| `stats` | 切片 | `VK-GTS-STATS:stats` | — |
| `cts-pgq` | 切片 | `VK-GTS-STATS:cts-pgq` | — |

- `code` 取 [README.md](README.md)"代码位置"表里以本模块为主的源文件（不含单测）。表里其余各行（`csf/panvk_cmd_buffer.h`、`panvk_vX_shader.c`、`panvk_nir_lower_poly.c`、`csf/panvk_vX_cmd_draw.c`、`csf/panvk_vX_cmd_dispatch.c`、`csf/panvk_vX_cmd_gs.c`、`draw_helper.cl`、`tessellation.cl`、`src/poly/` 下的两个头）主要装着几何、细分、绘制与派发的代码，写进来会让那些模块的改动把本模块的读数判旧，因此不写；判据文件的 `Paths` 照"代码位置"表列全，改动这些文件时两个切片同样入选。`panvk_cmd_gs_params.h` 里另有条件渲染用到的阶段掩码。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panvk` 套件，上面的 `panvk_query_copy` 与 `panvk_cmd_gs_params` 都在其中；套件里别的单测失败时这一项同样不通过。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 电脑：NVIDIA GeForce RTX 4070 SUPER、Intel UHD Graphics 770 | 7 项全过，两次都是 `RESULT pass=7 fail=0 skip=0 exit=0`、`VALIDATION errors=0 perf=0`；`fs` 两台设备不同（132 与 168），按范围判 |
| 2026-10-28 | 电脑：同上两台设备 | 同上；另把 `have_xfb` 强制为 false 运行全部组，`RESULT pass=16 fail=0 skip=9 exit=0`、`VALIDATION errors=0` |
| 2026-11-05 | 开发板：自编驱动 | 复位后复制：开发板驱动与自编起点驱动都 `Fail (Availability bit nonzero after resetting query or dstOffset wrong values)`；按字宽写可用位的驱动下，`reset_before_copy` 1,200 条与 `multiple_queries` 3 条全部 `Pass` |
| 2026-11-05 | 同上 | 整组对比：三分之一抽样里 `dEQP-VK.query_pool.*` 共 6,074 条，`Pass` 5,263、`NotSupported` 811，新的失败 0；多出的 425 条 `Pass` 全部带细分 |
| 2026-11-14 | 电脑：NVIDIA GeForce RTX 4070 SUPER | `vkgeom.exe -xfb -stats` 与带 `--validate` 各一次，都是 `RESULT pass=19 fail=0 skip=0 exit=0`；`stats-heavy-first` 是 `PASS`；`VALIDATION errors=0 warnings=1 perf=0` |
| 2026-11-11 | 电脑：主机单测 | 图元生成查询：`panvk_cmd_gs_params` 的三个用例通过；x64 单测全组 `Ok` 137、`Fail` 0、`Skipped` 1。一致性测试的三组还没有在开发板上运行 |
