---
id: TST-CONF-VRF
title: Driver Verifier 运行
paths:
  - tools/run-stage2-t4a.ps1
  - tools/run-stage2-t4b-mem.ps1
  - tools/README.md
  - tools/run-stage2-t4b.ps1
---
# Driver Verifier 运行

在 Driver Verifier 的标准标志下加载 `rk3588gpu.sys`，在开发板上运行内核驱动测试，检查池、IRQL、死锁和 DDI 合规问题。

## 职责

- 设置和清除 Driver Verifier，确认 `rk3588gpu.sys` 在受验证列表里。
- 在 Verifier 下运行内核驱动测试，记录每次的结论。
- 开法、关法、判据和验证记录见 [testing.md](testing.md)。

## 边界

- 只覆盖内核模式驱动 `rk3588gpu.sys`。用户态驱动 `rk3588idd.dll` 的运行时故障由 WUDF verifier 报告，属于内置虚拟显示器驱动，不在本模块。
- 只用 `/standard` 的标准标志，不打开低资源模拟、IRP 日志这类附加标志。
- 不判测试本身的功能结果。功能判据归各测试模块，本模块只看 Verifier 报的问题。

## 代码位置

无专用代码。

- 设置、重启后确认、重启设备、清除的完整流程写在两个早期验收脚本里：`tools/run-stage2-t4a.ps1` 步骤 5 和 `tools/run-stage2-t4b-mem.ps1` 步骤 8。
- `tools/README.md` 把这两个脚本列为旧流程。
- 当前的回归脚本 `tools/run-stage2-t4b.ps1` 只在基线读一次 `verifier /query`，在汇总里打一行 INFO，不设置 Verifier。

## 依赖

- 开发板、测试签名的驱动包、`kmtprobe`（显存管理）与 `kmtsmoke`（提交链与压力）。两个工具在 Verifier 下运行时打印 `[verifier]` 行，测试项与判据见[内核测试工具](../../board/kmt-tools/README.md)。
- 内存管理的验收把"Verifier 下无蓝屏、驱动日志没有 `] E ` 行"作为通过条件之一。

## 本目录文件

- [testing.md](testing.md)：开法、关法、判据、验证记录。
