# 通用驱动合规的参考

本文件列 INF 的核对工具 `infverif` 与用户态 DLL 的核对工具 ApiValidator 的路径、参数、例外表与日志行。

- 文档号：`INS-PKG-DCH`。

## ApiValidator

ApiValidator 静态分析二进制引用的 API，判断它能否作为通用驱动（Windows Driver）的一部分发布。工具返回错误表示二进制调用了该目标不允许的 API。

### 工具与清单

| 项 | 路径或取值 |
|---|---|
| `apivalidator.exe` | `<WDK 包根>\c\bin\<版本>\x64\apivalidator.exe` |
| `aitstatic.exe` | 与 `apivalidator.exe` 同目录；由 `apivalidator.exe` 自己调用，不需要单独传参 |
| API 清单 | `<WDK 包根>\c\build\<版本>\universalDDIs\<架构>\UniversalDDIs.xml` |
| 白名单清单 | `<WDK 包根>\c\build\<版本>\universalDDIs\<架构>\ModuleWhitelist.xml` |
| 缺省 WDK 包根 | `%RK3588GPU_NUGET_ROOT%\Microsoft.Windows.WDK.x64.10.0.26100.6584`（见[构建参数与判读](../build/reference.md)） |
| 版本目录 | `10.0.26100.0`。`tools\check-apivalidator.ps1` 的 `Get-WdkApiTool` 在包根下找含 `x64\apivalidator.exe` 的目录，不写死在参数里 |

- 工具或六份清单缺一份时脚本停止，写出缺的路径。
- 三份架构的清单都要在：包内同时有 ARM64、x64、x86 的用户态 DLL，缺哪份架构的清单都无法核对那一组。

### 参数

| 参数 | 取值 | 本脚本是否传 |
|---|---|---|
| `-BinaryPath:` | 分号分隔的文件或目录 | 传。一次调用只放同一架构的文件 |
| `-SupportedApiXmlFiles:` | 分号分隔的 `UniversalDDIs.xml` | 传。按文件架构取对应的一份 |
| `-ModuleWhiteListXmlFiles:` | 分号分隔的 `ModuleWhitelist.xml` | 传。每次都给 |
| `-Arm64ecSupportedApiXmlFiles:` | ARM64X 文件 x64 视图的清单 | 只在 ARM64 一组传，取 x64 的 `UniversalDDIs.xml` |
| `-Arm64ecModuleWhiteListXmlFiles:` | 同上，白名单 | 只在 ARM64 一组传，取 x64 的 `ModuleWhitelist.xml` |
| `-ExclusionList:` | 按 API 全局排除的文件 | 不传。例外按文件绑定，见下节 |
| `-StrictCompliance` | 把 `IsApiSetImplemented` 提示当作错误 | 不传 |
| `-CheckBannedAPIs` | 把清单里的 API 当作错误 | 不传 |

- ARM64 一组多传两项 ARM64X 参数：ARM64X 二进制由工具自己分 ARM64 与 ARM64EC 两条腿分析，x64 腿按 x64 的清单核对。WDK 的 MSBuild 在 `Platform` 为 ARM64EC 时同样补这两项 [SDK: WindowsDriver.Common.targets:1993]。
- 参数值里有空白时加引号，否则含空格的路径会被拆成两个参数。
- 退出码：`0` 全部是通用驱动，`-1` 有文件不是，`-2` 工具出错 [SDK: WindowsDriver.Common.targets:2011]。

### 分组

1. 收集 `<包>\wddm\*.dll` 与 `<包>\idd\**\*.dll`。收集表是 `tools\check-apivalidator.ps1` 开头的 `$CollectDirs`；别的子目录出现用户态 DLL 时加一行。包内没有的目录跳过：不带虚拟显示器的包仍核对 `wddm\`。
2. 读每份文件开头 4096 字节的 PE 头，`e_lfanew` 在 0x3C，PE 签名之后 2 字节是机器类型。`0xAA64` 是 ARM64，`0x8664` 是 x64，`0x14C` 是 x86。
3. 每个有文件的架构调用一次，一次调用里的文件路径用分号连接。文件多时一次调用的耗时主要花在工具首次调用 `aitstatic.exe`，逐份调用会成倍增加。

### 例外表

例外表在 `tools\check-apivalidator.ps1` 的 `Test-ApiValidatorException` 中，三列：文件名正则、API、理由。文件名与 API 都对上时放过，理由写进 `apivalidator.txt`。

| 文件名正则 | API | 理由 |
|---|---|---|
| `^RusticlOpenCL_(arm64\|x64\|x86)\.dll$` | `bcryptprimitives.dll!ProcessPrng` | Rust 标准库的随机数来源。`ProcessPrng` 是 `BCryptPrimitives.dll` 的公开函数，本项目不修改 rusticl 与 Rust 标准库 |

- 例外表不覆盖其他文件：`rk3588gpu_umd_x86.dll` 一类文件调用同一个 API 仍判失败。
- 放过的错误仍计入 `excepted` 计数，日志写出理由。
- `IsApiSetImplemented` 提示不判失败，按文件计入 `apiset` 计数。它针对的是不包含 `user32` 等 API 集的 OneCore 版本；本项目的用户态驱动与 ICD 只在带 `user32` 的桌面会话里载入。

### 输出行

| 行 | 含义 |
|---|---|
| `APIVAL <文件> <架构> errors=<n> excepted=<n> apiset=<n> ok` | 该文件通过：错误只有例外表里的，或没有错误，且有结论行 |
| `APIVAL <文件> <架构> errors=<n> excepted=<n> apiset=<n> FAIL` | 该文件失败，下一行起逐条写原因 |
| `  <文件>: unsupported API call to "<dll>!<API>"` | 例外表以外的错误 |
| `  <文件>: no verdict line (Universal / NOT Universal) for this file (tool error)` | 输出里没有这份文件的结论行，工具出错 |
| `  <文件>: no output for this file (tool error)` | 输出里没有这份文件的任何行 |
| `  <文件>: tool error: apivalidator exit <码>` | 工具退出码不是 0 或 -1 |
| `APIVALIDATOR PASS files=<n> excepted=<n> apiset=<n>` | 末行，全部通过 |
| `APIVALIDATOR FAIL files=<n> failed=<n> (<文件>: <第一条原因>)` | 末行，有文件失败 |
| `APIVALIDATOR: <n> DLL(s), arm64=<n> x64=<n> x86=<n>` | 收集结果 |
| `APIVALIDATOR: <架构> batch exit <码>, tool output in <日志>` | 该架构一次调用的退出码与原文位置 |

- 脚本退出码：`0` 通过，`1` 失败。
- `-LogDir` 缺省是 `<包>\logs`。包目录是只读的现成包时，显式给一个可写的目录。
- 日志：
  - `<LogDir>\apivalidator-<架构>.txt`：该架构一次调用的命令行、退出码与工具输出的原文。
  - `<LogDir>\apivalidator.txt`：上表的逐文件行、放过理由、失败原因与末行。
- `tools\build.ps1 -ApiValidate` 把 `<LogDir>` 定为包目录的 `logs\`，并与 `build-info.txt`、`SHA256SUMS` 一起留在包里。

## infverif

| 项 | 取值 |
|---|---|
| `infverif.exe` | `<WDK 包根>\c\tools\<版本>\x64\infverif.exe`（x64 主机版）。ARM64 的 WDK 包里只有 ARM64 版 |
| `/w` | 通用驱动（Windows Driver）的要求：声明式与驱动包隔离 |
| `/k` | 声明式 |
| `/h` | WHQL 的要求，随每次生成变化 |
| `/u` | Universal |
| 缺省模式 | 不给模式参数时的要求（`infverif /?` 只列 `/h`、`/w`、`/u`、`/k` 四个模式，不给时按工具内置的缺省要求核对） |
| 本项目 INF | 一律 `/w /v` |
| `pl330dma.inf` | 缺省模式：它把 `pl330dma.sys` 装进 `12`，`/w` 会报 `ERROR(1322)`；它的 INF 归上游社区源码树 |
| 判据 | 退出码 0；本项目 INF 另要求 0 条 `WARNING`，有警告即停（`infverif` 遇到警告仍以 0 退出）；社区驱动的 INF 的 `WARNING` 只计数。每份 INF 核完一行 `infverif ok (<INF 名>, <模式>, <n> warning(s))` |
| 日志 | `logs\build\<时间戳>\infverif-<变体>.txt`（两份 GPU 变体、采集驱动、输入音频驱动）与 `idd\` 的同名日志 |

- 盖章之前 `DriverVer` 是 `0.0.0.0`，`infverif` 报 `ERROR(1217)`。各构建脚本先把 INF 复制一份、按本包版本盖章再核对。
