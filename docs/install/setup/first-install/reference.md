# 首次安装的参数与输出

三个脚本都在开发板上用管理员 PowerShell 7 运行，可以放在包目录里运行，也可以用 `-PackageDir`、`-Pkg` 指定包目录。

- 文档号：`INS-SET-FIRST`。

## install-gpu.ps1

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-Variant` | `wddm` | 装哪个变体：`wddm`（`Display` 类）或 `mcdm`（`ComputeAccelerator` 类）。只有这两个，没有 `disp` 变体 |
| `-PackageDir` | 空，等于脚本所在目录 | 驱动包目录 |
| `-RollbackPackage` | `C:\rock5t\drivers\rk3588gpu\<留档包版本>` | 装后核对失败时回退到的留档 KMDF 包 |
| `-NoRollback` | 关 | 核对失败时不回退，只报告 |
| `-DriverOnly` | 关 | 不动 `ACPITABL.DAT` |
| `-SsdtOnly` | 关 | 只放表，不动驱动 |
| `-SsdtReplace` | 关 | 必须与 `-SsdtOnly` 一起给：表与系统不同时备份后换表，缺省是备份后停下。只给常驻安装用 |
| `-NoVulkan` | 关 | 本次不装 Vulkan ICD，板上已有的注册保留 |
| `-NoKhronos` | 关 | 不装 Vulkan ICD，并清掉板上已有的 Khronos 注册 |
| `-NoRestart` | 关 | 不执行 `pnputil /restart-device` |
| `-VerifyOnly` | 关 | 只核包；不改系统、不写日志、不需要管理员 |
| `-PackageVerified` | 关 | 只给[常驻安装](../resident/README.md)用：同一次运行里它已对同一个包跑过 `-VerifyOnly` 且通过。核包只核这次要装的文件的哈希（驱动的 INF、CAT、SYS、证书、固件、D3D 用户态驱动各件与拒绝名单，或 `-SsdtOnly` 的 ACPI 表），`SHA256SUMS` 列出的其余文件只核在不在，日志写一行 `<n> other listed file(s) present; their hashes were checked by the -VerifyOnly run before (-PackageVerified)`；核不过照样停。与 `-VerifyOnly` 同给时不起作用 |
| `-LogAclDone` | 关 | 只给常驻安装用：同一次运行里它已给 `<GpuRoot>\logs` 装好访问控制表并读回通过。本脚本不再逐个文件装一遍，日志写一行 `log directory ACL: set and read back by the caller this run (-LogAclDone), not set again (<目录>)` |
| `-GpuRoot` | `C:\rock5t\gpu` | 板上工作目录，`logs\`、`backup\`、`tools\` 在它下面 |

- `-DriverOnly` 与 `-SsdtOnly` 互斥。
- 平铺的 KMDF 包不接受显式 `-Variant`，给了就报错。
- 变体靠包子目录区分：有 `wddm\` 或 `mcdm\` 按变体装，只有平铺的 `rk3588gpu.inf` 按 KMDF 包装。

| 退出码 | 含义 |
|---|---|
| 0 | 成功。放了表但设备不出现时也返回 0，只打印 `REBOOT REQUIRED` |
| 3010 | 驱动这一步要求重启，没做装后核对也没回退；或两种变体互换，设备已绑到本包，新设备类重启后生效。重启后用同一个包再运行一次 |
| 1 | 失败。做过回退时回退结果在同一份日志里 |

日志：`<GpuRoot>\logs\install-<yyyyMMdd-HHmmss>.log`，屏幕输出同时写这份文件。

关键输出行：

| 行 | 含义 |
|---|---|
| `RESULT: OK` | 成功 |
| `RESULT: REBOOT PENDING (exit 3010)` | 要重启，退出码 3010 |
| `RESULT: FAILED` | 失败，退出码 1 |
| `post-install checks: all passed` | 装后核对全部通过 |
| `device class <原类> -> <目标类> (status <状态>, problem code <问题码>) takes effect after a reboot` | 两种变体互换，设备已绑到本包；重启前 `Error`、问题码 43 是预期现象，脚本以 3010 结束 |
| `VerifyOnly: package OK; nothing installed` | 只核包，未改系统 |
| `device ACPI\RKCP3005\0 not present (the SSDT is not loaded yet)` | 表未生效，包只进了驱动库 |
| `firmware location from the service ImagePath: <路径>` | 固件按服务键的 `ImagePath` 目录判；旧包写 `Gpu_Firmware_CopyFiles` 时按 `System32\drivers\rk3588gpu\` 判 |
| `Parameters\FirmwarePath: absent (...)` | 新 INF 删掉了这个旧值，缺席正常 |

## uninstall-gpu.ps1

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-DriverOnly` | 关 | 只处理驱动包 |
| `-SsdtOnly` | 关 | 只把 `ACPITABL.DAT` 移走 |
| `-Rollback` | 关 | 先切回留档 KMDF 包，确认设备在它上面后只删 `Display` 类与 `ComputeAccelerator` 类的包 |
| `-RollbackPackage` | `C:\rock5t\drivers\rk3588gpu\<留档包版本>` | 回退用的 KMDF 包目录 |
| `-Force` | 关 | `ACPITABL.DAT` 不是本项目的表也移走 |
| `-GpuRoot` | `C:\rock5t\gpu` | 板上工作目录 |

- `-DriverOnly` 与 `-SsdtOnly` 互斥；`-Rollback` 与 `-SsdtOnly` 互斥。
- 退出码：0 表示成功；参数或步骤抛终止错误时为 1。
- 日志：`<GpuRoot>\logs\uninstall-<yyyyMMdd-HHmmss>.log`。

## install-vulkan.ps1

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-Pkg` | 脚本所在目录 | 包目录，即 mesa 打包脚本的输出 |
| `-Uninstall` | 关 | 删注册表值与已安装的六个文件 |
| `-VerifyOnly` | 关 | 只核对文件哈希与注册表值 |

- `-Uninstall` 与 `-VerifyOnly` 互斥。
- 安装位置固定为 `C:\rock5t\gpu\vulkan\`，脚本没有改这个路径的参数。
- 退出码：0 表示成功；`-VerifyOnly` 有不符时为 1；终止错误为 1。
- 日志：`C:\rock5t\gpu\logs\install-vulkan-<yyyyMMdd-HHmmss>.log`；`-VerifyOnly` 不写日志。
- 安装前核对：DLL 的 PE 机器类型必须是 `0xAA64`，JSON 的 `library_path` 必须正好是 `C:\rock5t\gpu\vulkan\vulkan_panfrost.dll`，系统必须是 ARM64。
- 拷贝前把不同的旧文件备份到 `C:\rock5t\gpu\backup\vulkan-<时间>\`。
- 装的六个文件：`vulkan_panfrost.dll`、`vulkan_panfrost.pdb`、`panfrost_icd.aarch64.json`、`build-info.txt`、`SHA256SUMS`、`install-vulkan.ps1`。
- 注册表：`HKLM\SOFTWARE\Khronos\Vulkan\Drivers` 下建一个值，值名是 JSON 的绝对路径，类型 `REG_DWORD`，数据 0，用 64 位视图。
- 不需要重启；下次启动的 Vulkan 程序就会枚举它。
