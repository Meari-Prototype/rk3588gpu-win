// dispout_hpd.h：热插拔的去抖状态机与轮询周期（纯头，不依赖内核头）。
// 文档：DSP-MON-HPD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 一个 PASSIVE 系统线程每 RKG_DISP_HPD_POLL_MS 读一次 SYS_GRF+0x384 bit24（hdmi1 的 HPD 电平）；
//   * 每来一个采样步进一次状态机：连续 N 个相同采样、且与稳定态不同，才翻转稳定态并报一次变化。
//     单个毛刺（夹在两个相同采样之间的异值）不翻转。N = 2 时稳定态变化最迟在两个轮询周期后报出
//     （250 ms × 2 = 500 ms；开发板实测拔约 1 s、插约 0.3 s 报出，主要延迟不在轮询）。
//
// 两个口共用一个去抖器 RkgDispHpdDebStepN（第二个口两个方向都要 2 个采样，第一个口拔掉要 8 个）。
// 本头的去抖部分只有 C 内建类型，主机单测（test/hosttest_disp.c）直接包含它测状态机；纯函数的原型在
// dispout_calc.h。守护那一步的判据、第二个口两个测试开关（HdmiTestMask 的 HPD 掩码与 bit9 上升沿、EdidTestPort1
// 的受理判据）也是纯函数，实现在 dispout_calc.c，所以本头要 uint32_t（同一份做法见 dispout_edid.h：
// 内核态它是内建 typedef，用户态取 <stdint.h>）。常量与寄存器地址见 dispout_regs.h 的 SYS_GRF 一节，本头不重复。
#pragma once

#include "rk3588gpu_wddm.h"   // uint32_t：守护一步的入参与返回值用它，与 dispout_calc.c 的定义同型

// 引脚分配的三个 DFP 值取自 usbc/usbc_dpif.h 的 USBC_PIN_ASSIGNMENT_C/D/E，DP 的快照判据按它们判"接着显示器"。
// 完整内核头（_NTDDK_）与用户态都能包含它；内核态的纯函数编译单元（dispout_calc.c）不含 ntddk.h，而 usbc 头的
// 内核段要 INTERFACE 类型，那里不能包含，只能补同值。
#if defined(_NTDDK_) || !defined(_KERNEL_MODE)
#include "../usbc/usbc_dpif.h"
#else
#define USBC_PIN_ASSIGNMENT_C 3u
#define USBC_PIN_ASSIGNMENT_D 4u
#define USBC_PIN_ASSIGNMENT_E 5u
#endif

// 轮询周期（毫秒）。250 ms：两个周期 500 ms 内发现变化，对 60 Hz 的桌面切换够快。
#define RKG_DISP_HPD_POLL_MS   250u

// ---- 第二个口 SCDC 的每秒守护 ----------------------------------------------------------------------------------------
// 显示器自己关掉再上电（HPD 没掉）时，它那一侧的 TMDS 配置位会清零，源端还在扰码，画面就解不出来。
// 热插拔线程本来每 RKG_DISP_HPD_POLL_MS 醒一次，守护不另起线程或定时器：每 RKG_DISP_HPD_WATCH_TICKS 次醒
// 守护一拍（250 ms × 4 = 1 s，与 Linux 每 1000 ms 读一次 0x21 同一节拍
// [网页: drivers/gpu/drm/display/drm_hdmi_helper.c 的 DRM_HDMI_SCDC_POLL_DELAY_MS]）。
#define RKG_DISP_HPD_WATCH_PERIOD_MS  1000u
#define RKG_DISP_HPD_WATCH_TICKS      (RKG_DISP_HPD_WATCH_PERIOD_MS / RKG_DISP_HPD_POLL_MS)

// 守护一步的三个动作（RkgDispCalcScdcWatchStep 的返回值）。
#define RKG_DISP_WATCH_SKIP     0u   // 不守护：控制器与显示器一个偏移都不访问
#define RKG_DISP_WATCH_READ     1u   // 只读 0x20、0x21、0x40 并判健康，不写
#define RKG_DISP_WATCH_REWRITE  2u   // 重写显示器的两位：只动 0x20，不访问源端的 SCRAMB_CONFIG0
#define RKG_DISP_WATCH_COUNT    3u   // 三个动作之外第一个没有定义的值（单测按它核对返回值域）

// Health 入参里两个不是判定结果的取值。真正的判定结果见 dispout_hdmiqp.h 的 RKG_DISP_SCDC_HEALTH_*，
// 本头不重复列，判据只有 RkgDispCalcScdcHealth 那一处。
#define RKG_DISP_WATCH_NO_READ      0xFFu   // 读之前那一问：只知道扰码状态、在不在出图、显示器关没关
#define RKG_DISP_WATCH_READ_FAIL    0xFEu   // 三项读数没读全：判不出健康，不写显示器的 SCDC
// 本口控制器的时钟关着（恢复或关输出途中），DDC 入口一个高位偏移都没访问就回来了。这一拍跳过、
// 连续次数清零，不写日志：这不是显示器的问题，下一次点亮之后守护重新开始一段。
#define RKG_DISP_WATCH_CLOCK_OFF    0xFDu
// 三项读全了，但 0x20 或 0x21 的保留位不是 0（RkgDispCalcScdcByteValid 判不合规范）。判不出健康，
// 只读、不重写，连续次数加 1：按不可信的读数重写，会在 DDC 读坏的时候每秒写一次显示器。
#define RKG_DISP_WATCH_READ_INVALID 0xFCu
// 读三项的途中 HPD 是低的（DDC 入口回"没接"，一笔总线事务都没发）。常见于显示器进扰码模式后自己撤销 HPD
// 几百毫秒：这一拍没读到显示器，既不是异常也不是健康。只读、不写，连续次数不变：不算进一段异常，也不打断
// 已经在计的一段；真拔线时热插拔线程随后关输出，守护经门禁判定跳过并清零。
#define RKG_DISP_WATCH_HPD_LOW      0xFBu

// ---- 第二个口的测试开关 ---------------------------------------------------------------------------------------------
// HdmiTestMask（REG_DWORD，缺省 0）用两位代替插拔与显示器重新上电，都只作用于第二个口：
//   * bit1：端口 1 的 HPD 按低读。线程的采样、开机播种与上电前提核对里的 HPD 位都经 RkgDispCalcHpdMasked，
//     所以"守护以为拔了"与"点亮那一路以为还接着"不会同时出现。第一个口的读数与行为不受这个开关影响。
//   * bit9：每次由 0 变 1 时清一次端口 1 显示器的 SCDC 0x20（写 0），模拟显示器重新上电而 HPD 没掉。
//     动不写这一格由 RkgDispCalcTestBitRising 判，做不做仍由上面守护的那份门禁判定定（见 dispout_hpd.c 的注释）。
//   * bit10：端口 1 的每笔 SCDC 读事务多写一行 I2CM 原值（disp.ddc: scdc diag），供开发板查读回。
//     不改任何一笔寄存器访问，只多读一次 RDDATA。
//   * bit11：端口 1 的 SCDC 事务不做开头那一笔丢弃读（那笔丢弃读用于丢掉第一次读回的旧值），
//     只供与 bit10 一起对照。
// 其余位不起作用。源端关扰码与清显示器 SCDC 时判的是 HPD 的原始电平位，不经这个掩码：测试开关模拟拔线时
// 显示器其实还连着。
#define RKG_DISP_HDMI_TEST_BIT_HPD_LOW_PORT1  0x2u    // bit1：端口 1 的 HPD 按低读
#define RKG_DISP_HDMI_TEST_BIT_SCDC_CLEAR     0x200u  // bit9：上升沿清一次端口 1 显示器的 0x20
#define RKG_DISP_HDMI_TEST_BIT_SCDC_DIAG      0x400u  // bit10：端口 1 的 SCDC 读写诊断行
#define RKG_DISP_HDMI_TEST_BIT_SCDC_NO_FLUSH  0x800u  // bit11：端口 1 的 SCDC 事务不做丢弃读（只供对照）

// EdidTestPort1（REG_BINARY）的受理判据：注册表里那份 EDID 顶掉第二个口读到那一份之前先过三格。
// 长度按整块算：128 的整数倍、最短一块、最长不超过目标缓存（下面两个界的出处见它们自己的注释）。
#define RKG_DISP_EDID_TEST_MIN_BYTES  128u   // = dispout_edid.h 的 RKG_DISP_EDID_BLOCK_SIZE
#define RKG_DISP_EDID_TEST_MAX_BYTES  512u   // = dispout.h 的 RKG_DISP_EDID_MAX（目标缓存的大小）

#define RKG_DISP_EDID_TEST_OK         0u     // 三格都过：替换第二个口的缓存
#define RKG_DISP_EDID_TEST_BAD_TYPE   1u     // 类型不是 REG_BINARY：按没设这个值处理
#define RKG_DISP_EDID_TEST_BAD_LEN    2u     // 长度不在 [128, 512] 或不是 128 的整数倍：同上
#define RKG_DISP_EDID_TEST_BAD_EDID   3u     // 长度对但整份校验不过：不替换，记 W
#define RKG_DISP_EDID_TEST_COUNT      4u

// ---- 第一个口的插拔检测 ---------------------------------------------------------------------------------------------
// 开关 Port0Hotplug（REG_DWORD，缺省 1）：1 = 热插拔线程也采第一个口的 HPD（SYS_GRF +0x384 bit16），去抖后报给系统，
// 接上时重读 EDID；0 = 第一个口恒报连接、不采样，寄存器访问不变。
// 去抖用下面的计数状态机（连续 N 个相同采样、且与稳定态不同才翻转），N 按口与方向取：第二个口两个方向都是 2 个；
// 第一个口接上 2 个，拔掉 8 个（2 s）：第一个口接着远程验收用的采集卡，误报拔掉会让系统把它移出拓扑。
#define RKG_DISP_HPD_MIN_SAMPLES        2u   // 任何口的去抖都不短于 2 个采样
#define RKG_DISP_HPD_PORT1_SAMPLES      2u   // 第二个口两个方向：2 × 250 ms
#define RKG_DISP_HPD_PORT0_ON_SAMPLES   2u   // 第一个口接上：2 × 250 ms
#define RKG_DISP_HPD_PORT0_OFF_SAMPLES  8u   // 第一个口拔掉：8 × 250 ms = 2 s

typedef struct _RKG_DISP_HPD_DEB_N {
  int      Stable;  // 去抖后的稳定态（0/1；-1 = 未初始化）
  int      Last;    // 上一个采样（0/1；-1 = 未初始化）
  uint32_t Run;     // Last 连着出现了几次
} RKG_DISP_HPD_DEB_N, *PRKG_DISP_HPD_DEB_N;

#define RKG_DISP_HPD_DEB_N_INIT { -1, -1, 0u }

// 步进一次。返回 -1 = 稳定态未变；否则 = 翻过去的新稳定态（0/1），调用方负责记日志与处置，再通知系统。
// 未初始化时第一个采样只播种（不通知）：开机电平就是初始稳定态，开机不该报一次"刚插上"。
// NeedOn / NeedOff 是翻到 1 / 翻到 0 要的连续采样数，小于 RKG_DISP_HPD_MIN_SAMPLES 时按它算。
static __inline int
RkgDispHpdDebStepN (RKG_DISP_HPD_DEB_N *Deb, int Sample, uint32_t NeedOn, uint32_t NeedOff)
{
  uint32_t Need;

  if (Sample != 0 && Sample != 1) {
    return -1;                     // 非法采样按"无变化"处理，不动状态
  }
  if (Deb->Stable < 0 || Deb->Last < 0) {
    Deb->Stable = Sample;          // 播种：开机电平就是初始稳定态
    Deb->Last = Sample;
    Deb->Run = 1u;
    return -1;
  }
  if (Sample == Deb->Last) {
    if (Deb->Run != 0xFFFFFFFFu) {
      Deb->Run++;
    }
  } else {
    Deb->Last = Sample;
    Deb->Run = 1u;
  }
  if (Sample == Deb->Stable) {
    return -1;
  }
  Need = (Sample != 0) ? NeedOn : NeedOff;
  if (Need < RKG_DISP_HPD_MIN_SAMPLES) {
    Need = RKG_DISP_HPD_MIN_SAMPLES;
  }
  if (Deb->Run < Need) {
    return -1;
  }
  Deb->Stable = Sample;
  return Sample;
}

// ---- 第二个口的 HPD 脉冲 ------------------------------------------------------------------------------------------
// 显示器会自己把 HPD 拉低不到 1 s 再放回高。Pixio 的开发板实测：第二个口关闭之后 750 与 800 ms，从无信号收到信号之后
// 631、642、679 ms，点亮之后 504 与 796 ms。按拔插处置时系统会提交不含目标 1 的拓扑。HDMI 规范把 HPD 拉低至少 100 ms
// 作为显示器通知"EDID 可能变了"的手段 [推断]（本地没有规范原文）。
// 规则只有两档，不看拓扑、点亮状态与显示器电源：去抖后的低电平在 RKG_DISP_HPD_PULSE_MS 内回到高，按"EDID 可能变了"
// 重读 EDID 与缓存比对，不同才按一次拔插上报；超过阈值按拔掉上报。
// 无参考：厂商驱动只按方向延时（接上 150 ms、拔掉 20 ms）后调 drm_helper_hpd_irq_event，短拉低也按拔掉报
// [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:1028-1040、1140-1196]。本驱动的两档规则依据是
// 上面的开发板实测：阈值取 2000 ms，大于实测最长的脉冲 800 ms，小于实测真拔线的低电平 11 289 ms。
#define RKG_DISP_HPD_PULSE_MS         2000u    // 低电平不超过它又回到高：显示器自己的脉冲

// 一个去抖后的稳定态变化（或压着的一段的这一拍）怎么处置。Connected = 新的稳定态（压着的一段每拍按 0 问）；
// LowMs = 这一段原始低电平的时长（毫秒，从原始电平变低算到这一拍或回到高的那一拍）；Pending = 这一段低电平压着、
// 还没按拔掉上报。
#define RKG_DISP_HPD_PULSE_CONNECT   0u   // 接上：读 EDID，报接上
#define RKG_DISP_HPD_PULSE_DEFER     1u   // 低电平还没超过阈值：先不动，下一拍再看
#define RKG_DISP_HPD_PULSE_IGNORE    2u   // 低电平没超过阈值又回到高：重读 EDID 比对，相同不报
#define RKG_DISP_HPD_PULSE_UNPLUG    3u   // 低电平超过阈值：按拔掉处置并报断开
#define RKG_DISP_HPD_PULSE_REPLUG    4u   // 压着的一段在这一拍才知道超过阈值、且已回到高：先按拔掉、再按接上
static __inline uint32_t
RkgDispCalcHpdPulseStep (uint32_t Connected, uint32_t LowMs, uint32_t Pending)
{
  if (Connected == 0u) {
    return (LowMs <= RKG_DISP_HPD_PULSE_MS) ? RKG_DISP_HPD_PULSE_DEFER : RKG_DISP_HPD_PULSE_UNPLUG;
  }
  if (Pending == 0u) {
    return RKG_DISP_HPD_PULSE_CONNECT;
  }
  return (LowMs <= RKG_DISP_HPD_PULSE_MS) ? RKG_DISP_HPD_PULSE_IGNORE : RKG_DISP_HPD_PULSE_REPLUG;
}

// ---- 被忽略的 HPD 脉冲之后的 EDID 比对 ------------------------------------------------------------------------------
// 显示器会用一次短拉低通知"我的 EDID 变了"（在菜单里改设置一类）。被忽略的短拉低回到高之后，驱动重读一次 EDID 与
// 缓存比对：相同写一行日志，不同按一次拔插处理（报断开、换缓存、报接上）。比对本身是下面的纯函数；读 EDID 与处置
// 在 dispout_hpd.c 的热插拔线程里（读经 dispout_mode.c 的 RkgDispPort1EdidRead，口开着关着都能读；重读失败时缓存不动）。
//
// Old/OldLen 是缓存里留底的那一份，New/NewLen 是重读到的那一份。返回 1 = 相同（长度相同且每个字节都相同）；返回 0 =
// 不同，*Idx 给第一个不同的字节位置，*OldVal 与 *NewVal 给两边的字节值。长度不同而公共前缀逐字节相同时，*Idx 取
// 短的那一份的长度，短的那一边在这个位置没有字节，它的值返回 RKG_DISP_HPD_EDID_NO_BYTE（日志按"这一边到此结束"写）。
#define RKG_DISP_HPD_EDID_NO_BYTE  0x100u   // 该侧在 *Idx 的位置没有字节（比另一侧短；字节的取值是 0..0xFF）
static __inline uint32_t
RkgDispCalcHpdEdidSame (const uint8_t *Old, uint32_t OldLen, const uint8_t *New, uint32_t NewLen,
                        uint32_t *Idx, uint32_t *OldVal, uint32_t *NewVal)
{
  uint32_t Min = (OldLen < NewLen) ? OldLen : NewLen;
  uint32_t i;

  if (Idx == NULL || OldVal == NULL || NewVal == NULL) {
    return 0u;                       // 出参缺：按"不同"处理，调用方按两份的长度写日志
  }
  for (i = 0; i < Min; i++) {
    if (Old[i] != New[i]) {
      *Idx = i;
      *OldVal = Old[i];
      *NewVal = New[i];
      return 0u;
    }
  }
  if (OldLen != NewLen) {
    *Idx = Min;
    *OldVal = (OldLen > Min) ? Old[Min] : RKG_DISP_HPD_EDID_NO_BYTE;
    *NewVal = (NewLen > Min) ? New[Min] : RKG_DISP_HPD_EDID_NO_BYTE;
    return 0u;
  }
  return 1u;
}

// HdmiTestMask 的 bit0：每次由 0 变 1，第一个口按拔掉读 RKG_DISP_HPD_PORT0_FAKE_MS，时间到自动回到真实电平，不用
// 再改开关。第一个口没了远程画面也没了，恢复不能依赖电脑上再发一条命令。驱动启动时开关已经是 1 不算上升沿。
// 时间按：拔掉 2 s 后报出，20 s 后电平回来，再 0.5 s 报接上；开关每 1 s 重读一次，所以改开关到恢复不超过 22 s。
#define RKG_DISP_HDMI_TEST_BIT_PORT0_UNPLUG  0x1u
#define RKG_DISP_HPD_PORT0_FAKE_MS           20000u
#define RKG_DISP_HPD_PORT0_FAKE_TICKS        (RKG_DISP_HPD_PORT0_FAKE_MS / RKG_DISP_HPD_POLL_MS)

// 第一个口稳定态翻转之后做哪几步（位或）。几步都不写寄存器：拔掉时第一个口仍然出图（理由见 dispout_mode.c 的
// RkgDispPort0Hotplug）。接上与拔掉都清 EDID 缓存、清空目标 0 的模式表（下一次枚举按缓存重建，并重写一次表的日志）；
// 接上且 FirstPortModeset 非 0 时重读 EDID（为 0 时 DDC 入口本来就拒绝端口 0）。快照时钟的判定在取快照时一次做完，
// 接上这一刻不再补核。
#define RKG_DISP_P0HPD_CLEAR_EDID    0x1u   // 清 Tgt[0] 的 EDID 缓存（EdidValid、EdidLen）
#define RKG_DISP_P0HPD_RESET_MODES   0x2u   // 清 Port0ModeCount 与 Tgt[0].ModeCount
#define RKG_DISP_P0HPD_READ_EDID     0x4u   // 经 DDC 重读第一个口的 EDID

// ---- 目标 2（DP）的热插拔：两次连接器快照的比较 ---------------------------------------------------------------
// 连接器驱动（rk3588usbc.sys）把 DP 交替模式的状态放在 RK3588USBC_DP_STATE 快照里（usbc/usbc_dpif.h），HPD 与
// IRQ_HPD 都是快照里的电平与计数，事件回调只置唤醒事件（连接器驱动的设计：回调里只能置事件）。热插拔线程每拍取
// 一次快照，与上一次比较，得出这一拍要做什么。比较放在本头是因为线程、主机单测与文档要看同一份判据，而本头不依赖
// ntddk.h（usbc_dpif.h 的内核段要 INTERFACE 类型），所以比较的入参是本模块自己的字段视图：七个字段取自快照同名项。
// 不做去抖：HPD 来自 PD 消息，PD 一侧已经去抖。HpdSeq 不参与下面的事件比较：它只是物理 HPD 电平变化的累计次数，
// 另由 RkgDispCalcDpHiddenReconnect 识别两次轮询之间已经完成的短拔出/插回；IRQ_HPD 才参与事件比较。
typedef struct _RKG_DISP_DP_SNAP {
  uint32_t Available;      // 连接器驱动在 D0 且组合 PHY 可用
  uint32_t DpConfigured;   // 已按某个引脚分配完成 DP 配置
  uint32_t PinAssignment;  // USBC_PIN_ASSIGNMENT_*（数值与 UcmTcpciCx 枚举的 DFP 值相同：C 3、D 4、E 5）
  uint32_t DpLanes;        // DP 通道数：2 或 4；未配置为 0
  uint32_t HpdHigh;        // 当前 HPD 电平
  uint32_t HpdSeq;         // HPD 电平变化的累计次数（只增；不参与事件比较，用于识别隐藏短拔插）
  uint32_t IrqHpdSeq;      // IRQ_HPD 的累计次数（只增，按无符号差值判有没有增加）
} RKG_DISP_DP_SNAP;

// 比较的结论。按判定次序取第一个成立的一档：断开 → 重接 → 接上 → IRQ_HPD；都不成立时无。
#define RKG_DISP_DP_EVENT_NONE       0u   // 没有要处置的变化
#define RKG_DISP_DP_EVENT_CONNECT    1u   // 接上：上电、读 DPCD 与 EDID、建模式表、报告连接
#define RKG_DISP_DP_EVENT_DISCONNECT 2u   // 断开：关输出、清缓存、报告断开
#define RKG_DISP_DP_EVENT_REPLUG     3u   // 通道数变了：先按断开处置，再按接上处置
#define RKG_DISP_DP_EVENT_IRQ_HPD    4u   // IRQ_HPD：记下序号，链路守护（RkgDpWatch）按它重训
#define RKG_DISP_DP_EVENT_COUNT      5u   // 结论个数，单测按它核对返回值域

// 引脚分配是不是本板可用的 DFP 值（C、D、E）。其它值（Invalid、A、B、F 与 UFP 的那几档）都不算接上：
// 连接器的 DpConfigured 为 1 而引脚分配不是这三档时，组合 PHY 没有切到 DP，AUX 发不出去。
static __inline uint32_t
RkgDispCalcDpPinOk (uint32_t PinAssignment)
{
  return (PinAssignment == USBC_PIN_ASSIGNMENT_C || PinAssignment == USBC_PIN_ASSIGNMENT_D ||
          PinAssignment == USBC_PIN_ASSIGNMENT_E) ? 1u : 0u;
}

// 这一份快照表示"接着显示器"：连接器可用、DP 已配置、HPD 为高、通道数是 2 或 4、引脚分配是 C/D/E。
static __inline uint32_t
RkgDispCalcDpLinked (const RKG_DISP_DP_SNAP *Snap)
{
  if (Snap == NULL) {
    return 0u;
  }
  if (Snap->Available == 0u || Snap->DpConfigured == 0u || Snap->HpdHigh == 0u) {
    return 0u;
  }
  if (Snap->DpLanes != 2u && Snap->DpLanes != 4u) {
    return 0u;
  }
  return RkgDispCalcDpPinOk(Snap->PinAssignment);
}

// 两次快照的比较。Prev 是上一次处置之后的快照（线程起点的初值全 0），Now 是这一拍查询到的快照。
//   1. 断开：Available、DpConfigured、HpdHigh 任一由 1 变 0；或上一次接着而这一次不再接着（例如引脚分配变成
//      不可用的值）。HPD 1 → 0 与 DpLanes 改变同时出现时按断开，下一次快照的上升沿再按接上。
//   2. 重接：两边都已配置而通道数不同（引脚分配在 C、E 的 4 通道与 D 的 2 通道之间切换）。处置是断开再加接上。
//   3. 接上：HPD 由 0 变 1；或 DpConfigured 由 0 变 1 而 HPD 已经为高。这一档还要求 Now 是"接着显示器"
//      （RkgDispCalcDpLinked）：DpConfigured 为 0、通道数不是 2/4 或引脚分配不是 C/D/E 时不判接上。
//   4. IRQ_HPD：IrqHpdSeq 与 Prev 不同。序号只增，按 uint32_t 相减判，0xFFFFFFFF → 0 也算增加 1。
//   5. 其余无。
static __inline uint32_t
RkgDispCalcDpEvent (const RKG_DISP_DP_SNAP *Prev, const RKG_DISP_DP_SNAP *Now)
{
  if (Prev == NULL || Now == NULL) {
    return RKG_DISP_DP_EVENT_NONE;
  }
  if ((Prev->Available != 0u && Now->Available == 0u) ||
      (Prev->DpConfigured != 0u && Now->DpConfigured == 0u) ||
      (Prev->HpdHigh != 0u && Now->HpdHigh == 0u) ||
      (RkgDispCalcDpLinked(Prev) != 0u && RkgDispCalcDpLinked(Now) == 0u)) {
    return RKG_DISP_DP_EVENT_DISCONNECT;
  }
  if (Prev->DpConfigured != 0u && Now->DpConfigured != 0u && Prev->DpLanes != Now->DpLanes) {
    return RKG_DISP_DP_EVENT_REPLUG;
  }
  if ((Prev->HpdHigh == 0u && Now->HpdHigh != 0u) ||
      (Prev->DpConfigured == 0u && Now->DpConfigured != 0u && Now->HpdHigh != 0u)) {
    return (RkgDispCalcDpLinked(Now) != 0u) ? RKG_DISP_DP_EVENT_CONNECT : RKG_DISP_DP_EVENT_NONE;
  }
  if ((uint32_t)(Now->IrqHpdSeq - Prev->IrqHpdSeq) != 0u) {
    return RKG_DISP_DP_EVENT_IRQ_HPD;
  }
  return RKG_DISP_DP_EVENT_NONE;
}

// 前后快照都表示接着、电平与配置字段相同，但 HpdSeq 已经增加：HPD 在两次轮询之间完成过高→低→高，或连接器
// D0/交替模式状态清掉又重新进入。调用方按一次隐藏的拔出/插回处理。HPD 停在低位时 Now 不再 linked，由断开事件处置。
static __inline uint32_t
RkgDispCalcDpHiddenReconnect (const RKG_DISP_DP_SNAP *Prev, const RKG_DISP_DP_SNAP *Now)
{
  if (Prev == NULL || Now == NULL) {
    return 0u;
  }
  return (RkgDispCalcDpLinked(Prev) != 0u && RkgDispCalcDpLinked(Now) != 0u &&
          (uint32_t)(Now->HpdSeq - Prev->HpdSeq) != 0u) ? 1u : 0u;
}

// ---- 目标 2 的重连预算 ---------------------------------------------------------------------------------------------
// 接上失败、链路守护重训失败、换模式或子设备 D0 恢复失败都会让驱动先把 child 2 报成断开；连接器快照却可能仍是
// Available/DpConfigured/HpdHigh 1，按边沿比较的 Prev/Now 随后不再产生接上事件。下面的状态机补足"断开之后重新
// connect"这一半：物理快照仍接着而驱动连接态为 0 时，不每拍重试，按 1、2、4、8 秒的退避最多重连 4 次。
// 预算按一段失败计，不按一次插拔后的日历时间计：
//   * 真实断开（快照不再 linked）、通道数重插与 HpdSeq 暴露出的短拔出/插回立即清预算；
//   * 初次接上成功立即清预算；
//   * 已连接目标的恢复要重新点亮（DpAppliedValid 1）才清预算。只重新报告 connect 不算恢复完成：否则
//     "重连成功 → 换模式再失败 → 再重连"会无限循环。
// 同一物理连接世代最多 4 次重连；用完后保持断开并写一行原因，等真实拔出/重插。状态只归热插拔线程所有。
#define RKG_DISP_DP_RETRY_MAX        4u
#define RKG_DISP_DP_RETRY_FIRST_MS   1000u
#define RKG_DISP_DP_RETRY_MAX_MS     8000u

#define RKG_DISP_DP_RETRY_EP_NONE     0u   // 没有失败中的重连
#define RKG_DISP_DP_RETRY_EP_CONNECT  1u   // 初次接上还没成功过
#define RKG_DISP_DP_RETRY_EP_RECOVERY 2u   // 已连接目标因重训、换模式或 D0 恢复失败而断开

#define RKG_DISP_DP_RETRY_ACT_NONE      0u
#define RKG_DISP_DP_RETRY_ACT_ARMED     1u   // 已排下一次重连（Due100ns 有效）
#define RKG_DISP_DP_RETRY_ACT_CONNECT   2u   // 到点：这一拍立即重连一次
#define RKG_DISP_DP_RETRY_ACT_EXHAUSTED 3u   // 第一次发现预算已用完（之后不再重复报告这个动作）

typedef struct _RKG_DISP_DP_RETRY {
  uint32_t Episode;        // RKG_DISP_DP_RETRY_EP_*
  uint32_t Attempts;       // 本段失败已经用掉的重连次数（不含快照边沿带来的第一次接上）
  uint32_t Armed;          // 1 = Due100ns 有效
  uint32_t Exhausted;      // 1 = 已回过一次 EXHAUSTED
  uint32_t LastConnected;  // 上一拍看到的 Tgt[2].Connected；1 -> 0 用来区分初次接上与恢复
  uint64_t Due100ns;       // 下一次重连的到点时刻（100 ns）
} RKG_DISP_DP_RETRY;

// 第 Attempts 次重连之后的退避。Attempts 是已经用掉的次数：0 给第一次重连 1 s，之后翻倍，8 s 封顶。
static __inline uint32_t
RkgDispCalcDpRetryDelayMs (uint32_t Attempts)
{
  uint32_t Ms = RKG_DISP_DP_RETRY_FIRST_MS;

  while (Attempts != 0u && Ms < RKG_DISP_DP_RETRY_MAX_MS) {
    Ms *= 2u;
    Attempts--;
  }
  return (Ms > RKG_DISP_DP_RETRY_MAX_MS) ? RKG_DISP_DP_RETRY_MAX_MS : Ms;
}

// 清一段失败的预算。LastConnected 是采样事实，不属于预算，保留给调用方随后更新。
static __inline void
RkgDispCalcDpRetryClearEpisode (RKG_DISP_DP_RETRY *Retry)
{
  Retry->Episode = RKG_DISP_DP_RETRY_EP_NONE;
  Retry->Attempts = 0u;
  Retry->Armed = 0u;
  Retry->Exhausted = 0u;
  Retry->Due100ns = 0u;
}

static __inline const char *
RkgDispCalcDpRetryEpisodeName (uint32_t Episode)
{
  switch (Episode) {
    case RKG_DISP_DP_RETRY_EP_CONNECT:
      return "initial-connect";
    case RKG_DISP_DP_RETRY_EP_RECOVERY:
      return "recovery";
    default:
      return "none";
  }
}

// 热插拔线程每拍在快照事件处置之后调一次。输入都是这一拍已经确定的事实：Linked 取 Now 快照，
// Connected/AppliedValid 取 Tgt[2] 与 DpAppliedValid，ResetGeneration 为断开、通道数重插或 HpdSeq 暴露的世代变化。
// 返回动作见上。
// 状态机只在物理快照仍 linked 而驱动连接态为 0 时排重连；这正是三类失败断开与初次接上失败共同落在的缺口。
static __inline uint32_t
RkgDispCalcDpRetryStep (RKG_DISP_DP_RETRY *Retry, uint32_t Linked, uint32_t Connected, uint32_t AppliedValid,
                        uint32_t ResetGeneration, uint64_t Now100ns)
{
  uint32_t DelayMs;

  if (Retry == NULL) {
    return RKG_DISP_DP_RETRY_ACT_NONE;
  }
  if (ResetGeneration != 0u || Linked == 0u) {
    RkgDispCalcDpRetryClearEpisode(Retry);
    Retry->LastConnected = (Connected != 0u) ? 1u : 0u;
    return RKG_DISP_DP_RETRY_ACT_NONE;
  }
  if (Connected != 0u) {
    // 初次接上成功就算这一段结束；恢复段要等重新点亮。只重报 connect 不清预算，见本节的说明。
    if (Retry->Episode == RKG_DISP_DP_RETRY_EP_CONNECT ||
        (Retry->Episode == RKG_DISP_DP_RETRY_EP_RECOVERY && AppliedValid != 0u)) {
      RkgDispCalcDpRetryClearEpisode(Retry);
    }
    Retry->LastConnected = 1u;
    return RKG_DISP_DP_RETRY_ACT_NONE;
  }

  if (Retry->Episode == RKG_DISP_DP_RETRY_EP_NONE) {
    Retry->Episode = (Retry->LastConnected != 0u) ? RKG_DISP_DP_RETRY_EP_RECOVERY : RKG_DISP_DP_RETRY_EP_CONNECT;
    Retry->Attempts = 0u;
    Retry->Armed = 0u;
    Retry->Exhausted = 0u;
    Retry->Due100ns = 0u;
  }
  Retry->LastConnected = 0u;
  if (Retry->Attempts >= RKG_DISP_DP_RETRY_MAX) {
    if (Retry->Exhausted == 0u) {
      Retry->Exhausted = 1u;
      return RKG_DISP_DP_RETRY_ACT_EXHAUSTED;
    }
    return RKG_DISP_DP_RETRY_ACT_NONE;
  }
  if (Retry->Armed != 0u) {
    if (Now100ns >= Retry->Due100ns) {
      Retry->Attempts++;
      Retry->Armed = 0u;
      Retry->Due100ns = 0u;
      return RKG_DISP_DP_RETRY_ACT_CONNECT;
    }
    return RKG_DISP_DP_RETRY_ACT_NONE;
  }
  DelayMs = RkgDispCalcDpRetryDelayMs(Retry->Attempts);
  Retry->Due100ns = Now100ns + (uint64_t)DelayMs * 10000ull;
  Retry->Armed = 1u;
  return RKG_DISP_DP_RETRY_ACT_ARMED;
}

// ---- 提交失败之后的恢复：按拔掉读一段时间再接回 ---------------------------------------------------------------------
// 硬件设不上请求的模式、CommitVidPn 返回失败之后，dxgkrnl 先撤掉这个源的全部路径提交一次（驱动收到 0 条路径），再提交
// 同一个模式一次；再失败就让这个源留在没有路径的状态，不换回提交前的 VidPn，目标离开拓扑、画面黑掉。系统重新套用保存
// 配置的现成路径是显示器的拔掉与接上，所以热插拔线程在系统撤掉目标之后让这个口按拔掉读一段时间，再回到真实电平：
// 去抖、报告与真拔线经过同一条路，接回时系统按保存的配置提交。依据见 docs/external/dxgkrnl/vidpn-modes.md 的"提交失败"。
// 系统走 DxgkDdiSetTimingsFromVidPn 时（本驱动的缺省）没有 0 条路径的那一次：报了链路配置失败的路径，dxgkrnl 把它的源
// 置为不活动（驱动只收到一次不可见）、在自己的记录里删掉这个源的路径，不再调驱动，用户态的 SetDisplayConfig 返回失败、
// 之后没有提交。驱动的记录按单事务退回了提交前，目标仍记着源号，所以"目标有没有源"按"有源号并且源可见"判
// （RkgDispCalcRecoverFed）：系统把目标放回拓扑时会把源设回可见。依据见同一文档的"时序提交里一条路径报链路配置失败之后"。
//   * RKG_DISP_RECOVER_DELAY_MS：最后一次失败的提交之后等多久再看目标有没有源。开发板实测系统从第一次失败到第二次失败约
//     160 ms，之后清理约 200 ms，1 s 足够等系统走完。
//   * RKG_DISP_RECOVER_UNPLUG_MS：按拔掉读多久。第一个口拔掉要连续 8 个采样才报出、接上要连续 2 个采样，按拔掉读 20 拍
//     （5 s）时系统看到 14 拍（3.5 s）的"没有这台显示器"，拔掉与接上不会被系统并成一次；第二个口两个方向都是 2 个
//     采样，系统看到整 5 s。
//
// 每个口只模拟一次：接回之后系统按保存的配置重新提交，那一次也失败时，失败持续（例如第一个口的快照时钟为 0，换模式
// 每次都拒绝），再排恢复就会每 7 s 左右循环一次模拟拔插、画面反复中断。因此那一次失败之后这个口进入"恢复挂起"
// （`RKG_DISP.Recover.RecoverHold`，见 `RkgDispCalcRecoverHold`）：挂起期间这个口的提交失败不排恢复，只计数。解除只有两条，
// 都表示系统重新要这个口、条件可能已经变了：
//   * 一次成功的提交给这个口套上了模式（提交里给了模式的目标，`RkgDispCommitClearHold` 的 `Put`）；系统回退到
//     只用另一个目标的那次成功提交不含它，挂起留着。
//   * 这个口真的拔掉一次（第一个口：`RkgDispHpdChangePort0` 的按低不是恢复造成的；第二个口：那一拍 `FakeLeft1` 为 0）。
//     恢复自己造成的拔掉不算。
// 转瞬的失败（接回之后那一次成功）不受影响：挂起只在重新套用的那一次也失败时置上。
#define RKG_DISP_RECOVER_DELAY_MS     1000u
#define RKG_DISP_RECOVER_UNPLUG_MS    5000u
#define RKG_DISP_RECOVER_UNPLUG_TICKS (RKG_DISP_RECOVER_UNPLUG_MS / RKG_DISP_HPD_POLL_MS)

// RkgDispCalcRecoverStart 的返回值：热插拔线程对一个口的恢复请求这一拍怎样处置。
#define RKG_DISP_RECOVER_WAIT         0u   // 还没到 RKG_DISP_RECOVER_DELAY_MS：请求留着，下一拍再看
#define RKG_DISP_RECOVER_START        1u   // 目标仍然没有源（或它的源仍不可见）、口接着：按拔掉读 RKG_DISP_RECOVER_UNPLUG_MS
#define RKG_DISP_RECOVER_IN_TOPO      2u   // 目标已有可见的源（系统已把它放回拓扑）：撤掉请求
#define RKG_DISP_RECOVER_UNPLUGGED    3u   // 口按拔掉报着：接上时系统本来就会重新套用配置，撤掉请求

// ---- 第二个口换模式全部失败之后的待报断开 ---------------------------------------------------------------------------
// RkgDispPort1SetMode 的请求模式、提交前的模式与 1080p60 都点不亮时关输出并清 Tgt[1].Connected。它在提交的调用栈里
// （CommitVidPn 与时序提交共用的本体），不在这里同步上报（理由同第一个口上电失败的延迟上报，见
// docs/display/monitors/monitor-power/design.md 的"第一个口唤醒失败之后的状态"），只登记（RKG_DISP.Port1.Port1DiscPending）。
// 热插拔线程每一拍按 RkgDispCalcPort1DiscAct 判这份登记：
//   * 提交失败之后的恢复排着或正在按拔掉读时等：恢复的拔掉一支经 RkgDispHpdChange 上报断开，那次上报清掉登记；
//   * 去抖后的稳定态不是接着时等：脉冲规则或拔掉一支会上报（短于阈值的低电平不上报，登记留着）；
//   * 恢复挂起（接回之后重新套用的那一次也失败）、这个口不排恢复时，没有别的路径会上报，由线程上报断开。
// RKG_DISP_P1DISC_WAIT_MS：登记之后至少等多久再判。取 RKG_DISP_RECOVER_DELAY_MS：提交本体在登记之后还要换回第一个口、
// 再排恢复，等这一段让排恢复的结论先落下；排恢复晚于这段时线程会先报一次断开，随后恢复的拔掉一支再报一次，结果相同。
#define RKG_DISP_P1DISC_WAIT_MS       RKG_DISP_RECOVER_DELAY_MS

// RkgDispCalcPort1DiscAct 的返回值。
#define RKG_DISP_P1DISC_NONE          0u   // 没有登记
#define RKG_DISP_P1DISC_WAIT          1u   // 登记留着，下一拍再判
#define RKG_DISP_P1DISC_DROP          2u   // 清掉登记、不上报：Tgt[1].Connected 已回到 1（之后的提交点亮了它，或已报过接上）
#define RKG_DISP_P1DISC_REPORT        3u   // 清掉登记、上报子设备 1 断开
