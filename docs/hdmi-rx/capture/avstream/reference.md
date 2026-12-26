# Windows 采集接口的参考

本文件写采集驱动对外的诊断接口：私有诊断属性集与结构布局、`hrxdiag` 命令、日志行、注册表开关。行为与取舍见 [design.md](design.md)。

## 私有诊断属性集

- 属性集 `HRX_CAP_PROPSET_DIAG`（GUID `f54bf4dc-115f-41e1-8aa6-f020187323f2`，定义在 `hdmirx/hrx_diag.h`）是过滤器的自动化表（`hdmirx/hrx_filter.c` 的 `HrxFilterAutomation`，与标准属性集 `PROPSETID_VIDCAP_VIDEODECODER` 的合成表，见 [design.md](design.md) 的"标准属性"）的两个属性集之一；属性集表 `HrxDiagPropertySets` 与属性条目表 `HrxDiagPropertyItems` 定义在 `hdmirx/hrx_diag.c`。`hrxdiag` 经 `IOCTL_KS_PROPERTY` 在过滤器的设备接口上发送请求；十八个属性（属性号 0～17）都只支持 `KSPROPERTY_TYPE_GET`，`KSPROPERTY_TYPE_BASICSUPPORT` 由 ks.sys 按属性表缺省处理。改变状态的属性把参数作为专属输入、出参结构仍然返回：`SET` 请求的出参缓冲不交给处理函数，操作结果读不到（原因与开发板实测见 [design.md](design.md) 的"私有诊断属性集"）。
- 属性专属输入紧跟 KSPROPERTY 之后：STATE、EDID（读）、FIVEV、SIGNAL、DDC、PHY、DDC_RESET、AUDIO、READY 与 EVENTS 没有，LOG 是 8 字节的起始位置，POWER 是 4 字节的请求（1 上电、0 下电），PROBE 是 4 字节的模式（0 或 1），EDID_WRITE 是 4 字节的档位（0 或 1），HPD 是 4 字节的电平（1 置位、0 撤销），FRAME 是 4 字节的模式（0 只读计数、1 导出一帧），DEBUG 是 4 字节的秒数（0 关、1～600 打开该秒数、0xFFFFFFFF 只查询；其余取值返回 `STATUS_INVALID_PARAMETER`，开关不变），REPLUG 是 8 字节（低电平毫秒 + EDID 变体号）。输入缓冲（KSPROPERTY 24 字节加专属输入）不足时属性请求返回 `STATUS_INVALID_PARAMETER`，日志写出请求的长度与所需长度；多出的字节不参与。专属输入只核对长度，不做用户地址探测，理由见 [design.md](design.md) 的"私有诊断属性集"。
- 出参结构驱动与 `hrxdiag` 共用，头两个字段是结构版本 `Version` 与大小 `Size`（字节）。`hrxdiag` 先核对两个字段再解码：加字段、改布局时对应结构的版本常量（`hdmirx/hrx_diag.h` 的 `HRX_DIAG_STATE_VERSION` 等）递增，本文件、`tools/hrxdiag.ps1` 与主机单测（`test/hrx/test_diag.c` 的 diag layout 节）同步更新。`STATE` 当前是版本 6（原因槽由 96 增到 128，`Reject` 之后的字段各后移 2176 字节），`SIGNAL` 是版本 2。`STATE` 的原因槽数、版本与大小是一组：`hdmirx/hrx_diag.h` 的 `HRX_DIAG_REJECT_SLOTS`、`HRX_DIAG_STATE_VERSION` 与按槽数计算的 `HRX_DIAG_STATE_SIZE`，`tools/hrxdiag.ps1` 的 `$stateRejectSlots`、`$stateVersion` 与按槽数计算的 `$stateSize`；槽数改变时版本递增，两边同步修改。`hrxdiag` 遇到版本或大小不符的出参（例如旧驱动的版本 5、7024 字节）时写出两边的版本与大小并以 1 退出，不解码。
- 改变状态的属性在入参检查之后调用 `HrxCheckAdminRequest`（`hdmirx/hrx_diag.c`）：它取请求者所在进程的主令牌，`SeTokenIsAdmin` 为假时返回 `STATUS_ACCESS_DENIED` 并写一行（同一原因只写第一次）。POWER、PROBE、EDID（读）、EDID_WRITE、HPD、PHY、DDC_RESET 与 REPLUG 调用它；`FRAME` 的模式 1 也调用它（模式 0 只读计数，不需要管理员）；`DEBUG` 在开与关时调用它，只查询时不调用。
- 入参不合法或出参缓冲太小时，属性请求返回 `STATUS_INVALID_PARAMETER` 或 `STATUS_BUFFER_TOO_SMALL`，日志写出字段与取值。
- POWER、PROBE、EDID（写与读）、HPD、DDC 读接收控制器的一段、PHY、DDC_RESET 与 `SIGNAL` 在开关为 0 时的那一次读数全程互斥（`hrx_diag.c` 的单飞闸 `HrxDiagPowerInFlight`）：上电、下电与探测不能交错进行，写 EDID、改 HPD 与 PHY 配置期间的状态不能被并发请求改写。`FRAME` 的模式 1 经帧写入与缓冲的"开始""停止"与寄存器读回（`hrx_dma.c` 的 `HrxDmaStart`、`HrxDmaDiagRegsRead`、`HrxDmaStop`）取同一个闸；等帧与写文件的最多 2 秒里不持闸。闸被占用时请求仍返回成功、出参的结果为 `STATUS_DEVICE_BUSY`，原因写一行（同一原因只写第一次）。持闸的操作不能持 `CtlLock` 自旋锁（会把 IRQL 抬到 `DISPATCH_LEVEL`，而落盘与读快照要 `PASSIVE_LEVEL`），共享字段（快照、控制器状态与 EDID、HPD 的状态字段）的拷入拷出另持 `CtlLock`。`REPLUG` 是这条互斥的例外：诊断 handler 只登记参数、置 `SigRequestEvent`，然后等 `ReplugDoneEvent` 或 `SigExitEvent`（不取 `HrxDiagPowerInFlight`，否则与每一轮都要取闸的信号线程死锁）；信号线程取闸后执行脉冲，完成/就绪时清登记并置完成事件。handler 等完成事件的上限是 `HRX_REPLUG_WAIT_MS`（6000 ms），设备停止、移除或进入 D3 时由退出事件打断并返回 `STATUS_CANCELLED`。
- EDID、EDID_WRITE、HPD、FIVEV、DDC 的接收控制器一段、PHY、DDC_RESET 与 `SIGNAL`（开关为 0 时）要求已上电（接收控制器的状态为 `IDLE`）：不满足时属性请求本身返回成功、出参的 `Result` 为 `STATUS_DEVICE_NOT_READY`，原因写一行（同一原因只写第一次）。DDC_RESET 另要求已写入 EDID，否则无法核对存储是否恢复。

| 属性 | 方向 | 入参 | 出参 | 管理员 | 状态 |
|---|---|---|---|---|---|
| `STATE` | 读 | 无 | `HRX_DIAG_STATE`（9200 字节） | 否 | 已实现；结构版本 6 |
| `LOG` | 读 | 8 字节起始位置（日志流位置，0 从环内最老的行开始） | `HRX_DIAG_LOG`（24 字节）后随正文 | 否 | 已实现 |
| `POWER` | 读（带入参） | 4 字节：1 上电、0 下电 | `HRX_DIAG_POWER`（28 字节） | 是 | 已实现 |
| `PROBE` | 读（带入参） | 4 字节模式：0 上电后立即下电；1 在两者之间读只读探测的 11 个寄存器 | `HRX_DIAG_PROBE`（428 字节） | 是 | 已实现；原为 `OFF` 时探测后下电 |
| `EDID` | 读 | 无 | `HRX_DIAG_EDID`（280 字节，结构版本 2）：回读的 256 字节、最近一次写入的档位与变体（`Variant@276`，0 = EdidProfile，1～5 = 变体） | 是 | 已实现；需已上电 |
| `EDID_WRITE` | 读（带入参） | 4 字节档位（0 或 1） | `HRX_DIAG_EDID`（280 字节，结构版本 2）：结果、第一个不符的偏移与变体（档位写为 0） | 是 | 已实现；按"生成、撤销 HPD、写入（十项序列）、回读逐字节比较、清两个使能位"（[controller/design.md](../controller/design.md#写入与回读)）；需已上电 |
| `HPD` | 读（带入参） | 4 字节：1 置位、0 撤销 | `HRX_DIAG_HPD`（16 字节）：结果与操作后的电平 | 是 | 已实现；置位要求 EDID 已写入，距最近一次撤销不足 143 ms 时驱动补足等待；需已上电 |
| `FIVEV` | 读 | 无 | `HRX_DIAG_FIVEV`（68 字节）：结果、去抖结果、10 个采样、GPIO 中断计数、是否轮询 | 否 | 已实现；需已上电 |
| `SIGNAL` | 读 | 无 | `HRX_DIAG_SIGNAL`（536 字节）：状态机状态、是否由状态机管理、`HRX_SIGNAL` 全部字段、最近一次的 `HRX_SIGNAL_RAW`、三个锁定条件、连续失败次数、未锁定原因与进入当前状态以来的毫秒数，以及信号源属性、交叉核对、"不支持"的原因码与 TMDS 时钟为 0 的毫秒数 | 否 | 已实现；属性号 8；开关为 0 且已上电时本请求读一次并解析，不写寄存器 |
| `FRAME` | 读（带入参） | 4 字节模式：0 只读计数；1 导出一帧；2 导出并对照转换（同一次导出两块原始帧与第一块的 NV12、YUY2、RGB32 三份） | `HRX_DIAG_FRAME`（616 字节，结构版本 3）：结果、模式、缓冲池的布局（宽、高、存储格式、Y 行距、UV 偏移、UV 行距、UV 行数、缓冲字节、块数）、导出帧的序号与中断时刻、文件路径、行标志与 DMA 空闲的事件计数、七个环计数、转换耗时的平均与最大、"开始"后读回的六个寄存器，缓存失效、等待、调度耗时、采样帧数和三组五档直方图，以及画面判读的毒值残留、覆盖率、行差与行偏移、量化越界比例、16×9 网格哈希、两块比较、第二块序号与 ISR 时刻、转换字节数与色度/量化范围 | 模式 0 否；模式 1、2 是 | 已实现；属性号 9；模式 1 导出与采集引脚按同一规则领、放设备上下文的占用凭据 `DmaOwnerToken`，凭据被占（引脚在运行或其他导出）时结果为 `STATUS_DEVICE_BUSY`；模式 2 另取第二块完成帧，两块序号与 ISR 时刻严格增加、两块像素不同（画面在动）时转换对照判 SKIP |
| `DDC` | 读 | 无 | `HRX_DIAG_DDC`（92 字节）：DDC 两脚的 4 个引脚寄存器、DDC 从机相关的 10 个接收控制器寄存器与 `SYS_GRF 0x384` | 否 | 已实现；属性号 10；引脚与 GRF 任何状态都读，接收控制器一段需已上电 |
| `PHY` | 读 | 无 | `HRX_DIAG_PHY`（2608 字节）：一次子模块与 PHY 配置的汇总、最终状态与 64 个步骤槽 | 是 | 已实现；属性号 11；需已上电且 5V 去抖为有 |
| `DDC_RESET` | 读 | 无 | `HRX_DIAG_DDC_RESET`（104 字节）：13 步复位、前后线电平与 EDID 比较、恢复后的寄存器 | 是 | 已实现；属性号 12；需已上电且已写入 EDID |
| `AUDIO` | 读 | 无 | `HRX_DIAG_AUDIO`（96 字节）：接收控制器音频的最近一次读数（有效、采样率、ACR、TMDS 与 AUPLL 频率、`CLK_HDMIRX_AUD` 四个寄存器的最近写值与读回、FIFO 水位与计数、ppm、音频代号） | 否 | 已实现；属性号 13；不访问硬件，没有拒绝路径，出参与命令的细节见 [输入音频的参考](../audio/reference.md) |
| `READY` | 读 | 无 | `HRX_DIAG_READY`（808 字节，结构版本 2）：就绪结论的代码、画面与音频两项、一行英文结论（640 字节）与引脚最近一秒的交帧读数（交帧率、输入画面数、转换最长用时、丢帧与 FIFO 上溢增量、结算距今的毫秒数），版本 2 在其后追加信号与音频代号、状态转换总数、调试开关的剩余毫秒数与驱动计数（104 字节）；`hrxdiag` 仍接受版本 1 的 688 字节 | 否 | 已实现；属性号 14；不访问硬件，没有拒绝路径 |
| `EVENTS` | 读 | 无 | `HRX_DIAG_EVENTS`（2192 字节）：驱动计数、信号与音频代号、拷出时的中断时刻、调试开关的剩余毫秒数与最近 32 次状态转换（从旧到新，每项 64 字节） | 否 | 已实现；属性号 15；不访问硬件，没有拒绝路径；计数与环的含义见 [controller/design.md](../controller/design.md#计数、事件环与调试开关) |
| `DEBUG` | 读（带入参） | 4 字节秒数：0 关；1～600 打开该秒数；0xFFFFFFFF 只查询 | `HRX_DIAG_DEBUG`（24 字节）：是否开着、剩余毫秒数、最近一次打开的秒数 | 开与关是；查询否 | 已实现；属性号 16；不访问硬件、不写注册表、不重启设备，到期自动关；开着期间驱动日志写的转储行见 [controller/design.md](../controller/design.md#计数、事件环与调试开关) |
| `REPLUG` | 读（带入参） | 8 字节：低电平毫秒（按 143～2000 规整）+ EDID 变体号（0 = EdidProfile，1～5） | `HRX_DIAG_REPLUG`（64 字节，结构版本 1）：结果、变体、低电平、撤销/置位/失锁/重锁/就绪时刻、序号与代号、两块校验和、解析结果与档位 | 是 | 已实现；属性号 17；开关 `HdmiRxEnable` 为 1 且有信号线程时由信号线程执行；与其它改变状态的请求不同，开关为 1 时允许；开关为 0 或线程不在时为 `STATUS_DEVICE_NOT_READY`，另一个 replug 进行中为 `STATUS_DEVICE_BUSY` |

### STATE 的出参（结构版本 6）

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（6）与大小（9200 字节）；版本由 5 升到 6 是因为原因槽由 96 增到 128 |
| `WindowBase`、`WindowLength` | 接收控制器窗口的物理基址与长度；未启动或资源解析失败时为 0 |
| `VerA`～`VerD` | 驱动版本四段，与 INF 的 DriverVer 是同一个数 |
| `ResourceStatus` | 资源解析状态（`hdmirx/hrx_calc.h` 的 `HRX_RES_*`） |
| `DmaIndex`、`FiveVIndex` | 两个中断描述符的下标；没有为 -1 |
| `DeviceStarted` | 1 = 设备回调 Start 已成功 |
| `BlockCount`、`MappedCount` | 映射表的块数（8）与已映射的块数 |
| `SwitchesRead`、`HdmiRxEnable`、`EdidProfile` | 注册表开关：`SwitchesRead` 为 1 表示参数键已打开、两个取值已定，为 0 表示参数键打不开、两个取值都是缺省（`HdmiRxEnable` 1、`EdidProfile` 0） |
| `RejectUsed`、`RejectOverflow` | 占用的拒绝原因槽数与槽满后未写行的出现次数 |
| `Blocks[8]` | 每块的名字、物理基址、长度、是否已映射（`Mapped`） |
| `Reject[128]` | 每个原因的文本与出现总次数（见"日志"一节） |
| `CtrlState` | 接收控制器的状态（`hdmirx/hrx_calc.h` 的 `HRX_CTRL_STATE_*`：OFF、IDLE、WAIT、LOCKED、FAILED）；启动设备后为 OFF，上电与下电进入代码后由它们改写 |
| `SnapshotValid`、`SnapshotReadMask` | 快照的有效位与"已读"掩码，含义见[接收控制器](../controller/design.md#HRX-CAP-CTRL-REG%20寄存器与快照)的"快照"一节；掩码 bit i 对应该节快照表的第 i 项 |
| `PowerCheckItem`～`PowerCheckValue` | 按快照计算的"能否上电"判定：`Item` 为 0（通过）或第一个不满足的项号（1～4）；不满足时 `Reg` 是快照表的下标（无寄存器时 0xFFFFFFFF）、`Bit` 是相关位号（无位时 0xFFFFFFFF）、`Value` 是该寄存器的读数（无寄存器时为 0；"能否上电"第 4 项是 `CtrlState` 的状态值） |
| `AccessCheckItem`～`AccessCheckValue` | 同上，"能否访问"判定（项号 1～3） |
| `Snapshot[29]` | 快照的 29 个读数（掩码里未读的项为 0）；寄存器名与顺序见[接收控制器](../controller/design.md#HRX-CAP-CTRL-REG%20寄存器与快照)的"快照"表 |

版本 6 的偏移：`Reject@336`（128 × 68 = 8704 字节，到 9039），`CtrlState@9040`、`SnapshotValid@9044`、`SnapshotReadMask@9048`、两项判定@9052～9080、`Snapshot@9084`，总大小 9200 字节（`Reject` 之前固定 336 字节、之后固定 160 字节）；版本 5 的同一组字段比它们各小 2176 字节（`CtrlState@6864`，总大小 7024 字节）。`hrxdiag state` 的 rejections 一行写出按驱动报告的大小计算的槽数（`N of 128 slots used`，没有原因时 `none (128 slots)`）。

快照在启动设备成功后由 `hdmirx/hrx_hw.c` 读一次（`HrxHwSnapshot`），`STATE` 返回这一份；上电成功后 `HrxPowerOn` 重读一次存回，PROBE 结束时把最后一次读出的快照写回，`STATE` 读到的始终是最近的一份。时钟、门控、引脚与 5V 电平的解码不在 `STATE` 出参里：原始读数按上面的掩码与表解码即可，`hrxdiag state` 按同一套位定义（`hdmirx/hrx_regs.h`）解码打印。

### LOG 的出参（结构版本 1）

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（1）与大小（24 字节） |
| `NextPos` | 下一行之后的流位置，再读时作为入参传回 |
| `Lines` | 本次返回的行数 |
| `Dropped` | 起始位置早于环内最老内容时被跳过的字节数（环覆盖了没落过盘的内容） |

结构后随日志正文：英文 ASCII，每行以换行结束，不含结束符。单次请求最多返回 64 KB 正文。

### POWER 的出参（结构版本 1）

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（1）与大小（28 字节） |
| `Result` | `HrxPowerOn` / `HrxPowerOff` 的返回值（成功为 0）；属性请求本身返回成功。已上电（IDLE）时再上电是幂等请求，直接成功、结果为 0 |
| `FailedNum` | 失败步号：上电为上电步骤表的步号，下电为恢复步骤的顺序号；成功或"能否上电"不通过时为 0 |
| `FailedOffset` | 失败步的块内偏移；第 19 步失败为 0（不对应单个寄存器） |
| `Expected`、`Read` | 失败步的期望值与读数（第 19 步是"能否访问"的项号与相关寄存器的读数） |

失败的原因（块名、寄存器名、读数或 unread）在驱动日志的 `hdmirx: power on` / `power off` 行里，出参不带块名。

### PROBE 的出参（结构版本 1）

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（1）与大小（428 字节） |
| `Result` | 第一个失败步骤的返回值（上电、探测或下电）；全部成功为 0 |
| `Snap[3]` | 三份快照（每份 124 字节，布局与 `HRX_SNAPSHOT` 相同）：[0] 上电前；[1] 上电后——本次请求上电的为上电返回后读出，未上电的（已为 IDLE）与 [0] 相同；[2] 结束时——本次请求下电的为下电返回后读出，未下电的为探测之后的当前值。提前失败时未发生的取点与 [0] 相同 |
| `Probe[11]` | 模式 1 的 11 个读数，按 [controller/platform.md](../controller/platform.md) 的"只读探测的 11 个偏移"表的顺序（表在 `hdmirx/hrx_diag.h` 的 `HrxProbeOffsets`）；模式 0 与未读成时全 0 |

PROBE 只读接收控制器的 11 个偏移，不写它的任何寄存器；第一次读之前驱动把日志落盘（`HrxHwProbeRead` 内做），"能否访问"不通过或窗口未映射时不读，原因写一行（同一原因只写第一次）。原状态不是 `OFF` 或 `IDLE` 时探测拒绝（`FAILED` 的寄存器状态未知；`WAIT` 与 `LOCKED` 本批不可达）。

### EDID 的出参（结构版本 2）

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（2）与大小（280 字节） |
| `Result` | `EDID_WRITE` 是 `HrxHwEdidWrite` 的返回值，`EDID` 是 `HrxHwEdidReadback` 的返回值（成功都是 0）；`EDID` 未上电或回读守卫失败（接收控制器窗口未映射、"能否访问"不通过）为 `STATUS_DEVICE_NOT_READY`，单飞闸被占为 `STATUS_DEVICE_BUSY`，这两种拒绝都不回读、`Data` 不填 |
| `Profile` | 写是写入的档位；读是最近一次写入的档位（没有写入过时无意义；读被拒绝时也填它——已写入的档位在下电时不清） |
| `BadOffset` | 写的第一个不符的字节偏移（0～255，E 级日志写有偏移与两个值）；一致时为 `HRX_DIAG_EDID_BAD_NONE`（0xFFFFFFFF）；读恒为该值 |
| `Data[256]` | 读：回读的 256 字节（`Result` 非 0 时没有回读，不填）；写：不填（保持 0） |
| `Variant@276` | 最近一次写入的变体：0 = 按 `EdidProfile` 的缺省档位；1～5 = 诊断 `REPLUG` 写入的变体（720p、不声明 YCbCr、没有 CTA、SAD 只 44.1 kHz、QS=0）。`EDID_WRITE` 写档位时为 0；读被拒绝时也填它 |

写（`EDID_WRITE`）按 [controller/design.md](../controller/design.md#写入与回读) 的五步：生成、撤销 HPD 并记下时刻、写入（`DMA_CONFIG11` 从地址 0x50 加写使能，逐字节 `DMA_CONFIG10`）、回读逐字节比较（回读先置 `EDID_READ_EN`，经 `DMA_STATUS14`）、两个使能位清 0——无论成败。回读不一致时 HPD 保持撤销，返回 `STATUS_DEVICE_DATA_ERROR`。写与读之前都要已上电、"能否访问"通过、日志已落盘（守卫在 `hrx_hw.c` 的 `HrxHwEdidWrite` / `HrxHwEdidReadback`）。

### REPLUG 的出参（结构版本 1）

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（1）与大小（64 字节） |
| `Result` | 执行结果（NTSTATUS 的数值）：成功为 0；开关为 0、线程不在、另一个 replug 在进行、退出请求或 EDID 写入校验失败时为对应的状态码；属性请求本身返回成功 |
| `Variant` | 本次请求的 EDID 变体：0 = EdidProfile，1～5 = `HrxBuildEdidVariant` 的五种变体 |
| `LowMs` | 本次低电平毫秒数（143～2000，小于 143 按 143） |
| `RevokeMs`、`AssertMs`、`LostMs`、`RelockMs`、`ReadyMs` | 各时刻相对请求被接受时刻的毫秒数，0 = 未发生：撤销 HPD、置位 HPD、置位后的失锁、失锁后的重锁、重锁后结论为就绪 |
| `Sequence` | replug 序号（每接受一次加 1） |
| `Generation` | 最近一次跟踪事件时的信号代号（判据看它是否前进） |
| `Block0Checksum`、`Block1Checksum` | 本次写入的 EDID 两块校验和的低 8 位（应都是 0） |
| `ParseOk` | 1 = 驱动侧 `HrxEdidParseOk` 通过（头、两块校验和、扩展块数与 CTA 标签、首个 DTD 像素时钟） |
| `Profile` | 本次写入所用的档位（变体以第 0 档为底） |

执行顺序照 [controller/design.md](../controller/design.md#HPD) 的"HPD"表与主线 `hdmirx_set_edid`：撤销 HPD、等不少于 143 ms 的低电平、写 EDID 镜像并两遍回读、置 HPD；随后由信号线程的后续各轮记录失锁、重锁与就绪。信号源没有反应时 `LostMs` 为 0（判 SKIP 并写 `source ignored`），驱动没跟上时 `ReadyMs` 为 0 或 `Generation` 没有前进（判 FAIL）。

### HPD 的出参（结构版本 1）

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（1）与大小（16 字节） |
| `Result` | `HrxHwHpdSet` 的返回值；置位成功后又执行 PHY 时，也可能是 PHY 的 `STATUS_IO_DEVICE_ERROR`。没有 5V 而跳过 PHY 不算 HPD 失败；属性请求本身返回成功 |
| `Level` | 操作后的 HPD 电平：1 = 已置位，0 = 已撤销；PHY 失败不改变这个字段 |

入参 1 置位、0 撤销（[controller/design.md](../controller/design.md#HPD) 的表）：置位先写 `HPDLOW` 清 0 与 `CORE_CONFIG` 写 1（先 SCDC_CONFIG、后 CORE_CONFIG，主线驱动的顺序），要求 EDID 已写入并核对过，且距最近一次撤销补足 143 ms（不足时等待，等待行进日志）。成功后立即做 5V 去抖，有才执行 `HrxHwPhyConfigure`，其中的 PHY 步骤表置 `POWERPROVIDED`；没有 5V 或采样失败时跳过 PHY。撤销写 `HPDLOW` 置 1 与 `CORE_CONFIG` 写 0，任何时候可以，并记下撤销时刻。寄存器写之前日志落盘。

### FIVEV 的出参（结构版本 2）

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（2）与大小（68 字节） |
| `Present` | 1 = 去抖判为有 5V；`Valid` 为 0 时无意义 |
| `Valid` | 1 = 10 个采样已读出；0 = `PCLK_GPIO2` 关、GPIO2 未映射或未上电，未读（原因写一行） |
| `Sample[10]` | 10 个采样：`GPIO2` `EXT_PORT` bit15 的电平（0 = 低 = 信号源供 5V），间隔 1 ms |
| `IrqCount` | 5V 的 GPIO 中断 ISR 计数（每变化一次加 1） |
| `Polling` | 1 = 没有第二个中断资源或连接失败（原因在启动日志），5V 轮询 |
| `Result` | 第一个失败步骤的返回值：未上电为 `STATUS_DEVICE_NOT_READY`，采样失败（门控关、块未映射）是该错误；成功为 0。追加在尾部，版本由 1 升到 2 |

去抖是 `hdmirx/hrx_calc_pwr.h` 的 `HrxFiveVDebounce`：至少 7 次为 0 判"有 5V"（[controller/design.md](../controller/design.md#5V%20检测)）。本属性只读 GPIO2 的输入寄存器，不写任何寄存器，也不进单飞闸。

### SIGNAL 的出参（结构版本 2）

`HRX_DIAG_SIGNAL` 共 536 字节，无入参。前 36 字节依次是 `Version`、`Size`、`Result`、`Managed`、`Fresh`、`State`、`FailCount`、`LastReason`、`StateMs`；`Signal`（`HRX_SIGNAL`，120 字节）从偏移 40 起，`Raw`（`HRX_SIGNAL_RAW`，120 字节）从 160 起，`Lock`（`HRX_LOCK_CONDITION`，16 字节）从 280 起，`Source`（`HRX_SIGNAL_SOURCE`，124 字节）从 296 起，`Xchk`（`HRX_SIG_XCHK`，104 字节）从 420 起，其后是 `Unsupported@524`、`TmdsZeroMs@528` 与保留的 `Reserved@532`。五个子结构与 `hdmirx/hrx_calc_sig.h` 的定义同布局（主机单测与驱动的 `C_ASSERT` 同时锁定两边的偏移）。

版本 1（224 字节）是旧驱动的布局：`Signal@40`（112 字节，没有 `Eotf` 与 `AviVersion`）、`Raw@152`（56 字节，前 14 个寄存器）、`Lock@208`，没有尾部。`hrxdiag` 按 `Version` 选布局，旧驱动照样解出版本 1 的各行。

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（2）与大小（536 字节） |
| `Result` | 本请求的结果：成功为 0；单飞闸被占为 `STATUS_DEVICE_BUSY`；未上电（不是 `IDLE`）、守卫不通过或原始读数失败为其错误码 |
| `Managed` | 1 = 状态机在管（开关 `HdmiRxEnable` 为 1），0 = 没有信号线程 |
| `Fresh` | 1 = `Signal` 与 `Raw` 由本请求读出并解析，0 = 取自信号线程最近一次的更新 |
| `State` | 状态机的状态（`HRX_SIG_STATE_*`：0 `IDLE`、1 `WAIT`、2 `LOCKED`）；没有信号线程时无意义 |
| `FailCount` | 连续失败次数（状态机在管时有意义；锁定成功或 5V 消失时清零） |
| `LastReason` | 最近一次未锁定的原因（`HRX_SIG_REASON_*`：1 锁定条件没有同时满足、2～9 合理性检查的各条规则、10 等待锁定超时、11 没有 5V、12 信号变化、13 时序检查不通过但说不出哪一条、14 子模块初始化与 PHY 配置没有完成）；0 为无 |
| `StateMs` | 进入当前状态以来的毫秒数（状态机在管时有意义；`KeQueryInterruptTimePrecise` 的 100 ns 单位 ÷ 10000） |
| `Signal` | 信号描述的全部字段：`Locked`、`Width`、`Height`、`Interlaced`、`HTotal`、`VTotal`、`HSync`、`VSync`、`HFrontPorch`、`VFrontPorch`、`HBackPorch`、`VBackPorch`、`PixelClock`、`FrameNum` 与 `FrameDen`、`ColorFormat`、`BitDepth`、`QuantRange`、`ChromaStandard`、`Vic`、`DviMode`、`TmdsRatio40`、`AudioPresent`、`AudioSampleRate`、`Generation`、`Eotf`（`HRX_EOTF_*`：0 SDR、1 HDR 伽马、2 PQ、3 HLG）、`AviVersion`（0 为没有收到）；字段的算法见 [controller/design.md](../controller/design.md#HRX-CAP-CTRL-SIG%20信号状态机) 的"时序与色彩格式"一节。`BitDepth` 是每像素的总位数（24、30、36、48），与驱动的 signal 日志行相同 |
| `Raw` | 最近一次的原始读数（`HRX_SIGNAL_RAW`）：`MAINUNIT_STATUS` 0x0150、`DMA_STATUS10` 0x4454、`CMU_STATUS` 0x007C、`CMU_TMDSQPCLK_FREQ` 0x0084、`DMA_STATUS2` 0x4434、`DMA_STATUS3` 0x4438、`DMA_STATUS4` 0x443C、`DMA_STATUS5` 0x4440、`DMA_STATUS11` 0x4458、`DEFRAMER_STATUS` 0x027C、`PKTDEC_AVIIF_PH2_1` 0x1200、`PKTDEC_AVIIF_PB3_0` 0x1204、`PKTDEC_AVIIF_PB7_4` 0x1208、`SCDC_REGBANK_STATUS1` 0x058C，以及信号源属性的 16 个：`PKTDEC_AVIIF_PB11_8`～`PB27_24` 0x120C～0x121C、`PKTDEC_AUDIF_PH2_1`、`PB3_0`、`PB7_4` 0x1240～0x1248、`PKTDEC_DRMIF_PH2_1`、`PB3_0` 0x12A0、0x12A4、`HDCP14_STATUS` 0x02B8、`HDCP2_STATUS` 0x02F4、`HDCP_INT_STATUS` 0x50D0、`CED_DYN_STATUS1`、`CED_DYN_STATUS2` 0x0770、0x0774、`DESCRAND_STATUS` 0x0218 |
| `Lock` | 三个锁定条件的判定（由 `Raw` 计算）：`TmdsValidStable`（`MAINUNIT_STATUS` bit1）、`DmaLock`（`DMA_STATUS10` bit3）、`TmdsClockLocked`（`CMU_STATUS` bit4）与 `All` |
| `Source` | 信号源属性（由 `Raw` 算出，`HrxSignalSourceDecode`）：AVI、Audio、DRM 三种信息帧的状态（0 没有收到、1 已解码、2 版本或长度不认识、3 校验和不对）与字段，HDCP 1.4 的状态（0 关闭、1 认证中、2 已认证、3 认证失败）、HDCP 2 的选中与已解密，三个通道的字符误码计数，加扰与解扰同步；字段的含义见 [controller/design.md](../controller/design.md#信号源属性与交叉核对) |
| `Xchk` | 交叉核对（`HrxSignalCrossCheck`）：不一致的项数 `Mismatch@0`、掩码 `Mask@4`（bit n 是第 n 项）、VIC 核对的结论 `VicCheck@8`（0 核对过、1 未锁定、2 没有 AVI、3 VIC 为 0、4 像素重复、5 不在表内）、`AudioNotPcm@12`，以及 11 项的应有值 `Want[11]@16` 与读到的值 `Got[11]@60`。项的次序：0 `avi.checksum`、1 `avi.y`、2～7 `vic.width`、`vic.height`、`vic.interlaced`、`vic.h_total`、`vic.v_total`、`vic.pixel_clock_khz`、8 `audio_if.sample_rate`、9 `audio_if.channels`、10 `audio_if.coding_type` |
| `Unsupported` | `HrxSignalUnsupported(Signal)` 的原因码（`HRX_UNSUPPORTED_*`：1 宽、2 高、3 像素时钟、4 宽高的奇偶、5 位深、6 色彩格式、7 EOTF、8 色度）；`Signal` 未锁定时为 0 |
| `TmdsZeroMs` | `CMU_TMDSQPCLK_FREQ` 读数连续为 0 的毫秒数；读数不为 0 或开关为 0 时为 0 |

- 开关为 1：信号线程每 10～20 ms 读一次，本属性在 `SigLock` 内复制一份线程的字段，不访问硬件，读数最多旧一个轮询周期。
- 开关为 0：没有信号线程。已上电（`IDLE`）时本请求持单飞闸做一次 `HrxHwSignalRawRead` 与 `HrxSignalDecode`（`Fresh` 为 1，只读，不写接收控制器的任何寄存器，不改状态机），使诊断路径 `hpd on` 之后也能读时序；未上电时 `Result` 为 `STATUS_DEVICE_NOT_READY`，闸被占时为 `STATUS_DEVICE_BUSY`，两种情况都不给读数。`State`、`FailCount`、`LastReason` 与 `StateMs` 在开关为 0 时都为 0（状态机没有运行）。
- 一次读出并解析的 `Signal` 里音频两项与代号为 0：本次的原始读数不含 ACR 包寄存器，代号由信号线程在每次变化时加 1。
- 交叉核对：开关为 1 时只在状态为 `LOCKED` 时核对，ACR 采样率取音频模块最近一次的读数；开关为 0 时按本次读数的锁定条件核对，不核采样率。
- 只读，不需要管理员；进入状态机在管的分支时不取单飞闸，也不写任何寄存器。

### FRAME 的出参（结构版本 3）

`HRX_DIAG_FRAME` 共 616 字节，入参是紧跟 KSPROPERTY 的 4 字节模式（0 只读计数；1 导出一帧；2 导出并对照转换）。

| 字段（偏移） | 含义 |
|---|---|
| `Version`、`Size`（0、4） | 结构版本（3）与大小（616 字节）；版本由 1 升到 2 是在尾部追加缓存失效、等待、调度耗时与三组五档直方图，由 2 升到 3 是在其后追加画面判读（`@520..612`） |
| `Result`（8） | 本请求的结果：模式 0 与导出成功为 0；模式 1、2 失败为第一个失败步骤的状态码。属性请求本身成功 |
| `Mode`（12） | 入参的模式原样带回 |
| `Width`～`Blocks`（16～48） | 缓冲池的布局（`hdmirx/hrx_calc_frame.h` 的 `HRX_FRAME_LAYOUT`：宽、高（隔行时是帧高）、存储格式码、Y 行距、UV 偏移、UV 行距、UV 行数、一块缓冲的字节数）与已分配块数；没有分配过缓冲时全 0 |
| `FrameSequence`、`FrameIsrTime`（56、64） | 导出帧的序号（完成时记下，从 1 起）与中断时刻（ISR 在 DMA 空闲位上记下的 100 ns 单位）；没有导出为 0 |
| `FilePath`（72） | 导出文件的 Win32 路径（UTF-16LE，128 个 16 位单元）：`C:\rock5t\hdmirx\frames\frame-<序号>.bin`；未导出为空 |
| `LineFlagCount`、`DmaIdleCount`（328、336） | 行标志与 DMA 空闲事件的次数（含前 6 次不处理的） |
| `Dropped`～`CompletedFrames`（344～392） | 缓冲环的七个计数：丢帧、覆盖、FIFO 上溢、FIFO 下溢、总线错误、锁定丢失、完成帧数（[frame-dma/design.md](../frame-dma/design.md#缓冲状态机)） |
| `ConvAvgUs`、`ConvMaxUs`（400、404） | 纯格式转换的平均与最大单帧耗时（微秒）；从设备上下文持 `RingLock` 读出，正常 `STOP` 后保留至下一次成功 `ACQUIRE` |
| `DmaConfig1`～`DmaStatus10`（408～428） | "开始"后读回的 `DMA_CONFIG1`、`DMA_CONFIG4`、`DMA_CONFIG6`、`DMA_CONFIG7`、`DMA_STATUS1`、`DMA_STATUS10`（按这个顺序）；模式 0 与没读成时为 0 |
| `CacheAvgUs`、`CacheMaxUs`（432、436） | 读前整块缓存失效的平均与最大耗时（微秒） |
| `WaitAvgUs`、`WaitMaxUs`（440、444） | 从本帧处理起点到转换前缓存失效开始的等待平均与最大耗时（微秒） |
| `SchedAvgUs`、`SchedMaxUs`（448、452） | 从完成帧 DMA 空闲中断时刻到缓存失效开始的调度延迟平均与最大耗时（微秒） |
| `StageSamples`（456） | 计入上述分段耗时与直方图的已交付真实输入画面帧数 |
| `ConvHist[5]`、`CacheHist[5]`、`WaitHist[5]`（460、480、500） | 纯转换、缓存失效、处理内等待三段各自按 `[0, 8000)`、`[8000, 12000)`、`[12000, 16000)`、`[16000, 24000)`、`>= 24000` µs 累计的五档直方图计数 |
| `PoisonBytes`、`PoisonRowsChecked`（520、524） | 毒值检查的字节数与检查的行数（Y 与 UV 的首、中、末行去重后之和）；没有写毒值或布局不适用时为 0 |
| `PoisonY0`、`PoisonYMid`、`PoisonYLast`（528、532、536） | Y 平面首、中、末行仍等于毒值的字节数；0 表示该行被 DMA 写满 |
| `PoisonU0`、`PoisonUMid`、`PoisonULast`（540、544、548） | UV 平面首、中、末行的残留毒值字节数；RGB 源没有 UV 平面时为 0 |
| `CoveragePermille`（552） | Y 平面非空行的覆盖率（千分比）：每一行的有效字节里至少有一个非零字节就算该行被写 |
| `RowDiffPermille`、`RowOffset`（556、560） | 相邻行平均绝对亮度差的最小值（千分比）与对应的额外行偏移（0 或 64 字节）；正确布局时最小值在 0 |
| `RangeOutPermille`（564） | 量化越界比例（千分比，只记录）：Y 平面的亮度小于 16 或大于 235 的点占的比例；BGR24 是全范围，不统计 |
| `GridHash`（568） | 16×9 网格取点亮度的 FNV-1a 32 位哈希（只记录：同一窗口里两次导出相同即画面没动） |
| `CompareMoving`、`CompareDiffPermille`（572、576） | 连续两块原始帧是否不同（1 = 画面在动，转换对照判 SKIP）与不同像素比例（千分比） |
| `CompareFiles`、`CompareBytes`（580、600） | 同一次导出用 `hrx_conv.c` 生成的转换结果文件数（0～3）与其中最大的一份字节数（RGB32）；源不是 BGR24 时为 0 |
| `NextSequence`、`NextIsrTime`（584、592） | 第二块完成帧的序号与 ISR 时刻（100 ns）；模式 2 之外为 0。与 `FrameSequence`、`FrameIsrTime` 严格增加才算新鲜 |
| `ChromaStandard`、`QuantRange`（604、608） | 源色度标准（`HRX_CHROMA_*`）与量化范围（`HRX_RANGE_*`），工具的镜像重算用；模式 2 之外为 0 |
| `Reserved`（612） | 保留，为 0 |

- 模式 0：只读计数与缓冲池现状（布局、块数与计数），不访问接收控制器，不需要管理员，`Result` 为成功。
- 模式 1：管理员（非管理员时属性请求返回 `STATUS_ACCESS_DENIED`）。流程：按引脚的同一规则领取 DMA 占用凭据（`HrxPinDmaClaimGated`，持 `RingLock`）——领不到时 `Result` 为 `STATUS_DEVICE_BUSY`，没有导出；开始帧 DMA（"开始"成功但没有打开——挡标志置位、开关为 0、信号未锁定或不受支持——时 `Result` 为 `STATUS_DEVICE_NOT_READY`，没有导出）、读回六个寄存器、等第一个完成帧（最多 2 秒，超时 `Result` 为 `STATUS_IO_TIMEOUT`）、经统一入口取帧、把整块缓冲写到 `C:\rock5t\hdmirx\frames\frame-<序号>.bin`（目录不存在时建；写之前日志落盘）、归还、停止 DMA，最后在唯一的出口放回凭据（停止失败时保留）。写文件期间块保持 `COPYING` 并计入活动复制数；设备释放须等归还，不能仅等待 DPC。任一步失败把状态码放进 `Result` 并写一行原因；计数与布局在收尾时拷出，包含导出期间的变化。
- 模式 2：管理员，与模式 1 相同的领取、开始、寄存器读回与停止；另等第二块完成帧，对第一块数毒值残留并算覆盖率、行差与行偏移、越界与网格哈希，对两块比像素差异。源是 BGR24 时再用同一份 `hrx_conv.c` 生成 NV12、YUY2、RGB32 三份并写成 `frame-<序号>-nv12/yuy2/rgb32.bin`（`FilePath` 仍写原始块）。两块原始帧不同（画面在动）、源不是 BGR24 或分配不到目标缓冲时 `CompareFiles` 为 0，由工具判 `SKIP`；毒值残留与画面差异在驱动里只给读数，判 `FAIL` 由工具按读数做。
- DMA 的占用凭据被采集引脚或其他导出持有时本请求的结果为 `STATUS_DEVICE_BUSY`（采集引脚与导出不能同时写缓冲）：领取与放回都持 `RingLock`，"开始"之前领。拒绝写一行 `frame export: the frame DMA owner token <凭据> is held (a capture pin or another export), resource release <0|1> -> STATUS_DEVICE_BUSY, no frame exported`（同一原因只写第一次，键沿用 `frame export: pin running`）。"开始"失败、没打开与正常结束都在同一出口放回凭据；"停止"失败时保留凭据并写一行 `frame export: kept frame DMA owner token <凭据> (dma stop status 0x<状态码>); new capture is refused until a later stop or the device resource release succeeds`。
- 布局与计数的拷出持 `RingLock`（与 DMA 的 DPC、"取帧""归还"互斥）；寄存器读回经单飞闸与"能否访问"守卫（`hrx_dma.c` 的 `HrxDmaDiagRegsRead`），守卫不通过时读数保持 0 并写一行原因。

### DDC 的出参（结构版本 2）

| 字段 | 含义 |
|---|---|
| `Version`、`Size` | 结构版本（2）与大小（92 字节） |
| `Result` | 接收控制器一段的读出结果：成功为 0；单飞闸被占为 `STATUS_DEVICE_BUSY`；未上电或守卫（窗口未映射、"能否访问"）不通过为 `STATUS_DEVICE_NOT_READY` |
| `CtrlState`、`HpdLevel` | 接收控制器的状态与驱动记下的 HPD 电平（1 = 已置位），持 `CtlLock` 拷出 |
| `PinRead` | 1 = `Pin` 已读出；0 = bus_ioc 未映射（原因写一行） |
| `CtrlRead` | 1 = `Ctrl` 已读出（`Result` 为 0） |
| `Pin[4]` | `hdmirx/hrx_diag.h` 的 `HrxDiagDdcPinOffsets` 的读数：`BUS_IOC 0x078`（复用）、`VCCIO3_5_IOC 0x13C`（上下拉）、`VCCIO3_5_IOC 0x078`（驱动强度）、`VCCIO3_5_IOC 0x23C`（施密特输入） |
| `Ctrl[10]` | `HrxDiagDdcCtrlOffsets` 的读数：`GLOBAL_SWENABLE`、`PHY_CONFIG`、`I2C_SLAVE_CONFIG1`、`HDCP2_CONFIG`、`SCDC_CONFIG`、`SCDC_REGBANK_CONFIG0`、`DMA_CONFIG11`、`MAINUNIT_0_INT_STATUS`、`MAINUNIT_0_INT_MASK_N`、`SCDC_INT_STATUS`；未读时全 0 |
| `SramStatusRead`、`SramStatus` | `SYS_GRF 0x384` 的已读标记与原值；bit10 是 `HDMIRXPHY_SRAM_INIT_DONE`。追加在尾部，结构版本由 1 升到 2 |

引脚的 4 个寄存器在常开的 IOC 里，`SYS_GRF 0x384` 在常开的 GRF 里，任何状态都读，不进单飞闸；接收控制器的 10 个寄存器经单飞闸（下电关掉门控之后再读会让整机停止响应）、要求已上电，守卫与落盘同 EDID（`hrx_hw.c` 的 `HrxHwDdcCtrlRead`），读完写一行 `ddc: …` 日志（10 个读数）。只读，不写任何寄存器，不需要管理员。读出表只含两份 Linux 驱动在没有信号时读过的偏移（[controller/design.md](../controller/design.md#DDC%20从机的时序与引脚)）。

### DDC_RESET 的出参（结构版本 1）

`HRX_DIAG_DDC_RESET` 共 104 字节，无入参。它执行接收控制器专用的四根复位与 DDC 恢复，步骤和判据见 [controller/design.md](../controller/design.md#存储核对与线电平)。HPD 已置位时先撤销，出参 `HpdLevel` 最终为 0；下一次 PHY 配置会重做一次性中断初始化。

| 字段（偏移） | 含义 |
|---|---|
| `Result`（8） | 总结果：复位后存储 256 字节一致且已知采样中 SDA 不再持续为低时为 0；否则为实际失败状态或 `STATUS_DEVICE_DATA_ERROR` |
| `DoneSteps`（12）、`FailedNum`（16）、`FailedOffset`（20）、`Expected`（24）、`Read`（28） | 13 步计划的完成数、第一个失败步及其偏移、期望值与读数；无失败时后四项为 0 |
| `BeforeBusStatus`（32）、`AfterBusStatus`（36） | 前后各一次 64 次线电平采样的 NTSTATUS；成功为 0，失败时低电平次数为 0 |
| `BeforeReadStatus`（40）、`AfterReadStatus`（44） | 前后各一次 256 字节存储回读的 NTSTATUS |
| `BeforeSclLow`、`BeforeSdaLow`（48、52）、`AfterSclLow`、`AfterSdaLow`（56、60） | 前后 SCL、SDA 在 64 次采样中的低电平次数 |
| `BeforeEqual`、`AfterEqual`（64、68）、`BeforeDistinct`、`AfterDistinct`（72、76） | 前后读出的 256 字节与 `Profile` 的相等数、不同取值个数；全同一个字节时不同取值数为 1 |
| `PhyConfig`（80）、`I2cSlave`（84）、`DmaConfig`（88）、`Schmitt`（92） | 恢复后的 `PHY_CONFIG`、`I2C_SLAVE_CONFIG1`、`DMA_CONFIG11` 与 `VCCIO3_5_IOC 0x23C` |
| `Profile`（96）、`HpdLevel`（100） | 比较使用的 EDID 档位与最终 HPD 电平 |

### PHY 的出参（结构版本 1）

`HRX_DIAG_PHY` 共 2608 字节。前 48 字节依次是 `Version`、`Size`、`Result`、`DoneSteps`、`FailedNum`、`FailedOffset`、`Expected`、`Read`、`Count`、`RefHz`、`PhyConfig`、`SramStatus`；`Step[64]` 从偏移 48 起，每项 40 字节，依次是 `Kind`、`Block`、`Offset`、`Mask`、`Value`、`Status`、`Written`、`Read`、`Extra`、`WaitMs`，全部是 32 位无符号整数。

- `Result` 是 `HrxHwPhyConfigure` 的返回值。没有 5V、未上电或守卫不通过时不生成步骤；`Count` 为 0。执行后 `Count` 是计划总步数（常规 41，每次上电后第一次 63），`DoneSteps` 是成功步数，`FailedNum` 是失败步在表中的顺序号（从 1 起，无失败为 0）。
- 每一步的 `Status`：0 成功，1 轮询超时，2 写后回读不符。`Written` 是实际写入值，`Read` 是回读或最终轮询读数，`Extra` 按类型是写前原值、清状态前的读数或 `PHYCREG_STATUS`，`WaitMs` 是实际等待的毫秒数。PHY_WRITE 的 `Offset` 是 PHY 地址，其余步骤是映射块内偏移。
- 工具打印的步数是 `DoneSteps +（FailedNum 非 0 时 1）`，失败步之后的表项不打印。`RefHz` 是写入 `GLOBAL_TIMER_REF_BASE` 的值；`PhyConfig` 与 `SramStatus` 是执行结束时的 `PHY_CONFIG` 与 `SYS_GRF 0x384`。单飞闸被占时 `Result` 为 `STATUS_DEVICE_BUSY`，不执行配置。

## hrxdiag

`tools/hrxdiag.ps1`（PowerShell 7）：经 cfgmgr32 枚举私有类别的设备接口并打开过滤器，以 `IOCTL_KS_PROPERTY` 发送请求，解码后打印英文结果。找不到设备时打印 `hrxdiag: device not found (ACPI\RKCP3008)` 并以 3 退出；属性请求失败或结构版本、大小不符时以 1 退出。

| 命令 | 属性 | 退出码 |
|---|---|---|
| `state` | `STATE` | 0 成功 |
| `log [-Follow]` | `LOG` | 0；`-Follow` 每 500 ms 读一次新行，一直跟，Ctrl+C 退出 |
| `power on`、`power off` | `POWER` | 结果为成功时 0，否则 1；打印结果与失败步 |
| `probe <0或1> [次数]` | `PROBE` | 全部成功时 0，有任一次失败时 1；逐次打印三次快照与（模式 1 的）11 个读数，最后汇总全部成功与否、模式 0 的"结束快照与上电前相同"与模式 1 的"各次读数相同" |
| `edid write [档位]` | `EDID_WRITE` | 回读一致时 0，否则 1；档位 0 或 1，缺省 0；打印结果与第一个不符的偏移 |
| `edid read` | `EDID` | 结果为 0 时 0，否则 1；打印结果、最近一次写入的档位与变体（0 = 缺省档位，1～5 为变体名）与 256 字节（每行 16 字节，行首是该行的十六进制字节偏移 `0000`、`0010`……）与解码：头、两块校验和、制造商与产品码、版本与输入、显示器名称、范围限制、首选时序、扩展块数、CTA 的 VIC 表与 TMDS 上限；结果非 0 时不打印字节 |
| `hpd on`、`hpd off` | `HPD` | 结果为成功时 0，否则 1；打印结果与操作后的电平 |
| `replug <毫秒> [变体]` | `REPLUG` | 结果为 0 时 0，否则 1；低电平毫秒按 143～2000 规整，变体 0 = EdidProfile、1～5 五种变体（缺省 0）；要求管理员，由信号线程执行一次 HPD 脉冲；打印 `REPLUG result=… variant=… low_ms=… revoke_ms=… assert_ms=… lost_ms=… relock_ms=… ready_ms=… sequence=… generation=… block0=… block1=… parse=… profile=… variant_name=…` 一行与几行解释。开关为 0、线程不在时驱动返回 `STATUS_DEVICE_NOT_READY`，另一个 replug 在进行时返回 `STATUS_DEVICE_BUSY` |
| `5v` | `FIVEV` | 结果的值为 0 时 0，否则 1（未上电、采样失败）；打印结果、10 个采样（L/H）、去抖结果、GPIO 中断计数与是否轮询 |
| `signal` | `SIGNAL` | 结果非成功时 1（未上电、闸被占）；结果成功时已锁定 0、未锁定 2；打印结果、是否由状态机管理、状态机状态与失败计数、一行摘要（例 `signal: LOCKED 1920x1080p 59.94 Hz RGB 24-bit limited BT.709 HDMI`）、时序各字段、色彩格式各字段、三个锁定条件与原始读数（版本 2 为 30 个，版本 1 为 14 个）；版本 2 另打印 `hdr : EOTF <名> (<n>), AVI version <n>`、`source info : AVI …`（字段同驱动日志的 `signal: source:` 一行）、`cross-check : <n> mismatch(es); VIC check: <结论>; audio not PCM <0|1>` 与每个不一致项一行 `<obj>.<field>: the source's info frame disagrees with the measured signal {obj= field= want= got=}`、`unsupported : <字段名> (<码>)`，以及一行数值 `signalcode unsupported=<码> tmds_zero_ms=<毫秒> xchk_mask=0x<掩码> vic_check=<码> hdcp14=<码> hdcp2_decrypted=<0|1>`（判据脚本读它，不解析英文）；结果非成功时不打印读数 |
| `frame [stats\|compare]` | `FRAME` | 结果为 0 时 0，否则 1；`stats` 用模式 0（不需要管理员），打印计数与缓冲池现状；不带参数用模式 1（管理员），打印出参并把导出的 `.bin` 转成同名 `.bmp`：BGR24 写 24 位自下而上的 BMP（行按 4 字节对齐），NV12、NV16、NV24 只取 Y 平面写 8 位灰度 BMP（256 级灰度调色板）；`compare` 用模式 2（管理员），打印 `FRAME picture` 与 `FRAME compare` 读数行及 `STAT`/`ERR`/`SKIP`，在电脑侧重算 NV12、YUY2、RGB32 三份并逐字节比，画面在动或源不是 BGR24 时判 `SKIP`（退出码 3）、差异不为 0 判 `ERR`（退出码 1）；`.bin` 转换失败只打印一行原因，退出码仍按结果给 |
| `ddc` | `DDC` | 引脚已读且接收控制器一段的结果为 0 时 0，否则 1；打印状态与 HPD 电平、4 个引脚寄存器与 SCL、SDA 各自的复用、上下拉、驱动强度、施密特输入，接收控制器的 10 个读数与已知位的解码（`GLOBAL_SWENABLE` 各使能位、`PHY_CONFIG` 三位、两个 SDA 保持值、`HDCP2_CONFIG` 的开关位、`POWERPROVIDED` 与 `HPDLOW`、接收端版本、`DMA_CONFIG11` 的从地址与两个使能位、`TIMER_BASE_LOCKED`），以及 `SYS_GRF 0x384` 与 bit10 `HDMIRXPHY_SRAM_INIT_DONE`；接收控制器一段未读时只打印结果 |
| `ddc reset` | `DDC_RESET` | 复位、恢复与复位后核对全部成功时 0，否则 1；需要管理员、已上电且已写入 EDID。打印 13 步进度与失败步、前后 SCL/SDA 低电平次数、前后 EDID 相等数与不同取值数、`PHY_CONFIG`、`I2C_SLAVE_CONFIG1`、`DMA_CONFIG11` 和施密特输入的恢复值 |
| `phy` | `PHY` | 结果为成功时 0，否则 1；需要管理员、已上电与 5V 去抖为有。打印结果、计划与完成步数、参考频率、`PHY_CONFIG` 的 `PHY_RESET`/`PHY_PDDQ`/`HDMI_DISABLE`、SRAM bit10，以及每个已执行步骤的类型、块、偏移、掩码、写值、读回、等待和结果 |
| `audio` | `AUDIO` | 有效时 0、无效时 2；不需要管理员、不访问硬件。打印有效、采样率、ACR 的 N 与 CTS、TMDS 与 AUPLL 的频率、`CLK_HDMIRX_AUD` 四个寄存器的最近写值与读回、FIFO 水位、上溢与下溢计数、重设次数、当前 ppm、最近一次微调距今毫秒数与音频代号；出参的细节见 [输入音频的参考](../audio/reference.md) |
| `ready` | `READY` | 就绪时 0、不就绪时 2；不需要管理员、不访问硬件。打印 `verdict: <驱动的就绪结论>`、`perf: last second …` 与 `readycode code=<代码> video=<画面> audio=<音频> rate_age_ms=<毫秒或 ->` 三行（`state` 与 `signal` 的末尾也打印）。第三行是同一出参的数值：代码取 `HRX_READY_*`（0 就绪，1～8 依次是开关为 0、信号线程不在、正在上电、上电失败、没有 5V、等锁定、锁定失败过、信号超出能力），画面取 `HRX_READY_VIDEO_*`，音频取 `HRX_READY_AUDIO_*`，`rate_age_ms` 是交帧读数结算距今的毫秒数，没有读数时写 `-`；驱动给出版本 2 时另打印第四行 `counters gen=<信号代号> audio_gen=<音频代号> events=<状态转换总数> debug_ms=<调试开关的剩余毫秒数> fivev_rise= fivev_fall= hpd_assert= hpd_revoke= lock= lock_lost= lock_fail= phy_fail= lost_by=<原因名:次数,…\|->`（`state` 与 `signal` 的末尾不打印这一行）；驱动没有该属性时打印 `verdict: not available (…)`。结论的写法见 [接收控制器的设计](../controller/design.md#就绪结论) |
| `events` | `EVENTS` | 0；不需要管理员、不访问硬件。打印计数一行（与 `ready` 第四行相同）、`events count=<项数> total=<写入总数> now=<秒.微秒>` 一行与每项状态转换一行 `event seq=<序号> time=<秒.微秒> age_ms=<距今毫秒> from=<旧状态> to=<新状态> reason=<原因名> code=<原因码> lock=<三个锁定条件，三位 0/1> fivev=<0\|1> fail=<连续失败次数> gen=<信号代号> mode=<宽x高p\|i帧率\|-> tmds_khz=<kHz> link=hdmi\|dvi`（从旧到新） |
| `debug`、`debug on [秒数]`、`debug off` | `DEBUG` | 0；不带参数只查询，`on` 打开 1～600 秒（缺省 10），`off` 关闭；开与关要管理员（被拒时以 1 退出）。打印一行说明（`debug: on, <N> ms left; …` 或 `debug: off`）与 `debugstate active=<0\|1> remaining_ms=<毫秒> seconds=<最近一次打开的秒数>` |
| `dump` | 依次 `STATE`、`SIGNAL`、`READY`、`FIVEV`、`DDC`、`FRAME`（模式 0）、`AUDIO`、`EVENTS` 与 `LOG` | 日志环读出时 0，读不出时 1；各段的退出码写在段尾，不影响总退出码。依次运行 `state`、`signal`、`ready`、`5v`、`ddc`、`frame stats`、`audio`、`events`，最后是日志环的末 200 行；每段 `dump: <段> begin` … `dump: <段> end exit=<该段的退出码>`（段名 `state`、`signal`、`ready`、`5v`、`ddc`、`frame-stats`、`audio`、`events`、`log-tail`），某段失败不中止其余各段。不需要管理员 |
| `-Help` | — | 0，列出全部命令 |

`state` 打印：驱动版本、设备启动与否、资源解析、8 块映射、开关、接收控制器状态、快照的汇总（有效位与已读数）与 29 个读数（未读的项写 unread）、"能否上电"与"能否访问"两项判定的结果、按 `hdmirx/hrx_regs.h` 的位定义解码出的时钟（源、分频与频率）、门控、复位、引脚复用与上下拉、5V 电平，最后是拒绝原因计数。

- `Result` 等状态值按 `hdmirx/hrx_diag.h` 与 WDK `shared/ntstatus.h` 的取值译名（`0xC000009C` `STATUS_DEVICE_DATA_ERROR`、`0xC00000A3` `STATUS_DEVICE_NOT_READY` 等）；表里没有的值只打印十六进制。
- `probe 0` 的"结束快照与上电前相同"排除 `SYS_GRF 0x384` 与 `GPIO2 0x070`（`HrxDiagSnapCompareSkip` 的下标 20 与 28）：实时输入状态，上电序列不写它们。比较行只写这两项的名字，不写两次的取值。

用法错误（命令或参数不合法）在查找设备之前核对，以 1 退出；找不到设备时以 3 退出。`signal` 的 2 表示属性请求成功而信号未锁定，`audio` 的 2 表示请求成功而音频无效。`frame` 的模式 1 要管理员：非管理员发起的请求被系统以 `STATUS_ACCESS_DENIED` 拒绝，工具打印 Win32 错误并以 1 退出。

## INF 与设备接口

安装信息（`hdmirx/rk3588hdmirx.inf`，ASCII，注释为英文）与过滤器描述的类别表一一对应：四个设备接口类别各一个 `AddInterface`，引用串都是 `GLOBAL`（`hrx_driver.c` 建过滤器工厂用的同一个串）：

| 类别 | 接口键 | 用途 |
|---|---|---|
| 私有类别 `HRX_CAP_CATEGORY_PRIVATE`（`{4c51c988-2997-4b8c-955d-8050fb10fef7}`） | `FriendlyName` = `ROCK 5T HDMI Input`；不写 `CLSID` | `hrxdiag` 经接口路径直接打开过滤器发诊断请求 |
| `KSCATEGORY_VIDEO_CAMERA`（`{e5323777-f976-4f5b-9b55-b94699c46e44}`） | `CLSID` = `{17cca71b-ecd7-11d0-b908-00a0c9223196}`（ksproxy）、`FriendlyName` = `ROCK 5T HDMI Input` | 相机应用与 Media Foundation（含 Frame Server）枚举 |
| `KSCATEGORY_VIDEO`（`{6994ad05-93ef-11d0-a3cc-00a0c9223196}`） | 同上 | DirectShow 的视频采集枚举 |
| `KSCATEGORY_CAPTURE`（`{65e8773d-8f56-11d0-a3b9-00a0c9223196}`） | 同上 | 通用采集枚举 |

- 安装类 `Camera`（`ClassGuid={ca3e7ab9-b4c3-4ae6-8251-579ef933890f}`），硬件 ID `ACPI\RKCP3008`，`Include=ks.inf, kscaptur.inf`、`Needs=KS.Registration, KSCAPTUR.Registration.NT`。
- `FriendlyName` 是应用（ffmpeg 的 `-list_devices`、相机应用）看到的设备名；`CLSID` 让 ksproxy 接管过滤器（写法与 avshws 样例 INF 的三个 `AddInterface` 相同）。

## 日志

- 行格式 `[ssssss.uuuuuu] L hdmirx: 正文`：时间戳为开机秒.微秒（`KeQueryInterruptTimePrecise`），`L` 为级别字母，正文为英文 ASCII，一行最长 512 字节（超长截断）。`hpd: asserted` 正文另有 `interrupt time [ssssss.uuuuuu]`，取寄存器置位完成时的同一计时值；GPU 日志的 `GpuNow100ns` 也使用 `KeQueryInterruptTimePrecise`，两边可直接按这个值对齐。级别字母：`E` 错误（设备启动失败一类）、`W` 警告（继续运行但功能受损或拒绝请求）、`I` 正常步骤、`D` 调试。
- 内存环 256 KB（字节环，大小为 2 的幂），写满时覆盖最老的行。被覆盖而没落过盘的部分，落盘时先补一行 `hdmirx: W log: <字节数> bytes overwritten before they were saved`。
- 落盘：工作项把新增的行追加到 `C:\rock5t\hdmirx\logs\hdmirx-kernel.log`（写穿；目录由 `tools/install-resident.ps1` 的采集驱动一步创建）。文件到 8 MB 时改名为 `hdmirx-kernel.log.1`（覆盖旧的 .1）再新建；改名失败（有人不带 FILE_SHARE_DELETE 开着它）时继续写原文件，长过 9 MB 再试。目录或文件打不开时只警告一次，行留在环里。落盘互斥体最多等 1 秒：另一次落盘阻塞在文件写入里时本次不落盘，行留在环里。移除设备时等落盘工作项结束最多 2 秒，超时写 E 级 `log: detach: the flush work item <指针> is still queued or running <T> ms after the stop (limit 2000 ms, stuck in a file write); it is kept (leaked), …`（只进环与调试输出），工作项不释放，也不再同步落盘与关文件。
- `HrxLogPersist`（`hdmirx/hrx_log.c`）同步落盘，供写 PMU、CRU、IOC、GRF 与接收控制器之前调用（PASSIVE_LEVEL）：这些访问出错时整机停止响应，落盘后的文件最后一行就是出错前的最后一步。
- PHY 不在执行过程中逐步写日志。执行完写一行 `phy: D of N steps done in T ms, PHY_CONFIG 0x…, SYS_GRF 0x384 0x…, first failed step F (offset 0x…, want 0x…, read 0x…)`，成功时 `D = N`、`F = 0`，失败时 `D + 1 = F`。`T` 是与 GPU 日志相同计时基准下的整表实际毫秒数。逐步写值、读回、等待与结果仍在 `HRX_DIAG_PHY.Step` 出参里，由 `hrxdiag phy` 打印；5V 去抖不为有写 `phy: not configured: 5V debounce is not present …`。
- PHY 执行前后写 `ddc: before phy: …`、`ddc: after phy: …`。每次 `hpd on` 后另按 50、150、300、600、1200、2500 ms 写 `ddc: <N> ms after hpd on (actual <T> ms): …`，`T` 从寄存器置位完成时算起；PHY 每步与轮询等待之前先采到期项，超过目标时刻立即补采。各行的线电平都是 64 次采样，含 `scl`、`sda`、`hpd pin` 的低电平次数和第一次 `EXT_PORT` 原值。
- `ddc reset` 写一行 `ddc reset: D of 13 steps done, first failed step F; before bus … after bus …; before EDID … after EDID …; PHY_CONFIG … I2C_SLAVE_CONFIG1 … DMA_CONFIG11 … schmitt … -> status …`，包含前后线电平与存储比较。`hpd off` 自动触发时先写 `hpd off: SDA still low in N of 64 samples after 1000 ms (scl N), running ddc reset once`，随后是同一复位结果行；采样失败时写不自动复位的原因。
- `frame` 导出一帧写一行 I 级 `frame: exported frame-<序号>.bin (<N> bytes from block <块号>)`。失败的每一步写一行 W 级（对象与状态码）：目录或文件无法创建（路径与状态码）、写入半途停止（已写字节数与状态码）、写入的字节数不符、最多 2 秒内没有完成帧（完成帧数与丢帧数）、DMA 没有打开或"开始"失败（`Result` 的状态码，具体原因在 `dma:` 行）、占用凭据被占（采集引脚在运行或其他导出）或设备资源释放中时拒绝（`frame export: the frame DMA owner token %llu is held (a capture pin or another export), resource release %u -> STATUS_DEVICE_BUSY, no frame exported`）、"停止"失败时保留凭据并另写一行（`frame export: kept frame DMA owner token %llu (dma stop status 0x%08X); new capture is refused until a later stop or the device resource release succeeds`，凭据留到下一次"停止"或设备资源释放成功）；寄存器读回被守卫拒绝时写一行 `dma: diag regs: access check failed …`（同一原因只写第一次）。写文件之前先把日志落盘。
- 引脚的状态切换、唤醒线程与处理函数（`hrx_pin.c`）写 `pin:` 行：专用高优先级唤醒线程启动写 I 级 `pin: kick thread started (priority 16, affinity 0x<亲和性>; <N> processor(s) in group 0, efficiency classes <最低>..<最高>, map 0x<等级表>)`（亲和性 0 表示不限制；等级表每 4 位一个处理器，处理器 0 在最低 4 位，`F` 表示没有读数，本板预期 `affinity 0xF0`、`map 0xFFFFFFFF11110000`），读能效等级失败写 W 级 `pin: KeQueryLogicalProcessorRelationship(RelationProcessorCore) failed (status 0x…, length <N>); the kick thread runs on any processor`，停止写 I 级 `pin: kick thread stopped <T> ms after the exit request`（2 秒内未退出写 E 级原因并保留线程与设备上下文，引脚关闭排空满 2 秒写 W 级原因）；进入 `ACQUIRE` 写 I 级 `pin: acquired, <宽>x<高> subtype code <码>, generation <代号>, plan <计划是否就绪>, dma open <0|1>, start retry <0|1>`；停止采集时写一行 I 级汇总 `pin: stop summary: bands <本次采集用过的最大条带数>, completed <完成帧数>, delivered <交出帧数>, dropped <总丢帧数> (ring <环丢帧>, incomplete <不完整帧>, layout <布局不符>, ts_guard <时间戳守护>), stabilize_black <稳定期换黑帧数>, conv avg <平均> us max <最大> us [<五档计数>], cache avg <平均> us max <最大> us [<五档计数>], wait avg <平均> us max <最大> us [<五档计数>], sched avg <平均> us max <最大> us, stall_restart <X>, error_restart <Y>`，紧接一行 I 级 `pin: stop conv cpu: bands <N>, fast/slow/migrated band0 <F>/<S>/<M>, band1 <F>/<S>/<M>, band2 <F>/<S>/<M>, band3 <F>/<S>/<M>, wait_over_1s <W> (thread affinity 0x<亲和性>, efficiency classes <最低>..<最高>)`（每个条带的每帧转换按结束时所在处理器的能效等级计入 `fast` 或 `slow`，转换中途换了处理器另计 `migrated`；第 0 条带是处理线程，第 i 条带是工作线程 i，没有用到的条带为 `0/0/0`；`wait_over_1s` 是处理线程等工作线程超过 1 秒的帧数；见[设计](design.md#处理线程与处理器)）；格式转换的工作线程池建立后写 I 级 `pin: conversion bands <N> (switch ConvBands <开关值>, <K> processor(s) in the fastest class, <M> worker thread(s), priority 16, affinity 0x<亲和性>)`，某个工作线程建立失败写 W 级 `pin: IoCreateSystemThread for conversion worker <序号> failed (status 0x…); <M> worker thread(s) started, bands <实际> instead of <计划>`，取线程引用失败写 W 级 `pin: conversion worker <序号> reference failed (status 0x…); all worker threads are stopped and conversion runs on the kick thread only (bands 1)`，上一次的工作线程没有退出时写 W 级 `pin: <M> conversion worker thread(s) from the previous start have not exited; conversion runs on the kick thread only (bands 1)`；建池时派发权不为 0 写 W 级 `pin: conversion dispatch flag ConvPoolBusy is <值> at worker pool start (expected 0, <M> worker thread(s)); no worker is started and conversion runs on the kick thread only (bands 1 instead of <计划>)`（同一原因仅写第一次）；处理线程等工作线程超过 1 秒写 W 级 `pin: conversion workers have not finished <K> band(s) of a <宽>x<高> frame after 1 s; the kick thread keeps waiting (…; counted as wait_over_1s)`（同一原因仅写第一次，之后计入 `wait_over_1s`），等待返回值既不是 `STATUS_WAIT_0` 也不是 `STATUS_TIMEOUT` 时另写 W 级 `pin: KeWaitForMultipleObjects (WaitAll) for <K> conversion band(s) of a <宽>x<高> frame returned status 0x… instead of STATUS_WAIT_0; treated as a timeout, the kick thread keeps waiting`（同一原因仅写第一次，按超时处理、继续等）；工作线程停止写 I 级 `pin: conversion workers stopped <T> ms after the exit request`，派发权 2 秒内没有回收写 E 级 `pin: conversion still dispatched <T> ms after the worker stop request (limit 2000 ms); <M> worker thread(s) and the device context are kept`，某个工作线程 2 秒内没有退出写 E 级 `pin: conversion worker <序号> (thread <指针>) has not exited <T> ms after the exit request (limit 2000 ms); the thread reference is kept`（两种情况都保留设备上下文）；代号变化写 I 级 `pin: generation <旧> -> <新>: …`；转换计划无法建立写 I 级 `pin: plan not built (frame layout reason <码>), the pin shows black frames until the signal locks` 或 W 级 `pin: plan init failed (reason <码>, format <宽>x<高> subtype code <码>), the pin shows black frames`；"开始"的其他失败写 W 级 `pin: dma start failed (status 0x…), the pin still acquires and shows black frames`（具体原因在 `dma:` 行）；时间戳倒退或相邻间隔不足半帧触发守护时写 W 级 `pin: sample dropped by timestamp guard (frame time <时刻>, last presentation <上次流时间>, min step <半帧步长>)`（同一原因仅写第一次）；固定工作区、映射表初次分配或扩容失败写 E 级，写出输出宽高、本次需要字节数与已有实际容量，失败时保留旧表；对象包登记失败写状态码。设备资源释放中领取凭据、或登记 `RunningPin` 前凭据已失效时返回 `STATUS_DEVICE_BUSY`，W 级日志写引脚、双方 token 与释放状态（同一原因仅写第一次）；领先边沿的帧小于协商的图像大小写 W 级 `pin: leading edge frame is <N> bytes, want <M> (allocator framing mismatch)`（同一原因仅写第一次）。
- 缓冲资源同步（`hrx_dma.c`）：存在尚未归还的复制时写 I 级 `dma: buffer release waits for <活动块数> active copying block(s), pool blocks <池块数>`，随后在 `PASSIVE_LEVEL` 等手动复位事件；最后一次归还置事件，没有超时释放路径。`DmaOpen` 非零时适配器释放仍写 E 级跳过原因并保留资源，不进入该等待。开始、重分与释放由 `DmaBufferMutex` 互斥，事件字段与锁序见 [design.md](design.md) 的"引脚与帧交付"。
- PnP 请求在分派层的前后（`hrx_driver.c` 的 `HrxDispatchPnpTraced`）写 I 级 `pnp: <请求名> received, passing it to ks.sys` 与 `pnp: <请求名> returned 0x… after <N> ms`，请求名是启动、停止与移除一类（含 `IRP_MN_QUERY_DEVICE_RELATIONS(RemovalRelations)`）；读法见 [采集驱动](../README.md#禁用设备)的"禁用设备"。启动与收尾序列等互斥体超过 4 秒写 W 级 `signal path start|stop: the start/stop sequence mutex is still held after 4000 ms (another start, stop or shutdown sequence still runs); waiting on`，取到时写 `… acquired after <N> ms`。
- 过滤器实例与设备接口缓存的更新（`hrx_filter.c`）写 `filter:` 行：实例建立写 I 级 `filter: created, <模式数> modes, <范围数> ranges, generation <代号>`；缓存的更新成功写 I 级 `filter: cache data updated for generation <代号>`（更新由引脚处理函数、`FRAME` 诊断与一个 1 秒周期的检查触发，同一代号只更新一次，见 [design.md](design.md) 的"数据范围"），失败写 W 级 `filter: cache data update failed for generation <代号> (status 0x…)`，过滤器工厂缺失写一次 `filter: no filter factory for the cache update (generation <代号>)`，缓存更新的工作项在添加设备时分配，失败写 W 级 `filter: cache update work item allocation failed (device object <指针>); the device interface cache is not refreshed for this device`，此后第一个过滤器实例建立时写一次 `filter: no cache update work item …`。每次关闭过滤器实例写 I 级 `filter: closed, <N> instance(s) left (cache update worker <M> active, not waited for under the AVStream device mutex)`；释放设备上下文时缓存更新的工作项超过 2 秒仍在运行写 E 级 `release: the cache update work item <指针> is still active (<M>) <T> ms after the stop (limit 2000 ms); the work item and the device context <指针> are kept (leaked)`（见 [design.md](design.md) 的"数据范围"）。缓存更新的数据范围生成失败另有 `filter: mode table does not fit …` 与 `filter: bag add …`（对象与状态码）。
- 标准属性的请求（`hrx_filter.c` 的 `PROPSETID_VIDCAP_VIDEODECODER` 与 `hrx_pin.c` 的 `PROPSETID_VIDCAP_DROPPEDFRAMES`，都只读）flags 不符或出参缓冲不足时各写一行 W 级（属性名、请求的长度与所需长度，同一原因只写第一次）；请求的 IRP 上没有设备或引脚上下文写一行 E 级。读成功不写行。
- 拒绝原因：`HrxLogRejectOnce` 以简短的字符串字面量为键，同一原因只在第一次出现时写行，其后只计数。计数随 `STATE` 出参在 `hrxdiag state` 的 rejections 一节显示；原因槽有 128 个。驱动里的去重键现有 121 个（主机单测 `diag reject keys` 组的末条写出当前总数），来源有四种：直接传给 `HrxLogRejectOnce` 的字面量、`HrxHwLogNotReady` 的键、开关拒绝（`HrxDiagSwitchBusy`）的键与各守卫经 `What` 传入的名称。同一次开机里出现的不同原因多于槽数时，槽满后的原因不再写行，只累计溢出次数，同样显示。主机单测的 `diag reject keys` 组扫描 `hdmirx/` 的源码数出全部去重键，核对总数不超过槽数；新增原因使总数超过槽数时该组失败，此时加大槽数并递增 `STATE` 的版本。新写一个把键转给 `HrxLogRejectOnce` 的函数时，把它与键所在参数的下标补进该组的转发表 `gHrxKeyFns`，否则该组报出这个函数名并失败。
- `signal` 属性只在读不到时写行：未上电（`prop signal: controller state N, want IDLE (powered on)`）、单飞闸被占、原始读数的守卫不通过（`signal raw read: access check failed …`）与读取失败各一行（同一原因只写第一次）。读成功不写行：开关为 1 时线程每 10～20 ms 读一次，诊断请求再写行会把日志环占满。
- 运行时调试开关（`DEBUG` 属性，`hrxdiag debug`）：打开写 I 级 `debug: on for <N> s (raw readings on change, pin stage timings and audio level every second)`，到期写 I 级 `debug: off (expired after <N> s)`，`hrxdiag debug off` 写 I 级 `debug: off (requested, <M> ms were left)`。开着期间信号线程在读到原始读数的轮次写 D 级转储行：`signal.dump raw: <14 个寄存器字，按 HRX_SIGNAL_RAW 的字段次序> (state <状态>, changes <N> since the last dump)`、紧随的 `signal.dump avi: <AVI 信息帧的 10 个字节：版本、长度与 PB0～PB7>` 与 `signal.dump source: <信号源属性的 16 个寄存器字，按 HRX_SIGNAL_RAW 第 15 个字段起的次序>`（三行同一份读数；打开后首轮必写，此后读数变化才写，两份至少相隔 100 ms）；`pin.dump stages: last second <帧率> fps, input <N>, conversion max <微秒> us, dropped <N>, fifo overflow <N>; since start: …`（有应用在采集时每秒一行，末尾是转换、缓存、等待、调度四段的耗时汇总）；`audio.dump level: valid <0|1> rate <Hz> fifo <水位> ovf <N> unf <N> resets <N> ppm <N>; input level …`（每秒一行，分号后是输入音频驱动的电平报告，没有报告时写 `no report from the input audio driver`）。取舍与时机见[接收控制器的设计](../controller/design.md#计数、事件环与调试开关)。

## 开关

开关在启动设备时从注册表读，取值与生效时机的完整表见[采集驱动](../README.md#开关)（`docs/hdmi-rx/capture/README.md`）。三个开关都是 `REG_DWORD`，位于 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588hdmirx\Parameters`：`HdmiRxEnable` 缺省 1（启动设备时建信号线程，线程上电、写 EDID 后运行状态机；写 0 只用来关掉 HDMI 输入），`EdidProfile` 缺省 0（首选 1920×1080 60 Hz），`ConvBands` 缺省 2（格式转换的条带数，见下表）。

| 开关 | 取值 | 缺省 | 生效 | 无效时 |
|---|---|---|---|---|
| `ConvBands` | 1～4：格式转换的条带数；实际条带数 = min(取值, 能效等级最高一组核的个数)，至少 1（[设计](design.md#处理线程与处理器)的"处理线程与处理器"） | 2（不设时不写原因行） | 下一次启动设备时（开发板上可用重启开发板代替重启采集设备，见[采集驱动 › 禁用设备](../README.md#禁用设备)） | 类型不是 `REG_DWORD` 或取值不在 1～4 时按 2，写 W 级 `switches: ConvBands = <读到的值>, want 1..4, use 2`（类型不对时为 `switches: ConvBands is not a REG_DWORD (type <T>, <N> bytes), use 2`） |

- 读取由 `hdmirx/hrx_driver.c` 的 `HrxReadSwitches` 做：内核侧用 `IoOpenDriverRegistryKey`（`DriverRegKeyParameters`）打开服务键的 `Parameters` 子键，值是 `REG_DWORD` 才算数。`HdmiRxEnable` 在参数键或值不存在、类型不是 `REG_DWORD` 时按 1，取值不在 0、1 时也按 1 并写一行日志（开关名、读到的值与改用的值）；`EdidProfile` 同样情形按 0。读完写一行 I 级 `switches: HdmiRxEnable = <值>[ (default)], EdidProfile = <值>, ConvBands = <值>`（`HdmiRxEnable` 没设时加 ` (default)`，`ConvBands` 不设时行尾加 ` (not set)`）。`hrxdiag state` 的 switches 一行显示 `HdmiRxEnable` 与 `EdidProfile` 读到的取值（`ConvBands` 不在 `STATE` 出参里，看上面这一行日志与 `pin: conversion bands` 一行）；参数键打不开时显示 not read。
- `HdmiRxEnable` 为 1 时：启动设备只建信号线程，线程先上电、写 EDID（档位取 `EdidProfile`）再运行状态机；停止设备、移除与进入 D3 时走收尾序列：停信号线程 → 撤销 HPD → 下电。回到 D0 同启动设备。上电或写 EDID 失败时线程写原因、回到 `OFF`、不运行状态机，设备仍然启动，就绪结论写明失败。
- `HdmiRxEnable` 为 1 时，下列诊断属性一律拒绝：出参的结果为 `STATUS_DEVICE_BUSY`，属性请求本身成功，原因写一行（同一原因只写第一次）。

| 属性 | 拒绝的原因 |
|---|---|
| `POWER` | 上电与下电由驱动自己做 |
| `PROBE` | 探测在控制器为 `OFF` 时会替它上电、读完再下电；开关为 1 时电源状态只由驱动管理，这条路径与该不变式冲突 |
| `EDID_WRITE` | 写 EDID 会改掉状态机正在用的存储 |
| `HPD` | 改 HPD 与状态机冲突 |
| `PHY` | PHY 配置由状态机做 |
| `DDC_RESET` | 复位接收控制器与状态机冲突 |

- `REPLUG` 是上表的例外：它本来就由信号线程执行（属性 17，GET 带 8 字节入参，出参 64 字节），开关为 1 时允许；开关为 0 时没有信号线程，驱动返回 `STATUS_DEVICE_NOT_READY`。诊断 handler 只登记参数并等完成/退出事件，不取单飞闸。
- 只读的属性仍然放行：`STATE`、`LOG`、`FIVEV`、`SIGNAL`、`DDC`（读接收控制器的一段要已上电）、`EDID`（读）、`AUDIO`、`READY`、`EVENTS`；`DEBUG` 不访问硬件，开关为 0 与 1 时都可用。`SIGNAL` 不访问硬件（开关为 1 时），直接给线程最近一次的读数与状态；`AUDIO` 任何时候都不访问硬件，给线程维护的音频状态。
