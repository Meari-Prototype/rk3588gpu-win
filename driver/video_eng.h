// video_eng.h：视频引擎描述与作业结构（VID-ENG-JOB）——vdec 一族（vdec.c、vid_resring.c、vid_mcore.c、vid_reset.c）与
//   八个单元文件（video_av1_hw.c、video_venc_hw.c、video_vdec1_hw.c、video_v121_hw.c、video_jpgd_hw.c、video_jpege_hw.c、
//   video_rga3_hw.c、video_iep2_hw.c）共用的类型：作业 RKG_VID_JOB、两组 IOMMU 的诊断读数 VID_MMU_SNAP、DPC 判定时
//   队首作业的值拷贝 VID_JOB_SEEN、页错误上报的值 VID_PF_SEEN、按引擎的日志行 VID_ENG_LOG 与引擎描述 RKG_VID_ENG_DESC；
//   十三个单元引擎的描述对象（RkgVidEngDesc<名>，定义在各自的单元文件，vdec.c 的指针表按引擎号排）；单元文件的适配
//   函数、日志表与描述块要调或引用的 vdec 一族入口。只给 vdec 一族、单元文件与主机单测包含，显示与核心文件不包含
//   本头；vdec 一族之间的原型在 vid_priv.h。
// 文档：VID-ENG-JOB、VID-ENG-RST、VID-MMU-PF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#pragma once

#include "rk3588gpu.h"
#include "video.h"           // 作业描述 RKG_VID_JOB_DESC、引擎队列 RKG_VID_JOB_ENG、写表 RKG_VID_SUB_PRIV、RKG_VID_MMU_FAULT、
                             //   RKG_VID_DEC_ERR 与 RKG_VID_ENG_SYS；RKG_CONTEXT 只有前置声明（作业只存指针，不解引用）
#include "video_rcb_calc.h"  // RKG_VID_RCB_WIN：引擎描述的 Rcb 字段（SRAM 行缓冲的窗口）；vdec1 的描述块另取 RkgVidRcbWinVdec1
#include "vidshadhold.h"     // RKG_VID_HELD_FMT_*：各单元描述块的 ShadFmt 取值（扣留哪一种影子页表）

// 一个作业。写表在提交入口一次拷进来：之后用户态改写输入缓冲不影响这个作业，也不再访问用户态缓冲。副本跟在结构后面
//   按本单元的长度分配（PRIV_SIZE：解码的两个单元 3088 字节、384 条，编码核 16408 字节、2048 条），一次分配同时给结构
//   与副本，释放仍然只有一处。
typedef struct _RKG_VID_JOB {
  LIST_ENTRY        Link;
  LIST_ENTRY        OrderLink;  // 节点上报表的链接（video.h 的 RKG_VID_MC_NODE.Order）：两引擎节点的作业受理时挂上，
                                //   按提交次序；从引擎队列移出之后仍挂在这里，直到被按序上报才释放。单引擎节点不用
  ULONG             Flags;      // RKG_VID_JOB_F_*
  UINT              FenceId;    // 提交栅栏号（上报完成时原样填）
  ULONG             Pid;        // 进程号（只进日志：虚拟机的全部进程在宿主上共用 vmmem 的进程号）
  ULONG64           VmSeq;      // 归属键：提交进程 VM 的 RKG_VM.Seq（全设备单调、不复用；进程销毁的清队列按它认作业）
  ULONG             Count;      // 写表条目数
  ULONG             IovaCount;  // 标了地址的条数（日志）
  ULONG             PrivSize;   // 写表副本的字节数（RkgVidSubPrivSize）；0 = 没有可读的写表
  ULONG             MaxEntries; // 本单元的条目上限（RkgVidSubMaxEntries）；读副本时按它截断
  ULONG64           ShadPa;     // 提交时该进程的影子目录物理地址（进程可能在完成之前销毁，到场再查不到）
  ULONG64           RootPa;     // 提交时该进程的 GPU 页表根（只为页错误的读回诊断；0 = 还不知道）
  ULONG64           ResvStart;  // 提交时该进程的内核预留区（页错误时判"这一段本应有没有映射"）
  ULONG64           ResvSize;
  ULONG64           T0;         // 启动时刻（GpuNowUs）；0 = 还没启动
  HANDLE            HProcess;   // 进程的 dxgk 句柄（页错误上报的 FaultedProcessHandle；提交时拷成值）
  struct _RKG_CONTEXT *Ctx;      // 日志与结果环归属（结果环同时核对环类别、VmSeq 与 RingSeq，不解引用该指针）；上报表按其查找绑定
  ULONG64           RingSeq;    // 提交时快照的所属上下文结果环序号（0 表示未挂结果环）
  ULONG64           UserSeq;    // 提交尾部包含的用户序号（编码 16408 B 与解码 3096 B 共用）；未包含时为 0
  uint32_t          FaultStatus;// DPC 判定页错误或总线错时记录的单元状态读数（清队列完成时写入解码结果环）
  uint32_t          FaultMmu;   // DPC 判定页错误或总线错时记录的 IOMMU 状态读数（RK IOMMU INT_STATUS，AV1 VSI 0x384）
  uint32_t          McReg;      // 1 = 已登记进节点上报表（两引擎节点受理的作业；单引擎节点为 0，走起点的直接上报路径）
  uint32_t          McEng;      // 分派选中的节点内引擎序（0 = 主引擎，1 = 第二引擎；上报表记它，绑定表也按它记）
  uint32_t          McState;    // 上报表里的结果栏（RKG_VID_MC_ST_*；NONE = 还没有完成判定）
  uint32_t          RcbSteps;   // 启动作业时换成 SRAM 窗口地址的笔数（补写行与累计计数用；0 = 一笔都不替换）
  uint32_t          HaveDecErr; // 1 = DPC 在 VidJobLock 内读到了解码核的出错状态字（VDPU381），下两项有效
  uint32_t          DecStreamErr;// 锁存的码流错误（RKGPU_VDEC_SERR_*，video_calc.h 的 RkgVidDecStreamErr）
  uint32_t          DecErrMbs;  // 锁存的出错宏块数（reg231）
  uint32_t          HaveEncSnap;// 1 = DPC 在 VidJobLock 内已锁存 EncSnap（避免出队清忙标志后与下一作业并发竞争）
  rkgpu_video_enc_result EncSnap;// DPC 锁内锁存的编码结果读数
  RKG_VID_SUB_PRIV *Priv;       // 写表副本（PrivSize 字节，内存跟在结构后面；头在偏移 0）；没有可读的写表时为 NULL
} RKG_VID_JOB;

// 两组 IOMMU 的诊断读数：STATUS、INT_RAWSTAT（不经屏蔽的中断状态）、INT_MASK 与 PAGE_FAULT_ADDR。作业启动、作业失败、
//   复位开始与复位完成各读一次写进日志，用来分清三种情况：IOMMU 停在页错误或停顿状态（STATUS 的 bit1、bit2）；有故障
//   而中断没有报上来（INT_RAWSTAT 非 0 而 INT_MASK 为 0）；IOMMU 空闲，问题在解码核。只读、不清源（清源归 ISR）。
//   视频不在运行或窗口没有映射时一笔都不读（读断电单元的窗口会挂总线），各项填 0xFFFFFFFF。调用点与写寄存器的
//   启动路径同一前提：下电链之前节点 1 上没有在飞的作业
//   DTE_ADDR 的读数给页错误的读回诊断与切换页目录之后的那一行用：与本作业写入的值比较，分清"寄存器里不是本作业的
//   目录"与"寄存器对、表或 TLB 不对"
typedef struct _VID_MMU_SNAP {
  uint32_t Status[RKG_VID_MMU_GROUPS];
  uint32_t Raw[RKG_VID_MMU_GROUPS];
  uint32_t Mask[RKG_VID_MMU_GROUPS];
  uint32_t Iova[RKG_VID_MMU_GROUPS];
  uint32_t Dte[RKG_VID_MMU_GROUPS];
} VID_MMU_SNAP;

// DPC 判定时队首作业的值拷贝：放锁之后另一个处理器的清队列可能释放作业，日志与页错误现场只用这份拷贝
typedef struct _VID_JOB_SEEN {
  UINT     FenceId;
  ULONG    Pid;
  PVOID    Ctx;
  HANDLE   HProcess;
  ULONG64  ResvStart;
  ULONG64  ResvSize;
  ULONG64  ShadPa;
  ULONG64  RootPa;
  ULONG64  T0;
  uint32_t Rcb;       // 1 = 作业带 RKG_VID_JOB_F_RCB（行缓冲地址已换到本核的 SRAM 窗口）：窗口内页错误的行按它改写
} VID_JOB_SEEN;

// 一次页错误上报要的值（复位工作项里从本引擎的字段拷出）
typedef struct _VID_PF_SEEN {
  UINT     Fence;
  ULONG    Iova;
  ULONG    Group;
  ULONG    Kind;
  ULONG    Write;
  HANDLE   Process;
  UINT     Node;
  LONG     Reported;
} VID_PF_SEEN;

// 作业路径上按引擎写的日志行。行文逐字沿用：探针与开发板判据按行首与关键片段找行（"vdec: job N start: pid "、
//   " failed ("、"vdec: page fault group "、"video: venc page fault group " 等），只有行文不同的部分放在这里，判定与
//   动作在 vdec.c 的公共函数里只有一份。可选的一项为 NULL 时不写那一行
typedef struct _VID_ENG_LOG {
  PCSTR  ShadWord;   // 拒绝启动一行里影子目录的写法："dir "（第 2 版的目录物理地址）或 "pta 0x"（VSI 的 PTA 页）
  // 作业开始、切换页目录失败、切换完成三行（前 RKG_VID_JOB_LOG_FIRST 次启动；失败行前 RKG_VID_SW_LOG_FIRST 次）
  VOID (*Start)(PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps);
  VOID (*SwFail)(PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails);
  VOID (*Switched)(PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw);
  // 错误位与硬件超时的失败行。Err 是解码核的出错状态字（描述有 DecErrSnap 时才非 NULL）
  VOID (*Fail)(PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
               const RKG_VID_DEC_ERR *Err);
  // 页错误：第一次判出故障的一行（可选）、没有在飞作业、地址不在影子范围、记录现场、复位期间到达（可选）、硬件看门狗
  //   结束作业（描述的 PfWaitEnd 为真时必有）、上报之后
  VOID (*PfHit)(PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault);
  VOID (*PfNoJob)(PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group);
  VOID (*PfRange)(PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart, ULONG64 ResvSize);
  VOID (*PfScene)(PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                  uint32_t Status, uint32_t PfStatus);
  VOID (*PfInReset)(PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group);
  VOID (*PfEnd)(PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group, ULONG Iova);
  VOID (*PfReport)(const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent);
  // 生命周期的五行：队列就绪（RkgVidJobInit）、上电时"等复位"标志清掉或保留（RkgVidRstInit，Cleared 为真是清掉）、
  //   复位工作项分配失败（RkgVidRstInit）与停止之后仍在排队（RkgVidRstDone）。vdec0 的行首是 "vdec:"，另两个引擎的行首
  //   是 "vdec: engine <n> (node <m>):"
  VOID (*QueueReady)(PGPU_DEVICE Dev, ULONG EngIx);
  VOID (*RstFlag)(PGPU_DEVICE Dev, ULONG EngIx, BOOLEAN Cleared);
  VOID (*RstWorkFail)(PGPU_DEVICE Dev, ULONG EngIx);
  VOID (*RstWorkKept)(PGPU_DEVICE Dev, ULONG EngIx, PVOID Work);
} VID_ENG_LOG;

// 引擎描述。每个视频引擎的固定参数与按引擎的操作。启动步骤、完成判定与失败作业的补写按作业描述 Job 执行（vdec0 是
//   video_calc.h 的 RkgVidJobVdec0，AV1 是 video_av1_calc.h 的 RkgVidJobAv1，编码核 0 是 video_venc_calc.h 的
//   RkgVidJobVenc），逐笔生成、判定与补写各只有一份（RkgVidJobStep、RkgVidJobJudge、RkgVidJobDumpLine）；切换页目录
//   是按引擎的执行体（vidEngVdec0Switch、vidEngAv1Switch、vidEngVencSwitch）。
//   Running 与 Window 只读 GPU_VIDEO 的对应字段：ISR 的门控用的是同一个"在运行"标志，启动前第一道判定也读它。
//   节点序不在描述里：节点序由设备的节点表按引擎号换算（vidJobNodeOf），同一个引擎在不同配置下可以是不同的节点序。
//   复位与下电（VID-ENG-RST）：一份复位体（vidRecoverRun）按 RkgVidRstActionsEng 的清单执行，按引擎不同的部分都在
//   描述里——单元复位、屏蔽补写、复位前后的 IOMMU 读数、日志的行首与原因名、单元的失效状态、扣留哪一种影子页表。
typedef struct _RKG_VID_ENG_DESC {
  ULONG            Unit;        // RKG_VID_SUB_UNIT_*：本引擎的提交私有数据必须写的单元号；0 = 没有描述
  ULONG      PwrUnit;           // 本引擎的单元（RKG_VID_UNIT_*）："在运行"标志与电源链状态都在 Dev->Vid->Unit[PwrUnit]
  volatile UCHAR *(*Window)(PGPU_DEVICE Dev);             // 单元窗口的映射（NULL = 没有）
  const RKG_VID_JOB_DESC *Job;                            // 作业描述：启动步骤、完成判定与补写都按它
  // 同一单元的第二份作业描述（可选，NULL = 只有 Job 一份）：单元状态 ClrCache 为 0 时用它。VDPU121 的两份只差清缓存
  //   那一笔（开关 VideoLegacyClrCache）；其余引擎没有第二份
  const RKG_VID_JOB_DESC *JobNoClr;
  uint32_t  (*SwitchDir)(PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out);
  // 单元复位（RKG_VID_RST_ACT_UNIT）：成功返回 STATUS_SUCCESS，并累加本引擎的软复位、硬复位计数。调用者持 CtlLock
  //   （整卡复位那一条不持，它持 HwGate 独占），PASSIVE
  NTSTATUS  (*UnitReset)(PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E);
  NTSTATUS  (*MaskOn)(PGPU_DEVICE Dev);                   // 复位之后补写 IOMMU 的 INT_MASK；NULL = 单元复位自己补写或没有屏蔽寄存器
  VOID      (*MmuSnap)(PGPU_DEVICE Dev, VID_MMU_SNAP *S); // 两组 IOMMU 的诊断读数；NULL = 没有第 2 版的两组（AV1）
  PCSTR      RstLine;           // 复位各行的行首（探针按它找行，逐字不改）
  // 复位原因的名字：错误位一档按引擎取，解码单元写 decoder error，编码核与 VEPU121 写 encoder error，RGA3 与 IEP2
  //   写 unit error；其余原因各引擎同名
  PCSTR    (*RstWhyName)(uint32_t Why);
  PCSTR    (*RstPurgeWhy)(uint32_t Why);                  // 复位时清队列那一行的原因段
  // 标失效之前要做的事（可选）：编码的下电链见失效就不再写编码窗口，只按"编码在运行"决定能否执行 PMU 与 CRU 的下电
  //   表，所以先屏蔽中断并清标志（RkgVidVencQuiesce）。vdec0 与 AV1 的下电链不看失效状态，照常屏蔽、清标志并下电
  VOID      (*Quiesce)(PGPU_DEVICE Dev);
  BOOLEAN    FailBreaks;        // TRUE = 单元复位失败一律标失效；FALSE = 单元复位自己按失败的种类决定标不标
  ULONG      IsrOff;            // 本单元"ISR 认领次数"计数在 GPU_VIDEO 里的偏移（复位完成行写它）
  ULONG      MmuCountOff;       // 页错误计数在 GPU_VIDEO 里的偏移（MmuSnap 非 NULL 时有效）：两组单元是 [组][种类]，
                                //   一组的单元只有 [种类]（组数由下面的 MmuGroups 给）
  // 本单元实有的 IOMMU 组数（1 或 2；0 = 没有第 2 版的 IOMMU，AV1 的 VSI）：复位完成行按它读页错误计数，只有一组的
  //   单元不会读出数组之外相邻成员的值。与 MmuSnap 的写法一致：一组的单元在读数里把第二组填 0xFFFFFFFF
  uint32_t   MmuGroups;
  uint32_t   ShadFmt;           // 本引擎访存用的影子页表：RKG_VID_HELD_FMT_V2（vdec0、编码核 0、vdec1 与编码核 1 共用）或 _VSI（AV1）
  // 页错误的读回诊断（复位工作项里、清队列之前）：第 2 版两组的走表（vdec0、编码核 0）或 VSI 三级表的走表（AV1）
  VOID      (*PfWalk)(PGPU_DEVICE Dev, uint32_t EngIx);
  PCSTR      LogWho;            // 读回诊断行的行首（"vdec:" 或 "video: venc"；探针按 "vdec: page fault group " 找失败行，这一行不含它）
  // 故障解码（DPC）：把 ISR 交来的 INT_STATUS（AV1 是 VSI 的 0x384）与 ISR 记下的那一组的 STATUS、故障地址解成
  //   RKG_VID_MMU_FAULT。Group 只对两组的单元有意义
  VOID      (*FaultDecode)(PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F);
  // 作业路径（提交、启动、DPC 判定、页错误、完成）按引擎不同的部分。公共函数只读这些字段与回调，不按引擎号分支
  ULONG      UserSeqOff;        // 写表副本里用户序号的字节偏移（结果环按它认作业）；0 = 本单元的写表不带用户序号
  BOOLEAN    JudgeAfterStart;   // TRUE = 启动位写出之前到达的位不判给在飞作业（编码核：0x020 在 0x028 之前写）
  BOOLEAN    PfMasked;          // TRUE = ISR 在页错误时把 IOMMU 中断屏蔽、不发"页错误已处理"：没有作业的页错误也要复位
  BOOLEAN    PfWaitEnd;         // TRUE = 页错误之后不立刻复位，作业执行到硬件看门狗或软件超时为止（编码核，照厂商）
  // 启动时窗口缺失（可选）：写原因行（前 RKG_VID_SW_LOG_FIRST 次）并回非 0 的原因，调用者因此不再补写写表；NULL = 不写行
  uint32_t  (*NoWindow)(PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails);
  VOID      (*DecErrSnap)(PGPU_DEVICE Dev, RKG_VID_DEC_ERR *E);   // 解码核的出错状态字（可选，vdec0）
  // 编码结果锁内快照（可选，VEPU121 四核与两个编码核）：DPC 在 VidJobLock 内、清在执行标志之前读取状态寄存器（VEPU121
  //   并同步收尾缓冲满状态；编码核在失败作业的同步软复位之前读）
  VOID      (*EncSnap)(PGPU_DEVICE Dev, RKG_VID_JOB *J, uint32_t Verdict, const uint32_t *IsrStatus);
  // 作业后补的软复位（可选）：作业描述的 RkgVidJobAfterReset 为 1 时，DPC 在判定完成之后、出队与启动下一个作业之前
  //   调用。调用者持本引擎的 VidJobLock（DISPATCH），本引擎的"在执行"仍为 1：入口只许写寄存器与有界的短轮询（几十微秒
  //   以内），不取别的锁、不等待、不分配。失败回非 STATUS_SUCCESS，调用者照常报完成并按引擎错误排复位。NULL = 不补
  NTSTATUS  (*JobSoftReset)(PGPU_DEVICE Dev);
  // 失败作业的同步软复位（可选，两个编码核）：判为失败或硬件超时、且 video_calc.h 的 RkgVidFailSoftRst 为 1 时，DPC 在
  //   出队与上报完成之前调用，约束与 JobSoftReset 相同（持 VidJobLock、DISPATCH、只写寄存器与几微秒的轮询）。成功时
  //   作业报失败之后直接推队列，不排复位工作项；失败时照没有这一入口的路径置"等复位"、报完成、排复位。NULL = 不做，
  //   失败作业一律由复位工作项复位
  NTSTATUS  (*FailSoftReset)(PGPU_DEVICE Dev);
  // 同步软复位成功之后丢掉本引擎残留的状态待处理位（可选，两个编码核；原因见 video_calc.h 的 RkgVidFailEnd）：
  //   DPC 持 VidJobLock 调用，只做一次原子交换与首次的一行日志。NULL = 不丢
  VOID      (*FailPendDrop)(PGPU_DEVICE Dev);
  // 结果环（可选，编码核）：上报完成之前写一项。Read 为真时读状态段；IsrStatus 是 DPC 取走的 ISR 读数，没有时为 NULL
  VOID      (*ResultPut)(PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read,
                         const uint32_t *IsrStatus);
  uint32_t  (*PfStatus)(PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F);   // 页错误行与事件的状态字段
  // 页错误读回诊断的目录现场：写进页目录寄存器的值与它此刻的读回（复位会改写它们，因此在 DPC 里读）
  VOID      (*PfDirRead)(PGPU_DEVICE Dev, const struct _RKG_VID_ENG_DESC *D, ULONG64 ShadPa, RKG_VID_JOB_ENG *E);
  const VID_ENG_LOG *Log;       // 作业路径上的日志行
  const RKG_VID_ENG_SYS *Sys;   // 系统接口日志里的写法（video_calc.h；ddi.c 经 RkgVidEngSys 取）
  // SRAM 行缓冲的窗口（video_rcb_calc.h）：作业带 RKG_VID_JOB_F_RCB 时，启动作业的每一笔按固定表把行缓冲地址换成这个
  //   窗口里的地址。窗口放在引擎描述里而不是作业描述里：vdec1 复用 vdec0 的作业描述，窗口跟随执行的核。
  //   NULL = 本单元没有 SRAM（AV1、两个编码核与其后加入的单元），作业一笔都不替换
  const RKG_VID_RCB_WIN *Rcb;
  // 节点表发布之前日志里写的节点序（vidJobNodeOf）：首次 StartDevice 的上电链与它的失败路径在 RkgVidNodesSet 之前就写
  //   复位与清队列的行，那时 vdec0 写节点 1、AV1 写节点 2、编码核 0 写节点 0，与节点表出现之前的日志逐字相同
  uint32_t   NodeEarly;
} RKG_VID_ENG_DESC;

// 切换页目录失败的原因行：前这么多次写整行，之后只计数（行尾的 n= 是累计次数）
#define RKG_VID_SW_LOG_FIRST   16

// VEPU121 四核"输出缓冲满"首次一行的按核计数：video_jpege_hw.c 的结果读回累加，vdec.c 的 RkgVidInflightReset 每次
//   启动设备清零（定义在 vdec.c）
extern volatile LONG RkgVidJpeBufFullCount[RKG_VID_JPEGE_CORES];

// 十三个单元引擎的描述对象，各在所属的单元文件里定义；vdec0 的描述是 vdec.c 的 static 对象。vdec.c 的指针表
//   vidEngDesc 按引擎号取它们的地址（引擎号与单元见 vid_ids.h）
extern const RKG_VID_ENG_DESC RkgVidEngDescAv1, RkgVidEngDescVenc0, RkgVidEngDescVdec1, RkgVidEngDescVenc1,
                              RkgVidEngDescV121, RkgVidEngDescJpgd, RkgVidEngDescJpege0, RkgVidEngDescJpege1,
                              RkgVidEngDescJpege2, RkgVidEngDescJpege3, RkgVidEngDescRga3_0, RkgVidEngDescRga3_1,
                              RkgVidEngDescIep2;

// ---- vdec 一族给单元文件的入口：适配函数、日志表与描述块调用或引用（共用的日志行、故障解码、清队列原因段、读回诊断
//      的目录现场与走表、解码结果环的写入、节点序换算）。定义处见各组的文件名；签名照定义抄
// vdec.c
VOID vidEngDecResultPut (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read,
                         const uint32_t *IsrStatus);
VOID vidEngIep2Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F);
VOID vidEngRga3FaultCore (PGPU_DEVICE Dev, uint32_t Core, uint32_t Ist, RKG_VID_MMU_FAULT *F);
uint32_t vidJobNodeOf (PGPU_DEVICE Dev, uint32_t EngIx);
VOID vidLogEngQueueReady (PGPU_DEVICE Dev, ULONG EngIx);
VOID vidLogEngRstFlag (PGPU_DEVICE Dev, ULONG EngIx, BOOLEAN Cleared);
VOID vidLogEngRstWorkFail (PGPU_DEVICE Dev, ULONG EngIx);
VOID vidLogEngRstWorkKept (PGPU_DEVICE Dev, ULONG EngIx, PVOID Work);
VOID vidLogVdec0PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault);
VOID vidLogVdec0PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group);
VOID vidLogVdec0PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group);
VOID vidLogVdec0PfRange (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart,
                         ULONG64 ResvSize);
VOID vidLogVdec0PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent);
VOID vidLogVdec0PfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                         uint32_t Status, uint32_t PfStatus);
VOID vidLogVencQueueReady (PGPU_DEVICE Dev, ULONG EngIx);
VOID vidPfDirV2 (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, ULONG64 ShadPa, RKG_VID_JOB_ENG *E);
VOID vidPfDirV2One (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, ULONG64 ShadPa, RKG_VID_JOB_ENG *E);
PCSTR vidProcRstPurgeWhy (uint32_t Why);
PCSTR vidRstPurgeWhy (uint32_t Why);
VOID vidSwCtx (RKG_VID_SEQ_CTX *C, PGPU_DEVICE Dev, ULONG Unit, uint32_t Core);
// vid_reset.c
VOID vidPfWalk (PGPU_DEVICE Dev, uint32_t EngIx);
VOID vidPfWalkVsi (PGPU_DEVICE Dev, uint32_t EngIx);
