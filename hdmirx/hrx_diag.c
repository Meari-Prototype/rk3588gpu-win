// hrx_diag.c：采集驱动的私有诊断属性集与 `hrxdiag` 的内核侧处理。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：HRX-CAP-AVS、HRX-CAP-CTRL
//
// 属性集 HRX_CAP_PROPSET_DIAG 挂在过滤器描述的自动化表上（[HRX-CAP-AVS] 的"过滤器"
// 与"私有诊断属性集"两节）。属性的结构（大小与版本字段）在 hrx_diag.h，驱动与 tools/hrxdiag.ps1
// 共用；hrxdiag 经 IOCTL_KS_PROPERTY 发送，所有属性只支持 GET（KSPROPERTY_TYPE_GET）。
// - 只有 GET 的原因：SET 请求的属性数据由调用者从输入缓冲交给处理函数，ks.sys 不把调用者的
//   出参缓冲交给处理函数，也不把它回写（开发板实测：SET 请求后工具的版本与大小核对读到全 0）。
//   改变状态的属性因此把参数作为紧跟 KSPROPERTY 的 4 字节专属输入，出参结构照 GET 返回，
//   与 PROBE 同一做法（[HRX-CAP-AVS] 的"私有诊断属性集"）。
// - STATE：驱动版本、资源与映射、注册表开关、拒绝原因计数，以及 Start
//   成功后读出的快照与两项判定（加在结构尾部）。快照与接收控制器状态持 CtlLock 读取
//   （[HRX-CAP-CTRL] 的"并发与加锁"：POWER、PROBE 在锁外重读硬件并调用上电下电，
//   上电下电内部的共享字段更新由诊断路径的单飞闸串行化，PROBE 结束时把最后一次读出的
//   快照写回 Ctx->Snapshot 持 CtlLock，本处读取与它互斥）；资源解析与映射表只在 Start
//   写入一次、在设备接口启用之前，读取不持锁。
// - LOG：日志环的内容（起始位置为流位置，0 从最老的行开始），出参结构后随正文。
// - POWER：上电与下电（hrx_hw.c 的 HrxPowerOn / HrxPowerOff），入参 4 字节（1 上电、0 下电）。
//   返回值放进 Result，属性请求本身成功。
// - PROBE：上电、（模式 1）只读探测接收控制器的 11 个寄存器、原为 OFF 时下电，三次快照
//   与 11 个读数放进出参。
// - EDID：读（无入参）回读 256 字节。管理员；要求已上电（状态 IDLE，否则出参 Result 为
//   STATUS_DEVICE_NOT_READY）。读出之后与最近一次写入的档位比较，结果写一行日志（出参不变）。
// - EDID_WRITE：写（入参 4 字节档位）按 [HRX-CAP-CTRL] 的"写入与回读"的五步执行（撤销
//   HPD、写入、回读逐字节比较、清两个使能位），Result 是写入的返回值，一致后记 EdidWritten
//   与档位。管理员；要求已上电。
// - HPD：入参 4 字节（1 置位、0 撤销）。置位要求 EDID 已写入，且距最近一次撤销补足
//   143 ms；管理员；要求已上电。置位之前、撤销之后 10 ms 与 1000 ms 各做一次存储核对
//   （读回 256 字节与档位比较、采样 DDC 线电平，只写日志）。置位成功后有 5V 才执行 PHY，
//   并在 PHY 前后及 50、150、300、600、1200、2500 ms 各采样一次线电平。撤销后 SDA 仍持续
//   为低时自动执行一次 DDC_RESET，并写原因行。
// - FIVEV：读。10 次采样（读 GPIO2 之前查 PCLK_GPIO2）交给 hrx_calc.h 的 HrxFiveVDebounce，
//   带去抖结果、采样、GPIO 中断计数与是否轮询；第一个失败步骤的返回值进 Result。要求已上电
//   （诊断请求之间的约定）。
// - SIGNAL：读。状态机状态、连续失败次数、未锁定原因、进入当前状态以来的毫秒数，以及信号
//   描述、原始读数与三个锁定条件。开关为 1 时取自信号线程（持 SigLock 复制，不访问硬件）；
//   开关为 0 且已上电时持单飞闸做一次原始读数与解析（只读，不写寄存器、不改状态机）；未上电
//   时 Result 为 STATUS_DEVICE_NOT_READY。只读，不需要管理员。
// - FRAME：读（入参 4 字节模式）。模式 0 只读缓冲环的计数与缓冲池的布局（不访问接收控制器，
//   不需要管理员）；模式 1 导出一帧：管理员，先按引脚的同一规则领取 DMA 占用凭据
//   （HrxPinDmaClaimGated），再开始帧 DMA（hrx_dma.c 的 HrxDmaStart）、等第一个
//   完成帧（最多 2 秒）、取帧、把整块缓冲写到 C:\rock5t\hdmirx\frames\frame-<序号>.bin（目录
//   不存在时建，写之前日志落盘）、归还、停止 DMA，并读回"开始"后的六个寄存器（hrx_dma.c 的
//   HrxDmaDiagRegsRead）。任一步失败把第一个失败的状态码放进 Result 并写一行原因，属性请求
//   本身成功；凭据在唯一的出口放回，停止失败时保留。DMA 的占用凭据已被采集引脚或其他导出
//   持有时结果为 STATUS_DEVICE_BUSY：采集引脚与导出不能同时写缓冲。
// - DDC：读。DDC 两脚的 4 个 IOC 寄存器（任何状态都读）与 DDC 从机相关的 10 个接收控制器
//   寄存器（要求已上电，经单飞闸，与下电互斥）；只读，不需要管理员。接收控制器一侧的读出
//   结果进 Result。另读 SYS_GRF 0x384，并采样一次 DDC 两根线与 HPD 脚的电平（GPIO3 的 EXT_PORT）。
// - PHY：读（无入参）。5V 去抖为有时执行一次子模块与 PHY 配置，出参带计划及逐步结果；
//   管理员，要求已上电，与其他改变状态或访问接收控制器的诊断请求共用单飞闸。
// - DDC_RESET：读（无入参）。只脉冲接收控制器专用的四根复位并恢复 DDC，出参带复位步骤、
//   前后线电平与 EDID 比较；管理员，要求已上电且已经写入 EDID，与 HPD 等请求共用单飞闸。
// - AUDIO：读（无入参）。接收控制器音频的最近一次读数（HRX-CAP-AUD-SRC）：有效、采样率、
//   ACR 的 N 与 CTS、TMDS 与 AUPLL 的频率、CLK_HDMIRX_AUD 四个寄存器的最近写值与读回、
//   FIFO 水位、上溢与下溢计数、重设次数、当前 ppm、最近一次微调距今毫秒数与音频代号。
//   SigLock 内复制信号线程维护的 hrx.h 的 HRX_AUDIO，不访问硬件，不需要管理员。
// - READY：读（无入参）。就绪结论、最近一秒的交帧读数，以及两个代号、事件总数、调试开关的剩余
//   时间与驱动计数（版本 2 追加）。不访问硬件，不需要管理员。
// - EVENTS：读（无入参）。驱动计数与最近 32 次状态转换，持 SigLock 一次拷出。不访问硬件，不需要管理员。
// - DEBUG：读（入参 4 字节秒数）。0 关、1～600 打开该秒数、0xFFFFFFFF 只查询；开与关要求管理员。
//   开关只在内存里（不写注册表、不重启设备），到期自动关，打开期间信号线程写调试转储。
// - POWER、PROBE、EDID（读与写）、HPD、DDC、PHY 与 DDC_RESET 的处理全程互斥（单飞闸，定义在下面）：上电与下电
//   不能交错，探测、写 EDID 与改 HPD 期间的状态不能被并发请求改写。CtlLock 是自旋锁，
//   会把 IRQL 抬到 DISPATCH_LEVEL，而落盘、忙等延时与读快照都要 PASSIVE_LEVEL（hrx.h 的
//   HrxPowerOn 注释），不能持锁运行——共享字段（Snapshot、CtrlState、EDID 与 HPD 的
//   状态字段）的拷入拷出仍持 CtlLock，与 STATE 的读取互斥。
// - 开关 HdmiRxEnable 为 1 时状态机在管接收控制器：POWER、PROBE、EDID 写、HPD、PHY 与
//   DDC_RESET 一律拒绝——出参的结果为 STATUS_DEVICE_BUSY，属性请求本身成功，原因写一行
//   （同一原因只写第一次）。只读的属性（STATE、LOG、FIVEV、SIGNAL、DDC、EDID 读、READY、
//   EVENTS、AUDIO）仍然。
// - 出参一律先写进内核缓冲再拷到请求的输出缓冲：填写出参经过分配、硬件访问与落盘，
//   最后一次拷入，请求缓冲只在末尾访问一次。
// - 入参与出参缓冲都由 ks.sys 核对后以系统地址交出（KsPropertyHandler 负责属性请求的
//   访问核对）：属性专属输入只核对长度，不做用户地址探测（HrxDiagInputOffset）。
// - 入参不合法时返回 STATUS_INVALID_PARAMETER，日志写出对象、字段与取值（同一原因只写第一次）。
// - HrxCheckAdminRequest 是管理员检查（SeTokenIsAdmin）：POWER、PROBE、EDID 读与写、HPD、PHY、
//   DDC_RESET、REPLUG、FRAME 模式 1 与 DEBUG 开和关在入参检查之后调用它（DEBUG 只查询时不调用）。

#include "hrx.h"
#include <ntstrsafe.h>
#include "hrx_diag.h"

// 处理函数的原型：属性表在定义之前引用它们。
static NTSTATUS HrxDiagStateHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagLogHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagPowerHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagProbeHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagEdidGetHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagEdidWriteHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagHpdHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagFiveVHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagSignalHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagFrameHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagDdcHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagDdcResetHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagPhyHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagAudioHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagReadyHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagEventsHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagDebugHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);
static NTSTATUS HrxDiagReplugHandler(PIRP Irp, PKSIDENTIFIER Request, PVOID Data);

// 本地原型：IoGetRequestorProcess、PsReferencePrimaryToken、PsDereferencePrimaryToken 与
// SeTokenIsAdmin 都在 ntifs.h 声明，而 ntifs.h 与本驱动包含的 ntddk.h 不能同时包含
// （同为内核基础头，声明冲突）；四者均由 ntoskrnl 导出，签名照 WDK 10.0.26100.6584 的 ntifs.h 抄录。
NTKERNELAPI PEPROCESS IoGetRequestorProcess(_In_ PIRP Irp);
NTKERNELAPI PACCESS_TOKEN PsReferencePrimaryToken(_Inout_ PEPROCESS Process);
NTKERNELAPI VOID PsDereferencePrimaryToken(_In_ PACCESS_TOKEN Token);
NTKERNELAPI BOOLEAN SeTokenIsAdmin(_In_ PACCESS_TOKEN Token);

// 版本四段与版本串来自生成的头 hrxversion_build.h：rk3588hdmirx.vcxproj 的 HrxWriteVersionHeader 目标在编译之前
// 按 MSBuild 属性 Rk3588HdmiRxVersion 写它（内容不变时不写），.rc 的版本资源取同一个属性。版本号只进这个头、
// 不进编译命令行，所以版本号变化只重编本文件。该头在中间目录里，不纳入版本管理；不经 MSBuild 的单文件编译
// 找不到它，版本按 0.0.0.0。
#if __has_include("hrxversion_build.h")
#include "hrxversion_build.h"
#else
#define HRX_VER_A 0
#define HRX_VER_B 0
#define HRX_VER_C 0
#define HRX_VER_D 0
#define HRX_VER_STR "0.0.0.0"
#endif

// 驱动版本串（与 STATE 出参的版本四段同一个数）。DriverEntry 把它写进日志；tools\build.ps1 在 .sys 里找这个串，
// 核对本文件按本次版本号重编了。
const char *HrxDiagDriverVersion(void)
{
    return HRX_VER_STR;
}

#define HRX_DIAG_POOL_TAG 'GPRH'                 // 诊断路径的内存池标签
#define HRX_DIAG_LOG_CHUNK (64u * 1024)          // LOG 单次最多返回 64 KiB 正文

// 结构布局锁定（hrxdiag 按这些偏移解码；改布局时对应结构的版本常量递增并同步 hrxdiag 与单测）。
C_ASSERT(sizeof(HRX_DIAG_BLOCK) == 32);
C_ASSERT(sizeof(HRX_DIAG_REJECT) == 68);
C_ASSERT(sizeof(HRX_DIAG_STATE) == HRX_DIAG_STATE_SIZE && HRX_DIAG_STATE_SIZE == 9200);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_STATE, Reject) == HRX_DIAG_STATE_HEAD_BYTES);
C_ASSERT(sizeof(HRX_DIAG_LOG) == 24);
C_ASSERT(sizeof(HRX_DIAG_POWER) == 28);
C_ASSERT(sizeof(HRX_DIAG_PROBE_SNAP) == 124);
C_ASSERT(sizeof(HRX_DIAG_PROBE) == 428);
C_ASSERT(sizeof(HRX_DIAG_EDID) == 280);
C_ASSERT(sizeof(HRX_DIAG_HPD) == 16);
C_ASSERT(sizeof(HRX_DIAG_REPLUG) == 64);
C_ASSERT(sizeof(HRX_DIAG_FIVEV) == 68);
// SIGNAL 出参里的信号描述、原始读数、信号源属性与交叉核对按 hrx_calc.h 的结构整体放入：这些结构的布局
// 同时锁定（tools/hrxdiag.ps1 按这些偏移解码）。
C_ASSERT(sizeof(HRX_SIGNAL) == 120);
C_ASSERT(sizeof(HRX_SIGNAL_RAW) == 120);
C_ASSERT(sizeof(HRX_SIGNAL_RAW) == HRX_SIGNAL_RAW_WORDS * sizeof(uint32_t));
C_ASSERT(sizeof(HRX_LOCK_CONDITION) == 16);
C_ASSERT(sizeof(HRX_SIGNAL_SOURCE) == 124);
C_ASSERT(sizeof(HRX_SIG_XCHK) == 104);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_SIGNAL, Signal) == 40);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_SIGNAL, Raw) == 160);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_SIGNAL, Lock) == 280);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_SIGNAL, Source) == 296);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_SIGNAL, Xchk) == 420);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_SIGNAL, Unsupported) == 524);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_SIGNAL, TmdsZeroMs) == 528);
C_ASSERT(sizeof(HRX_DIAG_SIGNAL) == 536);
C_ASSERT(HRX_DIAG_FRAME_PATH_WCHARS == 128);
C_ASSERT(HRX_DIAG_FRAME_HIST_BINS == 5);
C_ASSERT(sizeof(HRX_DIAG_FRAME) == 616);
C_ASSERT(sizeof(HRX_DIAG_DDC) == 92);
C_ASSERT(sizeof(HRX_DIAG_DDC_RESET) == 104);
C_ASSERT(sizeof(HRX_DIAG_AUDIO) == 96);
C_ASSERT(sizeof(HRX_DIAG_READY) == 808);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_READY, Text) == 48);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_READY, Generation) == HRX_DIAG_READY_V1_SIZE);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_READY, Count) == 704);
// 驱动计数与状态转换环的一项按 hrx_calc.h 的结构整体放进 READY 与 EVENTS：两者的布局同时锁定。
C_ASSERT(sizeof(HRX_SIG_COUNTERS) == 104);
C_ASSERT(FIELD_OFFSET(HRX_SIG_COUNTERS, LockLostBy) == 40);
C_ASSERT(HRX_SIG_REASON_COUNT == HRX_SIG_REASON_PHY + 2u);
C_ASSERT(sizeof(HRX_SIG_EVENT) == 64);
C_ASSERT(FIELD_OFFSET(HRX_SIG_EVENT, Seq) == 8 && FIELD_OFFSET(HRX_SIG_EVENT, Lock) == 24);
C_ASSERT(FIELD_OFFSET(HRX_SIG_EVENT, TmdsKhz) == 44 && FIELD_OFFSET(HRX_SIG_EVENT, FailCount) == 56);
C_ASSERT(HRX_SIG_EVENT_MAX == 32);
C_ASSERT(sizeof(HRX_DIAG_EVENTS) == 2192);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_EVENTS, Now) == 24);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_EVENTS, Counters) == 40);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_EVENTS, Item) == 144);
C_ASSERT(sizeof(HRX_DIAG_DEBUG) == 24);
C_ASSERT(FIELD_OFFSET(HRX_DIAG_DEBUG, Seconds) == 20);
C_ASSERT(HRX_DIAG_READY_TEXT_BYTES == HRX_READY_TEXT_MAX);
C_ASSERT(sizeof(HRX_DIAG_PHY_STEP) == 40);
C_ASSERT(sizeof(HRX_DIAG_PHY) == 2608);
C_ASSERT(HRX_DIAG_PHY_STEP_MAX == HRX_PHY_OP_MAX);
C_ASSERT(HRX_DIAG_DDC_PIN_COUNT == 4 && HRX_DIAG_DDC_CTRL_COUNT == 10);
// 属性请求的头（hrx_diag.h 的 HRX_DIAG_KSPROPERTY_SIZE）与 KSPROPERTY 同宽。
C_ASSERT(sizeof(KSPROPERTY) == HRX_DIAG_KSPROPERTY_SIZE);
C_ASSERT(HRX_DIAG_BLOCK_MAX == HRX_BLOCK_COUNT);
C_ASSERT(HRX_SNAP_COUNT == 29);
C_ASSERT(HRX_PROBE_COUNT == 11);
// PROBE 出参的快照项按整体拷贝填入（HrxDiagProbeHandler），布局必须与 HRX_SNAPSHOT 相同。
C_ASSERT(sizeof(HRX_SNAPSHOT) == sizeof(HRX_DIAG_PROBE_SNAP));

// 私有诊断属性集的十八个属性（[HRX-CAP-AVS] 的属性表）：STATE、LOG、POWER、PROBE、
// EDID（读）、HPD、FIVEV、EDID_WRITE（写）、SIGNAL、FRAME、DDC、PHY、DDC_RESET、AUDIO、READY、
// EVENTS、DEBUG 与 REPLUG。
// MinProperty 为 KSPROPERTY 本身；MinData 为出参结构的最小字节数（LOG 的正文追加在结构之后）。
// 十八个属性都只支持 GET：GetHandler 非空，SetHandler 为空（原因见文件头）。属性号 0～17
// 各取一个（FRAME 取 9，其余按实现先后排列），属性表按属性号查找，不要求按序排列。
// 属性条目表不再是本文件私有：过滤器的自动化表（hrx_filter.c）按它的地址合成属性集表
// （静态初始化需要常量表达式，hrx.h 有声明）。
const KSPROPERTY_ITEM HrxDiagPropertyItems[] = {
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_STATE, HrxDiagStateHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_STATE),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_LOG, HrxDiagLogHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_LOG),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_POWER, HrxDiagPowerHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_POWER),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_PROBE, HrxDiagProbeHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_PROBE),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_EDID, HrxDiagEdidGetHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_EDID),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_HPD, HrxDiagHpdHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_HPD),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_FIVEV, HrxDiagFiveVHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_FIVEV),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_EDID_WRITE, HrxDiagEdidWriteHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_EDID),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_SIGNAL, HrxDiagSignalHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_SIGNAL),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_FRAME, HrxDiagFrameHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_FRAME),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_DDC, HrxDiagDdcHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_DDC),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_PHY, HrxDiagPhyHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_PHY),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_DDC_RESET, HrxDiagDdcResetHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_DDC_RESET),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_AUDIO, HrxDiagAudioHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_AUDIO),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_READY, HrxDiagReadyHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_READY),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_EVENTS, HrxDiagEventsHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_EVENTS),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_DEBUG, HrxDiagDebugHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_DEBUG),
                           NULL, NULL, 0, NULL, NULL, 0),
    DEFINE_KSPROPERTY_ITEM(HRX_DIAG_PROP_REPLUG, HrxDiagReplugHandler,
                           sizeof(KSPROPERTY), sizeof(HRX_DIAG_REPLUG),
                           NULL, NULL, 0, NULL, NULL, 0),
};

// 属性集表（自动化表的 DEFINE_KSAUTOMATION_PROPERTIES 收 KSPROPERTY_SET 的数组）：
// 一个集合，十八个属性；诊断请求不设快速路径（FastIoCount = 0）。表不再是本文件私有：
// 过滤器的自动化表（hrx_filter.c）把它与 PROPSETID_VIDCAP_VIDEODECODER 的标准属性集
// 合成一张表（hrx.h 的声明）。
const KSPROPERTY_SET HrxDiagPropertySets[1] = {
    {
        &HRX_CAP_PROPSET_DIAG,                   // Set
        HRX_DIAG_PROPSET_COUNT,                  // PropertiesCount（与上面的属性表条数一致）
        HrxDiagPropertyItems,                    // PropertyItem
        0,                                       // FastIoCount
        NULL                                     // FastIoTable
    }
};

C_ASSERT(HRX_DIAG_PROPSET_COUNT == SIZEOF_ARRAY(HrxDiagPropertyItems));

// GET 请求的公共检查：flags 只允许 GET（BASICSUPPORT 由 ks.sys 按属性表缺省处理，不进本函数）；
// 出参缓冲不小于 MinData。不满足时日志写出对象、字段与取值（同一原因只写第一次）。
static NTSTATUS
HrxDiagCheckGet (PKSIDENTIFIER Request, PIO_STACK_LOCATION Stack, ULONG MinData, PCSTR Name)
{
  if ((Request->Flags & KSPROPERTY_TYPE_GET) == 0 || (Request->Flags & ~KSPROPERTY_TYPE_GET) != 0) {
    HrxLogLine(HRX_LOG_WARNING, "prop %s: unsupported flags 0x%08X -> STATUS_INVALID_PARAMETER", Name, Request->Flags);
    return STATUS_INVALID_PARAMETER;
  }
  if (Stack->Parameters.DeviceIoControl.OutputBufferLength < MinData) {
    HrxLogLine(HRX_LOG_WARNING, "prop %s: output buffer %u bytes, need %u -> STATUS_BUFFER_TOO_SMALL",
               Name, Stack->Parameters.DeviceIoControl.OutputBufferLength, MinData);
    return STATUS_BUFFER_TOO_SMALL;
  }
  return STATUS_SUCCESS;
}

// 从属性请求的 IRP 取 KSDEVICE 与设备上下文：文件对象对应本驱动建的过滤器，经它回设备，
// Context 是 HRX_DEVICE；KSDEVICE 经 OutKsDev 带回（STATE 的 DeviceStarted 读它的 Started）。
// 取不到（正常取不到）时写一行并回 NULL，调用者按设备未就绪拒绝。
static PHRX_DEVICE
HrxDiagContext (PIRP Irp, PCSTR Name, PKSDEVICE *OutKsDev)
{
  PKSFILTER   Filter = KsGetFilterFromIrp(Irp);
  PKSDEVICE   KsDev;
  PHRX_DEVICE Ctx;

  if (Filter == NULL) {
    HrxLogLine(HRX_LOG_ERROR, "prop %s: no filter on the request IRP -> STATUS_INVALID_DEVICE_STATE", Name);
    return NULL;
  }
  KsDev = KsFilterGetDevice(Filter);
  Ctx = (KsDev != NULL) ? (PHRX_DEVICE)KsDev->Context : NULL;
  if (Ctx == NULL) {
    HrxLogLine(HRX_LOG_ERROR, "prop %s: no device context -> STATUS_INVALID_DEVICE_STATE", Name);
    return NULL;
  }
  *OutKsDev = KsDev;
  return Ctx;
}

// STATE 的处理函数：驱动版本、资源与映射、开关占位、拒绝原因计数，以及 Start 成功后
// 读出的快照与按它算出的两项判定（hrx_calc.h 的 HrxCheckPowerReady / HrxCheckAccessReady）。
// 判定读的是最近一次存下的快照，不在此重读硬件（上电后的重读在 HrxPowerOn，探测的三次
// 快照在 PROBE）。时钟、门控与引脚的解码由 hrxdiag 按同一套位定义打印。
static NTSTATUS
HrxDiagStateHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_STATE    *Out = (HRX_DIAG_STATE *)Data;
  HRX_DIAG_STATE    *Staging;
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_SNAPSHOT       Snap;
  uint32_t           CtrlState;
  KIRQL              OldIrql;
  HRX_GATE_CHECK     Power;
  HRX_GATE_CHECK     Access;
  NTSTATUS           Status;
  ULONG              i;
  ULONG              Mapped = 0;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_STATE), "state");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "state", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Staging = (HRX_DIAG_STATE *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(HRX_DIAG_STATE), HRX_DIAG_POOL_TAG);
  if (Staging == NULL) {
    HrxLogLine(HRX_LOG_ERROR, "prop state: staging allocation failed (%u bytes) -> STATUS_INSUFFICIENT_RESOURCES",
               (ULONG)sizeof(HRX_DIAG_STATE));
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  RtlZeroMemory(Staging, sizeof(HRX_DIAG_STATE));
  Staging->Version = HRX_DIAG_STATE_VERSION;
  Staging->Size = sizeof(HRX_DIAG_STATE);
  Staging->VerA = HRX_VER_A;
  Staging->VerB = HRX_VER_B;
  Staging->VerC = HRX_VER_C;
  Staging->VerD = HRX_VER_D;
  Staging->ResourceStatus = Ctx->Resource.Status;
  Staging->WindowBase = Ctx->Resource.WindowBase;
  Staging->WindowLength = Ctx->Resource.WindowLength;
  Staging->DmaIndex = Ctx->Resource.DmaIndex;
  Staging->FiveVIndex = Ctx->Resource.FiveVIndex;
  Staging->DeviceStarted = (KsDev->Started != FALSE) ? 1u : 0u;
  Staging->BlockCount = (uint32_t)HRX_BLOCK_COUNT;
  for (i = 0; i < HRX_BLOCK_COUNT; i++) {
    (VOID)RtlStringCbCopyA(Staging->Blocks[i].Name, sizeof(Staging->Blocks[i].Name), HrxBlockDesc[i].Name);
    Staging->Blocks[i].PhysicalBase = Ctx->Blocks[i].PhysicalBase;
    Staging->Blocks[i].Length = Ctx->Blocks[i].Length;
    Staging->Blocks[i].Mapped = (Ctx->Blocks[i].Virtual != NULL) ? 1u : 0u;
    Mapped += Staging->Blocks[i].Mapped;
  }
  Staging->MappedCount = Mapped;
  // 开关：启动设备时从注册表读出（hrx_driver.c 的 HrxReadSwitches）。SwitchesRead 为 1
  // 表示参数键已打开、两个取值已定（读不到或取值不在 0、1 时按 0）；为 0 表示参数键
  // 打不开，两个取值都是缺省 0。hrxdiag 据此打印取值或"未读"。
  Staging->SwitchesRead = Ctx->SwitchesRead;
  Staging->HdmiRxEnable = Ctx->HdmiRxEnable;
  Staging->EdidProfile = Ctx->EdidProfile;
  HrxLogGetRejects(Staging->Reject, HRX_DIAG_REJECT_SLOTS, &Staging->RejectUsed, &Staging->RejectOverflow);
  // 快照与两项判定（[HRX-CAP-CTRL] 的"快照""能否上电""能否访问"）。快照与状态
  // 持 CtlLock 读取（设计"并发与加锁"；POWER、PROBE 将持锁重读并改写 Ctx->Snapshot，
  // 本处读取与它互斥）：锁内只把两个字段整体拷贝进局部变量，CtrlState 与快照取自
  // 同一次加锁，两项判定与出参的填写在锁外按局部副本进行。
  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  Snap = Ctx->Snapshot;
  CtrlState = Ctx->CtrlState;
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
  Staging->CtrlState = CtrlState;
  Staging->SnapshotValid = Snap.Valid;
  Staging->SnapshotReadMask = Snap.ReadMask;
  Power = HrxCheckPowerReady(&Snap, CtrlState);
  Staging->PowerCheckItem = Power.Item;
  Staging->PowerCheckReg = Power.Reg;
  Staging->PowerCheckBit = Power.Bit;
  Staging->PowerCheckValue = Power.Value;
  Access = HrxCheckAccessReady(&Snap);
  Staging->AccessCheckItem = Access.Item;
  Staging->AccessCheckReg = Access.Reg;
  Staging->AccessCheckBit = Access.Bit;
  Staging->AccessCheckValue = Access.Value;
  for (i = 0; i < HRX_SNAP_COUNT; i++) {
    Staging->Snapshot[i] = Snap.Value[i];
  }

  RtlCopyMemory(Out, Staging, sizeof(HRX_DIAG_STATE));
  ExFreePoolWithTag(Staging, HRX_DIAG_POOL_TAG);
  Irp->IoStatus.Information = sizeof(HRX_DIAG_STATE);
  return STATUS_SUCCESS;
}

// LOG 的处理函数：入参起始位置（KSPROPERTY 之后的 8 字节流位置，0 从最老的行开始），
// 出参结构（下一位置、行数、被覆盖而没落过盘的字节数）后随正文。
static NTSTATUS
HrxDiagLogHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_LOG      *Out = (HRX_DIAG_LOG *)Data;
  CHAR              *Staging;
  ULONG64            From;
  ULONG64            Dropped = 0;
  ULONG              Capacity;
  ULONG              Copied = 0;
  ULONG              Lines = 0;
  ULONG              i;
  ULONG              Offset;
  NTSTATUS           Status;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_LOG), "log");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  // 入参：起始位置紧跟 KSPROPERTY（属性请求的布局约定）。请求缓冲由 ks.sys 以系统地址
  // 交出，只核对长度后直接读。容不下时按参数无效拒绝并写出字段与取值。
  Offset = HrxDiagInputOffset(Stack->Parameters.DeviceIoControl.InputBufferLength, sizeof(ULONG64));
  if (Offset == 0) {
    HrxLogLine(HRX_LOG_WARNING, "prop log: input buffer %u bytes, need %u -> STATUS_INVALID_PARAMETER",
               Stack->Parameters.DeviceIoControl.InputBufferLength,
               (ULONG)(HRX_DIAG_KSPROPERTY_SIZE + sizeof(ULONG64)));
    return STATUS_INVALID_PARAMETER;
  }
  From = *(ULONG64 const *)((UCHAR const *)Request + Offset);

  Capacity = Stack->Parameters.DeviceIoControl.OutputBufferLength - (ULONG)sizeof(HRX_DIAG_LOG);
  if (Capacity > HRX_DIAG_LOG_CHUNK) {
    Capacity = HRX_DIAG_LOG_CHUNK;
  }
  Staging = (CHAR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(HRX_DIAG_LOG) + Capacity, HRX_DIAG_POOL_TAG);
  if (Staging == NULL) {
    HrxLogLine(HRX_LOG_ERROR, "prop log: staging allocation failed (%u bytes) -> STATUS_INSUFFICIENT_RESOURCES",
               (ULONG)(sizeof(HRX_DIAG_LOG) + Capacity));
    return STATUS_INSUFFICIENT_RESOURCES;
  }

  HrxLogRead(&From, Staging + sizeof(HRX_DIAG_LOG), Capacity, &Copied, &Dropped);
  for (i = 0; i < Copied; i++) {
    if (Staging[sizeof(HRX_DIAG_LOG) + i] == '\n') {
      Lines++;
    }
  }
  Out->Version = HRX_DIAG_LOG_VERSION;
  Out->Size = sizeof(HRX_DIAG_LOG);
  Out->NextPos = From;
  Out->Lines = Lines;
  Out->Dropped = (uint32_t)Dropped;                // 被覆盖的字节数 ≤ 环大小，不会溢出
  RtlCopyMemory((UCHAR *)Data + sizeof(HRX_DIAG_LOG), Staging + sizeof(HRX_DIAG_LOG), Copied);
  ExFreePoolWithTag(Staging, HRX_DIAG_POOL_TAG);
  Irp->IoStatus.Information = sizeof(HRX_DIAG_LOG) + Copied;
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// POWER 与 PROBE（HRX-CAP-AVS-PROP 的属性表；[HRX-CAP-CTRL] 的"调用者"一节）：
// 上电、下电与只读探测按需执行。
// =====================================================================================================================

// 单飞闸：POWER、PROBE、EDID（写与读）与 HPD 的处理全程（上电或下电的步骤表、探测读、
// 接收控制器里的 EDID 存储、HPD 的两笔写）不允许并发进行——并发会交错写 CRU、IOC、GRF
// 与接收控制器，或让第二个上电请求以"已上电态"快照覆盖 PowerSnap。
// 诊断请求之间经它互斥；信号线程经同一个闸与它们互斥（闸的定义在 hrx.h，
// 信号线程的用法在 hrx_signal.c）。
// 持闸期间不能取 CtlLock 执行完整个操作（自旋锁抬 IRQL，落盘与分页代码要 PASSIVE_LEVEL，
// 见 hrx.h 的 HrxPowerOn 注释），所以闸只保证操作级互斥，共享字段的拷入拷出另持 CtlLock。
volatile LONG HrxDiagPowerInFlight = 0;

// 开关为 1 时接收控制器由驱动管理（[HRX-CAP] 的"开关"）：改它的电源状态、
// 改写它的存储或复位它的诊断请求一律拒绝——出参的结果为 STATUS_DEVICE_BUSY，属性请求
// 本身成功。只读的属性（STATE、LOG、FIVEV、SIGNAL、DDC、EDID 读、READY、EVENTS、AUDIO）仍然。REPLUG 是唯一的例外：
// 它本来就由信号线程执行（HrxDiagReplugHandler 不经过本函数），开关为 1 时允许；开关为 0
// 时那条路径自己拒绝（没有信号线程）。
// 返回 1 = 应当拒绝（调用方写原因并回出参），0 = 放行。
// Name 是属性名（写进原因行），Key 是本次拒绝的原因键（同一原因只写第一次，其后计数）。
static int HrxDiagSwitchBusy(PHRX_DEVICE Ctx, PCSTR Name, PCSTR Key)
{
    if (Ctx->HdmiRxEnable == 0u) {
        return 0;
    }
    HrxLogRejectOnce(HRX_LOG_WARNING, Key,
                     "prop %s: HdmiRxEnable = 1, the driver manages the controller"
                     " -> STATUS_DEVICE_BUSY", Name);
    return 1;
}

// 读属性专属入参的 4 字节值（紧跟 KSPROPERTY；POWER 的上电下电、PROBE 的模式、EDID 写的
// 档位、HPD 的电平）。请求缓冲由 ks.sys 以系统地址交给处理函数，只核对长度后直接读，
// 不做用户地址探测（hrx_diag.h 的 HrxDiagInputOffset）。长度不足时按参数无效拒绝。
static NTSTATUS
HrxDiagReadInput32 (PIRP Irp, PKSIDENTIFIER Request, PCSTR Name, uint32_t *Value)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  ULONG              Offset;

  Offset = HrxDiagInputOffset(Stack->Parameters.DeviceIoControl.InputBufferLength, sizeof(uint32_t));
  if (Offset == 0) {
    HrxLogLine(HRX_LOG_WARNING, "prop %s: input buffer %u bytes, need %u -> STATUS_INVALID_PARAMETER",
               Name, Stack->Parameters.DeviceIoControl.InputBufferLength,
               (ULONG)(HRX_DIAG_KSPROPERTY_SIZE + sizeof(uint32_t)));
    return STATUS_INVALID_PARAMETER;
  }
  *Value = *(uint32_t const *)((UCHAR const *)Request + Offset);
  return STATUS_SUCCESS;
}

// 读属性专属入参的 8 字节（两个 uint32，紧跟 KSPROPERTY）：REPLUG 的低电平毫秒与变体号。
// 与 HrxDiagReadInput32 同一套长度核对；不做用户地址探测。
static NTSTATUS
HrxDiagReadInput8 (PIRP Irp, PKSIDENTIFIER Request, PCSTR Name, uint32_t *First, uint32_t *Second)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  ULONG              Offset;

  Offset = HrxDiagInputOffset(Stack->Parameters.DeviceIoControl.InputBufferLength, 2u * sizeof(uint32_t));
  if (Offset == 0) {
    HrxLogLine(HRX_LOG_WARNING, "prop %s: input buffer %u bytes, need %u -> STATUS_INVALID_PARAMETER",
               Name, Stack->Parameters.DeviceIoControl.InputBufferLength,
               (ULONG)(HRX_DIAG_KSPROPERTY_SIZE + 2u * sizeof(uint32_t)));
    return STATUS_INVALID_PARAMETER;
  }
  *First = *(uint32_t const *)((UCHAR const *)Request + Offset);
  *Second = *(uint32_t const *)((UCHAR const *)Request + Offset + sizeof(uint32_t));
  return STATUS_SUCCESS;
}

// POWER 的处理函数（GET 带入参）：入参 1 上电、0 下电，出参 HRX_DIAG_POWER（结果与失败步）。
// 调用 hrx_hw.c 的 HrxPowerOn / HrxPowerOff：返回值放进 Result，属性请求本身返回成功。
// 检查顺序：GET 标志与出参缓冲（HrxDiagCheckGet）、设备上下文、管理员、入参取值，然后单飞闸
// （已上电时再上电的幂等由 HrxPowerOn 的内部守卫处理，理由见 HrxPowerOn）。闸在先、读状态
// 在后，原因见闸前的注释。
static NTSTATUS
HrxDiagPowerHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_DIAG_POWER     Staging;
  HRX_STEP_RESULT    Fail;
  NTSTATUS           Status;
  uint32_t           Value;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, IoGetCurrentIrpStackLocation(Irp), sizeof(HRX_DIAG_POWER), "power");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "power", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxCheckAdminRequest(Irp);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Status = HrxDiagReadInput32(Irp, Request, "power", &Value);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  if (Value > 1u) {
    HrxLogLine(HRX_LOG_WARNING,
               "prop power: request %u, want 0 (power off) or 1 (power on) -> STATUS_INVALID_PARAMETER", Value);
    return STATUS_INVALID_PARAMETER;
  }

  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_POWER_VERSION;
  Staging.Size = sizeof(HRX_DIAG_POWER);

  // 闸在先、读状态在后（与 PROBE 的处理函数一致）：下电全程状态仍是 IDLE（OFF 在恢复
  // 完成后才写入），先读状态再进闸时，闸内的下电会被并发上电读到 IDLE 而误判为无操作，
  // 最终设备却是 OFF——上电、下电与探测不同时进行（[HRX-CAP-CTRL] 的"调用者"）。
  // 已上电（IDLE）时再上电是幂等请求，由 HrxPowerOn 的内部守卫直接成功。
  // 开关为 1 时先拒绝：状态机在管接收控制器，上电与下电由驱动自己做。
  if (HrxDiagSwitchBusy(Ctx, "power", "prop power: switch enabled")) {
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(HRX_DIAG_POWER);
    return STATUS_SUCCESS;
  }
  if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
    // 同一设备的上电、下电与探测已经在运行（另一个诊断请求）：拒绝本次请求并写一次原因。
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop power: request in flight",
                     "another power/probe request is running -> STATUS_DEVICE_BUSY");
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(HRX_DIAG_POWER);
    return STATUS_SUCCESS;
  }
  if (Value == 1u) {
    Status = HrxPowerOn(Ctx, &Fail);
  } else {
    Status = HrxPowerOff(Ctx, &Fail);
  }
  InterlockedExchange(&HrxDiagPowerInFlight, 0);

  Staging.Result = (uint32_t)Status;
  if (!NT_SUCCESS(Status)) {
    Staging.FailedNum = Fail.FailedNum;
    Staging.FailedOffset = Fail.FailedOffset;
    Staging.Expected = Fail.Expected;
    Staging.Read = Fail.Read;
  }
  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(HRX_DIAG_POWER);
  return STATUS_SUCCESS;
}

// PROBE 的处理函数（GET 带入参）：入参模式（0 上电后立即下电；1 在两者之间只读探测
// 接收控制器的 11 个寄存器），出参 HRX_DIAG_PROBE（三次快照、11 个读数与第一个失败的
// 返回值）。原为 OFF 时上电，探测（模式 0 时立即）之后下电；原为 IDLE 时不上下电，探测
// 只读。状态不是 OFF 或 IDLE 时拒绝：FAILED 是回退失败后寄存器状态未知（不能按未上电处理），
// WAIT 与 LOCKED 在信号线程运行时可达到，这两种状态下探测只读、不改状态。
static NTSTATUS
HrxDiagProbeHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_DIAG_PROBE     Staging;
  HRX_SNAPSHOT       Snap[3];
  HRX_STEP_RESULT    Fail;
  NTSTATUS           Status;
  NTSTATUS           Result = STATUS_SUCCESS;
  uint32_t           Mode;
  uint32_t           State;
  int                wasOff;
  int                powered;
  KIRQL              OldIrql;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, IoGetCurrentIrpStackLocation(Irp), sizeof(HRX_DIAG_PROBE), "probe");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "probe", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxCheckAdminRequest(Irp);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Status = HrxDiagReadInput32(Irp, Request, "probe", &Mode);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  if (Mode > 1u) {
    HrxLogLine(HRX_LOG_WARNING, "prop probe: mode %u, want 0 (on then off) or 1 (on, probe, off if was off)"
                                " -> STATUS_INVALID_PARAMETER", Mode);
    return STATUS_INVALID_PARAMETER;
  }

  // 开关为 1 时先拒绝：探测在控制器为 OFF 时会替它上电、读完再下电；开关为 1 时电源状态
  // 只由驱动管理，这条路径与该不变式冲突，故一并拒绝。
  if (HrxDiagSwitchBusy(Ctx, "probe", "prop probe: switch enabled")) {
    RtlZeroMemory(&Staging, sizeof(Staging));
    Staging.Version = HRX_DIAG_PROBE_VERSION;
    Staging.Size = sizeof(HRX_DIAG_PROBE);
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(HRX_DIAG_PROBE);
    return STATUS_SUCCESS;
  }
  if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop probe: request in flight",
                     "another power/probe request is running -> STATUS_DEVICE_BUSY");
    RtlZeroMemory(&Staging, sizeof(Staging));
    Staging.Version = HRX_DIAG_PROBE_VERSION;
    Staging.Size = sizeof(HRX_DIAG_PROBE);
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(HRX_DIAG_PROBE);
    return STATUS_SUCCESS;
  }

  // 起点：状态（持 CtlLock 拷出）。不是 OFF 或 IDLE 时拒绝（原因见函数头注释）。
  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  State = Ctx->CtrlState;
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
  if (State != HRX_CTRL_STATE_OFF && State != HRX_CTRL_STATE_IDLE) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop probe: state",
                     "probe: controller state %u, want OFF or IDLE -> STATUS_DEVICE_NOT_READY", State);
    RtlZeroMemory(&Staging, sizeof(Staging));
    Staging.Version = HRX_DIAG_PROBE_VERSION;
    Staging.Size = sizeof(HRX_DIAG_PROBE);
    Staging.Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(HRX_DIAG_PROBE);
    InterlockedExchange(&HrxDiagPowerInFlight, 0);
    return STATUS_SUCCESS;
  }

  // 上电前的快照 [0]（锁外读硬件，hrx_hw.c 先查门控）。未发生的取点与 [0] 相同。
  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_PROBE_VERSION;
  Staging.Size = sizeof(HRX_DIAG_PROBE);
  HrxHwSnapshot(Ctx, &Snap[0]);
  Snap[1] = Snap[0];
  Snap[2] = Snap[0];
  wasOff = (State == HRX_CTRL_STATE_OFF);
  powered = 0;
  if (wasOff) {
    Status = HrxPowerOn(Ctx, &Fail);
    if (!NT_SUCCESS(Status)) {
      // 上电失败（"能否上电"不通过、步骤回读不符或恢复失败）：不探测，不下电
      //（恢复干净时状态已是 OFF；恢复失败时是 FAILED，两者都不必再恢复）。
      Result = Status;
    } else {
      powered = 1;
      HrxHwSnapshot(Ctx, &Snap[1]);
    }
  }

  if (NT_SUCCESS(Result) && Mode == 1u) {
    // 模式 1：在两者之间按表的顺序读 11 个寄存器（守卫与读之前的落盘在 HrxHwProbeRead）。
    Status = HrxHwProbeRead(Ctx, &Snap[1], Staging.Probe);
    if (!NT_SUCCESS(Status)) {
      Result = Status;
      RtlZeroMemory(Staging.Probe, sizeof(Staging.Probe));    // 未读成时读数不给出
    }
  }

  if (powered != 0) {
    // 原为 OFF 时探测后下电（[HRX-CAP-CTRL] 的"调用者"表）；探测已失败时仍下电，
    // Result 沿用探测的错误。下电失败且此前无失败时，下电的错误是本次请求的结果。
    Status = HrxPowerOff(Ctx, &Fail);
    if (!NT_SUCCESS(Status) && NT_SUCCESS(Result)) {
      Result = Status;
    }
  }
  HrxHwSnapshot(Ctx, &Snap[2]);         // 结束时的当前值（下电后或探测后）

  // 把最后一次读出的快照（结束时的 [2]）写回 Ctx->Snapshot，STATE 的出参与下一次
  // "能否上电"用它。写回持 CtlLock（本文件头注释；单飞闸已保证没有并发请求正在运行，
  // 锁只对 STATE 的读取互斥）。
  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  Ctx->Snapshot = Snap[2];
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);

  // 快照的容器 HRX_SNAPSHOT 与出参项 HRX_DIAG_PROBE_SNAP 同布局（前面的 C_ASSERT 锁定）。
  RtlCopyMemory(&Staging.Snap[0], &Snap[0], sizeof(HRX_DIAG_PROBE_SNAP));
  RtlCopyMemory(&Staging.Snap[1], &Snap[1], sizeof(HRX_DIAG_PROBE_SNAP));
  RtlCopyMemory(&Staging.Snap[2], &Snap[2], sizeof(HRX_DIAG_PROBE_SNAP));
  Staging.Result = (uint32_t)Result;
  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(HRX_DIAG_PROBE);
  InterlockedExchange(&HrxDiagPowerInFlight, 0);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// EDID、HPD 与 FIVEV（[HRX-CAP-CTRL] 的"写入与回读""HPD"
// "5V 检测"三节，硬件操作在 hrx_hw.c）。三个属性要求已上电（状态 IDLE）。
// =====================================================================================================================

// 状态门槛：三个属性要求已上电（状态 IDLE，否则 STATUS_DEVICE_NOT_READY）。状态持
// CtlLock 拷出；失败的原因写一行（同一原因只写第一次，其后计数）。
static NTSTATUS
HrxDiagRequireIdle (PHRX_DEVICE Ctx, PCSTR Name, uint32_t *State)
{
  KIRQL   OldIrql;
  uint32_t s;

  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  s = Ctx->CtrlState;
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
  *State = s;
  if (s != HRX_CTRL_STATE_IDLE) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop: controller not idle",
                     "prop %s: controller state %u, want IDLE (powered on) -> STATUS_DEVICE_NOT_READY",
                     Name, s);
    return STATUS_DEVICE_NOT_READY;
  }
  return STATUS_SUCCESS;
}

// 分配并初始化 EDID 出参的暂存（版本、大小与"一致"标记）。失败返回 NULL 并写一行。
static HRX_DIAG_EDID *
HrxDiagAllocEdid (VOID)
{
  HRX_DIAG_EDID *Staging = (HRX_DIAG_EDID *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(HRX_DIAG_EDID),
                                                            HRX_DIAG_POOL_TAG);

  if (Staging == NULL) {
    HrxLogLine(HRX_LOG_ERROR, "prop edid: staging allocation failed (%u bytes) -> STATUS_INSUFFICIENT_RESOURCES",
               (ULONG)sizeof(HRX_DIAG_EDID));
    return NULL;
  }
  RtlZeroMemory(Staging, sizeof(*Staging));
  Staging->Version = HRX_DIAG_EDID_VERSION;
  Staging->Size = sizeof(HRX_DIAG_EDID);
  Staging->BadOffset = HRX_DIAG_EDID_BAD_NONE;
  return Staging;
}

// EDID 的读（EDID 属性，无入参）：回读 256 字节（写使能与读使能的切换在 HrxHwEdidReadback）。
// 管理员；要求已上电；与 POWER、PROBE、EDID 写、HPD 经单飞闸互斥（读也要动 DMA_CONFIG11）。
static NTSTATUS
HrxDiagEdidGetHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_EDID     *Staging;
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_SNAPSHOT       Snap;
  NTSTATUS           Status;
  uint32_t           State;
  uint32_t           Written = 0u;
  uint32_t           Variant = 0u;
  KIRQL              OldIrql;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_EDID), "edid");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "edid", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxCheckAdminRequest(Irp);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Staging = HrxDiagAllocEdid();
  if (Staging == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  // 已写入的档位持 CtlLock 拷出（读方向不改这一字段）。拒绝路径（闸被占、未上电）也要填它：
  // EdidWritten 与 EdidActiveProfile 在下电时不清（hrx.h 的"EDID 的已写入标记与档位"），
  // 写过档位 1 再下电后 `edid read` 仍应显示 1。
  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  Staging->Profile = Ctx->EdidActiveProfile;
  Staging->Variant = Ctx->EdidActiveVariant;
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);

  if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop edid: request in flight",
                     "another power/probe/edid/hpd request is running -> STATUS_DEVICE_BUSY");
    Staging->Result = (uint32_t)STATUS_DEVICE_BUSY;
  } else {
    Status = HrxDiagRequireIdle(Ctx, "edid", &State);
    if (!NT_SUCCESS(Status)) {
      Staging->Result = (uint32_t)Status;
    } else {
      // 拿到闸之后再拷一次档位与已写入标记：并发的 EDID 写可能在上面那次拷出之后完成并改了它们。
      KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
      Staging->Profile = Ctx->EdidActiveProfile;
      Staging->Variant = Ctx->EdidActiveVariant;
      Written = Ctx->EdidWritten;
      Variant = Ctx->EdidActiveVariant;
      KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
      HrxHwSnapshot(Ctx, &Snap);            // 守卫（含"能否访问"）在 HrxHwEdidReadback 内
      Staging->Result = (uint32_t)HrxHwEdidReadback(Ctx, &Snap, Staging->Data);
      // 读出之后与最近一次写入的档位比较，写一行日志（[HRX-CAP-CTRL] 的"存储核对与
      // 线电平"）；出参不变（BadOffset 读恒为 HRX_DIAG_EDID_BAD_NONE），比较结果只在日志里。
      if (NT_SUCCESS((NTSTATUS)Staging->Result)) {
        if (Written != 0u && Variant == HRX_EDID_VARIANT_DEFAULT) {
          HrxHwEdidCheckLog(Ctx, "edid read", Staging->Profile, Staging->Data);
        } else if (Variant != HRX_EDID_VARIANT_DEFAULT) {
          // 诊断 replug 写的是变体，不是档位 EDID：逐字节比较没有基准，只写一行说明。
          HrxLogLine(HRX_LOG_INFO,
                     "edid: check edid read: not compared, variant %u is written (profile %u)",
                     Variant, Staging->Profile);
        } else {
          HrxLogLine(HRX_LOG_INFO, "edid: check edid read: not compared, no EDID written since the driver started");
        }
      }
    }
    InterlockedExchange(&HrxDiagPowerInFlight, 0);
  }

  RtlCopyMemory(Data, Staging, sizeof(HRX_DIAG_EDID));
  ExFreePoolWithTag(Staging, HRX_DIAG_POOL_TAG);
  Irp->IoStatus.Information = sizeof(HRX_DIAG_EDID);
  return STATUS_SUCCESS;
}

// EDID 的写（EDID_WRITE 属性）：入参档位（0 或 1）。按"写入与回读"的五步（撤销 HPD、
// 写入、回读比较、清使能位在 HrxHwEdidWrite）；结果放进 Result，一致后把"已写入"标记与
// 档位存进 Ctx（持 CtlLock 写入）。
static NTSTATUS
HrxDiagEdidWriteHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  HRX_DIAG_EDID     *Staging;
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_SNAPSHOT       Snap;
  NTSTATUS           Status;
  uint32_t           Profile;
  uint32_t           State;
  KIRQL              OldIrql;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, IoGetCurrentIrpStackLocation(Irp), sizeof(HRX_DIAG_EDID), "edid write");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "edid write", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxCheckAdminRequest(Irp);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Status = HrxDiagReadInput32(Irp, Request, "edid write", &Profile);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  if (Profile >= HRX_EDID_PROFILE_COUNT) {
    HrxLogLine(HRX_LOG_WARNING,
               "prop edid write: profile %u, want 0 (1080p first) or 1 (plus 4K) -> STATUS_INVALID_PARAMETER",
               Profile);
    return STATUS_INVALID_PARAMETER;
  }
  Staging = HrxDiagAllocEdid();
  if (Staging == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  Staging->Profile = Profile;

  // 开关为 1 时先拒绝：状态机在管接收控制器，写 EDID 会改掉它正在用的存储。
  if (HrxDiagSwitchBusy(Ctx, "edid write", "prop edid write: switch enabled")) {
    Staging->Result = (uint32_t)STATUS_DEVICE_BUSY;
    RtlCopyMemory(Data, Staging, sizeof(HRX_DIAG_EDID));
    ExFreePoolWithTag(Staging, HRX_DIAG_POOL_TAG);
    Irp->IoStatus.Information = sizeof(HRX_DIAG_EDID);
    return STATUS_SUCCESS;
  }
  if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop edid write: request in flight",
                     "another power/probe/edid/hpd request is running -> STATUS_DEVICE_BUSY");
    Staging->Result = (uint32_t)STATUS_DEVICE_BUSY;
  } else {
    Status = HrxDiagRequireIdle(Ctx, "edid write", &State);
    if (!NT_SUCCESS(Status)) {
      Staging->Result = (uint32_t)Status;
    } else {
      HrxHwSnapshot(Ctx, &Snap);            // 守卫（含"能否访问"）在 HrxHwEdidWrite 内
      Staging->Result = (uint32_t)HrxHwEdidWrite(Ctx, &Snap, Staging->Profile, &Staging->BadOffset);
      if (NT_SUCCESS((NTSTATUS)Staging->Result)) {
        // 一致：记"已写入"与档位（HPD 置位的前提；[HRX-CAP-CTRL] 的"HPD"表）。持 CtlLock 写入。
        KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
        Ctx->EdidWritten = 1u;
        Ctx->EdidActiveProfile = Staging->Profile;
        Ctx->EdidActiveVariant = HRX_EDID_VARIANT_DEFAULT;   // 档位写回到缺省（不是变体）
        KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
      }
    }
    InterlockedExchange(&HrxDiagPowerInFlight, 0);
  }

  RtlCopyMemory(Data, Staging, sizeof(HRX_DIAG_EDID));
  ExFreePoolWithTag(Staging, HRX_DIAG_POOL_TAG);
  Irp->IoStatus.Information = sizeof(HRX_DIAG_EDID);
  return STATUS_SUCCESS;
}

// 撤销 HPD 之后的两次存储核对（[HRX-CAP-CTRL] 的"存储核对与线电平"）：撤销后等
// HRX_EDID_CHECK_REVOKE_EARLY_MS 核对一次（信号源可能还在输出），再等到撤销后
// HRX_EDID_CHECK_REVOKE_LATE_MS 核对一次（信号源已关掉输出）。每次核对之前重读快照交给回读的
// 守卫（"能否访问"）。随后再采一次线电平，SDA 全部 64 次都为低时执行一次 DDC_RESET；
// 返回自动复位的结果，未触发或采样失败时返回成功。持单飞闸调用，PASSIVE_LEVEL。
static NTSTATUS
HrxDiagHpdRevokeChecks (PHRX_DEVICE Ctx, uint32_t Profile)
{
  HRX_SNAPSHOT          Snap;
  HRX_DDC_BUS           Bus;
  HRX_DDC_RESET_RESULT  Reset;
  NTSTATUS              Sample;
  LARGE_INTEGER         Wait;

  PAGED_CODE();
  Wait.QuadPart = -10000LL * (LONGLONG)HRX_EDID_CHECK_REVOKE_EARLY_MS;   // 100 ns 单位，负值为相对间隔
  (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Wait);
  HrxHwSnapshot(Ctx, &Snap);
  (VOID)HrxHwEdidStoreCheck(Ctx, &Snap, Profile, "10 ms after hpd off");
  Wait.QuadPart = -10000LL * (LONGLONG)(HRX_EDID_CHECK_REVOKE_LATE_MS - HRX_EDID_CHECK_REVOKE_EARLY_MS);
  (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Wait);
  HrxHwSnapshot(Ctx, &Snap);
  (VOID)HrxHwEdidStoreCheck(Ctx, &Snap, Profile, "1000 ms after hpd off");

  Sample = HrxHwDdcBusSample(Ctx, &Bus);
  if (!NT_SUCCESS(Sample)) {
    HrxLogLine(HRX_LOG_WARNING,
               "hpd off: SDA not sampled after 1000 ms (status 0x%08X), automatic ddc reset not run", Sample);
    return STATUS_SUCCESS;
  }
  if (!HrxDdcSdaHeldLow(&Bus)) {
    return STATUS_SUCCESS;
  }
  HrxLogLine(HRX_LOG_WARNING,
             "hpd off: SDA still low in %u of %u samples after 1000 ms (scl %u), running ddc reset once",
             Bus.SdaLow, Bus.Samples, Bus.SclLow);
  return HrxHwDdcReset(Ctx, Profile, &Reset);
}

// HPD（GET 带入参）：入参 1 置位、0 撤销（[HRX-CAP-CTRL] 的"HPD"的表）。置位要求 EDID 已写入并
// 核对过，且距最近一次撤销补足 143 ms（不足时等待）；撤销任何时候可以。管理员；要求已上电。
// 置位之前与撤销之后各做存储核对（只写日志，见 HrxDiagHpdRevokeChecks），撤销因此多用约 1 秒。
static NTSTATUS
HrxDiagHpdHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_DIAG_HPD       Staging;
  HRX_SNAPSHOT       Snap;
  HRX_PHY_PLAN       PhyPlan;
  HRX_PHY_RESULT     PhyResult;
  NTSTATUS           Status;
  uint32_t           Value;
  uint32_t           State;
  uint32_t           EdidWritten;
  uint32_t           Profile = 0u;
  KIRQL              OldIrql;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, IoGetCurrentIrpStackLocation(Irp), sizeof(HRX_DIAG_HPD), "hpd");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "hpd", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxCheckAdminRequest(Irp);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Status = HrxDiagReadInput32(Irp, Request, "hpd", &Value);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  if (Value > 1u) {
    HrxLogLine(HRX_LOG_WARNING,
               "prop hpd: request %u, want 0 (revoke) or 1 (assert) -> STATUS_INVALID_PARAMETER", Value);
    return STATUS_INVALID_PARAMETER;
  }

  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_HPD_VERSION;
  Staging.Size = sizeof(HRX_DIAG_HPD);

  // 开关为 1 时先拒绝：状态机在管接收控制器，改 HPD 与它冲突。
  if (HrxDiagSwitchBusy(Ctx, "hpd", "prop hpd: switch enabled")) {
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(HRX_DIAG_HPD);
    return STATUS_SUCCESS;
  }
  if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop hpd: request in flight",
                     "another power/probe/edid/hpd request is running -> STATUS_DEVICE_BUSY");
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
  } else {
    // 置位的前提 EdidWritten 的拷出持 CtlLock（hrx.h 的契约），与本函数末尾 HpdLevel
    // 的拷出一致；本请求与该字段的各写方（EDID 写、下电的撤销 HPD）都经单飞闸互斥，
    // 读出的取值到本次请求结束不会变。
    KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
    EdidWritten = Ctx->EdidWritten;
    Profile = Ctx->EdidActiveProfile;
    KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);

    Status = HrxDiagRequireIdle(Ctx, "hpd", &State);
    if (!NT_SUCCESS(Status)) {
      Staging.Result = (uint32_t)Status;
    } else if (Value == 1u && EdidWritten == 0u) {
      // 置位的前提（"HPD"的表）：已写入并核对过 EDID。撤销没有这一前提。
      HrxLogRejectOnce(HRX_LOG_WARNING, "prop hpd: edid not written",
                       "prop hpd: assert before EDID written -> STATUS_DEVICE_NOT_READY");
      Staging.Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    } else {
      if (Value == 1u) {
        // 置位前距最近一次撤销不足 143 ms 时补足等待（撤销时刻记在 HpdRevokeTime；
        // 上电后从未撤销过时该值为 0，等待由它算出——上电后 HPD 本来就是撤销态）。
        ULONGLONG now = KeQueryInterruptTime();
        ULONGLONG elapsed = now - Ctx->HpdRevokeTime;
        ULONGLONG needMs = 143u;

        if (elapsed < needMs * 10000u) {
          LARGE_INTEGER wait;
          wait.QuadPart = -1 * (LONGLONG)((needMs * 10000u) - elapsed);
          HrxLogLine(HRX_LOG_INFO, "hpd: waiting %llu ms since the last revoke", (ULONG64)((needMs * 10000u - elapsed) / 10000u));
          (VOID)KeDelayExecutionThread(KernelMode, FALSE, &wait);
        }
      }
      HrxHwSnapshot(Ctx, &Snap);            // 守卫（含"能否访问"）在 HrxHwHpdSet 内
      // 存储核对（[HRX-CAP-CTRL] 的"存储核对与线电平"）：置位之前读回比较一次，只写
      // 日志，不改变是否置位——置位的前提仍是写入时的校验一致（EdidWritten）。
      if (Value == 1u) {
        (VOID)HrxHwEdidStoreCheck(Ctx, &Snap, Profile, "before hpd on");
      }
      Staging.Result = (uint32_t)HrxHwHpdSet(Ctx, &Snap, Value);
      if (Value == 1u && NT_SUCCESS((NTSTATUS)Staging.Result)) {
        Ctx->HpdDdcNextSample = 0u;
        Ctx->HpdDdcScheduleActive = 1u;
        // 与厂商 hdmirx_plugin 相同：HPD 置位后紧接着做 PHY 配置。没有 5V 时只保留 HPD，
        // 不把跳过 PHY 当作 HPD 失败；配置已执行但超时或回读失败时把错误返回给调用者。
        // 每一步与每次轮询等待之前先执行已经到期的分时采样，配置不再推迟 50/150/300 ms 三点。
        RtlZeroMemory(&PhyPlan, sizeof(PhyPlan));
        RtlZeroMemory(&PhyResult, sizeof(PhyResult));
        Status = HrxHwPhyConfigure(Ctx, &Snap, &PhyPlan, &PhyResult);
        if (Status == STATUS_DEVICE_NOT_READY) {
          HrxLogLine(HRX_LOG_INFO, "hpd: PHY not configured (5V not present or access not ready), HPD remains asserted");
        } else {
          Staging.Result = (uint32_t)Status;
        }
        HrxHwHpdDdcSamplesRun(Ctx, 1);
        Ctx->HpdDdcScheduleActive = 0u;
      }
      if (Value == 0u && EdidWritten != 0u && NT_SUCCESS((NTSTATUS)Staging.Result)) {
        Status = HrxDiagHpdRevokeChecks(Ctx, Profile);
        if (!NT_SUCCESS(Status)) {
          Staging.Result = (uint32_t)Status;
        }
      }
    }
    InterlockedExchange(&HrxDiagPowerInFlight, 0);
  }
  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  Staging.Level = Ctx->HpdLevel;
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);

  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(HRX_DIAG_HPD);
  return STATUS_SUCCESS;
}

// REPLUG 的处理函数（GET 带入参 8 字节：低电平毫秒 + EDID 变体），出参 HRX_DIAG_REPLUG。
// 高风险并发约定：
// - 由信号线程执行：这里只登记参数（持 CtlLock 写 Pending/InFlight/时刻与序号）、置
//   SigRequestEvent，然后等 ReplugDoneEvent 或 SigExitEvent（带超时）。**不取单飞闸**——信号线程
//   每一轮都要 try-lock 它，handler 持闸等线程会死锁。
// - 开关 HdmiRxEnable 为 1（信号线程在管）时本请求允许；其它改变状态的请求仍照旧被
//   HrxDiagSwitchBusy 拒绝。开关为 0（没有信号线程）时 replug 拒绝并写原因（STATUS_DEVICE_NOT_READY）。
// - 信号线程执行时持单飞闸，从撤销 HPD、等低电平、写 EDID 到置 HPD 期间不做状态机动作；置位后
//   清 Pending、放闸回主循环，由其后各轮记录失锁、重锁与就绪并置完成事件。handler 等到就绪或
//   超时读 shared 时刻（ReadyMs 为 0 表示超时/没有就绪）。
// - 设备停止、移除或进入 D3 时 SigExitEvent 打断 handler 的等待，返回 STATUS_CANCELLED；线程在
//   下一轮按退出请求清 Pending 并置完成事件（事件自动复位，下一次登记前 handler 再清一次）。
// - 同一时刻只允许一个 replug：Pending 或 InFlight 不为 0 时第二个请求返回 STATUS_DEVICE_BUSY
//   （不改参数、不置请求事件）。共享字段的拷入拷出全在 CtlLock 内，等待在锁外。
static NTSTATUS
HrxDiagReplugHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  HRX_DIAG_REPLUG    Staging;
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  NTSTATUS           Status;
  NTSTATUS           WaitStatus;
  uint32_t           LowIn;
  uint32_t           Variant;
  uint32_t           LowMs;
  uint32_t           Manager;
  uint32_t           ThreadRunning;
  uint32_t           Pending;
  uint32_t           Accept;
  uint32_t           Seq;
  uint32_t           InFlight;
  uint32_t           Waited;
  ULONGLONG          Qpc = 0ull;
  KIRQL              OldIrql;
  PVOID              Objects[2];
  LARGE_INTEGER      Timeout;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, IoGetCurrentIrpStackLocation(Irp), sizeof(HRX_DIAG_REPLUG), "replug");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "replug", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxCheckAdminRequest(Irp);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Status = HrxDiagReadInput8(Irp, Request, "replug", &LowIn, &Variant);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  if (Variant >= HRX_EDID_VARIANT_COUNT) {
    HrxLogLine(HRX_LOG_WARNING,
               "prop replug: variant %u, want 0 (EdidProfile) or 1..%u -> STATUS_INVALID_PARAMETER",
               Variant, HRX_EDID_VARIANT_COUNT - 1u);
    return STATUS_INVALID_PARAMETER;
  }
  LowMs = HrxReplugLowMs(LowIn);
  if (LowMs != LowIn) {
    HrxLogLine(HRX_LOG_INFO, "prop replug: low %u ms, using %u ms (range %u..%u)", LowIn, LowMs,
               HRX_REPLUG_LOW_MIN_MS, HRX_REPLUG_LOW_MAX_MS);
  }

  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_REPLUG_VERSION;
  Staging.Size = sizeof(HRX_DIAG_REPLUG);
  Staging.LowMs = LowMs;
  Staging.Variant = Variant;
  Staging.Result = (uint32_t)STATUS_PENDING;

  // 申请受理：开关与线程在、没有另一个 replug。参数在 CtlLock 内登记；这里再看一次是为了
  // 两个 handler 同时通过 HrxReplugAccept 的竞态。
  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  Manager = Ctx->HdmiRxEnable;
  InFlight = Ctx->ReplugInFlight;
  Pending = Ctx->ReplugPending;
  ThreadRunning = (uint32_t)InterlockedCompareExchange(&Ctx->SigThreadRunning, 0, 0);
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
  Accept = HrxReplugAccept(Manager, ThreadRunning, (Pending != 0u || InFlight != 0u) ? 1u : 0u);
  if (Accept != HRX_REPLUG_ACCEPT_OK) {
    switch (Accept) {
    case HRX_REPLUG_ACCEPT_OFF:
      HrxLogLine(HRX_LOG_WARNING, "prop replug: HdmiRxEnable = 0, there is no signal thread to run"
                 " the pulse -> STATUS_DEVICE_NOT_READY");
      Status = STATUS_DEVICE_NOT_READY;
      break;
    case HRX_REPLUG_ACCEPT_NO_THREAD:
      HrxLogLine(HRX_LOG_WARNING, "prop replug: HdmiRxEnable = 1 but the signal thread is not running"
                 " -> STATUS_DEVICE_NOT_READY");
      Status = STATUS_DEVICE_NOT_READY;
      break;
    default:
      HrxLogLine(HRX_LOG_WARNING, "prop replug: another replug is running (Pending %u, InFlight %u)"
                 " -> STATUS_DEVICE_BUSY", Pending, InFlight);
      Status = STATUS_DEVICE_BUSY;
      break;
    }
    Staging.Result = (uint32_t)Status;
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(HRX_DIAG_REPLUG);
    return STATUS_SUCCESS;
  }

  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  if (Ctx->ReplugPending != 0u || Ctx->ReplugInFlight != 0u) {
    // 竞态：另一个 handler 刚登记。改回 BUSY，不改它的参数。
    KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
    HrxLogLine(HRX_LOG_WARNING, "prop replug: another replug registered between the check and the"
               " request -> STATUS_DEVICE_BUSY");
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(HRX_DIAG_REPLUG);
    return STATUS_SUCCESS;
  }
  // 完成事件自动复位；上一次请求若在超时之后才置位，可能还留着，登记前清掉。
  KeClearEvent(&Ctx->ReplugDoneEvent);
  Seq = Ctx->ReplugSeq + 1u;
  Ctx->ReplugSeq = Seq;
  Ctx->ReplugLowMs = LowMs;
  Ctx->ReplugVariant = Variant;
  // KeQueryInterruptTimePrecise 的返回值才是 100 ns 单位的中断时间（出参是 24 MHz QPC 计数）。
  Qpc = KeQueryInterruptTimePrecise(&Qpc);
  Ctx->ReplugStartMs = (uint32_t)(Qpc / 10000ull);
  Ctx->ReplugResult = (uint32_t)STATUS_PENDING;
  Ctx->ReplugRevokeMs = 0u;
  Ctx->ReplugAssertMs = 0u;
  Ctx->ReplugLostMs = 0u;
  Ctx->ReplugRelockMs = 0u;
  Ctx->ReplugReadyMs = 0u;
  Ctx->ReplugGeneration = 0u;
  Ctx->ReplugBlock0 = 0u;
  Ctx->ReplugBlock1 = 0u;
  Ctx->ReplugParseOk = 0u;
  Ctx->ReplugProfile = Ctx->EdidProfile;
  Ctx->ReplugTrack = 0u;
  Ctx->ReplugTrackSeq = Seq;
  Ctx->ReplugPending = 1u;
  Ctx->ReplugInFlight = 1u;
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);

  Staging.Sequence = Seq;
  KeSetEvent(&Ctx->SigRequestEvent, IO_NO_INCREMENT, FALSE);

  // 等就绪（完成事件）或退出/超时。完成事件是自动复位的；退出事件是手动复位的，两个都等，
  // 退出优先（WaitAny 报告下标最小的已置位对象）。等待期间不持任何锁。
  Objects[0] = &Ctx->SigExitEvent;
  Objects[1] = &Ctx->ReplugDoneEvent;
  Timeout.QuadPart = -10000LL * (LONGLONG)HRX_REPLUG_WAIT_MS;
  WaitStatus = KeWaitForMultipleObjects(2, Objects, WaitAny, Executive, KernelMode, FALSE, &Timeout, NULL);

  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  InFlight = Ctx->ReplugInFlight;
  if (WaitStatus == STATUS_WAIT_0) {
    // 退出请求：线程会在下一轮取消并清 Pending。这里不再等，返回取消。
    Ctx->ReplugInFlight = 0u;
    Status = STATUS_CANCELLED;
    HrxLogLine(HRX_LOG_INFO, "prop replug %u: exit requested while waiting for ready -> STATUS_CANCELLED", Seq);
  } else if (WaitStatus == STATUS_TIMEOUT) {
    Waited = HRX_REPLUG_WAIT_MS;
    // 等不到就绪：清 InFlight/Track，也清 Pending 并记超时。下一次请求会把 ReplugSeq 加 1 并
    // 写 ReplugTrackSeq；旧的那次 Run/Track 在写 shared 之前比较序号，不匹配就丢弃，不覆盖新请求。
    Ctx->ReplugInFlight = 0u;
    Ctx->ReplugTrack = 0u;
    Ctx->ReplugPending = 0u;
    Ctx->ReplugResult = (uint32_t)STATUS_IO_TIMEOUT;
    Status = STATUS_IO_TIMEOUT;
    HrxLogLine(HRX_LOG_WARNING,
               "prop replug %u: no ready within %u ms (result 0x%08X, assert %u ms, lost %u ms, relock %u ms)",
               Seq, Waited, Ctx->ReplugResult, Ctx->ReplugAssertMs, Ctx->ReplugLostMs, Ctx->ReplugRelockMs);
  } else {
    Status = (NTSTATUS)Ctx->ReplugResult;
  }
  // 把 shared 时刻与写入核对拷进出参（仍在 CtlLock 内，一次拷完）。
  Staging.Result = (uint32_t)Status;
  Staging.RevokeMs = Ctx->ReplugRevokeMs;
  Staging.AssertMs = Ctx->ReplugAssertMs;
  Staging.LostMs = Ctx->ReplugLostMs;
  Staging.RelockMs = Ctx->ReplugRelockMs;
  Staging.ReadyMs = Ctx->ReplugReadyMs;
  Staging.Sequence = Ctx->ReplugSeq;
  Staging.Generation = Ctx->ReplugGeneration;
  Staging.Block0Checksum = Ctx->ReplugBlock0;
  Staging.Block1Checksum = Ctx->ReplugBlock1;
  Staging.ParseOk = Ctx->ReplugParseOk;
  Staging.Profile = Ctx->ReplugProfile;
  Ctx->ReplugInFlight = 0u;   // 就绪/失败路径由这里清；超时与退出也在这里清
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);

  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(HRX_DIAG_REPLUG);
  return STATUS_SUCCESS;
}

// FIVEV 的读（GET）：10 次采样交给去抖纯函数（HrxFiveVDebounce），带 GPIO 中断计数与
// 是否轮询。只读 GPIO2 的输入寄存器，不写任何寄存器，不进单飞闸。未上电时 Result 为
// STATUS_DEVICE_NOT_READY、Valid 为 0；采样失败（门控关闭、块未映射）时 Result 是该错误、
// Valid 为 0。原因都在驱动日志里。
static NTSTATUS
HrxDiagFiveVHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_FIVEV     Staging;
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  NTSTATUS           Status;
  NTSTATUS           Sample;
  uint32_t           State;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_FIVEV), "fivev");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "fivev", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }

  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_FIVEV_VERSION;
  Staging.Size = sizeof(HRX_DIAG_FIVEV);
  Staging.IrqCount = (uint32_t)InterlockedCompareExchange(&Ctx->FiveVIrqCount, 0, 0);
  Staging.Polling = (Ctx->FiveVConnected != 0) ? 0u : 1u;
  Status = HrxDiagRequireIdle(Ctx, "fivev", &State);
  if (!NT_SUCCESS(Status)) {
    Staging.Result = (uint32_t)Status;
    Staging.Valid = 0u;                    // 未上电：不采样（Present 与 Valid 留 0）
  } else {
    Sample = HrxHwFiveVSample(Ctx, Staging.Sample, &Staging.Valid);
    if (!NT_SUCCESS(Sample) || Staging.Valid == 0u) {
      Staging.Result = (uint32_t)Sample;   // 采样失败：返回值写进 Result，Valid 为 0
      Staging.Valid = 0u;
      Staging.Present = 0u;
    } else {
      Staging.Present = HrxFiveVDebounce(Staging.Sample) ? 1u : 0u;
    }
  }
  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(HRX_DIAG_FIVEV);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// SIGNAL（HRX-CAP-CTRL-SIG；属性号 8）：状态机状态与最近一次的信号描述、原始读数。
// 只读，不要求管理员，任何状态都可以请求。
// =====================================================================================================================

// 当前时刻（毫秒）：与 hrx_signal.c 的 HrxSignalNowMs 同一算法（KeQueryInterruptTimePrecise
// 的返回值，100 ns 单位 ÷ 10000；出参是 24 MHz QPC 计数，不能用），诊断侧自己取——同一个值
// 还要与日志行首的时间戳对齐，不把这个文件静态函数导出。
static uint32_t
HrxDiagNowMs (VOID)
{
  ULONGLONG qpc = 0ull;

  qpc = KeQueryInterruptTimePrecise(&qpc);
  return (uint32_t)(qpc / 10000ull);
}

// SIGNAL 的处理函数（GET，无入参）：开关注册表值、状态机状态、连续失败次数、未锁定原因、
// 进入当前状态以来的毫秒数，以及信号描述、原始读数、三个锁定条件、信号源属性、交叉核对、
// 不支持的原因码与 TMDS 时钟为 0 的毫秒数（后五项都由原始读数与信号描述算出，不访问硬件）。
// - HdmiRxEnable 为 1：信号线程在管，上面的字段与读数在 SigLock 内复制一份（读者复制一份后
//   释放），本请求不访问硬件——线程每 10～20 ms 读一次，读数最多这么旧。
// - 开关为 0：没有信号线程。已上电（IDLE）时持单飞闸做一次 HrxHwSignalRawRead 与
//   HrxSignalDecode（只读，不写接收控制器的任何寄存器、不改状态机），使诊断路径 `hpd on`
//   之后也能读时序；原始读数未读成、未上电或闸被占时 Result 写错误码，读数与解码结果不填。
static NTSTATUS
HrxDiagSignalHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_SIGNAL    Staging;
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_SNAPSHOT       Snap;
  NTSTATUS           Status;
  uint32_t           State;
  uint32_t           StateTime;
  uint32_t           TmdsZeroSince;
  uint32_t           AcrRate;
  HRX_SIGNAL         RawSig;
  KIRQL              OldIrql;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_SIGNAL), "signal");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "signal", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }

  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_SIGNAL_VERSION;
  Staging.Size = sizeof(HRX_DIAG_SIGNAL);
  // 开关在启动设备时读出、之后不变（hrx_driver.c 的 HrxReadSwitches），与 STATE 一样直接读。
  Staging.Managed = Ctx->HdmiRxEnable;

  // 信号线程的一组字段：锁内整体复制，锁外解码与填写出参。
  KeAcquireSpinLock(&Ctx->SigLock, &OldIrql);
  Staging.Signal = Ctx->Signal;
  Staging.Raw = Ctx->SignalRaw;
  Staging.State = Ctx->SignalState;
  Staging.FailCount = Ctx->SignalFailCount;
  Staging.LastReason = Ctx->SignalLastReason;
  StateTime = Ctx->SignalStateTime;
  TmdsZeroSince = Ctx->SignalTmdsZeroSince;
  AcrRate = (Ctx->Audio.Valid != 0u) ? Ctx->Audio.SampleRate : 0u;
  KeReleaseSpinLock(&Ctx->SigLock, OldIrql);

  if (Staging.Managed != 0u) {
    // 状态机在管：进入当前状态的时刻由线程在 hrx_signal.c 里记（毫秒，同一计时基准）。
    // 开关为 1 但启动时的上电失败、线程没建起来时该时刻仍是 0，此时不给毫秒数（留 0）。
    Staging.StateMs = (StateTime != 0u) ? (HrxDiagNowMs() - StateTime) : 0u;
    Staging.TmdsZeroMs = HrxTmdsZeroMs(TmdsZeroSince, HrxDiagNowMs());
    Staging.Result = (uint32_t)STATUS_SUCCESS;
  } else {
    AcrRate = 0u;   // 没有信号线程时音频模块不读 ACR，采样率不核
    // 没有信号线程：State、FailCount、LastReason 与 StateMs 没有意义，保持 0（State 的 0 是 IDLE）。
    if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
      HrxLogRejectOnce(HRX_LOG_WARNING, "prop signal: request in flight",
                       "prop signal: another power/probe/edid/hpd/phy request is running"
                       " -> STATUS_DEVICE_BUSY");
      Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
    } else {
      Status = HrxDiagRequireIdle(Ctx, "signal", &State);
      if (!NT_SUCCESS(Status)) {
        Staging.Result = (uint32_t)Status;
      } else {
        HrxHwSnapshot(Ctx, &Snap);          // 守卫（含"能否访问"）在 HrxHwSignalRawRead 内
        Status = HrxHwSignalRawRead(Ctx, &Snap, &Staging.Raw);
        if (!NT_SUCCESS(Status)) {
          // 守卫已在 hrx_hw.c 写出原因（对象与判定的读数）；这里补一行本属性的处置。
          HrxLogRejectOnce(HRX_LOG_WARNING, "prop signal: raw read",
                           "prop signal: signal raw read failed (status 0x%08X), no timing decoded",
                           (uint32_t)Status);
          RtlZeroMemory(&Staging.Raw, sizeof(Staging.Raw));   // 未读成时读数不给出
          Staging.Result = (uint32_t)Status;
        } else {
          // 由这一次的读数算出信号描述；不改状态机、不写寄存器。
          HrxSignalDecode(&Staging.Raw, &Staging.Signal);
          Staging.Fresh = 1u;
          Staging.Result = (uint32_t)STATUS_SUCCESS;
        }
      }
      InterlockedExchange(&HrxDiagPowerInFlight, 0);
    }
  }

  // 三个锁定条件、信号源属性与交叉核对由原始读数算出（开关为 1 时是线程最近一次的读数，开关为 0 时是
  // 本次的读数）。交叉核对与 hrx_signal.c 的就绪结论同一口径：状态机在管时只在 LOCKED 核；开关为 0 时
  // 按本次读数的三个锁定条件。不支持的原因码按出参里的信号描述算，未锁定时为 0。
  HrxSignalLockCondition(&Staging.Raw, &Staging.Lock);
  HrxSignalSourceDecode(&Staging.Raw, &Staging.Source);
  HrxSignalDecode(&Staging.Raw, &RawSig);
  if (Staging.Managed != 0u && Staging.State != HRX_SIG_STATE_LOCKED) {
    RawSig.Locked = 0u;
  }
  HrxSignalCrossCheck(&RawSig, &Staging.Source, AcrRate, &Staging.Xchk);
  Staging.Unsupported = (Staging.Signal.Locked != 0u) ? HrxSignalUnsupported(&Staging.Signal) : HRX_UNSUPPORTED_NONE;
  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(Staging);
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// FRAME（HRX-CAP-FDMA；属性号 9）：模式 0 只读缓冲环的计数与缓冲池布局，模式 1 导出一帧写成
// 文件。模式 0 不访问接收控制器，不需要管理员；模式 1 要管理员，接收控制器一侧的访问全部经
// hrx_dma.c 的 HrxDmaStart / HrxDmaDiagRegsRead / HrxDmaStop（单飞闸与"能否访问"的守卫都在
// 它们内部）。
// =====================================================================================================================

// 模式 1 等第一个完成帧的上限（毫秒）。开始后的前 6 次事件由缓冲状态机跳过（frame-dma/
// [HRX-CAP-FDMA] 的"缓冲状态机"），这里等第一次出现"完成"块。
#define HRX_DIAG_FRAME_WAIT_MS 2000u

// 把缓冲环的计数、事件计数与缓冲池的布局拷进出参（持 RingLock，与 DPC、"取帧""归还"互斥；
// 布局与块数是缓冲池的现状——最近一次"开始"分出的块，没有分配过缓冲时布局字段保持 0）。
// 一并拷出设备上下文记的转换耗时；STOP 后仍保留，下一次成功 ACQUIRE 才清零。
static VOID
HrxDiagFrameFillRing (PHRX_DEVICE Ctx, HRX_DIAG_FRAME *Out)
{
  KIRQL    OldIrql;
  uint32_t i;

  KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
  Out->LineFlagCount = Ctx->Ring.LineFlagCount;
  Out->DmaIdleCount = Ctx->Ring.DmaIdleCount;
  Out->Dropped = Ctx->Ring.Dropped;
  Out->Overwrite = Ctx->Ring.Overwrite;
  Out->FifoOverflow = Ctx->Ring.FifoOverflow;
  Out->FifoUnderflow = Ctx->Ring.FifoUnderflow;
  Out->BusError = Ctx->Ring.BusError;
  Out->LockLost = Ctx->Ring.LockLost;
  Out->CompletedFrames = Ctx->Ring.CompletedFrames;
  Out->Blocks = Ctx->BufCount;
  if (Ctx->BufCount != 0u) {
    Out->Width = Ctx->DmaLayout.Width;
    Out->Height = Ctx->DmaLayout.Height;
    Out->StoreFormat = Ctx->DmaLayout.StoreFormat;
    Out->YStride = Ctx->DmaLayout.YStride;
    Out->UvOffset = Ctx->DmaLayout.UvOffset;
    Out->UvStride = Ctx->DmaLayout.UvStride;
    Out->UvRows = Ctx->DmaLayout.UvRows;
    Out->BufferBytes = Ctx->DmaLayout.BufferBytes;
  }
  Out->ConvAvgUs = HrxPinStageTimingAvgUs(&Ctx->ConvTiming);
  Out->ConvMaxUs = Ctx->ConvTiming.MaxUs;
  Out->CacheAvgUs = HrxPinStageTimingAvgUs(&Ctx->CacheTiming);
  Out->CacheMaxUs = Ctx->CacheTiming.MaxUs;
  Out->WaitAvgUs = HrxPinStageTimingAvgUs(&Ctx->WaitTiming);
  Out->WaitMaxUs = Ctx->WaitTiming.MaxUs;
  Out->SchedAvgUs = HrxPinStageTimingAvgUs(&Ctx->SchedTiming);
  Out->SchedMaxUs = Ctx->SchedTiming.MaxUs;
  Out->StageSamples = Ctx->ConvTiming.Count;
  for (i = 0u; i < HRX_DIAG_FRAME_HIST_BINS; i++) {
    Out->ConvHist[i] = Ctx->ConvTiming.Bins[i];
    Out->CacheHist[i] = Ctx->CacheTiming.Bins[i];
    Out->WaitHist[i] = Ctx->WaitTiming.Bins[i];
  }
  KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
}

// 把一段缓冲写成 C:\rock5t\hdmirx\frames\<FileName>（目录不存在时建）。内核句柄（OBJ_KERNEL_HANDLE），
// PASSIVE_LEVEL；写之前先把日志落盘（[HRX-CAP] 的"日志与拒绝原因"：这些文件访问出错时的
// 现场留在落盘的日志里）。失败写一行原因（对象与状态码）并返回它。Tag 是日志里的简称（frame、nv12…）。
static NTSTATUS
HrxDiagFrameWriteName (const WCHAR *FileName, const CHAR *Tag, const void *Buf, ULONG Bytes, ULONG64 Sequence)
{
  UNICODE_STRING   Name;
  OBJECT_ATTRIBUTES Attr;
  IO_STATUS_BLOCK  IoSb;
  HANDLE           Handle;
  WCHAR            NtPath[HRX_DIAG_FRAME_PATH_WCHARS + 40];
  NTSTATUS         Status;

  PAGED_CODE();
  HrxLogPersist();
  RtlStringCbPrintfW(NtPath, sizeof(NtPath), L"\\??\\C:\\rock5t\\hdmirx\\frames\\%ws", FileName);

  // 目录不存在时建（FILE_OPEN_IF，已存在时只打开）。
  RtlInitUnicodeString(&Name, L"\\??\\C:\\rock5t\\hdmirx\\frames");
  InitializeObjectAttributes(&Attr, &Name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
  Status = ZwCreateFile(&Handle, FILE_LIST_DIRECTORY | SYNCHRONIZE, &Attr, &IoSb, NULL,
                        FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        FILE_OPEN_IF, FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
  if (!NT_SUCCESS(Status)) {
    HrxLogLine(HRX_LOG_WARNING, "frame export: cannot create C:\\rock5t\\hdmirx\\frames (status 0x%08X)", Status);
    return Status;
  }
  ZwClose(Handle);

  RtlInitUnicodeString(&Name, NtPath);
  InitializeObjectAttributes(&Attr, &Name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
  Status = ZwCreateFile(&Handle, GENERIC_WRITE | SYNCHRONIZE, &Attr, &IoSb, NULL,
                        FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ, FILE_OVERWRITE_IF,
                        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
  if (!NT_SUCCESS(Status)) {
    HrxLogLine(HRX_LOG_WARNING, "frame export: cannot create %s (status 0x%08X)", Tag, Status);
    return Status;
  }
  Status = ZwWriteFile(Handle, NULL, NULL, NULL, &IoSb, (PVOID)Buf, Bytes, NULL, NULL);
  if (!NT_SUCCESS(Status)) {
    HrxLogLine(HRX_LOG_WARNING, "frame export: write of %s stopped after %lu bytes (status 0x%08X)",
               Tag, (ULONG)IoSb.Information, Status);
  } else if (IoSb.Information != (ULONG_PTR)Bytes) {
    Status = STATUS_DEVICE_DATA_ERROR;
    HrxLogLine(HRX_LOG_WARNING, "frame export: %s kept %lu of %lu bytes (status 0x%08X)",
               Tag, (ULONG)IoSb.Information, Bytes, Status);
  }
  ZwClose(Handle);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  HrxLogLine(HRX_LOG_INFO, "frame: exported %s (%lu bytes, sequence %llu)", Tag, Bytes, Sequence);
  return STATUS_SUCCESS;
}

// 把取到的整块缓冲写成 frame-<序号>.bin（模式 1、2 的原始块）。成功把 Win32 形式的路径填进 FilePath。
static NTSTATUS
HrxDiagFrameWriteFile (PHRX_DEVICE Ctx, ULONG Block, ULONG64 Sequence, uint16_t *FilePath)
{
  WCHAR    WinPath[HRX_DIAG_FRAME_PATH_WCHARS];
  WCHAR    Name[64];
  NTSTATUS Status;

  PAGED_CODE();
  RtlStringCbPrintfW(Name, sizeof(Name), L"frame-%llu.bin", Sequence);
  RtlStringCbPrintfW(WinPath, sizeof(WinPath), L"C:\\rock5t\\hdmirx\\frames\\frame-%llu.bin", Sequence);
  HrxDmaCacheSyncForCpu(Ctx, Block);
  Status = HrxDiagFrameWriteName(Name, "frame", Ctx->Bufs[Block].Virtual, Ctx->Bufs[Block].Bytes, Sequence);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  RtlCopyMemory(FilePath, WinPath, sizeof(WinPath));
  return STATUS_SUCCESS;
}

// 把一段用 hrx_conv.c 算出的转换结果写成给定的 frame-<序号><后缀>.bin（模式 2）。失败写一行原因并返回它。
static NTSTATUS
HrxDiagFrameWriteExtra (ULONG64 Sequence, const WCHAR *FileName, const CHAR *Tag,
                        const void *Buf, ULONG Bytes)
{
  PAGED_CODE();
  return HrxDiagFrameWriteName(FileName, Tag, Buf, Bytes, Sequence);
}

// 模式 2 的画面判读与转换对照：对第一块数毒值残留、算覆盖率/行相关/越界/网格哈希，对两块比像素差异；
// 源是 BGR24 时用 hrx_conv.c 生成 NV12、YUY2、RGB32 三份并写文件（调用方已 HrxDmaStart 打开 DMA、持占用
// 凭据、已取到块）。返回转换或写文件的第一个失败状态码；毒值残留与画面差异由主机按读数判，不在驱动里判 FAIL。
static NTSTATUS
HrxDiagFrameMeasure (PHRX_DEVICE Ctx, HRX_DIAG_FRAME *Out, ULONG BlockA, const HRX_RING_TAKEN *TakenA,
                     int BlockB, const HRX_RING_TAKEN *TakenB)
{
  HRX_FRAME_LAYOUT layout;
  HRX_SIGNAL       sig;
  HRX_CONV_PLAN    plan;
  const uint8_t   *bufA;
  const uint8_t   *bufB = NULL;
  ULONG            bytesA;
  KIRQL            OldIrql;
  NTSTATUS         Status = STATUS_SUCCESS;
  NTSTATUS         FirstFail = STATUS_SUCCESS;
  uint32_t         rows[HRX_FRAME_POISON_ROW_COUNT];
  uint32_t         ny;
  uint32_t         nu;
  uint32_t         k;
  uint32_t         mapBytes;
  uint32_t         *map;
  PVOID            dst;
  WCHAR            name[64];
  static const uint32_t Fmt[3] = { HRX_CONV_OUT_NV12, HRX_CONV_OUT_YUY2, HRX_CONV_OUT_RGB32 };
  static const CHAR    *Tag[3] = { "nv12", "yuy2", "rgb32" };

  PAGED_CODE();
  KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
  layout = Ctx->DmaLayout;
  KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
  bufA = (const uint8_t *)Ctx->Bufs[BlockA].Virtual;
  bytesA = Ctx->Bufs[BlockA].Bytes;
  HrxDmaCacheSyncForCpu(Ctx, BlockA);
  if (BlockB >= 0) {
    bufB = (const uint8_t *)Ctx->Bufs[BlockB].Virtual;
    HrxDmaCacheSyncForCpu(Ctx, (ULONG)BlockB);
    Out->NextSequence = TakenB->Sequence;
    Out->NextIsrTime = TakenB->IsrTime;
    Out->CompareDiffPermille = HrxFrameCompare(bufA, bufB, bytesA, &layout);
    Out->CompareMoving = (Out->CompareDiffPermille != 0u) ? 1u : 0u;
  }

  // 毒值：首、中、末行分别数，出参按行给出，工具据此定位（obj=block<B>.plane<P>.row<R>）。
  if (layout.Height != 0u && bytesA != 0u) {
    Out->PoisonBytes = HrxFramePoisonBytes(&layout);
    ny = HrxFramePoisonRows(layout.Height, rows);
    nu = (layout.UvRows != 0u) ? HrxFramePoisonRows(layout.UvRows, rows) : 0u;
    Out->PoisonRowsChecked = ny + nu;
    Out->PoisonY0 = HrxFramePoisonRowLeft(bufA, bytesA, &layout, 0u, 0u);
    Out->PoisonYMid = HrxFramePoisonRowLeft(bufA, bytesA, &layout, 0u, layout.Height / 2u);
    Out->PoisonYLast = HrxFramePoisonRowLeft(bufA, bytesA, &layout, 0u, layout.Height - 1u);
    if (layout.UvRows != 0u) {
      Out->PoisonU0 = HrxFramePoisonRowLeft(bufA, bytesA, &layout, 1u, 0u);
      Out->PoisonUMid = HrxFramePoisonRowLeft(bufA, bytesA, &layout, 1u, layout.UvRows / 2u);
      Out->PoisonULast = HrxFramePoisonRowLeft(bufA, bytesA, &layout, 1u, layout.UvRows - 1u);
    }
  }
  Out->CoveragePermille = HrxFrameCoverage(bufA, bytesA, &layout);
  Out->RowOffset = HrxFrameRowOffset(bufA, bytesA, &layout, &Out->RowDiffPermille);
  Out->RangeOutPermille = HrxFrameRangeOut(bufA, bytesA, &layout);
  Out->GridHash = HrxFrameGridHash(bufA, bytesA, &layout);

  // 转换对照需要一块目标缓冲（三份格式里 RGB32 最大：4 × 宽 × 高）。源不是 BGR24 时不做（工具判 SKIP）。
  // 分配不到时也判 SKIP：CompareFiles 为 0，原因写日志，不把能力不足算作驱动缺陷。
  if (layout.StoreFormat != 0u || layout.Width == 0u || layout.Height == 0u) {
    return FirstFail;
  }
  dst = ExAllocatePool2(POOL_FLAG_NON_PAGED, (SIZE_T)layout.Width * 4u * (SIZE_T)layout.Height,
                        HRX_DIAG_POOL_TAG);
  if (dst == NULL) {
    HrxLogLine(HRX_LOG_WARNING, "frame compare: no conversion buffer (%lu bytes), conversion check skipped",
               (ULONG)((SIZE_T)layout.Width * 4u * (SIZE_T)layout.Height));
    return FirstFail;
  }
  mapBytes = HrxPinMapBytes(layout.Width, layout.Height);
  map = (uint32_t *)ExAllocatePool2(POOL_FLAG_NON_PAGED, mapBytes, HRX_DIAG_POOL_TAG);
  if (map == NULL) {
    HrxLogLine(HRX_LOG_WARNING, "frame compare: no map buffer (%lu bytes), conversion check skipped", mapBytes);
    ExFreePoolWithTag(dst, HRX_DIAG_POOL_TAG);
    return FirstFail;
  }
  KeAcquireSpinLock(&Ctx->SigLock, &OldIrql);
  sig = Ctx->Signal;
  KeReleaseSpinLock(&Ctx->SigLock, OldIrql);
  Out->ChromaStandard = sig.ChromaStandard;
  Out->QuantRange = sig.QuantRange;
  for (k = 0u; k < 3u; k++) {
    uint32_t stride = HrxPinStride(0, Fmt[k], layout.Width);
    uint32_t size;
    uint32_t reason;

    if (stride == 0u) {
      continue;
    }
    size = stride * layout.Height;
    if (Fmt[k] == HRX_CONV_OUT_NV12) {
      size += stride * (layout.Height / 2u);
    }
    reason = HrxConvPlanInit(&plan, &sig, &layout, Fmt[k], layout.Width, layout.Height, stride,
                             (Fmt[k] == HRX_CONV_OUT_RGB32) ? 1u : 0u, map, mapBytes);
    if (reason != HRX_CONV_OK) {
      HrxLogLine(HRX_LOG_WARNING, "frame compare: plan %s failed (reason %u), this format is not exported",
                 Tag[k], reason);
      continue;
    }
    HrxConvFrame(&plan, bufA, NULL, dst);
    if (size > Out->CompareBytes) {
      Out->CompareBytes = size;
    }
    RtlStringCbPrintfW(name, sizeof(name), (k == 0u) ? L"frame-%llu-nv12.bin" :
                       ((k == 1u) ? L"frame-%llu-yuy2.bin" : L"frame-%llu-rgb32.bin"), TakenA->Sequence);
    Status = HrxDiagFrameWriteExtra(TakenA->Sequence, name, Tag[k], dst, size);
    if (NT_SUCCESS(Status)) {
      Out->CompareFiles++;
    } else if (NT_SUCCESS(FirstFail)) {
      FirstFail = Status;
    }
  }
  ExFreePoolWithTag(map, HRX_DIAG_POOL_TAG);
  ExFreePoolWithTag(dst, HRX_DIAG_POOL_TAG);
  return FirstFail;
}

// FRAME 的处理函数（GET 带入参）：入参 4 字节模式（0 只读计数；1 导出一帧；2 导出并对照转换），出参 HRX_DIAG_FRAME。
// 检查顺序：GET 标志与出参缓冲（HrxDiagCheckGet）、设备上下文、入参模式，然后按模式分派。
// 模式 1 的每一步失败把第一个失败的状态码放进 Result 并写一行原因，属性请求本身成功；计数在
// 收尾时按 RingLock 拷出，包含导出期间的变化。
static NTSTATUS
HrxDiagFrameHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_FRAME     Staging;
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_RING_TAKEN     TakenA;
  HRX_RING_TAKEN     TakenB;
  LARGE_INTEGER      Wait;
  ULONGLONG          Deadline;
  ULONGLONG          Now;
  ULONGLONG          DoneCount;
  ULONGLONG          DropCount;
  KIRQL              OldIrql;
  NTSTATUS           Status;
  uint64_t           Token;
  uint64_t           Owner;
  uint32_t           Mode;
  uint32_t           Regs[6];
  uint32_t           Releasing;
  uint32_t           Claimed;
  uint32_t           StopDone;
  int                BlockA;
  int                BlockB;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_FRAME), "frame");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "frame", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxDiagReadInput32(Irp, Request, "frame", &Mode);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  if (Mode > 2u) {
    HrxLogLine(HRX_LOG_WARNING, "prop frame: mode %u, want 0 (counters), 1 (export one frame) or"
                                " 2 (export and compare conversions) -> STATUS_INVALID_PARAMETER", Mode);
    return STATUS_INVALID_PARAMETER;
  }

  // 代号变化时更新设备接口的缓存（[HRX-CAP-AVS] 的"数据范围"）：FRAME 的处理函数是
  // 三个触发点之一（另两个是引脚处理函数与 1 秒周期的检查，hrx_filter.c），判定在
  // HrxFilterCacheUpdateQueue 内部——信号代号与已更新的代号相同就什么都不做。
  HrxFilterCacheUpdateQueue(Ctx);

  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_FRAME_VERSION;
  Staging.Size = sizeof(HRX_DIAG_FRAME);
  Staging.Mode = Mode;

  if (Mode == 0u) {
    // 模式 0：只读计数与缓冲池现状（不访问接收控制器，不需要管理员）；六个寄存器读数保持 0。
    HrxDiagFrameFillRing(Ctx, &Staging);
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(Staging);
    return STATUS_SUCCESS;
  }

  // 模式 1：管理员（与 POWER、PROBE 同一条检查）。
  Status = HrxCheckAdminRequest(Irp);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  // 领取 DMA 占用凭据（[HRX-CAP-AVS] 的"引脚与帧交付"的占用序列）：占用者有两类——采集
  // 引脚与 FRAME 导出，按同一规则领、放。引脚从领到凭据到 STOP 之后才登记与清 RunningPin，
  // 凭据已覆盖"引脚在运行"，因此不再读 RunningPin。领不到时本请求的结果为 STATUS_DEVICE_BUSY：
  // 采集引脚与导出不能同时写缓冲。
  Token = 0ull;
  KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
  Releasing = Ctx->DmaResourceRelease;
  Claimed = HrxPinDmaClaimGated(&Ctx->DmaOwnerToken, &Ctx->DmaClaimSerial, &Token, Releasing);
  Owner = Ctx->DmaOwnerToken;
  KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
  if (Claimed == 0u) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "frame export: pin running",
                     "frame export: the frame DMA owner token %llu is held (a capture pin or"
                     " another export), resource release %u -> STATUS_DEVICE_BUSY,"
                     " no frame exported",
                     (ULONG64)Owner, Releasing);
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
    HrxDiagFrameFillRing(Ctx, &Staging);
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(Staging);
    return STATUS_SUCCESS;
  }
  // 凭据已领到：此后每一个出口都经过函数末尾的释放。
  StopDone = 1u;

  Status = HrxDmaStart(Ctx);
  if (!NT_SUCCESS(Status)) {
    // 原因行已由 HrxDmaStart 写出（适配器、中断、闸、布局、缓冲池各失败点）；这里记本属性的处置。
    // 本请求没有打开 DMA，末尾按 StopDone 直接放凭据。
    HrxLogRejectOnce(HRX_LOG_WARNING, "frame export: start",
                     "frame export: the frame DMA start failed (status 0x%08X), see the dma: lines above",
                     Status);
    Staging.Result = (uint32_t)Status;
    goto ReleaseClaim;
  }
  if (InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0) == 0) {
    // "开始"成功但没有打开（开关为 0、信号未锁定或不受支持，[HRX-CAP-FDMA] 的"配置与
    // 开始"）：导不出帧，结果为 STATUS_DEVICE_NOT_READY。DMA 没有被本请求打开，同样直接放凭据。
    HrxLogRejectOnce(HRX_LOG_WARNING, "frame export: not open",
                     "frame export: the frame DMA did not open (the switch is 0 or the signal is not"
                     " locked/supported) -> STATUS_DEVICE_NOT_READY, no frame exported");
    Staging.Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    goto ReleaseClaim;
  }

  // "开始"后的寄存器读回（DMA 还开着；单飞闸与"能否访问"的守卫在 HrxDmaDiagRegsRead，
  // 没读成时读数保持 0，原因行在它内部）。
  if (NT_SUCCESS(HrxDmaDiagRegsRead(Ctx, Regs))) {
    Staging.DmaConfig1 = Regs[0];
    Staging.DmaConfig4 = Regs[1];
    Staging.DmaConfig6 = Regs[2];
    Staging.DmaConfig7 = Regs[3];
    Staging.DmaStatus1 = Regs[4];
    Staging.DmaStatus10 = Regs[5];
  }

  // 等第一块完成帧，最多 2 秒；模式 2 在同一时限内再等第二块。经统一入口取序号最新的一块，
  // 活动复制计数覆盖写文件与对照全过程，其余完成块由 HrxRingTake 计丢帧。
  Deadline = KeQueryInterruptTime() + (ULONGLONG)HRX_DIAG_FRAME_WAIT_MS * 10000ull;
  BlockA = -1;
  BlockB = -1;
  for (;;) {
    int Block;

    KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
    Block = HrxDmaRingTake(Ctx, (BlockA < 0) ? &TakenA : &TakenB);
    DoneCount = Ctx->Ring.CompletedFrames;   // 锁内拷出：超时的日志行不在锁外读环计数
    DropCount = Ctx->Ring.Dropped;
    KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
    if (Block >= 0) {
      if (BlockA < 0) {
        BlockA = Block;
      } else {
        BlockB = Block;
      }
      if (BlockA >= 0 && (Mode == 1u || BlockB >= 0)) {
        break;
      }
    }
    Now = KeQueryInterruptTime();
    if (Now >= Deadline) {
      if (BlockA < 0) {
        HrxLogLine(HRX_LOG_WARNING,
                   "frame export: no completed frame within %u ms (completed frames %llu, dropped %llu)",
                   HRX_DIAG_FRAME_WAIT_MS,
                   DoneCount, DropCount);
        Staging.Result = (uint32_t)STATUS_IO_TIMEOUT;
      } else {
        HrxLogLine(HRX_LOG_WARNING,
                   "frame compare: no second completed frame within %u ms (completed frames %llu,"
                   " dropped %llu), the conversion check is skipped",
                   HRX_DIAG_FRAME_WAIT_MS, DoneCount, DropCount);
      }
      break;
    }
    Wait.QuadPart = -(LONGLONG)(Deadline - Now);
    (VOID)KeWaitForSingleObject(&Ctx->DmaFrameReady, Executive, KernelMode, FALSE, &Wait);
  }

  if (BlockA >= 0) {
    Staging.FrameSequence = TakenA.Sequence;
    Staging.FrameIsrTime = TakenA.IsrTime;
    // 模式 2：先判读与转换（块在"复制中"，缓存已失效），再把原始块写成文件。
    if (Mode == 2u) {
      Status = HrxDiagFrameMeasure(Ctx, &Staging, (ULONG)BlockA, &TakenA, BlockB, &TakenB);
      if (!NT_SUCCESS(Status) && NT_SUCCESS((NTSTATUS)Staging.Result)) {
        Staging.Result = (uint32_t)Status;
      }
    }
    // 把整块缓冲写成文件（目录不存在时建；写之前日志落盘），失败写一行原因。无论成败都归还：
    // "复制中"的块不归还就一直占着（[HRX-CAP-FDMA] 的"取帧"）。
    Status = HrxDiagFrameWriteFile(Ctx, (ULONG)BlockA, TakenA.Sequence, Staging.FilePath);
    if (!NT_SUCCESS(Status) && NT_SUCCESS((NTSTATUS)Staging.Result)) {
      Staging.Result = (uint32_t)Status;
    }
    KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
    HrxDmaRingReturn(Ctx, (uint32_t)BlockA);
    if (BlockB >= 0) {
      HrxDmaRingReturn(Ctx, (uint32_t)BlockB);
    }
    KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
  }

  // 停止 DMA（导出成败都停；"停止"没有打开过 DMA 时直接成功）。取不到闸等失败时保留 Result
  // 里的第一个失败，并保留占用凭据（与引脚 STOP 相同的处置：停止失败说明 DMA 可能还开着，
  // 不能让别人接手）。
  Status = HrxDmaStop(Ctx);
  if (!NT_SUCCESS(Status) && NT_SUCCESS((NTSTATUS)Staging.Result)) {
    Staging.Result = (uint32_t)Status;
  }
  StopDone = NT_SUCCESS(Status) ? 1u : 0u;

ReleaseClaim:
  // 放凭据：只在这里放，"开始"失败、没打开与正常结束都经过它。持 RingLock 调纯函数，
  // StopDone 为 0 时保留凭据并在放锁之后写一行原因。
  KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
  HrxPinDmaRelease(&Ctx->DmaOwnerToken, Token, StopDone);
  KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
  if (StopDone == 0u) {
    HrxLogLine(HRX_LOG_WARNING,
               "frame export: kept frame DMA owner token %llu (dma stop status 0x%08X);"
               " new capture is refused until a later stop or the device resource release succeeds",
               (ULONG64)Token, Status);
  }

  HrxDiagFrameFillRing(Ctx, &Staging);
  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(Staging);
  return STATUS_SUCCESS;
}

// AUDIO 的处理函数（GET，无入参）：接收控制器音频的最近一次读数（HRX-CAP-AUD-SRC）。
// 只读、不需要管理员、不访问硬件：SigLock 内整体复制 hrx.h 的 HRX_AUDIO，TuneAgeMs 由最近
// 一次微调的时刻算出（与信号线程同计时基准）。没有信号线程或尚未开过音频时各字段为 0
// （Valid 为 0）。本属性没有拒绝路径，Result 恒为 0。
static NTSTATUS
HrxDiagAudioHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_AUDIO     Staging;
  HRX_AUDIO          Aud;
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  NTSTATUS           Status;
  uint32_t           TuneMs;
  KIRQL              OldIrql;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_AUDIO), "audio");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "audio", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }

  KeAcquireSpinLock(&Ctx->SigLock, &OldIrql);
  Aud = Ctx->Audio;
  KeReleaseSpinLock(&Ctx->SigLock, OldIrql);

  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_AUDIO_VERSION;
  Staging.Size = sizeof(HRX_DIAG_AUDIO);
  Staging.Result = (uint32_t)STATUS_SUCCESS;
  Staging.Valid = Aud.Valid;
  Staging.SampleRate = Aud.SampleRate;
  Staging.AcrN = Aud.AcrN;
  Staging.AcrCts = Aud.AcrCts;
  Staging.TmdsHz = Aud.TmdsHz;
  Staging.AupllHz = Aud.AupllHz;
  Staging.Clksel138Write = Aud.Clksel138Write;
  Staging.Clksel138Read = Aud.Clksel138Read;
  Staging.Clksel139Write = Aud.Clksel139Write;
  Staging.Clksel139Read = Aud.Clksel139Read;
  Staging.Clksel140Write = Aud.Clksel140Write;
  Staging.Clksel140Read = Aud.Clksel140Read;
  Staging.Clkgate61Write = Aud.Clkgate61Write;
  Staging.Clkgate61Read = Aud.Clkgate61Read;
  Staging.FifoLevel = Aud.FifoLevel;
  Staging.OvfCount = Aud.OvfCount;
  Staging.UnfCount = Aud.UnfCount;
  Staging.ResetCount = Aud.ResetCount;
  Staging.Ppm = Aud.Ppm;
  TuneMs = Aud.LastTuneMs;
  Staging.TuneAgeMs = (TuneMs != 0u) ? (HrxDiagNowMs() - TuneMs) : 0u;
  Staging.AudioGeneration = Aud.AudioGeneration;
  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(Staging);
  return STATUS_SUCCESS;
}

// READY 的处理函数（GET，无入参）：就绪结论与最近一秒的交帧读数（hrx_diag.h 的 HRX_DIAG_READY）。
// 只读、不需要管理员、不访问硬件。结论由信号线程每一轮末尾更新（hrx_signal.c 的 HrxReadyUpdate）；
// 没有信号线程时是启动设备时写下的那一条（例如开关为 0）。本属性没有拒绝路径，Result 恒为 0。
// 两个代号、事件总数与驱动计数与结论在同一次持 SigLock 里拷出。
static NTSTATUS
HrxDiagReadyHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION   Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_READY       Staging;
  HRX_PIN_RATE_REPORT  Rate;
  PHRX_DEVICE          Ctx;
  PKSDEVICE            KsDev;
  NTSTATUS             Status;
  ULONGLONG            RateTime;
  ULONG64              Qpc;
  KIRQL                OldIrql;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_READY), "ready");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "ready", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_READY_VERSION;
  Staging.Size = sizeof(HRX_DIAG_READY);
  Staging.Result = (uint32_t)STATUS_SUCCESS;
  KeAcquireSpinLock(&Ctx->SigLock, &OldIrql);
  Staging.Code = Ctx->ReadyCode;
  Staging.Video = Ctx->ReadyVideo;
  Staging.Audio = Ctx->ReadyAudio;
  RtlCopyMemory(Staging.Text, Ctx->ReadyText, sizeof(Staging.Text));
  Staging.Generation = Ctx->Signal.Generation;
  Staging.AudioGeneration = Ctx->Audio.AudioGeneration;
  Staging.EventTotal = Ctx->SigEvents.Total;
  Staging.Count = Ctx->SigCount;
  KeReleaseSpinLock(&Ctx->SigLock, OldIrql);
  (VOID)HrxDebugQuery(Ctx, &Staging.DebugRemainingMs);
  Staging.Text[sizeof(Staging.Text) - 1u] = '\0';
  KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
  Rate = Ctx->RateLastSecond;
  RateTime = Ctx->RateLastSecondTime;
  KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
  if (RateTime == 0ull) {
    Staging.RateAgeMs = HRX_DIAG_READY_RATE_NONE;
  } else {
    Staging.RateCentiFps = Rate.CentiFps;
    Staging.RateInput = (uint32_t)Rate.Input;
    Staging.RateConvMaxUs = Rate.ConvMaxUs;
    Staging.RateDropped = (uint32_t)Rate.Dropped;
    Staging.RateFifoOverflow = (uint32_t)Rate.FifoOverflow;
    // 结算时刻是精确中断时间，这里同样取精确的，经 HrxIntTimeAgeMs 求差（不会折成接近 2^32 的数）。
    Staging.RateAgeMs = HrxIntTimeAgeMs(KeQueryInterruptTimePrecise(&Qpc), RateTime);
  }
  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(Staging);
  return STATUS_SUCCESS;
}

// EVENTS 的处理函数（GET，无入参）：驱动计数与最近 32 次状态转换（hrx_diag.h 的 HRX_DIAG_EVENTS）。
// 只读、不需要管理员、不访问硬件：环与计数持 SigLock 拷进非分页的暂存区，锁外按从旧到新排好再
// 拷进出参。出参 2192 字节，不放在内核栈上。本属性没有拒绝路径，Result 恒为 0（暂存区分配失败时
// 属性请求返回 STATUS_INSUFFICIENT_RESOURCES）。
static NTSTATUS
HrxDiagEventsHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION   Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_EVENTS     *Staging;
  HRX_SIG_EVENT_RING  *Ring;
  const HRX_SIG_EVENT *Item;
  PHRX_DEVICE          Ctx;
  PKSDEVICE            KsDev;
  NTSTATUS             Status;
  KIRQL                OldIrql;
  uint32_t             i;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_EVENTS), "events");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "events", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Staging = (HRX_DIAG_EVENTS *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(HRX_DIAG_EVENTS) + sizeof(HRX_SIG_EVENT_RING),
                                               HRX_DIAG_POOL_TAG);
  if (Staging == NULL) {
    HrxLogLine(HRX_LOG_ERROR, "prop events: staging allocation failed (%u bytes) -> STATUS_INSUFFICIENT_RESOURCES",
               (ULONG)(sizeof(HRX_DIAG_EVENTS) + sizeof(HRX_SIG_EVENT_RING)));
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  RtlZeroMemory(Staging, sizeof(HRX_DIAG_EVENTS));
  Ring = (HRX_SIG_EVENT_RING *)(Staging + 1);
  Staging->Version = HRX_DIAG_EVENTS_VERSION;
  Staging->Size = sizeof(HRX_DIAG_EVENTS);
  Staging->Result = (uint32_t)STATUS_SUCCESS;
  KeAcquireSpinLock(&Ctx->SigLock, &OldIrql);
  *Ring = Ctx->SigEvents;
  Staging->Counters = Ctx->SigCount;
  Staging->Generation = Ctx->Signal.Generation;
  Staging->AudioGeneration = Ctx->Audio.AudioGeneration;
  Staging->Now = KeQueryInterruptTime();
  KeReleaseSpinLock(&Ctx->SigLock, OldIrql);
  Staging->Total = Ring->Total;
  for (i = 0u; i < HRX_SIG_EVENT_MAX; i++) {
    Item = HrxSignalEventAt(Ring, i);
    if (Item == NULL) {
      break;
    }
    Staging->Item[i] = *Item;
  }
  Staging->Count = i;
  (VOID)HrxDebugQuery(Ctx, &Staging->DebugRemainingMs);
  RtlCopyMemory(Data, Staging, sizeof(HRX_DIAG_EVENTS));
  ExFreePoolWithTag(Staging, HRX_DIAG_POOL_TAG);
  Irp->IoStatus.Information = sizeof(HRX_DIAG_EVENTS);
  return STATUS_SUCCESS;
}

// DEBUG 的处理函数（GET，入参 4 字节秒数）：开、关或查询运行时调试开关（hrx.h 的 HrxDebugSet、
// HrxDebugQuery）。检查顺序：GET 标志与出参缓冲、设备上下文、入参取值，开与关再查管理员（查询不查）。
// 入参不是 0～600 或 0xFFFFFFFF 时属性请求返回 STATUS_INVALID_PARAMETER（与 POWER 的入参一致），
// 开关不变。不访问硬件，不经单飞闸，开关 HdmiRxEnable 为 1 时同样放行。
static NTSTATUS
HrxDiagDebugHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  HRX_DIAG_DEBUG Staging;
  PHRX_DEVICE    Ctx;
  PKSDEVICE      KsDev;
  NTSTATUS       Status;
  uint32_t       Seconds;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, IoGetCurrentIrpStackLocation(Irp), sizeof(HRX_DIAG_DEBUG), "debug");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "debug", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxDiagReadInput32(Irp, Request, "debug", &Seconds);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  if (HrxDebugSecondsValid(Seconds) == 0u) {
    HrxLogLine(HRX_LOG_WARNING,
               "prop debug: seconds %u, want 0 (off), 1..%u (on) or 0x%08X (query) -> STATUS_INVALID_PARAMETER",
               Seconds, HRX_DEBUG_SECONDS_MAX, HRX_DEBUG_QUERY);
    return STATUS_INVALID_PARAMETER;
  }
  if (Seconds != HRX_DEBUG_QUERY) {
    Status = HrxCheckAdminRequest(Irp);
    if (!NT_SUCCESS(Status)) {
      return Status;
    }
    HrxDebugSet(Ctx, Seconds);
  }
  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_DEBUG_VERSION;
  Staging.Size = sizeof(HRX_DIAG_DEBUG);
  Staging.Result = (uint32_t)STATUS_SUCCESS;
  Staging.Active = HrxDebugQuery(Ctx, &Staging.RemainingMs);
  Staging.Seconds = (uint32_t)InterlockedCompareExchange(&Ctx->DebugSeconds, 0, 0);
  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(Staging);
  return STATUS_SUCCESS;
}

// 帧 DMA 自检（hrx.h 的 HrxDmaProbeRun；[HRX-CAP-CTRL] 的"就绪结论"）：与 FRAME 导出同一套
// 领凭据、开 DMA、取帧、归还、停 DMA、放凭据的次序，但不写文件，只按网格取亮度。凭据被占（应用在
// 采集或导出正在运行）时不开 DMA，Status 为 STATUS_DEVICE_BUSY。等第一个完成帧的时限按锁定时序的帧率
// 算（hrx_calc.h 的 HrxDmaProbeWaitMs）。自检期间 DmaProbeIdle 清位，引脚 ACQUIRE 等它（HrxDmaProbeYield）。
VOID
HrxDmaProbeRun (PHRX_DEVICE Ctx, HRX_DMA_PROBE *Out)
{
  HRX_RING_TAKEN   Taken;
  HRX_SIGNAL       Sig;
  HRX_FRAME_LAYOUT Layout;
  LARGE_INTEGER    Wait;
  ULONGLONG        Start;
  ULONGLONG        Deadline;
  ULONGLONG        Now;
  KIRQL            OldIrql;
  NTSTATUS         Status;
  uint64_t         Token = 0ull;
  uint64_t         Owner;
  uint32_t         Releasing;
  uint32_t         Claimed;
  uint32_t         StopDone = 1u;
  uint32_t         WaitMs;
  int              Block = -1;

  PAGED_CODE();
  RtlZeroMemory(&Layout, sizeof(Layout));
  Now = 0ull;
  KeAcquireSpinLock(&Ctx->SigLock, &OldIrql);
  Sig = Ctx->Signal;
  KeReleaseSpinLock(&Ctx->SigLock, OldIrql);
  WaitMs = HrxDmaProbeWaitMs(Sig.FrameNum, Sig.FrameDen);

  KeClearEvent(&Ctx->DmaProbeIdle);
  KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
  Releasing = Ctx->DmaResourceRelease;
  Claimed = HrxPinDmaClaimGated(&Ctx->DmaOwnerToken, &Ctx->DmaClaimSerial, &Token, Releasing);
  Owner = Ctx->DmaOwnerToken;
  KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
  if (Claimed == 0u) {
    Out->Status = STATUS_DEVICE_BUSY;
    KeSetEvent(&Ctx->DmaProbeIdle, IO_NO_INCREMENT, FALSE);
    HrxLogLine(HRX_LOG_INFO, "dma: probe: skipped, the frame DMA owner token %llu is held (an application"
               " is capturing or an export runs), resource release %u", (ULONG64)Owner, Releasing);
    return;
  }

  Start = KeQueryInterruptTime();
  Status = HrxDmaStart(Ctx);
  if (!NT_SUCCESS(Status)) {
    Out->Status = Status;                 // 原因行已由 HrxDmaStart 写出
    goto ReleaseClaim;
  }
  if (InterlockedCompareExchange(&Ctx->DmaOpen, 0, 0) == 0) {
    Out->Status = STATUS_DEVICE_NOT_READY;   // "开始"按条件没有打开（信号刚变化、收尾开始等）
    goto ReleaseClaim;
  }
  Deadline = Start + (ULONGLONG)WaitMs * 10000ull;
  for (;;) {
    KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
    Block = HrxDmaRingTake(Ctx, &Taken);
    Layout = Ctx->DmaLayout;
    Out->Completed = (uint32_t)Ctx->Ring.CompletedFrames;
    KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
    Now = KeQueryInterruptTime();
    if (Block >= 0) {
      break;
    }
    if (Now >= Deadline) {
      Out->Status = STATUS_IO_TIMEOUT;
      break;
    }
    Wait.QuadPart = -(LONGLONG)(Deadline - Now);
    (VOID)KeWaitForSingleObject(&Ctx->DmaFrameReady, Executive, KernelMode, FALSE, &Wait);
  }
  if (Block >= 0) {
    Out->FirstFrameMs = (uint32_t)((Now - Start) / 10000ull);
    HrxDmaCacheSyncForCpu(Ctx, (ULONG)Block);
    Out->Points = HrxFrameLumaProbe((const uint8_t *)Ctx->Bufs[Block].Virtual, Ctx->Bufs[Block].Bytes,
                                    Layout.StoreFormat, Layout.Width, Layout.Height, Layout.YStride,
                                    &Out->LumaMax, &Out->LumaMean);
    Out->Status = STATUS_SUCCESS;
    KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
    HrxDmaRingReturn(Ctx, (uint32_t)Block);
    KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
  }
  Status = HrxDmaStop(Ctx);
  StopDone = NT_SUCCESS(Status) ? 1u : 0u;
  if (!NT_SUCCESS(Status) && Out->Status == STATUS_SUCCESS) {
    Out->Status = Status;
  }

ReleaseClaim:
  KeAcquireSpinLock(&Ctx->RingLock, &OldIrql);
  HrxPinDmaRelease(&Ctx->DmaOwnerToken, Token, StopDone);
  KeReleaseSpinLock(&Ctx->RingLock, OldIrql);
  KeSetEvent(&Ctx->DmaProbeIdle, IO_NO_INCREMENT, FALSE);
  if (StopDone == 0u) {
    HrxLogLine(HRX_LOG_WARNING,
               "dma: probe: kept frame DMA owner token %llu (dma stop status 0x%08X);"
               " new capture is refused until a later stop or the device resource release succeeds",
               (ULONG64)Token, Status);
  }
  HrxLogLine((Out->Status == STATUS_SUCCESS) ? HRX_LOG_INFO : HRX_LOG_WARNING,
             "dma: probe: status 0x%08X, first frame %u ms after the start (limit %u ms), %u frame(s) completed,"
             " luma max %u mean %u over %u points (store %u, %ux%u, stride %u)",
             (ULONG)Out->Status, Out->FirstFrameMs, WaitMs, Out->Completed, Out->LumaMax, Out->LumaMean,
             Out->Points, Layout.StoreFormat, Layout.Width, Layout.Height, Layout.YStride);
}

// 引脚 ACQUIRE 领凭据之前等正在运行的帧 DMA 自检结束（hrx.h 的 HrxDmaProbeYield），最多
// HRX_DMA_PROBE_YIELD_MS；等不到时写一行（不是拒绝，自检最长约 600 ms，等不到说明它卡住了），
// 引脚正常去领凭据（领不到时由引脚写 STATUS_DEVICE_BUSY 的原因）。
VOID
HrxDmaProbeYield (PHRX_DEVICE Ctx)
{
  LARGE_INTEGER Timeout;

  PAGED_CODE();
  Timeout.QuadPart = -(LONGLONG)HRX_DMA_PROBE_YIELD_MS * 10000LL;
  if (KeWaitForSingleObject(&Ctx->DmaProbeIdle, Executive, KernelMode, FALSE, &Timeout) == STATUS_TIMEOUT) {
    HrxLogLine(HRX_LOG_WARNING,
               "dma: probe: the frame DMA self-check still runs %u ms after a capture pin asked for"
               " the DMA; the pin tries anyway", HRX_DMA_PROBE_YIELD_MS);
  }
}

// DDC 的读（GET，无入参）：引脚的 4 个 IOC 寄存器在任何状态都读（常开的域，不进单飞闸）；
// 接收控制器的 10 个寄存器要求已上电，经单飞闸与上电、下电、探测、EDID 与 HPD 互斥——下电
// 关掉门控之后再读接收控制器会让整机停止响应。只读，不需要管理员。状态与 HPD 电平持
// CtlLock 拷出。
static NTSTATUS
HrxDiagDdcHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PIO_STACK_LOCATION Stack = IoGetCurrentIrpStackLocation(Irp);
  HRX_DIAG_DDC       Staging;
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_SNAPSHOT       Snap;
  NTSTATUS           Status;
  uint32_t           State;
  KIRQL              OldIrql;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, Stack, sizeof(HRX_DIAG_DDC), "ddc");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "ddc", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }

  RtlZeroMemory(&Staging, sizeof(Staging));
  Staging.Version = HRX_DIAG_DDC_VERSION;
  Staging.Size = sizeof(HRX_DIAG_DDC);
  Staging.PinRead = NT_SUCCESS(HrxHwDdcPinRead(Ctx, Staging.Pin)) ? 1u : 0u;
  Staging.SramStatusRead = NT_SUCCESS(HrxHwSramStatusRead(Ctx, &Staging.SramStatus)) ? 1u : 0u;

  if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop ddc: request in flight",
                     "another power/probe/edid/hpd request is running -> STATUS_DEVICE_BUSY (ddc pins still read)");
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
  } else {
    Status = HrxDiagRequireIdle(Ctx, "ddc", &State);
    if (!NT_SUCCESS(Status)) {
      Staging.Result = (uint32_t)Status;
    } else {
      HrxHwSnapshot(Ctx, &Snap);            // 守卫（含"能否访问"）在 HrxHwDdcCtrlRead 内
      Staging.Result = (uint32_t)HrxHwDdcCtrlRead(Ctx, &Snap, Staging.Ctrl);
      Staging.CtrlRead = NT_SUCCESS((NTSTATUS)Staging.Result) ? 1u : 0u;
    }
    InterlockedExchange(&HrxDiagPowerInFlight, 0);
  }
  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  Staging.CtrlState = Ctx->CtrlState;
  Staging.HpdLevel = Ctx->HpdLevel;
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
  // DDC 两根线与 HPD 脚的电平只进日志（出参布局不变）：只读 CRU 与 GPIO3，任何状态都采样。
  HrxHwDdcBusLog(Ctx);

  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(HRX_DIAG_DDC);
  return STATUS_SUCCESS;
}

// DDC_RESET（GET，无入参）：要求管理员、已上电且已经写入 EDID。四根接收控制器复位与
// 恢复在同一单飞闸内执行，出参保留复位前后的线电平、存储比较与恢复后的寄存器读数。
static NTSTATUS
HrxDiagDdcResetHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PHRX_DEVICE          Ctx;
  PKSDEVICE            KsDev;
  HRX_DIAG_DDC_RESET   Staging;
  HRX_DDC_RESET_RESULT Reset;
  NTSTATUS             Status;
  uint32_t             State;
  uint32_t             Written = 0u;
  KIRQL                OldIrql;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, IoGetCurrentIrpStackLocation(Irp), sizeof(HRX_DIAG_DDC_RESET), "ddc reset");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "ddc reset", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxCheckAdminRequest(Irp);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  RtlZeroMemory(&Staging, sizeof(Staging));
  RtlZeroMemory(&Reset, sizeof(Reset));
  Staging.Version = HRX_DIAG_DDC_RESET_VERSION;
  Staging.Size = sizeof(Staging);

  // 开关为 1 时先拒绝：状态机在管接收控制器，复位它与状态机冲突。
  if (HrxDiagSwitchBusy(Ctx, "ddc reset", "prop ddc reset: switch enabled")) {
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
    RtlCopyMemory(Data, &Staging, sizeof(Staging));
    Irp->IoStatus.Information = sizeof(Staging);
    return STATUS_SUCCESS;
  }
  if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop ddc reset: request in flight",
                     "another power/probe/edid/hpd/phy/ddc reset request is running -> STATUS_DEVICE_BUSY");
    Staging.Result = (uint32_t)STATUS_DEVICE_BUSY;
  } else {
    Status = HrxDiagRequireIdle(Ctx, "ddc reset", &State);
    KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
    Written = Ctx->EdidWritten;
    Staging.Profile = Ctx->EdidActiveProfile;
    KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
    if (!NT_SUCCESS(Status)) {
      Staging.Result = (uint32_t)Status;
    } else if (Written == 0u) {
      HrxLogRejectOnce(HRX_LOG_WARNING, "prop ddc reset: edid not written",
                       "prop ddc reset: no EDID written since the driver started, storage cannot be verified"
                       " -> STATUS_DEVICE_NOT_READY");
      Staging.Result = (uint32_t)STATUS_DEVICE_NOT_READY;
    } else {
      Staging.Result = (uint32_t)HrxHwDdcReset(Ctx, Staging.Profile, &Reset);
    }
    InterlockedExchange(&HrxDiagPowerInFlight, 0);
  }

  Staging.DoneSteps = Reset.Reset.DoneSteps;
  Staging.FailedNum = Reset.Reset.FailedNum;
  Staging.FailedOffset = Reset.Reset.FailedOffset;
  Staging.Expected = Reset.Reset.Expected;
  Staging.Read = Reset.Reset.Read;
  Staging.BeforeBusStatus = Reset.BeforeBusStatus;
  Staging.AfterBusStatus = Reset.AfterBusStatus;
  Staging.BeforeReadStatus = Reset.BeforeReadStatus;
  Staging.AfterReadStatus = Reset.AfterReadStatus;
  Staging.BeforeSclLow = Reset.BeforeBus.SclLow;
  Staging.BeforeSdaLow = Reset.BeforeBus.SdaLow;
  Staging.AfterSclLow = Reset.AfterBus.SclLow;
  Staging.AfterSdaLow = Reset.AfterBus.SdaLow;
  Staging.BeforeEqual = Reset.BeforeEdid.Equal;
  Staging.AfterEqual = Reset.AfterEdid.Equal;
  Staging.BeforeDistinct = Reset.BeforeEdid.Distinct;
  Staging.AfterDistinct = Reset.AfterEdid.Distinct;
  Staging.PhyConfig = Reset.PhyConfig;
  Staging.I2cSlave = Reset.I2cSlave;
  Staging.DmaConfig = Reset.DmaConfig;
  Staging.Schmitt = Reset.Schmitt;
  KeAcquireSpinLock(&Ctx->CtlLock, &OldIrql);
  Staging.HpdLevel = Ctx->HpdLevel;
  KeReleaseSpinLock(&Ctx->CtlLock, OldIrql);
  RtlCopyMemory(Data, &Staging, sizeof(Staging));
  Irp->IoStatus.Information = sizeof(Staging);
  return STATUS_SUCCESS;
}

// PHY（GET，无入参）：要求已上电与管理员，经同一个单飞闸执行一次。出参带计划中的每一步
// 及执行结果；未执行的后续步由 Count 与 DoneSteps/FailedNum 区分，工具不把它们打印成成功。
static NTSTATUS
HrxDiagPhyHandler (PIRP Irp, PKSIDENTIFIER Request, PVOID Data)
{
  PHRX_DEVICE        Ctx;
  PKSDEVICE          KsDev;
  HRX_SNAPSHOT       Snap;
  HRX_PHY_PLAN       Plan;
  HRX_PHY_RESULT     Result;
  HRX_DIAG_PHY       *Staging;
  NTSTATUS           Status;
  uint32_t           State;
  uint32_t           i;

  PAGED_CODE();
  Status = HrxDiagCheckGet(Request, IoGetCurrentIrpStackLocation(Irp), sizeof(HRX_DIAG_PHY), "phy");
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Ctx = HrxDiagContext(Irp, "phy", &KsDev);
  if (Ctx == NULL) {
    return STATUS_INVALID_DEVICE_STATE;
  }
  Status = HrxCheckAdminRequest(Irp);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Staging = (HRX_DIAG_PHY *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(HRX_DIAG_PHY), HRX_DIAG_POOL_TAG);
  if (Staging == NULL) {
    HrxLogLine(HRX_LOG_ERROR, "prop phy: staging allocation failed (%u bytes) -> STATUS_INSUFFICIENT_RESOURCES",
               (ULONG)sizeof(HRX_DIAG_PHY));
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  RtlZeroMemory(Staging, sizeof(*Staging));
  RtlZeroMemory(&Plan, sizeof(Plan));
  RtlZeroMemory(&Result, sizeof(Result));
  Staging->Version = HRX_DIAG_PHY_VERSION;
  Staging->Size = sizeof(*Staging);

  // 开关为 1 时先拒绝：状态机在管接收控制器，PHY 配置由它做。
  if (HrxDiagSwitchBusy(Ctx, "phy", "prop phy: switch enabled")) {
    Staging->Result = (uint32_t)STATUS_DEVICE_BUSY;
    RtlCopyMemory(Data, Staging, sizeof(*Staging));
    ExFreePoolWithTag(Staging, HRX_DIAG_POOL_TAG);
    Irp->IoStatus.Information = sizeof(*Staging);
    return STATUS_SUCCESS;
  }
  if (InterlockedCompareExchange(&HrxDiagPowerInFlight, 1, 0) != 0) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop phy: request in flight",
                     "another power/probe/edid/hpd/phy request is running -> STATUS_DEVICE_BUSY");
    Staging->Result = (uint32_t)STATUS_DEVICE_BUSY;
  } else {
    Status = HrxDiagRequireIdle(Ctx, "phy", &State);
    if (!NT_SUCCESS(Status)) {
      Staging->Result = (uint32_t)Status;
    } else {
      HrxHwSnapshot(Ctx, &Snap);
      Staging->Result = (uint32_t)HrxHwPhyConfigure(Ctx, &Snap, &Plan, &Result);
    }
    InterlockedExchange(&HrxDiagPowerInFlight, 0);
  }

  Staging->DoneSteps = Result.DoneSteps;
  Staging->FailedNum = Result.FailedNum;
  Staging->FailedOffset = Result.FailedOffset;
  Staging->Expected = Result.Expected;
  Staging->Read = Result.Read;
  Staging->Count = Plan.Count;
  Staging->PhyConfig = Result.FinalPhyConfig;
  Staging->SramStatus = Result.FinalSramStatus;
  for (i = 0u; i < Plan.Count && i < HRX_DIAG_PHY_STEP_MAX; i++) {
    const HRX_PHY_OP *op = &Plan.Op[i];
    const HRX_PHY_STEP_RESULT *r = &Result.Step[i];

    if (op->Kind == HRX_PHY_OP_WRITE_NR && op->Offset == HRX_CTRL_GLOBAL_TIMER_REF_BASE) {
      Staging->RefHz = op->Value;
    }
    Staging->Step[i].Kind = op->Kind;
    Staging->Step[i].Block = op->Block;
    Staging->Step[i].Offset = op->Offset;
    Staging->Step[i].Mask = op->Mask;
    Staging->Step[i].Value = op->Value;
    Staging->Step[i].Status = r->Status;
    Staging->Step[i].Written = r->Written;
    Staging->Step[i].Read = r->Read;
    Staging->Step[i].Extra = r->Extra;
    Staging->Step[i].WaitMs = r->WaitMs;
  }
  RtlCopyMemory(Data, Staging, sizeof(*Staging));
  ExFreePoolWithTag(Staging, HRX_DIAG_POOL_TAG);
  Irp->IoStatus.Information = sizeof(*Staging);
  return STATUS_SUCCESS;
}

// 改变状态的属性的管理员检查（[HRX-CAP-AVS] 的"私有诊断属性集"）：
// 取请求者所在进程的主令牌，SeTokenIsAdmin 为假时返回 STATUS_ACCESS_DENIED 并写一行
//（同一原因只写第一次，其后计数）。POWER 与 PROBE 在入参检查之后调用；EDID、HPD 进入
// 代码时在各自处理函数开头调用。
NTSTATUS
HrxCheckAdminRequest (PIRP Irp)
{
  PEPROCESS     Process;
  PACCESS_TOKEN Token;
  BOOLEAN       Admin;

  PAGED_CODE();
  Process = IoGetRequestorProcess(Irp);
  if (Process == NULL) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop: requester process unavailable",
                     "IoGetRequestorProcess returned NULL -> STATUS_ACCESS_DENIED");
    return STATUS_ACCESS_DENIED;
  }
  Token = PsReferencePrimaryToken(Process);
  Admin = SeTokenIsAdmin(Token);
  PsDereferencePrimaryToken(Token);
  if (!Admin) {
    HrxLogRejectOnce(HRX_LOG_WARNING, "prop: requester is not administrator",
                     "requester is not an administrator -> STATUS_ACCESS_DENIED");
    return STATUS_ACCESS_DENIED;
  }
  return STATUS_SUCCESS;
}
