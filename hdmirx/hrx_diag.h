// hrx_diag.h：采集驱动与诊断工具共用的定义。
// 文档：HRX-CAP-AVS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 私有类别：过滤器的设备接口类别。hrxdiag 经它枚举并打开过滤器，发送诊断属性请求；
// 过滤器没有引脚的批次里它是过滤器注册的唯一类别（[HRX-CAP-AVS] 的"过滤器"与"私有诊断属性集"）。
// 属性集 GUID 与诊断出参结构驱动与 hrxdiag（tools/hrxdiag.ps1）共用：结构有版本与大小字段，
// hrxdiag 先核对再解码；加字段、改布局时对应结构的版本常量递增并同步更新 hrxdiag。
// 本头文件不含内核头，主机单测的共用头 test/hrx/hosttest_hrx.h 直接包含，test/hrx/test_diag.c 锁定结构与
// 偏移。
//
// GUID 的定义规则：包含 initguid.h 之后再包含本文件的编译单元得到 GUID 的定义，
// 其余编译单元得到 extern 声明。定义只出现在 hrx_driver.c 一处，其余单元经链接取得。

#pragma once

#include <guiddef.h>

#if defined(_KERNEL_MODE)
#  if !defined(HRX_HAVE_STDINT_TYPES)
#    define HRX_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// 快照的项数与"无寄存器/无位"的标记值在 hrx_regs.h（self-contained，可在此直接包含）；
// STATE 出参的快照字段按 HRX_SNAP_COUNT 定长。EDID 出参的 256 字节按 hrx_edid.h 的
// HRX_EDID_SIZE（同为纯定义头）。SIGNAL 出参的信号描述与原始读数按 hrx_calc.h 的结构
// （同为纯定义头，主机单测也直接包含）。
#include "hrx_regs.h"
#include "hrx_edid.h"
#include "hrx_calc.h"

DEFINE_GUID(HRX_CAP_CATEGORY_PRIVATE,
    0x4c51c988, 0x2997, 0x4b8c, 0x95, 0x5d, 0x80, 0x50, 0xfb, 0x10, 0xfe, 0xf7);

// 私有诊断属性集（[HRX-CAP-AVS] 的"私有诊断属性集"）。
DEFINE_GUID(HRX_CAP_PROPSET_DIAG,
    0xf54bf4dc, 0x115f, 0x41e1, 0x8a, 0xa6, 0xf0, 0x20, 0x18, 0x73, 0x23, 0xf2);

// 属性号。实现 STATE、LOG、POWER、PROBE 与 EDID（读）、EDID_WRITE（写）、HPD、FIVEV、
// SIGNAL、FRAME、DDC、PHY、DDC_RESET、AUDIO、READY、EVENTS 与 DEBUG（SIGNAL 取 8、FRAME 取 9，
// DDC 因此取 10，PHY 取 11，DDC_RESET 取 12，AUDIO 取 13，READY 取 14，EVENTS 取 15，DEBUG 取 16）。
// 所有属性都只支持 GET（KSPROPERTY_TYPE_GET）：改变状态的属性把参数作为紧跟 KSPROPERTY 的
// 专属输入，出参结构在 GET 的出参缓冲里返回。SET 请求的出参缓冲不交给处理函数（开发板实测：
// 工具的版本与大小核对读到全 0），把操作结果放在 SET 的出参里调用者读不到（[HRX-CAP-AVS]
// 的"私有诊断属性集"）。
#define HRX_DIAG_PROP_STATE      0u
#define HRX_DIAG_PROP_LOG        1u
#define HRX_DIAG_PROP_POWER      2u
#define HRX_DIAG_PROP_PROBE      3u
#define HRX_DIAG_PROP_EDID       4u  // 读：回读 256 字节
#define HRX_DIAG_PROP_HPD        5u
#define HRX_DIAG_PROP_FIVEV      6u
#define HRX_DIAG_PROP_EDID_WRITE 7u  // 写：入参是档位，出参是同一个 HRX_DIAG_EDID
#define HRX_DIAG_PROP_SIGNAL     8u  // 读：状态机状态与最近一次的信号描述、原始读数（只读，不要求管理员）
#define HRX_DIAG_PROP_FRAME      9u  // 读（带入参）：4 字节模式（0 只读计数；1 导出一帧写成文件）
#define HRX_DIAG_PROP_DDC        10u // 读：DDC 两脚的引脚配置与 DDC 从机相关的接收控制器寄存器
#define HRX_DIAG_PROP_PHY        11u // 读（无入参）：执行一次子模块与 PHY 配置，返回每步结果
#define HRX_DIAG_PROP_DDC_RESET  12u // 读（无入参）：复位接收控制器并恢复 DDC，返回前后核对
#define HRX_DIAG_PROP_AUDIO      13u // 读：接收控制器音频的最近一次读数（只读，不要求管理员，不访问硬件）
#define HRX_DIAG_PROP_READY      14u // 读：就绪结论一行与最近一秒的交帧读数（只读，不要求管理员，不访问硬件）
#define HRX_DIAG_PROP_EVENTS     15u // 读：驱动计数与最近 32 次状态转换（只读，不要求管理员，不访问硬件）
#define HRX_DIAG_PROP_DEBUG      16u // 读（带入参）：4 字节秒数，开、关或查询运行时调试开关（不访问硬件）
#define HRX_DIAG_PROP_REPLUG     17u // 读（GET 带入参）：8 字节（低电平毫秒 + EDID 变体），交信号线程执行 HPD 脉冲

// 属性请求的输入缓冲：KSPROPERTY（GUID 16 字节、Id 4 字节、Flags 4 字节）之后紧跟属性
// 专属输入（[HRX-CAP-AVS] 的"属性专属输入紧跟 KSPROPERTY 之后"）。ks.sys 交给属性处理
// 函数的请求在系统地址空间，处理函数只核对长度，不对缓冲做用户地址探测（[HRX-CAP-AVS] 的
// "私有诊断属性集"）。返回属性专属输入的偏移；输入缓冲容不下 KSPROPERTY 加 Need 字节时
// 返回 0——KSPROPERTY 占 24 字节，0 不会是有效偏移。hrx_diag.c 用 C_ASSERT 锁定本常量
// 与 sizeof(KSPROPERTY) 相同。
#define HRX_DIAG_KSPROPERTY_SIZE 24u

static __inline uint32_t HrxDiagInputOffset(uint32_t InputLength, uint32_t Need)
{
    if (InputLength < HRX_DIAG_KSPROPERTY_SIZE || InputLength - HRX_DIAG_KSPROPERTY_SIZE < Need) {
        return 0u;
    }
    return HRX_DIAG_KSPROPERTY_SIZE;
}

// 各出参结构的布局版本：驱动写入结构头的 Version，hrxdiag 与主机单测按它核对后解码。
// 改变状态的属性把硬件操作的返回值放在出参的 Result 字段，属性请求本身成功；每个属性
// 各有独立的版本。加字段在对应结构的尾部追加并递增对应的值，
// 并同步更新 tools/hrxdiag.ps1 与主机单测（test/hrx/test_diag.c 的 diag layout 节）。
#define HRX_DIAG_STATE_VERSION 6u  // STATE：快照、两项判定与拒绝原因（Reject 之后的字段）
#define HRX_DIAG_LOG_VERSION   1u  // LOG
#define HRX_DIAG_POWER_VERSION 1u  // POWER
#define HRX_DIAG_PROBE_VERSION 1u  // PROBE
#define HRX_DIAG_EDID_VERSION  2u  // EDID 与 EDID_WRITE（共用一个结构）：尾部是 EdidActiveVariant
#define HRX_DIAG_HPD_VERSION   1u  // HPD
#define HRX_DIAG_FIVEV_VERSION 2u  // FIVEV：尾部有 Result 字段
#define HRX_DIAG_SIGNAL_VERSION 2u // SIGNAL：原始读数、信号源属性的 16 个寄存器、信号描述（含 EOTF 与 AVI 版本）、信号源属性、交叉核对、不支持的原因码与 TMDS 时钟为 0 的毫秒数
#define HRX_DIAG_FRAME_VERSION 3u  // FRAME：毒值残留、画面判读、两帧新鲜与转换对照
#define HRX_DIAG_DDC_VERSION   2u  // DDC：SYS_GRF 0x384 与已读标记
#define HRX_DIAG_PHY_VERSION   1u  // PHY
#define HRX_DIAG_DDC_RESET_VERSION 1u // DDC_RESET
#define HRX_DIAG_AUDIO_VERSION 1u  // AUDIO
#define HRX_DIAG_READY_VERSION 2u  // READY：两个代号、事件总数、调试剩余时间与驱动计数
#define HRX_DIAG_EVENTS_VERSION 1u // EVENTS
#define HRX_DIAG_DEBUG_VERSION 1u  // DEBUG
#define HRX_DIAG_REPLUG_VERSION 1u // REPLUG

// ---- STATE 出参（HRX_DIAG_STATE）的容量常量 ----
// 块名与原因文本的长度上限；块的槽数、原因的槽数。
// HRX_DIAG_BLOCK_MAX 与 hrx_regs.h 的 HRX_BLOCK_COUNT 一致（内核侧 C_ASSERT 核对）。
// 原因槽要容得下驱动拒绝原因的全部去重键：同一次开机里出现的不同原因多于槽数时，多出的原因
// 只计数并计入溢出次数、不写日志行。驱动里的去重键有四种来源：直接传给 HrxLogRejectOnce 的
// 字面量、HrxHwLogNotReady 的键、开关拒绝（HrxDiagSwitchBusy）的键与各守卫经 What 传入的
// 名称；现有 109 个（单测末条写出当前总数），槽数取 128，留出余量。主机单测（diag reject keys 组）扫描 hdmirx\ 的源码
// 数出全部去重键并核对总数不超过槽数，新增原因使总数超过槽数时该单测失败。
// 槽数、STATE 的版本与 STATE 的大小是一组：槽数改变时版本递增，大小由 HRX_DIAG_STATE_SIZE 按
// 槽数算出（Reject 之后的字段随之后移）；tools/hrxdiag.ps1 的 $stateRejectSlots、$stateVersion
// 与按它们算出的 $stateSize 同步修改。hrx_log.c 的原因表直接使用本常量。
#define HRX_DIAG_BLOCK_NAME_MAX 12
#define HRX_DIAG_BLOCK_MAX      8
#define HRX_DIAG_REASON_MAX     64
#define HRX_DIAG_REJECT_SLOTS   128

// STATE 出参的大小：Reject 之前的固定部分 336 字节、原因槽每个 68 字节（HRX_DIAG_REJECT）、
// Reject 之后的快照与两项判定 160 字节。128 个槽时为 9200 字节（内核侧 C_ASSERT 与主机单测
// 各以 sizeof(HRX_DIAG_STATE) 核对）。
#define HRX_DIAG_STATE_HEAD_BYTES 336u
#define HRX_DIAG_STATE_TAIL_BYTES 160u
#define HRX_DIAG_STATE_SIZE \
    (HRX_DIAG_STATE_HEAD_BYTES + HRX_DIAG_REJECT_SLOTS * 68u + HRX_DIAG_STATE_TAIL_BYTES)

// 映射表的一项：块名、物理基址、长度、是否已映射。
typedef struct {
    char     Name[HRX_DIAG_BLOCK_NAME_MAX];  // 块名（hrx_calc.h 的 HrxBlockDesc）
    uint64_t PhysicalBase;                   // 物理基址
    uint32_t Length;                         // 长度（字节）
    uint32_t Mapped;                         // 1 已映射，0 未映射（失败或未启动）
} HRX_DIAG_BLOCK;  // 32 字节

// 拒绝原因计数的一项（"日志与拒绝原因"：同一原因只写第一次，其后计数）。
// 结构带 tag：hrx.h 不能包含本头文件（GUID 的定义次序，见其文件头），以 tag 前置声明。
typedef struct HRX_DIAG_REJECT {
    char     Reason[HRX_DIAG_REASON_MAX];    // 原因文本（写进日志行的前缀，截断到本长度）
    uint32_t Count;                          // 出现总次数（第一次写行计 1，其后每次只计数）
} HRX_DIAG_REJECT;  // 68 字节

// STATE 的出参：驱动版本、资源与映射、开关、拒绝原因计数，以及快照与两项判定
// （[HRX-CAP-CTRL] 的"快照""能否上电""能否访问"；在结构尾部追加）。
// 字段顺序按 8 字节对齐排布：Version@0、Size@4、WindowBase@8、VerA@16、Blocks@80、
// Reject@336、CtrlState@9040、Snapshot@9084，总大小 9200 字节（HRX_DIAG_STATE_SIZE；
// 内核侧与主机单测各以静态断言/单测锁定）。
typedef struct {
    uint32_t Version;        // HRX_DIAG_STATE_VERSION
    uint32_t Size;           // sizeof(HRX_DIAG_STATE)
    uint64_t WindowBase;     // 接收控制器窗口基址；未 Start 或资源失败时 0
    uint32_t VerA;           // 驱动版本四段（INF DriverVer 的 a.b.c.d）
    uint32_t VerB;
    uint32_t VerC;
    uint32_t VerD;
    uint32_t ResourceStatus; // 资源解析状态（hrx_calc.h 的 HRX_RES_*）
    uint32_t WindowLength;   // 窗口长度（字节）
    int32_t  DmaIndex;       // dma 中断描述符的下标；没有为 -1
    int32_t  FiveVIndex;     // 5V 的 GPIO 中断描述符的下标；没有为 -1
    uint32_t DeviceStarted;  // 1 = Start 已成功（ks.sys 的 Started）
    uint32_t BlockCount;     // 映射表的块数（HRX_BLOCK_COUNT）
    uint32_t MappedCount;    // 已映射的块数
    uint32_t SwitchesRead;   // 1 = 开关已从注册表读出（参数键已打开、两个取值已定，含按 0 的缺省）；0 = 参数键打不开，两个取值都是缺省 0
    uint32_t HdmiRxEnable;   // 开关 HdmiRxEnable 的值；未读时 0
    uint32_t EdidProfile;    // 开关 EdidProfile 的值；未读时 0
    uint32_t RejectUsed;     // 占用的拒绝原因槽数
    uint32_t RejectOverflow; // 原因槽满后未写行的出现次数
    HRX_DIAG_BLOCK  Blocks[HRX_DIAG_BLOCK_MAX];      // @80
    HRX_DIAG_REJECT Reject[HRX_DIAG_REJECT_SLOTS];   // @336
    // ---- 快照与两项判定（以下为 Start 成功后读出的快照与按它算出的判定）----
    uint32_t CtrlState;        // 接收控制器状态（hrx_calc.h 的 HRX_CTRL_STATE_*）；启动设备后 OFF，上电、下电与探测改写
    uint32_t SnapshotValid;    // 1 = 快照有效（hrx_regs.h 的 HRX_SNAPSHOT 说明）
    uint32_t SnapshotReadMask; // 29 位：bit i = 快照第 i 项已读
    uint32_t PowerCheckItem;   // "能否上电"：0 通过，1～4 = 第一个不满足的项（HRX_PWR_ITEM_*）
    uint32_t PowerCheckReg;    // 相关寄存器（快照表的下标；无寄存器时 HRX_SNAP_REG_NONE）
    uint32_t PowerCheckBit;    // 相关位；无位时 HRX_SNAP_BIT_NONE
    uint32_t PowerCheckValue;  // 相关寄存器的读数；无寄存器时 0
    uint32_t AccessCheckItem;  // "能否访问"：0 通过，1～3 = 第一个不满足的项（HRX_ACC_ITEM_*）
    uint32_t AccessCheckReg;   // 同 PowerCheckReg
    uint32_t AccessCheckBit;   // 同 PowerCheckBit
    uint32_t AccessCheckValue; // 同 PowerCheckValue
    uint32_t Snapshot[HRX_SNAP_COUNT]; // @9084：29 个读数（未读的项为 0，先看 SnapshotReadMask）
} HRX_DIAG_STATE;  // HRX_DIAG_STATE_SIZE（9200 字节）

// SIGNAL 的出参：状态机状态、是否由状态机管理，以及最近一次的信号描述、原始读数、
// 三个锁定条件的判定、连续失败次数、未锁定原因与进入当前状态以来的毫秒数。
// - 开关 HdmiRxEnable 为 1 时状态机在管，Signal、Raw 与两个计数取自信号线程最近一次的
//   更新（持 SigLock 复制一份），Fresh 为 0，本请求不访问硬件。
// - 开关为 0 时没有信号线程：已上电（IDLE）时本请求持单飞闸做一次 HrxHwSignalRawRead 与
//   HrxSignalDecode（只读，不写任何寄存器、不改状态机），Raw、Signal 与 Lock 取自这一次，
//   Fresh 为 1，State、FailCount、LastReason 与 StateMs 无意义（状态机没有运行，均为 0）；
//   未上电时 Result 为 STATUS_DEVICE_NOT_READY，单飞闸被占时为 STATUS_DEVICE_BUSY，
//   原始读数未读成时为其错误码（读数与解码结果不填）。
// Signal 的解码结果里音频两项与代号为 0（本次的原始读数不含 ACR 包寄存器，代号由信号线程
// 在每次变化时加 1）。
// 版本 2 追加的尾部由 Raw 算出：Source 是信号源属性（hrx_calc.h 的 HrxSignalSourceDecode），Xchk 是交叉
// 核对（HrxSignalCrossCheck；状态机在管时只在 LOCKED 核对，ACR 采样率取音频模块最近一次的读数；开关为 0
// 时按本次的锁定条件核对，不核采样率），Unsupported 是 HrxSignalUnsupported(Signal)（未锁定时为 0），
// TmdsZeroMs 是 TMDS 时钟读数为 0 持续的毫秒数（状态机在管时有意义，读数不为 0 时为 0）。
// 字段顺序：Version@0、Size@4、Result@8、Managed@12、Fresh@16、State@20、FailCount@24、
// LastReason@28、StateMs@32、Signal@40（120 字节）、Raw@160（120 字节）、Lock@280（16 字节）、
// Source@296（124 字节）、Xchk@420（104 字节）、Unsupported@524、TmdsZeroMs@528、Reserved@532。
// 版本 1（224 字节）的布局：Signal@40（112 字节，没有 EOTF 与 AVI 版本）、Raw@152（56 字节，前 14 个寄存器）、
// Lock@208，没有尾部；tools/hrxdiag.ps1 仍按它解码旧驱动的出参。
typedef struct {
    uint32_t Version;          // HRX_DIAG_SIGNAL_VERSION
    uint32_t Size;             // sizeof(HRX_DIAG_SIGNAL)
    uint32_t Result;           // 本请求的结果：成功 0；STATUS_DEVICE_BUSY（闸被占）或
                               // STATUS_DEVICE_NOT_READY（未上电、守卫不通过）
    uint32_t Managed;          // 1 = 状态机在管（开关 HdmiRxEnable 为 1），0 = 没有信号线程
    uint32_t Fresh;            // 1 = Signal 与 Raw 由本请求读出并解析，0 = 取自信号线程
    uint32_t State;            // 状态机的状态（hrx_calc.h 的 HRX_SIG_STATE_*）
    uint32_t FailCount;        // 连续失败次数（状态机在管时有意义）
    uint32_t LastReason;       // 最近一次未锁定的原因（HRX_SIG_REASON_*）
    uint32_t StateMs;          // 进入当前状态以来的毫秒数（状态机在管时有意义）
    HRX_SIGNAL         Signal; // @40：信号描述（HRX_SIGNAL 的全部字段）
    HRX_SIGNAL_RAW     Raw;    // @160：最近一次的原始读数（30 个寄存器）
    HRX_LOCK_CONDITION Lock;   // @280：三个锁定条件的判定（由 Raw 算出）
    HRX_SIGNAL_SOURCE  Source; // @296：信号源属性（由 Raw 算出）
    HRX_SIG_XCHK       Xchk;   // @420：交叉核对的结果
    uint32_t Unsupported;      // @524：HrxSignalUnsupported(Signal) 的原因码；未锁定为 0
    uint32_t TmdsZeroMs;       // @528：TMDS 时钟读数为 0 持续的毫秒数；不为 0 或状态机不在管时为 0
    uint32_t Reserved;         // @532：保留，为 0（补齐到 8 字节的倍数）
} HRX_DIAG_SIGNAL;  // 536 字节
#define HRX_DIAG_SIGNAL_V1_SIZE 224u  // 版本 1 的大小（tools/hrxdiag.ps1 兼容旧驱动用）

// FRAME 的出参。入参是紧跟 KSPROPERTY 的 4 字节模式（0 只读计数；1 导出一帧；2 导出并对照转换）。
// - 模式 0：只读缓冲环的计数与事件计数、缓冲池的布局（最近一次"开始"的布局；没有分配过缓冲
//   时为 0）。不访问接收控制器，不需要管理员，六个寄存器读数保持 0，Result 为成功。
// - 模式 1：管理员。开始帧 DMA（hrx_dma.c 的 HrxDmaStart：开关为 0、信号未锁定或不支持时
//   "开始"成功但不打开，本请求的结果为 STATUS_DEVICE_NOT_READY）、等第一个完成帧（最多 2 秒，
//   超时 STATUS_IO_TIMEOUT）、取帧、把整块缓冲写到 C:\rock5t\hdmirx\frames\frame-<序号>.bin
//  （目录不存在时建）、归还、停止 DMA。寄存器读回是"开始"后的六个读数（DMA_CONFIG1、
//   DMA_CONFIG4、DMA_CONFIG6、DMA_CONFIG7、DMA_STATUS1、DMA_STATUS10，按这个顺序；经
//   HrxDmaDiagRegsRead 的单飞闸与"能否访问"守卫，没读成时保持 0）。任一步失败把第一个失败的
//   状态码放进 Result 并写一行原因，属性请求本身成功。本请求先按引脚的同一规则领取帧 DMA 的
//   占用凭据（hrx_calc.h 的 HrxPinDmaClaimGated，设备上下文的 DmaOwnerToken）：凭据已被占用
//   （采集引脚在运行或其他导出）时结果为 STATUS_DEVICE_BUSY，不导出帧；"停止"成功后放回凭据，
//   "停止"失败时保留，直到下一次"停止"或设备资源释放成功。
// - 模式 2：管理员，与模式 1 相同的占用、开始、寄存器读回与停止；另等第二块完成帧，对第一块数毒值
//   残留并算画面判读，对两块比像素差异；源是 BGR24 时再用同一份 hrx_conv.c 生成 NV12、YUY2、RGB32
//   三份转换结果，写成与原始块同一序号加后缀的文件（帧导出仍是 frame-<序号>.bin，FilePath 仍写它）。
//   源不是 BGR24 时 CompareFiles 为 0，由工具判 SKIP（转换需要目标缓冲，分配不到时 Result 填第一个
//   失败的状态码并写原因）。
// 转换、缓存失效、等待与调度耗时由引脚处理函数在每次交出真实输入画面时记入设备上下文（持 RingLock），
// STOP 后保留至下一次成功 ACQUIRE。
// 布局字段按 hrx_calc.h 的 HRX_FRAME_LAYOUT 拷入；计数按 HRX_RING 的七个计数与两个事件计数。
// 版本 3（616 字节）追加画面判读：毒值只写在池准备后、DMA 开始前的 Y 与 UV 平面首、中、末行，导出取到
// 块后先失效缓存再数残留（Poison*，每项是一行的残留字节数，0 表示该行被 DMA 写满）；Coverage、RowDiff、
// RowOffset、RangeOut 与 GridHash 由 hrx_calc.h 的 HrxFrame* 纯函数算出；模式 2 另取第二块完成帧，
// NextSequence/NextIsrTime 是它的序号与 ISR 时刻（与 FrameSequence/FrameIsrTime 严格增加才算新鲜），
// CompareMoving/CompareDiffPermille 是两块原始帧的不同像素比例，CompareFiles/CompareBytes 是同一次导出
// 用 hrx_conv.c 生成的 NV12、YUY2、RGB32 三份文件的数量与每份字节数（源不是 BGR24 时为 0）。
// 字段顺序：Version@0、Size@4、Result@8、Mode@12、Width@16～Blocks@48、FrameSequence@56、
// FrameIsrTime@64（52～55 为对齐填充）、FilePath@72（128 个 16 位单元，256 字节）、
// LineFlagCount@328～CompletedFrames@392、ConvAvgUs@400、六个寄存器@408～428、
// Cache/Wait/Sched 耗时与采样帧数@432～456、三组五档直方图@460～516，版本 2 到此共 520 字节；版本 3 追加
// 尾部（见下）后共 616 字节。
// 版本 3 的尾部 PoisonBytes@520、PoisonRowsChecked@524、PoisonY0@528、PoisonYMid@532、PoisonYLast@536、
// PoisonU0@540、PoisonUMid@544、PoisonULast@548、CoveragePermille@552、RowDiffPermille@556、RowOffset@560、
// RangeOutPermille@564、GridHash@568、CompareMoving@572、CompareDiffPermille@576、CompareFiles@580、
// NextSequence@584、NextIsrTime@592、CompareBytes@600、ChromaStandard@604、QuantRange@608、Reserved@612，共 616 字节。
#define HRX_DIAG_FRAME_PATH_WCHARS 128u
#define HRX_DIAG_FRAME_HIST_BINS   HRX_STAGE_HIST_BINS
typedef struct {
    uint32_t Version;        // HRX_DIAG_FRAME_VERSION
    uint32_t Size;           // sizeof(HRX_DIAG_FRAME)
    uint32_t Result;         // 本请求的结果：模式 0 与导出成功为 0；模式 1/2 的失败为第一个
                             // 失败步骤的状态码（拒绝时模式 0 的计数仍然给出）
    uint32_t Mode;           // 入参的模式（0 只读计数，1 导出一帧，2 导出并对照三种转换）
    uint32_t Width;          // 缓冲池布局：信号的宽
    uint32_t Height;         // 布局：信号的高（隔行时是帧高）
    uint32_t StoreFormat;    // 布局：DMA_CONFIG1 [15:12] 的存储格式码
    uint32_t YStride;        // 布局：Y 平面行距（字节）
    uint32_t UvOffset;       // 布局：UV 平面起点相对缓冲起点的偏移；RGB 为 0
    uint32_t UvStride;       // 布局：UV 平面行距；RGB 为 0
    uint32_t UvRows;         // 布局：UV 平面的行数；RGB 为 0
    uint32_t BufferBytes;    // 布局：一块缓冲的字节数（按 64 KB 向上取整）
    uint32_t Blocks;         // 缓冲池的已分配块数（2～4；没有分配过为 0）
    uint64_t FrameSequence;  // 导出帧的序号（完成时记下，从 1 起）；没有导出为 0
    uint64_t FrameIsrTime;   // 导出帧的中断时刻（ISR 在 DMA 空闲位上记下的 100 ns 单位）
    uint16_t FilePath[HRX_DIAG_FRAME_PATH_WCHARS]; // @72：导出文件的 Win32 路径（UTF-16LE，
                                                   // hrxdiag 按 128 个 16 位单元解码）；未导出为空
    uint64_t LineFlagCount;  // 行标志事件的次数（含前 6 次不处理的，HRX_RING）
    uint64_t DmaIdleCount;   // DMA 空闲事件的次数（同上）
    uint64_t Dropped;        // 丢帧计数（HRX_RING 的七个计数，完成但没被取走的帧）
    uint64_t Overwrite;      // 覆盖计数（没有下一块时硬件重复写当前块）
    uint64_t FifoOverflow;   // FIFO 上溢计数
    uint64_t FifoUnderflow;  // FIFO 下溢计数
    uint64_t BusError;       // 总线错误计数
    uint64_t LockLost;       // 锁定丢失计数
    uint64_t CompletedFrames;// 完成帧数
    uint32_t ConvAvgUs;      // 纯格式转换耗时的平均（微秒；未交出真实画面时为 0）
    uint32_t ConvMaxUs;      // 纯格式转换耗时的最大（微秒；同上）
    uint32_t DmaConfig1;     // "开始"后读回的 DMA_CONFIG1；模式 0 与没读成时为 0
    uint32_t DmaConfig4;     // 读回的 DMA_CONFIG4（导出成功时为打开位 0x1E7）
    uint32_t DmaConfig6;     // 读回的 DMA_CONFIG6
    uint32_t DmaConfig7;     // 读回的 DMA_CONFIG7
    uint32_t DmaStatus1;     // 读回的 DMA_STATUS1（最近的 pending 事件位；ISR 已清时为 0）
    uint32_t DmaStatus10;    // 读回的 DMA_STATUS10（bit3 = DMA 一侧已锁定）
    uint32_t CacheAvgUs;     // @432：读前缓存失效耗时的平均（微秒）
    uint32_t CacheMaxUs;     // @436：读前缓存失效耗时的最大（微秒）
    uint32_t WaitAvgUs;      // @440：处理函数内本帧起点到转换开始的等待平均（微秒）
    uint32_t WaitMaxUs;      // @444：处理函数内本帧起点到转换开始的等待最大（微秒）
    uint32_t SchedAvgUs;     // @448：从完成帧中断时刻到转换开始的调度延迟平均（微秒）
    uint32_t SchedMaxUs;     // @452：从完成帧中断时刻到转换开始的调度延迟最大（微秒）
    uint32_t StageSamples;   // @456：计入三段耗时与五档直方图的已交付真实画面帧数
    uint32_t ConvHist[HRX_DIAG_FRAME_HIST_BINS];  // @460：纯转换五档直方图（0~8/8~12/12~16/16~24/24+ ms）
    uint32_t CacheHist[HRX_DIAG_FRAME_HIST_BINS]; // @480：缓存失效五档直方图
    uint32_t WaitHist[HRX_DIAG_FRAME_HIST_BINS];  // @500：处理内等待五档直方图
    uint32_t PoisonBytes;        // @520：毒值检查的字节数（0 = 没有写毒值或布局不适用）
    uint32_t PoisonRowsChecked;  // @524：检查的行数（Y 与 UV 的首、中、末行去重后之和）
    uint32_t PoisonY0;           // @528：Y 平面首行的残留毒值字节数
    uint32_t PoisonYMid;         // @532：Y 平面中间行的残留
    uint32_t PoisonYLast;        // @536：Y 平面末行的残留
    uint32_t PoisonU0;           // @540：UV 平面首行的残留（RGB 为 0）
    uint32_t PoisonUMid;         // @544：UV 平面中间行的残留
    uint32_t PoisonULast;        // @548：UV 平面末行的残留
    uint32_t CoveragePermille;   // @552：Y 平面非空行的覆盖率（千分比）
    uint32_t RowDiffPermille;    // @556：相邻行平均绝对亮度差的最小值（千分比）
    uint32_t RowOffset;          // @560：该最小值对应的额外行偏移（0 或 64）
    uint32_t RangeOutPermille;   // @564：量化越界比例（千分比，只记录）
    uint32_t GridHash;           // @568：16×9 网格取点亮度的 FNV-1a 哈希（只记录）
    uint32_t CompareMoving;      // @572：连续两块原始帧不同（1 = 画面在动，转换对照判 SKIP）
    uint32_t CompareDiffPermille;// @576：两块原始帧的不同像素比例（千分比）
    uint32_t CompareFiles;       // @580：导出的转换结果文件数（0～3）
    uint64_t NextSequence;       // @584：第二块完成帧的序号（模式 2；其余为 0）
    uint64_t NextIsrTime;        // @592：第二块完成帧的 ISR 时刻（100 ns；其余为 0）
    uint32_t CompareBytes;       // @600：三份转换结果里最大的一份字节数（RGB32；没有导出为 0）
    uint32_t ChromaStandard;     // @604：源色度标准（HRX_CHROMA_*），工具重算 NV12/YUY2 用
    uint32_t QuantRange;         // @608：源量化范围（HRX_RANGE_*），工具重算 NV12/YUY2 用
    uint32_t Reserved;           // @612：保留，为 0
} HRX_DIAG_FRAME;  // 616 字节

// LOG 的出参头：结构后随日志正文（每行以 \n 结尾，正文为英文 ASCII，不含 \0）。
typedef struct {
    uint32_t Version;   // HRX_DIAG_LOG_VERSION
    uint32_t Size;      // sizeof(HRX_DIAG_LOG)
    uint64_t NextPos;   // 下一行序号：再读时作为入参的起始位置传回
    uint32_t Lines;     // 本次返回的行数
    uint32_t Dropped;   // 起始位置早于环内最老内容时被跳过的字节数（环覆盖了没落过盘的内容）
} HRX_DIAG_LOG;  // 24 字节

// POWER 的出参（hrx_hw.c 的 HrxPowerOn / HrxPowerOff 的返回值与失败步）。入参是紧跟
// KSPROPERTY 的 4 字节值（1 上电、0 下电）。
typedef struct {
    uint32_t Version;      // HRX_DIAG_POWER_VERSION
    uint32_t Size;         // sizeof(HRX_DIAG_POWER)
    uint32_t Result;       // HrxPowerOn / HrxPowerOff 的返回值；成功为 0
    uint32_t FailedNum;    // 失败步号：上电为上电步骤表的步号，下电为恢复步骤的顺序号；无失败为 0
    uint32_t FailedOffset; // 失败步的块内偏移；第 19 步失败为 0（不对应单个寄存器）
    uint32_t Expected;     // 失败步的期望值（第 19 步为"能否访问"不满足的项号）
    uint32_t Read;         // 失败步的读数（第 19 步为相关寄存器的读数）
} HRX_DIAG_POWER;  // 28 字节

// PROBE 的一份快照：29 个读数与"已读"掩码（字段含义与 hrx_regs.h 的 HRX_SNAPSHOT 相同）。
typedef struct {
    uint32_t Valid;                  // 1 = 快照有效
    uint32_t ReadMask;               // bit i = 快照第 i 项已读
    uint32_t Value[HRX_SNAP_COUNT];  // 未读的项为 0
} HRX_DIAG_PROBE_SNAP;  // 124 字节

// 只读探测的偏移（[HRX-CAP-CTRL] 的"只读探测的 11 个偏移"表，顺序固定）：
// 主线驱动在探测阶段最先读的接收控制器寄存器，上电后、写任何接收控制器寄存器之前读
// 它们风险最低。接收控制器窗口（HRX_BLOCK_CONTROLLER）内的偏移。
#define HRX_PROBE_COUNT 11
static const uint16_t HrxProbeOffsets[HRX_PROBE_COUNT] = {
    0x00C0u,  // PHY_CONFIG
    0x5030u,  // MAINUNIT_2_INT_STATUS
    0x5034u,  // MAINUNIT_2_INT_MASK_N
    0x5010u,  // MAINUNIT_0_INT_STATUS
    0x5020u,  // MAINUNIT_1_INT_STATUS
    0x5040u,  // AVPUNIT_0_INT_STATUS
    0x5050u,  // AVPUNIT_1_INT_STATUS
    0x5080u,  // PKT_0_INT_STATUS
    0x50A0u,  // PKT_2_INT_STATUS
    0x50C0u,  // SCDC_INT_STATUS
    0x0580u,  // SCDC_CONFIG
};

// PROBE 的出参。入参是紧跟 KSPROPERTY 的 4 字节模式（0：上电后立即下电；1：在两者之间
// 读只读探测的 11 个寄存器）。三次快照的取点：[0] 上电前（进入时读出）；[1] 上电后——
// 本次请求上电的为上电返回后读出，未上电的（已为 IDLE）与 [0] 相同；[2] 结束时——本次
// 请求下电的为下电返回后读出，未下电的为探测之后的当前值；提前失败时未发生的取点
// 与 [0] 相同。
typedef struct {
    uint32_t Version;              // HRX_DIAG_PROBE_VERSION
    uint32_t Size;                 // sizeof(HRX_DIAG_PROBE)
    uint32_t Result;               // 第一个失败步骤的返回值（上电、探测或下电）；全部成功为 0
    HRX_DIAG_PROBE_SNAP Snap[3];   // @12：上电前、上电后、结束时（见上）
    uint32_t Probe[HRX_PROBE_COUNT]; // @384：模式 1 的 11 个读数（表的顺序）；模式 0 与未读到时全 0
} HRX_DIAG_PROBE;  // 428 字节

// ---- EDID、HPD 与 FIVEV 的出参（入参照 KSPROPERTY 之后的布局约定）----

// 第一个不符字节的偏移标记：EDID 写入回读一致（或 GET）时 BadOffset 取本值。
#define HRX_DIAG_EDID_BAD_NONE 0xFFFFFFFFu

// EDID 的出参（EDID 读与 EDID_WRITE 写共用）。入参：EDID_WRITE 是紧跟 KSPROPERTY 的
// 4 字节档位（0 或 1），EDID 读没有。
// - 写（EDID_WRITE）：按档位生成、撤销 HPD、写入、回读逐字节比较、清两个使能位
//  （[HRX-CAP-CTRL] 的"写入与回读"）。Result 是 HrxHwEdidWrite 的返回值；
//   一致时 BadOffset 为 HRX_DIAG_EDID_BAD_NONE，不一致时是第一个不符的偏移（0..255），
//   此时 HPD 保持撤销。Data 不填（保持 0）。
// - 读（EDID）：回读 256 字节（写使能与读使能的切换同样经 DMA_CONFIG11）。Result 是
//   HrxHwEdidReadback 的返回值：成功为 0；单飞闸被占为 STATUS_DEVICE_BUSY，未上电或回读
//   守卫（接收控制器窗口未映射、"能否访问"不通过）失败为 STATUS_DEVICE_NOT_READY，这三种
//   拒绝都不回读、Data 不填。BadOffset 为 HRX_DIAG_EDID_BAD_NONE，Profile 是最近一次写入的
//   档位（EdidWritten 为 0 时无意义；拒绝时同样填它——已写入的档位在下电时不清），Variant 是
//   最近一次写入的变体（0 = 按 EdidProfile，1～5 = 诊断 replug 写入的 HRX_EDID_VARIANT_*），
//   Data 是回读的字节。读出与该档位 EDID 的比较只写进驱动日志（`edid: check edid read …`），
//   不进出参。
typedef struct {
    uint32_t Version;             // HRX_DIAG_EDID_VERSION
    uint32_t Size;                // sizeof(HRX_DIAG_EDID)
    uint32_t Result;              // 写：写入操作的返回值；读：回读的返回值；成功都是 0
    uint32_t Profile;             // 写：写入的档位；读：最近一次写入的档位（拒绝时也填）
    uint32_t BadOffset;           // 第一个不符的字节偏移；HRX_DIAG_EDID_BAD_NONE = 一致
    uint8_t  Data[HRX_EDID_SIZE]; // 读：回读的 256 字节；写：不填
    uint32_t Variant;             // @276：最近一次写入的变体（0 = EdidProfile；拒绝时也填）
} HRX_DIAG_EDID;  // 280 字节

// HPD 的出参。入参是紧跟 KSPROPERTY 的 4 字节值（1 置位、0 撤销；[HRX-CAP-CTRL]
// 的"HPD"表：置位要求已写入并核对过 EDID，且距最近一次撤销补足 143 ms）。
typedef struct {
    uint32_t Version;   // HRX_DIAG_HPD_VERSION
    uint32_t Size;      // sizeof(HRX_DIAG_HPD)
    uint32_t Result;    // HrxHwHpdSet 的返回值；成功为 0
    uint32_t Level;     // 操作后的 HPD 电平：1 = 已置位，0 = 已撤销
} HRX_DIAG_HPD;  // 16 字节

// REPLUG 的出参（GET 带入参 8 字节：低电平毫秒 + EDID 变体）。信号线程执行一次 HPD 脉冲：
// 写入 EDID（内部撤销 HPD）、按不少于 143 ms 的低电平等待、置 HPD；其后每一轮状态机记录
// 失锁、重锁与就绪。各时刻都相对请求被接受的时刻（毫秒；0 = 未发生），因此判
// "置位到就绪"直接用 ReadyMs - AssertMs。Result 是执行结果（成功 0；开关为 0、线程没有运行、
// 另一个 replug 在进行、退出或写入校验失败时为对应 NTSTATUS）。Variant、LowMs 是本次请求；
// Sequence 是已接受的序号，Generation 是最近一次跟踪事件时的信号代号（判据看它是否前进）；
// Block0Checksum/Block1Checksum 是写入镜像两块校验和的低 8 位（应都是 0），ParseOk 是
// 驱动侧 HrxEdidParseOk 的结果；Profile 是本次写入所用的档位（变体以第 0 档为底）。
typedef struct {
    uint32_t Version;         // @0：HRX_DIAG_REPLUG_VERSION
    uint32_t Size;            // @4：sizeof(HRX_DIAG_REPLUG)
    uint32_t Result;          // @8：执行结果（NTSTATUS 的数值）
    uint32_t Variant;         // @12：本次的 EDID 变体（0 = EdidProfile）
    uint32_t LowMs;           // @16：本次低电平毫秒数（已按 >=143 ms 规整）
    uint32_t RevokeMs;        // @20：撤销 HPD（0 = 未执行）
    uint32_t AssertMs;        // @24：置位 HPD（0 = 未置位）
    uint32_t LostMs;          // @28：置位后的失锁（0 = 信号源没有反应或未发生）
    uint32_t RelockMs;        // @32：失锁后的重锁
    uint32_t ReadyMs;         // @36：重锁后就绪结论为就绪
    uint32_t Sequence;        // @40：replug 序号（每接受一次加 1）
    uint32_t Generation;      // @44：最近一次跟踪事件的信号代号
    uint32_t Block0Checksum;  // @48：写入 EDID 第 0 块的校验和（0）
    uint32_t Block1Checksum;  // @52：第 1 块的校验和（0）
    uint32_t ParseOk;         // @56：1 = HrxEdidParseOk 通过
    uint32_t Profile;         // @60：本次写入所用的档位
} HRX_DIAG_REPLUG;  // 64 字节

// FIVEV 的出参（GET，无入参）：去抖结果、10 个采样、GPIO 中断计数与是否轮询
// （[HRX-CAP-CTRL] 的"5V 检测"）。采样直接读 GPIO2 EXT_PORT bit15（读之前查
// PCLK_GPIO2 门控），去抖是 hrx_calc.h 的 HrxFiveVDebounce。
typedef struct {
    uint32_t Version;                  // HRX_DIAG_FIVEV_VERSION
    uint32_t Size;                     // sizeof(HRX_DIAG_FIVEV)
    uint32_t Present;                  // 1 = 去抖判为有 5V；Valid 为 0 时无意义
    uint32_t Valid;                    // 1 = 10 个采样已读出；0 = 未上电、门控关闭或块未映射，未读
    uint32_t Sample[HRX_FIVEV_SAMPLES]; // 10 个采样：GPIO2_B7 的电平（0 = 低 = 有 5V）
    uint32_t IrqCount;                 // 5V 的 GPIO 中断 ISR 计数（每变化一次加 1）
    uint32_t Polling;                  // 1 = 没有中断资源或连接失败，5V 改为轮询
    uint32_t Result;                   // 第一个失败步骤的返回值（未上电、采样失败）；成功为 0
} HRX_DIAG_FIVEV;  // 68 字节

// ---- DDC 的出参（GET，无入参；[HRX-CAP-CTRL] 的"DDC 从机应答 EDID 读取的条件"）----
// 信号源经线读 EDID 失败时，一次取全 DDC 一侧的读数：两脚的引脚配置（IOC，常开的域，任何
// 状态都读）与 DDC 从机相关的接收控制器寄存器（要求已上电、"能否访问"通过，与上电下电
// 共用单飞闸）。只读，不写任何寄存器。
// 引脚的 4 个寄存器：bus_ioc 映射块内的偏移（VCCIO3_5_IOC 在 +0x2000），顺序固定。
#define HRX_DIAG_DDC_PIN_COUNT 4
static const uint16_t HrxDiagDdcPinOffsets[HRX_DIAG_DDC_PIN_COUNT] = {
    0x0078u,  // BUS_IOC 0x078：复用，SCL（GPIO3_D2）[11:8]、SDA（GPIO3_D3）[15:12]，功能 5 = 接收控制器
    0x213Cu,  // VCCIO3_5_IOC 0x13C：上下拉，SCL [5:4]、SDA [7:6]，0 = 不上拉不下拉
    0x2078u,  // VCCIO3_5_IOC 0x078：驱动强度，SCL [11:8]、SDA [15:12]
    0x223Cu,  // VCCIO3_5_IOC 0x23C：施密特输入，SCL bit2、SDA bit3，1 = 打开
};
// 接收控制器的 10 个寄存器：窗口内的偏移，顺序固定（hrx_hw.c 的 HrxHwDdcCtrlRead 的日志行与
// hrxdiag 按这个顺序取名）。都是两份 Linux 驱动在没有信号时读或读改写过的偏移。
#define HRX_DIAG_DDC_CTRL_COUNT 10
static const uint16_t HrxDiagDdcCtrlOffsets[HRX_DIAG_DDC_CTRL_COUNT] = {
    0x0024u,  // GLOBAL_SWENABLE：各子模块的使能
    0x00C0u,  // PHY_CONFIG：bit0 PHY_RESET、bit1 PHY_PDDQ、bit8 HDMI_DISABLE
    0x0164u,  // I2C_SLAVE_CONFIG1：SDA 输出保持 [15:8]、输入保持 [7:0]
    0x02F0u,  // HDCP2_CONFIG：bit1 开关覆盖使能、bit2 覆盖值
    0x0580u,  // SCDC_CONFIG：bit0 POWERPROVIDED、bit1 HPDLOW
    0x05C0u,  // SCDC_REGBANK_CONFIG0：[7:0] 接收端版本
    0x4428u,  // DMA_CONFIG11：[6:0] EDID 从地址、bit7 写使能、bit8 读使能
    0x5010u,  // MAINUNIT_0_INT_STATUS：bit26 TIMER_BASE_LOCKED
    0x5014u,  // MAINUNIT_0_INT_MASK_N
    0x50C0u,  // SCDC_INT_STATUS
};

typedef struct {
    uint32_t Version;                         // HRX_DIAG_DDC_VERSION
    uint32_t Size;                            // sizeof(HRX_DIAG_DDC)
    uint32_t Result;                          // 接收控制器寄存器的读出结果：成功 0；单飞闸被占
                                              // STATUS_DEVICE_BUSY；未上电或守卫不通过 STATUS_DEVICE_NOT_READY
    uint32_t CtrlState;                       // 接收控制器状态（hrx_calc.h 的 HRX_CTRL_STATE_*）
    uint32_t HpdLevel;                        // 驱动记下的 HPD 电平：1 = 已置位
    uint32_t PinRead;                         // 1 = Pin 已读出；0 = bus_ioc 未映射
    uint32_t CtrlRead;                        // 1 = Ctrl 已读出（Result 为 0）
    uint32_t Pin[HRX_DIAG_DDC_PIN_COUNT];     // @28：HrxDiagDdcPinOffsets 的读数；未读为 0
    uint32_t Ctrl[HRX_DIAG_DDC_CTRL_COUNT];   // @44：HrxDiagDdcCtrlOffsets 的读数；未读为 0
    uint32_t SramStatusRead;                  // @84：1 = SYS_GRF 0x384 已读出
    uint32_t SramStatus;                      // @88：SYS_GRF 0x384；bit10 = HDMIRXPHY_SRAM_INIT_DONE
} HRX_DIAG_DDC;  // 92 字节

// DDC_RESET 的出参：四根接收控制器复位的步骤结果，以及复位前后线电平与 EDID 比较。
// 总结果要求复位后 256 字节一致且已知采样中 SDA 不再持续为低；否则返回对应错误。
typedef struct {
    uint32_t Version;          // @0：HRX_DIAG_DDC_RESET_VERSION
    uint32_t Size;             // @4：sizeof(HRX_DIAG_DDC_RESET)
    uint32_t Result;           // @8：整个复位与恢复核对的结果
    uint32_t DoneSteps;        // @12：13 步计划中完成的步数
    uint32_t FailedNum;        // @16：第一个失败步，无失败为 0
    uint32_t FailedOffset;     // @20
    uint32_t Expected;         // @24
    uint32_t Read;             // @28
    uint32_t BeforeBusStatus;  // @32：采样 NTSTATUS；成功为 0
    uint32_t AfterBusStatus;   // @36
    uint32_t BeforeReadStatus; // @40：存储回读 NTSTATUS
    uint32_t AfterReadStatus;  // @44
    uint32_t BeforeSclLow;     // @48：64 次采样中的低电平次数；采样失败为 0
    uint32_t BeforeSdaLow;     // @52
    uint32_t AfterSclLow;      // @56
    uint32_t AfterSdaLow;      // @60
    uint32_t BeforeEqual;      // @64：与 Profile 相同的字节数
    uint32_t AfterEqual;       // @68
    uint32_t BeforeDistinct;   // @72：不同取值个数；全同一个字节时为 1
    uint32_t AfterDistinct;    // @76
    uint32_t PhyConfig;        // @80：恢复后的 PHY_CONFIG
    uint32_t I2cSlave;         // @84：恢复后的 I2C_SLAVE_CONFIG1
    uint32_t DmaConfig;        // @88：恢复后的 DMA_CONFIG11
    uint32_t Schmitt;          // @92：VCCIO3_5_IOC 0x23C，bit2/3 为 SCL/SDA 施密特输入
    uint32_t Profile;          // @96：比较使用的 EDID 档位
    uint32_t HpdLevel;         // @100：复位后 HPD 保持撤销，为 0
} HRX_DIAG_DDC_RESET;  // 104 字节

// PHY 的出参：一次完整配置的汇总与逐步结果。Step 只填前 Count 项；步骤类型、块与偏移
// 取自 HrxBuildPhyPlan，Status/Written/Read/Extra/WaitMs 取自 HrxRunPhyPlan。
#define HRX_DIAG_PHY_STEP_MAX 64
typedef struct {
    uint32_t Kind;       // HRX_PHY_OP_*
    uint32_t Block;      // HRX_BLOCK_*；PHY_WRITE 时为 HRX_BLOCK_CONTROLLER
    uint32_t Offset;     // PHY_WRITE 为 PHY 地址，其余为块内偏移
    uint32_t Mask;
    uint32_t Value;
    uint32_t Status;     // HRX_PHY_STEP_*
    uint32_t Written;
    uint32_t Read;
    uint32_t Extra;
    uint32_t WaitMs;
} HRX_DIAG_PHY_STEP;  // 40 字节

typedef struct {
    uint32_t Version;       // @0：HRX_DIAG_PHY_VERSION
    uint32_t Size;          // @4：sizeof(HRX_DIAG_PHY)
    uint32_t Result;        // @8：HrxHwPhyConfigure 的返回值
    uint32_t DoneSteps;     // @12
    uint32_t FailedNum;     // @16：失败步顺序号；无失败为 0
    uint32_t FailedOffset;  // @20
    uint32_t Expected;      // @24
    uint32_t Read;          // @28
    uint32_t Count;         // @32：本次生成的步数（41，或每次上电后第一次的 63）
    uint32_t RefHz;         // @36：写入 GLOBAL_TIMER_REF_BASE 的频率
    uint32_t PhyConfig;     // @40：结束时的 PHY_CONFIG
    uint32_t SramStatus;    // @44：结束时的 SYS_GRF 0x384
    HRX_DIAG_PHY_STEP Step[HRX_DIAG_PHY_STEP_MAX]; // @48
} HRX_DIAG_PHY;  // 2608 字节

// AUDIO 的出参（GET，无入参）：接收控制器音频的最近一次读数（HRX-CAP-AUD-SRC）。只读、
// 不需要管理员、不访问硬件：SigLock 内整体复制 hrx.h 的 HRX_AUDIO 的对应字段，信号线程在
// 开、微调、重设与关时更新；没有信号线程或尚未开过音频时各字段为 0（Valid 为 0，按无效
// 打印）。本属性没有拒绝路径，Result 恒为 0；结果字段与其它属性同布局（主机单测按偏移
// 核对，tools/hrxdiag.ps1 统一核对版本与大小）。
typedef struct {
    uint32_t Version;         // @0：HRX_DIAG_AUDIO_VERSION
    uint32_t Size;            // @4：sizeof(HRX_DIAG_AUDIO)
    uint32_t Result;          // @8：本属性不访问硬件，恒为 0
    uint32_t Valid;           // @12：1 = 音频有效（已开且采样率为标准值之一）
    uint32_t SampleRate;      // @16：32000、44100 或 48000；无效时 0
    uint32_t AcrN;            // @20：最近一次 ACR 的 N
    uint32_t AcrCts;          // @24：最近一次 ACR 的 CTS
    uint32_t TmdsHz;          // @28：最近一次读到的 TMDS 时钟（Hz）
    uint32_t AupllHz;         // @32：最近一次按 AUPLL_CON0～CON2 算出的 AUPLL 频率（Hz）
    uint32_t Clksel138Write;  // @36：最近一次写 CLKSEL_CON(138) 的整字值；未写过时 0
    uint32_t Clksel138Read;   // @40：对应的读回值
    uint32_t Clksel139Write;  // @44：最近一次写 CLKSEL_CON(139) 的整字值（微调只写它）
    uint32_t Clksel139Read;   // @48：对应的读回值
    uint32_t Clksel140Write;  // @52：最近一次写 CLKSEL_CON(140) 的整字值；未写过时 0
    uint32_t Clksel140Read;   // @56：对应的读回值
    uint32_t Clkgate61Write;  // @60：最近一次写 CLKGATE_CON(61) 的整字值；未写过时 0
    uint32_t Clkgate61Read;   // @64：对应的读回值
    uint32_t FifoLevel;       // @68：最近一次读到的 FIFO 水位（目标 512）
    uint32_t OvfCount;        // @72：微调轮询读到上溢位（bit24）的次数
    uint32_t UnfCount;        // @76：微调轮询读到下溢位（bit25）的次数
    uint32_t ResetCount;      // @80：重设次数（上溢、下溢或采样率变化超过 1000 Hz）
    int32_t  Ppm;             // @84：当前生效的微调量（ppm）；0 = 未微调
    uint32_t TuneAgeMs;       // @88：最近一次微调距今的毫秒数；没有过微调时 0
    uint32_t AudioGeneration; // @92：音频状态代号（每次有效性或采样率变化加 1）
} HRX_DIAG_AUDIO;  // 96 字节

// READY 的出参（GET，无入参）：就绪结论（[HRX-CAP-CTRL] 的"就绪结论"）与最近一秒的交帧读数。
// 只读、不需要管理员、不访问硬件：SigLock 内拷出结论的代码、两项与一行正文，RingLock 内拷出引脚
// 最近一秒的读数。信号线程每一轮末尾更新结论，引脚每满一秒结算一次读数，判据读它而不必为统计
// 专门执行一段采集。Result 恒为 0。Text 是以 0 结尾的英文一行。
// 版本 2 在尾部追加信号与音频的代号、状态转换的总数、调试开关的剩余时间与驱动计数（hrx_calc.h 的
// HRX_SIG_COUNTERS），与结论在同一次持 SigLock 里拷出；版本 1 的 688 字节布局不变。
#define HRX_DIAG_READY_TEXT_BYTES 640u
#define HRX_DIAG_READY_RATE_NONE  0xFFFFFFFFu   // RateAgeMs：还没有最近一秒的读数（没有应用在采集）
typedef struct {
    uint32_t Version;          // @0：HRX_DIAG_READY_VERSION
    uint32_t Size;             // @4：sizeof(HRX_DIAG_READY)
    uint32_t Result;           // @8：恒为 0
    uint32_t Code;             // @12：HRX_READY_*（hrx_calc.h）；0 = 就绪
    uint32_t Video;            // @16：HRX_READY_VIDEO_*
    uint32_t Audio;            // @20：HRX_READY_AUDIO_*
    uint32_t RateCentiFps;     // @24：最近一秒交给应用的样本数 × 100 ÷ 秒数
    uint32_t RateInput;        // @28：其中的输入画面数
    uint32_t RateConvMaxUs;    // @32：最近一秒单帧格式转换的最长用时（微秒）
    uint32_t RateDropped;      // @36：最近一秒引脚流统计的丢帧增量
    uint32_t RateFifoOverflow; // @40：最近一秒缓冲环的 FIFO 上溢增量
    uint32_t RateAgeMs;        // @44：最近一秒读数结算距今的毫秒数；HRX_DIAG_READY_RATE_NONE = 没有读数
    char     Text[HRX_DIAG_READY_TEXT_BYTES]; // @48：结论一行，以 0 结尾
    uint32_t Generation;       // @688：信号代号（HRX_SIGNAL.Generation）
    uint32_t AudioGeneration;  // @692：音频代号（HRX_AUDIO.AudioGeneration）
    uint32_t EventTotal;       // @696：状态转换环写入过的项数（32 位回绕）
    uint32_t DebugRemainingMs; // @700：调试开关的剩余毫秒数；关着时 0
    HRX_SIG_COUNTERS Count;    // @704：驱动计数（104 字节）
} HRX_DIAG_READY;  // 808 字节
#define HRX_DIAG_READY_V1_SIZE 688u  // 版本 1 的大小：hrxdiag 仍接受旧驱动的这一份

// EVENTS 的出参（GET，无入参）：驱动计数与最近 32 次状态转换（hrx_calc.h 的 HRX_SIG_EVENT_RING）。
// 只读、不需要管理员、不访问硬件：计数、两个代号与环在同一次持 SigLock 里拷出，按从旧到新排在
// Item[0..Count-1]，其余项为 0。Now 是拷出时的中断时刻，与各项的 Time 同一时基（100 ns），
// 工具据它算各项距今多久。Result 恒为 0。
typedef struct {
    uint32_t Version;          // @0：HRX_DIAG_EVENTS_VERSION
    uint32_t Size;             // @4：sizeof(HRX_DIAG_EVENTS)
    uint32_t Result;           // @8：恒为 0
    uint32_t Count;            // @12：有效项数（不超过 32）
    uint32_t Total;            // @16：写入过的项数（32 位回绕）
    uint32_t Generation;       // @20：信号代号
    uint64_t Now;              // @24：拷出时的中断时刻（100 ns）
    uint32_t AudioGeneration;  // @32：音频代号
    uint32_t DebugRemainingMs; // @36：调试开关的剩余毫秒数；关着时 0
    HRX_SIG_COUNTERS Counters; // @40：驱动计数（104 字节）
    HRX_SIG_EVENT Item[HRX_SIG_EVENT_MAX]; // @144：从旧到新，每项 64 字节
} HRX_DIAG_EVENTS;  // 2192 字节

// DEBUG 的出参（GET，入参是 4 字节秒数）：0 关；1～600 打开该秒数，到期自动关；HRX_DEBUG_QUERY
// （0xFFFFFFFF）只查询。开与关要求管理员（非管理员时属性请求返回 STATUS_ACCESS_DENIED），查询不要求；
// 其余取值时属性请求返回 STATUS_INVALID_PARAMETER（与 POWER 的入参一致），开关不变。开关只在内存里，
// 不写注册表、不重启设备，移除设备即失效。不访问硬件，没有拒绝路径，Result 恒为 0。
typedef struct {
    uint32_t Version;      // @0：HRX_DIAG_DEBUG_VERSION
    uint32_t Size;         // @4：sizeof(HRX_DIAG_DEBUG)
    uint32_t Result;       // @8：恒为 0
    uint32_t Active;       // @12：1 = 开着
    uint32_t RemainingMs;  // @16：剩余毫秒数；关着时 0
    uint32_t Seconds;      // @20：最近一次打开的秒数；没有打开过时 0
} HRX_DIAG_DEBUG;  // 24 字节

// ---- 快照比较排除的项 ----
// PROBE 模式 0 判"下电后的快照与上电前相同"时排除这两项：SYS_GRF 0x384 与 GPIO2 0x070
// 是实时输入状态，上电序列不写它们，两次读数可以不同（[HRX-CAP-CTRL] 的"开发板读数"
// 记了实测的取值）。下标是 hrx_calc.h 的 HrxSnapRegs 的表顺序（20 与 28）；hrxdiag 与主机
// 单测用同一组下标（test/hrx/test_diag.c 的快照比较用例核对它们指向的寄存器）。
#define HRX_DIAG_SNAP_COMPARE_SKIP_COUNT 2
static const uint32_t HrxDiagSnapCompareSkip[HRX_DIAG_SNAP_COMPARE_SKIP_COUNT] = { 20u, 28u };
