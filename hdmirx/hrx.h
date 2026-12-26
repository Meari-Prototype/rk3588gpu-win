// hrx.h：采集驱动 rk3588hdmirx.sys 的设备上下文与模块间公共定义。
// 文档：HRX-CAP-AVS
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 设备上下文由 Add 回调分配并挂到 KSDEVICE 的 Context 上，各设备回调经 Device->Context 取回。
// 资源解析结果、寄存器块映射、只读快照与接收控制器状态已加入本文件的 HRX_DEVICE
// （[HRX-CAP-AVS] 的"生命周期""资源与映射"、[HRX-CAP-CTRL] 的"快照"）；
// 注册表开关与信号描述也已加入（[HRX-CAP] 的"开关"、[HRX-CAP-CTRL] 的
// "HRX-CAP-CTRL-SIG 信号状态机"）。
// 本头文件不含 hrx_diag.h：GUID 的定义（initguid.h）在 hrx_driver.c 里夹在两者之间，
// 各编译单元需要 hrx_diag.h 的类型时自己包含它。

#pragma once

#include <ntddk.h>
// ks.h（SDK shared 的 AVStream 头）的声明宏用到 minwindef.h 的 CDECL 与 WINAPI；
// 内核头链本身不含它们，包含 ks.h 会报错（编译实测）。先包含 windef.h 补齐，
// 与 windows-driver-samples 的 avshws 样例相同（wdm.h 之后、ks.h 之前包含 windef.h）。
#include <windef.h>
#include <ks.h>

// 纯函数头（资源解析与自映射块表）：在内核头之后包含，主机单测直接单独包含。
#include "hrx_calc.h"
// 格式转换的计划（HRX-CAP-FDMA-CONV，hrx_conv.h 也是纯函数头）：引脚上下文里按值放一份
// 转换计划（HRX_PIN_CONTEXT），因此本头文件要看到它的定义。
#include "hrx_conv.h"

// ---- 帧缓冲池（HRX-CAP-FDMA-BUF，hrx_dma.c）----
// 缓冲池的块数上限：缺省 4 块（DMA 正在写一块、下一块一块、完成待取一块、正在复制一块，
// [HRX-CAP-FDMA] 的"数量与分配时机"）；分配失败按 3、2 块降级，2 块也失败才报错。
// 引脚分配器帧描述同样声明 4 帧（与硬件 DMA 环块数对齐），避免下游合成占住 1 帧时产生乒乓饥饿。
#define HRX_DMA_BUF_MAX          4u
#define HRX_PIN_ALLOCATOR_FRAMES HRX_DMA_BUF_MAX

// 缓冲池的一块。当 HRX0 的 _CCA 为 0 时，AllocateCommonBufferEx 在 ARM64 上会强制返回不可缓存的
// Device Memory，CPU 整帧读取耗时超过 60 Hz 帧间隔。因此，每块缓冲使用 MmAllocateContiguousNodeMemory
// （PAGE_READWRITE，可缓存、NX）在 4 GB 以下分配物理连续内存，经 MmGetPhysicalAddress 核对高 32 位为 0
// 且起点加长度不超过 4 GB，并由 IoAllocateMdl 与 MmBuildMdlForNonPagedPool 建立 MDL，供 KeFlushIoBuffers
// 执行整块缓存维护。
typedef struct {
    ULONG Logical;  // 设备一侧的物理地址（32 位；高 32 位为 0 由分配函数核对）
    PVOID Virtual;  // 可缓存的内核虚拟地址；未分配时 NULL
    PMDL  Mdl;      // 描述整块非分页内存的 MDL，供 KeFlushIoBuffers 使用；未分配时 NULL
    ULONG Bytes;    // 大小（字节）
} HRX_DMA_BUFFER;
// 驱动间接口的消息（HRX-CAP-AUD-IF）：纯定义头，输入音频驱动 hdmirxaud 以相对路径
// ..\hdmirx\hrx_audio_if.h 包含同一个头，主机单测也直接包含它锁定布局。
#include "hrx_audio_if.h"

// 日志级别字母（[HRX-CAP-AVS] 的"日志"一节：E、W、I、D）。
#define HRX_LOG_ERROR 'E'
#define HRX_LOG_WARNING 'W'
#define HRX_LOG_INFO 'I'
#define HRX_LOG_DEBUG 'D'

// 一块寄存器窗口的映射。Name 指向 hrx_calc.h 的块表静态字符串；
// Virtual 为 NULL 表示未映射（映射失败或尚未 Start）。
typedef struct {
    const char *Name;       // 块名，日志与诊断用
    uint64_t PhysicalBase;  // 物理基址
    uint32_t Length;        // 长度（字节）
    PVOID Virtual;          // 映射后的内核虚拟地址；未映射时 NULL
} HRX_REG_BLOCK;

// 接收控制器一侧的音频状态（HRX-CAP-AUD-SRC，hrx_audio.c 维护）。
// 写者是信号线程（每一轮末尾的 HrxAudioRound 与收尾序列的 HrxAudioTeardown，均在持单飞闸时）；
// 读者是 AUDIO 诊断属性（SigLock 内整体复制一份）。整组字段在 SigLock 内拷入拷出
// （[HRX-CAP] 的"锁"）；诊断出参的字段子集见 hrx_diag.h 的 HRX_DIAG_AUDIO。
// Opened/Valid/SampleRate/AudioGeneration 是状态：AudioGeneration 每次有效性或采样率变化加 1，
// 与信号描述的 Generation 分开计（音频变化不打断画面，不改视频的代号）；
// 信号描述的 AudioPresent 与 AudioSampleRate 随本结构的 Valid 与 SampleRate 一起更新。
// 其余字段是最近一次开、微调或重设的读数与写值（诊断与排障用）。
typedef struct {
    uint32_t Opened;          // 1 = 已开：AUDIO_ENABLE 置 1 之后
    uint32_t Valid;           // 1 = 音频有效（已开且采样率为三种标准值之一）
    uint32_t SampleRate;      // 32000、44100 或 48000；无效时 0
    uint32_t FsUsed;          // 时钟按它设定（Hz，与 SampleRate 相同）；微调的目标频率由它算
    uint32_t AudioGeneration; // 音频状态代号：每次有效性或采样率变化加 1（0 表示还没有过变化）
    uint32_t AcrN;            // 最近一次 ACR 的 N
    uint32_t AcrCts;          // 最近一次 ACR 的 CTS
    uint32_t TmdsHz;          // 最近一次读到的 TMDS 时钟（Hz）
    uint32_t AupllHz;         // 最近一次按 AUPLL_CON0～CON2 算出的 AUPLL 频率（Hz）
    uint32_t Clksel138Write;  // 最近一次写 CLKSEL_CON(138) 的整字值；未写过时 0
    uint32_t Clksel138Read;   // 对应的读回值
    uint32_t Clksel139Write;  // 最近一次写 CLKSEL_CON(139) 的整字值（微调只写它）；未写过时 0
    uint32_t Clksel139Read;   // 对应的读回值
    uint32_t Clksel140Write;  // 最近一次写 CLKSEL_CON(140) 的整字值；未写过时 0
    uint32_t Clksel140Read;   // 对应的读回值
    uint32_t Clkgate61Write;  // 最近一次写 CLKGATE_CON(61) 的整字值；未写过时 0
    uint32_t Clkgate61Read;   // 对应的读回值
    uint32_t FifoLevel;       // 最近一次读到的 FIFO 水位（AUDIO_FIFO_STATUS2 [15:0]）
    uint32_t OvfCount;        // 微调轮询读到上溢位（bit24）的次数
    uint32_t UnfCount;        // 微调轮询读到下溢位（bit25）的次数
    uint32_t ResetCount;      // 重设次数（上溢、下溢或采样率变化超过 1000 Hz）
    int32_t  Ppm;             // 当前生效的微调量（ppm，相对标称，±1000 内）；0 = 标称
    uint32_t LastTuneMs;      // 最近一次微调的时刻（毫秒，中断时间）；0 = 还没有过微调
    uint32_t LastPollMs;      // 最近一次微调轮询的时刻（毫秒）；250 ms 轮询间隔由它算
    uint32_t PreLevel;        // 上一轮的水位（HrxAudTune 的输入；重设后清 0）
    uint32_t ProcStatus1;     // 最近一次微调轮询读到的 AUDIO_PROC_STATUS1（有样本与平样本位，hrx_regs.h）
    uint32_t ProcStatus1Read; // 1 = ProcStatus1 是本次开音频以来读到的；关音频时清 0
    // ---- 内部去重基准（不进诊断出参）----
    uint32_t NoRateValid;     // 1 = 下面三个字段是最近一次写"求不出采样率"日志的那一组
    uint32_t NoRateN;         // 该组的 N
    uint32_t NoRateCts;       // 该组的 CTS
    uint32_t NoRateTmdsHz;    // 该组的 TMDS 时钟（Hz）
} HRX_AUDIO;

// 格式转换的一个工作线程（hrx_pin.c 的转换工作线程池；[HRX-CAP-FDMA] 的"并发与加锁"）。
// 工作项（Plan 到 EndY 六个字段）由处理线程在置 WorkEvent 之前写好，工作线程在 WorkEvent
// 满足之后读；CpuStart、CpuEnd 由工作线程在置 DoneEvent 之前写好，处理线程在 DoneEvent 满足
// 之后读。事件的置位与等待提供内存次序，不另加锁。工作线程只读帧缓冲、只写自己条带的输出行。
typedef struct {
    KEVENT WorkEvent;            // 自动复位：处理线程写好工作项后置位
    KEVENT DoneEvent;            // 手动复位：处理线程派发前清，工作线程做完置位
    PVOID Thread;                // 线程对象引用；确认退出后为 NULL
    HANDLE StaleHandle;          // 非 NULL = 槽位不可复用：线程建起来了但取不到对象引用，限时内
                                 // 没确认它退出，保留它的内核句柄供之后的停止继续确认。此期间建立
                                 // 线程池不重写本槽位及其后各槽位（条带数相应减少）
    PVOID Device;                // 所属设备上下文（PHRX_DEVICE）
    uint32_t Index;              // 条带序号（1 起；第 0 条带由处理线程做）
    const HRX_CONV_PLAN *Plan;   // 工作项：转换计划
    const void *SrcY;            // 工作项：源 Y 平面（RGB 源时是 BGR24 平面）
    const void *SrcUv;           // 工作项：源 UV 平面
    void *Dst;                   // 工作项：输出起点（整帧的起点，不是条带的起点）
    uint32_t StartY;             // 工作项：输出行范围 [StartY, EndY)
    uint32_t EndY;
    uint32_t CpuStart;           // 转换开始时所在处理器（组 0 内编号；不在组 0 时 HRX_CPU_TABLE_MAX）
    uint32_t CpuEnd;             // 转换结束时所在处理器
} HRX_CONV_WORKER, *PHRX_CONV_WORKER;

// 就绪结论一行的最大字节数（含结尾的 0）：诊断属性 READY 的出参按它定长。
#define HRX_READY_TEXT_MAX 640u

// 帧 DMA 自检的结果（[HRX-CAP-CTRL] 的"就绪结论"）：锁定后没有应用在采集时，信号线程开帧
// DMA 取一帧（hrx_diag.c 的 HrxDmaProbeRun），判断帧确实在到、画面是不是一片黑。
typedef struct {
    uint32_t Done;          // 1 = 对 Generation 这一代做过自检
    uint32_t Generation;    // 自检时的信号代号
    int32_t  Status;        // NTSTATUS：STATUS_SUCCESS = 取到一帧；其余为没取到的原因
    uint32_t FirstFrameMs;  // 开始帧 DMA 到取到第一个完成帧的毫秒数
    uint32_t Completed;     // 自检期间的完成帧数
    uint32_t LumaMax;       // 取点的亮度最大值（hrx_calc.h 的 HrxFrameLumaProbe）
    uint32_t LumaMean;      // 取点的亮度平均值
    uint32_t Points;        // 取到的点数
} HRX_DMA_PROBE;

// 设备上下文。
// 锁：诊断操作与信号线程经同一个单飞闸互斥（HrxDiagPowerInFlight）；CtlLock 只保护共享字段的拷入拷出。
// FilterFactory 在 Start 中创建；设备停止后保留，供再次启动时复用，随设备移除由 ks.sys 释放。
// Resource 是 Start 的资源解析结果（hrx_calc.h 的 HrxParseResources）；失败时设备启动失败。
// Blocks 是 Start 建立的 HRX_BLOCK_COUNT 块映射（设计"资源与映射"的自映射块表），
// 仅 Stop 与 Remove 解除；某块 Virtual 为 NULL 时依赖它的功能返回 STATUS_DEVICE_NOT_READY。
// Snapshot 是 Start 成功后读出的只读快照（hrx_hw.c 的 HrxHwSnapshot；[HRX-CAP-CTRL]
// 的"快照"一节），未读出时 Valid 为 0；Snapshot 与 CtrlState 的写入和读取持 CtlLock
// （[HRX-CAP-CTRL] 的"并发与加锁"：写方在锁外读硬件，只把共享字段的更新放在锁内）。
// PowerSnap 是最近一次上电前的快照（HrxPowerOn 存入），回退与下电按它恢复；
// CtrlState 是接收控制器的状态
// （hrx_calc.h 的 HRX_CTRL_STATE_*）：启动设备后为 OFF；HrxPowerOn 成功后 IDLE，
// 上电或下电的恢复失败后 FAILED，下电成功后 OFF。
// EDID 与 HPD 的状态字段（EdidWritten、EdidActiveProfile、HpdLevel、HpdRevokeTime）由
// 持诊断路径单飞闸的操作（EDID 属性、HPD 属性、下电的撤销 HPD）改写——闸保证它们互斥；
// 字段的拷入拷出持 CtlLock（[HRX-CAP] 的"锁"：CtlLock 保护 EDID 与 HPD）。
// 5V 的 GPIO 中断字段由 Start 连接、Stop 断开（PnP 串行化）；FiveVIrqCount 由 ISR 在
// DIRQL 经 InterlockedIncrement 递增，FiveVChangeCount 由 DPC 在 DISPATCH_LEVEL 递增。
// 信号线程的一组字段由 SigLock 保护：信号描述与原始读数、状态机的状态与两个计数、
// 去抖后的 5V 与两个时刻。写者是信号线程，读者（诊断属性）复制一份后释放。
typedef struct {
    PDEVICE_OBJECT DeviceObject;             // 功能设备对象（FDO）
    KSPIN_LOCK CtlLock;                      // 设备状态锁，IRQL <= DISPATCH_LEVEL 获取
    PKSFILTERFACTORY FilterFactory;          // Start 以引用串 GLOBAL 创建的过滤器工厂；未创建时为 NULL
    HRX_RESOURCE_PARSE Resource;             // Start 的资源解析结果（窗口与两个中断的下标）
    HRX_REG_BLOCK Blocks[HRX_BLOCK_COUNT];   // 寄存器块映射；Blocks[0] 是接收控制器窗口
    HRX_SNAPSHOT Snapshot;                   // Start 成功后读出的只读快照
    HRX_SNAPSHOT PowerSnap;                  // 最近一次上电前的快照（回退与下电的恢复基准）
    uint32_t CtrlState;                      // 接收控制器状态（HRX_CTRL_STATE_*，恒 OFF 起步）
    // ---- 注册表开关（[HRX-CAP] 的"开关"）----
    // 启动设备时从 HKLM\SYSTEM\CurrentControlSet\Services\rk3588hdmirx\Parameters 读出
    // （hrx_driver.c 的 HrxReadSwitches）：读不到或取值不在 0、1 时按 0。
    // SwitchesRead 为 1 表示参数键已打开、两个取值已定（按 0 的缺省也算定）；
    // 为 0 表示参数键打不开，两个取值都是缺省 0。诊断属性 STATE 回填这三个字段。
    uint32_t SwitchesRead;                   // 1 = 开关已从注册表读出
    uint32_t HdmiRxEnable;                   // 开关 HdmiRxEnable 的值：0 或 1
    uint32_t EdidProfile;                    // 开关 EdidProfile 的值：0 或 1
    uint32_t ConvBandsSwitch;                // 开关 ConvBands 的有效值：1～4；读不到或取值无效时为缺省 2
    // ---- EDID 与 HPD（[HRX-CAP-CTRL] 的"HRX-CAP-CTRL-EDID""HRX-CAP-CTRL-HPD"）----
    uint32_t EdidWritten;       // 1 = EDID 已写入且回读一致（HPD 置位的前提）
    uint32_t EdidActiveProfile; // 已写入的档位（0 或 1）；EdidWritten 为 0 时无意义
    uint32_t EdidActiveVariant; // 已写入的变体（hrx_edid.h 的 HRX_EDID_VARIANT_*）：
                                // 0 = 按 EdidProfile 的缺省档位，1～5 = 诊断 replug 写入的变体
    uint32_t HpdLevel;          // HPD 输出电平：1 = 已置位，0 = 已撤销；上电时为撤销
    ULONGLONG HpdRevokeTime;    // 最近一次撤销 HPD 的时刻（KeQueryInterruptTime，100 ns 单位），
                                // 置位前据它补足 143 ms（[HRX-CAP-CTRL-HPD] "HPD"的表）
    ULONGLONG HpdAssertTime;    // 最近一次置位完成时刻（KeQueryInterruptTimePrecise，100 ns 单位）
    uint32_t HpdDdcNextSample;  // 分时采样的下一项下标；仅在本次置位的诊断请求内使用
    uint32_t HpdDdcScheduleActive; // 1 = PHY 每步与轮询等待前检查到期的分时采样
    uint32_t PhyInterruptsClosed; // 本次上电后是否已执行十组中断关闭与十二组状态清除
    // ---- 诊断 replug（信号线程执行、诊断 handler 等完成事件）----
    // 全部字段持 CtlLock 拷入拷出。诊断 handler 只登记参数（Pending 1、LowMs、Variant、
    // Sequence、StartMs），置 SigRequestEvent 后等 ReplugDoneEvent 或 SigExitEvent（不取单飞闸，
    // 否则与每一轮都要取闸的信号线程死锁）。信号线程取闸后执行：写 EDID 变体（内部撤销 HPD）、
    // 按 LowMs（不少于 143 ms）等低电平、置 HPD；期间不做状态机动作；完成后清 Pending、放闸，
    // 由其后各轮的状态机在 ReplugTrack 为 1 时记录失锁、重锁与就绪时刻，并就绪时置完成事件。
    // Pending 或 InFlight 为 1 时的第二个 replug 请求返回 STATUS_DEVICE_BUSY（不改参数）。
    // 超时后 handler 清 Pending/InFlight/Track，下一次请求把 Seq 加 1；旧的一次 Run 完成时用
    // 本地保存的 seq 与 Ctx->ReplugSeq 比较，不匹配就不写 Pending/Track/Result，也不置完成事件
    // （否则会覆盖超时后登记的新请求）。Track 只记录 ReplugTrackSeq 与当前 ReplugSeq 相同的那次。
    uint32_t ReplugInFlight;    // 1 = 诊断 handler 还在等完成（从登记到就绪/失败/超时）
    uint32_t ReplugPending;     // 1 = 已登记、等信号线程执行
    uint32_t ReplugLowMs;       // 本次低电平毫秒数（已按 >=143 ms 规整）
    uint32_t ReplugVariant;     // 0 = EdidProfile，1～5 = hrx_edid.h 的变体
    uint32_t ReplugSeq;         // 已接受的 replug 序号（单调递增）
    uint32_t ReplugStartMs;     // 接受请求的时刻（HrxSignalNowMs 的毫秒）
    uint32_t ReplugResult;      // 信号线程的执行结果（NTSTATUS）
    uint32_t ReplugRevokeMs;    // 以下时刻都相对 ReplugStartMs，0 = 未发生：
    uint32_t ReplugAssertMs;    //   撤销 HPD、置位 HPD
    uint32_t ReplugLostMs;      //   置位后的失锁
    uint32_t ReplugRelockMs;    //   失锁后的重锁
    uint32_t ReplugReadyMs;     //   重锁后的就绪（就绪结论为 HRX_READY_OK）
    uint32_t ReplugGeneration;  // 最近一次跟踪事件时的信号代号
    uint32_t ReplugBlock0;      // 本次写入的 EDID 两块校验和的低 8 位（应都是 0）
    uint32_t ReplugBlock1;
    uint32_t ReplugParseOk;     // 1 = HrxEdidParseOk 通过
    uint32_t ReplugProfile;     // 本次写入所用的档位（变体以第 0 档为底）
    uint32_t ReplugTrack;       // 1 = 信号线程正在等失锁/重锁/就绪（完成后清 0）
    uint32_t ReplugTrackSeq;    // 正在跟踪的那一次的序号；与 ReplugSeq 不同时 Track 不记录
    KEVENT ReplugDoneEvent;     // 完成：自动复位（SynchronizationEvent），就绪或执行失败时置位
    // ---- 5V 的 GPIO 中断（[HRX-CAP-CTRL-HPD] "5V 检测"：ISR 仅计数并排 DPC）----
    volatile LONG FiveVIrqCount;   // ISR 计数（DIRQL）
    volatile LONG FiveVChangeCount;// DPC 计数（DISPATCH_LEVEL）
    int FiveVConnected;            // 1 = 中断已连接；0 = 没有第二个中断或连接失败，5V 轮询
    int FiveVDpcLogged;            // DPC 只在第一次写一行日志（同一事件只写一次）
    PKINTERRUPT FiveVInterrupt;    // 连接成功的中断对象；未连接时 NULL
    KDPC FiveVDpc;                 // 变化通知 DPC（ISR 排队；DPC 置 SigFiveVEvent，唤醒信号线程）
    // ---- 信号线程（HRX-CAP-CTRL-SIG，hrx_signal.c）----
    KSPIN_LOCK SigLock;            // 信号描述的锁：IRQL <= DISPATCH_LEVEL 获取
    HRX_SIGNAL Signal;             // 信号描述（SigLock 保护）；LOCKED 时是锁定时的读数，供比较信号变化
    HRX_SIGNAL_RAW SignalRaw;      // 最近一次原始读数（SigLock 保护）
    uint32_t SignalTmdsZeroSince;  // TMDS 时钟读数为 0 从何时起（毫秒；0 = 读数不为 0；SigLock 保护，hrx_calc.h 的 HrxTmdsZeroSince）
    uint32_t SignalState;          // 状态机的状态（HRX_SIG_STATE_*，SigLock 保护）
    uint32_t SignalFailCount;      // 连续失败次数（SigLock 保护）
    uint32_t SignalTimingRetry;    // 合理性检查的重读次数（SigLock 保护）
    uint32_t SignalLastReason;     // 最近一次未锁定的原因（HRX_SIG_REASON_*，SigLock 保护）
    uint32_t SignalFiveV;          // 去抖后的 5V：1 = 有 5V（SigLock 保护）
    uint32_t SignalNextWaitMs;     // 下一次等待的毫秒数（SigLock 保护）
    uint32_t SignalStateTime;      // 进入当前状态的时刻（毫秒，SigLock 保护）
    uint32_t SignalFiveVTime;      // 最近一次 5V 去抖的时刻（毫秒，SigLock 保护）
    uint32_t SignalFiveVSample[HRX_FIVEV_SAMPLES]; // 最近一次成功的 5V 采样（0 = 低；SigLock 保护，就绪结论代码 5 的读数）
    uint32_t SignalFiveVSampled;   // 1 = 上面的采样已写过；信号线程启动时清零（SigLock 保护）
    uint32_t SignalFiveVSampleMs;  // 上面的采样的时刻（毫秒，SigLock 保护）
    uint64_t SignalLockedSince;    // 进入 LOCKED 并发布有效信号的精确中断时刻（100 ns，SigLock 保护；未锁定时 0）
    KEVENT SigFiveVEvent;          // 5V 变化：自动复位的事件，5V 的 DPC 置位，线程醒来去抖
    KEVENT SigRequestEvent;        // 诊断请求：自动复位的事件，线程醒来重新判定
    KEVENT SigExitEvent;           // 退出：手动复位的事件，置位后一直有效，线程的每一次等待都看它
    volatile LONG SignalExitRequested;  // 退出请求：置位后线程不再做硬件访问，醒来即退出
    uint32_t SigExitTime;           // 第一次退出请求的时刻（毫秒，中断时间）：等线程退出的上限自此起算
    volatile LONG SignalLoops;      // 线程主循环的圈数：等线程超时时据它的增量分辨线程在空转还是阻塞
    volatile LONG SigOwner;         // 设备上下文归谁（HRX_SIG_OWNER_*），移除设备时线程还没退出才用到
    uint32_t SigFenced;             // 1 = 收尾时线程还没退出，单飞闸由收尾方取走后一直不放，挡住线程的寄存器访问
    PVOID SigThread;                // 信号线程的对象（ObReferenceObjectByHandle 的结果）；线程退出并被收尾方确认后为 NULL
    volatile LONG SigThreadRunning; // 1 = 信号线程的主体在运行（线程自己进入时置、退出前清；就绪结论用）
    // ---- 帧缓冲池（HRX-CAP-FDMA-BUF，hrx_dma.c）----
    // DmaAdapter 在 Start 中经 HrxDmaAdapterInit 取得（DEVICE_DESCRIPTION_VERSION3，地址宽
    // 32 位），Stop 与 Remove 释放；NULL = 未取得或取得失败（失败只写原因，设备正常启动，
    // 此后"开始"返回 STATUS_DEVICE_NOT_READY）。Bufs 是 HrxBufPoolEnsure 分出的块：池为空或
    // 每块的大小变化时按 4、3、2 块重分，大小相同则复用；BufCount 为 0 表示池为空。
    // 分配与释放都在 PASSIVE_LEVEL；块的状态轮转（空闲、完成、复制中等）由 hrx_calc.h 的
    // 纯函数维护。
    PDMA_ADAPTER DmaAdapter;               // IoGetDmaAdapter 的适配器对象；未取得时 NULL
    HRX_DMA_BUFFER Bufs[HRX_DMA_BUF_MAX];  // 缓冲池的块（MmAllocateContiguousNodeMemory 分配）
    ULONG BufCount;                        // 已分配块数（0～HRX_DMA_BUF_MAX）
    ULONG BufBytes;                        // 每块的字节数；BufCount 为 0 时无意义
    HRX_DMA_CACHE_TRACKER DmaCache;        // 每块缓冲的缓存维护状态（PASSIVE_LEVEL 更新）
    // ---- 帧 DMA 与 dma 中断（HRX-CAP-FDMA-DMA，hrx_dma.c）----
    // RingLock 保护缓冲环与 DMA_CONFIG2/3 的写入：DMA 的 DPC 与"取帧""归还"持锁，持锁期间
    // 只改状态与写两个地址寄存器；ISR 不取锁，只把事件位按位或进 DmaEvents（[HRX-CAP]
    // 的"锁"）。DmaArmed 是 ISR 与 DPC 的寄存器访问闸："开始"在中断同步下（KeSynchronize-
    // Execution）先复位缓冲环、写两个地址寄存器，再置武装、打开 DMA_CONFIG4 与 HDMIRX_DMA_EN；
    // "停止"与"中止"在中断同步下清武装并关 DMA_CONFIG4——两者都与 ISR 互斥（frame-dma/
    // [HRX-CAP-FDMA] 的"中断与 DPC"）。中断在 Start 就连接，接收控制器那时可能未上电：未武装的
    // ISR 不读它的寄存器（读下电控制器的寄存器整机停止响应，[HRX-CAP] 的"日志与拒绝原因"）。
    // DmaOpen 为 1 表示 HDMIRX_DMA_EN 已置 1："停止"与"中止"先查它，没有打开过 DMA 时直接返回。
    // DmaStartFenced 是设备级挡标志：设备停止、意外移除、移除、进入 D3 与关机通知五条收尾路径
    // 在调"停止"之前置位，"开始"在入口与取闸之后各判一次，置位时不打开 DMA；启动设备与没有
    // 收到关机通知时回到 D0 才清除（[HRX-CAP-FDMA] 的"开始与停止持单飞闸"）。只经
    // Interlocked* 读写，不加锁。
    // DmaLayout 与 DmaInterlaced 是"开始"时算好并存下的帧布局与隔行标志，DPC 据它们写 UV 地址、
    // 判定隔行。DmaLayout 在"开始"持 RingLock 复位缓冲环的同一段存入，FRAME 诊断的模式 0 也持
    // RingLock 读它；DmaInterlaced 不进锁。DmaIdleTime 是 ISR 在 DMA 空闲位上记下的中断时刻，
    // 完成帧的时间戳用它。
    KSPIN_LOCK RingLock;                   // 缓冲环的锁（DPC、取帧、归还；ISR 不取）
    HRX_RING Ring;                         // 缓冲状态机（hrx_calc.h 的纯函数，持 RingLock 改）
    HRX_FRAME_LAYOUT DmaLayout;            // "开始"时存下的帧布局（DPC 算 UV 地址用）
    uint32_t DmaInterlaced;                // "开始"时信号的隔行标志（DPC 的 HrxRingOnEvents 输入）
    PKINTERRUPT DmaInterrupt;              // dma 中断对象；未连接时 NULL
    int DmaConnected;                      // 1 = dma 中断已连接（Start 连接，Stop 断开）
    KDPC DmaDpc;                           // DMA 的 DPC（ISR 排队；Add 里初始化）
    KDPC PinNotifyDpc;                     // 信号代号变化后通知运行引脚的 DPC（信号线程排队；Add 里初始化）
    volatile LONG DmaEvents;               // ISR 累积的 DMA_STATUS1 事件位（InterlockedOr）
    volatile LONG DmaArmed;                // 已武装：1 = DMA_CONFIG4 打开期间（中断同步下置清）
    volatile LONG DmaOpen;                 // 1 = HDMIRX_DMA_EN 已置 1（"开始"置位，停止/中止/DPC 清）
    volatile LONG DmaStartFenced;          // 设备级挡标志：0 = 没挡，1 = 已挡、还没写过"开始被挡"的
                                           // 原因，2 = 已挡、已写过（同一原因只写第一次）
    volatile ULONGLONG DmaIdleTime;        // ISR 在 DMA 空闲位上记下的中断时刻（100 ns 单位）
    KEVENT DmaFrameReady;                  // 帧就绪（自动复位）：DPC 有完成帧时置位（FRAME 诊断模式
                                           // 1 等它）；引脚在运行时 DPC 另调 KsPinAttemptProcessing
    KEVENT DmaStopDone;                    // 停止完成（自动复位）："停止中"时 DPC 置位，HrxDmaStop 等它
    KEVENT DmaCopyDone;                    // 活动复制完成（手动复位）：Active 为 0 时保持置位，
                                           // 成功取帧清 0，最后一次归还置位；释放在 PASSIVE_LEVEL 等它
    KMUTEX DmaBufferMutex;                 // 串行化开始、缓冲重分与适配器释放；锁序在本锁之后才是 RingLock
    uint32_t DmaCopySyncReady;             // 1 = 上述事件与互斥体已在首次适配器初始化时建好，此后不重初始化
    HRX_COPY_GATE CopyGate;                // RingLock 保护：关闭新取帧并记已取未还的 COPYING 数
    uint64_t DmaRunEpoch;                  // DMA 打开并复位缓冲环的轮次号，持 RingLock 递增
    HRX_STAGE_TIMING ConvTiming;           // 最近一次采集的纯格式转换耗时与五档直方图（微秒），持 RingLock
    HRX_STAGE_TIMING CacheTiming;          // 最近一次采集的缓存维护耗时与五档直方图（微秒），持 RingLock
    HRX_STAGE_TIMING WaitTiming;           // 最近一次采集从本帧处理起点到转换开始的等待耗时与五档直方图（微秒），持 RingLock
    HRX_STAGE_TIMING SchedTiming;          // 最近一次采集从 DMA 空闲中断时刻到转换开始的调度耗时（微秒），持 RingLock
    uint64_t DmaOwnerToken;                // DMA 占用凭据，0 为空闲；不保存可能已关闭的引脚指针。
    uint64_t DmaClaimSerial;               // 下次占用递增，成功释放适配器后仍保留；两者持 RingLock。
    uint32_t DmaResourceRelease;           // 1 = 适配器释放已开始，ACQUIRE 不得领取新凭据；RingLock 保护
    PKSPIN RunningPin;                     // 当前运行的采集引脚（RingLock 保护）：ACQUIRE 进入时置、
                                           // STOP 之前清；DMA 的 DPC 有完成帧时非空则唤醒专用高优先级
                                           // 处理线程。引脚与导出不能同时写缓冲由 DmaOwnerToken 的
                                           // 占用凭据判定（两类占用者按同一规则领、放）
    uint64_t PinSerialCounter;             // 引脚实例单调序号（RingLock 保护，1 起递增），消除指针复用歧义
    HRX_PIN_KICK_STATE KickState;          // 专用高优先级唤醒线程的登记与排空状态（RingLock 保护）
    KEVENT PinKickEvent;                   // 自动复位：DPC 在完成帧、节拍或代号变化时置位唤醒专用处理线程
    KEVENT PinKickExitEvent;               // 手动复位：设备停止或移除时通知专用处理线程退出
    KEVENT PinKickDoneEvent;               // 手动复位：专用处理线程离开 KsPinAttemptProcessing 时置位，供引脚 Close 有界等待排空
    volatile LONG PinKickReady;            // 1 = 专用处理线程在运行；0 = 未建或已请求退出
    volatile LONG PinKickExitRequested;    // 1 = 已请求专用处理线程退出
    uint32_t PinKickExitTime;              // 第一次请求退出的时刻（毫秒，中断时间）
    PVOID PinKickThread;                   // 专用处理线程对象引用；确认退出后为 NULL
    // 处理器组 0 内各逻辑处理器的能效等级与线程亲和性（hrx_calc.h 的 HrxCpuPickFastest）：
    // 线程启动前在 PASSIVE_LEVEL 填好，此后只读；PinKickCpu.FastMask 为 0 时不限制亲和性。
    uint8_t CpuClass[HRX_CPU_TABLE_MAX];   // 各处理器的 EfficiencyClass
    uint64_t CpuPresentMask;               // CpuClass 中有读数的处理器位图
    HRX_CPU_PICK PinKickCpu;               // 专用处理线程的亲和性选择
    HRX_CONV_CPU_COUNT ConvCpu[HRX_CONV_BANDS_MAX]; // 最近一次采集每帧转换所在处理器的计数，按条带
                                           // （第 0 条带是处理线程，第 i 条带是工作线程 i），持 RingLock
    uint32_t ConvBandsUsed;                // 最近一次采集用过的最大条带数，持 RingLock
    uint32_t ConvWaitLong;                 // 最近一次采集等工作线程超过 1 秒的帧数，持 RingLock
    // ---- 格式转换的工作线程池（hrx_pin.c 的 HrxConvPoolStart、HrxConvPoolStop）----
    // 设备级，与专用处理线程同生共死：设备启动读开关之后建立 ConvBands - 1 个线程，停止与释放
    // 时随专用处理线程一起有界等待退出。ConvPoolBusy 是派发权：处理函数以比较交换取得后才派发，
    // 取不到（另一路处理正在用）或 ConvPoolReady 为 0 时单线程转换；停止先清 ConvPoolReady，
    // 再等 ConvPoolBusy 回 0，再置退出事件——工作线程退出时不会有未完成的工作项。
    HRX_CONV_WORKER ConvWorker[HRX_CONV_BANDS_MAX - 1u];
    KWAIT_BLOCK ConvWaitBlocks[HRX_CONV_BANDS_MAX - 1u]; // 处理线程等全部"做完"事件的等待块（持派发权时独占）
    KEVENT ConvExitEvent;                  // 手动复位：通知全部工作线程退出
    uint32_t ConvWorkerCount;              // 已建立且未确认退出的工作线程数（有对象引用的；不含
                                           // StaleHandle 非 NULL 的槽位）
    uint32_t ConvBands;                    // 实际条带数 = 1 + 工作线程数；没有工作线程时为 1
    uint32_t ConvPoolExitTime;             // 第一次请求退出的时刻（毫秒，中断时间）
    volatile LONG ConvPoolReady;           // 1 = 可以派发
    volatile LONG ConvPoolBusy;            // 1 = 某一路处理持有派发权
    // ---- 设备接口缓存的更新（[HRX-CAP-AVS] 的"数据范围"：信号代号变化后更新缓存）----
    // 锁、定时器、DPC 与工作项在添加设备时建立（hrx_filter.c 的 HrxFilterCacheInit），第一个
    // 过滤器实例建立时开动：1 秒周期的检查比较信号代号与 CacheTargetGeneration，代号变化时把
    // KsFilterFactoryUpdateCacheData（PASSIVE_LEVEL）交给工作项执行；引脚处理函数与 FRAME 诊断
    // 发现代号变化时经 HrxFilterCacheUpdateQueue 走同一条排队路径。同一代号只更新一次
    // （CacheTargetGeneration 记已排队或已更新的代号），CacheWorkerBusy 保证同一时间只有一个
    // 工作项在队或运行，它的出口复查目标代号，补做排队期间到来的新代号。最后一个过滤器实例
    // 关闭时停检查、不等工作项（Close 在 AVStream 的设备互斥体下运行）；释放设备上下文时
    // 等在队的工作项执行完（CacheWorkerActive 记已排队或运行中的工作项数，最多
    // HRX_CACHE_WORKER_WAIT_MS）再释放工作项（hrx_filter.c 的 HrxFilterCacheRelease）。
    KSPIN_LOCK CacheLock;                  // 排队判定与停检查的互斥（Enabled 判定与 Active 递增同锁）
    KTIMER CacheCheckTimer;                // 1 秒周期的代号检查（单次到期，DPC 里重排）
    KDPC CacheCheckDpc;                    // 检查的 DPC（DISPATCH_LEVEL；重排后复查 Enabled）
    volatile LONG CacheCheckEnabled;       // 1 = 检查正在运行；最后一个过滤器实例关闭时清 0
    volatile LONG CacheFilterInstances;    // 存活的过滤器实例数（Create 加、Close 减）
    volatile LONG CacheTargetGeneration;   // 待更新或已更新的信号代号（0 = 还没有或已停）
    volatile LONG CacheWorkerBusy;         // 1 = 更新工作项已排队或正在运行（同一时间只一个）
    volatile LONG CacheWorkerActive;       // 已排队或运行中的工作项数（释放工作项前等它回 0）
    PIO_WORKITEM CacheUpdateWorkItem;      // 调 KsFilterFactoryUpdateCacheData 的工作项
                                           // （IoAllocateWorkItem；NULL = 分配失败，不更新缓存）
    // ---- 音频（HRX-CAP-AUD-SRC，hrx_audio.c）----
    HRX_AUDIO Audio;               // 接收控制器一侧的音频状态（SigLock 保护；字段见上方结构说明）
    // ---- 启动与收尾序列（hrx_driver.c）----
    // PnP 与电源回调在 ks.sys 的线程上进入，关机通知（IRP_MJ_SHUTDOWN）在关机线程上进入，
    // 两者可能同时调用启动或收尾序列；这把互斥体使它们依次执行。KMUTEX 可由同一线程重复获取
    // （启动序列失败时调用收尾序列）。
    KMUTEX PathMutex;
    uint32_t ShutdownRegistered;    // 1 = 已登记关机通知（IoRegisterShutdownNotification）
    uint32_t ShuttingDown;          // 1 = 已收到关机通知：此后回到 D0 不再启动信号线程
    // ---- 启动到就绪与就绪结论（[HRX-CAP-CTRL] 的"启动到就绪"与"就绪结论"）----
    // 写者是信号线程（启动序列只置起点与 BringUpState 的初值）；读者是诊断属性 READY。结论的
    // 代码、两项与正文在 SigLock 内一起写、一起拷出。
    uint64_t PathStartTime;       // 最近一次启动序列开始（启动设备或回到 D0）的时刻（KeQueryInterruptTime，100 ns）
    uint64_t BringUpDoneTime;     // 上电与写 EDID 做完的时刻；0 = 还没做完
    uint32_t BringUpState;        // HRX_BRINGUP_*（hrx_calc.h；SigLock 保护）
    uint32_t FirstLockPending;    // 1 = 本次启动序列之后还没锁定过：第一次锁定时写一行各段用时
    uint32_t ReadyCode;           // 最近一次结论的代码（HRX_READY_*）
    uint32_t ReadyVideo;          // 画面一项（HRX_READY_VIDEO_*）
    uint32_t ReadyAudio;          // 音频一项（HRX_READY_AUDIO_*）
    uint32_t ReadyLogged;         // 1 = 已写过结论行；代码、画面、音频三项任一变化时再写一行
    uint32_t ReadyLoggedFiveV;    // 最近写出的结论行带了 5V 采样：代码 5 的结论先于第一次采样写出时，采到后再写一行
    CHAR ReadyText[HRX_READY_TEXT_MAX]; // 最近一次结论的一行（英文）
    uint64_t ReadyFrameBase;      // 统计"帧在不在到"的完成帧基准（缓冲环的 CompletedFrames，信号线程）
    uint32_t ReadyFrameBaseMs;    // 基准的时刻（毫秒，信号线程）
    uint32_t ReadyFramesInWindow; // 最近一个统计窗口（约 1 秒）里的完成帧数（信号线程）
    uint32_t ReadyXchkGeneration; // 交叉核对日志对应的信号代号（信号线程）：代号变了（重新锁定）就清 ReadyXchkLogged
    uint32_t ReadyXchkLogged;     // 本次锁定已写过日志的交叉核对项（hrx_calc.h 的 HRX_XCHK_* 的位，信号线程）
    uint32_t FiveVRiseMs;         // 去抖后的 5V 最近一次由无变有的时刻（毫秒，信号线程）；0 = 没有 5V
    uint32_t LockedAtMs;          // 最近一次发布锁定的时刻（毫秒，信号线程）
    HRX_DMA_PROBE DmaProbe;       // 最近一次帧 DMA 自检（SigLock 保护）
    KEVENT DmaProbeIdle;          // 通知事件：置位 = 没有自检在运行；引脚 ACQUIRE 领凭据之前等它，最多 HRX_DMA_PROBE_YIELD_MS
    HRX_PIN_RATE_REPORT RateLastSecond; // 引脚最近一秒的交帧读数（RingLock 保护；还没结算过时 Elapsed 为 0）
    uint64_t RateLastSecondTime;  // 它结算的时刻（精确中断时间，100 ns）；停止采集时清 0
    // ---- 驱动计数、状态转换环与运行时调试开关（[HRX-CAP-CTRL] 的"计数、事件环与调试开关"）----
    // 计数与环持 SigLock 读写，添加设备时清零，此后只增（信号线程重启不清零）。调试开关的到期
    // 时刻只经 Interlocked* 读写：诊断属性 DEBUG 写，信号线程每轮读；到期由先看到的一方清 0 并写
    // 一行。Debug 开头的其余字段只由信号线程读写。
    HRX_SIG_COUNTERS SigCount;     // 驱动计数（hrx_calc.h；SigLock 保护）
    HRX_SIG_EVENT_RING SigEvents;  // 最近 32 次状态转换（hrx_calc.h；SigLock 保护）
    volatile LONG64 DebugUntil;    // 调试开关的到期中断时刻（KeQueryInterruptTime，100 ns）；0 = 关
    volatile LONG DebugSeconds;    // 最近一次打开的秒数
    LONG64 DebugSeen;              // 线程上一轮看到的 DebugUntil：不同即新打开，这一轮必转储原始读数
    HRX_SIGNAL_RAW DebugRaw;       // 最近一次转储的原始读数
    uint32_t DebugRawMs;           // 它的时刻（毫秒）
    uint32_t DebugRawChanges;      // 上次转储以来原始读数变化的轮数（限速期间的变化写进下一份转储）
    uint64_t DebugPinTime;         // 最近一次转储的引脚读数的结算时刻（RateLastSecondTime）
    uint32_t DebugAudioMs;         // 最近一次转储音频电平的时刻（毫秒）
} HRX_DEVICE, *PHRX_DEVICE;

// 过滤器的自动化表（hrx_filter.c 定义，挂在过滤器描述上）：私有诊断属性集
// （HRX_CAP_PROPSET_DIAG，属性集表是 hrx_diag.c 的 HrxDiagPropertySets）与标准属性集
// PROPSETID_VIDCAP_VIDEODECODER 的合成表（[HRX-CAP-AVS] 的"标准属性"）。
extern const KSAUTOMATION_TABLE HrxFilterAutomation;
// 私有诊断属性集的属性集表（hrx_diag.c 定义）：过滤器的自动化表把它与标准属性集合成一张。
extern const KSPROPERTY_SET HrxDiagPropertySets[1];
// 私有诊断属性集的属性条目表（hrx_diag.c 定义）：过滤器的自动化表按它的地址引用，
// 条目数是下面的常量（静态初始化只能用常量表达式）。
extern const KSPROPERTY_ITEM HrxDiagPropertyItems[];
// 私有诊断属性集的属性数（hrx_diag.c 的属性表，hrx_filter.c 的合成表引用）。
#define HRX_DIAG_PROPSET_COUNT 18u
// 驱动版本串 a.b.c.d（hrx_diag.c 定义，与 STATE 出参的版本四段同一个数）：DriverEntry 的日志行写它。
const char *HrxDiagDriverVersion(void);
// 引脚的自动化表（hrx_pin.c 定义，挂在引脚描述上）：标准属性集 PROPSETID_VIDCAP_
// DROPPEDFRAMES 的丢帧计数（[HRX-CAP-AVS] 的"标准属性"）。
extern const KSAUTOMATION_TABLE HrxPinAutomation;
// 排队一次设备接口缓存的更新（hrx_filter.c 实现）：信号代号与已更新的代号不同时才排队
// （同一代号只更新一次），更新在工作项里调 KsFilterFactoryUpdateCacheData。引脚处理函数
// （PASSIVE_LEVEL）与 FRAME 诊断发现代号变化时调用；1 秒周期的检查（DISPATCH_LEVEL）
// 也走它。检查没有在运行（没有过滤器实例）时不排队，下一次实例建立后的检查会补上。
VOID HrxFilterCacheUpdateQueue(PHRX_DEVICE Ctx);
// 缓存更新的设备级资源（hrx_filter.c 实现）：添加设备时初始化锁、定时器与 DPC 并分配工作项
// （HrxFilterCacheInit）；释放设备上下文之前停检查并等工作项退出（HrxFilterCacheRelease，
// 最多 HRX_CACHE_WORKER_WAIT_MS）——返回 1 已释放工作项，返回 0 工作项仍在运行，调用方
// 保留设备上下文不释放。两者都在 PASSIVE_LEVEL、不持 AVStream 互斥体时调用。
VOID HrxFilterCacheInit(PHRX_DEVICE Ctx);
int  HrxFilterCacheRelease(PHRX_DEVICE Ctx);

// 接收控制器窗口（HRX_BLOCK_CONTROLLER）寄存器的三个访问原语（hrx_hw.c 与 hrx_dma.c 共用）：
// 调用方自行保证守卫条件（ISR 与 DPC 只在已武装时调用；开始、停止、中止与控制器操作持单飞闸且
// 窗口已映射、"能否访问"通过后调用）。接收控制器的寄存器没有写使能位，部分位更新采用读改写。
static __forceinline uint32_t HrxHwCtrlRead(PHRX_DEVICE Ctx, uint32_t Offset)
{
    return *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual + Offset);
}

static __forceinline VOID HrxHwCtrlWrite(PHRX_DEVICE Ctx, uint32_t Offset, uint32_t Value)
{
    *(volatile uint32_t *)((PUCHAR)Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual + Offset) = Value;
}

static __forceinline VOID HrxHwCtrlUpdateBits(PHRX_DEVICE Ctx, uint32_t Offset, uint32_t Mask, uint32_t Value)
{
    volatile uint32_t *reg = (volatile uint32_t *)
        ((PUCHAR)Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual + Offset);
    uint32_t v = *reg;

    v = (v & ~Mask) | (Value & Mask);
    *reg = v;
}

// 引脚的分派（hrx_pin.c 实现，hrx_filter.c 的引脚描述引用）：关闭排空、状态切换与处理函数。
// HrxPinClose 在外层 Filter Control Mutex 下有界等待专用高优先级唤醒线程离开本引脚的
// KsPinAttemptProcessing，不在持 Processing Mutex 的 SetDeviceState 内阻塞等待。
// HrxPinSetDeviceState 是 KSPIN_DISPATCH 的 SetDeviceState（STOP → ACQUIRE 时分配映射表并
// "开始"，RUN 时开无信号节拍，任何 → STOP 时先清运行指针与唤醒登记再"停止"再等 DPC 执行完，见
// [HRX-CAP-AVS] 的"引脚与帧交付"状态表）。HrxPinProcess 是处理函数（PASSIVE_LEVEL，
// 不设 KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING）：按"处理函数"一节的七步循环处理领先边沿。
NTSTATUS HrxPinClose(PKSPIN Pin, PIRP Irp);
NTSTATUS HrxPinSetDeviceState(PKSPIN Pin, KSSTATE ToState, KSSTATE FromState);
NTSTATUS HrxPinProcess(PKSPIN Pin);
// 设备级专用高优先级（LOW_REALTIME_PRIORITY = 16）引脚唤醒线程的启动、有界停止与唤醒请求
// （hrx_pin.c 实现）：HrxStartDevice 启动，HrxStopDevice 与 HrxDeviceRelease 停止（最多等待
// HRX_PIN_KICK_WAIT_MS，返回 1 = 已退出，0 = 超时仍在运行）；DPC 调 HrxPinRequestProcess 置
// PinKickEvent，唤醒该线程在 PASSIVE_LEVEL 同步调用 KsPinAttemptProcessing(Pin, FALSE)。
// HrxPinKickStop 同时停格式转换的工作线程池（先停专用处理线程，再停工作线程；两者都退出才
// 返回 1）。
NTSTATUS HrxPinKickStart(PHRX_DEVICE Ctx);
int      HrxPinKickStop(PHRX_DEVICE Ctx);
// 格式转换的工作线程池（hrx_pin.c 实现，PASSIVE_LEVEL）：HrxStartDevice 在 HrxPinKickStart 与
// 读开关之后调用，按 hrx_calc.h 的 HrxConvBandCount（开关 ConvBands 与能效等级最高一组核的
// 个数）建立"条带数 - 1"个工作线程；建不起来时少建，一个都没有时单线程转换，设备正常工作。
// 前提：添加设备时已初始化 ConvExitEvent（hrx_driver.c）。
VOID     HrxConvPoolStart(PHRX_DEVICE Ctx);
VOID     HrxPinRequestProcess(PHRX_DEVICE Ctx, PKSPIN FallbackPin);
// 无信号节拍的定时器 DPC（hrx_filter.c 的引脚 Create 里 KeInitializeDpc 挂上，上下文是设备
// 上下文：KSPIN 没有到设备的成员，KsPinGetDevice 只允许 PASSIVE_LEVEL，DPC 经设备上下文的
// RunningPin 取运行引脚）：每过一个协商帧间隔触发一次，按 hrx_calc.h 的 HrxPinTickWantsProcess
// （交不出输入画面，或有代号变化未处理）调 KsPinAttemptProcessing，使应用按帧率收到无信号帧
// （[HRX-CAP-AVS] 的"引脚与帧交付"）。
VOID HrxPinNoSignalDpc(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2);
// 信号代号变化后通知运行引脚（信号线程在发布新信号描述、放单飞闸之后调用，PASSIVE_LEVEL）：
// 排队 PinNotifyDpc，不持任何锁返回。DPC（HrxPinNotifyDpc，上下文是设备上下文）持 RingLock 读
// RunningPin，放锁之后调 KsPinAttemptProcessing(pin, TRUE)；引脚 STOP 先清 RunningPin 再
// KeFlushQueuedDpcs，DPC 不会用到已停的引脚。
VOID HrxPinSignalNotify(PHRX_DEVICE Ctx);
VOID HrxPinNotifyDpc(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2);

// 过滤器描述（hrx_filter.c 定义）：一个输出引脚（采集类别，实例数 1）、类别只有私有
// 类别；数据范围在每个过滤器实例创建时按当前信号与 EDID 档位生成并换上（hrx_filter.c
// 的 Create 分派），模板里的数据范围为空。
extern const KSFILTER_DESCRIPTOR HrxFilterDescriptor;

// 引脚的协商格式（hrx_filter.c 在引脚 Create 时记进引脚上下文，SetDataFormat 更新）：
// 宽、高、子类型与帧间隔是协商的值（交集或 SetDataFormat 核对过的），图像字节数按紧密
// 排列。引脚处理函数按它建转换计划（帧写入与缓冲的转换，HRX-CAP-AVS-PIN）。
typedef struct {
    uint32_t Subtype;         // 子类型（HRX_MODE_FMT_*，与 HRX_CONV_OUT_* 同值）
    uint32_t Width;           // 协商的宽（偶数）
    uint32_t Height;          // 协商的高（偶数；RGB32 的正号表示自下而上）
    uint64_t AvgTimePerFrame; // 协商的帧间隔（100 ns）；连接格式给 0 时是模式的标称值
    uint32_t SizeImage;       // 一帧的字节数（紧密排列；分配器帧描述与流头的 DataUsed 用它）
} HRX_PIN_FORMAT;

// CPU 工作区仅挂一个对象包项；释放回调负责独立分配的映射表与工作区本身。
// 映射表扩容仅替换 Workspace->Map，不替换对象包已经持有的 Workspace。
typedef struct {
    uint32_t *Map;              // 行列映射表；分配成功前保留旧指针与旧容量
} HRX_PIN_WORKSPACE, *PHRX_PIN_WORKSPACE;

// 引脚 Create 分配并挂进对象包，Pin->Context 指向。
// ClockIface 用 PVOID 存放：ks.h 的 IKsReferenceClock 声明依赖是否先包含 unknown.h。
typedef struct {
    HRX_PIN_FORMAT Format;      // 协商格式（hrx_filter.c 写）
    uint64_t PinSerial;         // 引脚建立时分配的单调序号（关闭排空匹配用）
    uint64_t DmaClaimToken;     // 本引脚取得的 DMA 凭据，仅与设备当前凭据相同时才能停止 DMA
    uint32_t HeldGeneration;    // 引脚持有的信号代号（处理函数与它比较，不同则先停后开）
    uint32_t PlanReady;         // 1 = 转换计划已生成（信号锁定且受支持时生成；否则输出无信号帧）
    uint32_t StartRetry;        // 1 = 计划已建成而"开始"没有打开 DMA（闸忙或按条件未开），处理函数到 StartRetryAt 后重试
    uint32_t DmaExpectOpen;     // 1 = 引脚打开过 DMA 且没有停它；DMA 却已关闭时判为被错误停止（HrxPinDmaLost）
    uint32_t RunEntered;        // 1 = 本次 ACQUIRE 之后已进过 RUN（ACQUIRE 时清 0，首次进 RUN 置 1）
    uint64_t StartRetryAt;      // 下一次重试"开始"或"停止"的最早时刻（精确中断时间，100 ns）
    uint64_t DmaOpenedAt;       // 引脚最近一次打开 DMA 的时刻（精确中断时间，100 ns），不出帧判定的起点之一
    HRX_FRAME_LAYOUT HeldSource; // 上一次建成的计划的源一侧布局（Width 为 0 = 未建成过），HrxPinStreamRule 比较用
    volatile LONG TickEnabled;  // 1 = 无信号节拍在运行（RUN 态）；PAUSE 与 STOP 先清它再取消定时器
    uint64_t NextBlack;         // 下一张黑帧的采集时刻（精确中断时间，100 ns；0 = 未排节拍），处理函数读写
    HRX_PIN_STREAM_STATS Stats; // 单次采集流的完成、交出、细分丢帧、稳定期换黑帧与不连续标志（RingLock 保护）
    HRX_PIN_TS_STATE Ts;        // 单次 RUN 的流时间锚点与相邻样本单调步长状态
    HRX_PIN_RATE_WINDOW Rate;   // 交帧率的一秒窗口与本次 RUN 的总数（RingLock 保护；RUN 进入时清零）
    HRX_CONV_PLAN Plan;         // 转换计划（MapX、MapY 指向 Workspace->Map；源一侧在代号变化时重建）
    PHRX_PIN_WORKSPACE Workspace; // 工作区由引脚对象包持有，关闭时释放映射表与工作区
    ULONG MapBytes;             // 映射表的实际分配容量，不是本次格式需要的字节数
    KTIMER NoSignalTimer;       // 无信号节拍的定时器（RUN 态开，PAUSE 与 STOP 取消）
    KDPC NoSignalDpc;           // 无信号节拍的 DPC（hrx_pin.c；Create 里初始化）
    PVOID ClockIface;           // 参考时钟接口 IKsReferenceClock（RUN 时取，STOP 释放；NULL 时不置 TIMEVALID）
} HRX_PIN_CONTEXT, *PHRX_PIN_CONTEXT;

// 写一行日志。任何 ≤ DISPATCH_LEVEL 的 IRQL 可调用；正文为英文。
// 行进 256 KB 内存环，并由工作项追加到 C:\rock5t\hdmirx\logs\hdmirx-kernel.log
// （[HRX-CAP-AVS] 的"日志"一节）；同时送一份到内核调试输出。
VOID HrxLogLine(CHAR Level, PCSTR Format, ...);

// 日志（hrx_log.c）。
VOID     HrxLogInit(VOID);                    // DriverEntry：初始化锁与互斥体
NTSTATUS HrxLogAttachDevice(PDEVICE_OBJECT DeviceObject);  // Add：建落盘工作项；失败则设备启动失败
VOID     HrxLogDetachDevice(VOID);            // Remove：剩余的行同步落盘并关文件
VOID     HrxLogPersist(VOID);                 // 同步落盘；写 PMU、CRU、IOC、GRF 与接收控制器之前调用（PASSIVE_LEVEL）
VOID     HrxLogStopFile(int Flush);           // 关机：此后的行只进内存环；Flush 为 1 时先落盘再关文件（PASSIVE_LEVEL）
VOID     HrxLogRead(ULONG64 *From, PCHAR Out, ULONG OutLen, ULONG *Copied, ULONG64 *Dropped);  // 诊断属性 LOG 的读取
VOID     HrxLogRejectOnce(CHAR Level, PCSTR Reason, PCSTR Format, ...);  // 同一原因只写第一次，其后计数
struct HRX_DIAG_REJECT;                          // 完整定义在 hrx_diag.h（此处只用于原型）
// 出参与 STATE 的字段同为 32 位无符号（uint32_t），这里的 unsigned int 与之是同一类型。
VOID     HrxLogGetRejects(struct HRX_DIAG_REJECT *Out, unsigned int OutMax,
                          unsigned int *Used, unsigned int *Overflow);   // STATE 读拒绝计数

// ---- 帧缓冲池（HRX-CAP-FDMA-BUF，hrx_dma.c）：DMA 适配器与 4 GB 以下的连续缓冲 ----
// 都是 PASSIVE_LEVEL 函数（Start、Stop、Remove 与将来的 HrxDmaStart 调用）。
// HrxDmaAdapterInit：IoGetDmaAdapter 取适配器（DEVICE_DESCRIPTION_VERSION3：总线主、不散布
// 聚集、地址宽 32 位、MaximumLength 26 542 080 = 最大一块，[HRX-CAP-FDMA] 的"数量与
// 分配时机"），只取得适配器、不分配缓冲。已取得时直接成功（资源重评估的再次启动不重取）。
// 失败返回状态码并在函数内写一行原因，设备正常启动。
NTSTATUS HrxDmaAdapterInit(PHRX_DEVICE Ctx, PDEVICE_OBJECT PhysicalDeviceObject);
// HrxDmaAdapterRelease：DmaBufferMutex 内先清 RunningPin、关闭新取帧并等全部活动复制归还，
// 再释放缓冲池与 PutDmaAdapter；CopyGate 保持关闭到下一次成功 HrxDmaStart 复位缓冲环。
// DmaOpen 仍为 1 时不等待也不释放，停止失败保留的资源由后续停止或设备释放补收。重复调用安全。
VOID HrxDmaAdapterRelease(PHRX_DEVICE Ctx);
// HrxBufPoolEnsure：DmaBufferMutex 内关闭新取帧并等活动复制结束，再按布局复用或重分缓冲；
// CopyGate 保持关闭，HrxDmaStart 只有在布局、访问检查与寄存器准备都可继续时才复位环并重新打开。
NTSTATUS HrxBufPoolEnsure(PHRX_DEVICE Ctx, const HRX_FRAME_LAYOUT *Layout);
// HrxBufPoolFree：DmaBufferMutex 内关闭新取帧并无限等待已开始的复制归还，再逐块调用 IoFreeMdl
// 与 MmFreeContiguousMemory 释放可缓存连续帧缓冲。不在 RingLock 内等待或复制；CopyGate 保持关闭，
// 避免空池上的未消费块再次被取走。重复调用安全。
VOID HrxBufPoolFree(PHRX_DEVICE Ctx);

// 所有生产路径的取帧与归还都经这两个函数（调用方已持 RingLock，IRQL 不超过 DISPATCH_LEVEL）。
// 成功取块时清 DmaCopyDone，归还最后一块时置位；函数本身不睡眠、不持有 RingLock 做整帧复制。
int HrxDmaRingTake(PHRX_DEVICE Ctx, HRX_RING_TAKEN *Taken);
VOID HrxDmaRingReturn(PHRX_DEVICE Ctx, uint32_t Block);

// 可缓存帧缓冲的整块缓存维护（PASSIVE_LEVEL、RingLock 外调用，调用方持有该块的 COPYING 占用）：
// HrxDmaCacheSyncForCpu 在 DMA 帧完成之后、CPU 读取之前对整块缓冲调用 KeFlushIoBuffers(Mdl, TRUE, TRUE)，
// 失效旧干净行与 DMA 期间的投机预取行；分配清零后的首次清脏由 HrxDmaCachePreparePool 完成，CPU 读完
// 归还前严格不写像素，无需第二次刷写。
VOID HrxDmaCacheSyncForCpu(PHRX_DEVICE Ctx, uint32_t Block);

// ---- 帧 DMA 与 dma 中断（HRX-CAP-FDMA-DMA，hrx_dma.c）----
// "开始"（HrxDmaStart）与"停止"（HrxDmaStop）都在 PASSIVE_LEVEL 调用（引脚状态切换与 FRAME
// 诊断），持单飞闸：try-lock 每 1 ms 重试最多 200 ms，取不到返回
// STATUS_DEVICE_BUSY 并写一次原因，调用方下一次再试（[HRX-CAP-FDMA] 的"开始与停止持单飞闸"）。
// HrxDmaFenceStart / HrxDmaFenceClear（PASSIVE_LEVEL）：置位与清除设备级挡标志 DmaStartFenced，
// 只在原值变化时写一行（路径写明是哪条收尾路径或哪一处启动）。收尾路径在"停止"之前置位，
// 此后"开始"不打开 DMA，直到设备重新启动或回到 D0。
VOID HrxDmaFenceStart(PHRX_DEVICE Ctx, PCSTR Path);
VOID HrxDmaFenceClear(PHRX_DEVICE Ctx, PCSTR Path);
// HrxDmaStart：挡标志 DmaStartFenced 置位（设备在收尾或离开 D0）时成功返回但不打开 DMA；
// 否则开关 HdmiRxEnable 为 1（信号线程在管）、信号描述已锁定且不是"不支持"、控制
// 状态为 IDLE 时才打开 DMA；否则成功返回但不打开，调用方输出无信号帧
// （开关为 0 时没有线程维护信号描述，也没有人在信号变化时停 DMA）。判定次序见
// hrx_calc.h 的 HrxDmaStartGate：挡标志先于开关与控制状态。条件满足时按信号描述算
// 帧布局（不支持时返回 STATUS_NOT_SUPPORTED 并写原因）、保证缓冲池，然后取闸、重读快照核对
// "能否访问"、日志落盘，写 DMA_CONFIG1/6/7、DMA_CONFIG5、CED_DYN_CONTROL（与主线
// hdmirx_dma_config 加 hdmirx_start_streaming 相同），最后在中断同步下复位缓冲环、写两个地址
// 寄存器、置"已武装"，打开 DMA_CONFIG4 与 HDMIRX_DMA_EN，写一行
// `dma: start WxH store S, N buffers, line flag L`。DMA 已打开时返回 STATUS_DEVICE_BUSY。
NTSTATUS HrxDmaStart(PHRX_DEVICE Ctx);
// HrxDmaStop：同步关闭帧 DMA。置"停止中"（DPC 在下一次中断里置停止完成事件），最多等 500 ms
// （与主线 hdmirx_stop_streaming 相同；超时写一行并照样关闭）；然后在中断同步下关 DMA_CONFIG4、
// 清 DMA_CONFIG5、清 HDMIRX_DMA_EN，清"已武装"，KeFlushQueuedDpcs 等排队的 DPC 执行完，放闸
// 返回。没有打开过 DMA 时直接成功（Stop、Remove 与进入 D3 的收尾路径在 HrxSignalPathStop 之前
// 调用它；取不到闸时返回 STATUS_DEVICE_BUSY，收尾方写日志继续）。取闸之后先重读快照核对
// "能否访问"（意外移除或诊断可能已把控制器下电而 DmaOpen 残留 1）：不通过只清软件状态
// （"已武装"、"停止中"、DmaOpen）并写一行，跳过寄存器写，返回 STATUS_SUCCESS。
NTSTATUS HrxDmaStop(PHRX_DEVICE Ctx);
// HrxDmaAbort：信号线程"停止 DMA"动作（HRX_SIG_ACT_STOP_DMA）调用的同步关闭，调用方已持闸。
// 不等中断：中断同步下关 DMA_CONFIG4、清 DMA_CONFIG5、清 HDMIRX_DMA_EN，清"已武装"，随后
// KeFlushQueuedDpcs，缓冲环全部回空闲（"复制中"的块在归还时回空闲）并置"已中止"（HrxRingAbort）。
// 随后信号线程复位 axi，与主线信号变化时先清 HDMIRX_DMA_EN 再复位相同。
VOID HrxDmaAbort(PHRX_DEVICE Ctx);
// HrxDmaDiagRegsRead：FRAME 诊断读回"开始"后的六个寄存器（DMA_CONFIG1、DMA_CONFIG4、
// DMA_CONFIG6、DMA_CONFIG7、DMA_STATUS1、DMA_STATUS10，按这个顺序写 Out）。只读，不写寄存器。
// 守卫与"开始"相同：持单飞闸（try-lock 每 1 ms 重试最多 200 ms，取不到返回 STATUS_DEVICE_BUSY
// 并写一次原因），取到后重读快照核对"能否访问"——不通过不读寄存器（返回 STATUS_DEVICE_NOT_
// READY；写下电控制器的寄存器整机停止响应），通过后逐个读、放闸。PASSIVE_LEVEL。
NTSTATUS HrxDmaDiagRegsRead(PHRX_DEVICE Ctx, uint32_t *Out);
// HrxDmaForceClose：收尾路径的强制关闭（仅 hrx_driver.c 的 HrxDmaDisconnect 在"收尾取不到闸、
// DMA 还开着且控制器仍上电"时调用）：中断同步下关 DMA（同"停止"的寄存器写，不持单飞闸），
// 清 DmaOpen。调用方随后 KeFlushQueuedDpcs。PASSIVE_LEVEL。
VOID HrxDmaForceClose(PHRX_DEVICE Ctx);
// dma 中断的 ISR 与 DPC（hrx_driver.c 的 HrxDmaConnect 经 IoConnectInterruptEx 连接 ISR，
// Add 里 KeInitializeDpc 初始化 DPC）。ISR 只在已武装时读 DMA_STATUS1（未武装返回"不是本
// 设备"，不读寄存器）：为 0 返回 FALSE；否则写 DMA_CONFIG5 清除、事件位按位或进 DmaEvents、
// DMA 空闲位置位时记下时刻、排 DPC、返回 TRUE（[HRX-CAP-FDMA] 的"中断与 DPC"）。
BOOLEAN HrxDmaIsr(PKINTERRUPT Interrupt, PVOID ServiceContext);
// DPC（DISPATCH_LEVEL）：取出累积的事件，持 RingLock 调 HrxRingOnEvents，按输出写
// DMA_CONFIG2/3（已武装时）、置帧就绪事件、在中断同步下关 DMA（要求停止时）并写一行错误
// 现场、置诊断请求事件（锁定丢失，唤醒信号线程重新判定）、"停止中"时置停止完成事件。
VOID HrxDmaDpcRoutine(PKDPC Dpc, PVOID DeferredContext, PVOID SystemArgument1, PVOID SystemArgument2);

// 改变状态的诊断属性的管理员检查（hrx_diag.c）：非管理员返回 STATUS_ACCESS_DENIED 并写一行
// （同一原因只写第一次）。POWER 与 PROBE 的处理函数在入参检查之后调用它；EDID、HPD 进入
// 代码时在各自处理函数开头调用。
NTSTATUS HrxCheckAdminRequest(PIRP Irp);

// 接收控制器的硬件访问（hrx_hw.c）：只读快照、上电与下电、只读探测、EDID 的写入与回读、
// HPD 与 5V 采样。
// HrxHwSnapshot 读 29 个寄存器（[HRX-CAP-CTRL] 的"快照"一节）：PMU、CRU、PMU1CRU、
// SYS_GRF、IOC 在常开的域里直接读；VO1_GRF 先查 PD_VO1 与 PCLK_VO1GRF 门控、GPIO2 先查
// PCLK_GPIO2 门控，条件不满足时该项标为"未读"——时钟关闭时读外设寄存器，总线不应答，
// 整机停止响应。PASSIVE_LEVEL 调用。任何情况下都返回 STATUS_SUCCESS（未映射的块按"未读"
// 记入掩码与有效位，不访问）。
VOID HrxHwSnapshot(PHRX_DEVICE Ctx, HRX_SNAPSHOT *Out);
// 把快照写两行 I 级日志：一行汇总（有效位与已读掩码），一行 29 个读数（未读的项写 --------）。
VOID HrxHwLogSnapshot(const HRX_SNAPSHOT *Snap);

// 上电（[HRX-CAP-CTRL] 的"上电步骤表"与"失败与回退"）：先"能否上电"判定——不通过
// 时不写任何寄存器，返回 STATUS_DEVICE_NOT_READY，原因写一行（寄存器名与读数，同一原因
// 只写第一次；寄存器未读时写 unread）；通过后存上电前快照（PowerSnap），执行 21 步：每步
// 整字写、回读核对、写前落盘，第 16、18 步按快照决定是否跳过，第 19 步重读判定寄存器核对
// "能否访问"，第 20 步清 PHY_CONFIG 的 PHY_RESET 与 PHY_PDDQ（PHY 出复位与上电后 DDC 一侧
// 才应答 EDID 读取 [推断]），第 21 步打开 DDC 两脚的施密特输入；上电第 7、8 步的复位把
// PHY_CONFIG 复位为缺省 0x103；清位排在第 19 步之后。成功后重读一次完整快照存入 Snapshot，
// 写两行 hdmirx: snapshot 日志，另写两行只读的核对日志（PHY_CONFIG 的两位；DDC 从机
// I2C_SLAVE_CONFIG1 复位后的值与 DDC 两个脚的施密特输入、驱动强度），状态 IDLE，返回
// STATUS_SUCCESS。
// 第 N 步回读不符或第 19 步不通过时按"下电步骤表"恢复第 1～N 步写过的字段（只有第 20 步
// 失败时，PHY_CONFIG 的两位才恢复为 1——那时第 19 步已通过、窗口已映射，判定与下电共用
// HrxPhyRestoreAllowed）：恢复干净返回
// STATUS_IO_DEVICE_ERROR（状态回 OFF，按"失败与回退"）；恢复再失败状态记 FAILED，返回
// STATUS_INVALID_DEVICE_STATE——之后的上电被"能否上电"第 4 项拒绝。
// 已上电（IDLE）时上电是幂等请求：直接成功，不再次运行步骤表，也不用"已上电态"快照
// 覆盖 PowerSnap（它是回退与下电的恢复基准，覆盖后下电会把字段恢复为已上电值）。
// FailInfo 不为 NULL 时带失败步（成功与"能否上电"不通过时清零；上电序列失败时是上电
// 步骤表的步号——恢复自身的失败只写日志，诊断属性 POWER 把它放进 HRX_DIAG_POWER 出参）。
// PASSIVE_LEVEL 调用；同一设备的上电、下电与探测由调用方经诊断路径的单飞闸串行化
// （"并发与加锁"：诊断操作不同时进行）。硬件读写、落盘、忙等延时与读快照都在锁外进行
// （CtlLock 是自旋锁，会把 IRQL 抬到 DISPATCH_LEVEL，而这些操作要 PASSIVE_LEVEL）；
// 只有 Ctx->Snapshot 与 Ctx->CtrlState 的赋值持 CtlLock，与诊断属性 STATE 的拷出互斥。
// 上电成功时快照与状态 IDLE 在同一个临界区内写入。
NTSTATUS HrxPowerOn(PHRX_DEVICE Ctx, HRX_STEP_RESULT *FailInfo);

// 下电（"下电步骤表"）：把上电写过的全部字段恢复为上电前快照（PowerSnap）的值
// （第 20 步的 PHY_CONFIG 两位恢复为 1、第 21 步的施密特两位恢复为 0，它们不在 29 项快照里）。
// 恢复表是否含第 20 步的 PHY_CONFIG 由接收控制器窗口已映射、下电前重读快照核对"能否访问"
// 共同决定（HrxPhyRestoreAllowed）：都满足时含这一步（IDLE 表示上电走过第 20 步；FAILED 时
// 也按核对结果尽力恢复）；否则不写接收控制器——时钟关闭或窗口未映射时写它的寄存器可能让
// 整机停止响应，窗口未映射时读改写的回读核对也必然失败——跳过这一步并写一行原因（对象、
// 窗口或寄存器、判定的项与读数），只恢复第 1～18 步与第 21 步（CRU、IOC、GRF）。
// 状态为 OFF 时没有写过任何字段，直接成功；恢复干净状态回 OFF；恢复中某一步回读不符时
// 继续其余步骤，状态记 FAILED，返回 STATUS_INVALID_DEVICE_STATE。状态 FAILED 时的恢复
// 范围同上：按上一次上电前快照尽力恢复，核对通过时恢复第 1～21 步，不通过时只恢复第 1～18
// 步与第 21 步（不写 PHY_CONFIG）。
// 当前为 IDLE 时（WAIT、LOCKED 信号线程进入代码前不可达）先撤销 HPD（写 SCDC_CONFIG 与
// CORE_CONFIG，"下电步骤表"首条）：撤销被"能否访问"拒绝时不写接收控制器，写一行原因，
// 继续执行恢复步骤表。
// FailInfo 不为 NULL 时带失败步（成功时清零；恢复步骤表的顺序号）。
// PASSIVE_LEVEL；串行化与加锁的说明同 HrxPowerOn（状态 OFF 或 FAILED 的赋值持 CtlLock）。
NTSTATUS HrxPowerOff(PHRX_DEVICE Ctx, HRX_STEP_RESULT *FailInfo);

// 只读探测（[HRX-CAP-CTRL] 的"只读探测的 11 个偏移"表，表在 hrx_diag.h 的
// HrxProbeOffsets）：按表的顺序读接收控制器的 11 个寄存器，只读，不写接收控制器的任何
// 寄存器。守卫在本函数：接收控制器窗口已映射、"能否访问"按调用方刚读出的快照 AccessSnap
// 判定通过——不满足时不读，写一行原因（同一原因只写第一次），返回 STATUS_DEVICE_NOT_READY；
// 通过后先把日志落盘（第一次读接收控制器之前），再读。PASSIVE_LEVEL 调用；串行化由
// 调用方保证（与上电下电共用诊断路径的单飞闸）。
NTSTATUS HrxHwProbeRead(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t *Out);

// 写 EDID（[HRX-CAP-CTRL] 的"写入与回读"）：接收控制器窗口已映射且"能否访问"
// 按 AccessSnap 判定通过才动寄存器——不满足时不写，写一行原因（同一原因只写第一次），
// 返回 STATUS_DEVICE_NOT_READY。通过后先把日志落盘（写 EDID 之前落盘），然后
// 撤销 HPD 并记下时刻（撤销失败时不写 EDID，返回它的状态），再按 hrx_calc.h 的
// HrxBuildEdidWritePlan 执行十项：清 PHY_CONFIG 的 PHY_RESET 与 PHY_PDDQ（PHY 出复位与
// 上电，EDID 的 DDC 从机才在线上应答）；DDC 从机一侧两份 Linux 驱动在信号源读 EDID 之前做的
// 六项——HDCP2_CONFIG 的开关覆盖、I2C_SLAVE_CONFIG1 的 SDA 保持值 0x80/0x15、
// SCDC_REGBANK_CONFIG0 的接收端版本、清 MAINUNIT_0 的 TIMER_BASE_LOCKED、GLOBAL_TIMER_REF_BASE
// 写 428571429、至多等 20 ms 锁定（等不到只写日志）；DMA_CONFIG11 置从地址 0x50、写使能 1、
// 读使能 0；256 个字节逐个整字写 DMA_CONFIG10；DMA_CONFIG11 把两个使能位清 0。每一项写一行
// I 级日志（读改写的项为 `edid: step N …wrote… read… (was …)`，等不到锁定为 W 级）。之后由
// hrx_calc.h 的 HrxVerifyEdidWrite 校验：等
// 10 ms、读第一遍、等 10 ms、读第二遍，以第二遍判定；两遍都经 HrxHwEdidReadback，与
// hrxdiag edid read 同一条读路径。每遍写一行 I 级日志（相等字节数与头 8 个字节）。
// 一致返回 STATUS_SUCCESS、*BadOffset 写 HRX_DIAG_EDID_BAD_NONE，并写一行
// `edid: profile N written, 256 bytes verified`；不一致写一行 E 级（偏移与两个值取第二遍）、
// *BadOffset 为第一个不符的偏移，返回 STATUS_DEVICE_DATA_ERROR——HPD 保持撤销，由调用方
// 决定是否置位。每次读完两个使能位都是 0，因此判定之后两个使能位都是 0，无论成败。
// PASSIVE_LEVEL；串行化由调用方保证（与上电下电共用诊断路径的单飞闸）。
NTSTATUS HrxHwEdidWrite(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Profile,
                        uint32_t *BadOffset);

// 写 EDID 变体（诊断 replug）：Variant 取 hrx_edid.h 的 HRX_EDID_VARIANT_720P～
// HRX_EDID_VARIANT_QS0（1～5；0 是缺省档位，按 EdidProfile 生成）；生成后与档位写走同一条路径（撤销 HPD、十项写、两遍回读校验、
// 清使能位）。返回值与 *BadOffset 的含义同 HrxHwEdidWrite；成功时 HPD 仍撤销，由调用方
// 补足 143 ms 后置位。PASSIVE_LEVEL；串行化由调用方保证。
NTSTATUS HrxHwEdidWriteVariant(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Variant,
                               uint32_t *BadOffset);

// 回读 EDID：守卫与落盘同上。hrxdiag edid read、HrxHwEdidWrite 写入之后的校验与存储核对
// （HrxHwEdidStoreCheck）都经这条路径：从两个使能位都是 0 开始，DMA_CONFIG11 置读使能 1、
// 写使能 0（掩码 HRX_CTRL_EDID_EN_MASK），从 DMA_STATUS14 读 256 字节进 Out，最后清两个使能位，
// 返回 STATUS_SUCCESS。每次写一行 I 级日志 `edid: read 256 bytes back (hpd N; DMA_CONFIG11
// before … after …; DMA_STATUS14 first words …)`：读使能之前与清使能之后的 DMA_CONFIG11、
// DMA_STATUS14 头 4 次读出的整字与 HPD 电平。
NTSTATUS HrxHwEdidReadback(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint8_t *Out);

// 存储核对的比较与日志（[HRX-CAP-CTRL] 的"存储核对与线电平"）：把读出的 256 字节 Got
// 与档位 Profile 的 EDID（hrx_edid.h 的 HrxBuildEdid）逐字节比较，另采样一次 DDC 两根线与
// HPD 脚的电平（GPIO3 的 EXT_PORT，读前查 PCLK_GPIO3），写一行日志：一致时 I 级
// `edid: check <Tag> (hpd N): 256 of 256 bytes equal profile P; ddc lines …`；不一致时 W 级，
// 写相等的字节数、第一个不同的偏移与两个值、读出的字节是否全是同一个值（否则写不同取值的
// 个数）与线电平。不访问接收控制器。档位越界时只写一行原因。PASSIVE_LEVEL。
VOID HrxHwEdidCheckLog(PHRX_DEVICE Ctx, PCSTR Tag, uint32_t Profile, const uint8_t *Got);

// 存储核对：经 HrxHwEdidReadback 读出 256 字节，再按 HrxHwEdidCheckLog 比较并写一行日志。
// 回读被守卫拒绝时返回它的状态并写一行"not compared"。只写日志，不改 EDID 的已写入标记与
// HPD。调用方：HPD 属性在置位之前与撤销之后（hrx_diag.c）。PASSIVE_LEVEL；串行化由调用方
// 保证（单飞闸）。
NTSTATUS HrxHwEdidStoreCheck(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Profile, PCSTR Tag);

// hrxdiag ddc 的线电平：采样一次 DDC 两根线与 HPD 脚的电平，写一行 I 级日志
// "ddc: hpd N, ddc lines low in 64 samples: scl … sda …, hdp pin … (gpio3 EXT_PORT first …)"；
// 不能采样时（PCLK_GPIO3 关闭、映射失败）写出原因。只读 CRU 与 GPIO3，不访问接收控制器，
// 任何状态都可调用。PASSIVE_LEVEL。
VOID HrxHwDdcBusLog(PHRX_DEVICE Ctx);

// 同一采样的出参形式，供 `ddc reset` 前后核对与 `hpd off` 的自动恢复判定；不写日志。
NTSTATUS HrxHwDdcBusSample(PHRX_DEVICE Ctx, HRX_DDC_BUS *Out);

// 只脉冲接收控制器专用的 axi/apb/ref/biu 复位并恢复 DDC 必需字段。复位前后各采一次线电平、
// 回读一次 EDID，与 Profile 比较；Result 带回步骤、两次采样与比较结果。HPD 置位时先撤销，
// 复位后保持撤销并令下次 PHY 重新做一次性中断初始化。成功要求复位步骤全部通过、复位后
// 存储 256 字节一致且已知采样中 SDA 不再持续为低。
NTSTATUS HrxHwDdcReset(PHRX_DEVICE Ctx, uint32_t Profile, HRX_DDC_RESET_RESULT *Result);

// 带时刻或阶段标记的同一采样日志，例如 `ddc: before phy: …`、`ddc: 50 ms after hpd on: …`。
VOID HrxHwDdcBusLogTag(PHRX_DEVICE Ctx, PCSTR Tag);

// 执行 HPD 置位后的到期采样。WaitAll 为 0 时只采已经到期的项，供 PHY 每步与轮询等待前调用；
// 为 1 时补足到每个目标时刻，直到六项全部完成。实际毫秒数按 HpdAssertTime 计算并写进日志。
VOID HrxHwHpdDdcSamplesRun(PHRX_DEVICE Ctx, int WaitAll);

// 5V 有效后的子模块与 PHY 配置。Plan 与 Result 由调用方提供，函数生成步骤表并执行；
// 每步结果只记入 Result->Step，不逐步写日志或同步落盘；Result->ElapsedMs 记录整表实际用时。
// 执行结束后写一行汇总（完成步数、用时、PHY_CONFIG、SYS_GRF 0x384 与第一个失败步），任一
// 轮询超时或回读不符即停止并返回 STATUS_IO_DEVICE_ERROR。5V 无效或未能采样时不写寄存器，
// 返回 STATUS_DEVICE_NOT_READY。执行前后各采样一次 DDC 线电平。
NTSTATUS HrxHwPhyConfigure(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap,
                           HRX_PHY_PLAN *Plan, HRX_PHY_RESULT *Result);

// 读 SYS_GRF 0x384 的 SRAM 初始化状态；SYS_GRF 在常开域，未映射时返回 DEVICE_NOT_READY。
NTSTATUS HrxHwSramStatusRead(PHRX_DEVICE Ctx, uint32_t *Out);

// ---- 信号状态机的硬件访问（HRX-CAP-CTRL-SIG，hrx_signal.c 调用）----
// 守卫与 EDID、HPD 的相同：窗口已映射、"能否访问"按调用方刚读出的快照判定通过；写之前
// 先把日志落盘。只读的入口不落盘——信号线程每 10 ms 读一次，线程的第一次读之前与每次写
// 之前各落盘一次。
// HrxHwSignalRawRead：一次原始读数（hrx_calc.h 的 HRX_SIGNAL_RAW）——三个锁定条件的寄存器、
// 时序与色彩格式的寄存器、AVI 信息帧的包寄存器、SCDC 的 1/40 时钟比与信号源属性的只读寄存器
// （Audio 与 DRM 信息帧、HDCP、字符误码计数、解扰状态）。只读。
// 每种信息帧先读 PH2_1 再按偏移递增读包体：先读 PH2_1，包体的内容才更新。
NTSTATUS HrxHwSignalRawRead(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, HRX_SIGNAL_RAW *Out);
// HrxHwSignalStatusRead：信号变化的状态位（hrx_regs.h 的 HRX_SIG_CHG_*）与 SCDC 的时钟比变化
// （SCDC_INT_STATUS 的 bit2）。读四个状态寄存器，读后写对应的清除寄存器。
NTSTATUS HrxHwSignalStatusRead(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap,
                                uint32_t *Changed, uint32_t *ScdcChanged);
// HrxHwAviInfoFrameStatus：读 PKT_2 的状态寄存器的 bit11（收到 AVI 信息帧），读到后写清除
// 寄存器。固件收不到接收控制器的 hdmi 中断，查状态位。
NTSTATUS HrxHwAviInfoFrameStatus(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t *Received);
// HrxHwDatapathReset：写 DATAPATH_SWRESETREQ（GLOBAL_SWRESET_REQUEST 的 bit12），锁定后复位
// 数据通路。
NTSTATUS HrxHwDatapathReset(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap);
// HrxHwPowerProvidedSet：置或清 POWERPROVIDED（SCDC_CONFIG 的 bit0），读改写，不动 HPDLOW。
NTSTATUS HrxHwPowerProvidedSet(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Value);
// HrxHwTmdsRatioSet：按 SCDC_REGBANK_STATUS1 重设 TMDS_CLOCK_RATIO（PHY_CONFIG 的 bit16）。
NTSTATUS HrxHwTmdsRatioSet(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap);
// HrxHwUnplugHandle：拔出处理——POWERPROVIDED 清 0，PHY 进入关闭（HDMI_DISABLE 置 1、
// PHY_RESET 与 PHY_PDDQ 清 0、PHYCREG_CONFIG0 写 0）。
NTSTATUS HrxHwUnplugHandle(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap);
// HrxHwSyncPolarityToggle：翻转同步极性的覆盖（DMA_CONFIG6 的两个翻转使能与 VIDEO_CONFIG2
// 的两个覆盖使能，一起置或一起清）。
NTSTATUS HrxHwSyncPolarityToggle(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap);
// HrxHwAxiReset：脉冲 CRU 的 SOFTRST_CON(61) 的 bit9（axi 复位），150 µs 后撤销。
VOID HrxHwAxiReset(PHRX_DEVICE Ctx);

// 置位或撤销 HPD（[HRX-CAP-CTRL] 的"HPD"表）：守卫与落盘同上。撤销（Level 0）：
// SCDC_CONFIG 的 HPDLOW 置 1（读改写，掩码 HRX_CTRL_HPDLOW_MASK，不动 POWERPROVIDED），
// CORE_CONFIG 整字写 0，并记下撤销时刻（HpdRevokeTime）；置位（Level 1）：HPDLOW 清 0，
// CORE_CONFIG 整字写 1。顺序照两份 Linux 驱动：先 SCDC_CONFIG、后 CORE_CONFIG。置位前补足
// 143 ms 由调用方（HPD 属性）做；置位成功后由调用方在 5V 去抖为有时执行子模块与 PHY 配置，
// POWERPROVIDED 也在那条路径置 1。撤销与下电不在本函数清 POWERPROVIDED。
// Ctx->HpdLevel 随本次操作更新：电平与时刻（HpdAssertTime 或 HpdRevokeTime）的赋值持 CtlLock，
// 寄存器写在锁外（信号线程等待 143 ms 时不持闸，持锁读撤销时刻）。PASSIVE_LEVEL。
NTSTATUS HrxHwHpdSet(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Level);

// hrxdiag ddc 的引脚读出：按 hrx_diag.h 的 HrxDiagDdcPinOffsets 读 DDC 两脚的 4 个 IOC 寄存器
// 进 Out（复用、上下拉、驱动强度、施密特输入），只读。IOC 在常开的域里，任何状态都可读；
// bus_ioc 未映射时不读，写一行原因，返回 STATUS_DEVICE_NOT_READY。PASSIVE_LEVEL。
NTSTATUS HrxHwDdcPinRead(PHRX_DEVICE Ctx, uint32_t *Out);

// hrxdiag ddc 的接收控制器读出：按 hrx_diag.h 的 HrxDiagDdcCtrlOffsets 读 DDC 从机相关的
// 10 个寄存器进 Out，只读（偏移都是两份 Linux 驱动在没有信号时读或读改写过的，不读两份驱动
// 只写不读的 GLOBAL_TIMER_REF_BASE 与 CORE_CONFIG，不读会推进读位置的 DMA_STATUS14）。
// 守卫与落盘同 EDID 与 HPD；读完写一行 I 级日志（10 个读数）。PASSIVE_LEVEL；串行化由
// 调用方保证（与上电下电共用诊断路径的单飞闸，下电不能与读交错）。
NTSTATUS HrxHwDdcCtrlRead(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t *Out);

// 采样 5V 电平（[HRX-CAP-CTRL-HPD] "5V 检测"：直接读 GPIO2 的 EXT_PORT bit15，0 表示信号源供 5V；
// 仅读，不写 GPIO2 的任何寄存器）：先查 GPIO2 块已映射且 CLKGATE_CON(17) bit0
// （PCLK_GPIO2）为 0，不满足时不访问，*Valid 写 0 并返回 STATUS_DEVICE_NOT_READY；满足时
// 间隔 1 ms 采样 10 次（ Samples 的每一项是 bit15 的电平），*Valid 写 1，返回
// STATUS_SUCCESS。去抖由调用方用 hrx_calc.h 的 HrxFiveVDebounce 判定。
NTSTATUS HrxHwFiveVSample(PHRX_DEVICE Ctx, uint32_t *Samples, uint32_t *Valid);

// ---- 信号描述与原始读数（HRX-CAP-CTRL-SIG）----
// 两个结构的定义在 hrx_calc.h（纯函数头）：主机单测（共用头 test/hrx/hosttest_hrx.h）只包含纯函数头，
// 内核侧经本文件包含 hrx_calc.h，两边看到的是同一份定义。
// HRX_SIGNAL_RAW 是一次原始读数：三个锁定条件的寄存器（MAINUNIT_STATUS、DMA_STATUS10、
// CMU_STATUS）、时序与色彩格式的寄存器（CMU_TMDSQPCLK_FREQ、DMA_STATUS2～DMA_STATUS5、
// DMA_STATUS11、DEFRAMER_STATUS）、AVI 信息帧的包寄存器（PKTDEC_AVIIF_PH2_1、PB3_0～PB27_24）、
// SCDC 的 1/40 时钟比（SCDC_REGBANK_STATUS1），以及信号源属性的只读寄存器（Audio 信息帧的 PH2_1～PB7_4、
// DRM 信息帧的 PH2_1 与 PB3_0、HDCP14_STATUS、HDCP2_STATUS、HDCP_INT_STATUS、CED_DYN_STATUS1/2、
// DESCRAND_STATUS）。偏移与位见 hrx_regs.h 的"接收控制器：锁定条件、时序与 AVI 信息帧"一节。
// HRX_SIGNAL 是信号描述：字段按 [HRX-CAP] 的"共用的数据结构"一节里
// 信号描述那一行——是否锁定；宽、高、隔行；像素时钟、帧率（分子与分母）；色彩格式、位深、
// 量化范围、色度标准（BT.601、BT.709 或 BT.2020）、VIC；DVI 或 HDMI；TMDS 1/40 时钟比；音频
// （有无、采样率）；代号（每次变化加 1）；EOTF 与 AVI 的版本——并带上 [HRX-CAP-CTRL-SIG] 的"时序与色彩格式"
// 要求描述里带的行与场总长、同步宽、前沿与后沿。
// 解析与状态机的纯函数在 hrx_calc.h：HrxSignalLockCondition（三个锁定条件的判定）、
// HrxSignalDecode（由原始读数算信号描述）、HrxSignalTimingValid（合理性检查）、
// HrxSignalTimingReason（合理性检查不通过的是哪一条规则）、HrxSignalUnsupported
// （"不支持"的判定，返回与 HrxFrameLayoutCompute 同一套的原因码）、HrxSignalSourceDecode 与
// HrxSignalCrossCheck（信号源属性的解码与交叉核对）与 HrxSignalTransition（信号状态机的一次转换：
// 动作列表、下一状态、下一次等待的毫秒数与未锁定的原因）。

// 单飞闸：诊断操作（上电、下电、探测、EDID 与 HPD）与信号线程共用（hrx_diag.c 定义，
// hrx_signal.c 使用）。闸是 try-lock，不等待：诊断请求遇闸被占时拒绝并写一次原因；
// 信号线程遇闸被占时跳过这一轮的动作，状态与两个计数不变，下一个周期重新判定。
// 持闸期间不持 CtlLock 执行完整个操作，锁只用于共享字段的赋值与拷出（见 hrx_diag.c 的说明）。
extern volatile LONG HrxDiagPowerInFlight;

// ---- 音频（HRX-CAP-AUD-SRC，hrx_audio.c）----
// 前提（[HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"）：三个入口都要求调用方持单飞闸、接收控制器已上电
// （状态 IDLE）、"能否访问"按调用方刚读出的快照 AccessSnap 判定通过；写 CRU 与接收控制器之前
// 由 hrx_audio.c 先把日志落盘。PASSIVE_LEVEL 调用。CRU 只写 CLK_HDMIRX_AUD 的字段：
// 带写使能的 CLKGATE_CON(61)、CLKSEL_CON(138) 与 (140) 整字直写，不带写使能的
// CLKSEL_CON(139) 一次 32 位直写；不开关 PD_VO1 与共用的父时钟。
// 三条写时钟的路径（开、重设、微调）在写之前都经 hrx_calc.h 的 HrxAudClkPlanCheck 判定计划：
// 不通过时一个时钟寄存器也不写，写一行原因；开的一路每轮都会重判，同一原因只写第一次，返回
// STATUS_DEVICE_NOT_READY；重设与微调关音频。
// HrxAudioOn：读 AUPLL_CON0～CON2 算 AUPLL 频率 → HrxAudClkPlan → 依次写门控、CLKSEL_CON(138)、
// (139)、(140)（写后回读核对，不符写一行并返回失败）→ 初始化音频 FIFO（写 1、等 200 µs、写 0）
// 与三个门限 → I2S_EN 置 1 → AUDIO_ENABLE 置 1。成功后置音频有效并发布（AudioGeneration 加 1）。
NTSTATUS HrxAudioOn(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Fs);
// HrxAudioPoll：读 AUDIO_FIFO_STATUS2 与 ACR，按 hrx_calc.h 的 HrxAudTune 判定：要重设时重做
// 时钟与 FIFO 初始化（重做的时钟失败时关音频），微调时只写 CLKSEL_CON(139)；采样率变化超过
// 1000 Hz 的重设随重做发布新采样率。NowMs 是本轮的时刻（毫秒，与线程的计时同基准）。
VOID HrxAudioPoll(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t NowMs);
// HrxAudioOff：AUDIO_ENABLE 清 0，置音频无效并发布（AudioGeneration 加 1）。守卫不通过时不写
// 寄存器（写一行原因），仍然置音频无效。Reason 写进日志行。
VOID HrxAudioOff(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, PCSTR Reason);
// 信号线程每一轮末尾的音频调度（[HRX-CAP-AUD] 的"HRX-CAP-AUD-SRC"的时机表）：Locked 且 DviMode
// 为 0 时未开则开（读 ACR 求采样率，求不出时保持关并按同一组值只写一次日志）、已开则每 250 ms
// 微调一次；否则已开则关。
VOID HrxAudioRound(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap, uint32_t Locked,
                   uint32_t DviMode, uint32_t NowMs);
// 收尾序列在下电之前关音频并置音频无效（[HRX-CAP-AUD] 的时机表末行）。
VOID HrxAudioTeardown(PHRX_DEVICE Ctx, const HRX_SNAPSHOT *AccessSnap);

// ---- 驱动间接口（HRX-CAP-AUD-IF，hrx_audio.c 的"驱动间接口"一节）----
// 回调对象 \Callback\RkHdmiRxAudio 的建立、登记、广播与收尾（消息与核对在 hrx_audio_if.h）。
// 音频状态每次变化（HrxAudioPublish）与设备启动时重建一份消息快照，经预先分配的一份系统
// 工作项（IoObject 是驱动对象）在 PASSIVE_LEVEL 调 ExNotifyCallback 发出：发出时不持 SigLock
// 也不持单飞闸，输入音频驱动的回调在系统工作线程上执行。同一时刻至多一个工作项在排队或执行。
// 收尾（停止、移除与关机通知）置停止标志、等已排的工作项结束，再广播 Valid = 0 的最后一条，
// 然后注销登记、释放对象引用；之后不再排队、不再发送，进入 D3 不注销。三个入口都在
// PASSIVE_LEVEL 调用；收尾可重复调用（第二次起已注销，直接返回）。
VOID HrxAudioIfDriverEntry(PDRIVER_OBJECT DriverObject);   // DriverEntry：记下工作项的 IoObject
VOID HrxAudioIfStart(PHRX_DEVICE Ctx);                     // 启动设备：登记回调并强制发一次当前状态
VOID HrxAudioIfShutdown(PHRX_DEVICE Ctx);                  // 停止、移除与关机通知：广播 Valid = 0 并注销
// 输入音频驱动最近一次的电平报告（类型 3 消息，hrx_audio_if.h）：回 1 = 有，*AgeMs 是收到距今的
// 毫秒数；回 0 = 还没收到过。IRQL <= DISPATCH_LEVEL。就绪结论用它写明静音时哪一侧为零。
int HrxAudioIfGetLevel(HRX_AUDIO_LEVEL_MSG *Level, uint32_t *AgeMs);

// 上电与写 EDID（hrx_driver.c，[HRX-CAP-CTRL] 的"调用者"）：信号线程在进入主循环之前调用，
// 启动设备与回到 D0 的派遣只建线程、不做这两段寄存器序列。回 1 = 已上电并写好 EDID；回 0 = 没做成
// （原因已写，控制器回到 OFF 或交给收尾序列下电），线程不运行状态机、只等退出。PASSIVE_LEVEL。
int HrxSignalBringUp(PHRX_DEVICE Ctx);

// 就绪结论（hrx_signal.c，[HRX-CAP-CTRL] 的"就绪结论"）：按当前状态算出一行结论，存进设备
// 上下文；代码、画面与音频三项任一变化时写一行 signal: verdict 日志。信号线程每一轮末尾、上电与
// 写 EDID 之后调用；启动设备在开关为 0 或线程建不起来时也调用一次。PASSIVE_LEVEL。
VOID HrxReadyUpdate(PHRX_DEVICE Ctx);

// 帧 DMA 自检（hrx_diag.c）：领 DMA 占用凭据、开帧 DMA、等第一个完成帧（最多按帧率算的时限）、
// 按网格取画面亮度、停 DMA、放凭据，结果写进 *Out。凭据被占（应用在采集或导出正在运行）时 Status 为
// STATUS_DEVICE_BUSY、不开 DMA。信号线程在锁定之后、放开单飞闸之后调用。PASSIVE_LEVEL。
VOID HrxDmaProbeRun(PHRX_DEVICE Ctx, HRX_DMA_PROBE *Out);
// 引脚 ACQUIRE 领凭据之前等正在运行的自检结束，最多 HRX_DMA_PROBE_YIELD_MS（hrx_calc.h）。PASSIVE_LEVEL。
VOID HrxDmaProbeYield(PHRX_DEVICE Ctx);

// 信号线程（hrx_signal.c，HRX-CAP-CTRL-SIG）：HrxSignalStart 用 IoCreateSystemThread 建一个系统
// 线程（三个事件在 Add 里建好）。HrxSignalStop 置退出请求与退出事件并等线程结束，自第一次退出
// 请求起最多等 HRX_TEARDOWN_THREAD_WAIT_MS：线程在时限内退出返回 STATUS_SUCCESS，此后不再有
// 线程的硬件访问；超时返回 STATUS_TIMEOUT 并写一行（已等的毫秒数、状态机状态、等待期间主循环
// 的圈数、单飞闸），线程对象留在 SigThread，退出请求保持置位，调用方按 hrx_calc.h 的
// HrxTeardownPlan 收尾。两者都在 PASSIVE_LEVEL 调用。
// 线程与诊断操作经同一个单飞闸互斥，共享字段的拷入拷出持 SigLock（"并发与加锁"）。
NTSTATUS HrxSignalStart(PHRX_DEVICE Ctx);
NTSTATUS HrxSignalStop(PHRX_DEVICE Ctx);

// 运行时调试开关（hrx_signal.c；诊断属性 DEBUG）。HrxDebugSet 的 Seconds 为 0 时关，1～600 时打开
// 该秒数（hrx_calc.h 的 HRX_DEBUG_SECONDS_MAX），写一行并唤醒信号线程；不写注册表，不重启设备。
// HrxDebugQuery 返回是否开着与剩余毫秒数，已到期而线程还没清时由它清 0 并写一行。打开期间信号线程
// 每轮写调试转储（原始读数与 AVI 字节、引脚每秒的分段耗时、音频每秒的电平）。IRQL <= DISPATCH_LEVEL。
VOID HrxDebugSet(PHRX_DEVICE Ctx, uint32_t Seconds);
uint32_t HrxDebugQuery(PHRX_DEVICE Ctx, uint32_t *RemainingMs);

// 设备上下文的归属（SigOwner）：移除设备时线程还没退出，上下文交给线程，线程退出时释放。
// 两边各做一次 InterlockedCompareExchange，只有一边释放。
#define HRX_SIG_OWNER_DEVICE 0  // 设备一侧持有（缺省）
#define HRX_SIG_OWNER_DONE   1  // 线程已做完，此后不再访问上下文
#define HRX_SIG_OWNER_THREAD 2  // 设备已移除，上下文归线程，线程退出时调用 HrxDeviceRelease

// 移除设备时线程还没退出：把设备上下文交给线程（hrx_signal.c）。调用前设备一侧对上下文的
// 访问都已做完。返回 1 = 已交出，调用方此后不得访问 Ctx；0 = 线程恰已做完，调用方自己释放。
int HrxSignalHandOver(PHRX_DEVICE Ctx);

// 释放设备上下文（hrx_driver.c）：补释放收尾时没能释放的缓冲与适配器（HrxDmaAdapterRelease
// 在 DMA 还开着时跳过并保留它们；"已武装"仍为 1 时不释放——有意泄漏，硬件可能仍在写），
// 解除尚未解除的映射，放开为挡住线程留着的单飞闸（SigFenced），释放上下文（缓存更新的工作项
// 到时限仍在运行时上下文保留不释放，见 HrxFilterCacheRelease）。调用者：移除设备
// （线程已退出时）与信号线程（设备移除时它还没退出，退出时调用）。PASSIVE_LEVEL。
VOID HrxDeviceRelease(PHRX_DEVICE Ctx);
