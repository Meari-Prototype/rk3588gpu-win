---
id: INS-SET-UNINS
title: 完整卸载
paths:
  - tools/uninstall-gpu.ps1
---
# 完整卸载

删除本项目的驱动包、设备、服务与旧位置的文件，撤销 Vulkan 与 OpenCL 的注册，并把测试用的 ACPI 表挪出系统目录。

## 职责

- 负责：`tools/uninstall-gpu.ps1` 的清单与次序。按清单删驱动包、虚拟显示器的设备节点、服务与旧位置的文件；撤 Vulkan ICD 与只计算变体的 OpenCL 注册；挪走测试 ACPI 表；删安装中途留下的测试证书。
- 负责：`-DryRun` 的计划输出。它与真实运行走同一组清单函数，只在执行处分支，末行写出要删的对象数。
- 不负责：生成、盖章与签名驱动包，归[驱动包](../../package/README.md)与[构建与打包](../../package/build/README.md)。
- 不负责：各 INF 的写法与 `infverif` 的核对，归[通用驱动合规](../../package/dch/README.md)。
- 不负责：内核驱动与用户态组件自己写的注册表值（MFT、Vulkan、OpenGL、虚拟显示器配置等）以外的系统设置；本脚本之外的部分见[设计](design.md)的"留着的项目"。
- 不负责：Hyper-V 来宾里的副本。来宾是独立的系统，由来宾自己卸载。

## 代码位置

| 文件 | 内容 |
|---|---|
| `tools/uninstall-gpu.ps1` | 板上以管理员运行的卸载脚本。清单是 `ConvertFrom-PnputilEnumDrivers`、`Get-UninstallPackagePlan`、`Test-IddDeviceNode`、`Get-UninstallServicePlan`、`Get-UninstallFilePlan` 与 `Get-SsdtPlan` 的结果；`Format-UninstallPlan` 把计划排成输出行。执行段按清单删包、删设备、删服务、删旧文件、按指纹删证书、挪 ACPI 表。 |

## 删什么

| 类 | 删什么 | 判据 |
|---|---|---|
| 驱动包 | `Provider Name` 是 `ROCK5T local` 的包，以及补丁版 `pl330dma` | `pnputil /enum-drivers` 的 `Provider Name` 与 `Signer Name` |
| 设备 | 实例路径匹配 `^(ROOT\|SWD)\\.*RK3588IDD` 的节点，在场与不在场 | 旧根设备与扩展 INF 建出的组件设备；`SWC\RKCP3005_RK3588IDD` 是组件设备的硬件 ID，不是实例路径 |
| 服务 | 八个名字中服务键还在、且没有在场设备用的 | `DEVPKEY_Device_Service` |
| 旧位置的文件 | 旧的固件目录、`drivers\UMDF\rk3588idd.dll`、`drivers\rk3588*.sys` | 没有服务的 `ImagePath` 指向它 |
| 证书 | 指纹是本项目两张测试证书之一，且保留的驱动包均未使用它签名 | 安装过程中断时留下的证书 |
| ACPI 表 | OEM `RKCP  `、Table `RKGPU   ` 的那张表 | 表头；挪到备份目录，不删 |

清单、次序与留着的项目见[设计](design.md)；参数、输出行与退出码见[参考](reference.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[驱动包](../../package/README.md)（`INS-PKG`）
被依赖：[驱动热更新](../../hot-update/README.md)（`INS-HU`）、[开发板测试](../../../testing/board/README.md)（`TST-BRD`）、[诊断与开发板辅助](../../../testing/helpers/README.md)（`TST-HLP`）、[启用与配置](../../../virtual-display/config/README.md)（`VDP-CFG`）、[平台与工具](../../../virtualization/platform/README.md)（`VRT-PLAT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：清单、次序、只按清单删的规则、留着的项目与设计选择。
- [reference.md](reference.md)：参数、输出行、退出码与清单表。
- [testing.md](testing.md)：单测、电脑自测、开发板判据、开发板切片、判据汇总与验证记录。
- [board-checks.psd1](board-checks.psd1)：开发板切片 `dryrun`（只演练）与 `full`（完整卸载并重新安装）。
