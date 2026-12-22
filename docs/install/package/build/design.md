# 构建与打包的设计

本文件写组包为什么分成这几步、各步之间的顺序约束，以及几个做法的取舍。各脚本的参数与判读见 [reference.md](reference.md)。

## 概述

组包由 `tools/build.ps1` 按步骤执行：先运行主机自测，再编两个内核变体，然后从 `mesa\out\` 取其它组件的产物，盖章、签名、组包并写清单。Vulkan 驱动、OpenGL 库、D3D 用户态驱动与 OpenCL 包由 `mesa\` 下的脚本先编好；板上程序、转发 DLL 与虚拟显示器驱动包在组包过程中现编。产物落在 `out\<时间戳>\`，按变体分目录，包根放清单。

## INS-PKG-BUILD-PIPE 组包主流程

### 触发条件

开发者在仓库根目录运行 `tools/build.ps1` 时启动。中途任一步失败，脚本停在那一行并输出 `FAILED: <原因>`。

### 流程

1. 运行主机自测，不通过就停；`-SkipTest` 跳过。缺省运行 `test\run-changed.ps1 -Skip tool,check`，`-FullTest` 改为运行整套 `test\run.ps1`（见下文"主机自测按改动选测"）。
2. 用同一条 MSBuild 命令编两遍，靠 `/p:RkgMcdm=0|1` 分出 `wddm` 与 `mcdm` 两个变体；再编采集驱动与输入音频驱动。四个工程缺省都增量编译（见下文"增量编译与版本号"）。
3. 建两个变体目录，拷 `.sys`、盖章 INF 与固件。
4. 在 `wddm\` 放 UMD、拒绝名单、整套 ICD 件与 OpenCL 四件。
5. 签名，编 ACPI 表（输入没变时复用已有的表，见下文"ACPI 表只在输入变化时生成"），收板上脚本与程序，拷 mesa 包。
6. 缺省编虚拟显示器驱动并拷进 `idd\`。
7. 核对包内每一份 `.sh` 没有 CR 字节；有 CR 时不生成驱动包，失败行写文件名与第一处 CR 的行号。
8. 写 `build-info.txt` 与 `SHA256SUMS`，同时留一份到日志目录。

### 顺序约束

- 输入在组包之前定位：`wddm\` 的 ICD 件与 UMD 要在 `inf2cat` 之前进目录，生成的 `.cat` 才覆盖它们。
- 三份 UMD 与整套 ICD 件由 mesa 的脚本编好，本脚本只核架构与导出名，不再编。
- 缺件或架构不对时停在定位这一步，不生成缺件的包。
- 包内 `.sh` 的换行在写清单之前核对：清单要覆盖包里全部文件，有 CR 时整次生成驱动包失败，不留半成品包。
- 生成 `build-info.txt` 与 `SHA256SUMS` 必须在最后：清单要覆盖此前放进包的全部文件。

### 环境变量去重

- 有的会话给子进程三份 `Path`/`PATH`/`path`。`vcvars` 只改其中一份，后写回的两份把它冲掉，`cl.exe` 就找不到。
- 合并规则：`PATH` 各份合并后去重，其余重名变量留第一份，一次重写整个环境块并输出一行提示（`tools/env-dedup.ps1`）。
- 调 `vcvars` 的脚本都先合并：组包、mesa 驱动与 GL 库、试编、测试程序、探针。

### 可选步骤

- 自测可以跳过（`-SkipTest`），ACPI 表可以跳过（`-SkipSsdt`）。两者都不影响包里其它件。
- `tools\build-ssdt.ps1` 或 `.asl` 不在时只警告，不失败。
- 虚拟显示器驱动只在未给 `-NoIdd` 时编进 `idd\`。

### 增量编译与版本号

- 四个内核工程（GPU 驱动的两个变体、采集驱动、输入音频驱动）缺省用 `/t:Build`，给 `-Clean` 时用 `/t:Rebuild`。
- 缺省版本号每分钟不同。版本号若写进 C 编译器的预处理定义，编译命令行每次都变，MSBuild 因此重编工程里的每个 `.c`，`/t:Build` 也不例外。因此版本号不进 C 的编译命令行。
- 版本号只有一个来源：MSBuild 属性 `Rk3588GpuVersion`、`Rk3588HdmiRxVersion`、`Rk3588HdmiRxAudVersion`。`tools\build.ps1` 用 `/p:` 传入 `-Version`；直接运行 MSBuild 不传时为 `0.0.0.0`。工程按同一个属性生成两处：
  - `.rc` 的版本资源：属性只进 `ResourceCompile` 的预处理定义。每个工程只有一个 `.rc`，版本号变化只重编它。INF 的 `DriverVer` 由 `tools\build.ps1` 盖章，取同一个 `-Version`。
  - C 代码报告的版本：工程里的目标（`driver\rk3588gpu.vcxproj` 的 `RkgWriteVersionHeader`、`hdmirx\rk3588hdmirx.vcxproj` 的 `HrxWriteVersionHeader`）在 `ClCompile` 之前按属性写生成的头，用 `WriteLinesToFile` 的 `WriteOnlyWhenDifferent`，内容不变时不写。GPU 驱动的头是 `gpuversion_build.h`（版本串 `GPU_DRIVER_VERSION`，经 `driver\gpuversion.h` 只由报告版本的五个源文件包含）；采集驱动的头是 `hrxversion_build.h`（`STATE` 出参的版本四段 `HRX_VER_A`～`HRX_VER_D` 与 `DriverEntry` 日志行的版本串 `HRX_VER_STR`，只由 `hrx_diag.c` 包含）。输入音频驱动的 C 代码不用版本号。
- 生成的头放在各工程（GPU 驱动按变体）自己的中间目录 `build\ARM64\<配置>\obj\gen\` 下，该目录在包含路径里。理由：
  - 直接运行 MSBuild 与经 `tools\build.ps1` 时，`.sys` 的 `FileVersion` 与内嵌的版本串总是相同：生成头与 `.rc` 取同一个属性。版本号若由构建脚本另写进源码目录的头，直接运行 MSBuild 时 `.rc` 取命令行的版本、C 代码取上一次构建脚本写下的版本，两者不同。
  - 生成头不在源码目录，不纳入版本管理，生成驱动包之后打包工作树仍然干净。
  - 头的内容变化时 MSBuild 按编译时记下的头文件依赖只重编包含它的源文件，不需要另改包含者的时间戳。
- 不经 MSBuild 的单文件编译（`test\compile-kernel-one.ps1`）的包含路径里没有中间目录，包含生成头的源文件用 `__has_include` 判断，按 `0.0.0.0` 编。单文件编译只编不链接，不产出 `.sys`。
- 组包脚本在每个内核工程编完后核对版本（`Test-DriverVersion`），不符就停：
  - `.sys` 的 `FileVersion` 等于本次版本号，证明 `.rc` 重编了。
  - GPU 驱动的两个变体与采集驱动：`.sys` 里以 NUL 结尾的 ASCII 串 `a.b.c.d` 至少有一个，并且全部等于本次版本号，证明包含生成头的源文件也按本次版本号重编了。旧版本号或 `0.0.0.0` 留在映像里时停在 `... carries the ASCII version string(s) ...`。
- `-Version` 的各段不带前导 0：`.rc` 的预处理与采集驱动的版本头把每段当作 C 整数字面量，以 0 开头的按八进制读。

### ACPI 表只在输入变化时生成

- 生成一次要在 WSL 里用 `iasl` 编、反汇编并回编两份表（带与不带音频节点），`tools\build-ssdt.ps1` 开头还先删掉已有的产物。
- 表只由三项输入决定：`acpi\gpu0-ssdt.asl` 的 SHA256、`tools\build-ssdt.ps1` 的 SHA256（期望的反汇编文本与核对规则都在脚本里）、WSL 发行版名。源文件不 `Include` 其它文件：脚本把源文件单独复制到临时目录再编，有 `Include` 时也编不过。
- 成功生成后，三项与两份表（`ACPITABL.DAT`、`ACPITABL-audio.DAT`）的 SHA256 写进产物目录 `driver\build\ssdt\inputs.txt`。下一次生成驱动包时先计算三项并重算两份表的哈希：与 `inputs.txt` 相同、且没给 `-Clean` 时不调脚本，仍把两份表、源文件、反汇编与生成时的构建日志复制进包并计算哈希，结果行写 `ok (inputs unchanged, reused): …`。表的哈希与生成时不同（表被改写或换成了别的文件）时按输入变化处理。
- 不同、缺表、或给了 `-Clean` 时先删掉 `inputs.txt` 再调脚本：脚本中途失败时产物不全，下一次必须重新生成。
- 按内容的哈希比较，不按时间戳：只改时间戳（例如切换分支后切回）不算变化。
- `iasl` 本身的版本不在输入里：脚本每次生成都把它写进 `build-ssdt.log`，版本不是 20230628 时警告；在同一个发行版里升级 `iasl` 后要重新生成时，给 `-Clean`。

### 主机自测按改动选测

- 缺省运行 `test\run-changed.ps1 -Skip tool,check`：它按相对 `main` 的改动（`main...HEAD`、未提交与未跟踪的文件）选出编译检查与主机自测，依次运行。打包工作树相对 `main` 的改动就是这一包新并入的分支，这些分支的主机自测在合入前已运行过，生成驱动包时不再重复。
- 工具自测与文档检查（`tool`、`check` 两类）不在出包的自测里：这两类测的是脚本与文档本身，出包时要挡的是并进来的驱动源文件编进包后的逻辑错误，由主机自测与编译检查覆盖。也不另设"出包时也运行工具自测"的开关，要运行时在打包工作树里另行运行这两类测。
- 跳过的类由 `run-changed.ps1 -Skip` 原样转给 `host-ci.py --legacy --skip`，过滤只在 `host-ci.py` 一处；`check` 在其中时文档检查的清单为空。
- 没有选中任何项时，`run-changed.ps1` 写 `run-changed: nothing to run`，结果行写 `nothing to run (no host-test input changed since main)`。选中了项时，结果行写它的末行 `RUN-CHANGED: PASS (<n> item(s))`。
- `-FullTest` 改为运行整套 `test\run.ps1`，输出与日志和按改动选测之前相同。
- 工作树里没有 `test\run-changed.ps1` 时（分支的起点早于引入它的提交）同样运行整套 `test\run.ps1`，标题行写 `=== host self-test (test\run.ps1, test\run-changed.ps1 not found)`。
- 不论运行哪一个，退出码非 0 时都停在自测这一步；全部输出写进日志目录的 `selftest.txt`。
- 文档检查要查的文件清单写进清单文件 `test\out\run-changed\doc-lint-paths.txt`（每行一个 `/` 分隔的相对路径，UTF-8 无 BOM），以 `python -I tools\doc-lint.py --format legacy --paths-file <清单文件>` 传给 doc-lint，不拼进命令行。原因：Windows 的命令行上限是 32767 个字符，含结尾的空字符 [网页: https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-createprocessw]；打包工作树相对 `main` 改了数千个文件时，逗号拼接的清单超过上限，子进程无法启动，报 `文件名或扩展名太长`。其余各项的参数是固定的几个词，不随改动的文件数增长。`-List` 只列出选中的项，不写清单文件。
- 每项启动子进程前估算命令行的长度（`pwsh` 的完整路径、`-NoProfile -File` 与该项的参数，每个参数按加一对引号、每个 `"` 与 `\` 再加一个转义符计，只会偏大）。超过 32000 个字符时不启动该项、记为失败，写一行 `run-changed: <项名> not started: command line length <n> exceeds the limit 32000`。这样以后某一项的参数再随改动增长时，报出的是原因，而不是系统的启动错误。

### 档位

- `release` 档是完整的驱动包，包含档位表的全部部分。`dev` 档用于日常上板：缺省不带 `opencl`、`linux`、`mcdm` 三个部分，出包与装包都更快。
- 档位表是 `tools\build.ps1` 的 `$ProfileParts`，列出 `opencl`、`linux`、`mcdm` 三个部分，每个部分写带入组件与不包含时缺少的内容。档位规则只写在这一处：`-ListParts` 与 `-TablesJson` 只读地打印结果，供脚本与文档引用，不另抄一份名单。
- 带入组件：`-PkgInclude` 也可以写组件名，组件是某部分的带入组件时包含该部分。`opencl` 的带入组件是 `umd-cl`；`linux`、`mcdm` 没有带入组件，只能写部分名。
- 不包含 `opencl` 时，INF 删除 `OpenCLDriverName` 与 `OpenCLDriverNameWow`，不只去掉写入它们的 `AddReg` 行。原因：覆盖安装保留旧包写下的 `AddReg` 值。当旧包含 OpenCL 时，留下的值指向旧包驱动库目录里的 `RusticlOpenCL.dll`。因此，`[OpenCl_Device_DelReg]` 删除这两个值，做法与 INF 里 `[Hmft_Device_DelReg]` 删除编码 MFT 的注册相同。
- `dev` 档的 `vulkan\` 两个注册名 DLL 建成 `wddm\` 实体的硬链接，不另存一份。链接前核对两份的 SHA256，保证 `vulkan\` 的内容与 `release` 档相同。
- 档位改变包里的文件组成与盖章的 INF。因此，细分组件的内容标识计入档位与包含的部分：同一份源码出的 `dev` 包与 `release` 包，标识不同，常驻安装不会把两者当作相同。

### ABI 头清单

- `tools/pkg/abi-headers.txt` 列出 mesa 构建实际读取的 `driver\` 文件：内核与用户态共用的契约头，以及 mesa 直接编译的内核纯函数。`driver\` 的其余文件（内核源文件、仅内核使用的头）不列，只改它们时不重编用户态各件。
- `tools\build.ps1` 的 `-TablesJson` 把列出的文件算进读 mesa 产物的组件的路径（`umd-d3d`、`umd-d3d12`、`umd-vk-gl`、`umd-cl`、`hmft`），改契约头即选中这些组件。共享结构变了而用户态没重编时，板上的旧用户态驱动与新的内核驱动对不上。
- 清单须写全：漏列一个文件时，改它选不中读它的组件。

## INS-PKG-BUILD-RES 输入定位与 PE 核对

### 触发条件

主流程进入第 2b～2d 段时，对 mesa 包、三份 UMD 与 OpenCL 包各运行一次。

### 流程

- `Find-Umd` 接受文件、目录或 `*-x4umd` 目录三种给法；不给参数时取 `mesa\out` 下最新的 `<yyyyMMdd-HHmmss>-x4umd`。
- `Test-PeMachine` 读 PE 头，核对机器类型：ARM64 `0xAA64`、x64 `0x8664`、x86 `0x014C`。
- `Test-ShimDll` 用 `Get-PeViews` 核对 ARM64X 垫片的两个视图：机器类型、导出名与同目录实体逐条相同、导出全部由本模块实现、导入只有系统 DLL。
- `Test-IcdEntity` 核对 `vulkan\` 的实体：机器类型 AA64、导出不转发、依赖只有系统 DLL。
- `Get-ExportNames` 用 `dumpbin /exports` 取导出名，比较 x86 与 ARM64 两份 UMD 的导出。

### 为什么先定位再组包

- 缺件或架构不对时尽早停止，不留半成品包。
- 注册名上放纯 ARM64 或纯 x64 文件时，另一侧进程会报 193（找不到驱动）。因此核对视图，不只看机器类型。

## INS-PKG-BUILD-STAMP INF 盖章与签名

### 触发条件

每个变体目录建好、文件铺完之后运行。

### 流程

1. `Stamp-Inf` 把 INF 的 `DriverVer` 行改写成前一天的日期与本次版本号。
2. 盖章后的 INF 必须保持 ASCII，出现非 ASCII 字符就停。
3. 每份 INF 按 `Get-InfVerifMode` 的模式表运行一次 `infverif`：本项目的 INF 用 `/w /v`，社区驱动的 INF（`pl330dma`、`rk3xi2c`）用缺省要求。日志第一行写模式与理由，屏幕只打印 `ERROR`、`WARNING`、`INF is` 三类行。退出码非 0 即停；本项目的 INF 有任何 `WARNING` 行也停（`infverif` 遇到警告仍以 0 退出、打印 `INF is VALID`），社区驱动的 INF 的警告只计数。每份核完写一行 `infverif ok (<INF 名>, <模式>, <n> warning(s))`。
4. 用 `signtool` 签 `.sys`；用 `inf2cat /os:Server10_arm64` 生成 `.cat`，再签它。
5. 签完核签名者指纹与证书一致；导出公钥到包根 `rock5t-driver-test.cer`。

### 为什么 `DriverVer` 写前一天

- `inf2cat` 按 UTC 比较签名日期。某些时区的当天日期会被判成"在未来"，`inf2cat` 报错。因此写前一天。

### 工具包与连接器驱动包的 `DriverVer`

`tools\build-usbc.ps1` 与 `tools\build-regpeek.ps1` 各生成一个独立的驱动包，INF 盖章的做法与 GPU 驱动的 `Stamp-Inf` 相同：每次生成驱动包都按前一天的日期与本次版本号改写包内 INF 的 `DriverVer` 一行，仓库里的 INF 不改。前后两包的 `DriverVer` 相同时，`pnputil` 回 `Driver package is up-to-date on device`，板上的旧 `.sys` 换不掉；每次生成驱动包都取新的版本号。

版本号是 `0.<时>.<分>.<秒>`，四段各不超过 255：诊断接口的 `USBC_STATE.DriverVersion` 把四段各放进 8 位（`0xMMmmrrbb`），装不下 GPU 驱动那套 `<DDI 级别>.<两位年份>.<月日>.<时分>`。两个构建脚本把这四个数写进生成的版本头 `usbc\usbcversion.h` 与 `regpeek\regpeekversion.h`：驱动报告的版本（连接器驱动日志的 `init:` 行、`USBC_STATE.DriverVersion`）、`.rc` 的版本资源与包内 INF 的 `DriverVer` 都取这一份。内容不变时不写文件，避免包含版本头的源文件与 `.rc` 每次重编。不经过构建脚本的编译（主机单测）用 `usbc\usbc_ioctl.h` 与 `regpeek\regpeek_ioctl.h` 里的缺省值。

两份版本头纳入版本管理，提交的是缺省版本 `1.0.0.0` 的内容。构建脚本在编译与签名结束后（包括失败退出）用生成版本头的同一个函数把它写回缺省内容，工作树不留改动，生成驱动包的流程要求打包工作树干净。写回本身失败（例如文件被其它进程占用）时写一行警告，写出版本头的路径与原因：编译或签名已经失败时保留编译或签名的错误与退出码；编译与签名成功时脚本以失败退出，因为工作树留着写有本次版本号的版本头。包里的 `.sys` 在编译时已取到本次版本号，INF 已盖章，写回不影响包。写回不用 `git checkout`，没有 git 的环境也能运行构建脚本。

### 包版本号的格式（DDI 级别与两位年份）

`tools\build.ps1` 的缺省版本号格式为 `<DDI 级别>.<两位年份>.<月日>.<时分>`（例如 `30.26.1215.1830`），四段均为不带前导零的无符号 16 位十进制整数（各不超过 65535）：

- 第一段由 `-DdiLevel` 决定（接口级别 `30` 对应 WDDM 3.0，其余可选档位为 `27`、`29`、`31`、`32`）。HLK 的 `Verify run from driver store support and file versioning (Graphics Drivers)` 按 WDDM 版本核对 `DriverVer` 的第一段（第一段为 `0` 时报 `The driver version number did not meet the expected value for this WDDM version. Version expected to begin with 30, found 0.`，开发板实测）；同时板上运行器按版本号第一段识别包档位（`base` 或 `wddm32`）。
- 第二段取本机当前两位年份（转为十进制整数，例如 `26`），使驱动包版本跨年单调递增（例如 `30.27.101.1` 大于 `30.26.1231.2359`），避免仅靠月日与时分在跨年后版本号变小。第二段非零的新包按四段数值比较大于早期第二段为 `0` 的驱动包（例如 `30.26.105.100` 大于 `30.0.1215.1830`）。
- 后两段取生成驱动包的月日与时分（去掉前导零，例如 1 月 5 日 01:00 写 `105.100`），同一年内后生成的驱动包更大。
- 显式传入 `-Version` 时，脚本在开头核对四段均在 `0..65535` 范围内、无前导零且第一段等于 `-DdiLevel`（第二段允许为 `0` 或非 `0`，兼容早期格式与特定前缀需求）；任一条件不符即停止。
- 装回低于当前已装版本的驱动包一律属于降级，步骤见[常驻安装与升级 › 降级到旧版本包](../../setup/resident/README.md#降级到旧版本包)。

### 为什么包内文件的版本资源等于 DriverVer

同一个测试逐个核对 INF 注册的文件：内核驱动的映像与 `UserModeDriverName` 列出的每个用户态驱动 DLL，文件版本都要等于 INF 的 `DriverVer`。转发层 DLL 的版本资源取自实体的版本时，这一项报两类不相等（开发板实测）：`rk3588gpu_umd.dll`（`UserModeDriverName` 的三条同值项各核一次）与 `rk3588gpu_umd12.dll` 的文件版本是 `26.0.8.0`，与 `DriverVer` 不同；`rk3588gpu.sys` 没有报错。

因此两个转发层 DLL 的版本资源不再取实体的文件版本，改由 `umdfwd\build-umdfwd.ps1 -FileVersion` 盖成包版本，`tools\build.ps1` 每次都传 `-FileVersion <包版本>`。组包时另按包内的文件核一次（`Test-FileVersion`），不相等就停，不等上板才发现。

包内各件的文件版本（`wddm\` 下的二十个映像，按包内文件读出）：

| 文件版本 | 文件 |
|---|---|
| 包版本，即 `DriverVer` | `rk3588gpu.sys`、`rk3588gpu_umd.dll`、`rk3588gpu_umd12.dll` |
| `26.0.8.0`，mesa 实体的版本 | `rk3588gpu_umd_arm64.dll`、`rk3588gpu_umd_x64.dll`、`rk3588gpu_umd_x86.dll`、`rk3588gpu_umd12_arm64.dll`、`rk3588gpu_umd12_x64.dll`、`RusticlOpenCL.dll`、`RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll` |
| `0.0.0.0` | `vulkan_panfrost.dll`、`libgallium_wgl.dll`（这两份垫片的版本资源取自没有版本资源的实体） |
| 没有版本资源 | `vulkan_panfrost_*` 与 `libgallium_wgl_*` 六份实体 |

- 与 `DriverVer` 相同的只有内核驱动的 `.sys` 与 `UserModeDriverName` 列出的两个转发层 DLL，这三份也正好是这个测试核对的对象。采集驱动 `hdmirx\rk3588hdmirx.sys` 同样取这个版本号，它不在 `wddm\` 里，未列入上表。虚拟显示器驱动的 INF 取同一个版本号，但 `idd\idd\rk3588idd.dll` 没有版本资源（`idd\` 下没有 `.rc`）。
- 三份已注册却盖不上包版本的 DLL 保持 mesa 的版本：`rk3588gpu_umd_x86.dll`（`UserModeDriverNameWow`）、`RusticlOpenCL.dll` 与 `RusticlOpenCL_x86.dll`（`OpenCLDriverName` 与 `OpenCLDriverNameWow`）。`-UmdDll` 等输入是 `mesa\out` 的产物，源码与构建在 `mesa\src` 的仓库里，本模块的组包脚本只收产物，没有给外部 DLL 改版本资源的手段；收下这条差异的依据是 `Checking file version against INF version` 行只核 `UserModeDriverName` 的项（开发板实测：该行只出现 `rk3588gpu.sys`、`rk3588gpu_umd.dll` 与 `rk3588gpu_umd12.dll`）。这三份不是"没有版本资源"，是资源里的版本与包版本不同。
- `UserModeDriverNameWow` 有在场核对：原文有 `Win32Succeeded(queryResult): Expecting to find regkey UserModeDriverNameWow` 与 `Win32Failed(queryResult): Not expecting to find regkey UserModeDriverNameWow2`，之后没有 `Checking file version` 行（开发板实测）。
- OpenCL 与 Vulkan、OpenGL 的注册值在原文里没有任何核对行（这些值名一次都没出现），其中也没有 `Checking file version` 行（开发板实测）。能证明的只是这些项不按文件版本判断，不是每一项都被逐个查过存在性。
- DXGI 的 `CheckInterfaceSupport(IDXGIDevice)` 与适配器缓存里的 `UMDVersion` 读的就是转发层 DLL 的文件版本，它们从此报包版本。

## INS-PKG-BUILD-MESA mesa 驱动的构建

### 触发条件

需要重新生成 Vulkan 包或 OpenGL 库时，手动运行 `mesa/build.ps1`。

### 流程

1. 按 `-Arch` 选 vcvarsall 与交叉配置：`arm64` 用 `cross/aarch64-clangcl.txt`，`x86` 用 `cross/i686-clangcl.txt`，`x64` 用 `cross/win-x64-clangcl.ini`。`-D3d12` 档用同一套配置，另把 WDK 与 SDK `10.0.28000.2526` 的头四段前插进 `INCLUDE`（比 `-D3d10umd` 档多两段 SDK 28000 的头）。
2. `meson setup` 生成构建目录；配置过且没给 `-Clean` 时只运行 ninja。
3. `meson compile` 编目标；`-Test` 时再运行 `meson test`，只支持 `-Arch x64`。

### 顺序约束

- 构建目录与源码树绑定。更换源码树时用新的 `-BuildDir`，否则脚本只运行 ninja，不重新读取 `-Src`。
- 独立工作树缺 `subprojects/DirectX-Headers-1.0/`，要从主源码树拷入；脚本用 `--wrap-mode=nodownload`，不下载。

## INS-PKG-BUILD-MPKG mesa 包与 ICD 布局

### 触发条件

`mesa/build.ps1` 出齐所需架构的产物之后，运行 `mesa/package.ps1`。

### 流程

1. 用 `dumpbin` 核对 ARM64 Vulkan 驱动：机器类型 AA64、恰好三个 `vk_icd*` 导出、依赖只有系统 DLL。
2. 写 `panfrost_icd.aarch64.json`，`library_path` 换成开发板上的固定路径。
3. `-WithGl` 收 OpenGL 库并逐个核对机器类型与依赖。
4. `-WithX64` 调 `umdfwd/build-umdfwd.ps1` 生成两个 ARM64X 垫片，核对两个视图的导出目标。
5. `-WithX86` 收 x86 实体，另写 `panfrost_icd.i686.json`。
6. 写 `build-info.txt` 与 `SHA256SUMS`。

### 两份 ICD JSON 的差别

- 包里的 aarch64 清单指开发板上的固定路径，供 `install-vulkan.ps1` 安装。
- 驱动包 `wddm\` 的清单由 `tools/build.ps1` 改写成同目录相对路径 `.\vulkan_panfrost.dll` 与 `.\vulkan_panfrost_x86.dll`，因为它装在驱动库目录里。
- 裸文件名走系统 DLL 搜索顺序，带路径分隔符才相对 JSON 所在目录。这是加载器的规则。
- 改写只覆盖已知字段，mesa 包的 JSON 多出字段就停，避免静默丢字段。

## INS-PKG-BUILD-UMDF D3D 用户态驱动与转发 DLL

### 触发条件

需要三份 D3D 用户态驱动时运行 `mesa/x4-panfrost.ps1 -D3d10umd`；组包时由 `tools/build.ps1` 调 `umdfwd/build-umdfwd.ps1` 现编垫片。

### 流程

1. `x4-panfrost.ps1` 用 panfrost + softpipe 编 D3D10 前端，三种架构各出一份 UMD 与 `source.txt`。
2. `build-umdfwd.ps1` 核两份真 UMD 的架构与导出名，生成两个视图的 `.def` 与版本资源，同一份垫片源码编 ARM64 与 ARM64EC 两份，链成 ARM64X。
3. 在电脑上演练 x64 一侧：用标志 0 装垫片、调一个已知安全的导出，核对同目录实体已装载；再把实体移走运行负例。
4. `-OutDir` 给定时把垫片与两份真 UMD 改成包内固定名拷进去。

### 为什么是三件加一个转发

- x64 模拟进程装不进纯 ARM64 映像，运行时报 193。垫片是 ARM64X：原生视图转 ARM64 UMD，x64 视图转 x64 UMD。
- 转发目标由加载器在取函数时按垫片的搜索路径找，因此三件必须同目录。
- 32 位进程不经转发，INF 把 `UserModeDriverNameWow` 直接指向 x86 UMD。
- 垫片每次现编，版本号取 ARM64 UMD 的 `FileVersion`，避免与两份真 UMD 串版。

## INS-PKG-BUILD-IDD 虚拟显示器驱动整包

### 触发条件

主流程第 6c 段，未给 `-NoIdd` 时运行 `idd/build.ps1`，用 `-CertSubject` 传入整包的证书主题。

### 流程

1. 用同一版本号编 `rk3588idd`，盖 `DriverVer`，运行 `infverif`，签名并生成 `.cat`。
2. 整包带 `install-idd.ps1`、`uninstall-idd.ps1`、`ccd-topo.ps1`、测试证书与自己的 `SHA256SUMS`。
3. 主流程把整包原样拷进 `idd\`，并从 `idd\build.ps1` 的 `output:` 行取来源目录。

### 顺序约束

- 整包自带 `SHA256SUMS`，`install-idd.ps1` 在板上按它核对；根清单不列它。
- `-NoIdd` 时 `build-info.txt` 的 `idd` 行写 `not included (-NoIdd given)`，装包入口不装虚拟显示器。

## INS-PKG-BUILD-PROBE 板上程序与测试程序的现编

### 触发条件

主流程第 6 段运行 `tools/build-kmtprobe.ps1` 与 `tools/build-kmtsmoke.ps1`；第 6 段另运行 `mesa/tests/d3d11probe/build-x86.ps1`；ARM64 测试程序由开发者先运行 `mesa/tests/build-tests.ps1`。

### 流程

- 两个内核探针每次现编（ARM64 与 x64），失败即停；ARM64 版进包根。
- x86 版 `d3d11probe.exe` 现编进 `probe-x86\`，文件名不改：D3D 用户态驱动内置的放行只认这个名字。
- ARM64 版 `d3d11probe.exe` 从 `mesa/tests/out/arm64/` 取，放包根：判据文件按驱动目录取 `{probe}\d3d11probe.exe`，驱动目录里装的正是包根这一份。
- `fl11probe.exe` 与 `d3d9probe.exe` 三架构从 `mesa/tests/out/<架构>/` 取；ARM64 放包根，x64 与 x86 放 `probe-x64\` 与 `probe-x86\`。
- 截屏探针 `capprobe.exe` 取 ARM64 与 x64 两份，ARM64 放包根、x64 放 `probe-x64\`，与同在包根的截屏判据脚本 `capture-check.ps1` 按 `-ProbeDir` 缺省（脚本所在目录）的布局对上。`build-info.txt` 另记 `probe cap` 一行哈希。
- 视频探针供包根的硬件视频回归脚本 `vid-regress.ps1` 使用：`vdecprobe.exe` 三架构，放法同上；`vencprobe.exe` 只取 ARM64，放包根。`build-info.txt` 另记 `probe vdec`、`probe venc` 两行哈希。
- 以上探针、板上脚本与测试程序缺任何一件时，生成驱动包停在 `FAILED: board scripts not packaged (missing): ...`，不生成缺件的包。原因：缺件的包装上板后，要到用它的判据才报找不到。

### 顺序约束

- 现编的探针总与当次源码一致，不会混进旧接口的探针。
- 测试程序由 mesa 的脚本先编好；`tools/build.ps1` 只取件并核机器类型。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 一个脚本串完自测、编译、签名、组包 | 版本、证书、清单一次生成，件与件之间不会串版 | 逐件手工拷进目录 | 维护者决定 |
| 两变体用同一条 MSBuild 命令，靠 `/p:` 属性区分 | 源码只有一份，两个变体不会漂移 | 每个变体一个工程 | 维护者决定 |
| 各 INF 的核对模式放在一张表里（`Get-InfVerifMode`） | 模式与理由在一处，日志第一行写出为什么用这个模式；表外的名字直接报错，新加的 INF 不会悄悄按缺省要求核对 | 每个调用点各写一次参数；表外的名字按缺省要求核对 | `infverif /?` 的模式列表（`/h`、`/w`、`/u`、`/k`） |
| 本项目的 INF 用 `/w`，社区驱动的 INF 用缺省要求 | 本项目的 INF 已把文件装进 `13`、注册表只写 `HKR`，`/w` 能查出以后写错的目标目录与注册表根；社区驱动的 `.sys` 装进 `DIRID 12`，`/w` 报 1322，而它们的 INF 归上游 | 全部用 `/w`（社区驱动的包生成失败）；全部用缺省要求（本项目 INF 的隔离问题查不出） | 本机实测，`infverif` 10.0.26100.6584：`pl330dma.inf` 与 `rk3xi2c.inf` 第 52 行的 `ERROR(1322)`，退出码 1627 |
| 包里自带 `SHA256SUMS`，装前核对 | 缺件、串版在装之前就能发现 | 只按文件名判断 | 维护者决定 |
| 转发 DLL 每次现编 | 版本号跟随真 UMD，不需另维护一份二进制 | 预编一份转发 DLL 放进仓库 | 维护者决定 |
| 三份 UMD 不在组包脚本里编 | mesa 树编译时间长，且要与 mesa 包出自同一源码树 | 组包时同时编 mesa | 维护者决定 |
| 探针与工具现编进包 | 包里的二进制总与当次源码一致，不会混进旧接口的探针 | 只检查 `out\` 里有没有旧的 exe | 维护者决定 |
| 包内 `.sh` 只核对换行，生成驱动包时不转换 | 转换会把工作区与仓库不一致这件事掩盖过去，下一份包又带上 CRLF | 拷贝时把 CRLF 改成 LF | `tools/build.ps1` 的核对 |
| 驱动包分 `dev`、`release` 两档，`dev` 缺省不带三个部分 | 日常上板不必每次构建 OpenCL、Linux 来宾的载荷与只计算变体；发布仍用包含全部部分的 `release` 档 | 每包都包含全部部分 | `tools/build.ps1` 的 `-Profile` 说明 |
| 档位规则只写在 `tools\build.ps1` 的档位表，`-ListParts`、`-TablesJson` 只读地打印 | 规则只有一份，脚本与文档不会对同一档位得出不同的部分 | 每个脚本各写一份规则 | `tools/build.ps1` 的 `$ProfileParts` |
| 不含 OpenCL 的包在 INF 里删除两个 OpenCL 注册值 | 覆盖安装保留旧包写下的 `AddReg` 值，只去掉 `AddReg` 行时旧值仍指向旧包目录 | 只去掉 `AddReg` 行 | INF 里 `[Hmft_Device_DelReg]` 的同一做法 |
