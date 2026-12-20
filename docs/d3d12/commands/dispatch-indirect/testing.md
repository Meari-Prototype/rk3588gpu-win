# 间接派发的测试

本文件写间接派发在电脑上的单测与上板时要核对的项。判定与理由见 [design.md](design.md)，入口、两个缓冲与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "d3d12_indirect_test d3d12_ddi_tables_test d3d12_cmd_bundle_test"` | 三个 exe 的末行分别是 `d3d12_indirect_test: PASS (0 checks failed)`、`d3d12_ddi_tables_test: PASS (0 checks failed)`、`d3d12_cmd_bundle_test: ok`；退出码 0 |
| ARM64 实体 | 同一脚本换 `-Arch arm64` | 退出码 0；改动的本项目文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

`D12-CMD-DINDR`（`src/panfrost/d3d12/tests/d3d12_indirect_test.c`）经 `d3d12_ddi_area_indirect` 装表后调四个表项，调用路径与运行时相同。签名一侧只用一份清零的结构就地建出，不建设备；执行一侧的设备、两个缓冲、管线状态与命令列表用假后端与假运行时建出，内部计算着色器与屏障也记在假后端上；图形签名另用假后端记 `cmd_draw_indirect`。按下面的分组逐组核对。

| 分组 | 覆盖的内容 |
|---|---|
| `case_area` | 设备核心表的下标 71～73 与命令列表表的间接执行一项指向本模块的入口；命令列表表其余项不被本区写入 |
| `case_layout` | 参数表的偏移与一条命令的字节数：`[DRAW]`、`[DRAW_INDEXED]`、`[DISPATCH]` 为 `[0]`、16、20、12，`[DISPATCH_RAYS]` 为 `[0]`、104；每种参数类型的字节数（根视图 8、顶点与索引缓冲视图 16、递增常量 0、光线追踪派发 104）逐个核对；带状态参数的组合见[间接执行的状态参数的测试](../../cmd-12x/indirect-state/testing.md) |
| `case_private_size` | 参数个数 1 与 3 时回 `sizeof(头) + n × sizeof(表项)`；参数为空回 0；个数超过 128 按上限算 |
| `case_argument_types` | 头文件里定义的 0～11 逐个输入：五种动作参数收下（光线追踪派发按派发一类、一条命令 104 字节、用计算根签名；网格派发按图形签名、动作参数 12 字节）；七种状态参数单独一个时回 `E_INVALIDARG`，原因是没有动作参数；表外取值 12、`0x80000000`、`0xFFFFFFFF` 回 `E_INVALIDARG`；三类原因各只写第一次 |
| `case_byte_stride` | `DRAW` 步长 16 与 36 收下、12 拒绝；`DRAW_INDEXED` 20 收下、16 拒绝；`DISPATCH` 12 收下、8 拒绝；步长 18 拒绝；原因短语按动作分别写出 |
| `case_action_signatures` | 五种单动作签名的种类、动作参数的类型与偏移、一条命令的字节数、参数表项逐个核对（光线追踪派发是光追派发签名、104 字节，步长 100 拒绝、104 与 112 收下）；步长不足与不是 4 的倍数的原因短语按动作写出 |
| `case_argument_count` | 0 个回 `E_INVALIDARG`；129 个回 `E_INVALIDARG` |
| `case_action_rules` | 零个动作参数回 `E_INVALIDARG`；带索引缓冲参数的动作必须是 `DRAW_INDEXED`；派发签名不带顶点与索引缓冲；`CONSTANT` 加 `DRAW` 而没有带根签名，按"改根参数而没有根签名"拒绝 |
| `case_root_signature_and_node_mask` | 只有动作参数时根签名可以为空，也可以给出非空句柄并原样存下；节点掩码 0、1 收下，2 拒绝 |
| `case_create_destroy` | 建成行写步长、一条命令的字节数、种类与根签名；销毁行；销毁没有建出的对象只写一行原因；销毁之后再查询回未建出；设备与私有内存为空各一次 |
| `case_caps_1088` | 报 `D3D12DDI_EXECUTE_INDIRECT_TIER_1_1`（11）；`DataSize` 取开发板实测的 4，收下；大小 0、8 拒绝 |
| `case_exec_no_count` | `MaxCommandCount` 0 什么也不做；1 条与多条按步长逐条展开，后端收到参数缓冲与各条的偏移；同一次录制里第二次不再重绑、不再上传根参数 |
| `case_exec_with_count` | 内部计算着色器改写（绑内部着色器、推常量、派发各一次）、一条屏障（着色器写到间接读）；之后重新绑应用的着色器、重传根参数，再从临时缓冲展开同样的条数，偏移按 12 字节递增；临时缓冲一次分配，条数为 `MaxCommandCount × 12` 字节 |
| `case_exec_scratch_reuse` | 关闭、池复位、再复位列表之后，同一请求不再新建块，展开的条数与偏移相同 |
| `case_exec_rejects` | 签名不是建出的对象、参数与计数缓冲的句柄为空、资源不是建出的缓冲、偏移不对齐、越过 `Width`、64 位溢出（参数缓冲与计数缓冲各一条）；都不录命令、不报列表错误，原因串与 [reference.md](reference.md) 的日志行一致 |
| `case_exec_state_dispatch` | 计算签名改列表状态：补丁表四项、动作偏移 16、步长 28；没有计数缓冲时派发参数取命令起点加动作偏移；带计数缓冲时派发参数取临时缓冲、步长 12；执行之后计算绑定点的推常量置脏。细节见[间接执行的状态参数的测试](../../cmd-12x/indirect-state/testing.md) |
| `case_exec_draw_signature` | 图形签名：`DRAW_INDEXED`、`Max=3`、步长 36、偏移 8、`Width=100` 录一次 `cmd_draw_indirect`；`Width=99` 拒绝；`DRAW`、`Max=4`、步长 20 的 76 与 75；`Max=1`、步长 48 的 16；带索引绘制没有索引缓冲；Bundle 重放 |
| `case_exec_rays` | 光追派发签名不改状态：列表先经 `pfnSetPipelineState1` 设光追管线状态，逐条录 `cmd_trace_rays_indirect2`（1 条时绑管线、设栈大小与派发各一次，偏移为参数缓冲偏移；步长 112、3 条时后端依次收到 16、128、240）；`Max=0` 什么也不录；带计数缓冲时先派内部计算着色器一次（临时缓冲 3 × 104 字节）、一条屏障、重做光追准备，再从临时缓冲按 104 字节展开；没有设光追管线或设的是计算管线各写一行原因、后端一次也不调 |
| `case_exec_rays_state` | 改列表状态的光追派发签名：根常量加 `DISPATCH_RAYS` 的签名交一次 `cmd_trace_rays_indirect_state`，补丁表按列表的计算根签名换算（两个根常量写进推常量 2、3）、动作偏移 8、步长 112；带计数缓冲时动作参数取临时缓冲、步长 104，状态值仍按 112 从参数缓冲读；递增常量一项的目的双字是 4；列表的计算根签名与签名不符时跳过整次执行 |

输入说明：开发板上还没有间接执行的实收参数（开发板上的执行由探针覆盖）。条数取 0、1、3、4，步长取 12、16、20、28、36 与 18，偏移取 0、4、8 与两个回绕边界，两个缓冲的 `Width` 取 16、27、28、59、60、75、76、99、100 与 `UINT64_MAX`。签名的节点掩码取 0、1、2，参数类型的取值按头文件逐个输入；带状态参数的计算签名另取步长 28、32、36、38、40。1088 的 `DataSize` 与管线状态的语料哈希取开发板实测。取得实收值后按原样补入用例并写"开发板实测"。

## 上板时要核对的项

第 1、3、5 条写成切片 `D12-CMD-DINDR:indir`（同目录 `board-checks.psd1`）：三个架构各运行一次 `-indir` 与 `-istat`，判两组末行 `fail=0`、没有 `FAIL` 行、每个本驱动适配器各有一行 `indir_dispatch_range`、`indir_count` 与 `indir_gpu` 的 `PASS`，以及两步的内核日志干净；第 2、4 条只记读数。

- 探针 `-indir` 的七项：绘制签名的执行与直接绘制逐像素相同；`indir_count` 的 0、2、4 条；`indir_gpu` 的计算着色器写参数；`indir_dispatch_range` 的 28 字节区间。步骤见[探针 `-indir` 的步骤](../../testing/probe-graphics/README.md)。
- 探针 `-compute` 上核对一次带计数缓冲的间接派发：参数缓冲里两条命令、计数缓冲写 1，执行后读回结果只有第一条生效。
- 探针 `-istat` 的 `istat_compute` 核对一次改列表状态的计算签名：根 UAV 与根常量，四条命令各写自己的缓冲；`istat_count` 核对计数守卫。步骤见[探针 `-istat` 的步骤](../../testing/probe-graphics/README.md)，单元测试见[间接执行的状态参数的测试](../../cmd-12x/indirect-state/testing.md)。
- 详细日志（`RK_D3D12_VERBOSE=1`）里的展开行：条数、步长、读的是参数缓冲还是临时缓冲、管线状态与编译结果的地址与运行时的调用次序一致。
- 每一类拒绝写出的对象、字段与取值；同一原因只写第一次，之后由汇总行给出次数。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-05 | 30.0.1205.146 | 通过：切片 `D12-CMD-DINDR:indir`，三个探针架构（ARM64、x64、x86）的 `-indir` 都是 `RESULT pass=14 fail=0 exit=0`，`-istat` 都是 `RESULT pass=22 fail=0 exit=0`，切片全部判据 PASS |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-CMD-DINDR:indir`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_indirect_rules.h`、`mesa:src/panfrost/d3d12/d3d12_cmd_signature.c`、`mesa:src/panfrost/d3d12/d3d12_cmd_signature.h`、`mesa:src/panfrost/d3d12/d3d12_cmd_indirect.c`、`mesa:src/panfrost/d3d12/d3d12_indirect_area.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d12-cmd` | `^meson test 退出码 0（` |
| `indir` | 切片 | `D12-CMD-DINDR:indir` | — |

- `code` 取 [README.md](README.md)"代码位置"表里的签名参数校验、签名对象、逐条展开与装表四处，不含单测。不写进这一行的有：`d3d12_cmd_rays.c`（光追派发一支共用的准备，已写在[光线追踪](../../advanced/raytracing/testing.md)判据表的 `源码` 行）与 `d3d12_cmd_istat.c`、`.h`（改列表状态的签名，归[间接执行的状态参数](../../cmd-12x/indirect-state/README.md)）。签名与展开的三个文件也是[间接绘制](../../queries-indirect/draw-indirect/README.md)、[网格与放大着色器](../../advanced/mesh-shaders/README.md)与间接执行的状态参数的代码，那些模块改动它们时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行 `d3d12-cmd` 套件，`d3d12_indirect_test`（`D12-CMD-DINDR`）是其中一项；套件里别的单测失败时这一项同样不通过。"电脑上的检查"一表另编的 `d3d12_ddi_tables_test`（`d3d12-load`）与 `d3d12_cmd_bundle_test`（`d3d12-draw`）测的是函数表与 Bundle 模块的代码，不并进来。写表时未实际运行 mesa 构建，末行按 `mesa/build.ps1 -Test` 的收尾行写。
- `indir` 即"上板时要核对的项"第 1、3、5 条：每个探针架构各运行一次 `-indir` 与 `-istat`，离屏，不需要有人在场。第 2、4 条只记读数，不在判据文件里。
