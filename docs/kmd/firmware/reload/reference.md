# 固件重载的参考

本文件写重载路径的入口条件、超时、日志行与状态字段。

- 文档号：`KMD-FW-RELD`。

## 入口与前提

| 入口 | 前提 | 调用者 | IRQL |
|---|---|---|---|
| `GpuFwResetHalt` | `HwState == FW_RUNNING`、`HwOn` | 调度线程的慢复位、TDR 的 `ResetFromTimeout` | PASSIVE |
| `GpuFwReloadAndStart` | `HwState == FW_LOADED`、`Fw.Loaded`、`Fw.Image` 非空、`HwOn` | 慢复位的后半段、TDR 的 `RestartFromTimeout`、温重启 | PASSIVE |
| `GpuFwLoadFromImageCopy` | `Fw.Image` 非空、`Fw.ImageSize` 非零、`Fw.Loaded` 为假、`HwState == ON` | D0 的冷 bringup | PASSIVE |
| `GpuFwFreeImage` | 无；没有副本时是空操作 | `StopDevice`／`RemoveDevice`／`StartDevice` 失败的拆除 | PASSIVE |

慢复位与 D0 的 bringup 由 `CtlLock` 串行化。TDR 的两个 DDI 不持 `CtlLock`，另持硬件门独占，复位两段之间不放门。

## 超时

| 项 | 值 |
|---|---|
| 软复位（复位前半段） | 100 ms，超时进入 `BROKEN` |
| 停 MCU（复位前半段，超时只记日志） | 100 ms |
| 清缓存（复位前半段，失败忽略） | 100 ms |
| 复位后半段的 MCU 启动 | 1 s（调用者传入） |

L2 上电、重拷段与启动前清缓存的超时值走启动路径，见 [MCU 启动与全局接口](../mcu-boot/reference.md) 的"超时"一节（同一组 `GPU_TIMEOUT_*`）。

## 日志

| 级别 | 格式 | 含义 |
|---|---|---|
| `W` | `fw: engine reset: MCU stop without GLB_HALT (on hang), soft reset, L2 on` | 复位前半段开始 |
| `E` | `fw: engine reset: restart failed 0x%08x at step %u, MCU_STATUS %u, HwState %s` | 复位后半段失败，引擎转到 `LOST` |
| `I` | `fw: all sections reloaded from the image copy` | 全部段按镜像恢复完毕 |
| `I` | `fw: reloading from the host-side image copy (%u bytes, no file I/O; …)` | 回到 D0 的冷路径从副本重装 |
| `E` | `fw: no host-side firmware image copy to reload from (image %p, %u bytes, loaded %u): D0 does no file I/O (…); stop and start the device to read the file again` | 副本不在，D0 重装放弃 |
| `I` | `%s: host-side firmware image copy (%u bytes) kept for a D0 reload (…: only stop/remove free it)` | 拆除时保留副本 |
| `I` | `fw: host-side firmware image copy (%u bytes) freed (device released)` | 设备删除时释放副本 |
| `W` | `fw: BROKEN: host-side firmware image copy (%u bytes) freed; pool and page tables still kept` | `BROKEN` 下只释放副本 |

## 状态字段

| 字段 | 重载时的用法 |
|---|---|
| `Fw.Image`、`Fw.ImageSize` | 主机侧镜像副本；D0 冷路径重装的数据来源 |
| `Fw.Loaded` | 段与页表已在位；重载后半段的前提 |
| `Fw.Ran` | MCU 运行过；为真时启动前清缓存并重拷全部段 |
| `Mmu.As0Enabled` | 复位会清掉 AS0 配置，重载前半段结束置假，后半段重新使能 |
| `HwState` | 重载的前后状态；`BROKEN` 后不再重载 |
| `Fw.SecCpu`、`Fw.SecPa` | 复位后重拷的数据落点；D0 冷路径时为空 |

## 触发手段

重载没有专用的 Escape 码，只能从下面几条路进入：

| 手段 | 进入哪条路径 |
|---|---|
| `gpudiag.ps1 engine fault <1..6>` | 引擎置为 `Faulted`，等待系统 TDR 走复位的两段 |
| `gpudiag.ps1 engine reset` | 调度线程的慢复位 |
| 系统睡眠后唤醒 | D0 的温重启，或冷 bringup 与内存重装 |
| `pnputil /restart-device` | 先拆除再 `StartDevice`；走读文件的首次装载，不是本模块的重载 |
