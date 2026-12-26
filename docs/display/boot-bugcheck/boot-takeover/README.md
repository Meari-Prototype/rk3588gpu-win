---
id: DSP-BOOT-TAKE
title: 接管开机画面
paths:
  - driver/dispout_post.c
  - driver/dispout_core.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_calc.c
  - driver/dispout_vidpn.c
---
# 接管开机画面

启动设备时向系统查询开机画面信息，并据此确定源 0 的初始模式。

## 职责

- 负责：在 StartDevice 的 PASSIVE 上下文调用一次 `DxgkCbAcquirePostDisplayOwnership`，取得固件帧缓冲的宽、高、行距、格式、物理地址、目标号与 ACPI 号（`RkgDispPostAcquire`，`driver/dispout_post.c`）。
- 负责：当回执成功且宽度非 0 时，把回执的宽高、行距与格式记为源 0 的初始模式（`RkgDispPostTakeoverMode`，`driver/dispout_post.c`）。
- 负责：当回执失败或宽度为 0 时，用接管读回的扫描地址与 VP2 时序寄存器计算回退模式。
- 负责：每次启动记录回执原文与选定的来源。回执的物理地址与读回不一致时另记一行。
- 不负责：读 ESMART2 的扫描地址与 VP2 的时序、判断地址是否可用，归[第一个口接管](../../scanout/port0-takeover/README.md)（`DSP-SCAN-PORT0`）。本模块只读它留下的 `FwScanPa` 与 `Timing`。
- 不负责：停机时把扫描地址写回接管值，归[停机交回](../stop-handback/README.md)（`DSP-BOOT-HAND`）。
- 不负责：蓝屏时把画面写进正在扫描的缓冲，归[蓝屏画面](../bugcheck-screen/README.md)（`DSP-BOOT-BUGC`）。
- 不负责：源模式表、目标模式与 `CommitVidPn`，归[VidPn 与模式枚举](../../topology/vidpn/README.md)（`DSP-TOP-VIDPN`）。本模块只填源 0 的初值。
- 不负责：每帧换扫描地址，归[翻页](../../scanout/flip/README.md)（`DSP-SCAN-FLIP`）。
- 不负责：`DisableAutoAcpiPostDeivce` 是系统设置。当开关为 1 时，回调失败或返回宽度 0 是常态，本模块按回退处理。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_post.c` | `RkgDispPostAcquire` 取回执；`RkgDispPostTakeoverMode` 选回执或回退，填源 0 初值并写日志 |
| `driver/dispout_core.c` | `RkgDispStart` 在读完接管寄存器之前调 Acquire，填好 `FwScanPa` 与 `Timing` 之后调 TakeoverMode |
| `driver/dispout.h` | 两个函数的原型 |
| `driver/dispout_state.h` | `RKG_DISP` 的 `Post.AcquireStatus`、`Post.AcquireInfo` 字段（子结构 `RKG_DISP_POST_ST`）；只经 `driver/dispout.h` 包含 |
| `driver/dispout_calc.c` | `RkgDispCalcSignalFromTiming` 从 VP2 时序换算出回退宽高；读回不合理时返回 CEA-861 1920x1080 |
| `driver/dispout_vidpn.c` | `CommitVidPn` 之后按提交的模式改写 `Src[0].Mode` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[扫描与翻页](../../scanout/README.md)（`DSP-SCAN`）
被依赖：[驱动热更新](../../../install/hot-update/README.md)（`INS-HU`）
<!-- docs-tree:deps:end -->

## 日志

日志前缀是 `disp.post:`。日志里的地址是物理地址，宽度与行距按像素与字节记。

| 日志行 | 含义 |
|---|---|
| `disp.post: acquire: status 0x… w … h … pitch … fmt … pa 0x… target … acpi …` | 系统回调的原始回执。`status` 非 0 或 `w` 为 0 时不能用 |
| `disp.post: acquire: receipt pa 0x… differs from the esmart2 readback 0x…` | 回执与接管读回的扫描地址不同。模式仍取回执，扫描地址与停机交回仍取读回 |
| `disp.post: takeover mode: the acquire receipt is the source 0 initial mode (…x… pitch … fmt …)` | 用了回执 |
| `disp.post: acquire fallback: status 0x… width … -> fb 0x… …x… pitch … A8R8G8B8 (VP2 readback timing 或 CEA-861 1920x1080), source 0 initial mode` | 用了回退。括号里写宽高来自 VP2 读回还是 CEA-861 |

## 本目录的文件

- [design.md](design.md)：回执与读回的分工、回退取值、并发规则与设计选择。
- [reference.md](reference.md)：接管用到的接口、回执字段与取值、回退后各字段的来源、日志行与开关。
- [testing.md](testing.md)：开发板判据与验证记录。
