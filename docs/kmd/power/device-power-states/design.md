# 设备电源状态的设计

本文件写 D0、D3 与关机几条路径怎么分，以及 D3 之后保留什么、失效什么。切换时调用的启动与拆除序列写在[启动、停止与撤销的设计](../../lifecycle/start-stop/design.md)，这里不重复。

## 路径与分支

| 路径 | 分支条件 | 走哪个函数 |
|---|---|---|
| D0，温重启 | `RkgPsWarmResumeRoute` 返回温路径：开关 `WarmPower` 非 0、`HwState` 为 `OFF_KEPT`、引擎已挂起 | `GpuWarmResumeLocked` |
| D0，冷 bringup | 其余情况。`HwState` 是 `OFF_KEPT` 时先调 `GpuTeardownLocked` 收回内存 | `GpuBringupLocked`（`FromFile` 为假） |
| D3 睡眠、休眠，温路径 | `RkgPsPowerRoute` 返回温路径：`ActionType` 不是关机系、开关 `WarmPower` 非 0、引擎可用或已挂起、`HwState` 为 `FW_RUNNING` 或 `OFF_KEPT` | `GpuPowerSuspendLocked` |
| D3 睡眠、休眠，冷路径 | 其余情况；温路径任一步失败也退回这里 | `GpuTeardownLocked` |
| D3 关机 | `ActionType` 是 `PowerActionShutdown`、`PowerActionShutdownReset` 或 `PowerActionShutdownOff` | `GpuShutdownTeardown` |

- D1 与 D2 也按 D3 处理。
- 非适配器的 `DeviceUid` 不进这几条路径，转给显示侧。
- D0 走冷 bringup 时与启动用的是同一个 `GpuBringupLocked`，两点不同：固件从内存副本安装、不做失败注入。
- 温路径只在非关机 D3 且开关打开时进入；`WarmPower` 缺省 1。关机分支不看开关。
- 当 `WarmPower` 为 0 时，D0 不进入温重启：此时 `HwState` 通常是冷路径留下的 `OFF`，只调 `GpuBringupLocked`。
- D3 温路径可重复进入：`HwState` 已是 `OFF_KEPT` 时 `GpuPowerSuspendLocked` 不访问寄存器，直接返回成功。

## D0 的两条路径

`HwState` 是 `OFF_KEPT`（温断电留下的段、AS0 页表与池都在）时，D0 先试温重启；否则直接冷 bringup。

| 对象 | 温重启（`OFF_KEPT`） | 冷 bringup |
|---|---|---|
| 上电、软复位、L2 上电 | 做一遍 | `GpuBringupLocked` 按 `HwState` 逐步执行 |
| 固件段 | 不重装，`GpuFwReloadAndStart` 只重拷段内容 | `GpuFwLoadFromImageCopy` 重新安装段与页表 |
| 组的去向 | 挂起保留的按 `RESUME` 绑回槽 | 冷路径已终止，`RkgEngineStart` 重建调度线程 |
| 失败退回 | `GpuTeardownLocked` 收回内存，`GpuBringupLocked` 重装 | 返回失败那一步的错误码 |

- 温重启的五步（上电、软复位、L2 上电、固件重装与启动、引擎恢复）与失败步骤名见[温断电与温重启](../../hibernate/warm-power/design.md)。
- 温重启失败时保留的内存只收回一次：`GpuTeardownLocked` 里的 `GpuQuiesce` 与固件释放是唯一释放点，随后的冷 bringup 从镜像副本重装。

## D3 的两条路径

温路径保留内存，冷路径收回内存。两者都在 `CtlLock` 下、PASSIVE 级，区别如下：

| 对象 | 温路径（`OFF_KEPT`） | 冷路径（`OFF`） |
|---|---|---|
| 组与槽位 | 能运行的挂起保留，其余终止 | 全部终止，未完成作业带错完成 |
| 用户地址空间 | AS 槽解绑，VM 与页表保留 | 全部关闭 |
| 固件段、AS0 页表、GPU 侧内存池 | 保留 | 收回 |
| 主机侧固件镜像副本 | 保留 | 保留 |
| 调度线程与看门狗 | 线程空转，看门狗停 | 线程停止 |
| `HwState` | `OFF_KEPT`（取值 5） | `OFF`（取值 0） |

- 温路径的每一步各写一行 `power D3: step n/4`，末行写 `OFF_KEPT` 与保留的四处内存。
- 温路径任一步失败退回冷路径；冷路径的拆除函数对已挂起的组与已停的 MCU 幂等。

## D3 之后保留什么、失效什么

下表只写冷路径；温路径见上一节。

| 对象 | 冷路径 D3 之后 |
|---|---|
| MMIO、PMU、CRU 映射 | 保留，D0 不复映射（只在 StopDevice、RemoveDevice 与启动失败撤销时解映射） |
| 主机侧固件镜像副本 | 保留，D0 从它重装 |
| 固件段、AS0 页表、GPU 侧内存池 | 收回 |
| 组与槽位 | 全部置终止，未完成作业带错完成 |
| 用户地址空间 | 全部关闭 |
| 调度线程与看门狗 | 停止，D0 的引擎启动重新创建 |

- 冷路径 D3 之后的上下文全部失效，与 TDR 之后相同。
- `Dev->PowerState` 只是一份记账，不用于选路径：`RkgDxgkAddDevice` 清成 `PowerDeviceUnspecified`，`RkgDxgkStartDevice` 成功后置 `PowerDeviceD0`、返回成功前的失败点撤销时还原旧值，`RkgDxgkSetPowerState` 本体在三处写它——D0 时 MMIO 未映射的提前返回、D0 成功之后、函数末尾按入参落值。选哪条路只看入参 `DevicePowerState`、`ActionType` 与开关 `WarmPower`。
- D0 结束、放锁之后才由显示侧恢复画面；D3 之前先按停止设备的顺序关目标 2（DP）的输出并给 DP0 控制器下电（`RkgDispDpOutputStop`，不持 `CtlLock`），两个 HDMI 口在 D3 期间不访问显示寄存器，下一次 D0 重新接管。见[显示器电源](../../../display/monitors/monitor-power/README.md)。

## 锁与失败

- 睡眠分支在 `CtlLock` 上无上限地等待；关机分支最多等 5 s，无法取得就跳过硬件拆除，仍落盘。
- 关机分支先让 TDR 弃权，否则强停引擎会永久阻塞。
- D3 与 D0 各只有一份编排（`GpuAdapterPowerDownLocked`、`GpuAdapterPowerUpLocked`），持 `CtlLock` 调；电源循环测试（Escape `0x813`）调同样两份。D3 编排先停选档线程取样、让 TDR 弃权、给视频单元下电，再选温路径或冷路径；温路径任一步失败退回冷路径。
- 温重启也在 `CtlLock` 下、PASSIVE；失败时先收回保留的内存，再执行冷 bringup。
- D0 的 bringup 失败时返回该步的错误码，`PowerState` 不改成 D0。
- D0 时 MMIO 没有映射就只记一行警告，返回成功。
- 拆除失败进 `BROKEN`，不再访问寄存器，排障见[故障与恢复](../../recovery/README.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| D1 与 D2 都按 D3 处理 | SoC 只有开与关两态，没有中间态可做 | 为 D1、D2 调频或关部分核心 | 代码 |
| 关机分支的等锁有上限，睡眠分支没有 | 关机时宁可跳过硬件拆除也不能阻塞；睡眠时可以把正在做的操作等完 | 两条分支都用同一个上限 | 代码 |
| D0 期间不新开日志文件 | 恢复时存储栈可能没有回到 D0，打开文件会失败 | D0 里仍然打开文件 | 代码 |
| D0 时没有 MMIO 只告警并返回成功 | 系统可能在映射之前就发 D0，这时没有可做的事 | 返回失败让系统重试 | 代码 |
| 非关机 D3 缺省采用温路径，失败退回冷路径 | 系统要求上下文跨 D3 可用；开关能一键退回冷路径 | 只保留冷路径 | 维护者决定 |
| D0 先试温重启，失败先收回内存再执行冷 bringup | 温断电留下的段与池不能遗漏，也不能重复释放 | 温重启失败直接调 `GpuBringupLocked` | 代码 |
| 温路径另写入口，不改 `GpuTeardownLocked` 与 `GpuQuiesce` | 这两个函数同时给关机、StopDevice 与启动失败用，改它们会改那些路径 | 在 `GpuQuiesce` 加保留内存开关 | 维护者决定 |
