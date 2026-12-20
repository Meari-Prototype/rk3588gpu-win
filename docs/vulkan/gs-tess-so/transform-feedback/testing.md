# 变换反馈的测试

本文件写变换反馈在电脑上的测试程序、判据与验证记录。

- 文档号：`VK-GTS-XFB`。

## 测试程序 vkgeom 的 -xfb 组

`mesa\tests\vkgeom\vkgeom.c` 的 `-xfb` 组共 10 项 `TEST`。`-xfb` 选变换反馈组，`-stats` 选统计组；不给选择开关时运行全部已实现的组。命令与选择开关的完整说明见[几何着色器模拟的测试](../geometry/testing.md)。

流输出的每一项都录在渲染通道里：先绑图形管线，再绑流输出缓冲，开始变换反馈，开查询，绘制，关查询，结束变换反馈。`xfb-provoke` 例外：两种 provoking vertex 模式各录一个渲染通道，避免同一渲染通道里绑两条模式不同的管线。变换反馈活动期间不能绑管线，因此管线在开始之前绑好。流输出管线关掉光栅化（`rasterizerDiscardEnable`），只做顶点变换与流输出。缓冲与计数缓冲用可映射的内存，程序直接按浮点数比对写进去的值。缓冲里没写过的顶点槽填 `-777.0` 作哨兵，用来判"没有多写"。

| 项 | 覆盖什么 | 判据 |
|---|---|---|
| `xfb-fixed` | 没有几何着色器，不绑计数缓冲（固定数量），画 2 个三角形 | 0 号缓冲里有 6 个顶点，位置与颜色逐个浮点比对（容差 1e-6）；查询报写入 2、需要 2；第 7 个槽起仍是哨兵 |
| `xfb-stride2048` | 没有几何着色器，0 号 XfbBuffer 的步长是 2048 字节（`xfb_vs_stride.vert`，D3D12 与 Vulkan 的合法上限）：三个顶点各占一行 2048 字节 | 行首 32 字节的位置与颜色逐浮点比对；行内偏移 32 到行末、以及没用到的第 4 行仍是哨值；三个顶点是一个三角形，查询按图元报写入 1、需要 1 |
| `xfb-variable` | 没有几何着色器，绑计数缓冲，画 1 个三角形 | 3 个顶点写进 0 号缓冲；查询报 1、1；End 后计数缓冲是 96 字节 |
| `xfb-continue` | 同一个计数缓冲连两个 Begin/End 对，第二次从 96 字节接着写 | 缓冲里按顺序是 2 个三角形（6 个顶点）；两次查询各报 1；末了计数缓冲是 192 字节 |
| `xfb-overflow` | 0 号缓冲只绑 192 字节（放得下 2 个三角形），画 3 个三角形 | 前 2 个三角形写出、第 3 个没写；查询报写入 2、需要 3；计数缓冲是 192 字节 |
| `xfb-multibuf` | 位置写 0 号缓冲（跨度 16 字节），颜色写 1 号缓冲（跨度 16 字节），两个缓冲同属 0 号流，各绑一个计数缓冲 | 两个缓冲各有 3 个顶点，各自比对；查询报 1、1；两个计数缓冲各是 48 字节 |
| `xfb-streams2` | 有几何着色器，两条流：0 号流写位置、1 号流写固定颜色 | 0 号缓冲有 3 个位置；1 号缓冲有 3 个颜色；两个流号各开一个查询，都报写入 3、需要 3（点图元） |
| `xfb-streams4` | 有几何着色器，流号 0～3 各写一个缓冲，绑 4 个计数缓冲 | 4 个缓冲各有 3 个位置；4 个流号的查询都报写入 3、需要 3；4 个计数缓冲都是 48 字节 |
| `xfb-bytecount` | `vkCmdDrawIndirectByteCountEXT`：计数缓冲放 80 字节、偏移 20、步长 20 | 画 3 个顶点（`(80 - 20) / 20`）；缓冲里有 3 个顶点，查询报 1、1 |
| `xfb-provoke` | 平直 varying 在 `FIRST_VERTEX` 与 `LAST_VERTEX` 两种取法下各画一个三角形，两种模式分两个渲染通道录 | 左三角形整片是首顶点颜色（绿），右三角形整片是末顶点颜色（红）；按"内缩 1 像素"逐像素判 |
| `xfb-vs-nopos` | 只有顶点着色器、没有片元着色器，点列表画 1 个顶点；顶点着色器只写一个带 `xfb_offset` 的输出块（`vec4 var[2][2]`，64 字节），不写 `gl_Position` 与 `gl_PointSize` | 0 号缓冲的前 64 字节是 16 个期望值（前 12 个是常数，后 4 个取顶点的位置 x、y、颜色的红色分量与常数 12）；第 64 字节起仍是填充值；查询报写入 1、需要 1 |
| `xfb-big` | 没有几何着色器、不绑计数缓冲，一次 `vkCmdDraw` 画 102000 个顶点（三角形列表）。PanVK 的流输出走直通几何着色器链中的软件顶点着色器，它按（顶点数，实例数，1）的网格派发，x 维就是顶点数，超过派发网格一维的 65535。第 i 个顶点的位置是 `(i & 1023, i >> 10)`，颜色固定为 `(0.25, 0.5, 0.75)`；管线开 `rasterizerDiscardEnable`，不光栅化，不画出像素。顶点缓冲与流输出缓冲是本项专用的两块（约 2 MB 与 3.3 MB） | 102000 个顶点逐个浮点比对；不符时打印前 8 个与 `<n> of 102000 vertices differ (<m> never written), the first one is vertex <k>`；查询报写入 34000、需要 34000 |

`xfb-vs-nopos` 的形状取 CTS `dEQP-VK.transform_feedback.fuzz.2_level_array.vec4.vertex`，与其余 9 项有三处不同：

- 缓冲不填浮点哨兵，整块预先填 `0xCD`。失败时按读回的 64 字节分三种写出：`NOT WRITTEN`（仍全是 `0xCD`，这次绘制没有执行捕获）、`WRITTEN AS ZERO`（全是 0，捕获执行了，但顶点着色器的输出没有送到捕获的一侧）、`WRONG VALUES`（其余情形，逐个分量打印）。一致性测试先把缓冲清成 0，分不出前两种。
- 点列表的管线里顶点着色器不写 `gl_PointSize`，只在打开 `maintenance5` 时合法（点大小取 1.0）。程序在设备有 `VK_KHR_maintenance5` 与它依赖的 `VK_KHR_dynamic_rendering` 时打开这项特性并建这条管线，否则这一项记 `skip`。着色器写了点大小就不再是要测的形状：硬件变体不再是空二进制。
- 顶点着色器的硬件变体在 PanVK 上是空二进制，这一项因此核对"硬件顶点阶段没有二进制、带流输出"的绘制仍然进入几何链，见[设计的"只有顶点着色器、只写流输出时"](design.md#只有顶点着色器、只写流输出时)。

计数缓冲按字节记，不按图元数记：3 个顶点、每个顶点 32 字节，End 后计数缓冲是 96。本机的 Vulkan CTS 用同一个口径核对计数缓冲，期望值是"顶点数 × 每个顶点的字节数" [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/transform_feedback/vktTransformFeedbackPrimitiveRestartTests.cpp:353]。`vkCmdBeginTransformFeedbackEXT` 读到的计数是**起始字节偏移**，因此续写组第二次 Begin 从 96 字节接着写。

## 流输出查询与按字节数绘制

除 `xfb-provoke` 外 10 项都开 `VK_QUERY_TYPE_TRANSFORM_FEEDBACK_STREAM_EXT` 查询，每条流一条，读回两个 64 位值：写进缓冲的图元数、需要的图元数。

- 只有 `xfb-streams2`、`xfb-streams4` 有多条流：每个流号各开一条查询，`vkCmdBeginQueryIndexedEXT` 的 `index` 就是流号。
- `xfb-overflow` 判"写入 2、需要 3"：缓冲只放得下 2 个整图元，第三个一个顶点也不写。
- `xfb-bytecount` 判"写入 1、需要 1"：计数缓冲先写 80，`counterOffset` 20、`vertexStride` 20，画 3 个顶点。
- 每条结果 16 字节按两个 `uint64_t` 比对，缓冲里的顶点位置与颜色照表逐项判。

驱动的自测（电脑上，不上板）：

1. mesa x64 单测：

   ```
   pwsh -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <构建目录>
   ```

   结果：`Ok: 55`、`Fail: 0`。

2. ARM64 与 x86 编译：同一命令换 `-Arch arm64`、`-Arch x86`，不带 `-Test`。结果：退出码 0。

> 注意：驱动侧没有执行过这条绘制路径的板级或模拟器测试。电脑上只能编译与执行单测，绘制要到开发板才验证。

## 能力与跳过

| 缺什么 | 结果 |
|---|---|
| `VK_EXT_transform_feedback`、`transformFeedback`、`transformFeedbackQueries` 之一 | 12 项全记 `skip`，原因写 `VK_EXT_transform_feedback or transformFeedbackQueries is missing` |
| `geometryShader` | 只跳过 `xfb-streams2`、`xfb-streams4`，原因写 `device reports no geometryShader` |
| `geometryStreams`（只有两条流与 4 条流要用） | 只跳过 `xfb-streams2`、`xfb-streams4`，原因写 `geometryStreams is missing` |
| 流或缓冲的上限小于 4 | 只跳过 `xfb-streams4` |
| `transformFeedbackDraw` | 只跳过 `xfb-bytecount` |
| `VK_EXT_provoking_vertex` 或 `provokingVertexLast` | 只跳过 `xfb-provoke`；`LAST_VERTEX` 一项仍要 `provokingVertexLast` |
| `VK_KHR_maintenance5`、`VK_KHR_dynamic_rendering` 或 `maintenance5` 特性 | 只跳过 `xfb-vs-nopos`，原因写 `VK_KHR_maintenance5 (with VK_KHR_dynamic_rendering) is missing` |

缺能力时对应的着色器模块与管线不建，跳过项不发绘制。没有变换反馈时，流输出缓冲与 TF 依赖也不建：`dependencyCount` 取 1，流输出缓冲与计数缓冲只在 `have_xfb` 时创建。

## 单测

x64 的 `meson test` 里有三项核对"不写位置、带流输出"的绘制，命令是 `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test`：

| 单测 | 用例 | 核对什么 |
|---|---|---|
| `panvk_passthrough_gs` | `test_xfb_vs_without_position` | 输入是 CTS `dEQP-VK.transform_feedback.fuzz.2_level_array.vec4.vertex` 的顶点着色器（`tests/poly_shaders/xfb_fuzz_2_level_array_vec4.vert`，按一致性测试的生成规则与开发板实测的块布局、16 个期望值写出）。核对：输出位是四个一般输出、没有位置，软件变体与硬件变体两条降低路径相同；流输出信息四项的缓冲、偏移（0、16、32、48）、位置与步长 64；键带着全部四个位置；rast 段有四条捕获写、位置是补的 NaN；这次绘制的 rast 段要发 |
| `panvk_passthrough_gs` | `test_source_outputs` | 内部几何着色器的输出位取软件变体的那一份，软件变体没有二进制时取硬件变体的 |
| `panvk_cmd_gs_params` | `test_gs_rast_needed` | 写不写位置与带不带流输出的四种组合下 rast 段发不发 |
| `panvk_cmd_gs_params` | `test_draw_skip_without_vs` | 硬件顶点阶段有没有二进制、应用绑没绑几何着色器、软件变体捕不捕获流输出的八种组合下绘制跳不跳过；只写流输出的顶点着色器（硬件变体 0 字节、软件变体 768 字节）不跳过 |
| `panvk_godot_spv` | `test_cts_xfb_only_vs` | 同一个顶点着色器按驱动次序编两个变体：硬件变体是 0 字节，软件变体不是空的。上一项的输入取自这里 |
| `panvk_passthrough_gs` | `test_case_traced` 的两次调用 | 打开流输出的写记录时，三角形与点两种输入图元的直通几何着色器四段都编得出来 |

把 `panvk_gs_rast_needed` 改成只看写不写位置时，第一项与第三项失败。把 `panvk_draw_skip_without_vs` 改成不看流输出时，第四项失败。

同一个 `meson test` 里，`panvk_passthrough_gs` 的 `test_xfb_clip_cull_distances` 核对"捕获裁剪距离与剔除距离"。三份顶点着色器都把距离放进带 `xfb_offset` 的输出块，没有几何着色器：

| 着色器（`tests/poly_shaders/`） | 来源 | 每个顶点捕获的内容 |
|---|---|---|
| `xfb_clip_and_cull_1.spvasm` | CTS `dEQP-VK.transform_feedback.simple.xfb_clip_and_cull_1_131072`，开发板实测日志里的 SPIR-V 原文 | 24 字节：剔除距离 4 个在偏移 0～12，裁剪距离 1 个在 16，点大小在 20 |
| `xfb_culldistance_7.spvasm` | CTS `xfb_culldistance_1_*`，按一致性测试的生成规则写出 [参考: VK-GL-CTS vulkan-cts-1.4.4.2/external/vulkancts/modules/vulkan/transform_feedback/vktTransformFeedbackSimpleTests.cpp:4629-4661] | 32 字节：剔除距离 7 个在偏移 0～24，点大小在 28 |
| `xfb_clip_2_cull_6.spvasm` | 本项目写的：合并数组里剔除距离跨过槽边界，流输出表的一项要拆成两项 | 32 字节：裁剪距离 2 个在偏移 0、4，剔除距离 6 个在 8～28 |

每份着色器按驱动的次序走一遍（通用层的合并与收集流输出表、驱动的预处理、距离降低、I/O 降低、直通几何着色器、poly 拆段），核对四件事：

1. 两种距离的个数与着色器声明的相同。
2. 流输出表展开后，缓冲里每个 32 位字的来源与块布局相同：第 i 个剔除距离取自 `CULL_DIST0 + i / 4` 的第 `i % 4` 个分量，第 i 个裁剪距离取自 `CLIP_DIST0 + i / 4` 的第 `i % 4` 个分量。
3. 表里每个被捕获的分量，降低后的顶点着色器都有一条输出写覆盖它。这一条不依赖第 2 条的期望值。
4. 直通几何着色器的键的输出位包含表里的每个位置；rast 段捕获写的分量数合计等于每个顶点捕获的字数；pre-GS 与 rast 两段按 v10 编得出来。

流输出表不跟着剔除距离换位置时，三份着色器的第 2、3、4 条都失败：第一份的失败行写"偏移 0 的字取自位置 17 的第 1 个分量，顶点着色器不写它"，对应开发板上的 `Failed at item 2 received:0 expected:6.10352e-05`。

## 在电脑上运行

1. 编 x64 版并运行校验层：

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch x64 -Validate -Src <mesa 源码树>
   ```

   结果：`BUILD-TESTS PASS arch=x64 programs=13 warnings=0 machine=X64`，且 `vkgeom.exe --validate -t 10000` 一行是 `exit 0 与 VALIDATION errors=0 warnings=1`。

2. 在两个设备上各执行一次：

   ```
   mesa\tests\out\x64\vkgeom.exe -xfb -d 0 --validate
   mesa\tests\out\x64\vkgeom.exe -xfb -d 1 --validate
   ```

   结果：两次都是 10 项 `PASS`、`VALIDATION errors=0 warnings=1 perf=0`、`RESULT pass=10 fail=0 skip=0 exit=0`。那 1 条 warning 是系统的 OBS 层清单重复，其它几个 Vulkan 程序也有。

> 注意：`-d` 的序号按 `vkEnumeratePhysicalDevices` 的顺序。程序启动时每台设备只打印 `geometryShader` 与 GS 点大小；`transformFeedback`、`provokingVertexLast`、`indexTypeUint8`、`pipelineStatisticsQuery` 与流输出上限只打印选中的设备。

## 开发板测试

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。那一步写了 `Arches = @('arm64', 'x64')`：`vkgeom` 只有这两个架构的程序，x86 的程序表里没有它，按架构展开时只在 arm64 与 x64 上运行。

| 测试 | 命令 | 判据 |
|---|---|---|
| 变换反馈组 | 驱动包根目录的 `vkgeom.exe -xfb` | `RESULT pass=12 fail=0 skip=0 exit=0`；`xfb-provoke` 分两个渲染通道录，不依赖 `provokingVertexModePerPipeline`；`xfb-vs-nopos` 是 `PASS`，不是 `SKIP` |
| 派发网格 x 维超过 65535 | 同上一行的输出里看 `xfb-big` | `PASS`：硬件按 `JOB_SIZE_X` = 102000 执行了全部工作组，`poly/geometry.h` 中 `POLY_WG_COUNT_MAX` 的注释"硬件也只支持这么多"不成立，改正注释即可。`FAIL` 且第一个不符的顶点号在 65535 附近，或在 36464 附近（x 维按 16 位截断，102000 − 65536）：两种都按 x 维有上限处理，软件变体、细分器与几何链的 x 维要像实例数一样分次或折维。其余 `FAIL` 或设备丢失另查 |
| 能力关掉时 | 设 `RK_VK_GS=0` 再运行 `vkgeom.exe -xfb` | 12 项都是 `SKIP`，原因写着缺 `VK_EXT_transform_feedback`；`RESULT pass=0 fail=0 skip=12 exit=0` |
| 与其它程序一起 | 回归脚本 `tools\run-stage2-t4b.ps1`（文件名为历史名） | `vkgeom` 不进回归脚本 |
| 不写位置的流输出 | CTS `dEQP-VK.transform_feedback.fuzz.*`（`tools/cts/run-deqp-vk.ps1`） | 没有 `Fail` 与 `DeviceLost`；`*.vertex` 走直通几何着色器，`*.geometry` 走应用的几何着色器，两类都不写位置 |
| 只有顶点着色器的流输出 | CTS `fuzz.*.vertex` 与 `random_vertex.*` 共 128 条，并行一遍、单独一遍 | 两遍全部 `Pass`；日志里没有 `panvk: draw on command buffer … skipped` 与 `… dropped` 行；内核日志的 `pagefault` 计数不增加，没有 `tdr:` 与 `sched: job timeout` |
| 捕获裁剪距离与剔除距离 | CTS `dEQP-VK.transform_feedback.simple`、`simple_fast_gpl`、`simple_optimized_gpl` 三组里的 `xfb_culldistance_*`、`xfb_clip_and_cull_*` 与它们的 `beginqueryindexed_streamid_0_*`、`endqueryindexed_streamid_0_*` 变体，共 54 条；`xfb_clipdistance*` 一并运行 | 54 条全部 `Pass`；`xfb_clipdistance*` 的结果与改前相同（通过或不支持） |
| 读回仍不对时取诊断 | 设 `RK_VK_TESS_DIAG=1` 与 `RK_GS_XFB_TRACE=1`，单条运行 `dEQP-VK.transform_feedback.fuzz.2_level_array.vec4.vertex` | 日志里依次有：`panvk: RK_GS_XFB_TRACE=1` 确认行；`panvk: xfb diag:` 一行（`passthrough geometry shader`、1 个输入图元、`transform feedback active 1`）；`panvk: xfb trace #1` 汇总行（`xfb_verts` 与 `xfb_size` 的第一项都不是 0，2 条记录、0 条被挡、0 条被截断；四个输出里后三个共用一条记录，合计 2 条）；两条记录行都是 `accepted 1`、`blocked 0`，输出位置 32 一行的值是 `0xc2b20000 0x41f00000 0xc28c0000 0xc2700000`（-89、30、-70、-60）。哪一行缺或取值不同，按[设计的"流输出的写记录"](design.md#流输出的写记录)的读法定位 |

开发板只看 ARM64 版。全部离屏，不进屏幕，不涉及闪烁规则。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 电脑：NVIDIA GeForce RTX 4070 SUPER、Intel UHD Graphics 770 | 9 项全过，两次都是 `RESULT pass=9 fail=0 skip=0 exit=0`、`VALIDATION errors=0 perf=0` |
| 2026-11-11 | 电脑：同上两台设备 | 10 项全过，两次都是 `RESULT pass=10 fail=0 skip=0 exit=0`、`VALIDATION errors=0 warnings=1 perf=0` |
| 2026-11-14 | 电脑：NVIDIA GeForce RTX 4070 SUPER | `vkgeom.exe -xfb -stats` 与带 `--validate` 各一次，都是 `RESULT pass=19 fail=0 skip=0 exit=0`；`xfb-big` 是 `PASS`；`VALIDATION errors=0 warnings=1 perf=0` |
| 2026-10-28 | 电脑：同上两台设备 | 同上；另把 `have_xfb` 强制为 false 运行全部组，`RESULT pass=16 fail=0 skip=9 exit=0`、`VALIDATION errors=0` |
| 2026-11-12 | 30.0.1112.1216 | 剔除距离写进流输出缓冲之后：CTS `transform_feedback.simple`、`simple_fast_gpl`、`simple_optimized_gpl` 三组的 `xfb_culldistance*` 与 `xfb_clip_and_cull*` 共 54 条，4 个进程并行与逐条单独两遍都 `Pass`（此前 `Failed at item 2 received:0 expected:6.10352e-05`） |
