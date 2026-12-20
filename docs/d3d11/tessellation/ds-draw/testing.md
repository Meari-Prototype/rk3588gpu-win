# 域着色器绘制的测试

本文件写 rast 段的单测、探针与本机能核到什么程度。取值与换算见[参考](reference.md)，理由见[设计](design.md)。

## 单元测试

两个目标，都在 `src/gallium/drivers/panfrost/`，注册在 `src/gallium/drivers/panfrost/meson.build`（启用 gallium panfrost 的档）与 `src/panfrost/lib/kmod/meson.build`（默认 x64 档，用 `not with_gallium_panfrost` 避免同名注册两次），套件 `panfrost`。先编 `-Dbuild-tests=true` 的 x64 档再运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d11-tess-x64
` | 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| `pan_tess_chain_test` 的绘制图元 | 点模式 × 三个域；等值线域（点模式关）；三角域与四边形域，其中三角域再加绕向置位 | 点模式优先于域，三个域都落点；等值线域落线；其余落三角形，绕向不改图元 |
| `pan_tess_chain_test` 的八种组合 | 绕向两种 × 剔除正面与背面 × `FrontCounterClockwise` 两值，逐组合用换算出的面朝向位推硬件结果，再与 D3D 的规则比 | 十六次比较全相同，八种组合里正好四种画（全画或全不画都说明换算少了一项） |
| `pan_tess_chain_test` 的点与线 | 点输出拓扑两遍（面朝向位两值，点大小恒 1.0f）；点模式带绕向位；等值线域两遍 | 点与线的面朝向位原样传（不读）；绕向在点与线上不换算；点大小 1.0f |
| `pan_tess_stats_test` 的布局 | 计数缓冲前四格对 pre-GS 的 `PIPE_STAT_QUERY_*` 换算；其余各格的位置与总长 | 前四格在 0、4、8、12 字节；输入装配统计内核的格排在其后，不与前四格重叠；九格 36 字节 |
| `pan_tess_stats_test` 的地址分配 | 三种路径（直接进光栅化器、经几何链、补丁）与一个枚举之外的取值 | 前三格三种路径相同；两格 C 只在直接进光栅化器时写；补丁时图元数那一份写 `hs_invocations`；枚举之外只写前三格 |
| `pan_tess_stats_test` 的补丁绘制 | 真实输入的六笔补丁绘制（见"真实输入"），内核的加数按 poly 的 `poly_increment_counters` 的写法在主机内存上做 | `HSInvocations` 与 `IAPrimitives` 是补丁总数，`DSInvocations` 与两格 C 各等于细分器与前缀和加的那个数 |
| `pan_tess_stats_test` 的窗口与回绕 | 查询之前已有计数、查询内混着三种路径；各格跨过 2^32 | 只算查询内的差；两格 C 各路只加一遍；32 位相减按无符号回绕算 |

绘制状态的换算（`pan_tess_rast_state`）与统计的换算（`pan_pipeline_stats_convert`）都是头文件里的纯函数，单测与驱动用同一份。真正画 rast 段要批次、命令流与能执行细分的设备，电脑上都没有：本机核的是换算与记账，派发与绘制由开发板上的探针验。

## 真实输入

72、96、216 三个输出绘制参数的真值取自 Vulkan 细分的开发板快照（[Vulkan 细分 › 测试](../../../vulkan/gs-tess-so/tessellation/testing.md)的"细分器输出快照的参照"与"四边形域的参照"两节），域点数取自同一批 CPU 参照；探针的读数取自本机 WARP 的实测记录（[探针 › 曲面细分](../../validation/probe-tess-gs/testing.md)的实测表）。本模块自己的细分在开发板上的读数见下表；`-swdll -tess` 在本机整组记 SKIP。

| 用例 | 域 / 划分 / 输出拓扑 / 级别 | 索引数 | 域点数 | 来源 |
|---|---|---|---|---|
| `tri integer 4` | 三角 / 整数 / 三角形 / 4 | 72（`{72, 1, 0, 0, 0}`） | 19 | Vulkan 细分的开发板快照 |
| `quad integer 4` | 四边形 / 整数 / 三角形 / 4 | 96（`{96, 1, 0, 0, 0}`） | 25 | 同上 |
| `quad integer 5.4` | 四边形 / 整数 / 三角形 / 5.4 | 216（`{216, 1, 0, 0, 0}`） | 49 | 同上（那一笔的绘制级拓扑是点表，引擎侧 `points_mode` 为 0） |
| `tri integer 5.4` | 三角 / 整数 / 三角形 / 5.4 | 162 | 不核 | Vulkan 侧的 CPU 参照 |
| `isoline 4` | 等值线 / 整数 / 线 / 4 | 32（16 条线段） | 20 | 探针实测 |
| `quad point 4` | 四边形 / 整数 / 点 / 4 | 25 | 25 | 探针 `tess_domain_so` 的 `quad/point/fac-all-4` 一组记录数 |

索引数换成 C 的两格按细分输出的图元算：三角形除 3、线段除 2、点不除——前缀和内核按 `poly_tess_params` 的 `points_mode` 与 `isolines` 选同一个除数。

## 探针

进程里设 `RK_UMD_ALLOW=fl11probe.exe` 与 `RK_UMD_FL11=1`；本机只能对参照设备（`-warp`）验证探针自身。

| 子测试 | 与本模块的关系 | 本机 WARP 的读数 |
|---|---|---|
| `tess_winding` | 四种输出拓扑里的两种绕向 × 剔除正面与背面 × `FrontCounterClockwise`，八种组合各画进一个 8×8 区域 | `TEST tess_winding PASS … each region solid or culled, at least one region drawn, dut == ref bitwise`；哪几区满色不打印，期望值由 D3D 的规则推出（[设计](design.md)的"与剔除方式的组合"） |
| `tess_primid` | 3 个补丁 × 2 个实例：外壳把 `SV_PrimitiveID` 写进补丁常量，域输出它与自己读到的值；像素着色器（没有几何着色器）把补丁号画成颜色 | 流输出 432 条逐位一致、`hs==ds yes`；补丁号逐实例从 0 起算（`inst 16: pid 0..2, inst 32: pid 0..2`）；整图逐位一致且有图元编号色 |
| `tess_stats` | 三角域、因子 4 的 2 个补丁，查询包住这次绘制 | `HSInvocations dut=ref=2` 进判据（还要求等于补丁数）；`DSInvocations dut=144 ref=144`、`CInvocations dut=48 ref=48`、`IAPrimitives dut=2 ref=2` 打印不判 |

`tess_stats` 的 144 与 48 是「2 个补丁 × 三角域因子 4 的 72 个域点」与「72 除以 3 个图元再乘 2」两个数，与上表的 `tri integer 4` 一行同源。`DSInvocations` 与 C 不进判据的原因是 D3D 允许实现复用域点（[推断]），两边各自打印以免判据比定义严。

## 本机自测

| 项 | 判据 |
|---|---|
| x64 单测 | `meson test` 0 失败，条数不比改动前少 |
| 单测本身 | 末行 `pan_tess_chain_test: all checks passed`、`pan_tess_stats_test: all checks passed` |
| ARM64 用户态驱动 | 退出码 0、`FAILED 行：共 0`，改动文件 0 新警告 |
| 桌面合成的着色器重放 | 59 个 `.dxbc` 的 `bin_hash` 与基线逐条相同——本模块改了 `csf_emit_draw_state` 的图元编号位与位置流格式，不涉这两项的绘制取值必须不变 |
| 非细分绘制 | 资源表阶段、索引缓冲与计数寄存器与改动前相同（`csf_emit_draw_state` 只对写图元编号或渲染目标数组索引的绘制换格式） |

## 开发板测试

在开发板上按[探针 › 曲面细分](../../validation/probe-tess-gs/README.md)的 `-tess` 组验，进程里设 `RK_UMD_FL11=1`，判 `RESULT … fail=0 skip=0`。与本模块直接相关的是上表三项，另有一项只能上板看：

- 点大小：`tess_domain_so` 的点模式两组不画点（点画进渲染目标会损坏参照设备的流输出状态），点大小的读数要另起一笔把点画进目标，本次不做。
- 八种组合里"哪几区满色"：探针只判每区满色或全黑、两边逐位一致，不打印哪几区满色。出现不一致时先看是哪几行错：四行全错是面朝向位取反的常数反了，只有逆时针那两行错是声明的绕向没有取到外壳的 NIR。
- 补丁号：`tess_primid` 与 `tess_inst` 两处读数在 WARP 上同口径（逐实例从 0 起算）；板上不一致时改的是记下的口径与探针判据，不是 poly 的算式（跨实例连续计数要改 `src/poly`）。
- **`tess_raster` 两边读到的是不同的东西，根因在"域到像素按寄存器号配对"。** 包 30.0.1107.944 的读数是 `dut vs ref px (0,0) ch 1: got 0x00 want 0xfb`；包 30.0.1107.1908 加了按语义序号改号之后变成 `ch 0: got 0x02 want 0x00`。用同版本 fxc 核过两份字节码：探针的像素着色器 `ps_raster` 把 `TU`、`TV` 压在输入寄存器 `v0.x`、`v0.y`（`SV_Position` 在 `v1`、没用到），域着色器把 `TU/TV/TW` 写在 `o1.xyz`、`TPID` 在 `o2.x`。原体的反汇编是 `dcl_input_ps linear v0.x` 与 `v0.y`（签名里 `TU` 在寄存器 0 的 x、`TV` 在 y、`SV_Position` 在寄存器 1）。早先存档的 PS 反汇编取自**改过 PS 体**的调试探针（体改成 `float4(pos.x, pos.y, …)`），它的签名行不能单独用来判原体读哪个寄存器；上两句取自原体重编后的反汇编（同一份探针源码、PS 体未改）。
- **参照设备按寄存器号把域的输出交给像素的输入**：`v<r>` 取域的第 `r` 个输出寄存器。域的输出寄存器 0 是 `SV_Position`（系统值），像素的 `v0` 因此读到**位置**，不是 `TU`/`TV`。本机用同一份探针在 WARP 上运行 `-warp -tess` 并打印 `tess_raster` 的前几个像素，读到 `(0,0)=00fb80ff`：R 只在右半随位置 x 上升（`pos.x` 按 UNORM 夹到 0），G 只在上半随位置 y 上升。整幅的 `R = clamp(pos.x)`、`G = clamp(pos.y)`，与上面 c 通道的读数一致。两张参照图（因子 4 与 8）逐字节相同。
- **为什么只有 `tess_raster` 中。** 其余读 varying 的项都没有 `v0` 的通用输入：`tess_stats`、`tess_winding` 的像素只读系统值或常量，`tess_primid` 的光栅一遍只读 `SV_Position` 与 `SV_PrimitiveID`（系统值）。`tess_cp`/`tess_idx`/`tess_so` 走流输出，不经过 rast 段的像素输入。三角/四边形的区别不是原因。

**修法：** 阶段之间按寄存器号对接，见[设计](design.md)的"输出与像素输入按寄存器号对接"：前端把域 `o0` 的位置另写一份到 `GENERIC[0]`，驱动在像素着色器读 `v0` 时留下这一份、不读时删去。

- **单测**：`pan_tess_compile`（`pan_tess_compile_test.c`）的 `run_tes_register_mirror_case` 按这组实测（域 `o0` 位置、`o1` 的 `TU/TV/TW`，另写份 `VAR0`）核像素读 `v0` 时 `VAR0` 留下、只读 `v1` 时删去，域自己的 `VAR1` 不动；`run_tes_domain_owns_register0_case` 按 SubD11（`o0`～`o4` 普通、`o5` 位置）核另写份 `VAR5` 被删、`VAR0` 只有域自己那一条、整条编过 v10。前端一侧 `ShaderTGSI_test` 的 `test_register_mirrors` 用开发板落盘的两份实测字节码核另写表。
- **日志**：域硬件变体编成时那一行的括号里写 `register mirrors 0x%x dropped 0x%x`（前端交的另写表与这一份删去的）。

**下板判据**：同一个四边形域、一个补丁的绘制，分别接两份像素着色器——一份把 `TU`/`TV` 写在 `v0`（探针 `tess_raster`），一份加读 `SV_Position`（通用项排到 `v1`）——各画一次。第一份的变体行写 `register mirrors 0x1 dropped 0x0`，`(0,0)` 的 R、G 与参照逐字节一致（`R=0x00`、`G=0xfb`）；第二份写 `dropped 0x1`，`sm5_eval` 一类既有项不回退。两份都过、且 `tess_cp`/`tess_idx`/`tess_winding` 仍通过，才算成立。第一份仍读 0 时，先看变体行的两个掩码，再看 vary 描述符。

## 记录里的某一个字不符：先核捕获

`tess_idx` 的读数是被测设备第 0 条记录的第 2 个字 `0x00000080`、参照设备 `0x00000000`。这个字是流输出声明里的第三条（`TW`），探针给它的期望值是四个控制点 `pos.z` 的和 18.0（`0x41900000`），两边都不是这个位形。先要确认它捕获的是哪条声明、哪个分量，而不是继续按 18.0 比。

前端的 `SO decl … entry …` 行逐条给出"声明的寄存器号 → 域程序的哪个 TGSI 输出、哪几个分量、装进记录的哪个字"（[细分接几何着色器 › 参考](../tess-gs-so/reference.md#日志行)）。这几行与上面那行同一处（`Shader.cpp` 的 `CreateStreamOutVariant`，把 D3D 输出寄存器号换成 TGSI 输出号的地方），不经详细开关、建状态时就写，前 8 个状态与之后每 64 个各一遍。

取法与判据：进程里设 `RK_UMD_FL11=1` 运行 `fl11probe -tess`，在驱动日志里按 `tess_idx` 那一笔的 `SO decl %u entry %u` 找四行。探针的声明是 `TU`（寄存器 1 的 `x`）、`TV`（寄存器 1 的 `y`）、`TW`（寄存器 1 的 `z`）、`TPID`（寄存器 2 的 `x`），记录里的字偏移依次 0、1、2、3（同版本 fxc 编检过：`SV_Position` 在寄存器 0，`TU`、`TV`、`TW` 在寄存器 1 的 `x`、`y`、`z`，`TPID` 在寄存器 2 的 `x`）。

对上时四行应当是：`D3D output register` 依次 1、1、1、2；前三条的 `TGSI output` 相同、`component` 依次 `0..0`、`1..1`、`2..2`，第四条是另一个 `TGSI output`、`component 0..0`。**三条共用一个 TGSI 输出是正常的**：`TU`、`TV`、`TW` 是同一个 D3D 寄存器 1 的三个分量，换算后落到同一个域程序输出上，靠分量区分。

判错只看同一个（`TGSI output`，`component`）对出现两次——那说明同一个分量被两条声明各写了一遍。对上时捕获没有错，第 2 个字不符就到下一项（控制点取值）；出现重复的（输出，分量）对时，问题在这一步，不在 rast 段。

开发板上这一笔只执行了 `tess_records_eq` 的逐位比较。那个函数报第一处不同就返回，第 0 条记录第 2 个字之后的字节没有比较过，`tess_idx_rec_ok` 的逐条自查（补丁号 0、域坐标在 [0, 1]）与 `tess_records_sane` 也都没有执行。下面三项因此都**还没有排除**：

- 记录的整体错位：要一次读全 96 条记录全部四个字的读数（探针改成不给第一处不同就返回，探针不在本模块的改动范围）。D3D 驱动没有流输出的写记录，驱动一侧没有可打开的读数。
- 域坐标 `u`、`v`：要 `tess_idx_rec_ok` 的自查真正执行（逐位比较先通过），或者直接读记录的第 0、1 个字（`TU`、`TV`）。
- 控制点的单个 `pos.z`（3、4、5、6）：记录里只有四个 `z` 的和（第 2 个字），没有单个 `z` 的可读取法——域着色器只把和写进 `TW`。要单独读得另加一处读数（例如域着色器把某个控制点的 `z` 写到自己的另一个输出，或读顶点缓冲第 2～5 个元素的 `z`），现有探针与驱动日志里都没有。这一项只能靠第 2 个字与 18.0 对：对上即与探针写进顶点缓冲的那四个值一致，对不上则按上面两条（捕获、整体错位）先排。

已经排除的一项：记录条数——两侧扫描都回 96 条、`ok`，不是被截断或多写。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-06 | 开发板，包 30.0.1106.355，`RK_UMD_FL11=1` | `tess_raster`、`tess_winding` 像素不符；`tess_primid` 建外壳时报 `0x8007000E`；`tess_cp` 六种外壳 432 条记录与参照逐位相同 |
| 2026-11-06 | 开发板，包 30.0.1106.1134，`RK_UMD_FL11=1` | `tess_raster`、`tess_winding` 像素仍不符；`tess_primid` 的 `0x8007000E` 来自前端：外壳着色器输出 `o0` 同时声明为细分因子与补丁常量，翻译失败（前端已改，见[接口 › 测试](../ddi/testing.md)）。两项面朝向的读数此前只有像素：rast 段另有一行状态（`panfrost: tess rast state:`，每个（外壳，域）组合第一次绘制时写一次），上板时一次就能把声明的输出拓扑、外壳记下的绕向、光栅化状态的 `FrontCounterClockwise` 与给出的面朝向位对上 |
| 2026-11-07 | 开发板，包 30.0.1107.944，`RK_UMD_FL11=1` | `tess_winding` 转为通过（三角域、八组绕向/剔除/`FrontCounterClockwise` 两边逐位一致）；`tess_raster` 从"第一个像素没有覆盖"变成 `(0,0) ch 1: got 0x00 want 0xfb`。rast 状态行仍是声明顺时针、面朝向 `cw`、图元 `MESA_PRIM_TRIANGLES`。`tess_stats` 通过（域点 `38` 对参照 `144`，打印不判）。按 fxc 的两份字节码核对，根因是域输出 `o1→VAR1` 与像素输入 `v0→VAR0` 的 GENERIC 槽号差一（见"开发板测试"下 `tess_raster` 的三条）；修法在共享的 `ShaderTGSI.c`，超出本模块范围 |
| 2026-11-07 | 开发板，包 30.0.1107.1908，`RK_UMD_FL11=1` | 上一版的按语义序号改号执行了（两架构各 2 行 `generic output slots renumbered (VAR1->VAR0, VAR2->VAR2)`），但像素的表只有 1 个通用输入（`v0.xy` 打包），`tess_raster` 从 `ch 1: got 0x00 want 0xfb` 变成 `ch 0: got 0x02 want 0x00`。本机同版本 WARP 打印参照像素，确认参照按寄存器号把域的位置送到 `v0`（`R=clamp(pos.x)`、`G=clamp(pos.y)`）。改成复制位置（见上）；下一包按"下板判据"核 |
| 2026-11-07 | 本机，`meson test -C build/b-x64t` | 实现位置复制与 `RK_TESS_FACTORS`（未上板）：`pan_tess_vary`、`pan_tess_compile` 的新用例通过；arm64/x64/x86 三架构 UMD 构建退出 0、改动文件 0 新警告；x64 mesa 单测 `Fail 0`（`d3d10` 那一条既有失败除外）。等下一包上板按"下板判据"核 `tess_raster` 与 `tess_cp`/`tess_idx`/`tess_winding` |
| 2026-11-08 | 开发板，包 30.0.1108.543，`RK_UMD_FL11=1` | `tess_primid` 光栅化像素 `(21,0) got 0x40 want 0xbf`，被测设备读到的图元号是 0。原因有两项：前端把像素着色器的 `SV_PrimitiveID` 翻成没有阶段写的 varying 读；探针像素着色器的图元号与域的 `TU` 占同一分量，连接不合法 |
| 2026-11-08 | 开发板，包 30.0.1108.649，`RK_UMD_FL11=1` | 像素着色器的 `SV_PrimitiveID` 改按系统值翻译后，`tess_primid` 通过（被测设备的 R 逐像素等于域输出的补丁号）；ARM64、x64 的 `-tess` 都是 `pass=14 fail=0` |
