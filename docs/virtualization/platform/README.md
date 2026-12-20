---
id: VRT-PLAT
title: 平台与工具
paths: []
---
# 平台与工具

上级：[虚拟化](../README.md)。各模块总索引见[文档总入口](../../README.md)。

本中模块用四个小模块回答"这块板能不能做虚拟机里的 GPU"。第一步只读收集现状。第二步只在一次性启动项里开虚拟机监控程序。第三步做一台来宾，并进来宾跑程序。四个小模块按上板顺序接力，本文件写它们怎么接、共用哪些规则；每一步的命令与输出行见各自的文档。

## 现状

下表是两次开发板实测的结论。

| 小模块 | 现状 |
|---|---|
| 探针 | 开发板实测：基线与监控程序运行时的输出都已取得 |
| 一次性启动与回退 | 开发板实测：`arm`、重启、`status` 通过，监控程序在一次性启动项里启动成功，76 秒进桌面。探针启动项留在板上，原启动项为 `Off` |
| 来宾虚拟机搭建 | 开发板实测：`Disk` 段建成来宾硬盘，`Vm` 段建成虚拟机并能经 PowerShell Direct 进入 |
| 来宾内测试运行 | 开发板实测：清点列出本 GPU，来宾里的 D3D11 探针 8 项通过 |

结论：这块板能起虚拟机监控程序；打开驱动开关后，系统把 GPU 列为可分区 GPU，来宾里能看到并使用这块 GPU。

## 四个小模块怎么接力

| 顺序 | 小模块 | 什么时候跑 | 前提 | 输出给谁 |
|---|---|---|---|---|
| 1 | [Hyper-V 状态探针](hyperv-probe/README.md) | 装包后、启用组件前 | 驱动已装 | 基线取值，给后面的每一步对照 |
| 2 | [一次性启动与回退](hv-boot/README.md) | 组件安装完成的那次重启之后 | 探针确认 `{current}` 的现状 | 一个开了虚拟机监控程序的一次性启动项 |
| 3 | [来宾虚拟机搭建](guest-vm/README.md) 的 `Disk` 段 | 启用组件之后，重启之前 | 映像已拷到板上 | 一块能启动的来宾硬盘 |
| 4 | [来宾虚拟机搭建](guest-vm/README.md) 的 `Vm` 段 | 虚拟机监控程序起来之后 | 第 2 步的那次启动成功 | 一台能经 PowerShell Direct 进来的来宾 |
| 5 | [来宾内测试运行](guest-run/README.md) | 来宾起来之后 | 第 4 步的来宾 | 来宾里的显示适配器清点与测试程序输出 |
| 6 | [一次性启动与回退](hv-boot/README.md) 的 `cleanup` | 收尾 | 半虚拟化开关已删 | 启动项回到原状 |

第 3 步不需要虚拟机监控程序：做硬盘只用 `diskpart` 与 DISM。第 4 步要有正在运行的 `vmms`，`vmms` 随虚拟机监控程序启动，所以两个阶段不能在同一个启动里连做 [推断]。

## 共用的规则

### 只读与写入

四个小模块里只有两个会写板上的东西。`hv-boot.ps1` 改三个启动项对象与一个状态文件。`new-guest-vm.ps1` 建硬盘、建虚拟机、删虚拟机。其余两个只读：探针不写注册表、不改启动项；`run-in-guest.ps1` 只在来宾里建工作目录，并删掉自己上一次的输出。

写启动项的每一步都要先读一次、写之后再读一次，对不上就停下并输出 `FAIL`。写后读与核对见 `tools/board/hv-boot.ps1` 的 `Get-VerifiedStore` 与 `Check-Value`。

### 取启动项的方法

`bcdedit` 的字段名会被本地化，所以不按字段名解析。标识符取每个 `-----` 分隔线后的第一行，其余只按值匹配。自己建的启动项只按描述值 `rk-hv-probe` 找。探针与 `hv-boot.ps1` 用同一个做法，两边的输出可以互相对照。解析见两个脚本各自的 `ConvertFrom-BcdOutput`（`tools/board/virt-probe.ps1`、`tools/board/hv-boot.ps1`）。

### 输出约定

- 程序输出一律英文，注释中文。经 ssh 传回的中文会变成乱码。
- 一段一行，前缀标明是哪一类：`PROBE`、`HVBOOT`、`CMD`、`DONE`、`RESULT`、`FAIL`。
- 末行固定：成功是 `RESULT` 或 `DONE`，失败是 `FAIL <步骤> <原因>`。
- `FAIL` 后面只写退出码、英文状态词、异常类型与 HRESULT，不写系统给的错误文字。
- 系统来的名字、路径与消息先转成可打印 ASCII，其它字符换成 `?`，见 `ConvertTo-Ascii`（`tools/virt/run-in-guest.ps1`）。

### 固定的名字与路径

| 项 | 取值 | 依据 |
|---|---|---|
| 虚拟机名 | `rk-guest` | `tools/virt/new-guest-vm.ps1` 的 `$VmName` |
| 来宾账户与密码 | `rkguest`；密码不写进仓库 | `tools/virt/new-guest-vm.ps1` 的 `$GuestAccount`；密码由 `-GuestPassword` 给，或首次运行生成后存到 `%LOCALAPPDATA%\gpu-win\guest-password.txt`（不入库） |
| 宿主上放虚拟机与输出的目录 | `C:\rock5t\virt\` | `tools/virt/new-guest-vm.ps1` 的参数 `-GuestRoot` |
| 宿主脚本拷到板上 | `C:\rock5t\tmp\` | [一次性启动与回退的用法](hv-boot/reference.md#用法) |
| 来宾工作目录 | `C:\rktest\` | `tools/virt/run-in-guest.ps1` 的 `$GuestWorkDir` |

改虚拟机名或账户时，两份脚本与 `unattend-guest.xml` 三处要同时改，见[来宾内测试运行的依赖](guest-run/README.md#依赖的虚拟机与路径)。密码不在仓库里：`-GuestPassword` 或 `%LOCALAPPDATA%\gpu-win\guest-password.txt`，不需要改这三处。

### 画面安全

来宾里的测试程序以 `-NoNewWindow` 启动，不产生可见画面。板上运行的回归脚本会在屏幕上绘制画面，这些画面符合不闪烁规则。画面规则见[测试画面的防闪烁规则](../../testing/display-safety.md)。

### 板上的前提

- 系统是 Windows 11 IoT 企业版 LTSC ARM64，26100（开发板实测）。
- 脚本以管理员身份运行 pwsh 7。`bcdedit`、`diskpart`、建虚拟机都要管理员。
- 改可选组件（修改系统设置）、拷 5.1 GB 映像、开虚拟机监控程序的那次启动（可能停止响应或蓝屏）、断电重启（要有人在开发板旁），这四件事做之前先确认。

## 不归本中模块

| 不管什么 | 归谁 |
|---|---|
| 半虚拟化开关、能力位、观测日志 | [能力声明与观测日志](../kmd-pv/caps/README.md) |
| 虚拟机进程的权限与优先级 | [虚拟机进程的权限与优先级](../kmd-pv/vm-process/README.md) |
| 各组取值的含义与取数方式 | 各小模块的 `reference.md` |
| 开发板的一般操作、蓝屏与恢复 | [开发板测试](../../testing/board/README.md)、[恢复脚本](../../install/setup/recovery/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [Hyper-V 状态探针](hyperv-probe/README.md)（`VRT-PLAT-PROBE`）：只读收集板上的虚拟化状态：组件、启动项、VBS、CPU 标识、Hyper-V 事件、可分区 GPU。
- [一次性启动与回退](hv-boot/README.md)（`VRT-PLAT-BOOT`）：复制启动项，只在复制项上开虚拟机监控程序；启动失败时自动回到原启动项。
- [来宾虚拟机搭建](guest-vm/README.md)（`VRT-PLAT-VM`）：用 IoT LTSC ARM64 映像建第 2 代虚拟机，拷驱动库，加 GPU 分区适配器。
- [来宾内测试运行](guest-run/README.md)（`VRT-PLAT-RUN`）：经 PowerShell Direct 把测试程序拷进来宾、运行并取回输出。
<!-- docs-tree:end -->
