# 视图实例化的测试

本文件写视图实例化在电脑上的两个单测、探针 `-x12` 的视图实例化八项，以及上板时要核对的项。判定与理由见 [design.md](design.md)，表项、结构与日志行见 [reference.md](reference.md)。

## 电脑上的检查

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell，`<mesa 工作树>` 与 `<构建目录>` 换成实际路径）：

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| x64 的两个单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "d3d12_vinst_rules_test d3d12_pipeline_gfx_test"` | 两个 exe 的退出码都是 0 |
| 直接运行单测 | `& "<构建目录>\src\panfrost\d3d12\tests\d3d12_vinst_rules_test.exe"` 与 `...\d3d12_pipeline_gfx_test.exe` | 末行分别是 `d3d12_vinst_rules_test: PASS (0 checks failed)` 与 `d3d12_pipeline_gfx_test: PASS (0 checks failed)` |
| 绘制与查询一侧 | `...\d3d12_cmd_draw_test.exe`、`d3d12_cmd_pass_test.exe`、`d3d12_cmd_bundle_test.exe` | 末行 `PASS (0 checks failed)` 或 `ok` |
| 视口按视图生效的编译 | `...\d3d12_gfx_shader_compile_test.exe` 与 `...\<构建目录>\src\panfrost\vulkan\tests\panvk_viewport_array_test.exe` | 末行分别是 `RESULT PASS` 与 `RESULT pass (0 failure(s))`（见下面的"视口按视图生效的编译用例"） |
| 探针 | `mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 源目录>`，再运行 `mesa\tests\out\x64\d3d12probe.exe -x12 -warp` | 见下面的"探针 `-x12` 的视图实例化八项" |

meson 里的测试名是 `D12-X12-VINST (rules)` 与 `D12-PSO-GPSO`（后者包含建管线状态的用例），都在 `d3d12` 套件里。

### `D12-X12-VINST (rules)`

只 include `d3d12_vinst_rules.h` 逐值输入，不建设备、不写日志：

| 分组 | 覆盖的内容 |
|---|---|
| 五组成功例 | a、b、c、g 与个数 0：层掩码 `0x3`、`0x3`、`0x55`、`0x8`、`0x0`；视图号表 `0x4`、`0x1`、`0x3210`、`0`；视口表 `0`、`0x100`、`0x03020100`、`0`；要不要写视口号；个数 0 按不启用（摘要全 0） |
| 逐视图展开与拒绝例 | 同一层号用两次（d）、层号 8（e）、层号 `0xFFFFFFFF`、带几何段而 `multiviewGeometryShader` 为假、带外壳与域段而 `multiviewTessellationShader` 为假、报 `maxMultiviewViewCount=4` 时层号 4 都收下、标逐视图展开（核对原因短语、层掩码与视图号表为 0、份数等于视图个数、各视图的层号原值）；两项多视图特性报真时带几何与细分段的仍走多视图路径；个数 5（f）回 `E_INVALIDARG`；`multiview` 未启用、视口表非 0 而写不出 `ViewportIndex`（两条路径各一例）、数组为空、逐视图展开而层号要由顶点段写且 `shaderOutputLayer` 为假各一例，核对字段名、视图下标与取值 |
| 逐视图展开的参数 | 三个视图（层 2、0、5，视口 0、1、2，带掩码标志、带几何段）：实例掩码 `0b101` 选视图 0 与 2，录两次，号 1 的取值依次 0、2，层号 2、5，视口表 `0x00020100`，视图掩码 0；`0xFFFFFFF8` 与 0 一个都不选，`0xFFFFFFFF` 选三个；不带掩码标志时全部视图；多视图路径（c 例）第 4 份的视图掩码 `0x11`、两张表整份、层号 0 |
| 探针新三项的位置 | `vinst_gs`、`vinst_tess` 的 (0,0)、(0,1) 分别带几何段与细分段，`vinst_samelayer` 的 (0,0)、(1,0)：都走逐视图展开，各两份 |
| 变体 | a、c、g 的份数 3、15、1；每个变体的视图掩码按位序展开，与变体下标互为反函数；不带掩码标志时实际编 1 份 |
| 有效掩码与下标 | c 的 `0x5`、`0x0`、`0xFFFFFFFF`、`0x8` 与 b 的 `0x2`、`0x3` 六行逐行（下标 4、跳过、14、7、0、2）；实例掩码的高位不计入 |
| 标志 | 0x1 以外的位只记进 `unknown_flags` 而不算错（0x20、0x10 与 `0xFFFFFFFF`）；0 与 0x1 都可建 |
| 开发板实测的位置表 | 探针 `vinst_two`（`vinst_mask` 与 `vinst_query` 是同一组）与 `vinst_vp` 交给驱动的位置表与标志，按原样输入：两组的层掩码都是 `0x3`、视图号表都是 `0x4`；视口表分别是 0 与 `0x100`，要不要写视口号分别是假与真；带掩码标志时实际编 3 份；`vinst_vp` 第 1 个视图的视口号是 1 |

输入值的取法：这个 DDI 结构的取值由运行时按应用的调用填好交下来。DDI 的标志枚举只有 `NONE`（0）与 `ENABLE_VIEW_INSTANCE_MASKING`（1）两项，两个都输入一遍，再输入表外的位；`ViewInstanceCount` 输入 0～4 与 5；`RenderTargetArrayIndex` 输入 0～7 与 8（上限）、`0xFFFFFFFF`；`ViewportArrayIndex` 输入 0～3 与 `0xFFFFFFFF`。开发板实测的取值（RK3588，探针 `-x12`）是 `vinst_two`、`vinst_mask`、`vinst_query` 的位置 (视口 0, 层 0) 与 (视口 0, 层 1)，`vinst_vp` 的位置 (视口 0, 层 0) 与 (视口 1, 层 1)，四项的 `ViewInstanceCount` 都是 2、标志是 `NONE`（`vinst_mask` 是 `ENABLE_VIEW_INSTANCE_MASKING`）；期望与同一次运行的驱动日志里管线状态的建成行相同（`vinst views=2 mask=0x3 id=0x4 vp=0x00000000 vp-out=0 variants=1` 与 `vinst views=2 mask=0x3 id=0x4 vp=0x00000100 vp-out=1 variants=1`）。

### 建管线状态的用例

在 `D12-PSO-GPSO` 的单测里，覆盖：

| 分组 | 覆盖的内容 |
|---|---|
| 成功建 | a 例（两个视图的层号是 0 与 1，层掩码 `0x3`）：不带掩码标志编 1 份，建成行写 `vinst views=2 mask=0x3 id=0x4 vp=0x00000000 vp-out=0 variants=1`；带掩码标志按层掩码的三个非空子集编 3 份，三次编译的掩码依次是 `0x1`、`0x2`、`0x3`，建成行末项写 `variants=3` |
| 摘要与翻译选项 | 层掩码、视图号表与视口表存进对象（`d3d12_pipeline_gfx_get_info` 与 `d3d12_pipeline_gfx_view_instancing` 读回），并以 `vi_view_mask`、`vi_view_index_to_view_id`、`vi_view_id_to_viewport` 进入翻译选项；只有 1 份时请求第 2 份交回第 0 份并写一行原因 |
| 逐视图展开 | 同一层号用两次（视口 0 与 1）：建成，两次编译的视图掩码都是 0、号 1 依次 0 与 1、视口表 `0x00000100`、层号 0，建成行写 `vinst views=2 mask=0x0 id=0x0 vp=0x00000100 vp-out=1 variants=2`，另有一行 `view instancing drawn per view (2 draws per draw), layers 0/0/0/0, 0 layer-0 fallback variant(s): the same render target array index is used for two views`；层号 8：建成，编两份，第一份层号 8、第二份层号 0（越界时绑的一份），另一行写 `layers 8/0/0/0, 1 layer-0 fallback variant(s)`；层号 300 与 `0xFFFFFFFF` 两个视图：建成，编四份，下标 1 是视图 1 的层号 `0xFFFFFFFF`、下标 3 是视图 1 的层号 0 |
| 组合拒绝 | 与流输出同时出现回 `E_NOTIMPL`，原因行写 `stream output` |
| 缓存排除 | 带视图实例化的管线状态不进运行时着色器缓存；管线库按份存各段的键与序列化字节并另存 44 字节视图段，同描述带库引用时按份命中（编译 0 次，命中行带 ` with <N> variant(s)`）；原因行写 `view instancing present` |

其余判定只在规则头 `D12-X12-VINST (rules)` 的单测里覆盖：带几何段而 `multiviewGeometryShader` 为假、带外壳与域段而 `multiviewTessellationShader` 为假走逐视图展开、逐视图展开而 `shaderOutputLayer` 为假的拒绝、个数 5 回 `E_INVALIDARG`、数组为空、`multiview` 未启用、视口表非 0 而写不出 `ViewportArrayIndex`，以及未知标志（`0x20`、`0x10` 与 `0xFFFFFFFF` 只记进 `unknown_flags`）。规则头的单测另核逐视图展开的份数与下标：视图到层 2、0、5 时编 5 份，视图 0 与 2 越界时取下标 3 与 4，视图 1（层号 0）越界时仍取自己的下标 1；表外的下标不出参数。视图实例化与 DXBC 着色器同时出现回 `E_NOTIMPL` 这一条没有单测：管线状态一侧实现了这条拒绝（五个阶段都核），`D12-PSO-GPSO` 里没有 DXBC 外壳、域与几何段的语料。

`d3d12_shader_dxil_test`（`D12-DXIL-NIR`）核翻译库动态路径的拒绝，语料是 `gfx_vs_viewid`（只读 `SV_ViewID`）、`gfx_vs_layer`（只写 `SV_RenderTargetArrayIndex`）与 `gfx_vs_layer_viewid`（两者都有，`vs_6_1`）：只读视图号的一段正常译出、码流里没有集号 65535；只写层号的一段作为最后一段（没有几何段）时拒绝、`unsupported` 为真，原因写 `multiview compatible=0` 与 `writes that output as the last pre-rasterization stage`；同一段在带几何段的管线里正常译出；写层号又读视图号的一段在带几何段的管线里拒绝，原因写 `reads SV_ViewID`；不带视图实例化时正常译出。

### 视口按视图生效的编译用例

位置表带不同的视口号时，视口号要在 PanVK 编译顶点段时按视图生效（[design.md](design.md) 的"按视图选视口"）。这一层由两个单测覆盖，输入都含探针 `vinst_vp` 的管线状态：视图掩码 `0x3`、视图号表 `0x4`、视口表 `0x100`、要写视口号。

`d3d12_gfx_shader_compile_test`（`D12-GSH-COMP`）走生产入口 `panvk_d3d12_internal_gfx_shader_compile`，交下去的视图掩码与两条特化常量同 `d3d12_shader_panvk.c`。四个输入各编两遍，看顶点段硬件变体读了哪些系统值：

| 输入 | 设备不按视图取视口号（Vulkan 驱动建的设备） | 设备按视图取视口号（D3D12 的内部设备） |
|---|---|---|
| 单视图 | 读 0 号视口的系统值，不读视口数组 | 相同 |
| 两个视图，没有视口表（`vinst_two` 的管线状态） | 同上 | 相同 |
| `vinst_vp` 的管线状态：视图 1 进 1 号视口 | 同上 | 读视口数组（地址与活动视口个数），不再读 0 号视口的系统值 |
| 同两个视图，视口表反过来：视图 0 进 1 号视口、视图 1 进 0 号视口 | 同上 | 同上，编出的二进制与 `vinst_vp` 的不同 |

设备不按视图取视口号时，四个输入的顶点二进制与加这一项之前逐字节相同：散列（FNV-1a，64 位）取自那时同一输入编出的二进制。单视图与没有视口表的输入在设备按视图取视口号时二进制不变。

`panvk_viewport_array_test` 的用例 13（套件 `panfrost`）直接测 PanVK 编译器里出问题的这一步。它按翻译库译出的形状建顶点程序（`ViewIndex` 按视图号表反查视图号，视图号按视口表取视口号，写 `ViewportIndex`），按驱动的编译次序降到视口降低，`panvk_nir_lower_viewport_index` 的第三个实参 `per_view` 先给假、再给真：

| 分组 | 覆盖的内容 |
|---|---|
| 四组表 | 开发板实测的 `vinst_vp`（视图掩码 `0x3`、视图号表 `0x4`、视口表 `0x100`）；同两个视图视口表反过来（`0x1`）；规则头的 b 例（`0x3`、`0x1`、`0x100`）与 c 例（`0x55`、`0x3210`、`0x03020100`） |
| `per_view` 为假 | 降低返回假，`2 × 视图数` 条视口读都在，NIR 逐字不变 |
| `per_view` 为真 | 降低返回真，一条视口读不剩，NIR 通过校验 |
| 运行结果 | 循环展开、常量折叠之后，每个视图的位置变换读两条记录，它们在视口数组里的字节偏移是"视口号 × 32"（缩放）与"视口号 × 32 + 16"（偏移）；`vinst_vp` 的视图 0 读字节 0 与 16，视图 1 读字节 32 与 48 |
| 越界 | 活动视口只有 1 个时，视口号不小于 1 的视图落到 0 号视口（字节 0 与 16），与不分视图时同一条规则 |
| 没有视口表 | `vinst_two` 的管线状态：`per_view` 为真也返回假，视口读都在（全部视图在 0 号视口，读 0 号视口的系统值等价） |

用例 14 核那条 deref 链无法创建时的处理：把编好的程序里视图 1 的视口号写所读的那条链改坏，一次让最下面一层的下标不是常量，一次在这样的一层上再接一层。两次都是视图 0 的两条读仍然换成记录读，视图 1 的两条读留下，NIR 通过校验，mesa 日志写出那条原因行。

### 绘制与查询的用例

在 `D12-DRAW-DRAW`、`D12-RT-PASS`、`D12-DRAW-BNDL` 的单测里，覆盖：

| 分组 | 覆盖的内容 |
|---|---|
| 有效掩码 | c 例：掩码 `0x0` 跳过（后端没有绘制）；`0x5` 选变体 4、开通道掩码 `0x11`、图形状态掩码 `0x11`；随后 `0xFFFFFFFF` 选变体 14、通道重开为 `0x55`；a 例不带掩码标志时恒为 `0x3`、下标 0 |
| 层数不够 | 两层的渲染目标配 c 例：写一行、跳过 |
| 通道重开 | 同一绑定、掩码从 `0x3` 变 `0x1`：结束一次、开一次 |
| Bundle | 调用方掩码 `0x3`；Bundle 设管线状态与拓扑、不设掩码、画一次 → 这次绘制按掩码 0 跳过，执行后调用方的掩码是 `0x0`，调用方不再设掩码再画 → 仍跳过；调用方设 `0x3` 再画 → 变体下标 2；调用方设 `0x1`，另一个 Bundle 设 `0x2` 并画一次 → 里面那次绘制按 `0x2`（变体下标 1），执行后调用方是 `0x2`，调用方随后再画仍按 `0x2`（通道不重开）；Bundle 里设的掩码 `0x0`、`0x1`、`0x80000000`、`0xFFFFFFFF` 原样存进调用方，有效层掩码依次是 0、`0x1`、0、`0x3` |
| 矩形清除 | 多视图通道开着时带矩形的清除：先结束通道，再按掩码 0 的小通道清 |
| 分段查询 | 多视图通道（`0x3`）里开始与结束一次遮挡查询：取 2 个连续槽、待汇集表两项；非多视图通道仍是 1 项；通道外开始、进多视图通道后重取槽 |
| 逐视图展开 | 三个视图到层 1、0、1（同一层号用两次），带掩码标志，8 层的附件：掩码 `0x5` 录两次绘制，通道与图形状态的视图掩码 0，图形状态交一次，后一次绑的是第 2 份着色器；同一管线状态再画一次只换着色器（绑定两次、图形状态不重交）；`0x2` 只画视图 1（第 1 份）；`0x0` 不画。1 层的附件配 `0x5`：两个视图的层号 1 越出通道的 1 层，照画两次、绑下标 3 与 4（层号 0 的两份），写一行 `has RenderTargetArrayIndex 1 but the render pass has 1 layer(s), this view is drawn into layer 0`，列表不进出错态；`0x7` 依次绑下标 3、1、4 |
| 层号不小于 8 与越过 256 | 三个视图到层 8、300、255，512 层的附件：通道开成 256 层，三次绘制依次绑下标 0、4、2（层号 300 的视图画进 0 号层，不由硬件截成 44 号层），说明行只写层号 300 一个；8 层的附件上三个视图都越界，依次绑下标 3、4、5 |
| 间接执行 | `D12-CMD-DINDR` 的单测（`d3d12_indirect_test`）：两个视图同在层 0 的管线状态，不改状态与改状态两种图形签名各录两次（`cmd_draw_indirect` 与 `cmd_draw_indirect_state`，参数缓冲与补丁表相同），两次之间换一次着色器（第 1 份）；谓词区间只开关一次、开在第一次之前、关在第二次之后；改状态的签名换第二份着色器失败时只录一次、按后端失败处理、不写 `commands executed with state arguments`，谓词区间照样关掉 |

`D12-GSH-COMP` 的单测（`d3d12_gfx_shader_compile_test`）另核 PanVK 一侧写层号的一步：顶点段写层号 9 一次、几何段在两条 `emit_vertex` 之前各写层号 1、层号 0 不改程序、自己已写 `Layer` 的顶点段不改、片元段回假。

## 探针 `-x12` 的视图实例化八项

八项的共同前提是 1006 的 `ViewInstancingTier` 不低于 1；不满足时打印 `TEST <名字> SKIP a<序号> reason=view_instancing_tier`，不计入 `RESULT`。

| 项 | 覆盖的内容 |
|---|---|
| `vinst_two` | 两层数组目标，`ViewInstanceCount=2`，位置 (0,0) 与 (0,1)；顶点着色器按 `SV_ViewID` 把四边形放在左半或右半，像素着色器按 `SV_ViewID` 输出两种颜色 → 第 0 层左半是颜色 0、第 1 层右半是颜色 1，其余是清除色 |
| `vinst_vp` | 位置 (0,0) 与 (1,1)，两个视口（左、右半）→ 第 0 层左半、第 1 层右半各有四边形 |
| `vinst_mask` | 带掩码标志，`SetViewInstanceMask(0)` → 两层都不画；`0x2` → 只有第 1 层；`0x3` → 两层 |
| `vinst_query` | 遮挡查询包住一次两视图绘制 → 结果等于两层读回的四边形像素数之和（两层各 2048，合计 4096） |
| `vinst_sysval0` | `ViewInstanceCount=0` 的管线状态，像素着色器输出 `SV_ViewID` → 全为 0 |
| `vinst_gs` | 带几何段（逐视图展开）：位置 (0,0) 与 (0,1)，顶点着色器画整张，几何着色器按 `SV_ViewID` 把三角形压到一半宽、放进左半或右半 → 第 0 层左半是视图 0 的颜色、第 1 层右半是视图 1 的颜色，其余为黑 |
| `vinst_tess` | 带外壳与域段（逐视图展开）：同一组位置，两个 3 控制点补丁覆盖整张，三角域、细分因子 1，域着色器按 `SV_ViewID` 放进左半或右半 → 与 `vinst_gs` 相同 |
| `vinst_samelayer` | 两个视图同在第 0 层（逐视图展开）：位置 (0,0) 与 (1,0)，两个视口（左、右半），顶点着色器画整张 → 第 0 层左半是视图 0 的颜色、右半是视图 1 的颜色，第 1 层全黑 |

后三项的画面都是一次性的离屏绘制，读回后比对，不上屏。

电脑上的结果（WARP）：八项 `PASS`，说明 WARP 报告 `ViewInstancingTier=1` 时静态视图实例化可用，带几何段、带细分段与两个视图同在一层的三种写法在参考实现上画出的就是上表的期望。WARP 的实际值见下面的"开发板上的检查"第 1 步的对照。

## 开发板上的检查

`-x12` 一组离屏 64×64、读回比对，不开窗口，没有可见画面。

1. 以 `11_0` 等级运行 `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -x12`。能力行的 `view_instancing_tier=1`（开发板是架构 10 且 `RK_VK_GS` 未关，着色器模型不低于 6.1，因此报 1）；八项 `vinst_*` 全部 `PASS`；`vinst_query` 的 `occ=` 等于两层像素数之和。
2. 核对同一次运行的驱动日志：`pfnGetCaps: Type=1006 ViewInstancingTier=1: ...` 一行；`pfnCreateDevice` 没有 `view instancing differs from adapter` 与 `the backend did not report the graphics capabilities` 两行之一；八项的管线状态各有一行 `pfnCreatePipelineState: graphics pipeline state ... view instancing present` 或建成的摘要行（多视图路径 `vinst views=2 mask=0x3 ...`，逐视图展开的三项 `vinst views=2 mask=0x0 ... variants=2` 加一行 `view instancing drawn per view (2 draws per draw)`）；没有 `rejected: ViewInstanceCount=` 开头的行，也没有 `this view is not drawn` 与 `writes its own Layer output` 两种行。
3. 判读，按输出与日志原文对照下表：

| 现象 | 先查 |
|---|---|
| 八项全部 `SKIP reason=view_instancing_tier` | 1006 的层级判定：GPU 架构号、`RK_VK_GS`、报出的着色器模型；`pfnCreateDevice` 的三项核对行 |
| `vinst_*` 只有第 0 层有内容 | 编译、通道与图形状态三处的视图掩码是否相同 |
| `vinst_vp` 第 1 层全黑，不符的像素是目标的一半（64×64 时 2048 个） | 视口号没有按视图生效：两个视图的位置都按 0 号视口变换，四边形落在左半；片元段按第 1 个视图的视口号 1 取右半的裁剪框，把它全丢掉。查 PanVK 编译是否走按视图的入口（`panvk_device.h` 的 `per_view_viewport_index`），以及 mesa 日志里有没有"按视图取视口号的降低"的原因行（[reference.md](reference.md)） |
| `vinst_vp` 第 1 层的四边形落在左半 | 位置按 0 号视口变换，片元段也按 0 号视口的裁剪框判：varying 缓冲固定槽里的视口号没有按视图写 |
| `vinst_query` 结果偏大或邻近查询被改 | 分段查询的连续槽（N 是否为掩码的位数） |
| 页错误或超时恢复 | 多视图通道的层数核对；查询槽越过池的末尾 |
| `vinst_gs`、`vinst_tess` 只有第 0 层有内容 | 逐视图展开的层号没有写出：PanVK 编译入口的 `panvk_d3d12_fixed_layer_apply` 是否作用在最后一个光栅化前的阶段（几何段或域段），几何链里的 `Layer` 是否传到光栅段 |
| `vinst_gs`、`vinst_tess` 两层的内容在同一半 | `SV_ViewID` 没有按视图取：两份着色器的号 1 特化常量是否分别是 0 与 1 |
| `vinst_samelayer` 第 0 层只有左半 | 视口号没有按视图生效：视口表 `0x100` 是否进了号 2，最后一个光栅化前的阶段是否写 `ViewportIndex` |

Bundle 不继承调用方的掩码、没设掩码的 Bundle 执行之后调用方的掩码留在 0：开发板上还没有判据，探针没有对应的项；电脑上的实测（WARP 与硬件适配器）见 [Bundle 的测试](../../draw/bundles/testing.md) 的"验证记录"。

电脑上的检查到此为止：两个规则头与管线状态的单测通过，`-x12` 的八项在 WARP 上通过，开发板上的读回与日志核对按上面的第 1～3 步执行。
