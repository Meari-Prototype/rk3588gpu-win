# 完整卸载的参考

本文件列出卸载脚本的参数、输出行、退出码与清单表。

- 文档号：`INS-SET-UNINS`。

## 调用

```
pwsh -NoProfile -File C:\rock5t\gpu\tools\uninstall-gpu.ps1 [-DriverOnly | -SsdtOnly] [-Rollback [-RollbackPackage <目录>]] [-Force] [-DryRun]
```

脚本要在开发板上以管理员运行，`-DryRun` 也一样：读驱动库（`pnputil /enum-drivers`）与证书存储都要管理员。非管理员在建立日志目录之前就以 `run as administrator` 结束，不留任何目录。

## 参数

| 参数 | 取值 | 缺省 | 作用 |
|---|---|---|---|
| `-DriverOnly` | 开关 | 关 | 做驱动包、设备、服务与旧文件，不动 ACPI 表。 |
| `-SsdtOnly` | 开关 | 关 | 只挪走 `System32\ACPITABL.DAT`。与 `-DriverOnly`、`-Rollback` 互斥。 |
| `-Rollback` | 开关 | 关 | 换回 KMDF 留档包并只删第 2 段（`Display`、`ComputeAccelerator`）的 `rk3588gpu*.inf` 包；不动设备、服务、旧文件、证书与 ACPI 表。 |
| `-RollbackPackage` | 目录 | 见脚本的参数块：`C:\rock5t\drivers\rk3588gpu\` 下的 KMDF 留档包目录 | KMDF 留档包目录；有 `SHA256SUMS` 时核对 `rk3588gpu.sys`、`.inf`、`.cat` 与证书。 |
| `-Force` | 开关 | 关 | `ACPITABL.DAT` 不是本项目的表也挪走（只挪不删）。 |
| `-DryRun` | 开关 | 关 | 先打印残留报告、再打印计划，不删任何东西、不要求重启。要与 `-Rollback` 一起用时只打印回退的计划。 |
| `-GpuRoot` | 目录 | `C:\rock5t\gpu` | 板上的工作目录：日志、备份、Vulkan 与 OpenCL 的目录、测试证书都在它下面。 |

## 输出行

| 行 | 含义 |
|---|---|
| `log: <路径>` | 本次的日志文件。 |
| `=== state` | 读到的状态：本项目各张测试证书的签名者与指纹、`pnputil /enum-drivers` 的包数、设备节点数、服务名数、在场设备数、`ImagePath` 数、旧文件数、证书数。 |
| `plan: pnputil /delete-driver <Published Name> /uninstall /force   (<Original Name> <Driver Version>; <原因>)` | 要删的驱动包；真实运行时同一行之后是 `pnputil` 的原文与退出码。 |
| `plan: pnputil /remove-device <实例路径>   (status <状态>, class <类>, present <在场>)` | 要删的设备节点。 |
| `plan: sc.exe delete <服务名>   (<原因>)` | 要删的服务。 |
| `plan: remove <路径> (<原因>)` | 要删的旧位置文件；目录带 `(recursive: <文件名…>)`。 |
| `plan: remove HKLM\<键>   (<原因>)` | 要删的注册键：MFT 的键、OpenGL 的子键、虚拟显示器的配置键。 |
| `plan: remove certificate <指纹> from Cert:\LocalMachine\<存储> (<主题>)` | 要删的测试证书。 |
| `plan: move <源> to <备份路径>   (<原因>)` | 要挪走的 ACPI 表。 |
| `keep: <对象> (<原因>)` | 清单内但保留的对象：驱动包、服务、文件或证书。原因写实际取值，例如 Provider、签名者、占用它的服务、仍使用这张证书签名的驱动包。 |
| `remove: <对象> (<原因>)` | 真实运行时开始删除一个对象。 |
| `WARNING: <对象>: <原因>` | 删除失败；同一原因只写第一次，之后只计数。 |
| `<类> : <n> removed, <n> kept (<原因与条数>), <n> WARN` | 每类一行的汇总，类为 `drivers`、`devices`、`registry`、`services`、`files`、`certificate`、`ssdt`。证书通常是 0。 |
| `LEFT <对象> (<原因>)` | 残留报告：清单内没删掉的对象与原因。`-DryRun` 没有删除，不写这一行。 |
| `FOREIGN <对象> (not created by this project: kept)` | 残留报告：清单外、名字含 `rk3588`、`panfrost`、`Rusticl` 或 `libgallium` 的全局值与键。 |
| `KEPT <对象> (<理由>)` | 残留报告：设计里列出的不删项（`C:\rock5t\` 的文件、测试签名开关、其他证书、`DisableAutoAcpiPostDeivce`、Hyper-V 来宾）。 |
| `FAILED: <n> item(s) could not be removed: <对象与原因…>` | 有对象没删掉；退出码 1。 |
| `REBOOT REQUIRED (需要重启): …` / `no reboot needed (不需要重启)` | 是否需要重启；删包返回 3010、挪走 ACPI 表时为前一行。 |
| `DRYRUN: <n> object(s) would be removed` | `-DryRun` 的末行；`n` 是计划删除的对象数。`-DryRun` 先打印残留报告、再打印计划；真实运行以残留报告收尾。 |

## 退出码

| 退出码 | 含义 |
|---|---|
| 0 | 成功；没有对象没删掉。 |
| 1 | 有对象没删掉（日志逐个写出对象与退出码）；或不是管理员（`run as administrator`，在建立目录之前结束）。 |

## 清单

### 驱动包的次序

`pnputil /enum-drivers` 里属于本项目的包按下面的次序删；同一组内按枚举的次序。

| 组 | 对象 |
|---|---|
| 1 | `rk3588idd-ext.inf`（虚拟显示器的扩展包） |
| 2 | `rk3588idd.inf`（虚拟显示器驱动包） |
| 3 | `rk3588hdmirxaud.inf`（输入音频） |
| 4 | `rk3588hdmirx.inf`（采集） |
| 5 | `rk3588gpu*.inf`，类为 `Display`、`ComputeAccelerator` 或 `System`（GPU） |
| 6 | `rk3588usbc.inf` |
| 7 | `rk3588regpeek.inf` |
| 8 | 补丁版 `pl330dma.inf` |
| 9 | 其余 `Provider Name` 是 `ROCK5T local` 的包 |

### 服务

| 服务名 | 来源 |
|---|---|
| `rk3588gpu` | GPU 基础包（KMDF 与 WDDM） |
| `rk3588gpuc` | GPU 基础包（只计算变体） |
| `rk3588hdmirx` | 采集驱动 |
| `rk3588hdmirxaud` | 输入音频驱动 |
| `rk3588usbc` | 连接器诊断驱动 |
| `rk3588regpeek` | 寄存器诊断驱动 |
| `rk3588disp` | 旧显示骨架包 |
| `rk3588tsadc` | 温度传感器驱动 |

### 旧位置的文件

| 路径 | 说明 |
|---|---|
| `C:\Windows\System32\drivers\rk3588gpu\` | 旧包的固件目录；没有服务的 `ImagePath` 指向目录下的文件时整个目录删。 |
| `C:\Windows\System32\drivers\UMDF\rk3588idd.dll` | 虚拟显示器驱动改为从驱动库运行之前的旧位置。 |
| `C:\Windows\System32\drivers\rk3588*.sys` | 旧包的 `.sys`；仍被服务的 `ImagePath` 用着的留（例如 `rk3588nvme.sys`）。 |

### 注册

| 类 | 位置 | 删什么 |
|---|---|---|
| MFT | `<适配器软件键>\<键>`、`HKLM\SOFTWARE\Classes\<映射>` | 驱动库里 GPU 包的 INF 中 `*_DelReg` 节的每个 `HKR` 键删两处：适配器软件键下与 `SOFTWARE\Classes` 下（键名带 `WOW6432Node` 的进 32 位视图）。另加测试 MFT 的八个键：`CLSID\{6F4FCA6B-708A-4957-B07B-B3C4C3ED3070}\InprocServer32`、同名 CLSID 键、`MediaFoundation\Transforms\6f4fca6b-…`、类别键 `MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a\6f4fca6b-…`，两个视图各一套。 |
| Vulkan | `Khronos\Vulkan\Drivers` 两个视图 | 值名的文件名匹配 `^panfrost_icd.*\.json$` 且路径属于本项目的值。`<GpuRoot>\vulkan\install-vulkan.ps1 -Uninstall` 照旧先运行。 |
| OpenCL | `Khronos\OpenCL\Vendors` 两个视图 | 值名的文件名匹配 `^RusticlOpenCL(_x86)?\.dll$` 且路径属于本项目的值；删完值后为空的 `Vendors`、`Khronos\OpenCL`、`Khronos` 一并删（不越过 `Khronos`）。`<GpuRoot>\opencl\` 的四件照旧。 |
| OpenGL | `HKLM\SOFTWARE[\WOW6432Node]\Microsoft\Windows NT\CurrentVersion\OpenGLDrivers` | `DLL` 值的文件名匹配 `^libgallium_wgl(_x86)?\.dll$` 且路径属于本项目的子键。本项目的安装脚本不写这里，这一项清的是手工或早期试验的残留。 |
| 虚拟显示器 | 设备硬件键在 `HKLM\SYSTEM\CurrentControlSet\Enum` 下，随设备删除；旧版本的 `HKLM\SOFTWARE\RK3588\VirtualMonitor` | 旧位置整个键；`SOFTWARE\RK3588` 删后为空时一并删。新位置由设备管理器随设备删除，卸载脚本不碰。 |

- 适配器软件键的路径是 `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<子键号>`，子键号从设备的 `DEVPKEY_Device_Driver` 读出。
- 映射是去掉开头的 `Classes\`、前面加 `SOFTWARE\Classes\`：`Classes\CLSID\{…}` → `SOFTWARE\Classes\CLSID\{…}`，`MediaFoundation\Transforms\…` → `SOFTWARE\Classes\MediaFoundation\Transforms\…`，`WOW6432Node\…` → `SOFTWARE\Classes\WOW6432Node\…`。
- 驱动库里的 INF 按目录名 `rk3588gpu*.inf_*` 在 `C:\Windows\System32\DriverStore\FileRepository\` 下找；这是 `Get-WindowsDriver` 的 `OriginalFileName` 所指的文件。读出的键再并上脚本内的表（编码 MFT 的 `[Hmft_Device_DelReg]` 八行八键与 MJPEG 解码 MFT 的键）：脚本自己的删除逐键、不递归（见下一条），所以表里每把 COM 类父键前面另配一行它下面的 `…\InprocServer32`（两个视图各一份），编码 MFT 的八行在表里占十二行；MJPEG 解码 MFT 的键只在卸载脚本的内置表里，基础 INF 不再有 `[Mjpgdec_Device_DelReg]` 该节；带 MFT 的包的 INF 不含删除节。日志写一行 `MFT delete sections: <n> key(s) read from <INF>, <m> more from the built-in table`。读不到 INF 时只用脚本内的表，日志写明原因。
- 删除逐键、不递归：子键还在时写 `LEFT <键> (has subkeys: …)`。父键（`MediaFoundation`、`Transforms`、类别键、`CLSID`）不删。
- 键不在就跳过，写一行 `HKLM\<键> not present`。
- 还有别的厂商的值或子键时键留着，写一行 `HKLM\<键> kept: kept for other entries (value(s): <值名…>, subkey(s): <子键名…>)`。
- 键的打开或删除抛出异常（ACL、拒绝访问）时记一条 `WARNING` 与一项失败（`FAILED`），继续删后面的键与服务、旧文件、ACPI 表；同一原因只写第一次，之后只计数。

### 证书与 ACPI 表

- 测试证书有两张：开发包 `CN=ROCK5T local driver test`，指纹 `F5E82C7B4C29ECB77BAC1DE6DDBE4A6FBB3DDC7C`；发布包 `CN=rk3588gpu-win release test`，指纹 `5A3832B8CA1D8585AB52742B1AD5B3102E5ECC26`。另加上脚本所在目录、它的 `idd\`、`<GpuRoot>\tools\` 与 `<GpuRoot>\` 下 `rock5t-driver-test.cer` 的指纹。
- 驱动库中保留的包（包括 `pl330dma` 的最后一个补丁版）仍使用同一签名者时，保留证书。
- ACPI 表按表头判：类型 `SSDT`、OEM ID `RKCP  `、Table ID `RKGPU   `。备份目录是 `<GpuRoot>\backup\`，文件名带时间。

## 日志与证据

| 文件 | 内容 |
|---|---|
| `<GpuRoot>\logs\uninstall-<时间>.log` | 屏幕输出的全部行。 |
| `<GpuRoot>\logs\enum-drivers-<时间>.txt` | 本次读到的 `pnputil /enum-drivers` 原文，清单就是它解析出来的。 |

## 工具

| 工具 | 用途 |
|---|---|
| `pnputil.exe /enum-drivers` | 列出驱动库里的第三方驱动包与六个字段。 |
| `pnputil.exe /delete-driver <oem#.inf> /uninstall /force` | 删包；`/uninstall` 一并卸下使用它的设备，`/force` 允许删除仍在用的包。返回 3010 表示要重启。 |
| `pnputil.exe /remove-device <实例路径>` | 删设备节点。 |
| `sc.exe delete <服务名>` | 删服务键。 |
