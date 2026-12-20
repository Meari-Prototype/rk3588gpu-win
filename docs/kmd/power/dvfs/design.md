# 调频与调压的设计

本文件写电压路径的比较与选择、频率档、运行中切换频率的步骤、负载统计与选档策略、与温控降频的配合、向系统的报告，以及设计选择。硬件与系统事实见 [platform.md](platform.md)。

限制：运行中切换频率已实现（`driver/hw.c` 的 `GpuClockSetRuntime`，判定在 `driver/gpuclk.h`）；负载统计已实现（`driver/gpuload.h`）；按负载选档已实现（`driver/gpudvfs.h` 的纯函数，`driver/device.c` 的选档线程），缺省上限档 594 MHz；温控降频已实现（`driver/gputhermal.h` 的纯函数，温度上限档由同一个选档线程给出），见下文"负载统计"与"选档"两节。

## 选定的方案

| 项 | 选择 |
|---|---|
| 电压 | 不调压，保持固件开机设定的 750 mV（下文的路径甲） |
| 时钟源 | GPLL 与 CPLL 的整数分频，不使用 PVTPLL |
| 档位 | 198、297、396、594、750 MHz；上限档由注册表决定，缺省 594 MHz |
| 切换的发起者 | 驱动自己按负载选档，不挂载 P 状态 DDI |
| 切换步骤 | 不关时钟门控，按先后判据写源与分频，读回核对 |
| 负载 | 作业开始时记为忙，固件的 `GLB_IDLE` 事件到达时记为闲，按 QPC 累计 |
| 选档算法 | simple_ondemand：每 50 ms 一次，上限阈值 45%，回差 5% |
| 温控 | [温控降频](../thermal/README.md)给出温度上限档，选档结果不超过它 |

## 电压路径的比较

### 甲：不调压，仅调频

- 可行性：可行。750 mV 满足 800 MHz 及以下各档的电压要求，见 [platform.md](platform.md#本模块的结论)。
- 要改的部件：仅 GPU 内核驱动。
- 风险：低。不写 PMIC，不改固件。运行中切换频率是新增的硬件操作。
- 收益：轻负载时降低 MCU、L2 与总线接口的时钟频率，动态功耗随频率下降 [推断]。每帧的能耗基本不变，因为电压不变 [推断]。过热时可以降频。
- 验证：同一负载在固定 594 MHz 与调频下各运行一次，对照耗时与 GPU 通道温度。

### 乙：固件把开机电压提高到 850 mV

- 可行性：固件改动为一项常量，固件中没有别的代码会改回。
- 要改的部件：固件源码与 SPI 闪存；驱动另需 750 MHz 以上的时钟源。
- 风险：中。烧写固件要手动执行，有整片备份可以退回。
- 代价：所有档的电压都提高到 850 mV。动态功耗与电压的平方成正比，各档都增加约 28% [推断]。漏电功耗增加更多 [推断]。
- 收益：普通 PLL 在 750～1000 MHz 之间没有可用的档，见 [platform.md](platform.md#时钟源)。仅当同时使用 PVTPLL 或空闲的 NPLL 时，才能得到更高的频率。
- 收益的上限：750 MHz 比 594 MHz 快 1.14～1.27 倍，频率比为 1.26（开发板实测，见[运行频率的测试](../clock-rate/testing.md)）。1000 MHz 比 750 MHz 最多快 1.33 倍 [推断]。
- 验证：烧写后在 Armbian 开机日志中确认 `vdd_gpu_s0` 为 850 mV；再测温升。

### 丙：Windows 下经 SPI2 写 RK806

- 可行性：技术上可行。运行期间没有发现别的组件访问 SPI2，见 [platform.md](platform.md#供电与固件的现状)。
- 要改的部件：GPU 内核驱动映射 SPI2（`0xFEB20000`），移植固件的 SPI 传输与 RK806 读写。另一种做法是新写 SPI 控制器驱动并在 ACPI 表中加入 SPI2 与 RK806 节点，工作量更大。
- 风险：高。同一器件还供 CPU 小核、逻辑、DDR 与常开电源；写错地址、长度或数值会使整机断电或停止响应。
- 收益：低频档可以降压。594 MHz 及以下的档只要 675 mV，动态功耗约降低 19% [推断]。配合 PVTPLL 可以提供 900、1000 MHz 两档。
- 验证：先只读探测，读回 BUCK1 的电压寄存器 `0x1A` 应为 `0x28`；再在注册表开关打开时写入。

### 经 SMC 调用 BL31 的 SCMI 时钟

- 可行，但不调压，只得到 PVTPLL 的频率，见 [platform.md](platform.md#经%20SMC%20调用%20BL31%20的%20SCMI%20时钟)。
- 驱动直接写 GPU GRF 可以得到同样的 PVTPLL 配置，且不依赖闭源 BL31。本方案两者都不采用。

### 结论

- 采用甲：它是唯一无需写 PMIC、无需改固件的路径，且覆盖 800 MHz 以下的全部档。
- 不采用乙：它提高所有档的功耗，而普通 PLL 无法利用提高后的电压。
- 丙作为调压的唯一路径，满足下文"调压的实施约束"后单独实施。

## 频率档

| 档 | 源与分频 | 主线表要求的电压 | 说明 |
|---|---|---|---|
| 198 MHz | GPLL ÷6 | 675 mV | 最低档 |
| 297 MHz | GPLL ÷4 | 675 mV | — |
| 396 MHz | GPLL ÷3 | 675 mV | — |
| 594 MHz | GPLL ÷2 | 675 mV | 缺省上限档 |
| 750 MHz | CPLL ÷2 | 750 mV（按 800 MHz 档） | 仅当注册表把上限设为 750 时使用 |

- 档位与[运行频率](../clock-rate/design.md#可选档)的五档相同，不新增档。
- 750 MHz 档的电压余量约 25 mV，比 594 MHz 档小，因此不作缺省上限，见[750 MHz 档的第一嫌疑](../clock-rate/platform.md#750%20MHz%20档的第一嫌疑)。
- CPLL ÷3（500 MHz）与 ÷5（300 MHz）不加入：GPLL 的四档已覆盖这一范围，加入后更多档依赖 CPLL 核对。

## 运行中切换频率

调档在 PASSIVE 的周期线程中执行。每次调档的步骤：

1. 尝试取得 `CtlLock`，等待时间为 0。取不到时本周期不调档，只计数。
2. 检查 `HwState`。不是 `ON`、`FW_LOADED` 或 `FW_RUNNING` 时不调档：此时设备正在上电、下电或复位。WDDM 下运行期间恒为 `FW_RUNNING`。
3. 目标为 750 MHz 时核对 CPLL。不通过时改用 594 MHz，并记一行 `W`。
4. 按"新源配旧分频的频率是否高于目标"决定先写分频还是先写源，再写 bit14 = 0。不关门控。
5. 读回 `CLKSEL_CON158 & 0x40FF`。不等于目标时写回原值，记一行 `E`，本次加载不再调档。
6. 更新 `Dev->GpuClockMhz`。下一次上电按这个档写频率。

- 当切换时关闭门控时，MCU 与 GPU 总线接口的时钟会停止，正在进行的访问可能无法完成 [推断]。因此运行中切换不关门控，与 Linux 主线和 TF-A 相同。
- 中间频率不超过新旧两端的较大值，见 [platform.md](platform.md#运行中切换频率)。
- 调档不通知固件。固件的空闲与断电定时器不受频率影响。
- 上电时的写频仍按[上电与时钟的设计](../../hw-access/power-clock/design.md#KMD-HW-PWR-CLK%20频率选择与写入)先关门控，因为此时 GPU 断电。
- 实现在 `driver/hw.c` 的 `GpuClockSetRuntime`；上表第 2、4、5 步的判定是 `driver/gpuclk.h` 里的纯函数（`GpuClkStateCanSwitch`、`GpuClkDivFirst`、`GpuClkSelMatches`、`GpuClkRestoreWord`），主机单测直接编同一份。写序与上电 P1 共用 `GpuClkDivFirst`，不另写一套判据。
- 第 5 步写回原值时，低 16 位的写使能全开、值取改前读到的低 16 位。CRU 的高 16 位是低 16 位的写使能，照原样写不会生效。
- 换档写一行 `D` 级日志，内容是改前频率、新档、`CLKSEL_CON158` 的前后值、先写哪一半与用时。拒绝写原因：目标不在表内、CRU 未映射、锁被占、状态不对、整卡复位未收尾、硬件门被独占、CPLL 核对不过都写出对象与取值；同一原因只写第一次，之后计数。
- 与复位互斥：`GpuClockSetRuntime` 取到 `CtlLock`、核过 `HwState` 之后，`Tdr.Active` 非 0（`ResetFromTimeout` 返回之后到 `RestartFromTimeout` 之前）或引擎为 `RESETTING` 时拒绝；再以等待 0 取 `HwGate` 共享，取不到（复位、停引擎、挂起持独占）同样拒绝。整卡 TDR 的复位只持 `HwGate` 独占、不取 `CtlLock`，复位期间 `HwState` 仍能过状态闸门，这两项判定排除了在软复位或 CRU 复位脉冲期间写 `CLKSEL_CON158`。选档线程与 0xE06 都经这里，判定只有这一份。锁序 `CtlLock` → `HwGate`。
- 诊断入口：Escape 0xE06 `GPU_CLOCK`（管理级 + Level 2），工具入口 `kmtprobe clock <mhz>...`。出参给出切换结果、实际档位、读回的 `CLKSEL_CON158` 与先写哪一半，供板上在压力负载下逐档轮换 198、594、750 MHz。它调用同一个 `GpuClockSetRuntime`，锁、状态与复位互斥的判定与选档线程完全一致。
- 0xE06 的设定按 devfreq 的用户频率范围建模（`devfreq_get_freq_range` 取范围、`devfreq_update_target` 钳位）[参考: ext-src/linux-7.4-rc1-files/drivers/devfreq/devfreq.c:92-110]：切换成功后记进 `GPU_DEVICE.GpuClockToolMhz`，相当于用户 min = max = 这一档；`GpuDvfs` 为 1 时选档线程把按负载选出的结果夹进这一档，不再把它改回；温控上限档仍然优先。入参 `Mhz` 为 0 时清除设定，回到按负载选档，不换档。

## 负载统计

- 状态只有忙与闲两种。每次状态变化时，按 QPC 把上一状态的持续时间计入忙时间或闲时间。
- 记为忙：调度线程写队列门铃寄存器时。
- 记为闲：`GpuIfaceGlbEvents`（`driver/iface.c`）收到 `GLB_IDLE` 事件时。
- 两处分别在线程与 DPC 中运行，因此用自旋锁保护这组字段。
- 每次选档时取出忙时间与总时间，再清零。
- 误差：`GLB_IDLE` 在全部任务组空闲 800 µs 之后才到达，每段忙时间最多多计 0.8 ms。这一偏差使选档偏高，不会使性能不足 [推断]。
- 限制：忙的起点依赖调度线程写门铃寄存器。作业不经调度线程提交时，要另找起点。

### 实现

- 累计与取样是 `driver/gpuload.h` 的纯函数（header-only，主机单测 H53）：`GpuLoadMark` 记一次状态并结算上一段，`GpuLoadSample` 并入当前一段后交出忙时间、总时间、忙比例与状态变化次数并把累计清零，`GpuLoadPercent` 算比例。
- 字段是 `GPU_DEVICE` 的 `GpuLoad`，锁是 `GpuLoadLock`（`AddDevice` 初始化）。`GpuLoadSet`（`driver/rk3588gpu.h`）在同一把锁下记忙或记闲，两处调用者都不在这一处写日志。
- 记忙在 `driver/submit.c` 的 `RkgQueuePushLocked` 写队列门铃之后；记闲在 `driver/iface.c` 的 `GpuIfaceGlbEvents` 收到 `GLB_IDLE` 之后。后者可能从 DPC 进入，因此这一处不写日志。
- 调度线程启动时把累计清零，并从那一刻按闲计时。D3 与 D0 之间的睡眠不计入任何一侧：D0 恢复时清零并重新起算。
- 取样与汇总由选档线程做（`driver/device.c` 的 `GpuDvfsThreadMain`，每 50 ms 取样一次）：每次取样交出这段时间的忙时间、总时间、忙比例与状态变化次数；每 60 s 把窗口内各次取样相加，写一行 `I` 级日志 `load: busy <忙时间> us of <总时间> us (<忙比例>%), <变化次数> busy/idle change(s) in 60 s, now busy|idle`。判死与引擎挂起期间仍然输出；TDR 复位期间仍写汇总，但不换档；D3 期间不输出，恢复后继续输出。
- 取样后当前状态与起点保留到取样时刻，因此两段之间不丢时间。调度线程不再取样（两处取样会把同一组累计各清一次，汇总行只剩最后一次 50 ms 的数据），只在每次起线程时把累计清零一次。

## 选档

每 50 ms 选一次档。负载为忙时间除以总时间。

规则是 devfreq 的 simple_ondemand 调速器的整数式（upthreshold 45、downdifferential 5）[参考: ext-src/linux-7.4-rc1-files/drivers/devfreq/governor_simpleondemand.c:44-81]：

1. 总时间为 0 时选范围的上限（`DEVFREQ_MAX_FREQ`）。
2. `Busy × 100 > Total × 45` 时选范围的上限；恰好 45% 不算。
3. `Busy × 100 > Total × 40` 时保持当前档；恰好 40% 不算，要重算目标。
4. 其余情况：目标 = `Busy × Cur ÷ Total`（向下取整）`× 100 ÷ 43`（向下取整），43 是 `45 − 5 / 2` 的整数运算；取不低于目标的最低档（devfreq 缺省标志下 `devfreq_recommended_opp` 取不低于目标的档 [参考: ext-src/linux-7.4-rc1-files/drivers/devfreq/devfreq.c:2082-2095]）。
5. 范围：上限 = 上限档与温控上限档中的较小者；工具经 0xE06 设定过档时下限 = 上限 = 那一档，下限高于温控上限时按温控上限。结果夹进范围。
6. 稳定功耗状态启用时，固定为范围的上限（`GpuClockMHz` 指定的档），不按负载调档；温控上限档仍然生效。

Linux 为防 32 位溢出在忙时间或总时间不小于 2^24 时各右移 7 位；本驱动全程用 64 位整数，不需要这一步。

- 50 ms 约为 3 帧，与 panthor 相同。
- 档位不变时不写寄存器。

### 实现

- 选档判定是 `driver/gpudvfs.h` 的纯函数（header-only，主机单测 H55）：`GpuDvfsPick` 按上面的 6 条规则返回档位表里的一档，`GpuDvfsTierAtLeast` 取不低于目标的最低档，`GpuDvfsTierAtMost` 把结果夹到上限档与温控上限档。参数是当前档、忙时间、总时间、上限档、温控上限档、稳定功耗状态与工具设定的档；固定档的档位判定是 `GpuDvfsFixedPick`，参数是当前档、上限档、温度上限档、上一次的强制标志与工具设定的档（0 = 没有设定），交回目标档与新的强制标志。不访问锁与寄存器。
- 线程在 `driver/device.c` 的 `GpuDvfsThreadMain`：每 50 ms 取一次负载（`gpuload.h` 的 `GpuLoadSample`，与 T2 同一组字段、同一把 `GpuLoadLock`）；`GpuDvfs` 为 1 时按负载选档，稳定功耗状态固定为上限档，两者都经 `GpuClockSetRuntime` 换档。线程每 1 s 重读一次 `Parameters\GpuDvfs`（`GpuThermalSwitchesRefresh`，与温控门限同一节拍）：值变了写一行 `I`，本次循环的选档即按新值，改后不重启 GPU 设备。
- 上限档是 `GPU_DEVICE` 的 `GpuClockLimitMhz`，由注册表 `GpuClockMHz` 选出；当前档仍是 `GpuClockMhz`。温控入参取 `ThermalCapMhz` 与 `ThermalOsCapMhz` 中的较低者：前者按 GPU 通道温度每 1 s 调整，后者每 50 ms 按 Windows 百分比与有效上限计算，规则见[温控降频的设计](../thermal/design.md)。
- 上限档是 750 MHz 而 CPLL 核对不通过时，选档的上限压到 594 MHz，避免每 50 ms 请求一次 750、被退回 594 并写一次寄存器。核对结果记在 `GpuClockCpllBad`，每次上电的 P1 重新核对并更新，CPLL 恢复后下一次上电即可再用 750 档。
- 上一次换档读回不一致（`GpuClockStopped`）后，选档线程不再发起换档；'E' 行在发现时已写。
- 稳定功耗状态：`DxgkDdiSetStablePowerState` 把 `Enabled` 记进 `GPU_DEVICE.StablePower`；选档函数返回上限档，温控上限档仍然夹取。关闭后回到按负载选档。
- 并发：换档都经 `GpuClockSetRuntime`，它取 `CtlLock` 等待 0、核对 `HwState`、拒绝复位未收尾并以等待 0 取 `HwGate` 共享（见[运行中切换频率](#运行中切换频率)）；上电、下电与温断电都持 `CtlLock`，复位持 `HwGate` 独占，因此选档线程不会与它们同时写 CRU。复位期间取样与汇总仍然进行，换档被拒绝并计数。D3 与关机把 `DvfsPauseEvent` 置位，线程整个跳过取样与换档；`StopDevice` 与 `RemoveDevice` 先停掉线程并等它退出，再拆硬件。
- 线程在 `StartDevice` 成功后建立；建立失败只记一行 `W`，行为等于固定档。`GpuDvfs` 为 0 时线程仍建立，做取样与 60 s 汇总；档位只在温度上限档低于上限档、并且当前档高于温度上限档时换成温度上限档，温度回落后随温度上限档逐档升回恢复终点并清除 `ThermalForced` 标志，此后不再动档。恢复终点是工具经 Escape 0xE06 设定的档（按上限档、按档位表向下取档），没有设定时是上限档。当前档不高于温度上限档时不换档：温度上限档只往下限制，不把频率往上换。没有温控降档时线程不换档，工具经 Escape 0xE06 设定的档不被覆盖（`GpuDvfsFixedPick`）。

## 注册表开关

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `GpuDvfs` | 0：固定档；1：按负载调档 | 1 | 启动设备时读一次；选档线程每 1 s 重读，改后不重启 GPU 设备，1 s 内生效 |
| `GpuClockMHz` | 198、297、396、594、750 | 594 | 启动设备时读。`GpuDvfs` 为 1 时是上限档，为 0 时是固定档 |

`GpuClockMHz` 的表外值与类型错误的处理沿用[运行频率的选频规则](../clock-rate/design.md#选频规则)。

## 向系统报告

- `NODEPERFDATA`（`driver/qai.c` 的 `RkgQaiNodePerfData`）：`Frequency` 为当前档，`MaxFrequency` 为上限档，`MaxTransitionLatency` 为最大换档延迟，即历次成功换档中的最大实测耗时（单位 100 ns，`GPU_DEVICE.GpuClockSwitch100ns`，只增不减；没有换过时为 0）。
- `Voltage` 与 `VoltageMax` 保持 0：驱动无法读取 RK806，750 mV 是固件的设定值，不是实测值。
- 不挂载 `DxgkDdiSetPowerPState`；`SupportRuntimePowerManagement` 仍为假。稳定功耗状态经 `DxgkDdiSetStablePowerState` 生效，见"选档"一节的实现。
- 日志：换档写 `D` 级行（`GpuClockSetRuntime`，内容是改前频率、新档、`CLKSEL_CON158` 的前后值、先写哪一半与用时）；每 60 s 写一行 `I` 级汇总。这一行现在的内容是这段时间的忙时间、总时间、忙比例与忙 / 闲变化次数；各档的停留时间与换档次数尚未加入，汇总行的格式与 T2 相同。
- 选档线程的建立与停止写三行 `I` 级日志：`dvfs: thread started (GpuDvfs <开关>, upper <上限档> MHz, stable power <0|1>)`、`dvfs: thread exiting (GpuDvfs <开关>, current <当前档> MHz)`、`dvfs: thread stopped`。

## 调压的实施约束

调压（路径丙）实施时须满足以下约束：

- 写入的寄存器地址固定为 `0x1A`，命令字节的长度字段固定为 0（一个字节）。
- 写入值限定在 675～850 mV（`0x1C`～`0x38`），超出时拒绝并记录取值。
- 升频之前先升压，降频之后再降压。
- 升压后等待电压稳定：按 12.5 mV/µs 计算跳变时间，再加余量。
- 每次写入后读回 `0x1A`。读回值不等于写入值时，停止调压，不再写 SPI2。
- 调压由注册表开关控制，缺省关闭。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 按负载调频 | 固定档在轻负载时浪费功耗，过热时也无法降频 | 保持固定档 | 维护者决定 |
| 不调压（路径甲） | 750 mV 覆盖 800 MHz 及以下的全部档；无需写 PMIC，无需改固件 | 乙：改固件提高电压；丙：驱动写 RK806 | 查证结论 |
| 只用 GPLL 与 CPLL 的整数分频 | 频率确定，已在开发板上逐档验证 | PVTPLL，频率随电压与温度变化 | 维护者决定 |
| 驱动自己选档 | P 状态 DDI 供系统使用，系统的选档规则没有文档，且要先实现运行时电源组件 | 挂载 `DxgkDdiSetPowerPState` | 查证结论 |
| 运行中切换不关门控 | 关门控会停止 MCU 的时钟；Linux 主线与 TF-A 都不关 | 沿用上电时的先关门控 | 查证结论 |
| 忙闲两态加 QPC 计时 | 与 panthor 相同，无需采样寄存器 | 高频采样 `GPU_STATUS` | 查证结论 |
| simple_ondemand，45% 与 5%，50 ms，按 Linux 的整数式（除数 43、向下取整、总时间为 0 选最高） | 与 panthor 相同 | 厂商设备树的 30% 与 10%；按 42.5% 与向上取整近似 | `[参考: ext-src/linux-7.4-rc1-files/drivers/devfreq/governor_simpleondemand.c:44-81]` |
| 0xE06 设定的档按 devfreq 的用户 min/max 夹取，温控优先，`Mhz` 0 清除 | 按负载选档开启时工具设定的档不被下一个周期覆盖，与 Linux 的 sysfs `min_freq`/`max_freq` 同义 | `GpuDvfs` 为 1 时拒绝 0xE06 | `[参考: ext-src/linux-7.4-rc1-files/drivers/devfreq/devfreq.c:92-110]` |
| 缺省上限档 594 MHz | 750 MHz 档的电压余量小 | 上限 750 MHz | 维护者决定 |
