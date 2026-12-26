---
id: KMD-HW
title: 硬件访问
paths: []
---
# 硬件访问

本中模块管 GPU 的底层硬件入口：上电与设频率、复位与清缓存、处理三路中断。开机时这三件事按固定顺序连成一条链，三个小模块共用一套状态、锁和失败判据。

## 开机：从上电到中断可用

`StartDevice` 用九步把 GPU 带到中断可用。第 3～8 步在 `CtlLock` 下执行；第 9 步在 bringup 返回、放锁之后。每步只在它的起点状态执行，状态已在后面就跳过。任何一步失败，`StartDevice` 撤回整条链（`GpuStartUnwindHwLocked`）。

| 步 | 做什么 | 归谁 | 之后的 `HwState` |
|---|---|---|---|
| 1 | 按 `_CRS` 映射 GPU 窗口 `0xFB000000`，映射 PMU 与 CRU 两个常开域，登记三路中断资源。只建映射，不读写 | [上电与时钟](power-clock/README.md) | `OFF` |
| 2 | 记开机快照：PMU 六个状态寄存器、CRU 的分频、门控与复位位 | [上电与时钟](power-clock/README.md) | `OFF` |
| 3 | 上电六步（P1～P5 加前置检查；P0 快照见第 2 步），三组 `INT_CLEAR` 写满、三组 `INT_MASK` 写 0 | [上电与时钟](power-clock/README.md) | `ON` |
| 4 | 软复位 `GPU_CMD = 0x101`，轮询等复位完成位，事后按镜像重写三组屏蔽 | [复位与缓存维护](reset-cache/README.md) | `ON` |
| 5 | L2 上电：先写一致性协议 31，等 `L2_PWRTRANS` 清零，写 `GPU_L2_PWRON`，等 `L2_READY` | [复位与缓存维护](reset-cache/README.md) | `ON` |
| 6 | 读入并解析固件，段放进连续内存池，建 AS0 页表 | [固件与 MCU](../firmware/loading/README.md) | `FW_LOADED` |
| 7 | 启动 MCU，等 `JOB_INT_GLOBAL_IF` 的启动完成事件，初始化全局接口 | [固件与 MCU](../firmware/mcu-boot/README.md) | `FW_RUNNING` |
| 8 | 起调度线程，把三组屏蔽写成 GPU `0x00020103`、MMU `0x00000001`、JOB 全 1，引擎进 `READY` | [调度与提交](../scheduling/README.md) | `FW_RUNNING` |
| 9 | bringup 返回成功后置 `IrqConnected`，此后等待可以走中断模式 | [中断与 DPC](interrupts/README.md) | `FW_RUNNING` |

顺序的理由：

- 第 3 步内部三步也不能换：改分频时出现的中间频率要靠关着的门挡住。
- 第 3 步之前不读 GPU 窗口：域断电时读 `0xFB000000` 会让总线报错。
- 软复位排在 L2 上电之前：复位会把 L2 掉电，并清掉 AS0 的 `TRANSTAB` 与 `TRANSCFG`。
- L2 上电排在启动 MCU 之前：MCU 取指要经过 L2。
- 屏蔽只在第 8 步打开。因此第 3～7 步不靠中断，一律轮询。`GpuWaitIrq` 只有在 `IrqConnected` 与该路屏蔽位同时成立时才采用中断模式。
- `IrqConnected` 在 bringup 返回之后才置，因此中断模式最早出现在开机完成之后。
- `HwOn` 是 ISR 能否读寄存器、等待能否看寄存器的总闸：第 3 步末尾置真，拆除时最先撤。
- 第 8 步打开屏蔽之后才有中断认领；计数与来源见[中断与 DPC](interrupts/README.md)。

## 共用的状态

三个小模块读写同一份设备上下文里的这几个字段，语义由本中模块统一。

| 字段 | 含义 | 谁写 |
|---|---|---|
| `HwState` | 六态：`OFF`、`ON`、`FW_LOADED`、`FW_RUNNING`、`BROKEN`、`OFF_KEPT`。每步操作先核对自己的起点状态 | 各步收尾、拆除、复位 |
| `HwOn` | 1 表示 GPU 寄存器可访问 | 上电置真，拆除置假，CRU 硬复位修回真 |
| `IrqConnected` | 1 表示中断可用，决定等待采用中断模式还是轮询 | `StartDevice` 成功后置，拆除清 |
| `Irq[3].Base` | 三路的寄存器基址，按 `_CRS` 顺序定成 job 0、mmu 1、gpu 2 | `AddDevice` |
| `Irq[].Pending`、`Seen` | ISR 认领的位，与给等待者的粘滞位 | ISR 并位、DPC 取位、等待者清位 |
| `Irq[].Info.Mask` | 每路屏蔽值的镜像，复位把硬件清零后靠它重写 | `GpuSetMask` 同时写镜像与寄存器 |
| `IrqEvent` | DPC 合并位之后置的同步事件 | DPC 置，`GpuArmWait` 清 |
| `HwRundown` | 拆除时挡住未完成的寄存器访问 | DPC 持有，拆除等它归零 |
| `RK3588GPU_RESULT` | 每步操作的输出：`Status` 与 `Step`（`RK3588GPU_STEP_*`） | 各步操作；bringup 用它报停在哪一步 |

`OFF_KEPT` 是温断电的状态：整卡断电，固件段、AS0 页表与内存池都保留，供 D0 温重启使用。它不参与开机链的起点判断，D0、D3 与电源循环的温路径读写它。

## 共用的规则

| 规则 | 内容 |
|---|---|
| 加锁层次 | `CtlLock` 串行化上电、复位、拆除、固件操作；`HwGate` 在它之下，共享给读写寄存器的操作线程，独占给复位与停引擎；全序见 `driver/wddmif.h` 第 10 节；原型在头里的 `*Locked` 函数入口用 `RkgLockAssertHeld` 核调用方持锁 |
| IRQL | 上电、复位、清缓存、L2 上下电、等待在 `PASSIVE`；ISR 在 `DIRQL` 只读状态、清源、记位；DPC 在 `DISPATCH` 分派 |
| 不访问寄存器 | `HwOn` 为假或 `HwState` 为 `BROKEN` 时不读 GPU 窗口；PMU 与 CRU 是常开域，随时可读 |
| 先清源再触发 | 触发硬件之前先清自己要等的位与 `IrqEvent`，否则 DPC 晚到的位会被当成这次的结果 |
| 屏蔽是软状态 | 复位把三组 `INT_MASK` 清零，之后由调用者按 `Irq[].Info.Mask` 重写；不重写就收不到中断 |
| 一个 ISR 三路加显示 | 单入口按三组 `INT_STAT` 分辨路；显示分支排在读 GPU 状态之前，归[垂直同步中断](../../display/scanout/vsync/README.md) |
| 超时不重试 | 上电、复位、清缓存、L2 的超时都判失败，不原地重试；只有 TDR 在软复位超时后补一次 CRU 硬复位 |
| 失败后停手 | 进 `BROKEN` 之后不再访问寄存器、电源保持、池故意不释放，只能重启 |

## 失败回退

| 失败点 | 现场 | 回退 |
|---|---|---|
| 上电序列任一步超时或核对不过 | `Step` = `PRECHECK` 或 `FIRST_READ` | 驱动侧已开的电源按原路退回，不重试；不带着故障往下执行 |
| 资源或常开域缺失 | `Step` = `PRECHECK` | `StartDevice` 失败，映射全部撤销 |
| 软复位超时 | `Step` = `RESET` | 整条链失败；TDR 路径补一次 CRU 硬复位后重试整段 |
| L2 上电超时 | `Step` = `L2` | 整条链失败 |
| 固件解析或建页表失败 | `Step` = `FW_PARSE`、`FW_MAP`、`FW_ALLOC` | 固件模块自己释放段与镜像，整条链失败 |
| MCU 没在时限内启动 | `Step` = `MCU_BOOT` | 整条链失败 |
| 引擎启动失败 | `Step` = `STATE` | 整条链失败 |
| 任一步之后失败 | 撤销入口记下当时的 `HwState`、引擎态、`HwOn` | 停引擎，再按已到达的状态反序拆：停 MCU、清缓存、停 AS0、L2 下电、屏蔽清零、撤 `HwOn`、卸固件、下电，最后放池与解映射 |
| 撤销中拆除失败 | `BROKEN: …` | 不再访问寄存器、电源保持原样、池与页表故意留着，只能重启 |
| 开启成功但最后核对不过 | `Step` = `STATE` | 每步都成功却没到 `FW_RUNNING` 加引擎 `READY` 时按失败处理 |

- 每步只在起点状态执行，因此撤销时不必判断"这一步执行过没有"，反序退回即可。
- 睡眠恢复后的 D0 重新执行同一条链：上电同样重写频率，固件从主机侧镜像重装而不读文件，各步的起点状态过滤掉已完成的步骤。温重启另走 `GpuWarmResumeLocked` → `GpuFwReloadAndStart`，同样先上电。

## 关机：按开机相反的顺序

| 步 | 动作 |
|---|---|
| 1 | 停引擎：引擎状态置 `OFF`，看门狗停、未完成的 IOCTL 等完、调度线程停下 |
| 2 | 停 MCU，`HwState` 退回 `FW_LOADED` |
| 3 | 清缓存、停 AS0、MMU 屏蔽清 0 |
| 4 | L2 下电，然后三组屏蔽清 0、三路 `INT_CLEAR` 写满 |
| 5 | 撤 `HwOn`，让 ISR 不再读寄存器 |
| 6 | 卸固件与页表，`HwState` = `OFF`，最后下电（总线空闲、断电、关四个门） |

- 第 3 步失败时先补一次软复位，再进 `BROKEN`，不再继续下电。
- 下电自己失败时 GPU 已停，只记一行错误，`HwState` 仍是 `OFF`。
- 睡眠与关机的拆除采用同一路径，`StopDevice` 另加放池与解映射。

## 复位之后的重建

- 软复位清了四样东西：三组屏蔽、AS0 的 `TRANSTAB` 与 `TRANSCFG`、L2 电源。复位之后必须补 L2 上电与屏蔽重写。
- 复位路径的组合是清缓存、软复位、L2 上电三步，收尾把 `HwState` 退回 `FW_LOADED`，段与页表留给重载复用。
- 重载重新启用 AS0、重拷各段、重启 MCU，然后回到第 7、8 步的状态；步骤见[固件重载](../firmware/reload/design.md)。
- 屏蔽的重写由调用者做：慢复位写启动时那一套值；软复位内部按 `Irq[].Info.Mask` 重写三组屏蔽；清缓存不动屏蔽。
- CRU 硬复位只动复位线，不改时钟，也不重做上电，因此它之后不需要补上电序列。其中"不改时钟"是推断。哪些情况用它归[复位与缓存维护](reset-cache/design.md)与 [TDR 复位与重启](../recovery/tdr/README.md)。

## 术语

| 术语 | 指代 |
|---|---|
| 常开域 | 电源域关着也能读写的寄存器区，本项目指 PMU `0xFD8D8000` 与 CRU `0xFD7C0000` |
| `HwOn` | 设备上下文里的标志，1 表示 GPU 寄存器可以读 |
| 屏蔽 | 每组中断的 `INT_MASK`，1 表示该位可以拉高电平线 |
| 轮询模式 | 不看 `Seen`、直接读 `INT_RAWSTAT` 等完成的等待方式，用于中断不可用的阶段 |

## 下级模块

<!-- docs-tree:begin -->
- [上电与时钟](power-clock/README.md)（`KMD-HW-PWR`）：经 PMU 与 CRU 为 GPU 上电，设置运行频率。
- [中断与 DPC](interrupts/README.md)（`KMD-HW-IRQ`）：处理 job、mmu、gpu 三路中断，在 DPC 中分派。
- [复位与缓存维护](reset-cache/README.md)（`KMD-HW-RST`）：GPU 软复位、CRU 硬复位、L2 上电和清缓存。
<!-- docs-tree:end -->
