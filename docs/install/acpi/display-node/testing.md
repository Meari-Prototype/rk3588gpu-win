# 显示控制器节点的测试

开发板不出现 `ACPI\RKCP3006` 设备，显示窗口从 `GPU0` 的资源表取得。本文写这两件事怎么核对。

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `INS-ACPI-DISP resource windows` | `RkgDispCalcWinFromRes`：旧表一块内存、六块内存、七块内存、个数或类型不符时的返回值与日志取值 | `pwsh -NoProfile -File test\run.ps1` |
| `INS-ACPI-DISP gamma window resource` | 第 7 块 Gamma 窗口的位置与最小长度、长度不足时整表按固定地址处理 | 同上 |
| `INS-ACPI-DISP video irq resources` | 八块内存与六路中断：前 7 块照旧判定出六块显示窗口，中断描述符不改变判定结果 | 同上 |

- 三个组在 `test/hosttest_disp.c`，由 `test/run.ps1` 的显示单测一步运行。
- 输入包含开发板上的实值：`acpi/gpu0-ssdt.asl` 的八块窗口，以及开发板启动日志里的五块窗口基址与长度（开发板实测：`vop2 0xFDD90000/0x4200`、`hdmi0 0xFDE80000/0x20000`、`hdmi1 0xFDEA0000/0x20000`、`phy0 0xFED60000/0x10000`、`phy1 0xFED70000/0x10000`）。

## 编译脚本的断言

`tools/build-ssdt.ps1` 检查全表没有 `Device (DSP0)`、没有 `"RKCP3006"`，并核对 `_CRS` 的二十三块内存窗口与三十一路中断（前 7 块是显示窗口与 Gamma，第 8 块起是视频窗口与 DP0、vop_mmu、RGA3、IEP2）。参数与检查分组见 [GPU 设备节点的检查](../gpu-node/testing.md)。

## 开发板测试

1. 装包含新表的驱动包，重启开发板。

   结果：`ACPI\RKCP3006\1` 不存在；PnP 设备记录 `present=False`、`problem=CM_PROB_PHANTOM`。

2. 看内核日志的 `start device: display windows from the ACPI resource list` 行。

   结果：五块窗口的基址与长度与 `_CRS` 一致；VOP2 映射长度为 16896 字节（`0x4200`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | 0.0.1025.1552 | `ACPI\RKCP3006\1` 不存在（`CM_PROB_PHANTOM`）；五块显示窗口取自资源表 |
| 2026-10-27 | 0.0.1027.1150 | 同上，GPU 设备状态正常，显示上下文创建的 VOP2 映射取自资源表 |
