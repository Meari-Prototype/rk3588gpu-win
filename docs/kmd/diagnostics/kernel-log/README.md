---
id: KMD-DIAG-KLOG
title: 内核日志
paths:
  - driver/log.c
  - driver/rk3588gpu.h
  - driver/wddmif.h
  - driver/logring.h
---
# 内核日志

本模块留住驱动写的日志行。行先进内存环，再在风险点、环里快满时和每秒一次的定时写入里写进磁盘文件，停机时把环尾存进注册表。

## 职责

- 负责：写一行（时间戳、级别、消息）；2 MB 的静态内存环；把环里的新内容追加进写穿文件；文件到上限时轮转（上限与份数由注册表给出，缺省 64 MiB、4 份，保留多代）；停机时把环尾写进持久状态键的 `SavedLog`（`IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState`，不在 `Parameters` 里）；给诊断 Escape、`CollectDbgInfo` 与调度线程提供读取入口；按提交频率出现的行的限频规则（`rk3588gpu.h` 的 `GpuLogSampled`，清单见 [reference.md](reference.md) 的“限频的行”）。
- 不负责：Escape 的编号、输入输出结构与调用者权限，归[诊断类 Escape](../diag-escapes/README.md)（`KMD-DIAG-DESC`）；注册表参数总表，归[注册表参数](../registry/README.md)（`KMD-DIAG-REG`）；各模块自己日志行的含义，归各模块的 `reference.md`。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 环与写一行 | `KMD-DIAG-KLOG-RING` | 行格式、级别、单行上限、环形写入、老化、读环、扫新行判 `W`/`E` | `driver/log.c` 的 `GpuLogWrite`、`GpuLogRead`、`GpuLogTotal`、`GpuLogFileOpen`、`GpuLogScanNew`；`driver/rk3588gpu.h` 的 `GpuLog` 宏与限频的 `GpuLogSampled`、`GPU_LOG_EVERY`；`driver/logring.h` 的 `GpuLogRingOldest` |
| 落盘与轮转 | `KMD-DIAG-KLOG-FILE` | 风险点落盘、128 KB 叫醒、落盘线程、64 KiB 一块、`overwritten` 记号、按上限与份数轮转（最老一份删除、其余依次改名为后一代）、改名失败重试 | `driver/log.c` 的 `GpuLogPersist`、`GpuLogPersistIfOpen`、`GpuLogPersistWorker`、`GpuLogPersistThread`、`GpuLogRotateLocked`、`GpuLogGenName`、`GpuLogRenameToGen`、`GpuLogSetNoOpen`、`GpuLogClose`；`driver/logring.h` 的 `GpuLogShouldWake`、`GpuLogShouldRotate`、`GpuLogRotatePlan`、`GpuLogNextRotateAt`、`GpuLogOverwrittenMarker`、`GpuLogRotateMarker` |
| 注册表与留存 | `KMD-DIAG-KLOG-SAVE` | 驱动对象与服务键路径副本、按系统给出的位置打开参数键与持久状态键、读 DWORD 与字符串、轮转上限与保留份数的读取与越界处理、写 `SavedLog` 到持久状态键、`LiveLog` 的读取、初始化与关闭 | `driver/log.c` 的 `GpuLogInit`、`GpuRegOpenParameters`、`GpuRegOpenPersistentState`、`GpuRegQueryULongSwitch`、`GpuRegQueryULong`、`GpuRegQueryString`、`GpuRegQueryServiceString`、`GpuRegWriteStateBinary`、`GpuLogSaveToRegistry`；`driver/logring.h` 的 `GpuLogLimitBytes`、`GpuLogKeepFiles` |

## 边界

| 不归本模块 | 归谁 |
|---|---|
| Escape 的编号、输入输出结构、调用者权限 | [诊断类 Escape](../diag-escapes/README.md) |
| 注册表参数总表：名字、缺省值、读取时机 | [注册表参数](../registry/README.md) |
| 各模块自己日志行的含义 | 各模块的 `reference.md` |
| 各项计数与故障注入开关 | [诊断计数与故障注入](../counters-fault-injection/README.md) |
| 旧 HDMI 显示驱动的日志文件 `rk3588disp-kernel.log`（已退役，现有的驱动包不再写它） | 旧显示驱动，不属本模块 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/log.c` | 全部实现：环、行格式、落盘、轮转、注册表读写助手、`SavedLog`、扫新行 |
| `driver/rk3588gpu.h` | 对外原型、`GpuLog` 宏与限频宏 `GpuLogSampled` |
| `driver/wddmif.h` | `GpuLogSetNoOpen` 的原型 |
| `driver/logring.h` | 环大小、落盘阈值、轮转判断与两个记号行的拼法；内核与主机单测编同一份 |

调用点按路径分：

| 调用点 | 做什么 |
|---|---|
| `RkgDxgkStartDevice` 的失败出口 | 落盘后写 `SavedLog` |
| `GpuShutdownTeardown` | 拆除前落盘，拆除后再落盘、写 `SavedLog` |
| `RkgDxgkStopDevice` | 经 `GpuShutdownTeardown` 落盘、写 `SavedLog` |
| `RkgDxgkRemoveDevice` | 落盘（不新开文件）、写 `SavedLog`、关文件 |
| `RkgDxgkUnload` | 落盘后关文件 |
| `RkgDxgkSetPowerState` 的 D0 分支 | 期间置“不打开文件”，结束补落一次 |
| `RkgDxgkSetPowerState` 的休眠与关机分支 | 落盘（不新开文件）、写 `SavedLog` |
| `RkgDxgkCollectDbgInfo` | 环尾 16 KiB 拷进系统缓冲 |
| 诊断 Escape 的 `GET_LOG` | 从指定位置读环 |
| 调度线程每轮 | 有 `W`/`E` 行立即落盘，否则最快每秒一次 |
| 落盘线程每秒与环到一半 | 只往已打开的文件写，不新开 |
| MCU 停机 `GpuMcuHaltAndDisable` | 发 HALT 请求后落盘一次（不新开文件） |

## 依赖

- 被所有模块调用：日志是跨模块的，代码只依赖内核 API，不依赖本驱动的其他模块。
- 被读取侧依赖：诊断 Escape 与 `CollectDbgInfo` 只调 `GpuLogRead`、`GpuLogTotal`、`GpuLogFileOpen`。
- 注册表路径来自 `DriverEntry` 的参数 `RegistryPath`，在 `DxgkInitialize` 之前存下。

## 本目录文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 内存环、落盘、轮转、`SavedLog` 的工作原理，IRQL 与加锁，设计选择 |
| [reference.md](reference.md) | 注册表开关、日志行格式、日志文件与 `SavedLog`、读环的入口、工具 |
| [testing.md](testing.md) | 主机自测、开发板判据与验证记录 |
| [troubleshooting.md](troubleshooting.md) | 日志相关现象的查法 |
| [board-checks.psd1](board-checks.psd1) | 判据切片 `volume`：一次 `d3d12probe -sm6` 负载下 15 类限频行各不超过 256 行，`alloc` 与 `pg upd#` 行照写，证据里留整份内核日志量日志量 |
