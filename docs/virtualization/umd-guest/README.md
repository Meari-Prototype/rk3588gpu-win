---
id: VRT-GST
title: 用户态的来宾适配
paths: []
---
# 用户态的来宾适配

上级：[虚拟化](../README.md)。各模块总索引见[文档总入口](../../README.md)。

本中模块让来宾里的程序用上宿主的 GPU。来宾只装用户态驱动，调用经来宾的虚拟渲染设备（VRD）转到宿主。四个小模块改的是同一次调用上的不同环节，结论写在下级文档里。本文写它们怎样接起来、来宾里的用户态驱动从哪里来。开关与日志的位置、来宾里不走的路径也写在这里。

## 四个小模块怎样配合

一次来宾调用从安装驱动包到发出第一条私有数据，经过四段，每段归一个模块：

| 序 | 什么时候 | 归谁 | 做什么 |
|---|---|---|---|
| 1 | 安装驱动包时 | [INF 与驱动库](inf/README.md) | 把文件装进宿主驱动库，写四套装入路径的注册值 |
| 2 | 建来宾硬盘时 | 平台与工具的建盘脚本 | 把宿主驱动库整目录拷进来宾的 `HostDriverStore` |
| 3 | 程序启动时 | [Vulkan 与 OpenGL 的注册](icd/README.md) | 加载器读注册值，系统把路径翻译到来宾，垫片装实体 |
| 4 | 打开适配器、建分配、提交时 | [D3D 用户态驱动](d3d/README.md)、[kmod Windows 后端](kmod/README.md) | 认适配器、读开关、写日志；把私有数据送到宿主 |

第 2 段的步骤在本中模块之外，见[来宾虚拟机的搭建与运行](../platform/guest-vm/reference.md)的"Disk：做来宾硬盘"。

四段之间没有共享的数据结构，只有两样约定：

- 驱动库里的文件名与四套注册值由第 1 段定，第 3、4 段按名字用。D3D 用户态驱动的四份 DLL 走 `UserModeDriverName`，另三套走图形接口的注册值，见 [INF 与驱动库](inf/README.md)。
- 驱动库目录名是 `rk3588gpu.inf_arm64_<16 位十六进制>`，由服务键 `rk3588gpu` 的 `ImagePath` 取出（`tools/virt/new-guest-vm.ps1` 的 `Get-DriverStoreInfo` 与 `Get-DriverStoreDirName`）。第 2 段按它拷目录，第 3 段按它翻译路径。

## 来宾里的用户态驱动从哪里来

来宾里的用户态驱动只有一份：宿主驱动库目录的整目录副本，落在 `<来宾系统盘>:\Windows\System32\HostDriverStore\FileRepository\<目录名>\`。装进进程的都是这一份里的文件。装入的有 D3D 运行时、Vulkan 加载器、系统 `opengl32.dll` 与 OpenCL 加载器。这个位置与装入者的对应关系见 [INF 与驱动库](inf/README.md)与 [Vulkan 与 OpenGL 的注册](icd/README.md)。

由此有两条跨模块的后果：

- 副本只在建盘时取一次，宿主上的驱动升级不会自动跟到来宾。驱动库目录名由安装后的服务键 `ImagePath` 生成，同一块开发板装不同的驱动包会得到不同的目录名（开发板实测）。换驱动包要重建来宾硬盘，旧副本的路径指不到新文件；重建用 `-Stage Disk -Recreate`，见[来宾虚拟机的搭建与运行](../platform/guest-vm/reference.md#Disk：做来宾硬盘)。
- 来宾里没有内核驱动与固件。它们留在宿主，来宾这一侧由 VRD 接住用户态驱动发下来的调用。

## 开关与日志在哪里

来宾里不另设配置文件。用户态的两类开关与日志都在与宿主相同的位置：

| 对象 | 位置 | 来宾里 |
|---|---|---|
| D3D 用户态驱动的四处来源 | 环境变量、适配器键的 `RK_UMD_FL100`、`C:\rock5t\` 下的文件、DLL 同目录文件 | 四处都可用，次序与宿主相同 |
| kmod 的开关 | `PAN_WDDM_*` 环境变量 | 同样可用，不随适配器类型变，见 [kmod Windows 后端 › 设备内存](../../umd-common/kmod-win/device-memory/reference.md#开关) |
| D3D 用户态驱动的日志 | `C:\rock5t\tmp\d3d10umd-<pid>.log` | 目录由建盘脚本在来宾硬盘上建好（`tools/virt/new-guest-vm.ps1` 的 `guest-rock5t-dir` 一步） |
| 日志取回 | `run-in-guest.ps1` 从来宾 `C:\rock5t\tmp\d3d10umd-*.log` 取 | 目录不在时不取，也不报错，见[来宾内测试运行](../platform/guest-run/README.md#依赖的虚拟机与路径) |

开关的每一路、取值与日志行原文见 [D3D 用户态驱动 › 开关与日志](d3d/reference.md)。kmod 的开关表在 [kmod Windows 后端 › 设备内存](../../umd-common/kmod-win/device-memory/reference.md)。

## 哪些路径在来宾里不走

没有。用户态这一侧只发七个 Escape（`0xC00`、`0xC04`、`0xC0A`、`0xC0B`、`0xC0C`、`0xC41`、`0xE08`）。七个在码表里都带来宾属性，虚拟机进程可发，因此四个小模块都不按适配器类型关闭路径。两处逐条核对见 [D3D 用户态驱动](d3d/README.md)与 [kmod Windows 后端](kmod/README.md)的"来宾里不走的路径"。

来宾与宿主的用户态路径相同。差别只有两处：日志里的适配器识别位，以及开关多出的适配器键来源。码表的来宾属性归[Escape 与诊断接口的限制](../kmd-pv/escape-policy/README.md)。

## 测试

每个小模块各有一份 `testing.md`，写上板步骤、判据与验证记录。本目录的[上板测试](testing.md)是汇总页：列出四个入口与共用的步骤。单元测试的组名写在各小模块的文档里，命令在各自的 `testing.md` 里。

## 下级模块

<!-- docs-tree:begin -->
- [D3D 用户态驱动](d3d/README.md)（`VRT-GST-D3D`）：识别半虚拟化适配器；改用第 2 版适配器查询回调；来宾里的日志与开关文件位置。
- [kmod Windows 后端](kmod/README.md)（`VRT-GST-KMOD`）：核查私有数据；批量建分配时按消息上限拆分。
- [Vulkan 与 OpenGL 的注册](icd/README.md)（`VRT-GST-ICD`）：来宾里经宿主驱动库找到 ICD；ARM64X 转发在来宾里可用；两个 Vulkan 注册值的类型为 REG_SZ。
- [INF 与驱动库](inf/README.md)（`VRT-GST-INF`）：需要时加拷进虚拟机的子键；过 HLK 的驱动库测试。
<!-- docs-tree:end -->

## 术语

本中模块用到的术语见[虚拟化](../README.md)的"术语"一节：来宾、VRD、VMBus、虚拟机工作进程。
