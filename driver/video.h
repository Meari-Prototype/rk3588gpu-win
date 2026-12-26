// video.h：视频单元平台的设备侧状态与硬件侧入口——GPU_DEVICE.Vid 指向的视频状态字段、vdec0 窗口映射，
//   以及 video_hw.c 提供的函数声明。纯判定在 video_calc.h（主机单测直接包含）。
// 文档：VID-PLAT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu.h"    // 自足：ntddk 类型与 GPU_DEVICE 先于本头；rk3588gpu.h 不再包含本头，不成环
#include "video_calc.h"   // RKG_VID_SNAP：快照结构与纯判定
#include "video_av1_calc.h"   // GPU_VIDEO 的 AV1 中断计数数组按它的条数定长（RKG_VID_AV1_ST_COUNT、RKG_VID_AV1_MMU_KINDS）
#include "video_venc_calc.h"  // GPU_VIDEO 的编码前置条件计数数组按它的条数定长（RKG_VID_VENC_SKIP_COUNT）
#include "video_vdec1_calc.h" // RKG_VID_VDEC1_SNAP：vdec1 的快照结构（RKG_VID_USNAP 联合的成员）
#include "video_v121_calc.h"  // RKG_VID_V121_SNAP：VDPU121 的快照结构（RKG_VID_USNAP 联合的成员）
#include "video_jpgd_calc.h"  // RKG_VID_JPGD_SNAP：rkjpegd 的快照结构（RKG_VID_USNAP 联合的成员）
#include "video_jpege_calc.h" // RKG_VID_JPE_SNAP：VEPU121 四核的快照结构（RKG_VID_USNAP 联合的成员）
#include "video_rga3_calc.h"  // RKG_VID_RGA3_SNAP：RGA3 两核的快照结构（RKG_VID_USNAP 联合的成员）
#include "video_iep2_calc.h"  // RKG_VID_IEP2_SNAP：IEP2 的快照结构（RKG_VID_USNAP 联合的成员）
#include "video_mcore_calc.h" // 两引擎节点的计数与上下文绑定表（RKG_VID_MC_CNT、RKG_VID_MC_CTX_TBL）
#include "video_rtpm_calc.h"  // 运行时电源的组件表、切换判定与 F 状态的取值（GPU_VIDEO 的 Rtpm 一段）
#include "rk3588gpu_wddm.h"   // rkgpu_video_enc_result：编码上下文的结果环与 Escape 0xE0A 的出参

// 编码单元复位入口的拒绝原因数（GPU_VIDEO 的 EncRstRefused[] 的长度）。原因与行文在 video_venc_hw.c 的
//   VID_VENC_RST_REF_*：0 = 编码核 0 的窗口没有映射齐，1 = 编码已经是失效状态
#define RKG_VID_ENC_RST_REF_COUNT 2u

// 单元的电源链状态（RKG_VID_UNIT_ST 的 State，读写都在 CtlLock 内；整卡复位那一条不持锁，独占由整卡复位的 HwGate
//   保证）：
#define RKG_VID_ST_OK       0u   // 没有探测过，或最近一次探测完整结束
#define RKG_VID_ST_BROKEN   1u   // 失效：上电后回退也失败（或下电失败），之后的探测按 STATUS_INVALID_DEVICE_STATE 拒绝

// 视频单元（有自己电源链的硬件块）的下标：GPU_VIDEO 的 Unit[] 与单元描述（video_hw.c 的 RkgVidUnitDescOf）都按它排。
//   单元与引擎一一对应时下标相同（引擎描述里的 PwrUnit 写明对应关系）。新增一个单元在这里加一个下标
#define RKG_VID_UNIT_VDEC0  0u   // vdec0（VDPU381），开关 VideoEnable
#define RKG_VID_UNIT_AV1    1u   // AV1（VDPU981）与它的 VSI IOMMU，开关 VideoAv1
#define RKG_VID_UNIT_VENC0  2u   // 编码核 0（VEPU580）与它的两组 IOMMU，开关 VideoEnc
#define RKG_VID_UNIT_VDEC1  3u   // vdec1（VDPU381，第二个解码核），开关 VideoDec1（探测单元号 1 一直留给它）
#define RKG_VID_UNIT_VENC1  4u   // 编码核 1（VEPU580 的第二个核）与它的两组 IOMMU，开关 VideoEnc1；探测单元号 4 留给它
#define RKG_VID_UNIT_VDPU121 5u  // VDPU121（旧格式解码，PD_VDPU 下）与它的一组 IOMMU，开关 VideoLegacy；探测单元号 5
#define RKG_VID_UNIT_JPEGD  6u   // rkjpegd（JPEG 解码，PD_VDPU 下）与它的一组 IOMMU，开关 VideoJpeg；探测单元号 6。
                                 //   Unit[] 与单元描述在接入的那一步一起加进 RKG_VID_UNIT_COUNT
#define RKG_VID_UNIT_JPEGE0 7u   // VEPU121 的核 0（JPEG 编码，PD_VDPU 下）与它的一组 IOMMU，开关 VideoJpege 选中时取；
                                 //   探测单元号 7 一次读四核。四个核的下标在单元描述接进来时一起加进 RKG_VID_UNIT_COUNT
#define RKG_VID_UNIT_JPEGE1 8u   // VEPU121 的核 1，与核 0 同一开关、同一窗口（核 n 在 +n×0x4000）
#define RKG_VID_UNIT_JPEGE2 9u   // VEPU121 的核 2
#define RKG_VID_UNIT_JPEGE3 10u  // VEPU121 的核 3
#define RKG_VID_UNIT_RGA3_0 11u  // RGA3 的核 0（二维加速，PD_RGA30 下）与它的一组 IOMMU，开关 VideoRga 选中时取；
                                 //   探测单元号 8。两个核的下标在单元描述接进来时一起加进 RKG_VID_UNIT_COUNT
#define RKG_VID_UNIT_RGA3_1 12u  // RGA3 的核 1（PD_RGA31 是顶层域）
#define RKG_VID_UNIT_IEP2   13u  // IEP2（去隔行，PD_VDPU 下）与它的一组 IOMMU，开关 VideoIep；探测单元号 9
#define RKG_VID_UNIT_COUNT  14u  // Unit[] 与单元描述按它排；一个单元接入单元描述时加 1（四个 VEPU121 核一起加 4，
                                 //   RGA3 两核在接入单元描述时加 2；只定下标的核先不加）

// VDPU 公共段引用计数（GPU_VIDEO 的 VdpuRefs）里一个单元的位：掩码按单元号置位，公共段上有几个使用者就有几个 1
#define RKG_VID_VDPU_REF(Unit)   (1u << (Unit))

// 每个单元一份的状态（GPU_VIDEO 的 Unit[]）。原因段的口径五个单元相同：同一原因只在第一次写行，之后只计数
typedef struct _RKG_VID_UNIT_ST {
  ULONG       Enable;        // 最近一次读到的开关换算结果：1 = 这一次要上电，0 = 不上电（RKG_VID_SW_R_*）
  ULONG       SwReason;      // 上次写开关原因行时的换算原因；与 SwValue 一起决定"同一原因只写第一次"
  ULONG       SwValue;       // 上次写开关原因行时收到的取值（值读不出来时是 NTSTATUS）
  ULONG       SwRefused;     // 开关拒绝（本次不上电）的累计次数：原因只在第一次写行，原因变化时重写
  ULONG       State;         // RKG_VID_ST_*
  ULONG       BrokenRefused; // "失效"后拒绝上电与下电的次数（标失效时清零，失效之后的第一次拒绝写一行）
  ULONG       NoMapRefused;  // PMU 或 CRU 没有映射时拒绝上电与下电的次数
  ULONG       WinRefused;    // 单元窗口没有映射时拒绝上电链、复位或分页的次数（行文按调用处）
  ULONG       CheckRefused;  // 判定拒绝（"能否上电"、"能否访问"）与读数无效共用的累计次数：原因变化（项、寄存器组、
                             //   偏移或读数不同）时重写一行；上电链成功、复位成功与探测整次成功清零，下电链不清
  RKG_VID_CHK CheckLast;     // 上次写原因行时记录的判定拒绝原因；RkgVidChkLogAgain 拿它与本次比较
  ULONG       UpCount;       // 上电链完成的次数（下电链的 I 行写它）
  ULONG       DownCount;     // 下电链完成的次数
  ULONG       SeqFailStep;   // 上电表上一次停在第几步（0 = 没有停在表里）；上电结论行写它（video_hw.c 记）
  ULONG       SeqFailOff;    // 上面那一步的寄存器偏移
  ULONG       SeqFailExpect; // 上面那一步的期望值
  ULONG       SeqFailLast;   // 上面那一步的读数（判据按"期望与读数"判上电失败的原因）
  ULONG       ClrCache;      // VDPU121 与 VEPU121 四核：清缓存开关的换算结果，1 = 作业写清缓存一笔（RkgVidJobV121 /
                              //   RkgVidJobJpege）、0 = 不写（RkgVidJobV121NoClr / RkgVidJobJpegeNoClr）。各自的开关
                              //   （VideoLegacyClrCache、VideoJpegeClrCache）在上电链读一次存进这里，作业生成时按它选
                              //   作业描述；其它单元不用
  ULONG       ClrCacheShown; // 同上两个单元：上次为"取值不是 0 或 1"写 W 行时收到的取值（0 = 没写过）：同一取值只写第一次
  BOOLEAN     Running;       // "在运行"：1 = ISR 才读这个单元的寄存器。上电链的末段置，下电链在关闭分页之前清；复位
                             //   入口在动寄存器之前清、成功之后置回。只在同步例程里改（RkgVidUnitSetRunning）
} RKG_VID_UNIT_ST;

// 一个单元的上电结论与电源状态（GPU_VIDEO 的 Ready[]）。按需上电之后，每个单元在第一次被用到时才上电：结论行按
//   设计判断的格式写"就绪用了多少毫秒"或"停在哪一步、原因与读数"，判据读这一行与 Escape 0xE11，不解析整份日志去
//   推断。字段只有写者（持 CtlLock 的上电与下电链：video_rtpm.c 按单元的 ChainUp / ChainDown 调用）与读者（Escape，
//   PASSIVE、不持锁）两方，读者按 Seq 前后比较判断有没有在读到一半时被改写。
typedef struct _RKG_VID_UNIT_READY {
  volatile LONG Seq;        // 每写一次加 1：读者前后各读一次，值不同就说明读到的是一半新一半旧
  volatile LONG Have;       // 1 = 有一行结论（0 = 这个单元还没有被上电过）
  volatile LONG Ready;      // 1 = 就绪（上电链完成），0 = 未就绪或已下电
  volatile LONG Powered;    // 1 = 单元现在上电（在运行）；0 = 未上电
  volatile LONG ElapsedMs;  // 最近一次从开始上电到结论的用时（毫秒）
  volatile LONG Hwid;       // 最近一次上电读到的产品号（0 = 没有读到）
  volatile LONG Step;       // 未就绪停在的步骤（RKG_VID_UNIT_STEP_*）
  volatile LONG ChainStep;  // 上电链停在第几步（上电表的步号；0 = 不在链里）
  volatile LONG LastValue;  // 上电链失败那一笔的期望值（ChainStep 为 0 时无意义）
  volatile LONG LastRead;   // 上电链失败那一笔的读数
  char           Reason[RKG_VID_UNIT_REASON_CHARS];  // 未就绪的原因（ASCII，NUL 结尾）；就绪时为空
  char           Line[RKG_VID_UNIT_LINE_CHARS];      // 组装好的结论行（RkgVidCalcUnitLine），NUL 结尾
} RKG_VID_UNIT_READY;

// 按需探测的拒绝原因（GPU_VIDEO 的 ProbeRefused[] 的下标）。前两项是 video_calc.h 的 RkgVidProbeInOk 给的取值；行文见
//   video_hw.c 的 RkgVidProbeRefuseLog，每个原因只在第一次写行
#define RKG_VID_PROBE_REF_NOWIN_VDEC0  2u   // 单元 0 的模式 1、2 但资源表里没有 vdec0 窗口
#define RKG_VID_PROBE_REF_NOWIN_AV1    3u   // 单元 2 的模式 1、2 但 AV1 的两块窗口没有映射齐
#define RKG_VID_PROBE_REF_BUSY_VIDEO   4u   // 单元 0、2：vdec0 的上电链已上电（"视频在运行"）
#define RKG_VID_PROBE_REF_MODE_VENC    5u   // 单元 3、4 的模式不是 0、1、2
#define RKG_VID_PROBE_REF_NOWIN_VENC   6u   // 单元 3、4 的模式 1、2 但该核的两块窗口没有映射齐
#define RKG_VID_PROBE_REF_NOPMU_VENC   7u   // 单元 3、4：PMU 或 CRU 没有映射，编码快照读不到
#define RKG_VID_PROBE_REF_BUSY_VENC    8u   // 单元 3、4：编码核 0 已由上电链上电
#define RKG_VID_PROBE_REF_BROKEN_VENC  9u   // 单元 3、4：编码已失效
#define RKG_VID_PROBE_REF_NOPMU_VDEC1  10u  // 单元 1：PMU 或 CRU 没有映射，vdec1 快照读不到
#define RKG_VID_PROBE_REF_NOWIN_VDEC1  11u  // 单元 1 的模式 1、2 但资源表里没有 vdec1 窗口
#define RKG_VID_PROBE_REF_BROKEN_VDEC1 12u  // 单元 1：vdec1 已失效
#define RKG_VID_PROBE_REF_BUSY_VDEC1   13u  // 单元 1：vdec0 或 vdec1 的上电链已上电（视频单元任一在运行）
#define RKG_VID_PROBE_REF_NOPMU_VDPU121  14u // 单元 5：PMU 或 CRU 没有映射，VDPU121 快照读不到
#define RKG_VID_PROBE_REF_NOWIN_VDPU121  15u // 单元 5 的模式 1、2 但资源表里没有 VDPU121 窗口
#define RKG_VID_PROBE_REF_BROKEN_VDPU121 16u // 单元 5：VDPU121 已失效
#define RKG_VID_PROBE_REF_BUSY_VDPU121   17u // 单元 5：VDPU121 或别的视频单元在运行
#define RKG_VID_PROBE_REF_NOPMU_JPGD     18u // 单元 6：PMU 或 CRU 没有映射，rkjpegd 快照读不到
#define RKG_VID_PROBE_REF_NOWIN_JPGD     19u // 单元 6 的模式 1、2 但资源表里没有 rkjpegd 窗口
#define RKG_VID_PROBE_REF_BROKEN_JPGD    20u // 单元 6：rkjpegd 已失效
#define RKG_VID_PROBE_REF_BUSY_JPGD      21u // 单元 6：rkjpegd 或别的视频单元在运行
// 任何一个单元的探测体之前：运行时电源正在切换（RtpmSwitching）、任一引擎被 RtpmHold 扣着或任一视频单元仍在运行
//   （Running / EncOn / Enc1On）时按"设备忙"拒绝。按需上电下"组件在 F1、单元未运行"放行探测，探测结束后单元仍断电、
//   F1 记账不变。与下面各单元探测体里的"视频在运行"忙拒绝分开计数
#define RKG_VID_PROBE_REF_BUSY_RTPM      22u
#define RKG_VID_PROBE_REF_NOPMU_JPEGE    23u // 单元 7：PMU 或 CRU 没有映射，四核的快照读不到
#define RKG_VID_PROBE_REF_NOWIN_JPEGE    24u // 单元 7 的模式 1、2 但资源表里没有 VEPU121 窗口
#define RKG_VID_PROBE_REF_BROKEN_JPEGE   25u // 单元 7：选中的核里有一个已失效
#define RKG_VID_PROBE_REF_BUSY_JPEGE     26u // 单元 7：任一视频单元或四核之一在运行
#define RKG_VID_PROBE_REF_NOPMU_RGA3     27u // 单元 8：PMU 或 CRU 没有映射，RGA3 快照读不到
#define RKG_VID_PROBE_REF_NOWIN_RGA3     28u // 单元 8 的模式 1、2 但选中的核里有窗口没有映射
#define RKG_VID_PROBE_REF_BROKEN_RGA3    29u // 单元 8：选中的核里有一个已失效
#define RKG_VID_PROBE_REF_BUSY_RGA3      30u // 单元 8：任一视频单元或两核之一在运行
#define RKG_VID_PROBE_REF_NOPMU_IEP2     31u // 单元 9：PMU 或 CRU 没有映射，IEP2 快照读不到
#define RKG_VID_PROBE_REF_NOWIN_IEP2     32u // 单元 9 的模式 1、2 但资源表里没有 IEP2 窗口
#define RKG_VID_PROBE_REF_BROKEN_IEP2    33u // 单元 9：IEP2 已失效
#define RKG_VID_PROBE_REF_BUSY_IEP2      34u // 单元 9：IEP2 或别的视频单元在运行
#define RKG_VID_PROBE_REF_TOTAL          35u

// 视频单元的二十七路中断：测试 ACPI 表 GPU0 的 _CRS 在 vop 之后给的二十七路（docs/install/acpi/gpu-node/reference.md）：
// vdec0 的两路、AV1 的两路、编码核 0/1 各一路加各自的 IOMMU 组两路、vdec1 的两路、VDPU121 与 rkjpegd 各两路、
// VEPU121 四个核各一路加各自 IOMMU 一路、RGA3 两个核各一路、IEP2 一路（RGA3 每路与 IEP2 的一路同时是该单元与
// 它的 IOMMU 的中断）。VDPU121 与
// rkjpegd 的四路只登记，不进 Irq[]：两个单元不上电时不会拉
// 中断，没有单元认领的中断由 hw.c 的 RkgDxgkInterruptRoutine 按"不是本设备的"返回（VDPU121 的两路由 RkgVidV121Isr
// 认领与清源，rkjpegd 的两路由 RkgVidJpgdIsr）。VEPU121 的八路同样只登记：四个核不上电，没有分支读它们的窗口。
// RGA3 的两路与 IEP2 的一路同样只登记：单元不上电时不拉中断，没有分支读它们的窗口。Irq[] 的三项带着 GPU 的屏蔽镜像与计数，
// 视频的屏蔽在 vdec0 的 function 段与两组 IOMMU 的 INT_MASK 里（编码核的
// 屏蔽在接入 ISR 时核对）；AV1 的两路没有屏蔽寄存器，开关靠"AV1 在运行"标志与 VSI 分页的先后。GSIV = GIC SPI + 32；
// 写法与理由见 docs/video/platform/interrupts/design.md。
#define RKG_VID_IRQ_VDEC0   0u   // 索引：vdec0 的解码核，SPI 95
#define RKG_VID_IRQ_IOMMU   1u   // 索引：vdec0 的 IOMMU，SPI 96
#define RKG_VID_IRQ_AV1     2u   // 索引：AV1 解码器（VDPU981），SPI 108
#define RKG_VID_IRQ_AV1_MMU 3u   // 索引：AV1 的 VSI IOMMU，SPI 109
#define RKG_VID_IRQ_VENC0       4u   // 索引：编码核 0（VEPU580），SPI 101
#define RKG_VID_IRQ_VENC0_MMU0  5u   // 索引：编码核 0 的 IOMMU 组 0，SPI 99
#define RKG_VID_IRQ_VENC0_MMU1  6u   // 索引：编码核 0 的 IOMMU 组 1，SPI 100
#define RKG_VID_IRQ_VENC1       7u   // 索引：编码核 1，SPI 104
#define RKG_VID_IRQ_VENC1_MMU0  8u   // 索引：编码核 1 的 IOMMU 组 0，SPI 102
#define RKG_VID_IRQ_VENC1_MMU1  9u   // 索引：编码核 1 的 IOMMU 组 1，SPI 103
#define RKG_VID_IRQ_VDEC1       10u  // 索引：vdec1 的解码核（VDPU381 核 1），SPI 97
#define RKG_VID_IRQ_VDEC1_MMU   11u  // 索引：vdec1 的 IOMMU，SPI 98
#define RKG_VID_IRQ_VDPU121     12u  // 索引：VDPU121 的解码器，SPI 119
#define RKG_VID_IRQ_VDPU121_MMU 13u  // 索引：VDPU121 的 IOMMU，SPI 118
#define RKG_VID_IRQ_JPEGD       14u  // 索引：rkjpegd，SPI 129
#define RKG_VID_IRQ_JPEGD_MMU   15u  // 索引：rkjpegd 的 IOMMU，SPI 130
#define RKG_VID_IRQ_JPEGE0      16u  // 索引：VEPU121 核 0（JPEG 编码），SPI 122
#define RKG_VID_IRQ_JPEGE0_MMU  17u  // 索引：VEPU121 核 0 的 IOMMU，SPI 121
#define RKG_VID_IRQ_JPEGE1      18u  // 索引：VEPU121 核 1，SPI 124
#define RKG_VID_IRQ_JPEGE1_MMU  19u  // 索引：VEPU121 核 1 的 IOMMU，SPI 123
#define RKG_VID_IRQ_JPEGE2      20u  // 索引：VEPU121 核 2，SPI 126
#define RKG_VID_IRQ_JPEGE2_MMU  21u  // 索引：VEPU121 核 2 的 IOMMU，SPI 125
#define RKG_VID_IRQ_JPEGE3      22u  // 索引：VEPU121 核 3，SPI 128
#define RKG_VID_IRQ_JPEGE3_MMU  23u  // 索引：VEPU121 核 3 的 IOMMU，SPI 127
#define RKG_VID_IRQ_RGA3_0      24u  // 索引：RGA3 核 0 与它的 IOMMU（一路两个来源），SPI 114
#define RKG_VID_IRQ_RGA3_1      25u  // 索引：RGA3 核 1 与它的 IOMMU（一路两个来源），SPI 115
#define RKG_VID_IRQ_IEP2        26u  // 索引：IEP2 与它的 IOMMU（一路两个来源），SPI 117
#define RKG_VID_IRQ_COUNT       RKG_VID_IRQ_RES_IEP2  // 二十七路。路数只计视频中断的槽位，八个取值与按路数写哪一行
#define RKG_VID_IRQ_COUNT_VDEC0 RKG_VID_IRQ_RES_VDEC0 //   在 video_calc.h 的 RKG_VID_IRQ_RES_*（video_hw.c 的
#define RKG_VID_IRQ_COUNT_AV1   RKG_VID_IRQ_RES_AV1   //   RkgVidIrqResource 登记、RkgVidIrqResReport 选行与主机单测用同一份）
#define RKG_VID_GSIV_VDEC0  127u
#define RKG_VID_GSIV_IOMMU  128u
#define RKG_VID_GSIV_AV1    140u
#define RKG_VID_GSIV_AV1_MMU 141u
#define RKG_VID_GSIV_VENC0       133u
#define RKG_VID_GSIV_VENC0_MMU0  131u
#define RKG_VID_GSIV_VENC0_MMU1  132u
#define RKG_VID_GSIV_VENC1       136u
#define RKG_VID_GSIV_VENC1_MMU0  134u
#define RKG_VID_GSIV_VENC1_MMU1  135u
#define RKG_VID_GSIV_VDEC1       129u
#define RKG_VID_GSIV_VDEC1_MMU   130u
#define RKG_VID_GSIV_VDPU121     151u
#define RKG_VID_GSIV_VDPU121_MMU 150u
#define RKG_VID_GSIV_JPEGD       161u
#define RKG_VID_GSIV_JPEGD_MMU   162u
#define RKG_VID_GSIV_JPEGE0      154u
#define RKG_VID_GSIV_JPEGE0_MMU  153u
#define RKG_VID_GSIV_JPEGE1      156u
#define RKG_VID_GSIV_JPEGE1_MMU  155u
#define RKG_VID_GSIV_JPEGE2      158u
#define RKG_VID_GSIV_JPEGE2_MMU  157u
#define RKG_VID_GSIV_JPEGE3      160u
#define RKG_VID_GSIV_JPEGE3_MMU  159u
#define RKG_VID_GSIV_RGA3_0      146u
#define RKG_VID_GSIV_RGA3_1      147u
#define RKG_VID_GSIV_IEP2        149u

// VDPU121 的 0x4DC 里 DPC 解码的项数（bit0、4、5、6、8、9、12、13 八项，位义与厂商的 VDPU2 相同；表在
//   video_v121_hw.c）。bit1 是中断屏蔽位，不是状态，不进表
#define RKG_VID_V121_ST_COUNT    8u

// 视频状态字段（GPU_DEVICE.Vid 指向，AddDevice 分配）。Vdec0 与 AV1 两块窗口的映射都只建不访问：视频单元的电源域可能
// 断电，电源域断电时读写寄存器会阻塞总线，寄存器访问只发生在按需探测里（探测先做"能否访问"判定）。
// 每个视频引擎的作业队列与计数（VID-ENG-JOB）：GPU_VIDEO 的 Eng[RKG_VID_ENGINE_COUNT]，0 = vdec0（节点 1），
//   1 = AV1（节点 2），2 = 编码核 0（VEPU580，节点 1、2 或 3，由节点表按在运行的单元给出），3 = vdec1（VDPU381 的
//   第二个解码核，节点 1 的第二引擎——两引擎节点的提交按上下文分派进它，见 GPU_VIDEO.McNode 的说明），4 = 编码核 1、
//   5 = VDPU121、6 = rkjpegd（各自一个主引擎节点，接在编码节点之后）。作业的执行与完成
//   （提交、入队、启动、完成、抢占应答、清队列）按引擎号在 vdec 一族（vdec.c、vid_mcore.c、vid_reset.c）执行；每个引擎自己有一把 VidJobLock、一个
//   VidJobs 与一套计数，各边的队首互不影响。字段名沿用原有的作业队列字段，每处引用按引擎号取 Eng[引擎号]。
//   队列、在执行的作业与"等复位"标志由各自的 VidJobLock 护；ISR 不碰这几个字段（它只搬读数），因此这把锁只在
//   PASSIVE 与 DISPATCH 之间用。VidJobLock 与 VidJobs 在第一个视频上下文建立时初始化（ddi.c 的 RkgCreateVideoContext
//   调 RkgVidJobInit，PASSIVE；那时这个设备上还没有视频上下文，因此不可能有提交），VidJobReady 在初始化完成之后才发布。
//   下电链、上电（清上一次下电之后才进来的作业）与进程销毁各有一处清队列（RkgVidJobPurge 对每个引擎各做一次）：
//   下电时把 VidJobBusy / VidJobBlocked / VidPreemptAsk 一起归 0，下一次上电沿用同一个队列，不重新初始化。
//   计数的累加一律用 Interlocked：提交在 PASSIVE、完成判定在 DISPATCH，两处会并发。
typedef struct _RKG_VID_JOB_ENG {
  volatile LONG      VidJobReady;  // 1 = VidJobLock 与 VidJobs 已初始化（发布在初始化之后）
  volatile LONG      VidJobInit;   // 1 = 有一个调用者正在初始化（第一个赢家）
  KSPIN_LOCK         VidJobLock;   // 队首指针、在执行的作业与下面几个计数的锁
  LIST_ENTRY         VidJobs;      // 作业队列（RKG_VID_JOB，结构在 video_eng.h，只给 vdec 一族与单元文件）：队首是正在执行的作业
  volatile LONG      VidJobStartRef;// 正在写寄存器的那一次启动（0 或 1）：清队列要等它归 0 才能释放作业
  volatile LONG      VidJobStartPid;// 那一次启动所属的进程号（只进日志）
  volatile LONG64    VidJobStartVmSeq;// 那一次启动所属进程 VM 的 RKG_VM.Seq（VidJobStartRef 非 0 时有效）：与计数在 VidJobLock
                                    //   内一起写，进程销毁的清队列按它判断要不要等（别的进程的启动不等，video_calc.h 的
                                    //   RkgVidPurgeStartPlan）。不用进程号：虚拟机的全部进程共用 vmmem 的进程号
  volatile LONG      VidJobTakeVdec0;// RkgVidJobDpc 取走并交给 RkgVidDpc 计数的 0x380 读数（一份位只计一次）
  volatile LONG      VidJobTakeMmu[RKG_VID_MMU_GROUPS];// 同上，两组的 INT_STATUS（页错误与总线错）
  volatile LONG      VidJobBusy;   // 1 = 队首已经启动、还没报完成
  volatile LONG      VidJobBlocked;// "等复位"，非 0 时不再启动新作业（两个值同等挡启动）：
                                   //   1 = 作业的错误位、超时、页错误，或进程销毁清掉了正在执行的队首：必须等本引擎的
                                   //       复位成功才放开；
                                   //   2 = 下电与整卡复位的整队清清掉了正在执行的队首：单元随后被复位或断电，重新上电
                                   //       之后可以放开（上电时的 RkgVidRstInit、第二引擎提交之前的 vidRstPrepare）
  volatile LONG      RtpmOff;      // 1 = 本引擎的单元由运行时电源关闭（不是失败、也不是没开）：提交照常受理、作业排队
                                   //   不启动，驱动自己把节点带回 F0（video_rtpm.c）。与 VidJobBlocked 分开：它不表示
                                   //   复位、也不清队列
  volatile LONG      RtpmHold;     // 1 = 推队列暂停：节点的 F1 判定通过之后到下电完成，以及节点上电开始到全部单元
                                   //   上电完成（同一节点的每个引擎一起置；下电完成时一起清，上电时逐个引擎放开）。
                                   //   vidJobPump 看到它不启动作业；VideoRtpm 为 0 时恒为 0
  volatile LONG      VidPreemptAsk;// 1 = 本引擎有抢占请求等着应答（单引擎节点；两引擎节点记在 RKG_VID_MC_NODE.Ask）
  volatile LONG      VidPreemptFence; // 等的抢占栅栏号（VidPreemptAsk 为 1 时有效）
  volatile LONG      VidReportHold;// 已经从队列摘下、还没有上报完成的作业数：摘下的那一段 VidJobLock 内加，vidJobFinish
                                   //   上报之后减。非 0 时不应答抢占——应答之后再报这些栅栏号，系统已经把它们撤回
  volatile LONG      VidPreemptDropped;// 应答抢占时摘下、不报完成的未开始作业数（累计；两引擎节点记在主引擎上）
  volatile LONG      VidLastFence; // 本引擎所在节点最近上报的栅栏号：该节点上报器的"最后上报值"，只在
                                   //   GPU_DEVICE.ReportLock[节点序] 下写（report.c），不与节点 0 混用
  volatile LONG      VidSubmit;    // 进入 RkgVidSubmit 的提交数
  volatile LONG      VidSubmitOk;  // 通过校验并进入队列要执行的作业数
  volatile LONG      VidJobStart;  // 启动作业的次数
  volatile LONG      VidJobDone;   // 上报完成的次数
  volatile LONG      VidPrevVerdict;// 本引擎所在节点上一个上报完成的作业的判定（RKG_VID_JOB_*，还没有完成过时为 0；
                                   //   两引擎节点记在主引擎上）：只用来决定下一个完成行写不写（RkgVidJobDoneLogs）
  volatile LONG      VidJobFail;   // 有错误位或硬件超时的次数
  volatile LONG      VidLastStatus; // 最近一次判过的状态读数（vdec0 是 0x380，含 bit0、bit1；AV1 是 swreg1）：只在有在飞
                                    //   作业、判定之前写，没有在飞作业时到达的中断不改它；超时由定时器判定、不读状态，
                                    //   那种情况下留着的是上一个作业的读数。vdec0 的诊断汇总行与 VIDEO_STATE 的 Last、
                                    //   AV1 的 VIDEO_STATE Av1Last 取它
  volatile LONG      VidQueueDepth;// 队列里的作业数（瞬时值）：已受理而未完成的作业，正在执行的那一个也在内
  volatile LONG      VidInflightMax;// VidQueueDepth 出现过的最大值（入队时在 VidJobLock 里更新）；启动设备时清零
                                    //   （RkgVidInflightReset），VIDEO_STATE 版本 4 的 *InflightMax 取它
  volatile LONG      VidPreemptDone;// 应答抢占的次数
  volatile LONG      VidReject[RKG_VID_REJ_TOTAL];       // 校验拒绝的按原因计数（下标 RKG_VID_REJ_*）
  volatile LONG      VidRejectShown[RKG_VID_REJ_TOTAL];  // 该原因是否已经写过一行（1 = 写过）
  volatile LONG      VidEntryMax;  // 通过校验的提交里最多的条目数
  volatile LONG      VidRefused[RKG_VID_JOB_GO_TOTAL];   // 拒绝启动的按原因计数（下标 RKG_VID_JOB_GO_*）
  volatile LONG      VidRefusedShown[RKG_VID_JOB_GO_TOTAL]; // 该原因是否已经写过一行
  volatile LONG      VidAllocFail; // 写表副本（非分页 3088 字节）分配失败的次数：原因行只写第一次
  volatile LONG      VidFaultLogged;// "作业遇到 IOMMU 故障"的原因行已写过（之后只计数）
  volatile LONG      VidJobPurged; // 下电与进程销毁的清队列丢弃的作业数（累计）
  volatile LONG      VidPurgeSlow; // 清队列等"启动写完"超过 50 ms 的次数（照样等到写完为止，每次写一行 W）
  volatile LONG      VidPurgeOther;// 进程销毁时正在写寄存器的启动属于别的进程、没有等它的次数
  volatile LONG      VidJobDumped; // 失败作业补写写表的次数（前 16 个作业写行，之后只计数）
  volatile LONG      RcbReplaced;  // 启动作业时换成 SRAM 窗口地址的笔数（本引擎累计，启动设备时清零）
  volatile LONG      RcbReadback;  // 1 = 本引擎已经写过一次 SRAM 行缓冲的读回行（每个引擎只在第一个替换过的作业完成时
                                    //   写一次：启动设备时与 RkgVidJobInit 清零）
  volatile LONG      VidZeroDma;   // 0 字节命令缓冲但写表里有条目的提交数（前 64 次写行，之后只计数）
  // 超时、复位与页错误（VID-ENG-RST、VID-MMU-PF）：每个引擎一套定时器、DPC、工作项、复位标志与一份页错误的现场。
  //   一个引擎的作业超时只复位它自己：另一个引擎的计时器、队列与页错误现场都不动。三个对象与两个标志同生共死：
  //   上电链置"在运行"之后按引擎建立（工作项按需分配，下电时保留了指针的那一个直接复用），下电时置"停止中"、
  //   取消定时器、排空 DPC、等在锁外读到"已排队"为 0 才释放。生命周期的理由见
  //   docs\video\engine\engine-reset\design.md
  struct _GPU_DEVICE *VidRstDev;  // 所属设备：定时器的 DPC 与复位工作项的 Context 是本结构（&GPU_VIDEO.Eng[i]），
                                  //   RkgVidJobInit 时填；两个例程从这里取回设备，引擎号由指针之差算出
  volatile LONG      VidRstInit;      // 1 = VidRstLock 已初始化（只第一次上电做一次）
  KSPIN_LOCK         VidRstLock;      // "已排队"与"停止中"两个标志的锁：排队与释放的竞态靠它闭合
  volatile LONG      VidRstQueued;    // 1 = 工作项在队列里或正在执行（下电要等它归 0）
  volatile LONG      VidRstStopping;  // 1 = 正在下电：DPC 不再排队，工作项早退、不碰硬件
  KTIMER             VidRstTimer;     // 本引擎每作业超时的一次性通知定时器
  KDPC               VidRstDpc;       // 到期：核对停止中与作业、置已排队、IoQueueWorkItemEx
  PIO_WORKITEM       VidRstWork;      // 复位工作项（NULL = 还没分配，或上一次下电等到了 0 并已释放）
  ULONG64            VidRstT0;        // 布置定时器时那个作业的启动时刻：DPC 用它与队首作业的启动时刻核对是不是同一个作业
  volatile LONG      VidResetAsk;     // 1 = 本引擎复位待处理或正在进行：提交留队等复位、推队列不启动，引擎状态报不响应（延迟完成只在整卡复位期间）
  volatile LONG      VidResetRun;     // 1 = 本引擎的复位体正在执行（工作项、ResetEngine、整卡复位三条路互斥）
  volatile LONG      VidRstWhy;       // 待处理的那一次复位的原因（RKG_VID_RST_WHY_*）
  volatile LONG      VidRstAgain;     // 1 = 工作项已开始执行之后又来了一次复位请求：例程返回之前再排一次（VidRstLock 保护）
  volatile LONG      VidRstAgainWhy;  // 那一次请求的原因（RKG_VID_RST_WHY_*），重排时写进 VidRstWhy
  // 页错误上报：DPC 解码之后把归属拷成值放进这几个字段，工作项在 PASSIVE 上报（DPC 到上报之间进程可能销毁）
  volatile LONG      VidPfPending;    // 1 = 本引擎有一次页错误等着上报
  ULONG              VidPfIova;       // 故障地址（PAGE_FAULT_ADDR 的读数）
  ULONG              VidPfGroup;      // 哪一组的故障（0 或 1；AV1 的 VSI 只有一组，按 0 记）
  ULONG              VidPfKind;       // RKG_VID_MMU_FLT_*
  ULONG              VidPfWrite;      // 1 = 写访问
  UINT               VidPfFence;      // 肇事作业的提交栅栏号
  ULONG              VidPfPid;        // 肇事作业的进程号
  PVOID              VidPfCtx;        // 肇事作业的上下文（只为日志）
  HANDLE             VidPfProcess;    // 肇事作业的进程句柄（RKG_PROCESS 的 hDxgkProcess），上报时原样填
  // 页错误的读回诊断（docs\video\iommu\shadow-tables\design.md"出错时的读回诊断"）：DPC 拷下本作业的影子目录与 GPU
  //   页表根、写入的 DTE_ADDR 与两组的读回，工作项在 PASSIVE 按物理地址读表、写一行。影子目录由"等复位"保住：复位
  //   工作项清掉作业之前进程销毁会扣住这一份（VidShadHold），因此读它时页还没有还回
  ULONG64            VidPfShadPa;     // 肇事作业的影子页目录物理地址
  ULONG64            VidPfRootPa;     // 肇事作业的 GPU 页表根（提交时取 RKG_VM.RootPa，没有时取观察值）
  ULONG              VidPfDte;        // 本作业写入两组 DTE_ADDR 的值
  ULONG              VidPfDteRd[RKG_VID_MMU_GROUPS];   // 故障时两组 DTE_ADDR 的读回
  ULONG              VidPfGroups;     // 本单元实有的 IOMMU 组数（1 或 2）：只有一组时第二组的读回不参与判定
  volatile LONG      VidPfWalkCount;  // 诊断行的次数（前 16 次写行，之后只计数）
  volatile LONG      VidSwFail;       // 本引擎的作业开始时切换页目录失败、不写启动位的次数（前 16 次写行，之后只计数）
  // 计数（全部用 Interlocked 累加：DPC、工作项与提交三处会并发）
  volatile LONG      VidTimeout;      // 本引擎超时的作业数
  volatile LONG      VidRecover;      // 本引擎开始过的复位次数
  volatile LONG      VidRecoverSoft;  // 本引擎软复位成功的次数
  volatile LONG      VidRecoverHard;  // 本引擎硬复位的次数（含软复位失败后的那一次）
  volatile LONG      VidRecoverFail;  // 本引擎复位失败、单元标为失效的次数
  volatile LONG      VidRstLastFail;  // 1 = 本引擎最近一次复位体没有完成（vidRecoverGated 按复位体的返回值写；整卡复位
                                      //   开始时清 0，RestartFromTimeout 据此决定能否放开"等复位"：复位失败而单元没有
                                      //   标为失效时也不放开）
  volatile LONG      VidRecoverBusy;  // 本引擎已有复位在进行而并进那一次的请求数
  volatile LONG      VidJobAborted;   // 本引擎复位时按失败上报完成的作业数
  volatile LONG      VidAbortLast;    // 本引擎复位时最后一个被中止的作业的栅栏号（ResetEngine 的 LastAbortedFenceId）
  volatile LONG      VidPfReported;   // 本引擎页错误上报的次数
  volatile LONG      VidPfNoJob;      // 本引擎没有正在执行的作业而没有上报的次数
  volatile LONG      VidPfDuringReset;// 本引擎复位期间到达、被忽略的故障数
  volatile LONG      VidPfRange;      // 本引擎故障地址不在影子范围内的次数（本应没有映射）
  volatile LONG      VidPfRangeShown; // 上面那一条是否已经写过一行
  volatile LONG      VidPfFenceRaised;// 本引擎肇事栅栏号低于最后上报值、改报的次数
  volatile LONG      VidPfDropped;    // 本引擎已有的页错误现场还等着上报、又被一次新的故障撞上而丢弃的次数（先到先留：
                                      //   等上报的那一份不被覆写，被丢的一份只计数，第一次写一行 W）。两引擎节点上，
                                      //   等着的那一份可能是推迟上报的（节点的上报次序还没轮到它）
  volatile LONG      VidPfResetShown; // "复位期间的页错误只计数"是否已经写过一行
  volatile LONG      VidRstWorkFail;  // 本引擎复位工作项分配失败的次数（原因行只写第一次）
  volatile LONG      VidSubmitDefer;  // 整卡复位期间登记延迟完成的提交数（原因行只写第一次）
  volatile LONG      VidSubmitHold;   // 本引擎复位期间到达、留队等复位的提交数（原因行只写第一次）
} RKG_VID_JOB_ENG;

// 两引擎节点的上报表（VID-ENG-MCORE，docs\video\engine\multicore\design.md 的 ORDER 一节）：GPU_VIDEO 的
//   McNode[RKG_VID_NODE_COUNT_MAX]，下标是节点序。两引擎节点（节点表的引擎集合有两位）的提交、完成与抢占按它
//   走；单引擎节点不经手，走起点的直接上报路径。作业对象挂在 Order 上（RKG_VID_JOB.OrderLink），登记按提交次序
//   追加，从表头起把连续的、已有结果的作业依次上报并移出，作业从引擎队列移出之后仍挂在这里，直到被上报才释放
//   （释放与上报动作都在 vdec.c）。上下文的绑定与在途数在 Ctx（video_mcore_calc.h 的绑定表，表满时按链表回退）；
//   Ask 是按节点记的抢占请求（两个引擎都没有在执行的作业时应答，判定是 video_calc.h 的 RkgVidPreemptPlan）；
//   Cnt 是节点的四项诊断计数（RkgVidMcCnt*，DecMc*/EncMc* 从这里取）。Ask 与 AskFence 在持有两个引擎的
//   VidJobLock 与 Lock 时写、持 Lock 时读；
//   PreemptFirst 与 PreemptLast 是最近一次应答撤回的栅栏号区间（应答在 Lock 内写入，上报与清队列的判定在 Lock 内
//   读，判定见 video_mcore_calc.h 的 RkgVidMcPreemptFence）
typedef struct _RKG_VID_MC_NODE {
  volatile LONG      Ready;         // 1 = Lock 与 Order 已初始化（发布在初始化之后）
  volatile LONG      Init;          // 1 = 有一个调用者正在初始化（第一个赢家）
  KSPIN_LOCK         Lock;          // 上报表锁：链表、绑定、计数与抢占请求的锁（锁的次序见 GPU_VIDEO.McNode 的说明）
  LIST_ENTRY         Order;         // RKG_VID_JOB.OrderLink，按提交次序；队首是最早未上报的作业
  volatile LONG      Count;         // 表中项数 = 节点未上报的在途作业数（登记加一、上报移出减一）
  RKG_VID_MC_CTX_TBL Ctx;           // 上下文的绑定与在途数（分派的判据；只在 Lock 内改）
  volatile LONG      Ask;           // 1 = 本节点有抢占请求等在"全部引擎空闲"时应答
  volatile LONG      AskFence;      // 等的抢占栅栏号（Ask 为 1 时有效）
  volatile LONG      PreemptFirst;  // 最近一次应答的抢占栅栏号（RKG_VID_MC_PREEMPT_NONE = 还没有应答过）
  volatile LONG      PreemptLast;   // 应答时刻表里栅栏号不小于 PreemptFirst 的最大值（PreemptFirst-1 = 没有）
  RKG_VID_MC_CNT     Cnt;           // 节点计数（NodeInflightMax、PairStart、OrderHeld、OrderHeldMax）
  volatile LONG      DbgShown;      // 已经写过分派诊断行的次数（vid_mcore.c 的 vidMcDispatchLog 与
                                    //   RKG_VID_MC_LOG_FIRST 限次；启动设备时清零，与 Cnt 同一步）
} RKG_VID_MC_NODE;

// 视频上下文的结果环（编码、解码与 IEP2 共用同一链表、自旋锁与分配释放逻辑）：每个挂载结果环的视频上下文一个 16 项
//   环形缓冲，创建上下文时分配（ddi.c 的 RkgCreateVideoContext 调用 RkgVidEncResAttach），随上下文销毁释放
//   （RkgContextDestroy 调用 RkgVidEncResDetach）。环满覆盖、逆序按用户序号查找与定位链判定都是 rk3588gpu_wddm.h 里的结果环公共函数。
//   当同进程在复位期间销毁并重建视频上下文时，新上下文可能复用旧上下文的池地址与 VmSeq，旧上下文未完结的作业若按指针
//   写入会导致 ABA 误写或三个类别串槽。因此，每个结果环实例分配单调递增的非 0 序号 RingSeq 并记录 Kind：查询强制
//   核对 Ctx 与 Kind，写入同时核对 Ctx、Kind、VmSeq 与提交时快照的 RingSeq。
#define RKG_VID_RES_KIND_ENC   0u    // 编码结果环（u.Ent，单元 3、6）
#define RKG_VID_RES_KIND_DEC   1u    // 解码结果环（u.Dec，单元 1、2、4、5）
#define RKG_VID_RES_KIND_IEP2  2u    // IEP2 检测结果环（u.Iep，单元 8）
typedef struct _RKG_VID_ENC_RES_RING {
  LIST_ENTRY             Link;     // EncRes.Rings（EncRes.Lock 保护）
  PVOID                  Ctx;      // 归属的视频上下文（RKG_CONTEXT*）
  ULONG64                VmSeq;    // 归属进程 VM 的单调序号（0 表示未知）
  ULONG64                RingSeq;  // 本结果环实例的全设备单调非 0 序号
  uint32_t               Kind;     // RKG_VID_RES_KIND_*：本环绕哪一类（一个上下文只挂一类）
  uint32_t               Head;     // 下一项写入的位置（0～15）
  uint32_t               Count;    // 已写入的项数（0～16）
  union {
    rkgpu_video_enc_result Ent[RKGPU_VENC_RESULT_RING];   // 编码上下文结果环（单元 3、6）
    rkgpu_video_dec_result Dec[RKGPU_VDEC_RESULT_RING];   // 解码上下文结果环（单元 1、2、4、5）
    rkgpu_video_iep_result Iep[RKGPU_VIEP_RESULT_RING];   // IEP2 检测结果环（单元 8）
  } u;
} RKG_VID_ENC_RES_RING;

typedef struct _RKG_VID_ENC_RES_STORE {
  KSPIN_LOCK      Lock;        // 保护 Rings、NextSeq 与各环游标及表项（DPC 为 DISPATCH_LEVEL、Escape 为 PASSIVE_LEVEL）
  volatile LONG   Init;        // 1 = 有一个调用者正在初始化 Lock 与链表头
  volatile LONG   Ready;       // 1 = Lock 与链表头已初始化并发布
  ULONG64         NextSeq;     // 下一次挂载结果环分配的单调递增序号（EncRes.Lock 保护，跳过 0）
  LIST_ENTRY      Rings;       // 当前打开的视频上下文结果环链表
  volatile LONG   Put;         // 写入环的项数
  volatile LONG   Overwrites;  // 环满覆盖最旧项的次数
  volatile LONG   Drops;       // 作业所属上下文未挂结果环而丢弃的次数（原因日志仅首次写出）
  volatile LONG   DropsShown;  // 上述原因日志是否已写出
  volatile LONG   Attached;    // 已挂载的环数
  volatile LONG   Detached;    // 随上下文销毁摘除释放的环数
} RKG_VID_ENC_RES_STORE;

// 驱动自管的空闲计时器（每组件一个）：开关为 0 或 2 时由 RkgVidRtpmIdleStart 建立一次，此后每次布置与取消复用。到期时间
//   每次都是 RKG_VID_RTPM_IDLE_DUE（100 ms）；到期时 Dpc 在本设备的自旋锁下核"停止中"、置本组件的"要关闭"并排一次
//   工作项，不取 CtlLock、不碰硬件。KDPC 的上下文只有一个指针，因此本结构同时带着设备与组件序，Dpc 由它取回两者。
//   Inited 为 1 之前不得对 Timer 调用 KeSetTimer 或 KeCancelTimer（对象还没有初始化）。
typedef struct _RKG_VID_RTPM_TIMER {
  struct _GPU_DEVICE *Dev;      // 所属设备（Dpc 的 Context 是本结构的地址）
  ULONG               Comp;     // 组件序（1 ～ RKG_VID_RTPM_COMP_MAX-1；组件 0 只有 F0，没有计时器）
  volatile LONG       Inited;   // 1 = Timer 与 Dpc 已初始化（第一次启动设备时一次，回到 D0 复用）
  KTIMER              Timer;    // 本组件的一次性空闲计时器
  KDPC                Dpc;      // 到期：核"停止中"、置"要关闭"、排工作项
} RKG_VID_RTPM_TIMER;

// 诊断出参的取数（VIDEO_STATE 第 7 版）：RkgVidRtpmStateFill 在运行时电源的自旋锁下填视频各段，段 0 在开关
//   GpuRtpm 不为 0 时随后不取锁改填整个 GPU 运行时电源的读数；video_hw.c 的 RkgVidDiagFill（0xE08 的取数，由 escape.c 的
//   RkgEscVideoState 转交）按它填出参。段序等于组件序，段数与 RKG_VID_RTPM_COMP_MAX（= 出参的
//   RKGPU_VIDEO_STATE_RTPM_COMPS）相同；没有的组件整段为 0。
typedef struct _RKG_VID_RTPM_SEG {
  uint32_t Node;         // 节点序
  uint32_t FState;       // 当前 F 状态（RKG_VID_RTPM_F0 / _F1）
  uint32_t ToF1;         // 成功切到 F1 的次数
  uint32_t ToF0;         // 成功切回 F0 的次数
  uint32_t Refused;      // 切换被拒或跳过的次数
  uint32_t ArrivedInF1;  // 节点处于 F1 时到达的提交数
  uint32_t Fail;         // 下电或上电失败的单元数
  uint32_t LastDownUs;   // 最近一次节点下电的耗时（µs）
  uint32_t LastUpUs;     // 最近一次节点上电的耗时（µs）
  uint32_t MaxUpUs;      // 历次节点上电的最大耗时（µs）
} RKG_VID_RTPM_SEG;

typedef struct _RKG_VID_RTPM_SNAP {
  uint32_t          Mode;     // 开关取值（RKG_VID_RTPM_MODE_*）
  uint32_t          Comps;    // 建出的组件数（含组件 0）
  uint32_t          PmState;  // 控制请求记下的电源管理状态：0 未收到、1 准备启动、2 已启动、3 已停止
  uint32_t          IdleMs;   // 开关为 0 或 2 时的空闲时长（RKG_VID_RTPM_IDLE_MS），为 1 时 0
  RKG_VID_RTPM_SEG  Seg[RKG_VID_RTPM_COMP_MAX];   // 组件 k 的一段
} RKG_VID_RTPM_SNAP;

RKGPU_W_STATIC_ASSERT(RKG_VID_RTPM_COMP_MAX == RKGPU_VIDEO_STATE_RTPM_COMPS,
                      "the diagnostic segments and the component table share one capacity");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_VID_RTPM_SEG) == sizeof(rkgpu_video_state_rtpm_seg),
                      "the diagnostic snapshot segment matches the escape output segment");

// 核 n 的寄存器组在 VEPU121 窗口内的偏移：窗口 0xFDBA0000 起，四个核各 0x4000 字节（核 3 的寄存器组到
//   0xFDBAC000；核 3 的 IOMMU 与清缓存寄存器在 0xFDBAC800 与 0xFDBACC10）。窗口末端到 IEP 的 0xFDBB0000
#define RKG_VID_JPEGE_CORE_STRIDE 0x00004000u

typedef struct _GPU_VIDEO {
  volatile UCHAR    *Vdec0;      // vdec0 窗口的映射（MmMapIoSpaceEx，NOCACHE）；NULL = 没有窗口或映射失败
  PHYSICAL_ADDRESS   Vdec0Phys;  // 资源表给的 vdec0 基址（HaveWindow 为 1 时有效）
  ULONG              Vdec0Len;   // 资源表给的长度（不小于 0x800）
  BOOLEAN            HaveWindow; // 1 = 资源表认出 vdec0 且映射成功；模式 1 与 2 的探测按 STATUS_DEVICE_NOT_READY 拒绝
  volatile UCHAR    *Vdec1;      // vdec1 窗口（0xFDC48000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败。只建映射、不访问（vdec1 的电源域可能断电）
  PHYSICAL_ADDRESS   Vdec1Phys;  // 资源表给的 vdec1 基址（HaveVdec1 为 1 时有效）
  ULONG              Vdec1Len;   // 资源表给的长度（不小于 0x800）
  BOOLEAN            HaveVdec1;  // 1 = 资源表认出 vdec1 窗口且映射成功
  volatile UCHAR    *Vdpu121;    // VDPU121 窗口（0xFDB50000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败。只建映射、不访问（PD_VDPU 可能断电）
  PHYSICAL_ADDRESS   Vdpu121Phys;// 资源表给的 VDPU121 基址（HaveVdpu121 为 1 时有效）
  ULONG              Vdpu121Len; // 资源表给的长度（不小于 0x1000）
  BOOLEAN            HaveVdpu121;// 1 = 资源表认出 VDPU121 窗口且映射成功
  volatile UCHAR    *Jpegd;      // rkjpegd 窗口（0xFDB90000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败。只建映射、不访问（PD_VDPU 可能断电）
  PHYSICAL_ADDRESS   JpegdPhys;  // 资源表给的 rkjpegd 基址（HaveJpegd 为 1 时有效）
  ULONG              JpegdLen;   // 资源表给的长度（不小于 0x500）
  BOOLEAN            HaveJpegd;  // 1 = 资源表认出 rkjpegd 窗口且映射成功
  volatile UCHAR    *Jpege;      // VEPU121 窗口（0xFDBA0000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败。四个核共用一块，只建映射、不访问（PD_VDPU 可能断电）
  PHYSICAL_ADDRESS   JpegePhys;  // 资源表给的 VEPU121 基址（HaveJpege 为 1 时有效）
  ULONG              JpegeLen;   // 资源表给的长度（不小于 0x10000）
  BOOLEAN            HaveJpege;  // 1 = 资源表认出 VEPU121 窗口且映射成功
  volatile UCHAR    *Rga30;      // RGA3 核 0 窗口（0xFDB60000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败。块内 +0xF00 起 0x100 是这一核的 IOMMU；
                                 //   只建映射、不访问（PD_RGA30 可能断电）
  PHYSICAL_ADDRESS   Rga30Phys;  // 资源表给的 RGA3 核 0 基址（HaveRga30 为 1 时有效）
  ULONG              Rga30Len;   // 资源表给的长度（不小于 0x1000）
  BOOLEAN            HaveRga30;  // 1 = 资源表认出 RGA3 核 0 窗口且映射成功
  volatile UCHAR    *Rga31;      // RGA3 核 1 窗口（0xFDB70000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败。块内 +0xF00 起 0x100 是这一核的 IOMMU；
                                 //   只建映射、不访问（PD_RGA31 可能断电）
  PHYSICAL_ADDRESS   Rga31Phys;  // 资源表给的 RGA3 核 1 基址（HaveRga31 为 1 时有效）
  ULONG              Rga31Len;   // 资源表给的长度（不小于 0x1000）
  BOOLEAN            HaveRga31;  // 1 = 资源表认出 RGA3 核 1 窗口且映射成功
  volatile UCHAR    *Iep2;       // IEP2 窗口（0xFDBB0000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败。块内 +0x800 起 0x100 是它的 IOMMU；
                                 //   只建映射、不访问（PD_VDPU 可能断电）
  PHYSICAL_ADDRESS   Iep2Phys;   // 资源表给的 IEP2 基址（HaveIep2 为 1 时有效）
  ULONG              Iep2Len;    // 资源表给的长度（不小于 0x1000）
  BOOLEAN            HaveIep2;   // 1 = 资源表认出 IEP2 窗口且映射成功
  // VideoJpege（共用开关）与 VideoJpegeCores（四位掩码）最近一次换算的结果与原因行的去重。启动设备与 D0 在
  //   RkgVidSwitchesRead 里统一读一次并按每核填进 Unit[JPEGE0..3].Enable；探测入口按需重读
  //   （RkgVidJpegeCoresRead，video_jpege_hw.c）：换算纯函数是 video_calc.h 的 RkgVidJpegeCoresPlan / RkgVidCoreEnable
  ULONG              JpegeEnable;     // 共用开关 Parameters\VideoJpege 的换算值（0 或 1）
  uint32_t           JpegeCores;      // 换算后的掩码；0 = 不选任何核（共用开关为 0 时也为 0）
  ULONG              JpegeCoresShown; // 已写过的 W 原因位（RKG_VID_JPEGE_CORES_W_*）
  ULONG              JpegeCoresValue; // 上一次写行时的原值（取值变化时重写一行）
  // VideoRga（共用开关）与 VideoRgaCores（两位掩码）最近一次换算的结果与原因行的去重。启动设备与 D0 在
  //   RkgVidSwitchesRead 里统一读一次并按每核填进 Unit[RGA3_0..1].Enable；探测入口按需重读
  //   （RkgVidRgaCoresRead，video_rga3_hw.c）：换算纯函数是 video_calc.h 的 RkgVidRgaCoresPlan / RkgVidCoreEnable
  ULONG              RgaEnable;       // 共用开关 Parameters\VideoRga 的换算值（0 或 1）
  uint32_t           RgaCores;        // 换算后的掩码；1 = 核 0、2 = 核 1、3 = 两个核（共用开关为 0 时为 0）
  ULONG              RgaCoresShown;   // 已写过的 W 原因位（RKG_VID_RGA_CORES_W_*）
  ULONG              RgaCoresValue;   // 上一次写行时的原值（取值变化时重写一行）
  volatile UCHAR    *Av1;        // AV1 解码器窗口（0xFDC70000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败
  PHYSICAL_ADDRESS   Av1Phys;    // 资源表给的 AV1 解码器基址（HaveAv1 为 1 时有效）
  ULONG              Av1Len;     // 资源表给的长度（不小于 0x800）
  BOOLEAN            HaveAv1;    // 1 = 资源表认出 AV1 解码器窗口且映射成功
  volatile UCHAR    *Av1Mmu;     // AV1 的 VSI IOMMU 窗口（0xFDCA0000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败
  PHYSICAL_ADDRESS   Av1MmuPhys; // 资源表给的 VSI IOMMU 基址（HaveAv1Mmu 为 1 时有效）
  ULONG              Av1MmuLen;  // 资源表给的长度（不小于 0x600）
  BOOLEAN            HaveAv1Mmu; // 1 = 资源表认出 VSI IOMMU 窗口且映射成功
  // 编码核 0/1（VEPU580）与各自 IOMMU 组窗口的映射：与 vdec0、AV1 同一做法，只建映射、不访问寄存器
  volatile UCHAR    *Venc0;      // 编码核 0 窗口（0xFDBD0000）的映射（MmMapIoSpaceEx，NOCACHE）；
                                 //   NULL = 没有窗口或映射失败
  PHYSICAL_ADDRESS   Venc0Phys;  // 资源表给的编码核 0 基址（HaveVenc0 为 1 时有效）
  ULONG              Venc0Len;   // 资源表给的长度（不小于 0x6000）
  BOOLEAN            HaveVenc0;  // 1 = 资源表认出编码核 0 窗口且映射成功
  volatile UCHAR    *Venc0Mmu;   // 编码核 0 的 IOMMU 组窗口（0xFDBDF000）的映射；
                                 //   NULL = 没有窗口或映射失败
  PHYSICAL_ADDRESS   Venc0MmuPhys; // 资源表给的 IOMMU 组基址（HaveVenc0Mmu 为 1 时有效）
  ULONG              Venc0MmuLen;  // 资源表给的长度（不小于 0x80，组 0 与组 1 在 +0x00 与 +0x40）
  BOOLEAN            HaveVenc0Mmu; // 1 = 资源表认出编码核 0 的 IOMMU 组窗口且映射成功
  volatile UCHAR    *Venc1;      // 编码核 1 窗口（0xFDBE0000）的映射；NULL = 没有窗口或映射失败
  PHYSICAL_ADDRESS   Venc1Phys;  // 资源表给的编码核 1 基址（HaveVenc1 为 1 时有效）
  ULONG              Venc1Len;   // 资源表给的长度（不小于 0x6000）
  BOOLEAN            HaveVenc1;  // 1 = 资源表认出编码核 1 窗口且映射成功
  volatile UCHAR    *Venc1Mmu;   // 编码核 1 的 IOMMU 组窗口（0xFDBEF000）的映射；
                                 //   NULL = 没有窗口或映射失败
  PHYSICAL_ADDRESS   Venc1MmuPhys; // 资源表给的 IOMMU 组基址（HaveVenc1Mmu 为 1 时有效）
  ULONG              Venc1MmuLen;  // 资源表给的长度（不小于 0x80）
  BOOLEAN            HaveVenc1Mmu; // 1 = 资源表认出编码核 1 的 IOMMU 组窗口且映射成功
  PVOID              MmuDirCpu;  // 设备级空页目录的 CPU 地址（gem.c 的表页缓存：写合并映射，4 KiB，已清零）；
                                 //   NULL = 尚未分配，第一次打开分页时分配
  ULONG64            MmuDirPa;   // 它的物理地址；写进 DTE_ADDR 之前按第 2 版编码（RkgVidMmuEnt）
  ULONG              MmuDirRefused; // 空页目录分配失败的次数：原因行只在第一次写，之后只计数
  // 十四个视频单元的开关、电源链状态、"在运行"标志与原因段（下标 RKG_VID_UNIT_*，字段见 RKG_VID_UNIT_ST）。每个单元的
  //   状态互不连坐：一个单元失效不影响别的单元的下一次上电判定
  RKG_VID_UNIT_ST    Unit[RKG_VID_UNIT_COUNT];
  // 每个单元的上电结论与电源状态（下标同上；字段见 RKG_VID_UNIT_READY）。按需上电之后一个单元在用到之前不上电，因此
  //   "报给系统的节点"与"已上电"是两件事：节点表按单元的开关与失效状态建（qai.c 的 RkgVidNodesSet），这一组记录回答
  //   "这个单元现在上电了没有、上电用了几毫秒、没有上电时停在哪一步"。结论行同时写进日志（video_hw.c 的
  //   RkgVidUnitReadyLog），由只读 Escape 0xE11 随时读回（gpudiag video units）。
  RKG_VID_UNIT_READY Ready[RKG_VID_UNIT_COUNT];
  // VDPU 公共段（PD_VDPU 加两个根时钟，vdec0、vdec1、AV1 的共同父域）的引用计数：按单元号的位掩码
  //   （RKG_VID_VDPU_REF(Unit)）。掩码由 0 变非 0 时执行公共段的上电表，变 0 时执行下电表；vdec0 的链在掩码为 0 时
  //   直接走原表并置位（写序与起点逐笔相同），下电清位。只在持 CtlLock 的 PASSIVE 路径上改（与上电链同一约束）
  ULONG              VdpuRefs;
  ULONG              VdpuNoMapRefused; // 公共段的取与放遇到 PMU 或 CRU 没有映射的拒绝次数：原因行只在第一次写，之后计数
  ULONG              VdpuChkRefused;   // "能否为公共段上电"判定拒绝（RkgVidVdpuGet 在掩码为 0 时判定）的累计次数：
                                       //   同一原因只在第一次写行，原因变化时重写一行
  RKG_VID_CHK        VdpuChkLast;      // 上一次写判定拒绝行时记录的原因；RkgVidChkLogAgain 拿它与本次比较
  // 低速段（GATE_CON(44) bit1、5，aclk_vdpu_low_root 与 aclk_vdpu_low_pre）的引用计数：与公共段同一形状，按单元号的
  //   位掩码（RKG_VID_VDPU_LOW_BIT(Unit)）。掩码由 0 变非 0 时执行低速段的上电表，变 0 时执行下电表；只在持 CtlLock
  //   的 PASSIVE 路径上改（接口 RkgVidVdpuLowGet / RkgVidVdpuLowPut，video_hw.c）
  ULONG              VdpuLows;
  ULONG              VdpuLowNoMapRefused; // 低速段的取与放遇到 PMU 或 CRU 没有映射的拒绝次数：原因行只在第一次写
  // 按需探测的拒绝次数（下标 RKG_VID_PROBE_REF_*，video_hw.c 的 RkgVidProbeRefuseLog）：每个原因只在第一次写行，之后只
  //   计数。入参的拒绝在 CtlLock 之外发生，计数用 Interlocked 累加
  volatile LONG      ProbeRefused[RKG_VID_PROBE_REF_TOTAL];
  // AV1 的上电链（docs\video\platform\power-clock\design.md 的 VID-PLAT-PWR-EN 的 AV1 部分，video_av1_hw.c）独有的
  //   字段。空 VSI 目录的两张表页（PTA 页与目录）走 gem.c 的 4 GiB 以下取页入口，设备级各一张，拆除设备时随空页目录
  //   一起释放
  BOOLEAN            Av1On;         // 1 = AV1 的上电链已完成、VSI 分页仍打开：下电链据此先关 AV1。重复的 D0 由 vdec0
                                    //   的"已在运行"挡住，本字段只管电源状态；ISR 的门控用"AV1 在运行"标志
                                    //   （Unit[RKG_VID_UNIT_AV1].Running，经同步例程改），不用它
  ULONG              Av1DirRefused; // AV1 空 VSI 目录的表页分配失败的次数：原因行只在第一次写，之后只计数
  PVOID              Av1PtaCpu;     // 设备级空 VSI 目录的 PTA 页（4 GiB 以下，写合并映射）：PTA[0] 指向下面的目录；
                                    //   NULL = 还没分配，第一次打开分页时分配；0x38C 收它的物理地址
  ULONG64            Av1PtaPa;      // PTA 页的物理地址（4 GiB 以下，分配器的上限保证）
  PVOID              Av1DirCpu;     // 1024 项全部无效的目录页（4 GiB 以下，写合并映射）
  ULONG64            Av1DirPa;      // 目录页的物理地址（PTA[0] 的编码值由它算出）
  ULONG              Av1RstCount;   // AV1 复位完成（复位表、swreg0 核对与 VSI 分页的重新打开都成功）的次数，
                                    //   含探测模式 2 的复位
  // 编码核 0 的上电链（docs\video\platform\power-clock\design.md 的 VID-PLAT-PWR-EN 的编码一节，video_venc_hw.c）独有
  //   的字段
  ULONG              EncRstRefused[RKG_VID_ENC_RST_REF_COUNT];  // 复位入口按原因的拒绝次数（下标是
                                    //   video_venc_hw.c 的 VID_VENC_RST_REF_*：窗口没有映射齐、编码已失效）；每个原因
                                    //   只在第一次写行，之后只计数
  ULONG              EncSkipCount[RKG_VID_VENC_SKIP_COUNT];  // 四项前置条件各自让上电链不执行的次数（下标是
                                    //   RKG_VID_VENC_SKIP_*，0 项不用）
  ULONG              EncSkipShown[RKG_VID_VENC_SKIP_COUNT];  // 该项是否已写过一行（1 = 写过）
  BOOLEAN            EncOn;         // 1 = 编码核 0 的上电链已完成、两组分页仍打开：下电链据此先关编码。ISR 的门控
                                    //   用"编码在运行"标志（Unit[RKG_VID_UNIT_VENC0].Running），不用它
  // 编码核 1 的上电链（同一份文档的"编码核 1 的上电链"，video_venc_hw.c 的 RkgVidVenc1LifeUp）：核 1 在编码核 0 的
  //   链完成之后上电、在核 0 之前下电。核 1 有自己的电源单元（RKG_VID_UNIT_VENC1）、在运行标志与失效标志；它的
  //   上电链前置条件比核 0 多一项"核 0 已上电"
  BOOLEAN            Enc1On;        // 1 = 编码核 1 的上电链已完成、两组分页仍打开：下电链据此先关核 1。核 1 的 ISR
                                    //   的门控用"编码核 1 在运行"标志（Unit[RKG_VID_UNIT_VENC1].Running），不用它
  ULONG              Enc1SkipCount[RKG_VID_VENC1_SKIP_COUNT];  // 四项前置条件各自让核 1 的上电链不执行的次数
  ULONG              Enc1SkipShown[RKG_VID_VENC1_SKIP_COUNT];  // 该项是否已写过一行（1 = 写过）
  ULONG              Enc1RstRefused[RKG_VID_ENC_RST_REF_COUNT]; // 核 1 的复位入口按原因的拒绝次数（原因同 EncRstRefused）
  ULONG              Dec1IrqRefused; // vdec1 的上电链因资源表的视频中断少于 RKG_VID_IRQ_RES_VDEC1 路（没有 vdec1 的一对）而不执行
                                    //   的次数：原因行只在第一次写，之后只计数（video_vdec1_hw.c 的 RkgVidVdec1LifeUp）
  ULONG              V121IrqRefused; // VDPU121 的上电链因资源表的视频中断少于 RKG_VID_IRQ_RES_VDPU121 路（没有它的一对）而
                                     //   不执行的次数：原因行只在第一次写，之后只计数（video_v121_hw.c 的 RkgVidV121LifeUp）
  ULONG              JpgdIrqRefused; // rkjpegd 的上电链因资源表的视频中断少于 RKG_VID_IRQ_RES_JPEGD 路（没有它的一对）而
                                     //   不执行的次数：原因行只在第一次写，之后只计数（video_jpgd_hw.c 的 RkgVidJpgdLifeUp）
  ULONG              RgaIrqRefused; // RGA3 两核的上电链因资源表的视频中断少于 RKG_VID_IRQ_RES_RGA3 路（没有两核各一路）
                                    //   而不执行的次数：两个核共用一条前置条件，原因行只在第一次写，之后只计数
                                    //   （video_rga3_hw.c 的 RkgVidRga3LifeUp）
  ULONG              Iep2IrqRefused; // IEP2 的上电链因资源表的视频中断少于 RKG_VID_IRQ_RES_IEP2 路（没有它的那一路）而
                                    //   不执行的次数：原因行只在第一次写，之后只计数（video_iep2_hw.c 的 RkgVidIep2ChainUp）
  ULONG              IrqResCount;   // 资源表登记到的视频中断路数（0～RKG_VID_IRQ_COUNT）：0 = 表里没有视频中断，
                                    //   RKG_VID_IRQ_COUNT_VDEC0 = 只有 vdec0 的一对（旧表），
                                    //   RKG_VID_IRQ_COUNT_AV1 = vdec0 与 AV1 的四路（并入编码之前的表），
                                    //   RKG_VID_IRQ_RES_VDEC1 = 十二路（十路再加 vdec1 的一对），
                                    //   RKG_VID_IRQ_RES_JPEGD = 十六路（再加 VDPU121 与 rkjpegd 各一对），
                                    //   RKG_VID_IRQ_RES_IEP2 = 二十七路齐全（= RKG_VID_IRQ_RES_RGA3 的二十六路，之后再加 IEP2 一路，这一路同时是单元与它的 IOMMU 的中断）；
                                    //   每次解析资源表时重新置 0
  ULONG              IrqGsiv[RKG_VID_IRQ_COUNT];   // 登记的 GSIV：vdec0 127、vdec0 的 IOMMU 128、AV1 140、AV1 的
                                    //   IOMMU 141、编码核 0 133、它的 IOMMU 组 131/132、编码核 1 136、它的
                                    //   IOMMU 组 134/135、vdec1 129、vdec1 的 IOMMU 130、VDPU121 151、它的
                                    //   IOMMU 150、rkjpegd 161、它的 IOMMU 162、VEPU121 核 0～3 的 154/156/158/160
                                    //   与各自 IOMMU 的 153/155/157/159、RGA3 核 0/1 的 146/147、IEP2 的 149（取表里的常量；
                                    //   只登记前面几路时后面保持 0）
  ULONG              IrqLevel[RKG_VID_IRQ_COUNT];  // 触发方式：1 = 电平（Level）、0 = 边沿（描述符带 LATCHED）
  ULONG              IrqVector[RKG_VID_IRQ_COUNT]; // 描述符给的翻译后向量，与 GSIV 分开记，写日志时一并给出
  // 中断分派（VID-PLAT-IRQ）：待处理位与各计数。ISR 只用 Interlocked 操作并位与计数，DPC 取走位之后解码；
  //   同一原因只写第一次，之后只加计数（IrqVdec0Shown、IrqMmuShown 记这一项是否已写过行）
  volatile LONG      IrqPendVdec0;                 // vdec0 的 0x380 读数，待 DPC 解码
  volatile LONG      IrqPendMmu[RKG_VID_MMU_GROUPS];// 两组的 INT_STATUS 读数，待 DPC 解码
  ULONG              IrqIova[RKG_VID_MMU_GROUPS];   // 每组的 PAGE_FAULT_ADDR 最近读数（ISR 在并位之前记下）
  ULONG              IrqStatus[RKG_VID_MMU_GROUPS]; // 每组的 STATUS 最近读数（同上）
  ULONG              IrqIsrCount;   // ISR 认领视频中断的次数
  ULONG              IrqDpcCount;   // DPC 处理过视频待处理位的次数
  ULONG              IrqVdec0Count[RKG_VID_VDEC0_ST_COUNT];   // 0x380 的 bit2～bit9 各自的次数，顺序同 RKG_VID_VDEC0_ST_FIRST
  ULONG              IrqVdec0Shown[RKG_VID_VDEC0_ST_COUNT];   // 该位是否已写过一行（1 = 写过）
  ULONG              IrqMmuCount[RKG_VID_MMU_GROUPS][RKG_VID_IRQ_KIND_COUNT];  // 两组的页错误读、页错误写、总线读错误次数
  ULONG              IrqMmuShown[RKG_VID_MMU_GROUPS][RKG_VID_IRQ_KIND_COUNT];  // 该组该原因是否已写过一行
  // AV1 的两路中断（VID-PLAT-IRQ，video_av1_hw.c）：结构与 vdec0 的两路同一套。ISR 只用 Interlocked 操作并位与
  //   计数，DPC 取走位之后按 video_av1_calc.h 的解码表逐项解码；同一原因只写第一次，之后只加计数
  volatile LONG      IrqPendAv1;      // AV1 的 swreg1 读数，待 DPC 解码（认领位：bit8 或 bit12～bit18）
  volatile LONG      IrqPendAv1Mmu;   // AV1 的 VSI 0x384 读数，待 DPC 解码（低 3 位是中断状态）
  ULONG              IrqAv1Iova;      // VSI 0x380 的最近读数（ISR 在并位之前记下，对照 vdec0 的 IrqIova）
  ULONG              IrqAv1IsrCount;  // ISR 认领 AV1 两路中断的次数
  ULONG              IrqAv1DpcCount;  // DPC 处理过 AV1 待处理位的次数
  ULONG              IrqAv1Count[RKG_VID_AV1_ST_COUNT];      // swreg1 的 bit8 与 bit12～bit18 各自的次数，顺序同
                                                            //   video_av1_calc.h 的 RkgVidAv1StBitNo
  ULONG              IrqAv1Shown[RKG_VID_AV1_ST_COUNT];      // 该项是否已写过一行（1 = 写过）
  ULONG              IrqAv1MmuCount[RKG_VID_AV1_MMU_KINDS];  // VSI 0x384 的三个状态位各自的次数（含义没有资料，按位记）
  ULONG              IrqAv1MmuShown[RKG_VID_AV1_MMU_KINDS];  // 该位是否已写过一行
  // 编码核 0 的三路中断（VID-PLAT-IRQ，video_venc_hw.c）：结构与 vdec0 的两路同一套（编码核的 0x02C 与两组的
  //   INT_STATUS）。ISR 只用 Interlocked 操作并位与计数，DPC 取走位之后按 video_venc_calc.h 的解码表逐项解码；
  //   同一原因只写第一次，之后只加计数。核 1 的三路没有分支，不进这里
  volatile LONG      IrqPendVenc;                  // 编码核 0 的 0x02C 读数，待 DPC 解码（非 0 即认领）
  volatile LONG      IrqPendVencMmu[RKG_VID_MMU_GROUPS];// 编码核两组 IOMMU 的 INT_STATUS 读数，待 DPC 解码
  ULONG              IrqVencIova[RKG_VID_MMU_GROUPS];   // 每组的 PAGE_FAULT_ADDR 最近读数（ISR 在并位之前记下）
  ULONG              IrqVencStatus[RKG_VID_MMU_GROUPS]; // 每组的 STATUS 最近读数（同上）
  ULONG              IrqVencIsrCount;  // ISR 认领编码中断的次数
  ULONG              IrqVencDpcCount;  // DPC 处理过编码待处理位的次数
  ULONG              IrqVencCount[RKG_VID_VENC_ST_COUNT];   // 0x02C 的 bit0～bit9 各自的次数，顺序同
                                                            //   video_venc_calc.h 的 RkgVidVencStBitNo
  ULONG              IrqVencShown[RKG_VID_VENC_ST_COUNT];   // 该项是否已写过一行（1 = 写过）
  ULONG              IrqVencMmuCount[RKG_VID_MMU_GROUPS][RKG_VID_IRQ_KIND_COUNT];  // 两组的页错误读、页错误写、
                                                            //   总线读错误次数（kind 的下标与 vdec0 相同）
  ULONG              IrqVencMmuShown[RKG_VID_MMU_GROUPS][RKG_VID_IRQ_KIND_COUNT];  // 该组该原因是否已写过一行
  // vdec1 的两路中断（VID-PLAT-IRQ，video_vdec1_hw.c）：与 vdec0 的两路同一套（同一 IP：0x480 与两组 INT_STATUS，
  //   窗口内偏移与 vdec0 相同）。ISR 只用 Interlocked 操作并位与计数，DPC 取走位之后按 vdec0 的同一张解码表
  //   （RkgVidVdec0StBits，位义相同）逐项解码；同一原因只写第一次，之后只加计数。取走与计数在 vdec.c 的
  //   RkgVidJobDpc 里（待处理位唯一的取走者：取走、交引擎 3 的判定并计数）
  volatile LONG      IrqPendVdec1;                 // vdec1 的 0x480 读数，待 DPC 解码
  volatile LONG      IrqPendVdec1Mmu[RKG_VID_MMU_GROUPS];// 两组的 INT_STATUS 读数，待 DPC 解码
  ULONG              IrqVdec1Iova[RKG_VID_MMU_GROUPS];   // 每组的 PAGE_FAULT_ADDR 最近读数（ISR 在并位之前记下）
  ULONG              IrqVdec1Status[RKG_VID_MMU_GROUPS]; // 每组的 STATUS 最近读数（同上）
  ULONG              IrqVdec1IsrCount;  // ISR 认领 vdec1 两路中断的次数
  ULONG              IrqVdec1DpcCount;  // DPC 处理过 vdec1 待处理位的次数
  ULONG              IrqVdec1Count[RKG_VID_VDEC0_ST_COUNT];   // 0x480 的 bit2～bit9 各自的次数（位义与 vdec0 相同）
  ULONG              IrqVdec1Shown[RKG_VID_VDEC0_ST_COUNT];   // 该位是否已写过一行（1 = 写过）
  ULONG              IrqVdec1MmuCount[RKG_VID_MMU_GROUPS][RKG_VID_IRQ_KIND_COUNT];  // 两组的页错误读、页错误写、
                                                            //   总线读错误次数（kind 的下标与 vdec0 相同）
  ULONG              IrqVdec1MmuShown[RKG_VID_MMU_GROUPS][RKG_VID_IRQ_KIND_COUNT];  // 该组该原因是否已写过一行
  // VDPU121 的两路中断（VID-PLAT-IRQ，video_v121_hw.c）：解码核的 0x4DC 与它的一组 INT_STATUS。位义与厂商的
  //   VDPU2 相同（bit0 原状态、bit4 完成、bit5 总线错、bit6 缓冲空、bit8 ASO 错、bit9 片、bit12 码流错、bit13 超时）。
  //   VDPU121 还没有接入引擎，DPC 只计数并按原因写第一次的行；接入引擎之后由引擎的完成判定取走这一份位
  volatile LONG      IrqPendV121;                  // VDPU121 的 0x4DC 读数，待 DPC 解码
  volatile LONG      IrqPendV121Mmu;               // 它的一组 INT_STATUS 读数，待 DPC 解码
  ULONG              IrqV121Iova;                  // 该组的 PAGE_FAULT_ADDR 最近读数（ISR 在并位之前记下）
  ULONG              IrqV121Status;                // 该组的 STATUS 最近读数（同上）
  ULONG              IrqV121IsrCount;              // ISR 认领 VDPU121 两路中断的次数
  ULONG              IrqV121DpcCount;              // DPC 处理过 VDPU121 待处理位的次数
  ULONG              IrqV121Count[RKG_VID_V121_ST_COUNT];   // 0x4DC 的八项各自的次数，顺序同 video_v121_hw.c 的表
  ULONG              IrqV121Shown[RKG_VID_V121_ST_COUNT];   // 该项是否已写过一行（1 = 写过）
  ULONG              IrqV121MmuCount[RKG_VID_IRQ_KIND_COUNT];  // 该组的页错误读、页错误写、总线读错误次数
  ULONG              IrqV121MmuShown[RKG_VID_IRQ_KIND_COUNT];  // 该组该原因是否已写过一行
  // rkjpegd 的两路中断（VID-PLAT-IRQ，video_jpgd_hw.c）：0x004 与它的一组 INT_STATUS。认领位是 0x004 的 bit6
  //   （厂商的 JPGDEC_IRQ_RAW）；0x004 的其余位含启动、软复位使能与软复位完成，由作业判定使用。待处理位由 vdec.c 的
  //   RkgVidJobDpc 末尾（vidJpgdJobDpc）取走、交引擎 6 的完成判定并交接计数，video_jpgd_hw.c 的 RkgVidJpgdDpc 只计交接
  //   过来的那一份
  volatile LONG      IrqPendJpgd;                  // 0x004 的读数，待 DPC 取走并判定
  volatile LONG      IrqPendJpgdMmu;               // 它的一组 INT_STATUS 读数，待 DPC 解码
  ULONG              IrqJpgdIova;                  // 该组的 PAGE_FAULT_ADDR 最近读数（ISR 在并位之前记下）
  ULONG              IrqJpgdStatus;                // 该组的 STATUS 最近读数（同上）
  ULONG              IrqJpgdIsrCount;              // ISR 认领 rkjpegd 两路中断的次数
  ULONG              IrqJpgdDpcCount;              // DPC 处理过 rkjpegd 待处理位的次数
  ULONG              IrqJpgdStCount;               // 0x004 的待处理字到达的次数（交接给引擎 6 之后计数）
  ULONG              IrqJpgdStShown;               // 上面那一行是否已写过（1 = 写过）
  ULONG              IrqJpgdMmuCount[RKG_VID_IRQ_KIND_COUNT];  // 该组的页错误读、页错误写、总线读错误次数
  ULONG              IrqJpgdMmuShown[RKG_VID_IRQ_KIND_COUNT];  // 该组该原因是否已写过一行
  // VEPU121 四核的八路中断（VID-PLAT-IRQ，video_jpege_hw.c）：每核一个 0x1B4 与它自己的一组 INT_STATUS。
  //   核 n 的寄存器组与 IOMMU 只在该核"在运行"为真（ISR）时读写。位义与厂商的 VEPU2 相同（bit0 原状态、bit1
  //   屏蔽、bit2 片、bit4 完成、bit5 缓冲空、bit6 超时、bit8 中断屏蔽、bit9 清除、bit10 超时使能、bit12 时钟门控、
  //   bit16 片使能），本包没有引擎：DPC 只计数并按原因写第一次的行，接入引擎之后由完成判定取走同一份位
  volatile LONG      IrqPendJpege[RKG_VID_JPEGE_CORES];          // 每核 0x1B4 的读数，待 DPC 取走并计数
  volatile LONG      IrqPendJpegeMmu[RKG_VID_JPEGE_CORES];       // 每核一组 INT_STATUS 的读数，待 DPC 解码
  ULONG              IrqJpegeIova[RKG_VID_JPEGE_CORES];           // 每组的 PAGE_FAULT_ADDR 最近读数（ISR 在并位之前记下）
  ULONG              IrqJpegeStatus[RKG_VID_JPEGE_CORES];         // 每组的 STATUS 最近读数（同上）
  ULONG              IrqJpegeIsrCount;                            // ISR 认领这八路中断的次数
  ULONG              IrqJpegeDpcCount;                            // DPC 处理过四核待处理位的次数
  ULONG              IrqJpegeStCount[RKG_VID_JPEGE_CORES];        // 每核 0x1B4 的待处理字到达的次数
  ULONG              IrqJpegeStShown[RKG_VID_JPEGE_CORES];        // 该核的那一行是否已写过（1 = 写过）
  ULONG              IrqJpegeMmuCount[RKG_VID_JPEGE_CORES][RKG_VID_IRQ_KIND_COUNT];  // 每组的页错误读、页错误写、
                                                                                     //   总线读错误次数
  ULONG              IrqJpegeMmuShown[RKG_VID_JPEGE_CORES][RKG_VID_IRQ_KIND_COUNT];  // 该核该原因是否已写过一行
  // RGA3 两核的两路中断（VID-PLAT-IRQ，video_rga3_hw.c）：每核一路（索引 24、25），这一路同时是该核与它的 IOMMU 的
  //   中断。核 n 的寄存器组与 IOMMU 只在该核"在运行"为真时读（ISR）。ISR 存下读数并计数，待处理位由 RkgVidJobDpc 末尾
  //   （vidRga3JobDpc）取走、交给两核引擎的作业判定；IOMMU 一组的故障地址与状态在并位之前记下（与 vdec0 同一做法）
  volatile LONG      IrqPendRga3[RKG_VID_RGA3_CORES];          // 每核 INT_RAW 的读数，待 DPC 解码
  volatile LONG      IrqPendRga3Mmu[RKG_VID_RGA3_CORES];       // 每核一组 INT_STATUS 的读数，待 DPC 解码
  ULONG              IrqRga3Status[RKG_VID_RGA3_CORES];         // 每核 STATUS0 的最近读数（ISR 清源之前记下）
  ULONG              IrqRga3Iova[RKG_VID_RGA3_CORES];           // 每核 IOMMU 的 PAGE_FAULT_ADDR 最近读数
  ULONG              IrqRga3MmuStatus[RKG_VID_RGA3_CORES];     // 每核 IOMMU 的 STATUS 最近读数（同上）
  ULONG              IrqRga3IsrCount;                           // ISR 认领这两路中断的次数（两核合计）
  ULONG              IrqRga3Claim[RKG_VID_RGA3_CORES];          // 每核的认领次数（两个来源任一认领即计一次）
  ULONG              IrqRga3MmuCount[RKG_VID_RGA3_CORES][RKG_VID_IRQ_KIND_COUNT];  // 每核的页错误读、页错误写、
                                                                                //   总线读错误次数（DPC 取走待处理位时
                                                                                //   按故障解码的记法累计；复位完成一行
                                                                                //   与 VDPU121、rkjpegd 的同一口径）
  // IEP2 的一路中断（VID-PLAT-IRQ，video_iep2_hw.c）：GSIV 149 同时是 IEP2 与它的一组 IOMMU 的中断（索引 26）。ISR 只在
  //   "IEP2 在运行"为真（Unit[RKG_VID_UNIT_IEP2].Running）且窗口已映射时读窗口：先按一组 IOMMU 处理，再读 0x028 INT_STS，
  //   认领时存下原值、写 0x024 ← 0xFFFFFFFF，按 0x31 把读数并进待处理位。待处理位由 vdec.c 的 DPC 一段取走
  //   （vidIep2JobDpc），交给本引擎的作业判定。ISR 不写日志、不等待、不分配、不加锁
  volatile LONG      IrqPendIep2;       // 0x028 INT_STS 的读数（只在 0x31 的位非 0 时并进），待 DPC 取走
  volatile LONG      IrqPendIep2Mmu;    // 一组 INT_STATUS 的读数，待 DPC 解码
  ULONG              IrqIep2IntSts;     // ISR 存下的 0x028 原值（清源之后读不回；作业结果项与日志用）
  ULONG              IrqIep2Iova;       // 该组的 PAGE_FAULT_ADDR 最近读数（ISR 在并位之前记下）
  ULONG              IrqIep2Status;     // 该组的 STATUS 最近读数（同上）
  ULONG              IrqIep2IsrCount;   // ISR 认领这一路中断的次数（下电链的 I 行写它）
  ULONG              IrqIep2MmuCount[RKG_VID_IRQ_KIND_COUNT];  // 这一组的页错误读、页错误写、总线读错误次数（DPC 取走
                                   //   待处理位时按故障解码的记法累计；复位完成一行写它。只有一组，第二组的槽位对 IEP2
                                   //   没有意义，复位完成行照共享行文的布局读下一段计数，与 VDPU121、rkjpegd 同口径）
  // 编码核 1 的三路中断（VID-PLAT-IRQ，video_venc_hw.c）：与编码核 0 的三路同一套（同一 IP：0x02C 与它的两组
  //   INT_STATUS，窗口内偏移与核 0 相同）。ISR 只用 Interlocked 操作并位与计数，DPC 取走位之后按 video_venc_calc.h
  //   的同一张解码表逐项解码；同一原因只写第一次，之后只加计数。核 1 是编码节点的第二引擎：DPC 把同一份读数交给
  //   引擎 4 的作业判定（vdec.c 的 RkgVidVenc1JobDpc）
  volatile LONG      IrqPendVenc1;                 // 编码核 1 的 0x02C 读数，待 DPC 解码（非 0 即认领）
  volatile LONG      IrqPendVenc1Mmu[RKG_VID_MMU_GROUPS];// 编码核 1 两组 IOMMU 的 INT_STATUS 读数，待 DPC 解码
  ULONG              IrqVenc1Iova[RKG_VID_MMU_GROUPS];   // 每组的 PAGE_FAULT_ADDR 最近读数（ISR 在并位之前记下）
  ULONG              IrqVenc1Status[RKG_VID_MMU_GROUPS]; // 每组的 STATUS 最近读数（同上）
  ULONG              IrqVenc1IsrCount;  // ISR 认领编码核 1 中断的次数
  ULONG              IrqVenc1DpcCount;  // DPC 处理过编码核 1 待处理位的次数
  ULONG              IrqVenc1Count[RKG_VID_VENC_ST_COUNT];   // 0x02C 的 bit0～bit9 各自的次数，顺序同
                                                            //   video_venc_calc.h 的 RkgVidVencStBitNo
  ULONG              IrqVenc1Shown[RKG_VID_VENC_ST_COUNT];   // 该项是否已写过一行（1 = 写过）
  ULONG              IrqVenc1MmuCount[RKG_VID_MMU_GROUPS][RKG_VID_IRQ_KIND_COUNT];  // 两组的页错误读、页错误写、
                                                            //   总线读错误次数（kind 的下标与 vdec0 相同）
  ULONG              IrqVenc1MmuShown[RKG_VID_MMU_GROUPS][RKG_VID_IRQ_KIND_COUNT];  // 该组该原因是否已写过一行
  // 影子页表（VID-MMU-SHAD，vmmu.c）：每进程一张 4 GiB 目录，这几项是建立、同步与释放的累计数，日志行写它们。
  //   "同一原因只写第一次"由 vmmu.c 的标记管，这里只记数字。改这些字段的三处（建、同步、释放）互不并行：建与释放
  //   在 PASSIVE 且释放持 PagingLock；同步在记录路径的 PagingLock 之下。立即路径（BuildPagingBuffer 当场执行）不
  //   持锁：分页进程自己初始化页表那条路径上 VidShad 为 NULL、钩子直接返回；私有数据区长度为 0 的配置错那条不保证
  //   （钩子会改这里的字段，与释放交错时诊断计数丢一次更新）。
  ULONG              ShadCreate;   // 影子页表建立的次数
  ULONG              ShadSync;     // 叶级同步处理过的页数
  ULONG              ShadClear;    // 清成 0 的项数（上级项置无效与复制页表项两路）
  ULONG              ShadWalk;     // 重走处理过的页数
  ULONG              ShadReadFail; // 按物理地址读 GPU 页表失败的次数
  ULONG              ShadPageFail; // 影子页表页分配失败的次数
  ULONG              ShadPageHigh; // 页表页在 4 GiB 以上、编不进 VSI 目录项而跳过的次数（只有 VSI 的影子会有）
  ULONG              ShadMismatch; // 首项地址与起始下标不一致而跳过的记录数
  ULONG              ShadClipped;  // 范围被截断的记录数
  ULONG              ShadNoRoot;   // 根表物理地址未知、首次填充跳过的次数
  ULONG              ShadRelease;  // 影子页表释放的次数
  ULONG              ShadCopyClear;// 因 COPY_PAGE_TABLE_ENTRIES 清空一份影子的次数（日志前 32 次 'W'，之后 'D'）
  // 清项之后按 IOVA 清视频 IOMMU 的 TLB（video_calc.h 的 RKG_VID_SHAD_ZAP_*，写序由 vmmu.c 执行）：清过的 IOVA、
  //   写进 ZAP_ONE_LINE 的笔数、清过的批数与五种判定结果各出现几次。清一次写一行 'I' 级汇总，同一判定结果只写
  //   第一次（ShadZapShown 的位），之后只计数；写者与上面几项相同
  ULONG              ShadZapIova;  // 清过 TLB 的 IOVA 个数（累计；VSI 的整表清除按通知过来的 IOVA 个数计）
  ULONG              ShadZapLines; // 写进寄存器的笔数（每个 IOVA、每组一笔；VSI 的整表清除按它的两笔计）
  ULONG              ShadZapBatch; // 清过的批数（一批在一台引擎的 VidJobLock 内清 RKG_VID_SHAD_ZAP_MAX 个以内）
  ULONG              ShadZapPick[RKG_VID_SHAD_ZAP_TOTAL];  // 五种判定结果各出现几次（下标 RKG_VID_SHAD_ZAP_*）
  ULONG              ShadZapShown; // 已写过汇总行的判定结果（1 << RKG_VID_SHAD_ZAP_*）
  // SRAM 行缓冲（VID-MMU-RCB，video_rcb_calc.h）：开关 VideoSramRcb 的读取结果、窗口映射失败的计数与拒绝去重。
  //   开关为 1 时此后建立的第 2 版影子把两个解码核的 SRAM 窗口映射进最上面 2 MiB（vmmu.c），启动作业时把行缓冲地址
  //   换到窗口内（vdec.c）；回到 D0 读到 0 时之后的作业不再替换，已映射的窗口留在影子里、不再被引用
  ULONG              RcbOn;        // 1 = Parameters\VideoSramRcb 读成 1（这一次打开）
  ULONG              RcbMapFail;   // 影子映射 SRAM 窗口没有完整写入的次数
  ULONG              RcbSwRefused; // 开关拒绝的次数（同一原因只在第一次写行，之后只计数）
  ULONG              RcbSwReason;  // 上一次写拒绝行时的原因（RKG_VID_SW_R_*）
  ULONG              RcbSwValue;   // 上一次写拒绝行时的取值（读失败时是 NTSTATUS）
  volatile LONG      RcbNoWin;     // 作业的进程影子没有 SRAM 窗口、因而没有置替换标志的提交数（第一次写行，之后只计数）
  volatile LONG      RcbNoWinShown;// 上面那一行是否已经写过（1 = 写过；本设备只写第一次，进程不同也只写一次）
  volatile LONG      RcbNoFmt;     // 格式能受理的最大帧超出固定表（H.264）、因而不置替换标志的提交数（第一次写行，之后只计数）
  volatile LONG      RcbNoFmtShown;// 上面那一行是否已经写过（1 = 写过；本设备只写第一次）
  PVOID              VidShadAll;   // PagingLock：本设备挂在进程上的全部影子（vmmu.c 的 RKG_VID_SHAD_VM.AllNext 单链）；
                                   //   不带进程的 COPY 记录按它对全部进程清空影子
  // 节点与上下文（VID-ENG-NODE，docs\video\engine\nodes）：节点表、节点数、按原因的拒绝计数与视频上下文数。节点表与
  //   节点数由 StartDevice 在视频与编码的上电链之后建一次（qai.c 的 RkgVidNodesSet），一次 StartDevice 之内不变，
  //   StopDevice 清零，因此读它们不加锁；其余计数用 Interlocked 累加，日志行由 qai.c 与 ddi.c 按"同一原因只写第一次"写。
  //   写者先填 NodeTable、再用一次交换写 NodeCount：NodeCount 非 0 时表已经写好，读表之前先读一次 NodeCount
  //   （RkgVidNodeTableGet 用的是完全的屏障）
  RKG_VID_NODE_TABLE NodeTable;     // 节点序 → 主引擎号、单元号、引擎类型、名字与引擎集合（bit = 引擎号，第二引擎
                                    //   不占节点序）；NodeCount 为 0 时内容无意义
  volatile LONG      NodeCount;    // 报给系统的节点数（1～4，含节点 0）；StartDevice 写、StopDevice 清零；0 = 没有定下
  volatile LONG      NodeRefused;  // 节点序超出节点数的调用次数（建上下文、四个查询接口与 NODEPERFDATA）
  volatile LONG      CtxRefused[RKG_VID_CTX_R_TOTAL];  // 视频上下文私有数据各原因的拒绝次数（下标 RKG_VID_CTX_R_*）
  volatile LONG      CtxUnreadable; // 视频上下文私有数据读不出来的次数（访问异常）
  volatile LONG      CtxNoVm;      // 进程没有 VM、建不了视频上下文的次数
  volatile LONG      CtxSysNode;   // 系统上下文带非 0 节点序的次数（系统上下文只认节点 0）
  volatile LONG      CtxHwQueue;   // 视频上下文带 HwQueueSupported 的拒绝次数（视频节点只走软件调度）
  volatile LONG      ClockRefused; // CalibrateGpuClock 传入非 0 引擎序的拒绝次数
  volatile LONG      VidCtxCount;  // 当前打开的视频上下文数（建加 1，销毁减 1）
  volatile LONG      ShadFail;     // 建视频上下文时影子页表建立失败的次数（目录页分配失败等）
  // 运行时电源（VID-PLAT-RTPM，docs\video\platform\runtime-power）的视频执行端。组件表、显示组件序、控制请求记下的
  //   电源管理状态、两个 DDI 的计数与两种查询拒绝的计数在 GPU_DEVICE 的 RtpmHub（rtpm_hub.c），这里只剩执行端的状态：
  //   开关 Parameters\VideoRtpm 的原值（启动设备时读一次，回到 D0 不重读；组件表随节点表在 qai.c 的 RkgVidNodesSet 里
  //   经 RkgRtpmHubBuild 建）、每组件的请求与计时器、工作项与锁。开关为 0 或 2（缺省）时组件不报给系统：两种查询的回答、
  //   能力位与日志与没有运行时电源时逐笔相同。RtpmSwShown 是开关拒绝的去重位（RKG_VID_RTPM_SW_BIT_*），只在启动设备
  //   读开关时写
  uint32_t          RtpmMode;       // 开关 Parameters\VideoRtpm 的读出值（RKG_VID_RTPM_MODE_*；生效模式见 RkgVidRtpmModeEffective）
  ULONG             RtpmSwShown;    // 已经写过拒绝行的开关原因（RKG_VID_RTPM_SW_BIT_TYPE / _BIT_RANGE）
  // 运行时电源的节点切换（video_rtpm.c）：工作项、一把自旋锁与设备级的两个标志。锁护下面四个标志与每组件的请求；
  //   DDI 与 DPC 只在这把锁下记请求、排工作项（不取 CtlLock、不碰硬件），工作项在 PASSIVE 取 CtlLock 之后调用各
  //   单元的链。Switching 是设备级的"切换进行中"，只由工作项在持 CtlLock 时置与清，一律经 RkgRtpmSwitchingSet 写（它同时
  //   维护 GPU_DEVICE 的 RtpmHub.Quiet[RKG_RTPM_DOM_VID]，整卡复位按这个事件等切换结束），链里读它不加锁
  //   （vid_reset.c 的 RkgVidEngPowerDownStop 与 RkgVidRstInit 在持 CtlLock 的链里读它）。Quiet 为 1 时这一次切换的链不写
  //   D 行、不落盘（每个组件的第 2 次切换起；第 1 次照常写，用来指出第一次上电挂死时停在哪一步）
  KSPIN_LOCK        RtpmLock;       // 护 RtpmQueued / RtpmStopping 与每组件的"要打开"；系统下发的请求记在另一处，
                                    //   读它的一方也用这把锁
  volatile LONG     RtpmLockInit;   // 1 = RtpmLock 已初始化（启动设备时一次）
  volatile LONG     RtpmQueued;     // 1 = 工作项在队列里或正在执行（停止一侧等它归 0）
  volatile LONG     RtpmStopping;   // 1 = 正在停止：不再排队，工作项早退、不碰硬件
  volatile LONG     RtpmSwitching;  // 1 = 一次节点的下电或上电正在进行
  volatile LONG     RtpmQuiet;      // 1 = 这一次切换的链不写 D 行、不落盘
  PIO_WORKITEM      RtpmWork;       // 运行时电源工作项（启动设备分配，停止设备释放；NULL = 没有分配或已释放）
  volatile LONG     RtpmWorkFail;   // 工作项分配失败的次数（原因行只写第一次）
  volatile LONG     RtpmReuseShown; // 启动设备复用上一次留下、仍在队列里的工作项时写过行（1 = 写过，之后只复用）
  volatile LONG     RtpmWantUp[RKG_VID_RTPM_COMP_MAX];   // 每组件的"驱动要打开"（F1 期间到达的提交）
  volatile LONG     RtpmArrived;    // 在 F1 期间受理的提交数（各组件之和）
  volatile LONG     RtpmArrivedShown; // 第一次在 F1 期间受理提交时写过行（之后只计数）
  volatile LONG     RtpmSwitchCount;// 成功完成的下电与上电次数（日志前 64 次写行，之后只计数）
  volatile LONG     RtpmBusyRefused; // 要下电但本节点忙（队列不空或有作业在执行）的次数
  volatile LONG     RtpmRefuseShown[RKG_VID_RTPM_COMP_MAX]; // 每个组件已写过的拒绝原因位图（同一原因只写第一次）
  // 系统下发的 F 状态请求与完成协议（rtpm_hub.c 的 F 状态 DDI 经 RkgVidRtpmSysRequest 记请求，video_rtpm.c 的工作项
  //   执行）：SysPending 与 SysTarget 成对，在 RtpmLock 下写；SysPending 为 1 = 这个组件有一次系统请求的完成回调还没调。
  //   工作项在放掉 CtlLock 之后调用回调，调用之前已在锁下清 SysPending（系统可能在回调返回后立刻下发同一个组件的下一次
  //   切换）。Requeue 是"DDI 在这一次工作项执行期间排进来的新请求"：工作项收尾时看到它就再排一次。SwitchComp 是
  //   正在切换的组件序（整卡复位等不到时写进 E 行），没有切换时为 -1。
  volatile LONG     RtpmSysPending[RKG_VID_RTPM_COMP_MAX]; // 1 = 系统请求未完成（完成回调未调）
  volatile LONG     RtpmSysTarget[RKG_VID_RTPM_COMP_MAX];  // 系统请求的目标 F 状态（0、1），Pending 为 1 时有效
  volatile LONG     RtpmRequeue;    // 1 = 工作项执行期间又排进来了请求，收尾时再排一次
  volatile LONG     RtpmSwitchComp; // 正在切换的组件序；-1 = 没有切换
  volatile LONG     RtpmDdiSync;                    // 工作项没有分配或停止中、在 DDI 里同步完成的次数
  volatile LONG     RtpmStopCall;                   // 停止设备时补调完成回调的次数
  volatile LONG     RtpmStopSkip;                   // 停止设备时电源管理状态已是"已停止"、只清标记的次数
  // 驱动自管的空闲计时器与每组件的"要关闭"（video_rtpm.c 的空闲边沿，由 vdec.c 的 vidJobPump 与 RkgVidSubmit 调）：
  //   开关为 2 时每组件一个计时器，启动设备建表之后与 D0 之后各布置一次（此后一直不用的节点也会关闭）；作业完成、
  //   本节点各引擎都空时再布置，提交入队时取消。WantDown 只由计时器的 DPC 置、由工作项处理，两者在 RtpmLock 与互锁
  //   操作下进行。开关不为 2 时两个字段都不使用
  RKG_VID_RTPM_TIMER RtpmTimer[RKG_VID_RTPM_COMP_MAX];   // 每个视频组件一个空闲计时器与它的 DPC
  volatile LONG     RtpmWantDown[RKG_VID_RTPM_COMP_MAX]; // 每组件的"要关闭"（空闲计时器到期置，工作项按 Want = F1 处理）
  // 作业执行与完成（VID-ENG-JOB，vdec.c 与拆出的 vid_resring.c、vid_mcore.c、vid_reset.c）：按引擎的队列、计数、超时、复位与页错误（0 = vdec0 / 节点 1，1 = AV1 /
  //   节点 2，2 = 编码核 0 / 节点 1、2 或 3）。每个引擎的字段见 RKG_VID_JOB_ENG 的定义；引擎描述（单元号、节点序、
  //   "在运行"标志、窗口、启动步骤、完成判定与切换页目录）的类型在 video_eng.h：vdec0 的描述对象在 vdec.c，其余在各
  //   单元文件，vdec.c 的指针表 vidEngDesc 按引擎号排。下电、上电与进程
  //   销毁的清队列对每个引擎各做一次。
  RKG_VID_JOB_ENG    Eng[RKG_VID_ENGINE_COUNT];
  // 两引擎节点的上报表（VID-ENG-MCORE，docs\video\engine\multicore\design.md 的 ORDER 一节）：按节点序一份
  //   （McNode[节点序]）。两引擎节点（节点表的引擎集合有两位，启动设备建表时定下、其间不变）的提交、完成与抢占
  //   按它走；单引擎节点不经手，走起点的直接上报路径，各字段保持初值。锁的次序（见 jobs/design.md 的"并发与
  //   加锁"）：引擎的 VidJobLock（引擎号小的先）→ 本锁 → GPU_DEVICE.ReportLock[节点序]。本锁内只动上报表链表、
  //   上下文的绑定、计数与抢占请求，以及经系统回调的上报（RkgReportCompleted 一类）；不写日志、不分配、不调用
  //   系统回调以外的函数。ISR 不取本锁。锁与链表头由第一个视频上下文建立时的 RkgVidJobInit 初始化（与引擎队列
  //   同一套发布法：Ready 在初始化完成之后才发布），沿用同一份，不重新初始化
  RKG_VID_MC_NODE    McNode[RKG_VID_NODE_COUNT_MAX];
  // 视频作业的结果环仓库（编码 0xE0A、解码 0xE0B 与 IEP2 0xE0C 共用同一链表与锁，按类别区分）：每个编码、解码与 IEP2
  //   上下文各挂一个 16 项环形缓冲（IEP2 的单元号是 8），在判定之后、上报栅栏完成之前写入结果，Escape 在 PASSIVE_LEVEL
  //   持 EncRes.Lock 按用户序号读取所属类别的那一个。
  RKG_VID_ENC_RES_STORE EncRes;
  // 影子页表的扣留（vmmu.c，docs\video\iommu\shadow-tables\design.md"扣留与归还"）：清队列清掉某个引擎正在执行的
  //   队首时，在摘下队首的同一段 VidJobLock 里登记一项 {引擎、影子格式、归属键、进程号、栅栏号}，单元可能还在按那张
  //   目录访存。进程销毁时它的每一份影子交给全部"用这一份访存、登记了本进程"的项（第 2 版看 vdec0 与编码核 0，VSI 看
  //   AV1），一项都没有时才还；某个引擎复位成功或下电关闭分页之后只摘这个引擎的项，一份影子由拿着它的最后一项还。
  //   链表不设上限。VidShadHeldLock 是叶子自旋锁（持有时不拿别的锁；AddDevice 初始化）
  KSPIN_LOCK         VidShadHeldLock;
  PVOID              VidShadHeldList; // VidShadHeldLock：vmmu.c 的 RKG_VID_SHAD_HELD 单链
  volatile LONG      VidShadHold;     // 链上的项数（0 = 没有扣留）
  volatile LONG      VidShadHoldPid;  // 最近一次登记的进程号（只进日志）
  volatile LONG      VidShadHoldFence;// 最近一次登记的作业栅栏号（只进日志）
  volatile LONG      VidShadHoldCount;// 登记的次数（累计）
  volatile LONG      VidShadHoldFail; // 登记时分配失败的次数（写 'E'；这一份没有登记，进程销毁时照常还）
  // 超时、复位与页错误的一组字段在 RKG_VID_JOB_ENG 里（每个引擎一套定时器、DPC、工作项、复位标志与页错误现场）；
  //   本结构只留设备级的那几个：影子页表的扣留（每项记着引擎）与快照。理由见上一段与
  //   docs\video\engine\engine-reset\design.md
  RKG_VID_SNAP       Snap;       // 启动设备成功后读一次的快照；探测的快照进探测出参，不回写这里
} GPU_VIDEO;

// ---- video_hw.c -------------------------------------------------------------------------------------------------------
// 只读快照（design.md 的 VID-PLAT-PWR-REG）：读 PMU 与 CRU 的 23 个寄存器并解码成两行日志。PMU 与 CRU 在常开域，
// 读快照在任何时机都安全；只读，不写任何寄存器，也不访问 vdec0 窗口。
// 本头包含 rk3588gpu.h（GPU_DEVICE 先于本头定义）；原型里的设备指针照旧写结构标记 struct _GPU_DEVICE *。
VOID RkgVidSnapLog(struct _GPU_DEVICE *Dev, const RKG_VID_SNAP *Snap);       // 两行 "video: snapshot"（I 级），格式见 diagnostics/reference.md
VOID RkgVidSnapshot(struct _GPU_DEVICE *Dev, RKG_VID_SNAP *Snap);            // 读 + 写两行日志；没有映射时只写一行 W

// ---- 单元描述（十四个视频单元的硬件访问共用一份实现，按单元不同的部分都在描述里） ---------------------------------------
// 每个单元一份 RKG_VID_UNIT_DESC，定义在该单元自己的文件里（vdec0 在 video_hw.c，AV1 在 video_av1_hw.c，编码核 0 在
//   video_venc_hw.c，vdec1 在 video_vdec1_hw.c，VDPU121 在 video_v121_hw.c，rkjpegd 在 video_jpgd_hw.c，四个 VEPU121
//   核在 video_jpege_hw.c，RGA3 的两核在 video_rga3_hw.c，IEP2 在 video_iep2_hw.c）：描述里的步骤表
//   地址与序列函数要取自执行它们的那个文件（步骤表是
//   头文件里的静态数组，每个文件一份，写前通知按地址认表）。公共实现都在 video_hw.c：序列的四个回调与失败行
//   （RkgVidSeqCb、RkgVidSeqLogFail）、快照的读（RkgVidUnitSnapRead）、判定拒绝的原因行（RkgVidUnitChkLog）、上电与
//   下电的入口（RkgVidUnitPowerOn / RkgVidUnitPowerOff）、标失效（RkgVidUnitBroken）、"在运行"标志
//   （RkgVidUnitSetRunning）、开关的读取与探测的公共段。

// 十项单元快照的公共存放（VEPU121 的四核共用一项 `Jpe`、RGA3 的两核共用一项 `Rga3`）：Regs[0] 是 Valid，其后按单元的
//   寄存器表（RkgVidSnapRdTab）。vdec0 的 23 个寄存器最多，RGA3 的 21 个与 IEP2 的 12 个不超过它；四个 VEPU121 核的
//   快照之间只有判定的掩码不同（五个 CRU 寄存器与两个 PMU 位相同）
typedef union _RKG_VID_USNAP {
  uint32_t          Regs[1u + RKG_VID_SNAP_REGS];
  RKG_VID_SNAP      Vdec0;
  RKG_VID_AV1_SNAP  Av1;
  RKG_VID_VENC_SNAP Venc;
  RKG_VID_VDEC1_SNAP Vdec1;
  RKG_VID_V121_SNAP V121;
  RKG_VID_JPGD_SNAP Jpgd;
  RKG_VID_JPE_SNAP  Jpe;
  RKG_VID_RGA3_SNAP Rga3;
  RKG_VID_IEP2_SNAP Iep2;
} RKG_VID_USNAP;

struct _GPU_DEVICE;
typedef struct _RKG_VID_UNIT_DESC {
  ULONG       Ix;             // RKG_VID_UNIT_*
  // 日志：行首 "video: " 之后的单元名、失效行的后半句、三条序列的名字、判定拒绝行的对象名
  PCSTR       Tag;            // "" / "av1 " / "venc "
  PCSTR       Broken;         // 失效行 "...; <Broken> until the device restarts" 的主语与谓语
  PCSTR       SeqUp;          // 上电序列名（失败行与写前通知的 D 行）
  PCSTR       SeqDown;        // 下电序列名
  PCSTR       SeqRoll;        // 上电失败之后回退的序列名
  PCSTR       ChkPowerOn;     // "能否上电"拒绝行的对象："power-on" / "av1 power-on" / "venc power-on"
  PCSTR       ChkAccess;      // "能否访问"拒绝行的对象
  PCSTR       ChkPmuCru;      // 判定拒绝行里 PMU 与 CRU 的组名；NULL = 分写 pmu、cru
  PCSTR       CoreTag[2];     // 单元窗口写的 D 行前缀（按核）；NULL = 用序列名
  const RKG_VID_SEQ_NAME *Names;   // 写前通知按步骤表取序列名（video_seq_calc.h 的 RkgVidSeqStepName）
  uint32_t    NameCount;
  // 快照与两项判定
  const RKG_VID_SNAP_REG *SnapRegs;
  uint32_t    SnapCount;
  uint32_t  (*CanPowerOn)(const RKG_VID_USNAP *S, RKG_VID_CHK *Chk);
  uint32_t  (*CanAccess)(const RKG_VID_USNAP *S, RKG_VID_CHK *Chk);
  // 上电与下电的步骤表（返回 RKG_VID_SEQ_DONE / _FAILED / _BROKEN）
  uint32_t  (*SeqPowerOn)(const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll);
  uint32_t  (*SeqPowerOff)(const RKG_VID_SEQ_CB *Cb, void *Ctx, RKG_VID_SEQ_FAIL *Fail);
  // 单元的整条上电链与下电链（运行时电源按单元的链调用：进 F0 时上电、进 F1 时下电）。返回值 TRUE = 单元已进入目标
  //   状态（上电后"在运行"为真；下电后单元未标为失效且已断电）。上电链只由运行时电源的工作项（RkgVidRtpmNodeUp）与
  //   诊断探测调用，下电链由 RkgVidRtpmNodeDown 与 RkgVidLifeDown 调用；启动设备与 D0 只读开关（RkgVidSwitchesRead），
  //   一个单元都不上电。PASSIVE_LEVEL、调用者持 CtlLock
  BOOLEAN  (*ChainUp)(struct _GPU_DEVICE *Dev);
  BOOLEAN  (*ChainDown)(struct _GPU_DEVICE *Dev);
  // 中断、DPC、整设备下电与核掩码的四个入口：video_hw.c 按它的三张单元次序表（RkgVidIsrOrder、RkgVidDpcOrder、
  //   RkgVidDownOrder）经本描述调用，hw.c 与 video_hw.c 都不点名调各单元的函数。Isr 由 RkgVidIsrAll 按 RkgVidIsrOrder
  //   依次调（每个都调、不短路），Dpc 由 RkgVidDpcAll 在 RkgVidJobDpc 之后按 RkgVidDpcOrder 调，LifeDown 由
  //   RkgVidLifeDown 按 RkgVidDownOrder 调，ReadCores 由 RkgVidSwitchesRead 在本族的开关非 0 时调一次。不在对应表里的
  //   单元填 NULL（表与描述的一致由 kshim 的 test_kmd_vidpwr 逐项核对，运行期不判 NULL）。一族多核时整族一份的槽只填
  //   核 0 的描述，其余核填 NULL（与 ProbeBody 同一约定）：VEPU121 的 Isr 自己循环四核、LifeDown 一起关四核，RGA3 的
  //   LifeDown 一起关两核；两族的 ReadCores 都只在核 0 上。签名不带核号：RGA3 两核各有描述，核号由描述决定
  BOOLEAN  (*Isr)(struct _GPU_DEVICE *Dev);       // 本单元的中断分支（DIRQL）；NULL = 不在 RkgVidIsrOrder 里
  VOID     (*Dpc)(struct _GPU_DEVICE *Dev);       // 本单元的 DPC 计数入口（DISPATCH）；NULL = 不在 RkgVidDpcOrder 里
  VOID     (*LifeDown)(struct _GPU_DEVICE *Dev);  // 整设备下电时本单元（或本族）的下电链（PASSIVE、持 CtlLock）
  ULONG    (*ReadCores)(struct _GPU_DEVICE *Dev); // 本族共用的核掩码开关的读取（PASSIVE、持 CtlLock）
  // 上电开关：注册表值名、进日志的同一个值名、日志里的单元名、取值 1 时"何时上电"的说明
  PCWSTR      SwName;
  PCSTR       SwNameA;
  PCSTR       SwUnit;
  PCSTR       SwOnWhen;
  uint32_t    SwDefaultOn;    // 没有这个开关值时：1 = 这个单元缺省可用（十四个单元都是 1），0 = 缺省不上电
  // 按需探测（RkgVidProbe 的公共段按这几项分发）
  uint32_t    ProbeVersion;   // 出参的 Version
  BOOLEAN     ProbeVdec0;     // TRUE = 本单元的一段夹在 vdec0 的上电与下电之间（PD_AV1 挂在 PD_VDPU 下）
  ULONG       ProbeRefMode;   // 模式不合法时的拒绝原因（RKG_VID_PROBE_REF_*）
  ULONG       ProbeRefNoWin;  // ProbeVdec0 为 TRUE 的单元：模式 1、2 没有窗口时的拒绝原因
  BOOLEAN   (*ProbeHaveWin)(struct _GPU_DEVICE *Dev);    // ProbeVdec0 为 TRUE 的单元：模式 1、2 要的窗口是否齐
  // 探测体：ProbeVdec0 为 TRUE 时在 vdec0 上电成功之后调用（Vdec0On 是上电后的 vdec0 快照），返回 TRUE = 不再给 vdec0
  //   下电（关闭分页失败，状态不明）；为 FALSE 时在探测开始行与上电前快照之后调用（Vdec0On 为 NULL），自己做入口判定、
  //   上电与下电，返回值不用
  BOOLEAN   (*ProbeBody)(struct _GPU_DEVICE *Dev, const rkgpu_esc_video_probe_in *In, const union _RKG_VID_USNAP *Vdec0On,
                         rkgpu_esc_video_probe_out *Out);
  VOID      (*ProbeAfter)(struct _GPU_DEVICE *Dev, rkgpu_esc_video_probe_out *Out);  // vdec0 下电之后（可选）
} RKG_VID_UNIT_DESC;

// 十四个视频单元的描述（各自的文件）与按下标取描述（video_hw.c；下标越界时返回 NULL）
extern const RKG_VID_UNIT_DESC RkgVidUnitDescVdec0;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescAv1;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescVenc0;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescVdec1;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescVenc1;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescVdpu121;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescJpegd;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescJpege0;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescJpege1;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescJpege2;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescJpege3;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescRga3_0;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescRga3_1;
extern const RKG_VID_UNIT_DESC RkgVidUnitDescIep2;
const RKG_VID_UNIT_DESC *RkgVidUnitDescOf(ULONG Ix);

// 读 Parameters\VideoJpegeCores 并换算成四位掩码（换算纯函数是 video_calc.h 的 RkgVidJpegeCoresPlan）：值不存在回
//   0xF；有 bit4 及以上取低 4 位、低 4 位为 0 时不选任何核，两种情形各写一行 W（同一原因只在第一次写，取值变化时
//   重写）。结果存在 GPU_VIDEO 的 JpegeCores。探测与上电链都调它
ULONG    RkgVidJpegeCoresRead(struct _GPU_DEVICE *Dev);

// 读 Parameters\VideoRgaCores 并换算成两位掩码（换算纯函数是 video_calc.h 的 RkgVidRgaCoresPlan）：值不存在返回 0x3；
//   只取低两位；低两位为 0 时按 0x3 并写一行 W（同一原因只在第一次写，取值变化时重写）。结果存在 GPU_VIDEO 的
//   RgaCores。探测与上电链都调它
ULONG    RkgVidRgaCoresRead(struct _GPU_DEVICE *Dev);

// 序列执行器的上下文与回调（十四个视频单元同一份，video_hw.c）。读写按 Space 选寄存器组：PMU、CRU 与单元的各块窗口
//   （编码核按 Core 选核 0 或核 1 的窗口），整字直写，不读改写。写前通知（PMU 与 vdec0 窗口的写）与其余窗口的写各写
//   一行 D 级日志并落盘；Quiet 为 1 时两处都不写（作业启动时在 DPC 里切换页目录用：每一笔都有界，失败行写出停在哪一步，
//   逐笔写行并落盘会让每次启动多出数十毫秒）。落盘是否同步写穿另由 video_rtpm.c 的 RkgVidSeqSyncPersist 决定：
//   运行期按需切换只叫醒落盘线程，冷启动、探针、失败回退与复位照常同步写穿。窗口的前提由调用者保证：已映射、电源域已上电、"能否访问"判定已通过
typedef struct _RKG_VID_SEQ_CTX {
  struct _GPU_DEVICE      *Dev;
  const RKG_VID_UNIT_DESC *U;
  PCSTR                    Seq;    // 序列名（写前通知与失败行的 <seq>）
  uint32_t                 Core;   // 编码核：0 = 核 0，1 = 核 1；别的单元为 0
  uint32_t                 Up;     // 1 = 这一趟是上电（含失败后的回退）：Seq 是单元的上电序列名时置 1
  uint32_t                 Quiet;  // 1 = 不写 D 行（运行期切换第 2 次起）；落盘同步/异步另按 RkgVidSeqSyncPersist
  const RKG_VID_SEQ_NAME *AltNames; // 覆盖单元描述 Names 的"步骤表 → 序列名"表（公共段的取与放用它写回退名：
                                    //   公共段的表不在执行单元的描述里）；NULL = 用单元描述的 Names
  uint32_t                AltNamesCount;
} RKG_VID_SEQ_CTX;
extern const RKG_VID_SEQ_CB RkgVidSeqCb;
// VDPU121 的上下电表与低速段的取放用的副本（通路核对与模式 2 的 IOMMU 表同用；复位入口接进来之后也用这一份）：
//   CRU 的门控与复位位也在每一笔写之前写一行 D 并落盘（BeforeMask 多一位 CRU）。其它单元的序列仍用 RkgVidSeqCb，
//   日志行不变
extern const RKG_VID_SEQ_CB RkgVidSeqCbCru;
VOID     RkgVidSeqCtxInit(RKG_VID_SEQ_CTX *C, struct _GPU_DEVICE *Dev, ULONG Ix, PCSTR Seq, uint32_t Core);
// 一个寄存器组的窗口（与序列执行器同一取法）：Space 是 RKG_VID_SP_*，Core 只对编码核有意义（0 与 1）。没有映射时
//   返回 NULL——包括四个 JPEG 核共用的那一块窗口。清项之后按组写 ZAP_ONE_LINE 用它取组窗口（vmmu.c）
volatile UCHAR *RkgVidSeqWin(struct _GPU_DEVICE *Dev, uint32_t Space, uint32_t Core);
// 序列与回退的失败行（"video: <seq> step <n> failed at <组> 0x<偏移>: expect ... got ... (<n> polls)"）与两组 IOMMU 的
//   失败行（多写组号）
VOID     RkgVidSeqLogFail(_In_z_ PCSTR Seq, const RKG_VID_SEQ_FAIL *F);
VOID     RkgVidSeqLogFailGroup(_In_z_ PCSTR Seq, uint32_t Group, const RKG_VID_SEQ_FAIL *F);
// 读一次单元的快照：PMU 或 CRU 没有映射时整块清零（Valid = 0），否则按单元的寄存器表读。任何 IRQL
VOID     RkgVidUnitSnapRead(struct _GPU_DEVICE *Dev, ULONG Ix, RKG_VID_USNAP *S);
// 判定拒绝与读数无效的原因行 "video: <What> refused: item <n> <组> 0x<偏移> = 0x<读数>"：同一原因只在第一次写，原因
//   变化时重写一行，计数进单元的 CheckRefused。调用者持 CtlLock（整卡复位那一条持 HwGate）
VOID     RkgVidUnitChkLog(struct _GPU_DEVICE *Dev, ULONG Ix, _In_z_ PCSTR What, const RKG_VID_CHK *Chk);
// "能否访问"判定：用调用者读好的快照 S 判，不通过时写原因行（What 为 NULL 时用描述的 ChkAccess）。返回 TRUE = 通过
BOOLEAN  RkgVidUnitAccessOk(struct _GPU_DEVICE *Dev, ULONG Ix, PCSTR What, const RKG_VID_USNAP *S, RKG_VID_CHK *Chk);
// 上电与下电的入口（docs\video\platform\power-clock\design.md 的 VID-PLAT-PWR-SEQ）：经单元的步骤表写 PMU 与 CRU，
//   序列开始前与每个写 PMU 的步骤之前写一行 D 级日志并落盘。PASSIVE_LEVEL、调用者持 CtlLock。都不访问单元窗口。
//   Fail 与 Roll 是失败点的出参，可为 NULL：序列失败填 Fail，回退也失败填 Roll（Roll 的 Step 非 0 即回退执行过）。
//   返回值：
//   STATUS_SUCCESS                序列完成
//   STATUS_DEVICE_NOT_READY       PMU 或 CRU 没有映射，或"能否上电"判定不通过（原因行见 RkgVidUnitChkLog）
//   STATUS_INVALID_DEVICE_STATE   单元已失效：本次加载期间不再执行序列，直到设备重新启动（Flags 带
//                                 RKG_VID_PWR_EVEN_BROKEN 的下电除外）
//   STATUS_IO_DEVICE_ERROR        序列或回退失败，步号、偏移、期望值与读数在 E 行日志里；回退或下电失败把单元标为失效
#define RKG_VID_PWR_EVEN_BROKEN 0x1u   // 下电：单元已失效也执行下电表（编码已失效、"在运行"为假时只断电）
NTSTATUS RkgVidUnitPowerOn(struct _GPU_DEVICE *Dev, ULONG Ix, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll);
NTSTATUS RkgVidUnitPowerOff(struct _GPU_DEVICE *Dev, ULONG Ix, ULONG Flags, RKG_VID_SEQ_FAIL *Fail);
// VDPU 公共段的取与放（引用计数，返回 RKG_VID_SEQ_DONE / _FAILED / _BROKEN）。Get：掩码已有本单元的位时不做任何事；
//   掩码为 0 时先做"能否上电"判定（拒绝不写任何寄存器，原因行见 GPU_VIDEO 的 VdpuChk 段），再执行公共段的上电表
//   （失败按公共段的回退切片回退，回退也失败把本单元标为失效）；成功置本单元的位并写一行 I。掩码非 0 时只置位，
//   不写任何寄存器。Put：掩码没有本单元的位时不做任何事；清位后掩码仍非 0 时到此为止；变 0 时执行公共段的下电表，
//   失败把本单元标为失效。PASSIVE_LEVEL、调用者持 CtlLock。Unit 是 RKG_VID_UNIT_* 的单元号
uint32_t RkgVidVdpuGet(struct _GPU_DEVICE *Dev, ULONG Unit, RKG_VID_SEQ_FAIL *Fail, RKG_VID_SEQ_FAIL *Roll);
uint32_t RkgVidVdpuPut(struct _GPU_DEVICE *Dev, ULONG Unit, RKG_VID_SEQ_FAIL *Fail);
// 低速段的取与放（GATE_CON(44) bit1、5 的引用计数，返回 RKG_VID_SEQ_DONE / _FAILED）。与公共段同一形状：掩码已有
//   本单元的位时不做任何事；掩码由 0 变非 0 时执行低速段的上电表，由非 0 变 0 时执行下电表，其余只更新掩码；表执行
//   失败时掩码不变、返回 _FAILED（失败行写出步号、偏移、期望值与读数）。PASSIVE_LEVEL、调用者持 CtlLock。调用者先取
//   公共段、再取本段，放的次序相反
uint32_t RkgVidVdpuLowGet(struct _GPU_DEVICE *Dev, ULONG Unit);
uint32_t RkgVidVdpuLowPut(struct _GPU_DEVICE *Dev, ULONG Unit);
// 把单元标为失效：本次加载期间不再为它上电；"失效"拒绝与判定拒绝的原因段从头记。调用者持 CtlLock（整卡复位那一条
//   持 HwGate）
VOID     RkgVidUnitBroken(struct _GPU_DEVICE *Dev, ULONG Ix);
// 置或清单元的"在运行"：经 RkgDxgkSynchronize 与 ISR 互斥（同步例程在 DIRQL 下执行，ISR 要么看到旧值，要么看到新值），
//   中断没有连上（没存回调表，或同步例程取不到）时直接改，与 GpuSetHwOn 同一套规则
VOID     RkgVidUnitSetRunning(struct _GPU_DEVICE *Dev, ULONG Ix, BOOLEAN On);
// vdec0 的"视频在运行"（Unit[RKG_VID_UNIT_VDEC0].Running）：vdec0 的上电链第 8 步置、下电链第 2 步清。ISR 为假时不读
//   vdec0 的任何寄存器；AV1 的上电接在 vdec0 的链之后，探测单元 0、2 在它为真时按"设备忙"拒绝
BOOLEAN  RkgVidIsRunning(struct _GPU_DEVICE *Dev);

// 复位与两组 IOMMU 的分页（docs\video\platform\reset\design.md、docs\video\iommu\rk-iommu\design.md）。
// 两个入口都通过 vdec0 窗口的 MMIO 回调执行 video_calc.h 的步骤表，每个写 vdec0 窗口的步骤之前写一行 D 级日志并
// 落盘（GpuLogPersist）；都在 PASSIVE_LEVEL、调用者持 CtlLock 下运行，前提是"能否访问"判定已通过（复位之前的
// 三项条件 / 打开分页的前提）。返回值：
//   STATUS_SUCCESS                完成
//   STATUS_DEVICE_NOT_READY       vdec0 窗口没有映射（不写任何寄存器）
//   STATUS_INSUFFICIENT_RESOURCES 空页目录的表页分配失败（不写任何 IOMMU 寄存器）
//   STATUS_IO_DEVICE_ERROR        序列失败；读回不符或轮询超时，E 行写出步号、组、偏移、期望值与读数。失败时已打开
//                                 的分组按"关闭分页"倒序关掉；关不掉（RKG_VID_MMU_BROKEN）时状态记为"失效"
// Hard 为 0 时只做软复位（不动 IOMMU 的分页）；非 0 时做硬复位，之后重新打开两组分页。Rst 是硬复位的失败分段
// （1 复位表、2 退出复位的确认、3 打开分页、4 打开之后的确认），可为 NULL；Fail 是失败点的出参，可为 NULL。
NTSTATUS RkgVidReset(struct _GPU_DEVICE *Dev, ULONG Hard, RKG_VID_SEQ_RST *Rst, RKG_VID_SEQ_FAIL *Fail);
NTSTATUS RkgVidMmuOff(struct _GPU_DEVICE *Dev, RKG_VID_MMU_RUN *Run);  // 关闭两组分页，先组 1 后组 0
// 释放设备级的空表页：vdec0 的空页目录与 AV1 空 VSI 目录的两页（PTA 页与目录，见 RkgVidUnitPowerOn）。
//   拆除设备时由 RkgVidUnmapAll 调用；此后打开分页会重新分配
VOID     RkgVidMmuDirFree(struct _GPU_DEVICE *Dev);
// 资源表（INS-ACPI-MVID，实现在 video_hw.c；device.c 的 GpuParseResources 与拆除路径调）：
//   RkgVidUnmapAll       解除全部视频窗口的映射并还设备级空表页（GpuReleaseHwLocked 与 StartDevice 失败两处）
//   RkgVidIrqResBegin    视频中断的登记清 0 路（GpuParseResources 开头、任何早退之前）
//   RkgVidIrqResource    登记一路视频中断：Index 是视频中断序号（= _CRS 里从 0 数的中断序号减 4，即 RKG_VID_IRQ_*），
//                        记 GSIV、触发方式与翻译后向量；Index 越界时什么都不做
//   RkgVidIrqResReport   按登记路数写登记行（一行路数再按单元分行）或 ACPI 表遗漏视频中断的一行 W；Total 是中断资源数
//   RkgVidWinMapFromRes  第 8 块内存起按基址识别视频窗口并逐块映射（只建映射、不访问），写每块的 I/W 行
VOID     RkgVidUnmapAll(struct _GPU_DEVICE *Dev);
VOID     RkgVidIrqResBegin(struct _GPU_DEVICE *Dev);
VOID     RkgVidIrqResource(struct _GPU_DEVICE *Dev, ULONG Index, PCM_PARTIAL_RESOURCE_DESCRIPTOR Trans);
VOID     RkgVidIrqResReport(struct _GPU_DEVICE *Dev, ULONG Total);
VOID     RkgVidWinMapFromRes(struct _GPU_DEVICE *Dev, ULONG ResCount, const RKG_DISP_RES *Res);

// ---- 生命周期接线与开关（docs\video\platform\power-clock\design.md 的 VID-PLAT-PWR-EN） ---------------------------------
// 视频单元按需上电：启动设备与每次回到 D0 只读开关（RkgVidSwitchesRead：十个单元开关——VideoEnable 是 vdec0 的开关，VideoJpege 管四个核、VideoRga 管两个核——外加 VideoSramRcb 行缓冲），一个单元都
// 不上电；第一个打开这个节点的视频上下文或第一笔视频作业到达时，由运行时电源把该节点带回 F0（video_rtpm.c 的
// RkgVidRtpmWantOn → RkgVidRtpmNodeUp），节点空闲之后回到 F1（各单元的下电链）。RkgVidLifeDown 在 GPU 拆除之前调用，
// 共三处：GpuShutdownTeardown（停止设备、移除设备的兜底与关机，持锁之后）、D3 分支、启动设备失败时的撤销
// （GpuStartUnwindHwLocked 的第一条语句）——撤销会解映射 vdec0 窗口并把空页目录还回表页缓存，下电链必须早于它跑完。
// 都在 PASSIVE_LEVEL、持 CtlLock 下运行（调用点见 device.c）。视频是可选功能：一个单元的上电链失败时只关那个单元
// （清标志、关闭已打开的分组、下电，写一行 E 级日志写明阶段、步骤与读数，并写一行结论），GPU 与其他单元照常。
VOID    RkgVidLifeDown(struct _GPU_DEVICE *Dev);

// 启动设备与每次回到 D0 读一次十个单元开关（VideoEnable 为 vdec0 的开关；VideoJpege 管四个核、VideoRga 管两个核）与 Parameters\VideoSramRcb，把换算结果写进
//   每个单元的 Enable 与 GPU_VIDEO 的 RcbOn；一个单元都不上电。节点表按这些开关与单元的失效状态建（qai.c 的
//   RkgVidNodesSet 紧接着调用），节点因此与是否已经上电无关。开关取值 2 的语义与拒绝原因见 power-clock/design.md：
//   先把值写回 0 并调用 ZwFlushKey，两步都成功才算这一次打开。PASSIVE、调用者持 CtlLock
VOID    RkgVidSwitchesRead(struct _GPU_DEVICE *Dev);

// 一个单元的上电结论（实现在 video_hw.c）：按已经读到的事实组装一行（video_calc.h 的 RkgVidCalcUnitLine），写进
//   GPU_VIDEO.Ready[Unit] 并在第一次写、就绪与未就绪转换、原因变化时写一行日志。调用者持 CtlLock
VOID    RkgVidUnitReadyLog(struct _GPU_DEVICE *Dev, ULONG Unit, BOOLEAN Ready, ULONG ElapsedMs, uint32_t Hwid,
                           uint32_t Step, PCSTR Reason, ULONG ChainStep, uint32_t LastValue, uint32_t LastRead);
// 上电链失败的那一笔留给结论行：RkgVidUnitPowerOn 自己记；三个自带上电入口（IEP2、VEPU121 每核、RGA3 每核）在表失败
//   之后调它，结论行因此带"链条第几步、期望与读数"
VOID    RkgVidUnitSeqFail(struct _GPU_DEVICE *Dev, ULONG Unit, const RKG_VID_SEQ_FAIL *Fail);
// 单元下电之后：Powered 清 0（结论行与原因留着，读数按当前状态重写一次），不写日志
VOID    RkgVidUnitReadyOff(struct _GPU_DEVICE *Dev, ULONG Unit);
// 一个单元的结论回到"还没有结论"（启动设备与 D0 之后、等着按需上电的单元各一次；别的单元不动）
VOID    RkgVidUnitReadyClear(struct _GPU_DEVICE *Dev, ULONG Unit);

// 运行时电源的开关（实现在 video_hw.c，Parameters\VideoRtpm）：2（缺省）与 0 相同：不报组件；1 报 WDDM 电源组件。
//   三个取值下单元都按需上电；开关只决定组件要不要报给系统（RkgVidRtpmModeEffective）。由 qai.c 的 RkgVidNodesSet
//   在建立组件表之前调一次——组件数与节点表一样在一次启动设备之内不能变，因此回到 D0 不重读。取值不是 0、1、2 或
//   不是 REG_DWORD 时按 2 处理并写一行 W；值不存在按 2、不写日志。
VOID    RkgVidRtpmSwitchRead(struct _GPU_DEVICE *Dev);

// ---- 运行时电源的节点切换（实现在 video_rtpm.c） -----------------------------------------------------------------------
// 工作项与标志的用法见 GPU_VIDEO 里运行时电源一段的说明与 docs\video\platform\runtime-power\design.md。全部 PASSIVE
//   除非另注；链要 CtlLock，下面标"持 CtlLock"的入口由调用点先取。
// RkgVidRtpmInit：启动设备时一次。初始化自旋锁（只一次）、分配工作项（失败写一行 W，之后的请求不排工作项）。
// RkgVidRtpmSuspend：停止设备与 D3 之前，在取 CtlLock 之前调用（工作项要取 CtlLock）：置"停止中"，取消全部空闲
//   计时器并 KeFlushQueuedDpcs（计时器的 DPC 与"停止中"在同一把锁下闭合，此后不会有新的排入），再在锁外每 1 ms
//   读一次"已排队"，上限 1 s。
// RkgVidRtpmResync：下电链与上电链之后清全部 RtpmOff / RtpmHold、各组件 Cur = 0、清请求。任何 IRQL（自旋锁内只改标志）。
// RkgVidRtpmResume：D0 之后清"停止中"并重同步，驱动自管时重新布置空闲计时器。
// RkgVidRtpmUnsuspend：电源循环被拒（没有真正断电）的两条路径调用：只清"停止中"、重排待处理请求，并为仍处于 F0 的组件
//   重新布置空闲计时器，不重同步——保持按需上电下仍在 F1、未上电的组件记账不变。
// RkgVidRtpmFree：停止设备拆除硬件时释放工作项（调用前必须已 Suspend 或从未排过）。
// RkgVidRtpmWantOn：提交发现引擎"由运行时电源关闭"时调用（任何 IRQL）：置本组件的"要打开"、排工作项，并计数与写
//   第一次的行。返回 TRUE = 已受理这次排入；FALSE = 没有组件或正在停止（作业留在队列里，随停止设备清掉）。
// RkgVidRtpmBusy：运行时电源正在切换（RtpmSwitching）、任一引擎被 RtpmHold 扣着或任一视频单元仍在运行时返回 1
//   （按需探测的忙判定）；按需上电下"组件在 F1、单元未运行"返回 0 放行。BusyDetail 另返回是哪个对象：*Comp 组件序、
//   *Node 节点序、*Eng 引擎号（RKG_VID_ENGINE_COUNT = 没有引擎）、*Kind 1 = 正在切换（RtpmSwitching）、2 = 单元仍在
//   运行、3 = 引擎被 RtpmHold 扣着。四个出参都可为 NULL。任何 IRQL
// RkgVidRtpmNodeDown / NodeUp：按组件（节点序）下电与上电，持 CtlLock。上电先给节点的每个引擎置 RtpmHold，全部单元
//   上电之后组件回 F0，再逐个引擎放开并推队列：同一节点的两个引擎一起开始执行。
// RkgVidRtpmKick：有推迟（整卡复位期间要 F0）或新排进来的请求时排一次工作项；RkgVidTdrRestart 末尾调用。
// RkgVidRtpmStopComplete：停止设备停工作项之后调用（不持任何驱动锁）：对每个"完成回调未调"的组件按电源管理状态
//   补调一次或只清标记（RkgRtpmStopPlan）；不动硬件。
// RkgVidRtpmOnDemandArm：启动设备建好节点表与组件表之后、以及每次回到 D0 之后调用（持 CtlLock、PASSIVE）：把每个视频
//   组件的当前 F 状态置 F1、把节点里每个引擎的 RtpmOff 置 1，并清每个单元的上电结论——按需上电的起点因此是"一个单元
//   都没有上电、组件都在 F1"：第一笔作业或第一个视频上下文到达时由 RkgVidRtpmWantOn 把它带回 F0。单元已经在运行时
//   （D0 之前没有断电的路径）跳过，不清它的结论。写一行 I 说明这一次有几个单元等着按需上电。
// RkgVidRtpmIdleStart：启动设备建好组件表之后与回到 D0 之后调用（PASSIVE）：建立每个视频组件的空闲计时器（只第一次）
//   并为每个视频组件布置一次。开关为 1 时空闲由系统判（不建立、不布置）；0 与 2 由驱动自管。
// RkgVidRtpmIdleEdge：作业完成并上报之后、本节点各引擎队列为空且没有作业在执行时调用（vdec.c 的 vidJobPump，不高于
//   DISPATCH）：按 RkgVidRtpmIdleArm 判一次，为 1 时布置本组件的空闲计时器。两引擎节点里任一引擎忙时不布置。
// RkgVidRtpmIdleCancel：提交入队时调用（含 F1 期间的受理，不高于 DISPATCH）：取消本节点的空闲计时器并清"要关闭"。
//   与计时器到期竞争时由工作项自己的判定兜底（那一刻队列不空，按忙拒绝）。
// RkgVidRtpmStateFill：诊断出参（VIDEO_STATE 第 7 版）取数。在运行时电源的自旋锁下把开关、组件数、电源管理状态与
//   每组件的十项拷进 Out；锁内不碰硬件、不分配、不写日志。Out 先整块清零，组件数与段数按当时建出的表，其余为 0。
//   段 0 在开关 GpuRtpm 不为 0 时随后不取锁改填整个 GPU 运行时电源的读数。video_hw.c 的 RkgVidDiagFill（0xE08 的取数，由 escape.c 的 RkgEscVideoState 转交）在填第 7 版的字段时调用。任何 IRQL
// RkgVidSeqQuiet：这一次切换的链要不要省略 D 行诊断日志（不写 D 行）。链里的直接 D 行与执行器的 Quiet 按它跳过，
//   与执行器的 Quiet 同一判据（RkgVidSeqCtxInit 在同样的条件下置 RKG_VID_SEQ_CTX.Quiet）。第 1 次切换仍写 D 行。
// RkgVidSeqSyncPersist：这一次切换的链起点要不要同步写穿磁盘（1 = GpuLogPersist，0 = GpuLogPersistAsync）。
//   只有非运行期路径（RtpmSwitching == 0：冷启动、探针、硬件失败回退与复位）为 1；运行期按需切换一律为 0（含第 1 次
//   F1→F0 / F0→F1），与 RkgVidSeqQuiet 解耦。任何 IRQL
// RkgVidPersistForSeq：序列起点落盘的唯一实现（video_hw.c），按 RkgVidSeqSyncPersist 二选一：运行期按需切换
//   （RtpmSwitching != 0，含该组件第 1 次 F1→F0 / F0→F1）只叫醒落盘线程（GpuLogPersistAsync；同步写穿把每次 F0 拖长
//   约 100 ms），冷启动、探针、失败回退与复位（RkgVidSeqSyncPersist 为 1）照常同步写穿（GpuLogPersist）。D 行是否
//   省略另由 RkgVidSeqQuiet 决定。各单元的上电链、探针与复位在第一笔访问本单元窗口之前调它，不再各写一份判据。
//   PASSIVE_LEVEL（同步写穿那一支要求 PASSIVE；调用点都在持 CtlLock 的上电链、探针与复位里）
// RkgVidUnitOfEngine：引擎号 → 电源单元号（RKG_VID_UNIT_*，实现在 vdec.c，按指针表 vidEngDesc 取各引擎描述的 PwrUnit）；越界返回 RKG_VID_UNIT_COUNT。
VOID    RkgVidRtpmInit(struct _GPU_DEVICE *Dev);
VOID    RkgVidRtpmOnDemandArm(struct _GPU_DEVICE *Dev);
VOID    RkgVidRtpmSuspend(struct _GPU_DEVICE *Dev);
VOID    RkgVidRtpmResync(struct _GPU_DEVICE *Dev);
VOID    RkgVidRtpmResume(struct _GPU_DEVICE *Dev);
VOID    RkgVidRtpmUnsuspend(struct _GPU_DEVICE *Dev);
VOID    RkgVidRtpmFree(struct _GPU_DEVICE *Dev);
BOOLEAN RkgVidRtpmWantOn(struct _GPU_DEVICE *Dev, ULONG Node);
// RkgVidRtpmWantOnOpen：打开视频设备的上下文时调用（ddi.c 的 RkgCreateVideoContext，任何 IRQL）：与 RkgVidRtpmWantOn
//   同样排一次上电，但不计提交数（VIDEO_STATE 的 ArrivedInF1 只数提交）、不写受理行
BOOLEAN RkgVidRtpmWantOnOpen(struct _GPU_DEVICE *Dev, ULONG Node);
ULONG   RkgVidRtpmBusy(struct _GPU_DEVICE *Dev);
ULONG   RkgVidRtpmBusyDetail(struct _GPU_DEVICE *Dev, ULONG *Comp, ULONG *Node, ULONG *Eng, ULONG *Kind);
BOOLEAN RkgVidRtpmNodeDown(struct _GPU_DEVICE *Dev, ULONG Comp);
BOOLEAN RkgVidRtpmNodeUp(struct _GPU_DEVICE *Dev, ULONG Comp);
VOID    RkgVidRtpmKick(struct _GPU_DEVICE *Dev);
VOID    RkgVidRtpmStopComplete(struct _GPU_DEVICE *Dev);
VOID    RkgVidRtpmIdleStart(struct _GPU_DEVICE *Dev);
VOID    RkgVidRtpmIdleEdge(struct _GPU_DEVICE *Dev, ULONG Node);
VOID    RkgVidRtpmIdleCancel(struct _GPU_DEVICE *Dev, ULONG Node);
VOID    RkgVidRtpmStateFill(struct _GPU_DEVICE *Dev, RKG_VID_RTPM_SNAP *Out);
// RkgVidRtpmSysRequest：系统对视频组件 K 的 F 状态请求（rtpm_hub.c 的 F 状态 DDI 核对过入参之后经登记表调用，不高于
//   DISPATCH）：在 RtpmLock 下记目标与"未完成"、排一次工作项，完成回调由工作项在放掉全部锁之后调。工作项没有分配或
//   设备正在停止时不动硬件，在这里同步调一次完成回调（锁外）并写一行 W（同一原因只写第一次）
_IRQL_requires_max_(DISPATCH_LEVEL)
VOID    RkgVidRtpmSysRequest(_In_ struct _GPU_DEVICE *Dev, _In_ ULONG K, _In_ ULONG FState);
// RkgVidRtpmTdrWait：整卡复位的视频一段（rtpm_hub.c 的 RkgRtpmHubTdrQuiesce 经登记表调用，已置 Tdr.Active、取 HwGate
//   独占之前，PASSIVE）：不在切换中时直接返回；否则按 DeadlineUs（GpuNowUs 口径）等 RtpmHub.Quiet[RKG_RTPM_DOM_VID]，
//   到截止时刻仍没结束写一行 E 并返回（复位照常继续）
_IRQL_requires_(PASSIVE_LEVEL)
VOID    RkgVidRtpmTdrWait(_In_ struct _GPU_DEVICE *Dev, _In_ ULONG64 DeadlineUs);
uint32_t RkgVidSeqQuiet(struct _GPU_DEVICE *Dev);
uint32_t RkgVidSeqSyncPersist(struct _GPU_DEVICE *Dev);
_IRQL_requires_(PASSIVE_LEVEL)
VOID    RkgVidPersistForSeq(struct _GPU_DEVICE *Dev);
ULONG   RkgVidUnitOfEngine(ULONG EngIx);

// AV1 的开关与上电链（实现在 video_av1_hw.c，开关的读取在 video_hw.c）：RkgVidSwitchesRead 先读一次
//   Parameters\VideoAv1（vidUnitSwitchRead，取值 2 的写回与刷新在任何提前返回之前完成），AV1 节点按需上电时
//   调 RkgVidAv1LifeUp——AV1 单元的 Enable 为 1 时执行 AV1 的上电链：AV1 上电表（含"能否为 AV1 上电"判定）→ 重读快照
//   做"能否访问 AV1"判定 → 读 swreg0 核对 → swreg1 ← 0 → VSI 打开分页指向设备级空目录 → 清 VSI 的 0x384
//   （打开分页之前残留的中断状态作废）→ 置"AV1 在运行"（经同步例程）。任一步失败只按 RkgVidAv1UpFailPlan 反序
//   关闭 AV1，写一行 E，vdec0 不受影响，设备启动与回到 D0 不因此失败。
//   RkgVidLifeDown 在 vdec0 的下电链之前调 RkgVidAv1LifeDown：清"AV1 在运行"（经同步例程，关闭分页之前）→
//   关闭 VSI 分页 → AV1 的下电表；失败只把 AV1 标为失效，vdec0 的下电链仍然执行。两处都在 PASSIVE_LEVEL、
//   持 CtlLock 下运行
VOID    RkgVidAv1LifeUp(struct _GPU_DEVICE *Dev);
VOID    RkgVidAv1LifeDown(struct _GPU_DEVICE *Dev);

// 编码核 0 的开关与上电、下电链（实现在 video_venc_hw.c，开关的读取在 video_hw.c）：RkgVidSwitchesRead 先读一次
//   Parameters\VideoEnc（vidUnitSwitchRead，取值 2 的写回与刷新在任何提前返回之前完成），编码节点按需上电时
//   调 RkgVidVencLifeUp——四项前置条件（编码核 0 的两块窗口已映射、编码未失效、未在运行、不是只
//   计算变体；混合调度下 HwSch 不再跳过上电）不满足时整条不执行、写一行 W（同一原因只写第一次）；满足时执行：能否为编码单元上电 → 核 0 上电表
//   → 重读快照与"能否访问编码核 0" → 读 0x000 核对 → 0x024、0x020、0x028 三笔 → 软复位 → 两组打开分页
//   （INT_MASK ← 0）→ 读两组的 STATUS、DTE_ADDR 写一行 I → 置"编码在运行" → 两组 INT_MASK ← 3。任一步失败只按
//   已执行的步骤反序关闭编码，写一行 E；vdec0 与 AV1 不受影响，设备启动与回到 D0 不因此失败。四项前置条件都不看
//   vdec0 与 AV1，两者可按需独立上电（编码的上电不经过 PD_VDPU）。
//   RkgVidLifeDown 在 vdec0 与 AV1 的下电链之前调 RkgVidVencLifeDown：两组 INT_MASK ← 0、0x020 ← 0、
//   0x024 ← 0x3FF → 清引擎 2 的队列 → 清"编码在运行" → 两组关闭分页 → 核 0 的下电表；失败只把编码标为失效，
//   vdec0 与 AV1 的下电链仍然执行。两处都在 PASSIVE_LEVEL、持 CtlLock 下运行。核 1 有自己的一条链，见下面
VOID    RkgVidVencLifeUp(struct _GPU_DEVICE *Dev);
VOID    RkgVidVencLifeDown(struct _GPU_DEVICE *Dev);
// 编码核 0 的复位入口（video_venc_hw.c）：屏蔽 → 清"编码在运行" → 软复位（等不到 0x02C 的 bit2 时 CRU 复位）→ 读
//   0x000 核对 → 两组重新打开分页 → 置回标志与两组 INT_MASK ← 3。失败把编码标为失效。调用点是 vid_reset.c 的复位体（经引擎 2 的描述）。
//   Fail 与 Chk 填失败点与判定的拒绝项（可为 NULL）。PASSIVE_LEVEL。
NTSTATUS RkgVidVencReset(struct _GPU_DEVICE *Dev, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk);
// 编码核 0 判死之前停住它的中断（video_venc_hw.c；vdec.c 在整卡复位失败、把编码标为失效之前调用）：与复位入口的
//   前几段相同——窗口与"能否访问编码核 0"判定 → 两组 INT_MASK ← 0、0x020 ← 0、0x024 ← 0x3FF → 经同步例程清"编码
//   在运行"。四笔里有一笔没写进去、或判定不通过时标志保留。标志为假或编码已失效时什么都不做。PASSIVE_LEVEL
VOID     RkgVidVencQuiesce(struct _GPU_DEVICE *Dev);

// 编码核 1 的开关与上电、下电链（实现在 video_venc_hw.c，开关的读取在 video_hw.c 的 vidUnitSwitchRead）：RkgVidSwitchesRead
//   读一次 Parameters\VideoEnc1（取值 2 的写回与刷新在任何提前返回之前完成），在 RkgVidVencLifeUp 之后调
//   RkgVidVenc1LifeUp——四项前置条件（编码核 0 的上电链已完成、核 1 的两块窗口已映射、核 1 未失效、未在运行）不满足时
//   整条不执行、写一行 W（同一原因只写第一次）；满足时执行：能否为编码核 1 上电 → 核 1 的上电表 → 重读快照与
//   "能否访问编码核 1" → 读 0x000 核对 → 复位入口（软复位、等不到就绪时 CRU 复位、读 ID 与两组打开分页）→ 读两组的
//   STATUS、DTE_ADDR 写一行 I → 置"编码核 1 在运行" → 两组 INT_MASK ← 3。任一步失败只按已执行的步骤反序关闭核 1、
//   写一行 E，编码核 0 与 vdec0、AV1 不受影响，设备启动与回到 D0 不因此失败。
//   RkgVidLifeDown 在 RkgVidVencLifeDown 之前调 RkgVidVenc1LifeDown（核 1 的链接门控挂在核 0 的时钟下）：两组
//   INT_MASK ← 0 → 清引擎 4 的队列（清掉了已启动的队首或引擎 4 还有扣留时先复位核 1，复位之后重写这四笔屏蔽）→
//   清"编码核 1 在运行" → 两组关闭分页 → 还引擎 4 的扣留 → 核 1 的下电表；失败只把核 1 标为失效，核 0 的下电链仍然
//   执行。
//   两处都在 PASSIVE_LEVEL、持 CtlLock 下运行。核 1 是编码节点的第二引擎（引擎描述与作业判定在 vdec.c），链里的
//   RkgVidRstInit 按引擎 4 建立它的计时器、DPC 与复位工作项
VOID    RkgVidVenc1LifeUp(struct _GPU_DEVICE *Dev);
VOID    RkgVidVenc1LifeDown(struct _GPU_DEVICE *Dev);
// 编码核 1 的复位入口（video_venc_hw.c）：与 RkgVidVencReset 同一套次序，换核 1 的窗口、单元与两组 IOMMU，CRU 复位
//   拉 SOFTRST_CON(48)。调用点是编码核 1 的上电链与接入后的引擎复位体。失败把核 1 标为失效，本次加载期间不再为
//   它上电，也不读写核 1 窗口与它的 IOMMU 组窗口。Fail 与 Chk 填失败点与判定拒绝项（可为 NULL）。PASSIVE_LEVEL
NTSTATUS RkgVidVenc1Reset(struct _GPU_DEVICE *Dev, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk);

// vdec1 的开关与上电、下电链（实现在 video_vdec1_hw.c，开关的读取在 video_hw.c）：RkgVidSwitchesRead 先读一次
//   Parameters\VideoDec1（vidUnitSwitchRead，取值 2 的写回与刷新在任何提前返回之前完成），同一节点的主引擎 vdec0 的链之后
//   调 RkgVidVdec1LifeUp——前置条件（资源表里有 vdec1 的两路中断、vdec1 窗口已映射、未失效、未在运行）不满足时
//   整条不执行、写一行 W（同一原因只写第一次）；满足时执行：取公共段引用（RkgVidVdpuGet，掩码为 0 时公共段单独
//   上电）→ 重读快照与"能否为 vdec1 上电"判定（不通过时放引用，写一行 E，结束）→ vdec1 上电表 → 重读快照与
//   "能否访问 vdec1" → 读 ID 核对不为 0 与 0xFFFFFFFF → 复位入口（软复位，等不到就绪时 CRU 复位，读 ID 核对，
//   两组打开分页指向设备级空页目录）→ 写一行 I → 置"vdec1 在运行" → 两组 INT_MASK ← 3。任一步失败只按已执行的
//   步骤反序关闭 vdec1 并放公共段，写一行 E；vdec0、AV1 与编码不受影响，设备启动与回到 D0 不因此失败。
//   上电链在置"vdec1 在运行"之后、打开屏蔽之前调 RkgVidRstInit 建立引擎 3 的超时定时器与复位工作项。
//   RkgVidLifeDown 在 vdec0 与 AV1 的下电链之前调 RkgVidVdec1LifeDown，次序与 vdec0 的下电链相同：RkgVidRstDone
//   停引擎 3 的那一套（在"在运行"的判断之前）→ 两组 INT_MASK ← 0 → 清"vdec1 在运行" → 停单元
//   （RkgVidEngPowerDownStop，返回 RKG_VID_DOWN_FAIL 时不关分页、不下电、不放公共段）→ 两组关闭分页 → 还引擎 3 的
//   扣留（RkgVidShadReleaseHeldEng）→ vdec1 下电表 → 放公共段引用；失败只把 vdec1 标为失效，vdec0 与 AV1 的下电链
//   仍然执行。
//   两处都在 PASSIVE_LEVEL、持 CtlLock 下运行。失败都不传给启动设备；vdec1 是节点 1 的第二引擎（VID-ENG-MCORE），
//   不上报自己的节点
VOID    RkgVidVdec1LifeUp(struct _GPU_DEVICE *Dev);
VOID    RkgVidVdec1LifeDown(struct _GPU_DEVICE *Dev);
// vdec1 的复位入口（video_venc 核的 RkgVidVencReset 的同位）：软复位 → 按 RkgVidVdec1ResetPlan（video_calc.h）决定
//   是否按 video_vdec1_calc.h 的 CRU 复位表拉住再撤销 SOFTRST_CON(41) 的五根：Mode 为 RKG_VID_VDEC1_RST_UP（上电链、
//   探测模式 2）时只在等不到 0x480 的 bit9 时拉，为 RKG_VID_VDEC1_RST_ERROR（引擎复位体）时一律拉 → 读 ID 核对不为
//   0 与 0xFFFFFFFF → 已打开分页的组关闭、两组重新打开分页指向设备级空页目录（打开的第 6 子步写 INT_MASK ← 0）。
//   失败把 vdec1 标为失效，本次加载期间不再为它上电；分页关不掉的那一支返回后分页状态不明，调用者不下电、也不放
//   公共段（RkgVidVdec1LifeUp 与探测体按 RKG_VID_MMU_BROKEN 那一支处理）。不做"能否访问 vdec1"判定与中断屏蔽：调用者
//   （vdec1 的上电链、探测模式 2 与引擎复位体）已经判定过并自管屏蔽，与 vdec0 的三个入口同一约定。Done 填完成的
//   复位（RKG_VID_VDEC1_DONE_SOFT、RKG_VID_VDEC1_DONE_CRU 的组合；可为 NULL，失败返回时也填已完成的部分），Stage 填
//   内部失败段（video_vdec1_hw.c 的 VID_DEC1_RST_*；可为 NULL），Fail 填失败点（可为 NULL）。PASSIVE_LEVEL、调用者持
//   CtlLock。
NTSTATUS RkgVidVdec1Reset(struct _GPU_DEVICE *Dev, uint32_t Mode, uint32_t *Done, uint32_t *Stage,
                          RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk);
// 设备级空页目录的物理地址（第 2 版编码，video_hw.c）：vdec0 与编码核共用同一张，第一次需要时分配。*Dte 为 0 时按
//   分配状态返回（STATUS_INSUFFICIENT_RESOURCES 或 STATUS_UNSUCCESSFUL）。PASSIVE_LEVEL
NTSTATUS RkgVidMmuDirDte(struct _GPU_DEVICE *Dev, uint32_t *Dte);


// AV1 的复位（docs\video\platform\reset\design.md 的 AV1 一节；video_av1_hw.c）。次序："能否访问 AV1"判定
//   （重读快照，不通过时不写任何寄存器）→ 进入时"AV1 在运行"为真则经同步例程清标志 → 复位表（第 2～4 步失败
//   时表内先撤销复位线一次）→ 读 swreg0 核对 → swreg1 ← 0 → VSI 关闭分页 → 打开分页指向设备级空目录 → 清 VSI
//   的 0x384 → 进入时标志为真且全部成功时置回。复位表、swreg0 核对与 VSI 打开分页失败把 AV1 标为失效并
//   保持标志为假（ISR 不再读两块窗口）；设备级空 VSI 目录的表页分配失败不标失效（主机的资源问题）。复位失败
//   不反序下电。调用点：vid_reset.c 的复位体 vidRecoverRun 经引擎 1 的描述调用（单引擎复位、作业超时、整卡复位与慢复位
//   都经由它；整卡复位那一支不持 CtlLock，独占由整卡复位的 HwGate 保证）、探测单元 2 的模式 2（持 CtlLock，进入时标志为假
//   则全程不置标志）。PASSIVE_LEVEL。Fail 填复位表或 VSI 打开分页的失败步、Chk 填"能否访问
//   AV1"判定的拒绝项（探测把失败点填进 Escape 出参），都可为 NULL。返回值：
//   STATUS_SUCCESS                复位与 VSI 分页的重新打开完成（Av1RstCount 加一）
//   STATUS_DEVICE_NOT_READY       窗口没有映射齐，或"能否访问 AV1"判定不通过（不写任何寄存器，AV1 的 State 不动）
//   STATUS_IO_DEVICE_ERROR        复位表失败、swreg0 核对不通过或 VSI 打开分页失败；AV1 已标为失效
//   <分配器的返回值>              设备级空 VSI 目录的表页分配失败（AV1 的 State 不动）
NTSTATUS RkgVidAv1Reset(struct _GPU_DEVICE *Dev, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk);


// 视频单元的三张次序表与两个分派入口（video_hw.c 的"单元次序表"一节；表项是单元号 RKG_VID_UNIT_*）：
//   RkgVidIsrOrder：hw.c 的 RkgDxgkInterruptRoutine 在显示分支之后、HwOn 判断之前调 RkgVidIsrAll，它按这张表依次调各
//     单元描述的 Isr，每个都调、不因前面已认领而短路（各分支自己清自己的电平源），任一认领即返回 TRUE；
//   RkgVidDpcOrder：hw.c 的 RkgDxgkDpcRoutine 在 RkgDispDpc 之后调 RkgVidDpcAll，它先调 vdec.c 的 RkgVidJobDpc（取走
//     待处理位、判作业），再按这张表调各单元描述的 Dpc；
//   RkgVidDownOrder：RkgVidLifeDown 按这张表调各单元描述的 LifeDown，表项 RKG_VID_ORDER_RST_STOP 处停引擎 0、1 的
//     超时定时器与复位工作项（vid_reset.c 的 RkgVidRstDone），vdec0 的下电是 RkgVidLifeDown 的尾段、不进表。
//   次序与理由逐项写在 video_hw.c 的表旁。表导出给 kshim 的黄金清单用例按 RKG_VID_*_ORDER_COUNT 遍历；声明不写长度：
//   定义的长度由初始化器决定，video_hw.c 用 sizeof 与项数宏互相核对（声明若写了长度，定义少写一项时编译器补 0，
//   sizeof 断言拦不住）
#define RKG_VID_ISR_ORDER_COUNT  11u
#define RKG_VID_DPC_ORDER_COUNT   7u
#define RKG_VID_DOWN_ORDER_COUNT 10u
#define RKG_VID_ORDER_RST_STOP   0xFFu   // RkgVidDownOrder 的一项：停引擎 0、1 的超时定时器与复位工作项（RkgVidRstDone）
extern const uint8_t RkgVidIsrOrder[];    // 项数 RKG_VID_ISR_ORDER_COUNT（video_hw.c 用静态断言核对）
extern const uint8_t RkgVidDpcOrder[];    // 项数 RKG_VID_DPC_ORDER_COUNT
extern const uint8_t RkgVidDownOrder[];   // 项数 RKG_VID_DOWN_ORDER_COUNT
BOOLEAN RkgVidIsrAll(struct _GPU_DEVICE *Dev);   // DIRQL：hw.c 的 ISR 在显示分支之后、HwOn 判断之前调
VOID    RkgVidDpcAll(struct _GPU_DEVICE *Dev);   // DISPATCH：hw.c 的 DPC 在 RkgDispDpc 之后调

// 视频的两路中断（docs\video\platform\interrupts\design.md）。由 video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经
// 单元描述的 Isr 槽调用 RkgVidIsr（排第一），RkgVidDpcAll 按 RkgVidDpcOrder 经 Dpc 槽调用 RkgVidDpc（排在
// RkgVidJobDpc 之后、各单元的 DPC 之前）。
// RkgVidIsr 在"视频在运行"为假或窗口没有映射时立即返回 FALSE，一笔视频寄存器都不读；认领时读 vdec0 的 function 段
// 0x380 与两组的 INT_STATUS、按 rk_iommu_irq 的顺序清源、把读数用原子操作并进待处理位，然后排 DPC 并返回 TRUE。
// RkgVidDpc 在 DISPATCH 执行：取走待处理位，解码并按原因写日志与计数，同一原因只写第一次。两处都不访问 PMU 与
// CRU，日志行见 interrupts/testing.md。
BOOLEAN RkgVidIsr(struct _GPU_DEVICE *Dev);
VOID    RkgVidDpc(struct _GPU_DEVICE *Dev);

// AV1 的两路中断（VDPU981 的 SPI 108 与 VSI 的 SPI 109；interrupts/design.md 的 AV1 一节）。由 video_hw.c 的
//   RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidAv1Isr，排在 RkgVidIsr 之后；RkgVidDpcAll 按
//   RkgVidDpcOrder 经 Dpc 槽调用 RkgVidAv1Dpc，排在 RkgVidDpc 之后。
//   RkgVidAv1Isr 在"AV1 在运行"为假或两块窗口没有映射齐时立即返回 FALSE，
//   一笔寄存器都不读；认领时读 swreg1（bit8 或 bit12～bit18 任一为 1 时认领，写 swreg1 ← 0 清源）与 VSI 的
//   0x384（& 7 非 0 时读 0x380 记故障 IOVA、写 0x384 ← 0），把读数用原子操作并进待处理位，然后排 DPC 并返回
//   TRUE。RkgVidAv1Dpc 在 DISPATCH 执行：取走待处理位，按 video_av1_calc.h 的解码表写日志与计数，同一原因只写
//   第一次，最后调用 RkgVidAv1JobDpc 把同一份位交给按引擎的判定（判定、上报与启动下一个作业）。两处都不访问 PMU
//   与 CRU，日志行见 diagnostics/reference.md。
BOOLEAN RkgVidAv1Isr(struct _GPU_DEVICE *Dev);
VOID    RkgVidAv1Dpc(struct _GPU_DEVICE *Dev);


// 编码核 0 的三路中断（编码核 SPI 101、它的 IOMMU 组 0/1 SPI 99/100；interrupts/design.md 的编码核一节）。
//   由 video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidVencIsr，排在 RkgVidAv1Isr 之后；
//   RkgVidDpcAll 按 RkgVidDpcOrder 经 Dpc 槽调用 RkgVidVencDpc，排在 RkgVidAv1Dpc 之后。
//   RkgVidVencIsr 在"编码在运行"为假或该核的两块窗口没有映射齐
//   时立即返回 FALSE，一笔寄存器都不读；认领时读 0x02C（非 0 即认领），写 0x028 ← 读数清源，bit8 置起时写
//   0x024 ← 0x100（屏蔽看门狗，防中断风暴），再逐组读 INT_STATUS 与页错误的地址、状态并按第 2 版的顺序清源
//   （与 vdec0 同一个函数 RkgVidMmuIsrGroup，基址换成编码组），把读数用原子操作并进待处理位，然后排 DPC 并返回
//   TRUE。RkgVidVencDpc 在 DISPATCH 执行：取走待处理位，按 video_venc_calc.h 的解码表写日志与计数，同一原因只写
//   第一次。两处都不访问 PMU 与 CRU，日志行见 diagnostics/reference.md。
BOOLEAN RkgVidVencIsr(struct _GPU_DEVICE *Dev);
VOID    RkgVidVencDpc(struct _GPU_DEVICE *Dev);

// vdec1 的两路中断（vdec1 的解码核 SPI 97 与它的 IOMMU SPI 98；interrupts/design.md 的 vdec1 一节）。
//   由 video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidVdec1Isr，排在编码核 1 的
//   RkgVidVenc1Isr 之后。
//   RkgVidVdec1Isr 在"vdec1 在运行"为假或窗口没有映射时立即返回 FALSE，一笔寄存器都不读；
//   认领时读 vdec1 的 0x480（非 0 即认领，写 0 清源撤电平线）与两组的 INT_STATUS，
//   按 vdec0 的同一顺序清源（与 vdec0 同一个函数 RkgVidMmuIsrGroup，窗口换成 vdec1 的），把读数用原子操作并进
//   待处理位，然后排 DPC 并返回 TRUE。DPC 一侧没有 vdec1 自己的入口：待处理位只由 vdec.c 的 RkgVidJobDpc 取走
//   （RkgVidDpcAll 在各单元的 DPC 之前调它；vdec1 描述的 Dpc 槽为 NULL，不在 RkgVidDpcOrder 里），
//   交给引擎 3 的作业判定（vidJobDpcRun），随后按 vdec0 的同一张解码表
//   （RkgVidVdec0StBits，同一 IP 位义相同）写日志与计数，同一原因只写第一次。取走之后才到的位留到下一次 DPC
//   （ISR 每次认领都排 DPC）。两处都不访问 PMU 与 CRU，日志行见 diagnostics/reference.md。
BOOLEAN RkgVidVdec1Isr(struct _GPU_DEVICE *Dev);

// VDPU121 的开关与上电、下电链（实现在 video_v121_hw.c，开关的读取在 video_hw.c）：RkgVidSwitchesRead 先读一次
//   Parameters\VideoLegacy（vidUnitSwitchRead，取值 2 的写回与刷新在任何提前返回之前完成），VDPU121 节点按需上电时
//   调 RkgVidV121LifeUp——前置条件不满足时整条不执行：资源表的视频中断不少于 RKG_VID_IRQ_RES_VDPU121 路、VDPU121 窗口
//   已映射、未失效三项各写一行 W（同一原因只写第一次），已在运行（重复的 D0）静默返回、不写日志（与 vdec1 相同）；满足时
//   执行：取公共段引用（RkgVidVdpuGet，掩码为 0 时公共段
//   单独上电）→ 重读快照与"能否为 VDPU121 上电"
//   判定（不通过时放引用、写一行 E、结束）→ 取低速段（RkgVidVdpuLowGet）→ VDPU121 上电表 → 重读快照与"能否访问
//   VDPU121" → 通路核对表 → 软复位（等不到时 CRU 复位）→ 关闭已打开的分页、强制复位并打开一组分页 → 写一行 I → 置
//   "VDPU121 在运行" → 一组 INT_MASK 打开页错误与总线错两位。任一步失败只按已执行的步骤反序关闭 VDPU121、放低速段、
//   放公共段，写一行 E；vdec0、AV1、vdec1 与编码不受影响，设备启动与回到 D0 不因此失败。
//   RkgVidLifeDown 在 vdec1 与 vdec0 的下电链之前调 RkgVidV121LifeDown（上电的反序）：一组 INT_MASK ← 0 → 清"VDPU121
//   在运行" → 关闭一组分页 → 下电表 → RkgVidVdpuLowPut → RkgVidVdpuPut；失败只把 VDPU121 标为失效，其余下电链仍然
//   执行。两处都在 PASSIVE_LEVEL、持 CtlLock 下运行
VOID    RkgVidV121LifeUp(struct _GPU_DEVICE *Dev);
VOID    RkgVidV121LifeDown(struct _GPU_DEVICE *Dev);
// VDPU121 的复位入口（video_v121_hw.c）：软复位表（等不到 `0x4E8` 归 0 时按 CRU 复位表拉住再撤销 `SOFTRST_CON(44)` 的
//   `A_VPU`、`H_VPU`）→ 通路核对表（读 `0x4DC` 不为全 1）→ 已打开分页的一组先关闭 → 强制复位并重新打开一组分页指向
//   设备级空页目录（打开的第 6 子步写 INT_MASK ← 0）。失败把 VDPU121 标为失效，本次加载期间不再为它上电；分页关不掉
//   的那一支返回后分页状态不明，调用者不下电、也不放两段引用。不做"能否访问 VDPU121"判定与中断屏蔽：调用者（接入后
//   的引擎复位体）已经判定过并自管屏蔽，与 vdec0、vdec1 的复位入口同一约定。上电链不调用本函数，第 7、8 步内联执行同样
//   的四张表。Stage 填内部失败段（2 CRU 复位、
//   3 通路核对、4 关闭或打开分页、5 关闭分页失败；软复位的失败转 CRU 复位，不单独返回；可为 NULL），Fail 填失败点
//   （可为 NULL）。PASSIVE_LEVEL、调用者持 CtlLock
NTSTATUS RkgVidV121Reset(struct _GPU_DEVICE *Dev, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk);
// VDPU121 复位之后的一笔屏蔽补写（引擎描述的 MaskOn）：一组 INT_MASK ← 页错误与总线错两位，写后读回核对。复位入口
//   重新打开分页时把这一组写成 0，复位体的第 3 步用它写回。VDPU121 不在运行或窗口没有映射时不写，回
//   STATUS_DEVICE_NOT_READY；读回不符返回 STATUS_IO_DEVICE_ERROR。PASSIVE_LEVEL、调用者持 CtlLock（复位体）
NTSTATUS RkgVidV121MaskOn(struct _GPU_DEVICE *Dev);
// VDPU121 的两路中断（解码核 SPI 119、它的 IOMMU SPI 118；interrupts/design.md 的 VDPU121 一节）。由 video_hw.c 的
//   RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidV121Isr，排在 RkgVidVdec1Isr 之后；RkgVidDpcAll 按
//   RkgVidDpcOrder 经 Dpc 槽调用 RkgVidV121Dpc，排在 RkgVidVenc1Dpc 之后。
//   RkgVidV121Isr 在"VDPU121 在运行"为假或窗口没有映射时立即返回
//   FALSE，一笔寄存器都不读；认领时读 `0x4DC`，bit0 为 0 时不认领，否则写 `0x4DC` ← 0 与 `0x4E4` ← `0x10`（厂商在
//   中断里关解码时钟），再读一组 INT_STATUS 并按第 2 版的顺序清源（与 vdec0 同一个函数 RkgVidMmuIsrGroup，组基址
//   0x800），把读数用原子操作并进待处理位，排 DPC 并返回 TRUE。RkgVidV121Dpc 在 DISPATCH 执行：待处理位的取走与
//   作业判定在 vdec.c 的 RkgVidJobDpc 末尾（vidV121JobDpc），它交接给引擎 5 的 VidJobTakeVdec0 / VidJobTakeMmu[0]；
//   本函数只对交接来的那一份按八项解码表写日志与计数，同一原因只写第一次
BOOLEAN RkgVidV121Isr(struct _GPU_DEVICE *Dev);
VOID    RkgVidV121Dpc(struct _GPU_DEVICE *Dev);

// rkjpegd 的开关与上电、下电链（实现在 video_jpgd_hw.c，开关的读取在 video_hw.c）：RkgVidSwitchesRead 先读一次
//   Parameters\VideoJpeg（vidUnitSwitchRead，取值 2 的写回与刷新在任何提前返回之前完成），rkjpegd 节点按需上电时
//   调 RkgVidJpgdLifeUp。前置条件不满足时整条不执行：资源表的视频中断少于
//   RKG_VID_IRQ_RES_JPEGD 路（没有 rkjpegd 的一对）、rkjpegd 窗口没有映射、状态为"失效"三项各写一行 W（同一原因只写
//   第一次），已在运行（重复的 D0）静默返回；满足时执行：取公共段引用（RkgVidVdpuGet，掩码为 0 时公共段单独上电）→
//   重读快照与"能否为 rkjpegd 上电"判定（不通过时放引用、写一行 E、结束）→ rkjpegd 上电表 → 重读快照与"能否访问
//   rkjpegd" → 通路核对（读产品号 0x000 交给 RkgVidJpgdIdOk）→ 软复位（等不到位 14 时按 CRU 复位表）→ 关闭已打开的
//   分页、强制复位并打开一组分页 → 写一行 I → 置"rkjpegd 在运行" → 一组 INT_MASK 打开页错误与总线错两位。任一步
//   失败只按已执行的步骤反序关闭 rkjpegd 并放公共段，写一行 E；vdec0、AV1、vdec1、VDPU121 与编码不受影响，设备启动
//   与回到 D0 不因此失败。
//   RkgVidLifeDown 排在下电链的最前（VDPU121、vdec1、vdec0 之前，上电的反序）：一组 INT_MASK ← 0 → 清"rkjpegd
//   在运行" → 关闭一组分页 → 下电表 → RkgVidVdpuPut；失败只把 rkjpegd 标为失效，其余下电链仍然执行。两处都在
//   PASSIVE_LEVEL、持 CtlLock 下运行。rkjpegd 不以 vdec0 在运行为前提
VOID    RkgVidJpgdLifeUp(struct _GPU_DEVICE *Dev);
VOID    RkgVidJpgdLifeDown(struct _GPU_DEVICE *Dev);
// rkjpegd 的复位入口（video_jpgd_hw.c）：软复位表（等不到 0x004 的 bit14 时按 CRU 复位表拉住再撤销 SOFTRST_CON(45) 的
//   A_JPEG_DECODER、H_JPEG_DECODER）→ 通路核对（读 0x000 的产品号）→ 已打开分页的一组先关闭 → 强制复位并重新打开一组
//   分页指向设备级空页目录（打开的第 6 子步写 INT_MASK ← 0）。失败把 rkjpegd 标为失效，本次加载期间不再为它上电；
//   分页关不掉的那一支返回后分页状态不明，调用者不下电、也不放公共段。不做"能否访问 rkjpegd"判定与中断屏蔽：调用者
//   （接入后的引擎复位体）已经判定过并自管屏蔽，与 vdec0、vdec1、VDPU121 的复位入口同一约定。上电链不调用本函数。
//   Stage 填内部失败段（2 CRU 复位、3 通路核对、4 打开分页、5 关闭分页失败；可为 NULL），Fail 填失败点（可为 NULL）。
//   调用者持 CtlLock、PASSIVE_LEVEL
NTSTATUS RkgVidJpgdReset(struct _GPU_DEVICE *Dev, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk);
// rkjpegd 复位之后的一笔屏蔽补写（引擎描述的 MaskOn）：一组 INT_MASK ← 页错误与总线错两位，写后读回核对。复位入口
//   重新打开分页时把这一组写成 0，复位体的第 3 步用它写回。rkjpegd 不在运行或窗口没有映射时不写，回
//   STATUS_DEVICE_NOT_READY；读回不符返回 STATUS_IO_DEVICE_ERROR。PASSIVE_LEVEL、调用者持 CtlLock（复位体）
NTSTATUS RkgVidJpgdMaskOn(struct _GPU_DEVICE *Dev);
// rkjpegd 的引擎回调（引擎描述在 vdec.c）：窗口给出 0xFDB90000 的映射（"在运行"为假时窗口可能已断电，启动作业的
//   第一道判定先看它）；切换页目录用一组 IOMMU 的 Bank（RkgVidMmuBankJpgd，组 0 在 +0x480），执行器上下文置 Quiet
//   ——启动作业可能在 DPC 里（DISPATCH），不写逐笔 D 行、不落盘，切换表不含强制复位。DirPa 是第 2 版影子目录的物理
//   地址，DteOut 给调用者的日志与读回核对用
volatile UCHAR *RkgVidJpgdWindow(struct _GPU_DEVICE *Dev);
uint32_t RkgVidJpgdSwitch(struct _GPU_DEVICE *Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out);
// rkjpegd 的作业后软复位（引擎描述的 JobSoftReset）：判为完成且状态读数里 bit14 为 0 时，DPC 在出队与启动下一个作业
//   之前调用。执行器上下文置 Quiet，只用 READ/WRITE_REGISTER_ULONG 与 KeStallExecutionProcessor，轮询上限
//   RKG_VID_JPGD_RST_POLLS（100 次、每次 1 µs）；只做软复位，不拉 CRU 的复位线、不重开分页。失败写一行 E 并回
//   STATUS_IO_DEVICE_ERROR（调用者据此报完成并按引擎错误排复位），成功只在第一次写一行 I。rkjpegd 不在运行或窗口
//   没有映射时返回 STATUS_DEVICE_NOT_READY、一笔寄存器都不写。调用者持本引擎的 VidJobLock、DISPATCH
NTSTATUS RkgVidJpgdJobSoftReset(struct _GPU_DEVICE *Dev);
// rkjpegd 的两路中断（解码核 SPI 129、它的 IOMMU SPI 130；interrupts/design.md 的 rkjpegd 一节）。由 video_hw.c 的
//   RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidJpgdIsr，排在 RkgVidV121Isr 之后；RkgVidDpcAll 按
//   RkgVidDpcOrder 经 Dpc 槽调用 RkgVidJpgdDpc，排在 RkgVidV121Dpc 之后。
//   RkgVidJpgdIsr 在"rkjpegd 在运行"为假或窗口没有映射时立即返回
//   FALSE，一笔寄存器都不读；认领时读 0x004，bit6（原始中断）为 0 时不认领，否则写 0x004 ← 0（产品号小于
//   0xdb1f0006 的单元只写这一笔，不写厂商对 VPU720 另写的清除掩码），再读一组 INT_STATUS 并按第 2 版的顺序清源
//   （与 vdec0 同一个函数 RkgVidMmuIsrGroup，组基址 0x480），把读数用原子操作并进待处理位，排 DPC 并返回 TRUE。
//   RkgVidJpgdDpc 在 DISPATCH 执行：待处理位的取走与作业判定在 vdec.c 的 RkgVidJobDpc 末尾（vidJpgdJobDpc），它交接给
//   引擎 6 的 VidJobTakeVdec0 / VidJobTakeMmu[0]；本函数只计交接来的那一份（0x004 的待处理字与一组 INT_STATUS 按页
//   错误读、页错误写、总线读错误计数），同一原因只写第一次
BOOLEAN RkgVidJpgdIsr(struct _GPU_DEVICE *Dev);
VOID    RkgVidJpgdDpc(struct _GPU_DEVICE *Dev);

// VEPU121 四核的开关与上电、下电链（实现在 video_jpege_hw.c，开关的读取在 video_hw.c）：RkgVidSwitchesRead 先读一次
//   Parameters\VideoJpege（vidUnitSwitchRead，取值 2 的写回与刷新在任何提前返回之前完成），并按掩码
//   Parameters\VideoJpegeCores 选出核 0～3，各核在所在节点按需上电时依次上电：
//   每核取公共段引用（RkgVidVdpuGet，掩码为 0 时公共段单独上电）→ 重读快照与"能否为核 n 上电"判定（不通过时放引用、
//   写一行 E、结束）→ 取低速段（RkgVidVdpuLowGet）→ 本核上电表 → 重读快照与"能否访问核 n" → 通路核对表 →
//   `0x1B4` ← `0x00000200` → 关闭已打开的分页、强制复位并打开一组分页 → 写一行 I → 置"在运行" → 建引擎的超时定时器
//   与复位工作项（RkgVidRstInit，引擎 7～10，与下电链开头的 RkgVidRstDone 成对）→ 一组 INT_MASK 打开页错误与总线错
//   两位。任一步失败只按已执行的步骤反序关闭本核、放低速段、放公共段，写一行 E；其余三核与别的单元不受影响。下电由 ChainDown 与整设备下电的
//   RkgVidLifeDown 在最前调（核 3～0，上电的反序）：停引擎的超时定时器与复位工作项（RkgVidRstDone，在"在运行"的判断
//   之前）→ 屏蔽 → 清"在运行" → 关闭一组分页 → 本核下电表 → RkgVidVdpuLowPut → RkgVidVdpuPut。两处都在
//   PASSIVE_LEVEL、持 CtlLock 下运行
VOID    RkgVidJpegeLifeDown(struct _GPU_DEVICE *Dev);
// VEPU121 一个核的复位入口（video_jpege_hw.c）：CRU 复位表（`0x19C` ← 0、拉住与撤销本核的两根复位线、`0x1B4` ←
//   `0x00000200`）→ 通路核对表（读 `0x1B4` 不为全 1）→ 已打开分页的一组先关闭 → 强制复位并重新打开一组分页指向
//   设备级空页目录（打开的第 6 子步写 INT_MASK ← 0）。失败把该核标为失效（设备级空页目录分配失败不标），本次加载
//   期间不再为它上电；分页关不掉的那一支返回后分页状态不明，调用者不下电、也不放两段引用。不做"能否访问核 n"判定
//   与中断屏蔽：调用者（接入后的引擎复位体）已经判定过并自管屏蔽，与 vdec0、vdec1、VDPU121、rkjpegd 的复位入口
//   同一约定。只复位本核，其余三核与 VDPU121、rkjpegd 不受影响。Stage 填内部失败段（可为 NULL），Fail 填失败点
//   （可为 NULL）。PASSIVE_LEVEL、调用者持 CtlLock（整卡复位那一条持 HwGate）
NTSTATUS RkgVidJpegeReset(struct _GPU_DEVICE *Dev, uint32_t Core, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail,
                          RKG_VID_CHK *Chk);
// VEPU121 四核的八路中断（四核 SPI 122/124/126/128 与各自 IOMMU 的 SPI 121/123/125/127；interrupts/design.md 的
//   VEPU121 一节）。由 video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经核 0 描述的 Isr 槽调用 RkgVidJpegeIsr（只调一次，
//   核 1～3 的槽为 NULL），排在 RkgVidJpgdIsr 之后；RkgVidDpcAll 按 RkgVidDpcOrder 经核 0 描述的 Dpc 槽调用
//   RkgVidJpegeDpc，排在 RkgVidJpgdDpc 之后、表的最后。RkgVidJpegeIsr 按核号的表循环四核：
//   核 n 的"在运行"为假时跳过、不读它的窗口；为真时读 `0x1B4`，bit0（原状态）为 0 时不认领，为 1 时写 `0x1B4` ← 0
//   并把读数并进该核的待处理位；再读该核一组 INT_STATUS，按 vdec0 的同一顺序清源（与 vdec0 同一个函数
//   RkgVidMmuIsrGroup，组基址 0x800）。两处都没有认领时返回 FALSE。RkgVidJpegeDpc 在 DISPATCH 执行：四核待处理位的
//   取走与作业判定在 vdec.c 的 RkgVidJobDpc 末尾（vidJpegeJobDpc），它交接给引擎 7～10 各自的 VidJobTakeVdec0 /
//   VidJobTakeMmu[0]；本函数只计交接来的那一份（每核 0x1B4 的待处理字与一组 INT_STATUS 按页错误读、页错误写、
//   总线读错误计数），同一原因只写第一次
BOOLEAN RkgVidJpegeIsr(struct _GPU_DEVICE *Dev);
VOID    RkgVidJpegeDpc(struct _GPU_DEVICE *Dev);
// VEPU121 四核的引擎回调（video_jpege_hw.c 按核号生成四份，核号是唯一的差别；video_jpege_hw.c 末尾的引擎描述 RkgVidEngDescJpege0～3 引用）。
//   Window 在本核"在运行"为假或窗口没有映射时返回 NULL（启动作业的第一道判定不写任何寄存器，与编码核 0 的同一做法），
//   其余时刻回本核的寄存器组基址（窗口基址 + 核号 × 0x4000）；SwitchDir 用本核的一组 Bank 切换页目录（第 2 版，
//   RkgVidMmuSwitchRunBank，执行体 RkgVidSeqCbCru、上下文 Quiet——启动可能在 DPC 里，不写逐笔 D 行）；MaskOn 是复位体
//   重新打开分页之后的屏蔽补写（本核一组 INT_MASK ← 页错误与总线错两位，每笔读回核对，本核不在运行或窗口没有映射时
//   一笔都不写，返回 STATUS_DEVICE_NOT_READY）
volatile UCHAR *RkgVidJpege0Window(struct _GPU_DEVICE *Dev);
volatile UCHAR *RkgVidJpege1Window(struct _GPU_DEVICE *Dev);
volatile UCHAR *RkgVidJpege2Window(struct _GPU_DEVICE *Dev);
volatile UCHAR *RkgVidJpege3Window(struct _GPU_DEVICE *Dev);
uint32_t RkgVidJpege0Switch(struct _GPU_DEVICE *Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out);
uint32_t RkgVidJpege1Switch(struct _GPU_DEVICE *Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out);
uint32_t RkgVidJpege2Switch(struct _GPU_DEVICE *Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out);
uint32_t RkgVidJpege3Switch(struct _GPU_DEVICE *Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out);
NTSTATUS RkgVidJpege0MaskOn(struct _GPU_DEVICE *Dev);
NTSTATUS RkgVidJpege1MaskOn(struct _GPU_DEVICE *Dev);
NTSTATUS RkgVidJpege2MaskOn(struct _GPU_DEVICE *Dev);
NTSTATUS RkgVidJpege3MaskOn(struct _GPU_DEVICE *Dev);
// VEPU121 的结果读回（video_jpege_hw.c；四个引擎描述的 EncSnap 与非 DPC 路径的 ResultPut 按各自的核号调用，填单元 6
//   的一项结果）。Read 为真并且核 Core 在运行、窗口已映射时先读该核的 `0x0D4`（码流位数）与 `0x1A0`（MB_CTRL 诊断），
//   当作业以纯缓冲满完成时同步清零 `0x19C`、`0x0D8` 并写 `0x1B4` 清除位，再连同 IsrStatus（ISR 存下的 `0x1B4` 原值：
//   ISR 认领时已写 `0x1B4` ← 0 清源，寄存器里读不回）交给 video_jpege_calc.h 的 RkgVidJpeResultFill（`BsBytes` 在内核
//   里除以 8）；IsrStatus 为 NULL 的两条路（软件超时收尾、清队列）没有 Status 来源，换算按"没有读"填。否则判定与栅栏号
//   仍然填写、寄存器各字段为 0、ReadOk = 0（用户态等的是这个用户序号，环里不缺项）。≤ DISPATCH，不等待、不分配、不写日志
VOID     RkgVidJpegeResultSnap(struct _GPU_DEVICE *Dev, uint32_t Core, uint32_t Fence, uint32_t Verdict, uint32_t Read,
                               const uint32_t *IsrStatus, rkgpu_video_enc_result *Out);

// RGA3 两核的开关与上电、下电链（实现在 video_rga3_hw.c，开关的读取在 video_hw.c）：RkgVidSwitchesRead 先读一次
//   Parameters\VideoRga（vidUnitSwitchRead，取值 2 的写回与刷新在任何提前返回之前完成），并按
//   Parameters\VideoRgaCores 选出核 0、核 1，各核在所在节点按需上电时依次
//   上电：每核按前置条件（硬件调度未生效、资源表的视频中断不少于 RKG_VID_IRQ_RES_RGA3 路、本核窗口已映射、未失效）
//   决定是否执行；满足时执行：核 0 先取公共段引用（核 1 不取）→ 重读快照与"能否为核 n 上电"判定（核 1 由它选完整
//   上电表或固件已上电表）→ 本核上电表 → 重读快照与"能否访问核 n" → 通路核对（读 VERSION_NUM 交给 RkgVidRga3IdOk）→
//   关闭已打开的分页、强制复位并打开一组分页 → 写一行 I → 置"在运行" → 建本核引擎（RKG_VID_ENGINE_RGA3_<n>）的超时
//   定时器与复位工作项（RkgVidRstInit）→ 中断打开表（INT_CLR 与 INT_EN ← 0x3F3FCEEF）。
//   任一步失败只按已执行的步骤反序关闭本核（核 0 最后放公共段），写一行 W；另一核与别的单元不受影响。
//   下电由 ChainDown 与整设备下电的 RkgVidLifeDown 调（核 1、核 0，上电的反序）：停本核引擎的定时器与复位工作项（RkgVidRstDone，在
//   "在运行"的判断之前）→ 置"在运行"为 0（ISR 此后不读窗口）→ 关中断 → 停单元（RkgVidEngPowerDownStop：清本核引擎的
//   整队，清掉了已启动的队首或还有扣留时先复位本核；返回 RKG_VID_DOWN_FAIL 时本核不下电、分页不关、公共段不放）→
//   关闭一组分页 → 还本核引擎的扣留（RkgVidShadReleaseHeldEng）→ 本核下电表 → （核 0）放公共段；下电表失败把本核标
//   为失效，核 0 的公共段引用留着。两处都在 PASSIVE_LEVEL、持 CtlLock 下运行
VOID    RkgVidRga3LifeUp(struct _GPU_DEVICE *Dev);
VOID    RkgVidRga3LifeDown(struct _GPU_DEVICE *Dev);
// RGA3 一个核的复位入口（video_rga3_hw.c；引擎的复位工作项与下电链的停单元都在 PASSIVE 级调用）：置"在运行"为 0 →
//   本核 CRU 复位表（SOFTRST_CON(45) 或 (76) 的三根复位线，每笔之间 1 µs）→ 关闭一组分页（失败只写行，复位之后的
//   强制复位会重新确定分页状态）→ 设备级空页目录 → 强制复位并打开一组分页 → 中断打开表 → 把"在运行"恢复成进入时
//   的值（引擎的复位体进入时为真：ISR 此后读本核窗口；下电链的停单元进入时为假：保持为假，随后的关闭分页与下电表
//   期间 ISR 不读窗口）。任一步失败（关闭分页除外）把本核标为失效、写一行 W 并返回；失败时"在运行"为 0，ISR 不再
//   读本核窗口。不重做上电判定，也不做访问判定；入口只在窗口未映射时拒绝（两条调用路径各自保证核已上电：工作项判
//   "在运行"，下电链在"在运行"为真的窗口里进入）。只复位本核，另一核与别的单元不受影响；拒绝时不写任何寄存器。
//   Stage 填内部失败段（可为 NULL），Fail 填失败点（可为 NULL）。PASSIVE_LEVEL、调用者持 CtlLock
NTSTATUS RkgVidRga3Reset(struct _GPU_DEVICE *Dev, uint32_t Core, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail,
                         RKG_VID_CHK *Chk);
// RGA3 两核的两路中断（核 0 SPI 114、核 1 SPI 115；interrupts/design.md 的 RGA3 一节）。video_hw.c 的
//   RkgVidIsrAll 按 RkgVidIsrOrder 经两核描述的 Isr 槽（video_rga3_hw.c 里两个一行的适配函数，转调
//   RkgVidRga3Isr（Dev, 0）与（Dev, 1），对应中断索引 24、25）各调一次，排在 RkgVidJpegeIsr 之后：本核"在运行"为假时立即
//   返回 FALSE、一笔寄存器都不读；为真时先按本核的 Bank 调 RkgVidMmuIsrGroup（组基址 0xF00，读 INT_STATUS、记下故障
//   地址与状态、按现行规则屏蔽与清除），再读 INT_RAW，RkgVidRga3Claim 为真时存下 INT_RAW 与 STATUS0、写 INT_CLR ←
//   0x3F3FCEEF、把读数并进本核的待处理位。两个来源任一认领即认领这一路，计数后返回 TRUE。待处理位的取走者只有
//   vdec.c 的 RkgVidJobDpc 末尾（vidRga3JobDpc），它把读数交给两核引擎的作业判定；ISR 不写日志、不等待、不分配、
//   不加锁
BOOLEAN RkgVidRga3Isr(struct _GPU_DEVICE *Dev, uint32_t Core);

// IEP2 的开关与上电、下电链（实现在 video_iep2_hw.c）：RkgVidSwitchesRead 与其余单元一起读一次 Parameters\VideoIep
//   （vidUnitSwitchRead，取值 2 的写回与刷新在任何提前返回之前完成），IEP2 节点按需上电时走链体
//   RkgVidIep2ChainUp（链体不读开关）：
//   取公共段引用（RkgVidVdpuGet）→ 重读快照与"能否为 IEP2 上电"判定 → 取低速段（RkgVidVdpuLowGet）→ 上电表 →
//   重读快照与"能否访问 IEP2" → 通路核对（读 0x054 交给 RkgVidIep2IdOk）→ 设备级空页目录、强制复位并打开一组分页 →
//   写一行 I → 置"IEP2 在运行" → 建本引擎的超时定时器与复位工作项（RkgVidRstInit）→ 中断打开表（INT_CLR 与
//   INT_EN ← 0x33）。前置条件不满足时整条不执行并写一行 W
//   （硬件调度生效、资源表的视频中断少于 RKG_VID_IRQ_RES_IEP2 路、窗口未映射、已失效），已在运行（重复的 D0）静默
//   返回。任一步失败只关 IEP2，按已执行的步骤反序放两段引用并写一行 W；其余单元不受影响，设备启动与回到 D0 不因此
//   失败。RkgVidLifeDown 在最前调 RkgVidIep2LifeDown（转链体 RkgVidIep2ChainDown，上电的反序）：停超时定时器与复位
//   工作项（RkgVidRstDone）→ 一组 INT_MASK ← 0（带读回）→ 关中断（INT_EN ← 0）→ 两笔都写好才置"在运行"为 0 →
//   停单元（RkgVidEngPowerDownStop）→ 关闭一组分页 → 屏蔽没写成时在这里才清"在运行" → 还扣留
//   （RkgVidShadReleaseHeldEng）→ 下电表 → 放低速段 → 放公共段，失败只把 IEP2 标为失效。两处都在 PASSIVE_LEVEL、
//   持 CtlLock
VOID    RkgVidIep2LifeDown(struct _GPU_DEVICE *Dev);
// IEP2 的两条链体（不含开关读取，单元描述的 ChainUp / ChainDown 指向它们；运行时电源按组件直接调用，照
//   video_rga3_hw.c 的同一约定）：上电链的 12 步与下电链的 10 步同上。组件只在这次启动设备已为 IEP2 上过电、上报了
//   节点时建立，"开关为 0"到不了这里；走到时照常执行并按结果返回，不把开关状态记成失败
VOID    RkgVidIep2ChainUp(struct _GPU_DEVICE *Dev);
VOID    RkgVidIep2ChainDown(struct _GPU_DEVICE *Dev);
// IEP2 的复位入口（video_iep2_hw.c；引擎的复位工作项与下电链的停单元都在 PASSIVE 级调用）：置"在运行"为 0 → 软复位表
//   （IEP_CONFIG0 ← bit21，轮询 STATUS 的 bit0，上限 RKG_VID_IEP2_RST_POLLS）→ 等不到时 CRU 复位表（SOFTRST_CON(45) 的
//   A、H、CORE 三根线，拉住、延时 5 µs、撤销）→ 关闭一组分页（失败只写行，随后的强制复位重新确定分页状态）→ 设备级
//   空页目录 → 强制复位并打开一组分页 → 中断打开表 → 置"在运行"为 1。日志写出走了哪一种复位与轮询次数；任一步失败
//   （关闭分页除外）把 IEP2 标为失效、写一行 W，失败时"在运行"为 0。不重读开关、不重做上电与访问判定；窗口没有映射
//   或单元不在运行（Running = 0）时拒绝，各写一行 W。Stage 填内部失败段（可为 NULL），Fail 填失败点（可为 NULL）；
//   Done 填走过哪一路（RKG_VID_IEP2_DONE_SOFT / _CRU，可为 NULL），引擎描述的单元复位按它分别累加软复位与硬复位计数。
//   PASSIVE_LEVEL、调用者持 CtlLock
NTSTATUS RkgVidIep2Reset(struct _GPU_DEVICE *Dev, uint32_t *Stage, RKG_VID_SEQ_FAIL *Fail, RKG_VID_CHK *Chk,
                         uint32_t *Done);
// IEP2 的一路中断（SPI 117，索引 26；同时是 IEP2 与它的一组 IOMMU 的中断；interrupts/design.md 的 IEP2 一节）。由
//   video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidIep2Isr，排在 RGA3 的两路之后、表的
//   最后："在运行"为假或窗口没有映射时立即返回
//   FALSE、一笔寄存器都不读；为真时先按一组 IOMMU 的 Bank 调 RkgVidMmuIsrGroup，再读 INT_STS，RkgVidIep2Claim 为真时
//   存下原值、写 INT_CLR ← 0xFFFFFFFF，RkgVidIep2Pend 为真时把读数并进待处理位。两个来源任一认领即认领这一路，计数
//   之后返回 TRUE。ISR 不取锁、不等待、不分配、不写日志；待处理位的取走者只有一个（vdec.c 的 RkgVidJobDpc 里的
//   vidIep2JobDpc，交给 vidJobDpcRun 判引擎 RKG_VID_ENGINE_IEP2）
BOOLEAN RkgVidIep2Isr(struct _GPU_DEVICE *Dev);

// IEP2 的引擎回调（vidEngDesc 的 RKG_VID_ENGINE_IEP2 项引用，实现在 video_iep2_hw.c；RGA3 两核与 VDPU121 的同一套做法）：窗口回调在
//   单元不在运行或窗口未映射时返回 NULL（启动作业的第一道判定因此不写任何寄存器）；切换页目录用一组 Bank
//   （RkgVidMmuBankIep2，DirPa 是提交时记下的第 2 版影子目录物理地址）；屏蔽补写在复位重新打开分页之后把一组 INT_MASK
//   写回页错误与总线错两位（写后读回核对）；单元复位包装 RkgVidIep2Reset（软复位完成记软复位、CRU 复位完成记硬复位）
volatile UCHAR *RkgVidIep2Window(struct _GPU_DEVICE *Dev);
uint32_t RkgVidIep2Switch(struct _GPU_DEVICE *Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out);
NTSTATUS RkgVidIep2MaskOn(struct _GPU_DEVICE *Dev);
NTSTATUS RkgVidIep2EngUnitReset(struct _GPU_DEVICE *Dev, RKG_VID_JOB_ENG *Eng);

// RGA3 两核的引擎回调（vidEngDesc 的 RKG_VID_ENGINE_RGA3_0、_RGA3_1 项引用，实现在 video_rga3_hw.c；四个 VEPU121 核的同一套做法按核生成，
//   两份实例只差核号）：窗口回调在本核不在运行或窗口未映射时返回 NULL（启动作业的第一道判定因此不写任何寄存器）；
//   切换页目录用本核的 Bank（RkgVidMmuBankRga30/_31，DirPa 是提交时记下的第 2 版影子目录物理地址）；屏蔽补写在复位
//   重新打开分页之后把一组 INT_MASK 写回页错误与总线错两位（写后读回核对）；单元复位包装 RkgVidRga3Reset（成功时
//   累加本引擎的硬复位计数）
volatile UCHAR *RkgVidRga3_0Window(struct _GPU_DEVICE *Dev);
volatile UCHAR *RkgVidRga3_1Window(struct _GPU_DEVICE *Dev);
uint32_t RkgVidRga3_0Switch(struct _GPU_DEVICE *Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out);
uint32_t RkgVidRga3_1Switch(struct _GPU_DEVICE *Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out);
NTSTATUS RkgVidRga3_0MaskOn(struct _GPU_DEVICE *Dev);
NTSTATUS RkgVidRga3_1MaskOn(struct _GPU_DEVICE *Dev);
NTSTATUS RkgVidRga3_0EngUnitReset(struct _GPU_DEVICE *Dev, RKG_VID_JOB_ENG *Eng);
NTSTATUS RkgVidRga3_1EngUnitReset(struct _GPU_DEVICE *Dev, RKG_VID_JOB_ENG *Eng);

// 编码核 1 的三路中断（编码核 SPI 104、它的 IOMMU 组 0/1 SPI 102/103；interrupts/design.md 的编码核 1 一节）。
//   由 video_hw.c 的 RkgVidIsrAll 按 RkgVidIsrOrder 经单元描述的 Isr 槽调用 RkgVidVenc1Isr，排在 RkgVidVencIsr 之后；
//   RkgVidDpcAll 按 RkgVidDpcOrder 经 Dpc 槽调用 RkgVidVenc1Dpc，排在 RkgVidVencDpc 之后。
//   RkgVidVenc1Isr 在"编码核 1 在运行"为假或该核的两块窗口没有
//   映射齐时立即返回 FALSE，一笔寄存器都不读；认领、清源与看门狗屏蔽与编码核 0 同一套（0x02C、0x028 ← 读数、
//   bit8 置起时 0x024 ← 0x100），两组 INT_STATUS 走同一个 RkgVidMmuIsrGroup，窗口换成核 1 的。读数并进核 1 自己的
//   待处理位。RkgVidVenc1Dpc 在 DISPATCH 执行：取走待处理位，按 video_venc_calc.h 的同一张解码表写日志与计数，同一
//   原因只写第一次，再把同一份读数交给引擎 4 的作业判定（vdec.c 的 RkgVidVenc1JobDpc）
BOOLEAN RkgVidVenc1Isr(struct _GPU_DEVICE *Dev);
VOID    RkgVidVenc1Dpc(struct _GPU_DEVICE *Dev);


// 一组 IOMMU 的 ISR 处理（vdec0 的两组与编码核的两组共用同一份代码）：按 rk_iommu_irq 的顺序读 PAGE_FAULT_ADDR
//   与 STATUS；有页错误时先把这个 IOMMU 各组的 INT_MASK 写 0、再清 TLB，不发"页错误已处理"（屏蔽由复位路径写回）；
//   最后写 INT_CLEAR ← 读到的 INT_STATUS（只清本次认领的位）。Win 是单元窗口的映射，Bases 是各组在窗口内的基址
//   （RKG_VID_MMU_GROUPS 项），Group 是本组；Iova 与 Status 记最近读数，Pend 记待 DPC 解码的位。
//   返回 1 = 本组有中断并已认领，0 = 本组 INT_STATUS 为 0。DIRQL 调用，不写日志、不等待、不分配。
uint32_t RkgVidMmuIsrGroup(const volatile UCHAR *Win, const uint16_t *Bases, uint32_t Group, volatile LONG *Pend,
                           ULONG *Iova, ULONG *Status);

// 按需探测（Escape VIDEO_PROBE，入参与出参见 rk3588gpu_wddm.h）。一个入口，
//   按单元描述分发（单元 0 是 vdec0、1 是 vdec1、2 是 AV1、3 与 4 是编码核 0 与 1、5 是 VDPU121、6 是 rkjpegd）：
//   校验入参（单元与模式不合法回
//   STATUS_INVALID_PARAMETER，拒绝原因同一原因只写第一次、之后计数），然后持 CtlLock 运行探测：写一行探测开始并落盘、
//   读上电前的 vdec0 快照（写两行 snapshot 日志）、按单元执行上电、判定、读数（模式 1）或复位与分页（模式 2）、下电，
//   出参按已执行到的步骤填写（Result、FailStage/FailStep/FailOffset/FailExpect/FailValue、ElapsedUs、模式 1 与 2 的
//   HwId 与 Mmu、各单元的快照行），结果行写一次（Result 不为 0 时 E 级）。每个单元的流程与拒绝见诊断文档。
//   PASSIVE_LEVEL 调用。返回值（= 信封 status）：
//   STATUS_SUCCESS                探测已运行，结果在出参 Result
//   STATUS_INVALID_PARAMETER      Unit 不是 0～6 之一，或 Mode 不是 0、1 与 2
NTSTATUS RkgVidProbe(struct _GPU_DEVICE *Dev, const rkgpu_esc_video_probe_in *In,
                     rkgpu_esc_video_probe_out *Out);
// 探测的公共小件（video_hw.c，各单元的探测体共用）：拒绝原因行（Why 是 RKG_VID_PROBE_REF_*，每个原因只在第一次写行），
//   失败点进出参（序列失败按失败点、判定拒绝按判定项）
VOID     RkgVidProbeRefuseLog(struct _GPU_DEVICE *Dev, ULONG Why, ULONG Unit, ULONG Mode);
VOID     RkgVidProbeFillFail(rkgpu_esc_video_probe_out *Out, uint32_t Stage, const RKG_VID_SEQ_FAIL *F);
VOID     RkgVidProbeFillChk(rkgpu_esc_video_probe_out *Out, uint32_t Stage, const RKG_VID_CHK *Chk);
// 诊断取数（VID-PLAT-DIAG，实现在 video_hw.c；escape.c 核过信封之后转交，PASSIVE，不读写寄存器、不写日志）：
//   RkgVidDiagFill   0xE08 VIDEO_STATE 的取数：出参先清 Bytes 字节，再按 Version 逐段填（Bytes、Version 由
//                    RkgpuVidStateOutBytes 按出参容量定）；来宾裁剪留在 escape.c 的 RkgEscVideoState
//   RkgVidUnitsFill  0xE11 VIDEO_UNITS 的取数：每个视频单元的上电结论与电源状态，*Out 先整块清 0
VOID     RkgVidDiagFill(struct _GPU_DEVICE *Dev, rkgpu_video_state *Out, uint32_t Bytes, uint32_t Version);
VOID     RkgVidUnitsFill(struct _GPU_DEVICE *Dev, rkgpu_video_units_out *Out);

// ---- 节点与上下文（docs\video\engine\nodes） -------------------------------------------------------------------------
// 报给系统的节点数（GPU_VIDEO 的 NodeCount）：StartDevice 在 bringup 与视频、编码的上电链之后经 RkgVidNodesSet 按
// video_calc.h 的纯函数 RkgVidNodeLayout 建一次节点表、写进字段，StopDevice 清零；RkgVidNodes 只读字段，字段为 0
// （StartDevice 之前、StopDevice 之后）时一律返回 1。视频随后在 D3 下电、D0 上电都不改变节点数。实现在 video_hw.c，
// DRIVERCAPS、PHYSICALADAPTERCAPS、NODEPERFDATA（qai.c）、建上下文与四个按节点的查询接口（ddi.c）与 0xE08/0xE11 读它。
ULONG RkgVidNodes(struct _GPU_DEVICE *Dev);
// StartDevice 在 bringup 与视频、编码的上电链之后调一次（编排在 qai.c）：读开关、取 HwSch，经 RkgVidNodeTableBuild 建
// 节点表，建运行时电源的组件表，再经 RkgVidNodeTablePublish 发布 NodeCount 并写节点数一行、每个视频节点一行与未报告的
// 单元各自的原因行（实现与日志在 video_hw.c）。StopDevice 清零。
VOID RkgVidNodesSet(struct _GPU_DEVICE *Dev);
// RkgVidNodeTableBuild：按单元开关与失效状态填按引擎号的"能收作业"数组 UpEng（先整个清 0），排出节点表写进 *Tab 与
//   Dev->Vid->NodeTable，返回节点数（含节点 0）；不写 NodeCount。HwSch 由调用方取好（hwq.h 的 RKG_HWSCH_ON）。
// RkgVidNodeTablePublish：一次交换发布 NodeCount，再写原因行、节点数一行与每个节点一行；UpEng、Tab 是建表填好的两份。
//   两个都只由 qai.c 的 RkgVidNodesSet 在启动设备时调（持 CtlLock）。
ULONG RkgVidNodeTableBuild(struct _GPU_DEVICE *Dev, uint32_t HwSch, RKG_VID_NODE_TABLE *Tab,
                           uint32_t UpEng[RKG_VID_ENGINE_SLOTS]);
VOID  RkgVidNodeTablePublish(struct _GPU_DEVICE *Dev, ULONG Nodes, const uint32_t UpEng[RKG_VID_ENGINE_SLOTS],
                             const RKG_VID_NODE_TABLE *Tab);

// 节点表（GPU_VIDEO 的 NodeTable）：NodeCount 已经写好时返回表的地址，还没算过时返回 NULL（此时只有节点 0 存在）。
//   按节点序回答的查询用它在节点序、引擎号与单元号之间换算。读它先做一次完全的屏障（比较交换），因此拿到的表一定
//   是写者填好的那一份。IRQL 任意。
const RKG_VID_NODE_TABLE *RkgVidNodeTableGet(struct _GPU_DEVICE *Dev);

// ---- 作业执行与完成（docs\video\engine\jobs） ---------------------------------------------------------------------------
// 视频单元没有命令处理器：一次作业就是一张寄存器写表，由内核直接写寄存器启动。每个视频引擎一套队列（GPU_VIDEO 的
// Eng[0] = vdec0、Eng[1] = AV1、Eng[2] = 编码核 0；节点序由节点表按在运行的单元给出）：上下文的节点序决定提交进
// 哪一套（RkgVidJobEngineOfNode）。
// 提交在 ddi.c 的提交入口分流到 vdec.c 的 RkgVidSubmit；校验通过后拷进该引擎的队列，启动时按引擎描述
// （vdec.c 的指针表 vidEngDesc，描述对象在各单元文件）切该进程的影子页目录、清 TLB、写用户条目、写内核自管的寄存器、最后写启动位。完成判定与
// 启动下一个作业都在 DPC（RkgVidJobDpc，vdec0 的 0x380 与两组 INT_STATUS 读数），ISR 只搬读数。调用点：
//   ddi.c 的 RkgDxgkSubmitCommandVirtual：上下文是视频上下文（C->Video）时调用 RkgVidSubmit；
//   ddi.c 的 RkgDxgkPreemptCommand：节点表里有单元的节点（三个视频节点）调用 RkgVidPreempt，按节点表取引擎；
//   video_hw.c 的 RkgVidDpcAll（hw.c 的 RkgDxgkDpcRoutine 调它）：在各单元的 DPC（RkgVidDpc 排第一）之前调用
//   RkgVidJobDpc（先判作业；0x380 的待处理位由它取走并交给
//   Eng[0].VidJobTakeVdec0，随后的 RkgVidDpc 只计这个字段——一份位只判一次、只计一次）。
//   video_hw.c 的 RkgVidLifeDown：清队列（RkgVidJobPurge，每个引擎各一次）——下电之前不能留着在飞的作业。
//   ddi.c 的 RkgDxgkDestroyProcess：还影子页表之前清掉该进程的作业（同一条 RkgVidJobPurge）。
//   vid_reset.c 的 RkgVidRstInit：上电时清掉上一次下电之后才进来的作业（它们不跨过一次上电）。
// 队列与它的锁在第一个视频上下文建立时初始化（ddi.c 的 RkgCreateVideoContext 调 RkgVidJobInit，PASSIVE；每个引擎
// 各一把锁、各发布一次 VidJobReady）。
// RkgVidSubmit：PASSIVE，返回 STATUS_SUCCESS（入队、空提交、校验拒绝：后两类仍按序登记一次完成，条款见
//   docs 的 video/engine/jobs/reference.md）、STATUS_INVALID_PARAMETER（分页提交）、
//   STATUS_INSUFFICIENT_RESOURCES（写表副本分配失败）。
// RkgVidJobDpc：DISPATCH，只读 ISR 记下的 0x380 与两组 INT_STATUS，先判故障再判 0x380，按本引擎的作业描述
//   判定（RkgVidJobJudge）、上报/计数/启动下一个；没有在飞的作业时不判定。它因此会写视频寄存器（启动作业），
//   不持 PagingLock（影子与正在执行的作业不互斥）。
// RkgVidJobPurge：PASSIVE，下电链与进程销毁时清队列，对每个引擎各做一次。"正在写寄存器的那一次启动"属于本次范围
//   （整队清，或属于被销毁的进程）时先等它写完（不设上限：一次启动的时长有上限），属于别的进程时不等；再摘作业：只
//   补报"从队首起连续的那一段"的完成，正在执行的队首被清掉时置"等复位"并在同一段 VidJobLock 里登记影子页表的扣留
//   （RkgVidShadHoldPut）。
// RkgVidPreempt：≤ DISPATCH，按节点表取该节点的视频引擎；记下栅栏号，按 video_calc.h 的 RkgVidPreemptPlan 判定：
//   没有作业在执行时当场报 DMA_PREEMPTED，并把还没有开始的作业从队列摘下、释放、不报完成；否则在当前作业结束之后
//   应答。节点序没有视频引擎时返回 STATUS_INVALID_PARAMETER 并写一次原因行。
// RKG_CONTEXT 与 RKG_PROCESS 的定义在 render.h（它包含 rk3588gpu.h，本文件更早被包含），这里按前置声明用指针
struct _RKG_CONTEXT;
struct _RKG_PROCESS;
VOID     RkgVidJobInit(struct _GPU_DEVICE *Dev);
// RkgVidInflightReset：把三个引擎的在途作业数最大值清零。启动设备时调（device.c，PASSIVE，视频上电链之前）；
//   只做原子写，不拿队列锁（锁要到第一个视频上下文才初始化）。
VOID     RkgVidInflightReset(struct _GPU_DEVICE *Dev);
NTSTATUS RkgVidSubmit(struct _GPU_DEVICE *Dev, struct _RKG_CONTEXT *Ctx, const DXGKARG_SUBMITCOMMANDVIRTUAL *A);
VOID     RkgVidJobDpc(struct _GPU_DEVICE *Dev);
// AV1 的 DPC 入口（video_av1_hw.c 的 RkgVidAv1Dpc 调用）：把 swreg1 与 VSI 0x384 的待处理读数交给按引擎的判定
//   （引擎 1）；VSI 的三个状态位映射为 RKG_VID_JOB_MMU_FAULT。没有待处理位时什么都不做。
VOID     RkgVidAv1JobDpc(struct _GPU_DEVICE *Dev, uint32_t Sw1, uint32_t Ist);
// 编码核 0 的 DPC 入口（video_venc_hw.c 的 RkgVidVencDpc 调用）：把 0x02C 与两组 INT_STATUS 的待处理读数交给按引擎的
//   判定（引擎 2）：完成判定、故障归属与下一个作业的启动。没有待处理位时什么都不做。DISPATCH
VOID     RkgVidVencJobDpc(struct _GPU_DEVICE *Dev, uint32_t Stat, uint32_t FaultIst, uint32_t FaultGroup, uint32_t Fault);
// 按进程清时 VmSeq 是被销毁进程 VM 的 RKG_VM.Seq（全设备单调、不复用），作业按它认归属；All 为真时传 0。
// 返回值是所有引擎清掉的作业数（VID-ENG-RST 的单引擎复位用它填被中止的作业数）；调用者可以忽略。
ULONG    RkgVidJobPurge(struct _GPU_DEVICE *Dev, ULONG64 VmSeq, BOOLEAN All, PCSTR Why);
// 只清一个引擎的整队（All 的语义与 RkgVidJobPurge 相同，不复位单元）：编码已失效时的下电链用它清引擎 2 的队列并等
//   "正在写寄存器的那一次启动"归 0，被中止的作业按失败上报完成。PASSIVE。
ULONG    RkgVidJobPurgeOne(struct _GPU_DEVICE *Dev, ULONG EngIx, PCSTR Why);
// 下电链关闭分页之前的"停单元"一段（五个单元同一份）：清本引擎的整队，清掉了已经启动的队首或本引擎还有扣留时先做
//   本引擎的单元复位。返回 video_calc.h 的 RKG_VID_DOWN_IDLE / _RESET（调用者关闭分页，成功之后
//   RkgVidShadReleaseHeldEng(Dev, EngIx)）或 _FAIL（单元复位失败：不关闭分页、不下电、不还扣留）。PASSIVE，持 CtlLock。
ULONG    RkgVidEngPowerDownStop(struct _GPU_DEVICE *Dev, ULONG EngIx, PCSTR Why);
// 影子页表的扣留与归还（实现在 vmmu.c）：
//   RkgVidShadHoldAlloc / RkgVidShadHoldFree：清队列在取 VidJobLock 之前分配一项（PASSIVE），没用上时释放。
//   RkgVidShadHoldPut：清队列清掉引擎 EngIx 正在执行的队首时，在摘下队首的同一段 VidJobLock 里登记那一项（不写日志，
//     返回链上的项数）。Fmt 是该引擎访存用的影子格式（vidshadhold.h 的 RKG_VID_HELD_FMT_*），VmSeq 是队首所属进程
//     VM 的 RKG_VM.Seq（进程销毁时按格式与它交出影子），Pid 与 Fence 只进日志。
//   RkgVidShadReleaseHeldEng：引擎 EngIx 的单元已经停下（复位成功、下电关闭分页之后）调用，只摘这个引擎的项；进程已经
//     交出、又没有别的引擎的项拿着的那一份按同一份 Ops 还回表页缓存，别的引擎还拿着的由最后停下的那个还，进程还没
//     交出的只撤掉登记。
//   进程销毁时的交出在 RkgVidShadRelease 里（ddi.c 的 RkgDxgkDestroyProcess 调）。
#define RKG_VID_SHAD_ENG_ALL 0xFFFFFFFFul
PVOID    RkgVidShadHoldAlloc(VOID);
VOID     RkgVidShadHoldFree(PVOID Rec);
LONG     RkgVidShadHoldPut(struct _GPU_DEVICE *Dev, PVOID Rec, ULONG EngIx, ULONG Fmt, ULONG64 VmSeq, ULONG Pid, UINT Fence);
VOID     RkgVidShadReleaseHeldEng(struct _GPU_DEVICE *Dev, ULONG EngIx);
// 引擎 EngIx（或 RKG_VID_SHAD_ENG_ALL）上是否还有扣留的项（只读快照，任意 IRQL）
BOOLEAN  RkgVidShadHeldOn(struct _GPU_DEVICE *Dev, ULONG EngIx);
// VSI 影子页表（AV1，实现在 vmmu.c）：节点 2 的第一个视频上下文建立时由 ddi.c 调用（PASSIVE，持 CtlLock）。
//   建一张 PTA 页（第 0 项指向目录）与一张目录，页表页按需分配；三种表页都走 gem.c 的 4 GiB 以下取页入口。
//   已建过时直接返回成功。目录或 PTA 页分配失败、PTA[0] 编不出（目录 ≥ 4 GiB）时返回 STATUS_INSUFFICIENT_RESOURCES，
//   原因行由调用点写（与 RkgVidShadCreate 的约定相同）。
NTSTATUS RkgVidShadCreateVsi(_In_ struct _GPU_DEVICE *Dev, _Inout_ struct _RKG_PROCESS *P);
// 节点 1 的第 2 版影子页表的建立入口（vmmu.c；进程的第一个节点 1 视频上下文建立时调，已建过直接返回成功）。PASSIVE。
NTSTATUS RkgVidShadCreate(_In_ struct _GPU_DEVICE *Dev, _Inout_ struct _RKG_PROCESS *P);
// 本进程第 2 版影子是否已映射 SRAM 行缓冲的两个窗口（vmmu.c）：1 = 两个窗口都完整写入。没有影子或影子建在开关
//   打开之前（含窗口映射失败）时为 0，本进程的作业因此不替换行缓冲地址。任意 IRQL，只读外壳上的一个字
uint32_t RkgVidShadSramMapped(_In_opt_ struct _RKG_PROCESS *P);
// 写表里第一个标了地址却在影子里没有映射的条目（vmmu.c + video_calc.h 的 RkgVidShadUnmapped）：1 = 找到并填好出参。
//   提交路径用它把"这一笔会读到没映射的页"当场判失败，不让单元执行到页错误或停住
uint32_t RkgVidShadUnmappedOf(_In_opt_ struct _RKG_PROCESS *P, _In_ uint32_t HeldFmt, _In_ uint32_t Unit,
                             _In_ const RKG_VID_SUB_PRIV *Priv, _In_ const RKG_VID_REG_ENTRY *Entry,
                             _In_ uint32_t MaxEntries, _Out_opt_ uint32_t *Idx, _Out_opt_ uint32_t *Reg,
                             _Out_opt_ uint32_t *Va);
NTSTATUS RkgVidPreempt(struct _GPU_DEVICE *Dev, UINT NodeOrdinal, UINT PreemptionFenceId, UINT EngineOrdinal);

// ---- 视频作业的结果环（编码、解码与 IEP2 共用，实现在 vid_resring.c，编码状态段读取在 video_venc_hw.c / video_jpege_hw.c） ------
// RkgVidEncResInit：初始化 EncRes.Lock 与链表头，首次创建视频上下文时由 RkgVidJobInit 调用（PASSIVE_LEVEL），幂等。
// RkgVidEncResAttach：为编码、解码或 IEP2 上下文分配并挂载 16 项结果环（PASSIVE_LEVEL）；Kind 取 RKG_VID_RES_KIND_*，
//   分配失败返回 STATUS_NO_MEMORY。
// RkgVidEncResDetach：上下文销毁时摘除并释放其结果环（PASSIVE_LEVEL）；未挂环时为空操作。
// RkgVidEncResPut / RkgVidDecResPut / RkgVidIepResPut：在 ≤ DISPATCH_LEVEL 持 EncRes.Lock 核对环类别、VmSeq 与
//   RingSeq 后写入一项结果。
// RkgVidEncResGet / RkgVidDecResGet / RkgVidIepResGet：Escape 0xE0A / 0xE0B / 0xE0C 在 PASSIVE_LEVEL 调用；锁内复制到
//   栈上临时结构，释放锁后再写 Out。
VOID     RkgVidEncResInit(struct _GPU_DEVICE *Dev);
// RkgVidResKindOfUnit（vid_resring.c）：单元号 → 结果环类别（RKG_VID_RES_KIND_*），建上下文与提交时快照 RingSeq 共用。
//   任意 IRQL 无锁纯函数。
uint32_t RkgVidResKindOfUnit(uint32_t Unit);
NTSTATUS RkgVidEncResAttach(struct _GPU_DEVICE *Dev, struct _RKG_CONTEXT *Ctx, uint32_t Kind);
VOID     RkgVidEncResDetach(struct _GPU_DEVICE *Dev, struct _RKG_CONTEXT *Ctx);
VOID     RkgVidEncResPut(struct _GPU_DEVICE *Dev, struct _RKG_CONTEXT *Ctx, ULONG64 VmSeq, ULONG64 RingSeq,
                         ULONG64 UserSeq, const rkgpu_video_enc_result *Item);
uint32_t RkgVidEncResGet(struct _GPU_DEVICE *Dev, struct _RKG_CONTEXT *Ctx, ULONG64 UserSeq,
                         rkgpu_video_enc_result *Out);
VOID     RkgVidDecResPut(struct _GPU_DEVICE *Dev, struct _RKG_CONTEXT *Ctx, ULONG64 VmSeq, ULONG64 RingSeq,
                         ULONG64 UserSeq, const rkgpu_video_dec_result *Item);
uint32_t RkgVidDecResGet(struct _GPU_DEVICE *Dev, struct _RKG_CONTEXT *Ctx, ULONG64 UserSeq,
                         rkgpu_video_dec_result *Out);
VOID     RkgVidIepResPut(struct _GPU_DEVICE *Dev, struct _RKG_CONTEXT *Ctx, ULONG64 VmSeq, ULONG64 RingSeq,
                         ULONG64 UserSeq, const rkgpu_video_iep_result *Item);
uint32_t RkgVidIepResGet(struct _GPU_DEVICE *Dev, struct _RKG_CONTEXT *Ctx, ULONG64 UserSeq,
                         rkgpu_video_iep_result *Out);
// RkgVidVencResultSnap（video_venc_hw.c）：填一项结果——Size、Version、Fence、Verdict 都填上；Read 为真并且编码在
//   运行、编码核窗口已映射时读状态段的八个寄存器并置 ReadOk = 1，否则这九个数为 0、ReadOk = 0（一笔寄存器都不读）。
//   IsrStatus 非 NULL 时 Status 取它（ISR 认领时读到的 0x02C）：ISR 已经写 0x028 清源，此时再读 0x02C 得到的是清源
//   之后的值；为 NULL 时（软件超时与清队列，没有 ISR 读数）读 0x02C。≤ DISPATCH，不等待、不分配、不写日志。
VOID     RkgVidVencResultSnap(struct _GPU_DEVICE *Dev, uint32_t Fence, uint32_t Verdict, uint32_t Read,
                              const uint32_t *IsrStatus, rkgpu_video_enc_result *Out);
// RkgVidIepResultSnap（video_iep2_hw.c）：填一项 IEP2 检测结果——Size、Version、Fence、Verdict 都填上；Read 为真并且
//   IEP2 在运行、窗口已映射时依次读 0x400～0x434、2 × min(0x428 的区数, 8) 个 OSD 寄存器与 0x480～0x4EC（每个作业
//   42～58 个读）并置 ReadOk = 1，否则一笔寄存器都不读、三个数组为 0、ReadOk = 0。Status 取 IsrStatus（DPC 取走的
//   ISR 读数），为 NULL 时 0（软件超时与清队列没有中断读数）。≤ DISPATCH，不取 CtlLock、不等待、不分配、不写日志。
VOID     RkgVidIepResultSnap(struct _GPU_DEVICE *Dev, uint32_t Fence, uint32_t Verdict, uint32_t Read,
                             const uint32_t *IsrStatus, rkgpu_video_iep_result *Out);

// 诊断汇总行（docs\video\engine\jobs\reference.md）。一行固定的 "vdec: jobs: ..."：节点数、作业计数、
//   拒绝计数、超时计数、最后一个作业的状态位五项按固定顺序；只读 GPU_VIDEO 的计数，不清零。下电链完成（video_hw.c）
//   与复位完成（vdec.c）各调用一次，一行一次，不受"同一原因只写第一次"与启动、完成的限次影响。视频没上过电时两处都
//   到不了，这一行不出现——不影响 gpudiag：state 的 video_jobs 读 Escape 0xE08 VIDEO_STATE（escape.c 的
//   RkgEscVideoState），不解日志；这一行留给事后查日志，词与出参 rkgpu_video_state 的字段一一对应，改行文要一起对。
//   ≤ PASSIVE。
VOID     RkgVidJobsLog(struct _GPU_DEVICE *Dev);

// ---- 视频节点的上报 --------------------------------------------------------------------------------------------------
// 视频节点不另设上报函数：vdec.c 直接调 report.c 的每节点上报器（RkgReportCompleted / RkgReportPreempted /
// RkgReportPageFaulted）。载荷的节点序按引擎的节点表换算，单调性只看该节点自己的最后上报值，
// 判定与上报在该节点的上报锁内完成；节点之间的完成序列各走各的。

// ---- 超时、复位与页错误（docs\video\engine\engine-reset、docs\video\iommu\page-faults） --------------------------------
// 定时器、DPC 与工作项的建立与释放（实现在 vid_reset.c，每个引擎各一套，按引擎号调用）：RkgVidRstInit 在该单元的上电链
// 置"在运行"之后调用（PASSIVE、持 CtlLock）：清这一套标志、清上一次下电之后才进来的作业、初始化定时器与 DPC、工作项
// 按需分配。vdec0 的链为引擎 0 与引擎 1 调（AV1 只在 vdec0 的链成功之后上电），编码核 0 的链为引擎 2 调，vdec1 的链
// 为引擎 3 调，编码核 1 的链为引擎 4 调（两个第二引擎都在置"在运行"之后、打开屏蔽之前调）。
// RkgVidRstDone 在该单元的下电链第 1 步之前调用（PASSIVE、持 CtlLock）：置"停止中"、取消定时器、排空 DPC，然后在锁外
// 每轮 1 ms 等"已排队"归零（上限 50 ms），读到 0 之后才释放工作项。等不到时保留对象到下一次上电复用，写一行 W。
VOID     RkgVidRstInit(struct _GPU_DEVICE *Dev, ULONG EngIx);
VOID     RkgVidRstDone(struct _GPU_DEVICE *Dev, ULONG EngIx);
// 复位（实现在 vid_reset.c）。RkgVidRecoverEngine 是系统的单引擎复位（ddi.c 的 RkgDxgkResetEngine 在节点表里有单元的节点上
// 经 RkgErResetVideoNode 调用，按节点表取引擎）：该引擎不在运行、正在下电、已有复位在进行、或整卡复位进行中时直接返回 STATUS_SUCCESS（没有
// 可复位的东西），否则走该引擎的复位体。恒返回 STATUS_SUCCESS——返回失败会让系统做整卡恢复，而视频是可选功能；复位失败
// 时把该单元标为失效。LastAborted 出参填最后一个被中止的作业的栅栏号，没有中止的作业时填该节点最后上报完成的栅栏号
// （小于它时系统判 0x119），可为 NULL。
// 复位按引擎：每条入口只动给它指定的那一个引擎的队列、标志与计数，别的引擎的作业与计时器不受影响。引擎 0（vdec0）
// 走完整的七步；引擎 1（AV1）与引擎 2（编码核 0）各走自己的四步（清队列、单元复位、清"等复位"、推队列，见 video_calc.h
// 的 RkgVidRstActionsEng）。
NTSTATUS RkgVidRecoverEngine(struct _GPU_DEVICE *Dev, ULONG EngIx, ULONG Why, PULONG LastAborted);
// 整卡复位的两条入口（ddi.c 调用），都按引擎循环：RkgVidTdrReset 在 ResetFromTimeout 的 ①～④ 之后对每个引擎停计时器，
// 单元在运行时走该引擎自己的复位体（与单引擎复位同一个，经该引擎的复位互斥），不在运行时只清它的队列；
// RkgVidTdrRestart 在 RestartFromTimeout 里对每个引擎清"复位待处理"、把窗口期间登记下来的延迟完成按序报掉并推队列，
// Failed 为真时把在运行的单元标为失效并停下它的队列。两者都不持 CtlLock：整卡复位持 HwGate 独占，取 CtlLock 会与慢
// 复位的次序（CtlLock → HwGate）反序。RkgVidTdrReset 不等运行时电源的切换：ResetFromTimeout 在取 HwGate 独占之前已经
// 经 rtpm_hub.c 的 RkgRtpmHubTdrQuiesce 等过（视频一段是 RkgVidRtpmTdrWait）。
VOID     RkgVidTdrReset(struct _GPU_DEVICE *Dev);
VOID     RkgVidTdrRestart(struct _GPU_DEVICE *Dev, BOOLEAN Failed);
// 慢复位（原因 7）的调用点加一处（reset.c 的 RkgResetRun）：按引擎循环，单元在运行时走该引擎的复位体，不在运行时只清
// 它的队列。调用者持 CtlLock，因此本入口不取它。
VOID     RkgVidSlowReset(struct _GPU_DEVICE *Dev);
// 节点 1 与节点 2 的引擎状态与推队列的两个出参来源（VID-ENG-RST）：队首正在执行的作业已执行的毫秒数（没有时为 0，
// 读时持该引擎的 VidJobLock 取作业的启动时刻）；RkgVidResettingOf 为 1 表示该引擎的复位待处理或正在进行。按引擎号取
// （节点 1 用引擎 0，节点 2 用引擎 1）。RkgVidJobResume 推动指定引擎的队列（复位与整卡复位之后调用，PASSIVE）。
ULONG    RkgVidJobElapsedMsOf(struct _GPU_DEVICE *Dev, ULONG EngIx);
BOOLEAN  RkgVidResettingOf(struct _GPU_DEVICE *Dev, ULONG EngIx);
VOID     RkgVidJobResume(struct _GPU_DEVICE *Dev, ULONG EngIx);
// 按引擎号取引擎描述里 ddi.c 要用的三项（实现在 vdec.c）：RkgVidEngRunning 是本引擎单元的"在运行"标志（与 ISR 的门控
// 同一个）；RkgVidEngSys 是系统接口日志的写法（video_calc.h 的 RKG_VID_ENG_SYS）；RkgVidEngHasResultRing 为真表示本引擎
// 的上下文要挂结果环（描述带结果环回调，即编码核）。引擎号越界时依次返回 FALSE、NULL、FALSE
BOOLEAN  RkgVidEngRunning(struct _GPU_DEVICE *Dev, ULONG EngIx);
const RKG_VID_ENG_SYS *RkgVidEngSys(ULONG EngIx);
BOOLEAN  RkgVidEngHasResultRing(ULONG EngIx);
// 队首作业的影子页表标识（清项之后清 TLB 的判定用，实现在 vdec.c）：调用者持本引擎的 VidJobLock（引擎队列未初始化
//   或队列空时返回 0）。与作业入队时记下的 ShadPa 同一口径——第 2 版的引擎是影子目录的物理地址，AV1 是它的 PTA 页
ULONG64  RkgVidJobHeadShadPa(struct _GPU_DEVICE *Dev, ULONG EngIx);

// ---- 中断屏蔽的补写（实现在 video_hw.c） -----------------------------------------------------------------------------
// 复位之后把两组 IOMMU 的 INT_MASK 写回页错误与总线错两位。硬复位之后两组屏蔽回到 0，不补写则页错误与总线错不再上报
// （engine-reset/design.md 的"复位之后的恢复"表）。窗口没有映射时一笔都不写，返回 STATUS_DEVICE_NOT_READY。
NTSTATUS RkgVidIrqMaskOn(struct _GPU_DEVICE *Dev);
