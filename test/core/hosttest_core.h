// hosttest_core.h：主机自测 hosttest_core 各源文件共用的声明。
//   test/hosttest_core.c 是主文件：检查骨架（Check、Section 与分节小计）与 main，main 按固定顺序调用各节入口，
//   输出的节序与逐条 ok/FAIL 由它决定。各节的用例按子系统分在 test/core/test_*.c，每份单独编译，只改一份时
//   test/run-core.ps1 只重编这一份再链接。
//   本头文件只放跨源文件用到的东西：驱动头的包含、两个以上源文件共用的常量与类型、共用辅助函数与数据的
//   声明（定义在注明的源文件里）、各节入口的原型。只在一个源文件里用到的保持 static，留在那个文件里。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#ifndef HOSTTEST_CORE_H
#define HOSTTEST_CORE_H

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <stddef.h>
#include <malloc.h>

#include "rk3588gpu_uapi.h"    // 只用来核对本模块常量与接口契约的值一致
#include "mcupt.h"            // KMD-MEM-PT：页描述符属性模板与 AS_LOCKADDR 区域（全部地址空间共用）
#include "vamap.h"
#include "jobseq.h"
#include "surfdesc.h"          // KMD-MEM-ALLOC：header-only，RKG_SURF_PRIV 校验与 DXGI → D3DDDIFORMAT 转换
#include "stdalloc.h"          // 标准分配查询的尺寸、行距与受理判定（alloc.c 用同一份）
#include "gpuclk.h"            // KMD-PWR-CLK：header-only，GpuClockMHz 选频、PLL 解码、CPLL 核对、源/分频写入顺序
#include "regs.h"              // KMD-PWR-CLK：CLKSEL_CON158 写入值宏（只有 #define 与 CSF_C_ASSERT）
#include "logring.h"           // KMD-DIAG-KLOG：日志环的落盘阈值判断与 overwritten 记号行
#include "engreset.h"          // KMD-RCV-ENG：单引擎复位的判定、LastAbortedFenceId 与受害组
#include "suspack.h"           // 挂起请求的固件确认上限（RKG_CSG_SUSPEND_TIMEOUT_US）
#include "diaginfo.h"          // KMD-DIAG-ETW：CollectDiagnosticInfo 的分桶/说明字符串与数据块长度
#include "jobtimeout.h"        // KMD-RCV-DET：作业超时的续期判定与挂起恢复后的截止时间
#include "rk3588gpu_wddm.h"    // KMD-DIAG-DESC：Escape 信封的 ABI 受理规则（驱动入口用的是同一组函数）
#define RKG_DISP_CALC_PROTOTYPES   // dispout_calc.h 的纯函数原型段在主机侧也展开（本文件不再另写原型）
#include "dispout_calc.h"      // DSP-PRES-BLT：呈现 GPU 拷贝的一帧描述 RKG_DISP_PBLT_FRAME 与登记字段名（dispout_pblt.c 用同一份）
#include "vopmmu.h"            // vop_mmu 寄存器窗口的识别纯函数与寄存器偏移（vopmmu.c 用同一份）
#include "resvlink.h"          // KMD-MEM-PT：Level 2 / 3 更新时预留区链接位的判定（paging.c 用同一份）
#include "pgcoh.h"             // KMD-MEM-PT cohflush：诊断开关 CohFlushOnMap 的选页判定（paging.c 用同一份）
#include "pwrsave.h"           // KMD-HIB-GSUSP、KMD-HIB-WARM：逐槽判定、引擎挂起 / 恢复、D3 选路、D0 温重启、段保留标志（group.c、engine.c、device.c、qai.c 用同一份）
#include "hwq.h"               // KMD-HWS-VER：硬件调度开关的归一、特性握手的判定、节点元数据的三个位（ddi.c、device.c 用同一份）
                               // KMD-HWS-HWQ：硬件上下文与硬件队列的参数判定、队列号分配（hwq.c 用同一份）
#include "ddilevel.h"          // KMD-LC-UPG：接口级别 27/29/30/31/32 → 接口版本、WDDMVersion、名字（ddi.c、qai.c、device.c 用同一份）
#include "bstor.h"             // KMD-MEM-BSTOR：共享后备存储的建分配判定与地址检查（bstor_calc.c 提供实体）
#include "cpuev.h"             // KMD-UAPI-CPUEV：内核态 CPU 事件的建对象判定（cpuev_calc.c 提供实体）
#include "feature.h"           // KMD-LC-UPG：3.2 特性表与两种查询的判定（feature.c 用同一份，feature_calc.c 提供实体）
#include "dispout_hwfq.h"      // KMD-LC-UPG：特性表第 1 号的报支持条件（开关 HwFlipQueue 与 RKG_HWFQ_READY）
#include "histbuf.h"           // KMD-DIAG-PERF histbuf：类型 10 的出参与格式化拷贝（qai.c、ddi.c 用同一份）
#include "fwpath.h"            // INS-PKG-FW：RkgFwPathSame / RkgFwPathSibling（driver/fw.c 用同一份）
#include "csffw.h"             // H34 fwreload：主机侧镜像副本能否重装固件（driver/fw.c 的 GpuFwLoadFromImageCopy 用同一份）
#include "qiname.h"            // DSP-PROT-OPM：QueryInterface 的接口名表（ddi.c 用同一份）
#include "vmpolicy.h"          // VRT-KPV-CAPS、VRT-KPV-PROC：半虚拟化开关 GpuPv 的归一、进程标志的分类、进程名截断、三处观测"该不该记"，以及虚拟机进程的管理员位与按映像名映射的跳过（device.c、qai.c、paging.c、ddi.c 用同一份）
#include "gpuload.h"           // KMD-PWR-DVFS：负载统计的忙 / 闲累计与取样（submit.c、iface.c 用同一份）
#include "diagrep.h"           // KMD-DIAG-DREP：诊断报告的支持表与 Control 的受理判定（diagrep.c 用同一份）
#include "dispdiag.h"          // KMD-DIAG-DDIAG：显示诊断接口的版本与大小判定（dispout_diag.c 用同一份）
#include "gpudvfs.h"           // KMD-PWR-DVFS：按负载选档、上限档与温控上限档的夹取（device.c 的选档线程用同一份）
#include "gputhermal.h"        // KMD-PWR-THERM：TSADC 码值换算与温度上限档升降（device.c 的选档线程用同一份）
#include "video_calc.h"        // INS-ACPI-MVID vid-window：视频窗口的识别（device.c 用同一份）
#include "vidshadhold.h"       // VID-MMU-SHAD hold：影子页表扣留链（vmmu.c 用同一份）
#include "video_av1_calc.h"    // INS-ACPI-MVID vid-window：AV1 两块窗口的识别（device.c 用同一份）
#include "video_venc_calc.h"   // INS-ACPI-MVID venc-window：编码核 0/1 四块窗口的识别（device.c 用同一份）
#include "video_vdec1_calc.h"  // VID-PLAT-PWR vdec1：vdec1 的快照、两项判定与四张步骤表（video_vdec1_hw.c 用同一份）
#include "video_v121_calc.h"   // VID-PLAT-PWR v121：VDPU121 的快照、两项判定、上下电表、复位表与一组 IOMMU 的 Bank
#include "video_jpgd_calc.h"   // VID-PLAT-PWR jpgd：rkjpegd 的快照、两项判定、产品号、上下电表、复位表与一组 IOMMU 的 Bank
#include "video_jpege_calc.h"  // VID-PLAT-PWR jpe：VEPU121 四核的按核号表、快照、两项判定、上下电表、复位表与四组 IOMMU 的 Bank
#include "video_rga3_calc.h"   // VID-PLAT-PWR rga3：RGA3 两核的按核号表、快照、两项判定、五张上下电表、复位表与两组 IOMMU 的 Bank
#include "video_iep2_calc.h"   // VID-PLAT-PWR iep2：IEP2 的快照、两项判定、上下电表、软复位与 CRU 复位表、中断与一组 IOMMU 的 Bank
#include "video_vsi_calc.h"    // VID-MMU-VSI：AV1 的 Verisilicon IOMMU 1.2 的编码与步骤表（video_av1_hw.c 用同一份）
#include "video_rcb_calc.h"    // VID-MMU-RCB：SRAM 行缓冲的两个窗口、固定表、放置与替换（vmmu.c、vdec.c 用同一份）
#include "video_mcore_calc.h"  // VID-ENG-MCORE：两核调度的分派与上报表（vdec.c 与 vid_mcore.c 的提交与完成路径用同一份）
#include "video_rtpm_calc.h"   // VID-PLAT-RTPM comp：运行时电源的开关换算、组件表、切换与空闲判定、F 状态与 GUID
#include "gpu_rtpm_calc.h"     // KMD-PWR-RTPM：整个 GPU 运行时电源的取值、组件 0 的报告与请求入参、切换判定（gpu_rtpm.c、qai.c 用同一份）
#include "wddmif.h"            // KMD-RCV-PF：上报给系统的 fence 号的单调性判定（ddi.c、submit.c 用同一份）
#include "mmuwait.h"           // KMD-MEM-VM：AS 命令的等待、MMU 无响应标记、分页包压到复位之后、用户 AS 停用的次序（vm.c、paging.c 用同一份）
#include "vmgate.h"            // KMD-MEM-VM：地址空间操作能否写硬件、能否当场放页（vm.c 用同一份）
#include "etw.h"               // VID-PLAT-DIAG etw：三个视频事件的字段填写（etw.c 的 RkgEtwVideo* 用同一份纯函数）
#include "escape_calc.h"       // KMD-DIAG-DESC calc 与 escape-policy：0xE03 追加块的容量判定、日志去重表、0xE05 的端口号、
                             // 管理级码的放行判定与物理地址读写开关（escape.c、qai.c、device.c 用同一份）
#include "startleft.h"         // 启动时残留状态恢复的复位后核对（device.c GpuLeftoverCheckLocked 用同一份）

typedef struct _VID_SNAP_IN {
  uint32_t Req, Ack, Idle, Pwr, Status, MemPwr, Chain, MemStatus, Repair;
  uint32_t Sel89, Sel90, Sel91, Sel98, Sel99;
  uint32_t Gate40, Gate44, Gate45, Rst40, Rst44;
  uint32_t GpllCon0, GpllCon1, GpllCon2, ModeCon0;
} VID_SNAP_IN;

#define VID_SIM_JOURNAL 96u                      // 一例的写数最多 28（上电 18 + 整条下电回退 10）；整卡复位的次序一例要
                                                 //   记三个单元共 72 笔（vdec0 硬复位 13、编码复位 26 加两笔屏蔽、AV1 复位 4）

typedef struct _VID_SIM_WR { uint8_t Space; uint32_t Off; uint32_t Val; } VID_SIM_WR;

// 模拟的 PMU、CRU 与 vdec0 窗口寄存器空间、写日志与故障注入
typedef struct _VID_SIM {
  uint32_t Pmu[0x400u / 4u];
  uint32_t Cru[0x1000u / 4u];
  uint32_t Vd[0x800u / 4u];        // vdec0 窗口的 0x800 字节（两组 IOMMU 在 +0x700 与 +0x740）
  uint32_t Av1[0x800u / 4u];       // AV1 解码器窗口的 0x800 字节（swreg0 在 0x000、swreg1 在 0x004，上电链用例读写）
  uint32_t Vsi[0x600u / 4u];       // AV1 的 VSI IOMMU 窗口的 0x600 字节（打开与关闭分页的用例）
  uint32_t Vec[0x100u / 4u];       // 编码核窗口的 0x100 字节（软复位用到的 0x000、0x014、0x024、0x028、0x02C）
  uint32_t VecMmu[0x80u / 4u];     // 编码核的 IOMMU 组窗口 0x80 字节（组 0 在 +0x00、组 1 在 +0x40）
  uint32_t Vd1[0x800u / 4u];       // vdec1 窗口的 0x800 字节（软复位用例读写 0x12C 与 0x480）
  uint32_t V121[0x1000u / 4u];     // VDPU121 窗口的 0x1000 字节（解码段 0x4DC/0x4E4/0x4E8 与 IOMMU 0x800）
  uint32_t Jpg[0x500u / 4u];       // rkjpegd 窗口的 0x500 字节（0x004 与 0x008 两个寄存器、IOMMU 组在 +0x480）
  uint32_t Jpe[4][0x1000u / 4u];   // VEPU121 四个核的窗口各 0x1000 字节（0x0D4、0x19C、0x1A0、0x1B4、0xC10 与 IOMMU 0x800）
  uint32_t Rga3[2][0x1000u / 4u];  // RGA3 两个核的窗口各 0x1000 字节（系统段的中断开关与后续小单的窗口、IOMMU 0xF00）
  uint32_t Iep[0x1000u / 4u];      // IEP2 窗口的 0x1000 字节（软复位的 0x004、0x014 与一组 IOMMU 0x800）
  uint32_t CruEn;                  // 1 = CRU 的写按高 16 位写使能只改那几位；0 = 整半字覆盖（起点用例的写法）
  VID_SIM_WR J[VID_SIM_JOURNAL];
  uint32_t NWr;
  uint32_t Notify;                 // 写前通知次数（执行器按回调的 BeforeMask 调用）
  uint32_t NotifyPos[8];           // 每次写前通知时已完成的写数（前 8 次；核对"通知在写之前"）
  uint32_t Delay1;                 // 1 µs 延时次数（轮询点之间）
  uint32_t Delay5;                 // 5 µs 延时次数（复位的拉住与撤销之间、软复位之后）
  uint32_t Delay20;                // 20 µs 延时次数（内存复位，每域一次）
  uint32_t CorruptWr;              // 第 N 笔写（从 1 起）按 CorruptXor 翻转；0 = 不注入
  uint32_t CorruptXor;             // 注入的翻转掩码（0 = 1：翻转 bit0，即写使能内的最低位）
  uint32_t FrSpace;                // 冻结：读该组该偏移返回 FrVal，共 FrLeft 次
  uint32_t FrOff;
  uint32_t FrVal;
  uint32_t FrLeft;
  uint32_t FrSkip;                 // 冻结从第 FrSkip + 1 次匹配的读起生效（0 = 立刻生效）
  uint32_t DteGate;                // 1 = 分页打开且不在停顿中时写 DTE_ADDR 不生效（切换页目录用例的设想硬件行为）
  uint32_t DteDropped;             // 按上一条丢掉的 DTE_ADDR 写数
  uint32_t IepReads;               // IEP2 窗口的读数（经 VidSimRd 的 RKG_VID_SP_IEP2 读；快照直读不计）：探测体
                                   //   用例核"模式 0 不读窗口、模式 1 的 D 行在窗口读之前"
} VID_SIM;

// 期望的写序列一行：设计步号 + space/offset/value
typedef struct _VID_WR_EXP {
  uint8_t No;
  uint8_t Space;
  uint32_t Off;
  uint32_t Val;
} VID_WR_EXP;

// 主机单测的单元号：video.h（内核头）的 RKG_VID_UNIT_JPEGE0～3 是 7～10、RKG_VID_UNIT_RGA3_0～1 是 11、12，本文件
//   不包含 video.h（同 VDPU121、rkjpegd 的既有做法），按这些值核对按核表与描述要接的数据
#define VID_JPEGE_UNIT0 7u
#define VID_JPEGE_UNIT3 10u
#define VID_RGA3_UNIT0 11u
#define VID_RGA3_UNIT1 12u

// 编码核 0x000 的两个无效读数与一个任意非零读数（任意非零值：编码核还没有在开发板上过电，判据只排除 0 与全 1）
#define VID_VENC_CHAIN_HWID   0x00005801u

#define VID_JPEGEC_DTE    0x00010000u   // 设想值：4 KiB 对齐的设备级空页目录地址
#define VID_JPEGEC_REF(U) (1u << (U))   // 公共段与低速段掩码里一个单元的位（video.h 的 RKG_VID_VDPU_REF 同一写法）
#define VID_JPEGEC_PWRCHK 2u            // 注入"能否为核 n 上电"的拒绝时停在的阶段
#define VID_JPEGEC_ACCCHK 6u            // 注入"能否访问核 n"的拒绝时停在的阶段
#define VID_JPEGEC_GUARD  7u            // 通路核对读到全 1 时停在的阶段
#define VID_JPEGEC_SKIP   0xF0u         // 资源表的视频中断不够（没有 VEPU121 的八路）时链整条不执行

#define SHAD_MOCK_PAGES   8u
#define SHAD_MOCK_TABLES  6u
#define SHAD_DIR_PA       0x91000000ull
#define SHAD_RESV_START   0x200000ull
#define SHAD_RESV_SIZE    0x10000000ull          // 256 MiB：与 RKG_RESV_SIZE 同值


// ---- 共用的辅助函数与数据，定义在 hosttest_core.c -------------------------------------------------------------------
void Check (int Ok, const char *Fmt, ...);
void Section (const char *Name);
uint32_t WLen (const wchar_t *S);

// ---- 共用的辅助函数与数据，定义在 test_vid_pwr.c --------------------------------------------------------------------
void VidFill (RKG_DISP_RES *R, uint32_t I, uint32_t Type, uint64_t Pa, uint32_t Len);
void VidFillJpegeCrs (RKG_DISP_RES *R);
void VidFillRga3Crs (RKG_DISP_RES *R);
extern const VID_SNAP_IN VidSnapColdPmuLxCru;
extern const VID_SNAP_IN VidSnapWinRunning;
void VidSimInit (VID_SIM *S, const VID_SNAP_IN *In);
uint32_t VidSimRd (void *Ctx, uint32_t Space, uint32_t Off);
void VidSimMmuCmd (uint32_t *Regs, uint32_t Words, uint32_t Off, uint32_t Val);
void VidSimWr (void *Ctx, uint32_t Space, uint32_t Off, uint32_t Val);
void VidSimDelayUs (void *Ctx, uint32_t Us);
void VidSimNotify (void *Ctx, const RKG_VID_SEQ_STEP *Step);
extern const RKG_VID_SEQ_CB VidSimCb;
void VidSimFreezeN (VID_SIM *S, uint32_t Space, uint32_t Off, uint32_t Val, uint32_t FrLeft);
void VidSimFreeze (VID_SIM *S, uint32_t Space, uint32_t Off, uint32_t Val);
int VidWrIs (const VID_SIM *S, uint32_t I, uint32_t Space, uint32_t Off, uint32_t Val);
void VidSimSnap (const VID_SIM *S, RKG_VID_SNAP *Out);
extern const VID_WR_EXP VidDownWr[10];
void VidCheckWr (const VID_SIM *S, uint32_t From, const VID_WR_EXP *Exp, uint32_t Count, const char *What);
extern const VID_WR_EXP VidAv1UpWr0[5];
extern const VID_WR_EXP VidAv1DownWr[3];
extern const VID_WR_EXP VidAv1RstWr[4];
int VidAv1Init (VID_SIM *S);
void VidAv1SimSnap (const VID_SIM *S, RKG_VID_AV1_SNAP *Out);
void VidVdec1SimSnap (const VID_SIM *S, RKG_VID_VDEC1_SNAP *Out);
void VidVencBoardIn (RKG_VID_VENC_SNAP *S);
void VidVencSimInit (VID_SIM *S, const RKG_VID_VENC_SNAP *In);
void VidVencSimSnap (const VID_SIM *S, RKG_VID_VENC_SNAP *Out);
extern const VID_WR_EXP VidVencUp0Wr[6];
extern const VID_WR_EXP VidVencUp1Wr[6];
extern const VID_WR_EXP VidVencDown0Wr[3];
extern const VID_WR_EXP VidVencDown1Wr[3];

// ---- 共用的辅助函数与数据，定义在 test_vid_unit.c -------------------------------------------------------------------
extern const RKG_VID_SEQ_CB VidSimCbCru;
void VidSimFreezeSkip (VID_SIM *S, uint32_t Space, uint32_t Off, uint32_t Val, uint32_t FrSkip);
void VidV121Snap (const VID_SIM *S, RKG_VID_V121_SNAP *Out);
void VidJpgdSnap (const VID_SIM *S, RKG_VID_JPGD_SNAP *Out);
void VidJpeSnap (const VID_SIM *S, RKG_VID_JPE_SNAP *Out);
void VidRga3Snap (const VID_SIM *S, RKG_VID_RGA3_SNAP *Out);
void VidRga3SimInit (VID_SIM *S, const RKG_VID_RGA3_SNAP *In);
void VidIep2Snap (const VID_SIM *S, RKG_VID_IEP2_SNAP *Out);
void VidIep2SimInit (VID_SIM *S, const VID_SNAP_IN *In);

// ---- 共用的辅助函数与数据，定义在 test_vid_chain.c ------------------------------------------------------------------
int VidJpeChainInitWin (VID_SIM *S);

// ---- 共用的辅助函数与数据，定义在 test_vid_mmu.c --------------------------------------------------------------------
extern RKG_VID_SHAD ShadS;
extern uint32_t ShadPgUsed;
void ShadReset (void);
uint64_t ShadPage (uint64_t Pa);

// ---- 共用的辅助函数与数据，定义在 test_vid_node.c -------------------------------------------------------------------
extern RKG_VID_NODE_TABLE g_vidNodes;

// ---- 共用的辅助函数与数据，定义在 test_vid_sched.c ------------------------------------------------------------------
uint32_t RtpmLe16 (const uint8_t *B);
uint32_t RtpmLe32 (const uint8_t *B);

// ---- 各节入口（hosttest_core.c 的 main 调用；按所在源文件分组，组内按 main 的调用顺序） -----------------------------
// hosttest_core.c
void TestDispOnce (void);
// test_mem.c
void TestPgtable (void);
void TestPtVerify (void);
void TestIrqTestTrigger (void);
void TestIrqTestMask (void);
void TestMcuReadRange (void);
void TestStartLeft (void);
void TestVamap (void);
void TestSurfdesc (void);
void TestAllocAcct (void);
void TestResvLink (void);
void TestPgCohFlushPick (void);
void TestResvGroup (void);
void TestResvUnlinkOrder (void);
void TestResvSwapGate (void);
void TestDmaFaultReport (void);
void TestMmuWait (void);
void TestVmHwGate (void);
void TestMmuAsDisable (void);
void TestAllocPriority (void);
void TestBstor (void);
void TestAllocCpuVis (void);
void TestAllocCached (void);
void TestVopMmuWindow (void);
void TestVopMmuPlan (void);
void TestVopMmuSeq (void);
void TestVopMmuAperture (void);
void TestVopMmuSelf (void);
void TestVopMmuBs (void);
void TestVopMmuLifecycle (void);
void TestVopMmuStopAndUnmap (void);
void TestSysSegBudgetFlags (void);
void TestStdAlloc (void);
// test_present.c
void TestPresent (void);
void TestBlt (void);
void TestPBlt (void);
void TestSubmitClass (void);
void TestAllocSeg (void);
void TestApertureSeg (void);
void TestAperturePte (void);
void TestFlipAlloc (void);
void TestFlipTrace (void);
// test_sched.c
void TestJobseq (void);
void TestEngreset (void);
void TestJobtimeout (void);
void TestHwSch (void);
void TestHwQueues (void);
void TestHwqSubmit (void);
void TestHwqReport (void);
void TestHwqBands (void);
void TestHwqSuspend (void);
void TestHwqEngineReset (void);
void TestHwqKernelFence (void);
void TestHwqSchedLog (void);
void TestHwqDdiContract (void);
void TestHwqContextQueues (void);
void TestMidSuspendWait (void);
void TestHwsSuspendReport (void);
void TestHwqReorder (void);
void TestHwqSysRunPlan (void);
void TestHwqJobOwner (void);
void TestSchedNoFileIo (void);
void TestFenceReportOrder (void);
void TestSuspendReorderTimeout (void);
// test_pwr.c
void TestGpuclk (void);
void TestPwrsave (void);
void TestPsEngine (void);
void TestPsWarm (void);
void TestPsResume (void);
void TestPsSegFlags (void);
void TestPsCycle (void);
void TestPsEntry (void);
void TestColdLost (void);
void TestGpuclkRuntime (void);
void TestGpuLoad (void);
void TestGpuClockEnvelope (void);
void TestGpuDvfs (void);
void TestGpuThermal (void);
void TestDispRtpmComp (void);
void TestDispRtpmHook (void);
void TestGpuRtpmCalc (void);
void TestGpuRtpmPlan (void);
void TestGpuRtpmComp (void);
void TestGpuRtpmIdle (void);
void TestGpuRtpmGate (void);
// test_ddi.c
void TestLogring (void);
void TestDiaginfo (void);
void TestEscAbi (void);
void TestPresentDurationQuery (void);
void TestDdiVersion (void);
void TestDdiLevel (void);
void TestNewDdiSlots (void);
void TestCpuev (void);
void TestQaiNewTypes (void);
void TestQaiContextlessPresent (void);
void TestQaiCrossAdapterResource (void);
void TestFeatureInterface (void);
void TestFeatureProbe (void);
void TestFwPath (void);
void TestFwReload (void);
void TestQiname (void);
void TestGpuPv (void);
void TestVmProcess (void);
void TestVmData (void);
void TestEscapePolicy (void);
void TestSecureVm (void);
void TestSubmitPriv (void);
void TestFaultAttr (void);
void TestErCulpritAttr (void);
void TestAttrText (void);
void TestVmCleanup (void);
void TestVmLifetime (void);
void TestQaiVersionBytes (void);
void TestHwcCounters (void);
void TestDevQueryLayout (void);
void TestEscCalc (void);
void TestEscPolicy (void);
void TestTimebase (void);
void TestHistBuf (void);
void TestDiagrep (void);
void TestDispDiagIface (void);
// test_vid_pwr.c
void TestVidWindow (void);
void TestVidVencWindow (void);
void TestVidPower (void);
void TestVidSeq (void);
void TestVidVdpu (void);
void TestVidAv1 (void);
void TestVidVdec1 (void);
void TestVidVdec1RstPlan (void);
void TestVidVenc (void);
void TestVidSwitch (void);
// test_vid_unit.c
void TestVidUnitShared (void);
// test_vid_chain.c
void TestVidVencProbe (void);
void TestVidVencChain (void);
void TestVidVenc1Chain (void);
void TestVidAv1Probe (void);
void TestVidAv1Chain (void);
void TestVidVdec1Chain (void);
void TestVidV121Chain (void);
void TestVidJpgdChain (void);
void TestVidJpegeChain (void);
void TestVidRga3Chain (void);
void TestVidIep2Chain (void);
// test_vid_mmu.c
void TestVidVencRst (void);
void TestVidVsi (void);
void TestVidJpgdIrq (void);
void TestVidAv1Irq (void);
void TestVidVencIrq (void);
void TestVidAv1Rst (void);
void TestVidMmu (void);
void TestVidRst (void);
void TestVidJobTmo (void);
void TestVidJobTmoClamp (void);
void TestVidIrq (void);
void TestVidShad (void);
void TestVidShadHold (void);
void TestVidPf (void);
// test_vid_diag.c
void TestVidDiag (void);
void TestVidState (void);
void TestVidDiagEtw (void);
// test_vid_valid.c
void TestVidValid (void);
void TestVidValidVenc (void);
void TestVidWtab (void);
void TestVidValidLegacy (void);
void TestVidValidJpege (void);
void TestVidValidRga3 (void);
void TestVidValidIep2 (void);
void TestVidRejField (void);
void TestVidSfmt (void);
void TestVidRcb (void);
// test_vid_node.c
void TestVidNode (void);
void TestVidNodeVenc (void);
void TestVidNodeEngSlots (void);
void TestVidNodeMcore (void);
void TestVidNodeJpgd (void);
void TestVidNodeJpege (void);
void TestVidNodeRga3 (void);
// test_vid_job.c
void TestVidEnc1 (void);
void TestVidJob (void);
void TestVidJobUserStart (void);
void TestVidJobVdp121 (void);
void TestVidJobJpgd (void);
void TestVidJobJpege (void);
void TestVidIep2Eng (void);
void TestVidEncResult (void);
void TestVidDecResult (void);
void TestVidIepResult (void);
// test_vid_sched.c
void TestVidEngineReset (void);
void TestVidPreemptPlan (void);
void TestVidMcore (void);
void TestVidRtpmComp (void);
void TestVidRtpmNode (void);
void TestVidRtpmFState (void);
void TestVidRtpmIdle (void);

#endif  // HOSTTEST_CORE_H
