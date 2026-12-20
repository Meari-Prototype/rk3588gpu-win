---
id: KMD-FW-BOOT
title: MCU 启动与全局接口
paths:
  - driver/iface.c
  - driver/fw.c
  - driver/csffw.c
  - driver/csffw.h
  - driver/regs.h
---
# MCU 启动与全局接口

本模块让 CSF 固件开始运行，并在运行期间经共享段的全局接口与它通信。启动分五步：确保 L2 上电、准备 JOB 中断、写 `MCU_CONTROL` 等 `GLOBAL_IF`、校验控制区、全局初始化并等配置应答。

## 职责

- 负责：启动 MCU。`GpuOpFwStart` 走完五步，成功后 `HwState` 转到 `FW_RUNNING`。
- 负责：校验共享段控制区，包括全局、CSG、CS 三级的 input/output 地址与字段一致性。
- 负责：检查接口版本必须是 `0x01050000`。
- 负责：写全局 input 的核掩码、三个定时器与 `ack_irq_mask`，发送 CFG 请求并等待应答。
- 负责：应答固件的 `GLB_IDLE` 事件，发送 `GLB_HALT` 请求。
- 负责：提供 PING，工具一个入口、看门狗一个入口。
- 负责：写全局门铃寄存器。
- 负责：停机的一半：`GLB_HALT`、等 `HALT`、写 `MCU_CONTROL = DISABLE`、等 `DISABLED`。
- 不负责：上电、设频率、中断连接与三组屏蔽的初值，归[上电与时钟](../../hw-access/power-clock/README.md)与[中断](../../hw-access/interrupts/README.md)。
- 不负责：软复位、L2 上电与清缓存的具体序列，归[复位与清缓存](../../hw-access/reset-cache/README.md)。
- 不负责：固件文件的读取、镜像解析与段数据来源，归 [固件读取与解析](../loading/README.md)。
- 不负责：段的连续内存、AS0 页表与 AS0 使能，归 [固件地址空间](../address-space/README.md)。
- 不负责：MCU 复位后与回到 D0 时的重装，归 [固件重载](../reload/README.md)。
- 不负责：停机顺序、D3 拆除与设备拆除的编排，归 [启停与生命周期](../../lifecycle/start-stop/README.md)。
- 不负责：引擎在槽、组与 CSG/CS 接口的读写，归 [调度与提交](../../scheduling/README.md)。

本模块只做"让 MCU 启动"和"全局接口的一次请求与一次应答"。上电到中断可用的整条开机顺序见上级[固件与 MCU](../README.md)。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 启动与停机 | `KMD-FW-BOOT-START` | 按五步启动 MCU，失败时把 MCU 停下并回到 `FW_LOADED`；停机时发 `GLB_HALT`、写 `MCU_CONTROL = DISABLE` 并等状态 | `driver/fw.c` 的 `GpuOpFwStart`、`GpuMcuHaltAndDisable`、`GpuMcuStatusName` |
| 控制区校验与全局初始化 | `KMD-FW-BOOT-IFACE` | 校验共享段三级控制区，读接口版本，填全局 input 并发送 CFG 请求 | `driver/csffw.c` 的 `CsfGlbCheck`、`CsfSharedOffset`、`CsfToggleReqs`、`CsfUpdateReqs`、`CsfConvTimeout`；`driver/iface.c` 的 `GpuIfaceInit`、`GpuIfaceGlobalInit` |
| 门铃、事件与 PING | `KMD-FW-BOOT-PING` | 写全局门铃寄存器、应答 `GLB_IDLE`、发送 `GLB_HALT`、两个 PING 入口与共用等应答循环 | `driver/iface.c` 的 `GpuRingDoorbell`、`GpuIfaceGlbEvents`、`GpuIfaceRequestHalt`、`GpuIfaceWaitAck`、`GpuOpPing`、`GpuIfacePing` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/iface.c` | 门铃、控制区初始化、全局初始化、`GLB_IDLE`/`GLB_HALT`、两个 PING、等应答循环 |
| `driver/fw.c` | `GpuOpFwStart`（启动）、`GpuMcuHaltAndDisable`（停机）、`GpuMcuStatusName` |
| `driver/csffw.c` | `CsfGlbCheck`（控制区校验）、`CsfToggleReqs`/`CsfUpdateReqs`（req 位操作）、`CsfConvTimeout`（定时器换算） |
| `driver/csffw.h`、`driver/regs.h` | 共享段结构与 GLB 位、`MCU_CONTROL`/`MCU_STATUS`、门铃偏移 |

## 依赖

- 依赖[固件地址空间](../address-space/README.md)已经把各段映射进 AS0，本模块才写 `MCU_CONTROL`。
- 依赖[中断](../../hw-access/interrupts/README.md)提供的 `Seen`/`Pending` 与 `IrqEvent` 机制等 `GLOBAL_IF`。
- 被启动流程调用：`StartDevice` 与回到 D0 的 bringup 第五步调用 `GpuOpFwStart`。
- 被看门狗调用，周期 12 s，注册表不能改。
- 被诊断入口调用：`PING` 码经 Escape 进入 `GpuOpPing`。
- 停机接口被停止、拆除、失败回退与复位路径调用。

## 本目录的文件

- [design.md](design.md)：启动五步的顺序与判定、全局接口的请求与应答、事件与 PING、并发规则、设计选择。
- [reference.md](reference.md)：寄存器写值、超时值、Escape 码与参数结构、状态字段、日志行。
- [platform.md](platform.md)：本模块的初始化做法；全局接口的硬件规则与本板实测值见外部文档。
- [testing.md](testing.md)：开发板测试的工具、步骤与判据、验证记录。
- [troubleshooting.md](troubleshooting.md)：启动、配置应答与 PING 失败时的现象与检查方法。
