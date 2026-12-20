// usbc.h：连接器驱动的设备上下文与内部函数声明。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 全部入口在 PASSIVE_LEVEL：PnP 与电源回调、诊断请求、硬件请求的工作项、中断回调（PassiveHandling）、退到轮询时
// 的定时回调，以及 GPU 内核驱动经接口表的调用。不跨 IRQL 使用，因此用 WDFWAITLOCK 而不是自旋锁。
// 锁与它保护的内容：
//   SpbLock    对 FUSB302 的 I2C 访问与 Tcpc 里的映射状态。
//   PhyLock    组合 PHY 的寄存器与 Phy 里的状态，含 DP 许可 Phy.DpAllowed。
//   StateLock  Alt 里的连接与 DP 状态。
//   EventLock  事件订阅者表；调回调期间持有，注销因此能等到回调返回。
//   AlertLock  Tcpc 里的 Started 与 Alerts；调 UcmTcpciPortControllerAlert 期间持有。几路上报（中断回调或定时轮询、
//              硬件请求的工作项、诊断请求）因此依次进行，停止端口控制器之后也不会再有上报。
//   Log.Lock   日志环与轨迹环（两个环分开记账，共用这一把锁）。
// 加锁顺序：持任一锁写日志或轨迹时可取 Log.Lock（先调用方的锁，后 Log.Lock）；反向不成立，
// 读日志与轨迹只取 Log.Lock。DP 授权的另一个例外是先 PhyLock、后 StateLock（只允许这个方向）：
// 收回与重新授予许可时，两把锁同时持有，DpAllowed 与 DpConfigured 因此不会出现一代错位。
// 接入的另一处例外是先 SpbLock、后 StateLock（只允许这个方向）：usbc/alert.c 的 UsbcConnectStart 与
// UsbcConnectPdMessage 在持 SpbLock 时取 StateLock，更新这一次接入的状态。
// 除上述两处嵌套外，其余各锁互不嵌套，只有 EventLock 之内可以调订阅者的回调。
// DP 配置完成时先按上述顺序收回旧授权、取得这一代号，组合 PHY 切换完成后在同一段 PhyLock → StateLock
// 临界区里置 DpConfigured 并放行 DP 许可；拔出、退出 DP 模式、换引脚分配与离开 D0 时也在同一段嵌套里
// 先收回许可、再清 DpConfigured。许可为 1 时同一代 DpConfigured 必为 1；接口表的 DP 操作只在 PhyLock 内
// 查许可，不取 StateLock。
#pragma once

#include <ntddk.h>
#include <wdf.h>
#include <UcmTcpciCx.h>

#include "usbc_ioctl.h"
#include "usbc_calc.h"
#include "phy_calc.h"
#include "tcpci_calc.h"
#include "usbc_dpif.h"

// 池标记，显示为 "UBSC"
#define USBC_POOL_TAG 'CSBU'

// 日志环：固定 32 行。同一原因的重复行只写第一次，之后把 Repeat 加 1（去重按格式化后的整行文本比较，见
// usbc_calc.h 的 UsbcLogAppend）。
typedef struct _USBC_LOG_RING {
  WDFWAITLOCK Lock;             // 保护环的全部字段
  uint32_t Events;              // 事件总数：写进环的行数加被省略的重复行数
  uint32_t RepeatSkipped;       // 被省略的重复行数
  LONGLONG StartTime;           // 驱动加载时的 KeQueryInterruptTime 值（100 ns）
  USBC_LOG_HEAD Head;           // 写位置与计数
  USBC_LOG_LINE Lines[USBC_LOG_RING_LINES];
} USBC_LOG_RING;

// 轨迹环：固定 256 项，不去重，回绕覆盖最旧的一项。持日志锁访问（写入与读出都与日志排在同一把锁上）。
typedef struct _USBC_TRACE_RING {
  USBC_TRACE_HEAD Head;
  USBC_TRACE_ENTRY Entries[USBC_TRACE_RING_ENTRIES];
} USBC_TRACE_RING;

// 组合 PHY0 用到的六个映射基址。Mem 是 _CRS 里的 PHY 本体（PMA 在 +0x8000）；其余五个各映射一页。
typedef struct _USBC_PHY_MAPPING {
  PVOID Mem;
  PVOID Cru;
  PVOID Pmu1;
  PVOID UsbdpGrf;
  PVOID UsbGrf;
  PVOID Vo0Grf;
} USBC_PHY_MAPPING;

// 组合 PHY0 的当前状态（持 PhyLock 访问）。
typedef struct _USBC_PHY_STATE {
  uint32_t Mode;            // USBC_PHY_MODE_*；None 表示未初始化或上一次初始化失败
  uint32_t Flip;            // USBC_PHY_FLIP_*
  USBC_PHY_LAYOUT Layout;   // Mode 不为 None 时有效
  uint32_t DpAllowed;       // 1 = DP 已配置，接口表可以操作 DP 侧（见 phy_calc.h 的 UsbcPhyDpCallAllowed）
  uint32_t DpPowered;       // 1 = DP 侧已上电
  uint32_t RateIndex;       // 最近一次设的速率档；没设过为 USBC_PHY_RATE_INVALID
  uint32_t ActiveLanes;     // 最近一次设的通道数
  uint32_t HpdHigh;         // 要写进 VO0 GRF 的 HPD 电平
  uint32_t VoGrfPending;    // 1 = VO0 GRF 不可写时记下的待写标志
  uint32_t U3Disabled;      // 1 = SuperSpeed 口被本驱动关闭
  uint32_t CdrLocked;       // 最近一次重新初始化后 USB 接收 CDR 是否锁定
  uint32_t Failed;          // 1 = 最近一次切换失败
  uint32_t FailStep;        // USBC_PHY_STEP_*
  uint32_t FailValue;       // 失败时读到的寄存器值
  uint32_t Reinits;
  uint32_t ReinitRetries;
  uint32_t ReinitFailures;
} USBC_PHY_STATE;

// 一条 GPIO 输出连接。
typedef struct _USBC_GPIO {
  WDFIOTARGET Target;
  LARGE_INTEGER ConnectionId;   // GpioIo 资源的 ConnectionId；0 表示资源里没有
  uint32_t Open;
} USBC_GPIO;

// 端口控制器接口的映射状态（持 SpbLock 访问；PortController、Queue、WorkItem 与 Request 例外，见 tcpci.c；
// Started 与 Alerts 持 AlertLock）。
typedef struct _USBC_TCPC {
  UCMTCPCIPORTCONTROLLER PortController;
  WDFQUEUE Queue;             // UcmTcpciCx 把硬件请求放进这个队列
  WDFWORKITEM WorkItem;       // 在 PASSIVE_LEVEL 处理硬件请求
  WDFREQUEST Request;         // 交给工作项的请求；同一时刻最多一个
  uint32_t Created;
  uint32_t Started;
  uint32_t ChipReady;         // 1 = FUSB302 已复位并识别
  // TCPCI 控制寄存器的缓存：FUSB302 没有这些寄存器，GET_CONTROL 返回这里的值。
  uint8_t TcpcControl;
  uint8_t RoleControl;
  uint8_t FaultControl;
  uint8_t PowerControl;
  uint8_t MessageHeaderInfo;
  uint8_t ReceiveDetect;
  uint8_t ConfigStandardOutput;
  uint8_t CcStatus;           // 最近一次算出的 CC_STATUS
  uint32_t Toggling;          // 1 = 硬件轮询中
  uint32_t ToggleMode;        // 轮询方式（CONTROL2.MODE 的取值）
  uint32_t Attached;          // 1 = 有对端
  uint32_t PresentRp;         // 有对端时本端出 Rp（1）还是 Rd（0）
  uint32_t ActiveCc;          // 通信用的 CC：USBC_CC_CC1、USBC_CC_CC2；没有为 USBC_CC_NONE
  uint32_t CcRecheckPending;  // 1 = 角色改变时 ACTIVITY 为 1，CC 沿用上一次的值，等活动停止后重测
  uint32_t CcRecheckBasePresentRd;  // 沿用的 CC 两位编码所属的 ConnectResult（1 = 本端出 Rd）
  uint32_t VbusDetect;
  uint32_t SourcingVbus;
  uint32_t SinkingVbus;
  uint32_t Vconn;
  uint32_t TxValid;           // 1 = TxMessage 里有待发送的消息
  uint32_t TxLength;          // 消息头加数据对象的字节数
  uint32_t TxPending;         // 1 = 已发出、还没有报过结果
  uint32_t TxSeq;             // 未决发送的起始序列类别（USBC_TCPC_TX_CLASS_*）
  uint32_t TxRetries;         // 未决发送的重发次数
  uint32_t TxHeader;          // 未决发送的消息头（低字节在前）；硬复位为 0
  uint8_t TxMessage[2 + USBC_TCPC_TX_DATA_MAX];
  // 计数与最近一次的读数。发送结果按起始序列分开计成功与失败（下标为 USBC_TCPC_TX_CLASS_*）。
  uint32_t TxSeqSuccess[USBC_TCPC_TX_CLASS_COUNT];
  uint32_t TxSeqFailed[USBC_TCPC_TX_CLASS_COUNT];
  uint32_t TxFailLogged[USBC_TCPC_TX_CLASS_COUNT];   // 每类一个位图：已写过失败日志的消息类型
  // 计数与最近一次的读数。
  uint32_t Requests;
  uint32_t Rejected;
  uint32_t Alerts;
  uint32_t RxMessages;
  uint32_t TxSuccess;
  uint32_t TxFailed;
  uint32_t TxDiscarded;
  uint32_t HardResetsReceived;
  uint32_t HardResetsSent;
  uint32_t VbusRefused;
  uint32_t Faults;
  uint32_t AttachCount;
  uint32_t DetachCount;
  uint32_t DetachCounted;     // 1 = 本次接上之后已计过断开；下一次接上时清 0（见 tcpci_calc.h 的 UsbcTcpcDetachActions）
  uint32_t HeldInterruptA;    // 开始轮询之前读清中断寄存器时留下、还没有处理的 INTERRUPTA 位（USBC_TCPC_HOLD_A_BITS）
  uint32_t HeldInterrupt;     // 同上，INTERRUPT 的位（USBC_TCPC_HOLD_BITS）
  uint32_t ToggleRestarts;
  uint32_t AudioAccessories;
  uint32_t Interrupts;
  uint32_t Unhandled;
  uint32_t Failures;          // 读写 FUSB302 失败的次数
  uint32_t LastFailReg;
  uint32_t LastFailStatus;
  uint32_t LastIoctl;
  uint32_t LastTogSs;
  uint32_t LastInterruptA;
  uint32_t LastInterruptB;
  uint32_t LastInterrupt;
  uint32_t LastStatus0;
  uint32_t LastStatus1;
} USBC_TCPC;

// 事件订阅者。
#define USBC_ALT_SUBSCRIBERS 2u
typedef struct _USBC_ALT_SUBSCRIBER {
  RK3588USBC_DP_EVENT_CALLBACK *Callback;   // NULL 表示空位
  PVOID Context;
} USBC_ALT_SUBSCRIBER;

// 连接与 DP 交替模式的状态（持 StateLock 访问；Subscribers 持 EventLock）。
typedef struct _USBC_ALT {
  uint32_t Available;       // 1 = 驱动在 D0
  uint32_t Attached;        // 1 = 有对端且方向已设
  uint32_t Orientation;     // USBC_ORIENTATION_*：记下的方向，设 PHY 之前写入
  uint32_t OrientationApplied;  // 1 = 组合 PHY 已按 Orientation 初始化成功；设方向失败时为 0，下一次调用重设
  uint32_t DpEntered;
  uint32_t DpConfigured;
  uint32_t PinAssignment;   // USBC_PIN_ASSIGNMENT_*
  uint32_t DpLanes;
  uint32_t DpConfigGeneration;  // 每次收回 DP 授权加 1；配置提交只接受自己收回后取得的这一代
  uint32_t HpdHigh;
  uint32_t HpdSeq;
  uint32_t IrqHpdSeq;
  uint32_t DisplayOut;
  uint32_t Events;
  USBC_ALT_SUBSCRIBER Subscribers[USBC_ALT_SUBSCRIBERS];
} USBC_ALT;

// 一次接入的结论（持 StateLock 访问）。alert.c 在检测到对端时开始跟踪；altmode.c 记方向与 PD 合约，在输出打开、
// 拔下或期限到时写结论。PD 消息在 SpbLock 之内进来，仍在这一段里取 StateLock（顺序 SpbLock → StateLock，
// 其余路径不反向取）。最近一次的结论供诊断读回，字段与 USBC_STATE 的 Connect* 相同。
typedef struct _USBC_CONNECT {
  uint32_t Tracking;          // 1 = 已接上，结论还没有写出
  uint32_t TimerArmed;        // 1 = 期限定时器已装上
  uint32_t StartMs;           // 检测到对端的时刻，距驱动加载的毫秒数
  uint32_t Cc;                // 接入时通信用的 CC：USBC_CC_*
  uint32_t PresentRp;         // 1 = 本端出 Rp
  uint32_t OrientationTried;  // 1 = 这一次接入里试过设方向
  uint32_t OrientationFailed; // 1 = 最近一次设方向失败
  uint32_t PhyFailStep;       // 方向设置失败时的步号：USBC_PHY_STEP_*
  uint32_t PhyFailValue;      // 方向设置失败时读到的寄存器值
  uint32_t PdSourceCount;     // 已旁听到的源能力个数
  uint32_t PdSourcePdo[USBC_PD_PDO_MAX];  // 源能力的原值
  uint32_t PdValid;           // 1 = 合约的电压与电流已解出
  uint32_t PdVoltageMv;
  uint32_t PdCurrentMa;
  // 最近一次结论：诊断读回同一组字段。
  uint32_t LastOutcome;       // USBC_CONNECT_*
  uint32_t LastStep;          // USBC_CONNECT_STEP_*
  uint32_t LastCc;            // USBC_CC_*
  uint32_t LastOrientation;   // USBC_ORIENTATION_*
  uint32_t LastPresentRp;
  uint32_t LastElapsedMs;
  uint32_t LastVoltageMv;
  uint32_t LastCurrentMa;
  uint32_t LastPdValid;
  uint32_t LastDpEntered;
  uint32_t LastPinAssignment;
  uint32_t LastLanes;
  uint32_t LastPhyFailStep;
  uint32_t LastPhyFailValue;
  uint32_t LastTimeMs;        // 结论的时刻，距驱动加载的毫秒数
  uint32_t LastCount;         // 写出过的结论条数
} USBC_CONNECT;

typedef struct _USBC_DEVICE {
  WDFDEVICE Device;
  WDFWAITLOCK SpbLock;
  WDFWAITLOCK PhyLock;
  WDFWAITLOCK StateLock;
  WDFWAITLOCK EventLock;
  WDFWAITLOCK AlertLock;
  WDFIOTARGET SpbTarget;         // FUSB302 所在的 I2C4，按 I2C 连接资源的 ResourceHub Id 打开
  LARGE_INTEGER I2cConnectionId;  // I2C 连接资源的 ConnectionId
  USBC_RES_COUNTS Counts;         // 资源分类结果
  uint32_t Missing;               // 缺项位或（USBC_MISSING_*）
  uint32_t ResourcesOk;           // 1 = 四项资源齐
  uint32_t DeviceState;           // USBC_DEVICE_STOPPED 或 USBC_DEVICE_STARTED
  uint32_t SpbOpen;               // 1 = I2C 目标已打开
  uint32_t SpbOpenAttempts;       // 打开次数（含重试）
  uint32_t SpbOpenFailures;       // 打开失败的次数
  uint32_t SpbLastStatus;         // 最近一次打开失败的 NTSTATUS
  uint32_t DiagRequests;          // 收到的诊断请求数
  uint32_t FusbDeviceId;          // 最近一次读到的 DEVICE_ID；未读到为 0
  uint32_t FusbDeviceIdOk;        // 1 = DEVICE_ID 的高 4 位为 8
  uint32_t FusbSnapshots;         // 完成的快照次数
  uint32_t FusbReadFailures;      // 快照里单个寄存器读失败的累计次数
  uint32_t FusbAlertsSwallowed;   // 快照读到尚未处理的中断位、转交告警处理的次数
  WDFINTERRUPT AlertInterrupt;    // FUSB302 的 INT_N（GPIO3_B4），PassiveHandling
  volatile LONG AlertRestartRequested;  // 1 = 中断回调读不出中断寄存器，已排工作项向框架报设备失败，之后不再排；ReleaseHardware 时清 0
  uint32_t AlertCreated;          // 1 = 中断对象已建立；ReleaseHardware 之后清 0（框架删掉它）
  PCM_PARTIAL_RESOURCE_DESCRIPTOR AlertInterruptRaw;         // _CRS 的原始中断描述符，只在 PrepareHardware 期间有效
  PCM_PARTIAL_RESOURCE_DESCRIPTOR AlertInterruptTranslated;  // 译过的中断描述符；建中断时两条都必须传，见 alert.c
  // 中断对象建不起来时的退路：定时读 FUSB302 的中断寄存器（读后清零），运行与中断回调同一个告警处理。
  WDFTIMER CcPollTimer;           // 一次性定时器，由定时回调读完自装；EvtDeviceAdd 里建，随设备对象销毁
  uint32_t CcFallbackPolling;     // 1 = 退到定时轮询；PrepareHardware 里按建中断的结果改写
  uint32_t CcPollTimerRun;        // 1 = 定时器应在 D0 期间反复自装；进入 D0 置 1、离开 D0 清 0
  uint32_t CcPollTicks;           // 定时轮询读中断寄存器的次数
  USBC_TCPC Tcpc;
  // 两条 GPIO 输出连接，按 _CRS 里的顺序：第一条是 5V 开关（一个引脚），第二条是 SBU 偏置（两个引脚，
  // 依次为 SBU1、SBU2）。
  USBC_GPIO GpioVbus;
  USBC_GPIO GpioSbu;
  uint32_t GpioFailures;
  uint32_t GpioLastStatus;
  uint32_t VbusOn;
  uint32_t Sbu1;
  uint32_t Sbu2;
  // 组合 PHY0。映射由 PrepareHardware 建立、ReleaseHardware 撤掉。
  USBC_PHY_MAPPING PhyMap;
  PHYSICAL_ADDRESS PhyPhysical;   // _CRS 里的 PHY 本体窗口（0xFED80000）
  ULONG PhyLength;                // 该窗口的字节数
  uint32_t PhyMapped;             // 1 = 全部块已映射
  uint32_t PhyProbes;             // 探测次数（含没有映射成功的）
  uint32_t PhyMapFailures;        // 映射失败的次数
  uint32_t PhySkippedPma;         // 因时钟门关或复位中而没有读 PMA 的次数
  uint32_t PhySkippedVo0;         // 因 PD_VO0 断电或门关而没有读 VO0 GRF 的次数
  uint32_t PhyReuseFirmware;      // 判定为可沿用固件状态的次数
  uint32_t PhyMode;               // 最近一次探测解出的模式（USBC_PHY_MODE_*）
  uint32_t PhyDirection;          // 最近一次探测解出的方向（USBC_PHY_FLIP_*）
  uint32_t PhyDpLanes;            // 最近一次探测解出的 DP 通道数
  uint32_t PhyLcpllLocked;        // 1 = LCPLL 锁定
  uint32_t PhyRopllLocked;        // 1 = ROPLL 锁定
  uint32_t PhySuperSpeedPort;     // 最近一次探测解出的 SuperSpeed 口（USBC_PHY_SS_*）
  USBC_PHY_STATE Phy;
  USBC_ALT Alt;
  USBC_CONNECT Connect;
  WDFTIMER ConnectTimer;          // 接入结论的期限定时器（altmode.c），随设备对象销毁
  uint32_t DpInterfaceCreated;    // 1 = 给 GPU 内核驱动的设备接口已建立
  uint32_t StopLogToFile;         // 1 = D0 退出时把停止行追加到盘上的日志文件（系统关机时不写）
  USBC_LOG_RING Log;
  USBC_TRACE_RING Trace;          // 持 Log.Lock
} USBC_DEVICE;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(USBC_DEVICE, UsbcDeviceGet)

// device.c
NTSTATUS UsbcSpbEnsureOpen (USBC_DEVICE *Ctx);

// fusb302.c
// 快照分两段：只读段持 SpbLock 读 22 个寄存器，解码与日志段在放锁之后（写日志要取日志锁）。两段之间要带的
// 失败组合：每个不同的地址与状态码一项，最多 22 项。
typedef struct _USBC_FUSB_READ_FAILS {
  uint8_t Reg[USBC_FUSB_REG_COUNT];       // 读失败的寄存器地址
  uint32_t Status[USBC_FUSB_REG_COUNT];   // 同一个地址的 NTSTATUS
  uint32_t Count;                         // 不同组合的个数
} USBC_FUSB_READ_FAILS;

NTSTATUS UsbcFusbReadRegisters (USBC_DEVICE *Ctx, uint8_t Reg, uint8_t *Data, uint32_t Length);
NTSTATUS UsbcFusbWriteRegister (USBC_DEVICE *Ctx, uint8_t Reg, uint8_t Value);
NTSTATUS UsbcFusbWriteFifo (USBC_DEVICE *Ctx, const uint8_t *Data, uint32_t Length);
// 清零整份快照并写好头部的三项（Size、Version、RegCount），不取锁、不碰硬件。入口要在打开 I2C 目标之前调：
// 打开失败时只读段走不到，快照仍要是一份可交给用户态的空快照。
void UsbcFusbSnapshotInit (USBC_FUSB_SNAPSHOT *Snapshot);
NTSTATUS UsbcFusbSnapshotReadLocked (USBC_DEVICE *Ctx, USBC_FUSB_SNAPSHOT *Snapshot,
                                     USBC_FUSB_READ_FAILS *Fails);
void UsbcFusbSnapshotReport (USBC_DEVICE *Ctx, USBC_FUSB_SNAPSHOT *Snapshot,
                             const USBC_FUSB_READ_FAILS *Fails);

// vbus.c
void UsbcGpioEnsureOpen (USBC_DEVICE *Ctx);
void UsbcGpioClose (USBC_DEVICE *Ctx);
NTSTATUS UsbcVbusSet (USBC_DEVICE *Ctx, uint32_t On);
NTSTATUS UsbcSbuSet (USBC_DEVICE *Ctx, uint32_t Sbu1, uint32_t Sbu2);

// alert.c
NTSTATUS UsbcAlertCreate (USBC_DEVICE *Ctx);
void UsbcAlertDispatch (USBC_DEVICE *Ctx, uint32_t InterruptA, uint32_t InterruptB, uint32_t Interrupt);
// 诊断请求用的入口：读一份 FUSB302 快照，并把快照读掉的中断位在同一段 SpbLock 里交给告警处理。
NTSTATUS UsbcAlertFusbSnapshot (USBC_DEVICE *Ctx, USBC_FUSB_SNAPSHOT *Snapshot);
void UsbcAlertSendCcStatus (USBC_DEVICE *Ctx);
void UsbcAlertSendPowerStatus (USBC_DEVICE *Ctx);
void UsbcAlertSendTransmitSuccess (USBC_DEVICE *Ctx);
NTSTATUS UsbcCcPollTimerCreate (WDFDEVICE Device, USBC_DEVICE *Ctx);
void UsbcCcPollStart (USBC_DEVICE *Ctx);
void UsbcCcPollStop (USBC_DEVICE *Ctx);

// tcpci.c
NTSTATUS UsbcTcpcDeviceInit (PWDFDEVICE_INIT DeviceInit);
NTSTATUS UsbcTcpcDeviceCreated (WDFDEVICE Device, USBC_DEVICE *Ctx);
NTSTATUS UsbcTcpcChipInit (USBC_DEVICE *Ctx);
NTSTATUS UsbcTcpcChipQuiesce (USBC_DEVICE *Ctx);
NTSTATUS UsbcTcpcStart (USBC_DEVICE *Ctx);
void UsbcTcpcStop (USBC_DEVICE *Ctx);
void UsbcTcpcDelete (USBC_DEVICE *Ctx);
NTSTATUS UsbcTcpcWrite (USBC_DEVICE *Ctx, uint8_t Reg, uint8_t Value);
NTSTATUS UsbcTcpcRead (USBC_DEVICE *Ctx, uint8_t Reg, uint8_t *Value);
NTSTATUS UsbcTcpcApplyMasks (USBC_DEVICE *Ctx);
NTSTATUS UsbcTcpcPdDeliveryOffLocked (USBC_DEVICE *Ctx, uint32_t ResetPd);
uint32_t UsbcTcpcDetachLocked (USBC_DEVICE *Ctx, uint8_t CcBefore, uint32_t WasAttached);
void UsbcTcpcTakeHeldInterrupts (USBC_DEVICE *Ctx, uint32_t *InterruptA, uint32_t *Interrupt);
NTSTATUS UsbcTcpcStartToggle (USBC_DEVICE *Ctx);
NTSTATUS UsbcTcpcStopToggle (USBC_DEVICE *Ctx);
NTSTATUS UsbcTcpcMeasureSource (USBC_DEVICE *Ctx, uint32_t Cc, uint32_t *State);
NTSTATUS UsbcTcpcMeasureSink (USBC_DEVICE *Ctx, uint32_t Cc, uint32_t *State);
NTSTATUS UsbcTcpcApplyAttached (USBC_DEVICE *Ctx);
NTSTATUS UsbcTcpcRefreshAttached (USBC_DEVICE *Ctx);

// phy_usbdp.c
NTSTATUS UsbcPhyMap (USBC_DEVICE *Ctx);
void UsbcPhyUnmap (USBC_DEVICE *Ctx);
NTSTATUS UsbcPhyProbe (USBC_DEVICE *Ctx, USBC_PHY_SNAPSHOT *Snapshot);
void UsbcPhyAdopt (USBC_DEVICE *Ctx, const USBC_PHY_SNAPSHOT *Snapshot);
NTSTATUS UsbcPhySetOrientation (USBC_DEVICE *Ctx, uint32_t Flip);
NTSTATUS UsbcPhySetMode (USBC_DEVICE *Ctx, uint32_t Mode);
NTSTATUS UsbcPhyLeaveDp (USBC_DEVICE *Ctx);
void UsbcPhySetHpd (USBC_DEVICE *Ctx, uint32_t HpdHigh);
NTSTATUS UsbcPhyDpPowerOn (USBC_DEVICE *Ctx);
NTSTATUS UsbcPhyDpPowerOff (USBC_DEVICE *Ctx);
NTSTATUS UsbcPhyDpSetRate (USBC_DEVICE *Ctx, uint32_t LinkRateMbps, uint32_t Lanes, uint32_t Ssc);
NTSTATUS UsbcPhyDpSetVoltages (USBC_DEVICE *Ctx, uint32_t Lanes, const UCHAR *Swing, const UCHAR *PreEmphasis);

// altmode.c
void UsbcAltStart (USBC_DEVICE *Ctx);
void UsbcAltStop (USBC_DEVICE *Ctx);
void UsbcAltSetOrientation (USBC_DEVICE *Ctx, uint32_t ActiveCc);
void UsbcAltDetach (USBC_DEVICE *Ctx);
void UsbcAltModeEntered (USBC_DEVICE *Ctx, uint32_t Svid, uint32_t Mode);
void UsbcAltModeExited (USBC_DEVICE *Ctx, uint32_t Svid, uint32_t Mode);
NTSTATUS UsbcAltDpConfigured (USBC_DEVICE *Ctx, uint32_t PinAssignment);
void UsbcAltHpd (USBC_DEVICE *Ctx, uint32_t HpdHigh);
void UsbcAltDisplayOut (USBC_DEVICE *Ctx, uint32_t On, uint32_t PinAssignment);
void UsbcAltNotify (USBC_DEVICE *Ctx);
void UsbcAltQueryState (USBC_DEVICE *Ctx, RK3588USBC_DP_STATE *State);

// altmode.c 的接入结论
NTSTATUS UsbcConnectTimerCreate (WDFDEVICE Device, USBC_DEVICE *Ctx);
void UsbcConnectStart (USBC_DEVICE *Ctx, uint32_t ActiveCc, uint32_t PresentRp);
void UsbcConnectOrientation (USBC_DEVICE *Ctx, uint32_t Ok, uint32_t FailStep, uint32_t FailValue);
void UsbcConnectDisplayOut (USBC_DEVICE *Ctx, uint32_t On);
void UsbcConnectDetach (USBC_DEVICE *Ctx);
void UsbcConnectPdMessage (USBC_DEVICE *Ctx, const uint8_t *Header, const uint8_t *Data, uint32_t DataLength);
void UsbcConnectStop (USBC_DEVICE *Ctx);

// dpif.c
NTSTATUS UsbcDpInterfaceCreate (WDFDEVICE Device, USBC_DEVICE *Ctx);
void UsbcDpInterfaceEnable (USBC_DEVICE *Ctx, BOOLEAN Enable);

// diag.c
NTSTATUS UsbcDiagInit (WDFDEVICE Device, USBC_DEVICE *Ctx);
NTSTATUS UsbcDiagCreateInterface (WDFDEVICE Device);
void UsbcDiagFillState (USBC_DEVICE *Ctx, USBC_STATE *State);
void UsbcLog (USBC_DEVICE *Ctx, const char *Format, ...);
void UsbcLogSnapshot (USBC_DEVICE *Ctx, USBC_LOG_REPLY *Reply);
void UsbcStopLog (USBC_DEVICE *Ctx, const char *Text);
void UsbcTrace (USBC_DEVICE *Ctx, uint32_t Kind, uint32_t A, uint32_t B, uint32_t C, uint32_t D);
void UsbcTraceCc (USBC_DEVICE *Ctx, uint32_t Before, uint32_t After);
void UsbcTraceSnapshot (USBC_DEVICE *Ctx, USBC_TRACE_REPLY *Reply);
void UsbcEvtIoDeviceControl (WDFQUEUE Queue, WDFREQUEST Request, size_t OutputBufferLength,
                             size_t InputBufferLength, ULONG IoControlCode);
void UsbcEvtIoDefault (WDFQUEUE Queue, WDFREQUEST Request);
