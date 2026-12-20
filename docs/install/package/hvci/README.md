---
id: INS-PKG-HVCI
title: 内存完整性兼容
paths:
  - tools/board/virt-probe.ps1
  - tools/build.ps1
---
# 内存完整性兼容

内核驱动在打开内存完整性（HVCI）的系统上加载与运行：Driver Verifier 的代码完整性检查；开发板打开内存完整性后运行回归。

- 文档状态：现状。本模块没有自己的代码与开关：内核驱动不为内存完整性分支，是否就绪由 HLK 的一项测试回答，板上现状由虚拟化探针的一组读数回答。

## 职责

- 负责：说明内存完整性就绪怎样判：判据是 HLK 的 `HyperVisor Code Integrity Readiness Test` 一项，目前还没有结果。
- 负责：说明开发板上查内存完整性与虚拟化现状的读法：`tools/board/virt-probe.ps1` 打印 `PROBE deviceguard-status`（`Win32_DeviceGuard` 的 `VirtualizationBasedSecurityStatus`：0 关、1 启用未运行、2 运行中）、`PROBE deviceguard-properties`（同一类的 `AvailableSecurityProperties`）与 `PROBE deviceguard-services`（同一类的 `SecurityServicesRunning`）。
- 负责：说明驱动包在签名一侧的前提：包只做测试签名，`.sys` 用测试证书签、`.cat` 由 `inf2cat` 生成后签，包根放 `rock5t-driver-test.cer`（`tools/build.ps1` 第 4 段）。
- 不负责：驱动包的构建与签名步骤，归[构建与打包](../build/README.md)（`INS-PKG-BUILD`）与[签名](../signing/README.md)（`INS-PKG-SIGN`）。
- 不负责：HLK 认证测试的运行与结果归类。
- 不负责：Driver Verifier 的开法、关法与标志，归[Driver Verifier 运行](../../../testing/conformance/verifier/README.md)（`TST-CONF-VRF`）；现用的命令是 `verifier /standard /driver rk3588gpu.sys`，没有另加代码完整性一项。
- 不负责：虚拟机监控程序的启动项与虚拟化状态的采集，归[一次性启动与回退](../../../virtualization/platform/hv-boot/README.md)（`VRT-PLAT-BOOT`）与[Hyper-V 状态探针](../../../virtualization/platform/hyperv-probe/README.md)（`VRT-PLAT-PROBE`）。

## 代码位置

本模块没有自己的代码，下表是判定与读数用的工具。

| 文件 | 内容 |
|---|---|
| `tools/board/virt-probe.ps1` | `Win32_DeviceGuard` 的三项读数与其余虚拟化状态；只读，不写注册表、不改启动项 |
| `tools/build.ps1` | 第 4 段的测试签名与 `.cat` 生成 |

- 来源与许可：按 MIT 新写。

## 现状与限制

- 开发板上内存完整性缺省关：`PROBE deviceguard-status` 的基线为 0（虚拟机监控程序不运行），因此 HLK 那一项目前判不出结论。
- `PROBE deviceguard-services` 的列表里有 2 时表示 HVCI 在运行；没有 2 时只能说明它没在运行，不能说明就绪与否。
- 限制：驱动包只做测试签名。打开内存完整性的系统是否接受测试签名的驱动，仓库里没有规则也没有实测结论（待核对）。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L3 | HLK 手工运行 | `HyperVisor Code Integrity Readiness Test` 一项 | 开发板装好驱动包并接入 HLK 控制器后，在 HLK Studio 里选中开发板上的 GPU 设备，只勾这一项运行 |
| L3 | 虚拟化状态探针 | `deviceguard-status`、`deviceguard-properties` 与 `deviceguard-services` 三项读数 | `pwsh -NoProfile -File tools\board\virt-probe.ps1` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：[OpenCL 注册与多架构](../../../compute/opencl-reg/README.md)（`CMP-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）、[加载与适配器](../../../d3d9/loading/README.md)（`D9-LOAD`）、[安装与恢复](../../setup/README.md)（`INS-SET`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块的职责与边界、判定与读数的位置、现状与限制。
