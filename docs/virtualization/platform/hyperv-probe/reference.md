# 探针的每一行

本文说明状态探针的每一行输出、取数方式与判据。行格式是 `PROBE <名字> <值>`，末行是 `RESULT`。

## 用法

1. 把 `tools\board\virt-probe.ps1` 拷到板上 `C:\rock5t\tmp\`。
2. 以管理员打开 pwsh 7，运行下面的命令。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\virt-probe.ps1 > C:\rock5t\tmp\virt-probe.txt
   ```

   结果：`C:\rock5t\tmp\virt-probe.txt` 每行一项，末行是 `RESULT`。
3. 在电脑上核对输出格式时加 `-Sample`，只读样例目录，不查系统。

   ```
   pwsh -NoProfile -File tools\board\virt-probe.ps1 -Sample <样例目录>
   ```

> 注意：不是管理员时 `bcdedit` 拒绝执行，五行 `bcd-*` 都打 `unreadable exit=<退出码>`。读出全量启动项需要管理员。

## 输出约定

- 名字的固定部分用小写字母、数字与 `-`、`_`，例如 `bcd-current-launchtype`、`deviceguard-properties`、`cpu0`、`pvgpu0`。
- 名字里含大写的只有 `feature-<组件名>`：组件名按系统原样写，例如 `feature-Microsoft-Hyper-V-All`。
- 值里含大写的行有五类：`processor` 的键是 CIM 属性名（`VMMonitorModeExtensions` 一类）；`os` 的 `arch=` 与 `edition=`；`bcd-*` 的 `Off`、`Auto`、`Detect`；`event` 的 `provider=` 与 `msg=`（消息原文里有 `HyperThreading`、`EL1`、`EL2` 一类大写）；`cpu<n>` 的值名（`CP 4000`）、`vmhost` 的 `name=`（例如 `RK3588-PROBE`）与 `state=`、`pvgpu<n>` 的 `name=`。
- 值里含空格的行有三类：`键=值` 用空格拼接的行（`os`、`processor`、`vmhost`、`pvgpu<n>`、`event`；路径、`name=` 与 `msg=` 的值可能含空格，`msg=` 是事件消息原文）；`cpu<n>` 的原值行是 `<值名> 0x<十六进制>`，值名本身含空格；状态词后跟原因的行（`unreadable`、`failed`、`event unreadable`）。
- `cpu<n>` 的字段行只有两种，`EL2 <n>` 与 `VH <n>`，不含空格。它们各自紧跟对应的原值行。
- 其余值是一个词，不含空格：`enabled`、`Off`、`present`、`none`、`key-missing`、`0x0`、`5,7`、`{GUID}`。
- 解析时按行首的 `PROBE <名字> ` 切一刀，其余原样作为值。不要按空格切字段。
- 系统来的文字只保留可打印 ASCII，其它字符换成 `?`。理由：经 ssh 传回的中文会变成乱码。
- 退出码 0 表示采集完成，与采集到的结论无关。`-Sample` 指定的目录不存在时退出码 2。

## 系统版本

| 行 | 取值 | 取数方式 | 判据 |
|---|---|---|---|
| `PROBE os version=<版本> build=<内部版本>.<修正> arch=<架构> edition=<版本标识>` | 例如 `version=10.0.26100.0 build=26100.1742 arch=ARM64 edition=IoTEnterpriseLTSC` | `[Environment]::OSVersion.Version`；注册表 `HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion` 的 `CurrentBuildNumber`、`UBR`、`EditionID`；`$env:PROCESSOR_ARCHITECTURE` | 确认板上的系统是 26100 的 ARM64。不取 `Win32_OperatingSystem.Caption`：它随系统语言变化，开发板实测其中含中文 |

## 可选组件

| 行 | 取值 | 取数方式 | 判据 |
|---|---|---|---|
| `PROBE feature-<组件名> <状态>` | `enabled`、`disabled`、`absent`、`unknown`；`-Sample` 时样例的 `features.txt` 里没有这个组件，写 `not-reported` | `Get-CimInstance Win32_OptionalFeature`。`InstallState`：1 启用、2 停用、3 不存在 | 六个组件：`Microsoft-Hyper-V-All`、`Microsoft-Hyper-V`、`Microsoft-Hyper-V-Hypervisor`、`VirtualMachinePlatform`、`HypervisorPlatform`、`Containers`。板上基线全部 `disabled`（开发板实测）。类名与组件名不随语言变化 |

## 启动项

| 行 | 取值 | 取数方式 | 判据 |
|---|---|---|---|
| `PROBE bcd-current-launchtype <值>` | `Off`、`Auto`、`Detect`、`none`（输出里有这个启动项但没有这个元素）、`no-entry`（输出里没有这个启动项）、`unreadable <原因>`（读不到） | `bcdedit /enum {current}` | 这一行说的是**本次开机**用的那一项的开关。平时的启动项应为 `Off`；从 `rk-hv-probe` 开机那一次它是 `Auto`，因为那一项本来就是 `Auto`。读不到时原因是 `exit=<退出码>`（不是管理员时 `bcdedit` 拒绝）或 `type=<异常类型> hresult=0x<十六进制>` |
| `PROBE bcd-boot-entry <值>` | `original`、`probe`、`other`、`unknown` | 把 `{current}` 的标识符与探针项、`{bootmgr}` 的 `default` 那一项相比 | 本次从哪一项开机。`original` 是平时那次启动，`probe` 是从 `rk-hv-probe` 开机，`other` 是别的项，`unknown` 是当前项取不到。从探针项开机时当前项与探针项都是 `{current}`，两个别名相等，因此这一段不加 `/v` 也判得出（开发板实测） |
| `PROBE bcd-original-launchtype <值>` | 同上，另外没有这一项或没有这个元素时写 `none` | `bcdedit /enum all` 里 `{bootmgr}` 的 `default` 指向的那一项 | 原启动项的开关。从探针项开机时原启动项显示为 `{default}`，这一行就是它的值（开发板实测） |
| `PROBE bcd-probe-launchtype <值>` | 同上 | `bcdedit /enum all` 里描述为 `rk-hv-probe` 的那一项 | 一次性启动项 `rk-hv-probe` 的开关。`no-entry` 表示没有这一项：未建立或已清理 |
| `PROBE bcd-bootsequence <GUID>` | `{GUID}`、`none`、`unreadable <原因>` | `bcdedit /enum {bootmgr}` 的 `bootsequence` 元素 | 下一次启动只进这一项，之后自动恢复。`none` 表示没有一次性启动。开发板实测：`arm` 设下的这一项只生效一次，那次开机后为 `none` |

为什么要有 `bcd-boot-entry` 与 `bcd-original-launchtype` 这两行：`{current}` 在探针那次开机里指的就是探针启动项自己，原来的启动项此时显示为 `{default}`（开发板实测）。这时 `bcd-current-launchtype` 打的是探针项的值 `Auto`，它说明不了下次开机会不会开虚拟机监控程序；原启动项的值要看 `bcd-original-launchtype`。

缺哪一份文本，靠它的那几行就不打：缺 `bcd-all.txt` 时 `bcd-boot-entry` 与 `bcd-original-launchtype` 都不打，缺 `bcd-bootmgr.txt` 时 `bcd-original-launchtype` 与 `bcd-bootsequence` 都不打。

取数的两条规则：

- `bcdedit` 的字段名会被本地化，因此标识符从每个 `-----` 分隔线后的第一行取，描述只按值匹配，见 `ConvertFrom-BcdOutput` 与 `Test-BcdDescription`（`tools/board/virt-probe.ps1`）。
- 元素名 `hypervisorlaunchtype`、`bootsequence`、`default` 是 BCD 的元素标识，不随系统语言变化 `[推断]`。元素名找不到时改为按取值匹配：这三个词（`Off`、`Auto`、`Detect`）同样不随语言变化 `[推断]`。

## 虚拟机监控程序是否在运行

| 行 | 取值 | 取数方式 | 判据 |
|---|---|---|---|
| `PROBE hypervisor <present\|absent\|unknown>` | `present`、`absent`、`unknown` | `Get-CimInstance Win32_ComputerSystem` 的 `HypervisorPresent` | `present` 表示虚拟机监控程序在运行，只有这种启动才可能做 GPU 半虚拟化。板上基线是 `absent`（`HypervisorPresent` 为 False，开发板实测）。取不到时打 `unknown`，`RESULT` 按 `absent` 计 |

## 处理器与 VBS

| 行 | 取值 | 取数方式 | 判据 |
|---|---|---|---|
| `PROBE processor VMMonitorModeExtensions=<bool> VirtualizationFirmwareEnabled=<bool> SecondLevelAddressTranslationExtensions=<bool>` | `True`、`False` | `Get-CimInstance Win32_Processor` 的同名属性，取第一个处理器 | 板上基线是 `True`、`False`、`False`（开发板实测）。属性名与取值不随语言变化 |
| `PROBE deviceguard-status <n>` | 整数，0 关、1 启用未运行、2 运行中 | `Get-CimInstance -Namespace root\Microsoft\Windows\DeviceGuard -ClassName Win32_DeviceGuard` 的 `VirtualizationBasedSecurityStatus` | 板上基线为 0（开发板实测） |
| `PROBE deviceguard-properties <列表>` | 逗号分隔的整数，例如 `5,7` | 同上类的 `AvailableSecurityProperties` | 值 1 表示系统认为可以装虚拟机监控程序 `[网页: https://learn.microsoft.com/en-us/windows/security/hardware-security/enable-virtualization-based-protection-of-code-integrity]`。开发板实测：普通启动时为 `{5, 7}`，不含 1；监控程序运行时为 `{1, 5, 7}` |
| `PROBE deviceguard-services <列表>` | 逗号分隔的整数，没有时为 `none` | 同上类的 `SecurityServicesRunning` | 记录正在运行的 VBS 服务；本模块不改 VBS |

## CPU 标识寄存器

| 行 | 取值 | 取数方式 | 判据 |
|---|---|---|---|
| `PROBE cpu<n> <值名> 0x<十六进制>` | `0x` 加 16 位小写十六进制；解析不出时写 `unparsable` | 注册表 `HKLM\HARDWARE\DESCRIPTION\System\CentralProcessor\<n>` 下名字匹配 `CP 40xx` 的全部值 | 原值无条件记录，一个值一行。十进制没有字节长度信息，因此一律补零到 16 位，便于逐次比对 |
| `PROBE cpu<n> EL2 <值>` | 十进制整数 | `CP 4020` 的值，取第 11 位到第 8 位 | 只在 `CP 4020` 在、且解析得出时打，紧跟它的原值行。`EL2` 是 `ID_AA64PFR0_EL1` 的字段 |
| `PROBE cpu<n> VH <值>` | 十进制整数 | `CP 4039` 的值，取第 11 位到第 8 位 | 只在 `CP 4039` 在、且解析得出时打，紧跟它的原值行。`VH` 是 `ID_AA64MMFR1_EL1` 的字段 |

三种输入形式都收，输出格式一样：

| 输入形式 | 例子 | 读成什么 |
|---|---|---|
| 十进制数字 | `286335522` | 打成 `0x0000000011112222` |
| 带 `0x` 前缀的十六进制 | `0x11112222` | 同上 |
| 十六进制字符串 | `11112222` | 同上。没有 `0x`、只有 `0-9A-F` 的数字串按十六进制读，`cp-unparsable` 里的 `12ab34` 就是这样 |

为什么按十进制读：板上的原文是 `PROBE cpu0 CP 4020 0x286335522`，前面的 `0x` 是旧版本自己加的，数本身是十进制（开发板实测）。

- 按十进制读，`CP 4020` 是 `0x11112222`，EL2 字段（bits 11:8）为 2（开发板实测）。
- `CP 4039` 是 `0x10212122`，VH 字段（bits 11:8）为 1（开发板实测）。
- 按十六进制读同一个数，`0x286335522` 的 bits 11:8 是 5。按 Arm 体系结构对 EL2 字段的定义，合法取值只有 0、1、2，5 不合法，因此按十进制读才正确 `[推断]`。

字段与判据：

- 按 Arm 体系结构的定义，`ID_AA64PFR0_EL1` 的 EL2 字段在第 11 位到第 8 位 `[推断]`。取值 0 表示没有 EL2，1 表示只有 AArch64，2 表示 AArch32 与 AArch64 都有。板上的值是 2，说明有 EL2。
- 按 Arm 体系结构的定义，`ID_AA64MMFR1_EL1` 的 VH 字段在第 11 位到第 8 位 `[推断]`。取值 1 表示实现 VHE。板上的值是 1。
- 表 `$CpuFields` 只有这两个名字：`CP 4020` 解 EL2，`CP 4039` 解 VH，见 `tools/board/virt-probe.ps1` 的 `$CpuFields`。表外的名字（例如 `CP 4000`、`CP 4030`）只打原值，不打字段行。
- 解析不出时打 `PROBE cpu<n> CP 4020 unparsable`，不打字段行，同一个处理器的其它值仍然打出，见 `ConvertFrom-CpuValue`、`Format-CpuValue` 与 `Invoke-ProbeCpu`（`tools/board/virt-probe.ps1`）。

## 事件

| 行 | 取值 | 取数方式 | 判据 |
|---|---|---|---|
| `PROBE event time=<时间> id=<事件号> provider=<提供程序> msg=<消息>` | 每条事件一行，新的在前，最多 50 条 | `Get-WinEvent`，`ProviderName` 为 `Microsoft-Windows-Hyper-V-Hypervisor`。`LogName` 取 `System`、`Application`，加上名字含 `Hyper-V` 的其它日志 | 启动失败时看事件号与提供程序。消息里的非 ASCII 字符换成了 `?`，正文留在板上，用 `Get-WinEvent -FilterXPath` 按事件号再查 |
| `PROBE event none` | — | 同上，读到了但没有这类记录时 | 没有这条提供程序的事件时出现，不是错误。板上基线（组件未启用）应为 `none` |
| `PROBE event unreadable <原因>` | — | 同上，`Get-WinEvent` 读不到日志时。提供程序或日志不存在、日志里没有这条提供程序的事件都不算读不到 | 事件日志读不到，原因写成 `<日志名> type=<异常类型> hresult=0x<十六进制>`。这一行与 `none` 不能混：`none` 说明事件日志读过了，里面没有虚拟机监控程序的记录；`unreadable` 说明没有读到，`none` 与启动失败的原因都无从判断 |

> 注意：虚拟机监控程序无法启动时，事件号 41 与 12 一类记录通常给出失败原因。消息正文在中文系统上是中文，经 ssh 传回会乱码，因此本文的判据只看事件号与提供程序。

## Hyper-V 模块

| 行 | 取值 | 取数方式 | 判据 |
|---|---|---|---|
| `PROBE vmhost unavailable` | — | `Get-Module -ListAvailable Hyper-V` 没有结果，或模块导入失败 | 没有 Hyper-V 模块时只写这一行，不报错。开发电脑上默认如此：`Get-Command Get-VMHost` 没有结果。此时 `pvgpu=0` 不能当作"GPU 不能半虚拟化"的结论 |
| `PROBE vmhost name=<名> state=<状态> logical_processors=<n> memory_gb=<n> vm_path=<路径> vhd_path=<路径>` | 主机字段 | `Get-VMHost`：`ComputerName`、`State`、`LogicalProcessorCount`、`MemoryCapacity`、`VirtualMachinePath`、`VirtualHardDiskPath` | 确认虚拟机监控程序已就绪。`State` 不是 `Up` 时下面的清单没有意义 |
| `PROBE vmhost failed <原因>` | — | 模块在，`Get-VMHost` 或 `Get-VMHostPartitionableGpu` 失败 | 服务没起来。原因写成 `type=<异常类型> hresult=0x<十六进制>`，不写本地化的错误文字；细节看 Hyper-V 服务与事件 |
| `PROBE pvgpu<n> name=<名> valid_partition_counts=<列表> partition_count=<n> total_video_memory=<n> available_video_memory=<n> total_encode=<n> available_encode=<n> total_decode=<n> available_decode=<n> total_compute=<n> available_compute=<n>` | 每一项一行，从 0 编号 | `Get-VMHostPartitionableGpu` 的每个对象：`Name`、`ValidPartitionCounts`、`PartitionCount`、`TotalVRAM`、`AvailableVRAM`、`TotalEncode`、`AvailableEncode`、`TotalDecode`、`AvailableDecode`、`TotalCompute`、`AvailableCompute` | 列出本 GPU 时，名字里应有 `RKCP3005`，并记下六类资源的数值（显存、编码、解码各一对）。显存取 `TotalVRAM` 与 `AvailableVRAM`，单位按字节：板上实测两项都是 `1000000000`（约 0.93 GB），依据见[能力声明与观测日志](../../kmd-pv/caps/platform.md)。属性不存在时写 `n/a`，紧跟一行 `pvgpu<n>-not-reported` 写明缺哪几个 |
| `PROBE pvgpu<n>-not-reported reason=property-missing fields=<字段列表>` | 紧跟该 GPU 的 `pvgpu<n>` 行 | 该对象上没有这几个属性（虚拟机平台版本不同） | 行里那几项是 `n/a`。缺字段不等于值为 0，也不是显存读不到；把 `fields=` 记下来，与板的 Hyper-V 模块版本对上 |
| `PROBE pvgpu not-reported reason=cmdlet-missing cmdlet=Get-VMHostPartitionableGpu` | — | `Get-Command` 找不到这条命令 | 旧版本 Hyper-V 模块没有它，清单取不到，因此不补 `pvgpu none`。此时 `pvgpu=0` 不能当作"GPU 不能半虚拟化"的结论 |
| `PROBE pvgpu none` | — | 模块在，清单为空 | 系统不把任何 GPU 列为可分区。打开开关后仍为 `none`，说明能力位没生效 |

`Import-Module` 与两条 cmdlet 都带 `-WarningAction SilentlyContinue`，见 `Invoke-ProbeVmHost`（`tools/board/virt-probe.ps1`）。理由：已废弃的 cmdlet 会往输出里打一条本地化警告。板上那次用的是旧命令，警告混进了 `PROBE` 之间，是一行非 ASCII（开发板实测）：

```
??: ??"Get-VMPartitionableGpu" ????This cmdlet is deprecated. Please use Get-VMHostPartitionableGpu instead.
```

输出要能逐行读、逐行比对，因此关掉警告。脚本现在用 `Get-VMHostPartitionableGpu`：它不打印这类警告，显存字段也只有它有；旧命令 `Get-VMPartitionableGpu` 不再调用。

## 两个注册表值

| 行 | 取值 | 取数方式 | 判据 |
|---|---|---|---|
| `PROBE registry-gpu-virtualization-flags <值>` | `0x<n>`、`none`、`key-missing` | `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` 的 `GpuVirtualizationFlags`（DWORD） | 位 0x1 对所有显示适配器强制置半虚拟化能力位 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/gpu-paravirtualization]`。键路径按该文的开发开关一节 `[推断]`。本工作流不设它，只用它排除驱动开关的问题 |
| `PROBE registry-gpu-pv <值>` | `0x<n>`、`none`、`key-missing` | `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 的 `GpuPv`（DWORD） | 本驱动的半虚拟化开关：没有这个值或为 0 表示关。`tools/board/startfail.ps1` 的 `$ParamKey` 是同一个 `Parameters` 键。`key-missing` 表示驱动没装 |

## RESULT 行

`RESULT hypervisor=<present|absent> pvgpu=<n>`

- `hypervisor`：`PROBE hypervisor` 为 `present` 时写 `present`，其余情形（`absent`、`unknown`）写 `absent`。
- `pvgpu`：可分区 GPU 的项数。没有 Hyper-V 模块、`vmhost failed`、命令缺失（`pvgpu not-reported`）、清单为空都是 0。

## 样例目录

`-Sample <目录>` 只读目录里的文件，不查系统。文件名固定。目录里没有某一段的文件时，这一段不打，每一段都没有例外：`os`、`feature-*`、五行 `bcd-*`、`hypervisor`、`processor`、`deviceguard-*`、`cpu<n>`、`event`、`vmhost`、`pvgpu<n>`、`registry-*`。`RESULT` 行照打，缺的段按 `hypervisor=absent`、`pvgpu=0` 计。文件都是纯文本，UTF-8。

| 文件 | 行格式 | 对应的一段 |
|---|---|---|
| `os.txt` | `键=值`，键为 `version`、`build`、`arch`、`edition` | 系统版本 |
| `features.txt` | `<组件名> <状态>`，状态取 `enabled`、`disabled`、`absent` | 可选组件 |
| `bcd-current.txt` | `bcdedit /enum {current}` 的输出原文；或一行 `unreadable <原因>` | 启动项 |
| `bcd-all.txt` | `bcdedit /enum all` 的输出原文；或一行 `unreadable <原因>` | 启动项 |
| `bcd-bootmgr.txt` | `bcdedit /enum {bootmgr}` 的输出原文；或一行 `unreadable <原因>` | 启动项 |
| `computer.txt` | `HypervisorPresent=True` 或 `False` | 虚拟机监控程序 |
| `processor.txt` | 三个虚拟化属性的 `键=值` | 处理器 |
| `deviceguard.txt` | 三个 VBS 属性的 `键=值`，数组写成 `{5, 7}` | VBS |
| `cp.txt` | `<处理器号> <值名> <值>`，每行一个值。值按原样写板上 `PROBE` 行里 `0x` 后面那串十进制数字，也可以写 `0x` 前缀的十六进制 | CPU 标识寄存器 |
| `events.txt` | `<时间> <事件号> <提供程序> <消息>`；或一行 `none`；或一行 `unreadable <原因>` | 事件 |
| `vmhost.txt` | 一行 `unavailable`；或一行 `failed <原因>`；或一行 `host 键=值…` 加若干行 `pvgpu 键=值…` | Hyper-V 模块 |
| `registry.txt` | `gpu_virtualization_flags=…` 与 `gpu_pv=…` | 两个注册表值 |

## 已知不确定项

- 注册表 `CentralProcessor` 下 `CP 40xx` 的值名与 ARM64 标识寄存器的对应：没有微软文档。本文的对应关系由板上取值定：`CP 4020` 当 `ID_AA64PFR0_EL1`、`CP 4039` 当 `ID_AA64MMFR1_EL1` 时，按十进制读出的 EL2 是 2、VH 是 1，都是合法取值；按十六进制读 EL2 得 5，不合法。取值是开发板实测，对应关系是推断 `[推断]`。
- `bcdedit` 是否本地化元素名（不只是字段名）：没有文档。脚本另按取值匹配，元素名找不到时仍能取 `hypervisorlaunchtype` `[推断]`。
- `bootsequence` 元素是否就是一次性启动项：按用途推断。开发板实测与此一致：`arm` 设下的值只生效一次，那次开机后为 `none`。
- `GraphicsDrivers\GpuVirtualizationFlags` 的确切键路径：按微软的 GPU 半虚拟化文档推断 `[推断]`。
