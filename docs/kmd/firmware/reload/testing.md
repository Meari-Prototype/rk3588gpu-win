# 固件重载的测试

本文件写两条重载路径在开发板上的触发方式、判据与验证记录。两条路径都由系统或调度线程触发，没有专用诊断码。本模块没有主机自测：两个阶段都直接写寄存器；与之共用的纯逻辑（控制区校验、定时器换算）由 [MCU 启动与全局接口的测试](../mcu-boot/testing.md) 覆盖。

- 文档号：`KMD-FW-RELD`。

## 复位之后

1. 确认引擎在 READY。

   ```
   pwsh -NoProfile -File tools\gpudiag.ps1 engine info
   ```

2. 注入一个内部复位原因，让系统在超时后走 TDR。

   ```
   pwsh -NoProfile -File tools\gpudiag.ps1 engine fault 1
   ```

   结果：驱动把引擎置为 `Faulted`，系统在 `TdrDelay` 后调用复位的两个 DDI。

3. 看驱动日志四行，顺序固定：

   - `fw: engine reset: MCU stop without GLB_HALT (on hang), soft reset, L2 on`
   - `fw: all sections reloaded from the image copy`
   - `fw: MCU booted after … us (by irq)`
   - 失败时才出现 `fw: engine reset: restart failed …`

4. 查复位计数与终态。

   ```
   pwsh -NoProfile -File tools\gpudiag.ps1 engine info
   ```

   结果：`reset_count` 增加，引擎回到 READY。

也可以直接排一次慢复位（`gpudiag.ps1 engine reset`），它走同一套函数。

## 回到 D0

1. 让系统进入睡眠，再唤醒。
2. 看驱动日志：温路径出现 `power: D3 … warm path`、`step 4/4 GPU power off, HwState OFF_KEPT`、`power D0: warm resume OK`；冷路径出现 `power: uid 0x… -> D3`、`… host-side firmware image copy (%u bytes) kept for a D0 reload`、`power: uid 0x… -> D0`、`fw: reloading from the host-side image copy`。
3. 查状态：`gpudiag.ps1 counters` 与 `engine info`，`HwState` 应回到 `FW_RUNNING`。

出现 `fw: no host-side firmware image copy to reload from` 时说明副本已不在，只能停设备再启动。

本路径未在开发板上验证，步骤与判据都来自代码。

## 判据

| 判据 | 期望 |
|---|---|
| 复位后状态 | `HwState` 回到 `FW_RUNNING`，引擎回到 READY |
| 全部段重拷 | 每次复位后的启动都有一行 `fw: all sections reloaded` |
| 队列可继续用 | 复位后提交的作业正常完成，`reset_count` 增加 |
| 复位失败 | 没有 `fw: engine reset: restart failed` 行 |
| D0 重装 | 有 `fw: reloading from the host-side image copy`，且没有 `no host-side firmware image copy` |
| D0 无文件 I/O | D0 段日志里没有固件的 `ZwCreateFile` 失败行 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-08 | 未查到 | 慢复位两次都完整走完"停 MCU、清缓存、软复位、L2 上电、重拷全部段、启动" |
| 2026-10-09 | 未查到 | 拆除路径（`StopDevice`）先保留镜像副本（282624 字节），随后由释放副本的步骤放掉；D3 只走到保留那一步，板上未取到记录 |
| 2026-10-25 | 0.0.1025.218、0.0.1025.341 | 休眠两次，D3 都保留了镜像副本（282624 字节）；本板休眠无法恢复，D0 的重装与温重启都触发不了 |
