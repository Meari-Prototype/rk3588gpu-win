# 外部测试集的单测与验证

本文件写测试集三个脚本在电脑上的单测、开发板上的判据与验证记录。构建、运行与比对的要求见 [README.md](README.md)。

- 文档号：`D12-TEST-SUITE`。

## 电脑上的单测

单测在 `tools\vkd3d\test\run-tests.ps1`，不访问开发板。用 AST 从三个脚本取出各自的纯函数逐项核对，再用一份假测试程序把整条运行流程执行一遍。

| 组 | 覆盖什么 |
|---|---|
| 读表与选组 | 从产物目录读用例清单与分组表；`-Tests`、`-Groups` 与 `stress` 过滤；`dxvk_interop_device` 缺省不选、按组点名时才选；不认识的组名与用例名各报出名字 |
| 一条用例的判定 | 末行计数正常、失败行、跳过行、没有末行（`Crash`，退出码写成十六进制、负数按 32 位补码）、超时、`successful todo` 大于 0、执行数与失败数同时为 0 |
| 结果表的列 | 含逗号、引号与换行的原因列写出后能原样读回；秒数按不变文化写 |
| 探针的位置 | 驱动版本已知时候选依次是包目录、运行器所在目录；只有包目录有、两处都有、只有运行器旁边有三种摆法各选中谁；都没有时报错列出全部候选，取不到驱动版本时另写原因 |
| 整条运行流程 | 假测试程序经 `-ExeOverride` 运行十一次：选组与 `stress` 过滤、并行两条中一条崩溃时与它重叠的另一条再次运行（`attempt` 2，崩溃的这条本身不再次运行）、超时杀进程树（不再次运行）、同一工作目录续运行、`dxvk_interop_device` 只许按组点名、适配器行不符时停下、首条没有 `Adapter:` 行而后续用例有（退出 0）、整轮一条 `Adapter:` 行都没有（退出 1）、不认识的组名、`-WhatIf` 不建目录不运行程序 |
| 比对 | 运行一次 `compare-vkd3d.ps1` 的入口，核对五类报告、汇总行与退出码；再给一份只有两列的清单，核对退出码 1 与行号 |
| 分组 | 从构建脚本取分组函数，用三份假源文件核对三条路径：`void` 定义、去掉 `_dxbc` 或 `_dxil` 后再找、一个都找不到时进 `Missing`；再用构建产物的 590 个名字重新分组，与 `vkd3d-groups.csv` 逐行核对名字、组与文件三列，`Missing` 为空、用例取自 33 个源文件。产物不在时打一行 INFO 跳过 |

- 判定函数的输入除设想的行之外，还用运行器实际写出的 `logs\*.txt`，取自一次假程序的运行。
- 样例目录 `samples\`：`fake-list.txt`（假测试程序的 `--list-tests` 清单）、`groups.csv`（分组表）、`fake-<名字>.txt`（一条用例的输出与动作指令）、`t2-*.txt`（运行器写出的日志）、`t3-*.csv` 与 `t3-expect*.txt`（比对用的结果表、上一次、参照与清单）、`t1-src\`（分组函数的三份假源文件）。

运行：

```
pwsh -NoProfile -File tools\vkd3d\test\run-tests.ps1
```

结果：末行 `all <n> checks passed`，退出码 0；任何一项不符时以 `FAILED <n> of <m> checks:` 开头列出不符项，退出码 1。加 `-Keep` 保留临时目录，便于查看生成的产物目录、结果表与日志。

## 开发板判据

1. 两份产物各编一次，末行 `BUILD-VKD3D-TESTS: OK arch=<arch> tests=590 groups=33 pkg=<目录>`；PE 机器类型分别是 `0x8664` 与 `0xAA64`；导入表里有 `KERNEL32.dll`、`dxgi.dll` 与 `api-ms-win-crt-*`，没有 `d3d12.dll`。
2. 短运行一组：

   ```
   pwsh -NoProfile -File C:\rock5t\tests\vkd3d-proton\arm64\run-vkd3d-tests.ps1 -Groups query
   ```

   结果：开头一行 `VKD3D-RUN: adapter index=1 luid=0:97d3 via=auto`（本 GPU 的 LUID；每次开机可能不同，以当次 `d3d12probe -caps` 为准），末行 `VKD3D-RUN: done tests=11 pass=… fail=…`。`results.csv` 每行有状态，没有因适配器不符而停。`crash`、`timeout` 的条数与用例名记进验证记录，不要求为 0。
3. x64 一份同样运行一次。
4. 取回 `results.csv`，在电脑上运行 `compare-vkd3d.ps1 -Results <它>`，能出五类报告；同时用 `-Warp` 运行一组作参照，`-Reference` 指向那份 `results.csv`。

## 验证记录

表中日期是记录该结果的日期；开发板上的运行另记驱动包版本，电脑上的运行没有驱动包，驱动包一列写运行环境。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-28 | —（电脑，WARP） | 短运行 `test_create_device` 一条：`20 tests executed (0 failures, …)`，退出码 0 |
| 2026-11-28 | —（电脑，WARP） | `query` 一组 11 条：9 通过、2 崩溃（`test_query_heap_cpu_resolve_timestamp`、`test_query_heap_cpu_resolve_occlusion`）、1 条再次运行（与崩溃的那条运行时段重叠的另一条）。根因在上游 `tests/d3d12_query.c`：两处在 `skip()` 之后漏 `return`，继续用空的 `device15`。WARP 参照同样崩，比对归第 ③ 类 |
| 2026-11-29 | 30.0.1129.546、30.0.1129.954 | 开发板：测试集经交互用户的计划任务运行，`query` 一组 11 条全部执行（`probe not found` 0 行）；30.0.1129.954 上 `pass=9 fail=0 crash=2 timeout=0`，两条崩溃是上游已知的两条；30.0.1129.20 上运行器自动选适配器 `VKD3D-RUN: adapter index=1 … via=auto` |

- 开发板上尚未运行：按组的运行、适配器核对、重叠用例的再次运行与五类比对都还没有板上结果。
