---
id: VRT-PLAT-PROBE
title: Hyper-V 状态探针
paths:
  - tools/board/virt-probe.ps1
---
# Hyper-V 状态探针

上级：[平台与工具](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

只读收集板上的虚拟化状态，一行一项打印 `PROBE <名字> <值>`，最后一行是 `RESULT`。

## 职责

- 收集系统版本与 Hyper-V 相关可选组件的状态。
- 收集 `{current}`、`rk-hv-probe` 两个启动项的 `hypervisorlaunchtype`，以及 `{bootmgr}` 的一次性启动项。
- 收集 `Win32_ComputerSystem`、`Win32_Processor`、`Win32_DeviceGuard` 的虚拟化字段。
- 收集每个处理器的 `CP 40xx` 值原样，并试着解出 EL2 与 VH 两个字段。
- 收集 `Microsoft-Windows-Hyper-V-Hypervisor` 的最近 50 条事件。
- 有 Hyper-V 模块时收集 `Get-VMHost` 与 `Get-VMPartitionableGpu`。
- 收集 `GraphicsDrivers\GpuVirtualizationFlags` 与本驱动开关 `rk3588gpu\Parameters\GpuPv`。

## 边界

- 只读。不写注册表、不改启动项、不启停设备、不装组件。
- 改启动项归[一次性启动与回退](../hv-boot/README.md)。启用组件与做来宾硬盘归[来宾虚拟机搭建](../guest-vm/README.md)与[平台与工具的测试](../testing.md)。
- 不下结论。虚拟机监控程序能不能起来由测试者按输出判定，判据写在 `reference.md`。

## 代码位置

- 探针：`tools\board\virt-probe.ps1`（支持 `-Sample <样例目录>` 离线回放，样例目录格式见 [reference.md](reference.md#样例目录)）。

## 依赖

- 依赖板上 pwsh 7、`bcdedit` 与 `Get-CimInstance`。有 Hyper-V 模块时才用 `Get-VMHost` 与 `Get-VMHostPartitionableGpu`。
- 探针的输出是开发板基线与收尾的判据来源。一次性启动与回退的 `status` 取启动项的方式与它相同。

## 本板的取值

下表是板上 `PROBE` 行的开发板实测取值，供判读时对照。

| 行 | 普通启动（基线） | 监控程序起来后 | 说明 |
|---|---|---|---|
| `processor` | `VirtualizationFirmwareEnabled=False`、`SecondLevelAddressTranslationExtensions=False` | 同左，不变 | 这两项为 `False` 不影响监控程序启动，不作判据（开发板实测） |
| `hypervisor` | `absent` | `present` | 判断监控程序是否在运行的依据 |
| `deviceguard-status` | 0 | 2 | 2 表示 VBS 运行中 |
| `deviceguard-properties` | `5,7` | `1,5,7` | 值 1 出现，系统认为可以装虚拟机监控程序 |
| `deviceguard-services` | 0 | 1 | 正在运行的 VBS 服务 |
| `event` | `none` | 监控程序的事件 id 1、2、129、155、156、165 | 提供程序是 `Microsoft-Windows-Hyper-V-Hypervisor`；消息正文在中文系统上经 ssh 变成问号，判读只看 id |
| `vmhost` | `state=n/a logical_processors=8 memory_gb=12`（组件已启用后） | 同左，不变 | `Get-VMHost` 的 `State` 在板上取不到 |

监控程序起来后，`pvgpu` 在 `GpuPv` 为 0 时是 `none`，为 1 时有一项。探针用 `Get-VMHostPartitionableGpu` 取这一项，显存取它的 `TotalVRAM` 与 `AvailableVRAM`；旧命令 `Get-VMPartitionableGpu` 已废弃，也不返回显存字段。板上实测这两个值都是 `1000000000`（按字节，约 0.93 GB），完整取值见[能力声明与观测日志](../../kmd-pv/caps/platform.md)。虚拟机平台版本不同时命令或属性可能不在：属性缺失时那几项照旧写 `n/a`，紧跟一行 `PROBE pvgpu<n>-not-reported reason=property-missing fields=<缺的字段>`；命令缺失时打一行 `PROBE pvgpu not-reported reason=cmdlet-missing cmdlet=Get-VMHostPartitionableGpu`，这时不补 `PROBE pvgpu none`。

从探针启动项开机时，`{current}` 指探针启动项，所以 `bcd-current-launchtype` 读到的是探针启动项的值（`Auto`），不是原来启动项的值（开发板实测）。原来启动项的值看 `bcd-original-launchtype` 一行，见 `Invoke-ProbeBcd`（`tools/board/virt-probe.ps1`）。

## 本目录的文件

- `README.md`：本文。
- `reference.md`：每一个 `PROBE` 行与 `RESULT` 行的取值、取数方式与判据，以及样例目录的文件格式。
