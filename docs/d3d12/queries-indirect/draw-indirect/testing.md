# 间接绘制的测试

本文件写间接绘制在电脑上的单测与探针、上板时要核对的项。判定与理由见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "d3d12_indirect_test d3d12_ddi_tables_test d3d12_cmd_bundle_test"` | 三个 exe 的末行分别是 `d3d12_indirect_test: PASS (0 checks failed)`、`d3d12_ddi_tables_test: PASS (0 checks failed)`、`d3d12_cmd_bundle_test: ok`；退出码 0 |
| ARM64 实体 | 同一脚本换 `-Arch arm64` | 改动的驱动文件 0 警告，`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |
| 探针（WARP） | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 工作树>` 之后 `& mesa\tests\out\x64\d3d12probe.exe -indir -warp` | 末行 `RESULT pass=7 fail=0 exit=0` |

`D12-CMD-DINDR`（`src/panfrost/d3d12/tests/d3d12_indirect_test.c`）经 `d3d12_ddi_area_indirect` 装表后调四个表项，调用路径与运行时相同。签名一侧只用一份清零的结构就地建出，不建设备；执行一侧的设备、两个缓冲、管线状态与命令列表用假后端与假运行时建出。绘制签名与派发签名都在这个用例里，分组如下：

| 分组 | 覆盖的内容 |
|---|---|
| `case_area` | 设备核心表的下标 71～73 与命令列表表的间接执行一项指向本模块的入口；命令列表表其余项不被本区写入 |
| `case_layout` | 参数表的偏移与一条命令的字节数：`[DRAW]`、`[DRAW_INDEXED]`、`[DISPATCH]` 的偏移 `[0]`、字节数 16、20、12；`[CONSTANT(2), VB, DRAW_INDEXED]` 偏移 `[0, 8, 24]`、44；`[VB, VB, IB, DRAW_INDEXED]` `[0, 16, 32, 48]`、68；`[CBV, DISPATCH]` `[0, 8]`、20；`[INCREMENTING_CONSTANT, DRAW]` `[0, 0]`、16 |
| `case_private_size` | 参数个数 1 与 3 时回 `sizeof(头) + n × sizeof(表项)`；`pArgs` 为空回 0 并写原因；超过 128 的个数按上限算 |
| `case_argument_types` | 头文件里定义的 0～11 逐个输入：四种动作参数收下（网格派发按图形签名，动作参数 12 字节）；光线追踪派发回 `E_NOTIMPL`；其余七种状态参数单独一个时回 `E_INVALIDARG`，原因是没有动作参数；表外取值 12、`0x80000000`、`0xFFFFFFFF` 回 `E_INVALIDARG`；三类原因各只写第一次 |
| `case_byte_stride` | `DRAW` 步长 16 与 36 收下、12 拒绝；`DRAW_INDEXED` 20 收下、16 拒绝；`DISPATCH` 12 收下、8 拒绝；步长 18 拒绝；原因短语按动作分别写出 |
| `case_action_signatures` | 三种单动作签名的种类、动作参数类型与偏移、一条命令的字节数、参数表项逐个核对；步长不足与不是 4 的倍数的原因短语按动作写出 |
| `case_argument_count` | 0 个回 `E_INVALIDARG`；129 个回 `E_INVALIDARG`；描述数组为空而个数非 0 回 `E_INVALIDARG` |
| `case_action_rules` | 带索引缓冲参数的动作必须是 `DRAW_INDEXED`；派发签名不带顶点与索引缓冲；零个动作参数回 `E_INVALIDARG`；`CONSTANT` 加 `DRAW` 而没有带根签名，按"改根参数而没有根签名"拒绝 |
| `case_root_signature_and_node_mask` | 根签名为空与非空都收下，非空句柄原样存下；节点掩码 0、1 收下，2 拒绝 |
| `case_create_destroy` | 建成行写步长、一条命令的字节数、种类与根签名；销毁行；销毁没有建出的对象只写一行原因；销毁之后再查询回未建出 |
| `case_null_args` | 设备与私有内存为空各一次 |
| `case_caps_1088` | 报 `D3D12DDI_EXECUTE_INDIRECT_TIER_1_1`（11）；回答行含 `ExecuteIndirectTier=11 (1_1)`；`DataSize` 取开发板实测的 4，收下；大小 0、8 拒绝 |
| `case_state_layout`、`case_state_create`、`case_state_rejects` | 带状态参数的排布、建出与六类拒绝，见[间接执行的状态参数的测试](../../cmd-12x/indirect-state/testing.md) |
| `case_exec_state_draw`、`case_exec_state_filters` | 图形签名改列表状态时的补丁表、覆盖参数与执行之后的置脏，见同一处 |
| `case_exec_draw_signature` | `DRAW_INDEXED`、`Max=3`、步长 36、偏移 8：`Width=100` 录一次 `cmd_draw_indirect`（`indexed` 真、条数 3、步长 36、偏移为缓冲基址加 8）；`Width=99` 写原因、不录。`DRAW`、`Max=4`、步长 20：`Width=76` 录、75 拒绝；`Max=1`、步长 48、`Width=16` 录。偏移 `0xfffffffffffffffc` 回绕写原因；计数缓冲偏移加 4 越界写原因；带索引绘制没有索引缓冲时绘制前的准备拒绝、不录；有计数缓冲时记录里的计数缓冲与偏移正确，图形一支不派内部着色器、不结束通道；Bundle 里录一个绘制签名、不带计数的执行，在直接列表上重放后录到同一次 `cmd_draw_indirect` |
| `case_exec_no_count`、`case_exec_with_count`、`case_exec_scratch_reuse`、`case_exec_rejects` | 派发签名的展开与区间，见[间接派发的测试](../../commands/dispatch-indirect/testing.md) |

输入说明：开发板上还没有绘制签名的实收执行参数（驱动在板上的执行由探针 `-indir` 与 `-istat` 覆盖）。签名按 DDI 结构输入，步长取 16、36、20、12 与 18；带状态参数的组合另取 20、24、28、32、36、38、40、44、48、56、68，根参数下标取 0、1、2、3、6、7，顶点槽取 0、1、2、3、31，条数取 0、1、3、4，偏移取 0、4、8 与两个回绕边界，资源 `Width` 取 16、75、76、99、100、127、128、231、232 与 `UINT64_MAX`；动作参数的类型按头文件逐个输入。板上的实收值取回后按原样补入用例。

## 探针的七项

`d3d12probe -indir` 七项，全部离屏、读回比对，没有可见画面。步骤与每一项的判定见[探针 `-indir` 的步骤](../../testing/probe-graphics/README.md)；改列表状态的签名由探针 `-istat` 的十一项覆盖，见[间接执行的状态参数的测试](../../cmd-12x/indirect-state/testing.md)。

| 项 | 覆盖 |
|---|---|
| `indir_draw` | `DRAW` 签名、步长 16、三条命令：直接绘制与间接执行各画一遍，读回逐像素相同 |
| `indir_indexed` | `DRAW_INDEXED` 签名、步长 36、`BaseVertexLocation` 取负与正、`StartInstanceLocation` 非 0；参数缓冲在偏移 8 处正好 92 字节（`Width=100`） |
| `indir_count` | 计数 0、2、9 与 `MaxCommandCount=4`：分别画 0、2、4 条 |
| `indir_gpu` | 参数由计算着色器写进 UAV，屏障 `UNORDERED_ACCESS → INDIRECT_ARGUMENT` 之后执行 |
| `indir_sysval` | 读 `SV_VertexID` 与 `SV_InstanceID` 的着色器，`StartVertexLocation=5`、`StartInstanceLocation=3` |
| `indir_bundle` | Bundle 里一次不带计数的绘制签名执行，在直接列表上重放 |
| `indir_dispatch_range` | 派发签名步长 16、`MaxCommandCount=2`，参数缓冲正好 28 字节 |

## 开发板上的核对

1. `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -indir`：七项 `PASS`，末行 `fail=0`；输出与电脑上 WARP 的那份逐行对照（`hr` 与判过的像素数相同）。
2. 详细日志（`RK_D3D12_VERBOSE=1`）里的执行行：条数、步长、读的是参数缓冲还是计数缓冲、管线状态的地址与运行时的调用次序一致。
3. 读回与直接绘制不同时，先查首顶点与首实例：PanVK 的间接绘制从参数缓冲装入首顶点与首实例并改写系统值；带索引时 `BaseVertexLocation` 的符号。
4. 条数不对时查计数缓冲的偏移换算（后端缓冲里的偏移）与 PanVK 取的较小值。
5. 结果写进本文件的验证记录与[探针的测试](../../testing/probe-graphics/testing.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-22 | —（未上板） | `d3d12_indirect_test` 通过；`d3d12probe -indir -warp` 七项 `RESULT pass=7 fail=0 exit=0`。 |
| 2026-11-29 | 30.0.1129.954 | 整合探针通过：`qry` `RESULT pass=8 fail=0 exit=0`，`pred` `RESULT pass=24 fail=0 exit=0`（`pred_so` 两行 SKIP），`indir` `RESULT pass=14 fail=0 exit=0`；内核日志 E 行、页错误与超时行 0 |
