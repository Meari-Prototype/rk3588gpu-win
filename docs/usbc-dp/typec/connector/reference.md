# Type-C 连接器驱动的接口与诊断

本文件写连接器驱动对外的诊断接口、日志行与诊断工具。驱动的工作原理见 [design.md](design.md)，硬件连接见 [platform.md](platform.md)。

## 诊断设备接口

| 项 | 取值 |
|---|---|
| 设备接口类 GUID | `{5D0D4A3C-3F1E-4B2A-9C7D-6E1A2B3C4D5E}` |
| 设备节点 | `ACPI\RKCP3007`（测试 ACPI 表的 `\_SB.USBC`）。该节点已写进 `acpi/gpu0-ssdt.asl` 的 `Device (USBC)` |
| 传输方式 | `METHOD_BUFFERED`。I/O 管理器把请求缓冲换到系统空间，驱动只读写系统缓冲 |
| 打开权限 | 设备对象的安全描述符只允许 SYSTEM 与 Administrators。INF 写 `Security` 与 `DeviceCharacteristics` = `0x10001`、`0x0100`（`FILE_DEVICE_SECURE_OPEN`） |
| 创建时机 | `EvtDriverDeviceAdd`。设备移除时由框架撤销接口 |

工具用 `SetupDiGetClassDevsW`（`DIGCF_PRESENT | DIGCF_DEVICEINTERFACE`）枚举该接口类，用 `SetupDiGetDeviceInterfaceDetailW` 取设备路径，再用 `CreateFileW` 打开。

## 诊断请求

| 请求 | 码 | 出参 | 定义 |
|---|---|---|---|
| 取状态 | `USBC_IOCTL_GET_STATE` = `0x00222000` | `USBC_STATE`，604 字节 | `usbc/usbc_ioctl.h` |
| 取日志 | `USBC_IOCTL_GET_LOG` = `0x00222004` | `USBC_LOG_REPLY`，5520 字节 | 同上 |
| 取 FUSB302 快照 | `USBC_IOCTL_GET_FUSB` = `0x00222008` | `USBC_FUSB_SNAPSHOT`，172 字节 | 同上 |
| 取组合 PHY0 读数 | `USBC_IOCTL_GET_PHY` = `0x0022200C` | `USBC_PHY_SNAPSHOT`，172 字节 | 同上 |
| 取轨迹 | `USBC_IOCTL_GET_TRACE` = `0x00222010` | `USBC_TRACE_REPLY`，8208 字节 | 同上 |

五个码都由 `CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800、0x801、0x802、0x803 或 0x804, METHOD_BUFFERED, FILE_ANY_ACCESS)` 计算。输出缓冲小于上表大小时，请求以 `STATUS_BUFFER_TOO_SMALL` 失败，日志写出实际长度与需要长度。

- 取状态之前，驱动重试打开一次 FUSB302 所在的 I2C 目标。打开失败不影响本请求。
- 取 FUSB302 快照每次请求都重新读一遍寄存器。I2C 目标未打开时同样先重试打开；打开失败时快照为空，`ReadCount` 为 0。
- 取快照的三个中断寄存器读后清零，可能读到尚未处理的中断位；读到非零值时驱动把这三个值交给告警处理，与中断回调读到它们一样处理，告警不丢。快照本身的内容不改。
- 取组合 PHY0 的读数每次请求都重新读一遍。映射没建立时先试一次映射；没有读的块在 `SkippedMask` 里标出，原因与当时的读数写在日志里。全部只读，不写任何寄存器。
- 取日志、取轨迹不改动环的内容，也不清空环。
- 其余控制码以 `STATUS_INVALID_DEVICE_REQUEST` 失败，日志写出码、输入长度与输出长度。
- 读、写一类的其他请求同样以 `STATUS_INVALID_DEVICE_REQUEST` 失败，日志写出请求类型与次功能号。

### `USBC_STATE` 的字段

字段全为 32 位无符号整数，按表中的偏移排列。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 本结构的字节数，604 |
| 4 | `Version` | 布局版本，当前为 7 |
| 8 | `DriverVersion` | `0xMMmmrrbb`：主、次、修订、生成。四段取构建脚本每次写的 `usbc/usbcversion.h`，与包内 INF 的 `DriverVer` 相同，驱动日志的 `init:` 行也按这四段打印；不经过构建脚本的编译（主机单测）用 `usbc/usbc_ioctl.h` 的缺省值 `0x00010000` |
| 12 | `DeviceState` | 0 = 资源未分类（`PrepareHardware` 未完成），1 = 已启动 |
| 16 | `ResourcesOk` | 1 = 四项资源齐，0 = 缺项 |
| 20 | `Missing` | 缺项的位或：bit0 I2C、bit1 GPIO 中断、bit2 GPIO 输出连接、bit3 内存 |
| 24 | `Counts.I2c` | I2C 连接的个数 |
| 28 | `Counts.GpioInterrupt` | 中断资源的个数 |
| 32 | `Counts.GpioOutput` | GPIO 输出连接的个数 |
| 36 | `Counts.Memory` | 内存资源的个数 |
| 40 | `Counts.Other` | 其余描述符的个数 |
| 44 | `SpbOpen` | 1 = I2C 目标已打开 |
| 48 | `SpbOpenAttempts` | 打开 I2C 目标的次数，含重试。日志不写第几次尝试，次数只看这里 |
| 52 | `SpbOpenFailures` | 打开失败的次数 |
| 56 | `SpbLastStatus` | 最近一次打开失败的 `NTSTATUS`；从未失败为 0 |
| 60 | `DiagRequests` | 收到的诊断请求数，含失败的请求 |
| 64 | `LogLines` | 写过的日志行数，含被省略的重复行 |
| 68 | `LogRepeatSkipped` | 因同一原因被省略的行数 |
| 72 | `LogDropped` | 环满时被覆盖的行数 |
| 76 | `LogRingCount` | 环里现有的行数，最多 32 |
| 80 | `Reserved` | 两个 32 位值，当前为 0 |
| 88 | `FusbDeviceId` | 最近一次快照读到的 `DEVICE_ID`；未读到为 0 |
| 92 | `FusbDeviceIdOk` | 1 = `DEVICE_ID` 的高 4 位为 8；0 = 不是或未读到 |
| 96 | `FusbSnapshots` | 完成的快照次数，含个别寄存器失败的 |
| 100 | `FusbReadFailures` | 单个寄存器读失败的累计次数 |
| 104 | `FusbAlertsSwallowed` | 快照读到 `0x3E`、`0x3F`、`0x42` 里尚未处理的中断位、转交告警处理的次数 |
| 108 | `CcPolling` | 1 = 正在硬件轮询找对端 |
| 112 | `CcAttached` | 1 = 有对端 |
| 116 | `CcDirection` | 通信用的 CC：0 无、1 CC1、2 CC2 |
| 120 | `CcPeer` | 不再使用，恒为 0；对端的类型看 `TcpcCcStatus` |
| 124 | `CcOtherRa` | 不再使用，恒为 0 |
| 128 | `CcAttachCount` | 硬件轮询的结果复核通过、记"有对端"的次数 |
| 132 | `CcDetachCount` | 对端离开的次数 |
| 136 | `CcRecheckRuns` | 不再使用，恒为 0 |
| 140 | `CcPeerChanged` | 不再使用，恒为 0 |
| 144 | `CcInterrupts` | 中断回调的次数 |
| 148 | `CcUnhandled` | 中断回调里出现了"已打开、却没有处理"的位的次数：`INTERRUPTA` 的 bit1、bit5 与 `INTERRUPT` 的 bit2、bit3、bit4、bit6，先与当前屏蔽值的反码取交（1 表示屏蔽） |
| 152 | `CcFailures` | 读写 FUSB302 失败的次数 |
| 156 | `CcPollRestarts` | 轮询的结果复核不通过、重新开始轮询的次数 |
| 160 | `CcAudioAccessories` | 判出音频附件的次数 |
| 164 | `CcLastStatus` | 最近一次失败的 `NTSTATUS`；从未失败为 0 |
| 168 | `CcLastReg` | 最近一次失败的寄存器地址；从未失败为 0 |
| 172 | `CcLastTogSs` | 最近一次读到的 `STATUS1A.TOGSS` |
| 176 | `CcLastInterruptA` | 最近一次读到的 `0x3E`（读后清零），日志说有不处理的位时从这里看是哪几位 |
| 180 | `CcLastInterrupt` | 最近一次读到的 `0x42`（读后清零） |
| 184 | `CcLastStatus0` | 最近一次读到的 `0x40` |
| 188 | `PhyMapped` | 1 = PHY 本体与五个固定块都已映射 |
| 192 | `PhyProbes` | 组合 PHY0 的探测次数，含没有映射成功的 |
| 196 | `PhyMapFailures` | 映射失败的次数 |
| 200 | `PhySkippedPma` | 因时钟门关或 APB 复位中而没有读 PMA 的次数 |
| 204 | `PhySkippedVo0` | 因 `PD_VO0` 断电或门关而没有读 VO0 GRF 的次数 |
| 208 | `PhyReuseFirmware` | 判定为可沿用固件状态的次数 |
| 212 | `PhyMode` | 最近一次解出的模式：0 `none`、1 `usbdp2`、2 `dp4` |
| 216 | `PhyDirection` | 最近一次解出的方向：0 `normal`、1 `flip`、2 `unknown` |
| 220 | `PhyDpLanes` | 最近一次解出的 DP 通道数 |
| 224 | `PhyLcpllLocked` | 1 = LCPLL 锁定 |
| 228 | `PhyRopllLocked` | 1 = ROPLL 锁定 |
| 232 | `PhySuperSpeedPort` | 最近一次解出的 SuperSpeed 口：0 `closed`、1 `open`、2 `other` |
| 236 | `TcpcCreated` | 1 = 端口控制器对象已建立 |
| 240 | `TcpcStarted` | 1 = 已交给 UcmTcpciCx 运行 |
| 244 | `TcpcChipReady` | 1 = FUSB302 已复位并识别 |
| 248 | `TcpcRoleControl` | 系统最近一次写入的 `ROLE_CONTROL`：bit1:0 CC1、bit3:2 CC2（0 Ra、1 Rp、2 Rd、3 开路）、bit5:4 Rp 档、bit6 DRP |
| 252 | `TcpcTcpcControl` | 最近一次写入的 `TCPC_CONTROL`；bit0 是插头方向 |
| 256 | `TcpcPowerControl` | 最近一次写入的 `POWER_CONTROL`；bit0 是 VCONN |
| 260 | `TcpcMessageHeaderInfo` | 最近一次写入的 `MESSAGE_HEADER_INFO`：bit0 电源角色、bit2:1 PD 版本、bit3 数据角色 |
| 264 | `TcpcReceiveDetect` | 最近一次写入的 `RECEIVE_DETECT`；硬复位之后驱动把它清 0 |
| 268 | `TcpcConfigStandardOutput` | 最近一次写入的 `CONFIG_STANDARD_OUTPUT` |
| 272 | `TcpcCcStatus` | 最近一次得出的 `CC_STATUS`：bit1:0 CC1、bit3:2 CC2、bit4 本端出 Rd、bit5 正在找对端。本端出 Rp 时每根 CC 为 0 开路、1 Ra、2 Rd；出 Rd 时为 0 开路、1～3 对端 Rp 的三档 |
| 276 | `TcpcPresentRp` | 有对端时本端出 Rp（1，供电端）还是 Rd（0，受电端） |
| 280 | `TcpcVbusDetect` | 1 = VBUS 检测已打开 |
| 284 | `TcpcSourcingVbus` | 1 = 5V 开关已打开 |
| 288 | `TcpcSinkingVbus` | 1 = 系统通知本端在受电 |
| 292 | `TcpcVconn` | 1 = VCONN 已打开 |
| 296 | `TcpcRequests` | 收到的硬件请求数 |
| 300 | `TcpcRejected` | 拒绝或失败的硬件请求数 |
| 304 | `TcpcAlerts` | 上报的告警条数 |
| 308 | `TcpcRxMessages` | 收到的 PD 消息数，不含 GoodCRC |
| 312 | `TcpcTxSuccess` | 发送成功的次数 |
| 316 | `TcpcTxFailed` | 重发用尽的次数 |
| 320 | `TcpcTxDiscarded` | 因冲突被丢弃的次数 |
| 324 | `TcpcHardResetsReceived` | 收到硬复位的次数 |
| 328 | `TcpcHardResetsSent` | 发出硬复位的次数 |
| 332 | `TcpcVbusRefused` | 因 VBUS 上已有电压而拒绝开 5V 的次数 |
| 336 | `TcpcFaults` | VCONN 过流或过温的次数 |
| 340 | `TcpcLastIoctl` | 最近一个硬件请求的 IOCTL 号 |
| 344 | `TcpcLastInterruptB` | 最近一次读到的 `0x3F` |
| 348 | `TcpcLastStatus1` | 最近一次读到的 `0x41` |
| 352 | `GpioVbusOpen` | 1 = 5V 开关的 GPIO 连接已打开 |
| 356 | `GpioSbuOpen` | 1 = SBU 偏置的 GPIO 连接已打开 |
| 360 | `GpioFailures` | 打开或写 GPIO 失败的次数 |
| 364 | `GpioLastStatus` | 最近一次失败的 `NTSTATUS`；从未失败为 0 |
| 368 | `VbusOn` | 最近一次写进 5V 开关的值 |
| 372 | `Sbu1` | 最近一次写进 SBU1 偏置的值 |
| 376 | `Sbu2` | 最近一次写进 SBU2 偏置的值 |
| 380 | `PhyCurMode` | 驱动认定的组合 PHY 当前模式：0 `none`、1 `usbdp2`、2 `dp4` |
| 384 | `PhyCurFlip` | 当前方向：0 `normal`、1 `flip` |
| 388 | `PhyCurDpLanes` | 当前映射提供给 DP 的通道数 |
| 392 | `PhyReinits` | 重新初始化成功的次数 |
| 396 | `PhyReinitRetries` | 因 LCPLL 第一次没有锁定而重做的次数 |
| 400 | `PhyReinitFailures` | 重新初始化失败的次数 |
| 404 | `PhyU3Disabled` | 1 = USB3 OTG0 的 SuperSpeed 口被本驱动关闭 |
| 408 | `PhyCdrLocked` | 最近一次重新初始化后 USB 接收的 CDR 是否锁定；没有接 USB3 设备时为 0 |
| 412 | `PhyDpPowered` | 1 = DP 侧已上电 |
| 416 | `PhyDpRate` | 当前的 DP 速率档：0 RBR、1 HBR、2 HBR2、3 HBR3 |
| 420 | `PhyDpActiveLanes` | 当前使用的 DP 通道数 |
| 424 | `PhyHpdHigh` | 要写进 VO0 GRF 的 HPD 电平 |
| 428 | `PhyVoGrfPending` | 1 = VO0 GRF 不可写时记下、等下一次 DP 上电写入 |
| 432 | `PhyFailed` | 1 = 最近一次切换失败 |
| 436 | `PhyFailStep` | 失败的步号：0 无、1 没有映射、2 时钟门关、3 LCPLL 不锁定、4 ROPLL 不锁定、5 VO0 GRF 不可写、6 引脚分配不支持 |
| 440 | `PhyFailValue` | 失败时读到的寄存器值 |
| 444 | `AltAttached` | 1 = 有对端且方向已设 |
| 448 | `AltOrientation` | 0 无、1 正插、2 反插 |
| 452 | `AltDpEntered` | 1 = 已进入 DP 交替模式 |
| 456 | `AltDpConfigured` | 1 = DP 已配置且组合 PHY 已切到对应的模式 |
| 460 | `AltPinAssignment` | 引脚分配：0 无、3 C、4 D、5 E |
| 464 | `AltDpLanes` | DP 通道数：2 或 4 |
| 468 | `AltHpdHigh` | 当前 HPD 电平 |
| 472 | `AltHpdSeq` | HPD 电平变化的累计次数 |
| 476 | `AltIrqHpdSeq` | IRQ_HPD 的累计次数 |
| 480 | `AltDisplayOut` | 1 = 系统通知 DP 输出已打开 |
| 484 | `AltSubscribers` | 已登记的事件回调个数 |
| 488 | `AltEvents` | 发出的事件次数 |
| 492 | `TcpcTxSopSuccess` | SOP 的发送成功次数 |
| 496 | `TcpcTxSopFailed` | SOP 的发送失败次数（重发用尽） |
| 500 | `TcpcTxSopPrimeSuccess` | SOP' 的发送成功次数 |
| 504 | `TcpcTxSopPrimeFailed` | SOP' 的发送失败次数 |
| 508 | `TcpcTxSopDoublePrimeSuccess` | SOP'' 的发送成功次数 |
| 512 | `TcpcTxSopDoublePrimeFailed` | SOP'' 的发送失败次数 |
| 516 | `TcpcTxHardResetSuccess` | 硬复位发出并报完成的次数 |
| 520 | `TcpcTxHardResetFailed` | 硬复位重发用尽的次数 |
| 524 | `TcpcTxCableResetSuccess` | 线缆复位写进 FIFO 的次数（它没有应答，写完即算成功） |
| 528 | `TcpcTxCableResetFailed` | 线缆复位写不进 FIFO 的次数 |
| 532 | `TcpcTraceCount` | 轨迹环写过的项数 |
| 536 | `TcpcTraceDropped` | 轨迹环满时覆盖的项数 |
| 540 | `ConnectOutcome` | 最近一次接入的结论：1 = ready，2 = not ready，0 = 还没有结论。判定见 `usbc_calc.h` 的 `UsbcConnectOutcome` |
| 544 | `ConnectStep` | 不是 ready 时停在哪一步：0 没有、1 设方向、2 DP 配置、3 没有进入 DP 交替模式、4 结论之前拔出（`USBC_CONNECT_STEP_*`） |
| 548 | `ConnectCc` | 接入时通信用的 CC：0 无、1 CC1、2 CC2 |
| 552 | `ConnectOrientation` | `USBC_ORIENTATION_*`：0 没有、1 正插、2 反插 |
| 556 | `ConnectPresentRp` | 1 = 本端出 Rp（供电端），0 = 出 Rd（受电端） |
| 560 | `ConnectElapsedMs` | 从检测到对端到结论的毫秒数 |
| 564 | `ConnectVoltageMv` | PD 合约的电压，`ConnectPdValid` 为 0 时无意义 |
| 568 | `ConnectCurrentMa` | PD 合约的执行电流，`ConnectPdValid` 为 0 时无意义 |
| 572 | `ConnectPdValid` | 1 = 旁听到源能力与请求，合约的电压与电流已解出 |
| 576 | `ConnectDpEntered` | 1 = 进入了 DP 交替模式 |
| 580 | `ConnectPinAssignment` | `USBC_PIN_ASSIGNMENT_*` |
| 584 | `ConnectLanes` | DP 通道数 |
| 588 | `ConnectPhyFailStep` | 设方向失败时组合 PHY 停在哪一步（`USBC_PHY_STEP_*`） |
| 592 | `ConnectPhyFailValue` | 设方向失败时读到的寄存器值 |
| 596 | `ConnectTimeMs` | 结论的时刻，距驱动加载的毫秒数 |
| 600 | `ConnectCount` | 写出过的结论条数 |

- `Connect*` 一组是最近一次接入的结论，与日志里的 `connector 1: ready in …` 或 `connector 1: not ready: …` 同一组字段。正在跟踪的接入还没有结论，读回的是上一次的。
- PD 合约由驱动旁听同一组 PD 消息解出：本端作为供电端时看自己发出的 `Source_Capabilities` 与对端回来的 `Request`，作为受电端时方向相反。只有固定电压档给出单一电压，其余档按 `pd none` 报。`ConnectPdValid` 只表示解出了数值，不表示系统已经用上这个合约。

- `TcpcTxSuccess`、`TcpcTxFailed`、`TcpcTxDiscarded` 仍是全部起始序列的总数；偏移 492～528 是按起始序列分开的计数。两种调试序列与 BIST 载波模式不发，不计数。

- `CcAttached`、`CcDirection` 是"现在"的状态：对端离开后清为 0，历史看两个计数与日志。
- `CcLastTogSs`、`CcLastInterruptA`、`CcLastInterrupt`、`CcLastStatus0` 是最近一次读到的原值。日志行不写这些数：每行文本不同，日志环的去重就命不中。

### `USBC_LOG_REPLY` 的字段

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 本结构的字节数，5520 |
| 4 | `Count` | `Lines` 里的行数，最老的一行在前 |
| 8 | `Dropped` | 环满时丢弃的行数 |
| 12 | `Reserved` | 0 |
| 16 | `Lines[32]` | 每行 172 字节：`Seq`（4）、`Ms`（4）、`Repeat`（4）、`Text[160]` |

`Text` 是英文、以 0 结尾的字符串。`Repeat` 是这一行之后被省略的重复行数。

### `USBC_TRACE_REPLY` 的字段

轨迹环 256 项，不去重，回绕覆盖最旧的一项；读出的最老一项在前。它与日志环分开：日志环按整行文本去重、只有 32 行，适合写"同一原因只写一次"的结论；轨迹环每次请求的数据都不同，适合核对时序（例如 UcmTcpciCx 先发退出交替模式还是先关 5V）。写入时持日志锁，读时同锁拷贝一份。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 本结构的字节数，8208 |
| 4 | `Version` | 布局版本，当前为 1 |
| 8 | `Count` | `Entries` 里的项数，最老的一项在前 |
| 12 | `Dropped` | 回绕时被覆盖的项数 |
| 16 | `Entries[256]` | 每项 32 字节：`Seq`（4）、`Ms`（4）、`Kind`（4）、`A`（4）、`B`（4）、`C`（4）、`D`（4）、`Reserved`（4） |

`Seq` 从 1 起递增；`Ms` 是距驱动加载的毫秒数。`Kind` 与 `A`～`D` 的内容：

| `Kind` | 事件 | `A` | `B` | `C` | `D` |
|---|---|---|---|---|---|
| 1 | 收到的硬件请求 | IOCTL 号 | 请求里的控制类型、命令值或发送类型 | 该请求的主要取值（`ROLE_CONTROL`、`POWER_CONTROL` 等原值） | 完成的 `NTSTATUS` |
| 2 | 上报的告警 | 告警类型的枚举值 | 告警附带的寄存器值（`CC_STATUS`、`POWER_STATUS`、`FAULT_STATUS` 之一） | 接收的帧类型，没有为 0 | 接收的消息头，没有为 0 |
| 3 | 发送 | 起始序列类别（0 SOP、1 SOP'、2 SOP''、3 硬复位、4 线缆复位） | 消息头，低字节在 bit7:0 | 重发次数 | 消息字节数 |
| 4 | 发送结果 | 结果：1 成功、2 失败、3 丢弃 | 该次发送的起始序列类别，取值同上一行的 `A` | 消息头 | 重发次数 |
| 5 | 接收 | 帧类型 | 消息头 | `RECEIVE_BYTE_COUNT` | 0 |
| 6 | 本驱动改动的 CC 状态 | 改动前的 `CC_STATUS` | 改动后的 `CC_STATUS` | bit0 有对端、bit1 本端出 Rp、bit3:2 通信用的 CC | 0 |
| 7 | 开关 | 对象：1 5V、2 VCONN、3 VBUS 检测、4 受电 | 改动前的值 | 改动后的值 | 0 |
| 8 | 交替模式的通知 | 通知：1 进入、2 退出、3 配置、4 HPD、5 输出开关 | 第一取值（SVID、模式、引脚分配、HPD 电平或输出开关） | 第二取值（引脚分配或通道数） | 0 |

- 诊断请求、告警、发送与接收的结果都由驱动在发生时写入，不依赖日志环去重。
- 环满时覆盖最老的一项；`Dropped` 与日志环的计数分开。

### `USBC_FUSB_SNAPSHOT` 的字段

快照读 FUSB302 的 22 个寄存器：`0x01`～`0x0F` 与 `0x3C`～`0x42`，按地址顺序排在 `Raw` 里。`0x43` 是收发共用的 FIFO 口，读它会取走数据，因此不读。快照全部只读，不写 FUSB302 的任何寄存器。寄存器与位的定义见 [FUSB302 Type-C 端口控制器](../../../external/fusb302/README.md#寄存器)。

- `0x3E`（`INTERRUPTA`）、`0x3F`（`INTERRUPTB`）、`0x42`（`INTERRUPT`）读后清零。这三个地址在 `ClearedMask` 里对应的位为 1：快照读到的是清零之前的值，芯片里的这些位随之消失，同样的值只能看到一次。
- 读失败的寄存器在 `ValidMask` 里没有位，`Raw` 里对应的字节为 0。因此判断一个原值是否可信只看 `ValidMask`，不能把 0 当成读到的值。
- 进入 D0 时先读一次快照，再初始化 FUSB302 并开始硬件轮询。顺序不能反：轮询发现对端后芯片停轮询并置 `TOGDONE`，快照把这几个位读掉以后，中断回调就看不到这一次插入。`USBC_STATE` 里的 `FusbDeviceId`、`FusbDeviceIdOk`、`FusbSnapshots`、`FusbReadFailures` 取自这一次或最近一次取快照。
- 运行中取快照可能丢掉一次告警：`0x3E`、`0x3F`、`0x42` 读后清零，快照正好在中断置位与中断回调读取之间运行一次，就把那一批位读掉了，回调随后读到的都是 0。三个寄存器里有非零值时，驱动写一行 `W fusb: snapshot consumed pending interrupt bits` 并把次数记进 `USBC_STATE.FusbAlertsSwallowed`。
- 丢掉告警之后由取快照的请求补一次，检测不会停在错的取值上：已经接上时按快照里的 `STATUS0` 复核，`COMP` 为 1 就记一次"拔出"；轮询期间重写 `TOGGLE`，让芯片重新检测（日志 `I cc: polling restarted after a snapshot consumed interrupt bits`）。快照本身的内容不改，补的这次动作也不写进快照。丢掉的只是那一次中断里的告警明细，相应的计数器少记一次。

本驱动写 `MEASURE`（`0x04`）的阈值时写 `MDAC` 的原值：Rd 判别写 38（`0x26`）、Ra 判别写 4（`0x04`）。三份参考实现都写原值：Linux 主线与瑞芯微的 `fusb302.c` 把阈值表里的 38、4、9、18、61 直接写进 `MEASURE`，UEFI 的 `Fusb302Dxe.c` 把 `FUSB302_MDAC_OPEN_RD`（38）与 `FUSB302_MDAC_RD_RA`（4）原样传入 `Fusb302Write` [参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1273][参考: ext-src/linux-mainline-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1289][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1274][参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/usb/typec/tcpm/fusb302.c:1290]（EDK2 源码未在本地检出，无法就地核实；可比对的本地依据是 Linux 主线 fusb302.c 写 `MEASURE` 的同一做法）[推断]。Linux 的 `fusb302_reg.h` 把 `MDAC` 标在 bit7:2、bit1 标 `MEAS_VBUS`，但那些写入不按这个位置排，按它左移两位写出的阈值在芯片上不成立：开发板实测写 `0x98` 读回 `0x18`，芯片不保存 bit7，留下的 `0x18` 是 `MDAC` 24（1050 mV），Ra 判别那一步的 `0x10` 是 `MDAC` 16（714 mV）。缺省电流的 Rp 经 Rd 约 408 mV，两次比较的 `COMP` 都是 0，Rd 因此被判成 Ra。改正后接上期间 `usbcdiag fusb` 的 `0x04` 读到 `0x26`（判据见 [testing.md](testing.md) 第 6 步）。

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 本结构的字节数，172 |
| 4 | `Version` | 布局版本，当前为 1 |
| 8 | `RegCount` | 请求读取的寄存器个数，22 |
| 12 | `ReadCount` | 读成功的个数 |
| 16 | `FailCount` | 读失败的个数 |
| 20 | `LastStatus` | 第一个读失败的寄存器的 `NTSTATUS`；全部成功为 0 |
| 24 | `LastReg` | 第一个读失败的寄存器地址；全部成功为 0 |
| 28 | `ValidMask` | bit i = `Raw[i]` 读到 |
| 32 | `ClearedMask` | bit i = 该寄存器读后清零 |
| 36 | `DecodedMask` | `USBC_FUSB_DECODE_*` 的位或，见下 |
| 40 | `Raw[22]` | 原值，按地址顺序：0～14 为 `0x01`～`0x0F`，15～21 为 `0x3C`～`0x42` |
| 62 | `Reserved` | 两个字节，当前为 0 |
| 64 | `Decoded` | 七个寄存器的解码，27 个 32 位字段，见下 |

`DecodedMask` 的位：bit0 `DEVICE_ID`、bit1 `SWITCHES0`、bit2 `SWITCHES1`、bit3 `CONTROL0`、bit4 `CONTROL2`、bit5 `STATUS0`、bit6 `STATUS1A`。为 0 的一组表示对应的寄存器没读到，该组的字段全是 0。

`Decoded` 里的字段按顺序排列，顺序与 `usbc/usbc_ioctl.h` 的 `USBC_FUSB_DECODED` 相同：

| 偏移 | 字段 | 来源与含义 |
|---|---|---|
| 64 | `Id` | `0x01` 的原值 |
| 68 | `Version` | `0x01` 的 bit7:4 |
| 72 | `IdOk` | 1 = `Version` 为 8（本板开发板实测 `0x81`） |
| 76 | `Cc1Pu` | `0x02` bit6 `CC1_PU_EN`，本端在 CC1 上出 Rp |
| 80 | `Cc2Pu` | `0x02` bit7 `CC2_PU_EN` |
| 84 | `VconnCc1` | `0x02` bit4 `VCONN_CC1` |
| 88 | `VconnCc2` | `0x02` bit5 `VCONN_CC2` |
| 92 | `MeasCc1` | `0x02` bit2 `MEAS_CC1`，比较器接 CC1 |
| 96 | `MeasCc2` | `0x02` bit3 `MEAS_CC2` |
| 100 | `Cc1Pd` | `0x02` bit0 `CC1_PD_EN`，本端在 CC1 上出 Rd |
| 104 | `Cc2Pd` | `0x02` bit1 `CC2_PD_EN` |
| 108 | `PowerRole` | `0x03` bit7 `POWERROLE` |
| 112 | `SpecRev` | `0x03` bit6:5 `SPECREV` |
| 116 | `DataRole` | `0x03` bit4 `DATAROLE` |
| 120 | `AutoGcrc` | `0x03` bit2 `AUTO_GCRC` |
| 124 | `TxCc1En` | `0x03` bit0 `TXCC1_EN`，BMC 发在 CC1 |
| 128 | `TxCc2En` | `0x03` bit1 `TXCC2_EN` |
| 132 | `HostCur` | `0x06` bit3:2 `HOST_CUR`：0 未定义、1 缺省 USB、2 1.5 A、3 3.0 A |
| 136 | `IntMask` | `0x06` bit5 `INT_MASK`，总中断屏蔽 |
| 140 | `TxFlush` | `0x06` bit6 `TX_FLUSH` |
| 144 | `TxStart` | `0x06` bit0 `TX_START` |
| 148 | `Mode` | `0x08` bit2:1 `MODE`：0 未定义、1 DRP、2 UFP、3 DFP |
| 152 | `Toggle` | `0x08` bit0 `TOGGLE`，硬件轮询 |
| 156 | `BcLevel` | `0x40` bit1:0 `BC_LVL`：0 开路、1 缺省 USB、2 1.5 A、3 3.0 A |
| 160 | `Comp` | `0x40` bit5 `COMP`，CC 电压高于 `MEASURE.MDAC` 的阈值 |
| 164 | `VbusOk` | `0x40` bit7 `VBUSOK` |
| 168 | `TogSs` | `0x3D` bit5:3 `TOGSS`：0 轮询中、1 与 2 在 CC1、CC2 上发现对端、5 与 6 作为受电端发现对端、7 音频附件、3 与 4 未定义 |

驱动只解这七个寄存器，其余的原值只在 `Raw` 里；数值与英文名称的对照在 `tools/usbcdiag.ps1` 的输出里。

### `USBC_PHY_SNAPSHOT` 的字段

组合 PHY0 的只读探测，读 17 个 32 位寄存器。寄存器、位与读前的前提见 [RK3588 USB 与 DP 组合 PHY](../../../external/rk3588-usbdp-phy/README.md)；读前核对的条件见 [USB 与 DP 组合 PHY](../usbdp-phy/design.md) 的 `DPA-TC-PHY-PROBE` 一节。下表下标 6～13 是 PMA 的寄存器，地址为 PHY 基址 `0xFED80000` 加 `0x8000` 再加偏移。全部只读，不写 PHY、GRF、CRU、PMU 的任何寄存器。

| 下标 | 地址 | 名称 |
|---|---|---|
| 0 | `0xFD7C0808` | `CRU_GATE_CON02`（bit8 为 `clk_usbdp_phy0_immortal`，1 = 门关） |
| 1 | `0xFD7C0920` | `CRU_GATE_CON72`（bit2 为 `pclk_usbdpphy0`，1 = 门关） |
| 2 | `0xFD7C0A08` | `CRU_SOFTRST_CON02`（bit8 `init`、bit9 `cmn`、bit10 `lane`、bit11 `pcs_apb`，1 = 复位中） |
| 3 | `0xFD7C0B20` | `CRU_SOFTRST_CON72`（bit2 `pma_apb`，1 = 复位中） |
| 4 | `0xFD7C08DC` | `CRU_GATE_CON55`（bit10 为 `pclk_vo0grf`，1 = 门关） |
| 5 | `0xFD8D8290` | `PMU1 +0x290`（bit17 为 `PD_VO0` 上电完成） |
| 6 | `0xFED88288` | PMA `CMN_LANE_MUX_AND_EN` |
| 7 | `0xFED8828C` | PMA `CMN_DP_LINK` |
| 8 | `0xFED882D0` | PMA `CMN_SSC_EN` |
| 9 | `0xFED88350` | PMA `CMN_ANA_LCPLL_DONE` |
| 10 | `0xFED88354` | PMA `CMN_ANA_ROPLL_DONE` |
| 11 | `0xFED8838C` | PMA `CMN_DP_RSTN` |
| 12 | `0xFED88B84` | PMA `TRSV_LN0_MON_RX_CDR_DONE` |
| 13 | `0xFED89B84` | PMA `TRSV_LN2_MON_RX_CDR_DONE` |
| 14 | `0xFD5C8004` | USBDPPHY GRF `+0x0004`（bit13 `low_pwrn`、bit14 `rx_lfps`） |
| 15 | `0xFD5AC01C` | USB GRF `+0x001C`（bit15:0 `usb3otg0_cfg`） |
| 16 | `0xFD5A6000` | VO0 GRF `+0x0000`（DP 通道选择、AUX 极性、HPD 模拟位） |

| 偏移 | 字段 | 含义 |
|---|---|---|
| 0 | `Size` | 本结构的字节数，172 |
| 4 | `Version` | 布局版本，当前为 1 |
| 8 | `ReadCount` | 读到的寄存器个数 |
| 12 | `SkippedMask` | 没有读的块：bit0 没有映射、bit1 PMA 的时钟门关、bit2 PMA 的 APB 复位中、bit3 `PD_VO0` 断电、bit4 `pclk_vo0grf` 门关 |
| 16 | `ValidMask` | bit i = `Raw[i]` 读到。为 0 的项读出的是 0，不代表寄存器为 0 |
| 20 | `Mapped` | 1 = PHY 本体与五个固定块都已映射 |
| 24 | `Raw[17]` | 按上表的顺序 |
| 92 | `DecodedMask` | bit0 PMA（模式、方向、通道与两个 PLL）、bit1 两个 GRF、bit2 VO0 GRF |
| 96 | `Decoded` | 19 个 32 位字段，见下 |

`Decoded` 的字段按顺序排列：

| 偏移 | 字段 | 来源与含义 |
|---|---|---|
| 96 | `Mode` | 由 `0x0288` 的 bit7:4 推出：0 `none`、1 `usbdp2`、2 `dp4` |
| 100 | `Direction` | 0 `normal`（PHY 通道 0、1 为 USB）、1 `flip`、2 `unknown`（没读 PMA 或用途位不构成一对） |
| 104 | `DpLanes` | 用途位为 DP 的 PHY 通道个数 |
| 108 | `LaneMux` | `0x0288` 的 bit7:4，一位一个 PHY 通道 |
| 112 | `DpTxEnable` | `0x0288` 的 bit3:0 |
| 116 | `DpRate` | `0x028C` 的 bit6:5：0 RBR、1 HBR、2 HBR2、3 HBR3 |
| 120 | `LaneSwap` | `0x028C` 的 bit2 |
| 124 | `LcpllLocked` | `0x0350` 的 bit7 |
| 128 | `RopllLocked` | `0x0354` 的 bit1 |
| 132 | `DpResetReleased` | `0x038C` 的 bit3 与 bit2 都为 1 |
| 136 | `CdrLane0` | `0x0B84` 的 bit0 |
| 140 | `CdrLane2` | `0x1B84` 的 bit0 |
| 144 | `LowPwrn` | `USBDPPHY GRF +0x0004` 的 bit13 |
| 148 | `RxLfps` | 同上的 bit14 |
| 152 | `SuperSpeedPort` | `USB GRF +0x001C` 的 bit15:0：0 `closed`（`0x1100`）、1 `open`（`0x0188`）、2 其他 |
| 156 | `VoLaneSelect` | VO0 GRF `+0x0000` 的 bit7:0：PHY 通道 k 占 `[2k+1:2k]`，值为该通道承载的 DP 通道号 |
| 160 | `VoAuxInverted` | 同上的 bit9:8：bit8 输出、bit9 输入，1 = 反相 |
| 164 | `VoHpd` | 同上的 bit11:10：bit10 选择、bit11 电平 |
| 168 | `ReuseFirmware` | 1 = 判定为可沿用固件状态。三个条件：模式为 `usbdp2`、方向为 `normal`、LCPLL 锁定。只记录，不执行任何动作 |

- 读某个块的前提不满足时，该块的寄存器一律不读：`Raw` 里为 0，`ValidMask` 里没有对应的位，`SkippedMask` 里标出原因，日志另写一行带当时的读数。这样做的原因是块在时钟关闭或复位中时读它的寄存器可能使总线停止响应。
- 映射失败时 `Mapped` 为 0、`SkippedMask` 的 bit0 置位，一个寄存器也不读，方向为 `unknown` 而不是 `normal`。`_CRS` 给的窗口短于 `0x9B88`（PMA 最后一个寄存器 `+0x9B84` 加 4 字节）时同样按映射失败处理。

## 日志行

日志环固定 32 行。同一原因的重复行只写第一次，之后只把该行的 `Repeat` 加 1；去重按格式化后的整行文本与环里每一行比较，两条相同的行中间夹了别的行也计到那一行。因此文本里不写每次都变的数（例如第几次尝试），这类次数只放在 `USBC_STATE` 的计数器里：文本每行都不同时，去重永远命不中，32 行以后早先的行被挤出环。环满时覆盖最老的一行。

`I tcpc: port controller stopped` 与 `I tcpc: chip stopped (d0 exit)` 两行在 D0 退出时另外追加到盘上的 `C:\rock5t\usbc\logs\usbc-kernel.log`，每行带距驱动加载的 `[秒.微秒]` 前缀，正文与环里的相同；系统关机（电源动作为 `PowerActionShutdown`、`PowerActionShutdownReset` 或 `PowerActionShutdownOff`）时不写，那时文件系统已关闭；设备停用、重启与移除同样以 `WdfPowerDeviceD3Final` 离开 D0，这时照写。文件只追加、不轮转。目录由驱动在第一次写时建；打开或写入失败时环里另有一行 `W log: stop line not written to C:\rock5t\usbc\logs\usbc-kernel.log (status <码>), the line stays in the memory ring`，同一状态只写第一次。日志环随设备对象重建，设备停用或重启之后再读 `usbcdiag log` 只有新实例的行，旧实例的这两行从文件读（判据见 [testing.md](testing.md) 第 7 步）。

| 行首 | 含义 | 字段 |
|---|---|---|
| `I init: rk3588usbc <版本> (device <指针>)` | 驱动加载并建设备对象 | 版本、设备对象指针 |
| `I init: diag interface <GUID>` | 诊断设备接口已建立 | 接口类 GUID |
| `W init: default queue create failed (status <码>), trying a dispatched queue` | 诊断请求的缺省队列建不起来（类扩展已占用缺省队列），改建普通队列并把设备控制请求分派给它 | `NTSTATUS` |
| `E init: diag queue not available (status <码>), diagnostics disabled` | 两种队列都建不起来，没有诊断接口；设备仍然启动 | `NTSTATUS` |
| `E init: dp interface create failed (status <码>)` | 建给 GPU 内核驱动的设备接口或登记接口表失败，设备启动失败 | `NTSTATUS` |
| `I init: dp interface <GUID>` | 给 GPU 内核驱动的设备接口已建立 | 接口类 GUID |
| `E init: diag interface create failed (status <码>)` | 建诊断接口失败，设备启动失败 | `NTSTATUS` |
| `E res: missing <类> (have <个数>, need <个数>)` | 缺一类资源，每个缺项一行 | 资源类名（`i2c`、`gpio-int`、`gpio-io`、`memory`）、已取到的个数、需要的个数 |
| `E res: classify failed (i2c=… int=… gpioio=… memory=… other=…, missing <位>)` | 资源分类未通过，`PrepareHardware` 失败 | 五类的个数、缺项的位或 |
| `I res: ok (i2c=… int=… gpioio=… memory=… other=…, i2c id <ID>)` | 资源分类通过 | 五类的个数、I2C 连接资源的 `ConnectionId` |
| `I spb: open ok (i2c id <ID>)` | I2C 目标已打开 | `ConnectionId` |
| `W spb: open failed (status <码>, i2c id <ID>)` | 打开 I2C 目标失败，设备仍然启动，之后在进入 D0 与诊断请求时重试；同一状态码只写一行，重试次数看 `SpbOpenFailures` | `NTSTATUS`、`ConnectionId` |
| `I spb: closed` | 设备释放硬件资源时关闭 I2C 目标 | — |
| `W spb: short transfer (reg <地址>, <实传> of <应传> bytes)` | I2C 请求按成功完成，传完的字节数却少于请求的字节数（控制器驱动在传输中途出错时可以这样完成请求）。这次读写按失败处理，状态码 `STATUS_INFO_LENGTH_MISMATCH`（`0xC0000004`），随后另有一行 `W tcpc: reg <地址> read failed` 或 `write failed`。字节数含 1 字节寄存器地址 | 寄存器地址、实传与应传的字节数 |
| `W fusb: snapshot skipped (spb not open, status <码>)` | 取快照时 I2C 目标没打开、重试也失败，一个寄存器也没读 | `NTSTATUS` |
| `W fusb: read reg <地址> failed (status <码>)` | 一个寄存器读失败。一份快照里每个不同的地址与状态码组合各写一行；跨快照的同一行由日志环去重计数，总失败次数看 `USBC_STATE.FusbReadFailures` | 寄存器地址、`NTSTATUS` |
| `W fusb: device id <值>, high nibble is not 8` | `DEVICE_ID` 的高 4 位不是 8，芯片型号与预期不符 | 读到的原值 |
| `I fusb: snapshot ok (<个数> regs read, device id <值>)` | 22 个寄存器全部读到，`DEVICE_ID` 的高 4 位为 8 | 寄存器个数、`DEVICE_ID` |
| `I fusb: snapshot read pending interrupt bits, handed to the alert handler` | 这次快照读到了非零的中断位（`0x3E`、`0x3F`、`0x42`），芯片里这些位随之清掉；驱动把读到的三个值交给告警处理，告警不丢。总次数看 `USBC_STATE.FusbAlertsSwallowed` | — |
| `I cc: interrupt created (gpio-int, passive)` | 中断对象已建立（`INT_N`，`PassiveHandling`）。在 `EvtDevicePrepareHardware` 里建，`WDF_INTERRUPT_CONFIG` 的 `InterruptRaw` 与 `InterruptTranslated` 取 `_CRS` 的中断描述符——在 `PrepareHardware` 里建中断时两者必须有效，为 `NULL` 时 `WdfInterruptCreate` 回 `STATUS_INVALID_DEVICE_STATE`（`0xC0000184`）[SDK: wdf/kmdf/1.15/wdfinterrupt.h:226-227][网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdfinterrupt/nf-wdfinterrupt-wdfinterruptcreate][参考: wdf/interruptobject.cpp:461-466] | — |
| `E cc: interrupt create failed (status <码>)` | 建中断对象失败，告警退到定时轮询（下一行），设备仍然启动 | `NTSTATUS` |
| `E cc: interrupt create skipped (no interrupt descriptor)` | 资源分类通过后中断描述符却不在，属内部错误，中断对象没有建 | — |
| `W cc: no interrupt object, alerts are polled from the fusb interrupt registers on a timer (<毫秒> ms per read)` | 建中断对象失败，告警退到定时轮询：进入 D0 后由定时器定时读三个中断寄存器，走与中断回调同一个告警处理 | 间隔（200 ms） |
| `I cc: timer polling started (<毫秒> ms per read of the fusb interrupt registers)` | 进入 D0，定时轮询的定时器已装上。中断对象可用时不出现这一行 | 间隔（200 ms） |
| `I cc: timer polling stopped (d0 exit)` | 离开 D0，定时轮询停止 | — |
| `I cc: attach (<角色>, <方向>)` | 硬件轮询的结果复核通过，记"有对端"。角色为 `source`（本端出 Rp）或 `sink`（本端出 Rd），方向为 `cc1` 或 `cc2`。次数看 `CcAttachCount` | 角色、方向 |
| `I cc: peer gone (cc open)` | 有对端期间 CC 变为开路，已向系统报告。次数看 `CcDetachCount` | — |
| `W cc: audio accessory (ra on both cc), not supported, polling resumed` | 复核时两根 CC 都是 Ra：音频附件，本板没有模拟音频通路，重新开始轮询。次数看 `CcAudioAccessories` | — |
| `W cc: audio accessory (togss 7), not supported, polling resumed` | 硬件轮询直接判出音频附件，同上 | — |
| `W cc: unexpected togss with togdone, polling resumed (see CcLastTogSs)` | `TOGDONE` 置位时 `TOGSS` 为 0、3 或 4，不该出现，重新开始轮询。取值看 `CcLastTogSs` | — |
| `W cc: interrupt bits not handled (see CcLastInterruptA, CcLastInterrupt)` | 中断里出现了驱动不打开、也不处理的位（软复位相关的两位、`CRC_CHK`、`ALERT`、`WAKE`）。次数看 `CcUnhandled` | — |
| `W cc: the fusb interrupt registers could not be read and INT_N stays low (i2c target closed or a transfer failed); reporting the device failed so that the framework restarts it (WdfDeviceSetFailed, WdfDeviceFailedAttemptRestart)` | 三个中断寄存器读不出来（I2C 目标没打开，或一次传输失败），驱动报设备失败：框架拆除设备并请父总线重新枚举，重新枚举之后 I2C 目标与中断对象一并重建。只在第一次读失败时排工作项，之后等框架拆除。读失败的原因另有一条在前的 `W tcpc: reg <地址> read failed`。日志环在设备上下文里，设备重启后随设备对象重建，这一行读不到 | — |
| `I phy: mapped (phy <地址> len <长度>, cru pmu1 usbdpphy-grf usb-grf vo0-grf)` | 组合 PHY0 的六个块都已映射 | 窗口的物理地址与长度 |
| `W phy: map failed (block <块名> at <地址>)` | 一个块映射失败，块名为 `phy`、`cru`、`pmu1`、`usbdpphy-grf`、`usb-grf` 或 `vo0-grf` | 块名、物理地址 |
| `W phy: window too short (len <长度>, need <长度>)` | `_CRS` 给的 PHY 窗口短于 `0xA0DC`（PMA 在 `+0x8000`，寄存器区长 `0x20DC`），按映射失败处理：不映射，一个寄存器也不访问。次数看 `USBC_STATE.PhyMapFailures` | 窗口长度、需要的长度 |
| `W phy: probe skipped (no memory resource)` | `_CRS` 里没有内存资源，没有可映射的 PHY 窗口 | — |
| `W phy: map refused (device state <状态>, hardware released)` | 设备不在已启动状态（已释放硬件资源，或资源分类失败）时有映射请求，多为 GPU 内核驱动经接口表的调用；请求以 `STATUS_DEVICE_NOT_READY` 失败，不重新映射 | `DeviceState`（0 为已停止） |
| `W phy: access refused (mapping removed, device state <状态>)` | PHY 操作取到 `PhyLock` 时映射已被释放硬件资源的路径撤掉；这次操作以 `STATUS_DEVICE_NOT_READY` 失败，一个寄存器也不访问 | `DeviceState` |
| `W phy: probe skipped (blocks not mapped)` | 有块没有映射成功，本次探测一个寄存器也不读。次数看 `USBC_STATE.PhyMapFailures` | — |
| `W phy: pma not read (clock gate closed, gate_con02 <值> gate_con72 <值>)` | `GATE_CON02` bit8 或 `GATE_CON72` bit2 为 1，不读 PMA | 两个门控寄存器的原值 |
| `W phy: pma not read (apb reset asserted, softrst_con02 <值> softrst_con72 <值>)` | `pcs_apb` 或 `pma_apb` 还在复位，不读 PMA | 两个软复位寄存器的原值 |
| `W phy: vo0 grf not read (pd_vo0 off, pmu1 status <值>)` | `PMU1 +0x290` 的 bit17 为 0，不读 VO0 GRF | 该寄存器的原值 |
| `W phy: vo0 grf not read (pclk_vo0grf gate closed, gate_con55 <值>)` | `GATE_CON55` bit10 为 1，不读 VO0 GRF | 该寄存器的原值 |
| `I phy: probe (mode <模式>, <方向>, <个数> dp lanes, lcpll <状态>, ropll <状态>, superspeed <状态>)` | 一次探测的解码结果 | 模式、方向、DP 通道数、两个 PLL、SuperSpeed 口；原值与其余字段看 `usbcdiag.ps1 phy` 与 `USBC_STATE` |
| `I phy: firmware state reused (usbdp2, normal, lcpll locked)` | 探测判定为可沿用固件状态。次数看 `USBC_STATE.PhyReuseFirmware` | — |
| `W phy: firmware state not reused (mode <模式>, <方向>, lcpll <状态>)` | 探测判定为不是固件的状态，三个依据是模式、方向与 LCPLL。进入 D0 时另按读数接管：模式为 `usbdp2`、方向明确、LCPLL 锁定即沿用（含本驱动上一次设的反插），否则第一次设方向时重新初始化 | 模式、方向、LCPLL |
| `I phy: reinit ok (<模式>, <方向>)` | 一次重新初始化成功。次数看 `USBC_STATE.PhyReinits` | 模式、方向 |
| `E phy: reinit failed (target <模式> <方向>, lcpll not locked twice, lcpll_done <值>)` | 重新初始化两次 LCPLL 都没有锁定：五个复位留在置位状态，SuperSpeed 口保持关闭，USB2 不受影响 | 目标模式与方向、`CMN_ANA_LCPLL_DONE` 的读数 |
| `E phy: reinit skipped (clock gate closed, gate_con02 <值> gate_con72 <值>)` | PHY 的时钟门关着，不能访问 PMA，没有重新初始化 | 两个门控寄存器的原值 |
| `E phy: reinit rejected (mode <值>, flip <值>)` | 目标模式或方向不是已知取值，属内部错误 | 模式、方向 |
| `W phy: back to usbdp2 after the switch to dp4 failed, usb3 stays available` | 切到 DP 4 通道失败后按同一方向回到 USB3 加 DP 2 通道成功 | — |
| `E phy: dp power-on rejected (phy not initialized)` | DP 上电时组合 PHY 还没有初始化 | — |
| `E phy: dp power-on rejected (clock gate closed, gate_con02 <值> gate_con72 <值>)` | DP 上电时 PHY 的时钟门关着 | 两个门控寄存器的原值 |
| `E phy: dp power-on rejected (vo0 grf not writable, pmu1 status <值> gate_con55 <值>)` | DP 上电时 `PD_VO0` 没有上电或 `pclk_vo0grf` 的门关着：这两项由 GPU 内核驱动在调用之前打开 | 两个寄存器的原值 |
| `E phy: dp set-rate rejected (dp side not powered)` | 设速率之前没有 DP 上电 | — |
| `E phy: dp set-rate rejected (rate <值> Mbps, lanes <值>, dp lanes available <值>)` | 速率不是 1620、2700、5400、8100，或通道数不是 1、2、4，或通道数大于当前映射提供的 | 速率、通道数、可用通道数 |
| `E phy: dp set-rate failed (rate <值> Mbps, ropll not locked, ropll_done <值>)` | ROPLL 1 ms 内没有锁定 | 速率、`CMN_ANA_ROPLL_DONE` 的读数 |
| `E phy: dp set-voltages rejected (dp side not powered or no rate set)` | 设摆幅之前没有 DP 上电或没有设过速率 | — |
| `E phy: dp set-voltages rejected (lanes <值>, dp lanes available <值>)` | 通道数不合格 | 通道数、可用通道数 |
| `E phy: dp set-voltages rejected (lane <值> swing <值> pre-emphasis <值>)` | 某个通道的摆幅或预加重大于 3，或两者之和大于 3 | 通道号、摆幅、预加重 |
| `I tcpc: chip ready (device id <值>, cc open, interrupts masked)` | 进入 D0：FUSB302 已软复位、识别，CC 断开，中断全部屏蔽 | `DEVICE_ID` |
| `W tcpc: chip init skipped (spb not open)` | 进入 D0 时 I2C 目标没打开，一个寄存器也没写；打开失败的原因另有 `W spb:` 一行 | — |
| `E tcpc: device id <值>, high nibble is not 8, port controller not started` | `DEVICE_ID` 的高 4 位不是 8，端口控制器不交给系统；设备仍然启动 | 读到的原值 |
| `W tcpc: reg <地址> write failed (status <码>)`、`W tcpc: reg <地址> read failed (status <码>)` | 读写 FUSB302 失败。每个不同的地址与状态码组合各写一行，总次数看 `CcFailures` | 寄存器地址、`NTSTATUS` |
| `W tcpc: fifo write failed (status <码>)` | 往 FIFO 写 PD 的令牌序列失败 | `NTSTATUS` |
| `E tcpc: UcmTcpciDeviceInitialize failed (status <码>)`、`E tcpc: work item create failed (status <码>)` | 向 UcmTcpciCx 登记或建处理硬件请求的工作项失败，设备启动失败 | `NTSTATUS` |
| `W tcpc: port controller not started (fusb302 not ready)` | FUSB302 没有就绪，端口控制器没有交给系统 | — |
| `E tcpc: UcmTcpciPortControllerCreate failed (status <码>)`、`E tcpc: hardware request queue create failed (status <码>)`、`E tcpc: UcmTcpciPortControllerStart failed (status <码>)` | 建端口控制器对象、建硬件请求队列或启动失败 | `NTSTATUS` |
| `I tcpc: port controller started (drp, pd, 5 V source, vconn)` | 端口控制器已交给 UcmTcpciCx 运行 | — |
| `I tcpc: port controller stopped` | 离开 D0：UcmTcpciCx 已停下 | — |
| `I tcpc: chip stopped (d0 exit)` | 离开 D0：屏蔽全部中断、停轮询、软复位 | — |
| `E tcpc: request <IOCTL 号> rejected (fusb302 not ready)` | FUSB302 没有就绪时收到硬件请求 | IOCTL 号 |
| `E tcpc: request rejected (ioctl <IOCTL 号> not known)` | 不认识的硬件请求 | IOCTL 号 |
| `E tcpc: <请求名> input buffer too small (need <长度>)`、`E tcpc: <请求名> output buffer too small (need <长度>)` | 硬件请求的缓冲小于它的结构 | 请求名、需要的长度 |
| `E tcpc: set-control rejected (control type <值> not known)` | `SET_CONTROL` 的控制类型不是四种之一 | 控制类型 |
| `W tcpc: power-control bits <值> not supported (<位名列表>), ignored` | 系统置了本板没有的放电位：bit2 强制放电、bit3 泄放放电、bit4 断开时自动放电。只列置位的那几位，请求按成功完成。bit5（关闭电压报警）与 bit6（关闭电压监测）是缺省取值，不写警告 | 置位的位或值、位名 |
| `W tcpc: receive-detect bits <值> not supported (debug sop, cable reset), ignored` | 系统要求接收两种调试序列或线缆复位，本驱动不支持 | 这些位的取值 |
| `E tcpc: set-command rejected (command <值> source-vbus-high-voltage: the board sources 5 V only)` | 系统要求输出高电压，本板只有 5 V | 命令值 |
| `E tcpc: set-command rejected (command <值> not known)` | 不认识的命令 | 命令值 |
| `E tcpc: set-transmit-buffer rejected (byte count <值> does not match header <值>)` | `TRANSMIT_BYTE_COUNT` 与消息头里的数据对象个数不一致 | 字节数、消息头 |
| `E tcpc: set-transmit-buffer rejected (input shorter than the <长度> message bytes)` | 输入缓冲装不下消息头声明的长度 | 消息的字节数 |
| `E tcpc: set-transmit rejected (type <值> without a transmit buffer)` | 发送之前没有设过发送缓冲 | 消息类型 |
| `E tcpc: set-transmit rejected (type <值> not supported: debug sop or bist carrier)` | 两种调试序列与 BIST 载波模式不支持 | 消息类型 |
| `E tcpc: alternate-mode request <IOCTL 号> failed (status <码>)` | 交替模式的通知处理失败（缓冲不足或引脚分配不支持） | IOCTL 号、`NTSTATUS` |
| `W pd: rx fifo out of step (token <值>), flushed` | 接收 FIFO 里读到的不是一包的开头，已清空 FIFO | 令牌字节 |
| `W pd: rx fifo read failed (status <码>)` | 读接收 FIFO 失败 | `NTSTATUS` |
| `W pd: transmit failed (sop <名称>, message <类型>, header 0x<两字节>, retries <次数>)` | 一条发送重发用尽。起始序列的名称是 `sop`、`sop-prime`、`sop-double-prime`、`hard-reset`、`cable-reset` 之一；消息类型取消息头的 bit4:0；同一 (起始序列, 消息类型) 只写第一次，之后只计进该起始序列的失败计数 | 起始序列、消息类型、消息头、重发次数 |
| `W pd: more than <个数> messages in one pass, the rest stay in the fifo` | 一次处理取出的消息到了上限（11 包，即 80 字节的接收 FIFO 最多装的包数），余下的留在芯片的 FIFO 里给下一次中断。上限在读 FIFO 之前判，不会读出一包再丢掉 | 上限 |
| `W vconn: over-current or over-temperature reported by the fusb302` | FUSB302 报 VCONN 过流或过温，已向系统报告故障。次数看 `TcpcFaults` | — |
| `I gpio: <连接> open ok` | 一条 GPIO 输出连接已打开，连接为 `vbus-5v` 或 `sbu-bias` | 连接名 |
| `W gpio: <连接> open failed (status <码>)` | 打开 GPIO 输出连接失败（GPIO 控制器的驱动可能还没有启动），下一次进入 D0 与下一次写入时重试 | 连接名、`NTSTATUS` |
| `E gpio: <连接> write <值> failed (status <码>)` | 写 GPIO 失败。写的是 5V 开关时开 5V 的请求随之失败 | 连接名、位图、`NTSTATUS` |
| `I vbus: 5v switch on`、`I vbus: 5v switch off` | 5V 开关的状态变了 | — |
| `W vbus: 5v not switched on (vbusok is 1: the peer sources vbus or it has not discharged)` | 系统要求开 5V 时 VBUS 上已有电压，不开，请求失败。次数看 `TcpcVbusRefused`，当时的 `STATUS0` 看 `CcLastStatus0` | — |
| `I alt: orientation <方向> (phy <结果>)` | 插头方向已设：SBU 偏置已写，组合 PHY 已按方向切换。方向为 `normal` 或 `flip`，结果为 `ok` 或 `failed` | 方向、组合 PHY 的结果 |
| `I alt: detached` | 对端已拔出：SBU 偏置与 HPD 写低，DP 状态清掉 | — |
| `I alt: dp mode entered (mode <值>)`、`I alt: dp mode exited` | 进入或退出 DP 交替模式 | 模式的 VDO |
| `I alt: mode entered (svid <值> mode <值>), not handled`、`I alt: mode exited (svid <值> mode <值>), not handled` | 其他 SVID 的进入与退出，只记录 | SVID、模式 |
| `I alt: dp configured (pin assignment <字母>, <个数> lanes, phy <结果>)` | DP 已按某个引脚分配配置，组合 PHY 的切换结果为 `ok` 或 `failed` | 引脚分配、通道数、结果 |
| `E alt: dp configure rejected (pin assignment <值>, the board supports C, D and E as dfp_d)` | 引脚分配不是 C、D、E，请求失败 | 引脚分配的枚举值 |
| `I alt: hpd high`、`I alt: hpd low` | HPD 电平变了。次数看 `AltHpdSeq` | — |
| `I alt: hpd high repeated, counted as irq_hpd` | HPD 为高期间又收到一次"高"，按一次 IRQ_HPD 计。次数看 `AltIrqHpdSeq` | — |
| `I alt: display out on (pin assignment <值>)`、`I alt: display out off (pin assignment <值>)` | 系统通知 DP 输出开或关 | 引脚分配的枚举值 |
| `I connector 1: ready in <毫秒> ms (cc<1 或 2>, orientation <方向>, pd <电压> mV <电流> mA, dp pin assignment <字母>, <个数> lanes)` | 这一次接入的结论：DP 已配置，输出已打开。毫秒是从检测到对端起的用时；`pd none` 表示没有解出 PD 合约。同一组字段经 `usbcdiag state` 的 `connect:` 一行读回 | CC、方向、PD 合约、引脚分配、通道数、用时 |
| `W connector 1: not ready: <步骤> (cc<1 或 2>, orientation <方向>, pd <合约>, dp <状态>, <读数>, <毫秒> ms)` | 这一次接入的结论不是 ready。步骤为 `phy orientation failed`（另带 `step <步号>, value <寄存器值>`）、`dp configure failed`（另带引脚分配与通道数）、`dp alt mode not entered` 或 `detached before the conclusion`。只在输出打开、拔出或 2000 ms 期限到时写一行 | CC、方向、PD 合约、DP 状态、组合 PHY 的步号与读数、用时 |
| `I dpif: event callback registered`、`I dpif: event callback unregistered` | GPU 内核驱动登记或注销了事件回调 | — |
| `E dpif: register-event rejected (callback is null)`、`E dpif: register-event rejected (all <个数> subscriber slots in use)` | 登记事件回调被拒绝 | 订阅者上限 |
| `E dpif: <调用名> rejected (available <值>, dp configured <值>)` | DP 没有配置或驱动不在 D0 时调了组合 PHY 的 DP 侧函数 | 调用名、两个状态 |
| `E dpif: dp-phy-set-voltages rejected (null array)` | 设摆幅的数组指针为空 | — |
| `E ioctl: get-state output buffer too small (have <长度>, need <长度>)` | 取状态的输出缓冲不足 | 实际长度、需要长度 |
| `E ioctl: get-log output buffer too small (have <长度>, need <长度>)` | 取日志的输出缓冲不足 | 实际长度、需要长度 |
| `E ioctl: get-fusb output buffer too small (have <长度>, need <长度>)` | 取 FUSB302 快照的输出缓冲不足 | 实际长度、需要长度 |
| `E ioctl: unsupported code <码> (input <长度>, output <长度>)` | 控制码不在诊断请求之列 | 控制码、输入与输出缓冲长度 |
| `E io: unsupported request (type <类型>, minor <次功能号>)` | 收到读、写一类的其他请求 | 请求类型、次功能号 |
| `E log: line truncated` | 一行文本超过 160 字节被截断 | — |

## `tools/usbcdiag.ps1`

在开发板上以管理员运行。程序输出用英文。

```
pwsh -NoProfile -File C:\rock5t\usbc\usbcdiag.ps1 state
pwsh -NoProfile -File C:\rock5t\usbc\usbcdiag.ps1 log [-Tail <行数>]
pwsh -NoProfile -File C:\rock5t\usbc\usbcdiag.ps1 trace [-Tail <行数>]
pwsh -NoProfile -File C:\rock5t\usbc\usbcdiag.ps1 fusb
pwsh -NoProfile -File C:\rock5t\usbc\usbcdiag.ps1 phy
```

- `state`：打印设备路径、驱动版本、设备状态、资源分类结果、缺项、I2C 目标的状态与打开计数、`FUSB302` 的 `DEVICE_ID` 与快照计数、CC 的状态与计数、组合 PHY0 的探测结果、端口控制器、PD、GPIO、组合 PHY 的切换、交替模式的状态与计数、日志计数。判据见 [testing.md](testing.md)。
  - `cc:` 一行是现在的状态：是否在硬件轮询，有对端时给出本端的角色（`source`、`sink`）与通信用的 CC（`cc1`、`cc2`）。
  - `cc status:` 一行是最近一次得出的 `CC_STATUS`：原值、两根 CC 的状态（本端出 Rp 时为 `open`、`ra`、`rd`，出 Rd 时为 `open` 与对端 Rp 的三档）、本端出的是 Rp 还是 Rd、是否正在找对端。
  - `cc counters:` 一行是各项计数：中断回调、有对端、对端离开、重新开始轮询、音频附件、不处理的中断位、读写失败。
  - `cc last:` 一行是最近一次的中断与状态读数：`TOGSS` 与它的名称、`0x3E`、`0x42`、`0x40` 的原值，以及最近一次失败的寄存器地址与状态码。
  - `phy:` 一行是映射是否建立与各项计数：探测、映射失败、没有读 PMA、没有读 VO0 GRF、沿用固件状态。
  - `phy last:` 一行是最近一次探测解出的模式、方向、DP 通道数、两个 PLL 与 SuperSpeed 口。映射没建立、因此没有解出任何字段时，方向为 `unknown`、模式为 `none`；这时上一行的 `phy: mapped` 为 `no`。
  - `tcpc:`、`tcpc control:`、`tcpc power:`、`tcpc counters:` 四行是端口控制器：是否已交给 UcmTcpciCx 运行，系统最近写入的六个控制寄存器（`ROLE_CONTROL` 另解出两根 CC、Rp 档与 DRP 位），VBUS 检测、供电、受电与 VCONN 四个状态，请求、拒绝、告警、拒绝开 5V 与故障的计数。
  - `pd:` 一行是 PD 消息的计数：收到、发送成功、重发用尽、冲突丢弃、收到与发出的硬复位，以及最近一次读到的 `0x3F`、`0x41`。
  - `gpio:` 一行是两条 GPIO 输出连接是否打开、失败计数，以及最近写进 5V 开关与两个 SBU 偏置脚的值。
  - `phy now:`、`phy counters:`、`phy dp:`、`phy failure:` 四行是组合 PHY 的切换：驱动认定的当前模式、方向、DP 通道数、SuperSpeed 口与 CDR，重新初始化的计数，DP 侧的上电、速率档、通道数、HPD 电平与待写标志，最近一次失败的步号与读数。
  - `alt:`、`alt hpd:` 两行是交替模式：有无对端、方向、是否已进入与配置 DP、引脚分配、通道数、输出开关，HPD 电平与两个序号，事件订阅者个数与事件次数。
- `log`：按写入顺序打印日志行，每行写成 `#序号 <毫秒>ms[ (+重复数)]  文本`。缺省打印环里的全部行，`-Tail <行数>` 只打印最后若干行。
- `trace`：按写入顺序打印轨迹环的项，每行写成 `#序号 <毫秒>ms  <类别> <字段…>`，字段与 `USBC_TRACE_REPLY` 的 `A`～`D` 对应；类别名为 `request`、`alert`、`tx`、`tx-result`、`rx`、`cc`、`switch`、`alt`。缺省打印环里的全部项，`-Tail <行数>` 只打印最后若干项；回绕掉过项时另打印一行 `dropped: … item(s) overwritten in the ring`。
- `fusb`：打印设备路径、快照的版本与读到与失败的个数，22 个寄存器的原值按地址顺序各一行（读后清零的三个加注 `(read clears)`，没读到的写 `not read`），再打印七个寄存器的解码。有读失败时另打印第一个失败的寄存器与状态码。原值以 `0x` 开头，解码一行一个寄存器。
- `phy`：打印设备路径、快照的版本与读到的个数、映射是否建立，17 个寄存器的地址、名称与原值（没读到的写 `not read`），`skipped:` 一行列出没有读的块与原因，再打印解码：模式、方向、DP 通道数与用途位、速率、两个 PLL、DP 复位、两个 CDR、`low_pwrn` 与 `rx_lfps`、SuperSpeed 口、VO0 的三个字段、是否沿用固件状态。
- `help`：打印用法。

退出码：0 成功；1 设备未找到或请求失败；2 用法错误。设备未找到时输出 `device not found: ACPI\RKCP3007` 并退出码 1。
