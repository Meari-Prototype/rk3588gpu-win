# 上电与频率的设计

本文件写上电、下电两步序列的寄存器操作、判定、超时、失败回退与频率写入。执行哪一步由[启停与电源状态](../../lifecycle/start-stop/README.md)决定，写哪个频率由[频率选择](../../power/clock-rate/README.md)决定，这里只写硬件怎么做。

## 概述

三个微模块按固定顺序配合：

- `KMD-HW-PWR-REG` 映射两个常开域，记只读快照，并在第一次读 GPU 寄存器之前判定可访问性。
- `KMD-HW-PWR-CLK` 在每次上电前按选定的档位写一次 CRU。
- `KMD-HW-PWR-SEQ` 按 P2～P5 推进上电，按三步下电。

上电的六步（P1～P5 加前置检查；P0 快照见第 2 步）：

| 段 | 动作 | 微模块 | 判定 |
|---|---|---|---|
| 快照（P0） | 只读快照：PMU 六个状态寄存器、CRU 的 PLL 与分频门控 | REG | 不写任何寄存器，不访问 GPU 与 QoS |
| P1 | 写 `CLKSEL_CON158` 的源与分频，`bit14` 清 0 | CLK | 读回值 `& 0x40FF` 等于目标值 |
| P2 | 写 `GATE_CON66` 开四个门控；残余关门位单独打开 | SEQ | 读回 bit1/3/4/6/7/8..14 与 `GATE_CON67` bit2/3 全 0 |
| P3 | `0x14C ← 0x00010000`，等 `0x290` bit1 = 1 | SEQ | 每 1 µs 读一次，上限 10 ms |
| P4 | `0x10C ← 0x00010000`，等 `0x118` bit0 = 0、`0x120` bit0 = 0 | SEQ | 各 10 ms |
| 检查 | 四项前置检查 | REG | 任一项不过就不读 GPU 寄存器 |
| P5 | 置 `HwOn`，首次读 `GPU_ID` 并核对五个特征值，三组 `INT_CLEAR` 写满、`INT_MASK` 写 0 | SEQ | 五项全对 |

频率与电源路径在两个字段里交换：`Dev->GpuClockMhz` 是本次上电要写的档位，由 `StartDevice` 选一次；`Dev->PowerPath` 记这次的电由驱动、ACPI 方法还是人工上，下电按它反向执行。

段的顺序不能换：频率先定、门控再开、最后上电。开机时门控可能是开的，而分频是固件留下的值。寄存器偏移与写值见 [platform.md](platform.md)，日志行见 [reference.md](reference.md)。

## KMD-HW-PWR-REG 常开域与可访问性判定

### 触发条件

当 `StartDevice` 解析翻译后的资源表时，`GpuMapAlwaysOn` 建立两个常开域的映射。当需要留下现场、或要在第一次读 GPU 寄存器之前确认可访问性时，调用快照与前置检查。

### 流程

1. `GpuMapPhys` 用 `MmMapIoSpaceEx` 按 `PAGE_READWRITE | PAGE_NOCACHE` 建立非缓存映射，两个窗口各 `0x1000` 字节。
2. 两个映射都在时返回成功，否则返回 `STATUS_INSUFFICIENT_RESOURCES`。
3. `GpuLogSnapshot` 记三行：PMU 的 `0x10C`、`0x118`、`0x120`、`0x14C`、`0x180`、`0x290`；CRU 的 PLL、`CLKSEL_CON158` 与 `159`～`161`；`GATE_CON16`、`GATE_CON66`、`GATE_CON67` 与两条 `SOFTRST`。
4. 快照按 `CLKSEL_CON158` 的源与分频估算频率；`bit14` 为 1 时只记"PVTPLL 路径"，不估频率。
5. `GpuPrecheck` 按 `GpuPrecheckTable` 逐项读值、比对、各记一行，四项全为真时返回真。

四项前置检查：

| 项 | 期望 |
|---|---|
| PMU `0x290` bit1 | 1（域已上电并修复完成） |
| PMU `0x120` bit0 | 0（总线不再隔离） |
| PMU `0x118` bit0 | 0（空闲应答已撤） |
| CRU `0x908` bit1/4/6/7 | 全 0（GPU 的四个时钟没有被门控） |

- PMU 或 CRU 没映射时检查直接失败，不读任何寄存器。
- 检查不过还继续读 GPU 寄存器会让总线报错。`RK3588GPU_F_FORCE` 只把失败降成警告，只在诊断时用。

### 并发与加锁

- 映射在 `StartDevice` 建立，在移除设备时由 `GpuUnmapAll` 一起解除。此后各路径按 `Dev->Pmu`、`Dev->Cru` 是否为空判断能不能读。
- PMU 与 CRU 在 GPU 断电时仍可读写，因此快照与前置检查在任何 IRQL 都安全。
- 快照只读，不写寄存器，可以放在上电、下电、超时的任何时机。

## KMD-HW-PWR-SEQ 上电与下电序列

### 触发条件

当 `HwState` 为 `OFF` 时，`GpuOpPowerOn` 按入参 `Flags` 选路径（`RK3588GPU_F_SKIP_ACPI`、`RK3588GPU_F_USE_ACPI`），并把选中的路径记进 `Dev->PowerPath`：驱动侧执行 P1～P5；ACPI 路径改调 `CKDV`、`CLKE`、`PWON` 三个方法；手工路径不执行序列，只做前置检查与 P5。

### 流程

P2 开四个门控：

1. 写 `0x00D20000`，打开 `clk_gpu_src`、`clk_gpu`、`clk_gpu_coregroup`、`clk_gpu_stacks` 四个门。
2. 再读 `GATE_CON66` 与 `GATE_CON67`。`GATE_CON66` 的 bit3、bit8..14 与 `GATE_CON67` 的 bit2/3 为 1 时，单独写 0 打开，并记一行 `W`。
3. 仍有门关着就写回关闭值并返回 `STATUS_DEVICE_NOT_READY`。
4. 这一步比 Linux 多：Linux 不建模那几个门。它们的值来自固件，为 1 时不打开就访问不到 GPU。

P3 PMU 上电：

1. 先读 `0x290`。bit1 为 1 表示已经上电，跳过握手。
2. 否则写 `0x14C ← 0x00010000`，每 1 µs 读一次，等 bit1 为 1，上限 10 ms。
3. 超时：记快照、写 `0x14C ← 0x00010001` 断电、等 bit1 为 0、关四个门，返回 `STATUS_IO_TIMEOUT`。不重试。
4. GPU 没有内存复位步骤。

P4 撤总线空闲：

1. 写 `0x10C ← 0x00010000`，先等 `0x118` bit0 = 0，再等 `0x120` bit0 = 0，各 10 ms。
2. 失败：记快照，调 `GpuPowerSeqOff` 按原路退回，返回 `STATUS_IO_TIMEOUT`。
3. 两个状态位分开轮询，与 Linux 的做法相同。

P5 第一次读 GPU 寄存器：

1. 置 `HwOn` 为真。这一步经同步例程，见[中断与 DPC](../interrupts/README.md)。
2. 读 `GPU_ID`。值为 0 或全 1 时判失败，`Step` 为 `RK3588GPU_STEP_FIRST_READ`。
3. 再读 `GPU_L2_FEATURES`、`GPU_MEM_FEATURES`、`GPU_AS_PRESENT`、`GPU_SHADER_PRESENT`，与四个期望值逐一比对；任一不符时 `Step` 同为 FIRST_READ。
4. 三组 `INT_CLEAR` 写满，三组 `INT_MASK` 写 0，`HwState` 置 `ON`。

### 下电

| 步 | 动作 | 判定与超时 |
|---|---|---|
| 前提 | MCU 已停、缓存已写回、AS0 已停用、L2 已下电、三组屏蔽清零且三路已清挂起 | 任一步失败就进 `BROKEN`，不继续下电 |
| 1 | `0x10C ← 0x00010001`，等 `0x118` bit0 = 1、`0x120` bit0 = 1 | 各 10 ms |
| 2 | `0x14C ← 0x00010001`，等 `0x290` bit1 = 0 | 10 ms |
| 3 | `GATE_CON66 ← 0x00D200D2`，关四个门 | 读回记日志 |

- GPU 域本来就是断的（`0x290` bit1 = 0）时跳过两步 PMU 握手，只关门。
- 第 1 步等不到空闲就不断电：此时切电会让总线挂住。返回 `STATUS_IO_TIMEOUT` 并留下快照。
- 下电之前先撤 `HwOn`，否则 ISR 还可能去读 GPU 寄存器。

### 失败回退

- P3 超时自己退回断电并关门；P4 超时调下电序列退回。
- `GpuOpPowerOn` 在序列的任一失败点上把 `Step` 记成 `RK3588GPU_STEP_PRECHECK`；`GPU_ID` 不合理或特征值不符时记 FIRST_READ。
- 已上的电按原路退回：驱动侧调下电序列，ACPI 路径调 `PWOF` 与 `CLKD`。手工路径不退回。
- 退回之后 `PowerPath` 置 `GPU_PWR_NONE`，电源交回人。

### 调用点

| 调用点 | 序列 |
|---|---|
| `StartDevice` → `GpuBringupLocked` | 上电 P0～P5，之后软复位、L2 上电、装固件、启 MCU、启引擎 |
| `SetPowerState` → D0 → `GpuBringupLocked` | 冷路径，同上；每个 D0 都重做上电与 P1 |
| `SetPowerState` → D0 → `GpuWarmResumeLocked` → `GpuHwUpLocked` | 温路径，同样先上电，再用原页表重拷段并启动 MCU |
| `SetPowerState` → D3、关机；`StopDevice` | `GpuQuiesce` 停 GPU 后下电 |
| 软复位与 CRU 硬复位 | 不执行这两段序列：复位不动时钟，也不重做上电 |

### 并发与加锁

- 上电与下电都在 `PASSIVE`：`StartDevice`、`SetPowerState`、`StopDevice` 都是 PASSIVE 回调。轮询用忙等，最多 10 ms。
- 同一时刻只有一条路径执行这两个序列，调用者持 `CtlLock`。
- 改 `HwOn` 用 `DxgkCbSynchronizeExecution` 与 ISR 互斥。
- ACPI 路径的求值也在 `CtlLock` 内；评估 ACPI 方法前先落一次盘。

## KMD-HW-PWR-CLK 频率选择与写入

### 触发条件

`StartDevice` 读一次注册表，`GpuClockSelect` 把选中的档位记进 `Dev->GpuClockMhz`。每次上电的 P1 按这个档位写 CRU；750 档的核对也在 P1 做。设备运行期间的切换由另一个入口进入，见下文"运行中切换不关门控"。

### 流程：选频

- 五档：198（GPLL/6）、297（GPLL/4）、396（GPLL/3）、594（GPLL/2）、750（CPLL/2）。
- 没有 `GpuClockMHz` 或键读不了时取 594。
- 值不是 `REG_DWORD` 或不在表内时取 198，并记一行 `W`。

### P1：先关门，再写源与分频

写频的顺序：

1. 750 档先核对 CPLL：`MODE_CON0` 的 bit9～bit8 = 01（bit8 = 1、bit9 = 0，PLL 模式）、`CPLL_CON1` bit13 为 0（没掉电）、`CPLL_CON2` 的低 16 位为 0（整数模式）、`CPLL_CON0/1` 解出的频率正好 1500 MHz。
2. 核对不过就改用 594，并改掉 `Dev->GpuClockMhz`。此后这次启动的 D0 与查询都按 594。
3. 读 `CLKSEL_CON158` 与 `GATE_CON66`。四个门没全关就先写 `0x00D200D2` 关掉。
4. 按"旧分频配新源是否高于目标"决定先后：高于目标先写分频，否则先写源。
5. 两笔写完之后补一笔 `bit14 = 0`，走普通 PLL 路径，不走 PVTPLL。
6. 读回 `CLKSEL_CON158 & 0x40FF`，必须等于 `(源 << 5) | 分频`。不等就记 `E`，四个门保持关，返回 `STATUS_DEVICE_NOT_READY`。

为什么先关门：改源与分频的过程中会出现中间频率。门关着，这些波形到不了 GPU。

中间频率的上界：先写分频时中间值低于旧频率，先写源时不超过目标。

- 每次上电都重写频率，包括冷启动和每次 D0。开机值来自固件，不能当已知值用。
- 冷启动时板上读到 `0x00001F80`：SPLL ÷1 = 702 MHz。Linux 板读到 `0x00001F05`：GPLL ÷6 = 198 MHz。两边的固件状态不同。
- 三笔写的形状与 BL31 设 200 MHz 时相同。
- 档位为 0（设备上下文刚清零）时按表的第一项 198 MHz 写。

### 运行中切换不关门控

GPU 已上电、设备运行期间改源与分频时不关门控：MCU 与总线接口的时钟保持运行，正在进行的访问不受影响。与 P1 的差别只有不关门这一步。

1. 取 `CtlLock`，等待 0；取不到就本次不调档。上电、下电、复位与别的操作都持这把锁，因此不会与 P1 并发。
2. 核对 `HwState` 是 `ON`、`FW_LOADED` 或 `FW_RUNNING`。WDDM 下运行期间恒为 `FW_RUNNING`。
3. 目标为 750 MHz 时核对 CPLL，四项与 P1 相同。
4. 按"新源配旧分频是否高于目标"写两笔，再写 `bit14 = 0`。
5. 读回 `& 0x40FF`；不等时写回改前的低 16 位（低 16 位写使能全开），记一行 `E`，本次加载不再调档。

实现是 `driver/hw.c` 的 `GpuClockSetRuntime`，判定在 `driver/gpuclk.h`。诊断入口是 Escape 0xE06，选档的规则见[调频与调压的设计](../../power/dvfs/design.md#运行中切换频率)。

### 读回的实际频率

`GpuClockLogActual` 按 `CLKSEL_CON158` 的源与分频再读 PLL 参数，计算出实际频率，与选定值比对：相等记 `I`，不等记 `W`。源是 PVTPLL 或未知时，计算结果是 0 MHz。`StartDevice` 成功之后与每个 D0 之后各记一行。

### 并发与加锁

- 选频在 `StartDevice` 读参数时做一次，之后不再读注册表；启动过程中改注册表不生效。
- 写频在 P1 内、持 `CtlLock`、在 `PASSIVE`，只读写 CRU 的常开域。
- 运行中切换同样在 `PASSIVE`、只读写 CRU 的常开域，但取 `CtlLock` 的等待时间是 0：取不到就跳过，与 P1 互斥。

## 依赖

- 不依赖其他小模块：GPU 域在开机时断电，上电与选频先于所有寄存器访问。
- 依赖 ACPI 只提供资源：PMU 与 CRU 两个窗口不在 `_CRS` 里，由本模块按固定地址映射。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 驱动自己写 PMU 与 CRU | 两个窗口不在 `_CRS` 里。驱动自己写能记日志、能轮询，不依赖 ACPI 方法 | 调 SSDT 的 `CKDV`、`CLKE`、`PWON` 方法 | 维护者决定 |
| 整字直写，不做读改写 | 寄存器高 16 位是低 16 位的写使能，只有写 1 的位会变 | 读回来改一位再写回；写使能位会跟着变，可能动到别的电源域 | 代码 |
| 先关门再改源与分频 | 改的过程中出现的中间频率到不了 GPU | 直接改源与分频 | 代码 |
| 每次上电都重设频率 | 开机值来自固件，不能当已知值 | 只在 `StartDevice` 设一次 | 代码 |
| 只用 GPLL 与 CPLL 的整数分频 | 频率精确，不依赖 BL31 与电压 | 走 PVTPLL，频率随电压变化 | 维护者决定 |
| CPLL 核对不过就退回 594 MHz | 750 档的前提不成立时设备仍然能启动 | 让设备启动失败 | 代码 |
| 上电超时不重试 | 电源域未上电时重试不会成功，重试会拖长启动 | 循环重试 | 代码 |
| 前置检查失败按启动失败处理，`F_FORCE` 只降成警告 | 检查不过还读 GPU 寄存器会让总线报错 | 检查不过也继续读 | 代码 |
| 不改电压 | 固件已设 750 mV，Windows 下没有 RK806 驱动，也没有调压需求 | 在驱动里写 PMIC | 维护者决定 |
| 750 MHz 作为可选档，缺省仍是 594 MHz | 750 档在板上做过 97 轮压力测试，失败 2 次，未见复位 | 把 750 MHz 设为缺省 | 开发板实测 |
| CPLL 核对放在每次上电，不放在选频 | CPLL 的状态可能在两次上电之间变化；核对不过时退回 594 而不是失败 | 只在 `StartDevice` 核对一次 | 代码 |
