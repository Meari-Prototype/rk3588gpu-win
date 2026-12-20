# 槽位调度的硬件与系统事实

## CSF 的 CSG 槽位

- 固件摘要给出 `group_num`。驱动把槽数限到 `min(min(group_num, 31), 16)`，再限到静态表的 8（`driver/engine.c`、`driver/csffw.h`）。
- CSG 控制区的位置、CSG/CS 接口的大小与字段、状态请求的取值、固件优先级的位见 [CSF 固件格式与接口 › CSG 接口](../../../external/mali-g610/firmware-csf.md#CSG%20接口)与同文件的 [CS 接口与队列环](../../../external/mali-g610/firmware-csf.md#CS%20接口与队列环)。
- 全量编程的字段顺序见 [设计](design.md#KMD-SCH-SLOT-BIND%20绑槽与启动)；状态请求 `Req` 不在全量编程里写。
- 队列门铃号按槽号计算，编号与寄存器见 [CSF 固件格式与接口 › 门铃](../../../external/mali-g610/firmware-csf.md#门铃寄存器)。
- 每个组建两个挂起缓冲，大小由固件摘要给出，走 MCU 地址空间；本板大小见 [板上实测值 › 固件与共享段](../../../external/mali-g610/board.md#固件与共享段)。
- SUSPEND/RESUME 时固件保存与恢复 CS 现场的语义见 [CSF 固件格式与接口 › CSG 接口](../../../external/mali-g610/firmware-csf.md#CSG%20接口)；作业的 fence 要等换入后才完成。
- 同优先级的组可能死锁，见 [CSF 固件格式与接口 › CSG 接口](../../../external/mali-g610/firmware-csf.md#CSG%20接口) `[参考: linux/panthor/panthor_sched.c:4120-4130]`。

## 开发板实测

CSG/CS 槽数与 SUSPEND/RESUME ack 见 [板上实测值 › GPU 与 CS 能力](../../../external/mali-g610/board.md#GPU%20与%20CS%20能力)与[耗时](../../../external/mali-g610/board.md#耗时)。本模块自己的观察：

| 项 | 值 |
|---|---|
| 7 个进程同时驻留 | 占 CSG 0～6 与 AS1～7；日志里没有 CSG 7 的绑槽行。 |
| 按 VM 换出到 AS 进 LRU | 135～156 µs。 |
| HIGH 组重排后的固件优先级 | 槽 5 为 15，其余 14～10。 |

- ack 等待按 1 ms 延时轮询时，时延被量化到约 15.6 ms。驱动先忙等约 2 ms，开发板上 ack 落在一百多微秒。
- 8 个槽不等于 8 个不同进程：同进程的多个组共用一个 AS，可以占满 8 个槽。
- 7 个进程各占一个 AS 时，第 8 个进程的组绑不上槽，即使还有一个空槽。这是按 VM 换出的原因。

## VidSch 的规则

- 提交顺序、超时窗口与上下文优先级的系统规则见[调度、提交与完成](../../../external/dxgkrnl/scheduling.md#提交顺序与未完成上限)。本节只写本模块怎么配合。
- 一次换出持锁等 ack 的时间要远小于 VidSch 的抢占窗口（约 1 s）；驱动的作业超时是 5 s，等不到它来处理。
- 调度器下发的上下文优先级只经 `SetContextSchedulingProperties` 到达驱动，接口只在硬件调度开关打开时挂表；软件调度路径的 HIGH 档只能由驱动按进程映像名判定。
- 抢占挂起也走本模块的 SUSPEND 序列，组离槽后的处理见[抢占](../preemption/README.md)。
- 开发板实测：VidSch 缺省深度下，抢占先于轮转发生。`-Contexts 14` 的一次运行里 preempt 151 次、suspend 150 次、resume 146 次、rotate 0。

## 未确认

- 固件实际允许多少个同优先级 CSG 共存：未查到硬件上限。panthor 只说建议不同 `[参考: linux/panthor/panthor_sched.c:4120-4130]`。
- 时间片轮转在本板 VidSch 缺省深度下从未触发。冻结路径的板上行为没有验证。
- 8 个槽全被 HIGH 组占用时的取槽次序没有上板验证 `[推断]`。
