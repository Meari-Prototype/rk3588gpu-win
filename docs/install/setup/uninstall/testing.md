# 完整卸载的测试

本文件说明卸载脚本的单测、电脑上的自测、开发板判据、开发板切片、判据汇总与验证记录。

- 文档号：`INS-SET-UNINS`。

## 离线校验规则

以下校验项用 AST 取出脚本里的纯函数，不读注册表、不调用 `pnputil`；输入是开发板实测的 `pnputil /enum-drivers` 整段原文、同一组读数里的服务、设备、文件值，以及 `driver\rk3588gpu.inf` 的原文（删除节与映射）。校验项在 `tools/test/cases/tools/10-uninstall.ps1`，由 `tools/test/test-tools.ps1` 按次序点源运行；`pnputil /enum-drivers` 的整段原文存放在 `tools/test/samples/uninstall/pnputil-enum-drivers.txt`。

| 项 | 输入 | 期望 |
|---|---|---|
| 解析 | `pnputil /enum-drivers` 的整段原文（198 个包） | 解析出的对象数与 `Published Name` 行数相同；抽五个包（GPU、虚拟显示器、补丁版 `pl330dma`、社区 NVMe、`WDKTestCert` 签的旧包）核对 `Published`、`Original`、`Provider`、`Class`、`Version`、`Signer` 六项 |
| 清单 | 上一项的解析结果与本项目签名者名 | 删 168 个、留 30 个；删除次序按组 1～9 不下降，第一项是虚拟显示器驱动包；读数里的 `pl330dma` 只有 10 个补丁版、没有社区版，版本最高的 `oem202.inf`（30.0.1123.2213）在留着表、原因写"驱动库里最后一个 pl330dma"，其余 9 个在删除表；Microsoft 的包全部在留着表；`rk3588nvme`、`rk3588tsadc` 与 `WDKTestCert` 签的三个旧包在留着表，原因写实际的 Provider |
| 清单：设想 | 只有一个 `ROCK5T local`、`Class Extension` 的 `rk3588idd-ext.inf` 包 | 删除表第一项，组 1 |
| 清单：设想 | 签名者为空的 `pl330dma`；签名者为 `WDKTestCert` 的 `pl330dma` | 留着，原因分别是 `signer unknown` 与 `third-party package (signer <名>)` |
| 证书 | 2026-12-22 SD 卡系统的读数：两个存储各有开发、发布两张证书，保留的 `dwcmshc.inf` 以开发证书签名 | 开发证书保留，原因写出 `oem8.inf dwcmshc.inf`，发布证书删除；计划末行仅计入待删除的 2 项；没有保留的包使用该证书时仍删除 |
| 设备节点 | `ROOT\DEVGEN\RK3588IDD`、`SWD\DEVGEN\RK3588IDD`、`SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0`（开发板实测的组件设备实例路径）、`ROOT\DISPLAY\0000` | 前三个匹配，最后一个不匹配 |
| 服务 | 键在且有一个在场设备用它；键在且没有在场设备用它；键不在 | 留并写出设备实例；删；不提 |
| 旧文件 | `drivers\UMDF\rk3588idd.dll` 在、没有服务指向；`drivers\rk3588gpu\` 里有 `mali_csffw.bin`、服务的 `ImagePath` 是 `\SystemRoot\System32\drivers\rk3588gpu.sys`；`drivers\rk3588nvme.sys` 由 `rk3588nvme` 的 `ImagePath` 用着；目录下有服务的 `ImagePath` 指向 | 删；删目录；留并写出服务；留 |
| 删除节 | `driver\rk3588gpu.inf` 全文；一份 `[Gpu_Device.NT]` 没有 `DelReg` 行、`[Hmft_Device_DelReg]` 在末尾的 INF | `[Hmft_Device_DelReg]` 的键按 INF 次序（个数按 INF 的实际内容数，不写死）；基础 INF 不再有 `[Mjpgdec_Device_DelReg]` 该节，MJPEG 解码 MFT 的键在卸载脚本的内置表里（表里 6 行：32 位视图那把父键另配它的 InprocServer32）；`[Gpu_Service_DelReg]` 的 `Parameters\FirmwarePath` 不在（那个 `HKR` 是服务键）；没被引用的节照样取出，注释与重复的键不算 |
| 映射 | 六行键与期望（离线映射用例输入） | 六行逐字相同 |
| 两份脚本的同名函数 | `install-gpu.ps1` 与 `uninstall-gpu.ps1` 里的 `Get-OpenClKhronosPlan`、`Get-KhronosKeyCleanup`、`Get-KhronosParentKeys`（AST 取出的函数原文） | 三个函数在两个脚本里各定义一次，两份逐字相同；`Get-KhronosParentKeys` 按两个视图的 `Vendors` 键给出 `OpenCL` 与 `Khronos` 两级，键名里没有 `Khronos` 一级时不给出上级 |
| 删除目标 | 一个 64 位键（`Classes\CLSID\{…}\InprocServer32`）、一个 `WOW6432Node` 键 | 各两项：适配器软件键下，加 64 位视图或 32 位视图 |
| 脚本内的表 | 脚本内的表与 `driver\rk3588gpu.inf` 的全部删除节 | `[Hmft_Device_DelReg]` 的 8 把键逐个出现在表里、相对次序相同，每把 COM 类父键前面另有它下面的 `…\InprocServer32`（本脚本逐键删除、不递归，见 reference.md 的「删除逐键、不递归」一条）；其后接 MJPEG 解码 MFT 的键（基础 INF 不再有 `[Mjpgdec_Device_DelReg]` 该节，这些键只在表里） |
| 测试 MFT | `hmftprobe.c` 的测试 CLSID | 八个键，两个视图各四把，叶键在前 |
| ICD 判定 | 开发板读数里的 Vulkan 值；驱动库位置的 `panfrost_icd*.json`；别家的 `nv-vk64.json`；`D:\` 下的同名文件；OpenCL 的三行 | 删、删、留、留；OpenCL 删、删、留 |
| 残留报告 | 一项删除失败、一项名字含 `panfrost` 的清单外值 | `LEFT` 一行带原因，`FOREIGN` 一行；`-DryRun` 不写 `LEFT` |
| 注册的计划行 | 虚拟显示器的键与一个 MFT 键 | 两行 `plan: remove HKLM\…`；末行 `DRYRUN: 2 object(s) would be removed` |
| 计划行 | 上一组的清单、一个设备、一张证书、一张 ACPI 表与一份 `-DryRun` 的残留报告 | 残留报告在前、计划在后；每个对象一行 `plan:` 或 `keep:`；末行 `DRYRUN: 175 object(s) would be removed` |
| 静态 | 脚本的 AST | `-DryRun` 在任何删除调用之前以 `exit 0` 结束；删除调用只有 `pnputil` 的 `/delete-driver`、`/remove-device`、`sc.exe delete`、`Remove-Item`、`Move-Item`、注册表与证书的删除方法；每个删除用清单里的对象；删除节的键在删包之前读；注册的删除只经 `regTargets`，都在 `try` 块里（异常经 `Add-RegistryFailure` 记 `WARN` 与失败，同一原因只写第一次，卸载继续）；不用 `DeleteSubKeyTree`；服务清单是八个名字，不含 `rk3588nvme` 与 `Pl330DMA` |
| 静态：残留报告 | 脚本的 AST | `-DryRun` 的分支里先调用 `Invoke-ResidualReport`、再打印计划（末行是 `DRYRUN`）；真实运行在删除与汇总之后调用一次；汇总有 `registry` 一行 |

- 静态核对按源码位置判定：删除调用要么在 `if ($DryRun) { exit 0 }` 之后，要么在仅从该位置之后调用的函数中（回退的证书处理、ACPI 表的移动、注册键的删除），函数套函数时一直查到顶层的调用点。把任意一条删除调用移到该判断之前，用例报出它的行号。

## 电脑自测

```
pwsh -NoProfile -File tools\uninstall-gpu.ps1 -DryRun -GpuRoot tmp\uninstall-dryrun\gpuroot
```

- 电脑上不是管理员：在建立目录之前以 `run as administrator` 结束，退出码 1，不留下 `GpuRoot` 目录。
- 管理员运行：先打印残留报告、再打印计划，不执行任何删除。电脑上没有本项目的包、设备、服务、旧文件与证书，各类写 `nothing to remove` 或 `none`，末行 `DRYRUN: <n> object(s) would be removed`。

## 开发板判据

在开发板上以管理员运行，不接显示器、不需要有人在场操作。第 2、3 步删掉本项目的全部驱动包与 ACPI 表，运行前先确认这块开发板可以清空重装。

1. 卸载演练：`C:\rock5t\gpu\tools\uninstall-gpu.ps1 -DryRun`。先打印残留报告、再打印计划；计划列出的驱动包、设备、注册键、服务、文件与开发板读数逐项对得上；没有任何删除；末行 `DRYRUN: <n> object(s) would be removed`。注册一段应列出 `HKLM\SOFTWARE\RK3588\VirtualMonitor` 与 `HKLM\SOFTWARE\Khronos\Vulkan\Drivers` 的旧位置值；MFT 的键与两个视图的 `OpenGLDrivers` 子键不在（读数里都没有）。
2. 完整卸载：`uninstall-gpu.ps1`，再按 `tools\board\reboot-wait.sh` 重启。结果：
   - `pnputil /enum-drivers` 里没有 `Provider Name` 为 `ROCK5T local` 的包；`pl330dma` 有社区版时只剩社区版，没有社区版时恰好留一个补丁版；三个 DMA 设备 `OK`。
   - 没有 `RK3588IDD` 的节点；`ACPI\RKCP3005\0` 等本项目的 ACPI 设备不再出现；`System32\ACPITABL.DAT` 不在，备份在 `<GpuRoot>\backup\`。
   - 服务清单里的服务键不在（在场设备仍在用的除外，日志写出实例）；两个视图的 `Khronos\Vulkan\Drivers`、`Khronos\OpenCL`、`SOFTWARE\RK3588` 都不在；别的厂商的值保持原样。
   - 再运行一次 `-DryRun`：驱动包、设备、服务、旧文件、证书、注册与 ACPI 表各类都没有 `plan:` 行（设备、服务、旧文件、注册各写 `none`，证书写 `none in Root or TrustedPublisher`，ACPI 表写 `not present`）；残留报告只有 `KEPT`（设计里列出的项目）与必要的 `FOREIGN`（别的厂商的值），`FOREIGN` 的行数与卸载之前相同；没有 `LEFT`。末行 `DRYRUN` 的总数不为 0：只计算变体的 OpenCL 一行总在计划里，`<GpuRoot>\vulkan\install-vulkan.ps1` 还在时 Vulkan 一行也在，两行都计入总数。
3. 重新安装：按[首次安装](../first-install/design.md)的顺序。`install-resident.ps1` 不放 ACPI 表：`System32\ACPITABL.DAT` 不在时它只在第 4 步写一行 `no C:\Windows\System32\ACPITABL.DAT: the GPU device does not exist without it; …`，汇总的 `acpi` 行写 `absent`，GPU 设备也就不会出现。
   1. 运行同一驱动包的 `install-gpu.ps1`：放表并把驱动放进驱动库，打印 `REBOOT REQUIRED`，末行 `RESULT: OK`。重启后 GPU 设备 `ACPI\RKCP3005\0` 出现，从驱动库绑定驱动。
   2. 运行同一驱动包的 `install-resident.ps1`。末行是 `RESULT: REBOOT PENDING (exit 3010)` 时重启，再运行一次，直到末行为 `RESULT: OK`。第一次运行通常要求重启：`install-gpu.ps1` 把 `DisableAutoAcpiPostDeivce` 写成 1，常驻安装写回 0，这个值只在开机时读。
   3. 结果：同一条命令加 `-DryRun`，`kmd`、`acpi`、`vmon` 与四个附属驱动各行都是 `skipped` 或 `same`（包里没有的附属驱动写 `not in the package`）；GPU 设备问题码 0、状态 `OK`，GPU 显示恢复；虚拟显示器以组件设备（实例路径 `SWD\DRIVERENUM\{<扩展 ID>}#RK3588IDD&…`）装上并启用，没有 `ROOT\` 开头的旧根设备。

## 开发板切片

上面三步写成同目录 [board-checks.psd1](board-checks.psd1) 的两个切片，由判据运行器 `tools/ci/board-run.ps1` 执行。两个切片都不出画面，不区分驱动包的档位（`Package = 'any'`）；按改动选判据文件时只看 `tools/uninstall-gpu.ps1`。

| 切片 | 改不改开发板 | 做什么 | 判据 |
|---|---|---|---|
| `dryrun` | 不改：只运行 `-DryRun`，卸载脚本只在 `<GpuRoot>\logs\` 下写自己的日志；不重启 | 第 1 步。运行包里的 `uninstall-gpu.ps1 -DryRun`，之后再读一次驱动库、虚拟显示器的设备节点与 ACPI 表，最后读 GPU 设备 | 退出码 0；残留报告的标题 `=== residual report` 在第一条 `plan:` 或 `keep:` 行之前，最后一个非空行是 `DRYRUN: <n> object(s) would be removed` 且 n 不小于 1；没有 `remove:`、`LEFT`、`FAILED:` 行；演练之后驱动库的包数（`pnputil /enum-drivers` 的 `Published Name` 行数）与虚拟显示器的设备节点数同脚本 `=== state` 一段写出的相同，`System32\ACPITABL.DAT` 仍在；GPU 设备问题码 0、状态 `OK`。计划里驱动包、设备、服务、注册、旧文件、ACPI 表、`keep:`、`FOREIGN`、`KEPT` 各类的行数只记录 |
| `full` | 改：删掉本项目的全部驱动包、设备、服务与注册，挪走 ACPI 表，三次整板重启后重新装上同一个驱动包 | 第 2、3 步。卸载前先演练一次留下计划与 `FOREIGN` 的行数；卸载、重启、逐类读一遍、再演练一次；`install-gpu.ps1`、重启、`install-resident.ps1`、重启、`install-resident.ps1`、`install-resident.ps1 -DryRun`；最后读 GPU 设备与虚拟显示器的设备节点 | 第 2、3 步写的结果逐项判：卸载退出码 0，没有 `FAILED:` 与 `LEFT`，写 `REBOOT REQUIRED`；重启之后 `Provider Name` 为 `ROCK5T local` 的包 0 个，`pl330dma` 有别的签名者的包时没有签名者为 `ROCK5T local driver test` 的包、没有时恰好留一个这样的包（`UNINS-PL330-RULE … ok=True`），三个 DMA 设备 `OK`，GPU 设备不在场，没有 `RK3588IDD` 节点，`ACPITABL.DAT` 不在而计划写的备份文件在，五把全局键（两个视图的 `Khronos\Vulkan\Drivers` 与 `Khronos\OpenCL`、`SOFTWARE\RK3588`）都不在；再演练时清单内各类没有 `plan:` 行、没有 `LEFT`、`FOREIGN` 行数与卸载前相同；`install-gpu.ps1` 末行 `RESULT: OK` 或 `RESULT: REBOOT PENDING (exit 3010)`；第一轮常驻安装 `RESULT: OK` 或 `RESULT: REBOOT PENDING (exit 3010)`，第二轮 `RESULT: OK`；演练各组件 `skipped` 或 `same`；GPU 设备问题码 0、状态 `OK`；虚拟显示器的组件设备在场、问题码 0、状态 `OK`，没有 `ROOT\` 开头的节点 |

- `full` 带 `Attended`，会删掉本项目的全部驱动包与 ACPI 表，不进入无人值守批次；运行前需确认操作影响，再经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module INS-SET-UNINS:full` 单独运行。
- `full` 要开发板上有已登录的控制台会话：卸载与两种安装以控制台用户的计划任务运行（`Session = 'console'`），与判据运行器的装包动作运行 `install-resident.ps1` 的做法相同；只读的步骤与演练经 ssh 运行。
- `full` 的第一轮常驻安装接受 `REBOOT PENDING`，之后总是重启一次。第一轮返回 `OK` 时这次重启多余，只多用几分钟。
- 测试表的其余设备（`ACPI\RKCP3007`、`RKCP3008`、`RKCP3009`）在重启之后只记录，不判：判定它们消失，要先知道固件自己的表里有没有同名的设备，没有出处。
- 判据运行器在每一步之前读内核日志 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` 的长度，文件不在时整次运行判 `INVALID`。卸载保留 `C:\rock5t\` 下的文件，GPU 驱动不在时这个文件仍在、长度不变。
- `{pkg}` 是运行开始时 GPU 设备在用的驱动版本对应的包目录。卸载不删 `C:\rock5t\drivers\`，重新安装用的就是这一份。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module INS-SET-UNINS[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/uninstall-gpu.ps1` | — |
| `dryrun` | 切片 | `INS-SET-UNINS:dryrun` | — |
| `full` | 切片 | `INS-SET-UNINS:full` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 无（电脑自测） | 单测组 `INS-SET-UNINS` 通过；`-DryRun` 在电脑上以非管理员运行，按预期拒绝，未留下目录 |
| 2026-11-26 | 无（电脑自测） | 注册的清理通过单测：删除节取 `driver\rk3588gpu.inf` 的 `[Hmft_Device_DelReg]`，映射、测试 MFT 与 ICD 判定按读数核对，残留报告输出 `LEFT` / `FOREIGN` / `KEPT`；工具自测末行 `all 440 tests passed, 2 skipped (product not found)` |
| 2026-11-26 | 无（电脑自测） | 验收修复：`-DryRun` 先打印残留报告、后打印计划，用 198 个包的读数按这个次序输出，末行 `DRYRUN: 175 object(s) would be removed`；注册键的删除包在 `try` 块里，异常经 `Add-RegistryFailure` 记 `WARN` 与失败后继续删服务、旧文件与 ACPI 表；保留行写出剩下的值名与子键名；`Get-OpenClKhronosPlan`、`Get-KhronosKeyCleanup`、`Get-KhronosParentKeys` 三个函数两份逐字相同；工具自测末行 `all 443 tests passed, 2 skipped (product not found)`；`doc-lint` 对三份文档 0 错误 |
| 2026-12-05 | 无（电脑自测） | 切片 `dryrun`、`full` 由判据库的 `Import-BoardSpec` 读入通过；只读的步骤按运行器生成的步骤脚本在电脑上运行，判定库按判据读出各行（电脑上非管理员，演练以 `run as administrator` 结束、次序行为 `False`，属预期）；工具自测末行 `all 452 tests passed, 25 skipped (product not found)`；开发板上两个切片都没有运行过 |
| 2026-12-08 | 30.0.1208.1934 | 开发板切片 `full` 通过：演练列出 13 项（`DRYRUN: 13 object(s) would be removed`），真删之后各注册键都是 `present=False`；卸载后重启核对残留，再装回驱动，整板共重启三次，最后 GPU 设备 `PNPPROB 0 OK`、版本 30.0.1208.1934。保留项与设计相同：`C:\rock5t\`、`DisableAutoAcpiPostDeivce`、测试签名。全程约 28 分钟，远超切片写的 60 秒预算 |
| 2026-12-08 | 30.0.1208.1934 | 开发板切片 `dryrun` 通过：先报残留、后报计划，没有删任何对象 |
| 2026-12-22 | 30.26.1222.1102（本地测试包，卸载脚本为修改后的版本） | SD 卡系统（Windows 11 26300.10251）上仅运行 `-DryRun`：开发证书在两个存储中都列为 `keep`，原因写出 4 个 `dwcmshc.inf`，末行 9 项；临时把发布证书加入 `Root` 后再次运行，仅增加删除发布证书的一行，末行 10 项。未执行实际卸载 |
| 2026-12-22 | 30.26.1222.1355（`-Release` 出的本地包） | 同一系统上执行完整卸载：退出码 0，用时不到 90 秒；删除 5 个驱动包、1 个虚拟显示器设备、3 个服务与 Vulkan 注册，移走 ACPI 表，各类 0 WARN；开发证书在两个存储中都保留。重启后驱动库中没有 `rk3588*` 包，三个服务与 `HKLM\SOFTWARE\Khronos` 都不在，GPU 设备不再出现；随后用同一个包重新安装成功，见[首次安装的测试](../first-install/testing.md#验证记录) |
| 2026-12-22 | 30.26.1222.1751（开发证书签名的本地包） | 同一系统上执行完整卸载：退出码 0，删除 5 个驱动包、1 个虚拟显示器设备、3 个服务，移走 ACPI 表，各类 0 WARN；两个社区音频驱动与其余第三方驱动保留，开发证书因仍有 6 个保留的驱动包用它签名而保留。重启后没有 `rk3588*` 包、服务、Khronos 注册与 GPU 设备，随后首次安装 `30.26.1222.1827` 成功 |
