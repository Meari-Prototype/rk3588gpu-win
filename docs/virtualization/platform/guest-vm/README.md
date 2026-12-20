---
id: VRT-PLAT-VM
title: 来宾虚拟机搭建
paths:
  - tools/virt/new-guest-vm.ps1
  - tools/virt/unattend-guest.xml
---
# 来宾虚拟机搭建

上级：[平台与工具](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

来宾虚拟机的三件事由同一个脚本管：做一块来宾硬盘、用这块硬盘建第 2 代虚拟机、收尾时删虚拟机留硬盘。

## 职责

- 做来宾硬盘（`-Stage Disk`）：40 GB 动态 VHDX，GPT 三个分区；把事先准备好的 IoT 企业版 LTSC ARM64 映像应用进去；写 UEFI 启动文件；开来宾的测试模式；放 unattend 跳过 OOBE；把宿主驱动库目录拷进来宾 `HostDriverStore\FileRepository\`。
- 建虚拟机（`-Stage Vm`）：第 2 代虚拟机、2 个处理器、4 GB；按 GPU 半虚拟化的来宾要求设值、加 GPU 分区适配器；启动并等 PowerShell Direct 可用。
- 删虚拟机（`-Stage Remove`）：关虚拟机、删虚拟机，硬盘保留。

## 三个阶段为什么分开

来宾硬盘的制作只用 `diskpart` 与 DISM，不需要虚拟机监控程序。板上先启用 Hyper-V 组件（要重启一次）、把映像拷进来、做好硬盘，再在虚拟机监控程序起来的那次启动里建虚拟机。VM 阶段要有正在运行的 `vmms` 服务，所以两个阶段不能在同一个启动里连做。

## 边界

- 不启用也不停用 Hyper-V 组件，不改启动项。组件由操作者用 DISM 开，启动项归[一次性启动与回退](../hv-boot/README.md)管。
- 不判断虚拟机监控程序能不能起来，也不判断来宾里能不能看到这块 GPU。前者取[状态探针](../hyperv-probe/README.md)的输出，后者取[来宾内测试运行](../guest-run/README.md)的输出。
- 不装驱动。宿主驱动库是整目录拷进来宾的，来宾里不再跑 `pnputil`。
- 不下载任何东西。映像用事先准备好的 `en-us_windows_11_iot_enterprise_ltsc_2024_arm64_dvd_ec517836.iso`，由操作者拷到板上 `C:\rock5t\virt\iot-ltsc-arm64.iso`。脚本按配置项 `IsoPath`（`tools/virt/new-guest-vm.ps1`）读这个路径。

## 代码位置

- 脚本：`tools\virt\new-guest-vm.ps1`。三个阶段的每一步、参数与输出行见 [reference.md](reference.md)。
- 来宾的 unattend：`tools\virt\unattend-guest.xml`。它与脚本生成的内容逐行相同，脚本运行时按参数重新生成一份写进来宾，不读这个文件。
- 来宾硬盘、ISO、`diskpart` 脚本与虚拟机目录都在 `C:\rock5t\virt\` 下，文件名是固定的，`-GuestRoot` 可改父目录。

## 依赖

- 板上是 Windows 11 IoT 企业版 LTSC ARM64，pwsh 7，以管理员身份运行。`diskpart`、`dism`、`bcdboot`、`bcdedit` 都在系统目录里（开发板实测）。
- 宿主上装了本项目的 GPU 内核驱动：驱动库目录名从服务键 `rk3588gpu` 的 `ImagePath` 取。没装时脚本打 `DRIVERSTORE dir=none` 并在 Disk 阶段停下。
- `-Stage Vm` 与 `-Stage Remove` 要 Hyper-V 的 PowerShell 模块与正在运行的虚拟机管理服务。
- 被依赖：[来宾内测试运行](../guest-run/README.md)用本模块的虚拟机名 `rk-guest` 与来宾账户 `rkguest` 进来宾跑测试。

## 本目录的文件

- `README.md`：本文。
- `reference.md`：参数、三个阶段各步的命令、纯函数的输入输出、`-DryRun` 的输出、宿主机要求、来宾账户与测试模式、失败处理。
