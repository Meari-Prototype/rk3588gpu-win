# 回归步骤的单测与验证

本文件写 D3D12 回归脚本在电脑上的单测、开发板判据与验证记录。选组、探针组与文件表的规则见 [README.md](README.md)。

- 文档号：`D12-TEST-REG`。

## 电脑上的纯函数核对项

内部工具单测在电脑上不访问开发板，用 AST 从 `d12-regress.ps1` 取出 14 个纯函数、从 `tools\run-stage2-t4b.ps1` 取出两个 D3D12 轮的函数，逐项核对；选组的输入取自两张表的真实内容，判定的输入取自探针文档里的 `TEST`、`RESULT` 行原文与按行格式构造的 `-caps` 输出。

| 组 | 覆盖什么 |
|---|---|
| 模块号规范化 | 大、中、小模块的号，小模块号折成前两段；逗号分隔的一个字符串；大小写；重复项只留一次 |
| 改动路径的换算 | 文件表里的文件（`d3d12_query_heap.c` 得 `D12-GTS,D12-QRY`）、只写共享资源文档的纹理文件、表里的构建文件（选出 15 组）、不在表里的文件（全选）、共享代码前缀（全选）、只有 `VID` 的视频文件（不选组）、电脑上的单测（不选组）、文档（不选组）。每条同时核对 `PATH` 行的理由原文 |
| 选组计划 | `-Modules`、`-Modules` 加 `-Suite`、小模块号、`-Changed`、表内与表外文件、共享代码、视频、单测、文档、探针组头（只选该组：`d3d12probe_qry.h` 选 `qry`，`d3d12probe_draw_ops.h`、`d3d12probe_sm6_dxil.h` 取第一段选 `draw`、`sm6`）、探针拆出的 `.c` 与私有头（`d3d12probe_core.c`、`d3d12probe_tu_video.c`、`d3d12probe_priv.h` 与 `d3d12probe.c` 一样选全部探针组，理由 `probe main`）、`-Modules D12-PRES` 不带与带 `-Session1`、`-All -Suite`（26 个探针组、32 个测试集组、`dxvk_interop_device` 不选）、不认识的组名、三个选择参数都不给（全选并写理由）、包里没有两份探针（25 组并把 `arch` 记 `skipped`） |
| 汇总与退出码 | 3 个失败组写 `RESULT: FAIL (3 failed group(s))`、退出码 3；只有前置检查一个失败时写 `RESULT: STOPPED (…)`、退出码 1；空集写 `RESULT: PASS (nothing selected)`、退出码 0 |
| 探针一次调用的判定 | `-qry` 的板上原文判通过并写 `last RESULT:` 行；`-gfx -core` 的 `pass=0 fail=0` 不算通过并写"什么都没执行"；只有 `D12P-PROC` 行时写 `no RESULT line` |
| `off` 组 | 按 `-caps` 行格式构造的三台适配器（DXGI 0 号是虚拟显示器、本 GPU、WARP）与 `D12P-DXCORE` 的 LUID 列表：本 GPU 四次建设备全失败、WARP 建成、日志有 `d3d12 off` 时通过，说明行写出各项；缺用户态日志判失败；本 GPU 建成一台设备判失败 |
| 测试集一步 | 全通过的末行判通过；有一项失败判失败并写 `fail=1 (want 0)`；`pass=0` 判失败；有 `VKD3D-RUN: stopped:` 行判失败并写出那一行 |
| 测试集一步的参数 | 替身运行器的参数块取自 `tools\vkd3d\run-vkd3d-tests.ps1`，主体只记下绑定到的参数；按 `Get-SuiteRunArgs` 生成的参数真正启动一次：包里有探针时运行器收到 `-Probe <该探针>`，`-PkgDir`、`-Groups`、`-Jobs` 不变；包里没有探针时不带 `-Probe`，其余四个参数仍然绑定；替身对不认识的参数名报错（证明上两项不是被静默忽略） |
| 内核日志 | 行首时间戳的读取与续行没有时间戳；按 `(起, 止]` 去掉 `hang` 组自己那一段（同一时刻的前一行保留）；从文件末尾的 64 KiB 里取最后一个时间戳 |
| 整套回归的一轮 | 整套回归脚本无解析错误；`-D3d12Modules` 不带 `-D3d12` 时抛错；四种参数组合生成的命令行（`-All`、`-Modules`、`-All -Suite`、`-Modules` 加 `-Suite`）；判定：退出 0 加末行 `RESULT: PASS` 通过，有失败组时不通过并写出组名，超时一律不通过并写 `HUNG: killed after 3600 s` |

## 开发板判据

1. 短跑一组：

   ```
   pwsh -NoProfile -File <包>\d12-regress.ps1 -Modules D12-QRY -Suite C:\rock5t\tests\vkd3d-proton\arm64
   ```

   测试集目录里不另放 `d3d12probe.exe`：这一步把包里的探针以 `-Probe` 交给运行器。

   结果：计划选出探针组 `qry`、`pred`、`indir` 与测试集组 `query`，四组各记一行，末行是 `RESULT:` 行。测试集那一步的末行 `VKD3D-RUN: done` 里 `fail`、`timeout` 都是 0、`pass` 大于 0；`crash` 只允许 `test_query_heap_cpu_resolve_timestamp` 与 `test_query_heap_cpu_resolve_occlusion` 两条，这两条在上游 `tests/d3d12_query.c` 的 `ID3D12Device15` 不支持时 `skip()` 之后漏 `return`，WARP 参照上同样崩，记 Crash 属已知缺陷，已写进 `tools/vkd3d/expect.txt`；其余条目的 `crash` 必须为 0。`Get-SuiteVerdict` 按名放过这两条：只有这两条崩溃时这一步记 PASS，说明里写 `known crash:` 与用例名；名单外的 crash 照常判失败，`crash` 的条数与用例名仍记进验证记录。

2. 只看计划：

   ```
   pwsh -NoProfile -File <包>\d12-regress.ps1 -Plan -Changed src/panfrost/d3d12/d3d12_query_heap.c
   ```

   结果：`PATH src/panfrost/d3d12/d3d12_query_heap.c -> D12-GTS,D12-QRY (map: d3d12_query_heap.c)`，选上的探针组是 `qry`、`pred`、`indir`、`gts`，各有 `PLAN` 行与理由 `modules …`；没有测试集组。

3. 整套回归只看计划：

   ```
   pwsh -NoProfile -File <包>\run-stage2-t4b.ps1 -Package <包> -Resident -DryRun -D3d12 -D3d12Modules D12-QRY
   ```

   结果：计划里有一行 `D12 D3D12 round (step D12-TEST-REG; …)`，写出的命令带 `-Modules D12-QRY`，超时 3600 秒，判定写 `exit 0 + last line RESULT: PASS`。不正式运行整套回归。

4. 空运行 `-DryRun` 另列出内核日志与对照两步：`klog       after the groups: wait 15 s for the flush, then new E line kinds and reset lines`；给 `-Baseline` 时另有一行 `baseline   compare TEST lines with <目录>`。

## 验证记录

表中日期是记录该结果的日期；开发板上的运行另记驱动包版本。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 30.0.1129.954 | 第 1 项通过：`-Modules D12-QRY -Suite …` 选出 `qry`、`pred`、`indir` 与测试集 `query`；探针组 8/0、24/0、14/0；测试集 `pass=9 fail=0 timeout=0 crash=2`，崩溃的是允许的两条；末行 `RESULT: FAIL (1 failed group(s))`，是把两条允许的崩溃计为失败（当时的判定要求 crash=0；12-12 起脚本按名单放过这两条，同样的读数应记 PASS，这一读数没有复跑记录）。第 2 至 4 项开发板上未运行 |

- 未验证：`off` 组的判据输入中，`-caps` 行与用户态日志行都按各自格式构造（`D12P-ADAPTER`、`D12P-DXCORE`、`D12P-CREATE` 与 `d3d12 off` 行），尚无板上原文。本 GPU 按 `D12P-DXCORE attr=d3d12_graphics` 的 LUID 认，这是第 1 条的前提；第 1 条是这个 LUID 对应的适配器建设备全失败，第 2 条是 WARP 建成一台设备，第 3 条是本进程的用户态日志有 `d3d12 off` 行。
