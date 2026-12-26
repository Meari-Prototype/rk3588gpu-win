// alloc.c：WDDM 分配 DDI——CreateAllocation / DestroyAllocation / OpenAllocation / CloseAllocation（实做）、DescribeAllocation
//   （标准分配与 UMD 建的共享表面返回表面描述）、GetStandardAllocationDriverData（实做）——与 RKG_ALLOC 簿记，以及给分页引擎的分配查询 /
//   NOTIFY_RESIDENCY 簿记（wddmif.h 的分配查询与驻留簿记）。
// 文档：KMD-MEM-ALLOC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 分配模型：CreateAllocation 不分页（无 Mdl、无配额，后备页归 VidMm）；常规分配的段号取光圈段 1；F_UNCACHED 经
// RkgAllocQuery 交给分页引擎。本文件新建 RKG_ALLOC；第 1 段的 RKG_BO / RkgBoCreate / RKG_KBO 原样留给 MCU/AS0 与
// CSF 内核对象。适配器级计数进 RKG_DIAG 与日志，本进程的四项计数另进 RKG_PROCESS。
// 头文件（以头为准）：DXGK_ALLOCATIONINFO / DXGKARG_CREATEALLOCATION / DXGK_CREATEALLOCATIONFLAGS、DXGKARG_DESTROYALLOCATION /
// DXGK_DESTROYALLOCATIONFLAGS、DXGK_OPENALLOCATIONINFO / DXGKARG_OPENALLOCATION / DXGKARG_CLOSEALLOCATION、DXGKARGCB_GETHANDLEDATA、
// DXGKCB_ACQUIREHANDLEDATA / DXGKARGCB_RELEASEHANDLEDATA / DXGKCB_RELEASEHANDLEDATA（d3dkmddi.h）、
// DXGKRNL_INTERFACE.DxgkCbAcquireHandleData / DxgkCbReleaseHandleData（dispmprt.h）、DXGK_ALLOCATIONINFOFLAGS_WDDM2_0（d3dkmddi.h）。
// 不用 DxgkCbGetHandleData（dispmprt.h）：dxgkrnl 对 WDDM ≥ 2.0 的适配器在它里面恒返回 NULL。
//
// 引用计数规则：
//   RKG_ALLOC.Ref = 1（CreateAllocation 的创建引用，DestroyAllocation 放）+ 每个 OpenAllocation 建的设备侧对象 RKG_ALLOC_OPEN 各 1
//   （CloseAllocation 放）。归零才释放 RKG_ALLOC（只有簿记，没有放页、没有配额）。dxgkrnl 的正常顺序是 Create → Open(Create
//   标志) → … → Close → Destroy【推断，用 'I' 日志核对】；顺序反了也安全（谁最后放谁释放）。
//   Flags.Resource = 1 时 hResource 回写首个分配的 RKG_ALLOC*（不另建对象），DestroyAllocation 的 DestroyResource /
//   hResource 只记日志、不再单独释放（该分配本身在 pAllocationList 里已放）。
//   标准分配（CDD 的主表面 / 影子 / 暂存 / GDI 表面）走同一套规则：私有数据 RKG_STD_ALLOC_PRIV 由
//   RkgDxgkGetStandardAllocationDriverData 写出、dxgkrnl 原样转回 CreateAllocation【learn: DxgkDdiGetStandardAllocationDriverData
//   Remarks "Dxgkrnl subsequently passes the description to the DxgkDdiCreateAllocation"】；CreateAllocation 认 StdMagic、记表面
//   描述进 RKG_ALLOC（DescribeAllocation 返回宽高格式），引用计数与 UMD 分配一致（Create → Open(Create) → Close → Destroy，
//   开发板实测建/开/关/毁 11 次平衡）。其 CreateAllocation 的 Flags.Resource = 1（日志行带 "(resource)"）→ 按下文
//   的公式报 PermanentSysMem 0。空上下文（无私有数据的 GdiContext，ddi.c RkgCreateNullContext）不经本文件：不建组、不上 GPU，
//   其计数走 RKG_WSTAT 的 NullCtx* 三项（render.h；0xE01 的 alloc/process_alloc 仍只计分配，不含空上下文）。
//
// 函数一览：
//   RkgAllocFromHandle / RkgAllocOpenFromHandle / RkgAllocPut   句柄识别与引用计数
//   RkgAllocParsePriv                校验分配级私有数据（Version 2 = 共享头的 RKG_ALLOC_PRIV2）
//   RkgDxgkCreateAllocation          建分配：校验私有数据、建 RKG_ALLOC、填输出
//   RkgDxgkDestroyAllocation         销毁：放创建引用与簿记
//   RkgDxgkOpenAllocation            打开：DxgkCbAcquireHandleData 取返回 RKG_ALLOC、当场 DxgkCbReleaseHandleData，建设备侧引用
//   RkgDxgkCloseAllocation           关闭：放 OpenAllocation 建的引用
//   RkgDxgkDescribeAllocation        返回表面描述：标准分配返回宽高格式，UMD 建的共享表面也回，其余返回 STATUS_NOT_SUPPORTED
//                                    （dxgkrnl 要能描述 Present 的源分配，learn DxgkDdiDescribeAllocation Remarks）
//   RkgAllocNoteSurf / RkgAllocDescSource   CreateAllocation 从资源级私有数据 RKG_SURF_PRIV 取表面描述记进
//                                    RKG_ALLOC（校验与 DXGI → D3DDDIFORMAT 转换在 surfdesc.h，纯逻辑、有主机单测）；日志包装问来源
//   RkgDxgkGetStandardAllocationDriverData / RkgStdBytesPerPixel   标准分配私有数据 RKG_STD_ALLOC_PRIV（§0），
//                                    CreateAllocation 认它并把表面描述记进 RKG_ALLOC
//   RkgAllocQuery / RkgAllocNoteResidency   给分页引擎的分配查询与 NOTIFY_RESIDENCY 簿记（wddmif.h 的分配查询与驻留簿记）
//   RkgAllocRefByHandle / RkgAllocUnref / RkgAllocBstorBackingSet   共享后备存储的包装（bstor.c 调；取引用、放引用、
//                                    校验新位并读/写后备地址），RKG_ALLOC 的布局不对外
//
// 分配规则：
//   段选择          段选择由纯函数 RkgDispCalcAllocSegPlan 算（dispout_calc.c）：带 RKG_ALLOC_PRIV_F_DISPLAYABLE 的分配首选
//                   段 1、读/写集合 0x3（显示开且第 2 段存在时），段集合另记进 RKG_ALLOC.SegSet；主表面只放第 2 段。
//                   NOTIFY_RESIDENCY 的段号按段集合判，不只按 PreferredSeg 猜。
//   光圈段          vop_mmu 就绪（RkgVopMmuReady）后，全部可上屏的分配放段 1、读/写集合 0x1、CpuVisible 恒 1：主表面与能
//                   扫描的可显示候选报 HIGH 且 PermanentSysMem 0，降回记 Demoted；测试分配也放段 1（驻留即映射），不要求
//                   预留块。未就绪时按段选择一条的规则。
//   测试分配        F_SCANOUT_TEST 的测试分配放光圈段（段号 1）、打 AccessedPhysically 与 ExplicitResidencyNotification；
//                   RKG_ALLOC 记 ResSeg/ResAddr（NOTIFY_RESIDENCY 时填）。NOTIFY_RESIDENCY 同时把测试分配的段号与段内地址
//                   写进设备头（0xE03 没有分配句柄，只能经设备读）。主表面与可显示候选同样放光圈段。
//   归属进程        建分配时把归属进程记进 RKG_ALLOC（Owner + 它的 VM 引用），销毁计到它头上，不按当前 PID 找；归属进程
//                   已 DestroyProcess 时不计。开 / 关仍按本次 hDevice 的进程。判定在共享头的 RkgpuAllocAcctCharges，
//                   主机测试 KMD-DIAG-DESC 组回放。
//   翻页快照        RkgAllocQueryFlip：翻页路径按 hAllocation 只读分配记录快照（DIRQL：不拿锁、不分配、不写日志），供直接
//                   翻转核对与分类计数用。
//   修正档          可显示候选 + F_NO_CPU_VISIBLE（UMD 修正档，私有标志 0x21）只放第 2 段（集合 0x2）且 CpuVisible = 0：
//                   共享分配带 CpuVisible 时 dxgmms2 要求集合全为光圈段，集合 0x3 的建法必被拒（开发板实测）。CpuVisible
//                   取自纯函数的 SegPlan。
//   初始优先级      建分配时填初始优先级：主表面与第 2 段里的可显示分配取 HIGH，其余 NORMAL。系统为 0 时记 triage 4309，
//                   换出没有轻重依据。判定在共享头的 RkgpuAllocPriority，主机测试 KMD-MEM-ALLOC 组回放。
//   编译级别        3.0 起，用户态驱动建的主表面（F_SCANOUT，只放第 2 段）不报 CpuVisible：dxgmms2 在 3.0 起拒绝
//                   "CpuVisible 而段集合无光圈段"的分配，dwm 的主表面带 ManagedPrimary 位，不豁免。判定在 ddilevel.h
//                   （RkgDdiLevelAllocCpuVisible），主机测试 KMD-LC-UPG 组回放；2.7、2.9 档逐位不变。
//   历史缓冲        私有标志带 RKG_ALLOC_PRIV_F_HISTORY_BUFFER 时报 HistoryBuffer 与 CpuVisible、只放第 1 段、并入
//                   F_UNCACHED；与扫描、测试、可显示位同置或建成资源分配时拒绝并写原因。判定在 histbuf.h 的
//                   RkgHistAllocVerdict，主机单测同一份。
#include "ddilevel.h"         // 按编译级别定主表面报不报 CpuVisible；须在 wddmif.h 之前（同 qai.c）
#include "wddmif.h"
#include "surfdesc.h"
#include "stdalloc.h"         // 标准分配的尺寸、行距与受理判定（纯逻辑，主机单测编同一份）
#include "dispout.h"          // 读 Disp->GpuDisplay（StartDevice 缓存的开关结果）
#include "core_hooks.h"       // RKG_CORE_HOOKS：光圈段就绪位与页表目录（VopReady、VopTableDirPa）、描述分配的刷新率与旋转
#include "histbuf.h"          // 历史缓冲的分配判定（RkgHistAllocVerdict，纯函数、有主机单测）

// =====================================================================================================================
// 0. 对象与常量（RKG_ALLOC 布局本文件私有；其他文件只经 wddmif.h 的分配查询与驻留簿记访问）
// =====================================================================================================================

#define RKG_ALLOC_MAGIC        0x41474B52u     // 'R','K','G','A'
#define RKG_ALLOC_OPEN_MAGIC   0x4F474B52u     // 'R','K','G','O'
#define RKG_ALLOC_PAGE         0x1000ull       // 4 KiB：Size 取整与缺省对齐
#define RKG_ALLOC_SEGMENT      RKG_SEG_APERTURE  // 光圈段 Id 1 = 系统内存（rk_seg.h 的段号，全驱动一份）
// 读/写段集合 = 0x1：位号 = 段 Id − 1 = 驱动第 i 个段描述符——dxgmms2 26100 的
// VIDMM_GLOBAL::VerifySegmentSet 先用掩码 (1 << count) − 1 核对、再按位号取适配器段表的第 i 项；ROS RosKmdAdapter.cpp
// `SupportedReadSegmentSet = 1 << (ROSD_SEGMENT_VIDEO_MEMORY - 1)`、COS GPUVA `1 << (IMPLICIT_SYSTEM_MEMORY_SEGMENT_ID - 1)`。
// 按"位号 = 段 Id"推出的 0x2（DXGK_SEGMENT_SET_SYSTEMMEMORY 0x80000000 ↔ Id 31）在 NbSegment = 1 时不是
// 有效掩码的子集：Open 过了之后 CreateVidMmAllocations 返回 INVALID_PARAMETER（开发板实测 18/18 次，驱动侧无日志）。
// Eviction 集合填 0（ROS/COS 都是 0 "don't use aperture for eviction"：本段自身就是系统内存光圈段，没有搬运通道可言）。
#define RKG_ALLOC_SEGMENT_SET  (1u << (RKG_ALLOC_SEGMENT - 1u))
#define RKG_ALLOC_EVICT_SET    0u
// 光圈段（段号 1）是驱动向系统报的唯一段：测试分配、主表面与可显示候选都放这一段，
// 段集合恒为 0x1。位号 = 段号 - 1。
#define RKG_ALLOC_LOG_FIRST    16              // 建/毁/开/关/驻留前 N 次 'I'，之后 'D'
// DescribeAllocation 应答的日志序号。这个 DDI 每帧都可能被调（提交里每个资源问一次）：非主表面前 RKG_ALLOC_DESC_LOG_FIRST
// 次逐条 'I'，之后每 RKG_ALLOC_DESC_LOG_EVERY 次一条 'I'，其余静默；主表面不分档，每条都记（见 RkgAllocDescribeAllocation）。
#define RKG_ALLOC_DESC_LOG_FIRST  8
#define RKG_ALLOC_DESC_LOG_EVERY  4096
static volatile LONG RkgAllocDescSeq;
// 销毁时没能记到任何进程的序号（归属进程没记到或已退出）；限频同上
static volatile LONG RkgAllocAcctSkipSeq;
// 主表面因 3.0 规则改为不报 CpuVisible 的次数（只第一次写原因；3.0 以下的编译级别恒 0）
static volatile LONG RkgAllocCpuVisDropSeq;
// 可显示候选的换算格式不能扫描、降回普通共享段（RkgDispCalcAllocSegPlan 的 Demoted）的次数；只第一次写原因。
// 修正档 0x21 与对照档 0x20 的段选择在各编译级别都走同一纯函数，降回同样不分级别
static volatile LONG RkgAllocDemoteSeq;
// 光圈的页表没建、本应置 AccessedPhysically 的分配（主表面、格式可扫描的可显示候选）改为不置的次数；只第一次写全行
static volatile LONG RkgAllocNoApTableSeq;
// UMD 要了可缓存的 CPU 映射（F_CPU_CACHED）而分配的组合报不了 Cached 的次数；只第一次写原因
static volatile LONG RkgAllocCachedDropSeq;
// 历史缓冲的组合不合格（私有标志与新位同时带了不许同置的位，或建成资源分配）：按判定给的原因（RKG_HIST_ALLOC_E_*）
// 各一个计数，每个原因第一次出现时写全一行，之后同一原因只计数。
static volatile LONG RkgAllocHistRejectSeq[RKG_HIST_ALLOC_E_SHARED + 1u];
// 带标准分配魔数而与本驱动会写出的数据不相同的私有数据：拒绝次数与上一次写全行的原因（原因换了才再写全行）
static volatile LONG  RkgAllocStdForgedSeq;
static PVOID volatile RkgAllocStdForgedWhy;
static ULONG RkgStdBytesPerPixel(_In_ D3DDDIFORMAT Format);   // 定义在标准分配查询一节，建分配核对私有数据时也用

C_ASSERT(RKG_ALLOC_SEGMENT_SET == 0x1u);
// 初始优先级的两个数就是 WDK 的枚举值（改一个就编不过）
C_ASSERT(RKG_ALLOC_PRIORITY_NORMAL == D3DDDI_ALLOCATIONPRIORITY_NORMAL && RKG_ALLOC_PRIORITY_HIGH == D3DDDI_ALLOCATIONPRIORITY_HIGH);

// surfdesc.h 的 D3DDDIFORMAT 数值对 WDK 枚举（改一个就编不过）
C_ASSERT(RKG_D3DFMT_A8R8G8B8 == D3DDDIFMT_A8R8G8B8 && RKG_D3DFMT_X8R8G8B8 == D3DDDIFMT_X8R8G8B8 && RKG_D3DFMT_R5G6B5 == D3DDDIFMT_R5G6B5 &&
         RKG_D3DFMT_A1R5G5B5 == D3DDDIFMT_A1R5G5B5 && RKG_D3DFMT_A8 == D3DDDIFMT_A8 && RKG_D3DFMT_A2B10G10R10 == D3DDDIFMT_A2B10G10R10 &&
         RKG_D3DFMT_A8B8G8R8 == D3DDDIFMT_A8B8G8R8 && RKG_D3DFMT_A16B16G16R16 == D3DDDIFMT_A16B16G16R16 && RKG_D3DFMT_L8 == D3DDDIFMT_L8 &&
         RKG_D3DFMT_A16B16G16R16F == D3DDDIFMT_A16B16G16R16F && RKG_D3DFMT_A32B32G32R32F == D3DDDIFMT_A32B32G32R32F);
C_ASSERT(RKG_D3DFMT_NV12 == MAKEFOURCC('N', 'V', '1', '2'));   // D3DDDIFORMAT 枚举没有 NV12 一项，取四字符码（同 D3DDDIFMT_YUY2 的写法）
C_ASSERT(RKG_D3DFMT_P010 == MAKEFOURCC('P', '0', '1', '0'));   // P010 同上
C_ASSERT(RKG_D3DFMT_YUY2 == D3DDDIFMT_YUY2);                   // YUY2 枚举里有这一项
// 可显示候选能扫描的 YUV 格式（dispout_calc.h 的 RKG_DISP_SEG_FMT_*）就是 surfdesc.h 描述出的两个四字符码
C_ASSERT(RKG_DISP_SEG_FMT_NV12 == RKG_D3DFMT_NV12 && RKG_DISP_SEG_FMT_YUY2 == RKG_D3DFMT_YUY2);

// 标准分配（CDD 的主表面 / 影子 / 暂存 / GDI 表面）的私有数据——GetStandardAllocationDriverData 写、dxgkrnl 原样
// 转给 CreateAllocation，打开这块分配时又作为分配私有数据交给用户态驱动。前 48 B = RKG_ALLOC_PRIV2（RkgAllocParsePriv 原样接受：Size = Pitch × Height、
// Alignment 0 = 4 KiB）；后面是表面描述，CreateAllocation 记进 RKG_ALLOC，DescribeAllocation 返回给 dxgkrnl。表面线性；行距与大小的
// 规则在 stdalloc.h 的 RkgStdPlan。私有数据的布局 RKG_STD_ALLOC_PRIV 与魔数 RKG_STD_PRIV_MAGIC 在 stdalloc.h：D3D12 用户态驱动
// 打开跨适配器堆时读同一份

// stdalloc.h 的类型、子类型与跨适配器对齐常量就是 WDK 的取值（改一个就编不过）
C_ASSERT(RKG_STD_TYPE_SHAREDPRIMARY == D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE &&
         RKG_STD_TYPE_SHADOW == D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE &&
         RKG_STD_TYPE_STAGING == D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE &&
         RKG_STD_TYPE_GDI == D3DKMDT_STANDARDALLOCATION_GDISURFACE);
C_ASSERT(RKG_STD_GDI_EXISTINGSYSMEM == D3DKMDT_GDISURFACE_EXISTINGSYSMEM &&
         RKG_STD_GDI_XA == D3DKMDT_GDISURFACE_TEXTURE_CROSSADAPTER &&
         RKG_STD_GDI_XA_CPUVISIBLE == D3DKMDT_GDISURFACE_TEXTURE_CPUVISIBLE_CROSSADAPTER);
C_ASSERT(RKG_STD_XA_PITCH_ALIGN == D3DKMT_CROSS_ADAPTER_RESOURCE_PITCH_ALIGNMENT &&
         RKG_STD_XA_HEIGHT_ALIGN == D3DKMT_CROSS_ADAPTER_RESOURCE_HEIGHT_ALIGNMENT);
C_ASSERT(RKG_STD_XA_HEAP_PAGE == RKG_ALLOC_PAGE);
C_ASSERT(FIELD_OFFSET(RKG_STD_ALLOC_PRIV, StdMagic) == sizeof(RKG_ALLOC_PRIV2) && sizeof(RKG_STD_ALLOC_PRIV) == 88);

// 驱动侧分配（Ref、Size、CreateFlags（= BoFlags）、ExclusiveVmSeq；无 Mdl 与配额；
// DxgkAllocation / KernelVa 两个字段不建）
typedef struct _RKG_ALLOC {
  ULONG           Magic;          // RKG_ALLOC_MAGIC（hAllocation 反查时核对；释放前清 0）
  volatile LONG   Ref;            // 创建引用 1 + 每个 RKG_ALLOC_OPEN 1；归零释放
  PGPU_DEVICE     Dev;            // 所属适配器（RkgAllocQuery 核对）
  ULONG64         Size;           // 返回给 dxgkrnl 的 DXGK_ALLOCATIONINFO.Size（4 KiB 取整后）
  ULONG64         ExclusiveVmSeq; // RKG_ALLOC_PRIV.ExclusiveVmSeq（F_EXCLUSIVE 时有效；分页引擎核对，不符只记 'E' 按原样写）
  ULONG64         Label;          // RKG_ALLOC_PRIV.Label：UMD 侧标签指针值，只进日志、一律不解引用
  ULONG           BoFlags;        // RKG_ALLOC_PRIV.BoFlags（= CreateFlags；只读诊断）
  ULONG           Alignment;      // 返回给 dxgkrnl 的 DXGK_ALLOCATIONINFO.Alignment
  USHORT          PrivFlags;      // RKG_ALLOC_PRIV.Flags（RKG_ALLOC_PRIV_F_*）
  ULONG           PreferredSeg;   // 报给 VidMm 的段号（PreferredSegment.SegmentId0；主表面为段 2）
  ULONG           SegSet;         // 报给 VidMm 的读/写段集合位图（可显示分配为 0x3，其余 0x1、主表面 0x2）
  ULONG           ResSeg;         // NOTIFY_RESIDENCY 最近一次驻留的段号（0 = 还没驻留过；RKG_SEG_*）
  ULONG64         ResAddr;        // 同一次的段内地址（DXGK_PHYSICAL_ADDRESS.SegmentOffset）
  volatile LONG   Resident;       // NOTIFY_RESIDENCY 最近一次的 Resident
  volatile LONG   Destroyed;      // DestroyAllocation 已放创建引用（防同一句柄重复 Destroy 把别人的引用放掉）
  LONG            Seq;            // 第几个建成的分配（= Diag.AllocCreated 计数后的值；日志对照用）
  ULONG           StdType;        // 标准分配类型（0 = 普通 UMD 分配）；下面 5 项在 StdType 非 0 或 Surf 非 0 时有效（DescribeAllocation 用）
  ULONG           Width;
  ULONG           Height;
  ULONG           Format;         // D3DDDIFORMAT 数值
  ULONG           Pitch;
  D3DDDI_RATIONAL RefreshRate;    // 只有标准分配类型 1 填；共享表面在 DescribeAllocation 里按提交模式换算
  ULONG           Surf;           // 非 0 = UMD 建的共享表面，描述来自资源级私有数据 RKG_SURF_PRIV（RkgAllocNoteSurf）；值 = 其
                                  // Format（DXGI_FORMAT 原值，只进日志；认得的格式恒非 0）；与 StdType 互斥
  ULONG           Layout;         // 共享表面的布局：0 = 线性、1 = AFBC（RKG_SURF_DESC.Layout，RkgAllocNoteSurf 记）
  ULONG64         ChromaOffset;   // 两平面共享表面（NV12、P010）的色度平面起点（RKG_SURF_DESC.ChromaOffset）；单平面为 0
  ULONG           SurfStereo;     // 1 = RKG_SURF_PRIV 带立体位且核对合格；只在建分配时写
  ULONG64         SurfRightOffset;// 立体分配右视图在分配内的起点（字节，4 KiB 对齐）；非立体为 0
  // 建分配时记下的归属进程与它的 VM 引用。开发板实测销毁分配时按当前 PID 找不到发起进程（proc_destroyed 恒 0），
  // 所以销毁计到 Owner 头上，不再按当前 PID 找。OwnerVm 的这个引用保证 Owner 对象在本分配释放前不被
  // RkgProcessRelease 释放：DestroyProcess 只把 Magic 置为 RKG_PROCESS_MAGIC_DEAD，所以销毁时读 Magic 判定是否已退出
  // 不会访问已释放的内存。CreateAllocation 查不到进程时两者都为 NULL，销毁不计。
  PRKG_PROCESS    Owner;
  RKG_VM         *OwnerVm;
  // 共享后备存储（DXGK_FEATURE_SHARE_BACKING_STORE_WITH_KMD）：私有数据带 RKG_ALLOC_PRIV_F_SHARE_KMD 且判定通过时
  // KmdShared = 1；系统随即经 SetAllocationBackingStore 交来后备存储的系统空间视图，地址记在 KmdBacking（以最近一次
  // 为准）。两者只在建分配、SetAllocationBackingStore 与销毁三处读写；销毁时 RkgBstorOnDestroy 摘链并清地址（bstor.c）。
  ULONG           KmdShared;      // 1 = 带新位建成；0 = 普通分配
  PVOID           KmdBacking;     // 后备存储的系统空间视图（NULL = 系统还没交来）；只在 PASSIVE 访问
} RKG_ALLOC;

// OpenAllocation 建的设备侧对象（DXGK_OPENALLOCATIONINFO.hDeviceSpecificAllocation；CloseAllocation 的 pOpenHandleList 回来）
typedef struct _RKG_ALLOC_OPEN {
  ULONG           Magic;          // RKG_ALLOC_OPEN_MAGIC
  RKG_ALLOC      *Alloc;          // 持一个引用
  PRKG_DEVICE     Device;         // 打开它的设备（日志）
  D3DKMT_HANDLE   hDxgAllocation; // DXGK_OPENALLOCATIONINFO.hAllocation（dxg 给的每设备句柄，日志）
} RKG_ALLOC_OPEN;

// =====================================================================================================================
// 1. 句柄识别与引用
// =====================================================================================================================

// 只认"像本驱动池指针"的值——NULL、用户地址（< MmSystemRangeStart）、未 8 对齐一律不解引用（UPDATE_PAGE_TABLE 等的
// hAllocation 形态未经实测）；其余读 magic、核对所属适配器（Dev 为 NULL 时不核）。读 magic 的可能是非本驱动、
// 在分页池里的内核指针，这层检查不能省。翻页 DDI 的 hAllocation 是本适配器 CreateAllocation 回的句柄，RKG_ALLOC 与
// RKG_PROCESS 都在非分页池，可在 DISPATCH/DIRQL 只读（RkgAllocQueryFlip）；其它入口仍只在 PASSIVE 用。
static RKG_ALLOC *
RkgAllocFromHandle (_In_opt_ PGPU_DEVICE Dev, _In_opt_ HANDLE h)
{
  RKG_ALLOC *A = (RKG_ALLOC *)h;

  if (A == NULL || (ULONG_PTR)A < (ULONG_PTR)MM_SYSTEM_RANGE_START || ((ULONG_PTR)A & 7u) != 0) {
    return NULL;
  }
  if (A->Magic != RKG_ALLOC_MAGIC || (Dev != NULL && A->Dev != Dev)) {
    return NULL;
  }
  return A;
}

// hDeviceSpecificAllocation → RKG_ALLOC_OPEN（同上规则）
static RKG_ALLOC_OPEN *
RkgAllocOpenFromHandle (_In_opt_ HANDLE h)
{
  RKG_ALLOC_OPEN *O = (RKG_ALLOC_OPEN *)h;

  if (O == NULL || (ULONG_PTR)O < (ULONG_PTR)MM_SYSTEM_RANGE_START || ((ULONG_PTR)O & 7u) != 0) {
    return NULL;
  }
  return (O->Magic == RKG_ALLOC_OPEN_MAGIC) ? O : NULL;
}

// 打开句柄 → 分配的表面描述（只读快照）。Present 用它核对源/目的两块的宽高、格式、行距与段号；
// 不建引用、不解引用分配之外的任何对象。hOpen 不是本驱动的 RKG_ALLOC_OPEN、分配已 Destroy、或不属于 Dev 时回
// STATUS_INVALID_HANDLE（调用者按参数不合格处理）。
NTSTATUS
RkgAllocQueryOpen (_In_opt_ HANDLE hOpen, _In_opt_ PGPU_DEVICE Dev, _Out_ RKG_DISP_BLT_ALLOC *Info)
{
  RKG_ALLOC_OPEN *O;
  RKG_ALLOC      *A;

  if (Info == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(Info, sizeof(*Info));
  O = RkgAllocOpenFromHandle(hOpen);
  if (O == NULL || O->Alloc == NULL) {
    return STATUS_INVALID_HANDLE;
  }
  A = O->Alloc;
  if (A->Magic != RKG_ALLOC_MAGIC || A->Destroyed != 0 || (Dev != NULL && A->Dev != Dev)) {
    return STATUS_INVALID_HANDLE;
  }
  Info->Width = A->Width;
  Info->Height = A->Height;
  Info->Format = A->Format;
  Info->Pitch = A->Pitch;
  Info->Layout = A->Layout;
  Info->StdType = A->StdType;
  Info->Surf = A->Surf;
  Info->PreferredSeg = A->PreferredSeg;
  Info->SegSet = A->SegSet;
  Info->Size = A->Size;
  // 驻留位先以获取语义读，再读段号与段内地址：RkgAllocNoteResidency 先写这两项、最后发布驻留位，看到 1 时它们是
  // 同一次驻留的值。
  Info->Resident = ReadAcquire(&A->Resident);
  Info->ResSeg = A->ResSeg;
  Info->ResAddr = A->ResAddr;
  Info->Destroyed = A->Destroyed;
  Info->Stereo = A->SurfStereo;
  Info->RightOffset = A->SurfRightOffset;
  return STATUS_SUCCESS;
}

// 翻页 DDI 的 hAllocation → 分配记录快照，供 DIRQL 上的直接翻转核对用。只读创建后不再改的字段：
// 不拿锁、不分配、不写日志、不清引用；调用者不持任何引用，分配被 VidMm 钉住期间由它保活（读不到的字段按 0 记）。
// 句柄为空、不像内核池指针、不是本驱动的 RKG_ALLOC 或不属于 Dev 时返回 STATUS_INVALID_HANDLE；已销毁时回
// STATUS_DELETE_PENDING。两种都让调用点按原路径写硬件（读不到记录不能冻结桌面）。
NTSTATUS
RkgAllocQueryFlip (_In_opt_ HANDLE hAllocation, _In_opt_ PGPU_DEVICE Dev, _Out_ RKG_DISP_FLIP_ALLOC *Out)
{
  RKG_ALLOC *A;
  PRKG_PROCESS Owner;

  if (Out == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  A = RkgAllocFromHandle(Dev, hAllocation);
  if (A == NULL) {
    return STATUS_INVALID_HANDLE;
  }
  if (A->Destroyed != 0) {
    return STATUS_DELETE_PENDING;
  }
  Out->Magic = A->Magic;
  Out->PrivFlags = A->PrivFlags;
  Out->StdType = A->StdType;
  Out->Surf = A->Surf;
  Out->Width = A->Width;
  Out->Height = A->Height;
  Out->Format = A->Format;
  Out->Pitch = A->Pitch;
  Out->PreferredSeg = A->PreferredSeg;
  Out->SegSet = A->SegSet;
  Out->ResSeg = A->ResSeg;
  Out->Layout = A->Layout;
  Out->ChromaOffset = A->ChromaOffset;
  Out->Stereo = A->SurfStereo;
  Out->RightOffset = A->SurfRightOffset;
  Out->Size = A->Size;
  // 归属进程由建分配时持的 VM 引用保活到本分配释放；已退出的进程 Magic 不再是 RKG_PROCESS_MAGIC，PID 记 0。
  Owner = A->Owner;
  if (Owner != NULL && Owner->Magic == RKG_PROCESS_MAGIC) {
    Out->OwnerPid = (uint64_t)(ULONG_PTR)Owner->Pid;
  }
  return STATUS_SUCCESS;
}


// 按 PID 认不出调用方的次数（只写第一次原因行，之后只计数）
static volatile LONG RkgAllocPidAmbiguous;

// Create 没有 hDevice（DXGKARG_CREATEALLOCATION 不带设备或进程句柄 [SDK: shared/d3dkmddi.h 的 DXGKARG_CREATEALLOCATION]），按当前 PID 找
// 同进程设备；Open/Close 直接取本次 hDevice。设备存在期间其进程对象有效。
// 虚拟机的工作者进程与全部来宾进程在宿主上的 EPROCESS 都是 vmmem，PID 相同
// [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-paravirtualization.md:119-125]：同一 PID 下有属于
// 不同进程对象的设备时认不出是哪一个，不猜，返回 NULL（这次建分配不记归属进程，与"没记到"同口径），原因行写适配器、
// PID 与两个进程对象。宿主进程的多个设备属于同一个进程对象，结果不变。判定是 vmpolicy.h 的 RkgPvPidPickStep。
// Destroy 不用本函数：开发板实测按当前 PID 找不到发起进程，销毁按 RKG_ALLOC.Owner 记。
static PRKG_PROCESS
RkgAllocCallerProcess (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_DEVICE Device)
{
  PLIST_ENTRY   E;
  KIRQL         Irql;
  HANDLE        Pid;
  uint64_t      Pick = 0;
  uint64_t      Other = 0;

  if (Device != NULL) {
    return RkgProcessFromHandle(Device->hKmdProcess);
  }
  Pid = PsGetCurrentProcessId();
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  for (E = Dev->DevList.Flink; E != &Dev->DevList; E = E->Flink) {
    PRKG_DEVICE D = CONTAINING_RECORD(E, RKG_DEVICE, Link);

    if (D->Pid == Pid && RkgPvPidPickStep(&Pick, (uint64_t)(ULONG_PTR)D->hKmdProcess) != 0u) {
      Other = (uint64_t)(ULONG_PTR)D->hKmdProcess;
      break;
    }
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  if (Other != 0) {
    if (InterlockedIncrement(&RkgAllocPidAmbiguous) == 1) {
      GpuLog('W', "alloc: create allocation on adapter %p: pid %p has devices of two process objects (%p, %p), so the caller "
             "process cannot be told by pid (virtual machine processes share the vmmem pid); the allocation owner is not "
             "recorded; later ambiguous calls are only counted", Dev, Pid, (PVOID)(ULONG_PTR)Pick, (PVOID)(ULONG_PTR)Other);
    }
    return NULL;
  }
  return (Pick != 0) ? RkgProcessFromHandle((HANDLE)(ULONG_PTR)Pick) : NULL;
}

typedef enum _RKG_ALLOC_COUNT_OP {
  RKG_ALLOC_COUNT_CREATED = 0,
  RKG_ALLOC_COUNT_DESTROYED,
  RKG_ALLOC_COUNT_OPENED,
  RKG_ALLOC_COUNT_CLOSED
} RKG_ALLOC_COUNT_OP;

// 两套取值同序，RkgAllocAcctProcess 直接把 Op 按共享头的分配计数操作码传
C_ASSERT(RKG_ALLOC_COUNT_CREATED == RKGPU_ALLOC_ACCT_CREATED && RKG_ALLOC_COUNT_DESTROYED == RKGPU_ALLOC_ACCT_DESTROYED &&
         RKG_ALLOC_COUNT_OPENED == RKGPU_ALLOC_ACCT_OPENED && RKG_ALLOC_COUNT_CLOSED == RKGPU_ALLOC_ACCT_CLOSED);

// 本次分配 DDI 的计数记到哪个进程（规则见共享头的 RkgpuAllocAcctCharges，主机测试 KMD-DIAG-DESC 组走同一份）。
//   建 / 开 / 关记本次调用定位到的进程 Caller；销毁记 A->Owner（建分配时记下的归属），Owner 没记到或已
//   DestroyProcess（Magic 不再是 RKG_PROCESS_MAGIC）时返回 NULL，不计。Owner 对象由 A->OwnerVm 的引用保活，
//   所以这里读它的 Magic 安全（见 RKG_ALLOC 的 Owner/OwnerVm 注释）。
static PRKG_PROCESS
RkgAllocAcctProcess (_In_ RKG_ALLOC_COUNT_OP Op, _In_opt_ PRKG_PROCESS Owner, _In_opt_ PRKG_PROCESS Caller)
{
  BOOLEAN OwnerLive = (BOOLEAN)(Owner != NULL && Owner->Magic == RKG_PROCESS_MAGIC);

  if (RkgpuAllocAcctCharges((uint32_t)Op, (Owner != NULL) ? 1u : 0u, OwnerLive ? 1u : 0u, (Caller != NULL) ? 1u : 0u) == 0u) {
    return NULL;
  }
  return (Op == RKG_ALLOC_COUNT_DESTROYED) ? Owner : Caller;
}

static LONG
RkgAllocCount (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_PROCESS Process, _In_ RKG_ALLOC_COUNT_OP Op)
{
  switch (Op) {
  case RKG_ALLOC_COUNT_CREATED:
    if (Process != NULL) {
      InterlockedIncrement(&Process->AllocCreated);
    }
    return InterlockedIncrement(&Dev->Diag.AllocCreated);
  case RKG_ALLOC_COUNT_DESTROYED:
    if (Process != NULL) {
      InterlockedIncrement(&Process->AllocDestroyed);
    }
    return InterlockedIncrement(&Dev->Diag.AllocDestroyed);
  case RKG_ALLOC_COUNT_OPENED:
    if (Process != NULL) {
      InterlockedIncrement(&Process->AllocOpened);
    }
    return InterlockedIncrement(&Dev->Diag.AllocOpened);
  case RKG_ALLOC_COUNT_CLOSED:
    if (Process != NULL) {
      InterlockedIncrement(&Process->AllocClosed);
    }
    return InterlockedIncrement(&Dev->Diag.AllocClosed);
  default:
    return 0;
  }
}

// 放一个引用；归零则清 magic、释放、计 Diag.AllocFreed。Why = 日志用的调用点。PASSIVE（还要放归属进程的
// VM 引用，RkgVmPut 是 PASSIVE；归零时可能同时释放进程对象与叶表）。
static VOID
RkgAllocPut (_In_ RKG_ALLOC *A, _In_z_ PCSTR Why)
{
  PGPU_DEVICE Dev = A->Dev;
  RKG_VM     *OwnerVm = A->OwnerVm;
  LONG        Left = InterlockedDecrement(&A->Ref);
  LONG        N;

  if (Left > 0) {
    return;
  }
  if (Left < 0) {
    GpuLog('E', "alloc %p (#%ld): reference count went negative (%ld) in %s; not freed", A, A->Seq, Left, Why);
    return;
  }
  N = InterlockedIncrement(&Dev->Diag.AllocFreed);
  GpuLog(N <= RKG_ALLOC_LOG_FIRST ? 'I' : 'D', "alloc %p (#%ld): freed in %s (size %llx, resident %ld; freed %ld of %ld created)",
         A, A->Seq, Why, A->Size, A->Resident, N, Dev->Diag.AllocCreated);
  A->Magic = 0;
  A->OwnerVm = NULL;
  ExFreePoolWithTag(A, RKG_POOL_TAG);
  if (OwnerVm != NULL) {
    RkgVmPut(OwnerVm);                             // 放归属进程的 VM 引用（可能是最后一个，进程对象在此释放）
  }
}

// ---- 共享后备存储的包装（声明在 bstor.h；bstor.c 只经这三条访问 RKG_ALLOC 的私有布局） ------------------------------
// 取一个引用：认句柄（同上规则）、是带 RKG_ALLOC_PRIV_F_SHARE_KMD 建的分配且还没 Destroy；否则回
// STATUS_INVALID_HANDLE、*Out 返回 NULL。核新位的原因：链节点里的句柄是一个指针，万一节点过期而同一地址已经是另一块
// 普通分配，不能把过期的后备存储地址当成它的交出去。
// 不写日志、不分配、不取锁，bstor.c 在持 Dev->Bstor.Lock（APC 级）时调用也只读非分页池。
NTSTATUS
RkgAllocRefByHandle (_In_opt_ PGPU_DEVICE Dev, _In_ HANDLE hAlloc, _Out_ PVOID *Out)
{
  RKG_ALLOC *A;

  if (Out == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  *Out = NULL;
  A = RkgAllocFromHandle(Dev, hAlloc);
  if (A == NULL || A->KmdShared == 0 || A->Destroyed != 0) {
    return STATUS_INVALID_HANDLE;
  }
  (VOID)InterlockedIncrement(&A->Ref);
  *Out = A;
  return STATUS_SUCCESS;
}

// 放一个引用（转调 RkgAllocPut，语义与释放逻辑都不变）。PASSIVE。
VOID
RkgAllocUnref (_In_opt_ PVOID Alloc, _In_z_ PCSTR Why)
{
  if (Alloc != NULL) {
    RkgAllocPut((RKG_ALLOC *)Alloc, Why);
  }
}

// 校验是带 RKG_ALLOC_PRIV_F_SHARE_KMD 建的分配；把 Addr 写进 A->KmdBacking（NULL = 清），并把原值、归属进程、
// Label、尺寸返回给 bstor.c。不是本驱动分配或不带新位时不动任何字段，返回 STATUS_INVALID_HANDLE。已 Destroy 的分配不许
// 再记新地址（DDI 晚到的一条要拒），但允许清成 NULL：销毁时 alloc.c 先清地址、后放创建引用，此时 Destroyed 已是 1。
NTSTATUS
RkgAllocBstorBackingSet (_In_opt_ PGPU_DEVICE Dev, _In_ HANDLE hAlloc, _In_opt_ PVOID Addr,
                         _Out_opt_ RKG_BSTOR_ALLOC_INFO *Info)
{
  RKG_ALLOC *A = RkgAllocFromHandle(Dev, hAlloc);

  if (Info != NULL) {
    RtlZeroMemory(Info, sizeof(*Info));
  }
  if (A == NULL || A->KmdShared == 0 || (A->Destroyed != 0 && Addr != NULL)) {
    return STATUS_INVALID_HANDLE;
  }
  if (Info != NULL) {
    Info->Owner = A->Owner;
    Info->Label = A->Label;
    Info->Size = A->Size;
    Info->Addr = A->KmdBacking;
  }
  A->KmdBacking = Addr;
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 2. 私有数据（共享头的 RKG_ALLOC_PRIV 与 RKG_ALLOC_PRIV2）
// =====================================================================================================================

// 校验一个 DXGK_ALLOCATIONINFO 的私有数据并取出请求尺寸/对齐。规则（不合格 → STATUS_INVALID_PARAMETER，调用者记 'W'）：
//   指针非空、PrivateDriverDataSize >= sizeof(RKG_ALLOC_PRIV)、Magic = 'AKGR'；Version 1 没有尺寸字段 → 拒（RKG_ALLOC_PRIV2 的注释）；
//   Version 2：PrivateDriverDataSize >= sizeof(RKG_ALLOC_PRIV2)、Size > 0、Size 取整后不溢出、Alignment = 0 或 2 的幂且 >= 4 KiB、
//   Reserved = 0。Why 出参 = 拒绝原因（日志）。
static NTSTATUS
RkgAllocParsePriv (_In_ const DXGK_ALLOCATIONINFO *Info, _Out_ RKG_ALLOC_PRIV2 *Out, _Out_ PCSTR *Why)
{
  const RKG_ALLOC_PRIV  *P = (const RKG_ALLOC_PRIV *)Info->pPrivateDriverData;
  const RKG_ALLOC_PRIV2 *P2 = (const RKG_ALLOC_PRIV2 *)Info->pPrivateDriverData;

  RtlZeroMemory(Out, sizeof(*Out));
  *Why = NULL;
  if (P == NULL || Info->PrivateDriverDataSize < sizeof(RKG_ALLOC_PRIV)) {
    *Why = "no RKG_ALLOC_PRIV private data";
    return STATUS_INVALID_PARAMETER;
  }
  if (P->Magic != RKG_ALLOC_PRIV_MAGIC) {
    *Why = "bad magic";
    return STATUS_INVALID_PARAMETER;
  }
  if (P->Version == RKG_ALLOC_PRIV_VERSION) {
    *Why = "version 1 carries no size (use RKG_ALLOC_PRIV2, shared header section 13)";
    return STATUS_INVALID_PARAMETER;
  }
  if (P->Version != RKG_ALLOC_PRIV_VERSION_2 || Info->PrivateDriverDataSize < sizeof(RKG_ALLOC_PRIV2)) {
    *Why = "unknown version or short version-2 data";
    return STATUS_INVALID_PARAMETER;
  }
  RtlCopyMemory(Out, P2, sizeof(*Out));              // 先拷再校验（私有数据是 dxgkrnl 的内核副本【推断】，拷一份免得反复读）
  if (Out->Size == 0 || Out->Size > ~(ULONG64)0 - (RKG_ALLOC_PAGE - 1)) {
    *Why = "size 0 or too large";
    return STATUS_INVALID_PARAMETER;
  }
  if (Out->Alignment != 0 && (Out->Alignment < RKG_ALLOC_PAGE || (Out->Alignment & (Out->Alignment - 1)) != 0)) {
    *Why = "alignment not 0 or a power of two >= 4 KiB";
    return STATUS_INVALID_PARAMETER;
  }
  if (Out->Reserved != 0) {
    *Why = "reserved field not 0";
    return STATUS_INVALID_PARAMETER;
  }
  return STATUS_SUCCESS;
}

// UMD 建的共享表面——把资源级私有数据 RKG_SURF_PRIV（DXGKARG_CREATEALLOCATION.pPrivateDriverData，共享头的 RKG_SURF_PRIV）当不可信输入
// 核，合格就把表面描述与布局记进 A，DescribeAllocation 才有东西可回（Width / Height / Format 只有 UMD 知道，dxgkrnl 校验 Present 的源分配要问）。
// 只在非标准分配、恰好 1 个分配时看（UMD 的 CreateSharedResource 一资源一分配）：Flags.Resource 时看资源级私有数据；
// 设备分配只在私有数据以 RKG_SURF_PRIV 魔数开头时看（D3D12 的 Blt 呈现中转资源）。A->Size 必须已填。
// Modifier = 0 的线性路径：不合格或没有私有数据只记限频日志、照样建（这类分配仍然建成，拒了会弄坏现有路径），不描述；
// 前 RKG_ALLOC_LOG_FIRST 次逐条，之后每 256 次一条；没有 RKG_SURF_PRIV 记 'I'，有但不合格记 'W'。
// Modifier 不为 0（AFBC）而核对不合格：返回 STATUS_INVALID_PARAMETER 让 CreateAllocation 拒建，日志写出对象、字段与取值，
// 每种原因第一次写全（原因串变化时再写全一行），之后只计数并每 64 次重报一行。理由：AFBC 是
// UMD 显式声明的新布局，尺寸核错会让扫描越过分配。
static NTSTATUS
RkgAllocNoteSurf (_In_ const DXGKARG_CREATEALLOCATION *Args, _Inout_ RKG_ALLOC *A)
{
  static volatile LONG Count;
  static volatile LONG RejectSeq;
  static PVOID volatile RejectWhy;
  RKG_SURF_PRIV        P;
  RKG_SURF_DESC        D;
  PCSTR                Why;
  BOOLEAN              Bad = FALSE;
  LONG                 N;

  if (Args->NumAllocations != 1) {
    return STATUS_SUCCESS;
  }
  // 设备分配（Flags 全 0，不属于任何资源 [SDK: shared/d3dkmddi.h 的 DXGK_CREATEALLOCATIONFLAGS]）：只有私有数据以
  // RKG_SURF_PRIV 的魔数开头时才按表面描述核并记录，其余照旧不看、不写日志。D3D12 用户态驱动自己建的 Blt 呈现中转资源
  // 没有运行时资源，表面描述只能经设备分配的这一份私有数据交下；Blt 类呈现与 DescribeAllocation 都按它取宽高、行距与格式。
  if (!Args->Flags.Resource) {
    if (Args->pPrivateDriverData == NULL || Args->PrivateDriverDataSize < sizeof(P)) {
      return STATUS_SUCCESS;
    }
    RtlCopyMemory(&P, Args->pPrivateDriverData, sizeof(P));
    if (P.Magic != RKG_SURF_PRIV_MAGIC) {
      return STATUS_SUCCESS;
    }
  }
  if (Args->pPrivateDriverData == NULL || Args->PrivateDriverDataSize < sizeof(P)) {
    Why = "no RKG_SURF_PRIV in the resource private data";
  } else {
    RtlCopyMemory(&P, Args->pPrivateDriverData, sizeof(P));       // 先拷再校验（同 RkgAllocParsePriv）
    if (RkgSurfValidate(&P, A->Size, &D, &Why)) {
      A->Surf = P.Format;
      A->Width = D.Width;
      A->Height = D.Height;
      A->Format = D.Format;
      A->Pitch = D.Pitch;
      A->Layout = D.Layout;
      A->ChromaOffset = D.ChromaOffset;
      A->SurfStereo = ((P.Flags & RKG_SURF_PRIV_F_STEREO) != 0u) ? 1u : 0u;
      A->SurfRightOffset = (A->SurfStereo != 0u) ? P.RightOffset : 0u;
      return STATUS_SUCCESS;
    }
    Bad = TRUE;
    // 立体位是 UMD 对扫描布局的显式声明：核对不过不能视为普通线性分配放过去（否则右视图起点不明，
    // 翻页会按左视图单层扫）。非法立体数据与 AFBC 同一口径拒建；没有立体位的线性不合格仍照旧只记日志。
    if ((P.Flags & RKG_SURF_PRIV_F_STEREO) != 0u || P.Modifier != RKG_SURF_MOD_LINEAR) {
      LONG  R = InterlockedIncrement(&RejectSeq);
      PVOID Prev = InterlockedExchangePointer(&RejectWhy, (PVOID)(ULONG_PTR)Why);   // 上一次写全首行的原因串

      InterlockedIncrement(&A->Dev->Diag.AllocRejected);
      if (Prev != (PVOID)(ULONG_PTR)Why) {
        GpuLog('W', "alloc %p: shared surface rejected: %s (modifier %llx, dxgi fmt %u, %ux%u, pitch %u, size %llx); "
               "STATUS_INVALID_PARAMETER, later refusals are only counted",
               A, Why, P.Modifier, P.Format, P.Width, P.Height, P.Pitch, A->Size);
      } else if ((R % 64) == 0) {
        GpuLog('D', "alloc: shared surface rejected %ld times (last: %s)", R, Why);
      }
      return STATUS_INVALID_PARAMETER;
    }
  }
  N = InterlockedIncrement(&Count);
  if (N <= RKG_ALLOC_LOG_FIRST || (N % 256) == 0) {
    GpuLog(Bad ? 'W' : 'I', "alloc %p: shared surface not described (#%ld): %s (%s priv %u bytes, size %llx, pid %p)", A, N, Why,
           Args->Flags.Resource ? "resource" : "device", Args->PrivateDriverDataSize, A->Size, PsGetCurrentProcessId());
  }
  return STATUS_SUCCESS;
}

// 共享表面的换算格式与布局（选段要用：格式不能扫描时降回普通共享的段，surfdesc.h 的 D3DDDIFORMAT 数值）。
// 只认资源分配：Flags.Resource、恰好 1 个分配、资源级私有数据是合格的 RKG_SURF_PRIV 才有效。RkgAllocNoteSurf 另收
// 带 RKG_SURF_PRIV 魔数的设备分配（D3D12 的 Blt 呈现中转资源），那类分配不带可显示标志，不是可显示候选，不会走到
// 这里。其余（没有描述、不合格、多分配）返回 0、*Layout 返回 0，可显示候选按"不能扫描"降回。*DxgiFormat 出
// RKG_SURF_PRIV.Format 原值（降回日志用）。CreateAllocation 在选段前对可显示候选调用；DescribeAllocation 的描述
// 仍由 RkgAllocNoteSurf 填。
static uint32_t
RkgAllocSharedSurfFormat (_In_ const DXGKARG_CREATEALLOCATION *Args, _In_ uint64_t AllocSize,
                          _Out_ uint32_t *DxgiFormat, _Out_ uint32_t *Layout)
{
  RKG_SURF_PRIV P;
  RKG_SURF_DESC D;
  PCSTR         Why;

  *DxgiFormat = 0;
  *Layout = 0;
  if (!Args->Flags.Resource || Args->NumAllocations != 1 ||
      Args->pPrivateDriverData == NULL || Args->PrivateDriverDataSize < sizeof(P)) {
    return 0;
  }
  RtlCopyMemory(&P, Args->pPrivateDriverData, sizeof(P));   // 先拷再校验（同 RkgAllocNoteSurf）
  if (!RkgSurfValidate(&P, AllocSize, &D, &Why)) {
    return 0;
  }
  *DxgiFormat = P.Format;
  *Layout = D.Layout;
  return D.Format;
}

// =====================================================================================================================
// 2.1 虚拟机进程建分配的观测（模块文档 VRT-KPV）——RKG_ALLOC_PRIV 里两个进程相关的值各记第一次：Label（UMD 用户地址
//     指针值，GPU 内核驱动只进日志、一律不解引用）与 F_EXCLUSIVE（ExclusiveVmSeq，调用进程 GPU 地址空间 VM 的代号，
//     分页映入时再核对、不符只记 'E' 按原样写）。两个都不拒绝：拒了会拒掉来宾用户态驱动的正常建分配。判定在 vmpolicy.h 的
//     RkgPvAllocPrivNote（纯函数，主机单测 VRT-KPV-SUB 编同一份）。
// =====================================================================================================================

// "同一个原因只写第一次"：位图一位加一个计数，写法与 ddi.c 的 vm-process 两行、
// escape.c 的拒绝行相同。计数只进日志，不进 RKG_DIAG（布局与用户态共用）。
static volatile LONG RkgAllocPvLabelSeen;
static volatile LONG RkgAllocPvLabelTimes;
static volatile LONG RkgAllocPvExclSeen;
static volatile LONG RkgAllocPvExclTimes;

// 调用方是虚拟机进程时按分类记观测行。GUID 取虚拟机数据模块的入口 RkgProcessVmRecord（来宾对象经工作者进程
// 对象取记录）；调用方是工作者进程（记录在本对象上）时经 RkgProcessVmOwnRecord 读本对象的记录；都取不到写
// vm unknown。Process 是 RkgAllocCallerProcess 取的调用方进程对象，本 DDI（PASSIVE）期间有效。
static VOID
RkgAllocPvNote (_In_ const RKG_ALLOC *A, _In_opt_ PRKG_PROCESS Process, _In_ const RKG_ALLOC_PRIV2 *Priv)
{
  GUID     G;
  ULONG    Secure;
  BOOLEAN  HaveVm;
  uint32_t Vm;
  uint32_t Note;
  LONG     Nth;
  ULONG    Old;

  if (A == NULL || Priv == NULL || Process == NULL) {
    return;
  }
  Vm = (RkgPvProcessClass(Process->VmProcess, Process->VmWorkerProcess) != 0u) ? 1u : 0u;
  Note = RkgPvAllocPrivNote(Vm, (uint32_t)Priv->Base.Flags, (Priv->Base.Label != 0ull) ? 1u : 0u);
  if (Note == 0u) {
    return;
  }
  HaveVm = RkgProcessVmRecord(Process, &G, &Secure) || RkgProcessVmOwnRecord(Process, &G, &Secure);
  if ((Note & 1u) != 0u) {
    Nth = InterlockedIncrement(&RkgAllocPvLabelTimes);
    Old = (ULONG)InterlockedOr(&RkgAllocPvLabelSeen, 1L);
    if (RkgPvFirstLog((int32_t)Old, 0)) {
      if (HaveVm) {
        GpuLog('I', "alloc %p: virtual machine process private data carries the label pointer value %llx "
               "(RKG_ALLOC_PRIV.Label, never dereferenced; process %p, vm " RKG_GUID_FMT "); "
               "later VM allocations with a label are only counted #%ld",
               A, Priv->Base.Label, Process, RKG_GUID_ARGS(G), Nth);
      } else {
        GpuLog('I', "alloc %p: virtual machine process private data carries the label pointer value %llx "
               "(RKG_ALLOC_PRIV.Label, never dereferenced; process %p, vm unknown); "
               "later VM allocations with a label are only counted #%ld",
               A, Priv->Base.Label, Process, Nth);
      }
    }
  }
  if ((Note & 2u) != 0u) {
    Nth = InterlockedIncrement(&RkgAllocPvExclTimes);
    Old = (ULONG)InterlockedOr(&RkgAllocPvExclSeen, 1L);
    if (RkgPvFirstLog((int32_t)Old, 0)) {
      if (HaveVm) {
        GpuLog('I', "alloc %p: virtual machine process creates an exclusive allocation (F_EXCLUSIVE, ExclusiveVmSeq %llx; "
               "the paging path re-checks the VM seq and writes anyway on mismatch; process %p, "
               "vm " RKG_GUID_FMT "); later VM exclusive allocations are only counted #%ld",
               A, Priv->Base.ExclusiveVmSeq, Process, RKG_GUID_ARGS(G), Nth);
      } else {
        GpuLog('I', "alloc %p: virtual machine process creates an exclusive allocation (F_EXCLUSIVE, ExclusiveVmSeq %llx; "
               "the paging path re-checks the VM seq and writes anyway on mismatch; process %p, vm unknown); "
               "later VM exclusive allocations are only counted #%ld",
               A, Priv->Base.ExclusiveVmSeq, Process, Nth);
      }
    }
  }
}

// =====================================================================================================================
// 3. DDI 入口（挂表在 ddi.c：Init.DxgkDdi*Allocation = RkgLog*Allocation → 下面的本体）
// =====================================================================================================================

/* d3dkmddi.h 的 DXGKDDI_CREATEALLOCATION（PASSIVE）
 * 建分配（不分页：无 Mdl、无配额）：逐个 DXGK_ALLOCATIONINFO 校验私有数据 → 建 RKG_ALLOC →
 * 填输出（Size 4 KiB 取整、Alignment、PreferredSegment = 段 1（主表面进段 2）、读/写段集合 = 对应位、驱逐集合 0、
 * PhysicalAdapterIndex 0、hAllocation =
 * RKG_ALLOC*、AllocationPriority = 初始优先级（主表面与第 2 段里的可显示分配 HIGH，其余 NORMAL，见下方填值处）、
 * FlagsWddm2：CpuVisible 恒 1（系统内存段里 0 会被 dxgkrnl 拒；只放第 2 段的两种例外：
 * 可显示修正档，与 3.0 起的用户态主表面，都报 0）、
 * Cached 0（跨适配器堆为 1；私有数据另带 RKG_ALLOC_PRIV_F_CPU_CACHED 的光圈段普通设备分配为 1，见填值处的
 * RkgAllocCachedFlag）、PermanentSysMem = !(Flags.Resource 或主表面)（共享分配不得置，见下方填值处；跨适配器标准分配
 * 恒 0）、其余 0）；3.0 起带私有数据新位 RKG_ALLOC_PRIV_F_SHARE_KMD 且判定通过的分配另置 Flags2.ShareBackingStoreWithKmd）；
 * Flags.Resource 时 hResource = 首个分配。中途失败放掉本次已建的、返回错误。只返回 SUCCESS / INVALID_PARAMETER / NO_MEMORY。 */
NTSTATUS APIENTRY RkgDxgkCreateAllocation(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CREATEALLOCATION pCreateAllocation)
{
  PGPU_DEVICE                Dev = (PGPU_DEVICE)hAdapter;
  DXGKARG_CREATEALLOCATION  *Args = pCreateAllocation;
  RKG_ALLOC_PRIV2            Priv;
  PCSTR                      Why;
  NTSTATUS                   St = STATUS_SUCCESS;
  UINT                       i;
  UINT                       Built = 0;
  PRKG_PROCESS               Process;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_CREATEALLOCATION);
  if (Args == NULL || (Args->NumAllocations != 0 && Args->pAllocationInfo == NULL)) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Args->Flags.Resource && Args->NumAllocations == 0 && Args->hResource == NULL) {
    // 资源句柄只定义"同首个分配"；没有分配可作资源句柄【推断：PanVK 的 D3DKMT 路径不会这样建】
    GpuLog('W', "alloc: create with Flags.Resource but no allocations and no hResource: STATUS_INVALID_PARAMETER");
    return STATUS_INVALID_PARAMETER;
  }
  Process = RkgAllocCallerProcess(Dev, NULL);

  for (i = 0; i < Args->NumAllocations; i++) {
    DXGK_ALLOCATIONINFO *Info = &Args->pAllocationInfo[i];
    RKG_ALLOC           *A;
    ULONG                InAlignment = Info->Alignment;      // 入参原值（与 MinimumPageSize/RecommendedPageSize 同一 union，日志用）
    ULONG64              InSize = (ULONG64)Info->Size;       // 入参原值（头文件标 out，日志看 dxgkrnl 是否给了什么）
    BOOLEAN              Test;                               // F_SCANOUT_TEST：扫描测试的分配
    BOOLEAN              History;                            // 历史缓冲：私有标志带 F_HISTORY_BUFFER 且组合合格
    RKG_HIST_ALLOC_IN    HistIn;                             // 历史缓冲判定的输入（私有标志与是否资源分配）
    RKG_HIST_ALLOC_OUT   HistOut;                            // 判定的输出（类、原因、标志、段集合、并入后的私有标志）
    BOOLEAN              Primary;                            // F_SCANOUT 或标准分配 SHAREDPRIMARYSURFACE
    BOOLEAN              Displayable;                        // F_DISPLAYABLE（可显示表面候选）
    const RKG_STD_ALLOC_PRIV *Std;                           // 标准分配私有数据（要提前识别主表面）
    RKG_STD_ALLOC_PRIV   StdCopy;                            // 它的本地副本：核对与之后的取值都用这一份
    RKG_DISP_SEG_IN      SegIn;                              // 段集合纯函数的输入
    RKG_DISP_SEG_PLAN    SegPlan = { 0 };                    // 分配上报表的输出（七项与段集合）
    ULONG                Seg;                                // 这条分配允许放的段（主表面与测试分配只放第 2 段）
    ULONG                Set;                                // 与 Seg 对应的段集合位图
    uint32_t             SurfFmt = 0;                        // 共享表面的换算格式（D3DDDIFORMAT 数值；0 = 没有描述）
    uint32_t             SurfDxgi = 0;                       // 共享表面的格式原值（RKG_SURF_PRIV.Format，日志用）
    uint32_t             SurfLayout = 0;                     // 共享表面的布局（0 线性、1 AFBC；0 = 没有描述）
    BOOLEAN              XaStd;                              // 跨适配器标准分配（GDI 子类型 7、8）
    BOOLEAN              XaHeap;                             // 其中格式 UNKNOWN 的 D3D12 跨适配器堆
    ULONG                KmdShared = 0;                      // 1 = 带新位建成的共享后备存储分配（判定通过）
    RKG_STD_CREATE_FLAGS XaFlags;                            // 跨适配器标准分配改报的两个标志
    LONG                 N;

    St = RkgAllocParsePriv(Info, &Priv, &Why);
    if (!NT_SUCCESS(St)) {
      InterlockedIncrement(&Dev->Diag.AllocRejected);
      GpuLog('W', "alloc: create %u/%u rejected: %s (private data %p, %u bytes)", i, Args->NumAllocations, Why,
             Info->pPrivateDriverData, Info->PrivateDriverDataSize);
      break;
    }
    Test = (BOOLEAN)((Priv.Base.Flags & RKG_ALLOC_PRIV_F_SCANOUT_TEST) != 0);
    // 历史缓冲：私有标志带 RKG_ALLOC_PRIV_F_HISTORY_BUFFER 时改报 HistoryBuffer 与 CpuVisible、只放第 1 段、GPU 侧
    // 不缓存，见 docs/kmd/diagnostics/perf-data/reference.md。判断在纯函数里（histbuf_calc.c，主机单测同一份）：
    // 同时带扫描、测试、可显示或 F_NO_CPU_VISIBLE，或建成资源分配（CreateShared 到内核只剩 Flags.Resource）时拒绝。
    // 不带这一位的分配走原路径，输出与改动前逐字节相同。
    RtlZeroMemory(&HistIn, sizeof(HistIn));
    RtlZeroMemory(&HistOut, sizeof(HistOut));
    HistIn.PrivFlags = Priv.Base.Flags;
    HistIn.Resource = Args->Flags.Resource ? 1u : 0u;
    RkgHistAllocVerdict(&HistIn, &HistOut);
    History = (BOOLEAN)(HistOut.Kind == RKG_HIST_ALLOC_HISTORY);
    if (HistOut.Kind == RKG_HIST_ALLOC_REJECT) {
      // 每个原因第一次出现时写全一行（原因在计数表里的下标），之后同一原因只计数；判定只给 0～5，越界并入第一栏
      uint32_t HistWhy = (HistOut.Why <= RKG_HIST_ALLOC_E_SHARED) ? HistOut.Why : 0u;

      InterlockedIncrement(&Dev->Diag.AllocRejected);
      if (InterlockedIncrement(&RkgAllocHistRejectSeq[HistWhy]) == 1) {
        GpuLog('W', "alloc: create %u/%u rejected: private flags 0x%04x ask for a history buffer but %s (private data %p, "
               "%u bytes); STATUS_INVALID_PARAMETER, later refusals with this reason are only counted", i, Args->NumAllocations,
               (ULONG)Priv.Base.Flags, RkgHistAllocReason(HistOut.Why), Info->pPrivateDriverData, Info->PrivateDriverDataSize);
      }
      St = STATUS_INVALID_PARAMETER;
      break;
    }
    if (Test && Dev->CoreHooks->VopReady() == 0) {
      // 退役连续块之后光圈是唯一可扫描段；vop_mmu 未就绪时光圈不可用，扫描测试分配没法上屏，宁可拒绝也不放到
      // 普通系统内存段。
      InterlockedIncrement(&Dev->Diag.AllocRejected);
      GpuLog('W', "alloc: create %u/%u rejected: F_SCANOUT_TEST needs a ready vop_mmu (aperture unavailable)",
             i, Args->NumAllocations);
      St = STATUS_INVALID_PARAMETER;
      break;
    }
    Std = RkgStdFromPriv(Info->pPrivateDriverData, Info->PrivateDriverDataSize);
    if (Std != NULL) {
      // 'RKGS' 是公开的常量，用户态建分配时也能带上它：先拷到本地，再核这份数据与查询时本驱动会写出的那一份相同
      // （stdalloc.h 的 RkgStdPrivCheck）。不相同就拒绝，不按其中的宽高、行距与类型建分配。
      RKG_STD_PLAN StdPlan;

      RtlCopyMemory(&StdCopy, Std, sizeof(StdCopy));
      Std = &StdCopy;
      if (!RkgStdPrivCheck(Std, RkgStdBytesPerPixel((D3DDDIFORMAT)Std->Format), &StdPlan)) {
        LONG  R = InterlockedIncrement(&RkgAllocStdForgedSeq);
        PVOID Prev = InterlockedExchangePointer(&RkgAllocStdForgedWhy, (PVOID)(ULONG_PTR)StdPlan.Why);

        InterlockedIncrement(&Dev->Diag.AllocRejected);
        if (Prev != (PVOID)(ULONG_PTR)StdPlan.Why) {
          GpuLog('W', "alloc: create %u/%u rejected: private data carries the standard allocation magic but %s = %llu: %s "
                 "(type %u %ux%u fmt %u gdi type %u pitch %u, priv size %llx flags %x, pid %p); STATUS_INVALID_PARAMETER, "
                 "later refusals of this reason are only counted", i, Args->NumAllocations, StdPlan.Field, StdPlan.Value,
                 StdPlan.Why, Std->StdType, Std->Width, Std->Height, Std->Format, Std->GdiType, Std->Pitch,
                 (ULONG64)Std->Priv2.Size, (ULONG)Std->Priv2.Base.Flags, PsGetCurrentProcessId());
        } else if ((R % 64) == 0) {
          GpuLog('D', "alloc: standard allocation private data rejected %ld times (last: %s)", R, StdPlan.Why);
        }
        St = STATUS_INVALID_PARAMETER;
        break;
      }
    }
    Primary =(BOOLEAN)(((Priv.Base.Flags & RKG_ALLOC_PRIV_F_SCANOUT) != 0) ||
                        (Std != NULL && Std->StdType == D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE));
    // 报给 VidMm 的七项（首选段、读/写集合、CpuVisible、PermanentSysMem、AccessedPhysically、
    // ExplicitResidencyNotification、优先级）由一张表给出（dispout_calc.c 的 RkgDispCalcAllocSegPlan，与主机单测 KMD-MEM-ALLOC 组
    // 同一份），这里只抄结果。表的规则与依据写在那个函数前面。
    Displayable = (BOOLEAN)((Priv.Base.Flags & RKG_ALLOC_PRIV_F_DISPLAYABLE) != 0);
    if (!Test && Displayable) {
      // 选段前取共享表面的换算格式：可显示候选按它分档，A->Size 此刻还没算，口径与后面一致（Priv.Size 4 KiB 取整）
      SurfFmt = RkgAllocSharedSurfFormat(Args, (Priv.Size + (RKG_ALLOC_PAGE - 1)) & ~(RKG_ALLOC_PAGE - 1), &SurfDxgi, &SurfLayout);
    }
    RtlZeroMemory(&SegIn, sizeof(SegIn));
    SegIn.Primary = Primary ? 1u : 0u;
    SegIn.Displayable = Displayable ? 1u : 0u;
    SegIn.DisplayableNoCpu = (Displayable && (Priv.Base.Flags & RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE) != 0) ? 1u : 0u;
    SegIn.GpuDisplay = (Dev->Disp != NULL) ? Dev->Disp->GpuDisplay : 0;
    SegIn.Format = SurfFmt;
    SegIn.Layout = SurfLayout;                            // 共享表面的真实布局；线性与没有描述都是 0（= 线性）
    SegIn.Test = Test ? 1u : 0u;
    SegIn.ScanoutFlag = ((Priv.Base.Flags & RKG_ALLOC_PRIV_F_SCANOUT) != 0) ? 1u : 0u;
    SegIn.Resource = Args->Flags.Resource ? 1u : 0u;
    SegIn.DdiLevel = RKG_DDI_LEVEL;
    SegIn.VopMmuReady = Dev->CoreHooks->VopReady();     // 就绪后全部可上屏的分配放光圈段（段 1），只报一个段
    (VOID)RkgDispCalcAllocSegPlan(&SegIn, &SegPlan);     // 入参都在栈上，不会返回 0
    // 光圈的页表没建（接管时跳过或失败）：MAP_APERTURE_SEGMENT 没有表可写，渲染页表也不能把段 1 的页地址换成物理页，
    // 而 BuildPagingBuffer 没有可回的失败码，VidMm 会认为映射已经生效。置 AccessedPhysically 的分配不放进光圈：清掉
    // 这一位，VidMm 把它放隐式系统内存段（段 0 的页表项是物理页号，渲染仍然）；ExplicitResidencyNotification 只能与
    // AccessedPhysically 同置，一起清。这种分配不能上屏，翻页在光圈未就绪时本来就被拒绝。表在而就绪为 0（显示引擎
    // 复位期间）不在此列：MAP/UNMAP 仍然写表。
    if (SegPlan.AccessedPhysically != 0u && Dev->CoreHooks->VopTableDirPa() == 0u) {
      if (InterlockedIncrement(&RkgAllocNoApTableSeq) == 1) {
        GpuLog('W', "alloc: create %u/%u: FlagsWddm2.AccessedPhysically 1 -> 0 and ExplicitResidencyNotification %u -> 0 "
               "(primary %u, displayable %u, format %u, priv flags %x, pid %p): the vop_mmu page table is not built "
               "(vop_mmu ready %u), so the aperture segment has no table to map pages into; the allocation goes to the "
               "implicit system memory segment and cannot be scanned out; later ones are only counted", i,
               Args->NumAllocations, SegPlan.ExplicitResidency, SegIn.Primary, SegIn.Displayable, SegIn.Format,
               (ULONG)Priv.Base.Flags, PsGetCurrentProcessId(), Dev->CoreHooks->VopReady());
      }
      SegPlan.AccessedPhysically = 0u;
      SegPlan.ExplicitResidency = 0u;
    }
    // 跨适配器标准分配（GDI 子类型 7、8）。dxgmms2 10.0.26100.9444 的 VIDMM_GLOBAL::CreateOneAllocation 要求跨适配器分配
    // "must be shareable and support system memory only"，Shareable 与 ExistingSysMem 都不许与 PermanentSysMem 同置
    // （同一函数的 triage 串 "PermanentSysMem, Protected, ExistingKernelSysMem, or Primary flags can't be specified with
    // Shareable"、"PermanentSysMem, ExistingKernelSysMem, ManagedPrimary or Primary flags can't be specified with
    // ExistingSysMem"）。这类分配不是主表面、不是可显示候选，上报表给的已是段 1、集合 0x1、CpuVisible 1；这里只把
    // PermanentSysMem 固定为 0，不随 Flags.Resource 变。
    // 格式 UNKNOWN 的是 D3D12 的跨适配器堆：后备是应用 VirtualAlloc 的已有内存。内核驱动的入参里没有这个地址
    // （d3dkmddi.h 的 DXGK_ALLOCATIONINFO 不带 pSystemMem），地址由运行时经 D3DDDI_ALLOCATIONINFO2.pSystemMem 交给
    // dxgkrnl（d3dukmdt.h），本驱动不报 ExistingSysMem【推断】；微软样例对同一组请求同样只报 CpuVisible
    // [参考: ext-src/graphics-driver-samples/compute-only-sample/coskmd/CosKmdAdapter.cpp:1038-1043]。
    // 已有内存是 CPU 可缓存的，WDK 要求此时报 Cached，否则"the video memory manager cannot ensure data coherency"
    // [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_allocationinfoflags_wddm2_0.md:73、:89]；
    // 本平台 GPU 与 CPU 缓存不一致（qai.c 报 CacheCoherentMemorySupported = 0），段 1 是非一致的光圈段，
    // 合 dxgmms2 "Cached allocations must only support aperture segments on adapters which do not have any cache coherent
    // aperture segment" 的要求。
    // 两个标志的取值由 stdalloc.h 的 RkgStdCreateFlags 给出（主机单测同一份）。
    XaFlags = RkgStdCreateFlags(Std, SegPlan.PermanentSysMem);
    XaStd = (BOOLEAN)(XaFlags.CrossAdapter != 0u);
    XaHeap = (BOOLEAN)(XaFlags.Heap != 0u);
    SegPlan.PermanentSysMem = XaFlags.PermanentSysMem;
    // 共享后备存储：私有数据带 RKG_ALLOC_PRIV_F_SHARE_KMD 时按判定表（bstor_calc.c 的 RkgBstorAllocVerdict，与主机单测
    // 同一份）决定置 Flags2 还是拒绝。不带这一位的分配（绝大多数）不进这一段，输出与改动前逐字节相同。
    // "是否共享分配"按 Args->Flags.Resource 判：驱动看不到 CreateShared（DXGK_CREATEALLOCATIONFLAGS 只有 Resource），
    // 而 CreateShared 必带 CreateResource；真正的共享由 dxgmms2 在建分配时独立核。ExistingSysMem 取跨适配器堆
    // （RkgStdCreateFlags.Heap）：这种分配的后备是应用交来的已有系统内存，本驱动只有这一种"已有系统内存"分配。
    if ((Priv.Base.Flags & RKG_ALLOC_PRIV_F_SHARE_KMD) != 0) {
      ULONG Reason = RkgBstorAllocVerdict((ULONG)Priv.Base.Flags, SegPlan.ReadSet, Args->Flags.Resource ? 1u : 0u,
                                          XaHeap ? 1u : 0u, Dev->Bstor.OsEnabled);

      if (Reason != RKG_BSTOR_ALLOC_OK) {
        InterlockedIncrement(&Dev->Diag.AllocRejected);
        if (RkgBstorNoteRefusal(Dev, Reason) == 1) {
          GpuLog('W', "alloc: create %u/%u rejected: share backing store with KMD refused (%s): priv flags %x, segment set "
                 "%x, shared %u, existing sysmem %u, os enabled %u; later refusals of this reason are only counted",
                 i, Args->NumAllocations, RkgBstorReasonName(Reason), (ULONG)Priv.Base.Flags, SegPlan.ReadSet,
                 Args->Flags.Resource ? 1u : 0u, XaHeap ? 1u : 0u, Dev->Bstor.OsEnabled);
        }
        St = STATUS_INVALID_PARAMETER;
        break;
      }
      KmdShared = 1;
    }
    Seg = SegPlan.PreferredSeg;
    Set = SegPlan.ReadSet;
    if (History) {
      // 历史缓冲只放第 1 段：段集合用判定的 0x1，段号取驱动唯一的段常量，不依赖段规划将来对普通分配的变化
      Seg = RKG_ALLOC_SEGMENT;
      Set = HistOut.SegSet;
    }
    A = (RKG_ALLOC *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*A), RKG_POOL_TAG);
    if (A == NULL) {
      St = STATUS_NO_MEMORY;
      GpuLog('W', "alloc: create %u/%u: out of memory for RKG_ALLOC", i, Args->NumAllocations);
      break;
    }
    A->Magic = RKG_ALLOC_MAGIC;
    A->Ref = 1;                                      // 创建引用（DestroyAllocation 放）
    A->Dev = Dev;
    A->Size = (Priv.Size + (RKG_ALLOC_PAGE - 1)) & ~(RKG_ALLOC_PAGE - 1);
    A->Alignment = (Priv.Alignment != 0) ? Priv.Alignment : (ULONG)RKG_ALLOC_PAGE;
    A->ExclusiveVmSeq = (Priv.Base.Flags & RKG_ALLOC_PRIV_F_EXCLUSIVE) ? Priv.Base.ExclusiveVmSeq : 0;
    A->Label = Priv.Base.Label;
    A->BoFlags = Priv.Base.BoFlags;
    A->PrivFlags = History ? (USHORT)HistOut.PrivFlags : Priv.Base.Flags;   // 历史缓冲并入 F_UNCACHED（分页引擎读它选属性）
    A->PreferredSeg = Seg;                           // NOTIFY_RESIDENCY 记段号时取这里（块中途释放也不改口径）
    A->SegSet = Set;                                 // 段集合（0x1 / 0x2 / 0x3），驻留记录与它保持一致
    // 可显示候选的换算格式不能扫描、降回普通共享的段（段 1、集合 0x1、报 CpuVisible）时写一行原因：分配、
    // 格式原值与换算值、私有标志都在行里；同一原因只写第一次，之后只计数。
    if (SegPlan.Demoted != 0 && InterlockedIncrement(&RkgAllocDemoteSeq) == 1) {
      GpuLog('I', "alloc %p: displayable candidate demoted to the aperture segment: dxgi format %u -> d3dddi format %u "
             "(priv flags %x, pid %p); later demotions of this reason are only counted", A, SurfDxgi, SurfFmt,
             (ULONG)Priv.Base.Flags, PsGetCurrentProcessId());
    }
    A->ResSeg = 0;                                   // NOTIFY_RESIDENCY 之前没有段（0 = 还没驻留过）
    A->ResAddr = 0;
    A->Resident = 0;
    A->Destroyed = 0;
    A->KmdShared = KmdShared;                        // 共享后备存储：只有判定通过的分配才置 1
    A->KmdBacking = NULL;                            // 系统随后经 SetAllocationBackingStore 交来（bstor.c 写）
    // 记下归属进程并持它的 VM 引用。销毁时按当前 PID 找不到发起进程，计数按这里记的进程走。
    A->Owner = NULL;
    A->OwnerVm = NULL;
    if (Process != NULL && Process->Vm != NULL) {
      RkgVmGet(Process->Vm);                       // 保活到本分配释放（RkgAllocPut 放）
      A->Owner = Process;
      A->OwnerVm = Process->Vm;
    }
    if (Std != NULL) {
      A->StdType = Std->StdType;                     // 标准分配的表面描述
      A->Width = Std->Width;
      A->Height = Std->Height;
      A->Format = Std->Format;
      A->Pitch = Std->Pitch;
      A->RefreshRate.Numerator = Std->RefreshNumerator;
      A->RefreshRate.Denominator = Std->RefreshDenominator;
    } else {
      St = RkgAllocNoteSurf(Args, A);                // UMD 建的共享表面，描述来自资源级私有数据 RKG_SURF_PRIV
    }

    // 输出字段
    Info->Size = (SIZE_T)A->Size;
    Info->Alignment = A->Alignment;
    Info->PreferredSegment.Value = 0;
    Info->PreferredSegment.SegmentId0 = Seg;
    Info->SupportedReadSegmentSet = Set;
    Info->SupportedWriteSegmentSet = Set;
    Info->EvictionSegmentSet = RKG_ALLOC_EVICT_SET;    // 0，照 ROS/COS
    Info->PhysicalAdapterIndex = 0;
    Info->hAllocation = (HANDLE)A;
    // 系统建分配时查这个字段，为 0 记 triage 4309（CreateVidMmAllocations），换出时也没有轻重依据。
    Info->AllocationPriority = SegPlan.Priority;
    // FlagsWddm2 其余位（Protected/ExistingSysMem/ExistingKernelSysMem/Overlay/Capture/HistoryBuffer/CpuVisibleOnDemand/
    // CreateInVpr/HardwareProtected）全 0
    Info->FlagsWddm2.Value = 0;
    Info->FlagsWddm2.AccessedPhysically = SegPlan.AccessedPhysically;
    Info->FlagsWddm2.ExplicitResidencyNotification = SegPlan.ExplicitResidency;
    // 段 1 是 Aperture + CpuVisible 的光圈段（qai.c），
    // dxgkrnl 对这种段里 CpuVisible = 0 的分配一律返回 STATUS_INVALID_PARAMETER（GPU 内核驱动的 Create/Open 都成功后被它自己
    // Close/Destroy；开发板实测 kmtprobe alloc -Flags nocpu 4 KiB 也被拒，与尺寸无关）。系统内存后备的分配天然 CPU 可见：
    // 段集合含光圈段时恒报 1，F_NO_CPU_VISIBLE 单独出现（PanVK 的 NO_MMAP BO：描述符环缓冲等）仍只在 PrivFlags 里记
    // "UMD 不会 Lock2"。
    // 唯一的例外：可显示候选 + F_NO_CPU_VISIBLE 的段集合只含第 2 段（非光圈），CpuVisible 由纯函数返回 0——
    // 共享分配（dxgkrnl 恒置 Shareable 内部位 29）带 CpuVisible 时 dxgmms2 要求集合全为光圈段（triage 12163），
    // 不报 CpuVisible 才能把共享可显示缓冲放进含第 2 段的集合；集合里没有光圈段，也不触发上面那条。
    Info->FlagsWddm2.CpuVisible = SegPlan.CpuVisible;
    if (KmdShared != 0u) {
      // 带新位的分配只允许光圈段、且不是主表面（判定里核过），光圈段的分配本就报 1；显式写 1 与设计一致。
      Info->FlagsWddm2.CpuVisible = 1;
    }
    if (SegPlan.CpuVisDropped != 0u && InterlockedIncrement(&RkgAllocCpuVisDropSeq) == 1) {
      // 3.0 起 dxgmms2 拒绝"CpuVisible 而段集合无光圈段"的分配，只豁免带 Primary 内部位的；dwm 输出交换链的主表面
      // 带的是 ManagedPrimary 位（依据见 ddilevel.h 的 RkgDdiLevelAllocCpuVisible）
      GpuLog('I', "alloc %p: WDDM %s: scanout primary (priv flags %x, segment set %x) reported without CpuVisible: "
             "dxgmms2 refuses CPU-visible allocations without an aperture segment from WDDM 3.0 on, and the dwm primary "
             "(ManagedPrimary) is not exempt; logged once", A, RkgDdiLevelName(RKG_DDI_LEVEL), (ULONG)Priv.Base.Flags, Set);
    }
    Info->FlagsWddm2.Cached = XaFlags.Cached;        // 其余分配的 CPU 映射为写合并；跨适配器堆见上文
    if (Info->FlagsWddm2.Cached == 0u && (A->PrivFlags & RKG_ALLOC_PRIV_F_CPU_CACHED) != 0) {
      // UMD 要了可缓存的 CPU 映射：光圈段上的普通设备分配按判定报 Cached，映射由 VidMm 建成可缓存内存、
      // 一致性也由它负责；组合不合格时照旧报 0（映射仍是写合并），第一次写原因。
      Info->FlagsWddm2.Cached = (UINT)((RkgAllocCachedFlag(A->PrivFlags, Set, Primary ? 1u : 0u, Test ? 1u : 0u,
                                                           Displayable ? 1u : 0u, History ? 1u : 0u,
                                                           (Std != NULL) ? 1u : 0u) != 0u) ? 1u : 0u);
      if (Info->FlagsWddm2.Cached == 0u && InterlockedIncrement(&RkgAllocCachedDropSeq) == 1) {
        GpuLog('W', "alloc %p: create %u/%u asks for a cached CPU mapping (priv flags %x) but the allocation cannot "
               "report Cached: segment set %x, primary %u, scanout test %u, displayable %u, history buffer %u, "
               "standard allocation %u; the CPU mapping stays write-combined and later drops of this reason are "
               "only counted", A, i, Args->NumAllocations, (ULONG)A->PrivFlags, Set, SegIn.Primary, SegIn.Test,
               SegIn.Displayable, History ? 1u : 0u, (Std != NULL) ? 1u : 0u);
      }
    }
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_0) && (defined(_AMD64_) || defined(_ARM64_))
    // 3.0 起 64 位构建才有 Flags2；只置 ShareBackingStoreWithKmd（0x1），其余位 0。不带新位的分配不访问这个字段。
    if (KmdShared != 0u) {
      Info->Flags2.Value = 0;
      Info->Flags2.ShareBackingStoreWithKmd = 1;
    }
#endif
    // 设备分配：PermanentSysMem 1（后备常驻系统内存【推断】，VidMm 接受，PanVK/kmtprobe 全走这条，不动）。
    // 资源分配：0。开发板实测 CreateShared 分配 Create/Open 都成功后被 dxgkrnl 自己 Close/Destroy、回
    // INVALID_PARAMETER——dxgkrnl 26100.9444 CreateDriverAllocations 对 CreateShared 在 Flags 保留位 29～31 置共享类内部位，
    // dxgmms2 VIDMM_GLOBAL::CreateOneAllocation 见 PermanentSysMem && CpuVisible && 位 29～31 任一
    // 即返回 0xC000000D（triage "Shareable, ManagedPrimary and Primary can't be specified in combination
    // with PermanentSysMem"）【反汇编】。GPU 内核驱动看不到 CreateShared（DXGK_CREATEALLOCATIONFLAGS 只有 Resource），但
    // CreateShared 必带 CreateResource【learn D3DKMT_CREATEALLOCATIONFLAGS】→ 按 Flags.Resource 分；ROS/COS 本就都不置此位。
    // 标准分配同样走这条公式（报 0）：其 CreateAllocation 带 Flags.Resource = 1（标准分配的日志行带 "(resource)" 后缀）；
    // 标准分配不置共享位，报 1 也不触发上面那个拒绝；报 0 与资源分配语义一致，且未来 GDISURFACE 跨适配器共享（类型 7）
    // 也不会撞 PermanentSysMem + 共享位的组合。
    // 主表面不能报 PermanentSysMem（文档禁止用于主表面），即使它是设备分配。其余仍按上一条公式。
    Info->FlagsWddm2.PermanentSysMem = SegPlan.PermanentSysMem;
    if (History) {
      // 系统要求带 HistoryBuffer 的分配同时置 CpuVisible、其余标志为 0，所以这一类的 Value 恰是两位 0x00004001：
      // PermanentSysMem、Cached、AccessedPhysically 与 ExplicitResidencyNotification 都在这一步清掉
      Info->FlagsWddm2.Value = HistOut.FlagsWddm2;
    }

    N = RkgAllocCount(Dev, RkgAllocAcctProcess(RKG_ALLOC_COUNT_CREATED, NULL, Process), RKG_ALLOC_COUNT_CREATED);
    A->Seq = N;
    RkgAllocPvNote(A, Process, &Priv);               // 虚拟机进程私有数据里进程相关的值各记第一次观测行
    Built = i + 1;
    if (!NT_SUCCESS(St)) {
      break;                                         // AFBC 描述不合格：本次已计入 Built，由统一回滚释放
    }
    // 前 N 次 'I' 打出填值与入参原值
    GpuLog(N <= RKG_ALLOC_LOG_FIRST ? 'I' : 'D',
           "alloc %p (#%ld): created %u/%u: size %llx (asked %llx, in-size %llx) align %x (in %x) seg %u sets r/w %x e %x flags2 %x "
           "(cpuvis %u) priv flags %x bo %x excl %llx label %llx%s", A, N, i, Args->NumAllocations, A->Size, Priv.Size, InSize,
           A->Alignment, InAlignment, Seg, Set, Info->EvictionSegmentSet, Info->FlagsWddm2.Value,
           (ULONG)Info->FlagsWddm2.CpuVisible, (ULONG)A->PrivFlags, A->BoFlags, A->ExclusiveVmSeq, A->Label,
           Args->Flags.Resource ? " (resource)" : "");
    if (Test) {
      GpuLog('I', "scanout test alloc %p (#%ld): segment %u only, accessed physically, explicit residency, size %llx", A, N, Seg,
             A->Size);
    }
    if (A->StdType != 0) {
      GpuLog('I', "std alloc %p (#%ld) created: type %u %ux%u fmt %u pitch %u size %llx seg %u cpu-visible%s", A, N, A->StdType,
             A->Width, A->Height, A->Format, A->Pitch, A->Size, Seg, Args->Flags.Resource ? " (resource)" : "");
    }
    if (XaStd) {
      // 跨适配器分配每一块都记：开发板据这一行核对标准分配查询之后的建分配是否走到、报了哪些标志
      GpuLog('I', "std alloc %p (#%ld): cross-adapter gdi type %u%s: flags2 %x (cpuvis %u cached %u permanent-sysmem %u) "
             "priv flags %x (gpu %s) set %x", A, N, Std->GdiType, XaHeap ? " heap (existing system memory, format UNKNOWN)" : "",
             Info->FlagsWddm2.Value, (ULONG)Info->FlagsWddm2.CpuVisible, (ULONG)Info->FlagsWddm2.Cached,
             (ULONG)Info->FlagsWddm2.PermanentSysMem, (ULONG)A->PrivFlags,
             ((A->PrivFlags & RKG_ALLOC_PRIV_F_UNCACHED) != 0) ? "uncached" : "cached", Set);
    }
    if (A->Surf != 0) {                              // 级别同上（N = 全局建分配序号，前 16 'I'、之后 'D'，逐条不限频——同上面每分配一条的行）
      GpuLog(N <= RKG_ALLOC_LOG_FIRST ? 'I' : 'D', "surf alloc %p (#%ld) created: %ux%u dxgi fmt %u -> d3dddi fmt %u pitch %u "
             "chroma at %llx size %llx (from RKG_SURF_PRIV, %s priv %u bytes) pid %p", A, N, A->Width, A->Height, A->Surf,
             A->Format, A->Pitch, A->ChromaOffset, A->Size, Args->Flags.Resource ? "resource" : "device",
             Args->PrivateDriverDataSize, PsGetCurrentProcessId());
    }
  }

  if (!NT_SUCCESS(St)) {
    // 回滚本次已建的（dxgkrnl 见到失败不会再对它们调 Destroy【推断】）；输出的 hAllocation 清回 NULL
    while (Built > 0) {
      DXGK_ALLOCATIONINFO *Info = &Args->pAllocationInfo[--Built];
      RKG_ALLOC           *A = RkgAllocFromHandle(Dev, Info->hAllocation);

      Info->hAllocation = NULL;
      if (A != NULL) {
        // 与建成功对称，按同一归属进程撤销（此时它必然还活着）
        RkgAllocCount(Dev, RkgAllocAcctProcess(RKG_ALLOC_COUNT_DESTROYED, A->Owner, NULL), RKG_ALLOC_COUNT_DESTROYED);
        RkgAllocPut(A, "create rollback");
      }
    }
    return (St == STATUS_NO_MEMORY) ? STATUS_NO_MEMORY : STATUS_INVALID_PARAMETER;
  }

  // 资源级——hResource 仅回写私有资源句柄（同首个分配），不另建对象；入参已有 hResource（往已有资源里加
  // 分配【推断】）则不动
  if (Args->Flags.Resource && Args->hResource == NULL && Args->NumAllocations != 0) {
    Args->hResource = Args->pAllocationInfo[0].hAllocation;
  }
  return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_DESTROYALLOCATION（PASSIVE）
 * 销毁分配（放 RKG_ALLOC 簿记，无放页、无配额）：逐个 pAllocationList 放创建
 * 引用（引用归零才释放，§0 计数规则）；坏句柄记 'W' + Diag.AllocBadHandle、继续；DestroyResource / hResource 只记日志（hResource 是
 * CreateAllocation 回写的首个分配句柄，不另释放）。进程计数记到建分配时记下的归属进程（RKG_ALLOC.Owner），
 * 不按本次调用的当前进程；归属进程已退出时不计，写一行 'W'（原因 + 两个 pid，限前 16 次与每 256 次）。
 * 恒返回 SUCCESS（参数为空除外）。 */
NTSTATUS APIENTRY RkgDxgkDestroyAllocation(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_DESTROYALLOCATION pDestroyAllocation)
{
  PGPU_DEVICE                       Dev = (PGPU_DEVICE)hAdapter;
  const DXGKARG_DESTROYALLOCATION  *Args = pDestroyAllocation;
  UINT                              i;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_DESTROYALLOCATION);
  if (Args == NULL || (Args->NumAllocations != 0 && Args->pAllocationList == NULL)) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Args->Flags.DestroyResource) {
    GpuLog('D', "alloc: destroy %u allocation(s) with DestroyResource, hResource %p (not freed separately)", Args->NumAllocations,
           Args->hResource);
  }
  for (i = 0; i < Args->NumAllocations; i++) {
    RKG_ALLOC   *A = RkgAllocFromHandle(Dev, Args->pAllocationList[i]);
    PRKG_PROCESS Owner;
    LONG         N;
    LONG         M;

    if (A == NULL) {
      InterlockedIncrement(&Dev->Diag.AllocBadHandle);
      GpuLog('W', "alloc: destroy %u/%u: unknown handle %p (ignored)", i, Args->NumAllocations, Args->pAllocationList[i]);
      continue;
    }
    if (InterlockedExchange(&A->Destroyed, 1) != 0) {
      InterlockedIncrement(&Dev->Diag.AllocBadHandle);
      GpuLog('W', "alloc %p (#%ld): destroyed twice (ignored)", A, A->Seq);
      continue;
    }
    // 记到建分配时记下的归属进程，不按本次调用的当前进程。归属进程已退出或建时没记到 → 不计，写原因。
    Owner = RkgAllocAcctProcess(RKG_ALLOC_COUNT_DESTROYED, A->Owner, NULL);
    if (Owner == NULL) {
      M = InterlockedIncrement(&RkgAllocAcctSkipSeq);
      if (M <= RKG_ALLOC_LOG_FIRST || (M % 256) == 0) {
        GpuLog('W', "alloc %p (#%ld): destroy not counted to a process: %s (owner %p, owner pid %p, current pid %p; skipped %ld)",
               A, A->Seq, (A->Owner == NULL) ? "no owner recorded at create" : "owner process already destroyed", A->Owner,
               (A->Owner != NULL) ? A->Owner->Pid : NULL, PsGetCurrentProcessId(), M);
      }
    }
    N = RkgAllocCount(Dev, Owner, RKG_ALLOC_COUNT_DESTROYED);
    GpuLog(N <= RKG_ALLOC_LOG_FIRST ? 'I' : 'D', "alloc %p (#%ld): destroy %u/%u (ref %ld before; destroyed %ld)", A, A->Seq, i,
           Args->NumAllocations, A->Ref, N);
    if (A->KmdShared != 0) {
      // 共享后备存储的分配：在释放对象之前摘链、清地址（之后取用函数找不到它）。销毁是系统最后一步，此时不再有
      // 后备存储地址（系统解除视图时不调任何 DDI）。
      RkgBstorOnDestroy(Dev, (HANDLE)A);
    }
    RkgAllocPut(A, "destroy");
  }
  return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_DESCRIBEALLOCATION（PASSIVE）
 * 返回表面描述。标准分配（StdType ≠ 0）返回 CreateAllocation 记下的宽高格式、无多重采样、
 * 刷新率（类型 1 才有）、旋转 -1（不报，见 RkgDispDescribeRotation）。UMD 建的共享表面（Surf ≠ 0，RkgAllocNoteSurf 从
 * RKG_SURF_PRIV 记下的）同样回；共享表面的刷新率按分配的宽高取当前提交模式的 VSyncFreq（RkgDispCommitRefreshRate，
 * 经 RKG_CORE_HOOKS.DispRefreshRate）；旋转经 RKG_CORE_HOOKS.DispRotation；
 * 其余分配（普通 UMD 分配、没有或不合格的 RKG_SURF_PRIV、不认的句柄）仍返回 STATUS_NOT_SUPPORTED。
 * 依据：learn DxgkDdiDescribeAllocation Remarks——驱动必须能描述"可能是 Present 源（DXGKARG_PRESENT.hSource）的分配"和主表面类分配；
 * Format 是 D3DDDIFORMAT（d3dkmddi.h 的 DXGKARG_DESCRIBEALLOCATION），CreateAllocation 已把 DXGI 值转好。 */
NTSTATUS APIENTRY RkgDxgkDescribeAllocation(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_DESCRIBEALLOCATION pDescribeAllocation)
{
  PGPU_DEVICE                 Dev = (PGPU_DEVICE)hAdapter;
  DXGKARG_DESCRIBEALLOCATION *D = pDescribeAllocation;
  RKG_ALLOC                  *A;
  LONG                        Seq;
  BOOLEAN                     Main;

  if (Dev == NULL || D == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_DESCRIBEALLOCATION);
  A = RkgAllocFromHandle(Dev, D->hAllocation);
  if (A == NULL || (A->StdType == 0 && A->Surf == 0)) {
    return STATUS_NOT_SUPPORTED;
  }
  D->Width = A->Width;
  D->Height = A->Height;
  D->Format = (D3DDDIFORMAT)A->Format;
  D->MultisampleMethod.NumSamples = 0;
  D->MultisampleMethod.NumQualityLevels = 0;
  // 共享表面的刷新率按当前提交模式现算；标准分配仍用创建时记的值（类型 1 才有，其余为 0/0）。
  D->RefreshRate = (A->Surf != 0) ? Dev->CoreHooks->DispRefreshRate(Dev->Disp, A->Width, A->Height) : A->RefreshRate;
  D->PrivateDriverFormatAttribute = 0;
  // 旋转回 -1（不报）。dxgkrnl 的 DXGDEVICE::SetDisplayMode 把这一格与显示模式的旋转比较，-1 时
  // 跳过比较；主表面在内存里从不旋转，驱动在描述分配这一刻也看不到这次请求的角度。依据见
  // dispout_vidpn.c 的 RkgDispDescribeRotation。按"最近一次提交的角度"回答时，转 90/270 的第一次尝试
  // 与请求不等，主表面被丢一次。
  D->Rotation = Dev->CoreHooks->DispRotation();
  // 这一行是开发板确认旋转那一环的依据（宽、高、格式、刷新率、旋转都写全）。这个 DDI 每帧都可能被调，
  // 普通分配前 RKG_ALLOC_DESC_LOG_FIRST 次逐条，之后每 RKG_ALLOC_DESC_LOG_EVERY 次一条（原来是每 256 次，板上噪声太大）。
  // 主表面（标准分配类型 1）与共享主表面（UMD 建的共享表面）每一条都记。转 90/270 时系统没有建
  // 1080x1920 的分配，主表面这几行是判断它停在哪一步的依据，不能限流。
  // NV12、YUY2 与 P010 共享表面是视频帧，不会作主表面：按普通分配限频，否则每个视频帧的描述都写一行。
  Main = (BOOLEAN)(A->StdType == D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE ||
                   (A->Surf != 0 && A->Format != RKG_D3DFMT_NV12 && A->Format != RKG_D3DFMT_P010 &&
                    A->Format != RKG_D3DFMT_YUY2));
  Seq = InterlockedIncrement(&RkgAllocDescSeq);
  if (Main || Seq <= RKG_ALLOC_DESC_LOG_FIRST || (Seq % RKG_ALLOC_DESC_LOG_EVERY) == 0) {
    GpuLog('I', "alloc: describe #%ld %p (%s%s) flags 0x%x: %ux%u fmt %u refresh %u/%u rotation %ld", Seq, A,
           RkgAllocDescSource(Dev, D->hAllocation), Main ? " main" : "", D->Flags.Value, D->Width, D->Height,
           (UINT)D->Format, D->RefreshRate.Numerator, D->RefreshRate.Denominator, (LONG)D->Rotation);
  }
  return STATUS_SUCCESS;
}

// DescribeAllocation 日志包装（ddi.c RkgLogDescribeAllocation）问"这个句柄的描述从哪来"，成功行 / 失败行都带。PASSIVE（同 RkgAllocFromHandle）。
_Use_decl_annotations_
PCSTR
RkgAllocDescSource (_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hAllocation)
{
  RKG_ALLOC *A = RkgAllocFromHandle(Dev, hAllocation);

  if (A == NULL) {
    return "handle not ours";
  }
  return A->StdType != 0 ? "standard" : A->Surf != 0 ? "shared surface" : "plain UMD allocation";
}

// 每像素字节数；不认的格式返回 0（GetStandardAllocationDriverData 拒）
static ULONG
RkgStdBytesPerPixel (_In_ D3DDDIFORMAT Format)
{
  switch (Format) {
  case D3DDDIFMT_A8R8G8B8:    case D3DDDIFMT_X8R8G8B8:    case D3DDDIFMT_A8B8G8R8:
  case D3DDDIFMT_X8B8G8R8:    case D3DDDIFMT_A2R10G10B10: case D3DDDIFMT_A2B10G10R10:
    return 4;
  case D3DDDIFMT_R5G6B5:      case D3DDDIFMT_X1R5G5B5:    case D3DDDIFMT_A1R5G5B5:
    return 2;
  case D3DDDIFMT_P8:          case D3DDDIFMT_L8:          case D3DDDIFMT_A8:
    return 1;
  case D3DDDIFMT_A16B16G16R16F:
    return 8;
  default:
    return 0;
  }
}

// 标准分配查询的拒绝行：每种原因只在第一次写全对象、字段与取值，之后只计数，这一原因每满 64 次写一行累计。
// 原因记在一张小的固定表里：Why 是 stdalloc.h 里的常量串，同一原因恒为同一指针，
// 与字段一一对应。RkgStdPlan 现有 7 种原因，加上第二趟缓冲过小 1 种，共 8 种；表长 16，留出余量。
// 表满时新的原因也只计数，不再写行。
#define RKG_STD_REJ_REASONS 16u

// 第二趟缓冲过小的原因串。RkgStdLogReject 按 Why 的指针区分原因，所以这一句只写一处。
static const char RkgStdWhyPrivTooSmall[] = "the buffer is smaller than the private data size returned by the size query (88 bytes)";

static VOID
RkgStdLogReject (_In_ PGPU_DEVICE Dev, _In_ const RKG_STD_IN *In, _In_ const RKG_STD_PLAN *P, _In_ BOOLEAN SizeOnly)
{
  static PVOID volatile Why[RKG_STD_REJ_REASONS];      // 已写过行的原因（NULL = 空项）
  static volatile LONG  Count[RKG_STD_REJ_REASONS];    // 各原因的拒绝次数
  static volatile LONG  Unlisted;                      // 表满之后的新原因的拒绝次数
  PVOID                 Key = (PVOID)(ULONG_PTR)P->Why;
  PVOID                 Prev;
  ULONG                 i;
  LONG                  N;

  for (i = 0; i < RKG_STD_REJ_REASONS; i++) {
    Prev = Why[i];
    if (Prev == NULL) {
      Prev = InterlockedCompareExchangePointer(&Why[i], Key, NULL);  // 两个 CPU 同时占同一项时只有一个成功
    }
    if (Prev == NULL || Prev == Key) {
      break;                                                         // 本次占到这一项，或这一项就是本原因
    }
  }
  if (i == RKG_STD_REJ_REASONS) {
    InterlockedIncrement(&Unlisted);
    return;
  }
  N = InterlockedIncrement(&Count[i]);
  if (N == 1) {
    GpuLog('W', "std alloc query on adapter %p rejected (%s): type %u %ux%u fmt %u gdi type %u: %s = %llu: %s; "
           "returns %s; later rejections of this reason are only counted", Dev,
           SizeOnly ? "size query" : "data query", In->StdType, In->Width, In->Height, In->Format, In->GdiType,
           P->Field, P->Value, P->Why, (P->Result == RKG_STD_NOT_SUPPORTED) ? "STATUS_NOT_SUPPORTED" : "STATUS_INVALID_PARAMETER");
  } else if ((N % 64) == 0) {
    GpuLog('D', "std alloc query rejected %ld times for %s = %llu: %s", N, P->Field, P->Value, P->Why);
  }
}

/* d3dkmddi.h（PASSIVE）。dxgkrnl 建标准分配前查询私有数据：先以 pAllocationPrivateDriverData = NULL 问大小，
 * 再带同样大小的缓冲问内容，随后把内容原样交给 CreateAllocation。
 * 类型 1 共享主表面 / 2 影子 / 3 暂存（恒 X8R8G8B8）/ 4 GDI 表面（d3dkmdt.h）。尺寸、行距与受理规则在 stdalloc.h 的
 * RkgStdPlan：普通表面行距 256 B 对齐；GDI 子类型 7、8 是跨适配器分配，格式 UNKNOWN 时是 D3D12 的跨适配器堆（宽 = 字节数、
 * 高 1、行距 = 宽），有格式时行距 128 B 对齐、高 4 行对齐。
 * 两趟的回答：
 *   - 第一趟（缓冲为空）：只返回 AllocationPrivateDriverDataSize = sizeof(RKG_STD_ALLOC_PRIV) 与 ResourcePrivateDriverDataSize = 0，
 *     不改联合体里的入参结构——WDK 规定"KMD shouldn't change the contents of the standard allocation structure in the union
 *     ... to obtain the required sizes of the buffers"
 *     [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_getstandardallocationdriverdata.md:110]。
 *   - 第二趟（缓冲非空）：先核对调用方给的 AllocationPrivateDriverDataSize 不小于 sizeof(RKG_STD_ALLOC_PRIV)，不足时写一次原因、
 *     返回 STATUS_INVALID_PARAMETER，不写缓冲、不写行距、不改两个出参的大小。够时写 RKG_STD_ALLOC_PRIV，类型 2、3、4 把行距
 *     写回 Pitch（"The driver must return pitch if allocation is CPU visible"，d3dkmdt.h 的 D3DKMDT_GDISURFACEDATA）。dxgkrnl 在
 *     第二趟之后对跨适配器分配核对行距（有格式时 Pitch 须为宽 × 每像素字节向上 128 对齐；
 *     dxgkrnl 10.0.26100.9444 的 DXGDEVICE::CreateStandardAllocation 反汇编，triage "Driver returned invalid pitch ... for the
 *     cross adapter allocation width"），第一趟之后只看两个大小。
 * 两趟都按同一规则判定，拒绝时照 RkgStdLogReject 写出字段与取值。只读入参、不建对象、不拿锁。 */
NTSTATUS APIENTRY RkgDxgkGetStandardAllocationDriverData(IN_CONST_HANDLE hAdapter,
                                                         INOUT_PDXGKARG_GETSTANDARDALLOCATIONDRIVERDATA pGetStandardAllocationDriverData)
{
  PGPU_DEVICE                              Dev = (PGPU_DEVICE)hAdapter;
  DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA *G = pGetStandardAllocationDriverData;
  RKG_STD_ALLOC_PRIV                       S;
  RKG_STD_IN                               In;
  RKG_STD_PLAN                             P;
  RKG_STD_PLAN                             R;                        // 第二趟缓冲过小时的拒绝原因

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_GETSTANDARDALLOCATIONDRIVERDATA);
  }
  if (G == NULL || G->pCreateStagingSurfaceData == NULL) {          // 联合体里四个指针同址
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(&In, sizeof(In));
  In.StdType = (ULONG)G->StandardAllocationType;
  switch (G->StandardAllocationType) {
  case D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE:
    In.Width = G->pCreateSharedPrimarySurfaceData->Width;
    In.Height = G->pCreateSharedPrimarySurfaceData->Height;
    In.Format = (ULONG)G->pCreateSharedPrimarySurfaceData->Format;
    In.RefreshNumerator = G->pCreateSharedPrimarySurfaceData->RefreshRate.Numerator;
    In.RefreshDenominator = G->pCreateSharedPrimarySurfaceData->RefreshRate.Denominator;
    break;
  case D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE:
    In.Width = G->pCreateShadowSurfaceData->Width;
    In.Height = G->pCreateShadowSurfaceData->Height;
    In.Format = (ULONG)G->pCreateShadowSurfaceData->Format;
    break;
  case D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE:
    In.Width = G->pCreateStagingSurfaceData->Width;
    In.Height = G->pCreateStagingSurfaceData->Height;
    In.Format = (ULONG)D3DDDIFMT_X8R8G8B8;
    break;
  case D3DKMDT_STANDARDALLOCATION_GDISURFACE:
    In.Width = G->pCreateGdiSurfaceData->Width;
    In.Height = G->pCreateGdiSurfaceData->Height;
    In.Format = (ULONG)G->pCreateGdiSurfaceData->Format;
    In.GdiType = (ULONG)G->pCreateGdiSurfaceData->Type;
    break;
  default:
    break;                                                            // 由 RkgStdPlan 返回 NOT_SUPPORTED 并写原因
  }
  In.Bpp = RkgStdBytesPerPixel((D3DDDIFORMAT)In.Format);
  (VOID)RkgStdPlan(&In, &P);                                          // 入参都在栈上，不会返回 0
  if (P.Result != RKG_STD_OK) {
    RkgStdLogReject(Dev, &In, &P, (BOOLEAN)(G->pAllocationPrivateDriverData == NULL));
    return (P.Result == RKG_STD_NOT_SUPPORTED) ? STATUS_NOT_SUPPORTED : STATUS_INVALID_PARAMETER;
  }
  // 第二趟先核对缓冲长度：这一格同时是调用方给的入参（系统把第一趟回的大小填回）。不足时一个字节都不写，
  // 也不改两个出参大小，调用方据此知道缓冲不够而不是拿到半份数据。
  if (G->pAllocationPrivateDriverData != NULL && G->AllocationPrivateDriverDataSize < (UINT)sizeof(S)) {
    R = P;                                                            // 受理结果不动，拒绝只换原因
    RkgStdReject(&R, RKG_STD_INVALID, "AllocationPrivateDriverDataSize", (uint64_t)G->AllocationPrivateDriverDataSize,
                 RkgStdWhyPrivTooSmall);
    RkgStdLogReject(Dev, &In, &R, FALSE);
    return STATUS_INVALID_PARAMETER;
  }
  G->AllocationPrivateDriverDataSize = (UINT)sizeof(S);
  G->ResourcePrivateDriverDataSize = 0;
  if (G->pAllocationPrivateDriverData == NULL) {
    return STATUS_SUCCESS;                                            // 第一趟只回大小，不动入参结构
  }
  RkgStdFillPriv(&In, &P, &S);
  switch (G->StandardAllocationType) {
  case D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE:  G->pCreateShadowSurfaceData->Pitch = S.Pitch;  break;
  case D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE: G->pCreateStagingSurfaceData->Pitch = S.Pitch; break;
  case D3DKMDT_STANDARDALLOCATION_GDISURFACE:     G->pCreateGdiSurfaceData->Pitch = S.Pitch;     break;
  default:                                        break;                // 主表面结构没有 Pitch
  }
  RtlCopyMemory(G->pAllocationPrivateDriverData, &S, sizeof(S));
  return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_OPENALLOCATION（首参 hDevice；PASSIVE）
 * 打开分配：hDevice → RKG_DEVICE；逐项用 DxgkCbAcquireHandleData（hObject = dxg 每设备
 * 句柄 DXGK_OPENALLOCATIONINFO.hAllocation、Type = DXGK_HANDLE_ALLOCATION、DeviceSpecific = 0）取回本驱动 CreateAllocation 回的
 * hAllocation（RKG_ALLOC*）→ 先拿设备侧引用、再 DxgkCbReleaseHandleData 还 dxgkrnl 的 rundown → 建设备侧对象 RKG_ALLOC_OPEN（持
 * RKG_ALLOC 一个引用）作 hDeviceSpecificAllocation。取不到 → STATUS_INVALID_PARAMETER（放掉本次已建的）。Flags.Create（"is being
 * created"，d3dkmddi.h DXGK_OPENALLOCATIONFLAGS）只记日志。
 * 不用 DxgkCbGetHandleData 的原因（dxgkrnl 10.0.26100.9444 反汇编）：它在句柄查到之后
 * 对 WDDM ≥ 2.0 的适配器（DXGADAPTER::IsDxgmms2）且 DXGGLOBAL 的 WDDM2 锁管理标志 ≠ 0（= 注册表 GraphicsDrivers\WDDM2LockManagement，缺省 1）
 * 记 triage "WDDM2 driver calls WDDM1.x DDI!" 并返回 NULL（DxgGetHandleDataCB）；上板回归中这条路径每次调用都返回 0xC000000D。
 * DxgkCbAcquireHandleData（DxgkAcquireHandleDataCB）查同一张进程句柄表、没有这道检查：Create 型 open
 * 时该项的类型（分配）与"待提交""可查"两个标志已由 HMGRTABLE::AllocHandle 置好，DXGALLOCATION 记录的驱动分配句柄已由
 * CreateDriverAllocations 写成本驱动的 hAllocation，返回的就是它；同时它持 DXGALLOCATION 的 rundown 并把
 * DXGALLOCATION* 写进 *pReleaseHandle，Release（Type 1）放这把 rundown（DxgkReleaseHandleDataCB），所以不得跨 DDI 持有。 */
NTSTATUS APIENTRY RkgDxgkOpenAllocation(IN_CONST_HANDLE hDevice, IN_CONST_PDXGKARG_OPENALLOCATION pOpenAllocation)
{
  PRKG_DEVICE                     D = RkgDeviceFromHandle(hDevice);
  const DXGKARG_OPENALLOCATION   *Args = pOpenAllocation;
  PGPU_DEVICE                     Dev;
  DXGKARGCB_GETHANDLEDATA         Q;
  NTSTATUS                        St = STATUS_SUCCESS;
  UINT                            i;
  UINT                            Built = 0;
  PRKG_PROCESS                    Process;

  if (D == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Dev = D->Dev;
  RkgDiagCountDdi(Dev, RKG_DDI_OPENALLOCATION);
  if (Args == NULL || (Args->NumAllocations != 0 && Args->pOpenAllocation == NULL)) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Dev->Iface.DxgkCbAcquireHandleData == NULL || Dev->Iface.DxgkCbReleaseHandleData == NULL) {
    GpuLog('E', "alloc: open on device %p: DxgkCbAcquireHandleData/DxgkCbReleaseHandleData not available (StartDevice not done?)",
           D);
    return STATUS_INVALID_PARAMETER;
  }
  Process = RkgAllocCallerProcess(Dev, D);

  for (i = 0; i < Args->NumAllocations; i++) {
    DXGK_OPENALLOCATIONINFO     *Info = &Args->pOpenAllocation[i];
    RKG_ALLOC_OPEN              *O;
    RKG_ALLOC                   *A;
    PVOID                        Priv;
    DXGKARG_RELEASE_HANDLE       Rel = NULL;     // Acquire 只在成功路径写它（= DXGALLOCATION*），失败时保持 NULL
    DXGKARGCB_RELEASEHANDLEDATA  RelArgs;
    LONG                         N;

    RtlZeroMemory(&Q, sizeof(Q));
    Q.hObject = Info->hAllocation;
    Q.Type = DXGK_HANDLE_ALLOCATION;
    Q.Flags.DeviceSpecific = 0;                      // 0 → DXGALLOCATION 记录的驱动分配句柄 = 本驱动 CreateAllocation 回的 hAllocation
    Priv = Dev->Iface.DxgkCbAcquireHandleData(&Q, &Rel);
    A = RkgAllocFromHandle(Dev, (HANDLE)Priv);
    if (A != NULL) {
      InterlockedIncrement(&A->Ref);                 // 设备侧引用（CloseAllocation 放）；在 dxgkrnl 的 rundown 还持有时拿
    }
    if (Rel != NULL) {
      RtlZeroMemory(&RelArgs, sizeof(RelArgs));
      RelArgs.ReleaseHandle = Rel;
      RelArgs.Type = DXGK_HANDLE_ALLOCATION;
      Dev->Iface.DxgkCbReleaseHandleData(RelArgs);   // 当场还：dxgkrnl 销毁该分配要等这把 rundown
    }
    if (A == NULL) {
      InterlockedIncrement(&Dev->Diag.AllocBadHandle);
      GpuLog('W', "alloc: open %u/%u on device %p: dxg handle 0x%x -> %p (acquire, release %p) is not ours: "
             "STATUS_INVALID_PARAMETER", i, Args->NumAllocations, D, (ULONG)Info->hAllocation, Priv, Rel);
      St = STATUS_INVALID_PARAMETER;
      break;
    }
    O = (RKG_ALLOC_OPEN *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*O), RKG_POOL_TAG);
    if (O == NULL) {
      GpuLog('W', "alloc: open %u/%u on device %p: out of memory", i, Args->NumAllocations, D);
      RkgAllocPut(A, "open out of memory");          // 还上面拿的设备侧引用（归零规则同文件头计数规则）
      St = STATUS_NO_MEMORY;
      break;
    }
    O->Magic = RKG_ALLOC_OPEN_MAGIC;
    O->Alloc = A;
    O->Device = D;
    O->hDxgAllocation = Info->hAllocation;
    Info->hDeviceSpecificAllocation = (HANDLE)O;
    Built = i + 1;
    // 共享分配的打开按本次 hDevice 的进程记，不按创建者
    N = RkgAllocCount(Dev, RkgAllocAcctProcess(RKG_ALLOC_COUNT_OPENED, NULL, Process), RKG_ALLOC_COUNT_OPENED);
    // 调用序列（Create → Open → … → Close → Destroy）核对
    GpuLog(N <= RKG_ALLOC_LOG_FIRST ? 'I' : 'D', "alloc %p (#%ld): open %u/%u on device %p (pid %p) as %p: dxg 0x%x, flags 0x%x%s, "
           "private %u bytes, ref %ld (opened %ld)", A, A->Seq, i, Args->NumAllocations, D, D->Pid, O, (ULONG)Info->hAllocation,
           Args->Flags.Value, Args->Flags.Create ? " (create)" : "", Info->PrivateDriverDataSize, A->Ref, N);
  }

  if (!NT_SUCCESS(St)) {
    while (Built > 0) {
      DXGK_OPENALLOCATIONINFO *Info = &Args->pOpenAllocation[--Built];
      RKG_ALLOC_OPEN          *O = RkgAllocOpenFromHandle(Info->hDeviceSpecificAllocation);

      Info->hDeviceSpecificAllocation = NULL;
      if (O != NULL) {
        RKG_ALLOC *A = O->Alloc;

        // 开/关计数仍平衡；与打开同一进程（本次 hDevice）
        RkgAllocCount(Dev, RkgAllocAcctProcess(RKG_ALLOC_COUNT_CLOSED, NULL, Process), RKG_ALLOC_COUNT_CLOSED);
        O->Magic = 0;
        ExFreePoolWithTag(O, RKG_POOL_TAG);
        RkgAllocPut(A, "open rollback");
      }
    }
    return (St == STATUS_NO_MEMORY) ? STATUS_NO_MEMORY : STATUS_INVALID_PARAMETER;
  }
  return STATUS_SUCCESS;
}

/* d3dkmddi.h 的 DXGKDDI_CLOSEALLOCATION（首参 hDevice；PASSIVE）
 * 关闭分配：逐个 pOpenHandleList（= OpenAllocation 回的 hDeviceSpecificAllocation）放
 * RKG_ALLOC_OPEN 及其持有的 RKG_ALLOC 引用；坏句柄记 'W' + Diag.AllocBadHandle、继续。恒返回 SUCCESS（参数为空除外）。 */
NTSTATUS APIENTRY RkgDxgkCloseAllocation(IN_CONST_HANDLE hDevice, IN_CONST_PDXGKARG_CLOSEALLOCATION pCloseAllocation)
{
  PRKG_DEVICE                     D = RkgDeviceFromHandle(hDevice);
  const DXGKARG_CLOSEALLOCATION  *Args = pCloseAllocation;
  PGPU_DEVICE                     Dev;
  UINT                            i;
  PRKG_PROCESS                    Process;

  if (D == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Dev = D->Dev;
  RkgDiagCountDdi(Dev, RKG_DDI_CLOSEALLOCATION);
  if (Args == NULL || (Args->NumAllocations != 0 && Args->pOpenHandleList == NULL)) {
    return STATUS_INVALID_PARAMETER;
  }
  Process = RkgAllocCallerProcess(Dev, D);
  for (i = 0; i < Args->NumAllocations; i++) {
    RKG_ALLOC_OPEN *O = RkgAllocOpenFromHandle(Args->pOpenHandleList[i]);
    RKG_ALLOC      *A;
    LONG            N;

    if (O == NULL) {
      InterlockedIncrement(&Dev->Diag.AllocBadHandle);
      GpuLog('W', "alloc: close %u/%u on device %p: unknown handle %p (ignored)", i, Args->NumAllocations, D,
             Args->pOpenHandleList[i]);
      continue;
    }
    A = O->Alloc;
    // 关闭记本次 hDevice 的进程，不按分配的创建者
    N = RkgAllocCount(Dev, RkgAllocAcctProcess(RKG_ALLOC_COUNT_CLOSED, NULL, Process), RKG_ALLOC_COUNT_CLOSED);
    GpuLog(N <= RKG_ALLOC_LOG_FIRST ? 'I' : 'D', "alloc %p (#%ld): close %u/%u on device %p as %p (opened on %p): ref %ld before "
           "(closed %ld)", A, A->Seq, i, Args->NumAllocations, D, O, O->Device, A->Ref, N);
    O->Magic = 0;
    ExFreePoolWithTag(O, RKG_POOL_TAG);
    RkgAllocPut(A, "close");
  }
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 4. 给分页引擎的查询与驻留簿记（wddmif.h 的分配查询与驻留簿记）
// =====================================================================================================================

// wddmif.h 的分配查询与驻留簿记。给分页引擎的分配查询：F_UNCACHED 与独占分配的核对（ExclusiveVmSeq）。不拿锁、不记日志、不计数。
// PASSIVE：会解引用非本驱动的内核指针，只许在 BuildPagingBuffer 生成记录时调（paging.c RkgPgBuildUpdate）。
_Use_decl_annotations_
BOOLEAN
RkgAllocQuery (PGPU_DEVICE Dev, HANDLE hAllocation, RKG_ALLOC_INFO *Info)
{
  RKG_ALLOC *A = RkgAllocFromHandle(Dev, hAllocation);

  RtlZeroMemory(Info, sizeof(*Info));
  if (A == NULL) {
    return FALSE;
  }
  Info->Size = A->Size;
  Info->ExclusiveVmSeq = A->ExclusiveVmSeq;
  Info->BoFlags = A->BoFlags;
  Info->PrivFlags = A->PrivFlags;
  Info->Resident = (BOOLEAN)(A->Resident != 0);
  Info->SegSet = A->SegSet;
  Info->Seq = A->Seq;
  return TRUE;
}

// wddmif.h 的分配查询与驻留簿记：簿记 RKG_ALLOC.Resident；驻留时记 ResSeg（系统给的段号）与 ResAddr（段内地址），供 0xE03 的 TestAlloc
// 字段、翻页与位块传输的快照用。不拿锁、不改硬件。扫描测试分配的段号与段内地址再留一份到设备头（0xE03 从设备读；
// 先写地址、后写段号）。PASSIVE：只许在 BuildPagingBuffer 内调（paging.c 的 NOTIFY_RESIDENCY 分支）。
_Use_decl_annotations_
BOOLEAN
RkgAllocNoteResidency (PGPU_DEVICE Dev, HANDLE hAllocation, BOOLEAN Resident, ULONG SegmentId, ULONG64 PhysicalAddress)
{
  RKG_ALLOC  *A;
  ULONG       Seg;
  LONG        N;
  static LONG BadSegSeen;

  if (Dev == NULL) {
    return FALSE;
  }
  A = RkgAllocFromHandle(Dev, hAllocation);
  if (A == NULL) {
    N = InterlockedIncrement(&Dev->Diag.AllocResidencyForeign);
    GpuLog(N <= RKG_ALLOC_LOG_FIRST ? 'W' : 'D', "alloc: notify_residency #%ld: handle %p is not ours (resident %u pa %llx)", N,
           hAllocation, (ULONG)Resident, PhysicalAddress);
    return FALSE;
  }
  // 段号取系统在驻留通知里给的 SegmentId。段号不在本分配的段集合里时（不应发生）照记系统给的值，
  // 第一次写原因行，之后只计数。
  // 发布次序：段号与段内地址先写，驻留位最后用 InterlockedExchange 写（完整屏障）。读方（RkgAllocQueryOpen）先以获取
  // 语义读驻留位，看到 1 时这一次的段号与地址已经可见，不会配上上一次的旧值。撤下时只清驻留位，段号与地址保留
  // "最近一次驻留"的值（字段的定义如此，0xE03 与位块传输的诊断按它写）。
  Seg = SegmentId;
  if (Resident && RkgSegSetHasSeg(A->SegSet, Seg) == 0u) {
    N = InterlockedIncrement(&BadSegSeen);
    GpuLog((N == 1) ? 'W' : 'D', "alloc %p (#%ld): notify_residency segment %u is not in the allocation's segment set 0x%x "
           "(pa %llx); recorded as given (n=%ld)", A, A->Seq, Seg, A->SegSet, PhysicalAddress, N);
  }
  if (Resident) {
    A->ResSeg = Seg;
    A->ResAddr = PhysicalAddress;
    if (A->PrivFlags & RKG_ALLOC_PRIV_F_SCANOUT_TEST) {
      // 0xE03 的测试分配字段。先写 64 位地址再写段号：读方看到段号非 0 时地址已经就绪
      InterlockedExchange64((volatile LONG64 *)&Dev->TestAllocAddr, (LONG64)PhysicalAddress);
      InterlockedExchange((volatile LONG *)&Dev->TestAllocSeg, (LONG)Seg);
    }
  }
  (VOID)InterlockedExchange(&A->Resident, Resident ? 1 : 0);   // 最后发布：见上面的发布次序
  N = InterlockedIncrement(Resident ? &Dev->Diag.AllocResidentOn : &Dev->Diag.AllocResidentOff);
  GpuLog(N <= RKG_ALLOC_LOG_FIRST ? 'I' : 'D', "alloc %p (#%ld): notify_residency resident %u pa %llx seg %u (#%ld)", A, A->Seq,
         (ULONG)Resident, PhysicalAddress, A->ResSeg, N);
  return TRUE;
}
