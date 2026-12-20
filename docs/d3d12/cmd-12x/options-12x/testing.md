# 其它 12_x 选项的测试

本文件写三个动态状态在电脑上的单测分组、探针 `-x12` 的四项，以及上板时要核对的项。取值规则见 [design.md](design.md)，表项、脏位与日志行见 [reference.md](reference.md)。

## 电脑上的检查

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell，`<mesa 工作树>` 与 `<构建目录>` 换成实际路径）：

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| x64 的单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "d3d12_cmd_draw_test d3d12_cmd_bundle_test d3d12_cmd_list_test d3d12_rasterizer_vk_test"` | 四个 exe 的退出码都是 0 |
| 直接运行单测 | 依次运行上面四个 exe | 末行 `d3d12_cmd_draw_test: PASS (0 checks failed)`、`d3d12_cmd_bundle_test: ok`、`d3d12_cmd_list_test: ok`、`d3d12_rasterizer_vk_test: PASS (0 checks failed)` |
| 探针 | `mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源目录>`，再运行 `mesa\tests\out\x64\d3d12probe.exe -x12 -warp` | 见下面的"探针 `-x12` 的四项" |

meson 里这三个单测的测试名是 `D12-DRAW-DRAW (input assembly)`、Bundle 的对象用例与 `D12-CMD-LIST (object)`（命令列表表的下标与允许清单）；刷新的深度偏移优先规则在 `D12-DRAW-DRAW (rules)` 与两个动态状态的用例里。失败时打印第一处不符的表达式与行号。

### 用例分组

| 分组 | 覆盖的内容 |
|---|---|
| 装表 | 命令列表表的下标 70、71、72 分别是三个实现；下标 69 仍是桩 |
| 正反面参考值 | `pfnOmSetStencilRef(3)` 之后两值都是 3；`pfnOmSetFrontAndBackStencilRef(1, 2)` 之后正面 1、背面 2；刷新时后端收到 `(1, 2)`；`(2, 1)` 之后收到 `(2, 1)`；两值相同时后端只收到一组 `FRONT_AND_BACK` 的参数 |
| 深度偏移的取值 | 不给 `pfnRSSetDepthBias` 时取管线状态光栅化描述的三值；`RSSetDepthBias(-1000, 0, 0)` 之后取列表的三值；开关按常数项或斜率项非 0 判定（常数项 0、钳位 0.5、斜率 0 → 关；常数项 1 → 开；斜率 2 → 开；常数项 −1 → 开；三项全 0 → 关） |
| 换管线状态的恢复 | 设管线状态 A、`RSSetDepthBias(B)`、再设同一个 A：第三次绘制按 A 的三值；条带切断同一往返（列表设 `0xFFFF`、再设管线状态之后按管线状态的 `IBStripCutValue`） |
| 条带切断的有效值 | 八行：管线状态 0、列表没设 → 0；管线状态 0、列表设 1 → 1；管线状态 1、列表设 0 → 0；管线状态 1、列表没设 → 1；管线状态 2、列表设 1 配 32 位索引 → 不符；管线状态 0、列表设 2 配 32 位 → 2；管线状态 1、列表设 1 而拓扑不是带 → 不符；管线状态 0、列表设 3（表外）→ 3 且不符 |
| 表外取值 | `IASetIndexBufferStripCutValue(3)` 写一行原因、照存；绘制一侧按"不重启、不符"处理 |
| Bundle | 三种命令包：Bundle 里设管线状态与三项，重放时各调一次入口，重放里的绘制与执行之后调用方的绘制都按 Bundle 的值。Bundle 只设管线状态与三项、不绘制时，执行之后调用方的带索引绘制收到三项，再画不重发；调用方再设管线状态后深度偏移与图元重启按管线状态取、参考值不变。开发板实测的序列（运行时录的设缺省初始管线状态与拓扑未定义两个包在前）执行之后调用方的管线状态是缺省那份、拓扑未定义、深度偏移记为设过。条带切断的全部枚举值与表外值、模板参考值的边界值、深度偏移的特殊浮点值各录进 Bundle 执行一遍。用例与取值见 [Bundle 的测试](../../draw/bundles/testing.md) |
| 复位 | 复位把 `depth_bias_set` 与 `strip_cut_set` 清为假、三值与条带切断值清 0、脏位全置；两值参考值清 0 |
| 面板值 | 探针的 `opt_stencil_fb` / `opt_depth_bias` / `opt_strip_cut` 三项走真后端时各调一遍三个入口与刷新（用例在 `tests/d3d12_draw_panvk_cases.c`，随 `D12-PVK-DEV` 运行） |

输入值的取法：条带切断的枚举只有 0、1、2 三项，三个都输入一遍，再输入表外的 3 与 `0xFFFFFFFF`；深度偏移的三个浮点输入 0、正数、负数、`NaN` 与无穷，核对 NaN 照交；模板参考值输入 0、1、2、7、255 与 256。

## 探针 `-x12` 的四项

四项的共同前提是对应的能力位为 1：`opt_stencil_fb` 要 `IndependentFrontAndBackStencilRefMaskSupported`、`opt_depth_bias` 与 `opt_bundle` 要 `DynamicDepthBiasSupported`、`opt_strip_cut` 要 `DynamicIndexBufferStripCutSupported`。不满足时打印 `TEST <名字> SKIP a<序号> reason=<能力名>`。

四项都不经过渲染通道，与 `RenderPassTier` 和开关 `RK_D3D12_RPASS` 无关：层级 0 的那一遍里四项仍然运行，判定行与读回行应当与层级 1 的那一遍相同。

| 项 | 覆盖的内容 |
|---|---|
| `opt_stencil_fb` | 模板清为 2，比较 `EQUAL`，不剔除；左半是正面四边形、右半是背面四边形；`OMSetFrontAndBackStencilRef(1, 2)` → 只有右半画出；`(2, 1)` → 只有左半 |
| `opt_depth_bias` | `D16_UNORM` 深度清 0.5；管线状态带 `DYNAMIC_DEPTH_BIAS` 与 `DepthBias=0`，比较 `LESS`、画 z=0.5 → 不画；`RSSetDepthBias(-1000, 0, 0)` 之后画 → 画出；再设同一个管线状态后画 → 又不画（回到管线状态的值） |
| `opt_strip_cut` | 管线状态带 `DYNAMIC_INDEX_BUFFER_STRIP_CUT` 与 `IBStripCutValue=DISABLED`，16 位索引的三角形条带中间夹 `0xFFFF`；`IASetIndexBufferStripCutValue(0xFFFF)` 之后画 → 与静态 `0xFFFF` 管线状态画出的参照逐像素相同 |
| `opt_bundle` | Bundle 里设管线状态（带 `DYNAMIC_DEPTH_BIAS`、`DepthBias=0`）、三角形列表、顶点缓冲与 `RSSetDepthBias(-1000, 0, 0)` 并画一次，画进第一张目标；调用方执行之后换第二张目标、重清深度 0.5，不再设管线状态、拓扑、顶点缓冲与深度偏移，直接再画一次。两张都整张着色：第一张证明深度偏移在 Bundle 里能用，第二张证明带出到调用方。读回行先第一张、后第二张；不通过时原因行以 `in_bundle` 或 `after_bundle` 开头，写出是哪一张 |

电脑上的结果（WARP）：四项都 `PASS`；`opt_bundle` 的建立行十个 `hr` 都是 0，两行读回行都是 `judged=4096 mismatch=0`，末行 `RESULT pass=16 fail=0 exit=0`。`opt_bundle` 的 Bundle 在 WARP 上不移除设备：WARP 对图元拓扑未定义的绘制会移除设备，执行 Bundle 之后要重新设拓扑再画（见[探针：图形](../../testing/probe-graphics/README.md)的"`-x12` 的步骤"；这一处原因的查明过程见[探针：图形的测试](../../testing/probe-graphics/testing.md)的验证记录）。

## 开发板上的检查

`-x12` 一组离屏 64×64、读回比对，不开窗口，没有可见画面。

1. 以 `11_0` 等级运行 `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -x12`。能力行的 `stencil_ref_mask=1`、`dynamic_strip_cut=1`、`dynamic_depth_bias=1`；四项 `opt_*` 全部 `PASS`。整组末行 `RESULT pass=32 fail=0 exit=0`（开发板一次运行测两个硬件适配器，`RESULT` 是两个适配器的合计，每个适配器十六行 `PASS`、`rpass_resolve_rect` 一行 `SKIP`，见[渲染通道接口的测试](../render-pass-ddi/testing.md)）。
2. 核对同一次运行的驱动日志：`opt_depth_bias` 的三次绘制各有一行 `depth bias set: enable <0|1>, constant <g>, clamp <g>, slope <g> (list <0|1>)`——第一次 `enable 0`、末尾 `list 0`（取管线状态），第二次 `enable 1`、`list 1`，第三次 `enable 0`、`list 0`；`opt_stencil_fb` 两次设置各有一行 `stencil reference set: front <n>, back <n>`；`opt_strip_cut` 有一行 `IBStripCutValue=1 (set by pfnIASetIndexBufferStripCutValue)` 的详细行，没有 `IBStripCutValue=1 (...) ... cannot use it` 的原因行。
3. `opt_bundle` 另外核对（按新的做法尚未上板，以下是要核对的项）：`bundle close: list …: <值> packets` 的包数是 7，等于应用的 5 次调用加运行时在 Bundle 开头录的 2 个包。重放时调用方依次有 6 行：`pfnSetPipelineState`（初始的缺省那一份）、`pfnIaSetTopology: … topology 0, set=0`（运行时录的两条在前），然后是应用的 `pfnSetPipelineState`、`pfnIaSetTopology: … topology 4, set=1`、`pfnIASetVertexBuffers`、`pfnRSSetDepthBias: … depth bias stored: constant -1000, clamp 0, slope 0`；Bundle 里那次绘制有一行 `depth bias set: enable 1, constant -1000, clamp 0, slope 0 (list 1)` 与一行 `draw 6 x 1 recorded`（Bundle 里的值留在调用方）；调用方随后那次绘制有 `draw 6 x 1 recorded`、不再有 `depth bias set` 一行（值已在命令缓冲里）；没有 `no topology is set` 一行；内核日志没有页错误与超时恢复。
4. 以 `RK_D3D12_RPASS=0` 再运行一次：`$env:RK_D3D12_LEVEL='11_0'; $env:RK_D3D12_RPASS='0'; .\d3d12probe.exe -x12`。四项 `opt_*` 的 `TEST` 行、读回行与比较行和第 1 步相同：开关只让渲染通道改由运行时换算（见[渲染通道接口的测试](../render-pass-ddi/testing.md)），这四项的录制与执行不变；末行同为 `RESULT pass=32 fail=0 exit=0`。不相同时先确认两次运行用的是同一个驱动包与同一组环境变量。
5. 判读，按输出与日志原文对照下表：

| 现象 | 先查 |
|---|---|
| `opt_depth_bias` 第三次仍然画出 | 换管线状态时是否清了"设过"（`d3d12_cmd_draw_pipeline_changed`） |
| 任一组深度偏移的结果与上一包不同 | 换管线状态之后是否设了一次深度偏移 |
| `opt_stencil_fb` 两半都不画 | 两值参考值的刷新；PanVK 一侧两面相等与不等两条路径 |
| `opt_strip_cut` 与参照不同 | 有效值的来处（列表设过还是管线状态）；索引位宽与值的相符判定 |
| `opt_bundle` 两张都不着色，驱动日志有 `no topology is set … the draw is skipped` | Bundle 的继承：命令包里设拓扑的那一条有没有重放到调用方（`pfnIaSetTopology: … topology 4, set=1`） |
| `opt_bundle` 第一张不着色、第二张着色（`in_bundle …`） | Bundle 里那次绘制没用上深度偏移：`pfnRSSetDepthBias` 的重放行在设管线状态的重放行之后，之后有没有 `depth bias set: enable 1 … (list 1)` 一行 |
| `opt_bundle` 第一张着色、第二张不着色（`after_bundle …`） | 状态没有带出到调用方：先看重放行 `pfnRSSetDepthBias: … depth bias stored: constant -1000, clamp 0, slope 0` 在不在，再看调用方那次绘制前面有没有再写一行 `depth bias set: enable 1, constant -1000, clamp 0, slope 0 (list 1)`（值已在命令缓冲里时不再写）；拓扑有没有带出看 `pfnIaSetTopology: … topology 4, set=1` |
| `opt_bundle` 在板上移除设备 | 移除之前最后的驱动日志行与内核日志；WARP 上的移除是拓扑未定义的绘制造成的，板上先排除同一原因 |

电脑上的检查到此为止：单测通过，探针四项在 WARP 上通过，开发板上的读回与日志核对按上面的第 1～4 步执行。
