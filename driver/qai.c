// qai.c：DxgkDdiQueryAdapterInfo 的逐字段应答。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-LC-CAPS
//
// 结构与成员名以 WDK/SDK 头为准。取值要点：分页缓冲段 0、4 KiB；页表段号 0，页表由 VidMm 从系统内存分配，
// 更新模式为 CPU_VIRTUAL；WDDMDEVICECAPS 在 StartDevice 之前就来，仅用编译期常量，依赖硬件的类型返回
// STATUS_DEVICE_NOT_READY；DxgkPhysicalAdapterHandle 按 dxgkrnl 传入的句柄带回；两个 TLB 位报 0；
// QUERYSEGMENT4 首趟仅写 NbSegment；PagingBufferPrivateDataSize 取 64 KiB（分页记录落点不小于 8256 字节，
// 与 ddi.c 系统上下文的 DmaBufferPrivateDataSize 同值）；UMDRIVERPRIVATE 的载荷从偏移 20 起。
//
// 应答规则：下面 16 种类型逐个应答，另有 13 种新增类型（34～46）按回答方式表处理，合计 29 种；其余一律返回
// STATUS_NOT_SUPPORTED、写一行 'I' 日志（同一组合只写第一次；状态非成功时另写一行 'W'），并把类型号记进
// Diag 未知表（回归的 kmtprobe counters 一步据此列出系统问过的类型）。类型 7 仅在报告的电源组件数非 0 时应答，
// 否则落到未知类型（返返回值与计数不变）。
// 输入不够长 → STATUS_INVALID_PARAMETER；输出不够长 → STATUS_BUFFER_TOO_SMALL。除 QUERYSEGMENT4 首趟（仅写
// NbSegment，不访问其它成员）与 PHYSICALADAPTERCAPS（保留 dxgkrnl 带进来的句柄）外，输出先按结构大小清零再填。
// StartDevice 之前（AddDevice 之后 WDDMDEVICECAPS 就会来）只有 UMDRIVERPRIVATE 的 DEVICE_INFO/DEV_QUERY 依赖
// 硬件 → STATUS_DEVICE_NOT_READY；其余全是编译期常量。
// 默认分支另接类型 19 QUERYCOLORIMETRYOVERRIDES：开关 HdrCaps 恰为 1 时按目标 EDID 应答 DXGK_COLORIMETRY
// （RkgQaiColorimetryOverrides，判定与 52 字节应答在纯函数 RkgDispEdidColorimetryQuery 里），开关不设时仍走
// 未知类型分支，返返回值、日志与 Diag 计数都与不接这一类型时相同。判定读写 EDID 缓存时解析一次存下的能力与
// 模式列表（Tgt[].EdidInfo、EdidModes）。
//
// 函数与应答的类型：
//   RkgDxgkQueryAdapterInfo           计数、按类型分发，返回前写去重日志
//   RkgQaiDriverCaps                  (1) DRIVERCAPS
//   RkgQaiQuerySegment4               (11) QUERYSEGMENT4
//   RkgQaiGpuMmuCaps                  (13) GPUMMUCAPS
//   RkgQaiPageTableLevelDesc          (14) PAGETABLELEVELDESC
//   RkgQaiPhysicalAdapterCaps         (15) PHYSICALADAPTERCAPS
//   RkgQaiWddmDeviceCaps              (29) WDDMDEVICECAPS
//   RkgQaiDisplayDriverCapsExtension  (16) DXGK_DISPLAY_DRIVERCAPS_EXTENSION
//   RkgQaiDisplayIdDescriptor         (20) DXGK_QUERYDISPLAYIDIN/OUT
//   RkgQaiColorimetryOverrides        (19) DXGK_QAITARGETIN → DXGK_COLORIMETRY
//   RkgQaiUmdPrivate                  (0) UMDRIVERPRIVATE
//   RkgQaiNumPowerComponents          (6) NUMPOWERCOMPONENTS
//   RkgQaiPowerComponentInfo          (7) POWERCOMPONENTINFO
//   RkgQaiHistoryBufferPrecision      (10) HISTORYBUFFERPRECISION
//   RkgQaiGpuVersion                  (27) GPUVERSION
//   RkgQaiNodePerfData                (24) DXGK_NODE_PERFDATA
//   RkgQaiAdapterPerfData             (25) DXGK_ADAPTER_PERFDATA
//   RkgQaiAdapterPerfDataCaps         (26) DXGK_ADAPTER_PERFDATACAPS
//   RkgQaiNewType                     (34)～(46) 按 ddilevel.h 的回答方式表
//   RkgQaiTypeName / RkgQaiPrivTypeName / RkgQaiSeg4Before / RkgQaiLogCall
//                                     日志：每次调用一行 'I' "qai: type N (名字) in X out Y -> 0x状态"；
//                                     QUERYSEGMENT4 另记首趟/第二趟与 NbSegment/Stride，UMDRIVERPRIVATE
//                                     另记子类型；状态不是 STATUS_SUCCESS 时再记一行 'W'
//                                     "ddi: QueryAdapterInfo -> 0x状态"。
//
// RkgQaiNodePerfData 按报出的节点受理：报出的节点序（0 到节点数减一）都答，节点序不在其中的按参数无效拒绝，
//   同一原因仅写第一次。Frequency 取所选 GPU 时钟，MaxFrequency 取上限档（单位 Hz）。
// RkgQaiAdapterPerfData 除 PowerStateOverride（1）与 GPU 温度外全 0。
// RkgQaiDisplayDriverCapsExtension、RkgQaiDisplayIdDescriptor 仅在 GpuDisplay = 1 时应答：前者全 0 返回
//   STATUS_SUCCESS，后者对上报的子设备返返回 Length 0 + STATUS_SUCCESS（走 EDID，无 DisplayID）；GpuDisplay = 0
//   时返返回 STATUS_NOT_SUPPORTED。
// RkgQaiColorimetryOverrides 按目标 EDID 的原色、HDR 静态元数据的亮度与色度块的 BT.2020 位填；开关 HdrCaps = 1
//   时才应答。读写缓存时解析一次存下的能力与模式列表，不要求模式表已经生成。
// RkgQaiUmdPrivate 的 VERSION/DEVICE_INFO 调 engine.c 的 RkgIo_VERSION/RkgIo_DEVICE_INFO，DEV_QUERY 调
//   RkgEngineQueryInfo。
// RkgQaiDriverCaps 在 GpuDisplay = 1 且 vop_mmu 就绪时另置 SupportDirectFlip；RkgQaiQuerySegment4 的光圈段
// 标志字经 RkgQaiApertureSegFlags 加 DirectFlip 位。
// 光圈段：vop_mmu 就绪后 RkgQaiQuerySegment4 仅报一个光圈段：基址是页表规划里的光圈 IOVA 基址、长 1 GiB、
// 带 DirectFlip 位；RkgQaiDriverCaps 的 ApertureSegmentCommitLimit 随之取 1 GiB，SupportDirectFlip、
// FlipIndependent 与 DisplayableSupport 的条件为"就绪，或第 2 段存在"，SectionBackedPrimary 报 1。两处的
// 就绪判据共用 RkgQaiApertureReady（就绪位、页表已建、基址装得下 1 GiB）：表没建或基址不足时按未就绪报，
// 段描述与 ApertureSegmentCommitLimit 都用 256 MiB。未就绪时段描述与四组能力位都取基址 0、256 MiB 的光圈段
// 加第 2 段。
// RkgQaiDriverCaps 在 GpuDisplay = 1 时如实填 PresentationCaps：不做屏幕到屏幕位块（NoScreenToScreenBlt、
// NoOverlapScreenBlt）与无硬件 GDI 加速（DriverSupportsCddDwmInterop）；开关为 0 时逐位不变。
// RkgQaiDriverCaps 在 HwCursor = 1 且光标图层已绑上时报硬件光标（MaxPointerWidth/Height 64、PointerCaps
// 三种）；HwCursor = 0 时这三项保持 0。
// 接口版本：DRIVERCAPS 与 WDDMDEVICECAPS 两处 WDDMVersion 由 ddilevel.h 按接口级别求
// （RkgDdiLevelWddmVersion），不写死某一档。文件开头的 C_ASSERT 锁定各档结构的大小与关键偏移：
// PHYSICALADAPTERCAPS 在 2.7 起为 32 字节（2.6 为 24），DRIVERCAPS 在 2.9 起为 592 字节（此前 584）。
// 2.7～3.2 新增的能力位逐位核对，取值与理由见 RkgQaiDriverCaps 末尾：2.7 与 2.8 的两位显式置 0，2.9 的
// MaxHwQueuedFlips 与 HwQueuedFlipCaps 报 0，3.1 的三位不写、靠 RtlZeroMemory。例外是 2.4 的
// SupportContextlessPresent：呈现驱动报 1（挂在 DxgkDdiPresent 上的变体），见 RkgQaiDriverCaps；3.2 的
// CursorDoesNotSupportXorBlendWithMultiPlaneOverlay 也报 1：报告硬件光标时形状一律转成预乘 ARGB 再混合，
// 做不出与多平面叠加的异或混色，同样见 RkgQaiDriverCaps。
// 2.9～3.2 新增的查询类型 34～46 各有专门回答：34、35 成功，36～46 返回不支持并写原因。回答方式与原因在
// ddilevel.h 的 RkgQaiAnswerInfo 里按类型与编译级别给；第一次被问写一行，之后仅计数。
// RkgQaiDriverCaps 按 Parameters\GpuPv 置 MemoryManagementCaps.ParavirtualizationSupported（缺省开，写 0 关闭；关闭时该位为 0，
// 其余位不变）；RkgQaiLogVirtual 对系统带 VirtualMachineData / SecureVirtualMachine 来的查询，每种类型仅记
// 一行，之后仅计数（Eng->Pv.QaiCount）。
// 包含顺序在 wddmif.h 之前：d3dkmddi.h 用 DXGKDDI_INTERFACE_VERSION 选布局，没有全局宏时 ddilevel.h 按
// RKG_DDI_LEVEL 回退（单文件编译用）。
#include "ddilevel.h"
#include "wddmif.h"
#include "dispout.h"          // 读 Dev->Disp->GpuDisplay 与 PortMask（StartDevice 缓存的开关结果）
#include "pwrsave.h"          // 段保留标志的组合判定 RkgPsSegPreserve（与主机单测 KMD-HIB-SEGF 组共用一份）
#include "vopmmu.h"           // 光圈段：就绪位 RkgVopMmuReady 与页表规划里的光圈 IOVA 基址 RkgVopMmuTablePlan
#include "gputhermal.h"       // ADAPTERPERFDATA 的温度与 ADAPTERPERFDATA_CAPS 的两项温度（单位 0.1 °C）
#include "hwq.h"              // VID-ENG-NODE：RKG_HWSCH_ON（传给 RkgVidNodeLayoutEng 与 Nodes == 1 诊断行）
#include "escape_calc.h"      // 日志去重表 RkgLogDedupClaim 与键 RkgQaiLogKey（与主机单测同一份）
#include "histbuf.h"          // 类型 10 的出参规划：每个节点 4 字节的精度与写出的值（与主机单测同一份）
#include "dispout_hwfq.h"     // 硬件翻转队列的声明判定（RkgHwfqCalcDeclare）、原因串与开关取值

// 段与页表（QUERYSEGMENT4 与 PAGETABLELEVELDESC 两类查询的取值）
// 光圈段的两个长度与段描述同一处（dispout_calc.h 的 RKG_DISP_APERTURE_SEG_SIZE 与
// RKG_DISP_APERTURE_SEG_SIZE_READY，由 RkgDispCalcApertureSeg 合成）。下面的别名只给未就绪的 256 MiB 一个名字：
// 它同时是 DRIVERCAPS.ApertureSegmentCommitLimit 在这条路径上的取值。
#define RKG_QAI_APERTURE_SIZE        RKG_DISP_APERTURE_SEG_SIZE   // 未就绪：光圈段 256 MiB（纯簿记）
#define RKG_QAI_PAGING_BUFFER_SEG    0u                 // 分页缓冲放 0 号段（物理连续内存，取值与 COS 相同）
#define RKG_QAI_PAGING_BUFFER_SIZE   4096u              // 4 KiB（取值与 COS 相同）
#define RKG_QAI_PAGING_PRIVATE_SIZE  (64u * 1024)       // 分页记录落点，不小于 8256 字节；与 ddi.c 系统上下文的 DmaBufferPrivateDataSize 同值
#define RKG_QAI_PT_SEGMENT_ID        0u                 // 页表段号 0：页表由 VidMm 从系统内存分配，更新模式为 CPU_VIRTUAL。
                                                        // COS 缺省报 2：本驱动只报一个段时报 2，MCDM 变体在 StartDevice
                                                        // 成功后蓝屏、Display 变体在 AddAdapter 被拒（开发板实测）。
#define RKG_QAI_PT_LEVELS            4u                 // LPAE 4 级 × 9 位 × 4 KiB（叶表为第 0 级）
#define RKG_QAI_INTERNAL_VA_START    0x800000000000ull  // 2^47
#define RKG_QAI_INTERNAL_VA_END      0x1000000000000ull // 2^48

C_ASSERT(RKG_QAI_PAGING_PRIVATE_SIZE >= FIELD_OFFSET(RKG_PAGING_REC, Pte) + 512u * sizeof(DXGK_PTE));

// 本文件填的三个结构的大小与关键偏移（数值按同一份头文件在不同接口级别各编一次读出）。
// 2.7 的 PHYSICALADAPTERCAPS 在末尾有 VirtualCopyNodeIndex（4 字节，因 HANDLE 对齐整构成 32 字节）；QUERYSEGMENT4 的输出与段描述不变。
// 2.7 加的位在别处：DRIVERCAPS 的 MiscCaps 有 IndependentVidPnVSyncControl、VIDMMCAPS 有 IoMmuSecureModeRequired，
// 位域撑在原字节里。头文件一改就编不过。[SDK: shared/d3dkmddi.h]
// 下面按接口级别核这几条。2.9 在 DRIVERCAPS 末尾加 MaxHwQueuedFlips 与 HwQueuedFlipCaps（4 + 4 字节，584 -> 592），
// 3.0、3.1、3.2 仅加位域与初始化表的槽位，DRIVERCAPS 仍是 592；WDDMVersion 的偏移五档都是 336。
#if RKG_DDI_LEVEL == 27
C_ASSERT(sizeof(DXGK_DRIVERCAPS) == 584);                                          // 2.6 与 2.7 相同
#else
C_ASSERT(sizeof(DXGK_DRIVERCAPS) == 592);                                          // 2.9 起多 MaxHwQueuedFlips + HwQueuedFlipCaps
#endif
C_ASSERT(FIELD_OFFSET(DXGK_DRIVERCAPS, WDDMVersion) == 336);                       // 五档相同
C_ASSERT(sizeof(DXGK_PHYSICALADAPTERCAPS) == 32);                                  // 2.6 = 24
C_ASSERT(FIELD_OFFSET(DXGK_PHYSICALADAPTERCAPS, VPRPagingNode) == 20);             // 五档相同
C_ASSERT(FIELD_OFFSET(DXGK_PHYSICALADAPTERCAPS, VirtualCopyNodeIndex) == 24);      // 2.7 新增的末尾一项
C_ASSERT(sizeof(DXGK_QUERYSEGMENTOUT4) == 40 && sizeof(DXGK_SEGMENTDESCRIPTOR4) == 96);   // 五档相同
C_ASSERT(sizeof(DXGK_SEGMENTFLAGS) == sizeof(UINT));
C_ASSERT(RKG_DDI_LOCAL_BUDGET_GROUP_IFACE == DXGKDDI_INTERFACE_VERSION_WDDM2_0);
C_ASSERT(DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_0);

// ---- (1) DRIVERCAPS（全部成员逐个过；未列出的 = 0） ---------------------------------------------------------------------
// VID-ENG-NODE：节点表与节点数（docs\video\engine\nodes）。视频单元按引擎号的固定次序报告成适配器上连续的节点 1、2、3……：
//   vdec0（VDPU381）、AV1（VDPU981）、编码核 0（VEPU580）、vdec1、编码核 1、VDPU121、rkjpegd、四个 VEPU121 核、RGA3 两核、
//   IEP2；能收作业的单元依次编成节点，跳过的单元不占号。vdec0 不上电时 AV1 与 vdec1 不进表（电源域挂在 PD_VDPU 下）；
//   编码核 0 走自己的电源域，与 vdec0、AV1 互不依赖。第二引擎（vdec1、编码核 1、RGA3 核 1）不占节点序，只进主引擎那一项
//   的引擎集合。判定是 video_calc.h 的纯函数 RkgVidNodeLayoutEng（按引擎号的"能收作业"数组与两项判定）。
//   StartDevice 在视频与编码的上电链之后调 RkgVidNodesSet 取输入建一次节点表，写进 GPU_VIDEO.NodeTable 与 .NodeCount；
//   StopDevice 清零。节点数上限 RKG_VID_NODE_COUNT_MAX = 12（含节点 0）；查询只读字段，字段为 0 时（StartDevice 之前）一律
//   按 1 回答，同一查询在一次 StartDevice 之内结果不变。系统在启动设备返回之后才来取 DRIVERCAPS（开发板实测
//   "start device: OK" 早于 "type 1 (DRIVERCAPS)"）。
ULONG
RkgVidNodes (PGPU_DEVICE Dev)
{
  ULONG Nodes = (ULONG)InterlockedCompareExchange(&Dev->Vid.NodeCount, 0, 0);

  return (Nodes != 0) ? Nodes : 1u;                  // StartDevice 定下之前（与 StopDevice 之后）一律按 1 回答
}

// StartDevice 在 GPU bringup 与视频、编码的上电链之后调一次，建节点表写进 Dev->Vid.NodeTable，再用一次交换发布
// Dev->Vid.NodeCount；StopDevice 清零，下一次 StartDevice 按当时的开关与上电结果重建。节点表在一次 StartDevice 之内不变
// （系统在 StartDevice 之后查询 DRIVERCAPS），D0 时视频上电失败由视频节点的建上下文与提交入口按"视频不在运行"拒绝。
// 节点数一行、每个视频节点一行与没有起来的单元各自的原因行在这里写，每次 StartDevice 一次。
VOID
RkgVidNodesSet (PGPU_DEVICE Dev)
{
  RKG_VID_NODE_TABLE Tab;
  ULONG              Nodes;
  char               List[RKG_VID_NODE_COUNT_MAX * 24u + 1u];    // 每项不超过 20 字节（", node 10 VEPU121-0"），节点数加一
  char               RtList[RKG_VID_RTPM_COMP_MAX * 40u + 1u];   // 每项不超过 32 字节（", 15 = node 5 RKJPEGD (F0/F1)"）
  uint32_t           UpEng[RKG_VID_ENGINE_SLOTS] = { 0u };   // 按引擎号的"已上电"；还没有引擎描述的引擎保持 0
  uint32_t           Up;
  uint32_t           Av1;
  uint32_t           Enc;
  uint32_t           HwSch;
  uint32_t           Mcdm;
  uint32_t           Ord;
  uint32_t           K;
  uint32_t           Reported;
  uint32_t           DispIndex;
  uint32_t           DispMode;
  uint32_t           Invalid;

  // 运行时电源的开关在这里读一次：组件数与节点表一样在一次启动设备之内不能变，回到 D0 不重读（device.c 的 D0 调
  //   RkgVidSwitchesRead、RkgVidRtpmResume 与 RkgVidRtpmOnDemandArm，不调本函数）。开关为 0 或 2（缺省）时组件不报给系统，
  //   但组件表照建——按需上电就按这张表进出 F0（RkgVidRtpmModeEffective），两种查询与能力位与没有运行时电源时相同
  RkgVidRtpmSwitchRead(Dev);
  // 整个 GPU 的运行时电源开关（Parameters\GpuRtpm）同处读一次：它与 VideoRtpm、DisplayRtpm 共同决定报告数
  RkgGpuRtpmSwitchRead(Dev);
  // 每个引擎的单元"能不能收作业"：开关要求上电（Enable 为 1）且没有标为失效。**不看是否已经上电**——单元按需上电，
  //   建节点表的时候一个单元都还没上电；节点与能力因此与电源状态无关，上电失败的单元在标为失效之后的下一次启动设备
  //   不再报它的节点与能力（原因行在本函数末尾写）
  Up = ((Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable != 0u) &&
        (Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  // AV1 与编码核 0 同理：各自的开关与失效状态决定它占不占节点号
  Av1 = ((Dev->Vid.Unit[RKG_VID_UNIT_AV1].Enable != 0u) &&
         (Dev->Vid.Unit[RKG_VID_UNIT_AV1].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  Enc = ((Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Enable != 0u) &&
         (Dev->Vid.Unit[RKG_VID_UNIT_VENC0].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  // 硬件调度开关（用于透传给 RkgVidNodeLayoutEng 及 Nodes == 1 诊断行）。WDDM 混合调度下节点 0 走硬件队列，
  //   视频节点在 GetNodeMetadata 中报 ContextSchedulingSupported = 0 仍走软件调度，HwSch = 1 不再抑制视频节点与按需上电
  HwSch = (Dev->Eng != NULL && Dev->Eng->HwSch == RKG_HWSCH_ON) ? 1u : 0u;
#if defined(RKG_MCDM) && RKG_MCDM
  Mcdm = 1u;
#else
  Mcdm = 0u;
#endif
  UpEng[RKG_VID_ENGINE_VDEC0] = Up;
  UpEng[RKG_VID_ENGINE_AV1] = Av1;
  UpEng[RKG_VID_ENGINE_VENC0] = Enc;
  // vdec1 是节点 1 的第二引擎，不占节点序：它能不能收作业只进节点 1 的引擎集合（video_calc.h 的 RkgVidNodeLayoutEng
  //   按主引擎编号，vdec0 的开关为 0 时它的这一项不进任何集合）
  UpEng[RKG_VID_ENGINE_VDEC1] = ((Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Enable != 0u) &&
                                 (Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  // 编码核 1 是单独的电源单元，同样是编码节点的第二引擎，不占节点序（主引擎编码核 0 不占节点时它不属于任何集合）
  UpEng[RKG_VID_ENGINE_VENC1] = ((Dev->Vid.Unit[RKG_VID_UNIT_VENC1].Enable != 0u) &&
                                 (Dev->Vid.Unit[RKG_VID_UNIT_VENC1].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  // VDPU121 与 rkjpegd 是各自的主引擎，接在编码节点之后
  UpEng[RKG_VID_ENGINE_VDPU121] = ((Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].Enable != 0u) &&
                                   (Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  UpEng[RKG_VID_ENGINE_JPEGD] = ((Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].Enable != 0u) &&
                                 (Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  // VEPU121 四核与 RGA3 两核：RkgVidSwitchesRead 已按共用开关与核掩码（VideoJpegeCores / VideoRgaCores）为每核填好
  //   Enable，这里统一按每核 Enable 与失效状态建表；RGA3 核 1 是第二引擎，主引擎核 0 未进表时不报 "RGA3" 节点
  for (K = 0u; K < RKG_VID_JPEGE_CORES; K++) {
    UpEng[RKG_VID_ENGINE_JPEGE0 + K] = ((Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0 + K].Enable != 0u) &&
                                        (Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0 + K].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  }
  for (K = 0u; K < RKG_VID_RGA3_CORES; K++) {
    UpEng[RKG_VID_ENGINE_RGA3_0 + K] = ((Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0 + K].Enable != 0u) &&
                                        (Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0 + K].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  }
  // IEP2 是主引擎，接在 RGA3 节点之后
  UpEng[RKG_VID_ENGINE_IEP2] = ((Dev->Vid.Unit[RKG_VID_UNIT_IEP2].Enable != 0u) &&
                                (Dev->Vid.Unit[RKG_VID_UNIT_IEP2].State != RKG_VID_ST_BROKEN)) ? 1u : 0u;
  Nodes = (ULONG)RkgVidNodeLayoutEng(UpEng, HwSch, Mcdm, &Tab);
  Dev->Vid.NodeTable = Tab;
  // 运行时电源的组件表与节点表在同一处同一次建立：组件 0 是节点 0（只有 F0），其后每个视频节点一个组件（F0、F1）。
  //   开关为 0 或 2 时表照建、不报告（0 由 RkgVidRtpmModeEffective 映射为驱动自管）；没有视频节点时一个组件都不建，
  //   GpuRtpm 为 1 时另补组件 0。
  //   显示控制器组件（开关 Parameters\DisplayRtpm = 1 时）接在视频的组件之后，由 RkgRtpmCompBuildAll 合表；显示开关
  //   取显示上下文里已读的原值（Disp 为空或 GpuDisplay 为 0 时按 0），只有 1 生效，其它取值按 0 并写一行 W。
  //   表在发布节点数之前建好：读到节点数非 0 的调用者一定读到已经建好的组件表
  Reported = 0u;
  DispIndex = RKG_RTPM_INDEX_NONE;
  Invalid = 0u;
  DispMode = ((Dev->Disp != NULL) && (Dev->Disp->GpuDisplay != 0)) ? Dev->Disp->Rtpm : RKG_RTPM_DISPLAY_OFF;
  Dev->Vid.Rtpm.Count = RkgRtpmCompBuildAll(RkgVidRtpmModeEffective(Dev->Vid.Rtpm.Mode), DispMode, &Tab, &Reported,
                                            &DispIndex, &Invalid, Dev->Vid.Rtpm.Comp);
  // GpuRtpm = 1 时组件 0 要向系统报两个 F 状态：合表的报告数为 0 时置 1（组件数至少为 1，表为空时补建组件 0 的表项）。
  //   组件 0 的表项不改（StateCount 1、Flags 0），对系统的应答由 RkgQaiPowerComponentInfo 按 RkgGpuRtpmComp0 另行给出
  {
    uint32_t Count = Dev->Vid.Rtpm.Count;

    RkgGpuRtpmCompMerge(Dev->GpuRtpm.Mode, &Count, &Reported, Dev->Vid.Rtpm.Comp);
    Dev->Vid.Rtpm.Count = Count;
  }
  Dev->Vid.Rtpm.Reported = Reported;
  Dev->Vid.RtpmDispComp = DispIndex;
  if (Dev->Disp != NULL) {
    Dev->Disp->PwrComp = DispIndex;
  }
  if (Invalid != 0u) {
    GpuLog('W', "disp.pwr: device %p: Parameters\\DisplayRtpm value %lu is not 0 or 1: treated as 0, no display "
           "controller component is reported (VideoRtpm %lu, %lu component(s))", Dev, (ULONG)DispMode,
           (ULONG)Dev->Vid.Rtpm.Mode, (ULONG)Dev->Vid.Rtpm.Count);
  }
  InterlockedExchange(&Dev->Vid.NodeCount, (LONG)Nodes);   // 发布：节点表与组件表都已经在前面写好（完全的屏障）
  // 一次启动设备写一行模式与组件清单：开关为 0 时不写（与没有运行时电源时的启动日志相同）
  if (Dev->Vid.Rtpm.Count != 0u) {
    RtList[0] = '\0';
    for (K = 0u; K < Dev->Vid.Rtpm.Count; K++) {
      const RKG_VID_RTPM_COMP *C = &Dev->Vid.Rtpm.Comp[K];
      char                     Part[48];

      if (C->Kind == RKG_RTPM_KIND_DISPLAY) {
        (VOID)RtlStringCchPrintfA(Part, ARRAYSIZE(Part), "%s%lu = display %s (F0%s)", (K == 0u) ? "" : ", ", (ULONG)K,
                                  RkgVidRtpmCompText(C->Name), (C->StateCount > 1u) ? "/F1" : "");
      } else {
        (VOID)RtlStringCchPrintfA(Part, ARRAYSIZE(Part), "%s%lu = node %lu %s (F0%s)", (K == 0u) ? "" : ", ",
                                  (ULONG)K, (ULONG)C->Node, RkgVidRtpmCompText(C->Name),
                                  (C->StateCount > 1u) ? "/F1" : "");
      }
      (VOID)RtlStringCchCatA(RtList, ARRAYSIZE(RtList), Part);
    }
    GpuLog('I', "video: rtpm: mode %lu (Parameters\\VideoRtpm), %lu component(s): %s; reported %lu",
           (ULONG)Dev->Vid.Rtpm.Mode, (ULONG)Dev->Vid.Rtpm.Count, RtList, (ULONG)Dev->Vid.Rtpm.Reported);
  }
  // 整个 GPU 的运行时电源一行：开关为 0 时不写（与没有本模块时的启动日志相同）
  if (Dev->GpuRtpm.Mode != RKG_GPU_RTPM_MODE_OFF) {
    GpuLog('I', "gpu rtpm: start: mode %lu (GpuRtpm %lu), component 0 %s, idle %lu ms", (ULONG)Dev->GpuRtpm.Mode,
           (ULONG)Dev->GpuRtpm.RawValue,
           (Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_WDDM) ? "reported with 2 F states" : "reports F0 only",
           (Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_DRIVER) ? (ULONG)RKG_GPU_RTPM_IDLE_MS : 0ul);
  }
  // 显示控制器组件一行：报在第几个组件，或没有报；带显示开关与视频开关的取值和表里的组件数
  if (DispIndex != RKG_RTPM_INDEX_NONE) {
    GpuLog('I', "disp.pwr: display power component reported as component %lu (DisplayRtpm %lu, VideoRtpm %lu, "
           "components %lu)", (ULONG)DispIndex, (ULONG)DispMode, (ULONG)Dev->Vid.Rtpm.Mode,
           (ULONG)Dev->Vid.Rtpm.Count);
  } else {
    GpuLog('I', "disp.pwr: display power component not reported (DisplayRtpm %lu, VideoRtpm %lu, components %lu)",
           (ULONG)DispMode, (ULONG)Dev->Vid.Rtpm.Mode, (ULONG)Dev->Vid.Rtpm.Count);
  }
  // 没有报出的单元各自一行原因（每次启动设备一次）。按需上电之后一个单元在第一次被用到时才上电，所以这里的原因只有两类：
  //   开关没有要求上电（正常配置，写 I），或单元在上一次用到时上电失败、已经标为失效（写 W，步骤与读数在那一次的
  //   结论行里，见 video_hw.c 的 RkgVidUnitReadyLog）。第二引擎的开关要求上电而主引擎不占节点时另写一行：它不报节点、
  //   不收作业
  if (Up == 0u) {
    if (Mcdm != 0u) {
      GpuLog('I', "vdec: node 1 not reported: compute-only variant (RKG_MCDM), it has no 3D or present DDI either");
    } else if (Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State == RKG_VID_ST_BROKEN) {
      GpuLog('W', "vdec: VDPU381 not reported: the unit is marked broken since its last power-on failure "
             "(Parameters\\VideoEnable -> VideoEnable=%lu, State=%lu); the encoder node is reported without it",
             Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable, Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State);
    }
  }
  if (Av1 == 0u && Up != 0u) {
    // vdec0 在表里、AV1 没有：开关显式写 0 是正常配置（值不存在时按缺省 1，走不到这一支），写 I；单元被标为失效写 W。编码节点也在表里时这一行
    //   点名单元而不写节点序（"node 2 not reported" 会指错单元）
    if (Dev->Vid.Unit[RKG_VID_UNIT_AV1].Enable == 0u) {
      if (Enc != 0u) {
        GpuLog('I', "vdec: VDPU981 not reported: Parameters\\VideoAv1 is off (Av1Enable=0, Av1State=%lu), the AV1 unit "
               "is powered up on first use only when the switch is on", Dev->Vid.Unit[RKG_VID_UNIT_AV1].State);
      } else {
        GpuLog('I', "vdec: node 2 not reported: Parameters\\VideoAv1 is off (Av1Enable=0, Av1State=%lu)",
               Dev->Vid.Unit[RKG_VID_UNIT_AV1].State);
      }
    } else {
      if (Enc != 0u) {
        GpuLog('W', "vdec: VDPU981 not reported: the unit is marked broken since its last power-on failure "
               "(Parameters\\VideoAv1 -> Av1Enable=%lu, Av1State=%lu)", Dev->Vid.Unit[RKG_VID_UNIT_AV1].Enable,
               Dev->Vid.Unit[RKG_VID_UNIT_AV1].State);
      } else {
        GpuLog('W', "vdec: node 2 not reported: the unit is marked broken since its last power-on failure "
               "(Parameters\\VideoAv1 -> Av1Enable=%lu, Av1State=%lu)", Dev->Vid.Unit[RKG_VID_UNIT_AV1].Enable,
               Dev->Vid.Unit[RKG_VID_UNIT_AV1].State);
      }
    }
  }
  if (Enc == 0u && Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Enable != 0u) {
    GpuLog('W', "vdec: VEPU580 not reported: the unit is marked broken since its last power-on failure "
           "(Parameters\\VideoEnc -> EncEnable=%lu, EncState=%lu)", Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Enable,
           Dev->Vid.Unit[RKG_VID_UNIT_VENC0].State);
  }
  if (UpEng[RKG_VID_ENGINE_VDPU121] == 0u && Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].Enable != 0u) {
    GpuLog('W', "vdec: VDPU121 not reported: the unit is marked broken since its last power-on failure "
           "(Parameters\\VideoLegacy -> LegacyEnable=%lu, LegacyState=%lu)", Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].Enable,
           Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].State);
  }
  if (UpEng[RKG_VID_ENGINE_JPEGD] == 0u && Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].Enable != 0u) {
    GpuLog('W', "vdec: RKJPEGD not reported: the unit is marked broken since its last power-on failure "
           "(Parameters\\VideoJpeg -> JpegEnable=%lu, JpegState=%lu)", Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].Enable,
           Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].State);
  }
  // VEPU121 四核：共用开关（VideoJpege -> JpegeEnable）为 1 而某一核没有报出，每核各一行（每次启动设备一次）。核不在
  //   VideoJpegeCores 掩码里是正常配置（写 I 写出掩码与核号）；被选中而单元被标为失效写 W；共用开关为 0 不写行
  for (K = 0u; K < RKG_VID_JPEGE_CORES; K++) {
    if (UpEng[RKG_VID_ENGINE_JPEGE0 + K] != 0u || Dev->Vid.JpegeEnable == 0u || Mcdm != 0u) {
      continue;                          // 这一核的节点已报出，或共用开关为 0，或只计算变体不报视频节点
    }
    if ((Dev->Vid.JpegeCores & (1u << K)) == 0u) {
      GpuLog('I', "vdec: VEPU121-%lu not reported: Parameters\\VideoJpegeCores 0x%lx does not select core %lu "
             "(JpegeEnable=%lu)", K, Dev->Vid.JpegeCores, K, Dev->Vid.JpegeEnable);
    } else {
      GpuLog('W', "vdec: VEPU121-%lu not reported: the unit is marked broken since its last power-on failure "
             "(Parameters\\VideoJpege -> JpegeEnable=%lu, JpeState=%lu)", K, Dev->Vid.JpegeEnable,
             Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0 + K].State);
    }
  }
  // vdec1 是节点 1 的第二引擎，不占节点序，两个没有接入的原因各写一行（每次启动设备一次）：开关要求上电而节点 1 不
  //   存在（VideoEnable 为 0 或被标为失效）——它上电、不报节点、不收作业；单元被标为失效——节点 1 只有 vdec0 一个引擎
  if (UpEng[RKG_VID_ENGINE_VDEC1] != 0u && Up == 0u && Mcdm == 0u) {
    GpuLog('W', "vdec: vdec1 is enabled but node 1 does not exist (VideoEnable=%lu, State=%lu): the second decode core "
           "takes no jobs and is not reported", Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable,
           Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].State);
  }
  if (UpEng[RKG_VID_ENGINE_VDEC1] == 0u && Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Enable != 0u) {
    GpuLog('W', "vdec: vdec1 not joined to node 1: the unit is marked broken since its last power-on failure "
           "(Parameters\\VideoDec1 -> Dec1Enable=%lu, Dec1State=%lu)", Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Enable,
           Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].State);
  }
  // 编码核 1 是编码节点的第二引擎，同样不占节点序，两个没有接入的原因各写一行（每次启动设备一次）
  if (UpEng[RKG_VID_ENGINE_VENC1] != 0u && Enc == 0u && Mcdm == 0u) {
    GpuLog('W', "vdec: venc1 is enabled but the encoder node does not exist (VideoEnc=%lu, EncState=%lu): the second "
           "encode core takes no jobs and is not reported", Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Enable,
           Dev->Vid.Unit[RKG_VID_UNIT_VENC0].State);
  }
  if (UpEng[RKG_VID_ENGINE_VENC1] == 0u && Dev->Vid.Unit[RKG_VID_UNIT_VENC1].Enable != 0u) {
    GpuLog('W', "vdec: venc1 not joined to the encoder node: the unit is marked broken since its last power-on "
           "failure (Parameters\\VideoEnc1 -> Enc1Enable=%lu, Enc1State=%lu)", Dev->Vid.Unit[RKG_VID_UNIT_VENC1].Enable,
           Dev->Vid.Unit[RKG_VID_UNIT_VENC1].State);
  }
  // RGA3：共用开关（VideoRga -> RgaEnable）为 0 时一个原因行都不写。核 0 是 "RGA3" 节点的主引擎：VideoRgaCores 只选核 1
  //   （不含核 0）时不报 "RGA3" 节点、核 1 单独不收作业；核 0 被选中而标为失效同样不报节点；核 1 被选中而标为失效时节点仍报出，
  //   但引擎集合只有核 0 一位
  if (Dev->Vid.RgaEnable != 0u && Mcdm == 0u) {
    if (UpEng[RKG_VID_ENGINE_RGA3_0] == 0u) {
      if ((Dev->Vid.RgaCores & 0x1ul) == 0ul) {
        GpuLog('W', "vdec: RGA3 not reported: Parameters\\VideoRgaCores 0x%lx does not select core 0 (the node's "
               "master engine); core 1 alone does not report the RGA3 node or take jobs (RgaEnable=%lu)",
               Dev->Vid.RgaCores, Dev->Vid.RgaEnable);
      } else {
        GpuLog('W', "vdec: RGA3 not reported: the unit is marked broken since its last power-on failure "
               "(Parameters\\VideoRga -> RgaEnable=%lu, Parameters\\VideoRgaCores 0x%lx selects core 0: 1, "
               "Rga0State=%lu)", Dev->Vid.RgaEnable, Dev->Vid.RgaCores, Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0].State);
      }
    }
    if (UpEng[RKG_VID_ENGINE_RGA3_1] == 0u && (Dev->Vid.RgaCores & 0x2ul) != 0ul && UpEng[RKG_VID_ENGINE_RGA3_0] != 0u) {
      GpuLog('W', "vdec: rga3 core 1 not joined to the RGA3 node: VideoRgaCores selects core 1 but the unit is marked "
             "broken since its last power-on failure (Rga1State=%lu); the node has one engine",
             Dev->Vid.Unit[RKG_VID_UNIT_RGA3_1].State);
    }
  }
  if (UpEng[RKG_VID_ENGINE_IEP2] == 0u && Dev->Vid.Unit[RKG_VID_UNIT_IEP2].Enable != 0u) {
    GpuLog('W', "vdec: IEP2 not reported: the unit is marked broken since its last power-on failure "
           "(Parameters\\VideoIep -> IepEnable=%lu, IepState=%lu)", Dev->Vid.Unit[RKG_VID_UNIT_IEP2].Enable,
           Dev->Vid.Unit[RKG_VID_UNIT_IEP2].State);
  }
  // 节点数一行，后面每个视频节点一行（两引擎节点再加一行引擎集合）。
  //   节点清单按节点表生成：报 2、3 个节点时的文字与并入编码之前逐字相同
  if (Nodes == 1u) {
    GpuLog('I', "vdec: nodes 1 (video not available): unit not running (VideoEnable=%lu, HwSch=%lu, compute-only=%u)",
           Dev->Vid.Unit[RKG_VID_UNIT_VDEC0].Enable, (Dev->Eng != NULL) ? Dev->Eng->HwSch : 0ul, Mcdm);
  } else {
    List[0] = '\0';
    for (Ord = RKG_VID_NODE_DECODE; Ord < (uint32_t)Nodes; Ord++) {
      char Part[48];

      (VOID)RtlStringCchPrintfA(Part, ARRAYSIZE(Part), "%snode %u %s", (Ord == RKG_VID_NODE_DECODE) ? "" : ", ", Ord,
                                RkgVidNodeNameText(Tab.Node[Ord].Name));
      (VOID)RtlStringCchCatA(List, ARRAYSIZE(List), Part);
    }
    GpuLog('I', "vdec: nodes %lu (%s)", Nodes, List);
    for (Ord = RKG_VID_NODE_DECODE; Ord < (uint32_t)Nodes; Ord++) {
      uint32_t Set = RkgVidNodeEngines(&Tab, Ord);
      uint32_t Second;

      GpuLog('I', "vdec: node %u = %s (engine %u, unit %u)", Ord, RkgVidNodeNameText(Tab.Node[Ord].Name),
             Tab.Node[Ord].EngIx, Tab.Node[Ord].Unit);
      // 两引擎节点另写一行引擎集合（位掩码与两个引擎）。单引擎节点不写：上一行逐字保持原样，按原文找行的诊断工具、
      //   回归脚本与历史记录不受影响。第二引擎的单元号取 RkgVidJobUnitOfEngine（换成主引擎查节点表），与它在
      //   vdec.c 引擎描述里的单元号相同（vdec1 与编码核 1 的提交私有数据各用主引擎的单元号）
      if (RkgVidMcSetPair(Set, Tab.Node[Ord].EngIx, &Second) == 2u) {
        GpuLog('I', "vdec: node %u engine set 0x%x: engine %u (primary, unit %u), engine %u (second, unit %u)", Ord, Set,
               Tab.Node[Ord].EngIx, Tab.Node[Ord].Unit, Second, RkgVidJobUnitOfEngine(&Tab, Second));
      }
    }
  }
}

// 节点表（GPU_VIDEO 的 NodeTable）：NodeCount 写好之后才对外可见，读它先做一次完全的屏障，拿到的表一定是写者填好的
//   那一份。StartDevice 还没建表（或 StopDevice 已清零）时返回 NULL：调用者按"只有节点 0 存在"处理，视频节点一笔寄存器都不读。
const RKG_VID_NODE_TABLE *
RkgVidNodeTableGet (PGPU_DEVICE Dev)
{
  if (InterlockedCompareExchange(&Dev->Vid.NodeCount, 0, 0) == 0) {
    return NULL;
  }
  return &Dev->Vid.NodeTable;
}

// 光圈段与能力位共用的就绪判据：就绪位已置、页表已建、光圈基址装得下 1 GiB，三者都成立时
//   返回 1，否则返回 0。就绪位、建表与基址在同一条接管路径上确定，正常不会不一致；表没建或基址不足时两处都按未就绪
//   取值，免得段描述（基址 0、256 MiB）与 DRIVERCAPS.ApertureSegmentCommitLimit（1 GiB）互相矛盾。
//   *Plan 可空，页表建好时填规划的拷贝（基址不足时也填，供调用点写原因）；*Why 可空，返回 0 且就绪位为 1 时回原因。
#define RKG_QAI_APERTURE_OK         0u   // 按就绪取值
#define RKG_QAI_APERTURE_NO_TABLE   1u   // 就绪位为 1，页表没有建
#define RKG_QAI_APERTURE_BASE_SHORT 2u   // 就绪位为 1，光圈基址装不下 1 GiB
static uint32_t
RkgQaiApertureReady (_Out_opt_ RKG_VOPMMU_PLAN *Plan, _Out_opt_ uint32_t *Why)
{
  RKG_VOPMMU_PLAN P = { 0 };
  uint32_t        State = RKG_QAI_APERTURE_OK;

  if (Why != NULL) {
    *Why = RKG_QAI_APERTURE_OK;
  }
  if (RkgVopMmuReady() == 0u) {
    return 0u;                                             // 未就绪：正常路径，不写原因
  }
  if (RkgVopMmuTablePlan(&P) == 0u) {
    State = RKG_QAI_APERTURE_NO_TABLE;
  } else {
    if (Plan != NULL) {
      *Plan = P;
    }
    if (P.ApertureBase < RKG_DISP_APERTURE_SEG_SIZE_READY) {
      State = RKG_QAI_APERTURE_BASE_SHORT;
    }
  }
  if (State != RKG_QAI_APERTURE_OK) {
    if (Why != NULL) {
      *Why = State;
    }
    return 0u;
  }
  return 1u;
}

// 声明行只在结论变化时写：DRIVERCAPS 可能被问多次。初值取一个判定得不出的值，第一次一定写。
#if RKG_DDI_LEVEL >= 30
static ULONG RkgQaiHwfqLogDeclared = 0xFFFFFFFFu;
static ULONG RkgQaiHwfqLogReason = 0xFFFFFFFFu;
#endif

static NTSTATUS
RkgQaiDriverCaps (_In_ PGPU_DEVICE Dev, _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  DXGK_DRIVERCAPS *C = (DXGK_DRIVERCAPS *)Out;
  ULONG            DisplayableCaps = 0;            // 3.0 档起声明可显示分配；低档恒 0（进日志）
  uint32_t         VopReady = RkgQaiApertureReady(NULL, NULL);   // 光圈段承载可上屏的分配；判据与段描述共用
#if RKG_DDI_LEVEL >= 29
  uint32_t         HwfqDeclared = 0;               // 硬件翻转队列的声明结果（2.9 起的 MaxHwQueuedFlips）
#endif
#if RKG_DDI_LEVEL >= 30
  // 声明判定的六项输入与原因，日志用（3.0 起才可能非 0）
  uint32_t         HwfqSwitchOn = 0;
  uint32_t         HwfqHwSchActive = 0;
  uint32_t         HwfqOsAllows = 0;
  uint32_t         HwfqMpoCaps = 0;
  uint32_t         HwfqHaveDisp = 0;
  uint32_t         HwfqReason = RKG_HWFQ_DECLARE_NONE;
#endif

  if (OutSize < sizeof(*C)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  RtlZeroMemory(C, sizeof(*C));
  C->HighestAcceptableAddress.QuadPart = 0xFFFFFFFFFFll;      // GPU PA 40 位（mcupt.c 的 PA 检查：PA < 2^40）
  C->MaxAllocationListSlotId = 0;                             // 无分配列表（虚拟寻址）
  // 就绪时光圈段长 1 GiB（段描述里的 Size 与 CommitLimit 同值），未就绪时 256 MiB。两个上限必须一致，
  // VidMm 才按同一额度记账（见 docs/kmd/memory/system-segment/design.md）。
  C->ApertureSegmentCommitLimit = (SIZE_T)((VopReady != 0u) ? RKG_DISP_APERTURE_SEG_SIZE_READY : RKG_QAI_APERTURE_SIZE);
  C->InterruptMessageNumber = 0;                              // 线中断，ISR 的 MessageNumber 恒 0
  C->NumberOfSwizzlingRanges = 0;
  C->SchedulingCaps.MultiEngineAware = 1;
  C->SchedulingCaps.VSyncPowerSaveAware = 0;
  C->SchedulingCaps.PreemptionAware = 1;
  C->SchedulingCaps.NoDmaPatching = 0;                        // MCDM 要求 FALSE
  C->SchedulingCaps.CancelCommandAware = 0;
  C->SchedulingCaps.No64BitAtomics = 0;
  C->SchedulingCaps.LowIrqlPreemptCommand = 1;
  C->SchedulingCaps.HwQueuePacketCap = 0;
  C->MemoryManagementCaps.VirtualAddressingSupported = 1;     // GPU 虚拟寻址
  C->MemoryManagementCaps.GpuMmuSupported = 1;
  C->MemoryManagementCaps.IoMmuSupported = 0;
  // WDDM 1.3 起 MemoryManagementCaps 的 CrossAdapterResource（位 4）：HLK 的 WDDM2.4 Mandatory Caps 在
  // SupportContextlessPresent 之后检查用户态查询 KMTQAITYPE_WDDM_1_3_CAPS 的 SupportCrossAdapterResource（位 5），
  // 这一位取 0 时那一轮在 main.cpp 第 69 行判失败。跨适配器资源由系统与 VidMm 建，本驱动按普通共享分配收下；
  // 本板只有一个 GPU 适配器，两个适配器之间的用法没有在板上运行过。
  C->MemoryManagementCaps.Value |= RkgDdiLevelCrossAdapterResource(RKG_DDI_LEVEL);
  // GPU 半虚拟化的能力位由 Parameters\GpuPv 控制，缺省开（RKG_PV_ON）、写 0 关闭（关闭时为 0）。
  // 置位后系统把本适配器当成可半虚拟化的适配器，来宾的调用经 VMBus 送到这里 [SDK: shared/d3dkmddi.h DXGK_VIDMMCAPS]。
  C->MemoryManagementCaps.ParavirtualizationSupported = (Dev->Eng != NULL && Dev->Eng->GpuPv != 0) ? 1 : 0;
  C->MemoryManagementCaps.DedicatedPagingEngine = 0;          // 软件分页引擎不是专用引擎
  C->MemoryManagementCaps.PagingNode = 0;
  C->GpuEngineTopology.NbAsymetricProcessingNodes = RkgVidNodes(Dev);   // 1～12（含节点 0；VID-ENG-NODE：启动设备之后定，之后不变）
  C->WDDMVersion = (DXGK_WDDMVERSION)RkgDdiLevelWddmVersion(RKG_DDI_LEVEL);   // 按级别：2.7 = 0x2700 …… 3.2 = 0x3200
  // 抢占时对仍在执行被切下包的 CSG 发 SUSPEND，固件在命令流指令之间停下、存现场，重提交认领后从停处继续，所以 DMA 缓冲
  // 可在 draw / dispatch 之间切开：图形报 PRIMITIVE_BOUNDARY、计算报 DISPATCH_BOUNDARY（都是 200，比 DMA 缓冲边界细的最粗一档，
  // D3DKMDT_GRAPHICS_PREEMPTION_GRANULARITY）[SDK: shared/d3dkmdt.h 的 D3DKMDT_GRAPHICS_PREEMPTION_GRANULARITY、D3DKMDT_COMPUTE_PREEMPTION_GRANULARITY]
  // 更细的三角形 / 线程组 / 像素档取决于固件对正在执行的 RUN_* 的挂起粒度，本板未验证，不报。
  C->PreemptionCaps.GraphicsPreemptionGranularity = D3DKMDT_GRAPHICS_PREEMPTION_PRIMITIVE_BOUNDARY;   // 200
  C->PreemptionCaps.ComputePreemptionGranularity = D3DKMDT_COMPUTE_PREEMPTION_DISPATCH_BOUNDARY;      // 200
  C->SupportNonVGA = TRUE;
  C->SupportPerEngineTDR = TRUE;                              // 随之实做 QueryDependentEngineGroup/QueryEngineStatus/ResetEngine
  // 运行时电源（VID-PLAT-RTPM）：报告的组件数非 0 时为真。开关 Parameters\VideoRtpm 为 0 或 2（缺省）、或没有视频节点时
  //   为假，NUMPOWERCOMPONENTS 返回 0，两种查询的回答与能力位与没有运行时电源时相同；为真时系统按组件查
  //   POWERCOMPONENTINFO 并请求 F 状态切换（两个 DDI 无条件登记，能力位为假时系统不会调用）
  C->SupportRuntimePowerManagement = RkgVidRtpmCapsOn((uint32_t)Dev->Vid.Rtpm.Reported) ? TRUE : FALSE;
  C->InternalGpuVirtualAddressRangeStart = RKG_QAI_INTERNAL_VA_START;
  C->InternalGpuVirtualAddressRangeEnd = RKG_QAI_INTERNAL_VA_END;
#if defined(RKG_MCDM) && RKG_MCDM
  C->MiscCaps.ComputeOnly = 1;                                // MCDM 变体（INF Class = ComputeAccelerator）
#else
  C->FlipCaps.FlipOnVSyncMmIo = 1;                            // dxgkrnl CreateRenderCore 对 WDDM >= 2.0 的
                                                              // 非 ComputeOnly 适配器要求此位（缺则 triage 0x2E4 → 0xC000000D）；
                                                              // 0 个 VidPn source，不会真翻转
  // WDDM 2.4 起，呈现驱动要在 MiscCaps 报 SupportContextlessPresent：置位后系统在呈现相关的 DDI 里可能传 NULL
  // 上下文，驱动不能假定上下文存在 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_drivercaps]。
  // 本驱动的呈现路径满足这一条：DxgkDdiPresent 的翻转类（系统合成的帧，DMA 长度 0）不访问上下文也不访问分配，
  // 上下文句柄为空时照旧返回成功；上下文为空时 Blt / ColorFill 走不到拷贝那一段（那里要求 Disp 非空），落到最后
  // 一段返返回 STATUS_NOT_SUPPORTED 并写原因（RkgDxgkPresentStub）。只计算变体不挂 DxgkDdiPresent，不报这一位。
  C->MiscCaps.Value |= (UINT)RkgDdiLevelContextlessPresent(RKG_DDI_LEVEL, 1u);
  // GpuDisplay = 1 时适配器是"完整图形驱动"（渲染 + 显示），按 WDDM 驱动与功能能力表（1.2 起，2.x 沿用）里
  // 对 Full graphics driver 标 M 的显示项补位；缺省 render-only 路径（GpuDisplay = 0）逐位不变。MCDM 是 ComputeOnly，
  // 不走这里（上面 #if 分支），显示能力保持 0。
  //   SupportSmoothRotation（M，Full graphics / Display-only）：用 DxgkDdiUpdateActiveVidPnPresentPath 更新路径旋转，
  //   不需要新建 VidPn（实现见 dispout_vidpn.c；本版仅认 Identity）。旧显示驱动也置此位
  //   （display/disp.c），否则同一张 WDDM 能力表下显示驱动的强制项不齐。
  // 同表标 M 的 SupportDirectFlip 见下面 GpuDisplay 分支：它和 QUERYSEGMENT4 第 2 段的 DirectFlip
  // 标志（RkgDispCalcSegFlags）、翻页路径的提交模式核对（dispout_flip.c）一起才成立，仅置位会变成不实的声明。
  if (Dev->Disp != NULL && Dev->Disp->GpuDisplay != 0) {
    C->SupportSmoothRotation = TRUE;
    // 就绪时声明共享主表面由节（section）承载、不需要 GPU 的备用 VA：光圈段 + 共享主表面 + 不用备用 VA 是这一位的
    // 用途。只在显示变体、显示开启时报；只计算变体（MCDM）要求它为 0，那一支在上面的 #if 里，走不到这里
    // [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/mcdm-implementation-guidelines.md:414]。
    C->MemoryManagementCaps.SectionBackedPrimary = (VopReady != 0) ? 1 : 0;
    // 本驱动不做内核态位块传输——DxgkDdiPresent 对 Blt / ColorFill 返返回 STATUS_NOT_SUPPORTED（ddi.c）。
    // 缺省全 0 的 PresentationCaps 等于声明"支持"（字段名都是 No…，置 1 才是否定），
    // 系统据此把 CDD 的屏幕到屏幕位块呈现发给驱动；失败后源被停用，随后每次 SetDisplayMode 都仅返回成功、
    // 不再调 SetVidPnSourceAddress（[推断]，据反汇编 DXGDEVICE::SetDisplayMode →
    // ADAPTER_DISPLAY::UpdateModeWithPrimary → DXGADAPTER::IsVSyncAvailable）。
    // 如实声明：屏幕到屏幕与重叠的屏幕位块不做；没有硬件 GDI 加速，支持 CDD-DWM 互通。
    // GpuDisplay = 0（渲染专用）时这一整段不执行，PresentationCaps 保持清零后的值。
    C->PresentationCaps.NoScreenToScreenBlt = 1;
    C->PresentationCaps.NoOverlapScreenBlt = 1;
    C->PresentationCaps.DriverSupportsCddDwmInterop = 1;
    // SupportDirectFlip 还要求有可扫描的段。vop_mmu 就绪时光圈段带 DirectFlip 标志，主表面放光圈、
    // 判据是显示开且 vop_mmu 就绪（光圈段承载可显示分配）。未就绪时不报直接翻转支持。
    if (VopReady != 0) {
      RKG_DISP_DFLIP_CAPS Flip;
      uint64_t            SegBytes;
      // 两个能力位由纯函数给（与主机单测 KMD-MEM-ALLOC 组同一份），判据是显示开且 vop_mmu 就绪。类型 28
      // （KMTQAITYPE_INDEPENDENTFLIP_SUPPORT）仅返回 FlipIndependent；
      // WDDM 1.3 及以后的驱动必须置 1 [SDK: shared/d3dkmddi.h DXGK_FLIPCAPS]。
      (VOID)RkgDispCalcDirectFlipCaps(Dev->Disp->GpuDisplay, VopReady, &Flip);
      C->SupportDirectFlip = (Flip.SupportDirectFlip != 0) ? TRUE : FALSE;   // WDDM 1.2 起 Full graphics 的 M 项
      C->FlipCaps.FlipIndependent = Flip.FlipIndependent;
      // 系统按带 DirectFlip 标志的段合计判直接翻转，合计低于 DirectFlipMemoryRequirement（缺省 200 MB）
      // 时在适配器初始化里把 SupportDirectFlip 清 0，且不通知驱动。就绪时带标志的是光圈段（1 GiB）；未就绪时
      // 报的是 256 MiB 的光圈段。驱动只如实报告并警告，不自己改 SupportDirectFlip。
      SegBytes = (VopReady != 0u) ? RKG_DISP_APERTURE_SEG_SIZE_READY : RKG_DISP_APERTURE_SEG_SIZE;
      if (RkgDispCalcDirectFlipSegOk(SegBytes, RKG_DISP_DFLIP_REQ_MB) == 0) {
        GpuLog('W', "qai: direct flip segment %llu MB is below the %u MB threshold: the system clears SupportDirectFlip at "
               "adapter init, direct flip stays off", SegBytes >> 20, RKG_DISP_DFLIP_REQ_MB);
      }
    }
    // HwCursor = 1 且光标图层已绑上（RkgDispStart 在 StartDevice 里绑，DRIVERCAPS 在那之后才问）时报硬件光标：
    // 64×64，单色、彩色、带掩码彩色三种 [SDK: shared/d3dkmddi.h DXGK_DRIVERCAPS]。没报时系统不走硬件光标，两个指针
    // DDI 返回成功不做动作。绑不上（缓冲取不到、布局被拒）也不报：报了而图层不在，光标就看不见。
    if (Dev->Disp->HwCursor != 0 && Dev->Disp->CursorLayer[RKG_DISP_PORT0].Bound != 0) {
      C->MaxPointerWidth = RKG_DISP_CURSOR_SIZE;
      C->MaxPointerHeight = RKG_DISP_CURSOR_SIZE;
      C->PointerCaps.Value = RKG_DISP_CPTR_CAPS;
#if RKG_DDI_LEVEL >= 32
      // 3.2 档的 CursorDoesNotSupportXorBlendWithMultiPlaneOverlay 是"不支持"位：取 1 表示光标不做与多平面叠加的
      // 异或混色。报出硬件光标时，这三种像素都转成预乘 ARGB 再混合（dispout 的
      // RkgDispCalcCursorShapeRow），单色格式 AND 1、XOR 1 的反色与带掩码彩色的异或都做不出来，因此按光标能力报 1。
      // 没报硬件光标的配置不动这一位：RtlZeroMemory 已把它清成 0，那时光标由系统画，不受这条路径限制 [推断]。
      C->MiscCaps.CursorDoesNotSupportXorBlendWithMultiPlaneOverlay = 1;
#endif
      GpuLog('I', "qai: DRIVERCAPS pointer caps 0x%x, max %ux%u (hardware cursor on port 0)", C->PointerCaps.Value,
             C->MaxPointerWidth, C->MaxPointerHeight);
    }
    // Gamma 能力仅在显示开着、Gamma 窗口已映射、开关 GammaLut 不为 0 时报。GammaRampCaps 与
    // ColorTransformCaps 是同一个联合，置 Gamma_Rgb256x3x16 与 Gamma_Dxgi1 两位；系统按这两位跳过矩阵类型。
    // 窗口没映射时颜色功能本来就关着，不报能力，系统不会把斜坡送下来。
    if (Dev->Disp->Gamma != NULL && Dev->Disp->GammaLen >= RKG_DISP_GAMMA_LUT_ENTRIES * sizeof(ULONG) &&
        Dev->Disp->GammaLut != 0) {
      ULONG Caps = RKG_DISP_GAMMA_RAMP_CAPS;

      // ColorTransform = 1 且至少一个口有 3D 表缓冲时加 Transform_3x4Matrix（0x4）。WideColor（0x8）与
      // HighColor（0x10）不报：VOP2 不能扫描广色域与高色深主表面，报这两位会让系统换主表面格式。
      if (Dev->Disp->Ctm.Enable != 0u &&
          (RkgDispCtmAvailable(Dev->Disp, RKG_DISP_PORT0) != 0u ||
           RkgDispCtmAvailable(Dev->Disp, RKG_DISP_PORT1) != 0u)) {
        Caps |= RKG_DISP_COLOR_TRANSFORM_CAPS_3X4;
      }
      C->GammaRampCaps.Value = Caps;
      if (Dev->Disp->Ctm.Enable != 0u) {
        GpuLog('I', "qai: color transform caps 0x%x: ColorTransform %lu, port 0 3D LUT %lu, port 1 3D LUT %lu", Caps,
               Dev->Disp->Ctm.Enable, RkgDispCtmAvailable(Dev->Disp, RKG_DISP_PORT0),
               RkgDispCtmAvailable(Dev->Disp, RKG_DISP_PORT1));
      }
    }
    // 多平面叠加的两个能力位 [SDK: shared/d3dkmddi.h DXGK_DRIVERCAPS.SupportMultiPlaneOverlay、MaxOverlayPlanes]，
    // 判据是纯函数 RkgDispCalcMpoDriverCaps（与主机单测同一份）：开关 Mpo 非 0 且至少一个口的池有两个平面时
    // 按池报，MaxOverlayPlanes 取两个口的较大值，含桌面那一层；接口 3.2 起池不够时也报，仅报桌面一个平面，
    // 因为 dwm 的 DDisplay 输出路径仅走第 3 版
    // 多平面入口，没报这一位时系统不调驱动的核对、直接返回不支持，桌面全黑。两个口的池各自按层序与归属现算，
    // 第一个口在 HwCursor = 1 且桌面在 ESMART2 时只有桌面，取两个口的最大值。
    {
      ULONG                MpoP0 = RkgDispMpoPoolPlanes(Dev->Disp, RKG_DISP_PORT0);
      ULONG                MpoP1 = RkgDispMpoPoolPlanes(Dev->Disp, RKG_DISP_PORT1);
      RKG_DISP_MPO_DRVCAPS MpoCaps;

      if (RkgDispCalcMpoDriverCaps((uint32_t)RKG_DDI_LEVEL, (uint32_t)Dev->Disp->Mpo, (uint32_t)MpoP0, (uint32_t)MpoP1,
                                   &MpoCaps) != 0u) {
        C->SupportMultiPlaneOverlay = TRUE;
        C->MaxOverlayPlanes = MpoCaps.MaxPlanes;
        // 报了这一位，dwm 的呈现就带多平面标志，系统只认带 PresentId 的完成上报：DPC 据此改报类型（RkgDispCalcVsyncKind）。
        InterlockedExchange(&Dev->Disp->MpoCapsOn, 1);
      }
      if (Dev->Disp->Mpo != 0 || MpoCaps.Support != 0u) {
        GpuLog('I', "qai: multi-plane overlay support %u, max %lu plane(s) incl. the primary (Mpo %lu, port 0 pool %lu, "
               "port 1 pool %lu)%s", (ULONG)C->SupportMultiPlaneOverlay, (ULONG)C->MaxOverlayPlanes, Dev->Disp->Mpo,
               MpoP0, MpoP1,
               (MpoCaps.Reason == RKG_DISP_MPO_DC_PRIMARY)
                   ? "; primary plane only: from WDDM 3.2 the desktop is presented through the multi-plane entry" : "");
      }
    }
  }
#endif
  // 2.7 与 2.8 给能力结构加的两位显式置 0，写出来是为了说明有意不报：报 1 要么声明一项本驱动没有的功能，
  // 要么让系统换一条会失败的路径。更靠后的位不再逐个写出：2.9 的 MaxHwQueuedFlips 与 HwQueuedFlipCaps 在下面按
  // 自己的理由报 0；3.1 的 NativeGpuFence、OptimizedNativeFenceSignaledInterrupt 与 AlwaysPoweredVRAM 不写，
  // 靠上面的 RtlZeroMemory 清成 0；3.2 的两位另见前面的硬件光标分支与下面的 3.2 块。
  //   IndependentVidPnVSyncControl（2.7）：不挂 DxgkDdiControlInterrupt3 时这一位必须为 0，否则系统让适配器初始化失败
  //   [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_controlinterrupt3]。
  //   NoHybridDiscreteDListDllSupport（2.8）：只对混合系统的独显有意义，本板是集成 GPU。
  C->MiscCaps.IndependentVidPnVSyncControl = 0;
#if RKG_DDI_LEVEL != 27
  C->MiscCaps.NoHybridDiscreteDListDllSupport = 0;
#endif
#if RKG_DDI_LEVEL >= 30
  // 声明可显示分配：显示开、vop_mmu 就绪、开关 Displayable 非 0 三者都成立时报 1，
  // 判定与主机单测 KMD-MEM-ALLOC 组同一份（RkgDispCalcDisplayableCaps）。dxgkrnl 只把这一位合成进用户态查询类型 77 的
  // DisplayableSupported，内核的分配、驻留与翻页路径都不读（docs/external/dxgkrnl/displayable.md）；可显示候选
  // 的格式不能扫描时仍放光圈段，翻页时由分配核对拒绝或降级。Disp 为 NULL（显示关或建上下文失败）时能力位为 0。
  if (Dev->Disp != NULL) {
    DisplayableCaps = RkgDispCalcDisplayableCaps(Dev->Disp->GpuDisplay, VopReady, Dev->Disp->Displayable);
  }
  C->MiscCaps.DisplayableSupport = DisplayableCaps;
  // 硬件翻转队列的声明判定（DSP-SCAN-HWFQ-CAP）。多平面一项取自上面刚置的 MpoCapsOn，所以判定放在那一块之后。
  {
    BOOLEAN Switch = FALSE;
    ULONG   SwitchValue = 0;

    RkgHwfqLoadValue(&Switch, &SwitchValue);
    HwfqSwitchOn = (Switch != FALSE && SwitchValue == 1u) ? 1u : 0u;
    HwfqHwSchActive = (Dev->Eng != NULL && Dev->Eng->HwSchActive != 0) ? 1u : 0u;
    HwfqOsAllows = (Dev->Hwfq.OsAllows != 0) ? 1u : 0u;
    HwfqMpoCaps = (Dev->Disp != NULL && Dev->Disp->MpoCapsOn != 0) ? 1u : 0u;
    HwfqHaveDisp = (Dev->Disp != NULL) ? 1u : 0u;
    HwfqDeclared = RkgHwfqCalcDeclare((uint32_t)RKG_DDI_LEVEL, HwfqSwitchOn, HwfqHwSchActive, HwfqOsAllows, HwfqMpoCaps,
                                      HwfqHaveDisp, (uint32_t)RKG_HWFQ_READY, &HwfqReason);
    Dev->Hwfq.Declared = (ULONG)HwfqDeclared;      // 显示一侧（入口、ISR、DPC）只读这一项
    Dev->Hwfq.Reason = (ULONG)HwfqReason;
  }
#endif
#if RKG_DDI_LEVEL >= 32
  // 3.2 的两位：这一位只对混合系统的独显有意义，本板是集成 GPU，报 0；光标那一位是"不支持"位、方向相反，
  // 写在上面的硬件光标分支里（报告硬件光标时才报 1）。
  C->MiscCaps.NoHybridDiscreteDListDllMuxSupport = 0;
#endif
  // 2.9 给 DRIVERCAPS 末尾加的翻转队列能力。HwQueuedFlipCaps 恒为 0（WDK 把这一项留给系统用）。MaxHwQueuedFlips
  // 取纯函数的声明判定：级别不低于 3.0、开关 HwFlipQueue 为 1、硬件调度生效、系统允许 HWFLIPQUEUE、适配器报了
  // 多平面叠加、有显示上下文，六项都成立且本模块已就绪时报每层队列深度；否则报 0，系统不发带目标时刻的翻页。
#if RKG_DDI_LEVEL >= 29
  C->MaxHwQueuedFlips = HwfqDeclared;
  C->HwQueuedFlipCaps.Value = 0;
#endif
  GpuLog('I', "qai: DRIVERCAPS preemption granularity graphics %u compute %u, presentation caps 0x%08x flip caps 0x%08x "
         "(SupportDirectFlip %u, FlipIndependent %u), misc caps 0x%08x, gamma ramp caps 0x%08x, displayable %u", (ULONG)C->PreemptionCaps.GraphicsPreemptionGranularity,
         (ULONG)C->PreemptionCaps.ComputePreemptionGranularity, C->PresentationCaps.Value, C->FlipCaps.Value,
         (ULONG)C->SupportDirectFlip, (ULONG)C->FlipCaps.FlipIndependent, C->MiscCaps.Value, C->GammaRampCaps.Value, DisplayableCaps);
  // 翻页与多平面叠加相关的其余能力项逐项写出（上一行没有的部分）。接口 3.2 下 dwm 改走 DDisplay 输出路径，系统
  // 按这些项决定翻页走哪个入口、排几笔；上板对照 3.0 与 3.2 两档的这一行，确认两档报给系统的取值逐项相同。
  // 未显式赋值的项由前面的 RtlZeroMemory 清成 0，这里照实际值打印。MaxHwQueuedFlips 只在 2.9 起的结构里有，
  // 低档打 0。
  {
    ULONG HwQueuedFlips = 0;

#if RKG_DDI_LEVEL >= 29
    HwQueuedFlips = (ULONG)C->MaxHwQueuedFlips;
#endif
    GpuLog('I', "qai: DRIVERCAPS flip/mpo items: WDDMVersion 0x%x, SupportMultiPlaneOverlay %u, MaxOverlayPlanes %u, "
           "MaxQueuedFlipOnVSync %u, MaxQueuedMultiPlaneOverlayFlipVSync %u, SupportMultiPlaneOverlayImmediateFlip %u, "
           "CursorScaledWithMultiPlaneOverlayPlane0 %u, MaxHwQueuedFlips %u, SupportContextlessPresent %u",
           (ULONG)C->WDDMVersion, (ULONG)C->SupportMultiPlaneOverlay, (ULONG)C->MaxOverlayPlanes,
           (ULONG)C->MaxQueuedFlipOnVSync, (ULONG)C->MaxQueuedMultiPlaneOverlayFlipVSync,
           (ULONG)C->SupportMultiPlaneOverlayImmediateFlip, (ULONG)C->CursorScaledWithMultiPlaneOverlayPlane0,
           HwQueuedFlips, (ULONG)C->MiscCaps.SupportContextlessPresent);
  }
#if RKG_DDI_LEVEL >= 30
  // 声明行或不声明行写在 DRIVERCAPS 行之后，同一结论只在变化时写一个（DRIVERCAPS 可能被问多次）。开关为 0 时
  // 不写：缺省路径的日志与没有这个模块时逐字相同。
  if (HwfqSwitchOn != 0u && (HwfqDeclared != RkgQaiHwfqLogDeclared || HwfqReason != RkgQaiHwfqLogReason)) {
    RkgQaiHwfqLogDeclared = HwfqDeclared;
    RkgQaiHwfqLogReason = HwfqReason;
    if (HwfqDeclared != 0u) {
      GpuLog('I', "disp.hwfq: hardware flip queue declared: MaxHwQueuedFlips %u (HwFlipQueue %u, hardware scheduling %u, "
             "os allows %u, mpo caps %u, level %s)", HwfqDeclared, HwfqSwitchOn, HwfqHwSchActive, HwfqOsAllows,
             HwfqMpoCaps, RkgDdiLevelName(RKG_DDI_LEVEL));
    } else {
      GpuLog('I', "disp.hwfq: hardware flip queue not declared: %s (HwFlipQueue %u, hardware scheduling %u, os allows %u, "
             "mpo caps %u, level %s)", RkgHwfqCalcDeclareName(HwfqReason), HwfqSwitchOn, HwfqHwSchActive, HwfqOsAllows,
             HwfqMpoCaps, RkgDdiLevelName(RKG_DDI_LEVEL));
    }
  }
#endif
  return STATUS_SUCCESS;
}

// ---- (16) DISPLAY_DRIVERCAPS_EXTENSION（GpuDisplay = 1 时 StartDevice 之后 dxgkrnl 问类型 16） -----------------------------
// 类型 16 返返回 NOT_SUPPORTED 会让 dxgkrnl 建不出显示相关对象：事件 549 / 0xC00000BB
// （StartAdapter_DpiFdoCreateRelatedObjectsFailed）。旧 HDMI 显示驱动对同一查询清零返返回 STATUS_SUCCESS
// （display/disp.c）。结构是一个 UINT 的能力位 [SDK: shared/d3dkmddi.h DXGK_DISPLAY_DRIVERCAPS_EXTENSION]，
// 缺省不置任何位，与旧驱动相同。开关为 0 时不回答，其余查询的应答不受影响。
// GpuDisplay 取 StartDevice 缓存的结果（dispout.h 的 RKG_DISP），不再读注册表；Disp 为 NULL（开关都为 0 或
// 建上下文失败）时按 0 处理。
// 开关 HdrCaps = 1 时置 HdrARGB10ScanoutSupport；编译级别 2.7 及以上另置 Hdr10MetadataSupport
// （低级别的头文件里没有这个字段，用预处理挡住）。两位的含义见 dispout_calc.c 的 RkgDispCalcHdrCaps，
// 启动日志由 dispout_core.c 写。只是能力声明：不改 DDI 行为、不打开 HDR、不写 DRM 信息帧、不改线路位深。
static NTSTATUS
RkgQaiDisplayDriverCapsExtension (_In_ PGPU_DEVICE Dev, _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  DXGK_DISPLAY_DRIVERCAPS_EXTENSION *C = (DXGK_DISPLAY_DRIVERCAPS_EXTENSION *)Out;
  uint32_t                           Bits;

  if (Dev->Disp == NULL || Dev->Disp->GpuDisplay == 0) {
    return STATUS_NOT_SUPPORTED;
  }
  if (OutSize < sizeof(*C)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  RtlZeroMemory(C, sizeof(*C));
  Bits = RkgDispCalcHdrCaps((uint32_t)RKG_DDI_LEVEL, (uint32_t)Dev->Disp->HdrCaps);
  if ((Bits & RKG_DISP_HDR_CAP_ARGB10) != 0u) {
    C->HdrARGB10ScanoutSupport = 1;
  }
#if RKG_DDI_LEVEL >= 27
  if ((Bits & RKG_DISP_HDR_CAP_METADATA) != 0u) {
    C->Hdr10MetadataSupport = 1;
  }
#endif
  // 合成后缩放开关 PostComp 的有效值为 1 时声明虚拟模式。取驱动加载时定下的判定结果，与装没装
  // DxgkDdiGetPostCompositionCaps 是同一份；启动日志由 dispout_core.c 写。
  if (RkgDispPostCompAtLoad()->VirtualMode != 0u) {
    C->VirtualModeSupport = 1;
  }
  return STATUS_SUCCESS;
}

// ---- (20) DISPLAYID_DESCRIPTOR（类型 16 之后 dxgkrnl 问，失败前最后一次失败应答） ------------------------------------------
// 输入 DXGK_QUERYDISPLAYIDIN（TargetId，4 B），输出 DXGK_QUERYDISPLAYIDOUT（Length + pDescriptor，16 B）
// [SDK: shared/d3dkmddi.h DXGK_QUERYDISPLAYIDIN、DXGK_QUERYDISPLAYIDOUT]。本驱动的口都是外部 HDMI，仅有 EDID，
// 没有 DisplayID 描述符：对上报的子设备返返回 Length = 0、pDescriptor 不动、STATUS_SUCCESS，让 dxgkrnl 继续走
// EDID/通用监视器；其他目标返返回 STATUS_INVALID_PARAMETER。微软文档仅给出该类型的输入/输出结构，没有规定"没有
// DisplayID 描述符时怎么应答"，因此按不报描述符处理。目标号与子设备 UID 同号：UID 0 恒有，PortMask 含 bit1 时
// 才有 UID 1（RkgDispCalcChildUidValid）。GpuDisplay = 0 时不回答（与类型 16 相同），其余查询逐项不变。
static NTSTATUS
RkgQaiDisplayIdDescriptor (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                           _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  const DXGK_QUERYDISPLAYIDIN *I = (const DXGK_QUERYDISPLAYIDIN *)In;
  DXGK_QUERYDISPLAYIDOUT      *O = (DXGK_QUERYDISPLAYIDOUT *)Out;

  if (Dev->Disp == NULL || Dev->Disp->GpuDisplay == 0) {
    return STATUS_NOT_SUPPORTED;
  }
  if (In == NULL || InSize < sizeof(*I) || Out == NULL || OutSize < sizeof(*O)) {
    return STATUS_BUFFER_TOO_SMALL;                     // 输入或输出不足结构大小
  }
  if (RkgDispCalcChildUidValid(Dev->Disp->PortMask, I->TargetId) == 0) {
    return STATUS_INVALID_PARAMETER;                    // 不是本驱动上报的子设备
  }
  O->Length = 0;                                        // 无 DisplayID 描述符；pDescriptor 保持 dxgkrnl 给的值
  return STATUS_SUCCESS;
}

// ---- (19) QUERYCOLORIMETRYOVERRIDES ----------------------------------------------------------------------------------
// 输入 DXGK_QAITARGETIN（TargetId，4 B），输出 DXGK_COLORIMETRY（52 B）[SDK: shared/d3dkmddi.h DXGK_QAITARGETIN、
// DXGK_COLORIMETRY]。
// 系统在每个活动目标上问一次，把驱动声明的色度登记进监视器的色彩状态；Windows 11 的 GET_ADVANCED_COLOR_INFO_2 里
// wideColorSupported 的第三个条件就是这份登记（docs/display/hdr/hdr10-signaling/design.md 的"广色域能力位由哪几项决定"）。
// 只在开关 HdrCaps 恰为 1 时由分发处调到这里。
// 系统在生成模式表之前就来问这个类型（开发板实测：DDC 读完 EDID 紧接着是类型 20 与类型 19，模式表随后才建）。DDC 把
// EDID 写进缓存的同一处就解析一次、存下能力与模式列表（Tgt[].EdidInfo、EdidModes，EdidInfoValid 置 1），所以这时已经
// 有结果。判定与 52 字节应答整体在纯函数 RkgDispEdidColorimetryQuery（dispout_edid.c）里：它只读这两项，不再解析
// 字节；FormatBitDepths 是显示器能力（字段
// 注释 "Supported bit depths by wire format"），系统换模式后不重查，按全部可报模式的并集报。本函数只做四件事——
// DDI 的指针与长度核对、持锁把缓存与开关拷成一份输入、调那个纯函数、按结果写日志与复制应答。SetTimings 经
// RkgDispVidpnSetTimings 取（驱动加载时定下的值，与建模式表用的是同一个），开机第一次应答因此与模式表一致，
// 4:2:0 一档不会被遗漏。没有 EDID、入参或出参长度不符、目标号越界时拒绝，第一次遇到
// 的（目标，原因）写一行 W；同一目标同一原因之后只由 Diag.Qai 的计数体现，不再写行。EDID 在但报不出覆盖（没有
// HDR 静态元数据块）时返回成功、整份清零——系统约定 DXGK_COLORIMETRY 全 0 就是"不覆盖"，这样 Linkr 这类 SDR 显示器
// 仍报 0，不会因为半份字段被系统判不合法。应答成功时写一行 I（FormatBitDepths、四组各自的值、并集取样的模式数
// 与三个开关），同一目标只写第一次。
static const char *const g_RkgQaiColorimetryWhy[] = {
  "the display context is absent (GpuDisplay 0)",                                     // NO_CONTEXT
  "the input is shorter than DXGK_QAITARGETIN (4 bytes)",                             // BAD_INPUT
  "the output is shorter than DXGK_COLORIMETRY (52 bytes)",                           // SMALL_OUT
  "the target id is not a reported target (0..2; 1 needs Hdmi1Port 1, 2 needs DpPort 1)", // BAD_TARGET
  "the edid cache is empty or did not validate and parse, so there is nothing to answer from",   // NO_EDID
  "the edid has no hdr static metadata block, so luminance cannot be filled; the whole struct is reported as 0 "
  "(no override)",                                                                    // NOTHING
  "",                                                                                 // FILLED（原因名不进这一行，日志另写位深行）
};

C_ASSERT(sizeof(g_RkgQaiColorimetryWhy) / sizeof(g_RkgQaiColorimetryWhy[0]) ==
         (SIZE_T)RKG_DISP_COLORIMETRY_FILLED + 1u);

// 每个目标的每种结果只写第一次：位图按（目标，原因）分位，目标号越界时共用一个槽。没有 EDID 的那一条
// 另把缓存状态写出来（EdidValid 与 EdidLen）；应答成功的那一条写 FormatBitDepths、四组
// 各自的值、并集取样的模式数与三个开关（DeepColor 与 WireFormat 是上下文里读一次后不再改的开关，SetTimings
// 经 RkgDispVidpnSetTimings 取驱动加载时定下的值）。
static VOID
RkgQaiColorimetryLog (_In_ ULONG Target, _In_ RKG_DISP_COLORIMETRY_RESULT Why, _In_ ULONG InSize, _In_ ULONG OutSize,
                      _In_ BOOLEAN Refused, _In_ ULONG EdidValid, _In_ ULONG EdidLen,
                      _In_ ULONG Fmt, _In_ ULONG Sampled, _In_ ULONG DeepColor, _In_ ULONG WireFormat,
                      _In_ ULONG SetTimings)
{
  static volatile LONG Seen[RKG_DISP_TGT_COUNT + 1u];
  ULONG                Slot = (Target < RKG_DISP_TGT_COUNT) ? Target : RKG_DISP_TGT_COUNT;
  LONG                 Bit  = 1L << (LONG)Why;

  if ((InterlockedOr(&Seen[Slot], Bit) & Bit) != 0) {
    return;
  }
  if (Why == RKG_DISP_COLORIMETRY_FILLED) {
    GpuLog('I',
           "qai:   QUERYCOLORIMETRYOVERRIDES: target %lu format bit depths 0x%08x (union over %lu mode(s): "
           "rgb 0x%02lx yuv444 0x%02lx yuv422 0x%02lx yuv420 0x%02lx, deep color %lu wire format %lu set timings %lu); "
           "the same target is only counted after this line", Target, Fmt, Sampled,
           (Fmt >> RKG_DISP_WIRE_SHIFT_RGB) & RKG_DISP_WIRE_GROUP_MASK,
           (Fmt >> RKG_DISP_WIRE_SHIFT_Y444) & RKG_DISP_WIRE_GROUP_MASK,
           (Fmt >> RKG_DISP_WIRE_SHIFT_Y422) & RKG_DISP_WIRE_GROUP_MASK,
           (Fmt >> RKG_DISP_WIRE_SHIFT_Y420) & RKG_DISP_WIRE_GROUP_MASK, DeepColor, WireFormat, SetTimings);
    return;
  }
  if (Why == RKG_DISP_COLORIMETRY_NO_EDID) {
    GpuLog((Refused != 0) ? 'W' : 'I',
           "qai:   QUERYCOLORIMETRYOVERRIDES: target %lu %s (in %u out %u bytes, need %u/%u, Tgt[].EdidValid %lu "
           "EdidLen %lu): %s; the same target and reason is only counted after this line", Target,
           (Refused != 0) ? "refused" : "nothing to report", InSize, OutSize, (ULONG)sizeof(DXGK_QAITARGETIN),
           (ULONG)sizeof(DXGK_COLORIMETRY), EdidValid, EdidLen, g_RkgQaiColorimetryWhy[Why]);
    return;
  }
  GpuLog((Refused != 0) ? 'W' : 'I',
         "qai:   QUERYCOLORIMETRYOVERRIDES: target %lu %s (in %u out %u bytes, need %u/%u): %s; the same target and reason "
         "is only counted after this line", Target, (Refused != 0) ? "refused" : "nothing to report", InSize, OutSize,
         (ULONG)sizeof(DXGK_QAITARGETIN), (ULONG)sizeof(DXGK_COLORIMETRY), g_RkgQaiColorimetryWhy[Why]);
}

// 目标 2（DP）的类型 19 线路位深回调：与目标模式集（RkgDispDpModeTable / RkgDispAddTargetModes）走同一组判据——
// 跳过隔行，经 RkgDispCalcDpModeOkEx 滤掉不可点亮的模式，再由 RkgDispCalcDpWireFormat 算出该模式的四组位深。
static uint32_t
RkgQaiDpWireFormat (const void *Ctx, const RKG_DISP_EDID_INFO *Info, const RKG_DISP_EDID_MODE *Mode)
{
  RKG_DISP_DP_WIRE_IN Wire;
  RKG_DP_TIMING       Timing;

  if (Ctx == NULL || Mode == NULL || Mode->Interlaced != 0u) {
    return 0u;
  }
  RkgDispCalcDpTimingFromMode(Mode, &Timing);
  Wire          = *(const RKG_DISP_DP_WIRE_IN *)Ctx;
  Wire.Info     = Info;
  Wire.PixelKhz = (uint32_t)Mode->ClockKhz;
  Wire.Vic      = (uint32_t)Mode->Vic;
  if (RkgDispCalcDpModeOkEx(&Timing, &Wire) != RKG_DISP_DPMODE_OK) {
    return 0u;
  }
  return RkgDispCalcDpWireFormat(&Wire);
}

static NTSTATUS
RkgQaiColorimetryOverrides (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                            _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  const DXGK_QAITARGETIN      *T = (const DXGK_QAITARGETIN *)In;
  DXGK_COLORIMETRY            *C = (DXGK_COLORIMETRY *)Out;
  PRKG_DISP                    Disp = (Dev != NULL) ? Dev->Disp : NULL;
  RKG_DISP_COLORIMETRY_QUERY   Q;
  RKG_DISP_COLORIMETRY_ANSWER  Ans;
  RKG_DISP_COLORIMETRY_RESULT  Rc;
  RKG_DISP_DP_WIRE_IN          DpWire;
  ULONG                        Target = 0;
  ULONG                        EdidValid = 0;
  ULONG                        EdidLen = 0;
  ULONG                        SetTimings;
  uint32_t                     Sampled = 0;
  RKG_DISP_EDID_INFO           Info;
  RKG_DISP_EDID_MODE           Modes[RKG_DISP_EDID_MAX_MODES];

  C_ASSERT(sizeof(RKG_DISP_COLORIMETRY_ANSWER) == sizeof(DXGK_COLORIMETRY));

  if (In == NULL || InSize < sizeof(*T)) {
    RkgQaiColorimetryLog(Target, RKG_DISP_COLORIMETRY_BAD_INPUT, InSize, OutSize, TRUE, 0, 0, 0, 0, 0, 0, 0);
    return STATUS_INVALID_PARAMETER;
  }
  Target = (ULONG)T->TargetId;
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    RkgQaiColorimetryLog(Target, RKG_DISP_COLORIMETRY_NO_CONTEXT, InSize, OutSize, TRUE, 0, 0, 0, 0, 0, 0, 0);
    return STATUS_NOT_SUPPORTED;
  }
  if (Out == NULL || OutSize < sizeof(*C)) {
    RkgQaiColorimetryLog(Target, RKG_DISP_COLORIMETRY_SMALL_OUT, InSize, OutSize, TRUE, 0, 0, 0, 0, 0, 0, 0);
    return STATUS_BUFFER_TOO_SMALL;
  }

  // SetTimings 与建模式表取同一个值（驱动加载时定下，不读注册表）：系统在建模式表之前就查类型 19，
  // 两处的值不同会漏报或多报 4:2:0。
  SetTimings = RkgDispVidpnSetTimings(Disp);

  // 持锁只拷字段：写缓存时解析一次存下的能力与模式列表（Tgt[].EdidInfo、EdidModes，本判定不再解析字节）、缓存状态
  // 两项（日志用）与当前生效模式（原样带过去：位深按全部可报模式的并集，不取当前模式，字段留给单测对照"应答与生效
  // 模式无关"）。目标 2（DP）同时拷出 RKG_DP 的链路通道数、最高速率与 VSC 能力。目标号越界时不访问 Tgt[]（数组
  // 越界），字段留 0，由纯函数按目标号拒绝。
  RtlZeroMemory(&Q, sizeof(Q));
  RtlZeroMemory(&Info, sizeof(Info));
  RtlZeroMemory(&DpWire, sizeof(DpWire));
  if (RkgDispTargetValid(Disp, Target)) {
    RkgLockAcquire(&Disp->Lock);
    EdidValid       = Disp->Tgt[Target].EdidValid;
    EdidLen         = Disp->Tgt[Target].EdidLen;
    Q.EdidInfoValid = (EdidValid != 0) ? Disp->Tgt[Target].EdidInfoValid : 0u;
    if (Q.EdidInfoValid != 0u) {
      Info = Disp->Tgt[Target].EdidInfo;
      Q.ModeCount = (Disp->Tgt[Target].EdidModeCount <= RKG_DISP_EDID_MAX_MODES) ? Disp->Tgt[Target].EdidModeCount
                                                                                   : RKG_DISP_EDID_MAX_MODES;
      RtlCopyMemory(Modes, Disp->Tgt[Target].EdidModes, Q.ModeCount * sizeof(Modes[0]));
    }
    if (Target == 0u && Disp->Port0AppliedValid != 0) {
      Q.PixelKhz = Disp->Port0Applied.ClockKhz;
      Q.Vic      = Disp->Port0Applied.Vic;
    }
    if (Target == 1u && Disp->Port1AppliedValid != 0) {
      Q.PixelKhz = Disp->Port1Applied.ClockKhz;
      Q.Vic      = Disp->Port1Applied.Vic;
    }
    if (Target == RKG_DISP_TGT_DP) {
      DpWire.Lanes      = (uint32_t)Disp->Dp.MaxLanes;
      DpWire.MaxRateKhz = (uint32_t)Disp->Dp.MaxRate;
      DpWire.VscOk      = (uint32_t)Disp->Dp.VscOk;
    }
    RkgLockRelease(&Disp->Lock);
  }

  // 开关与目标个数直接读上下文：DeepColor 与 WireFormat 在建立上下文时读一次后不再改，这里不再
  // 持锁；SetTimings 是上面经 RkgDispVidpnSetTimings 取的那个值。未报告的目标令 TargetCount 为 0，由纯函数按目标号越界拒绝。
  Q.ContextValid    = 1;
  Q.Target          = Target;
  Q.TargetCount     = RkgDispTargetValid(Disp, Target) ? RKG_DISP_TGT_COUNT : 0u;
  Q.DeepColor       = Disp->DeepColor;
  Q.WireFormat      = Disp->WireFormat;
  Q.SetTimings      = SetTimings;
  Q.Info            = &Info;
  Q.Modes           = Modes;
  if (Target == RKG_DISP_TGT_DP) {
    DpWire.DeepColor   = Disp->DeepColor;
    DpWire.WireFormat  = Disp->WireFormat;
    DpWire.SetTimings  = SetTimings;
    Q.WireFormatModeFn = RkgQaiDpWireFormat;            // 与目标 2 的目标模式集同一份：走 RkgDispCalcDpWireFormat
    Q.WireFormatCtx    = &DpWire;
  } else {
    Q.WireFormatFn     = RkgDispVidpnWireFormat;        // 与 HDMI 目标模式集同一份：锁相环算不出参数的位深不报
  }
  Q.SampledModes    = &Sampled;                         // 日志用：并集取样的模式数

  Rc = RkgDispEdidColorimetryQuery(&Q, &Ans);
  switch (Rc) {
    case RKG_DISP_COLORIMETRY_FILLED:
      RtlCopyMemory(C, &Ans, sizeof(*C));               // 两块同大小，C_ASSERT 已核
      RkgQaiColorimetryLog(Target, Rc, InSize, OutSize, FALSE, EdidValid, EdidLen, Ans.FormatBitDepths, Sampled,
                           Q.DeepColor, Q.WireFormat, SetTimings);
      return STATUS_SUCCESS;
    case RKG_DISP_COLORIMETRY_NOTHING:
      RtlZeroMemory(C, sizeof(*C));                     // 全 0 = 不覆盖
      RkgQaiColorimetryLog(Target, Rc, InSize, OutSize, FALSE, EdidValid, EdidLen, 0, 0, 0, 0, 0);
      return STATUS_SUCCESS;
    case RKG_DISP_COLORIMETRY_NO_EDID:
      RkgQaiColorimetryLog(Target, Rc, InSize, OutSize, TRUE, EdidValid, EdidLen, 0, 0, 0, 0, 0);
      return STATUS_NOT_SUPPORTED;
    case RKG_DISP_COLORIMETRY_BAD_TARGET:
      RkgQaiColorimetryLog(Target, Rc, InSize, OutSize, TRUE, EdidValid, EdidLen, 0, 0, 0, 0, 0);
      return STATUS_INVALID_PARAMETER;
    case RKG_DISP_COLORIMETRY_SMALL_OUT:
      RkgQaiColorimetryLog(Target, Rc, InSize, OutSize, TRUE, EdidValid, EdidLen, 0, 0, 0, 0, 0);
      return STATUS_BUFFER_TOO_SMALL;
    case RKG_DISP_COLORIMETRY_BAD_INPUT:
      RkgQaiColorimetryLog(Target, Rc, InSize, OutSize, TRUE, EdidValid, EdidLen, 0, 0, 0, 0, 0);
      return STATUS_INVALID_PARAMETER;
    case RKG_DISP_COLORIMETRY_NO_CONTEXT:
      RkgQaiColorimetryLog(Target, RKG_DISP_COLORIMETRY_NO_CONTEXT, InSize, OutSize, TRUE, EdidValid, EdidLen, 0, 0, 0, 0, 0);
      return STATUS_NOT_SUPPORTED;
    default:                                             // 纯函数只回上面这些值；防御成"没有上下文"
      RkgQaiColorimetryLog(Target, RKG_DISP_COLORIMETRY_NO_CONTEXT, InSize, OutSize, TRUE, EdidValid, EdidLen, 0, 0, 0, 0, 0);
      return STATUS_NOT_SUPPORTED;
  }
}

// ---- (11) QUERYSEGMENT4 -------------------------------------------------------------------------------------
// 退役连续块之后驱动只报光圈段（段号 1）一个。首趟只写 NbSegment，不访问其它成员；第二趟按 Stride 写描述符：
// 段的大小与集合未变，标志带两个保留位（0x180），其余字段与起点相同。
// 段号常量在 vopmmu.h（RKG_SEG_APERTURE = 1 光圈段）；段集合的位号 = 段号 - 1。
// 只有光圈段带 Aperture 标志，三类上下文的 DMA 缓冲段集合都按 1 << (RKG_SEG_APERTURE - 1) 指向它（ddi.c 的 C_ASSERT）。

// 两个段都要带待机与休眠保留标志（1/1/0）。组合由纯函数 RkgPsSegPreserve 定：缺待机位时补上，两个休眠位
// 同时设（1/1/1）或带三个保留位以外的位时拒绝。拒绝或结果不是四种合法组合之一时不设任何保留位，并写一行 W 说明
// 是哪个段、哪个字段、取值多少。返返回值只可能是 0x000、0x080、0x180、0x280 之一。
static UINT
RkgQaiSegPreserve (_In_ UINT Segment, _In_ UINT Want)
{
  UINT Keep = 0;
  UINT Rc = RkgPsSegPreserve(Want, &Keep);

  if (Rc == RKG_PS_SEG_REFUSED) {
    GpuLog('W', "qai: segment %u: preserve bits 0x%03X refused by the combination rule (legal: standby/hibernate/partial "
           "1/1/0, 1/0/1, 1/0/0, 0/0/0; both hibernate bits need standby); no preserve bit is set", Segment, Want);
    return 0;
  }
  if (RkgPsSegPreserveLegal(Keep) == 0) {
    GpuLog('W', "qai: segment %u: preserve bits 0x%03X are not one of the four legal combinations; no preserve bit is set",
           Segment, Keep);
    return 0;
  }
  return Keep;
}

static NTSTATUS
RkgQaiQuerySegment4 (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                     _Inout_updates_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  (VOID)Dev;
  const DXGK_QUERYSEGMENTIN4 *I = (const DXGK_QUERYSEGMENTIN4 *)In;
  DXGK_QUERYSEGMENTOUT4      *O = (DXGK_QUERYSEGMENTOUT4 *)Out;
  DXGK_SEGMENTDESCRIPTOR4     D;
  PUCHAR                      Descs;
  SIZE_T                      Stride;
  UINT                        Slots;
  UINT                        Wanted;
  UINT                        Count;
  UINT                        Keep;
  uint32_t                    Ready;
  uint32_t                    ReadyWhy;
  RKG_DISP_SEGDESC_PLAN       SegPlan;
  RKG_VOPMMU_PLAN             VPlan = { 0 };   // 表没建时不会被读，清零只为编译器能证明已初始化

  if (In == NULL || InSize < sizeof(*I) || I->PhysicalAdapterIndex != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  if (OutSize < sizeof(*O)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  // vop_mmu 就绪时只报光圈段一个：段基址取页表规划里的光圈 IOVA 基址，段内地址就是 VOP2 的地址。就绪位、页表与
  // 基址由 RkgQaiApertureReady 一起核（与 DRIVERCAPS 的 ApertureSegmentCommitLimit 共用同一判据）：表没建或
  // 基址装不下 1 GiB 时按未就绪处理，报基址 0、256 MiB 的段。
  Ready = RkgQaiApertureReady(&VPlan, &ReadyWhy);
  Wanted = 1u;
  // 首趟判据 = NbSegment == 0（文档）或 pSegmentDescriptor == NULL（COS）；仅写 NbSegment，不访问其它成员
  if (O->NbSegment == 0 || O->pSegmentDescriptor == NULL) {
    O->NbSegment = Wanted;
    return STATUS_SUCCESS;
  }
  // 第二趟：Stride 视为入参，0 则按 sizeof 并回填；比本结构小则仅写前 Stride 字节。
  // 进来的 NbSegment 是描述符槽数，写出的条数不能超过它（块在首趟之后才出现时也不越界）。
  Slots = O->NbSegment;
  Stride = O->SegmentDescriptorStride;
  if (Stride == 0) {
    Stride = sizeof(D);
    O->SegmentDescriptorStride = Stride;
  }
  Count = min(Wanted, Slots);
  if (Count < Wanted) {
    GpuLog('W', "qai: QUERYSEGMENT4 second pass: %u descriptor slots for %u segments; reporting %u", Slots, Wanted, Count);
  }
  Descs = O->pSegmentDescriptor;
  // 就绪位为 1 而判据返回 0（页表没建，或基址装不下 1 GiB）：段数、段描述与能力位都按未就绪取值，这里写一行原因。
  // 只写在第二趟：首趟已在上面的分支返回，两趟不会各写一行。
  if (ReadyWhy == RKG_QAI_APERTURE_NO_TABLE) {
    GpuLog('W', "qai: QUERYSEGMENT4: vop_mmu reports ready but the page table is not built: reporting the segments of the "
           "not-ready path (aperture base 0, 256 MiB, scanout segment when present); ApertureSegmentCommitLimit 256 MiB");
  } else if (ReadyWhy == RKG_QAI_APERTURE_BASE_SHORT) {
    GpuLog('W', "qai: segment 0 (aperture): vop_mmu reports ready but the aperture base 0x%llx does not hold 1 GiB: "
           "reporting the segment as before (base 0, 256 MiB, no DirectFlip); ApertureSegmentCommitLimit 256 MiB; "
           "direct flip is lost", (ULONGLONG)VPlan.ApertureBase);
  }
  // 光圈段也由 OS 内存构成，内容在休眠映像里；两个保留位都设。系统在待机与休眠前不把它逐出。
  Keep = RkgQaiSegPreserve(0, RKG_PS_SEG_KEEP_STANDBY | RKG_PS_SEG_KEEP_HIBERNATE);
  // 光圈段的取值由纯函数给（RkgDispCalcApertureSeg，与主机单测 KMD-MEM-ALLOC 组同一份）：就绪时基址 = 光圈 IOVA 基址 B、
  // 长 1 GiB、带 DirectFlip、只报这一段；未就绪时基址 0、256 MiB、不带 DirectFlip。Ready 已经核过基址，这里一定返回 1。
  (VOID)RkgDispCalcApertureSeg(Ready, (Ready != 0u) ? VPlan.ApertureBase : 0ull, Keep, &SegPlan);
  RtlZeroMemory(&D, sizeof(D));
  // 当内存段均未置预算组标志时，VidMm 将段 1 归入无预算组，本地段组进程预算查询返回的 CurrentUsage 恒为 0。
  // 因此，在接口版本不低于 WDDM 2.0 时经 RkgQaiApertureSegFlags 置 LocalBudgetGroup（0x00080000），
  // 由基础标志（Aperture | CpuVisible）与保留位 0x180 合成为 0x00080185；就绪时光圈段还带 DirectFlip（0x400），
  // 合成 0x00080585。基础标志不含 PopulatedFromSystemMemory：该位在光圈段上无效且被忽略（ddilevel.h 引原文）。
  D.Flags.Value = RkgQaiApertureSegFlags(SegPlan.Flags, 0, (UINT)DXGKDDI_INTERFACE_VERSION);
  // 同时核对 LocalBudgetGroup 位域：若接口版本不足或位定义失配导致该位为 0，在启动日志写出说明。
  if (D.Flags.LocalBudgetGroup == 0) {
    GpuLog('I', "qai: segment 0 (aperture): LocalBudgetGroup (0x%08X) not set on DDI interface 0x%X (threshold 0x%X)",
           RKG_DDI_SEGFLAGS_LOCAL_BUDGET_GROUP, (UINT)DXGKDDI_INTERFACE_VERSION,
           (UINT)DXGKDDI_INTERFACE_VERSION_WDDM2_0);
  }
  D.BaseAddress.QuadPart = (LONGLONG)SegPlan.BaseAddress;      // 未就绪 0（无硬件 GART，纯簿记）；就绪 = 光圈 IOVA 基址 B
  D.Size = (SIZE_T)SegPlan.Size;
  D.CommitLimit = (SIZE_T)SegPlan.CommitLimit;
  D.SystemMemoryEndAddress = 0;
  D.CpuTranslatedAddress.QuadPart = 0;
  D.NumInvalidMemoryRanges = 0;   // Vpr*、NumUEFIFrameBufferRanges 全 0：没有视频保护区与硬件 DRM，段内没有要排除的范围
  RtlCopyMemory(Descs, &D, (SIZE_T)min(Stride, sizeof(D)));
  GpuLog('I', "qai: segment 0 (aperture) flags 0x%08X keep 0x%03X (standby %u hibernate %u partial %u)",
         D.Flags.Value, Keep, D.Flags.PreservedDuringStandby, D.Flags.PreservedDuringHibernate,
         D.Flags.PartiallyPreservedDuringHibernate);
  if (Ready != 0u) {
    GpuLog('I', "qai: segments: vop_mmu ready, one aperture segment base 0x%llx size 0x%llx commit limit 0x%llx direct flip 1 "
           "(the scanout segment is not reported)", (ULONGLONG)SegPlan.BaseAddress, (ULONGLONG)SegPlan.Size,
           (ULONGLONG)SegPlan.CommitLimit);
  }
  O->NbSegment = Count;
  O->PagingBufferSegmentId = RKG_QAI_PAGING_BUFFER_SEG;       // 分页缓冲段 0
  O->PagingBufferSize = RKG_QAI_PAGING_BUFFER_SIZE;           // 4 KiB
  O->PagingBufferPrivateDataSize = RKG_QAI_PAGING_PRIVATE_SIZE;   // 64 KiB（分页记录落点不小于 8256 字节）
  return STATUS_SUCCESS;
}

// ---- (13) GPUMMUCAPS ------------------------------------------------------------------------------------------------------
static NTSTATUS
RkgQaiGpuMmuCaps (_In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize, _Out_writes_bytes_(OutSize) PVOID Out,
                  _In_ ULONG OutSize)
{
  const DXGK_QUERYGPUMMUCAPSIN *I = (const DXGK_QUERYGPUMMUCAPSIN *)In;
  DXGK_GPUMMUCAPS              *C = (DXGK_GPUMMUCAPS *)Out;

  if (In == NULL || InSize < sizeof(*I) || I->PhysicalAdapterIndex != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  if (OutSize < sizeof(*C)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  RtlZeroMemory(C, sizeof(*C));
  C->ReadOnlyMemorySupported = 1;                             // LPAE AP[2]
  C->NoExecuteMemorySupported = 1;                            // LPAE UXN|PXN
  C->ZeroInPteSupported = 0;
  C->ExplicitPageTableInvalidation = 0;                       // TLB 失效位报 0（保守取值）
  C->CacheCoherentMemorySupported = 0;                        // _CCA = 0
  C->PageTableUpdateRequireAddressSpaceIdle = 0;              // LOCK→改表→FLUSH→UNLOCK（驱动的页表更新路径）
  C->LargePageSupported = 0;
  C->DualPteSupported = 0;
  C->AllowNonAlignedLargePageAddress = 0;
  C->SysMem64KBPageSupported = 0;
  C->InvalidTlbEntriesNotCached = 0;                          // 保守取 0
  C->PageTableUpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;  // paging.c 仅支持这一种
  C->VirtualAddressBitCount = 48;                             // GPU VA 48 位（四级页表、4 KiB 页）
  C->LeafPageTableSizeFor64KPagesInBytes = 0;
  C->PageTableLevelCount = RKG_QAI_PT_LEVELS;
  return STATUS_SUCCESS;
}

// ---- (14) PAGETABLELEVELDESC ---------------------------------------------------------------------------------------------
static NTSTATUS
RkgQaiPageTableLevelDesc (_In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize, _Out_writes_bytes_(OutSize) PVOID Out,
                          _In_ ULONG OutSize)
{
  const DXGK_QUERYPAGETABLELEVELDESCIN *I = (const DXGK_QUERYPAGETABLELEVELDESCIN *)In;
  DXGK_PAGE_TABLE_LEVEL_DESC           *L = (DXGK_PAGE_TABLE_LEVEL_DESC *)Out;

  if (In == NULL || InSize < sizeof(*I) || I->LevelIndex >= RKG_QAI_PT_LEVELS || I->PhysicalAdapterIndex != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  if (OutSize < sizeof(*L)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  // LevelIndex 以叶表为第 0 级；四级相同。页表段号取 RKG_QAI_PT_SEGMENT_ID（0）：页表由 VidMm 从系统内存分配，
  // 段描述里仅报一个段，段号 2 不对应任何段。
  RtlZeroMemory(L, sizeof(*L));
  L->PageTableIndexBitCount = 9;
  L->PageTableSegmentId = RKG_QAI_PT_SEGMENT_ID;
  L->PagingProcessPageTableSegmentId = RKG_QAI_PT_SEGMENT_ID;
  L->PageTableSizeInBytes = 4096;
  L->PageTableAlignmentInBytes = 4096;
  return STATUS_SUCCESS;
}

// ---- (15) PHYSICALADAPTERCAPS（DxgkPhysicalAdapterHandle = StartDevice 存的 DeviceHandle） --------------------------------
// 句柄填 0（输出缓冲原值）时，dxgmms2 的 VIDMM_PHYSICAL_ADAPTER::Initialize → ReadPhysicalAdapterConfiguration →
// dxgkrnl 的 DpiGetPnpRegistryKeyName 会解引用 NULL，蓝屏 0x7E/0xC0000005（开发板实测）。正确填法与 COS 相同：
// DXGKRNL_INTERFACE::DeviceHandle（dxgkrnl 用它找回本物理适配器的 PnP 对象）。
static NTSTATUS
RkgQaiPhysicalAdapterCaps (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                           _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  const DXGK_QUERYPHYSICALADAPTERCAPSIN *I = (const DXGK_QUERYPHYSICALADAPTERCAPSIN *)In;
  DXGK_PHYSICALADAPTERCAPS              *C = (DXGK_PHYSICALADAPTERCAPS *)Out;

  if (In == NULL || InSize < sizeof(*I) || I->PhysicalAdapterIndex != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  if (OutSize < sizeof(*C)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  if (Dev->DxgkDeviceHandle == NULL) {
    return STATUS_DEVICE_NOT_READY;   // StartDevice 之前没有 DeviceHandle；dxgkrnl 实际在 VidMm 初始化（StartDevice 后）才问
  }
  RtlZeroMemory(C, sizeof(*C));
  // 与 DRIVERCAPS 的 NbAsymetricProcessingNodes 同一个来源。系统按这一处的节点数逐节点调 GetNodeMetadata：
  // 这里写死 1 时，DRIVERCAPS 报 2 也只问到节点 0。分页节点、保护区节点与虚拟拷贝节点仍指节点 0（清零后的值）。
  C->NumExecutionNodes = (USHORT)RkgVidNodes(Dev);
  C->PagingNodeIndex = 0;
  C->DxgkPhysicalAdapterHandle = Dev->DxgkDeviceHandle;
  C->Flags.GpuMmuSupported = 1;
  C->Flags.IoMmuSupported = 0;
  // VPRPagingContextRequired 与 AllowHardwareProtectedNoVpr 保持 0：没有视频保护区与硬件 DRM，不要求系统
  // 单独建保护区分页上下文，也不接受没有保护区的硬件保护分配
  C->VPRPagingNode = 0;                                       // 没有视频保护区：没有 VPR 分页节点
  return STATUS_SUCCESS;
}

// ---- (29) WDDMDEVICECAPS（AddDevice 之后、StartDevice 之前就来，仅用编译期常量） ------------------------------------------
static NTSTATUS
RkgQaiWddmDeviceCaps (_In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize, _Out_writes_bytes_(OutSize) PVOID Out,
                      _In_ ULONG OutSize)
{
  DXGK_WDDMDEVICECAPS *C = (DXGK_WDDMDEVICECAPS *)Out;

  if (In == NULL || InSize < sizeof(DXGK_WDDMDEVICECAPSIN)) {
    return STATUS_INVALID_PARAMETER;
  }
  if (OutSize < sizeof(*C)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  RtlZeroMemory(C, sizeof(*C));
  C->WDDMVersion = (DXGK_WDDMVERSION)RkgDdiLevelWddmVersion(RKG_DDI_LEVEL);   // 与 DRIVERCAPS.WDDMVersion 同值（头文件注释）；按编译级别求
  return STATUS_SUCCESS;
}

// ---- (6) NUMPOWERCOMPONENTS / (7) POWERCOMPONENTINFO / (10) HISTORYBUFFERPRECISION / (27) GPUVERSION ----------------------
// 运行时电源的两种查询（VID-PLAT-RTPM，docs\video\platform\runtime-power）：回答都取启动设备时建好的组件表，
//   表为空时与没有运行时电源时逐笔相同（组件数 0，组件信息落到未知类型）。
static NTSTATUS
RkgQaiNumPowerComponents (_In_ PGPU_DEVICE Dev, _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  if (OutSize < sizeof(UINT)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  // 节点表没建（启动设备之前、停止设备之后）时没有组件：返回 0，能力位也是假
  *(UINT *)Out = (RkgVidNodeTableGet(Dev) != NULL) ? (UINT)Dev->Vid.Rtpm.Reported : 0u;
  return STATUS_SUCCESS;
}

// 组件结构的长度与关键偏移：值按同一份 WDK 头在 ARM64 与 x64 上都是 336 / 200 / 208 / 212 / 228 / 268 / 272 字节
//   （States 是 8 个 24 字节的状态，ComponentMapping 是枚举加一个 UINT），头文件一改就编不过。主机单测看不到这几个
//   结构（用户态不含 WDK 头），因此结构的填写由这几条断言与开发板的组件查询核对
C_ASSERT(sizeof(DXGK_POWER_RUNTIME_STATE) == 24 && sizeof(DXGK_POWER_RUNTIME_COMPONENT) == 336);
C_ASSERT(FIELD_OFFSET(DXGK_POWER_RUNTIME_COMPONENT, States) == 8);
C_ASSERT(FIELD_OFFSET(DXGK_POWER_RUNTIME_COMPONENT, ComponentMapping) == 200);
C_ASSERT(FIELD_OFFSET(DXGK_POWER_RUNTIME_COMPONENT, Flags) == 208);
C_ASSERT(FIELD_OFFSET(DXGK_POWER_RUNTIME_COMPONENT, ComponentGuid) == 212);
C_ASSERT(FIELD_OFFSET(DXGK_POWER_RUNTIME_COMPONENT, ComponentName) == 228);
C_ASSERT(FIELD_OFFSET(DXGK_POWER_RUNTIME_COMPONENT, ProviderCount) == 268);
C_ASSERT(FIELD_OFFSET(DXGK_POWER_RUNTIME_COMPONENT, Providers) == 272);
C_ASSERT(DXGK_MAX_F_STATES == 8 && DXGK_POWER_COMPONENT_NAME_SIZE == 40 && DXGK_MAX_POWER_COMPONENT_PROVIDERS == 16);

// (7) POWERCOMPONENTINFO：入参是组件序（UINT，pInputData）。入参不足 4 字节、组件序不小于报告的组件数时回
//   STATUS_INVALID_PARAMETER，写一行 W（对象、字段与取值：入参长度、组件序、组件数），两个原因各只写第一次；
//   出参不足结构大小时返返回 STATUS_BUFFER_TOO_SMALL。填写照 DXGK_POWER_RUNTIME_COMPONENT：状态数与状态表、组件映射、
//   标志、GUID、名字（ASCII、以 0 结尾），ProviderCount 为 0（本驱动不用"先要活跃的其它组件"）。映射与 F 状态的取值
//   按组件种类：引擎报 DXGK_POWER_COMPONENT_ENGINE + 节点序，显示控制器报 DXGK_POWER_COMPONENT_OTHER、联合体全 0，
//   状态表取显示组件的取值表（RkgDispPwrComp）。
//   其余成员由清零给出。这一入参在开发板上没有收到过，边界值（0、报告的组件数减 1、报告的组件数、0xFFFFFFFF、
//   长度 0 与 3）由主机单测按纯函数逐值核对
static NTSTATUS
RkgQaiPowerComponentInfo (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                          _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  DXGK_POWER_RUNTIME_COMPONENT *C = (DXGK_POWER_RUNTIME_COMPONENT *)Out;
  const RKG_VID_RTPM_COMP      *K;
  const char                   *Text;
  RKG_VID_RTPM_FSTATE           Fs;
  RKG_RTPM_DISPLAY_COMP         Dc;
  ULONG                         Count;
  ULONG                         Len;
  uint32_t                      Index;
  uint32_t                      Why;
  uint32_t                      StateCount;
  uint32_t                      Flags;
  LONG                          Nth;
  ULONG                         Bit;

  Count = (ULONG)Dev->Vid.Rtpm.Reported;
  Index = 0xFFFFFFFFu;                                   // 入参不足 4 字节时没有组件序
  if (In != NULL && InSize >= RKG_VID_RTPM_PC_IN_SIZE) {
    Index = (uint32_t)*(const UINT *)In;
  }
  Why = RkgVidRtpmPcCheck((In != NULL) ? InSize : 0u, Index, Count);
  if (Why != RKG_VID_RTPM_PC_OK) {
    Nth = InterlockedIncrement(&Dev->Vid.RtpmPcRefused);
    Bit = (Why == RKG_VID_RTPM_PC_BAD_INPUT) ? 1u : 2u;
    if ((InterlockedOr(&Dev->Vid.RtpmPcShown, (LONG)Bit) & (LONG)Bit) == 0) {
      if (Why == RKG_VID_RTPM_PC_BAD_INPUT) {
        GpuLog('W', "qai: POWERCOMPONENTINFO on device %p: input %u bytes is too short (needs %lu): no component index "
               "(the adapter reports %lu component(s)) -> STATUS_INVALID_PARAMETER; the same reason is only counted "
               "after this (n=%ld)", Dev, InSize, (ULONG)RKG_VID_RTPM_PC_IN_SIZE, Count, Nth);
      } else {
        GpuLog('W', "qai: POWERCOMPONENTINFO on device %p: component %u refused: the adapter reports %lu component(s), "
               "so only the indices below that exist (input %p, %u bytes) -> STATUS_INVALID_PARAMETER; the same reason "
               "is only counted after this (n=%ld)", Dev, Index, Count, In, InSize, Nth);
      }
    }
    return STATUS_INVALID_PARAMETER;
  }
  if (OutSize < sizeof(*C)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  K = &Dev->Vid.Rtpm.Comp[Index];
  RtlZeroMemory(C, sizeof(*C));
  C->StateCount = K->StateCount;
  Flags = K->Flags;
  // 按组件的种类选映射与 F 状态的取值：引擎报节点序，显示控制器报 DXGK_POWER_COMPONENT_OTHER（联合体全 0，与驱动自管
  // 空闲一致）；F 状态的数值引擎取 RkgVidRtpmFState、显示取 RkgDispPwrComp（同一份常量填两种结构）。
  if (K->Kind == RKG_RTPM_KIND_DISPLAY) {
    RkgDispPwrComp(&Dc);
    for (Len = 0u; Len < K->StateCount && Len < (ULONG)DXGK_MAX_F_STATES; Len++) {
      C->States[Len].TransitionLatency = Dc.State[Len].TransitionLatency;
      C->States[Len].ResidencyRequirement = Dc.State[Len].ResidencyRequirement;
      C->States[Len].NominalPower = Dc.State[Len].NominalPower;
    }
    C->ComponentMapping.ComponentType = DXGK_POWER_COMPONENT_OTHER;
  } else if (Index == 0u && Dev->GpuRtpm.Mode == RKG_GPU_RTPM_MODE_WDDM) {
    // 组件 0 在 GpuRtpm = 1 时向系统报两个 F 状态：状态数、标志与取值取 gpu_rtpm_calc.h（表项本身保持 StateCount 1、
    //   Flags 0，视频与显示的代码照旧按"StateCount 小于 2"跳过它）；映射、名字与 GUID 照旧取表项
    RkgGpuRtpmComp0(Dev->GpuRtpm.Mode, &StateCount, &Flags);
    C->StateCount = StateCount;
    for (Len = 0u; Len < StateCount && Len < (ULONG)DXGK_MAX_F_STATES; Len++) {
      RkgGpuRtpmFState((uint32_t)Len, &Fs);
      C->States[Len].TransitionLatency = Fs.TransitionLatency;
      C->States[Len].ResidencyRequirement = Fs.ResidencyRequirement;
      C->States[Len].NominalPower = Fs.NominalPower;
    }
    C->ComponentMapping.ComponentType = DXGK_POWER_COMPONENT_ENGINE;
    C->ComponentMapping.EngineDesc.NodeIndex = (UINT)K->Node;
  } else {
    for (Len = 0u; Len < K->StateCount && Len < (ULONG)DXGK_MAX_F_STATES; Len++) {
      RkgVidRtpmFState((uint32_t)Len, &Fs);
      C->States[Len].TransitionLatency = Fs.TransitionLatency;
      C->States[Len].ResidencyRequirement = Fs.ResidencyRequirement;
      C->States[Len].NominalPower = Fs.NominalPower;
    }
    C->ComponentMapping.ComponentType = DXGK_POWER_COMPONENT_ENGINE;
    C->ComponentMapping.EngineDesc.NodeIndex = (UINT)K->Node;
  }
  C->Flags.Value = Flags;
  RtlCopyMemory(&C->ComponentGuid, RkgVidRtpmCompGuid(K->Name)->B, sizeof(C->ComponentGuid));
  // 名字是 ASCII 常量串，按字节拷进固定 40 字节的缓冲并保证以 0 结尾（不做强制转换：缓冲是 UCHAR 数组）
  Text = RkgVidRtpmCompText(K->Name);
  Len = 0u;
  while (Text[Len] != '\0' && Len < (ULONG)sizeof(C->ComponentName) - 1u) {
    C->ComponentName[Len] = (UCHAR)Text[Len];
    Len++;
  }
  C->ComponentName[Len] = 0u;
  C->ProviderCount = 0u;
  return STATUS_SUCCESS;
}

// 类型 10：每个节点的精度报 64。系统在适配器启动时按物理适配器问一次，出参是 4 × 节点数（开发板离线反汇编，
//   docs/kmd/diagnostics/perf-data/platform.md）；节点数由 RkgVidNodes 给出（1～12，含节点 0）。出参放不下全部节点时只写
//   放得下的个数并写一行 I（出参大小、节点数，只写第一次），不返回错误：返回错误可能使适配器启动失败，而系统对
//   报 0 的节点会打开格式化路径，报 64 之后格式化只作最后处理。
static volatile LONG RkgQaiHistShortCount;

static NTSTATUS
RkgQaiHistoryBufferPrecision (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                              _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  DXGKARG_HISTORYBUFFERPRECISION *P = (DXGKARG_HISTORYBUFFERPRECISION *)Out;
  ULONG                           Nodes;
  uint32_t                        Written = 0u;
  LONG                            Nth;

  if (In == NULL || InSize < sizeof(DXGK_QUERYHISTORYBUFFERPRECISIONIN)) {
    return STATUS_INVALID_PARAMETER;
  }
  if (OutSize < sizeof(*P)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  Nodes = RkgVidNodes(Dev);
  (VOID)RkgHistPrecisionFill(Out, OutSize, (uint32_t)Nodes, &Written);
  if (Written < Nodes) {
    Nth = InterlockedIncrement(&RkgQaiHistShortCount);
    if (Nth == 1) {
      GpuLog('I', "qai: type 10 (HISTORYBUFFERPRECISION) on device %p: output %u bytes holds %u of the %lu node(s) "
             "(a precision takes %u bytes); the nodes that do not fit report nothing -> STATUS_SUCCESS; the same "
             "case is only counted after this (n=%ld)", Dev, OutSize, Written, Nodes, (ULONG)sizeof(*P), Nth);
    }
  }
  return STATUS_SUCCESS;
}

// GPUVERSION 按头文件填常量串（不依赖硬件）：DXGK_GPUVERSION 是两段 WCHAR 名字
// [SDK: shared/d3dkmdt.h DXGK_GPUVERSION]，不是版本接口号加 0。
static NTSTATUS
RkgQaiGpuVersion (_Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  DXGK_GPUVERSION *V = (DXGK_GPUVERSION *)Out;

  if (OutSize < sizeof(*V)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  RtlZeroMemory(V, sizeof(*V));
  (VOID)RtlStringCchCopyW(V->BiosVersion, ARRAYSIZE(V->BiosVersion), L"n/a");
  (VOID)RtlStringCchCopyW(V->GpuArchitecture, ARRAYSIZE(V->GpuArchitecture), L"RK3588 GPU (CSF)");
  return STATUS_SUCCESS;
}

// ---- (24) NODEPERFDATA / (25) ADAPTERPERFDATA / (26) ADAPTERPERFDATA_CAPS（dxgkrnl 约每秒轮询） -----------------------
// 结构在 d3dkmdt.h 的 #pragma pack(1) 段内 [SDK: shared/d3dkmdt.h DXGK_NODE_PERFDATA、DXGK_ADAPTER_PERFDATA、
// DXGK_ADAPTER_PERFDATACAPS]，大小 44 / 53 / 28 = 板上 OutputDataSize。头文件没有写这三类的 pInputData；板上三类
// InputDataSize 都是 4，按 UINT 读：24 = 节点号，25/26 = 物理适配器序号（单物理适配器，非 0 → INVALID_PARAMETER）。
// 24 按报出的节点回答：报出的节点序都答（0 到节点数减一）。dxgkrnl 逐节点轮询（板上约每秒一次），拒绝报出的节点会让
// 每秒写三行日志、永不停止，因此这里只对不在报出节点里的节点序按参数无效拒绝并写原因（对象、字段与取值）。
// 不报电压/带宽/风扇，全 0；例外：
// PowerStateOverride 报 1（1 = GPU 已上电）：GPU 内核驱动没有运行时电源管理，dxgkrnl 问到时一定是 D0。
// NODEPERFDATA 的 Frequency 与 MaxFrequency 单位 Hz [SDK: shared/d3dkmdt.h DXGK_NODE_PERFDATA]。
// Frequency 为当前档（Dev->GpuClockMhz，选档线程换档时更新），MaxFrequency 为上限档（Dev->GpuClockLimitMhz），
// MaxTransitionLatency 为最大换档延迟，即历次成功换档中的最大实测耗时（100 ns；没有换过时为 0）。Voltage / VoltageMax
// 保持 0：驱动读不到 RK806。
// ADAPTERPERFDATA 的 Temperature 为 GPU 通道的温度（0.1 °C，选档线程每 50 ms 更新）；ADAPTERPERFDATA_CAPS 的
// TemperatureWarning 为降频温度（GpuThermalTripC），TemperatureMax 为 115 °C。带宽与风扇仍为 0。
C_ASSERT(sizeof(DXGK_NODE_PERFDATA) == 44 && sizeof(DXGK_ADAPTER_PERFDATA) == 53 && sizeof(DXGK_ADAPTER_PERFDATACAPS) == 28);

// 24 NODEPERFDATA 的节点序拒绝：写对象（设备）、字段（节点号与输入长度）与取值（节点数），只写第一次，之后只计数。
//   计数与建上下文、四个按节点的查询接口共用 NodeRefused：同一个原因——节点序不在报出的节点里。
static NTSTATUS
RkgQaiNodeRefuse (_In_ PGPU_DEVICE Dev, _In_ ULONG Node, _In_ ULONG Nodes, _In_opt_ const VOID *In, _In_ ULONG InSize)
{
  LONG N = InterlockedIncrement(&Dev->Vid.NodeRefused);

  if (N == 1) {
    GpuLog('W', "qai: NODEPERFDATA on device %p: node %u refused: the adapter reports %lu node(s), so only the nodes "
           "below that exist (input %p, %u bytes) -> STATUS_INVALID_PARAMETER; the same reason is only counted after "
           "this (n=%ld)", Dev, Node, Nodes, In, InSize, N);
  }
  return STATUS_INVALID_PARAMETER;
}

// 24 NODEPERFDATA。报出的每个节点序都答（0 到节点数减一）：dxgkrnl 逐节点轮询。视频节点的频率取同一组值——三个
//   视频单元同视频子系统、与 GPU 共用 GPLL，都没有自己的时钟计数器，标定也没有按节点的计数器（CalibrateGpuClock
//   在所有视频节点都返返回 STATUS_NOT_SUPPORTED，docs/video/engine/nodes/design.md）。拒绝只剩"没有输入""输入不足
//   4 字节""节点序不在报出的节点里"三条。
static NTSTATUS
RkgQaiNodePerfData (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                    _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  DXGK_NODE_PERFDATA *P = (DXGK_NODE_PERFDATA *)Out;
  ULONG               Node;
  ULONG               Nodes;

  Nodes = RkgVidNodes(Dev);
  if (In == NULL || InSize < sizeof(UINT)) {
    return RkgQaiNodeRefuse(Dev, 0xFFFFFFFFu, Nodes, In, InSize);
  }
  Node = *(const UINT *)In;
  if (RkgVidNodeExists(Node, Nodes) == 0u) {
    return RkgQaiNodeRefuse(Dev, Node, Nodes, In, InSize);
  }
  if (OutSize < sizeof(*P)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  RtlZeroMemory(P, sizeof(*P));
  P->Frequency = (ULONGLONG)Dev->GpuClockMhz * 1000000ull;          // 当前档；StartDevice 前为 0
  P->MaxFrequency = (ULONGLONG)Dev->GpuClockLimitMhz * 1000000ull;  // 上限档（注册表 GpuClockMHz）
  P->MaxTransitionLatency = Dev->GpuClockSwitch100ns;
  return STATUS_SUCCESS;
}

static NTSTATUS
RkgQaiAdapterPerfData (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                       _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  DXGK_ADAPTER_PERFDATA *P = (DXGK_ADAPTER_PERFDATA *)Out;

  if (In == NULL || InSize < sizeof(UINT) || *(const UINT *)In != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  if (OutSize < sizeof(*P)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  RtlZeroMemory(P, sizeof(*P));
  P->PowerStateOverride = 1;
  // GPU 通道的温度，单位 0.1 °C。选档线程每 50 ms 更新一次；没有有效读数（没映射、核对不通过、码值越界、
  // 还没有读到）时为 0。有效读数低于 0 °C 也按 0 报告：这个字段无符号。见 thermal/README.md 的"向系统报告"。
  // 32 位对齐读写本身是原子的，这里只读选档线程写的值。
  P->Temperature = (Dev != NULL && Dev->ThermalTempDeciC > 0) ? (ULONG)Dev->ThermalTempDeciC : 0;
  return STATUS_SUCCESS;
}

static NTSTATUS
RkgQaiAdapterPerfDataCaps (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                           _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  DXGK_ADAPTER_PERFDATACAPS *C = (DXGK_ADAPTER_PERFDATACAPS *)Out;

  if (In == NULL || InSize < sizeof(UINT) || *(const UINT *)In != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  if (OutSize < sizeof(*C)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  RtlZeroMemory(C, sizeof(*C));
  // 两项都是 0.1 °C。Warning 是降频温度（注册表 GpuThermalTripC，缺省 85 °C），Max 是硬件与温控区用的
  // 115 °C（固件的 _CRT 也是 115 °C）。
  C->TemperatureMax = (ULONG)GPU_THERMAL_MAX_DECI_C;
  C->TemperatureWarning = (((Dev != NULL) && (Dev->ThermalTripC != 0)) ? Dev->ThermalTripC : GPU_THERMAL_TRIP_DEFAULT_C) * 10u;
  return STATUS_SUCCESS;
}

// ---- (34)～(46) 2.9～3.2 新增的查询类型 ----------------------------------------------------------------------------------
// 回答方式由 ddilevel.h 的纯函数 RkgQaiAnswerInfo 按类型与编译级别给（与主机单测 KMD-LC-CAPS 组共用一份）。表里没有的类型、
// 以及比本包编译级别新的类型，落回未知类型分支：返返回 STATUS_NOT_SUPPORTED、进未知类型表。
// 开发板实测：这几类中只有 47 号被问过一次，34～46 一次也没问过。因此不写每调一行：第一次被问时写一行（类型名、
// 入出大小、回答与原因），之后仅走 Diag.Qai 的计数。
// 纯函数与头文件枚举的对应在下面用 C_ASSERT 锁住；2.7 档头文件里没有 2.9 起的枚举名与结构，那一段编不进来。
C_ASSERT(RKG_QAI_PA_LIMIT == (1ull << 40) - 1ull);                 // 2^40 − 1
#if RKG_DDI_LEVEL >= 29
C_ASSERT((ULONG)RKG_QAI_TYPE_PHYSICAL_MEMORY_CAPS == (ULONG)DXGKQAITYPE_PHYSICAL_MEMORY_CAPS &&
         (ULONG)RKG_QAI_TYPE_IOMMU_CAPS == (ULONG)DXGKQAITYPE_IOMMU_CAPS);
C_ASSERT(RKG_QAI_PA_CAPS_SIZE == sizeof(DXGK_PHYSICAL_MEMORY_CAPS) &&
         RKG_QAI_IOMMU_CAPS_SIZE == sizeof(DXGK_IOMMU_CAPS));
#endif
#if RKG_DDI_LEVEL >= 31
C_ASSERT((ULONG)RKG_QAI_TYPE_HARDWARERESERVEDRANGES2 == (ULONG)DXGKQAITYPE_HARDWARERESERVEDRANGES2 &&
         (ULONG)RKG_QAI_TYPE_NATIVE_FENCE_CAPS == (ULONG)DXGKQAITYPE_NATIVE_FENCE_CAPS &&
         (ULONG)RKG_QAI_TYPE_USERMODESUBMISSION_CAPS == (ULONG)DXGKQAITYPE_USERMODESUBMISSION_CAPS);
#endif
#if RKG_DDI_LEVEL >= 32
C_ASSERT((ULONG)RKG_QAI_TYPE_DIRTYBITTRACKINGCAPS == (ULONG)DXGKQAITYPE_DIRTYBITTRACKINGCAPS &&
         (ULONG)RKG_QAI_TYPE_DIRTYBITTRACKINGSEGMENTCAPS == (ULONG)DXGKQAITYPE_DIRTYBITTRACKINGSEGMENTCAPS &&
         (ULONG)RKG_QAI_TYPE_SCATTER_RESERVE == (ULONG)DXGKQAITYPE_SCATTER_RESERVE &&
         (ULONG)RKG_QAI_TYPE_QUERYPAGINGBUFFERINFO == (ULONG)DXGKQAITYPE_QUERYPAGINGBUFFERINFO &&
         (ULONG)RKG_QAI_TYPE_QUERYSEGMENTCOUNT == (ULONG)DXGKQAITYPE_QUERYSEGMENTCOUNT &&
         (ULONG)RKG_QAI_TYPE_QUERYSEGMENT5 == (ULONG)DXGKQAITYPE_QUERYSEGMENT5 &&
         (ULONG)RKG_QAI_TYPE_QUERYMMUCOUNT == (ULONG)DXGKQAITYPE_QUERYMMUCOUNT &&
         (ULONG)RKG_QAI_TYPE_QUERYMMUS == (ULONG)DXGKQAITYPE_QUERYMMUS);
#endif

// 第一次被问时写一行用的去重计数。不能读 Diag.Qai[Type]：分发前已按调用计数，两次同名查询并发时两边都可能读到
// 非 1，那一行就丢了。单独原子加，只有返回 1 的那次写。日志去重按模块做（本驱动只有一个适配器）。
static LONG RkgQaiNewTypeLogSeq[RKG_QAI_ANSWER_COUNT];

static NTSTATUS
RkgQaiNewType (_In_ ULONG Type, _In_ const RKG_QAI_ANSWER_INFO *A,
               _In_ ULONG InSize, _Out_writes_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  NTSTATUS St;
  ULONG    LogIdx = Type - (ULONG)RKG_QAI_TYPE_PHYSICAL_MEMORY_CAPS;

  switch (A->Answer) {
  case RKG_QAI_ANSWER_PHYSICAL_MEMORY:
    if (Out == NULL || OutSize < RKG_QAI_PA_CAPS_SIZE) {
      St = STATUS_BUFFER_TOO_SMALL;
      break;
    }
    // 结构只有一个 PHYSICAL_ADDRESS；2.7 档的纯函数不会给出这一档，大小已由上面的 C_ASSERT 锁住。
    RtlZeroMemory(Out, RKG_QAI_PA_CAPS_SIZE);
    *(UNALIGNED ULONGLONG *)Out = RKG_QAI_PA_LIMIT;
    St = STATUS_SUCCESS;
    break;
  case RKG_QAI_ANSWER_ZERO_CAPS:
    if (Out == NULL || OutSize < RKG_QAI_IOMMU_CAPS_SIZE) {
      St = STATUS_BUFFER_TOO_SMALL;
      break;
    }
    RtlZeroMemory(Out, RKG_QAI_IOMMU_CAPS_SIZE);      // 隔离、重映射、GPU VA IOMMU 都不支持
    St = STATUS_SUCCESS;
    break;
  case RKG_QAI_ANSWER_REFUSED:
    St = STATUS_NOT_SUPPORTED;
    break;
  default:                                            // RKG_QAI_ANSWER_UNKNOWN 不会进这个函数
    St = STATUS_NOT_SUPPORTED;
    break;
  }
  // 第一次被问：写一行带类型名、入出大小、实际状态码与原因；之后只计数（Diag.Qai 在分发前已按调用加 1）。
  if (LogIdx < RKG_QAI_ANSWER_COUNT && InterlockedIncrement(&RkgQaiNewTypeLogSeq[LogIdx]) == 1) {
    if (St == STATUS_SUCCESS) {
      GpuLog('I', "qai: type %u (%s) in %u out %u -> success: %s", Type, RkgQaiTypeName(Type), InSize, OutSize, A->Reason);
    } else {
      GpuLog('W', "qai: type %u (%s) in %u out %u -> 0x%08x: %s", Type, RkgQaiTypeName(Type), InSize, OutSize, St,
             A->Reason);
    }
  }
  return St;
}

// ---- (0) UMDRIVERPRIVATE ------------------------------------------------------------------------------------------------
C_ASSERT(sizeof(struct rkgpu_version) == RKG_QAI_VERSION_BYTES_V1);
C_ASSERT(sizeof(RKG_QAI_VERSION_OUT) == RKG_QAI_VERSION_BYTES);
C_ASSERT(FIELD_OFFSET(RKG_QAI_VERSION_OUT, hw) == RKG_QAI_VERSION_HW_OFFSET);
C_ASSERT(FIELD_OFFSET(RKG_QAI_VERSION_OUT, hw) + sizeof(struct rkgpu_adapter_hw) == RKG_QAI_VERSION_BYTES_HW);
C_ASSERT(FIELD_OFFSET(RKG_QAI_VERSION_OUT, luid_low) == RKG_QAI_VERSION_LUID_OFFSET);

// 适配器的硬件事实（VERSION 载荷的 struct rkgpu_adapter_hw）。引擎启动过时取引擎读的 GPU_INFO（与 DEV_QUERY 的
// gpu_info 同值）；还没有时取 StartDevice 上电时读的 GPU_ID 与 SHADER_PRESENT（acpi.c 写进 Dev->GpuId、
// Dev->ShaderPresent）。GPU_ID 为 0 或全 1（没读到、读断电的单元）时不置 VALID，其余字段写 0。只读、不访问硬件。
static VOID
RkgQaiAdapterHw (_In_ PGPU_DEVICE Dev, _Out_ struct rkgpu_adapter_hw *Hw)
{
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG       GpuId = (Eng != NULL && Eng->GpuInfo.gpu_id != 0u) ? Eng->GpuInfo.gpu_id : Dev->GpuId;
  ULONG64     Cores = (Eng != NULL && Eng->GpuInfo.shader_present != 0ull) ? Eng->GpuInfo.shader_present : Dev->ShaderPresent;

  RtlZeroMemory(Hw, sizeof(*Hw));
  if (GpuId != 0u && GpuId != 0xFFFFFFFFu) {
    Hw->gpu_id = GpuId;
    Hw->shader_present = Cores;
    Hw->flags = RKGPU_ADAPTER_HW_F_VALID;
  }
}

// afbc scanout 一行的限频：签名（答案、口号与窗口号）与上一次不同才写，相同不写。
// 签名打包进一个 LONG：bit0 答案、bit8..15 口号、bit16..23 窗口号；初值 -1 = 还没写过。
// 两个线程同时回答时最坏多写或漏写一行，下次不同还会写；QueryAdapterInfo 在 PASSIVE 调，
// Interlocked 操作足够。任意 IRQL。
static volatile LONG RkgQaiAfbcScanoutLast = -1;

static volatile LONG RkgQaiAfbcOverlayLast = -1;

// 签名与上一次不同、而且本线程抢到了更新时返回 TRUE（该写一行）。
static BOOLEAN
RkgQaiSigChanged (volatile LONG *Last, LONG Sig)
{
  LONG Old = InterlockedCompareExchange(Last, 0, 0);

  if (Old == Sig) {
    return FALSE;
  }
  return (InterlockedCompareExchange(Last, Sig, Old) == Old) ? TRUE : FALSE;   // 别的线程刚改过：这次不写
}

static VOID
RkgQaiAfbcScanoutLog (uint32_t Scanout, uint32_t Port, uint32_t Win)
{
  LONG Sig = (LONG)((Scanout & 1u) | ((Port & 0xFFu) << 8) | ((Win & 0xFFu) << 16));

  if (!RkgQaiSigChanged(&RkgQaiAfbcScanoutLast, Sig)) {
    return;
  }
  GpuLog('I', "qai: afbc scanout %u: port %u desktop window %u is %sa cluster window; "
         "user mode creates the dwm primary surface %s",
         Scanout, Port, Win, (Scanout != 0u) ? "" : "not ", (Scanout != 0u) ? "afbc" : "linear");
}

// 应用可显示缓冲那一位的日志，限频同上。签名：bit0 答案、bit1/bit2 两个口有没有池、bit8..15 与 bit16..23 两个口的
// 第一层叠加窗口。不许可时写出第一个不满足的口与窗口名（对象是口，字段是池的第一层叠加窗口）。
static VOID
RkgQaiAfbcOverlayLog (uint32_t Scanout, const ULONG *Pool, const ULONG *Win, uint32_t BadPort)
{
  LONG Sig = (LONG)((Scanout & 1u) | ((Pool[0] & 1u) << 1) | ((Pool[1] & 1u) << 2) | ((Win[0] & 0xFFu) << 8) |
                    ((Win[1] & 0xFFu) << 16));

  if (!RkgQaiSigChanged(&RkgQaiAfbcOverlayLast, Sig)) {
    return;
  }
  if (Scanout != 0u) {
    GpuLog('I', "qai: afbc overlay scanout 1: port 0 first overlay %s, port 1 first overlay %s: every port with an "
           "overlay pool has a cluster window there; user mode creates application displayable buffers afbc",
           (Pool[0] != 0u) ? RkgDispCalcMpoWinLabel(Win[0]) : "none (no pool)",
           (Pool[1] != 0u) ? RkgDispCalcMpoWinLabel(Win[1]) : "none (no pool)");
  } else {
    GpuLog('I', "qai: afbc overlay scanout 0: port %u overlay window %s (%u) is not a cluster window; user mode "
           "creates application displayable buffers linear (the dwm primary surface follows the desktop window)",
           BadPort, RkgDispCalcMpoWinLabel(Win[BadPort & 1u]), (uint32_t)Win[BadPort & 1u]);
  }
}

// DEV_QUERY TIMESTAMP_INFO 在运行时电源断电期间取不到活跃引用而被拒的次数（原因行只写第一次）
static volatile LONG RkgQaiTsRefused;

// 入：RKG_QAI_PRIV_HDR（Magic/Version/Type/QueryType）；出：同一个 20 B 头（Magic、Version 1、Type 回显、QueryType 回显、
// PayloadSize）+ 载荷从偏移 20 起（memcpy 到 (PUCHAR)Out + sizeof(RKG_QAI_PRIV_HDR)，不用"头 + 结构"的复合结构——那样载荷会因
// 对齐落在 24）。VERSION = RKG_QAI_VERSION_OUT（struct rkgpu_version 加适配器的硬件事实与 LUID，176 B；载荷空间不足时只回
// 168 或 152 B，长度协商见 RkgpuQaiVersionBytes；任何时候可答，StartDevice 之前硬件事实不带 VALID、LUID 不带 F_LUID）；DEVICE_INFO = struct rkgpu_device_info（176 B）、
// DEV_QUERY = QueryType 对应结构：依赖硬件/引擎，StartDevice 前返回 DEVICE_NOT_READY。
static NTSTATUS
RkgQaiUmdPrivate (_In_ PGPU_DEVICE Dev, _In_reads_bytes_(InSize) const VOID *In, _In_ ULONG InSize,
                  _Inout_updates_bytes_(OutSize) PVOID Out, _In_ ULONG OutSize)
{
  RKG_QAI_PRIV_HDR          Hin;                              // 输入头副本（In 无效时取自 Out；读出之后 Out 的头才被覆盖）
  RKG_QAI_PRIV_HDR          H;
  PUCHAR                    Payload;
  ULONG                     Room;
  ULONG                     Bytes = 0;
  RKG_REQ                   Req;
  NTSTATUS                  St;

  if (Out == NULL || OutSize < sizeof(RKG_QAI_PRIV_HDR)) {
    return STATUS_BUFFER_TOO_SMALL;
  }
  Payload = (PUCHAR)Out + sizeof(RKG_QAI_PRIV_HDR);
  if (In != NULL && InSize >= sizeof(Hin)) {
    Hin = *(const RKG_QAI_PRIV_HDR *)In;
  } else {
    Hin = *(const RKG_QAI_PRIV_HDR *)Out;
    if (Hin.Magic == 0 && Hin.Version == 0 && Hin.Type == 0) {
      // 开发板实测：dxgkrnl 把 KMTQAITYPE_UMDRIVERPRIVATE 交给 GPU 内核驱动时 pInputData = NULL、
      // InputDataSize = 0，而且 pOutputData 是它预先清零的内核缓冲——用户态放在私有缓冲里的头不会传进来。这里不再
      // 自己清零 Out，读到全 0 头就按没有头处理。所以这一类型在 WDDM 2.6 下只能是"纯输出"：没有头就按 VERSION 回答
      // （标识头 + struct rkgpu_version，回归的 kmtprobe open 一步据此判定）；按子类型的查询（DEVICE_INFO /
      // DEV_QUERY）走 Escape 0xC00 段。
      RtlZeroMemory(&Hin, sizeof(Hin));
      Hin.Magic = RKG_QAI_PRIV_MAGIC;
      Hin.Version = RKG_QAI_PRIV_VERSION;
      Hin.Type = RKG_QAI_VERSION;
      GpuLog('I', "qai:   UMDRIVERPRIVATE: no header from dxgkrnl (In %p %u bytes, Out %p %u bytes header is all zero): "
             "answering VERSION", In, InSize, Out, OutSize);
    }
  }
  if (Hin.Magic != RKG_QAI_PRIV_MAGIC || Hin.Version != RKG_QAI_PRIV_VERSION) {
    // 打出实际看到的头，用来分清"dxgkrnl 没把用户缓冲拷进 Out"与"工具放的头不对"
    GpuLog('W', "qai:   UMDRIVERPRIVATE: bad header magic 0x%08x version %u type %u (from %s; In %p %u bytes, Out %p %u bytes)",
           Hin.Magic, Hin.Version, Hin.Type, (In != NULL && InSize >= sizeof(Hin)) ? "In" : "Out", In, InSize, Out, OutSize);
    return STATUS_INVALID_PARAMETER;
  }
  Room = OutSize - (ULONG)sizeof(RKG_QAI_PRIV_HDR);
  RtlZeroMemory(&Req, sizeof(Req));                           // RkgIo_VERSION/DEVICE_INFO 只读 Req->Dev/Eng
  Req.Dev = Dev;
  Req.Eng = RkgEng(Dev);

  switch (Hin.Type) {
  case RKG_QAI_VERSION: {
    RKG_QAI_VERSION_OUT V;

    Bytes = RkgpuQaiVersionBytes(Room);
    if (Bytes == 0u) {
      return STATUS_BUFFER_TOO_SMALL;
    }
    St = RkgIo_VERSION(&Req, &V.version);
    if (NT_SUCCESS(St)) {
      RkgQaiAdapterHw(Dev, &V.hw);
      // 适配器 LUID：D3D9 的适配器回调给不出 LUID [SDK: um/d3dumddi.h]，用户态驱动从这里取。值是系统在
      // StartDevice 给的 DXGK_START_INFO.AdapterLuid [SDK: km/dispmprt.h DXGK_START_INFO]；StartDevice 之前为 0、不置 F_LUID
      V.luid_low = Dev->AdapterLuid.LowPart;
      V.luid_high = Dev->AdapterLuid.HighPart;
      if (Dev->Started && (Dev->AdapterLuid.LowPart != 0u || Dev->AdapterLuid.HighPart != 0)) {
        V.hw.flags |= RKGPU_ADAPTER_HW_F_LUID;
      }
      // AFBC 扫描能力：StartDevice 之后显示上下文在，两个口的桌面窗口记录才有效（记录在建立显示上下文时定值，
      // 第一个口的换窗在 StartDevice 里完成）。都满足时置 SCANOUT，用户态据此决定 dwm 主表面按 AFBC 还是线性建。
      // 答案与上一次不同才写一行（防重复）；载荷空间不足 168 时 hw 不出缓冲，答案照算（窗口记录与载荷空间无关）。
      if (Dev->Started && Dev->Disp != NULL) {
        uint32_t BadPort = 0;
        uint32_t Scanout = RkgDispCalcAfbcScanout((uint32_t)Dev->Disp->DeskWin[RKG_DISP_PORT0],
                                                  (uint32_t)Dev->Disp->DeskWin[RKG_DISP_PORT1], &BadPort);

        V.hw.flags |= RKGPU_ADAPTER_HW_F_AFBC_KNOWN;
        if (Scanout != 0u) {
          V.hw.flags |= RKGPU_ADAPTER_HW_F_AFBC_SCANOUT;
          RkgQaiAfbcScanoutLog(1u, RKG_DISP_PORT0, (uint32_t)Dev->Disp->DeskWin[RKG_DISP_PORT0]);
        } else {
          RkgQaiAfbcScanoutLog(0u, BadPort,
                               (BadPort == RKG_DISP_PORT1) ? (uint32_t)Dev->Disp->DeskWin[RKG_DISP_PORT1]
                                                           : (uint32_t)Dev->Disp->DeskWin[RKG_DISP_PORT0]);
        }
      }
      // 应用可显示缓冲的一位：每个有叠加池的口，池的第一层叠加窗口都是 Cluster 窗口。池按"目标 2 不在已提交拓扑"的
      // 窗口布局算（RkgDispMpoPoolOverlay 取划分函数算出的两笔，不读寄存器现值），答案在设备生命期里不变：目标 2 进出
      // 拓扑时这一行不变，`DeskCluster` 缺省 3 时两个口的第一层叠加是 CLUSTER3 与 CLUSTER0。不满足时把第一个不满足的
      // 口与窗口编号放进两个字段，用户态的原因行据此写出口号与窗口名；编号 0 是 CLUSTER0，两个字段只在不满足时写，
      // 所以 0 不会被当成"没有窗口"。
      if (Dev->Started && Dev->Disp != NULL) {
        ULONG    OvlPool[RKG_DISP_PORT_COUNT];
        ULONG    OvlWin[RKG_DISP_PORT_COUNT];
        uint32_t BadPort = 0;
        uint32_t BadWin = 0;
        uint32_t Ovl;

        OvlPool[RKG_DISP_PORT0] = RkgDispMpoPoolOverlay(Dev->Disp, RKG_DISP_PORT0, &OvlWin[RKG_DISP_PORT0]);
        OvlPool[RKG_DISP_PORT1] = RkgDispMpoPoolOverlay(Dev->Disp, RKG_DISP_PORT1, &OvlWin[RKG_DISP_PORT1]);
        Ovl = RkgDispCalcAfbcOverlayScanout((uint32_t)OvlPool[RKG_DISP_PORT0], (uint32_t)OvlWin[RKG_DISP_PORT0],
                                            (uint32_t)OvlPool[RKG_DISP_PORT1], (uint32_t)OvlWin[RKG_DISP_PORT1],
                                            &BadPort, &BadWin);
        V.hw.flags |= RKGPU_ADAPTER_HW_F_AFBC_OVL_KNOWN;
        if (Ovl != 0u) {
          V.hw.flags |= RKGPU_ADAPTER_HW_F_AFBC_OVL_SCANOUT;
        } else {
          V.hw.flags |= ((BadPort & RKGPU_ADAPTER_HW_AFBC_OVL_PORT_MASK) << RKGPU_ADAPTER_HW_AFBC_OVL_PORT_SHIFT) |
                        ((BadWin & RKGPU_ADAPTER_HW_AFBC_OVL_WIN_MASK) << RKGPU_ADAPTER_HW_AFBC_OVL_WIN_SHIFT);
        }
        RkgQaiAfbcOverlayLog(Ovl, OvlPool, OvlWin, BadPort);
      }
      RtlCopyMemory(Payload, &V, Bytes);         // 只回调用方放得下的那一种长度（152、168 或 176）
    } else {
      Bytes = 0;
    }
    break;
  }
  case RKG_QAI_DEVICE_INFO: {
    struct rkgpu_device_info D;

    if (!Dev->Started || Req.Eng == NULL) {
      return STATUS_DEVICE_NOT_READY;                         // StartDevice 之前依赖硬件的类型
    }
    if (Room < sizeof(D)) {
      return STATUS_BUFFER_TOO_SMALL;
    }
    St = RkgIo_DEVICE_INFO(&Req, &D);
    if (NT_SUCCESS(St)) {
      RtlCopyMemory(Payload, &D, sizeof(D));
      Bytes = sizeof(D);
    }
    break;
  }
  case RKG_QAI_DEV_QUERY:
    if (!Dev->Started || Req.Eng == NULL) {
      return STATUS_DEVICE_NOT_READY;
    }
    if (Hin.QueryType == RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO) {
      // TIMESTAMP_INFO 读 GPU 时间戳寄存器（panthor 的 panthor_query_timestamp_info 同样先唤醒设备）。QueryAdapterInfo
      // 在 PASSIVE、本驱动在这里不持任何锁：取活跃引用（GPU 在 F1 时唤醒并等返回 F0），用完放；取不到按拒绝返回
      St = RkgGpuRtpmHwEnter(Dev, RKG_GPU_RTPM_B_QAI_TIMESTAMP, "QAI DEV_QUERY TIMESTAMP_INFO");
      if (!NT_SUCCESS(St)) {
        // 拒绝写原因：对象是 UMDRIVERPRIVATE 的 DEV_QUERY，同一原因只写第一次，之后计数
        if (InterlockedIncrement(&RkgQaiTsRefused) == 1) {
          GpuLog('W', "qai: UMDRIVERPRIVATE DEV_QUERY type %lu (TIMESTAMP_INFO) refused -> 0x%08x: the GPU is powered off "
                 "by the runtime power and did not come back to F0 (HwState %s); later refusals are only counted",
                 Hin.QueryType, St, GpuStateName(Dev->HwState));
        }
        return St;
      }
      St = RkgEngineQueryInfo(Req.Eng, Hin.QueryType, Payload, Room, &Bytes);
      RkgGpuRtpmHwLeave(Dev, "QAI DEV_QUERY TIMESTAMP_INFO");
    } else {
      St = RkgEngineQueryInfo(Req.Eng, Hin.QueryType, Payload, Room, &Bytes);   // 只读缓存，断电期间仍然回答
    }
    break;
  default:
    return STATUS_INVALID_PARAMETER;
  }
  if (!NT_SUCCESS(St)) {
    return St;
  }
  RtlZeroMemory(&H, sizeof(H));
  H.Magic = RKG_QAI_PRIV_MAGIC;
  H.Version = RKG_QAI_PRIV_VERSION;
  H.Type = Hin.Type;
  H.QueryType = Hin.QueryType;
  H.PayloadSize = Bytes;
  RtlCopyMemory(Out, &H, sizeof(H));
  return STATUS_SUCCESS;
}

// ---- QAI 诊断日志 ----------------------------------------------------------------------------------------------------------
// DXGKQAITYPE_* 名字表：数值照 WDK 26100 的 d3dkmddi.h 中 _DXGK_QUERYADAPTERINFOTYPE（0..48，其中 32 号在头文件中没有）。
// 本驱动的 DDI 级别取 27～32（ddilevel.h），缺省 30（WDDM 3.0）；头文件对这组查询类型的枚举名不全（32 号没有定义），
// 所以按数值写字符串、不引用枚举常量；可见的几个用 C_ASSERT 对一下数值。
static const PCSTR RkgQaiNames[49] = {
  [0]  = "UMDRIVERPRIVATE",            [1]  = "DRIVERCAPS",                [2]  = "QUERYSEGMENT",
  [3]  = "RESERVED",                   [4]  = "QUERYSEGMENT2",             [5]  = "QUERYSEGMENT3",
  [6]  = "NUMPOWERCOMPONENTS",         [7]  = "POWERCOMPONENTINFO",        [8]  = "PREFERREDGPUNODE",
  [9]  = "POWERCOMPONENTPSTATEINFO",   [10] = "HISTORYBUFFERPRECISION",    [11] = "QUERYSEGMENT4",
  [12] = "SEGMENTMEMORYSTATE",         [13] = "GPUMMUCAPS",                [14] = "PAGETABLELEVELDESC",
  [15] = "PHYSICALADAPTERCAPS",        [16] = "DISPLAY_DRIVERCAPS_EXTENSION", [17] = "INTEGRATED_DISPLAY_DESCRIPTOR",
  [18] = "UEFIFRAMEBUFFERRANGES",      [19] = "QUERYCOLORIMETRYOVERRIDES", [20] = "DISPLAYID_DESCRIPTOR",
  [21] = "FRAMEBUFFERSAVESIZE",        [22] = "HARDWARERESERVEDRANGES",    [23] = "INTEGRATED_DISPLAY_DESCRIPTOR2",
  [24] = "NODEPERFDATA",               [25] = "ADAPTERPERFDATA",           [26] = "ADAPTERPERFDATA_CAPS",
  [27] = "GPUVERSION",                 [28] = "DEVICE_TYPE_CAPS",          [29] = "WDDMDEVICECAPS",
  [30] = "GPUPCAPS",                   [31] = "QUERYTARGETGAMMACAPS",      [33] = "SCANOUT_CAPS",
  [34] = "PHYSICAL_MEMORY_CAPS",       [35] = "IOMMU_CAPS",                [36] = "HARDWARERESERVEDRANGES2",
  [37] = "NATIVE_FENCE_CAPS",          [38] = "USERMODESUBMISSION_CAPS",   [39] = "DIRTYBITTRACKINGCAPS",
  [40] = "DIRTYBITTRACKINGSEGMENTCAPS", [41] = "SCATTER_RESERVE",          [42] = "QUERYPAGINGBUFFERINFO",
  [43] = "QUERYSEGMENTCOUNT",          [44] = "QUERYSEGMENT5",             [45] = "QUERYMMUCOUNT",
  [46] = "QUERYMMUS",                  [47] = "64BITONLYCAPS",             [48] = "PAGINGPROCESSGPUVASIZE",
};
C_ASSERT(DXGKQAITYPE_UMDRIVERPRIVATE == 0 && DXGKQAITYPE_QUERYSEGMENT4 == 11 && DXGKQAITYPE_PHYSICALADAPTERCAPS == 15);
C_ASSERT(DXGKQAITYPE_DISPLAY_DRIVERCAPS_EXTENSION == 16 && DXGKQAITYPE_GPUVERSION == 27 && DXGKQAITYPE_WDDMDEVICECAPS == 29 && DXGKQAITYPE_SCANOUT_CAPS == 33);
C_ASSERT(DXGKQAITYPE_DISPLAYID_DESCRIPTOR == 20 && DXGKQAITYPE_QUERYCOLORIMETRYOVERRIDES == 19);

// 类型号 → 名字（不带 DXGKQAITYPE_ 前缀），不认识的回 "?"。任意 IRQL
_Use_decl_annotations_
PCSTR
RkgQaiTypeName (ULONG QaiType)
{
  if (QaiType < ARRAYSIZE(RkgQaiNames) && RkgQaiNames[QaiType] != NULL) {
    return RkgQaiNames[QaiType];
  }
  return "?";
}

// UMDRIVERPRIVATE 子类型（RKG_QAI_PRIV_HDR.Type）→ 名字
static PCSTR
RkgQaiPrivTypeName (ULONG PrivType)
{
  switch (PrivType) {
  case RKG_QAI_VERSION:
    return "VERSION";
  case RKG_QAI_DEVICE_INFO:
    return "DEVICE_INFO";
  case RKG_QAI_DEV_QUERY:
    return "DEV_QUERY";
  default:
    return "?";
  }
}

// QUERYSEGMENT4 进来时 dxgkrnl 给的值（应答会改写，所以调用前取）；首趟判据与 RkgQaiQuerySegment4 相同
typedef struct _RKG_QAI_SEG4_IN {
  BOOLEAN   Valid;              // 类型是 QUERYSEGMENT4 且输出缓冲够一个 DXGK_QUERYSEGMENTOUT4
  BOOLEAN   FirstPass;          // NbSegment == 0 或 pSegmentDescriptor == NULL
  UINT      NbSegment;
  ULONG64   Stride;
  PVOID     Descriptors;
} RKG_QAI_SEG4_IN;

static VOID
RkgQaiSeg4Before (_In_ ULONG Type, _In_opt_ const VOID *Out, _In_ ULONG OutSize, _Out_ RKG_QAI_SEG4_IN *S)
{
  const DXGK_QUERYSEGMENTOUT4 *O = (const DXGK_QUERYSEGMENTOUT4 *)Out;

  RtlZeroMemory(S, sizeof(*S));
  if (Type != DXGKQAITYPE_QUERYSEGMENT4 || O == NULL || OutSize < sizeof(*O)) {
    return;
  }
  S->Valid = TRUE;
  S->FirstPass = (BOOLEAN)(O->NbSegment == 0 || O->pSegmentDescriptor == NULL);
  S->NbSegment = O->NbSegment;
  S->Stride = (ULONG64)O->SegmentDescriptorStride;
  S->Descriptors = O->pSegmentDescriptor;
}

// QueryAdapterInfo 日志的去重：按（类型，状态码，细分）记第一次。细分 = QUERYSEGMENT4 的首趟 / 第二趟、UMDRIVERPRIVATE 的
// 子类型，其余为 0。表满之后新出现的组合共用一个溢出计数，只在第一次写一行。次数由 Dev->Diag.Qai 体现。
#define RKG_QAI_LOG_SLOTS  64u
static volatile LONG64 RkgQaiLogKeys[RKG_QAI_LOG_SLOTS];
static volatile LONG   RkgQaiLogOverflow;

// 去重表的比较交换（任意 IRQL）：表本身与认领的规则在 escape_calc.h
static int64_t
RkgQaiLogCas (volatile int64_t *Target, int64_t Exchange, int64_t Comparand)
{
  return (int64_t)InterlockedCompareExchange64((volatile LONG64 *)Target, (LONG64)Exchange, (LONG64)Comparand);
}

static BOOLEAN
RkgQaiLogFirst (_In_ ULONG Type, _In_ NTSTATUS St, _In_ ULONG Sub)
{
  uint32_t Claim = RkgLogDedupClaim((volatile int64_t *)RkgQaiLogKeys, RKG_QAI_LOG_SLOTS,
                                    RkgQaiLogKey(Type, (uint32_t)St, Sub), RkgQaiLogCas);

  if (Claim == RKG_LOG_DEDUP_NEW) {
    return TRUE;                                     // 新组合：占了一格
  }
  if (Claim == RKG_LOG_DEDUP_SEEN) {
    return FALSE;                                    // 写过
  }
  if (InterlockedIncrement(&RkgQaiLogOverflow) == 1) {
    GpuLog('W', "qai: log dedup table full (%u type/status pairs): type %u status 0x%08x and later new pairs are only counted",
           RKG_QAI_LOG_SLOTS, Type, St);
  }
  return FALSE;
}

// 每种（类型，状态码，细分）第一次返回前记：'I' 总行（大小取 dxgkrnl 给的原值）+ QUERYSEGMENT4/UMDRIVERPRIVATE 细节行 +
// 失败时 'W'；之后同一组合只计数。PASSIVE
static VOID
RkgQaiLogCall (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_QUERYADAPTERINFO *A, _In_ ULONG Type, _In_opt_ const VOID *In,
               _In_ ULONG InSize, _In_opt_ const VOID *Out, _In_ ULONG OutSize, _In_ const RKG_QAI_SEG4_IN *Seg4,
               _In_ NTSTATUS St)
{
  // 34～46 的日志由 RkgQaiNewType 写（第一次一行，之后仅计数），这里不再每调记一行。
  if (RkgQaiAnswerInfo(RKG_DDI_LEVEL, Type) != NULL) {
    return;
  }
  {
    ULONG Sub = 0;

    if (Seg4->Valid) {
      Sub = Seg4->FirstPass ? 1u : 2u;
    } else if (Type == DXGKQAITYPE_UMDRIVERPRIVATE && In != NULL && InSize >= sizeof(RKG_QAI_PRIV_HDR)) {
      Sub = 3u + (ULONG)((const RKG_QAI_PRIV_HDR *)In)->Type;
    }
    if (!RkgQaiLogFirst(Type, St, Sub)) {
      return;
    }
  }
  GpuLog('I', "qai: type %u (%s) in %u out %u -> 0x%08x", Type, RkgQaiTypeName(Type), A->InputDataSize, A->OutputDataSize, St);
  if (Seg4->Valid) {
    const DXGK_QUERYSEGMENTOUT4 *O = (const DXGK_QUERYSEGMENTOUT4 *)Out;

    if (Seg4->FirstPass) {
      GpuLog('I', "qai:   QUERYSEGMENT4 first pass (NbSegment in %u, descriptors %p, stride in %llu): NbSegment out %u",
             Seg4->NbSegment, Seg4->Descriptors, Seg4->Stride, O->NbSegment);
    } else {
      GpuLog('I', "qai:   QUERYSEGMENT4 second pass (NbSegment in %u, descriptors %p): stride %llu -> %llu (descriptor %u "
             "bytes), NbSegment out %u, paging buffer segment %u size %u private %u", Seg4->NbSegment, Seg4->Descriptors,
             Seg4->Stride, (ULONG64)O->SegmentDescriptorStride, (ULONG)sizeof(DXGK_SEGMENTDESCRIPTOR4), O->NbSegment,
             O->PagingBufferSegmentId, O->PagingBufferSize, O->PagingBufferPrivateDataSize);
    }
  } else if (Type == DXGKQAITYPE_QUERYSEGMENT4) {
    GpuLog('I', "qai:   QUERYSEGMENT4: output buffer %p too small for DXGK_QUERYSEGMENTOUT4 (%u bytes)", Out,
           (ULONG)sizeof(DXGK_QUERYSEGMENTOUT4));
  }
  if (Type == DXGKQAITYPE_UMDRIVERPRIVATE) {
    if (In != NULL && InSize >= sizeof(RKG_QAI_PRIV_HDR)) {
      const RKG_QAI_PRIV_HDR *I = (const RKG_QAI_PRIV_HDR *)In;
      ULONG                   Payload = 0;

      if (St == STATUS_SUCCESS && Out != NULL && OutSize >= sizeof(RKG_QAI_PRIV_HDR)) {
        Payload = ((const RKG_QAI_PRIV_HDR *)Out)->PayloadSize;
      }
      GpuLog('I', "qai:   UMDRIVERPRIVATE sub-type %u (%s) query type %u, magic 0x%08x version %u, payload out %u bytes, "
             "started %u", (ULONG)I->Type, RkgQaiPrivTypeName(I->Type), I->QueryType, I->Magic, (ULONG)I->Version, Payload,
             Dev->Started);
    } else {
      GpuLog('I', "qai:   UMDRIVERPRIVATE: no private header (input %p, %u bytes, need %u)", In, InSize,
             (ULONG)sizeof(RKG_QAI_PRIV_HDR));
    }
  }
  if (St != STATUS_SUCCESS && Type >= DXGKQAITYPE_NODEPERFDATA && Type <= DXGKQAITYPE_ADAPTERPERFDATA_CAPS) {
    // 24/25/26 的 INVALID_PARAMETER 有三种来源（pInputData NULL / 不足 4 字节 / 值非 0），W 行仅有 size，补记输入原值
    GpuLog('I', "qai:   %s input %p (%u bytes) value 0x%08x", RkgQaiTypeName(Type), In, InSize,
           (In != NULL && InSize >= sizeof(UINT)) ? *(const UINT *)In : 0xFFFFFFFFu);
  }
  if (St != STATUS_SUCCESS) {
    GpuLog('W', "ddi: QueryAdapterInfo -> 0x%08x (type %u %s, in %u out %u, started %u)", St, Type, RkgQaiTypeName(Type),
           A->InputDataSize, A->OutputDataSize, Dev->Started);
  }
}

/* 半虚拟化观测——系统带 VirtualMachineData 或 SecureVirtualMachine 来问的查询，每种类型仅记第一次，之后仅计数
 * （计数在 Eng->Pv.QaiCount[槽]）。GpuPv 关时系统不会带这两个标志（它不把本适配器当可半虚拟化的适配器）；缺省开时
 * 系统可能带来这两个标志，这一行按类型各记一次。类型号 >= 64 的共用最后一个槽（与 RKG_DIAG 的未知类型表同口径）。 */
static VOID
RkgQaiLogVirtual (PGPU_DEVICE Dev, IN_CONST_PDXGKARG_QUERYADAPTERINFO A, ULONG Type)
{
  PRKG_ENGINE  Eng = RkgEng(Dev);
  RKG_PV_OBS  *O;
  ULONG        Slot;
  ULONG        Old;
  LONG         Nth;

  if (Eng == NULL || A == NULL || !RkgPvQueryIsVirtual(A->Flags.VirtualMachineData, A->Flags.SecureVirtualMachine)) {
    return;
  }
  O = &Eng->Pv;
  Slot = RkgPvQaiSlot(Type);
  Old = (ULONG)InterlockedOr(&O->QaiSeen[RkgPvSeenWord(Slot)], (LONG)RkgPvSeenBit(Slot));
  Nth = InterlockedIncrement(&O->QaiCount[Slot]);
  if (RkgPvFirstLog((int32_t)Old, Slot)) {
    GpuLog('I', "qai: type %u (%s) asked for a virtual machine #%ld (flags 0x%x: VirtualMachineData %u, "
           "SecureVirtualMachine %u), in %u out %u; later queries of this type are only counted", Type,
           RkgQaiTypeName(Type), Nth, A->Flags.Value, (ULONG)A->Flags.VirtualMachineData,
           (ULONG)A->Flags.SecureVirtualMachine, A->InputDataSize, A->OutputDataSize);
  }
}

/* DxgkDdiQueryAdapterInfo（PASSIVE）。按类型分发，返回前统一调用 RkgQaiLogCall 写日志。 */
NTSTATUS APIENTRY RkgDxgkQueryAdapterInfo(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_QUERYADAPTERINFO pQueryAdapterInfo)
{
    PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;
    const VOID *In;
    PVOID       Out;
    ULONG       InSize;
    ULONG       OutSize;
    ULONG       Type;
    NTSTATUS    St;
    RKG_QAI_SEG4_IN Seg4;                            /* QUERYSEGMENT4 进来时的值（日志用） */
    const RKG_QAI_ANSWER_INFO *A;                    /* 34～46 的回答方式 */

    if (Dev == NULL) {
        GpuLog('W', "ddi: QueryAdapterInfo -> 0x%08x (null adapter)", STATUS_INVALID_PARAMETER);
        return STATUS_INVALID_PARAMETER;
    }
    RkgDiagCountDdi(Dev, RKG_DDI_QUERYADAPTERINFO);
    if (pQueryAdapterInfo == NULL) {
        GpuLog('W', "ddi: QueryAdapterInfo -> 0x%08x (null arguments)", STATUS_INVALID_PARAMETER);
        return STATUS_INVALID_PARAMETER;
    }
    Type = (ULONG)pQueryAdapterInfo->Type;
    RkgDiagCountQai(Dev, Type);                      /* 0xE01 的 QAI 计数表/未知表 */
    RkgQaiLogVirtual(Dev, pQueryAdapterInfo, Type);  /* 虚拟机发来的查询，每种类型仅记第一次 */
    In = pQueryAdapterInfo->pInputData;
    InSize = (In != NULL) ? pQueryAdapterInfo->InputDataSize : 0;
    Out = pQueryAdapterInfo->pOutputData;
    OutSize = (Out != NULL) ? pQueryAdapterInfo->OutputDataSize : 0;
    RkgQaiSeg4Before(Type, Out, OutSize, &Seg4);     /* 记下 QUERYSEGMENT4 进来时的值 */

    switch (Type) {
    case DXGKQAITYPE_UMDRIVERPRIVATE:
        St = RkgQaiUmdPrivate(Dev, In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_DRIVERCAPS:
        St = RkgQaiDriverCaps(Dev, Out, OutSize);
        break;
    case DXGKQAITYPE_DISPLAY_DRIVERCAPS_EXTENSION:
        St = RkgQaiDisplayDriverCapsExtension(Dev, Out, OutSize);
        break;
    case DXGKQAITYPE_DISPLAYID_DESCRIPTOR:
        St = RkgQaiDisplayIdDescriptor(Dev, In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_QUERYSEGMENT4:
        St = RkgQaiQuerySegment4(Dev, In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_GPUMMUCAPS:
        St = RkgQaiGpuMmuCaps(In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_PAGETABLELEVELDESC:
        St = RkgQaiPageTableLevelDesc(In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_PHYSICALADAPTERCAPS:
        St = RkgQaiPhysicalAdapterCaps(Dev, In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_WDDMDEVICECAPS:
        St = RkgQaiWddmDeviceCaps(In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_NUMPOWERCOMPONENTS:
        St = RkgQaiNumPowerComponents(Dev, Out, OutSize);
        break;
    case DXGKQAITYPE_POWERCOMPONENTINFO:
        // 报告的组件数为 0（开关为 0、开关为 2、没有视频节点）时与没有运行时电源时逐笔相同：落到未知类型的
        //   返返回值、Diag 未知表的计数与日志都与未知类型分支一致
        if (Dev->Vid.Rtpm.Reported == 0u) {
            RkgDiagNoteUnknownQai(Dev, Type);
            St = STATUS_NOT_SUPPORTED;
        } else {
            St = RkgQaiPowerComponentInfo(Dev, In, InSize, Out, OutSize);
        }
        break;
    case DXGKQAITYPE_HISTORYBUFFERPRECISION:
        St = RkgQaiHistoryBufferPrecision(Dev, In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_GPUVERSION:
        St = RkgQaiGpuVersion(Out, OutSize);
        break;
    case DXGKQAITYPE_NODEPERFDATA:
        St = RkgQaiNodePerfData(Dev, In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_ADAPTERPERFDATA:
        St = RkgQaiAdapterPerfData(Dev, In, InSize, Out, OutSize);
        break;
    case DXGKQAITYPE_ADAPTERPERFDATA_CAPS:
        St = RkgQaiAdapterPerfDataCaps(Dev, In, InSize, Out, OutSize);
        break;
    default:
        A = RkgQaiAnswerInfo(RKG_DDI_LEVEL, Type);   /* 34～46 有专门回答，表外的走未知类型 */
        if (A != NULL) {
            St = RkgQaiNewType(Type, A, InSize, Out, OutSize);
        } else if ((Type == DXGKQAITYPE_QUERYCOLORIMETRYOVERRIDES) && (Dev->Disp != NULL) &&
                   (Dev->Disp->GpuDisplay != 0) && (Dev->Disp->HdrCaps == 1)) {
            /* 开关 HdrCaps 恰为 1 时才应答类型 19。开关不设（含 2 等其它值）或没有显示上下文时
               落到下面的未知类型分支：返返回值、Diag 未知表的计数与日志都与不应答这一类型时相同。 */
            St = RkgQaiColorimetryOverrides(Dev, In, InSize, Out, OutSize);
        } else {
            RkgDiagNoteUnknownQai(Dev, Type);        /* 类型号进 Diag 未知表（>= 64 的 RkgDiagCountQai 已记） */
            St = STATUS_NOT_SUPPORTED;               /* 未支持类型的日志由下面 RkgQaiLogCall 写 */
        }
        break;
    }
    RkgQaiLogCall(Dev, pQueryAdapterInfo, Type, In, InSize, Out, OutSize, &Seg4, St);   /* 首次遇到的组合与失败都在这里写日志 */
    return St;
}
