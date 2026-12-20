# 电源循环测试入口的排障

- 文档号：`KMD-HIB-CYCLE`。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `escape POWER_CYCLE refused: refused (PowerCycleTest 0) ...`，没有 `begin` 行 | 服务键 `Parameters` 下的 `PowerCycleTest` 不是非 0 | 看 `start device: power cycle test <0\|1>` 行 | 写成非 0，重启 GPU 设备再发 Escape |
| `refused (OffMs out of range)` / `refused (Mode not 0 or 1)` | 入参越界：`OffMs` 大于 500，或 `Mode` 不是 0 与 1 | 看拒绝行里的 `OffMs`、`Mode` 取值 | 改入参；上限 500 ms 是留在 TDR 的 2 s 以内 |
| `refused (HwState not FW_RUNNING)` | GPU 没有处在运行状态：未上电、MCU 未运行、已判坏，或上一次循环停在 `OFF_KEPT` | 看拒绝行里的 `HwState` 名字 | 等 bringup 完成；`OFF_KEPT` 时先让 D0 完成温重启或冷 bringup |
| `refused (engine not Ready)` | 引擎在复位中、已停、故障或已挂起 | 看拒绝行里的 `engine` 值 | 等复位结束；故障时按[恢复](../../recovery/README.md)处理 |
| `escape POWER_CYCLE refused: CtlLock busy for 2000 ms (an operation is stuck)` | 有别的操作长时间持 `CtlLock` | 看这一行之前的 `E` 级日志与 `last step` 行 | 按那条操作的失败步骤处理；循环本身没有开始 |
| `power cycle: D3: HwState <name> (<n>) after the teardown, not OFF: reporting a hardware error` | 冷拆除之后 `HwState` 既不是 `OFF` 也不是 `OFF_KEPT`（`BROKEN` 或别的状态）：电源可能还开着 | 看同一次调用里的 `quiesce` 与下电行；回参 `Result.Step` 为 2、`SuspendStep` 为 1 | 按冷拆除的失败步骤处理；结束行为 `escape POWER_CYCLE FAILED` |
| 回归窗口里出现 `log bytes overwritten` | 内核日志环被写满，无法确定哪一轮的行被丢掉 | 看窗口大小与提交间隔（工具的 `submit_gap_ms`） | 减少循环次数或加大提交间隔，再跑一轮 |
| 冷模式下旧上下文提交返回成功，但 `completed` 比 `data` 多 1 | 旧组没有带冷丢失标志：提交仍被执行，或被当成普通完成上报 | 看有没有 `coldlost: DMA_PAGE_FAULTED` 与 `submit: ... the context was lost in the cold power cycle` 行 | 确认冷分支把入口标为可恢复冷路径，判据见 [design.md](design.md) 的 `KMD-HIB-CYCLE-COLD` 一节 |
