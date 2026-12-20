# 日志行与诊断入口

本文件写本模块留下的日志行怎么看，以及不接调试器时怎么读这几个寄存器。

## 注册表

本模块不解析注册表键。它按 `StartDevice` 选定的 `Dev->GpuClockMhz` 写 CRU。

| 项 | 内容 |
|---|---|
| 键与取值 | `Parameters\GpuClockMHz` 怎么解释、表外值怎么处理，见[频率选择](../../power/clock-rate/README.md) |
| 生效时机 | 每次上电的 P1，即 `StartDevice` 与每次 D0 |

- 启动过程中改注册表不生效，要重启设备或重新加载驱动。
- 选到 CPLL 档时，每次上电都会核对 CPLL，不通过就落到 594 MHz。

## 日志行

日志前缀按阶段分。这些行按条件出现，不是每次启动都各出现一次。

| 行 | 含义 | 要看的值 |
|---|---|---|
| `boot: PMU ...`、`power P0: PMU ...` | P0 快照：六个状态寄存器 | `290` 的 bit1、`120` 的 bit0 |
| `boot: CRU gpll=... sel158=...` | P0 快照：PLL 与分频 | `sel158` 的源与分频 |
| `boot: CRU gate16=... gate66=...` | P0 快照：门控与复位线 | `gate66` 的 bit1/4/6/7 |
| `power on: path ...` | 执行哪条上电路径 | `driver P1-P4` 是正常值 |
| `power P1: CPLL check for ...` | CPLL 核对结果与解码值 | 末段 `ok`，或"退回 594"字样 |
| `power P1: CLKSEL_CON158 ... -> ...` | 改前值、改后值、选中的档、先写分频还是先写源 | 括号里的 `divider first` 或 `mux first` |
| `power P1: CLKSEL_CON158 ...: GPU clocks left gated` | 读回不等于目标，四个门保持关 | `& 0x40FF` 与期望值 |
| `power P2: gate66 ... : clocks open` | 四个门已开 | 后一个 `gate66` 的 bit1/4/6/7 = 0 |
| `power P2: gate66 bits ... closed` | 平时为 0 的门位读到 1，已单独打开 | 位掩码 |
| `power P3: 14c<-00010000, 290 ... -> ...` | 上电握手成功 | 后一个 `290` 的 bit1 = 1，`polls` 很小 |
| `power P3: GPU domain already on` | 域本来就是开的，跳过了握手。`StartDevice`（新的适配器上下文）里出现，说明上一个上下文没有断电（例如停在 `BROKEN`），启动路径据此在软复位之前先做残留状态恢复，见[启动、停止与撤销的设计](../../lifecycle/start-stop/design.md#新上下文的残留状态恢复) | `290` 的值 |
| `power P3: 14c<-... but 290=... powering off again` | 上电超时，已退回断电 | `290` 与 `180` 的值 |
| `power P4: 10c<-..., ack 118=...`、`power P4: idle 120=...` | 撤总线空闲，两个状态位 | 末段 `ok` |
| `vopmmu: at the GPU power-on (bus idle released): grp0 ..., grp1 ...; fault mask 0x...` | P4 之后两组显示 IOMMU 的 `STATUS` 位读法（只读诊断）；接管探测之前写 `not read` | `fault mask` 为 0；不为 0 是 `W`：GPU 总线接回时有组还带着页错误 |
| `precheck: ... value ... ok` | 四项前置检查逐条结果 | 四条都 `ok` 才能读 GPU |
| `vopmmu: at the GPU power-off (domain still on, before the power gate): grp0 ..., grp1 ...; fault mask 0x...` | 断电写之前两组显示 IOMMU 的 `STATUS` 位读法与在页错误态的组的出错 IOVA（只读），记进下一次交回记录（版本 2）；接管探测之前写 `not read` | `fault mask` 为 0；不为 0 是 `W`：GPU 电源域在某组带着页错误时被断电（固件启动失败的前提候选，见[MCU 启动排障](../../firmware/mcu-boot/troubleshooting.md)） |
| `power off: idle request ...`、`power off: idle 120=...` | 下电前的空闲握手 | 末段 `ok` |
| `power off: 14c<-00010001, 290=...` | 断电完成 | `290` 的 bit1 = 0 |
| `power off: gate66<-00d200d2, now ...` | 四个门已关 | 后一个值的 bit1/4/6/7 = 1 |
| `power off: GPU bus did not go idle` | 空闲握手失败，故意不断电 | — |
| `start device: GPU clock ... MHz`、`power D0: GPU clock ...` | 上电后按 CRU 读回值计算出的实际频率 | 括号里的源与分频、期望的频率 |

- `power P1: CPLL check`、`gate66 bits ... closed`、`already on`、`powering off again`、`left gated`、`GPU bus did not go idle` 是条件行或错误行，正常的启动里不出现。
- `GPU clock` 这一行的级别是 `I` 表示实际值等于选定值，`W` 表示不相等。
- 实际值由读回的 PLL 寄存器计算，不用标称频率。走了 PVTPLL 或别的源时显示 0 MHz。
- P1、P3、P4 之前各落一次盘。设备停止响应时，文件的最后一行停在落盘的那一步。

## 诊断入口

| 入口 | 用法 |
|---|---|
| Escape 0x811 读物理地址 | 读 PMU `0xFD8D8000` 起 `0x400`、CRU `0xFD7C0000` 起 `0x1000` |
| Escape 0x812 写物理地址 | 只在引擎停止且调用者是管理员时可用；不要用来写 PMU 与 CRU |
| 内核日志里的快照 | `GpuLogSnapshot` 记的三行，需要时在任意时刻加一处调用 |

- 读 PMU 与 CRU 在任何时刻都安全，包含 GPU 断电时。
- 写这两个窗口没有硬件防护。写错会掉电或让总线挂住，只在排查时按本文档的写值用。
- 诊断读只覆盖 PMU 前 `0x400` 字节与 CRU 前 `0x1000` 字节。窗口外的地址返回 `STATUS_ACCESS_DENIED`；VOP2 的只读窗口另走显示侧，见[垂直同步中断](../../../display/scanout/vsync/README.md)。
