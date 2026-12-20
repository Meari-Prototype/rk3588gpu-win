---
id: VRT-PLAT-BOOT
title: 一次性启动与回退
paths:
  - tools/board/hv-boot.ps1
---
# 一次性启动与回退

上级：[平台与工具](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

用 Windows 启动管理器自己的一次性启动项，只在复制出来的 `rk-hv-probe` 启动项里开一次虚拟机监控程序。下一次启动回到原来的启动项，不需要人工干预。

## 职责

- 记下 `{current}` 的 `hypervisorlaunchtype` 原值，再把它设成 `Off`（`prepare`）。
- 复制 `{current}` 建描述为 `rk-hv-probe` 的启动项，设成 `Auto`，从显示顺序里去掉，设为一次性启动项（`arm`）。
- 去掉一次性启动项（`disarm`）。
- 删 `rk-hv-probe`，把 `{current}` 写回原值，删状态文件（`cleanup`）。
- 打印 `{current}`、`rk-hv-probe`、`{bootmgr}` 一次性启动项的现状（`status`）。

## 为什么用一次性启动项

本板不设 `BootNext` 的重启与蓝屏后的开机按固件 `BootOrder` 进行（正常重启回 Windows 用 `tools/board/reboot-wait.sh`，见[开发板测试 › 一次上板的全过程](../../../testing/board/README.md#一次上板的全过程)）。开虚拟机监控程序的那一次启动要临时换成 `rk-hv-probe`，下一次自动回到不开的启动项。

固件的一次性启动项（`{fwbootmgr}` 的 `bootsequence`）与 Windows 启动管理器的一次性启动项（`{bootmgr}` 的 `bootsequence`）是两个不同的对象，可以同时存在。开发板实测：`arm` 之后用 `reboot-wait.sh`（它设固件的 `BootNext` 让下一次进 Windows）重启，监控程序在探针启动项里启动；据此两者同时生效 `[推断]`。本模块只改后者。让固件下一次进 Windows 是重启开发板那一步的事，不归本模块管。

## 边界

- 只改三个对象：`{current}` 的 `hypervisorlaunchtype`、描述为 `rk-hv-probe` 的启动项、`{bootmgr}` 的 `bootsequence` 与 `displayorder`。
- 不改固件的启动项（`{fwbootmgr}`），也不改 `{bootmgr}` 的 `default` 与 `timeout`。
- 不启用也不停用 Hyper-V 组件。那是 `DISM` 的事。
- 不判断虚拟机监控程序能不能起来。判据取[状态探针](../hyperv-probe/README.md)的输出。

## 代码位置

- 脚本：`tools\board\hv-boot.ps1`。
- 状态文件：`C:\rock5t\virt\hv-boot-state.json`。字段见 [reference.md](reference.md) 的"状态文件"一节。

## 依赖

- 板上要 pwsh 7 与 `bcdedit`，并且以管理员身份运行。不是管理员时 `bcdedit` 拒绝读写，脚本打 `unreadable exit=<码>`。
- 状态探针读同一批启动项，解析规则相同。两个脚本的输出可以互相对照。

## 本目录的文件

- `README.md`：本文。
- `reference.md`：五个子命令各自执行的 `bcdedit` 命令、每一步的读写核对、状态文件字段与 `-WhatIf`。
- `troubleshooting.md`：启动停止响应、蓝屏、自动修复画面三种情况的恢复步骤，以及脚本打 `FAIL` 时的处理。
