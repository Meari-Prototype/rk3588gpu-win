---
id: INS
title: 安装与发布
paths: []
---
# 安装与发布

本大模块把驱动的一组产物放进 Windows 并让它显示画面：一张声明设备的测试 ACPI 表、一个装着全部组件产物的驱动包，以及装包、升级与恢复用的板上脚本。

## 下级模块怎样配合

| 次序 | 下级模块 | 做什么 | 交给谁 |
|---|---|---|---|
| 1 | [ACPI 表](acpi/README.md)（`INS-ACPI`） | 一张 SSDT 在 `\_SB` 下声明 GPU 设备；表由生成驱动包那一步收进包根 | 安装脚本把它拷到 `System32\ACPITABL.DAT`，Windows 开机加载 |
| 2 | [驱动包](package/README.md)（`INS-PKG`） | 从源码编出两份内核驱动、签好名，按变体分目录，附清单与板上脚本 | 整包拷到开发板，安装脚本按包目录取件 |
| 3 | [安装与恢复](setup/README.md)（`INS-SET`） | 放表、装变体、写开关、升级、回退与恢复 | 开发板的 Windows；Armbian 下另有一套离线救援脚本 |
| 4 | [驱动热更新](hot-update/README.md)（`INS-HU`） | 不重启系统换包的判据、固件落点与用户态驱动换版 | 安装脚本与板上检查脚本按它实现 |

- 整条链上只有安装脚本改系统：它把表放到 `System32\`，把驱动装进驱动库，写注册表开关，停用旧路径留下的设备。生成驱动包不改系统。
- 包内清单是唯一取件依据：安装脚本按包根 `SHA256SUMS` 逐件核哈希，再按变体目录取 `wddm\` 或 `mcdm\` 的 INF 与 `.sys`。
- 包只做测试签名。开发板没开 `TESTSIGNING` 时，首次安装直接停（`tools\install-gpu.ps1`）。

## 共用的数据与位置

| 数据 | 谁写 | 谁读 | 位置 |
|---|---|---|---|
| ACPI 表 | 生成驱动包那一步写进包根；安装脚本放到系统 | Windows 开机 | `System32\ACPITABL.DAT` |
| 驱动包 | 生成驱动包那一步 | 安装、升级、回归与检查脚本 | 板上 `C:\rock5t\drivers\rk3588gpu\<版本>\` |
| 板上工作目录 | 安装脚本建 | 安装、恢复与检查脚本 | `C:\rock5t\gpu\`：`tools\`、`logs\`、`backup\`、`vulkan\` |
| 两个显示开关 | 安装脚本写 | GPU 内核驱动的 `DriverEntry`、系统开机 | `Parameters\GpuDisplay`、`Control\GraphicsDrivers\DisableAutoAcpiPostDeivce` |
| 驱动库目录 | 系统按包内容生成 | 安装脚本、驱动与 D3D 用户态驱动 | `DriverStore\FileRepository\` 下的 `rk3588gpu*.inf_arm64_<哈希>` |
| 拒绝名单文件 | 生成驱动包那一步 | D3D 用户态驱动、恢复脚本 | 驱动库目录里的 `rk_umd_deny.txt` |

- 设备实例 ID 固定为 `ACPI\RKCP3005\0`，安装、恢复与检查脚本都按它找 GPU 设备。
- 旧显示路径的设备与寄存器窗口按[显示资源并入 GPU 节点](acpi/merge-display/README.md)处理；旧显示路径已退役。

## 边界

- 本大模块只决定装什么、装到哪、装不上时怎么退。驱动运行时的行为归各驱动模块：[GPU 内核驱动](../kmd/README.md)、[显示输出](../display/README.md)、[D3D 用户态驱动](../d3d-umd/README.md)。
- 运行时接口（DDI、Escape、私有数据）归各模块自己写，入口见 [GPU 内核驱动 › 用户态接口](../kmd/uapi/README.md)。
- 测试程序的构建与回归脚本的运行见[回归测试脚本](../testing/board/regression/README.md)；本目录只写装包这一步。

## 从空系统到能运行回归

顺序与每一步的结果见[首次安装](setup/first-install/README.md)与[常驻安装与升级](setup/resident/README.md)。入口是包里的 `install-gpu.ps1`，长期 GPU 显示用 `install-resident.ps1`；装完按[回归测试脚本 › 运行方法](../testing/board/regression/README.md#运行方法)运行回归。

- 回归自己会调安装脚本装包，给了 `-Resident` 时改调 `install-resident.ps1`（`tools\run-stage2-t4b.ps1`）；已经在长期 GPU 显示上的开发板不必先手工重装。
- 装包失败、开机失败或桌面出问题时走[恢复脚本](setup/recovery/README.md)。

## 术语

| 术语 | 指代 | 详见 |
|---|---|---|
| 变体 | 驱动包里的一套内核驱动产物，按目录分：`wddm`、`mcdm` | [构建与打包](package/build/README.md) |
| 常驻配置 | 长期 GPU 显示：GPU 内核驱动、D3D 用户态驱动与拒绝名单，加两个开关 | [常驻安装与升级](setup/resident/README.md) |
| 测试签名 | 自签证书签名，开发板开 `TESTSIGNING` 后加载 | [签名](package/signing/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [ACPI 表](acpi/README.md)（`INS-ACPI`）
- [驱动热更新](hot-update/README.md)（`INS-HU`）
- [驱动包](package/README.md)（`INS-PKG`）
- [安装与恢复](setup/README.md)（`INS-SET`）
<!-- docs-tree:end -->
