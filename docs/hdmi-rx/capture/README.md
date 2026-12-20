---
id: HRX-CAP
title: 采集驱动
paths: []
---
# 采集驱动

采集驱动 `rk3588hdmirx.sys` 驱动 HDMI 接收控制器，把输入的画面报告为 AVStream 视频采集设备；输入音频驱动 `rk3588hdmirxaud.sys` 把输入的声音报告为录音设备。本文件写四个小模块怎样配合，以及它们共用的数据结构、线程与加锁规则。

## 职责

- 负责：两个驱动的全部功能，见下表。
- 不负责：测试 ACPI 表的构建与安装流程，归[安装与发布](../../install/README.md)（`INS`）。本中模块仅规定两个节点的内容。

## 下级模块怎样配合

| 小模块 | 所在驱动 | 做什么 |
|---|---|---|
| [HDMI 接收控制器](controller/README.md)（`HRX-CAP-CTRL`） | 采集驱动 | 时钟、复位与引脚；EDID 与热插拔；PHY；信号锁定与时序识别；`HRX0` 节点 |
| [帧写入与缓冲](frame-dma/README.md)（`HRX-CAP-FDMA`） | 采集驱动 | 4 GB 以下的连续缓冲；帧 DMA 与 `dma` 中断；缓存维护；格式转换 |
| [Windows 采集接口](avstream/README.md)（`HRX-CAP-AVS`） | 采集驱动 | 驱动骨架、资源与映射、日志、诊断属性集；过滤器与引脚；把转换好的帧交给应用 |
| [输入音频](audio/README.md)（`HRX-CAP-AUD`） | 采集驱动与输入音频驱动 | 接收控制器一侧的音频设置与时钟微调（采集驱动内）；I2S7 接收与录音端点（输入音频驱动）；`HRXA` 节点 |

依赖顺序：接收控制器提供"信号描述"；帧写入与缓冲按信号描述分配缓冲、写帧；Windows 采集接口按信号描述报告数据范围，从帧写入与缓冲取完成的帧；输入音频按信号描述中的音频信息工作。

## 采集驱动的线程与 IRQL

| 执行体 | IRQL | 做什么 | 所属 |
|---|---|---|---|
| PnP 与电源回调（`KSDEVICE_DISPATCH`） | `PASSIVE_LEVEL` | 资源解析、映射；启动设备与回到 D0 只建信号线程，不做长等待；收尾时下电 | `HRX-CAP-AVS`、`HRX-CAP-CTRL` |
| 关机通知（`IRP_MJ_SHUTDOWN`，关机线程） | `PASSIVE_LEVEL` | 停帧 DMA、停信号线程、断开 5V 中断、撤销 HPD、下电、落盘并关日志文件；每一步有时限，不等外部事件；信号线程不退出时持单飞闸下电 | `HRX-CAP-AVS`、`HRX-CAP-CTRL` |
| 信号线程（一个系统线程，`IoCreateSystemThread`） | `PASSIVE_LEVEL` | 先上电、写 EDID，再运行信号状态机：5V 去抖、HPD、PHY、锁定、时序识别、信号变化的轮询；锁定后没有应用在采集时做一次帧 DMA 自检；每一轮末尾更新就绪结论（[接收控制器](controller/design.md)的"就绪结论"）；音频的开关与微调在每一轮末尾按状态调用（锁定且 HDMI 模式时未开则开、已开则每 250 ms 读 FIFO 水位并微调，否则关，见[输入音频](audio/design.md)的"HRX-CAP-AUD-SRC"）。收尾方最多等它 2 秒；移除设备时它未结束的，由它在结束时释放设备上下文 | `HRX-CAP-CTRL`、`HRX-CAP-AUD` |
| 帧 DMA 的"开始"与"停止"（引脚状态切换、`FRAME` 诊断） | `PASSIVE_LEVEL` | 持单飞闸配置并开关帧 DMA；"停止"等最后一次中断，最多 500 ms | `HRX-CAP-FDMA` |
| `dma` 中断的 ISR | DIRQL | 只在"已武装"时读 `DMA_STATUS1` 并写 `DMA_CONFIG5` 清除（未武装不读寄存器——接收控制器可能未上电），记下事件与 DMA 空闲的时刻，排 DPC | `HRX-CAP-FDMA` |
| DMA 的 DPC | `DISPATCH_LEVEL` | 持 `RingLock` 推进缓冲轮转、写下一块的地址、记录完成的帧并置帧就绪事件；引脚在运行时（`RunningPin` 非空，同锁读取）调 `KsPinAttemptProcessing` 通知处理函数；要求停止时关 DMA 并写一行错误现场；锁定丢失时唤醒信号线程 | `HRX-CAP-FDMA` |
| 无信号节拍的定时器 DPC | `DISPATCH_LEVEL` | 每过一个协商帧间隔触发一次，只在信号未锁定或锁定不足 1 秒时置节拍标志并调 `KsPinAttemptProcessing`（应用按帧率收到无信号帧）；`RUN` → `PAUSE` 与 `STOP` 先清启用标志再 `KeCancelTimer` 后 `KeFlushQueuedDpcs` | `HRX-CAP-AVS` |
| 5V 的 GPIO 中断 ISR | DIRQL | 记一次事件，唤醒信号线程 | `HRX-CAP-CTRL` |
| 引脚处理函数 | `PASSIVE_LEVEL` | 取完成的帧，转换并复制到应用的帧缓冲，交出；代号变化时先"停止"再"开始"（两者持单飞闸）；没有画面可交时按节拍写无信号帧 | `HRX-CAP-AVS`、`HRX-CAP-FDMA` |
| 诊断属性的处理函数 | `PASSIVE_LEVEL` | 状态、日志、按需上电与探测、EDID、HPD | `HRX-CAP-AVS` |

- 访问接收控制器寄存器的只有信号线程、诊断属性的处理函数、DMA 的 ISR 与 DPC、引脚状态切换。
- 等待与睡眠仅在 `PASSIVE_LEVEL` 进行。轮询硬件状态位的循环每次等 1 ms（`KeDelayExecutionThread`），每个轮询点都有超时，超时值取 Linux 驱动的值，见各模块的 `design.md`。

## 锁

| 锁 | 类型 | 保护什么 | 持有者 |
|---|---|---|---|
| `CtlLock` | 自旋锁（IRQL ≤ `DISPATCH_LEVEL`） | 接收控制器的状态、电源状态、EDID 与 HPD 的状态字段 | 诊断属性、PnP 与电源回调 |
| `RingLock` | 自旋锁 | 帧缓冲环的状态与地址寄存器的写入 | DMA 的 DPC、帧 DMA 的"开始"（持锁复位缓冲环，随后的中断同步段只写寄存器与置武装）、"取帧"与"归还"（引脚处理函数）。ISR 不取锁，仅把事件位按位或进一个原子变量 |
| `SigLock` | 自旋锁 | 信号描述与信号状态机的状态、两个计数、去抖后的 5V 与两个时刻、驱动计数与状态转换环，以及音频状态 `HRX_AUDIO`（读者复制一份后释放）；信号线程每轮末尾在一次持锁里一起写入状态、信号描述、计数与转换环；HPD 的置位与撤销计数由 `HrxHwHpdSet` 在释放 `CtlLock` 之后另取本锁计入 | 信号线程（写）、诊断属性、引脚处理函数、无信号节拍的 DPC（读） |
| `PathMutex` | 互斥体（`KMUTEX`） | 启动序列与收尾序列（上电、写 EDID、启动或停止信号线程、撤销 HPD、下电） | PnP 与电源回调、关机通知 |
| AVStream 的引脚控制互斥体 | 由 `ks.sys` 持有 | 引脚状态切换与处理函数互斥 | `ks.sys` |

- 共享字段的拷入拷出持锁；硬件访问、睡眠与落盘都在锁外——`CtlLock` 是自旋锁，取它会把 IRQL 抬到 `DISPATCH_LEVEL`，而落盘、分页代码与忙等延时都要 `PASSIVE_LEVEL`。
- 诊断操作（上电、下电、探测、EDID 的写入与回读、HPD 的置位与撤销）与信号线程经同一个单飞闸互斥（`hdmirx/hrx.h` 的 `HrxDiagPowerInFlight`）。帧 DMA 的"开始"与"停止"也持这个闸：try-lock 取不到时每 1 ms 重试，最多 200 ms，仍取不到返回 `STATUS_DEVICE_BUSY` 并写一次原因，调用方下一次再试（[帧写入与缓冲](frame-dma/design.md)的"开始与停止持单飞闸"）。诊断请求与信号线程对闸是 try-lock，不等待：诊断请求遇闸被占时拒绝并写一次原因，信号线程遇闸被占时跳过每轮的动作，状态与两个计数不变，下一个周期重新判定。驱动自己在启动设备与收尾时等闸空闲（上限 2 秒），见[接收控制器](controller/design.md)的"调用者"。信号线程只在持闸时访问寄存器；收尾时线程没有在时限内退出，驱动取闸后一直持有，以此挡住线程，线程结束后才放。
- `dma` 中断的 ISR 与 DMA 的 DPC 只在"已武装"时读写接收控制器的寄存器。"已武装"在打开 `DMA_CONFIG4` 之前置位、在关闭之后清除，都在 `KeSynchronizeExecution` 的中断同步下进行，与 ISR 互斥；未武装的 ISR 不读寄存器——中断连接时接收控制器可能未上电，读下电控制器的寄存器整机停止响应。
- 加锁顺序：`CtlLock` → `SigLock`；`RingLock` 不与其他锁嵌套。
- 持 `CtlLock` 时不调用 AVStream 的同步函数，不等待引脚的状态切换。

## 共用的数据结构

| 结构 | 内容 | 写者 | 读者 |
|---|---|---|---|
| 设备上下文 `HRX_DEVICE` | 资源与映射、开关、日志环、各模块的状态块 | PnP 回调 | 全部 |
| 信号描述 `HRX_SIGNAL` | 是否锁定；宽、高、隔行；像素时钟、帧率（分子与分母）；色彩格式、位深、量化范围、色度标准（BT.601、BT.709 或 BT.2020）、VIC；DVI 或 HDMI；TMDS 1/40 时钟比；音频（有无、采样率）；代号（每次变化加 1）；EOTF（SDR、HDR 伽马、PQ、HLG）与 AVI 信息帧的版本 | 信号线程 | 帧写入与缓冲、Windows 采集接口、输入音频 |
| 帧缓冲环 `HRX_RING` | 每块缓冲的物理地址、虚拟地址、大小、状态（空闲、DMA 正在写、DMA 下一块、完成、正在复制）；完成帧的时间戳、序号；丢帧计数 | DMA 的 DPC、引脚处理函数 | 同左 |

- 信号描述的代号变化表示时序或色彩格式变了。读者发现代号与自己持有的不同时，按变化处理（停止 DMA、重新分配缓冲、输出无信号帧），见 [帧写入与缓冲](frame-dma/design.md) 与 [Windows 采集接口](avstream/design.md)。

## 日志与拒绝原因

- 采集驱动的日志行以 `hdmirx: ` 开头，输出字符串使用英文。日志写进内存环，并由工作项追加到 `C:\rock5t\hdmirx\logs\hdmirx-kernel.log`。
- 返回"不支持""拒绝""参数无效""设备未就绪"一类结果时，日志写出对象、字段与取值；同一原因仅在第一次出现时写出，之后计数，计数在 `hrxdiag state` 中显示。
- 每次写 PMU、CRU、IOC、GRF 或接收控制器之前的第一步，以及第一次读接收控制器之前，先把日志落盘。原因：这些访问出错时整机停止响应，落盘后的最后一行即出错前的步骤。
- 日志文件跨开机追加。关机通知做完时驱动关掉日志文件，此后（包括系统关机时的进入 D3）的行只进内存环与内核调试输出，见[接收控制器](controller/design.md)的"调用者"中的关机路径。

## 禁用设备

- 采集设备可以禁用（`Disable-PnpDevice`、`pnputil /disable-device ACPI\RKCP3008\0`）与重启（`pnputil /restart-device ACPI\RKCP3008\0`）。启用后重新启动设备，开关为 1 时重新建信号线程，线程上电、写 EDID 后运行状态机。
- 驱动更新（`pnputil /add-driver … /install` 之后重启设备）与停用后，最后一个设备移除时驱动映像卸载：卸载例程（`hdmirx/hrx_driver.c` 的 `HrxDriverUnload`）写一行 `driver unload: version …, the image unloads without a reboot`、落盘并关日志文件，再调 `KsInitializeDriver` 填入的卸载例程。运行中要能替换的驱动必须有卸载例程 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/writing-an-unload-routine.md:15]。卸载要求驱动的线程都已退出、工作项都已结束：移除回调与释放设备上下文有界等它们（下文各时限）。
- 禁用时 PnP 先发查询移除，再发移除。`ks.sys` 在移除请求（`IRP_MN_REMOVE_DEVICE`）里先调驱动的停止回调、再调移除回调，日志依次是 `query remove device: allowed`、`stop device`、`remove device`（开发板实测：转储里移除线程的栈是 `IopRemoveDevice` → `ks.sys` → `HrxStopDevice`）。
- PnP 在发查询移除之前，先通知为这台设备登记了目标设备变化的内核态回调与用户态应用（`GUID_TARGET_DEVICE_QUERY_REMOVE`），它们应关闭打开着的句柄；句柄仍开着时 PnP 放弃这次移除 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/handling-a-guid-target-device-query-remove-event.md:15-21]。相机应用与 Frame Server 在这一步关闭过滤器实例，日志有 `filter: closed, N instance(s) left …`。
- `ks.sys` 先取 AVStream 的设备互斥体，再调驱动的启动、查询停止与查询移除回调；进入 D3 等电源请求同样先取它；过滤器的建立与关闭在它之下进行 [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/stream/device-mutex-in-avstream.md:19-35]。设备互斥体被一直占着时，查询移除到不了回调、关机时的进入 D3 也到不了，PnP 与关机一起停住。因此过滤器的 Close 里没有等待（设备接口缓存更新的工作项在释放设备上下文时才等，见 [Windows 采集接口](avstream/design.md)）。
- 驱动在 `IRP_MJ_PNP` 的分派层为启动、停止与移除一类请求前后各写一行（`hdmirx/hrx_driver.c` 的 `HrxDispatchPnpTraced`）：`pnp: <请求名> received, passing it to ks.sys` 与 `pnp: <请求名> returned 0x… after N ms`；请求名有 `IRP_MN_QUERY_DEVICE_RELATIONS(RemovalRelations)`、`IRP_MN_QUERY_REMOVE_DEVICE`、`IRP_MN_REMOVE_DEVICE`、`IRP_MN_CANCEL_REMOVE_DEVICE`、`IRP_MN_SURPRISE_REMOVAL`、`IRP_MN_QUERY_STOP_DEVICE`、`IRP_MN_STOP_DEVICE`、`IRP_MN_CANCEL_STOP_DEVICE` 与 `IRP_MN_START_DEVICE`；查询移除、移除、意外移除、查询停止与停止的 received 一行同步落盘。禁用一直不返回时按这几行判断停在哪一层：
  - 有 `pnp: IRP_MN_QUERY_REMOVE_DEVICE received` 而没有 `query remove device: allowed`：`ks.sys` 在等设备互斥体，占着它的执行体在 `ks.sys` 或本驱动的过滤器建立、关闭与电源回调里 [推断]。
  - 连 `pnp: … received` 都没有：PnP 未把请求发到本驱动——在通知登记者（某个应用或驱动没有关句柄或没有返回），或排在别的设备的 PnP 事件之后 [推断]。
  - 有 `stop device` 而没有 `remove device`：停在停止回调的收尾序列里，下一行原因由收尾序列写出（各等待的时限见下一条）。
- 停止回调广播音频无效并注销驱动间回调、停帧 DMA、停信号线程、撤销 HPD、下电、断开 5V 与帧 DMA 两个中断并解除映射；移除回调撤销关机通知、释放日志的工作项与设备上下文。两个回调里的每一处等待都有时限，超时写一行原因后继续：等驱动间接口的状态工作项最多 2 秒（[输入音频](audio/design.md)）、帧 DMA 的"停止"取闸最多 200 ms 与等最后一次中断最多 500 ms（[帧写入与缓冲](frame-dma/design.md)）、等信号线程结束最多 2 秒、等单飞闸最多 2 秒（[接收控制器](controller/design.md)的"调用者"）、释放设备上下文时等设备接口缓存更新的工作项最多 2 秒、等日志的落盘工作项最多 2 秒、落盘互斥体最多 1 秒。工作项到时限仍在运行时，它会访问的工作项、对象引用或设备上下文保留不释放（有意泄漏），原因行写出对象与已等的毫秒数。
- 信号线程不在时限内退出时禁用仍然走完：日志有 `signal: the thread … has not exited …` 一行（写出已等的毫秒数、状态机状态、等待期间主循环的圈数与单飞闸）；取到单飞闸就仍然撤销 HPD 与下电，闸留着挡住线程；设备上下文交给线程，线程结束时释放（`remove device: the signal thread has not exited; …`）。取不到单飞闸时 HPD 与电源保持原样。
- 禁用一直不返回时设备节点状态的读法（开发板实测 `0x01832002`，禁用前 `0x0180200A`）：`DN_STARTED`（`0x8`）已清，`DN_QUERY_REMOVE_PENDING`（`0x00010000`）与 `DN_QUERY_REMOVE_ACTIVE`（`0x00020000`）置位，两位分别表示设备在一组待移除的设备里、正在经历查询移除 [SDK: shared/cfg.h:245-246]；`Status` 仍显示 `OK`。三者合起来说明移除没有走完 [推断]。
- 能否禁用由设备节点的可禁用位（`DN_DISABLEABLE`，`DEVPKEY_Device_DevNodeStatus` 的 `0x2000`）决定。没有这一位时 PnP 在发任何请求之前就拒绝，`pnputil` 报 `Cannot disable critical system device`，驱动日志里没有查询移除一行。
- 这一位由 PnP 按设备栈对 `IRP_MN_QUERY_PNP_DEVICE_STATE` 的回答计算：栈里任何一层报 `PNP_DEVICE_NOT_DISABLEABLE`，设备就不可禁用。驱动截取这一请求：先交给下层（ACPI 的 PDO），回来后清掉 `PNP_DEVICE_NOT_DISABLEABLE`，其余位不动，并写一行 `query pnp device state: lower driver status …, flags 0x… -> 0x…`。下层的掩码含 `0x20` 说明这一位是 ACPI 一层置的。
- 清位之后设备仍不可禁用时，原因不在设备栈的回答里：PnP 另把分页、休眠、转储路径上的设备与有不可禁用子设备的设备记为不可禁用 [推断]。
- 诊断请求 `power off` 在开关为 1 时被拒（`STATUS_DEVICE_BUSY`）；需要让接收控制器下电时用禁用设备。

## 开关

| 名称 | 取值 | 缺省值 | 生效时机 | 说明 |
|---|---|---|---|---|
| `HdmiRxEnable` | 0、1 | 1 | 启动设备时读 | 1：启动设备时建信号线程，线程上电、写 EDID 后运行信号状态机。0：只用来关掉 HDMI 输入（例如没有这块硬件的板），启动设备时仅读快照，不访问接收控制器，仅诊断请求可按需上电 |
| `EdidProfile` | 0、1 | 0 | 启动设备时读 | 0：首选 1920×1080 60 Hz，TMDS 上限 300 MHz（4K 30 Hz）。1：另加 4K 50/60 Hz，TMDS 上限 600 MHz |

- 不设任何值即是缺省：装上驱动包、开机即用，不写注册表、不重启整板。
- 注册表位置：`HKLM\SYSTEM\CurrentControlSet\Services\rk3588hdmirx\Parameters`，`REG_DWORD`。驱动按驱动包隔离的规定用 `IoOpenDriverRegistryKey`（`DriverRegKeyParameters`）打开服务键的 `Parameters` 子键 [参考: ext-src/ms-wdd-dch/develop_driver-isolation.md:95-125]，没有隔离的驱动包里就是上面这个键。
- 改值之后重启设备即生效，不重启整板：`pnputil /restart-device ACPI\RKCP3008\0`，或停用再启用。
- `HdmiRxEnable` 没设、`Parameters` 子键不存在、类型不是 `REG_DWORD` 时按缺省 1；取值不在 0、1 时也按 1，并写一行日志（开关名、读到的值与改用的值）。无效值不当作关闭：一次误写不应使设备静默失效。`EdidProfile` 读不到或取值不在 0、1 时按缺省 0，取值无效时写一行日志。

## 下级模块

<!-- docs-tree:begin -->
- [HDMI 接收控制器](controller/README.md)（`HRX-CAP-CTRL`）：下发 EDID、热插拔、信号检测与锁定、时序与色彩格式识别；ACPI 表加接收控制器的节点。
- [帧写入与缓冲](frame-dma/README.md)（`HRX-CAP-FDMA`）：把输入的帧写进内存，缓冲轮转，RGB 与 YUV 格式。
- [Windows 采集接口](avstream/README.md)（`HRX-CAP-AVS`）：按摄像头框架报告采集设备，相机应用、OBS 与会议软件可用。
- [输入音频](audio/README.md)（`HRX-CAP-AUD`）：采集 HDMI 输入里的音频，报为录音设备。
<!-- docs-tree:end -->
