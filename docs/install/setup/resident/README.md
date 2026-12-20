---
id: INS-SET-RES
title: 常驻安装与升级
paths:
  - tools/install-resident.ps1
  - tools/install-gpu.ps1
  - tools/resident-recover.ps1
  - idd/install-idd.ps1
---
# 常驻安装与升级

`install-resident.ps1` 用一条命令装长期 GPU 显示：GPU 内核驱动，含 D3D 用户态驱动与拒绝名单。装好后每次开机都由 GPU 内核驱动接管第一个口，dwm 在 Mali 上合成主桌面。

`-Display` 只接受 `gpu`（缺省）。给别的值时脚本报错退出，系统不改。

驱动包缺省带虚拟显示器驱动（`idd\`，用 `-NoIdd` 生成的包不带）。包里有它时，本入口把它装上或升级，新建的组件设备缺省启用；`-VirtualMonitor off` 停用、`on` 启用，不给时已在场的设备保持原状。升级时旧的 `ROOT\` / `SWD\` 根设备由组件设备取代。虚拟显示器这一步的细节见[安装选项](../../../virtual-display/config/install-options/README.md)。

新驱动包没有 `disp\`，旧显示路径（HDMI 显示驱动 `rk3588disp` 出图、虚拟显示器合成）已退役。从旧显示路径升级的开发板上如果还留着 `rk3588disp` 服务或 `ACPI\RKCP3006\1` 设备，本入口只停用它们：不装、不卸载、不删除。`RK3588IDD` 设备由第 6b 步装驱动并定终态；包不带 `idd\` 时只停用。

包里的 `ACPITABL.DAT` 与 `System32\ACPITABL.DAT` 不同时，本入口在 GPU 驱动核对通过后换表：先备份旧表，再复制新表，以 3010 结束并打印 `ACPI table replaced: reboot to apply`。表相同时不动，不因表多要一次重启。换表必须排在驱动之后：旧驱动遇到新表的六块显示内存资源会启动失败；新驱动在旧表上正常工作。

包里有 `hdmirx\` 时，本入口同时安装 HDMI 输入采集驱动 `rk3588hdmirx`（安装类 `Camera`，硬件 ID `ACPI\RKCP3008`）：`pnputil /add-driver hdmirx\rk3588hdmirx.inf /install`。测试 ACPI 表还没有生效时设备不存在，pnputil 只把包装进驱动库，不算失败；装上新表并重启后设备随包启动。结果写在汇总的 `hdmirx` 行。

包里有 `hdmirxaud\` 时，紧跟采集驱动安装 HDMI 输入音频驱动 `rk3588hdmirxaud`（安装类 `MEDIA`，硬件 ID `ACPI\RKCP3009`）：`pnputil /add-driver hdmirxaud\rk3588hdmirxaud.inf /install`。设备随测试 ACPI 表的 `HRXA` 节点出现，表未生效时同样只进驱动库，不算失败；结果写在汇总的 `hdmirxaud` 行。包里有 `pl330dma\` 时（构建给了 `-Pl330Dir`），安装补丁版 `pl330dma`：`pnputil /add-driver pl330dma\pl330dma.inf /install`；包里 INF 的版本高于社区的 `1.0.0.0`，pnputil 按驱动排名把三个 `ACPI\ARMH0330` 设备换到补丁版，正在使用的设备停不下来时旧绑定留到重启。退回社区版：`pnputil /delete-driver <oem#.inf> /uninstall` 删补丁版的包再重装社区的。结果写在汇总的 `pl330dma` 行。

包中有 `rk3xi2c\` 时，本入口在 `pl330dma` 之后安装补丁版 I2C 驱动。Windows 按驱动排名绑定在场的 `ACPI\RKCP3001\*` 控制器。结果写入 `rk3xi2c` 汇总行。补丁用途见 [I2C 控制器的补丁](../../../external/rockchip-windows-drivers/README.md#i2c-控制器的补丁)。

## 按组件安装

驱动包的 `build-info.txt` 给每个组件一个内容标识。本入口按开发板上的实装状态 `<GpuRoot>\installed-state.json` 判断 GPU 内核驱动、虚拟显示器与四个附属驱动装不装：本包的标识与记录相同、记录可用且设备正常时不装，汇总写 `skipped` 或 `same`；否则照装。设备在用版本的包目录仍在开发板上时，其中的标识另须与记录相同。ACPI 表仍按文件哈希比较。

只按排名安装的 `rk3xi2c` 另有一条：设备在用版本的包目录已不在、依据只有记录时，还要本包 INF 的版本不高于设备在用的版本，更高时安装会把控制器换到本包，照装；包目录在场且标识相同时按内容判，本包版本更高也不装。`tools/build.ps1` 按包版本给 INF 盖章，每个新包的 INF 版本都更高；正常升级时设备在用版本的包目录受回收保护，仍在开发板上，内容未变的 `rk3xi2c` 判 `same`。

- 每个组件开始安装之前与装完之后各写一次实装状态，先写临时文件并刷盘再改名替换。装包中途蓝屏后用同一个包再运行，记为装完的组件跳过，其余组件补装。
- 开发板上没有 `installed-state.json` 时，除 ACPI 表外的各组件都安装，包括虚拟显示器。
- GPU 内核驱动另核随它装的细分组件行与 OpenCL 注册：细分行在本包、记录与包目录里都写 `not-in-package` 才算相同；GPU 软件键的 `OpenCLDriverName`、`OpenCLDriverNameWow` 与本包不符时照装。
- 同一时间只允许一个运行修改设备与实装状态：运行时持有系统命名互斥体 `Global\rock5t-install-resident`。
- 加 `-Force`（别名 `-ForceAll`）时，GPU 内核驱动、虚拟显示器与四个附属驱动都安装，不按"同一个包已在运行"或内容标识跳过。ACPI 表仍按文件哈希比较，与系统的表相同时不换。

- 第一次运行（板上没有 `installed-state.json`）会安装除 ACPI 表外的各组件，包含虚拟显示器；装虚拟显示器时若触发 NVMe 驱动中断风暴蓝屏（`0x133`），等系统回到 Windows 后用同一个包再次运行 `install-resident.ps1` 即可：已记为装完的组件判 `skipped` 或 `same`，记为 `installing` 与尚未开始的组件自动补装。不要因 GPU 内核驱动已显示新版而跳过重跑。
- 在电脑上预演哪些组件会判 `same`：`pwsh -NoProfile -File out\<时间>\install-resident.ps1 -DryRun -CompareWith out\<上一个包>\build-info.txt`（`-CompareWith` 也接受 `installed-state.json`）。

判断规则见 [design.md](design.md#按组件判断与实装状态)，文件结构见 [reference.md](reference.md#实装状态文件)。

## 职责

- 负责：核包、按内容标识与实装状态判断各组件装不装并记下结果、装或跳过 GPU 内核驱动、换 ACPI 表、核 D3D 用户态驱动注册与拒绝名单、停用旧显示路径留下的设备、拷工具、清理 D3D 用户态驱动日志。
- 不负责：生成驱动包、单个变体的 pnputil 流程、不卸驱动的恢复开关、旧显示路径的驱动本体。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 八步编排 | `INS-SET-RES-STEPS` | 执行八个主步骤与 6b 至 6f，写十一行汇总，决定失败后停在哪 | `tools/install-resident.ps1` 的顶层流程与 `Write-Results`、`Get-InfVersion`、`Set-GpuDisplayOn`、`Restore-PostSwitch`、`Clear-UmdLogs` |
| 同包判定与旧显示路径对象 | `INS-SET-RES-SKIP` | 判设备是否已是本包，识别件式与 D3D 用户态驱动注册；把旧服务与设备分成不存在、已停用、启用三种状态并停用 | 件式识别（`$UmdFiles`、`$UmdWowName`）、`Get-Store`、`Get-StoreDir`、`Test-SameFiles`、`Get-Current`、`Test-UmdReg`、`Remove-OldPackages`、`Get-StaleUmdNote`、`Get-DisplayOffState`、`Get-DisplayDeviceState`、`Get-ServiceStart`、`Set-DisplayOff`、`Stop-OldDisplays` |
| 重启判定 | `INS-SET-RES-PLAN` | 判设备要不要重启、系统要不要重启，写结果行 `hotupdate` | `Get-KernelStartOkMark`、`Get-StartOkReadPlan`、`Get-StartOkFileCount`、`Get-KernelStartOkCount`、`Get-HotUpdatePlan`、`Format-HotUpdateRow`、`Restart-GpuDevice` |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `tools/install-resident.ps1` | 本模块入口，编排步骤并汇总结果 |
| `tools/install-gpu.ps1` | 装 wddm 变体、核整包；`-SsdtOnly -SsdtReplace` 换 ACPI 表 |
| `tools/resident-recover.ps1` | 写回拒绝名单；`-Mode umd-on` 由第 5 步调用 |
| `idd/install-idd.ps1` | 第 6b 步调它装或升级虚拟显示器驱动 |

## 做什么

| 场景 | 脚本的动作 | 判据 |
|---|---|---|
| 首次安装、覆盖升级 | 核包；GPU 驱动与 D3D 用户态驱动不同的重装，相同的跳过；装成后停用旧路径留下的设备，把 `GpuDisplay` 写成 1、`DisableAutoAcpiPostDeivce` 写成 0；设备要不要再重启一次按驱动版本与内核日志判断 | 汇总逐行 `installed` / `skipped` / `left off`，`hotupdate` 行写这次要不要重启系统，末行 `RESULT: OK`；`DisableAutoAcpiPostDeivce` 装前的值不再单独要求 3010（`install-gpu` 在 add-driver 之前已核到目标值） |
| 同版本再次运行 | 实装状态记着本包版本的组件已装完时，`kmd` 与其余组件跳过；两个开关再确认一遍；已停用的设备不动；包里的表与系统相同时 `acpi` 行写 `same` | `kmd` 行 `skipped (already <版本>)`，`displays` 行列出旧对象或 `none present`；新表上 HDMI 显示设备写 `absent` |
| 包里的 ACPI 表与系统不同 | GPU 驱动核对通过后调 `install-gpu.ps1 -SsdtOnly -SsdtReplace`：旧表备份到 `<GpuRoot>\backup\<时间>\ACPITABL.DAT`，换上新表；脚本以 3010 结束并打印 `ACPI table replaced: reboot to apply` | `acpi` 行 `replaced (reboot to apply)`；表相同为 `same (already the package table)`；驱动未核对通过时为 `differs, not replaced (run this command again after the reboot)` |
| 从旧显示路径升级的开发板第一次装新包 | GPU 驱动按常规装；装成后先停用 `rk3588disp` 的 `ACPI\RKCP3006\1`，再写两个开关；旧显示设备停得住才重启 GPU 设备，停不住只以 3010 结束。包带 `idd\` 时 `RK3588IDD` 不在这一步停，由虚拟显示器步骤定终态 | `displays` 行 `left off (rk3588disp Start ...)`；设备问题码 22，或 HDMI 显示设备 32 + 服务 `Start` 4；停不住时 `kmd` 行带 `REBOOT PENDING (the HDMI display device is still enabled)` |
| 包带 `idd\`（缺省）：装或升级虚拟显示器 | `install-idd.ps1` 把组件驱动放进驱动库，再把扩展 INF 装到 GPU 设备（`ACPI\RKCP3005`）上；系统建出组件设备（硬件 ID `SWC\RKCP3005_RK3588IDD`，实例路径 `SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...`，开发板实测 `SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0`）并装上组件驱动。扩展 INF 装上后先等 30 秒，再对 GPU 设备的子树重新枚举一次并再等 30 秒；仍没有组件设备时不迁移、旧根设备保留，`install-idd.ps1` 回 3010。组件设备在场且停用用 `-DriverOnly` 换驱动；在场且启用原地升级；只有旧根设备时先建组件设备再删旧节点。终态：`-VirtualMonitor on` 启用、`off` 停用、不给时新建的启用、已在场的保持原状 | `vmon` 行 `installed <版本>, enabled`、`driver <版本>, disabled`，有迁移时另带 `migrated from <旧实例> (disabled)`；启用或停用后设备问题码分别是非 22 与 22，停不回 22 即失败；GPU 设备不在或不是 `OK` 时这一步失败；等不到组件设备时 `vmon` 行写 `REBOOT PENDING (install-idd exit 3010: the component device is not created yet)`，结果是要重启，不是失败 |
| 板上第一次运行（没有 `installed-state.json`） | 除 ACPI 表外的各组件都安装，包括虚拟显示器；各组件开始与装完时写实装状态 | 第 1 步一行 `installed state <路径>: none yet: ...`；各组件一行 `content <组件>: to install (<原因>)`，原因多为 `no record for <组件> in installed-state.json (none before this run)` |
| 装包中途中断（蓝屏、被结束）后再运行 | 同一个包再运行：记为装完的组件跳过，记为 `installing` 与尚未开始的组件补装 | 第 1 步 `installed state` 一行写 `last run: package <版本>, in-progress (it did not finish: ...)`；中断时正在装的组件一行 `content <组件>: to install (... started installing <组件> and recorded no end (the run was interrupted))` |
| 另一个 `install-resident.ps1` 正在运行 | 不做任何修改 | `ERROR: another install-resident.ps1 is running (mutex Global\rock5t-install-resident is held); nothing was changed.`，退出码 1 |
| 降级到旧版本包 | 同一个入口。驱动没换到给定包时 `install-gpu.ps1` 强制绑定；本脚本重启设备并核对版本 | `kmd` 行 `installed <版本>, device restarted` |
| 包带 `hdmirx\`：安装 HDMI 输入采集驱动 | `pnputil /add-driver hdmirx\rk3588hdmirx.inf /install`；设备 `ACPI\RKCP3008` 不存在（新表未生效）时只进驱动库，不算失败。包不带 `hdmirx\` 时只报告 | `hdmirx` 行 `installed <版本>, device started`、`installed <版本>, driver store only (device not present)` 或 `not in the package`；`pnputil` 回 3010 也计入重启原因 |
| 包带 `hdmirxaud\`：安装 HDMI 输入音频驱动（紧跟采集驱动） | `pnputil /add-driver hdmirxaud\rk3588hdmirxaud.inf /install`；设备 `ACPI\RKCP3009`（测试表的 `HRXA` 节点）不存在时只进驱动库，不算失败。包不带 `hdmirxaud\` 时只报告 | `hdmirxaud` 行 `installed <版本>, device started`、`installed <版本>, driver store only (device not present)` 或 `not in the package`；`pnputil` 回 3010 也计入重启原因 |
| 包带 `pl330dma\`：安装补丁版 `pl330dma` | `pnputil /add-driver pl330dma\pl330dma.inf /install`；按驱动排名替换三个 `ACPI\ARMH0330` 设备上的社区驱动，正在使用的设备停不下来时旧绑定留到重启。包不带 `pl330dma\` 时只报告 | `pl330dma` 行 `installed <版本>, N of 3 device(s) OK`、`same (nothing to update; …)` 或 `not in the package`；`pnputil` 回 3010 也计入重启原因 |
| 包带 `rk3xi2c\` | `pnputil /add-driver rk3xi2c\rk3xi2c.inf /install` 按 Windows 驱动排名安装。脚本核对各在场 I2C 控制器的版本和 INF；控制器用的版本比包内版本新时（装旧包）照实保留，不强制降级 | `rk3xi2c` 行：控制器都已装上时为 `installed <版本>, N of M device(s) OK`；有保留时为 `kept <设备的版本> (newer than the package <包内版本>, ranked install), N of M device(s) OK`。全部控制器都有保留时不要求重启（`pnputil` 返回 3010 也不记重启原因）；只有一部分控制器被保留、其余已换到包内版本且 `pnputil` 返回 3010 时，行里写 `REBOOT PENDING` 并计入重启原因，继续后续步骤；仍有控制器没有切换时同样写 `REBOOT PENDING` |
| 从计算变体切过来 | 同一个入口，装 wddm 变体。设备类在装包时从 `ComputeAccelerator` 切换为 `Display`，重启后生效，重启前问题码 43 是预期现象；`install-gpu.ps1` 核对设备已绑定到本包后返回 3010。本入口不判失败：`DisableAutoAcpiPostDeivce` 写成 0，两个开关、停用旧显示设备、ACPI 表、虚拟显示器、拷工具、清理 D3D 用户态驱动日志各步都执行完；重启后由 dwm 在 Mali 上合成 | `kmd` 行 `installed <版本>, REBOOT PENDING (device class ComputeAccelerator -> Display)`；`vmon` 行有结果；末行 `RESULT: REBOOT PENDING (exit 3010)`，退出码 3010；重启后 GPU 设备类为 `Display` |

步骤的顺序、跳过条件与失败后停在哪，见 [design.md](design.md)；参数、汇总行与日志行见 [reference.md](reference.md)；`-VirtualMonitor` 参数与 `vmon` 汇总行的语义见[安装选项](../../../virtual-display/config/install-options/README.md)。

## 降级到旧版本包

版本号的第一段是 WDDM 版本号（见[构建的参数与判读](../../package/build/reference.md)），`30.0.` 开头的包比此前所有包都大：装回任何旧包都是降级。

- 降级走同一个入口，不需要另给强制开关。`install-gpu.ps1` 先 `pnputil /add-driver <inf> /install`，设备仍停在别的包上时用 `UpdateDriverForPlugAndPlayDevicesW` 带 `INSTALLFLAG_FORCE` 绑到给定的包；本脚本随后重启设备，核对 `DEVPKEY_Device_DriverVersion` 等于旧包的 `DriverVer`，不相等就判失败。
- 驱动库里新包的 INF 由 `install-gpu.ps1` 的删包一步删掉（第 3g 步）：删的是同一变体（同类、同 INF 文件名）里除本包以外的包，其它变体留在库里供显式切换。本脚本调它时一律带 `-DriverOnly -NoRestart`，那一趟只跳过装后核对，不改变删包的条件——驱动步要求重启（`pnputil` 回 3010、强制更新要重启）时仍然删。
- 第 3g 步只有三种情形不删：装包那一步抛异常（写 `older packages kept (the install step failed)`）、`$rebootPending` 为真、设备没有换成给定的包（`$confirmed` 为假，写 `older packages kept (the new one is not confirmed running)`）。`$rebootPending` 由驱动步置真的两处都排在 `-NoRestart` 捷径之前，带 `-NoRestart` 也照样置：一处是换变体时的形态互换判定（`Get-ClassSwitchDecision` 判成要重启，设备类从 `ComputeAccelerator` 换成 `Display`），一处是 KMDF 分支发现旧映像还在运行（版本不符，或读不到运行版本而驱动步要过重启）。这两种情形都不删包；同变体的常驻升级既不换类、也不进 KMDF 分支，才删得掉。（换 ACPI 表是另一趟 `-SsdtOnly -SsdtReplace`，那一趟不运行驱动那一步，没有第 3g 步。）
- 装包抛异常、或设备没换成给定的包时新包的 INF 会留着。按设备状态处理之后，再运行一次本脚本：它按"已是本包"跳过安装，并在这一分支里删掉驱动库里其余 `rk3588gpu.inf` 包（`Remove-OldPackages`，只在这种跳过时调用）。也可以直接 `pnputil /enum-drivers` 找到那一份，`pnputil /delete-driver oem<编号>.inf` 删掉。

### 退回社区 I2C 驱动

用 `pnputil /enum-drivers` 查找原始文件名为 `rk3xi2c.inf` 的驱动包。按补丁版的 INF 版本确认其发布名称。用管理员权限运行 `pnputil /delete-driver <补丁版的 oemN.inf> /uninstall`，然后按提示重启。需要时重新安装社区驱动包。

## 两个开关

| 值 | 谁读 | 写成什么 |
|---|---|---|
| `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\GpuDisplay` | GPU 内核驱动在 `DriverEntry` 读一次（`driver/dispout_core.c`） | 1。驱动缺省 1；写 0 仍能关，排查用 |
| `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\DisableAutoAcpiPostDeivce` | 系统在设备启动（`DpiAddDevice`）时读一次 | 0。系统把本适配器选为开机显示设备，不再多一台"微软基本显示" |

`install-gpu.ps1` 的 wddm 分支按 `Parameters\GpuDisplay` 判 `DisableAutoAcpiPostDeivce` 的目标值：显示配置（`GpuDisplay` 非 0，缺省）要 0，render-only 才要 1。长期 GPU 显示是显示配置。升级时 add-driver 自己那次设备启动里本适配器被记成 POST 设备，dxgkrnl 在同一次启动里撤销基本显示回退，不需要为它再重启一次设备。本脚本在 `install-gpu` 返回后（成功或失败都算）仍写回 0 并刷盘，清掉旧版本脚本或中途中断留下的 1；任何一步抛错时 `catch` 里再写一次。写回用可写方式打开键（`RegistryKey.SetValue`）再 `Flush`：只读打开的键上写值会返回 `Attempted to perform an unauthorized operation.`

两个值都在设备启动或 `DriverEntry` 时读，不需要重启系统就能让新值生效：`GpuDisplay` 改过时本入口重启一次设备；`DisableAutoAcpiPostDeivce` 由系统在设备启动（`DpiAddDevice`）时读，`install-gpu.ps1` 在 `add-driver` 之前就把它核到目标值；装前是 1 时升级也只伴随 `add-driver` 那一次设备重启，不再报 `REBOOT PENDING`。旧版 `install-gpu` 没在设备启动之前核到 0、或同包跳过且没有设备重启时，这个 0 才要等下次启动。驱动这一步返回 3010 时脚本以 3010 结束；同包再次运行时只确认值，设备不动（`GpuDisplay` 改过的那一次除外）。

## 结果行 hotupdate

`add-driver /install` 自己会把设备重新启动一次，本入口不再一律重启设备。汇总多一行 `hotupdate`，写这次要不要重启系统：

```
  hotupdate no-reboot (version <版本> and start device: OK 41 -> 42)
  hotupdate reboot (the ACPI table was replaced and the system reads it at boot)
```

判据是设备报告的驱动版本与 `<GpuRoot>\logs\rk3588gpu-kernel.log` 里 `start device: OK` 的条数：两者都说明新镜像已经载入时不再重启设备；`GpuDisplay` 改过时重启一次设备。仍要重启系统的情形有 `install-gpu.ps1` 回 3010、旧显示设备还有一台停不住、`pnputil /restart-device` 回 3010、同包跳过且装前 `DisableAutoAcpiPostDeivce` 不是 0 又没有设备重启、换了 ACPI 表、`resident-recover.ps1` 回 3010、`install-idd.ps1` 回 3010。判据与不重启系统换包的整条流程见[热更新流程与检查](../../hot-update/procedure/README.md)。

## 旧显示路径留下的对象

从旧显示路径升级的开发板上还留着三类对象。本入口只读它们，再按下面的判据停用：

| 对象 | 读什么 | 脚本做什么 |
|---|---|---|
| `ACPI\RKCP3006\1` | `Get-PnpDevice` 的 `Present`、`Status`、`ConfigManagerErrorCode` | `Present` 为 False 或问题码 45 → 不存在，不动；问题码 22，或 32 且 `rk3588disp` 的 `Start` = 4 → 已停用，不动；否则 `pnputil /disable-device`。停不掉（系统关键设备）时把服务的 `Start` 写成 4 |
| `rk3588disp` 服务 | `Start` | 只在设备停不掉时改写成 4，下次开机不启动旧驱动；新表没有这个设备时只报告 |
| `ROOT\DEVGEN\RK3588IDD`、`SWD\DEVGEN\RK3588IDD`、`SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...` | `Present`、`Status`、`ConfigManagerErrorCode` | 包带 `idd\` 时不停，交给虚拟显示器步骤装驱动、迁移旧根设备并定终态；包不带时在场的每个节点各停用一次，问题码 22 的不动，不在场的节点（`Present` 为 False 或问题码 45）不动 |

新 ACPI 表删掉了 `DSP0`，新表上 `ACPI\RKCP3006\1` 不存在。PnP 里可能还留着它的一条不在场记录：`Get-PnpDevice` 照样返回对象，`Present` 为 False，`Status` 为 `Unknown`，问题码 45（`CM_PROB_PHANTOM`）。开发板实测：升级到新表后第 2 步的 `old display path` 行就输出这条记录。

脚本把这种记录也按不存在处理，不调 `pnputil`。对它停用只会返回 `exit 1167`（`The device is not connected`）。判断由 `Get-DisplayDeviceState` 统一做，第 2 步、第 6 步和汇总用同一个结果。

新表上同包再次运行、`rk3588disp` 服务键还在（`Start` 4）时，第 2 步、第 6 步和汇总的输出原文如下。后两行由电脑上的单元测试按原文核对；第 2 步那行用同一个函数给出的括号内文字。三行都未经开发板验证：

```
  old display path: rk3588disp service Start 4; ACPI\RKCP3006\1 absent (normal on the new ACPI table: no DSP0 / RKCP3006 node; not-present PnP record: Present False, status Unknown, problem 45 = CM_PROB_PHANTOM)
  disp ACPI\RKCP3006\1: absent (not-present PnP record: Present False, status Unknown, problem 45 = CM_PROB_PHANTOM), nothing to disable
  displays  left off (rk3588disp Start 4, ACPI\RKCP3006\1 absent)
```

- 连不在场记录也没有时，第 2 步打 `absent (normal on the new ACPI table: no DSP0 / RKCP3006 node)`。
- 服务和设备都没有时，`displays` 行写 `none present (nothing to stop)`。
- 以上几种都不判失败。

## 前提

- 开发板上用 PowerShell 7 和管理员权限运行；`-DryRun` 例外，它不需要管理员，也不改系统。
- 驱动包目录要有 `install-gpu.ps1`、`resident-recover.ps1`、`wddm\rk3588gpu.inf`、UMD 各件、`wddm\rk_umd_deny.txt` 与 `ACPITABL.DAT`；缺一件就报错停下，系统不改。`disp\` 不要求。`idd\` 可有可无：有就装虚拟显示器，没有就只报告；但给 `-VirtualMonitor` 时必须有。
- 脚本不自己重启。需要重启时它以退出码 3010 结束，并提示重启开发板进入 Windows。
- 系统没有表时只警告，处理办法见[首次安装](../first-install/README.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 驱动包的生成、签名与目录结构 | [构建](../../package/build/README.md)、[签名](../../package/signing/README.md) |
| INF 装了什么、D3D 用户态驱动的注册值、拒绝名单文件的来源 | [INF 与注册](../../package/inf/README.md) |
| 把 ACPI 表放进系统、腾出 ACPI 表 | [GPU 设备节点](../../acpi/gpu-node/README.md)、[首次安装](../first-install/README.md) |
| 单个驱动变体的 pnputil 流程、强制绑定、核对与回退 | [首次安装](../first-install/README.md) |
| 不卸载驱动的开关（停用虚拟显示器、拒绝名单） | [恢复脚本](../recovery/README.md) |
| 拒绝名单的语义、内置放行 | [拒绝名单](../../../d3d-umd/loading/allowlist/README.md) |

## 依赖

- 依赖：[首次安装](../first-install/README.md) 里的 `install-gpu.ps1`、[恢复脚本](../recovery/README.md) 里的 `resident-recover.ps1`、[安装选项](../../../virtual-display/config/install-options/README.md) 里的 `install-idd.ps1`。
- 被依赖：开发板日常装包与回归都从本入口开始；回归前要装的包由它装。
- 组件行由[构建与打包](../../package/build/README.md)的 `tools/build.ps1` 写入 `build-info.txt`。
- 本入口把 `install-resident.ps1` 与 `resident-recover.ps1` 拷到 `<GpuRoot>\tools\`，失败时打印的恢复命令就是那一份。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| `README.md` | 职责、组成、前提、边界、依赖 |
| [design.md](design.md) | 八步、同包判定、按组件判断与实装状态、重启判定、旧显示设备、失败后落在哪、设计选择 |
| [reference.md](reference.md) | 参数、退出码、汇总行、实装状态文件、日志行、调用的子脚本 |
| [testing.md](testing.md) | 离线校验规则、开发板测试步骤、验证记录 |
| [troubleshooting.md](troubleshooting.md) | 现象、原因、怎么查、处理 |

## 术语

| 术语 | 指代 |
|---|---|
| 常驻配置 | GPU 内核驱动（含 D3D 用户态驱动与拒绝名单）装好、每次开机都走长期 GPU 显示 |
| 长期 GPU 显示 | `Parameters\GpuDisplay` = 1、`DisableAutoAcpiPostDeivce` = 0；每次开机都由 GPU 内核驱动出画面 |
| 旧路径 | 已退役的旧显示路径：HDMI 显示驱动出画面、虚拟显示器合成主桌面 |
| 同包 | 设备在用的组件与本驱动包的版本、关键文件哈希都相同；GPU 内核驱动另要注册正确、实装状态记着本包版本的 `kmd` 已装完 |
| 内容标识 | `build-info.txt` 组件行里的 16 位十六进制值，由组件的源码、包内文件与构建选项计算得出；标识相同说明组件除版本号外相同 |
| 实装状态 | `<GpuRoot>\installed-state.json`，记每个组件最近一次的结果、内容标识与设备在用的驱动版本 |
| 件式 | 驱动包里 D3D 用户态驱动文件的套数：单件式、三件式、四件式 |
| 换表 | 包里的 `ACPITABL.DAT` 与系统的不同时，备份旧表后换上新表；表在开机时生效 |
| 3010 | pnputil 表示需要重启的退出码；本入口原样上报 |
