# 常驻安装的设计

本文件写 `install-resident.ps1` 依次做哪几件事、每件按什么判断跳过、失败后停了哪些组件没动。参数与日志行见 [reference.md](reference.md)。

## 概述

入口脚本按组件分步执行，每步都能单独跳过或失败。它不自己重启开发板：子脚本与 pnputil 报的 3010 汇总成退出码 3010。三个微模块各管一段：步骤编排串起各步（八步之外，6b/6c/6d/6e/6f 五个小步按包里带了才装：虚拟显示器、采集驱动、输入音频驱动、补丁版 pl330dma 与补丁版 rk3xi2c），同包判定与旧显示路径对象判设备是否已是本包、按内容标识与实装状态判断各组件装不装，并停用旧显示设备，重启判定决定设备与系统要不要重启。

## INS-SET-RES-STEPS 步骤编排

### 触发条件

在包目录里运行 `install-resident.ps1`，或给 `-PackageDir` 指包。`-DryRun` 只打印计划。

### 流程

| 步 | 做什么 | 跳过或停下的条件 |
|---|---|---|
| 1 | 核包：先拒绝不完整的包目录，即带 `PARTIAL-SYNC.txt` 或缺 `SHA256SUMS` 的目录（只同步了部分文件的包目录带 `PARTIAL-SYNC.txt`），以及子目录缺自己的 `SHA256SUMS` 的目录（包带 `idd\` 时查 `idd\SHA256SUMS`；包带 `vulkan\install-vulkan.ps1` 且没给 `-NoVulkan` 时查 `vulkan\SHA256SUMS`）；再查必需文件，运行 `install-gpu.ps1 -VerifyOnly -Variant wddm -DriverOnly` 核整包 `SHA256SUMS`，读 wddm INF 的 `DriverVer` | 目录不完整时即停，不调用 `install-gpu.ps1`：带 `PARTIAL-SYNC.txt` 时错误行写出该文件的第一个非空行，缺 `SHA256SUMS` 时写明没有该文件，子目录缺清单时写出缺哪一份与按它核包的安装脚本，三种情况都提示先把整个包目录补全。必需文件缺一件或核包退出码非 0 即停。系统不改 |
| 1b | 日志目录与内核日志开关：`<GpuRoot>\logs` 只给 SYSTEM 与 Administrators（`Set-GpuLogDirAcl`，表的内容见[内核日志 › 日志文件](../../../kmd/diagnostics/kernel-log/reference.md)），服务键 `Parameters\LiveLog` 写 `REG_DWORD` 1；两件都在第 3 步装驱动之前做。`-DryRun` 只读列出会跳过的文件 | 目录有一级是重解析点、目录本身设不上、读回不符、`LiveLog` 写不进时即停。已有日志文件里读不出访问控制的已损坏文件（`ERROR_FILE_CORRUPT` 1392、`ERROR_DISK_CORRUPT` 1393）每个写一行 `WARN: log directory ACL: skipped the unreadable log file <路径>: win32 <码> <名字> (<原文>); it keeps its old ACL` 后跳过，安装照常进行；别的文件错误即停。驱动库是没有这两个函数的旧包时只写 `not done: ...` |
| 2 | 现状：只读两个开关、GPU 设备、`rk3588disp` 服务与 `ACPI\RKCP3006\1`、所有 `RK3588IDD` 节点、`ACPITABL.DAT` 是否与包同字节 | 只读 |
| 3 | 装 GPU 内核驱动：`install-gpu.ps1 -Variant wddm -DriverOnly -NoRollback -NoRestart`；装成后先停旧显示设备，再写 `GpuDisplay` = 1、`DisableAutoAcpiPostDeivce` = 0；按设备版本与驱动日志的 `start device: OK` 条数决定要不要再 `pnputil /restart-device`；不论重不重启，都核设备的 `Status`、`Class`、问题码与版本 | 没给 `-Force`，且设备已是本包（D3D 用户态驱动与 OpenCL 注册正确，实装状态记着本包版本的 `kmd` 已装完），或内容标识与实装状态的记录相同；驱动装失败时旧显示设备不动 |
| 4 | 换 ACPI 表：`System32\ACPITABL.DAT` 与包里的不同，且第 3 步已核对驱动在本包上时，调 `install-gpu.ps1 -SsdtOnly -SsdtReplace` | 表相同不动；驱动未核对通过时不换，要求重启后再运行一次；系统没有表只报告 |
| 5 | 核 D3D 用户态驱动注册与拒绝名单；拒绝名单与包不同就用 `resident-recover.ps1 -Mode umd-on` 写回 | 无；注册不对且没有待重启时失败 |
| 6 | 第 3 步已停过时只报告；同包跳过（第 3 步未运行）时停用旧显示路径留下的对象 | 已停用的不动；设备不在场（含只剩不在场记录）只报告 |
| 6b | 包带 `idd\` 时调 `install-idd.ps1` 装或升级虚拟显示器驱动：扩展 INF 在 GPU 设备上建组件设备（硬件 ID `SWC\RKCP3005_RK3588IDD`，实例路径 `SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...`），旧根设备装完删掉；等不到组件设备时 `install-idd.ps1` 回 3010、旧根设备保留，结果写 `REBOOT PENDING`；终态由 `-VirtualMonitor` 决定 | 包不带 `idd\` 时只报告；给了 `-VirtualMonitor` 而包不带 `idd\` 时开头就拒；GPU 设备不在或不是 `OK` 时失败 |
| 6c | 包内含 `hdmirx\` 时经过 `Install-ResidentDriverStep` 调用隔离导入的 `Install-DriverPackage` 安装采集驱动（`ACPI\RKCP3008`），在场设备仍用其他包或版本不符时强制绑定，随后核对驱动版本与 INF | 包内不含 `hdmirx\` 时仅报告；设备 `ACPI\RKCP3008\0` 不存在（新表未生效）时驱动包仅进入驱动库，不判失败；驱动安装要求重启且设备尚未完成切换时记为 `REBOOT PENDING` 并继续后续步骤；未要求重启却版本或 INF 不符时报错停止 |
| 6d | 包内含 `hdmirxaud\` 时经过同一函数安装并核对输入音频驱动（`ACPI\RKCP3009`） | 包内不含 `hdmirxaud\` 时仅报告；设备 `ACPI\RKCP3009\0` 不存在时驱动包仅进入驱动库，不判失败；要求重启且尚未完成切换时记为 `REBOOT PENDING`；未要求重启却不符时报错停止 |
| 6e | 包内含 `pl330dma\` 时经过同一函数安装并核对补丁版 `pl330dma`（硬件 ID `ACPI\ARMH0330`，实例 `ACPI\ARMH0330\*`），逐个汇总三个 DMA 设备状态 | 包内不含 `pl330dma\` 时仅报告；正在使用的 DMA 设备要求重启（`3010` 或 `rebootRequired`）且尚未完成绑定切换时记为 `REBOOT PENDING` 并计入重启原因，不判硬失败；未要求重启却有在场实例版本或 INF 不符时报错停止 |
| 6f | 包内含 `rk3xi2c\` 时经过同一函数安装补丁版 `rk3xi2c`（硬件 ID `ACPI\RKCP3001`，实例 `ACPI\RKCP3001\*`）：只做 `pnputil /add-driver /install`，由 Windows 按驱动排名绑定，不强制绑定；随后逐个核对在场 I2C 控制器的版本与 INF，每个实例归为三种结果之一：已装上（版本等于包内版本，INF 是本次发布的包）、保留（版本高于包内版本）、不符（其余） | 包内不含 `rk3xi2c\` 时仅报告；全部在场实例已装上或保留时通过，有保留时汇总行以 `kept` 开头；全部实例都保留时不记重启原因（即使安装助手要求重启），部分实例保留、其余已装上且要求重启时记为 `REBOOT PENDING` 并计入重启原因；要求重启且还有不符的实例时记为 `REBOOT PENDING` 并计入重启原因；未要求重启却有在场实例不符时报错停止 |
| 7 | 把 `install-gpu.ps1`、`install-resident.ps1`、`resident-recover.ps1` 与包根的 `hot-update-check.ps1` 拷到 `<GpuRoot>\tools\` | 源路径不存在或与目标为同一文件时跳过 |
| 8 | 删 `<UmdLogDir>` 下早于 `-UmdLogDays` 天的 `d3d10umd-*.log` | 无；出错只警告 |

- 第 3、6b～6f 步开始前按内容标识与实装状态判断是否安装：内容相同、记录可用且设备正常时不装，汇总写 `skipped` 或 `same`。第 6b 步不装时不运行 `install-idd.ps1`，仍按 `-VirtualMonitor` 停用或启用设备。规则见[按组件判断与实装状态](#按组件判断与实装状态)。
- 第 3 步用 `-NoRestart`：`install-gpu.ps1` 带 `-DriverOnly` 时一律重启设备，而 `add-driver /install` 可能已重启过一次设备。使用 `-NoRestart` 时，它不重启设备，也跳过装后核对，重启与核对由本脚本执行：`pnputil /restart-device ACPI\RKCP3005\0`，等待设备恢复为 `OK`，再核对类 `Display`、版本等于包、问题码 0。
- 第 3 步装成后才动旧显示设备：从旧显示路径升级的开发板上 `rk3588disp` 还在管第一个口，先停掉它再让新驱动接管。装成后先停设备、再写两个开关、最后才决定要不要重启 GPU 设备；旧显示设备停不住时不重启 GPU 设备，只以 3010 结束，下次开机时 `Start` = 4 与 `GpuDisplay` = 1 一起生效。
- `install-gpu.ps1` 的 wddm 分支按 `Parameters\GpuDisplay` 判 `DisableAutoAcpiPostDeivce` 的目标值：显示配置（缺省）要 0，render-only 才要 1。第 3 步在它返回后写回 0（清掉旧版本脚本或中断留下的 1）；`catch` 里再写一次，第二次只打 `is already 0 (nothing to write back)`。
- 第 4 步只在 GPU 驱动已在本包上核对通过后换表：旧驱动遇到新表的六块显示内存资源会启动失败；新驱动在旧表上正常工作。第 3 步返回 3010、或旧显示设备停不住而没有重启设备时，这次不换表，要求先重启再运行一次。
- 第 4 步换表成功后以 3010 结束：表在开机时生效。表相同时 `acpi` 行写 `same`，不因表多要一次重启。
- 第 2 步、第 3 步与第 6 步的"已停用"判断读 `Get-PnpDevice` 的 `ConfigManagerErrorCode`，不读 `DEVPKEY_Device_ProblemCode`：虚拟显示器停用又未连接时后者为空，只看它会当成启用。
- 汇总固定十一行，顺序是 `kmd`、`acpi`、`umd`、`displays`、`vmon`、`hdmirx`、`hdmirxaud`、`pl330dma`、`rk3xi2c`、`hotupdate`、`umd-logs`；没走到的写 `not reached`（`Write-Results`）。
- 汇总行不写 `upgraded` 一词。板上取输出时会过滤含该词的行，写了会丢行。
- 版本读取：GPU 内核驱动读取 `<包>\wddm\rk3588gpu.inf` 的 `DriverVer`；第 6c、6d、6e、6f 四步各自读取本步 INF（`hdmirx\rk3588hdmirx.inf`、`hdmirxaud\rk3588hdmirxaud.inf`、`pl330dma\pl330dma.inf`、`rk3xi2c\rk3xi2c.inf`）自身的 `DriverVer`，不读取 `build-info.txt` 或包目录名（`Get-InfVersion`）。
- 第 6c、6d、6e、6f 四步的辅助函数加载与工具配套：当包内含任一附属驱动时，脚本在第 3 步调用包内 `install-gpu.ps1` 之前，先经 `Import-GpuDriverLib` 按顺序检查脚本所在目录与包目录中的 `install-gpu.ps1`。加载前用 AST（`Test-GpuDriverLibGuard`）确认文件无语法错误、在主流程前存在点源早退守卫（`if ($MyInvocation.InvocationName -eq '.') { return }`）且守卫前不含带副作用的顶层语句并已定义必需函数；若候选脚本均不含该守卫则直接报错停止，绝不点源执行旧版脚本主体。通过校验后在独立脚本块作用域中点源，仅将守卫前导出的辅助函数写入当前脚本作用域，避免 `install-gpu.ps1` 的参数变量泄漏或遮蔽调用方变量。第 7 步将 `install-gpu.ps1` 与 `install-resident.ps1` 一并复制到 `<GpuRoot>\tools\`，并在第 3 步前预先把辅助函数载入内存，使从 `<GpuRoot>\tools\install-resident.ps1 -PackageDir <旧包>` 回退旧包时，即使旧包第 3 步覆盖磁盘上的工具目录，后续步骤仍安全运行。
- 第 6c、6d、6e、6f 四步的安装、驱动库定位与降级绑定：当系统中无匹配设备，或目标设备已使用同级及更高排名的驱动时，`pnputil /add-driver <inf> /install` 仅将驱动包导入驱动库并返回退出码 `259`（`ERROR_NO_MORE_ITEMS`），不会将低排名驱动强制装到设备上 [参考: ext-src/ms-learn-pnputil/pnputil-command-syntax.md:49-50][参考: ext-src/ms-learn-pnputil/pnputil-return-values.md:13]。四步统一调用 `Install-DriverPackage -PreserveExistingCert`：`Invoke-NativeCapture` 捕获 `pnputil` 的输出文本与退出码（`0`、`3010` 或 `259` 均视为入库完成），`Select-StoreDriverPackage` 优先按输出中解析出的发布名（`Published Name: oemNN.inf`，由 `Resolve-PnpUtilPublishedName` 提取）直接命中本次导入的包；仅当发布名缺失或未命中时才回落到安全 INF 哈希匹配，先校验 `OriginalFileName` 存在并跳过残缺历史条目，存在多个同 INF 哈希包（例如同版本或同日重编仅改动 `.sys` 与 `.cat`）时继续比对同目录 `.cat` 与 `.sys` 哈希，仍有多项时按 `oem` 编号与文件写入时间取最新。定位新包后，直接按目标实例匹配式（支持精确实例与 `ACPI\ARMH0330\*` 通配实例）筛选在场设备；若在场设备的 `DEVPKEY_Device_DriverInfPath` 不等于该 `oemNN.inf` 或 `DEVPKEY_Device_DriverVersion` 不等于本包版本，则调用 `UpdateDriverForPlugAndPlayDevicesW`（传入 `INSTALLFLAG_FORCE | INSTALLFLAG_NONINTERACTIVE`）按硬件 ID 强制绑定 [SDK: um\newdev.h:33-58]。第 6f 步另给 `-RankedOnly`：包定位到驱动库后即返回，不强制绑定，由 Windows 按驱动排名为 `ACPI\RKCP3001` 选择驱动；加载辅助函数时只接受支持该开关的 `install-gpu.ps1`（`Import-GpuDriverLib -RequireRankedOnly`）。安装期间仅向 `LocalMachine\Root` 与 `TrustedPublisher` 临时添加装包前不在存储中的测试证书，返回时在 `finally` 中移除本步加入的副本。
- 第 6c、6d、6e、6f 四步的装后核对：退出码 `259` 不单独作为成败判据，成败由 `Get-ResidentDriverVerdict` 结合驱动安装是否要求重启（`$pkgRes.Reboot`，来自 `pnputil` 返回 `3010` 或强制绑定返回 `rebootRequired`）决定。设备不在场（含 `Present` 为 False 或问题码 45 的不在场记录）时，驱动包留在驱动库中，汇总输出 `installed <版本>, driver store only (device not present)`，判定通过；安装步骤要求重启时照安装助手的答复记重启原因，因为没有设备可核对。设备在场时逐个比对 `DEVPKEY_Device_DriverVersion` 与 `DEVPKEY_Device_DriverInfPath`：全部一致时判定通过（若安装步骤要求了重启，仍保留重启原因并在末尾以 `3010` 退出）；存在尚未切换的在场设备且安装步骤要求了重启（例如 `pl330dma` 正被音频驱动占用）时，判定为 `REBOOT PENDING` 并写出当前与目标版本、INF、设备状态与问题码，不中断第 7、8 步并在末尾以 `3010` 退出；存在版本或 INF 不符且未要求重启（例如静默 `259` 未能完成降级）时报错停止，输出设备实例 ID、两侧版本、两侧 INF 与设备状态和问题码。重启原因只在核对得出待重启的切换时记录，写在判定之后：核对通过的步骤不会因为安装助手返回过 `3010` 就要求重启。
- 第 6f 步只按排名安装，装后核对另认一种通过（`Get-ResidentDriverVerdict -RankedOnly`，只有这一步打开）：在场实例用的版本高于包内版本时照实保留，不算不符。原因：设备上已有排名更高的驱动时，`pnputil /add-driver /install` 只把包内的驱动导入驱动库并回 `259`，不把它装到设备上；装比板上旧的包（如对照包）时每个控制器都是这样。版本四段逐段以数值比较（`Compare-DriverVersion`；`30.0.1123.729` 低于 `30.0.1123.1741`，按字符串比较会得到相反的结果）。版本串先验证两侧全部四段再比较：不是四段非负整数（空串、读不到、段数不同、含字母或符号、超出 64 位）时不比较，按不符处理；前一段已分出大小时，后一段的坏字同样使整串不可信（`31.0.x.0` 对 `30.0.1123.1741` 判不了大小）。
  - 有保留的实例时汇总行写 `kept <设备的实际版本> (newer than the package <包内版本>, ranked install), N of M device(s) OK`，台数与括号里的状态异常实例与"已装上"时相同；几个不同的版本都保留时都写出来，只有一部分实例被保留时在版本后加 `on <台数> device(s)`。全部在场实例都保留时，这一步没有要重启才完成的切换：即使安装助手返回 `3010` 也不记重启原因，这一行不带 `REBOOT PENDING`，脚本可以以 `0` 退出。
  - 只有一部分实例被保留、其余已在本步换到包内版本且安装助手要求重启时，那些切换等重启完成：记一条重启原因，汇总行在状态台数前写 `REBOOT PENDING (<仍在包内版本上的台数> of <在场台数> device(s) on the package <包内版本> (INF <包在驱动库里的 INF>) take effect after the board reboots)`，读者从这一行就能看出重启原因，不必与 `hotupdate` 行对照。
  - 这一步的输出行写出设备实际用的版本与 INF、包内版本与包在驱动库里的 INF；只有一部分实例被保留时另写出仍在包内版本上的台数。
  - 版本等于包内版本而 INF 不是本次发布的包、版本低于包内版本（例如仍是社区版 `1.0.0.0`）、版本串比较不了时，仍按上一条判。
  - 版本不低于包内版本的实例用的不会是社区版，前提是社区版的版本号低于补丁版：开发板实测社区版是 `1.0.0.0`，补丁版的 INF 按包的版本盖章。
  - `pnputil` 自己回 `3010` 时仍照第 6c、6d、6e 步的做法把重启原因记进 `hotupdate` 行，与核对的结果无关。

### 并发与加锁

- 单进程脚本。两个入口不会同时修改设备：运行时持有系统命名互斥体，见[按组件判断与实装状态](#按组件判断与实装状态)。

## INS-SET-RES-SKIP 同包判定与旧显示路径对象

### 同包判定与件式

#### 触发条件

第 3 步开始前与第 5 步核对 D3D 用户态驱动注册时各判一次。

#### 流程

`Get-Current` 按五个条件判同一个设备，全中才算同包：

| 条件 | 取法 |
|---|---|
| 设备在场 | `Get-PnpDevice -PresentOnly` 按实例 ID 找 |
| 状态 `OK`、类为 `Display` | 设备的 `Status` 与 `Class` |
| 版本等于包版本 | `DEVPKEY_Device_DriverVersion` 比 INF 的 `DriverVer` |
| 驱动库里的关键文件与包同哈希 | 由设备的 `DriverInfPath` 找到 `FileRepository` 目录，逐个比 `Get-FileHash`（`Test-SameFiles`） |
| D3D 用户态驱动注册正确 | 软件键 `UserModeDriverName` 按 3 项核对，都指向本包目录；包带 `rk3588gpu_umd12.dll` 时按 4 项核对，第 4 项是同目录的 `rk3588gpu_umd12.dll`。`UserModeDriverNameWow` 同样按 3 项核对，包带 `rk3588gpu_umd12_x86.dll` 时按 4 项核对，第 4 项是同目录的它（`Test-UmdReg` 调 `Get-UmdRegVerdict`） |

- 比哈希的文件是 `rk3588gpu.inf`、`rk3588gpu.sys` 与本包的全部 D3D 用户态驱动件。
- 非管理员时读不到驱动库，判定一律为不同包，日志按 `would` 打印计划；管理员运行 `-DryRun` 时仍然判同包。
- `-Force`（别名 `-ForceAll`）关掉第 3 步的跳过与全部按内容标识的跳过；第 6 步的设备停用没有跳过，每次都判一遍。
- 确认新包在用后删同名的旧 INF 包（`Remove-OldPackages`）：覆盖升级每次都新增一个 oem 包，不删会越积越多；回退靠磁盘上的旧包目录。

件式由包内 `wddm\` 的文件决定，脚本不读配置（`$UmdFiles`、`$UmdWowName`）：

| 件式 | 怎么识别 | 要核的文件 | `UserModeDriverNameWow` 指向 |
|---|---|---|---|
| 单件式 | 没有伴随件 | `rk3588gpu_umd.dll` | `rk3588gpu_umd.dll` |
| 三件式 | 有 `arm64` 或 `x64` 之一 | 加 `rk3588gpu_umd_arm64.dll`、`rk3588gpu_umd_x64.dll` | `rk3588gpu_umd.dll` |
| 四件式 | 另有 `x86` | 再加 `rk3588gpu_umd_x86.dll` | `rk3588gpu_umd_x86.dll` |

- 两个注册值用同一规则：3 项都指向本包在 `FileRepository` 的目录里同一个文件——`UserModeDriverName` 是 `rk3588gpu_umd.dll`，`UserModeDriverNameWow` 是上一表的件式决定的文件。包另带 D3D12 的第 4 个文件时要四项，前 3 项不变、第 4 项是同目录的那个文件：`UserModeDriverName` 的是 `rk3588gpu_umd12.dll`（D3D12 垫片），`UserModeDriverNameWow` 的是 `rk3588gpu_umd12_x86.dll`（D3D12 的 x86 实体，32 位进程直接装载）。带与不带按包的 `wddm\` 有没有那个文件判，不看注册值；文件与装载见[构建与装载](../../../d3d12/loading/build-load/README.md)。两项的项数或任一项的取值不对都判注册不正确，日志写出实际值与期望值（`Get-UmdRegVerdict`，`install-gpu.ps1` 的装后核对用同一函数）；件式要求的文件也要在那个目录里。
- 拒绝名单文件 `rk_umd_deny.txt` 与包不同时，脚本用 `resident-recover.ps1 -Mode umd-on -PackageDir <包>` 写回。同包重装不会替换驱动库里已有的那一份。
- 三件式与四件式另查一件事：`dwm`、`WUDFHost` 里有没有本包目录的 `rk3588gpu_umd_arm64.dll`（`Get-StaleUmdNote`）。本包目录的实体已在时不打警告，`umd` 行说明旧件钉在进程里到进程结束；只有别的目录的实体时打警告，不改退出码。

#### 并发与加锁

- 只读设备与注册表，不改状态。

### 按组件判断与实装状态

#### 触发条件

第 3 步（GPU 内核驱动）、第 6b 步（虚拟显示器）与第 6c～6f 步（附属驱动）开始前各判一次。第 4 步的 ACPI 表不按内容标识判断，仍按文件哈希比较。

#### 依据

- 驱动包 `build-info.txt` 的组件行给每个组件一个内容标识，算法见[构建的参数与判读](../../package/build/reference.md#组件行)。每包的版本号都不同，版本号不能说明组件的内容是否改变。
- 比较的依据是实装状态 `<GpuRoot>\installed-state.json` 里该组件的记录，即该组件最近一次装完或判定不装时所用包的标识。文件结构见 [reference.md](reference.md#实装状态文件)。
- 设备在用版本的包目录 `<本包的上一级目录>\<设备的驱动版本>\` 仍在时，其中 `build-info.txt` 的标识另须与记录相同。两者不同时照装：其中一份不可信又分不出是哪一份，多装一次只多用时间，漏装会把旧驱动留在设备上。包目录已被回收时仅按记录判断。

#### 判定

一个组件在下列条件全部满足时不装：

| 条件 | 说明 |
|---|---|
| 没给 `-Force` | `-ForceAll` 是同一个开关 |
| 记录可用 | 状态为 `installed`、`same` 或 `skipped`；标识可以比较；`installed_version` 等于设备在用的驱动版本 |
| 本包的标识可以比较，且与记录相同 | 可以比较的标识是 16 位小写十六进制。`dirty`、`unknown`、`not-in-package` 与本包缺这一行都不能比较 |
| 设备正常 | 在场实例的问题码为 0 或 22，版本一致。GPU 设备另要类为 `Display`、状态 `OK`、问题码 0，D3D 用户态驱动注册正确，OpenCL 注册与本包相符 |
| 包目录在场时与记录一致 | 见上一节 |
| 只按排名安装的组件，依据只有记录时本包 INF 的版本不高于设备在用的版本 | 目前只有 `rk3xi2c`。包目录在场并与记录一致时不看这一条。见表后的说明 |

- 记录的状态为 `installing` 时照装：上一次运行开始装它而没有记下结束，例如中途蓝屏或被中断。
- 记录的 `installed_version` 与设备在用的版本不同时照装：驱动经别的途径换过（`install-gpu.ps1`、手工运行 `pnputil`），记录已过时。
- 只按排名安装的组件（`rk3xi2c`）按内容判相同之后另调用 `Get-RankedKeepVerdict`。设备在用版本的包目录不在、依据只有记录时，本包 INF 的版本高于设备在用的版本照装，两个版本比较不了时同样照装；包目录在场且其中的标识与记录相同时，按内容判，本包版本更高也不装。原因如下：
  - 按排名安装时，包内版本更高就会把设备换到包内驱动上，不装则设备留在旧版本。
  - 只有记录时，内容标识说明不了设备上那一份驱动。设备保留了更高的版本时，记录里的版本是设备的，标识却是当时所装包的（见下文"写入实装状态"）。设备上那一份的内容只有该版本的包目录能说明；包目录不在时（已被回收，或那个版本由手工运行 `pnputil` 装上）无从核对，因此按版本判断。
  - 包目录在场时，其中的标识说明的就是设备在用的那一版驱动，内容相同即不装，不再按版本判断：`tools/build.ps1` 按包版本给 INF 盖章（`<DdiLevel>.0.<MMdd>.<HHmm>`），每个新包的 INF 版本都高于设备在用的版本，按版本判断会让内容未变的 `rk3xi2c` 在每次升级时都重装，8 个 I2C 控制器每次都换一遍驱动。正常升级时，回收脚本保护实装状态记录的版本的包目录，设备在用版本的包目录仍在开发板上。
  - 本包版本不高于设备在用的版本时，照装也不会替换设备上的驱动（开发板实测：装比板上旧的包时，I2C 控制器留在板上更高的版本），不装与照装对设备的结果相同，因此仍按上表判断。
  - 不装的一行在设备状态之后写出两个版本。本包版本更低时写 `ranked install: the package driver <本包版本> is older than <设备的版本> on the devices, which installing does not replace`，版本相同时写 `... is the version on the devices`，包目录在场与否写法相同；包目录核对过标识、本包版本更高时写 `ranked install: the package driver <本包版本> is newer than <设备的版本> on the devices; the content id matches package <设备的版本> on the device, so the devices keep their driver`。
  - `-CompareWith` 预演不读设备，也不读开发板上的包目录。给 `build-info.txt` 时，依据是那份参照包自己的组件表，相当于包目录在场，按内容判。给 `.json` 时依据只有记录，本包 INF 的版本与记录的 `installed_version` 比较，更高时预演为照装；开发板上该版本的包目录在场时，真装按内容判，结果可能是 `same`。
- 不装时，依据的版本等于本包版本写 `skipped`；不等于时写 `same`，设备沿用旧版本。沿用的组件在装后核对中按内容相同判通过，不按版本号判失败。
- 判定由 `Get-ComponentDecision` 调用 `Resolve-ComponentBasis` 与 `Get-ComponentSameVerdict` 完成，只按排名安装的组件另调用 `Get-RankedKeepVerdict`；`Resolve-ComponentBasis` 的 `ConfirmedBy` 写明标识是否经包目录或参照包的组件表核对过，为空即依据只有记录。不装或照装的原因写在步骤里的 `content <组件>: ...` 一行。

GPU 内核驱动另核两项：

- 细分组件行：`umd-d3d`、`umd-d3d12`、`umd-vk-gl`、`umd-cl`、`hmft`、`mjmft` 的文件由 GPU 内核驱动的 INF 一并装进驱动库。本包、记录与在场的包目录中出现的每一行都要判相同，任一行不同（含本包缺这一行）时 GPU 内核驱动照装。
- 细分行在本包、记录与在场的包目录里都写 `not-in-package` 时算相同，例如几处都不含 OpenCL：不含 OpenCL 的包之间不必每次重装 GPU 内核驱动。只一处写 `not-in-package`，或包目录缺这一行时照装，由本包的 INF 写入或删去对应的注册值。
- OpenCL 注册：GPU 内核驱动不装时，GPU 软件键的注册值保持上一次真正运行的 INF 写下的样子。因此，不装之前核对 `OpenCLDriverName`、`OpenCLDriverNameWow` 与本包相符（`Get-OpenClRegVerdict`）：
  - 本包的 `umd-cl` 为 `not-in-package` 时，两个值都不存在。
  - 本包含 OpenCL 时，两个值都指向设备在用的驱动库目录里存在的文件。
  - 不符时照装，由本包的 INF 写入或删去这两个值。本包缺 `umd-cl` 行或标识不能比较时不判这一项，细分行的比较已使 GPU 内核驱动照装。

"同一个包已在运行"：第 3 步按 `Get-Current` 的五个条件整步跳过之前，另要两项（`Get-KmdRunSkip`）：

- OpenCL 注册与本包相符。
- 实装状态记着本包版本的 `kmd` 已装完（`installed` 或 `skipped`）。原因：装到一半蓝屏时，设备可能已换上新驱动，版本与驱动库文件相同不说明 `install-gpu.ps1` 的其余步骤已经完成。

不满足时写一行 `the device runs this package, not skipped: <原因>`，再按组件判断。

#### 写入实装状态

- 每个组件开始安装之前记为 `installing`，装完并核对通过后记为 `installed`，不装的记为 `same` 或 `skipped`。每记一次就写一次文件。
- 记 `installing` 时保留上一条记录的 `installed_version`：旧驱动可能仍在设备上，回收旧包时要保护它。
- `kmd` 连同本包的细分行一起记；记录里本包没有的细分行删去。原因：那是旧包留下的行，留着会让以后每次都因"本包缺这一行"重装 GPU 内核驱动。
- 附属驱动记设备实际在用的版本（`Get-RecordVersion`）。设备换上本包时即包内 INF 的版本；只按排名安装的 `rk3xi2c` 在全部在场实例都保留了同一个更高的版本时，记这个更高的版本。原因：记包内版本时，下次运行记录的版本与设备在用的版本不同，每次都判记录过时而重装。下次运行时记录与设备相符，内容标识照常与记录、与该版本的包目录比较，相同时判 `same`。这时记录里的标识仍是本包的，不是设备上那一份驱动的：该版本的包目录在场时标识另与包目录比较，不同就照装；包目录不在时只能按记录，因此本包 INF 版本更高的下一个包一律照装，见上文"判定"。装完待重启、设备仍报旧版本时记包内版本：重启后设备在用的就是它。
- `acpi` 也记下结果，只供查阅：ACPI 表按文件哈希判断，表没有驱动版本，不写 `installed_version`。
- 运行开始时 `run.state` 记 `in-progress`，结束时记 `ok`、`reboot-pending` 或 `failed`。失败的组件的记录停在 `installing`，再运行时照装。
- 原子写：先写同目录的 `installed-state.json.tmp` 并刷到磁盘，再改名替换原文件（`Save-InstalledState`）。因此，装包中途蓝屏时文件是完整的旧一份或新一份，不会只写了一半。
- 文件读不出（不是 JSON，或不是带 `components` 的 schema 1）时，本次按没有记录处理，各组件照装；写新记录之前把旧文件改名为 `installed-state.json.bad-<时间>` 留作排查。
- 写不下来时只警告、不中断安装，下次运行对没有记录的组件照装。
- `-DryRun` 只读不写。

#### 第一次运行与中断后续装

- 开发板上没有 `installed-state.json` 时，没有一个组件能证明已装好。因此，除 ACPI 表外的各组件都安装，包括虚拟显示器。首次运行与蓝屏风险说明见 [README.md](README.md)。
- 中途蓝屏或中断后，用同一个包再运行：记为装完的组件判 `skipped` 或 `same`，记为 `installing` 的组件与尚未开始的组件重新安装（见 [README.md](README.md)）。

#### 并发与加锁

- 同一时间只允许一个运行修改设备与实装状态：两次运行交错写 `installed-state.json` 会记错哪些组件装完了。
- 运行时持有系统命名互斥体 `Global\rock5t-install-resident`，在各出口显式释放。另一个运行已持有它时，本次写一行 `ERROR: another install-resident.ps1 is running ...`，不做任何修改，以退出码 1 结束。
- 用互斥体而不用锁文件：进程以任何方式结束（含蓝屏、被结束）时由系统释放，不留需要手工清除的锁。上一个持有者未释放就结束时，本次取得互斥体并写一行 `note: the previous holder of Global\rock5t-install-resident ended without releasing it (interrupted run)`。
- `-DryRun` 不修改任何东西，不取互斥体。

### 旧显示路径对象

#### 触发条件

第 2 步只读报告，第 3 步装成后、第 6 步同包跳过时停用。

#### 流程

| 对象 | 判为不存在 | 判为已停用 | 不满足时 |
|---|---|---|---|
| `ACPI\RKCP3006\1` | 没有记录，或 `Present` 为 False，或问题码 45 | 问题码 22，或 32 且 `rk3588disp` 的 `Start` = 4 | `pnputil /disable-device`；停不掉就把服务的 `Start` 写成 4 |
| `ROOT\DEVGEN\RK3588IDD`、`SWD\DEVGEN\RK3588IDD`、`SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...` | `Present` 为 False 或问题码 45 | 问题码 22 | `pnputil /disable-device` |

- 新 ACPI 表没有 `DSP0`，`ACPI\RKCP3006\1` 不在场；服务或设备都没有时第 6 步只报告，不动系统。
- 新表上 PnP 可能还留着 `ACPI\RKCP3006\1` 的不在场记录：`Present` 为 False，`Status` 为 `Unknown`，问题码 45。脚本按不存在处理，不调 `pnputil`，第 6 步打 `absent (not-present PnP record: ...), nothing to disable`，汇总写 `ACPI\RKCP3006\1 absent`（`Get-DisplayDeviceState`）。
- 已停用的设备不再调 `pnputil`，也不改服务的 `Start`：对停用又未连接的设备再停一次会返回 `exit 1167`，还会把 HDMI 显示设备从 32 改成 22。
- 包带 `idd\` 时 `Stop-OldDisplays -SkipIdd` 跳过 `RK3588IDD`，交给第 6b 步。
- 失败时 `catch` 只在已经动过旧显示设备后再停一次：驱动装失败时旧路径原样保留。这一步只记 `WARNING`，不改退出码。

#### 并发与加锁

- 调 `pnputil` 时设备可能正被系统重建；脚本按返回码与问题码判断，不重试。

## INS-SET-RES-PLAN 重启判定

### 触发条件

第 3 步在 `install-gpu.ps1` 返回后判一次；换表、拒绝名单写回、虚拟显示器安装各把 3010 记进原因表。

### 流程

1. 装包前用 `Get-KernelStartOkMark` 把内核日志的长度与 NTFS File ID 写成一行标记（`klog mark`）。
2. `add-driver /install` 之后按 File ID 定位标记文件，数该位置以后的 `start device: OK` 行（`Get-StartOkReadPlan`、`Get-StartOkFileCount`、`Get-KernelStartOkCount`）。
3. `Get-HotUpdatePlan` 按九个入参给两个结论：设备要不要重启、系统要不要重启。

| 情形 | 动作 | 结果行 |
|---|---|---|
| 版本已是本包，日志多了一条 `start device: OK` | 不重启设备，核一次 `Status`、`Class`、问题码、版本 | `kmd  installed <版本>, no extra restart` |
| 版本已是本包，日志没有多 | 重启设备并核对（`Restart-GpuDevice`） | `kmd  installed <版本>, device restarted` |
| 版本不是本包 | 重启设备并核对 | `kmd  installed <版本>, device restarted` |
| `Parameters\GpuDisplay` 改过 | 重启设备 | `kmd  installed <版本>, device restarted` |
| `install-gpu.ps1` 回 3010 | 不重启设备 | `kmd  installed <版本>, REBOOT PENDING (install-gpu 3010)` |
| 从只计算变体切回：设备类从 `ComputeAccelerator` 换成 `Display`，`install-gpu.ps1` 核对已绑到本包后回 3010 | 不重启设备，其余各步正常执行 | `kmd  installed <版本>, REBOOT PENDING (device class ComputeAccelerator -> Display)` |
| 旧显示设备还有一台停不住 | 不重启设备 | `kmd  installed <版本>, REBOOT PENDING (the HDMI display device is still enabled)` |

- 日志读不到、File ID 无法对应或已轮转超过一次时条数记 -1，按"没有新行"处理：多启动一次设备比漏启动一次安全。
- 不用文件创建时间定位：NTFS 文件名隧道可能让新文件继承旧文件的创建时间。
- `GpuDisplay` 改过时重启一次设备就生效：重启设备就是卸载再装载驱动，`DriverEntry` 会重读它，不必重启系统。
- `DisableAutoAcpiPostDeivce` 是例外：系统在开机时读它，设备重启不会重读。
- 系统要不要重启的原因按 `Set-Reboot` 的调用顺序用分号连接：`install-gpu` 3010、旧显示设备还有一台停不住、`restart-device` 3010、旧版 install-gpu 在设备启动时仍让 `DisableAutoAcpiPostDeivce` 不是 0、同包跳过且没有设备重启、换了 ACPI 表、`resident-recover` 3010、`install-idd` 3010、附属驱动（`hdmirx`、`hdmirxaud`、`pl330dma`、`rk3xi2c`）安装 3010（`Format-HotUpdateRow`）。
- `Restart-GpuDevice` 调 `pnputil /restart-device ACPI\RKCP3005\0`，等设备回到 `OK`，再核类、版本与问题码。

### 并发与加锁

- 设备重启期间画面黑约 2 s；脚本本身不并发。

## 失败后落在哪一步

任一步抛错，脚本停在原地，打印已做的汇总、恢复提示与 `RESULT: FAILED`，退出码 1。

| 停在哪步 | 已经改了什么 | 没动什么 |
|---|---|---|
| 1 核包 | 无 | 全部 |
| 1b 日志目录与开关 | 目录的表可能已收紧（停在已有文件或读回时）；停在开关时 `LiveLog` 可能未写 | 驱动与其后各步 |
| 2 现状 | 无 | 全部 |
| 3 GPU 驱动 | 内核驱动（`-NoRollback`，不回到留档包）；旧显示设备已停用；两个开关已写成长期 GPU 显示的值；设备可能已重启一次 | 换表、D3D 用户态驱动注册修正、工具拷贝、日志清理 |
| 4 ACPI 表 | 旧表已备份；新表已复制到 `System32\ACPITABL.DAT` 时脚本不走失败分支（以 3010 结束） | D3D 用户态驱动注册修正、工具拷贝、日志清理；表复制失败时系统表保持原样 |
| 5 D3D 用户态驱动 | 同第 3 步；表不同时新表已换上 | 工具拷贝、日志清理 |
| 6 旧显示设备（只在第 3 步跳过时走） | 前面的组件；已停用的设备 | 工具拷贝、日志清理 |

- GPU 驱动失败时脚本明说旧显示设备没动，并把恢复方向写在错误行里。
- 待重启时（前面有 3010）D3D 用户态驱动注册不对不算失败，留给重启后再次运行。
- 第 4 步换表失败时脚本写出子脚本退出码；旧表在 `<GpuRoot>\backup\<时间>\ACPITABL.DAT`，恢复办法见 [troubleshooting.md](troubleshooting.md)。
- `catch` 里装前是 0、1 或没有这个值都写回 0 并刷盘，结果进日志（`Restore-PostSwitch`）。
- 失败时实装状态的 `run.state` 记 `failed`，失败的组件的记录停在 `installing`。用同一个包再运行时，它与尚未开始的组件照装，已记为装完的组件按内容标识判断。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只有一种装法 | 旧路径退役，新包不带 `disp\`；装法越少，板上状态越确定 | 保留 `-Display legacy` 与四种安装形态 | `tools/install-resident.ps1` 常量 `$FallbackVersion` 与 `-Display` 校验 |
| 同 HWID 覆盖升级，不先卸载 | 卸载会连带删设备节点与显示数据库记录，桌面要重建 | 先卸后装 | `[推断]` |
| 按组件判断跳过，不整包判断 | 只换一件时不该重启其余 | 整包比版本 | `Get-Current` 的五个条件 |
| 按内容标识判断，依据是板上的实装状态，设备在用版本的包目录只作交叉核对 | 每包的版本号都不同，版本号说明不了内容；包目录可能已被回收；装到一半中断时，设备上的版本说明不了哪些组件已经装完 | 只与设备在用版本的包目录比较 | `Resolve-ComponentBasis`、`Get-ComponentDecision` |
| 没有可用的记录时照装 | 多装一次只多用时间，漏装会把旧驱动留在设备上 | 按设备上的版本推断已装好 | `Resolve-ComponentBasis` |
| 细分行在各处都写 `not-in-package` 才算相同 | 不含 OpenCL 的包之间不必每次重装 GPU 内核驱动；OpenCL 从有到无时，要由本包的 INF 删去注册值 | 不比较细分行；`not-in-package` 一律照装 | `Get-ComponentDecision` |
| GPU 内核驱动不装之前核对 OpenCL 注册 | 不装时注册值保持旧 INF 写下的样子，可能指向旧包驱动库目录里的 OpenCL DLL | 只核对 D3D 用户态驱动注册 | `Get-OpenClRegVerdict` |
| 实装状态先写临时文件并刷盘，再改名替换 | 装包中途蓝屏时，文件是完整的旧一份或新一份 | 直接覆盖原文件 | `Save-InstalledState` |
| 运行时持有系统命名互斥体，不用锁文件 | 两次运行交错写实装状态会记错；进程以任何方式结束时系统释放互斥体，不留锁 | 锁文件；不加锁 | `Global\rock5t-install-resident` |
| 失败即停 | 后面的组件依赖前面的，接着装会把半成品留在设备上 | 每步失败都继续 | 顶层 `try`/`catch` |
| 内核驱动带 `-NoRollback` | 回退方式是降级到旧包，不是回到留档的 KMDF 包 | 沿用 `install-gpu.ps1` 的缺省回退 | 第 3 步的子脚本调用 |
| 内核驱动带 `-NoRestart`，重启与核对由本脚本执行 | `install-gpu.ps1` 带 `-DriverOnly` 时一律重启设备，不考虑 `add-driver /install` 是否已重启过设备 | 沿用其重启与核对 | `Get-HotUpdatePlan`；`tools/install-gpu.ps1` 的 3d 步 |
| 装完把两个开关写成长期 GPU 显示的值 | `install-gpu.ps1` 在 render-only 配置下会把 `DisableAutoAcpiPostDeivce` 写成 1；旧路径的板上 `GpuDisplay` 可能被删或写成 0 | 留给手工改注册表 | `Set-GpuDisplayOn`、`Restore-PostSwitch` |
| 装完不一律重启设备 | `add-driver /install` 自己会把设备重新启动一次，再 `restart-device` 就是第二次，画面多黑一次 | 每次装完都 `pnputil /restart-device` | `Get-HotUpdatePlan` |
| 要不要重启设备看设备版本与日志里的 `start device: OK` | `DEVPKEY_Device_DriverVersion` 在 `add-driver` 之后就会更新，只看它会漏判；日志那一行只在 `StartDevice` 真的运行过时出现 | 只看设备版本，或一律重启 | `Get-HotUpdatePlan`；驱动在 `StartDevice` 成功时写这一行（`driver/device.c`） |
| `GpuDisplay` 改过时重启设备，不要求重启系统 | 重启设备就是卸载再装载驱动，`DriverEntry` 会重读它 | 报 `REBOOT PENDING` 等重启开发板 | `Get-HotUpdatePlan` |
| 结果行 `hotupdate` 单独写要不要重启系统 | 汇总里 `kmd` 行只管驱动装没装成；要不要重启开发板是读者第一个要看的事 | 让读者从 `kmd` 行的 `REBOOT PENDING` 里自己推 | `Format-HotUpdateRow` |
| 旧显示设备只停用，不卸载、不删除 | 停用就足以让新驱动独占第一个口；这一步只对从旧显示路径升级的开发板起作用，留下的对象不影响新路径 | 卸载旧驱动、删设备 | `Stop-OldDisplays` |
| 换表排在驱动核对之后 | 旧驱动遇到新表的六块显示内存资源会启动失败；新驱动在旧表上正常工作。顺序反了会在下次开机留下"旧驱动 + 新表" | 装包时就换表 | 第 4 步与前一步的先后 |
| 换表复用 `install-gpu.ps1 -SsdtOnly -SsdtReplace` | 备份与复制只留一份代码；缺省的不同表行为仍是备份后拒绝 | 在 `install-resident.ps1` 里另写一份复制逻辑 | `tools/install-gpu.ps1` 的 `-SsdtReplace` |
| 已停用的设备不动 | 对停用又未连接的设备再 `disable-device` 返回 `exit 1167`，还会改变 HDMI 显示设备的问题码 | 每次都停一遍 | 开发板实测：再停一次返回 `exit 1167`，问题码从 32 变成 22 |
| 不在场记录按不存在处理 | 新表删掉节点后 PnP 仍留记录；对它 `disable-device` 返回 `exit 1167`（`The device is not connected`），汇总还会误报 `present` | 只看 `Get-PnpDevice` 有没有返回对象 | 开发板实测：`Present False`、`Unknown`、问题码 45 |
| pnputil 的 3010 原样上报，不自己重启 | 开发板的缺省启动项可能不是 Windows（例如 Armbian），重启进哪个系统由操作者决定 | 脚本内重启开发板 | 顶层结果处理 |
| 拒绝名单不同就写回 | 恢复脚本会把它改成拒掉全部进程 | 报错让人手工恢复 | 第 5 步；`tools/resident-recover.ps1` 的 `-Mode umd-on` |
| 输出行避开 `upgraded` | 板上取输出时按该词过滤，会被整行吞掉 | 保留惯用词 | 顶层输出前缀 |
| 写回时以可写方式打开键 | 只读打开的键上写值返回 `Attempted to perform an unauthorized operation.` | 只在注册表提供程序里 `New-ItemProperty` | `Restore-PostSwitch` |
| 采集、输入音频与补丁版 `pl330dma` 三步经守卫校验与隔离作用域复用 `Install-DriverPackage`，优先按发布名定位驱动库包并区分待重启与硬失败 | 当设备上装有更高排名驱动时，`pnputil /add-driver /install` 仅入库并返回 `259`；仅靠 INF 哈希定位在同版本重编多包并存或历史路径残缺时会选错包或抛异常；忙设备返回 `3010` 或 `rebootRequired` 时旧绑定留到重启，不能误判为硬失败；AST 守卫校验与第 3 步前隔离导入既避免维护双份实现，又防止回退旧包时误执行无守卫旧脚本或污染调用方参数变量 | 在 `install-resident.ps1` 中另写一套强制绑定逻辑，直接无校验点源，仅按 INF 哈希取首条，或把 `3010` 下的未切换设备判为硬失败 | [参考: ext-src/ms-learn-pnputil/pnputil-command-syntax.md:49-50][参考: ext-src/ms-learn-pnputil/pnputil-return-values.md:13]；`tools/install-gpu.ps1` 的 `Resolve-PnpUtilPublishedName`、`Select-StoreDriverPackage`、`Install-DriverPackage`，`tools/install-resident.ps1` 的 `Test-GpuDriverLibGuard`、`Import-GpuDriverLib`、`Install-ResidentDriverStep` 与 `Get-ResidentDriverVerdict` |
| 补丁版 `rk3xi2c` 只按排名安装，装后核对接受设备上更高的版本 | 补丁版的改动与 GPU 驱动的版本无关，较新的补丁版包含较旧的修复；只按排名安装时 Windows 本来就不把排名更低的驱动装到设备上，强制降级要改 8 个 I2C 控制器的绑定，影响面比 `pl330dma` 大 | 装旧包时强制把控制器降到包内的版本；或装后核对一律要求等于包内版本（装旧包必判失败） | [参考: ext-src/ms-learn-pnputil/pnputil-command-syntax.md:49-50][参考: ext-src/ms-learn-pnputil/pnputil-return-values.md:13]；`tools/install-resident.ps1` 的 `Install-ResidentDriverStep -RankedOnly`、`Get-ResidentDriverVerdict`、`Compare-DriverVersion` |
