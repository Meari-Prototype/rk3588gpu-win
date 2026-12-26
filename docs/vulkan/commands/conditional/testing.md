# 条件渲染的测试

本文件写跳过包装的主机单测、开发板上的 26 项探针、一致性测试的分组与读数，以及验证记录。设计见 [design.md](design.md)。

## 主机单测

`panvk_cond_render_test`（`src/panfrost/vulkan/tests/panvk_cond_render_test.c`）自己建一个命令流构造器，用与驱动相同的一对暂存寄存器调包装的开始与结束，再按字段逐条解包核对。它属于 meson 测试套件 `panfrost` 与 `panvk`，只编 `PAN_ARCH=10` 一份，只在 x64 主机的构建里注册。

| 用例 | 覆盖什么 |
|---|---|
| `test_disabled` | 包住一条 `MOVE32`：输出与不包装时逐字相同、条数相同。这是"谓词不开时命令流不变"的判据 |
| `test_enabled_nequal` | 开、不反转：依次是写地址、读 32 位值、等读完成、条件分支；分支的条件是执行条件的反（`EQUAL`），偏移越过被包住的整段 |
| `test_enabled_equal` | 开、反转：分支的条件是 `NEQUAL` |
| `test_inherited` | 继承：读的源是子队列上下文寄存器加标志偏移，掩码一个字；分支条件是 `EQUAL`（非零即执行） |
| `test_while_loop` | 包住一个 `cs_while` 循环：分支越过整个循环，含回跳那条分支 |
| `test_suppressed` | 抑制位为真（条件开着且为假，再叠一条计数守卫）时不录任何指令：输出与不包装时逐字相同、条数相同；去掉抑制会多录四条 |

运行步骤：

1. 编出 x64 版并运行 `panfrost` 套件（本测试在其中）：

   ```
   pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost
   ```

   结果：`Fail: 0`，其中一行是 `panfrost - mesa:panvk_cond_render OK`。

2. 直接运行程序，查看逐项输出：

   ```
   mesa\build\x64\src\panfrost\vulkan\tests\panvk_cond_render_test.exe
   ```

   结果：末行 `RESULT pass (0 failure(s))`；失败时逐项打印 `FAIL <文件>:<行>` 与期望值。

## 探针 `vkcompute -cond`

`vkcompute`（`mesa/tests/vkcompute/vkcompute.c`）的缺省三项是计算调度、填充加区间拷贝与重录再提交。`-cond` 在缺省三项之后运行，用自己的一组缓冲、管线与命令缓冲（同一个设备与命令池），运行结束后销毁，原有各项的行为不变。

每项的做法相同：把输出缓冲刷回哨兵值，单独重置并录制命令缓冲，提交后等完成，再逐元素核对。失败时打印期望与读回的第一个不符值。

| 项 | 谓词 | 反转 | 区间里的命令 | 期望 | 判据 |
|---|---|---|---|---|---|
| `cond.1` | 0 | 否 | `vkCmdDispatch` | 跳过，输出保持哨兵值 | 谓词为零则丢弃 |
| `cond.2` | 1 | 否 | `vkCmdDispatch` | 执行，输出被写 | 谓词非零则执行 |
| `cond.3` | `0x100` | 否 | `vkCmdDispatch` | 执行 | 整个 32 位值非零即执行 |
| `cond.4` | 0 | 是 | `vkCmdDispatch` | 执行 | 反转时零才执行 |
| `cond.5` | 1 | 是 | `vkCmdDispatch` | 跳过 | 反转时非零则丢弃 |
| `cond.6` | 偏移 8 处为 0、偏移 12 处为 1 | 否 | `vkCmdDispatchIndirect` | 跳过 | 只读 `offset` 处的 32 位值 |
| `cond.7` | 0 | 否 | `vkCmdDispatchBase`，基工作组 `(1,0,0)` | 跳过 | 基工作组不影响判定 |
| `cond.8` | 0 | 否 | `vkCmdFillBuffer` | 执行，缓冲被填成填充值 | 填充不在受控清单里 |
| `cond.9` | 由区间之前的 `vkCmdFillBuffer` 写成 0 | 否 | `vkCmdDispatch` | 跳过 | 谓词可由 GPU 写；传输到条件渲染的屏障给出先后 |
| `cond.10` | 0 | 否 | 次级命令缓冲里的 `vkCmdDispatch`（继承信息置 `conditionalRenderingEnable`） | 跳过 | 继承的谓词 |

绘制与清附件项（`cond.11`～`cond.26`）用同一张 64×64 的 `R8G8B8A8_UNORM` 离屏图像，渲染通道的 `loadOp` 清成
`(0.25, 0.5, 0.75, 1)`；管线是 vkgfx 的 `vert_vbo`（属性 0 是 vec3 位置）与 `frag_push`（推送常量给颜色），两份 `.spv`
与 `*_spv.h` 按相对路径复用、不另存副本（`mesa/tests/vkgfx/` 因此列在 `build-tests.ps1` 的 `InputDirs` 里）。图像上是
两个矩形：外框 O 占像素 `[16,48)×[16,48)`（先画，蓝），内框 I 占 `[24,40)×[16,40)`（后画，绿，盖住 O 的中间一块）。
矩形的边都落在整数像素边界上，像素中心不压边，所以逐像素比对，只对每个通道留 ±1 的取整差。

| 项 | 区间里的命令 | 谓词 | 反转 | 读回的期望 |
|---|---|---|---|---|
| `cond.11` | `vkCmdDraw`：O 与 I 各 6 个顶点 | 1 | 否 | 执行：蓝 640、绿 384、背景 3072 |
| `cond.12` | 同上 | 0 | 否 | 跳过：全背景 4096 |
| `cond.13` | 同上 | 0 | 是 | 执行 |
| `cond.14` | 同上 | 1 | 是 | 跳过 |
| `cond.15`～`cond.18` | `vkCmdDrawIndexed`：同一个顶点缓冲配 12 个索引 | 1、0、0、1 | 否、否、是、是 | 同上四条 |
| `cond.19`～`cond.22` | `vkCmdDrawIndirect`：两条 `VkDrawIndirectCommand` | 1、0、0、1 | 否、否、是、是 | 同上四条 |
| `cond.23`～`cond.26` | `vkCmdClearAttachments`：把 I 清成品红 | 1、0、0、1 | 否、否、是、是 | 执行：品红 384、背景 3712；跳过：全背景 |

判据：

- 每项一行 `TEST cond.<项号> PASS|FAIL|SKIP`；绘制与清附件的 16 项各另打一行
  `    cond.<项号>: executed|skipped, background=<n> blue=<n> green=<n> magenta=<n>` 作覆盖的读数。
- 末行 `RESULT pass=29 fail=0 skip=0 exit=0 device="<名字>"`：缺省三项加 26 项都通过。
- 设备不报 `VK_EXT_conditional_rendering` 或不报 `conditionalRendering` 时，整组一行 `TEST cond SKIP reason=<缺的项>`，计为跳过，此时末行的 `skip` 为 1、`pass` 为 3。
- 设备不报 `inheritedConditionalRendering` 时，第 10 项一行 `TEST cond.10 SKIP reason=inheritedConditionalRendering`，末行为 `pass=28 fail=0 skip=1`。
- 所选队列族没有 `GRAPHICS` 位，或设备不支持 `R8G8B8A8_UNORM` 的 `COLOR_ATTACHMENT|TRANSFER_SRC` 时，`cond.11`～`cond.26`
  各记一行 `TEST cond.<项号> SKIP reason=<缺的项>`，末行为 `pass=13 fail=0 skip=16`。PanVK 的队列族是图形+计算合一，
  板上走不到这一支。
- 第 6 项的谓词缓冲在偏移 0 与 4 处写 `0xFFFFFFFF`，偏移 8 处写 0、偏移 12 处写 1，按偏移 8 开始条件渲染。读成 64 位或读错偏移都会得到非零值而执行，判据因此能区分读法。
- 绘制与清附件项另核两件事：覆盖（三种像素的个数）与遮挡（内框是绿不是蓝，即后画的盖住先画的）。只核"有没有画"的判据
  过不了"画到别处"与"先后反了"。

`-cond` 不开窗口：26 项都是离屏作业，绘制项画进 64×64 的图像再用 `vkCmdCopyImageToBuffer` 拷回主机核对，屏幕上不出现
任何内容。

## 一致性测试

`dEQP-VK.conditional_rendering.*` 覆盖受影响的命令与区间里不受影响的命令。这一组共 1000 条，按子组分为：

| 子组 | 条数 |
|---|---|
| `clear_attachments` | 60 |
| `conditional_ignore` | 158 |
| `dispatch` | 280 |
| `draw` | 384 |
| `draw_clear` | 109 |
| `transform_feedback` | 9 |
| 合计 | 1000 |

各子组的用例内容以 CTS 清单为准。

运行方法：在开发板上用 `tools/cts/run-deqp-vk.ps1`，用例清单取 CTS 产物目录里的条件渲染分组文件。

```
pwsh -NoProfile -File C:\cts\run-deqp-vk.ps1 -PkgDir C:\cts\<产物目录> -Caselist C:\cts\vk-default\conditional-rendering.txt -Jobs 4 -WorkDir C:\cts\run-cond
```

结果：`results.csv` 与每批的原始日志在 `-WorkDir` 目录。产物目录的内容与运行选项见[一致性测试](../../../testing/conformance/cts/README.md)。

### 驱动包 30.26.1212.1805 的读数

开发板上跑过一次（CTS `vulkan-cts-1.4.4.2-0-gaa481ab6eb66a1c74768fabec453ea6e60f0ee0e`，4 个进程、28 s）：本组
1000 条里 Pass 352、NotSupported 642、Fail 6；清单前另加的 `dEQP-VK.info.device` 通过，所以运行汇总的 `CTS-SUMMARY`
写 Pass=353。

| 子组 | Pass | NotSupported | Fail |
|---|---|---|---|
| `clear_attachments` | 0 | 60 | 0 |
| `conditional_ignore` | 98 | 54 | 6 |
| `dispatch` | 138 | 142 | 0 |
| `draw` | 0 | 384 | 0 |
| `draw_clear` | 109 | 0 | 0 |
| `transform_feedback` | 7 | 2 | 0 |

6 条 Fail 全是 `conditional_ignore` 的光线派发（`trace_rays`、`trace_rays_indirect`、`trace_rays_indirect2` 与各自的
`_inverted`），qpa 原文是
`Unexpected result found in output buffer: expected 1 but found 0`（`vktConditionalIgnoreTests.cpp`）：三条
`vkCmdTraceRays*` 借道计算派发落地，被该处的跳过包装一起丢掉了。改法在驱动侧：`csf/panvk_vX_cmd_trace_rays.c` 在光追
派发期间把 `state.cond_render.suppressed` 置真，`csf/panvk_cond_render.h` 的包装在它为真时不录指令（不是靠 meta 关谓词，
见 [design.md](design.md) 的“不受影响的命令”）。这 6 条修好后本组 Pass 会超过 352，判据写的是下限，不用改。

642 条 NotSupported 不是同一个原因。按 qpa 里 `<Result StatusCode="NotSupported">` 的原文分类（把尾部的
` at <文件>:<行>` 去掉）：

| 原因 | 条数 | 落在哪些用例 |
|---|---|---|
| `VK_EXT_nested_command_buffer is not supported` | 574 | `draw` 384（整组）、`clear_attachments` 60（整组）、`dispatch` 78、`conditional_ignore` 52 |
| `Exclusive compute queue not supported.` | 64 | `dispatch.compute_queue.*` 的 16 个变体各 4 条 |
| `VK_EXT_shader_object is not supported` | 2 | `conditional_ignore.bind_shaders` 与它的 `_inverted` |
| `VK_EXT_multi_draw is not supported` | 2 | `transform_feedback.draw_multi_ext`、`draw_multi_indexed_ext` |

后三类是 CTS 按设备能力自己跳过的，不是本驱动的缺陷，也不会因为实现 `VK_EXT_nested_command_buffer` 而消失：
`dispatch.compute_queue.*` 要一条专用计算队列，本驱动只报一条图形+计算合一的队列族（属正常能力）；两条 `bind_shaders`
要 `VK_EXT_shader_object`、两条 `*_multi_*` 要 `VK_EXT_multi_draw`，两个扩展本驱动都不报。

### 为什么名字里没有嵌套的用例也要 `VK_EXT_nested_command_buffer`

要解释的是：`draw` 与 `clear_attachments` 的用例名里大多没有 `nested`，为什么也报缺这个扩展。CTS 源码不在仓库里，
也不下载，因此按仓库内能拿到的证据推断（qpa 原文、用例名分组、探针与 mesa 侧代码）：

- **要求落在各组共用的脚手架上，不落在被测的那条命令上。** `draw` 384 条全部跳过，包括
  `draw.condition_local_memory_expect_execution.draw` 这种名字里既没有 `nested_buffer` 也没有 `nested_inherited` 的变体；
  `clear_attachments` 60 条同样全部跳过。
- **同一组里能跑的那部分说明这不是“整组都要”的扩展清单。** `dispatch` 280 条里只有 78 条（名字带 `_nested_buffer` 或
  `nested_inherited`）报这一条，其余 138 条（`condition_host_memory_expect_execution`、`_secondary_buffer`、`_inherited`
  等）照常运行并通过；`conditional_ignore` 里报这一条的 52 条同样都带 `nested`。
- **qpa 的抛出行是同一个。** 574 条的原文都以 `vktTestCase.cpp` 的同一个抛出点结尾（`at vktTestCase.cpp` 加行号），
  与 `VK_EXT_shader_object`、`VK_EXT_multi_draw` 那 4 条相同；64 例专用计算队列是同一文件的另一个抛出点。同一个抛出点
  说明这句话来自测试框架里共用的设备能力检查（`checkSupport` 一类），不是各用例自己的逻辑。
- **结论**：1.4.4.2 的 `draw` 与 `clear_attachments` 把录命令的路径统一到了嵌套命令缓冲的准备方式上（两个子组都有一半
  变体是 `nested_buffer`／`nested_inherited`），非嵌套变体因此一起在共用检查里要求这个扩展；`dispatch` 与
  `conditional_ignore` 只在各自的嵌套变体里要求。也就是说，报了这个扩展之后能真正跑起来的是这 574 条，其中 444 条
  （`draw` 与 `clear_attachments` 整组）现在连非嵌套的绘制与清附件路径都测不到——本模块的绘制覆盖只能靠探针的
  `cond.11`～`cond.26`。这也解释了为什么“补探针的绘制与清除附件用例”和“改 `cts-cond` 判据”是同一件事的两半。
- **不确定度**：看不出这句检查写在 `vktConditionalRenderingTest` 一类基类里，还是写在两个子组各自调用的辅助函数里；
  两种写法的读数相同。没有 CTS 源码行号可引，上面四条就是仓库内能拿到的全部证据。

本驱动不实现 `VK_EXT_nested_command_buffer`（它要的是在次级命令缓冲里再录次级命令缓冲，与条件渲染的绘制路径
无关，实现成本远大于本项）。因此 `cts-cond` 的判据改成“没有硬失败 + NotSupported 的原因都在清单内 + Pass 不少于实测
下限”，见下一节。

一致性测试的用例都在离屏表面上运行，不创建窗口。

## 开发板判据

判据文件是 [board-checks.psd1](board-checks.psd1)，两个切片都离屏运行，无人值守。期望值取自上面两节，不另立门槛。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `cond` | 探针 `vkcompute -cond` 的 26 项，ARM64 与 x64 各运行一次 | 末行 `RESULT pass=29 fail=0 skip=0 exit=0`；缺省三项与 `cond.1`～`cond.26` 逐项 `PASS`，没有 `FAIL` 与 `SKIP`；绘制项的像素计数是 `background=3072 blue=640 green=384`、清附件项的 `background=3712 magenta=384`；内核日志干净 |
| `cts-cond` | `dEQP-VK.conditional_rendering.*` 整组 1000 条，清单前加 `dEQP-VK.info.device` 一条 | 没有 `Fail`、`Crash`、`Timeout`、`DeviceLost`、`InternalError`、`ResourceError`；NotSupported 的原因只许上一节那四条，清单以外的原因与没有原因的逐条判失败；`Pass` 不少于 352（本次实测值写成下限）；每条都有结果，运行脚本退出码 0；`dEQP-VK.info.device` 通过且记下的设备名是 Mali；内核日志干净 |

- `cts-cond` 按驱动名选设备：步骤设 `VK_LOADER_DRIVERS_SELECT=*panfrost*`，加载器只装本驱动的清单（`panfrost_icd.*.json`），开发板上另装的 Dozen 不进来，`deqp-vk` 的缺省设备号只能落到本驱动上。`dEQP-VK.info.device` 把所用设备的名字写进 qpa 日志，步骤取出写成一行 `CTS-DEVICE <名字>`，作为选对设备的读数。
- `cts-cond` 的 NotSupported 原因在跑完 CTS 之后从 qpa 取：每条 NotSupported 写一行 `CTS-NS <用例> <原因>`（去掉尾部的 ` at <文件>:<行>`，避免判据随 CTS 源码行号漂），另写一行 `CTS-NS-TOTAL <条数>`。判据用一条 `absent` 加否定环视核对原因清单，命中一行就是一条原因不在清单里的用例；qpa 在工作目录里、跑完就随系统清理，所以必须在这一步取出来。
- `cts-cond` 的 `Pass` 数写下限而不是定值：本组 1000 条里能跑多少由设备能力决定，写死会在 CTS 升版后假失败；掉到 352 以下说明能跑的用例变少了，那才是要看的信号。
- 开发板的 `C:\cts` 下没有 CTS 产物时，`cts-cond` 写一行 `CTS-MISSING`，整片记 `SKIP`。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-CMD-COND[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/csf/panvk_cond_render.h`、`mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_cond_render.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panvk` | `^meson test 退出码 0（` |
| `cond` | 切片 | `VK-CMD-COND:cond` | — |
| `cts` | 切片 | `VK-CMD-COND:cts-cond` | — |

- `code` 只取 [README.md](README.md)"代码位置"表里本模块独有的两个文件：跳过包装与两个入口。表里其余各行（命令缓冲、绘制、派发、预编译内核、几何段、meta、物理设备与探针 `vkcompute.c`）同时装着别的模块的代码，写进来会让别的模块的改动把本模块的读数判旧，因此不写进 `源码` 行；判据文件的 `Paths` 照"代码位置"表列全，改动这些文件时两个切片同样入选。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panvk` 套件，上面"主机单测"一节的 `panvk_cond_render_test` 在其中；套件里别的单测失败时这一项同样不通过。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-12 | 30.26.1212.1805 | `cts-cond`：本组 Pass 352、NotSupported 642（原因见“读数”一节的表）、Fail 6。6 条 Fail 是 `trace_rays*` 复用派发的跳过包装，由驱动侧的三条入口不套包装来修；NotSupported 的 642 条里 574 条缺 `VK_EXT_nested_command_buffer`（未实现） |
| 2026-12-12 | — | 探针 `vkcompute -cond` 的 26 项只在电脑上的 NVIDIA 驱动跑过（`RESULT pass=29 fail=0 skip=0 exit=0`，`--validate` 的 `errors=0`）；开发板上还没有跑过，见下面一行 |
| — | — | 开发板上没有跑过 `cond` 切片。D3D12 的预测走同一段条件渲染代码，开发板上通过（30.0.1129.954，`pred` `RESULT pass=24 fail=0 exit=0`，见 [D3D12 预测的测试](../../../d3d12/queries-indirect/predication/testing.md)） |
