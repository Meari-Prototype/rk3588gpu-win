# 完整卸载的设计

本文件说明卸载的对象、次序、只按清单删的规则、留着的项目与设计选择。

- 文档号：`INS-SET-UNINS`。

## 清单

清单只包含本项目写过的对象。每一类先计算对象，再逐个删。

| 类 | 位置 | 对象 | 判据 |
|---|---|---|---|
| 驱动包 | 驱动库 | `Provider Name` 是 `ROCK5T local` 的包；`Original Name` 是 `pl330dma.inf` 且签名者是本项目测试证书的包 | `pnputil /enum-drivers` 的 `Provider Name` 与 `Signer Name` |
| 设备 | PnP 设备树 | 实例路径匹配 `^(ROOT\|SWD)\\.*RK3588IDD` 的节点，在场与不在场都算 | 旧根设备与扩展 INF 建出的组件设备；`SWC\RKCP3005_RK3588IDD` 是组件设备的硬件 ID，不是实例路径 |
| 注册：MFT | 适配器软件键、`HKLM\SOFTWARE\Classes`（两个视图） | 驱动库里 GPU 包的 INF 中 `*_DelReg` 节的 `HKR` 键，每个键删两处：适配器软件键下、`SOFTWARE\Classes` 下；另加测试 MFT 的八个键 | `Get-InfDelRegKeys`、`Get-DelRegTargets` |
| 注册：Vulkan | `HKLM\SOFTWARE[\WOW6432Node]\Khronos\Vulkan\Drivers` | 值名的文件名匹配 `^panfrost_icd.*\.json$` 且路径属于本项目 | `Test-OurIcdPath` |
| 注册：OpenCL | `Khronos\OpenCL\Vendors`（两个视图）及为空的 `Khronos\OpenCL` | 值名的文件名匹配 `^RusticlOpenCL(_x86)?\.dll$` 且路径属于本项目；`<GpuRoot>\opencl\` 的四件 | `Test-OurIcdPath` |
| 注册：OpenGL | `HKLM\SOFTWARE[\WOW6432Node]\Microsoft\Windows NT\CurrentVersion\OpenGLDrivers` | `DLL` 值的文件名匹配 `^libgallium_wgl(_x86)?\.dll$` 且路径属于本项目的子键 | `Test-OurIcdPath` |
| 注册：虚拟显示器 | 旧版本的 `HKLM\SOFTWARE\RK3588\VirtualMonitor` | 整个键；`SOFTWARE\RK3588` 删后为空时一并删 | 新位置是设备硬件键，随设备删除；旧位置的值升级后不再读，只在卸载时清掉 |
| 服务 | `HKLM\SYSTEM\CurrentControlSet\Services` | `rk3588gpu`、`rk3588gpuc`、`rk3588hdmirx`、`rk3588hdmirxaud`、`rk3588usbc`、`rk3588regpeek`、`rk3588disp`、`rk3588tsadc` 中服务键还在、且没有在场设备用的 | `DEVPKEY_Device_Service` |
| 旧位置的文件 | `System32\drivers` | `rk3588gpu\`（旧固件目录）、`UMDF\rk3588idd.dll`、`rk3588*.sys` | 没有服务的 `ImagePath` 指向它 |
| 证书 | `Cert:\LocalMachine\Root`、`TrustedPublisher` | 指纹是本项目的测试证书（开发包、发布包各一张，另加包内与 `<GpuRoot>` 下 `.cer` 的指纹），且驱动库中保留的包均未使用同一签名者 | `Get-UninstallCertPlan`；安装过程中蓝屏或断电时留下的证书 |
| ACPI 表 | `System32\ACPITABL.DAT` | OEM `RKCP  `、Table `RKGPU   ` 的表，挪到 `<GpuRoot>\backup\` | 表头；挪而不删 |

- 服务的清单按开发板读数补齐：`rk3588disp` 是旧显示骨架包的服务，`rk3588tsadc` 是温度传感器驱动的服务。`rk3588nvme` 是社区 NVMe 驱动包的服务，`Pl330DMA` 是社区 `pl330dma` 包的服务，两者都不在清单里。
- `rk3588tsadc` 的驱动包（`Provider Name` 是 `Meari`）不在清单里，只有它的服务在清单里。在场设备用它时服务留着并写出实例；服务键不在了就跳过。
- `rk3588nvme.sys`、`Pl330DMA` 一类文件的保留由"有没有服务的 `ImagePath` 指向它"决定，不按文件名。
- 注册的清单只含本项目写过的位置与值。ICD 的值按"文件名 + 路径"判：文件名是项目的产物名，路径在 `<GpuRoot>` 下、`C:\rock5t\` 下或驱动库的 `rk3588` 包目录下。别的厂商在同一把键下的值与子键不动。
- MFT 的键从驱动库里的 INF 读，不在脚本里抄一份：删除键与注册键在 INF 与生成器里只定义一处，读驱动库里那一份就对得上装在系统里的版本。读出的键总要并上脚本内的表（`driver\rk3588gpu.inf` 两个 MFT 删除节的全部键）：带 MFT 的包生成时把不再引用的删除节整节删去（留着时 `infverif` 报未引用的节），装着这种包的板上 INF 里读不到 MFT 的键，而 MFT 的注册恰恰在。读不到 INF（包已删、文件不在）时只用脚本内的表，日志写明原因。
- 驱动包的 INF 中以 `_Service_DelReg` 结尾的节不算：那种节里的 `HKR` 是服务键，服务一步已经处理；映射到适配器软件键或 `SOFTWARE\Classes` 下会落到本项目没有写过的位置。

## 归属的判定

- 包的字段从 `pnputil /enum-drivers` 的文本读，仅识别英文字段名。脚本开头把控制台输出编码设成 UTF-8，`pnputil` 在中文系统上随之改为输出英文（开发板实测，26300.10251：代码页 936 输出"发布名称"，65001 输出 `Published Name`）。其他语言的系统未核实。
- 驱动包按 `Provider Name` 判，不按文件名。本项目的 INF 都写 `Provider = "ROCK5T local"`，以后新加的驱动包自动进入清单。
- 补丁版 `pl330dma` 的 `Provider Name` 是 `CoolStar`，与社区版相同，按签名者区分：签名者等于本项目测试证书的删；社区版与其他签名者的留，设备退回社区版。签名者为空的包留，原因写 `signer unknown`。驱动库里没有别的签名者的 `pl330dma` 时，补丁版全删会让三个 DMA 控制器（`ACPI\ARMH0330\*`）没有驱动：输入音频节点与 I2S 节点的 `_DEP` 指向 `\_SB.DMA2`，随之不枚举，耳机的社区音频驱动也取不到 DMA（开发板实测）。这时留下版本号最高的一个补丁版（按 `Driver Version` 末段的版本号比），原因写 `last pl330dma in the driver store (no community package to fall back to): kept so the DMA controllers keep a driver`，其余补丁版照删。
- 签名者名是常量 `ROCK5T local driver test`（开发包）与 `rk3588gpu-win release test`（发布包），另加上脚本所在目录、它的 `idd\`、`<GpuRoot>\tools\` 与 `<GpuRoot>\` 下 `rock5t-driver-test.cer` 的主题：自行打包的计算机使用自己的证书。
- 读数里 Provider 写作 `ROCK 5T local`（`rk3588nvme.inf`）与 `ROCK5T local build (CoolStar es8323 based)`（`es8316.inf`）的两个包不是本项目的包，留；原因写出实际的 Provider，便于查到。

## 次序

1. Vulkan ICD 与只计算变体的 OpenCL 注册。注册先撤，删包之后加载器不会再看到本项目的值。两个视图里删完值后为空的键也一并删，不越过 `Khronos` 一级。
2. 设备。先删虚拟显示器的节点，组件设备随父设备；删包时不会有设备仍用它。
3. 驱动包。次序是虚拟显示器的扩展包、虚拟显示器驱动包、输入音频、采集、GPU（`Display`、`ComputeAccelerator`、`System` 的 `rk3588gpu*.inf`）、`usbc`、`regpeek`、补丁版 `pl330dma`、其余 `ROCK5T local` 的包。子设备与依赖 DMA 的输入音频在前，社区驱动的替换在后。
4. 注册：MFT 的键、OpenGL 的子键、虚拟显示器的配置键。MFT 的键在删包之前读出、删包之后删；删完虚拟显示器的键后 `SOFTWARE\RK3588` 为空时一并删。
5. 服务。删包之后查；系统可能已经把服务键删掉，也可能留着，两种都按"在不在"处理。
6. 旧位置的文件。`ImagePath` 的快照在删包与删服务之前取，避免服务键消失后误删仍在用的文件。
7. 证书：按指纹删除安装过程中断时留下的证书；保留的驱动包仍使用它签名时不删除，并列出这些包。
8. ACPI 表。表要重启后才真正卸下。
9. 残留报告。再查一遍：清单内没删掉的写 `LEFT`，清单外名字像本项目的写 `FOREIGN`，设计里列出的不删项写 `KEPT`。

- 先删设备再删包：`pnputil /delete-driver` 带 `/uninstall` 时也要处理仍在使用包设备，先删掉虚拟显示器的节点可以少一次设备拆除。
- `-Rollback` 只做回退（换回 KMDF 留档包、只删第 2 段包），不做上面的设备、注册、服务、旧文件与证书各步。

## 只按清单删

- 每个删除调用之前打印对象的全名与原因；清单之外的对象只写一行 `keep:`，带原因。
- 全局键只删清单里的完整键名，不按前缀删整棵树。别的厂商的值与子键不动。
- 注册的键不递归删：子键还在时不删并写 `LEFT <对象> (has subkeys: …)`；父键（`MediaFoundation`、`Transforms`、类别键、`CLSID`）不删。
- 删除失败按原因聚合，同一原因只写第一次，之后只计数。
- 删包失败不终止：记 WARN 与退出码，继续下一个包；全部结束后以退出码 1 结束，日志列出每个失败的包。
- `-DryRun` 走同一组清单函数，不调用任何删除：先打印残留报告（没有 `LEFT`，因为没有尝试删除），再打印计划，末行 `DRYRUN: <n> object(s) would be removed`。真实运行按上面的次序执行，以残留报告收尾。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 归属按 `Provider Name`，`pl330dma` 另按签名者 | 本项目的 INF 都写同一个 Provider，新加包自动覆盖；社区版与补丁版同名同 Provider，只有签名者不同 | 按 `Original Name` 列文件名；按版本号 | 开发板读数：187 个本项目相关的包中 184 个签名者是本项目测试证书，`pl330dma` 的 Provider 是 `CoolStar` |
| 服务在删包之后重新查键与在场设备 | 系统可能随包删除服务键，也可能留着；两种都按"在不在"处理，不假设 | 在删包之前一次性决定 | [参考: ext-src/ms-wdd-dch/install_how-devices-and-driver-packages-are-uninstalled.md]：删设备与删驱动包是两件事 |
| 服务清单按名字，不用 `Get-PnpDevice -Service` | 本机 PowerShell 的 `Get-PnpDevice` 没有 `-Service` 与 `-Class` 参数；逐台读 `DEVPKEY_Device_Service` 一次即可 | 按类或按服务过滤设备 | 本机 `Get-PnpDevice` 的参数表 |
| 旧固件目录整目录删 | 目录里都是旧包的固件；只要没有服务的 `ImagePath` 指向目录下的文件，整个目录都可以删 | 只删空目录，文件逐个留 | 开发板读数：`drivers\rk3588gpu\` 是旧位置，`ImagePath` 已指向驱动库 |
| `ImagePath` 快照在删包之前取 | 删服务之后服务键消失，文件会被误判成没人用 | 删完服务再读 | 服务的 `ImagePath` 是文件归属的唯一判据 |
| 证书按指纹删除，不按主题删除 | 安装脚本在 `finally` 中删除自己加入的证书；仅在过程中断时留下证书。按主题删除会同时删除其他项目的同名证书 | 按主题或按签发者批量删除 | 证书的主题 `CN=ROCK5T local driver test`，指纹固定 |
| 保留的驱动包仍使用同一签名者时，保留证书 | 无法区分证书是安装中断时留下的，还是用户为这些驱动信任的；误删后，这些包无法再用 `pnputil` 安装，而保留证书仅多出一张原有的证书 | 全部删除；安装时在磁盘上记录已加入的证书 | 开发板读数（2026-12-22，SD 卡系统）：4 个 `dwcmshc.inf`（SD 控制器）用开发证书签名，证书在安装 GPU 驱动之前已存在 |
| `-DryRun` 要管理员 | 读驱动库（`pnputil /enum-drivers`）与证书存储都要管理员；非管理员按原有做法直接拒绝，不留目录 | 非管理员也允许计划 | `pnputil` 的行为 |
| MFT 的键从驱动库里的 INF 读，不抄清单 | 删除键与注册键在 INF 与生成器里只定义一处；读装在系统里的那一份，注册片段的版本与卸载对得上 | 在脚本里维护一份键表；按 CLSID 猜 | INF 的 `*_DelReg` 节；`Get-WindowsDriver` 的 `OriginalFileName` 是驱动库里的完整 INF 路径 |
| MFT 的每个键删两处：适配器软件键下、`SOFTWARE\Classes` 下 | INF 的 `HKR` 在设备安装段里是适配器软件键，COM 类与 MFT 的全局位置在 `HKLM\SOFTWARE\Classes` 下；两个视图都在清单里 | 只删软件键；只删 `Classes` 下 | 注册片段的键与 `HKLM\SOFTWARE\Classes` 下的位置一一对应 |
| ICD 的值按文件名加路径判，不按值名逐字比 | `<GpuRoot>` 可变，值名有两种来源（`C:\rock5t\` 的工作目录与驱动库的包目录）；逐字比会遗漏旧的驱动库位置 | 按值名常量逐字比较 | `install-vulkan.ps1` 的注册位置；开发板读数里旧位置的值 |
| 空的 `Khronos\OpenCL` 与 `Khronos` 一并删 | 安装只计算变体时一并建出；值是 `REG_DWORD` 时键里没有别的条目，删空键恢复装前的状态 | 只删值，留下空键 | 开发板读数：两个视图的 `Khronos\OpenCL` 都是空键 |

## 留着的项目

- `C:\rock5t\` 下的文件：日志、备份与留档包都在这里，卸载后重装要用。
- 测试签名开关（`testsigning`）：关掉之后测试签名的驱动都不再加载，包括网卡，远程连接会断。
- 证书存储中的其他证书：仅删除本项目的测试证书；保留的驱动包仍使用它签名时也不删除。
- `DisableAutoAcpiPostDeivce`：显示路径的系统设置，删掉或改掉都没有可恢复的原值。
- 社区驱动包与服务：`rk3588nvme`、`Pl330DMA`、`rk3xi2c`、`rk3xgpio`、`rk3xi2sbus`、`csaudiork3x`、`if_re`、`es8316` 等 Provider 不是 `ROCK5T local` 的包；其中 `pl330dma` 的补丁版按签名者删，社区版留。
- 清单外的注册表条目：别的厂商在 `Khronos` 键下的值与子键、别的程序在 `OpenGLDrivers` 下的子键、测试 MFT 之外的 `CLSID` 与 `MediaFoundation\Transforms` 条目。残留报告写 `FOREIGN` 一行，带对象全名。
- Hyper-V 来宾里的副本：来宾自己的系统。
