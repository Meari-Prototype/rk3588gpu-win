---
id: DSP-PROT-OPM
title: OPM 如实回答
paths:
  - driver/qiname.h
  - driver/ddi.c
  - driver/ddi_misc.c
  - test/hosttest_core.c
---
# OPM 如实回答

系统在每次添加 GPU 设备时经 `DxgkDdiQueryInterface` 查询一组接口 GUID，OPM 的四个版本在里面。本驱动没有厂商 OPM 许可与证书，按微软的规定对这些接口返回 `STATUS_NOT_SUPPORTED`；日志写明接口名与原因，并在查询 OPM 第 1 版时紧接一行受保护内容能力汇总。返回值不改。

## 职责

- 回答接口查询：在 2.7～3.1 档，OPM 四个版本与名表里其余没有实现的接口一律返回 `STATUS_NOT_SUPPORTED`；名表里由本驱动交出的接口是例外：I2C 两版、被动散热与显示诊断接口（`{962639F3-…}`，交出第 1 版，归 [显示诊断接口](../../../kmd/diagnostics/display-diag/README.md)）。3.2 档另对 WDDM 特性接口 GUID 交出特性接口，那一条归 [接口版本升级与特性接口](../../../kmd/lifecycle/ddi-upgrade/README.md)，不在本模块；其余 GUID 仍然返回 `STATUS_NOT_SUPPORTED`。`RkgDxgkQueryInterface`（`driver/ddi_misc.c`）在 3.2 档先判特性接口的 GUID。
- 日志写名字与原因：每次接口查询一行 `I`，GUID 后写接口名，返回 `STATUS_NOT_SUPPORTED` 时末尾写原因。名表在 `driver/qiname.h`，`RkgQiLookup` 按 GUID 查名字、原因与类别。
- 能力汇总行：查询 OPM 第 1 版（`{BF4672DE-…}`）并返回 `STATUS_NOT_SUPPORTED` 后紧接一行 `protected content: …`。系统每次添加设备只查询一次 OPM 第 1 版。因此，开发板实测每次添加设备有一行。
- 模拟复制保护：`DxgkDdiSetTargetAnalogCopyProtection` 不挂接，板上没有模拟输出 `[SDK: km/dispmprt.h:2926]`。`DriverEntry` 的初始化表没有这一项（`driver/ddi.c`）。

## 返回值为什么不改

- 微软规定：显示微型端口驱动不支持 OPM 接口时，`DxgkDdiQueryInterface` 必须返回 `STATUS_NOT_SUPPORTED` [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/retrieving-the-opm-ddi]。
- 另一种文档允许的“不支持”是交出接口、在取证书一步返回 `STATUS_GRAPHICS_OPM_NOT_SUPPORTED`（`0xC01E0500`，含义是厂商没有签 OPM 许可或硬件不符合 OPM 规则）[SDK: km/ntstatus.h:18561]。要多写约 150 行，只有探针显示应用不能正常退回时才考虑。
- 开发板实测：每次添加设备，系统依次查询 21 个 GUID、22 次，全部返回 `0xc00000bb`。
- 支持 OPM 要厂商签 OPM 许可并内置驱动证书；本驱动没有，因此不提供接口。

## 边界

- OPM 接口本身不做：交接口、证书、受保护输出要 OPM 许可，归“暂缓”项。
- 每种接口“为什么不提供”的原因与类别由名表给出；HDCP 状态查询与诊断 Escape 归 [接收端 HDCP 能力探测](../hdcp-sink-probe/README.md)（`DSP-PROT-SINK`），受保护会话 DDI 与能力位归 [受保护会话与硬件保护分配](../protected-session/README.md)（`DSP-PROT-PSESS`）。
- 应用侧得到哪个错误码，微软文档没写；由用户态探针在开发板上核对，不归内核。
- 能力汇总行只描述现状，不由此查询驱动行为。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/qiname.h` | 接口名表：17 个 GUID 的名字、原因与类别；header-only 纯函数，主机单测直接包含 |
| `driver/ddi_misc.c`、`driver/ddi.c` | `RkgDxgkQueryInterface` 本体（返回不支持，`ddi_misc.c`）与 `RkgLogQueryInterface`（日志与能力汇总行，`ddi.c`） |
| `test/hosttest_core.c` | H42 组：开发板 22 条接口查询的 GUID 文本逐条查名表 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

名表不包含内核头，只用定宽整数与字符串（`driver/qiname.h`）。`RkgLogQueryInterface` 在每次接口查询时调用名表；主机单测 H42 编同一份（`test/hosttest_core.c`）。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [reference.md](reference.md) | 两种日志行的格式与含义、接口名表 |
| [testing.md](testing.md) | `opmprobe` 的用法、每行输出的含义与验证记录 |
