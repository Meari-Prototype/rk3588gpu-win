// dispout_ddc.c：DDC 传输——经本口 hdmi 控制器的 I2CM 读 E-EDID（校验后写进 Tgt[Port] 的缓存），读写显示器上
// I2C 从机 0x54 的 SCDC，按需只读显示器上 I2C 从机 0x3A 的 HDCP 端口，以及诊断 Escape 0xE05 DISP_HDCP 的查询体。
// 文档：DSP-MON-DDCCI、DSP-HDMI-H20
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 寄存器、时序与开发板实测值见 docs/display/monitors/edid/platform.md；SCDC 与高码率见
// docs/display/hdmi/hdmi20-tmds/platform.md；分层与锁序见 docs/display/monitors/edid/design.md。
//
// I2CM 分两层，按厂商驱动 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1085-1121、1137-1340]：
//   * 初始化：软复位、写标准模式的 SCL 计数（I2CM_SM_SCL_CONFIG0）、清 FM_EN、清完成与 NACK。每口一个"已初始化"
//     标记 Disp->DdcI2cmReady[Port]：驱动加载时为 0；PHY 写锁相环、lane 或关断，控制器配置（点亮、换模式、恢复都
//     经过它）与 DDC/CI 切回 HDMI 功能时清 0（RkgDispDdcI2cmInvalidate，不访问寄存器）；下一次事务过了时钟守卫之后
//     做初始化并置 1。读、清与置都在本口 DdcLock 里。
//   * 事务：不软复位，放开完成与 NACK 两位中断，逐字节写从机与字节地址、触发、等完成。超时或 NACK 之后才软复位
//     并重试。动作由纯函数 RkgDispCalcDdcStartActs / RkgDispCalcDdcByteActs 定，主机单测覆盖。
//   * 软复位之后的第一笔在数据进 RDDATA 之前就报完成，读到的是上一次 DDC 读剩下的字节（开发板实测：单字节的 SCDC
//     读四个寄存器拿到同一个字节，读 EDID 之后正好是 EDID 末字节 0x90）。每次软复位（初始化里的与出错后的）之后
//     先读一笔本次事务从机上的只读寄存器并丢掉，等 1 ms 再清完成位；两个口、所有从机同一规则。参考没有这一笔，
//     依据是上述开发板实测。HdmiTestMask 的 bit11 只对 SCDC 事务关掉这一笔（对照用），bit10 写 SCDC 诊断行。
//   * 端口 0：FirstPortModeset = 0 时不访问 hdmi0（SCDC 另有 Port0ScdcWatch 例外）；访问的每个偏移都要在
//     RkgDispCalcHdmi0Access 的白名单里。SCL 计数的偏移 0x0E0 不在名单里，端口 0 不写它、沿用固件留下的时序，
//     第一次跳过时写一行原因。
//   * 时钟守卫：I2CM 只用链路时钟。读 EDID 只要求 CMU_STATUS 的 LINKQP 时钟开着（口关着、PHY 锁相之后
//     CMU_STATUS 为 0x24a 时读到 384 字节，开发板实测）；SCDC 与 HDCP 要求三路全开（它们只在出图的口上有意义）。
//     时钟没开时一个 0xB0 以上的偏移都不碰：PHY 复位中、时钟没开时访问这些偏移会 SError（开发板实测）。守卫在本口
//     DdcLock 里查；PHY 写锁相环、lane 或关断与控制器配置在动寄存器之前同样拿这把锁（RkgDispDdcLinkHold），守卫
//     放行之后到事务做完，本口链路时钟不会被关。
// IRQL：PASSIVE（等 I2C 完成、KeDelayExecutionThread）。
// 锁序：本口一次事务全程持 Disp->DdcLock[Port]。持 Disp->Lock 时可以拿 DdcLock，持 DdcLock 时不许拿 Disp->Lock。
//   读 EDID 写缓存时拿 Disp->Lock，那时 DdcLock 已经放掉。第二个口的读 EDID 都持着 Disp->Lock：接上、启动与被忽略的
//   HPD 脉冲之后的重读经 RkgDispPort1EdidRead，点亮序列（RkgDispModeProgram）在序列内读；持锁挡住提交在读到一半时
//   关 PHY，代价是一次读（最多 2 s）期间提交等着。第一个口的两处（RkgDispPort0Hotplug、RkgDispPort0EdidReadOnce）
//   在 Disp->Lock 之外读。持 Disp->Lock 读时锁序仍是先 Disp->Lock 后 DdcLock，写缓存再拿一次 Disp->Lock 是同一线程
//   重入 KMUTEX，允许。
#include "dispout.h"
#include "dispout_edid.h"                            // 块校验、解析、结果码名（纯函数，不依赖 ntddk.h）
#include "dispout_hdmiqp.h"                          // CMU_STATUS 的偏移与三路时钟的 off 位（纯头）
#include "dispout_ddcci.h"                           // DDC/CI 切回 HDMI 功能后清本口"已初始化"标记的入口
#include "dispout_hdptx.h"                           // RKG_DISP_PHY_PIXEL_MAX_KHZ（只用于下面的编译期断言）

// 收模式的上限构造 RkgDispEdidLimitsFor 按源端上限 600 000 kHz 夹像素时钟；PHY 的像素上限必须是同一个数。
C_ASSERT(RKG_DISP_PHY_PIXEL_MAX_KHZ == RKG_DISP_EDID_SOURCE_MAX_KHZ);

// ---- hdmi 的 I2CM 窗（寄存器事实见 docs/display/monitors/edid/platform.md 的 I2CM 一节） ----------------
#define RKG_DISP_DDC_HDMI_RW_LEN      0x4000u        // 0x0000-0x3FFF：I2CM 0xEC-0x118 + MAINUNIT_1 0x3020-0x302C
#define RKG_DISP_DDC_SYS_GRF_PHYS     0xFD58C000ull  // SYS_GRF（dw-hdmi-qp 的 hpd 状态）
#define RKG_DISP_DDC_SYS_GRF_LEN      0x1000u
#define RKG_DISP_DDC_SOC_STATUS1_OFF  0x384u         // 每字节读前查 HPD（旧显示驱动也先查 HPD）；位按端口取
#define RKG_DISP_DDC_I2CM_SM_SCL      0x0E0u         // I2CM_SM_SCL_CONFIG0：标准模式 SCL 高 [31:16]、低 [15:0] 计数
#define RKG_DISP_DDC_I2CM_CONTROL0    0x0ECu         // 写 1 = I2CM 软复位
#define RKG_DISP_DDC_I2CM_ICTRL0      0x0F4u         // 从机地址 [11:5]、字节地址 [19:12]、读写掩码 [4:1]
#define RKG_DISP_DDC_I2CM_FM_EN       0x00000001u
#define RKG_DISP_DDC_I2CM_WR_MASK     0x0000001Eu
#define RKG_DISP_DDC_I2CM_FM_READ     0x00000004u    // bit2：块内读（从机地址 0x50 与 0x54 都用它）
#define RKG_DISP_DDC_I2CM_EXT_READ    0x00000010u    // bit4：带段指针的扩展读
#define RKG_DISP_DDC_I2CM_FM_WRITE    0x00000002u    // bit1：写（EDK2 的 I2CM_FM_WRITE = BIT(1)）
#define RKG_DISP_DDC_I2CM_SLVADDR     0x00000FE0u
#define RKG_DISP_DDC_I2CM_ADDR        0x000FF000u
#define RKG_DISP_DDC_I2CM_ICTRL1      0x0F8u         // E-DDC 段指针：SEG_ADDR [6:0]、SEG_PTR [14:7]
#define RKG_DISP_DDC_I2CM_SEG_ADDR    0x0000007Fu
#define RKG_DISP_DDC_I2CM_SEG_PTR     0x00007F80u
#define RKG_DISP_DDC_I2CM_WRDATA_0_3  0x0FCu         // 写数据：低 8 位是要写出的那个字节
#define RKG_DISP_DDC_I2CM_RDDATA_0_3  0x10Cu
#define RKG_DISP_DDC_MU1_INT_STATUS   0x3020u
#define RKG_DISP_DDC_MU1_INT_MASK_N   0x3024u
#define RKG_DISP_DDC_MU1_INT_CLEAR    0x3028u
#define RKG_DISP_DDC_I2CM_OP_DONE     0x1u
#define RKG_DISP_DDC_I2CM_READ_REQ    0x2u
#define RKG_DISP_DDC_I2CM_NACK        0x4u
#define RKG_DISP_DDC_I2CM_IRQ_BITS    (RKG_DISP_DDC_I2CM_OP_DONE | RKG_DISP_DDC_I2CM_READ_REQ | RKG_DISP_DDC_I2CM_NACK)
#define RKG_DISP_DDC_ADDR             0x50u          // EDID 的 7 位 I2C 地址
#define RKG_DISP_DDC_SEGMENT_ADDR     0x30u          // 段指针寄存器地址
#define RKG_DISP_DDC_SCDC_ADDR        0x54u          // 显示器 SCDC 的 7 位 I2C 地址
#define RKG_DISP_DDC_SCDC_MAX_BYTES   8u             // 一次 SCDC 读最多几个字节（最长的一段是 0x50～0x55 共 6 个）
#define RKG_DISP_DDC_FLUSH_REG        0x01u          // SCDC 丢弃那一笔读显示器版本：只读、没有副作用（错误计数读了可能清零）
#define RKG_DISP_DDC_SETTLE_US        1000u          // 丢弃那一笔之后等它在总线上走完：单字节读约 0.4 ms（EDID 128 字节 59～80 ms）
#define RKG_DISP_DDC_HDCP_ADDR        0x3Au          // 显示器 HDCP 端口的 7 位 I2C 地址（8 位写法 0x74/0x75）
#define RKG_DISP_HDCP_REG_KSV         0x00u          // Bksv：5 个字节（0x00～0x04），只算 1 的个数，不保存原值
#define RKG_DISP_HDCP_REG_BCAPS       0x40u          // Bcaps：1 个字节（bit6 中继器、bit5 KSV FIFO 就绪）；HDCP 事务丢弃的那一笔也读它
#define RKG_DISP_HDCP_REG_HDCP2VER    0x50u          // HDCP2Version：1 个字节（bit2 = 支持 HDCP 2.2）
#define RKG_DISP_HDCP_KSV_BYTES       5u             // Bksv 的字节数

// 单字节最多 3 次、NACK 后等 10 ms、整次读取 2 s 截止。等一笔完成位的两段（忙等 2 ms、之后睡眠轮询到 20 ms）的
// 常量在 dispout_hdmiqp.h（纯函数 RkgDispCalcDdcWaitStep 与主机单测共用）。
#define RKG_DISP_DDC_BYTE_TRIES       3u
#define RKG_DISP_DDC_NACK_DELAY_MS    10u
#define RKG_DISP_DDC_BUDGET_MS        2000u

// 目标缓存放得下的块数（512 B / 128 B = 4）；解析器允许 8 块（RKG_DISP_EDID_MAX_BLOCKS），两者不同是刻意的。
#define RKG_DISP_DDC_MAX_BLOCKS       (RKG_DISP_EDID_MAX / RKG_DISP_EDID_BLOCK_SIZE)

// 一次传输的状态：映射的两个窗、起始时刻、三个重试计数与失败原因（NULL = 还没失败）。
typedef struct _RKG_DISP_DDC {
  volatile ULONG *Hdmi;        // 本口 HDMI 控制器的 RW 窗（唯一被写的窗口）
  volatile ULONG *SysGrf;      // SYS_GRF 只读页（每字节前查 HPD）
  ULONG64         Start;       // KeQueryInterruptTime（100 ns）
  ULONG           Port;        // 本口的端口号（HPD 位与访问检查按它取）
  ULONG           Timeouts;
  ULONG           Nacks;
  ULONG           ByteRetries;
  ULONG           Refused;     // 端口 0：被访问检查拒掉的笔数
  ULONG           RefusedOff;  // 上一次被拒的偏移（同一偏移只写一行日志）
  PCSTR           Fail;        // 失败原因；NULL = 没失败
  ULONG           Why;         // Fail 的归类（RKG_DISP_DDC_FAIL_*），SCDC 的失败行按它去重
  BOOLEAN         NoFlush;     // HdmiTestMask bit11（只对 SCDC）：软复位之后不丢弃一笔
  BOOLEAN         Diag;        // HdmiTestMask bit10：丢弃那一笔多读两次 RDDATA，供诊断行用（只对 SCDC）
  BOOLEAN         SegUsed;     // 这次事务改过段指针（读 EDID 第 2 块起），收尾时恢复 Ctrl1Orig
  ULONG           Ctrl1Orig;   // 改段指针之前的 I2CM_INTERFACE_CONTROL1
  ULONG           FlushSlave;  // 丢弃那一笔的 7 位从机地址（本次事务的从机）
  ULONG           FlushReg;    // 丢弃那一笔读的寄存器号
  // 最后一笔字节级传输的原值（诊断行用；记它们不多访问任何寄存器）
  ULONG           LastIctrl0;  // 触发那一笔写进 0xF4 的值
  ULONG           LastStatus;  // 等到的 MAINUNIT_1_INT_STATUS 三位（0 = 超时）
  ULONG           LastPolls;   // 等到完成位用了几次 50 µs 轮询
  ULONG           LastRdData;  // 取数时 RDDATA 的原值
  // 最后一笔丢弃传输的原值（Diag 时才读两次 RDDATA）
  ULONG           FlushIctrl0;
  ULONG           FlushStatus;
  ULONG           FlushPolls;
  ULONG           FlushRdData; // 等到完成位时的 RDDATA
  ULONG           FlushLate;   // 等满 1 ms 之后的 RDDATA：与上一格不同就说明完成位来得比数据早
  ULONG           Flushes;     // 这次事务做了几笔丢弃传输（初始化一笔，出错软复位之后各一笔）
} RKG_DISP_DDC, *PRKG_DISP_DDC;

// 读取缓冲（池分配，不压栈：512 B 字节 + 32 个模式约 0.9 KB）
typedef struct _RKG_DISP_DDC_BUF {
  UCHAR              Edid[RKG_DISP_EDID_MAX];
  RKG_DISP_EDID_MODE Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_INFO Info;
  uint32_t           ModeCount;   // Modes 的有效项数（RkgDispDdcLogEdid 的解析结果）
} RKG_DISP_DDC_BUF, *PRKG_DISP_DDC_BUF;

// 端口 0 的控制器访问检查：hdmi0 只访问第二个口已经访问过的偏移（读了会挂住总线的 0x40/0x148/0x804 不在名单里，
// 0xEC 只写不读）。端口 1 的访问已通，不走这道检查。被拒时按偏移各写一行日志并把本次读取判失败：
// 偏移写错是代码问题，不能靠"跳过这一笔"接着读下去。Write != 0 表示写。
static BOOLEAN
RkgDispDdcAccess (PRKG_DISP_DDC D, ULONG Off, ULONG Write)
{
  uint32_t Rej;

  if (D->Port != RKG_DISP_PORT0) {
    return TRUE;
  }
  Rej = RkgDispCalcHdmi0Access(Off, Write);
  if (Rej == RKG_DISP_HDMI0_ACCESS_OK) {
    return TRUE;
  }
  D->Refused++;
  if (D->RefusedOff != Off) {
    D->RefusedOff = Off;
    GpuLog('E', RKG_DISP_LOG_DDC " port 0 offset 0x%03x: %s offset refused: %s (access check #%u)", Off,
           (Write != 0) ? "write" : "read", RkgDispCalcHdmi0AccessName(Rej), D->Refused);
  }
  if (D->Fail == NULL) {
    D->Fail = "controller offset refused by the access check";
    D->Why = RKG_DISP_DDC_FAIL_REFUSED;
  }
  return FALSE;
}

// 本口的 HPD 电平（SYS_GRF +0x384 按端口取位）：1 = 显示器接着。SCDC 的两个入口在传输开始前查一次，低就直接回
// "显示器没接"；每一次字节级传输触发前再查一次，读 EDID 时每读一个字节查一次（拔线立刻中止，不白等超时）。
static ULONG
RkgDispDdcHpdHigh (PRKG_DISP_DDC D)
{
  return (READ_REGISTER_ULONG(&D->SysGrf[RKG_DISP_DDC_SOC_STATUS1_OFF / sizeof(ULONG)]) >>
          RkgDispPortHpdLevelBit[D->Port]) & 1u;
}

static ULONG
RkgDispDdcRead (PRKG_DISP_DDC D, ULONG Off)
{
  if (!RkgDispDdcAccess(D, Off, 0)) {
    return 0;                                      // 读不到就当 0：本次读取已经判失败，这一笔的值不再有人用
  }
  return READ_REGISTER_ULONG(&D->Hdmi[Off / sizeof(ULONG)]);
}

// 本文件唯一的写入口：只写本口 HDMI 控制器的 RW 窗（端口 1 是 0xFDEA0000 起 0x4000，端口 0 是 0xFDE80000）
static VOID
RkgDispDdcWrite (PRKG_DISP_DDC D, ULONG Off, ULONG Val)
{
  if (!RkgDispDdcAccess(D, Off, 1)) {
    return;
  }
  WRITE_REGISTER_ULONG(&D->Hdmi[Off / sizeof(ULONG)], Val);
}

// 读改写（dw-hdmi-qp 的 DwHdmiQpRegMod 同语义）。回写进去的值：诊断行要记触发那一笔的 0xF4，记它不多读一次。
static ULONG
RkgDispDdcMod (PRKG_DISP_DDC D, ULONG Off, ULONG Mask, ULONG Val)
{
  ULONG V = (RkgDispDdcRead(D, Off) & ~Mask) | (Val & Mask);

  RkgDispDdcWrite(D, Off, V);
  return V;
}

// 等本笔传输的完成位或 NACK 位：每等一步读一次 MAINUNIT_1_INT_STATUS，见到就按原值清掉。回那三位（0 = 超时），
// *Polls 写读了几次。每一步是忙等 50 µs 还是睡 1 ms、何时判超时由 RkgDispCalcDdcWaitStep 按实际过去的时间定：正常的
// 一笔在忙等段里结束，超时与卡住的总线在睡眠段里等，不占着 CPU。时间用 KeQueryInterruptTimePrecise 量：
// KeQueryInterruptTime 只在时钟中断时前进，忙等段量不出来。字节读、字节写与丢弃那一笔共用。
// IRQL：PASSIVE。全部调用方都持本口 DdcLock（KMUTEX，取得它本身就要求 IRQL ≤ APC_LEVEL），KeDelayExecutionThread 允许
// 到 APC_LEVEL [SDK: km/wdm.h 的 KeDelayExecutionThread]。
static ULONG
RkgDispDdcWaitDone (PRKG_DISP_DDC D, PULONG Polls)
{
  ULONG64       Start;
  ULONG64       Now;
  ULONG64       Us;
  ULONG         Status = 0;
  uint32_t      Step;
  LARGE_INTEGER Sleep;

  *Polls = 0;
  Sleep.QuadPart = -(LONGLONG)RKG_DISP_DDC_SLEEP_MS * 10000;
  Start = KeQueryInterruptTimePrecise(&Now);
  for (;;) {
    Us = (KeQueryInterruptTimePrecise(&Now) - Start) / 10u;
    Step = RkgDispCalcDdcWaitStep((Us > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Us);
    if (Step == RKG_DISP_DDC_WAIT_TIMEOUT) {
      break;
    }
    if (Step == RKG_DISP_DDC_WAIT_SPIN) {
      KeStallExecutionProcessor(RKG_DISP_DDC_POLL_US);
    } else {
      (VOID)KeDelayExecutionThread(KernelMode, FALSE, &Sleep);
    }
    (*Polls)++;
    Status = RkgDispDdcRead(D, RKG_DISP_DDC_MU1_INT_STATUS) & RKG_DISP_DDC_I2CM_IRQ_BITS;
    if (Status != 0) {
      RkgDispDdcWrite(D, RKG_DISP_DDC_MU1_INT_CLEAR, Status);
      break;
    }
  }
  return Status;
}

// 软复位之后丢弃一笔（原因见文件头）：读一笔本次事务从机上的只读寄存器（EDID 读 0x50 的 0x00、SCDC 读 0x54 的 0x01、
// HDCP 探测读 0x3A 的 0x40），结果丢掉；等 1 ms 让它在总线上走完，再清操作位与完成位，之后真正的那一笔才从空闲的
// 总线开始。这一笔不重试、不软复位：软复位又会留下一个"第一笔"。超时或 NACK 也照样往下走，真正那一笔会自己报出来。
static VOID
RkgDispDdcFlush (PRKG_DISP_DDC D)
{
  ULONG Waited;

  D->Flushes++;
  RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0,
                RKG_DISP_DDC_I2CM_SLVADDR | RKG_DISP_DDC_I2CM_ADDR | RKG_DISP_DDC_I2CM_WR_MASK,
                ((D->FlushSlave & 0x7Fu) << 5) | ((D->FlushReg & 0xFFu) << 12));
  RkgDispDdcWrite(D, RKG_DISP_DDC_MU1_INT_CLEAR, RKG_DISP_DDC_I2CM_IRQ_BITS);
  D->FlushIctrl0 = RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0, RKG_DISP_DDC_I2CM_WR_MASK, RKG_DISP_DDC_I2CM_FM_READ);
  D->FlushStatus = RkgDispDdcWaitDone(D, &D->FlushPolls);
  if (D->Diag) {
    D->FlushRdData = RkgDispDdcRead(D, RKG_DISP_DDC_I2CM_RDDATA_0_3);
  }
  for (Waited = 0; Waited < RKG_DISP_DDC_SETTLE_US; Waited += RKG_DISP_DDC_POLL_US) {
    KeStallExecutionProcessor(RKG_DISP_DDC_POLL_US);
  }
  if (D->Diag) {
    D->FlushLate = RkgDispDdcRead(D, RKG_DISP_DDC_I2CM_RDDATA_0_3);
  }
  RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0, RKG_DISP_DDC_I2CM_WR_MASK, 0);
  RkgDispDdcWrite(D, RKG_DISP_DDC_MU1_INT_CLEAR, RKG_DISP_DDC_I2CM_IRQ_BITS);
}

static ULONG
RkgDispDdcElapsedMs (PRKG_DISP_DDC D)
{
  return (ULONG)((KeQueryInterruptTime() - D->Start) / 10000ull);
}

// 解映射本口这次传输的两个窗；没映射上的那一半是 NULL，不动。
static VOID
RkgDispDdcUnmap (PRKG_DISP_DDC D)
{
  if (D->SysGrf != NULL) {
    MmUnmapIoSpace((PVOID)D->SysGrf, RKG_DISP_DDC_SYS_GRF_LEN);
  }
  if (D->Hdmi != NULL) {
    MmUnmapIoSpace((PVOID)D->Hdmi, RKG_DISP_DDC_HDMI_RW_LEN);
  }
}

// 超时或 NACK 之后：I2CM 软复位 + 清操作位 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1174-1191]，
// 然后按 Acts（RkgDispCalcDdcByteActs 的结果）丢弃一笔、NACK 时再等 10 ms。重试那一笔因此不是"软复位之后的第一笔"。
static VOID
RkgDispDdcRecover (PRKG_DISP_DDC D, ULONG Acts)
{
  if ((Acts & RKG_DISP_DDC_ACT_RESET) != 0u) {
    RkgDispDdcWrite(D, RKG_DISP_DDC_I2CM_CONTROL0, 0x1u);
    RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0, RKG_DISP_DDC_I2CM_WR_MASK, 0);
  }
  if ((Acts & RKG_DISP_DDC_ACT_FLUSH) != 0u) {
    RkgDispDdcFlush(D);
  }
  if ((Acts & RKG_DISP_DDC_ACT_DELAY) != 0u) {
    LARGE_INTEGER Delay;

    Delay.QuadPart = -(LONGLONG)RKG_DISP_DDC_NACK_DELAY_MS * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
  }
}

// 等到的状态归类：0 是超时，含 NACK 位是 NACK，计数只给日志与 HDCP 结果码用。
static VOID
RkgDispDdcCount (PRKG_DISP_DDC D, ULONG Status)
{
  if ((Status & RKG_DISP_DDC_I2CM_NACK) != 0u) {
    D->Nacks++;
  } else {
    D->Timeouts++;
  }
}

// 读 DDC 一个字节：FM_READ 读块内，EXT_READ 带段指针。Slave7 是 7 位从机地址（读 EDID 传 0x50，
// 读显示器的 SCDC 传 0x54）。每次尝试都重写从机地址与字节地址（软复位后不假设它们还在），
// 触发前清一次中断状态。
static BOOLEAN
RkgDispDdcReadByte (PRKG_DISP_DDC D, ULONG Slave7, ULONG Segment, ULONG Reg, PUCHAR Out)
{
  ULONG Try;
  ULONG Acts;

  for (Try = 0; Try < RKG_DISP_DDC_BYTE_TRIES; Try++) {
    ULONG Status;

    if (RkgDispDdcElapsedMs(D) > RKG_DISP_DDC_BUDGET_MS) {
      D->Fail = "time budget exceeded";
      D->Why = RKG_DISP_DDC_FAIL_BUDGET;
      return FALSE;
    }
    if (RkgDispDdcHpdHigh(D) == 0) {
      D->Fail = "hpd dropped while reading";       // 显示器被拔掉时中止，不再白等超时
      D->Why = RKG_DISP_DDC_FAIL_HPD;
      return FALSE;
    }
    RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0,
                  RKG_DISP_DDC_I2CM_SLVADDR | RKG_DISP_DDC_I2CM_ADDR | RKG_DISP_DDC_I2CM_WR_MASK,
                  ((Slave7 & 0x7Fu) << 5) | ((Reg & 0xFFu) << 12));
    if (Segment != 0) {
      // E-DDC 段指针：SEG_ADDR = 0x30、SEG_PTR = 段号，读用 EXT_READ；第一次改之前记下原值，收尾时恢复
      if (!D->SegUsed) {
        D->Ctrl1Orig = RkgDispDdcRead(D, RKG_DISP_DDC_I2CM_ICTRL1);
        D->SegUsed = TRUE;
      }
      RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL1, RKG_DISP_DDC_I2CM_SEG_ADDR | RKG_DISP_DDC_I2CM_SEG_PTR,
                    RKG_DISP_DDC_SEGMENT_ADDR | ((Segment & 0xFFu) << 7));
    }
    RkgDispDdcWrite(D, RKG_DISP_DDC_MU1_INT_CLEAR, RKG_DISP_DDC_I2CM_IRQ_BITS);
    D->LastIctrl0 = RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0, RKG_DISP_DDC_I2CM_WR_MASK,
                                  (Segment != 0) ? RKG_DISP_DDC_I2CM_EXT_READ : RKG_DISP_DDC_I2CM_FM_READ);
    Status = RkgDispDdcWaitDone(D, &D->LastPolls);
    D->LastStatus = Status;
    Acts = RkgDispCalcDdcByteActs(Status, D->NoFlush ? 1u : 0u);
    if ((Acts & RKG_DISP_DDC_ACT_TAKE) == 0u) {
      RkgDispDdcCount(D, Status);
      RkgDispDdcRecover(D, Acts);
      continue;
    }
    D->LastRdData = RkgDispDdcRead(D, RKG_DISP_DDC_I2CM_RDDATA_0_3);
    *Out = (UCHAR)(D->LastRdData & 0xFFu);
    RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0, RKG_DISP_DDC_I2CM_WR_MASK, 0);
    D->ByteRetries += Try;
    return TRUE;
  }
  if (D->Fail == NULL) {
    D->Fail = "byte failed after retries (timeout / nack)";
    D->Why = RKG_DISP_DDC_FAIL_RETRY;
  }
  return FALSE;
}

// 写 DDC 一个字节：顺序照 EDK2 的 DwHdmiI2cWrite——0xFC 放数据，0xF4 写从机地址与字节地址，
// 再单独一笔把操作位置成 FM_WRITE 触发，等 MAINUNIT_1_INT_STATUS 的完成位或 NACK 位，结束清操作位
// [参考: EDK2/Library/DisplayLib/DwHdmiQpLib.c 的 DwHdmiI2cWrite]。
// 0xF4 的三段取值走纯函数 RkgDispCalcDdcIctrl0：它只改 [19:1]，FM_EN 与其余位从读到的原值带过去。
// 轮询步长、单字节超时、重试次数与 NACK 后的等待沿用读字节的同一组常量；触发前查一次 HPD，
// 访问检查拒掉任一笔时立即返回（端口 0 写 0xFC 就在这一条上被拒，见 RkgDispDdcAccess）。
static BOOLEAN
RkgDispDdcWriteByte (PRKG_DISP_DDC D, ULONG Slave7, ULONG Reg, ULONG Val)
{
  ULONG Try;
  ULONG Acts;

  for (Try = 0; Try < RKG_DISP_DDC_BYTE_TRIES; Try++) {
    ULONG Status;

    if (RkgDispDdcElapsedMs(D) > RKG_DISP_DDC_BUDGET_MS) {
      D->Fail = "time budget exceeded";
      D->Why = RKG_DISP_DDC_FAIL_BUDGET;
      return FALSE;
    }
    if (RkgDispDdcHpdHigh(D) == 0) {
      D->Fail = "hpd dropped while writing";
      D->Why = RKG_DISP_DDC_FAIL_HPD;
      return FALSE;
    }
    RkgDispDdcWrite(D, RKG_DISP_DDC_I2CM_WRDATA_0_3, Val & 0xFFu);
    RkgDispDdcWrite(D, RKG_DISP_DDC_I2CM_ICTRL0,
                    RkgDispCalcDdcIctrl0(RkgDispDdcRead(D, RKG_DISP_DDC_I2CM_ICTRL0), Slave7, Reg, 0));
    if (D->Fail != NULL) {
      return FALSE;                                // 0xFC 或 0xF4 被访问检查拒掉：不触发，直接失败
    }
    RkgDispDdcWrite(D, RKG_DISP_DDC_MU1_INT_CLEAR, RKG_DISP_DDC_I2CM_IRQ_BITS);
    D->LastIctrl0 = RkgDispCalcDdcIctrl0(RkgDispDdcRead(D, RKG_DISP_DDC_I2CM_ICTRL0), Slave7, Reg,
                                         RKG_DISP_DDC_I2CM_FM_WRITE);
    RkgDispDdcWrite(D, RKG_DISP_DDC_I2CM_ICTRL0, D->LastIctrl0);
    if (D->Fail != NULL) {
      return FALSE;
    }
    Status = RkgDispDdcWaitDone(D, &D->LastPolls);
    D->LastStatus = Status;
    Acts = RkgDispCalcDdcByteActs(Status, D->NoFlush ? 1u : 0u);
    if ((Acts & RKG_DISP_DDC_ACT_TAKE) == 0u) {
      RkgDispDdcCount(D, Status);
      RkgDispDdcRecover(D, Acts);
      continue;
    }
    RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0, RKG_DISP_DDC_I2CM_WR_MASK, 0);
    D->ByteRetries += Try;
    return TRUE;
  }
  if (D->Fail == NULL) {
    D->Fail = "byte failed after retries (timeout / nack)";
    D->Why = RKG_DISP_DDC_FAIL_RETRY;
  }
  return FALSE;
}

// 读一块 128 字节：段 = 块号 / 2，块内基址 = 块号 × 128 mod 256（E-EDID 的 2 块一段）
static BOOLEAN
RkgDispDdcReadBlock (PRKG_DISP_DDC D, ULONG Block, PUCHAR Buf, PULONG FailByte)
{
  ULONG I;
  ULONG Base = (Block & 1u) * RKG_DISP_EDID_BLOCK_SIZE;

  for (I = 0; I < RKG_DISP_EDID_BLOCK_SIZE; I++) {
    if (!RkgDispDdcReadByte(D, RKG_DISP_DDC_ADDR, Block >> 1, Base + I, &Buf[I])) {
      *FailByte = I;
      return FALSE;
    }
  }
  return TRUE;
}

// 原始字节十六进制（每行 16 字节）：部分读成功也打出来，便于按块定位坏字节
static VOID
RkgDispDdcLogHex (const UCHAR *Edid, ULONG Bytes)
{
  ULONG I;

  for (I = 0; I + 16 <= Bytes; I += 16) {
    const UCHAR *P = &Edid[I];

    GpuLog('I', RKG_DISP_LOG_DDC " edid %03x: %02x %02x %02x %02x %02x %02x %02x %02x "
           "%02x %02x %02x %02x %02x %02x %02x %02x", (ULONG)I, P[0], P[1], P[2], P[3], P[4], P[5], P[6], P[7],
           P[8], P[9], P[10], P[11], P[12], P[13], P[14], P[15]);
  }
}

// 解析一次并写日志：校验、厂商与名称、范围限制、链路上限、3D 能力、模式列表、首选。解析用模式枚举同一组上限
// （RkgDispEdidLimitsFor：回退开关、源端上限、视频端口宽高、链路上限与 SetTimings），日志里的模式表就是上报给系统
// 的那一份（锁相环再筛一遍）。B->Info 随后写进 Tgt[Port].EdidInfo。返回 TRUE = 校验与解析都成功。
static BOOLEAN
RkgDispDdcLogEdid (PRKG_DISP Disp, PRKG_DISP_DDC_BUF B, ULONG Port, ULONG Bytes)
{
  RKG_DISP_EDID_STATUS St;
  RKG_DISP_EDID_LIMITS Lim;
  uint32_t             Blocks = 0;
  uint32_t             Count = 0;
  ULONG                I;
  CHAR                 Mfg[4];
  CHAR                 Name[sizeof(B->Info.MonitorName)];
  CHAR                 FpList[RKG_DISP_EDID_FP3D_LIST_CHARS];
  uint32_t             FpCount;

  St = RkgDispEdidValidate(B->Edid, (uint32_t)Bytes, &Blocks);
  GpuLog((St == RKG_DISP_EDID_OK) ? 'I' : 'W', RKG_DISP_LOG_DDC " edid checksum %s (%u bytes, %u block(s), status %s)",
         (St == RKG_DISP_EDID_OK) ? "ok" : "bad", (ULONG)Bytes, (ULONG)Blocks, RkgDispEdidStatusName(St));
  if (St != RKG_DISP_EDID_OK) {
    return FALSE;
  }
  RkgDispEdidLimitsFor(Disp->HdmiMaxPixelKhz, RkgDispVidpnSetTimings(Disp), &Lim);
  St = RkgDispEdidParseEx(B->Edid, (uint32_t)Bytes, &Lim, &B->Info, B->Modes, RKG_DISP_EDID_MAX_MODES, &Count);
  if (St != RKG_DISP_EDID_OK) {
    GpuLog('W', RKG_DISP_LOG_DDC " edid parse failed (status %s)", RkgDispEdidStatusName(St));
    return FALSE;
  }
  B->ModeCount = (Count <= RKG_DISP_EDID_MAX_MODES) ? Count : RKG_DISP_EDID_MAX_MODES;
  RkgDispEdidManufacturerString(B->Info.ManufacturerId, Mfg);
  for (I = 0; I + 1 < sizeof(Name) && B->Info.MonitorName[I] != '\0'; I++) {
    CHAR C = B->Info.MonitorName[I];

    Name[I] = (C >= 0x20 && C <= 0x7E) ? C : '.';  // 只留可打印 ASCII，日志里不带控制字符
  }
  Name[I] = '\0';
  GpuLog('I', RKG_DISP_LOG_DDC " edid monitor \"%s\" vendor %s (0x%04x) product 0x%04x serial 0x%08x "
         "week %u year %u edid %u.%u", Name, Mfg, (ULONG)B->Info.ManufacturerId, (ULONG)B->Info.ProductCode,
         (ULONG)B->Info.SerialNumber, (ULONG)B->Info.Week, (ULONG)B->Info.Year, (ULONG)B->Info.Version,
         (ULONG)B->Info.Revision);
  if (B->Info.HasRangeLimits != 0) {
    GpuLog('I', RKG_DISP_LOG_DDC " edid range v %u-%u Hz h %u-%u kHz max pixel clock %u MHz",
           (ULONG)B->Info.MinVertRate, (ULONG)B->Info.MaxVertRate, (ULONG)B->Info.MinHorzKhz,
           (ULONG)B->Info.MaxHorzKhz, (ULONG)B->Info.MaxPixelClockMhz);
  }
  GpuLog('I', RKG_DISP_LOG_DDC " edid cta %u (rev %u, native dtd %u), hdmi vsdb %u, link max %u khz; %u mode(s) "
         "within %u khz, %ux%u, 4:2:0 %u", (ULONG)B->Info.HasCta, (ULONG)B->Info.CtaRevision,
         (ULONG)B->Info.CtaNativeDtdCount, (ULONG)B->Info.HasHdmiVsdb, (ULONG)B->Info.LinkMaxKhz, (ULONG)Count,
         (ULONG)Lim.MaxClockKhz, (ULONG)Lim.MaxHActive, (ULONG)Lim.MaxVActive, (ULONG)Lim.Y420);
  FpCount = RkgDispEdidFp3dList(B->Modes, Count, FpList, (uint32_t)sizeof(FpList));
  GpuLog('I', RKG_DISP_LOG_EDID " port %u 3d: present %u multi %u, frame packing modes %u (%s)", Port,
         (ULONG)B->Info.S3dCaps.Present, (ULONG)B->Info.S3dCaps.Multi, (ULONG)FpCount, FpList);
  for (I = 0; I < Count; I++) {
    const RKG_DISP_EDID_MODE *M = &B->Modes[I];
    ULONG64                   Den = (ULONG64)M->HTotal * (ULONG64)M->VTotal;
    ULONG                     MilliHz = (Den != 0) ? (ULONG)(((ULONG64)M->ClockKhz * 1000000ull) / Den) : 0;

    GpuLog('I', RKG_DISP_LOG_DDC " edid mode %2u: %ux%u@%u.%03u clk %u kHz h %u/%u/%u/%u v %u/%u/%u/%u %c%c vic %u%s%s",
           (ULONG)I, (ULONG)M->HDisplay, (ULONG)M->VDisplay, (ULONG)(MilliHz / 1000u), (ULONG)(MilliHz % 1000u),
           (ULONG)M->ClockKhz, (ULONG)M->HDisplay, (ULONG)M->HSyncStart, (ULONG)M->HSyncEnd, (ULONG)M->HTotal,
           (ULONG)M->VDisplay, (ULONG)M->VSyncStart, (ULONG)M->VSyncEnd, (ULONG)M->VTotal,
           (M->HSyncPositive != 0) ? '+' : '-', (M->VSyncPositive != 0) ? '+' : '-', (ULONG)M->Vic,
           (M->Preferred != 0) ? " preferred" : "", (M->Native != 0) ? " native" : "");
  }
  for (I = 0; I < Count; I++) {
    if (B->Modes[I].Preferred != 0) {
      GpuLog('I', RKG_DISP_LOG_DDC " edid preferred mode %u: %ux%u clk %u kHz vic %u", (ULONG)I,
             (ULONG)B->Modes[I].HDisplay, (ULONG)B->Modes[I].VDisplay, (ULONG)B->Modes[I].ClockKhz,
             (ULONG)B->Modes[I].Vic);
      break;
    }
  }
  if (I == Count) {
    GpuLog('I', RKG_DISP_LOG_DDC " edid preferred mode none");
  }
  return TRUE;
}

// ---- 一次按从机地址的事务：准备、收尾与失败行（读 EDID、SCDC 读写与 HDCP 端口探测共用） ---------------------------
// 一次调用的动作序列：检查 → 映射 → 时钟守卫 → HPD → 拿本口的 DDC 锁 → 放开两位中断 →（本口要初始化时）初始化与
// 丢弃一笔 → 字节级传输 → 收尾 → 放锁 → 解映射。这些入口自己不拿 Disp->Lock（读 EDID 写缓存在放锁之后）。
typedef struct _RKG_DISP_DDC_XFER {
  PRKG_DISP Disp;
  ULONG     Port;
  PCSTR     Op;             // 日志里的动作：edid read / scdc read / scdc write / hdcp probe
  PCSTR     Verb;           // scdc diag 行里的动作：read / write（其余事务不写诊断行）
  PCSTR     Field;          // 失败行里的字段名：count（读几个字节）/ value（写什么值）/ bytes（这一步几个字节）/ blocks
  ULONG     Reg;            // 失败行里的对象：SCDC 寄存器号、HDCP 正在读的字节地址，或 EDID 的块号
  ULONG     Val;            // 失败行里的取值：请求的字节数、要写的值或缓存放得下的块数
  ULONG     FlushSlave;     // 丢弃那一笔的从机：与本次事务相同（EDID 0x50、SCDC 0x54、HDCP 0x3A）
  ULONG     FlushReg;       // 丢弃那一笔读的寄存器：EDID 0x00、SCDC 0x01、HDCP 0x40，都只读、没有副作用
  PRKG_DISP_DDC_FAILINFO Info; // 非空 = 失败由调用方定级并写行（SCDC 守护），细节写在这里；空 = 入口写 E 行
  ULONG     Mask;           // 进入口时 HdmiTestMask 的值（bit10 诊断、bit11 不丢弃，只有 SCDC 传它；其余恒 0）
  ULONG     Port0Allow;     // FirstPortModeset = 0 时端口 0 的放行值：SCDC 取 Port0ScdcWatch，其余恒 0
  PCSTR     Port0AllowName; // 端口 0 拒绝行里上面那个值的字段名
  BOOLEAN   LinkClockOnly;  // 时钟守卫只要求 LINKQP（读 EDID）；FALSE 时要求三路全开（SCDC、HDCP）
  ULONG    *FailSeen;       // 本入口本口的失败去重位图；NULL = 不去重（读 EDID 按事件调用，每次失败都写）
  ULONG    *FailCount;      // 本入口本口的每原因计数（RKG_DISP_DDC_FAIL_COUNT 格的一行）；NULL = 不计数
} RKG_DISP_DDC_XFER;

// 诊断行（HdmiTestMask bit10）：丢弃那一笔与真正那一笔的 0xF4、完成位、轮询次数与 RDDATA 原值。上板看：丢弃那一笔的
// polls 很小而 rddata 与 late 不同，说明完成位来得比数据早；真正那一笔的 polls 应当与读 EDID 时一字节的耗时相当。
// 只有 SCDC 读写调它；动作写 R->Verb（read / write）。这一次事务没有软复位（本口已初始化、也没出错）时写 no flush。
static VOID
RkgDispDdcScdcDiag (const RKG_DISP_DDC_XFER *R, const RKG_DISP_DDC *D, ULONG Got)
{
  if (!D->Diag) {
    return;
  }
  if (D->Flushes != 0u) {
    GpuLog('I', RKG_DISP_LOG_DDC " scdc diag: port %u %s offset 0x%02x %s 0x%x: flush x%u (ictrl0 0x%08x status 0x%x "
           "polls %u rddata 0x%08x, after %u us 0x%08x); %s ictrl0 0x%08x status 0x%x polls %u rddata 0x%08x -> 0x%02x%s",
           R->Port, R->Verb, R->Reg, R->Field, R->Val, D->Flushes, D->FlushIctrl0, D->FlushStatus, D->FlushPolls,
           D->FlushRdData, RKG_DISP_DDC_SETTLE_US, D->FlushLate, R->Verb, D->LastIctrl0, D->LastStatus, D->LastPolls,
           D->LastRdData, Got & 0xFFu, (D->Fail != NULL) ? " (failed)" : "");
  } else {
    GpuLog('I', RKG_DISP_LOG_DDC " scdc diag: port %u %s offset 0x%02x %s 0x%x: no flush (%s); %s ictrl0 "
           "0x%08x status 0x%x polls %u rddata 0x%08x -> 0x%02x%s", R->Port, R->Verb, R->Reg, R->Field, R->Val,
           D->NoFlush ? "HdmiTestMask bit11" : "no soft reset in this transaction", R->Verb, D->LastIctrl0,
           D->LastStatus, D->LastPolls, D->LastRdData, Got & 0xFFu, (D->Fail != NULL) ? " (failed)" : "");
  }
}

// 把失败细节交给接管失败行的调用方；没有调用方接管（Info 为空）时什么都不做。D 是运行记录，还没有时传 NULL。
// 只搬运行记录，不读寄存器。每一条失败路径都要经过它，调用方才不会读到"没有失败"。
static VOID
RkgDispDdcXferTell (const RKG_DISP_DDC_XFER *R, const RKG_DISP_DDC *D, ULONG Why, PCSTR Reason)
{
  if (R->Info == NULL) {
    return;
  }
  R->Info->Why = Why;
  R->Info->Reason = Reason;
  if (D != NULL) {
    R->Info->Timeouts = D->Timeouts;
    R->Info->Nacks = D->Nacks;
  }
}

// 失败计数与定级：回 'E'、'D' 或 0（不写）。计数在这里加，级别与去重由纯函数 RkgDispCalcDdcFailLevel 定；读 EDID 不去重
// （按事件调用，每次失败都写），恒回 'E'。SCDC 与 HDCP 各有一组位图与计数，两边同原因互不冲掉对方的"第一次"。
// 位图只在真的写 E 时回写：失败由守护写行时不动它，也就不会把别的线程刚置的位写掉。
static CHAR
RkgDispDdcXferLevel (const RKG_DISP_DDC_XFER *R, ULONG Why)
{
  uint32_t Seen;
  CHAR     Level;

  if (R->FailSeen == NULL || R->FailCount == NULL) {
    return 'E';
  }
  if (R->Port >= RKG_DISP_PORT_COUNT || Why >= RKG_DISP_DDC_FAIL_COUNT) {
    return 0;
  }
  R->FailCount[Why]++;
  Seen = (uint32_t)*R->FailSeen;
  Level = RkgDispCalcDdcFailLevel((R->Info != NULL) ? 1u : 0u,
                                  ((R->Mask & RKG_DISP_HDMI_TEST_BIT_SCDC_DIAG) != 0u) ? 1u : 0u, Why, &Seen);
  if (Level == 'E') {
    *R->FailSeen |= 1u << Why;
  }
  return Level;
}

// 一次失败：细节交给接管的调用方，按定出的级别写一行，对象（端口与寄存器号）、请求的字段与取值、原因都写出来。
// 写了行就落盘：I2CM 与控制器写入是总线上会卡死的一步，卡住时文件末行要能认出是哪一个偏移的哪一次请求。
static VOID
RkgDispDdcXferFail (const RKG_DISP_DDC_XFER *R, const RKG_DISP_DDC *D, ULONG Why, PCSTR Reason)
{
  CHAR  Level;
  PCSTR Note;

  RkgDispDdcXferTell(R, D, Why, Reason);
  Level = RkgDispDdcXferLevel(R, Why);
  if (Level == 0) {
    return;
  }
  Note = (Level == 'D') ? " (the caller logs this failure)"
                        : ((R->FailSeen != NULL) ? " (first time for this port and reason)" : "");
  GpuLog(Level, RKG_DISP_LOG_DDC " %s: port %u offset 0x%02x %s 0x%x failed: %s%s", R->Op, R->Port, R->Reg, R->Field,
         R->Val, Reason, Note);
  GpuLogPersist();
}

// 端口 0 不写 SCL 计数的那一行只写一次（驱动内静态变量：原因是固定的白名单，不随设备重启变化）。
static volatile LONG s_ddcSclSkipLogged;

// I2CM 初始化 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1085-1121]：软复位、写标准模式的 SCL 计数、清 FM_EN、
// 清完成与 NACK。调用方已过时钟守卫并持本口 DdcLock。端口 0 的 0x0E0 不在 hdmi0 的访问白名单里，不写，沿用固件留下的
// 时序；不先查白名单就写会被访问检查拒掉并判整次事务失败。
static VOID
RkgDispDdcInit (PRKG_DISP_DDC D)
{
  RkgDispDdcWrite(D, RKG_DISP_DDC_I2CM_CONTROL0, 0x1u);
  if (D->Port != RKG_DISP_PORT0 ||
      RkgDispCalcHdmi0Access(RKG_DISP_DDC_I2CM_SM_SCL, 1u) == RKG_DISP_HDMI0_ACCESS_OK) {
    RkgDispDdcWrite(D, RKG_DISP_DDC_I2CM_SM_SCL,
                    RkgDispCalcDdcSclConfig(RKG_DISP_DDC_REFCLK_HZ, RKG_DISP_DDC_SCL_NS, RKG_DISP_DDC_SCL_NS));
  } else if (InterlockedCompareExchange(&s_ddcSclSkipLogged, 1, 0) == 0) {
    GpuLog('I', RKG_DISP_LOG_DDC " i2cm init: port 0 I2CM_SM_SCL_CONFIG0 (offset 0x%03x) not written: %s; the "
           "firmware scl timing stays", RKG_DISP_DDC_I2CM_SM_SCL,
           RkgDispCalcHdmi0AccessName(RkgDispCalcHdmi0Access(RKG_DISP_DDC_I2CM_SM_SCL, 1u)));
  }
  RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0, RKG_DISP_DDC_I2CM_FM_EN, 0);
  RkgDispDdcWrite(D, RKG_DISP_DDC_MU1_INT_CLEAR, RKG_DISP_DDC_I2CM_OP_DONE | RKG_DISP_DDC_I2CM_NACK);
}

// 一次事务的准备。返回 STATUS_SUCCESS 时 *D 可用，调用方必须配 RkgDispDdcXferStop 收尾；其余返回值已经把映射
// 解掉、失败行写好（或把细节交给接管的调用方）、D->Why 归好类，调用方直接回给上层或按它给结果码。
static NTSTATUS
RkgDispDdcXferStart (const RKG_DISP_DDC_XFER *R, PRKG_DISP_DDC D)
{
  const RKG_DISP_PORT_HW *Hw;
  PHYSICAL_ADDRESS        Addr;
  ULONG                   Cmu = 0;
  ULONG                   ClkOff = 0;
  BOOLEAN                 ClockOk;
  ULONG                   Acts;

  RtlZeroMemory(D, sizeof(*D));
  D->Port = R->Port;
  if (R->Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_LOG_DDC " %s: port %u is not a display port", R->Op, R->Port);
    D->Why = RKG_DISP_DDC_FAIL_PARAM;
    RkgDispDdcXferTell(R, D, D->Why, "the port is not a display port");
    return STATUS_INVALID_PARAMETER;
  }
  if (R->Port == RKG_DISP_PORT0 && R->Disp->FirstPortModeset == 0 && R->Port0Allow == 0) {
    // 开关 FirstPortModeset = 0 时第一个口本不碰 hdmi0。放行条件按入口给：读 EDID 与 HDCP 探测没有例外；
    // SCDC 有一个只放行从机 0x54 的例外：Port0ScdcWatch 非 0 时允许经 I2CM 读写显示器的 SCDC，供第一个口的
    // 扰码守护用。读的从机地址一律是 0x54，不碰控制器自带的 SCDC 块（0x140～0x150，其中 0x148 一读就挂总线），
    // 也不写源端的 SCRAMB_CONFIG0（那是 dispout_hdmiqp.c 的链路入口，端口 0 在这一档被拒绝）。
    GpuLog('W', RKG_DISP_LOG_DDC " %s: port 0 refused (FirstPortModeset %lu, %s %lu, hdmi0 is not "
           "touched)", R->Op, R->Disp->FirstPortModeset, R->Port0AllowName, R->Port0Allow);
    D->Why = RKG_DISP_DDC_FAIL_REFUSED;
    RkgDispDdcXferTell(R, D, D->Why, "port 0 is refused, hdmi0 is not touched");
    return STATUS_NOT_SUPPORTED;
  }
  if (R->Disp->GpuDisplay == 0) {
    GpuLog('W', RKG_DISP_LOG_DDC " %s: port %u refused (no display source reported, GpuDisplay 0)", R->Op,
           R->Port);
    D->Why = RKG_DISP_DDC_FAIL_NOTREADY;
    RkgDispDdcXferTell(R, D, D->Why, "no display source is reported");
    return STATUS_NOT_SUPPORTED;
  }
  Hw = &RkgDispPortHw[R->Port];
  if (Hw->HdmiPa == 0) {
    GpuLog('W', RKG_DISP_LOG_DDC " %s: port %u has no hdmi base in the port table", R->Op, R->Port);
    D->Why = RKG_DISP_DDC_FAIL_NOTREADY;
    RkgDispDdcXferTell(R, D, D->Why, "no hdmi base in the port table");
    return STATUS_DEVICE_NOT_READY;
  }
  Addr.QuadPart = (LONGLONG)Hw->HdmiPa;
  D->Hdmi = (volatile ULONG *)MmMapIoSpaceEx(Addr, RKG_DISP_DDC_HDMI_RW_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  Addr.QuadPart = (LONGLONG)RKG_DISP_DDC_SYS_GRF_PHYS;
  D->SysGrf = (volatile ULONG *)MmMapIoSpaceEx(Addr, RKG_DISP_DDC_SYS_GRF_LEN, PAGE_READONLY | PAGE_NOCACHE);
  if (D->Hdmi == NULL || D->SysGrf == NULL) {
    D->Why = RKG_DISP_DDC_FAIL_MMAP;
    RkgDispDdcXferFail(R, D, RKG_DISP_DDC_FAIL_MMAP, "the hdmi or sys_grf window is not mapped");
    RkgDispDdcUnmap(D);
    return STATUS_DEVICE_NOT_READY;
  }
  // 时钟守卫在本口 DdcLock 里查：PHY 改锁相环或关断、控制器配置在动寄存器之前也拿这把锁（RkgDispDdcLinkHold），
  // 所以守卫放行之后、事务做完之前本口链路时钟不会被关。
  RkgLockAcquire(&R->Disp->DdcLock[R->Port]);
  // 时钟守卫（两个口都过，见文件头）：读 EDID 只要 LINKQP，SCDC 与 HDCP 要三路全开。失败由守护写行时（Info 非空），
  // 时钟关着与进传输之前 HPD 低都不写行、不计失败：恢复或关输出途中、显示器撤销 HPD 的短脉冲里撞上是正常的，
  // 守护按返回值跳过这一拍。
  ClockOk = RkgDispHdmiQpCmuClocksOn(D->Hdmi, &Cmu, &ClkOff);
  if (!ClockOk && R->LinkClockOnly) {
    ClockOk = (RkgDispCalcHdmiQpLinkClockOn(Cmu) != 0u) ? TRUE : FALSE;
  }
  if (!ClockOk) {
    RkgLockRelease(&R->Disp->DdcLock[R->Port]);
    D->Why = RKG_DISP_DDC_FAIL_CMU;
    RkgDispDdcUnmap(D);
    RkgDispDdcXferTell(R, D, D->Why, "the port clocks are off");
    if (R->Info == NULL && RkgDispDdcXferLevel(R, RKG_DISP_DDC_FAIL_CMU) == 'E') {
      GpuLog('E', RKG_DISP_LOG_DDC " %s: port %u offset 0x%02x %s 0x%x refused: cmu_status 0x%08x has clock "
             "off bits 0x%02x (0 = on, needed: %s), no hdmi offset above 0xb0 is touched", R->Op, R->Port, R->Reg,
             R->Field, R->Val, Cmu, ClkOff, R->LinkClockOnly ? "linkqp" : "ipi, vidqp and linkqp");
      GpuLogPersist();
    }
    return STATUS_DEVICE_POWERED_OFF;
  }
  // HPD 低 = 显示器没接、正在拔，或显示器自己撤销 HPD 的短脉冲：这时总线上读不到，放掉本口的 DDC 锁、直接回没接。
  if (RkgDispDdcHpdHigh(D) == 0) {
    RkgLockRelease(&R->Disp->DdcLock[R->Port]);
    D->Why = RKG_DISP_DDC_FAIL_HPD;
    if (R->Info != NULL) {
      RkgDispDdcXferTell(R, D, D->Why, "hpd is low, the sink is not connected");
    } else {
      RkgDispDdcXferFail(R, D, RKG_DISP_DDC_FAIL_HPD, "hpd is low, the sink is not connected");
    }
    RkgDispDdcUnmap(D);
    return STATUS_DEVICE_NOT_CONNECTED;
  }
  D->Start = KeQueryInterruptTime();
  D->NoFlush = (BOOLEAN)((R->Mask & RKG_DISP_HDMI_TEST_BIT_SCDC_NO_FLUSH) != 0u);
  D->Diag = (BOOLEAN)((R->Mask & RKG_DISP_HDMI_TEST_BIT_SCDC_DIAG) != 0u);
  D->FlushSlave = R->FlushSlave;
  D->FlushReg = R->FlushReg;
  // 放开完成与 NACK 两位（厂商驱动每次传输开头同样放开、结束不恢复 [参考: ext-src/rockchip-bsp-hdmi-qp/
  // dw-hdmi-qp.c:1321-1324]）。本口的控制器中断线不在 ACPI 资源里，Windows 不接它；放开只为状态位按位锁存，供轮询读。
  RkgDispDdcMod(D, RKG_DISP_DDC_MU1_INT_MASK_N, RKG_DISP_DDC_I2CM_OP_DONE | RKG_DISP_DDC_I2CM_NACK,
                RKG_DISP_DDC_I2CM_OP_DONE | RKG_DISP_DDC_I2CM_NACK);
  Acts = RkgDispCalcDdcStartActs((ULONG)R->Disp->DdcI2cmReady[R->Port], D->NoFlush ? 1u : 0u);
  if ((Acts & RKG_DISP_DDC_ACT_INIT) != 0u) {
    RkgDispDdcInit(D);
    InterlockedExchange(&R->Disp->DdcI2cmReady[R->Port],
                        (LONG)RkgDispCalcDdcReadyNext((uint32_t)R->Disp->DdcI2cmReady[R->Port],
                                                      (D->Fail == NULL) ? RKG_DISP_DDC_READY_EV_INIT_OK
                                                                        : RKG_DISP_DDC_READY_EV_INIT_FAIL));
  }
  if ((Acts & RKG_DISP_DDC_ACT_FLUSH) != 0u) {
    RkgDispDdcFlush(D);
  }
  return STATUS_SUCCESS;
}

// 收尾：改过段指针时恢复原值、清操作位，放 DDC 锁，解映射。中断屏蔽两位保持放开（同厂商驱动）。
static VOID
RkgDispDdcXferStop (PRKG_DISP Disp, PRKG_DISP_DDC D)
{
  if (D->SegUsed) {
    RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL1, RKG_DISP_DDC_I2CM_SEG_ADDR | RKG_DISP_DDC_I2CM_SEG_PTR, D->Ctrl1Orig);
  }
  RkgDispDdcMod(D, RKG_DISP_DDC_I2CM_ICTRL0, RKG_DISP_DDC_I2CM_WR_MASK, 0);
  RkgLockRelease(&Disp->DdcLock[D->Port]);
  RkgDispDdcUnmap(D);
}

// 读本口的 EDID 进 Tgt[Port] 缓存。成功返回 STATUS_SUCCESS；DDC 失败返回 STATUS_IO_DEVICE_ERROR 且缓存不动
// （拔线时的重读不清已有的好数据）。入口检查、守卫与 I2CM 的两层同其它事务（RkgDispDdcXferStart）。PASSIVE。
NTSTATUS
RkgDispDdcReadEdid (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_DDC_XFER R;
  PRKG_DISP_DDC_BUF B;
  RKG_DISP_DDC      D;
  ULONG             Blocks = 1;
  ULONG             Block;
  ULONG             GoodBytes = 0;
  ULONG             FailBlock = 0;
  ULONG             FailByte = 0;
  BOOLEAN           Clamped = FALSE;
  NTSTATUS          St = STATUS_IO_DEVICE_ERROR;

  if (Disp == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_LOG_DDC " read: port %u is not a display port", Port);
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(&R, sizeof(R));
  R.Disp = Disp;
  R.Port = Port;
  R.Op = "edid read";
  R.Field = "blocks";
  R.Val = RKG_DISP_DDC_MAX_BLOCKS;
  R.FlushSlave = RKG_DISP_DDC_ADDR;
  R.FlushReg = 0x00u;                              // EDID 块 0 的第一个字节：读它没有副作用
  R.Port0AllowName = "port0 allow";
  R.LinkClockOnly = TRUE;

  B = (PRKG_DISP_DDC_BUF)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*B), RKG_DISP_POOL_TAG);
  if (B == NULL) {
    GpuLog('W', RKG_DISP_LOG_DDC " read: cannot allocate the read buffer (%u bytes)", (ULONG)sizeof(*B));
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  GpuLog('I', RKG_DISP_LOG_DDC " read: port %u hdmi %08llx rw %u bytes + sys_grf, hpd bit %u, cache up to %u block(s), "
         "i2cm ready %ld", Port, RkgDispPortHw[Port].HdmiPa, RKG_DISP_DDC_HDMI_RW_LEN, RkgDispPortHpdLevelBit[Port],
         RKG_DISP_DDC_MAX_BLOCKS, Disp->DdcI2cmReady[Port]);
  GpuLogPersist();                                 // 风险步骤前落盘：卡死时文件末行就是最后一步
  St = RkgDispDdcXferStart(&R, &D);
  if (!NT_SUCCESS(St)) {
    goto Done;                                     // 失败行已由 XferStart 写；缓存不动
  }
  // 读前的 I2CM 状态：只做日志，不为日志读触发型寄存器 I2CM_CONTROL0（写 1 = 软复位）
  GpuLog('I', RKG_DISP_LOG_DDC " ddc pre: ictrl0 0x%08x ictrl1 0x%08x int_mask_n 0x%08x int_status 0x%08x, "
         "flushes %u", RkgDispDdcRead(&D, RKG_DISP_DDC_I2CM_ICTRL0), RkgDispDdcRead(&D, RKG_DISP_DDC_I2CM_ICTRL1),
         RkgDispDdcRead(&D, RKG_DISP_DDC_MU1_INT_MASK_N), RkgDispDdcRead(&D, RKG_DISP_DDC_MU1_INT_STATUS), D.Flushes);
  GpuLogPersist();

  for (Block = 0; Block < Blocks; Block++) {
    PUCHAR  Buf = &B->Edid[Block * RKG_DISP_EDID_BLOCK_SIZE];
    ULONG   Try;
    ULONG   T0 = RkgDispDdcElapsedMs(&D);
    BOOLEAN Ok = FALSE;

    for (Try = 1; Try <= RKG_DISP_DDC_BLOCK_TRIES; Try++) {
      if (!RkgDispDdcReadBlock(&D, Block, Buf, &FailByte)) {
        break;                                     // 字节级失败（超时 / NACK / HPD / 总时限）：不再重读
      }
      if (RkgDispEdidBlockOk(Buf, Block) != 0) {
        Ok = TRUE;
        break;
      }
      GpuLog('W', RKG_DISP_LOG_DDC " block %u try %u checksum or header bad, re-reading", Block, Try);
    }
    if (!Ok) {
      FailBlock = Block;
      if (D.Fail == NULL) {
        D.Fail = "block checksum bad after retries";
        FailByte = RKG_DISP_EDID_BLOCK_SIZE;
      }
      break;
    }
    GoodBytes = (Block + 1) * RKG_DISP_EDID_BLOCK_SIZE;
    GpuLog('I', RKG_DISP_LOG_DDC " block %u ok (try %u, %u ms)", Block, Try, RkgDispDdcElapsedMs(&D) - T0);
    if (Block == 0) {
      ULONG Ext = Buf[126];                        // 扩展块数

      if (1u + Ext > RKG_DISP_DDC_MAX_BLOCKS) {
        // 缓存只有 4 块；解析器允许 8 块，但目标缓存放不下，只读放得下的部分
        GpuLog('W', RKG_DISP_LOG_DDC " block 0 reports %u extension block(s): reading %u block(s) only "
               "(target cache %u bytes; the parser allows %u blocks)", Ext, RKG_DISP_DDC_MAX_BLOCKS,
               RKG_DISP_EDID_MAX, RKG_DISP_EDID_MAX_BLOCKS);
        Ext = RKG_DISP_DDC_MAX_BLOCKS - 1u;
        Clamped = TRUE;
      }
      Blocks = 1 + Ext;
    }
  }

  GpuLog('I', RKG_DISP_LOG_DDC " ddc post: %u ms, timeouts %u nacks %u byte retries %u refused %u flushes %u",
         RkgDispDdcElapsedMs(&D), D.Timeouts, D.Nacks, D.ByteRetries, D.Refused, D.Flushes);
  RkgDispDdcXferStop(Disp, &D);                    // 放掉 DdcLock 之后才写缓存（锁序见文件头）

  if (GoodBytes != 0) {
    RkgDispDdcLogHex(B->Edid, GoodBytes);
  }
  if (D.Fail != NULL) {
    GpuLog('W', RKG_DISP_LOG_DDC " read failed at block %u byte %u: %s (%u byte(s) read, cache unchanged)", FailBlock,
           FailByte, D.Fail, GoodBytes);
    St = STATUS_IO_DEVICE_ERROR;
    goto Done;
  }

  if (Clamped) {
    // 截断到缓存之后，块 0 的扩展块数按实读块数改小并补校验和（与目标 2 的接上处置共用同一份）。
    RkgDispEdidClampExtCount(B->Edid, GoodBytes / RKG_DISP_EDID_BLOCK_SIZE);
  }
  if (!RkgDispDdcLogEdid(Disp, B, Port, GoodBytes)) {
    GpuLog('W', RKG_DISP_LOG_DDC " read: %u byte(s) read but the checksum or the parse does not hold, cache unchanged",
           GoodBytes);
    St = STATUS_IO_DEVICE_ERROR;
    goto Done;
  }
  // 写缓存：本函数只在写缓存这一小段自己拿 Disp->Lock；第二个口的调用方已持它，第一个口的调用方不持（锁序见
  // 文件头）。字节与解析结果一起换：EdidInfo 是这份字节解析一次的能力，读侧不再各自解析。
  RkgLockAcquire(&Disp->Lock);
  RtlCopyMemory(Disp->Tgt[Port].Edid, B->Edid, GoodBytes);
  Disp->Tgt[Port].EdidLen = GoodBytes;
  Disp->Tgt[Port].EdidValid = 1;
  Disp->Tgt[Port].EdidInfo = B->Info;
  RtlCopyMemory(Disp->Tgt[Port].EdidModes, B->Modes, B->ModeCount * sizeof(B->Modes[0]));
  Disp->Tgt[Port].EdidModeCount = B->ModeCount;
  Disp->Tgt[Port].EdidInfoValid = 1;
  Disp->Tgt[Port].EdidSeq++;                       // 描述符的分块查询按它认出缓存换过
  RkgLockRelease(&Disp->Lock);
  GpuLog('I', RKG_DISP_LOG_DDC " read: %u byte(s) into target %u cache, edid valid", GoodBytes, Port);
  St = STATUS_SUCCESS;

Done:
  ExFreePoolWithTag(B, RKG_DISP_POOL_TAG);
  // 测试开关 EdidTestPort1 只在第二个口读到 EDID 之后顶一次缓存（不论这一趟成功与否），所以修改该值之后要模拟一次
  // 插拔才生效。放在解映射与释放缓冲之后：本入口的 DDC 事务到这里已经全部结束，替换不加
  // 一笔总线事务，也不碰任何寄存器。值没写时它一个字节不动、一行不写。
  // 第一个口（端口 0）不经这里。锁：上面已经把 DdcLock 放掉，替换入口自己在 Disp->Lock 里写缓存。
  if (Port == RKG_DISP_PORT1) {
    (VOID)RkgDispHpdApplyEdidTest(Disp);
  }
  return St;
}

// ---- 显示器的 SCDC：读几个字节、写一个字节 --------------------------------------------------------------------------
// SCDC 是显示器上的一小组寄存器，I2C 从机地址 0x54：0x01 显示器版本、0x02 源端版本、0x20 TMDS 配置
// （bit1 = 1/40 时钟比、bit0 = 扰码使能）、0x21 扰码状态、0x40 状态标志、0x50～0x55 三条通道的字符错误计数
// [参考: EDK2/Include/Library/DwHdmiQpLib.h]。本模块只提供按寄存器号的读写入口：什么时候读、
// 读到之后做什么归 HDMI 控制器（dispout_hdmiqp.c）与每秒守护（dispout_hpd.c）。成功不写日志：每秒一次的 SCDC 守护走
// 这里；HdmiTestMask 的 bit10 打开时两个口每笔 SCDC 事务另写一行 scdc diag。端口 0 的放行值取 Port0ScdcWatch
// （例外只在 SCDC 读写上生效，见 XferStart 里那一段）。Info 的规则见 dispout.h 的原型注释。
NTSTATUS
RkgDispDdcScdcRead (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Reg, _In_ ULONG Count,
                    _Out_writes_bytes_(Count) PUCHAR Buf)
{
  return RkgDispDdcScdcReadEx(Disp, Port, Reg, Count, Buf, NULL);
}

NTSTATUS
RkgDispDdcScdcReadEx (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Reg, _In_ ULONG Count,
                      _Out_writes_bytes_(Count) PUCHAR Buf, _Out_opt_ RKG_DISP_DDC_FAILINFO *Info)
{
  RKG_DISP_DDC_XFER R;
  RKG_DISP_DDC      D;
  ULONG             I = 0;
  NTSTATUS          St;

  if (Info != NULL) {
    RkgDispDdcFailInfoInit(Info, Reg, Count);
  }
  // 空指针也算参数不合格：带 Info 的调用方靠这里的归类与原因认出这次失败，否则读到的是"没有 DDC 失败"
  if (RkgDispDdcFailInfoParam(Info, Disp, Buf, 1u) != RKG_DISP_DDC_FAIL_NONE) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(&R, sizeof(R));
  R.Disp = Disp;
  R.Port = Port;
  R.Op = "scdc read";
  R.Field = "count";
  R.Reg = Reg;
  R.Val = Count;
  R.Verb = "read";
  R.FlushSlave = RKG_DISP_DDC_SCDC_ADDR;
  R.FlushReg = RKG_DISP_DDC_FLUSH_REG;
  R.Info = Info;
  R.Mask = 0u;
  // 端口号先单独判：越界时 FailSeen/FailCount 取不到下标，下面那一行参数失败会一个字都不写就返回，
  // 所以这里无条件写一行，形状同 RkgDispDdcXferStart 的那一行。
  if (R.Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_LOG_DDC " %s: port %u is not a display port", R.Op, R.Port);
    RkgDispDdcXferTell(&R, NULL, RKG_DISP_DDC_FAIL_PARAM, "the port is not a display port");
    return STATUS_INVALID_PARAMETER;
  }
  R.Port0Allow = Disp->Port0ScdcWatch;
  R.Port0AllowName = "Port0ScdcWatch";
  R.FailSeen = &Disp->DdcScdcFailSeen[R.Port];
  R.FailCount = Disp->DdcScdcFailCount[R.Port];
  // 0xF4 的字节地址只有 8 位：Reg 加 Count 不能越过 0xFF；上限 8 给最长的一段（0x50～0x55 共 6 个字节）留了余量
  if (Count < 1u || Count > RKG_DISP_DDC_SCDC_MAX_BYTES || Reg > 0xFFu || Reg + Count > 0x100u) {
    RkgDispDdcXferFail(&R, NULL, RKG_DISP_DDC_FAIL_PARAM, "count is not 1..8 or the requested range leaves 0x00-0xff");
    return STATUS_INVALID_PARAMETER;
  }
  R.Mask = RkgDispHpdTestMask(Disp);             // 先取开关，进 DDC 锁之后不再碰注册表
  St = RkgDispDdcXferStart(&R, &D);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  for (I = 0; I < Count; I++) {
    if (!RkgDispDdcReadByte(&D, RKG_DISP_DDC_SCDC_ADDR, 0, Reg + I, &Buf[I])) {
      break;
    }
  }
  RkgDispDdcXferStop(Disp, &D);
  RkgDispDdcScdcDiag(&R, &D, (I != 0u) ? Buf[0] : 0u);
  if (D.Fail != NULL) {
    RkgDispDdcXferFail(&R, &D, D.Why, D.Fail);
    return STATUS_IO_DEVICE_ERROR;
  }
  if (I != Count) {
    RkgDispDdcXferFail(&R, &D, RKG_DISP_DDC_FAIL_RETRY, "the transfer stopped before the last requested byte");
    return STATUS_IO_DEVICE_ERROR;
  }
  return STATUS_SUCCESS;
}

// 写显示器 SCDC 的一个字节：0xFC 放值，0xF4 写从机 0x54、寄存器号与 FM_WRITE，等完成位或 NACK 位。
// 端口 0 用到的 0xFC、0xF4、0x3020、0x3028 都在 hdmi0 的访问白名单里。Info 同读入口。
NTSTATUS
RkgDispDdcScdcWrite (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Reg, _In_ ULONG Val)
{
  return RkgDispDdcScdcWriteEx(Disp, Port, Reg, Val, NULL);
}

NTSTATUS
RkgDispDdcScdcWriteEx (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Reg, _In_ ULONG Val,
                       _Out_opt_ RKG_DISP_DDC_FAILINFO *Info)
{
  RKG_DISP_DDC_XFER R;
  RKG_DISP_DDC      D;
  NTSTATUS          St;

  if (Info != NULL) {
    RkgDispDdcFailInfoInit(Info, Reg, Val);
  }
  // 同 RkgDispDdcScdcReadEx：空指针带出参数不合格与原因；写入口没有字节缓冲，不查 Buf
  if (RkgDispDdcFailInfoParam(Info, Disp, NULL, 0u) != RKG_DISP_DDC_FAIL_NONE) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(&R, sizeof(R));
  R.Disp = Disp;
  R.Port = Port;
  R.Op = "scdc write";
  R.Verb = "write";
  R.Field = "value";
  R.Reg = Reg;
  R.Val = Val & 0xFFu;
  R.FlushSlave = RKG_DISP_DDC_SCDC_ADDR;
  R.FlushReg = RKG_DISP_DDC_FLUSH_REG;
  R.Info = Info;
  R.Mask = 0u;
  // 同 RkgDispDdcScdcRead：端口号越界时参数那一行失败会一个字都不写就返回，先无条件写一行
  if (R.Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_LOG_DDC " %s: port %u is not a display port", R.Op, R.Port);
    RkgDispDdcXferTell(&R, NULL, RKG_DISP_DDC_FAIL_PARAM, "the port is not a display port");
    return STATUS_INVALID_PARAMETER;
  }
  R.Port0Allow = Disp->Port0ScdcWatch;
  R.Port0AllowName = "Port0ScdcWatch";
  R.FailSeen = &Disp->DdcScdcFailSeen[R.Port];
  R.FailCount = Disp->DdcScdcFailCount[R.Port];
  if (Reg > 0xFFu || Val > 0xFFu) {
    RkgDispDdcXferFail(&R, NULL, RKG_DISP_DDC_FAIL_PARAM, "the scdc offset or the value is not one byte");
    return STATUS_INVALID_PARAMETER;
  }
  R.Mask = RkgDispHpdTestMask(Disp);             // 先取开关，进 DDC 锁之后不再碰注册表
  St = RkgDispDdcXferStart(&R, &D);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  // 丢弃那一笔失败（超时、NACK）不拦这一笔：它自己会按同样的原因报出来
  (VOID)RkgDispDdcWriteByte(&D, RKG_DISP_DDC_SCDC_ADDR, Reg, Val);
  RkgDispDdcXferStop(Disp, &D);
  RkgDispDdcScdcDiag(&R, &D, Val);
  if (D.Fail != NULL) {
    RkgDispDdcXferFail(&R, &D, D.Why, D.Fail);
    return STATUS_IO_DEVICE_ERROR;
  }
  return STATUS_SUCCESS;
}

// ---- 显示器 HDCP 端口的按需只读探测 ---------------------------------------------------------------------------------
// 读显示器上 I2C 从机 0x3A 的 HDCP 端口寄存器，按 0x40 Bcaps（1 字节）、0x00～0x04 Bksv（5 字节）、0x50
// HDCP2Version（1 字节）的顺序逐字节读。只读不写：HDCP 1.x 的认证由发送端写 An 与 Aksv 开始、2.x 由往 0x60
// 写 AKE_Init 开始，0x10、0x18、0x60、0x70、0x80 一个都不碰，控制器自带的 HDCP 寄存器（HDCP14_* 0x900～0x938
// 与 HDCP2LOGIC_* 0x8E0～0x8E8）也不碰。I2CM 的一笔与读 EDID 相同
// （先写一字节偏移再读的组合传输，不写数据字节），用到的偏移都在 hdmi0 的访问白名单里，不加新偏移。
// 入口检查与 SCDC 读相同（共用 RkgDispDdcXferStart），只有端口 0 没有 Port0ScdcWatch 例外。软复位之后丢弃的那一笔
// 读本从机的 0x40，两个口相同。只给诊断 Escape 按需调用（RkgDispHdcpQuery）；插拔、启动、换模式与每帧路径不调它。
// 结果码与解码见 dispout_calc.c 的 RkgDispCalcHdcp*。每次读一行 I 日志；Bksv 原值是每台显示器唯一的标识，
// 不进日志、不进出参、不保存（只算 1 的个数）。返回 STATUS_SUCCESS 时 Out->Result 是探测结果（回值只分参数错与完成，
// 结果看结果码）；Disp 或 Out 为空、端口号不是显示口时返回 STATUS_INVALID_PARAMETER。
static ULONG
RkgDispDdcHdcpWhy (const RKG_DISP_DDC *D)
{
  switch (D->Why) {
    case RKG_DISP_DDC_FAIL_RETRY:
      return (D->Timeouts == 0 && D->Nacks != 0) ? RKG_DISP_HDCP_WHY_NACK : RKG_DISP_HDCP_WHY_TIMEOUT;
    case RKG_DISP_DDC_FAIL_BUDGET:
      return RKG_DISP_HDCP_WHY_TIMEOUT;
    case RKG_DISP_DDC_FAIL_HPD:
      return RKG_DISP_HDCP_WHY_HPD;
    case RKG_DISP_DDC_FAIL_REFUSED:
      return RKG_DISP_HDCP_WHY_REFUSED;
    default:                                       // CMU / MMAP / PARAM / NOTREADY：本口现在读不了
      return RKG_DISP_HDCP_WHY_NOTREADY;
  }
}

NTSTATUS
RkgDispDdcHdcpRead (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ PRKG_DISP_HDCP_PROBE Out)
{
  RKG_DISP_DDC_XFER R;
  RKG_DISP_DDC      D;
  UCHAR             Ksv[RKG_DISP_HDCP_KSV_BYTES];
  ULONG             ReadMask = 0;
  ULONG             I;
  UCHAR             Byte;
  NTSTATUS          St;

  if (Disp == NULL || Out == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  RtlZeroMemory(&R, sizeof(R));
  R.Disp = Disp;
  R.Port = Port;
  R.Op = "hdcp probe";
  R.Verb = NULL;
  R.Field = "bytes";
  R.Reg = RKG_DISP_HDCP_REG_BCAPS;
  R.Val = 1;
  // 软复位之后丢弃的那一笔读本从机的 Bcaps（只读、没有副作用），不碰 0x3A 读集合以外的地址。
  // HdmiTestMask 的 bit10、bit11 不用在这里：诊断行只给 SCDC。失败行由入口写（Info 为空）。
  R.FlushSlave = RKG_DISP_DDC_HDCP_ADDR;
  R.FlushReg = RKG_DISP_HDCP_REG_BCAPS;
  R.Info = NULL;
  R.Mask = 0u;
  // 端口号先单独判：越界时 FailSeen/FailCount 取不到下标，这里无条件写一行，形状同 XferStart 里那一行。
  // 端口 0 没有 SCDC 守护那条例外：FirstPortModeset = 0 时与读 EDID 同一规则拒绝。
  if (R.Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_LOG_DDC " %s: port %u is not a display port", R.Op, R.Port);
    Out->Result = RKG_DISP_HDCP_BAD_PORT;
    return STATUS_INVALID_PARAMETER;
  }
  R.Port0Allow = 0;
  R.Port0AllowName = "port0 allow";
  R.FailSeen = &Disp->DdcHdcpFailSeen[R.Port];
  R.FailCount = Disp->DdcHdcpFailCount[R.Port];
  St = RkgDispDdcXferStart(&R, &D);
  if (!NT_SUCCESS(St)) {
    // 入口拒绝：结果按 D.Why 归类（开关或访问检查拒绝 = port-refused，HPD 低 = hpd-low，其余 = not-ready），
    // 没有总线事务，计数与用时都是 0。
    Out->Result = RkgDispCalcHdcpResult(0u, RkgDispDdcHdcpWhy(&D), D.Nacks, D.Timeouts);
    Out->ElapsedMs = 0;
    goto Done;
  }
  // 0x40 Bcaps：第一个字节只因 NACK 失败 = 0x3A 上没有 HDCP 端口，不再读后面。
  if (RkgDispDdcReadByte(&D, RKG_DISP_DDC_HDCP_ADDR, 0, RKG_DISP_HDCP_REG_BCAPS, &Byte)) {
    ReadMask |= RKG_DISP_HDCP_READ_BCAPS;
    Out->Bcaps = Byte;
    // 0x00～0x04 Bksv：没读全整趟记 partial（读到的字节不保存，ReadMask 只在五个字节全到时置位）。
    R.Val = RKG_DISP_HDCP_KSV_BYTES;
    for (I = 0; I < RKG_DISP_HDCP_KSV_BYTES; I++) {
      R.Reg = RKG_DISP_HDCP_REG_KSV + I;
      if (!RkgDispDdcReadByte(&D, RKG_DISP_DDC_HDCP_ADDR, 0, R.Reg, &Ksv[I])) {
        break;
      }
    }
    if (I == RKG_DISP_HDCP_KSV_BYTES) {
      ReadMask |= RKG_DISP_HDCP_READ_KSV;
      Out->KsvOnes = RkgDispCalcHdcpKsvOnes(Ksv);
    }
    // 0x50 HDCP2Version：读失败只把 HDCP 2.2 记"未知"，不算整次失败。
    R.Reg = RKG_DISP_HDCP_REG_HDCP2VER;
    R.Val = 1;
    if (RkgDispDdcReadByte(&D, RKG_DISP_DDC_HDCP_ADDR, 0, RKG_DISP_HDCP_REG_HDCP2VER, &Byte)) {
      ReadMask |= RKG_DISP_HDCP_READ_HDCP2VER;
      Out->Hdcp2Version = Byte;
    }
  }
  RkgDispDdcXferStop(Disp, &D);
  Out->ReadMask = ReadMask;
  Out->Nacks = D.Nacks;
  Out->Timeouts = D.Timeouts;
  Out->ElapsedMs = RkgDispDdcElapsedMs(&D);
  Out->Result = RkgDispCalcHdcpResult(ReadMask, (D.Fail != NULL) ? RkgDispDdcHdcpWhy(&D) : RKG_DISP_HDCP_WHY_NONE,
                                      D.Nacks, D.Timeouts);

Done:
  // 每次读一行：结果码、解码出的 1 的个数、三处读数的原值与两个计数。不写 Bksv 原值。
  GpuLog('I', RKG_DISP_LOG_DDC " port %u hdcp probe: result %s ksv-ones %u bcaps 0x%02x hdcp2ver 0x%02x "
         "nacks %u timeouts %u %u ms", R.Port, RkgDispCalcHdcpResultName(Out->Result), Out->KsvOnes, Out->Bcaps,
         Out->Hdcp2Version, Out->Nacks, Out->Timeouts, Out->ElapsedMs);
  return STATUS_SUCCESS;
}

// ---- 诊断 Escape 0xE05 DISP_HDCP 的查询体 ----------------------------------------------------------------------------
// 端口号不是本驱动的显示口（RKG_DISP_PORT_COUNT 内）时返回 STATUS_INVALID_PARAMETER：没有探测可言，只写一行 E
// （对象、字段与取值），不写结果 I 行——入口拒绝里唯一不写结果 I 行的例外（其余拒绝路径都写结果 I 行）。
// 其余端口调 RkgDispDdcHdcpRead 读一趟（结果 I 行由读入口写），再把探测结果搬进 Escape 的出参：
// hdcp14 / repeater / hdcp22 三格用 dispout_calc.c 的纯函数解出，Escape 只做搬运，不再自己判定。
NTSTATUS
RkgDispHdcpQuery (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ rkgpu_disp_hdcp *Out)
{
  RKG_DISP_HDCP_PROBE P;
  NTSTATUS            St;

  if (Disp == NULL || Out == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(Out, sizeof(*Out));
  Out->port = Port;
  if (Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_LOG_DDC " hdcp query: port %u is not a display port (0 or 1)", Port);
    Out->result = RKG_DISP_HDCP_BAD_PORT;
    return STATUS_INVALID_PARAMETER;
  }
  St = RkgDispDdcHdcpRead(Disp, Port, &P);
  Out->result = P.Result;
  Out->read_mask = P.ReadMask;
  Out->ksv_ones = P.KsvOnes;
  Out->bcaps = P.Bcaps;
  Out->hdcp2_version = P.Hdcp2Version;
  Out->nacks = P.Nacks;
  Out->timeouts = P.Timeouts;
  Out->elapsed_ms = P.ElapsedMs;
  Out->hdcp14 = RkgDispCalcHdcp14(P.KsvOnes);
  Out->repeater = RkgDispCalcHdcpRepeater(P.Bcaps);
  Out->hdcp22 = RkgDispCalcHdcp22(P.Hdcp2Version,
                                  (P.ReadMask & RKG_DISP_HDCP_READ_HDCP2VER) != 0u ? 1u : 0u);
  return St;                                       // 读入口的参数都核过，这里只回成功；成败看结果码
}

// ---- 本口 I2CM 要重新初始化 ------------------------------------------------------------------------------------
// 只把本口的"已初始化"标记清 0，不访问任何寄存器：下一次 DDC 事务拿到本口 DdcLock、过了时钟守卫之后才做初始化。
// 调用方持本口 DdcLock：标记的读、置 1 与清 0 都在这把锁里，清除不会落在事务"读到 0"与"初始化后置 1"之间而丢失。
// 不访问寄存器，所以本口时钟关着、PHY 在复位中时调用也安全。
VOID
RkgDispDdcI2cmInvalidate (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  InterlockedExchange(&Disp->DdcI2cmReady[Port],
                      (LONG)RkgDispCalcDdcReadyNext((uint32_t)Disp->DdcI2cmReady[Port], RKG_DISP_DDC_READY_EV_INVALIDATE));
}

// PHY 写锁相环、lane 或关断，控制器配置：这几段会关掉本口链路时钟或改控制器状态，事务途中发生时访问 0xB0 以上的
// 偏移会 SError（开发板实测）。调用方在动寄存器之前调 RkgDispDdcLinkHold：拿本口 DdcLock（进行中的事务先做完，
// 新事务在这把锁里查时钟守卫），并把本口"已初始化"标记清 0；写完调 RkgDispDdcLinkRelease。调用方可以持 Disp->Lock
// （锁序先 Disp->Lock 后 DdcLock）。PASSIVE。
VOID
RkgDispDdcLinkHold (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RkgLockAcquire(&Disp->DdcLock[Port]);
  RkgDispDdcI2cmInvalidate(Disp, Port);
}

VOID
RkgDispDdcLinkRelease (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RkgLockRelease(&Disp->DdcLock[Port]);
}
