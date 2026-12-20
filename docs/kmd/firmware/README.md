---
id: KMD-FW
title: 固件与 MCU
paths: []
---
# 固件与 MCU

本模块把 `mali_csffw.bin` 变成正在运行的 CSF 固件：读入镜像、建 AS0、启动 MCU、打开全局接口，并在复位后与回到 D0 时重做后两段。四个小模块各管一段。这里写段与段的交接、顺序、共用规则和失败退路；每段内部的做法见各自文档。

## 对象与归属

四个小模块共用 `GPU_DEVICE` 里的一份状态，没有按阶段复制的结构。

| 对象 | 谁建、放在哪 | 谁读它 |
|---|---|---|
| `Fw.Image`、`Fw.ImageSize` | 装载时挂上；主机侧副本，非分页池，GPU 不访问 | 启动前重拷段、回到 D0 时重装 |
| `Fw.Info`：段表、共享段下标、build info | 解析填入 | 装载逐段分配、重拷段 |
| `Fw.SecCpu[]`、`Fw.SecPa[]` | 装载逐段记录 | 重拷段 |
| `Fw.Shared`、`Fw.SharedSize`、`Fw.GlbIn`、`Fw.GlbOut` | 装载记共享段指针；控制区校验计算两级 input/output 指针 | 启动校验、PING、DPC 应答、停机时记 `halt_status` |
| `Dev->Pool`：连续池与发页游标 | 地址空间分配、按页发 | 段与表页、拆除 |
| `Dev->Mmu.Pt`、`Dev->Mmu.As0Enabled` | 地址空间建表、启停 AS0 | 装载、启动、重载 |
| `Fw.Loaded`、`Fw.Ran` | 装载置 `Loaded`；启动与重载置 `Ran` | 启动与重载的入口条件 |
| `Fw.IfaceReady` | 控制区校验通过后置真 | PING 与 DPC 判断能不能访问共享段 |
| `Dev->HwState` | 每段的成功路径推进一次 | 每个入口先查它 |

`Fw.Ran` 一位连接三段：装载置假，启动在写 `MCU_CONTROL` 之前置真，下次启动据此先清缓存再重拷全部段。

## 从读入固件到 MCU 应答 PING

开机的六步只写在一处：`GpuBringupLocked`，`StartDevice` 与回到 D0 都调用它；每步只在它的起点状态执行。

| 顺序 | 这一步做什么 | 归哪个模块 | 状态 |
|---|---|---|---|
| 1 | 经 PMU 与 CRU 给 GPU 上电 | [上电与时钟](../hw-access/power-clock/README.md) | `OFF` 到 `ON` |
| 2 | 软复位 | [复位与缓存维护](../hw-access/reset-cache/README.md) | `ON` |
| 3 | L2 上电 | 同上 | `ON` |
| 4 | 读文件、解析、建池与页表、逐段映射、使能 AS0 | [固件读取与解析](loading/README.md)、[固件地址空间](address-space/README.md) | `ON` 到 `FW_LOADED` |
| 5 | 启动 MCU、校验控制区、全局初始化并等 CFG 应答 | [MCU 启动与全局接口](mcu-boot/README.md) | `FW_LOADED` 到 `FW_RUNNING` |
| 6 | 引擎启动，读 CSG/CS 接口 | [调度与提交](../scheduling/README.md) | 不变 |

第 1～3 步与第 6 步不归本模块，这里只给它们的顺序与状态。

bringup 传 `F_POLL`，首次启动与回到 D0 都轮询等待；复位的后半段有中断时按中断等待。开发板实测：整条 bringup 用时 36 ms。

### 装载与地址空间的交接

- 解析给出每段的 VA 范围、初始数据的文件偏移与长度、flags；装载按 `va.end - va.start` 在池里发页。
- 页在发的时候清零，随后用 `CsfNcCopy` 拷贝初始数据。
- 映射属性由段 flags 的三个布尔值计算，模板与位见[固件地址空间 › 属性模板](address-space/design.md#属性模板)。
- 装载的最后一步是使能 AS0，使能前要有屏障。
- 段与表页不单独回收，装载失败只把池的游标归零。

### 装载与启动的交接

- 启动只读装载留下的字段，不读文件，不重新分配。
- 两个前提：`HwState` 是 `FW_LOADED` 且 `Fw.Loaded` 为真；`Mmu.As0Enabled` 仍为真。
- 第二个前提挡住一次失败留下的状态：启动失败时关过 AS0，再启动只会在取向量表时出错。
- 这种状态下的恢复是停止设备再启动，让固件重新装载。复位路径要求 `FW_RUNNING`，D0 路径要求 `Fw.Loaded` 为假，两条都进不来。
- 启动只由两处代码调用：bringup 的第五步（`StartDevice` 与 D0 冷路径共用同一调用点）和 `GpuFwReloadAndStart`（慢复位、TDR 后半段与温重启共用）。
- 诊断侧的固件生命周期码已退役，工具发不出启动请求。

### 启动与全局接口的交接

- 控制区校验读的是装载记下的 `Fw.Shared`，加固件启动时写的 `version`。
- 校验通过后才有 `GlbIn`、`GlbOut` 与 `IfaceReady`。
- 全局初始化是链上唯一发送 CFG 请求并等待 ack 的步骤，超时即启动失败。

### PING 说明什么

- 前提是 `HwState` 为 `FW_RUNNING` 且 `Fw.IfaceReady` 为真。
- 一次 PING：翻 `GLB_PING`，屏障后写全局门铃寄存器，再等 `req` 与 `ack` 的这一位一致。
- 两个入口共用等应答的循环：诊断入口改 JOB 屏蔽，看门狗不改。
- 看门狗每 12 s 一次，超时把引擎置为 `Faulted`，复位交给 TDR，见 [TDR 复位与重启](../recovery/tdr/README.md)。
- PING 有应答，说明 MCU 在运行、共享段两侧都可见，也说明 AS0 的映射仍有效 `[推断]`。

## 复位之后与回到 D0

两条路都由下级模块接力，本模块只做停机、段重拷与启动的交接。

| 触发 | 归谁 | 结束状态 |
|---|---|---|
| 调度线程的慢复位，或 TDR 的复位 | [固件重载](reload/README.md) 停 MCU、重拷全部段、重启；清缓存、软复位、L2 上电归[复位与缓存维护](../hw-access/reset-cache/README.md) | `FW_RUNNING`，段与页表复用 DRAM 里原来那份 |
| `SetPowerState` 回到 D0，温路径（缺省） | [温断电与温重启](../hibernate/warm-power/README.md) 保留段与页表，重新使能 AS0、重拷段并启动 | `FW_RUNNING`，池与页表是 D3 前那一份 |
| `SetPowerState` 回到 D0，冷路径 | [固件重载](reload/README.md) 从主机侧副本重装池、页表与各段；上电与设频率归[上电与时钟](../hw-access/power-clock/README.md)，软复位与 L2 上电归[复位与缓存维护](../hw-access/reset-cache/README.md) | `FW_RUNNING`，池与页表在 D3 拆除时已还给系统，要重建 |

每步的顺序与各自的失败退路，见[固件重载 › 复位之后](reload/design.md#复位之后)。

回到 D0 的冷路径走的是同一个 bringup，只把装载换成从副本装：`GpuBringupLocked` 的 `FromFile` 参数决定这两条路。重拷全部段而不只拷可写段的原因、两条路径的分界，见[固件重载](reload/design.md)。

## 共用的规则

- 串行：装载、启动、停机、重载都在 `PASSIVE_LEVEL` 执行。bringup 与慢复位持 `CtlLock`；TDR 的两个 DDI 不持 `CtlLock`，靠 dxgkrnl 的互斥与 `HwGate` 独占。
- 访问共享段之前先关接口：`GpuIfaceStop` 把 `IfaceReady` 置假，之后的 DPC 不再读它。
- 屏障三处：写 input 后、写门铃寄存器前；写页表后、写 AS 寄存器前；读固件写的共享内存前。
- 池与共享段只做 4 字节对齐的 `volatile` 访问，不用原子指令；`req` 的读改写用 `ReqLock`。
- 顺序不能换的四处：先 `INT_CLEAR` 再开 JOB 屏蔽；先清缓存再重拷段；先停 AS0（置 `UNMAPPED`）再清缓存；先停 AS0 再回收内存。
- 每一步先查 `HwState`，不符就返回 `STATUS_INVALID_DEVICE_STATE` 与步码 1。
- 步码把失败定位到段：8～11 属装载，12、13 属启动与接口，14 属 PING，15 属停机。

## 失败从哪里退回

| 失败点 | 退到哪 | 留下什么 |
|---|---|---|
| 解析失败 | `HwState` 留 `ON` | 镜像副本释放，池游标归零 |
| 池分不到、发页失败或映射失败 | 同上 | 整池归零，已写的表项不回滚 |
| AS0 使能超时 | 能置回 UNMAPPED 就回到 `ON` 并回收内存 | 否则进入 `BROKEN`，池与页表故意保留 |
| 启动超时或接口被拒 | 停 MCU 回到 `FW_LOADED` | 关过 AS0 时再启动会被拒，要重装 |
| 复位前半段软复位超时 | `BROKEN` | 慢复位路径不自动硬复位；TDR 路径先脉冲一次 CRU 硬复位再重试 |
| 复位后半段失败 | 启动的退路 | 引擎转到 `LOST` |
| 回到 D0 的冷路径副本不在 | `STATUS_INVALID_DEVICE_STATE` | 不退回读文件，只能停设备再启动 |

`BROKEN` 是终点：装载、启动、bringup 都先查它并直接失败。

## 不归固件与 MCU

| 不管什么 | 归谁 |
|---|---|
| 上电、设频率、PMU 与 CRU | [上电与时钟](../hw-access/power-clock/README.md) |
| 三路中断、ISR 与 DPC | [中断与 DPC](../hw-access/interrupts/README.md) |
| 软复位、硬复位、L2 上下电、清缓存的序列 | [复位与缓存维护](../hw-access/reset-cache/README.md) |
| 停机与 D3 拆除的编排、`HwState` 的完整状态机 | [启停与生命周期](../lifecycle/start-stop/README.md) |
| TDR 的两个 DDI、复位原因、引擎状态迁移 | [TDR 复位与重启](../recovery/tdr/README.md) |
| CSG/CS 接口、组上槽与提交 | [调度与提交](../scheduling/README.md) |
| 用户 AS 与内核对象映进 MCU 窗口 | [进程地址空间](../memory/process-vm/README.md) |
| 诊断码、日志落盘与计数器 | [诊断与日志](../diagnostics/README.md) |
| 温断电、温重启与组挂起 | [休眠与恢复](../hibernate/README.md) |

归属划分以各模块文档的职责与代码位置为准。

## 下级模块

<!-- docs-tree:begin -->
- [固件读取与解析](loading/README.md)（`KMD-FW-LOAD`）：从系统目录读取 Mali 固件并解析各段。
- [固件地址空间](address-space/README.md)（`KMD-FW-AS`）：为固件建立 AS0 页表，固件段放在连续内存池中。
- [MCU 启动与全局接口](mcu-boot/README.md)（`KMD-FW-BOOT`）：启动 MCU，初始化固件全局接口，提供 PING 和门铃。
- [固件重载](reload/README.md)（`KMD-FW-RELD`）：复位后和回到 D0 时用内存中的副本重新加载固件。
<!-- docs-tree:end -->
