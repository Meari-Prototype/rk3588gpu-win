// vdec.c：视频单元的作业执行与完成（VID-ENG-JOB）——按引擎的提交分流、校验、队列、启动作业、完成判定与抢占应答。
//   视频单元没有命令处理器：一次作业就是一张寄存器写表（解码节点 RKG_VID_SUB_PRIV，3088 字节；编码节点
//   RKG_VID_SUB_ENC_PRIV，16400 字节的写表加 8 字节的用户序号），由内核直接写寄存器启动。
//   引擎描述表（vidEngDesc）给每个视频引擎（0 = vdec0 / 节点 1，1 = AV1 / 节点 2，2 = 编码核 0 / 节点 3，
//   3 = vdec1 / 节点 1 的第二引擎，4 = 编码核 1 / 编码节点的第二引擎）的单元号、
//   "在运行"标志、窗口、作业描述（启动步骤、完成判定与补写的数据，video_calc.h 的 RKG_VID_JOB_DESC）与切换页目录的
//   执行体（vidEngVdec0Switch、vidEngAv1Switch、vidEngVencSwitch、vidEngVdec1Switch、vidEngVenc1Switch）。第二引擎与
//   它的主引擎是同一 IP（vdec1 与 vdec0 是 VDPU381，编码核 1 与编码核 0 是 VEPU580）：作业描述用主引擎的那一份
//   （窗口由引擎描述给），切换表也是主引擎的那张、组表换第二引擎的。
//   启动分两段。先切换本引擎的页目录（vdec0 与编码核 0 是 video_calc.h 的 RkgVidMmuSwitchRun / 同一个带组基址的入口：
//   分页打开时进入停顿，在停顿中写 DTE_ADDR、读回核对 [31:4]、清整表 TLB，再退出停顿；AV1 是 VSI 的 RkgVidVsiSwitch：
//   先关闭分页，写本进程的 PTA 页地址后重新打开分页、刷 TLB、读回分页已打开）；失败时不写启动位，作业按失败完成并写
//   一行原因。第二段 vdec0 是 0x02C ← 0x01000062 → 0x380 ← 0（清上一个作业留下的状态位）→ 三笔 cache 尺寸 0x13 → 三笔清
//   cache 1 → 用户条目 → 内存屏障 → 0x028 ← 1；AV1 是 swreg1 ← 0 → 各地址的高半寄存器 ← 0 → 用户条目 → 内存屏障 →
//   swreg1 ← bit0；编码核 0 是 0x014 ← 2 → 5 µs → 0x014 ← 0 → 0x5300 ← 2 → 0x020/0x024/0x028 → 0x304 ← 0 → 用户条目 →
//   内存屏障 → 0x010 ← 0x100（三边的启动位都是最后一笔，它之前必有一笔屏障）；逐笔由 video_calc.h 的 RkgVidJobStep 按
//   本引擎的作业描述产生。本文件只按顺序写与落盘，自己不含寄存器号。
//   页错误时复位工作项在 PASSIVE 写一行读回诊断（vidPfWalk）：vdec0 是两组 DTE_ADDR 的读回、影子目录项与页表项、
//   GPU 页表的叶描述符；AV1 是 0x38C 的读回、影子 PTA 项、目录项、页表项与 GPU 页表的叶描述符。判定是哪一层不一致。
//   ISR 只搬读数（video_hw.c 的 RkgVidIsr：读 0x380、写 0x380 ← 0、读两组的故障寄存器并清源、排 DPC）。完成判定、
//   上报与启动下一个作业都在 DPC（RkgVidJobDpc，hw.c 的 RkgDxgkDpcRoutine 在 RkgVidDpc 之前调用它）。DPC 因此会写
//   视频寄存器（启动作业），前提是"下电链之前节点 1 上没有在飞的作业"——下电链与进程销毁都会在这里清队列
//   （RkgVidJobPurge），清完 VidJobBusy 归 0。
//   并发规则：每个引擎的队列与在执行的作业由自己的 VidJobLock 护——提交在 PASSIVE、完成判定在 DISPATCH，ISR 不参与。
//   两引擎节点的分派与按序上报另有节点级的上报表锁（video.h 的 RKG_VID_MC_NODE）：锁的次序是引擎的 VidJobLock
//   （引擎号小的先）→ 上报表锁 → GPU_DEVICE.ReportLock[节点序]；上报表锁内只动链表、绑定与计数、经系统回调的上报，
//   不写日志、不调用系统回调以外的函数。
//   启动作业的路径不取 PagingLock：影子页表与正在执行的作业不互斥（重走期间可能读到改了一半的表项，按 IOMMU 页错误
//   处理），而且取锁会与 PagingLock → HwGate → AsLock 的既定次序反序。
//   顺序、判定表与日志行的依据见 docs\video\engine\jobs\{design,reference}.md。
// 文档：VID-ENG-JOB、VID-ENG-MCORE、VID-ENG-RST、VID-MMU-PF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "render.h"     // RKG_CONTEXT / RKG_PROCESS、RkgProcessFromHandle、RKG_POOL_TAG
#include "wddmif.h"     // GpuLog、GpuLogPersist
#include "etw.h"        // RkgEtwVideo*：三个视频事件，在失败、复位完成与页错误的日志行旁边各输出一次
#include "video_venc_calc.h"  // 编码核 0 的作业判定、页错误的处置与复位原因名
#include "video_vdec1_calc.h" // RKG_VID_SP_VDEC1：vdec1 的组表寄存器组（vidEngVdec1MmuBank 用）
#include "video_rcb_calc.h"   // SRAM 行缓冲：两个窗口、固定表与一笔启动步骤的替换（RkgVidRcbStep）
#include "vidshadhold.h"      // 引擎描述里"扣留哪一种影子页表"的取值（RKG_VID_HELD_FMT_*）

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
  PRKG_CONTEXT      Ctx;        // 日志与结果环归属（结果环同时核对环类别、VmSeq 与 RingSeq，不解引用该指针）；上报表按其查找绑定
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

// 不执行，只按序报完成：空提交、校验拒绝、进程没有影子目录。系统按提交栅栏号等完成通知，不入队会使该进程的等待
//   永不结束；"按序"指它必须等前面的作业都完成之后才报，否则节点 1 的完成号会倒退。
#define RKG_VID_JOB_F_NOEXEC   0x1u
// 带这条标志的 NOEXEC 是拒绝（原因行已经写过）：校验拒绝、没有影子目录，以及整卡复位期间登记的延迟完成。完成行的
//   判定名写 fail：这一帧没有执行，写 done 会让读日志的人以为它解码成功
#define RKG_VID_JOB_F_REJECT   0x2u
// 这个作业已经判过故障（页错误或总线错）：它留在队首等复位，迟到的完成位不许把它报成完成、不许它出队
#define RKG_VID_JOB_F_FAULT    0x4u
// 这个作业的行缓冲地址要换到本核的 SRAM 窗口（提交时定）：开关 VideoSramRcb 为 1，且本进程的第 2 版影子已映射两个
//   窗口。标志与引擎无关：AV1 与编码核也带（它们的写表里也有这些寄存器号），换不换在启动时按引擎描述的 Rcb 定——
//   没有 SRAM 的单元照样写用户态给的地址
#define RKG_VID_JOB_F_RCB      0x8u
// 提交私有数据尾部包含 8 字节用户序号（编码 16408 字节，或解码 3096 字节）：解码作业仅在置该标志且 UserSeq 非 0 时写入结果环
#define RKG_VID_JOB_F_USERSEQ  0x10u

// 日志限次：前这么多次启动的"作业开始"与"切换页目录完成"两行、前这么多次完成写整行，之后只计数。一个视频帧一次
//   启动，不限量会把日志淹没。启动不逐笔写日志：逐笔行与逐笔落盘每笔约 3 ms，一次 174 笔的启动要 550 ms，期间
//   清队列只能等它写完；逐笔的写入只在作业失败时从写表补写一次（vidJobDump）
#define RKG_VID_JOB_LOG_FIRST  64u

// 失败作业补写写表的限次在作业描述里（video_calc.h 的 RKG_VID_JOB_DESC.DumpFirst：解码两个引擎 16，编码核 0 是 2，一张
//   编码写表 1351 笔、169 行）；够不够补写由 RkgVidJobDumpFull 判

// 清队列等"正在写寄存器的那一次启动"写完：前 RKG_VID_PURGE_SPIN_ROUNDS 轮每轮忙等 RKG_VID_PURGE_WAIT_US（合计约
//   50 ms），之后每轮睡 1 ms，直到写完为止。不写寄存器日志的启动在数十微秒内写完，最坏是切换页目录的轮询超时（两组
//   合计 180 ms）；等过 50 ms 时写一行 W，写完时再写一行
#define RKG_VID_PURGE_SPIN_ROUNDS  500ul
#define RKG_VID_PURGE_WAIT_US      100ul

// 下电等"复位工作项"归零的轮数：每轮 1 ms（PASSIVE 下睡 1 ms 比空转省一个处理器）
#define RKG_VID_RST_WAIT_ROUNDS    50ul

// 整卡复位等"运行时电源的一次节点切换"结束的轮数：每轮 1 ms，至多 1000 次（1 s）。一次切换最长是一条链（最坏
//   100 ms 量级，见 docs\video\platform\runtime-power\design.md），远小于 TdrDdiDelay
#define RKG_VID_RST_RTPM_ROUNDS    1000ul

// 排一次复位（DPC 里调用）与它的两个执行体（VID-ENG-RST）。工作项例程与复位体在下面定义，DPC 与 init 用到它们，
//   因此先声明
static IO_WORKITEM_ROUTINE_EX vidRstWorkRoutine;
_Function_class_(KDEFERRED_ROUTINE)
static VOID    vidRstDpc (PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2);
static VOID    vidRstArm (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 T0);
static VOID    vidRstDisarm (PGPU_DEVICE Dev, uint32_t EngIx);
static VOID    vidRstEnsure (PGPU_DEVICE Dev, uint32_t EngIx);
static VOID    vidRstPrepare (PGPU_DEVICE Dev, uint32_t EngIx);
static VOID    vidRstRequest (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why);
static NTSTATUS vidRecoverGated (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why, PULONG LastAborted);
static ULONG   vidJobPurgeRun (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 VmSeq, BOOLEAN All, BOOLEAN ClearBlocked,
                               PCSTR Why, PBOOLEAN DroppedBusy);
static VOID    vidPfReport (PGPU_DEVICE Dev, uint32_t EngIx);
static UINT    vidJobTimeoutFail (PGPU_DEVICE Dev, uint32_t EngIx);
static VOID    vidVdec1JobDpc (PGPU_DEVICE Dev);
static VOID    vidV121JobDpc (PGPU_DEVICE Dev);
static VOID    vidJpgdJobDpc (PGPU_DEVICE Dev);
static VOID    vidJpegeJobDpc (PGPU_DEVICE Dev);
static VOID    vidRga3JobDpc (PGPU_DEVICE Dev);
static VOID    vidIep2JobDpc (PGPU_DEVICE Dev);

// 窗口内的一笔写。ISR 与 DPC 都不经执行器：没有轮询，也不需要读回
static VOID
vidJobWr (PGPU_DEVICE Dev, volatile UCHAR *Win, uint32_t Off, uint32_t Val)
{
  UNREFERENCED_PARAMETER(Dev);
  WRITE_REGISTER_ULONG((volatile ULONG *)(Win + Off), Val);
}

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

static VOID
vidMmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((RkgVidIsRunning(Dev) == FALSE) || (Dev->Vid.Vdec0 == NULL)) {
    return;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Base = RkgVidMmuBase[G];

    S->Status[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec0 + Base + RKG_VID_MMU_STATUS));
    S->Raw[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec0 + Base + RKG_VID_MMU_INT_RAWSTAT));
    S->Mask[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec0 + Base + RKG_VID_MMU_INT_MASK));
    S->Iova[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec0 + Base + RKG_VID_MMU_PAGE_FAULT));
    S->Dte[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec0 + Base + RKG_VID_MMU_DTE_ADDR));
  }
}

// 编码核 0 的两组 IOMMU 的诊断读数：字段与 vidMmuSnap 相同，窗口换成编码核的 IOMMU 组窗口（组 0 在 +0x00、组 1 在
//   +0x40）。用途相同：作业失败、页错误的现场与复位开始/完成各读一次写进日志。视频不在运行、编码没有上电或组窗口
//   没有映射时一笔都不读（读断电单元的窗口会挂总线），各项填 0xFFFFFFFF
static VOID
vidVencMmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid.Unit[RKG_VID_UNIT_VENC0].Running == FALSE) || (Dev->Vid.Venc0Mmu == NULL)) {
    return;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Base = RkgVidVencMmuBase[G];

    S->Status[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc0Mmu + Base + RKG_VID_MMU_STATUS));
    S->Raw[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc0Mmu + Base + RKG_VID_MMU_INT_RAWSTAT));
    S->Mask[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc0Mmu + Base + RKG_VID_MMU_INT_MASK));
    S->Iova[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc0Mmu + Base + RKG_VID_MMU_PAGE_FAULT));
    S->Dte[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc0Mmu + Base + RKG_VID_MMU_DTE_ADDR));
  }
}

// vdec1 的两组 IOMMU 的诊断读数：字段与 vidMmuSnap 相同，窗口换成 vdec1 的（组基址 +0x700、+0x740，与 vdec0 相同）。
//   "在运行"取 vdec1 自己单元的标志：vdec1 不挂在 vdec0 的上电链之下，视频不可用而 vdec1 在运行（公共段的独立路径）
//   时它自己的组照读。vdec1 不在运行或窗口没有映射时一笔都不读，各项填 0xFFFFFFFF
static VOID
vidEngVdec1MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running == FALSE) || (Dev->Vid.Vdec1 == NULL)) {
    return;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Base = RkgVidMmuBase[G];

    S->Status[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec1 + Base + RKG_VID_MMU_STATUS));
    S->Raw[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec1 + Base + RKG_VID_MMU_INT_RAWSTAT));
    S->Mask[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec1 + Base + RKG_VID_MMU_INT_MASK));
    S->Iova[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec1 + Base + RKG_VID_MMU_PAGE_FAULT));
    S->Dte[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec1 + Base + RKG_VID_MMU_DTE_ADDR));
  }
}

// 编码核 1 的两组 IOMMU 的诊断读数：与 vidVencMmuSnap 同一份（组 0 在 +0x00、组 1 在 +0x40），窗口换成核 1 的组窗口、
//   "在运行"取核 1 自己单元的标志（核 1 是单独的电源单元）。核 1 不在运行或组窗口没有映射时一笔都不读，各项 0xFFFFFFFF
static VOID
vidEngVenc1MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid.Unit[RKG_VID_UNIT_VENC1].Running == FALSE) || (Dev->Vid.Venc1Mmu == NULL)) {
    return;
  }
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Base = RkgVidVencMmuBase[G];

    S->Status[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc1Mmu + Base + RKG_VID_MMU_STATUS));
    S->Raw[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc1Mmu + Base + RKG_VID_MMU_INT_RAWSTAT));
    S->Mask[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc1Mmu + Base + RKG_VID_MMU_INT_MASK));
    S->Iova[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc1Mmu + Base + RKG_VID_MMU_PAGE_FAULT));
    S->Dte[G] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Venc1Mmu + Base + RKG_VID_MMU_DTE_ADDR));
  }
}

// VDPU121 的一组 IOMMU 的诊断读数（组 0 在窗口 +0x800，组 1 不存在：第二组的各项填 0xFFFFFFFF）。字段与 vidMmuSnap 相同，
//   窗口换成 VDPU121 的。"在运行"取 VDPU121 自己单元的标志；不在运行或窗口没有映射时一笔都不读。用途同上：作业失败、
//   页错误的现场与复位开始/完成各读一次写进日志
static VOID
vidEngV121MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid.Unit[RKG_VID_UNIT_VDPU121].Running == FALSE) || (Dev->Vid.Vdpu121 == NULL)) {
    return;
  }
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdpu121 + RKG_VID_V121_MMU_BASE + RKG_VID_MMU_DTE_ADDR));
}

// rkjpegd 的一组 IOMMU 的诊断读数（组 0 在窗口 +0x480，组 1 不存在：第二组的各项填 0xFFFFFFFF）。字段与 vidMmuSnap
//   相同，窗口换成 rkjpegd 的。"在运行"取 rkjpegd 自己单元的标志；不在运行或窗口没有映射时一笔都不读。用途同上：作业
//   失败、页错误的现场与复位开始/完成各读一次写进日志
static VOID
vidEngJpgdMmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid.Unit[RKG_VID_UNIT_JPEGD].Running == FALSE) || (Dev->Vid.Jpegd == NULL)) {
    return;
  }
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Jpegd + RKG_VID_JPGD_MMU_BASE + RKG_VID_MMU_DTE_ADDR));
}

// VEPU121 四核的一组 IOMMU 的诊断读数（组 0 在核 n 窗口 +0x800，组 1 不存在：第二组的各项填 0xFFFFFFFF）。字段与
//   vidMmuSnap 相同，窗口是核 n 的寄存器组基址（Dev->Vid.Jpege + 核号 × 0x4000）。"在运行"取本核单元的标志；不在运行
//   或窗口没有映射时一笔都不读。用途同上：作业失败、页错误的现场与复位开始/完成各读一次写进日志。四个包装只差核号，
//   公共体不按核号分支
static VOID
vidEngJpegeMmuSnapCore (PGPU_DEVICE Dev, uint32_t Core, VID_MMU_SNAP *S)
{
  volatile UCHAR *Win;
  uint32_t        G;
  uint32_t        Base;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid.Unit[RKG_VID_UNIT_JPEGE0 + Core].Running == FALSE) || (Dev->Vid.Jpege == NULL)) {
    return;
  }
  Win = Dev->Vid.Jpege + Core * RKG_VID_JPEGE_CORE_STRIDE;
  Base = RKG_VID_JPEGE_MMU_BASE + RKG_VID_JPEGE_MMU_GROUP * 0x40u;
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_DTE_ADDR));
}

#define VID_JPEGE_MMUSNAP(N)                                                                              \
static VOID                                                                                               \
vidEngJpege##N##MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)                                                \
{                                                                                                         \
  vidEngJpegeMmuSnapCore(Dev, (N), S);                                                                    \
}

VID_JPEGE_MMUSNAP(0)
VID_JPEGE_MMUSNAP(1)
VID_JPEGE_MMUSNAP(2)
VID_JPEGE_MMUSNAP(3)

// RGA3 两核各一组 IOMMU 的诊断读数（组 0 在本核窗口 +0xF00，组 1 不存在：第二组的各项填 0xFFFFFFFF）。字段与
//   vidMmuSnap 相同，窗口是本核自己的映射（Rga30 / Rga31 两块）。"在运行"取本核单元的标志；不在运行或窗口没有映射
//   时一笔都不读。用途同上：作业失败、页错误的现场与复位开始/完成各读一次写进日志。两个包装只差核号，公共体不按
//   核号分支
static VOID
vidEngRga3MmuSnapCore (PGPU_DEVICE Dev, uint32_t Core, VID_MMU_SNAP *S)
{
  volatile UCHAR *Win;
  uint32_t        G;
  uint32_t        Base;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if (Core >= RKG_VID_RGA3_CORES) {
    return;
  }
  if ((Dev->Vid.Unit[RKG_VID_UNIT_RGA3_0 + Core].Running == FALSE)) {
    return;
  }
  Win = (Core == 0u) ? Dev->Vid.Rga30 : Dev->Vid.Rga31;
  if (Win == NULL) {
    return;
  }
  Base = RKG_VID_RGA3_MMU_BASE + RKG_VID_RGA3_MMU_GROUP * 0x40u;
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Win + Base + RKG_VID_MMU_DTE_ADDR));
}

#define VID_RGA3_MMUSNAP(N)                                                                               \
static VOID                                                                                               \
vidEngRga3##N##MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)                                                 \
{                                                                                                         \
  vidEngRga3MmuSnapCore(Dev, (N), S);                                                                     \
}

VID_RGA3_MMUSNAP(0)
VID_RGA3_MMUSNAP(1)

// 解码核的出错状态字 0x384～0x39C（video_calc.h 的 RKG_VID_DEC_ERR）：作业判定之后、下一个作业启动之前读一次，
//   进失败行与完成行。前提与 vidMmuSnap 相同：视频不在运行或窗口没有映射时一笔都不读，原值全填 0xFFFFFFFF
static VOID
vidDecErrSnap (PGPU_DEVICE Dev, RKG_VID_DEC_ERR *E)
{
  uint32_t Raw[RKG_VID_JOB_ERRINFO_WORDS];
  uint32_t I;

  for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
    Raw[I] = 0xFFFFFFFFu;
  }
  if ((RkgVidIsRunning(Dev) != FALSE) && (Dev->Vid.Vdec0 != NULL)) {
    for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
      Raw[I] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec0 + RKG_VID_JOB_WIN + RKG_VID_JOB_REG_ERRINFO +
                                                      4u * I));
    }
  }
  RkgVidDecErrDecode(Raw, E);
}

// vdec1 的出错状态字 0x384～0x39C：字段与 vidDecErrSnap 相同，窗口与"在运行"换成 vdec1 自己的（0x384～0x39C 在
//   窗口内的偏移两个核相同，同一 IP）。前提与 vidEngVdec1MmuSnap 相同
static VOID
vidEngVdec1DecErrSnap (PGPU_DEVICE Dev, RKG_VID_DEC_ERR *E)
{
  uint32_t Raw[RKG_VID_JOB_ERRINFO_WORDS];
  uint32_t I;

  for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
    Raw[I] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running != FALSE) && (Dev->Vid.Vdec1 != NULL)) {
    for (I = 0u; I < RKG_VID_JOB_ERRINFO_WORDS; I++) {
      Raw[I] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Vdec1 + RKG_VID_JOB_WIN + RKG_VID_JOB_REG_ERRINFO +
                                                      4u * I));
    }
  }
  RkgVidDecErrDecode(Raw, E);
}

// 切换页目录用三个单元同一份执行器回调（video_hw.c 的 RkgVidSeqCb），上下文置 Quiet：启动作业可能在 DPC 里（DISPATCH），
//   这一趟只用 READ/WRITE_REGISTER_ULONG 与 KeStallExecutionProcessor，不写 D 行、不落盘。切换页目录的每一笔都有界（轮询
//   超时之后停在失败步），失败时那一行 E 写出停在哪一（组）步、寄存器、期望值与最后读数；切换完成一行写出读回值。逐笔
//   写行并落盘会让每次启动多出数十毫秒。
//   vdec0 的最坏耗时：一条命令重发到上限是 4 × 10 ms，一组最多两条命令（进停顿与退出停顿；分页没打开时只有打开
//   分页一条）再加一次 10 ms 的页错误轮询，两组合计 180 ms；正常时停顿在数微秒内应答。AV1 的 VSI 表只有一次读回
//   0x388 的轮询（1 µs 一次、超时 10 ms）
//   Core 是编码核的核号（0 = 编码核 0，1 = 编码核 1），执行器按它选该核的窗口与 IOMMU 组窗口（video_hw.c 的 vidSeqWin）；
//   解码核与 AV1 传 0（它们的寄存器组不按核号分）
static VOID
vidSwCtx (RKG_VID_SEQ_CTX *C, PGPU_DEVICE Dev, ULONG Unit, uint32_t Core)
{
  RkgVidSeqCtxInit(C, Dev, Unit, "switch", Core);
  C->Quiet = 1u;
}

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

// SRAM 行缓冲的读回：十个行缓冲寄存器（单元内 0x214～0x238）在作业完成之后的写值与读回值。DPC 在持本引擎的
//   VidJobLock、"在执行"仍为 1 时读（那时这个作业还写在寄存器里），放锁之后写行：日志取全局日志锁，不在引擎锁里做。
//   Have 为 0 = 作业的写表里没有这一条（日志写 none，不参与比较）
#define RKG_VID_RCB_READ_COUNT  10u
typedef struct _VID_RCB_READ {
  UINT     FenceId;
  uint32_t Have[RKG_VID_RCB_READ_COUNT];
  uint32_t Wrote[RKG_VID_RCB_READ_COUNT];
  uint32_t Read[RKG_VID_RCB_READ_COUNT];
} VID_RCB_READ;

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
  ULONG      PwrUnit;           // 本引擎的单元（RKG_VID_UNIT_*）："在运行"标志与电源链状态都在 Dev->Vid.Unit[PwrUnit]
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

// 故障解码：vdec0 与编码核 0 的两组是同一种（RkgVidMmuFault），读数取 ISR 记下的那一组（编码核的组基址在 ISR 里按
//   编码核的组窗口取）；AV1 的 VSI 0x384 低 3 位是三个状态位（含义未查到），故障地址取 ISR 记下的 0x380 读数，没有读写
//   方向位，Write 恒 0（RkgVidVsiFault）
static VOID
vidEngVdec0Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid.IrqStatus[Group], Dev->Vid.IrqIova[Group], F);
}

// vdec1 的故障解码：与 vdec0 同一种（RkgVidMmuFault），读数取 vdec1 的 ISR 记下的那一组（video_vdec1_hw.c 的
//   RkgVidVdec1Isr 并进 vdec1 自己的待处理位之前记下）
static VOID
vidEngVdec1Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid.IrqVdec1Status[Group], Dev->Vid.IrqVdec1Iova[Group], F);
}

static VOID
vidEngVencFault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid.IrqVencStatus[Group], Dev->Vid.IrqVencIova[Group], F);
}

// 编码核 1 的故障解码：与核 0 同一种（RkgVidMmuFault），读数取核 1 的 ISR 记下的那一组（video_venc_hw.c 的
//   RkgVidVenc1Isr 并进核 1 自己的待处理位之前记下）
static VOID
vidEngVenc1Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid.IrqVenc1Status[Group], Dev->Vid.IrqVenc1Iova[Group], F);
}

// VEPU121 四核的故障解码：与 vdec0、编码核同一种（RkgVidMmuFault），读数取 ISR 记下的那一核的组（video_jpege_hw.c 的
//   RkgVidJpegeIsr 并进核 n 自己的待处理位之前记下；每核只有一组 RKG_VID_JPEGE_MMU_GROUP，组号恒为 0，所以存根按核号
//   而不是按组号排）。四个包装只差核号，公共体不按核号分支
static VOID
vidEngJpegeFaultCore (PGPU_DEVICE Dev, uint32_t Core, uint32_t Ist, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid.IrqJpegeStatus[Core], Dev->Vid.IrqJpegeIova[Core], F);
}

#define VID_JPEGE_FAULT(N)                                                                                \
static VOID                                                                                               \
vidEngJpege##N##Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)                \
{                                                                                                         \
  UNREFERENCED_PARAMETER(Group);                                                                          \
  vidEngJpegeFaultCore(Dev, (N), Ist, F);                                                                 \
}

VID_JPEGE_FAULT(0)
VID_JPEGE_FAULT(1)
VID_JPEGE_FAULT(2)
VID_JPEGE_FAULT(3)

// RGA3 两核的故障解码：与 vdec0、编码核同一种（RkgVidMmuFault），读数取 ISR 记下的那一核的组（video_rga3_hw.c 的
//   RkgVidRga3Isr 并进核 n 自己的待处理位之前记下；每核只有一组 RKG_VID_RGA3_MMU_GROUP，组号恒为 0，所以存根按核号
//   而不是按组号排）。两个包装只差核号，公共体不按核号分支
static VOID
vidEngRga3FaultCore (PGPU_DEVICE Dev, uint32_t Core, uint32_t Ist, RKG_VID_MMU_FAULT *F)
{
  RkgVidMmuFault(Ist, Dev->Vid.IrqRga3MmuStatus[Core], Dev->Vid.IrqRga3Iova[Core], F);
}

#define VID_RGA3_FAULT(N)                                                                                 \
static VOID                                                                                               \
vidEngRga3##N##Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)                 \
{                                                                                                         \
  UNREFERENCED_PARAMETER(Group);                                                                          \
  vidEngRga3FaultCore(Dev, (N), Ist, F);                                                                  \
}

VID_RGA3_FAULT(0)
VID_RGA3_FAULT(1)

// VDPU121 的故障解码：组只有一组（组 0），读数取它的 ISR 记下的 STATUS 与故障地址（video_v121_hw.c 的 RkgVidV121Isr 在
//   并进待处理位之前记下）
static VOID
vidEngV121Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  RkgVidMmuFault(Ist, Dev->Vid.IrqV121Status, Dev->Vid.IrqV121Iova, F);
}

// IEP2 的故障解码：组只有一组（组 0，窗口内 +0x800），读数取它的 ISR 记下的 STATUS 与故障地址（video_iep2_hw.c 的
//   RkgVidIep2Isr 在并进待处理位之前记下）
static VOID
vidEngIep2Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  RkgVidMmuFault(Ist, Dev->Vid.IrqIep2Status, Dev->Vid.IrqIep2Iova, F);
}

// rkjpegd 的故障解码：组只有一组（组 0），读数取它的 ISR 记下的 STATUS 与故障地址（video_jpgd_hw.c 的 RkgVidJpgdIsr
//   在并进待处理位之前记下）
static VOID
vidEngJpgdFault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  RkgVidMmuFault(Ist, Dev->Vid.IrqJpgdStatus, Dev->Vid.IrqJpgdIova, F);
}

static VOID
vidEngAv1Fault (PGPU_DEVICE Dev, uint32_t Ist, uint32_t Group, RKG_VID_MMU_FAULT *F)
{
  RKG_VID_VSI_FAULT Vf;

  UNREFERENCED_PARAMETER(Group);
  RtlZeroMemory(&Vf, sizeof(Vf));
  RkgVidVsiFault(Ist, Dev->Vid.IrqAv1Iova, &Vf);
  F->Kind = Vf.Kind;
  F->Iova = Vf.Iova;
  F->Write = 0u;
  F->Clear = Vf.Clear;
}

// 读回诊断的两个实现在本文件后半（要用作业与页错误的字段），描述表在它们之前引用
static VOID vidPfWalk (PGPU_DEVICE Dev, uint32_t EngIx);
static VOID vidPfWalkVsi (PGPU_DEVICE Dev, uint32_t EngIx);

// vdec0 的窗口
static volatile UCHAR *
vidEngVdec0Window (PGPU_DEVICE Dev)
{
  return Dev->Vid.Vdec0;
}

// vdec0 的切换页目录：先把影子目录按第 2 版编码，再执行两组 IOMMU 的步骤表。DirPa 是进程影子目录的物理地址；
//   DteOut 给调用者的日志与读回核对用（vidJobStart 的日志用同一个编码）
static uint32_t
vidEngVdec0Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VDEC0, 0u);
  RtlZeroMemory(Out, sizeof(*Out));
  return RkgVidMmuSwitchRun(&RkgVidSeqCb, &Sc, Dte, Out);
}

// vdec1 的窗口：第二个解码核的窗口（0xFDC48000）。与 vdec0 同一 IP，作业描述与切换表都用 vdec0 的，窗口由引擎描述给；
//   "在运行"标志是 vdec1 自己单元的（Unit[RKG_VID_UNIT_VDEC1].Running），ISR 的门控用的是同一个标志
static volatile UCHAR *
vidEngVdec1Window (PGPU_DEVICE Dev)
{
  return Dev->Vid.Vdec1;
}

// vdec1 的两组 IOMMU 组表：组基址偏移与 vdec0 相同（窗口 +0x700、+0x740），寄存器组换成 vdec1 的窗口
//   （RkgVidMmuOnRunBank / RkgVidMmuOffRunBank / RkgVidMmuSwitchRunBank 按它生成表）
static const RKG_VID_MMU_BANK vidEngVdec1MmuBank = { RkgVidMmuBase, RKG_VID_SP_VDEC1, 2u, 0u };

// vdec1 的切换页目录：与 vdec0 同一张切换表（RkgVidMmuSwitchTable），组表换成上面 vdec1 的那份。DirPa 是提交时记下的
//   第 2 版影子目录物理地址（vdec1 与 vdec0 共用每进程那一份）；DteOut 给调用者的日志与读回核对用
static uint32_t
vidEngVdec1Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VDEC1, 0u);
  RtlZeroMemory(Out, sizeof(*Out));
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCb, &Sc, &vidEngVdec1MmuBank, Dte, Out);
}

// AV1 的窗口：解码器窗口（0xFDC70000）。"在运行"为假时窗口可能已经断电：启动作业的第一道判定因此先看它
static volatile UCHAR *
vidEngAv1Window (PGPU_DEVICE Dev)
{
  return Dev->Vid.Av1;
}

// AV1 的切换页目录：VSI 没有停顿与命令寄存器，PTA 只在分页由关到开时生效，因此先关闭分页（0x388 ← 0），写本进程的
//   PTA 页地址进 0x38C，再按打开分页的整张表重新打开、刷 TLB（整表清除），读回 0x388 的 bit0 确认分页已打开。DirPa 是提交时记下的影子 PTA 页物理地址（P->VidShadVsiPta）；
//   PtaOut 给调用者的日志用（写进 0x38C 的值）。Out 只有 Seq 与 Why 有意义：VSI 没有按组的概念，Group、PagingOff
//   与 FaultAck 保持 0。PTA 页地址为 0、超出 32 位或 VSI 窗口没有映射时按第 1 步失败返回，一笔寄存器都不写，
//   Why 写清是哪一种（原因行据此写真实原因，而不是 expected 0 / last 0）
static uint32_t
vidEngAv1Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *PtaOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t         Pta = (uint32_t)DirPa;

  if (PtaOut != NULL) {
    *PtaOut = Pta;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  RtlZeroMemory(&Fail, sizeof(Fail));
  if (DirPa == 0ull) {
    Out->Why = RKG_VID_AV1_VSI_WHY_PTA_ZERO;
  } else if (DirPa > 0xFFFFFFFFull) {
    Out->Why = RKG_VID_AV1_VSI_WHY_PTA_HIGH;
  } else if (Dev->Vid.Av1Mmu == NULL) {
    Out->Why = RKG_VID_AV1_VSI_WHY_NO_WIN;
  }
  if (Out->Why != RKG_VID_AV1_VSI_WHY_NONE) {
    Out->Seq.Step = 1u;
    Out->Seq.Space = RKG_VID_SP_VSI;
    Out->Seq.Off = RKG_VID_VSI_PTA;
    Out->Seq.Expect = 0u;
    Out->Seq.Last = 0u;
    return 0u;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_AV1, 0u);
  if (RkgVidVsiSwitch(&RkgVidSeqCb, &Sc, Pta, &Fail) == 0u) {
    Out->Seq = Fail;
    return 0u;
  }
  return 1u;
}

// 编码核 0 的窗口：编码核窗口（0xFDBD0000）。启动作业还要写它的 IOMMU 组窗口，因此两块窗口都映射齐时才算有窗口：
//   缺一块时第一道判定返回假，一笔寄存器都不写
static volatile UCHAR *
vidEngVencWindow (PGPU_DEVICE Dev)
{
  if (RkgVidVencWinWhy((Dev->Vid.Venc0 != NULL) ? 1u : 0u, (Dev->Vid.Venc0Mmu != NULL) ? 1u : 0u) !=
      RKG_VID_VENC_SW_WHY_NONE) {
    return NULL;
  }
  return Dev->Vid.Venc0;
}

// 编码核 0 的切换页目录：与 vdec0 同一张表（RkgVidMmuSwitchTable），组基址换成编码核 IOMMU 组窗口的 +0x00 与 +0x40
//   （RkgVidVencMmuBank），寄存器组 RKG_VID_SP_VENC_MMU。DirPa 是提交时记下的第 2 版影子目录物理地址
//   （P->VidShadPa，与 vdec0 共用每进程那一份）；DteOut 给调用者的日志用。组窗口没有映射时一笔寄存器都不写，
//   Why 写清是哪一种
static uint32_t
vidEngVencSwitch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (Dev->Vid.Venc0Mmu == NULL) {
    Out->Why = RKG_VID_VENC_SW_WHY_NO_WIN;
    return 0u;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VENC0, 0u);
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCb, &Sc, &RkgVidVencMmuBank, Dte, Out);
}

// 编码核 1 的窗口：核 1 的编码核窗口（0xFDBE0000）。与核 0 同一 IP，作业描述与切换表都用核 0 的，窗口由引擎描述给；
//   启动作业还要写它的 IOMMU 组窗口，因此两块窗口都映射齐时才算有窗口（与 vidEngVencWindow 同一口径）。
//   "在运行"标志是核 1 自己单元的（Unit[RKG_VID_UNIT_VENC1].Running）
static volatile UCHAR *
vidEngVenc1Window (PGPU_DEVICE Dev)
{
  if (RkgVidVencWinWhy((Dev->Vid.Venc1 != NULL) ? 1u : 0u, (Dev->Vid.Venc1Mmu != NULL) ? 1u : 0u) !=
      RKG_VID_VENC_SW_WHY_NONE) {
    return NULL;
  }
  return Dev->Vid.Venc1;
}

// 编码核 1 的切换页目录：与核 0 同一张表（RkgVidMmuSwitchTable），组基址换成核 1 的 IOMMU 组窗口的 +0x00 与 +0x40
//   （RkgVidVencMmuBank，寄存器组 RKG_VID_SP_VENC_MMU；执行器按 Core = 1 选核 1 的两块窗口）。DirPa 是提交时记下的
//   第 2 版影子目录物理地址（与核 0 共用每进程那一份）；DteOut 给调用者的日志用。组窗口没有映射时一笔寄存器都不写
static uint32_t
vidEngVenc1Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  if (Dev->Vid.Venc1Mmu == NULL) {
    Out->Why = RKG_VID_VENC_SW_WHY_NO_WIN;
    return 0u;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VENC1, 1u);
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCb, &Sc, &RkgVidVencMmuBank, Dte, Out);
}

// VDPU121 的窗口：旧格式解码单元的窗口（0xFDB50000）。它与 VEPU2 编码器同窗口，驱动只访问解码段 +0x400 起、+0x800 的
//   IOMMU 组与 +0xC10 的清缓存寄存器（+0x000～+0x3FF 从不访问）。"在运行"为假时窗口可能已经断电：启动作业的第一道
//   判定因此先看它
static volatile UCHAR *
vidEngV121Window (PGPU_DEVICE Dev)
{
  return Dev->Vid.Vdpu121;
}

// VDPU121 的切换页目录：与 vdec0 同一张切换表（RkgVidMmuSwitchTable），组表换成一组（RkgVidMmuBankV121，组 0 在
//   +0x800）。DirPa 是提交时记下的第 2 版影子目录物理地址（与 vdec0、编码核共用每进程那一份）；DteOut 给调用者的日志
//   与读回核对用。执行器用 VDPU121 的副本（RkgVidSeqCbCru），上下文由 vidSwCtx 置 Quiet：启动可能在 DPC 里，不写逐笔 D 行
static uint32_t
vidEngV121Switch (PGPU_DEVICE Dev, uint64_t DirPa, uint32_t *DteOut, RKG_VID_MMU_SW_RUN *Out)
{
  RKG_VID_SEQ_CTX Sc;
  uint32_t        Dte = RkgVidMmuEnt(DirPa, RKG_VID_MMU_ENT_VALID);

  if (DteOut != NULL) {
    *DteOut = Dte;
  }
  vidSwCtx(&Sc, Dev, RKG_VID_UNIT_VDPU121, 0u);
  RtlZeroMemory(Out, sizeof(*Out));
  return RkgVidMmuSwitchRunBank(&RkgVidSeqCbCru, &Sc, &RkgVidMmuBankV121, Dte, Out);
}

// vdec0 的单元复位：先软复位（只停解码核，之后的硬复位不会截断它正在发出的访存），软复位成败都接着做硬复位并重新打开
//   两组分页（软复位不动两组 IOMMU，页错误或作业出错之后 IOMMU 可能停在页错误或停顿状态，见 RkgVidResetPlan）。成败
//   以硬复位为准；不允许硬复位时以软复位为准
static NTSTATUS
vidEngVdec0UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  RKG_VID_RESET_PLAN Plan;
  RKG_VID_SEQ_FAIL   Fail;
  RKG_VID_SEQ_RST    Rst;
  NTSTATUS           Soft;

  RtlZeroMemory(&Fail, sizeof(Fail));
  RtlZeroMemory(&Rst, sizeof(Rst));
  Soft = RkgVidReset(Dev, 0u, NULL, &Fail);
  if (NT_SUCCESS(Soft)) {
    InterlockedIncrement(&E->VidRecoverSoft);
  }
  Plan = RkgVidResetPlan(NT_SUCCESS(Soft) ? 1u : 0u, 1u);
  if (Plan.Hard == 0u) {
    return (Plan.Fail == 0u) ? STATUS_SUCCESS : Soft;
  }
  InterlockedIncrement(&E->VidRecoverHard);
  return RkgVidReset(Dev, 1u, &Rst, &Fail);
}

// vdec1 的单元复位：软复位之后一律按 CRU 复位表拉住再撤销五根复位线、读 ID 核对、两组重新打开分页指向设备级空页
//   目录（video_vdec1_hw.c 的 RkgVidVdec1Reset，用途 RKG_VID_VDEC1_RST_ERROR）。只做软复位不够：开发板实测页错误之后
//   软复位的就绪位仍然置起，但下一个作业以硬件超时结束、一个像素都没有写出；与 vdec0 的软复位加硬复位同一做法。
//   软复位完成时累加本引擎的软复位计数，CRU 复位完成时累加硬复位计数（复位完成一行的 soft 与 hard 两数）。成功回
//   STATUS_SUCCESS；失败时入口已把 vdec1 标为失效（空页目录分配失败不标，分页保持原样）。打开分页的表里已含两组
//   INT_MASK ← 0（页错误与总线错两位），调用者在复位体里经 MaskOn 写回
static NTSTATUS
vidEngVdec1UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  uint32_t Done = 0u;
  NTSTATUS St = RkgVidVdec1Reset(Dev, RKG_VID_VDEC1_RST_ERROR, &Done, NULL, NULL, NULL);

  if ((Done & RKG_VID_VDEC1_DONE_SOFT) != 0u) {
    InterlockedIncrement(&E->VidRecoverSoft);
  }
  if ((Done & RKG_VID_VDEC1_DONE_CRU) != 0u) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// vdec1 复位之后的屏蔽补写：两组 INT_MASK ← 页错误与总线错两位，每笔读回核对（对照 vdec0 的 RkgVidIrqMaskOn，
//   它写的是 vdec0 的两组，不能按引擎复用）。vdec1 不在运行或窗口没有映射时一笔都不写：上电链的同一口径
static NTSTATUS
vidEngVdec1MaskOn (PGPU_DEVICE Dev)
{
  RKG_VID_SEQ_CTX Ctx;
  RKG_VID_SEQ_FAIL Fail;
  uint32_t        G;

  if (Dev->Vid.Unit[RKG_VID_UNIT_VDEC1].Running == FALSE || Dev->Vid.Vdec1 == NULL) {
    return STATUS_DEVICE_NOT_READY;
  }
  RkgVidSeqCtxInit(&Ctx, Dev, RKG_VID_UNIT_VDEC1, "vdec1-irq-mask-on", 0u);
  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    uint32_t Off = RkgVidMmuBase[G] + RKG_VID_MMU_INT_MASK;
    uint32_t Rd;

    RtlZeroMemory(&Fail, sizeof(Fail));
    RkgVidSeqCb.Wr(&Ctx, RKG_VID_SP_VDEC1, Off, RKG_VID_IRQ_MASK_ON);
    Rd = RkgVidSeqCb.Rd(&Ctx, RKG_VID_SP_VDEC1, Off);
    if (Rd != RKG_VID_IRQ_MASK_ON) {
      Fail.Step = G + 1u;
      Fail.Space = RKG_VID_SP_VDEC1;
      Fail.Off = Off;
      Fail.Expect = RKG_VID_IRQ_MASK_ON;
      Fail.Last = Rd;
      Fail.Polls = 1u;
      RkgVidSeqLogFail("vdec1-irq-mask-on", &Fail);
      return STATUS_IO_DEVICE_ERROR;
    }
  }
  return STATUS_SUCCESS;
}

// AV1 的单元复位：复位表、swreg0 核对、swreg1 ← 0、VSI 分页关闭再打开（设备级空目录）。失败时 RkgVidAv1Reset 按它自己
//   的规则标失效（复位表、swreg0 核对与 VSI 打开分页失败；表页分配失败与"能否访问"判定不通过不标）
static NTSTATUS
vidEngAv1UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidAv1Reset(Dev, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// 编码核 0 的单元复位：软复位、等不到 0x02C 的 bit2 时 CRU 复位、读 0x000 核对、两组重新打开分页（末尾补写两组
//   INT_MASK ← 3）。失败时 RkgVidVencReset 把编码标为失效（窗口没映射、编码已失效时它一笔寄存器都不写）
static NTSTATUS
vidEngVencUnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidVencReset(Dev, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// 编码核 1 的单元复位：同一次序（软复位 → 等不到 bit2 时 CRU 复位 → 读 0x000 核对 → 两组重新打开分页），
//   入口是 video_venc_hw.c 的 RkgVidVenc1Reset（核 1 的窗口、单元、两组 IOMMU 与 SOFTRST_CON(48) 的复位表）。它在
//   写寄存器之前已经按复位体的次序屏蔽两组中断并清核 1 的"在运行"标志，失败时自己把核 1 标为失效，因此描述里的
//   Quiesce 为 NULL（vidEngMarkBroken 不再补做一遍）
static NTSTATUS
vidEngVenc1UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidVenc1Reset(Dev, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// VDPU121 的单元复位：软复位（等不到 0x4E8 归 0 时按 CRU 复位表拉住再撤销）、通路核对、已打开分页的一组关闭、强制复位并
//   重新打开一组分页（video_v121_hw.c 的 RkgVidV121Reset）。失败时入口把 VDPU121 标为失效（分页关不掉的那一支分页状态
//   不明）；屏蔽的补写在复位体的第 3 步（RkgVidV121MaskOn）
static NTSTATUS
vidEngV121UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidV121Reset(Dev, NULL, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// rkjpegd 的单元复位：软复位（等不到 0x004 的 bit14 时按 CRU 复位表拉住再撤销）、通路核对、已打开分页的一组关闭、强制
//   复位并重新打开一组分页（video_jpgd_hw.c 的 RkgVidJpgdReset）。失败时入口把 rkjpegd 标为失效（分页关不掉的那一支
//   分页状态不明）；屏蔽的补写在复位体的第 3 步（RkgVidJpgdMaskOn）
static NTSTATUS
vidEngJpgdUnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)
{
  NTSTATUS St = RkgVidJpgdReset(Dev, NULL, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

// VEPU121 核 n 的单元复位：CRU 复位表（拉住与撤销本核的两根复位线）、通路核对、已打开分页的一组关闭、强制复位并重新
//   打开一组分页（video_jpege_hw.c 的 RkgVidJpegeReset，按核号入参；四个包装只差核号，公共体不按核号分支）。VEPU2
//   没有软复位，整条是硬复位：成功时累加本引擎的硬复位计数。失败时入口把该核标为失效（分页关不掉的那一支分页状态
//   不明）；屏蔽的补写在复位体的第 3 步（RkgVidJpege<n>MaskOn）
static NTSTATUS
vidEngJpegeUnitResetCore (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E, uint32_t Core)
{
  NTSTATUS St = RkgVidJpegeReset(Dev, Core, NULL, NULL, NULL);

  if (NT_SUCCESS(St)) {
    InterlockedIncrement(&E->VidRecoverHard);
  }
  return St;
}

#define VID_JPEGE_UNITRESET(N)                                                                            \
static NTSTATUS                                                                                           \
vidEngJpege##N##UnitReset (PGPU_DEVICE Dev, RKG_VID_JOB_ENG *E)                                            \
{                                                                                                         \
  return vidEngJpegeUnitResetCore(Dev, E, (N));                                                           \
}

VID_JPEGE_UNITRESET(0)
VID_JPEGE_UNITRESET(1)
VID_JPEGE_UNITRESET(2)
VID_JPEGE_UNITRESET(3)

// 复位时清队列的原因段：那一行读作"<原因>: N job(s) dropped from the queue"。解码单元直接用它；IEP2、RGA3 与
//   VEPU121 的两个函数（vidProcRstPurgeWhy、vidJpeRstPurgeWhy）只换错误位一档，其余原因回退到它。编码核用
//   vidVencRstPurgeWhy，写 encoder reset（编码核的 RKG_VID_RST_WHY_ERROR 是它自己置起的错误位）
static PCSTR
vidRstPurgeWhy (uint32_t Why)
{
  switch (Why) {
  case RKG_VID_RST_WHY_TIMEOUT: return "engine reset (timeout)";
  case RKG_VID_RST_WHY_FAULT:   return "engine reset (page fault)";
  case RKG_VID_RST_WHY_SYSTEM:  return "engine reset (system request)";
  case RKG_VID_RST_WHY_ADAPTER: return "adapter reset";
  case RKG_VID_RST_WHY_ERROR:   return "engine reset (decoder error)";
  case RKG_VID_RST_WHY_PURGE:   return "engine reset (process destroy)";
  default:                      return "slow reset";
  }
}

// 视频处理单元（IEP2、RGA3 两核）的清队列原因段：错误位一档写 engine reset (unit error)（与 RkgVidProcRstWhyName
//   一致），其余与解码单元相同
static PCSTR
vidProcRstPurgeWhy (uint32_t Why)
{
  return (Why == RKG_VID_RST_WHY_ERROR) ? "engine reset (unit error)" : vidRstPurgeWhy(Why);
}

// VEPU121 四核的清队列原因段：错误位一档写 engine reset (encoder error)（与 RkgVidJpeRstWhyName 一致），其余与解码
//   单元相同。行首仍是 engine reset：这四核的复位行首是 "video: jpe<n> engine reset"
static PCSTR
vidJpeRstPurgeWhy (uint32_t Why)
{
  return (Why == RKG_VID_RST_WHY_ERROR) ? "engine reset (encoder error)" : vidRstPurgeWhy(Why);
}

static PCSTR
vidVencRstPurgeWhy (uint32_t Why)
{
  switch (Why) {
  case RKG_VID_RST_WHY_TIMEOUT: return "encoder reset (timeout)";
  case RKG_VID_RST_WHY_FAULT:   return "encoder reset (page fault)";
  case RKG_VID_RST_WHY_SYSTEM:  return "encoder reset (system request)";
  case RKG_VID_RST_WHY_ADAPTER: return "encoder reset (adapter reset)";
  case RKG_VID_RST_WHY_ERROR:   return "encoder reset (encoder error)";
  case RKG_VID_RST_WHY_PURGE:   return "encoder reset (process destroy)";
  default:                      return "encoder slow reset";
  }
}

// 切换页目录失败的原因行：前这么多次写整行，之后只计数（行尾的 n= 是累计次数）
#define RKG_VID_SW_LOG_FIRST   16
// 页错误读回诊断行的限次，同上
#define RKG_VID_PFW_LOG_FIRST  16

static uint32_t vidJobNodeOf (PGPU_DEVICE Dev, uint32_t EngIx);

// ---- 作业路径上按引擎不同的部分（引擎描述的回调与日志行） ------------------------------------------------------------
// 判定与动作只在公共函数里有一份（vidJobStart、vidJobDpcRun、vidPfScene、vidPfReport、vidJobFinish）；这里只放按引擎
//   不同的读数与行文。行文逐字沿用：探针与开发板判据按行首与关键片段找行。

// 页错误行与 VideoMmuFault 事件的状态字段：vdec0 与编码核 0 是 ISR 记下的那一组的 STATUS，AV1 是 VSI 的 0x384 读数
static uint32_t
vidEngVdec0PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid.IrqStatus[Group];
}

// vdec1 的页错误行与事件的状态字段：vdec1 的 ISR 记下的那一组 STATUS
static uint32_t
vidEngVdec1PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid.IrqVdec1Status[Group];
}

static uint32_t
vidEngAv1PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Group);
  return F->Kind;
}

static uint32_t
vidEngVencPfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid.IrqVencStatus[Group];
}

// 编码核 1 的页错误行与事件的状态字段：核 1 的 ISR 记下的那一组 STATUS
static uint32_t
vidEngVenc1PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid.IrqVenc1Status[Group];
}

// VDPU121 的页错误行与事件的状态字段：它的 ISR 记下的那一组 STATUS（只有一组）
static uint32_t
vidEngV121PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid.IrqV121Status;
}

// IEP2 的页错误行与事件的状态字段：它的 ISR 记下的那一组 STATUS（只有一组）
static uint32_t
vidEngIep2PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid.IrqIep2Status;
}

// rkjpegd 的页错误行与事件的状态字段：它的 ISR 记下的那一组 STATUS（只有一组）
static uint32_t
vidEngJpgdPfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)
{
  UNREFERENCED_PARAMETER(Group);
  UNREFERENCED_PARAMETER(F);
  return Dev->Vid.IrqJpgdStatus;
}

// VEPU121 四核的页错误行与事件的状态字段：该核的 ISR 记下的那一组 STATUS（每核只有一组）。四个包装只差核号，公共体
//   不按核号分支
static uint32_t
vidEngJpegePfStatusCore (PGPU_DEVICE Dev, uint32_t Core)
{
  return Dev->Vid.IrqJpegeStatus[Core];
}

#define VID_JPEGE_PFSTATUS(N)                                                                             \
static uint32_t                                                                                           \
vidEngJpege##N##PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)                     \
{                                                                                                         \
  UNREFERENCED_PARAMETER(Group);                                                                          \
  UNREFERENCED_PARAMETER(F);                                                                              \
  return vidEngJpegePfStatusCore(Dev, (N));                                                               \
}

VID_JPEGE_PFSTATUS(0)
VID_JPEGE_PFSTATUS(1)
VID_JPEGE_PFSTATUS(2)
VID_JPEGE_PFSTATUS(3)

// RGA3 两核的页错误行与事件的状态字段：该核的 ISR 记下的那一组 STATUS（每核只有一组）。两个包装只差核号，公共体
//   不按核号分支
static uint32_t
vidEngRga3PfStatusCore (PGPU_DEVICE Dev, uint32_t Core)
{
  return Dev->Vid.IrqRga3MmuStatus[Core];
}

#define VID_RGA3_PFSTATUS(N)                                                                              \
static uint32_t                                                                                           \
vidEngRga3##N##PfStatus (PGPU_DEVICE Dev, uint32_t Group, const RKG_VID_MMU_FAULT *F)                      \
{                                                                                                         \
  UNREFERENCED_PARAMETER(Group);                                                                          \
  UNREFERENCED_PARAMETER(F);                                                                              \
  return vidEngRga3PfStatusCore(Dev, (N));                                                                \
}

VID_RGA3_PFSTATUS(0)
VID_RGA3_PFSTATUS(1)

// 读回诊断的目录现场，第 2 版（vdec0、vdec1、两个编码核）：写进两组 DTE_ADDR 的值与两组此刻的读回（描述的 MmuSnap 读）
static VOID
vidPfDirV2 (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, ULONG64 ShadPa, RKG_VID_JOB_ENG *E)
{
  VID_MMU_SNAP Mmu;

  RtlZeroMemory(&Mmu, sizeof(Mmu));
  D->MmuSnap(Dev, &Mmu);
  E->VidPfDte = RkgVidMmuEnt(ShadPa, RKG_VID_MMU_ENT_VALID);
  E->VidPfDteRd[0] = Mmu.Dte[0];
  E->VidPfDteRd[1] = Mmu.Dte[1];
  E->VidPfGroups = 2ul;
}

// 读回诊断的目录现场，第 2 版、只有一组 IOMMU 的单元（VDPU121、rkjpegd、四个 JPEG 编码核、RGA3 两核、IEP2）：与上一个
//   相同，组数记 1——这些单元的快照把第二组填成 0xFFFFFFFF，诊断行照样写出它，判定不计这一组（RkgVidPfDteOk）
static VOID
vidPfDirV2One (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, ULONG64 ShadPa, RKG_VID_JOB_ENG *E)
{
  vidPfDirV2(Dev, D, ShadPa, E);
  E->VidPfGroups = 1ul;
}

// 读回诊断的目录现场，VSI（AV1）：写进 0x38C 的 PTA 页地址与它此刻的读回；VSI 没有第二组
static VOID
vidPfDirVsi (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, ULONG64 ShadPa, RKG_VID_JOB_ENG *E)
{
  UNREFERENCED_PARAMETER(D);
  E->VidPfDte = (ULONG)ShadPa;
  E->VidPfDteRd[0] = (Dev->Vid.Av1Mmu != NULL) ? READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Av1Mmu + RKG_VID_VSI_PTA))
                                               : 0ul;
  E->VidPfDteRd[1] = 0ul;
  E->VidPfGroups = 1ul;
}

// 编码核 0 的窗口缺失（在运行标志为真而编码核窗口或它的 IOMMU 组窗口先没了）：一笔寄存器都没写、没有步号与读数。
//   原因与切换页目录时的组窗口未映射同一句；回非 0 的原因，调用者因此不再补写"page directory switch, no step was
//   written"——那不是切换页目录的失败
static uint32_t
vidEngVencNoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  uint32_t Why = RkgVidVencWinWhy((Dev->Vid.Venc0 != NULL) ? 1u : 0u, (Dev->Vid.Venc0Mmu != NULL) ? 1u : 0u);

  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "vdec: job %u failed (encoder window): pid %p, dir %llx: %s (Venc0 0x%p, Venc0Mmu 0x%p, both are "
           "needed to start); no register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa,
           RkgVidVencSwWhyName(Why), (PVOID)Dev->Vid.Venc0, (PVOID)Dev->Vid.Venc0Mmu, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return Why;
}

// 编码核 1 的窗口缺失：与核 0 同一口径，窗口换成核 1 的。行里写核 1 的两块窗口（同一 IP，两核的切换与启动都要求
//   编码核窗口与它的 IOMMU 组窗口都映射齐）
static uint32_t
vidEngVenc1NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  uint32_t Why = RkgVidVencWinWhy((Dev->Vid.Venc1 != NULL) ? 1u : 0u, (Dev->Vid.Venc1Mmu != NULL) ? 1u : 0u);

  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "vdec: job %u failed (encoder 1 window): pid %p, dir %llx: %s (Venc1 0x%p, Venc1Mmu 0x%p, both are "
           "needed to start); no register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa,
           RkgVidVencSwWhyName(Why), (PVOID)Dev->Vid.Venc1, (PVOID)Dev->Vid.Venc1Mmu, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return Why;
}

// VDPU121 的窗口缺失（在运行标志为真而窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的原因，调用者因此不再
//   补写"page directory switch, no step was written"
static uint32_t
vidEngV121NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: v121 job %u failed (window): pid %p, dir %llx: the window (0xFDB50000) is not mapped (%p); no "
           "register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, (PVOID)Dev->Vid.Vdpu121, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

// IEP2 的窗口缺失（在运行标志为真而窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的原因，调用者因此不再
//   补写"page directory switch, no step was written"
static uint32_t
vidEngIep2NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: iep2 job %u failed (window): pid %p, dir %llx: the window (0xFDBB0000) is not mapped (%p); no "
           "register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, (PVOID)Dev->Vid.Iep2, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

// rkjpegd 的窗口缺失（在运行标志为真而窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的原因，调用者因此
//   不再补写"page directory switch, no step was written"
static uint32_t
vidEngJpgdNoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)
{
  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: jpgd job %u failed (window): pid %p, dir %llx: the window (0xFDB90000) is not mapped (%p); no "
           "register is written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, (PVOID)Dev->Vid.Jpegd, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

// VEPU121 核 n 的窗口缺失（在运行标志为真而四核共用的那个窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的
//   原因，调用者因此不再补写"page directory switch, no step was written"。四个包装只差核号，公共体不按核号分支
static uint32_t
vidEngJpegeNoWindowCore (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails, uint32_t Core)
{
  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: jpe%lu job %u failed (window): pid %p, dir %llx: the window (0xFDBA0000, core %u) is not mapped "
           "(%p); no register is written (n=%ld)", Core, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Core,
           (PVOID)Dev->Vid.Jpege, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

#define VID_JPEGE_NOWINDOW(N)                                                                             \
static uint32_t                                                                                           \
vidEngJpege##N##NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)                               \
{                                                                                                         \
  return vidEngJpegeNoWindowCore(Dev, J, Fails, (N));                                                     \
}

VID_JPEGE_NOWINDOW(0)
VID_JPEGE_NOWINDOW(1)
VID_JPEGE_NOWINDOW(2)
VID_JPEGE_NOWINDOW(3)

// RGA3 核 n 的窗口缺失（在运行标志为真而本核窗口先没了）：一笔寄存器都没有写、没有步号与读数。回非 0 的原因，调用者
//   因此不再补写"page directory switch, no step was written"。两个包装只差核号，公共体不按核号分支
static uint32_t
vidEngRga3NoWindowCore (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails, uint32_t Core)
{
  volatile UCHAR *Win = (Core == 0u) ? Dev->Vid.Rga30 : Dev->Vid.Rga31;

  if (Fails <= RKG_VID_SW_LOG_FIRST) {
    GpuLog('E', "video: rga%lu job %u failed (window): pid %p, dir %llx: the window (core %u) is not mapped (%p); no "
           "register is written (n=%ld)", Core, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Core, (PVOID)Win, Fails);
    (VOID)GpuLogPersistAsync();
  }
  return 1u;
}

#define VID_RGA3_NOWINDOW(N)                                                                              \
static uint32_t                                                                                           \
vidEngRga3##N##NoWindow (PGPU_DEVICE Dev, const RKG_VID_JOB *J, LONG Fails)                                \
{                                                                                                         \
  return vidEngRga3NoWindowCore(Dev, J, Fails, (N));                                                      \
}

VID_RGA3_NOWINDOW(0)
VID_RGA3_NOWINDOW(1)
// vidEngVencSnapOf：读编码结果的快照，按实际执行作业的核取窗口状态。
//   调用者独占（已出队），Ctx 与用户序号还能取。两个编码核共用它：执行核按作业的节点内引擎序取（RkgVidVencCoreOfOrd，
//   0 = 编码核 0、1 = 编码核 1），结果从实际执行它的那个核的窗口读——同一用户序号的作业在核 1 上执行时读核 1 的状态段。
//   单引擎的编码节点与单引擎路径（McEng = 0）恒读核 0，与改动之前同一份读数
static VOID
vidEngVencSnapOf (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus,
                  rkgpu_video_enc_result *Res)
{
  RtlZeroMemory(Res, sizeof(*Res));
  if (RkgVidVencCoreOfOrd(J->McEng) != 0u) {
    RkgVidVenc1ResultSnap(Dev, (uint32_t)J->FenceId, Verdict, Read, IsrStatus, Res);
  } else {
    RkgVidVencResultSnap(Dev, (uint32_t)J->FenceId, Verdict, Read, IsrStatus, Res);
  }
}

// 两个编码核的锁内快照（引擎描述的 EncSnap）：DPC 在 VidJobLock 内、出队之前读状态段，锁存进作业。失败作业随后在同一段
//   锁里做同步软复位（FailSoftReset），软复位会清 0x02C 与控制段，结果必须在它之前读；放锁之后 ResultPut 写环时用这份
//   锁存值。软件超时与清队列不经过 DPC 判定、没有锁存，ResultPut 照旧当场读
static VOID
vidEngVencEncSnap (PGPU_DEVICE Dev, RKG_VID_JOB *J, uint32_t Verdict, const uint32_t *IsrStatus)
{
  vidEngVencSnapOf(Dev, J, Verdict, 1u, IsrStatus, &J->EncSnap);
  J->HaveEncSnap = 1u;
}

static VOID
vidEngVencResultPut (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus)
{
  rkgpu_video_enc_result Res;

  if (J->HaveEncSnap != 0u) {
    Res = J->EncSnap;
  } else {
    vidEngVencSnapOf(Dev, J, Verdict, Read, IsrStatus, &Res);
  }
  RkgVidEncResPut(Dev, (PRKG_CONTEXT)J->Ctx, J->VmSeq, J->RingSeq, J->UserSeq, &Res);
}

// 解码引擎的结果环写入回调（单元 1、2、4、5 共用；≤ DISPATCH_LEVEL）：
//   经 RkgVidDecResultBuild 生成解码结果项；未包含用户序号（3088 字节提交、无私有数据的空提交或长度拒绝）或 UserSeq 为 0 时直接返回。
//   VDPU381 的作业在 DPC 判定时锁存了码流错误，经 RkgVidDecResultErrSet 一并写进结果项；其余单元三个字段为 0。
static VOID
vidEngDecResultPut (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus)
{
  rkgpu_video_dec_result Res;
  uint32_t               HasSeq = ((J->Flags & RKG_VID_JOB_F_USERSEQ) != 0u) ? 1u : 0u;
  uint32_t               HasFault = ((J->Flags & RKG_VID_JOB_F_FAULT) != 0u) ? 1u : 0u;

  RtlZeroMemory(&Res, sizeof(Res));
  if (RkgVidDecResultBuild(HasSeq, (uint64_t)J->UserSeq, (uint32_t)J->FenceId, HasFault, Verdict, Read, IsrStatus,
                           J->FaultStatus, J->FaultMmu, &Res) == 0u) {
    return;
  }
  RkgVidDecResultErrSet(&Res, J->HaveDecErr, J->DecStreamErr, J->DecErrMbs);
  RkgVidDecResPut(Dev, (PRKG_CONTEXT)J->Ctx, J->VmSeq, J->RingSeq, J->UserSeq, &Res);
}

// IEP2 的结果环写入回调（引擎 13；≤ DISPATCH_LEVEL）：
//   判定之后、上报之前经 RkgVidIepResultSnap（video_iep2_hw.c）读回检测寄存器并按用户序号写进所属上下文的结果环。
//   Read 为真、IEP2 在运行且窗口已映射时每作业读 42～58 个检测寄存器（0x400～0x434、2 × min(区数, 8) 个 OSD 寄存器、
//   0x480～0x4EC），否则一笔寄存器都不读、ReadOk 为 0（判定照填）。不取 CtlLock：读的是本单元窗口，写的是内存里的环。
//   未包含用户序号（提交私有数据不足 16408 字节）或 UserSeq 为 0 时照旧写环（序号 0 的项查不到），与编码一侧相同。
static VOID
vidEngIep2ResultPut (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read, const uint32_t *IsrStatus)
{
  rkgpu_video_iep_result Res;

  RtlZeroMemory(&Res, sizeof(Res));
  RkgVidIepResultSnap(Dev, (uint32_t)J->FenceId, Verdict, Read, IsrStatus, &Res);
  RkgVidIepResPut(Dev, (PRKG_CONTEXT)J->Ctx, J->VmSeq, J->RingSeq, J->UserSeq, &Res);
}

// VEPU121 四核的结果读回（引擎描述的 EncSnap 与 ResultPut）：DPC 在 VidJobLock 内、出队清忙标志之前经 EncSnap 调用
//   RkgVidJpegeResultSnap 锁存 0x0D4 与 0x1A0（缓冲满时同步清零本核 0x19C、0x0D8 并写 0x1B4 清除位），放锁后再由
//   ResultPut 写进上下文结果环；非 DPC 收尾路径（软件超时、清队列）未走 EncSnap 时由 ResultPut 直接调用同一份读回。
//   当作业以完成结束且 0x1B4 带 bit5（输出缓冲满）时，每核首次输出一行 I 级日志写明核号、栅栏号、0x1B4 原值、BsBytes
//   读回值及同步静默寄存器且不复位引擎的处置，后续仅计数（每次启动设备在 RkgVidInflightReset 清零）。
static volatile LONG s_vidJpeBufFullCount[RKG_VID_JPEGE_CORES];

static VOID
vidEngJpegeEncSnapCore (PGPU_DEVICE Dev, RKG_VID_JOB *J, uint32_t Verdict, const uint32_t *IsrStatus, uint32_t Core)
{
  RtlZeroMemory(&J->EncSnap, sizeof(J->EncSnap));
  RkgVidJpegeResultSnap(Dev, Core, (uint32_t)J->FenceId, Verdict, 1u, IsrStatus, &J->EncSnap);
  J->HaveEncSnap = 1u;
}

static VOID
vidEngJpegeResultPutCore (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read,
                          const uint32_t *IsrStatus, uint32_t Core)
{
  rkgpu_video_enc_result Res;

  if (J->HaveEncSnap != 0u) {
    Res = J->EncSnap;
  } else {
    RtlZeroMemory(&Res, sizeof(Res));
    RkgVidJpegeResultSnap(Dev, Core, (uint32_t)J->FenceId, Verdict, Read, IsrStatus, &Res);
  }
  RkgVidEncResPut(Dev, (PRKG_CONTEXT)J->Ctx, J->VmSeq, J->RingSeq, J->UserSeq, &Res);
  if ((Verdict == RKG_VID_JOB_DONE) && (IsrStatus != NULL) &&
      ((*IsrStatus & RKG_VID_JPEGE_JOB_BUF_FULL_BIT) != 0u) && (Core < RKG_VID_JPEGE_CORES)) {
    if (InterlockedIncrement(&s_vidJpeBufFullCount[Core]) == 1) {
      GpuLog('I', "video: jpe%lu job %u buffer full: pid %p, 0x1b4 = 0x%08x, bs_bytes %u (read_ok %u); "
             "core registers quiesced and result written back, no engine reset; first time, later ones are only counted",
             (ULONG)Core, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, *IsrStatus, Res.BsBytes, Res.ReadOk);
    }
  }
}

#define VID_JPEGE_RESULT_PUT(N)                                                                             \
static VOID                                                                                                 \
vidEngJpege##N##EncSnap (PGPU_DEVICE Dev, RKG_VID_JOB *J, uint32_t Verdict, const uint32_t *IsrStatus)      \
{                                                                                                           \
  vidEngJpegeEncSnapCore(Dev, J, Verdict, IsrStatus, (N));                                                  \
}                                                                                                           \
static VOID                                                                                                 \
vidEngJpege##N##ResultPut (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Verdict, uint32_t Read,           \
                           const uint32_t *IsrStatus)                                                        \
{                                                                                                           \
  vidEngJpegeResultPutCore(Dev, J, Verdict, Read, IsrStatus, (N));                                           \
}

VID_JPEGE_RESULT_PUT(0)
VID_JPEGE_RESULT_PUT(1)
VID_JPEGE_RESULT_PUT(2)
VID_JPEGE_RESULT_PUT(3)

// ---- vdec0 的日志行 ----
static VOID
vidLogVdec0Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前两组 IOMMU 的状态：上一个作业留下的页错误或停顿在这里就能看到 */
  vidMmuSnap(Dev, &Mmu);
  GpuLog('D', "vdec: job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x dte 0x%08x/0x%08x", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa, RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps,
         Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Dte[0], Mmu.Dte[1]);
}

static VOID
vidLogVdec0SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidMmuSnap(Dev, &Mmu);
  GpuLog('E', "vdec: job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x/0x%08x dte 0x%08x/0x%08x; the "
         "start bit is not written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group,
         Sw->Seq.Step, RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls,
         Mmu.Status[0], Mmu.Status[1], Mmu.Dte[0], Mmu.Dte[1], Fails);
}

static VOID
vidLogVdec0Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：两组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidMmuSnap(Dev, &Mmu);
  GpuLog('D', "vdec: job %u page directory switched: dte 0x%08x read back 0x%08x/0x%08x, iommu status "
         "0x%08x/0x%08x; paging was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x",
         J->FenceId, Dte, Mmu.Dte[0], Mmu.Dte[1], Mmu.Status[0], Mmu.Status[1], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 0x380、置起的错误位、解码核的出错状态字与两组 IOMMU 的读数
static VOID
vidLogVdec0Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                 const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  vidMmuSnap(Dev, &Mmu);
  GpuLog('E', "vdec: job %u failed (%s): pid %p, 0x380 = 0x%08x, fail bits 0x%08x, 0x384/0x388/0x38C = "
         "0x%08x/0x%08x/0x%08x, error mb x %u y %u; iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x "
         "fault addr 0x%08x/0x%08x; the video engine is reset before the next job",
         S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Err->Raw[0],
         Err->Raw[1], Err->Raw[2], Err->ErrMbX, Err->ErrMbY, Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0],
         Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Iova[0], Mmu.Iova[1]);
}

static VOID
vidLogVdec0PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "vdec: job %u hit an IOMMU fault (0x380 = 0x%08x, INT_STATUS 0x%08x): the job stays at the head of "
         "the queue and the video engine is reset; node %u stalls until then",
         S->FenceId, Status, Fault, (ULONG)vidJobNodeOf(Dev, EngIx));
}

static VOID
vidLogVdec0PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "vdec: page fault group %u addr 0x%08x with no job in flight: counted, not reported (there is no "
         "fence to attribute it to); the unit is reset to reopen paging and unmask the two groups", Group, F->Iova);
}

static VOID
vidLogVdec0PfRange (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart, ULONG64 ResvSize)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "vdec: page fault addr 0x%08x is outside the shadow range (4 GiB, the kernel reservation "
         "[0x%llx, 0x%llx) or above 0xFFE00000): reported as a page fault, the write table gave the address",
         F->Iova, ResvStart, ResvStart + ResvSize);
}

static VOID
vidLogVdec0PfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                    uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Status);
  GpuLog('E', "vdec: page fault group %u addr 0x%08x%s (STATUS 0x%08x): pid %p ctx %p fence %u, reported after the "
         "completion", Group, F->Iova, (F->Write != 0u) ? " write" : " read", PfStatus, (PVOID)(ULONG_PTR)S->Pid,
         S->Ctx, S->FenceId);
}

static VOID
vidLogVdec0PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('D', "vdec: page fault group %u addr 0x%08x while the engine is being reset: counted, not reported", Group,
         F->Iova);
}

static VOID
vidLogVdec0PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)
{
  UNREFERENCED_PARAMETER(EngIx);
  if (Sent == FALSE) {
    GpuLog('E', "vdec: page fault group %lu addr 0x%08x (kind %lu, fence %u) not reported: the synchronize routine is "
           "not available", P->Group, P->Iova, P->Kind, P->Fence);
    return;
  }
  GpuLog('I', "vdec: page fault reported: group %lu addr 0x%08x%s, fence %u process %p (reported %ld)", P->Group,
         P->Iova, (P->Write != 0ul) ? " write" : " read", P->Fence, P->Process, P->Reported);
}

// ---- vdec1（引擎 3）的日志行：行文与 vdec0 相同，两组 IOMMU 的读数换成 vdec1 的（vidEngVdec1MmuSnap）。页错误的
//      各行、拒绝启动与补写行不读 IOMMU，与 vdec0 共用同一批函数
static VOID
vidLogVdec1Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前两组 IOMMU 的状态：上一个作业留下的页错误或停顿在这里就能看到 */
  vidEngVdec1MmuSnap(Dev, &Mmu);
  GpuLog('D', "vdec: job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x dte 0x%08x/0x%08x", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa, RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps,
         Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Dte[0], Mmu.Dte[1]);
}

static VOID
vidLogVdec1SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngVdec1MmuSnap(Dev, &Mmu);
  GpuLog('E', "vdec: job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x/0x%08x dte 0x%08x/0x%08x; the "
         "start bit is not written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group,
         Sw->Seq.Step, RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls,
         Mmu.Status[0], Mmu.Status[1], Mmu.Dte[0], Mmu.Dte[1], Fails);
}

static VOID
vidLogVdec1Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：两组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngVdec1MmuSnap(Dev, &Mmu);
  GpuLog('D', "vdec: job %u page directory switched: dte 0x%08x read back 0x%08x/0x%08x, iommu status "
         "0x%08x/0x%08x; paging was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x",
         J->FenceId, Dte, Mmu.Dte[0], Mmu.Dte[1], Mmu.Status[0], Mmu.Status[1], Sw->PagingOff, Sw->FaultAck);
}

static VOID
vidLogVdec1Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                 const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  vidEngVdec1MmuSnap(Dev, &Mmu);
  GpuLog('E', "vdec: job %u failed (%s): pid %p, 0x380 = 0x%08x, fail bits 0x%08x, 0x384/0x388/0x38C = "
         "0x%08x/0x%08x/0x%08x, error mb x %u y %u; iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x "
         "fault addr 0x%08x/0x%08x; the video engine is reset before the next job",
         S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Err->Raw[0],
         Err->Raw[1], Err->Raw[2], Err->ErrMbX, Err->ErrMbY, Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0],
         Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Iova[0], Mmu.Iova[1]);
}

// ---- AV1（引擎 1）的日志行：VSI 的 PTA 代替两组的 DTE_ADDR，故障是 VSI 的三个状态位（不区分种类与读写） ----
static VOID
vidLogAv1Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  UNREFERENCED_PARAMETER(Dev);
  /* 记下写进 0x38C 的影子 PTA 页地址与第二段的笔数（VSI 的读数在切换失败与成功两行里） */
  GpuLog('D', "vdec: job %u start: pid %p, %u entry(ies), pta 0x%08x, %u step(s)", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Count, (uint32_t)J->ShadPa, Steps);
}

static VOID
vidLogAv1SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  UNREFERENCED_PARAMETER(Dev);
  if (Sw->Why != RKG_VID_AV1_VSI_WHY_NONE) {
    /* 写寄存器之前就失败（PTA 为 0、超过 32 位或 VSI 窗口没有映射）：没有步号、寄存器与读数可写 */
    GpuLog('E', "vdec: job %u failed (vsi page directory switch): pid %p, pta 0x%llx: %s; the start bit is not "
           "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, RkgVidAv1VsiWhyName(Sw->Why), Fails);
    return;
  }
  GpuLog('E', "vdec: job %u failed (vsi page directory switch): pid %p, pta 0x%08x: step %u (%s) reg 0x%03x "
         "expected 0x%08x last 0x%08x after %u read(s); the start bit is not written (n=%ld)", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, Dte, Sw->Seq.Step, RkgVidAv1VsiStepName(Sw->Seq.Step), Sw->Seq.Off,
         Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Fails);
}

static VOID
vidLogAv1Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Sw);
  /* VSI 的读回只有一个点：0x388 的 bit0 为 1 说明分页在切换之后仍然打开（关闭时这一次启动已经失败） */
  GpuLog('D', "vdec: job %u vsi page directory switched: pta 0x%08x, paging is on", J->FenceId, Dte);
}

// 失败行只写 swreg1：0x380、两组 IOMMU 与解码核的出错状态字都只属于 vdec0
static VOID
vidLogAv1Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
               const RKG_VID_DEC_ERR *Err)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Err);
  GpuLog('E', "vdec: job %u failed (%s): pid %p, swreg1 = 0x%08x, fail bits 0x%08x; the video engine is reset "
         "before the next job", S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status,
         FailBits);
}

static VOID
vidLogAv1PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  UNREFERENCED_PARAMETER(Fault);
  GpuLog('E', "vdec: job %u hit an AV1 fault (swreg1 = 0x%08x, vsi fault): the job stays at the head of the "
         "queue; node %u stalls until the engine is reset", S->FenceId, Status, (ULONG)vidJobNodeOf(Dev, EngIx));
}

static VOID
vidLogAv1PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Group);
  GpuLog('W', "vdec: engine %lu (node %u): vsi fault status 0x%08x addr 0x%08x with no job in flight: counted, "
         "not reported (there is no fence to attribute it to)", (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), F->Kind,
         F->Iova);
}

static VOID
vidLogAv1PfRange (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart, ULONG64 ResvSize)
{
  GpuLog('W', "vdec: engine %lu (node %u): vsi fault addr 0x%08x is outside the shadow range (4 GiB, the "
         "kernel reservation [0x%llx, 0x%llx) or above 0xFFE00000): reported as a page fault, the write table "
         "gave the address", (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), F->Iova, ResvStart, ResvStart + ResvSize);
}

// 故障地址取 0x380 的读数；进程与上下文按值写进这一行
static VOID
vidLogAv1PfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                  uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Group);
  UNREFERENCED_PARAMETER(Status);
  UNREFERENCED_PARAMETER(PfStatus);
  GpuLog('E', "vdec: job %u AV1 page fault: vsi status 0x%08x addr 0x%08x, pid %p ctx %p fence %u, reported after "
         "the completion", S->FenceId, F->Kind, F->Iova, (PVOID)(ULONG_PTR)S->Pid, S->Ctx, S->FenceId);
}

static VOID
vidLogAv1PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Group);
  GpuLog('D', "vdec: engine %lu (node %u): vsi fault status 0x%08x addr 0x%08x while the engine is being reset: "
         "counted, not reported", (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), F->Kind, F->Iova);
}

static VOID
vidLogAv1PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)
{
  if (Sent == FALSE) {
    GpuLog('E', "vdec: engine %lu (node %u): AV1 page fault addr 0x%08x (vsi status 0x%08x, fence %u) not reported: "
           "the synchronize routine is not available", (ULONG)EngIx, P->Node, P->Iova, P->Kind, P->Fence);
    return;
  }
  GpuLog('I', "vdec: engine %lu (node %u): AV1 page fault reported: vsi status 0x%08x addr 0x%08x, fence %u process "
         "%p (reported %ld)", (ULONG)EngIx, P->Node, P->Kind, P->Iova, P->Fence, P->Process, P->Reported);
}

// ---- 编码核 0（引擎 2）的日志行：第 2 版影子目录写进它自己的两组 DTE_ADDR，状态读数是 0x02C ----
static VOID
vidLogVencStart (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('D', "vdec: job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s)", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa, RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps);
}

static VOID
vidLogVencSwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  UNREFERENCED_PARAMETER(Dev);
  if (Sw->Why != RKG_VID_VENC_SW_WHY_NONE) {
    /* 写寄存器之前就失败（组窗口没有映射），没有步号与读数可写 */
    GpuLog('E', "vdec: job %u failed (encoding page directory switch): pid %p, dir %llx: %s; the start bit is not "
           "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, RkgVidVencSwWhyName(Sw->Why), Fails);
    return;
  }
  GpuLog('E', "vdec: job %u failed (encoding page directory switch): pid %p, dir %llx dte 0x%08x: group %u step "
         "%u (%s) reg 0x%x expected 0x%08x last 0x%08x after %u read(s); the start bit is not written (n=%ld)",
         J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Fails);
}

static VOID
vidLogVencSwitched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  UNREFERENCED_PARAMETER(Dev);
  /* 两组的 DTE_ADDR 由切换表读回核对，这里只记读回的值与两组进入时的状态 */
  GpuLog('D', "vdec: job %u encoding page directory switched: dte 0x%08x; paging was off on group mask 0x%x, "
         "pending fault acknowledged on group mask 0x%x", J->FenceId, Dte, Sw->PagingOff, Sw->FaultAck);
}

// 失败行只写 0x02C 的读数与置起的位；两组 IOMMU 的读数由复位开始那一行给（vidRecoverRun）
static VOID
vidLogVencFail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                const RKG_VID_DEC_ERR *Err)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Err);
  GpuLog('E', "video: venc job %u failed (%s): pid %p, 0x02c = 0x%08x, fail bits 0x%08x; the encoder is reset "
         "before the next job", S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits);
}

static VOID
vidLogVencPfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: venc page fault group %u addr 0x%08x with no job in flight: counted, not reported (there "
         "is no fence to attribute it to); the encoder is reset to reopen paging and unmask the two groups", Group,
         F->Iova);
}

static VOID
vidLogVencPfRange (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart, ULONG64 ResvSize)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: venc page fault addr 0x%08x is outside the shadow range (4 GiB, the kernel reservation "
         "[0x%llx, 0x%llx) or above 0xFFE00000): reported as a page fault, the write table gave the address",
         F->Iova, ResvStart, ResvStart + ResvSize);
}

// 两组的 INT_MASK 已由 ISR 写 0：作业照常执行到硬件看门狗或软件超时，之后复位（描述的 PfWaitEnd）
static VOID
vidLogVencPfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                   uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: venc page fault group %lu addr 0x%08x%s (STATUS 0x%08x, 0x02c = 0x%08x): pid %p ctx %p fence %u; "
         "the group is masked and the job is left to the hardware watchdog or the software budget (1.2 s), then the encoder is "
         "reset", (ULONG)Group, F->Iova, (F->Write != 0u) ? " write" : " read", PfStatus, Status,
         (PVOID)(ULONG_PTR)S->Pid, S->Ctx, S->FenceId);
}

static VOID
vidLogVencPfEnd (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group, ULONG Iova)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: venc job %u ended by the hardware watchdog after a page fault (0x02c = 0x%08x, group %u addr "
         "0x%08x): pid %p; reported failed, the encoder is reset before the next job and the page fault is "
         "reported after that", S->FenceId, Status, Group, Iova, (PVOID)(ULONG_PTR)S->Pid);
}

static VOID
vidLogVencPfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)
{
  UNREFERENCED_PARAMETER(EngIx);
  if (Sent == FALSE) {
    GpuLog('E', "video: venc page fault group %lu addr 0x%08x (kind %lu, fence %u, node %u) not reported: the "
           "synchronize routine is not available", P->Group, P->Iova, P->Kind, P->Fence, P->Node);
    return;
  }
  GpuLog('I', "video: venc page fault reported: group %lu addr 0x%08x%s, fence %u process %p (reported %ld)",
         P->Group, P->Iova, (P->Write != 0ul) ? " write" : " read", P->Fence, P->Process, P->Reported);
}

// ---- 编码核 1（引擎 4）的日志行：判定与动作用核 0 的同一份，行文把 "venc" 换成 "venc1"（两个核各有自己的窗口、
//   页错误现场与结果环，日志里要分得开）。作业开始、切换失败、切换完成三行与核 0 共用（不读窗口）
static VOID
vidLogVenc1Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                 const RKG_VID_DEC_ERR *Err)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(Err);
  GpuLog('E', "video: venc1 job %u failed (%s): pid %p, 0x02c = 0x%08x, fail bits 0x%08x; encoder core 1 is reset "
         "before the next job", S->FenceId, RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits);
}

static VOID
vidLogVenc1PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: venc1 page fault group %u addr 0x%08x with no job in flight: counted, not reported (there "
         "is no fence to attribute it to); encoder core 1 is reset to reopen paging and unmask the two groups", Group,
         F->Iova);
}

static VOID
vidLogVenc1PfRange (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, ULONG64 ResvStart, ULONG64 ResvSize)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: venc1 page fault addr 0x%08x is outside the shadow range (4 GiB, the kernel reservation "
         "[0x%llx, 0x%llx) or above 0xFFE00000): reported as a page fault, the write table gave the address",
         F->Iova, ResvStart, ResvStart + ResvSize);
}

// 两组的 INT_MASK 已由 ISR 写 0：作业照常执行到硬件看门狗或软件超时，之后复位（描述的 PfWaitEnd）
static VOID
vidLogVenc1PfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                    uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: venc1 page fault group %lu addr 0x%08x%s (STATUS 0x%08x, 0x02c = 0x%08x): pid %p ctx %p fence %u; "
         "the group is masked and the job is left to the hardware watchdog or the software budget (1.2 s), then encoder core 1 is "
         "reset", (ULONG)Group, F->Iova, (F->Write != 0u) ? " write" : " read", PfStatus, Status,
         (PVOID)(ULONG_PTR)S->Pid, S->Ctx, S->FenceId);
}

static VOID
vidLogVenc1PfEnd (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group, ULONG Iova)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: venc1 job %u ended by the hardware watchdog after a page fault (0x02c = 0x%08x, group %u addr "
         "0x%08x): pid %p; reported failed, encoder core 1 is reset before the next job and the page fault is "
         "reported after that", S->FenceId, Status, Group, Iova, (PVOID)(ULONG_PTR)S->Pid);
}

static VOID
vidLogVenc1PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)
{
  UNREFERENCED_PARAMETER(EngIx);
  if (Sent == FALSE) {
    GpuLog('E', "video: venc1 page fault group %lu addr 0x%08x (kind %lu, fence %u, node %u) not reported: the "
           "synchronize routine is not available", P->Group, P->Iova, P->Kind, P->Fence, P->Node);
    return;
  }
  GpuLog('I', "video: venc1 page fault reported: group %lu addr 0x%08x%s, fence %u process %p (reported %ld)",
         P->Group, P->Iova, (P->Write != 0ul) ? " write" : " read", P->Fence, P->Process, P->Reported);
}

// ---- VDPU121（引擎 5）的日志行：状态读数是 0x4DC，组只有一组。页错误的现场、越界与上报三行与 vdec0 共用（行文不读
//      窗口，组号与地址由现场给）
static VOID
vidLogV121Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngV121MmuSnap(Dev, &Mmu);
  GpuLog('D', "video: v121 job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x raw 0x%08x mask 0x%08x dte 0x%08x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogV121SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngV121MmuSnap(Dev, &Mmu);
  GpuLog('E', "video: v121 job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not "
         "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogV121Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngV121MmuSnap(Dev, &Mmu);
  GpuLog('D', "video: v121 job %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging "
         "was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x", J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 0x4DC 的读数、置起的错误位与那一组 IOMMU 的读数。VDPU121 没有可读的出错状态字（DecErrSnap 为 NULL）
static VOID
vidLogV121Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngV121MmuSnap(Dev, &Mmu);
  GpuLog('E', "video: v121 job %u failed (%s): pid %p, 0x4dc = 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw "
         "0x%08x mask 0x%08x fault addr 0x%08x; the vdp121 unit is reset before the next job", S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0]);
}

static VOID
vidLogV121PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "video: v121 job %u hit an IOMMU fault (0x4dc = 0x%08x, INT_STATUS 0x%08x): the job stays at the head "
         "of the queue and the vdp121 unit is reset; node %u stalls until then", S->FenceId, Status, Fault,
         (ULONG)vidJobNodeOf(Dev, EngIx));
}

static VOID
vidLogV121PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: v121 iommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence "
         "to attribute it to); the vdp121 unit is reset to reopen paging and unmask the group", Group, F->Iova);
}

static VOID
vidLogV121PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('D', "video: v121 iommu group %u addr 0x%08x while the vdp121 unit is being reset: counted, not reported",
         Group, F->Iova);
}

// ---- 生命周期的五行（RkgVidJobInit、RkgVidRstInit、RkgVidRstDone）--------------------------------------------------
// vdec0 的行先于另两个引擎定型，行首是 "vdec:"、不写引擎号与节点序；AV1 与编码核 0 共用 "vdec: engine <n> (node <m>):"
//   一套，后半句与 vdec0 只差在工作项分配失败一行的对象（"the video unit" / "that engine"）
static uint32_t vidJobNodeOf(PGPU_DEVICE Dev, uint32_t EngIx);
static BOOLEAN  vidEngRunning(PGPU_DEVICE Dev, uint32_t EngIx);

static VOID
vidLogVdec0QueueReady (PGPU_DEVICE Dev, ULONG EngIx)
{
  GpuLog('I', "vdec: job queue on device %p ready (one job at a time, completions reported on node %u)", Dev,
         (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
}

static VOID
vidLogEngQueueReady (PGPU_DEVICE Dev, ULONG EngIx)
{
  GpuLog('I', "vdec: job queue on device %p ready (engine %lu, one job at a time, completions reported on node %u)",
         Dev, EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
}

// 编码核 0 的队列在编码未上电时只建不写行：VideoEnc 为 0 时的日志与并入编码之前逐字相同
static VOID
vidLogVencQueueReady (PGPU_DEVICE Dev, ULONG EngIx)
{
  if (vidEngRunning(Dev, (uint32_t)EngIx) == FALSE) {
    return;
  }
  vidLogEngQueueReady(Dev, EngIx);
}

static VOID
vidLogVdec0RstFlag (PGPU_DEVICE Dev, ULONG EngIx, BOOLEAN Cleared)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  if (Cleared != FALSE) {
    GpuLog('D', "vdec: the waiting-for-reset flag left by the previous power cycle is cleared (the queue is empty)");
  } else {
    GpuLog('W', "vdec: the waiting-for-reset flag is kept at power on: the queue still holds a job (a faulted one "
           "at the head)");
  }
}

static VOID
vidLogEngRstFlag (PGPU_DEVICE Dev, ULONG EngIx, BOOLEAN Cleared)
{
  if (Cleared != FALSE) {
    GpuLog('D', "vdec: engine %lu (node %u): the waiting-for-reset flag left by the previous power cycle is "
           "cleared (the queue is empty)", EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
  } else {
    GpuLog('W', "vdec: engine %lu (node %u): the waiting-for-reset flag is kept at power on: the queue still holds "
           "a job (a faulted one at the head)", EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
  }
}

static VOID
vidLogVdec0RstWorkFail (PGPU_DEVICE Dev, ULONG EngIx)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('E', "vdec: the engine reset work item could not be allocated: a job timeout cannot reset the video unit "
         "until the device restarts (the same reason is only counted after this)");
}

static VOID
vidLogEngRstWorkFail (PGPU_DEVICE Dev, ULONG EngIx)
{
  GpuLog('E', "vdec: engine %lu (node %u): the engine reset work item could not be allocated: a job timeout "
         "cannot reset that engine until the device restarts (the same reason is only counted after this)",
         EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
}

static VOID
vidLogVdec0RstWorkKept (PGPU_DEVICE Dev, ULONG EngIx, PVOID Work)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "vdec: the engine reset work item is still queued %lu ms after the stop request: it is kept (%p) and "
         "reused by the next power on", (ULONG)RKG_VID_RST_WAIT_ROUNDS, Work);
}

static VOID
vidLogEngRstWorkKept (PGPU_DEVICE Dev, ULONG EngIx, PVOID Work)
{
  GpuLog('W', "vdec: engine %lu (node %u): the engine reset work item is still queued %lu ms after the stop "
         "request: it is kept (%p) and reused by the next power on", EngIx,
         (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx), (ULONG)RKG_VID_RST_WAIT_ROUNDS, Work);
}

static const VID_ENG_LOG vidLogVdec0 = {
  .ShadWord = "dir ", .Start = vidLogVdec0Start, .SwFail = vidLogVdec0SwFail, .Switched = vidLogVdec0Switched,
  .Fail = vidLogVdec0Fail, .PfHit = vidLogVdec0PfHit, .PfNoJob = vidLogVdec0PfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogVdec0PfScene, .PfInReset = vidLogVdec0PfInReset, .PfEnd = NULL, .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogVdec0QueueReady, .RstFlag = vidLogVdec0RstFlag, .RstWorkFail = vidLogVdec0RstWorkFail,
  .RstWorkKept = vidLogVdec0RstWorkKept,
};

static const VID_ENG_LOG vidLogAv1 = {
  .ShadWord = "pta 0x", .Start = vidLogAv1Start, .SwFail = vidLogAv1SwFail, .Switched = vidLogAv1Switched,
  .Fail = vidLogAv1Fail, .PfHit = vidLogAv1PfHit, .PfNoJob = vidLogAv1PfNoJob, .PfRange = vidLogAv1PfRange,
  .PfScene = vidLogAv1PfScene, .PfInReset = vidLogAv1PfInReset, .PfEnd = NULL, .PfReport = vidLogAv1PfReport,
  .QueueReady = vidLogEngQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

// 编码核 0 没有"第一次判出故障"与"复位期间到达"两行：第一次故障的那一行就是记录现场的那一行，复位期间只计数
static const VID_ENG_LOG vidLogVenc = {
  .ShadWord = "dir ", .Start = vidLogVencStart, .SwFail = vidLogVencSwFail, .Switched = vidLogVencSwitched,
  .Fail = vidLogVencFail, .PfHit = NULL, .PfNoJob = vidLogVencPfNoJob, .PfRange = vidLogVencPfRange,
  .PfScene = vidLogVencPfScene, .PfInReset = NULL, .PfEnd = vidLogVencPfEnd, .PfReport = vidLogVencPfReport,
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

// vdec1 的日志行：四个读 IOMMU 的行文用 vdec1 自己的（vidLogVdec1*），页错误各行与 vdec0 共用（行文不读窗口），
//   生命周期四行用引擎号与节点序的那一套（"vdec: engine 3 (node 1): ..."）。vdec1 收作业之后这些行才会出现
static const VID_ENG_LOG vidLogVdec1 = {
  .ShadWord = "dir ", .Start = vidLogVdec1Start, .SwFail = vidLogVdec1SwFail, .Switched = vidLogVdec1Switched,
  .Fail = vidLogVdec1Fail, .PfHit = vidLogVdec0PfHit, .PfNoJob = vidLogVdec0PfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogVdec0PfScene, .PfInReset = vidLogVdec0PfInReset, .PfEnd = NULL, .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogEngQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

// 编码核 1 的日志行：作业开始、切换失败、切换完成三行与核 0 共用（行文不读窗口），失败与页错误各行用核 1 自己的
//   （vidLogVenc1*），生命周期四行用引擎号与节点序的那一套（"vdec: engine 4 (node <编码节点序>): ..."）
static const VID_ENG_LOG vidLogVenc1 = {
  .ShadWord = "dir ", .Start = vidLogVencStart, .SwFail = vidLogVencSwFail, .Switched = vidLogVencSwitched,
  .Fail = vidLogVenc1Fail, .PfHit = NULL, .PfNoJob = vidLogVenc1PfNoJob, .PfRange = vidLogVenc1PfRange,
  .PfScene = vidLogVenc1PfScene, .PfInReset = NULL, .PfEnd = vidLogVenc1PfEnd, .PfReport = vidLogVenc1PfReport,
  .QueueReady = vidLogEngQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

// VDPU121 的日志行：开始、切换失败与切换完成、失败、页错误各行用本单元自己的（vidLogV121*），越界与上报两行与 vdec0
//   共用；生命周期四行用引擎号与节点序的那一套（"vdec: engine 5 (node <节点序>): ..."）。队列就绪一行在 VDPU121 没有
//   上电时不写（与编码核同一做法）
static const VID_ENG_LOG vidLogV121 = {
  .ShadWord = "dir ", .Start = vidLogV121Start, .SwFail = vidLogV121SwFail, .Switched = vidLogV121Switched,
  .Fail = vidLogV121Fail, .PfHit = vidLogV121PfHit, .PfNoJob = vidLogV121PfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogVdec0PfScene, .PfInReset = vidLogV121PfInReset, .PfEnd = NULL, .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

// ---- IEP2（引擎 13）的日志行：状态读数是 0x028 的 INT_STS（ISR 在清源之前存下的值），组只有一组（窗口内 +0x800）。
//      页错误之后不立刻复位（描述的 PfWaitEnd 为 TRUE，照厂商）：两组屏蔽由 ISR 写 0，作业执行到硬件超时之后按失败
//      上报，再复位；因此写"记录现场"与"硬件看门狗结束作业"两行（与编码核同一支）。越界与上报两行与 vdec0 共用
//      （行文不读窗口，组号与地址由现场给）；生命周期四行用引擎号与节点序的那一套
static VOID
vidEngIep2MmuSnap (PGPU_DEVICE Dev, VID_MMU_SNAP *S)
{
  uint32_t G;

  for (G = 0u; G < RKG_VID_MMU_GROUPS; G++) {
    S->Status[G] = 0xFFFFFFFFu;
    S->Raw[G] = 0xFFFFFFFFu;
    S->Mask[G] = 0xFFFFFFFFu;
    S->Iova[G] = 0xFFFFFFFFu;
    S->Dte[G] = 0xFFFFFFFFu;
  }
  if ((Dev->Vid.Unit[RKG_VID_UNIT_IEP2].Running == FALSE) || (Dev->Vid.Iep2 == NULL)) {
    return;
  }
  S->Status[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_STATUS));
  S->Raw[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_RAWSTAT));
  S->Mask[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_INT_MASK));
  S->Iova[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_PAGE_FAULT));
  S->Dte[0] = READ_REGISTER_ULONG((volatile ULONG *)(Dev->Vid.Iep2 + RKG_VID_IEP2_MMU_BASE + RKG_VID_MMU_DTE_ADDR));
}

static VOID
vidLogIep2Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngIep2MmuSnap(Dev, &Mmu);
  GpuLog('D', "video: iep2 job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x raw 0x%08x mask 0x%08x dte 0x%08x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogIep2SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngIep2MmuSnap(Dev, &Mmu);
  GpuLog('E', "video: iep2 job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not "
         "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogIep2Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngIep2MmuSnap(Dev, &Mmu);
  GpuLog('D', "video: iep2 job %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging "
         "was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x", J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 INT_STS 的读数（ISR 存下的）、置起的错误位与那一组 IOMMU 的读数。IEP2 没有可读的出错状态字
static VOID
vidLogIep2Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngIep2MmuSnap(Dev, &Mmu);
  GpuLog('E', "video: iep2 job %u failed (%s): pid %p, int_sts 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw "
         "0x%08x mask 0x%08x fault addr 0x%08x; the iep2 unit is reset before the next job", S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0]);
}

// 页错误之后不立刻复位（PfWaitEnd 为 TRUE）：一组的 INT_MASK 已由 ISR 写 0，作业照常执行到硬件超时（每个作业都写了
//   0x83FFFFFF），之后按失败上报并复位。这一行写现场，与编码核的同一支同形
static VOID
vidLogIep2PfScene (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
                   uint32_t Status, uint32_t PfStatus)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: iep2 page fault group %lu addr 0x%08x%s (STATUS 0x%08x, int_sts 0x%08x): pid %p ctx %p fence "
         "%u; the group is masked and the job is left to the hardware timeout, then the iep2 unit is reset",
         (ULONG)Group, F->Iova, (F->Write != 0u) ? " write" : " read", PfStatus, Status, (PVOID)(ULONG_PTR)S->Pid,
         S->Ctx, S->FenceId);
}

static VOID
vidLogIep2PfEnd (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group, ULONG Iova)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "video: iep2 job %u ended by the hardware timeout after a page fault (int_sts 0x%08x, group %lu addr "
         "0x%08x): pid %p; reported failed, the iep2 unit is reset before the next job and the page fault is "
         "reported after that", S->FenceId, Status, Group, Iova, (PVOID)(ULONG_PTR)S->Pid);
}

static VOID
vidLogIep2PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: iep2 iommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence "
         "to attribute it to); the iep2 unit is reset to reopen paging and unmask the group", Group, F->Iova);
}

static VOID
vidLogIep2PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('D', "video: iep2 iommu group %u addr 0x%08x while the iep2 unit is being reset: counted, not reported",
         Group, F->Iova);
}

// IEP2 的日志行：开始、切换失败与切换完成、失败、页错误的现场/结束/没有作业/复位期间各行用本单元自己的（vidLogIep2*）；
//   越界与上报两行与 vdec0 共用（行文不读窗口，组号与地址由现场给）；生命周期四行用引擎号与节点序的那一套。队列就绪
//   一行在本单元没有上电时不写（与编码核、VDPU121、rkjpegd、VEPU121、RGA3 同一做法）
static const VID_ENG_LOG vidLogIep2 = {
  .ShadWord = "dir ", .Start = vidLogIep2Start, .SwFail = vidLogIep2SwFail, .Switched = vidLogIep2Switched,
  .Fail = vidLogIep2Fail, .PfHit = NULL, .PfNoJob = vidLogIep2PfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogIep2PfScene, .PfInReset = vidLogIep2PfInReset, .PfEnd = vidLogIep2PfEnd,
  .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

// ---- rkjpegd（引擎 6）的日志行：状态读数是 0x004（启动、软复位与状态同一个寄存器），组只有一组。页错误的越界与上报
//      两行与 vdec0 共用（行文不读窗口，组号与地址由现场给）
static VOID
vidLogJpgdStart (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngJpgdMmuSnap(Dev, &Mmu);
  GpuLog('D', "video: jpgd job %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status "
         "0x%08x raw 0x%08x mask 0x%08x dte 0x%08x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogJpgdSwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngJpgdMmuSnap(Dev, &Mmu);
  GpuLog('E', "video: jpgd job %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) "
         "reg 0x%x expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not "
         "written (n=%ld)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogJpgdSwitched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte, const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngJpgdMmuSnap(Dev, &Mmu);
  GpuLog('D', "video: jpgd job %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging "
         "was off on group mask 0x%x, pending fault acknowledged on group mask 0x%x", J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 0x004 的读数、置起的错误位与那一组 IOMMU 的读数。rkjpegd 没有可读的出错状态字（DecErrSnap 为 NULL）
static VOID
vidLogJpgdFail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status, uint32_t FailBits,
                const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngJpgdMmuSnap(Dev, &Mmu);
  GpuLog('E', "video: jpgd job %u failed (%s): pid %p, 0x004 = 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw "
         "0x%08x mask 0x%08x fault addr 0x%08x; the jpegd unit is reset before the next job", S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0]);
}

static VOID
vidLogJpgdPfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "video: jpgd job %u hit an IOMMU fault (0x004 = 0x%08x, INT_STATUS 0x%08x): the job stays at the head "
         "of the queue and the jpegd unit is reset; node %u stalls until then", S->FenceId, Status, Fault,
         (ULONG)vidJobNodeOf(Dev, EngIx));
}

static VOID
vidLogJpgdPfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('W', "video: jpgd iommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence "
         "to attribute it to); the jpegd unit is reset to reopen paging and unmask the group", Group, F->Iova);
}

static VOID
vidLogJpgdPfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  UNREFERENCED_PARAMETER(EngIx);
  GpuLog('D', "video: jpgd iommu group %u addr 0x%08x while the jpegd unit is being reset: counted, not reported",
         Group, F->Iova);
}

// rkjpegd 的日志行：开始、切换失败与切换完成、失败、页错误各行用本单元自己的（vidLogJpgd*），越界与上报两行与 vdec0
//   共用；生命周期四行用引擎号与节点序的那一套（"vdec: engine 6 (node <节点序>): ..."）。队列就绪一行在 rkjpegd 没有
//   上电时不写（与编码核、VDPU121 同一做法）
static const VID_ENG_LOG vidLogJpgd = {
  .ShadWord = "dir ", .Start = vidLogJpgdStart, .SwFail = vidLogJpgdSwFail, .Switched = vidLogJpgdSwitched,
  .Fail = vidLogJpgdFail, .PfHit = vidLogJpgdPfHit, .PfNoJob = vidLogJpgdPfNoJob, .PfRange = vidLogVdec0PfRange,
  .PfScene = vidLogVdec0PfScene, .PfInReset = vidLogJpgdPfInReset, .PfEnd = NULL, .PfReport = vidLogVdec0PfReport,
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,
  .RstWorkKept = vidLogEngRstWorkKept,
};

// ---- VEPU121 四核（引擎 7～10）的日志行：一份代码按核生成四份（VID_ENG_LOG 一份、行首 "video: jpe<n> "），行文照
//      VDPU121 的同类行，读数换成该核的状态字 0x1B4 与核 n 的一组 IOMMU（+0x800）。页错误的越界、现场与上报三行与
//      vdec0 共用（行文不读窗口，组号与地址由现场给）；生命周期四行用引擎号与节点序的那一套。描述的 PfWaitEnd 为真，
//      "硬件看门狗结束作业"一行（PfEnd）必有（编码核 0 同一做法）
static VOID
vidLogJpeBodyStart (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前本核那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngJpegeMmuSnapCore(Dev, Core, &Mmu);
  GpuLog('D', "%sjob %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status 0x%08x raw 0x%08x "
         "mask 0x%08x dte 0x%08x", Who, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogJpeBodySwFail (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,
                     const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngJpegeMmuSnapCore(Dev, Core, &Mmu);
  GpuLog('E', "%sjob %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) reg 0x%x "
         "expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not written "
         "(n=%ld)", Who, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogJpeBodySwitched (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,
                       const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：本核那一组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngJpegeMmuSnapCore(Dev, Core, &Mmu);
  GpuLog('D', "%sjob %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging was off on "
         "group mask 0x%x, pending fault acknowledged on group mask 0x%x", Who, J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 0x1B4 的读数、置起的错误位与本核那一组 IOMMU 的读数。VEPU121 没有可读的出错状态字（DecErrSnap 为 NULL）
static VOID
vidLogJpeBodyFail (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status,
                   uint32_t FailBits, const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngJpegeMmuSnapCore(Dev, Core, &Mmu);
  GpuLog('E', "%sjob %u failed (%s): pid %p, 0x1b4 = 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw 0x%08x mask "
         "0x%08x fault addr 0x%08x; the jpege core %lu is reset before the next job", Who, S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0], Core);
}

static VOID
vidLogJpeBodyPfHit (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "%sjob %u hit an IOMMU fault (0x1b4 = 0x%08x, INT_STATUS 0x%08x): the job stays at the head of the queue "
         "and the jpege core %lu is reset after the watchdog; node %u stalls until then", Who, S->FenceId, Status, Fault,
         Core, (ULONG)vidJobNodeOf(Dev, RKG_VID_ENGINE_JPEGE0 + Core));
}

static VOID
vidLogJpeBodyPfNoJob (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('W', "%siommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence to "
         "attribute it to); the jpege core %lu is reset to reopen paging and unmask the group", Who, Group, F->Iova, Core);
}

static VOID
vidLogJpeBodyPfInReset (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('D', "%siommu group %u addr 0x%08x while the jpege core %lu is being reset: counted, not reported", Who, Group,
         F->Iova, Core);
}

static VOID
vidLogJpeBodyPfEnd (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group,
                    ULONG Iova)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('E', "%sjob %u ended by the hardware watchdog after a page fault (0x1b4 = 0x%08x, group %u addr 0x%08x): pid %p; "
         "reported failed, the jpege core %lu is reset before the next job and the page fault is reported after that",
         Who, S->FenceId, Status, Group, Iova, (PVOID)(ULONG_PTR)S->Pid, Core);
}

static VOID
vidLogJpeBodyPfReport (uint32_t Core, PCSTR Who, const VID_PF_SEEN *P, BOOLEAN Sent)
{
  UNREFERENCED_PARAMETER(Core);
  if (Sent == FALSE) {
    GpuLog('E', "%spage fault group %lu addr 0x%08x (kind %lu, fence %u) not reported: the synchronize routine is not "
           "available", Who, P->Group, P->Iova, P->Kind, P->Fence);
    return;
  }
  GpuLog('I', "%spage fault reported: group %lu addr 0x%08x%s, fence %u process %p (reported %ld)", Who, P->Group,
         P->Iova, (P->Write != 0ul) ? " write" : " read", P->Fence, P->Process, P->Reported);
}

// 四份实例（vidLogJpe0～3）：包装只把核号与行首传给上面的公共体，公共体不按核号分支。队列就绪一行在本核没有上电时
//   不写（与编码核、VDPU121、rkjpegd 同一做法）
#define VID_JPEGE_LOG(N)                                                                                   \
static VOID vidLogJpe##N##Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)                     \
{ vidLogJpeBodyStart((N), "video: jpe" #N " ", Dev, J, Steps); }                                            \
static VOID vidLogJpe##N##SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,                      \
                                  const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)                                 \
{ vidLogJpeBodySwFail((N), "video: jpe" #N " ", Dev, J, Dte, Sw, Fails); }                                  \
static VOID vidLogJpe##N##Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,                    \
                                    const RKG_VID_MMU_SW_RUN *Sw)                                           \
{ vidLogJpeBodySwitched((N), "video: jpe" #N " ", Dev, J, Dte, Sw); }                                       \
static VOID vidLogJpe##N##Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status,  \
                                uint32_t FailBits, const RKG_VID_DEC_ERR *Err)                              \
{ vidLogJpeBodyFail((N), "video: jpe" #N " ", Dev, S, Verdict, Status, FailBits, Err); }                    \
static VOID vidLogJpe##N##PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F,             \
                                   uint32_t Group)                                                          \
{ UNREFERENCED_PARAMETER(EngIx); vidLogJpeBodyPfNoJob((N), "video: jpe" #N " ", Dev, F, Group); }           \
static VOID vidLogJpe##N##PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F,           \
                                     uint32_t Group)                                                        \
{ UNREFERENCED_PARAMETER(EngIx); vidLogJpeBodyPfInReset((N), "video: jpe" #N " ", Dev, F, Group); }         \
static VOID vidLogJpe##N##PfEnd (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, ULONG Group,      \
                                 ULONG Iova)                                                                \
{ vidLogJpeBodyPfEnd((N), "video: jpe" #N " ", Dev, S, Status, Group, Iova); }                              \
static VOID vidLogJpe##N##PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status,          \
                                 uint32_t Fault)                                                                   \
{ UNREFERENCED_PARAMETER(EngIx); vidLogJpeBodyPfHit((N), "video: jpe" #N " ", Dev, S, Status, Fault); }     \
static VOID vidLogJpe##N##PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)                     \
{ UNREFERENCED_PARAMETER(EngIx); vidLogJpeBodyPfReport((N), "video: jpe" #N " ", P, Sent); }                \
static const VID_ENG_LOG vidLogJpe##N = {                                                                   \
  .ShadWord = "dir ", .Start = vidLogJpe##N##Start, .SwFail = vidLogJpe##N##SwFail,                         \
  .Switched = vidLogJpe##N##Switched, .Fail = vidLogJpe##N##Fail, .PfHit = vidLogJpe##N##PfHit,             \
  .PfNoJob = vidLogJpe##N##PfNoJob, .PfRange = vidLogVdec0PfRange, .PfScene = vidLogVdec0PfScene,           \
  .PfInReset = vidLogJpe##N##PfInReset, .PfEnd = vidLogJpe##N##PfEnd, .PfReport = vidLogJpe##N##PfReport,   \
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,     \
  .RstWorkKept = vidLogEngRstWorkKept,                                                                      \
};

VID_JPEGE_LOG(0)
VID_JPEGE_LOG(1)
VID_JPEGE_LOG(2)
VID_JPEGE_LOG(3)

// ---- RGA3 两核（引擎 11、12）的日志行：一份代码按核生成两份（VID_ENG_LOG 一套体、行首 "video: rga<n> "），行文照
//      VDPU121 的同类行（页错误之后立刻复位的那一支：PfWaitEnd 为 FALSE，没有"硬件看门狗结束作业"一行），读数换成
//      本核的一组 IOMMU（+0xF00）与失败行的 INT_RAW 读数。页错误的越界、现场与上报三行与 vdec0 共用（行文不读窗口，
//      组号与地址由现场给）；生命周期四行用引擎号与节点序的那一套。队列就绪一行在本核没有上电时不写（与编码核、
//      VDPU121、rkjpegd、VEPU121 同一做法）
static VOID
vidLogRgaBodyStart (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)
{
  VID_MMU_SNAP Mmu;

  /* 切换页目录之前本核那一组的 IOMMU 状态：上一个作业留下的页错误或停顿在这里就能看到。第二组不存在，各项是 0xFFFFFFFF */
  vidEngRga3MmuSnapCore(Dev, Core, &Mmu);
  GpuLog('D', "%sjob %u start: pid %p, %u entry(ies), dir %llx (dte 0x%08x), %u step(s); iommu status 0x%08x raw 0x%08x "
         "mask 0x%08x dte 0x%08x", Who, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Count, J->ShadPa,
         RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Steps, Mmu.Status[0], Mmu.Raw[0], Mmu.Mask[0], Mmu.Dte[0]);
}

static VOID
vidLogRgaBodySwFail (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,
                     const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)
{
  VID_MMU_SNAP Mmu;

  vidEngRga3MmuSnapCore(Dev, Core, &Mmu);
  GpuLog('E', "%sjob %u failed (page directory switch): pid %p, dir %llx dte 0x%08x: group %u step %u (%s) reg 0x%x "
         "expected 0x%08x last 0x%08x after %u read(s); iommu status 0x%08x dte 0x%08x; the start bit is not written "
         "(n=%ld)", Who, J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->ShadPa, Dte, Sw->Group, Sw->Seq.Step,
         RkgVidMmuSwitchStepName(Sw->Seq.Step), Sw->Seq.Off, Sw->Seq.Expect, Sw->Seq.Last, Sw->Seq.Polls, Mmu.Status[0],
         Mmu.Dte[0], Fails);
}

static VOID
vidLogRgaBodySwitched (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,
                       const RKG_VID_MMU_SW_RUN *Sw)
{
  VID_MMU_SNAP Mmu;

  /* 切换之后的读回：本核那一组的 DTE_ADDR 应为写值去掉低 4 位，STATUS 的 bit0 为 1、bit2 为 0（分页打开、不在停顿中） */
  vidEngRga3MmuSnapCore(Dev, Core, &Mmu);
  GpuLog('D', "%sjob %u page directory switched: dte 0x%08x read back 0x%08x, iommu status 0x%08x; paging was off on "
         "group mask 0x%x, pending fault acknowledged on group mask 0x%x", Who, J->FenceId, Dte, Mmu.Dte[0],
         Mmu.Status[0], Sw->PagingOff, Sw->FaultAck);
}

// 失败行写 INT_RAW 的读数、置起的错误位与本核那一组 IOMMU 的读数。RGA3 没有可读的出错状态字（DecErrSnap 为 NULL）
static VOID
vidLogRgaBodyFail (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status,
                   uint32_t FailBits, const RKG_VID_DEC_ERR *Err)
{
  VID_MMU_SNAP Mmu;

  UNREFERENCED_PARAMETER(Err);
  vidEngRga3MmuSnapCore(Dev, Core, &Mmu);
  GpuLog('E', "%sjob %u failed (%s): pid %p, INT_RAW 0x%08x, fail bits 0x%08x; iommu status 0x%08x raw 0x%08x mask "
         "0x%08x fault addr 0x%08x; the rga3 core %lu is reset before the next job", Who, S->FenceId,
         RkgVidJobVerdictName(Verdict), (PVOID)(ULONG_PTR)S->Pid, Status, FailBits, Mmu.Status[0], Mmu.Raw[0],
         Mmu.Mask[0], Mmu.Iova[0], Core);
}

// 页错误之后立刻复位的那一支（PfWaitEnd 为 FALSE）：作业留在队首按失败上报，本核先复位，节点停到复位完成
static VOID
vidLogRgaBodyPfHit (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Status, uint32_t Fault)
{
  GpuLog('E', "%sjob %u hit an IOMMU fault (INT_RAW 0x%08x, INT_STATUS 0x%08x): the job stays at the head of the queue "
         "and the rga3 core %lu is reset; node %u stalls until then", Who, S->FenceId, Status, Fault, Core,
         (ULONG)vidJobNodeOf(Dev, RKG_VID_ENGINE_RGA3_0 + Core));
}

static VOID
vidLogRgaBodyPfNoJob (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('W', "%siommu group %u addr 0x%08x with no job in flight: counted, not reported (there is no fence to "
         "attribute it to); the rga3 core %lu is reset to reopen paging and unmask the group", Who, Group, F->Iova, Core);
}

static VOID
vidLogRgaBodyPfInReset (uint32_t Core, PCSTR Who, PGPU_DEVICE Dev, const RKG_VID_MMU_FAULT *F, uint32_t Group)
{
  UNREFERENCED_PARAMETER(Dev);
  GpuLog('D', "%siommu group %u addr 0x%08x while the rga3 core %lu is being reset: counted, not reported", Who, Group,
         F->Iova, Core);
}

static VOID
vidLogRgaBodyPfReport (uint32_t Core, PCSTR Who, const VID_PF_SEEN *P, BOOLEAN Sent)
{
  UNREFERENCED_PARAMETER(Core);
  if (Sent == FALSE) {
    GpuLog('E', "%spage fault group %lu addr 0x%08x (kind %lu, fence %u) not reported: the synchronize routine is not "
           "available", Who, P->Group, P->Iova, P->Kind, P->Fence);
    return;
  }
  GpuLog('I', "%spage fault reported: group %lu addr 0x%08x%s, fence %u process %p (reported %ld)", Who, P->Group,
         P->Iova, (P->Write != 0ul) ? " write" : " read", P->Fence, P->Process, P->Reported);
}

// 两份实例（vidLogRga0～1）：包装只把核号与行首传给上面的公共体，公共体不按核号分支。队列就绪一行在本核没有上电时
//   不写（与编码核、VDPU121、rkjpegd、VEPU121 同一做法）
#define VID_RGA3_LOG(N)                                                                                    \
static VOID vidLogRga##N##Start (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Steps)                     \
{ vidLogRgaBodyStart((N), "video: rga" #N " ", Dev, J, Steps); }                                            \
static VOID vidLogRga##N##SwFail (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,                      \
                                  const RKG_VID_MMU_SW_RUN *Sw, LONG Fails)                                 \
{ vidLogRgaBodySwFail((N), "video: rga" #N " ", Dev, J, Dte, Sw, Fails); }                                  \
static VOID vidLogRga##N##Switched (PGPU_DEVICE Dev, const RKG_VID_JOB *J, uint32_t Dte,                    \
                                    const RKG_VID_MMU_SW_RUN *Sw)                                           \
{ vidLogRgaBodySwitched((N), "video: rga" #N " ", Dev, J, Dte, Sw); }                                       \
static VOID vidLogRga##N##Fail (PGPU_DEVICE Dev, const VID_JOB_SEEN *S, uint32_t Verdict, uint32_t Status,  \
                                uint32_t FailBits, const RKG_VID_DEC_ERR *Err)                              \
{ vidLogRgaBodyFail((N), "video: rga" #N " ", Dev, S, Verdict, Status, FailBits, Err); }                    \
static VOID vidLogRga##N##PfNoJob (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F,             \
                                   uint32_t Group)                                                          \
{ UNREFERENCED_PARAMETER(EngIx); vidLogRgaBodyPfNoJob((N), "video: rga" #N " ", Dev, F, Group); }           \
static VOID vidLogRga##N##PfInReset (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_MMU_FAULT *F,           \
                                     uint32_t Group)                                                        \
{ UNREFERENCED_PARAMETER(EngIx); vidLogRgaBodyPfInReset((N), "video: rga" #N " ", Dev, F, Group); }         \
static VOID vidLogRga##N##PfHit (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status,   \
                                 uint32_t Fault)                                                            \
{ UNREFERENCED_PARAMETER(EngIx); vidLogRgaBodyPfHit((N), "video: rga" #N " ", Dev, S, Status, Fault); }     \
static VOID vidLogRga##N##PfReport (const VID_PF_SEEN *P, uint32_t EngIx, BOOLEAN Sent)                     \
{ UNREFERENCED_PARAMETER(EngIx); vidLogRgaBodyPfReport((N), "video: rga" #N " ", P, Sent); }                \
static const VID_ENG_LOG vidLogRga##N = {                                                                  \
  .ShadWord = "dir ", .Start = vidLogRga##N##Start, .SwFail = vidLogRga##N##SwFail,                         \
  .Switched = vidLogRga##N##Switched, .Fail = vidLogRga##N##Fail, .PfHit = vidLogRga##N##PfHit,             \
  .PfNoJob = vidLogRga##N##PfNoJob, .PfRange = vidLogVdec0PfRange, .PfScene = vidLogVdec0PfScene,           \
  .PfInReset = vidLogRga##N##PfInReset, .PfEnd = NULL, .PfReport = vidLogRga##N##PfReport,                  \
  .QueueReady = vidLogVencQueueReady, .RstFlag = vidLogEngRstFlag, .RstWorkFail = vidLogEngRstWorkFail,     \
  .RstWorkKept = vidLogEngRstWorkKept,                                                                      \
};

VID_RGA3_LOG(0)
VID_RGA3_LOG(1)

// 复位完成一行按 [组][种类] 读页错误计数（IrqJpegeMmuCount 是 [核][种类]）：组 0 的槽位取本核那一行的偏移，按核号排；
//   组 1 的槽位对本核没有意义（每核只有一组，VDPU121、rkjpegd 的同一口径），照共享行文的布局读下一核的计数
#define VID_JPEGE_MMU_COUNT_OFF(N)                                                                        \
  (FIELD_OFFSET(GPU_VIDEO, IrqJpegeMmuCount) +                                                            \
   (ULONG)((N) * sizeof(((GPU_VIDEO *)0)->IrqJpegeMmuCount[0])))

// RGA3 两核的同一写法（IrqRga3MmuCount 是 [核][种类]，每核只有一组）：组 0 的槽位取本核那一行的偏移
#define VID_RGA3_MMU_COUNT_OFF(N)                                                                         \
  (FIELD_OFFSET(GPU_VIDEO, IrqRga3MmuCount) +                                                             \
   (ULONG)((N) * sizeof(((GPU_VIDEO *)0)->IrqRga3MmuCount[0])))

// 引擎描述表：下标即 GPU_VIDEO 的 Eng 下标（RKG_VID_ENGINE_VDEC0 / _AV1 / _VENC0 / _VDEC1 / _VENC1 / _VDPU121 /
//   _JPEGD / _JPEGE0～3 / _RGA3_0、_1），十四个引擎都有描述。编码核 0、VEPU121 四核与 RGA3 两核的窗口
//   在"本核在运行"为假时返回 NULL，启动作业的第一道判定因此不写任何寄存器；节点序由设备的节点表按引擎号换算
//   （vidJobNodeOf），编码节点的节点序随在运行的单元改变（1、2 或 3）。复位各行的行首逐字沿用：探针按
//   "vdec: engine reset ("、"engine 1 (node 2): engine reset ("、"video: venc engine reset ("、"engine 3 (node 1): "
//   "engine reset (" 找行；编码核 1 的行首是 "video: venc1 engine reset ("；VEPU121 四核的行首是
//   "video: jpe<n> engine reset ("；RGA3 两核的行首是 "video: rga<n> engine reset ("。
//   PfMasked：vdec0、vdec1、编码核 0、编码核 1、VEPU121 四核与 RGA3 两核的 ISR 在页错误时把该组的 INT_MASK 写 0
//   （video_hw.c、video_vdec1_hw.c、video_venc_hw.c、video_jpege_hw.c、video_rga3_hw.c 的 RkgVidMmuIsrGroup）；AV1
//   的 VSI 由 ISR 读清，不屏蔽
static const RKG_VID_ENG_DESC vidEngDesc[RKG_VID_ENGINE_COUNT] = {
  [RKG_VID_ENGINE_VDEC0] = {
    .Unit = RKG_VID_SUB_UNIT_VDPU381, .PwrUnit = RKG_VID_UNIT_VDEC0, .Window = vidEngVdec0Window,
    .Job = &RkgVidJobVdec0, .SwitchDir = vidEngVdec0Switch, .UnitReset = vidEngVdec0UnitReset,
    .MaskOn = RkgVidIrqMaskOn, .MmuSnap = vidMmuSnap, .RstLine = "vdec: engine reset", .RstWhyName = RkgVidRstWhyName,
    .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = TRUE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqIsrCount), .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqMmuCount),
    .MmuGroups = 2u,
    .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk, .LogWho = "vdec:", .FaultDecode = vidEngVdec0Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = FALSE, .NoWindow = NULL,
    .DecErrSnap = vidDecErrSnap, .JobSoftReset = NULL, .ResultPut = vidEngDecResultPut, .PfStatus = vidEngVdec0PfStatus,
    .PfDirRead = vidPfDirV2,
    .Log = &vidLogVdec0, .Sys = &RkgVidEngSysVdec0, .NodeEarly = RKG_VID_NODE_DECODE,
    .Rcb = &RkgVidRcbWinVdec0,
  },
  [RKG_VID_ENGINE_AV1] = {
    .Unit = RKG_VID_SUB_UNIT_VDPU981, .PwrUnit = RKG_VID_UNIT_AV1, .Window = vidEngAv1Window,
    .Job = &RkgVidJobAv1, .SwitchDir = vidEngAv1Switch, .UnitReset = vidEngAv1UnitReset,
    .MaskOn = NULL, .MmuSnap = NULL, .RstLine = "vdec: engine 1 (node 2): engine reset", .RstWhyName = RkgVidRstWhyName,
    .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqAv1IsrCount), .MmuCountOff = 0ul,
    .MmuGroups = 0u,
    .ShadFmt = RKG_VID_HELD_FMT_VSI, .PfWalk = vidPfWalkVsi, .LogWho = "vdec:", .FaultDecode = vidEngAv1Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = FALSE,
    .PfWaitEnd = FALSE, .NoWindow = NULL,
    .DecErrSnap = NULL, .JobSoftReset = NULL, .ResultPut = vidEngDecResultPut, .PfStatus = vidEngAv1PfStatus,
    .PfDirRead = vidPfDirVsi,
    .Log = &vidLogAv1, .Sys = &RkgVidEngSysAv1, .NodeEarly = RKG_VID_NODE_AV1,
    .Rcb = NULL,                                 // AV1 的节点没有 SRAM：行缓冲全部留在系统内存
  },
  [RKG_VID_ENGINE_VENC0] = {
    .Unit = RKG_VID_SUB_UNIT_VEPU580, .PwrUnit = RKG_VID_UNIT_VENC0, .Window = vidEngVencWindow,
    .Job = &RkgVidJobVenc, .SwitchDir = vidEngVencSwitch, .UnitReset = vidEngVencUnitReset,
    .MaskOn = NULL, .MmuSnap = vidVencMmuSnap, .RstLine = "video: venc engine reset",
    .RstWhyName = RkgVidVencRstWhyName, .RstPurgeWhy = vidVencRstPurgeWhy, 
    .Quiesce = RkgVidVencQuiesce, .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqVencIsrCount),
    .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqVencMmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 2u,
    .LogWho = "video: venc", .FaultDecode = vidEngVencFault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = TRUE, .PfMasked = TRUE,
    .PfWaitEnd = TRUE, .NoWindow = vidEngVencNoWindow, .DecErrSnap = NULL, .EncSnap = vidEngVencEncSnap,
    .JobSoftReset = NULL, .FailSoftReset = RkgVidVencFailSoftReset, .FailPendDrop = RkgVidVencFailPendDrop,
    .ResultPut = vidEngVencResultPut,
    .PfStatus = vidEngVencPfStatus, .PfDirRead = vidPfDirV2, .Log = &vidLogVenc, .Sys = &RkgVidEngSysVenc0,
    .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 编码核的节点没有 SRAM
  },
  [RKG_VID_ENGINE_VDEC1] = {
    // vdec1：VDPU381 的第二个解码核，节点 1 的第二引擎。子单元号与 vdec0 相同（同一 IP，写表与校验通用），
    //   作业描述也用 vdec0 的（RkgVidJobVdec0，窗口由本描述的 Window 给）；切换页目录与单元复位用 vdec1 自己的
    //   窗口与组表、平台侧的复位入口（video_vdec1_hw.c 的 RkgVidVdec1Reset）。作业从两引擎节点的分派进它
    //   （vidMcSubmit），VideoDec1 为 0 或上电失败时它的队列保持为空
    .Unit = RKG_VID_SUB_UNIT_VDPU381, .PwrUnit = RKG_VID_UNIT_VDEC1, .Window = vidEngVdec1Window,
    .Job = &RkgVidJobVdec0, .SwitchDir = vidEngVdec1Switch, .UnitReset = vidEngVdec1UnitReset,
    .MaskOn = vidEngVdec1MaskOn, .MmuSnap = vidEngVdec1MmuSnap, .RstLine = "vdec: engine 3 (node 1): engine reset",
    .RstWhyName = RkgVidRstWhyName, .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqVdec1IsrCount),
    .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqVdec1MmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 2u,
    .LogWho = "vdec:", .FaultDecode = vidEngVdec1Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = FALSE, .NoWindow = NULL,
    .DecErrSnap = vidEngVdec1DecErrSnap, .JobSoftReset = NULL, .ResultPut = vidEngDecResultPut,
    .PfStatus = vidEngVdec1PfStatus,
    .PfDirRead = vidPfDirV2,
    .Log = &vidLogVdec1, .Sys = &RkgVidEngSysVdec1, .NodeEarly = RKG_VID_NODE_DECODE,
    .Rcb = &RkgVidRcbWinVdec1,                   // 与 vdec0 同一 IP、共用每进程的那份影子：窗口是它自己那段 SRAM
  },
  [RKG_VID_ENGINE_VENC1] = {
    // 编码核 1：VEPU580 的第二个编码核，编码节点的第二引擎（主引擎编码核 0）。子单元号与作业描述都用编码核 0 的
    //   （同一 IP，写表与校验通用；RkgVidJobVenc 的每一笔都写引擎描述给的窗口）；窗口、两组 IOMMU、电源单元
    //   RKG_VID_UNIT_VENC1、复位入口（video_venc_hw.c 的 RkgVidVenc1Reset）与故障/页错误读数都是核 1 自己的。
    //   四道"编码核"的作业判定（RkgVidJobVenc 与 RkgVidVencJudgeGate）对两个核相同：0x020 在 0x028 之前写，
    //   启动位没写出时到达的位不判给在飞作业。结果环按作业的执行核读（vidEngVencResultPut）
    .Unit = RKG_VID_SUB_UNIT_VEPU580, .PwrUnit = RKG_VID_UNIT_VENC1, .Window = vidEngVenc1Window,
    .Job = &RkgVidJobVenc, .SwitchDir = vidEngVenc1Switch, .UnitReset = vidEngVenc1UnitReset,
    .MaskOn = NULL, .MmuSnap = vidEngVenc1MmuSnap, .RstLine = "video: venc1 engine reset",
    .RstWhyName = RkgVidVencRstWhyName, .RstPurgeWhy = vidVencRstPurgeWhy,
    .Quiesce = NULL, .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqVenc1IsrCount),
    .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqVenc1MmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 2u,
    .LogWho = "video: venc1", .FaultDecode = vidEngVenc1Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = TRUE, .PfMasked = TRUE,
    .PfWaitEnd = TRUE, .NoWindow = vidEngVenc1NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngVencEncSnap,
    .JobSoftReset = NULL, .FailSoftReset = RkgVidVenc1FailSoftReset, .FailPendDrop = RkgVidVenc1FailPendDrop,
    .ResultPut = vidEngVencResultPut,
    .PfStatus = vidEngVenc1PfStatus, .PfDirRead = vidPfDirV2, .Log = &vidLogVenc1, .Sys = &RkgVidEngSysVenc1,
    .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 编码核的节点没有 SRAM
  },
  [RKG_VID_ENGINE_VDPU121] = {
    // VDPU121：旧格式解码单元，主引擎是它自己（节点接在编码节点之后）。单元号 4 与它的读写通路全部在这个单元的描述里；
    //   窗口 0xFDB50000 由 device.c 识别映射，IOMMU 的组在同一窗口 +0x800。作业描述按开关 VideoLegacyClrCache 在上电链
    //   读一次之后二选一（RkgVidJobV121 / RkgVidJobV121NoClr，两者只差清缓存那一笔）。切换页目录用一组的 Bank
    //   （RkgVidMmuBankV121）；单元复位是 video_v121_hw.c 的 RkgVidV121Reset，屏蔽补写是 RkgVidV121MaskOn（复位重新
    //   打开分页时把一组 INT_MASK 写成 0）。自管屏蔽（ISR 在页错误时屏蔽一组），因此 PfMasked 为 TRUE；页错误之后立刻
    //   复位（PfWaitEnd 为 FALSE）。作业后不补软复位（两份描述都是 0）。VDPU121 不是第二引擎，不使用 SRAM，挂载解码结果环
    .Unit = RKG_VID_SUB_UNIT_VDPU121, .PwrUnit = RKG_VID_UNIT_VDPU121, .Window = vidEngV121Window,
    .Job = &RkgVidJobV121, .JobNoClr = &RkgVidJobV121NoClr,
    .SwitchDir = vidEngV121Switch, .UnitReset = vidEngV121UnitReset,
    .MaskOn = RkgVidV121MaskOn, .MmuSnap = vidEngV121MmuSnap, .RstLine = "video: v121 engine reset",
    .RstWhyName = RkgVidRstWhyName, .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqV121IsrCount),
    .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqV121MmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 1u,
    .LogWho = "video: v121", .FaultDecode = vidEngV121Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = FALSE,
    .NoWindow = vidEngV121NoWindow, .DecErrSnap = NULL, .JobSoftReset = NULL, .ResultPut = vidEngDecResultPut,
    .PfStatus = vidEngV121PfStatus, .PfDirRead = vidPfDirV2One,
    .Log = &vidLogV121, .Sys = &RkgVidEngSysVdp121, .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 旧格式解码核不使用 SRAM 行缓冲
  },
  [RKG_VID_ENGINE_JPEGD] = {
    // rkjpegd：JPEG 解码单元，主引擎是其自身（节点接在 VDPU121 节点之后）。单元号 5；窗口 0xFDB90000 与一组 IOMMU
    //   （同一窗口 +0x480）均由本描述提供。作业描述为 video_jpgd_calc.h 的 RkgVidJobJpgd（固定笔 0x004 ← 0、17 条
    //   用户条目、启动笔 (用户值 & 0x0001009E) | 0x0D）；判为完成且状态读数 bit14 为 0 时由 JobSoftReset 在 DPC 中
    //   补一次软复位。切换页目录用一组的 Bank（RkgVidMmuBankJpgd）；单元复位是 video_jpgd_hw.c 的 RkgVidJpgdReset，
    //   屏蔽补写是 RkgVidJpgdMaskOn。自管屏蔽（PfMasked 为 TRUE）；页错误之后立即复位（PfWaitEnd 为 FALSE）。
    //   挂载解码结果环；无 SRAM 行缓冲、无单独的出错状态字
    .Unit = RKG_VID_SUB_UNIT_RKJPEGD, .PwrUnit = RKG_VID_UNIT_JPEGD, .Window = RkgVidJpgdWindow,
    .Job = &RkgVidJobJpgd,
    .SwitchDir = RkgVidJpgdSwitch, .UnitReset = vidEngJpgdUnitReset,
    .MaskOn = RkgVidJpgdMaskOn, .MmuSnap = vidEngJpgdMmuSnap, .RstLine = "video: jpgd engine reset",
    .RstWhyName = RkgVidRstWhyName, .RstPurgeWhy = vidRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpgdIsrCount),
    .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqJpgdMmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 1u,
    .LogWho = "video: jpgd", .FaultDecode = vidEngJpgdFault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_DEC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = FALSE,
    .NoWindow = vidEngJpgdNoWindow, .DecErrSnap = NULL, .JobSoftReset = RkgVidJpgdJobSoftReset,
    .ResultPut = vidEngDecResultPut,
    .PfStatus = vidEngJpgdPfStatus, .PfDirRead = vidPfDirV2One,
    .Log = &vidLogJpgd, .Sys = &RkgVidEngSysJpgd, .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // JPEG 解码核不使用 SRAM 行缓冲
  },
  // ---- VEPU121 四核（引擎 7～10）---------------------------------------------------------------------------------------------------
  //   VEPU121 的四个编码核各是一个主引擎、各产生一个节点（接在 rkjpegd 节点之后），不是谁的第二引擎：按序上报与分派
  //   不用于它（引擎集合只有一个成员的节点走直接上报）。四个引擎的差别只在按核号的表与引擎描述的几项
  //   里（窗口、Bank、电源单元、复位入口、故障解码、页错误读数、日志行首），公共函数不按引擎号分支。
  //   子单元号 RKG_VID_SUB_UNIT_VEPU121（6）；作业描述两份四核共用（video_jpege_calc.h 的 RkgVidJobJpege /
  //   RkgVidJobJpegeNoClr，按本核单元状态的 ClrCache 选——开关 VideoJpegeClrCache 在每核的上电链读一次，机制照
  //   VDPU121）；窗口回调与切换页目录用核 n 的寄存器组基址与 Bank（video_jpege_hw.c 按核生成的四份）；单元复位是
  //   核 n 的单元复位入口（RkgVidJpegeReset）；屏蔽补写是 RkgVidJpege<n>MaskOn（复位重新打开分页时把
  //   一组 INT_MASK 写成 0）。PfMasked、PfWaitEnd 取 TRUE（照厂商：ISR 屏蔽本核 IOMMU 的中断，作业由硬件超时或软件
  //   超时收尾之后再复位，与编码核 0 相同）；JudgeAfterStart 取 FALSE（用户段写 0x1B4 时状态位为 0，启动前没有残留位；
  //   RkgVidVencJudgeGate 是编码核 0 专用的）。结果环照编码核 0：UserSeqOff 是 RKG_VID_SUB_ENC_PRIV.UserSeq 的偏移
  //   （16400，提交私有数据末尾的 8 字节），ResultPut 是四个包装 vidEngJpege0ResultPut～3 各传各的核号——DPC 判定之后
  //   读执行作业的核的 0x0D4 与 0x1A0，读数交给 RkgVidJpeResultFill 换算后写进上下文的结果环；RkgVidEngHasResultRing
  //   对这四个引擎为真，建单元 6 的上下文时经 RkgVidEncResAttach 挂环。Sys 四核共用同一份
  //   （查询一行写单元名 VEPU121）；日志一份代码按核生成（行首 "video: jpe<n> "）；没有 SRAM 行缓冲
  [RKG_VID_ENGINE_JPEGE0] = {
    .Unit = RKG_VID_SUB_UNIT_VEPU121, .PwrUnit = RKG_VID_UNIT_JPEGE0, .Window = RkgVidJpege0Window,
    .Job = &RkgVidJobJpege, .JobNoClr = &RkgVidJobJpegeNoClr,
    .SwitchDir = RkgVidJpege0Switch, .UnitReset = vidEngJpege0UnitReset,
    .MaskOn = RkgVidJpege0MaskOn, .MmuSnap = vidEngJpege0MmuSnap, .RstLine = "video: jpe0 engine reset",
    .RstWhyName = RkgVidJpeRstWhyName, .RstPurgeWhy = vidJpeRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpegeIsrCount),
    .MmuCountOff = VID_JPEGE_MMU_COUNT_OFF(0), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 1u,
    .LogWho = "video: jpe0", .FaultDecode = vidEngJpege0Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = TRUE, .NoWindow = vidEngJpege0NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngJpege0EncSnap,
    .JobSoftReset = NULL, .ResultPut = vidEngJpege0ResultPut,
    .PfStatus = vidEngJpege0PfStatus, .PfDirRead = vidPfDirV2One,
    .Log = &vidLogJpe0, .Sys = &RkgVidEngSysJpege, .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 编码核的节点没有 SRAM
  },
  [RKG_VID_ENGINE_JPEGE1] = {
    .Unit = RKG_VID_SUB_UNIT_VEPU121, .PwrUnit = RKG_VID_UNIT_JPEGE1, .Window = RkgVidJpege1Window,
    .Job = &RkgVidJobJpege, .JobNoClr = &RkgVidJobJpegeNoClr,
    .SwitchDir = RkgVidJpege1Switch, .UnitReset = vidEngJpege1UnitReset,
    .MaskOn = RkgVidJpege1MaskOn, .MmuSnap = vidEngJpege1MmuSnap, .RstLine = "video: jpe1 engine reset",
    .RstWhyName = RkgVidJpeRstWhyName, .RstPurgeWhy = vidJpeRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpegeIsrCount),
    .MmuCountOff = VID_JPEGE_MMU_COUNT_OFF(1), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 1u,
    .LogWho = "video: jpe1", .FaultDecode = vidEngJpege1Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = TRUE, .NoWindow = vidEngJpege1NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngJpege1EncSnap,
    .JobSoftReset = NULL, .ResultPut = vidEngJpege1ResultPut,
    .PfStatus = vidEngJpege1PfStatus, .PfDirRead = vidPfDirV2One,
    .Log = &vidLogJpe1, .Sys = &RkgVidEngSysJpege, .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 编码核的节点没有 SRAM
  },
  [RKG_VID_ENGINE_JPEGE2] = {
    .Unit = RKG_VID_SUB_UNIT_VEPU121, .PwrUnit = RKG_VID_UNIT_JPEGE2, .Window = RkgVidJpege2Window,
    .Job = &RkgVidJobJpege, .JobNoClr = &RkgVidJobJpegeNoClr,
    .SwitchDir = RkgVidJpege2Switch, .UnitReset = vidEngJpege2UnitReset,
    .MaskOn = RkgVidJpege2MaskOn, .MmuSnap = vidEngJpege2MmuSnap, .RstLine = "video: jpe2 engine reset",
    .RstWhyName = RkgVidJpeRstWhyName, .RstPurgeWhy = vidJpeRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpegeIsrCount),
    .MmuCountOff = VID_JPEGE_MMU_COUNT_OFF(2), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 1u,
    .LogWho = "video: jpe2", .FaultDecode = vidEngJpege2Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = TRUE, .NoWindow = vidEngJpege2NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngJpege2EncSnap,
    .JobSoftReset = NULL, .ResultPut = vidEngJpege2ResultPut,
    .PfStatus = vidEngJpege2PfStatus, .PfDirRead = vidPfDirV2One,
    .Log = &vidLogJpe2, .Sys = &RkgVidEngSysJpege, .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 编码核的节点没有 SRAM
  },
  [RKG_VID_ENGINE_JPEGE3] = {
    .Unit = RKG_VID_SUB_UNIT_VEPU121, .PwrUnit = RKG_VID_UNIT_JPEGE3, .Window = RkgVidJpege3Window,
    .Job = &RkgVidJobJpege, .JobNoClr = &RkgVidJobJpegeNoClr,
    .SwitchDir = RkgVidJpege3Switch, .UnitReset = vidEngJpege3UnitReset,
    .MaskOn = RkgVidJpege3MaskOn, .MmuSnap = vidEngJpege3MmuSnap, .RstLine = "video: jpe3 engine reset",
    .RstWhyName = RkgVidJpeRstWhyName, .RstPurgeWhy = vidJpeRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqJpegeIsrCount),
    .MmuCountOff = VID_JPEGE_MMU_COUNT_OFF(3), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 1u,
    .LogWho = "video: jpe3", .FaultDecode = vidEngJpege3Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = TRUE, .NoWindow = vidEngJpege3NoWindow, .DecErrSnap = NULL, .EncSnap = vidEngJpege3EncSnap,
    .JobSoftReset = NULL, .ResultPut = vidEngJpege3ResultPut,
    .PfStatus = vidEngJpege3PfStatus, .PfDirRead = vidPfDirV2One,
    .Log = &vidLogJpe3, .Sys = &RkgVidEngSysJpege, .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 编码核的节点没有 SRAM
  },
  // ---- RGA3 两核（引擎 11、12）-----------------------------------------------------------------------------------------------------
  //   核 0 是 "RGA3" 视频处理节点的主引擎（节点类型 PROC，接在 VEPU121 四核之后），核 1 是它的第二引擎：两核的差别
  //   只在按核号的表与引擎描述的几项里（窗口、Bank、电源单元、复位入口、故障解码、页错误读数、日志行首），公共函数
  //   不按引擎号分支；作业按两核调度分派到两核（vidMcSubmit），完成按提交次序上报。子单元号 RKG_VID_SUB_UNIT_RGA3（7）；
  //   作业描述两核共用 RkgVidJobRga3（从模式：固定三笔、48 个命令寄存器、启动笔；写表的偏移就是窗口偏移，
  //   UserSeqOff 为 0——RGA3 的写表不带用户序号）；窗口回调与切换页目录用核 n 的窗口与 Bank（video_rga3_hw.c 按核
  //   生成的两份）；单元复位是第一段的核 n 单元复位入口（RkgVidRga3Reset）；屏蔽补写是 RkgVidRga3<n>MaskOn（复位重新
  //   打开分页时把一组 INT_MASK 写成页错误与总线错两位）。PfMasked 取 TRUE、PfWaitEnd 取 FALSE、JudgeAfterStart 取
  //   FALSE（页错误照厂商立即复位，不等作业结束；RGA3 没有硬件超时位，作业不结束时由
  //   2 秒软件超时收尾）。没有结果环（写表不带用户序号，ResultPut 为 NULL）、没有 SRAM 行缓冲；Sys 共用同一套的两份；
  //   日志一份代码按核生成（行首 "video: rga<n> "）。中断使能不在作业里写：第一段的链与单元复位入口已写
  //   INT_EN ← 0x3F3FCEEF
  [RKG_VID_ENGINE_RGA3_0] = {
    .Unit = RKG_VID_SUB_UNIT_RGA3, .PwrUnit = RKG_VID_UNIT_RGA3_0, .Window = RkgVidRga3_0Window,
    .Job = &RkgVidJobRga3,
    .SwitchDir = RkgVidRga3_0Switch, .UnitReset = RkgVidRga3_0EngUnitReset,
    .MaskOn = RkgVidRga3_0MaskOn, .MmuSnap = vidEngRga30MmuSnap, .RstLine = "video: rga0 engine reset",
    .RstWhyName = RkgVidProcRstWhyName, .RstPurgeWhy = vidProcRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqRga3IsrCount),
    .MmuCountOff = VID_RGA3_MMU_COUNT_OFF(0), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 1u,
    .LogWho = "video: rga0", .FaultDecode = vidEngRga30Fault,
    .UserSeqOff = 0ul, .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = FALSE, .NoWindow = vidEngRga30NoWindow, .DecErrSnap = NULL, .JobSoftReset = NULL,
    .ResultPut = NULL,
    .PfStatus = vidEngRga30PfStatus, .PfDirRead = vidPfDirV2One,
    .Log = &vidLogRga0, .Sys = &RkgVidEngSysRga3_0, .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 二维加速的节点没有 SRAM
  },
  [RKG_VID_ENGINE_RGA3_1] = {
    // RGA3 核 1："RGA3" 节点的第二引擎（主引擎核 0）。子单元号与作业描述都用核 0 的（同一 IP，写表与校验通用，
    //   RkgVidJobRga3 的每一笔都写引擎描述给的窗口）；窗口、一组 IOMMU、电源单元 RKG_VID_UNIT_RGA3_1、复位入口
    //   （video_rga3_hw.c 的 RkgVidRga3Reset 按核号入参）与故障/页错误读数都是核 1 自己的。VideoRgaCores 只选核 1 时
    //   核 0 的 Enable 为 0，不报 "RGA3" 节点、核 1 不收作业且按需下不上电（节点是否存在由主引擎决定）
    .Unit = RKG_VID_SUB_UNIT_RGA3, .PwrUnit = RKG_VID_UNIT_RGA3_1, .Window = RkgVidRga3_1Window,
    .Job = &RkgVidJobRga3,
    .SwitchDir = RkgVidRga3_1Switch, .UnitReset = RkgVidRga3_1EngUnitReset,
    .MaskOn = RkgVidRga3_1MaskOn, .MmuSnap = vidEngRga31MmuSnap, .RstLine = "video: rga1 engine reset",
    .RstWhyName = RkgVidProcRstWhyName, .RstPurgeWhy = vidProcRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqRga3IsrCount),
    .MmuCountOff = VID_RGA3_MMU_COUNT_OFF(1), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 1u,
    .LogWho = "video: rga1", .FaultDecode = vidEngRga31Fault,
    .UserSeqOff = 0ul, .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = FALSE, .NoWindow = vidEngRga31NoWindow, .DecErrSnap = NULL, .JobSoftReset = NULL,
    .ResultPut = NULL,
    .PfStatus = vidEngRga31PfStatus, .PfDirRead = vidPfDirV2One,
    .Log = &vidLogRga1, .Sys = &RkgVidEngSysRga3_1, .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 二维加速的节点没有 SRAM
  },
  // ---- IEP2（引擎 13）-----------------------------------------------------------------------------------------------------------
  //   IEP2 是去隔行单元，主引擎是它自己（"IEP2" 视频处理节点，节点类型 PROC，接在 RGA3 节点之后）。单元号 8；窗口
  //   0xFDBB0000 与它的一组 IOMMU（同一窗口 +0x800）均由本描述提供，窗口回调在单元不在运行或未映射时返回 NULL。作业
  //   描述是 video_iep2_calc.h 的 RkgVidJobIep2（固定三笔 WORK_MODE ← 1、TIMEOUT_CFG ← 0x83FFFFFF、INT_EN ← 0x33，
  //   60 个配置寄存器，启动笔 0x000 ← 1；判定的结束位 0x31、完成位 bit0、错误位 bit4/5、硬件超时 bit5）。切换页目录
  //   用一组的 Bank（RkgVidMmuBankIep2）；单元复位是 video_iep2_hw.c 的 RkgVidIep2Reset，屏蔽补写是 RkgVidIep2MaskOn。
  //   复位原因名用 RkgVidProcRstWhyName 与 vidProcRstPurgeWhy：错误位一档写 unit error，不写解码单元的 decoder error。
  //   PfMasked 与 PfWaitEnd 取 TRUE（ISR 屏蔽这一组的中断，作业由硬件超时收尾之后再复位，
  //   与编码核相同）；JudgeAfterStart 取 FALSE（用户段不写启动寄存器，启动前没有残留的启动位）。结果环照编码核：
  //   UserSeqOff 是 RKG_VID_SUB_ENC_PRIV.UserSeq 的偏移（16400，单元 8 与编码共用提交私有数据），ResultPut 是
  //   vidEngIep2ResultPut——判定之后读检测寄存器（0x400～0x4EC），填一项 rkgpu_video_iep_result 写进上下文的结果环，
  //   用户态按用户的序号经 Escape 0xE0C 取（共享头 rk3588gpu_wddm.h）。没有 SRAM 行缓冲；Sys 写 process、日志行首 "video: iep2 "
  [RKG_VID_ENGINE_IEP2] = {
    .Unit = RKG_VID_SUB_UNIT_IEP2, .PwrUnit = RKG_VID_UNIT_IEP2, .Window = RkgVidIep2Window,
    .Job = &RkgVidJobIep2,
    .SwitchDir = RkgVidIep2Switch, .UnitReset = RkgVidIep2EngUnitReset,
    .MaskOn = RkgVidIep2MaskOn, .MmuSnap = vidEngIep2MmuSnap, .RstLine = "video: iep2 engine reset",
    .RstWhyName = RkgVidProcRstWhyName, .RstPurgeWhy = vidProcRstPurgeWhy, .Quiesce = NULL,
    .FailBreaks = FALSE, .IsrOff = FIELD_OFFSET(GPU_VIDEO, IrqIep2IsrCount),
    .MmuCountOff = FIELD_OFFSET(GPU_VIDEO, IrqIep2MmuCount), .ShadFmt = RKG_VID_HELD_FMT_V2, .PfWalk = vidPfWalk,
    .MmuGroups = 1u,
    .LogWho = "video: iep2", .FaultDecode = vidEngIep2Fault,
    .UserSeqOff = (ULONG)FIELD_OFFSET(RKG_VID_SUB_ENC_PRIV, UserSeq), .JudgeAfterStart = FALSE, .PfMasked = TRUE,
    .PfWaitEnd = TRUE, .NoWindow = vidEngIep2NoWindow, .DecErrSnap = NULL, .JobSoftReset = NULL,
    .ResultPut = vidEngIep2ResultPut,
    .PfStatus = vidEngIep2PfStatus, .PfDirRead = vidPfDirV2One,
    .Log = &vidLogIep2, .Sys = &RkgVidEngSysIep2, .NodeEarly = RKG_VID_NODE_3D,
    .Rcb = NULL,                                 // 去隔行的节点没有 SRAM
  },
};

// 某个引擎的描述（下标越界时返回 NULL；十四个引擎都有描述，表是 const）
static const RKG_VID_ENG_DESC *
vidEngDescOf (uint32_t EngIx)
{
  if (EngIx >= RKG_VID_ENGINE_COUNT) {
    return NULL;
  }
  return &vidEngDesc[EngIx];
}

// 引擎号 → 电源单元号（video.h；运行时电源按单元的链上下电）。序号取自引擎描述的 PwrUnit：越界的引擎号与没有描述的
//   引擎返回 RKG_VID_UNIT_COUNT（调用者按"没有单元"跳过）
ULONG
RkgVidUnitOfEngine (ULONG EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf((uint32_t)EngIx);

  return (D != NULL) ? D->PwrUnit : (ULONG)RKG_VID_UNIT_COUNT;
}

// 某个引擎这一次用的作业描述：有第二份（JobNoClr）且本引擎单元的 ClrCache 为 0 时用它，否则用 Job。选择只在上电链读
//   开关时定下（存进单元状态），作业期间不变；除 VDPU121 外都没有第二份，行为与只有 Job 时逐笔相同
static const RKG_VID_JOB_DESC *
vidEngJobOf (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D)
{
  if (D == NULL) {
    return NULL;
  }
  if ((D->JobNoClr != NULL) && (Dev->Vid.Unit[D->PwrUnit].ClrCache == 0ul)) {
    return D->JobNoClr;
  }
  return D->Job;
}

// 引擎号 → 节点序：查设备的节点表（video_calc.h 的 RkgVidJobNodeOfEngine）。表还没发布时回引擎描述的 NodeEarly——
//   首次 StartDevice 的上电链（RkgVidRstInit）与它的失败路径在节点表发布之前就写复位与清队列的行，不回退会把 vdec0 与
//   AV1 的那些行写成 (node 0)。表有了而引擎不在表里、以及引擎号越界时回节点 0（3D）：上报与日志用得到这个值，这一种
//   不该有在飞的作业
static uint32_t
vidJobNodeOf (PGPU_DEVICE Dev, uint32_t EngIx)
{
  const RKG_VID_NODE_TABLE *T = RkgVidNodeTableGet(Dev);
  const RKG_VID_ENG_DESC   *D;

  if (T == NULL) {
    D = vidEngDescOf(EngIx);
    return (D != NULL) ? D->NodeEarly : RKG_VID_NODE_3D;
  }
  return RkgVidJobNodeOfEngine(T, EngIx);
}

// 引擎号 → 提交私有数据必须写的单元号：查设备的节点表；引擎没有节点时返回 0（没有单元）
static uint32_t
vidJobUnitOf (PGPU_DEVICE Dev, uint32_t EngIx)
{
  return RkgVidJobUnitOfEngine(RkgVidNodeTableGet(Dev), EngIx);
}

// 某个引擎的"在运行"标志：本引擎单元的 Running（与 ISR 的门控同一个标志）。越界的引擎号返回 FALSE
static BOOLEAN
vidEngRunning (PGPU_DEVICE Dev, uint32_t EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);

  return (D != NULL) ? Dev->Vid.Unit[D->PwrUnit].Running : FALSE;
}

// ddi.c 用的三项（video.h 的说明）：按引擎号取"在运行"、系统接口日志的写法与有没有结果环，ddi.c 因此不按单元号分支
BOOLEAN
RkgVidEngRunning (PGPU_DEVICE Dev, ULONG EngIx)
{
  return (vidEngRunning(Dev, (uint32_t)EngIx) != FALSE) ? TRUE : FALSE;
}

const RKG_VID_ENG_SYS *
RkgVidEngSys (ULONG EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf((uint32_t)EngIx);

  return (D != NULL) ? D->Sys : NULL;
}

BOOLEAN
RkgVidEngHasResultRing (ULONG EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf((uint32_t)EngIx);

  return (D != NULL && D->ResultPut != NULL) ? TRUE : FALSE;
}

// 某个引擎的单元是否已标为失效（本引擎单元的 State）
static BOOLEAN
vidEngBroken (PGPU_DEVICE Dev, uint32_t EngIx)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);

  if (D == NULL) {
    return FALSE;
  }
  return (Dev->Vid.Unit[D->PwrUnit].State == RKG_VID_ST_BROKEN) ? TRUE : FALSE;
}

// 把引擎的单元标为失效：本次加载期间不再为它上电。描述带 Quiesce 的单元（编码核 0）先停住中断、清"在运行"
static VOID
vidEngMarkBroken (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D)
{
  if (D->Quiesce != NULL) {
    D->Quiesce(Dev);
  }
  RkgVidUnitBroken(Dev, D->PwrUnit);
}

// 队列与它的锁的初始化。第一处调用是 ddi.c 的 RkgCreateVideoContext（PASSIVE；这个设备上还没有视频上下文，
//   因此也不可能有提交）。每个引擎各建一把锁、一个链表头，各自发布 VidJobReady：另一处（提交或抢占入口的防御
//   调用）看到 Ready 非 0 时，锁与链表头一定已经可用。下电与进程销毁的清队列只把 VidJobBusy / VidJobBlocked /
//   VidPreemptAsk 归 0，不动 Ready——下一次上电沿用同一个队列，不需要重新初始化。
//   两引擎节点的上报表锁（McNode[节点序]）在同一处初始化，同一套发布法：它们在第一个视频上下文建立时就绪，
//   早于一切提交、完成与抢占
VOID
RkgVidJobInit (PGPU_DEVICE Dev)
{
  ULONG EngIx;
  ULONG Node;
  ULONG Spin;

  RkgVidEncResInit(Dev);                         /* 编码作业的结果环：与队列同一步初始化（只第一次做） */
  for (EngIx = 0ul; EngIx < (ULONG)RKG_VID_ENGINE_COUNT; EngIx++) {
    RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];

    E->VidRstDev = Dev;                            /* 超时的 DPC 与复位工作项的上下文是本结构（见 RkgVidRstInit） */
    if (E->VidJobReady != 0) {
      continue;
    }
    if (InterlockedCompareExchange(&E->VidJobInit, 1, 0) == 0) {
      KeInitializeSpinLock(&E->VidJobLock);
      InitializeListHead(&E->VidJobs);
      E->VidJobBusy = 0;
      E->VidJobBlocked = 0;
      E->VidPreemptAsk = 0;
      E->VidReportHold = 0;
      E->VidQueueDepth = 0;
      E->RcbReplaced = 0;
      E->RcbReadback = 0;                           /* 读回行每个引擎只写一次（见 vidJobDpcRun） */
      vidEngDesc[EngIx].Log->QueueReady(Dev, EngIx);   /* 行文按引擎描述；编码核 0 在编码未上电时不写 */
      InterlockedExchange(&E->VidJobReady, 1);         // 发布：初始化都已完成
      continue;
    }
    // 另一处正在初始化。实际不可达（第一处调用在建视频上下文、提交之前），仍按有限次等待处理：宁可让第一次提交
    //   慢慢过去，也不能在锁还没初始化时进 vidJobPush
    Spin = 0ul;
    while (E->VidJobReady == 0 && Spin < 100000ul) {
      KeStallExecutionProcessor(10);
      Spin++;
    }
  }
  for (Node = 0ul; Node < (ULONG)RKG_VID_NODE_COUNT_MAX; Node++) {
    RKG_VID_MC_NODE *M = &Dev->Vid.McNode[Node];

    if (M->Ready != 0) {
      continue;
    }
    if (InterlockedCompareExchange(&M->Init, 1, 0) == 0) {
      KeInitializeSpinLock(&M->Lock);
      InitializeListHead(&M->Order);
      M->Count = 0;
      InterlockedExchange(&M->PreemptFirst, (LONG)RKG_VID_MC_PREEMPT_NONE);   // 还没有应答过抢占
      InterlockedExchange(&M->PreemptLast, (LONG)RKG_VID_MC_PREEMPT_NONE);
      RkgVidMcCntInit(&M->Cnt);
      InterlockedExchange(&M->Ready, 1);             // 发布：锁与链表头都已完成
      continue;
    }
    Spin = 0ul;
    while (M->Ready == 0 && Spin < 100000ul) {
      KeStallExecutionProcessor(10);
      Spin++;
    }
  }
}

#define VID_REJ_PRIV_BIT 12u                         // 位图第 12 位记录提交私有数据长度或可读性拒绝（独立于 RKG_VID_REJ_MAGIC）
#define VID_REJ_GO_BIT   16u                         // 位图高 16 位记录拒绝启动的原因（低 12 位为 RKG_VID_REJ_*）

// ---- 视频作业的结果环（编码与解码共用链表、自旋锁与分配释放逻辑） ----------------------------------------------------
// 每个挂载结果环的视频上下文（单元 3、6、8 的编码上下文与单元 1、2、4、5 的解码上下文；单元 8 与编码共用提交私有数据）各挂一个 16 项环形缓冲，
//   在判定之后、上报栅栏完成之前写入结果，Escape 0xE0A / 0xE0B 在 PASSIVE_LEVEL 持 EncRes.Lock 按用户序号读取。
//   写入时同时核对上下文指针与创建时记录的进程 VM 序号（VmSeq），防止极端情况下池地址跨进程复用造成误写。
//   EncRes.Lock 为叶子自旋锁：临界区仅包含链表查找、单条结果复制与游标推进，不写日志、不分配释放内存。

// 出参判定值与驱动内部判定值逐项相等
C_ASSERT(RKGPU_VID_ENC_RD_DONE == RKG_VID_JOB_DONE);
C_ASSERT(RKGPU_VID_ENC_RD_FAIL == RKG_VID_JOB_FAIL);
C_ASSERT(RKGPU_VID_ENC_RD_TIMEOUT == RKG_VID_JOB_TIMEOUT);
C_ASSERT(RKGPU_VID_ENC_RD_FAULT == RKG_VID_JOB_FAULT);
C_ASSERT(RKGPU_VID_DEC_RD_DONE == RKG_VID_JOB_DONE);
C_ASSERT(RKGPU_VID_DEC_RD_FAIL == RKG_VID_JOB_FAIL);
C_ASSERT(RKGPU_VID_DEC_RD_TIMEOUT == RKG_VID_JOB_TIMEOUT);
C_ASSERT(RKGPU_VID_DEC_RD_FAULT == RKG_VID_JOB_FAULT);
// 编码与解码提交私有数据的用户序号均为 8 字节
C_ASSERT(RTL_FIELD_SIZE(RKG_VID_SUB_ENC_PRIV, UserSeq) == sizeof(ULONG64));
C_ASSERT(RTL_FIELD_SIZE(RKG_VID_SUB_DEC_PRIV, UserSeq) == sizeof(ULONG64));

// 初始化视频结果环仓库（首次创建视频上下文时由 RkgVidJobInit 在 PASSIVE_LEVEL 调用，幂等）。
VOID
RkgVidEncResInit (PGPU_DEVICE Dev)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  ULONG                  Spin;

  if (S->Ready != 0) {
    return;
  }
  if (InterlockedCompareExchange(&S->Init, 1, 0) == 0) {
    KeInitializeSpinLock(&S->Lock);
    S->NextSeq = 0ull;
    InitializeListHead(&S->Rings);
    InterlockedExchange(&S->Ready, 1);             // 发布：锁与链表头已完成初始化
    return;
  }
  Spin = 0ul;
  while ((S->Ready == 0) && (Spin < 100000ul)) {
    KeStallExecutionProcessor(10);
    Spin++;
  }
}

// 用途：在指定环类别中查找匹配上下文的结果环。
// 调用条件：≤ DISPATCH_LEVEL，调用方持有 EncRes.Lock。
// 返回值：匹配的结果环指针；类别不符、VM 序号不符、RingSeq 为 0 或不符、或未挂载时返回 NULL。
static RKG_VID_ENC_RES_RING *
vidResFind (RKG_VID_ENC_RES_STORE *S, PRKG_CONTEXT C, uint32_t WantKind, ULONG64 VmSeq, BOOLEAN CheckVm,
            ULONG64 RingSeq, BOOLEAN CheckSeq)
{
  PLIST_ENTRY L;

  if ((CheckSeq != FALSE) && (RingSeq == 0ull)) {
    return NULL;
  }
  for (L = S->Rings.Flink; L != &S->Rings; L = L->Flink) {
    RKG_VID_ENC_RES_RING *R = CONTAINING_RECORD(L, RKG_VID_ENC_RES_RING, Link);

    if (R->Ctx != (PVOID)C) {
      continue;
    }
    if (R->Kind != WantKind) {
      continue;
    }
    if ((CheckVm != FALSE) && (VmSeq != 0ull) && (R->VmSeq != 0ull) && (R->VmSeq != VmSeq)) {
      continue;
    }
    if ((CheckSeq != FALSE) && (R->RingSeq != RingSeq)) {
      continue;
    }
    return R;
  }
  return NULL;
}

// 用途：读取视频上下文当前挂载结果环的单调序号，供提交入口快照进作业。
// 调用条件：PASSIVE_LEVEL，内部获取 EncRes.Lock。
// 返回值：当前挂载环的非 0 RingSeq；未挂载或类别不符时返回 0。
static ULONG64
vidResContextSeq (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, uint32_t Kind)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  RKG_VID_ENC_RES_RING  *R;
  KIRQL                  Irql;
  ULONG64                Seq = 0ull;

  if ((Ctx == NULL) || (S->Ready == 0)) {
    return 0ull;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, Kind, 0ull, FALSE, 0ull, FALSE);
  if (R != NULL) {
    Seq = R->RingSeq;
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  return Seq;
}

// 单元号 → 结果环类别（ddi.c 建上下文与提交入口快照 RingSeq 两处共用同一映射）：单元 8 是 IEP2 的，
//   解码单元（1、2、4、5）是解码的，其余（编码 3、6）是编码的。
uint32_t
RkgVidResKindOfUnit (uint32_t Unit)
{
  if (RkgpuVidIsIepUnit(Unit) != 0u) {
    return RKG_VID_RES_KIND_IEP2;
  }
  return (RkgpuVidIsDecUnit(Unit) != 0u) ? RKG_VID_RES_KIND_DEC : RKG_VID_RES_KIND_ENC;
}

// 用途：为视频上下文分配并挂载 16 项结果环，分配全设备单调非 0 序号。
// 调用条件：PASSIVE_LEVEL，创建上下文时在 RkgVidJobInit 之后调用。
// 返回值：STATUS_SUCCESS；参数无效返回 STATUS_INVALID_PARAMETER；分配失败返回 STATUS_NO_MEMORY。
NTSTATUS
RkgVidEncResAttach (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, uint32_t Kind)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  RKG_VID_ENC_RES_RING  *R;
  PRKG_PROCESS           P;
  ULONG64                Seq;
  KIRQL                  Irql;

  if ((Ctx == NULL) || (S->Ready == 0)) {
    return STATUS_INVALID_PARAMETER;
  }
  R = (RKG_VID_ENC_RES_RING *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*R), RKG_POOL_TAG);
  if (R == NULL) {
    return STATUS_NO_MEMORY;
  }
  P = (Ctx->Device != NULL) ? RkgProcessFromHandle(Ctx->Device->hKmdProcess) : NULL;
  R->Ctx = (PVOID)Ctx;                             /* ExAllocatePool2 已清零：Head、Count 与各项均为 0 */
  R->VmSeq = ((P != NULL) && (P->Vm != NULL)) ? P->Vm->Seq : 0ull;
  R->Kind = Kind;
  KeAcquireSpinLock(&S->Lock, &Irql);
  Seq = ++S->NextSeq;
  if (Seq == 0ull) {
    Seq = ++S->NextSeq;
  }
  R->RingSeq = Seq;
  InsertTailList(&S->Rings, &R->Link);
  KeReleaseSpinLock(&S->Lock, Irql);
  InterlockedIncrement(&S->Attached);
  return STATUS_SUCCESS;
}

// 用途：上下文销毁时摘除并释放其挂载的结果环。
// 调用条件：PASSIVE_LEVEL，释放上下文池块之前调用；内部获取 EncRes.Lock。
// 返回值：无（未挂结果环时为空操作）。
VOID
RkgVidEncResDetach (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  RKG_VID_ENC_RES_RING  *R = NULL;
  PLIST_ENTRY            L;
  KIRQL                  Irql;

  if ((Ctx == NULL) || (S->Ready == 0)) {
    return;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  for (L = S->Rings.Flink; L != &S->Rings; L = L->Flink) {
    RKG_VID_ENC_RES_RING *Cur = CONTAINING_RECORD(L, RKG_VID_ENC_RES_RING, Link);

    if (Cur->Ctx == (PVOID)Ctx) {
      R = Cur;
      RemoveEntryList(&R->Link);
      break;
    }
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  if (R != NULL) {
    InterlockedIncrement(&S->Detached);
    ExFreePoolWithTag(R, RKG_POOL_TAG);
  }
}

// 锁外公共计数：记录结果环未挂载或上下文已销毁重建导致丢弃的次数，并在首次出现时写出原因日志（≤ DISPATCH_LEVEL）。
static VOID
vidResLogDropIfMissing (RKG_VID_ENC_RES_STORE *S, PRKG_CONTEXT Ctx, uint32_t Fence, ULONG64 UserSeq, uint32_t Verdict,
                        PCSTR KindName, BOOLEAN FoundRing)
{
  LONG Nth;

  if (FoundRing != FALSE) {
    return;
  }
  Nth = InterlockedIncrement(&S->Drops);
  if (InterlockedCompareExchange(&S->DropsShown, 1, 0) == 0) {
    GpuLog('W', "vdec: %s result of fence %u seq %llu (verdict %u) is not kept: context %p has no matching result "
           "ring; later ones are only counted #%ld", KindName, Fence, UserSeq, Verdict, Ctx, Nth);
  }
}

// 用途：将一项编码结果写入所属编码上下文的结果环。
// 调用条件：≤ DISPATCH_LEVEL，内部获取 EncRes.Lock。
// 返回值：无。
VOID
RkgVidEncResPut (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 VmSeq, ULONG64 RingSeq, ULONG64 UserSeq,
                 const rkgpu_video_enc_result *Item)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  RKG_VID_ENC_RES_RING  *R;
  KIRQL                  Irql;
  uint32_t               Over;

  if ((Ctx == NULL) || (Item == NULL) || (S->Ready == 0)) {
    return;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_ENC, VmSeq, TRUE, RingSeq, TRUE);
  if (R != NULL) {
    Over = RkgpuVencResultRingPut(R->u.Ent, &R->Head, &R->Count, (uint64_t)UserSeq, Item);
    InterlockedIncrement(&S->Put);
    if (Over != 0u) {
      InterlockedIncrement(&S->Overwrites);
    }
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  vidResLogDropIfMissing(S, Ctx, Item->Fence, UserSeq, Item->Verdict, "encode", (R != NULL) ? TRUE : FALSE);
}

// 用途：按编码上下文与用户序号查询一项编码结果（Escape 0xE0A）。
//   当 DxgkDdiEscape 传入的 pPrivateDriverData 位于分页池时，在 DISPATCH_LEVEL 写入 Out 会触发缺页蓝屏。
//   因此，持自旋锁期间仅复制到栈上临时结构 Tmp，释放自旋锁回到 PASSIVE_LEVEL 后再写入 Out。
// 调用条件：PASSIVE_LEVEL，内部获取 EncRes.Lock。
// 返回值：1 表示命中并填写 Out，0 表示未找到。
uint32_t
RkgVidEncResGet (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 UserSeq, rkgpu_video_enc_result *Out)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  RKG_VID_ENC_RES_RING  *R;
  rkgpu_video_enc_result Tmp;
  KIRQL                  Irql;
  uint32_t               Found = 0u;

  if ((Ctx == NULL) || (Out == NULL) || (S->Ready == 0)) {
    return 0u;
  }
  RtlZeroMemory(&Tmp, sizeof(Tmp));
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_ENC, 0ull, FALSE, 0ull, FALSE);
  if (R != NULL) {
    Found = RkgpuVencResultRingFind(R->u.Ent, R->Head, R->Count, (uint64_t)UserSeq, &Tmp);
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  if (Found != 0u) {
    *Out = Tmp;
  }
  return Found;
}

// 用途：将一项解码结果写入所属解码上下文的结果环。
// 调用条件：≤ DISPATCH_LEVEL，内部获取 EncRes.Lock。
// 返回值：无。
VOID
RkgVidDecResPut (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 VmSeq, ULONG64 RingSeq, ULONG64 UserSeq,
                 const rkgpu_video_dec_result *Item)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  RKG_VID_ENC_RES_RING  *R;
  KIRQL                  Irql;
  uint32_t               Over;

  if ((Ctx == NULL) || (Item == NULL) || (S->Ready == 0)) {
    return;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_DEC, VmSeq, TRUE, RingSeq, TRUE);
  if (R != NULL) {
    Over = RkgpuVdecResultRingPut(R->u.Dec, &R->Head, &R->Count, (uint64_t)UserSeq, Item);
    InterlockedIncrement(&S->Put);
    if (Over != 0u) {
      InterlockedIncrement(&S->Overwrites);
    }
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  vidResLogDropIfMissing(S, Ctx, Item->Fence, UserSeq, Item->Verdict, "decode", (R != NULL) ? TRUE : FALSE);
}

// 用途：按解码上下文与用户序号查询一项解码结果（Escape 0xE0B）。
//   当 DxgkDdiEscape 传入的 pPrivateDriverData 位于分页池时，在 DISPATCH_LEVEL 写入 Out 会触发缺页蓝屏。
//   因此，持自旋锁期间仅复制到栈上临时结构 Tmp，释放自旋锁回到 PASSIVE_LEVEL 后再写入 Out 或置 Out->Found = 0。
// 调用条件：PASSIVE_LEVEL，内部获取 EncRes.Lock。
// 返回值：1 表示命中并填写 Out，0 表示未找到。
uint32_t
RkgVidDecResGet (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 UserSeq, rkgpu_video_dec_result *Out)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  RKG_VID_ENC_RES_RING  *R;
  rkgpu_video_dec_result Tmp;
  KIRQL                  Irql;
  uint32_t               Found = 0u;

  if (Out == NULL) {
    return 0u;
  }
  if ((Ctx == NULL) || (S->Ready == 0)) {
    Out->Found = 0u;
    return 0u;
  }
  RtlZeroMemory(&Tmp, sizeof(Tmp));
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_DEC, 0ull, FALSE, 0ull, FALSE);
  if (R != NULL) {
    Found = RkgpuVdecResultRingFind(R->u.Dec, R->Head, R->Count, (uint64_t)UserSeq, &Tmp);
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  if (Found != 0u) {
    *Out = Tmp;
  } else {
    Out->Found = 0u;
  }
  return Found;
}

// 用途：将一项 IEP2 检测结果写入所属 IEP2 上下文的结果环。
// 调用条件：≤ DISPATCH_LEVEL，内部获取 EncRes.Lock。
// 返回值：无。
VOID
RkgVidIepResPut (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 VmSeq, ULONG64 RingSeq, ULONG64 UserSeq,
                 const rkgpu_video_iep_result *Item)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  RKG_VID_ENC_RES_RING  *R;
  KIRQL                  Irql;
  uint32_t               Over;

  if ((Ctx == NULL) || (Item == NULL) || (S->Ready == 0)) {
    return;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_IEP2, VmSeq, TRUE, RingSeq, TRUE);
  if (R != NULL) {
    Over = RkgpuViepResultRingPut(R->u.Iep, &R->Head, &R->Count, (uint64_t)UserSeq, Item);
    InterlockedIncrement(&S->Put);
    if (Over != 0u) {
      InterlockedIncrement(&S->Overwrites);
    }
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  vidResLogDropIfMissing(S, Ctx, Item->Fence, UserSeq, Item->Verdict, "iep2", (R != NULL) ? TRUE : FALSE);
}

// 用途：按 IEP2 上下文与用户序号查询一项检测结果（Escape 0xE0C）。
//   当 DxgkDdiEscape 传入的 pPrivateDriverData 位于分页池时，在 DISPATCH_LEVEL 写入 Out 会触发缺页蓝屏。
//   因此，持自旋锁期间仅复制到栈上临时结构 Tmp，释放自旋锁回到 PASSIVE_LEVEL 后再写入 Out。
// 调用条件：PASSIVE_LEVEL，内部获取 EncRes.Lock。
// 返回值：1 表示命中并填写 Out，0 表示未找到（Out 不动）。
uint32_t
RkgVidIepResGet (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 UserSeq, rkgpu_video_iep_result *Out)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid.EncRes;
  RKG_VID_ENC_RES_RING  *R;
  rkgpu_video_iep_result Tmp;
  KIRQL                  Irql;
  uint32_t               Found = 0u;

  if ((Ctx == NULL) || (Out == NULL) || (S->Ready == 0)) {
    return 0u;
  }
  RtlZeroMemory(&Tmp, sizeof(Tmp));
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_IEP2, 0ull, FALSE, 0ull, FALSE);
  if (R != NULL) {
    Found = RkgpuViepResultRingFind(R->u.Iep, R->Head, R->Count, (uint64_t)UserSeq, &Tmp);
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  if (Found != 0u) {
    *Out = Tmp;
  }
  return Found;
}


static ULONG vidJobClaimBit (const RKG_VID_JOB *J, ULONG Unit, ULONG BitNo);

// 拒绝启动的原因行：同一个进程同一个引擎同一个原因只写第一次，之后只计数。去重与校验拒绝共用同一张表
//   （位图的高 16 位），原因码是 RKG_VID_JOB_GO_*；Unit 是本引擎期望的单元号（1～8），与校验拒绝同一口径。
//   影子目录的写法取自引擎描述（第 2 版写 dir，VSI 写 pta）。ShadPa 单独给：没有影子目录的那一档写 0
static VOID
vidJobGoRefused (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Go, const RKG_VID_JOB *J, ULONG64 ShadPa)
{
  RKG_VID_JOB_ENG *E;
  ULONG        Unit = vidJobUnitOf(Dev, EngIx);

  if (Go >= RKG_VID_JOB_GO_TOTAL || EngIx >= RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid.Eng[EngIx];
  InterlockedIncrement(&E->VidRefused[Go]);
  if (vidJobClaimBit(J, Unit, VID_REJ_GO_BIT + Go) == 0ul) {
    return;
  }
  GpuLog('W', "vdec: job %u (pid %p, %s%llx) not started: %s; the same reason is only counted after this", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, vidEngDesc[EngIx].Log->ShadWord, ShadPa, RkgVidJobGoName(Go, EngIx));
}

// 拒绝原因（校验拒绝与拒绝启动）的行按"每个提交进程每单元每原因"去重：一个进程第一次出现某个原因时写一行，同一进程
//   同一单元再出现同一原因只计数；另一个进程第一次出现时照写——后启动的进程也要在日志里看到自己的拒绝原因（探针
//   按本进程的 pid 判定）。进程按作业的归属键认（RkgVidRejKey：提交进程 VM 的 RKG_VM.Seq），不按进程号：同一台虚拟机
//   的来宾进程在宿主上共用 vmmem 的进程号，按进程号去重会让一个来宾吞掉另一个来宾的第一行；行里仍写进程号。
//   单元号进入键：同一个进程先有单元 1 的某个原因时，单元 2 的同一原因仍然要写自己的那一行。
//   范围不能是"每设备"：那样第二个进程起一行都看不到。标记放在这份静态小表里（GPU_VIDEO 与进程对象都不加字段），
//   表的结构、占槽与轮换的规则在 video_calc.h 的 RkgVidRejClaim。表整个驱动一份、不分适配器（拒绝行本身不带适配器
//   信息，计数 VidReject / VidRefused 仍是每引擎一份）。
static RKG_VID_REJ_TABLE VidRejTable;

// 认领"给这个进程、这个单元第一次写这个原因"：返回非 0 = 调用者写原因行；返回 0 = 同进程同单元已写过，只计数
static ULONG
vidJobClaimBit (const RKG_VID_JOB *J, ULONG Unit, ULONG BitNo)
{
  return (ULONG)RkgVidRejClaim(&VidRejTable, RkgVidRejKey(J->VmSeq, J->Pid), (uint32_t)Unit, (uint32_t)BitNo);
}

// 同一个原因位下有几种字段时按（原因位，字段名）认领：返回 RKG_VID_REJ_CLAIM_*（1 = 写原因行，2 = 写一次"表已满"
//   的行，0 = 只计数）。Field 为 NULL 时与 vidJobClaimBit 相同
static ULONG
vidJobClaimField (const RKG_VID_JOB *J, ULONG Unit, ULONG BitNo, PCSTR Field)
{
  return (ULONG)RkgVidRejClaimField(&VidRejTable, RkgVidRejKey(J->VmSeq, J->Pid), (uint32_t)Unit, (uint32_t)BitNo,
                                    Field);
}

// 字段表已满时的一行（每个进程每个单元只写一次）：写出这一次的原因、字段与取值，说明此后新的字段只计数
static VOID
vidJobRejFullLog (const RKG_VID_JOB *J, ULONG Unit, ULONG BitNo, PCSTR Field, ULONG Value)
{
  GpuLog('W', "vdec: submit %u refused: pid %p ctx %p reason bit %u field %s, value 0x%x; the reason table of this "
         "process on unit %u is full (%u fields), new fields are only counted after this", J->FenceId,
         (PVOID)(ULONG_PTR)J->Pid, J->Ctx, BitNo, Field, Value, Unit, (ULONG)RKG_VID_REJ_FIELD_COUNT);
}

// 校验拒绝的一行（原文照 docs\video\engine\validation\reference.md）。同一原因每个进程每个单元只写第一次，
//   之后只计数；同一个原因码下有几种字段（RkgVidValidRejField 不为 NULL）时，每种字段名第一次各写一行。
//   ResvStart / ResvSize 是本进程的预留区（只有"地址落在预留区"那一行用得到）。
//   原因码 3、4、6 的句子里随单元变化的部分（收哪些格式、条目上限、范围）取自本引擎单元的校验描述
//   （video_wtab.h 的 RkgVidValidUnitOf），不按单元号分支。
//   Unit 是引擎期望的单元号（RkgVidJobUnitOfEngine），不是被拒的取值：原因码 2 的取值是头里的单元号。
static VOID
vidJobReject (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, uint32_t Code, const RKG_VID_VALID_RES *Res,
              ULONG64 ResvStart, ULONG64 ResvSize)
{
  RKG_VID_JOB_ENG *E;
  const RKG_VID_VALID_UNIT *U;
  ULONG        Unit;
  PCSTR        Field;
  ULONG        Claim;

  if (Code >= RKG_VID_REJ_TOTAL || EngIx >= RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid.Eng[EngIx];
  Unit = vidJobUnitOf(Dev, EngIx);
  U = RkgVidValidUnitOf((uint32_t)Unit);
  InterlockedIncrement(&E->VidReject[Code]);
  Field = RkgVidValidRejField(Code, Res);
  Claim = vidJobClaimField(J, Unit, Code, Field);
  if (Claim == RKG_VID_REJ_CLAIM_COUNT) {
    return;                                        // 本进程本单元已经写过这一行（这个原因，这种字段）
  }
  if (Claim == RKG_VID_REJ_CLAIM_FULL) {
    vidJobRejFullLog(J, Unit, Code, Field, Res->Value);
    return;
  }
  switch (Code) {
  case RKG_VID_REJ_MAGIC:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p magic %08x != 'WKGR'", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
           J->Ctx, Res->Value);
    break;
  case RKG_VID_REJ_VERSION:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p version %u != 1", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
           J->Ctx, Res->Value);
    break;
  case RKG_VID_REJ_UNIT:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p unit %u != %u (%s)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
           J->Ctx, Res->Value, Unit, RkgVidJobUnitName(Unit));
    break;
  case RKG_VID_REJ_FORMAT:
    if (Res->Field == NULL) {                      // 头里的格式号不是本单元收的
      // "format %u %s" 一段是探针查找的原文，不改；字段名与十六进制的取值接在其后
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p format %u %s; field %s, value 0x%x", J->FenceId,
             (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Value, (U != NULL) ? U->FormatText : "?", Field, Res->Value);
    } else {
      // 按单元的整表核对拒绝（单元 4 的 0x0D4 与格式号不符或缺这一条）：写条目、寄存器、字段名与取值。缺条目时
      //   Entry 是 RKG_VID_VALID_NO_ENTRY，按有符号写成 -1
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %d reg 0x%x %s, value 0x%x", J->FenceId,
             (PVOID)(ULONG_PTR)J->Pid, J->Ctx, (int)Res->Entry, Res->Reg, Res->Field, Res->Value);
    }
    break;
  case RKG_VID_REJ_COUNT:
    if (Res->Value == 0u) {                        // 命令缓冲非 0、写表为空：单元会按上一个作业留下的寄存器执行
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p count 0: the write table is empty but the command buffer "
             "is not", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Ctx);
    } else {
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p count %u > %u", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
             J->Ctx, Res->Value, (U != NULL) ? U->MaxEntries : 0u);
    }
    break;
  case RKG_VID_REJ_ALIGN:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x not 4-byte aligned, value 0x%x", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, Res->Value);
    break;
  case RKG_VID_REJ_RANGE:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x %s, value 0x%x", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, (U != NULL) ? U->RangeText : "?", Res->Value);
    break;
  case RKG_VID_REJ_KERNEL:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x is kernel-owned (%s), value 0x%x", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, RkgVidValidKnownName(Res->Kind), Res->Value);
    break;
  case RKG_VID_REJ_DUP:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p reg 0x%x at entry %u and %u, value 0x%x", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Reg, Res->Entry, Res->Entry2, Res->Value);
    break;
  case RKG_VID_REJ_FLAGS:
    if (Res->Entry == RKG_VID_VALID_NO_ENTRY) {
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p header flags 0x%x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
             J->Ctx, Res->Value);
    } else {
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u flags 0x%x", J->FenceId, (PVOID)(ULONG_PTR)J->Pid,
             J->Ctx, Res->Entry, Res->Value);
    }
    break;
  case RKG_VID_REJ_IOVA_HI:
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x iova 0x%x >= 0xFFE00000", J->FenceId,
           (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, Res->Value);
    break;
  case RKG_VID_REJ_IOVA_MAP:
    /* 地址在影子里没有映射：这一笔不执行、按失败上报（用户态拿到 hwfail，不会等到超时）。行里写出条目、寄存器、地址与
       本引擎影子表的名字，便于与"影子同步把它裁掉了"或"复制页表项之后还没回填"对上 */
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x iova 0x%x has no mapping in the process's %s "
           "page table (the unit can only reach what that 4 GiB directory covers); the job fails instead of reading "
           "unmapped memory", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, Res->Value,
           vidEngDesc[EngIx].Log->ShadWord);
    break;
  default:                                         // RKG_VID_REJ_IOVA_RESV
    GpuLog('W', "vdec: submit %u refused: pid %p ctx %p entry %u reg 0x%x iova 0x%x in reservation [0x%llx, 0x%llx)",
           J->FenceId, (PVOID)(ULONG_PTR)J->Pid, J->Ctx, Res->Entry, Res->Reg, Res->Value, ResvStart,
           ResvStart + ResvSize);
    break;
  }
}

// ---- 两引擎节点的分派、上报表与按节点应答（VID-ENG-MCORE，docs\video\engine\multicore\design.md） --------------------
// 判定的纯函数在 video_mcore_calc.h（RkgVidMcPick、RkgVidMcCnt*、绑定表与抢占的模型）；本文件只做取输入、动链表
//   与按结果上报。锁的次序：引擎的 VidJobLock（引擎号小的先）→ 节点的上报表锁（RKG_VID_MC_NODE.Lock）→
//   GPU_DEVICE.ReportLock[节点序]。上报表锁内不写日志、不分配、不调用系统回调以外的函数；ISR 不取这几把锁。

// 节点序 → 主引擎号与第二引擎号，返回"是不是两引擎节点"。单引擎节点（节点表的引擎集合只有主引擎一位）与节点表
//   还没发布、节点 0、越界的节点序都按单引擎处理（主引擎按调用者传入的引擎号）。节点表在一次启动设备之内不变，
//   两引擎与否因此不随单个作业改变
static BOOLEAN
vidMcEnginesOf (PGPU_DEVICE Dev, uint32_t NodeOrdinal, uint32_t EngIx, uint32_t *MasterEng, uint32_t *SecondEng)
{
  const RKG_VID_NODE_TABLE *T = RkgVidNodeTableGet(Dev);
  uint32_t Set = RkgVidNodeEngines(T, NodeOrdinal);
  uint32_t Master = EngIx;

  if (Set != 0u) {
    Master = T->Node[NodeOrdinal].EngIx;           // Set 非 0 时 T 一定非 NULL 且节点序有效（RkgVidNodeEngines 的口径）
  }
  if (MasterEng != NULL) {
    *MasterEng = Master;
  }
  if (SecondEng != NULL) {
    *SecondEng = RKG_VID_MC_PICK_NONE;
  }
  return (RkgVidMcSetPair(Set, Master, SecondEng) >= 2u) ? TRUE : FALSE;
}

// 一个引擎的分派入参（诊断行与 RkgVidMcPick 的 Usable/Depth）：五项都是各引擎自己的状态，无锁读快照即可
//   （可用性是分派的参考，不是互斥的判据）。运行时电源的两项在节点的整个下电与上电期间至少有一项为真（下电先置
//   RtpmHold、断电之后置 RtpmOff 再清 RtpmHold；上电先置 RtpmHold、全部单元上电之后才清两项），因此切换期间到达的
//   上下文仍按队列深度在两个引擎之间选。深度是队列里的作业数（正在执行的那一个也在内，见 VidQueueDepth 的说明）
typedef struct _VID_MC_ENG_STATE {
  uint32_t Depth;      // 队列深度（VidQueueDepth 的快照）
  uint32_t Running;    // 1 = 本引擎的单元在运行
  uint32_t Off;        // 1 = 单元由运行时电源关闭（RtpmOff）
  uint32_t Hold;       // 1 = 推队列暂停（RtpmHold）
  uint32_t Broken;     // 1 = 单元已标为失效
  uint32_t ResetAsk;   // 非 0 = 复位待处理或正在进行
  uint32_t Usable;     // 上五项按 RkgVidMcUsable 折算的可用性
} VID_MC_ENG_STATE;

static VOID
vidMcEngStateOf (PGPU_DEVICE Dev, uint32_t EngIx, VID_MC_ENG_STATE *S)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);

  S->Depth = (uint32_t)InterlockedCompareExchange(&Dev->Vid.Eng[EngIx].VidQueueDepth, 0, 0);
  S->Running = (D != NULL && Dev->Vid.Unit[D->PwrUnit].Running != FALSE) ? 1u : 0u;
  S->Off = (uint32_t)InterlockedCompareExchange(&Dev->Vid.Eng[EngIx].RtpmOff, 0, 0);
  S->Hold = (uint32_t)InterlockedCompareExchange(&Dev->Vid.Eng[EngIx].RtpmHold, 0, 0);
  S->Broken = (vidEngBroken(Dev, EngIx) != FALSE) ? 1u : 0u;
  S->ResetAsk = (uint32_t)InterlockedCompareExchange(&Dev->Vid.Eng[EngIx].VidResetAsk, 0, 0);
  S->Usable = RkgVidMcUsable(S->Running, S->Off, S->Hold, S->Broken, S->ResetAsk);
}

// 上报表链表里本上下文最早的一项（绑定表满时的回退判据：链表项自带上下文指针与节点内引擎序）。返回 1 = 找到
static uint32_t
vidMcOrderFindCtx (const RKG_VID_MC_NODE *M, const void *Ctx, uint32_t *Eng)
{
  LIST_ENTRY *L;

  for (L = M->Order.Flink; L != &M->Order; L = L->Flink) {
    const RKG_VID_JOB *J = CONTAINING_RECORD(L, RKG_VID_JOB, OrderLink);

    if (J->Ctx == Ctx) {
      if (Eng != NULL) {
        *Eng = J->McEng;
      }
      return 1u;
    }
  }
  return 0u;
}

// 表里已有结果、还没上报的项数（一轮上报之后统计，OrderHeldMax 的口径）
static uint32_t
vidMcHeldNow (const RKG_VID_MC_NODE *M)
{
  LIST_ENTRY *L;
  uint32_t    N = 0u;

  for (L = M->Order.Flink; L != &M->Order; L = L->Flink) {
    if (CONTAINING_RECORD(L, RKG_VID_JOB, OrderLink)->McState != RKG_VID_MC_ST_NONE) {
      N++;
    }
  }
  return N;
}

// 判定结果 → 上报表的结果栏（RKG_VID_JOB_* 与 RKG_VID_MC_ST_* 的同一张映射；其余取值按失败）
static uint32_t
vidMcStateOfVerdict (uint32_t Verdict)
{
  switch (Verdict) {
  case RKG_VID_JOB_DONE:    return RKG_VID_MC_ST_DONE;
  case RKG_VID_JOB_TIMEOUT: return RKG_VID_MC_ST_TIMEOUT;
  case RKG_VID_JOB_FAULT:   return RKG_VID_MC_ST_FAULT;
  default:                  return RKG_VID_MC_ST_FAIL;
  }
}

// 推迟中的页错误扫描：节点的两个引擎里有页错误现场等着上报、且它的肇事栅栏号已不高于该节点最后上报的完成值
//   （主引擎的 VidLastFence，两引擎节点共用同一个值）时，把引擎号与栅栏号记给出参（至多两个引擎），由调用者在
//   放开上报表锁之后补报（vidPfReport 写日志，上报表锁内不写）。纯判据是 video_mcore_calc.h 的 RkgVidMcPfReady
static VOID
vidMcPfScan (PGPU_DEVICE Dev, uint32_t MasterEng, uint32_t SecondEng, uint32_t *PfEng, UINT *PfFence, uint32_t *PfN)
{
  const uint32_t Eng[2] = { MasterEng, SecondEng };
  uint32_t       Last = (uint32_t)InterlockedCompareExchange(&Dev->Vid.Eng[MasterEng].VidLastFence, 0, 0);
  uint32_t       I;

  for (I = 0u; I < 2u; I++) {
    RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[Eng[I]];

    if (InterlockedCompareExchange(&E->VidPfPending, 0, 0) != 0 &&
        RkgVidMcPfReady((uint32_t)E->VidPfFence, Last) != 0u) {
      PfEng[*PfN] = Eng[I];
      PfFence[*PfN] = E->VidPfFence;
      (*PfN)++;
    }
  }
}

// 分派诊断行的限次（每个两引擎节点前这么多次提交各写一行，之后只走计数）：板上的两核判据只有四个计数
//   （VIDEO_STATE 的 Rg0Start、Rg1Start、Rg1Node 与 RgMcPairStart），"核 1 没有启动"分不清"驱动没把核 1
//   放进可用集合"与"两个引擎都空闲、没有可分的排队作业"——两句话要靠这一行的深度与可用性分出来
//   （board-checks.psd1 的 rga3-idle 按 info.dispatch 收它）
#define RKG_VID_MC_LOG_FIRST  8

// 一次两引擎节点的分派写一行（前 RKG_VID_MC_LOG_FIRST 次；调用者在放掉上报表锁之后调用，锁内不写日志）：
//   两个引擎的队列深度、可用性与可用性的五项输入，以及这次选中的节点内引擎序与原因档（RkgVidMcPickWhy）。
//   作业的提交不是完成路径，可以在这里写日志（PASSIVE）
static VOID
vidMcDispatchLog (PGPU_DEVICE Dev, RKG_VID_MC_NODE *M, uint32_t Node, uint32_t MasterEng, uint32_t SecondEng,
                  uint32_t Inflight, const VID_MC_ENG_STATE St[2], uint32_t Picked, uint32_t Why)
{
  LONG Nth = InterlockedIncrement(&M->DbgShown);

  UNREFERENCED_PARAMETER(Dev);
  if (Nth > (LONG)RKG_VID_MC_LOG_FIRST) {
    return;
  }
  GpuLog('I', "vdec: node %u dispatch %ld: master engine %u depth %u usable %u (running %u off %u hold %u broken %u "
         "reset %u), second engine %u depth %u usable %u (running %u off %u hold %u broken %u reset %u), context in "
         "flight %u -> node engine %u (%s; the first %u submissions of this node are written like this, then only "
         "counted)",
         Node, Nth, MasterEng, St[0].Depth, St[0].Usable, St[0].Running, St[0].Off, St[0].Hold, St[0].Broken,
         St[0].ResetAsk, SecondEng, St[1].Depth, St[1].Usable, St[1].Running, St[1].Off, St[1].Hold, St[1].Broken,
         St[1].ResetAsk, Inflight, Picked, RkgVidMcPickWhyText(Why), (uint32_t)RKG_VID_MC_LOG_FIRST);
}

// 两引擎节点的提交分派与登记（RkgVidSubmit 的选引擎段）。同一把上报表锁里：查上下文的绑定（绑定表满时按上报表
//   链表回退）、按 RkgVidMcPick 选引擎、登记上下文的在途数、把作业按提交次序登记进上报表——选引擎与登记必须在
//   同一把锁内完成，否则两个线程同时提交同一上下文可能各选一个引擎；登记按链表尾追加保证表内是提交次序。
//   单引擎节点（集合只有主引擎一位）原样返回主引擎号、不登记：提交、上报与抢占走起点的直接路径。
//   没有可用的引擎（两个都不能接作业、已失效或正在复位）时进主引擎，按起点"引擎不可用"的现有路径处理（泵拒绝
//   启动并写原因行）。由运行时电源关着的引擎算可用（vidMcEngStateOf 的 Usable）：作业留在它的队列里，节点回到
//   F0 时启动。
//   返回选中的引擎号
static uint32_t
vidMcSubmit (PGPU_DEVICE Dev, uint32_t NodeOrdinal, uint32_t MasterEng, RKG_VID_JOB *J)
{
  RKG_VID_MC_NODE *M = &Dev->Vid.McNode[NodeOrdinal];
  VID_MC_ENG_STATE St[2];
  uint32_t  SecondEng;
  uint32_t  Depth[2];
  uint32_t  Usable[2];
  uint32_t  EngOrder = 0u;
  uint32_t  Inflight = 0u;
  uint32_t  Why = RKG_VID_MC_WHY_NONE;
  KIRQL     Irql;

  J->McReg = 0u;
  J->McState = RKG_VID_MC_ST_NONE;
  J->McEng = 0u;
  if (vidMcEnginesOf(Dev, NodeOrdinal, MasterEng, NULL, &SecondEng) == FALSE) {
    return MasterEng;                              // 单引擎节点：起点路径
  }
  if (M->Ready == 0) {
    return MasterEng;                              // 防御：锁还没初始化（RkgVidJobInit 先于一切提交，到不了这里）
  }
  KeAcquireSpinLock(&M->Lock, &Irql);
  if (RkgVidMcCtxBound(&M->Ctx, J->Ctx, &EngOrder) == 0u) {
    if (vidMcOrderFindCtx(M, J->Ctx, &EngOrder) != 0u) {
      Inflight = 1u;                               // 绑定表满：按上报表链表回退，链表项自带上下文与引擎序
    }
  } else {
    Inflight = 1u;                                 // 有在途作业：进它绑定着的引擎（Pick 原样返回它）
  }
  vidMcEngStateOf(Dev, MasterEng, &St[0]);
  vidMcEngStateOf(Dev, SecondEng, &St[1]);
  Depth[0] = St[0].Depth;
  Depth[1] = St[1].Depth;
  Usable[0] = St[0].Usable;
  Usable[1] = St[1].Usable;
  EngOrder = RkgVidMcPick(Inflight, EngOrder, Depth, Usable);
  Why = RkgVidMcPickWhy(Inflight, EngOrder, Depth, Usable);
  if (EngOrder == RKG_VID_MC_PICK_NONE) {
    EngOrder = 0u;                                 // 没有可用的引擎：进主引擎，按"引擎不可用"的现有路径处理
  }
  (VOID)RkgVidMcCtxBind(&M->Ctx, J->Ctx, EngOrder); // 表满时没有登记：此后按链表回退找绑定，正确性不依赖本表
  J->McEng = EngOrder;
  InsertTailList(&M->Order, &J->OrderLink);
  M->Count++;
  RkgVidMcCntReg(&M->Cnt, (uint32_t)M->Count);
  J->McReg = 1u;
  KeReleaseSpinLock(&M->Lock, Irql);
  vidMcDispatchLog(Dev, M, NodeOrdinal, MasterEng, SecondEng, Inflight, St, EngOrder, Why);
  return (EngOrder == 0u) ? MasterEng : SecondEng;
}

// 两引擎节点的提交在登记之后回退（RkgVidSubmit 的分页拒绝路径：拒绝返回 STATUS_INVALID_PARAMETER、不登记完成）：
//   从上报表摘出本作业、上下文的在途数减一。作业的释放由调用者做
static VOID
vidMcSubmitAbort (PGPU_DEVICE Dev, uint32_t NodeOrdinal, RKG_VID_JOB *J)
{
  RKG_VID_MC_NODE *M = &Dev->Vid.McNode[NodeOrdinal];
  KIRQL     Irql;

  if (J->McReg == 0u) {
    return;
  }
  KeAcquireSpinLock(&M->Lock, &Irql);
  RemoveEntryList(&J->OrderLink);
  M->Count--;
  RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
  J->McReg = 0u;
  KeReleaseSpinLock(&M->Lock, Irql);
}

// 清队列里不补报的作业（进程销毁时不在队首连续段里的那些：不报完成、只释放）也要离开节点的上报表——它们不会再
//   有完成判定，留在表里就是悬挂项。调用点在 vidJobPurgeRun 处理摘出链表的循环里，此刻没有持引擎的 VidJobLock
static VOID
vidMcOrderDrop (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J)
{
  RKG_VID_MC_NODE *M;
  KIRQL     Irql;

  if (J->McReg == 0u) {
    return;
  }
  M = &Dev->Vid.McNode[vidJobNodeOf(Dev, EngIx)];
  KeAcquireSpinLock(&M->Lock, &Irql);
  RemoveEntryList(&J->OrderLink);
  M->Count--;
  RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
  J->McReg = 0u;
  KeReleaseSpinLock(&M->Lock, Irql);
}

// 应答抢占时记下被撤回的栅栏号区间（调用者持 M->Lock，与清 Ask 同一段临界区）：下界是应答的抢占栅栏号，上界是
//   表里不小于它的最大栅栏号（没有时是下界减一 = 空区间）；已记下的区间并进来——上一次应答之后还没有处置的项
//   仍被它盖着。区间一经写下不再缩小：上报与清队列按它跳过被撤回的提交（判定是 video_mcore_calc.h 的
//   RkgVidMcPreemptFence），重提交的新栅栏号大于上界、照常处理
static VOID
vidMcPreemptNoteLocked (RKG_VID_MC_NODE *M, uint32_t AskFence)
{
  LIST_ENTRY *L;
  uint32_t First = AskFence;
  uint32_t Last = AskFence - 1u;

  if ((uint32_t)M->PreemptFirst != RKG_VID_MC_PREEMPT_NONE) {
    if ((int32_t)((uint32_t)M->PreemptFirst - First) < 0) {
      First = (uint32_t)M->PreemptFirst;
    }
    if ((int32_t)((uint32_t)M->PreemptLast - Last) > 0) {
      Last = (uint32_t)M->PreemptLast;
    }
  }
  for (L = M->Order.Flink; L != &M->Order; L = L->Flink) {
    uint32_t F = CONTAINING_RECORD(L, RKG_VID_JOB, OrderLink)->FenceId;

    if ((int32_t)(F - First) >= 0 && (int32_t)(F - Last) > 0) {
      Last = F;
    }
  }
  M->PreemptFirst = (LONG)First;
  M->PreemptLast = (LONG)Last;
}

// 被抢占应答撤回的作业数（诊断出参）与释放行的限次
static volatile LONG vidMcPreemptDrop;
static volatile LONG vidMcPreemptShown;
#define RKG_VID_MC_PREEMPT_DROP_LOG_FIRST  8

// 被撤回的作业释放时写一行（限次）：系统已没有这个栅栏号的待处理记录，报它的完成会判 0x119（子类型 1），所以
//   不报完成、直接释放；它由系统重新提交（新的、更大的栅栏号）再进来。上报表锁内不写日志，调用点在放锁之后
static VOID
vidMcPreemptDropLog (uint32_t Node, uint32_t Fence, uint32_t First, uint32_t Last)
{
  InterlockedIncrement(&vidMcPreemptDrop);
  if (InterlockedIncrement(&vidMcPreemptShown) <= RKG_VID_MC_PREEMPT_DROP_LOG_FIRST) {
    GpuLog('W', "vdec: fence %u on node %u is dropped without a completion: the answered preemption (fence %u, up to "
           "%u) withdrew it; it comes back resubmitted with a new fence", Fence, Node, First, Last);
  }
}

// 节点计数 PairStart：本引擎开始执行队首作业时另一引擎有作业正在执行（两核在跑的证明；单引擎节点不加）。
//   启动成功之后调用（vidJobPump 写出启动位并放掉"正在启动"计数的那一步），此刻没有持任何锁：取上报表锁计数
static VOID
vidMcCntStart (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_MC_NODE *M;
  uint32_t  MasterEng;
  uint32_t  SecondEng;
  uint32_t  Node = vidJobNodeOf(Dev, EngIx);
  KIRQL     Irql;

  if (vidMcEnginesOf(Dev, Node, EngIx, &MasterEng, &SecondEng) == FALSE) {
    return;
  }
  M = &Dev->Vid.McNode[Node];
  if (M->Ready == 0) {
    return;
  }
  KeAcquireSpinLock(&M->Lock, &Irql);
  RkgVidMcCntStart(&M->Cnt,
                   (InterlockedCompareExchange(&Dev->Vid.Eng[SecondEng].VidJobBusy, 0, 0) != 0) ? 1u : 0u);
  KeReleaseSpinLock(&M->Lock, Irql);
}

// 应答抢占时从队列摘下的、还没有开始的作业（锁内摘下，锁外上报 DMA_PREEMPTED 之后释放）。作业经 RKG_VID_JOB.Link
//   挂在 Jobs 上：从引擎队列摘下的作业此刻已离开队列，两引擎节点的暂存项此前已离开引擎队列，Link 都空着
typedef struct _VID_PREEMPT_TAKE {
  LIST_ENTRY Jobs;
  UINT       AskFence;    // 应答的抢占栅栏号
  uint32_t   N;           // 摘下的作业数
  UINT       First;       // 摘下的作业里最小的栅栏号（N 为 0 时为 0）
  UINT       Last;        // 最大的栅栏号
} VID_PREEMPT_TAKE;

// 应答行的限次：前这么多次应答写整行，之后只计数（VidPreemptDone、VidPreemptDropped）
#define RKG_VID_PREEMPT_LOG_FIRST  16

static VOID
vidPreemptTakeInit (VID_PREEMPT_TAKE *T)
{
  InitializeListHead(&T->Jobs);
  T->AskFence = 0u;
  T->N = 0u;
  T->First = 0u;
  T->Last = 0u;
}

// 把一个摘下的作业记进 T（调用者持着它所在队列的锁，作业已离开引擎队列与上报表）
static VOID
vidPreemptTakeAdd (VID_PREEMPT_TAKE *T, RKG_VID_JOB *J)
{
  if ((T->N == 0u) || ((int32_t)(J->FenceId - T->First) < 0)) {
    T->First = J->FenceId;
  }
  if ((T->N == 0u) || ((int32_t)(J->FenceId - T->Last) > 0)) {
    T->Last = J->FenceId;
  }
  T->N++;
  InsertTailList(&T->Jobs, &J->Link);
}

// 应答的收尾（不持任何锁）：先上报 DMA_PREEMPTED（载荷的最后完成值由上报器在该节点的上报锁内取），再写一行、
//   释放摘下的作业。被摘下的作业不报完成：系统把它们当作已被抢占，以新的栅栏号重新提交。CntEng 是记应答计数的
//   引擎（单引擎节点是本引擎，两引擎节点是主引擎）
static VOID
vidPreemptAnswerDone (PGPU_DEVICE Dev, UINT Node, uint32_t CntEng, VID_PREEMPT_TAKE *T)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[CntEng];
  UINT             Last = 0u;
  LONG             Nth;

  (VOID)RkgReportPreempted(Dev, Node, T->AskFence, &Last);
  Nth = InterlockedIncrement(&E->VidPreemptDone);
  InterlockedAdd(&E->VidPreemptDropped, (LONG)T->N);
  if (Nth <= RKG_VID_PREEMPT_LOG_FIRST) {
    GpuLog('D', "vdec: preempt fence %u on node %u answered: DMA_PREEMPTED, last completed %u; %u job(s) not yet "
           "started dropped without a completion (first fence %u, last fence %u), the system resubmits them with new "
           "fences (answer %ld, %ld job(s) dropped so far; later answers are only counted)", T->AskFence, Node, Last,
           T->N, T->First, T->Last, Nth, (LONG)InterlockedCompareExchange(&E->VidPreemptDropped, 0, 0));
  }
  while (!IsListEmpty(&T->Jobs)) {
    RKG_VID_JOB *J = CONTAINING_RECORD(T->Jobs.Flink, RKG_VID_JOB, Link);

    RemoveEntryList(&J->Link);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
  }
}

// 单引擎节点：按 RkgVidPreemptPlan 判一次（调用者持 E->VidJobLock）。判为应答时在同一段锁里清请求、把队列里的作业
//   全部摘进 T（此刻没有在执行的作业，队列里的都还没有开始）。返回 RKG_VID_PRE_*
static uint32_t
vidJobPreemptTakeLocked (RKG_VID_JOB_ENG *E, VID_PREEMPT_TAKE *T)
{
  RKG_VID_PRE_PLAN P;
  uint32_t         Busy;
  uint32_t         Depth;

  Busy = ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) ||
          (InterlockedCompareExchange(&E->VidReportHold, 0, 0) != 0)) ? 1u : 0u;
  Depth = (uint32_t)InterlockedCompareExchange(&E->VidQueueDepth, 0, 0);
  (VOID)RkgVidPreemptPlan((InterlockedCompareExchange(&E->VidPreemptAsk, 0, 0) != 0) ? 1u : 0u, Busy,
                          (InterlockedCompareExchange(&E->VidJobBlocked, 0, 0) != 0) ? 1u : 0u,
                          ((Busy != 0u) && (Depth != 0u)) ? (Depth - 1u) : Depth, &P);
  if (P.Answer != 0u) {
    T->AskFence = (UINT)InterlockedExchange(&E->VidPreemptFence, 0);
    InterlockedExchange(&E->VidPreemptAsk, 0);
    while (!IsListEmpty(&E->VidJobs)) {
      RKG_VID_JOB *J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);

      RemoveEntryList(&J->Link);
      InterlockedDecrement(&E->VidQueueDepth);
      vidPreemptTakeAdd(T, J);
    }
  }
  return P.Act;
}

// 两引擎节点：把一个引擎队列里的作业全部摘进 T，并移出节点的上报表（调用者持两个引擎的 VidJobLock 与 M->Lock）
static VOID
vidMcPreemptTakeEngLocked (PGPU_DEVICE Dev, RKG_VID_MC_NODE *M, uint32_t EngIx, VID_PREEMPT_TAKE *T)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];

  while (!IsListEmpty(&E->VidJobs)) {
    RKG_VID_JOB *J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);

    RemoveEntryList(&J->Link);
    InterlockedDecrement(&E->VidQueueDepth);
    if (J->McReg != 0u) {
      RemoveEntryList(&J->OrderLink);
      M->Count--;
      RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
      J->McReg = 0u;
    }
    vidPreemptTakeAdd(T, J);
  }
}

// 两引擎节点：上报表里已有结果、还没有上报的暂存项也摘进 T（调用者持 M->Lock）。两个引擎都空闲、也没有出队待报的
//   作业时，暂存项一定排在一个没有结果的项之后，而那一项只能是还没有开始的作业：它被摘下、不报完成，暂存项的完成
//   就不再连续，按提交次序报不出去，只能与它一起撤回。系统重新提交时它再执行一次（同一帧的解码结果相同）
static VOID
vidMcPreemptTakeHeldLocked (RKG_VID_MC_NODE *M, VID_PREEMPT_TAKE *T)
{
  LIST_ENTRY *L = M->Order.Flink;

  while (L != &M->Order) {
    RKG_VID_JOB *J = CONTAINING_RECORD(L, RKG_VID_JOB, OrderLink);

    L = L->Flink;
    if (J->McState == RKG_VID_MC_ST_NONE) {
      continue;
    }
    RemoveEntryList(&J->OrderLink);
    M->Count--;
    RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
    J->McReg = 0u;
    vidPreemptTakeAdd(T, J);
  }
}

// 两引擎节点按 RkgVidPreemptPlan 判一次，能应答就应答（调用者不持任何锁）。两个引擎的 VidJobLock（引擎号小的先）与
//   节点的上报表锁都持有时判定：Busy 是任一引擎有作业在执行或有出队待报的作业，WaitReset 是任一引擎在等复位，
//   NotStarted 是两个队列的作业数加暂存项数。只有一个引擎空闲时不应答：系统会认为节点已停，而另一引擎还在写内存。
//   判为应答时在同一段临界区里清请求、记下撤回的栅栏号区间（vidMcPreemptNoteLocked：此后到达上报段的被撤回项不报
//   完成）、摘下两个队列与暂存项；上报与释放在放锁之后。返回 TRUE = 本次应答了
static BOOLEAN
vidMcPreemptTry (PGPU_DEVICE Dev, UINT Node, uint32_t MasterEng, uint32_t SecondEng)
{
  RKG_VID_MC_NODE *M = &Dev->Vid.McNode[Node];
  uint32_t         Lo = (MasterEng < SecondEng) ? MasterEng : SecondEng;
  uint32_t         Hi = (MasterEng < SecondEng) ? SecondEng : MasterEng;
  RKG_VID_JOB_ENG *A = &Dev->Vid.Eng[Lo];
  RKG_VID_JOB_ENG *B = &Dev->Vid.Eng[Hi];
  VID_PREEMPT_TAKE T;
  RKG_VID_PRE_PLAN P;
  KIRQL            Irql0;
  KIRQL            Irql1;
  KIRQL            Irql2;
  uint32_t         Busy;
  uint32_t         Wait;

  if (M->Ready == 0) {
    return FALSE;                                  // 防御：锁还没初始化（RkgVidJobInit 先于一切提交与抢占）
  }
  vidPreemptTakeInit(&T);
  KeAcquireSpinLock(&A->VidJobLock, &Irql0);
  KeAcquireSpinLock(&B->VidJobLock, &Irql1);
  KeAcquireSpinLock(&M->Lock, &Irql2);
  Busy = ((InterlockedCompareExchange(&A->VidJobBusy, 0, 0) != 0) ||
          (InterlockedCompareExchange(&B->VidJobBusy, 0, 0) != 0) ||
          (InterlockedCompareExchange(&A->VidReportHold, 0, 0) != 0) ||
          (InterlockedCompareExchange(&B->VidReportHold, 0, 0) != 0)) ? 1u : 0u;
  Wait = ((InterlockedCompareExchange(&A->VidJobBlocked, 0, 0) != 0) ||
          (InterlockedCompareExchange(&B->VidJobBlocked, 0, 0) != 0)) ? 1u : 0u;
  (VOID)RkgVidPreemptPlan((M->Ask != 0) ? 1u : 0u, Busy, Wait,
                          (uint32_t)InterlockedCompareExchange(&A->VidQueueDepth, 0, 0) +
                          (uint32_t)InterlockedCompareExchange(&B->VidQueueDepth, 0, 0) + vidMcHeldNow(M), &P);
  if (P.Answer != 0u) {
    T.AskFence = (UINT)M->AskFence;
    M->Ask = 0;
    M->AskFence = 0;
    vidMcPreemptNoteLocked(M, (uint32_t)T.AskFence);
    vidMcPreemptTakeEngLocked(Dev, M, Lo, &T);
    vidMcPreemptTakeEngLocked(Dev, M, Hi, &T);
    vidMcPreemptTakeHeldLocked(M, &T);
  }
  KeReleaseSpinLock(&M->Lock, Irql2);
  KeReleaseSpinLock(&B->VidJobLock, Irql1);
  KeReleaseSpinLock(&A->VidJobLock, Irql0);
  if (P.Answer == 0u) {
    return FALSE;
  }
  vidPreemptAnswerDone(Dev, Node, MasterEng, &T);
  return TRUE;
}

// 有等着的抢占请求时按 RkgVidPreemptPlan 判一次、能应答就应答（调用者不持任何锁）。作业上报完成之后（vidJobFinish）、
//   清队列之后、推队列时（vidJobPump）与收到请求时（RkgVidPreempt）都调用它：应答只在"没有作业在执行、也没有出队
//   待报的作业"时发生，因此应答之前出队的作业都已报出完成；应答时还没有开始的作业从队列摘下、释放、不报完成。
//   单引擎节点的请求记在本引擎上，两引擎节点的请求记在节点上（vidMcPreemptTry）。返回 TRUE = 本次应答了
static BOOLEAN
vidJobAnswerPreempt (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  UINT             Node = vidJobNodeOf(Dev, EngIx);
  uint32_t         MasterEng;
  uint32_t         SecondEng;
  VID_PREEMPT_TAKE T;
  KIRQL            Irql;
  uint32_t         Act;

  if (vidMcEnginesOf(Dev, Node, EngIx, &MasterEng, &SecondEng) != FALSE) {
    return vidMcPreemptTry(Dev, Node, MasterEng, SecondEng);
  }
  if (InterlockedCompareExchange(&E->VidPreemptAsk, 0, 0) == 0) {
    return FALSE;                                  // 没有等着的请求（快速路径；有请求时在锁内再判一次）
  }
  vidPreemptTakeInit(&T);
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  Act = vidJobPreemptTakeLocked(E, &T);
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  if (Act != RKG_VID_PRE_ANSWER) {
    return FALSE;
  }
  vidPreemptAnswerDone(Dev, Node, EngIx, &T);
  return TRUE;
}

// 两引擎节点的完成上报（vidJobFinish 的上报段；单引擎节点走 vidJobFinish 的原有路径）。调用者已独占 J（引擎队列
//   里已摘出）且不持任何锁。上报表锁内：标结果、从表头起把连续的、已有结果的作业依次上报并移出（后完成的作业
//   在它之前的作业上报时跟着报出；遇到没有结果的即停——它可能正在另一引擎上执行，也可能是等复位的故障作业）。
//   上报的系统回调在锁内，日志与作业的释放在锁外。按节点的抢占请求由调用者 vidJobFinish 在本函数
//   返回、出队待报计数减一之后应答（vidJobAnswerPreempt）。
//   页错误上报的推迟：故障作业不在这里报——它按现行做法等复位，复位清队列按失败上报它的完成；肇事栅栏号高于该
//   节点最后上报值时 vidPfReport 自己推迟（先报故障栅栏号会使系统认为更小的栅栏号也已结束）。本函数每按序报出
//   一项完成就查一次两个引擎的推迟现场，可报的记下来在放锁之后补报（先完成、后页错误的次序由此保持）
//   抢占应答撤回的提交不在这里报：应答（DMA_PREEMPTED）之后系统已把栅栏号在撤回区间里、还没有报出完成的提交
//   撤回，重提交会带着新的、更大的栅栏号再来；再报被撤回的栅栏号，系统一侧没有它的待处理记录，判 0x119
//   （子类型 1）。判定是 RkgVidMcPreemptFence（与应答写区间在同一把锁里，两边有全序）；被撤回的项摘出后不报
//   完成、放锁之后释放
static VOID
vidJobFinishMc (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J, uint32_t Verdict)
{
  RKG_VID_MC_NODE   *M;
  uint32_t  MasterEng;
  uint32_t  SecondEng;
  uint32_t  Node = vidJobNodeOf(Dev, EngIx);
  LIST_ENTRY   Done;
  LIST_ENTRY   Withdrawn;
  RKG_VID_JOB *H;
  KIRQL        Irql;
  uint32_t     PfEng[2];
  UINT         PfFence[2];
  uint32_t     PfN = 0u;
  uint32_t     I;
  uint32_t     WLast = 0u;

  if (vidMcEnginesOf(Dev, Node, EngIx, &MasterEng, &SecondEng) == FALSE) {
    /* 不该到这里：登记时本节点是两引擎，节点表在一次启动设备之内不变。防御按单引擎收尾，但要先把本作业从上报表
       摘出，不留悬挂项 */
    M = &Dev->Vid.McNode[Node];
    if (M->Ready != 0) {
      KeAcquireSpinLock(&M->Lock, &Irql);
      if (J->McReg != 0u) {
        RemoveEntryList(&J->OrderLink);
        M->Count--;
        RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
        J->McReg = 0u;
      }
      KeReleaseSpinLock(&M->Lock, Irql);
    }
    (VOID)RkgReportCompleted(Dev, Node, J->FenceId);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
    return;
  }
  M = &Dev->Vid.McNode[Node];
  InitializeListHead(&Done);
  InitializeListHead(&Withdrawn);
  KeAcquireSpinLock(&M->Lock, &Irql);
  if (RkgVidMcPreemptFence(J->FenceId, (uint32_t)M->PreemptFirst, (uint32_t)M->PreemptLast) != 0u) {
    /* 本作业已被应答的抢占撤回：不报完成，摘出后释放（放锁之后） */
    RemoveEntryList(&J->OrderLink);
    M->Count--;
    RkgVidMcCtxRelease(&M->Ctx, J->Ctx);
    J->McReg = 0u;
    I = (uint32_t)M->PreemptFirst;                  // 放锁之后写日志用（此刻还在锁内，拷出区间）
    WLast = (uint32_t)M->PreemptLast;
    H = NULL;
    KeReleaseSpinLock(&M->Lock, Irql);
    vidMcPreemptDropLog(Node, J->FenceId, I, WLast);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
    return;
  }
  J->McState = vidMcStateOfVerdict(Verdict);       // 结果栏一经标定不回"没有结果"
  if (M->Order.Flink != &J->OrderLink) {
    RkgVidMcCntFinish(&M->Cnt, 0u);                // 不是表头：结果暂存，计一次
  }
  while (!IsListEmpty(&M->Order)) {
    H = CONTAINING_RECORD(M->Order.Flink, RKG_VID_JOB, OrderLink);
    if (H->McState == RKG_VID_MC_ST_NONE) {
      break;                                       // 表头还没有结果：即停，后面的作业暂存
    }
    if (RkgVidMcPreemptFence(H->FenceId, (uint32_t)M->PreemptFirst, (uint32_t)M->PreemptLast) != 0u) {
      /* 已被应答的抢占撤回：不报完成，摘出收集（放锁之后释放） */
      RemoveEntryList(&H->OrderLink);
      M->Count--;
      RkgVidMcCtxRelease(&M->Ctx, H->Ctx);
      H->McReg = 0u;
      InsertTailList(&Withdrawn, &H->OrderLink);
      continue;
    }
    RemoveEntryList(&H->OrderLink);
    M->Count--;
    RkgVidMcCtxRelease(&M->Ctx, H->Ctx);           // 上下文的在途数在移出时减一
    InsertTailList(&Done, &H->OrderLink);          // 收集：作业的释放在锁外
    (VOID)RkgReportCompleted(Dev, Node, H->FenceId);   // 系统回调，锁内允许
    vidMcPfScan(Dev, MasterEng, SecondEng, PfEng, PfFence, &PfN);
  }
  RkgVidMcCntReported(&M->Cnt, vidMcHeldNow(M));   // 一轮上报之后统计暂存最大值
  I = (uint32_t)M->PreemptFirst;                  // 撤回项的日志在放锁之后写（此刻还在锁内，拷出区间）
  WLast = (uint32_t)M->PreemptLast;
  H = NULL;
  KeReleaseSpinLock(&M->Lock, Irql);
  while (!IsListEmpty(&Done)) {                    // 已上报的作业此刻释放（上报表锁内不释放）
    H = CONTAINING_RECORD(Done.Flink, RKG_VID_JOB, OrderLink);
    RemoveEntryList(&H->OrderLink);
    ExFreePoolWithTag(H, RKG_POOL_TAG);
  }
  while (!IsListEmpty(&Withdrawn)) {               // 被撤回的作业不报完成，释放并写一行
    H = CONTAINING_RECORD(Withdrawn.Flink, RKG_VID_JOB, OrderLink);
    RemoveEntryList(&H->OrderLink);
    vidMcPreemptDropLog(Node, H->FenceId, I, WLast);
    ExFreePoolWithTag(H, RKG_POOL_TAG);
  }
  for (I = 0u; I < PfN; I++) {
    vidPfReport(Dev, PfEng[I]);                    // 推迟的页错误：先完成、后页错误（重复上报由 VidPfPending 挡住）
  }
}

// 上报一个作业的完成并释放它。Verdict 只进日志与结果环。
//   完成行按 RKG_VID_JOB_LOG_FIRST 限次；失败与拒绝的行走别的分支，那里不受限。本引擎上一个完成的作业不是正常完成
//   时，紧接着的这一个完成行也不受限（RkgVidJobDoneLogs）：它是故障之后下一个作业有没有照常执行的读数。
//   Err 是 DPC 判定之后读到的解码核出错状态字（引擎描述的 DecErrSnap），非 NULL 时接在完成行末尾：七个原值与拆出的字段
//   （整帧出错、码流解析出错、解析出错状态、colmv 出错参考、出错宏块的列与行、解过的片数、出错宏块数）。
//   超时、拒绝、清队列等不经 DPC 判定的路径给 NULL
//   超时计时器按引擎各一份：完成只撤销本引擎的那一个，另一个引擎正在跑的作业照样按它自己的软件预算收尾。完成上报按
//   引擎的节点序，单调性各节点各自一份（ddi.c 的每节点上报器 RkgReportCompleted）。
//   描述有 ResultPut 时（编码核 0 与编码核 1、VEPU121 四核与 IEP2）先写该上下文的结果环再上报：Read 为真时读状态段（DPC、
//   或复位之前的同步路径），为假时不读（不执行的作业、启动失败）；IsrStatus 是 DPC 取走的 ISR 读数，没有时传 NULL
//   上报段按作业是否登记过节点上报表分流（两引擎节点 vidJobFinishMc：标结果、按序上报与暂存；单引擎节点直接上报）。
//   调用者必须在摘下 J 的那一段 VidJobLock 内把本引擎的 VidReportHold 加一：本函数上报之后减一，再判抢占应答
static VOID
vidJobFinish (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J, uint32_t Verdict, const RKG_VID_DEC_ERR *Err,
              uint32_t Read, const uint32_t *IsrStatus)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  ULONG64      Now = GpuNowUs();
  ULONG64      Us = ((J->T0 != 0ull) && (Now > J->T0)) ? (Now - J->T0) : 0ull;
  LONG         Nth = InterlockedIncrement(&E->VidJobDone);
  uint32_t     Master = EngIx;
  LONG         Prev;
  CHAR         Dec[256];

  /* 上一个完成的判定按节点记（两引擎节点记在主引擎上）：失败作业的下一个作业可以分派到同一节点的另一个引擎 */
  (VOID)vidMcEnginesOf(Dev, vidJobNodeOf(Dev, EngIx), EngIx, &Master, NULL);
  Prev = InterlockedExchange(&Dev->Vid.Eng[Master].VidPrevVerdict, (LONG)Verdict);
  vidRstDisarm(Dev, EngIx);                        /* 作业结束：本引擎这一次的超时不再有意义（每个引擎一份计时器） */
  if (D->ResultPut != NULL) {
    /* 结果环：先写环、再上报。J 出队之后归本函数独占，Ctx 与用户序号此刻还能取 */
    D->ResultPut(Dev, J, Verdict, Read, IsrStatus);
  }
  if (RkgVidJobDoneLogs((uint32_t)Nth, RKG_VID_JOB_LOG_FIRST, (uint32_t)Prev) != 0u) {
    Dec[0] = '\0';
    if (Err != NULL) {
      (VOID)RtlStringCbPrintfA(Dec, sizeof(Dec), "; decoder 0x384-0x39C = %08x %08x %08x %08x %08x %08x %08x "
                               "(frame error %u, stream error %u, stream status 0x%07x, colmv ref %u, error mb x %u "
                               "y %u, slices %u, error mbs %u)", Err->Raw[0], Err->Raw[1], Err->Raw[2], Err->Raw[3],
                               Err->Raw[4], Err->Raw[5], Err->Raw[6], Err->FrameError, Err->StrmdDetect,
                               Err->StrmdStatus, Err->ColmvRefIdx, Err->ErrMbX, Err->ErrMbY, Err->SliceCount,
                               Err->ErrMbCount);
    }
    GpuLog('I', "vdec: job %u done (%s): pid %p, %u entry(ies), %llu us%s%s", J->FenceId, RkgVidJobVerdictName(Verdict),
           (PVOID)(ULONG_PTR)J->Pid, J->Count, Us, ((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) ? ", not executed" : "",
           Dec);
  }
  if (J->McReg != 0u) {
    vidJobFinishMc(Dev, EngIx, J, Verdict);        /* 两引擎节点：登记过，上报走节点的上报表 */
  } else {
    (VOID)RkgReportCompleted(Dev, vidJobNodeOf(Dev, EngIx), J->FenceId);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
  }
  /* 出队待报计数减一（每个调用者在摘下作业的那一段 VidJobLock 内加过一）：此后才判抢占应答，应答之前出队的作业
     因此都已报出完成 */
  InterlockedDecrement(&E->VidReportHold);
  (VOID)vidJobAnswerPreempt(Dev, EngIx);
}

// 失败作业的写表补写（docs\video\engine\jobs\reference.md）：作业开始不逐笔写日志，失败之后从作业里的写表副本
//   按启动时的次序把第二段的全部笔补写一次，供判读失败帧时核对写进单元的每一个寄存器。一行 I 写原因与规模，其后每行
//   8 笔（行文由 video_calc.h 的 RkgVidJobDumpLine 生成）。Why 是原因：判定名（fail、timeout、page fault）或启动失败的
//   说明。调用者必须独占 J（已经出队，或在清队列摘下的链表里）：J 随后由调用者上报并释放。≤ DISPATCH（DPC 里也调用），
//   不落盘，只叫醒落盘线程。前若干个作业补写（限次是作业描述的 DumpFirst，判定是 RkgVidJobDumpFull），之后只计数；不执行的
//   作业没有写过寄存器，不补写。
//   本函数的行不含 " done ("、" failed ("、" start: pid " 与 " timed out"：探针按这几段找完成行、失败行与开始行
static VOID
vidJobDump (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, PCSTR Why)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC *Job = vidEngJobOf(Dev, D);
  CHAR         Buf[RKG_VID_JOB_DUMP_LINE_MAX];
  uint32_t     Lines;
  uint32_t     L;
  uint32_t     Steps;
  LONG         Nth;

  if ((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) {
    return;
  }
  Nth = InterlockedIncrement(&E->VidJobDumped);
  if (RkgVidJobDumpFull(Job, (uint32_t)Nth) == 0u) {
    return;
  }
  Lines = RkgVidJobDumpLines(Job, J->Count);
  Steps = RkgVidJobSteps(Job, J->Count);
  if (D->ShadFmt == RKG_VID_HELD_FMT_VSI) {
    /* VSI（AV1）：ShadPa 是 VSI 的 PTA 页物理地址，没有 DTE_ADDR，也没有第 2 版的目录项可解 */
    GpuLog('I', "vdec: job %u write table replay (%s): pid %p, %u entry(ies), %u step(s) in %u line(s), pta 0x%08x; "
           "the steps below are in the order they are written (n=%ld)", J->FenceId, Why,
           (PVOID)(ULONG_PTR)J->Pid, J->Count, Steps, Lines, (uint32_t)J->ShadPa, Nth);
  } else {
    /* 第 2 版（vdec0、编码核 0）：dir 是每进程那一份影子目录，dte 是写进两组 DTE_ADDR 的值 */
    GpuLog('I', "vdec: job %u write table replay (%s): pid %p, %u entry(ies), %u step(s) in %u line(s), dir %llx "
           "(dte 0x%08x); the steps below are in the order they are written (n=%ld)", J->FenceId, Why,
           (PVOID)(ULONG_PTR)J->Pid, J->Count, Steps, Lines, J->ShadPa,
           RkgVidMmuEnt(J->ShadPa, RKG_VID_MMU_ENT_VALID), Nth);
  }
  for (L = 0u; L < Lines; L++) {
    uint32_t N = RkgVidJobDumpLine(Job, L, J->Priv->Entry, J->Count, Buf, (uint32_t)sizeof(Buf));

    if (N == 0u) {
      break;
    }
    GpuLog('D', "vdec: job %u %s", J->FenceId, Buf);
  }
  /* 行缓冲地址被换过的作业：补写的笔仍是用户态的原值，这里另写一行给出替换的笔数与窗口，便于还原实际写进寄存器的值 */
  if (((J->Flags & RKG_VID_JOB_F_RCB) != 0u) && (D->Rcb != NULL)) {
    GpuLog('I', "vdec: job %u: %u of its %u step(s) were written with %s SRAM row buffer addresses (window iova %llx, "
           "pa %llx, %llu bytes; %ld step(s) replaced on this engine since the start device)", J->FenceId,
           J->RcbSteps, Steps, D->Rcb->Name, D->Rcb->Iova, D->Rcb->Pa, D->Rcb->Size,
           (LONG)InterlockedCompareExchange(&E->RcbReplaced, 0, 0));
  }
  (VOID)GpuLogPersistAsync();
}

// reg032 的归属：只有 VDPU381 的两个解码核（vdec0 与 vdec1，单元 1、2）把公共段的最后一格当硬件超时阈值。其余单元
//   在同一偏移处不是这个意思（AV1 的超时在 swreg318/319 的周期字段、编码核在 0x028 一侧），因此钳制与补写都不进它们
static BOOLEAN
vidJobTmoEng (const RKG_VID_ENG_DESC *D)
{
  return ((D != NULL) && (D->Unit == RKG_VID_SUB_UNIT_VDPU381)) ? TRUE : FALSE;
}

// 本作业实际要写进 reg032 的值。调用方给的取值低于驱动的每作业预算时改用下限：写表里写了
//   RKG_VID_JOB_REG_TIMEOUT 时按它的值钳（RkgVidJobTmoClamp，高于下限照用），没写时用下限补写一格——不补写的话这一格
//   会留着上一个作业的值，那可能正是被钳掉的小阈值（单元不复位、写表也不逐格覆盖）。判定与措辞是 video_calc.h 的
//   RkgVidJobTmoClamp / RkgVidJobTmoText，这里只负责取调用方的值与补写与否。
//   返回 1 = 写表里没有这一格（调用者要在屏障之前补一笔），0 = 有（逐笔写时把那一笔的值换成 *Use）
static uint32_t
vidJobTmoClampStart (const RKG_VID_ENG_DESC *D, const RKG_VID_JOB *J, uint32_t *Caller, uint32_t *Use)
{
  uint32_t Have = 0u;

  *Caller = RKG_VID_JOB_TMO_NO_THRESHOLD;
  *Use = *Caller;
  if (vidJobTmoEng(D) == FALSE) {
    return 0u;                                     /* 不是解码核：不判、不补写 */
  }
  if ((J->Priv != NULL) && (J->Count != 0u)) {
    Have = RkgVidWtabValue(J->Priv->Entry, (uint32_t)J->Count, RKG_VID_JOB_REG_TIMEOUT, Caller);
  }
  (VOID)RkgVidJobTmoClamp(*Caller, Have, Use);
  return (Have == 0u) ? 1u : 0u;
}

// 启动队首。前提由 RkgVidJobStartCheck 判过：本引擎在运行、没有标为失效、没有等复位的原因、有作业、进程有影子目录。
//   先切换本引擎的页目录（引擎描述的 SwitchDir：vdec0 与编码核 0 是 RkgVidMmuSwitchRunBank 的两份组基址，AV1 是
//   vidEngAv1Switch）。失败时一笔单元寄存器都不写、不布置定时器，返回 FALSE，由调用者按失败完成：读回不一致时单元仍
//   指着别的目录，写启动位就是让它按别人的映射访存。原因行前 RKG_VID_SW_LOG_FIRST 次写整行。
//   窗口缺失时（描述的 Window 返回 NULL）不走切换、一笔寄存器都不写：描述有 NoWindow 时由它写原因行并把出参 Why 置非 0，
//   调用者因此不再补写"page directory switch, no step was written"——那不是切换页目录的失败；其余情形 Why 保持 0，由
//   调用者补写写表。原因行的限次与切换失败共用 VidSwFail（两者都是"启动位没有写出去"）。
//   切换成功之后按本引擎的作业描述逐笔写（RkgVidJobStep：vdec0 是固定的 8 笔、用户条目、屏障、启动位；AV1 是
//   swreg1 ← 0、69 笔地址高半 ← 0、用户条目、屏障、启动位；编码核 0 是固定的 8 笔含一笔 5 µs 延时、用户条目、屏障、
//   启动位），返回 TRUE。
//   日志：前 RKG_VID_JOB_LOG_FIRST 次启动写"作业开始"与"切换页目录完成"两行，之后不写；行文按引擎取自描述的 Log。
//   不逐笔写、不同步落盘（只叫醒落盘线程）。这段代码在锁外运行，但持着"正在启动"的计数（VidJobStartRef），清队列要等
//   它归 0 才能释放作业：逐笔写行并同步落盘时每笔约 3 ms，一次 174 笔的启动要 550 ms，整个这段时间里清队列都得等。
//   逐笔的写入只在作业失败时从写表补写一次（vidJobDump）。不写日志时一次启动在数十微秒内写完，最坏是切换页目录的
//   轮询超时（vdec0 与编码核 0 两组合计 180 ms，AV1 一次读回 10 ms）。
//   启动时刻 T0 取在启动位那一笔之前：完成行的微秒数与软件预算都从启动位起算，不含切换页目录的时间。T0 必须在写
//   启动位之前写进作业：启动位写出去之后作业可能在别的处理器上完成并被释放，之后不再读写 J，布置计时器用局部的 T0
static BOOLEAN
vidJobStart (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J, uint32_t *Why)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC *Job = vidEngJobOf(Dev, D);
  RKG_VID_JOB_STEP       St;
  RKG_VID_MMU_SW_RUN     Sw;
  volatile UCHAR        *Win;
  uint32_t               Dte = 0u;
  uint32_t               N;
  uint32_t               I;
  uint32_t               Rep = 0u;
  uint32_t               TmoCaller = RKG_VID_JOB_TMO_NO_THRESHOLD;   /* 调用方写表里 reg032 的原值 */
  uint32_t               TmoUse = RKG_VID_JOB_TMO_NO_THRESHOLD;      /* 实际写进窗口的值（下限钳过） */
  ULONG64                T0 = 0ull;
  LONG                   Nth = InterlockedIncrement(&E->VidJobStart);
  BOOLEAN                Detail = (Nth <= (LONG)RKG_VID_JOB_LOG_FIRST);
  BOOLEAN                Rcb = (((J->Flags & RKG_VID_JOB_F_RCB) != 0u) && (D->Rcb != NULL)) ? TRUE : FALSE;
  BOOLEAN                TmoClamp = vidJobTmoEng(D);                 /* TRUE = 本引擎有 reg032 这一格的钳制 */
  BOOLEAN                TmoSynth = FALSE;                           /* TRUE = 写表里没有 reg032，屏障之前补一笔 */

  Win = D->Window(Dev);
  if (Win == NULL) {
    if (D->NoWindow != NULL) {
      *Why = D->NoWindow(Dev, J, InterlockedIncrement(&E->VidSwFail));
    }
    return FALSE;
  }
  N = RkgVidJobSteps(Job, J->Count);
  /* reg032 的下限钳制：调用方给的阈值短于驱动的每作业预算时改用下限，写表里没有这一格时补写下限。
     逐笔写的那一笔与屏障之前的补笔都写 TmoUse；行里的两个数各自独立（调用方给的值 / 实际用的值） */
  if (TmoClamp != FALSE) {
    TmoSynth = (vidJobTmoClampStart(D, J, &TmoCaller, &TmoUse) != 0u) ? TRUE : FALSE;
  }
  if (Detail) {
    D->Log->Start(Dev, J, N);
    if (TmoClamp != FALSE) {
      CHAR Txt[RKG_VID_JOB_TMO_TXT_MAX];

      (VOID)RkgVidJobTmoText(TmoCaller, (TmoSynth != FALSE) ? 0u : 1u, TmoUse, Txt, (uint32_t)sizeof(Txt));
      GpuLog('I', "vdec: engine %lu (node %u): job %u reg032 (the core's own hardware timeout threshold) %s",
             (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), J->FenceId, Txt);
    }
    (VOID)GpuLogPersistAsync();                    /* 叫醒落盘线程，不等文件：同步落盘一次约 3 ms */
  }
  RtlZeroMemory(&Sw, sizeof(Sw));
  if (D->SwitchDir(Dev, J->ShadPa, &Dte, &Sw) == 0u) {
    LONG Fails = InterlockedIncrement(&E->VidSwFail);

    if (Fails <= RKG_VID_SW_LOG_FIRST) {
      D->Log->SwFail(Dev, J, Dte, &Sw, Fails);
      (VOID)GpuLogPersistAsync();
    }
    return FALSE;
  }
  if (Detail) {
    D->Log->Switched(Dev, J, Dte, &Sw);
  }
  for (I = 0u; I < N; I++) {
    if (RkgVidJobStep(Job, I, J->Priv->Entry, J->Count, &St) == 0u) {
      break;
    }
    if (St.Kind == RKG_VID_JOB_ST_BARRIER) {
      /* 写表里没有 reg032（单元 1、2 的公共段最后一格）时在这里补一笔：不补的话这一格留着上一个作业的值，那可能正是
         被钳掉的小阈值。补在屏障之前，与调用方自己那一笔同处启动位之前 */
      if (TmoSynth != FALSE) {
        vidJobWr(Dev, Win, Job->UserBase + RKG_VID_JOB_REG_TIMEOUT, TmoUse);
      }
      KeMemoryBarrier();
      continue;
    }
    if (St.Kind == RKG_VID_JOB_ST_DELAY) {
      KeStallExecutionProcessor(St.Val);           /* 编码核 0：两笔 0x014 之间的 5 µs */
      continue;
    }
    if (St.Kind == RKG_VID_JOB_ST_SKIP) {
      continue;                                    /* 启动寄存器的用户条目：值已并进最后的启动笔，这里写会提前启动 */
    }
    /* SRAM 行缓冲：只改这一笔的写值（本核窗口 IOVA + 固定表里这一类的块内偏移），笔数、笔序与偏移都不变。
       放不下的类、INTER_ROW、不带地址标志的条目与没有条目的寄存器都不替换 */
    if ((Rcb != FALSE) && (RkgVidRcbStep(Job, D->Rcb, I, J->Priv->Entry, J->Count, &St) != 0u)) {
      Rep++;
    }
    /* 调用方写的 reg032 这一笔换成钳过的值（RkgVidJobTmoStepVal）：与补写那一笔同一格，值取 TmoUse */
    St.Val = RkgVidJobTmoStepVal(&St, Job->UserBase, ((TmoClamp != FALSE) && (TmoSynth == FALSE)) ? 1u : 0u, TmoUse);
    if (I + 1u == N) {
      /* 最后一笔是启动位（步骤生成函数保证）：启动时刻取在它之前，并在写出去之前记进作业 */
      T0 = GpuNowUs();
      J->T0 = T0;
    }
    vidJobWr(Dev, Win, St.Off, St.Val);
  }
  if (T0 == 0ull) {
    /* 启动位没有写出去（逐笔生成提前结束）：作业不会完成，J 仍可访问。仍记一个启动时刻，软件预算到点之后由超时复位
       收尾 */
    T0 = GpuNowUs();
    J->T0 = T0;
  }
  /* 替换的笔数记进作业（补写行与读回行用它）并累加进本引擎的计数。一笔都没有替换时不写行：写表里没有行缓冲条目是
     合法的，AV1 与编码核的作业带标志但本单元没有 SRAM */
  J->RcbSteps = Rep;
  if (Rep != 0u) {
    InterlockedAdd(&E->RcbReplaced, (LONG)Rep);
  }
  /* 从启动位起算软件预算（RKG_VID_JOB_TIMEOUT_US，1.2 s，严格早于 TDR 的 2 s）。只看这个作业的启动时刻，不看 0x380
     的待处理位。每个引擎一份计时器：布置的是本引擎的那一个 */
  vidRstArm(Dev, EngIx, T0);
  return TRUE;
}

// 推队列之前看有没有等着应答的抢占请求（调用者持本引擎的 VidJobLock）：单引擎节点看本引擎的 VidPreemptAsk，两引擎
//   节点在本锁之内取节点的上报表锁看 Ask（锁的次序：引擎锁 → 上报表锁；请求在两个引擎锁都持有时写入，因此与本锁内
//   的启动互斥）。返回 TRUE = 有请求：按 RkgVidPreemptPlan 不得启动（第 1 条之外的三条都不启动）
static BOOLEAN
vidJobPreemptGateLocked (PGPU_DEVICE Dev, uint32_t EngIx)
{
  UINT             Node = vidJobNodeOf(Dev, EngIx);
  RKG_VID_MC_NODE *M;
  KIRQL            Irql;
  BOOLEAN          Ask;

  if (vidMcEnginesOf(Dev, Node, EngIx, NULL, NULL) == FALSE) {
    return (InterlockedCompareExchange(&Dev->Vid.Eng[EngIx].VidPreemptAsk, 0, 0) != 0) ? TRUE : FALSE;
  }
  M = &Dev->Vid.McNode[Node];
  if (M->Ready == 0) {
    return FALSE;
  }
  KeAcquireSpinLock(&M->Lock, &Irql);
  Ask = (M->Ask != 0) ? TRUE : FALSE;
  KeReleaseSpinLock(&M->Lock, Irql);
  return Ask;
}

// 队列往前推：先按序完成不执行的作业（空提交、拒绝），再启动第一个要执行的作业。取队首持本引擎的 VidJobLock，写
//   寄存器在锁外；一个作业启动之后本函数返回，完成时由 DPC 再推一次。本引擎"复位待处理"为真时不启动、不写拒绝行，
//   清它的每一处之后都推一次队列（复位体第 6 步、RestartFromTimeout、第二引擎提交之前的准备、运行时电源的上电）。
//   有等着应答的抢占请求时不启动、也不完成不执行
//   的作业，改为判一次应答（vidJobAnswerPreempt）：应答时队列里的作业都还没有开始，系统已把它们撤回、会以新的
//   栅栏号重新提交，再启动或再上报它们就是报出系统不认的栅栏号（蓝屏 0x119）
static VOID
vidJobPump (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);

  for (;;) {
    RKG_VID_JOB *J;
    KIRQL        Irql;
    uint32_t     Acc;
    uint32_t     Go;
    uint32_t     Why;

    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    if (vidJobPreemptGateLocked(Dev, EngIx) != FALSE) {
      /* 有等着的抢占请求：不启动、不报不执行作业的完成（它们同样是"还没有开始"的提交），交给应答判定——能应答
         就应答并摘下全部未开始的作业，否则等在执行的作业结束或复位完成 */
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      (VOID)vidJobAnswerPreempt(Dev, EngIx);
      return;
    }
    if (IsListEmpty(&E->VidJobs)) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      /* 运行时电源（VID-PLAT-RTPM）：队列空、没有作业在执行——这是一次空闲边沿（作业完成并上报之后、或一次上电与复位
         之后队列本来就是空的）。开关为 2 时按它布置本组件的空闲计时器，为 1、0 时这一句不起作用。判定在工作项那一侧
         重做，这里只按"队列空、没有在执行"给它一个时机 */
      RkgVidRtpmIdleEdge(Dev, (ULONG)vidJobNodeOf(Dev, EngIx));
      return;
    }
    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    if ((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) {
      /* 不执行的作业：出队，放锁之后报完成（上报要经同步例程，不在锁里做） */
      RemoveEntryList(&J->Link);
      InterlockedDecrement(&E->VidQueueDepth);
      InterlockedIncrement(&E->VidReportHold);
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      vidJobFinish(Dev, EngIx, J, ((J->Flags & RKG_VID_JOB_F_REJECT) != 0u) ? RKG_VID_JOB_FAIL : RKG_VID_JOB_DONE,
                   NULL, 0u, NULL);
      continue;
    }
    /* 运行时电源（VID-PLAT-RTPM）：节点在 F1（单元由运行时电源关闭）或 F1 判定之后、F0 完成之前（RtpmHold）时，
       作业留在队列里，不启动也不按失败上报——F1 不让任何作业失败。前者由提交侧排一次上电。
       两个标志都为 0 时每一项都照现有规则判，VideoRtpm 为 0 时与起点逐笔相同 */
    Acc = RkgVidRtpmAccept((Dev->Vid.Unit[D->PwrUnit].Running != FALSE) ? 1u : 0u,
                           (uint32_t)InterlockedCompareExchange(&E->RtpmOff, 0, 0),
                           (uint32_t)InterlockedCompareExchange(&E->RtpmHold, 0, 0));
    if ((Acc == RKG_VID_RTPM_ACC_HOLD) || (Acc == RKG_VID_RTPM_ACC_OPEN)) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      return;
    }
    if (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);   /* 队首已经在执行 */
      return;
    }
    if (InterlockedCompareExchange(&E->VidResetAsk, 0, 0) != 0) {
      /* 本引擎复位待处理或正在进行：不启动。复位期间到达的作业留在队列里（RkgVidSubmitPlan 的 HOLD），复位体第 5 步清
         "复位待处理"之后由第 6 步推队列；复位失败时由复位体按失败补报。此刻启动会把寄存器写进正在复位的单元。
         不走 vidJobGoRefused、不计 VidRefused：复位期间留队等待是正常状态，而 "not started: waiting for the engine
         reset" 一行是复位异常的迹象（vdecprobe 的 empty_no_reset 与 jobs/testing.md 的错误位短复现按它判）。
         不执行的作业在上面已经按序报掉：报完成不写寄存器，复位期间照旧放行 */
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      return;
    }
    /* 五道判定：本引擎在运行、没有标为失效、没有等复位的原因、有作业、进程有影子目录。任一条不满足都不写寄存器。
       窗口有没有映射在 vidJobStart 里判：编码核 0 缺一块时按"窗口未映射"失败，不走到切换页目录 */
    /* "标为失效"单列一档：单元停在哪里不知道，一笔寄存器都不写（复位与整卡复位的失败分支都会把状态置为失效并把
       队列停下来，这里再兜一道），日志与"没有在运行"分开写。三个引擎各有自己单元的电源链状态 */
    Go = RkgVidJobStartCheck((Dev->Vid.Unit[D->PwrUnit].Running != FALSE) ? 1u : 0u,
                             (vidEngBroken(Dev, EngIx) != FALSE) ? 1u : 0u,
                             (uint32_t)InterlockedCompareExchange(&E->VidJobBlocked, 0, 0), 1u, J->ShadPa);
    if (Go != RKG_VID_JOB_GO_OK) {
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      vidJobGoRefused(Dev, EngIx, Go, J, J->ShadPa);
      return;
    }
    InterlockedExchange(&E->VidJobBusy, 1);
    /* 写寄存器在锁外，而这段代码读作业里的写表副本：清队列要等这个计数归 0 才能释放作业，否则是释放后使用。
       归属键与计数在同一段锁里写：进程销毁的清队列按它判断这一次启动是不是被销毁的进程的（别的进程的不等） */
    InterlockedExchange(&E->VidJobStartPid, (LONG)J->Pid);
    InterlockedExchange64(&E->VidJobStartVmSeq, (LONG64)J->VmSeq);
    InterlockedIncrement(&E->VidJobStartRef);
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    Why = 0u;                                      /* 非 0 = vidJobStart 已写窗口缺失的原因行 */
    if (vidJobStart(Dev, EngIx, J, &Why) != FALSE) {
      InterlockedDecrement(&E->VidJobStartRef);
      vidMcCntStart(Dev, EngIx);                   /* 两引擎节点：另一引擎此刻也有作业在执行时计一次 PairStart */
      return;
    }
    /* 启动失败（窗口未映射或切换页目录失败），启动位没有写：作业按失败完成，再推下一个（下一个作业从头再试一次）。出队
       在放开启动计数之前：清队列等计数归 0 之后才摘作业，因此此刻 J 一定还是队首，摘下之后清队列看不到它。不排复位：
       启动位没有写，单元没有执行这个作业，没有要靠复位才能清掉的状态；停顿命令可以重发，下一个作业从头再切换一次。
       排复位反而会让复位体清队列，连带清掉排在后面、本可正常执行的作业 */
    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    if (E->VidJobs.Flink != &J->Link) {
      /* 不应出现：保持原样交给清队列或复位，不释放 */
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      InterlockedDecrement(&E->VidJobStartRef);
      return;
    }
    RemoveEntryList(&J->Link);
    InterlockedDecrement(&E->VidQueueDepth);
    InterlockedIncrement(&E->VidReportHold);
    InterlockedExchange(&E->VidJobBusy, 0);
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    InterlockedDecrement(&E->VidJobStartRef);
    InterlockedIncrement(&E->VidJobFail);
    if (Why == 0u) {
      /* 窗口未映射时 vidJobStart 已写原因行：这里一句"没有写过任何一笔"会把它指成切换页目录的失败，因此不再补写 */
      vidJobDump(Dev, EngIx, J, "page directory switch, no step was written");
    }
    vidJobFinish(Dev, EngIx, J, RKG_VID_JOB_FAIL, NULL, 0u, NULL);
  }
}

// 入队（提交入口用）。锁只护队列指针与计数。在途作业数的最大值在同一段锁里更新：入队都在这把锁里，最大值只在这里
//   写（启动设备时的清零除外），读方（VIDEO_STATE）无锁读一个 LONG
static VOID
vidJobPush (PGPU_DEVICE Dev, uint32_t EngIx, RKG_VID_JOB *J)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  KIRQL        Irql;
  LONG         Depth;
  uint32_t     Max;

  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  InsertTailList(&E->VidJobs, &J->Link);
  Depth = InterlockedIncrement(&E->VidQueueDepth);
  Max = (uint32_t)InterlockedCompareExchange(&E->VidInflightMax, 0, 0);
  if (RkgVidInflightMaxNext(Max, (int32_t)Depth) != Max) {
    InterlockedExchange(&E->VidInflightMax, Depth);
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
}

VOID
RkgVidInflightReset (PGPU_DEVICE Dev)
{
  ULONG EngIx;
  ULONG Node;
  ULONG JpeCore;

  for (EngIx = 0ul; EngIx < (ULONG)RKG_VID_ENGINE_COUNT; EngIx++) {
    InterlockedExchange(&Dev->Vid.Eng[EngIx].VidInflightMax, 0);
    /* SRAM 行缓冲的读回每个引擎在每次启动设备之后仅写一次：RkgVidJobInit 仅在驱动首次建队列时执行，此处为每次
       启动设备的复位点（此刻尚无视频上下文，无并发的完成判定）。替换的笔数与 JPEG 缓冲满首次日志计数一并清零 */
    InterlockedExchange(&Dev->Vid.Eng[EngIx].RcbReplaced, 0);
    InterlockedExchange(&Dev->Vid.Eng[EngIx].RcbReadback, 0);
  }
  for (JpeCore = 0ul; JpeCore < (ULONG)RKG_VID_JPEGE_CORES; JpeCore++) {
    InterlockedExchange(&s_vidJpeBufFullCount[JpeCore], 0);
  }
  /* 两引擎节点的诊断计数与按节点的抢占请求随之清零（启动设备时；此刻还没有视频上下文，没有并发的提交与完成，
     上报表本身为空，Count 与链表不动——节点表随这一次启动重建） */
  for (Node = 0ul; Node < (ULONG)RKG_VID_NODE_COUNT_MAX; Node++) {
    RKG_VID_MC_NODE *M = &Dev->Vid.McNode[Node];

    RkgVidMcCntInit(&M->Cnt);
    M->Ask = 0;
    M->AskFence = 0;
    InterlockedExchange(&M->DbgShown, 0);          /* 分派诊断行的限次从这一次启动重新算 */
  }
}

// 清队列：下电链（VmSeq 为 0、All 为真）、上电（同上，清掉上一次下电之后才进来的作业）、进程销毁（只清该进程的作业：
//   作业按提交进程 VM 的 RKG_VM.Seq 认归属，不按进程号——虚拟机的全部进程共用 vmmem 的进程号）
//   与复位路径四处调用，调用者都是 PASSIVE。
//   三件事按这个次序：
//   1 判"正在写寄存器的那一次启动"与本次清理的关系（video_calc.h 的 RkgVidPurgeStartPlan）。启动在锁外读它自己那个
//     作业里的写表副本，那个作业在本次范围里时（整队清，或属于被销毁的进程）不等就释放是释放后使用，因此等它写完
//     （VidJobStartRef 归 0）：先忙等约 50 ms，之后每轮睡 1 ms，直到写完，不设上限——一次启动的时长有上限，固定的短
//     上限只会在启动偏慢时误判。它属于别的进程时不等：它的作业留在队列里、不会被释放，它写进 DTE_ADDR 的也不是
//     被销毁的进程的目录；此时不动"在执行"与"等复位"，也不撤销它的超时计时。
//   2 只清该清的那些作业："在执行"（VidJobBusy）与队首有关——只有原始队首属于本次范围时才清它、才置"等复位"，
//     否则别的进程的作业还在执行，清它的标志会让下一个正在执行的作业再启动一遍。清出的作业里只有
//     "从队首起连续的那一段"补报完成：中间隔着别的进程的作业时补报会越过在飞的栅栏号，让它的真实完成被
//     单调性检查丢掉。
//   3 清掉的若是正在执行的队首，登记它的影子页表的扣留（vmmu.c 的 RkgVidShadHoldPut，记下引擎、本引擎访存用的影子
//     格式、归属键、进程号与栅栏号）：单元可能还在按 DTE_ADDR（AV1 是 PTA）访存，那一份不能还回表页缓存，等该引擎
//     复位成功或下电关闭分页之后还。五个视频引擎一样登记，扣留项不设上限。登记在摘下队首的同一段 VidJobLock 里做（扣留项
//     在取锁之前分配）：放锁之后才登记的话，并发的 DestroyProcess 会在这一段里清完本进程的队列、交还影子，找不到
//     扣留项就把单元仍在访存的那一份还掉。
//   本函数从不还扣住的影子页表：还页要等单元停下（复位成功，或下电关闭分页之后），由复位体的 SHAD 步与下电链做。
//   All 为真时（下电、复位）ClearBlocked 为真时清"等复位"（下电与整卡复位用；视频复位的路径必须传假——等复位只能在
//   故障作业上报并出队、并且单元复位成功之后才清，否则 vidJobPump 会把已经执行过的作业按 DTE_ADDR 再启动一遍）。队列
//   下一次上电沿用同一份，不需要重新初始化（VidJobReady 不动）。已经收下的抢占请求在这里应答一次，不因为清队列而丢掉。
//   返回值：清掉的作业数。最后一个被清掉的作业的栅栏号写进本引擎的 VidAbortLast（单引擎复位的 LastAbortedFenceId，
//   每个引擎一份）。DroppedBusy（可为 NULL）填"清掉了一个已经启动、还没报完成的队首"：下电链据此决定关闭分页之前要不要
//   先复位单元（单元可能还在执行它）。
//   HeadOnly 为真（只有复位体第 1 步传，All 同时为真）：范围按 video_calc.h 的 RkgVidRstPurgeJob 判，只清正在执行或
//   带"已判故障"的队首，排在后面的作业按原顺序留在队列里，复位成功之后由第 6 步推队列启动。等"正在写寄存器的那一次
//   启动"仍按整队清的规则（正在启动的一定是队首，它在范围里）；判定、摘作业、登记扣留、撤销计时与清"在执行"仍在
//   同一段 VidJobLock 里。被应答的抢占撤回区间里的作业不论在不在范围里都按撤回处理（不报完成、摘出上报表、释放）。
static ULONG
vidJobPurgeSel (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 VmSeq, BOOLEAN All, BOOLEAN HeadOnly, BOOLEAN ClearBlocked,
                PCSTR Why, PBOOLEAN DroppedBusy)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  LIST_ENTRY   Done;
  LIST_ENTRY   Keep;
  LIST_ENTRY   Withdrawn;
  RKG_VID_JOB *J;
  RKG_VID_JOB *Head;
  KIRQL        Irql;
  KIRQL        Irql2 = 0;
  RKG_VID_MC_NODE *McNode;
  BOOLEAN      McLocked;
  ULONG        Count = 0ul;
  ULONG        WithdrawnCount = 0ul;
  ULONG        Report = 0ul;
  ULONG        KeepCount;
  ULONG        Round;
  ULONG        StartPid = 0ul;
  ULONG64      StartSeq = 0ull;
  ULONG64      WaitT0 = 0ull;
  UINT         First = 0u;
  UINT         Last = 0u;
  UINT         HeldFence = 0u;
  ULONG        HeldPid = 0ul;
  ULONG64      HeldSeq = 0ull;
  uint32_t     StartPlan;
  BOOLEAN      WasBusy;
  BOOLEAN      DropRunning;
  BOOLEAN      HeadInScope;
  BOOLEAN      SeenKeep;
  BOOLEAN      Slow = FALSE;
  BOOLEAN      Held = FALSE;
  PVOID        HoldRec;
  LONG         HoldN = 0;
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  if (DroppedBusy != NULL) {
    *DroppedBusy = FALSE;
  }

  if (E->VidJobReady == 0) {
    return 0ul;                                    /* 队列从来没建过：没有作业 */
  }
  /* 扣留项先分配：登记要在 VidJobLock 之内做（见第 3 件事）。没用上时在放锁之后释放 */
  HoldRec = RkgVidShadHoldAlloc();
  InitializeListHead(&Done);
  InitializeListHead(&Keep);
  InitializeListHead(&Withdrawn);
  /* 判定必须在持锁时做：vidJobPump 在锁内写进程号、把计数加一，放锁之后才写寄存器。因此每一次尝试都是
     "取锁 → 判定不必等，锁在手，此刻不会有人开始新的启动 → 直接在锁内摘作业"，不是先等再取锁（先等再取锁
     之间另一 CPU 的 DPC 可以开始一次启动，摘下来的作业就被那次启动读着释放）。等待用与 GpuPollReg 相同的两段：
     先每轮忙等 100 µs，约 50 ms 之后改为每轮睡 1 ms（调用者都在 PASSIVE；高于 APC_LEVEL 时仍忙等） */
  for (Round = 0ul; ; Round++) {
    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    StartPid = (ULONG)InterlockedCompareExchange(&E->VidJobStartPid, 0, 0);
    StartSeq = (ULONG64)InterlockedCompareExchange64(&E->VidJobStartVmSeq, 0, 0);
    StartPlan = RkgVidPurgeStartPlan((uint32_t)InterlockedCompareExchange(&E->VidJobStartRef, 0, 0),
                                     (All != FALSE) ? 1u : 0u, (uint64_t)StartSeq, (uint64_t)VmSeq);
    if (StartPlan != RKG_VID_PURGE_WAIT) {
      break;                                       /* 锁在手 */
    }
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    if (Round == 0ul) {
      WaitT0 = GpuNowUs();
    }
    if (Round == RKG_VID_PURGE_SPIN_ROUNDS) {
      Slow = TRUE;
      InterlockedIncrement(&E->VidPurgeSlow);
      GpuLog('W', "vdec: %s: a job start of pid %p is still writing registers after %llu us: waiting until it ends "
             "(a job start is bounded by the page directory switch timeouts, 180 ms in the worst case)", Why,
             (PVOID)(ULONG_PTR)StartPid, GpuNowUs() - WaitT0);
    }
    if ((Round < RKG_VID_PURGE_SPIN_ROUNDS) || (KeGetCurrentIrql() > APC_LEVEL)) {
      KeStallExecutionProcessor(RKG_VID_PURGE_WAIT_US);
    } else {
      GpuSleepMs(1);
    }
  }
  Head = IsListEmpty(&E->VidJobs) ? NULL : CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
  WasBusy = (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) ? TRUE : FALSE;
  if (HeadOnly != FALSE) {
    HeadInScope = ((Head != NULL) &&
                   (RkgVidRstPurgeJob(1u, 1u, (WasBusy != FALSE) ? 1u : 0u,
                                      ((Head->Flags & RKG_VID_JOB_F_FAULT) != 0u) ? 1u : 0u) != 0u)) ? TRUE : FALSE;
  } else {
    HeadInScope = ((Head != NULL) && (RkgVidJobInPurge((All != FALSE) ? 1u : 0u, Head->VmSeq, VmSeq) != 0u)) ? TRUE
                                                                                                             : FALSE;
  }
  if ((All != FALSE) || HeadInScope) {
    /* 被清掉的是队首（或整个队列）：它的超时不再有意义。只清别的进程排在后面的作业时不撤销——队首那个作业还在执行，
       撤销会让它失去软件预算的超时。撤销在锁内做：放锁之后另一 CPU 可能启动下一个作业并布置它自己的计时。
       每个引擎一份计时器，这里只撤销本引擎的那一个（HeadOnly 而队首留下时，队首没有启动过，没有在走的计时） */
    vidRstDisarm(Dev, EngIx);
  }
  /* 应答抢占撤回的区间：上报表锁内读——应答的写入与清队列的判定在同一把锁里互斥（进程销毁的清队列可能与完成
     路径的应答并发，判定不能只靠无锁快照）。还没有应答过（区间空值）不取锁：单引擎节点与多数时刻都走这一条
     快速路径。锁的次序：引擎的 VidJobLock → 节点的上报表锁 */
  McNode = &Dev->Vid.McNode[vidJobNodeOf(Dev, EngIx)];
  McLocked = FALSE;
  if ((uint32_t)InterlockedCompareExchange(&McNode->PreemptFirst, 0, 0) != RKG_VID_MC_PREEMPT_NONE) {
    KeAcquireSpinLock(&McNode->Lock, &Irql2);
    McLocked = TRUE;
  }
  SeenKeep = FALSE;
  while (!IsListEmpty(&E->VidJobs)) {
    uint32_t InScope;

    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    if (HeadOnly != FALSE) {
      InScope = (J == Head) ? ((HeadInScope != FALSE) ? 1u : 0u) : RkgVidRstPurgeJob(1u, 0u, 0u, 0u);
    } else {
      InScope = RkgVidJobInPurge((All != FALSE) ? 1u : 0u, J->VmSeq, VmSeq);
    }
    RemoveEntryList(&J->Link);
    if (((InScope != 0u) || (HeadOnly != FALSE)) && (J->McReg != 0u) && McLocked &&
        (RkgVidMcPreemptFence(J->FenceId, (uint32_t)McNode->PreemptFirst, (uint32_t)McNode->PreemptLast) != 0u)) {
      /* 已被应答的抢占撤回：不报完成（系统一侧没有它的待处理记录），不占补报名额，摘出上报表、释放 */
      InsertTailList(&Withdrawn, &J->Link);
      WithdrawnCount++;
      Last = J->FenceId;
      if (Count == 0ul) {
        First = J->FenceId;
      }
      Count++;
      continue;
    }
    if (InScope != 0u) {
      InsertTailList(&Done, &J->Link);
      if (Count == 0ul) {
        First = J->FenceId;
      }
      Last = J->FenceId;
      Count++;
      if (RkgVidPurgeReports(InScope, (SeenKeep != FALSE) ? 1u : 0u) != 0u) {
        Report++;                                  /* 从队首起连续的那一段才补报 */
      }
    } else {
      InsertTailList(&Keep, &J->Link);
      SeenKeep = TRUE;
    }
  }
  if (McLocked != FALSE) {
    KeReleaseSpinLock(&McNode->Lock, Irql2);
  }
  KeepCount = 0ul;
  while (!IsListEmpty(&Keep)) {                    /* 留下的按原顺序放回，队首还是队首 */
    J = CONTAINING_RECORD(Keep.Flink, RKG_VID_JOB, Link);
    RemoveEntryList(&J->Link);
    InsertTailList(&E->VidJobs, &J->Link);
    KeepCount++;
  }
  InterlockedExchange(&E->VidQueueDepth, (LONG)KeepCount);
  if ((All != FALSE) || HeadInScope) {
    InterlockedExchange(&E->VidJobBusy, 0);        /* 队首被清掉了：下一个作业才有资格启动 */
  }
  /* 清掉的是已经启动、还没报完成的队首时，必须扣住它的影子页表：单元可能还在按 DTE_ADDR（AV1 是 PTA）访存。
     三条路都会到这里——进程销毁（All 为假）、复位、下电。下电链清队列时"在运行"标志可能已经清了，但单元还带电、
     作业可能还在执行（标志只挡 ISR 与新的启动），因此不看标志：下电链据 DroppedBusy 先复位单元、关闭分页，之后才还。
     同时置"等复位"：此刻放开队列会让下一个作业启动到一张可能正在被改写的影子页表上。
     扣留在本段临界区里登记（分配在取锁之前，日志在放锁之后） */
  DropRunning = ((HeadInScope != FALSE) && (WasBusy != FALSE)) ? TRUE : FALSE;
  if (DroppedBusy != NULL) {
    *DroppedBusy = DropRunning;
  }
  if (DropRunning != FALSE) {
    /* "等复位"的两个值：下电与整卡复位的整队清（All 非 0）置 2——单元随后被复位或断电，重新上电之后可以安全放开；
       进程销毁（All 为假）置 1——单元没有被复位，必须等这次清队列排的那一次复位成功才放开。RkgVidJobStartCheck
       按非 0 判，两个值同等挡启动 */
    InterlockedExchange(&E->VidJobBlocked, (All != FALSE) ? 2 : 1);
    HeldFence = Head->FenceId;
    HeldPid = Head->Pid;
    HeldSeq = Head->VmSeq;
    Held = TRUE;
    if (HoldRec != NULL) {
      HoldN = RkgVidShadHoldPut(Dev, HoldRec, (ULONG)EngIx, (D != NULL) ? (ULONG)D->ShadFmt : (ULONG)RKG_VID_HELD_FMT_V2,
                                HeldSeq, HeldPid, HeldFence);
      HoldRec = NULL;                              /* 已挂上扣留链：归链所有 */
    }
  }
  if ((All != FALSE) && (ClearBlocked != FALSE) && (DropRunning == FALSE)) {
    InterlockedExchange(&E->VidJobBlocked, 0);
  }
  /* 要补报的作业记进出队待报计数：补报一个一个地走 vidJobFinish，全部报完之前不应答抢占（中途应答会让后面的补报
     落在系统已经撤回的栅栏号上） */
  InterlockedAdd(&E->VidReportHold, (LONG)Report);
  KeReleaseSpinLock(&E->VidJobLock, Irql);

  if (Held != FALSE) {
    if (HoldN != 0) {
      GpuLog('W', "vdec: %s: the shadow page table of pid %p is held on engine %u (node %u, fence %u): the unit may still "
             "read it; it is returned after this engine is reset or powered off (%ld held now, n=%ld)", Why,
             (PVOID)(ULONG_PTR)HeldPid, EngIx, (UINT)vidJobNodeOf(Dev, EngIx), HeldFence, HoldN,
             InterlockedCompareExchange(&Dev->Vid.VidShadHoldCount, 0, 0));
    } else {
      GpuLog('E', "vdec: %s: the shadow page table of pid %p on engine %u (fence %u) cannot be held: no memory for the "
             "hold record (n=%ld); a process destroy before the engine reset returns it while the unit may still read "
             "it", Why, (PVOID)(ULONG_PTR)HeldPid, EngIx, HeldFence, InterlockedIncrement(&Dev->Vid.VidShadHoldFail));
    }
  } else if ((All != FALSE) && RkgVidShadHeldOn(Dev, (ULONG)EngIx)) {
    /* 单元可能还在按扣住的那一份访存：等复位成功之后由复位体的 SHAD 步还，或者等关闭分页之后下电链还 */
    GpuLog('W', "vdec: %s: the shadow page tables held on engine %u stay held: the unit may still be under them (they "
           "are returned after the reset succeeds, or after the paging groups are closed)", Why, EngIx);
  }
  RkgVidShadHoldFree(HoldRec);                     /* 没用上的那一项（NULL 时什么都不做） */
  if ((DropRunning != FALSE) && (All == FALSE)) {
    /* 进程销毁清掉了正在执行的队首："等复位"已经置起，单元可能还在按那张影子目录访存。排一次本引擎的复位：复位之后
       才放开队列，否则节点停到系统的 TDR。扣留已在上面登记，复位成功后由复位路径归还。复位与下电两条路（All 为真）
       自己负责后续，不在这里排 */
    vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_PURGE);
  }

  if (Slow != FALSE) {
    GpuLog('W', "vdec: %s: the job start of pid %p ended after %llu us of waiting; the queue is purged now", Why,
           (PVOID)(ULONG_PTR)StartPid, GpuNowUs() - WaitT0);
  }
  if (StartPlan == RKG_VID_PURGE_OTHER) {
    /* 这一行只在进程销毁与别的进程的作业启动同时发生时出现，开发板上靠它确认走到了这一支 */
    GpuLog('D', "vdec: %s (vm seq %llu): a job start of pid %p (vm seq %llu) is writing registers; it belongs to another "
           "process, so it is not waited for and the queue is not marked for a reset (n=%ld)", Why, VmSeq,
           (PVOID)(ULONG_PTR)StartPid, StartSeq, InterlockedIncrement(&E->VidPurgeOther));
  }
  if (Count != 0ul) {
    InterlockedExchange(&E->VidAbortLast, (LONG)Last);   /* 复位路径：本引擎最后一个被中止的作业的栅栏号 */
  }
  if (Count == 0ul) {
    vidJobAnswerPreempt(Dev, EngIx);               /* 没有作业也把等着的抢占请求应答掉 */
    return 0ul;
  }
  InterlockedExchangeAdd(&E->VidJobPurged, (LONG)Count);
  GpuLog('W', "vdec: %s: %u job(s) dropped from the queue (first fence %u, last fence %u); %u completion(s) reported "
         "in order%s%s", Why, Count, First, Last, Report,
         (Report < Count) ? ", the rest belong to the destroyed process and are freed without a completion" : "",
         (Held != FALSE) ? ", the shadow page directory of the running job is held until the reset" : "");
  while (!IsListEmpty(&Done)) {
    uint32_t Verdict;

    J = CONTAINING_RECORD(Done.Flink, RKG_VID_JOB, Link);
    RemoveEntryList(&J->Link);
    if ((J->Flags & RKG_VID_JOB_F_FAULT) != 0u) {
      /* 判过页错误或总线错的作业留在队首等复位，到这里才归本函数独占：补写它的写表 */
      vidJobDump(Dev, EngIx, J, RkgVidJobVerdictName(RKG_VID_JOB_FAULT));
    }
    if (Report != 0ul) {
      Report--;
      Verdict = (((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) && ((J->Flags & RKG_VID_JOB_F_REJECT) == 0u)) ?
                RKG_VID_JOB_DONE : RKG_VID_JOB_FAIL;
      /* 引擎 2：被中止的作业也写一项结果。读状态段是"复位之前的同步路径"（清理由复位工作项、ResetEngine、整卡复位
         与下电调起；后两者单元可能已经不在运行，RkgVidVencResultSnap 那时不读、环里留 ReadOk = 0） */
      vidJobFinish(Dev, EngIx, J, Verdict, NULL, ((J->Flags & RKG_VID_JOB_F_NOEXEC) != 0u) ? 0u : 1u, NULL);
    } else {
      /* 不在队首那一段：不报完成（越过在飞的栅栏号会让它的真实完成被单调性检查丢掉），只释放。只有进程销毁（All 为假）
         会走到这里——整队清时被清的作业从队首起连续，全部补报。被释放的是那个已经销毁的进程的作业，系统不再等它们的
         栅栏号。两引擎节点：它们也离开节点的上报表（不会再有完成判定，留着就是悬挂项），上下文的在途数随之减一 */
      vidMcOrderDrop(Dev, EngIx, J);
      ExFreePoolWithTag(J, RKG_POOL_TAG);
    }
  }
  while (!IsListEmpty(&Withdrawn)) {
    /* 已被应答的抢占撤回的作业：不报完成（系统一侧没有它的待处理记录，报它判 0x119 子类型 1），摘出上报表、
       写一行原因、释放。锁内分拣之后到这里的间隙里又应答了抢占的项由 vidJobFinishMc 在锁内再判一次兜底 */
    J = CONTAINING_RECORD(Withdrawn.Flink, RKG_VID_JOB, Link);
    RemoveEntryList(&J->Link);
    vidMcOrderDrop(Dev, EngIx, J);
    vidMcPreemptDropLog(vidJobNodeOf(Dev, EngIx), J->FenceId,
                        (uint32_t)InterlockedCompareExchange(&McNode->PreemptFirst, 0, 0),
                        (uint32_t)InterlockedCompareExchange(&McNode->PreemptLast, 0, 0));
    ExFreePoolWithTag(J, RKG_POOL_TAG);
  }
  vidJobAnswerPreempt(Dev, EngIx);
  return Count;
}

// 清队列的常用入口：范围按 All 与 VmSeq 判（整队清，或只清一个进程的作业），说明见 vidJobPurgeSel
static ULONG
vidJobPurgeRun (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 VmSeq, BOOLEAN All, BOOLEAN ClearBlocked, PCSTR Why,
                PBOOLEAN DroppedBusy)
{
  return vidJobPurgeSel(Dev, EngIx, VmSeq, All, FALSE, ClearBlocked, Why, DroppedBusy);
}

// 队列是否已经清干净：没有在执行的作业，队首也不带"已判故障"标志。放开"等复位"之前必须成立——否则 vidJobPump 会把
//   那个已经执行过的作业按 DTE_ADDR 再启动一遍（它留在队列首、等复位把它报掉）。
static BOOLEAN
vidJobQueueClear (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  RKG_VID_JOB *J;
  KIRQL        Irql;
  BOOLEAN      Clear = TRUE;

  if (E->VidJobReady == 0) {
    return TRUE;
  }
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  if (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) {
    Clear = FALSE;                                 /* 队首还在执行 */
  } else if (!IsListEmpty(&E->VidJobs)) {
    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    if ((J->Flags & RKG_VID_JOB_F_FAULT) != 0u) {
      Clear = FALSE;                               /* 已判故障的作业还在队首：等复位把它报掉 */
    }
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  return Clear;
}

// 清队列的两个出口（进程销毁与"单元不在运行"的下电）。每个引擎各清一次，各自登记本引擎的影子页表扣留（vdec0 与
//   编码核 0 的第 2 版、AV1 的 VSI）。All 为真时清"等复位"，从不还扣住的影子页表（还页在复位成功或下电关闭分页之后）。
//   进程销毁（All 为假）不清"等复位"：扣留等复位路径，"等复位"由清掉正在执行的队首那一支自己置。返回值是各引擎清掉
//   的作业数之和。单元在运行时的下电不用它，用 RkgVidEngPowerDownStop（清队列之后按需复位单元）。
ULONG
RkgVidJobPurge (PGPU_DEVICE Dev, ULONG64 VmSeq, BOOLEAN All, PCSTR Why)
{
  ULONG EngIx;
  ULONG Count = 0ul;

  for (EngIx = 0ul; EngIx < (ULONG)RKG_VID_ENGINE_COUNT; EngIx++) {
    Count += vidJobPurgeRun(Dev, (uint32_t)EngIx, VmSeq, All, All, Why, NULL);
  }
  return Count;
}

// 只清一个引擎的整队（编码已失效时的下电链用：单元的状态不能信，不复位）：与 RkgVidJobPurge 的 All 分支同一做法，
//   但只动指定的引擎，不还扣住的影子页表，清"等复位"。清队列等"正在写寄存器的那一次启动"归 0，被中止的作业按失败
//   上报完成。PASSIVE。
ULONG
RkgVidJobPurgeOne (PGPU_DEVICE Dev, ULONG EngIx, PCSTR Why)
{
  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return 0ul;
  }
  return vidJobPurgeRun(Dev, (uint32_t)EngIx, 0ul, TRUE, TRUE, Why, NULL);
}

// ---- 超时、复位与页错误（VID-ENG-RST、VID-MMU-PF） ---------------------------------------------------------------------
// 按 docs\video\engine\engine-reset\{design,reference}.md 与 docs\video\iommu\page-faults\{design,reference}.md：
//   每个引擎的每个作业启动时起一次软件预算（RKG_VID_JOB_TIMEOUT_US，1.2 s，严格早于 TDR 的 2 s）的计时，完成、失败或
//   被清出队列时撤销；到期后只复位发出超时的那个引擎，另一个引擎的作业与计时器不受影响，3D 节点的作业、组、状态与
//   排队也不受影响。复位本体（要 CtlLock，要 PASSIVE）在系统工作项里跑，定时器的 DPC 只判定与排队。
//   复位动作的次序由纯函数 RkgVidRstActionsEng 给出，五个视频引擎是同一张六步的清单（清队列、单元复位、补写屏蔽、还影子
//   页表、清"等复位"、推队列），由一份复位体 vidRecoverRun 执行；按引擎不同的单元复位、屏蔽补写与日志行首在引擎描述
//   里。每一笔寄存器写仍来自 video_calc.h、video_av1_hw.c 与 video_venc_hw.c 的步骤表。

// 布置这一次作业的超时：从启动位写完之后起算的软件预算。核对的依据 VidRstT0 与定时器一起布置（DPC 用它与队首的 T0 比）。
//   定时器对象不可用时（视频从没上过电）什么都不做：那时也不会有作业在跑。每个引擎一套，布置的是 Eng[EngIx] 的那一个。
static VOID
vidRstArm (PGPU_DEVICE Dev, uint32_t EngIx, ULONG64 T0)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  LARGE_INTEGER Due;

  if (E->VidRstInit == 0) {
    return;
  }
  E->VidRstT0 = T0;
  /* KeSetTimer 的相对时间是 100 ns 单位：1.2 秒 = 1200000 µs × 10 = 12000000（与看门狗 12 s 的 -10000LL * Ms 同一换算）。
     到点必须早于 TDR（dxgkrnl 的 TdrDelay 缺省 2 s）：TDR 先到就是整卡挂死、设备被移除（VID-D12V-QUE） */
  Due.QuadPart = -(LONGLONG)RKG_VID_JOB_TIMEOUT_100NS;
  (VOID)KeSetTimer(&E->VidRstTimer, Due, &E->VidRstDpc);
}

// 撤销：作业完成、失败、被清出队列、下电与复位开始时调用。KeCancelTimer 不保证已经排队的 DPC 不再跑一次，因此把核对
//   用的 T0 清掉——那一次 DPC 找不到同一个作业就什么都不做。只撤销本引擎的那一个计时器。
static VOID
vidRstDisarm (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];

  if (E->VidRstInit == 0) {
    return;
  }
  E->VidRstT0 = 0ull;
  (VOID)KeCancelTimer(&E->VidRstTimer);
}

// 排一次复位（DXGK 的中断 DPC 里调用，DISPATCH）。三件事在 VidRstLock 内一次做完：核对"停止中"、置"已排队"、
//   IoQueueWorkItemEx。"已排队"从排队那一刻保持到例程返回——它是"例程仍在队列里或仍在执行"的标志，早清会让下电误判为
//   可以释放工作项，随后反初始化与释放就落在了一个仍在排队中的对象上。一次只排一个工作项：标志已置位时不再排，改为
//   记下"又来了一次"（VidRstAgain 与原因），由例程返回之前在同一把锁里再排一次。
//   每个引擎一把锁、一个工作项：引擎 0 复位时引擎 1 的作业照跑，排队与释放也各不相干。
static VOID
vidRstRequest (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  KIRQL Irql;

  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  if (E->VidRstStopping != 0 || E->VidRstWork == NULL) {
    KeReleaseSpinLock(&E->VidRstLock, Irql);
    /* 正在下电，或工作项没有分配（原因行已经写过）：这一次复位不会有人做。"待处理"标志因此也不置——置了没有人清，
       之后每个提交都留在队列里不启动、节点停住（工作项分配失败的原因行已经写过一次，提交侧按平常的路径继续跑） */
    return;
  }
  if (E->VidRstQueued == 0) {
    /* 排得进才置：两个标志与排队在同一段临界区里，工作项一定看得到 */
    InterlockedExchange(&E->VidResetAsk, 1);       /* 推队列按它不启动（提交照常入队），引擎状态按它报不响应 */
    InterlockedExchange(&E->VidRstWhy, (LONG)Why);
    InterlockedExchange(&E->VidRstQueued, 1);
    IoQueueWorkItemEx(E->VidRstWork, vidRstWorkRoutine, DelayedWorkQueue, E);
  } else if (RkgVidRstNoteAgain(1u, (uint32_t)InterlockedCompareExchange(&E->VidResetAsk, 0, 0)) != 0u) {
    /* 工作项已在队列里或正在执行、"复位待处理"已经为 0（复位体已过第 5 步）：记下"又来了一次"，例程返回之前在同一
       把锁里再排一次（RkgVidRstRequeue）。典型是复位体第 6 步推队列启动的作业在例程清"已排队"之前就失败或遇到
       页错误：不记下的话这次复位丢失。"复位待处理"同时置 1：新失败作业之后的提交留队，推队列不启动。
       "复位待处理"仍为 1 时（排队中或第 5 步之前）请求并进当次执行、什么都不改：推队列在那时不启动作业，需要重排的
       请求不会落在这一段；重排会让第二次复位把第 6 步刚启动的正常作业当作正在执行的队首清掉 */
    InterlockedExchange(&E->VidRstAgain, 1);
    InterlockedExchange(&E->VidRstAgainWhy, (LONG)Why);
    InterlockedExchange(&E->VidResetAsk, 1);
  }
  KeReleaseSpinLock(&E->VidRstLock, Irql);
}

// 定时器到期（DISPATCH）。只判定与排队，复位本体在工作项里（要 CtlLock 与 PASSIVE）。判定只比启动时刻：先核对队首
//   还是布置定时器时那一个作业（同一个 T0），不是就什么都不做（作业已经完成，或者定时器已经撤销）；再核对确实超过了
//   软件预算（RKG_VID_JOB_TIMEOUT_US，1.2 s），不到就按剩余时间重新布置（RkgVidJobTimeoutLeftUs）。软件预算严格早于
//   TDR 的 2 s，所以这一支到点一定发生在 TDR 之前，作业按 Status = 3 收尾、只复位本引擎（下面超时那一支）。不读 0x380
//   的待处理位、不看中断：那些位由 DPC 取走并交接，这里没有可看的窗口。
//   定时器的 Context 是它所属引擎的 RKG_VID_JOB_ENG（每引擎一个 KDPC），引擎号由它相对 Eng[0] 的偏移算出。
// 定时器早到、重新布置的次数（全驱动一份，只用于限次写行）与写行的限次
static volatile LONG vidRstEarly;
#define RKG_VID_RST_EARLY_LOG_FIRST  16

_Function_class_(KDEFERRED_ROUTINE)
static VOID
vidRstDpc (PKDPC Dpc, PVOID Context, PVOID Arg1, PVOID Arg2)
{
  RKG_VID_JOB_ENG *E = (RKG_VID_JOB_ENG *)Context;
  PGPU_DEVICE  Dev = E->VidRstDev;
  uint32_t     EngIx = (uint32_t)(E - &Dev->Vid.Eng[0]);
  RKG_VID_JOB *J;
  KIRQL        Irql;
  ULONG64      T0 = 0ull;
  ULONG64      Now;
  ULONG64      Left;
  UINT         Fence = 0u;
  ULONG        Pid = 0ul;
  BOOLEAN      Same = FALSE;

  UNREFERENCED_PARAMETER(Dpc);
  UNREFERENCED_PARAMETER(Arg1);
  UNREFERENCED_PARAMETER(Arg2);
  /* 核对在本引擎的 VidJobLock 内做：指针不出这一段，判完只用拷出来的值（作业可能在这个 DPC 之前完成并被释放） */
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  if ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) && !IsListEmpty(&E->VidJobs)) {
    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    T0 = J->T0;
    Fence = J->FenceId;
    Pid = J->Pid;
    Same = ((T0 != 0ull) && (T0 == E->VidRstT0)) ? TRUE : FALSE;
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  if (Same == FALSE) {
    return;                                        /* 不是布置定时器时那个作业：它已经完成 */
  }
  Now = GpuNowUs();
  Left = RkgVidJobTimeoutLeftUs(T0, Now);
  if (Left != 0ull) {
    /* 还不到软件预算（定时器的到期时刻按时钟粒度取整，可能早到）：按剩余时间重新布置一次。在本引擎的 VidJobLock 内
       复核布置时那个作业仍在队首（VidRstT0 未被撤销）：撤销之后再布置只会多到期一次，那一次找不到同一个作业 */
    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    if (E->VidRstT0 == T0) {
      LARGE_INTEGER Due;

      Due.QuadPart = -(LONGLONG)(Left * 10ull);    /* 微秒折成 100 ns 单位，与 RKG_VID_JOB_TIMEOUT_100NS 同一换算 */
      (VOID)KeSetTimer(&E->VidRstTimer, Due, &E->VidRstDpc);
      Same = TRUE;
    } else {
      Same = FALSE;
    }
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    if ((Same != FALSE) && (InterlockedIncrement(&vidRstEarly) <= RKG_VID_RST_EARLY_LOG_FIRST)) {
      /* 上板时用它确认这一支走得到：前 RKG_VID_RST_EARLY_LOG_FIRST 次写行，之后不写 */
      GpuLog('D', "vdec: job %u timer fired %llu us after the start bit: re-armed for the %llu us left (node %u)", Fence,
             Now - T0, Left, (ULONG)vidJobNodeOf(Dev, EngIx));
    }
    return;
  }
  InterlockedIncrement(&E->VidTimeout);
  /* 单个作业停住只收回到本引擎，不上升到整卡复位（VID-D12V-QUE）：作业走 vidJobTimeoutFail 按 Status = 3
     （RKG_VID_JOB_TIMEOUT）报完成、置"等复位"；这里排的是本引擎的复位工作项（vidRecoverGated → vidRecoverRun），
     它只软/硬复位这个单元，队列里排着的作业在复位第 6 步照常启动。这条路不调 RkgResetRequest、不置 Eng->Faulted、
     不碰 Tdr.Active——那是整卡恢复，3D 的作业会全部作废，一次解码卡帧不应把它拖进 TDR（design.md"为什么不用现有的
     复位路径"）。只有单元复位本身失败、引擎描述把单元标为失效（真硬件错误或整卡挂死）时节点才停住，那才是升级的判据。
     前提是软件预算（1.2 s）严格早于 TDR 的 2 s：预算与 TDR 同窗时系统会抢在驱动之前按整卡挂死处理 */
  GpuLog('W', "vdec: job %u timed out (pid %p, %llu us since the start bit, budget %llu us): resetting the video "
         "engine, node %u only", Fence, (PVOID)(ULONG_PTR)Pid, Now - T0, RKG_VID_JOB_TIMEOUT_US,
         (ULONG)vidJobNodeOf(Dev, EngIx));
  vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_TIMEOUT);
}

// 复位工作项（PASSIVE）。第一句在 VidRstLock 内核对"停止中"，为真就直接走到退出：不碰硬件，也不需要 CtlLock（下电链
//   持着 CtlLock 在等"已排队"归零，这里再去取它就是死等）。之后取 CtlLock 并重查三件事："停止中"、"本引擎在运行"（下电链
//   在等标志的这几十毫秒里可能已经把视频关掉，那时复位没有对象）、"整卡复位进行中"（那一条持有 HwGate 独占并自己复位
//   视频单元）。每一条返回路径都在 VidRstLock 内清"已排队"，执行期间又来了复位请求时（RkgVidRstRequeue）改为保持
//   "已排队"并再排一次。Context 是所属引擎（每引擎一个工作项）。
static VOID
vidRstWorkRoutine (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  RKG_VID_JOB_ENG *E = (RKG_VID_JOB_ENG *)Context;
  PGPU_DEVICE Dev = E->VidRstDev;
  uint32_t    EngIx = (uint32_t)(E - &Dev->Vid.Eng[0]);
  KIRQL       Irql;
  BOOLEAN     Stopping;
  uint32_t    Why;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(IoWorkItem);
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  Stopping = (E->VidRstStopping != 0) ? TRUE : FALSE;
  InterlockedExchange(&E->VidRstAgain, 0);         /* 此前到达的请求并进本次执行：本次读的 VidRstWhy 之后才取 */
  KeReleaseSpinLock(&E->VidRstLock, Irql);
  if (Stopping == FALSE) {
    RkgLockAcquire(&Dev->CtlLock);
    if ((E->VidRstStopping == 0) && vidEngRunning(Dev, EngIx) &&
        ((Dev->Eng == NULL) || (Dev->Eng->Tdr.Active == 0))) {
      Why = (uint32_t)InterlockedCompareExchange(&E->VidRstWhy, 0, 0);
      (VOID)vidRecoverGated(Dev, EngIx, Why, NULL);
    }
    RkgLockRelease(&Dev->CtlLock);
  }
  /* 执行期间又来了一次复位请求（vidRstRequest 记下的 VidRstAgain）：不在下电、工作项还在时（RkgVidRstRequeue），
     "已排队"保持 1、换上那一次的原因再排一次；否则清"已排队"。判定与重排在同一段 VidRstLock 里，与下电链的
     "锁内置停止中、锁外轮询已排队归 0"不冲突：停止中置起之后这里不再重排，下电链等到的是本次返回时清的 0；
     停止中置起之前这里重排了，下电链等的是重排的那一次（它的第一句看到停止中就早退、清"已排队"） */
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  if (RkgVidRstRequeue((uint32_t)InterlockedCompareExchange(&E->VidRstAgain, 0, 0), (E->VidRstStopping != 0) ? 1u : 0u,
                       (E->VidRstWork == NULL) ? 1u : 0u) != 0u) {
    InterlockedExchange(&E->VidRstAgain, 0);
    InterlockedExchange(&E->VidRstWhy, InterlockedCompareExchange(&E->VidRstAgainWhy, 0, 0));
    IoQueueWorkItemEx(E->VidRstWork, vidRstWorkRoutine, DelayedWorkQueue, E);
  } else {
    InterlockedExchange(&E->VidRstAgain, 0);
    InterlockedExchange(&E->VidRstQueued, 0);
  }
  KeReleaseSpinLock(&E->VidRstLock, Irql);
}

// 建立闸门（每个引擎一个）：0 = 空闲、1 = 有执行体在执行建立体。建立体包括三个对象（只在第一次建立）与每次上电的清
//   标志、清队列与工作项分配；整个建立体完成之后才发布 VidRstInit = 1，因此"看到 VidRstInit 非 0"的执行体一定可以用
//   已经初始化的对象，也一定在这一次上电的清标志与清队列之后。后到的一个等先到的做完再进入
static volatile LONG vidRstInitGate[RKG_VID_ENGINE_COUNT];

// 单元的上电链置"在运行"之后调用（PASSIVE，持 CtlLock）：为一个引擎清残留的作业与标志、建立定时器与 DPC（只在第一次
//   建立，后续上电复用）、工作项按需分配。按引擎调用：每个引擎一套定时器、DPC 与工作项，各自的上电链各调一次（vdec0
//   的链为引擎 0 与引擎 1 调——AV1 只在 vdec0 的链成功之后上电；编码核 0 的链为引擎 2 调，它与 vdec0 互不依赖）。
//   上一次下电的残留留着会让"标志已置位就不再排"使超时复位永久失效，而且每次下电都要把 50 ms 等满。工作项按需分配：
//   指针非空时直接用上一次下电保留的那一个。工作项以本驱动的驱动对象作 IoObject（RkgDriverObject）：工作项在排队
//   或正在执行时系统为这个对象保持一份引用，例程返回之前本驱动映像不会被卸载；交给 IoQueueWorkItemEx 的工作项可以绑
//   驱动对象，ACPI 的物理设备对象不行。驱动对象没有登记时不分配工作项，写一行 W。
//   发布次序：VidRstInit 在建立体的末尾才置 1。建立体先建立三个对象（只有第一次），再清标志、清队列、按需分配工作项，
//   最后才发布。因此看到 VidRstInit 非 0 的执行体（提交侧的 vidRstEnsure、复位侧的 vidRstArm/vidRstDisarm
//   与复位入口）既取得到已初始化的锁、定时器与 DPC，也一定在这一次上电的清标志与清队列之后。
VOID
RkgVidRstInit (PGPU_DEVICE Dev, ULONG EngIx)
{
  RKG_VID_JOB_ENG *E;
  KIRQL           Irql;
  PIO_WORKITEM    Work;
  PDRIVER_OBJECT  Drv;

  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid.Eng[EngIx];
  E->VidRstDev = Dev;
  /* 建立体按引擎串行：拿不到闸门时睡 1 ms 再来（PASSIVE，等待不设上限）。先到的一个做完整个建立体并在末尾发布，
     后到的一个等它发布之后再进入（那时它只复用对象、同样做这一次上电的清标志与清队列） */
  while (InterlockedCompareExchange(&vidRstInitGate[EngIx], 1, 0) != 0) {
    GpuSleepMs(1);
  }
  if (E->VidRstInit == 0) {
    /* 三个对象只建立一次，之后的上电复用它们。建立必须在任何使用之前：提交侧与复位入口看到 VidRstInit 非 0 就会
       直接用 VidRstLock 与 VidRstTimer，未初始化时用它们会出错 */
    KeInitializeSpinLock(&E->VidRstLock);
    KeInitializeTimerEx(&E->VidRstTimer, NotificationTimer);
    KeInitializeDpc(&E->VidRstDpc, vidRstDpc, E);
  }
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  InterlockedExchange(&E->VidRstQueued, 0);
  InterlockedExchange(&E->VidRstStopping, 0);
  InterlockedExchange(&E->VidRstAgain, 0);         /* 上一次下电时丢下的"又来了一次"：那次请求随下电的清队列作废 */
  KeReleaseSpinLock(&E->VidRstLock, Irql);
  InterlockedExchange(&E->VidResetAsk, 0);
  InterlockedExchange(&E->VidResetRun, 0);
  InterlockedExchange(&E->VidPfPending, 0);
  /* 上一次下电的清队列之后才进来的作业还留在队列里：那时单元已经不在运行，提交侧只把它排进队列、不启动
     （VidJobBusy 为 0、队首不带"已判故障"）。这种作业不能跨过一次上电——它记下的影子目录（ShadPa）可能已经随
     进程销毁还回表页缓存，按它启动会把单元指到别人的页上。先清掉，再判"等复位"该不该留。
     运行时电源的切换期间（节点的一次上电）不清：这些作业正是在 F1 期间到达的，要跨过这一次下电与上电；它们不带
     已回收的影子目录（进程销毁另按 VmSeq 清自己的作业） */
  if (RkgVidRtpmRstInitPurge((uint32_t)InterlockedCompareExchange(&Dev->Vid.RtpmSwitching, 0, 0)) != 0u) {
    (VOID)vidJobPurgeRun(Dev, (uint32_t)EngIx, 0ull, TRUE, TRUE,
                         "video power on (queued after the previous power-off)", NULL);
  }
  /* "等复位"上电时清一次：屏蔽写 0 失败的下电路径会把标志留下（那时单元仍算在运行，清队列按"队首仍在执行"置了它），
     没有人再清——下一次上电后每个作业都会被拒绝。队列没清干净时保留并写一行 W，等复位或下一次下电处理 */
  if (E->VidJobBlocked != 0) {
    if (vidJobQueueClear(Dev, (uint32_t)EngIx) != FALSE) {
      InterlockedExchange(&E->VidJobBlocked, 0);
      vidEngDesc[EngIx].Log->RstFlag(Dev, EngIx, TRUE);
    } else {
      vidEngDesc[EngIx].Log->RstFlag(Dev, EngIx, FALSE);
    }
  }
  E->VidRstT0 = 0ull;
  if (E->VidRstWork == NULL) {
    Drv = RkgDriverObject();
    if (Drv == NULL) {
      if (InterlockedIncrement(&E->VidRstWorkFail) == 1) {
        GpuLog('W', "vdec: engine %lu (node %u): no driver object registered by DriverEntry (RkgDriverObject() = "
               "NULL): no engine reset work item, a job timeout cannot reset that engine until the device restarts "
               "(the same reason is only counted after this)", EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
      }
    } else {
      Work = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_POOL_TAG);
      if (Work == NULL) {
        if (InterlockedIncrement(&E->VidRstWorkFail) == 1) {
          vidEngDesc[EngIx].Log->RstWorkFail(Dev, EngIx);
        }
      } else {
        IoInitializeWorkItem(Drv, Work);
        E->VidRstWork = Work;
      }
    }
  }
  /* 建立体（对象、清标志、清队列、工作项）到这里全部做完：发布之后，等待的一方才能看到 VidRstInit 非 0。工作项
     分配失败也照这样发布：原因行已经写过一次，下一次上电再分配，提交与复位仍然按平常的路径继续执行 */
  InterlockedExchange(&E->VidRstInit, 1);
  InterlockedExchange(&vidRstInitGate[EngIx], 0);
}

// 第二引擎的定时器、DPC 与复位工作项的兜底建立（PASSIVE，提交入口在分派之前、系统的节点复位在复位之前调用）。
//   第二引擎（vdec1、编码核 1）的那一套由各自的上电链在置"在运行"之后调 RkgVidRstInit 建立、由下电链开头的
//   RkgVidRstDone 停止，上电之后 VidRstInit 已是 1，这里直接返回。保留这一兜底：上电链没有建立时（正常路径不会
//   发生），没有这一套时它队列里的作业不会被软件预算（1.2 s）的软件超时收尾，超时与错误位之后也没有工作项
//   可排；兜底建立时写一行 I（"has no timeout timer yet"），正常运行时不应出现。
//   并发：两个提交同时到这里时用一道静态闸门串行，后到的一个等先到的建完（VidRstInit 在建立体（对象、清标志、
//   清队列、工作项）的末尾才发布，快路径看到非 0 时对象与这一次上电的清队列都已完成）；建立的耗时以一次工作项
//   分配为界，等待不设上限（PASSIVE 下睡 1 ms）
static volatile LONG vidRstEnsureGate;   // 0 = 空闲，1 = 有执行体正在建立

static VOID
vidRstEnsure (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E;

  if (EngIx >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid.Eng[EngIx];
  if (E->VidRstInit != 0) {
    return;                                        /* 发布表示建立体已全部完成，快路径可以直接返回 */
  }
  /* 建立只有一次，耗时以一次工作项分配为界：拿不到闸门时睡 1 ms 再来，拿到之后重查一次（等闸门期间本引擎可能已经被
     另一个执行体建好）。等待不设上限；PASSIVE 下睡比空转省一个处理器 */
  while (E->VidRstInit == 0) {
    if (InterlockedCompareExchange(&vidRstEnsureGate, 1, 0) == 0) {
      if (E->VidRstInit == 0) {
        GpuLog('I', "vdec: engine %u (node %u) has no timeout timer yet (its power-on chain does not establish one): "
               "establishing it now", EngIx, (ULONG)vidJobNodeOf(Dev, EngIx));
        RkgVidRstInit(Dev, (ULONG)EngIx);
      }
      InterlockedExchange(&vidRstEnsureGate, 0);
      return;
    }
    GpuSleepMs(1);
  }
}

// 第二引擎在提交之前的一次准备（PASSIVE，RkgVidSubmit 在分派之前调用）：单元在运行时核对计时器与工作项已经建立
//   （vidRstEnsure 兜底），清掉一次被跳过的复位请求留下的"复位待处理"，并只放开值为 2 的"等复位"。第二引擎的那一套
//   由上电链调 RkgVidRstInit 建立（它同样清"复位待处理"、放开值 2），下电链开头调 RkgVidRstDone 停止；后两件在这里
//   再判一次的理由：复位工作项的两条早退路径（单元不在运行、整卡复位进行中）没有清前者（vidRstWorkRoutine）；值 2
//   在上电时队列不干净的那一支会留下（RkgVidRstInit 只写一行 W）。不清的话本引擎的每个提交都留在队列里不启动、
//   节点停住；清掉"复位待处理"之后推一次本引擎的队列。"等复位"有两个值：
//   1 = 作业的错误位、超时或页错误置起的，或进程销毁清掉正在执行的队首时置起的，必须等复位成功才放开；2 = 下电与
//   整卡复位的整队清在清掉正在执行的队首时置起的，单元随后被复位或断电，重新上电之后可以安全放开。这里只清 2，1 一律
//   不动（本函数在每次提交之前都执行，清 1 会把那些合法标记清掉）。2 的清除在队列干净、且没有复位在排队或执行时做
//   一次，用比较交换只把 2 换成 0（判定与放开之间有一段锁外的窗口，期间可能被置为 1：无条件交换会把那个 1 清掉），
//   换成功时写一行"已清"；队列不干净或期间被置为 1 时保留、不写行（1 等复位成功放开）。没有别的每次提交都写的日志。
//   VidJobBlocked 的两个值在 RkgVidJobStartCheck 里同等挡启动（它按非 0 判），不需要区分。
//   两件都按同一段临界区规则判：没有工作项在排队、也没有复位在执行（vidRstRequest 把"复位待处理"与"已排队"放进
//   同一段临界区；正在执行的复位有 VidResetRun）
static VOID
vidRstPrepare (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E;
  KIRQL            Irql;
  BOOLEAN          Stale = FALSE;

  if (EngIx >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    return;
  }
  if (vidEngRunning(Dev, EngIx) == FALSE) {
    return;                                        /* 不在运行：不建立、不清；上电之后的第一次提交再来 */
  }
  vidRstEnsure(Dev, EngIx);
  E = &Dev->Vid.Eng[EngIx];
  /* 值为 2 的"等复位"是下电与整卡复位的整队清留下的：队列干净、且没有复位在排队或执行时，在提交之前放开一次；
     复位正在排队或执行时它自己会在成功之后放开，这里不动。队列不干净时也保留（单元可能还在执行队首）。值 1 不动 */
  if ((uint32_t)InterlockedCompareExchange(&E->VidJobBlocked, 0, 0) == 2u) {
    BOOLEAN ClearBlocked = FALSE;

    KeAcquireSpinLock(&E->VidRstLock, &Irql);
    if ((E->VidRstQueued == 0) && (InterlockedCompareExchange(&E->VidResetRun, 0, 0) == 0)) {
      ClearBlocked = TRUE;
    }
    KeReleaseSpinLock(&E->VidRstLock, Irql);
    /* 比较交换：上面读到 2 与这里之间没有持锁，作业的错误位、超时或进程销毁可能已把它置为 1——那个 1 要等复位成功
       才放开，无条件交换会把它清掉。只在仍是 2 时换成 0 并写行；已置为 1 时什么都不做 */
    if ((ClearBlocked != FALSE) && (vidJobQueueClear(Dev, EngIx) != FALSE) &&
        (InterlockedCompareExchange(&E->VidJobBlocked, 0, 2) == 2)) {
      vidEngDesc[EngIx].Log->RstFlag(Dev, EngIx, TRUE);
    }
  }
  if (E->VidResetAsk == 0) {
    return;
  }
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  if ((E->VidResetAsk != 0) && (E->VidRstQueued == 0) &&
      (InterlockedCompareExchange(&E->VidResetRun, 0, 0) == 0)) {
    InterlockedExchange(&E->VidResetAsk, 0);
    Stale = TRUE;
  }
  KeReleaseSpinLock(&E->VidRstLock, Irql);
  if (Stale == FALSE) {
    return;                                        /* 一次复位正在排队或正在执行：作业留队，由那次复位推队列 */
  }
  GpuLog('W', "vdec: engine %u (node %u): a reset request was left pending by a reset work item that skipped the "
         "engine (it was not running, or an adapter reset was active): cleared before the submission", EngIx,
         (ULONG)vidJobNodeOf(Dev, EngIx));
  if (vidJobQueueClear(Dev, EngIx) != FALSE) {
    InterlockedExchange(&E->VidJobBlocked, 0);     /* 那次复位也留下了"等复位"：队列干净时一起放开 */
  }
  /* "复位待处理"为真期间到达的作业留在本引擎的队列里（RkgVidSubmitPlan 的 HOLD），推队列在它为真时不启动它们。
     随后的提交可能被分派到另一个引擎，因此这里推一次本引擎的队列，否则它们要等本引擎的下一个提交。整卡复位进行中时
     不推：那时队列里是登记的延迟完成，要由 RestartFromTimeout 按序报掉 */
  if ((Dev->Eng == NULL) || (Dev->Eng->Tdr.Active == 0)) {
    RkgVidJobResume(Dev, (ULONG)EngIx);
  }
}

// 单元的下电链第 1 步之前调用（PASSIVE，持 CtlLock），按引擎：置"停止中"、取消定时器、排空 DPC，然后在锁外每轮取一次
//   锁读"已排队"（非 0 就放锁、睡 1 ms 重来，上限 50 ms），读到 0 之后清指针并释放工作项。这一套从没建立过时什么都
//   不做。
//   为什么这样分：KeFlushQueuedDpcs 只排空当前处理器上已排队的 DPC，而 KeSetTimer 把定时器 DPC 挂在设置它的那个处理器
//   上；只靠它时，另一个处理器上已经越过"停止中"检查的 DPC 仍可能在"已排队"归零之后才 IoQueueWorkItemEx，随后
//   反初始化与释放就落在一个仍在排队中的对象上。因此"核对停止中 + 置已排队 + 排队"在 DPC 里是同一个临界区，下电把
//   "置停止中"放进同一把锁：标志置起之后任何 DPC 都不可能再排队。轮询必须在锁外——清"已排队"的那一侧要取同一把锁，
//   持锁等会永远等不到 0，只能靠超时退出，正常路径再也走不到释放。清指针在锁内、反初始化与释放池块在锁外：指针清掉
//   之后没有别的执行体再用它，锁外也不持自旋锁。等不到时不释放（指针保留到下一次上电复用），宁可多留一个对象，也不
//   释放可能仍在执行的对象。一个引擎停下来不影响别的引擎的作业。
VOID
RkgVidRstDone (PGPU_DEVICE Dev, ULONG EngIx)
{
  RKG_VID_JOB_ENG *E;
  PIO_WORKITEM Work = NULL;
  KIRQL        Irql;
  ULONG        Round;

  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return;
  }
  E = &Dev->Vid.Eng[EngIx];
  if (E->VidRstInit == 0) {
    return;                                        /* 这个引擎的三个对象从来没有建立过 */
  }
  KeAcquireSpinLock(&E->VidRstLock, &Irql);
  InterlockedExchange(&E->VidRstStopping, 1);
  KeReleaseSpinLock(&E->VidRstLock, Irql);
  E->VidRstT0 = 0ull;
  (VOID)KeCancelTimer(&E->VidRstTimer);
  KeFlushQueuedDpcs();
  for (Round = 0ul; Round < RKG_VID_RST_WAIT_ROUNDS; Round++) {
    KeAcquireSpinLock(&E->VidRstLock, &Irql);
    if (E->VidRstQueued == 0) {
      Work = E->VidRstWork;
      E->VidRstWork = NULL;                        /* 指针先清：此后 DPC 不再排队，别的执行体也不会再用它 */
      KeReleaseSpinLock(&E->VidRstLock, Irql);
      if (Work != NULL) {
        IoUninitializeWorkItem(Work);
        ExFreePoolWithTag(Work, RKG_POOL_TAG);
      }
      break;
    }
    KeReleaseSpinLock(&E->VidRstLock, Irql);
    GpuSleepMs(1);
  }
  if (Round == RKG_VID_RST_WAIT_ROUNDS) {
    vidEngDesc[EngIx].Log->RstWorkKept(Dev, EngIx, (PVOID)E->VidRstWork);
  }
}

// 定时器到期的收尾（PASSIVE，工作项里、清队列之前）：本引擎的队首还在执行、而且确实超过了软件预算（1.2 s）时走作业
//   失败的路径——上报完成（Status = 3，RKG_VID_JOB_TIMEOUT）、置"等复位"、写一行 E。判定只看启动时刻 T0，不看 0x380 的
//   待处理位（那些位由 DPC 取走并交接，这里没有可看的窗口）。返回被收尾的作业的栅栏号；0 = 队首已经完成或没在执行，
//   不动队列。每个引擎只收尾自己的队首。
static UINT
vidJobTimeoutFail (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB *J = NULL;
  KIRQL        Irql;
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  UINT         Fence = 0u;
  ULONG        Pid = 0ul;
  ULONG64      T0 = 0ull;
  ULONG64      Us;

  /* 计时器按引擎各一份：这里只动本引擎的队列 */
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  if ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) && !IsListEmpty(&E->VidJobs)) {
    J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
    T0 = J->T0;
    Pid = J->Pid;
    if (RkgVidJobTimedOut(T0, GpuNowUs()) == 0u) {
      J = NULL;                                    /* 赶在定时器之前完成：不动队列 */
    } else {
      Fence = J->FenceId;
      RemoveEntryList(&J->Link);
      InterlockedDecrement(&E->VidQueueDepth);
      InterlockedIncrement(&E->VidReportHold);     /* 出队待报：vidJobFinish 上报之后减一 */
      InterlockedExchange(&E->VidJobBusy, 0);
    }
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  if (J == NULL) {
    return 0u;
  }
  Us = GpuNowUs() - T0;
  InterlockedIncrement(&E->VidJobFail);
  InterlockedExchange(&E->VidJobBlocked, 1);
  GpuLog('E', "vdec: job %u timed out after %llu us (budget %llu us): pid %p; reported failed, the video engine is "
         "reset before the next job", Fence, Us, RKG_VID_JOB_TIMEOUT_US, (PVOID)(ULONG_PTR)Pid);
  vidJobDump(Dev, EngIx, J, "timeout, the per-job software budget");
  /* 超时这一路径也是"复位之前的同步路径"：单元可能仍在运行（软件超时先到），读一次状态段写进结果环，再复位 */
  vidJobFinish(Dev, EngIx, J, RKG_VID_JOB_TIMEOUT, NULL, 1u, NULL);
  return Fence;
}

// 硬件超时（0x380 的 bit5）的归属读数（DISPATCH，失败行之后、写表补写之前调用）。这一档不是驱动判的：单元自己把
//   bit5 置起来结束作业，上面 vidJobTimeoutFail 的软件预算根本没到（单元看门狗按在 1.0 s 的下限，软件预算 1.2 s、TDR 2 s）。
//   要分清"驱动没等够"、"调用方没给阈值"、"核根本没起来"与"核停在这一帧里"，行里必须带三个数：启动位写完之后到读到
//   bit5 的实测 µs、reg032 的值、本引擎自
//   start device 起完成的作业数（判据 RkgVidJobTmoVerdict，读数行文与四档措辞在 video_calc.h）。
//   reg032 这一栏写两个数（RkgVidJobTmoText）：调用方的写表给的原值，与实际写进窗口的值——启动作业处对它做过下限
//   钳制（vidJobTmoClampStart），硬件按后者计数，反推核时钟也按后者。归属判定仍按调用方给的那个值：判的是"写表有没有
//   给、给得够不够"，与写进窗口的值无关。只读作业里的写表副本与本引擎的计数：不改判定、不限次（每个硬件超时一行 W）
static VOID
vidJobTmoReadout (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, uint32_t Status, uint32_t FailBits)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  uint32_t         Caller = RKG_VID_JOB_TMO_NO_THRESHOLD;
  uint32_t         Used = Caller;
  uint32_t         Have = 0u;
  uint32_t         Verdict;
  uint32_t         Mhz;
  uint64_t         Now = GpuNowUs();
  uint64_t         Elapsed = 0ull;
  CHAR             Txt[RKG_VID_JOB_TMO_TXT_MAX];
  LONG             Done = InterlockedCompareExchange(&E->VidJobDone, 0, 0);

  if ((J->Priv != NULL) && (J->Count != 0u)) {
    Have = RkgVidWtabValue(J->Priv->Entry, (uint32_t)J->Count, RKG_VID_JOB_REG_TIMEOUT, &Caller);
  }
  Used = Caller;
  if (vidJobTmoEng(vidEngDescOf(EngIx)) != FALSE) {
    (VOID)RkgVidJobTmoClamp(Caller, Have, &Used);
  }
  if ((J->T0 != 0ull) && (Now > J->T0)) {
    Elapsed = Now - J->T0;                         /* 启动时刻为 0（没写过启动位）或时钟被抢时留 0：不据此判 */
  }
  Verdict = RkgVidJobTmoVerdict(Elapsed, Caller, (uint32_t)Done);
  Mhz = RkgVidJobTmoClockMhz(Elapsed, Used);
  (VOID)RkgVidJobTmoText(Caller, Have, Used, Txt, (uint32_t)sizeof(Txt));
  /* 行首带引擎号与节点序：失败行本身不带（vidLogVdec0Fail 的行文没有这两项），而节点 1 上有两个解码核，
     `vdec: jobs:` 汇总行的 fail 只读引擎 0 的那一套，两行对不上时靠这一行分开是哪个核 */
  GpuLog('W', "vdec: engine %lu (node %u): job %u hardware timeout ownership: %llu us since the start bit (the "
         "driver's per-job budget is %llu us), 0x380 = 0x%08x, fail bits 0x%08x, reg032 (the core's own timeout "
         "threshold) %s, %u MHz implied by the two numbers, %ld job(s) completed on this engine since the start "
         "device: %s", (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), J->FenceId, Elapsed, RKG_VID_JOB_TIMEOUT_US,
         Status, FailBits, Txt, Mhz, Done, RkgVidJobTmoName(Verdict));
}

// 一次页错误的现场拷成值（调用者持节点的上报表锁，或本引擎没有别的写入者）：DPC 到上报之间进程可能销毁，指针与
//   句柄因此全部拷成值，之后不再读本引擎的字段
static VOID
vidPfSeenCopy (const RKG_VID_JOB_ENG *E, VID_PF_SEEN *S)
{
  S->Fence = E->VidPfFence;
  S->Iova = E->VidPfIova;
  S->Group = E->VidPfGroup;
  S->Kind = E->VidPfKind;
  S->Write = E->VidPfWrite;
  S->Process = E->VidPfProcess;
}

// 上报一次页错误（PASSIVE，工作项里调用）。归属的字段由 DPC 拷进本引擎的字段：DPC 到上报之间进程可能销毁，指针活不到
//   那时。调用时清队列那一步已经报过完成，这里是"先完成、后页错误"的次序。五个视频引擎同一条路径：载荷照
//   docs\video\iommu\page-faults\reference.md 填好，交给 ddi.c 的每节点上报器 RkgReportPageFaulted（节点序按
//   引擎的节点表换算，最后上报值与单调性是该节点的）。载荷里只有肇事作业的栅栏号、故障地址、读写与进程句柄；不置
//   ADAPTER_RESET_REQUIRED、ENGINE_RESET_REQUIRED 与 FATAL_HARDWARE_ERROR——本模块自己复位视频引擎，系统侧的后续动作由
//   dxgkrnl 决定。影子页表只有叶级的页表项，层级报 0。上报之后的一行按引擎取自描述（种类与读写的写法不同：VSI 的
//   三个状态位不区分种类与读写）
//   两引擎节点的推迟：肇事作业的完成还没有按序上报（先提交的作业正在另一引擎上执行、还没有结果）时，故障栅栏号
//   报不得——系统把页错误栅栏号当作该节点的完成值，先报它会使更小的栅栏号也被当作完成，之后那些作业的真实完成
//   会被单调性检查丢掉。判据是 video_mcore_calc.h 的 RkgVidMcPfReady（肇事栅栏号高于该节点最后上报值 → 推迟），
//   推迟的现场留着，由完成路径的按序上报补报（vidJobFinishMc 每报出一项完成就查一次）。单引擎节点肇事作业的完成
//   刚在清队列里报出，判据恒为真，行为与起点相同
//   "有没有现场"与"能不能取"在节点的上报表锁内一次判完（判定是 RkgVidPfTakeVerdict），拷出现场与清待上报位也在
//   同一段临界区里：先清 0 再判的写法会让 vidPfScene 在这段间隙里又置 1，或让完成路径读到 0 而漏掉补报。锁内只比较
//   与拷贝，日志与上报在放锁之后
static VOID
vidPfReport (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];
  RKG_PF_REPORT    R;
  VID_PF_SEEN      S;
  uint32_t         Node = vidJobNodeOf(Dev, EngIx);
  RKG_VID_MC_NODE *M = &Dev->Vid.McNode[Node];
  uint32_t         MasterEng;
  BOOLEAN          TwoEng;
  BOOLEAN          Raised = FALSE;
  BOOLEAN          Sent;
  uint32_t         Take;
  KIRQL            Irql;

  TwoEng = vidMcEnginesOf(Dev, Node, EngIx, &MasterEng, NULL);
  if (TwoEng != FALSE && M->Ready != 0) {
    KeAcquireSpinLock(&M->Lock, &Irql);
    vidPfSeenCopy(E, &S);                            /* 锁内拷成值：判定用它的栅栏号，取出时不再读本引擎的字段 */
    Take = RkgVidPfTakeVerdict((uint32_t)InterlockedCompareExchange(&E->VidPfPending, 0, 0), 1u,
                               (uint32_t)S.Fence,
                               (uint32_t)InterlockedCompareExchange(&Dev->Vid.Eng[MasterEng].VidLastFence, 0, 0));
    if (Take == RKG_VID_PFT_TAKE) {
      InterlockedExchange(&E->VidPfPending, 0);
    }
    KeReleaseSpinLock(&M->Lock, Irql);
    if (Take != RKG_VID_PFT_TAKE) {
      return;                                      /* 没有现场，或推迟（VidPfPending 保持 1）：由完成路径补报 */
    }
  } else {
    if (InterlockedExchange(&E->VidPfPending, 0) == 0) {
      return;
    }
    vidPfSeenCopy(E, &S);
  }
  S.Node = (UINT)Node;
  S.Reported = 0;
  RtlZeroMemory(&R, sizeof(R));
  R.FenceId = S.Fence;
  R.Va = S.Iova;
  R.Flags = (S.Write != 0ul) ? DXGK_PAGE_FAULT_WRITE : (DXGK_PAGE_FAULT_FLAGS)0;
  R.PageTableLevel = 0;
  R.ErrorCode.IsDeviceSpecificCode = 0;
  R.ErrorCode.GeneralErrorCode = DXGK_GENERAL_ERROR_PAGE_FAULT;
  R.Process = S.Process;
  Sent = RkgReportPageFaulted(Dev, S.Node, &R, NULL, &Raised);
  if (Sent != FALSE) {
    if (Raised != FALSE) {
      InterlockedIncrement(&E->VidPfFenceRaised);
    }
    S.Reported = InterlockedIncrement(&E->VidPfReported);
  }
  vidEngDescOf(EngIx)->Log->PfReport(&S, EngIx, Sent);
}

// 按物理地址读一个 4 字节表项（4 对齐、整段落在 Windows 管的物理内存里才读）。返回 TRUE = 读到。PASSIVE
//   （MmCopyMemory）。影子表页在 CPU 一侧是写合并映射，MmCopyMemory 另建一个临时映射来读；表项写入之后已经做过
//   dsb，读到的是内存里的值【推断：临时映射的缓存属性与写合并映射不同，读之前 CPU 缓存里没有这一行时读的是内存】
static BOOLEAN
vidPhysRd32 (_In_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 Pa, _Out_ ULONG *Val)
{
  const PHYSICAL_MEMORY_RANGE *R;
  MM_COPY_ADDRESS              Src;
  SIZE_T                       Got = 0;
  NTSTATUS                     St;

  *Val = 0ul;
  if ((Pa & 3ull) != 0ull) {
    return FALSE;
  }
  for (R = Ram; (R->BaseAddress.QuadPart != 0) || (R->NumberOfBytes.QuadPart != 0); R++) {
    ULONG64 Base = (ULONG64)R->BaseAddress.QuadPart;
    ULONG64 Len = (ULONG64)R->NumberOfBytes.QuadPart;

    if ((Pa >= Base) && (Pa - Base < Len) && (sizeof(*Val) <= Len - (Pa - Base))) {
      break;
    }
  }
  if ((R->BaseAddress.QuadPart == 0) && (R->NumberOfBytes.QuadPart == 0)) {
    return FALSE;                                  /* 不在物理内存表里：可能是 MMIO 或固件保留区，不读 */
  }
  RtlZeroMemory(&Src, sizeof(Src));
  Src.PhysicalAddress.QuadPart = (LONGLONG)Pa;
  St = MmCopyMemory(Val, Src, sizeof(*Val), MM_COPY_MEMORY_PHYSICAL, &Got);
  return (NT_SUCCESS(St) && (Got == sizeof(*Val))) ? TRUE : FALSE;
}

// VSI 影子表的读回诊断（AV1 的页错误）：PTA 页第 0 项 → 目录项 → 页表项 → GPU 页表的叶描述符。与第 2 版那一支的
//   区别：0x38C 的读回代替两组 DTE_ADDR 的读回；PTA 页、目录与页表项按 VSI 的编码解（RkgVidPfWalkDecodeVsi）；
//   没有读写方向位，判定不查权限位（RkgVidPfWalkJudgeVsi）。清队列清掉 AV1 正在执行的队首时同样登记扣留，进程销毁
//   时 VSI 的那一份交给扣留项、AV1 复位或下电之后才还（vmmu.c），因此本函数读回诊断时那几张页还在。读不到时按
//   "表不可读"处理。前 RKG_VID_PFW_LOG_FIRST 次写整行，之后只计数。
static VOID
vidPfWalkVsi (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG       *E = &Dev->Vid.Eng[EngIx];
  PPHYSICAL_MEMORY_RANGE Ram;
  RKG_GPU_WALK           Gw;
  RKG_VID_PF_WALK        W;
  RKG_VID_VSI_SLOT       Slot;
  ULONG64                ShadPa = E->VidPfShadPa;   /* 本作业的 VSI PTA 页物理地址 */
  ULONG64                RootPa = E->VidPfRootPa;
  ULONG64                DirPa = 0ull;
  ULONG64                PtPa = 0ull;
  ULONG64                Leaf = 0ull;
  ULONG                  Iova = E->VidPfIova;
  ULONG                  Pta = E->VidPfDte;         /* 写进 0x38C 的 PTA 页地址 */
  ULONG                  PtaRd = E->VidPfDteRd[0];  /* 故障时 0x38C 的读回 */
  ULONG                  PtaEnt = 0ul;
  ULONG                  DirEnt = 0ul;
  ULONG                  PteEnt = 0ul;
  uint32_t               DteOk;
  uint32_t               ReadOk = 1u;
  uint32_t               Verdict;
  LONG                   Nth;

  if ((KeGetCurrentIrql() != PASSIVE_LEVEL) || (InterlockedCompareExchange(&E->VidPfPending, 0, 0) == 0)) {
    return;
  }
  Nth = InterlockedIncrement(&E->VidPfWalkCount);
  if (Nth > RKG_VID_PFW_LOG_FIRST) {
    return;
  }
  RtlZeroMemory(&Gw, sizeof(Gw));
  DteOk = (Pta == PtaRd) ? 1u : 0u;
  Slot = RkgVidVsiSlot(Iova);
  Ram = MmGetPhysicalMemoryRanges();
  if (Ram == NULL) {
    ReadOk = 0u;
  } else {
    if (vidPhysRd32(Ram, ShadPa, &PtaEnt) == FALSE) {
      ReadOk = 0u;
    } else {
      DirPa = RkgVidVsiPtaPa(PtaEnt);
      if (DirPa == 0ull) {
        ReadOk = 0u;
      } else if (vidPhysRd32(Ram, DirPa + (ULONG64)Slot.Dir * 4ull, &DirEnt) == FALSE) {
        ReadOk = 0u;
      } else if ((DirEnt & RKG_VID_VSI_DTE_VALID) != 0ul) {
        PtPa = RkgVidVsiDtePa(DirEnt);
        if ((PtPa == 0ull) || (vidPhysRd32(Ram, PtPa + (ULONG64)Slot.Pte * 4ull, &PteEnt) == FALSE)) {
          ReadOk = 0u;
        }
      }
    }
    if (RootPa == 0ull) {
      ReadOk = 0u;                                 /* GPU 页表根不知道：没有可比的一边 */
    } else {
      RkgEscWalkGpuVa(Ram, RootPa, (ULONG64)Iova, &Gw);
      if ((Gw.Flags & RKG_GPU_WALK_READ_FAIL) != 0ul) {
        ReadOk = 0u;
      }
      if ((Gw.Flags & RKG_GPU_WALK_MAPPED) != 0ul) {
        Leaf = Gw.Desc[RKG_GPU_WALK_LEVELS - 1u];
      }
    }
    ExFreePool(Ram);
  }
  RkgVidPfWalkDecodeVsi(Iova, DirEnt, PteEnt, Leaf, &W);
  Verdict = RkgVidPfWalkJudgeVsi(DteOk, ReadOk, &W);
  GpuLog('E', "vdec: job %u AV1 page fault walk: addr 0x%08x; pta 0x%08x (wrote 0x%08x read 0x%08x); shadow pta[0] "
         "0x%08x -> dir %llx[%u] 0x%08x -> pt %llx[%u] 0x%08x -> pa %llx flags 0x%x; gpu root %llx levels %lu leaf "
         "%llx -> pa %llx; same page %u%s; layer: %s (n=%ld)", E->VidPfFence, Iova, Pta, Pta, PtaRd, PtaEnt, DirPa,
         W.DirIdx, DirEnt, W.PtPa, W.PteIdx, PteEnt, W.ShadPa, W.PteFlags, RootPa, Gw.Levels, Leaf, W.GpuPa, W.Same,
         (ReadOk == 0u) ? ", a table was unreadable" : "", RkgVidPfWalkName(Verdict), Nth);
}

// 页错误的读回诊断（PASSIVE，复位工作项里、清队列之前调用；docs\video\iommu\shadow-tables\design.md"出错时的
//   读回诊断"）。现场由 DPC 拷进 GPU_VIDEO：故障地址、两组 DTE_ADDR 的读回、本作业的影子目录与 GPU 页表根。这里按
//   物理地址读影子目录项、它指向的页表项与 GPU 页表在同一地址的叶描述符，解码、判定是哪一层不一致，写一行 E。
//   影子页还没有还：作业留在队首等复位，进程在这之前销毁时清队列会扣住这一份。每个页错误一行，前
//   RKG_VID_PFW_LOG_FIRST 次写整行，之后只计数。本行不含 "vdec: page fault group " 与 " failed ("：探针按这两段
//   找失败原因行，这一行不替代它们。本函数是第 2 版的那一支：引擎 0 与引擎 2（编码核 0）共用每进程那一份第 2 版
//   影子页表，读表与判定相同，行首取引擎描述的 LogWho（编码核是 "video: venc"，这不是解码节点的帧）。引擎 1 的描述
//   指向 vidPfWalkVsi（VSI 的三级表）；复位体经描述调用，不按引擎号分派。
static VOID
vidPfWalk (PGPU_DEVICE Dev, uint32_t EngIx)
{
  RKG_VID_JOB_ENG       *E = &Dev->Vid.Eng[EngIx];
  PPHYSICAL_MEMORY_RANGE Ram;
  RKG_GPU_WALK           Gw;
  RKG_VID_PF_WALK        W;
  ULONG64                ShadPa = E->VidPfShadPa;
  ULONG64                RootPa = E->VidPfRootPa;
  ULONG64                Leaf = 0ull;
  ULONG                  Iova = E->VidPfIova;
  ULONG                  Dte = E->VidPfDte;
  ULONG                  Rd0 = E->VidPfDteRd[0];
  ULONG                  Rd1 = E->VidPfDteRd[1];
  ULONG                  DirEnt = 0ul;
  ULONG                  PteEnt = 0ul;
  uint32_t               DteOk;
  uint32_t               ReadOk = 1u;
  uint32_t               Verdict;
  PCSTR                  Who = vidEngDescOf(EngIx)->LogWho;
  LONG                   Nth;

  if ((KeGetCurrentIrql() != PASSIVE_LEVEL) || (InterlockedCompareExchange(&E->VidPfPending, 0, 0) == 0)) {
    return;
  }
  Nth = InterlockedIncrement(&E->VidPfWalkCount);
  if (Nth > RKG_VID_PFW_LOG_FIRST) {
    return;
  }
  RtlZeroMemory(&Gw, sizeof(Gw));
  DteOk = RkgVidPfDteOk(Dte, Rd0, Rd1, E->VidPfGroups);
  Ram = MmGetPhysicalMemoryRanges();
  if (Ram == NULL) {
    ReadOk = 0u;
  } else {
    if (vidPhysRd32(Ram, ShadPa + (ULONG64)(Iova >> RKG_VID_SHAD_DIR_SHIFT) * 4ull, &DirEnt) == FALSE) {
      ReadOk = 0u;
    } else if ((DirEnt & RKG_VID_MMU_ENT_VALID) != 0ul) {
      ULONG64 PtPa = RkgVidMmuEntPa(DirEnt);
      ULONG   PteIdx = (Iova >> RKG_VID_SHAD_PAGE_SHIFT) & (RKG_VID_SHAD_PT_ENTRIES - 1u);

      if (vidPhysRd32(Ram, PtPa + (ULONG64)PteIdx * 4ull, &PteEnt) == FALSE) {
        ReadOk = 0u;
      }
    }
    if (RootPa == 0ull) {
      ReadOk = 0u;                                 /* GPU 页表根不知道：没有可比的一边 */
    } else {
      RkgEscWalkGpuVa(Ram, RootPa, (ULONG64)Iova, &Gw);
      if ((Gw.Flags & RKG_GPU_WALK_READ_FAIL) != 0ul) {
        ReadOk = 0u;
      }
      if ((Gw.Flags & RKG_GPU_WALK_MAPPED) != 0ul) {
        Leaf = Gw.Desc[RKG_GPU_WALK_LEVELS - 1u];
      }
    }
    ExFreePool(Ram);
  }
  RkgVidPfWalkDecode(Iova, DirEnt, PteEnt, Leaf, &W);
  Verdict = RkgVidPfWalkJudge(DteOk, ReadOk, E->VidPfWrite, &W);
  GpuLog('E', "%s job %u page fault walk: group %lu addr 0x%08x%s; dte wrote 0x%08x read 0x%08x/0x%08x; shadow dir "
         "%llx[%u] 0x%08x -> pt %llx[%u] 0x%08x -> pa %llx flags 0x%x; gpu root %llx levels %lu leaf %llx -> pa %llx; "
         "same page %u%s; layer: %s (n=%ld)", Who, E->VidPfFence, (ULONG)E->VidPfGroup, Iova,
         (E->VidPfWrite != 0ul) ? " write" : " read", Dte, Rd0, Rd1, ShadPa, W.DirIdx, DirEnt, W.PtPa,
         W.PteIdx, PteEnt, W.ShadPa, W.PteFlags, RootPa, Gw.Levels, Leaf, W.GpuPa, W.Same,
         (ReadOk == 0u) ? ", a table was unreadable" : "", RkgVidPfWalkName(Verdict), Nth);
}

// 一次页错误的现场（DISPATCH，vidJobDpcRun 的故障分支里、判出第一次故障时调用）。五个视频引擎同一条路径：核对故障地址
//   在不在影子范围内（不在时计数并写一行 W，只写第一次）；把归属与读回诊断的现场拷进本引擎的字段（复位工作项里的
//   上报与读回诊断用它们：DPC 到那时进程可能已销毁）；目录寄存器的读回在这里读（复位会改写它们）；写一行 E（对象是
//   作业与组，字段是地址、种类、读写、状态、pid、ctx、fence）；最后输出一次 VideoMmuFault 事件（上一行的结构化副本，
//   没有上下文指针：事件只带数字字段）。不写寄存器。复位与否由调用者按描述的 PfWaitEnd 决定。
static VOID
vidPfScene (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, const RKG_VID_MMU_FAULT *F, uint32_t Group,
            uint32_t Status)
{
  RKG_VID_JOB_ENG        *E = &Dev->Vid.Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  RKG_ETW_VID_MMU_FLT     Etm;
  RKG_VID_MC_NODE        *M;
  uint32_t                Node;
  uint32_t                DropFence = 0u;
  uint32_t                PfStatus;
  BOOLEAN                 Locked;
  BOOLEAN                 Dropped = FALSE;
  KIRQL                   Irql = PASSIVE_LEVEL;

  if (RkgVidPfShouldMap((uint64_t)F->Iova, S->ResvStart, S->ResvSize) == 0u) {
    InterlockedIncrement(&E->VidPfRange);          /* 本应没有映射：越界的地址，或者影子页表没覆盖到 */
    if (InterlockedCompareExchange(&E->VidPfRangeShown, 1, 0) == 0) {
      /* 带行缓冲替换标志的作业落在本核的 SRAM 窗口跨度里：写一行说明是哪个窗口、末尾在哪里。地址不小于窗口的末尾
         时是行缓冲越过了本核 SRAM 的末尾（固定表的大小），小于时是窗口的某一页没有映射（影子的页数或清除的上界）；
         行缓冲越界先遇到没有映射的空洞，写不进另一个核的 SRAM。上报与复位不变 */
      if ((S->Rcb != 0u) && (D->Rcb != NULL) && (RkgVidRcbInWin(D->Rcb, (uint64_t)F->Iova) != 0u)) {
        GpuLog('W', "vdec: job %u: page fault addr 0x%08x is in the %s SRAM row buffer window (iova %llx, %llu bytes, "
               "ends at 0x%llx): at or above the end of this core's SRAM the row buffer ran past it, below it a window "
               "page is not mapped; reported as a page fault", S->FenceId, F->Iova, D->Rcb->Name, D->Rcb->Iova, D->Rcb->Size,
               D->Rcb->Iova + D->Rcb->Size);
      } else {
        D->Log->PfRange(Dev, EngIx, F, S->ResvStart, S->ResvSize);
      }
    }
  }
  /* 先到先留：本引擎已经有一份现场等着上报时不覆写它——上报给系统的那一份是第一次的（故障地址、种类与读写都由它
     决定）。两引擎节点上等着的那一份可能正推迟着（节点的上报次序还没轮到它），它与这一次的现场之间靠节点的上报表锁
     分开：vidPfReport 在同一把锁里判"取不取"并清待上报位，两边因此不会一个清 0、一个又置 1。单引擎节点没有别的引擎
     与上报次序，不取锁，只加这一判 */
  Node = vidJobNodeOf(Dev, EngIx);
  M = &Dev->Vid.McNode[Node];
  Locked = ((vidMcEnginesOf(Dev, Node, EngIx, NULL, NULL) != FALSE) && (M->Ready != 0)) ? TRUE : FALSE;
  if (Locked != FALSE) {
    KeAcquireSpinLock(&M->Lock, &Irql);
  }
  if (InterlockedCompareExchange(&E->VidPfPending, 0, 0) != 0) {
    Dropped = TRUE;                                /* 放锁之后计数并写行：锁内不写日志 */
    DropFence = E->VidPfFence;
  } else {
    E->VidPfIova = F->Iova;
    E->VidPfGroup = Group;
    E->VidPfKind = F->Kind;
    E->VidPfWrite = F->Write;
    E->VidPfFence = S->FenceId;
    E->VidPfPid = S->Pid;
    E->VidPfCtx = S->Ctx;
    E->VidPfProcess = S->HProcess;
    E->VidPfShadPa = S->ShadPa;
    E->VidPfRootPa = S->RootPa;
    InterlockedExchange(&E->VidPfPending, 1);
  }
  if (Locked != FALSE) {
    KeReleaseSpinLock(&M->Lock, Irql);
  }
  if (Dropped != FALSE) {
    /* 同一原因只写第一次：被丢的一份只计数。写行用的两个数在锁内拷出（此刻这两个字段可能已经属于下一份） */
    if (InterlockedIncrement(&E->VidPfDropped) == 1) {
      GpuLog('W', "%s job %u page fault addr 0x%08x dropped: the page fault of job %u is still waiting to be reported "
             "(the first scene is kept, later ones are only counted)", D->LogWho, S->FenceId, F->Iova, DropFence);
    }
    return;
  }
  D->PfDirRead(Dev, D, S->ShadPa, E);
  PfStatus = D->PfStatus(Dev, Group, F);
  D->Log->PfScene(Dev, S, F, Group, Status, PfStatus);
  RkgEtwVidMmuFaultFill(Group, (uint32_t)F->Iova, F->Write, PfStatus, S->Pid, (uint32_t)S->FenceId, &Etm);
  RkgEtwVideoMmuFault(&Etm);
}

// 复位开始与复位完成两行要的 IOMMU 读数：描述里有读数函数时按它读（vdec0 与编码核 0 的两组），没有时（AV1 的 VSI）
//   全填 0xFFFFFFFF，与"未读到"同一个标记
static VOID
vidRstMmuSnap (PGPU_DEVICE Dev, const RKG_VID_ENG_DESC *D, VID_MMU_SNAP *S)
{
  RtlFillMemory(S, sizeof(*S), 0xFF);
  if (D->MmuSnap != NULL) {
    D->MmuSnap(Dev, S);
  }
}

// 复位体（五个视频引擎同一份）：按 RkgVidRstActionsEng 给的清单走一遍，按引擎不同的部分取引擎描述。调用者持 CtlLock
//   （整卡复位那一条不持，它用 Tdr.Active 与 HwGate 独占挡住别的入口），并且已经过了本引擎 VidResetRun 的互斥。
//   1 停队列：超时的那一个先按超时收尾（上报完成、写一行 E）；清队列的范围按原因（RkgVidRstKeepQueued）：超时、
//     页错误、错误位与进程销毁只清正在执行或已判故障的队首，排着的作业留下（它们没有启动过）；系统的单引擎复位、整卡
//     复位与慢复位整队清，从队首起连续的那一段按失败上报完成。被中止的作业因此按队列次序报出，页错误的上报排在这些
//     完成之后（先完成、后页错误）。页错误的读回诊断排在清队列之前：作业还在队首，它的影子页还没有还。
//   2 单元复位（描述的 UnitReset）；3 补写屏蔽（描述的 MaskOn，没有时跳过；补写失败只影响下一轮的页错误上报，写一行
//     E 之后继续）；4 还本引擎扣住的影子页表（单元已经停下；共用同一份影子的别的引擎还扣着时由它最后归还，见
//     vidshadhold.h）；5 先清"复位待处理"、再放开"等复位"（反过来的话，整卡复位期间落在两者之间的提交会走延迟完成
//     并把"等复位"重新置起来，而复位已经走过这一步）；放开的条件是队列确实没有在执行的作业、队首不带"已判故障"；
//     6 推队列：第 1 步留下的作业与复位期间到达的作业按序启动。第 3、4、6 步与放开"等复位"只在单元复位成功之后做。
//   单元复位失败：节点停住，不再启动任何作业；不论原因，把队列里剩下的作业（RkgVidRstFailPurgeRest）整队清、按失败
//   补报完成；不还扣住的影子页表、不清"等复位"。描述的 FailBreaks 为真时（vdec0）
//   把单元标为失效，否则由单元复位自己按失败的种类决定（表页分配失败与"能否访问"判定不通过不标失效：那是主机资源或
//   电源状态的问题，下一次上电或复位重试）。返回 STATUS_SUCCESS 或 STATUS_IO_DEVICE_ERROR。
static NTSTATUS
vidRecoverRun (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why, PULONG LastAborted)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  RKG_VID_JOB_ENG        *E = &Dev->Vid.Eng[EngIx];
  RKG_VID_RST_RUN         Actions;
  VID_MMU_SNAP            Mmu;
  NTSTATUS                St = STATUS_SUCCESS;
  ULONG                   Aborted = 0ul;
  ULONG                   LastFence = 0ul;
  ULONG                   Node = (ULONG)vidJobNodeOf(Dev, EngIx);
  PCSTR                   WhyName;
  uint32_t                N;
  uint32_t                I;
  uint32_t                Pf;
  uint32_t                RawFault;            /* 不上报页错误时原始中断状态里的故障位（只进复位开始一行） */
  uint32_t                KeepQueued = RkgVidRstKeepQueued(Why);   /* 1 = 第 1 步只清队首，排着的作业留下 */
  BOOLEAN                 Ok = FALSE;          /* 单元复位还没跑：只有它成功才算这一次复位成功 */

  if (LastAborted != NULL) {
    *LastAborted = 0ul;
  }
  if (D == NULL) {
    return STATUS_IO_DEVICE_ERROR;               /* 越界的引擎号：没有单元可复位 */
  }
  WhyName = D->RstWhyName(Why);
  N = RkgVidRstActionsEng(EngIx, Why, &Actions);
  /* 页错误那一档要报；本引擎还有一次页错误的现场等着上报时也要报（RkgVidRstPf）。必须在清队列之前取：vidPfReport
     会清掉 VidPfPending */
  Pf = RkgVidRstPf(Why, (uint32_t)InterlockedCompareExchange(&E->VidPfPending, 0, 0));
  InterlockedIncrement(&E->VidRecover);
  InterlockedExchange(&E->VidAbortLast, 0);        /* 这一轮的中止从 0 数起：上一次复位留下的栅栏号不算 */
  vidRstDisarm(Dev, EngIx);                        /* 复位之后重新计时：这一次的超时已经用掉 */
  /* 复位之前的 IOMMU 读数：与复位完成一行的读数对照，看复位有没有把页错误或停顿状态清掉 */
  vidRstMmuSnap(Dev, D, &Mmu);
  /* 不上报页错误、而原始中断状态里有故障位：IOMMU 记下了故障，屏蔽没有打开、中断服务没有收到。行里写出这几位
     代替 "no page fault to report"，不计入页错误次数（页错误只经中断服务计一次） */
  RawFault = (D->MmuSnap != NULL) ? RkgVidRstRawFault(Pf, Mmu.Raw, RKG_VID_MMU_GROUPS) : 0u;
  if (RawFault != 0u) {
    GpuLog('W', "%s (%s): %u step(s), the iommu raw status has fault bits 0x%08x that no interrupt reported (masked, "
           "not counted); before: iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x "
           "fault addr 0x%08x/0x%08x", D->RstLine, WhyName, N, RawFault,
           Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Iova[0], Mmu.Iova[1]);
  } else if (D->MmuSnap != NULL) {
    GpuLog('W', "%s (%s): %u step(s), %s; before: iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x "
           "fault addr 0x%08x/0x%08x", D->RstLine, WhyName, N,
           (Pf != 0u) ? "the page fault is reported after the completions" : "no page fault to report",
           Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], Mmu.Iova[0], Mmu.Iova[1]);
  } else {
    GpuLog('W', "%s (%s): %u step(s), %s; the unit reset follows the queue purge", D->RstLine, WhyName, N,
           (Pf != 0u) ? "the page fault is reported after the completions" : "no page fault to report");
  }
  if (Pf != 0u) {
    D->PfWalk(Dev, EngIx);
  }
  for (I = 0u; I < N; I++) {
    switch (Actions.Act[I]) {
    case RKG_VID_RST_ACT_QUEUE:
      if (Why == RKG_VID_RST_WHY_TIMEOUT) {
        LastFence = vidJobTimeoutFail(Dev, EngIx);
        if (LastFence != 0ul) {
          Aborted = 1ul;
        }
      }
      /* 清队列的范围按原因（RkgVidRstKeepQueued）：驱动自己因一个作业排的复位只清正在执行或已判故障的队首，排着的
         作业留下、复位成功之后由第 6 步启动；系统的单引擎复位、整卡复位与慢复位整队清。两种范围下正在写寄存器的那一次
         启动都在范围里（它一定是队首），清队列等它写完才摘作业，因此返回时队列里不会留下在执行的作业 */
      if (KeepQueued == 0u) {
        Aborted += vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, FALSE, D->RstPurgeWhy(Why), NULL);
      } else {
        Aborted += vidJobPurgeSel(Dev, EngIx, 0ul, TRUE, TRUE, FALSE, D->RstPurgeWhy(Why), NULL);
      }
      if (Aborted != 0ul) {
        InterlockedExchangeAdd(&E->VidJobAborted, (LONG)Aborted);
        if (InterlockedCompareExchange(&E->VidAbortLast, 0, 0) != 0) {
          LastFence = (ULONG)InterlockedCompareExchange(&E->VidAbortLast, 0, 0);
        }
      }
      if (Pf != 0u) {
        vidPfReport(Dev, EngIx);
      }
      if (LastAborted != NULL) {
        *LastAborted = LastFence;
      }
      break;
    case RKG_VID_RST_ACT_UNIT:
      St = D->UnitReset(Dev, E);
      Ok = (BOOLEAN)NT_SUCCESS(St);
      break;
    case RKG_VID_RST_ACT_MASK:
      if ((Ok != FALSE) && (D->MaskOn != NULL) && !NT_SUCCESS(D->MaskOn(Dev))) {
        GpuLog('E', "%s (%s): the interrupt mask of the paging groups could not be written back after the reset: page "
               "faults may not be reported until the next power on", D->RstLine, WhyName);
      }
      break;
    case RKG_VID_RST_ACT_SHAD:
      if (Ok != FALSE) {
        RkgVidShadReleaseHeldEng(Dev, (ULONG)EngIx);   /* 没有扣留时是空操作 */
      }
      break;
    case RKG_VID_RST_ACT_UNBLOCK:
      if (Ok == FALSE) {
        /* 单元复位失败：先置"等复位"再清"复位待处理"。第 1 步留下的作业还在队列里，超时（队首赶在工作项之前完成）与
           没有在飞作业的页错误两档此刻"等复位"可能为 0，先清"复位待处理"会让这一段里的推队列把它们启动到没有复位
           成功的单元上；失败分支随后照旧置 1，并把留下的作业按失败补报 */
        InterlockedExchange(&E->VidJobBlocked, 1);
      }
      InterlockedExchange(&E->VidResetAsk, 0);
      if (Ok != FALSE) {
        if (vidJobQueueClear(Dev, EngIx) != FALSE) {
          InterlockedExchange(&E->VidJobBlocked, 0);
        } else {
          GpuLog('W', "%s (%s): the queue is not clear (a job is in flight, or the faulted job is still at the head): "
                 "the waiting-for-reset flag stays set, no job starts until the next reset or power cycle", D->RstLine,
                 WhyName);
        }
      }
      break;
    default:                                       /* RKG_VID_RST_ACT_PUMP */
      if (Ok != FALSE) {
        RkgVidJobResume(Dev, EngIx);
      }
      break;
    }
  }
  if (Ok == FALSE) {
    if (RkgVidRstFailPurgeRest(0u) != 0u) {
      /* 复位失败之后引擎不可用、节点随即停住：队列里剩下的作业（第 1 步留下的，以及复位期间留队的，整队清的复位
         同样会有后者）再也不会启动，必须带错完成——整队清，按失败补报，不报的话进程的等待永不结束。
         "等复位"不在这里清，下面照旧置 1 */
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, FALSE, D->RstPurgeWhy(Why), NULL);
    }
    InterlockedIncrement(&E->VidRecoverFail);
    InterlockedExchange(&E->VidJobBlocked, 1);
    if ((D->FailBreaks != FALSE) && (vidEngBroken(Dev, EngIx) == FALSE)) {
      vidEngMarkBroken(Dev, D);
    }
    if (vidEngBroken(Dev, EngIx) != FALSE) {
      GpuLog('E', "%s (%s) failed: the unit is marked broken until the device restarts (node %u stays stopped; the other "
             "video units are not affected)", D->RstLine, WhyName, Node);
    } else {
      GpuLog('E', "%s (%s) failed 0x%08x: node %u stays stopped (the unit is not marked broken; the next power cycle "
             "retries; the other video units are not affected)", D->RstLine, WhyName, St, Node);
    }
    return STATUS_IO_DEVICE_ERROR;
  }
  /* 复位之后的读数：两组 STATUS 的 bit0 为 1、bit1 与 bit2 为 0 即分页已打开、没有页错误与停顿。中断计数是驱动
     加载以来的累计，与上一次复位完成一行对照可知这一段里 IOMMU 报了多少次页错误（ISR 在页错误时屏蔽该组、不发
     "页错误已处理"，一次故障只报一次） */
  vidRstMmuSnap(Dev, D, &Mmu);
  {
    const ULONG *Isr = (const ULONG *)((const UCHAR *)&Dev->Vid + D->IsrOff);

    if (D->MmuSnap != NULL) {
      /* 页错误计数按本单元实有的 IOMMU 组数读（RkgVidRstPfCounts）：一组的单元把计数当两组读会读出数组之外相邻
         成员的值。完成行的前半段（中止的作业数、软硬复位、两组 STATUS 与屏蔽）两组与一组相同，页错误计数只按实有
         的组写：一组写 group 0，两组写 group 0 与 group 1 */
      uint32_t Pfc[RKG_VID_MMU_GROUPS][2];

      RkgVidRstPfCounts((const uint32_t *)((const UCHAR *)&Dev->Vid + D->MmuCountOff), D->MmuGroups, Pfc);
      if (D->MmuGroups <= 1u) {
        GpuLog('I', "%s (%s) done: %lu job(s) aborted (last fence %u), soft %ld hard %ld, node %u resumes; after: "
               "iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x; irq isr %lu, page fault read/write "
               "group 0 %lu/%lu", D->RstLine, WhyName, Aborted, LastFence, E->VidRecoverSoft, E->VidRecoverHard,
               Node, Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1], *Isr,
               (ULONG)Pfc[0][0], (ULONG)Pfc[0][1]);
      } else {
        GpuLog('I', "%s (%s) done: %lu job(s) aborted (last fence %u), soft %ld hard %ld, node %u resumes; after: "
               "iommu status 0x%08x/0x%08x raw 0x%08x/0x%08x mask 0x%08x/0x%08x; irq isr %lu, page fault read/write "
               "group 0 %lu/%lu group 1 %lu/%lu", D->RstLine, WhyName, Aborted, LastFence, E->VidRecoverSoft,
               E->VidRecoverHard, Node, Mmu.Status[0], Mmu.Status[1], Mmu.Raw[0], Mmu.Raw[1], Mmu.Mask[0], Mmu.Mask[1],
               *Isr, (ULONG)Pfc[0][0], (ULONG)Pfc[0][1], (ULONG)Pfc[1][0], (ULONG)Pfc[1][1]);
      }
    } else {
      GpuLog('I', "%s (%s) done: %lu job(s) aborted (last fence %u), soft %ld hard %ld, node %u resumes; irq isr %lu",
             D->RstLine, WhyName, Aborted, LastFence, E->VidRecoverSoft, E->VidRecoverHard, Node, *Isr);
    }
  }
  {
    /* VideoEngineReset 事件：上一行完成日志的结构化副本。同一位置（复位成功之后）、同一 IRQL（PASSIVE）、同一组取值
       （软复位与硬复位的累计次数、复位之后两组 STATUS；AV1 没有两组，填"未读到"的 0xFFFFFFFF）；字段由 etw.h 的纯函数填 */
    RKG_ETW_VID_RST Etr;

    RkgEtwVidEngineResetFill(Node, (uint32_t)E->VidRecoverSoft, (uint32_t)E->VidRecoverHard, Mmu.Status[0],
                             Mmu.Status[1], &Etr);
    RkgEtwVideoEngineReset(&Etr);
  }
  RkgVidJobsLog(Dev);                              /* 诊断汇总行：与下电链完成那一行同一份行文 */
  return STATUS_SUCCESS;
}

// 复位体的互斥（按引擎）：本引擎的工作项、单引擎复位、整卡复位与慢复位四条路都会到这里，同一时间只能有一条动这个
//   引擎的寄存器。已有复位在跑时新的请求并进那一次（记一行 W 并计数），不改动作。每个引擎的 VidResetRun 各一份：
//   一个引擎复位期间别的引擎照常接作业。互斥是必要的：系统只保证 DxgkDdiResetFromTimeout 不与别的 DDI 并发，
//   驱动自己排的工作项不在这一保证之内 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/
//   thread-synchronization-and-tdr.md:21、:24]。
static NTSTATUS
vidRecoverGated (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Why, PULONG LastAborted)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  RKG_VID_JOB_ENG        *E = &Dev->Vid.Eng[EngIx];
  NTSTATUS                St;

  if (LastAborted != NULL) {
    *LastAborted = 0ul;
  }
  if (D == NULL) {
    return STATUS_SUCCESS;
  }
  if (InterlockedCompareExchange(&E->VidResetRun, 1, 0) != 0) {
    InterlockedIncrement(&E->VidRecoverBusy);
    GpuLog('W', "%s (%s): a reset of this unit is already running (node %u): the new request is merged into it", D->RstLine,
           D->RstWhyName(Why), (ULONG)vidJobNodeOf(Dev, EngIx));
    return STATUS_SUCCESS;
  }
  /* 从这一刻起提交侧与引擎状态都按"复位进行中"处理。四条入口都经由这里，因此每一次复位都在这里置一次；
     vidRstRequest 排进工作项时也置（覆盖 DPC 到工作项开始之间那一段）。复位体的第 5 步清 0。提交入口不取 CtlLock
     （ddi.c 直接调），所以"复位持 CtlLock 期间启动被挡住"并不成立——挡住启动的是这个标志与"等复位"，不是锁。 */
  InterlockedExchange(&E->VidResetAsk, 1);
  St = vidRecoverRun(Dev, EngIx, Why, LastAborted);
  InterlockedExchange(&E->VidRstLastFail, NT_SUCCESS(St) ? 0 : 1);
  InterlockedExchange(&E->VidResetRun, 0);
  return St;
}

// 下电链的"停单元"一段（vdec0、AV1、编码核 0、vdec1 与编码核 1 五个单元同一份；video_hw.c、video_av1_hw.c、
//   video_venc_hw.c、video_vdec1_hw.c 的下电链在关闭分页之前调用，PASSIVE，持 CtlLock）。主线 IOMMU 驱动只在主设备挂起之后才关分页 [参考: ext-src/linux-mainline-video/drivers/
//   iommu/rockchip-iommu.c:1168][参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:1331-1338]，厂商
//   驱动在作业结束之后才按需复位单元并下电，作业的映射在这之后才释放 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/
//   video/rockchip/mpp/mpp_common.c:2025-2031][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/
//   mpp_common.c:2061-2071]。次序：
//   1 清本引擎的整队（等"正在写寄存器的那一次启动"写完，被中止的作业按失败上报完成，清"等复位"）；
//   2 清掉了已经启动、还没报完成的队首，或本引擎还有扣留（进程销毁清掉了队首，排的那一次复位因下电而没有执行）时，
//     先做本引擎的单元复位（引擎描述的 UnitReset）：单元可能还在执行那个作业，此时关闭分页，它的访存就不再经过
//     影子页表；没有这两种情形时不复位。
//   返回 RKG_VID_DOWN_IDLE 或 _RESET：调用者关闭分页，成功之后调 RkgVidShadReleaseHeldEng 还本引擎的扣留。
//   返回 RKG_VID_DOWN_FAIL：单元复位失败，单元可能仍在访存——调用者不关闭分页、不下电、不还扣留（描述的 FailBreaks
//   为真时这里标失效，否则由单元复位自己按失败的种类决定）。
ULONG
RkgVidEngPowerDownStop (PGPU_DEVICE Dev, ULONG EngIx, PCSTR Why)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf((uint32_t)EngIx);
  RKG_VID_JOB_ENG        *E;
  BOOLEAN                 Busy = FALSE;
  BOOLEAN                 Held;
  ULONG                   Plan;
  ULONG                   Purged = 0ul;
  uint32_t                Switching;
  uint32_t                BusyNow;
  uint32_t                Purge = RKG_VID_RTPM_DS_PURGE;
  NTSTATUS                St;

  if (D == NULL) {
    return RKG_VID_DOWN_IDLE;
  }
  E = &Dev->Vid.Eng[EngIx];
  Held = RkgVidShadHeldOn(Dev, EngIx);
  /* 运行时电源的切换期间（"切换进行中"为真，本函数在持 CtlLock 的链里被调用）不清本引擎的队列：队列里只有 F1 判定
     之后到达、未启动的作业，它们要跨过这一次下电。VidJobBusy 应为 0；不为 0 说明判定与启动之间
     有漏洞，退回现有的清队列并写一行 E。VideoRtpm 为 0 时这一支与起点逐笔相同 */
  Switching = (InterlockedCompareExchange(&Dev->Vid.RtpmSwitching, 0, 0) != 0) ? 1u : 0u;
  if (Switching != 0u) {
    BusyNow = (InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) ? 1u : 0u;
    Plan = RkgVidRtpmDownStop(1u, BusyNow, (Held != FALSE) ? 1u : 0u, &Purge);
    if (BusyNow != 0u) {
      GpuLog('E', "%s: engine %lu (node %u): a job was in flight while the node was being powered off for runtime power "
             "(the judgment and the start of a job race): the queue is cleared and the job is reported failed", Why,
             EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx));
    }
    if (Purge != RKG_VID_RTPM_DS_KEEP) {
      Purged = vidJobPurgeRun(Dev, (uint32_t)EngIx, 0ull, TRUE, TRUE, Why, &Busy);
    }
  } else {
    Purged = vidJobPurgeRun(Dev, (uint32_t)EngIx, 0ull, TRUE, TRUE, Why, &Busy);
    Plan = RkgVidRtpmDownStop(0u, (Busy != FALSE) ? 1u : 0u, (Held != FALSE) ? 1u : 0u, &Purge);
  }
  if (Plan == RKG_VID_DOWN_IDLE) {
    return RKG_VID_DOWN_IDLE;
  }
  GpuLog('W', "%s: engine %lu (node %u): %s; the unit is reset before its paging is closed (%lu job(s) purged)", Why,
         EngIx, (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx),
         (Busy != FALSE) ? "the running job was purged" : "a purged job's shadow page table is still held", Purged);
  St = D->UnitReset(Dev, E);
  if (NT_SUCCESS(St)) {
    return RKG_VID_DOWN_RESET;
  }
  InterlockedIncrement(&E->VidRecoverFail);
  InterlockedExchange(&E->VidJobBlocked, 1);
  if ((D->FailBreaks != FALSE) && (vidEngBroken(Dev, (uint32_t)EngIx) == FALSE)) {
    vidEngMarkBroken(Dev, D);
  }
  GpuLog('E', "%s: engine %lu (node %u): the unit reset before closing the paging failed 0x%08x: the paging stays open, "
         "the unit stays powered and its held shadow page tables are kept until the device restarts", Why, EngIx,
         (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx), St);
  return RKG_VID_DOWN_FAIL;
}

// 系统要求的节点复位（ddi.c 的 RkgErRunReset 在节点表里有单元的节点上调用）。恒返回 STATUS_SUCCESS：返回失败会让系统做
//   整卡恢复，而视频是可选功能；复位本身失败时把该引擎标为失效，它的节点不再启动作业。按引擎取"在运行"标志、停止中
//   标志与 VidResetAsk：每个引擎各一份。整卡复位进行中时直接返回成功（那一条自己按引擎复位各单元）。
//   两引擎节点（vdec1 在运行）按节点复位它的全部引擎：视频节点在系统看来是一个节点（引擎序 0），它的两个核各有队列，
//   只复位主引擎会让第二引擎的作业留在一个已经停下、却已被系统认为复位过的节点上。两个引擎按引擎号小的先依次复位
//   （各自的窗口、复位线与 IOMMU 互不依赖），每个引擎的复位体与起点相同；不在运行的那个只清队列、按失败上报（单元
//   写不了寄存器）。单引擎节点与起点逐笔相同。
//   LastAborted（见 RkgVidMcAbortFence）：各引擎在这一次复位里最后中止的栅栏号与节点最后上报完成值的最大。系统在它小于该节点的
//   最后完成值或大于最后提交值时判 0x119（子类型 0xA）；没有中止的作业时应回最后完成值
//   （[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md:88-96]）。
NTSTATUS
RkgVidRecoverEngine (PGPU_DEVICE Dev, ULONG EngIx, ULONG Why, PULONG LastAborted)
{
  RKG_VID_JOB_ENG *E;
  RKG_VID_JOB_ENG *Ei;
  uint32_t     Eng[2];
  uint32_t     N;
  uint32_t     I;
  uint32_t     Abort[2] = { 0u, 0u };
  uint32_t     Master;
  ULONG        Node;
  ULONG        Aborted = 0ul;

  if (LastAborted != NULL) {
    *LastAborted = 0ul;
  }
  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return STATUS_SUCCESS;
  }
  E = &Dev->Vid.Eng[EngIx];
  Node = (ULONG)vidJobNodeOf(Dev, (uint32_t)EngIx);
  /* 节点最后上报的完成值存在主引擎的 VidLastFence（ddi.c 的 RkgReportLastOf 按节点表取主引擎）。调用者给的是主引擎，
     这里仍按节点表取一次：两引擎节点的引擎集合以主引擎为首，按引擎号排序时主引擎也一定在前 */
  Master = RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), Node);
  if (Master >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    Master = (uint32_t)EngIx;
  }
  N = RkgVidMcNodeResetEngines(RkgVidNodeEngines(RkgVidNodeTableGet(Dev), Node), (uint32_t)EngIx, Eng);
  /* 本次复位的中止从 0 数起：上一次复位、进程销毁或下电的清队列留下的栅栏号不算。不清时，这一次没有执行复位体的引擎
     （整卡复位进行中、不在运行而队列为空）会把早已过期的旧值带进 LastAbortedFenceId；栅栏号回绕之后旧值在序上早于
     最后完成值，系统判 0x119 */
  for (I = 0u; I < N; I++) {
    InterlockedExchange(&Dev->Vid.Eng[Eng[I]].VidAbortLast, 0);
  }
  if (N == 1u) {
    /* 单引擎节点：起点的路径逐字不变（先看本引擎是否建立过、在运行、没在下电，取得 CtlLock 之后重查） */
    if ((E->VidRstInit != 0) && (vidEngRunning(Dev, (uint32_t)EngIx) != FALSE) && (E->VidRstStopping == 0)) {
      if ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) {
        /* 整卡复位进行中：它自己会清队列并复位单元，两条路同时动寄存器没有意义 */
        GpuLog('W', "vdec: ResetEngine node %u while an adapter reset is active: the adapter reset owns the video unit",
               Node);
      } else {
        RkgLockAcquire(&Dev->CtlLock);
        if ((vidEngRunning(Dev, (uint32_t)EngIx) != FALSE) && (E->VidRstStopping == 0)) {
          (VOID)vidRecoverGated(Dev, (uint32_t)EngIx, Why, NULL);
        }
        RkgLockRelease(&Dev->CtlLock);
      }
    }
  } else if ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) {
    GpuLog('W', "vdec: ResetEngine node %u while an adapter reset is active: the adapter reset owns the video units",
           Node);
  } else {
    RkgLockAcquire(&Dev->CtlLock);
    GpuLog('W', "vdec: ResetEngine node %u: engine %u and engine %u are reset in turn (system request)", Node, Eng[0],
           Eng[1]);
    for (I = 0u; I < N; I++) {
      Ei = &Dev->Vid.Eng[Eng[I]];
      if (vidEngRunning(Dev, Eng[I]) != FALSE) {
        vidRstEnsure(Dev, Eng[I]);               /* 兜底：计时器与工作项已由各单元的上电链建立，没有建立时在这里补建 */
      }
      if ((Ei->VidRstInit != 0) && (vidEngRunning(Dev, Eng[I]) != FALSE) && (Ei->VidRstStopping == 0)) {
        (VOID)vidRecoverGated(Dev, Eng[I], Why, NULL);
      } else {
        /* 不在运行、正在下电或计时器还没建立：只清它的整队（作业已经没有可能完成），不写寄存器。
           ClearBlocked 为真与整卡复位的"单元不在运行"一支同一做法 */
        (VOID)vidJobPurgeRun(Dev, Eng[I], 0ull, TRUE, TRUE, "system reset (the unit was not running)", NULL);
      }
    }
    RkgLockRelease(&Dev->CtlLock);
  }
  /* 两个引擎在这一次复位里最后中止的栅栏号（入口已清 0，没有中止时为 0、不参与），与节点最后上报的完成值按回绕比较
     取最大 */
  Abort[0] = (uint32_t)InterlockedCompareExchange(&Dev->Vid.Eng[Eng[0]].VidAbortLast, 0, 0);
  if (N == 2u) {
    Abort[1] = (uint32_t)InterlockedCompareExchange(&Dev->Vid.Eng[Eng[1]].VidAbortLast, 0, 0);
  }
  Aborted = (ULONG)RkgVidMcAbortFence(Abort[0], Abort[1],
                                      (uint32_t)InterlockedCompareExchange(&Dev->Vid.Eng[Master].VidLastFence, 0, 0));
  if (LastAborted != NULL) {
    *LastAborted = Aborted;
  }
  return STATUS_SUCCESS;
}

// 整卡复位（ResetFromTimeout 的 ①～④ 之后），按引擎循环：先撤本引擎的计时器；单元在运行时走它自己的复位体
//   （vidRecoverGated，原因 RKG_VID_RST_WHY_ADAPTER：停本引擎的队列、复位本单元、清"等复位"），与单引擎复位是同一个
//   复位体、经同一个 VidResetRun 互斥——本引擎的复位工作项若已经越过 Tdr.Active 的检查正在复位，这一次并进那一次，
//   两条路不会同时写同一个单元；单元不在运行时只清它的队列（作业已经没有可能完成，一并清掉）。扣住的影子页表不在
//   这里还：单元不在运行可能是下电链关闭分页失败之后，那时单元仍可能在按它访存（还页只在复位成功或关闭分页之后）。
//   五个视频引擎互不依赖：vdec0 不在运行时编码核 0 照样复位。不取 CtlLock：整卡复位已经持有 HwGate 独占，再取 CtlLock
//   会与慢复位的次序（CtlLock → HwGate）反序；工作项与 ResetEngine 两条路在整卡复位期间都自行退出（前者取得 CtlLock
//   之后重查"停止中""在运行"与 Tdr.Active，后者看 Tdr.Active）。
//   每个引擎先把 VidRstLastFail 清 0：之后它只记本次窗口里复位体的结果（并进的那一次由正在跑的复位体写），
//   RkgVidTdrRestart 按它决定放不放开"等复位"。
VOID
RkgVidTdrReset (PGPU_DEVICE Dev)
{
  uint32_t EngIx;
  ULONG    Round;

  /* 运行时电源的节点切换与整卡复位互斥（video_rtpm.c 的 vidRtpmBeginSwitch 是另一边）：Tdr.Active 已在
     RkgDxgkResetFromTimeout 里置起，这里每 1 ms 读一次"切换中"，等它归 0 再碰视频单元。等不到时写一行 E 照常继续
     （一次切换最长是一条链）。工作项取 CtlLock 之后才调链，本函数不取 CtlLock，两边不互相等；链不取 HwGate，
     本函数手里的 HwGate 独占不会与它相撞 */
  for (Round = 0ul; Round < RKG_VID_RST_RTPM_ROUNDS; Round++) {
    if (InterlockedCompareExchange(&Dev->Vid.RtpmSwitching, 0, 0) == 0) {
      break;
    }
    GpuSleepMs(1);
  }
  if (Round == RKG_VID_RST_RTPM_ROUNDS) {
    GpuLog('E', "vdec: adapter reset: a runtime power switch (component %ld) did not finish in %lu ms; the reset "
           "continues and the unit may be written by both paths", (LONG)Dev->Vid.RtpmSwitchComp,
           (ULONG)RKG_VID_RST_RTPM_ROUNDS);
  }

  for (EngIx = 0u; EngIx < (uint32_t)RKG_VID_ENGINE_COUNT; EngIx++) {
    vidRstDisarm(Dev, EngIx);
    InterlockedExchange(&Dev->Vid.Eng[EngIx].VidRstLastFail, 0);
    if (RkgVidAdapterPlan((Dev->Vid.Eng[EngIx].VidRstInit != 0) ? 1u : 0u,
                          (vidEngRunning(Dev, EngIx) != FALSE) ? 1u : 0u) == RKG_VID_ADAPTER_RECOVER) {
      (VOID)vidRecoverGated(Dev, EngIx, RKG_VID_RST_WHY_ADAPTER, NULL);
    } else {
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, TRUE, "adapter reset (the unit was not running)", NULL);
    }
  }
}

// 整卡复位的第二条入口（RestartFromTimeout），按引擎循环：窗口期间登记下来的延迟完成按序报掉，然后推队列。不重新
//   上电，也不再复位一次——ResetFromTimeout 已经复位过。每个引擎先清"复位待处理"（窗口里到期的超时可能把它置起，
//   工作项见 Tdr.Active 直接退出、不清它）。整卡复位失败、引擎判死时，在运行的单元同样标为失效并停下它的队列：
//   单元停在哪里不知道，不能再启动任何作业；扣住的影子页表不还（单元可能仍在按它访存），留到下一次下电关闭分页之后
//   或设备重新启动。
VOID
RkgVidTdrRestart (PGPU_DEVICE Dev, BOOLEAN Failed)
{
  uint32_t EngIx;

  for (EngIx = 0u; EngIx < (uint32_t)RKG_VID_ENGINE_COUNT; EngIx++) {
    RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[EngIx];

    vidRstDisarm(Dev, EngIx);
    InterlockedExchange(&E->VidResetAsk, 0);
    switch (RkgVidRestartPlan((vidEngRunning(Dev, EngIx) != FALSE) ? 1u : 0u, (Failed != FALSE) ? 1u : 0u,
                              (vidEngBroken(Dev, EngIx) != FALSE) ? 1u : 0u,
                              (InterlockedCompareExchange(&E->VidRstLastFail, 0, 0) != 0) ? 1u : 0u)) {
    case RKG_VID_RESTART_PURGE:
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, TRUE, "adapter reset restart (the unit was not running)", NULL);
      break;
    case RKG_VID_RESTART_FAIL:
      if (vidEngBroken(Dev, EngIx) == FALSE) {
        InterlockedIncrement(&E->VidRecoverFail);
        vidEngMarkBroken(Dev, vidEngDescOf(EngIx));
        GpuLog('E', "vdec: engine %lu (node %u): the adapter reset failed: the unit is marked broken until the device "
               "restarts (the queue is stopped and its jobs are reported as failed)", (ULONG)EngIx,
               (ULONG)vidJobNodeOf(Dev, EngIx));
      }
      InterlockedExchange(&E->VidJobBlocked, 1);
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, FALSE, "adapter reset failed", NULL);
      break;
    case RKG_VID_RESTART_KEEP:
      /* 窗口里这个单元的复位失败过（已标失效，或复位体没有完成而单元没有标失效：能否访问判定不通过、空页目录分配
         失败）：单元停在哪里不知道，"等复位"留着，不再启动任何作业；推队列只把登记的延迟完成报掉（"等复位"为 1 时
         推队列不启动作业） */
      RkgVidJobResume(Dev, EngIx);
      break;
    default:                                       /* RKG_VID_RESTART_RESUME */
      InterlockedExchange(&E->VidJobBlocked, 0);   /* 单元已经复位过：窗口期间登记的那些可以按序走完 */
      RkgVidJobResume(Dev, EngIx);
      break;
    }
  }
  /* 运行时电源：整卡复位期间推迟的系统 F0 请求在这里再排一次工作项（Tdr.Active 已在调用点清 0）。没有推迟的请求
     时 Kick 什么都不做 */
  RkgVidRtpmKick(Dev);
}

// 慢复位（原因 7，诊断与验收用）的调用点（reset.c 的 RkgResetRun），按引擎循环：单元在运行时走它自己的复位体，
//   不在运行时只清它的队列（不访问它的寄存器：未上电的单元过不了"能否访问"判定，复位体会写一行假失败并停住节点）。
//   调用者持 CtlLock，因此本入口不取它。
VOID
RkgVidSlowReset (PGPU_DEVICE Dev)
{
  uint32_t EngIx;

  for (EngIx = 0u; EngIx < (uint32_t)RKG_VID_ENGINE_COUNT; EngIx++) {
    vidRstDisarm(Dev, EngIx);
    if (RkgVidAdapterPlan((Dev->Vid.Eng[EngIx].VidRstInit != 0) ? 1u : 0u,
                          (vidEngRunning(Dev, EngIx) != FALSE) ? 1u : 0u) == RKG_VID_ADAPTER_RECOVER) {
      (VOID)vidRecoverGated(Dev, EngIx, RKG_VID_RST_WHY_SLOW, NULL);
    } else {
      (VOID)vidJobPurgeRun(Dev, EngIx, 0ul, TRUE, TRUE, "slow reset (the unit was not running)", NULL);
    }
  }
}

// 推一次队列（复位与整卡复位之后调用，PASSIVE）。队列没建过时什么都不做。按引擎：只推指定的那一个。
VOID
RkgVidJobResume (PGPU_DEVICE Dev, ULONG EngIx)
{
  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return;
  }
  if (Dev->Vid.Eng[EngIx].VidJobReady == 0) {
    return;
  }
  vidJobPump(Dev, (uint32_t)EngIx);
}

// 队首正在执行的那个作业已执行的毫秒数（QueryEngineStatus 的 StallMs）。读 T0 时持该引擎的 VidJobLock：
//   作业可能在别的处理器上完成并被释放，指针不能出这一段。没有作业在执行时返回 0。按引擎号取（节点 1 用引擎 0，
//   节点 2 用引擎 1）。
ULONG
RkgVidJobElapsedMsOf (PGPU_DEVICE Dev, ULONG EngIx)
{
  RKG_VID_JOB_ENG *E;
  KIRQL        Irql;
  ULONG64      T0 = 0ull;
  ULONG64      Now;

  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return 0ul;
  }
  E = &Dev->Vid.Eng[EngIx];
  if (E->VidJobReady == 0) {
    return 0ul;
  }
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  if ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0) && !IsListEmpty(&E->VidJobs)) {
    T0 = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link)->T0;
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  if (T0 == 0ull) {
    return 0ul;
  }
  Now = GpuNowUs();
  if (Now <= T0) {
    return 0ul;
  }
  return (ULONG)((Now - T0) / 1000ull);
}

// 队首作业的影子页表标识（影子清项之后清 TLB 的判定用，vmmu.c 在持本引擎的 VidJobLock 时调用）：与入队时记下的
//   ShadPa 同一口径，第 2 版的引擎是影子目录的物理地址、AV1 是它的 PTA 页。队列没有初始化（还没有作业的可能）或
//   队列空时返回 0：判定为 IDLE，不清 TLB。只在持本引擎的 VidJobLock 时调用，读的是一个 8 字节字段
ULONG64
RkgVidJobHeadShadPa (PGPU_DEVICE Dev, ULONG EngIx)
{
  RKG_VID_JOB_ENG *E;

  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return 0ull;
  }
  E = &Dev->Vid.Eng[EngIx];
  if (E->VidJobReady == 0 || IsListEmpty(&E->VidJobs)) {
    return 0ull;
  }
  return CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link)->ShadPa;
}

// 指定引擎的复位待处理或正在进行（QueryEngineStatus 按它报该节点不响应；各引擎的推队列各自按自己的那一位不启动
//   作业，提交照常入队，见 RkgVidSubmit 与 vidJobPump）。按引擎号取（节点 1 用引擎 0，节点 2 用引擎 1）。
BOOLEAN
RkgVidResettingOf (PGPU_DEVICE Dev, ULONG EngIx)
{
  if (EngIx >= (ULONG)RKG_VID_ENGINE_COUNT) {
    return FALSE;
  }
  return (InterlockedCompareExchange(&Dev->Vid.Eng[EngIx].VidResetAsk, 0, 0) != 0) ? TRUE : FALSE;
}

// 视频上下文的提交（ddi.c 的 RkgDxgkSubmitCommandVirtual 在视频上下文上调用）。PASSIVE。
//   节点序查节点表选引擎（RkgVidJobEngineOfNode）：vdec0 是引擎 0、AV1 是引擎 1、编码节点是引擎 2。两引擎节点
//   （vdec1 在运行时的节点 1）在这里按上下文分派（vidMcSubmit：RkgVidMcPick 选引擎、上下文的在途数加一、作业按
//   提交次序挂进节点的上报表），单引擎节点照原样进主引擎。
//   分页提交直接拒 → 写表副本一次拷进本引擎
//   的队列 → 校验 → 空提交（没有 DMA 且写表里没有条目）→ 没有影子目录就拒（目录按引擎描述的影子格式取）→ 入队 →
//   本引擎队列空闲时推动。私有数据只在这里读一次，之后不再访问
//   用户态缓冲；副本分配失败时返回 STATUS_INSUFFICIENT_RESOURCES。
//   副本的长度与条目上限按上下文的单元号取（RkgVidSubPrivSize / RkgVidSubMaxEntries）：解码节点 3088 字节、384 条，
//   编码节点 16408 字节（写表之后接用户序号）、2048 条。副本跟在作业结构后面一次分配，长度是本单元的那一份。写表是私有数据缓冲开头用户态
//   驱动的那一段，长度按 DmaBufferUmdPrivateDataSize 判（RkgVidSubCopySize），不按整块缓冲的 DmaBufferPrivateDataSize。
//   校验按本引擎的单元号选表（RkgVidValidSubmit 的 ExpectedUnit）：头里的单元号与它不同时按原因码 2 拒绝。
//   两引擎节点的两个引擎是同一 IP（vdec0 与 vdec1 同为 VDPU381），副本的长度、条目上限与校验的期望单元号不随
//   分派变化；其余按引擎的计数（VidSubmit、VidSubmitOk、拒绝与分配失败）按分派之后的引擎记
NTSTATUS
RkgVidSubmit (PGPU_DEVICE Dev, PRKG_CONTEXT C, const DXGKARG_SUBMITCOMMANDVIRTUAL *A)
{
  RKG_VID_VALID_RES       Res;
  RKG_VID_SUB_PRIV_PLAN   PrivPlan;
  RKG_VID_JOB            *J;
  PRKG_PROCESS            P;
  RKG_VID_JOB_ENG *E;
  const RKG_VID_ENG_DESC *D;
  ULONG64                 ResvStart;
  ULONG64                 ResvSize;
  ULONG                   CtxUnit;
  ULONG                   ExpectedUnit;
  ULONG                   CopySize;
  LONG                    Nth;
  uint32_t                EngIx;
  uint32_t                Eng2;
  uint32_t                Code;
  BOOLEAN                 Copied = FALSE;
  BOOLEAN                 Usable = FALSE;
  uint32_t                Plan;

  RkgVidJobInit(Dev);
  EngIx = (uint32_t)RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), C->NodeOrdinal);
  if (EngIx >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    /* 节点的引擎号不小于引擎数：节点表里没有这个节点（防御，ddi.c 的建上下文已拒绝）。不登记完成 */
    GpuLog('W', "vdec: submit %u on video context %p: node %u has no video engine (engine %u, queues %u) -> "
           "STATUS_INVALID_PARAMETER", A->SubmissionFenceId, C, C->NodeOrdinal, EngIx, (ULONG)RKG_VID_ENGINE_COUNT);
    return STATUS_INVALID_PARAMETER;
  }
  /* 上下文的单元号另查一次：副本长度与可选用户序号由 RkgVidSubPrivPlan 按单元号判定（解码单元接受 3088 与 3096，
     编码单元接受 16408，RGA3 与节点表未发布时接受 3088）。同一节点的引擎共用单元号，在分配之前计算 */
  CtxUnit = (ULONG)RkgVidNodeUnit(RkgVidNodeTableGet(Dev), C->NodeOrdinal);
  CopySize = (ULONG)RkgVidSubPrivPlan((uint32_t)CtxUnit, A->DmaBufferUmdPrivateDataSize, A->DmaBufferPrivateDataSize,
                                      &PrivPlan);

  J = (RKG_VID_JOB *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*J) + CopySize, RKG_POOL_TAG);
  if (J == NULL) {
    /* 分配失败发生在分派之前：计数与原因行按节点的主引擎记（副本的长度按单元号取，与分派无关） */
    if (InterlockedIncrement(&Dev->Vid.Eng[EngIx].VidAllocFail) == 1) {
      GpuLog('E', "vdec: submit %u: the %u-byte write-table copy could not be allocated -> "
             "STATUS_INSUFFICIENT_RESOURCES (the job is not queued); the same reason is only counted after this",
             A->SubmissionFenceId, CopySize);
    }
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  J->FenceId = A->SubmissionFenceId;
  J->Ctx = C;
  J->RingSeq = 0ull;
  J->UserSeq = 0ull;
  J->FaultStatus = 0u;
  J->FaultMmu = 0u;
  J->Count = 0u;
  J->IovaCount = 0u;
  J->PrivSize = CopySize;
  J->MaxEntries = (ULONG)RkgVidSubMaxEntries((uint32_t)CtxUnit);
  J->Priv = (CopySize != 0u) ? (RKG_VID_SUB_PRIV *)(J + 1) : NULL;   /* 副本紧跟在结构后面，与结构同一次分配 */
  J->ShadPa = 0ull;
  J->RootPa = 0ull;
  J->ResvStart = 0ull;
  J->ResvSize = 0ull;
  J->T0 = 0ull;
  J->Flags = 0u;
  J->RcbSteps = 0u;
  P = RkgProcessFromHandle(C->Device->hKmdProcess);
  J->Pid = (P != NULL) ? (ULONG)(ULONG_PTR)P->Pid : 0ul;
  J->VmSeq = (P != NULL && P->Vm != NULL) ? P->Vm->Seq : 0ull;   /* 归属键：清队列按它认作业（0 = 不属于任何进程） */
  J->HProcess = (P != NULL) ? P->hDxgkProcess : NULL;      /* 页错误上报的 FaultedProcessHandle：拷成值 */
  ResvStart = (P != NULL) ? (ULONG64)P->ResvStart : 0ull;
  ResvSize = (P != NULL) ? (ULONG64)P->ResvSize : 0ull;
  J->ResvStart = ResvStart;
  J->ResvSize = ResvSize;

  /* 两引擎节点的第二引擎在提交之前的准备（vidRstPrepare）：核对它的计时器与复位工作项已经建立（上电链建立，这里兜底），
     清掉一次被跳过的复位请求留下的"复位待处理"、放开下电留下的值 2 的"等复位"。单引擎节点（VideoDec1 为 0、节点表还没有发布）不准备：它不会收作业。
     第二引擎不在运行时不准备：由运行时电源关着时分派仍可选它，作业只排队，计时器与复位工作项由节点上电时它的
     上电链建立（RkgVidRstInit 同样清这两项）；没有上电的第二引擎分派选不到它 */
  if (vidMcEnginesOf(Dev, C->NodeOrdinal, EngIx, NULL, &Eng2) != FALSE) {
    vidRstPrepare(Dev, Eng2);
  }
  /* 两引擎节点在这里分派并登记：同一把上报表锁里查上下文的绑定、按 RkgVidMcPick 选引擎、上下文的在途数加一、
     作业按提交次序挂进节点的上报表（vidMcSubmit）。单引擎节点 EngIx 原样返回、不登记。之后的 E、D、ExpectedUnit
     与本引擎的计数都按选中的引擎取 */
  EngIx = vidMcSubmit(Dev, C->NodeOrdinal, EngIx, J);
  E = &Dev->Vid.Eng[EngIx];
  D = vidEngDescOf(EngIx);
  ExpectedUnit = vidJobUnitOf(Dev, EngIx);
  Nth = InterlockedIncrement(&E->VidSubmit);
  if (A->Flags.Paging) {
    /* 视频上下文从不带分页记录：单元不读 DMA 缓冲，页表更新走 3D 的分页上下文。两引擎节点已登记进上报表：
       摘出并解绑（拒绝返回 STATUS_INVALID_PARAMETER、不登记完成，上报表不留这个栅栏号），作业随之释放 */
    vidMcSubmitAbort(Dev, C->NodeOrdinal, J);
    GpuLog('W', "vdec: submit %u on video context %p: Flags.Paging=1 (a video context has no paging records) -> "
           "STATUS_INVALID_PARAMETER", A->SubmissionFenceId, C);
    ExFreePoolWithTag(J, RKG_POOL_TAG);
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(&Res, sizeof(Res));
  if ((D != NULL) && (D->ResultPut != NULL)) {
    J->RingSeq = vidResContextSeq(Dev, C, RkgVidResKindOfUnit((uint32_t)CtxUnit));
  }

  /* 写表副本与尾部可选的 8 字节用户序号在复位延迟分支之前读取：当引擎处于复位期间而本次提交经过延迟失败完成时，
     包含用户序号的提交仍会将失败判定写入结果环，避免用户态栅栏完成后按序号查询落空。 */
  if ((J->Priv != NULL) && (A->pDmaBufferPrivateData != NULL)) {
    __try {
      RtlCopyMemory(J->Priv, A->pDmaBufferPrivateData, J->PrivSize);
      Copied = TRUE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
      Copied = FALSE;
    }
    Usable = Copied;
    if (Copied && (PrivPlan.HasUserSeq != 0u) && (D != NULL) && (D->UserSeqOff != 0ul) &&
        (J->PrivSize >= D->UserSeqOff + (ULONG)sizeof(J->UserSeq))) {
      RtlCopyMemory(&J->UserSeq, (const UCHAR *)J->Priv + D->UserSeqOff, sizeof(J->UserSeq));
      J->Flags |= RKG_VID_JOB_F_USERSEQ;
    }
  }

  /* VID-ENG-RST：复位期间到达的提交按 RkgVidSubmitPlan 分三档。
     - 整卡复位期间（DEFER）不接受新作业：返回 STATUS_SUCCESS 并登记一次延迟完成。系统按提交栅栏号等完成通知，返回失败会判
       0x119，不入队又不登记则会让进程的等待永不结束。不推队列，RestartFromTimeout 推一次，按序报掉。
     - 本引擎复位待处理或正在进行（HOLD）：作业照常校验、入队，不置不执行、不置"等复位"。推队列在"复位待处理"为真时
       不启动作业（vidJobPump），因此入队与推队列都不会把寄存器写进正在复位的单元；复位成功之后第 6 步推队列，作业按序
       执行、按真实结果报完成。厂商内核同样在失败之后复位单元、再照常执行排着的任务（video_calc.h 的 RkgVidSubmitPlan）。
     按引擎：读的是本引擎的"复位待处理"，登记的是本引擎的"等复位"与计数——引擎 0 复位时引擎 1 的提交照常入队。 */
  Plan = RkgVidSubmitPlan((uint32_t)InterlockedCompareExchange(&E->VidResetAsk, 0, 0),
                          ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) ? 1u : 0u);
  if (Plan == RKG_VID_SUB_HOLD) {
    if (InterlockedIncrement(&E->VidSubmitHold) == 1) {
      GpuLog('I', "vdec: submit %u on video context %p: the video engine is being reset: the job is queued and starts "
             "after the reset (the same reason is only counted after this)", J->FenceId, C);
    }
  }
  if (Plan == RKG_VID_SUB_DEFER) {
    J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
    InterlockedExchange(&E->VidJobBlocked, 1);            /* 复位成功那一步才放开 */
    if (InterlockedIncrement(&E->VidSubmitDefer) == 1) {
      GpuLog('W', "vdec: submit %u on video context %p: the video engine is being reset (resetting %u, adapter reset %u): "
             "STATUS_SUCCESS and a deferred completion (the same reason is only counted after this)",
             J->FenceId, C, (ULONG)InterlockedCompareExchange(&E->VidResetAsk, 0, 0),
             (ULONG)(((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) ? 1u : 0u));
    }
    vidJobPush(Dev, EngIx, J);
    /* 复查一次：读到 Ask 之后、入队之前复位可能已经走完（UNBLOCK 已过），那条延迟完成留下的"等复位"没有人再清。
       复查与入口用同一个判据（RkgVidSubmitPlan）：此刻本引擎不在复位、也不在整卡复位里，且队列干净时放开一次并推
       队列；否则留给复位那一步。只看 Ask 不够：整卡复位期间 Ask 可能为 0，那时放开会在 RestartFromTimeout 之前报完成 */
    if ((RkgVidSubmitPlan((uint32_t)InterlockedCompareExchange(&E->VidResetAsk, 0, 0),
                          ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) ? 1u : 0u) == RKG_VID_SUB_RUN) &&
        (vidJobQueueClear(Dev, EngIx) != FALSE)) {
      InterlockedExchange(&E->VidJobBlocked, 0);
      vidJobPump(Dev, EngIx);
    }
    return STATUS_SUCCESS;
  }

  if (!Usable && (A->DmaBufferSize == 0u) && (PrivPlan.Reason == RKG_VID_SUB_LEN_EMPTY)) {
    /* 无 DMA 缓冲且无用户态私有数据（上下文切换或系统下发的空提交）：不执行，按序上报完成 */
    J->Flags |= RKG_VID_JOB_F_NOEXEC;
    GpuLog('D', "vdec: submit %u context %p: empty submission (context switch %u, no private data): completed in "
           "order", J->FenceId, C, (ULONG)A->Flags.ContextSwitch);
    goto Queued;
  }
  if (!Usable) {
    /* 私有数据长度不合法（例如解码节点收到 3092 字节）、指针为空或缓冲不可读：计入拒绝并按序完成，每种原因
       （WhyStr，静态字符串）首次出现时写出期望长度与原因 */
    PCSTR WhyStr = (PrivPlan.Reason != RKG_VID_SUB_LEN_OK) ? RkgVidSubPrivReasonName(PrivPlan.Reason)
                                                           : "private data buffer is null or not readable";
    ULONG PrivClaim;

    InterlockedIncrement(&E->VidReject[RKG_VID_REJ_MAGIC]);
    PrivClaim = vidJobClaimField(J, ExpectedUnit, VID_REJ_PRIV_BIT, WhyStr);
    if (PrivClaim == RKG_VID_REJ_CLAIM_FULL) {
      vidJobRejFullLog(J, ExpectedUnit, VID_REJ_PRIV_BIT, WhyStr, A->DmaBufferUmdPrivateDataSize);
    } else if (PrivClaim != RKG_VID_REJ_CLAIM_COUNT) {
      GpuLog('W', "vdec: submit %u refused: pid %p ctx %p private data %p (umd %u bytes of %u) is not a readable "
             "%s write table of unit %u (%s): %s (counted as reason 0)", J->FenceId, (PVOID)(ULONG_PTR)J->Pid, C,
             A->pDmaBufferPrivateData, A->DmaBufferUmdPrivateDataSize, A->DmaBufferPrivateDataSize,
             RkgVidSubPrivWantText((uint32_t)CtxUnit), (ULONG)CtxUnit, RkgVidJobUnitName((uint32_t)CtxUnit), WhyStr);
    }
    J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
    goto Queued;
  }

  if (A->DmaBufferSize == 0u && J->Priv->Count == 0u) {
    /* 没有 DMA 缓冲、写表里也没有条目：空提交。条款见 docs\video\engine\jobs\reference.md */
    J->Flags |= RKG_VID_JOB_F_NOEXEC;
    GpuLog('D', "vdec: submit %u context %p: empty submission (context switch %u, %u entries): completed in order",
           J->FenceId, C, (ULONG)A->Flags.ContextSwitch, (ULONG)J->Priv->Count);
    goto Queued;
  }

  /* 校验：头是副本的前 16 字节，条目数组接在头之后；条目上限按上下文的单元号取（解码 384、编码 2048），不按
     RKG_VID_SUB_PRIV 的 384 条数组读。单元号必须是本引擎的单元：节点 1 上出现单元 2 的写表会按 vdec0 的步骤写 AV1
     的寄存器，校验按本引擎的单元选表，头里的单元号不同即按原因码 2 拒绝 */
  Code = RkgVidValidSubmit(J->Priv, &J->Priv->Entry[0], J->MaxEntries, (uint32_t)ExpectedUnit, ResvStart, ResvSize,
                           &Res);
  if (Code != RKG_VID_VALID_OK) {
    vidJobReject(Dev, EngIx, J, Code, &Res, ResvStart, ResvSize);
    J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
    goto Queued;
  }
  InterlockedIncrement(&E->VidSubmitOk);
  J->Count = J->Priv->Count;
  J->IovaCount = RkgVidValidIovaCountMax(J->Priv, J->MaxEntries);
  if ((LONG)J->Count > InterlockedCompareExchange(&E->VidEntryMax, 0, 0)) {
    InterlockedExchange(&E->VidEntryMax, (LONG)J->Count);       /* 只记最大值 */
  }
  /* 影子目录地址在这里取值：进程可能在完成之前销毁，到场再查不到。vdec0 与编码核 0 用第 2 版目录的物理地址（写进两组的
     DTE_ADDR），节点 2（AV1）用 VSI 的 PTA 页物理地址（写进 0x38C）。为 0 时不得启动——写 0 等于打开分页却指向物理 0，
     作业仍按序完成，原因行只写第一次（vidJobGoRefused） */
  J->ShadPa = (P != NULL) ? ((D->ShadFmt == RKG_VID_HELD_FMT_VSI) ? (ULONG64)P->VidShadVsiPta
                                                                    : (ULONG64)P->VidShadPa) : 0ull;
  /* GPU 页表根只给页错误的读回诊断用（与影子比较同一地址的物理页）：SetRootPageTable 给的值优先，没有时用根级
     UPDATE 观察到的值（与 Escape 0xE02 走表同一取法）。不取 AsLock：8 字节对齐的读是原子的，诊断只要一个快照 */
  if (P != NULL) {
    J->RootPa = ((P->Vm != NULL) && (P->Vm->RootPa != 0ull)) ? P->Vm->RootPa : P->RootPaSeen;
  }
  if (J->ShadPa == 0ull) {
    J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
    vidJobGoRefused(Dev, EngIx, RKG_VID_JOB_GO_NODIR, J, 0ull);
    goto Queued;
  }
  /* 地址在影子里有没有映射（提交时、影子在手）：写表里每条写了非 0 地址的地址寄存器，都必须在本次作业要用的那份
     影子页表里有映射。单元只能按那张 4 GiB 的目录寻址，影子没有映射的地址在单元读到时是没有映射的页——IOMMU 页错误，
     或者停在那里等不到完成，用户态一直等到超时也拿不到原因。影子同步不覆盖的地址（4 GiB 以上、最上面 2 MiB、预留区）、
     以及"复制页表项"清掉之后还没回填的地址都属于这一档：这一笔当场判失败（不执行、按失败上报，结果环里因此是 hwfail），
     不让单元读到没映射的页。
     只在影子已经存在时判（上面刚拦过 ShadPa 为 0）；只看地址寄存器里写了值的条目，写 0 的跳过（video_calc.h 的
     RkgVidShadUnmapped 的注释说了理由）。 */
  {
    uint32_t BadIdx = 0u;
    uint32_t BadReg = 0u;
    uint32_t BadVa = 0u;

    if (RkgVidShadUnmappedOf(P, (uint32_t)D->ShadFmt, (uint32_t)ExpectedUnit, J->Priv, &J->Priv->Entry[0],
                             J->MaxEntries, &BadIdx, &BadReg, &BadVa) != 0u) {
      RtlZeroMemory(&Res, sizeof(Res));
      Res.Code = RKG_VID_REJ_IOVA_MAP;
      Res.Entry = BadIdx;
      Res.Reg = BadReg;
      Res.Value = BadVa;
      vidJobReject(Dev, EngIx, J, RKG_VID_REJ_IOVA_MAP, &Res, ResvStart, ResvSize);
      J->Flags |= RKG_VID_JOB_F_NOEXEC | RKG_VID_JOB_F_REJECT;
      goto Queued;
    }
  }
  /* SRAM 行缓冲（video_rcb_calc.h）：开关为 1、本进程的第 2 版影子已映射两个窗口、且（本引擎有窗口时）这个格式能受理的
     最大帧装得进固定表时，本作业带替换标志（换不换在启动时按引擎描述的 Rcb 定）。影子建在开关打开之前、或窗口映射失败
     时不带标志：本进程的作业照常运行，用户态给的行缓冲地址仍在影子里。本设备第一次遇到时写一行 D 给出进程与原因（两种
     原因从这一位分不出来，附上窗口映射失败的次数），之后只计数。
     格式这一档是 A11.4 的修正：内核没有帧宽高（见 RkgVidRcbFmtFits 的头注），固定表按 8192×4352 算定，H.264 能受理
     到 16384×16384，宽 8193 起的行类与高 4353 起的列类都会写穿自己的段。取不到宽度的格式整帧回到系统内存——一个作业
     只在提交时定一次，启动与读回都跟着这一位，不逐笔再看格式。 */
  if (Dev->Vid.RcbOn != 0ul) {
    if (RkgVidShadSramMapped(P) == 0u) {
      InterlockedIncrement(&Dev->Vid.RcbNoWin);
      if (InterlockedCompareExchange(&Dev->Vid.RcbNoWinShown, 1, 0) == 0) {
        GpuLog('D', "vdec: submit %u: pid %p has no SRAM row buffer window in its shadow table (built before "
               "Parameters\\VideoSramRcb was turned on, or the window could not be mapped: %u failure(s) on this device); "
               "the job keeps the user row buffer addresses (the same reason is only counted after this)",
               J->FenceId, (PVOID)(ULONG_PTR)J->Pid, Dev->Vid.RcbMapFail);
      }
    } else if ((D->Rcb != NULL) && (RkgVidRcbFmtFits((uint32_t)J->Priv->Format) == 0u)) {
      /* 窗口在、格式放不进固定表：整帧留在系统内存。本设备第一次遇到时写一行 W 给出格式与两组尺寸（之后只计数）：
         这条原因与"影子没有窗口"不同——它不看开关的时机、也不看映射是否失败，换一个格式就恢复。只对本引擎有窗口的
         单元判：AV1、编码核与旧格式单元的作业照旧带标志（它们的写表里也有这些寄存器号，启动时按引擎描述的 Rcb 一笔
         都不替换），日志行不因它们出现 */
      const RKG_VID_RCB_FMT *F = RkgVidRcbFmtOf((uint32_t)J->Priv->Format);

      InterlockedIncrement(&Dev->Vid.RcbNoFmt);
      if (InterlockedCompareExchange(&Dev->Vid.RcbNoFmtShown, 1, 0) == 0) {
        GpuLog('W', "vdec: submit %u: format %u (%s) accepts frames up to %ux%u but the SRAM row buffer table is built "
               "for %ux%u and the kernel has no frame width, so a wider or taller frame would write past its class; the "
               "job keeps the user row buffer addresses (the same reason is only counted after this)",
               J->FenceId, (ULONG)J->Priv->Format, (F != NULL) ? F->Name : "unknown",
               (F != NULL) ? (ULONG)F->MaxW : 0ul, (F != NULL) ? (ULONG)F->MaxH : 0ul,
               (ULONG)RKG_VID_RCB_MAX_W, (ULONG)RKG_VID_RCB_MAX_H);
      }
    } else {
      J->Flags |= RKG_VID_JOB_F_RCB;
    }
  }
  if (A->DmaBufferSize == 0u) {
    /* DMA 缓冲为 0 但写表里有条目：仍然执行（单元不读 DMA 缓冲，作业就是这张表）。这一档每帧都可能命中，
       因此按前 RKG_VID_JOB_LOG_FIRST 次限次，之后只计数 */
    LONG ZeroNth = InterlockedIncrement(&E->VidZeroDma);

    if (ZeroNth <= (LONG)RKG_VID_JOB_LOG_FIRST) {
      GpuLog('W', "vdec: submit %u: 0-byte command buffer with %u write-table entry(ies): executed from the table "
             "(the unit does not read the DMA buffer; such submissions are counted after the first %u)",
             J->FenceId, J->Count, (ULONG)RKG_VID_JOB_LOG_FIRST);
    }
  }
  if (Nth <= (LONG)RKG_VID_JOB_LOG_FIRST) {
    GpuLog('D', "vdec: submit %u queued: context %p pid %p, %u entry(ies) (%u with an address)", J->FenceId, C,
           (PVOID)(ULONG_PTR)J->Pid, J->Count, J->IovaCount);
  }

Queued:
  vidJobPush(Dev, EngIx, J);
  /* 驱动自管的空闲下电（VID-PLAT-RTPM）：提交入队取消本节点的空闲计时器并清"要关闭"——有作业到了，这个节点不能在下
     一次计时期满时关掉（含 F1 期间的受理：那时已经在排上电，取消的计时器不会再来）。两者都为 0 时这一句不起作用 */
  RkgVidRtpmIdleCancel(Dev, (ULONG)C->NodeOrdinal);
  /* 运行时电源：节点已 F1（或 F0 还没完成）时到达的作业照常入队、不启动，由驱动自己把节点带回 F0（video_rtpm.c）。
     两个标志都为 0 时这一句不起作用，VideoRtpm 为 0 时的笔序与起点逐笔相同 */
  if (RkgVidRtpmAccept((Dev->Vid.Unit[D->PwrUnit].Running != FALSE) ? 1u : 0u,
                       (uint32_t)InterlockedCompareExchange(&E->RtpmOff, 0, 0),
                       (uint32_t)InterlockedCompareExchange(&E->RtpmHold, 0, 0)) == RKG_VID_RTPM_ACC_OPEN) {
    (VOID)RkgVidRtpmWantOn(Dev, (ULONG)C->NodeOrdinal);
  }
  vidJobPump(Dev, EngIx);
  return STATUS_SUCCESS;
}

// 作业后补软复位失败的原因行（DPC，DISPATCH）：写出引擎、节点、栅栏号、入口的返回值、判定用的状态读数与作业描述的
//   AfterResetIfClear。全驱动一份计数，前 RKG_VID_SW_LOG_FIRST 次写行，之后只计数。行里不含 " done ("、" failed ("：
//   探针按这两段找完成行与失败行
static volatile LONG vidJobSoftRstFails;

static VOID
vidJobSoftRstFail (PGPU_DEVICE Dev, uint32_t EngIx, const VID_JOB_SEEN *S, uint32_t Status, NTSTATUS Rc)
{
  const RKG_VID_ENG_DESC  *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC  *Job = vidEngJobOf(Dev, D);
  LONG                     Nth = InterlockedIncrement(&vidJobSoftRstFails);

  if (Nth > RKG_VID_SW_LOG_FIRST) {
    return;
  }
  GpuLog('E', "vdec: engine %u (node %u): job %u after-job soft reset error 0x%08x: status 0x%08x has none of "
         "the bits 0x%08x, so the unit is reset before the next job; the job is reported as completed and an "
         "engine reset is queued (n=%ld)", EngIx, vidJobNodeOf(Dev, EngIx), S->FenceId, (uint32_t)Rc, Status,
         (Job != NULL) ? Job->AfterResetIfClear : 0u, Nth);
  (VOID)GpuLogPersistAsync();
}

// 作业写表里某个行缓冲寄存器的最后一条条目：后写的覆盖先写的，与逐条写的语义一致。没有这一条时返回 NULL
static const RKG_VID_REG_ENTRY *
vidJobRcbEntry (const RKG_VID_JOB *J, uint32_t Reg)
{
  uint32_t I;

  if ((J == NULL) || (J->Priv == NULL)) {
    return NULL;
  }
  I = J->Count;
  while (I != 0u) {
    I--;
    if ((uint32_t)(J->Priv->Entry[I].Reg & 0xFFFCu) == Reg) {
      return &J->Priv->Entry[I];
    }
  }
  return NULL;
}

// 读完十个行缓冲寄存器的读回（DPC，持本引擎的 VidJobLock、"在执行"仍为 1：此刻寄存器里还是这个作业的值）。只读
//   寄存器：不取别的锁、不等待、不分配。写值按作业的写表算出（RkgVidRcbValue 换成窗口地址的那一条取窗口地址，其余取
//   用户值；写表里没有这一条时 Have 为 0，日志写 none 且不参与比较）。返回 0 = 单元窗口没有映射、什么都没读
//   （调用者不写行），1 = Read 已填好
static uint32_t
vidJobRcbRead (PGPU_DEVICE Dev, uint32_t EngIx, const RKG_VID_JOB *J, VID_RCB_READ *Read)
{
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC *Job = vidEngJobOf(Dev, D);
  volatile UCHAR        *Win;
  uint32_t               I;

  if ((D == NULL) || (Job == NULL) || (D->Rcb == NULL) || (Read == NULL)) {
    return 0u;
  }
  Win = D->Window(Dev);
  if (Win == NULL) {
    return 0u;
  }
  RtlZeroMemory(Read, sizeof(*Read));
  Read->FenceId = J->FenceId;
  for (I = 0u; I < RKG_VID_RCB_READ_COUNT; I++) {
    uint32_t                 Reg = 0x214u + 4u * I;
    const RKG_VID_REG_ENTRY *Ent;

    Read->Read[I] = (uint32_t)READ_REGISTER_ULONG((volatile ULONG *)(Win + Job->UserBase + Reg));
    Ent = vidJobRcbEntry(J, Reg);
    if (Ent != NULL) {
      Read->Have[I] = 1u;
      Read->Wrote[I] = Ent->Value;
      (VOID)RkgVidRcbValue(D->Rcb, Ent, &Read->Wrote[I]);
    }
  }
  return 1u;
}

// 读回行（DPC 放锁之后、上报完成与启动下一个作业之前）：一行 I 写出引擎、节点、栅栏号与十个行缓冲寄存器的写值、
//   读回值；末尾写 all match，或不相同的那一个（第一个不同的寄存器号，写值与读回值在正文里）。日志取全局日志锁，
//   因此不在引擎锁里写（行文见 docs\video\iommu\sram-rcb\reference.md）
static VOID
vidJobRcbReadLog (PGPU_DEVICE Dev, uint32_t EngIx, const VID_RCB_READ *Read)
{
  CHAR     Txt[448];
  size_t   Len = 0;
  uint32_t I;
  uint32_t Bad = 0xFFFFFFFFu;

  Txt[0] = '\0';
  for (I = 0u; I < RKG_VID_RCB_READ_COUNT; I++) {
    uint32_t Reg = 0x214u + 4u * I;

    if (Read->Have[I] != 0u) {
      (VOID)RtlStringCbPrintfA(Txt + Len, sizeof(Txt) - Len, "%s0x%03x w 0x%08x r 0x%08x",
                               (I == 0u) ? "" : ", ", Reg, Read->Wrote[I], Read->Read[I]);
      if ((Bad == 0xFFFFFFFFu) && (Read->Wrote[I] != Read->Read[I])) {
        Bad = Reg;
      }
    } else {
      (VOID)RtlStringCbPrintfA(Txt + Len, sizeof(Txt) - Len, "%s0x%03x w none r 0x%08x",
                               (I == 0u) ? "" : ", ", Reg, Read->Read[I]);
    }
    (VOID)RtlStringCbLengthA(Txt, sizeof(Txt), &Len);
  }
  if (Bad == 0xFFFFFFFFu) {
    GpuLog('I', "vdec: engine %u (node %u): job %u SRAM row buffer read-back: %s; all match", (ULONG)EngIx,
           (ULONG)vidJobNodeOf(Dev, EngIx), Read->FenceId, Txt);
  } else {
    GpuLog('I', "vdec: engine %u (node %u): job %u SRAM row buffer read-back: %s; first mismatch at 0x%03x",
           (ULONG)EngIx, (ULONG)vidJobNodeOf(Dev, EngIx), Read->FenceId, Txt, Bad);
  }
}

// DPC 的作业分支（各视频引擎的 DPC 入口取走待处理位之后调用）。判定、上报与启动下一个。
//   对待处理位是"取走 + 交接"：0x380 的读数与两组 INT_STATUS 都用 InterlockedExchange 取走，并进 vdec0 队列的
//   VidJobTakeVdec0 / VidJobTakeMmu[]；RkgVidDpc 随后只计这两个字段。一份位因此只判一次、只计一次——只读不取会让
//   另一 CPU 的 DPC 拿上一个作业的位把刚启动的作业判成完成（提前报完成、栅栏错位），也会让"读之后到的位"被计数却
//   从不判定。判过故障的作业带 RKG_VID_JOB_F_FAULT，迟到的位只被忽略（描述的 PfWaitEnd 为真时等硬件看门狗收尾）。
//   先判故障、再判状态：只有 IOMMU 报页错误而状态寄存器一位没置时也必须判出故障——否则单元已经读到不该读的地址，
//   队列却毫无标记，作业留在队首等一个永远不会来的复位。没有在飞作业时不判定（位不属于任何作业）。
//   各视频引擎同一份：状态是 vdec0 的 0x380、AV1 的 swreg1、编码核 0 与编码核 1 的 0x02C、vdec1 的 0x480（同一 IP，位义与
//   vdec0 相同）、VDPU121 的 0x4DC、rkjpegd 的 0x004、VEPU121 的 0x1B4、RGA3 的 STATUS0 与 INT_RAW 以及 IEP2 的检测段；故障是 vdec0、编码核 0 与编码核 1 的两组
//   INT_STATUS、AV1 的 VSI 0x384（描述的 FaultDecode 解成种类与地址）。判定是 RkgVidJobJudge，按本引擎的作业描述判；
//   页错误的动作是 RkgVidPfAction，时机按描述的 PfWaitEnd；行文、出错状态字与结果环取自描述。判为完成且作业描述要求
//   作业后补软复位（RkgVidJobAfterReset）时，在锁内、出队之前执行描述的 JobSoftReset，失败时报完成之后按引擎错误复位。
//   判为失败或硬件超时、且 RkgVidFailSoftRst 为 1 时（描述有 FailSoftReset 的两个编码核），同样在锁内、出队之前执行
//   FailSoftReset：成功则报失败之后直接推队列，不成功才置"等复位"、报完成、排复位工作项。
static VOID
vidJobDpcRun (PGPU_DEVICE Dev, uint32_t EngIx, uint32_t Status, uint32_t Fault, uint32_t FaultIst,
              uint32_t FaultGroup)
{
  RKG_VID_JOB_ENG        *E = &Dev->Vid.Eng[EngIx];
  const RKG_VID_ENG_DESC *D = vidEngDescOf(EngIx);
  const RKG_VID_JOB_DESC *Job = vidEngJobOf(Dev, D);
  RKG_VID_JOB_JUDGE       Jd;
  RKG_VID_JOB            *J;
  RKG_VID_MMU_FAULT       F;
  VID_JOB_SEEN            S;
  KIRQL                   Irql;
  uint32_t                Group = (FaultGroup < RKG_VID_MMU_GROUPS) ? FaultGroup : 0u;
  uint32_t                Ask;
  uint32_t                Act;
  RKG_VID_DEC_ERR         DecErr;
  const RKG_VID_DEC_ERR  *Err = NULL;              /* 只在判出完成、错误或超时、且描述有 DecErrSnap 时非 NULL */
  NTSTATUS                SoftRc = STATUS_SUCCESS; /* 作业后补软复位的结果：没有补时保持成功 */
  VID_RCB_READ            RcbRead;                 /* 本次 DPC 的 SRAM 行缓冲读回（RcbShow 为 1 时有效） */
  uint32_t                RcbShow = 0u;            /* 1 = 本作业是本引擎第一个替换过行缓冲地址、判为完成的作业 */
  uint32_t                FailSync = 0u;           /* 1 = 失败作业的同步软复位已在锁内成功：不排复位工作项 */
  uint32_t                FailEnd;                 /* RkgVidFailEnd 的收尾动作（只在调过同步软复位时取值） */

  RtlZeroMemory(&F, sizeof(F));                    /* 没有故障时 F.Kind 保持 0（RkgVidPfAction 按它忽略） */
  RtlZeroMemory(&DecErr, sizeof(DecErr));
  RtlZeroMemory(&S, sizeof(S));

  if (FaultIst != 0u) {
    D->FaultDecode(Dev, FaultIst, Group, &F);
  }
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  Ask = (uint32_t)InterlockedCompareExchange(&E->VidResetAsk, 0, 0);
  if ((InterlockedCompareExchange(&E->VidJobBusy, 0, 0) == 0) || IsListEmpty(&E->VidJobs)) {
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    /* 没有在飞的作业：读数不属于任何作业，不动队列。复位期间到达的故障只计数；其余故障计数并写一行 W（只写第一次）：
       没有可填的 FaultedFenceId，按 FENCE_INVALID 上报会抬本节点的完成值，可能把一个正常作业判成失败 */
    Act = RkgVidPfAction((D->PfWaitEnd != FALSE) ? 1u : 0u, 0u, Ask, F.Kind, 0u, 0u);
    if (Act == RKG_VID_PFA_COUNT) {
      InterlockedIncrement(&E->VidPfDuringReset);
    } else if (Act == RKG_VID_PFA_LOG) {
      if ((D->PfMasked != FALSE) && ((Fault & RKG_VID_MMU_INT_PAGE) != 0u)) {
        /* ISR 已把两组屏蔽写 0、没发"页错误已处理"：IOMMU 停在页错误状态。复位重新打开分页并补写屏蔽，否则之后的
           页错误都不再上报 */
        vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_FAULT);
      }
      if (InterlockedIncrement(&E->VidPfNoJob) == 1) {
        D->Log->PfNoJob(Dev, EngIx, &F, Group);
      }
    }
    return;
  }
  J = CONTAINING_RECORD(E->VidJobs.Flink, RKG_VID_JOB, Link);
  /* 作业的字段在这一刻拷成值：FAULT 那一支放锁之后作业还在队首，另一个 CPU 的清队列可能已经把它释放，
     那之后再读 J 就是读后使用 */
  S.FenceId = J->FenceId;
  S.Pid = J->Pid;
  S.Ctx = J->Ctx;
  S.HProcess = J->HProcess;
  S.ResvStart = J->ResvStart;
  S.ResvSize = J->ResvSize;
  S.ShadPa = J->ShadPa;
  S.RootPa = J->RootPa;
  S.T0 = J->T0;
  S.Rcb = ((J->Flags & RKG_VID_JOB_F_RCB) != 0u) ? 1u : 0u;
  if ((J->Flags & RKG_VID_JOB_F_FAULT) != 0u) {
    /* 这个作业已经判过故障：等复位，迟到的完成位不算。描述的 PfWaitEnd 为真时（编码核，照厂商）页错误之后作业不立刻
       复位，而是等硬件看门狗或软件超时把它结束：看门狗到了就在这一段把它摘出队列，放锁之后按失败上报，再排一次
       页错误那一档的复位（先定论失败、再复位，页错误在复位清队列之后上报）。等看门狗期间又到达的故障只计数，不读
       也不写任何 MMIO */
    Act = RkgVidPfAction((D->PfWaitEnd != FALSE) ? 1u : 0u, 1u, Ask, F.Kind, 1u,
                         ((Status & Job->TimeoutBit) != 0u) ? 1u : 0u);
    if (Act == RKG_VID_PFA_END) {
      if (D->EncSnap != NULL) {
        D->EncSnap(Dev, J, RKG_VID_JOB_TIMEOUT, &Status);
      }
      RemoveEntryList(&J->Link);
      InterlockedDecrement(&E->VidQueueDepth);
      InterlockedIncrement(&E->VidReportHold);     /* 出队待报：vidJobFinish 上报之后减一 */
      InterlockedExchange(&E->VidJobBusy, 0);
      KeReleaseSpinLock(&E->VidJobLock, Irql);
      InterlockedIncrement(&E->VidJobFail);
      D->Log->PfEnd(Dev, &S, Status, (ULONG)E->VidPfGroup, E->VidPfIova);
      vidJobDump(Dev, EngIx, J, "page fault, hardware watchdog");
      /* 看门狗结束的这一项按 TIMEOUT 上报（与超时那一支同名），结果环读状态段时单元仍在运行 */
      vidJobFinish(Dev, EngIx, J, RKG_VID_JOB_TIMEOUT, NULL, 1u, &Status);
      vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_FAULT);
      return;
    }
    if (Act == RKG_VID_PFA_COUNT) {
      InterlockedIncrement(&E->VidPfDuringReset);  /* 等看门狗期间又报的故障：只计数，不改屏蔽、不报 */
    }
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    return;
  }
  /* 描述的 JudgeAfterStart 为真时（编码核）判定之前要确认启动位已经写出：编码的启动序列里 0x020（中断使能）在 0x028
     （清全部中断）之前写，那一段里 0x02C 上的位可能还是上一个作业留下的（RkgVidVencJudgeGate 的说明）。那一段丢掉，
     不判给在飞作业，也不留日志——下一次中断会带新的位 */
  if ((D->JudgeAfterStart != FALSE) && (RkgVidVencJudgeGate(1u, 1u, S.T0) == 0u)) {
    KeReleaseSpinLock(&E->VidJobLock, Irql);
    return;
  }
  (VOID)RkgVidJobJudge(Job, Status, Fault, &Jd);
  /* 诊断：记下最近一次判过的状态读数，RkgVidJobsLog 打它。这里是无条件写——状态为 0 而只有 IOMMU 报故障时，"最近的
     状态一位都没置"就是事实；超时那一条不经过这里（定时器判，不读状态），因此那种情况下留着的是上一个作业的位 */
  InterlockedExchange(&E->VidLastStatus, (LONG)Status);
  if (Jd.Verdict == RKG_VID_JOB_FAULT) {
    J->Flags |= RKG_VID_JOB_F_FAULT;               /* 作业留在队首，等待复位路径上报；记录此刻的状态读数供解码结果环使用 */
    J->FaultStatus = Status;
    J->FaultMmu = (D->ShadFmt == RKG_VID_HELD_FMT_VSI) ? FaultIst : Fault;
    InterlockedExchange(&E->VidJobBlocked, 1);
  } else if (Jd.Verdict != RKG_VID_JOB_NONE) {
    /* 解码核的出错状态字在出队之前读：此刻"在执行"仍为 1，别的处理器上的推队列不会启动下一个作业，读到的一定是
       这个作业留下的值。出队并清"在执行"之后再读，下一个作业可能已经开始 */
    if (D->DecErrSnap != NULL) {
      D->DecErrSnap(Dev, &DecErr);
      Err = &DecErr;
      /* 结果环要的码流错误随作业锁存：结果环在放锁之后由 vidJobFinish 写，那时寄存器可能已属于下一个作业 */
      J->HaveDecErr = RkgVidDecErrRead(&DecErr);
      J->DecStreamErr = RkgVidDecStreamErr(&DecErr, Status);
      J->DecErrMbs = J->HaveDecErr ? DecErr.ErrMbCount : 0u;   /* 没读到出错状态字时为 0，不存占位的全 1 */
    }
    if (D->EncSnap != NULL) {
      D->EncSnap(Dev, J, Jd.Verdict, &Status);
    }
    /* SRAM 行缓冲的读回：本引擎第一个替换过行缓冲地址、判为完成的作业，在出队与启动下一个之前读一次十个行缓冲寄存器。
       与出错状态字同一个位置（"在执行"仍为 1、寄存器里还是这个作业的值），只读寄存器；行在放锁之后写 */
    if ((Jd.Verdict == RKG_VID_JOB_DONE) && ((J->Flags & RKG_VID_JOB_F_RCB) != 0u) && (D->Rcb != NULL) &&
        (J->RcbSteps != 0u) && (E->RcbReadback == 0)) {
      E->RcbReadback = 1;                          /* 每个引擎一次：启动设备与 RkgVidJobInit 都清零 */
      RcbShow = vidJobRcbRead(Dev, EngIx, J, &RcbRead);
    }
    /* 作业后补软复位（作业描述的 AfterResetIfClear，只在判为完成时）：同样在出队之前做——"在执行"仍为 1，别的处理器上
       的推队列不会在复位当中启动下一个作业。此刻持 VidJobLock，IRQL 是 DISPATCH：入口只写寄存器与有界的短轮询。
       失败时在同一段锁里置"等复位"，放锁之后推队列也不会再启动；描述要补而没有入口时同样按失败处理 */
    if ((Jd.Verdict == RKG_VID_JOB_DONE) && (RkgVidJobAfterReset(Job, Status) != 0u)) {
      SoftRc = (D->JobSoftReset != NULL) ? D->JobSoftReset(Dev) : STATUS_NOT_IMPLEMENTED;
      if (!NT_SUCCESS(SoftRc)) {
        InterlockedExchange(&E->VidJobBlocked, 1);
      }
    }
    /* 失败作业的同步软复位（引擎描述的 FailSoftReset，只有两个编码核有）：判为失败或硬件超时、本引擎没有复位在排队或
       执行、整卡复位没有进行、也不在"等复位"时（RkgVidFailSoftRst），同样在出队之前、持锁做。结果已由上面的 EncSnap
       锁存。成功时放锁之后报失败、直接推队列，不置"复位待处理"：紧随其后到达的提交照常入队执行，不必等复位
       工作项做完；同一段锁里丢掉本引擎残留的状态待处理位（FailPendDrop，原因见 RkgVidFailEnd），下一个作业不会被
       失败那一帧迟到的位判掉。失败时在锁内置"等复位"，放锁之后走下面的异步复位路径 */
    if (RkgVidFailSoftRst((D->FailSoftReset != NULL) ? 1u : 0u, Jd.Verdict, Ask,
                          ((Dev->Eng != NULL) && (Dev->Eng->Tdr.Active != 0)) ? 1u : 0u,
                          (InterlockedCompareExchange(&E->VidJobBlocked, 0, 0) != 0) ? 1u : 0u) != 0u) {
      FailEnd = RkgVidFailEnd(1u, NT_SUCCESS(D->FailSoftReset(Dev)) ? 1u : 0u);
      if ((FailEnd & RKG_VID_FAIL_END_BLOCK) != 0u) {
        InterlockedExchange(&E->VidJobBlocked, 1);
      }
      if (((FailEnd & RKG_VID_FAIL_END_DROP) != 0u) && (D->FailPendDrop != NULL)) {
        D->FailPendDrop(Dev);
      }
      FailSync = ((FailEnd & RKG_VID_FAIL_END_PUMP) != 0u) ? 1u : 0u;
    }
    RemoveEntryList(&J->Link);
    InterlockedDecrement(&E->VidQueueDepth);
    InterlockedIncrement(&E->VidReportHold);       /* 出队待报：vidJobFinish 上报之后减一 */
    InterlockedExchange(&E->VidJobBusy, 0);
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);

  switch (Jd.Verdict) {
  case RKG_VID_JOB_NONE:
    /* 这一批位不结束作业（编码核 0 只有链表节点完成、安全清除完成一类的位；vdec0 与 AV1 只在读数为 0 时）：作业继续
       跑，等下一次中断或软件超时 */
    break;
  case RKG_VID_JOB_DONE:
    /* 本引擎第一个替换过行缓冲地址的作业：读回行排在完成行之前（两者都在上报完成与启动下一个之前） */
    if (RcbShow != 0u) {
      vidJobRcbReadLog(Dev, EngIx, &RcbRead);
    }
    /* 描述有结果环时先读状态段写进结果环，再上报 */
    if (!NT_SUCCESS(SoftRc)) {
      /* 作业本身已完成、结果可用，照常报完成；单元没有复位干净，按引擎错误排一次复位（与失败那一支同一顺序：先写行、
         再报完成、后排复位），复位完成之前不启动下一个 */
      vidJobSoftRstFail(Dev, EngIx, &S, Status, SoftRc);
      vidJobFinish(Dev, EngIx, J, Jd.Verdict, Err, 1u, &Status);
      vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_ERROR);
      break;
    }
    vidJobFinish(Dev, EngIx, J, Jd.Verdict, Err, 1u, &Status);
    vidJobPump(Dev, EngIx);
    break;
  case RKG_VID_JOB_FAIL:
  case RKG_VID_JOB_TIMEOUT:
    /* 错误位与硬件超时：这一帧的结果不可用。写一行 E 记下哪几位置起（行文与读数按引擎），上报完成（系统按栅栏号
       推进），之后按两条路之一复位：
       - 锁内的同步软复位已成功（FailSync，两个编码核）：单元已经复位，直接推队列，与厂商在失败任务收尾时先同步复位、
         再标完成同一次序。
       - 其余：置"等复位"，再排一次复位（原因"解码器错误"，编码核写 encoder error）。复位由本模块自己排：不排的话
         下一个作业停在"等复位"，节点两秒之后被系统判超时（TDR），系统做单引擎复位并把提交它的设备置为出错，那个设备
         之后的每次提交都返回 STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE。先报完成、后排复位：先排复位可能让复位工作项
         在别的处理器上推进队列，后面的栅栏号先于本作业报出。从排上复位到复位工作项做完第 5 步，本引擎的提交照常入队、
         不启动（RkgVidSubmitPlan 的 HOLD），复位成功之后由第 6 步按序启动；用户态在本作业的栅栏完成之后立即提交的
         下一帧落在这一段里 */
    {
      RKG_ETW_VID_JOB_FAIL Etf;

      InterlockedIncrement(&E->VidJobFail);
      D->Log->Fail(Dev, &S, Jd.Verdict, Status, Jd.FailBits, Err);
      if (Jd.Verdict == RKG_VID_JOB_TIMEOUT) {
        vidJobTmoReadout(Dev, EngIx, J, Status, Jd.FailBits);   /* 只多一行 W：硬件超时的归属读数 */
      }
      /* VideoJobFailed 事件：上一行失败日志的结构化副本。同一位置（失败日志之后、排复位之前）、同一 IRQL（DISPATCH，
         DPC）、同一组取值（栅栏号、判定值与状态读数；原因值 0～4 与日志行的判定名一一对应，见 etw.h） */
      RkgEtwVidJobFailFill(vidJobNodeOf(Dev, EngIx), (uint32_t)Jd.Verdict, (uint32_t)S.FenceId, Status, &Etf);
      RkgEtwVideoJobFail(&Etf);
    }
    if (FailSync == 0u) {
      InterlockedExchange(&E->VidJobBlocked, 1);
    }
    vidJobDump(Dev, EngIx, J, RkgVidJobVerdictName(Jd.Verdict));   /* J 已经出队，归本函数独占，完成之后释放 */
    /* 结果环：错误位与硬件超时也在上报之前写一项（有 EncSnap 的引擎用锁内的锁存值，其余此时读状态段，单元仍在运行） */
    vidJobFinish(Dev, EngIx, J, Jd.Verdict, Err, 1u, &Status);
    if (FailSync != 0u) {
      vidJobPump(Dev, EngIx);
      break;
    }
    vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_ERROR);
    break;
  default:                                         /* RKG_VID_JOB_FAULT：作业留在队首 */
    /* 页错误或总线错。作业留在队首、这里不报完成——它的栅栏号要等复位之后按故障上报推进；本引擎的后续作业与全部栅栏
       在这里停住，直到复位或下电/进程销毁的清队列（RkgVidJobPurge）动手。
       归属：故障属于读出这几组寄存器的那个引擎，肇事作业是它的队首。上报要经同步例程、要 PASSIVE，因此只把值拷进
       本引擎的字段（vidPfScene）：先由复位路径清队列时报完成，再在那里报页错误。描述的 PfWaitEnd 为假时随即排本引擎
       的复位；为真时（编码核）作业照常执行到硬件看门狗或软件超时，之后由上面已判故障那一支或超时那一支按失败上报
       并复位。复位期间到达的故障只计数——它属于下一个作业 */
    InterlockedIncrement(&E->VidJobFail);
    if ((D->Log->PfHit != NULL) && (InterlockedCompareExchange(&E->VidFaultLogged, 1, 0) == 0)) {
      D->Log->PfHit(Dev, EngIx, &S, Status, Fault);
    }
    Act = RkgVidPfAction((D->PfWaitEnd != FALSE) ? 1u : 0u, 1u, Ask, F.Kind, 0u, 0u);
    if (Act == RKG_VID_PFA_REPORT) {
      vidPfScene(Dev, EngIx, &S, &F, Group, Status);
      if (D->PfWaitEnd == FALSE) {
        vidRstRequest(Dev, EngIx, RKG_VID_RST_WHY_FAULT);
      }
    } else {
      InterlockedIncrement(&E->VidPfDuringReset);
      if ((D->Log->PfInReset != NULL) && (InterlockedCompareExchange(&E->VidPfResetShown, 1, 0) == 0)) {
        D->Log->PfInReset(Dev, EngIx, &F, Group);
      }
    }
    break;
  }
}

// vdec0 的 DPC 入口（hw.c 调用它之后才调 RkgVidDpc）：取走 0x380 与两组 INT_STATUS 的待处理读数并交接给 RkgVidDpc，
//   再把同一份读数交给按引擎的判定。本函数之后到达的位留在待处理位里，等下一次 DPC（ISR 每次都排 DPC）。
//   vdec1、VDPU121、rkjpegd、VEPU121 四核、RGA3 两核与 IEP2 的待处理位（IrqPendVdec1、IrqPendV121、IrqPendJpgd、每核
//   的 IrqPendJpege 与 IrqPendRga3、IrqPendIep2 及各自的 INT_STATUS，各自的 ISR 并进来的）也在这里由 vidVdec1JobDpc、
//   vidV121JobDpc、vidJpgdJobDpc、vidJpegeJobDpc、vidRga3JobDpc、vidIep2JobDpc 取走：判各自的引擎并交接计数。这些
//   函数是那些字段唯一的取走者，取走之后到达的位同样留给下一次 DPC
VOID
RkgVidJobDpc (PGPU_DEVICE Dev)
{
  RKG_VID_JOB_ENG *E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  uint32_t     Status;
  uint32_t     Fault = 0u;
  uint32_t     FaultIst = 0u;
  uint32_t     FaultGroup = 0u;
  ULONG        I;

  /* 取走 0x380 的待处理位并交给交接字段：RkgVidDpc（同一轮里排在本函数之后）只计这个字段，
     一份位因此只判一次、只计一次 */
  Status = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendVdec0, 0);
  if (Status != 0u) {
    InterlockedOr(&E0->VidJobTakeVdec0, (LONG)Status);
  }
  for (I = 0ul; I < RKG_VID_MMU_GROUPS; I++) {
    LONG Ist = InterlockedExchange(&Dev->Vid.IrqPendMmu[I], 0);

    if (Ist != 0) {
      InterlockedOr(&E0->VidJobTakeMmu[I], Ist);     /* 同样交给 RkgVidDpc 计数，一组一份 */
      if (FaultIst == 0u) {
        FaultIst = (uint32_t)Ist;                    /* 归属取第一组：两组同时报故障时按组 0 的现场上报 */
        FaultGroup = (uint32_t)I;
      }
      Fault |= (uint32_t)Ist;
    }
  }
  if (Status != 0u || Fault != 0u) {
    vidJobDpcRun(Dev, RKG_VID_ENGINE_VDEC0, Status, Fault, FaultIst, FaultGroup);
  }
  vidVdec1JobDpc(Dev);                               /* vdec1（引擎 3）：取走、判定并计数 */
  vidV121JobDpc(Dev);                                /* VDPU121（引擎 5）：取走、判定并交接计数 */
  vidJpgdJobDpc(Dev);                                /* rkjpegd（引擎 6）：取走、判定并交接计数 */
  vidJpegeJobDpc(Dev);                               /* VEPU121 四核（引擎 7～10）：取走、判定并交接计数 */
  vidRga3JobDpc(Dev);                                /* RGA3 两核（引擎 11、12）：取走、判定并计数 */
  vidIep2JobDpc(Dev);                                /* IEP2（引擎 13）：取走、判定并计数 */
}

// VEPU121 一个核的 DPC 分支：取走它的 0x1B4 与一组 INT_STATUS 的待处理读数，交接给本核引擎的 VidJobTakeVdec0 /
//   VidJobTakeMmu[0] 供 video_jpege_hw.c 的 RkgVidJpegeDpc 计数，再交给本核引擎的作业判定（vidJobDpcRun；引擎描述
//   vidEngDesc[RKG_VID_ENGINE_JPEGE0 + Core] 的窗口、作业描述与故障解码是它自己的）。本函数是这两个待处理字段唯一的
//   取走者：一份位只判一次、只计一次（与 vdec0、VDPU121 的做法相同）。没有在飞作业时 vidJobDpcRun 不动队列：状态位只
//   计数，故障按"没有作业"计数并写一行 W；页错误时另排一次本核引擎的复位（ISR 已把那一组的屏蔽写 0）。四个核上电而
//   各自的节点没有报出（没有上下文）时同样走这一支
static VOID
vidJpegeCoreJobDpc (PGPU_DEVICE Dev, uint32_t Core)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[RKG_VID_ENGINE_JPEGE0 + Core];
  uint32_t         Status;
  uint32_t         Fault;

  Status = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendJpege[Core], 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendJpegeMmu[Core], 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  /* 交接给计数的那一侧（RkgVidJpegeDpc 在同一个 DPC 里随后取走这两个字段）。取走与交接之间到达的位留在 IrqPend*，
     下一次 DPC 再判，不会被这一次一并计掉 */
  InterlockedOr(&E->VidJobTakeVdec0, (LONG)Status);
  InterlockedOr(&E->VidJobTakeMmu[0], (LONG)Fault);
  vidJobDpcRun(Dev, RKG_VID_ENGINE_JPEGE0 + Core, Status, Fault, Fault, 0u);
}

// VEPU121 四核的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH，排在 video_jpege_hw.c 的 RkgVidJpegeDpc 之前）：按核号
//   0～3 依次取走、判定并交接计数。核号是唯一的差别，循环体不按核号分支
static VOID
vidJpegeJobDpc (PGPU_DEVICE Dev)
{
  uint32_t Core;

  for (Core = 0u; Core < RKG_VID_JPEGE_CORES; Core++) {
    vidJpegeCoreJobDpc(Dev, Core);
  }
}

// VDPU121 的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH，排在 video_v121_hw.c 的 RkgVidV121Dpc 之前）：取走它的 0x4DC 与
//   一组 INT_STATUS 的待处理读数，交接给引擎 5 的 VidJobTakeVdec0 / VidJobTakeMmu[0] 供 RkgVidV121Dpc 计数，再交给引擎 5
//   的作业判定（vidJobDpcRun；引擎描述 vidEngDesc[RKG_VID_ENGINE_VDPU121] 的窗口、作业描述与故障解码是它自己的）。
//   本函数是这两个待处理字段唯一的取走者：一份位只判一次、只计一次（与 vdec0 的做法相同）。没有在飞作业时
//   vidJobDpcRun 不动队列：状态位只计数，故障按"没有作业"计数并写一行 W；页错误时另排一次引擎 5 的复位（ISR 已把
//   那一组的屏蔽写 0）。VDPU121 由 VideoLegacy 上电而不收作业（没有上下文）时同样走这一支
static VOID
vidV121JobDpc (PGPU_DEVICE Dev)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[RKG_VID_ENGINE_VDPU121];
  uint32_t         Status;
  uint32_t         Fault;

  Status = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendV121, 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendV121Mmu, 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  /* 交接给计数的那一侧（RkgVidV121Dpc 在同一个 DPC 里随后取走这两个字段）。取走与交接之间到达的位留在 IrqPend*，
     下一次 DPC 再判，不会被这一次一并计掉 */
  InterlockedOr(&E->VidJobTakeVdec0, (LONG)Status);
  InterlockedOr(&E->VidJobTakeMmu[0], (LONG)Fault);
  vidJobDpcRun(Dev, RKG_VID_ENGINE_VDPU121, Status, Fault, Fault, 0u);
}

// rkjpegd 的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH，排在 video_jpgd_hw.c 的 RkgVidJpgdDpc 之前）：取走它的 0x004 与
//   一组 INT_STATUS 的待处理读数，交接给引擎 6 的 VidJobTakeVdec0 / VidJobTakeMmu[0] 供 RkgVidJpgdDpc 计数，再交给引擎 6
//   的作业判定（vidJobDpcRun；引擎描述 vidEngDesc[RKG_VID_ENGINE_JPEGD] 的窗口、作业描述与故障解码是它自己的）。
//   本函数是这两个待处理字段唯一的取走者：一份位只判一次、只计一次（与 vdec0、VDPU121 的做法相同）。没有在飞作业时
//   vidJobDpcRun 不动队列：状态位只计数，故障按"没有作业"计数并写一行 W；页错误时另排一次引擎 6 的复位（ISR 已把那一
//   组的屏蔽写 0）。rkjpegd 由 VideoJpeg 上电而不收作业（没有上下文）时同样走这一支
static VOID
vidJpgdJobDpc (PGPU_DEVICE Dev)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid.Eng[RKG_VID_ENGINE_JPEGD];
  uint32_t         Status;
  uint32_t         Fault;

  Status = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendJpgd, 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendJpgdMmu, 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  /* 交接给计数的那一侧（RkgVidJpgdDpc 在同一个 DPC 里随后取走这两个字段）。取走与交接之间到达的位留在 IrqPend*，
     下一次 DPC 再判，不会被这一次一并计掉 */
  InterlockedOr(&E->VidJobTakeVdec0, (LONG)Status);
  InterlockedOr(&E->VidJobTakeMmu[0], (LONG)Fault);
  vidJobDpcRun(Dev, RKG_VID_ENGINE_JPEGD, Status, Fault, Fault, 0u);
}

// vdec1 的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH）：取走 vdec1 的 0x480 与两组 INT_STATUS 的待处理读数，
//   交给引擎 3 的作业判定（vidJobDpcRun；引擎描述 vidEngDesc[RKG_VID_ENGINE_VDEC1] 的窗口、作业描述与故障解码
//   是 vdec1 自己的），随后按 vdec0 的同一张解码表逐位计数并写第一行（行文固定，探针与记录按行找）。本函数是这三个
//   待处理字段唯一的取走者：DPC 里没有别的函数读或清它们，一份位因此只判一次、只计一次。
//   判定放在计数之前（vdec0 的次序也是判定在前、RkgVidDpc 计数在后）。没有待处理的读数时什么都不做。
//   没有在飞作业时（例如 VideoEnable 为 0 而 VideoDec1 为 1：vdec1 上电却不收作业）vidJobDpcRun 不动队列、不报
//   完成：状态位只计数，故障按"没有作业"计数并写一行 W（只写第一次）；页错误时另排一次引擎 3 的复位（ISR 已把两组
//   屏蔽写 0，复位重新打开分页并补写屏蔽，与 vdec0 同一规则；复位工作项由上电链建立）
static VOID
vidVdec1JobDpc (PGPU_DEVICE Dev)
{
  // 0x480 的位义与 vdec0 相同（同一 IP，布局相同）：名称表与解码用 vdec0 的同一套（RkgVidVdec0StBits）
  static PCSTR const Vdec1Name[RKG_VID_VDEC0_ST_COUNT] = {
    "ready", "bus", "error", "timeout", "buffer empty", "colmv ref error", "cabac end", "soft reset ready"
  };
  static PCSTR const FaultName[RKG_VID_IRQ_KIND_COUNT] = { "page fault read", "page fault write", "bus error" };
  RKG_VID_MMU_FAULT F;
  LONG              GrpIst[RKG_VID_MMU_GROUPS];
  uint32_t          Idx[RKG_VID_VDEC0_ST_COUNT];
  uint32_t          Kinds;
  uint32_t          N;
  uint32_t          I;
  uint32_t          K;
  uint32_t          Status;
  uint32_t          Fault = 0u;
  uint32_t          FaultIst = 0u;
  uint32_t          FaultGroup = 0u;

  /* 取走待处理读数：判定与计数各一次。取走与判定之间到达的位留给下一次 DPC（ISR 每次都排 DPC） */
  Status = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendVdec1, 0);
  for (I = 0ul; I < RKG_VID_MMU_GROUPS; I++) {
    GrpIst[I] = InterlockedExchange(&Dev->Vid.IrqPendVdec1Mmu[I], 0);
    if (GrpIst[I] != 0) {
      if (FaultIst == 0u) {
        FaultIst = (uint32_t)GrpIst[I];              /* 归属取第一组：两组同时报故障时按组 0 的现场上报 */
        FaultGroup = (uint32_t)I;
      }
      Fault |= (uint32_t)GrpIst[I];
    }
  }
  if (Status != 0u || Fault != 0u) {
    vidJobDpcRun(Dev, RKG_VID_ENGINE_VDEC1, Status, Fault, FaultIst, FaultGroup);
  }
  /* 逐位计数与第一行：读数已取走，这里只计这一份 */
  if (Status != 0u) {
    InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqVdec1DpcCount);
    N = RkgVidVdec0StBits(Status, Idx);
    for (I = 0u; I < N; I++) {
      InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqVdec1Count[Idx[I]]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid.IrqVdec1Shown[Idx[I]], 1, 0) == 0) {
        GpuLog('D', "video: vdec1 status bit %lu (%s) set, 0x380 = 0x%08x (first time; later ones are only counted)",
               (ULONG)(Idx[I] + RKG_VID_VDEC0_ST_FIRST), Vdec1Name[Idx[I]], Status);
      }
    }
  }
  for (I = 0ul; I < RKG_VID_MMU_GROUPS; I++) {
    if (GrpIst[I] == 0) {
      continue;
    }
    InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqVdec1DpcCount);
    RkgVidMmuFault((uint32_t)GrpIst[I], Dev->Vid.IrqVdec1Status[I], Dev->Vid.IrqVdec1Iova[I], &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) == 0u) {
        continue;
      }
      InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqVdec1MmuCount[I][K]);
      if (InterlockedCompareExchange((volatile LONG *)&Dev->Vid.IrqVdec1MmuShown[I][K], 1, 0) == 0) {
        GpuLog('E', "video: vdec1 group %lu %s at iova 0x%08x (INT_STATUS 0x%08x, STATUS 0x%08x; first time, later "
               "ones are only counted)", (ULONG)I, FaultName[K], F.Iova, (uint32_t)GrpIst[I],
               Dev->Vid.IrqVdec1Status[I]);
      }
    }
  }
}

// RGA3 两核的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH）：取走每核的 INT_RAW 与一组 INT_STATUS 的待处理读数，交给
//   本核引擎（RKG_VID_ENGINE_RGA3_0 + Core）的作业判定（vidJobDpcRun；引擎描述 vidEngDesc 的窗口、作业描述与故障
//   解码是本核自己的），随后按故障解码的记法把 IOMMU 一组的读数按种类计数（IrqRga3MmuCount，复位完成一行与诊断写
//   它）。本函数是这两个待处理字段唯一的取走者：一份位只判一次、只计一次（与 vdec0、vdec1 的做法相同）。
//   没有在飞作业时 vidJobDpcRun 不动队列：状态位只计数，故障按"没有作业"计数并写一行 W（只写第一次）；页错误时另排
//   一次本核引擎的复位（ISR 已把那一组的屏蔽写 0，复位重新打开分页并补写屏蔽，与 vdec0 同一规则；复位工作项由上电
//   链建立）。两核上电而 "RGA3" 节点没有报出（没有上下文）时同样走这一支
static VOID
vidRga3CoreJobDpc (PGPU_DEVICE Dev, uint32_t Core)
{
  RKG_VID_MMU_FAULT F;
  uint32_t          Status;
  uint32_t          Fault;
  uint32_t          Kinds;
  uint32_t          K;

  if (Core >= RKG_VID_RGA3_CORES) {
    return;
  }
  /* 取走待处理读数：判定与计数各一次。取走与判定之间到达的位留给下一次 DPC（ISR 每次都排 DPC） */
  Status = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendRga3[Core], 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendRga3Mmu[Core], 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  if (Status != 0u || Fault != 0u) {
    vidJobDpcRun(Dev, RKG_VID_ENGINE_RGA3_0 + Core, Status, Fault, Fault, 0u);
  }
  /* 逐种类的页错误计数：读数已取走，这里只计这一份（故障的解码读 ISR 记下的那一核的组，与判定同一现场） */
  if (Fault != 0u) {
    vidEngRga3FaultCore(Dev, Core, Fault, &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) != 0u) {
        InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqRga3MmuCount[Core][K]);
      }
    }
  }
}

// RGA3 两核的 DPC 入口：按核号 0～1 依次取走、判定并计数。核号是唯一的差别，循环体不按核号分支
static VOID
vidRga3JobDpc (PGPU_DEVICE Dev)
{
  uint32_t Core;

  for (Core = 0u; Core < RKG_VID_RGA3_CORES; Core++) {
    vidRga3CoreJobDpc(Dev, Core);
  }
}

// IEP2 的 DPC 分支（RkgVidJobDpc 末尾调用，DISPATCH）：取走 INT_STS 的待处理位与一组 INT_STATUS 的待处理读数，交给
//   引擎 13 的作业判定（vidJobDpcRun；引擎描述 vidEngDesc[RKG_VID_ENGINE_IEP2] 的窗口、作业描述与故障解码是它自己
//   的），随后按故障解码的记法把这一组的页错误按种类计数（IrqIep2MmuCount，复位完成一行写它）。本函数是这两个待处理
//   字段唯一的取走者：一份位只判一次、只计一次（与 vdec0、VDPU121、RGA3 的做法相同）。没有在飞作业时 vidJobDpcRun
//   不动队列：状态位只计数，故障按"没有作业"计数并写一行 W（只写第一次）；页错误之后作业不立刻复位，等硬件超时把它
//   结束（描述的 PfWaitEnd，照厂商），之后由复位工作项复位。IEP2 上电而 "IEP2" 节点没有报出（没有上下文）时同样走
//   这一支
static VOID
vidIep2JobDpc (PGPU_DEVICE Dev)
{
  RKG_VID_MMU_FAULT F;
  uint32_t          Status;
  uint32_t          Fault;
  uint32_t          Kinds;
  uint32_t          K;

  Status = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendIep2, 0);
  Fault = (uint32_t)InterlockedExchange(&Dev->Vid.IrqPendIep2Mmu, 0);
  if (Status == 0u && Fault == 0u) {
    return;
  }
  vidJobDpcRun(Dev, RKG_VID_ENGINE_IEP2, Status, Fault, Fault, 0u);
  // 逐种类的页错误计数：读数已取走，这里只计这一份（故障的解码读 ISR 记下的那一组的 STATUS 与故障地址，与判定同一现场）
  if (Fault != 0u) {
    vidEngIep2Fault(Dev, Fault, 0u, &F);
    Kinds = RkgVidIrqFaultKinds(&F);
    for (K = 0u; K < RKG_VID_IRQ_KIND_COUNT; K++) {
      if ((Kinds & (1u << K)) != 0u) {
        InterlockedIncrement((volatile LONG *)&Dev->Vid.IrqIep2MmuCount[K]);
      }
    }
  }
}

// AV1 的 DPC 入口（video_av1_hw.c 的 RkgVidAv1Dpc 取走待处理位之后调用）：把 swreg1 与 VSI 0x384 的读数交给按引擎的
//   判定。VSI 的三个状态位不区分种类，任一置起都按 RKG_VID_JOB_MMU_FAULT 交给 RkgVidJobJudge；同时把 0x384 的
//   原值作为故障状态传给 vidJobDpcRun（引擎 1 用 RkgVidVsiFault 解出种类与地址，地址取 ISR 记下的 0x380 读数）。
//   故障的种类、地址、进程与上下文归属见 VID-ENG-RST 与 VID-MMU-PF。没有待处理位时什么都不做。
VOID
RkgVidAv1JobDpc (PGPU_DEVICE Dev, uint32_t Sw1, uint32_t Ist)
{
  uint32_t Fault = ((Ist & RKG_VID_VSI_IRQ_MASK) != 0u) ? RKG_VID_JOB_MMU_FAULT : 0u;

  if (Sw1 == 0u && Fault == 0u) {
    return;
  }
  vidJobDpcRun(Dev, RKG_VID_ENGINE_AV1, Sw1, Fault, Ist, 0u);
}

// 编码核 0 的 DPC 入口（video_venc_hw.c 的 RkgVidVencDpc 取走待处理位之后调用）：把 0x02C 的读数与两组的故障读数
//   交给按引擎的判定。Stat 为 0 而故障非 0 时同样进入（只有 IOMMU 报页错误、0x02C 一位没置）。故障的种类、地址、
//   进程与上下文归属见 VID-MMU-PF 的编码核一节：故障之后作业不立刻复位，等硬件看门狗或软件超时把它结束
//   （video_calc.h 的 RkgVidPfAction，引擎描述的 PfWaitEnd）。没有待处理的读数时什么都不做。
VOID
RkgVidVencJobDpc (PGPU_DEVICE Dev, uint32_t Stat, uint32_t FaultIst, uint32_t FaultGroup, uint32_t Fault)
{
  if ((Stat == 0u) && (Fault == 0u)) {
    return;
  }
  vidJobDpcRun(Dev, RKG_VID_ENGINE_VENC0, Stat, Fault, FaultIst, FaultGroup);
}

// 编码核 1 的 DPC 入口（video_venc_hw.c 的 RkgVidVenc1Dpc 取走待处理位之后调用）：与核 0 的 RkgVidVencJobDpc 同一实现，
//   引擎号为 4。引擎描述 vidEngDesc[RKG_VID_ENGINE_VENC1] 给核 1 的窗口、在运行标志、故障解码、页错误现场与结果环，
//   判定、上报与下一个作业的启动都走 vidJobDpcRun 的同一段代码
VOID
RkgVidVenc1JobDpc (struct _GPU_DEVICE *Dev, uint32_t Stat, uint32_t FaultIst, uint32_t FaultGroup, uint32_t Fault)
{
  if ((Stat == 0u) && (Fault == 0u)) {
    return;
  }
  vidJobDpcRun(Dev, RKG_VID_ENGINE_VENC1, Stat, Fault, FaultIst, FaultGroup);
}

// 诊断汇总行（docs\video\engine\jobs\reference.md）：五项按固定顺序打成一行——节点数、作业计数、拒绝计数
//   （校验拒绝与拒绝启动各一档的合计）、超时计数、最后一个作业的状态位。下电链完成与复位完成各调用一次，见
//   video_hw.c 的 RkgVidLifeDown 与下面的 vidRecoverRun。只读 GPU_VIDEO 的计数、不清零；一行一次，不受"同一原因只
//   写第一次"与启动、完成的限次影响，也不必落盘（它跟着的那两行都是 I 级，两份日志里都有）。这行只供事后查日志：
//   gpudiag 的 video_jobs 不解它，读的是 Escape 0xE08 VIDEO_STATE（escape.c 的 RkgEscVideoState）；日志量大时这一行
//   会被覆盖，Escape 读计数本身，不受影响。词与出参 rkgpu_video_state 的字段一一对应，改行文要一起对。
VOID
RkgVidJobsLog (PGPU_DEVICE Dev)
{
  RKG_VID_JOB_ENG *E0 = &Dev->Vid.Eng[RKG_VID_ENGINE_VDEC0];
  ULONG        Reject = 0ul;
  ULONG        NoStart = 0ul;
  ULONG        I;

  /* 汇总行读 vdec0 的队列计数；每个引擎的计数各自一套，AV1 与编码核 0 的不在这一行 */
  for (I = 0ul; I < RKG_VID_REJ_TOTAL; I++) {
    Reject += (ULONG)E0->VidReject[I];
  }
  for (I = 0ul; I < RKG_VID_JOB_GO_TOTAL; I++) {
    NoStart += (ULONG)E0->VidRefused[I];
  }
  GpuLog('I', "vdec: jobs: nodes %lu, submit %lu, ok %lu, start %lu, done %lu, fail %lu, timeout %lu, reject %lu, "
         "nostart %lu, queued %lu, preempt %lu, last 0x%08x",
         (ULONG)Dev->Vid.NodeCount, (ULONG)E0->VidSubmit, (ULONG)E0->VidSubmitOk,
         (ULONG)E0->VidJobStart, (ULONG)E0->VidJobDone, (ULONG)E0->VidJobFail,
         (ULONG)E0->VidTimeout, Reject, NoStart, (ULONG)E0->VidQueueDepth,
         (ULONG)E0->VidPreemptDone, (ULONG)E0->VidLastStatus);
}


// 视频节点的抢占（ddi.c 的 RkgDxgkPreemptCommand 在节点表里有单元的节点上调用）：按节点表取引擎。视频单元没有能
//   中途停下的机制：一帧一旦开始就是不可分割的。请求先记下（单引擎节点记在该引擎的 VidPreemptAsk，两引擎节点在
//   两个引擎的 VidJobLock 内取节点的上报表锁记在 RKG_VID_MC_NODE.Ask），再按 RkgVidPreemptPlan 判一次
//   （vidJobAnswerPreempt）：没有作业在执行时当场应答，并把还没有开始的作业摘下、释放、不报完成；有作业在执行时
//   等它结束——作业的上报（vidJobFinish）与推队列（vidJobPump）都会再判。请求在锁内记下、判定在锁内做，因此不会
//   出现"请求记下之后再也没有人判定、应答悬空"。应答的节点序与入参相同。
//   节点不在表里时（调用点已按节点表分流，不会出现）按参数无效拒绝并写原因。
static volatile LONG vidPreemptBadNode;   // 节点序没有视频引擎的请求（只进日志）

NTSTATUS
RkgVidPreempt (PGPU_DEVICE Dev, UINT NodeOrdinal, UINT PreemptionFenceId, UINT EngineOrdinal)
{
  uint32_t         EngIx = RkgVidJobEngineOfNode(RkgVidNodeTableGet(Dev), (uint32_t)NodeOrdinal);
  RKG_VID_JOB_ENG *E;
  uint32_t         MasterEng;
  uint32_t         SecondEng;
  KIRQL            Irql;
  KIRQL            Irql2;
  KIRQL            Irql3;

  UNREFERENCED_PARAMETER(EngineOrdinal);
  if (EngIx >= (uint32_t)RKG_VID_ENGINE_COUNT) {
    if (InterlockedIncrement(&vidPreemptBadNode) == 1) {
      GpuLog('W', "vdec: preempt fence %u refused: field NodeOrdinal %u has no video engine -> STATUS_INVALID_PARAMETER; "
             "later occurrences of this reason are only counted", PreemptionFenceId, NodeOrdinal);
    }
    return STATUS_INVALID_PARAMETER;
  }
  E = &Dev->Vid.Eng[EngIx];
  RkgVidJobInit(Dev);
  if (vidMcEnginesOf(Dev, (uint32_t)NodeOrdinal, EngIx, &MasterEng, &SecondEng) == FALSE) {
    KeAcquireSpinLock(&E->VidJobLock, &Irql);
    InterlockedExchange(&E->VidPreemptFence, (LONG)PreemptionFenceId);
    InterlockedExchange(&E->VidPreemptAsk, 1);
    KeReleaseSpinLock(&E->VidJobLock, Irql);
  } else {
    /* 两引擎节点：请求在两个引擎锁（引擎号小的先取）之内取上报表锁记下——与推队列的启动（引擎锁内）互斥，
       记下之后开始的启动一定看得到请求 */
    RKG_VID_MC_NODE *M = &Dev->Vid.McNode[(uint32_t)NodeOrdinal];
    uint32_t         Lo = (MasterEng < SecondEng) ? MasterEng : SecondEng;
    uint32_t         Hi = (MasterEng < SecondEng) ? SecondEng : MasterEng;

    KeAcquireSpinLock(&Dev->Vid.Eng[Lo].VidJobLock, &Irql);
    KeAcquireSpinLock(&Dev->Vid.Eng[Hi].VidJobLock, &Irql2);
    KeAcquireSpinLock(&M->Lock, &Irql3);
    M->AskFence = (LONG)PreemptionFenceId;
    M->Ask = 1;
    KeReleaseSpinLock(&M->Lock, Irql3);
    KeReleaseSpinLock(&Dev->Vid.Eng[Hi].VidJobLock, Irql2);
    KeReleaseSpinLock(&Dev->Vid.Eng[Lo].VidJobLock, Irql);
  }
  if (vidJobAnswerPreempt(Dev, EngIx) == FALSE) {
    GpuLog('D', "vdec: preempt fence %u on node %u: a job is in flight (or the engine waits for its reset), answered "
           "when it ends (a decoded frame cannot be stopped halfway); the jobs not yet started are then dropped",
           PreemptionFenceId, NodeOrdinal);
  }
  return STATUS_SUCCESS;
}
