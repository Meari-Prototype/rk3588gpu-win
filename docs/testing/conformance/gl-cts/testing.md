# OpenGL 一致性测试的测试

本文件写电脑单测覆盖什么、开发板上的步骤与判据，以及验证记录。构建、运行与比对的要求见 [README.md](README.md)。

- 文档号：`TST-CONF-GLCTS`。

## 电脑上的单元测试

单测在电脑上运行，不连接开发板，也不打开窗口。

```
pwsh -NoProfile -File tools\cts\test\run-tests.ps1
```

结果：每条用例一行 `PASS`；末行 `ALL PASSED`；有失败时退出码 1。加 `-Keep` 保留临时目录。整套 457 条，其中 GL 部分 61 条。

| 组名 | 覆盖内容 |
|---|---|
| 组与模块 | `glcts-groups.psd1` 的 6 条规则：`transform_feedback2` 落几何一组、`clip_control` 落光栅化一组、`sparse_buffer_tests` 落稀疏一组、其余落命令一组、`gl_spirv` 不加 Vulkan 一侧的模块；规则都命不中时报错 |
| mustpass 配置 | 从真实格式的 `mustpass.xml` 取第 2 种配置、末尾加 `--deqp-visibility=hidden`；没有 `commandLine`、序号越界、文件为空三种情形各写出原因 |
| 渲染器核对 | 开发板实测的渲染器串命中缺省正则；串在 `#sessionInfo renderer` 行与 `info.renderer` 的 `<Text>` 两处都能取到；`GDI Generic` 不符时停止行写出读到的串；读不到时写出找过的地方 |
| 计划表与选组 | 用 `tools-dl\vk-gl-cts\src` 里的真实清单与组表计算组、条数与计划行；`-Modules`、`-Groups`、`-All` 三条选组路径 |
| `-Include` 与 `-ExtraArgs` | 两个参数原样传给运行器；`-Include` 展开清单后、抽样前按前缀过滤，前缀带组名后的点 |
| glcts 的数据目录 | 运行器按程序名选数据目录：`glcts.exe` 找 `gl_cts\`，`deqp-vk.exe` 找 `vulkan\`；缺目录时报包不完整 |
| 假进程整条流程 | `tools/cts/test/fake-deqp.ps1` 认 `glcts.exe`，检查 `gl_cts\`，回显 `-ExtraArgs` 收到的参数 |
| 比对五段 | 用 Mesa 的真实 zink 清单与 `gl-expect.txt`：五段的归类次序、`zink-known` 的原因列出文件名、`stale` 行的第三列、通配与行内注释、退出码 0 与 2、结果表里没有 `KHR-GL` 行时退出码 1 |

- 自测需要 `tools-dl\vk-gl-cts\src` 下的 mustpass 清单，以及 `mesa\src\mesa-26.0.8\src\gallium\drivers\zink\ci` 下的 18 份清单。缺这些文件时自测失败。
- 板上实测的串原样用在"渲染器核对"一组里。

## 开发板测试

1. 把产物目录整个拷到开发板，再把 `run-glcts.ps1` 与 `run-deqp-vk.ps1` 放到同一个目录。
2. 不设 `GALLIUM_DRIVER`，程序目录不放 `opengl32.dll`。
3. 运行 `-Plan`。判据：`GLCTS: cases=` 与清单条数一致，计划行的组数与 `mustpass` 清单的组数一致。
4. 运行 `info` 一组。判据：

   - 停止行之前的核对行是 `GLCTS: renderer <串> matches zink.*Mali-G610`。
   - 结果表里有 6 条 `KHR-GL33.info.*`，全部 `Pass`。
   - `renderer` 一条读到的串以 `zink Vulkan` 开头，含 `Mali-G610`。
   - `vendor` 为 `Mesa`，`version` 报 4.6 核心档。
5. 运行整轮。判据：

   - 渲染器核对通过，整轮不因它停下。
   - `results.csv` 里每个用例名都以 `KHR-GL` 开头。
   - 每批的 `logs\b*.err` 里没有 `SPIR-V parsing FAILED`。
   - 末行 `GLCTS: done exit=0 …`；出现 `GLCTS: FAIL` 时按它写的对象与取值查。
6. 把结果表拷回电脑，运行 `compare-baseline.ps1 -Suite gl`。判据：

   - 退出码 0，或 2 且 `unique` 段逐条能归到已知原因。
   - `zink-known` 与 `known` 的每一条都读过原因一列。
   - `stale` 段的条目从 `gl-expect.txt` 删掉后重新运行一次，报告不再列它们。

## 开发板切片

切片 `TST-CONF-GLCTS:short-326` 一次跑完短跑：`gl46-main.txt` 里 `VK-GTS` 模块的 8 组、326 条。

| 项 | 内容 |
|---|---|
| 选组 | `-GlVersion 46 -Modules VK-GTS`，按 `glcts-groups.psd1` 的第一条规则算：`geometry_shader` 136、`tessellation_shader` 140、`transform_feedback` 21、`transform_feedback_overflow_query_ARB` 13、`pipeline_statistics_query_tests_ARB` 10、`transform_feedback3` 3、`separable_programs_tf` 2、`transform_feedback2` 1 |
| 运行 | `run-glcts.ps1 -PkgDir <板上的产物目录> -GlVersion 46 -Modules VK-GTS -Jobs 2 -BatchSize 50 -TestTimeoutSec 180`；切片按 `C:\cts` 下带 `glcts.exe` 的目录找产物目录 |
| 判据 | `GLCTS: selected groups=8 cases=326`；渲染器核对行 `GLCTS: renderer … matches zink.*Mali-G610`；末行 `GLCTS: done exit=0`；`results.csv` 326 行（`GLCTS-SUMMARY rows=326`、`GLCTS-COMPLETE yes`）；没有 `GLCTS: FAIL`；内核日志干净 |
| 逐条结果 | 切片把 `results.csv` 每行写成一行 `GLCTS-CASE <用例名>,<结果>,<秒>`（326 行），再写 `GLCTS-SUMMARY rows=326 <结果>=<条数> …` 与每条非通过的 `GLCTS-NONPASS <用例名>,<结果>,<秒>`；失败原文取 deqp 的 `b*.out` 的 `FAILED …` 行（`GLCTS-FAILED`）与 `b*.err` 的头三行（`GLCTS-ERR`） |

- 326 条的出处：板上 `mustpass\gl46-main.txt`（18,647 条、112 组）里这 8 组共 326 条，本片把短跑固定成 `-Modules VK-GTS`；条数对不上时先看板上的 `glcts` 产物目录里的 `mustpass\gl46-main.txt` 有没有 `transform_feedback3` 与 `transform_feedback_overflow_query_ARB` 两组（旧的一份没有这两组，会少 16 条），`GLCTS: selected groups=8 cases=326` 这一行会写出来。
- 通过还是失败各几条是读数，不是判据：非通过的条目里哪几条属上游，按下一节逐条归因。

### 非通过逐条归因

1. 结果表取回电脑，运行“与 zink 基线比对”一节的 `compare-baseline.ps1 -Suite gl`。
2. `zink-known` 段：已经在 Mesa 的 18 份 `zink-*-fails.txt` 里登记过的，说明上游在别的 Vulkan 驱动上见过同一失败。核对原因一列的文件名后，按本次结果类别登记进 `tools\cts\gl-expect.txt`，行尾 `#` 写模块号与那个文件名（例如 `# VK-CMD：Mesa 的 zink-anv-icl-fails.txt 已登记，与本驱动的 GL 实现无关`）。登记之后重跑比对，这些条目转为 `known`、不再计入退出码。
3. `unique` 段：不在任何清单里的硬失败，逐条作为本项目的问题提交并附日志原文。要看的日志行是 deqp 的 `b*.out` 里该用例的 `FAILED <用例名>: <原文>`（画错）与 `b*.err` 的断言（崩溃）；切片已经把这两类行放进证据（`GLCTS-FAILED`、`GLCTS-ERR`）。
4. 这 8 组里现在已经在 Mesa 清单上的候选共 25 条（离屏算得，登记前仍要按上面第 2 步用本次结果核对）：`transform_feedback` 9 条（`capture_*_interleaved_test`、`capture_*_separate_test`、`query_*_interleaved_test`、`query_*_separate_test`、`draw_xfb_stream_test`，见 `zink-amdpro-fails.txt`）、`geometry_shader` 6 条（两条 `rendering.triangles_with_adjacency_*` 见 `zink-radv-polaris10-fails.txt`，`primitive_queries_points/lines/triangles` 与 `qualifiers.flat_interpolation` 见 `zink-amdpro-fails.txt`）、`tessellation_shader` 10 条（见 `zink-amdpro-fails.txt`、`zink-anv-icl-fails.txt`）。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module TST-CONF-GLCTS[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../board/README.md#单独运行判据)。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/cts/build-glcts.ps1`、`gpu-win:tools/cts/run-glcts.ps1`、`gpu-win:tools/cts/glcts-groups.psd1`、`gpu-win:tools/cts/compare-baseline.ps1`、`gpu-win:tools/cts/gl-expect.txt`、`gpu-win:tools/cts/run-deqp-vk.ps1`、`gpu-win:tools/cts/test/run-tests.ps1` | — |
| `unit` | L2 | `pwsh -NoProfile -File tools/cts/test/run-tests.ps1` | `^ALL PASSED$` |
| `short-326` | 切片 | `TST-CONF-GLCTS:short-326` | — |

- `code` 取 [README.md](README.md)“代码位置”表里的六个脚本，加上共用的运行器 `run-deqp-vk.ps1`（批次、续跑与结果表都在它那里）与本模块的单测入口。
- `unit` 是“电脑上的单元测试”一节的整份自测，末行 `ALL PASSED`。
- `short-326` 是“开发板切片”一节：326 条各有一条结果、渲染器是本 GPU、整轮没有判失败。整轮（`-All`）仍留到认证阶段，不进本表。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-14 | 30.0.1114.155 | 未运行：当时的运行器按 Vulkan CTS 检查 `vulkan\` 数据目录，`glcts` 的产物里只有 `gl_cts\`，报 `runtime data dir not found: <路径> (package incomplete)` 后退出，一条用例也没有执行。运行器现按程序名选数据目录 |
| 2026-11-27 | 30.0.1127.1827 | 经系统 `opengl32.dll` 运行 `KHR-GL33.info.*` 6/6 `Pass`：`vendor` 为 `Mesa`、`renderer` 为 `zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))`、`version` 为 `4.6 (Core Profile) Mesa 26.0.8 (git-6216ba3139)`、`shading_language_version` 为 `4.60`；`KHR-GL46.info.version` 也 `Pass`。整轮未运行 |
| 2026-12-14 | 30.26.1214.715 | `TST-CONF-GLCTS:short-326` PASS（开发板实测）：326 条全跑完（`Pass=311 Fail=10 Crash=3 Timeout=1 NotSupported=1`），渲染器命中 `zink.*Mali-G610`，内核日志 `E=0` |
| 2026-12-18 | 30.26.1217.1818 | 逐条归因全部 15 条非通过（`compare-baseline.ps1 -Suite gl` 核对上游 18 份 `zink-*-fails.txt` 确认 `zink_known=0`，并在 `30.26.1217.1818` 板上逐条单跑取证）：14 条硬失败均属本项目 PanVK/Bifrost 缺陷（归 A，不写入 `gl-expect.txt`）——① 6 条 `transform_feedback_overflow_query_ARB.*` Fail（均败在 `gl3cTransformFeedbackOverflowQueryTests.cpp:1204`：`panvk_vX_cmd_draw.c:3778-3792` `update_prims_generated_query` 直接绘制 CS 加法分支未包 `panvk_cond_render`，致条件渲染跳过绘制时 `GL_PRIMITIVES_GENERATED` 仍加 1）；② 3 条 `geometry_shader.{output.vertex_emit_at_end, api.insufficient_emitted_vertices, api.draw_calls_while_tf_is_paused}` Crash（均触发 `src/panfrost/compiler/bifrost/bifrost_compile.c:7915` `assert(write != NULL)`）；③ 2 条 GS 分层渲染 Fail（`layered_rendering_boundary_condition_no_layered_fbo` `layer=0` 全黑；`layered_rendering_fbo_no_attachment` `layer 2 Pixel 4` 丢失）；④ 2 条 GS 限额 Fail（`max_texture_units` `Point: 24` 起读成 0；`max_shader_storage_blocks` 满绑 SSBO+XFB 写回不符）；⑤ 1 条 `tessellation_shader.single.max_patch_vertices` Timeout（32 顶点 patch 经 `isolines, point_mode` + XFB 挂死）。其余 1 条 `tessellation_shader.tessellation_shader_tessellation.max_in_out_attributes` `NotSupported` 属上游 Mesa `src/gallium/auxiliary/util/u_screen.c:61` 硬设 `max_stream_output_interleaved_components = 64`（PanVK 已报 512 B = 128 分量但 Zink 未覆写），触发 `128 > 64` 合法跳过（归 B，不计入失败） |
