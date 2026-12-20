# 预测的测试

本文件写谓词在电脑上的单测与探针、上板时要核对的项。判定与理由见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "d3d12_cmd_predicate_test d3d12_cmd_list_test d3d12_ddi_tables_test d3d12_cmd_pass_test"` | 四个 exe 的末行分别是 `d3d12_cmd_predicate_test: PASS (0 checks failed)`、`d3d12_cmd_list_test: ok`、`d3d12_ddi_tables_test: PASS (0 checks failed)`、`d3d12_cmd_pass_test: PASS (0 checks failed)`；退出码 0 |
| ARM64 实体 | 同一脚本换 `-Arch arm64` | 改动的驱动文件 0 警告，`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |
| 探针（WARP） | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 工作树>` 之后 `& mesa\tests\out\x64\d3d12probe.exe -pred -warp` | 末行 `RESULT pass=13 fail=0 exit=0` |

`D12-QRY-PRED`（`src/panfrost/d3d12/tests/d3d12_cmd_predicate_test.c`）经命令列表表的下标 23 装表后调 `pfnSetPredication`，设备、资源、命令池、渲染通道与管线状态用假后端与假运行时建出，解析着色器的派发、屏障与区间的设与清都记在假后端上。按下面的分组核对：

| 分组 | 覆盖的内容 |
|---|---|
| `case_set` | 两种操作各设一次：推常量的 `invert` 分别是 0 与 1，`src` 是资源地址加偏移；假后端总表的次序是结束开着的通道 → 解析派发 → 屏障（`COMPUTE_SHADER`/`SHADER_WRITE` 到 `CONDITIONAL_RENDERING`/`CONDITIONAL_RENDERING_READ` 逐位核）；记下的临时缓冲与偏移与推常量的 `dst` 相同 |
| `case_rejects` | 偏移 4、偏移 16 而 `Width=16`、偏移 `0xfffffffffffffff8`、`Operation=2`、资源不是缓冲、资源没有后端缓冲、资源不是建出的对象，各写一行原因、不录命令、原谓词不变 |
| `case_clear` | 资源句柄为空：不结束通道、不录命令，谓词清掉；详细开关那一行写出 |
| `case_bundle` | Bundle 上调用：写原因、不录命令 |
| `case_other_lists` | 计算列表与复制列表各设一次，解析与屏障仍然录进各自的命令缓冲 |
| `case_interval` | 没有谓词时 `begin` 回假、不调后端；有谓词时 `begin` 调一次 `cmd_set_predicate`（临时缓冲、偏移、`cover_meta` 原样），`end` 再调一次且缓冲为空 |
| `case_twice` | 连设两次：两次解析写到不同的临时位置，区间用第二个 |
| `case_reset` | 复位之后没有谓词 |
| `case_entries_predicated` | 设谓词后各调一次被预测的入口：假后端总表里每个入口的命令前后各有一次 `cmd_set_predicate`（先有缓冲、后为空），`cover_meta` 与设计表相同 |
| `case_predicated_whole_clear` | 谓词开着时的整视图清除：一次 `begin_rendering`（加载方式 `LOAD`）、一次 `clear_attachments`（矩形覆盖整个视图）、一次 `end_rendering`；待清表为空 |
| `case_draw_ends_pass` | 绘制在区间里结束了上一个通道：`end_rendering` 落在 `cmd_set_predicate`（`cover_meta` 假）之后 |
| `case_unpredicated_entries` | 不受谓词控制的入口（`ResolveQueryData`、`BeginQuery`、`EndQuery`、两种屏障、`WriteBufferImmediate`、`AtomicCopyBufferRegion`、`DiscardResource`）在谓词开着时不调 `cmd_set_predicate` |
| `case_bundle_replayed` | Bundle 里的一次绘制在谓词开着的直接列表上重放：区间套在重放的绘制上，`ExecuteBundle` 本身没有 |

输入说明：单测按 D3D12 的 DDI 原型输入，谓词值取 0 与非 0、操作取两个枚举值、偏移取 0、4、8、16 与两个回绕边界、资源宽度取 8、16 与 `UINT64_MAX`。运行时一侧在电脑上用 WARP 实测到的行为（复制列表上的 `SetPredication` 被拒绝、清谓词只收 `EQUAL_ZERO`、谓词开着时 `ResolveQueryData` 不写）写进 [design.md](design.md) 的"1084 与运行时一侧的实测"；开发板上的对应核对见下面一节。

## 探针的一组

`d3d12probe -pred` 十三项，全部离屏、读回比对，没有可见画面。步骤与每一项的判定见[探针 `-pred` 的步骤](../../testing/probe-graphics/README.md)。各项覆盖：

| 项 | 覆盖 |
|---|---|
| `pred_draw` | 谓词值 0、1、`0x0000000100000000` 与两种操作的组合，按解析真值表执行或跳过 |
| `pred_dispatch`、`pred_indirect`、`pred_copy`、`pred_clear`、`pred_resolve` | 派发、两种间接执行、三种拷贝、四类清除、解析在值 0 与 1 下各跳过或执行 |
| `pred_snap` | 设置之后改写谓词缓冲，随后的绘制仍按旧值 |
| `pred_occ`、`pred_uav` | 谓词来自二值遮挡查询的结果缓冲、来自计算着色器写的 UAV |
| `pred_so` | 谓词来自流输出统计；无法创建查询堆或带流输出的管线状态时 `SKIP reason=so_statistics_heap` |
| `pred_bundle`、`pred_query`、`pred_lists` | Bundle 随调用方的谓词；查询不被预测（目的预填的值仍然写出）；计算列表的派发与复制列表的拷贝各跳过一次 |

## 开发板上的核对

1. `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -pred`：十三项全部 `PASS`。`pred_so` 的流输出统计查询堆与带流输出的管线状态都应建成；无法创建时该项为 `SKIP reason=so_statistics_heap`（行末写失败对象与 `hr`），须查明原因。输出与电脑上 WARP 的那份逐行对照（`hr` 与判过的像素数相同）。
2. 同一进程的用户态驱动日志：有 `pfnSetPredication` 的设谓词关键行，没有 `ddi stub: command list pfnSetPredication` 一行。前者说明运行时把非空谓词交给了驱动。
3. 同一日志的内部设备建成行：`multiDrawIndirect=1, drawIndirectFirstInstance=1, drawIndirectCount=1, conditionalRendering=1`。
4. 谓词为"跳过"时 `pred_copy`、`pred_resolve` 的目的内容不变（`cover_meta` 生效）；"执行"时某类命令没有被误跳过（解析的 `invert` 取值）；任一组之后 GPU 没有停止响应（被跳过的块里没有同步与 `RUN_FRAGMENT`）。
5. 结果写进本文件的验证记录与[探针的测试](../../testing/probe-graphics/testing.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-22 | —（未上板） | x64 单测全过；`d3d12probe -pred -warp` 十三项 `RESULT pass=13 fail=0 exit=0`。 |
| 2026-11-29 | 30.0.1129.954 | 整合探针通过：`qry` `RESULT pass=8 fail=0 exit=0`，`pred` `RESULT pass=24 fail=0 exit=0`（`pred_so` 两行 SKIP），`indir` `RESULT pass=14 fail=0 exit=0`；内核日志 E 行、页错误与超时行 0 |
