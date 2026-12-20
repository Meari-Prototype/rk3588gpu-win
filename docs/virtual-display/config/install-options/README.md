---
id: VDP-CFG-INST
title: 安装选项
paths:
  - tools/build.ps1
  - idd/rk3588idd.inf
  - idd/rk3588idd-ext.inf
  - tools/install-resident.ps1
  - idd/install-idd.ps1
  - idd/vmon-config.ps1
---
# 安装选项

本模块管虚拟显示器怎么进驱动包、怎么随常驻安装装上：驱动包缺省带它，新建的设备缺省启用，用户在设备管理器里启用或停用。

## 职责

- 负责：把虚拟显示器驱动打进驱动包的 `idd\` 子目录；用扩展 INF 在 GPU 设备下声明这个软件组件；常驻安装的第 6b 步按设备起点装或升级、把旧的根设备迁走；`-VirtualMonitor on|off` 决定终态。
- 不负责：设备启用后什么时候报告显示器，归[启用策略](../policy/README.md)；分辨率与 EDID，归[模式配置](../modes/README.md)。
- 不负责：装包、升级与回归的整个流程，归[常驻安装与升级](../../../install/setup/resident/README.md)。

## 进包

- `tools\build.ps1` 缺省调用 `idd\build.ps1`（同一版本号），把它的整包原样拷进驱动包的 `idd\` 子目录；给 `-NoIdd` 才不带。`idd\` 有自己的 `SHA256SUMS`，不进包根清单。
- INF 里的设备名是 `RK3588 Virtual Monitor`（设备管理器显示的名字）。
- 驱动包的构建流程与 `idd\` 目录内容见[构建与打包](../../../install/package/build/README.md)。

| 项目 | 内容 |
|---|---|
| 驱动类型 | UMDF 2.25 用户态驱动，IddCx 1.10（最低要求 1.4）。宿主进程为 `WUDFHost.exe`。 |
| 硬件 ID | `SWC\RKCP3005_RK3588IDD`。设备是 GPU 设备（`ACPI\RKCP3005`）的软件组件：扩展 INF `rk3588idd-ext.inf` 用 `AddComponent` 声明它，系统建出一个软件枚举的子设备，组件驱动 INF `rk3588idd.inf` 装在这个子设备上。硬件 ID 不是实例路径：子设备的实例路径形如 `SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...`，开发板实测 `SWD\DRIVERENUM\{8CC465C6-AEE6-569B-90B6-1669D88B2957}#RK3588IDD&3&2D6B397F&0`（花括号里是扩展 INF 的 `ExtensionId`）。 |
| 设备来源 | GPU 设备启动后由系统按扩展 INF 建出；GPU 设备不启动时组件设备不工作。不再用 `devgen` 建根设备。 |
| 设备名 | `RK3588 Virtual Monitor`。 |
| 驱动文件位置 | 驱动库目录：INF 用 `UMDriverCopy = 13` 把 `rk3588idd.dll` 装进驱动库，`ServiceBinary = %13%\rk3588idd.dll` 从驱动库载入，目录为 `C:\Windows\System32\DriverStore\FileRepository\rk3588idd.inf_arm64_*\`。 |

- 从旧版本升级时，旧位置 `C:\Windows\System32\drivers\UMDF\rk3588idd.dll` 的副本不再被载入，系统不删它；完整卸载时删除。

### 单独构建

```
pwsh -NoProfile -File idd\build.ps1 [-Version a.b.c.d]
```

结果：输出在 `idd\out\<时间>\`，末行为 `output: <目录>`。

- 输出内容：`idd\` 下的 `rk3588idd.dll`、两份 INF（`rk3588idd.inf` 与 `rk3588idd-ext.inf`）、两份签名的 `.cat`；4 个脚本（`install-idd.ps1`、`uninstall-idd.ps1`、`ccd-topo.ps1`、`vmon-config.ps1`）；测试证书；`build-info.txt`；`SHA256SUMS`。
- 编译选项为 ARM64 Release、`/W4 /WX`。链接 `gdi32.lib`、`OneCoreUAP.lib`、`avrt.lib`。
- `build-info.txt` 第一行写这个包的形态：1 个适配器、1～4 台显示器（连接器号等于槽位 0～3）、28 项模式表且 `Mode` 是首选模式；同一行还写三个值在设备硬件键、每 2 秒重读一次。

## 常驻安装时的动作

`install-resident.ps1` 检测到包里有 `idd\` 时，第 6b 步装或升级虚拟显示器。装法按设备的起点决定：

| 起点 | 装法 | 装完的状态 |
|---|---|---|
| 设备不在 | `install-idd.ps1` 把组件驱动放进驱动库，再把扩展 INF 装到 GPU 设备上；系统建出组件设备并装上组件驱动 | 启用（新建的组件设备先是启用的） |
| 组件设备在场且停用（问题码 22） | `install-idd.ps1 -DriverOnly`：只换驱动，不启用、不重启 | 停用 |
| 组件设备在场且启用 | `install-idd.ps1`：原地覆盖升级 | 启用 |
| 只有旧根设备（`ROOT\DEVGEN\RK3588IDD` 一类） | `install-idd.ps1` 先建组件设备，再用 `pnputil /remove-device` 删旧根设备 | 按旧根设备的状态：停用的仍停用，启用的仍启用 |

终态由 `-VirtualMonitor` 参数决定：

| `-VirtualMonitor` | 终态 |
|---|---|
| `on` | 启用（停着的设备调一次 `pnputil /enable-device`）。 |
| `off` | 停用（调一次 `pnputil /disable-device`，停不回问题码 22 即失败）。 |
| 不给 | 新建的设备启用；已在场的保持原状，已启用的不停、停着的仍停；只有旧根设备时取旧根设备的状态。 |

- 各起点怎么处理都会打进安装日志；`-DryRun` 把它们列成计划，覆盖各起点与 `-VirtualMonitor` 的三种取值。设备不在时计划写 `no device -> ...`。
- 迁移时先建组件设备、再删旧根设备：中途失败时至少还有一个虚拟显示器。删旧根设备的每个实例写一行 `migrated from <实例> (<enabled|disabled>)`。
- 汇总多一行 `vmon`，例如 `installed <版本>, enabled` 或 `driver <版本>, disabled, migrated from ROOT\DEVGEN\RK3588IDD (disabled)`。
- 包不带 `idd\`（用 `-NoIdd` 生成的包）时第 6b 步只报告不装；此时给 `-VirtualMonitor` 会被拒。

## 开发板脚本

- `install-idd.ps1` 把包根的 `vmon-config.ps1` 拷到 `C:\rock5t\idd\`，内容相同就不重写。
- 这个脚本在开发板上改 `Presence`、`Count`、`Mode`，并等驱动确认生效。参数、`RESULT` 行与退出码见[运行时生效](../runtime-apply/README.md)的"板上脚本"。
- 它不随卸载删除：卸载只删设备与驱动包，脚本留在原处，重新装包覆盖成新的一份。

## 单独安装与卸载

在开发板上以管理员身份运行 `install-idd.ps1`：

| 参数 | 作用 |
|---|---|
| `-VirtualMonitor on`、`-VirtualMonitor off` | 迁移后组件设备的终态；不给时取旧根设备的状态，没有旧设备时保持原状。 |
| `-DriverOnly` | 组件设备已在场时只换驱动，设备保持停用。 |
| `-NoSetRenderAdapter`、`-UseSystemBuffer` | 把同名开关写为 1（见"设备软件键"）。 |
| `-PrimaryOnly` | 安装后切换到"只保留虚拟显示器"。只能在会话 1 中使用。 |
| `-DryRun` | 只打印步骤，不修改系统。 |

- 装法：先把 `idd\rk3588idd.inf` 加进驱动库，再把 `idd\rk3588idd-ext.inf` 装到 GPU 设备上；系统建出组件设备并装上组件驱动。GPU 设备不在、或不是 `OK` 时脚本拒绝安装并写出它的状态。
- 卸载：运行 `uninstall-idd.ps1`。它删全部 `RK3588IDD` 节点（旧根设备与组件设备），再删两份驱动包（先扩展包、再组件驱动包）。加 `-RestoreTopology` 时，先切回扩展拓扑（只在会话 1 中有效）。
- `install-idd.ps1` 的退出码 3010 表示需要重启。脚本不自动重启。
- `install-idd.ps1` 每次安装都从设备软件键删掉失败注入开关 `InjectWarpDeviceFailures`（值存在时写一行 `InjectWarpDeviceFailures=<N> removed from …`）。

## 设备软件键

开关位于设备软件键 `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<编号>`，类型均为 REG_DWORD。

| 值 | INF 缺省 | 作用 |
|---|---|---|
| `NoSetRenderAdapter` | 0 | 1 = 不调用 `IddCxAdapterSetRenderAdapter`，由 Windows 选择渲染适配器。 |
| `UseSystemBuffer` | 0 | 1 = 缓冲在系统内存时改用系统内存取帧。 |
| `GpuInstancesPerHost` | 不写入（按 3 处理） | 一个宿主进程最多在几个 GPU 实例上接收交换链，超出后改用 WARP。0 = 不限制，只用于测试：GPU 第 4 次重启后桌面中断约 70 秒，靠停滞看门狗恢复。必须是 REG_DWORD，其它类型按 3 处理。 |
| `InjectWarpDeviceFailures` | 不写入（按 0 处理，即关） | 失败注入，只用于在开发板上验证恢复路径。N 大于 0 时，每次适配器初始化之后，渲染适配器是 WARP 时接下来 N 次建好的 D3D 设备按失败处理，走与真实失败相同的入口；4 次即达到 WARP 上报严重错误的条件。测后必须删除：`install-idd.ps1` 安装时删掉这个值。用法见[恢复的测试](../../driver/recovery/testing.md)第 7 步。 |

- 驱动在适配器初始化时读取开关，初始化日志的 `REG_SWITCH <名字>` 行写出读到的值。修改后，运行 `pnputil /restart-device <设备实例>` 使其生效。
- 硬件键：`UpperFilters` = `IndirectKmd`；`WUDF\DeviceGroupId` = `Rk3588IddGroup`（独立的 UMDF 宿主进程池）。
- `tools/resident-recover.ps1` 的两个模式：`idd-disable` 停用本设备，桌面回到 HDMI 显示驱动；`idd-enable` 启用本设备。

## 与旧路径停用的一致性

`install-resident.ps1` 原有一步停用旧显示路径留下的每个在场 `RK3588IDD` 设备。包带 `idd\` 时这一步不停它们（`-SkipIdd`），改由第 6b 步定终态，免得装完又被停掉、或停用后又被装上；包不带 `idd\` 时仍然全停。`rk3588disp` 的 HDMI 显示设备的停用不受影响。

## 测试

1. 在包目录上运行常驻安装的 `-DryRun`。

   ```
   pwsh -NoProfile -File <包目录>\install-resident.ps1 -DryRun
   ```

   结果：第 6b 步按设备起点列出计划；设备不在时写 `no device -> ...`；汇总里有一行 `vmon`。分别给 `-VirtualMonitor on`、`off` 与不给参数，终态与"终态"表一致。
2. 用 `-NoIdd` 生成一次驱动包，运行 `-DryRun`。

   结果：第 6b 步写 `not in the package`；给 `-VirtualMonitor` 时开头就报错退出。
3. 实际装包后核对：组件设备的父设备是 `ACPI\RKCP3005\0`；`-VirtualMonitor off` 后设备问题码为 22；再 `on` 后恢复。
4. 从装着旧根设备的板上升级：`Get-PnpDevice | Where-Object InstanceId -match 'RK3588IDD'` 只剩组件设备 `SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...` 一个节点，`vmon` 行写出 `migrated from <旧实例>`，设备状态与升级前相同。
5. 核对 `C:\rock5t\idd\vmon-config.ps1` 与包根同名文件内容相同；卸载设备与两份驱动包后脚本仍在。

电脑上可运行 `idd\test\run.ps1` 验证虚拟显示器配置与脚本单测，并以 `install-resident.ps1 -DryRun` 核对常驻安装计划与 `-DriverOnly` 选项。

## 代码位置

| 内容 | 位置 |
|---|---|
| 进包开关（缺省编、`-NoIdd` 不带） | `tools/build.ps1` 的 `Idd` 一节 |
| 设备名 | `idd/rk3588idd.inf` 的 `Idd.DeviceDesc` |
| 扩展 INF（`AddComponent`、`ExtensionId`、组件 ID） | `idd/rk3588idd-ext.inf` |
| 组件设备的型号行 | `idd/rk3588idd.inf` 的 `[Rockchip.NTARM64.10.0...22000]` |
| 常驻安装的第 6b 步（装法、终态、核对） | `tools/install-resident.ps1` 的 `$vmonInPkg`、第 6b 步 |
| 开发板安装 / 升级 / 迁移的实现 | `idd/install-idd.ps1` 的 `Invoke-IddMigration`、`Get-IddMigrationPlan` |
| 开发板配置脚本 `vmon-config.ps1` 的安装 | 同文件第 2 步（装日志目录之后拷到 `C:\rock5t\idd\`） |

## 边界

- 不管设备启用后什么时候报告显示器，归[启用策略](../policy/README.md)；不管分辨率与 EDID，归[模式配置](../modes/README.md)。
- 装包、升级与回归的整个流程归[常驻安装与升级](../../../install/setup/resident/README.md)；本模块只写其中虚拟显示器的那一步。
- `install-idd.ps1` 的内部步骤（证书信任窗口、强制绑定、核对）见[首次安装](../../../install/setup/first-install/README.md)与[常驻安装与升级](../../../install/setup/resident/README.md)。
