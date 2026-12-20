---
id: INS-SET-FIRST
title: 首次安装
paths:
  - tools/install-gpu.ps1
  - tools/uninstall-gpu.ps1
  - tools/install-vulkan.ps1
---
# 首次安装

本模块在没有 ACPI 表和驱动的系统上，第一次放入测试 ACPI 表、装入一个驱动变体，以及把这两样卸掉。

## 职责

- 负责：放入测试 ACPI 表 `System32\ACPITABL.DAT`，只能有一张表；按变体装一个驱动包；装后核对设备、版本、固件和运行映像，失败时回退到留档 KMDF 包；可选安装 Vulkan ICD；卸载时删驱动包、移走表、撤掉 Vulkan ICD。
- 不负责：一条命令装全部组件、按组件跳过与换表（归[常驻安装与升级](../resident/README.md)）；ACPI 表的编译与节点资源声明（归[ACPI 表](../../acpi/README.md)）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 核包与包形态 | `INS-SET-FIRST-PKG` | 按 `SHA256SUMS` 逐件核哈希，识别平铺的 KMDF 包与 `wddm\`、`mcdm\` 变体包，核表头与 D3D 用户态驱动的件式 | `Test-PackageSums`、`Test-KmdfInf`、`Get-AcpiHeader`、`$VariantInfo` |
| 放表与装变体 | `INS-SET-FIRST-DRV` | 备份 SYSTEM、放表、装选中的变体、重启设备、装后核对与回退；形态互换时只核对绑定 | `Install-DriverPackage`、`Restart-GpuDevice`、`Test-WddmInstall`、`Get-ClassSwitchDecision`、`Invoke-Rollback` |
| 可选组件的注册 | `INS-SET-FIRST-OPT` | 装或撤 Vulkan ICD；只计算变体写两把 OpenCL 全局键，换回 wddm 变体时删除，键为空时连键删除 | `install-vulkan.ps1`、`Remove-OpenClKhronos`、`Get-KhronosKeyCleanup`、`Open-KhronosKey` |
| 卸载 | `INS-SET-FIRST-UNINS` | 撤 ICD、下电、删驱动包、移走表 | `tools/uninstall-gpu.ps1` |

## 只计算变体

只计算变体用 `-Variant mcdm` 装，设备类是 `ComputeAccelerator`。它不在显示类，OpenCL 加载器按适配器找不到它。因此装完驱动后由安装脚本写两把 Khronos 全局键，并把四件 OpenCL 文件拷到 `C:\rock5t\gpu\opencl\`。装回 wddm 变体与卸载都会删掉这两把键与这个目录。写什么键、值名是什么、失败时记什么，见[ICD 注册](../../../compute/opencl-reg/icd/README.md)（`CMP-REG-ICD`）的"只计算变体的注册"一节。

### 形态互换要重启

普通变体的设备类是 `Display`，只计算变体的设备类是 `ComputeAccelerator`。两种变体互换时，设备类在装包时切换，新类在重启后才生效。重启前设备状态为 `Error`、问题码 43，这是预期现象，不表示安装失败。开发板实测：两个方向装包后设备都是 `Error`、问题码 43；重启后都是 OK。

当装前设备类与目标变体的类不同时，`install-gpu.ps1` 不按设备状态与问题码判定，只核对设备是否已绑定到本包的 INF 与版本（`Get-ClassSwitchDecision`）：

- 已绑定：输出一行 `device class <原类> -> <目标类> … takes effect after a reboot`，以退出码 3010 结束，不回退。
- 没有绑定：判为失败，回退到留档 KMDF 包。

以下情形按常规装后核对判定：装前类与目标类相同（同一变体装包、覆盖升级）；装前读不到设备类；装前设备或要装的包是 KMDF 包的 `System` 类。

常驻入口 `install-resident.ps1` 从只计算变体切回普通变体时，不把这个 3010 判为失败，其余各步执行完后以 3010 结束。`kmd` 行与判据见[常驻安装与升级](../resident/README.md)"做什么"表的"从计算变体切过来"一行。

### 只计算变体下的屏幕

只计算变体不驱动显示，显示类没有设备。`DisableAutoAcpiPostDeivce` 设成 0 或 1，系统都不另建微软基本显示适配器。开机后没有驱动刷新屏幕，画面停在开机的最后一帧：固件的标志、版本行与菜单，加 Windows 开机的转圈。这时 Windows 仍然运行，用 ssh 操作。切回普通变体并重启后，屏幕恢复桌面。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 从源码到驱动包：编译、打包、签名 | [驱动包](../../package/README.md) |
| 一条命令装全部组件，以及按组件跳过 | [常驻安装与升级](../resident/README.md) |
| ACPI 表的编译与设备节点的资源声明 | [ACPI 表](../../acpi/README.md) |
| INF 装了哪些文件与注册值 | [INF](../../package/inf/README.md) |
| 装不上、开不了机后的恢复 | [恢复脚本](../recovery/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `tools/install-gpu.ps1` | 核包、放表、装一个驱动变体、拷工具、调用 Vulkan 安装 |
| `tools/uninstall-gpu.ps1` | 删驱动包、移走表、撤 Vulkan ICD |
| `tools/install-vulkan.ps1` | 安装、核对、卸载 PanVK ICD |

## 依赖

- 依赖：[驱动包](../../package/build/README.md) 的输出。包内要有 `ACPITABL.DAT`、`SHA256SUMS`、测试证书和固件。
- 被依赖：[常驻安装与升级](../resident/README.md) 调 `install-gpu.ps1` 的 `wddm` 变体装内核驱动。只出 `wddm\`、`mcdm\` 的包也能装；`idd\` 缺省随包出，`-NoIdd` 才不带（`tools/build.ps1`）。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 全新系统的安装顺序、装后判据、与常驻安装的区别、卸载做什么与不做什么 |
| [reference.md](reference.md) | 三个脚本的参数、互斥关系、退出码、日志和安装位置 |
| [testing.md](testing.md) | 单元测试覆盖什么、开发板上怎么验（首次安装与形态互换）、验证记录 |
