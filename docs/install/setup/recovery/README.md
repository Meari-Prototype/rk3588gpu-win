---
id: INS-SET-RECOV
title: 恢复脚本
paths:
  - tools/resident-recover.ps1
  - tools/recover.sh
  - tools/recover-disable-mcdm.sh
---
# 恢复脚本

本模块是驱动装坏后的三条恢复通路：开发板上不卸载驱动的开关、Armbian 下的离线救援，以及只计算变体的驱动改名。

## 职责

- 负责：桌面还在、但 D3D 用户态驱动崩溃循环或虚拟显示器状态不对时改开关（`resident-recover.ps1`）；Windows 开不了机时在 Armbian 里禁用 GPU 内核驱动、移走测试 ACPI 表、取回日志（`recover.sh`）；只计算变体的驱动文件单独禁用（`recover-disable-mcdm.sh`）。
- 不负责：装包与升级（归[常驻安装与升级](../resident/README.md)）。

旧显示路径已退役。`resident-recover.ps1` 没有 `display-legacy` 与送帧开关。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 用户态驱动与虚拟显示器开关 | `INS-SET-RECOV-UMD` | 五个模式：看清楚现状、拒掉用户态驱动、写回拒绝名单、停用与启用虚拟显示器 | `tools/resident-recover.ps1` 的 `Show-Status`、`Set-Deny`、`Restart-Dwm`、`Set-IddEnabled` |
| Armbian 离线救援 | `INS-SET-RECOV-OFFL` | 在 Windows 卷上查状态、收日志、改名禁用驱动、移走表；按 INF 的 `Class` 挑目录改只计算变体的驱动 | `tools/recover.sh`、`tools/recover-disable-mcdm.sh` |

## 边界

- 只改设备状态、注册表开关、拒绝名单文件和文件名；不改驱动源码，不重新生成驱动包。
- `recover.sh` 只处理 GPU 内核驱动和测试 ACPI 表。虚拟显示器与拒绝名单的问题在 Windows 侧用 `resident-recover.ps1`。
- `recover.sh` 不重启开发板。救援做完后由操作者重启开发板进入 Windows。
- 不判断故障原因：脚本只给出状态、日志和改过的对象，判断由操作者做。

## 代码位置

| 脚本 | 运行在哪里 | 入口 |
|---|---|---|
| `tools/resident-recover.ps1` | 开发板的 Windows，管理员 PowerShell 7 | 装包时复制到 `C:\rock5t\gpu\tools\` |
| `tools/recover.sh` | 开发板的 Armbian，root | 同一位置在 Armbian 下是 `/workspace/rock5t/gpu/tools/recover.sh` |
| `tools/recover-disable-mcdm.sh` | 开发板的 Armbian | 在驱动包里；装包脚本不复制它，要手工拷到 Armbian |

- `C:\rock5t\gpu\tools\` 是固定位置：桌面全黑时也能从 ssh 启动后运行。
- 两个 `.sh` 文件必须用 LF 换行。

## 依赖

- `install-gpu.ps1` 与 `install-resident.ps1` 把 `recover.sh`、`resident-recover.ps1` 等脚本复制到 `<GpuRoot>\tools\`。`recover-disable-mcdm.sh` 不在复制清单里，要手工拷。
- `fetch-logs.ps1 -FromArmbian` 调用 `recover.sh pull-logs` 收集日志。
- `resident-recover.ps1` 依赖 GPU 设备实例 ID `ACPI\RKCP3005\0` 与虚拟显示器实例 ID 的匹配式。设备 ID 的来历见 [GPU 设备节点](../../acpi/gpu-node/README.md)。
- 日志里的检查点和风险点归 GPU 内核驱动，见 [内核日志](../../../kmd/diagnostics/kernel-log/README.md)。

## 本目录的文件

- [design.md](design.md)：为什么这样恢复。
- [reference.md](reference.md)：参数、模式、命令、退出码、输出。
- [testing.md](testing.md)：单元测试、开发板测试与验证记录。
- [troubleshooting.md](troubleshooting.md)：出了什么问题用哪个命令，做完怎样确认。
