// dispout_calc.h：显示纯函数与内核共用的常量与结构（纯头，不含内核头）。
// 文档：DSP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 内核（经 dispout.h）、纯函数文件 dispout_calc.c 与主机单测 test/hosttest_disp.c 都包含本头，原因码、结论码、
// 计划结构与输入结构只有这一份。只用 stdint 类型，不引用 rk3588gpu.h 与 ntddk.h（纯函数约束）。
#ifndef DISPOUT_CALC_H
#define DISPOUT_CALC_H

#include "dispout_regs.h"   // uint32_t、端口与窗口编号等常量（经 rk3588gpu_wddm.h）

// ---- 源与目标的规模 --------------------------------------------------------------------------------------------------
// 三个显示源与三个目标：源 0、1 与目标 0、1 是两个 HDMI 口，源 2 与目标 2 是 DP。目标 2 不是物理口，按口号定长的
// 数组仍只有 2 项（RKG_DISP_PORT_COUNT）：凡以目标号为下标访问那些数组的地方先用 RkgDispCalcTgtIsHdmiPort 判
// "是不是 HDMI 口"，不是时跳过。叠加平面的局部数组按源号定长，项数是 RKG_DISP_MPO_SRC_COUNT（2）；源 2（DP）
// 没有叠加平面，按源号越界拒绝。源与目标的个数放在本头：纯函数文件（dispout_calc.c）要用，而它不包含 dispout.h。
#define RKG_DISP_SRC_COUNT                3u               // 三个显示源（源 0 = 第一个口，源 1 = 第二个口，源 2 = DP）
#define RKG_DISP_TGT_COUNT                3u               // 三个目标，与源一一对应
#define RKG_DISP_TGT_DP                   2u               // DP 的目标号，也是它的子设备 UID（0、1 是两个 HDMI 口）
// PortMask 里 DP 目标的那一位。PortMask 的位 = 目标号（也是子设备 UID）：bit0 第一个口、bit1 第二个口、
// bit2 DP。开关 DpPort 为 0 时这一位不置，源数、子设备数与 VidPn 的目标 2 都退回两个 HDMI 口。
#define RKG_DISP_TGT_BIT_DP               (1u << RKG_DISP_TGT_DP)
// IrqEnable 镜像的保持位：系统关掉 CRTC_VSYNC 时硬件翻转队列还有待回放的项，VP 的帧开始（场）中断保持打开，
// 队列空了再撤掉（RkgDispCalcIrqRearmPorts 把它与 FS_FIELD 一起当作打开 VP2 的条件）。位 7 在镜像的现有位
// 0x20（FS_FIELD）、0x40（第二个口）、0x04（目标 2）之外，只在镜像里用，不写进 INT_EN。
#define RKG_DISP_IRQ_HWFQ_HOLD            0x00000080u
// 全部已定义的显示目标位掩码（bit0 目标 0、bit1 目标 1、bit2 目标 2）。
#define RKG_DISP_TGT_MASK_ALL             ((1u << RKG_DISP_TGT_COUNT) - 1u)
// 全部显示源的标识（对应 WDK d3dukmdt.h 的 D3DDDI_ID_ALL，dispout_vidpn.c 编译期断言同值）。
#define RKG_DISP_ID_ALL                   0xFFFFFFFDu

// 仅驱动目标 2（DP）的源在多平面核对时的平面数与层号结论码（RkgDispCalcMpoDpTargetReject）。
// VP0 仅分配槽 0 的 CLUSTER0 作桌面扫描，无第二个窗口承载叠加层。
#define RKG_DISP_MPO_DP_OK                0u   // 非单接目标 2，或单接目标 2 的层 0 单平面
#define RKG_DISP_MPO_DP_REJ_COUNT         1u   // 单接目标 2 的源请求多于 1 个平面
#define RKG_DISP_MPO_DP_REJ_LAYER         2u   // 单接目标 2 的源请求非 0 层号

// AVI 量化范围的来源码（日志去重与计数用）。
#define RKG_DISP_AVI_SRC_DEFAULT          0u
#define RKG_DISP_AVI_SRC_EDID_SELECTABLE  1u
#define RKG_DISP_AVI_SRC_EDID_LIMITED     2u
#define RKG_DISP_AVI_SRC_FORCED_LIMITED   3u
#define RKG_DISP_AVI_SRC_FORCED_FULL      4u
#define RKG_DISP_AVI_SRC_COUNT            5u   // 来源码的个数（按来源计数的数组长度）

// 目标 2（DP）能不能有模式集与路径（RkgDispCalcDpTargetState 的结论码）。开关把它报出来、连接器又报告接上时才可用；
// 不可用时目标 2 的模式集为空，含它的路径判不支持，原因用 RkgDispCalcDpTargetStateName 写进日志。
#define RKG_DISP_DP_USABLE                0u   // PortMask 含 bit2，且 Tgt[2].Connected 非 0
#define RKG_DISP_DP_NOT_REPORTED          1u   // PortMask 不含 bit2（开关 DpPort = 0）：系统不知道有这个目标
#define RKG_DISP_DP_DISCONNECTED          2u   // 报出来了，但连接器没有报告接上

// 第一个口桌面窗口的待写描述记下多久仍没有翻页写成就写一行 W（端口 0 停在背景色或旧画面上，要在日志里看得出来）。
// 判定见 RkgDispCalcPort0WaitWarn。
#define RKG_DISP_P0WAIT_WARN_MS           2000u
// 垂直同步 DPC 看这份描述的一拍怎么办（RkgDispCalcPort0WaitPlan 的结论，dispout_flip.c 的 RkgDispFlipPort0Watch 用）。
#define RKG_DISP_P0WAIT_COUNT             0u   // 仍然计时，还没到阈值
#define RKG_DISP_P0WAIT_WARN              1u   // 到了阈值：写那一行 W
#define RKG_DISP_P0WAIT_PAUSE             2u   // 源不可见、也还没有翻页来过：这一段不计，起点推到这一拍

// 进待机之前关第一个口桌面窗口的三种做法（RkgDispCalcPort0CloseWait 的结论，换模式、显示器唤醒与关显示器共用）。
// "不出帧"是 RkgDispCalcPort0VpHalt 不为 RKG_DISP_P0VP_RUN：VP2 待机，或 PHY0 复位置位着、VP2 没有像素时钟。
#define RKG_DISP_P0CLOSE_WAIT    0u   // 在出帧：照旧写关窗口并等提交位自清
#define RKG_DISP_P0CLOSE_SKIP    1u   // 不出帧、窗口已关：一笔不写、不等
#define RKG_DISP_P0CLOSE_NOWAIT  2u   // 不出帧、窗口还开着：写关窗口的笔、不等（恢复出帧时随下一笔提交生效）

// 第一个口的 VP2 此刻出不出帧（RkgDispCalcPort0VpHalt 的结论）。
#define RKG_DISP_P0VP_RUN        0u   // 在出帧：提交位会自清，待机回执会来
#define RKG_DISP_P0VP_STANDBY    1u   // 待机：不取影子寄存器
#define RKG_DISP_P0VP_NO_CLOCK   2u   // 不在待机，但 PHY0 的复位由本驱动置位着：没有像素时钟、没有帧结束

// 第一个口读 EDID 的计划：RkgDispCalcPort0EdidReadPlan 定前三种，RkgDispCalcPort0EdidPlanHpd 再按热插拔电平把
// 要读的两种（DIRECT、PHY_LOCK）判为 NO_SINK。接上处置、上电后的补读与停机补读共用这一份判据。
#define RKG_DISP_P0EDID_DIRECT   0u   // 口在出图（VP2 本层点亮，或固件点亮着、链路时钟开着）：直接读
#define RKG_DISP_P0EDID_PHY_LOCK 1u   // 口关着：PHY0 临时锁相给出链路时钟再读，读完 PHY0 回复位
#define RKG_DISP_P0EDID_REFUSE   2u   // 其余（既不亮也不关，或快照无效）：不读，一笔不写
#define RKG_DISP_P0EDID_NO_SINK  3u   // 热插拔为低（接收端没接或没上电）：不读，一笔不写，按没有 EDID 处置

// 第一个口读 EDID 的计划的原因（RkgDispCalcPort0EdidReadPlan 的 *Why，日志用 RkgDispCalcPort0EdidWhyName）。
#define RKG_DISP_P0EDID_WHY_VP_LIT  0u   // DIRECT：VP2 由本层点亮着（RkgDispVpLit）
#define RKG_DISP_P0EDID_WHY_FW_LIT  1u   // DIRECT：固件点亮着，链路时钟开着（RkgDispCalcPort0FwLit）
#define RKG_DISP_P0EDID_WHY_OFF     2u   // PHY_LOCK：口关着（VP2 不亮、PHY0 在复位中、快照有效）
#define RKG_DISP_P0EDID_WHY_MIDWAY  3u   // REFUSE：既不亮也不关（一次性准备做过，或 PHY0 已出复位而 VP2 不亮）
#define RKG_DISP_P0EDID_WHY_NO_SNAP 4u   // REFUSE：快照无效
#define RKG_DISP_P0EDID_WHY_HPD_LOW 5u   // NO_SINK：SOC_STATUS1 bit16（hdmi0 的热插拔电平）读到 0

// ---- 取快照时第一个口时钟的判定（RkgDispCalcPort0SnapClock 的结论码） ----------------------------------------
// 取快照时一次定下两个量：Port0SnapClockKhz 是固件实际在第一个口上出的像素时钟（0 = 没在出或不知道），
// Port0RelockKhz 是写回时重走 PHY0 用的像素时钟（0 = 无从写回）。结论码的名字写进日志（RkgDispCalcPort0SnapPhyName）。
#define RKG_DISP_P0SPHY_UNREAD   0u   // PHY0 的 12 项没取全：两个量都为 0
#define RKG_DISP_P0SPHY_EXACT    1u   // 某个候选时钟与 12 项逐项相同：两个量都为它
#define RKG_DISP_P0SPHY_RATE     2u   // PHY0 在出 R，参数与驱动不同：两个量都为 R（按驱动参数重走同一频率）
#define RKG_DISP_P0SPHY_DARK     3u   // PHY0 没在出像素时钟：快照时钟 0、重走用 VP2 时序的时钟
#define RKG_DISP_P0SPHY_FOREIGN  4u   // PHY0 在出驱动不实施的方式（参数算不出）：同上
#define RKG_DISP_P0SPHY_NOCLOCK  5u   // 其余：两个量都为 0，换模式在第 0 步拒绝

// EXACT 时是哪个候选时钟通过了核对（RKG_DISP_P0_SNAPCLK 的 Candidate）。
#define RKG_DISP_P0SC_NONE      0u   // 不是 EXACT
#define RKG_DISP_P0SC_VP2       1u   // 按 VP2 时序与刷新率算的时钟（刷新率没测到按 60 Hz）
#define RKG_DISP_P0SC_ALT       2u   // 它的 1000/1001 一档（59.94 Hz 一类）
#define RKG_DISP_P0SC_READBACK  3u   // 按 PHY0 的锁相环寄存器反算的时钟

// PHY0 在不在出 TMDS 像素时钟（RkgDispCalcPort0PhyLive 的结论码）与不成立的第一条原因（它的 *Why）。
#define RKG_DISP_P0LIVE_NO         0u
#define RKG_DISP_P0LIVE_YES        1u
#define RKG_DISP_P0LIVE_WHY_NONE   0u   // 成立
#define RKG_DISP_P0LIVE_WHY_GRF    1u   // HDPTX GRF CON0 没读到
#define RKG_DISP_P0LIVE_WHY_PLL_EN 2u   // CON0 的 I_PLL_EN 是 0
#define RKG_DISP_P0LIVE_WHY_LCPLL  3u   // PHY 0x020 的 bit4 置位：LCPLL（FRL）模式，不实施
#define RKG_DISP_P0LIVE_WHY_PCG    4u   // 快照 0x218 的 bit0（PLL_PCG_CLK_EN）是 0
#define RKG_DISP_P0LIVE_WHY_RATE   5u   // 按寄存器反算的码率是 0

typedef struct _RKG_DISP_P0_SNAPCLK {
  uint32_t Verdict;      // RKG_DISP_P0SPHY_*
  uint32_t Candidate;    // RKG_DISP_P0SC_*（只有 EXACT 有意义）
  uint32_t SnapKhz;      // 固件实际在出（进 Port0SnapClockKhz）
  uint32_t RelockKhz;    // 写回重走 PHY0 用（进 Port0RelockKhz）
} RKG_DISP_P0_SNAPCLK;

// ---- 呈现分类 ------------------------------------------------------------------------------------------------
// 按 DXGK_PRESENTFLAGS 的位分四类（[SDK: d3dkmddi.h DXGK_PRESENTFLAGS]）：Blt = 0x1、ColorFill = 0x2、
// Flip = 0x4、FlipWithNoWait = 0x8、FlipWithMultiPlaneOverlay = 0x1000、RedirectedFlip = 0x2000。
// Blt 或 ColorFill 置位时不算 flip，与 ddi.c 的 flip 判据同口径。只有 FLIP 类由 DDI 接受；其余回
// STATUS_NOT_SUPPORTED，这正是新路径下 CDD 的位块呈现走不通的地方。
#define RKG_DISP_PRESENT_FLIP   0u           // 翻页类：接受，不写 DMA
#define RKG_DISP_PRESENT_BLT    1u           // 位块传输类：不支持
#define RKG_DISP_PRESENT_FILL   2u           // 颜色填充类：不支持
#define RKG_DISP_PRESENT_OTHER  3u           // 既不是 flip 也不是 blt / fill：不支持

// ---- SetTargetGamma 的按目标处置（纯函数 RkgDispCalcTgtGammaPlan） ------------------------------------------
// 目标是 VidPn target，端口是物理口；本驱动里两者编号相同（目标 0 = 端口 0 = VP2，目标 1 = 端口 1 = VP1），
// 但含义不同：斜坡按目标号缓存，装表按端口走。复制模式里 VP2（端口 0）的表跟目标 0，目标 1 的斜坡只存不装。
#define RKG_DISP_TGT_GAMMA_OK            0u
#define RKG_DISP_TGT_GAMMA_NO_CTM        3u   // 类型 4 送到 3D 表不可用的口
#define RKG_DISP_TGT_GAMMA_BAD_TARGET    1u   // 目标号越界
#define RKG_DISP_TGT_GAMMA_BAD_ARG       2u   // 输出指针为空

#define RKG_DISP_TGT_GAMMA_ACT_INSTALL   0u   // 立刻装到这个目标的端口
#define RKG_DISP_TGT_GAMMA_ACT_OFF       1u   // 缺省或恒等斜坡：关这个端口的表
#define RKG_DISP_TGT_GAMMA_ACT_STORE     2u   // 只存斜坡、不装表，口点亮时重装

#define RKG_DISP_TGT_GAMMA_WHY_NONE          0u   // 没有特别原因
#define RKG_DISP_TGT_GAMMA_WHY_DEFAULT       1u   // 缺省或恒等斜坡，表关着
#define RKG_DISP_TGT_GAMMA_WHY_NOT_CONNECTED 2u   // 目标没接显示器
#define RKG_DISP_TGT_GAMMA_WHY_STANDBY       3u   // 目标口在待机
#define RKG_DISP_TGT_GAMMA_WHY_PORT_OFF      4u   // 端口不在 PortMask 里或 Gamma 窗口没映射
#define RKG_DISP_TGT_GAMMA_WHY_COUNT         5u

typedef struct _RKG_DISP_TGT_GAMMA_PLAN {
  uint32_t Port;      // 这个目标对应的物理口（0 或 1）
  uint32_t Vp;        // 这个口的 VP（端口 0 = VP2，端口 1 = VP1）
  uint32_t Action;    // RKG_DISP_TGT_GAMMA_ACT_*
  uint32_t Why;       // RKG_DISP_TGT_GAMMA_WHY_*
} RKG_DISP_TGT_GAMMA_PLAN, *PRKG_DISP_TGT_GAMMA_PLAN;

// 翻页诊断的两份记录（RKG_DISP 里只放指针）
typedef struct _RKG_DISP_FLIP_TRACE_ENTRY RKG_DISP_FLIP_TRACE_ENTRY, *PRKG_DISP_FLIP_TRACE_ENTRY;
typedef struct _RKG_DISP_FLIP_TRANS RKG_DISP_FLIP_TRANS, *PRKG_DISP_FLIP_TRANS;
// 每条环形记录 40 字节固定布局（hosttest_core.c 靠断言钉住）。前 32 字节的偏移与只记层 0 时相同，层号与窗口接在
// SegSet 之后，末尾补齐到 8 字节的倍数。
struct _RKG_DISP_FLIP_TRACE_ENTRY {
  uint64_t Handle;    // pSetVidPnSourceAddress->hAllocation（拒绝路径记 0）
  uint64_t Pa;        // 换算后的物理地址（拒绝路径记段内地址原值）
  uint32_t Seq;       // 全局序号（从 1 起）
  uint32_t OwnerPid;  // 分配归属进程 PID（读不到记录为 0）
  uint16_t Source;    // VidPnSourceId
  uint8_t  Class;     // RKG_DISP_FLIP_CLASS_*；拒绝路径记 RKG_DISP_FLIP_CLASS_REJECT
  uint8_t  PrivFlags; // 分配私有标志低 8 位（0x21/0x20/0x8/0）
  uint8_t  StdType;   // 标准分配类型
  uint8_t  ResSeg;    // 最近驻留段（读不到记录为 0）
  uint8_t  Flags;     // RKG_DISP_FLIP_TF_* 的并集
  uint8_t  SegSet;    // 段集合位图低 8 位
  uint8_t  Layer;     // 多平面叠加的层号：0 = 桌面层（普通设扫描地址与层 0），1、2 = 叠加层
  uint8_t  Window;    // 这一层写的窗口（RKG_DISP_WIN_*；0 = 没有可记的窗口，转储打 "none"）
  uint8_t  Pad[6];    // 0：补齐到 40 字节
};
// 类别转变表条目（24 字节，自然对齐）。
struct _RKG_DISP_FLIP_TRANS {
  uint64_t Handle;   // 触发转变的这次翻页的分配句柄
  uint32_t Seq;      // 触发转变的翻页序号（与环形同源）
  uint32_t OwnerPid;
  uint16_t Source;
  uint8_t  Prev;     // 上一个分类（RKG_DISP_FLIP_CLASS_NONE = 该源第一条）
  uint8_t  Cur;      // 新分类
  uint8_t  PrivFlags;
  uint8_t  ResSeg;
  uint8_t  Layer;    // 层号（同环形记录；转变按源与层分别判）
  uint8_t  Window;   // 窗口（同环形记录）
};

// ---- DRM 静态元数据信息帧 --------------------------------------------------------------------------------
// 每口一份：在发与否、最后写成的 30 字节帧、调用方给的序号与同一帧重写的次数。写在 PASSIVE、持 Disp->Lock；
// 诊断只读。Frame 的字节布局与 RKG_DISP_DRM_IF_BYTES 同（dispout_hdmiqp.h），这里另写一份常量是因为 dispout.h 不能
// 包含那个头（它的 _NTDDK_ 段要用 RKG_DISP，包含顺序会成环）。
#define RKG_DISP_DRM_FRAME_BYTES  30u
#define RKG_DISP_DRM_CONTENTS0    0xC60u   // PKT_DRMI_CONTENTS0；八个字写到 0xC7C
#define RKG_DISP_DRM_WRITE_COUNT  8u
#define RKG_DISP_DRM_TX_EN        0x00020000u   // PKTSCHED_PKT_EN bit17 DRMI_TX_EN

// 按需读显示器上 I2C 从机 0x3A 的 HDCP 端口，按 0x40 Bcaps（1 字节）、0x00～0x04 Bksv（5 字节）、
// 0x50 HDCP2Version（1 字节）的顺序逐字节读。只读不写：认证由发送端开始，0x10、0x18、0x60、0x70、0x80 与
// 控制器自带的 HDCP 寄存器（HDCP14_* 0x900～0x938、HDCP2LOGIC_* 0x8E0～0x8E8）一个都不访问；I2CM 的一笔与
// 读 EDID 相同（先写一字节偏移再读），用的偏移都在 hdmi0 的访问白名单里。入口检查与 SCDC 读相同，只有端口 0
// 没有 Port0ScdcWatch 例外：FirstPortModeset = 0 时与读 EDID 同一规则拒绝。只给诊断 Escape 按需调用
// （RkgDispHdcpQuery 接线）；插拔、启动、换模式与每帧路径不调它。
// 传输全程持本口的 DdcLock，不拿 Disp->Lock（锁序同上）。PASSIVE，调用方不得持 DdcLock。
// 每次读一行 I 日志；Bksv 原值不进日志（每台显示器唯一的标识，只算 1 的个数）、不保存。
// 端口 1 与 SCDC 读一样，在 I2CM 初始化之后与出错软复位之后先读一笔本从机的 0x40 丢掉、等 1 ms 再清完成位：
// 软复位之后的第一笔早报完成，不吸收时 Bcaps 会是上一次 DDC 读剩下的字节。第一个口不加这一笔。
#define RKG_DISP_HDCP_OK           0u   // Bcaps 与 Bksv 都读到；HDCP2Version 缺不算失败，只把 2.2 记"未知"
#define RKG_DISP_HDCP_NO_PORT      1u   // 第一个字节 Bcaps 只因 NACK 失败：0x3A 上没有 HDCP 端口
#define RKG_DISP_HDCP_PARTIAL      2u   // Bcaps 读到，Bksv 五个字节没读全
#define RKG_DISP_HDCP_DDC_TIMEOUT  3u   // 字节级超时：单字节重试到顶或超过整次传输的时间上限
#define RKG_DISP_HDCP_HPD_LOW      4u   // 传输前或传输中 HPD 低：显示器没接或正在拔
#define RKG_DISP_HDCP_PORT_REFUSED 5u   // 端口 0 的开关（FirstPortModeset = 0）或访问检查拒绝
#define RKG_DISP_HDCP_BAD_PORT     6u   // 端口号不是本驱动的显示口（入口直接给，不经字节组合）
#define RKG_DISP_HDCP_NOT_READY    7u   // 本口现在读不了：没有显示源、端口表没有基址、窗没映射上、时钟没开

#define RKG_DISP_HDCP_READ_BCAPS    0x1u   // ReadMask bit0：0x40 读到
#define RKG_DISP_HDCP_READ_KSV      0x2u   // bit1：0x00～0x04 五个字节读全
#define RKG_DISP_HDCP_READ_HDCP2VER 0x4u   // bit2：0x50 读到

#define RKG_DISP_HDCP22_NO        0u       // HDCP 2.2 支持三档（Escape 出参的 hdcp22 也用这三个值）
#define RKG_DISP_HDCP22_YES       1u
#define RKG_DISP_HDCP22_UNKNOWN   2u       // 0x50 没读到：不知道，不算失败

#define RKG_DISP_HDCP_WHY_NONE     0u      // 结果分类的失败原因（六个取值，dispout_ddc.c 从 RKG_DISP_DDC_FAIL_* 归过来）
#define RKG_DISP_HDCP_WHY_NACK     1u      // 从机不应答（这一趟没有超时）
#define RKG_DISP_HDCP_WHY_TIMEOUT  2u      // 超时：重试到顶或总时限
#define RKG_DISP_HDCP_WHY_HPD      3u      // HPD 低
#define RKG_DISP_HDCP_WHY_REFUSED  4u      // 端口 0 的开关或访问检查拒绝
#define RKG_DISP_HDCP_WHY_NOTREADY 5u      // 本口读不了（没有显示源、没有基址、窗没映射上、时钟没开）

// ---- 多平面叠加的设扫描地址（一个平面；源 0 与源 1 都接） -------------------------------------------------
// 平面参数的核对结果。0 = 平面开着且参数合格；1 = 平面数为 0 或唯一的平面没开（不写寄存器，继续扫上一帧）；
// 2～6 = 拒绝，一笔寄存器都不写。
// 源号上限为 RKG_DISP_SRC_COUNT（3）：叠加平面只支持源 0、1，源 2（DP）没有叠加平面。
#define RKG_DISP_MPO_OK        0u
#define RKG_DISP_MPO_OFF       1u   // 平面数为 0，或唯一的平面 Enabled = FALSE
#define RKG_DISP_MPO_SOURCE    2u   // 源号越界（只支持源 0、1；上限为 RKG_DISP_SRC_COUNT，3）
#define RKG_DISP_MPO_PLANES    3u   // 平面数不是 1
#define RKG_DISP_MPO_LAYER     4u   // 图层号不是 0
// 第 3 版（…Overlay3）多出来的两种拒绝。第 3 版的平面表是指针数组，平面与上下文都可能为空指针，
// 平面是否开着在平面自己的 InputFlags 里（没有 v1 的 Enabled 字段）。这两项也要写原因。
#define RKG_DISP_MPO_PLANE     5u   // 平面表为空，或第 0 个平面是空指针
#define RKG_DISP_MPO_CONTEXT   6u   // 平面没有上下文，或上下文里没有可用的段地址

// 一个目标这次垂直同步报哪种通知。系统给带多平面标志的翻页项只认带平面 PresentId 的通知，见到 CRTC_VSYNC
// 直接判"不是这一张"，翻页不完成，2 秒后按翻页队列超时进入超时恢复。判据：适配器没报多平面叠加（CapsOn = 0）、
// 或正在等确认的是一次普通翻页（PendingPa 非 0、PendingPresentId 为 0）时报 CRTC_VSYNC；已经向系统声明了硬件
// 翻页队列、本源的某一层有日志缓冲、现在扫的这一帧来自第 3 版设扫描地址（ScanPresentId 非 0）时报类型 18；现在
// 扫的这一帧来自第 3 版设扫描地址时报 CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2；其余报 CRTC_VSYNC。回值就是 SDK 的
// 中断类型号。
#define RKG_DISP_VSYNC_CRTC  3u    // DXGK_INTERRUPT_CRTC_VSYNC：按扫描地址完成翻页
#define RKG_DISP_VSYNC_MPO2  10u   // DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2：按图层的 PresentId 完成翻页
#define RKG_DISP_VSYNC_MPO3  18u   // DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3：按图层的日志下标完成翻页

// ---- 桌面布局与翻页的布局切换计划 --------------------------------------------------------------------------
// "布局"取分配记录的 RKG_ALLOC.Layout 与翻页快照的 RKG_DISP_FLIP_ALLOC.Layout：0 = 线性、1 = AFBC
// （surfdesc.h 的 RkgSurfValidate 填）。翻页按它选整面长度与写清单。
#define RKG_DISP_LAYOUT_LINEAR            0u
#define RKG_DISP_LAYOUT_AFBC              1u
// AFBC 超块边长（像素）：行距 = ⌈宽 ÷ 16⌉ × 64 字节，总长见 RkgDispCalcAfbcTotal。
#define RKG_DISP_AFBC_BLOCK               16u
// 写清单容量：线性两笔（与起点逐笔相同）、AFBC 三笔。
#define RKG_DISP_BASE_WRITE_COUNT_LINEAR  2u
#define RKG_DISP_BASE_WRITE_COUNT_AFBC    3u

// 路径字段的接受口径。四个入参是 GammaRamp.Type、ContentTransformation.Scaling、
// ContentTransformation.Rotation、VidPnTargetColorBasis 的原值；Gamma 接受 0～3
// （0/1 缺省、2 RGB256x3x16、3 DXGI_1），Matrix 为 1（开关 ColorTransform 为 1）时另接受 4，
// 5 与其它值回拒因。缩放接受 1～4（Identity、Centered、Stretched、AspectRatioCenteredMax），5（Custom）与 253
// 仍拒。返回 RKG_DISP_PATH_FIELD_*（0 = 合格）。
// 旋转、缩放的"未定"（0、254、255）仍然接受，只有明确写了而驱动不支持的值才回拒因。*Degrees 只在旋转
// 合格时写角度，可为 NULL。
#define RKG_DISP_PATH_FIELD_OK       0u      // 全部合格
#define RKG_DISP_PATH_FIELD_GAMMA    1u      // GammaRamp.Type 写了不支持的值（开关为 0 时的 4、5 与其它 >3 的值）
#define RKG_DISP_PATH_FIELD_SCALING  2u      // 缩放写了不支持的值
#define RKG_DISP_PATH_FIELD_ROTATION 3u      // 旋转写了不支持的值
#define RKG_DISP_PATH_FIELD_COLOR    4u      // 颜色基准写了不支持的值

// 路径缩放的解析与核对。输入路径的缩放原值、窗口类别（RKG_DISP_SCALE_WIN_*）、源宽高与目标有效区。规则与
// RkgDispCalcPathPairOk 相同（dispout_regs.h）：已 pin 的缩放只按那一种判，IDENTITY 而尺寸不等不可行；未定（0、254、
// 255）时同尺寸按 IDENTITY，不同尺寸依次取 ASPECTRATIOCENTEREDMAX、STRETCHED、CENTERED 中第一种可行的；窗口类别 NONE
// 只接受同尺寸。可行时 *Plan 是按实际执行的缩放算出的计划、*UseScaling 是实际执行的缩放。返回 RKG_DISP_PATH_SCALE_*
// （0 = 可行）。
#define RKG_DISP_PATH_SCALE_OK       0u      // 可行
#define RKG_DISP_PATH_SCALE_PLAN     2u      // 缩放对这对尺寸不可行（倍率、源宽、偶数宽或尺寸不配），拒因在 Plan->Result
#define RKG_DISP_PATH_SCALE_PARAM    3u      // 参数不全：尺寸为 0、窗口类别或缩放取值不对

// 一个口的桌面窗口在一笔翻页里的写法（RkgDispCalcDeskFlipPlan 的输出，两个口相同）。
#define RKG_DISP_DESKFLIP_ADDR      0u   // 窗口不知道（第一个口沿用固件窗口、第二个口没绑）：只写扫描地址（线性）
#define RKG_DISP_DESKFLIP_TABLE     1u   // 按窗口描述与这块缓冲写整张窗口表，与地址同一笔 CFG_DONE
#define RKG_DISP_DESKFLIP_HOLD      2u   // 不动窗口：这块缓冲配不上窗口描述，这一笔记成已扫
// 不动窗口的原因（只在 RKG_DISP_DESKFLIP_HOLD 时非 0）。
#define RKG_DISP_DESKFLIP_R_OK      0u
#define RKG_DISP_DESKFLIP_R_SEQ     1u   // 缓冲属于比描述更早的一次提交
#define RKG_DISP_DESKFLIP_R_SIZE    2u   // 缓冲宽高不等于描述的源宽高
#define RKG_DISP_DESKFLIP_R_SHORT   3u   // 缓冲的行距或长度装不下窗口
#define RKG_DISP_DESKFLIP_R_ESMART  4u   // AFBC 缓冲而桌面窗口不是 Cluster
#define RKG_DISP_DESKFLIP_R_LAYOUT  5u   // 布局不是线性或 AFBC；或窗口不知道而缓冲不是线性
#define RKG_DISP_DESKFLIP_R_COUNT   6u

typedef struct _RKG_DISP_DESKFLIP_IN {
  uint32_t WinW;           // 描述的源宽（0 = 窗口不知道）
  uint32_t WinH;           // 描述的源高
  int32_t  WantSeq;        // 描述所属的提交号（RKG_DISP.Port0WantSeq 或 Port1WantSeq；0 = 不限）
  int32_t  CommitSeq;      // 这块缓冲所属的提交号（Src[].CommitSeq）
  uint32_t Layout;         // 缓冲的布局（RKG_DISP_LAYOUT_*）
  uint32_t BufW;           // 缓冲的宽
  uint32_t BufH;           // 缓冲的高
  uint32_t Pitch;          // 缓冲的行距（字节）
  uint64_t Len;            // 缓冲的整面长度（字节）
  uint32_t Cluster;        // 桌面窗口是 Cluster 窗口
  uint32_t Reserved;
} RKG_DISP_DESKFLIP_IN, *PRKG_DISP_DESKFLIP_IN;

// 一个口的窗口描述在垂直同步 DPC 里要写的那一行（RkgDispCalcDeskTableNote 的输出）。
#define RKG_DISP_DESK_NOTE_NONE     0u   // 不写
#define RKG_DISP_DESK_NOTE_WRITTEN  1u   // 这份描述的整张窗口表已由翻页写成，写一行 I（每份描述一次）
#define RKG_DISP_DESK_NOTE_LATE     2u   // 描述记下已到阈值仍没有翻页写成，写一行 W 与最近一次不写的原因（每份描述一次）

// Cluster 桌面窗口 WIN_CTRL1 里本驱动管的位：两个缩放模式位 [15:12] 与竖向隔行取位 bit28（GT2）、bit29（GT4）。
// 厂商内核与主线每次更新窗口都按本次的缩放写这两个隔行取位，不隔行取时写 0
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3737-3742、ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:605-606]。
#define RKG_DISP_DESK_CL_CTRL1_MASK \
  (RKG_DISP_MPO_CL_CTRL1_MASK | RKG_DISP_MPO_CL_CTRL1_GT2 | RKG_DISP_MPO_CL_CTRL1_GT4)

// 用户态 AFBC 主表面的修饰符：ARM AFBC、16×16 超块、YTR、稀疏（DRM_FORMAT_MOD_ARM_AFBC 的 0x51）
// [参考: mesa/src/mesa-b/include/drm-uapi/drm_fourcc.h DRM_FORMAT_MOD_VENDOR_ARM、DRM_FORMAT_MOD_ARM_AFBC、AFBC_FORMAT_MOD_BLOCK_SIZE_16x16、
// AFBC_FORMAT_MOD_YTR、AFBC_FORMAT_MOD_SPARSE]。内核的 AFBC 布局即这一种。
#define RKG_DISP_AFBC_MOD_DESK          0x0800000000000051ull
#define RKG_DISP_AFBC_MOD_VENDOR_SHIFT  56u
#define RKG_DISP_AFBC_MOD_VENDOR_ARM    0x08ull
#define RKG_DISP_AFBC_MOD_BLOCK_MASK    0xFull
#define RKG_DISP_AFBC_MOD_BLOCK_16X16   0x1ull
#define RKG_DISP_AFBC_MOD_YTR           0x10ull
#define RKG_DISP_AFBC_MOD_SPLIT         0x20ull
#define RKG_DISP_AFBC_MOD_SPARSE        0x40ull

// 厂商内核按缓冲宽高、格式、修饰符与旋转给一个 Cluster 窗口写的 AFBC 各字段（RkgDispCalcClAfbcRef 的输出，15 项）。
// 每项是"块内偏移已加窗口基址、本项比对的位、厂商的取值"；扫描地址（WIN_YRGB_MST、AFBCD_HDR_PTR）随帧变化，不在表里。
#define RKG_DISP_CL_AFBC_REF_COUNT      15u

// 端口关停与恢复的步骤码、标志与失败处置。步骤码 0、7、9 不用，表里没有这些码。
#define RKG_DISP_PWR_STEP_CHECK      1u   // 前提核对（只读）
#define RKG_DISP_PWR_STEP_LAYER_OFF  2u   // 关窗口（端口 1：关 ESMART0；端口 0：关叠加、光标与桌面窗口）
#define RKG_DISP_PWR_STEP_VP_OFF     3u   // 停止出图并等待机回执（RkgDispModeVpOff：端口 1 撤回 VP1，端口 0 让 VP2 进待机）
#define RKG_DISP_PWR_STEP_PHY_OFF    4u   // PHY 三个复位置位（端口 1：RkgDispHdptxStopCleanup；端口 0：RkgDispHdptxPhyPowerOff）
#define RKG_DISP_PWR_STEP_TXON_OFF   5u   // 端口 1：TX_ON 恢复进入前值（RkgDispHdmiQpTxOnRestore）
#define RKG_DISP_PWR_STEP_PROGRAM    6u   // 按当前模式重做点亮（失败时按 1080p60 回落再试，两个口同一规则）
#define RKG_DISP_PWR_STEP_LAYER_ON   8u   // 端口 1：绑 ESMART0（RkgDispPort1Bind）
#define RKG_DISP_PWR_STEP_SCAN       10u  // 写当前扫描地址
#define RKG_DISP_PWR_STEP_LINK_OFF   11u  // 关扰码、清显示器的 SCDC（RkgDispHdmiQpLinkOff），两个口都排在置 avmute 之后、关图层与停 VP 之前
#define RKG_DISP_PWR_STEP_AVMUTE_ON  12u  // 置 avmute 并等 50 ms（RkgDispHdmiQpAvmuteSetBegin / Settle），两个口的关停都排第一（端口 0 在核对之后）
#define RKG_DISP_PWR_STEP_MAX        10u  // 一张步骤表最多几步（端口 1 带 F_LIT 的恢复：关停六步 + 恢复四步）

// 关链路结合 CMU_STATUS 时钟守卫的处置（RkgDispCalcLinkOffCmuPlan 返回值）。
#define RKG_DISP_LINK_OFF_WRITE      0u   // 时钟全开且需要关链路：写源端扰码关，必要时清显示器 0x20
#define RKG_DISP_LINK_OFF_SKIP_OK    1u   // 不写寄存器、不算失败（写入决定为零写入，或状态未知且本口时钟关着）
#define RKG_DISP_LINK_OFF_FAIL_CLOCK 2u   // 状态为开而本口时钟关着：不写寄存器、判失败
#define RKG_DISP_PWR_F_OFF           0x1u // 本口现在关着（标志位 0x2、0x4 保留不用）
#define RKG_DISP_PWR_F_LIT           0x8u // 端口 1 的 VP1 仍由本驱动点着（恢复路径没走关停）：恢复前先走关停表
#define RKG_DISP_PWR_FAIL_STOP       0u   // 停下：关停时一笔没写或没写成；恢复时两个口均按关输出收口并报告断开
#define RKG_DISP_PWR_FAIL_NEXT       2u   // 记失败，接着做下一步（码值 1 保留不用）

// 第一个口整组写回（停止设备交还固件、换模式失败、10 秒重写回）的步骤码，RkgDispCalcPort0WbSteps 按执行顺序给出。
// 关链路要在恢复视频端口与 PHY 之前做：恢复之后 VP2 回到固件的状态，控制器的 ipi 与 vidqp 两路时钟关着
// （开发板实测 cmu_status 0x25a），时钟守卫不放行，扰码关不掉。
#define RKG_DISP_WB_STEP_LINK_OFF    1u   // 关扰码、清显示器的 SCDC（RkgDispHdmiQpLinkOff），控制器时钟还开着时做
#define RKG_DISP_WB_STEP_RESTORE     2u   // 恢复视频端口与 PHY：重走 PHY0 并按快照写回各项，或按生效模式重新点亮，或只清待机
#define RKG_DISP_WB_STEP_LINK_SET    3u   // 按写回之后实际出的那组时钟设一次链路（RkgDispHdmiQpLinkSet）
#define RKG_DISP_WB_STEP_MAX         3u   // 一张写回步骤表最多几步

// ---- 显示器关闭期间的事件表与第一个口的开关门槛 ----------------------------------------------------------------
// 事件表：驱动在关闭期间会到来的每个事件上先问 RkgDispCalcPowerEvent，再按返回值执行，所以单测核到的就是
// 驱动在关闭期间的行为。Port 是本事件涉及的口（停止设备传 RKG_DISP_PWR_EV_ANY_PORT）。
#define RKG_DISP_PWR_EV_FLIP       1u   // 设扫描地址（翻页）
#define RKG_DISP_PWR_EV_HPD_OUT    3u   // 热插拔拔掉（第二个口）
#define RKG_DISP_PWR_EV_COMMIT     4u   // CommitVidPn 换模式
#define RKG_DISP_PWR_EV_RETRY      5u   // 10 秒重写回定时器（第一个口）
#define RKG_DISP_PWR_EV_STOP       6u   // 停止设备
#define RKG_DISP_PWR_EV_CURSOR     7u   // 硬件光标的形状与位置（按口）
#define RKG_DISP_PWR_EV_ANY_PORT   0xFFFFFFFFu   // 停止设备这类不分口的事件
#define RKG_DISP_PWR_ACT_NORMAL    0u   // 仍然做硬件动作（本口没关着）
#define RKG_DISP_PWR_ACT_RECORD    1u   // 只记记录（地址、模式、连接态），不写硬件、不拒绝
#define RKG_DISP_PWR_ACT_SKIP      2u   // 这一次硬件动作不做，恢复时按当前状态补写
#define RKG_DISP_PWR_ACT_CANCEL    3u   // 取消定时器，不要重设

// 旧入口的输出位深策略（纯函数，任意 IRQL）。输入开关 DeepColor、端口号、显示器的 EDID 能力与模式的像素时钟（kHz），
// 输出 RGB 的线路位深（8 或 10）、交给 PHY 的码率（字符率 × 10）与原因码。10 位的条件按厂商驱动的模式能力：开关非 0、
// 显示器声明 DC_30BIT、10 位字符率（像素时钟 × 10 / 8）不超过 min(EDID 算出的链路上限 LinkMaxKhz，源端 600 MHz)
// （没有链路上限时按 340 MHz）。判序（先判先记）：端口号越界、开关 0、显示器没有声明 DC_30BIT（Info 为 NULL 算同一条）、
// 超过上限。线路位深最终由 RkgDispCalcWireBits 定（新接口取系统选定的位深，旧入口取这里的结果并核对锁相环）。
#define RKG_DISP_DEEP_IS_10       0u   // 10 位：上面的条件全部满足
#define RKG_DISP_DEEP_SWITCH_OFF  1u   // 8 位：开关 DeepColor 为 0（注册表写了 0）
#define RKG_DISP_DEEP_NO_SINK     2u   // 8 位：显示器没有声明 DC_30BIT（没有 EDID 或没有深色能力位算同一条）
#define RKG_DISP_DEEP_OVER_SINK   3u   // 8 位：10 位字符率超过 min(显示器的链路上限, 源端 600 MHz)
#define RKG_DISP_DEEP_BAD_PORT    4u   // 8 位：端口号不在端口表里

// ---- 呈现 GPU 拷贝的契约与纯函数（主机单测 H19；含 10 位色深） ----------------------------------------
// 做法：用户态驱动预先编好拷贝模板流（普通、红蓝交换；第 2 版登记另带一段 10 位转换，地址按交换流之后 64 字节
// 对齐派生），建上下文后经渲染类 Escape 0xC41 登记给交帧用的那个上下文；每帧交帧时内核按登记与分配记录往这次
// Present 的 DMA 缓冲里写指令与参数块（RKG_PRESENT_BLT_PARAMS，Reserved[0] 是目的字节序）。
// 指令区以一条 REQ_RESOURCE 开头，其后每个子矩形编 MOV48 参数 / MOV48 模板 / MOV32 长度 / CALL 四条指令；
// 参数块集中在 DMA 开头，指令区在其后。模板流在应用自己的队列上执行。内核不编码 Mali 的描述符与着色器。
// 本节的常量与表面、一帧的两个结构只有本头一份：内核、dispout_calc.c 与 test/hosttest_core.c 都包含本头。
#define RKG_DISP_PBLT_OPS_MAX        6u    // 一次呈现最多几个子矩形（与 RKG_DISP_BLT_OPS_MAX 同口径）

// 指令区开头的 REQ_RESOURCE（8 字节）与它申请的资源。模板流用 RUN_COMPUTE 做拷贝，命令流要先申请计算资源，
// RUN_COMPUTE 才会执行；没有申请时命令流停在 RUN_COMPUTE，不报故障。登记的队列由用户态驱动定，它此前申请了哪些
// 资源内核不知道：PanVK 的 0 号队列（顶点与分块子队列）只申请 IDVS 与分块
// [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/csf/panvk_vX_gpu_queue.c:359-370]，本项目的 PanVK 在几何类工作时
// 才追加计算；panfrost 每批开头申请全部四种 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_csf.c:410-411]。
// REQ_RESOURCE 设定的是这条命令流申请的全部资源（不是追加），所以这里申请计算、分块与 IDVS 三种：这是 PanVK 0 号
// 队列可能持有的全集，PanVK 之后只会申请同样的或更大的掩码；panfrost 下一批开头重新申请四种。
// 位定义按 genxml 的 CS REQ_RESOURCE：Compute 第 0 位、Fragment 第 1 位、Tiler 第 2 位、IDVS 第 3 位，操作码 34
// [参考: mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml:532、717-723]。
#define RKG_DISP_PBLT_REQ_RES_BYTES  8u
#define RKG_DISP_PBLT_REQ_RES_MASK   0x0Du // Compute | Tiler | IDVS

// 拒绝原因（纯函数的返回值；0 = 通过）。日志里打原因串，不打印数字。
#define RKG_DISP_PBLT_OK          0u
#define RKG_DISP_PBLT_E_NULL      1u    // 指针为空
#define RKG_DISP_PBLT_E_MAGIC     2u    // 登记的魔数不对
#define RKG_DISP_PBLT_E_VERSION   3u    // 登记的版本不认识
#define RKG_DISP_PBLT_E_FLAGS     4u    // 登记的 Flags 保留位非 0
#define RKG_DISP_PBLT_E_QUEUE     5u    // 登记的队列号不小于上下文队列数
#define RKG_DISP_PBLT_E_GROUP     6u    // 工作组尺寸为 0、越界或不是 4 的倍数
#define RKG_DISP_PBLT_E_TEMPLATE  7u    // 模板流地址为 0 或超 48 位、长度为 0 或超过上限
#define RKG_DISP_PBLT_E_FORMAT    8u    // 表面格式不是 32 位 RGB
#define RKG_DISP_PBLT_E_ADDRESS   9u    // 表面 GPU VA 为 0
#define RKG_DISP_PBLT_E_PITCH     10u   // 行距装不下一行
#define RKG_DISP_PBLT_E_GEOMETRY  11u   // 宽或高为 0
#define RKG_DISP_PBLT_E_RECT      12u   // 矩形越界或为空
#define RKG_DISP_PBLT_E_STRETCH   13u   // 源与目的尺寸不等（不做拉伸）
#define RKG_DISP_PBLT_E_SUBRECT   14u   // 子矩形不在 DstRect 内
#define RKG_DISP_PBLT_E_OPS       15u   // 子矩形个数超过 RKG_DISP_PBLT_OPS_MAX 或输出缓冲不够
#define RKG_DISP_PBLT_E_CALL_OUT  16u   // 指令输出缓冲为空或放不下 4 条
#define RKG_DISP_PBLT_E_CALL_ADDR 17u   // 参数块 GPU VA 为 0 或超 48 位
#define RKG_DISP_PBLT_E_CALL_REGS 18u   // 地址或值寄存器号超 8 位、64 位对越界，或参数/目标/长度寄存器重叠
#define RKG_DISP_PBLT_E_CONV      19u   // 帧的源是 10 位色深，登记却只有第 1 版（没有转换模板流）
#define RKG_DISP_PBLT_E_TILED     20u   // 表面布局不是线性（AFBC 或认不出的值），按线性写会写坏
#define RKG_DISP_PBLT_E_COUNT     21u   // 原因码个数（1～20）；RKG_DISP.PBltShapeSeen 的位图按它取位数

// 红蓝交换的选择结果（RkgDispCalcPBltSwap）。取 0x100 起：这几个码也会进 RkgDispCalcPBltReasonName，
// 与拒绝原因码（0～20）同值就会打出错的原因串。
#define RKG_DISP_PBLT_SWAP_NONE   0x100u   // 源与目的同为 8 位同族，或同为 10 位：用普通模板
#define RKG_DISP_PBLT_SWAP_RB     0x101u   // 8 位源与目的的内存序不同：用红蓝交换模板
#define RKG_DISP_PBLT_SWAP_BAD    0x102u   // 有一边的格式不认识（含 8 位源配 10 位目的）
#define RKG_DISP_PBLT_SWAP_CONV   0x103u   // 10 位源配 8 位目的：用 10 位转换模板（参数块带目的字节序）

// 矩形：四个 int32_t，与内核的 RECT（LONG 是 32 位）逐字段同偏移（dispout.h 断言）。Blt/ColorFill 记录、呈现 GPU 拷贝
// 的帧与子矩形、RkgDispCalcBltRect 都用这一个类型；内核侧把 DXGKARG_PRESENT 的 RECT 经 dispout.h 的 RkgDispBltRectOf
// 按指针读成它，主机单测 H12、H19 用同一份。
typedef struct _RKG_DISP_BLT_RECT {
  int32_t left;
  int32_t top;
  int32_t right;
  int32_t bottom;
} RKG_DISP_BLT_RECT;

// 呈现 GPU 拷贝的一帧描述：dispout_pblt.c 填，dispout_calc.c 的 RkgDispCalcPBltParams 核与算，主机单测 H19 用同一份。

// 一个表面：起点 GPU 地址取 dxgkrnl 在 pAllocationInfo 里给的值，宽高、行距、格式取分配记录
typedef struct _RKG_DISP_PBLT_SURF {
  uint64_t Va;          // 分配起点的 GPU VA
  uint32_t Width;       // 像素
  uint32_t Height;      // 像素
  uint32_t Pitch;       // 字节行距
  uint32_t Format;      // D3DDDIFMT_*（32 位 RGB 的四个值，或 10 位色深的 31：RKG_PRESENT_BLT_FMT_10BIT）
} RKG_DISP_PBLT_SURF;

// 一帧：源与目的两块、两个矩形、登记时给的工作组尺寸
typedef struct _RKG_DISP_PBLT_FRAME {
  RKG_DISP_PBLT_SURF Src;
  RKG_DISP_PBLT_SURF Dst;
  RKG_DISP_BLT_RECT  SrcRect;    // 源表面上的矩形
  RKG_DISP_BLT_RECT  DstRect;    // 目的表面上的矩形（子矩形按它定位）
  uint32_t           GroupSize;  // 每个工作组的调用数（与登记的 RKG_PRESENT_BLT_REG 一致）
  uint32_t           Reserved;
} RKG_DISP_PBLT_FRAME;

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_BLT_RECT) == 16, "blt rect is four int32_t");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_PBLT_SURF) == 24, "pblt surf 24");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_PBLT_FRAME) == 88, "pblt frame 88");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_PBLT_FRAME, Dst) == 24, "frame.Dst at 24");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_PBLT_FRAME, DstRect) == 64, "frame.DstRect at 64");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_PBLT_FRAME, GroupSize) == 80, "frame.GroupSize at 80");

// 呈现拷贝登记（RKG_PRESENT_BLT_REG）的核对原因码 → 载荷里不合格的字段名（拒绝日志用；不是登记核对的原因码回 "?"）。
// 实体在 dispout_calc.c；escape.c 的 0xC41 拒绝行用它。下面的原型段里也有这一条；这里另写一次（同一原型可以重复
// 声明），给不展开原型段的 test/hosttest_core.c 用。
const char *RkgDispCalcPBltRegField(uint32_t Reason);

// ---- 提交路径对呈现记录的分类（主机单测 H21） --------------------------------------------------------------------
// DxgkDdiPresent 的 GPU 拷贝路线把一份带 RKG_SUB_F_PRESENT_BLT 的 RKG_SUB_PRIV 写进这次 Present 的 DMA 私有数据
// （`RkgDispPBltPresent`，`driver/dispout_pblt.c`）。提交时 UMD 段为 0，所以这份结构的头就在私有数据缓冲的开头（KMD 段从 0 偏移开始）。
// 提交路径按下面的纯函数把普通上下文的包分成四类，调用点只看分类结果：
//   * 空包：没有可执行内容，按空操作按序完成（与加这一节之前逐位相同）；
//   * 用户态普通提交：照 RKG_SUB_PRIV 校验，合格后交 RkgWddmSubmit；
//   * 内核写的呈现记录：同一套校验（长度取 KMD 段），合格后交 RkgWddmSubmit；
//   * 分类即拒绝：记录自身的标志或版本自相矛盾，返回 STATUS_INVALID_PARAMETER 并写原因。
// 只有"带 Present 类标志、有 DMA、UMD 段为 0、头是 RKG_SUB_PRIV 且有新标志"这一种包的分类结果与加这一节之前不同。
#define RKG_DISP_SUB_NULL     0u   // 空包
#define RKG_DISP_SUB_USER     1u   // 用户态普通提交
#define RKG_DISP_SUB_PBLT     2u   // 内核写的呈现记录
#define RKG_DISP_SUB_REJECT   3u   // 分类即拒绝

// 分类拒绝的原因码（日志用；0 = 通过）
#define RKG_DISP_SUB_R_OK      0u
#define RKG_DISP_SUB_R_NULL    1u   // 入参为空（调用方不会这样调，单测覆盖）
#define RKG_DISP_SUB_R_EMPTY   2u   // RKG_SUB_F_PRESENT_BLT 与 RKG_SUB_F_EMPTY_SYNC 同时置
#define RKG_DISP_SUB_R_FLAGS   3u   // 呈现记录带了别的标志位
#define RKG_DISP_SUB_R_VERSION 4u   // 呈现记录的版本不是 RKG_SUB_PRIV_VERSION
#define RKG_DISP_SUB_R_COUNT   5u

// 分类的输入：调用方按 DXGKARG_SUBMITCOMMANDVIRTUAL 原样填。ContextSwitch 与 PresentLike 是两个布尔量，
// 不在纯函数里再解一遍提交标志的位（标志位定义在内核头里，本文件编不进主机单测）。
typedef struct _RKG_DISP_SUB_PACKET {
  uint32_t ContextSwitch;   // Flags.ContextSwitch
  uint32_t PresentLike;     // Flags.Present / RedirectedPresent / Flip / FlipWithNoWait 任一
  uint32_t DmaSize;         // DmaBufferSize
  uint32_t KmdSize;         // DmaBufferPrivateDataSize（整块私有数据）
  uint32_t UmdSize;         // DmaBufferUmdPrivateDataSize（UMD 段）
  uint32_t PrivMagic;       // 私有数据开头 4 字节；不足 4 字节填 0
  uint32_t PrivVersion;     // 偏移 4 的两个字节
  uint32_t PrivFlags;       // 偏移 6 的两个字节
} RKG_DISP_SUB_PACKET;

// ---- 分配放哪个段、直接翻转的段门槛（主机单测 H22） ------------------------------------------------------------
// 分配上报表：CreateAllocation 报给 VidMm 的七项（首选段、读/写段集合、CpuVisible、PermanentSysMem、AccessedPhysically、
// ExplicitResidencyNotification、优先级），在这一个纯函数里按一张表算出。alloc.c 只抄结果并存下段集合。
// 类型与常量只有本头这一份：dispout_calc.c、alloc.c 与主机单测 H22 都用它。
#define RKG_DISP_SEG_APERTURE      1u    // 首选段 1：光圈段（系统内存 aperture）
#define RKG_DISP_SEG_APERTURE_SET  0x1u  // 只含第 1 段的读/写集合

// 可显示候选能扫描的 YUV 格式（D3DDDIFORMAT 数值，取四字符码）：NV12 半平面与 YUY2 打包 4:2:2。两个值就是
// surfdesc.h 的 RKG_D3DFMT_NV12 / RKG_D3DFMT_YUY2（alloc.c 里 C_ASSERT 核），与 8 位 RGB 同一档，只在线性布局时可扫描。
#define RKG_DISP_SEG_FMT_NV12      0x3231564Eu
#define RKG_DISP_SEG_FMT_YUY2      0x32595559u

typedef struct _RKG_DISP_SEG_IN {
  uint32_t Primary;       // 主表面：F_SCANOUT 或标准分配 SHAREDPRIMARYSURFACE
  uint32_t Displayable;   // 可显示表面候选：RKG_ALLOC_PRIV_F_DISPLAYABLE
  uint32_t DisplayableNoCpu;  // 可显示候选同时带 F_NO_CPU_VISIBLE（UMD 修正档的私有标志组合 0x21）
  uint32_t GpuDisplay;    // 显示开关
  uint32_t Format;        // 共享表面的换算格式（D3DDDIFORMAT 数值，surfdesc.h 的 RkgSurfDxgiToD3dddi 结果）；
                          // 0 = 没有表面描述或不认识。可显示候选按它分档：不能扫描的降回普通共享
  uint32_t Layout;        // 共享表面的布局：0 = 线性、1 = AFBC（RKG_SURF_DESC.Layout）。格式 31 只在 AFBC 时当可扫描
  uint32_t Test;          // 扫描测试分配：RKG_ALLOC_PRIV_F_SCANOUT_TEST（按物理地址访问、显式驻留通知）
  uint32_t ScanoutFlag;   // 私有标志带 F_SCANOUT（用户态驱动建的主表面；3.0 起的 CpuVisible 规则只看它）
  uint32_t Resource;      // DXGKARG_CREATEALLOCATION.Flags.Resource（资源分配不报 PermanentSysMem）
  uint32_t DdiLevel;      // 编译级别 RKG_DDI_LEVEL（ddilevel.h 的 27/29/30/31/32）；不认识的级别不改 CpuVisible
  uint32_t VopMmuReady;   // vop_mmu 就绪（vopmmu.c 的 RkgVopMmuReady）
} RKG_DISP_SEG_IN;

typedef struct _RKG_DISP_SEG_PLAN {
  uint32_t PreferredSeg;  // 首选段号（光圈段 1）
  uint32_t ReadSet;       // SupportedReadSegmentSet
  uint32_t WriteSet;      // SupportedWriteSegmentSet
  uint32_t CpuVisible;    // 报给系统的 FlagsWddm2.CpuVisible：恒为 1（光圈段是系统内存，分配天然对 CPU 可见）
  uint32_t Demoted;       // 可显示候选的换算格式不能扫描时为 1，其余为 0
  uint32_t PermanentSysMem;     // FlagsWddm2.PermanentSysMem
  uint32_t AccessedPhysically;  // FlagsWddm2.AccessedPhysically：主表面、格式可扫描的可显示候选与扫描测试分配为 1
  uint32_t ExplicitResidency;   // FlagsWddm2.ExplicitResidencyNotification（只有扫描测试分配为 1）
  uint32_t Priority;            // DXGK_ALLOCATIONINFO.AllocationPriority（RkgpuAllocPriority）
  uint32_t OnlySeg2;            // 保留位：退役连续块之后恒为 0
  uint32_t CpuVisDropped;       // 1 = 按段规则算出的 CpuVisible 为 1，WDDM 3.0 及以上的规则将其置为 0（调用点写一次原因行）
} RKG_DISP_SEG_PLAN;

typedef struct _RKG_DISP_DFLIP_CAPS {
  uint32_t SupportDirectFlip;  // DXGK_DRIVERCAPS.SupportDirectFlip
  uint32_t FlipIndependent;    // DXGK_FLIPCAPS.FlipIndependent
} RKG_DISP_DFLIP_CAPS;

// ---- 光圈段的描述（主机单测 H22） ------------------------------------------------------------------------------
// vop_mmu 就绪后，光圈段（段号 1）承载全部可上屏的分配，段地址就是光圈 IOVA 基址 B：VOP2 按系统给的段内地址
// 扫描，驱动在 MAP/UNMAP 里把页写进 vop_mmu 的页表，不再需要一块连续物理内存。就绪时只报这一个段，长度 1 GiB
// （装得下 32 块 4K），标志带 DirectFlip，系统才把直接翻转的分配钉在它里面。
// 未就绪时逐字段与改动前相同：基址 0、256 MiB、不带 DirectFlip，第 2 段照用。
// 两个长度在这里各写一份（本头不引 vopmmu.h），与 vopmmu.h 的 RKG_VOPMMU_APERTURE_SIZE 同值的核对在
// dispout_calc.c 与主机单测里做。标志字不含 LocalBudgetGroup：调用点按接口版本另加（qai.c）。
#define RKG_DISP_APERTURE_SEG_SIZE        (256ull << 20)   // 未就绪：簿记上限 256 MiB
#define RKG_DISP_APERTURE_SEG_SIZE_READY  0x40000000ull    // 就绪：1 GiB，等于 RKG_VOPMMU_APERTURE_SIZE
#define RKG_DISP_SEGDESC_F_APERTURE       0x00000001u      // DXGK_SEGMENTFLAGS.Aperture（bit 0）
#define RKG_DISP_SEGDESC_F_CPUVISIBLE     0x00000004u      // CpuVisible（bit 2）
#define RKG_DISP_SEGDESC_F_POPULATED      0x00000040u      // PopulatedFromSystemMemory（bit 6）
// DirectFlip 位在 dispout_regs.h（RKG_DISP_SEGDESC_F_DIRECTFLIP，bit 10），第 2 段的段标志字也用它。

typedef struct _RKG_DISP_SEGDESC_PLAN {
  uint64_t BaseAddress;   // 段基址：就绪时是光圈 IOVA 基址 B，未就绪时 0
  uint64_t Size;          // 段长，也是 CommitLimit 与 DRIVERCAPS.ApertureSegmentCommitLimit
  uint64_t CommitLimit;   // 内存段的提交上限等于段长
  uint32_t Flags;         // 段标志字（含调用点给的保留位，不含 LocalBudgetGroup）
  uint32_t Segments;      // 报给系统的段数：就绪 1，未就绪 1 + 第 2 段
} RKG_DISP_SEGDESC_PLAN;

// ---- 翻页按分配核对（主机单测 H23） --------------------------------------------------------------------------
// 翻页 DDI 的 hAllocation 是本驱动 CreateAllocation 回的句柄（RKG_ALLOC*），翻页路径在 DIRQL 只读它的快照。
// RkgAllocQueryFlip 不拿锁、不分配；句柄为空、不是本驱动记录、已销毁或记录没填时返回失败，调用点按原路径写硬件
// （读不到记录不能冻结桌面）。纯函数只做比较，不认识 RKG_DISP 与分配记录。
// 结构字段用固定宽度；RKG_ALLOC 的内部布局是 alloc.c 私有的，快照只取核对与日志要用的项。test/hosttest_core.c 另有
// 数字副本，H23 钉住它与本头的一致。结构长 72 字节：ChromaOffset 落在 64。
typedef struct _RKG_DISP_FLIP_ALLOC {
  uint64_t Size;           // 分配字节数（RKG_ALLOC.Size）
  uint64_t OwnerPid;       // 归属进程的 PID（Owner 为空或已退出时 0）
  uint32_t Magic;          // RKG_ALLOC_MAGIC
  uint32_t PrivFlags;      // RKG_ALLOC_PRIV_F_*（RKG_ALLOC.PrivFlags）
  uint32_t StdType;        // 标准分配类型（0 = 普通 UMD 分配）
  uint32_t Surf;           // UMD 共享表面的 DXGI 格式原值（0 = 不是共享表面）
  uint32_t Width;          // 表面宽（像素）
  uint32_t Height;         // 表面高
  uint32_t Format;         // D3DDDIFORMAT 数值
  uint32_t Pitch;          // 行距（字节）
  uint32_t PreferredSeg;   // 报给 VidMm 的首选段号
  uint32_t SegSet;         // 读/写段集合位图
  uint32_t ResSeg;         // 最近一次驻留的段号（0 = 还没驻留过）
  uint32_t Layout;         // 共享表面的布局：0 = 线性、1 = AFBC（RKG_ALLOC.Layout）；原 Reserved 改名，长度不变
  uint64_t ChromaOffset;   // 两平面格式（NV12、P010）的色度平面在分配内的起点（字节，RKG_ALLOC.ChromaOffset）；
                           // 单平面格式与 YUY2 为 0
  uint32_t Stereo;         // 1 = 立体两层表面（RKG_SURF_PRIV 的立体位且分配核对合格）
  uint64_t RightOffset;    // 立体分配右视图在分配内的起点（字节，4 KiB 对齐）；非立体为 0
} RKG_DISP_FLIP_ALLOC, *PRKG_DISP_FLIP_ALLOC;

// 提交模式里核对要用的五项：宽、高、行距、格式与路径旋转（D3DDDI_ROTATION，IDENTITY = 1）。
typedef struct _RKG_DISP_DFLIP_MODE {
  uint32_t Width;
  uint32_t Height;
  uint32_t Pitch;
  uint32_t Format;
  uint32_t Rotation;
} RKG_DISP_DFLIP_MODE, *PRKG_DISP_DFLIP_MODE;

// ---- 桌面窗口的写法 -------------------------------------------------------------------------------------------------
// 一块缓冲写进本口桌面窗口时的写法（翻页的选写法 RkgDispCalcDeskFlipPlan、慢路径 RkgDispSwitchDesk 的 How）。
// 整张表的两种按缓冲的布局分。
#define RKG_DISP_DESK_SW_ADDR        0u   // 只写地址（MST，AFBC 另有 HDR_PTR；窗口其余寄存器不动）
#define RKG_DISP_DESK_SW_AFBC        1u   // 整张 AFBC 表与本帧地址同一笔 CFG_DONE
#define RKG_DISP_DESK_SW_LINEAR      2u   // 整张线性表与本帧地址同一笔 CFG_DONE
#define RKG_DISP_DESK_SW_COUNT       3u

// 绑定桌面与第一个口换窗打开图层时，按本口当前布局选表。
// 当前布局是 AFBC 时，缓冲宽高等于新几何才按 AFBC 表打开；不等时先不开图层、等下一帧并写原因。
// 当前布局是线性（含未记录 0）时按线性表打开。端口只做范围核对，0、1 之外回 HOLD。
#define RKG_DISP_DESK_OPEN_LINEAR    0u   // 按线性表打开（Esmart 11 笔、Cluster 13 笔）
#define RKG_DISP_DESK_OPEN_AFBC      1u   // 按 AFBC 表打开（Cluster 20 笔）
#define RKG_DISP_DESK_OPEN_HOLD      2u   // 先不开图层，等下一帧（写原因）
#define RKG_DISP_DESK_OPEN_COUNT     3u

#define RKG_DISP_FLIP_CLASS_NONE     0xFFu  // 该源还没有上一个分类（转变表用）
// 翻页诊断按层分开记：层 0 是桌面层，层 1、层 2 是多平面叠加的两层叠加层（与 RKG_DISP_MPO_FLIP_OVERLAYS + 1 相同，
// dispout_flip.c 用静态断言钉住）。分类数与 RKG_DISP_FLIP_CLASS_COUNT 相同（dispout.h 用静态断言钉住）。
#define RKG_DISP_FLIP_TRACE_LAYERS   3u
#define RKG_DISP_FLIP_COUNT_CLASSES  3u
// 停设备的 "disp flip counts" 行的格数：每层三格（dwm 主表面、可显示分配、其它）。
#define RKG_DISP_FLIP_COUNT_CELLS    (RKG_DISP_FLIP_TRACE_LAYERS * RKG_DISP_FLIP_COUNT_CLASSES)

#define RKG_DISP_FLIP_TF_CLASS_REJECT  0xFEu  // 拒绝路径的分类占位（日志里打 "rejected"）

// ---- dispout_calc.c：Gamma 斜坡换算（单测 D53） -----------------------------------------------------------
// 本节集中在文件后部；前面的行号被模块文档引用。
// 系统送来的斜坡按 D3DDDI_GAMMARAMP_TYPE 分类型 [SDK: shared/d3dukmdt.h D3DDDI_GAMMARAMP_TYPE]。本批只认两种表：
// 类型 2 是 RGB256x3x16（三个 256 项 USHORT 通道），类型 3 是 DXGI_1（Scale、Offset 两个 RGB 加 1025 点曲线）
// [SDK: shared/d3dukmdt.h D3DDDI_GAMMA_RAMP_RGB256x3x16、D3DDDI_GAMMA_RAMP_DXGI_1][SDK: shared/d3dkmdt.h D3DKMDT_GAMMA_RAMP]。换算结果固定 1024 项，每项就是查找表的
// 一项（RkgDispCalcGammaPack 的位布局），直接交给 RkgDispColorInstall。
// 类型 0、1 是缺省斜坡，驱动关表即可，不算表；类型 4、5 是矩阵，本批不支持。检查顺序：类型 → 数据指针 → DataSize。
// 本头不包含 SDK 头，Data 按 shared/d3dukmdt.h 的字节布局解释；float 只读 IEEE 754 位型，内核里不做浮点运算。
#define RKG_DISP_RAMP_OK               0u   // 换算完成，1024 项已写出
#define RKG_DISP_RAMP_DEFAULT          1u   // 类型 0、1：缺省斜坡，不算表
#define RKG_DISP_RAMP_UNSUPPORTED      2u   // 类型 4、5：矩阵，本批不支持
#define RKG_DISP_RAMP_BAD_TYPE         3u   // 其它类型值
#define RKG_DISP_RAMP_BAD_SIZE         4u   // DataSize 与该类型不符
#define RKG_DISP_RAMP_BAD_DATA         5u   // 数据指针为空
#define RKG_DISP_RAMP_BAD_ARG          6u   // 输出缓冲为空

#define RKG_DISP_RAMP_TYPE_UNINITIALIZED 0u
#define RKG_DISP_RAMP_TYPE_DEFAULT       1u
#define RKG_DISP_RAMP_TYPE_RGB256x3x16   2u
#define RKG_DISP_RAMP_TYPE_DXGI_1        3u
#define RKG_DISP_RAMP_TYPE_MATRIX_3X4    4u
#define RKG_DISP_RAMP_TYPE_MATRIX_V2     5u

#define RKG_DISP_RAMP_SIZE_RGB256x3x16 1536u    // 3 × 256 × USHORT
#define RKG_DISP_RAMP_SIZE_DXGI_1      12324u   // (2 + 1025) × 3 × float
#define RKG_DISP_RAMP_ENTRIES          1024u    // 查找表项数
#define RKG_DISP_RAMP_FULL             1023u    // 10 位满量程

// ---- dispout_calc.c：AVI 的量化范围（单测 D55） ----------------------------------------------------------
// AVI 数据字节 3 的 [3:2] 是量化范围 Q：0 = 缺省（sink 自己选）、1 = 有限（16～235）、2 = 全范围（0～255）。
// 选法：开关 RgbRange 为 1 时强制有限、2 时强制全范围；自动时看 EDID 视频能力块的 QS（RGB 量化范围可选）：
// QS = 1 写全范围 2；QS = 0 且是 CE 格式（VIC ≥ 2）写有限 1；其余（没有 VCDB、VIC 0/1）写 0。
// 写有限 1 且 VIC ≥ 2 时要同时把查找表压到 64～940，所以计划里带 Compress。
#define RKG_DISP_AVI_RANGE_DEFAULT  0u   // Q = 0：缺省，sink 自行解释
#define RKG_DISP_AVI_RANGE_LIMITED  1u   // Q = 1：有限范围
#define RKG_DISP_AVI_RANGE_FULL     2u   // Q = 2：全范围

typedef struct _RKG_DISP_AVI_RANGE_PLAN {
  uint32_t Q;         // RKG_DISP_AVI_RANGE_*
  uint32_t Source;    // RKG_DISP_AVI_SRC_*
  uint32_t Compress;  // 1 = 这个 Q 要把查找表压到 10 位的 64～940
} RKG_DISP_AVI_RANGE_PLAN, *PRKG_DISP_AVI_RANGE_PLAN;

// ---- 休眠恢复后重新接管显示（新文件 dispout_resume.c；单测 D50） ----------------------------------------------
// 适配器回到 D0 时，GPU 部分之后调 RkgDispAdapterPowerUp，与 GPU 是否成功无关。它不拿 CtlLock，按显示器电源的
// 并发规则持 Disp->Lock：第一个口复用换模式六步（失败按快照写回），时序未变且 VP2 不在待机时只写扫描地址；第二个口
// 按已应用的模式重新点亮；随后按当前形状重写光标、重设垂直同步中断（RkgDispIrqRearm，放锁之后）与热插拔检测。
// 分类是纯函数（dispout_calc.c 的 RkgDispCalcResumeClass）。
#define RKG_DISP_RESUME_NONE      0u   // 未变
#define RKG_DISP_RESUME_PORT0     1u   // 固件改写了第一个口
#define RKG_DISP_RESUME_PORT1     2u   // 第二个口丢失

// ---- 模拟固件接管的测试入口（Escape 0x814；DSP-BOOT-RESM） ---------------------------------------------------------
// 只做一遍：把第一个口写回接管时记下的固件帧缓冲（FwScanPa）与固件时序（Timing 的四个寄存器），让第二个口待机，
// 停 RKG_DISP_RESUME_SIM_HOLD_MS（固定 1 s，不做参数），再调 RkgDispAdapterPowerUp 接管回来。画面是桌面 → 开机画面
// 约 1 s → 桌面，只切换一次（防闪烁规则）。时序与帧缓冲不另编，只取 RkgDispStart 记下的那份。
// 只在 Dev->PowerCycleTest 为 1 时受理；其余（含缺省 0）拒绝并把对象、字段与取值写进日志。PASSIVE，不拿 CtlLock。
// Out 的字段见 rk3588gpu_wddm.h 的 rkgpu_esc_disp_resume_out（RK3588GPU_DISP_RESUME_OUT 是它的别名）。
#define RKG_DISP_RESUME_SIM_HOLD_MS   1000u

// 现场读之前的前提：口关着（没点亮）或 hdmi1 三路时钟没全开时整段不做，错误计数四项按"没有读"报，同一原因只写
// 第一次日志。0 = 可以往下走，再由上面的门禁判定决定读不读。名表给日志用，不认识的值返回 "unknown"。
#define RKG_DISP_SCDC_ERR_SKIP_NONE      0u
#define RKG_DISP_SCDC_ERR_SKIP_PORT_OFF  1u
#define RKG_DISP_SCDC_ERR_SKIP_CLOCK_OFF 2u
#define RKG_DISP_SCDC_ERR_SKIP_COUNT     3u

// ---- 停机交回保留哪个口（纯函数在 dispout_calc.c 末尾；单测 D59） --------------------------------------------
// 系统在 PnP stop 时把某个目标交回，驱动留一个口继续出画面，并把那个口扫的缓冲报进 DXGK_DISPLAY_INFORMATION。
// 开发板系统传目标 1（两个口都接着、复制拓扑），改动前只认目标 0、返回 STATUS_NOT_SUPPORTED，系统改调 StopDevice，
// 升级期间黑屏。选择是纯函数 RkgDispCalcPostKeep：
// 入参是入参目标号、两个口的连接与活动状态、目标 2 点亮没有、两个口当前模式的宽高与固件帧缓冲的宽高；出参是要保留的
// 口、回报的目标号、第二个口要不要改扫固件帧缓冲、停设备时要不要关它，以及写进日志的规则名。
// 目标 2（DP）不保留：固件帧缓冲在 VP2 上，而 VP0 与 DP 链路按目标 2 自己的模式在跑。
#define RKG_DISP_POST_KEEP_NOT_SUPPORTED 0u   // 入参目标没接显示器、不是本驱动的目标号，或两个口都在活动拓扑里：不动硬件
#define RKG_DISP_POST_KEEP_PORT0         1u   // 保留第一个口：写回固件帧缓冲与固件时序，回报目标 0
#define RKG_DISP_POST_KEEP_PORT1         2u   // 保留第二个口：它的视频端口改扫固件帧缓冲，回报目标 1
#define RKG_DISP_POST_KEEP_FAIL          3u   // 两个口都不能用：返回 STATUS_UNSUCCESSFUL
#define RKG_DISP_POST_KEEP_BAD_ARG       4u   // 出参为空
#define RKG_DISP_POST_ID_UNINITIALIZED   0xFFFFFFFFu   // = D3DDDI_ID_UNINITIALIZED

// 一个口的选择输入：连接态、活动拓扑、当前模式的宽高。宽高为 0 表示没有生效模式。
typedef struct _RKG_DISP_POST_PORT {
  uint32_t Connected;   // 1 = 这口接着显示器（目标 0 取"接管了没有"，不取 Tgt[0].Connected）
  uint32_t Active;
  uint32_t Width;
  uint32_t Height;
} RKG_DISP_POST_PORT, *PRKG_DISP_POST_PORT;

// 选择结果。Port1ToFw 与 Port1Off 互斥：保留第二个口时不关它，保留第一个口时第二个口由停设备那一步关掉。
// 目标 2（DP）一律不保留：系统要求保留它时按"不能保留"处理、改选第一个口。
typedef struct _RKG_DISP_POST_KEEP {
  uint32_t    Action;     // RKG_DISP_POST_KEEP_*
  uint32_t    Target;     // 回报给系统的目标号（Action 为 PORT0 / PORT1 时有效）
  uint32_t    Port1ToFw;  // 1 = 把第二个口的视频端口指向固件帧缓冲
  uint32_t    Port1Off;   // 1 = 停设备时关第二个口
  const char *Rule;       // 规则名（英文），调用方原样写进日志
} RKG_DISP_POST_KEEP, *PRKG_DISP_POST_KEEP;

// ---- 停机交回前的清理（纯函数在 dispout_calc.c 末尾；单测 D60） --------------------------------------------
// 交返回成功之后系统直接拿固件帧缓冲出画面，所以交回之前要清掉本驱动的旧画面：把这块缓冲清成黑、关掉硬件光标
// 与叠加层、把保留口的可见性置为打开 [网页: learn/dxgkddi_stop_device_and_release_post_display_ownership]。
// 清黑的范围与"保留口的图层窗口"由纯函数 RkgDispCalcPostClean 按回报的行距与高度算出来：行距乘高度是整块字节数，
// 每行写宽 × 4 字节；行距更大时多出来的部分一并映射，不清。几何不合格时它回非 0，调用方一笔内存都不写、直接返回失败。
// 保留口的可见性写的是该口当前桌面窗口（DeskWin[口]）的 WIN_EN：Esmart 在 REGION0_CTRL，Cluster 在 WIN_CTRL0。
#define RKG_DISP_POST_CLEAN_OK        0u   // 可以清
#define RKG_DISP_POST_CLEAN_BAD_ARG   1u   // 出参为空，或保留口不是 0 与 1
#define RKG_DISP_POST_CLEAN_BAD_GEOM  2u   // 宽或高为 0
#define RKG_DISP_POST_CLEAN_BAD_PITCH 3u   // 行距小于宽 × 4
#define RKG_DISP_POST_CLEAN_TOO_BIG   4u   // 整块超过 RKG_DISP_POST_CLEAN_MAX
#define RKG_DISP_POST_CLEAN_MAX       0x10000000u   // 256 MiB

typedef struct _RKG_DISP_POST_CLEAN {
  uint32_t RowBytes;   // 每行写的字节数 = 宽 × 4
  uint32_t Pitch;      // 行距：写第 n 行从 n × Pitch 起
  uint32_t Rows;       // 行数 = 高
  uint64_t Bytes;      // 整块 = Pitch × Rows
  uint32_t Window;     // 保留口的桌面窗口
  uint32_t EnOff;      // 它的使能位所在寄存器的 VOP2 窗内偏移（WIN_EN 是 bit0）
} RKG_DISP_POST_CLEAN, *PRKG_DISP_POST_CLEAN;

// ---- 第二个口待机回执的处置（纯函数在 dispout_calc.c 末尾；单测 D61） ------------------------------------------
// 停止设备时第二个口按显示器电源的关输出步骤关掉，等 VP1 的 INT_RAW bit6（DSP_HOLD_VALID，"待机在当前帧结束时
// 生效"）。回执只对"这一次关才进待机"有意义：关之前 DSP_CTRL 的 standby 位已经是 1 时（复制模式下 VP1 从复制入口
// 起就在待机）没有帧结束可等，回执不会来，也不能算泄漏。判定是纯函数 RkgDispCalcPort1HoldAction，入参是三个事实：
// 关之前是否已在待机、关之后读到的回执、再关一次之后读到的回执。
#define RKG_DISP_CALC_P1HOLD_NONE     0u   // 关之前不在待机，关之后读到回执：不动硬件、不计数
#define RKG_DISP_CALC_P1HOLD_RETRIED  1u   // 关之前不在待机、第一次没回执，再关一次读到：块与池仍然释放
#define RKG_DISP_CALC_P1HOLD_LEAK     2u   // 关之前不在待机、两次都没回执：保留可扫描内存段，置 Dev->Leaked
#define RKG_DISP_CALC_P1HOLD_ALREADY  3u   // 关之前已在待机：无需回执，块与池仍然释放

// ---- 时序提交路径的校验与提交计划输入（原型追加在文件末尾） --------------------------------------------------------
// 系统经 DxgkDdiSetTimingsFromVidPn 送来每条路径的输入（DXGK_SET_TIMING_PATH_INFO 的输入字段），本组类型与
// RkgDispCalcSetTimingPaths 把它换成提交计划的输入并校验；调用方是 dispout_vidpn.c 的
// RkgDispSetTimingsFromVidPn（入口、输出回填与目标记录）。
//
// 线路编码的取值与 GRF 的编码字段相同（RGB 0、YUV422 1、YUV444 2、YUV420 3），
// 后续写视频端口时使用同一个数。
#define RKG_DISP_WIRE_RGB     0u
#define RKG_DISP_WIRE_YUV422  1u
#define RKG_DISP_WIRE_YUV444  2u
#define RKG_DISP_WIRE_YUV420  3u

// 输出色彩空间仅接受早期系统传入的两种（D3DDDI_OUTPUT_WIRE_COLOR_SPACE_* 的原值）。
#define RKG_DISP_SET_TIMING_CS_G22_P709     0u
#define RKG_DISP_SET_TIMING_CS_G2084_P2020 12u

// 一条路径的输出里 Kept 的位：这一项没有解读系统的值，沿用了该目标当前的值。
#define RKG_DISP_SET_TIMING_KEPT_WIRE  0x1u   // 线路编码与位深
#define RKG_DISP_SET_TIMING_KEPT_COLOR 0x2u   // 输出色彩空间

// 一条路径的输入。字段取 DXGK_SET_TIMING_PATH_INFO：
//   Target     VidPnTargetId
//   Update     Input.VidPnPathUpdates（0 未变、1 新增、2 修改、3 移除）
//   Active     Input.Active
//   WireFormat SelectedWireFormat.Value（Preference 由系统置 0、驱动忽略，五个 6 位编码字段里恰好置一位）
//   ColorSpace OutputWireColorSpace
//   Copy       1 = 本目标的源同时接两个以上目标（复制模式）；由入口按功能 VidPn 的拓扑算
//   FirstPortModeset 显示上下文的同名开关原值（0 = 第一个口归固件，目标 0 不能用 HDR 输出）
//   CurColorSpace    本目标当前生效的输出色彩空间（没有生效的记录时为 0）；系统没有填色彩空间的路径沿用它
typedef struct _RKG_DISP_SET_TIMING_IN {
  uint32_t Target;
  uint32_t Update;
  uint32_t Active;
  uint32_t WireFormat;
  uint32_t ColorSpace;
  uint32_t Copy;
  uint32_t FirstPortModeset;
  uint32_t CurColorSpace;
} RKG_DISP_SET_TIMING_IN, *PRKG_DISP_SET_TIMING_IN;

// 一条路径的输出 = 提交计划的输入：目标、活动、更新类型、线路编码与位深、输出色彩空间。
typedef struct _RKG_DISP_SET_TIMING_OUT {
  uint32_t Target;
  uint32_t Update;
  uint32_t Active;
  uint32_t Encoding;      // RKG_DISP_WIRE_*
  uint32_t Bits;          // 8 / 10 / 12
  uint32_t ColorSpace;
  uint32_t Kept;          // RKG_DISP_SET_TIMING_KEPT_*
} RKG_DISP_SET_TIMING_OUT, *PRKG_DISP_SET_TIMING_OUT;

// 拒绝明细：第 Path 条路径的 Field 字段写了 Value。整次调用的路径数、指针与容量问题用 Path = NO_PATH；
// 路径序号仅用于单条路径的拒绝。函数每次调用仅返回一条拒绝理由；调用方按它写日志（对象、字段与取值），
// 以“结果码 + 字段”为键，用位图记录已写过的键并计数，同一原因仅在第一次写出。
#define RKG_DISP_SET_TIMING_NO_PATH 0xFFFFFFFFu
typedef struct _RKG_DISP_SET_TIMING_REJECT {
  uint32_t Path;
  uint32_t Field;         // RKG_DISP_SET_TIMING_FIELD_*
  uint32_t Value;
} RKG_DISP_SET_TIMING_REJECT, *PRKG_DISP_SET_TIMING_REJECT;

// 结果码（返回值）。
#define RKG_DISP_SET_TIMING_OK         0u   // 全部合格
#define RKG_DISP_SET_TIMING_BAD_ARG    1u   // 输入指针为空、输出指针为空、输出容量不够（字段码区分）
#define RKG_DISP_SET_TIMING_PATH_COUNT 2u   // 路径数超过已报告的目标数（至多 RKG_DISP_TGT_COUNT）
#define RKG_DISP_SET_TIMING_TARGET     3u   // 目标号不小于 RKG_DISP_TGT_COUNT，或不是已报告的目标
#define RKG_DISP_SET_TIMING_DUP_TARGET 4u   // 同一目标两条路径
#define RKG_DISP_SET_TIMING_UPDATE     5u   // 更新类型不是 0～3
#define RKG_DISP_SET_TIMING_ACTIVE     6u   // 活动位不是 0/1
#define RKG_DISP_SET_TIMING_WIRE       7u   // 线路格式：置位不是恰好一位、编码或位深不接受
#define RKG_DISP_SET_TIMING_COLOR      8u   // 输出色彩空间未定义（参数错）
#define RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED 9u   // 输出色彩空间已定义但本驱动不支持

// 字段名（拒绝明细用）。BAD_ARG 用 FIELD_INPUT、FIELD_OUTPUT、FIELD_CAPACITY 区分三种原因。
#define RKG_DISP_SET_TIMING_FIELD_NONE     0u
#define RKG_DISP_SET_TIMING_FIELD_COUNT    1u
#define RKG_DISP_SET_TIMING_FIELD_TARGET   2u
#define RKG_DISP_SET_TIMING_FIELD_UPDATE   3u
#define RKG_DISP_SET_TIMING_FIELD_ACTIVE   4u
#define RKG_DISP_SET_TIMING_FIELD_WIRE     5u
#define RKG_DISP_SET_TIMING_FIELD_COLOR    6u
#define RKG_DISP_SET_TIMING_FIELD_INPUT    7u
#define RKG_DISP_SET_TIMING_FIELD_OUTPUT   8u
#define RKG_DISP_SET_TIMING_FIELD_CAPACITY 9u

// 一条路径返回给系统的 ConnectionStatus（规则：正常成功报 0xE；报 0xD 时系统会把这条路径置为不活动后再调用一次；
// 路径被移除（Update = 3）时只能报 0xE）。Unsupported = 1 表示这条路径的色彩空间已定义但驱动不支持，CommitOk = 0
// 表示提交失败；两者都报 0xD。返回值与 DXGK_CONNECTION_STATUS 的同名值相同（0xE = 14、0xD = 13）。
#define RKG_DISP_SET_TIMING_LINK_OK     0xEu
#define RKG_DISP_SET_TIMING_LINK_FAILED 0xDu

// ---- 目标模式的线路格式位（追加在文件末尾） --------------------------------------------------------------
// D3DKMDT_WIRE_FORMAT_AND_PREFERENCE 的五个 6 位字段在两个位置使用：目标模式集里表示"这台显示器支持哪些编码与位深"，
// SetTimingsFromVidPn 的 SelectedWireFormat 里表示"系统选了哪一位"。字段偏移（Preference 占 [1:0]）：
#define RKG_DISP_WIRE_SHIFT_RGB        2u     // Rgb [7:2]
#define RKG_DISP_WIRE_SHIFT_Y444       8u     // YCbCr444 [13:8]
#define RKG_DISP_WIRE_SHIFT_Y422       14u    // YCbCr422 [19:14]
#define RKG_DISP_WIRE_SHIFT_Y420       20u    // YCbCr420 [25:20]
#define RKG_DISP_WIRE_SHIFT_INTENSITY  26u    // Intensity [31:26]
#define RKG_DISP_WIRE_GROUP_MASK       0x3Fu  // 每个编码一组的宽度
// 位深标志（D3DKMDT_BITS_PER_COMPONENT_* 的原值）。
#define RKG_DISP_WIRE_BITS_08          0x02u
#define RKG_DISP_WIRE_BITS_10          0x04u
#define RKG_DISP_WIRE_BITS_12          0x08u
// 开关 WireFormat 的取值。0 自动；1 只报 YCbCr 4:4:4；2 只报 YCbCr 4:2:2；3 只报 YCbCr 4:2:0（测试用）。
#define RKG_DISP_WIRE_SWITCH_AUTO      0u
#define RKG_DISP_WIRE_SWITCH_PREF444   1u
#define RKG_DISP_WIRE_SWITCH_PREF422   2u
#define RKG_DISP_WIRE_SWITCH_PREF420   3u

// 开关 FlipRejectOnce 的注入判定（纯函数，任意 IRQL）：输入开关值、路径（RKG_DISP_FLIP_PATH_*）、本口写点之前
// 的 Shadow、Issued 与已命中与否（上下文那个 32 位字的 bit0），返回 RKG_DISP_FLIP_INJECT_*。值 2 只在每帧路径、且
// Shadow 或 Issued 非 0 时命中；值 3 只在慢路径命中；值 1 与其它非 0 值只在入口命中；已命中过时都不命中。
// 路径：每帧路径、慢路径与入口；结论：不注入、入口按段号拒绝（开关值 1）、每帧路径的写点拒绝（开关值 2）、
// 慢路径超时（开关值 3）。翻页只经 dispout_flip.c 的测试钩子 RkgDispFlipInjectHit 调它。
#define RKG_DISP_FLIP_PATH_PERFRAME    0u
#define RKG_DISP_FLIP_PATH_SLOW        1u
#define RKG_DISP_FLIP_PATH_ENTRY       2u
#define RKG_DISP_FLIP_INJECT_NONE      0u
#define RKG_DISP_FLIP_INJECT_ENTRY     1u
#define RKG_DISP_FLIP_INJECT_PERFRAME  2u
#define RKG_DISP_FLIP_INJECT_SLOW      3u

// ---- 模式行为请求（DxgkDdiControlModeBehavior）的应答判定（追加在文件末尾） -----------------------------------------
// 请求/结果标志 DXGK_MODE_BEHAVIOR_FLAGS：位 0 PrioritizeHDR、位 1 ColorimetricControl、[31:2] 保留 [SDK:
// d3dkmddi.h]，接口版本属于 WDDM 2.1 的块，两级构建（RkgDdiLevel 30 = 0xF003、32 = 0x11007）都有这个槽位。
// 系统在适配器启动（DXGADAPTER::Initialize）与翻页历史回调各调一次；缺省桩返回 0xC00000BB，两处都容忍
// （docs/external/dxgkrnl/other.md）。判定是 dispout_calc.c 的 RkgDispCalcModeBehaviorAnswer，原因码如下。
#define RKG_DISP_BEHAVIOR_WHY_HDR_ON        0u   // 显示上下文在且 HdrCaps 恰为 1：满足
#define RKG_DISP_BEHAVIOR_WHY_HDR_CAPS      1u   // HdrCaps 不为 1：HDR 路径关着
#define RKG_DISP_BEHAVIOR_WHY_HDR_DISPLAY   2u   // 显示上下文不在
#define RKG_DISP_BEHAVIOR_WHY_COLOR_NO_DDI  3u   // SetTargetAdjustedColorimetry 没挂：恒不满足

// ---- 休眠恢复时第一个口扫描地址的读回状态（追加在文件末尾；实现与单测见 D127、D50）--------------------------------------
// 恢复的判定（RkgDispCalcResumeClass）要判"这一口是不是已经在扫目标（驱动当前的主表面）"。判据只取扫描寄存器的读回值
// 与目标地址，不看软件记录的主表面地址：软件记录只说明目标是谁，硬件可能已被固件改回自己的帧缓冲。不是目标（固件帧
// 缓冲、0 或别的地址）就重新接管。分类是纯函数 RkgDispCalcResumeScanState（dispout_calc.c 末尾）。
#define RKG_DISP_RESUME_SCAN_TARGET   0u   // 读回等于目标：已在扫目标，不必写
#define RKG_DISP_RESUME_SCAN_FWFB     1u   // 读回是接管时记下的固件帧缓冲
#define RKG_DISP_RESUME_SCAN_ZERO     2u   // 读回是 0
#define RKG_DISP_RESUME_SCAN_OTHER    3u   // 其它地址（既不是目标，也不是固件帧缓冲）

// 路径旋转核对（RkgDispCalcRotationCheck）的返回值。
#define RKG_DISP_ROT_OK        0u
#define RKG_DISP_ROT_REJ_ANGLE 1u    // 路径旋转不在支持的角度里
#define RKG_DISP_ROT_REJ_SIZE  2u    // 源宽高与目标有效区不符

// 图层绑定计划的入参指针为空时的拒绝码，接在 dispout_regs.h 那组 RKG_DISP_LAYER_* 拒绝码之后。
#define RKG_DISP_LAYER_REJ_PARAM  5u   // 输入指针为空：参数不合格，不是端口或槽的问题

// ---- 目标 2（DP）的模式表：丢弃一条模式的原因 ----------------------------------------------------------------
// RkgDispCalcDpModeOk 的返回值；0 = 这条模式可用。前六条与 DP 控制器的时序判据同一组码（dispout_dp.h 的
// RKG_DP_TIMING_*）：建表时丢掉一条模式的理由，与写视频参数时拒掉同一组时序的理由是同一组条件，两处不各写一套。
// 后两条是本模块加的：这条模式一种编码也报不出来（链路带宽、显示器的编码集合与开关都不成立），视频端口给不出
// 这个像素时钟的 dclk 或 V0PLL 没有频点。
#define RKG_DISP_DPMODE_OK          RKG_DP_TIMING_OK
#define RKG_DISP_DPMODE_INTERLACED  RKG_DP_TIMING_INTERLACED
#define RKG_DISP_DPMODE_TOO_LARGE   RKG_DP_TIMING_TOO_LARGE
#define RKG_DISP_DPMODE_HFP_ODD     RKG_DP_TIMING_HFP_ODD
#define RKG_DISP_DPMODE_HSYNC       RKG_DP_TIMING_HSYNC
#define RKG_DISP_DPMODE_HBP         RKG_DP_TIMING_HBP
#define RKG_DISP_DPMODE_EMPTY       RKG_DP_TIMING_EMPTY
#define RKG_DISP_DPMODE_FORMAT      7u   // 没有可输出的编码（RkgDispCalcDpWireFormat 为 0）
#define RKG_DISP_DPMODE_CLOCK       8u   // 视频端口给不出 dclk，或 V0PLL 与整数分频没有这个 dclk 的频点
#define RKG_DISP_DPMODE_COUNT       9u

// ---- 目标 2（DP）的链路守护：何时调 RkgDpWatch ----------------------------------------------------------------
// 链路训练通过之后每 1 s 读一次 DPCD 的 SINK_COUNT、服务中断向量与链路状态；IRQ_HPD 一出现就立即读一次
// （docs/usbc-dp/output/controller/design.md 的"DPA-OUT-CTRL-WATCH"）。
#define RKG_DISP_DP_WATCH_PERIOD_MS  1000u

// 目标 2 最近一次失败的阶段号（RKG_DISP.DpStats.FailStage 与 0xE03 的 DP 块）。0 = 没有记录过失败，
// 阶段号从 1 起。前八个是接上处置与守护的步骤；RKG_DISP_DPFAIL_MODE_SET 加换模式的步号（RKG_DISP_DPSET_STEP_*）
// 是换模式与点亮的第几步。
#define RKG_DISP_DPFAIL_NONE         0u
#define RKG_DISP_DPFAIL_LANE_COUNT   1u   // 连接器的通道数不是 2 或 4
#define RKG_DISP_DPFAIL_POWER_ON     2u   // PD_VO0、时钟与控制器初始化
#define RKG_DISP_DPFAIL_DETECT       3u   // 读 DPCD 能力区与 SINK_COUNT
#define RKG_DISP_DPFAIL_EDID_READ    4u   // 经 I2C-over-AUX 读 EDID
#define RKG_DISP_DPFAIL_EDID_CHECK   5u   // EDID 的头与校验和
#define RKG_DISP_DPFAIL_EDID_PARSE   6u   // EDID 的解析
#define RKG_DISP_DPFAIL_MODE_LIST    7u   // 按链路带宽、时序与 V0PLL 过滤模式
#define RKG_DISP_DPFAIL_WATCH        8u   // 链路守护读状态
#define RKG_DISP_DPFAIL_MODE_SET     0x10u // 换模式与点亮：加第 1～6 步的步号

// V0PLL 的频点：rk3588_pll_rates 的一行（频率与四个参数）。V0PLL 只能取表里的频点，表外的频点要小数分频，
// 那是 BSP 内核的做法，本驱动不实现（依据见 dispout_calc.c 的频点表）。
typedef struct _RKG_DISP_V0PLL_RATE {
  uint32_t RateHz;   // V0PLL 的输出频率
  uint32_t P;        // 前分频
  uint32_t M;        // 倍频
  uint32_t S;        // 后分频（2^S）
  int32_t  K;        // 小数部分（1/65536）
} RKG_DISP_V0PLL_RATE;

// 选频结果：一个频点加 dclk_vop0_src 的整数分频。
typedef struct _RKG_DISP_V0PLL_PICK {
  RKG_DISP_V0PLL_RATE Rate;
  uint32_t            Div;      // dclk_vop0_src 的分频 1～128；CLKSEL_CON111 bit6:0 写 Div - 1
  uint32_t            DclkHz;   // 实际 dclk = Rate.RateHz / Div（整数除法，与硬件取整方式相同）
  uint32_t            ErrPpm;   // |DclkHz - 像素时钟| 相对像素时钟的百万分比（四舍五入；0 = 完全相等）
} RKG_DISP_V0PLL_PICK;

// 选频的范围：输出不超过 600 MHz（RK3588 的 DP 接口 dclk 上限），分频 1～128（CLKSEL_CON111 bit6:0 是 7 位），
// 像素时钟超过 600 000 kHz 的模式不可得（没有任何组合能给出比 600 MHz 更高的 dclk）。
#define RKG_DISP_V0PLL_DCLK_MAX_HZ    600000000u
#define RKG_DISP_V0PLL_DIV_MAX        128u
#define RKG_DISP_V0PLL_CLOCK_MAX_KHZ  600000u
// 相对误差上限的分子：误差不超过 1/200 即 0.5%。
#define RKG_DISP_V0PLL_ERR_DEN        200u

// ---- 叠加平面的源模式坐标到本路径目标坐标的换算 ---------------------------------------------------------------------
// ClipRect 与 DstRect 使用同一个源模式坐标空间；四个字段全 0 表示没有附加裁剪。窗口几何记录与层 0 共用：
// 记录有效且源宽高等于 ModeW×ModeH 时，目标坐标按计划矩形映射，否则按 1:1。换算后的倍率仍限 1/8～8；
// Cluster 更严的 1/4～4 由它自己的写表核对。
#define RKG_DISP_MPO_PATH_OK        0u
#define RKG_DISP_MPO_PATH_REJ_PARAM 1u
#define RKG_DISP_MPO_PATH_REJ_CLIP  2u
#define RKG_DISP_MPO_PATH_REJ_SCALE 3u

typedef struct _RKG_DISP_MPO_RECT {
  int32_t Left;
  int32_t Top;
  int32_t Right;
  int32_t Bottom;
} RKG_DISP_MPO_RECT, *PRKG_DISP_MPO_RECT;

typedef struct _RKG_DISP_MPO_PATH_IN {
  RKG_DISP_MPO_RECT        Src;       // 源分配内的矩形
  RKG_DISP_MPO_RECT        Dst;       // 源模式内的目标矩形
  RKG_DISP_MPO_RECT        Clip;      // 附加裁剪；全 0 表示不裁
  uint32_t                 FlipVertical; // 垂直翻转时，屏上上边对应源的下边
  uint32_t                 ModeW;     // 本源桌面宽高
  uint32_t                 ModeH;
  const RKG_DISP_WIN_GEOM *Geom;      // 本路径的窗口几何记录，可为空
} RKG_DISP_MPO_PATH_IN, *PRKG_DISP_MPO_PATH_IN;

typedef struct _RKG_DISP_MPO_PATH_OUT {
  uint32_t          Result;           // RKG_DISP_MPO_PATH_*
  uint32_t          Value;            // SCALE 时先越界那一轴的倍率（1/1000）
  uint32_t          ScreenW;          // 本路径目标有效区
  uint32_t          ScreenH;
  RKG_DISP_MPO_RECT Src;              // 附加裁剪后的源矩形
  RKG_DISP_MPO_RECT Dst;              // 换到本路径目标坐标并附加裁剪后的目标矩形
  uint32_t          FactorX;          // 与窗口写表同算式的两轴缩放因子
  uint32_t          FactorY;
  uint32_t          ModeX;            // RKG_DISP_SCALE_MODE_*
  uint32_t          ModeY;
} RKG_DISP_MPO_PATH_OUT, *PRKG_DISP_MPO_PATH_OUT;

// ---- 端口 0 上电图层几何的来源（RkgDispCalcPowerPort0Geom 的 *OutSource） -----------------------------------------
// 唤醒求解端口 0 窗口几何按三级次序选取：优先使用关停前或关停期间提交保存的完整几何 Port0Geom；无有效 Port0Geom
// 时回退到传入本口的源提交模式，经缩放计划算出完整几何；两者皆无时按既有 Port0Win 或生效模式与行距回退计算。
#define RKG_DISP_P0PWR_GEOM_NONE      0u   // 无可用几何
#define RKG_DISP_P0PWR_GEOM_RECORDED  1u   // 直接采用已记录的完整几何 Port0Geom
#define RKG_DISP_P0PWR_GEOM_SRC_MODE  2u   // 回退 1：按传入本口那一源的提交模式与目标有效区经缩放计划计算
#define RKG_DISP_P0PWR_GEOM_WINDOW    3u   // 回退 2：无有效 Port0Geom 且无源提交模式时，按 Port0Win 或生效模式计算

// ---- 第一个口断开上报的来源、所在上下文与派发结论 -------------------------------------------------------------------
// 用于统一热插拔拔掉与上电两次失败后的子设备 0 断开上报。当在 DxgkDdiSetTimingsFromVidPn 或子设备电源 DDI 调用栈内
// 同步上报子设备 0 断开时，系统未按真实拔出销毁目标 0 的监视器可用态。因此，上电失败收口时仅在锁内清缓存与模式表并置待报
// 标记，等 DDI 返回之后由热插拔线程或 PASSIVE 工作项在不持锁的上下文中上报。
#define RKG_DISP_P0DISC_SRC_HOTPLUG     0u   // 来源：热插拔（真实 HPD 下降沿、HdmiTestMask bit0 模拟拔掉或提交失败恢复）
#define RKG_DISP_P0DISC_SRC_POWER_FAIL  1u   // 来源：第一个口上电两次尝试均失败后的关输出收口

#define RKG_DISP_P0DISC_CTX_HPD_THREAD  0u   // 上下文：热插拔轮询线程（RkgDispHpdThread）
#define RKG_DISP_P0DISC_CTX_WORK_ITEM   1u   // 上下文：热插拔线程未运行时的系统工作项

#define RKG_DISP_P0DISC_ACT_NONE        0u   // 无待报请求、正在停止设备，或仍在设置时序/子设备电源 DDI 调用栈内：暂不派发
#define RKG_DISP_P0DISC_ACT_HPD_THREAD  1u   // 唤醒热插拔线程执行上报
#define RKG_DISP_P0DISC_ACT_WORK_ITEM   2u   // 热插拔线程未启动，排队系统工作项执行上报

// 休眠恢复重做第一个口失败后的收口处置：若已由 RkgDispModeOffLocked 关输出并清连接态，则在放锁后上报断开，
// 不再置矛盾的 PortPowerOff/PortResumeRetry；仅当未执行关输出收口（例如 10 秒重写回线程未退出）时才留待重试。
#define RKG_DISP_RESUME_P0FAIL_RETRY       0u   // 未关输出收口：置 PortPowerOff[0]=1 与 PortResumeRetry[0]=1，留待下次上电重试
#define RKG_DISP_RESUME_P0FAIL_DISCONNECT  1u   // 已关输出收口断开：保持 PortPowerOff[0]=0 与 PortResumeRetry[0]=0，放锁后上报断开

// SetVidPnSourceVisibility(FALSE) 关桌面窗口的四种处置（纯函数 RkgDispCalcVisCloseAction）：
//   在出帧的口上关可见性必须等 CFG_DONE 自清后再返回，否则系统紧接着发 UNMAP_APERTURE_SEGMENT 时 AFBC 窗口还在当前帧内取数。
#define RKG_DISP_VIS_CLOSE_SKIP     0u   // 口未接管、电源关停、关输出或第二个口未点亮：不动硬件
#define RKG_DISP_VIS_CLOSE_ALREADY  1u   // 硬件生效使能位已是 0 且本口无待取走的 CFG_DONE：只清层 0 几何缓存，不重发提交
#define RKG_DISP_VIS_CLOSE_NOWAIT   2u   // VP 在待机而窗口使能位非 0：写关窗与 CFG_DONE 进影子寄存器，不等自清
#define RKG_DISP_VIS_CLOSE_WAIT     3u   // VP 在出帧且窗口还开着（或有待自清的提交）：写关窗与 CFG_DONE 并等自清确认

// 目标 2 各条收尾路径关 CLUSTER0 的三种处置（纯函数 RkgDispCalcDpDeskCloseAction）。收尾把关窗排在 VP0 待机之前：
// 生效使能位已清、扫描地址已是 0 且本 VP 没有待取走的 CFG_DONE 时窗口已经关净，一笔不写；否则写关窗写表
// （使能位清 0 两笔加 YRGB_MST 清 0 一笔），VP0 在出帧时等提交位自清再进待机——返回后系统即可撤下缓冲，
// 在出帧时写进影子寄存器的关窗随下一帧生效，之后点亮（没有扫描地址不写窗口）不会把旧表再扫出来。
#define RKG_DISP_DPCLOSE_SKIP    0u   // 生效使能位与扫描地址都已是 0、无待取走的提交：窗口已关净，一笔不写
#define RKG_DISP_DPCLOSE_NOWAIT  1u   // VP0 在待机（不取影子寄存器）：关窗写进影子寄存器，不等自清
#define RKG_DISP_DPCLOSE_WAIT    2u   // VP0 在出帧：关窗写进影子寄存器并发 CFG_DONE，等提交位自清确认
#define RKG_DISP_DPCLOSE_WRITES  3u   // 关窗写表的笔数：WIN_CTRL0 与 CLUSTER_CTRL 两个使能位清 0、YRGB_MST 清 0

// 多平面设扫描地址全部平面关闭（第 1 版与第 3 版）的分类（纯函数 RkgDispCalcMpoAllOffPlan）。
#define RKG_DISP_ALLOFF_NONE        0u   // 仍有开着的平面（含第 3 版未列出而原先开着的叠加层）
#define RKG_DISP_ALLOFF_V1          1u   // 第 1 版 PlaneCount == 0 或层 0 Enabled == 0
#define RKG_DISP_ALLOFF_ZERO        2u   // 第 3 版 PlaneCount == 0
#define RKG_DISP_ALLOFF_PRESENT     3u   // 第 3 版列出的平面全关且带非 0 PresentId（呈现关平面）
#define RKG_DISP_ALLOFF_SYS         4u   // 第 3 版列出的平面全关且 PresentId 全 0（系统关平面）

// 平面全关时一个口（或目标 2）的桌面窗口按下面的次序判定（纯函数 RkgDispCalcMpoAllOffDesk）：
//   1. 桌面窗口没有开着：只关开着的叠加窗口。
//   2. 显示 IOMMU 就绪、口在出帧，且桌面窗口的扫描地址在光圈之内：同一笔提交关掉桌面窗口与叠加窗口，发本口
//      CFG_DONE，PASSIVE 路径等自清之后才报这次呈现完成。报了完成，系统就可以撤下这块缓冲（UNMAP 后光圈表项改指
//      哑页），窗口若还开着就会读到哑页拼出的越界地址。
//   3. 其余情况（扫描地址是固件画面或旧扫描段，经恒等窗口；IOMMU 没有就绪；口没有就绪）：桌面层保持开启、继续扫描
//      上一帧，只关叠加窗口。这些地址不会因报完成而被撤下，保持开启可以避免整帧变成背景色。
#define RKG_DISP_ALLOFF_DESK_NONE   0u   // 不是平面全关（Kind 为 NONE），没有判定
#define RKG_DISP_ALLOFF_DESK_IDLE   1u   // 第 1 条：桌面窗口没有开着
#define RKG_DISP_ALLOFF_DESK_CLOSE  2u   // 第 2 条：扫描地址在光圈之内，关桌面窗口
#define RKG_DISP_ALLOFF_DESK_KEEP   3u   // 第 3 条：桌面层保持开启

typedef struct _RKG_DISP_MPO_ALLOFF_IN {
  uint32_t Version;           // 1 或 3
  uint32_t PlaneCount;        // 调用传入的平面数
  uint32_t Layer0Listed;      // 1 = 平面表列出了层 0
  uint32_t Layer0On;          // 1 = 层 0 开着
  uint32_t OverlayOnMask;     // 本次调用里开着的叠加层位图（bit1 层 1、bit2 层 2）
  uint32_t UnlistedOpenMask;  // 第 3 版未列出但此前开着的叠加层位图
  uint32_t RawKind;           // 第 3 版的 RKG_DISP_MPO_RAW_KIND_*
  uint32_t Port;              // 0、1，或 RKG_DISP_PORT_COUNT（无 HDMI 口）
  uint32_t DeskWin;           // 本口当前桌面窗口 RKG_DISP_WIN_*
  uint32_t PortReady;         // 1 = 本口已就绪且未关停
  uint32_t VpStandby;         // 1 = 本口不在出帧：第一个口取 RkgDispCalcVp2Scanning 的反值，第二个口看 VP1 的待机位
  uint32_t Passive;           // 1 = 调用处在 PASSIVE_LEVEL，可轮询等 CFG_DONE 自清
  uint64_t Layer0PresentId;   // 第 3 版层 0 的 PresentId（第 1 版传 0）
  uint32_t DeskWinOn;         // 1 = 本口桌面窗口的使能位此刻为 1（读寄存器）
  uint32_t MmuReady;          // 1 = 显示 IOMMU 就绪（RkgVopMmuReady）
  uint64_t DeskScanAddr;      // 桌面窗口此刻的扫描地址（窗口的 YRGB_MST；AFBC 时与 HDR_PTR 同值）
  uint64_t ApertureBase;      // 光圈 IOVA 基址（页表规划；没有规划时 0）
  uint64_t ApertureSize;      // 光圈长度（没有规划时 0，任何地址都不算在光圈之内）
} RKG_DISP_MPO_ALLOFF_IN;

typedef struct _RKG_DISP_MPO_ALLOFF_PLAN {
  uint32_t           Kind;             // RKG_DISP_ALLOFF_*（NONE = 不是平面全关）
  uint32_t           Desk;             // RKG_DISP_ALLOFF_DESK_*：本口桌面窗口按哪一条处置
  uint32_t           CloseOverlays;    // 1 = 关本口开着的叠加窗口
  uint32_t           CloseDesktop;     // 1 = 关本口桌面窗口（写 DeskWrites[]）
  uint32_t           SendCfgDone;      // 1 = 与关窗同一笔发本口 CfgDone
  uint32_t           WaitCfgDone;      // 1 = 发布之后在 PASSIVE 等本口 CFG_DONE 自清再返回
  uint32_t           RecordPresentId;  // 1 = 第 3 版层 0 关着，PresentId 按原规则记进完成集合
  uint64_t           PresentId;        // RecordPresentId 为 1 时要记的编号
  uint32_t           CfgDone;          // 本口的 CFG_DONE 写值
  uint32_t           DeskWriteCount;   // DeskWrites 有效笔数（Esmart 1 笔、Cluster 2 笔）
  RKG_DISP_WIN_WRITE DeskWrites[2];
} RKG_DISP_MPO_ALLOFF_PLAN;

// 一笔平面全关在各目标上的处置汇总（位图按 RKG_DISP_PORT_BIT 与 RKG_DISP_TGT_BIT_DP），供处置行
// （RkgDispMpoAllOffNote）写出。处置行按（源，调用分类，汇总类别）只写第一次，类别由 RkgDispCalcMpoAllOffClass 给出。
typedef struct _RKG_DISP_MPO_ALLOFF_SUM {
  uint32_t CloseMask;   // 按第 2 条关了桌面窗口的目标
  uint32_t KeepMask;    // 按第 3 条桌面层保持开启的目标
  uint32_t IdleMask;    // 按第 1 条桌面窗口本来没有开着的目标
  uint32_t WaitMask;    // 要在 PASSIVE 等 CFG_DONE 自清的目标（只会是 CloseMask 的子集）
  uint64_t CloseMst;    // CloseMask 里第一个目标的桌面扫描地址
  uint64_t KeepMst;     // KeepMask 里第一个目标的桌面扫描地址
} RKG_DISP_MPO_ALLOFF_SUM;

// 整卡复位（DxgkDdiResetFromTimeout）返回之前要关掉的窗口（纯函数 RkgDispCalcTdrScanClose）。WDK 要求本 DDI 返回时
// GPU 不再读写任何内存，系统在返回之后立即撤下光圈段的映射；VOP2 仍在读光圈缓冲的窗口必须在返回之前关掉并等锁存。
// 每个窗口逐个判定，规则与平面全关的桌面窗口相同（RkgDispCalcMpoAllOffDesk）：
//   1. 窗口没有开着，或 IOMMU 没有就绪：不关。
//   2. 窗口的任一扫描地址（YRGB_MST；半平面 YUV 的 CBR_MST；AFBC 的 AFBCD_HDR_PTR）在光圈之内：关。所属视频端口在出帧
//      时还要等该口 CFG_DONE 自清（关窗已锁存）；不出帧的口不取数，只写影子寄存器、不等。
//   3. 其余（经恒等窗口的固件画面、驱动自管区里的光标与蓝屏缓冲）：不关，系统不会撤下这些地址。
//   4. 窗口归属的不是 VP0～VP2（本驱动不用 VP3）：不关。
#define RKG_DISP_TDR_WIN_MAX        8u   // VOP2 的图层窗口数（四个 Cluster、四个 Esmart）
#define RKG_DISP_TDR_ADDR_COUNT     3u   // 每个窗口最多核对的扫描地址个数
#define RKG_DISP_TDR_ADDR_YRGB      0u   // Addr[] 下标：YRGB_MST
#define RKG_DISP_TDR_ADDR_CBCR      1u   // Addr[] 下标：Esmart 半平面 YUV 的 CBR_MST（不用时 0）
#define RKG_DISP_TDR_ADDR_HDR       2u   // Addr[] 下标：Cluster AFBC 的 AFBCD_HDR_PTR（线性时 0）

typedef struct _RKG_DISP_TDR_WIN_IN {
  uint32_t Win;                              // RKG_DISP_WIN_*
  uint32_t On;                               // 1 = 使能位读回为 1（Cluster 两处任一为 1）
  uint32_t Vp;                               // 归属的视频端口（OVL_PORT_SEL，RkgDispCalcLayerWinOwner）
  uint32_t Scanning;                         // 1 = 所属视频端口在出帧
  uint64_t Addr[RKG_DISP_TDR_ADDR_COUNT];    // 扫描地址，下标为 RKG_DISP_TDR_ADDR_*；0 = 不用
} RKG_DISP_TDR_WIN_IN;

typedef struct _RKG_DISP_TDR_CLOSE_IN {
  uint32_t            MmuReady;              // 1 = 显示 IOMMU 就绪（RkgVopMmuReady）
  uint64_t            ApertureBase;          // 光圈 IOVA 基址（页表规划；没有规划时 0）
  uint64_t            ApertureSize;          // 光圈长度（没有规划时 0，任何地址都不算在光圈之内）
  uint32_t            Count;                 // Win[] 有效项数（不超过 RKG_DISP_TDR_WIN_MAX）
  RKG_DISP_TDR_WIN_IN Win[RKG_DISP_TDR_WIN_MAX];
} RKG_DISP_TDR_CLOSE_IN;

typedef struct _RKG_DISP_TDR_CLOSE_PLAN {
  uint32_t CloseMask;                        // 要关的窗口，位 = Win[] 下标
  uint32_t CfgVpMask;                        // 要发 CFG_DONE 的视频端口，位 = VP 号
  uint32_t WaitVpMask;                       // 要等 CFG_DONE 自清的视频端口，位 = VP 号（CfgVpMask 的子集）
  uint64_t HitAddr[RKG_DISP_TDR_WIN_MAX];    // 要关的窗口落在光圈之内的那个地址（进日志）
} RKG_DISP_TDR_CLOSE_PLAN;

// 受控只读页错误注入开关 Parameters\VopMmuFaultTest 的规划（缺省 0，值为 1 或 2 时每次启动设备触发一次）：
//   值 1：选本口桌面之下的空闲 Esmart 窗口（或混合器全透明且未启用的光标 Esmart 窗口），以 16×16 线性窗口读保护区间
//     0x00001000（目录项 0 无效）一帧后立即关窗，不盖桌面画面、不闪烁。
//   值 2：第二个口的 ESMART0（AXI0，组 0）读 0x3FC00000：目录项 0xFF 无效，地址恰在光圈基址 0x40000000 之下。开发板上
//     那次致命故障的诱因就是这个形状（开发板实测组 0 读 0x3FA8C180、组 1 读 0x3FA7C080，都在光圈基址之下；第二个口的
//     CLUSTER1 与 DP 的 CLUSTER0 都在组 0）。同样一帧后关窗。
//   两个取值都不在光圈、驱动自管区与固件恒等窗口里，注入行与这一组的页错误行按原有口径写。
#define RKG_DISP_FAULTTEST_IOVA     0x00001000ull
#define RKG_DISP_FAULTTEST_IOVA2    0x3FC00000ull
#define RKG_DISP_FAULTTEST_SWITCH0  0u                 // 不注入
#define RKG_DISP_FAULTTEST_SWITCH1  1u                 // 第一个可见出帧口读 RKG_DISP_FAULTTEST_IOVA
#define RKG_DISP_FAULTTEST_SWITCH2  2u                 // 第二个口的 ESMART0 读 RKG_DISP_FAULTTEST_IOVA2

typedef struct _RKG_DISP_FAULTTEST_PLAN {
  uint32_t           Run;                             // 1 = 执行本次注入，0 = 不写任何寄存器
  uint32_t           Win;                             // 选中的空闲 Esmart 窗口号
  uint64_t           Iova;                            // 注入读地址：值 1 为 RKG_DISP_FAULTTEST_IOVA，值 2 为 RKG_DISP_FAULTTEST_IOVA2
  uint32_t           OpenCount;                       // 开窗写表笔数
  RKG_DISP_WIN_WRITE OpenWrites[RKG_DISP_LAYER_WRITES];
  uint32_t           CloseCount;                      // 关窗写表笔数
  RKG_DISP_WIN_WRITE CloseWrites[2];
} RKG_DISP_FAULTTEST_PLAN;

// ---- 连接变化队列（连接变化模型；docs/display/monitors/connector-change/） -------------------------------------------
// 驱动维护的连接变化队列：入队、合并、出队与每目标"最后给出的状态"都是纯函数（dispout_calc.c），内核侧只加锁、
// 调系统回调与写日志。条目与 SDK 的 DXGK_CONNECTION_CHANGE 的前 16 字节逐字段同偏移：64 位编号、目标号 24 位、
// 状态 4 位、保留 4 位、接口类型 32 位 [SDK: d3dkmddi.h]；dispout.h 里有 C_ASSERT 核对大小与偏移。
#define RKG_DISP_CCHG_CAPACITY        8u    // 队列容量：3 个目标 × 2 类 = 6 条，留两条余量

// 条目状态值，与 SDK 的 DXGK_CONNECTION_STATUS 同值 [SDK: d3dkmddi.h]。本驱动只产生显示器类
// （0x8、0xA）与链路配置类（0xC～0xE）两组：目标类（接上、加入）不由本驱动产生。
#define RKG_DISP_CCHG_ST_UNINITIALIZED   0u
#define RKG_DISP_CCHG_ST_MON_DISCONNECTED 8u
#define RKG_DISP_CCHG_ST_MON_UNKNOWN      9u
#define RKG_DISP_CCHG_ST_MON_CONNECTED   10u
#define RKG_DISP_CCHG_ST_LINK_STARTED    12u
#define RKG_DISP_CCHG_ST_LINK_FAILED     13u
#define RKG_DISP_CCHG_ST_LINK_SUCCEEDED  14u

// 条目的类别：合并与"最后给出的状态"按目标与类别各记一份。链路配置类本驱动不入队（只在设置时序的输出里借用
// 编号）；纯函数仍接受这类状态，单测覆盖它们的合并与出队。
#define RKG_DISP_CCHG_CLASS_MONITOR  0u
#define RKG_DISP_CCHG_CLASS_LINK     1u
#define RKG_DISP_CCHG_CLASS_COUNT    2u
#define RKG_DISP_CCHG_CLASS_NONE     0xFFFFFFFFu

// 接口类型（D3DKMDT_VIDEO_OUTPUT_TECHNOLOGY 的取值）：与 RkgDispQueryChildRelations 报的子设备类型同源——两个
// HDMI 口是 D3DKMDT_VOT_HDMI，DP 目标是 D3DKMDT_VOT_DISPLAYPORT_EXTERNAL。纯函数段不含内核头，这两个数写在这里，
// dispout.h 用 C_ASSERT 核对同值。
#define RKG_DISP_CCHG_VOT_HDMI        5u
#define RKG_DISP_CCHG_VOT_DP_EXTERNAL 10u

// 入队结果码。RKG_DISP_CCHG_REJ_FULL 是防御用的：合并之后最多 6 条（3 个目标 × 2 类），容量 8 不会满。
#define RKG_DISP_CCHG_OK          0u
#define RKG_DISP_CCHG_REJ_TARGET  1u   // 目标号不在 0～2
#define RKG_DISP_CCHG_REJ_STATUS  2u   // 状态不在显示器类与链路配置类之内
#define RKG_DISP_CCHG_REJ_FULL    3u   // 队列已满（正常不会出现）
#define RKG_DISP_CCHG_REJ_KINDS   4u   // 结果码的个数（拒绝计数数组的长度）

typedef struct _RKG_DISP_CCHG_ENTRY {
  uint64_t Id;                 // 编号：每适配器一个 64 位计数，从 1 起，显示器类与链路配置类共用
  uint32_t Target       : 24;  // 目标号（也是子设备 UID）
  uint32_t Status       : 4;   // 状态值（RKG_DISP_CCHG_ST_*）
  uint32_t Reserved     : 4;
  uint32_t LinkTargetType;     // 接口类型（RKG_DISP_CCHG_VOT_*）
} RKG_DISP_CCHG_ENTRY;

// 队列与每目标记录，两者在内核侧同一把叶级自旋锁（RKG_DISP 的 CchgLock）下。LastId 为 0 表示这个目标这一类
// 还没有入过队：出队不改这两张表，所以它同时就是"最后给出的状态"。
typedef struct _RKG_DISP_CCHG_QUEUE {
  RKG_DISP_CCHG_ENTRY Entry[RKG_DISP_CCHG_CAPACITY];
  uint32_t            Count;                                                    // 待取条目数
  uint64_t            NextId;                                                   // 下一条要给的编号
  uint32_t            LastStatus[RKG_DISP_TGT_COUNT][RKG_DISP_CCHG_CLASS_COUNT];
  uint64_t            LastId[RKG_DISP_TGT_COUNT][RKG_DISP_CCHG_CLASS_COUNT];
} RKG_DISP_CCHG_QUEUE;

// DxgkDdiDisplayDetectControl 的类型值，与 SDK 的 DXGK_DISPLAYDETECTCONTROLTYPE 同值 [SDK: d3dkmddi.h]。
// 纯函数段不含内核头，这几个数写在这里；dispout.h 用 C_ASSERT 核对同值。
#define RKG_DISP_CCHG_DDCT_UNINITIALIZED 0u
#define RKG_DISP_CCHG_DDCT_POLLONE       1u
#define RKG_DISP_CCHG_DDCT_POLLALL       2u
#define RKG_DISP_CCHG_DDCT_ENABLEHPD     3u
#define RKG_DISP_CCHG_DDCT_DISABLEHPD    4u

// DxgkDdiDisplayDetectControl 的结论（RkgDispCalcCchgDetect 的动作码）。
#define RKG_DISP_CCHG_DETECT_NONE     0u   // 参数错：什么都不做
#define RKG_DISP_CCHG_DETECT_ENABLE   1u   // 打开通知，并按当前连接态补报
#define RKG_DISP_CCHG_DETECT_DISABLE  2u   // 关通知，队列不动
#define RKG_DISP_CCHG_DETECT_POLL     3u   // 置轮询请求并唤醒热插拔线程，不等结果

// 探测控制被拒的原因（日志与计数用）。参数为空一类由 DDI 自己判，这里是纯函数的三种。
#define RKG_DISP_CCHG_WHY_NONE        0u
#define RKG_DISP_CCHG_WHY_TYPE        1u   // Type 不在 1～4（含 0 未初始化与枚举外的值）
#define RKG_DISP_CCHG_WHY_POLL_TARGET 2u   // POLLONE 的目标号不是报过的目标
#define RKG_DISP_CCHG_WHY_POLL_OFF    3u   // 通知没开时的轮询请求
#define RKG_DISP_CCHG_WHY_COUNT       4u
// 拒绝计数数组的槽位：入队结果码在前，探测控制的拒绝原因接在后面。
#define RKG_DISP_CCHG_WHY_SLOT   RKG_DISP_CCHG_REJ_KINDS
#define RKG_DISP_CCHG_REJ_SLOTS  (RKG_DISP_CCHG_REJ_KINDS + RKG_DISP_CCHG_WHY_COUNT)

// 上报汇口（RkgDispHpdIndicate）的动作：接口挂着时按连接变化模型走，没挂时走子设备状态那一份。
#define RKG_DISP_CCHG_ACT_CHILD    0u   // 接口没挂：调 DxgkCbIndicateChildStatus（改动前的那一路）
#define RKG_DISP_CCHG_ACT_QUEUE    1u   // 入队并通知系统
#define RKG_DISP_CCHG_ACT_PENDING  2u   // 通知关着：只记下有待报，等下次 ENABLEHPD 补报
#define RKG_DISP_CCHG_ACT_SAME     3u   // 与该目标最后给出的显示器状态相同：不入队

// ---- 显示引擎复位的判定与步骤（纯函数，任意 IRQL） ----------------------------------------------------------------
// 文档：DSP-TOP-RST（docs/display/topology/display-reset/）。判定次序与步骤表见 dispout_calc.c 同名一节。
// 复位字只动 VOP2 的 AXI 主口：SRST_A_VOP 在 CRU 的 SOFTRST_CON52，高 16 位写使能、1 = 复位中；寄存器总线
// （SRST_H_VOP）与各视频端口像素时钟（SRST_D_VOP0～3）的复位位不动。
#define RKG_DISP_CRU_SOFTRST_CON52_OFF   0x0AD0u        // SOFTRST_CON(52) = 0xA00 + 52 × 4
#define RKG_DISP_RST_A_VOP_ASSERT        0x02000200u    // SRST_A_VOP = (52, 9)，置位
#define RKG_DISP_RST_A_VOP_RELEASE       0x02000000u    // 同一笔写使能，这一位为 0 = 放开
#define RKG_DISP_RST_HOLD_US             10u             // assert 与 release 之间的等待（vop2_clk_reset）
#define RKG_DISP_RST_WAIT_UNKNOWN_MS     50u             // 帧长未知时等提交位自清的上限
#define RKG_DISP_RST_STATUS_OK           0u              // DDI 的返回值为 STATUS_SUCCESS
#define RKG_DISP_RST_STATUS_FAIL         0xC0000001u     // DDI 的返回值为 STATUS_UNSUCCESSFUL

// 判定结论（RKG_DISP_RST_PLAN.Code）。取值即判定次序：前四支拒绝并返回 STATUS_UNSUCCESSFUL；第 5 支 Cluster 域关着
// （PwrPdOff），不访问硬件、返回成功；第 6 支执行。
#define RKG_DISP_RST_NO_DISPLAY          0u   // 没有显示上下文、GpuDisplay 为 0 或 VOP2 没有映射
#define RKG_DISP_RST_BUGCHECK            1u   // 显示已交给系统的蓝屏路径
#define RKG_DISP_RST_TDR_ACTIVE          2u   // 超时恢复进行中（它自己会重建显示状态）
#define RKG_DISP_RST_BUSY                3u   // 另一次复位进行中（互锁标志被占）
#define RKG_DISP_RST_POWERED_DOWN        4u   // Cluster 域关着（PwrPdOff）：没有可复位的输出，只清多平面待生效
#define RKG_DISP_RST_RUN                 5u   // 执行步骤表

// 步骤码，等于执行次序的序号（RKG_DISP_RST_PLAN.Steps）。IOMMU 不在用时去掉停与重接两步（3、7）；没有目标在
// 出图时去掉关停口的那一步（2）。
#define RKG_DISP_RST_STEP_HOLD           1u   // 持 Disp->Lock 并置"复位中"
#define RKG_DISP_RST_STEP_PORTS          2u   // 关停每个在出图的口与目标 2 的窗口，等提交位自清
#define RKG_DISP_RST_STEP_IOMMU_OFF      3u   // VOP2 的 IOMMU 在用时按交回步骤停
#define RKG_DISP_RST_STEP_READ           4u   // 复位前读回五项，记进结果
#define RKG_DISP_RST_STEP_AXI            5u   // 复位 VOP2 的 AXI 主口：置位、等 10 µs、放开
#define RKG_DISP_RST_STEP_COMPARE        6u   // 复位后再读五项，与上一组逐项比较
#define RKG_DISP_RST_STEP_IOMMU_ON       7u   // 复位前 IOMMU 在用：按接管步骤重新接上
#define RKG_DISP_RST_STEP_RELIGHT        8u   // 清"复位中"、放锁，清多平面待生效并按软件状态重新点亮
#define RKG_DISP_RST_STEP_VERDICT        9u   // 按重新点亮之后的读回判两个口与目标 2 是否出图
#define RKG_DISP_RST_STEP_MAX            9u   // 一张步骤表最多几步

// 复位前后读回比较的五项（RkgDispCalcEngineResetKept 的两个数组）。编号即数组下标。
#define RKG_DISP_RST_RB_SYS_PD_CTRL      0u   // VOP2 的窗口电源域控制（0x034）
#define RKG_DISP_RST_RB_SYS_STATUS0      1u   // 窗口电源域状态（0x060）
#define RKG_DISP_RST_RB_VP1_TOTAL        2u   // 第二个口的 VTOTAL_VS_END
#define RKG_DISP_RST_RB_VP2_TOTAL        3u   // 第一个口的 VTOTAL_VS_END
#define RKG_DISP_RST_RB_CFG_DONE         4u   // 提交寄存器的读回
#define RKG_DISP_RST_RB_COUNT            5u   // 数组的项数

// 复位的输入（RkgDispCalcEngineResetPlan 的第一个参数）。字段次序即判定次序：前三个任一不成立就回 NO_DISPLAY，
// 其后按 BUGCHECK、TDR_ACTIVE、BUSY、POWERED_DOWN 的顺序取第一条成立的。LitMask 的位 = 目标号（bit0 第一个口、
// bit1 第二个口、bit2 目标 2）；Period100ns 是各口实测的帧长（100 ns 单位，0 = 未知）。
typedef struct _RKG_DISP_RST_IN {
  uint32_t HaveDisp;
  uint32_t GpuDisplay;
  uint32_t VopMapped;
  uint32_t Bugcheck;
  uint32_t TdrActive;
  uint32_t ResetActive;
  uint32_t PoweredDown;
  uint32_t LitMask;
  uint32_t IommuOn;
  uint32_t Period100ns[RKG_DISP_PORT_COUNT];
} RKG_DISP_RST_IN, *PRKG_DISP_RST_IN;

// 复位的判定与步骤表（RkgDispCalcEngineResetPlan 的输出）。Code 不是 RUN 时 StepCount、Steps、WaitMs 全为 0；
// WaitMs 是各口等提交位自清的上限（ms，2 帧向上取整，帧长未知 50）。
typedef struct _RKG_DISP_RST_PLAN {
  uint32_t Code;
  uint32_t Status;
  uint32_t StepCount;
  uint32_t Steps[RKG_DISP_RST_STEP_MAX];
  uint32_t WaitMs[RKG_DISP_PORT_COUNT];
} RKG_DISP_RST_PLAN, *PRKG_DISP_RST_PLAN;

// AXI 复位把 VOP2 的寄存器恢复为缺省值（开发板实测：SYS_PD_CTRL 回到 0xff、两个口的 VTOTAL_VS_END 回到 0x00fa000a、
// CFG_DONE 回到 0）。其中 DSP_INFACE_POL 的 bit28（接口寄存器立即生效）回到 0、[31:30] 回到 VP0：此后 DSP_INFACE_EN 与
// DSP_INFACE_CTRL 只在 VP0 的帧同步生效，VP0 待机时两个 HDMI 接口的使能与分频一直不生效，控制器收不到像素时钟。
// 第 4 步在复位之前读下这组全局寄存器，第 8 步在重新点亮之前按 RkgDispCalcEngineResetRestoreWrites 的次序写回：
// SYS_CTRL 块里的配置寄存器（不含提交位、版本、窗口电源域、状态与中断；窗口电源域由显示组件 F0 的上电函数打开，中断由
// 重新点亮入口按镜像重设），与 OVERLAY 块 0x600～0x6F8 的全部 63 个字（层序、端口归属、混合器、背景混合与延迟数）。
// 偏移与缺省值 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:2140-2330、2436-2650]。
#define RKG_DISP_RST_SAVE_SYS_COUNT  19u
#define RKG_DISP_RST_SAVE_AUTO_GATING 0x008u   // SYS_CTRL_AUTO_GATING_CTRL_IMD（复位后的日志与核对用）
#define RKG_DISP_RST_SAVE_OVL_FIRST  0x600u
#define RKG_DISP_RST_SAVE_OVL_LAST   0x6F8u
#define RKG_DISP_RST_SAVE_OVL_COUNT  (((RKG_DISP_RST_SAVE_OVL_LAST - RKG_DISP_RST_SAVE_OVL_FIRST) / 4u) + 1u)
#define RKG_DISP_RST_SAVE_COUNT      (RKG_DISP_RST_SAVE_SYS_COUNT + RKG_DISP_RST_SAVE_OVL_COUNT)
// 写回的笔数：每项一笔，另有最前面一笔 CFG_DONE 的全局提交使能（bit15 与写掩码位），以及两个立即生效位的先置
// （DSP_INFACE_POL 与 OVL_CTRL 各先写一笔"置 bit28"）。
#define RKG_DISP_RST_RESTORE_WRITES  (RKG_DISP_RST_SAVE_COUNT + 3u)

// 重新点亮之前的恢复动作（RKG_DISP_RST_RESTORE.Actions），取值即执行次序。次序与瑞芯微内核从缺省状态启用视频端口相同：
// 先开窗口电源域，再写全局寄存器（接口立即生效位、层序与端口归属），最后按口换模式点亮
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5416-5605 vop2_initial、12332-12502 vop2_crtc_atomic_enable]。
#define RKG_DISP_RST_ACT_PD_ON  1u   // 窗口电源域上电（显示组件 F0 的上电函数 RkgDispPwrDomainsOn）
#define RKG_DISP_RST_ACT_REGS   2u   // 写回第 4 步读下的全局寄存器
#define RKG_DISP_RST_ACT_PORT0  3u   // 第一个口的时序被清：重新点亮入口按已应用的模式走换模式六步
#define RKG_DISP_RST_ACT_PORT1  4u   // 第二个口的时序被清：重新点亮入口按已应用的模式重新点亮
#define RKG_DISP_RST_ACT_MAX    4u

// 恢复计划（RkgDispCalcEngineResetRestore 的输出）。Step 是这些动作所在的步骤：全部在第 8 步放锁与重新点亮之前，
// 早于第 9 步的判定。PdOnMask 是复位之后仍关着、要打开的窗口电源域位（SYS_PD_CTRL 的 bit0～3 与 bit7）。
typedef struct _RKG_DISP_RST_RESTORE {
  uint32_t Step;
  uint32_t Count;
  uint32_t Actions[RKG_DISP_RST_ACT_MAX];
  uint32_t PdOnMask;
} RKG_DISP_RST_RESTORE, *PRKG_DISP_RST_RESTORE;

// ---- 显示控制器电源组件（纯函数，任意 IRQL） --------------------------------------------------------------------------
// 文档：DSP-TOP-PWR（docs/display/topology/display-power/）。开关 DisplayRtpm 为 1 时，视频的组件表之后接一个
// DXGK_POWER_COMPONENT_OTHER 组件 "Display controller"（合表见 video_rtpm_calc.h 的 RkgRtpmCompBuildAll）。驱动在
// "两个口与目标 2 都不需要硬件"时释放活跃引用。SoC 的 PD_VOP、PD_VO0、PD_VO1 不断电：PD_VOP 断电会丢掉 VOP2 的全部
// 寄存器与 IOMMU 状态，恢复要整套重新初始化。
// 窗口电源域：SYS_PD_CTRL（0x034）的 bit0～3 = CLUSTER0～3、bit7 = PD_ESMART，置 1 关电；状态是 SYS_STATUS0（0x060）
// 的 bit8～11 与 bit15，1 = 已关 [参考: docs/external/vop2-hdmi/README.md]。四个 Cluster 位与 ESMART 位写 1 要随
// regdone（CFG_DONE）在下一个帧起点才生效，写 0 立即生效；CLUSTER0 管整个 Cluster 域（含 Cluster1～3）
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:5516-5580]。读回是生效值，写入在生效之前读不出来。
// 层级：CLUSTER1～3 的父域是 CLUSTER0，开子域之前先开父域；父域只在它自己的窗口与全部子域都放掉之后才关
// [参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/rockchip/rockchip_vop2_reg.c:5864-5890 rk3588_vop_pd_data
// 的 parent_id、rockchip_drm_vop2.c:2400-2446 vop2_power_domain_get、_put]。子域可以在父域开着时单独关（开发板实测
// SYS_STATUS0 0x0000fe02：Cluster1～3 已关、Cluster0 开着）。
// 关与开的时机（docs/display/topology/display-power/design.md 的"窗口电源域的关与开"）：
//   * 关：只在报告了显示组件（DisplayRtpm 为 1）时做；在最后一个仍在出帧的口关窗之后、写待机之前，逐域判定：只关所挂
//     窗口在本口视频端口上的域，父域 CLUSTER0 还要求四个子域都已关或在同一笔里关；要关的位一笔写出，随本口的 CFG_DONE
//     提交，再轮询这些位的状态。域所挂的视频端口不出帧时关电永远不生效 [参考: rockchip_drm_vop2.c:2303-2316
//     vop2_power_domain_can_off_by_vsync、2415-2446 vop2_power_domain_put、2592-2597 vop2_win_disable]。窗口的归属是
//     OVL_PORT_SEL 的 bit17:16、bit19:18、bit21:20、bit23:22（Cluster0～3，值为 VP 号）。
//   * PD_ESMART 不动态关，只保持打开 [参考: rockchip_drm_vop2.c:2470-2494 vop2_ignore_dynamic_control_sub_pd]。
//   * 开：先等本驱动写过、尚未生效的关电落定（有上限），再按 CLUSTER0、1、2、3、ESMART 的次序逐位写 0（不看读回）并
//     轮询状态位为 0（父域最先开）；写 0 立即生效，不要 CFG_DONE [参考: rockchip_drm_vop2.c:2372-2385
//     vop2_power_domain_on]。
#define RKG_DISP_PD_ALL_OFF      0x008Fu   // 五位全关的 SYS_PD_CTRL 值（AXI 复位后的缺省一类）
#define RKG_DISP_PD_MASK_ALL     0x008Fu   // 五个窗口电源域位的掩码
#define RKG_DISP_PD_STATUS_MASK  0x8F00u   // 五位全关时 SYS_STATUS0 的期望位（bit8～11 与 bit15）
#define RKG_DISP_PD_CLUSTER_MASK 0x000Fu   // 四个 Cluster 域的 SYS_PD_CTRL 位
#define RKG_DISP_PD_CLUSTER_STAT 0x0F00u   // 四个 Cluster 域全关时 SYS_STATUS0 的期望位
#define RKG_DISP_PD_ESMART_BIT   0x0080u   // PD_ESMART 的 SYS_PD_CTRL 位
#define RKG_DISP_PD_STATUS_BASE  8u        // 状态位起点：状态位 = 1 << (BASE + 域位)，ESMART 的域位 7 落在 bit15
#define RKG_DISP_PD_CLUSTERS     4u        // Cluster 域的个数（域位 0～3，也是窗口在 OVL_PORT_SEL 里的字段序号）
// 轮询状态位的时间上限：一帧（最低 24 Hz 约 42 ms）加余量，取瑞芯微内核 readx_poll_timeout_atomic 的 50 ms
// [参考: rockchip_drm_vop2.c:2347-2370 vop2_wait_power_domain_off、_on]。
#define RKG_DISP_PD_POLL_US      50000u
#define RKG_DISP_PD_ON_DELAY_US  5u        // PD_ESMART 上电的延迟（瑞芯微内核注释"maybe have 4 us delay"）
#define RKG_DISP_PD_ON_WRITES    5u        // 开电的笔数（RkgDispCalcPwrPdOnWrites）

// 域的位号，也是 SYS_PD_CTRL 的位号。
#define RKG_DISP_PD_DOMAIN_CLUSTER0 0u
#define RKG_DISP_PD_DOMAIN_CLUSTER1 1u
#define RKG_DISP_PD_DOMAIN_CLUSTER2 2u
#define RKG_DISP_PD_DOMAIN_CLUSTER3 3u
#define RKG_DISP_PD_DOMAIN_ESMART   7u

// 关 Cluster 域的结论。整次的判定（RKG_DISP_PD_OFF_PLAN.Action）按 NOT_REPORTED、NO_FRAME、OTHER_LIVE 的次序取第一条
// 成立的，都不成立时有域要写为 WRITE，否则四个域都已关为 ALREADY、其余为 KEPT。逐域的结论（Why[]）取 WRITE、ALREADY、
// OTHER_VP、WIN_ON、CHILD_ON 之一。
#define RKG_DISP_PDOFF_WRITE        0u   // 写：这一笔的关电位随本口 CFG_DONE 提交，再轮询状态位
#define RKG_DISP_PDOFF_ALREADY      1u   // 状态位已是 1：不写
#define RKG_DISP_PDOFF_OTHER_LIVE   2u   // 另一个视频端口仍在出帧：都不关（窗口块路径要仍然放行，下一次关停再判）
#define RKG_DISP_PDOFF_NO_FRAME     3u   // 本口已不出帧：没有帧起点，关电不会生效，都不写
#define RKG_DISP_PDOFF_WIN_ON       4u   // 这个域的窗口 WIN_EN 读回为 1：不关
#define RKG_DISP_PDOFF_NOT_REPORTED 5u   // 没有报告显示组件（DisplayRtpm 不是 1）：不动电源域，与没有本功能时相同
#define RKG_DISP_PDOFF_OTHER_VP     6u   // 这个域的窗口挂在另一个视频端口上：本口的帧起点不会让它生效，不写
#define RKG_DISP_PDOFF_CHILD_ON     7u   // 父域 CLUSTER0：有子域开着且这一笔不关它，父域不能先关
#define RKG_DISP_PDOFF_KEPT         8u   // 整次：没有可关的域，至少一个域留着（各域原因见 Why[]）
#define RKG_DISP_PDOFF_COUNT        9u

// 关 Cluster 域的执行次序（RKG_DISP_PD_OFF_PLAN.Steps）。
#define RKG_DISP_PDOFF_STEP_WRITE   1u   // 写 SYS_PD_CTRL（Value）
#define RKG_DISP_PDOFF_STEP_CFGDONE 2u   // 本口 CFG_DONE（与上一笔经中断同步同一段发出）
#define RKG_DISP_PDOFF_STEP_POLL    3u   // 轮询 SYS_STATUS0 & StatusMask == StatusMask，最多 RKG_DISP_PD_POLL_US
#define RKG_DISP_PDOFF_STEP_STANDBY 4u   // 调用方写本口待机（不论轮询结果）
#define RKG_DISP_PDOFF_STEP_MAX     4u

// RkgDispCalcPwrPdOffPlan 的入参：是否报告了显示组件，读回的 SYS_PD_CTRL 与 SYS_STATUS0，OVL_PORT_SEL 最后写入的值
// （RkgDispVop2OvlRead），本口的视频端口号，本口与其余视频端口是否在出帧，以及读回 WIN_EN 为 1 的 Cluster 窗口
// （bit0～3 = Cluster0～3；只读了状态位为 0 的域里的窗口）。
typedef struct _RKG_DISP_PD_OFF_STATE {
  uint32_t Reported;
  uint32_t PdCtrl;
  uint32_t Status;
  uint32_t PortSel;
  uint32_t Vp;
  uint32_t PortLive;
  uint32_t OtherLive;
  uint32_t ClusterWinOn;
} RKG_DISP_PD_OFF_STATE, *PRKG_DISP_PD_OFF_STATE;

typedef struct _RKG_DISP_PD_OFF_PLAN {
  uint32_t Action;                          // 整次的结论（RKG_DISP_PDOFF_*）
  uint32_t OffMask;                         // 这一笔要关的域（SYS_PD_CTRL 的位）
  uint32_t Value;                           // 要写的 SYS_PD_CTRL（Action 为 WRITE 时）
  uint32_t StatusMask;                      // 要等成 1 的 SYS_STATUS0 位（OffMask 对应的状态位）
  uint32_t Why[RKG_DISP_PD_CLUSTERS];       // 逐域的结论（整次被 NOT_REPORTED、NO_FRAME、OTHER_LIVE 挡下时同为该值）
  uint32_t Owner[RKG_DISP_PD_CLUSTERS];     // 逐域窗口所挂的视频端口号（OVL_PORT_SEL 的字段值）
  uint32_t N;                               // Steps 的项数（不写时为 0）
  uint32_t Steps[RKG_DISP_PDOFF_STEP_MAX];  // RKG_DISP_PDOFF_STEP_*
} RKG_DISP_PD_OFF_PLAN, *PRKG_DISP_PD_OFF_PLAN;

// F1 时 Cluster 域的状态（RkgDispCalcPwrF1Verdict 的返回值），只按 SYS_STATUS0 的四个 Cluster 状态位判。
#define RKG_DISP_PWRF1_OFF     0u   // 四位都是 1：已关
#define RKG_DISP_PWRF1_ON      1u   // 四位都是 0：开着
#define RKG_DISP_PWRF1_PARTIAL 2u   // 只有一部分已关（例如 Cluster1～3 关了、父域 Cluster0 还开着）
#define RKG_DISP_PWRF1_COUNT   3u

// 两个口与目标 2 是否需要显示硬件（RkgDispPwrAllOff 的入参）。每个口给三个事实：接着显示器、本驱动点亮着、
// 已关停（PortPowerOff）。
typedef struct _RKG_DISP_PD_PORT {
  uint32_t Connected;
  uint32_t Lit;
  uint32_t Off;
} RKG_DISP_PD_PORT, *PRKG_DISP_PD_PORT;

typedef struct _RKG_DISP_PD_OFF_IN {
  RKG_DISP_PD_PORT Port[RKG_DISP_PORT_COUNT];
  uint32_t         Tgt2Lit;      // 目标 2（DP）点亮着
  uint32_t         ResetHold;    // 显示引擎复位进行中（"复位中"标志）
} RKG_DISP_PD_OFF_IN, *PRKG_DISP_PD_OFF_IN;

// 点亮之前取活跃引用时所在的上下文（RkgDispCalcPwrEnsureDecide 的入参）。由调用方显式给出：适配器的电源 IRP、
// F 状态 DDI 与普通线程都在 PASSIVE，按 IRQL 区分不出。
#define RKG_DISP_PWR_CTX_NORMAL    0u   // 普通 PASSIVE 线程（提交、子设备电源、热插拔线程、工作项、测试入口）
#define RKG_DISP_PWR_CTX_POWER_IRP 1u   // 适配器的电源 IRP（DxgkDdiSetPowerState，DeviceUid 为适配器，回 D0）
#define RKG_DISP_PWR_CTX_FSTATE    2u   // DxgkDdiSetPowerComponentFState 里
#define RKG_DISP_PWR_CTX_UP_WORK   3u   // 回 D0 推迟的点亮的工作项（RkgDispAdapterPowerUpLate）

// 取活跃引用的判定结论（RkgDispCalcPwrEnsureDecide 的返回值）。
#define RKG_DISP_PWR_ENSURE_SKIP   0u   // 不调回调，直接点亮：没报告组件、还没 STARTED 或已 STOPPED
#define RKG_DISP_PWR_ENSURE_HELD   1u   // 已持有引用：组件在 F0，直接点亮
#define RKG_DISP_PWR_ENSURE_TAKE   2u   // 调 DxgkCbSetPowerComponentActive 取引用，再等"在 F0"
#define RKG_DISP_PWR_ENSURE_DEFER  3u   // 不调回调：需要 F0 的点亮排进工作项，在电源 IRP 之外取引用
#define RKG_DISP_PWR_ENSURE_DROP   4u   // 不调回调、不点亮：工作项执行时适配器已离开 D0，由下一次回 D0 重新排

// 开电的一笔（RkgDispCalcPwrPdOnWrites 的输出）：写的 SYS_PD_CTRL 与要等成 0 的状态位。
typedef struct _RKG_DISP_PD_WRITE {
  uint32_t Domain;      // RKG_DISP_PD_DOMAIN_*：这一步动哪个域
  uint32_t Value;       // 这一笔 SYS_PD_CTRL 的整字
  uint32_t StatusBit;   // 要轮询的 SYS_STATUS0 位（1 = 已关）
} RKG_DISP_PD_WRITE, *PRKG_DISP_PD_WRITE;

// ---- dispout_calc.c 的函数原型 --------------------------------------------------------------------------------------
// 下面两行标记之间由 tools/gen-disp-calc-decls.py 按 dispout_calc.c 里非 static 函数的定义生成，不手改：改了定义的
// 签名或增删函数之后重跑脚本（--check 只核对）。这是这些原型唯一的一份，dispout_calc.c 自己也包含本头，定义与原型
// 不一致时编译报错。用途、取值与约束写在 dispout_calc.c 各定义之前。原型用到的类型来自下面几个纯头。
// 内核（_NTDDK_）总是展开这一段；主机侧的编译单元在包含本头之前定义 RKG_DISP_CALC_PROTOTYPES 才展开
// （dispout_calc.c 自己、test/hosttest_disp.c、test/hosttest_mpo.c）。test/hosttest_core.c 不定义它：那里的
// 呈现与翻页用例另有一组按本地结构写的原型副本，与这里的类型不同名。
#if defined(_NTDDK_) || defined(RKG_DISP_CALC_PROTOTYPES)
#include "dispout_ctm.h"     // RKG_DISP_CTM_* 的计划与表结构
#include "dispout_dp.h"      // 目标 2 的时序判据与丢弃原因码（RKG_DP_TIMING、RKG_DP_TIMING_*）
#include "dispout_edid.h"    // RKG_DISP_EDID_MODE、RKG_DISP_EDID_INFO
#include "dispout_hdptx.h"   // PHY 写入计划
#include "dispout_hdmiqp.h"  // 链路计划、AVI 参数
#include "dispout_hpd.h"     // 去抖与守护的结构
#include "dispout_mpo.h"     // 叠加窗口的写表结构
#include "rk3588gpu_uapi.h"  // 呈现 GPU 拷贝的登记载荷

// ---- 目标 2（DP）的线路格式位与视频端口的 dclk ----------------------------------------------------------------
// DP 的线路格式位按主线 dw_dp_bridge_atomic_get_output_bus_fmts 的规则逐格式判，与 HDMI 的
// RkgDispCalcWireFormat 不是一套：HDMI 按 TMDS 字符率与 HDMI PHY 的锁相环表判，DP 按每像素位数与链路带宽判，
// 视频端口按 dclk 判。判定次序（见 RkgDispCalcDpWireFormat）：
//   ① 位深不超过上限（开关 DeepColor 为 0 时上限 8；否则取 EDID 1.4 的数字输入位深，未定义时 8，声明的 6 位也按
//     8：本驱动只出 8 位与 10 位，6 位的面板收 8 位是常态，上限取 6 会让这条模式一位都报不出来）→
//   ② 编码在显示器的编码集合里（RGB 恒在；4:4:4、4:2:2 取 EDID 1.4 特性字节或 CTA 头；4:2:0 取 Y420CMDB 或 Y420VDB）→
//   ③ 4:2:0 要求对端支持 VSC SDP 的色度扩展（Dp->VscOk）且开关 SetTimings 非 0 →
//   ④ 只支持 4:2:0 的模式（VIC 在 Y420VDB）不报其它编码 →
//   ⑤ 带宽：像素时钟 × 每像素位数 ÷ 8 不超过通道数 × 速率 →
//   ⑥ 视频端口给得出 dclk 且 V0PLL 有频点。
// 本驱动只报 8 位与 10 位（参考的输出格式表也没有 12 位与 16 位）；开关 SetTimings 为 0 时只判 RGB 8 位；
// 开关 WireFormat 的 1、2、3 与 HDMI 同义（只留所选的一组编码，没有可选时仍报 RGB）。
// 链路带宽按不压缩的 8/10 位算，每像素位数取参考的输出格式表（dw-dp.c 的 output_fmts）：
// RGB 与 4:4:4 的 8 位 24、10 位 30；4:2:2 的 8 位 16、10 位 20；4:2:0 的 8 位 12、10 位 15。

// 一次线路格式判定的输入。PixelKhz、Vic、Info 是这条模式自己的；Lanes、MaxRateKhz 是本次可用的通道数与最高
// 链路速率（连接器 DpLanes 与 DPCD MAX_LANE_COUNT 的较小值、HBR3 与 DPCD MAX_LINK_RATE 的较小值）；其余是
// 开关与对端能力。Lanes 或 MaxRateKhz 为 0（DPCD 还没读到）时一位也报不出来。
typedef struct _RKG_DISP_DP_WIRE_IN {
  uint32_t                  PixelKhz;     // 这条模式的像素时钟（kHz）
  uint32_t                  Vic;          // 这条模式的 CTA VIC；0 = 仅来自 DTD
  uint32_t                  Lanes;        // 可用通道数
  uint32_t                  MaxRateKhz;   // 最高链路速率（kHz）
  uint32_t                  VscOk;        // 1 = 对端支持 VSC SDP 的色度扩展（DPCD 0x2210 bit3）
  uint32_t                  DeepColor;    // 开关 DeepColor 的原值
  uint32_t                  WireFormat;   // 开关 WireFormat 的原值（0 自动，1/2/3 只留一种编码）
  uint32_t                  SetTimings;   // 开关 SetTimings 的原值（0 时只判 RGB 8 位）
  const RKG_DISP_EDID_INFO *Info;         // 这个目标的 EDID 能力；空 = 没有 EDID（只报 RGB 8 位）
} RKG_DISP_DP_WIRE_IN, *PRKG_DISP_DP_WIRE_IN;

// 视频端口的 dclk 与两个分频（照 rockchip_vop2_reg.c 的 rk3588_calc_cru_cfg 的 DP 分支，按 Hz 算）：
// dclk_out = 像素时钟 ÷ 4（4:2:0 ÷ 8），dclk 取 dclk_out 的 4、2、1 倍中不超过 600 MHz 的最大者，core 分频 =
// dclk ÷（像素时钟 ÷ 4）、out 分频 = dclk ÷ dclk_out，两个分频都是 2 的幂，回它们的 log2（写进 DSP_CLK_CTRL 的
// [1:0] 与 [3:2]）。*DclkKhz 是 dclk（kHz，按参考的取整方式截断）。像素时钟为 0、dclk 高过 600 MHz 或 core 分频
// 不足 1（像素时钟超过 2.4 GHz，参考同样算不出来）时返回 0，三个出参不动。
uint32_t RkgDispCalcDpDclk(uint32_t PixelKhz, uint32_t Encoding, uint32_t *DclkKhz, uint32_t *CoreDivLog2,
                           uint32_t *OutDivLog2);

// 这条模式报给系统的线路格式位（纯函数，任意 IRQL）。返回值与 RkgDispCalcWireFormat 同一排法（Preference 两位为 0），
// In 为空时返回 0。判定次序见上面那一节。定义在 dispout_calc.c；调用方是 dispout_vidpn.c 的目标模式集、模式表日志
// 与 dispout_calc.c 的 DP 判据。
uint32_t RkgDispCalcDpWireFormat(const RKG_DISP_DP_WIRE_IN *In);

// 目标 2（DP）换模式与点亮的步号：失败行写出失败的那一步，编号与 docs/usbc-dp/output/target/design.md 的"换模式与点亮"
// 一节相同——1 关视频流、2 时钟、3 VP0 的时序与接口位、4 窗口、5 退出待机与提交、6 链路训练与视频流。
#define RKG_DISP_DPSET_STEP_NONE          0u
#define RKG_DISP_DPSET_STEP_STREAM        1u
#define RKG_DISP_DPSET_STEP_CLOCK         2u
#define RKG_DISP_DPSET_STEP_VP            3u
#define RKG_DISP_DPSET_STEP_WINDOW        4u
#define RKG_DISP_DPSET_STEP_COMMIT        5u
#define RKG_DISP_DPSET_STEP_TRAIN         6u
// 7 是排在 1 与 2 之间的 CLUSTER0 搬口（点亮六步之外的 1b：给 VP0 的归属没搬成就不点亮），失败行的步号写 7，
// 阶段号因此是 0x10 + 7 = 0x17，与六步的 0x11～0x16 不重复。
#define RKG_DISP_DPSET_STEP_CL0           7u
// 换模式失败时的收尾结论：Step 原样带返回失败的那一步（RKG_DISP_DPSET_STEP_*），Connected 恒为 0，调用方据它清连接态
// 并报告断开。DP0 的使能位由调用方按掩码写清，不由这里给出整字。
typedef struct _RKG_DISP_DPSET_FAIL {
  uint32_t Step;
  uint32_t Connected;
} RKG_DISP_DPSET_FAIL, *PRKG_DISP_DPSET_FAIL;

// 目标 2（DP）在不在已提交拓扑：CLUSTER0 归 VP0 还是归第二个口按它选，见
// docs/display/mpo/layer-pool/design.md 的"CLUSTER0 的归属"一节。只看提交拓扑留下的三个量：开关 DpPort、报给系统的
// 目标位图 PortMask、最后一次提交给目标 2 钉的源 Tgt[RKG_DISP_TGT_DP].Feed（RKG_DISP_FEED_NONE = 没有路径）。
// 不取 DpAppliedValid：那是"上一次点亮已生效"的记录，不是拓扑——显示器拔出与整卡复位的拆除都会清它而拓扑不变
// （RkgDispCommitVidPnBody 判"目标 2 不在新拓扑"用的也是 Feed），按它判会在复位的写回里把两笔算成另一个方向。
// 系统的状态码（0xC01E0339 一类）不在这里判，见 RkgDispCalcCommitSource。纯函数：任意 IRQL，不读硬件。
#define RKG_DISP_TGT2_NONE        0u   // 不在：开关 DpPort 为 0（目标 2 永不进拓扑）
#define RKG_DISP_TGT2_NOT_REPORT  1u   // 不在：PortMask 没有 bit2，目标 2 没有报给系统
#define RKG_DISP_TGT2_NO_PATH     2u   // 不在：没有源接在目标 2 上（没有路径）
#define RKG_DISP_TGT2_IN          3u   // 在已提交拓扑

typedef struct _RKG_DISP_TGT2_TOPO_IN {
  uint32_t DpPort;      // 注册表开关 DpPort 的原值
  uint32_t PortMask;    // 本驱动报给系统的目标位图（RKG_DISP.PortMask）
  uint32_t Feed;        // RKG_DISP.Tgt[RKG_DISP_TGT_DP].Feed
} RKG_DISP_TGT2_TOPO_IN, *PRKG_DISP_TGT2_TOPO_IN;

// 蓝屏锁存的目的地（纯函数在 dispout_calc.c 的"蓝屏画面的地址换算与裁剪"一节；单测 D12）。
// Windows 一次只对一个 target 调 SystemDisplayEnable，其余仍在出画面的目标也要写同一份停机画面；三个目标全亮时
// 是主目的地加两路。入参逐目标给：Main = 可以当主目的地（系统这次指定的那个），Other = 在出画面、可以当其余的一路
// （目标 1 还要求已点亮，目标 2 要已点亮），Src = 为它提供画面的源号（RKG_DISP_FEED_NONE = 没有路径）。出参里主目的地在最前，
// 其余按目标号升序。目标 2（DP）点亮时它在出画面。
#define RKG_DISP_BS_DEST_MAX  RKG_DISP_TGT_COUNT

typedef struct _RKG_DISP_BS_TGT {
  uint32_t Main;
  uint32_t Other;
  uint32_t Src;
} RKG_DISP_BS_TGT, *PRKG_DISP_BS_TGT;

typedef struct _RKG_DISP_BS_PICK {
  uint32_t Count;                          // 1～RKG_DISP_BS_DEST_MAX
  uint32_t Tgt[RKG_DISP_BS_DEST_MAX];
  uint32_t Src[RKG_DISP_BS_DEST_MAX];
} RKG_DISP_BS_PICK, *PRKG_DISP_BS_PICK;

// 蓝屏缓冲的大小：所有口扫同一块事先映射的缓冲，长度按各目标模式的 宽 × 4 × 高
// 取最大、按 4 KiB 页向上取整。缓冲放在自管区的固定 IOVA 0x0100_0000 起，最多 48 MiB（vopmmu.h 的
// RKG_VOPMMU_BS_MAX），更大时拒绝。
typedef struct _RKG_DISP_BS_MODE {
  uint32_t Width;
  uint32_t Height;
} RKG_DISP_BS_MODE, *PRKG_DISP_BS_MODE;

// 每口的蓝屏写表（同节第 2 步）：窗口宽高取该口模式与锁存值的较小者，行距是锁存宽 × 4，MST 是缓冲的 IOVA，
// 格式恒为 A8R8G8B8（Write 按 32 位像素逐行复制）。
typedef struct _RKG_DISP_BS_PLAN {
  uint32_t Width;
  uint32_t Height;
  uint32_t Pitch;
  uint32_t Format;
  uint64_t Mst;
} RKG_DISP_BS_PLAN, *PRKG_DISP_BS_PLAN;

// 推荐的功能 VidPn 里的一条路径（RkgDispCalcRecommendPaths 的输出）。重要性取 D3DKMDT_VIDPN_PRESENT_PATH_IMPORTANCE
// 的值：PRIMARY 1、SECONDARY 2、TERTIARY 3 [SDK: d3dkmdt.h D3DKMDT_VIDPN_PRESENT_PATH_IMPORTANCE]。纯函数不包含 SDK 头，所以这里给出取值。
#define RKG_DISP_REC_PRIMARY    1u
#define RKG_DISP_REC_SECONDARY  2u
#define RKG_DISP_REC_TERTIARY   3u

typedef struct _RKG_DISP_REC_PATH {
  uint32_t Source;
  uint32_t Target;
  uint32_t Importance;
} RKG_DISP_REC_PATH, *PRKG_DISP_REC_PATH;

// <<< gen-disp-calc-decls begin >>>
uint32_t RkgDispCalcIntEnable(uint32_t Bits);
uint32_t RkgDispCalcIntClear(uint32_t Bits);
uint32_t RkgDispCalcIntMask(uint32_t Bits);
uint32_t RkgDispCalcVpIntOff(uint32_t Vp, uint32_t Reg);
uint32_t RkgDispCalcSysIrqClaim(uint32_t Sys0, uint32_t Sys1);
uint32_t RkgDispCalcContextWanted(uint32_t GpuDisplay, uint32_t Vop2Irq);
uint32_t RkgDispCalcIrqSetup(uint32_t HasContext, uint32_t Vop2Mapped);
uint32_t RkgDispCalcIrqInitEnable(uint32_t Prev);
uint32_t RkgDispCalcIrqRearmPorts(uint32_t Mirror);
uint32_t RkgDispCalcIrqPortAct(uint32_t Prev, uint32_t New, uint32_t Port);
uint32_t RkgDispCalcVsyncTargets(uint32_t TargetMask, uint32_t *Out, uint32_t Max);
uint32_t RkgDispCalcFlipTargets(uint32_t TargetMask);
uint32_t RkgDispCalcFlipWriteTargets(uint32_t TargetMask, uint32_t Ready);
uint32_t RkgDispCalcFlipConfirmed(uint32_t Needed, int32_t Tag, int32_t Commit, int32_t Latch0, int32_t Latch1);
uint32_t RkgDispCalcVsyncOffTargets(uint32_t PowerOffMask, uint32_t Mask0, uint32_t Mask1, uint32_t Ready);
uint32_t RkgDispCalcSourceCount(uint32_t PortMask, uint32_t FwScanUsable);
uint32_t RkgDispCalcSourceRange(uint32_t PortMask, uint32_t FwScanUsable, uint32_t SourceId, uint32_t *First,
                                uint32_t *Count);
uint32_t RkgDispCalcChildTable(uint32_t PortMask, RKG_DISP_CHILD_DESC *Out, uint32_t Max);
uint32_t RkgDispCalcConnDescSeq(uint32_t Offset, uint32_t CurSeq, uint32_t *Saved);
uint32_t RkgDispCalcChildUidValid(uint32_t PortMask, uint32_t Uid);
uint32_t RkgDispCalcTgtIsHdmiPort(uint32_t Tgt);
uint32_t RkgDispCalcDpTargetState(uint32_t PortMask, uint32_t Connected);
const char *RkgDispCalcDpTargetStateName(uint32_t State);
uint32_t RkgDispCalcPathAllowed(uint32_t Source, uint32_t Target);
uint32_t RkgDispCalcTopologyValid(const RKG_DISP_PATH_PAIR *Paths, uint32_t Count);
uint32_t RkgDispCalcRecommendPaths(uint32_t PortMask, uint32_t ConnectedMask, RKG_DISP_REC_PATH *Out, uint32_t Max);
uint32_t RkgDispCalcCloneDpModeSame(const RKG_DISP_PATH_PAIR *Paths, const RKG_DISP_SIGNAL_KEY *Keys, uint32_t Count,
                                    uint32_t *BadA, uint32_t *BadB);
uint32_t RkgDispCalcCommitSource(uint32_t Status, uint64_t NumPaths);
uint32_t RkgDispCalcMaskFeeds(const uint32_t *Masks, uint32_t SrcCount, uint32_t *Feed, uint32_t Max);
uint32_t RkgDispCalcPrimaryTarget(const uint32_t *Imp, const uint32_t *Tgt, uint32_t Count);
uint32_t RkgDispCalcModeValid(const RKG_DISP_MODE_DESC *Mode);
uint32_t RkgDispCalcModeTable(const RKG_DISP_MODE_DESC *Modes, uint32_t Count, RKG_DISP_MODE_DESC *Out, uint32_t Max);
uint32_t RkgDispCalcPrimaryPitch(uint32_t Width);
void RkgDispCalcModeFallback(RKG_DISP_MODE_DESC *Out);
uint32_t RkgDispCalcDeskMstOff(uint32_t Port, uint32_t DeskWin);
uint32_t RkgDispCalcBindWindow(uint32_t Port, uint32_t Requested, uint32_t DeskWin);
uint32_t RkgDispCalcBaseWriteTableLayout(uint32_t Port, uint32_t DeskWin, uint32_t Layout, uint64_t Pa,
                                         RKG_DISP_BASE_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcBaseWriteTable(uint32_t Port, uint32_t DeskWin, uint64_t Pa, RKG_DISP_BASE_WRITE *Out,
                                   uint32_t Max);
uint32_t RkgDispCalcDeskWriteWhy(uint32_t Port, uint32_t DeskWin, uint32_t Layout, uint64_t Pa,
                                 RKG_DISP_WRITE_WHY *Why);
uint32_t RkgDispCalcBaseRead(const RKG_DISP_MMIO *Mmio, void *Ctx, uint32_t Port, uint32_t DeskWin, uint32_t *CfgDone);
uint32_t RkgDispCalcVop2CacheSlot(uint32_t Off);
uint64_t RkgDispCalcVop2CacheEntry(uint32_t Val);
uint32_t RkgDispCalcVop2CacheHit(uint64_t Entry, uint32_t *Val);
uint32_t RkgDispCalcVop2Masked(uint32_t Cur, uint32_t Mask, uint32_t Val);
uint32_t RkgDispCalcScanAddrUsable(uint64_t Pa);
// [Pa, Pa+Bytes) 与 [Base, Base+Len) 有任意字节重叠时回 1（Bytes 或 Len 为 0 回 0；区间按半开）。用于判候选扫描
// 地址是不是落在 Windows 管的物理内存里：ESMART2 的 MST 在 VP2 待机热重载后可能是旧 VOP 光圈的 IOVA，按它映射
// 再清零会踩到未锁定的系统页（BUGCHECK 0x1A 的 0x1233/0x40001）。比较不用加法，避免 64 位溢出。
uint32_t RkgDispCalcPaRangeOverlaps(uint64_t Pa, uint64_t Bytes, uint64_t Base, uint64_t Len);
uint64_t RkgDispCalcFlipSpan(uint32_t Width, uint32_t Height, uint32_t Pitch);
uint32_t RkgDispCalcAfbcPitch(uint32_t Width);
uint64_t RkgDispCalcAfbcTotal(uint32_t Width, uint32_t Height);
uint64_t RkgDispCalcFlipSpanLayout(uint32_t Width, uint32_t Height, uint32_t Pitch, uint32_t Layout);
uint32_t RkgDispCalcApCheck(const RKG_DISP_AP_CHK *In, uint32_t *Form);
uint32_t RkgDispCalcFlipSeg(uint32_t Ready);
uint32_t RkgDispCalcFlipRefuse(const RKG_DISP_FLIP_REFUSE_IN *In, RKG_DISP_FLIP_REFUSE *Out);
uint32_t RkgDispCalcFlipBranch(const RKG_DISP_FLIP_BRANCH_IN *In, RKG_DISP_FLIP_BRANCH *Out);
uint32_t RkgDispCalcFlipInject(uint32_t Switch, uint32_t Path, uint32_t Shadow, uint32_t Issued, uint32_t Done);
uint32_t RkgDispCalcFlipInjectSlow(uint32_t Switch, uint32_t OldUsable, uint32_t Done);
uint32_t RkgDispCalcFlipRefuseApply(const RKG_DISP_FLIP_REFUSE *Plan, int32_t CommitSeq, RKG_DISP_FLIP_RECORD *Rec);
uint32_t RkgDispCalcFlipAcceptPlan(uint64_t Pa, uint64_t PresentId, uint32_t Targets, RKG_DISP_FLIP_REFUSE *Plan);
const char *RkgDispCalcFlipWroteName(uint32_t Wrote);
const char *RkgDispCalcFlipRefuseName(uint32_t Report);
uint32_t RkgDispCalcVtTotal(uint32_t VtTotalVsEnd);
uint32_t RkgDispCalcScanActive(uint32_t VactStEnd, uint32_t Interlaced);
uint32_t RkgDispCalcScanActiveStart(uint32_t VactStEnd);
uint32_t RkgDispCalcScanTarget(uint32_t Target, uint32_t Reported, uint32_t Port0TakenOver, uint32_t Port1Lit,
                               uint32_t DpLit);
uint32_t RkgDispCalcScanLine(const RKG_DISP_SCAN_DESC *Scan, uint32_t ActiveStart, uint32_t *ScanLine,
                             uint32_t *InVerticalBlank);
// 行计数换算的一次输入（逐行与隔行共用）：计数 0 是帧首（场同步起点），有效区从 ActiveStart 起，不是从 0 起。
// 隔行时第二场的有效区从 Field1Start 起、共 FieldLines 行；FieldLines = 0 表示逐行（只有一个有效区）。
typedef struct _RKG_DISP_SCAN_VCNT_VIEW {
  uint32_t TotalLines;   // 一帧的总行数（含消隐），VP 的 DSP_VTOTAL_VS_END 高半字
  uint32_t ActiveStart;  // 第一个有效区的起始行计数，DSP_VACT_ST_END 高半字
  uint32_t ActiveLines;  // 一帧的有效行数（隔行时是两场之和）
  uint32_t FieldLines;   // 一场的有效行数（隔行）；0 = 逐行
  uint32_t Field1Start;  // 第二场有效区的起始行计数，DSP_VACT_ST_END_F1 高半字（隔行）；0 = 逐行
} RKG_DISP_SCAN_VCNT_VIEW, *PRKG_DISP_SCAN_VCNT_VIEW;
uint32_t RkgDispCalcScanLineVcnt(const RKG_DISP_SCAN_VCNT_VIEW *View, uint32_t Vcnt, uint32_t *ScanLine,
                                 uint32_t *InVerticalBlank);
// 成功查询那一行的限频间隔（毫秒）：同一个目标每这么久最多记一行。按时间而不是按调用进程限频——这个 DDI 不在调用方
// （探针、播放器、桌面）的进程上下文里进来，Pid 换不动，按进程记会让判据所在那一步的内核日志窗口里永远没有这一行
// （三次上板同一原因）。间隔要短于探针那一步的取样时长（kmtprobe scanline 取 12000 次约 3 秒），窗口里必有一行；
// 也不短到逐条查询都写（1080p60 每帧 16.7 ms，逐条写每秒 60 行）。
#define RKG_DISP_SCAN_LOG_GAP_MS 2000u
uint32_t RkgDispCalcScanLogDue(uint64_t Last100ns, uint64_t Now100ns);
uint32_t RkgDispCalcMpoCheck(uint32_t Source, uint32_t PlaneCount, uint32_t LayerIndex, uint32_t Enabled);
uint32_t RkgDispCalcMpo3Check(uint32_t Source, uint32_t PlaneCount, uint32_t PlaneNull, uint32_t LayerIndex,
                              uint32_t Enabled, uint32_t ContextCount, uint32_t ContextNull);
uint32_t RkgDispCalcVsyncKind(uint32_t CapsOn, uint64_t ScanPresentId, uint64_t PendingPa, uint64_t PendingPresentId);
uint32_t RkgDispCalcVsyncKindEx(uint32_t CapsOn, uint64_t ScanPresentId, uint64_t PendingPa, uint64_t PendingPresentId,
                                uint32_t HwfqDeclared, uint32_t HwfqLogBuf);
uint32_t RkgDispCalcMpoProbeExit(uint32_t Mpo, uint32_t TimeoutResets, uint32_t Exited);
uint32_t RkgDispCalcSegFlags(uint32_t BaseFlags, uint32_t GpuDisplay);
uint32_t RkgDispCalcDirectFlipMode(const RKG_DISP_MODE_DESC *Mode);
uint32_t RkgDispCalcRefreshHz(uint64_t Period100ns);
void RkgDispCalcSignalFallback(uint32_t *HTotal, uint32_t *VTotal, uint32_t *HActive, uint32_t *VActive,
                               uint32_t *VSyncHz, uint32_t *HSyncHz, uint32_t *PixelRateHz, uint32_t *Interlaced);
uint32_t RkgDispCalcSignalFromTiming(uint32_t HTotalHsEnd, uint32_t HactStEnd, uint32_t VTotalVsEnd, uint32_t VactStEnd,
                                     uint32_t DspCtrl, uint32_t RefreshHz, uint32_t *HTotal, uint32_t *VTotal,
                                     uint32_t *HActive, uint32_t *VActive, uint32_t *VSyncHz, uint32_t *HSyncHz,
                                     uint32_t *PixelRateHz, uint32_t *Interlaced);
uint32_t RkgDispCalcOptHasWord(const uint16_t *Opts, uint32_t Chars, const char *Word);
uint32_t RkgDispCalcSwitchAtLoad(const uint16_t *Opts, uint32_t Chars, const char *Marker, uint32_t RegGpuDisplay,
                                 uint32_t *FromBoot);
uint32_t RkgDispCalcPresentClass(uint32_t Flags);
uint32_t RkgDispCalcBltRect(const RKG_DISP_BLT_RECT *Src, const RKG_DISP_BLT_RECT *Dst, uint32_t SrcWidth,
                            uint32_t SrcHeight, uint32_t DstWidth, uint32_t DstHeight, RKG_DISP_BLT_RECT *Clip);
uint32_t RkgDispCalcBltRow(uint32_t *Dst, const uint32_t *Src, uint32_t WidthPixels);
uint64_t RkgDispCalcFillRect(uint32_t *Dst, uint32_t DstPitchBytes, uint32_t WidthPixels, uint32_t Height,
                             uint32_t Color);
uint32_t RkgDispCalcBltItems(uint32_t Blt, uint32_t NumSrc, uint32_t NumDst);
uint32_t RkgDispCalcBltSysMapPage(uint64_t Pa, uint64_t PageSize, uint64_t OaLimit, uint32_t InRam);
uint32_t RkgDispCalcBltSysMapPageMoved(uint64_t Walked, uint64_t Now, uint64_t PageSize);
// 表面布局能否按线性写：Layout 取分配记录的 RKG_ALLOC.Layout（RKG_DISP_LAYOUT_*）。只有线性返回 RKG_DISP_PBLT_OK；
// AFBC 与认不出的值返回 RKG_DISP_PBLT_E_TILED——认不出的布局不能当线性写。Blt 与 GPU 拷贝两条路线共用。
uint32_t RkgDispCalcBltLayoutOk(uint32_t Layout);
uint32_t RkgDispCalcBsClip(uint32_t SrcWidth, uint32_t SrcHeight, uint32_t SrcStride, uint32_t PosX, uint32_t PosY,
                           uint32_t DstWidth, uint32_t DstHeight, uint32_t DstPitch, uint32_t *CopyX, uint32_t *CopyY,
                           uint32_t *CopyW, uint32_t *CopyH);
uint32_t RkgDispCalcBsPick(uint32_t Target, const RKG_DISP_BS_TGT *Tgt, RKG_DISP_BS_PICK *Out);
uint32_t RkgDispCalcBsBufSize(const RKG_DISP_BS_MODE *Modes, uint32_t Count, uint32_t *Bytes, uint32_t *Pages);
uint32_t RkgDispCalcBsPlan(uint32_t LatchWidth, uint32_t LatchHeight, uint32_t PortWidth, uint32_t PortHeight,
                           RKG_DISP_BS_PLAN *Out);
uint32_t RkgDispCalcVpPortParam(uint32_t Port, RKG_DISP_VP_PORT_PARAM *Out);
uint32_t RkgDispCalcBgOvlDly(uint32_t PortMux, uint32_t NrMixers);
uint32_t RkgDispCalcBgDly(uint32_t PreScanMaxDly, uint32_t BgOvlDly);
uint32_t RkgDispCalcPreScanHtiming(uint32_t BgDly, uint32_t HDisplay, uint32_t HSyncLen);
uint32_t RkgDispCalcPostRegion(const RKG_DISP_EDID_MODE *Mode, uint32_t *PostHact, uint32_t *PostVact,
                               uint32_t *PostVactF1);
uint32_t RkgDispCalcLineFlag(uint32_t PostVact, uint32_t PostVactF1);
uint32_t RkgDispCalcVpTiming(uint32_t Port, const RKG_DISP_EDID_MODE *Mode, uint32_t BgOvlDly, RKG_DISP_BASE_WRITE *Out,
                             uint32_t Max, uint32_t *BgDly, uint32_t *Polarity);
uint32_t RkgDispCalcDpVpTiming(const RKG_DISP_EDID_MODE *Mode, uint32_t BgOvlDly, RKG_DISP_BASE_WRITE *Out,
                               uint32_t Max, uint32_t *BgDly, uint32_t *Polarity);
uint32_t RkgDispCalcDpIfEn(uint32_t IfEn, uint32_t On);
uint32_t RkgDispCalcFwDpIfClear(uint32_t DspIfEn, uint32_t *IfEn, uint32_t *CfgDone);
uint32_t RkgDispCalcDpIfPol(uint32_t IfPol, uint32_t HSyncPositive, uint32_t VSyncPositive);
uint32_t RkgDispCalcDpPostWrites(const RKG_DISP_EDID_MODE *Mode, uint32_t BgDly, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
void RkgDispCalcDpSetFailure(uint32_t Step, RKG_DISP_DPSET_FAIL *Out);
uint32_t RkgDispCalcPathRotation(uint32_t Rotation, uint32_t *Degrees);
uint32_t RkgDispCalcRotationPinned(uint32_t Rotation);
uint32_t RkgDispCalcCloneRotCheck(uint32_t RotA, uint32_t RotB);
uint32_t RkgDispCalcCloneRotSupport(uint32_t PartnerRot);
uint32_t RkgDispCalcRotateSize(uint32_t Width, uint32_t Height, uint32_t Degrees, uint32_t *OutWidth,
                               uint32_t *OutHeight);
uint32_t RkgDispCalcRotationCheck(uint32_t Rotation, uint32_t SrcWidth, uint32_t SrcHeight, uint32_t TgtWidth,
                                  uint32_t TgtHeight);
uint32_t RkgDispCalcPathFieldCheck(uint32_t GammaType, uint32_t Scaling, uint32_t Rotation, uint32_t ColorBasis,
                                   uint32_t Matrix, uint32_t *Degrees);
uint32_t RkgDispCalcLayerWindow(uint32_t Window, RKG_DISP_LAYER_WIN *Out);
uint32_t RkgDispCalcClusterWinOfOff(uint32_t Off, uint32_t *Window);
uint32_t RkgDispCalcLayerPortMux(uint32_t PortSel, uint32_t Port);
uint32_t RkgDispCalcOvlCtrlLayerSel(uint32_t OvlCtrl, uint32_t Vp);
uint32_t RkgDispCalcVpSlots(uint32_t PortSel, uint32_t Vp, uint32_t *First, uint32_t *Last);
uint32_t RkgDispCalcLayerSlotRange(uint32_t PortSel, uint32_t Port, uint32_t *FirstSlot, uint32_t *LastSlot);
uint32_t RkgDispCalcLayerFindSlot(uint32_t LayerSel, uint32_t FirstSlot, uint32_t LastSlot, uint32_t LayerSelId,
                                  uint32_t *Slot);
uint32_t RkgDispCalcLayerOwner(uint32_t PortSel, uint32_t PortOffset);
// 一个图层窗口按 OVL_PORT_SEL 归属哪个视频端口：按窗口表取它的归属字段序号（PortOffset）再取字段。窗口不认识时回
// RKG_DISP_LAYER_OWNER_NONE。
#define RKG_DISP_LAYER_OWNER_NONE 4u
uint32_t RkgDispCalcLayerWinOwner(uint32_t PortSel, uint32_t Window);
uint32_t RkgDispCalcCluster0MovePlan(const RKG_DISP_CL0_IN *In, RKG_DISP_CL0_PLAN *Out);
const char *RkgDispCalcCluster0MoveName(uint32_t Result);
uint32_t RkgDispCalcTarget2Topology(const RKG_DISP_TGT2_TOPO_IN *In);
const char *RkgDispCalcTarget2TopologyName(uint32_t Result);
uint32_t RkgDispCalcLayerPlan(const RKG_DISP_LAYER_BIND *Bind, RKG_DISP_LAYER_PLAN *Out);
uint32_t RkgDispCalcScaleFactor(uint32_t Mode, uint32_t Src, uint32_t Dst);
uint32_t RkgDispCalcMpoPathMap(const RKG_DISP_MPO_PATH_IN *In, RKG_DISP_MPO_PATH_OUT *Out);
const char *RkgDispCalcMpoPathName(uint32_t Result);
uint32_t RkgDispCalcMpoCloneReject(uint32_t TargetMask, uint32_t Overlay);
const char *RkgDispCalcMpoCloneTargetsName(uint32_t TargetMask);
uint32_t RkgDispCalcMpoDpOnlySource(uint32_t Source, uint32_t TargetMask);
uint32_t RkgDispCalcMpoDpTargetReject(uint32_t Source, uint32_t TargetMask, uint32_t SrcPlanes, uint32_t LayerIndex);
const char *RkgDispCalcMpoDpTargetRejectWhy(uint32_t Result);
uint32_t RkgDispCalcMpoDpPrimaryCheck(uint32_t Source, uint32_t ModeWidth, uint32_t ModeHeight,
                                      uint32_t OutputColorSpace, const RKG_DISP_MPO_PLANE_IN *P,
                                      RKG_DISP_MPO_CHECK3 *Out);
uint32_t RkgDispCalcScalePlan(uint32_t WinClass, uint32_t Scaling, uint32_t SrcW, uint32_t SrcH, uint32_t DstW,
                              uint32_t DstH, RKG_DISP_SCALE_PLAN *Out);
const char *RkgDispCalcScaleName(uint32_t Result);
uint32_t RkgDispCalcScalingPinned(uint32_t Scaling);
uint32_t RkgDispCalcPathPairOk(uint32_t WinClass, uint32_t Scaling, uint32_t SrcW, uint32_t SrcH, uint32_t DstW,
                               uint32_t DstH);
uint32_t RkgDispCalcPathSideFits(uint32_t WinClass, uint32_t Scaling, uint32_t IsSource, uint32_t W, uint32_t H,
                                 const RKG_DISP_MODE_DESC *Other, uint32_t OtherCount, uint32_t PinW, uint32_t PinH);
uint32_t RkgDispCalcPathFilter(uint32_t WinClass, uint32_t Scaling, uint32_t IsSource, const RKG_DISP_MODE_DESC *In,
                               uint32_t Count, const RKG_DISP_MODE_DESC *Other, uint32_t OtherCount, uint32_t PinW,
                               uint32_t PinH, RKG_DISP_MODE_DESC *Out, uint32_t *KeepIdx, uint32_t Max);
uint32_t RkgDispCalcScaleSupportSets(uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, const RKG_DISP_MODE_DESC *Src,
                                     uint32_t SrcCount, uint32_t DstW, uint32_t DstH, const RKG_DISP_MODE_DESC *Dst,
                                     uint32_t DstCount);
uint32_t RkgDispCalcCloneSrcBound(const RKG_DISP_MODE_DESC *T0, uint32_t N0, const RKG_DISP_MODE_DESC *T1, uint32_t N1,
                                  uint32_t *W, uint32_t *H);
uint32_t RkgDispCalcCloneSrcModesPinned(const RKG_DISP_MODE_DESC *T0, uint32_t N0, const RKG_DISP_MODE_DESC *T1,
                                        uint32_t N1, uint32_t WinClass0, uint32_t WinClass1, uint32_t Scaling0,
                                        uint32_t Scaling1, uint32_t Pin0W, uint32_t Pin0H, uint32_t Pin1W,
                                        uint32_t Pin1H, RKG_DISP_MODE_DESC *Out, uint32_t Max,
                                        RKG_DISP_CLONE_SRC_DROP *Drop, uint32_t DropMax, uint32_t *DropCount);
uint32_t RkgDispCalcScaleWinClass(uint32_t Window);
uint32_t RkgDispCalcPathScale(uint32_t Scaling, uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, uint32_t DstW,
                              uint32_t DstH, RKG_DISP_SCALE_PLAN *Plan, uint32_t *UseScaling);
const char *RkgDispCalcPathScaleName(uint32_t Result);
void RkgDispCalcGeomIdentity(uint32_t SrcW, uint32_t SrcH, uint32_t Pitch, RKG_DISP_WIN_GEOM *Geom);
uint32_t RkgDispCalcPort0Geom(uint32_t WinClass, uint32_t Scaling, uint32_t SrcW, uint32_t SrcH, uint32_t Pitch,
                              uint32_t DstW, uint32_t DstH, RKG_DISP_WIN_GEOM *Geom);
uint32_t RkgDispCalcScaleGeomFits(uint32_t WinClass, const RKG_DISP_WIN_GEOM *Geom);
uint32_t RkgDispCalcPort0ChangeKind(uint32_t TimingSame, uint32_t WindowSame);
uint32_t RkgDispCalcPort0GeomSame(const RKG_DISP_WIN_GEOM *A, const RKG_DISP_WIN_GEOM *B);
uint32_t RkgDispCalcPort0Change(uint32_t TimingSame, uint32_t OldSource, uint32_t OldGeomValid,
                                const RKG_DISP_WIN_GEOM *OldGeom, uint32_t NewSource, const RKG_DISP_WIN_GEOM *NewGeom,
                                uint32_t *Why);
const char *RkgDispCalcPort0ChangeWhyName(uint32_t Why);
uint32_t RkgDispCalcLayerGeomPitch(const RKG_DISP_EDID_MODE *Mode, uint32_t BufPitch, uint32_t *Width, uint32_t *Height,
                                   uint32_t *Pitch, uint32_t *HsyncLen, uint32_t *Span);
uint32_t RkgDispCalcLayerGeom(const RKG_DISP_WIN_GEOM *Geom, uint32_t *Span);
uint32_t RkgDispCalcLayerWindowWrites(uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom,
                                      RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcLayerWindowWritesFilter(uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom,
                                            uint32_t FilterX, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcLayerBgMix(uint32_t OldMix, uint32_t BgDly);
uint32_t RkgDispCalcPort1Modes(const RKG_DISP_EDID_MODE *In, const uint32_t *PllOk, uint32_t Count,
                               const RKG_DISP_EDID_MODE *Fallback, RKG_DISP_EDID_MODE *Out, uint32_t Max);
uint32_t RkgDispCalcModeSame(const RKG_DISP_EDID_MODE *A, const RKG_DISP_EDID_MODE *B);
uint32_t RkgDispCalcModeHz(const RKG_DISP_EDID_MODE *Mode);
uint32_t RkgDispCalcPort0Table(const RKG_DISP_EDID_MODE *In, const uint32_t *PllOk, uint32_t Count,
                               const RKG_DISP_EDID_MODE *FwMode, RKG_DISP_EDID_MODE *Out, uint32_t Max);
uint64_t RkgDispCalcPort0TableSig(uint32_t Count, uint32_t Usable, uint32_t FirstWidth, uint32_t FirstHeight,
                                  uint32_t FirstClock, uint32_t LinkMaxKhz, uint32_t FwFirst);
uint64_t RkgDispCalcDpTableSig(uint32_t Count, uint32_t Parsed, uint32_t FirstWidth, uint32_t FirstHeight,
                               uint32_t FirstClock, uint32_t Lanes, uint32_t RateKhz);
// 扫描顺序的取值，与 D3DDDI_VSSLO_* 同值（纯函数文件不包含 WDK 头）。只收逐行与隔行上场优先两档；
// 0（未初始化）、3（隔行下场优先）与其余值没有可写的时序，提交时拒绝，见 RkgDispCalcScanOrderOk。
#define RKG_DISP_SCAN_PROGRESSIVE   1u
#define RKG_DISP_SCAN_ILACE_UPPER   2u

// 一条 EDID 模式报告给系统的整组值（D3DKMDT_VIDEO_SIGNAL_INFO 里驱动填的几项）。纵向两值与 VOP2 的时序一样是
// 整帧值；隔行模式的 VSyncFreq 是场频（RkgDispCalcModeMilliHz），ScanLineOrdering 按上面的两个取值。
typedef struct _RKG_DISP_REPORT_SIGNAL {
    uint32_t HActive;             // ActiveSize.cx
    uint32_t VActive;             // ActiveSize.cy
    uint32_t HTotal;              // TotalSize.cx
    uint32_t VTotal;              // TotalSize.cy
    uint32_t VSyncNum;            // VSyncFreq.Numerator（隔行是场频的毫赫数）
    uint32_t VSyncDen;            // VSyncFreq.Denominator（隔行为 1000）
    uint32_t HSyncHz;             // HSyncFreq（分母 1）
    uint32_t PixelRateHz;         // PixelRate
    uint32_t ScanLineOrdering;    // RKG_DISP_SCAN_*
} RKG_DISP_REPORT_SIGNAL, *PRKG_DISP_REPORT_SIGNAL;

uint32_t RkgDispCalcSignalFromMode(const RKG_DISP_EDID_MODE *Mode, RKG_DISP_SIGNAL_KEY *Out);
uint32_t RkgDispCalcRefreshSame(uint32_t NumA, uint32_t DenA, uint32_t NumB, uint32_t DenB);
uint32_t RkgDispCalcSignalSame(const RKG_DISP_SIGNAL_KEY *A, const RKG_DISP_SIGNAL_KEY *B);
uint32_t RkgDispCalcReportSignal(const RKG_DISP_EDID_MODE *Mode, RKG_DISP_REPORT_SIGNAL *Out);
uint32_t RkgDispCalcScanOrderOk(uint32_t ScanLineOrdering);
const char *RkgDispCalcScanOrderName(uint32_t ScanLineOrdering);
uint32_t RkgDispCalcModeMatch(const RKG_DISP_EDID_MODE *Modes, uint32_t Count, const RKG_DISP_SIGNAL_KEY *Want,
                              uint32_t Interlaced);
uint32_t RkgDispCalcModeCtaTwin(const RKG_DISP_EDID_MODE *Modes, uint32_t Count, uint32_t Index);
uint32_t RkgDispCalcPort1ReportModes(const RKG_DISP_EDID_MODE *In, uint32_t Count, RKG_DISP_EDID_MODE *Out,
                                     uint32_t Max);
uint32_t RkgDispCalcV0pllPick(uint32_t ClockKhz, RKG_DISP_V0PLL_PICK *Out);
void RkgDispCalcDpTimingFromMode(const RKG_DISP_EDID_MODE *Mode, RKG_DP_TIMING *Out);
uint32_t RkgDispCalcDpModeOk(const RKG_DP_TIMING *Timing, uint32_t Lanes, uint32_t MaxRateKhz);
uint32_t RkgDispCalcDpModeOkEx(const RKG_DP_TIMING *Timing, const RKG_DISP_DP_WIRE_IN *In);
const char *RkgDispCalcDpModeWhyName(uint32_t Why);
uint32_t RkgDispCalcDpModes(const RKG_DISP_EDID_MODE *In, uint32_t Count, uint32_t Lanes, uint32_t MaxRateKhz,
                            RKG_DISP_EDID_MODE *Out, uint32_t Max, uint32_t *Reasons);
uint32_t RkgDispCalcDpModesEx(const RKG_DISP_EDID_MODE *In, uint32_t Count, const RKG_DISP_DP_WIRE_IN *Wire,
                              RKG_DISP_EDID_MODE *Out, uint32_t Max, uint32_t *Reasons);
uint32_t RkgDispCalcDpWatchDue(uint32_t Trained, uint32_t SinceMs, uint32_t Seq, uint32_t LastSeq);
uint64_t RkgDispCalcModeMilliHz(const RKG_DISP_EDID_MODE *Mode);
uint32_t RkgDispCalcTargetOrderForSource(uint32_t SrcW, uint32_t SrcH, const RKG_DISP_EDID_MODE *Ref,
                                         RKG_DISP_MODE_DESC *Modes, RKG_DISP_EDID_MODE *Edid, uint32_t Count);
uint32_t RkgDispCalcRefreshInt(uint32_t Num, uint32_t Den);
uint64_t RkgDispCalcRefreshKey(uint32_t Num, uint32_t Den);
uint32_t RkgDispCalcTargetDropForSource(uint32_t SrcW, uint32_t SrcH, const RKG_DISP_EDID_MODE *Pref,
                                        RKG_DISP_MODE_DESC *Modes, RKG_DISP_EDID_MODE *Edid, uint32_t Count,
                                        uint32_t *Dropped);
uint32_t RkgDispCalcPort0FwMode(uint32_t SnapClockKhz, uint32_t TimingValid, uint32_t HTotalHsEnd, uint32_t HactStEnd,
                                uint32_t VTotalVsEnd, uint32_t VactStEnd, uint32_t DspCtrl, RKG_DISP_EDID_MODE *Out);
uint32_t RkgDispCalcPort0KeepFw(const RKG_DISP_EDID_MODE *Want, uint32_t AppliedValid, uint32_t PhyTouched,
                                uint32_t SnapClockKhz, uint32_t TimingValid, uint32_t HTotalHsEnd, uint32_t HactStEnd,
                                uint32_t VTotalVsEnd, uint32_t VactStEnd, uint32_t DspCtrl);
uint32_t RkgDispCalcPort0WireNote(uint32_t AppliedValid, uint32_t KeepFwTiming, uint32_t PowerOff);
uint32_t RkgDispCalcTestCommitFail(uint32_t Switch, uint32_t Port, uint32_t Back);
uint32_t RkgDispCalcTestPowerOnFail(uint32_t Switch, uint32_t Port, uint32_t TryKind);
uint32_t RkgDispCalcPort1NextTry(uint32_t Failed, const RKG_DISP_EDID_MODE *Mode, const RKG_DISP_EDID_MODE *Back,
                                 const RKG_DISP_EDID_MODE *Fallback);
uint32_t RkgDispCalcPort0PowerOnNextTry(uint32_t Failed, const RKG_DISP_EDID_MODE *Mode,
                                        const RKG_DISP_EDID_MODE *Fallback);
uint32_t RkgDispCalcPort1TryResult(uint32_t Lit);
uint32_t RkgDispCalcPort0Back(uint32_t PrevValid, uint32_t PrevIsFw, uint32_t NowValid);
uint32_t RkgDispCalcCommitResult(const uint32_t *Results, uint32_t Count, uint32_t *BackMask);
uint32_t RkgDispCalcCommitFailMask(const uint32_t *Results, uint32_t Count);
uint32_t RkgDispCalcRecoverFed(uint32_t Feed, uint32_t SrcCount, uint32_t Hidden);
uint32_t RkgDispCalcRecoverArm(uint32_t Involved, uint32_t Reapply, uint32_t Hold, uint32_t Sampled, uint32_t *GiveUp,
                               uint32_t *Held, uint32_t *NoHpd);
uint32_t RkgDispCalcRecoverHold(uint32_t Hold, uint32_t GiveUp, uint32_t Put, uint32_t Replug);
uint32_t RkgDispCalcRecoverSwitch(uint32_t Switch, uint32_t ReapplyMask, uint32_t ModeMask, uint32_t *Consumed);
uint32_t RkgDispCalcRecoverStart(uint32_t SinceFailMs, uint32_t HasSource, uint32_t Plugged);
uint32_t RkgDispCalcPort1DiscAct(uint32_t Pending, uint32_t AgeMs, uint32_t DdiInFlight, uint32_t RecoverArmed,
                                 uint32_t FakeLeft, uint32_t Plugged, uint32_t Connected);
uint32_t RkgDispCalcPort1BindCheckScale(uint32_t SrcWidth, uint32_t SrcHeight, uint32_t SrcPitch, uint32_t Scaling,
                                        uint32_t WinClass, const RKG_DISP_EDID_MODE *Applied, RKG_DISP_WIN_GEOM *Geom,
                                        uint32_t *Len, uint32_t *Span, uint32_t *ScaleResult);
// ---- 写回时与快照不同的项（RkgDispCalcSnapDiff*，dispout_mode.c 在写回的计数行之后写一行） ----------------------
// 组按快照表已有的分组：GRF、接口位、VP2（时序、背景、后处理、行标志与 3D 表控制）、HDMI0、层序（VP2 块里的
// OVL_LAYER_SEL、OVL_PORT_SEL 与 BG_MIX 的 bg_dly，三项随窗口在混合槽里的安排而变，不随时序变），窗口块按快照值行
// 的分组：ESMART2、光标图层（esmart3：混合器 6 的四个 Alpha 与 ESMART3 两项）、CLUSTER2、CLUSTER3、混合器 4、
// 混合器 5。组号也是日志里列项的次序：不随窗口与层序变的四组排在最前，一行写不下时先截掉的是窗口块的项。
#define RKG_DISP_SNAP_GRP_GRF       0u
#define RKG_DISP_SNAP_GRP_IF        1u
#define RKG_DISP_SNAP_GRP_VP        2u
#define RKG_DISP_SNAP_GRP_HDMI      3u
#define RKG_DISP_SNAP_GRP_LAYER     4u
#define RKG_DISP_SNAP_GRP_ESMART2   5u
#define RKG_DISP_SNAP_GRP_CURSOR    6u
#define RKG_DISP_SNAP_GRP_CLUSTER2  7u
#define RKG_DISP_SNAP_GRP_CLUSTER3  8u
#define RKG_DISP_SNAP_GRP_MIXER4    9u
#define RKG_DISP_SNAP_GRP_MIXER5    10u
#define RKG_DISP_SNAP_GRP_COUNT     11u
#define RKG_DISP_SNAP_GRP_NONE      RKG_DISP_SNAP_GRP_COUNT   // PHY0 的项（写回不逐项写）与表外的块号、槽号

// 一行里最多列出的项数。写回的 75 项全不同时也只记这么多，其余在行里写 +<k> more；各组的项数总是全的。
#define RKG_DISP_SNAP_DIFF_KEEP     16u
// 行尾文字的容量（含结尾 NUL）：GpuLog 一行 494 字节的实参预算减去行首 "disp.mode: port 0 restore (<Where>): " 的
// 30 个字符，Where 按最长 16 个字符留。
#define RKG_DISP_SNAP_DIFF_TEXT_CAP 448u

typedef struct _RKG_DISP_SNAP_DIFF_ITEM {
  uint32_t Group;          // RKG_DISP_SNAP_GRP_*
  uint32_t Off;            // 块内偏移（VOP2、HDMI0 或 VO1_GRF 的基址起算）
  uint32_t Bits;           // 与快照不同的位：(现值 ^ 快照值) & 掩码
} RKG_DISP_SNAP_DIFF_ITEM;

typedef struct _RKG_DISP_SNAP_DIFF {
  uint32_t                Total;                           // 与快照不同的项数
  uint32_t                Group[RKG_DISP_SNAP_GRP_COUNT];  // 各组的项数
  uint32_t                Kept;                            // Item 里记下的项数
  RKG_DISP_SNAP_DIFF_ITEM Item[RKG_DISP_SNAP_DIFF_KEEP];   // 按组号、同组按到达次序排的前 KEEP 项
} RKG_DISP_SNAP_DIFF;

uint32_t RkgDispCalcSnapGroup(const RKG_DISP_SNAP_ITEM *Item);
const char *RkgDispCalcSnapGroupName(uint32_t Group);
void RkgDispCalcSnapDiffInit(RKG_DISP_SNAP_DIFF *Diff);
void RkgDispCalcSnapDiffAdd(RKG_DISP_SNAP_DIFF *Diff, const RKG_DISP_SNAP_ITEM *Item, uint32_t Bits);
uint32_t RkgDispCalcSnapDiffText(const RKG_DISP_SNAP_DIFF *Diff, uint32_t Written, char *Buf, uint32_t Cap);
void RkgDispCalcSnapCtmSet(uint32_t On);
uint32_t RkgDispCalcSnapItemCount(void);
uint32_t RkgDispCalcSnapItem(uint32_t Index, RKG_DISP_SNAP_ITEM *Out);
uint32_t RkgDispCalcSnapFind(uint32_t Block, uint32_t Slot, RKG_DISP_SNAP_ITEM *Out);
uint32_t RkgDispCalcSnapRestoreItem(uint32_t Index, RKG_DISP_SNAP_ITEM *Out);
uint32_t RkgDispCalcSnapBlockCount(uint32_t Block);
uint32_t RkgDispCalcSnapCommitAfter(uint32_t RestoreIndex);
uint32_t RkgDispCalcSnapMerge(uint32_t Cur, uint32_t Saved, uint32_t Mask);
uint32_t RkgDispCalcSnapRestoreWrites(uint32_t RestoreIndex);
uint32_t RkgDispCalcSnapRestoreRelock(uint32_t PhyTouched);
uint32_t RkgDispCalcPort0PhyTouchedNext(uint32_t Touched, uint32_t PhyWritten, uint32_t RelockOk);
uint32_t RkgDispCalcPort0SnapClockKhz(uint32_t TimingValid, uint32_t HTotalHsEnd, uint32_t HactStEnd,
                                      uint32_t VTotalVsEnd, uint32_t VactStEnd, uint32_t DspCtrl, uint32_t RefreshHz);
uint32_t RkgDispCalcPort0SnapClockConfirm(uint32_t ClockKhz, const RKG_DISP_PHY_ROPLL *Cfg, RKG_DISP_PHY_WRITE *Scratch,
                                          uint32_t ScratchMax, const uint32_t *Got, uint32_t GotMask, uint32_t *Want,
                                          uint32_t *BadMask);
uint32_t RkgDispCalcPort0NoClock(uint32_t RelockKhz, uint32_t *Count);
uint32_t RkgDispCalcPort0PhyLive(uint32_t GrfRead, uint32_t GrfCon0, uint32_t Mode8, uint32_t Pcg, uint32_t RateKhz,
                                 uint32_t *Why);
const char *RkgDispCalcPort0PhyLiveName(uint32_t Why);
const char *RkgDispCalcPort0SnapPhyName(uint32_t Verdict);
uint32_t RkgDispCalcPort0SnapClock(uint32_t ItemsComplete, uint32_t K, uint32_t ExactK, uint32_t Alt, uint32_t ExactAlt,
                                   uint32_t R, uint32_t ExactR, uint32_t Live, uint32_t KHasPll, uint32_t RHasPll,
                                   RKG_DISP_P0_SNAPCLK *Out);
uint32_t RkgDispCalcHdmi0Access(uint32_t Off, uint32_t Write);
const char *RkgDispCalcHdmi0AccessName(uint32_t Reason);
// 0x811 的 HDMI 只读窗口（两个控制器同一份表）：只许读 14 个信息帧寄存器——PKTSCHED_PKT_EN（0xAA8）、
// PKT_AVI_CONTENTS0～4（0xBE0～0xBF0，5 个字）、PKT_DRMI_CONTENTS0～7（0xC60～0xC7C，8 个字）。请求必须整段落在
// 其中一个连续段内（Count ≤ 8）：跨段（含 Count 超过 8）与表外的偏移都拒绝。纯函数，不读硬件。
#define RKG_DISP_HDMI_DIAG_WIN_OK      0u   // 可以读这一段
#define RKG_DISP_HDMI_DIAG_WIN_DENIED  1u   // 偏移不在 14 个字的表里
#define RKG_DISP_HDMI_DIAG_WIN_CROSS   2u   // 整段跨出所在的连续段，或 Count 超过 8
uint32_t RkgDispCalcHdmiDiagWindow(uint32_t Off, uint32_t Count);
const char *RkgDispCalcHdmiDiagWindowName(uint32_t Reason);
uint32_t RkgDispCalcHdmiQpCmuClocksOn(uint32_t Cmu);
uint32_t RkgDispCalcHdmiQpLinkClockOn(uint32_t Cmu);
uint32_t RkgDispCalcLinkStateFromSnapClock(uint32_t SnapClockKhz);
uint32_t RkgDispCalcPort0ScdcWatch(uint32_t FirstPortModeset, uint32_t Port0ScdcWatch);
uint32_t RkgDispCalcScdcWatchSkip(uint32_t Port, uint32_t FirstPortModeset, uint32_t HasEdid, uint32_t ScdcPresent);
uint32_t RkgDispCalcDdcIctrl0(uint32_t Old, uint32_t Slave7, uint32_t Reg, uint32_t Op);
uint32_t RkgDispCalcDdcSclConfig(uint32_t RefclkHz, uint32_t HighNs, uint32_t LowNs);
uint32_t RkgDispCalcDdcStartActs(uint32_t Ready, uint32_t NoFlush);
uint32_t RkgDispCalcDdcByteActs(uint32_t Status, uint32_t NoFlush);
uint32_t RkgDispCalcDdcWaitStep(uint32_t ElapsedUs);
uint32_t RkgDispCalcDdcReadyNext(uint32_t Ready, uint32_t Event);
char RkgDispCalcDdcFailLevel(uint32_t CallerLogs, uint32_t Diag, uint32_t Why, uint32_t *ErrSeen);
char RkgDispCalcScdcWatchFailLevel(uint32_t Why, uint32_t InGrace, uint32_t *ErrSeen);
uint32_t RkgDispCalcScdcWatchHold(uint32_t Why, uint32_t InGrace, const uint32_t *ErrSeen);
char RkgDispCalcScdcWatchHeldLevel(uint32_t Why, uint32_t HpdLow, uint32_t *ErrSeen);
uint32_t RkgDispCalcLinkPlan(uint32_t PixelKhz, uint32_t Bpc, uint32_t HasEdid, uint32_t LinkMaxKhz,
                             uint32_t ScdcPresent, uint32_t SwitchMaxKhz, RKG_DISP_LINK_PLAN *Out);
uint32_t RkgDispCalcLinkPlanWire(uint32_t PixelKhz, uint32_t Bpc, uint32_t Encoding, uint32_t HasEdid,
                                 uint32_t LinkMaxKhz, uint32_t ScdcPresent, uint32_t SwitchMaxKhz,
                                 RKG_DISP_LINK_PLAN *Out);
const char *RkgDispCalcLinkPlanName(uint32_t Reason);
uint32_t RkgDispCalcScdcTmdsWrite(uint32_t Scramble, uint32_t RatioOnly);
uint32_t RkgDispCalcScdcByteValid(uint32_t Reg, uint32_t Value);
uint32_t RkgDispCalcPort1LinkStateInit(uint32_t SwitchMaxPixelKhz);
uint32_t RkgDispCalcScdcSourceVersion(uint32_t SinkVer);
uint32_t RkgDispCalcScdcHealth(uint32_t TmdsConfig, uint32_t Status21, uint32_t Flags40);
const char *RkgDispCalcScdcHealthName(uint32_t Health);
uint32_t RkgDispCalcLinkSteps(uint32_t State, uint32_t Scramble, uint32_t ScdcPresent, uint32_t HpdHigh);
uint32_t RkgDispCalcLinkOffCmuPlan(uint32_t State, uint32_t ScdcPresent, uint32_t HpdHigh, uint32_t Cmu,
                                   uint32_t *OutSteps);
const char *RkgDispCalcLinkStateName(uint32_t State);
uint32_t RkgDispCalcLinkStateAfterOn(uint32_t Prev, uint32_t Reached);
uint32_t RkgDispCalcEdidFingerprint(const uint8_t *Edid, uint32_t Len);
uint32_t RkgDispCalcPort0EdidChanged(uint32_t SnapEdidHash, uint32_t CurEdidHash, const char **OutWhyName);
uint32_t RkgDispCalcPort0WriteBack(uint32_t SnapClockKhz, uint32_t SnapEdidHash, uint32_t CurEdidHash,
                                   uint32_t CurLinkMaxKhz, uint32_t CurScdcPresent, uint32_t *OutChanged,
                                   uint32_t *OutWriteTiming, uint32_t *OutScramble, uint32_t *OutScdcPresent,
                                   const char **OutWhyName, const char **OutDispName);
uint32_t RkgDispCalcPort0WbLinkPlan(uint32_t WriteTiming, uint32_t SnapClockKhz, uint32_t KeepClockKhz,
                                    uint32_t KeepBits, uint32_t KeepEncoding, uint32_t ScdcPresent,
                                    RKG_DISP_LINK_PLAN *Out);
uint32_t RkgDispCalcPort0WbSteps(uint32_t WriteTiming, uint32_t HasKeep, uint32_t PlanOk, uint32_t PlanScramble,
                                 uint32_t LinkState, uint32_t ScdcPresent, uint32_t *Out, uint32_t Max);
const char *RkgDispCalcPort0WbStepName(uint32_t Step);
uint32_t RkgDispCalcScdcWatchStep(uint32_t State, uint32_t Lit, uint32_t PowerOff, uint32_t Health, uint32_t InGrace,
                                  uint32_t Streak, uint32_t *OutStreak);
uint32_t RkgDispCalcScdcWatchHealth(uint32_t TmdsConfig, uint32_t Status21, uint32_t Flags40);
uint32_t RkgDispCalcScdcRelink(uint32_t Port, uint32_t Step, uint32_t Health, uint32_t After, uint32_t Max,
                               uint32_t CalmBeats, uint32_t *Rewrites, uint32_t *Relinks, uint32_t *Calm);
// 守护一拍的链路重建在整卡复位期间是否延后（RkgDispCalcScdcRelinkGate 的结果）。
#define RKG_DISP_RELINK_GATE_NONE     0u   // 不重建：RkgDispCalcScdcRelink 返回 0，这一拍照 Step 只读或重写
#define RKG_DISP_RELINK_GATE_REBUILD  1u   // 重建：判据要重建，不在复位期间
#define RKG_DISP_RELINK_GATE_DEFER    2u   // 延后：判据要重建，而复位期间的标记置着；这一拍不动硬件，计数退回
uint32_t RkgDispCalcScdcRelinkGate(uint32_t Relink, uint32_t TdrHold, uint32_t RewritesBefore, uint32_t *Rewrites,
                                   uint32_t *Relinks);
// ---- 桌面窗口使能位在各条开窗路径上的处置（RkgDispCalcDeskEnPlan） ----
// 整卡复位关窗标记 RKG_DISP.TdrDeskHold[目标号] 的取值（目标号 0、1 与口号相同，2 是目标 2）。
#define RKG_DISP_TDRDESK_NONE      0u   // 没有整卡复位留下的关窗
#define RKG_DISP_TDRDESK_OLD       1u   // 整卡复位之后还没有翻页：窗口地址寄存器与主表面记录都是复位前的地址
#define RKG_DISP_TDRDESK_RECORDED  2u   // 复位之后的翻页把新地址记进了记录、没写本口（口关着）；地址寄存器仍是旧的
// 路径。
#define RKG_DISP_DESKEN_FLIP_ADDR    0u   // 翻页只写地址的一支（慢路径与每帧）
#define RKG_DISP_DESKEN_FLIP_TABLE   1u   // 翻页整张表的一支（表里的使能位按可见状态写）
#define RKG_DISP_DESKEN_FLIP_RECORD  2u   // 翻页只记地址、不写本口窗口（口关着；第二个口没绑桌面时只写地址）
#define RKG_DISP_DESKEN_VIS_OPEN     3u   // 可见性打开：只写使能位，不写地址
#define RKG_DISP_DESKEN_REPLAY       4u   // 翻页之外按记录的地址写窗口（恢复重放、口电源开的扫描一步、第二个口绑定、
                                          //   目标 2 提交时点亮 VP0）
#define RKG_DISP_DESKEN_BUGCHECK     5u   // 蓝屏画面把窗口指到驱动自备的蓝屏缓冲（SystemDisplayEnable，任意 IRQL）
#define RKG_DISP_DESKEN_PATH_COUNT   6u
// 处置。
#define RKG_DISP_DESKEN_NONE  0u   // 不写使能位，路径仍然做
#define RKG_DISP_DESKEN_ON    1u   // 使能位写 1
#define RKG_DISP_DESKEN_OFF   2u   // 使能位写 0
#define RKG_DISP_DESKEN_HOLD  3u   // 这一次不开窗：可见性打开不写使能位，按记录写窗口的路径整条不做
typedef struct _RKG_DISP_DESKEN_PLAN {
  uint32_t En;              // RKG_DISP_DESKEN_*
  uint32_t TdrNext;         // 复位关窗标记的新值（RKG_DISP_TDRDESK_*）
  uint32_t ClearPlaneOff;   // 1 = 清多平面全关标记
  uint32_t TdrUsed;         // 1 = 这一次的处置由复位关窗标记决定（调用方写一行 I）
} RKG_DISP_DESKEN_PLAN;
uint32_t RkgDispCalcDeskEnPlan(uint32_t TdrDesk, uint32_t PlaneOff, uint32_t Visible, uint32_t Path,
                               RKG_DISP_DESKEN_PLAN *Out);
const char *RkgDispCalcDeskEnPathName(uint32_t Path);
const char *RkgDispCalcDeskEnName(uint32_t En);
// 目标 2 提交时点亮 VP0 交给点亮的扫描地址与点亮之后清不清复位关窗标记（规则见 dispout_calc.c 的函数前注释）。
uint32_t RkgDispCalcDpLitPa(uint32_t TdrWas, uint32_t En, uint64_t Pa, uint64_t *LitPa);
uint32_t RkgDispCalcHpdMasked(uint32_t Raw, uint32_t Mask, uint32_t Port);
uint32_t RkgDispCalcTestBitRising(uint32_t OldMask, uint32_t NewMask, uint32_t Bit);
uint32_t RkgDispCalcEdidTestAccept(uint32_t TypeIsBinary, uint32_t Len, uint32_t ValidateStatus);
const char *RkgDispCalcEdidTestAcceptName(uint32_t Code);
uint32_t RkgDispCalcHpdPorts(uint32_t GpuDisplay, uint32_t PortMask, uint32_t Port0Hotplug);
uint32_t RkgDispCalcHpdLevel(uint32_t SocStatus1, uint32_t Port);
uint32_t RkgDispCalcPort0Reported(uint32_t HpdPorts, uint32_t Connected);
uint32_t RkgDispCalcPort0Connected(uint32_t HpdPorts, uint32_t Connected, uint32_t PowerFailDisc);
uint32_t RkgDispCalcPort0QueryConn(uint32_t HpdPorts, uint32_t Connected, uint32_t PowerFailDisc, uint32_t Port0Hpd);
uint32_t RkgDispCalcPort0Sample(uint32_t Raw, uint32_t Rising, uint32_t Left, uint32_t *NextLeft);
uint32_t RkgDispCalcPort0HpdSteps(uint32_t Connected, uint32_t FirstPortModeset);
uint32_t RkgDispCalcPort0ClockAlt(uint32_t Khz);
uint32_t RkgDispCalcStopNext(uint32_t Step, uint32_t FirstPortModeset, uint32_t RetryJoined, uint32_t CursorOn);
// avmute 写完之后还要等多久（毫秒，向上取整；已等够返回 0）。Elapsed100ns 是写在多久以前（KeQueryInterruptTime 的差），
// WantMs 是要等的总毫秒数（50）。停止路径用它把第二个口的 50 ms 与第一个口写回里的 100 ms 扰码稳定并行：按原次序
// 做到 avmute 写入，做完第一个口的写回再来算，中间过去的时间从 50 ms 里扣掉。
uint32_t RkgDispCalcAvmuteSettleMs(uint64_t Elapsed100ns, uint32_t WantMs);
uint32_t RkgDispCalcPort0FailAction(uint32_t FailedStep);
uint32_t RkgDispCalcModeUndo(uint32_t Port, uint32_t Done);
uint32_t RkgDispCalcCursorPlan(uint32_t PortSel, uint32_t LayerSel, uint32_t Port, uint32_t DeskWin,
                               RKG_DISP_CURSOR_PLAN *Out);
const char *RkgDispCalcCursorPlanName(uint32_t Reason);
uint32_t RkgDispCalcPreScanRebase(uint32_t OldPreScan, uint32_t OldBgDly, uint32_t NewBgDly);
uint32_t RkgDispCalcReadbackMismatch(const uint32_t *Off, const uint32_t *Wrote, const uint32_t *Rb, uint32_t Count);
uint32_t RkgDispCalcPort0ToFw(uint32_t OldFeed, uint32_t NewFeed, uint64_t FwScanPa, const char **Why);
uint64_t RkgDispCalcPort0WinPack(uint32_t Width, uint32_t Height, uint32_t Pitch);
uint32_t RkgDispCalcPort0WinUnpack(uint64_t Win, uint32_t *Width, uint32_t *Height, uint32_t *Pitch);
uint64_t RkgDispCalcPort0WinFromRegs(uint32_t ActInfo, uint32_t Vir);
uint32_t RkgDispCalcPort0ScanPick(uint32_t WinWidth, uint32_t WinHeight, uint32_t WinPitch, uint64_t BufLen,
                                  uint32_t BufPitch, const char **Why);
uint32_t RkgDispCalcPort0LayerFits(uint64_t NewWin, const char **Why);
uint32_t RkgDispCalcPort0LayerEnWrite(uint32_t Window, uint32_t On, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcWinTableHide(RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window);
uint32_t RkgDispCalcVpStandby(uint32_t DspCtrlLive, uint32_t DspCtrlCached);
uint32_t RkgDispCalcPort0VpHalt(uint32_t Standby, uint32_t PhyTouched, uint32_t PhyResetsReleased);
const char *RkgDispCalcPort0VpHaltName(uint32_t Halt);
uint32_t RkgDispCalcPort0CloseWait(uint32_t Standby, uint32_t WinEnabled);
uint32_t RkgDispCalcPort0FwRecord(uint32_t SnapValid, uint32_t SnapClockKhz, uint32_t PhyTouched, uint32_t PowerOff);
uint32_t RkgDispCalcPort0FwLit(uint32_t FwRecord, uint32_t CmuRead, uint32_t Cmu);
uint32_t RkgDispCalcPort0EdidReadPlan(uint32_t VpLit, uint32_t Prepared, uint32_t PhyResetsReleased, uint32_t SnapValid,
                                      uint32_t FwLit, uint32_t *Why);
const char *RkgDispCalcPort0EdidWhyName(uint32_t Why);
uint32_t RkgDispCalcPort0EdidPlanHpd(uint32_t Plan, uint32_t HpdRead, uint32_t HpdLevel, uint32_t *Why);
uint32_t RkgDispCalcPort0NoSinkLog(uint32_t Count);
const char *RkgDispCalcPort0EdidPlanName(uint32_t Plan);
uint64_t RkgDispCalcQpcAgeMs(uint64_t Then, uint64_t Now);
uint32_t RkgDispCalcScdcGraceStart(uint32_t State, uint32_t PrevState, uint32_t CharRate, uint32_t PrevCharRate);
uint32_t RkgDispCalcScdcGraceActive(uint32_t GraceMs, uint64_t Start100ns, uint64_t Now100ns);
uint32_t RkgDispCalcPort0WaitWarn(uint64_t Ms, uint32_t WarnMs);
uint32_t RkgDispCalcPort0WaitPlan(uint32_t SrcHidden, uint32_t Why, uint64_t Ms, uint32_t WarnMs);
uint32_t RkgDispCalcDeskFlipPlan(const RKG_DISP_DESKFLIP_IN *In, uint32_t *Why);
const char *RkgDispCalcDeskFlipWhyName(uint32_t Why);
uint32_t RkgDispCalcDeskTableNote(int32_t WantSeq, int32_t WrittenSeq, int32_t NotedSeq, uint32_t Warned,
                                  uint64_t AgeMs, uint32_t WarnMs);
uint32_t RkgDispCalcDeskClCtrl1(RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window);
uint32_t RkgDispCalcClAfbcRef(uint32_t Window, uint32_t Width, uint32_t Height, uint32_t Format, uint64_t Modifier,
                              uint32_t Rotation, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
const char *RkgDispCalcClAfbcRefName(uint32_t Index);
uint32_t RkgDispCalcClAfbcRefCheck(const RKG_DISP_WIN_WRITE *Ref, uint32_t RefN, const RKG_DISP_WIN_WRITE *W,
                                   uint32_t N, uint32_t *Bad, uint32_t *Have);
uint32_t RkgDispCalcPort0FwFit(uint64_t Win, uint32_t AppliedValid, uint32_t ActWidth, uint32_t ActHeight,
                               uint32_t ActPitch, uint32_t FwWidth, uint32_t FwHeight, uint32_t FwPitch,
                               const char **Why);
uint32_t RkgDispCalcPort0DeskFwdPlan(uint32_t Takeover, uint32_t Vp2Standby, uint32_t SnapValid, uint32_t ClusterValid,
                                     uint32_t DeskCluster, uint32_t DeskWin, const char **Why);
uint32_t RkgDispCalcPort0DeskTakeoverHow(uint32_t Vp2Idle, uint32_t DeskClosed);
uint32_t RkgDispCalcPort0DeskClosedPlan(uint32_t DeskCluster, uint32_t Takeover, uint32_t SnapValid,
                                        uint32_t ClusterValid, uint32_t DeskWin, uint32_t ClusterPowerOk,
                                        uint32_t ClusterScale, const char **Why);
const char *RkgDispCalcDeskSwName(uint32_t Result);
uint32_t RkgDispCalcPort0DeskRollbackWrites(uint32_t E2CtrlVal, uint32_t E2CtrlMask, RKG_DISP_WIN_WRITE *Out,
                                            uint32_t Max);
uint32_t RkgDispCalcPort0DeskBackWrites(uint32_t LivePa, uint32_t E2CtrlVal, uint32_t E2CtrlMask,
                                        RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcCursorShapeCheck(uint32_t Flags, uint32_t Width, uint32_t Height, uint32_t Pitch,
                                     uint32_t HasPixels, uint32_t *Kind);
uint32_t RkgDispCalcCursorShapeRow(uint32_t Kind, uint32_t Width, uint32_t Height, uint32_t Pitch,
                                   const uint8_t *Pixels, uint32_t Row, uint32_t *Out);
uint32_t RkgDispCalcCursorPlace(int32_t X, int32_t Y, uint32_t ShapeW, uint32_t ShapeH, uint32_t ScreenW,
                                uint32_t ScreenH, RKG_DISP_CURSOR_PLACE *Out);
uint32_t RkgDispCalcCursorPlaceGeom(int32_t X, int32_t Y, uint32_t ShapeW, uint32_t ShapeH,
                                    const RKG_DISP_WIN_GEOM *Geom, RKG_DISP_CURSOR_PLACE *Out);
uint32_t RkgDispCalcCursorWindowOf(uint32_t Port);
uint32_t RkgDispCalcCursorWindowWritesWin(uint32_t Window, uint64_t SlotPa, const RKG_DISP_CURSOR_PLACE *Place,
                                          uint32_t Full, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcCursorSlotAddr(uint64_t Base, uint32_t Slot, uint32_t Mapped, uint64_t *Addr);
uint32_t RkgDispCalcCursorSlotOk(uint64_t SlotAddr);
uint32_t RkgDispCalcCtmLutIova(uint32_t Port, uint64_t *Iova);
uint32_t RkgDispCalcCursorPorts(uint32_t Source, uint32_t Feed0, uint32_t Feed1, uint32_t Feed2, uint32_t Usable0,
                                uint32_t Usable1, uint32_t Rotation, uint32_t *Ports);
uint32_t RkgDispCalcCursorFreeSlot(uint32_t Slot0, uint32_t Slot1);
const char *RkgDispCalcCursorShapeName(uint32_t Reason);
uint32_t RkgDispCalcCursorGate(uint32_t Bound, uint32_t ShapeOk, uint32_t SrcValid, uint32_t ReqVisible,
                               uint32_t SourceOk, uint32_t Rotated, uint32_t PlaceOk);
const char *RkgDispCalcCursorWinName(uint32_t Why);
uint32_t RkgDispCalcCursorAfterRestore(uint32_t Kind, uint32_t Bound, uint32_t Visible, uint32_t Committed);
uint32_t RkgDispCalcPowerSteps(uint32_t Port, uint32_t On, uint32_t Flags, uint32_t *Out, uint32_t Max);
uint32_t RkgDispCalcPowerOffAfter(uint32_t Failed, uint32_t VpOffDone);
uint32_t RkgDispCalcPowerFail(uint32_t Port, uint32_t Step);
const char *RkgDispCalcPowerStepName(uint32_t Step);
uint32_t RkgDispCalcPowerPort0Layer(uint64_t Win, const RKG_DISP_EDID_MODE *Applied, uint32_t AppliedPitch,
                                    uint32_t *Width, uint32_t *Height, uint32_t *Pitch);
uint32_t RkgDispCalcMixer(uint32_t PortSel, uint32_t LayerSel, uint32_t Vp, uint32_t LayerSelId, RKG_DISP_MIXER *Out);
const char *RkgDispCalcMixerName(uint32_t Reason);
uint32_t RkgDispCalcPowerPort0Gate(uint32_t Port0PowerOff, uint32_t FirstPortModeset);
const char *RkgDispCalcPowerGateName(uint32_t Port0PowerOff, uint32_t FirstPortModeset);
uint32_t RkgDispCalcPowerEvent(uint32_t Event, uint32_t Port, uint32_t Port0Off, uint32_t Port1Off);
uint32_t RkgDispCalcMpoRecordDirect(uint32_t Port, uint32_t Port0Off, uint32_t Port1Off, uint32_t Hidden);
const char *RkgDispCalcPowerEventName(uint32_t Event);
const char *RkgDispCalcPowerActionName(uint32_t Action);
uint32_t RkgDispCalcCommitRecordWhy(uint32_t ResumeRetry);
const char *RkgDispCalcCommitRecordWhyName(uint32_t Why);
// DEVICE_POWER_STATE 的数值镜像（PowerDeviceUnspecified 0、D0 1、D1 2、D2 3、D3 4）。纯函数不依赖 wdm 头。
#define RKG_DISP_DEVPOWER_D0 1u
#define RKG_DISP_DEVPOWER_D1 2u
#define RKG_DISP_DEVPOWER_D3 4u
// 目标 2 的 commit 在显示器电源语义下只记录、不写硬件：TimingActive 0（SetTimings 的 Active 已关）或子设备电源态
// 明确是 D1/D2/D3。Unspecified/D0 与未知值不拦，避免把正常点亮误关进记录路径。
uint32_t RkgDispCalcDpCommitRecordOnly(uint32_t TimingActive, uint32_t ChildPowerState);
uint32_t RkgDispCalcDpPowerRestoreAllowed(uint32_t Connected, uint32_t ClockKhz, uint32_t ChildPowerState,
                                          uint32_t TimingActive);
uint32_t RkgDispCalcHdrSwitchGate(uint32_t Lit, uint32_t PowerOff);
uint64_t RkgDispCalcOffTargetPa(uint64_t ScanPa, int32_t ScanSeq, int32_t CommitSeq);
uint32_t RkgDispCalcDisplaySwitch(uint32_t Default, uint32_t FromRegistry, uint32_t Value);
uint32_t RkgDispCalcRawSwitch(uint32_t Default, uint32_t FromRegistry, uint32_t Value);
uint32_t RkgDispCalcMaxPixelKhz(uint32_t Default, uint32_t FromRegistry, uint32_t Value);
uint32_t RkgDispCalcSwitchValue(uint32_t Kind, uint32_t Default, uint32_t FromRegistry, uint32_t Value);
uint32_t RkgDispCalcDeepColor(uint32_t DeepColor, uint32_t Port, const RKG_DISP_EDID_INFO *Info, uint32_t PixelKhz,
                              uint32_t *BitsPerColor, uint32_t *RateKhz);
uint32_t RkgDispCalcWireBits(uint32_t SetTimingValid, uint32_t SetTimingBits, uint32_t PolicyBits, uint32_t Pll10Ok);
const char *RkgDispCalcDeepColorWhyName(uint32_t Why);
uint32_t RkgDispCalcConnMask(uint32_t PortMask, uint32_t Port0Hpd, uint32_t Port1Connected, uint32_t DpConnected,
                             uint32_t ForceMask);
uint32_t RkgDispCalcConnStep(uint64_t Cur, uint32_t Mask, uint64_t *Next);
uint32_t RkgDispCalcConnSeqOf(uint64_t State);
uint32_t RkgDispCalcPBltRegCheck(const RKG_PRESENT_BLT_REG *Reg, uint32_t QueueCount);
const char *RkgDispCalcPBltRegField(uint32_t Reason);
uint32_t RkgDispCalcPBltSwap(uint32_t SrcFormat, uint32_t DstFormat);
uint64_t RkgDispCalcPBltConvVa(const RKG_PRESENT_BLT_REG *Reg);
uint32_t RkgDispCalcPBltConvReady(uint32_t SrcFormat, uint16_t RegVersion);
uint32_t RkgDispCalcPBltParams(const RKG_DISP_PBLT_FRAME *Frame, const RKG_DISP_BLT_RECT *Subs, uint32_t SubCount,
                               RKG_PRESENT_BLT_PARAMS *Out, uint32_t OutMax, uint32_t *Reason);
uint32_t RkgDispCalcPBltLayout(uint32_t Ops, uint32_t *StreamSize);
uint32_t RkgDispCalcPBltCall(uint64_t ParamsVa, uint64_t TemplateVa, uint32_t TemplateSize, uint32_t AddrReg,
                             uint32_t CallReg, uint32_t ValReg, uint64_t *Out, uint32_t OutMax, uint32_t *Reason);
uint32_t RkgDispCalcPBltStream(uint64_t DmaVa, uint64_t TemplateVa, uint32_t TemplateSize, uint32_t AddrReg,
                               uint32_t CallReg, uint32_t ValReg, const RKG_PRESENT_BLT_PARAMS *Params, uint32_t Ops,
                               uint64_t *Out, uint32_t OutSize, uint32_t *StreamSize, uint32_t *Reason);
const char *RkgDispCalcPBltReasonName(uint32_t Reason);
uint32_t RkgDispCalcSubmitClass(const RKG_DISP_SUB_PACKET *Pkt, uint32_t *Reason);
const char *RkgDispCalcSubmitClassName(uint32_t Class);
const char *RkgDispCalcSubmitReasonName(uint32_t Reason);
uint32_t RkgDispCalcAllocSegPlan(const RKG_DISP_SEG_IN *In, RKG_DISP_SEG_PLAN *Out);
uint32_t RkgDispCalcMpoAllocScannable(const RKG_DISP_FLIP_ALLOC *Alloc);
uint32_t RkgDispCalcDisplayableCaps(uint32_t GpuDisplay, uint32_t VopMmuReady, uint32_t Switch);
uint32_t RkgDispCalcDirectFlipCaps(uint32_t GpuDisplay, uint32_t VopMmuReady, RKG_DISP_DFLIP_CAPS *Out);
uint32_t RkgDispCalcApertureSeg(uint32_t VopMmuReady, uint64_t ApertureBase, uint32_t Preserve,
                                RKG_DISP_SEGDESC_PLAN *Out);
uint32_t RkgDispCalcDirectFlipSegOk(uint64_t SegBytes, uint32_t RequirementMB);
uint32_t RkgDispCalcFlipClass(uint32_t StdType, uint32_t PrivFlags, uint32_t Surf);
uint32_t RkgDispCalcWinHasAfbc(uint32_t Window);
uint32_t RkgDispCalcAfbcScanout(uint32_t DeskWin0, uint32_t DeskWin1, uint32_t *BadPort);
uint32_t RkgDispCalcAfbcOverlayScanout(uint32_t Pool0, uint32_t OverWin0, uint32_t Pool1, uint32_t OverWin1,
                                       uint32_t *BadPort, uint32_t *BadWin);
uint32_t RkgDispCalcFlipAllocPitch(uint32_t Layout, uint32_t ModePitch, uint32_t Width);
uint32_t RkgDispCalcDirectFlipAlloc(const RKG_DISP_DFLIP_MODE *Mode, const RKG_DISP_FLIP_ALLOC *Alloc, uint32_t Class,
                                    uint32_t Window);
const char *RkgDispCalcFlipClassName(uint32_t Class);
const char *RkgDispCalcFlipDownReasonName(uint32_t Reason);
const char *RkgDispCalcFlipDownKey(uint32_t Reason);
uint32_t RkgDispCalcDeskOpenPlan(uint32_t CurLayout, uint32_t WidthEqual, uint32_t HeightEqual, uint32_t Port);
const char *RkgDispCalcDeskOpenName(uint32_t How);
uint32_t RkgDispCalcDeskGeomPick(const RKG_DISP_WIN_GEOM *Rec, uint32_t WinW, uint32_t WinH, uint32_t Pitch,
                                 RKG_DISP_WIN_GEOM *Out);
// 桌面窗口几何记录读一次的结论（dispout_vop2.c 的 RkgDispDeskGeomRead）与桌面整表这一次怎样用它（RkgDispCalcDeskGeomUse）。
#define RKG_DISP_DESK_GEOM_NONE   0u   // 没有记录：按窗口记录 1:1
#define RKG_DISP_DESK_GEOM_OK     1u   // 读到一份完整的记录
#define RKG_DISP_DESK_GEOM_BUSY   2u   // 读的同时有人在改写：这一次读到的不用
#define RKG_DISP_DESK_USE_REC     0u   // 取记录
#define RKG_DISP_DESK_USE_IDENT   1u   // 按窗口记录 1:1
#define RKG_DISP_DESK_USE_REJECT  2u   // 这一次不排表（每帧翻页按写点拒绝，下一帧再排）
uint32_t RkgDispCalcDeskGeomUse(uint32_t Got, uint32_t BusyAsNone);
uint32_t RkgDispCalcDeskAfbcGeom(const RKG_DISP_WIN_GEOM *Geom, uint32_t BufW, uint32_t BufH,
                                 RKG_DISP_MPO_CL_AFBC_IN *In);
uint32_t RkgDispCalcDeskLinearGeom(const RKG_DISP_WIN_GEOM *Geom, RKG_DISP_MPO_CL_IN *In);
void RkgDispCalcFlipTraceFill(RKG_DISP_FLIP_TRACE_ENTRY *Entry, uint32_t Seq, uint64_t Handle, uint64_t Pa,
                              uint32_t OwnerPid, uint32_t Source, uint32_t Layer, uint32_t Window, uint32_t Class,
                              const RKG_DISP_FLIP_ALLOC *Alloc, uint8_t Flags);
uint32_t RkgDispCalcFlipTransRecord(uint32_t Prev, uint32_t Cur);
uint32_t RkgDispCalcFlipOvLastPrev(uint32_t Stored);
uint32_t RkgDispCalcFlipOvLastStore(uint32_t Class);
const char *RkgDispCalcFlipTraceClassName(uint32_t Class);
const char *RkgDispCalcFlipTransPrevName(uint32_t Layer, uint32_t Prev);
uint32_t RkgDispCalcFlipCountsLine(uint32_t TraceOn, const uint32_t Layer0[RKG_DISP_FLIP_COUNT_CLASSES],
                                   const uint32_t Overlay[RKG_DISP_FLIP_TRACE_LAYERS - 1u][RKG_DISP_FLIP_COUNT_CLASSES],
                                   uint32_t Out[RKG_DISP_FLIP_COUNT_CELLS]);
const char *RkgDispCalcFlipCountKey(uint32_t Cell);
uint32_t RkgDispCalcGammaPack(uint32_t R, uint32_t G, uint32_t B);
uint32_t RkgDispCalcGammaPlan(uint32_t Port, uint32_t PortUsable, RKG_DISP_GAMMA_PLAN *Out);
uint32_t RkgDispCalcGammaSel(uint32_t Old, const RKG_DISP_GAMMA_PLAN *Plan);
const char *RkgDispCalcGammaResultName(uint32_t Result);
uint32_t RkgDispCalcGammaEvent(uint32_t Event, uint32_t Port, const RKG_DISP_GAMMA_STATE *State,
                               RKG_DISP_GAMMA_DECISION *Out);
const char *RkgDispCalcGammaEventName(uint32_t Event);
const char *RkgDispCalcGammaActionName(uint32_t Action);
const char *RkgDispCalcGammaWhyName(uint32_t Why);
uint32_t RkgDispCalcGammaRampCheck(uint32_t Type, uint64_t DataSize, const void *Data, uint32_t Matrix);
uint32_t RkgDispCalcGammaRampIdentity(uint32_t Index);
uint32_t RkgDispCalcGammaRampIsIdentity(const uint32_t *Entries, uint32_t Count);
uint32_t RkgDispCalcCtmPreset(uint32_t Preset, void *Data);
uint32_t RkgDispCalcGammaRampCompress10(uint32_t Value);
void RkgDispCalcGammaRampCompress(const uint32_t *In, uint32_t *Out, uint32_t Count);
uint32_t RkgDispCalcGammaRampToLut(uint32_t Type, uint64_t DataSize, const void *Data, uint32_t *Out);
const char *RkgDispCalcGammaRampReason(uint32_t Result);
uint32_t RkgDispCalcGammaWant(uint32_t User, uint32_t Compress);
const char *RkgDispCalcGammaWantName(uint32_t Want);
uint32_t RkgDispCalcTgtGammaPlan(uint32_t Target, uint32_t Connected, uint32_t Standby, uint32_t PortUsable,
                                 uint32_t Default, uint32_t Matrix, uint32_t CtmUsable, RKG_DISP_TGT_GAMMA_PLAN *Out);
const char *RkgDispCalcTgtGammaActionName(uint32_t Action);
const char *RkgDispCalcTgtGammaWhyName(uint32_t Why);
uint32_t RkgDispCalcAviRangePlan(uint32_t HasEdid, uint32_t Qs, uint32_t Vic, uint32_t RgbRange,
                                 RKG_DISP_AVI_RANGE_PLAN *Plan);
const char *RkgDispCalcAviRangeSourceName(uint32_t Source);
uint32_t RkgDispCalcAviQFromContents(const uint32_t *Contents, uint32_t *Vic, uint32_t *Q);
uint32_t RkgDispCalcDrmWriteTable(const uint8_t *Frame, RKG_DISP_BASE_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcDrmPktEn(uint32_t Cur, uint32_t On);
uint32_t RkgDispCalcTargetContent(uint32_t DdiContentType);
const char *RkgDispCalcDdiContentName(uint32_t DdiContentType);
const char *RkgDispCalcContentName(uint32_t ContentType);
uint32_t RkgDispCalcContentApplies(uint32_t Port, uint32_t FirstPortModeset);
uint32_t RkgDispCalcResumeAcquireUsable(uint32_t Status, uint32_t Width, uint32_t Height, uint32_t Pitch);
uint32_t RkgDispCalcResumeClass(uint32_t Port0Wanted, uint32_t Port0Standby, uint32_t TimingSame, uint64_t ScanPa,
                                uint64_t MainPa, uint64_t FwScanPa, uint32_t Port1Wanted, uint32_t Port1Enabled);
const char *RkgDispCalcResumeName(uint32_t Class);
uint32_t RkgDispCalcResumeHoldMs(void);
uint32_t RkgDispCalcResumeTestAccept(uint32_t PowerCycleTest);
uint32_t RkgDispCalcScdcErrReadGate(uint32_t Lit, uint32_t ScdcPresent, uint32_t HpdHigh);
uint32_t RkgDispCalcScdcErrCounts(uint32_t B0, uint32_t B1, uint32_t B2, uint32_t B3, uint32_t B4, uint32_t B5,
                                  uint32_t *Lane0, uint32_t *Lane1, uint32_t *Lane2);
uint32_t RkgDispCalcScdcErrSkip(uint32_t Lit, uint32_t ClocksOn);
const char *RkgDispCalcScdcErrSkipName(uint32_t Skip);
uint32_t RkgDispCalcPort1StartCleanup(uint32_t DspIfEn, uint32_t HpdHigh, uint32_t OtherMiss);
uint32_t RkgDispCalcPort1StartClearHdmi1(uint32_t DspIfEn);
uint32_t RkgDispCalcPostKeep(uint32_t Target, const RKG_DISP_POST_PORT *Port0, const RKG_DISP_POST_PORT *Port1,
                             uint32_t DpLit, uint32_t FwWidth, uint32_t FwHeight, RKG_DISP_POST_KEEP *Out);
uint32_t RkgDispCalcPostClean(uint32_t KeepPort, uint32_t DeskWin, uint32_t Width, uint32_t Height, uint32_t Pitch,
                              RKG_DISP_POST_CLEAN *Out);
uint32_t RkgDispCalcPort1HoldAction(uint32_t Held, uint32_t StandbyBefore, uint32_t RetryHeld);
uint32_t RkgDispCalcHdcpKsvOnes(const uint8_t *Ksv);
uint32_t RkgDispCalcHdcp14(uint32_t KsvOnes);
uint32_t RkgDispCalcHdcpRepeater(uint32_t Bcaps);
uint32_t RkgDispCalcHdcpKsvFifoReady(uint32_t Bcaps);
uint32_t RkgDispCalcHdcp22(uint32_t Hdcp2Version, uint32_t Read);
uint32_t RkgDispCalcHdcpResult(uint32_t ReadMask, uint32_t Why, uint32_t Nacks, uint32_t Timeouts);
const char *RkgDispCalcHdcpResultName(uint32_t Result);
uint32_t RkgDispCalcSetTimingPaths(const RKG_DISP_SET_TIMING_IN *In, uint32_t Count, RKG_DISP_SET_TIMING_OUT *Out,
                                   uint32_t Max, uint32_t Reported, const uint32_t *CurEncoding,
                                   const uint32_t *CurBits, RKG_DISP_SET_TIMING_REJECT *Reject);
const char *RkgDispCalcSetTimingName(uint32_t Result);
const char *RkgDispCalcSetTimingFieldName(uint32_t Field);
const char *RkgDispCalcSetTimingWireName(uint32_t Encoding);
uint32_t RkgDispCalcSetTimingLinkStatus(uint32_t Update, uint32_t Unsupported, uint32_t CommitOk);
uint32_t RkgDispCalcSetTimingPathOk(uint32_t CommitOk, uint32_t Update, uint32_t FailMask, uint32_t Target);
uint32_t RkgDispCalcSetTimingValid(uint32_t Update, uint32_t Unsupported);
uint32_t RkgDispCalcSetTimingHook(uint32_t Switch);
uint32_t RkgDispCalcFpOutClockKhz(uint32_t ClockKhz, uint32_t Stereo, uint32_t Fp3d, uint32_t Interlaced);
uint32_t RkgDispCalcWireCharKhz(uint32_t PixelKhz, uint32_t Bits, uint32_t Encoding);
uint32_t RkgDispCalcWireY420PhyRateKhz(uint32_t PixelKhz, uint32_t Bits);
uint32_t RkgDispCalcWirePhyRateKhz(uint32_t PixelKhz, uint32_t Bits, uint32_t Encoding);
uint32_t RkgDispCalcWirePhyBpc(uint32_t Encoding, uint32_t Bits);
uint32_t RkgDispCalcWireFormat(uint32_t DeepColor, uint32_t WireFormat, uint32_t Port, const RKG_DISP_EDID_INFO *Info,
                               uint32_t PixelKhz, uint32_t Vic, uint32_t SetTimings);
// 开关 DeepColor 为 0 时线路格式位的 RGB、4:4:4 与 4:2:0 只留 8 位，4:2:2 一组原样（见 dispout_calc.c 的定义处）。
uint32_t RkgDispCalcWireDeepColorCap(uint32_t DeepColor, uint32_t Wire);
uint32_t RkgDispCalcYuvEncoding(uint32_t Port, uint32_t FirstPortModeset, uint32_t SetTimingValid, uint32_t Encoding);
uint32_t RkgDispCalcYuvCsc(uint32_t ColorSpace);
uint32_t RkgDispCalcVpDither(uint32_t Encoding, uint32_t Bits);
uint32_t RkgDispCalcVpDspCtrl(uint32_t Encoding, uint32_t Bits, uint32_t Standby, uint32_t Keep, uint32_t Interlaced);
// 目标 2（DP）的 DSP_CTRL 整字（OUT_MODE 按 DP 的编码表：4:2:2 = 0xC、4:2:0 = 0xE、4:4:4 与 RGB = 0xF，
// 4:4:4 置两位交换）、DSP_CTRL 以外的三笔（OVL_CTRL 本 VP 位、DSP_BG、DSP_CLK_CTRL 的两个 log2 分频）、本次的编码与
// 位深（RkgDispCalcDpWireWant）与换模式比较（RkgDispCalcDpWireSame）。四个都是纯函数。
uint32_t RkgDispCalcDpVpDspCtrl(uint32_t Encoding, uint32_t Bits, uint32_t Standby, uint32_t Keep);
uint32_t RkgDispCalcDpVpWrites(uint32_t Vp, uint32_t Encoding, uint32_t CoreLog, uint32_t OutLog,
                               RKG_DISP_WIN_WRITE *Out, uint32_t Max);
void RkgDispCalcDpWireWant(uint32_t SetTimingValid, uint32_t Encoding, uint32_t Bits, uint32_t *Enc,
                           uint32_t *BitDepth);
uint32_t RkgDispCalcDpWireSame(uint32_t WantEnc, uint32_t WantBits, uint32_t NowEnc, uint32_t NowBits);
uint32_t RkgDispCalcYuvVpWrites(uint32_t Vp, uint32_t Encoding, RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcYuvWinWrite(uint32_t IsCluster, uint32_t Encoding, uint32_t Csc, RKG_DISP_WIN_WRITE *Out);
uint32_t RkgDispCalcWinTableYuv(RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window, uint32_t Encoding, uint32_t Csc);
uint32_t RkgDispCalcWinTableIds(RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window, uint32_t Ctrl1);
const char *RkgDispCalcYuvName(uint32_t Encoding);
uint32_t RkgDispCalcSetTimingRecord(const RKG_DISP_SET_TIMING_REC_IN *In, uint32_t Count, RKG_DISP_SET_TIMING_REC *Rec,
                                    uint32_t Max);
uint32_t RkgDispCalcHdrCaps(uint32_t DdiLevel, uint32_t HdrCaps);
uint32_t RkgDispCalcHdrCapsEffective(uint32_t HdrCaps, uint32_t GpuDisplay, uint32_t SetTimingsHooked, uint32_t *Why);
uint32_t RkgDispCalcMonitorLinkCaps(const RKG_DISP_EDID_INFO *Info, uint32_t VariableRefresh);
// 源模式类型的纯函数镜像，取值与 D3DKMDT_VIDPN_SOURCE_MODE_TYPE 相同。纯函数文件不含 WDK 头，
// 内核调用处用编译期断言钉住前三类与两类立体值。
#define RKG_DISP_RMT_UNINITIALIZED             0u
#define RKG_DISP_RMT_GRAPHICS                  1u
#define RKG_DISP_RMT_TEXT                      2u
#define RKG_DISP_RMT_GRAPHICS_STEREO           3u
#define RKG_DISP_RMT_GRAPHICS_STEREO_ADVANCED  4u

// 立体源模式与一条目标模式能否配对的结论码。GRAPHICS 不属于本函数的立体约束，恒回 OK；
// GRAPHICS_STEREO 要求逐行、目标可帧封装且源尺寸等于目标有效尺寸；其余类型回 TYPE。
#define RKG_DISP_S3D_PAIR_OK                   0u
#define RKG_DISP_S3D_PAIR_TYPE                 1u   // 不是可收的图形源模式类型
#define RKG_DISP_S3D_PAIR_TARGET_NOT_FP        2u   // 目标模式没有帧封装能力
#define RKG_DISP_S3D_PAIR_INTERLACED           3u   // 目标模式隔行
#define RKG_DISP_S3D_PAIR_SIZE                 4u   // 源尺寸与目标有效尺寸不同或尺寸为 0

uint32_t RkgDispCalcS3dPair(uint32_t SrcType, uint32_t SrcW, uint32_t SrcH, uint32_t TgtW, uint32_t TgtH,
                            uint32_t TgtFp3d, uint32_t TgtInterlaced);
uint32_t RkgDispCalcS3dPairPath(uint32_t TgtIsHdmi, uint32_t SrcPinned, uint32_t SrcType, uint32_t TgtPinned,
                                uint32_t SrcW, uint32_t SrcH, uint32_t TgtW, uint32_t TgtH, uint32_t TgtFp3d,
                                uint32_t TgtInterlaced);
uint32_t RkgDispCalcTargetModeSetCreate(uint32_t ModeCount);
const char *RkgDispCalcS3dPairName(uint32_t Result);
const char *RkgDispCalcS3dSourceTypeName(uint32_t SrcType);
uint32_t RkgDispCalcCommitSourceTypeOk(uint32_t SrcType);
uint32_t RkgDispCalcHdrSourceFormat(uint32_t HdrCaps, uint32_t SetTimings, uint32_t LinkCaps);
uint32_t RkgDispCalcHdrSourceModeFormat(uint32_t HdrCaps, uint32_t SetTimings, uint32_t LinkCaps, uint32_t DeskWindow,
                                        uint32_t Width, uint32_t Height, uint32_t *Why);
const char *RkgDispCalcHdrSourceWhyName(uint32_t Why);
uint32_t RkgDispCalcCommitSourceFormatOk(uint32_t PixelFormat, uint32_t HdrCaps, uint32_t SetTimings);
uint32_t RkgDispCalcCommitScanFormat(uint32_t PixelFormat);
void RkgDispCalcModeBehaviorAnswer(uint32_t Request, uint32_t GpuDisplay, uint32_t HdrCaps, uint32_t *Satisfied,
                                   uint32_t *NotSatisfied, uint32_t *WhyHdr, uint32_t *WhyColor);
const char *RkgDispCalcModeBehaviorWhyName(uint32_t Why);
uint32_t RkgDispCalcResumeScanState(uint64_t ScanPa, uint64_t TargetPa, uint64_t FwScanPa);
const char *RkgDispCalcResumeScanName(uint32_t State);
uint32_t RkgDispCalcChildPowerAction(uint32_t On, uint32_t Gate, uint32_t ResumeRetry);
uint32_t RkgDispCalcPort0RetryFirst(uint64_t VsyncDelta, uint32_t IrqEnable);
uint32_t RkgDispCalcPort0RetryProbe(uint64_t VsyncDelta, uint32_t IntRaw);
uint32_t RkgDispCalcColorPortState(uint32_t Standby, uint32_t PowerOff);
uint32_t RkgDispCalcPowerOnColor(uint32_t GammaBefore, uint32_t GammaAfter, uint32_t CtmBefore, uint32_t CtmAfter);
uint32_t RkgDispCalcSetTimingPower(const RKG_DISP_STPWR_IN *In, RKG_DISP_STPWR_OUT *Out);
const char *RkgDispCalcSetTimingPowerWhyName(uint32_t Why);
const char *RkgDispCalcPowerPort0GeomSourceName(uint32_t Source);
uint32_t RkgDispCalcPowerPort0Record(const RKG_DISP_WIN_GEOM *Geom, const RKG_DISP_EDID_MODE *Desired,
                                     RKG_DISP_WIN_GEOM *OutGeom);
uint32_t RkgDispCalcPowerPort0Geom(uint32_t WinClass, const RKG_DISP_EDID_MODE *Applied, uint32_t RecordedValid,
                                   const RKG_DISP_WIN_GEOM *Recorded, uint32_t SrcW, uint32_t SrcH, uint32_t SrcPitch,
                                   uint32_t Scaling, uint64_t Win, uint32_t AppliedPitch, RKG_DISP_WIN_GEOM *OutGeom,
                                   uint32_t *OutSource);
uint32_t RkgDispCalcSetTimingPathStatus(uint32_t Update, uint32_t Unsupported, uint32_t CommitOk,
                                        uint32_t Port0WakeFailed);
uint32_t RkgDispCalcPort0DiscDispatch(uint32_t Pending, uint32_t DdiInFlight, uint32_t Stopping,
                                      uint32_t HpdThreadRunning);
const char *RkgDispCalcPort0DiscSourceName(uint32_t Source);
const char *RkgDispCalcPort0DiscContextName(uint32_t Context);
uint32_t RkgDispCalcResumePort0FailAction(uint32_t RetryStopped, uint32_t PowerFailDisc, uint32_t LeftOff,
                                          uint32_t Connected);
// 接管时等一次 VP2 提交位的结果（RkgDispCalcPort0TakeoverStandby 的第三个入参，RkgDispCalcPort0TakeoverProbe 判要不要等）。
#define RKG_DISP_P0TAKE_PROBE_NONE     0u   // 没有等：DSP_CTRL 带待机位，或 PHY0 的结论不是 UNREAD
#define RKG_DISP_P0TAKE_PROBE_FRAME    1u   // 等到了：只发 VP2 的 CFG_DONE，提交位在等待预算内自清（VP2 在出帧）
#define RKG_DISP_P0TAKE_PROBE_NOFRAME  2u   // 等满预算提交位仍没自清，或提交没能发出（按不出帧处理）
uint32_t RkgDispCalcPort0TakeoverProbe(uint32_t DspCtrl, uint32_t SnapPhyVerdict);
uint32_t RkgDispCalcPort0TakeoverStandby(uint32_t DspCtrl, uint32_t SnapPhyVerdict, uint32_t Probe);
const char *RkgDispCalcPort0TakeoverWhy(uint32_t DspCtrl, uint32_t SnapPhyVerdict, uint32_t Probe);
uint32_t RkgDispCalcOvlWaitVps(uint32_t CfgDone, uint32_t SelfVp, uint32_t IdleVps);
uint32_t RkgDispCalcReadyMask(uint32_t FwScanUsable, uint32_t Port0LeftOff, uint32_t Port0VpStandby, uint32_t Port1Lit,
                              uint32_t DpLit);
uint32_t RkgDispCalcOffTargetReportable(uint32_t Kind, uint64_t ScanPa, uint32_t ScanRefused, int32_t ScanSeq,
                                        int32_t CommitSeq, uint64_t *OutPa);
uint32_t RkgDispCalcSetTimingPort0Unlit(uint32_t Update, uint32_t Active, uint32_t FirstPortModeset, uint32_t PortOff,
                                        uint32_t Connected, uint32_t Port0VpStandby, uint32_t Port0LeftOff);
uint32_t RkgDispCalcRestoreStopReadEdid(uint32_t FirstPortModeset, uint32_t SnapValid, uint32_t EdidValid);
uint32_t RkgDispCalcPort0NotScanning(uint32_t PortPowerOff, uint32_t Port0LeftOff, uint32_t Port0VpStandby);
uint32_t RkgDispCalcVp2Scanning(uint32_t FwScanUsable, uint32_t PortPowerOff, uint32_t Port0LeftOff,
                                uint32_t Port0VpStandby, uint32_t DspCtrl);
uint32_t RkgDispCalcPort0CursorLateBind(uint32_t HwCursor, uint64_t CursorPa, uint32_t Bound, uint32_t Failed,
                                        uint32_t Port0NotScanning);
uint32_t RkgDispCalcPort0DeskBackMst(uint32_t NoScan, uint32_t ClusterMst, uint64_t FwScanPa);
// 整组写回那一笔提交前 ESMART2 的扫描地址这一笔的结果（RkgDispModeRestoreCommit 的 *Mst，RkgDispCalcRestoreMst 给前四档
// 里除 FAILED 之外的三档与 NOTDESK）。
#define RKG_DISP_RESTORE_MST_WRITTEN   0u   // 写了 FwScanPa，与窗口同一笔提交
#define RKG_DISP_RESTORE_MST_ALREADY   1u   // 本来就在扫固件帧缓冲，没写
#define RKG_DISP_RESTORE_MST_NOFW      2u   // 没接管（FwScanPa 不可用），没写
#define RKG_DISP_RESTORE_MST_FAILED    3u   // 写失败（偏移越出 VOP2 主窗）
#define RKG_DISP_RESTORE_MST_NOTDESK   4u   // 保持当前模式那一档、桌面记录不是 ESMART2：ESMART2 不是桌面窗口，没写
uint32_t RkgDispCalcRestoreMst(uint32_t DeskOnly, uint32_t DeskWin, uint64_t OldPa, uint64_t FwScanPa);
uint32_t RkgDispCalcStopHandoverNoScanWrite(uint64_t CurPa, uint64_t CachedPa, uint64_t FwScanPa);
uint32_t RkgDispCalcWbKeptCursorLateBind(uint32_t Kind);
// ---- 停机交回的失败注入（纯函数在 dispout_calc.c 末尾；单测 D159） -------------------------------------------------------
// 交回的失败一支（'port 0 release FAILED'）在开发板上造不出来：它只在写回没读回确认时走到，而硬件读回总是确认。
// 测试开关 Parameters\HandbackFailAt（device.c 的 GpuReadHandbackFailAt 在 StartDevice 读一次，缺省 0 = 关）让
// RkgDispStopHandover 的写回这一步按没读回确认处理：一笔不写、读回保持当前地址，然后走已有的失败分支（置
// Dev->Leaked、计一块扫描块泄漏、写 E 行）。取值 1、2 只在这两支日志之间选一个回滚结论。
#define RKG_DISP_HBFAIL_OFF      0u   // 0 = 关（没有这个值、读不出、类型不对也一样）
#define RKG_DISP_HBFAIL_WB_OK    1u   // 写回一步判没确认，报告回滚确认（VOP2 可能还在扫旧地址）
#define RKG_DISP_HBFAIL_WB_NORB  2u   // 写回一步判没确认，报告回滚也没确认（地址未知，重启开发板）
#define RKG_DISP_HBFAIL_POINTS   2u   // 合法的注入点上限
// 参数键的值归一成注入点：1..RKG_DISP_HBFAIL_POINTS 原样返回，0 与其它值返回 RKG_DISP_HBFAIL_OFF（调用方按 0 与非法分别记日志）。
uint32_t RkgDispCalcHandbackFailPoint(uint32_t Value);
// 本次开机第一次读到注入值的判定（与 StartFailAt 同一依据）：持久状态键里的标记 Mark 与本次开机 Boot 不等、且进程内缓存
// 也不说本次开机已处理过（CacheDone）时返回 1，调用方把参数键里的值按上一次开机留下的处理并写下标记。MarkOk 为 0 表示
// 标记读不出来（当作不等）。纯函数，任意 IRQL。
uint32_t RkgDispCalcHandbackFailStale(uint32_t Boot, uint32_t Mark, uint32_t MarkOk, uint32_t CacheDone, uint32_t CacheBoot);
// 写回这一步是否按没读回确认处理（Armed 为 1、2 时返回 1）；以及报告的回滚结论是否为确认（Armed 为 1 时返回 1）。纯函数。
uint32_t RkgDispCalcHandbackFailWriteback(uint32_t Armed);
uint32_t RkgDispCalcHandbackFailRollback(uint32_t Armed);
uint32_t RkgDispCalcResumePort0Standby(uint32_t DspCtrl, uint32_t PhyLive);
uint32_t RkgDispCalcVisCloseAction(uint32_t PortReady, uint32_t VpStandby, uint32_t WinEnabled, uint32_t CfgPending);
uint32_t RkgDispCalcDpDeskCloseAction(uint32_t WinEnabled, uint32_t MstNonzero, uint32_t CfgPending, uint32_t VpStandby);
uint32_t RkgDispCalcDpDeskCloseWrites(RKG_DISP_WIN_WRITE *Out, uint32_t Max);
uint32_t RkgDispCalcDpLitCloseNeed(uint64_t ScanPa, uint32_t WinEnabled);
const char *RkgDispCalcDpCloseActionName(uint32_t Action);
uint32_t RkgDispCalcMpoAllOffDesk(uint32_t DeskWinOn, uint32_t PortReady, uint32_t MmuReady, uint64_t DeskScanAddr,
                                  uint64_t ApertureBase, uint64_t ApertureSize);
const char *RkgDispCalcMpoAllOffDeskName(uint32_t Desk);
// 平面全关时交给 RkgDispCalcMpoAllOffPlan 的 VpStandby 一项。第一个口取停扫描同一判据（RkgDispCalcVp2Scanning）的反值，
// 第二个口只看 VP1 DSP_CTRL 的待机位 bit31。Scanning 只在第一个口用（RkgDispVpScanning 对 VP2 的结论），DspCtrl 只在
// 第二个口用。纯函数，任意 IRQL。
uint32_t RkgDispCalcMpoAllOffVpStandby(uint32_t Port, uint32_t Scanning, uint32_t DspCtrl);
uint32_t RkgDispCalcMpoAllOffClass(uint32_t CloseMask, uint32_t KeepMask, uint32_t IdleMask);
uint32_t RkgDispCalcMpoAllOffPlan(const RKG_DISP_MPO_ALLOFF_IN *In, RKG_DISP_MPO_ALLOFF_PLAN *Out);
uint32_t RkgDispCalcTdrScanClose(const RKG_DISP_TDR_CLOSE_IN *In, RKG_DISP_TDR_CLOSE_PLAN *Out);
uint32_t RkgDispCalcVopMmuFaultTestWin(uint32_t SwitchVal, uint32_t Port, uint32_t DeskWin);
uint32_t RkgDispCalcVopMmuFaultTestPlan(uint32_t SwitchVal, uint32_t MmuReady, uint32_t AlreadyDone, uint32_t Port,
                                        uint32_t PortScanning, uint32_t DeskWin, uint32_t CandidateWinEn,
                                        RKG_DISP_FAULTTEST_PLAN *Out);
void RkgDispCalcCchgInit(RKG_DISP_CCHG_QUEUE *Q);
uint32_t RkgDispCalcCchgPush(RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Status, uint32_t LinkTargetType,
                             uint64_t *OutId);
uint32_t RkgDispCalcCchgPop(RKG_DISP_CCHG_QUEUE *Q, RKG_DISP_CCHG_ENTRY *Out);
uint32_t RkgDispCalcCchgLast(const RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Class, uint32_t *OutStatus,
                             uint64_t *OutId);
uint64_t RkgDispCalcCchgLinkId(RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Status);
void RkgDispCalcCchgLinkSet(RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Status, uint64_t Id);
uint32_t RkgDispCalcCchgNeedsQueue(uint32_t HaveLast, uint32_t LastStatus, uint32_t Status);
uint32_t RkgDispCalcCchgMonStatus(uint32_t Reported);
uint32_t RkgDispCalcCchgLinkType(uint32_t Uid);
const char *RkgDispCalcCchgStatusName(uint32_t Status);
const char *RkgDispCalcCchgDetectTypeName(uint32_t Type);
const char *RkgDispCalcCchgDetectWhyName(uint32_t Why);
uint32_t RkgDispCalcCchgDetect(uint32_t Type, uint32_t Target, uint32_t HpdOn, uint32_t ReportedMask,
                               uint32_t *OutAction, uint32_t *OutWalk, uint32_t *OutWhy);
uint32_t RkgDispCalcCchgIndicate(uint32_t Hooked, uint32_t HpdOn, uint32_t HaveLast, uint32_t LastStatus,
                                 uint32_t Status);
uint32_t RkgDispCalcCchgEnablePick(uint32_t PendingSet, uint32_t PendingStatus, uint32_t Sampled);
uint32_t RkgDispCalcCchgPollDiff(const RKG_DISP_CCHG_QUEUE *Q, uint32_t ReportedMask, uint32_t ConnectedMask,
                                 uint32_t *OutGivenOn);
uint32_t RkgDispCalcConnChangeHook(uint32_t Switch, uint32_t SetTimingsHooked);
uint32_t RkgDispCalcEngineResetPlan(const RKG_DISP_RST_IN *In, RKG_DISP_RST_PLAN *Out);
const char *RkgDispCalcEngineResetName(uint32_t Code);
const char *RkgDispCalcEngineResetStepName(uint32_t Step);
uint32_t RkgDispCalcEngineResetKept(const uint32_t Before[RKG_DISP_RST_RB_COUNT],
                                    const uint32_t After[RKG_DISP_RST_RB_COUNT], uint32_t *ChangedMask);
uint32_t RkgDispCalcEngineResetSaveOff(uint32_t Index);
uint32_t RkgDispCalcEngineResetRestore(const uint32_t Before[RKG_DISP_RST_RB_COUNT],
                                       const uint32_t After[RKG_DISP_RST_RB_COUNT], uint32_t LitMask,
                                       RKG_DISP_RST_RESTORE *Out);
uint32_t RkgDispCalcEngineResetRestoreWrites(const uint32_t Saved[RKG_DISP_RST_SAVE_COUNT], RKG_DISP_BASE_WRITE *W,
                                             uint32_t Cap);
const char *RkgDispCalcEngineResetActName(uint32_t Act);
uint32_t RkgDispCalcPwrEnsureDecide(uint32_t Reported, uint32_t Started, uint32_t Stopped, uint32_t Held, uint32_t Ctx,
                                    uint32_t AdapterDown);
uint32_t RkgDispPwrAllOff(const RKG_DISP_PD_OFF_IN *In);
uint32_t RkgDispCalcPwrPdOffPlan(const RKG_DISP_PD_OFF_STATE *In, RKG_DISP_PD_OFF_PLAN *Out);
const char *RkgDispCalcPwrPdOffName(uint32_t Action);
uint32_t RkgDispCalcPwrPdOnWrites(uint32_t Cur, RKG_DISP_PD_WRITE *Out);
uint32_t RkgDispCalcPwrF1Verdict(uint32_t Status);
const char *RkgDispCalcPwrF1VerdictName(uint32_t Verdict);
// <<< gen-disp-calc-decls end >>>

// 第一个口一次提交要不要写寄存器的原因（RkgDispCalcPort0Change 的 *Why）。原型段由 tools/gen-disp-calc-decls.py 按
// dispout_calc.c 的定义生成、只放原型：定义紧跟在另一个函数体之后（前一行是 `}`）的几个原型生成器收不到，写在这里。
uint32_t RkgDispCalcScaleSupport(uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, uint32_t DstW, uint32_t DstH);
#define RKG_DISP_P0CHG_WHY_SAME    0u   // 生效时序、窗口几何与源号都相同：一笔不写
#define RKG_DISP_P0CHG_WHY_TIMING  1u   // 生效时序（含像素时钟与线路格式）不同：做六步
#define RKG_DISP_P0CHG_WHY_SOURCE  2u   // 时序相同、源号变了：按新源的主表面重写桌面窗口
#define RKG_DISP_P0CHG_WHY_WINDOW  3u   // 时序与源号相同、窗口几何不同（或提交前没有几何记录）：重写桌面窗口

// 源 2（目标 2，DP）桌面缓冲的记录：翻页写成之后记下这块缓冲的布局、格式、分配宽高与行距（dispout_flip.c 的
// RkgDispFlipDp 一支），点亮 VP0 在写 CLUSTER0 的窗口之前按扫描地址取回（dispout_vop2.c 的 RkgDispDpLightUp）。
// 记录只有源 2 一个使用者，按扫描地址匹配；写与读之间的并发用序号挡（写到一半的记录不回）。
// 返回 1 = 记下的地址与 Pa 相同，五个出参已填；返回 0 = 没有同一地址的记录（调用方按线性、提交模式的宽高与行距写）。
// 实现不在 dispout_calc.c（那里只有纯函数），原型放这里是因为 dispout.h 包含本头、内核各文件都看得到。
uint32_t RkgDispFlipDpSurface(uint64_t Pa, uint32_t *Layout, uint32_t *Format, uint32_t *BufW, uint32_t *BufH,
                              uint32_t *Pitch);

// 受控页错误注入开关 Parameters\VopMmuFaultTest 的内核侧触发入口（实现在 dispout_core.c，dispout_vidpn.c 在源置为
// 可见、口已在出帧时调一次；开关不为 1 或本次启动已触发过时直接返回）。
void RkgDispFaultTestTry(void *Disp, uint32_t Port);
#endif  // _NTDDK_ || RKG_DISP_CALC_PROTOTYPES

// 视频端口时序写表的笔数按模式定：逐行 5 笔（四个时序寄存器加 PRE_SCAN_HTIMING），隔行 7 笔（再加
// DSP_VS_ST_END_F1 与 DSP_VACT_ST_END_F1）。RkgDispCalcVpTiming 回实际笔数，调用方按返回值写；写表缓冲按最大
// 7 笔开（RKG_DISP_VP_TIMING_WRITES）。
#define RKG_DISP_VP_WRITE_COUNT    5u
#define RKG_DISP_VP_WRITE_MAX      7u

// ---- 每口的就绪结论（RkgDispCalcReadyLine） ----------------------------------------------------------------
// 驱动在接上、提交与换模式之后一帧之内按事件结束时读到的事实组装一行结论，同一行经 Escape 0xE0E 随时读回
// （gpudiag ports）。对象的编号是目标号，格式见 docs/display/monitors/hotplug/reference.md 的"结论行"：
//   就绪：  port <n>: ready in <ms> ms (receiver <名>, preferred <w>x<h>@<hz>, committed <w>x<h>@<hz>, scan ok)
//   未就绪：port <n>: not ready: <步骤> <原因> (receiver ..., committed ..., scan ...)
// 组装的输入全部是已经读到的字段，纯函数不判硬件；没有 EDID 时接收端写 unknown、首选与生效都写 none。
// 两个原型写在这里而不是生成段：定义在文件末尾、紧跟在另一个函数体之后，生成器收不到（与它上面那条说明同一原因）。
#define RKG_DISP_READY_LINE_CHARS   256u
#define RKG_DISP_READY_NAME_CHARS   16u   // 接收端名（EDID 0xFC 最长 13 字符 + NUL）
#define RKG_DISP_READY_REASON_CHARS 64u   // 未就绪的原因，NUL 结尾

typedef struct _RKG_DISP_READY_IN {
  uint32_t Port;                 // 目标号：0 = 第一个口，1 = 第二个口
  uint32_t Ready;                // 1 = 这一行是就绪
  uint32_t ElapsedMs;            // 从事件开始到结论的用时（毫秒）
  uint32_t Step;                 // 未就绪停在的步骤（RKGPU_DISP_READY_STEP_*）
  uint32_t Connected;            // 1 = 口接着显示器
  uint32_t ScanOk;               // 1 = 扫描正常（口在出帧）
  uint32_t HasEdid;              // 1 = 接收端名与首选模式有效
  uint32_t PreferredW;
  uint32_t PreferredH;
  uint32_t PreferredHz;
  uint32_t CommittedW;           // 生效模式；0x0 = 没有点亮
  uint32_t CommittedH;
  uint32_t CommittedHz;
  char     Receiver[RKG_DISP_READY_NAME_CHARS];   // NUL 结尾；空串按 unknown
  const char *Reason;            // 未就绪的原因；就绪或没有时可以为 NULL
} RKG_DISP_READY_IN;

const char *RkgDispCalcReadyStepName(uint32_t Step);
uint32_t RkgDispCalcReadyLine(const RKG_DISP_READY_IN *In, char *Out, uint32_t OutChars);

// ---- 真 UEFI 帧缓冲的易失记录（打包、解包、兼容规则是纯函数） ----------------------------------------------------
// 接管时第一次确定合法的扫描地址（回执的 PhysicAddress，或第一次读回的 ESMART2 MST）之后，把它与那一刻的初始
// 回执几何一起写进设备硬件键下的易失子键（REG_BINARY，值名见 dispout.h 的 RKG_DISP_FWSCAN_STORE_VALUE）。
// 用途：VP2 待机热重载之后 ESMART2 的 MST 可能是旧 VOP 光圈的 IOVA（Windows 管的 RAM），这时用记录里的地址与几何
// 把固件帧缓冲找回来；易失是给整机重启用的——重启之后不留，它要跨的是驱动映像重载与同映像内的设备重启。
// 尺寸必须与地址一起存：热重载之后系统给的活动时序（例如 4K）可能不是这块固件缓冲的尺寸，按活动时序算停机清黑
// 会把 31.6 MiB 写到缓冲之外。
#define RKG_DISP_FWSCAN_MAGIC        0x4B535746u   // 记录开头的标识（'F' 'W' 'S' 'K'）
#define RKG_DISP_FWSCAN_VERSION      1u            // 记录的版本（这份映像写的版本，读回只认它）
#define RKG_DISP_FWSCAN_BYTES        40u           // 一条记录的字节数
// 离线布局（逐字节小端，与结构体的对齐和填充无关）：+0 标识、+4 版本、+8 长度、+12 Have、+16 宽、+20 高、
// +24 行距、+28 格式、+32 物理地址的低 32 位、+36 高 32 位。
typedef struct _RKG_DISP_FWSCAN_REC {
  uint32_t Have;          // 1 = 有一条可用记录（解包成功时为 1；打包时由调用方给 1）
  uint32_t Width;         // 初始回执的宽（与 Pa 上的固件帧缓冲配对）
  uint32_t Height;        // 初始回执的高
  uint32_t Pitch;         // 初始回执的行距（固件 GOP 的行距 = 宽 × 4）
  uint32_t ColorFormat;   // 初始回执的格式（21 / 22 两种 32 位 RGB）
  uint64_t Pa;            // 验证通过的扫描地址（固件帧缓冲的基址）
} RKG_DISP_FWSCAN_REC, *PRKG_DISP_FWSCAN_REC;

// 打包与解包（PASSIVE 之外的纯代码，可任意 IRQL）。Pack 回写了的字节数（缓冲不够或入参为空回 0），总写版本 1；
// Unpack 回 1 = 是一条完整记录，0 = 不是本驱动的记录或长度不对（调用者当"读不到"）。
uint32_t RkgDispCalcFwScanPack(const RKG_DISP_FWSCAN_REC *In, void *Buf, uint32_t Size);
uint32_t RkgDispCalcFwScanUnpack(const void *Buf, uint32_t Size, RKG_DISP_FWSCAN_REC *Out);
// 解包不成的原因码（日志里写出原因的取值）。
#define RKG_DISP_FWSCAN_WHY_OK       0u   // 是一条完整记录
#define RKG_DISP_FWSCAN_WHY_NULL     1u   // 缓冲为空
#define RKG_DISP_FWSCAN_WHY_SHORT    2u   // 值的字节数不够一条记录
#define RKG_DISP_FWSCAN_WHY_MAGIC    3u   // 标识不是本驱动写的（不是 'F' 'W' 'S' 'K'）
#define RKG_DISP_FWSCAN_WHY_VERSION  4u   // 版本不是本驱动认识的
#define RKG_DISP_FWSCAN_WHY_LEN      5u   // 记录里写的长度不是一条记录的字节数
#define RKG_DISP_FWSCAN_WHY_COUNT    6u
uint32_t RkgDispCalcFwScanWhy(const void *Buf, uint32_t Size);
const char *RkgDispCalcFwScanWhyName(uint32_t Why);

// 记录里的几何能不能描述本次的固件帧缓冲（回 1 = 可以用记录里的地址）。规则：
//   * 记录自身要有效：宽高非 0、行距 ≥ 宽 × 4、格式是 A8R8G8B8(21) 或 X8R8G8B8(22)、Have 为 1；
//   * 本次回执几何有效（宽、高都非 0）时要求四项逐项相同——热重载之后的活动时序可能不是固件缓冲的尺寸
//     （4K 活动时序当 1080p 缓冲算会把 31.6 MiB 清到缓冲之外），尺寸不一致就不许用记录里的地址；
//   * 本次回执几何无效（宽或高为 0）时没有可比的尺寸，记录自身有效即可。
uint32_t RkgDispCalcFwScanCompatible(const RKG_DISP_FWSCAN_REC *Rec, uint32_t CurWidth, uint32_t CurHeight,
                                     uint32_t CurPitch, uint32_t CurFormat);

// 扫描地址从哪儿来（RkgDispScanAddrTake 的结论与返回码）。顺序是回执的 PhysicAddress → 易失记录 → ESMART2
// 的 MST，三者都必须经过 RkgDispPaRamCheck 确认不与 Windows 管的物理内存重叠；全不满足时不接管。
#define RKG_DISP_SCAN_SRC_NONE       0u   // 没有接管：FwScanPa 保持 0
#define RKG_DISP_SCAN_SRC_ACQUIRE    1u   // 回执的 PhysicAddress（真实的 UEFI 帧缓冲）
#define RKG_DISP_SCAN_SRC_STORED     2u   // 易失记录里的地址（本次开机第一次验证通过的那个）
#define RKG_DISP_SCAN_SRC_MST        3u   // 读回的 ESMART2 MST（原来唯一的一条路）
#define RKG_DISP_SCAN_SRC_COUNT      4u
const char *RkgDispCalcScanSrcName(uint32_t Src);

#endif  // DISPOUT_CALC_H
