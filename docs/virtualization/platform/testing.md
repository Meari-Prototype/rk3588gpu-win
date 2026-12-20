# 平台与工具的测试

本文件写本中模块的自测命令、上板顺序与四个观察点、验证记录。每个小模块自己的步骤与判据见它的 `testing.md`。

## 主机自测

四个小模块的脚本支持在电脑上离线演练（不连开发板、不修改系统）：`virt-probe.ps1 -Sample <样例目录>`、`hv-boot.ps1 <子命令> -WhatIf`、`new-guest-vm.ps1 -Stage <阶段> -DryRun` 与 `run-in-guest.ps1 -DryRun`。下表列出各脚本离线回归验证覆盖的场景：

| 小模块 | 场景 | 覆盖内容 |
|---|---|---|
| Hyper-V 状态探针 | 样例回放 | 探针在 `-Sample` 目录上的输出 |
| Hyper-V 状态探针 | 板上快照 | 三份取自开发板实测的快照：基线、`CP 40xx` 十进制原值、从 `rk-hv-probe` 开机 |
| Hyper-V 状态探针 | 启动项五行 | 当前项的值、本次从哪一项开机（`bcd-boot-entry`）、原启动项的值（`bcd-original-launchtype`）、探针项的值、一次性启动项，以及五行的先后顺序 |
| Hyper-V 状态探针 | `CP 40xx` | 四种输入：存在、缺失、短于 8 字节仍补零到 16 位、不可解析 |
| 一次性启动与回退 | 假 `bcdedit` | 五个子命令的读写与写后核对 |
| 一次性启动与回退 | 状态文件与警告 | 状态文件记原启动项的 GUID，`version 1` 兼容与未知版本停下；从探针项开机时 `status` 报 `from=probe`、`prepare` 与 `arm` 停下；组件状态由 `-FeatureState` 注入，警告按原启动项判 |
| 来宾虚拟机搭建 | 建盘与建机计划 | 三段的计划项、纯函数与 `-DryRun` |
| 来宾虚拟机搭建 | `-DiskFacts` | 五份现场事实：正常布局、两个 MSR、残留盘符、EFI 分区分配了盘符、EFI 分区的访问路径只有卷 GUID 路径；以及 `-Recreate` 的说明行 |
| 来宾内测试运行 | 假 PowerShell Direct | 清点与运行；开发板实测的空 exit 原文仍判 `no-result`、缓存进程句柄后的同一现场取到 `exit=0`；清点的三个加载器 `LOADER` 行 |

## 开发板测试

工具：`tools\board\virt-probe.ps1`、`tools\board\hv-boot.ps1`、`tools\virt\new-guest-vm.ps1`、`tools\virt\run-in-guest.ps1`，重启用 `tools\board\reboot-wait.sh`，回归用 `tools\run-stage2-t4b.ps1`。

上板之前先确认四件事：启用可选组件会修改系统设置；来宾映像有 5.1 GB；开虚拟机监控程序的那次启动可能停止响应或蓝屏；画面停止响应时要有人手动断电重启。

1. 把四个脚本拷到板上 `C:\rock5t\tmp\`。
2. 装上驱动包，不设 `GpuPv`。

   结果：内核日志有 `start device: gpu-pv 0`，见 `GpuReadStartParams`（`driver/device.c`）。
3. 跑一遍回归。

   ```
   pwsh -NoProfile -File tools\run-stage2-t4b.ps1
   ```

   结果：末行 `RESULT: PASS (0 failed step(s))`，退出码 0，见 `Get-RunVerdict`（`tools/run-stage2-t4b.ps1`）。
4. 运行探针，把输出存进证据目录。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\virt-probe.ps1 > C:\rock5t\tmp\1-baseline.txt
   ```

   结果：末行 `RESULT hypervisor=absent pvgpu=0`，六个组件的行都是 `disabled`（开发板实测）。
5. 启用可选组件，这一次不重启。

   ```
   DISM /Online /Enable-Feature /All /FeatureName:Microsoft-Hyper-V /NoRestart
   ```
6. 用 `reboot-wait.sh` 重启，等组件安装完成。

   结果：退出码 0，回到 Windows 桌面。
7. 再运行一次探针。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\virt-probe.ps1 > C:\rock5t\tmp\2-after-feature.txt
   ```

   结果：`Microsoft-Hyper-V-All` 与 `Microsoft-Hyper-V` 为 `enabled`，`hypervisor` 仍是 `absent`。这次开机里当前启动项变成 `Auto`：组件安装把 `{current}` 改回了 `Auto`（开发板实测）。
8. 看启动项的现状，再把原启动项设成 `Off`。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 status
   pwsh -NoProfile -File C:\rock5t\tmp\hv-boot.ps1 prepare
   ```

   结果：`status` 多打一行 `HVBOOT warn next-boot=hypervisor original=Auto feature=enabled`，末行 `RESULT original=Auto current=Auto probe=0 bootsequence=none from=original`；`prepare` 的末行是 `DONE prepare original=Auto id=<GUID> original-launchtype=Off`。

   > 注意：`prepare` 要放在第 6 步的重启之后。放在启用组件之后、重启之前，组件安装会在那次开机里把 `{current}` 又改回 `Auto`，`prepare` 设的 `Off` 就白设了，下一次开机会开虚拟机监控程序（开发板实测）。
9. 运行 `new-guest-vm.ps1 -Stage Disk` 做好来宾硬盘。这一段不需要虚拟机监控程序，放在第 6 步的重启之前或之后都行；前提是驱动已装、映像已拷到 `C:\rock5t\virt\`。
10. 运行 `hv-boot.ps1 arm`，再用 `reboot-wait.sh reboot` 与 `wait 600` 重启一次。
11. 重启后先看这次从哪一项开机，再按结果分三支：`WINDOWS UP` 且 `hv-boot.ps1 status` 的 `RESULT … from=probe`、探针 `hypervisor=present` 的继续；`WINDOWS UP` 但 `hypervisor=absent` 的存事件日志与 `bcdedit /enum all` 原文；进了 Armbian 或超时按[一次性启动与回退的排障](hv-boot/troubleshooting.md)恢复。
12. 设 `rk3588gpu\Parameters\GpuPv` = 1，运行 `pnputil /restart-device ACPI\RKCP3005\0`，再运行探针。
13. 运行 `new-guest-vm.ps1 -Stage Vm`，再运行 `run-in-guest.ps1 -Inventory`。
14. 收尾：`new-guest-vm.ps1 -Stage Remove`，删 `GpuPv`，重启 GPU 设备，正常重启一次，`hv-boot.ps1 cleanup`。

`reboot-wait.sh` 的退出码：0 回到 Windows，1 超时，2 进了 Armbian，3 重启前连不上 Windows，见 `tools/board/reboot-wait.sh` 开头的用法说明。

## 四个观察点

| 观察点 | 看什么 | 判据 | 详细步骤 |
|---|---|---|---|
| 探针 | 组件状态、本次从哪一项开机（`bcd-boot-entry`）、当前项的 `hypervisorlaunchtype`、原启动项的值（`bcd-original-launchtype`）、探针项的值、`HypervisorPresent`、`CP 40xx` 原值与 `EL2`、`VH` 两行、事件、可分区 GPU | 基线三个问题各有取值；从 `rk-hv-probe` 开机那一次是 `bcd-boot-entry probe` 与 `bcd-original-launchtype Off`；`RESULT` 行的两个字段与逐行取值一致 | [状态探针的测试](hyperv-probe/testing.md) |
| 启动 | 开虚拟机监控程序的那次启动，以及 `hv-boot.ps1 status` 报的启动来源 | `WINDOWS UP` 且 `hypervisor=present`；`status` 的 `from=probe`、`original=Off`；桌面正常；回归 0 失败 | [一次性启动的测试](hv-boot/testing.md) |
| 开关与可分区 GPU | `start device: gpu-pv <0\|1>`、`Get-VMPartitionableGpu` | 开关打开后列出一项，名字里有 `RKCP3005`，六类资源有数值 | [能力声明的测试](../kmd-pv/caps/testing.md) |
| 来宾里 | 显示适配器、`HostDriverStore` 目录、宿主内核日志 | `-Inventory` 看到本 GPU 的虚拟渲染设备与宿主驱动库目录 | [来宾搭建的测试](guest-vm/testing.md)、[来宾运行的测试](guest-run/testing.md) |

三个问题的结论写进[状态探针的测试](hyperv-probe/testing.md)与[能力声明的测试](../kmd-pv/caps/testing.md)的验证记录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 脚本直接拷到板上；驱动 0.0.1029.1244、0.0.1029.1606 | 本中模块平台准备脚本的四条判据通过：探针输出十六进制值与 `EL2`、`VH` 两行；建盘；`{current}` 为 `Off` 时没有警告；从探针启动项开机时报出原启动项的值 |
