# 抢占的外部行为

## CSG 槽与挂起请求

- CSG 槽数取固件报告的组数，再与上限 31、优先级档数 16、驱动静态表大小取最小（`RkgEngineStart`）。本板槽数见 [板上实测值 › GPU 与 CS 能力](../../../external/mali-g610/board.md#GPU%20与%20CS%20能力)。
- 组的状态机、CSG input 的状态域与两个挂起缓冲字段见 [CSF 固件格式与接口 › CSG 接口](../../../external/mali-g610/firmware-csf.md#CSG%20接口)。
- 在槽的组由固件按固件优先级调度。驱动只负责把组换进换出。
- 驱动把请求写进该槽的 CSG input 状态域，写该槽的全局门铃寄存器，再等 output 的 ack；上限 100 ms。
- 超时或状态坏时，驱动排复位，原因码 2（CSG ack 超时）。
- 固件不自发 SUSPEND，见 [CSF 固件格式与接口 › CSG 接口](../../../external/mali-g610/firmware-csf.md#CSG%20接口)。
- 绑槽和 RESUME 时，驱动把两个挂起缓冲 BO 的 GPU VA 写进 CSG input；现场保存与恢复的语义见 [CSG 接口](../../../external/mali-g610/firmware-csf.md#CSG%20接口) `[推断]`。

## 抢占粒度

- 驱动报的粒度是枚举值，不描述固件的实际切点。
- 图形报 200（图元边界），计算报 200（dispatch 边界）。
- 枚举值 100、200 见 `D3DKMDT_GRAPHICS_PREEMPTION_*` 与 `D3DKMDT_COMPUTE_PREEMPTION_*` `[SDK: d3dkmdt.h:1287-1305]`。
- 固件对正在执行的 `RUN_*` 能否在三角形或线程组边界停下，本板未验证。
- 中途抢占先给 300 µs 自然完成窗口。超过窗口还在运行的组才挂起。

## VidSch 与 dxgkrnl 的规则

- 抢占 DDI 的 IRQL、`DMA_PREEMPTED` 的要求与字段、`Resubmission` 的语义、VidSch 的提交深度，见[调度、提交与完成](../../../external/dxgkrnl/scheduling.md#抢占)。本节只写本模块的观察与处理。
- `DXGKARG_PREEMPTCOMMAND` 带 `PreemptionFenceId`、`NodeOrdinal`、`EngineOrdinal`。
- 开发板实测：fence 4 被撤回，`DMA_PREEMPTED` 报 last completed 3，重提交是 fence 5、`flags 0x80`。
- 因此重提交得到新的、更大的 fence 号。驱动不按号认原包，按组内原序加内容散列认 `[推断]`。
- VidSch 的抢占是调度抢占，不是 TDR。停止响应时它先发一次抢占，再走 TDR。

## 开发板实测

CSG 与 CS 的槽数、SUSPEND/RESUME ack 见 [板上实测值 › GPU 与 CS 能力](../../../external/mali-g610/board.md#GPU%20与%20CS%20能力)与[耗时](../../../external/mali-g610/board.md#耗时)。本模块自己的观察：

| 项 | 值 |
|---|---|
| 长任务中途抢占 | 长包 9029 ms，`exactly_once=1`，短包 34792 个全部完成，最长 157.2 ms，`device_lost=0` |
| 挂起与恢复 | `mid_suspend` 与 `mid_resume` 相等，`mid_abandon 0` |
| `MidPreempt = 0` 对照（这个注册表开关现已删除，抢占只有一条路径） | 长包约 2.3 s 后触发 TDR |
| 抢占频率 | 一次长任务测试中 `preempt 430`、`reported 430`、`removed 0` |
| 挂起次数 | 同一测试 `mid_suspend 292`，挂起与恢复一一对应 |
