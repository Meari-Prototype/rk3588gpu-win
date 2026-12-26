---
id: KMD-FW-RELD
title: 固件重载
paths:
  - driver/fw.c
  - driver/device.c
  - driver/reset.c
  - driver/ddi_tdr.c
---
# 固件重载

本模块在两种情况下把已经装好的固件重新变成"MCU 正在运行"：复位之后，以及从 D3 回到 D0 时。两条路径用的数据不同。复位后复用原来的池与页表页，段内容按 `Fw.Image` 重写；回到 D0 的冷路径用主机侧保留的镜像副本重装池、页表与各段。

D0 另有一条温重启路径：D3 温断电保留了段、AS0 页表与池，D0 用原页表重新使能 AS0、重拷全部段再启动。这条路径的编排归[温断电与温重启](../../hibernate/warm-power/README.md)，本模块只提供它复用的 `GpuFwReloadAndStart`。

## 职责

- 负责：复位的前半段。停 MCU、清缓存、软复位、L2 上电，把状态收回 `FW_LOADED`。
- 负责：复位的后半段。用原页表重新使能 AS0，重拷全部段，再走一次 MCU 启动与全局初始化。
- 负责：回到 D0 的冷路径。把保留的镜像副本交给内存内的装载流程，重装池、页表与各段。
- 负责：主机侧镜像副本的寿命。D3 拆除时保留，`StopDevice`／`RemoveDevice` 才释放。
- 不负责：软复位、硬复位、L2 上下电、清缓存的硬件序列，归[复位与清缓存](../../hw-access/reset-cache/README.md)。
- 不负责：启动五步、全局接口与 PING，归 [MCU 启动与全局接口](../mcu-boot/README.md)。
- 不负责：段的分配、AS0 页表内容与 AS0 使能的寄存器写法，归 [固件地址空间](../address-space/README.md)。
- 不负责：固件文件的读取、解析与首次装载，归 [固件读取与解析](../loading/README.md)。
- 不负责：TDR 的 DDI 流程与引擎状态迁移，归 [TDR](../../recovery/tdr/README.md)。
- 不负责：D0/D3 的 DDI 处理与拆除编排，归 [启停与生命周期](../../lifecycle/start-stop/README.md)；温路径的组挂起与恢复归[休眠与恢复](../../hibernate/README.md)。

本模块只管"重载要做哪几件事、按什么顺序、用哪份数据"。故障复原的 DDI 顺序见[恢复](../../recovery/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/fw.c` | `GpuFwResetHalt`（复位前半段）、`GpuFwReloadAndStart`（复位后半段与温重启共用）、`GpuFwReloadSections`（全部段重拷）、`GpuFwLoadFromImageCopy`（D0 冷路径重装）、`GpuFwFreeImage`（释放副本） |
| `driver/device.c` | `GpuTeardownLocked`（D3 冷拆除，副本保留）、`GpuBringupLocked`（D0 冷路径用 `FromFile = FALSE`）、`GpuWarmResumeLocked`（D0 温路径） |
| `driver/reset.c`、`driver/ddi_tdr.c` | 两条调用者：调度线程的慢复位与 TDR 的 `ResetFromTimeout`／`RestartFromTimeout` |

## 依赖

- 依赖[MCU 启动与全局接口](../mcu-boot/README.md)的 `GpuOpFwStart`：复位的后半段只准备状态，启动本身仍走它。
- 依赖[固件地址空间](../address-space/README.md)：复位后页表还在，只是 AS0 配置被复位清掉。
- 被慢复位与 TDR 调用。慢复位持 `CtlLock`；TDR 的两个 DDI 不持 `CtlLock`，靠 dxgkrnl 的互斥与 `HwGate` 独占。
- 被 D0 的 bringup 调用。

## 本目录的文件

- [design.md](design.md)：两条重载路径的步骤、数据来源、状态变化、失败处理与设计选择。
- [reference.md](reference.md)：入口条件、超时、日志行与状态字段。
- [platform.md](platform.md)：本模块的复位前后做法与开发板记录；复位对 MCU、AS0 与段内存的影响见外部文档；D0 时机上的系统规则。
- [testing.md](testing.md)：用工具触发两条路径的步骤、判据与验证记录。
