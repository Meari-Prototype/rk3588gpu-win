---
id: TST-CONF-SA
title: 静态分析与驱动验证日志
paths:
  - tools/ci/host-ci.py
  - driver/vmpolicy.h
  - test/compile-kernel-one.ps1
  - tools/ci/analyze-known.txt
  - tools/ci/analyze-baseline.txt
---
# 静态分析与驱动验证日志

用微软的 CodeQL 查询包分析 GPU 内核驱动，按套件汇总 SARIF，并生成 HLK 静态工具测试要的驱动验证日志（DVL）；另写 `tools/ci/host-ci.py --analyze` 对改动的驱动源文件做的 MSVC 代码分析。本目录写适用范围、版本对照、命令与产物的位置；电脑上的运行步骤、单测与验证记录见 [testing.md](testing.md)。

## 适用范围

- 静态工具测试要求除显卡驱动以外的全部内核驱动运行 CodeQL，并通过 Must-Fix 套件。任一 Must-Fix 规则有结果时，这一项不通过，驱动无法取得认证。
- 对显卡驱动，微软的措辞是"强烈建议"运行，这一项在 HLK 里对显卡驱动缺省通过。`[网页: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/6ab6df93-423c-4af6-ad48-8ea1049155ae]`
- 当这一项对显卡驱动缺省通过时，有缺陷也不会让这一项失败。因此，本模块仍按 Must-Fix 与 recommended 两套运行：缺陷在提测前查出，日后要求扩展到显卡驱动时不必重做。
- 不负责：用户态驱动的分析。脚本仅分析内核驱动。
- 不负责：CAR、SDV 等旧工具的结果。DVL 里仅放 CodeQL 的 SARIF。

## 版本对照

| CodeQL 命令行 | 查询包 | 套件短名 | 套件文件 |
|---|---|---|---|
| 2.15.4 | `microsoft/windows-drivers@1.1.0` | `mustfix` | `windows_mustfix_partial.qls` |
| 2.15.4 | `microsoft/windows-drivers@1.1.0` | `recommended` | `windows_recommended_partial.qls` |

- 这一对是 Windows 11 24H2 认证用的组合。脚本按查询包的版本段核对命令行的版本。
- 版本不符时仅写一行 `warn` 并继续。原因：自查可以用别的组合，认证前按上表再来一次。
- 查询包 1.1.0 没有 `mustfix.qls` 与 `recommended.qls` 两个文件，两个短名分别对应上表的 `*_partial.qls`。

## 前提

- `codeql.exe`（CodeQL 命令行 2.15.4）与查询包已下载到本机。缺任一项时脚本停下并写出路径。
- Visual Studio 2022 生成工具（含"适用于 ARM64 的 C++ 生成工具"）与 Windows SDK。脚本按固定路径找 `msbuild` 与 `vcvarsall.bat`。
- `-Work` 的路径不含空格。
- `dvl.exe` 取自 WDK 包：脚本在 `if_re\packages` 下的 `Microsoft.Windows.WDK.*\c\tools\dvl\` 里找，x64 包优先。
- 不下载任何东西，不签名，不打包。

## 命令

```
pwsh -NoProfile -File tools\sa\run-codeql.ps1 `
  -CodeQL ..\tools-dl\codeql\codeql\codeql.exe `
  -Work ..\tools-dl\codeql\work
```

结果：末行是 `RUN-CODEQL: OK mustfix=<n> recommended=<n> dvl=<路径>`。`mustfix` 大于 0 时这一行改写 `FINDINGS`，退出码 2。

执行次序：

1. 选组。组表仅有一组 `kmd`，模块号是 `KMD`，路径规则是 `^driver/`。改动的路径都不在 `driver\` 下时一个组都不选，打印 `RESULT: PASS (nothing selected)`，退出码 0。
2. 核对 CodeQL 命令行与查询包的版本。不符时写一行 `warn`。
3. 导入 `vcvarsall x64_arm64`。
4. 用 `codeql database create` 跟踪一次 ARM64 Release 构建，数据库建在 `-Work\db`。
5. 每个套件运行 `codeql database analyze`，各出一份 SARIF 2.1.0。
6. 每个套件汇总，每条规则一行。
7. 把 `recommended.sarif` 拷进 `-Work\dvl\`，运行 `dvl.exe` 生成 DVL。

`-Plan` 仅打印选组结果与理由，不建库、不分析，退出码 0。

### 参数

| 选项 | 作用 |
|---|---|
| `-CodeQL` | `codeql.exe` 的路径 |
| `-Pack` | 查询包的引用，缺省 `microsoft/windows-drivers@1.1.0` |
| `-PackDir` | `--additional-packs` 用的目录 |
| `-Repo` | 仓库根。驱动源码与构建工程都从这里取，缺省脚本所在仓库 |
| `-Work` | 数据库、驱动构建产物、日志与 DVL 的目录 |
| `-Suites` | 套件短名，缺省 `mustfix,recommended`。表里没有的短名报错，退出码 1 |
| `-Modules`、`-Changed`、`-ChangedFile`、`-Groups`、`-All` | 选组，判定次序见 `tools\lib\test-select.ps1` |
| `-Plan` | 仅打印计划 |
| `-SkipBuild` | 复用 `-Work\db` 里已有的数据库，不重建。不运行 MSBuild，也不导入 `vcvarsall` |

## 独立的构建目录

- 驱动构建的产物仅写 `-Work\out\` 与 `-Work\obj\`，不写工作树的 `driver\build\`。
- 构建命令是 `/t:Rebuild` 的 ARM64 Release，另加 `/p:RkgMcdm=0`，仅分析 WDDM 变体。
- 另加 `/p:SpectreMitigation=false` 与 `/p:SignMode=Off`：CodeQL 仅跟踪编译，不需要缓解措施与签名。
- 原因：跟踪的构建与工作树里的常规构建互不影响，两者可以同时进行；常规的增量构建也不会因这次重新编译而失效。
- MSBuild 的诊断另写进 `-Work\logs\msbuild.log`。原因：`codeql` 按 OEM 代码页解码子进程的输出，中文诊断在 `create.log` 里是乱码，建库失败的原因以 `msbuild.log` 为准。
- 建库里一个 C 文件都没有时判失败，停止行写 `no C sources were extracted`。

## SARIF 汇总

- 每套件一份 SARIF，写在 `-Work\<短名>.sarif`。
- 每条规则一行：`RULE <ruleId> level=<级别> count=<n> first=<文件>:<行>`。没有 region 时行号写 `?`。
- 每套件之前另写一行 `--- <短名>.sarif: results=<n>`。
- 一条规则有多个结果时，`first` 写其中一处的文件与行号，`count` 写条数。
- 日志在 `-Work\logs\` 下，一步一份：`version.log`、`msbuild.log`、`create.log`、`baseline.log`、`analyze-<短名>.log`、`dvl.log`。
- 工具出错时退出码 1，停止行写 `RUN-CODEQL: FAIL (<哪一步> exit <码> log <路径>)`。

## 驱动验证日志

- 驱动验证日志的文件名是 `<驱动名>.DVL.XML`。本项目的驱动名是 `rk3588gpu`，架构参数是 `Arm64`。
- 脚本把 `recommended.sarif` 放进 `-Work\dvl\`，运行 `dvl.exe /manualCreate rk3588gpu Arm64 /sarifPath <Work>\dvl`，产物是 `-Work\dvl\rk3588gpu.DVL.XML`。
- XML 里的 `…Semmle.Summary` 一节记每条规则的结果条数，`…Semmle.Defect.<ruleId>` 一节记具体结果。另有 `SEMMLE_MUSTRUN_SKIPPED` 记没有运行的查询。
- 脚本核对 XML 存在且含 CodeQL 一节（`Semmle`）。缺任一项时判失败，不写 `OK` 行。
- HLK 测试机上的位置：把 `.DVL.XML` 拷到测试机的 `%systemdrive%\DVL` 目录。拷之前清空该目录，免得旧的日志被一起读走。`[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/develop/creating-a-driver-verification-log]`
- DVL 里的超时、空间不足一类非成功结果不影响认证，不会让静态工具测试失败。

## MSVC 代码分析

`tools\ci\host-ci.py --analyze` 用 MSVC 的 `/analyze` 检查改动的驱动源文件。它只编译改动的文件，不建 CodeQL 数据库，不生成 SARIF 与 DVL；CodeQL 的整轮分析仍按上文运行。

```
python -I tools\ci\host-ci.py --base <起点> --analyze
```

结果：末行 `HOST-CI: PASS (<n> item(s))`，其中 compile 一项的名字是 `compile-kernel-one /analyze`。

- 范围：`driver\` 下直接改动、仍存在的 `.c`，以及它们用 `#include "…"` 包含的驱动头文件（例如 `driver\vmpolicy.h`）。子目录里的文件不在内；只改了驱动头文件、没有 `.c` 时这一项不出现，报告里只写一条说明。WDK、SDK 与 CRT 的头不分析。
- 做法：compile 一项本来就用 `test\compile-kernel-one.ps1` 按内核态选项（ARM64、`/kernel`、`/W4 /WX`）只编不链接这些文件，该脚本的选项里写死了 `/analyze-`。给 `--analyze` 时，`host-ci.py` 给这个子进程设环境变量 `_CL_=/analyze /analyze:WX- /external:anglebrackets /analyze:external-`：`cl` 把 `_CL_` 的内容接在命令行之后，脚本不改。各开关的作用：

  | 开关 | 作用 |
  |---|---|
  | `/analyze` | 后出现，盖过脚本写的 `/analyze-` |
  | `/external:anglebrackets` | 用尖括号包含的头（WDK、SDK、CRT）算外部头；驱动自己的头一律写 `"名字.h"`，不在此列 |
  | `/analyze:external-` | 不分析外部头。WDK 的 `km\crt\intrin.h` 自身有分析告警 C28251（`_setjmp` 的批注不一致），分析它时，`/WX` 把它升为错误 C2220，凡包含 WDK 头的驱动源文件都停在那里，驱动代码轮不到分析 |
  | `/analyze:WX-` | 分析告警不按 `/WX` 升为错误。升为错误时 `cl` 报出第一条分析告警就停下，同一文件的其余告警看不到；不升时全部列出。编译器告警仍由 `/WX` 升为错误 |

  编译器对外部头的告警级别不变：脚本的 `/external:W4` 与这些头原先受的 `/W4` 同级。不另加 `/external:W0`：它盖过 `/external:W4` 时 `cl` 多写一行 D9025。
- 判定：`cl` 盖掉 `/analyze-` 时写一行 D9025 命令行警告，`compile-kernel-one.ps1` 见到这一行就判失败。因此这一项不看脚本的退出码，改按脚本为每个文件写的日志复判：日志第 2 行须是 `exit 0`，其后除这一行 D9025 与下节已知告警表、存量基线合起来放过的告警之外没有 `warning <码>` 或 `error <码>` 行。全部文件都满足时这一项为 `PASS`，`test-report.json` 中这一项的 `note` 末尾写 `<n> file(s), /analyze clean`；有告警而全部被放过时写放过的条数与来源（仅已知表写 `<k> known warning(s) (tools/ci/analyze-known.txt)`，仅基线写 `<k> baseline warning(s) (tools/ci/analyze-baseline.txt)`，两者都有时写 `<k> allowed warning(s) (<m> known, <b> baseline)`），末尾均接 `, no other`，终端的 `PASS` 一行也写这一句。
- 驱动代码自身有超出放过条数或未登记的分析告警时这一项为 `FAIL`：`note` 写告警行数、涉及几个文件、去重后几条、其中放过几条与第一条不通过告警；`diagnostics` 列出去重后的全部不通过诊断，每条写 `<仓库相对路径>(<行>): warning <码> <函数> (<报出它的源文件>…)`，并附期望条数、实报条数与改法，同一个头文件里的告警由几个源文件报出时只算一条。函数取自 `cl` 写在目标文件旁的 `<名字>.nativecodeanalysis.xml`，取不到时不写。终端在 `FAIL` 一行之后列出前 6 条，其余写进 `host-ci.log`。告警是否属实要逐条读源码判断，`host-ci.py` 只放过已知告警表与存量基线登记的告警。
- 日志：每个文件一份 `tmp\ci-host\<运行>\kernel-one\<名字>.log`，第 1 行是 cl 命令行，第 2 行是 `exit <码>`，其后是编译器输出；旁边是 `cl` 写的 `<名字>.nativecodeanalysis.xml`。整项的输出在 `tmp\ci-host\<运行>\<序号>-compile-kernel-one-analyze.log`。报告的 `options.analyze` 为 `true`，已知告警表与存量基线放过的诊断合并去重后按 `diagnostics` 的格式写在这一项的 `known_diagnostics`。
- `host-ci.py` 的其余选项与报告见[电脑上的测试 › 按改动选测](../../host/README.md#按改动选测)。

### 已知告警表

`tools/ci/analyze-known.txt` 登记已逐条读源码判为误报的分析告警；`tools/ci/analyze-baseline.txt` 登记尚未逐条判定的存量告警基线。`host-ci.py --analyze` 把两张表合起来放过存量告警，只拦截新增或超出条数的告警，不判 `FAIL` 并在结论里计数。

- 已知告警表格式：每行 `<仓库相对路径> <告警码> <函数> <条数> <判定与理由>`，字段用空白分隔，判定与理由占到行尾；`#` 开头的行与空行不算。不写行号：改动上方的代码会移动行号，按行号登记的条目随即失效。例如：

  ```
  driver/vmpolicy.h C6385 RkgPvTextDec 1 误报：……分析器推不出这个上界。
  ```

- 匹配与合表：本次报出的告警按文件、告警码与函数分组（同一组内不同行号各算一条，同一行由几个源文件报出只算一条；头文件里的告警归属该头文件自身的仓库相对路径，不按包含它的 `.c` 重复登记）。同一组在两张表同时命中时，允许条数取两表的较大值且放过计数不重复，不会把两表条数相加。组内条数不超过允许条数时整组放过；超过时整组照常判 `FAIL`，每条诊断末尾加 `[<来源> count <条数> exceeded: expected <= <条数>, actual <实报>; fix: …]`（表里不写行号，分不出哪一条是新的）；两张表都未登记的新组末尾加 `[unlisted: expected 0, actual <实报>; fix: …]`。取不到函数名的告警不与表比对。
- 说明（只提示、不阻断）：任一表里的条目本次报出的条数少于登记条数时，报告的 `notes` 写 `<表>: <文件> <码> <函数> reported <m> of the <n> allowed; lower the count…`；条目所在文件在本次分析的源文件或它们包含的头文件之内、却一条也没报出时写 `… not reported although <n> analyzed file(s) contain it; delete the entry…`；基线条目已被已知告警表完全覆盖时提示删去冗余的基线行。本次没有分析到的文件不提示。
- 任一表的格式不对，或表内同一文件、告警码与函数写了两行时，这一项为 `FAIL`，`note` 写出行号。
- 已知告警表维护：规则不变，只录入已逐条读源码判为误报的告警，理由写清分析器漏推的约束；真实缺陷改代码，不入表。修掉或改写代码后按上一条的说明减少条数或删除条目。
- 存量基线规则与更新：`tools/ci/analyze-baseline.txt` 每行 `<仓库相对路径> <告警码> <函数> <条数>`，不写行号与理由，按路径、告警码、函数排序。基线只作棘轮缩减：修掉告警后按 `NOTE` 提示减小条数或删行，不要为新增告警手动加行；确认为误报的告警改入 `tools/ci/analyze-known.txt` 并附理由，同时删去基线里对应的行。头文件里的告警按现有判定的归属方式记在头文件自身路径下，由多个 `.c` 包含时只计一组。需要从当前 `HEAD` 全量重生成基线时运行：

  ```
  python -I tools/ci/host-ci.py --analyze-baseline
  ```

  该命令把 `host-ci.py` 会以 `/analyze` 编译的全部源文件（`driver/` 下的直接 `.c`，不含子目录）全量编译一遍，函数名取自各文件对应的 `.nativecodeanalysis.xml`，排除已被 `tools/ci/analyze-known.txt` 完全覆盖的组后覆写 `tools/ci/analyze-baseline.txt`（整轮约 3～5 分钟；任意文件编译退出码非 0 或出现无函数名的诊断时拒写文件并报出日志路径）。

## 限制

| 限制 | 说明 |
|---|---|
| 仅分析内核驱动 | 用户态驱动与 INF 不在分析范围；`/p:RkgMcdm=0` 仅建 WDDM 变体 |
| 整轮约 11 到 12 分钟 | 含一次全量 ARM64 构建与两个套件的分析 |
| 查询包 1.1.0 与命令行 2.15.4 配对 | 换其中一个版本时仅写 `warn`，认证前按"版本对照"再来一次 |
| DVL 仅放 CodeQL | CAR、SDV 的结果不放，认证要求的其他工具另行处理 |
| `-Work` 不能有空格 | CodeQL 跟踪的构建命令按空白分词，路径带空格时构建失败 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[开发板测试](../../board/README.md)（`TST-BRD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [testing.md](testing.md)：电脑单测覆盖什么、运行步骤与判据、验证记录。
