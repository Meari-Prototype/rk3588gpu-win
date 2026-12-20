# 固件重载的设计

本文件写两条重载路径的步骤、用哪份数据、状态怎么变。启动五步本身的细节见[MCU 启动与全局接口](../mcu-boot/README.md)。

- 文档号：`KMD-FW-RELD`。

## 三条路径

| 路径 | 触发 | 入口 | 数据来源 | 重新做什么 |
|---|---|---|---|---|
| 复位之后 | 调度线程的慢复位或 TDR | `GpuFwResetHalt` 加 `GpuFwReloadAndStart` | 复用原来的池与页表页，段内容按 `Fw.Image` 重写 | 重拷全部段、重新使能 AS0、启动 MCU |
| 回到 D0，温路径 | D3 温断电后回到 D0 | `GpuFwReloadAndStart` | 温断电保留了段、AS0 页表与池 | 重新使能 AS0、重拷全部段、启动 MCU；编排归[温断电与温重启](../../hibernate/warm-power/README.md) |
| 回到 D0，冷路径 | D3 冷拆除后回到 D0，或温重启失败后回退 | `GpuBringupLocked(FromFile = FALSE)` | D3 保留的主机侧镜像副本 | 重装池、页表与各段，再启动 MCU |

复位路径与温路径的分界是"段内存还在不在"。复位不动 DRAM，段与页表可以复用；温断电同样保留内存。冷拆除把段与页表还给系统，只剩一份主机侧镜像。

## 复位之后

前半段在 `GpuFwResetHalt`，入口条件是 `HwState` 为 `FW_RUNNING` 且 `HwOn`：

1. 停全局接口，让 DPC 不再访问共享段。这一步不发 `GLB_HALT`，因为引擎可能已经停止响应。
2. 停 MCU：JOB 屏蔽清零、`MCU_CONTROL = DISABLE`、等 `DISABLED`，超时只记日志。
3. 清 GPU 缓存，失败忽略。
4. 软复位，超时 100 ms；超时进入 `BROKEN`，不自动硬复位。
5. 把 AS0 记为未使能，`HwState` 回到 `FW_LOADED`。段与页表不动。
6. L2 上电，因为软复位会关闭 L2。

后半段在 `GpuFwReloadAndStart`，入口条件是 `FW_LOADED`、`Fw.Loaded`、镜像副本非空、`HwOn`：

1. AS0 未使能就用原页表重新使能。失败时能置回未使能就留在 `FW_LOADED`，否则进入 `BROKEN`。
2. 置 `Fw.Ran = TRUE`，让后面的启动先清缓存再重拷全部段。
3. 调 `GpuOpFwStart`：有中断按中断等待，没有就轮询。
4. 失败沿用启动的回退：MCU 停下回到 `FW_LOADED`，停不下进入 `BROKEN`。

### 为什么重拷全部段

复位不清段内存的内容，只清寄存器状态。段内存里有一部分是固件在运行时写的，例如控制区的 `version` 与 CSG 的 `features`。重拷把每段按镜像的初始数据恢复，只读段也一起拷，这就是慢复位。

重拷的顺序是：清 GPU 缓存、每段先整段清零再拷初始数据、写栅障、启动。清缓存必须在重拷之前，因为 L2 里可能还有上一次运行留下的脏行。

### 硬复位也是这条路

TDR 里软复位超时时，驱动先脉冲一次 CRU 的 `SRST_GPU` 硬复位，再重试前半段。复位线之后 GPU 寄存器的形态与软复位成功一致：MCU 停、AS0 配置清掉、L2 掉电；段内存与页表仍在 DRAM。但复位线只管 GPU 核，GPU 的总线接口与互连上没有完成的事务不归它管：开发板实测重试的前半段全部成功，后半段重拷段、`MCU_CONTROL = AUTO` 之后 MCU 在 1000 ms 内没有完成启动，随后又停不下来。

所以重试成功之后、后半段之前，还要做硬复位的电源域一段（`GpuHardResetPowerCycle`，见[复位与缓存维护的设计](../../hw-access/reset-cache/design.md#cru-硬复位)）：以 GPU 总线空闲握手为闸门，把电源域断一次再上电、软复位、L2 上电，GPU 从与冷启动相同的状态启动固件。闸门不过时进 `BROKEN`，后半段不做，固件不启动。电源域循环之后固件仍起不来、又没有故障位时，`GpuOpFwStart` 多写一行判读：停住的地方在电源域之外。

## 回到 D0

### 冷路径

序列分三段，跨两次 DDI 调用。

D3 冷拆除调 `GpuQuiesce`：停 MCU、清缓存、关 AS0、L2 下电，`GpuFwRelease` 收回段、页表与池，`HwState` 回到 `OFF`。`GpuFwRelease` 只收回 GPU 侧，`Fw.Image` 与 `Fw.ImageSize` 保留，`Fw.Loaded` 为假。

回到 D0 时重走 bringup，装载那一步换成从内存重装：

1. 上电，然后软复位、L2 上电。
2. `GpuFwLoadFromImageCopy` 用纯函数 `CsfFwReloadCheck`（`driver/csffw.h`）判副本能否重装：有副本、长度非 0、段已收回。
3. `GpuOpFwLoad` 借用这份副本按装载流程重装（解析、池、页表、段拷贝与 AS0 使能见[固件读取与解析](../loading/README.md)）。任何一步失败只经 `GpuFwRelease` 收回 GPU 侧，副本不释放。
4. `GpuOpFwStart` 启动 MCU。这次 `Fw.Ran` 为假，因此不重拷段。
5. 引擎启动，`HwState` 到 `FW_RUNNING`。

装载失败一次之后副本仍在，下一次 D0 仍然从它重装。只有副本不在（`StartDevice` 没有读到文件，或设备已释放）时记一行错误日志、返回 `STATUS_INVALID_DEVICE_STATE`，不退回读文件。副本寿命与 panthor 的段数据相同：`panthor_fw_init` 建立，`panthor_fw_unplug` 才释放，复位与挂起只重拷 [参考: linux/panthor/panthor_fw.c:1305-1330]。

### 温路径

D3 温断电时，`GpuPowerSuspendLocked` 依次调 `GpuFwPreReset`（停 MCU）、`GpuMmuSuspend`（清缓存、关 AS0）、`GpuGpuSuspend`（L2 下电）并整卡断电，但保留段、AS0 页表与池，`HwState` 记为 `OFF_KEPT`。回到 D0 时 `GpuWarmResumeLocked` 用与冷 bringup 相同的 `GpuHwUpLocked` 上电、软复位、L2 上电，把 `HwState` 推到 `FW_LOADED`，再调本模块的 `GpuFwReloadAndStart` 重新使能 AS0、重拷全部段并启动。

温重启失败或不可用时，调用者用 `GpuTeardownLocked` 收回保留的内存，再走冷路径。温路径的组挂起与恢复、条件判定与失败步骤见[温断电与温重启](../../hibernate/warm-power/README.md)。

### 为什么回到 D0 的冷路径不用复位那套

复位那套的前提是段与页表还在、`Fw.Loaded` 为真。冷拆除已经把两者还给系统，前提不成立。

### 为什么 D0 不读固件文件

D0 处理在系统恢复的过程中执行，此时的存储栈可能不在 D0。读文件会依赖存储栈，因此 D0 路径只用内存里的副本 `[推断]`。同一原因，D0 期间的日志只写已打开的文件，不新开文件。

## 主机侧镜像副本的所有权

装载流程自己怎么挂上、怎么放掉，见[固件读取与解析](../loading/README.md)；本表只列重载与拆除对它做了什么。

| 时机 | 谁持有，怎么变 |
|---|---|
| `StartDevice` 读文件 | 读到的缓冲成为副本（`GpuFwAdoptAndLoad`） |
| 装载失败、D3 冷拆除、整卡复位 | 保留：`GpuFwRelease` 只收回段、页表与池 |
| 回到 D0 冷路径 | 装载流程借用，成功与失败都不释放 |
| `StopDevice`、`RemoveDevice`、`StartDevice` 失败 | `GpuReleaseHwLocked` 调 `GpuFwFreeImage` 释放，这是唯一的释放点 |
| `BROKEN` | 同上释放副本，池与页表故意保留 |

副本是普通非分页池，GPU 从不访问它。

## 状态变化

| 操作 | `HwState` 前到后 | `Fw.Loaded` | `Fw.Ran` | `Mmu.As0Enabled` | `Fw.Image` |
|---|---|---|---|---|---|
| 装载（含 D0 从副本） | `ON` 到 `FW_LOADED` | 真 | 假 | 真 | 借用 |
| 启动 | `FW_LOADED` 到 `FW_RUNNING` | 真 | 真 | 真 | 不动 |
| 复位前半段 | `FW_RUNNING` 到 `FW_LOADED` | 真 | 真 | 假 | 不动 |
| 复位后半段 | `FW_LOADED` 到 `FW_RUNNING` | 真 | 真 | 真 | 不动 |
| D3 温断电 | `FW_RUNNING` 到 `OFF_KEPT` | 真 | 真 | 假 | 保留 |
| D3 冷拆除 | `FW_RUNNING` 到 `OFF` | 假 | 假 | 假 | 保留 |
| 回到 D0（温或冷） | `OFF_KEPT` 或 `OFF` 到 `FW_RUNNING` | 真 | 真 | 真 | 不动 |

## 并发与加锁

- 三条路径都在 `PASSIVE_LEVEL` 执行。慢复位（`RkgResetRun`）与 D0 bringup 持 `CtlLock`；TDR 的两个 DDI 不持 `CtlLock`，靠 dxgkrnl 的互斥与 `HwGate` 独占。
- TDR 的两段之间不放开硬件门，复位后半段与引擎状态迁移在同一个独占窗口里做完。
- 副本的读写都在 `CtlLock` 下（装载、启动时的段重拷、释放），整卡复位的段重拷持 `HwGate` 独占，与它们不并发。
- 慢复位先停看门狗，成功后重新布置。TDR 在后半段成功时重新布置。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 复位后重拷全部段，包括只读段 | 段内容可能被固件改过，按镜像恢复不需要区分可写段 | 只重拷可写段（panthor 的快复位分支） | 维护者决定 |
| 复位后复用页表与段内存，内容按镜像重写 | DRAM 不受复位影响，页表页原样复用，省一次分配与建表；段内容必须按 `Fw.Image` 重写 | 复位后重新装载一遍 | 代码 |
| 回到 D0 的冷路径用内存副本、不读文件 | 恢复过程中存储栈可能不可用 | D0 重新读固件文件 | 维护者决定、`[推断]` |
| 回到 D0 的冷路径走完整内存装载 | 段与页表已在 D3 释放，只能重装 | 复用复位后半段 | 代码 |
| D3 冷拆除后仍留镜像副本 | 副本只有几百 KB，省掉 D0 的文件 I/O | D3 一并释放，D0 重新读文件 | 代码 |
| 复位前不发 `GLB_HALT` | 引擎已经停止响应，HALT 可能不被处理；直接停接口加停 MCU 更快 | 照正常停机先 HALT | 代码 |
