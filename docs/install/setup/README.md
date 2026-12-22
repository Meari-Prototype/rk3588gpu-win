---
id: INS-SET
title: 安装与恢复
paths: []
---
# 安装与恢复

本中模块是开发板上按场景分开的几条入口：全新系统从零装起、日常覆盖升级与回退、装坏后不卸驱动的恢复，以及完整卸载。旧显示路径已退役。

## 各入口怎样分工

| 场景 | 用哪个 | 入口 | 改什么 |
|---|---|---|---|
| 全新系统，没有 ACPI 表也没有驱动 | [首次安装](first-install/README.md)（`INS-SET-FIRST`） | 包里的 `install-gpu.ps1` | 表、驱动库、开关、Vulkan 注册 |
| 装了驱动，要升到只剩长期 GPU 显示的配置 | [常驻安装与升级](resident/README.md)（`INS-SET-RES`） | `install-resident.ps1` | 在首次安装之上再核对 D3D 用户态驱动注册、停旧设备、写长期显示开关 |
| 出了新包，升级、降级或回退 GPU 驱动 | [常驻安装与升级](resident/README.md)（`INS-SET-RES`） | 同一条命令；回退时对旧包运行 | 同上一行 |
| 桌面还能显示，但合成出错 | [恢复脚本](recovery/README.md)（`INS-SET-RECOV`） | `resident-recover.ps1` | 拒绝名单文件、设备状态 |
| Windows 开不了机 | [恢复脚本](recovery/README.md)（`INS-SET-RECOV`） | Armbian 下的 `recover.sh` | Windows 卷上的表与驱动文件名 |
| 删掉本项目的全部驱动与注册 | [完整卸载](uninstall/README.md)（`INS-SET-UNINS`） | `tools\uninstall-gpu.ps1` | 驱动包、各图形接口注册与 ACPI 表 |

## 共用哪些数据

- 各入口共用板上工作目录 `C:\rock5t\gpu\`：`tools\` 放脚本，`logs\` 放安装与恢复日志，`backup\` 放被换下的表与拒绝名单文件。
- 装包时 `install-gpu.ps1` 与 `install-resident.ps1` 都把恢复脚本拷进 `<GpuRoot>\tools\`，桌面全黑时从 ssh 仍能运行那一份。
- 设备实例 ID 固定为 `ACPI\RKCP3005\0`；旧显示路径的设备是 `ACPI\RKCP3006\1`，虚拟显示器是 `ROOT\...RK3588IDD` 与 `SWD\...RK3588IDD`。
- 两个显示开关只在装包与恢复时写：`Parameters\GpuDisplay` 由 GPU 内核驱动的 `DriverEntry` 读，`Control\GraphicsDrivers\DisableAutoAcpiPostDeivce` 由系统开机读。

## 三者怎样衔接

- 常驻安装用首次安装的脚本装一次内核驱动：那一步带 `-DriverOnly -NoRollback`，随后核 D3D 用户态驱动注册与拒绝名单、停旧显示设备、写两个开关。两件事是先后关系，不是二选一。
- 常驻安装在内核驱动核对通过后才动 ACPI 表：表与包相同不动，不同则先备份旧表再换，以 3010 结束。换表排在驱动之后，因为旧驱动遇到新表的六块显示内存资源会启动失败，而新驱动在旧表上正常工作。
- 恢复只改设备状态、注册表开关与拒绝名单文件，不改驱动包，也不卸载驱动。
- 退出码统一：0 表示做完，3010 表示要重启，1 表示失败。脚本自己不重启，只提示重启开发板进入 Windows。

## 从全新系统到整套配置

1. 按 [首次安装](first-install/README.md) 放表，装普通变体，然后重启开发板。
2. 用同一个包再运行一次首次安装脚本，做装后核对。
3. 要整套常驻配置时，按 [常驻安装与升级](resident/README.md) 运行 `install-resident.ps1`，按末行退出码决定是否再重启。

- 开发板实测：没有本项目 GPU 驱动与 ACPI 表的 Windows 11 26300.10251 上，按此顺序安装成功，期间仅重启一次，见[首次安装的测试](first-install/testing.md#验证记录)。未在 26100 的全新系统上验证。
- 已有驱动的系统无需执行第 1 步。

## 共同前提

- 板上脚本要 PowerShell 7 与管理员权限；`-DryRun` 不要管理员，也不改系统。
- 测试签名要已开，否则首次安装直接停。
- 各脚本的参数、退出码与日志行见各自模块的 `reference.md`。

## 下级模块

<!-- docs-tree:begin -->
- [常驻安装与升级](resident/README.md)（`INS-SET-RES`）：一条命令安装、升级或回退全部组件。
- [首次安装](first-install/README.md)（`INS-SET-FIRST`）：在全新系统上放入 ACPI 表并完成安装。
- [恢复脚本](recovery/README.md)（`INS-SET-RECOV`）：停用用户态驱动或虚拟显示器驱动；在 Armbian 下移除 ACPI 表。
- [完整卸载](uninstall/README.md)（`INS-SET-UNINS`）：删驱动包，清除 Vulkan、OpenGL、OpenCL、MFT 的注册与 ACPI 表。
<!-- docs-tree:end -->
