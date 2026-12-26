# 常驻安装与升级的测试

本文件写单元测试覆盖什么、开发板上怎么验，以及验证记录。运行入口见 [README.md](README.md)。

- 文档号：`INS-SET-RES`。

## 离线校验规则

`install-resident.ps1` 的核心判定函数均按纯函数组织，可结合 `-DryRun` 假包与 AST 提取做离线校验。下表各组在 `tools/test/cases/tools/` 下，由 `tools/test/test-tools.ps1` 按次序点源运行：旧显示设备的三组（停用判断、三种状态、调不调 `pnputil`）、恢复脚本的 `status` 与失败写回在 `05-install-display.ps1`，D3D 用户态驱动的注册值判定在 `07-package-inf.ps1`，其余各组在 `03-install.ps1`。

| 组名 | 覆盖内容 |
|---|---|
| `-DryRun` 与件式识别 | 三件式与四件式假包（只有 `wddm\` + UMD + 拒绝名单文件 + `ACPITABL.DAT`，没有 `disp\` 与 `idd\`）各运行一次。判据：件式识别对、`UserModeDriverNameWow` 指向对、十行汇总都走到、末行 `RESULT: DRYRUN`、退出码 0 |
| `-Display` 取值 | 假包上运行 `-Display legacy -DryRun`。判据：退出码 1，打印 `-Display legacy is not supported`，不改系统 |
| 换表的表头与哈希 | 用新表与旧表输入 `install-gpu.ps1` 的 `Get-AcpiHeader`。判据：两张表都是 `SSDT` / `RKCP` / `RKGPU`、校验和正确；长度与哈希不同 |
| 换表的两种假包 | 系统侧一个放同一份新表、一个放旧表，各运行一次 `-DryRun`。判据：表相同时 `acpi` 行 `same`、不出现 `-SsdtReplace`；表不同时输出换表命令与 `acpi` 行 `would replace (reboot to apply)`。两种都不建备份、不建日志、不改系统表 |
| 换表开关的限制 | `install-gpu.ps1 -SsdtReplace` 不带 `-SsdtOnly`。判据：退出码 1，打印 `-SsdtReplace needs -SsdtOnly` |
| 旧显示设备的停用判断 | 用 AST 从 `install-resident.ps1` 取出 `Get-DisplayOffState`，输入开发板上读到的 `ConfigManagerErrorCode` 与 `rk3588disp` 的 `Start`。判据：22 判停用（含未连接）；32 + `Start` 4 判停用；32 + `Start` 3、0、读不出都判未停用 |
| 旧显示设备的三种状态 | 用 AST 取出 `Get-DisplayDeviceState`，输入开发板上读到的三种状态：不在场（`Present` False、`Unknown`、45）、已停用（32 + `Start` 4；22）、启用（`OK`、0）；45 另按枚举名与真枚举各输入一遍。判据：不在场判 `absent`，文字为 `not-present PnP record: Present False, status Unknown, problem 45 = CM_PROB_PHANTOM`；32 + `Start` 4 与 22 判 `disabled`；0 与 32 + `Start` 3 判 `enabled` |
| 旧显示设备停用时调不调 `pnputil` | 取出 `Set-DisplayOff`、`Stop-OldDisplays`，换上假的 `Get-PnpDevice`、服务读取与 `pnputil`，按上面三种状态各运行一次。判据：不在场不调；已停用不调，原样得到开发板上的 `already disabled` 行；启用时只调一次 `pnputil /disable-device ACPI\RKCP3006\1` |
| D3D 用户态驱动的注册值判定 | 用 AST 取出 `Get-UmdRegVerdict`，输入开发板上实际收到的注册值（带 D3D12 的包升级后软件键收到 4 项：`rk3588gpu_umd.dll` 三项加 `rk3588gpu_umd12.dll` 一项；`UserModeDriverNameWow` 原包上 3 项都是 `rk3588gpu_umd_x86.dll`，同一目录 `rk3588gpu.inf_arm64_d325c012d005614e`）。判据：3 项包配 3 项值、4 项包配 4 项值判对；3 项包配 4 项值、4 项包配 3 项值、第 4 项文件名不对、5 项判错；第 4 项仅大小写不同判对；判错时写出实际值与期望值。`UserModeDriverNameWow` 另按同一规则核对：包带 `rk3588gpu_umd12_x86.dll` 时第 4 项是它，不带时仍 3 项。`install-resident.ps1` 与 `install-gpu.ps1` 里的同一函数各运行同一组用例；`install-resident -DryRun` 的 `would check:` 行在带四件 D3D12 文件时把两个注册值都写成 4 项 |
| 恢复脚本的 `status` | 取出 `resident-recover.ps1` 的 `Get-NotPresentNote`，并核 `Show-Status` 调用它。判据：开发板上的不在场记录得到 `not-present PnP record: ...`，`status` 据此报 `absent (...)`；问题码 32、22、0 的在场设备返回空 |
| 失败写回 | 用 AST 取出 `Restore-PostSwitch`，在 `HKCU` 的临时键上运行。判据：值不存在与 1 都写成 0；已是 0 不重写；测完删掉临时键 |
| 装完要不要再重启设备 | 用 AST 取出 `Get-HotUpdatePlan`、`Get-StartOkCount`、`Format-HotUpdateRow`，输入取开发板上的原文：装前版本、包版本、`add-driver` 后的版本、本脚本重启后的版本、`DisableAutoAcpiPostDeivce` 的装前值与 add-driver 返回时的值，以及两段内核日志窗口。判据：版本不是本包时重启设备；版本是本包且日志没多 `start device: OK` 时仍要重启设备；版本是本包且日志多一条时不重启设备、结果行 `no-reboot (...)`；`GpuDisplay` 改过时重启设备一次；`DisableAutoAcpiPostDeivce` 按 add-driver 返回时的值判（新版 `install-gpu` 在之前核到 0，旧脚本可能仍是 1），换过 ACPI 表、`install-gpu` 回 3010 时结果行 `reboot (...)`，原因按顺序用分号隔开 |
| `-DryRun` 的 hotupdate 行 | 假包上运行一次 `-DryRun`。判据：输出 `hotupdate would judge (the device version and the kernel log decide after the install)`，不写 `not reached` |
| 含 `hdmirx\`、`hdmirxaud\`、`pl330dma\` 假包的 `-DryRun` | 假包同时包含三个附属驱动子目录且各 INF 写入各自的 `DriverVer` 时运行 `-DryRun`。判据：输出列出第 6c、6d、6e 三步的 `Install-DriverPackage` 计划（含设备仍用其他包时调用 `UpdateDriverForPlugAndPlayDevicesW` 强制绑定及装后核对版本与 INF），第 7 步计划包含 `would copy install-gpu.ps1 -> <GpuRoot>\tools\`，三行汇总分别输出本步 INF 自身的版本，末行 `RESULT: DRYRUN`，退出码 0 |
| 点源守卫校验、隔离导入与三步统一静态检查 | 用 AST 从 `install-resident.ps1` 取出 `Test-GpuDriverLibGuard`、`Resolve-GpuDriverLib`、`Import-GpuDriverLib` 并解析整份脚本，输入真实 `install-gpu.ps1`、无守卫旧脚本（含仅在注释中出现守卫的脚本）、守卫前含副作用语句脚本与缺少必需函数的脚本。判据：合法脚本通过校验并在独立作用域导入辅助函数，不泄漏或遮蔽全部参数变量；无守卫或异常脚本一律拒绝且不执行其主体；`install-resident.ps1` 无独立 `/add-driver` 调用与旧函数，三步均经过 `Install-ResidentDriverStep` 并将 `-RebootAsked` 传给 `Get-ResidentDriverVerdict` |
| 驱动库发布名解析与选包纯函数 | 用 AST 从 `install-gpu.ps1` 取出 `Resolve-PnpUtilPublishedName` 与 `Select-StoreDriverPackage`，输入开发板实测的 `pnputil /add-driver /install` 输出文本、本地化发布名行、同 INF 哈希双包（伴随 `.cat`/`.sys` 不同及相同两种情形）以及列表首位混入缺失路径、空路径与缺属性条目。判据：优先按 `Published Name` 精确命中对应 `oemNN.inf`；无发布名回落时跳过残缺路径不抛异常，先按同目录 `.cat`/`.sys` 哈希区分同日重编，仍并列时按 `oem` 编号降序取最新 |
| 附属驱动装后核对纯函数 | 用 AST 从 `install-resident.ps1` 取出 `Get-ResidentDriverVerdict`，输入开发板实测的降级不符状态（设备上高版本与 `oemNN.inf` 对当前低版本包）、同版本不同 INF、同版本同 INF（单实例与三个 `ACPI\ARMH0330` 实例）、忙设备未切齐时的 `-RebootAsked:$true` 与 `-RebootAsked:$false` 对比、不在场记录（`Present` 为 False、问题码 45）与 StrictMode 下缺少可选属性的稀疏对象。判据：未要求重启却版本或 INF 不符时判硬失败并写出设备实例、两侧版本、两侧 INF 与状态和问题码；要求重启且尚未切齐时判 `REBOOT PENDING`（不硬失败并保留重启标记）；已切齐时判通过（要求重启仍保留重启标记）；设备不存在时返回 `driver store only (device not present)`；稀疏对象不抛异常 |
| 版本比较纯函数 | 用 AST 从 `install-resident.ps1` 取出 `Compare-DriverVersion`，输入开发板实测的版本（板上的 I2C 驱动 `30.0.1123.2213`、装入的包 `30.0.1123.1741`、驱动库里的 `30.0.1123.729`、社区版 `1.0.0.0`）与比较不了的串（空串、`$null`、两段、五段、字母、负号、正号、空段、超出 64 位），以及第一段已分出大小、后段仍是坏字的串（`31.0.x.0`、`31.0.0.-1`、`31.0.0.+1`、`31..0.0`、`31.0.0.99999999999999999999`、`31.0.0`、`31.0.0.0.0`，两侧都测）。判据：四段全部验证为四段非负整数后才按数值逐段比较，`30.0.1123.729` 低于 `30.0.1123.1741`，调换两个参数方向相反；任一段不合法时返回 `$null`，不猜大小，前段已分出大小也不接受后段的坏字 |
| 只按排名安装时的装后核对 | 取出 `Get-ResidentDriverVerdict` 与 `Compare-DriverVersion`，输入开发板实测的 8 个 I2C 控制器：装旧包时都是 `30.0.1123.2213`、`oem203.inf`，其中 `ACPI\RKCP3001\6` 是 `Error`、问题码 22；包是 `30.0.1123.1741`、`oem198.inf`。判据：带 `-RankedOnly` 时通过，汇总行为 `kept 30.0.1123.2213 (newer than the package 30.0.1123.1741, ranked install), 7 of 8 device(s) OK (ACPI\RKCP3001\6=Error)`，全部实例保留时不记待重启（安装要求重启也一样）；不带 `-RankedOnly` 时同一组输入判失败；版本等于包内版本时与不带 `-RankedOnly` 的结果逐字相同；社区版 `1.0.0.0` 低于包内版本，未要求重启时判失败、要求重启时判 `REBOOT PENDING`；设备上的 `30.0.1123.729` 对包 `30.0.1123.1741` 判失败，方向反过来判保留；版本相同而 INF 是另一个包时判失败；五段的版本串判失败；一部分实例保留、其余在包内版本上时通过，汇总行写 `on 3 device(s)`，输出行写仍在包内版本上的台数；同一组输入加 `-RebootAsked:$true` 时判 `REBOOT PENDING`，汇总行在状态台数前写 `REBOOT PENDING (5 of 8 device(s) on the package ...)` |
| 附属驱动整步的演练 | 取出 `Install-ResidentDriverStep`、`Get-ResidentDriverVerdict`、`Compare-DriverVersion`、`Get-InfVersion` 与 `Set-Reboot`，用桩换掉 `pnputil`、设备读取与输出，按开发板上两次安装的原文运行：把 `30.0.1123.1741` 的包装到板上 `30.0.1123.2213`，再装回 `30.0.1123.2213`。判据：装旧包时 `rk3xi2c` 只写一行 `kept`，不抛错、不记重启原因，辅助函数收到 `-RankedOnly`；版本等于包内版本时 `rk3xi2c` 的输出行与汇总行等于板上原文；`pl330dma` 降级与升回两遍的输出行与汇总行等于板上原文，辅助函数没有收到 `-RankedOnly`；社区版没有换上去时抛错、汇总行为 `FAILED`，要求重启时汇总行为 `REBOOT PENDING` 且只记一条重启原因。安装助手要求重启（桩返回 3010）时的边界：全部实例保留（装旧包）时不记重启原因、汇总行与不要求重启时逐字相同；一部分实例保留、其余在包内版本上时汇总行写 `REBOOT PENDING`、只记一条重启原因、不抛错；同一组设备不要求重启时汇总行不带 `REBOOT PENDING`、不记重启原因；`pl330dma` 三个实例都已切齐且要求重启时汇总行不变、仍记一条重启原因；设备不在场且要求重启时汇总行为 `driver store only`、仍记一条重启原因 |
| 含 `rk3xi2c\` 假包的 `-DryRun` | 在带四个附属驱动目录的假包里加 `rk3xi2c\rk3xi2c.inf`（`DriverVer` 的版本是 `30.0.1123.1741`）后运行 `-DryRun`。判据：第 6f 步的计划行是 `pnputil /add-driver ... /install`，不出现强制绑定；核对口径一行写明等于包内版本算已装上、高于包内版本算保留；汇总 `rk3xi2c` 行为 `would install 30.0.1123.1741`，`pl330dma` 行不变；末行 `RESULT: DRYRUN` |

- 真实复制、备份失败、复制后哈希不符这三条分支没有电脑上的单元测试：电脑上测试签名未开，且要写 `System32`。这三条只在开发板上按"长期 GPU 显示原地装新包（换表）"验证。
- 虚拟显示器驱动自己的安装选项（`install-idd.ps1 -DriverOnly` 的取值与强制绑定后的 `disable-device` 顺序）在[安装选项](../../../virtual-display/config/install-options/README.md)的测试范围里。

### 按组件安装与实装状态

以下校验项覆盖 `install-resident.ps1` 按组件安装与实装状态的 62 条规则（电脑上不连开发板可直接用 `install-resident.ps1 -DryRun -CompareWith <build-info.txt|installed-state.json>` 预演）：

| 组名 | 覆盖内容 | 判据 | 检查数 |
|---|---|---|---|
| 判定函数 | 用 AST 从 `install-resident.ps1` 取出判定函数，不复制。设备快照按开发板实测的形状：GPU 为 `Display` 类、问题码 0，停用的虚拟显示器问题码 22，不在场的记录问题码 45。接线同脚本：`rk3xi2c` 带上本包 INF 的版本（`tools/build.ps1` 按包版本盖章，等于本包版本） | 单个组件的标识变化时只装该组件，其余五个判 `same`，其中 `rk3xi2c` 本包版本更高、设备在用版本的包目录核对过标识，同样判 `same`；没有实装状态（没有文件或没有记录）时包目录一致也照装，只有记录、包目录已回收时按记录判定，`rk3xi2c` 这时本包版本更高而照装；本包的标识为 `dirty`、`unknown` 或 `not-in-package`，本包缺行，包目录的标识为 `dirty`，记录的标识为 `unknown` 时照装；设备不健康时同标识也照装：问题码 28、各实例版本不一、只剩不在场的记录、没有设备、GPU 不是 `Display` 类 | 11 |
| 设备状态 | `Get-ComponentDeviceState` 对可沿用的设备写出的判定依据：三个 DMA 控制器、GPU、停用的虚拟显示器、旁边有不在场记录的设备、开发板实测的 8 个 I2C 控制器（`ACPI\RKCP3001\6` 停用，问题码 22） | 写出实例数、版本与各在场实例的问题码，问题码按实例顺序以 `/` 分隔，例如 `8 device(s) on 30.0.1123.2213, problem 0/0/0/0/0/22/0/0`；GPU 另写 `class Display, status OK` | 1 |
| 记录的版本 | `Get-RecordVersion`：只按排名安装、全部在场实例保留同一个更高版本（旁边有或没有不在场的记录）；已换上本包；待重启、设备仍是社区版 `1.0.0.0`；五台保留、三台换上；不按排名安装（`pl330dma`）；没有设备 | 前两种记设备在用的更高版本，其余记包内版本 | 1 |
| 只按排名安装的沿用 | `Get-RankedKeepVerdict`：本包 INF 的版本与设备在用的版本取开发板实测（板上 `30.0.1123.2213`、包 `30.0.1123.1741`、驱动库里的 `30.0.1123.729`、社区版 `1.0.0.0`）与设想的下一个包 `30.0.1202.900`，另有空串与三段的版本，各带与不带包目录的核对；`Get-ComponentDecision` 带 `-RankedVersion`：开发板实测的 8 个 I2C 控制器在 `30.0.1123.2213` 上，记录是装 `30.0.1123.1741` 时写下的（本包的标识、版本 `30.0.1123.2213`），`30.0.1123.2213` 的包目录不在、在场且标识相同、在场而标识不同，另有 `-CompareWith <build-info.txt>` | 依据只有记录时本包版本更高或比较不了照装，原因写出两个版本；更低或相同时可以沿用；包目录核对过标识时一律沿用。内容标识相同、包目录不在时，不带 `-RankedVersion` 判 `same`，带上时 `30.0.1202.900` 照装、`30.0.1123.1741` 仍判 `same` 并带上两个版本；`-CompareWith .json`（不读设备）与记录的版本比较。包目录在场且标识相同时 `30.0.1202.900` 判 `same`，说明里写出两个版本与核对的包目录；包目录里是另一份标识时照装；`-CompareWith <build-info.txt>` 标识相同时判 `same` | 3 |
| 中断后续装与过时记录 | 记录为 `installing`；记录的版本不是设备在用的版本；记录与设备在用版本的包目录不一致；`-Force` | 已是新版且记为装完的 GPU 内核驱动不装，记为 `installing` 的组件与标识变化的组件照装；后两种情形照装；`-Force` 六个组件全装 | 3 |
| GPU 内核驱动的细分行 | 本包缺某一细分行；本包、记录与包目录都写 `not-in-package`；只一处写 `not-in-package`；组件自己的行（`vmon`）写 `not-in-package`；`-CompareWith <build-info.txt>` | 细分行标识不同、缺记录或本包缺行时 GPU 内核驱动照装；各处都写时判相同；只一处写、包目录或记录缺这一行时照装；组件自己的行写 `not-in-package` 时照装；`-CompareWith <build-info.txt>` 对细分行按同一规则判断 | 4 |
| OpenCL 注册 | `Get-OpenClRegVerdict` 与它的接线：不含 OpenCL 的包对两值都不在、两值仍在；含 OpenCL 的包对两值指向设备在用的驱动库目录、缺一值、指向别的目录或不存在的文件 | 相符时判通过，其余判不符，GPU 内核驱动照装 | 2 |
| "同一个包已在运行" | `Get-KmdRunSkip`：记录写明本包版本的 `kmd` 已装完、记为 `installing`、没有记录、记的是别的版本、`-Force`、UMD 注册不对、设备不是本包 | 只有第一种整步跳过 | 1 |
| 真实驱动包的输入 | 按原样输入一份已生成驱动包的 `SHA256SUMS`（34 行）与 `build-info.txt` 的若干行 | 清单解析正确，反斜杠路径保留；`-Mode probes` 选出 7 个测试程序，`-Mode icd` 选出 12 个 ICD 文件；越出包目录的清单路径被拒；没有组件行的包各组件照装 | 5 |
| 实装状态的读写 | 读写往返；另一 `schema`、坏 JSON、空文件、`components` 不是对象；校验写入的键名约定 | 改名写入，不留 `.tmp`，读回的记录相同；四种坏文件都判不可用；实装版本读取 `installed_version`，不读取 `run.package` | 3 |
| 写记录的流程 | `Set-RunRecord`、`Set-ComponentRecord`、`Save-StateFile` 从语法树取出运行：旧文件读不出；装到 `vmon` 时中断；运行失败；下一个包不带 `umd-d3d12` 行。另在语法树上核对写记录的位置 | 读不出的旧文件改名为 `.bad-<时间>`；记 `installing` 时保留旧的 `installed_version`，随 GPU 内核驱动装的细分行一并记下；重跑按写下的文件判定：`kmd` 不装，`vmon` 与 `hdmirx` 照装；失败的运行记下结束时间；记 `kmd` 时删去本包没有的细分行的旧记录；`kmd`、`vmon` 与附属驱动整步都在调用安装程序之前写 `installing`、之后写 `installed` | 5 |
| 补丁版 `rk3xi2c` 整步 | `Install-ResidentDriverStep` 连同判定与记录函数从语法树取出，在子进程里用桩换掉 `pnputil` 与设备读取，按开发板实测的 8 个 I2C 控制器运行九种情形。第五至七种没有 `30.0.1123.2213` 的包目录，按这样的次序：设备在 `30.0.1123.2213`，装 `30.0.1123.1741` 的包，同一个包再运行，再装标识相同的 `30.0.1202.900` 的包。最后两种是正常升级：设备从社区版 `1.0.0.0` 换到 `30.0.1123.1741` 的包（该包目录在场），再装标识相同的 `30.0.1202.900` 的包 | 九种情形都无异常；装比板上旧的包时设备保留 `30.0.1123.2213`，记录记这个版本，不记包内的 `30.0.1123.1741`；同一个包再运行判 `same`、不装，跳过行末写 `(devices: 8 device(s) on 30.0.1123.2213, problem 0/0/0/0/0/22/0/0; ranked install: the package driver 30.0.1123.1741 is older than 30.0.1123.2213 on the devices, which installing does not replace)`；记录写成包内版本时判记录过时、照装；设备从社区版 `1.0.0.0` 换到本包时记包内版本；没有包目录时同一个旧包再运行仍判 `same`；`30.0.1202.900` 的包照装，原因写 `ranked install: the package driver 30.0.1202.900 is newer than 30.0.1123.2213 on the devices, ...`，设备换到 `30.0.1202.900`，记录跟着改；正常升级时 `30.0.1202.900` 的包判 `same`、不装，设备留在 `30.0.1123.1741`，跳过行末写 `ranked install: the package driver 30.0.1202.900 is newer than 30.0.1123.1741 on the devices; the content id matches package 30.0.1123.1741 on the device, so the devices keep their driver` | 8 |
| `-DryRun` 预演 | 假包（带 `rk3xi2c\`，INF 按包版本盖章），`install-gpu.ps1` 换成只返回 0 的替身：`-CompareWith <build-info.txt>`、`-CompareWith <installed-state.json>`、`-ForceAll`、读不出的 `.json`、`<GpuRoot>` 下有实装状态、没有实装状态、两包都不含 OpenCL、参照含 OpenCL 而本包不含 | 只有一个组件的标识变化时只装它，不装的组件行末写 `(devices not read: -CompareWith)`，`rk3xi2c` 本包版本更高也判 `same`；按记录判定中断后的重新运行，`rk3xi2c` 依据只有记录、本包版本更高而照装；`-ForceAll` 全装；读不出的 `.json` 被拒；读到实装状态时写出上一次运行未完成；`-DryRun` 不改 `<GpuRoot>\installed-state.json`；没有实装状态时写明各组件照装，不建 `<GpuRoot>`；两包都不含 OpenCL 时 GPU 内核驱动判 `same`，OpenCL 从有到无时照装 | 10 |
| 第 1 步拒绝不完整的目录 | 只同步了部分文件的目录（带 `PARTIAL-SYNC.txt`）；去掉 `SHA256SUMS` 的假包 | 两种目录都在第 1 步被拒：前者写出标记的第一行，后者写明没有 `SHA256SUMS`，都提示先补全整个包目录；不调用 `install-gpu.ps1`，末行 `RESULT: FAILED` | 3 |
| 第 1 步拒绝缺子目录清单的目录 | 开发板实测：只同步部分文件、不带子目录清单时，包目录的 `idd\`、`vulkan\` 都没有自己的 `SHA256SUMS`。假包的副本照此去掉 `idd\SHA256SUMS`，加上 `vulkan\install-vulkan.ps1`（没有 `vulkan\SHA256SUMS`），给与不给 `-NoVulkan` 各运行一次 | 都在第 1 步被拒，不调用 `install-gpu.ps1`，末行 `RESULT: FAILED`；给 `-NoVulkan` 时只写出 `idd\SHA256SUMS`，不给时两份都写出，各带按它核包的安装脚本 | 2 |

## 开发板测试

1. 把驱动包复制到 `C:\rock5t\drivers\rk3588gpu\<版本>\`。
2. 通过 SSH 运行安装入口：

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\install-resident.ps1"
   ```

3. 看输出末尾的 `=== result` 与末行。结果：末行是 `RESULT: OK` 或 `RESULT: REBOOT PENDING (exit 3010)`。
4. 换表时输出里有 `ACPI table replaced: reboot to apply`，`acpi` 行是 `replaced (reboot to apply)`，末行是 3010。
5. 重启开发板进入 Windows。

   > 注意：开发板的缺省启动项不是 Windows 时（例如 Armbian），普通重启（`shutdown /r`）会进那个系统，要另选 Windows 启动。

6. 末行是 3010 时，重启后用同一个包再运行第 2 步。
7. 再运行一次第 2 步，确认同包再次运行全部跳过、`acpi` 行为 `same`。

> 注意：板上还没有 `installed-state.json` 时，第 2 步安装除 ACPI 表外的全部组件，包括虚拟显示器。先按 [README.md](README.md) 预留蓝屏后等待与重新运行的时间，再运行第 2 步。

判据：

| 项 | 要的结果 |
|---|---|
| 汇总 | 十一行都在（`kmd`、`acpi`、`umd`、`displays`、`vmon`、`hdmirx`、`hdmirxaud`、`pl330dma`、`rk3xi2c`、`hotupdate`、`umd-logs`），没有 `FAILED` |
| 首装或升级 | `kmd` 行为 `installed <版本>, device restarted` |
| 同包再次运行 | `kmd` 为 `skipped (already <版本>)`，`umd` 为 `ok`，`displays` 不为 `FAILED`，`acpi` 为 `same`；`C:\rock5t\gpu\installed-state.json` 里各组件为 `skipped` 或 `same` |
| 第一次运行（板上没有 `installed-state.json`） | 第 1 步一行 `installed state <路径>: none yet: ...`；除 ACPI 表外各组件都安装，包括虚拟显示器；结果块之后有 `installed state: <路径>`，文件里装完的组件为 `installed`，`run.state` 为 `ok` 或 `reboot-pending`。首次运行风险与处理见 [README.md](README.md) |
| 中途中断后再运行 | 第 1 步的 `installed state` 一行写 `in-progress (it did not finish: ...)`；中断时记为 `installing` 的组件与尚未开始的组件安装，已记为装完的组件判 `skipped` 或 `same`。操作见 [README.md](README.md) |
| 两个运行同时开始 | 后开始的一个写 `ERROR: another install-resident.ps1 is running ...`，退出码 1，不做任何修改 |
| 换表 | 装前系统表与包里的不同：`acpi` 行 `replaced (reboot to apply)`，输出有 `ACPI table replaced: reboot to apply`，末行 3010；备份在 `<GpuRoot>\backup\<时间>\ACPITABL.DAT` |
| 表相同 | `acpi` 行 `same (already the package table)`，不因表多要一次重启 |
| 从旧显示路径升级的开发板第一次装新包 | `displays` 行列出 `rk3588disp Start ...`；`ACPI\RKCP3006\1` 与在场的 `RK3588IDD` 节点问题码 22，或 HDMI 显示设备 32 + 服务 `Start` 4；包带 `idd\` 时 `RK3588IDD` 移交第 6b 步 |
| 新表上装 | `ACPI\RKCP3006\1` 不调 `pnputil`。状态行以 `absent (normal on the new ACPI table: no DSP0 / RKCP3006 node` 开头；只剩不在场记录时括号里加 `not-present PnP record: Present False, status Unknown, problem 45 = CM_PROB_PHANTOM`。第 6 步打 `absent (...), nothing to disable`。`displays` 行：`rk3588disp` 服务键还在时为 `left off (rk3588disp Start 4, ACPI\RKCP3006\1 absent)`，没有时为 `none present (nothing to stop)` |
| 桌面 | 重启后桌面由 dwm 在 GPU 上合成 |
| 日志 | `<GpuRoot>\logs\` 下有本次的 `resident-<时间>.log` |
| 不重启系统换包 | `hotupdate` 行 `no-reboot (...)`；只有旧版 `install-gpu` 在设备启动时仍让 `DisableAutoAcpiPostDeivce` 不是 0、同包跳过且没有设备重启、换表或子系统回 3010 时才是 `reboot (...)`。判据见[热更新流程与检查](../../hot-update/procedure/README.md) |
| 降级安装与三步附属驱动 | 从更高版本驱动包降级安装时，无需手工删除驱动库中的高版本包：`hdmirx`、`hdmirxaud`、`pl330dma` 三行均写出本包对应 INF 的版本，末行 `RESULT: OK`（或有待重启项时为 3010）；在场设备的 `DEVPKEY_Device_DriverVersion` 等于对应 INF 的版本 |
| 降级安装与补丁版 `rk3xi2c` | 板上的补丁版 `rk3xi2c` 比包里的新时（如对照包）装旧包：`rk3xi2c` 行为 `kept <板上的版本> (newer than the package <包内版本>, ranked install), N of M device(s) OK ...`，不为这一步要求重启，末行 `RESULT: OK`（别的组件待重启时为 3010）；再装回新包，`rk3xi2c` 行为 `installed <版本>, N of M device(s) OK ...` |

- 按实装状态判断的安装（第一次运行、中途中断后再运行、两个运行同时开始三项）未经开发板验证，判据取自电脑上的单元测试与脚本的输出行。

### 从旧显示路径升级的开发板第一次装新包

1. 记下装前的 `rk3588disp` 的 `Start`、`ACPI\RKCP3006\1` 与 `ROOT\DEVGEN\RK3588IDD` 的状态和问题码。结果：旧路径上是 `Start` 3、两个设备在用（问题码 0，或 43）。
2. 用新包装一次。结果：GPU 驱动装好，脚本先停旧显示设备再重启；旧显示设备停得住时同一次运行就换表，`acpi` 行 `replaced (reboot to apply)`，末行 3010。设备停不住时这次只装驱动、`kmd` 行带 `REBOOT PENDING (the HDMI display device is still enabled)`，`acpi` 行写 `differs, not replaced`。
3. 上一步 `acpi` 行是 `differs, not replaced` 时，重启后再运行第 2 步。结果：这次换表，`acpi` 行 `replaced (reboot to apply)`，末行 3010；不换表则 `same`。
4. 重启开发板。结果：新 ACPI 表生效，`ACPI\RKCP3006\1` 不在场，`Get-PnpDevice` 可能只返回它的不在场记录（`Present` False、`Unknown`、问题码 45）；虚拟显示器只剩 `SWC\RKCP3005_RK3588IDD\...` 组件设备，旧根设备已删，状态与升级前相同；桌面是 GPU 显示。开发板实测（升级前的根设备）：`ACPI\RKCP3006\1` 的 `Present False`、`Unknown`、问题码 45，`displays` 行写 `absent`。迁移后的组件设备未经开发板验证。
5. 再运行一次第 2 步。结果：`kmd` 跳过，`acpi` 为 `same`，第 6b 步的 `IDD` 行报告组件设备已停用或已启用、不再重建。HDMI 显示设备的三行如下，不出现 `pnputil.exe /disable-device ACPI\RKCP3006\1`（未经开发板验证）：

   ```
     old display path: rk3588disp service Start 4; ACPI\RKCP3006\1 absent (normal on the new ACPI table: no DSP0 / RKCP3006 node; not-present PnP record: Present False, status Unknown, problem 45 = CM_PROB_PHANTOM)
     disp ACPI\RKCP3006\1: absent (not-present PnP record: Present False, status Unknown, problem 45 = CM_PROB_PHANTOM), nothing to disable
     displays  left off (rk3588disp Start 4, ACPI\RKCP3006\1 absent)
   ```

### 长期 GPU 显示原地装新包（换表）

1. 记下 `System32\ACPITABL.DAT` 的哈希与长度。结果：与包里的不同（旧表 740 字节，新表 707 字节）。
2. 用新包装一次。结果：`kmd` 行 `installed <版本>, device restarted`；`acpi` 行 `replaced (reboot to apply)`；输出 `ACPI table replaced: reboot to apply`；末行 3010。
3. 检查备份。结果：`<GpuRoot>\backup\<时间>\ACPITABL.DAT` 的哈希等于第 1 步记下的哈希。
4. 重启开发板。结果：`ACPI\RKCP3006\1` 不存在；GPU 驱动日志写明用资源映射；两个口扩展正常。


## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | `0.0.1025.1357` | 新表上同包再次运行：HDMI 显示设备的不在场记录被当成在场，第 6 步对它调 `pnputil` 回 `exit 1167`，汇总写 `present`。脚本改为按不存在处理 |
| 2026-11-01 | `0.0.1101.1612` | 从只计算变体切回：`kmd` 行 `REBOOT PENDING (device class ComputeAccelerator -> Display)`，末行 `RESULT: REBOOT PENDING (exit 3010)`；重启后设备在 `Display` 类、状态 OK，桌面正常。同版本重新运行 `kmd` 跳过，`RESULT: OK` |
| 2026-12-22 | `30.26.1222.1751`（发布档、开发证书签名的本地包，源码提交 `1222e3f6b`，mesa `09e3c342c`） | 开发板，Windows 26300.10251，从 `30.26.1222.1355` 覆盖升级：`kmd` 行 `installed 30.26.1222.1751, no extra restart`，`acpi` 行 `same`，`vmon`、`hdmirx`、`hdmirxaud` 三行按内容标识相同沿用 1355，`hotupdate` 行 `no-reboot`，末行 `RESULT: OK`（162 秒）。升级后未重启系统：GPU 设备 OK，两块屏的系统桌面截图与 HDMI1 的采集画面正常，D3D11（ARM64、x86）、D3D12、Vulkan、OpenGL 与 OpenCL（ARM64、x64、x86）离屏探针没有失败项，没有新的转储 |
| 2026-12-22 | `30.26.1222.2231`（`-Release` 出的发布候选包，源码提交 `74086e329`，mesa 公开分支提交 `aef9be9af`） | 同一系统，从 `30.26.1222.1827` 覆盖升级：`kmd` 与 `hdmirxaud` 两行为 `installed 30.26.1222.2231`，`vmon`、`hdmirx` 按内容标识相同沿用 1827，`hotupdate` 行 `no-reboot`，末行 `RESULT: OK`（171 秒）。随后重启系统一次：设备都是 OK，两块屏的系统桌面截图正常，D3D11（ARM64、x86）、D3D12、Vulkan、OpenGL 与 OpenCL（ARM64、x64、x86）离屏探针没有失败项，内核日志 E 行 0，没有新的转储，发布证书不在存储中。未重新执行首次安装：与 1827 相比，安装脚本仅注释不同 |

- 本入口只剩长期 GPU 显示一种装法。
