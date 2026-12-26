---
id: KMD-DIAG-FINJ
title: 诊断计数与故障注入
paths:
  - driver/rk3588gpu.h
  - driver/wddmif.h
  - driver/rk3588gpu_wddm.h
  - driver/escape.c
  - driver/engine.c
  - driver/ddi.c
  - driver/ddi_submit.c
  - driver/ddi_tdr.c
  - driver/report.c
  - driver/reset.c
  - driver/device.c
  - driver/hw.c
  - driver/render.h
---
# 诊断计数与故障注入

驱动内部的计数都存在 `GPU_DEVICE.Diag` 里，用 Escape 0xE01 与 0xC80 导出，停机时汇总进内核日志；另有两条注入入口，用来在开发板上造出引擎判死与手动复位的现场。

## 职责

- 负责：计数存储布局（一个结构、四类下标）与累加规则；0xE01 快照的取数口径；0xC80 `DEVICE_INFO` 里四个计数的口径；停机汇总；手动复位入口 `ENGINE_CTL` 的 `RESET`；引擎判死注入 `ENGINE_CTL` 的 `FAULT_INJECT`。
- 不负责：Escape 码表、信封、权限与 0xE01 码本身的校验，归[诊断类 Escape](../diag-escapes/README.md)（`KMD-DIAG-DESC`）；0xCC0 的码表、参数结构与返回码，归[渲染类 Escape](../../uapi/render-escapes/README.md)（`KMD-UAPI-RESC`）；判死路径与 TDR 的复位和重启，归[故障检测](../../recovery/fault-detection/README.md)（`KMD-RCV-DET`）。

## 计数存在哪三个结构里

| 结构 | 在哪 | 进哪里 |
|---|---|---|
| `RKG_DIAG` | `GPU_DEVICE.Diag`（`driver/rk3588gpu.h`） | 0xE01 与停机 `diag: stop device: … counts` 日志行。字段含 QAI、DDI、新 DDI、硬件调度 DDI、三路 ISR、DPC、按段的 Escape、未知 QAI、分页操作 `PgOp[]`、分页标量 `Pg[]`、分配与空包 |
| `RKG_WSTAT` | `RKG_ENGINE.WStat`（`driver/render.h`） | 只进 `sched counts` 日志行（`RkgWStatLog`）与停设备的 `present blt reg counts` 行，不进 0xE01 |
| `RKG_PGC` | `RKG_DIAG.Pg[]` 的下标（`driver/wddmif.h`） | 前 14 项进 0xE01 的 `paging` 块；其余进 0xE01 的 `paging_ext` 块 |

- `RKG_DIAG.NewDdi[]`（2.9、3.0、3.2 新增的十个 DDI 槽位）、`RKG_DIAG.HwDdi[]`（硬件调度一族的 DDI）与 `NullSubmits` 不在 0xE01 里：那张表的下标与长度是对用户态的接口，加项会改 ABI。
- `RKG_WSTAT` 里的 `Suspends`、`SuspendTimeouts`、`MidPreempts` 一类只进 `sched counts` 行，不进 0xE01。核对时按这三张结构逐个对，不按名字猜。
- 计数随适配器上下文的分配清零，只有一次：适配器重新枚举时。`StopDevice`、0xE01、任何复位都不清零。

## 组成

本模块不划分微模块，按主题分节：存储与累加、0xE01 快照、0xC80 的四个计数、停机汇总、手动复位、判死注入。详见 [design.md](design.md)；逐项计数与接口见 [reference.md](reference.md)。

## 边界

| 不归本模块 | 归谁 |
|---|---|
| 0xCC0 的码表、权限、参数结构与返回码 | [渲染类 Escape](../../uapi/render-escapes/README.md) |
| 引擎启停（`ENGINE_CTL` 的 `START`、`STOP`）、启动失败注入 `StartFailAt` | [设备生命周期 › 启动与停止](../../lifecycle/start-stop/README.md) |
| 判死路径、TDR 的复位与重启、复位原因码 1～8 的名字与来源 | [故障检测](../../recovery/fault-detection/README.md)、[TDR 复位与重启](../../recovery/tdr/README.md) |
| 日志环、日志文件、停机时写注册表 `SavedLog` | [内核日志](../kernel-log/README.md) |
| 注册表参数的名字、缺省值与读取时机 | [注册表参数](../registry/README.md) |
| 分页计数背后的分页流程与页表规则 | [GPU 页表与分页操作](../../memory/page-tables/README.md) |
| 分配计数的对象生命周期 | [分配与共享](../../memory/allocations/README.md) |
| 中断与 DPC 的硬件细节 | [中断](../../hw-access/interrupts/README.md) |
| 显示侧的展示计数（`PresentCalls` 等） | [扫描与翻页](../../../display/scanout/README.md) |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/rk3588gpu.h` | 计数存储 `RKG_DIAG`、槽数常量、`GPU_DEVICE.Diag` |
| `driver/wddmif.h` | 累加的内联函数、未知 QAI 的登记、分页计数写入口、`RKG_DDI_*` 与 `RKG_PGC_*` 下标 |
| `driver/rk3588gpu_wddm.h` | 0xE01 的出参布局 `rkgpu_diag_counters`、DDI 下标表、`esc_flags`、ABI 版本 |
| `driver/escape.c` | 0xE01 的填充与执行上下文、按段计数；`ENGINE_CTL` 只转交给 `engine.c` |
| `driver/ddi.c`、`driver/ddi_submit.c`、`driver/ddi_tdr.c` | 停机汇总 `RkgDiagLogCounters`（`ddi.c`）、空包计数（`ddi_submit.c`）、`RestartFromTimeout` 的复位计数（`ddi_tdr.c`） |
| `driver/report.c` | `RkgNotifyInterrupt` 计数（`Diag.NotifyInterrupt`，同步例程里加） |
| `driver/engine.c` | `DEVICE_INFO` 输出四个计数；`ENGINE_CTL` 的五个子操作（含 `RESET` 与 `FAULT_INJECT`）、参数校验与超时钳位 |
| `driver/reset.c` | `ResetCount` 与 `LastResetReason` 的更新、`RkgResetManual` 的等待 |
| `driver/device.c` | 计数的清零时机、`StopDevice` 的汇总调用、`ResetDevice` 只计数 |
| `driver/hw.c` | 三路中断、DPC 的计数 |
| `driver/render.h` | `RKG_WSTAT` 的字段定义 |

## 依赖

- 依赖适配器上下文（`GPU_DEVICE`）、Escape 分发层给的 `hDevice`、分页与分配子系统的写点。
- 被依赖：[诊断类 Escape](../diag-escapes/README.md) 的 0xE01 分支；`kmtprobe counters`、`gpudiag counters`、`gpudiag engine info`、`kmtsmoke` 的前后快照；板上回归脚本的计数对账；[内核日志](../kernel-log/README.md) 的停机汇总行。

## 本目录文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 存储归属、累加点与 IRQL、快照语义、停机汇总、手动复位与注入的流程、设计选择 |
| [reference.md](reference.md) | 0xE01 的接口与逐项计数、0xC80 的计数、`ENGINE_CTL` 的 `RESET` 与 `FAULT_INJECT`、日志行、读计数的工具 |
| [testing.md](testing.md) | 开发板回归的步骤与判据、验证记录、未覆盖项 |

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `kmtprobe counters` 报 `out args_size is not sizeof(rkgpu_diag_counters)`，工具要求 1064 字节（ABI 5） | 驱动与工具的共享头版本不一致 | 看计数行里的 `abi` 与 `size`；`gpudiag counters` 按 ABI 4 读 1048 字节，报的是同一个错 | 换同一版本包里的工具与驱动 |
| 计数对账行 `UNBALANCED: alloc created=… destroyed=… freed=…` | 有分配没销毁，或销毁时句柄不认识 | 看 `alloc counts` 里的 `bad_handle`、`rejected`；看 `ddi counts` 的 `CreateAllocation` 与 `DestroyAllocation` | 按[分配与共享](../../memory/allocations/README.md)查泄漏；句柄不认识的看 `W` 行 |
| 对账行 `UNBALANCED: kobj_map=… != kobj_unmap=…` | 内核对象映射后没解除 | 看 `kobj_fail`、`leaf_fail` | 按[GPU 页表与分页操作](../../memory/page-tables/README.md)查解除路径 |
| `gpudiag engine info` 的 `resets` 不涨，注入后也没有 TDR | 引擎空闲、没有正在执行的 fence，系统判不出“无进展”，见[TDR 判死的前提](../../../external/dxgkrnl/tdr.md#判死的前提) | 看 `jobs submitted` 与 `jobs completed` 是否相同 | 先提交一个作业；或改用 `ENGINE_CTL` 的 `RESET` |

## 术语

| 术语 | 指代 |
|---|---|
| 诊断计数 | `GPU_DEVICE.Diag`，`RKG_DIAG` 类型 |
| 0xE01 | Escape `DIAG_COUNTERS`，读整份计数 |
| 0xC80 | Escape `DEVICE_INFO`，读引擎与适配器的状态和四个计数 |
| 0xCC0 | Escape `ENGINE_CTL`，引擎启停、手动复位、判死注入 |
| 快照 | 0xE01 或 `kmtprobe counters` 读到的那一份计数 |
| 对账 | 两次快照的差值按平衡关系比较 |
| 注入 | 故意让某一步失败，检验失败路径 |
