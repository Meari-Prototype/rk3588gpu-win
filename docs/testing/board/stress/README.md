---
id: TST-BRD-STRES
title: 压力与故障注入
paths:
  - tools/board/stress.ps1
  - tools/board/startfail.ps1
---
# 压力与故障注入

本模块是两个开发板脚本。`stress.ps1` 在给定时长内轮流运行压力程序，统计失败的步骤。`startfail.ps1` 让 GPU 设备在各个注入点启动失败，核对撤销与恢复。注入点是启动流程中的一个位置，走到它就按失败处理（`driver/device.c` 的启动步骤表）。

## 职责

- `stress.ps1` 按固定顺序运行五个步骤，每一步都取退出码与输出（`tools/board/stress.ps1`）。
- 一步失败时另存全文，汇总只记失败次数。
- `startfail.ps1` 写注册表 `Parameters\StartFailAt`，再重启 GPU 设备，使 `StartDevice` 在指定步骤失败。
- 每个注入点取回新增的内核日志与 `SavedLog`，核对撤销记录。
- 核对后删开关、恢复设备、运行一次 `kmtsmoke`。
- 注入点落在哪一步、撤销做什么，见[启动的十步与失败点](../../../kmd/lifecycle/start-stop/design.md#十个注入点)。

## 边界

- 不装包：脚本只运行驱动包里已有的程序，包要事先装好。
- 不改驱动的设置：`StartFailAt` 临时写入，每次注入写一次、失败后立即删除，脚本退出时再清一次。
- 不判功能对错：压力只统计测试程序自报的失败，注入只核对撤销与恢复。桌面是否正常看 Linkr 截图。
- 不取回日志：两个脚本的输出留在开发板的 `C:\rock5t\tmp\` 下。取回用 scp 与[诊断工具](../../helpers/diag-tools/README.md)。
- 不代替回归：完整回归是[回归测试脚本](../regression/README.md)的一条命令。

## 代码位置

| 脚本 | 运行位置 | 做什么 |
|---|---|---|
| `tools/board/stress.ps1` | 开发板 | 压力循环 |
| `tools/board/startfail.ps1` | 开发板 | 启动失败注入、撤销核对与恢复 |

参数、判据与输出行见[参考](reference.md)。运行方法与验证记录见[测试](testing.md)。

## 依赖与被依赖

- 依赖：开发板上的 PowerShell 7 与管理员的 SSH 会话。
- 依赖：`startfail.ps1` 自己核对管理员身份，不是管理员时退出 2。
- 依赖：驱动包目录里有 `kmtsmoke-arm64.exe`、`vulkan\vkgfx.exe` 与 `vulkan\vkcompute.exe`。
- 依赖：驱动读取 `StartFailAt`。不支持这个开关的旧包忽略它，脚本报 `failed_as_expected=0`。
- 依赖：GPU 设备 `ACPI\RKCP3005\0` 在。服务名从设备属性取，取不到时用 `rk3588gpu`。
- 被依赖：无。打包脚本与回归脚本都不调用这两个脚本。

## 本目录文件

- `README.md`：本文件。
- `reference.md`：两个脚本的参数、步骤、判据、输出行与输出文件。
- `testing.md`：运行方法、失败时取哪些证据、验证记录。
