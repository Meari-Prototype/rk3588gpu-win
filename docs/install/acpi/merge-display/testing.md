# 显示资源并入 GPU 节点的测试

本文写两步并入各查什么：第 4 路中断是否进 CPU 侧的中断表、显示控制器节点是否已删除、六块显示窗口是否取自 `GPU0` 的资源表。

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `INS-ACPI-DISP resource windows` | 旧表一块内存、六块内存、七块内存时 `RkgDispCalcWinFromRes` 的返回值；个数、类型、长度不符的资源序号与取值（这组输入是并入显示那一步的 1、6、7 块表；现行表二十三块） | `pwsh -NoProfile -File test\run.ps1` |
| `INS-ACPI-DISP gamma window resource` | 第 7 块 Gamma 窗口的判定与最小长度；长度不足时整表按固定地址处理 | 同上 |

- 输入含开发板实值：六块内存的表按开发板启动日志的五块窗口基址与长度输入；七块的按 `acpi/gpu0-ssdt.asl` 再加 Gamma `0xFDD95000`/`0x1000`。
- 第 4 路中断不进 `Irq[]` 的行为在 `driver/device.c` 的 `GpuParseResources` 里，主机自测不覆盖这段资源枚举；开发板侧看启动日志。

## 编译脚本的断言

`tools/build-ssdt.ps1` 核对二十三块窗口与三十一路中断的基址与长度，以及全表没有 `Device (DSP0)` 与 `"RKCP3006"`。参数与检查分组见 [GPU 设备节点的检查](../gpu-node/testing.md)。

## 开发板测试

1. 装驱动包并重启，看内核日志的 `start device: display windows from the ACPI resource list` 行。

   结果：五块窗口的基址与长度与 `_CRS` 一致。

2. 看同一段日志的 Gamma 行。

   结果：七块内存的表打 `gamma LUT window from the ACPI resource list: 00000000fdd95000/1000`；六块内存的表打 `gamma LUT window self-mapped at fixed address 0xfdd95000/1000`。

3. 看 `ACPI\RKCP3006\1` 的设备记录。

   结果：不存在，只有 `CM_PROB_PHANTOM` 的 PnP 记录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | 0.0.1025.1552 | 六块内存的表：五块显示窗口取自资源表，Gamma 按固定地址自映射；`ACPI\RKCP3006\1` 不存在 |
| 2026-10-27 | 0.0.1027.1150 | 七块内存的表：五块显示窗口与 Gamma 都取自资源表，Gamma 映射 4096 字节 |
