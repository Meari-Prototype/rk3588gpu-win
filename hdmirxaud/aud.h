// aud.h：输入音频驱动 rk3588hdmirxaud.sys 的公共定义——设备上下文、资源常量与各文件的接口。
// 文档：HRX-CAP-AUD（docs/hdmi-rx/capture/audio/design.md 的"输入音频驱动"一节）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 框架是 KMDF + ACX（设计选择见 [HRX-CAP-AUD] 的"设计选择"）：头顺序为 wdm -> wdf -> acx，ACX 的
// 头与 acxstub.lib 的路径由 rk3588hdmirxaud.vcxproj 的 ACX_VERSION_* / KMDF_VERSION_* 给出。
// hrx_audio_if.h 是两个驱动共用的驱动间接口头（回调对象名、28 字节的状态消息与 48 字节的电平报告），
// 以相对路径包含，两个工程不共用源文件，只共用这一个头。
//
// 本驱动的代码分六个文件：
//   aud_driver.c  入口、设备分派、资源与 _DSD 解析、驱动间回调的登记与状态接收；
//   aud_log.c     日志（64 KB 内存环 + 工作项落盘，照 hdmirx/hrx_log.c 另写的精简版）；
//   aud_i2s.c     I2S7 从模式接收与 DMAC2 的循环传输；
//   aud_circuit.c 录音电路（桥引脚与主机引脚、格式表、插孔）；
//   aud_stream.c  ACX 实时流、DMA 包完成通知、静音时钟、输入电平报告与短时接收自检；
//   aud_calc.h    包长度、帧数、静音时钟周期、DMA 环几何、格式列表与输入电平的纯函数（主机单测直接包含）。

#pragma once

#include <wdm.h>
#include <ntstrsafe.h>
#include <acpiioct.h>
#include <wdf.h>
// KS 与音频的结构不用共享头的 ks.h / mmreg.h / ksmedia.h：它们面向用户态（依赖 windef 的
// WORD、BOOL、NEAR 一类类型，内核 C 模式编译不过），本驱动需要的 KSDATAFORMAT、
// WAVEFORMATEXTENSIBLE 与两个波形结构的布局镜像在 aud_circuit.c 另写（字节布局与
// ksmedia.h 的 pshpack1 版本一致，ACX 按内存解析）；GUID 常量同样在那里自行定义
// （照 aud_i2s.c 对 pl330dma 接口 GUID 的同一做法）。
#include <acx.h>
// 两个驱动共用：回调对象 \Callback\RkHdmiRxAudio 的名字、消息布局与消息核对（无内核头依赖之外的依赖）
#include "..\hdmirx\hrx_audio_if.h"
// 录音端点的纯函数（包长度、静音时钟周期、DMA 环几何；不含内核头，主机单测直接包含）
#include "aud_calc.h"

// 设备上下文与内核内存的池标签
#define AUD_POOL_TAG 'DUAR'

// HRXA 的 _CRS 资源要求（窗口基址 AUD_I2S_BASE、长度 AUD_I2S_LEN 与核对函数）与 _DSD 的要求
// （rockchip,dma 为 AUD_DSD_DMA_NAME、rockchip,rx 小于 AUD_DSD_RX_REQUEST_MAX，解析函数
// AudCalcParseDsd）在 aud_calc.h，主机单测以开发板上收到的资源与缓冲核对它们。

// ---- PMU1 与 CRU（aud_i2s.c）----
// HRXA 的 _CRS 只带 I2S7 的寄存器窗口，PMU1 与 CRU 由本驱动自映射。基址见
// docs/external/rk3588-hdmirx/README.md 的"电源域"（PMU1 0xFD8D8000）与"时钟"（CRU 0xFD7C0000）。
#define AUD_PMU1_PHYS    0xFD8D8000ULL  // PMU1 基址：PD_VO1 的请求位与完成位（只读）
#define AUD_PMU1_MAP_LEN 0x1000u        // 只用到 0x294，映射 4 KB
#define AUD_CRU_PHYS     0xFD7C0000ULL  // CRU 基址：CLKGATE_CON 与 SOFTRST_CON（读写）
#define AUD_CRU_MAP_LEN  0x1000u        // 只用到 0xAF4，映射 4 KB

// PMU1 的 PD_VO1 位（external README"电源域"；取值与采集驱动 hdmirx/hrx_regs.h 相同，另写不共用）
#define AUD_PMU1_PD_VO1_REQ_OFF  0x150u // bit3：0 = 请求上电，1 = 请求下电
#define AUD_PMU1_PD_VO1_DONE_OFF 0x290u // bit18：1 = 已上电
#define AUD_PMU1_PD_VO1_REQ_BIT  3u
#define AUD_PMU1_PD_VO1_DONE_BIT 18u

// CRU 的偏移与位（clk-rk3588.c 的 CLKGATE_CON(59)/(60)、SOFTRST_CON(60)；external README"时钟"：
// CLKGATE_CON(n) = 0x800 + 4n、SOFTRST_CON(n) = 0xA00 + 4n；门控位 1 = 门关，复位位 1 = 复位有效）
#define AUD_CRU_CLKGATE_59_OFF    0x8ECu
#define AUD_CRU_CLKGATE_60_OFF    0x8F0u
#define AUD_CRU_SOFTRST_60_OFF    0xAF0u
#define AUD_GATE_HCLK_VO1_ROOT_BIT 2u   // CLKGATE_CON(59)：HCLK_VO1 的根门（访问前提）
#define AUD_GATE_HCLK_VO1_BIT      9u   // CLKGATE_CON(59)：HCLK_VO1（访问前提）
#define AUD_GATE_HCLK_I2S7_BIT     0u   // CLKGATE_CON(60)：HCLK_I2S7_8CH
#define AUD_GATE_MCLK_I2S7_RX_BIT  3u   // CLKGATE_CON(60)：MCLK_I2S7_8CH_RX
#define AUD_RST_H_I2S7_BIT         0u   // SOFTRST_CON(60)：SRST_H_I2S7_8CH
#define AUD_RST_M_I2S7_RX_BIT      3u   // SOFTRST_CON(60)：SRST_M_I2S7_8CH_RX
// 两个寄存器共用的整字写值 0x00090000（写法见 aud_i2s.c 的 AudI2sStart，对两个寄存器各一笔
// 整字直写、不读改写）：高 16 位写使能置 bit0 与 bit3，低 16 位写 0——CLKGATE_CON(60) 的
// bit0、bit3 两门控开（门控位 1 = 门关），SOFTRST_CON(60) 的 bit0、bit3 两复位撤（复位位 1 = 复位有效）。
// CRU 只写这两个寄存器的这四位，不开关 PD_VO1 与共用的父时钟。
#define AUD_CRU_I2S_WRITE ((ULONG)(((1u << AUD_GATE_HCLK_I2S7_BIT) | (1u << AUD_GATE_MCLK_I2S7_RX_BIT)) << 16))

// ---- I2S7 的寄存器与位（aud_i2s.c）----
// 偏移与位见厂商 rockchip_i2s_tdm.h（[HRX-CAP-AUD] 的"I2S7 与 DMAC2"表）；序列见 aud_i2s.c 的文件头。
#define AUD_I2S_RXCR_OFF   0x04u   // 接收控制：格式、声道数与有效位
#define AUD_I2S_CKR_OFF    0x08u   // 时钟控制：主从选择
#define AUD_I2S_DMACR_OFF  0x10u   // DMA 控制：请求开关与门限
#define AUD_I2S_XFER_OFF   0x1Cu   // 传输开始：RXS
#define AUD_I2S_CLR_OFF    0x20u   // 自清位：清接收 FIFO
#define AUD_I2S_RXDR_OFF   0x28u   // 接收 FIFO 数据口（DMA 的源地址 = 窗口基址 + 0x28）
#define AUD_I2S_CKR_MSS_BIT    27u          // 1 = 从模式（位时钟输入；TRM 第 22 章 I2S_CKR）
#define AUD_I2S_RXCR_CFG_MASK  0x1DFFFu     // 有效位 [4:0]、格式 [6:5]、声道 [16:15] 等组合掩码
#define AUD_I2S_RXCR_CFG_VAL   0x0000Fu     // 标准 I2S、2 声道、有效位 16（VDW = 16 - 1）
#define AUD_I2S_DMACR_RDL_MASK 0x001F0000u  // [20:16] 接收 DMA 门限（单位：字）
#define AUD_I2S_DMACR_RDL_VAL   (7u << 16)   // 门限 8 字（字段 7），等于 pl330dma 一次突发 32 字节；
                                             // 厂商不写 RDL（运行值为缺省水线 16 字），取 8 字对从模式更保守
#define AUD_I2S_DMACR_RDE_BIT  24u          // 1 = 接收 DMA 请求开
#define AUD_I2S_XFER_RXS_BIT   1u           // 1 = 开始接收
#define AUD_I2S_CLR_RXC_BIT    1u           // 写 1 清接收 FIFO，清完硬件自动回 0
#define AUD_I2S_RX_WAIT_MS     50u          // 厂商设备树 rockchip,i2s-rx-wait-time-ms 的参考值

// ---- RxSelfTest 的调试自测（aud_i2s.c）----
// 注册表 Parameters\RxSelfTest（REG_DWORD，缺省 0）为 1 时设备启动后接收 2 秒：缓冲按 48 kHz
// 立体声 16 位的 2 秒给（384 000 字节，两包），日志写 DMA 位置前进的字节数与非零样本数。
#define AUD_SELFTEST_BUFFER_BYTES (384000u)
#define AUD_SELFTEST_PERIOD_BYTES (192000u)
#define AUD_SELFTEST_RUN_MS       2000u

// ---- PL330DMA 的接口（aud_i2s.c 使用）----
// 声明照 audio\Rockchip-Windows-Drivers\drivers\include\pl330dma.h 另写（与 aud_log.c 同一做法：
// 不包含社区树的头，避免跨树依赖），名称与布局逐项一致；GUID 值在 aud_i2s.c 给同值常量。
typedef void (*PDMA_NOTIFICATION_CALLBACK)(PVOID context);
typedef HANDLE (*PGET_HANDLE)(PVOID Context, int Idx);
typedef BOOLEAN (*PFREE_HANDLE)(PVOID Context, HANDLE Handle);
typedef VOID (*PSTOP_DMA)(PVOID Context, HANDLE Handle);
typedef VOID (*PGET_THREAD_REGISTERS)(PVOID Context, HANDLE Handle, UINT32 *cpc, UINT32 *sa, UINT32 *da);
typedef NTSTATUS (*PSUBMIT_AUDIO_DMA)(PVOID Context, HANDLE Handle, BOOLEAN fromDevice,
                                      UINT32 srcAddr, UINT32 dstAddr, UINT32 len, UINT32 periodLen);
typedef NTSTATUS (*PSUBMIT_DMA)(PVOID Context, HANDLE Handle, BOOLEAN fromDevice, PMDL pMDL, UINT32 dstAddr);
typedef NTSTATUS (*PREGISTER_NOTIFICATION_CALLBACK)(PVOID Context, HANDLE Handle, PDEVICE_OBJECT Fdo,
                                                    PDMA_NOTIFICATION_CALLBACK NotificationCallback,
                                                    PVOID CallbackContext);
typedef NTSTATUS (*PUNREGISTER_NOTIFICATION_CALLBACK)(PVOID Context, HANDLE Handle,
                                                      PDMA_NOTIFICATION_CALLBACK NotificationCallback,
                                                      PVOID CallbackContext);
typedef struct _PL330DMA_INTERFACE_STANDARD {
    INTERFACE                               InterfaceHeader;
    PGET_HANDLE                             GetChannel;
    PFREE_HANDLE                            FreeChannel;
    PSTOP_DMA                               StopDMA;
    PGET_THREAD_REGISTERS                   GetThreadRegisters;
    PSUBMIT_AUDIO_DMA                       SubmitAudioDMA;
    PSUBMIT_DMA                             SubmitDMA;    // pl330dma 预留，本驱动不用
    PREGISTER_NOTIFICATION_CALLBACK         RegisterNotificationCallback;
    PUNREGISTER_NOTIFICATION_CALLBACK       UnregisterNotificationCallback;
} PL330DMA_INTERFACE_STANDARD, *PPL330DMA_INTERFACE_STANDARD;

// DMA 周期回调：pl330dma 的 DPC（DISPATCH_LEVEL）上调用，不得等待、不得触页。
typedef VOID (*AUD_DMA_NOTIFY_USER)(PVOID Context);

// 设备上下文先给标签前置声明（实时流上下文的 DevCtx 指向它；两个上下文互相引用）
struct _AUD_DEVICE_CONTEXT;

// 实时流的上下文（aud_stream.c）：每条流一份，随 ACX 流对象分配并清零
// （WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE 交给 AcxRtStreamCreate）。两块内存都归流所有：
//   - ACX 的包缓冲：AllocateRtPackets 按引擎请求的包数与包大小分配，每包一块整页的非分页内存
//     （几何见 aud_calc.h 的 AudCalcPacketAlloc），FreeRtPackets 释放；
//   - DMA 的循环缓冲：PrepareHardware 分配 AUD_DMA_RING_BYTES 字节（4 GB 以下、物理连续、
//     不可缓存），交给 AudI2sStartOwned 作 DMA 目的，流销毁时释放。
// 每个 DMA 周期通知把环上新写入的字节复制进包缓冲；静音时钟向包缓冲写零。
typedef struct _AUD_STREAM_CONTEXT {
    ACXSTREAM    Stream;              // 所属 ACX 流对象
    struct _AUD_DEVICE_CONTEXT *DevCtx;  // 所属设备上下文（I2S7/DMA 接口与端点状态都在设备侧）
    ACXDATAFORMAT Format;             // 流的数据格式（引擎按它建流；三种 PCM 之一）
    ULONG        Fs;                  // 采样率（AcxDataFormatGetSampleRate）
    ULONG        BytesPerFrame;       // 一帧字节数（16 位 2 声道 = 4）
    ULONG        Serial;              // 本流的序号（建流时取设备上下文的流水号，工作项核对）
    // ACX 的包缓冲（下面 7 项在 CountersLock 内发布与摘除；DPC 在同一把锁内核对后才写入）
    ULONG        PacketCount;         // 包数（1 或 2；0 = 未分配）
    ULONG        PacketBytes;         // 每包的字节数（ACX_RTPACKET.RtPacketSize）
    ULONG        PacketAllocBytes;    // 每包那一块缓冲的字节数（整页）
    ULONG        FirstPacketOffset;   // 包 0 在它那块缓冲内的偏移（两包时包 0 结束于页尾）
    PUCHAR       PacketBuf[AUD_CALC_MAX_PACKETS];  // 每包那一块缓冲的起始地址
    PMDL         PacketMdl[AUD_CALC_MAX_PACKETS];  // 每块缓冲的 MDL（ACX_RTPACKET.RtPacketBuffer）
    PACX_RTPACKET Packets;            // 交给 ACX 的描述符数组（FreeRtPackets 按它核对）
    // DMA 的循环缓冲
    PVOID        DmaRing;             // 虚拟地址（PrepareHardware 分配，流销毁时释放）
    ULONG        DmaRingPhysLow;      // 物理地址低 32 位（DMA 目的）
    // 状态与计数（Running 与 Mode 由持 EpApplyMutex 的路径改写；计数在 CountersLock 内读写）
    BOOLEAN      Running;             // 引擎已 Run（Pause 后 FALSE）
    BOOLEAN      Prepared;            // 流的 PrepareHardware 已过（ReleaseHardware 后 FALSE）
    UCHAR        Mode;                // 0 = 未应用（AUD_STREAM_MODE_OFF）、1 = DMA、2 = 静音时钟
    PEX_TIMER    SilenceTimer;        // 静音时钟：高分辨率计时器（建流时 ExAllocateTimer，流销毁时
                                      // ExDeleteTimer；周期见 aud_calc.h 的 AudCalcSilenceTimerMs）
    BOOLEAN      TimerOn;             // SilenceTimer 已置为周期运行
    KSPIN_LOCK   CountersLock;        // 包缓冲的发布、下面的计数与 Mode 的读写（引擎回包与两个 DPC 都会访问）
    ULONGLONG    MBytes;              // 已写进包缓冲的累计字节数（整帧；ReleaseHardware 清 0）
    ULONGLONG    CompletedBytes;      // 已通知引擎完成的累计字节数
    ULONGLONG    CompletedPackets;    // 已通知完成的累计包数（通知的包序号取它）
    ULONG        LastPos;             // 上一次读到的 DMA 写位置（环内的字节偏移；进 DMA 模式时取当时的写位置）
    LARGE_INTEGER PrevQpc;            // 上一次完成通知的时刻（= 其后第一个包的开始时刻，同批的后续包再逐个
                                      // 加包时长；从停止进入运行时取当时）
    LARGE_INTEGER LastQpcStart;       // 最近一个完成包的开始时刻（GetCapturePacket 的出参）
    LARGE_INTEGER QpcFreq;            // QPC 频率（建流时取）
    LARGE_INTEGER SilenceStartQpc;    // 进入静音时钟的时刻
    ULONGLONG    SilenceBaseBytes;    // 进入静音时钟时的 MBytes（静音的目标位置从它起算）
    // 输入电平的统计窗口（CountersLock 内读写；进入 DMA 或静音时钟时清 0，流前进满 1 秒结算一次，
    // 见 aud_calc.h 的 AudCalcLevelScan 与 AudCalcLevelWindowDue）。计数用 unsigned int，与纯函数的
    // 出参同型（ULONG 是 unsigned long，指针类型不同会告警）。
    ULONGLONG    LvBytes;             // 窗口内流前进的字节数（含静音时钟写的零与积压时跳过的字节）
    unsigned int LvSamples;           // 窗口内从 DMA 环复制进包缓冲的样本数（静音时钟为 0）
    unsigned int LvRingNonzero;       // 其中 DMA 环一侧不为 0 的样本数
    unsigned int LvRingPeak;          // DMA 环一侧的绝对值最大值（0～32768）
    unsigned int LvAcxNonzero;        // 包缓冲一侧（交给 ACX）不为 0 的样本数
    unsigned int LvAcxPeak;           // 包缓冲一侧的绝对值最大值
} AUD_STREAM_CONTEXT, *PAUD_STREAM_CONTEXT;

// 由 ACX 流对象取流上下文（实时流的三种应用模式 AUD_STREAM_MODE_* 定义在 aud_calc.h）
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(AUD_STREAM_CONTEXT, AudGetStreamContext)

// 流上下文的池标签（包大小的上限是 aud_calc.h 的 AUD_CALC_PACKET_MAX）
#define AUD_STREAM_POOL_TAG     'SUAR'

// 设备上下文：EvtDeviceAdd 里由框架分配并清零（WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE）。
// 资源与 _DSD 记录物理值；I2S7 的映射与 DMA 的通道在 AudI2sHardwarePrepare / AudI2sStart 建立；
// 录音端点在 PrepareHardware 里建电路，流由电路的建流回调建立。
typedef struct _AUD_DEVICE_CONTEXT {
    WDFDEVICE  Device;               // WDF 设备对象
    // 关机通知（IRP_MJ_SHUTDOWN）：PrepareHardware 末尾登记、ReleaseHardware 撤销。
    BOOLEAN    ShutdownRegistered;   // TRUE = IoRegisterShutdownNotification 已成功登记（只登记一次）
    // EvtDevicePrepareHardware 解析出的资源（物理基址；映射在 AudI2sHardwarePrepare）
    ULONG64    I2sBase;              // 寄存器窗口物理基址（AUD_I2S_BASE）
    ULONG      I2sLength;            // 窗口长度（AUD_I2S_LEN）
    ULONG      IrqVector;            // 第一个中断描述符的向量（翻译后）
    // EvtDevicePrepareHardware 读出的 _DSD（DMA 接口的打开与 GetChannel 用）
    CHAR       DmaName[8];           // rockchip,dma 的值（"DMA2"，含结尾 0）
    ULONG      RxRequest;            // rockchip,rx 的值（HRXA 写 21；ACPI 交来 4 或 8 字节的整数）
    // 驱动间回调（HRX-CAP-AUD-IF）：登记与最近一次收到的状态
    KSPIN_LOCK       AudIfLock;      // 保护登记句柄与下面三项
    PCALLBACK_OBJECT AudIfObject;    // 回调对象（PrepareHardware 建立，ReleaseHardware 释放引用）
    PVOID            AudIfReg;       // ExRegisterCallback 的登记句柄（NULL = 未登记）
    HRX_AUDIO_MSG    AudIfLast;      // 最近一次收到的状态消息（类型 1 且核对通过）
    ULONG            AudIfStatusCount; // 收到的状态消息计数
    // I2S7 接收与 DMA（aud_i2s.c）
    PVOID    I2sVirtual;             // I2S7 寄存器窗口的虚拟地址（NULL = 未映射）
    PVOID    Pmu1Virtual;            // PMU1 的虚拟地址（只读；NULL = 未映射）
    PVOID    CruVirtual;             // CRU 的虚拟地址（读写；NULL = 未映射）
    BOOLEAN  RxSelfTest;             // 注册表 Parameters\RxSelfTest（缺省 0）
    PL330DMA_INTERFACE_STANDARD DmaInterface; // pl330dma 的接口（HardwarePrepare 经 WDF 目标取）
    BOOLEAN  DmaInterfaceValid;      // DmaInterface 的函数指针可调（取接口成功）
    KSPIN_LOCK I2sLock;              // 保护 I2sRunning 与下面两个通知指针
    BOOLEAN  I2sRunning;             // I2S7 接收与 DMA 正在运行（AudI2sStart 成功后）
    BOOLEAN  DmaBufferOwned;         // 循环缓冲归调用方所有（AudI2sStartOwned 置 1：录音流在
                                     // 流的生命期内复用它，AudI2sStop 不释放；AudI2sStart
                                     // 自分配的缓冲为 FALSE，停止时释放）
    HANDLE   DmaChannel;             // GetChannel 取的通道句柄（运行中非 NULL）
    PVOID    DmaBuffer;              // 循环缓冲的虚拟地址（运行中非 NULL）
    ULONG    DmaBufferPhysLow;       // 循环缓冲物理地址的低 32 位（DMA 目的与位置计算）
    ULONG    DmaBufferBytes;         // 循环缓冲字节数
    ULONG    DmaPeriodBytes;         // 一包的字节数（pl330dma 的周期事件粒度）
    volatile LONG DmaNotifyCount;    // 收到的周期通知计数（pl330dma 的 DPC 里累加）
    AUD_DMA_NOTIFY_USER DmaNotify;   // 录音流安装的周期回调（NULL = 只计数）
    PVOID    DmaNotifyContext;       // 周期回调的上下文
    // 录音端点：电路与插孔在 aud_circuit.c，流与状态应用在 aud_stream.c
    ACXCIRCUIT Circuit;              // 录音电路（PrepareHardware 建立，ReleaseHardware 移除）
    ACXPIN    HostPin;               // 主机引脚（格式变化通知用）
    BOOLEAN   CircuitAdded;          // AcxDeviceAddCircuit 已调（重复 PrepareHardware 防重加）
    KSPIN_LOCK EpLock;               // 保护 EpStream、EpStreamSerial 与工作项状态标志
    PAUD_STREAM_CONTEXT EpStream;    // 当前流上下文（NULL = 无流；同一时刻至多一条）
    ULONG     EpStreamSerial;        // 流的流水号（建流加 1；工作项按它核对，防旧流指针复用）
    ULONG     EpFormatFs;            // 已发格式变化通知时的输入采样率（0 = 未发过；恢复一致时清 0）
    KMUTEX    EpApplyMutex;          // 流的模式应用与销毁的串行化（引擎回调、工作项共用）。用 KMUTEX
                                     // 而不用 FAST_MUTEX：持有期间 IRQL 仍为 PASSIVE，只停普通内核 APC，
                                     // 模式应用里 I2S 启停写寄存器之前的日志同步落盘（文件 I/O 要求
                                     // PASSIVE 且特殊内核 APC 可达）才能执行
    PDRIVER_OBJECT EpDriverObject;   // DriverEntry 交来的驱动对象（工作项的 IoObject）
    BOOLEAN   EpReady;               // EpApplyMutex、EpLock 与 EpIdleEvent 已初始化（AudStreamPrepareDevice
                                     // 置位）。FALSE 时 PrepareHardware 在这一步之前已失败：收尾不等待、
                                     // 不释放（清零的事件不能等待：等待链表的指针为 NULL）
    PIO_WORKITEM EpWorkItem;         // 预先分配的一份工作项（状态变化后的应用与通知）
    KEVENT    EpIdleEvent;           // 置位 = 工作项不在排队或执行（收尾等它，最多 AUD_EP_IDLE_WAIT_MS）
    LONG      EpPending;             // 1 = 工作项在排队或正在运行
    LONG      EpStopped;             // 1 = 收尾已开始：不再排队
    LONG      EpDirty;               // 1 = 有待处理的状态变化（回调消息或电路建成后的补应用）
    // 电平报告（aud_stream.c）：录音流的 DPC 结算一个窗口后把报告放进 LevelMsg、置 EpLevelDirty 并排
    // 端点工作项，工作项写判读并经回调对象发出（下面四项在 EpLock 内读写）
    LONG      EpLevelDirty;          // 1 = 有待发的电平报告
    HRX_AUDIO_LEVEL_MSG LevelMsg;    // 待发的报告（新结算的覆盖未发的旧报告）
    BOOLEAN   LevelSilenceClock;     // 待发的报告取自静音时钟
    ULONG     LevelSerial;           // 待发报告所属流的序号
    ULONG     LevelLastVerdict;      // 上一次写进日志的判读（aud_calc.h 的 AUD_LEVEL_*；只由工作项读写）
    ULONG     LevelLastSerial;       // 它所属流的序号（换了流从"无结论"重新起算；只由工作项读写）
    // 短时接收自检（aud_stream.c 的 AudStreamProbe）：没有录音流时开 I2S7 接收约 100 ms 看有没有样本
    BOOLEAN   ProbeActive;           // 自检的接收正在运行（EpApplyMutex 内读写；录音流要开 DMA 时先停它）
    BOOLEAN   ProbeHaveGeneration;   // 做过自检（ProbeGeneration 有效；只由工作项读写）
    ULONG     ProbeGeneration;       // 上一次自检时的状态代号（同一代号只自检一次）
} AUD_DEVICE_CONTEXT, *PAUD_DEVICE_CONTEXT;

// 由 WDF 对象取设备上下文
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(AUD_DEVICE_CONTEXT, AudGetContext)

// 日志级别字母（aud_log.c：行首 "[秒.微秒] L hdmirxaud: "）
#define AUD_LOG_ERROR   'E'
#define AUD_LOG_WARNING 'W'
#define AUD_LOG_INFO    'I'
#define AUD_LOG_DEBUG   'D'

// ---- aud_log.c ----
// 写一行进内存环并排落盘；正文英文，任何 <= DISPATCH_LEVEL 的 IRQL 可调。
VOID AudLogLine(CHAR Level, PCSTR Format, ...);
// 同一原因（短字符串字面量）只在第一次写行，其后只计数；任何 <= DISPATCH_LEVEL 可调。
VOID AudLogRejectOnce(CHAR Level, PCSTR Reason, PCSTR Format, ...);
// DriverEntry 初始化锁与互斥体。
VOID AudLogInit(VOID);
// PrepareHardware：建落盘工作项（失败回状态，设备启动失败）。PASSIVE。
NTSTATUS AudLogAttachDevice(PDEVICE_OBJECT DeviceObject);
// ReleaseHardware 与上下文清理：不再排队，等正在运行的一轮结束（最多 AUD_LOG_DETACH_WAIT_MS，到时限
// 工作项保留不释放），剩余行同步落盘并关文件（落盘互斥体最多等 AUD_LOG_FILE_MUTEX_WAIT_MS）。
// 可重复调用。
VOID AudLogDetachDevice(VOID);
// 落盘工作项还挂着（PrepareHardware 建过、还没有被 AudLogDetachDevice 收掉）：上下文清理按它判
// "ReleaseHardware 没有收尾"。任何 IRQL（只读一个指针的拷贝）。
BOOLEAN AudLogAttached(VOID);
// 写硬件寄存器之前同步落盘（aud_i2s.c 使用）。PASSIVE。
VOID AudLogPersist(VOID);
// 停文件 I/O：Flush 为 1 先落盘再关文件（系统关机的通知回调：文件系统还在），为 0 只置位
// （离开 D0 与上下文清理：文件系统可能已关闭）。只在 PASSIVE_LEVEL 生效。
VOID AudLogStopFile(int Flush);

// ---- aud_i2s.c ----
// PrepareHardware 末尾：读调试开关 RxSelfTest、自映射 PMU1（只读）/CRU/I2S7 窗口、
// 按 _DSD 打开 \DosDevices\<rockchip,dma> 取 pl330dma 的接口。PASSIVE。失败设备启动失败。
NTSTATUS AudI2sHardwarePrepare(PAUD_DEVICE_CONTEXT Ctx);
// ReleaseHardware：停止接收与 DMA（正在运行时）、释放通道与缓冲、解除三处映射。PASSIVE。
// PrepareHardware 失败后框架仍调 ReleaseHardware，可重复调用、可容忍半初始化。
VOID AudI2sHardwareRelease(PAUD_DEVICE_CONTEXT Ctx);
// 接收一段做自测（RxSelfTest 为 1 时 PrepareHardware 调）：按 AUD_SELFTEST_* 的缓冲与包长
// 接收 AUD_SELFTEST_RUN_MS 毫秒，日志写位置前进字节数、周期通知数与非零样本数，然后停止。
// 自测失败只写日志，设备启动仍然成功（本开关只是上板前的单独验证手段）。
VOID AudI2sSelfTest(PAUD_DEVICE_CONTEXT Ctx);
// aud_i2s.c 的接口：开始接收（访问判定、CRU 门控与复位、I2S7 从模式配置与清 FIFO、
// 分配循环缓冲并提交 DMA、开 DMA 请求与接收，等 50 ms）。BufferBytes 与 PeriodBytes 由
// 调用方按流的缓冲与两包切分给（PeriodBytes 须整除 BufferBytes 且按 32 字节对齐）。PASSIVE。
NTSTATUS AudI2sStart(PAUD_DEVICE_CONTEXT Ctx, ULONG BufferBytes, ULONG PeriodBytes);
// 停止：停接收、关 DMA 请求、注销通知、停并释放通道、清接收 FIFO、释放自分配的缓冲
// （AudI2sStart 的缓冲在停止时释放；AudI2sStartOwned 的自有缓冲归录音流，这里不释放，
// 由流销毁时释放）。
// 门控与复位保持已开（重开在 AudI2sStart 里重写一遍，寄存器写是幂等的）。PASSIVE。
NTSTATUS AudI2sStop(PAUD_DEVICE_CONTEXT Ctx);
// 读当前写位置（GetThreadRegisters 的 da 减缓冲物理基址，字节偏移）。未运行或通道不在时回 FALSE。
BOOLEAN AudI2sWritePosition(PAUD_DEVICE_CONTEXT Ctx, ULONG *Position);
// 安装 DMA 周期回调（开始接收之前调；回调在 pl330dma 的 DPC 上运行）。传 NULL 恢复只计数。
VOID AudI2sSetNotify(PAUD_DEVICE_CONTEXT Ctx, AUD_DMA_NOTIFY_USER Callback, PVOID CallbackContext);
// 只在已安装的回调上下文等于 CallbackContext 时摘除 DMA 周期回调（流销毁用：旧流销毁时不摘
// 新流装上的回调）。返回 TRUE 表示摘除了。
BOOLEAN AudI2sClearNotifyIfOwner(PAUD_DEVICE_CONTEXT Ctx, PVOID CallbackContext);

// 录音流的开始接收：与 AudI2sStart 同一次序与同一日志，但循环缓冲由调用方提供并
// 自有（录音流在流的生命期内复用它，因此停止时不释放，由流销毁时释放；
// DmaBufferOwned 置 1）。Buffer 为非分页的系统空间地址（MmAllocateContiguousNodeMemory），
// BufferPhysLow 是它的物理地址低 32 位。其余要求与 AudI2sStart 相同（周期整除缓冲、
// 32 字节对齐）。PASSIVE。
NTSTATUS AudI2sStartOwned(PAUD_DEVICE_CONTEXT Ctx, PVOID Buffer, ULONG BufferPhysLow,
                          ULONG BufferBytes, ULONG PeriodBytes);

// ---- aud_circuit.c ----
// PrepareHardware：建录音电路（电路、主机与桥两个引脚、插孔、三种 PCM 的格式表并指明
// 缺省格式）并 AcxDeviceAddCircuit。PASSIVE。失败设备启动失败；重复启动时先移除旧电路重建。
NTSTATUS AudCircuitPrepareHardware(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx);
// ReleaseHardware：AcxDeviceRemoveCircuit 把电路从设备移除，电路由 ACX 删除（引脚、插孔与格式
// 随之回收），本驱动只清句柄。可重复调用。
VOID AudCircuitReleaseHardware(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx);
// 主机引脚的 raw 格式列表跟随输入（端点工作项每收到一条状态调用）：Valid = 1、采样率 X 时列表只留
// X、缺省为 X（判定见 aud_calc.h 的 AudCalcFormatListTarget），增删在 ACX 的列表迭代之间成组
// 提交；Valid = 0 时不动。电路还没建成时直接返回（建成后 PrepareHardware 再排一次工作项）。PASSIVE。
VOID AudCircuitFollowInput(PAUD_DEVICE_CONTEXT Ctx, ULONG Valid, ULONG SampleRate);

// ---- aud_driver.c（驱动间接口）----
// 经回调对象 \Callback\RkHdmiRxAudio 发一份电平报告（类型 3）。回调对象未登记（设备在启动前或收尾后）
// 时不发。PASSIVE（端点工作项）：对方的回调在本线程上同步执行。
VOID AudAudioIfSendLevel(PAUD_DEVICE_CONTEXT Ctx, const HRX_AUDIO_LEVEL_MSG *Msg);

// ---- aud_stream.c ----
// DriverEntry：记下驱动对象（端点工作项的 IoObject，系统在工作项例程返回前保持映像加载）。
VOID AudStreamDriverEntry(PDRIVER_OBJECT DriverObject);
// PrepareHardware：初始化端点的工作项、锁与事件（状态变化后的模式应用与 ACX 通知的载体）。
// PASSIVE。失败设备启动失败（上一轮的工作项仍在执行时同样失败）。
NTSTATUS AudStreamPrepareDevice(WDFDEVICE Device, PAUD_DEVICE_CONTEXT Ctx);
// ReleaseHardware：没有初始化过（EpReady 为 FALSE）时直接返回；否则置停止标志、等工作项空闲
// （最多 AUD_EP_IDLE_WAIT_MS）后反初始化并释放，超时写原因并保留工作项。可重复调用。PASSIVE。
VOID AudStreamReleaseDevice(PAUD_DEVICE_CONTEXT Ctx);
// ReleaseHardware：持 EpApplyMutex（最多等 AUD_EP_IDLE_WAIT_MS）调 AudI2sHardwareRelease，与模式
// 应用的启停接收互斥；EpReady 为 FALSE 时直接调用；等不到时写原因，三处映射保留。PASSIVE。
VOID AudStreamReleaseI2s(PAUD_DEVICE_CONTEXT Ctx);
// 电路的建流回调（AcxCircuitInitAssignAcxCreateStreamCallback 登记的那个）转入本文件：
// 登记流回调与实时流回调、建实时流（AcxRtStreamCreate 消费 StreamInit，ACX 经它取得流对象），
// 新流登记为当前流（序号加 1，旧流到达的工作项随之失效）。SignalProcessingMode 只写进建流
// 日志（可为 NULL）。PASSIVE。
NTSTATUS AudStreamCreate(WDFDEVICE Device, ACXCIRCUIT Circuit, ACXPIN Pin,
                         PACXSTREAM_INIT StreamInit, ACXDATAFORMAT StreamFormat,
                         const GUID *SignalProcessingMode);
// 驱动间状态有变化（AudAudioIfCallback 存完消息后调用；PrepareHardware 建成电路后再调一次，让电路
// 建成之前到达的状态也应用到格式列表）：标记待处理并排队工作项；工作项让格式列表跟随输入、在采样率
// 不符时发格式变化通知、将正在运行的流切到 DMA 或静音时钟，没有录音流时做一次短时接收自检。
// 任何 <= DISPATCH_LEVEL 可调（回调在 ExNotifyCallback 的调用者 IRQL 上运行）。
VOID AudStreamNotifyStatus(PAUD_DEVICE_CONTEXT Ctx);
// RxSelfTest 调试开关的自测（PrepareHardware 末尾调）：持 EpApplyMutex 调 AudI2sSelfTest，与端点
// 工作项的短时接收自检和录音流的启停互斥（I2S7 与 DMA 只有一套）。开关为 0 时直接返回。PASSIVE。
VOID AudStreamSelfTest(PAUD_DEVICE_CONTEXT Ctx);
