# 静态分析与驱动验证日志的测试

本文件写脚本在电脑上的单元测试覆盖什么、运行步骤与判据，以及验证记录。适用范围、版本对照与产物位置见 [README.md](README.md)。

- 文档号：`TST-CONF-SA`。

## 电脑上的单元测试

单测仅核对纯函数与组表，不建库、不运行 `codeql`、不连接开发板。

```
pwsh -NoProfile -File tools\sa\test\run-tests.ps1
```

结果：每条一行 `PASS`；末行 `all 31 checks passed`；有失败时退出码 1。加 `-WorkDir` 改临时目录。

| 组名 | 覆盖内容 |
|---|---|
| 取被核对的部分 | 用语法树从 `run-codeql.ps1` 取出三个纯函数与组表，取不到或语法错时失败 |
| SARIF 汇总 | 两份手写的 SARIF：两条规则三条结果、其中一条没有 region，`first` 写 `文件:?`；结果数组为空时没有输出；没有 `runs` 时一行写出原因 |
| 选组 | 生产脚本里的组表仅有一组 `kmd`；`driver/hw.c` 选中它，理由写 `kernel driver change`，计划行是 `PATH driver/hw.c -> ALL (kernel driver change)`；`docs/x.md` 一个组都不选，末行 `RESULT: PASS (nothing selected)`；模块号 `KMD` 选中 `kmd` |
| 真实输入 | 用一次真实运行的两份 SARIF 与那次运行打印的 `RULE` 行逐行比对，规则的条数与首处位置一致 |

## 电脑上运行

这一步在电脑上做，不需要开发板。

1. 确认 `codeql.exe` 与查询包已就位。缺任一项时脚本停下并写出路径。
2. 先看选组：

   ```
   pwsh -NoProfile -File tools\sa\run-codeql.ps1 `
     -CodeQL ..\tools-dl\codeql\codeql\codeql.exe `
     -Work ..\tools-dl\codeql\work -Changed driver/ -Plan
   ```

   结果：一行 `PATH driver/ -> ALL (kernel driver change)`，末行 `RESULT: PASS` 或计划里的选中组。退出码 0。
3. 运行整轮。判据：

   - 末行是 `RUN-CODEQL: OK …` 或 `RUN-CODEQL: FINDINGS …`。后者表示 Must-Fix 有结果，要修。
   - 退出码 0（无 Must-Fix 结果）或 2（有）。
   - `-Work\mustfix.sarif` 与 `-Work\recommended.sarif` 都存在，各自之前有一行 `--- <短名>.sarif: results=<n>`。
   - 两份 SARIF 的规则行条数与 `results=` 对得上。
4. 核对驱动验证日志。判据：

   - `-Work\dvl\rk3588gpu.DVL.XML` 存在。
   - 里面有 `…Semmle.Summary` 一节，条数与 `recommended` 的规则行一致。
   - 有待核对的结果时，`…Semmle.Defect.<ruleId>` 一节里有对应的文件与行号。
   - `SEMMLE_MUSTRUN_SKIPPED` 的条数记下来，确认跳过的查询与本次套件相符。
5. 加 `-SkipBuild` 再运行一次。判据：不运行 MSBuild，`-Work\db` 的内容不重建；规则行与上一次相同。
6. 把 `rk3588gpu.DVL.XML` 拷到 HLK 测试机的 `%systemdrive%\DVL` 目录。拷之前清空该目录。
7. 版本不符时核对 `-Work\logs\version.log`。判据：`warn` 一行写出两边的版本，运行继续。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-28 | —（电脑上分析源码） | `mustfix` 2 条查询 0 个结果；`recommended` 26 条查询 22 个结果，落在 3 条规则上：`cpp/drivers/irql-too-low` 2 条、`cpp/drivers/role-type-correctly-used` 2 条、`SM02320` 18 条；`rk3588gpu.DVL.XML` 里有 `…Semmle.Summary` 与 `…Semmle.Defect.<ruleId>`，另有 `SEMMLE_MUSTRUN_SKIPPED` 70 条；整轮约 11 到 12 分钟 |
| 2026-12-08 | —（电脑上分析源码） | `mustfix` 0 个结果；`recommended` 31 个结果，落在 4 条规则上：`cpp/drivers/irql-too-low` 3 条（首处 `ddi.c`）、`cpp/drivers/role-type-correctly-used` 3 条（首处 `gpu_rtpm.c`）、`cpp/drivers/opaque-mdl-use` 1 条（`paging.c`）、`SM02320` 24 条（首处 `alloc.c`）；`rk3588gpu.DVL.XML` 生成；末行 `RUN-CODEQL: OK mustfix=0 recommended=31`，整轮 298 s |

## 判据汇总

本表列出本模块的源码范围与本机测试（`L2`）：`L2` 可直接在本机运行表中命令。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/sa/run-codeql.ps1` | — |
| `unit` | L2 | `pwsh -NoProfile -File tools\sa\test\run-tests.ps1` | `^all [0-9]+ checks passed$` |
| `codeql` | L2 | `pwsh -NoProfile -File tools\sa\run-codeql.ps1 -CodeQL ..\tools-dl\codeql\codeql\codeql.exe -Work ..\tools-dl\codeql\work -Changed driver/` | `^RUN-CODEQL: OK mustfix=0 ` |

- `unit` 是"电脑上的单元测试"一节：纯函数与组表，不建库、不运行 `codeql`。
- `codeql` 是"电脑上运行"一节的第 2、3 步合成一条：按当前 `driver/` 建库，跑 Must-Fix 与 Recommended 两套查询，生成驱动验证日志。通过要求 Must-Fix 没有结果；Recommended 的结果是警告级，条数只记进验证记录。`-CodeQL` 与 `-Work` 是本机下载目录 `tools-dl` 里的路径，在仓库上一级。
- 读数只看本模块的脚本：`driver/` 的改动不会让读数变旧，要核对新代码时重跑 `codeql`（约 5 分钟）。驱动验证日志交给 HLK 的静态工具测试，那一步归 HLK 的测试轮。
