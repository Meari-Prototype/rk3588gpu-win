// dispout_calc.c：显示纯函数——中断字、子设备表、模式表、拓扑、旋转、扫描行、VP 时序。
// 文档：DSP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 显示的纯函数：只依赖 dispout_regs.h 等纯头与 <stdint.h> 的类型，不包含 rk3588gpu.h/ntddk.h，内核、test/run-disp.ps1
// 的主机单测与 test/run-core.ps1 的内核单测编同一份。函数的原型只在 dispout_calc.h 的生成段里（tools/gen-disp-calc-decls.py
// 按本文件的定义生成），签名不一致时本文件的编译直接报错。按节分：
//   * VOP2 中断：写字编码、VP 中断寄存器偏移、系统中断的认领、镜像与两个口的使能；
//   * 子设备表、拓扑判定（源与目标任意配对）、提交里一个源的处置、模式表的过滤与截断；
//   * 换基址的写清单与读回（唯一写点的两笔寄存器写）、AFBC 布局、固件扫描地址是否可用、扫描行估算（当前行寄存器
//     未查到，按上一次垂直同步之后的时间换算）；
//   * 直接翻转的段标志字与提交模式核对、分配的段选择与段门槛、翻页按分配记录核对、提交路径的包分类；
//   * 第一个口的时序换算（固件设在 VP2 上的时序寄存器与实测刷新率换成目标模式）、启动标记与本次加载的显示开关、
//     Present 分类、Blt 与 ColorFill、蓝屏画面的地址换算；
//   * 视频端口时序、图层绑定（槽区间、port mux、归属字段与背景延迟）、后处理区与 LINE_FLAG、窗口缩放；
//   * 第二个口的模式过滤（EDID 模式 ∩ 锁相环有参数的模式）、第一个口的快照项表与写回；
//   * 呈现 GPU 拷贝：登记核对、红蓝交换与 10 位转换模板的选择、子矩形参数块与指令编码；
//   * HDMI：hdmi0 的访问白名单、DDC 的 I2CM（ICTRL0 取值、SCL 计数、事务与字节的动作、等待、"已初始化"标记）、
//     HDMI 2.0 高码率的链路计划与 SCDC 取值、每一拍的写入决定、扰码守护（步骤、宽限期、恢复阶梯）、测试开关、
//     0xE04 的 SCDC 错误计数、HDCP 端口只读探测的解码、第一个口的插拔检测。
// 各节的依据与判据写在节首，模块文档在 docs/display/ 下对应的目录（例如中断见 docs/display/scanout/vsync/）。
#define RKG_DISP_CALC_PROTOTYPES     // 展开 dispout_calc.h 的原型段：定义按它编译，签名不一致时报错
#include <string.h>
#include "dispout_regs.h"
#include "dispout_calc.h"   // 与 dispout.h 共用的常量、结构与本文件函数的原型（只有这一份）
#include "dispout_vrr.h"    // 中断镜像的周期帧通知位（RKG_DISP_IRQ_LINE1*）：这里的端口判定要用
#include "dispout_ctm.h"   // 快照项表里的 3D 表控制寄存器偏移与两位使能
#include "dispout_edid.h"   // 时序输入的 DRM 六元组（纯头，不含内核头）
#include "dispout_hdptx.h"  // 快照时钟的核对按 PHY 写入计划算期望值（纯函数段，不链别的 .c）
#include "dispout_hdmiqp.h" // 链路计划的结构与拒因码（纯函数段，不含内核头）
#include "dispout_hpd.h"    // 守护一步的动作与连续次数、测试开关的位与受理结论（都在这张纯头里）
#include "dispout_mpo.h"    // 快照的 Cluster 项取打开写表的块内偏移与掩码（纯头，不含内核头）
#include "vopmmu.h"         // 光标缓冲与 3D 表缓冲在自管区的固定 IOVA（纯头，不含内核头）
#include "dispout_wb.h"      // 画面回读的几何、因子、写值、校准结论与原因码（纯头，不含内核头）
#include "rk3588gpu_wddm.h"  // 呈现 GPU 拷贝的参数块与提交标志（纯头，不依赖内核头）
#include "rk3588gpu_uapi.h"  // 登记的载荷 RKG_PRESENT_BLT_REG（纯头，用户态与内核共用）
#include "ddilevel.h"        // 分配上报表：3.0 起主表面的 CpuVisible 规则（纯头，只含 rk3588gpu_wddm.h）

// 端口描述表的定义从 dispout_regs.h 搬到这里（本文件在驱动与两个主机单测里都编译）。StartDevice
// 解析到新表资源后，dispout_core.c 改本表的 HDMI/PHY 基址；HDMI、DDC、PHY 与端口 0 快照的按需映射都读
// 同一份表。旧表或资源不合格时保持 RKG_DISP_PORT_HW_INIT 的固定地址。
RKG_DISP_PORT_HW RkgDispPortHw[RKG_DISP_PORT_COUNT] = RKG_DISP_PORT_HW_INIT;

// ---- 中断写字编码 ----------------------------------------------------------------------------------------------
// 高 16 位是写使能、低 16 位是数据：使能与清源写 (Bits << 16) | Bits，屏蔽只写 Bits << 16。
// 三个函数是 dispout_irq.c 的直接调用面，本体用 dispout_regs.h 的宏，取值只有一个来源。

uint32_t
RkgDispCalcIntEnable (uint32_t Bits)
{
  return RKG_DISP_VOP2_INT_ENABLE(Bits);
}

uint32_t
RkgDispCalcIntClear (uint32_t Bits)
{
  return RKG_DISP_VOP2_INT_CLEAR(Bits);
}

uint32_t
RkgDispCalcIntMask (uint32_t Bits)
{
  return RKG_DISP_VOP2_INT_MASK(Bits);
}

// ---- VP 中断寄存器偏移 -----------------------------------------------------------------------------------------
// Reg 选择子：0 = INT_EN、1 = INT_CLR、2 = INT_STATUS、3 = INT_RAW（顺序与偏移 +4 递增一致）。
// Vp 只有 0～3 有寄存器（VOP2 最多 4 个视频端口），按端口描述表的 Vp 字段取（dispout_regs.h 的
// RkgDispPortHw）。不认识的 Vp 或选择子返回 0——0 不是合法偏移，调用方按 0 拒绝读写。

uint32_t
RkgDispCalcVpIntOff (uint32_t Vp, uint32_t Reg)
{
  if (Vp > RKG_DISP_VP3) {
    return 0;
  }
  switch (Reg) {
    case 0:
      return RKG_DISP_VOP2_VP_INT_EN(Vp);
    case 1:
      return RKG_DISP_VOP2_VP_INT_CLR(Vp);
    case 2:
      return RKG_DISP_VOP2_VP_INT_STATUS(Vp);
    case 3:
      return RKG_DISP_VOP2_VP_INT_RAW(Vp);
    default:
      return 0;
  }
}

// ---- 系统中断：ISR 认不认领 ------------------------------------------------------------------------------------------
// Sys0、Sys1 是 ISR 读到的 SYS0、SYS1 的 INT_STATUS。ISR 按读到的值清两组（参考同样整值清），只在总线错误位置起时
// 认领 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2429-2439]。返回位图：bit n = SYSn 有总线错误。
// 别的位（驱动只使能了总线错误位）同样清掉，但不认领。
uint32_t
RkgDispCalcSysIrqClaim (uint32_t Sys0, uint32_t Sys1)
{
  return (((Sys0 & RKG_DISP_VOP2_SYS_INT_BUS_ERR) != 0u) ? 1u : 0u) |
         (((Sys1 & RKG_DISP_VOP2_SYS_INT_BUS_ERR) != 0u) ? 2u : 0u);
}

// ---- 建不建显示上下文 ----------------------------------------------------------------------------------------------
// 建不建显示上下文：GpuDisplay 与 Vop2Irq 任一非 0 时为 1。RkgDispCreate 用。
// 两个开关任一非 0 就建：GpuDisplay 要显示源，Vop2Irq 只要 VOP2 的映射与中断（没有显示源，ISR 只计数）。
// 都为 0 时不建，所有显示挂钩直接返回。
uint32_t
RkgDispCalcContextWanted (uint32_t GpuDisplay, uint32_t Vop2Irq)
{
  return (GpuDisplay != 0 || Vop2Irq != 0) ? 1u : 0u;
}

// ---- 写不写 VP 中断寄存器 ------------------------------------------------------------------------------------------
// 写不写 VP 中断寄存器（RKG_DISP_IRQ_SETUP_*）：初始化与恢复重设共用，有上下文且 VOP2 已映射时写。
// 设备启动时的初始化（RkgDispIrqInit）与恢复接管时的重设（RkgDispIrqRearm）都按本函数决定，两处的条件因此相同：
// 有显示上下文且 VOP2 已映射就写。不看是哪个开关建的上下文：只设 Vop2Irq 时初始化同样打开了 FS_FIELD，
// 固件在电源循环中改过 INT_EN 时恢复同样要写回。返回 RKG_DISP_IRQ_SETUP_*。
uint32_t
RkgDispCalcIrqSetup (uint32_t HasContext, uint32_t Vop2Mapped)
{
  if (HasContext == 0) {
    return RKG_DISP_IRQ_SETUP_NONE;
  }
  return (Vop2Mapped != 0) ? RKG_DISP_IRQ_SETUP_WRITE : RKG_DISP_IRQ_SETUP_NOT_MAPPED;
}

// ---- 中断初始化后的使能镜像 -----------------------------------------------------------------------------------------
// 中断初始化后 IrqEnable 镜像的值（总开 FS_FIELD；第二个口已点亮时保留 RKG_DISP_IRQ_PORT1，目标 2 在出帧时保留
// RKG_DISP_TGT_BIT_DP）。
// Prev 是初始化之前的 IrqEnable。StartDevice 里第二个口可能先于中断初始化点亮：那时全局开关还关着，
// RkgDispIrqPort1 只记下 RKG_DISP_IRQ_PORT1、没开 VP1。初始化若丢掉这一位，之后再没人开 VP1 的 FS_FIELD，
// 第二个口的翻页等不到垂直同步，超时恢复连发后蓝屏 0x116。目标 2 的位同理：VP0 的 FS_FIELD 只按镜像开，
// 初始化丢掉它之后没有人再打开，目标 2 的翻页永远等不到完成。FS_FIELD 总开；别的位清掉（INT_EN 刚全部屏蔽）。
uint32_t
RkgDispCalcIrqInitEnable (uint32_t Prev)
{
  return RKG_DISP_VOP2_INT_FS_FIELD | (Prev & (RKG_DISP_IRQ_PORT1 | RKG_DISP_TGT_BIT_DP));
}

// ---- 恢复接管时按镜像重设：要开哪几个口的 FS_FIELD ----------------------------------------------------------------
// 恢复接管时按 IrqEnable 镜像要开 FS_FIELD 的端口（端口位图；镜像既没有 FS_FIELD 也没有保持位时为 0，三个 VP 都
// 保持屏蔽）。Mirror 是恢复时的 IrqEnable。系统经 ControlInterrupt 开着 CRTC_VSYNC（镜像有 FS_FIELD）时开第一个口，
// 第二个口已点亮（另有 RKG_DISP_IRQ_PORT1）时再开第二个口，目标 2 在出帧（另有 RKG_DISP_TGT_BIT_DP）时再开
// VP0；系统关着时都不开，与 ControlInterrupt 关闭后的硬件状态相同。硬件翻转队列的保持位
// RKG_DISP_IRQ_HWFQ_HOLD 与 FS_FIELD 一样是打开 VP2 的条件：系统关着 CRTC_VSYNC 而队列还有待回放的项时，
// 帧开始（场）中断仍然要开，队列空了由工作项撤掉保持位。周期帧通知的行标志 1 位（RKG_DISP_IRQ_LINE1，每目标一位，
// 位号 8 + 目标号）同样算"中断在用"：它自己打开本目标的 VP（右移即端口位图），并且与上面两个条件一起决定第二个口
// 与目标 2 那两位要不要开。没有周期帧通知时这三位的值为 0，本函数与它们出现之前逐格相同。
// 返回端口位图（RKG_DISP_PORT_BIT），bit2 是目标 2 的 VP0（与 PortMask 的 bit2 同一个目标）；镜像的其余位不参与判定。
// 与初始化的区别：初始化总开 FS_FIELD，因为系统在 StartDevice 之后才第一次调 ControlInterrupt；恢复时系统
// 不再重发 ControlInterrupt，硬件要回到系统上一次设下的状态。
uint32_t
RkgDispCalcIrqRearmPorts (uint32_t Mirror)
{
  uint32_t Ports;

  if ((Mirror & (RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_IRQ_HWFQ_HOLD | RKG_DISP_IRQ_LINE1_ALL)) == 0) {
    return 0;
  }
  Ports = (Mirror & RKG_DISP_IRQ_LINE1_ALL) >> RKG_DISP_IRQ_LINE1_SHIFT;
  if ((Mirror & (RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_IRQ_HWFQ_HOLD)) != 0) {
    Ports |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  }
  if ((Mirror & RKG_DISP_IRQ_PORT1) != 0) {
    Ports |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  }
  if ((Mirror & RKG_DISP_TGT_BIT_DP) != 0) {
    Ports |= RKG_DISP_TGT_BIT_DP;
  }
  return Ports;
}

// ---- 镜像改变时一个口的 INT_EN 写法 --------------------------------------------------------------------------------
// 镜像由 Prev 变为 New 时一个口的 INT_EN 写法（RKG_DISP_IRQ_ACT_*：屏蔽、不写、先清再开）。
// 镜像 IrqEnable 是三个 VP 的 INT_EN 的唯一依据：初始化、恢复重设、第二个口的开关与 ControlInterrupt 都在
// Disp->Lock 内先改镜像，再按本函数写这几个 VP，硬件因此总等于 RkgDispCalcIrqRearmPorts(镜像)。Prev 是硬件当前
// 对应的镜像（刚整组屏蔽过时取 0），New 是改后的镜像，Port 为 RKG_DISP_PORT0/1（两个 HDMI 口）或 RKG_DISP_TGT_DP
// （目标 2 的 VP0，位图 bit2）。返回 RKG_DISP_IRQ_ACT_*：
// 新值不开时写屏蔽（已屏蔽时再写一次也无副作用）；前后都开时不写，免得清掉一次还没认领的 FS_FIELD；由关变开时先清
// pending 再开，电平中断先清后开。
uint32_t
RkgDispCalcIrqPortAct (uint32_t Prev, uint32_t New, uint32_t Port)
{
  uint32_t Bit;

  if (Port > RKG_DISP_TGT_DP) {
    return RKG_DISP_IRQ_ACT_MASK;
  }
  Bit = RKG_DISP_PORT_BIT(Port);
  if ((RkgDispCalcIrqRearmPorts(New) & Bit) == 0) {
    return RKG_DISP_IRQ_ACT_MASK;
  }
  return ((RkgDispCalcIrqRearmPorts(Prev) & Bit) != 0) ? RKG_DISP_IRQ_ACT_KEEP : RKG_DISP_IRQ_ACT_OPEN;
}

// ---- 垂直同步的目标号 -----------------------------------------------------------------------------------------------
// DPC 按目标位图取要上报的目标号（升序；只认目标 0/1/2，别的位忽略；Out 可为 NULL）。
// DPC 一张 CRTC_VSYNC 只带一个 VidPnTargetId；复制时同一个扫描地址要对每个目标各报一次。目标 2（DP）也在
// 这张表里：它关机或未出帧时同样要代报完成，否则系统手里的翻页会留到超时。
// Out 最多写 Max 项，返回应上报的项数（与模式表的约定一致，调用方可先取数量）。
uint32_t
RkgDispCalcVsyncTargets (uint32_t TargetMask, uint32_t *Out, uint32_t Max)
{
  uint32_t n = 0;
  uint32_t Target;

  for (Target = 0; Target < RKG_DISP_TGT_COUNT; Target++) {
    if ((TargetMask & RKG_DISP_PORT_BIT(Target)) == 0) {
      continue;
    }
    if (Out != NULL && n < Max) {
      Out[n] = Target;
    }
    n++;
  }
  return n;
}

// ---- 翻页要写哪几个口 -----------------------------------------------------------------------------------------------
// 翻页要写的目标位图。bit0/bit1 是两个 HDMI 口，bit2 是目标 2（DP）的 CLUSTER0 扫描地址。
// 按源的目标位图写：一个源接几个目标就写几个口，每个口各自扫描自己的寄存器。只认 bit0～bit2。
uint32_t
RkgDispCalcFlipTargets (uint32_t TargetMask)
{
  return TargetMask & (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1) | RKG_DISP_TGT_BIT_DP);
}

// ---- 翻页要写哪几个口：就绪的口 -------------------------------------------------------------------------------------
// 翻页要写的口中就绪的那些。就绪位图取全 1 时与 RkgDispCalcFlipTargets 逐项相同。
// 在 RkgDispCalcFlipTargets 的结果上只留就绪的口：位图里至少一个口就绪时只写就绪的口，不再整次拒绝。
// Ready 是就绪位图（bit0 = 端口 0 已接管、bit1 = 端口 1 已点亮、bit2 = 目标 2 已点亮）。Ready 取全 1 时与
// RkgDispCalcFlipTargets 逐项相同。
uint32_t
RkgDispCalcFlipWriteTargets (uint32_t TargetMask, uint32_t Ready)
{
  return RkgDispCalcFlipTargets(TargetMask) & Ready;
}

// 待生效的一笔整笔生效没有：需要确认的口（位图）的锁存序号都不小于这一笔的写组序号 Tag 时返回 1；Tag 为 0 时返回 0；
// Needed 里没有口时按发布序号 Commit 不早于 Tag 返回 1。
// 一笔提交整笔生效没有：Needed 是需要确认的口位图（要写的口中 PortPowerOff 为 0 的口）；Tag 是这一笔的写组序号
// （0 = 没有待生效的一笔）；Latch0/Latch1 是两个口各自最近一次帧起点时 CFG_DONE 本口位已自清、那一刻读到的本源写组
// 发布序号（这个序号及以前的写组都已进了硬件）。需要确认的口都锁存到了 Tag 才算生效：复制时两个口都要在这一笔之后
// 自清。按序号比，不按地址比：同一缓冲连续两次呈现时地址分不出新旧一笔。序号按有符号差比，回绕后仍对。
// Commit 是本源最近一次发布的写组序号。Needed 里没有口时（需要确认的口都关着或没有就绪）没有帧起点可确认，
// 这一笔写组已发布（Commit 不早于 Tag）就整笔生效：口不扫描，不会再读上一块缓冲。参考在关掉 CRTC 之后当场发出这次
// 提交的完成事件，不等帧起点 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1058-1063]；出帧的口才按帧起点与
// CFG_DONE 判（同文件 :2347-2358）。还没发布时等发布之后的下一次中断。
uint32_t
RkgDispCalcFlipConfirmed (uint32_t Needed, int32_t Tag, int32_t Commit, int32_t Latch0, int32_t Latch1)
{
  uint32_t Port;
  int32_t  Latch;

  if (Tag == 0) {
    return 0u;
  }
  if ((Needed & (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1))) == 0u) {
    return ((int32_t)((uint32_t)Commit - (uint32_t)Tag) >= 0) ? 1u : 0u;
  }
  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if ((Needed & RKG_DISP_PORT_BIT(Port)) == 0u) {
      continue;
    }
    Latch = (Port == RKG_DISP_PORT0) ? Latch0 : Latch1;
    if ((int32_t)((uint32_t)Latch - (uint32_t)Tag) < 0) {
      return 0u;
    }
  }
  return 1u;
}

// ---- 关着的目标 -----------------------------------------------------------------------------------------------------
// 关着的目标集合（PortPowerOff 非 0；或在某个源的位图里而本目标没有就绪）。
// 垂直同步代报的集合，两种：PortPowerOff 非 0（两个 HDMI 口的显示器关停）；或在某个源的 TargetMask 里，而本目标
// 没有就绪（拔线到系统重新提交之间、点亮失败、目标 2 的子设备 D3）。目标 2 没有 HDMI 口那种关停位，D3 由
// DpAppliedValid 清 0 反映到 Ready 的 bit2，走第二条。Ready 的口径与 RkgDispCalcFlipWriteTargets 相同。
// Mask0/Mask1 折叠了全部源的目标位图。
uint32_t
RkgDispCalcVsyncOffTargets (uint32_t PowerOffMask, uint32_t Mask0, uint32_t Mask1, uint32_t Ready)
{
  uint32_t Ports = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1) | RKG_DISP_TGT_BIT_DP;
  uint32_t Off = PowerOffMask & Ports;
  uint32_t Both = (Mask0 | Mask1) & Ports;
  uint32_t Port;

  for (Port = 0; Port < RKG_DISP_TGT_COUNT; Port++) {
    if ((Both & RKG_DISP_PORT_BIT(Port)) != 0u && (Ready & RKG_DISP_PORT_BIT(Port)) == 0u) {
      Off |= RKG_DISP_PORT_BIT(Port);
    }
  }
  return Off;
}

// ---- 源数与子设备数 -------------------------------------------------------------------------------------------------
// 报给系统的显示源数，按 PortMask 与第一个口的接管结果定（RkgDispCounts 只做上下文判空后调它）：
//   * 第一个口的接管成功（FwScanPa 可用）时报源 0；
//   * PortMask 含 bit1 时报源 1，不论第二个口当下接没接（拓扑由 VidPn 建，连接态由子设备接口回）；
//   * PortMask 含 bit2 时报源 2，不论 DP 当下接没接，理由同上。
// 源号要落在报出的个数内，所以含 bit2 时报 3（即使源 0 的扫描地址不可用，源 2 也必须有编号）。
uint32_t
RkgDispCalcSourceCount (uint32_t PortMask, uint32_t FwScanUsable)
{
  uint32_t n = 0;

  if (FwScanUsable != 0) {
    n = 1;
  }
  if ((PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0) {
    n = 2;
  }
  if ((PortMask & RKG_DISP_TGT_BIT_DP) != 0) {
    n = RKG_DISP_SRC_COUNT;
  }
  return n;
}

// 计算提交或可见性调用涉及的已报告显示源区间。任意 IRQL，不持锁。返回 1 表示 SourceId 合法并已写出 [First, First + Count)，返回 0 表示越界或出参为空。
// 当开关 DpPort 为 0 时，启动设备仅向 dxgkrnl 报告前两个源，向拓扑接口查询源 2 会返回 STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE 并使整次提交失败。
// 因此，统一按 RkgDispCalcSourceCount 给出的已报告源数界定区间，不访问未报告的源。
uint32_t
RkgDispCalcSourceRange (uint32_t PortMask, uint32_t FwScanUsable, uint32_t SourceId, uint32_t *First, uint32_t *Count)
{
  uint32_t Total;

  if (First == NULL || Count == NULL) {
    return 0u;
  }
  Total = RkgDispCalcSourceCount(PortMask, FwScanUsable);
  if (SourceId == RKG_DISP_ID_ALL) {
    *First = 0u;
    *Count = Total;
    return 1u;
  }
  if (SourceId < Total) {
    *First = SourceId;
    *Count = 1u;
    return 1u;
  }
  *First = 0u;
  *Count = 0u;
  return 0u;
}

// ---- 子设备表 -------------------------------------------------------------------------------------------------------
// 表项数不含结尾全 0 描述符：UID 0 恒报（第一个口总在），UID 1 只在 PortMask 含 bit1 时报，UID 2（DP）只在含
// bit2 时报。表按 UID 从小到大排，调用方按项数依次填子设备描述符；返回需要写几项，调用方据此判断缓冲够不够。
// Out 最多写 Max 项，可为 NULL，只取数量。
uint32_t
RkgDispCalcChildTable (uint32_t PortMask, RKG_DISP_CHILD_DESC *Out, uint32_t Max)
{
  uint32_t n = 0;
  uint32_t uid;

  for (uid = 0; uid < RKG_DISP_TGT_COUNT; uid++) {
    if (RkgDispCalcChildUidValid(PortMask, uid) == 0u) {
      continue;
    }
    if (Out != NULL && n < Max) {
      Out[n].Uid = uid;
    }
    n++;
  }
  return n;
}

// 描述符分块查询的缓存序号核对：偏移 0 记下 CurSeq 进 *Saved 并返回 1；偏移非 0 时序号没变返回 1、变了返回 0。纯函数。
// 描述符的分块查询核对缓存序号（纯函数）。系统按块查询子设备描述符，偏移 0 是一次查询的第一块：记下这一刻的缓存序号；
// 后续块（偏移非 0）的序号与记下的不同时，说明两块之间缓存被换过，再拷就会拼出两份 EDID。返回 1 = 这一块可以拷，
// 0 = 缓存换过。*Saved 是本目标记下的序号，偏移 0 时写入。
uint32_t
RkgDispCalcConnDescSeq (uint32_t Offset, uint32_t CurSeq, uint32_t *Saved)
{
  if (Saved == NULL) {
    return 0u;
  }
  if (Offset == 0u) {
    *Saved = CurSeq;
    return 1u;
  }
  return (*Saved == CurSeq) ? 1u : 0u;
}

// 子设备 UID 是否上报：0 恒有，1 看 PortMask 的 bit1，2（DP）看 bit2，其它一律没有。
uint32_t
RkgDispCalcChildUidValid (uint32_t PortMask, uint32_t Uid)
{
  if (Uid == 0) {
    return 1;
  }
  if (Uid == RKG_DISP_PORT1) {
    return (PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0;
  }
  if (Uid == RKG_DISP_TGT_DP) {
    return (PortMask & RKG_DISP_TGT_BIT_DP) != 0;
  }
  return 0;
}

// 目标号是不是两个 HDMI 口之一。显示输出只有两个物理口：目标 0 走 VP2、目标 1 走 VP1；目标 2 是 DP（VP0），
// 没有按口号定长的状态（HDMI、PHY、DDC、链路、光标、Gamma 等），所以那些数组的下标只能用 0、1。
uint32_t
RkgDispCalcTgtIsHdmiPort (uint32_t Tgt)
{
  return (Tgt < RKG_DISP_PORT_COUNT) ? 1u : 0u;
}

// 目标 2（DP）此刻能不能有模式集与路径：开关把它报出来（PortMask 含 bit2），并且连接器报告接上。两种不满足
// 各回一个码，日志据此写原因（RkgDispCalcDpTargetStateName）。目标 2 断开时它的模式集为空、含它的路径不支持。
uint32_t
RkgDispCalcDpTargetState (uint32_t PortMask, uint32_t Connected)
{
  if ((PortMask & RKG_DISP_TGT_BIT_DP) == 0u) {
    return RKG_DISP_DP_NOT_REPORTED;
  }
  return (Connected != 0u) ? RKG_DISP_DP_USABLE : RKG_DISP_DP_DISCONNECTED;
}

// 上面那个状态码的说明，写进日志。
const char *
RkgDispCalcDpTargetStateName (uint32_t State)
{
  switch (State) {
    case RKG_DISP_DP_USABLE:
      return "target 2 (displayport) is reported and connected";
    case RKG_DISP_DP_DISCONNECTED:
      return "target 2 (displayport) is reported but not connected";
    default:
      return "target 2 (displayport) is not reported (DpPort 0)";
  }
}

// ---- 拓扑判定 -------------------------------------------------------------------------------------------------------
// 硬件有两条路径，每条的目标由本口的视频端口扫描接到它的那个源的缓冲。源 0/1 与目标 0/1 任意配对：
// 目标 0 由 VP2/ESMART2 扫，目标 1 由 VP1/ESMART0 扫。第一个口的时序不随源改变，
// 目标 0 的模式表因此只有接管时的那一条；把它接到源 1 时，源 1 的模式也只能取这一条。

// 拓扑判定。PathAllowed 判一条路径，TopologyValid 判整张（≤ 3 条、每目标至多一条）。
// 源 0、1（两个 HDMI 口）可以接任意目标：接目标 2 是复制，VP0 按同一模式扫描同一个源的缓冲。源 2 是 DP 的源，
// 只有 VP0 扫它，因此只能接目标 2。
uint32_t
RkgDispCalcPathAllowed (uint32_t Source, uint32_t Target)
{
  if (Source >= RKG_DISP_TGT_COUNT || Target >= RKG_DISP_TGT_COUNT) {
    return 0;
  }
  if (Source == RKG_DISP_TGT_DP) {
    return (Target == RKG_DISP_TGT_DP) ? 1 : 0;
  }
  return 1;
}

// 整张拓扑：0～3 条路径，每条都允许，且每个目标至多一条路径（一个口不能同时接两个源）。
// 两个 HDMI 目标可以接同一个源（复制）。Count 为 0 表示空拓扑，视为有效；Paths 为 NULL 且 Count 非 0 无效。
uint32_t
RkgDispCalcTopologyValid (const RKG_DISP_PATH_PAIR *Paths, uint32_t Count)
{
  uint32_t SeenTargets = 0;
  uint32_t i;

  if (Count > RKG_DISP_TGT_COUNT) {
    return 0;
  }
  if (Count != 0 && Paths == NULL) {
    return 0;
  }
  for (i = 0; i < Count; i++) {
    if (Paths[i].Target >= RKG_DISP_TGT_COUNT ||
        RkgDispCalcPathAllowed(Paths[i].Source, Paths[i].Target) == 0) {
      return 0;
    }
    if ((SeenTargets & RKG_DISP_PORT_BIT(Paths[i].Target)) != 0) {
      return 0;
    }
    SeenTargets |= RKG_DISP_PORT_BIT(Paths[i].Target);
  }
  return 1;
}

// 推荐的功能 VidPn 的路径（纯函数）。两个 HDMI 目标都接着时推荐扩展桌面：源 0 → 目标 0（PRIMARY）、
// 源 1 → 目标 1（SECONDARY）。目标 2（DP）报出来（PortMask 含 bit2）且接着时，在这两条之后再加源 2 → 目标 2
// （TERTIARY）。两个 HDMI 目标没有都接着时不推荐，与只有一个 HDMI 口接着时相同，由系统按单口拓扑自己拼；
// 目标 2 单独接着时同样不推荐。ConnectedMask 的 bit0、bit1、bit2 是三个目标各自的连接态。
// Out 为空或容量不够时返回 0（不推荐），不写部分结果。
uint32_t
RkgDispCalcRecommendPaths (uint32_t PortMask, uint32_t ConnectedMask, RKG_DISP_REC_PATH *Out, uint32_t Max)
{
  uint32_t Count = 2u;

  if ((PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) == 0u ||
      (ConnectedMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) == 0u ||
      (ConnectedMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) == 0u) {
    return 0u;
  }
  if ((PortMask & RKG_DISP_TGT_BIT_DP) != 0u && (ConnectedMask & RKG_DISP_TGT_BIT_DP) != 0u) {
    Count = 3u;
  }
  if (Out == NULL || Max < Count) {
    return 0u;
  }
  Out[0].Source = RKG_DISP_PORT0;
  Out[0].Target = RKG_DISP_PORT0;
  Out[0].Importance = RKG_DISP_REC_PRIMARY;
  Out[1].Source = RKG_DISP_PORT1;
  Out[1].Target = RKG_DISP_PORT1;
  Out[1].Importance = RKG_DISP_REC_SECONDARY;
  if (Count == 3u) {
    Out[2].Source = RKG_DISP_TGT_DP;
    Out[2].Target = RKG_DISP_TGT_DP;
    Out[2].Importance = RKG_DISP_REC_TERTIARY;
  }
  return Count;
}

// 复制里含目标 2 时两条路径的目标模式必须相同：VP0 按同一模式扫描复制源的缓冲，不共用另一个口（VP2 或 VP1）
// 的时序。同一源的两条路径里有一条接目标 2 时，比较两条已 pin 的目标模式（整组时序）；任一条没 pin（宽为 0）
// 时不判，拓扑还在协商。Paths 与 Keys 按路径序成对。返回 1 = 都相同或不必比，0 = 有一对不等，*BadA、*BadB 写
// 这一对的路径下标（可以为 NULL）。
uint32_t
RkgDispCalcCloneDpModeSame (const RKG_DISP_PATH_PAIR *Paths, const RKG_DISP_SIGNAL_KEY *Keys, uint32_t Count,
                            uint32_t *BadA, uint32_t *BadB)
{
  uint32_t I;
  uint32_t J;

  if (BadA != NULL) {
    *BadA = 0u;
  }
  if (BadB != NULL) {
    *BadB = 0u;
  }
  if (Paths == NULL || Keys == NULL) {
    return 1u;
  }
  for (I = 0; I < Count; I++) {
    for (J = I + 1u; J < Count; J++) {
      if (Paths[I].Source != Paths[J].Source) {
        continue;
      }
      if (Paths[I].Target != RKG_DISP_TGT_DP && Paths[J].Target != RKG_DISP_TGT_DP) {
        continue;
      }
      if (Keys[I].Width == 0u || Keys[J].Width == 0u) {
        continue;
      }
      if (RkgDispCalcSignalSame(&Keys[I], &Keys[J]) == 0u) {
        if (BadA != NULL) {
          *BadA = I;
        }
        if (BadB != NULL) {
          *BadB = J;
        }
        return 0u;
      }
    }
  }
  return 1u;
}

// CommitSource 按取路径数的状态与条数定一个源按什么处理，返回 RKG_DISP_COMMIT_SRC_*（不在新拓扑里 = 关源）。
// MaskFeeds 由各源记下的目标位图重建每个目标的画面来源（Commit 写完记录后调）。
// 提交里一个源按什么处理。Status、NumPaths 是 pfnGetNumPathsFromSource 的返回值与出参。系统单独提交
// “去掉某个源”时新拓扑里没有这个源，回 SOURCE_NOT_IN_TOPOLOGY：这是关源，不是错误（样例 KMDOD 的
// IsSupportedVidPn 同样跳过这个状态）；成功而 0 条路径同义。其余失败码与警告码判整次提交失败。
uint32_t
RkgDispCalcCommitSource (uint32_t Status, uint64_t NumPaths)
{
  if (Status == RKG_DISP_STATUS_SOURCE_NOT_IN_TOPOLOGY) {
    return RKG_DISP_COMMIT_SRC_OFF;
  }
  if ((int32_t)Status < 0) {
    return RKG_DISP_COMMIT_SRC_FAIL;
  }
  return (NumPaths == 0) ? RKG_DISP_COMMIT_SRC_OFF : RKG_DISP_COMMIT_SRC_PATHS;
}

// 由各源记下的目标位图重建“每个目标由哪个源提供画面”，Commit 写完本次的记录后调。本次没提交的源
// 保留自己的位图，所以部分提交不会抹掉另一口的配对。Feed[t] 取接到目标 t 的源里源号最小的那个，没有写
// FEED_NONE。按目标号 0～2 填，Max 小于目标数时只填前 Max 项（两个 HDMI 口的老调用方传 2）。
// 返回 0：Feed 为空、Max 不够两项、SrcCount 超过源数或 Masks 为空。
uint32_t
RkgDispCalcMaskFeeds (const uint32_t *Masks, uint32_t SrcCount, uint32_t *Feed, uint32_t Max)
{
  uint32_t s;
  uint32_t t;
  uint32_t Limit;

  if (Feed == NULL || Max < RKG_DISP_PORT_COUNT) {
    return 0;
  }
  Limit = (Max < RKG_DISP_TGT_COUNT) ? Max : RKG_DISP_TGT_COUNT;
  for (t = 0; t < Limit; t++) {
    Feed[t] = RKG_DISP_FEED_NONE;
  }
  if (SrcCount > RKG_DISP_SRC_COUNT || (SrcCount != 0 && Masks == NULL)) {
    return 0;
  }
  for (t = 0; t < Limit; t++) {
    for (s = 0; s < SrcCount; s++) {
      if ((Masks[s] & RKG_DISP_PORT_BIT(t)) != 0) {
        Feed[t] = s;
        break;
      }
    }
  }
  return 1;
}

// 一个源的主路径目标。ImportanceOrdinal 最小的路径是主路径，相同时取目标号小的；
// DescribeAllocation 的刷新率按主路径目标的生效模式报。Imp 与 Tgt 按路径序成对；目标号取 0～RKG_DISP_TGT_COUNT-1
// （含目标 2，源只接目标 2 时主路径目标就是 2），越界的路径跳过。Count 为 0、指针为空或没有可取的路径时回
// RKG_DISP_FEED_NONE（Commit 不记，刷新率退回现行的查表）。
uint32_t
RkgDispCalcPrimaryTarget (const uint32_t *Imp, const uint32_t *Tgt, uint32_t Count)
{
  uint32_t Best = RKG_DISP_FEED_NONE;
  uint32_t BestImp = 0;
  uint32_t i;

  if (Count == 0 || Imp == NULL || Tgt == NULL) {
    return RKG_DISP_FEED_NONE;
  }
  for (i = 0; i < Count; i++) {
    if (Tgt[i] >= RKG_DISP_TGT_COUNT) {
      continue;
    }
    if (Best == RKG_DISP_FEED_NONE || Imp[i] < BestImp ||
        (Imp[i] == BestImp && Tgt[i] < Best)) {
      Best = Tgt[i];
      BestImp = Imp[i];
    }
  }
  return Best;
}

// ---- 模式表 ---------------------------------------------------------------------------------------------------------
// 目标模式表 Tgt[].Mode 的过滤与截断。模式来源：第一个口 = 接管时的模式（灌进 Tgt[0] 之前取
// 接管回执，再没有就用 GOP 交接模式作为最后的处理）；第二个口 = EDID 解析出的模式。
// 只按几何与行距判可用：主表面全是 32 位像素，行距至少 宽 × 4（archive/display/start.c:284-286 的守卫同口径）。
// 格式按原值透传：接管回执与 EDID 各自给 D3DDDIFMT_*，这里不替调用方改格式。

// 模式表。Valid 判一条（宽高非 0、行距 ≥ 宽×4）；Table 按原顺序过滤、最多写 Max 项并返回
// 可用项数（Out 可为 NULL）；Fallback 填 GOP 交接模式（1920×1080、行距 7680、A8R8G8B8）。
uint32_t
RkgDispCalcModeValid (const RKG_DISP_MODE_DESC *Mode)
{
  uint64_t MinPitch;

  if (Mode == NULL || Mode->Width == 0 || Mode->Height == 0 || Mode->Pitch == 0) {
    return 0;
  }
  MinPitch = (uint64_t)Mode->Width * 4u;      // 64 位算，避免大宽度时 32 位溢出成小行距
  return (Mode->Pitch >= MinPitch) ? 1u : 0u;
}

// 按原顺序过滤，最多写 Max 项；返回可用项数（可能大于 Max，调用方据此判断缓冲够不够）。
// Out 可为 NULL，只取数量。重复项不在这里去掉：pfnAddMode 会用 ALREADY_IN_MODESET 回绝，
// 调用方按成功处理（archive/display/vidpn.c 的旧做法）。
uint32_t
RkgDispCalcModeTable (const RKG_DISP_MODE_DESC *Modes, uint32_t Count, RKG_DISP_MODE_DESC *Out, uint32_t Max)
{
  uint32_t n = 0;
  uint32_t i;

  if (Count != 0 && Modes == NULL) {
    return 0;
  }
  for (i = 0; i < Count; i++) {
    if (RkgDispCalcModeValid(&Modes[i]) == 0) {
      continue;
    }
    if (Out != NULL && n < Max) {
      Out[n] = Modes[i];
    }
    n++;
  }
  return n;
}

// 系统给每个源分配的扫描缓冲（CDD 的共享主表面与 dwm 的翻页缓冲）的行距：ARGB8888 每像素 4 字节，再按 256 字节
// 向上取整。KMD 的标准分配（alloc.c 的 RKG_STD_PITCH_ALIGN）与 UMD 建共享表面时填的 RKG_SURF_PRIV.Pitch
// （rk3588gpu_wddm.h 第 15 节）都按这个对齐，改一处时这里同时改。宽是 64 像素的整数倍时行距恰好等于宽 × 4；
// 其余宽度（例如 720、1360、1366）比宽 × 4 多出一截，源模式报给系统的行距与窗口的 VIR 都要按对齐后的值写，
// 否则画面一行错开一截、整屏斜。
#define RKG_DISP_PRIMARY_PITCH_ALIGN      256u
// VIR 的 [15:0] 是行距的 32 位字数（寄存器只有 16 位），行距超过它写不进窗口。
#define RKG_DISP_WIN_VIR_MAX_PITCH        (0xFFFFu * 4u)

// 系统给这一宽度的源分配的扫描缓冲的行距：宽 × 4 按 256 字节（dispout_calc.c 的 RKG_DISP_PRIMARY_PITCH_ALIGN）向上取整，与 KMD 标准分配和
// UMD 共享表面同一规则。源模式报给系统的行距取它。宽为 0 或超过 16 位时返回 0。
// 系统给这一宽度的源分配的扫描缓冲的行距（字节）：宽 × 4 按 RKG_DISP_PRIMARY_PITCH_ALIGN 向上取整，与 KMD 的
// 标准分配、UMD 的共享表面同一规则。源模式报给系统的行距、没有缓冲可看时的窗口行距都取它，翻页与图层绑定再按
// 分配记录里的真实行距核对。宽为 0 或超过 16 位时返回 0（调用方按不可用处理）。
uint32_t
RkgDispCalcPrimaryPitch (uint32_t Width)
{
  if (Width == 0u || Width > 0xFFFFu) {
    return 0u;
  }
  return (Width * 4u + (RKG_DISP_PRIMARY_PITCH_ALIGN - 1u)) & ~(RKG_DISP_PRIMARY_PITCH_ALIGN - 1u);
}

// GOP 交接模式：接管回执不可用时作为最后的处理（见 archive/display/start.c 的守卫与接管回执）。
void
RkgDispCalcModeFallback (RKG_DISP_MODE_DESC *Out)
{
  if (Out == NULL) {
    return;
  }
  Out->Width = 1920u;
  Out->Height = 1080u;
  Out->Pitch = RkgDispCalcPrimaryPitch(1920u);   // 系统按它分配主表面（1920 是 64 的倍数，等于 7680）
  Out->Format = RKG_DISP_FMT_A8R8G8B8;
}

// ---- 每口当前桌面窗口 -----------------------------------------------------------------------------------------------
// 记录在 PRKG_DISP 的 DeskWin[Port]（驱动侧），建立显示上下文时按 DeskCluster 定值，只在端口没出图的上下文里改。
// 这里只按窗口编号算 MST 偏移与绑定窗口，不访问硬件，单测按端口表与 Cluster 块的偏移逐项核对。
// Cluster 块内 MST 在 +0x10（dispout_mpo.h 的 RKG_DISP_MPO_CL_YRGB_MST_OFF），Esmart 的在 +0x14
// （RKG_DISP_WIN_YRGB_MST_OFF）。0x10 这里单独一份，单测核对两处同值。
#define RKG_DISP_CALC_CL_MST_OFF   0x10u

// 本文件后段定义（图层绑定一节）；这两句提前到这里给上面两个函数用。
uint32_t RkgDispCalcLayerWindow(uint32_t Window, RKG_DISP_LAYER_WIN *Out);
uint32_t RkgDispCalcBaseWriteTable(uint32_t Port, uint32_t DeskWin, uint64_t Pa, RKG_DISP_BASE_WRITE *Out,
                                   uint32_t Max);
uint32_t RkgDispCalcPort0WinUnpack(uint64_t Win, uint32_t *Width, uint32_t *Height, uint32_t *Pitch);

// 换基址的两笔写（本口 MST 再本口 CFG_DONE）与读回。参数不合格（端口不是 0/1、Pa 为 0、
// Pa ≥ 4 GiB、Pa 非页对齐）时写清单为空 = 一笔都不写；钩子见 dispout_regs.h 的 RKG_DISP_MMIO。
// MST 偏移按每口"当前桌面窗口"的记录（DeskWin，RKG_DISP.DeskWin[Port]）取，不再直接用端口表
// 常量；记录为 0 时回退到端口表的缺省桌面（开关 0 时两条路同值）。
// 本口当前桌面窗口的 MST 偏移。记录只可能是各口的桌面窗口（第二个口 ESMART0/CLUSTER1、第一个口 ESMART2/CLUSTER2），
// 其余取值（0、别的窗口）按没记录处理，回端口表的缺省桌面偏移；端口越界返回 0，调用方按参数不合格处理。
uint32_t
RkgDispCalcDeskMstOff (uint32_t Port, uint32_t DeskWin)
{
  RKG_DISP_LAYER_WIN Win;

  if (Port >= RKG_DISP_PORT_COUNT) {
    return 0;
  }
  if ((DeskWin == RKG_DISP_WIN_ESMART0 || DeskWin == RKG_DISP_WIN_ESMART2 ||
       DeskWin == RKG_DISP_WIN_CLUSTER1 || DeskWin == RKG_DISP_WIN_CLUSTER2) &&
      RkgDispCalcLayerWindow(DeskWin, &Win) != 0u) {
    return Win.Offset + ((DeskWin == RKG_DISP_WIN_CLUSTER1 || DeskWin == RKG_DISP_WIN_CLUSTER2)
                             ? RKG_DISP_CALC_CL_MST_OFF
                             : RKG_DISP_WIN_YRGB_MST_OFF);
  }
  return RkgDispPortHw[Port].MstOff;
}

// 桌面绑定与解绑的窗口选择。调用方仍传该口固定的桌面窗口（第二个口 ESMART0、第一个口 ESMART2），
// 记录里是 CLUSTER1/CLUSTER2 时换绑它；其余请求原样返回。
// 桌面绑定与解绑的窗口选择。调用方（RkgDispPort1Bind、换模式与显示器电源的解绑点）仍传该口固定的桌面窗口
// （第二个口 ESMART0、第一个口 ESMART2）；记录里是本口的 Cluster 桌面时换绑它（第二个口 CLUSTER1、
// 第一个口 CLUSTER2，别口的记录不改写）。只改写这一种组合，别的请求原样返回。
uint32_t
RkgDispCalcBindWindow (uint32_t Port, uint32_t Requested, uint32_t DeskWin)
{
  uint32_t Def;
  uint32_t Cl;

  if (Port >= RKG_DISP_PORT_COUNT) {
    return Requested;
  }
  Def = (Port == RKG_DISP_PORT1) ? RKG_DISP_WIN_ESMART0 : RKG_DISP_WIN_ESMART2;
  Cl = (Port == RKG_DISP_PORT1) ? RKG_DISP_WIN_CLUSTER1 : RKG_DISP_WIN_CLUSTER2;
  if (Requested == Def && DeskWin == Cl) {
    return DeskWin;
  }
  return Requested;
}

// ---- 换基址的两笔写与读回 -------------------------------------------------------------------------------------------
// 白名单：只有本口图层的 MST 与提交寄存器 CFG_DONE 两笔，MST 在前、CFG_DONE 在后。
// 参数不合格（端口不是 0/1、Pa 为 0、Pa ≥ 4 GiB、Pa 非页对齐）时写的笔数为 0，调用方据此一笔都不写。
// 整面是否在第 2 段的块内由调用方核对：本层只见到一个 MST 字，不知道整面长度（整面由翻页路径核对）。
// MST 偏移按每口"当前桌面窗口"取（DeskWin），不再直接用端口表常量；开关 0 时记录是缺省桌面，
// 偏移与缺省桌面窗口的偏移相同。端口越界或 DeskWin 查不出偏移时 DeskMstOff 返回 0，落在下面的参数核对里一笔不写。

// 翻页按布局给写清单。线性两笔与 RkgDispCalcBaseWriteTable 逐笔相同（MST、CFG_DONE，清单容量
// RKG_DISP_BASE_WRITE_COUNT_LINEAR）；AFBC 三笔（MST、AFBCD_HDR_PTR、CFG_DONE，容量
// RKG_DISP_BASE_WRITE_COUNT_AFBC），HDR_PTR 写同一个地址，让解码器与窗口指向同一块缓冲。AFBC 只在 CLUSTER1/CLUSTER2
// 桌面上用（Esmart 窗口没有解码器的那两个寄存器），其它窗口或布局值返回 0 = 一笔都不写（调用方按降级处理）。
// MST 之后的 HDR_PTR 与 MST 同一帧生效，CFG_DONE 仍在最后。布局值不是 0/1 时返回 0：不认的值不能猜成线性写下去。
uint32_t
RkgDispCalcBaseWriteTableLayout (uint32_t Port, uint32_t DeskWin, uint32_t Layout, uint64_t Pa,
                                 RKG_DISP_BASE_WRITE *Out, uint32_t Max)
{
  RKG_DISP_LAYER_WIN Win;
  uint32_t            MstOff;

  if (Port >= RKG_DISP_PORT_COUNT || Pa == 0 || Pa >= RKG_DISP_PA_MAX || (Pa & RKG_DISP_PA_PAGE_MASK) != 0) {
    return 0;
  }
  MstOff = RkgDispCalcDeskMstOff(Port, DeskWin);
  if (MstOff == 0u) {
    return 0;
  }
  if (Layout == RKG_DISP_LAYOUT_LINEAR) {
    if (Out != NULL && Max >= RKG_DISP_BASE_WRITE_COUNT_LINEAR) {
      Out[0].Off = MstOff;
      Out[0].Val = (uint32_t)Pa;
      Out[1].Off = RKG_DISP_VOP2_CFG_DONE;
      Out[1].Val = RkgDispPortHw[Port].CfgDone;
    }
    return RKG_DISP_BASE_WRITE_COUNT_LINEAR;
  }
  if (Layout != RKG_DISP_LAYOUT_AFBC || RkgDispCalcLayerWindow(DeskWin, &Win) == 0u ||
      (DeskWin != RKG_DISP_WIN_CLUSTER1 && DeskWin != RKG_DISP_WIN_CLUSTER2)) {
    return 0;
  }
  if (Out != NULL && Max >= RKG_DISP_BASE_WRITE_COUNT_AFBC) {
    Out[0].Off = MstOff;
    Out[0].Val = (uint32_t)Pa;
    Out[1].Off = Win.Offset + RKG_DISP_MPO_CL_HDR_PTR_OFF;
    Out[1].Val = (uint32_t)Pa;
    Out[2].Off = RKG_DISP_VOP2_CFG_DONE;
    Out[2].Val = RkgDispPortHw[Port].CfgDone;
  }
  return RKG_DISP_BASE_WRITE_COUNT_AFBC;
}

uint32_t
RkgDispCalcBaseWriteTable (uint32_t Port, uint32_t DeskWin, uint64_t Pa, RKG_DISP_BASE_WRITE *Out, uint32_t Max)
{
  return RkgDispCalcBaseWriteTableLayout(Port, DeskWin, RKG_DISP_LAYOUT_LINEAR, Pa, Out, Max);
}

// 记一条写入拒绝的原因：字段名、取值、要求说明与上限；Why 非空时写到 *Why，调用者在每个拒绝处调。
static void
RkgDispCalcWhySet (RKG_DISP_WRITE_WHY *Why, const char *Field, uint64_t Value, const char *Need, uint32_t HasLimit,
                   uint64_t Limit)
{
  Why->Field = Field;
  Why->Value = Value;
  Why->Need = Need;
  Why->HasLimit = HasLimit;
  Why->Limit = Limit;
}

// 写点"只写地址"一支核参数没过时第一项不满足的条件（RkgDispCalcBaseWriteTableLayout 的端口、地址、布局与桌面窗口，
// 同一组判据、同一个顺序）。返回 1 = 有一项不满足、*Why 填好；返回 0 = 都满足。写点拒绝行按它写出字段名与取值。
// 写点"只写地址"一支的参数核对没过时，写出第一项不满足的条件。判据与 RkgDispCalcBaseWriteTableLayout
// （端口、地址、布局与桌面窗口）逐条相同，顺序也相同。
// 返回 1 = 有一项不满足（*Why 填好）；返回 0 = 各项都满足（Why->Field 为 NULL）。Why 为 NULL 时只回结果。
uint32_t
RkgDispCalcDeskWriteWhy (uint32_t Port, uint32_t DeskWin, uint32_t Layout, uint64_t Pa, RKG_DISP_WRITE_WHY *Why)
{
  RKG_DISP_WRITE_WHY W;
  uint32_t           Bad = 1u;

  RkgDispCalcWhySet(&W, NULL, 0u, NULL, 0u, 0u);
  if (Port >= RKG_DISP_PORT_COUNT) {
    RkgDispCalcWhySet(&W, "port", Port, "below", 1u, RKG_DISP_PORT_COUNT);
  } else if (Pa == 0u) {
    RkgDispCalcWhySet(&W, "pa", Pa, "not 0", 0u, 0u);
  } else if (Pa >= RKG_DISP_PA_MAX) {
    RkgDispCalcWhySet(&W, "pa", Pa, "below", 1u, RKG_DISP_PA_MAX);
  } else if ((Pa & RKG_DISP_PA_PAGE_MASK) != 0u) {
    RkgDispCalcWhySet(&W, "pa offset in its 4 KiB page", Pa & RKG_DISP_PA_PAGE_MASK, "equal to", 1u, 0u);
  } else if (Layout != RKG_DISP_LAYOUT_LINEAR && Layout != RKG_DISP_LAYOUT_AFBC) {
    RkgDispCalcWhySet(&W, "layout", Layout, "0 (linear) or 1 (afbc)", 0u, 0u);
  } else if (Layout == RKG_DISP_LAYOUT_AFBC && DeskWin != RKG_DISP_WIN_CLUSTER1 && DeskWin != RKG_DISP_WIN_CLUSTER2) {
    RkgDispCalcWhySet(&W, "desktop window for an afbc layout", DeskWin, "cluster1 (1) or cluster2 (6)", 0u, 0u);
  } else {
    Bad = 0u;
  }
  if (Why != NULL) {
    *Why = W;
  }
  return Bad;
}

// 经钩子读本口已生效的 MST（4 GiB 限制让它一定是 32 位）；CfgDone 非 NULL 时顺带读提交寄存器，只给日志用。
// 端口不合格返回 0 且一次都不读。读的顺序与 archive/display/vop2.c 的读 MST 函数相同：先 CFG_DONE 再 MST。
// MST 偏移按每口"当前桌面窗口"取（中断读回与写点同源）。
uint32_t
RkgDispCalcBaseRead (const RKG_DISP_MMIO *Mmio, void *Ctx, uint32_t Port, uint32_t DeskWin, uint32_t *CfgDone)
{
  uint32_t MstOff;

  if (CfgDone != NULL) {
    *CfgDone = 0;
  }
  if (Mmio == NULL || Mmio->Read == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return 0;
  }
  MstOff = RkgDispCalcDeskMstOff(Port, DeskWin);
  if (MstOff == 0u) {
    return 0;
  }
  if (CfgDone != NULL) {
    *CfgDone = Mmio->Read(Ctx, RKG_DISP_VOP2_CFG_DONE);
  }
  return Mmio->Read(Ctx, MstOff);
}

// ---- VOP2 软件寄存器缓存（区间与编码见 dispout_regs.h） ----------------------------------------------------------
// 偏移对应的格号；不在区间或不是 4 字节对齐时返回 RKG_DISP_VOP2_CACHE_NONE。
uint32_t
RkgDispCalcVop2CacheSlot (uint32_t Off)
{
  if (Off < RKG_DISP_VOP2_CACHE_FIRST || Off >= RKG_DISP_VOP2_CACHE_END || (Off & 3u) != 0u) {
    return RKG_DISP_VOP2_CACHE_NONE;
  }
  return (Off - RKG_DISP_VOP2_CACHE_FIRST) / 4u;
}

// 一格的编码与解码。Hit 返回 1 = 这一格记着值（*Val 给值），0 = 没有记下（*Val 不动）。
uint64_t
RkgDispCalcVop2CacheEntry (uint32_t Val)
{
  return RKG_DISP_VOP2_CACHE_VALID | (uint64_t)Val;
}

uint32_t
RkgDispCalcVop2CacheHit (uint64_t Entry, uint32_t *Val)
{
  if ((Entry & RKG_DISP_VOP2_CACHE_VALID) == 0u) {
    return 0u;
  }
  if (Val != NULL) {
    *Val = (uint32_t)Entry;
  }
  return 1u;
}

// 一笔窗口写的整字：Mask 为 RKG_DISP_LAYER_ANY（0xFFFFFFFF）时就是 Val，否则以 Cur（软件记下的值）为底合入 Val 的掩码位。
uint32_t
RkgDispCalcVop2Masked (uint32_t Cur, uint32_t Mask, uint32_t Val)
{
  return (Mask == RKG_DISP_LAYER_ANY) ? Val : ((Cur & ~Mask) | (Val & Mask));
}

// ---- 固件扫描地址是否可用 -------------------------------------------------------------------------------------------
// 接管时用它判读回的 ESMART2 MST：0、≥ 4 GiB、非页对齐三种一律不可用（同 archive/display/start.c:255），
// 此时不接管、不报显示源。停机交还也用它判 FwScanPa 能不能当回写目标，免得把 VOP2 写到坏地址。

// 固件扫描地址是否可用（非 0、< 4 GiB、页对齐）。1 = 可用；不可用时接管失败、不报源，也不回写。
uint32_t
RkgDispCalcScanAddrUsable (uint64_t Pa)
{
  return (Pa != 0 && Pa < RKG_DISP_PA_MAX && (Pa & RKG_DISP_PA_PAGE_MASK) == 0) ? 1u : 0u;
}

// [Pa, Pa+Bytes) 与 [Base, Base+Len) 有没有任意字节重叠。两个区间都是半开，任一段长度为 0 时回 0。
// 判断用"一段整段在另一段之前"的两个条件，不做 Base + Len：两段都可能是接近 2^64 的长区间，加法会回绕。
uint32_t
RkgDispCalcPaRangeOverlaps (uint64_t Pa, uint64_t Bytes, uint64_t Base, uint64_t Len)
{
  if (Bytes == 0u || Len == 0u) {
    return 0u;
  }
  if (Base <= Pa && Pa - Base >= Len) {
    return 0u;                                   // [Base, Base+Len) 整段在 Pa 之前
  }
  if (Pa <= Base && Base - Pa >= Bytes) {
    return 0u;                                   // [Pa, Pa+Bytes) 整段在 Base 之前
  }
  return 1u;
}

// ---- 翻页面能否写 ---------------------------------------------------------------------------------------------------
// 整面的字节长度照实际布局：(高 − 1) × 行距 + 宽 × 4，不是 高 × 行距——VOP2 最后一行只读宽 × 4 字节
// （archive/display/rkdisp_frame.h:172-176 的锁页长度同一口径）。行距装不下一行时返回 0，调用方据此拒，
// 这就是"行距与提交的模式一致"这一条。
// 整面还必须 < 4 GiB：VOP2 只认 32 位地址。先按行数乘再判上限，既挡住荒唐的几何，也不会算溢出 64 位。

// 翻页面核对。FlipSpan 按提交模式的行距与几何算整面字节数；行距 < 宽 × 4、几何为 0 或整面 ≥ 4 GiB
// 时返回 0（= 模式不可用）。FlipCheck 再核页对齐、4 GiB 与整面是否在第 2 段的块内，返回 RKG_DISP_FLIP_OK 或
// RKG_DISP_FLIP_REJ_*（dispout_regs.h）。两个都不访问状态，翻页路径在 DISPATCH/DIRQL 调。
uint64_t
RkgDispCalcFlipSpan (uint32_t Width, uint32_t Height, uint32_t Pitch)
{
  uint64_t Row;
  uint64_t Last;
  uint64_t Room;

  if (Width == 0 || Height == 0 || (uint64_t)Pitch < (uint64_t)Width * 4u) {
    return 0;
  }
  Row = (uint64_t)Pitch;
  Last = (uint64_t)Width * 4u;
  if (Last >= RKG_DISP_PA_MAX) {
    return 0;
  }
  Room = RKG_DISP_PA_MAX - Last - 1u;           // 除最后一行外允许占的字节数
  if ((uint64_t)(Height - 1u) > Room / Row) {
    return 0;
  }
  return (uint64_t)(Height - 1u) * Row + Last;
}

// ---- AFBC 布局的整面长度 --------------------------------------------------------------------------------------------
// 公式与 surfdesc.h 的 RkgSurfAfbcSize 相同（16×16、SPARSE、不平铺、每像素 32 位）：Wb = ⌈宽 ÷ 16⌉、
// Hb = ⌈高 ÷ 16⌉、头长 = Wb × Hb × 16、数据区偏移 = 头长向 128 对齐、数据区长 = Wb × Hb × 1024、总长 = 两者之和。
// 宽高上限取 16384（同 surfdesc.h 的 RKG_SURF_MAX_DIM）：再大就按不可用处理，免得 Wb × Hb × 1024 在 64 位里溢出。
// 总长 ≥ 4 GiB 同样返回 0：VOP2 只认 32 位地址，落到这样的分配上写不进去。
// 布局取值与超块边长见文件头的 RKG_DISP_LAYOUT_* 与 RKG_DISP_AFBC_BLOCK（同 dispout.h）。
#define RKG_DISP_CALC_MAX_DIM    16384u

// AFBC 的行距与总长。AfbcPitch 回 Wb × 64（Wb = ⌈宽 ÷ 16⌉）；AfbcTotal 回头长向 128 对齐后的数据区
// 偏移加数据区长（每超块 1 KiB），与 surfdesc.h 的 RkgSurfAfbcSize 同一个算式。几何为 0、宽或高超过 16384
// （RKG_SURF_MAX_DIM）或总长 ≥ 4 GiB 时返回 0。FlipSpanLayout 按布局取整面长度：AFBC 用 AfbcTotal、不取行距
// （AFBC 的行距已由 RkgDispCalcDirectFlipAlloc 核成 Wb × 64），其它布局与 FlipSpan 逐项相同。
uint32_t
RkgDispCalcAfbcPitch (uint32_t Width)
{
  uint64_t Wb;

  if (Width == 0u || Width > RKG_DISP_CALC_MAX_DIM) {
    return 0u;
  }
  Wb = ((uint64_t)Width + (RKG_DISP_AFBC_BLOCK - 1u)) / RKG_DISP_AFBC_BLOCK;
  return (uint32_t)(Wb * 64u);
}

uint64_t
RkgDispCalcAfbcTotal (uint32_t Width, uint32_t Height)
{
  uint64_t Wb;
  uint64_t Hb;
  uint64_t Header;
  uint64_t Offset;
  uint64_t Total;

  if (Width == 0u || Height == 0u || Width > RKG_DISP_CALC_MAX_DIM || Height > RKG_DISP_CALC_MAX_DIM) {
    return 0u;
  }
  Wb = ((uint64_t)Width + (RKG_DISP_AFBC_BLOCK - 1u)) / RKG_DISP_AFBC_BLOCK;
  Hb = ((uint64_t)Height + (RKG_DISP_AFBC_BLOCK - 1u)) / RKG_DISP_AFBC_BLOCK;
  Header = Wb * Hb * 16u;
  Offset = (Header + 127u) & ~(uint64_t)127u;
  Total = Offset + Wb * Hb * 1024u;
  if (Total == 0u || Total >= RKG_DISP_PA_MAX) {
    return 0u;
  }
  return Total;
}

uint64_t
RkgDispCalcFlipSpanLayout (uint32_t Width, uint32_t Height, uint32_t Pitch, uint32_t Layout)
{
  if (Layout == RKG_DISP_LAYOUT_AFBC) {
    return RkgDispCalcAfbcTotal(Width, Height);   // AFBC 的总长与行距无关，只看几何
  }
  return RkgDispCalcFlipSpan(Width, Height, Pitch);
}

// 就绪时整面的地址核对。段号、口径与范围一起核：地址小于
// 光圈基址时只有段内偏移口径是这种数值，拒绝并把口径记成 2；其余按含基址口径（1）。长度 0、地址不按页对齐、
// 起点在光圈尾之后或整面越过光圈尾都按越界拒绝。*Form 可以传 NULL；拒绝时它也写出归因的口径，日志按它写原因。
// 本函数不访问状态，翻页、叠加层与 DP 目标的入口在 DISPATCH/DIRQL 调。
uint32_t
RkgDispCalcApCheck (const RKG_DISP_AP_CHK *In, uint32_t *Form)
{
  uint64_t Off;

  if (Form != NULL) {
    *Form = RKG_SEG_FORM_NONE;
  }
  if (In == NULL) {
    return RKG_DISP_AP_RANGE;
  }
  if (In->Segment != RKG_SEG_APERTURE) {
    return RKG_DISP_AP_SEG;
  }
  if (In->Addr < In->Base) {
    if (Form != NULL) {
      *Form = RKG_SEG_FORM_OFFSET;
    }
    return RKG_DISP_AP_FORM;
  }
  if (Form != NULL) {
    *Form = RKG_SEG_FORM_BASE;
  }
  if (In->Len == 0u || In->Size == 0u || (In->Addr & RKG_DISP_PA_PAGE_MASK) != 0u) {
    return RKG_DISP_AP_RANGE;
  }
  Off = In->Addr - In->Base;
  if (Off >= (uint64_t)In->Size || In->Len > (uint64_t)In->Size - Off) {
    return RKG_DISP_AP_RANGE;
  }
  return RKG_DISP_AP_OK;
}

// 翻页核对的段号：退役连续块之后驱动只报光圈段（段号 1），段地址是光圈 IOVA。
// 未就绪时翻页入口先拒绝，不进到这里换算。
uint32_t
RkgDispCalcFlipSeg (uint32_t Ready)
{
  (void)Ready;
  return RKG_SEG_APERTURE;
}

// ---- 被拒翻转的完成记账 ------------------------------------------------------------------------------
// 一笔被拒的翻转不写寄存器，但要仍然报完成：把这次翻页的地址与图层 0 的编号记成"已扫"，由垂直同步的 DPC 报出去
// （RkgDispDpcReportSource → RkgDispVsyncFill）。系统比的是它交给 DDI 的那个值（不带多平面标志比地址，带标志按图层
// 比 PresentId），所以地址取"换算成功就用物理地址，没有换算就用系统给的段地址"。不用 STATUS_RETRY：SDK 写明它只用于
// 翻页队列已满或要在 PASSIVE 重调，本驱动是传统的每帧翻页模型，STATUS_INVALID_PARAMETER 只许在硬件翻页队列模型下返回。
// 报完成按目标口的垂直同步在不在分（RKG_DISP_FLIP_REFUSE_*）：已在出帧的口下一次垂直同步就报（NOW；第一个口按固件
// 还在扫描、FS_FIELD 照来算就绪 [推断]）；目标口没点亮时等它点亮（WAIT）；源不在拓扑里时没有可报的目标（NONE）。
// 地址不可用（0、≥ 4 GiB、非页对齐）时 ForceReport = 1，DPC 对这份记录照报，否则这次翻页永远等不到完成；下一次
// 被接受的翻转清掉这个标记。算一笔被拒翻转的记账与完成上报（纯函数，任意 IRQL）。返回 1 = 填好，0 = 出参为空。
// 定义在 dispout_calc.c；调用方是 dispout_flip.c 的 RkgDispFlipRefuse（翻页本体的每一支拒绝）与
// dispout_mpo.c 的 RkgDispMpoFlipRejectNote（两个多平面入口的拒绝）。
uint32_t
RkgDispCalcFlipRefuse (const RKG_DISP_FLIP_REFUSE_IN *In, RKG_DISP_FLIP_REFUSE *Out)
{
  uint64_t Pa;

  if (Out == NULL) {
    return 0;
  }
  Out->Status = RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS;
  Out->Report = RKG_DISP_FLIP_REFUSE_NONE;
  Out->ForceReport = 0;
  Out->Targets = 0;
  Out->ScanPa = 0;
  Out->ScanPresentId = 0;
  if (In == NULL) {
    return 0;
  }
  // 换算过就用物理地址（与写进硬件的值相同）；没换算（段号不对、块不存在、模式不可用、口没就绪）时用系统给的
  // 段地址——它的翻页项里记的就是这个值。两者都是 0 时照记 0，DPC 按 ForceReport 照报。
  Pa = (In->Pa != 0u) ? In->Pa : In->Addr;
  Out->ScanPa = Pa;
  Out->ScanPresentId = In->PresentId;
  Out->Targets = In->Targets;
  Out->ForceReport = (RkgDispCalcScanAddrUsable(Pa) == 0u) ? 1u : 0u;
  if (In->Targets == 0u) {
    // 与"flip ignored"那一支的现状相同：源不在拓扑里，系统不会给它排翻页项，这里没有可报的目标。
    Out->Report = RKG_DISP_FLIP_REFUSE_NONE;
  } else if ((In->Targets & In->ReadyMask) != 0u) {
    Out->Report = RKG_DISP_FLIP_REFUSE_NOW;
  } else {
    Out->Report = RKG_DISP_FLIP_REFUSE_WAIT;
  }
  return 1u;
}

// 判断表选哪一支（纯函数，任意 IRQL；输入与输出见 dispout_regs.h 的 RKG_DISP_FLIP_BRANCH*）。判序与
// docs/display/scanout/flip/design.md 的"前置核对"表逐行相同；被拒的各支给 Status = STATUS_SUCCESS，Wrote 只有
// 慢路径超时与写点拒绝取输入（其余是"一笔没写"），Refuse 里是这次翻页的记账（地址、编号、由谁报）。
// 驱动按它的输出走拒绝路径：RkgDispFlipApply 的每个拒绝点只填它那一支确定的事实（RkgDispFlipBranchBase 给基准
// 值），返回码、Wrote 与记账都取这里的结论。任何一支的结论改错，主机单测的逐支断言会失败。
// 判断表选哪一支（输入见 RKG_DISP_FLIP_BRANCH_IN）。判序与 docs/display/scanout/flip/design.md 的"前置核对"表
// 逐行相同：强制开关 → 口就绪 → 段号 → 第 2 段 → 整面 → 直接扫 → 换算 → 块内核对 → 慢路径超时 → 写点。
// 被拒的各支一律给 Status = RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS；Wrote 只有慢路径超时与写点拒绝两支取输入的值
// （那两支可能已经写过东西），其余各支都是"一笔没写"。欢迎的路径给 Branch = OK。
// 本函数不访问状态，拒绝路径在 DISPATCH/DIRQL 调；驱动按它的输出走拒绝路径（RkgDispFlipRefuse）。
uint32_t
RkgDispCalcFlipBranch (const RKG_DISP_FLIP_BRANCH_IN *In, RKG_DISP_FLIP_BRANCH *Out)
{
  RKG_DISP_FLIP_REFUSE_IN RIn;

  if (Out == NULL) {
    return 0u;
  }
  Out->Branch = RKG_DISP_FLIP_BRANCH_OK;
  Out->Status = RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS;
  Out->Wrote = RKG_DISP_FLIP_WROTE_NONE;
  Out->Refuse.Status = RKG_DISP_FLIP_REFUSE_STATUS_SUCCESS;
  Out->Refuse.Report = RKG_DISP_FLIP_REFUSE_NONE;
  Out->Refuse.ForceReport = 0u;
  Out->Refuse.Targets = 0u;
  Out->Refuse.ScanPa = 0u;
  Out->Refuse.ScanPresentId = 0u;
  if (In == NULL) {
    return 0u;
  }
  RIn.Addr = In->Addr;
  RIn.Pa = In->Pa;
  RIn.PresentId = In->PresentId;
  RIn.Targets = In->Targets;
  RIn.ReadyMask = In->ReadyMask;
  (void)RkgDispCalcFlipRefuse(&RIn, &Out->Refuse);
  if (In->Forced != 0u) {
    Out->Branch = RKG_DISP_FLIP_BRANCH_ROW13;
    return 1u;
  }
  if (In->PortReady == 0u) {
    Out->Branch = RKG_DISP_FLIP_BRANCH_ROW5;
    return 1u;
  }
  if (In->SegmentIsScanout == 0u) {
    Out->Branch = RKG_DISP_FLIP_BRANCH_ROW6;
    return 1u;
  }
  if (In->SegPresent == 0u) {
    Out->Branch = RKG_DISP_FLIP_BRANCH_ROW7;
    return 1u;
  }
  if (In->Span == 0u) {
    Out->Branch = RKG_DISP_FLIP_BRANCH_ROW8;
    return 1u;
  }
  if (In->ModeOk == 0u) {
    Out->Branch = RKG_DISP_FLIP_BRANCH_ROW9;
    return 1u;
  }
  if (In->ConvertOk == 0u) {
    Out->Branch = RKG_DISP_FLIP_BRANCH_ROW10;
    return 1u;
  }
  if (In->Check != RKG_DISP_FLIP_OK) {
    Out->Branch = RKG_DISP_FLIP_BRANCH_ROW11;
    return 1u;
  }
  if (In->SlowTimeout != 0u) {
    // 慢路径的超时：写点先核过参数（WriteOk = 1），超时前已经写过本口地址；预核失败那一支由调用方传
    // WriteOk = 0、SlowTimeout = 0，落到第 12 支的"一笔没写"。
    Out->Branch = RKG_DISP_FLIP_BRANCH_SLOW;
    Out->Wrote = In->Wrote;
    return 1u;
  }
  if (In->WriteOk == 0u) {
    Out->Branch = RKG_DISP_FLIP_BRANCH_ROW12;
    Out->Wrote = In->Wrote;
    return 1u;
  }
  return 1u;
}

// 开关 FlipRejectOnce 的注入判定（纯函数，任意 IRQL）。值 2 只在每帧路径命中，且本口写点之前已有叠加窗口笔进
// 影子寄存器（Shadow 非 0）或前一个口已写（Issued 非 0）；值 3 只在慢路径命中。Done 非 0 表示这一次设定已经
// 命中过一次，两个值都不再命中。值 1 与其它不是 2、3 的非 0 值在入口按"段号不是 2"处理，不经这里。
uint32_t
RkgDispCalcFlipInject (uint32_t Switch, uint32_t Path, uint32_t Shadow, uint32_t Issued, uint32_t Done)
{
  if (Done != 0u) {
    return RKG_DISP_FLIP_INJECT_NONE;
  }
  if (Switch == RKG_DISP_FLIP_INJECT_PERFRAME) {
    if (Path != RKG_DISP_FLIP_PATH_PERFRAME) {
      return RKG_DISP_FLIP_INJECT_NONE;
    }
    if (Shadow == 0u && Issued == 0u) {
      return RKG_DISP_FLIP_INJECT_NONE;
    }
    return RKG_DISP_FLIP_INJECT_PERFRAME;
  }
  if (Switch == RKG_DISP_FLIP_INJECT_SLOW) {
    if (Path != RKG_DISP_FLIP_PATH_SLOW) {
      return RKG_DISP_FLIP_INJECT_NONE;
    }
    return RKG_DISP_FLIP_INJECT_SLOW;
  }
  // 值 1 与其它不是 2、3 的非 0 值：设备启动后的第一笔翻转在入口按"段号不是 2"拒绝。
  if (Switch != 0u && Path == RKG_DISP_FLIP_PATH_ENTRY) {
    return RKG_DISP_FLIP_INJECT_ENTRY;
  }
  return RKG_DISP_FLIP_INJECT_NONE;
}

// 开关值 3 在慢路径写点的命中判定（纯函数，任意 IRQL）：RkgDispCalcFlipInject 按慢路径判命中之外，还要本口写点之前的
// 扫描地址能回写（OldUsable 非 0：RkgDispCalcBaseWriteTableLayout 按本口桌面窗口与当前布局判旧地址合格）。旧地址
// 不合格时写点的回写一步跳过，这一笔注入只能得到"回写没确认"，所以不注入，留给下一笔慢路径翻页。返回 RKG_DISP_FLIP_INJECT_*。
// 开关值 3 在慢路径写点的命中判定（纯函数，任意 IRQL）。慢路径翻页只在开机时出现：重启 GPU 设备之后桌面的翻页全部
// 走第 3 版设扫描地址（DIRQL、ContextCount 非 0），一笔慢路径都没有（开发板实测）。开机的第一笔慢路径翻页写的是
// 第二个口，那时这个口的桌面窗口还没绑定过，写点之前读到的扫描地址可能是复位值 0；旧地址不合格时写点跳过回写，
// 注入得到的只是"回写没确认"。因此旧地址不合格时这一笔不注入，留给下一笔慢路径翻页（开发板实测开机有 8 笔）。
uint32_t
RkgDispCalcFlipInjectSlow (uint32_t Switch, uint32_t OldUsable, uint32_t Done)
{
  if (OldUsable == 0u) {
    return RKG_DISP_FLIP_INJECT_NONE;
  }
  return RkgDispCalcFlipInject(Switch, RKG_DISP_FLIP_PATH_SLOW, 0u, 0u, Done);
}

// 把一笔被拒翻转的记账落到源记录上（纯函数，任意 IRQL）：待确认两项清 0、已扫的地址/编号/提交号换成这一笔、
// 地址不可用时 ScanRefused 置 1。调用方读 RKG_DISP_SOURCE、写回。返回 1 = 填好。
// 被拒翻转的记账落到源记录上（纯函数：调用方读 RKG_DISP_SOURCE → 这里 → 逐项写回）。被拒的这一笔不写硬件，
// 于是：待确认的两项清 0（ISR 不会把上一笔搬回来）、已扫的地址与编号换成这一笔、提交号跟这次提交同号、
// 地址不可用时置 ScanRefused。下一次被接受的翻转由调用方按同一字段清 ScanRefused。
uint32_t
RkgDispCalcFlipRefuseApply (const RKG_DISP_FLIP_REFUSE *Plan, int32_t CommitSeq, RKG_DISP_FLIP_RECORD *Rec)
{
  if (Plan == NULL || Rec == NULL) {
    return 0u;
  }
  Rec->PendingPa = 0u;
  Rec->PendingPresentId = 0u;
  Rec->PendingSeq = CommitSeq;
  Rec->ScanPa = Plan->ScanPa;
  Rec->ScanPresentId = Plan->ScanPresentId;
  Rec->ScanSeq = CommitSeq;
  Rec->ScanRefused = Plan->ForceReport;
  return 1u;
}

// 被接受、不等垂直同步读回确认就记成已扫的一笔（端口 1 窗口停在旧提交、降级、慢路径读回已确认、只扫固件帧缓冲）
// 的记账计划（纯函数，任意 IRQL）：已扫的地址与编号是这一笔，不强制上报（ScanRefused 清 0）。四种情形都经它与
// RkgDispFlipRefuseMarkPlan 写回源记录，与被拒的一笔同一组写法。Plan 为空时返回 0。
uint32_t
RkgDispCalcFlipAcceptPlan (uint64_t Pa, uint64_t PresentId, uint32_t Targets, RKG_DISP_FLIP_REFUSE *Plan)
{
  if (Plan == NULL) {
    return 0u;
  }
  Plan->Status = 0u;
  Plan->Report = RKG_DISP_FLIP_REFUSE_NONE;
  Plan->ForceReport = 0u;
  Plan->Targets = Targets;
  Plan->ScanPa = Pa;
  Plan->ScanPresentId = PresentId;
  return 1u;
}

// 拒绝这一笔时已经写进硬件的部分的说明（日志行尾用；纯函数）。按 RKG_DISP_FLIP_WROTE_* 如实写：预核之前的各支
// 一笔没写；慢路径超时本口的地址已写；每帧写点拒绝时叠加窗口笔可能已进影子寄存器、前一个口可能已写并提交。
// 拒绝这一笔时已经写进硬件的部分的说明（拒绝行尾用）。各支按 RKG_DISP_FLIP_WROTE_* 如实写，不一律说"没写"。
const char *
RkgDispCalcFlipWroteName (uint32_t Wrote)
{
  switch (Wrote & (RKG_DISP_FLIP_WROTE_ADDR | RKG_DISP_FLIP_WROTE_SHADOW | RKG_DISP_FLIP_WROTE_PRIOR)) {
    case RKG_DISP_FLIP_WROTE_NONE:
      return "no register written";
    case RKG_DISP_FLIP_WROTE_ADDR:
      return "the scan address of this port was written before this timeout (see the reason for the rollback)";
    case RKG_DISP_FLIP_WROTE_SHADOW:
      return "no desktop address written; the overlay windows of this call are in the shadow set (no cfg_done)";
    case RKG_DISP_FLIP_WROTE_PRIOR:
      return "no desktop address written; the earlier port of this call was written with its cfg_done";
    case (RKG_DISP_FLIP_WROTE_ADDR | RKG_DISP_FLIP_WROTE_PRIOR):
      return "the scan address of this port was written before this timeout and the earlier port too (see the reason)";
    case (RKG_DISP_FLIP_WROTE_SHADOW | RKG_DISP_FLIP_WROTE_PRIOR):
      return "no desktop address written; the overlay windows are in the shadow set and the earlier port was written";
    default:
      return "some registers were written before this refusal (see the reason above)";
  }
}

// 被拒翻转怎样报完成的一句话（日志行尾用；纯函数，回固定字符串）。调用方在拒绝行后面补这一句。
// 被拒翻转怎样报完成的一句话（拒绝行尾用）。三种结论见 RKG_DISP_FLIP_REFUSE_*。
const char *
RkgDispCalcFlipRefuseName (uint32_t Report)
{
  switch (Report) {
    case RKG_DISP_FLIP_REFUSE_NOW:
      return "reported once by the next vertical sync of the running port";
    case RKG_DISP_FLIP_REFUSE_WAIT:
      return "the target port has no vertical sync yet (not lit), its first vertical sync after it lights up reports it";
    case RKG_DISP_FLIP_REFUSE_NONE:
      return "no target is fed by this source, nothing reports it (the same as a flip ignored)";
    default:
      return "how it is reported is unknown";
  }
}

// ---- 扫描行估算 -----------------------------------------------------------------------------------------------------
// VOP2 的当前行寄存器未查到，所以不读硬件位置，按时间换算：上一次垂直同步之后的
// 时间占一帧的几分之几，就是扫到第几行。两个输入都来自第一个口正在用的那组时序：总行数取 VP 的
// DSP_VTOTAL_VS_END 高 16 位，一帧的长度取实测的相邻两次垂直同步间隔（见 dispout_irq.c）。
// 相位假设未验证：输入的时刻取自 FS_FIELD，这里把它当成帧首（第 0 行）。设计文档把 VP_INT_FS = BIT(0) 记
// 作"帧开始"，把 FS_FIELD = BIT(5) 记作 Linux 报 vblank 的位 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2347-2348]。若
// FS_FIELD 落在消隐起点，估算的扫描行会偏约 ActiveLines（1080p 约 1080 行）。中断位与换算不改，留上板核对。
// 调用方在 DIRQL 或 DISPATCH_LEVEL 调，两个函数都是纯算术。

// 扫描行估算。VtTotal 取 VP 的 DSP_VTOTAL_VS_END 高 16 位；ScanLine 按最近一次垂直同步的 QPC
// 与一帧的总行数换算，落在消隐区时报最后一有效行并置 InVerticalBlank；数据不足时返回 0、两个输出清零。
uint32_t
RkgDispCalcVtTotal (uint32_t VtTotalVsEnd)
{
  return VtTotalVsEnd >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT;
}

// 本口一帧的有效行数：取 VP 正在扫的那组时序的 DSP_VACT_ST_END（高半字场有效区起始行、低半字结束行），与总行数
// 同一个来源。它是目标时序的有效行，不是为本口提供画面的源的高：源经路径缩放铺到目标上时两者不同（源 1080 行、目标
// 2160 行），系统按目标查扫描行。Linux 的 vop2 写这一个字时同样只用目标时序：vact_st = crtc_vtotal −
// crtc_vsync_start，vact_end = vact_st + crtc_vdisplay [参考: ext-src/rockchip-kernel-6.1-crosscheck/drivers/gpu/drm/
// rockchip/rockchip_drm_vop2.c 的 vop2_crtc_atomic_enable]。隔行时这一个字只描述一场（纵向按半场取），整帧是两倍。
// 结束行不大于起始行（寄存器还没有时序）时返回 0，调用方按没有可报的行处理。
uint32_t
RkgDispCalcScanActive (uint32_t VactStEnd, uint32_t Interlaced)
{
  uint32_t St = VactStEnd >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT;
  uint32_t End = VactStEnd & RKG_DISP_VOP2_VP_VS_END_MASK;

  if (End <= St) {
    return 0u;
  }
  return (Interlaced != 0u) ? ((End - St) * 2u) : (End - St);
}

// 场有效区的起始行：DSP_VACT_ST_END 的高半字。行计数（dsp_vcnt）的 0 是帧首，不是第一个有效行，所以换算行号时要把
// 它减掉（相位依据见 RkgDispCalcScanLineVcnt）。
uint32_t
RkgDispCalcScanActiveStart (uint32_t VactStEnd)
{
  return VactStEnd >> RKG_DISP_VOP2_VP_VTOTAL_SHIFT;
}

// 扫描行查询的目标判定。目标 0、1 由同号的 HDMI 口出像素（VP2、VP1），目标 2（DP）由 VP0 出像素。目标号不小于
// RKG_DISP_TGT_COUNT 或不在 Reported（已向系统报告的目标位图，bit n = 目标 n；开关 DpPort = 0 时没有 bit2）里时回
// BAD。出像素的 VP 不在扫本驱动给的时序时没有可报的位置，回 NOT_READY：第一个口要已接管（读回的固件扫描地址可用），
// 第二个口要已点亮（VP1 在跑、FS_FIELD 开着），目标 2 要已点亮（DpAppliedValid：VP0 按已应用的模式出帧，帧开始的
// 时刻由 VP0 的中断记）。返回 RKG_DISP_SCAN_TGT_*。
uint32_t
RkgDispCalcScanTarget (uint32_t Target, uint32_t Reported, uint32_t Port0TakenOver, uint32_t Port1Lit, uint32_t DpLit)
{
  uint32_t Ready;

  if (Target >= RKG_DISP_TGT_COUNT || (Reported & (1u << Target)) == 0u) {
    return RKG_DISP_SCAN_TGT_BAD;
  }
  Ready = (Target == RKG_DISP_PORT0) ? Port0TakenOver : ((Target == RKG_DISP_PORT1) ? Port1Lit : DpLit);
  return (Ready != 0u) ? RKG_DISP_SCAN_TGT_OK : RKG_DISP_SCAN_TGT_NOT_READY;
}

// 1 = 算出了行；0 = 数据不足，两个输出都清零。先判有没有可算的输入（同步时刻、帧长、行数），再换算。
// Elapsed × TotalLines 最多约 100 ms × 65535 行，64 位放得下，不用再分步。
// 估出来的数是行计数（0 = 帧首），不是有效区内的行号：换算交给 RkgDispCalcScanLineVcnt，与读寄存器的那两条路同一份
// 相位（ActiveStart 是场有效区的起始计数，调用方从 DSP_VACT_ST_END 的高半字取）。
uint32_t
RkgDispCalcScanLine (const RKG_DISP_SCAN_DESC *Scan, uint32_t ActiveStart, uint32_t *ScanLine,
                     uint32_t *InVerticalBlank)
{
  RKG_DISP_SCAN_VCNT_VIEW View;
  uint64_t Elapsed;
  uint32_t Line;

  if (ScanLine != NULL) {
    *ScanLine = 0;
  }
  if (InVerticalBlank != NULL) {
    *InVerticalBlank = 0;
  }
  if (Scan == NULL || ScanLine == NULL || InVerticalBlank == NULL) {
    return 0;
  }
  // 还没有垂直同步、还没测到一帧的长度、或模式没提交（有效行为 0）时算不出来。
  if (Scan->Vsync100ns == 0 || Scan->TotalLines == 0 || Scan->ActiveLines == 0 ||
      Scan->ActiveLines > Scan->TotalLines) {
    return 0;
  }
  if (Scan->Period100ns < RKG_DISP_SCAN_PERIOD_MIN_100NS || Scan->Period100ns > RKG_DISP_SCAN_PERIOD_MAX_100NS) {
    return 0;
  }
  // 查询早于最近一次同步（时钟回绕或采样次序）时按帧首算，不出负数。
  Elapsed = (Scan->Now100ns > Scan->Vsync100ns) ? (Scan->Now100ns - Scan->Vsync100ns) : 0;
  // 掉过同步时按整数帧回绕：垂直同步是周期事件，隔了几帧之后的等待仍落在帧内的同一处。
  Elapsed %= Scan->Period100ns;
  Line = (uint32_t)(Elapsed * (uint64_t)Scan->TotalLines / Scan->Period100ns);
  if (Line >= Scan->TotalLines) {
    Line = Scan->TotalLines - 1u;                 // 除法取整的保险：结果一定小于总行数
  }
  // 逐行只有一个有效区：从 ActiveStart 起、共 ActiveLines 行，其余都是消隐。
  View.TotalLines = Scan->TotalLines;
  View.ActiveStart = ActiveStart;
  View.ActiveLines = Scan->ActiveLines;
  View.FieldLines = 0u;
  View.Field1Start = 0u;
  return RkgDispCalcScanLineVcnt(&View, Line, ScanLine, InVerticalBlank);
}

// 行计数（dsp_vcnt）换算成有效区内的行号。相位：计数的 0 是帧首，即场同步脉冲的起点，不是消隐起点、也不是第一个
// 有效行。依据两条：
//   * RK3588 TRM Part2 7.5.2.1 的 SYS_CTRL_STATUS0[28:16] dsp_vcnt 只写"video output0 vertical counter"，帧内次序看
//     同一节的垂直时序图（Fig. 7-48 逐行、Fig. 7-50 隔行）：dsp_vs_end → dsp_vact_st → dsp_vact_end → dsp_vtotal，
//     场同步排在最前，场有效区的起始行是 DSP_VACT_ST_END 的高半字（dsp_vact_st）。
//   * Linux 的 vop2 驱动把这条次序写死了：rockchip_drm_vop2.c 的 vop2_core_clks_enable 之前那段注释画的是
//     "| Vsync | Vbp | Vactive | Vfp |"，并写"each frame starts at the start of the Vsync pulse which is signaled by
//     the FRAME_SYNC interrupt"；同一文件写 dsp_vs_end = vsync_len、vact_st_end 的高半字 = vtotal − vsync_start
//     （两处都在 ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c：前者是 vop2_core_clks_enable 的上方，后者在
//     vop2_crtc_atomic_enable 写时序的地方），并且用 FS_FIELD 的中断做"帧首是否到"的判断（vop2_fs_irq_is_pending）。
// 所以行号 = 计数 − ActiveStart（第一场的 dsp_vact_st），落在有效区之外（含帧首到有效区起点之间的场同步与后肩、
// 以及有效区结束之后的场同步与前后肩）算消隐，ScanLine 报最后一有效行（DXGKARG_GETSCANLINE 的范围是
// 0～有效高−1）。可变模式与固定模式已经在用的 RkgVrrCalcScanLine 也是同一条口径（减 VactSt）。
// 隔行时计数数整帧（两场合计，0～TotalLines−1）：第一场的有效区从 ActiveStart 起、共 FieldLines 行，第二场从
// Field1Start 起、共 FieldLines 行，行号接在第一场之后（ActiveLines 是两场之和）。第二场的起点是 VOP2 自己写进
// DSP_VACT_ST_END_F1 的高半字（Linux 在 vop2_crtc_atomic_enable 里写的就是 vtotal + vact_st + 1），不是第一场起点
// 加一帧的一半，读寄存器比推导稳。
// 超过总行数只可能是读的时机落在改写总行数的那一帧、或寄存器换了模式，按总行数取模回绕。
// 1 = 算出了行；0 = 模式没提交（有效行为 0）或行数自相矛盾，两个输出都清零。
uint32_t
RkgDispCalcScanLineVcnt (const RKG_DISP_SCAN_VCNT_VIEW *View, uint32_t Vcnt, uint32_t *ScanLine,
                         uint32_t *InVerticalBlank)
{
  uint32_t Line;

  if (ScanLine != NULL) {
    *ScanLine = 0;
  }
  if (InVerticalBlank != NULL) {
    *InVerticalBlank = 0;
  }
  if (View == NULL || ScanLine == NULL || InVerticalBlank == NULL) {
    return 0;
  }
  if (View->TotalLines == 0 || View->ActiveLines == 0 || View->ActiveLines > View->TotalLines) {
    return 0;
  }
  Line = Vcnt % View->TotalLines;
  if (View->FieldLines == 0) {
    // 逐行：一个有效区。
    if (Line >= View->ActiveStart && Line - View->ActiveStart < View->ActiveLines) {
      *ScanLine = Line - View->ActiveStart;
      return 1;
    }
  } else {
    // 隔行：两个有效区，第二个的行号接在第一个之后。行数对不上（一场的行不少于整帧、第二个起点不在第一个之后或
    // 越过总行数）时按没有可报的行处理：换算出来的行号会越过有效区。
    if (View->FieldLines >= View->ActiveLines || View->Field1Start <= View->ActiveStart ||
        View->Field1Start >= View->TotalLines) {
      return 0;
    }
    if (Line >= View->Field1Start) {
      if (Line - View->Field1Start < View->FieldLines) {
        *ScanLine = View->FieldLines + (Line - View->Field1Start);
        return 1;
      }
    } else if (Line >= View->ActiveStart && Line - View->ActiveStart < View->FieldLines) {
      *ScanLine = Line - View->ActiveStart;
      return 1;
    }
  }
  *InVerticalBlank = 1;
  *ScanLine = View->ActiveLines - 1u;
  return 1;
}

// 成功查询的日志这一刻该不该记：同一个目标每 RKG_DISP_SCAN_LOG_GAP_MS 一行。Last100ns 是上一次记这一行的时刻
// （0 = 这次加载还没记过），与 Now100ns 同口径（KeQueryInterruptTimePrecise，100 ns）。
// 按时间限频而不是按调用进程：这个 DDI 不在调用方的进程上下文里进来，Pid 换不动。
// 1 = 记；0 = 距上一次不到间隔，或时钟倒退（按不记处理：少一行日志不影响判读，多写会灌满环）。
uint32_t
RkgDispCalcScanLogDue (uint64_t Last100ns, uint64_t Now100ns)
{
  if (Last100ns == 0u) {
    return 1u;                                   // 这次加载还没记过：第一条成功查询必记
  }
  if (Now100ns < Last100ns) {
    return 0u;
  }
  return ((Now100ns - Last100ns) / 10000u >= (uint64_t)RKG_DISP_SCAN_LOG_GAP_MS) ? 1u : 0u;
}

// ---- 多平面叠加这一次翻页的平面参数 ---------------------------------------------------------------------------------
// 系统在 dwm 退出与改拓扑时经 SetVidPnSourceAddressWithMultiPlaneOverlay 发一次关平面翻页。驱动只接一个平面
// （图层 0），源 0 与源 1 都接，所以这里只看四项：源、平面数、图层号、平面是否开着。段与地址仍由
// 翻页本体按提交模式核。
// 平面数为 0 或平面没开是正常情况（关平面）：回 MPO_OFF，调用方不写寄存器、继续扫上一帧。
// 源 2 是目标 2（DP），只有桌面一个平面：单平面的层 0 仍然放行（翻页本体写 CLUSTER0 的扫描地址），多于一个
// 平面或别的图层号按没有叠加平面拒绝。源号上限因此是 RKG_DISP_TGT_DP。
// 源号的个数，与 dispout.h 的 RKG_DISP_SRC_COUNT 一致（本文件不包含 dispout.h，照 MPO_* 的做法写一份常量）。
#define RKG_DISP_MPO_SRC_COUNT 2u

// 平面参数只看这几项：源、平面数、图层号、平面是否开着。段与地址由翻页本体按提交模式核对。
uint32_t
RkgDispCalcMpoCheck (uint32_t Source, uint32_t PlaneCount, uint32_t LayerIndex, uint32_t Enabled)
{
  // 源号越界才判错：每个源各为一个口提供画面，扩展时系统经这一版把源 1 的每帧翻页也交过来。
  // 按"不是源 0"拒会让源 1 的翻页队列卡住。源 2 是目标 2，理由见上面的说明。
  if (Source > RKG_DISP_TGT_DP) {
    return RKG_DISP_MPO_SOURCE;
  }
  if (PlaneCount == 0) {
    return RKG_DISP_MPO_OFF;
  }
  // 多于一个平面要 VOP2 的混合槽与逐平面的核对，现在不做：拒绝比只扫第一个平面安全。
  if (PlaneCount > 1) {
    return RKG_DISP_MPO_PLANES;
  }
  if (Enabled == 0) {
    return RKG_DISP_MPO_OFF;
  }
  // 图层 0 才是每个口唯一绑定的那个窗口；其它图层号现在没有可写的窗口。
  if (LayerIndex != 0) {
    return RKG_DISP_MPO_LAYER;
  }
  return RKG_DISP_MPO_OK;
}

// ---- 第 3 版的平面参数 ----------------------------------------------------------------------------------------------
// 第 3 版的核对。PlaneNull = 平面表或第 0 个平面为空，ContextCount / ContextNull = 平面的上下文
// 数量与上下文表（或第 0 项）是否为空。回值同上，另加 RKG_DISP_MPO_PLANE / RKG_DISP_MPO_CONTEXT。
// 判序：源 → 平面数 0 → 平面指针 → 平面数 > 1 → 开着 → 图层 → 上下文。
// 第 3 版的平面表是 DXGK_MULTIPLANE_OVERLAY_PLANE3 的指针数组，平面与上下文都可能为空指针；平面是否开着在
// 平面自己的 InputFlags.Enabled 里，没有第 1 版的 Enabled 字段。能判的五项在这里判，段与地址的分支与第 1 版
// 完全相同（交给翻页本体）。判序：源 → 平面数 0 → 平面指针 → 平面数 > 1 → 开着 → 图层 → 上下文。
// 平面数为 0 时系统不给平面表，所以先看平面数：此时凭空指针判"平面为空"会把正常的关平面翻页判成拒绝。
uint32_t
RkgDispCalcMpo3Check (uint32_t Source, uint32_t PlaneCount, uint32_t PlaneNull, uint32_t LayerIndex,
                      uint32_t Enabled, uint32_t ContextCount, uint32_t ContextNull)
{
  // 源号越界才判错，理由同第 1 版的 RkgDispCalcMpoCheck（源 2 只接单平面）。
  if (Source > RKG_DISP_TGT_DP) {
    return RKG_DISP_MPO_SOURCE;
  }
  if (PlaneCount == 0) {
    return RKG_DISP_MPO_OFF;
  }
  // 平面数非 0 却给不出第 0 个平面：没有图层号可看，也没有分配可扫。
  if (PlaneNull != 0) {
    return RKG_DISP_MPO_PLANE;
  }
  if (PlaneCount > 1) {
    return RKG_DISP_MPO_PLANES;
  }
  if (Enabled == 0) {
    return RKG_DISP_MPO_OFF;
  }
  if (LayerIndex != 0) {
    return RKG_DISP_MPO_LAYER;
  }
  // 平面开着但要扫的地址在上下文里：没有上下文就不知道扫哪儿。第 3 版没有 v1 的 AllocationSegment/
  // AllocationAddress，只能取上下文数据。
  if (ContextCount == 0 || ContextNull != 0) {
    return RKG_DISP_MPO_CONTEXT;
  }
  return RKG_DISP_MPO_OK;
}

// ---- 多平面翻页的完成上报 ---------------------------------------------------------------------------------------------
// 带多平面标志（DXGK_PRESENTFLAGS.FlipWithMultiPlaneOverlay）的呈现，系统建的翻页项只认带平面 PresentId 的垂直同步：
// dxgmms2 比对翻页项时，通知是 CRTC_VSYNC 而翻页项带多平面标志就直接判"不是这一张"，翻页永远不完成，2 秒后按
// 翻页队列超时进入超时恢复。按地址报只适用于普通翻页。
// 正在等确认的若是一次普通翻页，仍按地址报：按编号报会让系统拿上一帧的编号去比这张普通翻页，可能把它提前完成。
// 声明了硬件翻页队列之后，完成改为"写翻页日志、上报日志下标"：本源至少一层有日志缓冲、现在扫的这一帧带编号时
// 报类型 18（HwfqDeclared 与 HwfqLogBuf 两个输入为 0 时结果与没有硬件翻页队列时逐格相同）。
// 两个入口：RkgDispCalcVsyncKind 是起点的四个输入（上面两个新输入取 0），保留给只看类型 3 与 10 的调用方与单测；
// 显示一侧调 RkgDispCalcVsyncKindEx，带两个新输入。
uint32_t
RkgDispCalcVsyncKindEx (uint32_t CapsOn, uint64_t ScanPresentId, uint64_t PendingPa, uint64_t PendingPresentId,
                        uint32_t HwfqDeclared, uint32_t HwfqLogBuf)
{
  if (CapsOn == 0u) {
    return RKG_DISP_VSYNC_CRTC;          // 没报多平面叠加：系统不发带多平面标志的翻页
  }
  if (PendingPa != 0u && PendingPresentId == 0u) {
    return RKG_DISP_VSYNC_CRTC;          // 等确认的是普通翻页：只有地址能完成它
  }
  if (ScanPresentId == 0u) {
    return RKG_DISP_VSYNC_CRTC;          // 这一帧没有编号（第 1 版翻页、模式切换）：地址是唯一能完成它的
  }
  if (HwfqDeclared != 0u && HwfqLogBuf != 0u) {
    return RKG_DISP_VSYNC_MPO3;          // 硬件翻页队列：报各层的日志下标
  }
  return RKG_DISP_VSYNC_MPO2;
}

uint32_t
RkgDispCalcVsyncKind (uint32_t CapsOn, uint64_t ScanPresentId, uint64_t PendingPa, uint64_t PendingPresentId)
{
  return RkgDispCalcVsyncKindEx(CapsOn, ScanPresentId, PendingPa, PendingPresentId, 0u, 0u);
}

// ---- 探查档的自退出 ---------------------------------------------------------------------------------------------------
// 开关 Mpo = 2（探查档）时，本次加载只要发生过一次超时恢复就退：调用方把 Parameters\Mpo 改回 0 并刷盘。
// 只认原值 2：0 本来就关着，1 与按 1 处理的其它值是维护者有意打开的正式档，不替他改。退过一次不再退。
// 探查档的值与 dispout.h 的开关说明一致（本文件不包含 dispout.h）。
#define RKG_DISP_MPO_PROBE_VALUE 2u
// 开关 Mpo = 2（探查档）时，本次加载只要发生过一次超时恢复（ResetFromTimeout 被调过），就把 Parameters\Mpo 改回 0
// 并刷盘，写一行原因。下次开机不再进探查档，免得每次开机都超时恢复到蓝屏。本次加载已报给系统的能力不改。
// 纯函数：Mpo 是开关原值，TimeoutResets 是本次加载的超时恢复次数，Exited 非 0 表示已经退过。返回 1 = 现在退。
// 纯函数在 dispout_calc.c（它不包含本文件），探查档的值 2 在那边另写一份。
uint32_t
RkgDispCalcMpoProbeExit (uint32_t Mpo, uint32_t TimeoutResets, uint32_t Exited)
{
  return (Mpo == RKG_DISP_MPO_PROBE_VALUE && TimeoutResets != 0u && Exited == 0u) ? 1u : 0u;
}

// ---- 光圈段的段标志字 ------------------------------------------------------------------------------------------------
// 直接翻转要求段带 DXGK_SEGMENTFLAGS 的 DirectFlip 位：VidMm 只在这个段里为直接翻转的分配钉页，再从它扫描。
// 开关为 0 时逐位返回原值，只渲染的路径不报这个能力。其余位沿用段描述取值（Aperture | CpuVisible）；
// 光圈段不报 PopulatedFromSystemMemory（该位在光圈段上无效且被忽略）。

// 直接翻转。SegFlags 给光圈段的段标志字加 DirectFlip 位（GpuDisplay = 0 时原值返回，缺省路径不变）；
// DirectFlipMode 判提交模式能否直接扫（32 位 RGB、行距装得下一行、整面 < 4 GiB），翻页路径据此回
// STATUS_INVALID_PARAMETER（RKG_DISP_FLIP_REJ_FORMAT）。两个都不访问状态，翻页路径在 DISPATCH/DIRQL 调。
uint32_t
RkgDispCalcSegFlags (uint32_t BaseFlags, uint32_t GpuDisplay)
{
  return (GpuDisplay != 0) ? (BaseFlags | RKG_DISP_SEGDESC_F_DIRECTFLIP) : BaseFlags;
}

// ---- 直接翻转的提交模式核对 -----------------------------------------------------------------------------------------
// 直接翻转把交换链的缓冲直接交给 VOP2 扫，中间没有 blit 改格式与行距，所以三条一起成立才算能直接扫：
//   格式：32 位 RGB 两档（A8R8G8B8、X8R8G8B8）。VOP2 的图层按 32 位像素配，别的格式要经 blit 换。
//   行距：装得下一行（>= 宽 × 4）。
//   尺寸：几何非 0，整面字节数可算且 < 4 GiB（与翻页核对同一口径，RkgDispCalcFlipSpan）。
// 分配本身的格式与行距在 SetVidPnSourceAddress 里看不到（DDI 只给段号与段内地址），所以核的是提交模式。

uint32_t
RkgDispCalcDirectFlipMode (const RKG_DISP_MODE_DESC *Mode)
{
  if (Mode == NULL) {
    return 0;
  }
  if (Mode->Format != RKG_DISP_FMT_A8R8G8B8 && Mode->Format != RKG_DISP_FMT_X8R8G8B8) {
    return 0;
  }
  return (RkgDispCalcFlipSpan(Mode->Width, Mode->Height, Mode->Pitch) != 0) ? 1u : 0u;
}

// ---- 第一个口的完整时序 ---------------------------------------------------------------------------------------------
// 系统在驱动提供 ControlInterrupt（硬件垂直同步）时要求目标模式带完整时序：目标模式集里 VSync、HSync、
// PixelRate 全填 NOTSPECIFIED 会被 dxgkrnl 以 STATUS_GRAPHICS_INVALID_FREQUENCY 拒掉
// [反汇编: dxgkrnl 10.0.26100.9444 的 AddModeImpl，全 NOTSPECIFIED 分支查 SupportHWVSync 后失败]。
// 旧 HDMI 显示驱动不用填，是因为它按 KMDOD 约束把 ControlInterrupt 置 NULL（archive/display/disp.c）。
// 这里把固件设在 VP2 上的时序换成系统要的字段。寄存器原文的布局与 archive/display/vop2.c 的读法相同：
//   HTOTAL_HS_END = (总列数 << 16) | 行同步结束
//   HACT_ST_END   = (行有效起点 << 16) | 行有效结束
//   VTOTAL_VS_END = (总行数 << 16) | 场同步结束
//   VACT_ST_END   = (场有效起点 << 16) | 场有效结束
// DSP_CTRL bit7 = 隔行（同 archive/display/vop2.c:449 的 INTERLACE 掩码）。刷新率取实测值，0 = 还没测到，按 60 Hz。
// 行频 = 总行数 × 刷新率；像素时钟 = 总列数 × 总行数 × 刷新率（三者同一组时序，恒等）。
// 读回不合理（几何矛盾、有效区或频率越界）时整组改用 CEA-861 1920x1080@60，返回 0；读回可用返回 1。

#define RKG_DISP_SIGNAL_MIN_ACTIVE     100u        // dxgkrnl 的视频信号校验下限（TotalSize/ActiveSize >= 100）
#define RKG_DISP_SIGNAL_MAX_ACTIVE     16384u
#define RKG_DISP_SIGNAL_MAX_REFRESH    1000u
#define RKG_DISP_SIGNAL_DEF_REFRESH    60u         // 没测到刷新率时的假设
#define RKG_DISP_SIGNAL_MIN_PIXEL_HZ   1000000u    // dxgkrnl 的像素时钟下限（1 MHz）
#define RKG_DISP_100NS_PER_SECOND        10000000ull // QPC / KeQueryInterruptTimePrecise 的单位：100 ns
#define RKG_DISP_CEA_HTOTAL            2200u       // CEA-861 1080p60
#define RKG_DISP_CEA_VTOTAL            1125u
#define RKG_DISP_CEA_HACTIVE           1920u
#define RKG_DISP_CEA_VACTIVE           1080u
#define RKG_DISP_CEA_VSYNC_HZ          60u
#define RKG_DISP_CEA_HSYNC_HZ          67500u
#define RKG_DISP_CEA_PIXEL_HZ          148500000u

// 第一个口的完整时序。RefreshHz 取实测帧长（RkgDispCalcRefreshHz），0 时按 60 Hz；
// SignalFromTiming 把四个时序寄存器原文换成总尺寸、有效区、刷新率、行频、像素时钟与隔行位，
// 读回不合理时整组回 CEA-861 1920x1080@60 并返回 0。SignalFallback 单独给出那组 CEA 值。
// 实测帧长换成刷新率：Period100ns = 相邻两次 FS_FIELD 的间隔（100 ns 单位）。四舍五入到整数 Hz，
// 60 Hz 的实测值在 166666 与 166667 之间跳，两次都要算出 60。超出 1～1000 Hz 返回 0（没测到）。
uint32_t
RkgDispCalcRefreshHz (uint64_t Period100ns)
{
  uint64_t Hz;

  if (Period100ns == 0) {
    return 0u;
  }
  Hz = (RKG_DISP_100NS_PER_SECOND + Period100ns / 2u) / Period100ns;
  if (Hz < 1u || Hz > RKG_DISP_SIGNAL_MAX_REFRESH) {
    return 0u;
  }
  return (uint32_t)Hz;
}

// CEA-861 1920x1080@60 的一整组值；读回不可用与调用方拒绝读回时都用它。出参可为 NULL。
void
RkgDispCalcSignalFallback (uint32_t *HTotal, uint32_t *VTotal, uint32_t *HActive, uint32_t *VActive,
                           uint32_t *VSyncHz, uint32_t *HSyncHz, uint32_t *PixelRateHz, uint32_t *Interlaced)
{
  if (HTotal != NULL) {
    *HTotal = RKG_DISP_CEA_HTOTAL;
  }
  if (VTotal != NULL) {
    *VTotal = RKG_DISP_CEA_VTOTAL;
  }
  if (HActive != NULL) {
    *HActive = RKG_DISP_CEA_HACTIVE;
  }
  if (VActive != NULL) {
    *VActive = RKG_DISP_CEA_VACTIVE;
  }
  if (VSyncHz != NULL) {
    *VSyncHz = RKG_DISP_CEA_VSYNC_HZ;
  }
  if (HSyncHz != NULL) {
    *HSyncHz = RKG_DISP_CEA_HSYNC_HZ;
  }
  if (PixelRateHz != NULL) {
    *PixelRateHz = RKG_DISP_CEA_PIXEL_HZ;
  }
  if (Interlaced != NULL) {
    *Interlaced = 0u;
  }
}

uint32_t
RkgDispCalcSignalFromTiming (uint32_t HTotalHsEnd, uint32_t HactStEnd, uint32_t VTotalVsEnd,
                             uint32_t VactStEnd, uint32_t DspCtrl, uint32_t RefreshHz,
                             uint32_t *HTotal, uint32_t *VTotal, uint32_t *HActive, uint32_t *VActive,
                             uint32_t *VSyncHz, uint32_t *HSyncHz, uint32_t *PixelRateHz, uint32_t *Interlaced)
{
  uint32_t Ht = HTotalHsEnd >> 16;
  uint32_t Vt = VTotalVsEnd >> 16;
  uint32_t Hs = HactStEnd >> 16;
  uint32_t He = HactStEnd & 0xFFFFu;
  uint32_t Vs = VactStEnd >> 16;
  uint32_t Ve = VactStEnd & 0xFFFFu;
  uint32_t Ha;
  uint32_t Va;
  uint32_t Hz = (RefreshHz != 0u) ? RefreshHz : RKG_DISP_SIGNAL_DEF_REFRESH;
  uint32_t Hf;
  uint32_t Il = ((DspCtrl >> 7) & 1u);
  uint64_t Clock;
  uint32_t Ok = 0;

  // 起点必须小于终点；先判再减，免得无符号下溢算出荒唐的有效区。
  Ha = (He > Hs) ? (He - Hs) : 0u;
  Va = (Ve > Vs) ? (Ve - Vs) : 0u;
  if (Hz >= 1u && Hz <= RKG_DISP_SIGNAL_MAX_REFRESH &&
      Ht > Ha && Vt > Va &&
      Ha >= RKG_DISP_SIGNAL_MIN_ACTIVE && Ha <= RKG_DISP_SIGNAL_MAX_ACTIVE &&
      Va >= RKG_DISP_SIGNAL_MIN_ACTIVE && Va <= RKG_DISP_SIGNAL_MAX_ACTIVE &&
      Vt >= RKG_DISP_SIGNAL_MIN_ACTIVE) {
    Clock = (uint64_t)Ht * (uint64_t)Vt * (uint64_t)Hz;
    if (Clock >= RKG_DISP_SIGNAL_MIN_PIXEL_HZ && Clock <= 0xFFFFFFFFull) {
      Hf = Vt * Hz;                          // 每秒扫过的总行数
      if (HTotal != NULL) {
        *HTotal = Ht;
      }
      if (VTotal != NULL) {
        *VTotal = Vt;
      }
      if (HActive != NULL) {
        *HActive = Ha;
      }
      if (VActive != NULL) {
        *VActive = Va;
      }
      if (VSyncHz != NULL) {
        *VSyncHz = Hz;
      }
      if (HSyncHz != NULL) {
        *HSyncHz = Hf;
      }
      if (PixelRateHz != NULL) {
        *PixelRateHz = (uint32_t)Clock;
      }
      if (Interlaced != NULL) {
        *Interlaced = Il;
      }
      Ok = 1u;
    }
  }
  if (Ok == 0u) {
    RkgDispCalcSignalFallback(HTotal, VTotal, HActive, VActive, VSyncHz, HSyncHz, PixelRateHz, Interlaced);
  }
  return Ok;
}

// ---- 只管一次开机的显示开关 -----------------------------------------------------------------------------------------
// 新路径开机就蓝屏时 ssh 连不上、删不掉开关，所以一次性试用交给 Windows 启动管理器：display-path.ps1 复制一个
// 启动项，在它的 loadoptions 里加标记词，用 bootsequence 只启动它一次。内核把 loadoptions 放进 SystemStartOptions，
// DriverEntry 读到标记就按 GpuDisplay = 1 走；再下一次开机回到缺省启动项，没有标记，不接管第一个口。
// 不在驱动里删注册表开关：我们的 DriverEntry 在会话管理器之前跑，注册表还不能写盘，ZwFlushKey 返回 0xC000014D
// （STATUS_REGISTRY_IO_FAILED，开发板每次开机都这样）。

// SystemStartOptions 的分隔符：空白与 NUL（开发板原文 " TESTSIGNING  NOEXECUTE=OPTIN  FVEBOOT=9932800  NOVGA"）。
static uint32_t
RkgDispCalcOptSep (uint32_t C)
{
  return (C == 0u || C == ' ' || C == '\t' || C == '\r' || C == '\n') ? 1u : 0u;
}

static uint32_t
RkgDispCalcUpper (uint32_t C)
{
  return (C >= 'a' && C <= 'z') ? (C - 'a' + 'A') : C;
}

// OptHasWord 在 SystemStartOptions（UTF-16，Chars 个字符）里按词找 ASCII 词，词首可带 '/'，不分大小写；
// SwitchAtLoad 给出本次加载的 GpuDisplay：有启动标记按 1（*FromBoot = 1），否则取注册表原值。
// Opts 是 SystemStartOptions 的 UTF-16 内容（Chars 个字符，不要求 NUL 结尾），Word 是 ASCII 标记词。
// 按词匹配：词首可带一个 '/'，ASCII 字母不分大小写。标记只是别的词的一部分（如 XRKGPUDISPLAY、
// RKGPUDISPLAY=1）时不算，免得别的启动选项碰巧含这几个字母就接管第一个口。返回 1 = 有这个词。
uint32_t
RkgDispCalcOptHasWord (const uint16_t *Opts, uint32_t Chars, const char *Word)
{
  uint32_t WordLen = 0;
  uint32_t i = 0;

  if (Opts == NULL || Word == NULL) {
    return 0;
  }
  while (Word[WordLen] != '\0') {
    WordLen++;
  }
  if (WordLen == 0) {
    return 0;
  }
  while (i < Chars) {
    uint32_t Start;
    uint32_t End;
    uint32_t k;

    while (i < Chars && RkgDispCalcOptSep(Opts[i]) != 0u) {
      i++;
    }
    Start = i;
    while (i < Chars && RkgDispCalcOptSep(Opts[i]) == 0u) {
      i++;
    }
    End = i;
    if (Start < End && Opts[Start] == '/') {
      Start++;
    }
    if (End - Start != WordLen) {
      continue;
    }
    for (k = 0; k < WordLen; k++) {
      if (RkgDispCalcUpper(Opts[Start + k]) != RkgDispCalcUpper((uint8_t)Word[k])) {
        break;
      }
    }
    if (k == WordLen) {
      return 1;
    }
  }
  return 0;
}

// 本次加载按哪个 GpuDisplay 值走。启动标记优先：带标记的那次开机按 1 走；没有标记时返回
// Parameters\GpuDisplay 的原值，没有时由调用方给缺省值（现为 1）。*FromBoot = 1 表示值来自启动标记。
uint32_t
RkgDispCalcSwitchAtLoad (const uint16_t *Opts, uint32_t Chars, const char *Marker, uint32_t RegGpuDisplay,
                         uint32_t *FromBoot)
{
  uint32_t Boot = RkgDispCalcOptHasWord(Opts, Chars, Marker);

  if (FromBoot != NULL) {
    *FromBoot = Boot;
  }
  return (Boot != 0u) ? 1u : RegGpuDisplay;
}

// ---- Present 分类 ---------------------------------------------------------------------------------------------------
// RKG_DISP_PRESENT_* 的正式定义在 dispout.h（ddi.c 用）。本文件是纯函数文件，不能包含 dispout.h（它带
// rk3588gpu.h 与内核头），所以这里给同一组值；两者靠 H11 的主机单测按数值核对。

// 按 DXGK_PRESENTFLAGS 的位给 Present 分类，返回 RKG_DISP_PRESENT_*。Blt 或 ColorFill 置位时不按
// flip 算；两个都置位时按 Blt（DxgkDdiPresent 的 flip 判据本来就把这两种都排除）。不访问状态。
// 位值与 [SDK: d3dkmddi.h DXGK_PRESENTFLAGS] 一致。判据与 ddi.c 的 flip 分支相同：Blt 或 ColorFill 置位时即使
// Flip 也在也不算翻页。两个位都置位时按 Blt 归类（顺序只影响计数，不影响返回码）。
uint32_t
RkgDispCalcPresentClass (uint32_t Flags)
{
  const uint32_t Blt          = 0x00000001u;
  const uint32_t ColorFill    = 0x00000002u;
  const uint32_t Flip         = 0x00000004u;
  const uint32_t FlipNoWait   = 0x00000008u;
  const uint32_t FlipMpo      = 0x00001000u;
  const uint32_t FlipRedirect = 0x00002000u;

  if ((Flags & (Blt | ColorFill)) != 0u) {
    return ((Flags & Blt) != 0u) ? RKG_DISP_PRESENT_BLT : RKG_DISP_PRESENT_FILL;
  }
  if ((Flags & (Flip | FlipNoWait | FlipMpo | FlipRedirect)) != 0u) {
    return RKG_DISP_PRESENT_FLIP;
  }
  return RKG_DISP_PRESENT_OTHER;
}

// ---- Blt / ColorFill 的纯函数（矩形类型 RKG_DISP_BLT_RECT 在 dispout_calc.h） ---------------------------------------

// Rect：两个矩形都非空、完全落在各自表面内、尺寸相同 → 返回 1，*Clip = 求交后的有效矩形；否则返回 0（调用者按
// INVALID_PARAMETER 拒绝，不做静默裁剪）。Row：按 32 位字拷 WidthPixels 个像素，回拷贝的像素数（参数不合格返回 0）。
// Fill：按 32 位字把 WidthPixels × Height 填成 Color，回填过的字节数（DstPitchBytes < WidthPixels*4 时一个像素都不写）。
// RangeInBlock：走表得到的一段物理地址是否完全落在可扫描块内（执行时决定用块内映射还是 MDL 映射）。
// 两个矩形先各自与表面求交，再核对：两矩形都非空、求交后与原矩形完全相同（没有像素落在表面外）、尺寸相同。
// 只要发生裁剪就返回 0，调用者按 INVALID_PARAMETER 拒绝——不对 GDI 的整屏呈现静默丢边。
uint32_t
RkgDispCalcBltRect (const RKG_DISP_BLT_RECT *Src, const RKG_DISP_BLT_RECT *Dst, uint32_t SrcWidth,
                    uint32_t SrcHeight, uint32_t DstWidth, uint32_t DstHeight, RKG_DISP_BLT_RECT *Clip)
{
  int64_t Sl, St, Sr, Sb;
  int64_t Dl, Dt, Dr, Db;
  int64_t Cl, Ct, Cr, Cb;

  if (Clip != NULL) {
    Clip->left = 0;
    Clip->top = 0;
    Clip->right = 0;
    Clip->bottom = 0;
  }
  if (Src == NULL || Dst == NULL || SrcWidth == 0 || SrcHeight == 0 || DstWidth == 0 || DstHeight == 0) {
    return 0;
  }

  Sl = Src->left;
  St = Src->top;
  Sr = Src->right;
  Sb = Src->bottom;
  Dl = Dst->left;
  Dt = Dst->top;
  Dr = Dst->right;
  Db = Dst->bottom;

  // 源矩形与源表面求交
  Cl = (Sl < 0) ? 0 : Sl;
  Ct = (St < 0) ? 0 : St;
  Cr = (Sr > (int64_t)SrcWidth) ? (int64_t)SrcWidth : Sr;
  Cb = (Sb > (int64_t)SrcHeight) ? (int64_t)SrcHeight : Sb;
  if (Cl >= Cr || Ct >= Cb || Cl != Sl || Ct != St || Cr != Sr || Cb != Sb) {
    return 0;
  }

  // 目的矩形与目的表面求交
  Cl = (Dl < 0) ? 0 : Dl;
  Ct = (Dt < 0) ? 0 : Dt;
  Cr = (Dr > (int64_t)DstWidth) ? (int64_t)DstWidth : Dr;
  Cb = (Db > (int64_t)DstHeight) ? (int64_t)DstHeight : Db;
  if (Cl >= Cr || Ct >= Cb || Cl != Dl || Ct != Dt || Cr != Dr || Cb != Db) {
    return 0;
  }

  // 两个矩形必须等宽等高（不做拉伸）
  if (Sr - Sl != Dr - Dl || Sb - St != Db - Dt) {
    return 0;
  }
  if (Clip != NULL) {
    Clip->left = (int32_t)Sl;
    Clip->top = (int32_t)St;
    Clip->right = (int32_t)Sr;
    Clip->bottom = (int32_t)Sb;
  }
  return 1;
}

// 按 32 位字拷一行（WC 目的也安全）；返回拷贝的像素数。空指针或 0 宽不写内存。
uint32_t
RkgDispCalcBltRow (uint32_t *Dst, const uint32_t *Src, uint32_t WidthPixels)
{
  uint32_t          i;
  volatile uint32_t *D;

  if (Dst == NULL || Src == NULL || WidthPixels == 0) {
    return 0;
  }
  D = Dst;
  for (i = 0; i < WidthPixels; i++) {
    D[i] = Src[i];
  }
  return WidthPixels;
}

// 按 32 位字填 WidthPixels × Height；返回填过的字节数。行距装不下一行时一个像素都不写。
uint64_t
RkgDispCalcFillRect (uint32_t *Dst, uint32_t DstPitchBytes, uint32_t WidthPixels, uint32_t Height, uint32_t Color)
{
  uint32_t          x;
  uint32_t          y;
  volatile uint32_t *Row;
  unsigned char     *Base;

  if (Dst == NULL || WidthPixels == 0 || Height == 0 ||
      (uint64_t)DstPitchBytes < (uint64_t)WidthPixels * 4u) {
    return 0;
  }
  Base = (unsigned char *)Dst;
  for (y = 0; y < Height; y++) {
    Row = (volatile uint32_t *)(Base + (uint64_t)y * DstPitchBytes);
    for (x = 0; x < WidthPixels; x++) {
      Row[x] = Color;
    }
  }
  return (uint64_t)WidthPixels * 4u * Height;
}

// ItemsOf：按标志定读 pAllocationInfo 的哪几项（RKG_DISP_BLT_ITEMS_*）。项数 NumSrcAllocations/NumDstAllocations
// 是上下文分配（context allocations）的个数，系统对应用的位块呈现填 0，不说明源与目的表面是否存在，不据此拒绝
// （依据见 docs/display/present/blt-present/reference.md 的"项数与布局的查证"一节）。目的一项必读；源只有 Blt 读，
// ColorFill 没有源，不读源那一项；其余标志组合按只有目的读。返回 RKG_DISP_BLT_ITEMS_*（位图）。
uint32_t
RkgDispCalcBltItems (uint32_t Blt, uint32_t NumSrc, uint32_t NumDst)
{
  (void)NumSrc;   // 项数不再参与判定：它是上下文分配的个数，系统对应用的位块呈现填 0（见节首注释）
  (void)NumDst;
  if (Blt != 0u) {
    return RKG_DISP_BLT_ITEMS_DST | RKG_DISP_BLT_ITEMS_SRC;
  }
  return RKG_DISP_BLT_ITEMS_DST;
}

// ---- 系统内存一侧的逐页判据 ------------------------------------------------------------------------------------------
// RkgDispBltMapSys（dispout_blt.c）按 GPU VA 走分页进程页表得到物理地址，逐页填进一个手工 MDL。这一支的残留风险写在
// 那里与 docs/display/present/blt-present/design.md：页属于 VidMm、不是本驱动锁住的。这里只抽出两件与本单改动有关的判定，
// 让主机单测覆盖边界值（驱动里不再直接写这些比较）：
//   * SysMapPage：这一页能不能填。次序是页首对齐 → GPU 可寻址上限 → 在 Windows 管理的物理内存里。第三步由调用方查
//     MmGetPhysicalMemoryRanges 的表（RkgDispBltPaIsRam），因为纯函数不碰那张表；InRam 是它的结论；
//   * SysMapPageMoved：映射建好之后复核一页 —— 走表重得的物理地址与填进 MDL 的那一份落在同一页时回 1（没换走）。
//     换走了说明 VidMm 在核对与映射之间回收了这一页，映射指向的已经不是这次呈现的页。

uint32_t
RkgDispCalcBltSysMapPage (uint64_t Pa, uint64_t PageSize, uint64_t OaLimit, uint32_t InRam)
{
  if (PageSize == 0u || (Pa & (PageSize - 1u)) != 0u) {
    return RKG_DISP_BLT_SYSMAP_UNALIGNED;
  }
  if (Pa >= OaLimit) {
    return RKG_DISP_BLT_SYSMAP_ABOVE_OA;
  }
  if (InRam == 0u) {
    return RKG_DISP_BLT_SYSMAP_NOT_RAM;
  }
  return RKG_DISP_BLT_SYSMAP_OK;
}

uint32_t
RkgDispCalcBltSysMapPageMoved (uint64_t Walked, uint64_t Now, uint64_t PageSize)
{
  if (PageSize == 0u) {
    return 0u;
  }
  return ((Walked & ~(PageSize - 1u)) == (Now & ~(PageSize - 1u))) ? 1u : 0u;
}

// LayoutOk：两条 Blt 路线只按线性布局写像素。AFBC 的行距是超块行距（宽按 16 像素取整后乘 64 字节），按线性写
// 会把像素写到错误的位置；认不出的布局也不能当线性写，所以只放行 RKG_DISP_LAYOUT_LINEAR，其余（含用户态送的
// "未定"值）都返回 RKG_DISP_PBLT_E_TILED。放在几何、行距与格式之前判：AFBC 表面的 Pitch 不是线性行距，先核几何会
// 把它误报成参数不合格。
uint32_t
RkgDispCalcBltLayoutOk (uint32_t Layout)
{
  if (Layout == RKG_DISP_LAYOUT_LINEAR) {
    return RKG_DISP_PBLT_OK;
  }
  return RKG_DISP_PBLT_E_TILED;
}

// ---- 蓝屏画面的裁剪 ---------------------------------------------------------------------------------------
// 蓝屏 DDI 在任意 IRQL 运行，不能分配、不能拿锁、不能查寄存器。BsClip 把蓝屏源图矩形裁到备好的蓝屏缓冲之内，
// 给出目的起点与拷贝尺寸。纯函数不访问内存，可在 DIRQL 调。

// 把蓝屏源图矩形裁到目的缓冲（宽 DstWidth、高 DstHeight）之内，给出实际的目的起点与拷贝尺寸。
// 源图格式恒为 32 位（X8R8G8B8 或 A8R8G8B8），按 4 字节/像素换算；行距装不下一行时一个像素都不拷。
// PositionX/PositionY 是无符号坐标，只会在右、下两边越界；整体在缓冲外时返回 0。出参可为 NULL。
uint32_t
RkgDispCalcBsClip (uint32_t SrcWidth, uint32_t SrcHeight, uint32_t SrcStride, uint32_t PosX, uint32_t PosY,
                   uint32_t DstWidth, uint32_t DstHeight, uint32_t DstPitch, uint32_t *CopyX, uint32_t *CopyY,
                   uint32_t *CopyW, uint32_t *CopyH)
{
  uint64_t X;
  uint64_t Y;
  uint64_t W;
  uint64_t H;

  if (CopyX != NULL) {
    *CopyX = 0;
  }
  if (CopyY != NULL) {
    *CopyY = 0;
  }
  if (CopyW != NULL) {
    *CopyW = 0;
  }
  if (CopyH != NULL) {
    *CopyH = 0;
  }
  if (SrcWidth == 0 || SrcHeight == 0 || DstWidth == 0 || DstHeight == 0) {
    return 0;
  }
  // 源、目的行距都要装得下一整行；否则行首地址算得出来，行内却会写进下一行。
  if ((uint64_t)SrcStride < (uint64_t)SrcWidth * 4u || (uint64_t)DstPitch < (uint64_t)DstWidth * 4u) {
    return 0;
  }
  X = PosX;
  Y = PosY;
  if (X >= DstWidth || Y >= DstHeight) {
    return 0;                                  // 整块在缓冲外（含起点正好在右边界、下边界）
  }
  W = SrcWidth;
  if (W > (uint64_t)DstWidth - X) {
    W = (uint64_t)DstWidth - X;                // 右边界裁剪
  }
  H = SrcHeight;
  if (H > (uint64_t)DstHeight - Y) {
    H = (uint64_t)DstHeight - Y;               // 下边界裁剪
  }
  if (CopyX != NULL) {
    *CopyX = (uint32_t)X;
  }
  if (CopyY != NULL) {
    *CopyY = (uint32_t)Y;
  }
  if (CopyW != NULL) {
    *CopyW = (uint32_t)W;
  }
  if (CopyH != NULL) {
    *CopyH = (uint32_t)H;
  }
  return 1;
}

// 蓝屏锁存的目的地清单：主目的地加上其余仍在出画面的目标。Windows 一次只对一个 target 调 SystemDisplayEnable
// [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_system_display_enable]，
// 所以其余目标各锁存一份，Write 时同一份源图按各自几何各写一遍：验收时 Linkr 接在第一个口，系统选中别的目标也要看到
// 停机画面。三个目标全亮时是主目的地加两路。
// 入参是每个目标此刻的状态：Main = 系统指定的那个目标能不能交给它（目标 0 恒为 1，目标 1 要报进拓扑并接上，目标 2
// 要已点亮），Other = 它可以当其余的一路（目标 1 还要求已点亮，目标 2 要已点亮，目标 0 恒为 1），Src = 为它提供画面的源号
// （RKG_DISP_FEED_NONE = 没有路径）。主目的地在没有路径记录时退回同号源；"其余各路"要求有路径，没有路径的目标不写
// （与改动前只写有路径的另一路同一口径）。
// 返回 1 = 目标可以接受，Out 填好；0 = 不接受（目标号越界或该目标不能当主目的地）。纯函数，任意 IRQL，不访问内存、不拿锁。
uint32_t
RkgDispCalcBsPick (uint32_t Target, const RKG_DISP_BS_TGT *Tgt, RKG_DISP_BS_PICK *Out)
{
  uint32_t T;
  uint32_t I;
  uint32_t Count;

  if (Out == NULL) {
    return 0;
  }
  memset(Out, 0, sizeof(*Out));
  if (Tgt == NULL) {
    return 0;
  }
  T = (Target == RKG_DISP_POST_ID_UNINITIALIZED) ? 0u : Target;
  if (T >= RKG_DISP_TGT_COUNT) {
    return 0;
  }
  if (Tgt[T].Main == 0u) {
    return 0;
  }
  Out->Tgt[0] = T;
  Out->Src[0] = (Tgt[T].Src < RKG_DISP_SRC_COUNT) ? Tgt[T].Src : T;
  Count = 1u;
  for (I = 0u; I < RKG_DISP_TGT_COUNT; I++) {
    if (I == T || Tgt[I].Other == 0u || Tgt[I].Src >= RKG_DISP_SRC_COUNT) {
      continue;
    }
    Out->Tgt[Count] = I;
    Out->Src[Count] = Tgt[I].Src;
    Count++;
  }
  Out->Count = Count;
  return 1;
}

// 蓝屏缓冲的大小：所有口扫同一块事先映射的缓冲，按各目标模式的 宽 × 4 × 高 取最大，
// 按 4 KiB 页向上取整。宽高为 0 的项跳过。*Bytes 与 *Pages 回长度与页数；拒绝时 *Bytes 写出需要的长度（截到 32 位，
// 排障用）、*Pages 为 0。返回 1 = 算出一个可用长度；0 = 一个可用的模式也没有，或需要的长度超过自管区的蓝屏区间
// （48 MiB，vopmmu.h 的 RKG_VOPMMU_BS_MAX），装不下。
uint32_t
RkgDispCalcBsBufSize (const RKG_DISP_BS_MODE *Modes, uint32_t Count, uint32_t *Bytes, uint32_t *Pages)
{
  uint64_t Span;
  uint64_t Max = 0;
  uint32_t I;

  if (Bytes != NULL) {
    *Bytes = 0u;
  }
  if (Pages != NULL) {
    *Pages = 0u;
  }
  if (Modes == NULL || Count == 0u) {
    return 0u;
  }
  for (I = 0u; I < Count; I++) {
    if (Modes[I].Width == 0u || Modes[I].Height == 0u) {
      continue;
    }
    Span = (uint64_t)Modes[I].Width * 4u * (uint64_t)Modes[I].Height;
    if (Span > Max) {
      Max = Span;
    }
  }
  if (Max == 0u) {
    return 0u;
  }
  if (Max > (uint64_t)RKG_VOPMMU_BS_MAX) {
    if (Bytes != NULL) {
      *Bytes = (Max > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Max;
    }
    return 0u;                                   // 超过蓝屏区间：装不下
  }
  Span = (Max + RKG_VOPMMU_PAGE_SIZE - 1u) & ~(uint64_t)(RKG_VOPMMU_PAGE_SIZE - 1u);
  if (Bytes != NULL) {
    *Bytes = (uint32_t)Span;                     // 48 MiB 以内，不会截断
  }
  if (Pages != NULL) {
    *Pages = (uint32_t)(Span / RKG_VOPMMU_PAGE_SIZE);
  }
  return 1u;
}

// 每口的蓝屏写表：就绪后所有口扫同一块事先映射的缓冲，Enable 只把窗口指过去。
// 窗口宽高取该口模式与锁存值的较小者（该口比锁存值小时只画左上角一块），行距是锁存宽 × 4 字节，MST 是缓冲的 IOVA
// 0x01000000，格式恒为 A8R8G8B8（Write 按 32 位像素逐行复制）。锁存宽高或该口宽高为 0、锁存宽使行距越过 32 位
// （宽 > 0x3FFFFFFF）时返回 0，Out 的字段留在 0。纯函数，任意 IRQL，不访问内存、不拿锁。
uint32_t
RkgDispCalcBsPlan (uint32_t LatchWidth, uint32_t LatchHeight, uint32_t PortWidth, uint32_t PortHeight,
                   RKG_DISP_BS_PLAN *Out)
{
  uint32_t W;
  uint32_t H;

  if (Out == NULL) {
    return 0u;
  }
  Out->Width = 0u;
  Out->Height = 0u;
  Out->Pitch = 0u;
  Out->Format = 0u;
  Out->Mst = 0u;
  if (LatchWidth == 0u || LatchHeight == 0u || PortWidth == 0u || PortHeight == 0u) {
    return 0u;
  }
  if (LatchWidth > 0x3FFFFFFFu) {
    return 0u;                                   // 行距 宽 × 4 会越过 32 位
  }
  W = (PortWidth < LatchWidth) ? PortWidth : LatchWidth;
  H = (PortHeight < LatchHeight) ? PortHeight : LatchHeight;
  Out->Width = W;
  Out->Height = H;
  Out->Pitch = LatchWidth * 4u;
  Out->Format = RKG_DISP_FMT_A8R8G8B8;
  Out->Mst = (uint64_t)RKG_VOPMMU_BS_BASE;
  return 1u;
}

// ---- 视频端口时序 ---------------------------------------------------------------------------------------------------
// 时序值改由模式算：点亮与换模式都从这里取值，不再写死 1080p60 的四组常量。
// 输入是 EDID 解析出的 DRM 六元组（RKG_DISP_EDID_MODE，字段名同 drm_display_mode）。

// 四个时序寄存器与 PRE_SCAN_HTIMING 在 VP 块内的偏移只在 dispout_regs.h 一处定义，本文件直接借它的宏
// （该头不含 ntddk.h/rk3588gpu.h，纯函数能包含）。出处 archive/display/vop2.c:392、:397-400。
//   RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING  +0x30
//   RKG_DISP_VOP2_VP_HTOTAL_HS_END     +0x48
//   RKG_DISP_VOP2_VP_HACT_ST_END       +0x4C
//   RKG_DISP_VOP2_VP_VTOTAL_VS_END     +0x50
//   RKG_DISP_VOP2_VP_VACT_ST_END       +0x54
// 此前这里与 dispout_vop2.c 各有一份，同一组偏移三个名字；两份副本已删，改偏移只改 dispout_regs.h。

// 逐行一次算出的笔数：四个时序寄存器 + PRE_SCAN_HTIMING；隔行再加 DSP_VS_ST_END_F1 与 DSP_VACT_ST_END_F1 两笔。
// 笔数常量 RKG_DISP_VP_WRITE_COUNT 与 RKG_DISP_VP_WRITE_MAX 在 dispout_calc.h（调用方与单测按它们判返回值）。
// BG_MIX_CTRL 是读改写（只动 [31:24] 的 bg_dly），不放进这张表；调用方按 *BgDly 自己读改写。
RKGPU_W_STATIC_ASSERT(RKG_DISP_VP_WRITE_COUNT == 5u && RKG_DISP_VP_WRITE_MAX == 7u &&
                          RKG_DISP_VP_TIMING_WRITES == RKG_DISP_VP_WRITE_MAX,
                      "vp timing writes: 5 progressive, 7 interlaced, the buffer holds the maximum");

// 同步极性在 VO1_CON0：第一个口 [6:5]、第二个口 [8:7]，字段内低位是行同步、高位是场同步，负极性时置位
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1678-1686 的 rk3588_get_hdmi_pol 与 1716-1732]。
// 1080p60 是 +/+，写 0。字段内的值先按这两位算，再按端口移位（RkgDispCalcVpPortParam 的 PolShift）。
#define RKG_DISP_VP_POL_HSYNC_NEG  0x1u
#define RKG_DISP_VP_POL_VSYNC_NEG  0x2u

// 按端口填 Out；端口越界或 Out 为空返回 0。纯函数，任意 IRQL。
// 视频端口一层按端口取的常量（见 dispout_regs.h 的 RKG_DISP_VP_PORT_PARAM）。两个口的接口位与 CRU 一步都按开发板
// 与参考核对过 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1700-1732]：第二个口把 dclk_vop1 切到 PHY1 的
// 像素时钟，第一个口把 dclk_vop2 切到 PHY0 的像素时钟（`CLKSEL_CON112` 的 `[12:11]` = 1）。点亮与撤回的结构一样，
// 已经是目标值时一笔不写，平常情形（固件已选 PHY0）不写这一笔。Linux 在 4K60 以内同样把接 HDMI0 的 VP 的 dclk
// 切到 pll_hdmiphy0 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1897-1935]。
uint32_t
RkgDispCalcVpPortParam (uint32_t Port, RKG_DISP_VP_PORT_PARAM *Out)
{
  if (Out == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return 0u;
  }
  memset(Out, 0, sizeof(*Out));
  if (Port == RKG_DISP_PORT0) {
    Out->PreScanMaxDly = RKG_DISP_VP2_PRE_SCAN_MAX_DLY;
    Out->PolMask = RKG_DISP_VO_GRF_CON0_POL0_MASK;
    Out->PolShift = RKG_DISP_VO_GRF_CON0_POL0_SHIFT;
    Out->VopCon2En = RKG_DISP_VOP_GRF_HDMITX0_EN;
    Out->IfEnMask = RKG_DISP_VOP2_DSP_IF_EN0_MASK;
    Out->IfEnVal = RKG_DISP_VOP2_DSP_IF_EN0_VAL;
    Out->IfCtrlMask = RKG_DISP_VOP2_DSP_IF_CTRL0_MASK;
    Out->IfCtrlVal = RKG_DISP_VOP2_DSP_IF_CTRL0_VAL;
    Out->CruOff = RKG_DISP_CRU_CLKSEL112_OFF;
    Out->CruMask = RKG_DISP_CRU_CLKSEL112_MUX2_MASK;
    Out->CruShift = RKG_DISP_CRU_CLKSEL112_MUX2_SHIFT;
    Out->CruVal = RKG_DISP_CRU_CLKSEL112_MUX2_PHY0;
    return 1u;
  }
  Out->PreScanMaxDly = RKG_DISP_VP1_PRE_SCAN_MAX_DLY;
  Out->PolMask = RKG_DISP_VO_GRF_CON0_POL1_MASK;
  Out->PolShift = RKG_DISP_VO_GRF_CON0_POL1_SHIFT;
  Out->VopCon2En = RKG_DISP_VOP_GRF_HDMITX1_EN;
  Out->IfEnMask = RKG_DISP_VOP2_DSP_IF_EN_MASK;
  Out->IfEnVal = RKG_DISP_VOP2_DSP_IF_EN_VAL;
  Out->IfCtrlMask = RKG_DISP_VOP2_DSP_IF_CTRL_MASK;
  Out->IfCtrlVal = RKG_DISP_VOP2_DSP_IF_CTRL_VAL;
  Out->CruOff = RKG_DISP_CRU_CLKSEL112_OFF;
  Out->CruMask = RKG_DISP_CRU_CLKSEL112_MUX_MASK;
  Out->CruShift = RKG_DISP_CRU_CLKSEL112_MUX_SHIFT;
  Out->CruVal = RKG_DISP_CRU_CLKSEL112_MUX_PHY1;
  return 1u;
}

// 本口的 pre_scan_max_dly；端口越界返回 0（背景延迟按 0 算，调用方另有端口核对）。
static uint32_t
RkgDispCalcVpPreScanMax (uint32_t Port)
{
  RKG_DISP_VP_PORT_PARAM Prm;

  return (RkgDispCalcVpPortParam(Port, &Prm) != 0u) ? Prm.PreScanMaxDly : 0u;
}

// 背景延迟与 pre-scan 行时序，按厂商 vop2_setup_dly_for_vp（非拼接模式）
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:14638-14695]：
//   bg_ovl_dly = (混合槽总数 − 本 VP 的 port mux) << 1
//   bg_dly     = pre_scan_max_dly − bg_ovl_dly（pre_scan_max_dly 按端口取，见 RkgDispCalcVpPortParam）
//   pre_scan_htiming = ((bg_dly + roundup(hdisplay, 2)/2 − 1) << 16) | hsync_len，RK3588 上 hsync_len 小于 8 时按 8
// port mux 越界（本 VP 没有混合槽）时 Linux 会下溢，这里按 0：不给负值。

// 视频端口时序。VpTiming 按 EDID 的模式算一张"偏移 + 整字"的写表（四个时序寄存器与 PRE_SCAN_HTIMING），回笔数并
// 另回 bg_dly 与同步极性（已按端口移到 VO1_GRF CON0 里本口的字段）；pre_scan_max_dly 按端口取。模式不可用、端口越界
// 或缓冲不够时返回 0、一个字都不写。BgOvlDly / BgDly / PreScanHtiming 是厂商 vop2_setup_dly_for_vp 的三个算式；
// port mux 由点亮序列现读后传入。
uint32_t
RkgDispCalcBgOvlDly (uint32_t PortMux, uint32_t NrMixers)
{
  return (PortMux < NrMixers) ? ((NrMixers - PortMux) << 1) : 0u;
}

uint32_t
RkgDispCalcBgDly (uint32_t PreScanMaxDly, uint32_t BgOvlDly)
{
  return (BgOvlDly < PreScanMaxDly) ? (PreScanMaxDly - BgOvlDly) : 0u;
}

uint32_t
RkgDispCalcPreScanHtiming (uint32_t BgDly, uint32_t HDisplay, uint32_t HSyncLen)
{
  uint32_t Dly = BgDly + ((HDisplay + 1u) >> 1);

  if (Dly != 0u) {
    Dly--;                                      // bg_dly + roundup(hdisplay, 2)/2 - 1
  }
  if (HSyncLen < 8u) {
    HSyncLen = 8u;                              // RK3588：行同步短于 8 时按 8
  }
  return ((Dly & 0xFFFFu) << 16) | (HSyncLen & 0xFFFFu);
}

// 后处理区、LINE_FLAG 与隔行第二场按模式算。PostRegion 给后处理 1:1 的整字（POST_DSP_HACT_INFO、
// POST_DSP_VACT_INFO（第一场）与 POST_DSP_VACT_INFO_F1（隔行第二场，逐行时清 0），与时序寄存器的 HACT_ST_END /
// VACT_ST_END 同值，1 = 成功；模式不可用时返回 0、出参清零。LineFlag 给 LINE_FLAG 的 NUM0（隔行取第二场的有效
// 结束行，逐行取第一场的，掩码 0x1FFF）。两者都是纯算术，任意 IRQL。
// 后处理区：后处理按 1:1，行/场有效区与时序寄存器同值——POST_DSP_HACT_INFO 取 HACT_ST_END 整字，
// POST_DSP_VACT_INFO 取 VACT_ST_END 整字（1080p60 是 0x00C00840 / 0x00290461，与旧实现的常量相同）。
// 点亮与换模式都用这里的值写后处理寄存器；RkgDispCalcVpTiming 也用它填那两个时序字，两处永远同源。
// 隔行的纵向四值先按半场取（Linux drm_mode_set_crtcinfo 的 CRTC_INTERLACE_HALVE_V：vdisplay、vsync_start、
// vsync_end 与 vtotal 各除以 2），再按 Linux 写两场：第一场 vact_st = vtotal - vsync_start，第二场的第一行是
// vtotal + vact_st + 1 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1533-1540、1700-1745、1759-1890]。
// 判据与时序写表相同：几何为 0、同步边界矛盾、前肩为 0 时返回 0，出参清零。
uint32_t
RkgDispCalcPostRegion (const RKG_DISP_EDID_MODE *Mode, uint32_t *PostHact, uint32_t *PostVact, uint32_t *PostVactF1)
{
  uint32_t HactSt;
  uint32_t Vd;
  uint32_t Vss;
  uint32_t Vt;
  uint32_t VactSt;

  if (PostHact != NULL) {
    *PostHact = 0;
  }
  if (PostVact != NULL) {
    *PostVact = 0;
  }
  if (PostVactF1 != NULL) {
    *PostVactF1 = 0;
  }
  if (Mode == NULL) {
    return 0;
  }
  if (Mode->HDisplay == 0u || Mode->VDisplay == 0u ||
      Mode->HSyncEnd <= Mode->HSyncStart || Mode->VSyncEnd <= Mode->VSyncStart ||
      Mode->HSyncStart <= Mode->HDisplay || Mode->VSyncStart <= Mode->VDisplay ||
      Mode->HTotal <= Mode->HSyncStart || Mode->VTotal <= Mode->VSyncStart) {
    return 0;
  }
  HactSt = (uint32_t)Mode->HTotal - (uint32_t)Mode->HSyncStart;
  if (Mode->Interlaced != 0u) {
    Vd = (uint32_t)Mode->VDisplay / 2u;
    Vss = (uint32_t)Mode->VSyncStart / 2u;
    Vt = (uint32_t)Mode->VTotal / 2u;
  } else {
    Vd = (uint32_t)Mode->VDisplay;
    Vss = (uint32_t)Mode->VSyncStart;
    Vt = (uint32_t)Mode->VTotal;
  }
  VactSt = Vt - Vss;
  if (PostHact != NULL) {
    *PostHact = (HactSt << 16) | (HactSt + (uint32_t)Mode->HDisplay);
  }
  if (PostVact != NULL) {
    *PostVact = (VactSt << 16) | (VactSt + Vd);
  }
  if (Mode->Interlaced != 0u && PostVactF1 != NULL) {
    uint32_t F1St = Vt + VactSt + 1u;

    *PostVactF1 = (F1St << 16) | (F1St + Vd);
  }
  return 1;
}

// LINE_FLAG 的 NUM0 = 场有效结束行。逐行取第一场的 VACT_ST_END 低 16 位（1080p60 是 1121 = 0x461，与旧实现的
// 常量相同）；隔行取第二场的有效结束行（PostVactF1 的低 16 位，1080i60 是 1123）。PostVactF1 为 0 时按第一场。
// 高位（下一场的比较值）保留原值。
uint32_t
RkgDispCalcLineFlag (uint32_t PostVact, uint32_t PostVactF1)
{
  return ((PostVactF1 != 0u) ? PostVactF1 : PostVact) & RKG_DISP_VOP2_VP_LINE_FLAG_NUM0;
}

// 按模式算一个视频端口的时序。VOP2 四个时序寄存器的布局是高 16 位总数、低 16 位同步结束
// （archive/display/vop2.c:397-400）。VOP2 一行/一场的顺序是"同步脉冲 → 后肩 → 有效区 → 前肩"，与 DRM 的
// hsync_start/hsync_end 口径不同，换算（1080p60 核对：2008/2052/2200、有效 1920）：
//   行同步结束（寄存器里） = HSyncEnd − HSyncStart = 44
//   行有效起点 = HTotal − HSyncStart = 192（= 同步宽度 + 后肩）；行有效结束 = 起点 + HDisplay = 2112
//   场同理：5 与 41、1121。这四个值与第一个口固件设的时序逐字相同
//   主机单测按这条核对。
// 五笔都是影子寄存器，由一笔 CFG_DONE 一起提交，表里的顺序不影响结果：四个时序寄存器按偏移升序，
// PRE_SCAN_HTIMING 放最后（它与前四个不属于同一组画面参数）。
// 模式不合格（几何为 0、同步边界矛盾、前肩为 0）或缓冲不够时返回 0，Out 一个字都不写。

// 时序表的公共部分：Vp 与 pre_scan_max_dly 由调用方给（VP0 的 DP 与按端口的两个 HDMI 口共用同一组寄存器与算式）。
// 回笔数（逐行 5、隔行 7；0 = 模式不可用或缓冲不够，Out 一个字都不写）；*BgDly 给背景延迟。
// 隔行时先把纵向四值按半场取（Linux drm_mode_set_crtcinfo 的 CRTC_INTERLACE_HALVE_V），再按 Linux
// vop2_crtc_atomic_enable 写两场：VS_ST_END_F1 = vtotal << 16 | (vtotal + vsync_len)，
// VACT_ST_END_F1 取第二场的第一行 vtotal + vact_st + 1 到该场有效区末尾；VTOTAL_VS_END 的总行数写 vtotal + vtotal + 1
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1533-1540、1759-1890]。
// 逐行模式的五笔与隔行模式的前四笔都不变，两笔 F1 寄存器排在四个时序寄存器之后、PRE_SCAN_HTIMING 之前。
static uint32_t
RkgDispCalcVpTimingWords (uint32_t Vp, uint32_t PreScanMaxDly, const RKG_DISP_EDID_MODE *Mode, uint32_t BgOvlDly,
                          RKG_DISP_BASE_WRITE *Out, uint32_t Max, uint32_t *BgDly)
{
  uint32_t HsyncW;
  uint32_t VsyncW;
  uint32_t HactWord;
  uint32_t VactWord;
  uint32_t VactWordF1;
  uint32_t Vt;
  uint32_t VtotalWord;
  uint32_t Count;
  uint32_t Bg;
  uint32_t Il;

  if (BgDly != NULL) {
    *BgDly = 0;
  }
  if (Mode == NULL) {
    return 0;
  }
  Il = ((Mode->Interlaced != 0u) ? 1u : 0u);
  Count = (Il != 0u) ? RKG_DISP_VP_WRITE_MAX : RKG_DISP_VP_WRITE_COUNT;
  if (Out != NULL && Max < Count) {
    return 0;                                  // 缓冲装不下整组：半组时序比不写更糟
  }
  // 边界矛盾：几何为 0、同步脉冲不在消隐区里、前肩为 0。前肩为 0 时有效区一直顶到总数，VOP2 这一组
  // 寄存器没有对应写法；宁可返回 0 让调用方回落，也不写一组自己都说不清的时序。
  // 判据与后处理区同源：RkgDispCalcPostRegion 返回 0 时一笔都不写，时序字也由它给出。
  if (RkgDispCalcPostRegion(Mode, &HactWord, &VactWord, &VactWordF1) == 0u) {
    return 0;
  }
  HsyncW = (uint32_t)Mode->HSyncEnd - (uint32_t)Mode->HSyncStart;
  if (Il != 0u) {
    Vt = (uint32_t)Mode->VTotal / 2u;
    VsyncW = ((uint32_t)Mode->VSyncEnd / 2u) - ((uint32_t)Mode->VSyncStart / 2u);
    VtotalWord = Vt + Vt + 1u;
  } else {
    Vt = (uint32_t)Mode->VTotal;
    VsyncW = (uint32_t)Mode->VSyncEnd - (uint32_t)Mode->VSyncStart;
    VtotalWord = Vt;
  }

  Bg = RkgDispCalcBgDly(PreScanMaxDly, BgOvlDly);
  if (Out != NULL) {
    Out[0].Off = RKG_DISP_VOP2_VP_HTOTAL_HS_END(Vp);
    Out[0].Val = (((uint32_t)Mode->HTotal) << 16) | HsyncW;
    Out[1].Off = RKG_DISP_VOP2_VP_HACT_ST_END(Vp);
    Out[1].Val = HactWord;
    Out[2].Off = RKG_DISP_VOP2_VP_VTOTAL_VS_END(Vp);
    Out[2].Val = (VtotalWord << 16) | VsyncW;
    Out[3].Off = RKG_DISP_VOP2_VP_VACT_ST_END(Vp);
    Out[3].Val = VactWord;
    if (Il != 0u) {
      Out[4].Off = RKG_DISP_VOP2_VP_VS_ST_END_F1(Vp);
      Out[4].Val = (Vt << 16) | (Vt + VsyncW);
      Out[5].Off = RKG_DISP_VOP2_VP_VACT_ST_END_F1(Vp);
      Out[5].Val = VactWordF1;
      Out[6].Off = RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(Vp);
      Out[6].Val = RkgDispCalcPreScanHtiming(Bg, (uint32_t)Mode->HDisplay, HsyncW);
    } else {
      Out[4].Off = RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(Vp);
      Out[4].Val = RkgDispCalcPreScanHtiming(Bg, (uint32_t)Mode->HDisplay, HsyncW);
    }
  }
  if (BgDly != NULL) {
    *BgDly = Bg;
  }
  return Count;
}

uint32_t
RkgDispCalcVpTiming (uint32_t Port, const RKG_DISP_EDID_MODE *Mode, uint32_t BgOvlDly, RKG_DISP_BASE_WRITE *Out,
                     uint32_t Max, uint32_t *BgDly, uint32_t *Polarity)
{
  RKG_DISP_VP_PORT_PARAM Prm;
  uint32_t   Vp;
  uint32_t   Pol;
  uint32_t   Count;

  if (Polarity != NULL) {
    *Polarity = 0;
  }
  if (Mode == NULL || RkgDispCalcVpPortParam(Port, &Prm) == 0u) {
    if (BgDly != NULL) {
      *BgDly = 0;
    }
    return 0;
  }
  Vp = RkgDispPortHw[Port].Vp;
  Pol = (((Mode->HSyncPositive != 0u) ? 0u : RKG_DISP_VP_POL_HSYNC_NEG) |
         ((Mode->VSyncPositive != 0u) ? 0u : RKG_DISP_VP_POL_VSYNC_NEG)) << Prm.PolShift;
  Count = RkgDispCalcVpTimingWords(Vp, Prm.PreScanMaxDly, Mode, BgOvlDly, Out, Max, BgDly);
  if (Count == 0u) {
    return 0;
  }
  if (Polarity != NULL) {
    *Polarity = Pol;
  }
  return Count;
}

// 目标 2（DP）的时序：视频端口固定 VP0、pre_scan_max_dly 取 VP0 的 54；极性按 DSP_IF_POL 的 DP0 字段给"正"位
// （bit0 行同步、bit1 场同步），与 RkgDispCalcVpTiming 给 VO1_GRF 的"负"位不同。
// 隔行模式返回 0、一笔都不写：DP 控制器的隔行输出没有验证过，目标 2 的模式表已滤掉隔行（RkgDispDpModeTable）。
uint32_t
RkgDispCalcDpVpTiming (const RKG_DISP_EDID_MODE *Mode, uint32_t BgOvlDly, RKG_DISP_BASE_WRITE *Out, uint32_t Max,
                       uint32_t *BgDly, uint32_t *Polarity)
{
  uint32_t Pol;
  uint32_t Count;

  if (Polarity != NULL) {
    *Polarity = 0;
  }
  if (Mode == NULL || Mode->Interlaced != 0u) {
    if (BgDly != NULL) {
      *BgDly = 0;
    }
    return 0;
  }
  Count = RkgDispCalcVpTimingWords(RKG_DISP_VP0, RKG_DISP_VP0_PRE_SCAN_MAX_DLY, Mode, BgOvlDly, Out, Max, BgDly);
  if (Count != RKG_DISP_VP_WRITE_COUNT) {
    return 0;
  }
  Pol = ((Mode->HSyncPositive != 0u) ? RKG_DISP_VOP2_DSP_IF_POL_HSYNC_POS : 0u) |
        ((Mode->VSyncPositive != 0u) ? RKG_DISP_VOP2_DSP_IF_POL_VSYNC_POS : 0u);
  if (Polarity != NULL) {
    *Polarity = Pol;
  }
  return Count;
}

// DSP_IF_EN 里 DP0 的字段：On 非 0 时 bit0 = 1、bit13:12 = 0（VP0）；为 0 时只清 bit0，视频端口字段保持（关输出不改
// 固件选的那个端口，下一次点亮重新选 VP0），别的接口的字段一位不动。
uint32_t
RkgDispCalcDpIfEn (uint32_t IfEn, uint32_t On)
{
  if (On != 0u) {
    return (IfEn & ~RKG_DISP_VOP2_DSP_IF_EN_DP0_MASK) | RKG_DISP_VOP2_DSP_IF_EN_DP0_ON;
  }
  return IfEn & ~RKG_DISP_VOP2_DSP_IF_EN_DP0_EN;
}

// 建立显示上下文时清固件留在 DP0 上的接口位。固件把全部显示接口接在 VP2；它若点亮过 DP0，`DSP_IF_EN` 的 bit0 为 1、
// bit13:12 是选中的视频端口（2 = VP2），DP0 与第一个口扫同一画面，且 VP2 的换模式会改 DP0 的时序
// [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/Vop2Dxe/Vop2Dxe.c:1527-1552]。
// 因此清掉 bit0，并提交 bit13:12 指的那个视频端口：接口位随该口的 `CFG_DONE` 生效，那个口此刻在出帧（固件点着它），
// 提交位会被取走。DpPort 为 0 时同样清——DP0 不应复制第一个口。
// `CFG_DONE` 的取值与厂商内核一致，`BIT(15) | BIT(vp) | BIT(vp) << 16`：VP0 `0x00018001`、VP1 `0x00028002`、
// VP2 `0x00048004`、VP3 `0x00088008` [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c 的 vop2_cfg_done；
// 前三个值见 dispout_regs.h 的 RKG_DISP_CFG_DONE_VP0～VP2]。
// 返回 1 = bit0 为 1，需要清，*IfEn 是要写进 `DSP_IF_EN` 的整字、*CfgDone 是那个视频端口的提交值；返回 0 = bit0 已为 0
// （开发板实测 `0x00060028`），不改，*IfEn 原值、*CfgDone 为 0。出参都可为 NULL。
uint32_t
RkgDispCalcFwDpIfClear (uint32_t DspIfEn, uint32_t *IfEn, uint32_t *CfgDone)
{
  uint32_t Vp;

  if (IfEn != NULL) {
    *IfEn = DspIfEn;
  }
  if (CfgDone != NULL) {
    *CfgDone = 0u;
  }
  if ((DspIfEn & RKG_DISP_VOP2_DSP_IF_EN_DP0_EN) == 0u) {
    return 0u;
  }
  // bit13:12 选的视频端口号：0 VP0、1 VP1、2 VP2、3 VP3。dispout_regs.h 的 DP0 掩码把 bit0 与这两位合在一起，
  // 取端口号要单独取。
  Vp = (DspIfEn >> 12u) & 0x3u;
  if (IfEn != NULL) {
    *IfEn = RkgDispCalcDpIfEn(DspIfEn, 0u);
  }
  if (CfgDone != NULL) {
    *CfgDone = 0x00008000u | (1u << Vp) | ((1u << Vp) << 16);
  }
  return 1u;
}

// DSP_IF_POL 里 DP0 的极性字段：正极性置 1，其余位（含 bit28 CFG_DONE_IMD）不动。
uint32_t
RkgDispCalcDpIfPol (uint32_t IfPol, uint32_t HSyncPositive, uint32_t VSyncPositive)
{
  uint32_t Pol = ((HSyncPositive != 0u) ? RKG_DISP_VOP2_DSP_IF_POL_HSYNC_POS : 0u) |
                 ((VSyncPositive != 0u) ? RKG_DISP_VOP2_DSP_IF_POL_VSYNC_POS : 0u);

  return (IfPol & ~RKG_DISP_VOP2_DSP_IF_POL_DP0_MASK) |
         ((Pol << RKG_DISP_VOP2_DSP_IF_POL_DP0_SHIFT) & RKG_DISP_VOP2_DSP_IF_POL_DP0_MASK);
}

// 目标 2 的后处理五笔：POST_HACT/VACT 取 RkgDispCalcPostRegion 的两个整字，缩放因子固定 1:1（0x10001000）、
// 缩放控制写 0，BG_MIX_CTRL 只动 [31:24] 的 bg_dly。与第二个口的点亮序列同一条口径；固件把 VP2 的后处理设成
// 1:1，VP0 的同一组寄存器停在 0，后处理输出窗口为 0，所以目标 2 点亮必须补这五笔。
// 模式不可用、Out 为空或缓冲不足时返回 0、一笔不写。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDpPostWrites (const RKG_DISP_EDID_MODE *Mode, uint32_t BgDly, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  uint32_t PostHact;
  uint32_t PostVact;

  if (Out == NULL || Max < RKG_DISP_VP_POST_WRITES) {
    return 0;
  }
  if (RkgDispCalcPostRegion(Mode, &PostHact, &PostVact, NULL) == 0u) {
    return 0;
  }
  Out[0].Off = RKG_DISP_VOP2_VP_POST_HACT(RKG_DISP_VP0);
  Out[0].Mask = RKG_DISP_LAYER_ANY;
  Out[0].Val = PostHact;
  Out[1].Off = RKG_DISP_VOP2_VP_POST_VACT(RKG_DISP_VP0);
  Out[1].Mask = RKG_DISP_LAYER_ANY;
  Out[1].Val = PostVact;
  Out[2].Off = RKG_DISP_VOP2_VP_POST_SCL_FAC(RKG_DISP_VP0);
  Out[2].Mask = RKG_DISP_LAYER_ANY;
  Out[2].Val = RKG_DISP_VOP2_VP_POST_SCL_FAC_1TO1;
  Out[3].Off = RKG_DISP_VOP2_VP_POST_SCL_CTRL(RKG_DISP_VP0);
  Out[3].Mask = RKG_DISP_LAYER_ANY;
  Out[3].Val = 0u;
  Out[4].Off = RKG_DISP_VOP2_VP_BG_MIX(RKG_DISP_VP0);
  Out[4].Mask = RKG_DISP_VOP2_BG_MIX_DLY_MASK;
  Out[4].Val = (BgDly & 0xFFu) << RKG_DISP_VOP2_BG_MIX_DLY_SHIFT;
  return RKG_DISP_VP_POST_WRITES;
}

// 换模式失败时的收尾结论：连接态清 0。步号原样带回，由调用方写进失败行。
void
RkgDispCalcDpSetFailure (uint32_t Step, RKG_DISP_DPSET_FAIL *Out)
{
  if (Out == NULL) {
    return;
  }
  Out->Step = Step;
  Out->Connected = 0u;
}

// ---- 屏幕旋转 -------------------------------------------------------------------------------------------------
// 旋转由系统合成时完成：路径支持报 Identity 与 Rotate90/180/270，Offset0 = 1（这条路径不加旋转偏移，
// DWM 先把内容转成目标方向），扫描本身不旋转。本组函数做三件事：把路径的旋转值换成角度、按角度算桌面尺寸、
// 给出路径字段（旋转、缩放、Gamma、颜色基准）的接受口径。
// 纯函数不认识 d3dkmdt.h 的枚举：调用方把值原样传进来。旋转值与 D3DKMDT_VIDPN_PRESENT_PATH_ROTATION 相同
// [SDK: d3dkmdt.h D3DKMDT_VIDPN_PRESENT_PATH_ROTATION]：0 UNINITIALIZED、1 IDENTITY、2 ROTATE90、3 ROTATE180、4 ROTATE270、
// 5～16 偏移组合、254 UNPINNED、255 NOTSPECIFIED。缩放值与 D3DKMDT_VIDPN_PRESENT_PATH_SCALING 相同
// [SDK: d3dkmdt.h D3DKMDT_VIDPN_PRESENT_PATH_SCALING]：0 UNINITIALIZED、1 IDENTITY、2 CENTERED、3 STRETCHED、4 ASPECTRATIOCENTEREDMAX、
// 5 CUSTOM、254 UNPINNED、255 NOTSPECIFIED。
// 0、254、255 三个都表示"还没定"，仍然接受，由后面的 pin 决定；只有明确写了而驱动不支持的值
// （旋转的偏移组合 5～16、缩放的 Centered/Stretched 等）才拒。NOTSPECIFIED 是 255、
// UNPINNED 是 254，写错成别的值时系统在 pin 之前提出的每条路径都会被拒。
// 主表面（源模式的 PrimSurfSize）不随旋转对换。系统建的共享主表面用目标方向的宽高
// "The Microsoft DirectX graphics kernel subsystem uses non-rotated surface dimensions to create the shared
// primary surface" [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-rotation-in-a-display-miniport-driver]；
// 桌面（GDI 的 devmode）才是对换后的尺寸，由系统按路径的内容旋转算 [反汇编: VIDPN_MGR::PopulatePublicGdiDisplayModeInfo
// 在 90/270 时对换 w/h 再写 dmPelsWidth/dmPelsHeight]。源模式若也按角度对换，转 90/270
// 时系统在 VidPn 校验这一步就把路径摘掉。

// 屏幕旋转。PathRotation 把路径的 ContentTransformation.Rotation 值换成角度：未初始化、未指定、
// 没 pin（0/255/254）返回 0 度，Rotate90/180/270 回 90/180/270；8.1 Update 的偏移组合与不认识的值返回 0
// （= 不支持）。RotationPinned 判旋转是否已 pin 成四种角度之一（1 = 已 pin）。RotateSize 按角度算桌面的宽高
// （90/270 对换），不认识的角返回 0；主表面不用这份值（源模式恒等于目标有效区）。RotationCheck 把
// 源宽高与目标有效区核对（四种旋转都要求同尺寸），返回 RKG_DISP_ROT_*（0 = 合格；编码定义在 dispout_calc.c）。
// 四个都不访问状态，路径在 PASSIVE 调。
uint32_t
RkgDispCalcPathRotation (uint32_t Rotation, uint32_t *Degrees)
{
  uint32_t Deg;

  if (Degrees != NULL) {
    *Degrees = 0;
  }
  switch (Rotation) {
    case 0u:                                   // UNINITIALIZED
    case 1u:                                   // IDENTITY
    case 254u:                                 // UNPINNED：还没 pin 角度，按 0 度用
    case 255u:                                 // NOTSPECIFIED
      Deg = 0;
      break;
    case 2u:                                   // ROTATE90
      Deg = 90;
      break;
    case 3u:                                   // ROTATE180
      Deg = 180;
      break;
    case 4u:                                   // ROTATE270
      Deg = 270;
      break;
    default:                                   // 偏移组合、不认识的取值都不支持
      return 0;
  }
  if (Degrees != NULL) {
    *Degrees = Deg;
  }
  return 1;
}

// 旋转是否已 pin 成四种角度之一。0/254/255 都是"还没定"，Commit 的尺寸核对没有角度可依，不核。
uint32_t
RkgDispCalcRotationPinned (uint32_t Rotation)
{
  return (Rotation >= 1u && Rotation <= 4u) ? 1u : 0u;
}

// 复制的两条路径都已 pin 内容旋转时必须相同；返回 0 = 拒绝（角度不同）。
// 复制的两条路径的内容旋转。两个目标共用一块主表面，旋转由系统合成进主表面，
// 两条都已 pin（上面的 RkgDispCalcRotationPinned）时角度必须相同。返回 1 = 接受（任一条还没 pin，或两者
// 相等），0 = 拒绝（都已 pin 且角度不同）。取值是 ContentTransformation.Rotation 原值，0/254/255 都是"还没定"。
uint32_t
RkgDispCalcCloneRotCheck (uint32_t RotA, uint32_t RotB)
{
  if (RkgDispCalcRotationPinned(RotA) == 0u || RkgDispCalcRotationPinned(RotB) == 0u) {
    return 1u;
  }
  return (RotA == RotB) ? 1u : 0u;
}

// 复制的一条路径能报的内容旋转（位 0～3 = Identity、90、180、270）：另一条路径的内容旋转已 pin（1～4）时只报那一个，
// 否则四个都报。PartnerRot 是另一条路径 ContentTransformation.Rotation 的原值，0 表示没有另一条路径。
// 复制的一条路径能报的内容旋转（位 0～3 依次是 Identity、Rotate90、Rotate180、Rotate270，与
// D3DKMDT_VIDPN_PRESENT_PATH_ROTATION_SUPPORT 的前四位同序）。另一条路径的内容旋转已 pin（1～4）时只报同一个角度：
// 两条都 pin 住时 RkgDispCalcCloneRotCheck 要求相同，报别的角度系统 pin 上去之后会被 IsSupportedVidPn 拒绝，而系统
// 列模式时把"报了支持却 pin 不上"当作整个源的错误。另一条没 pin 或没有另一条（PartnerRot 为 0、254、255）时四个都报。
uint32_t
RkgDispCalcCloneRotSupport (uint32_t PartnerRot)
{
  if (RkgDispCalcRotationPinned(PartnerRot) == 0u) {
    return 0xFu;
  }
  return 1u << (PartnerRot - 1u);
}

// 桌面尺寸：按角度对换宽高。90/270 交换，0/180 不变，其它角度返回 0 且一个输出都不写。
// 这份值只描述桌面的宽高（GDI devmode），不用于主表面——主表面恒等于目标有效区。
uint32_t
RkgDispCalcRotateSize (uint32_t Width, uint32_t Height, uint32_t Degrees, uint32_t *OutWidth, uint32_t *OutHeight)
{
  uint32_t W = Width;
  uint32_t H = Height;

  if (Degrees == 90u || Degrees == 270u) {
    W = Height;
    H = Width;
  } else if (Degrees != 0u && Degrees != 180u) {
    return 0;
  }
  if (OutWidth != NULL) {
    *OutWidth = W;
  }
  if (OutHeight != NULL) {
    *OutHeight = H;
  }
  return 1;
}

// 源宽高与目标有效区核对。四种旋转都要求源模式与目标有效区同尺寸——系统用不旋转的宽高建共享
// 主表面，桌面才是对换后的尺寸（见本组开头的依据）。几何为 0 也算不符。
uint32_t
RkgDispCalcRotationCheck (uint32_t Rotation, uint32_t SrcWidth, uint32_t SrcHeight, uint32_t TgtWidth,
                          uint32_t TgtHeight)
{
  if (RkgDispCalcPathRotation(Rotation, NULL) == 0) {
    return RKG_DISP_ROT_REJ_ANGLE;
  }
  if (SrcWidth == 0 || SrcHeight == 0 || TgtWidth == 0 || TgtHeight == 0) {
    return RKG_DISP_ROT_REJ_SIZE;
  }
  return (SrcWidth == TgtWidth && SrcHeight == TgtHeight) ? RKG_DISP_ROT_OK : RKG_DISP_ROT_REJ_SIZE;
}

// 路径上四个变换/颜色字段的接受口径，三个 VidPn DDI 共用这一份。四数都是 SDK 枚举原值：
// Gamma 0/1 = UNINITIALIZED/DEFAULT、2/3 = RGB256x3x16/DXGI_1（接受，装表在提交成功后由
// RkgDispTargetGamma 做）、4 = MATRIX_3x4（开关 ColorTransform 为 1 时接受）、颜色基准 0/3 =
// UNINITIALIZED/SCRGB [SDK: d3dukmdt.h D3DDDI_GAMMARAMP_TYPE、d3dkmdt.h D3DKMDT_COLOR_BASIS]。
// 旋转与缩放的"未定"（0、254、255）仍然接受，只有明确写了而驱动不支持的
// 值才回拒因。*Degrees 只在旋转合格时写角度。
uint32_t
RkgDispCalcPathFieldCheck (uint32_t GammaType, uint32_t Scaling, uint32_t Rotation, uint32_t ColorBasis,
                           uint32_t Matrix, uint32_t *Degrees)
{
  if (Degrees != NULL) {
    *Degrees = 0;
  }
  // 4 是 3×4 矩阵，开关 ColorTransform 为 1 时接受；5 与其它值一律拒绝。VidPn 路径的矩阵走色彩变换接口。
  if (GammaType > 3u) {
    if (GammaType != 4u || Matrix == 0u) {
      return RKG_DISP_PATH_FIELD_GAMMA;
    }
  }
  // 1 是 Identity；0/254/255 是未初始化 / 没 pin / 未指定，都还没定。接受 2～4
  // （Centered、Stretched、AspectRatioCenteredMax），由路径缩放核对与两个口的窗口几何执行；5 是 Custom、253 是
  // 保留值，驱动没有这种能力，明确写了就拒。
  if (Scaling != 0u && Scaling != 1u && Scaling != 2u && Scaling != 3u && Scaling != 4u && Scaling != 254u &&
      Scaling != 255u) {
    return RKG_DISP_PATH_FIELD_SCALING;
  }
  if (RkgDispCalcPathRotation(Rotation, Degrees) == 0) {
    return RKG_DISP_PATH_FIELD_ROTATION;
  }
  if (ColorBasis != 0u && ColorBasis != 3u) {
    return RKG_DISP_PATH_FIELD_COLOR;
  }
  return RKG_DISP_PATH_FIELD_OK;
}

// ---- 图层绑定 -------------------------------------------------------------------------------------------------------
// 搬自 archive/display/vop2.c:1364-1540（ESMART0 → VP1 的绑定）与 :834-900（port mux、背景延迟与预扫描），泛化成
// （窗口, 端口）：槽区间、port mux、窗口归属字段、两笔共享寄存器的读改写值、背景延迟与预扫描都在这里算成纯值，
// dispout_vop2.c 只负责读、写与提交。窗口参数表在 dispout_regs.h（RkgDispLayerWin）。
//
// 槽的语义（archive/display/vop2.c:1399-1417、:869-875）：port mux 记本 VP 最后一个混合槽号，8 = 该 VP 没有层；
// 本口的槽区间 = 前一口的 port mux + 1 到本口的 port mux；槽号小的在下，切窗口时排在最后（zpos 最大）。
// 全部输入都是寄存器原文，函数不访问硬件、不改状态，绑定入口在 PASSIVE 调。
//
// 本节的拒绝码比 dispout_regs.h 多一个 RKG_DISP_LAYER_REJ_PARAM：那一组只收"状态引起的拒绝"，
// 空指针是参数错，混进 REJ_PORT 会让日志把调用方写错当成端口越界。

// 图层绑定。Window 是窗口编号（dispout_regs.h 的 RKG_DISP_WIN_*），Port 是端口号；窗口参数表
// RkgDispLayerWin、块内偏移与写入值、结构体 RKG_DISP_LAYER_WIN/BIND/PLAN/WIN_WRITE 都在 dispout_regs.h。
// Window：按编号查表，1 = 找到（Out 可空）。PortMux/Owner：读共享寄存器里的一个字段。
// SlotRange：本口的混合槽区间，1 = 有槽、2 = 本口现在没有层、0 = 拒绝。FindSlot：本口区间里有没有这个窗口。
// Plan：一笔绑定的全部纯值（槽、归属字段、两笔共享寄存器的读改写值、bg_dly 与 pre-scan），回
// RKG_DISP_LAYER_*：0 = 成功，dispout_regs.h 的 REJ_WIN/REJ_PORT/REJ_MUX/REJ_FULL 是状态引起的拒绝，
// REJ_PARAM（定义在 dispout_calc.c）= 输入指针为空。加槽还要落在下一口的首个槽之前，否则回 REJ_FULL。
// WindowWrites：一个窗口的 11 笔窗口寄存器写，回笔数。几何（源宽、源高、源行距与缩放计划，RKG_DISP_WIN_GEOM）
// 由调用方给：缩放计划可用、源宽高非 0 且各占 16 位、行距是 4 的倍数且装得下一行，
// 否则返回 0。
// BgMix：BG_MIX_CTRL 的读改写值（只动 [31:24] 的 bg_dly）。
// 按窗口编号查表。1 = 找到（Out 填好），0 = 没有这个窗口（Out 不动）。编号 4、5 在 RK3588 上没有窗口。
uint32_t
RkgDispCalcLayerWindow (uint32_t Window, RKG_DISP_LAYER_WIN *Out)
{
  uint32_t i;

  for (i = 0; i < RKG_DISP_LAYER_WIN_COUNT; i++) {
    if (RkgDispLayerWin[i].Id == Window) {
      if (Out != NULL) {
        *Out = RkgDispLayerWin[i];
      }
      return 1;
    }
  }
  return 0;
}

// VOP2 主窗内的偏移落在哪个 Cluster 窗口的寄存器块里（块基址取 RkgDispLayerWin，块长 RKG_DISP_VOP2_WIN_BLOCK_LEN）。
// 落在 CLUSTER0～3 的块里时返回 1 并写 *Window；Esmart 块与窗口块以外的偏移返回 0，*Window 不动。快照写回逐项访问窗口块
// 之前按它判这一项要不要先核 Cluster 的电源域。
uint32_t
RkgDispCalcClusterWinOfOff (uint32_t Off, uint32_t *Window)
{
  uint32_t i;

  for (i = 0; i < RKG_DISP_LAYER_WIN_COUNT; i++) {
    if (Off < RkgDispLayerWin[i].Offset || Off - RkgDispLayerWin[i].Offset >= RKG_DISP_VOP2_WIN_BLOCK_LEN) {
      continue;
    }
    if (RkgDispLayerWin[i].Id != RKG_DISP_WIN_CLUSTER0 && RkgDispLayerWin[i].Id != RKG_DISP_WIN_CLUSTER1 &&
        RkgDispLayerWin[i].Id != RKG_DISP_WIN_CLUSTER2 && RkgDispLayerWin[i].Id != RKG_DISP_WIN_CLUSTER3) {
      return 0u;
    }
    if (Window != NULL) {
      *Window = RkgDispLayerWin[i].Id;
    }
    return 1u;
  }
  return 0u;
}

// 本口的 port mux（4 位）。端口号越界时返回 RKG_DISP_LAYER_MUX_NONE：调用方按"没有槽"处理，不去猜。
uint32_t
RkgDispCalcLayerPortMux (uint32_t PortSel, uint32_t Port)
{
  uint32_t Vp;

  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_LAYER_MUX_NONE;
  }
  Vp = RkgDispPortHw[Port].Vp;
  return (PortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(Vp)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
}

// 改层序之前的 OVL_CTRL 整字：清 bit28，[31:30] 写 Vp，其余位（各 VP 的 YUV 合成位等）不动。
uint32_t
RkgDispCalcOvlCtrlLayerSel (uint32_t OvlCtrl, uint32_t Vp)
{
  return (OvlCtrl & ~(RKG_DISP_VOP2_OVL_CTRL_REGDONE_SEL_MASK | RKG_DISP_VOP2_OVL_CTRL_REGDONE_IMD)) |
         ((Vp << RKG_DISP_VOP2_OVL_CTRL_REGDONE_SEL_SHIFT) & RKG_DISP_VOP2_OVL_CTRL_REGDONE_SEL_MASK);
}

// 一个 VP 的槽区间（厂商内核的 port mux 编码，规则见 dispout_calc.c）。返回 1 有槽、2 没有层、0 拒绝。
// 一个 VP 的槽区间，按厂商内核的 port mux 编码 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:14419-14452
// vop2_calc_bg_ovl_and_port_mux]：各 VP 按编号依次占槽，port mux = 到本 VP 为止累计的层数 - 1；只有前面所有 VP 都
// 没有层时才写 8。因此起点只看前一 VP：前一 VP 的 mux 为 8 时从槽 0 起，否则从它的 mux + 1 起。本 VP 的 mux 为 8，或
// 等于前一 VP 的 mux（空 VP 跟在有层的 VP 后面），表示本 VP 没有层。返回 1 = 有槽（First..Last），2 = 没有层（First 是
// 下一个可用槽，Last = First），0 = 拒绝：VP 越界、mux 越过槽 7，或编号更小的 VP 的 mux 与编码不符（8 之后又有槽号、
// 槽号倒退；不去猜）。
// 层序计划、光标计划与混合器位置都经这一个函数取区间。纯函数。
uint32_t
RkgDispCalcVpSlots (uint32_t PortSel, uint32_t Vp, uint32_t *First, uint32_t *Last)
{
  uint32_t Mux;
  uint32_t PrevMux = RKG_DISP_LAYER_MUX_NONE;
  uint32_t Start;
  uint32_t V;

  if (First != NULL) {
    *First = 0;
  }
  if (Last != NULL) {
    *Last = 0;
  }
  if (Vp >= RKG_DISP_MIX_VP_COUNT) {
    return 0;
  }
  // 编号更小的各 VP：先是若干个 8（都没有层），之后是不减的槽号。
  for (V = 0u; V < Vp; V++) {
    uint32_t M = (PortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(V)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;

    if (M == RKG_DISP_LAYER_MUX_NONE) {
      if (PrevMux != RKG_DISP_LAYER_MUX_NONE) {
        return 0;                              // 8 只能出现在所有有层的 VP 之前
      }
      continue;
    }
    if (M >= RKG_DISP_LAYER_SLOT_COUNT || (PrevMux != RKG_DISP_LAYER_MUX_NONE && M < PrevMux)) {
      return 0;
    }
    PrevMux = M;
  }
  // 编码合格时，PrevMux（最后一个有层的 VP 的 mux，没有时为 8）就是前一 VP 的 mux。
  Mux = (PortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(Vp)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
  Start = (PrevMux == RKG_DISP_LAYER_MUX_NONE) ? 0u : PrevMux + 1u;
  if (Mux == RKG_DISP_LAYER_MUX_NONE || (PrevMux != RKG_DISP_LAYER_MUX_NONE && Mux == PrevMux)) {
    if (Start >= RKG_DISP_LAYER_SLOT_COUNT) {
      Start = RKG_DISP_LAYER_SLOT_COUNT;       // 前一 VP 排到最后一个槽：本 VP 没有层，也没有下一个可用槽
    }
    if (First != NULL) {
      *First = Start;
    }
    if (Last != NULL) {
      *Last = Start;
    }
    return 2;
  }
  if (Mux < Start || Mux >= RKG_DISP_LAYER_SLOT_COUNT) {
    return 0;
  }
  if (First != NULL) {
    *First = Start;
  }
  if (Last != NULL) {
    *Last = Mux;
  }
  return 1;
}

// 本口的槽区间（端口号换成 VP 号之后同 RkgDispCalcVpSlots）。本驱动的端口 0 = VP2、端口 1 = VP1。
uint32_t
RkgDispCalcLayerSlotRange (uint32_t PortSel, uint32_t Port, uint32_t *FirstSlot, uint32_t *LastSlot)
{
  uint32_t R;

  if (Port >= RKG_DISP_PORT_COUNT) {
    if (FirstSlot != NULL) {
      *FirstSlot = 0;
    }
    if (LastSlot != NULL) {
      *LastSlot = 0;
    }
    return 0;
  }
  R = RkgDispCalcVpSlots(PortSel, RkgDispPortHw[Port].Vp, FirstSlot, LastSlot);
  if (R == 2u && FirstSlot != NULL && *FirstSlot >= RKG_DISP_LAYER_SLOT_COUNT) {
    return 0;                                  // 没有层且没有可用槽：本口加不了层
  }
  return R;
}

// 在本口的槽区间里找窗口（值 = 窗口的 LayerSelWinID）。1 = 找到并填 Slot，0 = 不在本口。
uint32_t
RkgDispCalcLayerFindSlot (uint32_t LayerSel, uint32_t FirstSlot, uint32_t LastSlot, uint32_t LayerSelId,
                          uint32_t *Slot)
{
  uint32_t s;

  if (Slot != NULL) {
    *Slot = 0;
  }
  for (s = FirstSlot; s <= LastSlot && s < RKG_DISP_LAYER_SLOT_COUNT; s++) {
    if (((LayerSel >> RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(s)) & RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK) == LayerSelId) {
      if (Slot != NULL) {
        *Slot = s;
      }
      return 1;
    }
  }
  return 0;
}

// 窗口在 OVL_PORT_SEL 里的归属字段（2 位）。序号 = WinSelPortOffset，字段 = bit(16 + 2 × 序号)。
// 这是只读：写归属要连 port mux 一起读改写，见 RkgDispCalcLayerPlan。
uint32_t
RkgDispCalcLayerOwner (uint32_t PortSel, uint32_t PortOffset)
{
  return (PortSel >> RKG_DISP_VOP2_OVL_PORT_OWNER_SHIFT(PortOffset)) & RKG_DISP_VOP2_OVL_PORT_OWNER_MASK;
}

// 归属字段的序号是窗口表的 PortOffset（0～7），不是窗口寄存器块的偏移 Offset（0x1000 起）：后者代进移位量会远超 31 位。
uint32_t
RkgDispCalcLayerWinOwner (uint32_t PortSel, uint32_t Window)
{
  RKG_DISP_LAYER_WIN Win;

  if (RkgDispCalcLayerWindow(Window, &Win) == 0) {
    return RKG_DISP_LAYER_OWNER_NONE;
  }
  return RkgDispCalcLayerOwner(PortSel, Win.PortOffset);
}

// ---- CLUSTER0 的搬口计划 ---------------------------------------------------------------------------------------------
// 目标 2（DP）的桌面窗口 CLUSTER0 按"目标 2 在不在已提交拓扑"在 VP0 与第二个口之间搬。两笔目标值与层序那一步的结果由
// 调用方用混合槽划分的纯函数 RkgDispCalcMpoSlotSplit 算好传进来（驱动是 RkgDispCluster0Move，单测是用例），本函数只判
// 能不能搬、排步骤：
//   1. 目标值的形状要与方向相符：给 VP0 时 VP0 要一个槽（mux 0）、CLUSTER0 归 VP0；还给第二个口时 VP0 没有槽（mux 8）、
//      CLUSTER0 归第二个口的 VP。不符时拒绝（RKG_DISP_CL0_TARGET），不去猜调用方算错了哪一笔。
//   2. 层序排不出来（OrderResult 不是 OK）时整个搬口拒绝：两笔不写、窗口不动。目标 2 不在拓扑的方向排不出四格层序时
//      OrderMissing 为 0，所以判据只能取 OrderResult。
//   3. 还给第二个口时 CLUSTER0 必须已经关着（目标 2 已关输出、窗口由收尾路径关掉）：使能位还是 1 时拒绝，否则一改归属，
//      这个窗口就归了第二个口，目标 2 的桌面窗口会在没人预期的口上继续扫。
// 步骤的次序见 dispout_regs.h 的 RKG_DISP_CL0_STEP_*；为什么先关窗、后改归属在 docs/display/mpo/layer-pool/design.md
// 的"CLUSTER0 的归属"一节。全是纯值：不读硬件、不改状态。
uint32_t
RkgDispCalcCluster0MovePlan (const RKG_DISP_CL0_IN *In, RKG_DISP_CL0_PLAN *Out)
{
  RKG_DISP_MIXER Mix;
  RKG_DISP_LAYER_WIN W;
  uint32_t        First = 0u;
  uint32_t        Last = 0u;
  uint32_t        Slot;
  uint32_t        Id;
  uint32_t        Vp0Mux;
  uint32_t        Owner;

  if (Out == NULL) {
    return RKG_DISP_CL0_PARAM;
  }
  memset(Out, 0, sizeof(*Out));
  Out->Result = RKG_DISP_CL0_PARAM;
  if (In == NULL || (In->ToVp0 != 0u && In->ToVp0 != 1u)) {
    return Out->Result;
  }
  if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &W) == 0u) {
    return Out->Result;                        // 窗口表里没有 CLUSTER0：判不了归属
  }
  Out->NewLayerSel = In->TargetLayerSel;
  Out->NewPortSel = In->TargetPortSel;
  Out->Changed = ((In->TargetLayerSel != In->LayerSel) || (In->TargetPortSel != In->PortSel)) ? 1u : 0u;
  Out->OrderResult = In->OrderResult;
  // 目标值的形状：给 VP0 时 VP0 占槽 0、CLUSTER0 归 VP0；还给第二个口时 VP0 没有槽、CLUSTER0 归第二个口的 VP。
  Vp0Mux = (In->TargetPortSel >> RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(RKG_DISP_VP0)) & RKG_DISP_VOP2_OVL_PORT_MUX_MASK;
  Owner = RkgDispCalcLayerWinOwner(In->TargetPortSel, RKG_DISP_WIN_CLUSTER0);
  if ((In->ToVp0 != 0u && (Vp0Mux != 0u || Owner != 0u)) ||
      (In->ToVp0 == 0u && (Vp0Mux != RKG_DISP_LAYER_MUX_NONE || Owner != RkgDispPortHw[RKG_DISP_PORT1].Vp))) {
    Out->Result = RKG_DISP_CL0_TARGET;
    return Out->Result;
  }
  if (In->OrderResult != RKG_DISP_MPO_ORD_OK) {
    Out->Result = RKG_DISP_CL0_ORDER;          // 层序排不出来：两笔也不写，一个窗口都不动
    return Out->Result;
  }
  if (In->ToVp0 == 0u && In->Cl0On != 0u) {
    Out->Result = RKG_DISP_CL0_CL0_ON;         // 目标 2 的桌面窗口还开着：归属不能改
    return Out->Result;
  }
  Out->Result = RKG_DISP_CL0_OK;
  if (Out->Changed == 0u) {
    return Out->Result;                        // 已是目标值：一笔不写，也不排步骤
  }
  if (In->ToVp0 != 0u && In->Cl0On != 0u) {
    Out->CloseWin = 1u;
    Out->Layer1Closed = (In->Layer1IsCl0 != 0u) ? 1u : 0u;
    Out->Step[Out->NSteps++] = RKG_DISP_CL0_STEP_CLOSE;
  }
  Out->Step[Out->NSteps++] = RKG_DISP_CL0_STEP_WRITE;
  Out->Step[Out->NSteps++] = RKG_DISP_CL0_STEP_ORDER;
  if (In->ToVp0 == 0u) {
    Out->Enable = 1u;
    Out->Step[Out->NSteps++] = RKG_DISP_CL0_STEP_ENABLE;
  }
  // 层序那一步要不要写第二个口层 1 的混合器：层 1 是本口末槽往下数第二格（末槽是光标、再往下是桌面），它在写定的层序里
  // 落在多层之上才经过混合器（首槽的窗口不经混合器，RkgDispCalcMixer 的 REJ_BOTTOM）。
  if (RkgDispCalcLayerSlotRange(In->TargetPortSel, RKG_DISP_PORT1, &First, &Last) == 1u && Last >= First + 2u) {
    Slot = Last - 2u;
    Id = (In->TargetLayerSel >> RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(Slot)) & RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK;
    if (RkgDispCalcMixer(In->TargetPortSel, In->TargetLayerSel, RkgDispPortHw[RKG_DISP_PORT1].Vp, Id, &Mix) ==
        RKG_DISP_MIXER_OK) {
      Out->MixWrites = 1u;
      Out->MixAlphaOff = Mix.AlphaOff;
    }
  }
  return Out->Result;
}

// 上面结论的英文说明（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcCluster0MoveName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_CL0_OK:
      return "ok";
    case RKG_DISP_CL0_PARAM:
      return "bad parameter, or the window table has no cluster0";
    case RKG_DISP_CL0_CL0_ON:
      return "the cluster0 window of target 2 is still on";
    case RKG_DISP_CL0_ORDER:
      return "the layer order of the second port cannot be arranged";
    case RKG_DISP_CL0_TARGET:
      return "the target values do not match the direction (vp0 slot, cluster0 owner)";
    default:
      return "unknown";
  }
}

// ---- 目标 2 在不在已提交拓扑 -------------------------------------------------------------------------------------
// CLUSTER0 的归属按它选（见 docs/display/mpo/layer-pool/design.md 的"CLUSTER0 的归属"一节）：在拓扑时归 VP0 作目标 2 的
// 桌面，不在时归第二个口作它的第二个叠加窗口。判据是提交拓扑留下的三个量，缺一即"不在"，次序即下表：
//   1. 开关 DpPort 为 0：目标 2 永不进拓扑（一个源都不报，系统提交不了它）。
//   2. PortMask 没有 bit2：目标 2 没有报给系统（接管失败、或 DpPort 为 0 时的位图）。
//   3. Feed 越界（RKG_DISP_FEED_NONE）：最后一次提交没有给目标 2 钉任何源，即没有路径。
// 不取 DpAppliedValid：它是"上一次点亮已生效"的记录而不是拓扑——显示器拔出与整卡复位的拆除都会清它，而拓扑仍是那一份
// （RkgDispCommitVidPnBody 判"目标 2 不在新拓扑"用的是 Feed）。按它判会在复位写回时把两笔算成"还给第二个口"，把仍要
// 出图的目标 2 的桌面窗口交给第二个口。纯值：不读硬件、不改状态。
uint32_t
RkgDispCalcTarget2Topology (const RKG_DISP_TGT2_TOPO_IN *In)
{
  if (In == NULL) {
    return RKG_DISP_TGT2_NONE;
  }
  if (In->DpPort == 0u) {
    return RKG_DISP_TGT2_NONE;
  }
  if ((In->PortMask & RKG_DISP_TGT_BIT_DP) == 0u) {
    return RKG_DISP_TGT2_NOT_REPORT;
  }
  if (In->Feed >= RKG_DISP_SRC_COUNT) {
    return RKG_DISP_TGT2_NO_PATH;
  }
  return RKG_DISP_TGT2_IN;
}

// 上面结论的英文说明（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcTarget2TopologyName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_TGT2_NONE:
      return "not in the topology: the DpPort switch is 0";
    case RKG_DISP_TGT2_NOT_REPORT:
      return "not in the topology: target 2 is not reported (PortMask has no bit2)";
    case RKG_DISP_TGT2_NO_PATH:
      return "not in the topology: no source is pinned to target 2";
    case RKG_DISP_TGT2_IN:
      return "in the committed topology";
    default:
      return "unknown";
  }
}

// 槽序里排在本口后面的那一个端口（视频端口号大一号）。本驱动的两个端口是 VP2（端口 0）与 VP1（端口 1），
// 所以端口 1 的下一口是端口 0；端口 0 的下一口是 VP3，不归本驱动，返回 RKG_DISP_PORT_COUNT 表示"没有下一口"。
// 调用前 Port 已判过越界，这里直接查表。
static uint32_t
RkgDispCalcLayerNextPort (uint32_t Port)
{
  uint32_t Vp = RkgDispPortHw[Port].Vp;
  uint32_t i;

  for (i = 0; i < RKG_DISP_PORT_COUNT; i++) {
    if (RkgDispPortHw[i].Vp == Vp + 1u) {
      return i;
    }
  }
  return RKG_DISP_PORT_COUNT;
}

// 一笔绑定的全部计算。返回 RKG_DISP_LAYER_*（0 = 成功，Out 填好；其余是拒绝原因，Out 一个字都不写）。
// 窗口已在本口槽区间里时槽与 port mux 都不变（重复绑定是幂等的）；不在时排到区间末尾的上面，port mux 跟着 +1。
// 只改本口的两处字段：OVL_LAYER_SEL 里本槽那 4 位、OVL_PORT_SEL 里本口的 port mux 与这个窗口的归属。
// 加槽还要看下一口的起点：新 mux 越过它就与下一口已有的图层抢同一个槽（见下面的核对）。
uint32_t
RkgDispCalcLayerPlan (const RKG_DISP_LAYER_BIND *Bind, RKG_DISP_LAYER_PLAN *Out)
{
  RKG_DISP_LAYER_WIN Win;
  uint32_t            Vp;
  uint32_t            Range;
  uint32_t            Mux;
  uint32_t            First = 0;
  uint32_t            Last = 0;
  uint32_t            Slot = 0;
  uint32_t            NewMux;
  uint32_t            NextPort;
  uint32_t            NextRange;
  uint32_t            NextFirst = 0;
  uint32_t            NextLast = 0;
  uint32_t            OwnerShift;
  uint32_t            LayerSelMask;
  uint32_t            PortSelMask;
  uint32_t            BgOvlDly;
  uint32_t            BgDly;

  if (Bind == NULL || Out == NULL) {
    return RKG_DISP_LAYER_REJ_PARAM;
  }
  if (Bind->Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_LAYER_REJ_PORT;
  }
  if (RkgDispCalcLayerWindow(Bind->Window, &Win) == 0) {
    return RKG_DISP_LAYER_REJ_WIN;
  }
  Vp = RkgDispPortHw[Bind->Port].Vp;
  Mux = RkgDispCalcLayerPortMux(Bind->PortSel, Bind->Port);
  Range = RkgDispCalcLayerSlotRange(Bind->PortSel, Bind->Port, &First, &Last);
  if (Range == 0) {
    return RKG_DISP_LAYER_REJ_MUX;
  }
  if (Range == 2) {
    Slot = First;                              // 本口没有层：从区间的第一个槽开始
    NewMux = First;
  } else if (RkgDispCalcLayerFindSlot(Bind->LayerSel, First, Last, Win.LayerSelId, &Slot) != 0) {
    NewMux = Mux;                              // 窗口已在本口：槽与 mux 都不动
  } else if (Last + 1u < RKG_DISP_LAYER_SLOT_COUNT) {
    Slot = Last + 1u;                          // 排到区间末尾上面：槽号大的在上，切窗口的 zpos 最大
    NewMux = Slot;
  } else {
    return RKG_DISP_LAYER_REJ_FULL;
  }
  if (NewMux >= RKG_DISP_LAYER_SLOT_COUNT) {
    return RKG_DISP_LAYER_REJ_FULL;
  }

  // 下一口的起点：本口加一层会把 port mux 往后推，推过下一口的首个槽就与它已有的图层抢同一个槽。
  // 开发板第一个口正占着槽 4～7（OVL_LAYER_SEL 0x76543210），所以端口 1 的槽最多到 3；挪下一口的槽要另开一单
  // （硬件光标那一层）。下一口没有层时它的槽表是空的，上限就是 8 个槽，不设限制。
  // 下一口的区间本身就与自己的前一口矛盾时整张槽表不可信，按 MUX 拒绝，不去猜。
  NextPort = RkgDispCalcLayerNextPort(Bind->Port);
  if (NextPort < RKG_DISP_PORT_COUNT) {
    NextRange = RkgDispCalcLayerSlotRange(Bind->PortSel, NextPort, &NextFirst, &NextLast);
    if (NextRange == 0) {
      return RKG_DISP_LAYER_REJ_MUX;
    }
    if (NextRange != 2 && NewMux >= NextFirst) {
      return RKG_DISP_LAYER_REJ_FULL;
    }
  }

  // 两笔共享寄存器的读改写值：只动本口的那几位，其余位（别的口、别的窗口）保持读到的原值。
  OwnerShift = RKG_DISP_VOP2_OVL_PORT_OWNER_SHIFT(Win.PortOffset);
  LayerSelMask = RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK << RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(Slot);
  PortSelMask = (RKG_DISP_VOP2_OVL_PORT_MUX_MASK << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(Vp)) |
                (RKG_DISP_VOP2_OVL_PORT_OWNER_MASK << OwnerShift);

  // 背景延迟按新的 port mux 重算：多一层会改 mux，mux 一变 bg_ovl_dly 与 pre-scan 都要跟着变，
  // 否则本口图层的合成时序与桌面对不上（archive/display/vop2.c:866-877 的同一串算式）。
  BgOvlDly = RkgDispCalcBgOvlDly(NewMux, RKG_DISP_VOP2_NR_MIXERS);
  BgDly = RkgDispCalcBgDly(RkgDispCalcVpPreScanMax(Bind->Port), BgOvlDly);

  Out->WinOffset = Win.Offset;
  Out->LayerSelId = Win.LayerSelId;
  Out->Vp = Vp;
  Out->PortMux = Mux;
  Out->FirstSlot = First;
  Out->LastSlot = Last;
  Out->Slot = Slot;
  Out->NewMux = NewMux;
  Out->OwnerShift = OwnerShift;
  Out->OwnerValue = Vp & RKG_DISP_VOP2_OVL_PORT_OWNER_MASK;
  Out->LayerSelMask = LayerSelMask;
  Out->NewLayerSel = (Bind->LayerSel & ~LayerSelMask) |
                     ((Win.LayerSelId & RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK) << RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(Slot));
  Out->PortSelMask = PortSelMask;
  Out->NewPortSel = (Bind->PortSel & ~PortSelMask) |
                    ((NewMux & RKG_DISP_VOP2_OVL_PORT_MUX_MASK) << RKG_DISP_VOP2_OVL_PORT_MUX_SHIFT(Vp)) |
                    ((Out->OwnerValue) << OwnerShift);
  Out->BgOvlDly = BgOvlDly;
  Out->BgDly = BgDly;
  Out->PreScan = RkgDispCalcPreScanHtiming(BgDly, Bind->HDisplay, Bind->HSyncLen);
  Out->WindowWrites = RKG_DISP_LAYER_WRITES;
  return RKG_DISP_LAYER_OK;
}

// ---- 窗口缩放的因子、计划与支持位 -----------------------------------------------------------------------------------
// 缩放与窗口几何的纯函数（定义在 dispout_calc.c，多平面叠加与主机单测共用）。
// 因子照 Linux 厂商内核 develop-6.1 的 vop2_scale_factor 实现
// [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-6.1/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_scale_factor）]：
// 不缩放返回 0；放大 ((源 − 1) << 16) / (目标 − 1)，双线性缩小 ((源 − 1) << 12) / (目标 − 1)；求得的初值逐次减 1，
// 直到「因子 × (目标 − 1)」右移 16 位（缩小为 12 位）小于「源 − 1」。目标小于 2 时按 2 算（厂商避免除零的同一处理）。
// 源小于 2 时返回 0：「源 − 1」为 0，因子就是 0（每个目标像素都取这一个源像素）。这一轴不能进下面的校准循环：
// 判据「… < 0」恒不成立，因子会从 0 逐次减 1 回绕成 0xFFFFFF9C，拼进 SCL_FACTOR_YRGB 时还会盖掉高 16 位的竖向因子。
// 主线的同名函数对源小于 2 同样返回 0（见 ext-src/linux-mainline-vop2/rockchip_drm_vop2.c 的同名函数）。
// 源不小于 2 时，因子减到 0 之前判据必然成立，循环不会回绕。
// 本驱动的窗口放大都是 16 位式、缩小都按双线性（12 位式），滤波位另选。多平面叠加的两个因子函数
// （dispout_mpo_calc.c）也用它。
// 纯函数，任意 IRQL。
uint32_t
RkgDispCalcScaleFactor (uint32_t Mode, uint32_t Src, uint32_t Dst)
{
  uint64_t Denom;
  uint64_t Fac;
  uint32_t D;
  uint32_t Shift;
  uint32_t I;

  if (Mode == RKG_DISP_SCALE_MODE_NONE || Src < 2u || Dst == 0u) {
    return 0u;                                  // 不缩放的轴、源只有 1 像素的轴因子写 0
  }
  D = (Dst < 2u) ? 2u : Dst;
  Shift = (Mode == RKG_DISP_SCALE_MODE_DOWN) ? 12u : 16u;
  Denom = (uint64_t)D - 1u;
  Fac = (((uint64_t)Src - 1u) << Shift) / Denom;
  for (I = 0u; I < 100u; I++) {
    if ((Fac * Denom >> Shift) < (uint64_t)Src - 1u) {
      break;
    }
    Fac -= 1u;
  }
  return (uint32_t)Fac;
}

// 一个轴先按 ClipRect 裁剪，再换算源矩形。目标坐标仍是源模式坐标；垂直翻转时屏上的上边对应源的下边。
// 源偏移与长度都向下取整，至少保留 1 像素并夹在原源矩形内，与 Esmart 写表的屏外裁剪同口径。
static uint32_t
RkgDispMpoPathClipAxis (int32_t Dst0, int32_t Dst1, int32_t Src0, int32_t Src1, int32_t Clip0, int32_t Clip1,
                        uint32_t FlipVertical, int32_t *OutDst0, int32_t *OutDst1, int32_t *OutSrc0, int32_t *OutSrc1)
{
  int64_t Span = (int64_t)Dst1 - Dst0;
  int64_t SrcSpan = (int64_t)Src1 - Src0;
  int64_t Lo = (Dst0 > Clip0) ? Dst0 : Clip0;
  int64_t Hi = (Dst1 < Clip1) ? Dst1 : Clip1;
  int64_t Off;
  int64_t Len;

  if (Span <= 0 || SrcSpan <= 0 || Clip1 <= Clip0 || Hi <= Lo) {
    return 0u;
  }
  Off = ((Lo - Dst0) * SrcSpan) / Span;
  Len = ((Hi - Lo) * SrcSpan) / Span;
  if (Len < 1) {
    Len = 1;
  }
  if (Off < 0 || Off >= SrcSpan) {
    return 0u;
  }
  if (Len > SrcSpan - Off) {
    Len = SrcSpan - Off;
  }
  *OutDst0 = (int32_t)Lo;
  *OutDst1 = (int32_t)Hi;
  if (FlipVertical != 0u) {
    *OutSrc1 = (int32_t)((int64_t)Src1 - Off);
    *OutSrc0 = (int32_t)((int64_t)*OutSrc1 - Len);
  } else {
    *OutSrc0 = (int32_t)((int64_t)Src0 + Off);
    *OutSrc1 = (int32_t)((int64_t)*OutSrc0 + Len);
  }
  return 1u;
}

static uint32_t
RkgDispMpoPathScaleMilli (uint32_t Dst, uint32_t Src)
{
  uint64_t Milli = ((uint64_t)Dst * 1000u) / Src;

  return (Milli > 0xFFFFFFFFull) ? 0xFFFFFFFFu : (uint32_t)Milli;
}

// 叠加平面的源模式坐标换到本路径目标坐标。先按 ClipRect 裁 SrcRect 与 DstRect，再按窗口几何记录映射目标；
// 记录为空、不可用或属于上一次源模式时按 1:1，与层 0 的几何来源相同。纯函数，任意 IRQL。
// SCALE 也填好源、目标与 Screen，调用方继续交给原窗口写表拒绝，可保留既有字段与日志口径。
uint32_t
RkgDispCalcMpoPathMap (const RKG_DISP_MPO_PATH_IN *In, RKG_DISP_MPO_PATH_OUT *Out)
{
  static const RKG_DISP_MPO_PATH_OUT Zero = { 0u };
  int64_t  Left;
  int64_t  Top;
  int64_t  Right;
  int64_t  Bottom;
  uint32_t UseRec;
  uint32_t SrcW;
  uint32_t SrcH;
  uint32_t DstW;
  uint32_t DstH;

  if (Out == NULL) {
    return RKG_DISP_MPO_PATH_REJ_PARAM;
  }
  *Out = Zero;
  Out->Result = RKG_DISP_MPO_PATH_REJ_PARAM;
  if (In == NULL || In->ModeW == 0u || In->ModeH == 0u || In->Src.Left < 0 || In->Src.Top < 0 ||
      In->Src.Right <= In->Src.Left || In->Src.Bottom <= In->Src.Top || In->Dst.Right <= In->Dst.Left ||
      In->Dst.Bottom <= In->Dst.Top) {
    return Out->Result;
  }
  Out->ScreenW = In->ModeW;
  Out->ScreenH = In->ModeH;
  Out->Src = In->Src;
  Out->Dst = In->Dst;
  // DDI 的 ClipRect 与 DstRect 在同一坐标空间。全 0 是系统未给附加裁剪时的取值，不等于把整幅裁空。
  if (In->Clip.Left != 0 || In->Clip.Top != 0 || In->Clip.Right != 0 || In->Clip.Bottom != 0) {
    if (RkgDispMpoPathClipAxis(In->Dst.Left, In->Dst.Right, In->Src.Left, In->Src.Right, In->Clip.Left,
                               In->Clip.Right, 0u, &Out->Dst.Left, &Out->Dst.Right, &Out->Src.Left,
                               &Out->Src.Right) == 0u ||
        RkgDispMpoPathClipAxis(In->Dst.Top, In->Dst.Bottom, In->Src.Top, In->Src.Bottom, In->Clip.Top,
                               In->Clip.Bottom, In->FlipVertical, &Out->Dst.Top, &Out->Dst.Bottom, &Out->Src.Top,
                               &Out->Src.Bottom) == 0u) {
      Out->Result = RKG_DISP_MPO_PATH_REJ_CLIP;
      return Out->Result;
    }
  }
  UseRec = (In->Geom != NULL && In->Geom->Plan.Result == RKG_DISP_SCALE_OK && In->Geom->SrcW == In->ModeW &&
            In->Geom->SrcH == In->ModeH && In->Geom->DstW != 0u && In->Geom->DstH != 0u &&
            In->Geom->Plan.DstW != 0u && In->Geom->Plan.DstH != 0u) ? 1u : 0u;
  if (UseRec != 0u) {
    Out->ScreenW = In->Geom->DstW;
    Out->ScreenH = In->Geom->DstH;
    Left = (int64_t)In->Geom->Plan.DstX +
           ((int64_t)Out->Dst.Left * In->Geom->Plan.DstW) / In->Geom->SrcW;
    Top = (int64_t)In->Geom->Plan.DstY +
          ((int64_t)Out->Dst.Top * In->Geom->Plan.DstH) / In->Geom->SrcH;
    Right = (int64_t)In->Geom->Plan.DstX +
            ((int64_t)Out->Dst.Right * In->Geom->Plan.DstW) / In->Geom->SrcW;
    Bottom = (int64_t)In->Geom->Plan.DstY +
             ((int64_t)Out->Dst.Bottom * In->Geom->Plan.DstH) / In->Geom->SrcH;
    if (Left < (-0x7fffffff - 1) || Top < (-0x7fffffff - 1) || Right > 0x7fffffff || Bottom > 0x7fffffff ||
        Left > 0x7fffffff || Top > 0x7fffffff || Right < (-0x7fffffff - 1) || Bottom < (-0x7fffffff - 1)) {
      return Out->Result;
    }
    Out->Dst.Left = (int32_t)Left;
    Out->Dst.Top = (int32_t)Top;
    Out->Dst.Right = (int32_t)Right;
    Out->Dst.Bottom = (int32_t)Bottom;
  }
  if (Out->Dst.Right <= Out->Dst.Left || Out->Dst.Bottom <= Out->Dst.Top) {
    Out->Result = RKG_DISP_MPO_PATH_REJ_CLIP;
    return Out->Result;
  }
  SrcW = (uint32_t)((int64_t)Out->Src.Right - Out->Src.Left);
  SrcH = (uint32_t)((int64_t)Out->Src.Bottom - Out->Src.Top);
  DstW = (uint32_t)((int64_t)Out->Dst.Right - Out->Dst.Left);
  DstH = (uint32_t)((int64_t)Out->Dst.Bottom - Out->Dst.Top);
  if ((uint64_t)SrcW > (uint64_t)DstW * 8u || (uint64_t)DstW > (uint64_t)SrcW * 8u) {
    Out->Value = RkgDispMpoPathScaleMilli(DstW, SrcW);
    Out->Result = RKG_DISP_MPO_PATH_REJ_SCALE;
    return Out->Result;
  }
  if ((uint64_t)SrcH > (uint64_t)DstH * 8u || (uint64_t)DstH > (uint64_t)SrcH * 8u) {
    Out->Value = RkgDispMpoPathScaleMilli(DstH, SrcH);
    Out->Result = RKG_DISP_MPO_PATH_REJ_SCALE;
    return Out->Result;
  }
  Out->ModeX = (SrcW == DstW) ? RKG_DISP_SCALE_MODE_NONE
                              : ((SrcW < DstW) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
  Out->ModeY = (SrcH == DstH) ? RKG_DISP_SCALE_MODE_NONE
                              : ((SrcH < DstH) ? RKG_DISP_SCALE_MODE_UP : RKG_DISP_SCALE_MODE_DOWN);
  Out->FactorX = (SrcW < 2u) ? 0u : RkgDispCalcScaleFactor(Out->ModeX, SrcW, DstW);
  Out->FactorY = (SrcH < 2u) ? 0u : RkgDispCalcScaleFactor(Out->ModeY, SrcH, DstH);
  Out->Result = RKG_DISP_MPO_PATH_OK;
  return Out->Result;
}

// 路径换算结果的原因名，拒绝日志保留短名字，前后文由调用方写平面与矩形。
const char *
RkgDispCalcMpoPathName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_MPO_PATH_OK:
      return "ok";
    case RKG_DISP_MPO_PATH_REJ_PARAM:
      return "param";
    case RKG_DISP_MPO_PATH_REJ_CLIP:
      return "clip";
    case RKG_DISP_MPO_PATH_REJ_SCALE:
      return "scale";
    default:
      return "unknown";
  }
}

// 当源的目标掩码包含 2 个及以上有效目标（0x3、0x5、0x6、0x7）时，叠加窗口无法在全部输出上同时生效：
// 两个 HDMI 口的多平面写清单与完成记录每源仅一份，目标 2 的 CLUSTER0 仅复制桌面层。
// 因此，Overlay 非 0（多于 1 个平面或含非 0 层号）时返回 1 拒绝；仅桌面层的核对、翻页与关窗返回 0 放行。纯函数，任意 IRQL。
uint32_t
RkgDispCalcMpoCloneReject (uint32_t TargetMask, uint32_t Overlay)
{
  uint32_t Mask = TargetMask & RKG_DISP_TGT_MASK_ALL;

  return (Overlay != 0u && Mask != 0u && (Mask & (Mask - 1u)) != 0u) ? 1u : 0u;
}

// 复制源共享的目标列表英文文本（核对与翻页拒绝日志共用）。掩码 0x3 保持开发板实测原文 "targets 0 and 1"；非复制掩码返回 "none"。
// 纯函数，任意 IRQL。
const char *
RkgDispCalcMpoCloneTargetsName (uint32_t TargetMask)
{
  switch (TargetMask & RKG_DISP_TGT_MASK_ALL) {
    case 0x3u:
      return "targets 0 and 1";
    case 0x5u:
      return "targets 0 and 2";
    case 0x6u:
      return "targets 1 and 2";
    case 0x7u:
      return "targets 0, 1 and 2";
    default:
      return "none";
  }
}

// 判断一个源是否仅驱动目标 2（DP）：源 2 仅允许连接目标 2（RkgDispCalcPathAllowed）；源 0、1 在单屏 DP 或双屏扩展
// 拓扑下单独连接目标 2 时，有效目标掩码为 0x4（RKG_DISP_TGT_BIT_DP）。返回 1 表示仅驱动目标 2，越界或其余拓扑返回 0。
// 纯函数，任意 IRQL。
uint32_t
RkgDispCalcMpoDpOnlySource (uint32_t Source, uint32_t TargetMask)
{
  if (Source >= RKG_DISP_SRC_COUNT) {
    return 0u;
  }
  if (Source == RKG_DISP_TGT_DP) {
    return 1u;
  }
  return ((TargetMask & RKG_DISP_TGT_MASK_ALL) == RKG_DISP_TGT_BIT_DP) ? 1u : 0u;
}

// 仅驱动目标 2（DP）的源（含源 2 及目标掩码为 0x4 的源 0、1）在核对一侧的平面数与层号判定：
// VP0 仅分配槽 0 的 CLUSTER0 作桌面扫描，无叠加窗口。因此仅接受层 0 单平面；多于 1 个平面返回 REJ_COUNT，
// 层号非 0 返回 REJ_LAYER，其余返回 DP_OK。纯函数，任意 IRQL。
uint32_t
RkgDispCalcMpoDpTargetReject (uint32_t Source, uint32_t TargetMask, uint32_t SrcPlanes, uint32_t LayerIndex)
{
  if (RkgDispCalcMpoDpOnlySource(Source, TargetMask) == 0u || SrcPlanes == 0u) {
    return RKG_DISP_MPO_DP_OK;
  }
  if (SrcPlanes > 1u) {
    return RKG_DISP_MPO_DP_REJ_COUNT;
  }
  if (LayerIndex != 0u) {
    return RKG_DISP_MPO_DP_REJ_LAYER;
  }
  return RKG_DISP_MPO_DP_OK;
}

// 单接目标 2 被拒时的固定英文原因（核对日志用），返回以零结尾的常量字符串。纯函数，任意 IRQL。
const char *
RkgDispCalcMpoDpTargetRejectWhy (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_MPO_DP_OK:
      return "ok";
    case RKG_DISP_MPO_DP_REJ_COUNT:
      return "target 2 (displayport) has no overlay plane: only the primary plane is accepted";
    case RKG_DISP_MPO_DP_REJ_LAYER:
      return "target 2 (displayport) has no overlay plane: layer 0 is the only layer";
    default:
      return "unknown";
  }
}

// 目标 2 单平面核对拒绝时的输出填充。纯函数，任意 IRQL，返回 RKG_DISP_MPO_CHK_REJECT。
static uint32_t
RkgDispMpoDpPrimaryRej (RKG_DISP_MPO_CHECK3 *Out, uint32_t Field, uint32_t Value, const RKG_DISP_MPO_PLANE_IN *P,
                        const char *Why)
{
  Out->Result = RKG_DISP_MPO_CHK_REJECT;
  Out->Field = Field;
  Out->Value = Value;
  Out->Why = Why;
  if (P != NULL) {
    Out->LayerIndex = P->LayerIndex;
    Out->Win = P->Window;
    Out->Attr = *P;
    Out->HasAttr = 1u;
  }
  return Out->Result;
}

// 目标 2（DP，CLUSTER0 桌面窗口）单平面层 0 的属性与整幅 1:1 几何核对。
// 当源驱动目标 2（单接 0x4 或复制含 bit2）时，RkgDispFlipDp 与 RkgDispFlipDpCopy 均按 RkgDispCalcGeomIdentity
// 整幅 1:1 写 CLUSTER0，不裁剪、不缩放、不翻转、不旋转；平面颜色空间须等于目标 2 当前的输出色彩空间
// （OutputColorSpace：SDR 为 G22_P709 = 0，HDR 为 G2084_P2020 = 12，硬件不做色调映射）。若核对放行含缩放、旋转或
// 非整幅裁剪的层 0，翻页会忽略子矩形或降级丢帧。因此在此按同一组约束逐项核对，返回 RKG_DISP_MPO_CHK_*，拒绝时填满
// 字段码、取值与英文原因。纯函数，任意 IRQL。
uint32_t
RkgDispCalcMpoDpPrimaryCheck (uint32_t Source, uint32_t ModeWidth, uint32_t ModeHeight, uint32_t OutputColorSpace,
                              const RKG_DISP_MPO_PLANE_IN *P, RKG_DISP_MPO_CHECK3 *Out)
{
  static const RKG_DISP_MPO_CHECK3 Zero = { 0u };

  if (Out == NULL) {
    return RKG_DISP_MPO_CHK_REJECT;
  }
  *Out = Zero;
  Out->Source = Source;
  if (Source >= RKG_DISP_SRC_COUNT) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_SOURCE, Source, NULL, "source out of range");
  }
  if (P == NULL) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_PARAM, 0u, NULL, "plane pointer is null");
  }
  if (P->Enabled == 0u) {
    Out->Result = RKG_DISP_MPO_CHK_OFF;
    return Out->Result;
  }
  if (P->LayerIndex != 0u) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_LAYER, P->LayerIndex, P,
                                  RkgDispCalcMpoDpTargetRejectWhy(RKG_DISP_MPO_DP_REJ_LAYER));
  }
  if (P->Layout != RKG_DISP_MPO_LAYOUT_LINEAR && P->Layout != RKG_DISP_MPO_LAYOUT_AFBC) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_LAYOUT, P->Layout, P,
                                  "the allocation layout is not linear or afbc");
  }
  if (P->Format == RKG_DISP_MPO_FMT_A2B10G10R10) {
    if (P->Layout != RKG_DISP_MPO_LAYOUT_AFBC) {
      return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_FORMAT, P->Format, P, "10-bit linear cannot be scanned");
    }
  } else if (P->Format == RKG_DISP_MPO_FMT_A2R10G10B10) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_FORMAT, P->Format, P, "10-bit linear cannot be scanned");
  } else if (P->Format != RKG_DISP_FMT_A8R8G8B8 && P->Format != RKG_DISP_FMT_X8R8G8B8 &&
             P->Format != RKG_DISP_MPO_FMT_A8B8G8R8) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_FORMAT, P->Format, P,
                                  "target 2 (displayport) only scans 32-bit rgb or 10-bit afbc on cluster0");
  }
  if (P->Rotation != RKG_DISP_MPO_ROT_IDENTITY) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_ROTATION, P->Rotation, P,
                                  "target 2 (displayport) scans cluster0 without rotation");
  }
  if (P->FlipFlags != 0u) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_FLIP, P->FlipFlags, P,
                                  "target 2 (displayport) cluster0 desktop window does not flip");
  }
  if (P->Blend != 0u && P->Blend != RKG_DISP_MPO_BLEND_ALPHA) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_BLEND, P->Blend, P, NULL);
  }
  if (P->ColorSpace != OutputColorSpace) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_COLOR_SPACE, P->ColorSpace, P,
                                  "the plane color space must equal the output color space");
  }
  if (P->SdrWhiteLevel != RKG_DISP_MPO_SDR_WHITE_DEFAULT &&
      P->SdrWhiteLevel != RKG_DISP_MPO_SDR_WHITE_UNSPECIFIED) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_SDR_WHITE, P->SdrWhiteLevel, P, NULL);
  }
  if (P->AllocWidth == 0u) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_ALLOC_WIDTH, 0u, P, "the allocation width is zero");
  }
  if (P->AllocHeight == 0u) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_ALLOC_HEIGHT, 0u, P, "the allocation height is zero");
  }
  if (P->SrcLeft != 0) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_SRC_LEFT, (uint32_t)P->SrcLeft, P,
                                  "target 2 (displayport) scans cluster0 1:1 from the allocation origin");
  }
  if (P->SrcTop != 0) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_SRC_TOP, (uint32_t)P->SrcTop, P,
                                  "target 2 (displayport) scans cluster0 1:1 from the allocation origin");
  }
  if (P->SrcRight <= 0 || (uint32_t)P->SrcRight != P->AllocWidth) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_SRC_RIGHT, (uint32_t)P->SrcRight, P,
                                  "target 2 (displayport) scans the whole allocation 1:1 on cluster0");
  }
  if (P->SrcBottom <= 0 || (uint32_t)P->SrcBottom != P->AllocHeight) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_SRC_BOTTOM, (uint32_t)P->SrcBottom, P,
                                  "target 2 (displayport) scans the whole allocation 1:1 on cluster0");
  }
  if (P->DstLeft != 0 || P->DstRight <= 0) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_DST_RIGHT,
                                  (P->DstLeft != 0) ? (uint32_t)P->DstLeft : (uint32_t)P->DstRight, P,
                                  "target 2 (displayport) scans cluster0 1:1 from (0, 0)");
  }
  if (P->DstTop != 0 || P->DstBottom <= 0) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_DST_BOTTOM,
                                  (P->DstTop != 0) ? (uint32_t)P->DstTop : (uint32_t)P->DstBottom, P,
                                  "target 2 (displayport) scans cluster0 1:1 from (0, 0)");
  }
  if (P->DstRight != P->SrcRight) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_SCALE,
                                  RkgDispMpoPathScaleMilli((uint32_t)P->DstRight, (uint32_t)P->SrcRight), P,
                                  "target 2 (displayport) scans cluster0 1:1 without scaling");
  }
  if (P->DstBottom != P->SrcBottom) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_SCALE,
                                  RkgDispMpoPathScaleMilli((uint32_t)P->DstBottom, (uint32_t)P->SrcBottom), P,
                                  "target 2 (displayport) scans cluster0 1:1 without scaling");
  }
  if (ModeWidth != 0u && (uint32_t)P->DstRight != ModeWidth) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_DST_RIGHT, (uint32_t)P->DstRight, P,
                                  "target 2 (displayport) scans cluster0 1:1: the destination width differs from the mode");
  }
  if (ModeHeight != 0u && (uint32_t)P->DstBottom != ModeHeight) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_DST_BOTTOM, (uint32_t)P->DstBottom, P,
                                  "target 2 (displayport) scans cluster0 1:1: the destination height differs from the mode");
  }
  if ((P->ClipLeft != 0 || P->ClipTop != 0 || P->ClipRight != 0 || P->ClipBottom != 0) &&
      (P->ClipRight <= P->ClipLeft || P->ClipBottom <= P->ClipTop || P->ClipLeft > 0 || P->ClipTop > 0 ||
       P->ClipRight < P->DstRight || P->ClipBottom < P->DstBottom)) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_DST_RIGHT, (uint32_t)P->ClipRight, P,
                                  "target 2 (displayport) scans cluster0 1:1 without sub-rectangle clipping");
  }
  if (P->StretchQuality > RKG_DISP_MPO_SQ_HIGH) {
    return RkgDispMpoDpPrimaryRej(Out, RKG_DISP_MPO_F_STRETCH, P->StretchQuality, P, NULL);
  }
  Out->Planes = 1u;
  Out->Result = RKG_DISP_MPO_CHK_OK;
  return Out->Result;
}

// 一轴的倍率有没有超过窗口类别的上限（Esmart 8、Cluster 4，放大与缩小同一上限）。
static uint32_t
RkgDispCalcScaleAxisOk (uint32_t Src, uint32_t Dst, uint32_t Limit)
{
  uint64_t Big = (Src > Dst) ? (uint64_t)Src : (uint64_t)Dst;
  uint64_t Small = (Src > Dst) ? (uint64_t)Dst : (uint64_t)Src;

  return (Big <= Small * (uint64_t)Limit) ? 1u : 0u;
}

// ASPECTRATIOCENTEREDMAX 的目标矩形：按源的宽高比放进有效区的最大矩形，居中，宽高取偶数。
static void
RkgDispCalcScaleArcRect (uint32_t SrcW, uint32_t SrcH, uint32_t DstW, uint32_t DstH,
                         uint32_t *RectW, uint32_t *RectH, uint32_t *RectX, uint32_t *RectY)
{
  uint32_t W;
  uint32_t H;

  // 源更"宽"（宽高比更大）时高撑满、宽按比缩；反之宽撑满、高按比缩。
  if ((uint64_t)SrcW * (uint64_t)DstH >= (uint64_t)SrcH * (uint64_t)DstW) {
    W = DstW;
    H = (uint32_t)(((uint64_t)SrcH * (uint64_t)DstW) / (uint64_t)SrcW);
  } else {
    H = DstH;
    W = (uint32_t)(((uint64_t)SrcW * (uint64_t)DstH) / (uint64_t)SrcH);
  }
  W &= ~1u;                                     // 宽高取偶数
  H &= ~1u;
  *RectW = W;
  *RectH = H;
  *RectX = (DstW - W) / 2u;                     // 居中；放不下偶数矩形时调用方按上限拒绝
  *RectY = (DstH - H) / 2u;
}

// 缩放计划：输入窗口类别（Esmart 或 Cluster）、缩放方式（d3dkmdt.h 的 1～4）、源宽高与目标有效区，输出
// 目标矩形、两轴因子、两轴模式、竖向隔行取档位与拒因。规则按 docs/display/hdmi/clone-mode/design.md 的
// "缩放"一节：
//   * IDENTITY 只在尺寸相等时可行；CENTERED 要求源不大于目标（相等时退化为整幅 1:1）；
//   * STRETCHED 取整个有效区；ASPECTRATIOCENTEREDMAX 按源的宽高比取最大偶数矩形居中；
//   * 两轴倍率都不超过窗口类别的上限，源宽不超过 4096；
//   * Esmart 横向缩小时源宽与目标宽都要是偶数；
//   * 竖向源高不小于目标高 2 倍时隔 1 行取、不小于 4 倍时隔 3 行取，因子与竖向模式按取行之后的源高算
//     （照 vop2_setup_scale）。写表的滤波位按拉伸质量选（层 0 的 Esmart 桌面横向放大可到双三次）：每轴不缩放 0x4、
//     放大 0x5、缩小 0x6 由写表函数拼。
// VidPn 的缩放支持位（RkgDispCalcScaleSupport）、提交核对与两个口的窗口写表都用同一个函数判定。
// 拒绝时 *Out 清 0、只留 Result。纯函数，任意 IRQL。
uint32_t
RkgDispCalcScalePlan (uint32_t WinClass, uint32_t Scaling, uint32_t SrcW, uint32_t SrcH,
                      uint32_t DstW, uint32_t DstH, RKG_DISP_SCALE_PLAN *Out)
{
  static const RKG_DISP_SCALE_PLAN Zero = { 0u };
  RKG_DISP_SCALE_PLAN P;
  uint32_t            Limit;
  uint32_t            RectX = 0u;
  uint32_t            RectY = 0u;
  uint32_t            RectW = 0u;
  uint32_t            RectH = 0u;
  uint32_t            SrcHAdj;
  uint32_t            Skip;
  uint32_t            ModeX;
  uint32_t            ModeY;
  uint32_t            Fx;
  uint32_t            Fy;

  if (Out != NULL) {
    *Out = Zero;
  }
  if (Out == NULL || SrcW == 0u || SrcH == 0u || DstW == 0u || DstH == 0u ||
      (WinClass != RKG_DISP_SCALE_WIN_ESMART && WinClass != RKG_DISP_SCALE_WIN_CLUSTER) ||
      Scaling < RKG_DISP_SCALE_IDENTITY || Scaling > RKG_DISP_SCALE_ARCENTEREDMAX) {
    return RKG_DISP_SCALE_REJ_PARAM;
  }
  if (SrcW > RKG_DISP_SCALE_MAX_SRCW) {
    Out->Result = RKG_DISP_SCALE_REJ_SRCW;
    return RKG_DISP_SCALE_REJ_SRCW;             // 源宽超过两类窗口的 4096 上限
  }
  Limit = (WinClass == RKG_DISP_SCALE_WIN_CLUSTER) ? 4u : 8u;
  switch (Scaling) {
    case RKG_DISP_SCALE_IDENTITY:
      if (SrcW != DstW || SrcH != DstH) {
        Out->Result = RKG_DISP_SCALE_REJ_MISMATCH;
        return RKG_DISP_SCALE_REJ_MISMATCH;     // IDENTITY 而尺寸不等：缩放与尺寸不配
      }
      RectW = SrcW;
      RectH = SrcH;
      break;
    case RKG_DISP_SCALE_CENTERED:
      if (SrcW > DstW || SrcH > DstH) {
        Out->Result = RKG_DISP_SCALE_REJ_MISMATCH;
        return RKG_DISP_SCALE_REJ_MISMATCH;     // CENTERED 而源大于目标：缩放与尺寸不配
      }
      RectX = (DstW - SrcW) / 2u;               // 尺寸相等时退化为整幅 1:1
      RectY = (DstH - SrcH) / 2u;
      RectW = SrcW;
      RectH = SrcH;
      break;
    case RKG_DISP_SCALE_STRETCHED:
      if (RkgDispCalcScaleAxisOk(SrcW, DstW, Limit) == 0u ||
          RkgDispCalcScaleAxisOk(SrcH, DstH, Limit) == 0u) {
        Out->Result = RKG_DISP_SCALE_REJ_LIMIT;
        return RKG_DISP_SCALE_REJ_LIMIT;        // 倍率超过窗口类别的上限
      }
      RectW = DstW;
      RectH = DstH;
      break;
    default:                                    // ASPECTRATIOCENTEREDMAX
      RkgDispCalcScaleArcRect(SrcW, SrcH, DstW, DstH, &RectW, &RectH, &RectX, &RectY);
      if (RectW == 0u || RectH == 0u ||
          RkgDispCalcScaleAxisOk(SrcW, RectW, Limit) == 0u ||
          RkgDispCalcScaleAxisOk(SrcH, RectH, Limit) == 0u) {
        Out->Result = RKG_DISP_SCALE_REJ_LIMIT;
        return RKG_DISP_SCALE_REJ_LIMIT;        // 放不下偶数矩形或倍率超过上限
      }
      break;
  }
  // Esmart 横向缩小时源宽与目标宽都要是偶数（Esmart 的硬件要求）
  // [网页: https://raw.githubusercontent.com/rockchip-linux/kernel/develop-5.10/drivers/gpu/drm/rockchip/rockchip_drm_vop2.c（vop2_plane_atomic_check）]。
  if (WinClass == RKG_DISP_SCALE_WIN_ESMART && RectW < SrcW && (((SrcW | RectW) & 1u) != 0u)) {
    Out->Result = RKG_DISP_SCALE_REJ_ODD;
    return RKG_DISP_SCALE_REJ_ODD;
  }
  // 竖向隔行取：源高不小于目标高 4 倍时隔 3 行取、不小于 2 倍时隔 1 行取（档位判断照 vop2_setup_scale 的顺序）。
  // 档位在选档分支里直接记下，不从移位后的高度反推：源高不是 4 的倍数时（例如 1050）SrcH >> 2 乘 4 不等于原值，
  // 反推会把隔 3 行取记成隔 1 行取，因子却按隔 3 行算。参考在选档分支里置 ygt4/ygt2 并右移
  // [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3655-3661 的 vop2_setup_scale]。
  SrcHAdj = SrcH;
  Skip = RKG_DISP_SCALE_SKIP_NONE;
  if ((uint64_t)SrcH >= (uint64_t)RectH * 4u) {
    SrcHAdj = SrcH >> 2;
    Skip = RKG_DISP_SCALE_SKIP_4;
  } else if ((uint64_t)SrcH >= (uint64_t)RectH * 2u) {
    SrcHAdj = SrcH >> 1;
    Skip = RKG_DISP_SCALE_SKIP_2;
  }
  ModeX = (RectW == SrcW) ? RKG_DISP_SCALE_MODE_NONE :
          ((RectW < SrcW) ? RKG_DISP_SCALE_MODE_DOWN : RKG_DISP_SCALE_MODE_UP);
  ModeY = (RectH == SrcHAdj) ? RKG_DISP_SCALE_MODE_NONE :
          ((RectH < SrcHAdj) ? RKG_DISP_SCALE_MODE_DOWN : RKG_DISP_SCALE_MODE_UP);
  Fx = RkgDispCalcScaleFactor(ModeX, SrcW, RectW);
  Fy = RkgDispCalcScaleFactor(ModeY, SrcHAdj, RectH);
  P = Zero;
  P.Result = RKG_DISP_SCALE_OK;
  P.DstX = RectX;
  P.DstY = RectY;
  P.DstW = RectW;
  P.DstH = RectH;
  P.FactorX = Fx;
  P.FactorY = Fy;
  P.ModeX = ModeX;
  P.ModeY = ModeY;
  P.Skip = Skip;
  *Out = P;
  return RKG_DISP_SCALE_OK;
}

// 拒因的固定英文说明（日志与诊断用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcScaleName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_SCALE_OK:
      return "ok";
    case RKG_DISP_SCALE_REJ_PARAM:
      return "bad parameter (null out, a zero size, a bad window class or a bad scaling)";
    case RKG_DISP_SCALE_REJ_LIMIT:
      return "a scale ratio is above the window class limit (esmart 8, cluster 4)";
    case RKG_DISP_SCALE_REJ_SRCW:
      return "the source width is above 4096";
    case RKG_DISP_SCALE_REJ_ODD:
      return "an esmart downscale needs an even source and target width";
    case RKG_DISP_SCALE_REJ_MISMATCH:
      return "the scaling does not match the sizes (identity with different sizes, centered with a larger source)";
    default:
      return "unknown";
  }
}

// 缩放支持位：输入窗口类别与源、目标宽高（0 表示没 pin），输出 D3DKMDT_VIDPN_PRESENT_PATH_SCALING_SUPPORT
// 五位的取值（位型见 RKG_DISP_SCALE_SUP_*）。每种缩放都经 RkgDispCalcScalePlan 判可行，与提交核对同一函数；
// 窗口类别 NONE 例外：只按同尺寸的 Identity 报一位，与 RkgDispCalcPathScale 的 NONE 分支与提交核对同一口径。
// 源或目标为 0（不知道是哪一条）时按本驱动能做的四种报（CUSTOM 不做，恒不报）。VidPn 枚举不直接用这个口径：
// 没 pin 的一侧由 RkgDispCalcScaleSupportSets 按模式表逐对求并
// [SDK: d3dkmdt.h D3DKMDT_VIDPN_PRESENT_PATH_SCALING_SUPPORT、D3DKMDT_VIDPN_PRESENT_PATH_TRANSFORMATION]。纯函数，任意 IRQL。
// SameArMax 为 0 时按两侧都已 pin 的一对报（宽高比相同、尺寸不同不报 AspectRatioCenteredMax）；为 1 时这一对只是
// 没 pin 的模式集里的一种组合，仍然报做得到的 AspectRatioCenteredMax（见 RkgDispCalcScaleSupportSets）。
static uint32_t
RkgDispCalcScaleSupportPair (uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, uint32_t DstW, uint32_t DstH,
                             uint32_t SameArMax);

uint32_t
RkgDispCalcScaleSupport (uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, uint32_t DstW, uint32_t DstH)
{
  return RkgDispCalcScaleSupportPair(WinClass, SrcW, SrcH, DstW, DstH, 0u);
}

static uint32_t
RkgDispCalcScaleSupportPair (uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, uint32_t DstW, uint32_t DstH,
                             uint32_t SameArMax)
{
  RKG_DISP_SCALE_PLAN P;
  uint32_t            Bits = 0u;
  uint32_t            Unequal;

  if (SrcW == 0u || SrcH == 0u || DstW == 0u || DstH == 0u) {
    return RKG_DISP_SCALE_SUP_IDENTITY | RKG_DISP_SCALE_SUP_CENTERED |
           RKG_DISP_SCALE_SUP_STRETCHED | RKG_DISP_SCALE_SUP_ARCENTEREDMAX;
  }
  if (WinClass == RKG_DISP_SCALE_WIN_NONE) {
    // 窗口类别 NONE（第一个口开关为 0 时的目标 0）：只报同尺寸的 Identity，与 RkgDispCalcPathScale 的 NONE 分支同一口径
    return (SrcW == DstW && SrcH == DstH) ? RKG_DISP_SCALE_SUP_IDENTITY : 0u;
  }
  Unequal = (SrcW != DstW || SrcH != DstH) ? 1u : 0u;
  if (RkgDispCalcScalePlan(WinClass, RKG_DISP_SCALE_IDENTITY, SrcW, SrcH, DstW, DstH, &P) == RKG_DISP_SCALE_OK) {
    Bits |= RKG_DISP_SCALE_SUP_IDENTITY;
  }
  if (Unequal != 0u &&
      RkgDispCalcScalePlan(WinClass, RKG_DISP_SCALE_CENTERED, SrcW, SrcH, DstW, DstH, &P) == RKG_DISP_SCALE_OK) {
    Bits |= RKG_DISP_SCALE_SUP_CENTERED;
  }
  if (Unequal != 0u &&
      RkgDispCalcScalePlan(WinClass, RKG_DISP_SCALE_STRETCHED, SrcW, SrcH, DstW, DstH, &P) == RKG_DISP_SCALE_OK) {
    Bits |= RKG_DISP_SCALE_SUP_STRETCHED;
  }
  // 宽高比相同、尺寸不同时只报 Stretched 与 Centered：当前 pin 住的目标模式与源模式宽高比相同而尺寸不同时，
  // 显示微端口驱动应只设置 Stretched 与 Centered 两个成员
  // [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/using-aspect-ratio-and-custom-scaling-modes.md:43]
  // 宽高比按交叉相乘精确比较。
  if (Unequal != 0u && (SameArMax != 0u || (uint64_t)SrcW * DstH != (uint64_t)SrcH * DstW) &&
      RkgDispCalcScalePlan(WinClass, RKG_DISP_SCALE_ARCENTEREDMAX, SrcW, SrcH, DstW, DstH, &P) == RKG_DISP_SCALE_OK) {
    Bits |= RKG_DISP_SCALE_SUP_ARCENTEREDMAX;
  }
  return Bits;
}

// 路径缩放是否已 pin（1～4 返回 1；0、254、255 是未定，返回 0）。
// 路径的缩放是否已 pin：IDENTITY、CENTERED、STRETCHED、ASPECTRATIOCENTEREDMAX 四个值是已 pin；UNINITIALIZED（0）、
// UNPINNED（254）、NOTSPECIFIED（255）是未定，由驱动按尺寸选 [SDK: d3dkmdt.h D3DKMDT_VIDPN_PRESENT_PATH_SCALING]。其余取值在路径字段核对
// （RkgDispCalcPathFieldCheck）里已经拒绝。与 RkgDispCalcRotationPinned 同一口径。
uint32_t
RkgDispCalcScalingPinned (uint32_t Scaling)
{
  return (Scaling >= RKG_DISP_SCALE_IDENTITY && Scaling <= RKG_DISP_SCALE_ARCENTEREDMAX) ? 1u : 0u;
}

// 一条路径上缩放的解析：给出实际执行的缩放（*Use）与计划（*Plan），返回 RKG_DISP_SCALE_OK 或拒因 RKG_DISP_SCALE_REJ_*。
// - 已 pin（1～4）：只按 pin 住的那一种判，IDENTITY 要求两侧尺寸相等 [SDK: d3dkmdt.h D3DKMDT_VPPS_IDENTITY]。
// - 未定（0、254、255）：同尺寸取 IDENTITY；尺寸不同时依次试 ASPECTRATIOCENTEREDMAX、STRETCHED、CENTERED，取第一种
//   可行的；都不可行时回 ASPECTRATIOCENTEREDMAX 的拒因。
// - 窗口类别 NONE（第一个口开关为 0 时的目标 0，不经缩放器）：只接受同尺寸的 IDENTITY（已 pin 为 IDENTITY 或未定），
//   计划字段与 RkgDispCalcScalePlan 的 IDENTITY 分支逐项相同。
// 这是枚举（模式集过滤与缩放支持位）、IsSupportedVidPn 与提交共用的唯一判据。拒绝时 *Plan 只留 Result。
static uint32_t
RkgDispCalcPathScaleResolve (uint32_t Scaling, uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, uint32_t DstW,
                             uint32_t DstH, RKG_DISP_SCALE_PLAN *Plan, uint32_t *Use)
{
  static const uint32_t Order[3] = { RKG_DISP_SCALE_ARCENTEREDMAX, RKG_DISP_SCALE_STRETCHED, RKG_DISP_SCALE_CENTERED };
  RKG_DISP_SCALE_PLAN   Zero = { 0u };
  RKG_DISP_SCALE_PLAN   P;
  uint32_t              Pinned = RkgDispCalcScalingPinned(Scaling);
  uint32_t              Same = (SrcW == DstW && SrcH == DstH) ? 1u : 0u;
  uint32_t              First = RKG_DISP_SCALE_OK;
  uint32_t              R;
  uint32_t              i;

  *Plan = Zero;
  *Use = 0u;
  if (SrcW == 0u || SrcH == 0u || DstW == 0u || DstH == 0u ||
      (Pinned == 0u && Scaling != 0u && Scaling != 254u && Scaling != 255u)) {
    Plan->Result = RKG_DISP_SCALE_REJ_PARAM;
    return RKG_DISP_SCALE_REJ_PARAM;
  }
  if (WinClass == RKG_DISP_SCALE_WIN_NONE) {
    if (Pinned != 0u && Scaling != RKG_DISP_SCALE_IDENTITY) {
      Plan->Result = RKG_DISP_SCALE_REJ_PARAM;       // 不经缩放器的路径只做 IDENTITY
      return RKG_DISP_SCALE_REJ_PARAM;
    }
    if (Same == 0u) {
      Plan->Result = RKG_DISP_SCALE_REJ_MISMATCH;
      return RKG_DISP_SCALE_REJ_MISMATCH;
    }
    Plan->Result = RKG_DISP_SCALE_OK;
    Plan->DstW = SrcW;
    Plan->DstH = SrcH;
    Plan->ModeX = RKG_DISP_SCALE_MODE_NONE;
    Plan->ModeY = RKG_DISP_SCALE_MODE_NONE;
    Plan->Skip = RKG_DISP_SCALE_SKIP_NONE;
    *Use = RKG_DISP_SCALE_IDENTITY;
    return RKG_DISP_SCALE_OK;
  }
  if (Pinned != 0u || Same != 0u) {
    uint32_t Want = (Pinned != 0u) ? Scaling : RKG_DISP_SCALE_IDENTITY;

    R = RkgDispCalcScalePlan(WinClass, Want, SrcW, SrcH, DstW, DstH, &P);
    if (R != RKG_DISP_SCALE_OK) {
      Plan->Result = R;
      return R;
    }
    *Plan = P;
    *Use = Want;
    return RKG_DISP_SCALE_OK;
  }
  for (i = 0u; i < 3u; i++) {
    R = RkgDispCalcScalePlan(WinClass, Order[i], SrcW, SrcH, DstW, DstH, &P);
    if (R == RKG_DISP_SCALE_OK) {
      *Plan = P;
      *Use = Order[i];
      return RKG_DISP_SCALE_OK;
    }
    if (i == 0u) {
      First = R;
    }
  }
  Plan->Result = First;
  return First;
}

// 一条路径上一对（源，目标）尺寸在窗口类别与路径缩放约束下是否可行，返回 RKG_DISP_SCALE_OK 或拒因：缩放已 pin 时只按
// 那一种判（IDENTITY 要求尺寸相等）；未定时同尺寸按 IDENTITY，不同尺寸任一种非 IDENTITY 可行即可；窗口类别 NONE
// 只接受同尺寸。枚举、IsSupportedVidPn 与提交共用这一判据。
// 一条路径上一对（源尺寸，目标尺寸）在这条路径的窗口类别与缩放约束下是否可行，返回 RKG_DISP_SCALE_OK 或拒因。
// 规则见 RkgDispCalcPathScaleResolve。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPathPairOk (uint32_t WinClass, uint32_t Scaling, uint32_t SrcW, uint32_t SrcH, uint32_t DstW, uint32_t DstH)
{
  RKG_DISP_SCALE_PLAN P;
  uint32_t            Use;

  return RkgDispCalcPathScaleResolve(Scaling, WinClass, SrcW, SrcH, DstW, DstH, &P, &Use);
}

// 路径一侧的一个尺寸对另一侧是否可行（IsSource 非 0：W、H 是源）。另一侧已 pin（PinW、PinH 非 0）时只核那一条，
// 否则对另一侧的表核对、有一条可行即可。返回 RKG_DISP_SCALE_OK 或最后一次的拒因（没有可核对的模式时回 PARAM）。
// 路径一侧的一个尺寸（W、H）对另一侧是否可行。IsSource 非 0 时（W、H）是源尺寸、另一侧是目标，否则反过来。另一侧
// 已 pin（PinW、PinH 非 0）时只对 pin 住的那一条核对；没 pin 时对另一侧报给系统的整张表核对，有一条可行即可。
// 可行返回 RKG_DISP_SCALE_OK；不可行回最后一次核对的拒因（另一侧没有可核对的模式时回 PARAM）。
uint32_t
RkgDispCalcPathSideFits (uint32_t WinClass, uint32_t Scaling, uint32_t IsSource, uint32_t W, uint32_t H,
                         const RKG_DISP_MODE_DESC *Other, uint32_t OtherCount, uint32_t PinW, uint32_t PinH)
{
  uint32_t Pinned = (PinW != 0u && PinH != 0u) ? 1u : 0u;
  uint32_t N = (Pinned != 0u) ? 1u : ((Other != NULL) ? OtherCount : 0u);
  uint32_t Result = RKG_DISP_SCALE_REJ_PARAM;
  uint32_t j;

  for (j = 0u; j < N; j++) {
    uint32_t Ow = (Pinned != 0u) ? PinW : Other[j].Width;
    uint32_t Oh = (Pinned != 0u) ? PinH : Other[j].Height;

    if (Ow == 0u || Oh == 0u) {
      continue;
    }
    Result = (IsSource != 0u) ? RkgDispCalcPathPairOk(WinClass, Scaling, W, H, Ow, Oh)
                              : RkgDispCalcPathPairOk(WinClass, Scaling, Ow, Oh, W, H);
    if (Result == RKG_DISP_SCALE_OK) {
      return RKG_DISP_SCALE_OK;
    }
  }
  return Result;
}

// 按 RkgDispCalcPathSideFits 过滤一侧的模式表：可行条目按原顺序写进 Out（最多 Max 条），原下标写进 KeepIdx（可空）。
// 回写进的条数。
// 按路径约束过滤一侧的模式表：In 的每一条经 RkgDispCalcPathSideFits 对另一侧核对，可行的按原顺序写进 Out，
// 原下标写进 KeepIdx（可空；调用方据此同步搬与模式表对齐的 EDID 时序）。Out 最多写 Max 条，回写进的条数。
// 这是协同模式枚举对"没 pin 的模式集取与约束同时成立的最大集合"一条的实现
// [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:46、:88]。
// 纯函数，任意 IRQL。
uint32_t
RkgDispCalcPathFilter (uint32_t WinClass, uint32_t Scaling, uint32_t IsSource, const RKG_DISP_MODE_DESC *In,
                       uint32_t Count, const RKG_DISP_MODE_DESC *Other, uint32_t OtherCount, uint32_t PinW,
                       uint32_t PinH, RKG_DISP_MODE_DESC *Out, uint32_t *KeepIdx, uint32_t Max)
{
  uint32_t n = 0u;
  uint32_t i;

  if (In == NULL || Out == NULL) {
    return 0u;
  }
  for (i = 0u; i < Count && n < Max; i++) {
    if (In[i].Width == 0u || In[i].Height == 0u) {
      continue;
    }
    if (RkgDispCalcPathSideFits(WinClass, Scaling, IsSource, In[i].Width, In[i].Height, Other, OtherCount, PinW,
                                PinH) != RKG_DISP_SCALE_OK) {
      continue;
    }
    Out[n] = In[i];
    if (KeepIdx != NULL) {
      KeepIdx[n] = i;
    }
    n++;
  }
  return n;
}

// 一条路径的缩放支持位按"当前已 pin 的模式"算：pin 住的一侧（宽高非 0）只取那一条，没 pin 的一侧取它的模式表，
// 各对（源，目标）的支持位取并。VidPn 枚举填 ScalingSupport 用它。
// 一条路径的缩放支持位按"当前已 pin 的模式"算，这是 ScalingSupport 字段的定义（"Scaling support given the
// currently pinned modes" [SDK: d3dkmdt.h D3DKMDT_VIDPN_PRESENT_PATH_TRANSFORMATION]）。源或目标已 pin（宽高非 0）时那一侧只取 pin 住的一条；没 pin 时
// 取那一侧报给系统的模式表，每一对（源，目标）按 RkgDispCalcScaleSupport 求支持位，结果取并：模式集里有可行组合的
// 缩放都报，两侧都 pin 住时只报这一对可行的那几种（同宽高只有 Identity，不同宽高只有非 Identity 的几种）。
// 不能拿某一条没 pin 的模式代替整张表：系统给源列模式时，源与目标同宽高要求路径报 Identity，不同宽高要求报任一种
// 非 Identity 的缩放（dxgkrnl 的 OBTAIN_MODES_ON_SOURCE），代替的那一对之外的组合会被系统当成不可用。
// 没 pin 的一侧没有表时不知道模式集里有什么，按 RkgDispCalcScaleSupport 的未定口径四种都报。窗口类别 NONE（第一个口
// 开关为 0 时的目标 0）只报 Identity，与提交核对同一口径。纯函数，任意 IRQL。
uint32_t
RkgDispCalcScaleSupportSets (uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, const RKG_DISP_MODE_DESC *Src,
                             uint32_t SrcCount, uint32_t DstW, uint32_t DstH, const RKG_DISP_MODE_DESC *Dst,
                             uint32_t DstCount)
{
  const uint32_t All = RKG_DISP_SCALE_SUP_IDENTITY | RKG_DISP_SCALE_SUP_CENTERED | RKG_DISP_SCALE_SUP_STRETCHED |
                       RKG_DISP_SCALE_SUP_ARCENTEREDMAX;
  uint32_t       SrcPinned = (SrcW != 0u && SrcH != 0u) ? 1u : 0u;
  uint32_t       DstPinned = (DstW != 0u && DstH != 0u) ? 1u : 0u;
  uint32_t       NS;
  uint32_t       ND;
  uint32_t       Bits = 0u;
  uint32_t       i;
  uint32_t       j;

  if (WinClass == RKG_DISP_SCALE_WIN_NONE) {
    return RKG_DISP_SCALE_SUP_IDENTITY;
  }
  NS = (SrcPinned != 0u) ? 1u : ((Src != NULL) ? SrcCount : 0u);
  ND = (DstPinned != 0u) ? 1u : ((Dst != NULL) ? DstCount : 0u);
  if (NS == 0u || ND == 0u) {
    return All;
  }
  for (i = 0u; i < NS && Bits != All; i++) {
    uint32_t Sw = (SrcPinned != 0u) ? SrcW : Src[i].Width;
    uint32_t Sh = (SrcPinned != 0u) ? SrcH : Src[i].Height;

    if (Sw == 0u || Sh == 0u) {
      continue;
    }
    for (j = 0u; j < ND && Bits != All; j++) {
      uint32_t Dw = (DstPinned != 0u) ? DstW : Dst[j].Width;
      uint32_t Dh = (DstPinned != 0u) ? DstH : Dst[j].Height;

      if (Dw == 0u || Dh == 0u) {
        continue;
      }
      // 两侧都 pin 住时按这一对报（宽高比相同、尺寸不同只报 Stretched 与 Centered）。WDK 原文这样要求，并写明 DMM
      // 会清掉这时的 AspectRatioCenteredMax [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/using-aspect-ratio-and-custom-scaling-modes.md:43]；
      // 开发板上 DMM 没有清（报 0x0e 时 Pixio 的 1920×1080 → 3840×2160 一对被 pin 成缩放 4），所以驱动自己按原文报。
      // 有一侧没 pin 时这一对只是模式集里的一种组合，原文针对"当前 pin 住的源与目标模式"，照旧求并：两个口原生分辨率
      // 的源 pin 住、目标没 pin 时的回答因此保持不变。
      Bits |= RkgDispCalcScaleSupportPair(WinClass, Sw, Sh, Dw, Dh, (SrcPinned != 0u && DstPinned != 0u) ? 0u : 1u);
    }
  }
  return Bits;
}

// 一张模式表逐维的最大宽与最大高（两维分开取）；表为空或条目宽高都是 0 时两个都返回 0。
static void
RkgDispCalcTableLargest (const RKG_DISP_MODE_DESC *Table, uint32_t Count, uint32_t *W, uint32_t *H)
{
  uint32_t i;

  *W = 0u;
  *H = 0u;
  for (i = 0u; Table != NULL && i < Count; i++) {
    if (Table[i].Width == 0u || Table[i].Height == 0u) {
      continue;
    }
    if (Table[i].Width > *W) {
      *W = Table[i].Width;
    }
    if (Table[i].Height > *H) {
      *H = Table[i].Height;
    }
  }
}

// 复制源尺寸的共同上限：每个目标取自己模式表里的最大宽与最大高（两维分开取最大），两个目标再逐维取小。模式表为空
// （没有显示器）的目标不参与；两张表都空时返回 0，*W、*H 写 0。出参可空。系统给复制源选源模式时按同一算式限住源尺寸，
// 只是每台显示器取的是它的监视器源模式集（含本驱动按这张表推荐的模式），所以按模式表算出的上限不大于系统的上限。
// 复制源尺寸的共同上限。依据是 dxgkrnl 的选源逻辑（BmlPreparePathOrderAndVidPn、BmlFunctionalizeVidPn，反汇编；见复制
// 模式 design.md 的"复制源的共同上限"）：SetDisplayConfig 与设置页提交复制时，系统按复制组每条路径显示器的监视器源模式
// 取最大宽与最大高，组内逐维取小，源模式集里宽或高超过它的源模式一律不选。纯函数，任意 IRQL。
uint32_t
RkgDispCalcCloneSrcBound (const RKG_DISP_MODE_DESC *T0, uint32_t N0, const RKG_DISP_MODE_DESC *T1, uint32_t N1,
                          uint32_t *W, uint32_t *H)
{
  uint32_t W0;
  uint32_t H0;
  uint32_t W1;
  uint32_t H1;
  uint32_t Bw;
  uint32_t Bh;

  RkgDispCalcTableLargest(T0, N0, &W0, &H0);
  RkgDispCalcTableLargest(T1, N1, &W1, &H1);
  if (W0 == 0u) {                                // 没有表的目标不参与
    Bw = W1;
    Bh = H1;
  } else if (W1 == 0u) {
    Bw = W0;
    Bh = H0;
  } else {
    Bw = (W0 < W1) ? W0 : W1;
    Bh = (H0 < H1) ? H0 : H1;
  }
  if (W != NULL) {
    *W = Bw;
  }
  if (H != NULL) {
    *H = Bh;
  }
  return (Bw != 0u && Bh != 0u) ? 1u : 0u;
}

// 复制源的源模式集：两张目标模式表的并集里不超过共同上限（RkgDispCalcCloneSrcBound）、且对两个目标都可行的尺寸。
// 每条路径按 RkgDispCalcPathSideFits 核对：目标已 pin 时按 pin 住的有效区，没 pin 时按该目标的整张表。
// WinClass0/WinClass1 是目标 0/1 所在口的桌面窗口类别，Scaling0/Scaling1 是两条路径的缩放原值。同宽高只收一条，
// 1920×1080 排第一；Out 最多写 Max 条，回条数。没收的尺寸写进 Drop（最多 DropMax 条），总数回 *DropCount（都可空）。
// 复制源的源模式集：两张目标模式表的并集里不超过共同上限、且对两个目标都可行的那些尺寸（候选先取目标 0 的表、再取
// 目标 1 的表，同宽高只核对第一次出现的那条）。
// - 共同上限按 RkgDispCalcCloneSrcBound：系统提交复制时不选宽或高超过它的源模式，这样的尺寸列进源模式集，设置页就会
//   出现选了必失败的分辨率（系统列模式的流程不按这条筛）。没收时拒因是 RKG_DISP_CLONE_REJ_LARGER，目标号写限住超出
//   那一维的目标（宽、高都超时取宽）。
// - 可行按 RkgDispCalcPathSideFits，对两条路径各核一次（各自的窗口类别与路径缩放 Scaling0、Scaling1）：目标已 pin 时
//   只对 pin 住的有效区，没 pin 时对整张表。目标已 pin 时按 pin 住的模式收窄：源模式集只列与已 pin 的目标模式能同时用的
//   尺寸，这是系统对协同模式集的要求
//   [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/enumerating-cofunctional-vidpn-source-and-target-modes.md:46]。
// 收进来的条目里有 1920×1080 时挪到第一条：桌面优先取两台显示器都支持的分辨率。没收的尺寸按出现顺序写进 Drop，写满
// DropMax 条后只计数。纯函数，任意 IRQL。
uint32_t
RkgDispCalcCloneSrcModesPinned (const RKG_DISP_MODE_DESC *T0, uint32_t N0, const RKG_DISP_MODE_DESC *T1, uint32_t N1,
                                uint32_t WinClass0, uint32_t WinClass1, uint32_t Scaling0, uint32_t Scaling1,
                                uint32_t Pin0W, uint32_t Pin0H, uint32_t Pin1W, uint32_t Pin1H, RKG_DISP_MODE_DESC *Out,
                                uint32_t Max, RKG_DISP_CLONE_SRC_DROP *Drop, uint32_t DropMax, uint32_t *DropCount)
{
  uint32_t C0 = (T0 != NULL) ? N0 : 0u;
  uint32_t C1 = (T1 != NULL) ? N1 : 0u;
  uint32_t n = 0u;
  uint32_t nd = 0u;
  uint32_t BoundW = 0u;
  uint32_t BoundH = 0u;
  uint32_t W0;                                   // 目标 0 表的最大宽、高：判断超出的那一维是哪个目标限住的
  uint32_t H0;
  uint32_t i;
  uint32_t j;

  if (DropCount != NULL) {
    *DropCount = 0u;
  }
  if (Out == NULL || Max == 0u) {
    return 0u;
  }
  (void)RkgDispCalcCloneSrcBound(T0, C0, T1, C1, &BoundW, &BoundH);
  RkgDispCalcTableLargest(T0, C0, &W0, &H0);
  for (i = 0u; i < C0 + C1; i++) {
    const RKG_DISP_MODE_DESC *M = NULL;
    uint32_t                 R0;
    uint32_t                 R1 = RKG_DISP_SCALE_OK;

    if (i < C0) {
      if (T0 != NULL) {
        M = &T0[i];
      }
    } else if (T1 != NULL) {
      M = &T1[i - C0];
    }
    if (M == NULL || M->Width == 0u || M->Height == 0u) {
      continue;
    }
    for (j = 0u; j < i; j++) {                   // 同宽高只核对第一次出现的那条（可行与否只取决于宽高）
      const RKG_DISP_MODE_DESC *P = NULL;

      if (j < C0) {
        if (T0 != NULL) {
          P = &T0[j];
        }
      } else if (T1 != NULL) {
        P = &T1[j - C0];
      }
      if (P == NULL) {
        continue;
      }
      if (P->Width == M->Width && P->Height == M->Height) {
        break;
      }
    }
    if (j < i) {
      continue;
    }
    if (BoundW != 0u && (M->Width > BoundW || M->Height > BoundH)) {
      // 超过共同上限：限住超出那一维的目标（目标 0 的那一维等于上限时是目标 0，否则是目标 1）。
      uint32_t Lim = (M->Width > BoundW) ? ((W0 == BoundW) ? 0u : 1u) : ((H0 == BoundH) ? 0u : 1u);

      if (Drop != NULL && nd < DropMax) {
        Drop[nd].Width = M->Width;
        Drop[nd].Height = M->Height;
        Drop[nd].Target = Lim;
        Drop[nd].PinW = (Lim == 0u) ? Pin0W : Pin1W;
        Drop[nd].PinH = (Lim == 0u) ? Pin0H : Pin1H;
        Drop[nd].Result = RKG_DISP_CLONE_REJ_LARGER;
      }
      nd++;
      continue;
    }
    R0 = RkgDispCalcPathSideFits(WinClass0, Scaling0, 1u, M->Width, M->Height, T0, C0, Pin0W, Pin0H);
    if (R0 == RKG_DISP_SCALE_OK) {
      R1 = RkgDispCalcPathSideFits(WinClass1, Scaling1, 1u, M->Width, M->Height, T1, C1, Pin1W, Pin1H);
    }
    if (R0 == RKG_DISP_SCALE_OK && R1 == RKG_DISP_SCALE_OK) {
      if (n < Max) {
        Out[n] = *M;
        n++;
      }
      continue;
    }
    if (Drop != NULL && nd < DropMax) {
      Drop[nd].Width = M->Width;
      Drop[nd].Height = M->Height;
      Drop[nd].Target = (R0 != RKG_DISP_SCALE_OK) ? 0u : 1u;
      Drop[nd].PinW = (R0 != RKG_DISP_SCALE_OK) ? Pin0W : Pin1W;
      Drop[nd].PinH = (R0 != RKG_DISP_SCALE_OK) ? Pin0H : Pin1H;
      Drop[nd].Result = (R0 != RKG_DISP_SCALE_OK) ? R0 : R1;
    }
    nd++;
  }
  for (j = 1u; j < n; j++) {
    if (Out[j].Width == 1920u && Out[j].Height == 1080u) {
      RKG_DISP_MODE_DESC T = Out[0];

      Out[0] = Out[j];
      Out[j] = T;
      break;
    }
  }
  if (DropCount != NULL) {
    *DropCount = nd;
  }
  return n;
}

// 窗口编号（dispout_regs.h 的 RKG_DISP_WIN_*）对应的缩放窗口类别；不是桌面窗口时返回 0。
// 窗口编号对应的缩放窗口类别。桌面窗口只有 ESMART0/2、CLUSTER1/2 四种，其余（光标 ESMART3 等）不是桌面窗口，返回 0。
uint32_t
RkgDispCalcScaleWinClass (uint32_t Window)
{
  switch (Window) {
    case RKG_DISP_WIN_ESMART0:
    case RKG_DISP_WIN_ESMART2:
      return RKG_DISP_SCALE_WIN_ESMART;
    case RKG_DISP_WIN_CLUSTER1:
    case RKG_DISP_WIN_CLUSTER2:
      return RKG_DISP_SCALE_WIN_CLUSTER;
    default:
      return 0u;
  }
}

// 路径缩放的解析与核对，规则见 RkgDispCalcPathScaleResolve（与枚举、IsSupportedVidPn 同一判据）。回
// RKG_DISP_PATH_SCALE_OK，参数不全（尺寸为 0、窗口类别或缩放取值不认识）回 PARAM，缩放对这对尺寸不可行回 PLAN、
// 拒因在 Plan->Result。IDENTITY 而尺寸不等按不可行拒绝，不替换为别的缩放执行 [SDK: d3dkmdt.h D3DKMDT_VPPS_IDENTITY]。
// *UseScaling 回实际执行的缩放（未定时由驱动选的那一种）。Plan、UseScaling 可空。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPathScale (uint32_t Scaling, uint32_t WinClass, uint32_t SrcW, uint32_t SrcH, uint32_t DstW,
                      uint32_t DstH, RKG_DISP_SCALE_PLAN *Plan, uint32_t *UseScaling)
{
  RKG_DISP_SCALE_PLAN P;
  uint32_t            Use;
  uint32_t            R;

  R = RkgDispCalcPathScaleResolve(Scaling, WinClass, SrcW, SrcH, DstW, DstH, &P, &Use);
  if (Plan != NULL) {
    *Plan = P;
  }
  if (UseScaling != NULL) {
    *UseScaling = Use;
  }
  if (R == RKG_DISP_SCALE_OK) {
    return RKG_DISP_PATH_SCALE_OK;
  }
  return (R == RKG_DISP_SCALE_REJ_PARAM) ? RKG_DISP_PATH_SCALE_PARAM : RKG_DISP_PATH_SCALE_PLAN;
}

// 路径缩放结果的固定英文说明（日志用）。不认识的值返回 "unknown"。
// 路径缩放结果的固定英文说明（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcPathScaleName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_PATH_SCALE_OK:
      return "ok";
    case RKG_DISP_PATH_SCALE_PLAN:
      return "the scale plan rejected it";
    case RKG_DISP_PATH_SCALE_PARAM:
      return "bad scaling, window class or size";
    default:
      return "unknown";
  }
}

// 1:1 的窗口几何：目标矩形 (0, 0, 源宽, 源高)、因子 0、模式 NONE、不隔行取——缩放计划字段与
// RkgDispCalcScalePlan(WinClass, IDENTITY, W, H, W, H, …) 的产出逐项相同。现有调用点（扩展与单路径的
// 桌面窗口、光标）都用它，行为与改动前逐笔相同。纯函数，任意 IRQL。
void
RkgDispCalcGeomIdentity (uint32_t SrcW, uint32_t SrcH, uint32_t Pitch, RKG_DISP_WIN_GEOM *Geom)
{
  if (Geom == NULL) {
    return;
  }
  Geom->SrcW = SrcW;
  Geom->SrcH = SrcH;
  Geom->Pitch = Pitch;
  Geom->DstW = SrcW;
  Geom->DstH = SrcH;
  Geom->Plan.Result = RKG_DISP_SCALE_OK;
  Geom->Plan.DstX = 0u;
  Geom->Plan.DstY = 0u;
  Geom->Plan.DstW = SrcW;
  Geom->Plan.DstH = SrcH;
  Geom->Plan.FactorX = 0u;
  Geom->Plan.FactorY = 0u;
  Geom->Plan.ModeX = RKG_DISP_SCALE_MODE_NONE;
  Geom->Plan.ModeY = RKG_DISP_SCALE_MODE_NONE;
  Geom->Plan.Skip = RKG_DISP_SCALE_SKIP_NONE;
}

// 第一个口按窗口几何重算一条路径的窗口几何。目标有效区取生效模式的宽高；缩放按 RkgDispCalcPathScale 解析
// （未定按尺寸选，规划失败时返回 0）。源宽高与行距来自提交模式或窗口记录，
// 两者相等且缩放为 Identity 时与 RkgDispCalcGeomIdentity 逐字段相同。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0Geom (uint32_t WinClass, uint32_t Scaling, uint32_t SrcW, uint32_t SrcH, uint32_t Pitch,
                      uint32_t DstW, uint32_t DstH, RKG_DISP_WIN_GEOM *Geom)
{
  RKG_DISP_SCALE_PLAN Plan;
  uint32_t            Use = 0u;

  if (Geom == NULL) {
    return 0u;
  }
  if (SrcW != 0u && SrcH != 0u && DstW != 0u && DstH != 0u &&
      RkgDispCalcPathScale(Scaling, WinClass, SrcW, SrcH, DstW, DstH, &Plan, &Use) == RKG_DISP_PATH_SCALE_OK) {
    Geom->SrcW = SrcW;
    Geom->SrcH = SrcH;
    Geom->Pitch = Pitch;
    Geom->DstW = DstW;
    Geom->DstH = DstH;
    Geom->Plan = Plan;
    return 1u;
  }
  if (SrcW == DstW && SrcH == DstH) {
    RkgDispCalcGeomIdentity(SrcW, SrcH, Pitch, Geom);
    return 1u;
  }
  {
    RKG_DISP_WIN_GEOM Zero = { 0u };

    *Geom = Zero;
  }
  return 0u;
}

// 一份已算好的窗口几何能不能原样交给 WinClass 类窗口扫：按这份几何的源宽高与目标矩形宽高、以 STRETCHED 重算一次
// 缩放计划，结果可行且目标矩形、两轴因子、两轴模式与隔行取档位都与 Geom->Plan 相同时返回 RKG_DISP_SCALE_OK；不可行时
// 回 RkgDispCalcScalePlan 的拒因，可行而计划不同时返回 RKG_DISP_SCALE_REJ_MISMATCH。用途：第一个口的几何在换模式第 0 步
// 按当时桌面记录的窗口类别（ESMART2，Esmart 倍率上限 8）算好，第 6 步要把记录换到 CLUSTER2（Cluster 上限 4）之前，
// 用它核对这份计划在 Cluster 窗口上也成立。计划的数值只由源宽高与目标矩形决定，窗口类别只决定收不收（倍率上限、
// Esmart 横向缩小要偶数宽），所以核对矩形即可，不必知道路径的缩放方式。Geom 为空或其计划不是 OK 时回
// RKG_DISP_SCALE_REJ_PARAM。纯函数，任意 IRQL。
uint32_t
RkgDispCalcScaleGeomFits (uint32_t WinClass, const RKG_DISP_WIN_GEOM *Geom)
{
  RKG_DISP_SCALE_PLAN P;
  uint32_t            Res;

  if (Geom == NULL || Geom->Plan.Result != RKG_DISP_SCALE_OK) {
    return RKG_DISP_SCALE_REJ_PARAM;
  }
  Res = RkgDispCalcScalePlan(WinClass, RKG_DISP_SCALE_STRETCHED, Geom->SrcW, Geom->SrcH, Geom->Plan.DstW,
                             Geom->Plan.DstH, &P);
  if (Res != RKG_DISP_SCALE_OK) {
    return Res;
  }
  if (P.DstW != Geom->Plan.DstW || P.DstH != Geom->Plan.DstH || P.FactorX != Geom->Plan.FactorX ||
      P.FactorY != Geom->Plan.FactorY || P.ModeX != Geom->Plan.ModeX || P.ModeY != Geom->Plan.ModeY ||
      P.Skip != Geom->Plan.Skip) {
    return RKG_DISP_SCALE_REJ_MISMATCH;
  }
  return RKG_DISP_SCALE_OK;
}

// 第一个口的三种动作：生效时序与窗口几何都相同（一笔不写）、时序相同而窗口几何不同（只做第 6 步）、
// 时序不同（做六步）。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0ChangeKind (uint32_t TimingSame, uint32_t WindowSame)
{
  if (TimingSame == 0u) {
    return RKG_DISP_P0CHG_MODE;
  }
  return (WindowSame != 0u) ? RKG_DISP_P0CHG_NONE : RKG_DISP_P0CHG_LAYER;
}

// 两份窗口几何逐字段相同返回 1（源宽高、行距、有效区与缩放计划的全部字段）。任一为 NULL 返回 0。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0GeomSame (const RKG_DISP_WIN_GEOM *A, const RKG_DISP_WIN_GEOM *B)
{
  if (A == NULL || B == NULL) {
    return 0u;
  }
  return (A->SrcW == B->SrcW && A->SrcH == B->SrcH && A->Pitch == B->Pitch && A->DstW == B->DstW &&
          A->DstH == B->DstH && A->Plan.Result == B->Plan.Result && A->Plan.DstX == B->Plan.DstX &&
          A->Plan.DstY == B->Plan.DstY && A->Plan.DstW == B->Plan.DstW && A->Plan.DstH == B->Plan.DstH &&
          A->Plan.FactorX == B->Plan.FactorX && A->Plan.FactorY == B->Plan.FactorY &&
          A->Plan.ModeX == B->Plan.ModeX && A->Plan.ModeY == B->Plan.ModeY && A->Plan.Skip == B->Plan.Skip)
             ? 1u
             : 0u;
}

// 第一个口一次提交的动作（RKG_DISP_P0CHG_*）与原因（RKG_DISP_P0CHG_WHY_*，Why 可为 NULL）。判定次序：
//   1. 生效时序不同（TimingSame = 0，调用方按像素时钟、时序各值与线路格式比较）：做六步。
//   2. 源号变了：只重写桌面窗口。桌面窗口的扫描地址、行距、格式与 AFBC 位由翻页按为这个口提供像素的源的主表面写，
//      待写描述带的是那个源的提交号（提交号是每个源各自的计数）。源换了以后，已记下的描述的提交号属于另一个源，新源的
//      翻页按提交号先后核对时可能一直配不上，窗口就继续扫描旧源的缓冲。所以源号变了即使时序与几何都相同，也要
//      按新源重新记下描述。OldSource 是这次提交之前为这个口提供像素的源；没有源（RKG_DISP_FEED_NONE 等不小于源数
//      的值）也算变了。
//   3. 窗口几何不同，或提交前没有几何记录（OldGeomValid = 0）：只重写桌面窗口。
//   4. 都相同：一笔不写。
// 纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0Change (uint32_t TimingSame, uint32_t OldSource, uint32_t OldGeomValid, const RKG_DISP_WIN_GEOM *OldGeom,
                        uint32_t NewSource, const RKG_DISP_WIN_GEOM *NewGeom, uint32_t *Why)
{
  uint32_t R = RKG_DISP_P0CHG_WHY_SAME;

  if (TimingSame == 0u) {
    R = RKG_DISP_P0CHG_WHY_TIMING;
  } else if (OldSource != NewSource) {
    R = RKG_DISP_P0CHG_WHY_SOURCE;
  } else if (OldGeomValid == 0u || RkgDispCalcPort0GeomSame(OldGeom, NewGeom) == 0u) {
    R = RKG_DISP_P0CHG_WHY_WINDOW;
  }
  if (Why != NULL) {
    *Why = R;
  }
  return RkgDispCalcPort0ChangeKind((R == RKG_DISP_P0CHG_WHY_TIMING) ? 0u : 1u,
                                    (R == RKG_DISP_P0CHG_WHY_SAME) ? 1u : 0u);
}

const char *
RkgDispCalcPort0ChangeWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_P0CHG_WHY_SAME:
      return "the timing, the window geometry and the source are unchanged";
    case RKG_DISP_P0CHG_WHY_TIMING:
      return "the timing changed";
    case RKG_DISP_P0CHG_WHY_SOURCE:
      return "the source changed";
    case RKG_DISP_P0CHG_WHY_WINDOW:
      return "the window geometry changed";
    default:
      return "unknown";
  }
}

// 窗口几何（源宽、源高、源行距与缩放计划，RKG_DISP_WIN_GEOM）的核对与整面字节数；
// 类型在 dispout_regs.h 的缩放一节（RkgDispCalcScalePlan 等纯函数同源）。pre-scan 的行同步宽度
// 仍按模式取（LayerGeomPitch）。
// LayerGeomPitch：按 EDID 模式与调用方给的缓冲行距算宽高、行距与 pre-scan 行同步宽度（窗口的 VIR 必须等于
// 它正在扫的缓冲的行距）；行距装不下一行、不是 4 的倍数或超过 VIR 的 16 位时返回 0。
// 图层绑定的几何与 pre-scan 行同步宽度按模式取。输入是 EDID 解析出的 DRM 六元组与这块缓冲的行距，输出绑一次
// 要的四项：有效宽高、行距（就是缓冲的行距：窗口按它逐行取像素，与缓冲不等时整屏斜）、行同步宽度（pre-scan 用）与
// 整面字节数。模式不可用（几何为 0、同步宽度为 0）、行距不可用（装不下一行、不是 4 的倍数、超过 VIR 的 16 位）
// 或整面到 4 GiB 时返回 0，五个出参都清 0。纯函数，不访问硬件、不读状态。
uint32_t
RkgDispCalcLayerGeomPitch (const RKG_DISP_EDID_MODE *Mode, uint32_t BufPitch, uint32_t *Width, uint32_t *Height,
                           uint32_t *Pitch, uint32_t *HsyncLen, uint32_t *Span)
{
  uint32_t W;
  uint32_t H;
  uint32_t P;
  uint64_t S;

  if (Width != NULL) {
    *Width = 0;
  }
  if (Height != NULL) {
    *Height = 0;
  }
  if (Pitch != NULL) {
    *Pitch = 0;
  }
  if (HsyncLen != NULL) {
    *HsyncLen = 0;
  }
  if (Span != NULL) {
    *Span = 0;
  }
  if (Mode == NULL || Mode->HDisplay == 0u || Mode->VDisplay == 0u || Mode->HSyncEnd <= Mode->HSyncStart) {
    return 0;
  }
  W = (uint32_t)Mode->HDisplay;
  H = (uint32_t)Mode->VDisplay;
  P = BufPitch;
  if ((P & 3u) != 0u || P > RKG_DISP_WIN_VIR_MAX_PITCH) {
    return 0;                                   // VIR 以 32 位字为单位、只有 16 位
  }
  S = RkgDispCalcFlipSpan(W, H, P);             // 行距装不下一行（含 0）时也返回 0
  if (S == 0u) {
    return 0;
  }
  if (Width != NULL) {
    *Width = W;
  }
  if (Height != NULL) {
    *Height = H;
  }
  if (Pitch != NULL) {
    *Pitch = P;
  }
  if (HsyncLen != NULL) {
    *HsyncLen = (uint32_t)Mode->HSyncEnd - (uint32_t)Mode->HSyncStart;
  }
  if (Span != NULL) {
    *Span = (uint32_t)S;
  }
  return 1u;
}

// 窗口几何的核对与整面字节数。输入是窗口几何（源宽、源高、源行距与缩放计划），
// 缩放计划可用（Result = OK）、源宽高非 0 且各占 16 位、行距是 4 的倍数、装得下一行、不超过 VIR 的 16 位
// 且整面不到 4 GiB 时返回 1，*Span = 源整面字节数（源行距 × 源高，绑定前的缓冲长度核对按源计算）；否则返回 0
// 并清 *Span。pre-scan 的行同步宽度仍按模式取（RkgDispCalcLayerGeomPitch），不在这里。纯函数，任意 IRQL。
uint32_t
RkgDispCalcLayerGeom (const RKG_DISP_WIN_GEOM *Geom, uint32_t *Span)
{
  uint64_t S;

  if (Span != NULL) {
    *Span = 0;
  }
  if (Geom == NULL || Geom->Plan.Result != RKG_DISP_SCALE_OK ||
      Geom->SrcW == 0u || Geom->SrcH == 0u || Geom->SrcW > 0x10000u || Geom->SrcH > 0x10000u ||
      (Geom->Pitch & 3u) != 0u || Geom->Pitch > RKG_DISP_WIN_VIR_MAX_PITCH) {
    return 0;
  }
  S = RkgDispCalcFlipSpan(Geom->SrcW, Geom->SrcH, Geom->Pitch);   // 行距装不下一行（含 0）时也返回 0
  if (S == 0u || S > 0xFFFFFFFFull) {
    return 0;
  }
  if (Span != NULL) {
    *Span = (uint32_t)S;
  }
  return 1u;
}

// 一个窗口绑一次要写的 11 笔（顺序照 EDK2 Vop2SetSmartWin，archive/display/vop2.c:1475-1485）：SCL_FACTOR →
// SCL_CTRL → CTRL1 → REGION0_CTRL（格式）→ VIR → MST → ACT_INFO → DSP_INFO → DSP_ST →
// REGION0_CTRL（WIN_EN）→ CTRL0。全是影子寄存器，组内顺序不影响结果，由一笔 CFG_DONE 一起提交。
// 回笔数（0 = 窗口不存在、地址不合格或几何不合格，Out 一个字都不写；缓冲比 RKG_DISP_LAYER_WRITES 小时也返回 0，
// 半组窗口写比不写更糟）。地址约束与换基址同源：非 0、< 4 GiB、页对齐。
// 几何（源宽、源高、源行距与缩放计划）由调用方给（RKG_DISP_WIN_GEOM）：
// ACT_INFO 与 VIR 按源写（窗口按源取数），DSP_INFO 与 DSP_ST 按缩放计划的目标矩形写，
// SCL_FACTOR_YRGB、SCL_CTRL 与 REGION0_CTRL 的隔行取位（GT2/GT4，并进 WIN_EN 那一笔）按计划写。
// 缩放为 1:1 时（RkgDispCalcGeomIdentity）与改动前的写表逐笔相同。
// 一个轴的 SCL_CTRL 4 位值：低 2 位是模式（0 不缩放、1 放大、2 缩小），高 2 位是滤波码（1 双线性、2 双三次）。
static uint32_t RkgDispLayerSclAxis(uint32_t Mode, uint32_t Filter);
// 两个入口共用的构造（定义在后面）：On 是使能笔的取值，FilterX 是横向滤波码。
static uint32_t RkgDispLayerWindowWritesScl(uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom, uint32_t On,
                                            uint32_t FilterX, RKG_DISP_WIN_WRITE *Out, uint32_t Max);

uint32_t
RkgDispCalcLayerWindowWrites (uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom,
                              RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  return RkgDispLayerWindowWritesScl(Window, Pa, Geom, 1u, 0u, Out, Max);
}

// 层 0 的桌面窗口要横向双三次时用入口：FilterX 是横向滤波码（0 缺省、1 双线性、2 双三次，RkgDispCalcMpoSclFilter
// 的返回值）。只有横向放大才写 2——缩小时同一个字段是"平均"，不缩放时不起作用。竖向与其余各笔照 On = 1 的那张表。
uint32_t
RkgDispCalcLayerWindowWritesFilter (uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom, uint32_t FilterX,
                                    RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  return RkgDispLayerWindowWritesScl(Window, Pa, Geom, 1u, FilterX, Out, Max);
}

static uint32_t
RkgDispLayerSclAxis (uint32_t Mode, uint32_t Filter)
{
  return ((Mode == RKG_DISP_SCALE_MODE_UP) ? 1u : ((Mode == RKG_DISP_SCALE_MODE_DOWN) ? 2u : 0u)) |
         ((Filter & 3u) << 2);
}

static uint32_t
RkgDispLayerWindowWritesScl (uint32_t Window, uint64_t Pa, const RKG_DISP_WIN_GEOM *Geom, uint32_t On, uint32_t FilterX,
                             RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  RKG_DISP_LAYER_WIN Win;
  uint32_t            Base;
  uint32_t            ActDsp;
  uint32_t            DspInfo;
  uint32_t            DspSt;
  uint32_t            SclCtrl;
  uint32_t            Gt;
  uint32_t            Fx;

  if (RkgDispCalcLayerWindow(Window, &Win) == 0) {
    return 0;
  }
  if (Pa == 0 || Pa >= RKG_DISP_PA_MAX || (Pa & RKG_DISP_PA_PAGE_MASK) != 0) {
    return 0;
  }
  // 几何：缩放计划可用；源宽高非 0、各占 16 位（ACT_INFO 一个寄存器装宽高）；行距是 4 的倍数（VIR 的单位是
  // 32 位字）且装得下一行；目标矩形的宽高与左上角也要装进 DSP_INFO 与 DSP_ST 的 16 位字段。
  if (Geom == NULL || Geom->Plan.Result != RKG_DISP_SCALE_OK ||
      Geom->SrcW == 0u || Geom->SrcH == 0u || Geom->SrcW > 0x10000u || Geom->SrcH > 0x10000u ||
      (Geom->Pitch & 3u) != 0u || (uint64_t)Geom->Pitch < (uint64_t)Geom->SrcW * 4u ||
      Geom->Plan.DstW == 0u || Geom->Plan.DstH == 0u ||
      Geom->Plan.DstW > 0x10000u || Geom->Plan.DstH > 0x10000u ||
      Geom->Plan.DstX > 0xFFFFu || Geom->Plan.DstY > 0xFFFFu) {
    return 0;
  }
  if (Out == NULL) {
    return RKG_DISP_LAYER_WRITES;               // 只要笔数（入口核对用）
  }
  if (Max < RKG_DISP_LAYER_WRITES) {
    return 0;
  }
  Base = Win.Offset;
  ActDsp = ((Geom->SrcH - 1u) << 16) | (Geom->SrcW - 1u);
  DspInfo = ((Geom->Plan.DstH - 1u) << 16) | (Geom->Plan.DstW - 1u);
  DspSt = (Geom->Plan.DstY << 16) | Geom->Plan.DstX;
  Gt = (Geom->Plan.Skip == RKG_DISP_SCALE_SKIP_2) ? RKG_DISP_LAYER_GT2 :
       ((Geom->Plan.Skip == RKG_DISP_SCALE_SKIP_4) ? RKG_DISP_LAYER_GT4 : 0u);
  // SCL_CTRL 每轴一个 4 位值，拼法见 RkgDispLayerSclAxis：不缩放写 0x4、放大写 0x5、缩小写 0x6（滤波 1 = 双线性）。
  // 横向放大的滤波取调用方给的 FilterX（2 = 双三次，只有层 0 的桌面按拉伸质量传），竖向照旧双线性；
  // 缩小与 1:1 一律双线性（缩小档的滤波 2 在硬件上是"平均"）。
  Fx = ((FilterX == 2u) && (Geom->Plan.ModeX == RKG_DISP_SCALE_MODE_UP)) ? 2u : 1u;
  SclCtrl = RkgDispLayerSclAxis(Geom->Plan.ModeX, Fx) | (RkgDispLayerSclAxis(Geom->Plan.ModeY, 1u) << 4);

  Out[0].Off = Base + RKG_DISP_WIN_SCL_FACTOR_OFF;
  Out[0].Mask = RKG_DISP_LAYER_ANY;
  Out[0].Val = (Geom->Plan.FactorY << 16) | Geom->Plan.FactorX;
  Out[1].Off = Base + RKG_DISP_WIN_SCL_CTRL_OFF;
  Out[1].Mask = RKG_DISP_LAYER_SCL_CTRL_MASK;
  Out[1].Val = SclCtrl;
  Out[2].Off = Base + RKG_DISP_WIN_CTRL1_OFF;
  Out[2].Mask = RKG_DISP_LAYER_CTRL1_MASK;
  Out[2].Val = 0u;
  Out[3].Off = Base + RKG_DISP_WIN_REGION0_CTRL_OFF;
  Out[3].Mask = RKG_DISP_LAYER_FMT_MASK;
  Out[3].Val = RKG_DISP_LAYER_FMT_ARGB8888;
  Out[4].Off = Base + RKG_DISP_WIN_VIR_OFF;
  Out[4].Mask = RKG_DISP_LAYER_ANY;
  Out[4].Val = Geom->Pitch / 4u;                // VIR 的单位是 32 位字
  Out[5].Off = Base + RKG_DISP_WIN_YRGB_MST_OFF;
  Out[5].Mask = RKG_DISP_LAYER_ANY;
  Out[5].Val = (uint32_t)Pa;
  Out[6].Off = Base + RKG_DISP_WIN_ACT_INFO_OFF;
  Out[6].Mask = RKG_DISP_LAYER_ANY;
  Out[6].Val = ActDsp;
  Out[7].Off = Base + RKG_DISP_WIN_DSP_INFO_OFF;
  Out[7].Mask = RKG_DISP_LAYER_ANY;
  Out[7].Val = DspInfo;
  Out[8].Off = Base + RKG_DISP_WIN_DSP_ST_OFF;
  Out[8].Mask = RKG_DISP_LAYER_ANY;
  Out[8].Val = DspSt;
  Out[9].Off = Base + RKG_DISP_WIN_REGION0_CTRL_OFF;
  Out[9].Mask = RKG_DISP_LAYER_WIN_EN | Gt;     // 隔行取位与 WIN_EN 同一笔，1:1 时掩码与值不变
  Out[9].Val = ((On != 0u) ? RKG_DISP_LAYER_WIN_EN : 0u) | Gt;
  Out[10].Off = Base + RKG_DISP_WIN_CTRL0_OFF;
  Out[10].Mask = RKG_DISP_LAYER_CTRL0_MASK;
  Out[10].Val = RKG_DISP_LAYER_CTRL0_CSC709L;
  return RKG_DISP_LAYER_WRITES;
}

// BG_MIX_CTRL 的读改写：只动 [31:24] 的 bg_dly，其余位（别的功能）保持原值。
uint32_t
RkgDispCalcLayerBgMix (uint32_t OldMix, uint32_t BgDly)
{
  return (OldMix & ~RKG_DISP_VOP2_BG_MIX_DLY_MASK) |
         ((BgDly & 0xFFu) << RKG_DISP_VOP2_BG_MIX_DLY_SHIFT);
}

// ---- 第二个口的模式过滤 ---------------------------------------------------------------------------------------------
// 第二个口的模式过滤。In 按 EDID 解析顺序（首选在前）；PllOk 是调用方按
// RkgDispHdptxRopllFromPixelClock 给每条算的"锁相环有参数"（PHY 像素上限 600 MHz，表档与算式都收）
// 标记，非 0 才保留。In 已按新解析入口的时钟与宽高上限过滤。Out 保持原顺序、
// 最多 Max 项，回写出的项数。一条都没有时写 Fallback（调用方传 1080p60），返回 1；Fallback 为 NULL 时返回 0。
// Out 为空、Max 为 0、Count 非 0 而 PllOk 为空时返回 0。ModeSame 比较两条模式是否同一条时序：像素时钟、
// 有效宽高、总宽高相同即算相同（VIC、Native、Preferred 这些来源标记不参与比较）。
// 目标 1 能报的模式 = EDID 给出的模式 ∩ 锁相环有参数的模式。EDID 解析（入口 RkgDispEdidParseEx）
// 已按调用方给的时钟上限滤掉隔行、时钟 0 与高于上限的模式（上限 = min(回退开关、链路上限、PHY 像素上限 600 MHz)），
// 但表外的像素时钟也可能算不出锁相环参数，所以调用方对每条模式用
// RkgDispHdptxRopllFromPixelClock 算一次，把“有参数”写成 PllOk；本函数只按标记过滤，不自己判时钟。
// 顺序与 EDID 解析一致：首选在前，其余按面积与刷新率降序；Windows 取第一条报 preferred。
// 一条都没有（EDID 没读到、读到的模式都算不出锁相环参数）时写调用方给的回退模式（1080p60），让第二个口
// 仍能报一个可用模式；调用方没有给回退模式时返回 0。
uint32_t
RkgDispCalcPort1Modes (const RKG_DISP_EDID_MODE *In, const uint32_t *PllOk, uint32_t Count,
                       const RKG_DISP_EDID_MODE *Fallback, RKG_DISP_EDID_MODE *Out, uint32_t Max)
{
  uint32_t N = 0;
  uint32_t I;

  if (Out == NULL || Max == 0u) {
    return 0u;
  }
  if (Count != 0u && (In == NULL || PllOk == NULL)) {
    return 0u;
  }
  for (I = 0; I < Count && N < Max; I++) {
    if (PllOk[I] == 0u) {
      continue;                                // 锁相环没有这个像素时钟的参数：点不亮，不报
    }
    if (In[I].HDisplay == 0u || In[I].VDisplay == 0u) {
      continue;                                // 几何为 0 的模式绑不了图层，不报
    }
    Out[N++] = In[I];
  }
  if (N == 0u && Fallback != NULL) {
    Out[0] = *Fallback;
    N = 1u;
  }
  return N;
}

// 两条模式是不是同一条时序。比与时序有关的五项（像素时钟、有效宽高、总宽高）与隔行位。EDID 的 Preferred、Native
// 与 Vic 是来源标记，同一条时序可能由 DTD 和 VIC 各来一份，比较模式有没有变时不能算成两条。
// 隔行与逐行必须分开：1080i60 与 1080p30 的五项完全相同，但输出时序与扫描顺序不同。
uint32_t
RkgDispCalcModeSame (const RKG_DISP_EDID_MODE *A, const RKG_DISP_EDID_MODE *B)
{
  if (A == NULL || B == NULL) {
    return 0u;
  }
  if (A->ClockKhz != B->ClockKhz || A->HDisplay != B->HDisplay || A->HTotal != B->HTotal ||
      A->VDisplay != B->VDisplay || A->VTotal != B->VTotal || A->Interlaced != B->Interlaced) {
    return 0u;
  }
  return 1u;
}

// 一条模式的刷新率（Hz，四舍五入）。总尺寸或时钟为 0 时返回 0。隔行模式按场频算：VOP2 每场一次帧开始中断，
// 系统与日志用的也是场频（1080i60 报 60 Hz），算式为 时钟 × 2 ÷ 总像素数（与 Linux drm_mode_vrefresh 对隔行的
// 处理相同）。只用于 RkgDispCalcSignalFromMode 核对刷新率的范围与 hosttest 的核对。
uint32_t
RkgDispCalcModeHz (const RKG_DISP_EDID_MODE *Mode)
{
  uint64_t Total;
  uint64_t Clock;

  if (Mode == NULL || Mode->HTotal == 0u || Mode->VTotal == 0u || Mode->ClockKhz == 0u) {
    return 0u;
  }
  Total = (uint64_t)Mode->HTotal * (uint64_t)Mode->VTotal;
  Clock = (uint64_t)Mode->ClockKhz * 1000ull;
  if (Mode->Interlaced != 0u) {
    Clock += Clock;
  }
  return (uint32_t)((Clock + Total / 2ull) / Total);
}

// ---- 第一个口的模式表：与第二个口同一条规则，固件模式排第一 ------------------------------------------------------------
// 目标 0 的模式表：与目标 1 同一条规则（EDID ∩ 锁相环有参数，经 RkgDispCalcPort1Modes），不回落 1080p60；FwMode 在表里时
// 挪到 Out[0]（系统的首选，第一次提交不重配），其余保持 EDID 解析顺序。一条都没有时返回 0、Out 不写，调用方退回接管时的
// 固件时序。表不按固件帧缓冲的长度过滤：换模式第 6 步关窗口、记待写描述，由翻页按新主表面写窗口。
// FwMode 把快照时钟与 Start 读回的 VP2 时序拼成一条模式（只填 RkgDispCalcModeSame 比的五项），不可用时返回 0；KeepFw 也用它。
// TableSig 把那一行日志的内容（七项：条数、可用条数、第一条的宽高与像素时钟、链路上限、是不是固件模式）折成一个 64 位量，
// 与上一次相同就降为 D。都是纯函数，任意 IRQL。
// 目标 0 的模式表 = EDID 解析出的模式 ∩ 锁相环有参数，直接复用目标 1 的过滤（RkgDispCalcPort1Modes）。像素时钟上限
// min(HdmiMaxPixelKhz, PHY 像素上限, 这台显示器的链路上限) 与宽高上限 4096×2304 由调用方传给 EDID 解析入口，两个口相同；
// 报告给系统前的去重（RkgDispCalcPort1ReportModes）与提交时认模式（RkgDispCalcModeMatch）两个口也共用。
// 与目标 1 不同的只有两条：
//   1. FwMode 非空、且表里有与它同一条时序（RkgDispCalcModeSame）的模式时，把那一条挪到 Out[0]，其余保持 EDID 解析顺序。
//      系统把第一条当首选，第一次提交就是固件时序，换模式入口按 RkgDispCalcPort0KeepFw 只记录、不重配。FwMode 为空或
//      不在表里时顺序不变，首选是 EDID 的首选。
//   2. 一条都没有时不回落 1080p60：返回 0、Out 不写。当 EDID 没读到或没有可用模式时，第一个口仍由固件点着；调用方因此
//      按"目标 0 没有自己的模式表"处理，退回接管时的固件时序，与开关为 0 时相同。
// 表不按固件帧缓冲的长度过滤：换模式第 6 步关窗口、记待写描述，由翻页按新主表面写窗口。
// Out 为空、Max 为 0、Count 非 0 而 In 或 PllOk 为空时返回 0。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0Table (const RKG_DISP_EDID_MODE *In, const uint32_t *PllOk, uint32_t Count,
                       const RKG_DISP_EDID_MODE *FwMode, RKG_DISP_EDID_MODE *Out, uint32_t Max)
{
  RKG_DISP_EDID_MODE First;
  uint32_t           N;
  uint32_t           I;
  uint32_t           J;

  if (Out == NULL || Max == 0u || (Count != 0u && (In == NULL || PllOk == NULL))) {
    return 0u;
  }
  N = RkgDispCalcPort1Modes(In, PllOk, Count, NULL, Out, Max);
  if (FwMode != NULL) {
    for (I = 0u; I < N; I++) {
      if (RkgDispCalcModeSame(&Out[I], FwMode) == 0u) {
        continue;
      }
      First = Out[I];
      for (J = I; J > 0u; J--) {
        Out[J] = Out[J - 1u];
      }
      Out[0] = First;
      break;
    }
  }
  return N;
}

// 一组 32 位量折成一个 64 位签名（FNV-1a）。模式表那一行的日志按它判"内容变了没有"：不按位段拼，是因为这些量的
// 位宽加起来会超过 64 位，挤在一个字里会互相覆盖（那样"内容变了"有时折出同一个值）。
static uint64_t
RkgDispCalcSigOf (const uint32_t *V, uint32_t Count)
{
  uint64_t H = 14695981039346656037ull;    // FNV-1a 的 64 位偏移基准
  uint32_t I;

  for (I = 0u; I < Count; I++) {
    H ^= (uint64_t)V[I];
    H *= 1099511628211ull;                 // FNV-1a 的 64 位质数
  }
  return H;
}

// 目标 0 模式表那一行日志的签名。系统开机后 6 秒内会枚举几十次，每次重建都打一行会让重复行占满日志；
// 内容与上一次相同时日志降为 D，变了才打 I。参数就是那一行里会变的七项。
uint64_t
RkgDispCalcPort0TableSig (uint32_t Count, uint32_t Usable, uint32_t FirstWidth, uint32_t FirstHeight,
                          uint32_t FirstClock, uint32_t LinkMaxKhz, uint32_t FwFirst)
{
  const uint32_t V[7] = { Count, Usable, FirstWidth, FirstHeight, FirstClock, LinkMaxKhz, FwFirst };

  return RkgDispCalcSigOf(V, 7u);
}

// 目标 2 模式表那一行日志的签名，与上面同一个写法。七项：可用的条数、EDID 解析出的条数、第一条的宽高与像素时钟、
// 本次可用的通道数与最高速率。丢掉的条数是这张表的余数（解析出的条数减可用的条数），不另占一项。
uint64_t
RkgDispCalcDpTableSig (uint32_t Count, uint32_t Parsed, uint32_t FirstWidth, uint32_t FirstHeight,
                       uint32_t FirstClock, uint32_t Lanes, uint32_t RateKhz)
{
  const uint32_t V[7] = { Count, Parsed, FirstWidth, FirstHeight, FirstClock, Lanes, RateKhz };

  return RkgDispCalcSigOf(V, 7u);
}

// ---- 每条模式按自己的时序报告：总尺寸、像素时钟与有理数刷新率 --------------------------------------------------------
// SignalFromMode 按一条 EDID 模式给目标模式要报告的时序（有效区、总尺寸、像素时钟、有理数刷新率 = 像素时钟 /（总列 ×
// 总行）与整数行频），模式不可用返回 0、*Out 清 0。RefreshSame 交叉相乘比两个有理数；SignalSame 比两组时序（行频不比）；
// ModeMatch 在模式表里找与 Want 同一条时序的第一条，回下标或 RKG_DISP_MODE_NO_MATCH（dispout_regs.h）。
// Port0KeepFw 判 Commit 遇到 Port0AppliedValid = 0 时要不要重配第一个口：PHY0 没被换模式动过、且要设的模式就是固件时序
// （快照时钟加 Start 读回的 VP2 时序）时返回 1，不写硬件、记成已生效。都是纯函数，任意 IRQL。
// 有 EDID 模式表的目标按每条模式自己的时序报告给系统：有效区、总尺寸与像素时钟取模式本身；刷新率是有理数
// VSyncFreq = 像素时钟 / (总列 × 总行)，分子取像素时钟（Hz）、分母取总列 × 总行，不约分、不取整，与微软样例的写法相同
// （1080p60 报 148500000 / 2475000）[参考: ext-src/graphics-driver-samples/render-only-sample/roskmd/Vc4Display.cpp:507-512]。
// 同一宽高的 60 Hz（148 500 kHz）与 59.94 Hz（148 352 kHz）因此是两组不同的值，系统能分别列出、分别提交。行频四舍五入
// 到整数 Hz（分母 1），只用于报告。EDID 解析现在收隔行模式（纵向四值是整帧值）：这一条给出的有理数仍按
// 像素时钟 / (总列 × 总行) 算，隔行时它是帧频；报告给系统的整组值（场频与 ScanLineOrdering）由 RkgDispCalcReportSignal
// 给，比较隔行模式时按场频（RkgDispCalcModeMilliHz）。模式不可用（总尺寸不大于有效区、有效区或频率超出系统接受的范围、
// 分母超过 32 位）返回 0 且 *Out 清 0。纯函数，任意 IRQL。
uint32_t
RkgDispCalcSignalFromMode (const RKG_DISP_EDID_MODE *Mode, RKG_DISP_SIGNAL_KEY *Out)
{
  RKG_DISP_SIGNAL_KEY Zero = { 0u };
  uint64_t            Clock;
  uint64_t            Total;
  uint32_t            Hz;

  if (Out == NULL) {
    return 0u;
  }
  *Out = Zero;
  if (Mode == NULL || Mode->HTotal <= Mode->HDisplay || Mode->VTotal <= Mode->VDisplay ||
      Mode->HDisplay < RKG_DISP_SIGNAL_MIN_ACTIVE || Mode->HDisplay > RKG_DISP_SIGNAL_MAX_ACTIVE ||
      Mode->VDisplay < RKG_DISP_SIGNAL_MIN_ACTIVE || Mode->VDisplay > RKG_DISP_SIGNAL_MAX_ACTIVE) {
    return 0u;
  }
  Clock = (uint64_t)Mode->ClockKhz * 1000ull;
  Total = (uint64_t)Mode->HTotal * (uint64_t)Mode->VTotal;
  Hz = RkgDispCalcModeHz(Mode);
  if (Clock < RKG_DISP_SIGNAL_MIN_PIXEL_HZ || Clock > 0xFFFFFFFFull || Total > 0xFFFFFFFFull || Hz < 1u ||
      Hz > RKG_DISP_SIGNAL_MAX_REFRESH) {
    return 0u;
  }
  Out->Width = Mode->HDisplay;
  Out->Height = Mode->VDisplay;
  Out->HTotal = Mode->HTotal;
  Out->VTotal = Mode->VTotal;
  Out->PixelRateHz = (uint32_t)Clock;
  Out->VSyncNum = (uint32_t)Clock;
  Out->VSyncDen = (uint32_t)Total;
  Out->HSyncHz = (uint32_t)((Clock + Mode->HTotal / 2u) / Mode->HTotal);
  return 1u;
}

// 扫描顺序只收两档：逐行与隔行上场优先。隔行下场优先没有对应的时序（VOP2 的 INTERLACE 位不带场序），OTHER 与
// 0（系统还没填）没有可写的内容，提交时按不支持拒绝。纯函数，任意 IRQL。
uint32_t
RkgDispCalcScanOrderOk (uint32_t ScanLineOrdering)
{
  return ((ScanLineOrdering == RKG_DISP_SCAN_PROGRESSIVE) || (ScanLineOrdering == RKG_DISP_SCAN_ILACE_UPPER)) ? 1u : 0u;
}

// 扫描顺序的英文名（日志用）。不认识的值回 "other"，日志同时写出数字原值。
const char *
RkgDispCalcScanOrderName (uint32_t ScanLineOrdering)
{
  switch (ScanLineOrdering) {
    case RKG_DISP_SCAN_PROGRESSIVE:
      return "progressive";
    case RKG_DISP_SCAN_ILACE_UPPER:
      return "interlaced upper field first";
    case 0u:
      return "uninitialized";
    case 3u:
      return "interlaced lower field first";
    default:
      return "other";
  }
}

// 一条模式报告给系统的整组值。逐行：总尺寸、像素时钟与刷新率取它自己的时序（RkgDispCalcSignalFromMode）；隔行：
// 纵向两值是整帧值、像素时钟是一场（第一场）的像素时钟，VSyncFreq 报场频（像素时钟 × 2 ÷ 总像素数，毫赫作分子、
// 1000 作分母），扫描顺序报告隔行上场优先。系统按 VSyncFreq 原值把 pin 住的目标模式带回，提交时按同一个数比较
// （RkgDispCalcModeMatch）。时序不可用时返回 0、*Out 清 0。纯函数，任意 IRQL。
uint32_t
RkgDispCalcReportSignal (const RKG_DISP_EDID_MODE *Mode, RKG_DISP_REPORT_SIGNAL *Out)
{
  RKG_DISP_REPORT_SIGNAL Zero = { 0u };
  RKG_DISP_SIGNAL_KEY    Key;
  uint64_t               Mhz;

  if (Out == NULL) {
    return 0u;
  }
  *Out = Zero;
  if (RkgDispCalcSignalFromMode(Mode, &Key) == 0u) {
    return 0u;
  }
  Out->HActive = Mode->HDisplay;
  Out->VActive = Mode->VDisplay;
  Out->HTotal = Key.HTotal;
  Out->VTotal = Key.VTotal;
  Out->HSyncHz = Key.HSyncHz;
  Out->PixelRateHz = Key.PixelRateHz;
  Out->ScanLineOrdering = RKG_DISP_SCAN_PROGRESSIVE;
  Out->VSyncNum = Key.VSyncNum;
  Out->VSyncDen = Key.VSyncDen;
  if (Mode->Interlaced != 0u) {
    Mhz = RkgDispCalcModeMilliHz(Mode);
    if (Mhz == 0ull || Mhz > 0xFFFFFFFFull) {
      *Out = Zero;                               // 场频算不出来或分子装不进 32 位字段
      return 0u;
    }
    Out->VSyncNum = (uint32_t)Mhz;
    Out->VSyncDen = 1000u;
    Out->ScanLineOrdering = RKG_DISP_SCAN_ILACE_UPPER;
  }
  return 1u;
}

// 两个有理数刷新率是否相等（交叉相乘比较，所以 148500000/2475000 与 60/1 相等）。任一分母为 0 时不相等。
uint32_t
RkgDispCalcRefreshSame (uint32_t NumA, uint32_t DenA, uint32_t NumB, uint32_t DenB)
{
  if (DenA == 0u || DenB == 0u) {
    return 0u;
  }
  return ((uint64_t)NumA * (uint64_t)DenB == (uint64_t)NumB * (uint64_t)DenA) ? 1u : 0u;
}

// 两组报告给系统的时序是否是同一条：有效区、总尺寸、像素时钟与有理数刷新率都相同（行频由前几项算出，不另比）。
// 系统 pin 的目标模式带回的就是驱动报告的这几项 [SDK: d3dkmdt.h D3DKMDT_VIDEO_SIGNAL_INFO]。
uint32_t
RkgDispCalcSignalSame (const RKG_DISP_SIGNAL_KEY *A, const RKG_DISP_SIGNAL_KEY *B)
{
  if (A == NULL || B == NULL) {
    return 0u;
  }
  return (A->Width == B->Width && A->Height == B->Height && A->HTotal == B->HTotal && A->VTotal == B->VTotal &&
          A->PixelRateHz == B->PixelRateHz &&
          RkgDispCalcRefreshSame(A->VSyncNum, A->VSyncDen, B->VSyncNum, B->VSyncDen) != 0u)
             ? 1u
             : 0u;
}

// 在一张模式表里找与系统 pin 的目标模式（Want）是同一条时序的第一条（RkgDispCalcSignalSame），回下标；没有时回
// RKG_DISP_MODE_NO_MATCH。提交与 IsSupportedVidPn 用它：系统只能 pin 驱动报告过的模式，报告给系统的去重列表里找不到
// 就是驱动做不到的模式，不再按宽高或整数刷新率近似挑一条。两个目标共用。纯函数，任意 IRQL。
// 扫描顺序是键的一部分（Interlaced：0 = 逐行，1 = 隔行上场优先，调用方已按 RkgDispCalcScanOrderOk 核过）：
// 1080i60 与 1080p60 的宽高、总尺寸（2200 × 1125）与场频（60 Hz）都相同，只有扫描顺序不同；1080i60 与 1080p30 的
// 五项时间参数也相同。逐行按 RkgDispCalcSignalSame 的原值比较（与没有隔行之前逐字节相同）；隔行报告的是场频
// （RkgDispCalcReportSignal），四项时序逐值比、刷新率按场频的毫赫比（Want 的 vsync 由系统带回的是场频）。
uint32_t
RkgDispCalcModeMatch (const RKG_DISP_EDID_MODE *Modes, uint32_t Count, const RKG_DISP_SIGNAL_KEY *Want,
                      uint32_t Interlaced)
{
  RKG_DISP_SIGNAL_KEY Key;
  uint64_t            WantMhz;
  uint64_t            ModeMhz;
  uint32_t            I;

  if (Modes == NULL || Want == NULL) {
    return RKG_DISP_MODE_NO_MATCH;
  }
  WantMhz = (Want->VSyncDen != 0u) ? ((uint64_t)Want->VSyncNum * 1000ull / (uint64_t)Want->VSyncDen) : 0ull;
  for (I = 0u; I < Count; I++) {
    if (RkgDispCalcSignalFromMode(&Modes[I], &Key) == 0u) {
      continue;
    }
    if ((Modes[I].Interlaced != 0u) != (Interlaced != 0u)) {
      continue;
    }
    if (Interlaced == 0u) {
      if (RkgDispCalcSignalSame(&Key, Want) != 0u) {
        return I;
      }
      continue;
    }
    ModeMhz = RkgDispCalcModeMilliHz(&Modes[I]);
    if (Key.Width == Want->Width && Key.Height == Want->Height && Key.HTotal == Want->HTotal &&
        Key.VTotal == Want->VTotal && Key.PixelRateHz == Want->PixelRateHz && ModeMhz != 0ull && ModeMhz == WantMhz) {
      return I;
    }
  }
  return RKG_DISP_MODE_NO_MATCH;
}

// 两个目标共用的去重：Port1ReportModes 按（宽高、有理数刷新率）去重，同键只留第一条，Out 保持输入顺序、返回项数。
// 同一条时序的 CTA 项。Modes[Index] 自带 CTA VIC 时回 Index；否则回 Modes 里第一条 Vic 非 0 且九项时序
// （时钟、有效宽高、前后沿与总数）都与 Modes[Index] 相同的项的下标，两个同步极性可以不同；没有这样的项、
// Modes 为空或 Index 越界时回 Index。Commit 挑中的首选详细时序与一个 CTA 项同时序时点亮 CTA 项，AVI 的
// VIC 与线路上的时序一致。纯函数，任意 IRQL。
// 同一条时序的 CTA 项。Modes[Index] 自带 CTA VIC（Vic 非 0）时回 Index；否则回 Modes 里第一条 Vic 非 0、
// 且 ClockKhz、HDisplay、HSyncStart、HSyncEnd、HTotal、VDisplay、VSyncStart、VSyncEnd、VTotal 九项都与
// Modes[Index] 相同、隔行位也相同的项的下标（两个同步极性可以不同）；没有这样的项回 Index。Modes 为空、Count 为 0 或
// Index 越界时回 Index。Commit 挑中的首选详细时序常与一个 CTA 项同同时序、只差同步极性（Pixio 的 4K60 DTD
// 与 VIC 97、1080p60 DTD 与 VIC 16），点亮 CTA 项让 AVI 的 VIC 与线路上的时序一致；Linux 与 EDK2 按完整
// 时序（含同步极性）匹配 VIC，都是这样选的。隔行位必须相同：1080i60 的详细时序与 1080p30 的 CTA 项九项全同，
// 换成逐行那条会把隔行模式当逐行点亮。纯函数，任意 IRQL。
uint32_t
RkgDispCalcModeCtaTwin (const RKG_DISP_EDID_MODE *Modes, uint32_t Count, uint32_t Index)
{
  const RKG_DISP_EDID_MODE *M;
  uint32_t                  I;

  if (Modes == NULL || Count == 0u || Index >= Count) {
    return Index;
  }
  M = &Modes[Index];
  if (M->Vic != 0u) {
    return Index;
  }
  for (I = 0u; I < Count; I++) {
    if (I == Index || Modes[I].Vic == 0u || Modes[I].Interlaced != M->Interlaced) {
      continue;
    }
    if (Modes[I].ClockKhz == M->ClockKhz && Modes[I].HDisplay == M->HDisplay &&
        Modes[I].HSyncStart == M->HSyncStart && Modes[I].HSyncEnd == M->HSyncEnd &&
        Modes[I].HTotal == M->HTotal && Modes[I].VDisplay == M->VDisplay &&
        Modes[I].VSyncStart == M->VSyncStart && Modes[I].VSyncEnd == M->VSyncEnd &&
        Modes[I].VTotal == M->VTotal) {
      return I;
    }
  }
  return Index;
}

// 报告给系统的模式去重（纯函数，任意 IRQL），两个目标共用。In 是 Disp->Port1Modes 或 Disp->Port0Modes（完整时序，首选在前）；
// 按（有效宽、有效高、有理数刷新率 RkgDispCalcSignalFromMode 的 VSyncNum/VSyncDen、隔行位）只留第一条：同宽高的 60 Hz
// 与 59.94 Hz 是两条，1080i60 与 1080p30（帧频同为 30）也是两条。同一条时序可能由详细时序块与 CTA VIC 各来一份
// （例如 Pixio 的
// 首选 4K60 DTD 与 VIC 97、1080p60 DTD 与 VIC 16，宽高与刷新率相同、只差极性），系统看到两条同宽高同刷新率的
// 模式没有意义，去重后只报第一条。丢掉的那条若带 CTA VIC 而被留下的那条没有（Pixio 的 1080p60 留下 DTD、丢掉
// VIC 16），把 VIC 并入留下的那条：线路格式按 VIC 查 Y420CMDB，不并入这条时序就漏报 4:2:0 能力。
// Out 保持 In 的顺序，最多 Max 项，回写出项数。
// 时序不可用（RkgDispCalcSignalFromMode 返回 0）的模式不参与比较，各算一条、不误并。
// In 为空、Count 为 0、Out 为空或 Max 为 0 时返回 0。
uint32_t
RkgDispCalcPort1ReportModes (const RKG_DISP_EDID_MODE *In, uint32_t Count, RKG_DISP_EDID_MODE *Out, uint32_t Max)
{
  RKG_DISP_SIGNAL_KEY KeyI;
  RKG_DISP_SIGNAL_KEY KeyJ;
  uint32_t            N = 0u;
  uint32_t            OkI;
  uint32_t            I;
  uint32_t            J;

  if (In == NULL || Count == 0u || Out == NULL || Max == 0u) {
    return 0u;
  }
  for (I = 0u; I < Count && N < Max; I++) {
    OkI = RkgDispCalcSignalFromMode(&In[I], &KeyI);
    for (J = 0u; J < N && OkI != 0u; J++) {
      if (Out[J].HDisplay == In[I].HDisplay && Out[J].VDisplay == In[I].VDisplay &&
          Out[J].Interlaced == In[I].Interlaced &&
          RkgDispCalcSignalFromMode(&Out[J], &KeyJ) != 0u &&
          RkgDispCalcRefreshSame(KeyI.VSyncNum, KeyI.VSyncDen, KeyJ.VSyncNum, KeyJ.VSyncDen) != 0u) {
        // 同宽高同刷新率：已留第一条，丢掉这一条。被丢项带 CTA VIC、留下的那条没有时把 VIC 并过来，
        // 让这条时序仍能按 Y420CMDB 报 4:2:0（留下的那条已有 VIC 时不改）。
        if (Out[J].Vic == 0u && In[I].Vic != 0u) {
          Out[J].Vic = In[I].Vic;
        }
        break;
      }
    }
    if (OkI != 0u && J < N) {
      continue;
    }
    Out[N++] = In[I];
  }
  return N;
}

// ---- 目标 2（DP）的模式表：V0PLL 选频、线路格式位与 DP 的判据 --------------------------------------------------------
// 目标 2 的模式表 = EDID 解析出的模式 ∩ 通过 DP 一侧判据的那些。判据的次序（RkgDispCalcDpModeOkEx，第一条不满足即
// 回该原因）：隔行 → 有效区超过视频端口的 4096×2304 → 行前肩为奇数、行同步小于 9、行后肩小于 16 →
// 视频端口的 dclk 与 V0PLL 给不出这个像素时钟 → 一种编码也报不出来（RkgDispCalcDpWireFormat 为 0）。
// 时序的前六条与 DP 控制器写视频参数时的判据是同一组（dispout_dp.h 的 RkgDpCalcTimingCheck），不重写。
// 线路格式位不再沿用 HDMI 的"像素时钟 × 24 位 ÷ 8"一条：DP 的编码与位深可以是八种，链路带宽与视频端口的 dclk
// 都按选中的那一种算，能不能出一种编码才是模式可用的判据（主线按"能输出的最低每像素位数"判，本驱动不输出 6 位）。
// 依据：RK3588 的 DP 接口 dclk 上限 600 MHz，DP 用四像素模式时 dclk 按编码与像素时钟算 [参考:
// ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1546-1556、:1612-1624]；输出格式表见 docs/external/dw-dp/README.md。

// V0PLL 的频点表：RK3588 CRU 锁相环的 72 个频点与参数，列依次是频率、p、m、s、k。数值与 Linux 主线 CRU 驱动的
// rk3588_pll_rates（ext-src/linux-mainline-typec-dp/drivers/clk/rockchip/clk-rk3588.c:24-98）逐项相同，本项目按
// 硬件事实使用，出处与口径见 THIRD-PARTY-NOTICES.md 的"按硬件事实取用的寄存器数值"一节。V0PLL 只能取这 72 个频点：
// 主线设频率时只查这张表（clk-pll.c 的 rockchip_get_pll_settings）；表外频点要的小数分频算式（BSP 的
// rockchip_rk3588_pll_frac_by_auto）不在本驱动里。
static const RKG_DISP_V0PLL_RATE RkgDispCalcV0pllRates[] = {
  { 2520000000u, 2u, 210u, 0u, 0 },
  { 2496000000u, 2u, 208u, 0u, 0 },
  { 2472000000u, 2u, 206u, 0u, 0 },
  { 2448000000u, 2u, 204u, 0u, 0 },
  { 2424000000u, 2u, 202u, 0u, 0 },
  { 2400000000u, 2u, 200u, 0u, 0 },
  { 2376000000u, 2u, 198u, 0u, 0 },
  { 2352000000u, 2u, 196u, 0u, 0 },
  { 2328000000u, 2u, 194u, 0u, 0 },
  { 2304000000u, 2u, 192u, 0u, 0 },
  { 2280000000u, 2u, 190u, 0u, 0 },
  { 2256000000u, 2u, 376u, 1u, 0 },
  { 2232000000u, 2u, 372u, 1u, 0 },
  { 2208000000u, 2u, 368u, 1u, 0 },
  { 2184000000u, 2u, 364u, 1u, 0 },
  { 2160000000u, 2u, 360u, 1u, 0 },
  { 2136000000u, 2u, 356u, 1u, 0 },
  { 2112000000u, 2u, 352u, 1u, 0 },
  { 2088000000u, 2u, 348u, 1u, 0 },
  { 2064000000u, 2u, 344u, 1u, 0 },
  { 2040000000u, 2u, 340u, 1u, 0 },
  { 2016000000u, 2u, 336u, 1u, 0 },
  { 1992000000u, 2u, 332u, 1u, 0 },
  { 1968000000u, 2u, 328u, 1u, 0 },
  { 1944000000u, 2u, 324u, 1u, 0 },
  { 1920000000u, 2u, 320u, 1u, 0 },
  { 1896000000u, 2u, 316u, 1u, 0 },
  { 1872000000u, 2u, 312u, 1u, 0 },
  { 1848000000u, 2u, 308u, 1u, 0 },
  { 1824000000u, 2u, 304u, 1u, 0 },
  { 1800000000u, 2u, 300u, 1u, 0 },
  { 1776000000u, 2u, 296u, 1u, 0 },
  { 1752000000u, 2u, 292u, 1u, 0 },
  { 1728000000u, 2u, 288u, 1u, 0 },
  { 1704000000u, 2u, 284u, 1u, 0 },
  { 1680000000u, 2u, 280u, 1u, 0 },
  { 1656000000u, 2u, 276u, 1u, 0 },
  { 1632000000u, 2u, 272u, 1u, 0 },
  { 1608000000u, 2u, 268u, 1u, 0 },
  { 1584000000u, 2u, 264u, 1u, 0 },
  { 1560000000u, 2u, 260u, 1u, 0 },
  { 1536000000u, 2u, 256u, 1u, 0 },
  { 1512000000u, 2u, 252u, 1u, 0 },
  { 1500000000u, 2u, 250u, 1u, 0 },
  { 1488000000u, 2u, 248u, 1u, 0 },
  { 1464000000u, 2u, 244u, 1u, 0 },
  { 1440000000u, 2u, 240u, 1u, 0 },
  { 1416000000u, 2u, 236u, 1u, 0 },
  { 1392000000u, 2u, 232u, 1u, 0 },
  { 1320000000u, 2u, 220u, 1u, 0 },
  { 1200000000u, 2u, 200u, 1u, 0 },
  { 1188000000u, 2u, 198u, 1u, 0 },
  { 1100000000u, 3u, 550u, 2u, 0 },
  { 1008000000u, 2u, 336u, 2u, 0 },
  { 1000000000u, 3u, 500u, 2u, 0 },
  { 983040000u, 4u, 655u, 2u, 23592 },
  { 955520000u, 3u, 478u, 2u, -15730 },
  { 903168000u, 6u, 903u, 2u, 11009 },
  { 900000000u, 2u, 300u, 2u, 0 },
  { 850000000u, 3u, 425u, 2u, 0 },
  { 816000000u, 2u, 272u, 2u, 0 },
  { 786432000u, 2u, 262u, 2u, 9437 },
  { 786000000u, 1u, 131u, 2u, 0 },
  { 785560000u, 3u, 393u, 2u, -14419 },
  { 722534400u, 8u, 963u, 2u, 24850 },
  { 600000000u, 2u, 200u, 2u, 0 },
  { 594000000u, 2u, 198u, 2u, 0 },
  { 408000000u, 2u, 272u, 3u, 0 },
  { 312000000u, 2u, 208u, 3u, 0 },
  { 216000000u, 2u, 288u, 4u, 0 },
  { 100000000u, 3u, 400u, 5u, 0 },
  { 96000000u, 2u, 256u, 5u, 0 },
};

// V0PLL 与 dclk_vop0_src 的整数分频选一个组合：输出不超过 600 MHz、相对误差不超过 0.5%，取误差最小者，
// 误差相同时取分频小者，再相同取表里靠前者。像素时钟超过 600 000 kHz、为 0 或 Out 为空时返回 0（不可得）。
// 误差按"实际 dclk 与目标像素时钟之差的绝对值"比较（目标是定值，比差值与比相对误差等价，整数运算不丢精度）。
// 只按误差最小挑会挑到大分频的组合（例如 108 000 kHz 也能由 1 188 MHz 分频 11 得到），点亮的时序精度相同，
// 却多耗一级分频；差分频是硬件允许的取值更小，规则因此先比误差再比分频。
uint32_t
RkgDispCalcV0pllPick (uint32_t ClockKhz, RKG_DISP_V0PLL_PICK *Out)
{
  uint32_t Count = (uint32_t)(sizeof(RkgDispCalcV0pllRates) / sizeof(RkgDispCalcV0pllRates[0]));
  uint64_t Tgt;
  uint64_t BestDiff = 0ull;
  uint32_t BestDiv = 0u;
  uint32_t BestIndex = 0u;
  uint32_t Found = 0u;
  uint32_t I;
  uint32_t Div;
  uint64_t Dclk;
  uint64_t Diff;

  if (Out == NULL || ClockKhz == 0u || ClockKhz > RKG_DISP_V0PLL_CLOCK_MAX_KHZ) {
    return 0u;
  }
  Tgt = (uint64_t)ClockKhz * 1000ull;
  for (I = 0u; I < Count; I++) {
    for (Div = 1u; Div <= RKG_DISP_V0PLL_DIV_MAX; Div++) {
      Dclk = (uint64_t)RkgDispCalcV0pllRates[I].RateHz / (uint64_t)Div;
      if (Dclk > RKG_DISP_V0PLL_DCLK_MAX_HZ) {
        continue;                                // 超过 DP 接口的 dclk 上限：这个分频不可用
      }
      Diff = (Dclk > Tgt) ? (Dclk - Tgt) : (Tgt - Dclk);
      if (Diff * (uint64_t)RKG_DISP_V0PLL_ERR_DEN > Tgt) {
        continue;                                // 相对误差超过 0.5%
      }
      if (Found != 0u && (Diff > BestDiff || (Diff == BestDiff && Div >= BestDiv))) {
        continue;                                // 误差更大，或误差相同而分频不小于已选中的那个
      }
      Found = 1u;
      BestDiff = Diff;
      BestDiv = Div;
      BestIndex = I;
    }
  }
  if (Found == 0u) {
    return 0u;
  }
  Out->Rate = RkgDispCalcV0pllRates[BestIndex];
  Out->Div = BestDiv;
  Out->DclkHz = (uint32_t)((uint64_t)Out->Rate.RateHz / (uint64_t)BestDiv);
  Out->ErrPpm = (uint32_t)(((BestDiff * 1000000ull) + Tgt / 2ull) / Tgt);
  return 1u;
}

// 视频端口的 dclk 与两个分频，照 rk3588_calc_cru_cfg 的 DP 分支：dclk_out = 像素时钟 ÷ 4（4:2:0 ÷ 8），dclk 取
// dclk_out 的 4、2、1 倍中不超过 600 MHz 的最大者（rk3588_calc_dclk），core 分频 = dclk ÷（像素时钟 ÷ 4），
// out 分频 = dclk ÷ dclk_out，两个分频都写成 log2 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1546-1556、
// :1612-1624、:1650-1654]。按 Hz 算、截成 kHz 给出：参考在 Hz 上做整数除法与移位，本驱动同一处取整。
// 像素时钟为 0、dclk 高过 600 MHz（参考报 "dclk_out_rate out of range"）、core 分频不足 1（像素时钟超过 2.4 GHz，
// 参考的整数除法同样是 0）或两个分频不是 2 的幂时返回 0，三个出参不动。
uint32_t
RkgDispCalcDpDclk (uint32_t PixelKhz, uint32_t Encoding, uint32_t *DclkKhz, uint32_t *CoreDivLog2, uint32_t *OutDivLog2)
{
  uint64_t PixHz;
  uint64_t CoreRate;
  uint64_t OutRate;
  uint64_t CoreDiv;
  uint64_t Rate;
  uint64_t Dclk = 0ull;
  uint32_t Mul;
  uint32_t CoreLog = 0u;
  uint32_t OutLog = 0u;

  if ((DclkKhz == NULL) || (CoreDivLog2 == NULL) || (OutDivLog2 == NULL) || (PixelKhz == 0u)) {
    return 0u;
  }
  PixHz    = (uint64_t)PixelKhz * 1000ull;
  CoreRate = PixHz >> 2;                                  // 所有编码相同：dclk_core = 像素时钟 ÷ 4
  OutRate  = (Encoding == RKG_DISP_WIRE_YUV420) ? (PixHz >> 3) : (PixHz >> 2);
  if (OutRate == 0ull) {
    return 0u;
  }
  for (Mul = 4u; Mul != 0u; Mul >>= 1) {
    if ((OutRate * (uint64_t)Mul) <= (uint64_t)RKG_DISP_V0PLL_DCLK_MAX_HZ) {
      Dclk = OutRate * (uint64_t)Mul;
      break;
    }
  }
  if (Dclk == 0ull) {
    return 0u;                                            // dclk_out 的 1 倍也超过 600 MHz
  }
  CoreDiv = Dclk / CoreRate;
  if (CoreDiv == 0ull) {
    return 0u;                                            // 像素时钟超过 2.4 GHz：core 分频不足 1
  }
  for (Rate = CoreDiv; Rate > 1ull; Rate >>= 1) {
    if ((Rate & 1ull) != 0ull) {
      return 0u;                                          // 不是 2 的幂：硬件没有这个分频，防御
    }
    CoreLog++;
  }
  for (Rate = (uint64_t)Mul; Rate > 1ull; Rate >>= 1) {
    OutLog++;
  }
  *DclkKhz     = (uint32_t)(Dclk / 1000ull);
  *CoreDivLog2 = CoreLog;
  *OutDivLog2  = OutLog;
  return 1u;
}

// 位图（按 VIC 索引）里这一位是否置起；VIC 0 不是合法 VIC。定义在本文件后面（与 HDMI 的线路格式位同一份查表），
// 这里先声明：DP 的线路格式位要按 VIC 查 Y420CMDB 与 Y420VDB。
static uint32_t RkgDispCalcWireVicBit (const uint8_t *Map, uint32_t Vic);

// 这条模式报给系统的线路格式位（见 dispout_calc.h 的"目标 2（DP）的线路格式位"一节）。八种格式按参考的输出格式表
// 从高优先级到低优先级的次序逐条判 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/
// dw-dp.c:1755-1797、:390-399]：RGB 10、RGB 8、4:4:4 10、4:4:4 8、4:2:2 10、4:2:2 8、4:2:0 10、4:2:0 8。
// 每条的六项条件与 .h 里的①～⑥一致；每像素位数取参考的 output_fmts（RGB 与 4:4:4 的 8 位 24、10 位 30；
// 4:2:2 的 8 位 16、10 位 20；4:2:0 的 8 位 12、10 位 15）。开关 WireFormat 的 1、2、3 只留所选的一组；那一组一位
// 也没有时仍报 RGB（桌面要点得亮），与 HDMI 的 RkgDispCalcWireFormat 同一做法。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDpWireFormat (const RKG_DISP_DP_WIRE_IN *In)
{
  static const uint32_t Encoding[8] = { RKG_DISP_WIRE_RGB,  RKG_DISP_WIRE_RGB,  RKG_DISP_WIRE_YUV444,
                                        RKG_DISP_WIRE_YUV444, RKG_DISP_WIRE_YUV422, RKG_DISP_WIRE_YUV422,
                                        RKG_DISP_WIRE_YUV420, RKG_DISP_WIRE_YUV420 };
  static const uint32_t Bits[8] = { 10u, 8u, 10u, 8u, 10u, 8u, 10u, 8u };
  static const uint32_t Bpp[8] = { 30u, 24u, 30u, 24u, 20u, 16u, 15u, 12u };
  static const uint32_t Shift[4] = { RKG_DISP_WIRE_SHIFT_RGB, RKG_DISP_WIRE_SHIFT_Y422, RKG_DISP_WIRE_SHIFT_Y444,
                                     RKG_DISP_WIRE_SHIFT_Y420 };   // 下标是编码的取值：RGB 0、YUV422 1、YUV444 2、YUV420 3
  uint32_t            Group[4] = { 0u, 0u, 0u, 0u };
  uint32_t            MaxBpc = 8u;
  uint32_t            C444 = 0u;
  uint32_t            C422 = 0u;
  uint32_t            Cmdb = 0u;
  uint32_t            Vdb = 0u;
  uint32_t            DclkKhz = 0u;
  uint32_t            CoreLog = 0u;
  uint32_t            OutLog = 0u;
  RKG_DISP_V0PLL_PICK Pick;
  uint32_t            Out;
  uint32_t            Sel;
  uint32_t            I;

  if (In == NULL) {
    return 0u;
  }
  if (In->Info != NULL) {
    // 位深上限：开关 DeepColor 非 0 时取 EDID 1.4 的数字输入位深；1.4 的显式声明优先，6/8 位时不看下面的回退。
    // 数字位深字段为 0（EDID 1.3 的基本块没有这一字段，经转接桥透传时解析结果就是 0）时按深色能力回退：
    // HDMI VSDB 的 DC_30BIT，或 CTA HDR 静态元数据块声明的 ST2084 传递特性，任一成立即按 10 位报
    // （EDID 1.3 的 HDR 显示器靠这两项声明 10 位能力，否则上限卡在 8 位、系统拒绝激活 HDR）。
    // 其余情况（DeepColor 为 0、模拟输入、未声明任何深色能力）仍按 8 位。
    // 显示器声明的位深低于 8（1.4 的位深码只有 6 这一档）时仍按 8 位：本驱动只出 8 位与 10 位两种线路位深，
    // 而 6 位的面板收 8 位的信号是常态。不夹住的话上限 6 会把 8 位与 10 位都挡在①之外，这条模式一种编码也报
    // 不出来（RkgDispCalcDpModeOkEx 回 DPMODE_FORMAT），目标 2 的模式表整表为空、报不出任何模式。
    if (In->DeepColor != 0u) {
      if (In->Info->DigitalBpc > MaxBpc) {
        MaxBpc = In->Info->DigitalBpc;
      } else if ((In->Info->DigitalBpc == 0u) &&
                 ((In->Info->VsdbDc30Bit != 0u) ||
                  ((In->Info->HasCtaHdrStatic != 0u) && (In->Info->CtaHdrSt2084 != 0u)))) {
        MaxBpc = 10u;
      }
    }
    // 4:4:4 与 4:2:2 的两位：EDID 1.4 特性字节与 CTA 头任一置位即算支持（HDMI 的目标模式集只看 CTA 头，
    // DP 按参考把 1.4 的特性字节也算上）。
    C444 = ((In->Info->Edid14Ycbcr444 != 0u) || (In->Info->CtaYcbcr444 != 0u)) ? 1u : 0u;
    C422 = ((In->Info->Edid14Ycbcr422 != 0u) || (In->Info->CtaYcbcr422 != 0u)) ? 1u : 0u;
    if (In->Vic != 0u) {
      Cmdb = RkgDispCalcWireVicBit(In->Info->Y420CmdbVic, In->Vic);
      Vdb  = RkgDispCalcWireVicBit(In->Info->Y420VdbVic, In->Vic);
    }
  }
  for (I = 0u; I < 8u; I++) {
    if (Bits[I] > MaxBpc) {
      continue;                                          // ①
    }
    if ((In->SetTimings == 0u) &&
        !((Encoding[I] == RKG_DISP_WIRE_RGB) && (Bits[I] == 8u))) {
      continue;                                          // SetTimings 为 0 时只判 RGB 8 位
    }
    if ((Encoding[I] == RKG_DISP_WIRE_YUV444) && (C444 == 0u)) {
      continue;                                          // ②
    }
    if ((Encoding[I] == RKG_DISP_WIRE_YUV422) && (C422 == 0u)) {
      continue;                                          // ②
    }
    if (Encoding[I] == RKG_DISP_WIRE_YUV420) {
      if ((Cmdb == 0u) && (Vdb == 0u)) {
        continue;                                        // ②：Y420CMDB 与 Y420VDB 都没列出这条模式
      }
      if ((In->VscOk == 0u) || (In->SetTimings == 0u)) {
        continue;                                        // ③
      }
    } else if (Vdb != 0u) {
      continue;                                          // ④：只支持 4:2:0 的模式
    }
    if (((uint64_t)In->PixelKhz * (uint64_t)Bpp[I]) >
        ((uint64_t)In->Lanes * (uint64_t)In->MaxRateKhz * 8ull)) {
      continue;                                          // ⑤
    }
    if ((RkgDispCalcDpDclk(In->PixelKhz, Encoding[I], &DclkKhz, &CoreLog, &OutLog) == 0u) ||
        (RkgDispCalcV0pllPick(DclkKhz, &Pick) == 0u)) {
      continue;                                          // ⑥
    }
    Group[Encoding[I]] |= (Bits[I] == 10u) ? RKG_DISP_WIRE_BITS_10 : RKG_DISP_WIRE_BITS_08;
  }
  Out = (Group[RKG_DISP_WIRE_RGB] << Shift[RKG_DISP_WIRE_RGB]) |
        (Group[RKG_DISP_WIRE_YUV444] << Shift[RKG_DISP_WIRE_YUV444]) |
        (Group[RKG_DISP_WIRE_YUV422] << Shift[RKG_DISP_WIRE_YUV422]) |
        (Group[RKG_DISP_WIRE_YUV420] << Shift[RKG_DISP_WIRE_YUV420]);
  Sel = (In->WireFormat == RKG_DISP_WIRE_SWITCH_PREF444)   ? RKG_DISP_WIRE_YUV444
        : ((In->WireFormat == RKG_DISP_WIRE_SWITCH_PREF422) ? RKG_DISP_WIRE_YUV422
        : ((In->WireFormat == RKG_DISP_WIRE_SWITCH_PREF420) ? RKG_DISP_WIRE_YUV420 : 0xFFFFFFFFu));
  if (Sel < 4u) {
    Out = (Group[Sel] != 0u) ? (Group[Sel] << Shift[Sel]) : (Group[RKG_DISP_WIRE_RGB] << Shift[RKG_DISP_WIRE_RGB]);
  }
  return Out;
}

// 一条 EDID 模式换成 DP 控制器要的时序。三个行消隐段按 EDID 的列号拆开：行前肩 = HSyncStart - HDisplay、
// 行同步 = HSyncEnd - HSyncStart、行后肩 = HTotal - HSyncEnd；场方向同理。列号倒挂的输入按 0 记，不出现负数。
// 隔行位原样转交：DP 的判据（RkgDpCalcTimingCheck）第一条就按它回隔行的原因，目标 2 的模式表据此丢掉隔行项。
void
RkgDispCalcDpTimingFromMode (const RKG_DISP_EDID_MODE *Mode, RKG_DP_TIMING *Out)
{
  static const RKG_DP_TIMING Zero = { 0u };

  if (Out == NULL) {
    return;
  }
  if (Mode == NULL) {
    *Out = Zero;
    return;
  }
  Out->ClockKhz = Mode->ClockKhz;
  Out->HActive = Mode->HDisplay;
  Out->HFrontPorch = (Mode->HSyncStart > Mode->HDisplay) ? (uint32_t)(Mode->HSyncStart - Mode->HDisplay) : 0u;
  Out->HSync = (Mode->HSyncEnd > Mode->HSyncStart) ? (uint32_t)(Mode->HSyncEnd - Mode->HSyncStart) : 0u;
  Out->HBackPorch = (Mode->HTotal > Mode->HSyncEnd) ? (uint32_t)(Mode->HTotal - Mode->HSyncEnd) : 0u;
  Out->VActive = Mode->VDisplay;
  Out->VFrontPorch = (Mode->VSyncStart > Mode->VDisplay) ? (uint32_t)(Mode->VSyncStart - Mode->VDisplay) : 0u;
  Out->VSync = (Mode->VSyncEnd > Mode->VSyncStart) ? (uint32_t)(Mode->VSyncEnd - Mode->VSyncStart) : 0u;
  Out->VBackPorch = (Mode->VTotal > Mode->VSyncEnd) ? (uint32_t)(Mode->VTotal - Mode->VSyncEnd) : 0u;
  Out->HSyncPositive = Mode->HSyncPositive;
  Out->VSyncPositive = Mode->VSyncPositive;
  Out->Interlaced = Mode->Interlaced;
}

// 一条时序能不能作为目标 2 的模式：按上面那一节的次序判，第一条不满足即回该原因（RKG_DISP_DPMODE_*）。
// Lanes 与 MaxRateKhz 是本次可用的通道数与最高链路速率（连接器 DpLanes 与 DPCD MAX_LANE_COUNT 的较小值、
// HBR3 与 DPCD MAX_LINK_RATE 的较小值）。本入口只按 RGB 8 位判：它不带 EDID 能力快照（按"没有 EDID"算）。
// 接上处置与报给系统的模式表已改用带 EDID 的 RkgDispCalcDpModesEx；本入口留给旧调用方与单测。
uint32_t
RkgDispCalcDpModeOk (const RKG_DP_TIMING *Timing, uint32_t Lanes, uint32_t MaxRateKhz)
{
  RKG_DISP_DP_WIRE_IN Wire;

  memset(&Wire, 0, sizeof(Wire));
  Wire.Lanes = Lanes;
  Wire.MaxRateKhz = MaxRateKhz;
  Wire.SetTimings = 1u;                            // 只看这个像素时钟有没有编码放得下，与开关无关
  return RkgDispCalcDpModeOkEx(Timing, &Wire);
}

// 同上，按这份快照判：显示器的 EDID 能力、开关与对端的 VSC 能力都在 In 里，Vic 由调用方按模式填。
// 判据的次序：时序的六条（与 DP 控制器同一组）→ 视频端口的 dclk 与 V0PLL → 线路格式位不为 0。
// 时钟那条先判（按 RGB，像素时钟最高的一种编码），把"时钟给不出"与"一种编码也报不出来"分成两个原因写进日志；
// 逐格式的同一个判定在 RkgDispCalcDpWireFormat 里另有一次（设计判断的第 ⑥ 条），两处结果一致。
uint32_t
RkgDispCalcDpModeOkEx (const RKG_DP_TIMING *Timing, const RKG_DISP_DP_WIRE_IN *In)
{
  RKG_DISP_DP_WIRE_IN    Wire;
  RKG_DISP_V0PLL_PICK    Pick;
  uint32_t               DclkKhz = 0u;
  uint32_t               CoreLog = 0u;
  uint32_t               OutLog = 0u;
  uint32_t               Why;

  if (Timing == NULL) {
    return RKG_DISP_DPMODE_EMPTY;
  }
  Why = RkgDpCalcTimingCheck(Timing);
  if (Why != RKG_DP_TIMING_OK) {
    return Why;                                  // 隔行、尺寸、行消隐三段：与写视频参数同一组原因码
  }
  if ((RkgDispCalcDpDclk(Timing->ClockKhz, RKG_DISP_WIRE_RGB, &DclkKhz, &CoreLog, &OutLog) == 0u) ||
      (RkgDispCalcV0pllPick(DclkKhz, &Pick) == 0u)) {
    return RKG_DISP_DPMODE_CLOCK;
  }
  if (In == NULL) {
    return RKG_DISP_DPMODE_FORMAT;               // 没有链路快照：一位也报不出来
  }
  Wire = *In;
  Wire.PixelKhz = Timing->ClockKhz;              // 这条模式自己的像素时钟，快照里的那一格不用
  if (RkgDispCalcDpWireFormat(&Wire) == 0u) {
    return RKG_DISP_DPMODE_FORMAT;
  }
  return RKG_DISP_DPMODE_OK;
}

// 上面那些原因码的说明，写进日志。
const char *
RkgDispCalcDpModeWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_DPMODE_OK:
      return "usable";
    case RKG_DISP_DPMODE_INTERLACED:
      return "interlaced";
    case RKG_DISP_DPMODE_TOO_LARGE:
      return "active area larger than 4096x2304";
    case RKG_DISP_DPMODE_HFP_ODD:
      return "h front porch is odd";
    case RKG_DISP_DPMODE_HSYNC:
      return "h sync shorter than 9 pixels";
    case RKG_DISP_DPMODE_HBP:
      return "h back porch shorter than 16 pixels";
    case RKG_DISP_DPMODE_EMPTY:
      return "pixel clock or active area is zero";
    case RKG_DISP_DPMODE_FORMAT:
      return "no encodable format";
    case RKG_DISP_DPMODE_CLOCK:
      return "the video port cannot give the dclk";
    default:
      return "unknown";
  }
}

// 目标 2 的模式表，不带 EDID 能力快照的入口（旧调用方与单测用，见 RkgDispCalcDpModeOk 的说明）：只判这个像素时钟
// 有没有一种编码放得下、视频端口给不给得出 dclk，编码按 RGB 8 位这一档算。
uint32_t
RkgDispCalcDpModes (const RKG_DISP_EDID_MODE *In, uint32_t Count, uint32_t Lanes, uint32_t MaxRateKhz,
                    RKG_DISP_EDID_MODE *Out, uint32_t Max, uint32_t *Reasons)
{
  RKG_DISP_DP_WIRE_IN Wire;

  memset(&Wire, 0, sizeof(Wire));
  Wire.Lanes = Lanes;
  Wire.MaxRateKhz = MaxRateKhz;
  Wire.SetTimings = 1u;
  return RkgDispCalcDpModesEx(In, Count, &Wire, Out, Max, Reasons);
}

// 目标 2 的模式表：按 EDID 的先后留下通过 RkgDispCalcDpModeOkEx 的模式，最多写 Out 的前 Max 项。返回值是合格的
// 模式条数，可以大于 Max（调用方只取前 Max 项）。不回落 1080p60：
// 一条都不剩时表为空，目标 2 报不出模式（接上处置据此不报告连接）。Reasons 非空时先清零，再按原因码累计丢掉的
// 条数（下标是 RKG_DISP_DPMODE_*，长度 RKG_DISP_DPMODE_COUNT），日志据此写出为什么丢掉。Out 为空、Max 为 0、
// Count 非 0 而 In 为空、Wire 为空时返回 0。Wire 里这条模式自己的像素时钟与 VIC 由本函数按 In[] 覆盖。
uint32_t
RkgDispCalcDpModesEx (const RKG_DISP_EDID_MODE *In, uint32_t Count, const RKG_DISP_DP_WIRE_IN *Wire,
                      RKG_DISP_EDID_MODE *Out, uint32_t Max, uint32_t *Reasons)
{
  RKG_DISP_DP_WIRE_IN Use;
  RKG_DP_TIMING       Timing;
  uint32_t            N = 0u;
  uint32_t            Why;
  uint32_t            I;

  if (Reasons != NULL) {
    for (I = 0u; I < RKG_DISP_DPMODE_COUNT; I++) {
      Reasons[I] = 0u;
    }
  }
  if (Out == NULL || Max == 0u || Wire == NULL || (Count != 0u && In == NULL)) {
    return 0u;
  }
  for (I = 0u; I < Count; I++) {
    RkgDispCalcDpTimingFromMode(&In[I], &Timing);
    Use = *Wire;
    Use.PixelKhz = (uint32_t)In[I].ClockKhz;
    Use.Vic = (uint32_t)In[I].Vic;
    Why = RkgDispCalcDpModeOkEx(&Timing, &Use);
    if (Why != RKG_DISP_DPMODE_OK) {
      if (Reasons != NULL && Why < RKG_DISP_DPMODE_COUNT) {
        Reasons[Why]++;
      }
      continue;
    }
    if (N < Max) {
      Out[N] = In[I];
    }
    N++;
  }
  return N;
}

// 目标 2 的链路守护这一拍要不要调 RkgDpWatch。Trained 是链路训练已通过（1）与否，SinceMs 是距上一次守护的毫秒数
// （0 = 刚刚守护过），Seq 是这一拍的 IrqHpdSeq，LastSeq 是上一次守护看到的序号。IRQ_HPD 序号一有变化（按无符号
// 差值判，0xFFFFFFFF → 0 也算增加）就立即读；否则训练通过之后每 RKG_DISP_DP_WATCH_PERIOD_MS 读一次。训练没有通过时
// 既没有链路可读也没有 SinkGone 可判，除非序号变化（调用时 RkgDpWatch 自己按未上电或未训练直接返回）。纯函数。
uint32_t
RkgDispCalcDpWatchDue (uint32_t Trained, uint32_t SinceMs, uint32_t Seq, uint32_t LastSeq)
{
  if ((uint32_t)(Seq - LastSeq) != 0u) {
    return 1u;
  }
  if (Trained == 0u) {
    return 0u;
  }
  return (SinceMs >= RKG_DISP_DP_WATCH_PERIOD_MS) ? 1u : 0u;
}

// 一条模式报告给系统的刷新率，单位毫赫（像素时钟 × 1000 / 总列 × 总行，向下取整；隔行乘 2 得场频）。
// 时序不可用（RkgDispCalcSignalFromMode 返回 0）或 Mode 为空时返回 0。只用于比较两条模式的刷新率谁更接近。
// 直接按模式的像素时钟与总尺寸算，不经过 RKG_DISP_SIGNAL_KEY 的有理数刷新率：那一组对隔行的口径另行处理。
uint64_t
RkgDispCalcModeMilliHz (const RKG_DISP_EDID_MODE *Mode)
{
  RKG_DISP_SIGNAL_KEY Key;
  uint64_t            Div;
  uint64_t            Mhz;

  if (RkgDispCalcSignalFromMode(Mode, &Key) == 0u) {
    return 0u;
  }
  Div = (uint64_t)Mode->HTotal * (uint64_t)Mode->VTotal;
  if (Div == 0u) {
    return 0u;
  }
  Mhz = (uint64_t)Mode->ClockKhz * 1000000ull;
  if (Mode->Interlaced != 0u) {
    Mhz += Mhz;
  }
  return Mhz / Div;
}

// 源模式已 pin 时目标模式集的次序与首选（纯函数，任意 IRQL）。目标模式的 Preference 由驱动按这条路径源上 pin 住的
// 模式判定："Predicate specifying whether this mode is preferred by the adapter given the mode pinned on the source of
// the respective present path" [SDK: d3dkmdt.h D3DKMDT_VIDPN_TARGET_MODE.Preference]；目标模式集只有第一条标 preferred（RkgDispAddTargetModes）。
// 规则：Modes 里与源同宽高（SrcW × SrcH）的条目是显示器支持、不用缩放的时序。有这样的条目时，挑一条挪到第一位，
// 其余保持原顺序；Edid 非空时与 Modes 逐条对齐，同步挪。同宽高有几条（例如 1920×1080 的 120、60、50 Hz）时取刷新率
// 与 Ref（目标模式表的第一条，即显示器或固件的首选模式）最接近的一条，距离相同取靠前的；Ref 为空、Edid 为空或时序
// 不可用时按表的顺序取第一条同宽高的（时序不可用的条目排在可用的之后）。
// 回选中那条在表中的原下标（0 表示它本来就在第一位）。没有同宽高的条目、源宽高为 0、Modes 为空或 Count 为 0 时表不动，
// 返回 RKG_DISP_MODE_NO_MATCH：系统按首选（表的第一条）与缩放选目标模式，与源没 pin 时相同。
uint32_t
RkgDispCalcTargetOrderForSource (uint32_t SrcW, uint32_t SrcH, const RKG_DISP_EDID_MODE *Ref,
                                 RKG_DISP_MODE_DESC *Modes, RKG_DISP_EDID_MODE *Edid, uint32_t Count)
{
  RKG_DISP_MODE_DESC KeepMode;
  RKG_DISP_EDID_MODE KeepEdid = { 0 };
  uint64_t           RefMhz;
  uint64_t           Mhz;
  uint64_t           Dist;
  uint64_t           BestDist = 0u;
  uint32_t           Best = RKG_DISP_MODE_NO_MATCH;
  uint32_t           I;

  if (Modes == NULL || Count == 0u || SrcW == 0u || SrcH == 0u) {
    return RKG_DISP_MODE_NO_MATCH;
  }
  RefMhz = (Edid != NULL) ? RkgDispCalcModeMilliHz(Ref) : 0u;
  for (I = 0u; I < Count; I++) {
    if (Modes[I].Width != SrcW || Modes[I].Height != SrcH) {
      continue;
    }
    if (RefMhz == 0u) {
      Dist = 0u;                                   // 没有可比的刷新率：按表的顺序取第一条
    } else {
      Mhz = RkgDispCalcModeMilliHz(&Edid[I]);
      if (Mhz == 0u) {
        Dist = 0xFFFFFFFFFFFFFFFFull;              // 时序不可用：排在可用的之后
      } else {
        Dist = (Mhz >= RefMhz) ? (Mhz - RefMhz) : (RefMhz - Mhz);
      }
    }
    if (Best == RKG_DISP_MODE_NO_MATCH || Dist < BestDist) {
      Best = I;
      BestDist = Dist;
    }
  }
  if (Best == RKG_DISP_MODE_NO_MATCH || Best == 0u) {
    return Best;
  }
  // 选中的那条挪到第一位，前面的各后移一位，其余次序不变。
  KeepMode = Modes[Best];
  if (Edid != NULL) {
    KeepEdid = Edid[Best];
  }
  for (I = Best; I > 0u; I--) {
    Modes[I] = Modes[I - 1u];
    if (Edid != NULL) {
      Edid[I] = Edid[I - 1u];
    }
  }
  Modes[0] = KeepMode;
  if (Edid != NULL) {
    Edid[0] = KeepEdid;
  }
  return Best;
}

// 系统把一个有理数刷新率归到的整数赫兹，照 dxgkrnl 的 DmmMapVSyncFromRationalToInteger：先四舍五入（余数不小于
// 分母的一半时进一）；落在 N × 1000/1001（N = 120、72、60、48、30、24）的 ±0.05% 之内时改取向下取整，所以 59.94 Hz
// 归 59、60.015 Hz 归 60。分母为 0 时返回 0。纯函数，任意 IRQL。
// dxgkrnl 对隔行（扫描次序 2、3）的结果再减半；驱动的 EDID 解析已滤掉隔行时序，这里不处理。
uint32_t
RkgDispCalcRefreshInt (uint32_t Num, uint32_t Den)
{
  static const uint32_t kNtsc[6] = { 120000u, 72000u, 60000u, 48000u, 30000u, 24000u };   // 分母都是 1001
  uint64_t              Q;
  uint64_t              R;
  uint64_t              F;
  uint32_t              I;

  if (Den == 0u) {
    return 0u;
  }
  Q = (uint64_t)Num / Den;
  R = (uint64_t)Num % Den;
  F = ((uint64_t)Num * 100000ull) / Den;
  for (I = 0u; I < 6u; I++) {
    if (F >= ((uint64_t)kNtsc[I] * 99950ull) / 1001ull && F <= ((uint64_t)kNtsc[I] * 100050ull) / 1001ull) {
      return (uint32_t)Q;
    }
  }
  return (uint32_t)((R < (uint64_t)Den - R) ? Q : Q + 1u);
}

// 系统比较两个刷新率是否相同时用的值：分子 × 100000 / 分母向下取整（dxgkrnl 的 IsFreqWithinToleranceRange 容差
// 为 0 时就是比这两个整数相等），即按 0.00001 Hz 截断。分母为 0 时返回 0。纯函数，任意 IRQL。
uint64_t
RkgDispCalcRefreshKey (uint32_t Num, uint32_t Den)
{
  if (Den == 0u) {
    return 0u;
  }
  return ((uint64_t)Num * 100000ull) / Den;
}

// 源模式已 pin 时，从目标模式集里去掉会把与源同尺寸的时序"挤掉"的条目（纯函数，任意 IRQL）。
// 系统的规则（dxgkrnl 26100 反汇编与开发板 DxgDiagnostics 的 BML_PACKET，见 vidpn 设计文档"系统挑目标模式与缩放的
// 规则"）：只改桌面分辨率时，系统从自己的显示模式列表里取"源尺寸、整数赫兹、缩放"那一项的有理数刷新率，作为路径的
// 刷新率约束；这一项由同一整数赫兹下各条目标时序合成，只带其中一条的有理数刷新率；挑目标时只留刷新率与约束按
// 0.00001 Hz 相同的目标。约束取到一条刷新率与同尺寸时序不同的时序（Linkr 的 1360×768@60.015 对 1280×720@60）时，
// 同尺寸的时序与显示器首选的时序都被滤掉，系统只能选那一条。
// 规则：Modes 里有与源同宽高（SrcW × SrcH）、时序可用的条目时，其它尺寸的条目若整数赫兹（RkgDispCalcRefreshInt）
// 与某条同尺寸时序相同、而按系统的比较值（RkgDispCalcRefreshKey）与所有同整数赫兹的同尺寸时序都不同，就去掉；
// 其余条目保持原顺序，Edid 与 Modes 逐条对齐、同步前移。
// 与 Pref（目标模式表的第一条，显示器或固件的首选模式）是同一条时序（RkgDispCalcModeSame）的条目不去掉：留下它，
// 那一项的约束只能取到首选时序或同尺寸时序的值；取到首选的值时，其它冲突的时序已去掉，过约束的只有首选那一条，
// 系统仍在"同尺寸或首选"之间选，少去掉一条副作用更小。
// 不动的情形：源宽高与 Pref 相同（系统对首选尺寸另有首选显示器模式这一路，开发板上原生分辨率选得对，改前改后回答
// 相同）；表里没有同尺寸的可用时序（系统只能缩放）；Edid 或 Pref 为空（接管模式没有逐条时序）；时序不可用的条目
// 不去掉。
// 回去掉之后的条数；*Dropped（可为空）回去掉的条数。参数无效时回 Count、*Dropped 为 0。
uint32_t
RkgDispCalcTargetDropForSource (uint32_t SrcW, uint32_t SrcH, const RKG_DISP_EDID_MODE *Pref,
                                RKG_DISP_MODE_DESC *Modes, RKG_DISP_EDID_MODE *Edid, uint32_t Count,
                                uint32_t *Dropped)
{
  RKG_DISP_SIGNAL_KEY Key;
  uint32_t            Int[RKG_DISP_EDID_MAX_MODES];
  uint64_t            Fk[RKG_DISP_EDID_MAX_MODES];
  uint32_t            Ok[RKG_DISP_EDID_MAX_MODES];
  uint32_t            Same[RKG_DISP_EDID_MAX_MODES];
  uint32_t            N = 0u;
  uint32_t            I;
  uint32_t            J;

  if (Dropped != NULL) {
    *Dropped = 0u;
  }
  if (Modes == NULL || Edid == NULL || Pref == NULL || Count == 0u || Count > RKG_DISP_EDID_MAX_MODES ||
      SrcW == 0u || SrcH == 0u || (Pref->HDisplay == SrcW && Pref->VDisplay == SrcH)) {
    return Count;
  }
  for (I = 0u; I < Count; I++) {
    Ok[I] = RkgDispCalcSignalFromMode(&Edid[I], &Key);
    Int[I] = (Ok[I] != 0u) ? RkgDispCalcRefreshInt(Key.VSyncNum, Key.VSyncDen) : 0u;
    Fk[I] = (Ok[I] != 0u) ? RkgDispCalcRefreshKey(Key.VSyncNum, Key.VSyncDen) : 0u;
    Same[I] = (Ok[I] != 0u && Modes[I].Width == SrcW && Modes[I].Height == SrcH) ? 1u : 0u;
  }
  for (I = 0u; I < Count; I++) {
    uint32_t Clash = 0u;   // 有同整数赫兹的同尺寸时序
    uint32_t Match = 0u;   // 其中有一条按系统的比较值相同

    if (Ok[I] != 0u && Same[I] == 0u && RkgDispCalcModeSame(&Edid[I], Pref) == 0u) {
      for (J = 0u; J < Count; J++) {
        if (Same[J] != 0u && Int[J] == Int[I]) {
          Clash = 1u;
          if (Fk[J] == Fk[I]) {
            Match = 1u;
          }
        }
      }
    }
    if (Clash != 0u && Match == 0u) {
      continue;
    }
    if (N != I) {
      Modes[N] = Modes[I];
      Edid[N] = Edid[I];
    }
    N++;
  }
  if (Dropped != NULL) {
    *Dropped = Count - N;
  }
  return N;
}

// 固件点在第一个口上的那条时序拼成一条模式（RkgDispCalcPort0KeepFw 与目标 0 模式表排首选共用）：
// 像素时钟取快照时钟，有效宽高与总宽高取 Start 读回的 VP2 时序，只填 RkgDispCalcModeSame 比的这五项，其余清 0。
// 快照时钟为 0、读回不可用或不合理、固件设的是隔行时返回 0、Out 不写。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0FwMode (uint32_t SnapClockKhz, uint32_t TimingValid, uint32_t HTotalHsEnd, uint32_t HactStEnd,
                        uint32_t VTotalVsEnd, uint32_t VactStEnd, uint32_t DspCtrl, RKG_DISP_EDID_MODE *Out)
{
  RKG_DISP_EDID_MODE Fw = { 0 };
  uint32_t           Ht = 0u;
  uint32_t           Vt = 0u;
  uint32_t           Ha = 0u;
  uint32_t           Va = 0u;
  uint32_t           Il = 0u;

  if (Out == NULL || SnapClockKhz == 0u || TimingValid == 0u) {
    return 0u;
  }
  if (RkgDispCalcSignalFromTiming(HTotalHsEnd, HactStEnd, VTotalVsEnd, VactStEnd, DspCtrl, 0u, &Ht, &Vt, &Ha, &Va, NULL,
                                  NULL, NULL, &Il) == 0u || Il != 0u) {
    return 0u;
  }
  Fw.ClockKhz = SnapClockKhz;
  Fw.HDisplay = (uint16_t)Ha;
  Fw.HTotal = (uint16_t)Ht;
  Fw.VDisplay = (uint16_t)Va;
  Fw.VTotal = (uint16_t)Vt;
  *Out = Fw;
  return 1u;
}

// Commit 遇到 Port0AppliedValid = 0（启动后还没换过模式，或换模式失败后已按快照写回）时要不要重配第一个口。这时第一个口仍是
// 固件时序；要设的模式与它是同一条（RkgDispCalcModeSame：像素时钟、有效宽高、总宽高）就不写硬件、记成已生效。否则每次启动
// GPU 设备，第一次提交都按 1080p60 走一遍六步：PHY0 复位断一下信号，多一个失败点，停止设备时还要重走 PHY0。
// 固件时序 = 快照时钟 SnapClockKhz + Start 读回的 VP2 时序（TimingValid、四个时序寄存器与 DSP_CTRL）。返回 1 = 不重配；返回 0 =
// 正常换模式。AppliedValid 非 0（已换过模式，调用方另与 Port0Applied 比）、PhyTouched 非 0（PHY0 没回到快照的样子，硬件已不是
// 固件时序）、快照时钟为 0、读回不可用、固件设的是隔行，都返回 0。
uint32_t
RkgDispCalcPort0KeepFw (const RKG_DISP_EDID_MODE *Want, uint32_t AppliedValid, uint32_t PhyTouched, uint32_t SnapClockKhz,
                        uint32_t TimingValid, uint32_t HTotalHsEnd, uint32_t HactStEnd, uint32_t VTotalVsEnd,
                        uint32_t VactStEnd, uint32_t DspCtrl)
{
  RKG_DISP_EDID_MODE Fw;

  if (Want == NULL || AppliedValid != 0u || PhyTouched != 0u) {
    return 0u;
  }
  if (RkgDispCalcPort0FwMode(SnapClockKhz, TimingValid, HTotalHsEnd, HactStEnd, VTotalVsEnd, VactStEnd, DspCtrl, &Fw) ==
      0u) {
    return 0u;
  }
  return RkgDispCalcModeSame(Want, &Fw);
}

// Commit 沿用固件时序时要不要补写第一个口的位深结论行（"port 0 wire depth"）。位深结论行平时由点亮序列写；还没有生效
// 模式（启动后第一次提交，或失败写回之后）的提交沿用固件时序时（不论窗口是 1:1 只记录，还是要缩放只做第 6 步）不经
// 点亮，日志里就没有第一个口在出几位、为什么。这一次提交是驱动对第一个口线路格式的一次决定，补写一行，取值与点亮时
// 同一份（此时要出的与在出的相同，不同时提交已按换模式处理）。AppliedValid 是提交前的 Port0AppliedValid，KeepFwTiming 是调用方算出的"沿用固件时序"
// （RkgDispCalcPort0KeepFw 返回 1、第一个口没停在关输出态、线路格式相同），PowerOff 是第一个口显示器的电源状态。
// 返回 1 = 写；已换过模式（AppliedValid 非 0）、不沿用固件时序（换模式自己写）、显示器关着（线路不出图）都返回 0。
uint32_t
RkgDispCalcPort0WireNote (uint32_t AppliedValid, uint32_t KeepFwTiming, uint32_t PowerOff)
{
  return (AppliedValid == 0u && KeepFwTiming != 0u && PowerOff == 0u) ? 1u : 0u;
}

// ---- 硬件设不上请求的模式时 CommitVidPn 返回什么、硬件回到哪个模式 ---------------------------------------------------
// WDK 规定：AffectedVidPnSourceId = D3DDDI_ID_ALL 时整张 VidPn 是单事务，"the entire new VidPN must be made active or
// the entire current VidPN must remain active" [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/
// d3dkmddi/ns-d3dkmddi-_dxgkarg_commitvidpn]。下面五个函数把"哪个口换回、Commit 判不判失败"做成可在电脑上逐格核对的判据。

// 硬件设不上请求的模式时的判据，五个都是纯函数，任意 IRQL：
//   TestCommitFail：测试开关 DispTestCommitFail 对这一次换模式起不起作用（端口的位置位且不是换回提交前的模式时返回 1）。
//   Port1NextTry：第二个口换模式的下一次尝试（请求的模式 → 提交前的模式 → 1080p60），返回 RKG_DISP_P1TRY_*。
//   Port1TryResult：第二个口点亮了哪一次 → RKG_DISP_MODESET_*。
//   Port0Back：第一个口请求的模式失败之后怎样回到提交前的模式，返回 RKG_DISP_P0BACK_*。
//   CommitResult：各口的 RKG_DISP_MODESET_* 合成 Commit 的结论（1 = 提交失败），*BackMask 给要换回提交前模式的口。
// 测试开关 DispTestCommitFail 对这一次换模式起不起作用。Switch 是开关值，Port 是端口号，Back 非 0 表示这一次是换回提交前的
// 模式。端口的位（RKG_DISP_TEST_COMMIT_FAIL_PORT0 / _PORT1）置位且不是换回时返回 1；其余返回 0，端口号越界也返回 0。
uint32_t
RkgDispCalcTestCommitFail (uint32_t Switch, uint32_t Port, uint32_t Back)
{
  uint32_t Bit;

  if (Back != 0u) {
    return 0u;
  }
  if (Port == RKG_DISP_PORT0) {
    Bit = RKG_DISP_TEST_COMMIT_FAIL_PORT0;
  } else if (Port == RKG_DISP_PORT1) {
    Bit = RKG_DISP_TEST_COMMIT_FAIL_PORT1;
  } else {
    return 0u;
  }
  return ((Switch & Bit) != 0u) ? 1u : 0u;
}

// 测试开关 DispTestCommitFail 对第一个口上电路径这一次尝试起不起作用。Switch 是开关值，Port 是端口号，TryKind
// 是本次尝试类别（RKG_DISP_P1TRY_REQUEST 或 RKG_DISP_P1TRY_FALLBACK）。仅对第一个口生效：
//   * bit5（0x20，PORT0_PWRON_ALL）置位时，对 REQUEST 与 FALLBACK 均返回 1；
//   * bit4（0x10，PORT0_PWRON_REQ）置位时，仅对 REQUEST 返回 1，FALLBACK 返回 0；
//   * bit0..bit3 仅作用于 Commit，对上电路径一律返回 0；其余端口或未知 TryKind 返回 0。
uint32_t
RkgDispCalcTestPowerOnFail (uint32_t Switch, uint32_t Port, uint32_t TryKind)
{
  if (Port != RKG_DISP_PORT0) {
    return 0u;
  }
  if (TryKind != RKG_DISP_P1TRY_REQUEST && TryKind != RKG_DISP_P1TRY_FALLBACK) {
    return 0u;
  }
  if ((Switch & RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_ALL) != 0u) {
    return 1u;
  }
  if (TryKind == RKG_DISP_P1TRY_REQUEST && (Switch & RKG_DISP_TEST_COMMIT_FAIL_PORT0_PWRON_REQ) != 0u) {
    return 1u;
  }
  return 0u;
}

// 第二个口换模式的下一次尝试。Failed 是刚失败的那一次（RKG_DISP_P1TRY_*；RKG_DISP_P1TRY_NONE = 还没试过），回下一次要试的
// 那一种，RKG_DISP_P1TRY_NONE = 不再试。先后是：请求的模式 → 提交前的模式 Back → 1080p60 Fallback。
//   * Back 为空（提交前第二个口没有自己的输出，或这一次本身就是换回）或与请求的模式是同一条时序时跳过它。
//   * Fallback 为空（取不到 VIC 16）时跳过它；与 Back 是同一条时序时跳过它（换回那一次已经试过这一条）。
//   * 请求的模式就是 1080p60 且没有 Back 时仍按 1080p60 重做一次，与没有换回这一步之前相同。
uint32_t
RkgDispCalcPort1NextTry (uint32_t Failed, const RKG_DISP_EDID_MODE *Mode, const RKG_DISP_EDID_MODE *Back,
                         const RKG_DISP_EDID_MODE *Fallback)
{
  uint32_t BackOk = (Back != NULL && (Mode == NULL || RkgDispCalcModeSame(Back, Mode) == 0u)) ? 1u : 0u;
  uint32_t FallbackOk = (Fallback != NULL && (BackOk == 0u || RkgDispCalcModeSame(Fallback, Back) == 0u)) ? 1u : 0u;

  switch (Failed) {
    case RKG_DISP_P1TRY_NONE:
      return (Mode != NULL) ? RKG_DISP_P1TRY_REQUEST : RKG_DISP_P1TRY_NONE;
    case RKG_DISP_P1TRY_REQUEST:
      if (BackOk != 0u) {
        return RKG_DISP_P1TRY_BACK;
      }
      return (FallbackOk != 0u) ? RKG_DISP_P1TRY_FALLBACK : RKG_DISP_P1TRY_NONE;
    case RKG_DISP_P1TRY_BACK:
      return (FallbackOk != 0u) ? RKG_DISP_P1TRY_FALLBACK : RKG_DISP_P1TRY_NONE;
    default:
      return RKG_DISP_P1TRY_NONE;
  }
}

// 第一个口上电路径的下一次尝试：请求的模式 → 1080p60（VIC 16）回落。复用 RKG_DISP_P1TRY_NONE / _REQUEST / _FALLBACK
// 枚举，不改动 RkgDispCalcPort1NextTry 的既有规则：
//   * Failed 为 NONE：Mode 非空回 REQUEST，否则回 NONE；
//   * Failed 为 REQUEST：Fallback 非空且请求的模式不是同一条 1080p60（RkgDispCalcModeSame 为 0）时回 FALLBACK；
//     请求的模式本身已是 1080p60 时不重复试，直接回 NONE；
//   * 其余（FALLBACK 或非法值）：回 NONE。
uint32_t
RkgDispCalcPort0PowerOnNextTry (uint32_t Failed, const RKG_DISP_EDID_MODE *Mode, const RKG_DISP_EDID_MODE *Fallback)
{
  switch (Failed) {
    case RKG_DISP_P1TRY_NONE:
      return (Mode != NULL) ? RKG_DISP_P1TRY_REQUEST : RKG_DISP_P1TRY_NONE;
    case RKG_DISP_P1TRY_REQUEST:
      if (Fallback != NULL && (Mode == NULL || RkgDispCalcModeSame(Mode, Fallback) == 0u)) {
        return RKG_DISP_P1TRY_FALLBACK;
      }
      return RKG_DISP_P1TRY_NONE;
    default:
      return RKG_DISP_P1TRY_NONE;
  }
}

// 第二个口换模式的结果：Lit 是点亮了的那一次（RKG_DISP_P1TRY_*；RKG_DISP_P1TRY_NONE = 都没点亮，已关输出）。
// 请求的模式 → OK；提交前的模式 → BACK；1080p60 或都没点亮 → LOST。返回 RKG_DISP_MODESET_*。
uint32_t
RkgDispCalcPort1TryResult (uint32_t Lit)
{
  switch (Lit) {
    case RKG_DISP_P1TRY_REQUEST:
      return RKG_DISP_MODESET_OK;
    case RKG_DISP_P1TRY_BACK:
      return RKG_DISP_MODESET_BACK;
    default:
      return RKG_DISP_MODESET_LOST;
  }
}

// 第一个口怎样回到提交前的模式。PrevValid = 提交前有没有生效模式（Port0AppliedValid）；PrevIsFw = 提交前的模式与固件时序
// 相同且 PHY0 已回到快照的样子（调用方用 RkgDispCalcPort0KeepFw 按现在的生效标志与 PHY0 标志判，写回快照之后才可能为 1）；
// NowValid = 现在有没有生效模式（写回快照之后为 0，本次换模式成功时为 1）。返回 RKG_DISP_P0BACK_*：
//   * 提交前的模式就是固件时序：RECORD，只记回生效模式，不再走一次换模式。
//   * 提交前有别的生效模式：SETMODE，按换模式的同一条路径换回。
//   * 提交前没有生效模式、现在也没有：DONE，写回快照之后就是提交前的样子。
//   * 提交前没有生效模式、现在却有：NONE。第一个口排在提交的最后，本驱动的提交顺序里不会出现这一格。
uint32_t
RkgDispCalcPort0Back (uint32_t PrevValid, uint32_t PrevIsFw, uint32_t NowValid)
{
  if (PrevValid != 0u) {
    return (PrevIsFw != 0u) ? RKG_DISP_P0BACK_RECORD : RKG_DISP_P0BACK_SETMODE;
  }
  return (NowValid != 0u) ? RKG_DISP_P0BACK_NONE : RKG_DISP_P0BACK_DONE;
}

// 一次提交里各口换模式的结果（Results[口号]，RKG_DISP_MODESET_*）合成 Commit 的结论：任一个口是 REFUSED、BACK、LOST 或
// 不认识的取值时返回 1（提交失败：源记录退回提交前，CommitVidPn 返回失败）；否则返回 0。失败时 *BackMask 给本次已换到请求模式
// （OK）、要换回提交前模式的口的位图；不失败时为 0。Results 为空或 Count 为 0 时返回 0。BackMask 可空。
uint32_t
RkgDispCalcCommitResult (const uint32_t *Results, uint32_t Count, uint32_t *BackMask)
{
  uint32_t Fail = 0u;
  uint32_t Ok = 0u;
  uint32_t I;

  if (BackMask != NULL) {
    *BackMask = 0u;
  }
  if (Results == NULL) {
    return 0u;
  }
  for (I = 0u; I < Count && I < 32u; I++) {
    if (Results[I] == RKG_DISP_MODESET_OK) {
      Ok |= 1u << I;
    } else if (Results[I] != RKG_DISP_MODESET_SAME) {
      Fail = 1u;
    }
  }
  if (Fail != 0u && BackMask != NULL) {
    *BackMask = Ok;
  }
  return Fail;
}

// 提交失败时请求的模式没有生效的口的位图（位同 PortMask）。Results[口号] 是换回提交前的模式之后的结果
// （RKG_DISP_MODESET_*）：REFUSED、BACK、LOST 与不认识的取值都算没有生效；SAME 是这个口本次没有硬件动作，OK 是请求的
// 模式生效，两者不算。时序提交入口据此只给这些口的路径报链路配置失败（RkgDispCalcSetTimingPathOk）。Results 为空时返回 0。
uint32_t
RkgDispCalcCommitFailMask (const uint32_t *Results, uint32_t Count)
{
  uint32_t Mask = 0u;
  uint32_t I;

  if (Results == NULL) {
    return 0u;
  }
  for (I = 0u; I < Count && I < 32u; I++) {
    if (Results[I] != RKG_DISP_MODESET_SAME && Results[I] != RKG_DISP_MODESET_OK) {
      Mask |= 1u << I;
    }
  }
  return Mask;
}

// ---- 提交失败之后的恢复：按拔掉读一段时间再接回，让系统重新套用保存的配置 ----------------------------------------------
// dxgkrnl 对一个源的提交失败只重试一次（先撤掉这个源的路径提交一次，再提交同一个模式），再失败就让这个源留在没有路径的
// 状态，不换回提交前的 VidPn；系统重新套用保存配置的现成路径是显示器的拔掉与接上。下面四个函数定这条路什么时候走、
// 走哪几个口、失败持续时什么时候停下来；做法与依据见 dispout_hpd.h 的同名一节。

// 提交失败之后哪些口排恢复（Commit 调）。Involved = 本次提交涉及的口：新拓扑里由本次提交的源提供像素的目标（位同
// PortMask）；Reapply = 本次提交是不是接回之后系统重新套用配置的那一次（RkgDispCalcRecoverSwitch 的 *Consumed）；
// Hold = 现在挂起的口（RKG_DISP 的 RecoverHold）；Sampled = 热插拔线程在采的口（HpdPorts）。回要排恢复的口 = 涉及、
// 不是重新套用的那一次、没挂起、线程在采。*GiveUp = 重新套用的那一次也失败的口，从这里起挂起、不再排（再排会循环）；
// *Held = 已在挂起里、这次又失败的口；*NoHpd = 线程没在采、排不了的口。出参可空。
uint32_t
RkgDispCalcRecoverArm (uint32_t Involved, uint32_t Reapply, uint32_t Hold, uint32_t Sampled, uint32_t *GiveUp,
                       uint32_t *Held, uint32_t *NoHpd)
{
  uint32_t Ports = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  uint32_t Fresh;

  Involved &= Ports;
  // 重新套用的那一次也失败的口不再排：再排会拔掉、接回、再失败地循环。挂起的口同理。
  Fresh = Involved & ~Reapply & ~Hold;
  if (GiveUp != NULL) {
    *GiveUp = Involved & Reapply;
  }
  if (Held != NULL) {
    *Held = Involved & Hold & ~Reapply;
  }
  if (NoHpd != NULL) {
    *NoHpd = Fresh & ~Sampled;
  }
  return Fresh & Sampled;
}

// 挂起位在这一次事件之后的值（Commit 与热插拔线程调）。Hold = 现在的挂起位；GiveUp = 本次提交里"接回之后重新套用的
// 那一次也失败"的口；Put = 本次提交给它套上模式的口；Replug = 这一次真的拔掉的口。挂起持续到系统给这个口套上模式
// 成功、或这个口真的拔掉一次：两种都表示系统重新要这个口、条件可能已经变了。回新的挂起位。
uint32_t
RkgDispCalcRecoverHold (uint32_t Hold, uint32_t GiveUp, uint32_t Put, uint32_t Replug)
{
  uint32_t Ports = RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1);

  return ((Hold | GiveUp) & ~(Put | Replug)) & Ports;
}

// 测试开关 DispTestCommitFail 在这一次提交里的取值（Commit 调）。ReapplyMask = 线程开始恢复时置上、还没被提交用掉的口；
// ModeMask = 本次提交给了模式的目标（位同 PortMask）。两者都有的口，本次提交就是接回之后系统重新套用保存配置的那一次：
// 它与换回提交前的模式一样不是用户请求的模式，开关对它不起作用，并且用掉这一位（*Consumed，可空）。这个口的 KEEP 位
// （bit2、bit3）置位时不清它的失败位，模拟"接回之后那一次也失败"的持续失败。回去掉这些口的位之后的开关值。
uint32_t
RkgDispCalcRecoverSwitch (uint32_t Switch, uint32_t ReapplyMask, uint32_t ModeMask, uint32_t *Consumed)
{
  uint32_t Used = ReapplyMask & ModeMask & (RKG_DISP_PORT_BIT(RKG_DISP_PORT0) | RKG_DISP_PORT_BIT(RKG_DISP_PORT1));
  uint32_t Clear = 0u;

  if ((Used & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u &&
      (Switch & RKG_DISP_TEST_COMMIT_FAIL_PORT0_KEEP) == 0u) {
    Clear |= RKG_DISP_TEST_COMMIT_FAIL_PORT0;
  }
  if ((Used & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u &&
      (Switch & RKG_DISP_TEST_COMMIT_FAIL_PORT1_KEEP) == 0u) {
    Clear |= RKG_DISP_TEST_COMMIT_FAIL_PORT1;
  }
  if (Consumed != NULL) {
    *Consumed = Used;
  }
  return Switch & ~Clear;
}

// 恢复判定里"目标现在有没有源"（RkgDispCalcRecoverStart 的 HasSource）。Feed = 驱动记录里给这个目标提供像素的源
// （Tgt[].Feed）；SrcCount = 源的个数；Hidden = 这个源现在是不是被系统设为不可见（SrcHidden）。有源号并且源可见才算有源。
// 源不可见也算没有源的原因：时序提交入口给一条路径报链路配置失败之后，dxgkrnl 把这条路径的源置为不活动（驱动收到一次
// 不可见）、从它记下的已提交 VidPn 里删掉这个源的路径，不再调驱动；驱动的记录按单事务退回了提交前，Feed 仍是源号，
// 只有可见性反映出系统已经撤掉这个目标。系统把目标放回拓扑时会把源设回可见。
uint32_t
RkgDispCalcRecoverFed (uint32_t Feed, uint32_t SrcCount, uint32_t Hidden)
{
  return (Feed < SrcCount && Hidden == 0u) ? 1u : 0u;
}

// 热插拔线程每一拍对一个口的恢复请求怎样处置，返回 RKG_DISP_RECOVER_*。SinceFailMs = 距最后一次失败的提交的毫秒数；
// HasSource = 目标现在有没有源（RkgDispCalcRecoverFed：有源号并且源可见）；Plugged = 这个口去抖后的稳定态是不是接着。先后：不满
// RKG_DISP_RECOVER_DELAY_MS → WAIT；目标有源 → IN_TOPO；没接着 → UNPLUGGED；其余 → START。
uint32_t
RkgDispCalcRecoverStart (uint32_t SinceFailMs, uint32_t HasSource, uint32_t Plugged)
{
  if (SinceFailMs < RKG_DISP_RECOVER_DELAY_MS) {
    return RKG_DISP_RECOVER_WAIT;                // 系统的重试还没走完：那时目标没有源是重试中间的 0 条路径
  }
  if (HasSource != 0u) {
    return RKG_DISP_RECOVER_IN_TOPO;
  }
  if (Plugged == 0u) {
    return RKG_DISP_RECOVER_UNPLUGGED;
  }
  return RKG_DISP_RECOVER_START;
}

// 第二个口换模式全部失败之后登记的断开，热插拔线程这一拍怎样处置，返回 RKG_DISP_P1DISC_*（做法与依据见 dispout_hpd.h 的
// 同名一节）。Pending = 有没有登记；AgeMs = 距登记的毫秒数；DdiInFlight = 时序提交或电源 DDI 还在调用栈里
// （PowerDdiInFlight 非 0）；RecoverArmed = 这个口有提交失败之后的恢复请求（RecoverReq 的位）；FakeLeft = 恢复正在按
// 拔掉读（剩余拍数非 0）；Plugged = 去抖后的稳定态是接着；Connected = Tgt[1].Connected。先后：没有登记 → NONE；
// 连接态已回到 1 → DROP；DDI 还在、不满 RKG_DISP_P1DISC_WAIT_MS、恢复排着或正在读、稳定态不是接着 → WAIT；其余 → REPORT。
uint32_t
RkgDispCalcPort1DiscAct (uint32_t Pending, uint32_t AgeMs, uint32_t DdiInFlight, uint32_t RecoverArmed, uint32_t FakeLeft,
                         uint32_t Plugged, uint32_t Connected)
{
  if (Pending == 0u) {
    return RKG_DISP_P1DISC_NONE;
  }
  if (Connected != 0u) {
    return RKG_DISP_P1DISC_DROP;                 // 之后的提交点亮了第二个口，或接上一支已报过：系统与驱动的记录一致
  }
  if (DdiInFlight != 0u || AgeMs < RKG_DISP_P1DISC_WAIT_MS) {
    return RKG_DISP_P1DISC_WAIT;                 // 不在 DDI 的调用栈里报；排恢复的结论还没落下
  }
  if (RecoverArmed != 0u || FakeLeft != 0u) {
    return RKG_DISP_P1DISC_WAIT;                 // 恢复的拔掉一支会上报断开
  }
  if (Plugged == 0u) {
    return RKG_DISP_P1DISC_WAIT;                 // 拔掉一支或脉冲规则会上报
  }
  return RKG_DISP_P1DISC_REPORT;
}

// 绑第二个口的图层之前的核对，返回 RKG_DISP_BIND_*。按路径缩放（Scaling，未定时按尺寸解析）、窗口类别（WinClass）与生效模式
// 的有效区算窗口几何（*Geom）与缩放计划；源宽高只要求与目标有效区在 Identity 下相等。OK 时 *Len 是提交模式的
// 整面（按源算）、*Span 是图层整面；缩放计划拒绝时返回 RKG_DISP_BIND_SIZE，*ScaleResult 给拒绝原因
// （RKG_DISP_PATH_SCALE_*；计划拒绝时是 0x100 | RKG_DISP_SCALE_*）。*Geom、*Len、*Span、*ScaleResult 可空。
// 带缩放的绑定核对。路径的缩放按 RkgDispCalcPathScale 解析（未定按尺寸选，Identity 要求两侧尺寸相等），
// 目标有效区取生效模式的宽高；窗口几何与缩放计划一起交给绑定入口。长度按源算：*Len = 源整面，*Span = 图层整面
// （同一份几何）。拒绝时 *ScaleResult 给原因（RKG_DISP_PATH_SCALE_* 或 RKG_DISP_SCALE_*）。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort1BindCheckScale (uint32_t SrcWidth, uint32_t SrcHeight, uint32_t SrcPitch, uint32_t Scaling,
                                uint32_t WinClass, const RKG_DISP_EDID_MODE *Applied, RKG_DISP_WIN_GEOM *Geom,
                                uint32_t *Len, uint32_t *Span, uint32_t *ScaleResult)
{
  RKG_DISP_WIN_GEOM   G;
  RKG_DISP_SCALE_PLAN Plan;
  uint32_t            Use = 0u;
  uint32_t            R;
  uint64_t            Len64;
  uint32_t            Need = 0u;

  if (Len != NULL) {
    *Len = 0u;
  }
  if (Span != NULL) {
    *Span = 0u;
  }
  if (ScaleResult != NULL) {
    *ScaleResult = RKG_DISP_BIND_OK;
  }
  if (Geom != NULL) {
    Geom->SrcW = 0u;
    Geom->SrcH = 0u;
    Geom->Pitch = 0u;
    Geom->DstW = 0u;
    Geom->DstH = 0u;
    Geom->Plan.Result = RKG_DISP_SCALE_REJ_PARAM;
    Geom->Plan.DstX = 0u;
    Geom->Plan.DstY = 0u;
    Geom->Plan.DstW = 0u;
    Geom->Plan.DstH = 0u;
    Geom->Plan.FactorX = 0u;
    Geom->Plan.FactorY = 0u;
    Geom->Plan.ModeX = 0u;
    Geom->Plan.ModeY = 0u;
    Geom->Plan.Skip = 0u;
  }
  if (Applied == NULL || Applied->HDisplay == 0u || Applied->VDisplay == 0u) {
    return RKG_DISP_BIND_NO_MODE;
  }
  R = RkgDispCalcPathScale(Scaling, WinClass, SrcWidth, SrcHeight, Applied->HDisplay, Applied->VDisplay, &Plan,
                           &Use);
  if (R != RKG_DISP_PATH_SCALE_OK) {
    if (ScaleResult != NULL) {
      // 缩放计划拒绝时把计划的原因放进高字节（0x100 起），调用方据此选对应的英文说明。
      *ScaleResult = (R == RKG_DISP_PATH_SCALE_PLAN) ? (0x100u | Plan.Result) : R;
    }
    return RKG_DISP_BIND_SIZE;
  }
  if (Applied->HSyncEnd <= Applied->HSyncStart) {
    return RKG_DISP_BIND_SPAN;
  }
  G.SrcW = SrcWidth;
  G.SrcH = SrcHeight;
  G.Pitch = SrcPitch;
  G.DstW = Applied->HDisplay;
  G.DstH = Applied->VDisplay;
  G.Plan = Plan;
  if (RkgDispCalcLayerGeom(&G, &Need) == 0u) {
    return RKG_DISP_BIND_SPAN;
  }
  Len64 = RkgDispCalcFlipSpan(SrcWidth, SrcHeight, SrcPitch);
  if (Len64 == 0u || Len64 > 0xFFFFFFFFull || (uint64_t)Need > Len64) {
    if (Span != NULL) {
      *Span = Need;
    }
    return RKG_DISP_BIND_SPAN;
  }
  if (Geom != NULL) {
    *Geom = G;
  }
  if (Len != NULL) {
    *Len = (uint32_t)Len64;
  }
  if (Span != NULL) {
    *Span = Need;
  }
  return RKG_DISP_BIND_OK;
}

// ---- 第一个口快照的项表 ---------------------------------------------------------------------------------------------
// 只读快照与写回用同一张表。表按点亮顺序排（PHY0 锁相环 → VOP2 接口位 → VP2 时序与层序 → HDMI0 控制器 →
// ESMART2 窗口几何 → 光标图层 → CLUSTER2 与 CLUSTER3 的窗口项 → 混合器 4、5 的 Alpha），
// 写回从表尾倒着走，所以写回顺序与点亮顺序相反。块内偏移与掩码的来源：
//   * PHY0：EDK2 PhyRockchipSamsungHdptxHdmi.c:1158-1234 的表项与四处读改写；驱动侧的同一份序列在
//     dispout_hdptx.h:242-266（0x190/0x194 在 0x180 之前）。整字写的八项、只改字段的四项：
//     0x178 bit6 与 [3:0]（SdmEn = 0 时那笔清 [3:0]，dispout_hdptx.h:251）、0x190 bit3、0x1A4 [2:0]、
//     0x218 [7:0]（POSTDIV [7:4] + CLK_SEL [3:1] + CLK_EN bit0，dispout_hdptx.h:264-266）。
//   * IF：VOP2 DSP_IF_EN 的 bit3 = hdmi0_en 与 [17:16] = hdmi0 的 VP mux、DSP_IF_CTRL 的 [19:16] = hdmi0 的
//     dclk/pixclk 分频 [参考: EDK2 Silicon/Rockchip/Include/Library/Vop2Regs.h:33、:50、:91-94]；
//     DSP_IF_CTRL 先写、DSP_IF_EN 后写（dispout_vop2.c:601-606 的顺序）。
//   * VP2：块内偏移见 dispout_regs.h 的 VP 块与窗口偏移；点亮写哪些寄存器见 dispout_vop2.c 的换模式序列。
//     时序四笔与 PRE_SCAN_HTIMING 是影子寄存器，DSP_CTRL 里带 standby（bit31）。
//     LINE_FLAG 的 [12:0] 是比较值；BG_MIX_CTRL 的 [31:24] 是 bg_dly。
//     两个共享寄存器只覆盖第一个口的字段（见 dispout_regs.h 的 OVL_LAYER_SEL/OVL_PORT_SEL 项与
//     docs/external/vop2-hdmi/README.md）：
//       - OVL_LAYER_SEL [31:16] = 混合槽 4～7。开发板固件给的是 OVL_LAYER_SEL 0x76543210、第二个口的 mux 3，
//         所以第二个口占槽 0～3、第一个口占槽 4～7。
//       - OVL_PORT_SEL [11:8] = VP2 的 port mux、[31:28] = ESMART2 与 ESMART3 各 2 位归属字段
//         （序号 6 与 7，字段 = bit 16 + 2 × 序号）。同一笔读数 0xa5a47738 里这两个字段属第一个口。
//   * HDMI0：EDK2 DwHdmiQpLib.c 的控制器配置；表里只放第二个口已经访问过的偏移
//     （见 dispout_hdmiqp.h）。读了会挂住总线的 0x40、0x148、0x804 与写 1 触发软复位的 0xEC 不在表里
//     （见 docs/display/hdmi/controller/README.md 的排障一节）。
// 快照存原值 & Mask，写回按 RkgDispCalcSnapMerge 合入，别的口与别的功能的位一位不动。
//
// LINE_FLAG 与 BG_MIX_CTRL 不按 VP 块基址排：每 VP 各差 4 字节（VP2 = 0x78 / 0x6E8）。偏移与
// dispout_vop2.c 的同名宏同源，本文件另写一份，主机单测逐项核对这两个值。
#define RKG_DISP_SNAP_VP2_LINE_FLAG        (0x070u + (RKG_DISP_VP2 * 4u))
#define RKG_DISP_SNAP_VP2_BG_MIX           (0x6E0u + (RKG_DISP_VP2 * 4u))
//   * WIN：ESMART2 窗口块，块基址 0x1C00 = 端口 0 的 MST 偏移减块内 YRGB_MST 偏移（dispout_regs.h 的
//     RkgDispLayerWin 同值，主机单测核对）。项与掩码就是换模式第 6 步 RkgDispCalcLayerWindowWrites 写的那些，按它的
//     写入顺序排；REGION0_CTRL 被写两笔（格式 0x33E、WIN_EN bit0），快照里合成一项。YRGB_MST 不进快照：写回在提交前
//     把扫描地址写成 FwScanPa，与窗口同一笔提交，用不着快照值。不写回这几项，换到 720p 再停止设备时窗口留着
//     720p 的尺寸与行距，第一个口花屏。
#define RKG_DISP_SNAP_ESMART2              (RKG_DISP_MST_OFF_PORT0 - RKG_DISP_WIN_YRGB_MST_OFF)
//   * 光标图层：窗口块末尾接 6 项，就是光标绑定改到、撤回要写回的那几笔——混合器 6 的四个 Alpha（状态 A 固定在
//     0x6B0 起）、ESMART3（块基址 0x1E00）的 REGION0_CTRL 与 CTRL0。层序、port mux、bg_dly 与预扫描在 VP2 块里已有。
//     ESMART3 其余窗口寄存器不进快照：WIN_EN 为 0 后它们不参与合成。
//     放在 ESMART2 之后：前面的正向下标不变（Cluster 项又接在它后面）；写回时先写 Cluster 与混合器，
//     再写这 6 项，与其余影子寄存器由同一笔 CFG_DONE 提交。
#define RKG_DISP_SNAP_ESMART3              0x1E00u
//   * Cluster 窗口与混合器：CLUSTER2、CLUSTER3 各 10 项——块内偏移与掩码就是 T7 打开写表
//     （RkgDispCalcMpoClusterOpenWrites）的那些笔，两个 CTRL0 写（先格式、后使能与 RB 交换）并成一项；YRGB_MST 不进
//     快照，理由同 ESMART2：写回关掉窗口，地址写不写都扫不到。AFBCD_CTRL 的行缓冲半块位（+0x6C）
//     也不进快照：它是数据位、不是使能位，换窗那一笔已经写 1，整组写回不访问它就不会退回全块模式。之后是混合器 4
//     （0x690）与 5（0x6A0）的四个 Alpha（状态 A 下槽 5、6 的叠加各用它们）。写回倒序先关两个 Cluster、再写
//     ESMART2 的项，同一笔 CFG_DONE 提交；缺任一项时快照记 ClusterValid = 0，DeskCluster bit0 不生效（dispout.h）。
//     块基址与混合器基址的宏在 dispout_regs.h 的快照一节（RKG_DISP_SNAP_CLUSTER2/3、RKG_DISP_SNAP_MIXER4/5）。
// WIN_CTRL1 的快照掩码要盖住缩放与隔行取位：两个缩放模式位在 [15:12]，隔行取位的 GT2/GT4 在 bit28/29。
// RKG_DISP_MPO_CL_CTRL1_MASK 只有 [15:12]，这里用它的两个 GT 位常量并进来（不改那个头）。
#define RKG_DISP_SNAP_CL_CTRL1_MASK \
  (RKG_DISP_MPO_CL_CTRL1_MASK | RKG_DISP_MPO_CL_CTRL1_GT2 | RKG_DISP_MPO_CL_CTRL1_GT4)

// 项表多一项 3D 表控制寄存器（正向下标 30，VP2 块槽 16）。开关 ColorTransform 为 1 时才计入项数；
// 为 0 时取项跳过这一项，项数与内容与起点逐项相同。开关为 1 时 HDMI 与窗口块的正向下标各后移一位。
#define RKG_DISP_SNAP_CTM_INDEX 30u

static const RKG_DISP_SNAP_ITEM RkgDispPort0SnapTable[RKG_DISP_SNAP_ITEM_COUNT + 1u] = {
    // PHY0 锁相环：12 项。八项整字、四项只改字段（0x178 / 0x190 / 0x1A4 / 0x218）。
    { RKG_DISP_SNAP_BLK_PHY,  0u,  0x144u, 0xFFFFFFFFu },   // CMN_REG0051 Mdiv
    { RKG_DISP_SNAP_BLK_PHY,  1u,  0x154u, 0xFFFFFFFFu },   // CMN_REG0055 MdivAfc
    { RKG_DISP_SNAP_BLK_PHY,  2u,  0x164u, 0xFFFFFFFFu },   // CMN_REG0059 Pdiv | Refdiv
    { RKG_DISP_SNAP_BLK_PHY,  3u,  0x168u, 0xFFFFFFFFu },   // CMN_REG005A Sdiv
    { RKG_DISP_SNAP_BLK_PHY,  4u,  0x178u, 0x0000004Fu },   // ROPLL_SDM_EN bit6 与 [3:0] 小数分频
    { RKG_DISP_SNAP_BLK_PHY,  5u,  0x190u, 0x00000008u },   // ROPLL_SDM_NUM_SIGN bit3
    { RKG_DISP_SNAP_BLK_PHY,  6u,  0x194u, 0xFFFFFFFFu },   // CMN_REG0065 SdmNum
    { RKG_DISP_SNAP_BLK_PHY,  7u,  0x180u, 0xFFFFFFFFu },   // CMN_REG0060 SdmDeno（EDK2：num 先于 deno）
    { RKG_DISP_SNAP_BLK_PHY,  8u,  0x1A4u, 0x00000007u },   // ROPLL_SDC_N [2:0]
    { RKG_DISP_SNAP_BLK_PHY,  9u,  0x1B0u, 0xFFFFFFFFu },   // CMN_REG006C SdcNum
    { RKG_DISP_SNAP_BLK_PHY, 10u,  0x1C0u, 0xFFFFFFFFu },   // CMN_REG0070 SdcDeno
    { RKG_DISP_SNAP_BLK_PHY, 11u,  0x218u, 0x000000FFu },   // PLL_PCG 的 POSTDIV | CLK_SEL | CLK_EN
    // VOP2 接口位：先 DSP_IF_CTRL、后 DSP_IF_EN（点亮顺序）。只改 hdmi0 的字段。
    { RKG_DISP_SNAP_BLK_IF,   0u,  0x02Cu, 0x000F0000u },   // DSP_IF_CTRL [19:16] hdmi0 的 dclk/pixclk 分频
    { RKG_DISP_SNAP_BLK_IF,   1u,  0x028u, 0x00030008u },   // DSP_IF_EN bit3 hdmi0_en 与 [17:16] hdmi0 的 VP mux
    // VP2：16 项。前 12 项是时序、背景与后处理，后 4 项是层序与背景延迟。
    { RKG_DISP_SNAP_BLK_VP2,  0u, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP2), 0xFFFFFFFFu },  // DSP_CTRL（含 standby）
    { RKG_DISP_SNAP_BLK_VP2,  1u, RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + 0x0Cu, 0xFFFFFFFFu },  // DSP_CLK_CTRL
    { RKG_DISP_SNAP_BLK_VP2,  2u, RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + 0x2Cu, 0xFFFFFFFFu },  // DSP_BG
    { RKG_DISP_SNAP_BLK_VP2,  3u, RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(RKG_DISP_VP2), 0xFFFFFFFFu },  // 预扫描
    { RKG_DISP_SNAP_BLK_VP2,  4u, RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + 0x34u, 0xFFFFFFFFu },  // POST_DSP_HACT_INFO
    { RKG_DISP_SNAP_BLK_VP2,  5u, RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + 0x38u, 0xFFFFFFFFu },  // POST_DSP_VACT_INFO
    { RKG_DISP_SNAP_BLK_VP2,  6u, RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + 0x3Cu, 0xFFFFFFFFu },  // POST_SCL_FACTOR
    { RKG_DISP_SNAP_BLK_VP2,  7u, RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + 0x40u, 0xFFFFFFFFu },  // POST_SCL_CTRL
    { RKG_DISP_SNAP_BLK_VP2,  8u, RKG_DISP_VOP2_VP_HTOTAL_HS_END(RKG_DISP_VP2), 0xFFFFFFFFu },
    { RKG_DISP_SNAP_BLK_VP2,  9u, RKG_DISP_VOP2_VP_HACT_ST_END(RKG_DISP_VP2), 0xFFFFFFFFu },
    { RKG_DISP_SNAP_BLK_VP2, 10u, RKG_DISP_VOP2_VP_VTOTAL_VS_END(RKG_DISP_VP2), 0xFFFFFFFFu },
    { RKG_DISP_SNAP_BLK_VP2, 11u, RKG_DISP_VOP2_VP_VACT_ST_END(RKG_DISP_VP2), 0xFFFFFFFFu },
    { RKG_DISP_SNAP_BLK_VP2, 12u, RKG_DISP_SNAP_VP2_LINE_FLAG, 0x00001FFFu },   // LINE_FLAG [12:0]
    { RKG_DISP_SNAP_BLK_VP2, 13u, RKG_DISP_VOP2_OVL_LAYER_SEL, RKG_DISP_SNAP_LAYER_SEL_MASK },  // 层序：槽 4～7
    { RKG_DISP_SNAP_BLK_VP2, 14u, RKG_DISP_VOP2_OVL_PORT_SEL, RKG_DISP_SNAP_PORT_SEL_MASK },    // port mux 与 ESMART2/3 归属
    { RKG_DISP_SNAP_BLK_VP2, 15u, RKG_DISP_SNAP_VP2_BG_MIX, RKG_DISP_SNAP_BG_MIX_MASK },        // BG_MIX_CTRL [31:24] bg_dly
    // 第一个口的 3D 表控制寄存器（VP2 块 +0x10）。开关 ColorTransform = 1 时才计入项数；写回时这一项
    // 一定把两位使能清掉（RkgDispCtmSnapForceOff 把保存值按 RkgDispCtmSnapCtrl 处理），3D 表在交回固件前关闭。
    { RKG_DISP_SNAP_BLK_VP2, 16u, RKG_DISP_VOP2_VP_BASE(RKG_DISP_VP2) + RKG_DISP_CTM_3D_LUT_CTRL_OFF,
      0xFFFFFFFFu },
    // HDMI0 控制器：11 项。前六项只改本驱动用到的字段，AVI 的五个字整字写回。
    { RKG_DISP_SNAP_BLK_HDMI,  0u, 0x864u, 0x00000300u },   // FRAME_COMPOSER_CONFIG9 KEEPOUT_REKEY_CFG [9:8]
    { RKG_DISP_SNAP_BLK_HDMI,  1u, 0x8E0u, 0x00000001u },   // HDCP2LOGIC_CONFIG0 HDCP2_BYPASS bit0
    { RKG_DISP_SNAP_BLK_HDMI,  2u, 0x968u, 0x00000010u },   // LINK_CONFIG0 OPMODE_DVI bit4
    { RKG_DISP_SNAP_BLK_HDMI,  3u, 0xA9Cu, 0x00001000u },   // PKTSCHED_PKT_CONFIG1 AVI_FIELDRATE bit12
    { RKG_DISP_SNAP_BLK_HDMI,  4u, 0xAA8u, 0x0002B10Eu },   // PKTSCHED_PKT_EN 的 AVI / VSI / GCP / DRMI 与音频包使能位
    { RKG_DISP_SNAP_BLK_HDMI,  5u, 0xAACu, 0xFFFFFFFFu },   // PKTSCHED_PKT_CONTROL0（清 avmute 写 2）
    { RKG_DISP_SNAP_BLK_HDMI,  6u, 0xBE0u, 0xFFFFFFFFu },   // PKT_AVI_CONTENTS0
    { RKG_DISP_SNAP_BLK_HDMI,  7u, 0xBE4u, 0xFFFFFFFFu },   // PKT_AVI_CONTENTS1
    { RKG_DISP_SNAP_BLK_HDMI,  8u, 0xBE8u, 0xFFFFFFFFu },   // PKT_AVI_CONTENTS2
    { RKG_DISP_SNAP_BLK_HDMI,  9u, 0xBECu, 0xFFFFFFFFu },   // PKT_AVI_CONTENTS3
    { RKG_DISP_SNAP_BLK_HDMI, 10u, 0xBF0u, 0xFFFFFFFFu },   // PKT_AVI_CONTENTS4
    // ESMART2 窗口几何：9 项。整字的 5 项与只改字段的 4 项（掩码同第 6 步那几笔）。
    { RKG_DISP_SNAP_BLK_WIN,  0u, RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_SCL_FACTOR_OFF, RKG_DISP_LAYER_ANY },
    { RKG_DISP_SNAP_BLK_WIN,  1u, RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_SCL_CTRL_OFF, RKG_DISP_LAYER_SCL_CTRL_MASK },
    { RKG_DISP_SNAP_BLK_WIN,  2u, RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_CTRL1_OFF, RKG_DISP_LAYER_CTRL1_MASK },
    { RKG_DISP_SNAP_BLK_WIN,  3u, RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_REGION0_CTRL_OFF,
      RKG_DISP_LAYER_FMT_MASK | RKG_DISP_LAYER_WIN_EN },                                        // 格式与 WIN_EN
    { RKG_DISP_SNAP_BLK_WIN,  4u, RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_VIR_OFF, RKG_DISP_LAYER_ANY },       // 行距
    { RKG_DISP_SNAP_BLK_WIN,  5u, RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_ACT_INFO_OFF, RKG_DISP_LAYER_ANY },
    { RKG_DISP_SNAP_BLK_WIN,  6u, RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_DSP_INFO_OFF, RKG_DISP_LAYER_ANY },
    { RKG_DISP_SNAP_BLK_WIN,  7u, RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_DSP_ST_OFF, RKG_DISP_LAYER_ANY },    // 显示位置
    { RKG_DISP_SNAP_BLK_WIN,  8u, RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_CTRL0_OFF, RKG_DISP_LAYER_CTRL0_MASK },
    // 光标图层：6 项，按绑定的写入顺序（先 Alpha，后窗口，CTRL0 最后）。整字的 4 项与只改字段的 2 项。
    { RKG_DISP_SNAP_BLK_WIN,  9u, RKG_DISP_CURSOR_ALPHA_OFF + 0x0u, RKG_DISP_LAYER_ANY },     // 混合器 6 src_color_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 10u, RKG_DISP_CURSOR_ALPHA_OFF + 0x4u, RKG_DISP_LAYER_ANY },     // 混合器 6 dst_color_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 11u, RKG_DISP_CURSOR_ALPHA_OFF + 0x8u, RKG_DISP_LAYER_ANY },     // 混合器 6 src_alpha_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 12u, RKG_DISP_CURSOR_ALPHA_OFF + 0xCu, RKG_DISP_LAYER_ANY },     // 混合器 6 dst_alpha_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 13u, RKG_DISP_SNAP_ESMART3 + RKG_DISP_WIN_REGION0_CTRL_OFF,
      RKG_DISP_LAYER_FMT_MASK | RKG_DISP_LAYER_WIN_EN },                                       // ESMART3 格式与 WIN_EN
    { RKG_DISP_SNAP_BLK_WIN, 14u, RKG_DISP_SNAP_ESMART3 + RKG_DISP_WIN_CTRL0_OFF, RKG_DISP_LAYER_CTRL0_MASK },
    // CLUSTER2：10 项，块内偏移与掩码同 T7 的打开写表（CTRL0 的格式与使能并成一项）。YRGB_MST 不进表。
    { RKG_DISP_SNAP_BLK_WIN, 15u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_CTRL0_OFF,
      RKG_DISP_MPO_CL_FMT_MASK | RKG_DISP_MPO_CL_ENABLE | RKG_DISP_MPO_CL_RB_SWAP_MASK },      // CTRL0 格式、使能与 RB 交换
    { RKG_DISP_SNAP_BLK_WIN, 16u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_CTRL1_OFF, RKG_DISP_SNAP_CL_CTRL1_MASK },
    { RKG_DISP_SNAP_BLK_WIN, 17u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_CTRL2_OFF, RKG_DISP_MPO_CL_CTRL2_MASK },
    { RKG_DISP_SNAP_BLK_WIN, 18u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_VIR_OFF, RKG_DISP_LAYER_ANY },       // 行距
    { RKG_DISP_SNAP_BLK_WIN, 19u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_ACT_INFO_OFF, RKG_DISP_LAYER_ANY },
    { RKG_DISP_SNAP_BLK_WIN, 20u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_DSP_INFO_OFF, RKG_DISP_LAYER_ANY },
    { RKG_DISP_SNAP_BLK_WIN, 21u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_DSP_ST_OFF, RKG_DISP_LAYER_ANY },    // 显示位置
    { RKG_DISP_SNAP_BLK_WIN, 22u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_SCL_FACTOR_OFF, RKG_DISP_LAYER_ANY },
    { RKG_DISP_SNAP_BLK_WIN, 23u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_TRANS_OFF, RKG_DISP_LAYER_ANY },     // 线性写 0
    { RKG_DISP_SNAP_BLK_WIN, 24u, RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_CTRL_OFF, RKG_DISP_MPO_CL_CTRL_MASK },
    // CLUSTER3：同 CLUSTER2 的 10 项（叠加平面要用它，写回要能把它关掉）。
    { RKG_DISP_SNAP_BLK_WIN, 25u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_CTRL0_OFF,
      RKG_DISP_MPO_CL_FMT_MASK | RKG_DISP_MPO_CL_ENABLE | RKG_DISP_MPO_CL_RB_SWAP_MASK },      // CTRL0 格式、使能与 RB 交换
    { RKG_DISP_SNAP_BLK_WIN, 26u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_CTRL1_OFF, RKG_DISP_SNAP_CL_CTRL1_MASK },
    { RKG_DISP_SNAP_BLK_WIN, 27u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_CTRL2_OFF, RKG_DISP_MPO_CL_CTRL2_MASK },
    { RKG_DISP_SNAP_BLK_WIN, 28u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_VIR_OFF, RKG_DISP_LAYER_ANY },       // 行距
    { RKG_DISP_SNAP_BLK_WIN, 29u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_ACT_INFO_OFF, RKG_DISP_LAYER_ANY },
    { RKG_DISP_SNAP_BLK_WIN, 30u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_DSP_INFO_OFF, RKG_DISP_LAYER_ANY },
    { RKG_DISP_SNAP_BLK_WIN, 31u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_DSP_ST_OFF, RKG_DISP_LAYER_ANY },    // 显示位置
    { RKG_DISP_SNAP_BLK_WIN, 32u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_SCL_FACTOR_OFF, RKG_DISP_LAYER_ANY },
    { RKG_DISP_SNAP_BLK_WIN, 33u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_TRANS_OFF, RKG_DISP_LAYER_ANY },     // 线性写 0
    { RKG_DISP_SNAP_BLK_WIN, 34u, RKG_DISP_SNAP_CLUSTER3 + RKG_DISP_MPO_CL_CTRL_OFF, RKG_DISP_MPO_CL_CTRL_MASK },
    // 混合器 4 与 5 的四个 Alpha：整字。CLUSTER3 与 ESMART2 改作叠加平面后各经这两个混合器，
    // 撤回把四个值写回固件留下的样子（开发板开机 0x690 起没读过，EDK2 不写这组寄存器，单测按 0 走）。
    { RKG_DISP_SNAP_BLK_WIN, 35u, RKG_DISP_SNAP_MIXER4 + 0x0u, RKG_DISP_LAYER_ANY },          // 混合器 4 src_color_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 36u, RKG_DISP_SNAP_MIXER4 + 0x4u, RKG_DISP_LAYER_ANY },          // 混合器 4 dst_color_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 37u, RKG_DISP_SNAP_MIXER4 + 0x8u, RKG_DISP_LAYER_ANY },          // 混合器 4 src_alpha_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 38u, RKG_DISP_SNAP_MIXER4 + 0xCu, RKG_DISP_LAYER_ANY },          // 混合器 4 dst_alpha_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 39u, RKG_DISP_SNAP_MIXER5 + 0x0u, RKG_DISP_LAYER_ANY },          // 混合器 5 src_color_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 40u, RKG_DISP_SNAP_MIXER5 + 0x4u, RKG_DISP_LAYER_ANY },          // 混合器 5 dst_color_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 41u, RKG_DISP_SNAP_MIXER5 + 0x8u, RKG_DISP_LAYER_ANY },          // 混合器 5 src_alpha_ctrl
    { RKG_DISP_SNAP_BLK_WIN, 42u, RKG_DISP_SNAP_MIXER5 + 0xCu, RKG_DISP_LAYER_ANY },          // 混合器 5 dst_alpha_ctrl
    // 第一个口的同步极性：VO1_GRF CON0 [6:5]（hiword 写、立即生效）。在项表末尾，写回时最先写的两项之一。
    { RKG_DISP_SNAP_BLK_GRF,  0u, RKG_DISP_VO_GRF_CON0_OFF, RKG_DISP_VO_GRF_CON0_POL0_MASK },
    // 第一个口的颜色格式 [3:0] 与位深 [7:4]：VO1_GRF CON3（hiword 写）。换模式的控制器配置按线路编码与位深写它，写回
    // 按快照值无条件还原，不按编码记录判断：记录在控制器配置写过 GRF 之后失败时可能没有更新。
    { RKG_DISP_SNAP_BLK_GRF,  1u, RKG_DISP_VO_GRF_CON3_OFF, RKG_DISP_VO_GRF_CON3_COLOR0_MASK },
};

// 开关 ColorTransform 为 1 时项表多一项（下标 30 的 3D 表控制寄存器）；为 0 时取项跳过它，项数与内容与起点相同。
static uint32_t RkgDispCalcSnapCtmOn;

static uint32_t
RkgDispCalcSnapTotal (void)
{
  return RKG_DISP_SNAP_ITEM_COUNT + ((RkgDispCalcSnapCtmOn != 0u) ? 1u : 0u);
}

// 取正向表的一项。开关为 0 时下标 30 及其后跳过 3D 表控制项，因此下标 30 对应 HDMI 的第一项。
static const RKG_DISP_SNAP_ITEM *
RkgDispCalcSnapAt (uint32_t Index)
{
  if (Index >= RkgDispCalcSnapTotal()) {
    return NULL;
  }
  if (RkgDispCalcSnapCtmOn == 0u && Index >= RKG_DISP_SNAP_CTM_INDEX) {
    return &RkgDispPort0SnapTable[Index + 1u];
  }
  return &RkgDispPort0SnapTable[Index];
}

// 开关 ColorTransform 为 1 时第一个口的快照多一项（VP2 的 3D 表控制寄存器），项数 86 → 87；开关为 0 时
// 项数与内容与起点逐项相同。SnapCtmSet 在取快照之前由 RkgDispCreate 调一次；保存值由 RkgDispCtmSnapForceOff 按
// RkgDispCtmSnapCtrl（dispout_ctm.h）清掉两位使能，整组写回时 3D 表一定关闭。
// RkgDispCreate 在取快照之前按开关调一次。On 只有 1 才计入 3D 表控制项。
void
RkgDispCalcSnapCtmSet (uint32_t On)
{
  RkgDispCalcSnapCtmOn = (On != 0u) ? 1u : 0u;
}

// 第一个口快照的项表。表只描述寄存器（块、块内序号、偏移、读改写掩码），值另存在 RKG_DISP.Port0Snap。
// SnapItem 按点亮顺序取（正向下标），SnapRestoreItem 按写回顺序取（越界或 Out 为空返回 0）：
//   1) GRF（2 项，restore 0..1）：VO1_CON3 颜色与位深、VO1_CON0 同步极性（立即生效，在唤醒 VP2 前写好）；
//   2) VP2（16 项，ColorTransform = 1 时 17 项，restore 2..17 或 2..18）：块内倒序，至 DSP_CTRL 清待机位；
//   3) IF（2 项，restore 18..19 或 19..20）：DSP_IF_EN → DSP_IF_CTRL，其后发第 1 笔 CFG_DONE 唤醒 VP2 出像素流；
//   4) HDMI（11 项，restore 20..30 或 21..31）：VP2 出时序拉起 IPI 与 VIDQP 时钟后，块内倒序写回控制器寄存器；
//   5) WIN（43 项，restore 31..73 或 32..74）：块内倒序（混合器 → CLUSTER3 → CLUSTER2 → 光标 → ESMART2，先关两个
//      Cluster 再开 ESMART2），其后连同 FwScanPa 发第 2 笔 CFG_DONE；
//   6) PHY（12 项，restore 74..85 或 75..86）：排在最末，循环内不逐项写（由最前面的 PHY0 重走初始化代替）。
// SnapBlockCount 给某一块的项数（块号越界返回 0），SnapCommitAfter 说明"这一项写完之后要不要发 CFG_DONE"：
// 每段连续的 VOP2 影子寄存器末尾（IF 末尾的 DSP_IF_CTRL 与 WIN 末尾的 ESMART2 SCL_FACTOR）返回 1，其余返回 0，
// 因此整次写回共两笔 CFG_DONE（第 1 笔提交 VP2 与接口位，第 2 笔把窗口块与 FwScanPa 同一笔提交）。
// SnapMerge 是写回的合入算式 (Cur & ~Mask) | (Saved & Mask)：只改本项覆盖的位，别的口与别的功能的位保持现值。
uint32_t
RkgDispCalcSnapItemCount (void)
{
  return RkgDispCalcSnapTotal();
}

// 取正向表的一项（点亮顺序）。Out 为空或 Index 越界时返回 0，*Out 不动。
uint32_t
RkgDispCalcSnapItem (uint32_t Index, RKG_DISP_SNAP_ITEM *Out)
{
  const RKG_DISP_SNAP_ITEM *It;

  if (Out == NULL) {
    return 0u;
  }
  It = RkgDispCalcSnapAt(Index);
  if (It == NULL) {
    return 0u;
  }
  *Out = *It;
  return 1u;
}

// 按块号与块内序号取正向表的一项。项表在表尾追加或在表前插入之后，正向下标随表的增删改变，只有 Block 与
// Slot 是稳定的名字；需要按名字取一项（例如窗口块槽 3 的 ESMART2 REGION0_CTRL）时用这一入口，不用表尾倒推的
// 下标算式。第一项 Block 与 Slot 都相等的拷进 Out 并返回 1；找不到或 Out 为空返回 0，*Out 不动。
uint32_t
RkgDispCalcSnapFind (uint32_t Block, uint32_t Slot, RKG_DISP_SNAP_ITEM *Out)
{
  RKG_DISP_SNAP_ITEM It;
  uint32_t           I;
  uint32_t           Total;

  if (Out == NULL) {
    return 0u;
  }
  Total = RkgDispCalcSnapItemCount();
  for (I = 0; I < Total; I++) {
    if (RkgDispCalcSnapItem(I, &It) == 0u) {
      break;
    }
    if (It.Block == Block && It.Slot == Slot) {
      *Out = It;
      return 1u;
    }
  }
  return 0u;
}

// 将写回下标（0..Total-1）映射到正向表下标（0..Total-1）。块顺序为 GRF(2) → VP2(16/17) → IF(2) → HDMI(11) →
// WIN(43) → PHY(12)，每一块内部保持正向表的严格倒序。调用方已核对 Index < Total。
static uint32_t
RkgDispCalcSnapRestoreIndex (uint32_t Index)
{
  uint32_t Total = RkgDispCalcSnapTotal();
  uint32_t VpCount = RKG_DISP_SNAP_VP2_COUNT + ((RkgDispCalcSnapCtmOn != 0u) ? 1u : 0u);

  if (Index < RKG_DISP_SNAP_GRF_COUNT) {
    return Total - 1u - Index;
  }
  if (Index < RKG_DISP_SNAP_GRF_COUNT + VpCount + RKG_DISP_SNAP_IF_COUNT) {
    return (RKG_DISP_SNAP_PHY_COUNT + RKG_DISP_SNAP_IF_COUNT + VpCount - 1u) - (Index - RKG_DISP_SNAP_GRF_COUNT);
  }
  if (Index < RKG_DISP_SNAP_GRF_COUNT + VpCount + RKG_DISP_SNAP_IF_COUNT + RKG_DISP_SNAP_HDMI_COUNT) {
    return (RKG_DISP_SNAP_PHY_COUNT + RKG_DISP_SNAP_IF_COUNT + VpCount + RKG_DISP_SNAP_HDMI_COUNT - 1u) -
           (Index - (RKG_DISP_SNAP_GRF_COUNT + VpCount + RKG_DISP_SNAP_IF_COUNT));
  }
  if (Index < RKG_DISP_SNAP_GRF_COUNT + VpCount + RKG_DISP_SNAP_IF_COUNT + RKG_DISP_SNAP_HDMI_COUNT +
                  RKG_DISP_SNAP_WIN_COUNT) {
    return (RKG_DISP_SNAP_PHY_COUNT + RKG_DISP_SNAP_IF_COUNT + VpCount + RKG_DISP_SNAP_HDMI_COUNT +
            RKG_DISP_SNAP_WIN_COUNT - 1u) -
           (Index - (RKG_DISP_SNAP_GRF_COUNT + VpCount + RKG_DISP_SNAP_IF_COUNT + RKG_DISP_SNAP_HDMI_COUNT));
  }
  return Total - 1u - Index;
}

// 取写回表的一项（GRF → VP2 → IF → HDMI → WIN → PHY，各块内倒序）。参数与返回值的口径同 RkgDispCalcSnapItem。
uint32_t
RkgDispCalcSnapRestoreItem (uint32_t Index, RKG_DISP_SNAP_ITEM *Out)
{
  uint32_t Total;

  if (Out == NULL) {
    return 0u;
  }
  Total = RkgDispCalcSnapTotal();
  if (Index >= Total) {
    return 0u;
  }
  return RkgDispCalcSnapItem(RkgDispCalcSnapRestoreIndex(Index), Out);
}

// 某一块的项数。块号越界返回 0。
uint32_t
RkgDispCalcSnapBlockCount (uint32_t Block)
{
  uint32_t I;
  uint32_t N = 0u;

  if (Block >= RKG_DISP_SNAP_BLK_COUNT) {
    return 0u;
  }
  for (I = 0u; I < RkgDispCalcSnapTotal(); I++) {
    const RKG_DISP_SNAP_ITEM *It = RkgDispCalcSnapAt(I);

    if (It != NULL && It->Block == Block) {
      N++;
    }
  }
  return N;
}

// 这一块是不是 VOP2 主窗里的影子寄存器（接口位、VP2、窗口块）：每段连续的影子寄存器末尾由一笔 CFG_DONE 提交。
static uint32_t
RkgDispCalcSnapShadow (uint32_t Block)
{
  return (Block == RKG_DISP_SNAP_BLK_IF || Block == RKG_DISP_SNAP_BLK_VP2 || Block == RKG_DISP_SNAP_BLK_WIN) ? 1u : 0u;
}

// 这一项写完之后要不要发 CFG_DONE。写回序列有两段连续的 VOP2 影子寄存器：
//   1) VP2 + 接口位（最末一项是 DSP_IF_CTRL 0x02C，restore 下标 19，ColorTransform = 1 时 20）：发第 1 笔 CFG_DONE，
//      提交 OVL_CTRL、VP2 时序/清待机位与接口位（不写 FwScanPa），解除 VP2 待机以打开 hdmi0 的 IPI 与 VIDQP 时钟；
//   2) 窗口块（最末一项是 ESMART2 SCL_FACTOR 0x1C34，restore 下标 73，ColorTransform = 1 时 74）：发第 2 笔 CFG_DONE，
//      把 43 个窗口项与 FwScanPa 放进同一笔提交。
// 当前项是影子寄存器且下一项不是影子寄存器时返回 1，其余项与越界返回 0。
uint32_t
RkgDispCalcSnapCommitAfter (uint32_t RestoreIndex)
{
  RKG_DISP_SNAP_ITEM It;
  RKG_DISP_SNAP_ITEM Next;

  if (RkgDispCalcSnapRestoreItem(RestoreIndex, &It) == 0u || RkgDispCalcSnapShadow(It.Block) == 0u) {
    return 0u;
  }
  if (RkgDispCalcSnapRestoreItem(RestoreIndex + 1u, &Next) != 0u && RkgDispCalcSnapShadow(Next.Block) != 0u) {
    return 0u;
  }
  return 1u;
}

// 写回一笔的合入值：(现值 & ~Mask) | (快照值 & Mask)。Mask 为 0 时等于现值（什么都不改），
// 0xFFFFFFFF 时整字换成快照值。别的口与别的功能的位保持现值。
uint32_t
RkgDispCalcSnapMerge (uint32_t Cur, uint32_t Saved, uint32_t Mask)
{
  return (Cur & ~Mask) | (Saved & Mask);
}

// ---- 写回时 PHY0 不逐项写，按快照时的像素时钟重走初始化 -------------------------------------------------------------
// 换模式第 1 步一开始就置 PHY0 的 lane 复位（SOFTRST_CON03 的 0x2000），这一位不在快照里；锁相环参数也不能在运行中
// 原地改写（没有"复位 → PLL_EN → 等锁定 → 放复位"）。所以 PHY0 的 12 项都不逐项写：自快照以来换模式写过 PHY0 时，
// 写回最先按快照时的像素时钟把 PHY0 的锁相环与 lane 重新初始化一遍；没写过就不访问 PHY0。其余三块照旧按项读改写。

// 写回时 PHY0 不逐项写。SnapRestoreWrites 返回 1 = 这一项按快照读改写（PHY0 的 12 项与越界返回 0）；
// SnapRestoreRelock 返回 1 = 这次写回要在最前面按快照时的像素时钟重走 PHY0（PhyTouched 是 Port0PhyTouched）；
// Port0PhyTouchedNext 给 Port0PhyTouched 的下一个值：PhyWritten = 换模式走到第 1 步、开始写 PHY0，RelockOk = 重走成功。
// Port0SnapClockKhz 给快照时的像素时钟（kHz）：Start 读回的 VP2 时序加刷新率（0 = 按 60 Hz），读回不可用返回 0。
// 写回走到第 RestoreIndex 项时要不要按快照读改写这一项。PHY0 的 12 项返回 0（重走或不访问，都不逐项写），越界返回 0。
uint32_t
RkgDispCalcSnapRestoreWrites (uint32_t RestoreIndex)
{
  RKG_DISP_SNAP_ITEM It;

  if (RkgDispCalcSnapRestoreItem(RestoreIndex, &It) == 0u) {
    return 0u;
  }
  return (It.Block != RKG_DISP_SNAP_BLK_PHY) ? 1u : 0u;
}

// 这次写回要不要重走 PHY0。PhyTouched 是 RKG_DISP.Port0PhyTouched（自快照以来换模式写过 PHY0、还没重走成功）。
// 返回 1 时驱动在写回的最前面、映射 HDMI0 与写其余各项之前重走一次；返回 0 时 PHY0 一位都不写：没换过模式就停止设备时，
// 第一个口不该断一下信号，也不该多一个失败点。
uint32_t
RkgDispCalcSnapRestoreRelock (uint32_t PhyTouched)
{
  return (PhyTouched != 0u) ? 1u : 0u;
}

// Port0PhyTouched 的下一个值。PhyWritten 非 0 = 换模式走到第 1 步、开始写 PHY0（换模式成功后也保持置位，停止时照样重走）；
// RelockOk 非 0 = 这次写回按快照时钟重走成功，PHY0 已回到快照时的样子。重走失败或没重走时保持原值，下一次写回再重走。
uint32_t
RkgDispCalcPort0PhyTouchedNext (uint32_t Touched, uint32_t PhyWritten, uint32_t RelockOk)
{
  if (RelockOk != 0u) {
    return 0u;
  }
  if (PhyWritten != 0u) {
    return 1u;
  }
  return (Touched != 0u) ? 1u : 0u;
}

// 快照时第一个口的像素时钟（kHz），重走 PHY0 初始化就按它。取 Start 读回的 VP2 时序与当时的刷新率，算式与目标 0
// 报给系统的模式相同（RkgDispCalcSignalFromTiming，RefreshHz 为 0 时按 60 Hz）。TimingValid 为 0 或读回不可用时
// 返回 0：不拿 CEA 回退的 148.5 MHz 冒充固件的时钟，调用方据此不重走、保持现状。
uint32_t
RkgDispCalcPort0SnapClockKhz (uint32_t TimingValid, uint32_t HTotalHsEnd, uint32_t HactStEnd, uint32_t VTotalVsEnd,
                              uint32_t VactStEnd, uint32_t DspCtrl, uint32_t RefreshHz)
{
  uint32_t Pr = 0u;

  if (TimingValid == 0u) {
    return 0u;
  }
  if (RkgDispCalcSignalFromTiming(HTotalHsEnd, HactStEnd, VTotalVsEnd, VactStEnd, DspCtrl, RefreshHz, NULL, NULL,
                                  NULL, NULL, NULL, NULL, &Pr, NULL) == 0u) {
    return 0u;
  }
  return (uint32_t)(((uint64_t)Pr + 500u) / 1000u);
}

// ---- 快照时钟的核对、快照时钟为 0 时拒绝 ----------------------------------------------------------------------------
// 快照时钟按 VP2 时序与当时的刷新率算，刷新率还没测到时按 60 Hz。固件设的若是 50 Hz（总 2640×1125），会算成 178.2 MHz，
// 按它重走 PHY0 后第一个口黑屏。所以取快照时拿算出的时钟查锁相环参数，照重走初始化的写入计划算出 PHY0 快照 12 项
// 该是什么，与快照逐项比，对上了才认这个时钟。

// 核对快照时钟。Cfg 是按 ClockKhz 查到的锁相环参数（查不到传 NULL）；Scratch 是调用方给的计划缓冲（RKG_DISP_PHY_PLAN_MAX
// 项，内核栈放不下，由调用方从池里分配）。Got 是快照 PHY0 12 项按槽号的值（已按掩码），GotMask 的 bit n = 槽 n 取到了。
// 期望值 = 端口 0 的锁相环相计划里落在该偏移的各笔按顺序合入后的结果再按项表掩码取，Want 非空时按槽号回这 12 个值。
// 回 ClockKhz = 12 项都取到且都等于期望值；返回 0 = 不认这个时钟，*BadMask 是对不上的槽位图（没取到、计划没盖全掩码的项
// 也算对不上；ClockKhz 为 0、没有参数或计划建不起来时 12 位全置）。
uint32_t
RkgDispCalcPort0SnapClockConfirm (uint32_t ClockKhz, const RKG_DISP_PHY_ROPLL *Cfg, RKG_DISP_PHY_WRITE *Scratch,
                                  uint32_t ScratchMax, const uint32_t *Got, uint32_t GotMask, uint32_t *Want,
                                  uint32_t *BadMask)
{
  uint32_t N = 0u;
  uint32_t Bad = 0u;
  uint32_t I;
  uint32_t J;

  if (Want != NULL) {
    for (I = 0u; I < RKG_DISP_SNAP_PHY_COUNT; I++) {
      Want[I] = 0u;
    }
  }
  if (ClockKhz != 0u && Cfg != NULL && Scratch != NULL && Got != NULL) {
    // 快照是固件的 8 位时序：计划按 8 位建（CmnPlan 带位深）。
    N = RkgDispHdptxPhyCmnPlan(&RkgDispPortHw[RKG_DISP_PORT0], Cfg, 8u, Scratch, ScratchMax, NULL);
  }
  if (N == 0u) {
    Bad = (1u << RKG_DISP_SNAP_PHY_COUNT) - 1u;
  }
  for (I = 0u; N != 0u && I < RkgDispCalcSnapTotal(); I++) {
    const RKG_DISP_SNAP_ITEM *It = RkgDispCalcSnapAt(I);
    uint32_t                  V = 0u;
    uint32_t                  Covered = 0u;

    if (It == NULL || It->Block != RKG_DISP_SNAP_BLK_PHY || It->Slot >= RKG_DISP_SNAP_PHY_COUNT) {
      continue;
    }
    // 照执行侧的合入（dispout_hdptx.c 的 RkgDispHdptxApply）：Mask 为 0 整字写，否则只改 Mask 位。
    for (J = 0u; J < N; J++) {
      const RKG_DISP_PHY_WRITE *W = &Scratch[J];

      if (W->Space != RKG_DISP_PHY_SP_PHY || W->Off != It->Off) {
        continue;
      }
      if (W->Mask == 0u) {
        V = W->Val;
        Covered = 0xFFFFFFFFu;
      } else {
        V = (V & ~W->Mask) | (W->Val & W->Mask);
        Covered |= W->Mask;
      }
    }
    V &= It->Mask;
    if (Want != NULL) {
      Want[It->Slot] = V;
    }
    if ((It->Mask & ~Covered) != 0u || (GotMask & (1u << It->Slot)) == 0u || Got[It->Slot] != V) {
      Bad |= 1u << It->Slot;
    }
  }
  if (BadMask != NULL) {
    *BadMask = Bad;
  }
  return (Bad == 0u) ? ClockKhz : 0u;
}

// 快照时钟为 0 时的拒绝与计数。*Count 是本次快照以来因写回无从重走 PHY0（Port0RelockKhz 为 0）拒绝换模式或跳过
// 重走的次数（RKG_DISP.Port0NoClock）。返回 0 = 重走时钟不为 0，放行，*Count 不动；回非 0 = 拒绝，*Count 加 1（到顶不再加）
// 并回加过之后的值。调用方只在返回 1 时写那一行 E，之后只计数（同一个原因只写第一次）。
// Count 为空时按拒绝返回 1。
uint32_t
RkgDispCalcPort0NoClock (uint32_t RelockKhz, uint32_t *Count)
{
  if (RelockKhz != 0u) {
    return 0u;
  }
  if (Count == NULL) {
    return 1u;
  }
  if (*Count != 0xFFFFFFFFu) {
    (*Count)++;
  }
  return *Count;
}

// ---- 第一个口的时钟：PHY0 在不在出、两个量取什么 ---------------------------------------------------------------
// 拆成两个量的原因：固件实际在出的像素时钟与写回时重走 PHY0 用的时钟不一定相同，而且后者在"PHY0 没在出"时仍有值。
// 取快照时一次定下（RkgDispCalcPort0SnapClock），之后只读。判据的依据：
//   * Linux rk_hdptx_phy_clk_recalc_rate 先看 GRF HDPTX_CON0 的 I_PLL_EN，再看 CMN_REG(0008) 的 LCPLL 位，
//     最后按锁相环寄存器反算 [参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:2753-2891]；
//   * 系统那边 PHY0 是否在出像素时钟，还要看 0x218 的 PLL_PCG_CLK_EN（ROPLL 配置结尾置 1）：这一位是 0 时
//     PHY 的像素时钟输出门没开。

// PHY0 是不是正在出 TMDS 像素时钟。四条都成立才算：GRF CON0 读到且 I_PLL_EN = 1；PHY 0x020 读到且 bit4 是 0
// （bit4 置位是 LCPLL，即 FRL 模式，本项目不实施，按"没在出 TMDS"处理）；快照 0x218 的 bit0 = 1；按寄存器反算的
// 码率不为 0。不成立时 *Why 给第一条不成立的原因（RKG_DISP_P0LIVE_WHY_*）。GrfRead 为 0 表示 CON0 没读到。
uint32_t
RkgDispCalcPort0PhyLive (uint32_t GrfRead, uint32_t GrfCon0, uint32_t Mode8, uint32_t Pcg, uint32_t RateKhz,
                         uint32_t *Why)
{
  uint32_t W = RKG_DISP_P0LIVE_WHY_NONE;

  if ((GrfRead == 0u) || ((GrfCon0 & RKG_DISP_PHY_GRF_I_PLL_EN) == 0u)) {
    W = (GrfRead == 0u) ? RKG_DISP_P0LIVE_WHY_GRF : RKG_DISP_P0LIVE_WHY_PLL_EN;
  } else if ((Mode8 & 0x10u) != 0u) {
    W = RKG_DISP_P0LIVE_WHY_LCPLL;
  } else if ((Pcg & 0x1u) == 0u) {
    W = RKG_DISP_P0LIVE_WHY_PCG;
  } else if (RateKhz == 0u) {
    W = RKG_DISP_P0LIVE_WHY_RATE;
  }
  if (Why != NULL) {
    *Why = W;
  }
  return (W == RKG_DISP_P0LIVE_WHY_NONE) ? RKG_DISP_P0LIVE_YES : RKG_DISP_P0LIVE_NO;
}

// 上面那个原因码的英文名（日志用）。
const char *
RkgDispCalcPort0PhyLiveName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_P0LIVE_WHY_NONE:
      return "phy0 is driving a pixel clock";
    case RKG_DISP_P0LIVE_WHY_GRF:
      return "grf not read";
    case RKG_DISP_P0LIVE_WHY_PLL_EN:
      return "pll_en 0";
    case RKG_DISP_P0LIVE_WHY_LCPLL:
      return "lcpll (frl) mode";
    case RKG_DISP_P0LIVE_WHY_PCG:
      return "pcg clk_en 0";
    case RKG_DISP_P0LIVE_WHY_RATE:
      return "rate 0";
    default:
      return "unknown";
  }
}

// 结论码的英文名（日志与拒绝行用）。
const char *
RkgDispCalcPort0SnapPhyName (uint32_t Verdict)
{
  switch (Verdict) {
    case RKG_DISP_P0SPHY_EXACT:
      return "EXACT";
    case RKG_DISP_P0SPHY_RATE:
      return "RATE";
    case RKG_DISP_P0SPHY_DARK:
      return "DARK";
    case RKG_DISP_P0SPHY_FOREIGN:
      return "FOREIGN";
    case RKG_DISP_P0SPHY_NOCLOCK:
      return "NOCLOCK";
    default:
      return "UNREAD";
  }
}

// 取快照时第一个口时钟的判定，先命中的为准：
//   1. PHY0 的 12 项没取全：UNREAD，两个量都为 0；
//   2. 按 K、Alt、R 的次序第一个通过 12 项核对的候选 C（候选已由调用方按这个次序去 0 去重）：EXACT，两个量都为 C；
//   3. PHY0 在出像素时钟、且按 R 有锁相环参数：RATE，两个量都为 R（重走时按驱动的参数锁到同一频率）；
//   4. K 不为 0 且按 K 有参数：DARK（没在出）或 FOREIGN（在出、但 R 没有参数），快照时钟 0、重走时钟 K：
//      PHY0 没在出 TMDS 像素时钟就没有"固件的样子"可保，写回按驱动自己的参数锁到 VP2 时序的时钟，与 VP2 自洽；
//   5. 其余：NOCLOCK，两个量都为 0，换模式第 0 步照旧拒绝。
// K 是 VP2 时序与刷新率算出的时钟（RkgDispCalcPort0SnapClockKhz），Alt 是它的 1000/1001 一档，R 是按 PHY0 的
// 锁相环寄存器反算的时钟（RkgDispHdptxRopllRateFromRegs）。ExactK / ExactAlt / ExactR 由调用方按同样次序逐个核对得出。
uint32_t
RkgDispCalcPort0SnapClock (uint32_t ItemsComplete, uint32_t K, uint32_t ExactK, uint32_t Alt, uint32_t ExactAlt,
                           uint32_t R, uint32_t ExactR, uint32_t Live, uint32_t KHasPll, uint32_t RHasPll,
                           RKG_DISP_P0_SNAPCLK *Out)
{
  RKG_DISP_P0_SNAPCLK   R0;
  RKG_DISP_P0_SNAPCLK  *P = (Out != NULL) ? Out : &R0;
  uint32_t              Verdict;
  uint32_t              Candidate = RKG_DISP_P0SC_NONE;
  uint32_t              Snap = 0u;
  uint32_t              Relock = 0u;

  if (ItemsComplete == 0u) {
    Verdict = RKG_DISP_P0SPHY_UNREAD;
  } else if (ExactK != 0u) {
    Verdict = RKG_DISP_P0SPHY_EXACT;
    Candidate = RKG_DISP_P0SC_VP2;
    Snap = K;
    Relock = K;
  } else if (ExactAlt != 0u) {
    Verdict = RKG_DISP_P0SPHY_EXACT;
    Candidate = RKG_DISP_P0SC_ALT;
    Snap = Alt;
    Relock = Alt;
  } else if (ExactR != 0u) {
    Verdict = RKG_DISP_P0SPHY_EXACT;
    Candidate = RKG_DISP_P0SC_READBACK;
    Snap = R;
    Relock = R;
  } else if ((Live != 0u) && (RHasPll != 0u)) {
    Verdict = RKG_DISP_P0SPHY_RATE;
    Snap = R;
    Relock = R;
  } else if ((K != 0u) && (KHasPll != 0u)) {
    Verdict = (Live != 0u) ? RKG_DISP_P0SPHY_FOREIGN : RKG_DISP_P0SPHY_DARK;
    Relock = K;
  } else {
    Verdict = RKG_DISP_P0SPHY_NOCLOCK;
  }
  P->Verdict = Verdict;
  P->Candidate = Candidate;
  P->SnapKhz = Snap;
  P->RelockKhz = Relock;
  return Verdict;
}

// ---- hdmi0 控制器能不能访问这个偏移 ---------------------------------------------------------------------------------
// 表是第二个口（hdmi1）已经访问过的偏移与第一个口音频寄存器（platform.md 的"HDMI 控制器的音频寄存器"表）的并集，
// 读与写分开标：前一部分来自 driver/dispout_ddc.c 的 I2CM 一笔一笔与 controller 配置的六步（dispout_hdmiqp.c），
// 后者与快照的 HDMI0 那 11 项是同一批偏移；音频部分的方向按 Linux 的访问方式，0x040 只写且读会挂住总线，
// 0x82C、0xC20～0xC28、0xE60、0xE64 只写。第一个口只许访问名单里的，名单外的一律不访问：读了会挂住总线的
// 0x40、0x148、0x804 连名单都不进，0xEC 只写不读。
// 0x0FC 与 0x960 两项：EDK2 与 Linux 对这两个偏移都只写不读（0x0FC 是 I2CM 写数据、0x960 是源端扰码开关），
// 第二个口只写它们，所以这里也只收"写"这一向，读一律回 WRITE_ONLY。第一个口写显示器的 SCDC
// 要经 0x0FC、开或关源端扰码要经 0x960，两项进了名单这条路才走得通；任何路径都不读它们（读会挂总线）。
typedef struct _RKG_DISP_CALC_HDMI0_ACCESS {
  uint32_t Off;
  uint32_t Read;    // 1 = 可读
  uint32_t Write;   // 1 = 可写
} RKG_DISP_CALC_HDMI0_ACCESS;

static const RKG_DISP_CALC_HDMI0_ACCESS RkgDispCalcHdmi0AccessTable[] = {
  { 0x044u, 1u, 1u },   // GLOBAL_SWDISABLE：清 bit10 打开音频数据通路
  { 0x0B0u, 1u, 0u },   // CMU_STATUS：只读的状态（时钟守卫读它）
  { 0x0ECu, 0u, 1u },   // I2CM_CONTROL0：写 1 = 软复位；读这一笔会触发复位
  { 0x0F4u, 1u, 1u },   // I2CM_INTERFACE_CONTROL0
  { 0x0F8u, 1u, 1u },   // I2CM_INTERFACE_CONTROL1（段指针）
  { 0x0FCu, 0u, 1u },   // I2CM_INTERFACE_WRDATA_0_3：写数据，EDK2 与 Linux 都只写不读
  { 0x10Cu, 1u, 0u },   // I2CM_INTERFACE_RDDATA_0_3：读数据
  { 0x820u, 1u, 1u },   // AUDIO_INTERFACE_CONFIG0：输入接口与数据线
  { 0x82Cu, 0u, 1u },   // AUDIO_INTERFACE_CONTROL0：清音频 FIFO；只写
  { 0x864u, 1u, 1u },   // FRAME_COMPOSER_CONFIG9 KEEPOUT_REKEY_CFG
  { 0x8E0u, 1u, 1u },   // HDCP2LOGIC_CONFIG0
  { 0x960u, 0u, 1u },   // SCRAMB_CONFIG0：源端扰码开关，EDK2 与 Linux 都只写不读
  { 0x968u, 1u, 1u },   // LINK_CONFIG0
  { 0xA9Cu, 1u, 1u },   // PKTSCHED_PKT_CONFIG1
  { 0xAA8u, 1u, 1u },   // PKTSCHED_PKT_EN
  { 0xAACu, 1u, 1u },   // PKTSCHED_PKT_CONTROL0
  { 0xBC0u, 1u, 1u },   // PKT_VSI_CONTENTS0（厂商信息帧的三个内容字）
  { 0xBC4u, 1u, 1u },
  { 0xBC8u, 1u, 1u },
  { 0xBE0u, 1u, 1u },   // PKT_AVI_CONTENTS0
  { 0xBE4u, 1u, 1u },
  { 0xBE8u, 1u, 1u },
  { 0xBECu, 1u, 1u },
  { 0xBF0u, 1u, 1u },   // PKT_AVI_CONTENTS4
  { 0xC20u, 0u, 1u },   // PKT_AUDI_CONTENTS0：音频信息帧；只写
  { 0xC24u, 0u, 1u },   // PKT_AUDI_CONTENTS1：只写
  { 0xC28u, 0u, 1u },   // PKT_AUDI_CONTENTS2：只写
  { 0xC60u, 1u, 1u },   // PKT_DRMI_CONTENTS0（DRM 静态元数据信息帧的八个字）
  { 0xC64u, 1u, 1u },
  { 0xC68u, 1u, 1u },
  { 0xC6Cu, 1u, 1u },
  { 0xC70u, 1u, 1u },
  { 0xC74u, 1u, 1u },
  { 0xC78u, 1u, 1u },
  { 0xC7Cu, 1u, 1u },   // PKT_DRMI_CONTENTS7
  { 0xE20u, 1u, 1u },   // AUDPKT_CONTROL0：通道状态与奇偶位
  { 0xE40u, 1u, 1u },   // AUDPKT_ACR_CONTROL0：N
  { 0xE44u, 1u, 1u },   // AUDPKT_ACR_CONTROL1：CTS
  { 0xE60u, 0u, 1u },   // AUDPKT_CHSTATUS_OVR0：只写
  { 0xE64u, 0u, 1u },   // AUDPKT_CHSTATUS_OVR1：只写
  { 0x3020u, 1u, 1u },  // MAINUNIT_1_INT_STATUS
  { 0x3024u, 1u, 1u },  // MAINUNIT_1_INT_MASK_N
  { 0x3028u, 1u, 1u },  // MAINUNIT_1_INT_CLEAR
};

// 读了会挂住总线的三个偏移：读它整机失去响应，只能断电恢复。
static const uint32_t RkgDispCalcHdmi0HangOff[] = { 0x040u, 0x148u, 0x804u };

// hdmi0 控制器的访问白名单。Write != 0 表示写、0 表示读；返回 RKG_DISP_HDMI0_ACCESS_*（0 = 可以访问）。
// 名单是第二个口已经访问过的偏移：读了会挂住总线的 0x40、0x148、0x804 不在名单里，0xEC 只写不读。
// 端口 0 的控制器访问检查：Write != 0 表示写、0 表示读。返回 RKG_DISP_HDMI0_ACCESS_*，0 是可以访问。
// 白名单之外回 UNKNOWN，所以"名单里没有"与"名单里写着只读"是两种结论，日志能分开。
uint32_t
RkgDispCalcHdmi0Access (uint32_t Off, uint32_t Write)
{
  uint32_t I;

  for (I = 0u; I < (uint32_t)(sizeof(RkgDispCalcHdmi0HangOff) / sizeof(RkgDispCalcHdmi0HangOff[0])); I++) {
    if (Off == RkgDispCalcHdmi0HangOff[I]) {
      return RKG_DISP_HDMI0_ACCESS_HANG;
    }
  }
  for (I = 0u; I < (uint32_t)(sizeof(RkgDispCalcHdmi0AccessTable) / sizeof(RkgDispCalcHdmi0AccessTable[0])); I++) {
    const RKG_DISP_CALC_HDMI0_ACCESS *A = &RkgDispCalcHdmi0AccessTable[I];

    if (A->Off != Off) {
      continue;
    }
    if (Write != 0u) {
      return (A->Write != 0u) ? RKG_DISP_HDMI0_ACCESS_OK : RKG_DISP_HDMI0_ACCESS_READ_ONLY;
    }
    return (A->Read != 0u) ? RKG_DISP_HDMI0_ACCESS_OK : RKG_DISP_HDMI0_ACCESS_WRITE_ONLY;
  }
  return RKG_DISP_HDMI0_ACCESS_UNKNOWN;
}

// 上面结果的固定英文名称（日志用）。不认识的值返回 "unknown"。
// 访问检查结果的固定名称（日志用，程序输出用英文）。不认识的值返回 "unknown"。
const char *
RkgDispCalcHdmi0AccessName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_HDMI0_ACCESS_OK:
      return "ok";
    case RKG_DISP_HDMI0_ACCESS_HANG:
      return "read would hang the bus";
    case RKG_DISP_HDMI0_ACCESS_WRITE_ONLY:
      return "write-only register";
    case RKG_DISP_HDMI0_ACCESS_UNKNOWN:
      return "not an offset the driver accesses";
    case RKG_DISP_HDMI0_ACCESS_READ_ONLY:
      return "read-only register";
    default:
      return "unknown";
  }
}

// 0x811 的 HDMI 只读窗口允许的连续段：偏移与字数。三个段合起来是 14 个字，与上面 hdmi0 访问白名单里可读的那批
// 偏移相同；这段表单独列出来，是因为 0x811 只开放信息帧寄存器，不开放控制器配置用到的其它偏移。
typedef struct _RKG_DISP_CALC_HDMI_DIAG_SEG {
  uint32_t Off;
  uint32_t Words;
} RKG_DISP_CALC_HDMI_DIAG_SEG;

static const RKG_DISP_CALC_HDMI_DIAG_SEG RkgDispCalcHdmiDiagSegs[] = {
  { 0xAA8u, 1u },   // PKTSCHED_PKT_EN：AVI 使能 bit13、DRM 使能 bit17
  { 0xBE0u, 5u },   // PKT_AVI_CONTENTS0～4：AVI 信息帧的五个字
  { 0xC60u, 8u },   // PKT_DRMI_CONTENTS0～7：DRM 静态元数据信息帧的八个字
};

// 一段请求能不能从本口控制器读：返回 RKG_DISP_HDMI_DIAG_WIN_*。整段必须落在同一个连续段内；Off 不在任何段里
// 就是"表外"，段内但整段超出段尾（含 Count 超过 8）就是"跨段"。Count 为 0 不是一段可读的请求，按表外拒绝。
uint32_t
RkgDispCalcHdmiDiagWindow (uint32_t Off, uint32_t Count)
{
  uint32_t I;
  uint32_t SegEnd;

  if (Count == 0u) {
    return RKG_DISP_HDMI_DIAG_WIN_DENIED;
  }
  for (I = 0u; I < (uint32_t)(sizeof(RkgDispCalcHdmiDiagSegs) / sizeof(RkgDispCalcHdmiDiagSegs[0])); I++) {
    const RKG_DISP_CALC_HDMI_DIAG_SEG *S = &RkgDispCalcHdmiDiagSegs[I];

    SegEnd = S->Off + 4u * S->Words;
    if (Off < S->Off || Off >= SegEnd) {
      continue;
    }
    if (Count > 8u || Off + 4u * Count > SegEnd) {
      return RKG_DISP_HDMI_DIAG_WIN_CROSS;
    }
    return RKG_DISP_HDMI_DIAG_WIN_OK;
  }
  return RKG_DISP_HDMI_DIAG_WIN_DENIED;
}

// 上面三个结果的固定英文名称（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcHdmiDiagWindowName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_HDMI_DIAG_WIN_OK:
      return "allowed";
    case RKG_DISP_HDMI_DIAG_WIN_DENIED:
      return "offset not in the 14-word table";
    case RKG_DISP_HDMI_DIAG_WIN_CROSS:
      return "the request crosses the permitted segment";
    default:
      return "unknown";
  }
}

// CMU_STATUS 的三路时钟判定：IPI（bit1）、VIDQP（bit3）、LINKQP（bit5）的 off 位全 0 返回 1，任一是 1 返回 0。
// 控制器配置的时钟守卫与主机单测共用这一份判据。Cmu 是读到的 CMU_STATUS 原值。纯函数。
// CMU_STATUS 的三路时钟判定（纯函数）：IPI（bit1）、VIDQP（bit3）、LINKQP（bit5）的 off 位全 0 才算全开，
// 返回 1；任一位是 1 返回 0。控制器配置的时钟守卫与主机单测共用这一份判据，寄存器读取入口
// （RkgDispHdmiQpCmuClocksOn）也调它。位定义 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/
// synopsys/dw-hdmi-qp.h IPI_CLK_OFF、VIDQPCLK_OFF、LINKQPCLK_OFF]。
uint32_t
RkgDispCalcHdmiQpCmuClocksOn (uint32_t Cmu)
{
  return ((Cmu & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK) == 0u) ? 1u : 0u;
}

// 只看链路时钟一路（LINKQP off 位为 0 返回 1）：口关着时读 EDID 的判据，I2CM 只用这一路。
// 口关着时读 EDID 的时钟判据（纯函数）：DDC 的 I2CM 只用链路时钟，CMU_STATUS 的 LINKQP off 位为 0 返回 1。
// IPI 与 VIDQP 两路不看：它们随 VP 的像素流开，口关着时一定关着（PHY 锁相后开发板读数 0x24a，off 位 0x0a）。
// 只用于 I2CM 的访问；控制器的其它偏移仍按三路全开判（RkgDispCalcHdmiQpCmuClocksOn）。
uint32_t
RkgDispCalcHdmiQpLinkClockOn (uint32_t Cmu)
{
  return ((Cmu & RKG_DISP_HDMIQP_CMU_LINKQPCLK_OFF) == 0u) ? 1u : 0u;
}

// ---- 第一个口接管快照之后的扰码初始状态（纯函数） -------------------------------------------------------------------
// 第一个口接管快照之后的扰码初始状态。0x960 只写不读，只能按快照的像素时钟推断：8 位 RGB 下字符率 =
// 像素时钟，高于 340 000 kHz 返回 RKG_DISP_LINK_STATE_ON，否则（含时钟为 0）返回 RKG_DISP_LINK_STATE_OFF。纯函数。
// 第一个口开机时由固件点亮，驱动没写过源端的 SCRAMB_CONFIG0（0x960），而这一偏移在任何路径都只写不读，读不到
// 现值。EDK2 在字符率高于 340 000 kHz 时一定写 SCRAMB_CONFIG0 = 1，所以这一口是不是在扰码只能按接管快照的像素
// 时钟推断：8 位 RGB 下字符率等于像素时钟，高于 340 000 记"开"，否则（含快照时钟为 0，即读回不可用）记"关"。
// 这个结论用在两个地方：接管快照之后把 Disp->Link[0].State 填对，以及整组写回之后要不要按快照时钟重开扰码。
// 门槛取 dispout_edid.h 的 RKG_DISP_EDID_LINK_DEFAULT_KHZ（340 000），与链路计划的扰码门槛同一个界，不留两套判定。
uint32_t
RkgDispCalcLinkStateFromSnapClock (uint32_t SnapClockKhz)
{
  if (SnapClockKhz > (uint32_t)RKG_DISP_EDID_LINK_DEFAULT_KHZ) {
    return RKG_DISP_LINK_STATE_ON;
  }
  return RKG_DISP_LINK_STATE_OFF;                 // 含快照时钟为 0：读回不可用就按不扰码处理
}

// ---- 第一个口的 SCDC 守护要不要放行（纯函数） -----------------------------------------------------------------------
// 第一个口的 SCDC 守护放行与否。只按新开关 Port0ScdcWatch 判：为 0 时整条第一个口守护关掉、线程连状态都不取。
// 那一拍到底读不读、重不重写仍由 RkgDispCalcScdcWatchStep 按扰码状态判（状态不是"开"整拍跳过），本函数不再比状态。
// FirstPortModeset 不影响放行（只决定状态从链路设置还是快照时钟来），单列入参让这一份判据在主机单测里逐格可查。纯函数。
// 这一格只答"这一拍要不要去跑第一个口那一份守护"，判据是新开关 Port0ScdcWatch：为 0 时整条第一个口守护关掉，
// 线程连状态都不取、一次 DDC 事务都不发；非 0 时才跑那一拍。至于那一拍到底读不读、重不重写，仍由守护那一份
// RkgDispCalcScdcWatchStep 按扰码状态、在不在出图、关没关显示器判（状态不是"开"就整拍跳过），本函数不再比一次
// 状态——按扰码状态决定动不动的地方全仓库只有那一个函数，不在这里加第三处。
// FirstPortModeset 不影响放行与否：它为 1 时第一个口的状态由链路设置写、为 0 时由接管快照的时钟写，两路都可能"开"，
// 也都靠 Port0ScdcWatch 这一格决定要不要守护。收进入参只为让这份判据在主机单测里逐格可查（FirstPortModeset ×
// Port0ScdcWatch × 扰码状态的放行，状态那一维由 RkgDispCalcScdcWatchStep 与之合起来核对），不参与本函数的判定。
uint32_t
RkgDispCalcPort0ScdcWatch (uint32_t FirstPortModeset, uint32_t Port0ScdcWatch)
{
  (void)FirstPortModeset;                         // 换模式开关只决定状态从哪来，不决定要不要放行守护这一拍
  return (Port0ScdcWatch != 0u) ? 1u : 0u;
}

// SCDC 守护的 EDID 门禁判定，返回 1 = 整拍跳过。第一个口只在 FirstPortModeset = 0 且没有有效 EDID 时不因此跳过；
// 第一个口读 EDID 时没有有效 EDID 也跳过。第二个口仍只按 ScdcPresent 判。纯函数。
// SCDC 守护访问显示器之前的 EDID 门禁判定，返回 1 = 整拍跳过。
// 第一个口读 EDID 时，没有有效 EDID 与没声明 SCDC 都跳过，换显示器的空窗不向新显示器发 DDC 事务。
// FirstPortModeset = 0 时驱动不读第一个口的 EDID，没有声明可判；固件 4K60 的配置位丢失后守护是唯一的恢复手段，
// 因此只在这一档且没有有效 EDID 时保留例外。第二个口仍只按 ScdcPresent 判，不看 FirstPortModeset 与 HasEdid。
uint32_t
RkgDispCalcScdcWatchSkip (uint32_t Port, uint32_t FirstPortModeset, uint32_t HasEdid, uint32_t ScdcPresent)
{
  if (Port == RKG_DISP_PORT0 && HasEdid == 0u) {
    return (FirstPortModeset != 0u) ? 1u : 0u;
  }
  return (ScdcPresent == 0u) ? 1u : 0u;
}

// ---- DDC 的 I2CM_INTERFACE_CONTROL0 取值（纯函数） ------------------------------------------------------------------
// DDC 的 I2CM_INTERFACE_CONTROL0（0xF4）取值。三段在该寄存器 [19:1]：从机地址 [11:5]（7 位）、
// 字节地址 [19:12]、操作位 Op（读 0x4、扩展读 0x10、写 0x2，取值见 driver/dispout_ddc.c 的三个常量）。
// Old 是本机读到的原值：bit0 的 FM_EN 与 [31:20] 都要原样带过去，所以本函数只改这三段。
// 0xF4 一次传输要写三段：从机地址 [11:5]（7 位）、字节地址 [19:12]、操作位 [4:1]。三段之外这一字还有
// FM_EN bit0 与本口 I2CM 的其它配置位，它们在传输期间必须保持原样：开发板读到的原值是 0x0007FA00
// 整字写会把 bit0 之外该保留的位改掉。
// 所以本函数只改 [19:1] 里该改的三段，其余位从 Old 带过来；调用方拿它的返回值整字写 0xF4。
// Op 是已经编码好的操作位（读 0x4、扩展读 0x10、写 0x2，见 driver/dispout_ddc.c 的三个常量），
// 落在 [4:1] 之外的位忽略；Slave7 只取 7 位、Reg 只取 8 位，越界部分不串到相邻段里。
uint32_t
RkgDispCalcDdcIctrl0 (uint32_t Old, uint32_t Slave7, uint32_t Reg, uint32_t Op)
{
  const uint32_t Mask = 0x000FFFFEu;   // [19:1] = 字节地址 [19:12] | 从机地址 [11:5] | 操作位 [4:1]

  return (Old & ~Mask) | ((Slave7 & 0x7Fu) << 5) | ((Reg & 0xFFu) << 12) | (Op & 0x1Eu);
}

// ---- I2CM 的初始化与事务两层（纯函数） ------------------------------------------------------------------------------
// 分层按厂商驱动：初始化（软复位、写标准模式 SCL 计数、清 FM_EN、清完成与 NACK）每口只在"需要初始化"时做一次；
// 事务层不软复位，只放开两位中断、写地址、触发、等完成；超时或 NACK 之后才软复位并重试
// [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1085-1121、1174-1191、1257-1272、1291-1340]。
// 软复位之后的第一笔在数据进 RDDATA 之前就报完成（开发板实测：读回上一次 DDC 读剩下的字节），所以每次软复位
// （初始化里的与出错后的）之后先做一笔丢弃的读，两个口、所有从机同一规则；参考没有这一笔，依据是开发板实测。

// 标准模式 SCL 的高低电平计数：计数 = 时长(ns) × 参考时钟(Hz) ÷ 10^9，四舍五入，高电平在 [31:16]、低电平在 [15:0]
// [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1102-1111]。RK3588 的参考时钟 428 571 429 Hz、高低各 5000 ns
// 时得 0x085F085F，与厂商驱动在开发板上写下的值相同。计数超过 16 位时截到 0xFFFF。
uint32_t
RkgDispCalcDdcSclConfig (uint32_t RefclkHz, uint32_t HighNs, uint32_t LowNs)
{
  uint64_t Hi = ((uint64_t)HighNs * RefclkHz + 500000000ull) / 1000000000ull;
  uint64_t Lo = ((uint64_t)LowNs * RefclkHz + 500000000ull) / 1000000000ull;

  if (Hi > 0xFFFFu) {
    Hi = 0xFFFFu;
  }
  if (Lo > 0xFFFFu) {
    Lo = 0xFFFFu;
  }
  return ((uint32_t)Hi << 16) | (uint32_t)Lo;
}

// 事务开头的动作：本口"已初始化"标记为 0 时做初始化，初始化含软复位，所以随后丢弃一笔（NoFlush 非 0 时不丢弃，
// 只给 HdmiTestMask 的对照用）；标记为 1 时什么都不做，直接开始传输。
uint32_t
RkgDispCalcDdcStartActs (uint32_t Ready, uint32_t NoFlush)
{
  uint32_t Acts = 0u;

  if (Ready == 0u) {
    Acts |= RKG_DISP_DDC_ACT_INIT;
    if (NoFlush == 0u) {
      Acts |= RKG_DISP_DDC_ACT_FLUSH;
    }
  }
  return Acts;
}

// 一笔字节传输等到的状态（MAINUNIT_1_INT_STATUS 的三位，0 = 超时）之后的动作：NACK 优先于完成位，NACK 后软复位、
// 等 10 ms 再重试；超时后软复位再重试；其余非 0 状态（完成位或读请求位）取数（读）或判成功（写），不软复位。
// 厂商驱动的中断处理同样把三位中任一位当作这一笔结束、再按 NACK 位分成败
// [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:4254-4270、1174-1191]。软复位之后丢弃一笔，规则同事务开头。
uint32_t
RkgDispCalcDdcByteActs (uint32_t Status, uint32_t NoFlush)
{
  uint32_t Reset = RKG_DISP_DDC_ACT_RESET | RKG_DISP_DDC_ACT_RETRY | ((NoFlush == 0u) ? RKG_DISP_DDC_ACT_FLUSH : 0u);

  Status &= RKG_DISP_DDC_STATUS_DONE | RKG_DISP_DDC_STATUS_READ_REQ | RKG_DISP_DDC_STATUS_NACK;
  if ((Status & RKG_DISP_DDC_STATUS_NACK) != 0u) {
    return Reset | RKG_DISP_DDC_ACT_DELAY;
  }
  if (Status != 0u) {
    return RKG_DISP_DDC_ACT_TAKE;
  }
  return Reset;
}

// 等一笔字节传输完成位的下一步（RKG_DISP_DDC_WAIT_*）。ElapsedUs 是自触发起实际过去的微秒数（调用方按精确的中断时间
// 量，不按轮询次数折算：睡眠段每次醒来的时刻由系统时钟中断定）。两段的取值与理由见 dispout_hdmiqp.h 的常量。
uint32_t
RkgDispCalcDdcWaitStep (uint32_t ElapsedUs)
{
  if (ElapsedUs >= RKG_DISP_DDC_BYTE_TMO_US) {
    return RKG_DISP_DDC_WAIT_TIMEOUT;
  }
  return (ElapsedUs < RKG_DISP_DDC_SPIN_US) ? RKG_DISP_DDC_WAIT_SPIN : RKG_DISP_DDC_WAIT_SLEEP;
}

// 本口"已初始化"标记的新值（事件见 RKG_DISP_DDC_READY_EV_*）。只有一次没有失败的初始化把它置 1；初始化失败不置，
// 下一次事务的 RkgDispCalcDdcStartActs 因此再做一次；清除事件一律返回 0。不认识的事件不改原值。
uint32_t
RkgDispCalcDdcReadyNext (uint32_t Ready, uint32_t Event)
{
  switch (Event) {
    case RKG_DISP_DDC_READY_EV_INIT_OK:
      return 1u;
    case RKG_DISP_DDC_READY_EV_INIT_FAIL:
    case RKG_DISP_DDC_READY_EV_INVALIDATE:
      return 0u;
    default:
      return (Ready != 0u) ? 1u : 0u;
  }
}

// ---- DDC 失败的日志级别（纯函数） --------------------------------------------------------------------------------------
// 同一笔失败只由一处写行：调用方不接管时是 DDC 入口（dispout_ddc.c），接管时是调用方（每秒的 SCDC 守护，
// dispout_hpd.c）。两处各有一份"这个口这个原因写过 E"的位图，互不共用：一处写没写过，不影响另一处的第一条 E。

// DDC 入口的一次失败写什么级别：'E'、'D' 或 0（不写）。
//   * CallerLogs 为 0（点亮、换模式、诊断查询、HDCP 探测）：这个原因第一次写 'E' 并在 *ErrSeen 里置位，之后不写、只由
//     入口计数。它们在确知显示器接着、口开着的时候调，读写不成就是故障。
//   * CallerLogs 非 0（调用方接管失败行）：不写 E，也不置位；Diag 非 0（HdmiTestMask 的 bit10，SCDC 诊断行）时每次写 'D'。
// Why 是 RKG_DISP_DDC_FAIL_*；未定义的取值与 ErrSeen 为空返回 0。
char
RkgDispCalcDdcFailLevel (uint32_t CallerLogs, uint32_t Diag, uint32_t Why, uint32_t *ErrSeen)
{
  if (CallerLogs != 0u) {
    return (char)((Diag != 0u) ? 'D' : 0);
  }
  if (ErrSeen == NULL || Why >= RKG_DISP_DDC_FAIL_COUNT || (*ErrSeen & (1u << Why)) != 0u) {
    return 0;
  }
  *ErrSeen |= 1u << Why;
  return 'E';
}

// SCDC 守护的一拍读不到或写不进时，守护那一行写什么级别：'W' 或 'E'。返回 'E' 时在 *ErrSeen 里置这个原因的位。
//   * InGrace 非 0（点亮或换模式后的宽限期内，RkgDispCalcScdcGraceActive）：'W'。刚点亮时显示器要一段时间才锁上，
//     这期间读写不成不是故障。
//   * 时钟关着与 HPD 低（含传输途中掉下去）：'W'。前者是本驱动自己关的，后者是显示器没接、正在拔或自己撤销 HPD；
//     参考实现对传输途中 HPD 低也只记 dev_dbg，对超时与 NACK 记 dev_err
//     [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1159-1163、1174-1194、1244-1248、1258-1275]。
//   * 其余原因在宽限期外：第一次 'E'，之后 'W'。真实的 SCDC 故障因此有一条 E，又不会每拍一条。
//   * 不是 DDC 入口给的失败（RKG_DISP_DDC_FAIL_NONE）、未定义的取值、ErrSeen 为空：'W'。
char
RkgDispCalcScdcWatchFailLevel (uint32_t Why, uint32_t InGrace, uint32_t *ErrSeen)
{
  if (InGrace != 0u || Why == RKG_DISP_DDC_FAIL_CMU || Why == RKG_DISP_DDC_FAIL_HPD ||
      Why >= RKG_DISP_DDC_FAIL_COUNT || ErrSeen == NULL || (*ErrSeen & (1u << Why)) != 0u) {
    return 'W';
  }
  *ErrSeen |= 1u << Why;
  return 'E';
}

// SCDC 守护的这一行要不要先压下、到下一拍再定级别：RkgDispCalcScdcWatchFailLevel 会给 'E' 时返回 1，否则返回 0。
// 不改 ErrSeen（只看位图里这个原因写没写过）。拔线时 HPD 线要先掉、去抖 2 s 后才报断开，守护这一拍可能正落在
// 显示器已经断开 DDC、HPD 还没掉的那一段：读到全 0、写被 NACK（开发板实测：重写失败之后约 0.3 s 内 HPD 原始电平
// 变低）。这一行先不写，等一拍看 HPD 有没有变低，再由 RkgDispCalcScdcWatchHeldLevel 定级别。
uint32_t
RkgDispCalcScdcWatchHold (uint32_t Why, uint32_t InGrace, const uint32_t *ErrSeen)
{
  uint32_t Copy;

  if (ErrSeen == NULL) {
    return 0u;
  }
  Copy = *ErrSeen;
  return (RkgDispCalcScdcWatchFailLevel(Why, InGrace, &Copy) == 'E') ? 1u : 0u;
}

// 压下的那一行在下一拍开头写什么级别：'I'、'W' 或 'E'。
//   * HpdLow 非 0（压下之后热插拔线程的轮询见过本口 HPD 原始电平为低）：'I'，不置 ErrSeen。读写不成是线缆正在拔、
//     或显示器撤销了 HPD 造成的，不是故障；同一原因之后真的出故障时仍有第一条 E。判法与链路设置那一行
//     "hpd is low, the sink scdc is left as is" 写 'I' 相同。
//   * 其余：按宽限期外的规则 RkgDispCalcScdcWatchFailLevel(Why, 0, ErrSeen)，第一次 'E' 并置位。
char
RkgDispCalcScdcWatchHeldLevel (uint32_t Why, uint32_t HpdLow, uint32_t *ErrSeen)
{
  if (HpdLow != 0u) {
    return 'I';
  }
  return RkgDispCalcScdcWatchFailLevel(Why, 0u, ErrSeen);
}

// ---- HDMI 2.0 高码率的链路计划与 SCDC 取值 --------------------------------------------------------------------------
// 一条模式能不能出、出时要不要扰码、lane 走哪一档，都在这里一次算完；点亮序列与模式可用性判定
// 用同一个判据，免得两处各写一次比较。门槛与上限的口径见 docs/display/hdmi/hdmi20-tmds/design.md 的"链路计划"一节：
//   * 字符率 = 像素时钟 × 位深 / 8；8 位 RGB 时等于像素时钟（本项目只出 8 位）。
//   * 扰码与 1/40 时钟比用同一个门槛"字符率高于 340 000 kHz"：两者是同一件事的两端，门槛不一致会出现
//     "1/40 档却没扰码"。这一档在 PHY 侧写作码率高于 3 400 000 kHz（dispout_hdptx.h 的
//     RKG_DISP_PHY_LANE_1_40_ABOVE_KHZ），两个单位比的是同一个界。
//   * 字符率高于 600 000 kHz 一律不出：那要 HDMI 2.1 的 FRL 链路，本项目不实施。
// 字符率的分母：RGB/4:4:4/4:2:2 每像素三个分量（8），4:2:0 每两个像素共用两个色度分量（16）。判序、上限与
// 扰码门槛与分母无关，所以两种编码共用这一段。
static uint32_t
RkgDispCalcLinkPlanEx (uint32_t PixelKhz, uint32_t Bpc, uint32_t Div, uint32_t HasEdid, uint32_t LinkMaxKhz,
                       uint32_t ScdcPresent, uint32_t SwitchMaxKhz, RKG_DISP_LINK_PLAN *Out)
{
  uint64_t CharRate;

  if (Out == NULL) {
    return RKG_DISP_LINK_PLAN_PARAM;
  }
  Out->PixelKhz = PixelKhz;
  Out->Bpc = Bpc;
  Out->CharRateKhz = 0u;
  Out->TmdsRateKhz = 0u;
  Out->Scramble = 0u;
  Out->Lane140 = 0u;
  if (PixelKhz == 0u) {
    return RKG_DISP_LINK_PLAN_ZERO;
  }
  // 位深只收 8 / 10 / 12 / 16：其余值算出来的字符率没有意义，宁可拒绝并写原因，不按 8 位糊过去
  if (Bpc != 8u && Bpc != 10u && Bpc != 12u && Bpc != 16u) {
    return RKG_DISP_LINK_PLAN_BPC;
  }
  // 64 位中间量：像素时钟与位深相乘会超出 32 位，先算完再比上限，不留下绕过去的机会
  CharRate = (uint64_t)PixelKhz * (uint64_t)Bpc / (uint64_t)Div;
  if (CharRate > (uint64_t)RKG_DISP_EDID_SOURCE_MAX_KHZ) {
    return RKG_DISP_LINK_PLAN_FRL;      // 高于 600 000 kHz：HDMI 2.1 FRL，不实施
  }
  Out->CharRateKhz = (uint32_t)CharRate;
  Out->TmdsRateKhz = (uint32_t)(CharRate * (uint64_t)RKG_DISP_PHY_TMDS_MULT);
  // 开关按像素时钟设（HdmiMaxPixelKhz），所以这里拿像素时钟比；字符率的上限由下面两条管
  if (PixelKhz > SwitchMaxKhz) {
    return RKG_DISP_LINK_PLAN_SWITCH;
  }
  if (HasEdid != 0u) {
    // 显示器链路上限：由这台显示器的 EDID 算出的最大字符率，高于它的模式这台收不下
    if (CharRate > (uint64_t)LinkMaxKhz) {
      return RKG_DISP_LINK_PLAN_SINK;
    }
  } else if (CharRate > (uint64_t)RKG_DISP_EDID_LINK_DEFAULT_KHZ) {
    // 没有 EDID：不知道这台显示器收不收得了高码率，也没有 SCDC 可写，只放行 340 MHz 以下。
    // 这一条排在下面"要扰码但没声明 SCDC"之前：没有 EDID 的两条都不合格，先命中这一条
    // （dispout_hdmiqp.h 里 RKG_DISP_LINK_PLAN_* 的表序与本函数的判序一致）。
    return RKG_DISP_LINK_PLAN_NOEDID;
  }
  if (CharRate > (uint64_t)RKG_DISP_EDID_LINK_DEFAULT_KHZ) {
    // 高于 340 MHz 一定要显示器一侧跟着换比率与解扰码：EDID 没声明 SCDC 时写了它也解不出来
    if (ScdcPresent == 0u) {
      return RKG_DISP_LINK_PLAN_SCDC;
    }
    Out->Scramble = 1u;
    Out->Lane140 = RkgDispHdptxPhyLaneIs1_40(Out->TmdsRateKhz);
  }
  return RKG_DISP_LINK_PLAN_OK;
}

// 链路计划：HasEdid = 0 时没有 LinkMaxKhz 可用，只放行 340 000 kHz 以下；ScdcPresent = 0 时不放行要扰码的模式。
// 通过返回 0 并填好 Out。拒绝时回上面的拒因：PixelKhz 与 Bpc 原样留着，字符率与码率在算出来之后被拒的那几条也留着
// （调用方写拒绝行要用），算不出来之前就拒绝的几条（像素时钟 0、位深不合格、超 600 MHz）留 0；
// Scramble 与 Lane140 在拒绝时一律是 0。纯函数，任意 IRQL。
uint32_t
RkgDispCalcLinkPlan (uint32_t PixelKhz, uint32_t Bpc, uint32_t HasEdid, uint32_t LinkMaxKhz,
                    uint32_t ScdcPresent, uint32_t SwitchMaxKhz, RKG_DISP_LINK_PLAN *Out)
{
  return RkgDispCalcLinkPlanEx(PixelKhz, Bpc, 8u, HasEdid, LinkMaxKhz, ScdcPresent, SwitchMaxKhz, Out);
}

// 与实际输出的编码一起算的链路计划：4:2:0 的字符率 = 像素时钟 × 位深 / 16（每两个像素共用一组色度），其余编码与
// RkgDispCalcLinkPlan 相同（除以 8）。判序、拒因与 Out 的填法都与它一致；4:2:0 的 8 位字符率是一半，
// 4K60 的 297 000 kHz 因此不需要扰码。纯函数，任意 IRQL。
// 与实际输出的编码一起算，字符率与 RkgDispCalcWireCharKhz 相同：4:2:0 = 像素时钟 × 位深 / 16，4:2:2 = 像素时钟
// （分母取位深本身，位深已由 RkgDispCalcLinkPlanEx 限在 8/10/12/16），其余 = 像素时钟 × 位深 / 8。8 位 4:2:0 的
// 字符率是像素时钟的一半，4K60 的 297 000 kHz 在 340 MHz 以下，因此 4K60 4:2:0 不开扰码。
// 判序、拒因与 Out 的填法与 RkgDispCalcLinkPlan 一致。
uint32_t
RkgDispCalcLinkPlanWire (uint32_t PixelKhz, uint32_t Bpc, uint32_t Encoding, uint32_t HasEdid, uint32_t LinkMaxKhz,
                         uint32_t ScdcPresent, uint32_t SwitchMaxKhz, RKG_DISP_LINK_PLAN *Out)
{
  uint32_t Div = (Encoding == RKG_DISP_WIRE_YUV420) ? 16u : ((Encoding == RKG_DISP_WIRE_YUV422) ? Bpc : 8u);

  return RkgDispCalcLinkPlanEx(PixelKhz, Bpc, Div, HasEdid, LinkMaxKhz, ScdcPresent, SwitchMaxKhz, Out);
}

// 拒因的固定英文名（日志用，程序输出用英文）。不认识的值返回 "unknown"。
// 拒因的固定英文名（英文是程序输出的字符串）。对象、字段与取值由调用方写在同一行里。
const char *
RkgDispCalcLinkPlanName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_LINK_PLAN_OK:
      return "ok";
    case RKG_DISP_LINK_PLAN_ZERO:
      return "pixel clock is 0";
    case RKG_DISP_LINK_PLAN_BPC:
      return "bits per channel is not 8/10/12/16";
    case RKG_DISP_LINK_PLAN_FRL:
      return "char rate above 600000 khz needs hdmi 2.1 frl (not implemented)";
    case RKG_DISP_LINK_PLAN_SWITCH:
      return "pixel clock above the switch limit";   // 开关按像素时钟设，单位跟着它，不写 char rate
    case RKG_DISP_LINK_PLAN_SINK:
      return "char rate above this sink's link maximum";
    case RKG_DISP_LINK_PLAN_SCDC:
      return "scrambling needs the sink scdc, which this sink does not declare";
    case RKG_DISP_LINK_PLAN_NOEDID:
      return "above 340000 khz without an edid";
    case RKG_DISP_LINK_PLAN_PARAM:
      return "bad parameter";
    default:
      return "unknown";
  }
}

// 写显示器 SCDC 0x20 的值：只由要不要扰码与这是第几笔决定，不读、不带读到的值。
// Scramble = 0 返回 0x00（关）；Scramble = 1 时 RatioOnly = 1 返回 0x02（先写比率位），RatioOnly = 0 返回 0x03（再写扰码位）。
// bit7:2 在规范里都是保留位，一律写 0：读数不可信时读改写会把旧字节带进显示器（开发板写进过 0x93 与 0x4c）。
// 写显示器 SCDC 0x20 的值：只写比率位与扰码位，保留位写 0，不把读到的值带回去。
// 读回不可信时读改写会把垃圾写进显示器：开发板 SCDC 读拿到的是上一次 DDC 读剩下的字节，读改写把 0x93、0x4c
// 写进过 0x20。
uint32_t
RkgDispCalcScdcTmdsWrite (uint32_t Scramble, uint32_t RatioOnly)
{
  if (Scramble == 0u) {
    return 0u;
  }
  return (RatioOnly != 0u) ? RKG_DISP_SCDC_TMDS_RATIO_1_40 : RKG_DISP_SCDC_TMDS_BOTH;
}

// 读到的 SCDC 字节可不可信：返回 1 = 取值在规范定义之内。只按保留位判：0x01 只认 1（HDMI 2.0 与 2.1
// 都只定义了 1），0x20 的 bit7:2 与 0x21 的 bit7:1 必须是 0；0x40 与其它寄存器号一律返回 1（HDMI 2.1 用了 0x40 的高 4 位）。
// 这一格挡不住"恰好合法的旧字节"，只挡住开发板那种把 EDID 末字节 0x90、状态字节 0x4f 当成配置位的读数。
// 读到的 SCDC 字节合不合规范。只看规范定死的位：0x01 只有 1 一个定义值，0x20 的 bit7:2 与 0x21 的
// bit7:1 是保留位。0x40 不判：HDMI 2.1 的显示器在高 4 位报 FRL 相关的标志，判了会把好读数当坏的。
uint32_t
RkgDispCalcScdcByteValid (uint32_t Reg, uint32_t Value)
{
  switch (Reg) {
    case RKG_DISP_SCDC_SINK_VERSION:
      return (Value == 1u) ? 1u : 0u;
    case RKG_DISP_SCDC_TMDS_CONFIG:
      return ((Value & ~RKG_DISP_SCDC_TMDS_BOTH) == 0u) ? 1u : 0u;
    case RKG_DISP_SCDC_SCRAMBLER_STATUS:
      return ((Value & ~RKG_DISP_SCDC_STATUS_SCRAMBLED) == 0u) ? 1u : 0u;
    default:
      return 1u;
  }
}

// 第二个口的扰码状态初值：设备启动、驱动加载与恢复时调。回退开关 HdmiMaxPixelKhz 放行 340 000 kHz
// 以上的像素时钟时回"未知"：显示器的 SCDC 跨源端重启保留，驱动不知道上一次留下了什么。开关压在 340 000 及以下时回"关"：
// 这一档不出高码率，写入序列与接高码率之前相同。第一个口不用它（初值按接管快照的时钟判）。
// 第二个口的扰码状态初值。开关放得出高码率时从"未知"起步：驱动重启前那一个实例可能在
// 关输出时没关成扰码，显示器的 SCDC 会一直停在"扰码开、1/40"，按"关"起步就永远不清
// 开关压到 340 000 kHz 及以下时这一口不出
// 高码率，按"关"起步，写入序列与接高码率之前逐笔相同。门槛与链路计划的扰码门槛同一个界。
uint32_t
RkgDispCalcPort1LinkStateInit (uint32_t SwitchMaxPixelKhz)
{
  return (SwitchMaxPixelKhz > (uint32_t)RKG_DISP_EDID_LINK_DEFAULT_KHZ) ? RKG_DISP_LINK_STATE_UNKNOWN
                                                                         : RKG_DISP_LINK_STATE_OFF;
}

// 源端版本（0x02）该写什么：读不到显示器版本（0）时返回 0 = 不写；否则 min(显示器版本, 1)。
// 源端版本（SCDC 0x02）该写的值：读不到显示器版本（0）时返回 0，调用方据此不写这一笔；
// 否则写 min(显示器版本, 1)——源端只声明自己支持 SCDC 1.0。
// [参考: EDK2/Library/DisplayLib/DwHdmiQpLib.c:997-1005]
uint32_t
RkgDispCalcScdcSourceVersion (uint32_t SinkVer)
{
  if (SinkVer == 0u) {
    return 0u;
  }
  return 1u;
}

// 守护的健康判定：三项读数按"配置位 → 扰码状态 → 通道锁定"的顺序查，第一个不齐的就是结果。
// 配置位不齐要整条重写（RkgDispHdmiQpScdcRestore）；扰码状态为 0 而源端还在扰码，说明显示器掉过配置；
// 通道没锁只写日志（重写也解决不了线缆的问题）。
// [网页: drivers/gpu/drm/display/drm_hdmi_helper.c 的 drm_connector_hdmi_scdc_work]
uint32_t
RkgDispCalcScdcHealth (uint32_t TmdsConfig, uint32_t Status21, uint32_t Flags40)
{
  if ((TmdsConfig & RKG_DISP_SCDC_TMDS_BOTH) != RKG_DISP_SCDC_TMDS_BOTH) {
    return RKG_DISP_SCDC_HEALTH_CFG_LOST;
  }
  if ((Status21 & RKG_DISP_SCDC_STATUS_SCRAMBLED) == 0u) {
    return RKG_DISP_SCDC_HEALTH_NOT_SCRAMB;
  }
  if ((Flags40 & RKG_DISP_SCDC_FLAGS_ALL) != RKG_DISP_SCDC_FLAGS_ALL) {
    return RKG_DISP_SCDC_HEALTH_LANES;
  }
  return RKG_DISP_SCDC_HEALTH_OK;
}

// 判定结果的固定英文名（日志用）。不认识的值返回 "unknown"。
// 判定结果的固定英文名（日志用）。
const char *
RkgDispCalcScdcHealthName (uint32_t Health)
{
  switch (Health) {
    case RKG_DISP_SCDC_HEALTH_OK:
      return "ok";
    case RKG_DISP_SCDC_HEALTH_CFG_LOST:
      return "tmds config bits lost";
    case RKG_DISP_SCDC_HEALTH_NOT_SCRAMB:
      return "sink is not descrambling";
    case RKG_DISP_SCDC_HEALTH_LANES:
      return "clock or lanes not locked";
    default:
      return "unknown";
  }
}

// ---- 这一拍的写入决定（纯函数） -------------------------------------------------------------------------------------
// State 取上面的三档；其余值按"未知"处理。"未知"而这台显示器没声明 SCDC 时零写入：驱动不可能在这台显示器上开过
// 扰码，第一个口与不声明 SCDC 的显示器都要零写入。
// Scramble 是链路计划的结论；ScdcPresent 取这台显示器 EDID 的论坛块声明；HpdHigh 是 SYS_GRF 的原始电平位，
// 不经任何测试开关——测试开关模拟拔线时显示器其实还连着。
// 扰码状态、要不要扰码、显示器是否声明 SCDC、真实 HPD 四格进函数，出来的是"要不要动、动哪几步"。
// 三个执行入口都调它：链路设置（开与关那两路）、关输出、守护的重写。这样"按扰码状态决定动不动"的地方
// 全仓库只有下面这一个函数（打印状态名不算决定），接线那张单与诊断那张单核的是同一份判据，不会各写一套。
// 判据的口径与理由见 docs/display/hdmi/hdmi20-tmds/design.md 的"这一拍动哪几步"一节。
//   * 要扰码：写显示器的两位，再写 SCRAMB_CONFIG0 = 1。状态是"未知"也照这一路做——固件可能开着扰码，
//     要出高码率就得按自己的值重写一遍。
//   * 不扰码而状态是"关"：零写入。这条是"Linkr 与缺省开机（1080p60）的写入序列与改动前逐笔相同"的依据。
//   * 不扰码而状态是"开"：写 SCRAMB_CONFIG0 = 0。
//   * 不扰码而状态是"未知"：显示器声明 SCDC 时同"开"那一格（源端与显示器都可能留着上一次的扰码）；
//     没声明 SCDC 时零写入：驱动在这台显示器上不可能开过扰码，第一个口与不声明 SCDC 的显示器都要零写入。
//   * 清显示器的两位（写 0x20 = 0，不按读数决定）只在真实 HPD 高且这台显示器声明 SCDC 时做：测试开关模拟拔线时
//     显示器其实还连着，按去抖后的连接态判会留下物理上不会出现的状态。
//   * 只重写显示器两位（守护）只在状态是"开"时合法：源端没在扰码时写这两位反而把不扰码的模式带偏。
// State 是 dispout.h 里 Disp->Link[Port].State 的取值；三档之外的值按"未知"处理（宁可多关一笔）。
uint32_t
RkgDispCalcLinkSteps (uint32_t State, uint32_t Scramble, uint32_t ScdcPresent, uint32_t HpdHigh)
{
  uint32_t Steps = RKG_DISP_LINK_STEP_NONE;

  if (State != RKG_DISP_LINK_STATE_OFF && State != RKG_DISP_LINK_STATE_ON &&
      State != RKG_DISP_LINK_STATE_UNKNOWN) {
    State = RKG_DISP_LINK_STATE_UNKNOWN;
  }
  if (Scramble != 0u) {
    Steps |= RKG_DISP_LINK_STEP_SCDC_SET | RKG_DISP_LINK_STEP_SCRAMB_ON;
    if (State == RKG_DISP_LINK_STATE_ON) {
      Steps |= RKG_DISP_LINK_STEP_SCDC_REWRITE;
    }
    return Steps;
  }
  if (State == RKG_DISP_LINK_STATE_OFF) {
    return RKG_DISP_LINK_STEP_NONE;              // 这一口从没在扰码：一笔不写、一个偏移都不访问
  }
  if (State == RKG_DISP_LINK_STATE_UNKNOWN && ScdcPresent == 0u) {
    return RKG_DISP_LINK_STEP_NONE;              // 没声明 SCDC 的显示器上不可能开过扰码：零写入，状态留"未知"
  }
  Steps |= RKG_DISP_LINK_STEP_SCRAMB_OFF;
  if (ScdcPresent != 0u && HpdHigh != 0u) {
    Steps |= RKG_DISP_LINK_STEP_SCDC_CLEAR;
  }
  return Steps;
}

// 关链路结合 CMU_STATUS 时钟守卫的处置（纯函数，任意 IRQL）。
// 写入决定取 RkgDispCalcLinkSteps(State, 0, ScdcPresent, HpdHigh)：
//   * 决定为零写入：返回 RKG_DISP_LINK_OFF_SKIP_OK，*OutSteps 置 0（一笔不写、不算失败）；
//   * 需要关链路且三路时钟全开（RkgDispCalcHdmiQpCmuClocksOn）：返回 RKG_DISP_LINK_OFF_WRITE，*OutSteps 给出步位；
//   * 需要关链路但本口时钟关着：状态为"开"时返回 RKG_DISP_LINK_OFF_FAIL_CLOCK（一笔不写、判失败）；
//     状态为"未知"（含三档之外）时返回 RKG_DISP_LINK_OFF_SKIP_OK（一笔不写、不算失败，状态保持未知留给下一次点亮）。
uint32_t
RkgDispCalcLinkOffCmuPlan (uint32_t State, uint32_t ScdcPresent, uint32_t HpdHigh, uint32_t Cmu, uint32_t *OutSteps)
{
  uint32_t Steps = RkgDispCalcLinkSteps(State, 0u, ScdcPresent, HpdHigh);

  if (OutSteps != NULL) {
    *OutSteps = RKG_DISP_LINK_STEP_NONE;
  }
  if (Steps == RKG_DISP_LINK_STEP_NONE) {
    return RKG_DISP_LINK_OFF_SKIP_OK;
  }
  if (RkgDispCalcHdmiQpCmuClocksOn(Cmu) == 0u) {
    if (State == RKG_DISP_LINK_STATE_ON) {
      return RKG_DISP_LINK_OFF_FAIL_CLOCK;
    }
    return RKG_DISP_LINK_OFF_SKIP_OK;
  }
  if (OutSteps != NULL) {
    *OutSteps = Steps;
  }
  return RKG_DISP_LINK_OFF_WRITE;
}

// 状态的英文名（日志用，程序输出用英文；实现在 dispout_calc.c）。三档都印得出来："未知"印成 off 会被读成
// "这一口从没开过扰码"，而它恰恰是固件可能开着扰码的那一档。三档之外的值回 "not a state value"。
// 扰码状态的英文名（日志与单测用，程序输出用英文）。三档之外的值回 "not a state value"：那是状态被写坏了，
// 日志要说出来，不能印成 off 让人读成"这一口从没开过扰码"。
const char *
RkgDispCalcLinkStateName (uint32_t State)
{
  if (State == RKG_DISP_LINK_STATE_ON) {
    return "on";
  }
  if (State == RKG_DISP_LINK_STATE_UNKNOWN) {
    return "unknown";
  }
  if (State != RKG_DISP_LINK_STATE_OFF) {
    return "not a state value";                  // 三档之外的取值：状态被写坏了，日志要说出来
  }
  return "off";
}

// 开扰码序列在第一笔写显示器 0x20 之后任一步失败，两端可能一端开着、一端没开：记"未知"，下一次不扰码的设置或关输出
// 按 RkgDispCalcLinkSteps 的"未知"一格清两端。不记"未知"时回落到 1080p60 一类的低码率，状态"关"判零写入，显示器的
// 0x20 留着 1/40 时钟比，收不下 1/10 的信号。
uint32_t
RkgDispCalcLinkStateAfterOn (uint32_t Prev, uint32_t Reached)
{
  if (Reached == RKG_DISP_LINK_ON_DONE) {
    return RKG_DISP_LINK_STATE_ON;
  }
  if (Reached == RKG_DISP_LINK_ON_SINK) {
    return RKG_DISP_LINK_STATE_UNKNOWN;
  }
  return Prev;
}

// ---- EDID 的指纹与第一个口写回的处置（纯函数） ----------------------------------------------------------------------
// EDID 的指纹：EDID 字节的 FNV-1a 哈希，长度折进哈希里（异或不可逆：两份 EDID 长度不同不保证哈希不同，
// 判定只比哈希、长度只进日志）；Edid 为空或 Len 为 0 时返回 0（"没有 EDID"）。
// 指纹只回答"是不是同一台显示器"，不回答它能做什么（能力看 RkgDispModeLinkInfo 的链路上限与 SCDC 声明）。
// EDID 的指纹：EDID 字节的 FNV-1a 哈希，长度折进哈希里。Edid 为空或 Len 为 0 时返回 0（"没有 EDID"）。
// 指纹只回答"是不是同一台显示器"，不回答它能做什么（能力看链路的判据输入）。
uint32_t
RkgDispCalcEdidFingerprint (const uint8_t *Edid, uint32_t Len)
{
  uint32_t Hash;
  uint32_t I;

  if ((Edid == NULL) || (Len == 0u)) {
    return 0u;                                     // 0 留给"没有 EDID"
  }
  Hash = 2166136261u;                              // FNV-1a 的偏移基准
  for (I = 0; I < Len; I++) {
    Hash ^= (uint32_t)Edid[I];
    Hash *= 16777619u;
  }
  Hash ^= Len * 2654435761u;                       // 长度折进哈希（异或不可逆）：判定只比哈希、长度只进日志；
                                                    // 两份 EDID 长度不同不保证哈希不同，长度不参与判定
  if (Hash == 0u) {
    Hash = 1u;                                     // 0 留给"没有 EDID"
  }
  return Hash;
}

// 第一个口写回前的第一问"显示器换过没有"（纯函数，任意 IRQL）。SnapEdidHash 是参考指纹（取快照之后第一次观测到的
// 有效 EDID 的指纹，0 = 始终没有观测到），CurEdidHash 是写回这一刻缓存的 EDID 指纹（0 = 现在没有 EDID：接收端没接、
// 没上电，或读失败）。返回 1 = 换过，0 = 没换过；OutWhyName 非空时填一个固定英文名（日志用）。
//   * 两边都没有 EDID：不算换过。第一个口一直空着（取快照之后没观测到 EDID，写回前补读也没有 EDID）时，前后看到的是
//     同一种状态，判成"换过"是误判，会在每次停止设备时写一行 W。
//   * 参考没有、现在有：算换过（取快照之后才接上）。
//   * 参考有、现在没有：算换过（拔掉了，或现在读不到）。
//   * 两边都有：按指纹比，不同算换过。
// 这一问只决定日志，写不写回快照的时序由第二问（RkgDispCalcPort0WriteBack）按当前这台的能力定。
uint32_t
RkgDispCalcPort0EdidChanged (uint32_t SnapEdidHash, uint32_t CurEdidHash, const char **OutWhyName)
{
  uint32_t    Changed;
  const char *WhyName;

  if ((SnapEdidHash == 0u) && (CurEdidHash == 0u)) {
    Changed = 0u;
    WhyName = "there was no edid at the snapshot and there is none now";
  } else if (SnapEdidHash == 0u) {
    Changed = 1u;
    WhyName = "there was no edid at the snapshot";   // 指"没有参考指纹"，单测与文档按这个英文名写
  } else if (CurEdidHash == 0u) {
    Changed = 1u;
    WhyName = "there is no edid now";
  } else if (SnapEdidHash != CurEdidHash) {
    Changed = 1u;
    WhyName = "the edid is different";
  } else {
    Changed = 0u;
    WhyName = "the edids are the same";
  }
  if (OutWhyName != NULL) {
    *OutWhyName = WhyName;
  }
  return Changed;
}

// 写回判定：SnapClockKhz 是快照时的像素时钟（kHz，0 = 不知道）；SnapEdidHash 与 CurEdidHash 是两份 EDID 的
// 指纹（0 = 没有参考指纹，即取快照之后始终没有观测到有效 EDID）；CurLinkMaxKhz 与 CurScdcPresent 是当前这台显示器的
// 判据输入（与 RkgDispModeLinkInfo 同一份；当前没有 EDID 时链路上限按缺省 340000）。
// 出参：OutChanged 换过没有；OutWriteTiming 按快照写回时序（0 = 保持当前生效模式，只把扫描地址交回固件帧缓冲）；
// OutScramble 这一次链路设置要扰码；OutScdcPresent 传给链路设置的 SCDC 声明（0 = 不访问显示器的 SCDC）；
// OutWhyName 与 OutDispName 是两个固定英文名（不分配内存，可为 NULL）。返回 0 = 算出来了，非 0 = 出参不对。
// 第一个口写回的处置（纯函数，任意 IRQL）：
// 三个写回入口（停止设备、换模式失败、10 秒重写回）共用这一份判定：三处入口的处置口径一致，不是三份各写一遍。
// 两问两答：
//   1. 第一个口的显示器换过没有？拿"参考指纹"与当前缓存的 EDID 指纹比（参考指纹为 0 = 没有参考指纹）。
//      参考指纹不是取快照那一刻读到的 EDID：快照在第一次读 EDID 之前取，那时缓存是空的。它是取快照之后第一次观测到的
//      有效 EDID 的指纹，冻结之后不再改（driver/dispout_mode.c 的 RkgDispModePort0EdidNote：热插拔守护、换模式与插拔处置
//      三处观测，拔线清缓存之前先记一次）。
//      判据见 RkgDispCalcPort0EdidChanged：两边都没有 EDID 时不算换过，其余有一边没有 EDID 时算换过。
//      这一问只管日志与"换过没有"这一句，不影响写什么。
//   2. 当前这台显示器承受得了快照的时序吗？像素时钟高于它的链路上限、或快照的时序要扰码而它没声明 SCDC，
//      这两种都算承受不了。承受不了就不写回快照的时序（WriteTiming = 0），保持当前生效模式，
//      只把扫描地址交回固件帧缓冲。承受得了就照改动前整组写回。
// 第二个问题与"换过没有"分开判：换过但当前显示器能力足够（换成另一台 4K60 显示器）时仍按改动前整组写回；
// 没换过但当前显示器的 EDID 说收不下快照的时序时也不写回那一份时序——写回的是当前这台显示器收不下的东西，
// 换没换过都一样。当前没有 EDID 时链路上限取缺省 340000（与链路计划同一口径：没有 EDID 只放行 ≤ 340 MHz），
// 那一档也不写回快照的时序：读不到 EDID 时不知道它收不收得下，写一份它可能收不下的时序没有好处。
// Scramble 与 ScdcPresent 两格：当前显示器的 EDID 没声明 SCDC 时，扰码不开、显示器的 SCDC 一个偏移都不访问
// （任何路径都这样，不止写回这一条；一个例外：第一个口没有有效 EDID 时，端口 0 的 SCDC 守护那一拍仍可能读一次，只读，
// 见 driver/dispout_hpd.c:302-311）。
// 出参：OutChanged 换过没有；OutWriteTiming 按快照写回时序（0 = 保持当前生效模式）；
//       OutScramble 这一次链路设置要扰码；OutScdcPresent 传给链路设置的 SCDC 声明（0 = 不访问显示器的 SCDC）；
//       OutWhyName 换过的原因（英文，程序输出用英文）；OutDispName 处置的原因（英文）。
//       两个原因名是固定字符串（不分配内存），出参为 NULL 时那一格不填。
// 返回 0 = 算出来了；非 0 = 出参不对（一个出参都没填）。
uint32_t
RkgDispCalcPort0WriteBack (uint32_t SnapClockKhz, uint32_t SnapEdidHash, uint32_t CurEdidHash,
                           uint32_t CurLinkMaxKhz, uint32_t CurScdcPresent,
                           uint32_t *OutChanged, uint32_t *OutWriteTiming, uint32_t *OutScramble,
                           uint32_t *OutScdcPresent, const char **OutWhyName, const char **OutDispName)
{
  uint32_t NeedScramble;
  uint32_t Changed;
  uint32_t WriteTiming;
  uint32_t Scramble;
  uint32_t ScdcPresent;
  const char *WhyName;
  const char *DispName;

  if ((OutChanged == NULL) || (OutWriteTiming == NULL) || (OutScramble == NULL) || (OutScdcPresent == NULL)) {
    return 1u;                                     // 出参不对：一个都不填
  }
  // 8 位 RGB 下字符率 = 像素时钟；高于 340 000 kHz 就要扰码（与链路计划同一个门槛）。
  NeedScramble = (SnapClockKhz > (uint32_t)RKG_DISP_EDID_LINK_DEFAULT_KHZ) ? 1u : 0u;

  // 第一问：换过没有（RkgDispCalcPort0EdidChanged）。
  Changed = RkgDispCalcPort0EdidChanged(SnapEdidHash, CurEdidHash, &WhyName);

  // 第二问：当前这台显示器承受得了快照的时序吗。链路上限那一格在没有 EDID 时是缺省 340000。
  WriteTiming = 1u;
  DispName = "write the snapshot timing back";
  if (SnapClockKhz != 0u) {
    if ((uint64_t)SnapClockKhz > (uint64_t)CurLinkMaxKhz) {
      WriteTiming = 0u;
      DispName = "keep the current mode (the sink link max is below the snapshot clock)";
    } else if ((NeedScramble != 0u) && (CurScdcPresent == 0u)) {
      WriteTiming = 0u;
      DispName = "keep the current mode (the snapshot needs scrambling and the sink declares no scdc)";
    }
  }

  // 扰码与 SCDC：当前显示器的 EDID 没声明 SCDC 时不开扰码、也不访问显示器的 SCDC（任何路径；一个例外：第一个口没有有效
  // EDID 时，端口 0 的 SCDC 守护那一拍仍可能读一次，只读，见 driver/dispout_hpd.c:302-311）。
  // 不写回时序的那一档更不开：那一拍源端保持当前模式，扰码按当前模式的那一格走。
  Scramble = ((NeedScramble != 0u) && (CurScdcPresent != 0u) && (WriteTiming != 0u)) ? 1u : 0u;
  ScdcPresent = (CurScdcPresent != 0u) ? 1u : 0u;

  *OutChanged = Changed;
  *OutWriteTiming = WriteTiming;
  *OutScramble = Scramble;
  *OutScdcPresent = ScdcPresent;
  if (OutWhyName != NULL) {
    *OutWhyName = WhyName;
  }
  if (OutDispName != NULL) {
    *OutDispName = DispName;
  }
  return 0u;
}

// 第一个口整组写回之后那一次链路设置的计划（纯函数，任意 IRQL）。WriteTiming 取写回判定 RkgDispCalcPort0WriteBack
// 的同名结论：非 0 时按快照时钟与 8 位 RGB（固件出的那一组），为 0（保持当前模式）时按 KeepClockKhz 与 KeepBits、
// KeepEncoding（本口实际出的那一组）。两档都经 RkgDispCalcLinkPlanWire 算字符率、码率与扰码；能不能承受这组时序已由
// 写回判定决定，这里不再按显示器上限与开关拒绝。ScdcPresent 为 0 时不扰码（显示器的 SCDC 一个偏移都不访问）。
// Lane140 按码率取（RkgDispHdptxPhyLaneIs1_40）。返回 1 = *Out 已填；时钟为 0 或位深不合格时返回 0，调用方不设链路。
// 第一个口整组写回之后那一次链路设置的计划（说明见 dispout.h）。显示器上限与开关两格在这里放开（上限取源端的
// 600 000 kHz、开关取最大值）：写回判定已经按当前显示器的 EDID 定了用哪一组时序，链路一步只按那一组设扰码与比率。
// 要扰码而显示器没声明 SCDC 时链路计划回 SCDC 拒因，这里按"不扰码"给出同一组字符率与码率。
uint32_t
RkgDispCalcPort0WbLinkPlan (uint32_t WriteTiming, uint32_t SnapClockKhz, uint32_t KeepClockKhz, uint32_t KeepBits,
                            uint32_t KeepEncoding, uint32_t ScdcPresent, RKG_DISP_LINK_PLAN *Out)
{
  uint32_t Clock = (WriteTiming != 0u) ? SnapClockKhz : KeepClockKhz;
  uint32_t Bits = (WriteTiming != 0u) ? 8u : KeepBits;
  uint32_t Enc = (WriteTiming != 0u) ? RKG_DISP_WIRE_RGB : KeepEncoding;
  uint32_t State;

  if (Out == NULL || Clock == 0u) {
    return 0u;
  }
  State = RkgDispCalcLinkPlanWire(Clock, Bits, Enc, 1u, RKG_DISP_EDID_SOURCE_MAX_KHZ, ScdcPresent, 0xFFFFFFFFu, Out);
  if (State != RKG_DISP_LINK_PLAN_OK && State != RKG_DISP_LINK_PLAN_SCDC) {
    return 0u;
  }
  Out->Scramble = (State == RKG_DISP_LINK_PLAN_OK) ? Out->Scramble : 0u;
  Out->Lane140 = RkgDispHdptxPhyLaneIs1_40(Out->TmdsRateKhz);
  return 1u;
}

// 第一个口整组写回的步骤表（纯函数，任意 IRQL）。三个写回入口（停止设备交还固件、换模式失败、10 秒重写回）共用
// driver/dispout_mode.c 的写回本体，本体按这张表决定链路的两步做不做、排在恢复的哪一侧。
// 入参：WriteTiming 取写回判定 RkgDispCalcPort0WriteBack 的同名结论；HasKeep 为进写回之前有没有生效模式；PlanOk 与
// PlanScramble 取 RkgDispCalcPort0WbLinkPlan 的返回值与 Out->Scramble（写回之后实际出的那组时钟要不要扰码）；
// LinkState 是第一个口的扰码状态（Disp->Link[0].State）；ScdcPresent 是写回判定给出的 SCDC 声明。
// 三档：
//   * 按快照写回时序（WriteTiming 非 0）：写回之后出固件的时序。这组时序不要扰码、而扰码状态要关（"开"，或"未知"而显示器
//     声明 SCDC；判据与关输出同一份 RkgDispCalcLinkSteps）时，先关链路，再恢复，最后设链路（这时状态已是"关"，零写入）。
//     恢复会把 VP2 写回固件的状态，之后控制器的 ipi 与 vidqp 两路时钟关着（开发板实测 cmu_status 0x25a），关链路只能排在
//     恢复之前。固件的时序要扰码（固件点成 4K60）时不关：关了之后恢复完时钟关着，开不回来。
//   * 保持当前模式（WriteTiming 为 0、有生效模式）：恢复一步按生效模式重走点亮序列，序列自带链路设置，表里只有恢复。
//   * 保持固件时序（WriteTiming 为 0、没有生效模式）：只清待机，链路计划可用时再设链路。
// 计划不可用（PlanOk 为 0：时钟为 0 或位深不合格）时不关也不设链路：不知道写回之后要不要扰码。
// 回步数；Out 为空或 Max 放不下时返回 0，Out 不动。
uint32_t
RkgDispCalcPort0WbSteps (uint32_t WriteTiming, uint32_t HasKeep, uint32_t PlanOk, uint32_t PlanScramble,
                         uint32_t LinkState, uint32_t ScdcPresent, uint32_t *Out, uint32_t Max)
{
  uint32_t T[RKG_DISP_WB_STEP_MAX];
  uint32_t N = 0u;
  uint32_t I;

  if (Out == NULL) {
    return 0u;
  }
  if (WriteTiming == 0u && HasKeep != 0u) {
    T[N++] = RKG_DISP_WB_STEP_RESTORE;
  } else {
    if (WriteTiming != 0u && PlanOk != 0u && PlanScramble == 0u &&
        RkgDispCalcLinkSteps(LinkState, 0u, ScdcPresent, 1u) != RKG_DISP_LINK_STEP_NONE) {
      T[N++] = RKG_DISP_WB_STEP_LINK_OFF;
    }
    T[N++] = RKG_DISP_WB_STEP_RESTORE;
    if (PlanOk != 0u) {
      T[N++] = RKG_DISP_WB_STEP_LINK_SET;
    }
  }
  if (N > Max) {
    return 0u;
  }
  for (I = 0u; I < N; I++) {
    Out[I] = T[I];
  }
  return N;
}

// 写回步骤码的英文名（日志与单测用，程序输出用英文）；表外的值返回 "unknown"。
const char *
RkgDispCalcPort0WbStepName (uint32_t Step)
{
  switch (Step) {
    case RKG_DISP_WB_STEP_LINK_OFF:
      return "link off";
    case RKG_DISP_WB_STEP_RESTORE:
      return "restore vp2 and phy0";
    case RKG_DISP_WB_STEP_LINK_SET:
      return "link set";
    default:
      return "unknown";
  }
}

// ---- 守护一拍走哪一步（纯函数） -------------------------------------------------------------------------------------
// 守护一拍走哪一步：六个入参进、动作与新的连续次数出。纯函数，实现在 dispout_calc.c，主机单测直接传入入参。
//   * 扰码状态不是"开"、没有在出图、或显示器被系统关着：跳过，连续次数清零——这三种情况下守护一个偏移都不访问，
//     尤其不写显示器的 SCDC（关显示器的关输出序列已经把扰码关掉，写了反而把已经关掉的链路又打开）。
//   * Health 是 RKG_DISP_WATCH_NO_READ（还没读）：只读，连续次数不变。
//   * 健康：只读，连续次数清零（调用方看清零前后的值决定是否写"恢复正常"那一行）。
//   * 配置位丢了：重写，不受 InGrace 影响。
//   * 显示器没在解扰码：宽限期内（InGrace 非 0）只读、不重写，连续次数仍加 1；宽限期过后重写。开发板 4K60 点亮后
//     约 0.7 s 的第一次守护拍仍读到 `0x21 0x00`，运行中快照读到 `0x01`；具体锁定时间未测，太早重写会让它掉 HPD
//。
//   * 通道没锁：只读，不重写——重写解决不了线缆与信号完整性的问题。
//   * 读不到三项读数、读数不合规范、或 Health 是未定义的取值：只读，不写（判不出就不动笔）。
//   * Health 是 RKG_DISP_WATCH_CLOCK_OFF（本口时钟关着）：跳过，连续次数清零。
//   * Health 是 RKG_DISP_WATCH_HPD_LOW（读的时候 HPD 低）：只读、不写，连续次数不变。
// 配置位丢了、没在解扰码、通道没锁、读不到、读数不合规范这五种异常都让连续次数加 1，调用方按它做"一段连续异常只写第一次"的去重。
// State 取 dispout_hdmiqp.h 的 RKG_DISP_LINK_STATE_*；"开"之外的每一档都跳过。
// 每秒一次的 SCDC 守护（driver/dispout_hpd.c 的线程）每拍要答两个问题：这一拍该不该动、动到哪一步。
// 判据放这里，理由与 RkgDispCalcLinkSteps 同一句话：按扰码状态决定动不动的地方只能有一处，
// 线程侧、接线与诊断核的是同一份判据，主机单测也传得进这六格。
// 健康与否一律取 RkgDispCalcScdcHealth 的结论，本函数不再比较 0x20、0x21、0x40 的任何位（不留第二套判定）；
// 要不要重写显示器的两位最终由 RkgDispHdmiQpScdcRestore 里的 RkgDispCalcLinkSteps 受理，两处口径相同
// （只有状态"开"才重写）。入参与返回值域见 dispout_hpd.h 的本节注释。
// InGrace 只压住"0x21 还没报解扰"这一档（点亮/换模式后给显示器留锁定时间）；配置位丢失
// 与其它异常不受它影响，两个口共用这一套判定。
uint32_t
RkgDispCalcScdcWatchStep (uint32_t State, uint32_t Lit, uint32_t PowerOff, uint32_t Health, uint32_t InGrace,
                          uint32_t Streak, uint32_t *OutStreak)
{
  uint32_t Step;
  uint32_t Next = Streak;

  // 门禁判定三格：扰码状态不是"开"的每一档（关、未知、三档之外）都不守护；没在出图、显示器被系统关着时也不守护。
  // 这三种情况下线程一个偏移都不访问，尤其不写显示器的 SCDC。跳过时连续次数清零，之后算新的一段。
  // 本口时钟关着（恢复途中 VP1 已停）也跳过、清零，与门禁判定同一档：这一拍没读到显示器。
  if (State != RKG_DISP_LINK_STATE_ON || Lit == 0u || PowerOff != 0u || Health == RKG_DISP_WATCH_CLOCK_OFF) {
    Step = RKG_DISP_WATCH_SKIP;
    Next = 0u;
  } else if (Health == RKG_DISP_WATCH_NO_READ || Health == RKG_DISP_WATCH_HPD_LOW) {
    // 读之前那一问：门禁判定过了就去读，连续次数不动。读的时候 HPD 低同一档：这一拍没读到显示器，判不出异常
    // 也判不出健康，不写、连续次数不动（显示器撤销 HPD 的短脉冲不算进一段异常，也不打断已经在计的一段）。
    Step = RKG_DISP_WATCH_READ;
  } else if (Health == RKG_DISP_SCDC_HEALTH_OK) {
    Step = RKG_DISP_WATCH_READ;
    Next = 0u;                                  // 健康：连续次数清零，调用方据此写"恢复正常"那一行
  } else if (Health == RKG_DISP_SCDC_HEALTH_CFG_LOST ||
             (Health == RKG_DISP_SCDC_HEALTH_NOT_SCRAMB && InGrace == 0u)) {
    Step = RKG_DISP_WATCH_REWRITE;              // 掉的正是显示器那两位：只重写 0x20，不访问源端
    Next = Streak + 1u;
  } else if (Health == RKG_DISP_SCDC_HEALTH_NOT_SCRAMB) {
    Step = RKG_DISP_WATCH_READ;                 // 宽限期内还没报解扰：先留时间，不重写
    Next = Streak + 1u;
  } else {
    // 通道没锁（重写解决不了线缆问题）、读不到三项读数、读数不合规范（RKG_DISP_WATCH_READ_INVALID）、
    // 以及未定义的判定值：判不出就不动笔，只计数
    Step = RKG_DISP_WATCH_READ;
    Next = Streak + 1u;
  }
  if (OutStreak != NULL) {
    *OutStreak = Next;
  }
  return Step;
}

// 守护读全三项之后的 Health 入参：0x20 或 0x21 不合规范（RkgDispCalcScdcByteValid）时回
// RKG_DISP_WATCH_READ_INVALID，否则回 RkgDispCalcScdcHealth 的判定。先判合不合规范：开发板旧字节 0x4f 三项都塞满时
// 健康判定会读成"好"，0x90 会读成"配置位丢了"并每秒重写。纯函数，实现在 dispout_calc.c。
// 守护读全三项之后先判合不合规范，再判健康。不合规范时判不出健康，交给上面那一步按"只读、
// 加次数"处理：开发板旧字节 0x4f 塞满三项时健康判定读成"好"，0x90 读成"配置位丢了"并每秒重写
// 0x40 不判（见 RkgDispCalcScdcByteValid）。
uint32_t
RkgDispCalcScdcWatchHealth (uint32_t TmdsConfig, uint32_t Status21, uint32_t Flags40)
{
  if (RkgDispCalcScdcByteValid(RKG_DISP_SCDC_TMDS_CONFIG, TmdsConfig) == 0u ||
      RkgDispCalcScdcByteValid(RKG_DISP_SCDC_SCRAMBLER_STATUS, Status21) == 0u) {
    return RKG_DISP_WATCH_READ_INVALID;
  }
  return RkgDispCalcScdcHealth(TmdsConfig, Status21, Flags40);
}

// ---- 守护恢复阶梯的第二级：链路重建（纯函数） ----------------------------------------------------------------------
// 守护每一拍在 RkgDispCalcScdcWatchStep 之后调一次（跳过与 HPD 低的拍也调），返回 1 = 这一拍改做链路重建，返回 0 = 照
// Step 做。After、Max、CalmBeats 是上面三个数（主机单测可以传别的值）；*Rewrites、*Relinks、*Calm 是守护记录里的
// 三个计数，进出都经指针，由本函数按这一拍改写：
//   * Step 是 RKG_DISP_WATCH_SKIP：三个计数清零（口关着、没在出图、状态不是"开"、时钟关着、EDID 门禁判定跳过）。
//   * Health 是 RKG_DISP_WATCH_NO_READ 或 RKG_DISP_WATCH_HPD_LOW：这一拍没读到显示器，三个计数不变。
//   * 健康：*Rewrites 清零，*Calm 加 1（加到 CalmBeats 为止），*Calm 达到 CalmBeats 时 *Relinks 清零。
//   * Step 是 RKG_DISP_WATCH_REWRITE：*Calm 清零。Port 是第二个口、*Rewrites 已达 After 且 *Relinks 小于 Max 时返回 1，
//     *Relinks 加 1、*Rewrites 清零；否则 *Rewrites 加 1，返回 0。
//   * 其余异常（宽限期内没解扰、通道没锁、读不到、读数不合规范）：只把 *Calm 清零，返回 0。
// 任一指针为空时返回 0、什么都不改。纯函数，实现在 dispout_calc.c。
// 入参与三个计数的改写规则见 dispout.h 的原型注释。只重写 0x20 时源端的 TMDS 一直在发：显示器停在"通道锁上了、
// 却不报解扰"的状态时，它收不到一次"TMDS 停下 → 配置写好 → TMDS 恢复"的完整过程，重写多少次都一样。开发板上
// 一次开机里 Pixio 一直读到 0x20 0x03、0x21 0x00、0x40 0x4f，守护约每秒重写一次，约 29 分钟直到下一次重启都没有
// 恢复；中间偶尔一拍读到解扰，下一拍又丢，那一秒里驱动一笔都没写。
// 重建的门槛按"一段异常里的重写次数"数，不按连续拍数：宽限期内的只读、通道没锁与读不到都不算一次失败的重写；
// HPD 低的拍没读到显示器，什么都不改。
// 三个阈值由调用方传入：判据在这里，取值在 dispout.h（策略与机制分开），主机单测可以按别的取值核对边界。
uint32_t
RkgDispCalcScdcRelink (uint32_t Port, uint32_t Step, uint32_t Health, uint32_t After, uint32_t Max, uint32_t CalmBeats,
                       uint32_t *Rewrites, uint32_t *Relinks, uint32_t *Calm)
{
  if (Rewrites == NULL || Relinks == NULL || Calm == NULL) {
    return 0u;
  }
  if (Step == RKG_DISP_WATCH_SKIP) {
    // 口关着、没在出图、状态不是"开"、时钟关着或 EDID 门禁判定跳过：下一次出图是新的一段，三个计数从头算。
    *Rewrites = 0u;
    *Relinks = 0u;
    *Calm = 0u;
    return 0u;
  }
  if (Health == RKG_DISP_WATCH_NO_READ || Health == RKG_DISP_WATCH_HPD_LOW) {
    return 0u;                                  // 这一拍没读到显示器：既不算健康，也不算失败
  }
  if (Health == RKG_DISP_SCDC_HEALTH_OK) {
    *Rewrites = 0u;
    if (*Calm < CalmBeats) {
      *Calm += 1u;
    }
    if (*Calm >= CalmBeats) {
      *Relinks = 0u;                            // 持续健康够久：这一段异常结束，重建次数清零
    }
    return 0u;
  }
  *Calm = 0u;
  if (Step != RKG_DISP_WATCH_REWRITE) {
    return 0u;                                  // 只读的异常：不是一次失败的重写
  }
  if (Port == RKG_DISP_PORT1 && *Rewrites >= After && *Relinks < Max) {
    *Relinks += 1u;
    *Rewrites = 0u;                             // 重建之后重新数重写次数
    return 1u;
  }
  if (*Rewrites < 0xFFFFFFFFu) {
    *Rewrites += 1u;
  }
  return 0u;
}

// ---- 链路重建在整卡复位期间延后（纯函数） ----------------------------------------------------------------------------
// 包在 RkgDispCalcScdcRelink 外面，不改它的语义。Relink 是它这一拍的返回值，TdrHold 是 RKG_DISP.TdrDisplayHold 的读数
// （非 0 = DxgkDdiResetFromTimeout 的显示一段已经开始、RestartFromTimeout 还没清它）。回：
//   * Relink 为 0：RKG_DISP_RELINK_GATE_NONE，计数不动。
//   * Relink 非 0、TdrHold 为 0：RKG_DISP_RELINK_GATE_REBUILD，计数不动（RkgDispCalcScdcRelink 已按一次重建记过）。
//   * Relink 非 0、TdrHold 非 0：RKG_DISP_RELINK_GATE_DEFER。延后不算一次重建：*Relinks 减返回 1，*Rewrites 回到
//     RkgDispCalcScdcRelink 之前的值 RewritesBefore；下一拍判据照旧，标记清掉之后那一拍就重建。
// Rewrites 或 Relinks 为空时只判、不改计数（守护持锁复核那一次用）。
// 为什么延后：两次超时恢复 DDI 之间系统撤下光圈映射、逐出主表面；重建关第二个口时可能随帧关 Cluster 域，重新点亮的
// 图层一步会在旧地址上重开桌面窗口。只延后这一个改硬件的动作，采样、读 EDID 与上报不访问窗口块与电源域，不延后。
uint32_t
RkgDispCalcScdcRelinkGate (uint32_t Relink, uint32_t TdrHold, uint32_t RewritesBefore, uint32_t *Rewrites,
                           uint32_t *Relinks)
{
  if (Relink == 0u) {
    return RKG_DISP_RELINK_GATE_NONE;
  }
  if (TdrHold == 0u) {
    return RKG_DISP_RELINK_GATE_REBUILD;
  }
  if (Rewrites != NULL && Relinks != NULL) {
    if (*Relinks != 0u) {
      *Relinks -= 1u;
    }
    *Rewrites = RewritesBefore;
  }
  return RKG_DISP_RELINK_GATE_DEFER;
}

// ---- 桌面窗口使能位在各条开窗路径上的处置（纯函数） ------------------------------------------------------------------
// 一个口的桌面窗口在一条路径上写不写使能位、写几，以及两个标记怎么改。输入：
//   * TdrDesk：整卡复位关窗标记（RKG_DISP_TDRDESK_*）。ResetFromTimeout 关扫描光圈的窗口时把三个目标都置成 OLD：系统在
//     它返回之后撤下光圈映射、逐出复位前的主表面，窗口地址寄存器与翻页记下的主表面都是旧地址，在旧地址上开窗就是扫描
//     撤了映射的缓冲。复位之后系统重画桌面，送来新翻页，那是第一个有效地址的时刻。
//   * PlaneOff：多平面全关关掉了桌面窗口的标记（非 0 = 置着）。
//   * Visible：为本口提供画面的源可见（非 0）。
//   * Path：RKG_DISP_DESKEN_*（路径）。
// 规则：
//   * 复位关窗标记为 NONE：现行行为。只写地址的翻页在多平面全关标记置着时清它，源可见则写 1；整张表的使能位按可见
//     状态写、清多平面全关标记；可见性打开写 1；只记地址与按记录写窗口不动使能位。
//   * 标记为 OLD 或 RECORDED，翻页写本口（只写地址与整张表两支）：写新地址的同一笔按可见状态写 1 或 0，两个标记都清。
//   * 标记为 OLD 或 RECORDED，翻页只记地址：不写使能位，标记改为 RECORDED（记录里已是复位之后的地址）。
//   * 标记置着，可见性打开：HOLD。它只写使能位，地址寄存器里仍是旧地址；标记保留，由随后的翻页开窗。
//   * 标记为 OLD，按记录写窗口的路径：HOLD，整条不做（记录是旧地址）。标记为 RECORDED：记录里是复位之后的地址，按翻页
//     同一规则处置（按可见状态写使能位，两个标记都清）。
//   * 整张表一支的使能位由表本身按可见状态写，这里回的 ON / OFF 与它相同，调用方不另写一笔。
//   * 蓝屏画面（BUGCHECK）：任何标记取值（含越界值）都回 ON；标记不动、不清多平面全关标记、TdrUsed 为 0。蓝屏画面
//     写的是驱动自备的蓝屏缓冲（复位之后仍有效的新地址，映射在 vop_mmu 自管区，不在光圈之内），必须显示；标记防的是
//     在旧光圈地址上开窗，这条路径不在旧地址上开窗。蓝屏之后系统重启，不再有翻页，标记留着没有影响。
// 标记取值超出 0～2 时按 OLD（不开窗），路径不认识时回 HOLD、标记不动。Out 为空时只回处置。
uint32_t
RkgDispCalcDeskEnPlan (uint32_t TdrDesk, uint32_t PlaneOff, uint32_t Visible, uint32_t Path, RKG_DISP_DESKEN_PLAN *Out)
{
  RKG_DISP_DESKEN_PLAN P;
  uint32_t             Tdr = (TdrDesk == RKG_DISP_TDRDESK_NONE || TdrDesk == RKG_DISP_TDRDESK_RECORDED)
                                 ? TdrDesk
                                 : RKG_DISP_TDRDESK_OLD;
  uint32_t             ByVis = (Visible != 0u) ? RKG_DISP_DESKEN_ON : RKG_DISP_DESKEN_OFF;

  P.En = RKG_DISP_DESKEN_NONE;
  P.TdrNext = Tdr;
  P.ClearPlaneOff = 0u;
  P.TdrUsed = 0u;
  if (Path >= RKG_DISP_DESKEN_PATH_COUNT) {
    P.En = RKG_DISP_DESKEN_HOLD;
    P.TdrNext = TdrDesk;
  } else if (Path == RKG_DISP_DESKEN_BUGCHECK) {
    P.En = RKG_DISP_DESKEN_ON;
    P.TdrNext = TdrDesk;                     // 标记原样留着（含越界值）
  } else if (Tdr == RKG_DISP_TDRDESK_NONE) {
    if (Path == RKG_DISP_DESKEN_FLIP_ADDR && PlaneOff != 0u) {
      P.ClearPlaneOff = 1u;
      P.En = (Visible != 0u) ? RKG_DISP_DESKEN_ON : RKG_DISP_DESKEN_NONE;
    } else if (Path == RKG_DISP_DESKEN_FLIP_TABLE) {
      P.ClearPlaneOff = 1u;
      P.En = ByVis;
    } else if (Path == RKG_DISP_DESKEN_VIS_OPEN) {
      P.En = RKG_DISP_DESKEN_ON;
    }
  } else if (Path == RKG_DISP_DESKEN_FLIP_ADDR || Path == RKG_DISP_DESKEN_FLIP_TABLE ||
             (Path == RKG_DISP_DESKEN_REPLAY && Tdr == RKG_DISP_TDRDESK_RECORDED)) {
    P.En = ByVis;
    P.TdrNext = RKG_DISP_TDRDESK_NONE;
    P.ClearPlaneOff = 1u;
    P.TdrUsed = 1u;
  } else if (Path == RKG_DISP_DESKEN_FLIP_RECORD) {
    P.TdrNext = RKG_DISP_TDRDESK_RECORDED;
  } else {
    P.En = RKG_DISP_DESKEN_HOLD;             // 可见性打开（OLD 或 RECORDED）、按记录写窗口（OLD）
    P.TdrUsed = 1u;
  }
  if (Out != NULL) {
    *Out = P;
  }
  return P.En;
}

// 目标 2 提交时点亮 VP0（"按记录写窗口"一支，RKG_DISP_DESKEN_REPLAY）交给点亮的扫描地址。输入：取处置时读到的复位关窗
// 标记 TdrWas、RkgDispCalcDeskEnPlan 回的处置 En、按记录取到的扫描地址 Pa（0 = 没有地址）。点亮是提交要求的换模式
// （时序、时钟、链路训练与视频流），不能整条不做；点亮在没有地址时不写 CLUSTER0 的窗口与混合级（窗口保持关），所以
// "不开窗"就是不把地址交给点亮。规则：
//   * 标记清着（NONE）：*LitPa = Pa，返回 0（现行行为）。
//   * 标记置着、处置为 ON（标记 RECORDED、源可见）：*LitPa = Pa；返回 1 = 点亮成功之后清标记，只在有地址时（点亮按复位
//     之后记下的地址写了整张表、使能位 1）；没有地址时点亮不写窗口，返回 0。
//   * 标记置着、其余处置（HOLD：标记 OLD，记录是复位前的主表面；OFF：源不可见；不认识的取值）：*LitPa = 0，返回 0（标记
//     不动，由随后的第一笔翻页按可见状态写整张表并清标记）。OFF 不清标记：窗口表没写，CLUSTER0 的地址寄存器仍是旧
//     地址，清了之后可见性打开会只写使能位、在旧地址上开窗。
// LitPa 为空时只回判定。
uint32_t
RkgDispCalcDpLitPa (uint32_t TdrWas, uint32_t En, uint64_t Pa, uint64_t *LitPa)
{
  uint64_t Lit = Pa;
  uint32_t Clear = 0u;

  if (TdrWas != RKG_DISP_TDRDESK_NONE) {
    if (En == RKG_DISP_DESKEN_ON) {
      Clear = (Pa != 0u) ? 1u : 0u;
    } else {
      Lit = 0u;
    }
  }
  if (LitPa != NULL) {
    *LitPa = Lit;
  }
  return Clear;
}

// 路径与处置的固定英文名（日志用）。
const char *
RkgDispCalcDeskEnPathName (uint32_t Path)
{
  switch (Path) {
    case RKG_DISP_DESKEN_FLIP_ADDR:
      return "flip, address only";
    case RKG_DISP_DESKEN_FLIP_TABLE:
      return "flip, whole window table";
    case RKG_DISP_DESKEN_FLIP_RECORD:
      return "flip, address recorded only";
    case RKG_DISP_DESKEN_VIS_OPEN:
      return "visibility on";
    case RKG_DISP_DESKEN_REPLAY:
      return "rewrite from the recorded main surface";
    case RKG_DISP_DESKEN_BUGCHECK:
      return "blue screen buffer";
    default:
      return "unknown path";
  }
}

const char *
RkgDispCalcDeskEnName (uint32_t En)
{
  switch (En) {
    case RKG_DISP_DESKEN_NONE:
      return "enable bit not written";
    case RKG_DISP_DESKEN_ON:
      return "opened";
    case RKG_DISP_DESKEN_OFF:
      return "kept closed (source not visible)";
    case RKG_DISP_DESKEN_HOLD:
      return "kept closed until the first flip after the reset writes a new address";
    default:
      return "unknown";
  }
}

// ---- 第二个口的两个测试开关（纯函数） -------------------------------------------------------------------------------
// HdmiTestMask 的 bit1 把端口 1 的 HPD 读成低，bit9 的上升沿清一次显示器 SCDC 的 0x20；EdidTestPort1 用注册表
// 里那份 EDID 顶掉第二个口读到那一份。三个判据都放这里，理由与守护的一步同一句话：主机单测传得进这几格，
// 线程、上电前提核对与 DDC 那三处读的是同一份判据，不会各写一套掩码或各定一套"这份 EDID 算不算数"。
// 开关的语义、为什么只作用于第二个口见 dispout_hpd.h 的"第二个口的测试开关"一节。

// 采样电平进、掩码后的电平出。端口 1 且 bit1 置位时返回 0，其余一律原样回：端口 0 没有任何掩码能改变它的读数，
// 包括全 1 的掩码（第一个口是远程验收通道，不能由这个开关弄断）。
// Raw 是调用方已经从 SYS_GRF +0x384 里按 RkgDispPortHpdLevelBit[Port] 取出的一位（0 或 1），不是整个寄存器值。
// 掩码后的 HPD 电平。判序只有一格：这个开关只管第二个口，所以端口不是 1 时原样回——端口 0 的读数与行为
// 一个字不受影响（第一个口是远程验收通道，掩码开着时重启 GPU 设备也要仍然出图）。
uint32_t
RkgDispCalcHpdMasked (uint32_t Raw, uint32_t Mask, uint32_t Port)
{
  if (Port != RKG_DISP_PORT1) {
    return Raw;
  }
  if ((Mask & RKG_DISP_HDMI_TEST_BIT_HPD_LOW_PORT1) != 0u) {
    return 0u;
  }
  return Raw;
}

// 开关里某一位的上升沿：旧值这一位为 0、新值为 1 时返回 1，其余三种组合返回 0。
// Bit 为 0 时返回 0（没有这一位，谈不上边沿）；旧值已经是 1 时不回，避免每次读到同一个值都清一遍。
// 开关某一位的上升沿：四种旧值/新值组合里只有"旧 0、新 1"返回 1。旧值已经是 1 时返回 0，否则线程每秒重读
// 同一个值都会清一遍显示器的 SCDC，把守护的节拍变成常态。Bit 为 0 时按"没有这一位"返回 0。
uint32_t
RkgDispCalcTestBitRising (uint32_t OldMask, uint32_t NewMask, uint32_t Bit)
{
  if (Bit == 0u || (OldMask & Bit) != 0u) {
    return 0u;
  }
  return ((NewMask & Bit) != 0u) ? 1u : 0u;
}

// TypeIsBinary = 注册表值的类型是不是 REG_BINARY；Len = 字节数；ValidateStatus = RkgDispEdidValidate 的结果
// （长度不合格时也可以照实传入，本函数按判序先答类型与长度，不会把"长度不对"报成"校验不对"）。
// 注册表里那份 EDID 能不能顶掉读到的那一份。判序：类型 → 长度 → 校验，先答前两格是因为长度不合格时不必
// 再拿半截字节去算校验和（RkgDispEdidValidate 会把它报成 SHORT 或校验不对，读日志的人分不清是哪一个原因）。
// 长度这一格要判"整块"：255 与 257 都在 128～512 之间，但都不是完整的块数，缓存里留下半块会让解析读到
// 块外的字节。
uint32_t
RkgDispCalcEdidTestAccept (uint32_t TypeIsBinary, uint32_t Len, uint32_t ValidateStatus)
{
  if (TypeIsBinary == 0u) {
    return RKG_DISP_EDID_TEST_BAD_TYPE;
  }
  if (Len < RKG_DISP_EDID_TEST_MIN_BYTES || Len > RKG_DISP_EDID_TEST_MAX_BYTES ||
      (Len % RKG_DISP_EDID_BLOCK_SIZE) != 0u) {
    return RKG_DISP_EDID_TEST_BAD_LEN;
  }
  if (ValidateStatus != RKG_DISP_EDID_OK) {
    return RKG_DISP_EDID_TEST_BAD_EDID;
  }
  return RKG_DISP_EDID_TEST_OK;
}

// 上面四个结论的英文名（日志与单测用，程序输出用英文）。表之外的取值回 "not a reason value"。
// 结论的英文名（日志与单测用）：拒绝行要写得出是哪一格拦下的，只写一个数字读不出原因。
const char *
RkgDispCalcEdidTestAcceptName (uint32_t Code)
{
  switch (Code) {
    case RKG_DISP_EDID_TEST_OK:
      return "accepted";
    case RKG_DISP_EDID_TEST_BAD_TYPE:
      return "the registry value is not REG_BINARY";
    case RKG_DISP_EDID_TEST_BAD_LEN:
      return "the byte count is not a whole number of 128 byte blocks inside 128..512";
    case RKG_DISP_EDID_TEST_BAD_EDID:
      return "the bytes do not validate as an edid";
    default:
      return "not a reason value";
  }
}

// ---- 第一个口的插拔检测（纯函数） -----------------------------------------------------------------------------------
// 线程起不起、子设备 0 报什么、模拟拔掉的采样与翻转之后做哪几步都放这里：线程、QueryChildStatus、Commit 与 0xE03
// 读的是同一份判据，主机单测传得进开发板的 SOC_STATUS1 原值。去抖本身是 dispout_hpd.h 的 RkgDispHpdDebStepN。

// 热插拔线程要采哪几个口（位同 PortMask：bit0 端口 0、bit1 端口 1、bit2 目标 2（DP））。GpuDisplay 为 0 时返回 0；
// 端口 1 在 PortMask 里就采；端口 0 还要 Port0Hotplug 非 0；目标 2 在 PortMask 里就采（线程每拍查一次连接器的状态
// 快照，接上与断开在同一个线程里处置）。返回 0 时不起线程。
uint32_t
RkgDispCalcHpdPorts (uint32_t GpuDisplay, uint32_t PortMask, uint32_t Port0Hotplug)
{
  uint32_t Ports = 0u;

  if (GpuDisplay == 0u) {
    return 0u;
  }
  if ((PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u) {
    Ports |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  }
  if ((PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u && Port0Hotplug != 0u) {
    Ports |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  }
  if ((PortMask & RKG_DISP_TGT_BIT_DP) != 0u) {
    Ports |= RKG_DISP_TGT_BIT_DP;
  }
  return Ports;
}

// SYS_GRF +0x384 的整字取一个口的 HPD 电平（端口 0 = bit16、端口 1 = bit24）；端口号越界返回 0。
uint32_t
RkgDispCalcHpdLevel (uint32_t SocStatus1, uint32_t Port)
{
  if (Port >= RKG_DISP_PORT_COUNT) {
    return 0u;
  }
  return (SocStatus1 >> RkgDispPortHpdLevelBit[Port]) & 1u;
}

// 子设备 0（目标 0）报给系统的连接态：线程没在采端口 0（Port0Hotplug = 0、映射或建线程失败、已停）时恒返回 1，
// 与改动前相同；在采时回 Tgt[0].Connected。QueryChildStatus、Commit、推荐拓扑与 0xE03 都经它。
// 没在采端口 0 时恒返回 1：开关为 0 与线程没起来的那几种失败都退回改动前"第一个口恒连接"的口径，远程验收通道
// 不会因为检测本身失败被移出拓扑。
uint32_t
RkgDispCalcPort0Reported (uint32_t HpdPorts, uint32_t Connected)
{
  if ((HpdPorts & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) == 0u) {
    return 1u;
  }
  return (Connected != 0u) ? 1u : 0u;
}

// 计算子设备 0（目标 0）对外上报与查询的连接态，合并热插拔采样状态与上电两次失败断开标志。
// 当热插拔线程未采集端口 0（HpdPorts bit0 为 0：Port0Hotplug 为 0 或工作项场景）时，RkgDispCalcPort0Reported 缺省恒返回
// 1；若此时端口 0 因上电两次尝试均失败已按关输出收口（PowerFailDisc 非 0 且 Connected 为 0），仍返回 1 会使延迟断开上报
// 与子设备状态查询误报已连接。因此，当 PowerFailDisc 非 0 且 Connected 为 0 时恒返回 0，其余沿用 RkgDispCalcPort0Reported。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示已连接，0 表示未连接。
uint32_t
RkgDispCalcPort0Connected (uint32_t HpdPorts, uint32_t Connected, uint32_t PowerFailDisc)
{
  if (PowerFailDisc != 0u && Connected == 0u) {
    return 0u;
  }
  return RkgDispCalcPort0Reported(HpdPorts, Connected);
}

// 计算诊断查询 0xE03 的端口 0 连接位，使非热插拔模式下的上电失败断开与 RkgDispCalcPort0Connected 同口径。
// 线程在采端口 0（HpdPorts 含 bit0）时直接采用 RkgDispCalcPort0Connected；线程未采端口 0（Port0Hotplug 为 0 或
// 工作项模式）时，若端口 0 因上电两次失败已关输出断开（PowerFailDisc 非 0 且 Connected 为 0），同样报 0，其余取
// 本次读取到的硬件 HPD 电平 Port0Hpd。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示端口 0 连接，0 表示端口 0 未连接。
uint32_t
RkgDispCalcPort0QueryConn (uint32_t HpdPorts, uint32_t Connected, uint32_t PowerFailDisc, uint32_t Port0Hpd)
{
  if ((HpdPorts & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u) {
    return RkgDispCalcPort0Connected(HpdPorts, Connected, PowerFailDisc);
  }
  if (PowerFailDisc != 0u && Connected == 0u) {
    return 0u;
  }
  return (Port0Hpd != 0u) ? 1u : 0u;
}

// 这一拍传给端口 0 去抖的采样。Rising 非 0（这一拍 bit0 有上升沿）时从 RKG_DISP_HPD_PORT0_FAKE_TICKS 重新数；
// 剩余拍数非 0 时返回 0（按拔掉读）并减一，到 0 之后回原始电平 Raw。*NextLeft 是下一拍的剩余拍数，可为 NULL。
// Rising 为 0 时只数剩余拍数、与端口无关：提交失败之后的恢复（下面一节）给两个口的倒数都用它。
uint32_t
RkgDispCalcPort0Sample (uint32_t Raw, uint32_t Rising, uint32_t Left, uint32_t *NextLeft)
{
  if (Rising != 0u) {
    Left = RKG_DISP_HPD_PORT0_FAKE_TICKS;      // 模拟期间再来一次上升沿：从头数，不叠加
  }
  if (Left == 0u) {
    if (NextLeft != NULL) {
      *NextLeft = 0u;
    }
    return Raw & 1u;
  }
  if (NextLeft != NULL) {
    *NextLeft = Left - 1u;
  }
  return 0u;
}

// 第一个口插拔稳定态翻转之后做哪几步（RKG_DISP_P0HPD_*）。接上且 FirstPortModeset 非 0 时另重读 EDID。
// 快照时钟的判定（含 1000/1001 一档）在取快照时一次做完，接上这一刻不再补核：补核的结论与取快照时相同，
// 再多一次也不会有别的结果。
uint32_t
RkgDispCalcPort0HpdSteps (uint32_t Connected, uint32_t FirstPortModeset)
{
  // 两个方向都先丢掉旧的 EDID 与模式表：接上时 DDC 读失败不改缓存，不先清就会拿上一台显示器的 EDID 报给系统。
  uint32_t Steps = RKG_DISP_P0HPD_CLEAR_EDID | RKG_DISP_P0HPD_RESET_MODES;

  if (Connected != 0u && FirstPortModeset != 0u) {
    Steps |= RKG_DISP_P0HPD_READ_EDID;
  }
  return Steps;
}

// 快照时钟的 1000/1001 一档（四舍五入到 kHz）：快照时钟按 VP2 时序与 60 Hz 算，固件按 59.94 Hz 一类的时钟点亮时
// 核对对不上。开发板不接显示器开机，固件点 640×480，按 60 Hz 算出 25 200 kHz，PHY0 的 12 项里锁相环小数分频的 7 项
// 对不上；25 175 kHz 正是锁相环表里的一档。Khz 为 0 时返回 0。
uint32_t
RkgDispCalcPort0ClockAlt (uint32_t Khz)
{
  return (uint32_t)(((uint64_t)Khz * 1000u + 500u) / 1001u);
}

// ---- 停止设备的先后、第一个口换模式失败后的处置 ---------------------------------------------------------------------
// StopNext 给停止设备的下一步（RKG_DISP_STOP_STEP_*，起点传 BEGIN）；RkgDispStop 按它走。
// AvmuteSettleMs 给"置 avmute 之后还要等多久"：停止路径按原次序做到 avmute 写入，把第二个口的 50 ms 与第一个口
// 写回里的 100 ms 扰码稳定并行，写入到回来算的时间从 50 ms 里扣掉；已过 50 ms 返回 0。向上取整到毫秒（睡眠按毫秒给）。
uint32_t
RkgDispCalcAvmuteSettleMs (uint64_t Elapsed100ns, uint32_t WantMs)
{
  const uint64_t Want = (uint64_t)WantMs * 10000ull;      // 100 ns 单位

  if (Elapsed100ns >= Want) {
    return 0u;
  }
  return (uint32_t)((Want - Elapsed100ns + 9999ull) / 10000ull);
}
// Port0FailAction 给第一个口换模式第 FailedStep 步失败后要做的事（RKG_DISP_P0SET_FAIL_* 的位或，0 = 什么都不做）。
// CursorOn 非 0 时在两条线程之后、整组写回之前多一步 RKG_DISP_STOP_STEP_CURSOR（解绑光标图层）。
// 停止设备的下一步。Step 是刚做完的那一步（起点传 BEGIN）；RetryJoined 是第 2 步的结果（1 = 重写回线程已退出
// 或本来没有）。写回只在开关非 0 且线程确已退出时做。不认识的步号回 DONE：宁可少做，不重做已经做过的步。
// CursorOn 非 0（光标图层绑着）时，两条线程停了之后先解绑光标，不看 RetryJoined（理由见 RKG_DISP_STOP_STEP_CURSOR）；
// 光标是最后绑上的一层，所以排在整组写回之前，写回顺序与写入相反。
// 光标之后、整组写回之前多一步关 Gamma 表。两个口的表在交回固件之前都要关掉，重写回线程可能正在按快照
// 重写 DSP_CTRL，所以排在它退出之后。
uint32_t
RkgDispCalcStopNext (uint32_t Step, uint32_t FirstPortModeset, uint32_t RetryJoined, uint32_t CursorOn)
{
  uint32_t AfterGamma = (FirstPortModeset != 0u && RetryJoined != 0u) ? RKG_DISP_STOP_STEP_RESTORE
                                                                     : RKG_DISP_STOP_STEP_HANDOVER;

  switch (Step) {
    case RKG_DISP_STOP_STEP_BEGIN:
      return RKG_DISP_STOP_STEP_HPD;
    case RKG_DISP_STOP_STEP_HPD:
      return RKG_DISP_STOP_STEP_RETRY;
    case RKG_DISP_STOP_STEP_RETRY:
      return (CursorOn != 0u) ? RKG_DISP_STOP_STEP_CURSOR : RKG_DISP_STOP_STEP_GAMMA;
    case RKG_DISP_STOP_STEP_CURSOR:
      return RKG_DISP_STOP_STEP_GAMMA;
    case RKG_DISP_STOP_STEP_GAMMA:
      return AfterGamma;
    case RKG_DISP_STOP_STEP_RESTORE:
      return RKG_DISP_STOP_STEP_HANDOVER;
    default:
      return RKG_DISP_STOP_STEP_DONE;
  }
}

// 第一个口换模式在第 FailedStep 步失败后要做什么（RKG_DISP_P0SET_FAIL_* 的位或）。第 0 步只读，一笔没写，
// 不写回、不排重写回；第 1 步起 PHY0 已经动过，都要写回并排重写回。步号越界按"已经写过"处理。
uint32_t
RkgDispCalcPort0FailAction (uint32_t FailedStep)
{
  if (FailedStep == RKG_DISP_P0SET_STEP_CHECK) {
    return 0u;
  }
  return RKG_DISP_P0SET_FAIL_RESTORE | RKG_DISP_P0SET_FAIL_RETRY;
}

// 点亮序列失败时撤回哪几步（RKG_DISP_MODE_UNDO_* 的位或，执行顺序 VP → PHY → TX_ON，与点亮相反）。Done 是已完成的
// 步骤（RKG_DISP_MODE_DONE_*）。第二个口：VP 点亮之后任何失败都撤回 VP；PHY 锁相环一步开始过就置回复位；本次做过
// 一次性准备才恢复 TX_ON。第一个口返回 0：它的失败由换模式入口按快照写回固件时序（RkgDispCalcPort0FailAction）。
// 端口越界返回 0。
uint32_t
RkgDispCalcModeUndo (uint32_t Port, uint32_t Done)
{
  uint32_t Undo = 0u;

  if (Port != RKG_DISP_PORT1) {
    return 0u;
  }
  if ((Done & RKG_DISP_MODE_DONE_VP) != 0u) {
    Undo |= RKG_DISP_MODE_UNDO_VP;
  }
  if ((Done & (RKG_DISP_MODE_DONE_PHY | RKG_DISP_MODE_DONE_VP)) != 0u) {
    Undo |= RKG_DISP_MODE_UNDO_PHY;
  }
  if ((Done & RKG_DISP_MODE_DONE_PREP) != 0u) {
    Undo |= RKG_DISP_MODE_UNDO_TXON;
  }
  return Undo;
}

// ---- 光标图层的计划 -------------------------------------------------------------------------------------------------
// 光标是本口最上层的普通平面，层序与混合器走图层的同一套计算 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:2135-2312
// rk3568_vop2_setup_layer_mixer；docs/external/vop2-hdmi/README.md 的"光标取最大 zpos，落在最后一个槽"]：
//   1. 层序：RkgDispCalcLayerPlan（与第二个口的桌面绑定同一个函数）。光标窗口已在本口槽区间里时槽与 port mux 不变；
//      不在时排到区间末尾的上面、port mux 加 1（下一口的槽不够时拒绝）。
//   2. 归属：光标窗口的归属字段要么已是本 VP，要么不在任何 VP 的槽里时由计划设为本 VP；归别的 VP 时拒绝——参考在搬窗口
//      时要把另一个 VP 槽里的同一窗口换出去（同一窗口不能被两个槽选中），本驱动不改别的口的槽。
//   3. 最上层：光标的槽要是本口最后一个槽（计划之后的 port mux）。已在本口但不在最上面时拒绝：挪它要同时挪别的窗口的槽，
//      那些窗口的混合器也会跟着变。
//   4. 桌面窗口要在本口的槽区间里（光标显示在它之上）。
//   5. 混合器按计划之后的层序取（RkgDispCalcMixer）。
// 两个口同一个函数，光标窗口按 RkgDispCalcCursorWindowOf 取。拒绝时 Out 里已算出的几项照填（日志要写），OrderChange 为 0。
// 纯函数，不访问硬件。
uint32_t RkgDispCalcMixer(uint32_t PortSel, uint32_t LayerSel, uint32_t Vp, uint32_t LayerSelId, RKG_DISP_MIXER *Out);
uint32_t RkgDispCalcCursorWindowOf(uint32_t Port);
// 一个口的光标图层的计划（光标窗口是本口最上层的普通平面，两个口同一个函数）：PortSel、LayerSel 是两个共享寄存器
// 最后写入的值（RkgDispVop2OvlRead），DeskWin 是本口当前的桌面窗口。返回 RKG_DISP_CURSOR_*（0 = 可以绑，Out 填好；其余是
// 拒绝原因，Out 只填了能定下来的那几项）。PlanName 给结果的固定英文说明。PreScanRebase 在 port mux 改了之后按新旧 bg_dly
// 之差改写 PRE_SCAN_HTIMING 的 [31:16]（[15:0] 的行同步宽度不变）。三者都是纯函数，任意 IRQL。
uint32_t
RkgDispCalcCursorPlan (uint32_t PortSel, uint32_t LayerSel, uint32_t Port, uint32_t DeskWin, RKG_DISP_CURSOR_PLAN *Out)
{
  RKG_DISP_LAYER_WIN  Win;
  RKG_DISP_LAYER_WIN  Desk;
  RKG_DISP_LAYER_BIND Bind;
  RKG_DISP_MIXER      Mix;
  uint32_t            First = 0u;
  uint32_t            Last = 0u;
  uint32_t            Owner;
  uint32_t            Ret;

  if (Out == NULL) {
    return RKG_DISP_CURSOR_REJ_PARAM;
  }
  memset(Out, 0, sizeof(*Out));
  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_CURSOR_REJ_PARAM;
  }
  Out->Window = RkgDispCalcCursorWindowOf(Port);
  if (RkgDispCalcLayerWindow(Out->Window, &Win) == 0u || RkgDispCalcLayerWindow(DeskWin, &Desk) == 0u ||
      DeskWin == Out->Window) {
    return RKG_DISP_CURSOR_REJ_PARAM;
  }
  // 归属：本 VP 或不在任何 VP 的槽里才接受。不在槽里 = 编号最大的 VP 的区间之外都找不到它（各 VP 区间按编号依次排）。
  Owner = RkgDispCalcLayerOwner(PortSel, Win.PortOffset);
  if (Owner != RkgDispPortHw[Port].Vp) {
    uint32_t V;

    for (V = 0u; V < RKG_DISP_MIX_VP_COUNT; V++) {
      uint32_t S = 0u;

      if (V != RkgDispPortHw[Port].Vp && RkgDispCalcVpSlots(PortSel, V, &First, &Last) == 1u &&
          RkgDispCalcLayerFindSlot(LayerSel, First, Last, Win.LayerSelId, &S) != 0u) {
        return RKG_DISP_CURSOR_REJ_OWNER;
      }
    }
  }
  Bind.PortSel = PortSel;
  Bind.LayerSel = LayerSel;
  Bind.Port = Port;
  Bind.Window = Out->Window;
  Bind.HDisplay = 0u;                          // PRE_SCAN 由调用方按 bg_dly 之差改写（RkgDispCalcPreScanRebase）
  Bind.HSyncLen = 0u;
  Ret = RkgDispCalcLayerPlan(&Bind, &Out->Layer);
  if (Ret == RKG_DISP_LAYER_REJ_MUX) {
    return RKG_DISP_CURSOR_REJ_MUX;
  }
  if (Ret == RKG_DISP_LAYER_REJ_FULL) {
    return RKG_DISP_CURSOR_REJ_SLOT;
  }
  if (Ret != RKG_DISP_LAYER_OK) {
    return RKG_DISP_CURSOR_REJ_PARAM;
  }
  if (Out->Layer.Slot != Out->Layer.NewMux) {
    return RKG_DISP_CURSOR_REJ_BELOW;
  }
  if (RkgDispCalcLayerSlotRange(Out->Layer.NewPortSel, Port, &First, &Last) == 0u ||
      RkgDispCalcLayerFindSlot(Out->Layer.NewLayerSel, First, Last, Desk.LayerSelId, &Out->DeskSlot) == 0u) {
    return RKG_DISP_CURSOR_REJ_SLOT;
  }
  if (RkgDispCalcMixer(Out->Layer.NewPortSel, Out->Layer.NewLayerSel, Out->Layer.Vp, Win.LayerSelId, &Mix) !=
      RKG_DISP_MIXER_OK) {
    return RKG_DISP_CURSOR_REJ_MIXER;
  }
  Out->Mixer = Mix.Mixer;
  Out->AlphaOff = Mix.AlphaOff;
  Out->OrderChange = (Out->Layer.NewPortSel != PortSel || Out->Layer.NewLayerSel != LayerSel) ? 1u : 0u;
  return RKG_DISP_CURSOR_OK;
}

// 上面结果的固定英文说明（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcCursorPlanName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_CURSOR_OK:
      return "ok";
    case RKG_DISP_CURSOR_REJ_PARAM:
      return "bad parameter (port, or the desktop window is unknown or is the cursor window)";
    case RKG_DISP_CURSOR_REJ_MUX:
      return "the port mux encoding of this or the next video port is broken";
    case RKG_DISP_CURSOR_REJ_OWNER:
      return "the cursor window sits in a slot of another video port (windows are not moved between video ports)";
    case RKG_DISP_CURSOR_REJ_SLOT:
      return "no free slot on top of the port, or the desktop window is not in the port's slots";
    case RKG_DISP_CURSOR_REJ_MIXER:
      return "the slot table gives no mixer for the cursor window";
    case RKG_DISP_CURSOR_REJ_BELOW:
      return "the cursor window is in the port's slots but not in the top one (other windows' slots are not moved)";
    default:
      return "unknown";
  }
}

// PRE_SCAN_HTIMING 的 [31:16] = bg_dly + roundup(hdisplay, 2) / 2 - 1（RkgDispCalcPreScanHtiming）。port mux 改了只改
// bg_dly：按新旧之差改高半字，[15:0] 的行同步宽度不变，不用重新取模式。纯函数。
uint32_t
RkgDispCalcPreScanRebase (uint32_t OldPreScan, uint32_t OldBgDly, uint32_t NewBgDly)
{
  uint32_t Hi = (OldPreScan >> 16) & 0xFFFFu;

  Hi = (Hi + NewBgDly - OldBgDly) & 0xFFFFu;
  return (Hi << 16) | (OldPreScan & 0xFFFFu);
}

// 光标绑定提交之后的读回比对：Off、Wrote、Rb 按写入顺序排 Count（1～32）笔，同一偏移只比最后一笔。回不一致的位图
// （bit I = 第 I 笔）；参数不合格回全 1。纯函数，任意 IRQL。
// 光标绑定提交之后的读回比对。三组按写入顺序排：Wrote 是那一笔实际写进去的整字，Rb 是提交确认后的读回。
// 同一偏移写了几笔时只比最后一笔：读回的是最终值，前面那笔已被覆盖（窗口写表里 REGION0_CTRL 先写格式、后写 WIN_EN）。
// 不做掩码：Linux 会话里混合器 0～2 的四个 Alpha 读回与这里写的整字逐位相同，写进去的位都读得回来
// 参数不合格时回全 1，调用方按读回不一致处理。
uint32_t
RkgDispCalcReadbackMismatch (const uint32_t *Off, const uint32_t *Wrote, const uint32_t *Rb, uint32_t Count)
{
  uint32_t Bits = 0u;
  uint32_t I;
  uint32_t J;

  if (Off == NULL || Wrote == NULL || Rb == NULL || Count == 0u || Count > 32u) {
    return 0xFFFFFFFFu;
  }
  for (I = 0u; I < Count; I++) {
    uint32_t Last = 1u;

    for (J = I + 1u; J < Count; J++) {
      if (Off[J] == Off[I]) {
        Last = 0u;
        break;
      }
    }
    if (Last != 0u && Rb[I] != Wrote[I]) {
      Bits |= 1u << I;
    }
  }
  return Bits;
}

// ---- 第一个口离开拓扑后改扫固件帧缓冲 -------------------------------------------------------------------------------
// 目标 0 没有源时翻页不再写端口 0（RkgDispCalcFlipTargets），端口 0 会停在上一个源的缓冲上。那块显存仍是那个源的
// 主表面，源换模式后端口 0 按旧几何扫新行距，就是花屏。所以 Commit 发现目标 0 由某个源变为无源时，把端口 0 换成
// 固件帧缓冲（只换地址，不改时序）。原因串是英文，调用方原样写进日志。

// 目标 0 离开拓扑后端口 0 改扫固件帧缓冲。Port0ToFw 判要不要换（目标 0 由有源变为无源、已接管），
// Port0FwFit 判能不能换。Win（RKG_DISP.Port0Win）可用时按长度判，窗口的行距 × 高不超过固件帧缓冲的行距 × 高
// 就换（行距不等时画面斜，不越界）；Win 不知道时按已生效的模式判（宽、高不超过缓冲，行距等于缓冲）。返回 1 = 是；
// 返回 0 时 *Why 是英文原因（Port0ToFw 在目标 0 没变时给 NULL）。
// 要不要换。OldFeed / NewFeed 是这次提交前后的 Tgt[0].Feed（源号 < 2，其余都算没有源）。
// 返回 1 = 要换（还要过 RkgDispCalcPort0FwFit）。返回 0 时 *Why 为 NULL 表示目标 0 没有由有源变为
// 无源，不用说明；不为 NULL 表示变了但不能换，*Why 是原因。
uint32_t
RkgDispCalcPort0ToFw (uint32_t OldFeed, uint32_t NewFeed, uint64_t FwScanPa, const char **Why)
{
  if (Why != NULL) {
    *Why = NULL;
  }
  // 源号与端口数同为 2（RKG_DISP_PORT_COUNT），本文件不包含 dispout.h 的 RKG_DISP_SRC_COUNT。
  if (OldFeed >= RKG_DISP_PORT_COUNT || NewFeed < RKG_DISP_PORT_COUNT) {
    return 0u;
  }
  if (RkgDispCalcScanAddrUsable(FwScanPa) == 0u) {
    if (Why != NULL) {
      *Why = "port 0 was not taken over (no usable firmware scan address)";
    }
    return 0u;
  }
  return 1u;
}

// 按已生效的模式判能不能换（只在端口 0 的窗口记录不知道时用，见 RkgDispCalcPort0FwFit）。
// AppliedValid 是 Port0AppliedValid：为 0 时端口 0 没换过模式（或换模式失败、已按快照写回），时序与图层仍是固件的，
// 就是这块缓冲的几何。换过模式时宽、高不能超过缓冲（超过时 VOP2 会读到缓冲之外），行距（字节）必须等于缓冲的行距：
// 只换扫描地址、不改图层行距，行距不等画面就是斜的。返回 1 = 能换；返回 0 时 *Why 是原因。
static uint32_t
RkgDispCalcPort0FwFitApplied (uint32_t AppliedValid, uint32_t ActWidth, uint32_t ActHeight, uint32_t ActPitch,
                              uint32_t FwWidth, uint32_t FwHeight, uint32_t FwPitch, const char **Why)
{
  if (Why != NULL) {
    *Why = NULL;
  }
  if (FwWidth == 0u || FwHeight == 0u || FwPitch == 0u) {
    if (Why != NULL) {
      *Why = "the firmware framebuffer geometry is unknown";
    }
    return 0u;
  }
  if (AppliedValid == 0u) {
    return 1u;
  }
  if (ActWidth == 0u || ActHeight == 0u || ActPitch == 0u) {
    if (Why != NULL) {
      *Why = "the applied port 0 mode has no geometry";
    }
    return 0u;
  }
  if (ActWidth > FwWidth || ActHeight > FwHeight) {
    if (Why != NULL) {
      *Why = "the applied port 0 mode is larger than the firmware framebuffer";
    }
    return 0u;
  }
  if (ActPitch != FwPitch) {
    if (Why != NULL) {
      *Why = "the applied port 0 pitch differs from the firmware framebuffer pitch (only the scan address would change, "
             "the picture would be skewed)";
    }
    return 0u;
  }
  return 1u;
}

// ---- 端口 0 只扫长度够当前窗口的缓冲 --------------------------------------------------------------------------------
// ESMART2 按窗口的行距 × 高去读扫描地址开始的那一段。缓冲比这短，VOP2 每帧都读到缓冲之外。
// 规则：端口 0 的扫描地址只给长度 ≥ 窗口行距 × 高的缓冲，不够时扫描固件帧缓冲。固件帧缓冲的大小随固件点的模式变（1080p 约
// 8 MB，4K60 约 33 MB）；目标 0 的模式表不按它过滤，两条路都不够长时换模式第 6 步关图层、等翻页送来够长的缓冲。
// 窗口的宽、高、行距打包成一个 64 位量，翻页在 DISPATCH/DIRQL 整体原子读，不会读到半新半旧的几何。

// 端口 0 只扫长度够当前窗口的缓冲。WinPack / WinUnpack 把窗口的宽、高、行距打成一个 64 位量（RKG_DISP.Port0Win，
// 0 = 不知道）与拆开；WinFromRegs 由 ESMART2 的 ACT_INFO 与 VIR 读回算窗口。ScanPick 判一块缓冲（长度、行距）能不能给
// 当前窗口扫，返回 RKG_DISP_P0SCAN_*。LayerPa 给换模式第 6 步选扫描地址：正在扫的缓冲够新窗口就留着，否则固件帧缓冲，
// 两样都不够返回 0。*Why 是英文说明，可为 NULL。都不访问状态，翻页在 DISPATCH/DIRQL 调。
// 打包：[15:0] 宽、[31:16] 高、[63:32] 行距（字节）。宽高为 0 或超过 16 位、行距装不下一行时返回 0（= 不知道）。
uint64_t
RkgDispCalcPort0WinPack (uint32_t Width, uint32_t Height, uint32_t Pitch)
{
  if (Width == 0u || Height == 0u || Width > 0xFFFFu || Height > 0xFFFFu || (uint64_t)Pitch < (uint64_t)Width * 4u) {
    return 0u;
  }
  return ((uint64_t)Pitch << 32) | ((uint64_t)Height << 16) | (uint64_t)Width;
}

// 拆包。返回 1 = 几何可用；返回 0（含 Win 为 0）时三个出参都写 0。出参可为 NULL。
uint32_t
RkgDispCalcPort0WinUnpack (uint64_t Win, uint32_t *Width, uint32_t *Height, uint32_t *Pitch)
{
  uint32_t W = (uint32_t)(Win & 0xFFFFu);
  uint32_t H = (uint32_t)((Win >> 16) & 0xFFFFu);
  uint32_t P = (uint32_t)(Win >> 32);
  uint32_t Ok = (RkgDispCalcPort0WinPack(W, H, P) == Win && Win != 0u) ? 1u : 0u;

  if (Width != NULL) {
    *Width = (Ok != 0u) ? W : 0u;
  }
  if (Height != NULL) {
    *Height = (Ok != 0u) ? H : 0u;
  }
  if (Pitch != NULL) {
    *Pitch = (Ok != 0u) ? P : 0u;
  }
  return Ok;
}

// 由 ESMART2 的 ACT_INFO 与 VIR 读回算窗口。ACT_INFO 是 (高 − 1) << 16 | (宽 − 1)，VIR 的 [15:0] 是行距的 32 位字数
// （换模式第 6 步按同一编码写，RkgDispCalcLayerWindowWrites）。几何不可用时返回 0。
uint64_t
RkgDispCalcPort0WinFromRegs (uint32_t ActInfo, uint32_t Vir)
{
  return RkgDispCalcPort0WinPack((ActInfo & 0xFFFFu) + 1u, (ActInfo >> 16) + 1u, (Vir & 0xFFFFu) * 4u);
}

// 判一块缓冲能不能给端口 0 扫。Win* 是端口 0 当前窗口，BufLen 是缓冲长度（字节；翻页按提交模式的行距 × 高算），BufPitch 只
// 用来说明画面会不会斜。返回 RKG_DISP_P0SCAN_BUF = 写这块缓冲，RKG_DISP_P0SCAN_FW = 扫固件帧缓冲；*Why 是英文说明，可为 NULL。
// 窗口不知道（几何不可用）时返回 BUF，仍然写缓冲：判 FW 会让端口 0 一直停在固件画面上。
uint32_t
RkgDispCalcPort0ScanPick (uint32_t WinWidth, uint32_t WinHeight, uint32_t WinPitch, uint64_t BufLen, uint32_t BufPitch,
                          const char **Why)
{
  const char *W;
  uint32_t    R;

  if (RkgDispCalcPort0WinPack(WinWidth, WinHeight, WinPitch) == 0u) {
    W = "the port 0 window is not known, the buffer is written as before";
    R = RKG_DISP_P0SCAN_BUF;
  } else if (BufLen < (uint64_t)WinPitch * WinHeight) {
    W = "the buffer is shorter than the port 0 window (pitch x height)";
    R = RKG_DISP_P0SCAN_FW;
  } else if (BufPitch != WinPitch) {
    W = "the buffer covers the port 0 window, its pitch differs (the window keeps its pitch: the buffer pitch is not "
        "usable for this window or the buffer is too short at that pitch, so the picture is skewed)";
    R = RKG_DISP_P0SCAN_BUF;
  } else {
    W = "the buffer covers the port 0 window";
    R = RKG_DISP_P0SCAN_BUF;
  }
  if (Why != NULL) {
    *Why = W;
  }
  return R;
}

// 新窗口的几何能不能记成待写描述（宽高非 0、装得进窗口寄存器、行距是 4 的倍数）。返回 1 = 能；返回 0 时 *Why 是原因。
// 换模式第 0 步与"只换窗口"的提交先判新窗口的几何能不能记成待写描述：第 6 步只关窗口、记描述，不需要任何缓冲，
// 窗口由后到的翻页按描述与新主表面写，所以只拒几何不成立的新窗口（宽高为 0、装不进窗口寄存器，或行距不是 4 的倍数）。
// 返回 1 = 能记；返回 0 时 *Why 是英文原因。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0LayerFits (uint64_t NewWin, const char **Why)
{
  uint32_t NewW;
  uint32_t NewH;
  uint32_t NewP;

  if (Why != NULL) {
    *Why = NULL;
  }
  if (RkgDispCalcPort0WinUnpack(NewWin, &NewW, &NewH, &NewP) == 0u) {
    if (Why != NULL) {
      *Why = "the new port 0 window has no geometry";
    }
    return 0u;
  }
  // 行距不是 4 的倍数时第 6 步的窗口写表也过不了（VIR 的单位是 32 位字），先在这里拒，免得第 1～5 步白写一遍。
  if ((NewP & 3u) != 0u) {
    if (Why != NULL) {
      *Why = "the new port 0 window pitch is not a multiple of 4 bytes";
    }
    return 0u;
  }
  return 1u;
}

// 只写桌面窗口的使能（Esmart 1 笔、Cluster 2 笔）：关窗口入口（RkgDispDeskClose）、开窗口入口（RkgDispDeskOpen）与
// 慢路径超时关窗口用它。纯函数，任意 IRQL。
// 只写一个桌面窗口的图层开关（On = 1 打开、0 关掉），地址与几何不动。慢路径超时用它把窗口关掉：图层关着就不读
// 任何缓冲，回退不会留下一个按新窗口读旧地址或按新格式解旧缓冲的状态。
// Esmart 窗口是 REGION0_CTRL 的 WIN_EN 一笔；Cluster 窗口（CLUSTER0～3）是 WIN_CTRL0（块内 +0x00）与 CLUSTER_CTRL
// （块内 +0x100）的两笔 bit0，掩码都只有使能位。回笔数（Esmart 为 1、Cluster 为 2）；窗口不存在或 Out/Max 不够时返回 0，
// Out 为空时只回笔数。
uint32_t
RkgDispCalcPort0LayerEnWrite (uint32_t Window, uint32_t On, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  RKG_DISP_LAYER_WIN Win;
  uint32_t           Cluster;

  if (RkgDispCalcLayerWindow(Window, &Win) == 0) {
    return 0u;
  }
  Cluster = (Window == RKG_DISP_WIN_CLUSTER0 || Window == RKG_DISP_WIN_CLUSTER1 || Window == RKG_DISP_WIN_CLUSTER2 ||
             Window == RKG_DISP_WIN_CLUSTER3) ? 1u : 0u;
  if (Out == NULL) {
    return (Cluster != 0u) ? 2u : 1u;
  }
  if (Max < ((Cluster != 0u) ? 2u : 1u)) {
    return 0u;
  }
  if (Cluster != 0u) {
    // 偏移与掩码同 RkgDispCalcMpoClusterCloseWrites 的两笔（本文件不调 dispout_mpo_calc.c，主机的 disp 构建不链它）。
    Out[0].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL0_OFF;
    Out[0].Mask = RKG_DISP_MPO_CL_ENABLE;
    Out[0].Val = (On != 0u) ? RKG_DISP_MPO_CL_ENABLE : 0u;
    Out[1].Off = Win.Offset + RKG_DISP_MPO_CL_CTRL_OFF;
    Out[1].Mask = RKG_DISP_MPO_CL_ENABLE;
    Out[1].Val = (On != 0u) ? RKG_DISP_MPO_CL_ENABLE : 0u;
    return 2u;
  }
  Out[0].Off = Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF;
  Out[0].Mask = RKG_DISP_LAYER_WIN_EN;
  Out[0].Val = (On != 0u) ? RKG_DISP_LAYER_WIN_EN : 0u;
  return 1u;
}

// 源不可见时的窗口写表：把写表 W 里写 Window 使能位的笔（RkgDispCalcPort0LayerEnWrite 给出的寄存器与位）的使能位置为 0，
// 其余笔与位不动。回改了几笔（Window 不认识或表里没有使能笔时返回 0）。纯函数，任意 IRQL。
// 源不可见时整张窗口表照写、只把使能位写 0：寄存器与位取 RkgDispCalcPort0LayerEnWrite 的同一组，所以重新可见时
// 那一组笔写 1 就能打开窗口，别的寄存器已是最新一帧的值。
uint32_t
RkgDispCalcWinTableHide (RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window)
{
  RKG_DISP_WIN_WRITE En[2];
  uint32_t           EnN;
  uint32_t           I;
  uint32_t           K;
  uint32_t           Hit = 0u;

  if (W == NULL) {
    return 0u;
  }
  EnN = RkgDispCalcPort0LayerEnWrite(Window, 0u, En, 2u);
  for (I = 0; I < N; I++) {
    for (K = 0; K < EnN; K++) {
      if (W[I].Off == En[K].Off && (W[I].Mask & En[K].Mask) != 0u) {
        W[I].Val &= ~En[K].Mask;
        Hit++;
      }
    }
  }
  return Hit;
}

// VP 是否已在待机：生效读回与软件缓存都带 bit31（RKG_DISP_VOP2_VP_STANDBY）才算。口径与 RkgDispVpStandby 的
// "已在待机"一格相同：生效值带位说明硬件已停取影子寄存器，缓存值带位说明最后一次写入也是待机；只有一边带位时
// （一边是旧值）按不在待机处理，照走等提交位的做法。纯函数，任意 IRQL。
uint32_t
RkgDispCalcVpStandby (uint32_t DspCtrlLive, uint32_t DspCtrlCached)
{
  return ((DspCtrlLive & RKG_DISP_VOP2_VP_STANDBY) != 0u && (DspCtrlCached & RKG_DISP_VOP2_VP_STANDBY) != 0u) ? 1u : 0u;
}

// 第一个口的 VP2 此刻出不出帧（RKG_DISP_P0VP_*）。出帧要两样都成立：不在待机，像素时钟在走。第一个口的像素时钟
// 由 PHY0 的锁相环给出（dclk 源由固件指向 PHY0）；本驱动把 PHY0 的三个复位置位之后（读 EDID 的临时锁相收尾、
// 关显示器的 PHY 一步），VP2 没有像素时钟，不再有帧结束：本口提交位不自清，待机回执 DSP_HOLD_VALID 也不会来。
// PHY0 的状态取本驱动的两份记录：PhyTouched（Port0PhyTouched，自快照以来本驱动写过 PHY0）与 PhyResetsReleased
// （RkgDispHdptxResetsReleased，本驱动放开过复位、之后没有再置位）。没写过时 PHY0 是固件点亮的样子，按时钟在走算；
// 写过而复位没有放开，即复位置位着。Standby 是 RkgDispCalcVpStandby 的结论，先判：两样都成立时回待机。
// 纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0VpHalt (uint32_t Standby, uint32_t PhyTouched, uint32_t PhyResetsReleased)
{
  if (Standby != 0u) {
    return RKG_DISP_P0VP_STANDBY;
  }
  if (PhyTouched != 0u && PhyResetsReleased == 0u) {
    return RKG_DISP_P0VP_NO_CLOCK;
  }
  return RKG_DISP_P0VP_RUN;
}

// RKG_DISP_P0VP_* 的英文说明，日志用；不认识的返回 "unknown"。
const char *
RkgDispCalcPort0VpHaltName (uint32_t Halt)
{
  switch (Halt) {
    case RKG_DISP_P0VP_RUN:      return "vp2 is scanning out";
    case RKG_DISP_P0VP_STANDBY:  return "vp2 is in standby";
    case RKG_DISP_P0VP_NO_CLOCK: return "phy0 is held in reset by the driver, vp2 has no pixel clock";
    default:                     return "unknown";
  }
}

// 进待机之前关第一个口桌面窗口的做法（换模式第 1 步、显示器唤醒与关显示器的关图层一步共用）。不出帧的 VP 不取
// 影子寄存器，本口 CFG_DONE 置位后不会自清，等提交位只会等满轮询预算再写一行 W（开发板实测唤醒路径的三行：
// cfg_done 不自清 → the desktop window was not closed before standby；接上显示器时 PHY0 刚被读 EDID 的临时锁相
// 置回复位，同样是 cfg_done 不自清，接着 standby NOT confirmed）。关显示器已在关图层一步把桌面窗口关掉、随后才进
// 待机，唤醒经换模式重做这一段时窗口已关，连写都不用写。纯函数，任意 IRQL。
// Standby：VP2 是否不出帧（RkgDispCalcPort0VpHalt 不为 RKG_DISP_P0VP_RUN：待机，或没有像素时钟）。
// WinEnabled：按 RkgDispCalcPort0LayerEnWrite 的寄存器与掩码逐笔读回的生效使能位的并集，0 = 窗口已关（含记录
// 取不出使能笔：本来就没有可关的寄存器）。
uint32_t
RkgDispCalcPort0CloseWait (uint32_t Standby, uint32_t WinEnabled)
{
  if (Standby == 0u) {
    return RKG_DISP_P0CLOSE_WAIT;                   // 在出帧：提交位会自清，照旧写并等
  }
  return (WinEnabled != 0u) ? RKG_DISP_P0CLOSE_NOWAIT : RKG_DISP_P0CLOSE_SKIP;
}

// 本驱动的记录是否表明第一个口的 PHY0 仍是固件点亮的样子（返回 1 = 是，调用方随后读一次 CMU_STATUS 再定
// RkgDispCalcPort0FwLit）。四样都成立才算：快照有效；快照时钟非 0（PHY0 的 12 项与锁相环表的一档对上，即固件确实
// 按一档像素时钟锁着 PHY0）；PhyTouched 为 0（自快照以来本驱动没写过 PHY0，或写过之后已按快照时钟重走成功）；
// PowerOff 为 0（口没有被显示器电源关停：关停的 PHY 一步置 Port0PhyTouched，这一项把"关停过再接上"那条路径在
// 判据里也明写出来）。第一个口开机时由固件点亮，本层的 VP 记录（RkgDispVpLit）与 PHY 复位记录
// （RkgDispHdptxResetsReleased）都是 0，只看那两份记录会把它当成"口关着"。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0FwRecord (uint32_t SnapValid, uint32_t SnapClockKhz, uint32_t PhyTouched, uint32_t PowerOff)
{
  return (SnapValid != 0u && SnapClockKhz != 0u && PhyTouched == 0u && PowerOff == 0u) ? 1u : 0u;
}

// 第一个口此刻是否由固件点亮着、链路时钟开着（返回 1 = 是，读 EDID 直接读）。FwRecord 是
// RkgDispCalcPort0FwRecord 的结论；CmuRead 为 1 表示读到了一次本口 CMU_STATUS，Cmu 是读数。记录与寄存器都成立
// 才算：链路时钟判据是口关着时读 EDID 用的同一份 RkgDispCalcHdmiQpLinkClockOn（I2CM 只用 LINKQP 一路）。
// 开发板实测：固件点亮的第一个口 CMU_STATUS 0x00000255（三路全开），关停之后 0x0000026a（LINKQP 关）。
// 纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0FwLit (uint32_t FwRecord, uint32_t CmuRead, uint32_t Cmu)
{
  return (FwRecord != 0u && CmuRead != 0u && RkgDispCalcHdmiQpLinkClockOn(Cmu) != 0u) ? 1u : 0u;
}

// 第一个口读 EDID 的计划（热插拔接上的处置与显示器上电之后的补读共用这一份判据）。判定次序：
//   1. VpLit 为 1 → DIRECT（本层点亮着，三路时钟开着）。
//   2. FwLit 为 1 → DIRECT（固件点亮着，链路时钟开着）。这时 PHY0 按固件的像素时钟锁着、在给 VP2 出像素时钟；
//      临时锁相会把 PHY0 改锁到 1080p60 的码率、收尾再把三个复位置位，固件的输出随之断开，VP2 不在待机却没有
//      像素时钟，之后关窗口与进待机都等不到。DDC 只要链路时钟，固件点亮时它已开着，直接读即可。
//   3. 不亮、没有一次性准备、PHY0 复位没放开、快照有效 → PHY_LOCK（口关着）。口关着时读 EDID 与第二个口同一个
//      事实：DDC 的 I2CM 只用控制器的链路时钟，口关着时由 PHY0 的锁相环给出，不需要 VP2 出时序；而 PHY0 在
//      复位中时 I2CM 不可访问，读之前必须先锁相（开发板实测：PortPowerOff 之后接上，锁相前 cmu_status 0x0000026a
//      的 linkqp 关着、读被拒，锁相后 0x0000024a 可读）。
//   4. 其余 → REFUSE：点亮序列做到一半时 PHY0 已出复位而锁相会打断它（"既不亮也不关"）；快照无效时锁相之后的
//      写回按快照时钟重走不了 PHY0，第一个口会停在失败的样子。
// 纯函数，任意 IRQL。
// VpLit：VP2 是否由本层点亮着（RkgDispVpLit）。Prepared：第二个口的一次性准备位（ModePrepared），第一个口没有
// 这一状态、调用处恒传 0，参数保留是为了把"既不亮也不关"的两格判定写全。PhyResetsReleased：PHY0 三个复位是否由
// 本驱动放开（RkgDispHdptxResetsReleased）。SnapValid：接管快照是否有效（Disp->Port0Snap.Valid）。FwLit：
// RkgDispCalcPort0FwLit 的结论。Why（可空）带回原因 RKG_DISP_P0EDID_WHY_*。
uint32_t
RkgDispCalcPort0EdidReadPlan (uint32_t VpLit, uint32_t Prepared, uint32_t PhyResetsReleased, uint32_t SnapValid,
                              uint32_t FwLit, uint32_t *Why)
{
  uint32_t Plan;
  uint32_t Reason;

  if (VpLit != 0u) {
    Plan = RKG_DISP_P0EDID_DIRECT;                  // 本层点亮着：三路时钟开着，直接读
    Reason = RKG_DISP_P0EDID_WHY_VP_LIT;
  } else if (FwLit != 0u) {
    Plan = RKG_DISP_P0EDID_DIRECT;                  // 固件点亮着：链路时钟开着，直接读，不动 PHY0
    Reason = RKG_DISP_P0EDID_WHY_FW_LIT;
  } else if (Prepared == 0u && PhyResetsReleased == 0u && SnapValid != 0u) {
    Plan = RKG_DISP_P0EDID_PHY_LOCK;                // 口关着：PHY0 锁相给出链路时钟再读
    Reason = RKG_DISP_P0EDID_WHY_OFF;
  } else {
    Plan = RKG_DISP_P0EDID_REFUSE;
    Reason = (Prepared != 0u || PhyResetsReleased != 0u) ? RKG_DISP_P0EDID_WHY_MIDWAY : RKG_DISP_P0EDID_WHY_NO_SNAP;
  }
  if (Why != NULL) {
    *Why = Reason;
  }
  return Plan;
}

// RKG_DISP_P0EDID_WHY_* 的英文说明，日志用；不认识的返回 "unknown"。
const char *
RkgDispCalcPort0EdidWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_P0EDID_WHY_VP_LIT:  return "vp2 lit by the driver";
    case RKG_DISP_P0EDID_WHY_FW_LIT:  return "lit by the firmware, link clock on";
    case RKG_DISP_P0EDID_WHY_OFF:     return "port off (vp2 not lit, phy0 in reset, snapshot valid)";
    case RKG_DISP_P0EDID_WHY_MIDWAY:  return "neither lit nor off";
    case RKG_DISP_P0EDID_WHY_NO_SNAP: return "snapshot invalid";
    case RKG_DISP_P0EDID_WHY_HPD_LOW: return "hpd is low, no sink on port 0";
    default:                          return "unknown";
  }
}

// 计划定下之后、访问 DDC 与 PHY0 之前，按第一个口的热插拔电平再判一次：热插拔为低表示接收端没接或没上电，DDC
// 上没有应答方，读必然失败，属预期情况。这时要读的两种计划（DIRECT、PHY_LOCK）判为 NO_SINK：不读、PHY0 一笔不写，
// 调用方按"没有 EDID"处置，与读失败的处置相同。主线 RK3588 的 read_hpd 与 EDK2 的 DwHdmiReadHpd 都按同一位
// （SOC_STATUS1 bit16）判连接，EDK2 的 DDC 读在该位为 0 时直接放弃。
// 其余情形原样回 Plan、不动 *Why：热插拔为高；读不到热插拔（SYS_GRF 映射失败，HpdRead 为 0）时按原计划读，
// 仍由 DDC 入口每字节前的热插拔检查拦下；REFUSE 本就不读。
// 纯函数，任意 IRQL。HpdLevel 是 SOC_STATUS1 里第一个口那一位（0 或 1），不经测试开关的掩码。
uint32_t
RkgDispCalcPort0EdidPlanHpd (uint32_t Plan, uint32_t HpdRead, uint32_t HpdLevel, uint32_t *Why)
{
  if ((Plan != RKG_DISP_P0EDID_DIRECT && Plan != RKG_DISP_P0EDID_PHY_LOCK) || HpdRead == 0u || HpdLevel != 0u) {
    return Plan;
  }
  if (Why != NULL) {
    *Why = RKG_DISP_P0EDID_WHY_HPD_LOW;
  }
  return RKG_DISP_P0EDID_NO_SINK;
}

// NO_SINK 那一行 I 写不写：Count 是本次启动里第几次走到 NO_SINK（计数加 1 之后的值，从 1 起）。只第一次写，之后
// 只计数：第一个口空着时每次读 EDID 都会走到这里，属预期情况，不让同一行占满日志。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0NoSinkLog (uint32_t Count)
{
  return (Count == 1u) ? 1u : 0u;
}

// RKG_DISP_P0EDID_* 计划的英文短名，日志用；不认识的返回 "unknown"。
const char *
RkgDispCalcPort0EdidPlanName (uint32_t Plan)
{
  switch (Plan) {
    case RKG_DISP_P0EDID_DIRECT:   return "direct";
    case RKG_DISP_P0EDID_PHY_LOCK: return "phy lock";
    case RKG_DISP_P0EDID_REFUSE:   return "refused";
    case RKG_DISP_P0EDID_NO_SINK:  return "no sink";
    default:                       return "unknown";
  }
}

// 两个计时读数（100 ns）之间的毫秒差。Then 为 0（没开始）或 Now 早于 Then（时钟倒退）时返回 0。
// 纯函数，任意 IRQL。
// 两个计时读数（100 ns，KeQueryInterruptTimePrecise 的单位）之间的毫秒差。Then 为 0（还没进过"在等"、
// 还没打开过图层）或 Now 早于 Then（时钟倒退）时返回 0：这三处问的都是"从记下时刻到现在过了多久"，没有时刻就是还没开始，
// 0 ms 正是这个意思——与 RkgDispLinkAgeMs 不同，那里"没读过"要与"刚读过"分开，所以返回 RKG_DISP_LINK_UNREAD。
// 取时间的那一步在驱动里（GpuNow100ns），这里是纯函数，只吃两个读数，任意 IRQL、主机单测直接调。
uint64_t
RkgDispCalcQpcAgeMs (uint64_t Then, uint64_t Now)
{
  if (Then == 0u || Now < Then) {
    return 0u;
  }
  return (Now - Then) / 10000u;
}

// 守护宽限期的起算。State 是这一拍的扰码状态（RKG_DISP_LINK_STATE_*），PrevState 与 PrevCharRate
// 是上一拍的同一对值。状态变成"开"（上一拍不是"开"）或"开"下字符率变了，就返回 1，调用方把当前时刻记成宽限期起点；
// 其余组合（含一直是"开"且字符率没变）返回 0，不重启窗口。纯函数，实现在 dispout_calc.c。
// 点亮或换模式之后 SCDC 守护的宽限期起点。状态从"开"以外变成"开"（刚点亮/换模式写完 SCDC），
// 或"开"下字符率变了（换到另一个高码率模式），都算新的一段：返回 1，调用方把当前时刻记为起点。一直是"开"且字符率
// 没变时返回 0，窗口不因每一拍都读到"开"而无限后延。其它状态（关、未知）返回 0：门禁判定整拍跳过，不需要窗口。
uint32_t
RkgDispCalcScdcGraceStart (uint32_t State, uint32_t PrevState, uint32_t CharRate, uint32_t PrevCharRate)
{
  if (State != RKG_DISP_LINK_STATE_ON) {
    return 0u;
  }
  if (PrevState != RKG_DISP_LINK_STATE_ON) {
    return 1u;
  }
  return (CharRate != PrevCharRate) ? 1u : 0u;
}

// 这一拍在不在宽限期内。GraceMs = 0（开关关）、还没起过窗口（Start100ns = 0）或距今已到
// GraceMs 时返回 0；距 start 不到 GraceMs 毫秒时返回 1。时刻都是 100 ns 单位（KeQueryInterruptTime）。Now 早于 Start
// 时按"刚起窗口"处理：RkgDispCalcQpcAgeMs 对倒退的时刻返回 0，宽限期不会因时钟倒退提前结束。纯函数。
// 这一拍在不在宽限期内。开关为 0（GraceMs = 0）时恒返回 0，与改前逐字节相同；还没起过窗口
// （Start100ns = 0）也返回 0。已过 GraceMs 毫秒返回 0，之后按原规则判"没解扰"并重写。时刻倒退时
// RkgDispCalcQpcAgeMs 返回 0，按"刚起窗口"处理：宽限期只会变长，不会因时钟倒退提前放行重写。
uint32_t
RkgDispCalcScdcGraceActive (uint32_t GraceMs, uint64_t Start100ns, uint64_t Now100ns)
{
  if (GraceMs == 0u || Start100ns == 0u) {
    return 0u;
  }
  return (RkgDispCalcQpcAgeMs(Start100ns, Now100ns) < (uint64_t)GraceMs) ? 1u : 0u;
}

// 到了阈值要不要写那一行 W（Ms = 上面的毫秒差，WarnMs = RKG_DISP_P0WAIT_WARN_MS）。返回 1 = 写，返回 0 = 还没到。
// 翻页侧"在等"超过阈值要不要写那一行 W。把比较本身也收成纯函数，阈值那一格才能进主机单测
// （驱动里只剩一行调用）。Ms 是 RkgDispCalcQpcAgeMs 的结果；WarnMs 由调用方传 RKG_DISP_P0WAIT_WARN_MS——阈值只在
// dispout.h 定义一处，本文件不另抄一份，免得两边改一处对不上。返回 1 = 写，返回 0 = 还没到。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0WaitWarn (uint64_t Ms, uint32_t WarnMs)
{
  return (Ms >= (uint64_t)WarnMs) ? 1u : 0u;
}

// 第一个口的待写描述，垂直同步 DPC 看它的一拍怎么办（RkgDispFlipPort0Watch）。SrcHidden 非 0 = 为第一个口提供画面的源不可见
// （或没有源），Why 是最近一笔不写它的翻页记下的原因（RKG_DISP_DESKFLIP_R_OK = 还没有翻页来过），Ms 是描述记下（或上一次
// 推后起点）到这一拍的毫秒数。源不可见、又没有翻页来过时回 PAUSE：系统不给不可见的源送翻页，提交失败报 0xD 之后系统把
// 源置为不可见、撤掉路径，要等驱动按"源不可见"模拟拔插、系统重新提交之后才再送（开发板实测从失败到第一笔翻页约 6.6 s），
// 这一段窗口按可见性本来就关着，不算"翻页没写成"；调用方把起点推到这一拍，源重新可见之后从那时起算。有翻页来过而没写成
// （Why 非 OK，例如 AFBC 缓冲而桌面窗口不是 Cluster）时不论可见与否仍然计时：那是写点的缺陷，要在阈值处写出来。其余回
// RkgDispCalcPort0WaitWarn 的结论（WARN 或 COUNT）。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0WaitPlan (uint32_t SrcHidden, uint32_t Why, uint64_t Ms, uint32_t WarnMs)
{
  if (SrcHidden != 0u && Why == RKG_DISP_DESKFLIP_R_OK) {
    return RKG_DISP_P0WAIT_PAUSE;
  }
  return (RkgDispCalcPort0WaitWarn(Ms, WarnMs) != 0u) ? RKG_DISP_P0WAIT_WARN : RKG_DISP_P0WAIT_COUNT;
}

// 一个口的桌面窗口在一笔翻页里的写法（两个口同一个判定）。每个口的窗口有一份描述（第一个口是换模式第 6 步与"只换窗口"
// 的提交记下的待写描述，第二个口是提交 VidPn 时记下的描述：源宽高、行距与缩放计划，所属提交号），翻页是
// 唯一的写点：这块缓冲配得上描述时按描述与缓冲（布局、格式、行距）写整张窗口表，与扫描地址同一笔 CFG_DONE（TABLE）；
// 配不上时不动窗口，这一笔记成已扫，*Why 给出不满足的那一项（HOLD）。参考的平面更新每次按帧缓冲与平面状态写整份窗口
// 寄存器，再由 CRTC 的一笔 cfg_done 提交 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1247-1490、2014-2028]；
// WDDM 的提交与新主表面分两次到达，所以描述要先记下、由后到的翻页写。窗口不知道（第一个口沿用固件窗口，接管时没有读到
// 窗口几何；第二个口还没绑桌面）时只写扫描地址（ADDR），AFBC 缓冲只写地址时窗口仍按线性解码，判 HOLD。

static uint32_t
RkgDispCalcDeskFlipHold (uint32_t R, uint32_t *Why)
{
  if (Why != NULL) {
    *Why = R;
  }
  return RKG_DISP_DESKFLIP_HOLD;
}

// 一笔翻页里一个口桌面窗口的写法（两个口同一个判定）：窗口不知道时只写地址；缓冲属于描述所属的提交（或更晚）、宽高
// 等于描述的源宽高、行距与长度装得下、AFBC 时桌面窗口是 Cluster，就写整张表；否则不动窗口，*Why 给原因（Why 可为
// NULL）。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDeskFlipPlan (const RKG_DISP_DESKFLIP_IN *In, uint32_t *Why)
{
  if (Why != NULL) {
    *Why = RKG_DISP_DESKFLIP_R_OK;
  }
  if (In == NULL || (In->Layout != RKG_DISP_LAYOUT_LINEAR && In->Layout != RKG_DISP_LAYOUT_AFBC)) {
    return RkgDispCalcDeskFlipHold(RKG_DISP_DESKFLIP_R_LAYOUT, Why);
  }
  if (In->WinW == 0u || In->WinH == 0u) {
    // 窗口不知道：没有几何可写整张表，只写地址；AFBC 缓冲只写地址时窗口仍按线性解码，不写。
    return (In->Layout == RKG_DISP_LAYOUT_LINEAR) ? RKG_DISP_DESKFLIP_ADDR
                                                  : RkgDispCalcDeskFlipHold(RKG_DISP_DESKFLIP_R_LAYOUT, Why);
  }
  // 提交号按有符号差比（与 Src[].CommitSeq 同为 LONG，回绕后仍按先后判）。描述的提交号为 0 时不限。
  if (In->WantSeq != 0 && (int32_t)((uint32_t)In->CommitSeq - (uint32_t)In->WantSeq) < 0) {
    return RkgDispCalcDeskFlipHold(RKG_DISP_DESKFLIP_R_SEQ, Why);
  }
  if (In->Layout == RKG_DISP_LAYOUT_AFBC && In->Cluster == 0u) {
    return RkgDispCalcDeskFlipHold(RKG_DISP_DESKFLIP_R_ESMART, Why);
  }
  if (In->BufW != In->WinW || In->BufH != In->WinH) {
    return RkgDispCalcDeskFlipHold(RKG_DISP_DESKFLIP_R_SIZE, Why);
  }
  // 线性表按这块缓冲自己的行距写 VIR：行距至少一行像素（32 位格式，4 字节），整面装得下源高的行。AFBC 表的行距由
  // 超块数定，只要分配有长度。
  if (In->Len == 0u ||
      (In->Layout == RKG_DISP_LAYOUT_LINEAR &&
       (In->Pitch < In->WinW * 4u || (uint64_t)In->Pitch * In->WinH > In->Len))) {
    return RkgDispCalcDeskFlipHold(RKG_DISP_DESKFLIP_R_SHORT, Why);
  }
  return RKG_DISP_DESKFLIP_TABLE;
}

const char *
RkgDispCalcDeskFlipWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_DESKFLIP_R_OK:
      return "ok";
    case RKG_DISP_DESKFLIP_R_SEQ:
      return "the buffer belongs to an earlier commit than the window description";
    case RKG_DISP_DESKFLIP_R_SIZE:
      return "the buffer size is not the source size of the window description";
    case RKG_DISP_DESKFLIP_R_SHORT:
      return "the buffer pitch or length does not hold the window";
    case RKG_DISP_DESKFLIP_R_ESMART:
      return "an afbc buffer and the desktop window is not a cluster window";
    case RKG_DISP_DESKFLIP_R_LAYOUT:
      return "the buffer layout is not linear or afbc, or the window is not known and the buffer is not linear";
    default:
      return "unknown";
  }
}

// 一个口的窗口描述在垂直同步 DPC 里要不要写一行。翻页在 DIRQL 写整张表时日志被丢弃，所以由 DPC 补写：
// WantSeq 是描述所属的提交号（0 = 没有描述），WrittenSeq 是最近一次整张表写成时的描述提交号，NotedSeq 是已经写过
// "写成"一行的描述提交号，Warned 表示这份描述已写过 W，AgeMs 是 DPC 第一次看到这份描述至今的毫秒数。
// 写成且没写过行时回 WRITTEN；没写成、没警告过且已到 WarnMs 时回 LATE；其余回 NONE。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDeskTableNote (int32_t WantSeq, int32_t WrittenSeq, int32_t NotedSeq, uint32_t Warned, uint64_t AgeMs,
                          uint32_t WarnMs)
{
  if (WantSeq == 0) {
    return RKG_DISP_DESK_NOTE_NONE;
  }
  if (WrittenSeq == WantSeq) {
    return (NotedSeq != WantSeq) ? RKG_DISP_DESK_NOTE_WRITTEN : RKG_DISP_DESK_NOTE_NONE;
  }
  if (Warned == 0u && AgeMs >= (uint64_t)WarnMs) {
    return RKG_DISP_DESK_NOTE_LATE;
  }
  return RKG_DISP_DESK_NOTE_NONE;
}

// ---- Cluster 桌面窗口：WIN_CTRL1 的隔行取位与 AFBC 各字段的厂商取值 --------------------------------------------------
// WIN_CTRL1 的 GT2/GT4 只在隔行取时才写的话，读改写会把上一次隔行取写进的 1 留在寄存器里。开发板实测：第二个口桌面
// 2560×1440 缩到 720×480 时 CLUSTER1 的 WIN_CTRL1 写成 0x1000A000（GT2 置位）；之后 1920×1080 放大到 3840×2160 那一笔
// 0x1000A000 -> 0x10005000（掩码 0x0000F000），3840×2160 1:1 时读回 0x10000000，画面只占上半屏，重启 GPU 设备之后读回
// 不变。厂商内核与主线每次都按本次缩放写这两位（参见 RKG_DISP_DESK_CL_CTRL1_MASK 的依据）。Cluster 写表
// （dispout_mpo_calc.c，桌面与叠加窗口共用）的 WIN_CTRL1 一笔已经总盖这两位；桌面表排好之后再经 RkgDispCalcDeskClCtrl1
// 核一次，保证桌面写入的 WIN_CTRL1 一笔掩码含两位、值保持写表算出的（不隔行取时为 0）。

// 在一个 Cluster 窗口的写表里找 WIN_CTRL1 那几笔，把掩码扩到 RKG_DISP_DESK_CL_CTRL1_MASK。回改了的笔数；
// 窗口不是 Cluster 或表里没有这一笔时返回 0。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDeskClCtrl1 (RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window)
{
  RKG_DISP_LAYER_WIN Win;
  uint32_t           I;
  uint32_t           Fixed = 0u;

  if (W == NULL || (Window != RKG_DISP_WIN_CLUSTER0 && Window != RKG_DISP_WIN_CLUSTER1 &&
                    Window != RKG_DISP_WIN_CLUSTER2 && Window != RKG_DISP_WIN_CLUSTER3) ||
      RkgDispCalcLayerWindow(Window, &Win) == 0u) {
    return 0u;
  }
  for (I = 0u; I < N; I++) {
    if (W[I].Off == Win.Offset + RKG_DISP_MPO_CL_CTRL1_OFF && W[I].Mask != RKG_DISP_LAYER_ANY) {
      W[I].Mask |= RKG_DISP_DESK_CL_CTRL1_MASK;
      W[I].Val &= W[I].Mask;
      Fixed++;
    }
  }
  return Fixed;
}

// 厂商内核给 Cluster 窗口的写法（vop2_win_atomic_update 的 AFBC 分支与 vop2_setup_scale）
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:8558-8640、:8730-8771]，按"缓冲 Width×Height、格式 Format，
// 整幅 1:1 扫到屏的 (0,0)"代入：
//   - WIN_CTRL1：1:1 不缩放，两个模式位与 GT2/GT4 都是 0 [参考: 同文件 :3464、:3737-3742]；SCL_FACTOR_YRGB 写 0。
//   - WIN_VIR 与 AFBCD_VIR_WIDTH[15:0]：头表行距 ALIGN(宽, 16) ÷ 16 × 16；AFBCD_VIR_WIDTH[31:16] 是超块列数
//     ALIGN(宽, 16) ÷ 16 [参考: 同文件 :8569、:8579、:8608、:8734]。
//   - ACT_INFO、DSP_INFO、AFBCD_PIC_SIZE：(高−1) << 16 | (宽−1) [参考: 同文件 :8498-8499、:8601、:8739-8740]；
//     DSP_ST、AFBCD_PIC_OFFSET、AFBCD_DSP_OFFSET 写 0（源与目标都在 (0,0)）[参考: 同文件 :8603-8607]。
//   - TRANSFORM_OFFSET：不旋转、不翻转、源在 (0,0) 时为 0 [参考: 同文件 :3381-3393]。
//   - AFBCD_OUTPUT_CTRL bit4（自动门控）RK3588 写 1 [参考: 同文件 :8590-8593]；AFBCD_ROTATE_MODE 的四位按旋转与镜像写，
//     不旋转为 0 [参考: 同文件 :7696-7699、:8610-8613]。
//   - AFBCD_CTRL：[6:2] 格式码按格式取（vop2_convert_afbc_format）：A8R8G8B8、X8R8G8B8、A8B8G8R8 为 5
//     （VOP2_AFBC_FMT_ARGB8888），A2R10G10B10、A2B10G10R10 为 2（VOP2_AFBC_FMT_ARGB2101010_YUV444_10BIT）
//     [参考: 同文件 :200-208、:2759-2772]；修饰符带 YTR 时或上 0x10 [参考: 同文件 :8562-8565]；bit7 半块（不旋转返回 1）
//     [参考: 同文件 :3228-3238、:8638]；bit8 块拆分取修饰符的 SPLIT [参考: 同文件 :8594-8597]；bit9 RB 交换
//     （vop2_afbc_rb_swap）只对 NV24、NV30、VUY888、VUY101010 为 1，bit10 UV 交换（vop2_afbc_uv_swap）只对 YUV 格式为 1，
//     这五种 RGB 格式两位都是 0 [参考: 同文件 :2904-2930、:8580-8588]。A8B8G8R8 与 A2B10G10R10 的红蓝交换在 WIN_CTRL0，
//     不在比对之内。
//   - CLUSTER_CTRL：bit0 使能、bit1 AFBC 使能、[7:4] 行缓冲模式（主窗口不旋转为 0）[参考: 同文件 :3426-3433]、bit13 总线号
//     （CLUSTER1 为 0，CLUSTER2、CLUSTER3 为 1）[参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:6112、:6175、:6234]。
//     厂商另写 bit31 frm_reset_en，本驱动的掩码不含这一位（理由见 docs/display/mpo/cluster-afbc/design.md），不比对。
// 格式只收上述五种（与 Cluster AFBC 写表 RkgDispCalcMpoClusterAfbcWrites 收的格式相同）。
// 修饰符只收 ARM AFBC、16×16 超块（稀疏、YTR、块拆分三个位可有可无）；旋转只收 0（本驱动的桌面不旋转扫 AFBC）。
// 输入不收时返回 0。各项的名字见 RkgDispCalcClAfbcRefName。纯函数，任意 IRQL。
// 源宽高上限 4096×4320，与 Cluster 写表（dispout_mpo_calc.c）的核对相同。
#define RKG_DISP_CL_AFBC_REF_MAX_W  4096u
#define RKG_DISP_CL_AFBC_REF_MAX_H  4320u

static const char *const RkgDispClAfbcRefNames[RKG_DISP_CL_AFBC_REF_COUNT] = {
  "ctrl1 scale and line skip", "vir", "act_info", "dsp_info", "dsp_st", "scl_factor", "transform",
  "afbcd_output_ctrl", "afbcd_rotate_mode", "afbcd_vir_width", "afbcd_pic_size", "afbcd_pic_offset",
  "afbcd_dsp_offset", "afbcd_ctrl", "cluster_ctrl",
};

uint32_t
RkgDispCalcClAfbcRef (uint32_t Window, uint32_t Width, uint32_t Height, uint32_t Format, uint64_t Modifier,
                      uint32_t Rotation, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  static const uint64_t Known = RKG_DISP_AFBC_MOD_BLOCK_MASK | RKG_DISP_AFBC_MOD_YTR | RKG_DISP_AFBC_MOD_SPLIT |
                                RKG_DISP_AFBC_MOD_SPARSE;
  RKG_DISP_LAYER_WIN Win;
  uint32_t           Tiles;
  uint32_t           Act;
  uint32_t           Code;
  uint32_t           Bus;
  uint32_t           B;

  switch (Format) {
    case RKG_DISP_FMT_A8R8G8B8:
    case RKG_DISP_FMT_X8R8G8B8:
    case RKG_DISP_MPO_FMT_A8B8G8R8:
      Code = RKG_DISP_MPO_CL_AFBC_CODE_ARGB8888;
      break;
    case RKG_DISP_MPO_FMT_A2R10G10B10:
    case RKG_DISP_MPO_FMT_A2B10G10R10:
      Code = RKG_DISP_MPO_CL_AFBC_CODE_ARGB2101010;
      break;
    default:
      return 0u;
  }
  if (Out == NULL || Max < RKG_DISP_CL_AFBC_REF_COUNT ||
      (Window != RKG_DISP_WIN_CLUSTER1 && Window != RKG_DISP_WIN_CLUSTER2 && Window != RKG_DISP_WIN_CLUSTER3) ||
      RkgDispCalcLayerWindow(Window, &Win) == 0u || Width == 0u || Height == 0u ||
      Width > RKG_DISP_CL_AFBC_REF_MAX_W || Height > RKG_DISP_CL_AFBC_REF_MAX_H || Rotation != 0u ||
      (Modifier >> RKG_DISP_AFBC_MOD_VENDOR_SHIFT) != RKG_DISP_AFBC_MOD_VENDOR_ARM ||
      (Modifier & RKG_DISP_AFBC_MOD_BLOCK_MASK) != RKG_DISP_AFBC_MOD_BLOCK_16X16 ||
      (Modifier & ~(Known | (0xFFull << RKG_DISP_AFBC_MOD_VENDOR_SHIFT))) != 0u) {
    return 0u;
  }
  Tiles = (Width + RKG_DISP_MPO_CL_AFBC_BLOCK - 1u) / RKG_DISP_MPO_CL_AFBC_BLOCK;
  Act = ((Height - 1u) << 16) | (Width - 1u);
  Code |= ((Modifier & RKG_DISP_AFBC_MOD_YTR) != 0u) ? RKG_DISP_MPO_CL_AFBC_CODE_YTR : 0u;
  Bus = (Window == RKG_DISP_WIN_CLUSTER1) ? 0u : 1u;
  B = Win.Offset;

  Out[0].Off = B + RKG_DISP_MPO_CL_CTRL1_OFF;
  Out[0].Mask = RKG_DISP_DESK_CL_CTRL1_MASK;
  Out[0].Val = 0u;
  Out[1].Off = B + RKG_DISP_MPO_CL_VIR_OFF;
  Out[1].Mask = RKG_DISP_MPO_CL_VIR_MASK;
  Out[1].Val = Tiles * RKG_DISP_MPO_CL_AFBC_BLOCK;
  Out[2].Off = B + RKG_DISP_MPO_CL_ACT_INFO_OFF;
  Out[2].Mask = RKG_DISP_LAYER_ANY;
  Out[2].Val = Act;
  Out[3].Off = B + RKG_DISP_MPO_CL_DSP_INFO_OFF;
  Out[3].Mask = RKG_DISP_LAYER_ANY;
  Out[3].Val = Act;
  Out[4].Off = B + RKG_DISP_MPO_CL_DSP_ST_OFF;
  Out[4].Mask = RKG_DISP_LAYER_ANY;
  Out[4].Val = 0u;
  Out[5].Off = B + RKG_DISP_MPO_CL_SCL_FACTOR_OFF;
  Out[5].Mask = RKG_DISP_LAYER_ANY;
  Out[5].Val = 0u;
  Out[6].Off = B + RKG_DISP_MPO_CL_TRANS_OFF;
  Out[6].Mask = RKG_DISP_LAYER_ANY;
  Out[6].Val = 0u;
  Out[7].Off = B + RKG_DISP_MPO_CL_AFBC_OUT_CTRL_OFF;
  Out[7].Mask = RKG_DISP_MPO_CL_AFBC_GATE_MASK;
  Out[7].Val = RKG_DISP_MPO_CL_AFBC_GATE_VAL;
  Out[8].Off = B + RKG_DISP_MPO_CL_AFBC_ROTATE_OFF;
  Out[8].Mask = RKG_DISP_MPO_CL_AFBC_ROTATE_MASK;
  Out[8].Val = 0u;
  Out[9].Off = B + RKG_DISP_MPO_CL_AFBC_VIRW_OFF;
  Out[9].Mask = RKG_DISP_LAYER_ANY;
  Out[9].Val = (Tiles << 16) | (Tiles * RKG_DISP_MPO_CL_AFBC_BLOCK);
  Out[10].Off = B + RKG_DISP_MPO_CL_AFBC_PICSZ_OFF;
  Out[10].Mask = RKG_DISP_LAYER_ANY;
  Out[10].Val = Act;
  Out[11].Off = B + RKG_DISP_MPO_CL_AFBC_PICOFF_OFF;
  Out[11].Mask = RKG_DISP_LAYER_ANY;
  Out[11].Val = 0u;
  Out[12].Off = B + RKG_DISP_MPO_CL_AFBC_DSPOFF_OFF;
  Out[12].Mask = RKG_DISP_LAYER_ANY;
  Out[12].Val = 0u;
  Out[13].Off = B + RKG_DISP_MPO_CL_AFBCD_OFF;
  Out[13].Mask = RKG_DISP_MPO_CL_AFBC_CTRL_MASK;
  Out[13].Val = (Code << 2) | RKG_DISP_MPO_CL_HALF_BLOCK_VAL |
                (((Modifier & RKG_DISP_AFBC_MOD_SPLIT) != 0u) ? 0x100u : 0u);
  Out[14].Off = B + RKG_DISP_MPO_CL_CTRL_OFF;
  Out[14].Mask = RKG_DISP_MPO_CL_CTRL_MASK;
  Out[14].Val = RKG_DISP_MPO_CL_ENABLE | RKG_DISP_MPO_CL_AFBC_ENABLE | (Bus << RKG_DISP_MPO_CL_BUS_SHIFT);
  return RKG_DISP_CL_AFBC_REF_COUNT;
}

const char *
RkgDispCalcClAfbcRefName (uint32_t Index)
{
  return (Index < RKG_DISP_CL_AFBC_REF_COUNT) ? RkgDispClAfbcRefNames[Index] : "unknown";
}

// 拿一张写表与厂商取值逐项比：每一项取表里写同一偏移的各笔，按写入顺序合成（掩码并起来，值后写的盖先写的），要求合成
// 的掩码盖住本项的位、合成值在本项的位上等于厂商取值。全部相符返回 1；否则返回 0，*Bad 是第一项不符的序号、*Have 是表在
// 这几位上的值（表没有写到这几位时，没写到的位按 0 计）。Bad/Have 可为 NULL。纯函数，任意 IRQL。
uint32_t
RkgDispCalcClAfbcRefCheck (const RKG_DISP_WIN_WRITE *Ref, uint32_t RefN, const RKG_DISP_WIN_WRITE *W, uint32_t N,
                           uint32_t *Bad, uint32_t *Have)
{
  uint32_t R;
  uint32_t I;

  if (Ref == NULL || W == NULL) {
    return 0u;
  }
  for (R = 0u; R < RefN; R++) {
    uint32_t Mask = 0u;
    uint32_t Val = 0u;

    for (I = 0u; I < N; I++) {
      if (W[I].Off == Ref[R].Off) {
        Val = (Val & ~W[I].Mask) | (W[I].Val & W[I].Mask);
        Mask |= W[I].Mask;
      }
    }
    if ((Mask & Ref[R].Mask) != Ref[R].Mask || (Val & Ref[R].Mask) != Ref[R].Val) {
      if (Bad != NULL) {
        *Bad = R;
      }
      if (Have != NULL) {
        *Have = Val & Mask & Ref[R].Mask;
      }
      return 0u;
    }
  }
  return 1u;
}

// ---- 目标 0 离开拓扑时按长度判能不能改扫固件帧缓冲 ------------------------------------------------------------------
// 与端口 0 只扫长度够的缓冲同一条规则：ESMART2 从扫描地址起读窗口的行距 × 高，这一段不超过固件帧缓冲（行距 × 高）就不越界，可以换。
// 行距不等时画面是斜的，但比留在源的旧缓冲上强：那个源换模式、主表面重新分配后就是横纹花屏（开发板实测）。
// Win 是 RKG_DISP.Port0Win（端口 0 的 ESMART2 当前窗口）。窗口或固件帧缓冲的几何不知道时按已生效的模式判（RkgDispCalcPort0FwFitApplied）。
// 开关为 0 时窗口是快照读回的固件 1080p，长度正好等于固件帧缓冲，结果与按模式判相同。返回 1 = 能换；返回 0 时 *Why 是原因。
uint32_t
RkgDispCalcPort0FwFit (uint64_t Win, uint32_t AppliedValid, uint32_t ActWidth, uint32_t ActHeight, uint32_t ActPitch,
                       uint32_t FwWidth, uint32_t FwHeight, uint32_t FwPitch, const char **Why)
{
  uint32_t W;
  uint32_t H;
  uint32_t P;

  if (RkgDispCalcPort0WinUnpack(Win, &W, &H, &P) == 0u || FwWidth == 0u || FwHeight == 0u || FwPitch == 0u) {
    return RkgDispCalcPort0FwFitApplied(AppliedValid, ActWidth, ActHeight, ActPitch, FwWidth, FwHeight, FwPitch, Why);
  }
  if (Why != NULL) {
    *Why = NULL;
  }
  // 固件帧缓冲当成一块长 FwPitch × FwHeight 的缓冲，交给翻页用的同一个判定。
  if (RkgDispCalcPort0ScanPick(W, H, P, (uint64_t)FwPitch * FwHeight, FwPitch, NULL) == RKG_DISP_P0SCAN_BUF) {
    return 1u;
  }
  if (Why != NULL) {
    *Why = "the port 0 window is longer than the firmware framebuffer (pitch x height)";
  }
  return 0u;
}

// ---- 第一个口的桌面窗口换 CLUSTER2 / 换回 ESMART2 的计划与写清单 ----------------------------------------------------
// 第一个口换桌面窗口（DeskCluster bit0）的计划与写清单。计划按"接管成功与否 × VP2 待机与否 ×
// 快照完整与否 × 开关"判（单测 D74 逐格核对）；返回 1 = 执行正向换窗（ESMART2 → CLUSTER2），返回 0 = 不换，*Why 给
// 静态原因（开关没设时为 NULL：缺省路径，与起点逐笔相同，不写日志）。反向（CLUSTER2 → ESMART2）不用计划：
// 停止设备与交回固件之前、整组写回之前总要执行，能不能走按当前记录判（执行函数里）。
// 固件仍点 ESMART2，接管之后再换窗口。前置四条都满足才换：接管成功（FwScanPa 可用）、VP2 出图（待机时提交位不会自清，换窗无从确认）、
// 快照完整（第一个口快照与其中 Cluster/混合器的 28 项都在，写回才有基准）、DeskCluster bit0 = 1。
// 缺任一条都留在 ESMART2 并写原因（结果码见 dispout_regs.h 的 RKG_DISP_DESK_R_*，执行函数据此计数与记日志）。
// 反向（换回 ESMART2）不走这一张计划：停止设备与交回固件之前、整组写回之前都要执行，只按当前记录判。
uint32_t
RkgDispCalcPort0DeskFwdPlan (uint32_t Takeover, uint32_t Vp2Standby, uint32_t SnapValid, uint32_t ClusterValid,
                             uint32_t DeskCluster, uint32_t DeskWin, const char **Why)
{
  if (Why != NULL) {
    *Why = NULL;
  }
  if ((DeskCluster & RKG_DISP_DESK_CL_VP0) == 0u) {
    return RKG_DISP_DESK_R_OFF;                     // 开关没设：缺省桌面，与起点逐笔相同，不写日志
  }
  if (Takeover == 0u) {
    if (Why != NULL) {
      *Why = "port 0 was not taken over";
    }
    return RKG_DISP_DESK_R_NOTAKEN;
  }
  if (Vp2Standby != 0u) {
    if (Why != NULL) {
      *Why = "vp2 is in standby";
    }
    return RKG_DISP_DESK_R_STANDBY;
  }
  if (SnapValid == 0u) {
    if (Why != NULL) {
      *Why = "there is no port 0 snapshot";
    }
    return RKG_DISP_DESK_R_NOSNAP;
  }
  if (ClusterValid == 0u) {
    if (Why != NULL) {
      *Why = "the snapshot has no cluster or mixer items";
    }
    return RKG_DISP_DESK_R_NOCLUSTER;
  }
  if (DeskWin != RKG_DISP_WIN_ESMART2) {
    if (Why != NULL) {
      *Why = "the desktop record is not esmart2";
    }
    return RKG_DISP_DESK_R_STATE;
  }
  return RKG_DISP_DESK_R_OK;                        // 四条前置与记录都合格：执行正向换窗
}

// 接管时第一个口的桌面换到 CLUSTER2 走哪条路：Vp2Idle 是接管读到的"端口 0 不出帧"（RkgDispPort0NotScanning：VP2 带
// 待机位，或快照判 PHY0 没出像素时钟），DeskClosed 是接管为分页已关掉桌面窗口（固件帧缓冲不能恒等映射）。两者都为 0 时
// ESMART2 正在扫描固件帧缓冲，要按同一地址与几何当场打开 CLUSTER2（RKG_DISP_DESK_TAKE_LIVE，RkgDispPort0DeskSwitchTo）；
// 任一为 1 时屏幕上没有桌面窗口的画面，只关两个窗口、写层序并改记录（RKG_DISP_DESK_TAKE_CLOSED，
// RkgDispPort0DeskToClusterClosed），窗口由之后的翻页按新主表面打开。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0DeskTakeoverHow (uint32_t Vp2Idle, uint32_t DeskClosed)
{
  return (Vp2Idle != 0u || DeskClosed != 0u) ? RKG_DISP_DESK_TAKE_CLOSED : RKG_DISP_DESK_TAKE_LIVE;
}

// 两个桌面窗口都不出画面时，第一个口的桌面记录要不要从 ESMART2 搬到 CLUSTER2（只关窗、写层序、改记录，不打开窗口）。
// 两个调用点：
//   1. 接管（RkgDispCalcPort0DeskTakeoverHow 回 CLOSED）：固件没让 PHY0 出像素时钟时（冷启动时常见）VP2 不出帧，或接管
//      为分页已关掉桌面窗口。这时屏幕上没有桌面窗口的画面，在这里定下 CLUSTER2，用户态驱动打开适配器时读到的硬件标志
//      （RkgDispCalcAfbcScanout）与枚举的源模式（10 位格式 31）从启动 GPU 设备起就按 Cluster 窗口报，不取决于系统第一次
//      提交与 dwm 打开适配器的先后。还没有提交过的几何，ClusterScale 传 RKG_DISP_SCALE_OK：此后枚举、核对与提交都按
//      记录取窗口类别（Cluster 倍率上限 4），系统提交的缩放本来就在 Cluster 能做的范围里。
//   2. 换模式第 6 步（桌面窗口已关、提交位已自清）：整组写回（换模式失败、10 秒重写回、唤醒）把记录搬回 ESMART2 之后，
//      下一次换模式在这里搬回。第 6 步收到的窗口几何是第 0 步按当时的记录（ESMART2，Esmart 倍率上限 8）算的，翻页随后
//      按这份计划写 CLUSTER2，所以 ClusterScale 要是这份几何按 Cluster 类核对的结果（RkgDispCalcScaleGeomFits），不是
//      RKG_DISP_SCALE_OK 时不搬（RKG_DISP_DESK_R_SCALE），桌面照这份计划留在 ESMART2，枚举随记录按 Esmart 类报。
// 前置与接管时的正向换窗相同（开关 bit0、已接管、快照与其中 Cluster 项完整）；VP2 一项不判：两个窗口都不出画面，不需要
// 提交确认换窗。另判 CLUSTER2 的电源域（ClusterPowerOk 为 RkgDispCalcMpoClusterPower 回"都开着"），最后判缩放。
// 记录不是 ESMART2 时返回 RKG_DISP_DESK_R_STATE（已在 CLUSTER2 是常态，调用方先判掉、不记日志）。返回 RKG_DISP_DESK_R_OK =
// 搬；其余结果码见 dispout_regs.h，*Why 给静态原因（开关没设时为 NULL）。纯函数，任意 IRQL。
uint32_t
RkgDispCalcPort0DeskClosedPlan (uint32_t DeskCluster, uint32_t Takeover, uint32_t SnapValid, uint32_t ClusterValid,
                                uint32_t DeskWin, uint32_t ClusterPowerOk, uint32_t ClusterScale, const char **Why)
{
  uint32_t Plan = RkgDispCalcPort0DeskFwdPlan(Takeover, 0u, SnapValid, ClusterValid, DeskCluster, DeskWin, Why);

  if (Plan != RKG_DISP_DESK_R_OK) {
    return Plan;
  }
  if (ClusterPowerOk == 0u) {
    if (Why != NULL) {
      *Why = "the cluster2 power domain is off";
    }
    return RKG_DISP_DESK_R_POWER;
  }
  if (ClusterScale != RKG_DISP_SCALE_OK) {
    if (Why != NULL) {
      *Why = "the cluster2 window cannot do the scaling of this window geometry";
    }
    return RKG_DISP_DESK_R_SCALE;
  }
  return RKG_DISP_DESK_R_OK;
}

// 换窗结果码的固定英文名（日志与 0xE03 尾块用）。不认识的值返回 "unknown"。
// 结果码的固定英文名（日志与 0xE03 尾块用）。
const char *
RkgDispCalcDeskSwName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_DESK_R_OK:        return "ok";
    case RKG_DISP_DESK_R_OFF:       return "switch off";
    case RKG_DISP_DESK_R_NOTAKEN:   return "port 0 was not taken over";
    case RKG_DISP_DESK_R_STANDBY:   return "vp2 is in standby";
    case RKG_DISP_DESK_R_NOSNAP:    return "there is no port 0 snapshot";
    case RKG_DISP_DESK_R_NOCLUSTER: return "the snapshot has no cluster or mixer items";
    case RKG_DISP_DESK_R_STATE:     return "the desktop record is not esmart2 or cluster2";
    case RKG_DISP_DESK_R_BADMST:    return "the scan address or the window geometry is not usable";
    case RKG_DISP_DESK_R_POWER:     return "the cluster power domain is off";
    case RKG_DISP_DESK_R_TABLE:     return "the cluster open write table rejected the switch";
    case RKG_DISP_DESK_R_TIMEOUT:   return "cfg_done did not self clear";
    case RKG_DISP_DESK_R_MISMATCH:  return "readback mismatch, written back from the snapshot";
    case RKG_DISP_DESK_R_SCALE:     return "the scaling is above the cluster limit";
    default:                        return "unknown";
  }
}

// 正向换窗读回不符时的当场写回清单（按快照：ESMART2 开、CLUSTER2 关，地址不动）：ESMART2 的 REGION0_CTRL
// 按快照的掩码与值合入，再关 CLUSTER2 的两个使能位（与 RkgDispCalcMpoClusterCloseWrites 同两笔）。回笔数
// （3）；Out 为空或 Max 不足返回 0。
// 正向换窗读回不符时的当场写回清单（按快照：ESMART2 开、CLUSTER2 关，地址不动——正向没写过 ESMART2 的 MST）：
//   1. ESMART2 的 REGION0_CTRL（0x1C10）按快照的掩码与值合入（掩码是格式位 | WIN_EN，快照值里 WIN_EN = 1）；
//   2. CLUSTER2 的 WIN_CTRL0（0x1400）bit0 清 0；
//   3. CLUSTER2 的 CLUSTER_CTRL（0x1500）bit0 清 0。
// 2、3 与 RkgDispCalcMpoClusterCloseWrites(CLUSTER2) 的两笔相同（掩码与值在单测 M10 与 D74 两边钉住）。
// E2CtrlVal 是快照记下的原值 & 掩码。回笔数（3）；Out 为空或 Max 不足返回 0。
uint32_t
RkgDispCalcPort0DeskRollbackWrites (uint32_t E2CtrlVal, uint32_t E2CtrlMask, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  if (Out == NULL || Max < 3u || E2CtrlMask == 0u) {
    return 0u;
  }
  Out[0].Off = RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_REGION0_CTRL_OFF;
  Out[0].Mask = E2CtrlMask;
  Out[0].Val = E2CtrlVal;
  Out[1].Off = RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_CTRL0_OFF;
  Out[1].Mask = RKG_DISP_MPO_CL_ENABLE;
  Out[1].Val = 0u;
  Out[2].Off = RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_CTRL_OFF;
  Out[2].Mask = RKG_DISP_MPO_CL_ENABLE;
  Out[2].Val = 0u;
  return 3u;
}

// 反向换窗（换回 ESMART2）的写清单：ESMART2 的 MST 写当前扫描地址（CLUSTER2 的 MST 读回值）、REGION0_CTRL
// 按快照的掩码与值合入（WIN_EN 返回 1），再关 CLUSTER2 的两个使能位。回笔数（4）；Out 为空或 Max 不足返回 0。
// 反向换窗（换回 ESMART2）的写清单，一笔提交里四笔：
//   1. ESMART2 的 REGION0_YRGB_MST（0x1C14）写当前扫描地址——正向换窗后每帧翻页写的是 CLUSTER2 的 MST（0x1410），
//      ESMART2 的 MST 还留着换窗前的旧地址，直接开窗口会扫到旧缓冲；
//   2. ESMART2 的 REGION0_CTRL（0x1C10）按快照的掩码与值合入（WIN_EN 返回 1）；
//   3、4. CLUSTER2 的两个使能位清 0（同 RkgDispCalcMpoClusterCloseWrites）。
// LivePa 是换回前正在扫描的地址（CLUSTER2 的 MST 读回值）。几何不写：正向换窗只清了 ESMART2 的 WIN_EN，
// ESMART2 的几何寄存器还是换窗前的样子（换模式第 6 步按当前桌面窗口写几何）。回笔数（4）；
// Out 为空或 Max 不足返回 0。
uint32_t
RkgDispCalcPort0DeskBackWrites (uint32_t LivePa, uint32_t E2CtrlVal, uint32_t E2CtrlMask, RKG_DISP_WIN_WRITE *Out,
                                uint32_t Max)
{
  if (Out == NULL || Max < 4u || E2CtrlMask == 0u) {
    return 0u;
  }
  Out[0].Off = RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_YRGB_MST_OFF;
  Out[0].Mask = RKG_DISP_LAYER_ANY;
  Out[0].Val = LivePa;
  Out[1].Off = RKG_DISP_SNAP_ESMART2 + RKG_DISP_WIN_REGION0_CTRL_OFF;
  Out[1].Mask = E2CtrlMask;
  Out[1].Val = E2CtrlVal;
  Out[2].Off = RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_CTRL0_OFF;
  Out[2].Mask = RKG_DISP_MPO_CL_ENABLE;
  Out[2].Val = 0u;
  Out[3].Off = RKG_DISP_SNAP_CLUSTER2 + RKG_DISP_MPO_CL_CTRL_OFF;
  Out[3].Mask = RKG_DISP_MPO_CL_ENABLE;
  Out[3].Val = 0u;
  return 4u;
}

// ---- 光标的形状与位置 -----------------------------------------------------------------------------------------------
// DXGKARG_SETPOINTERSHAPE 的像素 [SDK: d3dkmddi.h DXGKARG_SETPOINTERSHAPE]：彩色是 32 位 ARGB；单色是 1 位的 AND 掩码，后面接同样大小的
// XOR 掩码；每行 Pitch 字节。行按自上而下取：头文件只说热点从左上角算，没写行序 [推断]，上板 7 看画面核对。
// 带掩码彩色的 Alpha 字节是掩码：0 = 用这个颜色，0xFF = 和屏幕异或 [推断：头文件没写，取自 learn 的 DXGK_POINTERFLAGS 说明]。
// 光标图层按 Cd = Cs + (1 − As) × Cd 混合（预乘 Alpha，docs/external/vop2-hdmi/README.md 的 Alpha 一节），所以输出预乘过的
// ARGB。系统给的彩色像素若已经预乘，再乘一次只让半透明的边暗一些；不乘时 Alpha 为 0 而 RGB 不为 0 的像素会被加到屏幕上。

// 光标的形状与位置（纯函数，任意 IRQL）。ShapeCheck 核对 SetPointerShape 的参数，返回 RKG_DISP_CSHAPE_*，*Kind 给
// RKG_DISP_CPTR_* 三种之一；ShapeRow 把第 Row 行转成 64 个预乘 ARGB，回本行做不出来的（要异或的）像素数。
// Place 按图左上角坐标与屏幕尺寸算窗口的裁剪与位置（返回 1 = 有一部分在屏内）；PlaceGeom 按一个口桌面窗口的几何算
// （源里裁剪，再按桌面的目标矩形平移或缩放到本口的有效区）。WindowWritesWin 给一个口光标窗口的寄存器写，Full 取
// RKG_DISP_CURSOR_WR_*：位置与形状的更新（开 5 笔或带缩放的 7 笔、关 1 笔）与绑定写表的 11 笔；WindowWrites 是
// 第一个口（ESMART3）的写法。WindowOf 给一个口的光标窗口。Ports 判这个源的指针由哪几个口的光标图层显示；FreeSlot 给
// 新形状要写的槽。ShapeName 给 RKG_DISP_CSHAPE_* 的英文说明。AfterRestore 给整组写回之后光标的处置
// （RKG_DISP_CURSOR_AFTER_*）。
// 核对形状参数。*Kind 回三种之一（RKG_DISP_CPTR_*）。带掩码彩色同时置了彩色位时按带掩码处理；单色与彩色同时置是矛盾的。
uint32_t
RkgDispCalcCursorShapeCheck (uint32_t Flags, uint32_t Width, uint32_t Height, uint32_t Pitch, uint32_t HasPixels,
                             uint32_t *Kind)
{
  uint32_t K;

  if (Kind != NULL) {
    *Kind = 0u;
  }
  if (Flags == 0u || (Flags & ~RKG_DISP_CPTR_CAPS) != 0u ||
      ((Flags & RKG_DISP_CPTR_MONOCHROME) != 0u && Flags != RKG_DISP_CPTR_MONOCHROME)) {
    return RKG_DISP_CSHAPE_REJ_FLAGS;
  }
  K = ((Flags & RKG_DISP_CPTR_MASKED_COLOR) != 0u) ? RKG_DISP_CPTR_MASKED_COLOR : Flags;
  if (Width == 0u || Height == 0u || Width > RKG_DISP_CURSOR_SIZE || Height > RKG_DISP_CURSOR_SIZE) {
    return RKG_DISP_CSHAPE_REJ_SIZE;
  }
  if ((K == RKG_DISP_CPTR_MONOCHROME) ? (Pitch < (Width + 7u) / 8u) : (Pitch < Width * 4u)) {
    return RKG_DISP_CSHAPE_REJ_PITCH;
  }
  if (HasPixels == 0u) {
    return RKG_DISP_CSHAPE_REJ_PIXELS;
  }
  if (Kind != NULL) {
    *Kind = K;
  }
  return RKG_DISP_CSHAPE_OK;
}

// 一个分量乘 Alpha / 255，四舍五入。
static uint32_t
RkgDispCalcCursorPremul (uint32_t C, uint32_t A)
{
  return (C * A + 127u) / 255u;
}

// 第 Row 行转成槽的一行：64 个预乘 ARGB，形状之外的列与行是透明的 0。参数要先过 RkgDispCalcCursorShapeCheck。
// 回本行做不出来的像素数：单色的反色（AND 1、XOR 1）、带掩码彩色里要异或的非 0 颜色、掩码既不是 0 也不是 0xFF 的像素。
// 这些像素在 Out 里是透明的；整张图有一个就由调用方交给系统画软件光标。
uint32_t
RkgDispCalcCursorShapeRow (uint32_t Kind, uint32_t Width, uint32_t Height, uint32_t Pitch, const uint8_t *Pixels,
                           uint32_t Row, uint32_t *Out)
{
  const uint8_t *P;
  const uint8_t *Xor;
  uint32_t       X;
  uint32_t       V;
  uint32_t       A;
  uint32_t       Bad = 0u;

  if (Out == NULL) {
    return 0u;
  }
  for (X = 0u; X < RKG_DISP_CURSOR_SIZE; X++) {
    Out[X] = 0u;
  }
  if (Pixels == NULL || Row >= Height || Row >= RKG_DISP_CURSOR_SIZE || Width > RKG_DISP_CURSOR_SIZE) {
    return 0u;
  }
  P = Pixels + (uint64_t)Row * Pitch;
  // 只有单色用：XOR 掩码接在 AND 掩码的 Height 行之后。彩色的缓冲只有 Height 行，不算这个指针。
  Xor = (Kind == RKG_DISP_CPTR_MONOCHROME) ? (Pixels + ((uint64_t)Height + Row) * Pitch) : P;
  for (X = 0u; X < Width; X++) {
    switch (Kind) {
      case RKG_DISP_CPTR_MONOCHROME: {
        uint32_t AndBit = (P[X >> 3] >> (7u - (X & 7u))) & 1u;   // 1 位 DIB：最左的像素在字节的最高位
        uint32_t XorBit = (Xor[X >> 3] >> (7u - (X & 7u))) & 1u;

        if (AndBit == 0u) {
          Out[X] = (XorBit != 0u) ? 0xFFFFFFFFu : 0xFF000000u;   // 白 / 黑，不透明
        } else if (XorBit != 0u) {
          Bad++;                                                // 反色
        }                                                       // AND 1、XOR 0：透明
        break;
      }
      case RKG_DISP_CPTR_COLOR:
        // 逐字节拼：Pitch 不一定是 4 的倍数，不按 32 位直接读。小端，字节 0 是 B（与桌面的 ARGB8888 同序）。
        V = (uint32_t)P[4u * X] | ((uint32_t)P[4u * X + 1u] << 8) | ((uint32_t)P[4u * X + 2u] << 16) |
            ((uint32_t)P[4u * X + 3u] << 24);
        A = V >> 24;
        Out[X] = (A << 24) | (RkgDispCalcCursorPremul((V >> 16) & 0xFFu, A) << 16) |
                 (RkgDispCalcCursorPremul((V >> 8) & 0xFFu, A) << 8) | RkgDispCalcCursorPremul(V & 0xFFu, A);
        break;
      case RKG_DISP_CPTR_MASKED_COLOR:
        V = (uint32_t)P[4u * X] | ((uint32_t)P[4u * X + 1u] << 8) | ((uint32_t)P[4u * X + 2u] << 16) |
            ((uint32_t)P[4u * X + 3u] << 24);
        A = V >> 24;
        if (A == 0u) {
          Out[X] = 0xFF000000u | (V & 0x00FFFFFFu);              // 掩码 0：用这个颜色
        } else if (A != 0xFFu || (V & 0x00FFFFFFu) != 0u) {
          Bad++;                                                // 和非 0 颜色异或，或掩码值不合规
        }                                                       // 掩码 0xFF、颜色 0：异或 0 = 透明
        break;
      default:
        return 0u;
    }
  }
  return Bad;
}

// 一个方向上的放置。Pos 是图左上角在屏幕上的坐标（可为负），Size 是形状的宽或高（1～64），Screen 是屏幕的宽或高。
// 窗口至少 4 像素：形状小于 4 时多取槽里的透明像素；贴边只剩不到 4 像素时窗口按 4 像素贴边放，图像错开不到 4 像素。
static uint32_t
RkgDispCalcCursorAxis (int64_t Pos, uint32_t Size, uint32_t Screen, uint32_t *Src, uint32_t *Len, uint32_t *Dst)
{
  int64_t Box = (Size < RKG_DISP_CURSOR_MIN) ? RKG_DISP_CURSOR_MIN : Size;
  int64_t Lo;
  int64_t Hi;

  if (Size == 0u || Size > RKG_DISP_CURSOR_SIZE || Screen < RKG_DISP_CURSOR_MIN || Screen > 0xFFFFu) {
    return 0u;
  }
  Lo = (Pos < 0) ? 0 : Pos;
  Hi = (Pos + Box < (int64_t)Screen) ? (Pos + Box) : (int64_t)Screen;
  if (Hi <= Lo) {
    return 0u;                                  // 整个在屏外
  }
  *Src = (uint32_t)(Lo - Pos);
  *Dst = (uint32_t)Lo;
  *Len = (uint32_t)(Hi - Lo);
  if (*Len < RKG_DISP_CURSOR_MIN) {
    if (Pos < 0) {
      *Src = (uint32_t)Box - RKG_DISP_CURSOR_MIN;   // 贴左（上）边：取形状最后 4 列（行），放在 0
      *Dst = 0u;
    } else {
      *Src = 0u;                                    // 贴右（下）边：取形状前 4 列（行），放在屏幕最后 4 像素
      *Dst = Screen - RKG_DISP_CURSOR_MIN;
    }
    *Len = RKG_DISP_CURSOR_MIN;
  }
  return 1u;
}

// 光标窗口在第一个口上的放置。X、Y 是 DXGKARG_SETPOINTERPOSITION 的坐标：图的左上角在源里的位置，热点已由系统减过
// [SDK: d3dkmddi.h DXGKARG_SETPOINTERPOSITION]。DSP_ST 不收负坐标，左、上越界时裁掉源的前几列（行）、扫描地址跟着后移；右、下越界时裁宽高。
// 返回 1 = 有一部分在屏内，*Out 是要写的放置；返回 0 = 整个在屏外或参数不合格，*Out 不动。
uint32_t
RkgDispCalcCursorPlace (int32_t X, int32_t Y, uint32_t ShapeW, uint32_t ShapeH, uint32_t ScreenW, uint32_t ScreenH,
                        RKG_DISP_CURSOR_PLACE *Out)
{
  RKG_DISP_CURSOR_PLACE P;

  if (Out == NULL || RkgDispCalcCursorAxis(X, ShapeW, ScreenW, &P.SrcX, &P.Width, &P.DstX) == 0u ||
      RkgDispCalcCursorAxis(Y, ShapeH, ScreenH, &P.SrcY, &P.Height, &P.DstY) == 0u) {
    return 0u;
  }
  P.MstOff = P.SrcY * RKG_DISP_CURSOR_PITCH + P.SrcX * 4u;
  P.DstW = P.Width;                             // 1:1：显示的宽高就是取的宽高，缩放的三项取不缩放的值
  P.DstH = P.Height;
  P.Factor = RKG_DISP_LAYER_SCL_FACTOR;
  P.SclCtrl = RKG_DISP_LAYER_SCL_CTRL;
  P.Gt = 0u;
  *Out = P;
  return 1u;
}

// 带缩放的一个方向：把源坐标里的一段 [Pos, Pos + *Len) 换到目标矩形里。SrcSize 是桌面的源宽（高），PlanLen 是桌面在本口
// 上显示的宽（高）。起点向下取整、终点向上取整，光标不比桌面上对应的那一块小；显示的长度不小于 4、与取的长度相差不过
// 8 倍（Esmart 的缩放上限），并留在目标矩形里。Even 非 0（横向）且是缩小时，取的宽与显示的宽都凑成偶数（Esmart 横向
// 缩小的硬件要求）：取的宽优先往槽里右边的透明像素多取一列，取到槽的最后一列时少取最左一列。返回 1 = 排好，0 = 排不出。
static uint32_t
RkgDispCalcCursorScaleAxis (uint32_t Pos, uint32_t SrcSize, uint32_t PlanLen, uint32_t Even, uint32_t *SrcOff,
                            uint32_t *Len, uint32_t *DstPos, uint32_t *DstLen)
{
  uint64_t A0;
  uint64_t A1;
  uint32_t L = *Len;
  uint32_t D;
  uint32_t P0;

  if (SrcSize == 0u || PlanLen < RKG_DISP_CURSOR_MIN || L < RKG_DISP_CURSOR_MIN) {
    return 0u;
  }
  A0 = ((uint64_t)Pos * PlanLen) / SrcSize;
  A1 = (((uint64_t)Pos + L) * PlanLen + SrcSize - 1u) / SrcSize;
  if (A1 > PlanLen) {
    A1 = PlanLen;
  }
  D = (A1 > A0) ? (uint32_t)(A1 - A0) : 0u;
  if (D > L * 8u) {
    D = L * 8u;
  }
  if (D * 8u < L) {
    D = (L + 7u) / 8u;
  }
  if (D < RKG_DISP_CURSOR_MIN) {
    D = RKG_DISP_CURSOR_MIN;
  }
  if (Even != 0u && D < L) {
    if ((L & 1u) != 0u) {
      if (*SrcOff + L < RKG_DISP_CURSOR_SIZE) {
        L += 1u;
      } else {
        *SrcOff += 1u;
        L -= 1u;
      }
    }
    if ((D & 1u) != 0u) {
      D += 1u;
    }
    if (D >= L) {
      D = L;                                    // 凑偶之后不再是缩小：按 1:1 显示
    }
  }
  if (D > PlanLen) {
    return 0u;
  }
  P0 = (uint32_t)A0;
  if (P0 + D > PlanLen) {
    P0 = PlanLen - D;                           // 贴右（下）边：整块往回挪，留在目标矩形里
  }
  *Len = L;
  *DstPos = P0;
  *DstLen = D;
  return 1u;
}

// 光标窗口在一个口上的放置，按本口桌面窗口的几何换算。X、Y 是 DXGKARG_SETPOINTERPOSITION 的坐标（源里的像素）；
// Geom 是本口桌面窗口的几何：源宽高、桌面在本口有效区里的目标矩形。先在源里裁剪（RkgDispCalcCursorPlace，屏幕取源
// 宽高），再换到本口的有效区：
//   * 目标矩形与源同尺寸（1:1 或居中）时只加目标矩形的左上角，其余与 RkgDispCalcCursorPlace 逐项相同；
//   * 桌面带缩放时光标按同一比例缩放：位置与显示的宽高按"目标 ÷ 源"换算，缩放的因子、模式与隔行取由
//     RkgDispCalcScalePlan 按 Esmart 的拉伸算，与桌面窗口同一个函数。
// 返回 1 = 有一部分在屏内且排得出窗口，*Out 是要写的放置；返回 0 = 整个在屏外、几何不可用或缩放排不出，*Out 不动。
uint32_t
RkgDispCalcCursorPlaceGeom (int32_t X, int32_t Y, uint32_t ShapeW, uint32_t ShapeH, const RKG_DISP_WIN_GEOM *Geom,
                            RKG_DISP_CURSOR_PLACE *Out)
{
  RKG_DISP_CURSOR_PLACE P;
  RKG_DISP_SCALE_PLAN   Plan;
  uint32_t              DstX = 0u;
  uint32_t              DstY = 0u;

  if (Out == NULL || Geom == NULL || Geom->Plan.Result != RKG_DISP_SCALE_OK || Geom->SrcW == 0u || Geom->SrcH == 0u ||
      Geom->Plan.DstW == 0u || Geom->Plan.DstH == 0u ||
      RkgDispCalcCursorPlace(X, Y, ShapeW, ShapeH, Geom->SrcW, Geom->SrcH, &P) == 0u) {
    return 0u;
  }
  if (Geom->Plan.DstW == Geom->SrcW && Geom->Plan.DstH == Geom->SrcH) {
    P.DstX += Geom->Plan.DstX;
    P.DstY += Geom->Plan.DstY;
    *Out = P;
    return 1u;
  }
  if (RkgDispCalcCursorScaleAxis(P.DstX, Geom->SrcW, Geom->Plan.DstW, 1u, &P.SrcX, &P.Width, &DstX, &P.DstW) == 0u ||
      RkgDispCalcCursorScaleAxis(P.DstY, Geom->SrcH, Geom->Plan.DstH, 0u, &P.SrcY, &P.Height, &DstY, &P.DstH) == 0u ||
      RkgDispCalcScalePlan(RKG_DISP_SCALE_WIN_ESMART, RKG_DISP_SCALE_STRETCHED, P.Width, P.Height, P.DstW, P.DstH,
                           &Plan) != RKG_DISP_SCALE_OK) {
    return 0u;
  }
  P.DstX = Geom->Plan.DstX + DstX;
  P.DstY = Geom->Plan.DstY + DstY;
  P.MstOff = P.SrcY * RKG_DISP_CURSOR_PITCH + P.SrcX * 4u;
  P.Factor = (Plan.FactorY << 16) | Plan.FactorX;
  // SCL_CTRL 每轴一个 4 位值，与 RkgDispCalcLayerWindowWrites 同一种拼法：不缩放 0x4、放大 0x5、缩小 0x6。
  P.SclCtrl = 0x4u | ((Plan.ModeX == RKG_DISP_SCALE_MODE_UP) ? 0x1u : ((Plan.ModeX == RKG_DISP_SCALE_MODE_DOWN) ? 0x2u : 0u)) |
              ((0x4u | ((Plan.ModeY == RKG_DISP_SCALE_MODE_UP) ? 0x1u :
                        ((Plan.ModeY == RKG_DISP_SCALE_MODE_DOWN) ? 0x2u : 0u))) << 4);
  P.Gt = (Plan.Skip == RKG_DISP_SCALE_SKIP_2) ? RKG_DISP_LAYER_GT2 :
         ((Plan.Skip == RKG_DISP_SCALE_SKIP_4) ? RKG_DISP_LAYER_GT4 : 0u);
  *Out = P;
  return 1u;
}

// 一个口的光标窗口：第一个口 ESMART3，第二个口 ESMART1。端口号越界时返回 0（窗口表里没有 0 号以外的含义：CLUSTER0
// 两个口都不用，调用方按"没有光标窗口"处理）。
uint32_t
RkgDispCalcCursorWindowOf (uint32_t Port)
{
  if (Port == RKG_DISP_PORT0) {
    return RKG_DISP_CURSOR_WINDOW;
  }
  return (Port == RKG_DISP_PORT1) ? RKG_DISP_CURSOR_WINDOW1 : 0u;
}

// 光标窗口要写的寄存器。Window 是本口的光标窗口（RkgDispCalcCursorWindowOf）；SlotPa 是图所在槽的物理地址（页对齐，
// 整槽在 4 GiB 以下）；Place 为 NULL 表示关窗口。Full 取 RKG_DISP_CURSOR_WR_*：
//   MOVE：位置与形状的更新。1:1 的放置开窗口 5 笔：YRGB_MST、ACT_INFO、DSP_INFO、DSP_ST、REGION0_CTRL 的 WIN_EN；
//         带缩放的放置 7 笔：前面多 SCL_FACTOR_YRGB 与 SCL_CTRL 两笔，最后一笔连隔行取位一起写。关窗口只写 WIN_EN。
//   MOVE_SCL：同 MOVE，但 1:1 的放置也写 7 笔——上一次写进去的放置带缩放时，缩放的两笔与隔行取位要写回不缩放的值。
//   BIND：绑定的 11 笔（RkgDispCalcLayerWindowWrites，64×64、行距 256），把扫描地址、尺寸、位置、缩放与 WIN_EN 换成
//         当前的放置；关窗口时扫描地址指槽首、64×64、位置 0、WIN_EN 0。
// 回笔数；0 = 参数不合格或 Out 不够长，Out 一个字都不写。
uint32_t
RkgDispCalcCursorWindowWritesWin (uint32_t Window, uint64_t SlotPa, const RKG_DISP_CURSOR_PLACE *Place, uint32_t Full,
                                  RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  RKG_DISP_LAYER_WIN Win;
  RKG_DISP_WIN_WRITE W[RKG_DISP_LAYER_WRITES];
  uint32_t           Mst;
  uint32_t           Act;
  uint32_t           Dsp;
  uint32_t           DspSt;
  uint32_t           Scaled;
  uint32_t           N;
  uint32_t           I;

  if (Out == NULL || (Window != RKG_DISP_CURSOR_WINDOW && Window != RKG_DISP_CURSOR_WINDOW1) ||
      RkgDispCalcLayerWindow(Window, &Win) == 0u || RkgDispCalcCursorSlotOk(SlotPa) == 0u ||
      Full > RKG_DISP_CURSOR_WR_MOVE_SCL) {
    return 0u;
  }
  if (Place != NULL &&
      (Place->Width < RKG_DISP_CURSOR_MIN || Place->Height < RKG_DISP_CURSOR_MIN ||
       Place->SrcX + Place->Width > RKG_DISP_CURSOR_SIZE || Place->SrcY + Place->Height > RKG_DISP_CURSOR_SIZE ||
       Place->DstX > 0xFFFFu || Place->DstY > 0xFFFFu ||
       Place->DstW < RKG_DISP_CURSOR_MIN || Place->DstH < RKG_DISP_CURSOR_MIN ||
       Place->DstW > 0xFFFFu || Place->DstH > 0xFFFFu ||
       (Place->SclCtrl & ~RKG_DISP_LAYER_SCL_CTRL_MASK) != 0u ||
       (Place->Gt & ~(RKG_DISP_LAYER_GT2 | RKG_DISP_LAYER_GT4)) != 0u ||
       Place->MstOff != Place->SrcY * RKG_DISP_CURSOR_PITCH + Place->SrcX * 4u)) {
    return 0u;
  }
  Mst = (uint32_t)SlotPa + ((Place != NULL) ? Place->MstOff : 0u);
  Act = (Place != NULL) ? (((Place->Height - 1u) << 16) | (Place->Width - 1u))
                        : (((RKG_DISP_CURSOR_SIZE - 1u) << 16) | (RKG_DISP_CURSOR_SIZE - 1u));
  Dsp = (Place != NULL) ? (((Place->DstH - 1u) << 16) | (Place->DstW - 1u)) : Act;
  DspSt = (Place != NULL) ? ((Place->DstY << 16) | Place->DstX) : 0u;
  Scaled = (Place != NULL && (Place->Factor != RKG_DISP_LAYER_SCL_FACTOR || Place->SclCtrl != RKG_DISP_LAYER_SCL_CTRL ||
                              Place->Gt != 0u || Place->DstW != Place->Width || Place->DstH != Place->Height)) ? 1u : 0u;

  if (Full == RKG_DISP_CURSOR_WR_BIND) {
    RKG_DISP_WIN_GEOM Geom;

    RkgDispCalcGeomIdentity(RKG_DISP_CURSOR_SIZE, RKG_DISP_CURSOR_SIZE, RKG_DISP_CURSOR_PITCH, &Geom);
    N = RkgDispCalcLayerWindowWrites(Window, SlotPa, &Geom, W, RKG_DISP_LAYER_WRITES);
    if (N != RKG_DISP_LAYER_WRITES) {
      return 0u;
    }
    for (I = 0u; I < N; I++) {
      if (W[I].Off == Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF) {
        W[I].Val = Mst;
      } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_ACT_INFO_OFF) {
        W[I].Val = Act;
      } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_DSP_INFO_OFF) {
        W[I].Val = Dsp;
      } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_DSP_ST_OFF) {
        W[I].Val = DspSt;
      } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_SCL_FACTOR_OFF && Place != NULL) {
        W[I].Val = Place->Factor;
      } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_SCL_CTRL_OFF && Place != NULL) {
        W[I].Val = Place->SclCtrl;
      } else if (W[I].Off == Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF && W[I].Mask == RKG_DISP_LAYER_WIN_EN) {
        // 前面格式那一笔的掩码已把隔行取位清 0；带隔行取的放置把那一位并进 WIN_EN 这一笔（同 RkgDispCalcLayerWindowWrites）。
        W[I].Mask = RKG_DISP_LAYER_WIN_EN | ((Place != NULL) ? Place->Gt : 0u);
        W[I].Val = (Place != NULL) ? (RKG_DISP_LAYER_WIN_EN | Place->Gt) : 0u;
      }
    }
  } else if (Place == NULL) {
    N = 1u;
    W[0].Off = Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF;
    W[0].Mask = RKG_DISP_LAYER_WIN_EN;
    W[0].Val = 0u;
  } else {
    N = 0u;
    if (Scaled != 0u || Full == RKG_DISP_CURSOR_WR_MOVE_SCL) {
      W[N].Off = Win.Offset + RKG_DISP_WIN_SCL_FACTOR_OFF;
      W[N].Mask = RKG_DISP_LAYER_ANY;
      W[N].Val = Place->Factor;
      N++;
      W[N].Off = Win.Offset + RKG_DISP_WIN_SCL_CTRL_OFF;
      W[N].Mask = RKG_DISP_LAYER_SCL_CTRL_MASK;
      W[N].Val = Place->SclCtrl;
      N++;
    }
    W[N].Off = Win.Offset + RKG_DISP_WIN_YRGB_MST_OFF;
    W[N].Mask = RKG_DISP_LAYER_ANY;
    W[N].Val = Mst;
    N++;
    W[N].Off = Win.Offset + RKG_DISP_WIN_ACT_INFO_OFF;
    W[N].Mask = RKG_DISP_LAYER_ANY;
    W[N].Val = Act;
    N++;
    W[N].Off = Win.Offset + RKG_DISP_WIN_DSP_INFO_OFF;
    W[N].Mask = RKG_DISP_LAYER_ANY;
    W[N].Val = Dsp;
    N++;
    W[N].Off = Win.Offset + RKG_DISP_WIN_DSP_ST_OFF;
    W[N].Mask = RKG_DISP_LAYER_ANY;
    W[N].Val = DspSt;                           // 只挪位置时只有这一笔变，跨帧生效一半也看不出来
    N++;
    W[N].Off = Win.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF;
    W[N].Mask = RKG_DISP_LAYER_WIN_EN;
    W[N].Val = RKG_DISP_LAYER_WIN_EN;
    if (N != 4u) {
      // 带缩放的两笔时，隔行取位跟着 WIN_EN 一起写：1:1 的放置把它清 0。
      W[N].Mask |= RKG_DISP_LAYER_GT2 | RKG_DISP_LAYER_GT4;
      W[N].Val |= Place->Gt;
    }
    N++;
  }
  if (Max < N) {
    return 0u;
  }
  for (I = 0u; I < N; I++) {
    Out[I] = W[I];
  }
  return N;
}

// 光标缓冲第 Slot 个槽的扫描地址：Base + Slot × 16 KiB。Mapped = 1 表示 Base 是本驱动固定在光标区间（vop_mmu 就绪，
// vop_mmu 就绪）的 IOVA，整块缓冲都要落在区间里、结果不超过 0x0040FFFF；Mapped = 0 表示 Base 是物理地址，整槽按
// 物理地址核对在 4 GiB 以下。返回 1 = 好，*Addr 是扫描地址；0 = 参数不合格，*Addr 不动。
uint32_t
RkgDispCalcCursorSlotAddr (uint64_t Base, uint32_t Slot, uint32_t Mapped, uint64_t *Addr)
{
  uint64_t A;

  if (Addr == NULL || Slot >= RKG_DISP_CURSOR_SLOTS || Base == 0u) {
    return 0u;
  }
  A = Base + (uint64_t)Slot * RKG_DISP_CURSOR_SLOT_LEN;
  if (Mapped != 0u &&
      (Base < (uint64_t)RKG_VOPMMU_CURSOR_BASE ||
       Base + RKG_DISP_CURSOR_BUF_LEN > (uint64_t)RKG_VOPMMU_CURSOR_BASE + RKG_VOPMMU_CURSOR_SIZE)) {
    return 0u;                                  // 整块缓冲都要在光标区间里
  }
  if (RkgDispCalcCursorSlotOk(A) == 0u) {
    return 0u;
  }
  *Addr = A;
  return 1u;
}

// 光标窗口扫描地址的核对：0 与不按页对齐的拒绝。落在光标区间里的按 IOVA 核对（整槽都在区间内），其余的按物理地址
// 核对（整槽在 4 GiB 以下）。两者靠地址本身区分：区间内的地址是就绪后映射的光标缓冲 IOVA，区间外的按物理地址核对。
uint32_t
RkgDispCalcCursorSlotOk (uint64_t SlotAddr)
{
  if (SlotAddr == 0u || (SlotAddr & RKG_DISP_PA_PAGE_MASK) != 0u) {
    return 0u;
  }
  if (SlotAddr >= (uint64_t)RKG_VOPMMU_CURSOR_BASE &&
      SlotAddr < (uint64_t)RKG_VOPMMU_CURSOR_BASE + RKG_VOPMMU_CURSOR_SIZE) {
    return (SlotAddr + RKG_DISP_CURSOR_SLOT_LEN <=
            (uint64_t)RKG_VOPMMU_CURSOR_BASE + RKG_VOPMMU_CURSOR_SIZE) ? 1u : 0u;
  }
  return (SlotAddr + RKG_DISP_CURSOR_SLOT_LEN <= RKG_DISP_PA_MAX) ? 1u : 0u;
}

// 本口 3D 表缓冲映射到的自管 IOVA：第一个口 0x00410000、第二个口 0x00420000，每口一段 0x10000。
// 就绪后 `3d_lut_mst` 写它；未就绪时写缓冲的物理地址（旧行为）。返回 1 = 好；端口号越界返回 0，*Iova 不动。
uint32_t
RkgDispCalcCtmLutIova (uint32_t Port, uint64_t *Iova)
{
  if (Iova == NULL) {
    return 0u;
  }
  if (Port == RKG_DISP_PORT0) {
    *Iova = (uint64_t)RKG_VOPMMU_LUT0_IOVA;
    return 1u;
  }
  if (Port == RKG_DISP_PORT1) {
    *Iova = (uint64_t)RKG_VOPMMU_LUT1_IOVA;
    return 1u;
  }
  return 0u;
}

// 这个源的指针由哪几个口的光标图层显示。Feed0、Feed1、Feed2 是三个目标各由哪个源提供画面（Tgt[].Feed；目标 2 没有向系统
// 报告时调用方传 RKG_DISP_FEED_NONE）；Usable0、Usable1 是两个口的光标图层可不可用（第一个口：已绑上；第二个口：开关
// 开着、有光标缓冲、上一次绑定没有失败——第二个口的图层随桌面窗口绑上与撤回，口关着时不算不可用）；Rotation 是该源的
// D3DDDI_ROTATION（0 = 没记，1 = 不旋转）。
// *Ports 回这个源接着的 HDMI 口的位图（bit0 第一个口、bit1 第二个口）：源号越界或没有接任何一个 HDMI 口时为 0。
// 判定顺序：源 → 图层 → 旋转。源接着的目标里有一个没有可用的图层就整个不收（回 REJ_UNBOUND）：只在一部分目标上开
// 硬件窗口的话，其余的目标上系统不会补画软件光标，那几台看不到指针。目标 2（DP）没有光标图层（VP0 只有 CLUSTER0
// 一个窗口，做桌面），所以源同时接着目标 2 时（复制）一律不收，系统对这个源画软件光标，三台都看得到指针。复制模式下
// 一个源接两个 HDMI 口、两个口都可用时两个口各开一个窗口。
uint32_t
RkgDispCalcCursorPorts (uint32_t Source, uint32_t Feed0, uint32_t Feed1, uint32_t Feed2, uint32_t Usable0,
                        uint32_t Usable1, uint32_t Rotation, uint32_t *Ports)
{
  uint32_t Mask = 0u;

  if (Ports != NULL) {
    *Ports = 0u;
  }
  if (Source >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_CSHAPE_REJ_SOURCE;
  }
  if (Feed0 == Source) {
    Mask |= 0x1u;
  }
  if (Feed1 == Source) {
    Mask |= 0x2u;
  }
  if (Mask == 0u && Feed2 != Source) {
    return RKG_DISP_CSHAPE_REJ_SOURCE;
  }
  if (Ports != NULL) {
    *Ports = Mask;
  }
  if (Feed2 == Source || ((Mask & 0x1u) != 0u && Usable0 == 0u) || ((Mask & 0x2u) != 0u && Usable1 == 0u)) {
    return RKG_DISP_CSHAPE_REJ_UNBOUND;
  }
  if (Rotation != 0u && Rotation != 1u) {
    return RKG_DISP_CSHAPE_REJ_ROTATION;
  }
  return RKG_DISP_CSHAPE_OK;
}

// 新形状写进哪个槽：槽 1～3 里两个源都没在用的第一个。Slot0、Slot1 是两个源现在各占的槽（0 = 这个源还没有形状）。
// 两个源至多占两个槽，三个槽里总有一个空着；写的是哪个源都一样——它自己的旧槽在换过扫描地址之前还在被扫。
uint32_t
RkgDispCalcCursorFreeSlot (uint32_t Slot0, uint32_t Slot1)
{
  uint32_t S;

  for (S = RKG_DISP_CURSOR_SLOT_A; S < RKG_DISP_CURSOR_SLOTS; S++) {
    if (S != Slot0 && S != Slot1) {
      return S;
    }
  }
  return RKG_DISP_CURSOR_SLOT_A;                // 走不到：两个值至多排除两个槽
}

// 上面几个函数结果的固定英文说明（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcCursorShapeName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_CSHAPE_OK:
      return "ok";
    case RKG_DISP_CSHAPE_REJ_FLAGS:
      return "flags are not exactly one of monochrome / color / masked color";
    case RKG_DISP_CSHAPE_REJ_SIZE:
      return "width or height is 0 or above 64";
    case RKG_DISP_CSHAPE_REJ_PITCH:
      return "pitch is shorter than one row";
    case RKG_DISP_CSHAPE_REJ_PIXELS:
      return "no pixel pointer";
    case RKG_DISP_CSHAPE_REJ_XOR:
      return "pixels that invert the screen (xor) cannot be blended as argb";
    case RKG_DISP_CSHAPE_REJ_UNBOUND:
      return "a target the source is shown on has no usable cursor layer (the dp target, target 2, never has one)";
    case RKG_DISP_CSHAPE_REJ_SOURCE:
      return "the source is not shown on any port";
    case RKG_DISP_CSHAPE_REJ_ROTATION:
      return "the source is rotated, the cursor layer does not rotate";
    default:
      return "unknown";
  }
}

// 一个口的光标窗口"该不该开"：按固定顺序回第一条不成立的（RKG_DISP_CWIN_*），SourceOk 与 Rotated 是
// RkgDispCalcCursorPorts 的结果拆开的两个字段（SourceOk 只看源与口的核对，回 REJ_SOURCE 或 REJ_UNBOUND 才算不成立），
// 源核对排在 Rotated 之前，两者都不成立时报源的那条。全满足返回 RKG_DISP_CWIN_OK。
// 一个口的光标窗口"该不该开"的判定：本口的光标图层绑着、为本口提供画面的源装了形状、为本口提供画面的源号有效、系统最近一次对这个源
// 说可见、这个源接的每个目标都有可用的光标图层（接着目标 2 时不成立）、源不旋转、图有一部分在屏内，全满足回
// RKG_DISP_CWIN_OK，否则按这里固定的顺序回第一条不成立的（顺序即取值行与"窗口开着被关"日志里报的原因）。源核对排在旋转之前：两者同时不成立时报源的
// 那条，Rotated 只在源核对过后才看。SourceOk 与 Rotated 由调用方从 RkgDispCalcCursorPorts 的结果拆出（回 REJ_SOURCE
// 或 REJ_UNBOUND 才算源不成立，REJ_ROTATION 时源仍算成立）。
uint32_t
RkgDispCalcCursorGate (uint32_t Bound, uint32_t ShapeOk, uint32_t SrcValid, uint32_t ReqVisible,
                       uint32_t SourceOk, uint32_t Rotated, uint32_t PlaceOk)
{
  if (Bound == 0u) {
    return RKG_DISP_CWIN_UNBOUND;
  }
  if (ShapeOk == 0u) {
    return RKG_DISP_CWIN_NOSHAPE;
  }
  if (SrcValid == 0u) {
    return RKG_DISP_CWIN_INVSRC;
  }
  if (ReqVisible == 0u) {
    return RKG_DISP_CWIN_HIDDEN;
  }
  if (SourceOk == 0u) {
    return RKG_DISP_CWIN_NOPORT;
  }
  if (Rotated != 0u) {
    return RKG_DISP_CWIN_ROTATED;
  }
  if (PlaceOk == 0u) {
    return RKG_DISP_CWIN_OFFSCREEN;
  }
  return RKG_DISP_CWIN_OK;
}

// 上面各判定结果的固定英文说明（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcCursorWinName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_CWIN_OK:
      return "ok";
    case RKG_DISP_CWIN_UNBOUND:
      return "the cursor layer is not bound";
    case RKG_DISP_CWIN_NOSHAPE:
      return "no shape installed";
    case RKG_DISP_CWIN_INVSRC:
      return "no source drives this port";
    case RKG_DISP_CWIN_HIDDEN:
      return "the system last said the pointer is hidden";
    case RKG_DISP_CWIN_NOPORT:
      return "a target the source is shown on has no usable cursor layer (the dp target, target 2, never has one)";
    case RKG_DISP_CWIN_ROTATED:
      return "the source is rotated, the cursor layer does not rotate";
    case RKG_DISP_CWIN_OFFSCREEN:
      return "no part of the shape is on screen, or no window fits the desktop scaling";
    default:
      return "unknown";
  }
}

// 整组写回之后光标怎么办（RKG_DISP_CURSOR_AFTER_*）。写回把光标窗口关掉、把光标混合器的 Alpha 写回启动值：
// 换模式失败与 10 秒重写回之后按绑定的同一条路径重绑，Visible（形状已装、位置在屏内）时一并开窗口（OPEN），否则窗口
// 关着（CLOSED）；停止设备先撤回光标再写回，不重绑。Bound 是第一个口的光标图层写回之前绑着，Visible 是 Cursor.Visible，
// Committed 是写回那一笔 CFG_DONE 已自清。
// 没自清时不重绑、记为不可用：端口 0 多半没在出图（10 秒重写回正是这种情形），重绑与随后撤回的几笔提交都不会自清，每笔在持锁时
// 等满 100 ms；重绑的写入还会并进写回那一笔没取走的提交。
uint32_t
RkgDispCalcCursorAfterRestore (uint32_t Kind, uint32_t Bound, uint32_t Visible, uint32_t Committed)
{
  if ((Kind != RKG_DISP_RESTORE_KIND_COMMIT_FAIL && Kind != RKG_DISP_RESTORE_KIND_RETRY) || Bound == 0u) {
    return RKG_DISP_CURSOR_AFTER_NONE;
  }
  if (Committed == 0u) {
    return RKG_DISP_CURSOR_AFTER_DROP;
  }
  return (Visible != 0u) ? RKG_DISP_CURSOR_AFTER_OPEN : RKG_DISP_CURSOR_AFTER_CLOSED;
}

// ---- 显示器关闭时按端口关停与恢复的步骤表 ---------------------------------------------------------------------------
// 取值 RKG_DISP_PWR_* 在 dispout_calc.h。驱动的 RkgDispPortPowerOff / RkgDispPortPowerOn 按这张表逐步做，失败时按 RkgDispCalcPowerFail 处置，
// 所以单测核的就是驱动的顺序。

// PowerSteps：Port、方向（On 非 0 = 恢复）与 Flags 给出步骤表，写进 Out，回步数。已关再关、已开再开返回 0（一笔不写）；
//   端口越界、Out 为空或放不下也返回 0，此时 Out 不动。PowerFail：恢复或关停的某一步失败后怎么办（RKG_DISP_PWR_FAIL_*）。
// PowerStepName：步骤码的英文名，日志用；不认识的返回 "unknown"。
// PowerPort0Layer：端口 0 恢复时图层的几何：Win（Port0Win）知道就取它；不知道时取生效模式的有效区，行距取 AppliedPitch，
//   为 0 时取 RkgDispCalcPrimaryPitch(宽)（目标 0 报的行距就是它）。返回 1 = 三个出参可用；模式无效返回 0、出参清 0。
// 四个都是纯函数，任意 IRQL。
// 步骤表。两个口的关停都以置 avmute 开头：BSP 在关 PHY 之前写 PKTSCHED_PKT_CONTROL0 = 1、置 GCP_TX_EN，再等 50 ms，
// 让显示器先收到"静音"的 GCP 再失去信号 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:3234-3238、4103-4105]。
// 其余只用开发板上验证过的序列：
//   端口 1 关停 = 置 avmute → 关链路 → 拔线撤回的硬件四步（RkgDispModeOffLocked 也按这张表走），恢复 = 插回点亮 + Commit 绑图层的那条路。
//   端口 0 关停 = 核对 → 置 avmute → 关链路 → 关桌面窗口 → VP2 进待机并等 DSP_HOLD_VALID → PHY0 复位置位：与换模式同一个"先停止出图、
//   再动像素时钟"的顺序，停用 CRTC 之前先停用其上的平面 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1011-1050
//   的 vop2_crtc_atomic_disable]。唤醒时换模式第 6 步重新记窗口描述，翻页按它重开窗口。
//   端口 0 恢复 = 核对 → 点亮（先试生效模式，失败按 1080p60 回落，仍失败停下关输出并报断开）→ 扫描地址；
//     上电路径不在运行中按快照写回固件时序。
// 端口 0 关停先核对：停止设备时仍需按快照时钟重走 PHY0，核对不过就一笔不写。端口 1 的关停各步自己可重复调，不用核对。
// 链路的关与恢复：
//   * 两个口关停都在置 avmute 之后关链路（关扰码、清显示器的 SCDC），排在关图层与停 VP 之前。撤回 VP1 或让 VP2 进待机
//     会关掉控制器的 ipi 与 vidqp 两路时钟（开发板实测 cmu_status 0x25a，off 位 0x0a），之后时钟守卫不放行，扰码关不掉。
//     Linux 也是先关桥（关扰码）再停 CRTC。
//   * 端口 1 恢复时 VP1 仍由本驱动点着（F_LIT：恢复路径只把状态记成关着、没走关停）就先走完整的关停表再核对：
//     不撤回，核对会把本驱动自己置的 hdmi1 使能位读成"固件在用 hdmi1"，点亮也会因 VP1 已点亮被拒
uint32_t
RkgDispCalcPowerSteps (uint32_t Port, uint32_t On, uint32_t Flags, uint32_t *Out, uint32_t Max)
{
  static const uint32_t P0Off[] = { RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF,
                                    RKG_DISP_PWR_STEP_LAYER_OFF, RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF };
  static const uint32_t P0On[] = { RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_PROGRAM, RKG_DISP_PWR_STEP_SCAN };
  static const uint32_t P1Off[] = { RKG_DISP_PWR_STEP_AVMUTE_ON, RKG_DISP_PWR_STEP_LINK_OFF, RKG_DISP_PWR_STEP_LAYER_OFF,
                                    RKG_DISP_PWR_STEP_VP_OFF, RKG_DISP_PWR_STEP_PHY_OFF, RKG_DISP_PWR_STEP_TXON_OFF };
  static const uint32_t P1On[] = { RKG_DISP_PWR_STEP_CHECK, RKG_DISP_PWR_STEP_PROGRAM, RKG_DISP_PWR_STEP_LAYER_ON,
                                   RKG_DISP_PWR_STEP_SCAN };
  const uint32_t *T;
  uint32_t        N;
  uint32_t        Pre = 0u;                       // 恢复表前面先走的关停步数（只有 F_LIT 的端口 1 恢复非 0）
  uint32_t        I;

  if (Out == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return 0u;
  }
  // 已关再关、已开再开：一步都没有，调用方一笔不写。
  if ((On != 0u) != ((Flags & RKG_DISP_PWR_F_OFF) != 0u)) {
    return 0u;
  }
  if (Port == RKG_DISP_PORT0) {
    if (On == 0u) {
      T = P0Off;
      N = (uint32_t)(sizeof(P0Off) / sizeof(P0Off[0]));
    } else {
      T = P0On;
      N = (uint32_t)(sizeof(P0On) / sizeof(P0On[0]));
    }
  } else if (On == 0u) {
    T = P1Off;
    N = (uint32_t)(sizeof(P1Off) / sizeof(P1Off[0]));
  } else {
    T = P1On;
    N = (uint32_t)(sizeof(P1On) / sizeof(P1On[0]));
  }
  if (Port == RKG_DISP_PORT1 && On != 0u && (Flags & RKG_DISP_PWR_F_LIT) != 0u) {
    Pre = (uint32_t)(sizeof(P1Off) / sizeof(P1Off[0]));
  }
  if (Pre + N > Max) {
    return 0u;
  }
  for (I = 0; I < Pre; I++) {
    Out[I] = P1Off[I];
  }
  for (I = 0; I < N; I++) {
    Out[Pre + I] = T[I];
  }
  return Pre + N;
}

// 关停结束时口记不记成关着。Failed = 本次关停有步骤失败；VpOffDone = 停止出图（RKG_DISP_PWR_STEP_VP_OFF）那一步
// 回了 RKG_DISP_PWR_RES_OK。停止出图做成之后口不再扫描，后面一步失败也记成关着：IOMMU 交还据此判"不在扫描"，
// 下一次唤醒按关着的口重新点亮；这一步没做成时口可能仍在扫光圈地址，记成开着。
uint32_t
RkgDispCalcPowerOffAfter (uint32_t Failed, uint32_t VpOffDone)
{
  if (Failed == 0u || VpOffDone != 0u) {
    return 1u;
  }
  return 0u;
}

// 某一步失败之后怎么办。两个口恢复失败采用同一规则：
//   端口 0：核对、点亮（含 1080p60 回落均失败）与 PHY 复位失败时停下（关停失败端口仍然出图；恢复点亮失败按关输出收口、
//     置 Tgt[0].Connected = 0 并由调用方报断开，不在运行中写回固件快照）；扫描地址失败只记下，接着做。
//   端口 1：核对与点亮失败时停下，驱动按关输出收口、报断开（同插回与换模式两次失败的口径）；绑图层与扫描地址
//     失败只记下。关停的六步没有失败（各自可重复调、失败时自己记日志）。
uint32_t
RkgDispCalcPowerFail (uint32_t Port, uint32_t Step)
{
  if (Port == RKG_DISP_PORT0) {
    switch (Step) {
      case RKG_DISP_PWR_STEP_SCAN:
        return RKG_DISP_PWR_FAIL_NEXT;
      default:
        return RKG_DISP_PWR_FAIL_STOP;
    }
  }
  if (Port == RKG_DISP_PORT1) {
    switch (Step) {
      case RKG_DISP_PWR_STEP_LAYER_ON:
      case RKG_DISP_PWR_STEP_SCAN:
        return RKG_DISP_PWR_FAIL_NEXT;
      default:
        return RKG_DISP_PWR_FAIL_STOP;
    }
  }
  return RKG_DISP_PWR_FAIL_STOP;
}

const char *
RkgDispCalcPowerStepName (uint32_t Step)
{
  switch (Step) {
    case RKG_DISP_PWR_STEP_CHECK:
      return "check";
    case RKG_DISP_PWR_STEP_LAYER_OFF:
      return "layer off";
    case RKG_DISP_PWR_STEP_VP_OFF:
      return "vp off";
    case RKG_DISP_PWR_STEP_PHY_OFF:
      return "phy off";
    case RKG_DISP_PWR_STEP_TXON_OFF:
      return "tx_on off";
    case RKG_DISP_PWR_STEP_PROGRAM:
      return "program";
    case RKG_DISP_PWR_STEP_LAYER_ON:
      return "layer on";
    case RKG_DISP_PWR_STEP_SCAN:
      return "scan";
    case RKG_DISP_PWR_STEP_LINK_OFF:
      return "link off";
    case RKG_DISP_PWR_STEP_AVMUTE_ON:
      return "avmute on";
    default:
      return "unknown";
  }
}

// 端口 0 恢复时图层的几何。关停不动 ESMART2，Port0Win 就是关停前的窗口，按它重写，第 6 步选地址时新旧窗口相同、
// 接着扫关停前的缓冲。Port0Win 不知道时按生效模式算；行距取记下的（即提交的源模式行距），没有就取系统给
// 这一宽度分配主表面的行距（RkgDispCalcPrimaryPitch）。
uint32_t
RkgDispCalcPowerPort0Layer (uint64_t Win, const RKG_DISP_EDID_MODE *Applied, uint32_t AppliedPitch, uint32_t *Width,
                            uint32_t *Height, uint32_t *Pitch)
{
  uint32_t W = 0u;
  uint32_t H = 0u;
  uint32_t P = 0u;

  if (Width == NULL || Height == NULL || Pitch == NULL) {
    return 0u;
  }
  if (RkgDispCalcPort0WinUnpack(Win, &W, &H, &P) == 0u && Applied != NULL) {
    W = Applied->HDisplay;
    H = Applied->VDisplay;
    P = (AppliedPitch != 0u) ? AppliedPitch : RkgDispCalcPrimaryPitch(W);
    if (RkgDispCalcPort0WinPack(W, H, P) == 0u) {
      W = 0u;
      H = 0u;
      P = 0u;
    }
  }
  *Width = W;
  *Height = H;
  *Pitch = P;
  return (W != 0u) ? 1u : 0u;
}

// ---- 混合器编号 -----------------------------------------------------------------------------------------------------
// 放在文件末尾，理由同显示器关闭的步骤表一节。Mixer：按 OVL_PORT_SEL 的 port mux 与 OVL_LAYER_SEL 算 VP 号 Vp 上 LayerSelId 那个窗口
// 用哪个混合器（起始号 = 编号更小的 VP 占用的槽数之和，再加槽位 zpos 减 1）；返回 RKG_DISP_MIXER_*（0 = Out 填好，其余 Out 不写）。
// MixerName 给结果的英文说明。两者都是纯函数，任意 IRQL。
// 本节放在文件末尾：前面各节的行号被模块文档引用。8 个槽共用 7 个混合器、按槽号统一编号：混合器 k 把槽 k + 1 叠到下面的
// 结果上，VP 的输出取在本 VP 最后一个槽（port mux）之后，所以 bg_ovl_dly 按"7 − port mux"个混合器补延迟
// [参考: edk2-rockchip Vop2Dxe.c:927-949；Vop2Regs.h:157-164]。窗口用的混合器 = 本 VP 的起始号（编号更小的 VP 占用的
// 槽数之和）+ 本 VP 内的槽位 − 1。Linux（Armbian）会话的转储：0x75643120 / 0xE4E47531 下 VP0、VP1 各占两个槽，两个光标
// ESMART0（槽 1）、ESMART1（槽 3）按这条规则落在混合器 0（0x650）与 2（0x670），两处都有值，3～6 都是 0
// 0x660（VP1 首槽的位置）也有值，当时的状态推不出它，来由未确认。
// 位置按槽号算，不是"开着的窗口里排第几"：槽里放着没开的窗口时照样占一个混合器。纯函数，不访问硬件。
uint32_t
RkgDispCalcMixer (uint32_t PortSel, uint32_t LayerSel, uint32_t Vp, uint32_t LayerSelId, RKG_DISP_MIXER *Out)
{
  uint32_t Start = 0u;
  uint32_t Mux = 0u;
  uint32_t S;

  if (Out == NULL || Vp >= RKG_DISP_MIX_VP_COUNT) {
    return RKG_DISP_MIXER_REJ_PARAM;
  }
  // 槽区间与层序计划同一个函数（RkgDispCalcVpSlots）；本 VP 没有层或编码不符时没有混合器。
  if (RkgDispCalcVpSlots(PortSel, Vp, &Start, &Mux) != 1u) {
    return RKG_DISP_MIXER_REJ_MUX;
  }
  for (S = Start; S <= Mux; S++) {
    if (((LayerSel >> RKG_DISP_VOP2_OVL_LAYER_SLOT_SHIFT(S)) & RKG_DISP_VOP2_OVL_LAYER_SLOT_MASK) == LayerSelId) {
      break;
    }
  }
  if (S > Mux) {
    return RKG_DISP_MIXER_REJ_SLOT;
  }
  if (S == Start) {
    return RKG_DISP_MIXER_REJ_BOTTOM;
  }
  Out->Slot = S;
  Out->StartMixer = Start;
  Out->Zpos = S - Start;
  Out->Mixer = Start + (S - Start) - 1u;
  Out->AlphaOff = RKG_DISP_MIX_ALPHA_BASE + Out->Mixer * RKG_DISP_MIX_ALPHA_STEP;
  return RKG_DISP_MIXER_OK;
}

// 上面结果的固定英文说明（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcMixerName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_MIXER_OK:
      return "ok";
    case RKG_DISP_MIXER_REJ_PARAM:
      return "bad parameter";
    case RKG_DISP_MIXER_REJ_MUX:
      return "port mux values out of order or past slot 7, or the vp has no slot";
    case RKG_DISP_MIXER_REJ_SLOT:
      return "the window is not in the vp's slot range";
    case RKG_DISP_MIXER_REJ_BOTTOM:
      return "the window is the lowest layer of the vp (zpos 0, no mixer)";
    default:
      return "unknown";
  }
}

// ---- 显示器关闭期间的事件表与第一个口的开关门槛 ---------------------------------------------------------------------
// 取值 RKG_DISP_PWR_EV_* / RKG_DISP_PWR_ACT_* 在 dispout_calc.h。每个事件在"本口关着"时怎么做由 RkgDispCalcPowerEvent 一格一格给出，
// 驱动按返回值执行，所以单测核的就是驱动在各事件上的行为。

// PowerPort0Gate：Port0PowerOff 与 FirstPortModeset 都为非 0 时返回 1（第一个口跟着显示器关），其余三种组合返回 0。
// PowerGateName：门槛为 0 的英文原因；为 1 时给一句状态说明。日志用。
// PowerEvent：关闭期间某事件该怎么做（RKG_DISP_PWR_ACT_*）。不认识的事件码回 NORMAL。
// PowerEventName / PowerActionName：事件与处置的英文名，日志用。
// 四个都是纯函数，任意 IRQL。
// 第一个口要不要跟着显示器关：Port0PowerOff 与 FirstPortModeset 都为非 0 才参与。Port0PowerOff = 1 而
// FirstPortModeset = 0 时第一个口归固件管（换模式与快照都没做过），本模块不动它。
uint32_t
RkgDispCalcPowerPort0Gate (uint32_t Port0PowerOff, uint32_t FirstPortModeset)
{
  return ((Port0PowerOff != 0u) && (FirstPortModeset != 0u)) ? 1u : 0u;
}

// 门槛为 0 的原因（英文，写日志用）。四种组合里只有两个非 0 的取值有原因："开关没开"与"开关被忽略"。
const char *
RkgDispCalcPowerGateName (uint32_t Port0PowerOff, uint32_t FirstPortModeset)
{
  if (Port0PowerOff == 0u) {
    return "Port0PowerOff is 0: the first port keeps its output";
  }
  if (FirstPortModeset == 0u) {
    return "FirstPortModeset is 0: Port0PowerOff is ignored, the first port keeps the firmware timing";
  }
  return "port 0 stops with the display";
}

// 关闭期间各事件怎么做。Port 是本事件涉及的口（0 或 1；停止设备传 RKG_DISP_PWR_EV_ANY_PORT，两个口一起看）。
// 规则：
//   翻页、Commit：本口关着就只记记录（地址、模式），一笔不写、也不拒绝，恢复时按记下的做。
//   拔掉：仍然报告断开、放缓冲（与关着无关）。
//   10 秒重写回：第一个口关着时取消、不重设（线程到点会写回快照，把第一个口重新点亮）。
//   停止设备：仍然走停止序列；关着的口的撤回步骤自己可重复调，是空操作。
//   光标：本口关着时跳过本口光标窗口的寄存器写入（CFG_DONE 不自清，会等满轮询预算），恢复时按当前形状与位置补写。
// 不认识的事件码按"仍然"处理，免得一个笔误让硬件动作全部停掉。
uint32_t
RkgDispCalcPowerEvent (uint32_t Event, uint32_t Port, uint32_t Port0Off, uint32_t Port1Off)
{
  uint32_t Off;

  switch (Event) {
    case RKG_DISP_PWR_EV_FLIP:
    case RKG_DISP_PWR_EV_COMMIT:
      if (Port >= RKG_DISP_PORT_COUNT) {
        return RKG_DISP_PWR_ACT_NORMAL;
      }
      Off = (Port == RKG_DISP_PORT0) ? Port0Off : Port1Off;
      return (Off != 0u) ? RKG_DISP_PWR_ACT_RECORD : RKG_DISP_PWR_ACT_NORMAL;
    case RKG_DISP_PWR_EV_HPD_OUT:
      return RKG_DISP_PWR_ACT_NORMAL;
    case RKG_DISP_PWR_EV_RETRY:
      return (Port0Off != 0u) ? RKG_DISP_PWR_ACT_CANCEL : RKG_DISP_PWR_ACT_NORMAL;
    case RKG_DISP_PWR_EV_CURSOR:
      if (Port >= RKG_DISP_PORT_COUNT) {
        return RKG_DISP_PWR_ACT_NORMAL;
      }
      Off = (Port == RKG_DISP_PORT0) ? Port0Off : Port1Off;
      return (Off != 0u) ? RKG_DISP_PWR_ACT_SKIP : RKG_DISP_PWR_ACT_NORMAL;
    case RKG_DISP_PWR_EV_STOP:
      return RKG_DISP_PWR_ACT_NORMAL;
    default:
      return RKG_DISP_PWR_ACT_NORMAL;
  }
}

// 多平面翻页的叠加层是否直接记成已生效（不写寄存器）：口越界、口关着或源不可见时返回 1。
// 一笔多平面翻页的叠加层是不是不写寄存器、编号直接记成已生效：为这个源提供画面的口找不到（Port 越界）、口关着（显示器关停，
// RkgDispCalcPowerEvent 的翻页事件回只记录）、源不可见（Hidden 非 0）三种之一就是。这三种都没有窗口笔写进硬件，
// 也就没有帧起点可等；完成由还在出帧的口代报或下一个垂直同步报。翻页本体、只换叠加平面那一路与关掉的层的记账共用它。
uint32_t
RkgDispCalcMpoRecordDirect (uint32_t Port, uint32_t Port0Off, uint32_t Port1Off, uint32_t Hidden)
{
  if (Port >= RKG_DISP_PORT_COUNT || Hidden != 0u) {
    return 1u;
  }
  return (RkgDispCalcPowerEvent(RKG_DISP_PWR_EV_FLIP, Port, Port0Off, Port1Off) == RKG_DISP_PWR_ACT_RECORD) ? 1u : 0u;
}

// 事件的英文名（日志用）。不认识的返回 "unknown"。
const char *
RkgDispCalcPowerEventName (uint32_t Event)
{
  switch (Event) {
    case RKG_DISP_PWR_EV_FLIP:
      return "flip";
    case RKG_DISP_PWR_EV_HPD_OUT:
      return "hpd out";
    case RKG_DISP_PWR_EV_COMMIT:
      return "commit";
    case RKG_DISP_PWR_EV_RETRY:
      return "retry timer";
    case RKG_DISP_PWR_EV_STOP:
      return "stop device";
    case RKG_DISP_PWR_EV_CURSOR:
      return "cursor";
    default:
      return "unknown";
  }
}

// 处置的英文名（日志用）。
const char *
RkgDispCalcPowerActionName (uint32_t Action)
{
  switch (Action) {
    case RKG_DISP_PWR_ACT_NORMAL:
      return "normal";
    case RKG_DISP_PWR_ACT_RECORD:
      return "recorded only";
    case RKG_DISP_PWR_ACT_SKIP:
      return "skipped";
    case RKG_DISP_PWR_ACT_CANCEL:
      return "cancelled";
    default:
      return "unknown";
  }
}

// 时序提交只记录、不写寄存器时的原因（纯函数）：ResumeRetry（PortResumeRetry[口]）非 0 回
// RKG_DISP_COMMIT_RECORD_RESUME_RETRY，否则回 _DISPLAY_OFF；WhyName 给日志用的英文名。
// 时序提交只记录、不写寄存器时的原因。PortPowerOff 非 0 有两种来历：系统关了显示器；或恢复接管重做这个口失败，
// 把它记回关着并置 PortResumeRetry，等子设备 D0 重试。两种都只记录，日志要写出是哪一种：后一种显示器并没有关。
// ResumeRetry 是 PortResumeRetry[口]。纯函数，任意 IRQL。
uint32_t
RkgDispCalcCommitRecordWhy (uint32_t ResumeRetry)
{
  return (ResumeRetry != 0u) ? RKG_DISP_COMMIT_RECORD_RESUME_RETRY : RKG_DISP_COMMIT_RECORD_DISPLAY_OFF;
}

// 上面原因码的英文名（日志用）。不认识的返回 "unknown"。
const char *
RkgDispCalcCommitRecordWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_COMMIT_RECORD_DISPLAY_OFF:
      return "the display is off";
    case RKG_DISP_COMMIT_RECORD_RESUME_RETRY:
      return "the port is held off after a failed resume redo and waits for the retry at the next child D0";
    default:
      return "unknown";
  }
}

// 目标 2 的 commit 是不是只记录、不写硬件。目标 2 没有 HDMI 口那种 PortPowerOff 位；它是否该熄屏由两类请求事实判定：
// SetTimings 最近一次收下的 Active（TimingActive）与子设备电源态（Tgt[2].PowerState）。D1/D2/D3 都按显示器关闭，
// 与 dispout_child.c 的电源请求方向一致。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDpCommitRecordOnly (uint32_t TimingActive, uint32_t ChildPowerState)
{
  if (TimingActive == 0u) {
    return 1u;
  }
  return (ChildPowerState >= RKG_DISP_DEVPOWER_D1 && ChildPowerState <= RKG_DISP_DEVPOWER_D3) ? 1u : 0u;
}

// 目标 2 的电源开启请求能不能真的恢复硬件。除连接态与已记录模式外，还必须仍处在"该点亮"的电源语义里：子设备
// 没有明确进入 D1/D2/D3（Unspecified 与 D0 都按可恢复），最近一次收下的 SetTimings Active 也是开。复位之后的
// 重放与显示器唤醒共用同一条恢复路径；这四个字节先在同一把 Disp->Lock 里取样，随后整段恢复由 DpOpLock 串行，
// 因此等待中的 D3/Active 0 请求不会与恢复交错，只会在恢复之后按正常关停路径再关一次。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDpPowerRestoreAllowed (uint32_t Connected, uint32_t ClockKhz, uint32_t ChildPowerState,
                                  uint32_t TimingActive)
{
  return (Connected != 0u && ClockKhz != 0u &&
          (ChildPowerState < RKG_DISP_DEVPOWER_D1 || ChildPowerState > RKG_DISP_DEVPOWER_D3) &&
          TimingActive != 0u) ? 1u : 0u;
}

// 输出色彩空间切换之后这个口能不能现在写硬件（纯函数）：Lit 为 0 返回 RKG_DISP_HDR_SWITCH_NOT_LIT，PowerOff 非 0 回
// _POWER_OFF，否则回 _DONE。调用方是 dispout_mode.c 的 RkgDispModeHdrSwitch。
// 输出色彩空间切换之后这个口能不能现在写硬件（重写 AVI、开或停信息帧）。Lit 非 0 = 这个口有生效的模式（第一个口
// 是 Port0AppliedValid，第二个口是已点亮）；PowerOff 是 PortPowerOff[口]。没点亮时没有 AVI 可重写；显示器关着时
// 第一个口的 PHY0 在复位里、没有像素时钟，第二个口已撤回，都不写——记录留在 Tgt[]，点亮与唤醒的换模式按它带
// 色度并发信息帧。返回 RKG_DISP_HDR_SWITCH_NOT_LIT、_POWER_OFF 或 _DONE（可以写）。纯函数，任意 IRQL。
uint32_t
RkgDispCalcHdrSwitchGate (uint32_t Lit, uint32_t PowerOff)
{
  if (Lit == 0u) {
    return RKG_DISP_HDR_SWITCH_NOT_LIT;
  }
  if (PowerOff != 0u) {
    return RKG_DISP_HDR_SWITCH_POWER_OFF;
  }
  return RKG_DISP_HDR_SWITCH_DONE;
}

// ---- 关着的目标代报时用哪块扫描地址 ---------------------------------------------------------------------------------
// 关闭显示器期间停掉的口没有垂直同步（端口 1 的 VP1 在待机，端口 0 的 VP2 没有像素时钟），但它收到过的翻页仍要
// 报完成，否则系统等不到会超时恢复。代报由还在出帧的那个口的 DPC 做，地址与各层编号都取为这个目标提供画面的那个源已生效的
// 一笔：关着的口上待生效的一笔由中断在写组发布之后整笔搬成已生效（RkgDispCalcFlipConfirmed 的 Needed 为 0 一支），
// 层 0 与叠加层出自同一份记录。地址要与这个源最新的 CommitSeq 同号（换过模式后的旧地址不能拿去报），还要过
// RkgDispCalcScanAddrUsable：不可用就返回 0，调用方跳过这个目标。
uint64_t
RkgDispCalcOffTargetPa (uint64_t ScanPa, int32_t ScanSeq, int32_t CommitSeq)
{
  return (ScanSeq == CommitSeq && RkgDispCalcScanAddrUsable(ScanPa) != 0u) ? ScanPa : 0u;
}

// ---- 显示开关与光标的 AXI 读通道号 ----------------------------------------------------------------------------------
// 显示开关（纯函数，任意 IRQL）。DisplaySwitch 在注册表值存在时归一成 0/1，否则取缺省值。
// 注册表值存在时非 0 记 1，否则取缺省值。两个读取入口共用这一函数，主机单测因此能覆盖驱动实际使用的缺省口径。
uint32_t
RkgDispCalcDisplaySwitch (uint32_t Default, uint32_t FromRegistry, uint32_t Value)
{
  return (FromRegistry != 0u) ? ((Value != 0u) ? 1u : 0u) : ((Default != 0u) ? 1u : 0u);
}

// 保留原值的开关读法（纯函数）：注册表值存在时原样取，否则取缺省值，都不归一。
// 保留原值的开关读法：注册表值存在时原样取，否则取缺省值，都不归一。取值有两档以上、或只认某一个值的开关用它
// （Mpo、DeskCluster、WireFormat、HdrCaps、ScdcGraceMs）。读取入口经 RkgDispCalcSwitchValue 调本函数，主机单测因此
// 覆盖驱动实际使用的口径。
uint32_t
RkgDispCalcRawSwitch (uint32_t Default, uint32_t FromRegistry, uint32_t Value)
{
  return (FromRegistry != 0u) ? Value : Default;
}

// 回退开关 HdmiMaxPixelKhz 的取值（像素时钟口径）。没写或写 0 取缺省；其余夹到
// [RKG_DISP_HDMI_MAX_PIXEL_MIN_KHZ, RKG_DISP_HDMI_MAX_PIXEL_MAX_KHZ]。开关值原样传进 RkgDispCalcLinkPlan 的
// SwitchMaxKhz（那一条比的就是像素时钟），不乘 8 除位深——位深口径的字符率上限由链路上限与 600 MHz 两格管。
// 夹取区间定义在本文件（dispout_calc.c 不包含 dispout.h，那里要 ntddk.h）；上限与源端 600 MHz、
// dispout.h 的缺省 RKG_DISP_DEF_HDMI_MAX_PIXEL_KHZ 同值，下限是 TMDS 点时钟的下限。
#define RKG_DISP_HDMI_MAX_PIXEL_MIN_KHZ 25000u   // 回退开关的像素时钟下限（kHz）
#define RKG_DISP_HDMI_MAX_PIXEL_MAX_KHZ 600000u  // 回退开关的像素时钟上限（kHz）= 源端 600 MHz
// 回退开关 HdmiMaxPixelKhz 的取值（纯函数，任意 IRQL）。没写（FromRegistry = 0）或写 0 时取缺省；
// 其余值夹到 [25000, 600000]（区间常量在 dispout_calc.c 的函数上方）。开关是像素时钟口径，
// 原样传进 RkgDispCalcLinkPlan 的 SwitchMaxKhz，不乘 8 除位深。
uint32_t
RkgDispCalcMaxPixelKhz (uint32_t Default, uint32_t FromRegistry, uint32_t Value)
{
  if (FromRegistry == 0u || Value == 0u) {
    return Default;
  }
  if (Value < RKG_DISP_HDMI_MAX_PIXEL_MIN_KHZ) {
    return RKG_DISP_HDMI_MAX_PIXEL_MIN_KHZ;
  }
  if (Value > RKG_DISP_HDMI_MAX_PIXEL_MAX_KHZ) {
    return RKG_DISP_HDMI_MAX_PIXEL_MAX_KHZ;
  }
  return Value;
}

uint32_t
RkgDispCalcSwitchValue (uint32_t Kind, uint32_t Default, uint32_t FromRegistry, uint32_t Value)
{
  switch (Kind) {
    case RKG_DISP_SW_KIND_RAW:
      return RkgDispCalcRawSwitch(Default, FromRegistry, Value);
    case RKG_DISP_SW_KIND_PIXEL_KHZ:
      return RkgDispCalcMaxPixelKhz(Default, FromRegistry, Value);
    default:
      return RkgDispCalcDisplaySwitch(Default, FromRegistry, Value);
  }
}

// ---- 输出位深的策略（旧入口的 RGB 10 位） ----------------------------------------------------------------------------
// 按厂商驱动的模式能力判 RGB 10 位 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:3233-3236、
// 3284、3300-3302]：显示器声明 DC_30BIT（RGB 4:4:4 的 30 位深色），且 10 位字符率 = 像素时钟 × 10 / 8 不超过
// min(这台显示器的链路上限, 源端 600 MHz)。链路上限取 EDID 算出的 LinkMaxKhz（HDMI 1.4 VSDB 与论坛块的最大 TMDS
// 字符率合成的那一个），没有 EDID 能力（Info 为空或 LinkMaxKhz 为 0）时按 340 MHz。另要开关 DeepColor 非 0。
// *RateKhz 给这一位深交给 PHY 的码率（字符率 × 10）。纯函数，任意 IRQL。
#define RKG_DISP_DEEP_BITS_8             8u
#define RKG_DISP_DEEP_BITS_10            10u
// 源端字符率上限（kHz）：PHY 的 TMDS 上限，与 RKG_DISP_EDID_SOURCE_MAX_KHZ 同值。
#define RKG_DISP_WIRE_SRC_MAX_KHZ        600000u

// 这台显示器在 10 位上能收的字符率上限：min(链路上限, 源端 600 MHz)；没有链路上限时按 340 MHz。
static uint32_t
RkgDispCalcWireSinkMax (const RKG_DISP_EDID_INFO *Info)
{
  uint32_t Max = (Info != NULL && Info->LinkMaxKhz != 0u) ? Info->LinkMaxKhz : RKG_DISP_EDID_LINK_DEFAULT_KHZ;

  return (Max < RKG_DISP_WIRE_SRC_MAX_KHZ) ? Max : RKG_DISP_WIRE_SRC_MAX_KHZ;
}

uint32_t
RkgDispCalcDeepColor (uint32_t DeepColor, uint32_t Port, const RKG_DISP_EDID_INFO *Info,
                      uint32_t PixelKhz, uint32_t *BitsPerColor, uint32_t *RateKhz)
{
  uint32_t Bits = RKG_DISP_DEEP_BITS_8;
  uint32_t Why;

  if (Port >= RKG_DISP_PORT_COUNT) {
    Why = RKG_DISP_DEEP_BAD_PORT;
  } else if (DeepColor == 0u) {
    Why = RKG_DISP_DEEP_SWITCH_OFF;
  } else if (Info == NULL || Info->VsdbDc30Bit == 0u) {
    Why = RKG_DISP_DEEP_NO_SINK;
  } else if (RkgDispCalcWireCharKhz(PixelKhz, RKG_DISP_DEEP_BITS_10, RKG_DISP_WIRE_RGB) > RkgDispCalcWireSinkMax(Info)) {
    Why = RKG_DISP_DEEP_OVER_SINK;
  } else {
    Why = RKG_DISP_DEEP_IS_10;
    Bits = RKG_DISP_DEEP_BITS_10;
  }
  if (RateKhz != NULL) {
    *RateKhz = RkgDispCalcWirePhyRateKhz(PixelKhz, Bits, RKG_DISP_WIRE_RGB);
  }
  if (BitsPerColor != NULL) {
    *BitsPerColor = Bits;
  }
  return Why;
}

// 线路位深的唯一来源：线路格式记录有效（SetTimingValid 非 0，新接口）时取系统选定的 SetTimingBits（8/10/12，其余按 8）；
// 否则取位深策略 PolicyBits，策略给 10 位而锁相环对 10 位码率没有参数（Pll10Ok 为 0）时回 8。纯函数，任意 IRQL。
// 线路位深的唯一来源（点亮、换模式、模式可用性判定与诊断都按它）：
//   * 经新接口（SetTimingsFromVidPn）提交、线路格式记录有效时（SetTimingValid 非 0）取系统选定的位深 SetTimingBits，
//     所有编码都一样：系统在 SelectedWireFormat 里只置一位作为选定的编码与位深 [SDK: shared/d3dkmdt.h D3DKMDT_WIRE_FORMAT_AND_PREFERENCE]，厂商按
//     所选总线格式取位深 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2659-2661]。记录不是 8、
//     10、12 时按 8。
//   * 旧入口（没有线路格式记录，只出 RGB）取位深策略 PolicyBits（RkgDispCalcDeepColor）；策略给 10 位而锁相环表对 10 位
//     码率没有参数（Pll10Ok 为 0）时回 8 位，免得点亮到一半才失败。
// 纯函数，任意 IRQL。
uint32_t
RkgDispCalcWireBits (uint32_t SetTimingValid, uint32_t SetTimingBits, uint32_t PolicyBits, uint32_t Pll10Ok)
{
  if (SetTimingValid != 0u) {
    return (SetTimingBits == 8u || SetTimingBits == 10u || SetTimingBits == 12u) ? SetTimingBits : 8u;
  }
  if (PolicyBits == RKG_DISP_DEEP_BITS_10 && Pll10Ok != 0u) {
    return RKG_DISP_DEEP_BITS_10;
  }
  return RKG_DISP_DEEP_BITS_8;
}

// 原因码 → 固定英文名（日志用，不分配内存）；不认识的码返回 "unknown"。
// 原因码 → 固定英文名（日志用）。点亮、换模式与诊断各行都印这一个名字，同一个原因查日志只对一种写法。
const char *
RkgDispCalcDeepColorWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_DEEP_IS_10:      return "10 bit";
    case RKG_DISP_DEEP_SWITCH_OFF: return "the DeepColor switch is 0";
    case RKG_DISP_DEEP_NO_SINK:    return "the monitor does not declare dc_30bit";
    case RKG_DISP_DEEP_OVER_SINK:  return "the 10-bit char rate exceeds min(the monitor's link maximum, 600 mhz)";
    case RKG_DISP_DEEP_BAD_PORT:   return "the port number is outside the port table";
    default:                       return "unknown";
  }
}

// ---- 0xE03 的连接掩码与序号 -----------------------------------------------------------------------------------------
// 0xE03 的连接掩码与序号（纯函数，任意 IRQL）。ConnMask 把端口 0 的 HPD、Tgt[1].Connected 与 Tgt[2].Connected
// 合成掩码（位号 = 目标号：bit0、bit1 两个 HDMI 口，bit2 Type-C 的 DP 输出），只留 PortMask 里的目标，再去掉
// ForceMask 置位的目标。ConnStep 是序号的一步：共享状态低 32 位掩码、高 32 位序号；掩码变了返回 1
// 并给出序号 + 1 的新状态，调用方据此做比较交换。ConnSeqOf 取状态里的序号。
// 0xE03 报的掩码只看有没有接显示器，与口在不在拓扑里、有没有出图无关。三个目标都要算：虚拟显示器只在掩码为 0 时
// 报告，漏掉 DP 时只接 DP 显示器的开发板会多出一台虚拟显示器。PortMask 外的目标没有人跟踪连接态
// （Hdmi1Port = 0 时不起热插拔线程），一律报未连接。HpdForceMask 置位的目标报未连接，只用于不拔线测试。
uint32_t
RkgDispCalcConnMask (uint32_t PortMask, uint32_t Port0Hpd, uint32_t Port1Connected, uint32_t DpConnected,
                     uint32_t ForceMask)
{
  uint32_t Raw = 0u;

  if (Port0Hpd != 0u) {
    Raw |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  }
  if (Port1Connected != 0u) {
    Raw |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  }
  if (DpConnected != 0u) {
    Raw |= RKG_DISP_TGT_BIT_DP;
  }
  return Raw & PortMask & ~ForceMask;
}

// 共享状态是一个 64 位量：低 32 位是上次报出的掩码，高 32 位是序号。掩码与序号放在一起，才能用一次比较交换
// 同时改两者：两个进程同时查到同一个新掩码时，只有一个比较交换成功，另一个读回新状态后发现掩码已相同，不再加 1。
// 返回 1 = 掩码变了，*Next 是新掩码与序号 + 1，调用方拿 Cur 作比较值做比较交换，失败时用读回的值再调一次；
// 返回 0 = 掩码没变或 Next 为空，*Next = Cur（Next 不为空时）。序号到 0xFFFFFFFF 后回到 0。
uint32_t
RkgDispCalcConnStep (uint64_t Cur, uint32_t Mask, uint64_t *Next)
{
  uint32_t Seq = (uint32_t)(Cur >> 32);

  if (Next == NULL) {
    return 0u;
  }
  if ((uint32_t)Cur == Mask) {
    *Next = Cur;
    return 0u;
  }
  *Next = ((uint64_t)(uint32_t)(Seq + 1u) << 32) | (uint64_t)Mask;
  return 1u;
}

// 从共享状态取序号（高 32 位）。
uint32_t
RkgDispCalcConnSeqOf (uint64_t State)
{
  return (uint32_t)(State >> 32);
}

// ---- 呈现 GPU 拷贝的登记核对、参数块与命令行（主机单测 H19，含 10 位色深） ---------------------------------
// 做法：用户态驱动预先编好拷贝模板流（普通、红蓝交换；第 2 版登记另带一段 10 位转换）并登记给交帧用的那个上下文
// （渲染类 Escape 0xC41）；内核每帧交帧时按登记与分配记录往这次 Present 的 DMA 缓冲里写参数块与指令区（开头一条
// REQ_RESOURCE，每个子矩形四条指令），
// 模板流在应用自己的队列上执行。本节只有纯函数，不访问硬件、不分配内存。
// 类型与原因码的正式定义在 dispout.h（带内核头，本文件不包含它）；这里给同一组值。两边各有一组同值断言
// （见本节末尾与 dispout.h 的呈现 GPU 拷贝一节末尾），H19 核的是这里的实现与 hosttest_core.c 的副本。
// 内存序 RGBA 的两个格式取 D3DDDIFORMAT 的值：D3DDDIFMT_A8B8G8R8 = 32、D3DDDIFMT_X8B8G8R8 = 33
// [SDK: shared/d3dukmdt.h D3DDDIFORMAT]。分配记录里存的是 surfdesc.h 换算后的 D3DDDIFORMAT，DXGI_FORMAT_R8G8B8A8_UNORM 与
// _SRGB 都换成 32；87 / 88 是 DXGI_FORMAT_B8G8R8A8_UNORM / B8G8R8X8_UNORM 的值，不会出现在分配记录里。
// dispout_regs.h 只列本驱动扫描输出接受的 21 / 22，所以这两个值定义在这里。
#define RKG_DISP_PBLT_FMT_A8B8G8R8   32u
#define RKG_DISP_PBLT_FMT_X8B8G8R8   33u

// 指令操作码（instr >> 56）与 jobseq.h 的 JS_OP_* 同值；环序言与本节编的是同一套 Mali 指令。
#define RKG_DISP_PBLT_OP_MOV48       1u
#define RKG_DISP_PBLT_OP_MOV32       2u
#define RKG_DISP_PBLT_OP_CALL        32u
#define RKG_DISP_PBLT_OP_REQ_RES     34u          // REQ_RESOURCE；申请的资源见 dispout_calc.h 的 RKG_DISP_PBLT_REQ_RES_MASK
#define RKG_DISP_PBLT_CALL_INSTRS    4u           // MOV48 参数 + MOV48 模板 + MOV32 长度 + CALL
#define RKG_DISP_PBLT_VA_MAX         0xFFFFFFFFFFFFull  // MOV48 的值字段 48 位

// 与 dispout.h 的呈现 GPU 拷贝一节末尾逐条同值：本文件不包含那一个头，两边各断言一遍，任一处单独改错就编不过。
// 子矩形上限这一条在这里只能断言字面值 6；dispout.h 另外断言它等于 RKG_DISP_BLT_OPS_MAX（两个宏都在那一个头里）。
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_OPS_MAX == 6u, "pblt ops max 6");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_OK == 0u && RKG_DISP_PBLT_E_NULL == 1u && RKG_DISP_PBLT_E_MAGIC == 2u,
                      "pblt reason codes 0..2");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_E_OPS == 15u && RKG_DISP_PBLT_E_CALL_REGS == 18u && RKG_DISP_PBLT_E_CONV == 19u,
                      "pblt reason codes 15..19");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_SWAP_NONE == 0x100u && RKG_DISP_PBLT_SWAP_RB == 0x101u &&
                      RKG_DISP_PBLT_SWAP_BAD == 0x102u && RKG_DISP_PBLT_SWAP_CONV == 0x103u,
                      "pblt swap codes start at 0x100");

// 32 位 RGB 的四个格式：21 / 22 在内存里是 B、G、R、A，32 / 33 是 R、G、B、A。
static uint32_t
RkgDispCalcPBltFmtOk (uint32_t Format)
{
  return (Format == RKG_DISP_FMT_A8R8G8B8 || Format == RKG_DISP_FMT_X8R8G8B8 ||
          Format == RKG_DISP_PBLT_FMT_A8B8G8R8 || Format == RKG_DISP_PBLT_FMT_X8B8G8R8) ? 1u : 0u;
}

// 10 位色深的格式：分配记录里是 D3DDDIFMT_A2B10G10R10（31），32 位一个像素、行距与 8 位同口径（宽 × 4）。
static uint32_t
RkgDispCalcPBltFmt10 (uint32_t Format)
{
  return (Format == RKG_PRESENT_BLT_FMT_10BIT) ? 1u : 0u;
}

// 格式的内存序：1 = R、G、B、A（32 / 33），0 = B、G、R、A（21 / 22）。调用前先过 FmtOk（只对 8 位两族有意义）。
static uint32_t
RkgDispCalcPBltFmtRgba (uint32_t Format)
{
  return (Format == RKG_DISP_PBLT_FMT_A8B8G8R8 || Format == RKG_DISP_PBLT_FMT_X8B8G8R8) ? 1u : 0u;
}

// 工作组尺寸：4～1024 且是 4 的倍数。每个调用拷 16 字节（4 个像素），所以一组必须按 4 个像素整分。
static uint32_t
RkgDispCalcPBltGroupOk (uint32_t GroupSize)
{
  if (GroupSize < RKG_PRESENT_BLT_GROUP_MIN || GroupSize > RKG_PRESENT_BLT_GROUP_MAX) {
    return 0u;
  }
  return ((GroupSize & 3u) == 0u) ? 1u : 0u;
}

uint64_t RkgDispCalcPBltConvVa(const RKG_PRESENT_BLT_REG *Reg);   // 定义在本节下方，登记核对要用

// RegCheck：核登记（魔数、版本 1/2、Flags、队列号、工作组尺寸、两段模板流的地址与长度、源格式；
// 第 2 版另核 Reserved 里的转换模板流长度 1～上限）。QueueCount 是交帧上下文里队列的条数。返回 RKG_DISP_PBLT_*（0 = 接受）。
// 核登记：魔数、版本（第 1 或第 2 版）、Flags（保留位必须 0）、队列号（小于交帧上下文的队列数）、工作组尺寸、
// 两段模板流的地址（64 字节对齐、整段在 48 位内）与长度、源格式；第 2 版另核 Reserved 里的转换模板流长度
// （1～上限，0 = 没带转换模板）与派生出的转换流地址整段在 48 位内，且源格式多收 10 位色深的 31。返回 RKG_DISP_PBLT_*（0 = 接受）。覆盖旧登记、清除（长度 0）与随上下文销毁释放
// 都是调用方的事。清除不走本函数（escape 分发层先判），版本接受第 1 版与第 2 版两个常量。
uint32_t
RkgDispCalcPBltRegCheck (const RKG_PRESENT_BLT_REG *Reg, uint32_t QueueCount)
{
  uint32_t V2;

  if (Reg == NULL) {
    return RKG_DISP_PBLT_E_NULL;
  }
  if (Reg->Magic != RKG_PRESENT_BLT_REG_MAGIC) {
    return RKG_DISP_PBLT_E_MAGIC;
  }
  if (Reg->Version != RKG_PRESENT_BLT_REG_VERSION && Reg->Version != RKG_PRESENT_BLT_REG_VERSION_2) {
    return RKG_DISP_PBLT_E_VERSION;
  }
  if (Reg->Flags != 0u) {
    return RKG_DISP_PBLT_E_FLAGS;
  }
  if (Reg->QueueIndex >= QueueCount) {
    return RKG_DISP_PBLT_E_QUEUE;
  }
  if (RkgDispCalcPBltGroupOk(Reg->GroupSize) == 0u) {
    return RKG_DISP_PBLT_E_GROUP;
  }
  if (Reg->TemplateVa == 0ull || Reg->SwapVa == 0ull ||
      Reg->TemplateSize == 0u || Reg->TemplateSize > RKG_PRESENT_BLT_TEMPLATE_MAX ||
      Reg->SwapSize == 0u || Reg->SwapSize > RKG_PRESENT_BLT_TEMPLATE_MAX) {
    return RKG_DISP_PBLT_E_TEMPLATE;
  }
  // 模板流按 64 字节对齐排、整段在 48 位地址之内：转换流地址由交换流地址派生，交换流不对齐时派生出的地址
  // 不是 SwapVa + align64(SwapSize)，GPU 会跳到别处执行。
  if ((Reg->TemplateVa & (RKG_PRESENT_BLT_TEMPLATE_ALIGN - 1u)) != 0ull ||
      (Reg->SwapVa & (RKG_PRESENT_BLT_TEMPLATE_ALIGN - 1u)) != 0ull ||
      Reg->TemplateVa > RKG_DISP_PBLT_VA_MAX - (Reg->TemplateSize - 1u) ||
      Reg->SwapVa > RKG_DISP_PBLT_VA_MAX - (Reg->SwapSize - 1u)) {
    return RKG_DISP_PBLT_E_TEMPLATE;
  }
  V2 = (Reg->Version == RKG_PRESENT_BLT_REG_VERSION_2) ? 1u : 0u;
  if (V2 != 0u && (Reg->Reserved == 0u || Reg->Reserved > RKG_PRESENT_BLT_TEMPLATE_MAX)) {
    return RKG_DISP_PBLT_E_TEMPLATE;    // 第 2 版必须带转换模板流：缺（0）或长度越界都拒
  }
  if (V2 != 0u && RkgDispCalcPBltConvVa(Reg) > RKG_DISP_PBLT_VA_MAX - (Reg->Reserved - 1u)) {
    return RKG_DISP_PBLT_E_TEMPLATE;    // 转换流越过 48 位
  }
  if (RkgDispCalcPBltFmtOk((uint32_t)Reg->SrcFormat) == 0u &&
      (V2 == 0u || RkgDispCalcPBltFmt10((uint32_t)Reg->SrcFormat) == 0u)) {
    return RKG_DISP_PBLT_E_FORMAT;      // 第 1 版只收 8 位两族；10 位源格式只有第 2 版收
  }
  return RKG_DISP_PBLT_OK;
}

// 登记核对的原因码 → 不合格的字段名，与上面 RkgDispCalcPBltRegCheck 的分支一一对应：E_TEMPLATE 同时覆盖两段模板流与
// 第 2 版 Reserved 里的转换模板流长度。
const char *
RkgDispCalcPBltRegField (uint32_t Reason)
{
  switch (Reason) {
  case RKG_DISP_PBLT_E_NULL:     return "(payload)";
  case RKG_DISP_PBLT_E_MAGIC:    return "Magic";
  case RKG_DISP_PBLT_E_VERSION:  return "Version";
  case RKG_DISP_PBLT_E_FLAGS:    return "Flags";
  case RKG_DISP_PBLT_E_QUEUE:    return "QueueIndex";
  case RKG_DISP_PBLT_E_GROUP:    return "GroupSize";
  case RKG_DISP_PBLT_E_TEMPLATE: return "TemplateVa/TemplateSize/SwapVa/SwapSize/Reserved (version 2 conversion template size)";
  case RKG_DISP_PBLT_E_FORMAT:   return "SrcFormat";
  default:                       return "?";
  }
}

// Swap：按源与目的两个格式选模板，返回 RKG_DISP_PBLT_SWAP_*。8 位两族照旧；10 位源配 10 位目的用普通模板，
// 配 8 位目的用转换模板；8 位源配 10 位目的与认不出的格式回 BAD。
// 按源与目的两个格式选模板。8 位两族照旧：内存序一致用普通模板，不一致用红蓝交换模板。
// 10 位源配 10 位目的用普通模板（32 位字原样搬）；配 8 位目的用转换模板（缩位，参数块带目的字节序）。
// 8 位源配 10 位目的与认不出的格式回 BAD：不扩位、不猜测。
uint32_t
RkgDispCalcPBltSwap (uint32_t SrcFormat, uint32_t DstFormat)
{
  if (RkgDispCalcPBltFmt10(SrcFormat) != 0u) {
    if (RkgDispCalcPBltFmt10(DstFormat) != 0u) {
      return RKG_DISP_PBLT_SWAP_NONE;
    }
    return (RkgDispCalcPBltFmtOk(DstFormat) != 0u) ? RKG_DISP_PBLT_SWAP_CONV : RKG_DISP_PBLT_SWAP_BAD;
  }
  if (RkgDispCalcPBltFmtOk(SrcFormat) == 0u || RkgDispCalcPBltFmt10(DstFormat) != 0u ||
      RkgDispCalcPBltFmtOk(DstFormat) == 0u) {
    return RKG_DISP_PBLT_SWAP_BAD;
  }
  if (RkgDispCalcPBltFmtRgba(SrcFormat) != RkgDispCalcPBltFmtRgba(DstFormat)) {
    return RKG_DISP_PBLT_SWAP_RB;
  }
  return RKG_DISP_PBLT_SWAP_NONE;
}

// ConvVa：按第 2 版的契约派生转换模板流的 GPU VA = SwapVa + align64(SwapSize)。
// 第 2 版的转换模板流地址：用户态把三段模板流排在同一页分配里（普通、红蓝交换、10 位转换），逐项 64 字节
// 对齐，转换流紧跟交换流之后。载荷装不下第三个地址，按 SwapVa + align64(SwapSize) 派生（RkgDispCalcPBltRegCheck
// 已核 SwapVa 按 64 字节对齐，下式才等于它）。只对第 2 版登记调用。
uint64_t
RkgDispCalcPBltConvVa (const RKG_PRESENT_BLT_REG *Reg)
{
  uint64_t Align = RKG_PRESENT_BLT_TEMPLATE_ALIGN;

  return (Reg->SwapVa + Reg->SwapSize + Align - 1u) & ~(Align - 1u);
}

// ConvReady：这个源格式要的转换模板流，这份登记带没带。10 位源只有第 2 版登记才有；8 位源不需要它。
// 返回 1 = 带了，0 = 没带（帧被拒，原因 RKG_DISP_PBLT_E_CONV）。
// 这份登记带没带这个源格式要的转换模板流：10 位源只有第 2 版登记才有；8 位源用不上它。
// 没带时帧被拒（RKG_DISP_PBLT_E_CONV）：第 1 版登记没有转换模板，不能拿普通或交换模板顶替。
uint32_t
RkgDispCalcPBltConvReady (uint32_t SrcFormat, uint16_t RegVersion)
{
  if (RkgDispCalcPBltFmt10(SrcFormat) == 0u) {
    return 1u;
  }
  return (RegVersion == RKG_PRESENT_BLT_REG_VERSION_2) ? 1u : 0u;
}

// 一个表面的核对：地址、宽高、行距、格式。返回 1 = 可用。
static uint32_t
RkgDispCalcPBltSurfOk (const RKG_DISP_PBLT_SURF *S, uint32_t *Reason)
{
  if (S->Va == 0ull) {
    *Reason = RKG_DISP_PBLT_E_ADDRESS;
    return 0u;
  }
  if (S->Width == 0u || S->Height == 0u) {
    *Reason = RKG_DISP_PBLT_E_GEOMETRY;
    return 0u;
  }
  if (RkgDispCalcPBltFmtOk(S->Format) == 0u && RkgDispCalcPBltFmt10(S->Format) == 0u) {
    *Reason = RKG_DISP_PBLT_E_FORMAT;
    return 0u;
  }
  if ((uint64_t)S->Pitch < (uint64_t)S->Width * 4u) {
    *Reason = RKG_DISP_PBLT_E_PITCH;
    return 0u;
  }
  return 1u;
}

// 表面与一帧的描述 RKG_DISP_PBLT_SURF / RKG_DISP_PBLT_FRAME 在 dispout_calc.h（只有那一份）。
// Params：核一帧的矩形并算出每个子矩形的参数块。SubCount 为 0 时整个 DstRect 算一个子矩形。
// 回写出的参数块个数（1～RKG_DISP_PBLT_OPS_MAX）；返回 0 时 *Reason 给原因。
// 算一帧的参数块：先核两块表面、两个矩形（不裁剪、不拉伸、非空），再按子矩形逐个算参数块与工作组数。
// 一个调用拷 4 个像素，所以 X 方向的工作组数 = ceil(宽 / (4 × GroupSize))，Y 方向一个工作组一行。
// 回写出的参数块个数（1～RKG_DISP_PBLT_OPS_MAX）；返回 0 时 *Reason 给原因，Out 里的内容不作数。
uint32_t
RkgDispCalcPBltParams (const RKG_DISP_PBLT_FRAME *Frame, const RKG_DISP_BLT_RECT *Subs, uint32_t SubCount,
                       RKG_PRESENT_BLT_PARAMS *Out, uint32_t OutMax, uint32_t *Reason)
{
  uint32_t          Ignored;
  uint32_t          Ops;
  uint32_t          i;
  uint32_t          Order;
  uint64_t          Span;
  RKG_DISP_BLT_RECT Clip;

  if (Reason == NULL) {
    Reason = &Ignored;
  }
  *Reason = RKG_DISP_PBLT_OK;
  if (Frame == NULL || Out == NULL) {
    *Reason = RKG_DISP_PBLT_E_NULL;
    return 0u;
  }
  if (RkgDispCalcPBltGroupOk(Frame->GroupSize) == 0u) {
    *Reason = RKG_DISP_PBLT_E_GROUP;
    return 0u;
  }
  if (RkgDispCalcPBltSurfOk(&Frame->Src, Reason) == 0u || RkgDispCalcPBltSurfOk(&Frame->Dst, Reason) == 0u) {
    return 0u;
  }
  if (SubCount > RKG_DISP_PBLT_OPS_MAX) {
    *Reason = RKG_DISP_PBLT_E_OPS;
    return 0u;
  }
  if (SubCount != 0u && Subs == NULL) {
    *Reason = RKG_DISP_PBLT_E_SUBRECT;
    return 0u;
  }
  Ops = (SubCount == 0u) ? 1u : SubCount;
  if (OutMax < Ops) {
    *Reason = RKG_DISP_PBLT_E_OPS;
    return 0u;
  }
  // 矩形：两个都必须在各自表面内、非空；越界与拉伸分开报，越界或为空的帧先回 E_RECT。
  if (RkgDispCalcBltRect(&Frame->SrcRect, &Frame->DstRect, Frame->Src.Width, Frame->Src.Height,
                         Frame->Dst.Width, Frame->Dst.Height, &Clip) == 0u) {
    if (Frame->SrcRect.left < 0 || Frame->SrcRect.top < 0 ||
        Frame->SrcRect.right > (int32_t)Frame->Src.Width || Frame->SrcRect.bottom > (int32_t)Frame->Src.Height ||
        Frame->SrcRect.right <= Frame->SrcRect.left || Frame->SrcRect.bottom <= Frame->SrcRect.top ||
        Frame->DstRect.left < 0 || Frame->DstRect.top < 0 ||
        Frame->DstRect.right > (int32_t)Frame->Dst.Width || Frame->DstRect.bottom > (int32_t)Frame->Dst.Height ||
        Frame->DstRect.right <= Frame->DstRect.left || Frame->DstRect.bottom <= Frame->DstRect.top) {
      *Reason = RKG_DISP_PBLT_E_RECT;
    } else {
      *Reason = RKG_DISP_PBLT_E_STRETCH;    // 两个矩形都在界内且非空，剩下的只有尺寸不等
    }
    return 0u;
  }

  Span = (uint64_t)Frame->GroupSize * 4ull;                  // 一个工作组负责的像素数
  // 目的表面的字节序写进参数块的 Reserved[0]：转换模板按它决定写 B,G,R,A 还是 R,G,B,A。
  // 8 位的 BGRA 族与 10 位目的写 0；10 位目的用普通模板，不读这一项。
  Order = (RkgDispCalcPBltFmtOk(Frame->Dst.Format) != 0u &&
           RkgDispCalcPBltFmtRgba(Frame->Dst.Format) != 0u) ? RKG_PRESENT_BLT_ORDER_RGBA
                                                           : RKG_PRESENT_BLT_ORDER_BGRA;
  for (i = 0; i < Ops; i++) {
    const RKG_DISP_BLT_RECT *Sub = (SubCount == 0u) ? &Frame->DstRect : &Subs[i];
    int64_t                  SrcX;
    int64_t                  SrcY;
    uint64_t                 CountX;

    if (Sub->left < Frame->DstRect.left || Sub->top < Frame->DstRect.top ||
        Sub->right > Frame->DstRect.right || Sub->bottom > Frame->DstRect.bottom ||
        Sub->right <= Sub->left || Sub->bottom <= Sub->top) {
      *Reason = RKG_DISP_PBLT_E_SUBRECT;
      return 0u;
    }
    // 源坐标按 SrcRect + (子矩形 − DstRect) 平移，不拉伸 [SDK: d3dkmddi.h DXGKARG_PRESENT.pDstSubRects]。
    SrcX = (int64_t)Frame->SrcRect.left + ((int64_t)Sub->left - (int64_t)Frame->DstRect.left);
    SrcY = (int64_t)Frame->SrcRect.top + ((int64_t)Sub->top - (int64_t)Frame->DstRect.top);

    Out[i].SrcVa = Frame->Src.Va + (uint64_t)SrcY * Frame->Src.Pitch + (uint64_t)SrcX * 4ull;
    Out[i].DstVa = Frame->Dst.Va + (uint64_t)Sub->top * Frame->Dst.Pitch + (uint64_t)Sub->left * 4ull;
    Out[i].SrcPitch = Frame->Src.Pitch;
    Out[i].DstPitch = Frame->Dst.Pitch;
    Out[i].Width = (uint32_t)(Sub->right - Sub->left);
    Out[i].Height = (uint32_t)(Sub->bottom - Sub->top);
    CountX = ((uint64_t)Out[i].Width + Span - 1ull) / Span;
    Out[i].GroupCountX = (uint32_t)CountX;
    Out[i].GroupCountY = Out[i].Height;
    Out[i].GroupCountZ = 1u;
    Out[i].GroupSize = Frame->GroupSize;
    Out[i].Reserved[0] = Order;                            // 目的字节序（见上面的算法）；普通与交换模板不读它
    Out[i].Reserved[1] = 0ull;
  }
  return Ops;
}

// Layout：算一帧 DMA 的执行长度与总占用。参数块（每块 64 字节）在 DMA 开头，指令区紧跟其后、从偏移
// "返回值 − StreamSize"起到返回值为止；指令区是一条 REQ_RESOURCE（8 字节）加每个子矩形四条指令（32 字节）。
// 返回值包含两部分，StreamSize 只含指令。pDmaBuffer 前移整个返回值，写入点落在指令区末尾：硬件调度下
// SignalMonitoredFence 在这里接着写 GPU 写值指令，不会盖到参数块。Ops 为 1～6；Ops 非法或出参为空时返回 0。
uint32_t
RkgDispCalcPBltLayout (uint32_t Ops, uint32_t *StreamSize)
{
  if (StreamSize == NULL) {
    return 0u;
  }
  *StreamSize = 0u;
  if (Ops == 0u || Ops > RKG_DISP_PBLT_OPS_MAX) {
    return 0u;
  }
  *StreamSize = RKG_DISP_PBLT_REQ_RES_BYTES + Ops * RKG_DISP_PBLT_CALL_INSTRS * 8u;
  return *StreamSize + Ops * (uint32_t)sizeof(RKG_PRESENT_BLT_PARAMS);
}

// Call：把参数块地址、模板流地址与长度分别写进寄存器，再 CALL 模板流（四条指令）。
// AddrReg / ValReg 取自队列的 CS 参数（本板 92 / 94），CallReg 取 RKG_PRESENT_BLT_CALL_ADDR_REG（16）。
// 回写出的指令条数（4）；输出不足、地址不合 48 位、模板长度越界、寄存器对越界或五个寄存器重叠都返回 0。
// 把参数块地址、模板流地址与长度分别写进寄存器，再 CALL 模板流（四条 8 字节指令）。
// 编码与环序言（driver/jobseq.c）同源 [参考: mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml:509-570]：
// MOV48 的值字段 48 位、寄存器号在 48～55 位；CALL 的地址与长度寄存器号分别在 40～47 与 32～39 位。
// 参数与目标都是 64 位寄存器对，五个寄存器不得重叠。回写出的条数（4），拒绝时返回 0 且不写 Out；Reason 可为 NULL。
uint32_t
RkgDispCalcPBltCall (uint64_t ParamsVa, uint64_t TemplateVa, uint32_t TemplateSize,
                     uint32_t AddrReg, uint32_t CallReg, uint32_t ValReg,
                     uint64_t *Out, uint32_t OutMax, uint32_t *Reason)
{
  uint32_t Ignored;

  if (Reason == NULL) {
    Reason = &Ignored;
  }
  *Reason = RKG_DISP_PBLT_OK;
  if (Out == NULL || OutMax < RKG_DISP_PBLT_CALL_INSTRS) {
    *Reason = RKG_DISP_PBLT_E_CALL_OUT;
    return 0u;
  }
  if (ParamsVa == 0ull || ParamsVa > RKG_DISP_PBLT_VA_MAX) {
    *Reason = RKG_DISP_PBLT_E_CALL_ADDR;
    return 0u;
  }
  if (TemplateVa == 0ull || TemplateVa > RKG_DISP_PBLT_VA_MAX ||
      TemplateSize == 0u || TemplateSize > RKG_PRESENT_BLT_TEMPLATE_MAX) {
    *Reason = RKG_DISP_PBLT_E_TEMPLATE;
    return 0u;
  }
  if (AddrReg >= 255u || CallReg >= 255u || ValReg > 255u ||
      AddrReg == CallReg || AddrReg == CallReg + 1u || AddrReg + 1u == CallReg ||
      ValReg == AddrReg || ValReg == AddrReg + 1u || ValReg == CallReg || ValReg == CallReg + 1u) {
    *Reason = RKG_DISP_PBLT_E_CALL_REGS;
    return 0u;
  }
  Out[0] = ((uint64_t)RKG_DISP_PBLT_OP_MOV48 << 56) | ((uint64_t)AddrReg << 48) | ParamsVa;
  Out[1] = ((uint64_t)RKG_DISP_PBLT_OP_MOV48 << 56) | ((uint64_t)CallReg << 48) | TemplateVa;
  Out[2] = ((uint64_t)RKG_DISP_PBLT_OP_MOV32 << 56) | ((uint64_t)ValReg << 48) | (uint64_t)TemplateSize;
  Out[3] = ((uint64_t)RKG_DISP_PBLT_OP_CALL << 56) | ((uint64_t)CallReg << 40) | ((uint64_t)ValReg << 32);
  return RKG_DISP_PBLT_CALL_INSTRS;
}

// Stream：用同一套生产编码生成整帧 DMA（布局同 Layout）。Out 是调用方的临时缓冲，OutSize 是可用 DMA 字节数；
// 返回总占用，StreamSize 只在成功时写，且只含指令。
// 布局见 RkgDispCalcPBltLayout：第 i 块参数在偏移 i × 64；指令区从 Ops × 64 起，第一条是 REQ_RESOURCE，
// 第 i 组四条指令在偏移 Ops × 64 + 8 + i × 32。
// 先核整个地址范围，避免 DmaVa + 偏移回绕后重新落入 48 位。容量不足、地址范围越过 48 位、非法寄存器或其它拒绝
// 都在写 Out 之前返回 0。
uint32_t
RkgDispCalcPBltStream (uint64_t DmaVa, uint64_t TemplateVa, uint32_t TemplateSize,
                       uint32_t AddrReg, uint32_t CallReg, uint32_t ValReg,
                       const RKG_PRESENT_BLT_PARAMS *Params, uint32_t Ops,
                       uint64_t *Out, uint32_t OutSize, uint32_t *StreamSize, uint32_t *Reason)
{
  uint32_t Ignored;
  uint32_t NewStreamSize = 0u;
  uint32_t Need;
  uint32_t i;
  uint64_t Probe[RKG_DISP_PBLT_CALL_INSTRS];
  uint8_t *Raw = (uint8_t *)Out;

  if (Reason == NULL) {
    Reason = &Ignored;
  }
  *Reason = RKG_DISP_PBLT_OK;
  if (Params == NULL || StreamSize == NULL) {
    *Reason = RKG_DISP_PBLT_E_NULL;
    return 0u;
  }
  if (Out == NULL) {
    *Reason = RKG_DISP_PBLT_E_CALL_OUT;
    return 0u;
  }
  Need = RkgDispCalcPBltLayout(Ops, &NewStreamSize);
  if (Need == 0u) {
    *Reason = RKG_DISP_PBLT_E_OPS;
    return 0u;
  }
  if (Need > OutSize) {
    *Reason = RKG_DISP_PBLT_E_CALL_OUT;
    return 0u;
  }
  if (DmaVa == 0ull || DmaVa > RKG_DISP_PBLT_VA_MAX ||
      (uint64_t)(Need - 1u) > RKG_DISP_PBLT_VA_MAX - DmaVa) {
    *Reason = RKG_DISP_PBLT_E_CALL_ADDR;
    return 0u;
  }
  // 地址范围已覆盖每个参数块，其余输入各块相同；先在独立槽验证，后面的编码不会再失败。
  if (RkgDispCalcPBltCall(DmaVa, TemplateVa, TemplateSize, AddrReg, CallReg, ValReg,
                          Probe, RKG_DISP_PBLT_CALL_INSTRS, Reason) != RKG_DISP_PBLT_CALL_INSTRS) {
    return 0u;
  }
  for (i = 0; i < Need / 8u; i++) {
    Out[i] = 0ull;
  }
  // 模板流里的 RUN_COMPUTE 要这条命令流已申请计算资源；申请哪几种见 RKG_DISP_PBLT_REQ_RES_MASK 的说明。
  Out[(Need - NewStreamSize) / 8u] = ((uint64_t)RKG_DISP_PBLT_OP_REQ_RES << 56) | (uint64_t)RKG_DISP_PBLT_REQ_RES_MASK;
  for (i = 0; i < Ops; i++) {
    const uint8_t *Src = (const uint8_t *)&Params[i];
    uint32_t ParamOff = i * (uint32_t)sizeof(Params[i]);
    uint32_t InstOff = (Need - NewStreamSize) + RKG_DISP_PBLT_REQ_RES_BYTES + i * RKG_DISP_PBLT_CALL_INSTRS * 8u;
    uint32_t j;

    for (j = 0; j < (uint32_t)sizeof(Params[i]); j++) {
      Raw[ParamOff + j] = Src[j];
    }
    RkgDispCalcPBltCall(DmaVa + ParamOff, TemplateVa, TemplateSize, AddrReg, CallReg, ValReg,
                        &Out[InstOff / 8u], RKG_DISP_PBLT_CALL_INSTRS, Reason);
  }
  *StreamSize = NewStreamSize;
  return Need;
}

// 原因码 → 静态原因串（日志用；原因码是未知值时给 "unknown"）。红蓝交换的三个码也认。
// 原因码 → 静态原因串。日志里每帧的每种原因第一次写全，之后只计数。红蓝交换的三个码共用这张表，
// 所以它们与拒绝原因码分开取值（0x100 起）。
const char *
RkgDispCalcPBltReasonName (uint32_t Reason)
{
  switch (Reason) {
  case RKG_DISP_PBLT_OK:            return "ok";
  case RKG_DISP_PBLT_E_NULL:        return "missing arguments";
  case RKG_DISP_PBLT_E_MAGIC:       return "registration magic";
  case RKG_DISP_PBLT_E_VERSION:     return "registration version";
  case RKG_DISP_PBLT_E_FLAGS:       return "registration flags";
  case RKG_DISP_PBLT_E_QUEUE:       return "registration queue index";
  case RKG_DISP_PBLT_E_GROUP:       return "workgroup size";
  case RKG_DISP_PBLT_E_TEMPLATE:    return "template stream";
  case RKG_DISP_PBLT_E_FORMAT:      return "surface format";
  case RKG_DISP_PBLT_E_ADDRESS:     return "surface address";
  case RKG_DISP_PBLT_E_PITCH:       return "surface pitch";
  case RKG_DISP_PBLT_E_GEOMETRY:    return "surface geometry";
  case RKG_DISP_PBLT_E_RECT:        return "present rectangle";
  case RKG_DISP_PBLT_E_STRETCH:     return "stretch blt";
  case RKG_DISP_PBLT_E_SUBRECT:     return "subrect outside the destination rectangle";
  case RKG_DISP_PBLT_E_OPS:         return "too many subrects";
  case RKG_DISP_PBLT_E_CALL_OUT:    return "instruction output buffer";
  case RKG_DISP_PBLT_E_CALL_ADDR:   return "parameter block address";
  case RKG_DISP_PBLT_E_CALL_REGS:   return "instruction registers";
  case RKG_DISP_PBLT_E_CONV:        return "no 10-bit conversion template in the version-1 registration";
  case RKG_DISP_PBLT_E_TILED:       return "surface layout not linear";
  case RKG_DISP_PBLT_SWAP_NONE:     return "plain copy template";
  case RKG_DISP_PBLT_SWAP_RB:       return "red-blue swap copy template";
  case RKG_DISP_PBLT_SWAP_BAD:      return "copy template surface format";
  case RKG_DISP_PBLT_SWAP_CONV:     return "10-bit conversion copy template";
  default:                          return "unknown";
  }
}

// ---- 提交路径对呈现包分类（H21） ------------------------------------------------------------------------------------
// 四类的含义与调用方式见 dispout.h 的同名一节。规则：
//   * 加这一节之前，带 Present 类标志并且 UMD 段为 0 的包一律按空包完成；内核写的呈现记录正是这个形状
//     （UMD 段 0、头在私有数据缓冲开头、带新标志），所以只在这个形状里认记录；
//   * 其余包的分类与旧规则逐条相同：ContextSwitch、DMA 与 UMD 段都为 0、Present 类且没有 DMA 或没有 UMD 段
//     都是空包，剩下的交给 RKG_SUB_PRIV 校验。没登记的上下文因此返回码不变；
//   * 记录自身的标志只允许 RKG_SUB_F_PRESENT_BLT：与空流同步位同置、带别的位、版本不符都拒绝并写原因，
//     这三种包今天走不到（记录是内核自己写的），出现就说明私有数据被改写或双方版本不同。
#define RKG_DISP_SUB_PRIV_HEAD 16u   // RKG_SUB_PRIV 的固定头：魔数、版本、标志、QueueCount

// Class：返回 RKG_DISP_SUB_*；REJECT 时 *Reason 给原因码。任意 IRQL，纯函数。
uint32_t
RkgDispCalcSubmitClass (const RKG_DISP_SUB_PACKET *Pkt, uint32_t *Reason)
{
  uint32_t Ignored;

  if (Reason == NULL) {
    Reason = &Ignored;
  }
  *Reason = RKG_DISP_SUB_R_OK;
  if (Pkt == NULL) {
    *Reason = RKG_DISP_SUB_R_NULL;
    return RKG_DISP_SUB_REJECT;
  }
  // ContextSwitch 与"既没有 DMA 也没有私有数据"：旧规则里的空包，不进私有数据校验
  if (Pkt->ContextSwitch != 0u || (Pkt->DmaSize == 0u && Pkt->UmdSize == 0u)) {
    return RKG_DISP_SUB_NULL;
  }
  if (Pkt->PresentLike == 0u) {
    return RKG_DISP_SUB_USER;
  }
  // Present 类包：没有 DMA 的是 dwm 的 Flip 空包（旧规则就是空包）；有 UMD 段的照旧交给 RKG_SUB_PRIV 校验
  if (Pkt->DmaSize == 0u) {
    return RKG_DISP_SUB_NULL;
  }
  if (Pkt->UmdSize != 0u) {
    return RKG_DISP_SUB_USER;
  }
  // 记录的头在缓冲开头；头都读不全，或魔数不是 RKG_SUB_PRIV，都不是内核写的记录
  if (Pkt->KmdSize < RKG_DISP_SUB_PRIV_HEAD || Pkt->PrivMagic != RKG_SUB_PRIV_MAGIC) {
    return RKG_DISP_SUB_NULL;
  }
  if ((Pkt->PrivFlags & RKG_SUB_F_PRESENT_BLT) == 0u) {
    return RKG_DISP_SUB_NULL;
  }
  if ((Pkt->PrivFlags & RKG_SUB_F_EMPTY_SYNC) != 0u) {
    *Reason = RKG_DISP_SUB_R_EMPTY;
    return RKG_DISP_SUB_REJECT;
  }
  if ((Pkt->PrivFlags & ~(RKG_SUB_F_EMPTY_SYNC | RKG_SUB_F_PRESENT_BLT)) != 0u) {
    *Reason = RKG_DISP_SUB_R_FLAGS;
    return RKG_DISP_SUB_REJECT;
  }
  if (Pkt->PrivVersion != RKG_SUB_PRIV_VERSION) {
    *Reason = RKG_DISP_SUB_R_VERSION;
    return RKG_DISP_SUB_REJECT;
  }
  return RKG_DISP_SUB_PBLT;
}

// 分类与原因码 → 静态英文串（日志用；未知值给 "unknown"）。
const char *
RkgDispCalcSubmitClassName (uint32_t Class)
{
  switch (Class) {
  case RKG_DISP_SUB_NULL:   return "null package";
  case RKG_DISP_SUB_USER:   return "user submission";
  case RKG_DISP_SUB_PBLT:   return "present blt record";
  case RKG_DISP_SUB_REJECT: return "refused present record";
  default:                  return "unknown";
  }
}

const char *
RkgDispCalcSubmitReasonName (uint32_t Reason)
{
  switch (Reason) {
  case RKG_DISP_SUB_R_OK:      return "ok";
  case RKG_DISP_SUB_R_NULL:    return "missing arguments";
  case RKG_DISP_SUB_R_EMPTY:   return "RKG_SUB_F_EMPTY_SYNC with RKG_SUB_F_PRESENT_BLT";
  case RKG_DISP_SUB_R_FLAGS:   return "flags other than RKG_SUB_F_PRESENT_BLT";
  case RKG_DISP_SUB_R_VERSION: return "record version";
  default:                     return "unknown";
  }
}

// ---- 分配放哪个段（H22） --------------------------------------------------------------------------------------------
// 位号 = 段号 − 1（与 alloc.c 的 RKG_ALLOC_SEGMENT_SET 同一读法：位号 = 驱动第 i 个段描述符）。
// 规则的顺序就是优先级：
//   * 主表面（F_SCANOUT 或标准分配 SHAREDPRIMARYSURFACE）：显示开且第 2 段在时只放第 2 段。VOP2 只按物理
//     地址扫描，主表面必须钉在可扫描段里；这一支保持主表面的既有行为。
//   * 可显示候选 + F_NO_CPU_VISIBLE（修正档，私有标志 0x21）：只放第 2 段（0x2）且不报 CpuVisible。
//     dxgmms2 的 VerifySupportedSegmentSetAndAdjustFlags 对 Shareable（dxgkrnl 对共享建分配恒置的内部位 29）
//     + CpuVisible 的分配要求读/写段集合全为光圈段（triage "Shareable can only be used in combination
//     with CpuVisible if the supported segment set contains exclusively aperture segments"），集合含非光圈的
//     第 2 段即返回 INVALID_PARAMETER——开发板上 priv flags 20 的分配就被这条拒绝。CpuVisible = 0
//     时该检查不适用；集合也不含光圈段，不再触发"光圈段里的分配必须 CpuVisible"。
//   * 可显示候选（RKG_ALLOC_PRIV_F_DISPLAYABLE，翻页模型交换链的缓冲）：首选仍第 1 段，读/写集合加第 2 段
//     （0x1 | 0x2 = 0x3）。全放第 2 段会让应用与合成的交换链挤占可扫描段；VidMm 为直接翻转钉住它时才搬进段 2。
//     （这一档在共享时必被上一条拒绝，只留作开发板对照。）
//   * 其余（普通分配、测试分配以外的一切）：段 1、集合 0x1。
// 可显示候选的换算格式（Format）不是 21、22、32（A8R8G8B8、X8R8G8B8、A8B8G8R8，与 surfdesc.h 的 RKG_D3DFMT_*
// 同值；VOP2 图层与多平面叠加的格式核对都只收这三种 32 位 RGB）、不是线性的 NV12、YUY2 时降回普通共享：段 1、
// 集合 0x1、CpuVisible = 1，Demoted 记 1，调用点写一行降回日志。没有表面描述（Format 0）按不能扫描处理。主表面不看
// 格式：主表面本来就钉在第 2 段，识别口径（F_SCANOUT / 标准主表面）不因声明可显示能力而变。
// 显示开关为 0 或第 2 段不存在时都回段 1 / 0x1 且 CpuVisible = 1：没有可扫描段，主表面与可显示候选都不能进第 2 段，
// 全光圈集合必须报 CpuVisible。
#define RKG_DISP_SEG_FMT_A8R8G8B8  21u   // 可显示候选能扫描的三种换算格式（D3DDDIFORMAT 数值）
#define RKG_DISP_SEG_FMT_X8R8G8B8  22u
#define RKG_DISP_SEG_FMT_A8B8G8R8  32u
#define RKG_DISP_SEG_FMT_A2B10G10R10 31u  // 10 位格式：只在 AFBC 布局时当可扫描
#define RKG_DISP_SEG_LAYOUT_AFBC   1u    // RKG_DISP_SEG_IN.Layout：AFBC（0 = 线性）
#define RKG_DISP_SEG_LAYOUT_LINEAR 0u

// 可显示候选的换算格式能不能扫描：8 位三种格式线性与 AFBC 都可扫描；10 位（31）只在 AFBC 时；NV12 与 YUY2
// （四字符码，与 surfdesc.h 的 RKG_D3DFMT_NV12 / RKG_D3DFMT_YUY2 同值，alloc.c 用 C_ASSERT 核）只在线性时。其余一律不能。
static int
RkgDispSegFormatScannable (uint32_t Format, uint32_t Layout)
{
  return Format == RKG_DISP_SEG_FMT_A8R8G8B8 || Format == RKG_DISP_SEG_FMT_X8R8G8B8 ||
         Format == RKG_DISP_SEG_FMT_A8B8G8R8 ||
         (Format == RKG_DISP_SEG_FMT_A2B10G10R10 && Layout == RKG_DISP_SEG_LAYOUT_AFBC) ||
         ((Format == RKG_DISP_SEG_FMT_NV12 || Format == RKG_DISP_SEG_FMT_YUY2) && Layout == RKG_DISP_SEG_LAYOUT_LINEAR);
}

RKGPU_W_STATIC_ASSERT(RKG_DISP_SEG_FMT_A8R8G8B8 == 21u && RKG_DISP_SEG_FMT_X8R8G8B8 == 22u &&
                      RKG_DISP_SEG_FMT_A8B8G8R8 == 32u, "scannable displayable formats, same as surfdesc.h");
RKGPU_W_STATIC_ASSERT(RKG_DISP_SEG_FMT_NV12 == 0x3231564Eu && RKG_DISP_SEG_FMT_YUY2 == 0x32595559u,
                      "NV12 and YUY2 fourcc formats, same as surfdesc.h");

// 分配上报表（一张表给齐七项）。先按段规则定首选段、读/写集合与 CpuVisible，再按下表填其余各项：
//   | 项 | 规则 |
//   | CpuVisible（3.0 起） | 私有标志带 F_SCANOUT、段集合无光圈段时报 0（ddilevel.h RkgDdiLevelAllocCpuVisible） |
//   | PermanentSysMem      | 资源分配或主表面报 0，其余报 1 |
//   | 优先级               | RkgpuAllocPriority(主表面, 可显示) |
// 退役连续块之后光圈段（段号 1）是唯一的段：全部可上屏分配都放它，读/写集合都是 0x1、CpuVisible 恒 1（光圈段是
// 系统内存，分配天然对 CPU 可见；F_NO_CPU_VISIBLE 对内核不再改变段与可见性）。可显示候选不按格式分流：扫描不了的
// 格式只记 Demoted（翻页时由分配核对拒绝或降级），仍然放段 1。
//   | 分配 | 段 / 集合 | CpuVisible | PermanentSysMem | AccessedPhysically | 优先级 |
//   | 普通分配 | 1 / 0x1 | 1 | 资源分配 0，其余 1 | 0 | NORMAL |
//   | 主表面（F_SCANOUT 或标准类型 1） | 1 / 0x1 | 1 | 0 | 1 | HIGH |
//   | 可显示候选（格式可扫描） | 1 / 0x1 | 1 | 0 | 1 | HIGH |
//   | 可显示候选（格式不可扫描） | 1 / 0x1 | 1 | 资源分配 0，其余 1 | 0 | NORMAL，记 Demoted |
//   | 扫描测试分配（Test） | 1 / 0x1 | 1 | 1 | 1 | NORMAL |
// 测试分配也在段 1：页由驱动在驻留时映射进光圈，不再需要一块连续物理内存。ExplicitResidencyNotification 仍只有测试
// 分配为 1（MakeResident / Evict 的显式通知）。
// 主表面与格式可扫描的可显示候选置 AccessedPhysically 的理由：GpuMmu 下，不带这一位的分配换入时被 VidMm 改放隐式
// 系统内存段（首选段与段的 DirectFlip 标志都不改变这一选择），翻页带回的段号与地址是 0 与 0；带这一位的分配在驻留
// 期间占用光圈的一段，VidMm 发 MAP_APERTURE_SEGMENT，翻页带回段 1 与光圈内的地址，显示控制器经 vop_mmu 读它。格式
// 不可扫描的分配不会上屏，不占光圈。WDK 建议只在渲染引擎按物理地址访问时置位；本驱动的渲染引擎按 GPU 虚拟地址
// 访问，这里为显示控制器置位，依据是上面两种情形在开发板上都观察到，不是通用做法。
// 依据：ROS 在 CreateAllocation 一处填齐 CpuVisible、Cached、首选段与段集合
// [参考: ext-src/graphics-driver-samples/render-only-sample/roskmd/RosKmdAdapter.cpp:833-854]；各项的系统规则见
// docs/external/dxgkrnl/paging-segments.md 的"分配"一节。
uint32_t
RkgDispCalcAllocSegPlan (const RKG_DISP_SEG_IN *In, RKG_DISP_SEG_PLAN *Out)
{
  uint32_t Scannable;

  if (In == NULL || Out == NULL) {
    return 0;
  }
  Scannable = (In->Displayable != 0u) ? RkgDispSegFormatScannable(In->Format, In->Layout) : 0u;
  Out->PreferredSeg = RKG_DISP_SEG_APERTURE;
  Out->ReadSet = RKG_DISP_SEG_APERTURE_SET;
  Out->WriteSet = RKG_DISP_SEG_APERTURE_SET;
  Out->CpuVisible = 1u;
  Out->Demoted = (In->Displayable != 0u && Scannable == 0u) ? 1u : 0u;
  Out->OnlySeg2 = 0u;
  Out->CpuVisDropped = 0u;
  Out->AccessedPhysically = (In->Test != 0u || In->Primary != 0u || Scannable != 0u) ? 1u : 0u;
  Out->ExplicitResidency = (In->Test != 0u) ? 1u : 0u;
  Out->Priority = (In->Test == 0u && (In->Primary != 0u || Scannable != 0u)) ? RKG_ALLOC_PRIORITY_HIGH
                                                                            : RKG_ALLOC_PRIORITY_NORMAL;
  if (In->Test != 0u) {
    Out->PermanentSysMem = 1u;
  } else if (In->Primary != 0u || Scannable != 0u) {
    Out->PermanentSysMem = 0u;
  } else {
    Out->PermanentSysMem = (In->Resource != 0u) ? 0u : 1u;
  }
  return 1;
}

// 叠加层与多平面叠加的层用的这份分配能不能按物理地址上屏：段集合含第 2 段（可扫描内存段）才返回 1。段集合是
// CreateAllocation 报给 VidMm 的读/写集合（RKG_DISP_FLIP_ALLOC.SegSet，经 RkgAllocQueryFlip 拷进快照）：可显示候选
// 是 0x3，VidMm 因此可以把它钉进第 2 段；普通分配与降回普通共享的可显示候选是 0x1，不在可扫描段里。判定与分页的
// 分配落在映射的光圈内即可扫描：段集合含光圈段（段号 1）返回 1。入参为空返回 0。
uint32_t
RkgDispCalcMpoAllocScannable (const RKG_DISP_FLIP_ALLOC *Alloc)
{
  if (Alloc == NULL) {
    return 0u;
  }
  return RkgSegSetHasSeg(Alloc->SegSet, RKG_SEG_APERTURE);
}

// DisplayableCaps：显示开、vop_mmu 就绪、开关 Displayable 非 0 三者都成立时返回 1，否则 0。
// qai.c 用它填 MiscCaps.DisplayableSupport；dxgkrnl 只把这一位合成进用户态查询类型 77 的 DisplayableSupported，
// 内核的分配、驻留与翻页路径都不读（docs/external/dxgkrnl/displayable.md）。任意 IRQL，纯函数。
uint32_t
RkgDispCalcDisplayableCaps (uint32_t GpuDisplay, uint32_t VopMmuReady, uint32_t Switch)
{
  return (GpuDisplay != 0 && VopMmuReady != 0 && Switch != 0) ? 1u : 0u;
}

// ---- 直接翻转与独立翻转的能力位（H22） ------------------------------------------------------------------------------
// DirectFlipCaps：显示开且 vop_mmu 就绪时两项能力位都是 1，否则都是 0。返回 1 = Out 已填，0 = Out 为空。
// 两个能力位只有同一个条件：显示开（GpuDisplay = 1）且 vop_mmu 就绪。它们与分配是什么无关（主表面、可显示候选、
// 普通分配都看同一组开关），所以入参只有这两个开关。类型 19 回 SupportDirectFlip，类型 28 回 FlipIndependent
// [反汇编: 见 docs/external/dxgkrnl/flip-vsync.md 的"直接翻转与独立翻转的能力判定"一节]。
// 段不够大时系统会在适配器初始化里清掉 SupportDirectFlip，驱动收不到那次清除，所以这里照报、另写警告。
uint32_t
RkgDispCalcDirectFlipCaps (uint32_t GpuDisplay, uint32_t VopMmuReady, RKG_DISP_DFLIP_CAPS *Out)
{
  if (Out == NULL) {
    return 0;
  }
  Out->SupportDirectFlip = (GpuDisplay != 0 && VopMmuReady != 0) ? 1u : 0u;
  Out->FlipIndependent = Out->SupportDirectFlip;
  return 1;
}

// ---- 光圈段的描述（H22） --------------------------------------------------------------------------------------------
// ApertureSeg：按 vop_mmu 是否就绪填光圈段（段号 1）的描述。返回 1 = 已填；0 = Out 为空，或就绪而光圈基址不可用
// （基址 0、或小于段长）：后一种情况 Out 已按未就绪的值填好，调用点写一行原因后按未就绪取值。
//   * 就绪：BaseAddress = ApertureBase（光圈 IOVA 基址 B，规划在 vopmmu_calc.c），Size = CommitLimit = 1 GiB，
//     标志加 DirectFlip，只报一个段（Segments = 1）。段地址等于 IOVA：系统给的段内地址直接就是 VOP2 的地址。
//   * 未就绪：BaseAddress = 0，Size = CommitLimit = 256 MiB，标志不带 DirectFlip，只报光圈段一个。
// Preserve 是待机与休眠保留位（qai.c 由 RkgPsSegPreserve 判定后传入），两种取值都加在标志字里；标志字不含
// LocalBudgetGroup，调用点按接口版本另加。任意 IRQL，纯函数。
// 基础标志只有 Aperture 与 CpuVisible，不报 PopulatedFromSystemMemory：原文 "This flag is invalid and ignored on
// aperture segments." [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_segmentflags.md:98]。
uint32_t
RkgDispCalcApertureSeg (uint32_t VopMmuReady, uint64_t ApertureBase, uint32_t Preserve,
                        RKG_DISP_SEGDESC_PLAN *Out)
{
  if (Out == NULL) {
    return 0;
  }
  Out->Flags = RKG_DISP_SEGDESC_F_APERTURE | RKG_DISP_SEGDESC_F_CPUVISIBLE | Preserve;
  Out->BaseAddress = 0;
  Out->Size = RKG_DISP_APERTURE_SEG_SIZE;
  Out->CommitLimit = Out->Size;
  Out->Segments = 1u;
  if (VopMmuReady == 0u) {
    return 1;
  }
  if (ApertureBase < RKG_DISP_APERTURE_SEG_SIZE_READY) {
    return 0;   // 基址 0 或小于段长：GPU 看不到段尾，不能报
  }
  Out->BaseAddress = ApertureBase;
  Out->Size = RKG_DISP_APERTURE_SEG_SIZE_READY;
  Out->CommitLimit = Out->Size;
  Out->Flags |= RKG_DISP_SEGDESC_F_DIRECTFLIP;
  Out->Segments = 1u;
  return 1;
}

// 光圈段的长度在 dispout_calc.h 另写一份（该头不引 vopmmu.h）：两处必须同值，否则段描述与页表规划对不上。
RKGPU_W_STATIC_ASSERT(RKG_DISP_APERTURE_SEG_SIZE_READY == RKG_VOPMMU_APERTURE_SIZE,
                      "ready aperture segment size equals the vop_mmu aperture size");
RKGPU_W_STATIC_ASSERT(RKG_DISP_SEGDESC_F_APERTURE == 0x1u && RKG_DISP_SEGDESC_F_CPUVISIBLE == 0x4u &&
                      RKG_DISP_SEGDESC_F_POPULATED == 0x40u && RKG_DISP_SEGDESC_F_DIRECTFLIP == 0x400u,
                      "segment flag bits follow DXGK_SEGMENTFLAGS order");

// ---- 直接翻转的段门槛（H22） ----------------------------------------------------------------------------------------
// DirectFlipSegOk：带 DirectFlip 标志的段合计 SegBytes 是否达到 RequirementMB 门槛。返回 1 = 达到。
// 带这个标志的段：vop_mmu 就绪时是光圈段（1 GiB），未就绪时是第 2 段。调用点传对应段的段长与
// RKG_DISP_DFLIP_REQ_MB。任意 IRQL，纯函数。
// 系统在适配器初始化时累加带 DirectFlip（0x400）标志的段的 Size，合计不小于 DirectFlipMemoryRequirement
// （注册表 MemoryManager\DirectFlipMemoryRequirement，单位 MB，缺省 200）时才保留 SupportDirectFlip
// [反汇编: 见 docs/external/dxgkrnl/flip-vsync.md 的"直接翻转与独立翻转的能力判定"一节；dxgmms2 段初始化]。
// 按报给系统的段长算，从段尾扣给硬件光标的部分不算。返回 1 = 达到门槛。
uint32_t
RkgDispCalcDirectFlipSegOk (uint64_t SegBytes, uint32_t RequirementMB)
{
  return (SegBytes >= ((uint64_t)RequirementMB << 20)) ? 1u : 0u;
}

// ---- 翻页按分配核对（H23） ------------------------------------------------------------------------------------------
// 翻页路径把 hAllocation 当本驱动的分配记录读（RkgAllocQueryFlip，alloc.c），再把记录与提交模式交给这里比。
// 记录不可用（句柄为空、不是本驱动记录、已销毁、记录没填）由调用点先判：不核对、照原路径写硬件，只记分类与
// 一次原因。这里对"字段全 0"的记录同样回 RECORD，单测用它覆盖不可用的一档。
// 比较规则（本驱动只有一个扫描控制器，格式与行距必须逐项相同）：
//   * 宽、高、行距、格式都要与提交模式相同。格式是 D3DDDIFORMAT 数值直接比：DXGI 的 B8G8R8A8 在
//     RkgSurfValidate 里转成 D3DDDIFMT_A8R8G8B8 = 21，与开发板提交模式的 fmt 21 是同一个值。
//   * 路径旋转不是 IDENTITY（1）时，可显示分配直接扫出来方向不对：判不兼容。主表面由 dwm 合成旋转后上屏，
//     不受路径旋转影响；其它分配不是直接翻转的对象，同样不按旋转判。
#define RKG_DISP_DFLIP_ROT_IDENTITY   1u   // D3DDDI_ROTATION_IDENTITY
#define RKG_DISP_DFLIP_FMT_10BIT      31u  // D3DDDIFMT_A2B10G10R10
#define RKG_DISP_DFLIP_FMT_10BIT_RB   35u  // D3DDDIFMT_A2R10G10B10
#define RKG_DISP_FLIP_STD_PRIMARY     1u   // D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE
#define RKG_DISP_FLIP_C_MAIN          0u
#define RKG_DISP_FLIP_C_DISPLAYABLE   1u
#define RKG_DISP_FLIP_C_OTHER         2u
#define RKG_DISP_DFLIP_OK             0u
#define RKG_DISP_DFLIP_RECORD         1u
#define RKG_DISP_DFLIP_W              2u
#define RKG_DISP_DFLIP_H              3u
#define RKG_DISP_DFLIP_PITCH          4u
#define RKG_DISP_DFLIP_FMT            5u
#define RKG_DISP_DFLIP_ROT            6u
#define RKG_DISP_DFLIP_10BIT_LINEAR   7u
#define RKG_DISP_DFLIP_10BIT_WINDOW   8u
#define RKG_DISP_DFLIP_REASONS        9u

// FlipClass：按分配记录的三项给分类（RKG_DISP_FLIP_CLASS_*）。主表面的优先级高于可显示标志。
uint32_t
RkgDispCalcFlipClass (uint32_t StdType, uint32_t PrivFlags, uint32_t Surf)
{
  (void)Surf;   // 共享表面的格式原值只进日志：分类只看标准分配类型与两个私有标志
  if (StdType == RKG_DISP_FLIP_STD_PRIMARY || (PrivFlags & RKG_ALLOC_PRIV_F_SCANOUT) != 0) {
    return RKG_DISP_FLIP_C_MAIN;
  }
  if ((PrivFlags & RKG_ALLOC_PRIV_F_DISPLAYABLE) != 0) {
    return RKG_DISP_FLIP_C_DISPLAYABLE;
  }
  return RKG_DISP_FLIP_C_OTHER;
}

// 这个窗口有没有 AFBC 解码器：VOP2 的四个 Cluster 窗口（CLUSTER0～3）都有，Esmart 窗口按线性读
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:392-397]。CLUSTER0 归 VP0，目标 2（DP）的桌面窗口用它。
uint32_t
RkgDispCalcWinHasAfbc (uint32_t Window)
{
  return (Window == RKG_DISP_WIN_CLUSTER0 || Window == RKG_DISP_WIN_CLUSTER1 || Window == RKG_DISP_WIN_CLUSTER2 ||
          Window == RKG_DISP_WIN_CLUSTER3)
             ? 1u
             : 0u;
}

// 两个口的桌面窗口与第一层叠加窗口能不能扫 10 位 RGB：RK3588 的 VOP2 上 10 位 RGB 只能按 AFBC 扫
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:392-397]，AFBC 解码器只在 Cluster 窗口里（Esmart 窗口的
// 修饰符表只有线性 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1128、1203]）。本驱动用作桌面窗口的 Cluster
// 是 CLUSTER1～3：桌面记录（DeskWin）里没有 CLUSTER0（它归 VP0，是目标 2 的桌面窗口，不属于两个口的记录），所以这里
// 不认 CLUSTER0。翻页核对用在任一个扫描窗口上（含 CLUSTER0）时按 RkgDispCalcWinHasAfbc 判；叠加窗口那一件按同一
// 个函数判，因为 CLUSTER0 可以是第二个口的第一层叠加窗口。
static uint32_t
RkgDispCalcWinScans10Bit (uint32_t Window)
{
  return (Window == RKG_DISP_WIN_CLUSTER1 || Window == RKG_DISP_WIN_CLUSTER2 || Window == RKG_DISP_WIN_CLUSTER3)
             ? 1u
             : 0u;
}

// 两个口的桌面窗口都是 Cluster 窗口时返回 1，qai.c 据此在适配器私有信息里置
// RKGPU_ADAPTER_HW_F_AFBC_SCANOUT，用户态按它决定 dwm 主表面按 AFBC 还是线性建（VOP2 只在 Cluster 窗口解
// AFBC，Esmart 窗口按线性读）。DeskWin 是 RKG_DISP.DeskWin[口] 的记录（RKG_DISP_WIN_*）；任一口不是 Cluster
// 时返回 0，BadPort 给第一个不满足的口号（可为 NULL）。本驱动用作桌面或叠加的 Cluster 窗口是 CLUSTER1～3，
// 判定与 10 位源模式的门控用同一个函数。任意 IRQL，纯函数。
uint32_t
RkgDispCalcAfbcScanout (uint32_t DeskWin0, uint32_t DeskWin1, uint32_t *BadPort)
{
  if (RkgDispCalcWinScans10Bit(DeskWin0) == 0u) {
    if (BadPort != NULL) {
      *BadPort = RKG_DISP_PORT0;
    }
    return 0u;
  }
  if (RkgDispCalcWinScans10Bit(DeskWin1) == 0u) {
    if (BadPort != NULL) {
      *BadPort = RKG_DISP_PORT1;
    }
    return 0u;
  }
  return 1u;
}

// 应用的可显示缓冲能不能按 AFBC 建：每个有叠加池的口，池的第一层叠加窗口都是 Cluster 窗口时返回 1，qai.c 据此置
// RKGPU_ADAPTER_HW_F_AFBC_OVL_SCANOUT。dwm 把应用的全屏缓冲先放到叠加平面，由第一层叠加窗口扫描；VOP2 只在
// Cluster 窗口解 AFBC。没有叠加池的口（Pool 为 0：开关 Mpo = 0、池不可用或只有桌面）不设条件，那时应用缓冲只走
// 层 0，由桌面窗口扫描，归 RkgDispCalcAfbcScanout 管。Pool0/Pool1 是两个口有没有池，OverWin0/OverWin1 是池的
// 第一层叠加窗口（RKG_DISP_WIN_*，Pool 为 0 时不读；CLUSTER0 的编号是 0，所以有无池单独传）。按口号从小到大判，
// 返回 0 时 BadPort、BadWin 给第一个不满足的口与它的叠加窗口（都可为 NULL）。任意 IRQL，纯函数。
// 判据用 RkgDispCalcWinHasAfbc（四个 Cluster 都认）：目标 2 不在已提交拓扑时 CLUSTER0 归第二个口、作它的第一层
// 叠加窗口，那时应用缓冲按 AFBC 建就能进叠加层。桌面那几格仍按 RkgDispCalcWinScans10Bit 判，不认它。
uint32_t
RkgDispCalcAfbcOverlayScanout (uint32_t Pool0, uint32_t OverWin0, uint32_t Pool1, uint32_t OverWin1,
                               uint32_t *BadPort, uint32_t *BadWin)
{
  const uint32_t Pool[RKG_DISP_PORT_COUNT] = { Pool0, Pool1 };
  const uint32_t Win[RKG_DISP_PORT_COUNT] = { OverWin0, OverWin1 };
  uint32_t       Port;

  for (Port = 0; Port < RKG_DISP_PORT_COUNT; Port++) {
    if (Pool[Port] != 0u && RkgDispCalcWinHasAfbc(Win[Port]) == 0u) {
      if (BadPort != NULL) {
        *BadPort = Port;
      }
      if (BadWin != NULL) {
        *BadWin = Win[Port];
      }
      return 0u;
    }
  }
  return 1u;
}

// 一块分配该有的行距。线性取提交模式的行距；AFBC 取 Wb × 64，不与提交模式的行距比（提交模式的行距按
// 256 字节对齐，AFBC 按 16 像素对齐，宽不是 64 的倍数时两者不同）。布局值不是 1 时按线性处理，宽为 0 时返回 0。
uint32_t
RkgDispCalcFlipAllocPitch (uint32_t Layout, uint32_t ModePitch, uint32_t Width)
{
  if (Layout == RKG_DISP_LAYOUT_AFBC) {
    return RkgDispCalcAfbcPitch(Width);
  }
  return ModePitch;
}

// DirectFlipAlloc：把分配记录与提交模式比，返回 RKG_DISP_DFLIP_R_*。记录不可用（宽高行距格式任一为 0）回 RECORD。
// 旋转只影响可显示分配；主表面由 dwm 合成旋转，不受路径旋转影响。
// 10 位：提交模式是 21、22 时，分配格式 31 加 AFBC 且窗口是 Cluster 才放行；线性 31 与格式 35 回
// 10BIT_LINEAR（"10-bit linear cannot be scanned"），31 加 AFBC 但窗口不是 Cluster 返回 10BIT_WINDOW。
// Window 是扫描这块分配的窗口（RKG_DISP_WIN_*，Cluster 取 CLUSTER0～3；CLUSTER0 是目标 2 的桌面窗口）。
// 不是 Cluster 或未知时传一个不是 Cluster 编号的值（Esmart 的编号，或不是任何窗口编号的值，例如 0xFFFFFFFF）；
// 不能传 0：0 是 CLUSTER0。任意 IRQL，纯函数。
uint32_t
RkgDispCalcDirectFlipAlloc (const RKG_DISP_DFLIP_MODE *Mode, const RKG_DISP_FLIP_ALLOC *Alloc, uint32_t Class,
                            uint32_t Window)
{
  uint32_t Expect;
  uint32_t IsCluster;

  if (Mode == NULL || Alloc == NULL) {
    return RKG_DISP_DFLIP_RECORD;
  }
  // 记录没填：不知道分配的真实尺寸与格式，不能判不兼容（判错会冻结桌面）。
  if (Alloc->Width == 0 || Alloc->Height == 0 || Alloc->Pitch == 0 || Alloc->Format == 0) {
    return RKG_DISP_DFLIP_RECORD;
  }
  if (Alloc->Width != Mode->Width) {
    return RKG_DISP_DFLIP_W;
  }
  if (Alloc->Height != Mode->Height) {
    return RKG_DISP_DFLIP_H;
  }
  // 行距按布局核。AFBC 分配的行距是 Wb × 64，与提交模式按 256 字节对齐的行距不是一回事（宽不是 64 的
  // 倍数时两者不同），所以 AFBC 不与提交模式的行距比。Expect 为 0（宽不可用）时同样判行距不符。
  Expect = RkgDispCalcFlipAllocPitch(Alloc->Layout, Mode->Pitch, Mode->Width);
  if (Expect == 0u || Alloc->Pitch != Expect) {
    return RKG_DISP_DFLIP_PITCH;
  }
  // 10 位：格式 31（A2B10G10R10）只在 AFBC 且 Cluster 窗口上扫；格式 35（A2R10G10B10）只会来自内核自建的
  // 线性标准分配，扫不了。提交模式是 21、22 时，31 加 AFBC 的分配可以与提交模式的 8 位格式不同：VOP2 的
  // 10 位 AFBC 表按分配格式配，提交模式只决定几何与行距。窗口不是 Cluster 时 AFBC 解码器不存在，降级并写原因。
  if (Alloc->Format == RKG_DISP_DFLIP_FMT_10BIT) {
    if (Alloc->Layout != RKG_DISP_LAYOUT_AFBC) {
      return RKG_DISP_DFLIP_10BIT_LINEAR;
    }
    IsCluster = RkgDispCalcWinHasAfbc(Window);
    if (IsCluster == 0u) {
      return RKG_DISP_DFLIP_10BIT_WINDOW;
    }
    if (Mode->Format != RKG_DISP_DFLIP_FMT_10BIT && Mode->Format != RKG_DISP_FMT_A8R8G8B8 &&
        Mode->Format != RKG_DISP_FMT_X8R8G8B8) {
      return RKG_DISP_DFLIP_FMT;
    }
  } else if (Alloc->Format == RKG_DISP_DFLIP_FMT_10BIT_RB) {
    return RKG_DISP_DFLIP_10BIT_LINEAR;
  } else if (Alloc->Format != Mode->Format) {
    return RKG_DISP_DFLIP_FMT;
  }
  if (Mode->Rotation != RKG_DISP_DFLIP_ROT_IDENTITY && Class == RKG_DISP_FLIP_C_DISPLAYABLE) {
    return RKG_DISP_DFLIP_ROT;
  }
  return RKG_DISP_DFLIP_OK;
}

// 分类名（"dwm primary surface" / "displayable allocation" / "other"）、降级原因名与计数格后缀（英文）。
const char *
RkgDispCalcFlipClassName (uint32_t Class)
{
  switch (Class) {
    case RKG_DISP_FLIP_C_MAIN:
      return "dwm primary surface";
    case RKG_DISP_FLIP_C_DISPLAYABLE:
      return "displayable allocation";
    default:
      return "other";
  }
}

const char *
RkgDispCalcFlipDownReasonName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_DFLIP_OK:
      return "ok";
    case RKG_DISP_DFLIP_RECORD:
      return "allocation record is not usable";
    case RKG_DISP_DFLIP_W:
      return "allocation width differs from the committed mode";
    case RKG_DISP_DFLIP_H:
      return "allocation height differs from the committed mode";
    case RKG_DISP_DFLIP_PITCH:
      return "allocation pitch differs from the committed mode";
    case RKG_DISP_DFLIP_FMT:
      return "allocation format differs from the committed mode";
    case RKG_DISP_DFLIP_ROT:
      return "displayable allocation with a rotated path";
    case RKG_DISP_DFLIP_10BIT_LINEAR:
      return "10-bit linear cannot be scanned";
    case RKG_DISP_DFLIP_10BIT_WINDOW:
      return "10-bit afbc needs a cluster window";
    default:
      return "unknown";
  }
}

// 计数格后缀（ddi.c 拼成 downgrade_<key>）；与原因名分开，键名只用小写字母与下划线。
const char *
RkgDispCalcFlipDownKey (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_DFLIP_RECORD:
      return "record";
    case RKG_DISP_DFLIP_W:
      return "width";
    case RKG_DISP_DFLIP_H:
      return "height";
    case RKG_DISP_DFLIP_PITCH:
      return "pitch";
    case RKG_DISP_DFLIP_FMT:
      return "format";
    case RKG_DISP_DFLIP_ROT:
      return "rotation";
    case RKG_DISP_DFLIP_10BIT_LINEAR:
      return "10bit_linear";
    case RKG_DISP_DFLIP_10BIT_WINDOW:
      return "10bit_window";
    default:
      return "unknown";
  }
}

// ---- 绑定、换窗与"在等"结束时按布局选表 -----------------------------------------------------------------------------
// 本口当前布局是 AFBC 时，AFBC 只整幅扫：缓冲宽高等于新几何才按 AFBC 表打开；不等时先不开图层，
// 等下一帧送来匹配的缓冲（调用方写原因）。当前布局是线性（含未记录 0）时按线性表打开，几何由线性表自己写。
// 端口只做范围核对：0、1 之外不猜，回 HOLD。纯函数，不访问硬件、不拿锁，任意 IRQL。
uint32_t
RkgDispCalcDeskOpenPlan (uint32_t CurLayout, uint32_t WidthEqual, uint32_t HeightEqual, uint32_t Port)
{
  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_DESK_OPEN_HOLD;
  }
  if (CurLayout == RKG_DISP_LAYOUT_AFBC) {
    return (WidthEqual != 0u && HeightEqual != 0u) ? RKG_DISP_DESK_OPEN_AFBC : RKG_DISP_DESK_OPEN_HOLD;
  }
  if (CurLayout == RKG_DISP_LAYOUT_LINEAR) {
    return RKG_DISP_DESK_OPEN_LINEAR;
  }
  return RKG_DISP_DESK_OPEN_HOLD;
}

const char *
RkgDispCalcDeskOpenName (uint32_t How)
{
  switch (How) {
    case RKG_DISP_DESK_OPEN_LINEAR:
      return "open the linear table";
    case RKG_DISP_DESK_OPEN_AFBC:
      return "open the afbc table";
    case RKG_DISP_DESK_OPEN_HOLD:
      return "hold the layer until the next frame";
    default:
      return "unknown";
  }
}

// ---- 桌面窗口写表的窗口几何（线性与 AFBC） --------------------------------------------------------------------------
// AFBC 布局只换格式、AFBC 解码与地址那几格；源矩形、目标矩形与缩放取与线性表同一份窗口几何（RKG_DISP_WIN_GEOM：
// 源宽高、行距、本口有效区与缩放计划）。AFBC 写表（RkgDispCalcMpoClusterAfbcWrites）按源宽高写 ACT_INFO、
// AFBCD_PIC_SIZE 与超块数，按目标矩形写 DSP_INFO、DSP_ST 与 AFBCD_DSP_OFFSET，缩放因子与模式按源与目标矩形算，
// 算式与线性写表相同；这与 Linux vop2_plane_atomic_update 的写法一致（PIC_SIZE 取源的 act_info，DSP_OFFSET 取目标
// 左上角，缩放按源与目标尺寸）。下面三个纯函数给各入口用同一套填法（取几何、填 AFBC 入参、填线性 Cluster 入参；
// Esmart 的 11 笔由 RkgDispCalcLayerWindowWrites 直接收几何），任意 IRQL。

// 翻页写整张表时窗口几何的来源（纯函数，dispout_calc.c）：记录 Rec 可用（缩放计划可用、源宽高与有效区非 0）且源宽高
// 等于窗口记录 WinW×WinH 时取它，行距换成 Pitch，返回 1；否则按 WinW×WinH、Pitch 造 1:1 的几何，返回 0。Out 为空时返回 0。
// 翻页写整张表时的窗口几何：记录可用且源宽高等于窗口记录时取记录（行距换成这块缓冲的行距），否则按窗口记录 1:1。
uint32_t
RkgDispCalcDeskGeomPick (const RKG_DISP_WIN_GEOM *Rec, uint32_t WinW, uint32_t WinH, uint32_t Pitch,
                         RKG_DISP_WIN_GEOM *Out)
{
  if (Out == NULL) {
    return 0u;
  }
  if (Rec != NULL && Rec->Plan.Result == RKG_DISP_SCALE_OK && Rec->SrcW != 0u && Rec->SrcH != 0u &&
      Rec->DstW != 0u && Rec->DstH != 0u && Rec->SrcW == WinW && Rec->SrcH == WinH) {
    *Out = *Rec;
    Out->Pitch = Pitch;
    return 1u;
  }
  RkgDispCalcGeomIdentity(WinW, WinH, Pitch, Out);
  return 0u;
}

// 桌面整表这一次怎样用读到的窗口几何记录，返回 RKG_DISP_DESK_USE_*。Got = 读记录的结论（RKG_DISP_DESK_GEOM_*）；
// BusyAsNone 非 0 时，正赶上改写按没有记录处理（按窗口记录 1:1）。蓝屏一支传 1：别的处理器停在记录两次序号自增之间时，
// 序号不会再回到偶数，按改写中拒绝就是这个目标整次没有蓝屏画面；按 1:1 时画面仍然可见，带缩放的桌面按源尺寸显示在
// 左上角。每帧翻页传 0：这一帧不排，下一帧再排。无法识别的结论按拒绝。
uint32_t
RkgDispCalcDeskGeomUse (uint32_t Got, uint32_t BusyAsNone)
{
  switch (Got) {
    case RKG_DISP_DESK_GEOM_OK:
      return RKG_DISP_DESK_USE_REC;
    case RKG_DISP_DESK_GEOM_NONE:
      return RKG_DISP_DESK_USE_IDENT;
    case RKG_DISP_DESK_GEOM_BUSY:
      return (BusyAsNone != 0u) ? RKG_DISP_DESK_USE_IDENT : RKG_DISP_DESK_USE_REJECT;
    default:
      return RKG_DISP_DESK_USE_REJECT;
  }
}

// 由窗口几何填 AFBC 写表的几何入参（纯函数，dispout_calc.c）：缓冲宽高取 BufW/BufH，源宽高取几何的源宽高，屏宽高取
// 本口有效区，目标矩形取缩放计划的矩形，隔行取取计划的档位；口径与第一个口 CLUSTER2 桌面的线性写表相同。
// 窗口、格式、读通道号、地址与电源不访问。几何为空、缩放计划不可用或源宽高为 0 时几何几格清 0、返回 0（写表按矩形拒绝）。
// 由窗口几何填 AFBC 写表的几何入参，口径与下面的线性入参相同：
// 屏宽高 = 本口有效区，源 = 几何的源宽高，目标矩形 = 缩放计划的矩形，隔行取 = 计划的档位。缓冲宽高取分配
// （AFBC 写表要求它等于源宽高，不等时按整幅扫拒绝）。1:1 的几何（RkgDispCalcGeomIdentity）填出的值与按源宽高
// 逐格手填的相同。
uint32_t
RkgDispCalcDeskAfbcGeom (const RKG_DISP_WIN_GEOM *Geom, uint32_t BufW, uint32_t BufH, RKG_DISP_MPO_CL_AFBC_IN *In)
{
  if (In == NULL) {
    return 0u;
  }
  In->BufW = BufW;
  In->BufH = BufH;
  In->SrcW = 0u;
  In->SrcH = 0u;
  In->ScreenW = 0u;
  In->ScreenH = 0u;
  In->DstLeft = 0;
  In->DstTop = 0;
  In->DstRight = 0;
  In->DstBottom = 0;
  In->Skip = RKG_DISP_SCALE_SKIP_NONE;
  if (Geom == NULL || Geom->Plan.Result != RKG_DISP_SCALE_OK || Geom->SrcW == 0u || Geom->SrcH == 0u) {
    return 0u;
  }
  In->SrcW = Geom->SrcW;
  In->SrcH = Geom->SrcH;
  In->ScreenW = Geom->DstW;
  In->ScreenH = Geom->DstH;
  In->DstLeft = (int32_t)Geom->Plan.DstX;
  In->DstTop = (int32_t)Geom->Plan.DstY;
  In->DstRight = (int32_t)(Geom->Plan.DstX + Geom->Plan.DstW);
  In->DstBottom = (int32_t)(Geom->Plan.DstY + Geom->Plan.DstH);
  In->Skip = Geom->Plan.Skip;
  return 1u;
}

// 线性表（Esmart 11 笔、Cluster 13 笔）与 AFBC 表取同一份窗口几何：翻页与慢路径写整张线性表时也按本口的窗口几何
// 记录（RkgDispCalcDeskGeomPick）写源矩形、目标矩形与缩放，与 AFBC 表相同；RKG_DISP_DESK_BUF 的 Width/Height
// 是窗口记录的源宽高，目标矩形取记录的缩放计划，只在没有记录或记录对不上时与源宽高相同（1:1）。
// 由窗口几何填线性 Cluster 写表的几何入参（纯函数，dispout_calc.c）：行距取几何的行距，屏宽高取本口有效区，源矩形
// (0, 0, 源宽, 源高)，目标矩形取缩放计划的矩形（左上角与右下角），隔行取取计划的档位；口径与第一个口 CLUSTER2 桌面
// 的线性写表相同。窗口、格式、读通道号、地址与电源不访问。几何为空、缩放计划不可用或源宽高为 0 时几何几格清 0、返回 0
// （写表按矩形拒绝）。第二个口绑定 Cluster 桌面与翻页写整张线性表都用它。
// 由窗口几何填线性 Cluster 写表（13 笔，RkgDispCalcMpoClusterOpenWrites）的几何入参，口径与上面的 AFBC 入参相同：
// 行距 = 几何的行距，屏宽高 = 本口有效区，
// 源矩形 = (0, 0, 源宽, 源高)，目标矩形 = 缩放计划的矩形（左上角与右下角都填）。写表按目标矩形的左上角写 DSP_ST、
// 按右下角减左上角写 DSP_INFO 与缩放因子：居中与保持宽高比时左上角不在原点，缺了左上角，DSP_ST 写成 0、DSP_INFO
// 的宽高多出左上角的偏移。隔行取 = 计划的档位。1:1 的几何（RkgDispCalcGeomIdentity）填出的值与按源宽高逐格手填的相同。
uint32_t
RkgDispCalcDeskLinearGeom (const RKG_DISP_WIN_GEOM *Geom, RKG_DISP_MPO_CL_IN *In)
{
  if (In == NULL) {
    return 0u;
  }
  In->Pitch = 0u;
  In->ScreenW = 0u;
  In->ScreenH = 0u;
  In->SrcLeft = 0;
  In->SrcTop = 0;
  In->SrcRight = 0;
  In->SrcBottom = 0;
  In->DstLeft = 0;
  In->DstTop = 0;
  In->DstRight = 0;
  In->DstBottom = 0;
  In->Skip = RKG_DISP_SCALE_SKIP_NONE;
  if (Geom == NULL || Geom->Plan.Result != RKG_DISP_SCALE_OK || Geom->SrcW == 0u || Geom->SrcH == 0u) {
    return 0u;
  }
  In->Pitch = Geom->Pitch;
  In->ScreenW = Geom->DstW;
  In->ScreenH = Geom->DstH;
  In->SrcRight = (int32_t)Geom->SrcW;
  In->SrcBottom = (int32_t)Geom->SrcH;
  In->DstLeft = (int32_t)Geom->Plan.DstX;
  In->DstTop = (int32_t)Geom->Plan.DstY;
  In->DstRight = (int32_t)(Geom->Plan.DstX + Geom->Plan.DstW);
  In->DstBottom = (int32_t)(Geom->Plan.DstY + Geom->Plan.DstH);
  In->Skip = Geom->Plan.Skip;
  return 1u;
}

// ---- 翻页诊断的纯函数（记录结构在 dispout.h；单测 H24） -------------------------------------------------------------
// TraceFill：把一次翻页的判定输入填成一条环形记录（纯函数，单测 H24 按开发板输入核对）。字段取值见结构注释。
// 把一次翻页的判定输入填成一条环形记录。Alloc 为 NULL（拒绝路径）时私有标志、标准类型、段集合与驻留段
// 都记 0——拒绝发生在按分配核对之前，没有分配记录可读。Layer 是多平面叠加的层号（桌面层 0，叠加层 1、2），
// Window 是这一层写的窗口（RKG_DISP_WIN_*，没有可记的窗口时 0）；两者都只截低 8 位照记。
void
RkgDispCalcFlipTraceFill (RKG_DISP_FLIP_TRACE_ENTRY *Entry, uint32_t Seq, uint64_t Handle, uint64_t Pa, uint32_t OwnerPid,
                          uint32_t Source, uint32_t Layer, uint32_t Window, uint32_t Class,
                          const RKG_DISP_FLIP_ALLOC *Alloc, uint8_t Flags)
{
  uint32_t i;

  if (Entry == NULL) {
    return;
  }
  Entry->Handle = Handle;
  Entry->Pa = Pa;
  Entry->Seq = Seq;
  Entry->OwnerPid = OwnerPid;
  Entry->Source = (uint16_t)Source;
  Entry->Class = (uint8_t)Class;
  Entry->PrivFlags = (Alloc != NULL) ? (uint8_t)Alloc->PrivFlags : 0u;
  Entry->StdType = (Alloc != NULL) ? (uint8_t)Alloc->StdType : 0u;
  Entry->ResSeg = (Alloc != NULL) ? (uint8_t)Alloc->ResSeg : 0u;
  Entry->SegSet = (Alloc != NULL) ? (uint8_t)Alloc->SegSet : 0u;
  Entry->Flags = Flags;
  Entry->Layer = (uint8_t)Layer;
  Entry->Window = (uint8_t)Window;
  for (i = 0; i < sizeof(Entry->Pad); i++) {
    Entry->Pad[i] = 0u;
  }
}

// TransRecord：这一源的分类从 Prev 变到 Cur 时要不要记一条转变（含第一条：Prev = NONE）。纯函数。
// 转变表只记分类真的变了的那次（含每源第一条：NONE → 当前分类）。dwm 合成时一直是主表面，
// 直接翻转发生的那刻变成可显示分配——转变表就是为这一眼准备的。
uint32_t
RkgDispCalcFlipTransRecord (uint32_t Prev, uint32_t Cur)
{
  return (Prev != Cur) ? 1u : 0u;
}

// 叠加层上一个分类的存放口径：RKG_DISP 整块分配时清零，叠加层的"上一个分类"数组没有另做初始化，所以存"分类 + 1"，
// 0 表示该（源、层）还没有翻过页。OvLastPrev 把存的值换回分类（0 → RKG_DISP_FLIP_CLASS_NONE），OvLastStore 反过来。
uint32_t
RkgDispCalcFlipOvLastPrev (uint32_t Stored)
{
  return (Stored == 0u) ? RKG_DISP_FLIP_CLASS_NONE : (Stored - 1u);
}

uint32_t
RkgDispCalcFlipOvLastStore (uint32_t Class)
{
  return Class + 1u;
}

// TraceClassName：转储日志里的分类名（含 "rejected"）。
// 转储日志里的分类名（拒绝路径打 "rejected"，环形里也用它区分拒绝与正常分类）。
const char *
RkgDispCalcFlipTraceClassName (uint32_t Class)
{
  if (Class == RKG_DISP_FLIP_TF_CLASS_REJECT) {
    return "rejected";
  }
  return RkgDispCalcFlipClassName(Class);
}

// TransPrevName：转变行里"上一个分类"的名字。该（源、层）第一次翻页时上一个分类是 NONE：叠加层写 "none"；
// 层 0 照旧写 "other"（层 0 的转变行从有转变表起就这样写，模块文档与以往的开发板记录按 "other -> dwm primary
// surface" 判读，保持不变）。
const char *
RkgDispCalcFlipTransPrevName (uint32_t Layer, uint32_t Prev)
{
  if (Prev == RKG_DISP_FLIP_CLASS_NONE && Layer != 0u) {
    return "none";
  }
  return RkgDispCalcFlipTraceClassName(Prev);
}

// CountsLine：停设备的 "disp flip counts" 行。返回 1 = 要写这一行：只看翻页诊断开关（TraceOn），与 Present 调用次数无关
// ——dwm 的帧走第 3 版多平面翻页时没有 Present 调用，"disp present counts" 行不出现，分类计数要靠这一行读出。
// 开关关时返回 0、Out 全 0：叠加层的分类只在开关开着时才数，关着时不写这一行。
// Out 的顺序：层 0、层 1、层 2，每层依次是 dwm 主表面、可显示分配、其它（格名见 RkgDispCalcFlipCountKey）。
uint32_t
RkgDispCalcFlipCountsLine (uint32_t TraceOn, const uint32_t Layer0[RKG_DISP_FLIP_COUNT_CLASSES],
                           const uint32_t Overlay[RKG_DISP_FLIP_TRACE_LAYERS - 1u][RKG_DISP_FLIP_COUNT_CLASSES],
                           uint32_t Out[RKG_DISP_FLIP_COUNT_CELLS])
{
  uint32_t L;
  uint32_t C;

  if (Out == NULL) {
    return 0u;
  }
  for (C = 0; C < RKG_DISP_FLIP_COUNT_CELLS; C++) {
    Out[C] = 0u;
  }
  if (TraceOn == 0u || Layer0 == NULL || Overlay == NULL) {
    return 0u;
  }
  for (C = 0; C < RKG_DISP_FLIP_COUNT_CLASSES; C++) {
    Out[C] = Layer0[C];
  }
  for (L = 1; L < RKG_DISP_FLIP_TRACE_LAYERS; L++) {
    for (C = 0; C < RKG_DISP_FLIP_COUNT_CLASSES; C++) {
      Out[L * RKG_DISP_FLIP_COUNT_CLASSES + C] = Overlay[L - 1u][C];
    }
  }
  return 1u;
}

// CountKey："disp flip counts" 行的格名（英文），下标同 RkgDispCalcFlipCountsLine 的 Out。越界返回 "unknown"。
const char *
RkgDispCalcFlipCountKey (uint32_t Cell)
{
  static const char *const Keys[RKG_DISP_FLIP_COUNT_CELLS] = {
    "layer0_dwm_primary", "layer0_displayable", "layer0_other",
    "layer1_dwm_primary", "layer1_displayable", "layer1_other",
    "layer2_dwm_primary", "layer2_displayable", "layer2_other",
  };

  return (Cell < RKG_DISP_FLIP_COUNT_CELLS) ? Keys[Cell] : "unknown";
}

// ---- Gamma 查找表的打包与装表计划（DSP-CLR-LUT） -----------------------------------------------------------------------
// Pack：三个 10 位通道按 R[9:0]、G[19:10]、B[29:20] 拼成一项；超过 10 位的部分截掉。
// Plan：按（端口，端口是否可用）给出目标 VP、LUT_PORT_SEL [13:12] 的值与掩码、DSP_CTRL 的两位。
// 返回 RKG_DISP_GAMMA_OK 或拒绝原因；拒绝时 Out 清零。
// Sel：把计划里的端口选择值写进读回的 LUT_PORT_SEL，只改 [13:12]，其它位保留。执行层与单测都调它。
// 一项 32 位：R [9:0]、G [19:10]、B [29:20]。高位不是本通道的，输入超过 10 位的部分截掉，不夹到 0x3FF。
uint32_t
RkgDispCalcGammaPack (uint32_t R, uint32_t G, uint32_t B)
{
  return ((R << RKG_DISP_GAMMA_LUT_R_SHIFT) & RKG_DISP_GAMMA_LUT_R_MASK) |
         ((G << RKG_DISP_GAMMA_LUT_G_SHIFT) & RKG_DISP_GAMMA_LUT_G_MASK) |
         ((B << RKG_DISP_GAMMA_LUT_B_SHIFT) & RKG_DISP_GAMMA_LUT_B_MASK);
}

// 装表计划。端口号越界回 BAD_PORT；PortMask 不含这个口回 PORT_OFF；其余情况按端口表的 Vp 给出计划。
// LUT_PORT_SEL 的 [13:12] 写 VP 号，其它位由调用方读改写保留。
uint32_t
RkgDispCalcGammaPlan (uint32_t Port, uint32_t PortUsable, RKG_DISP_GAMMA_PLAN *Out)
{
  if (Out == NULL) {
    return RKG_DISP_GAMMA_BAD_ARG;
  }
  Out->Vp = 0;
  Out->LutPortSel = 0;
  Out->LutPortSelMask = RKG_DISP_VOP2_LUT_PORT_SEL_MASK;
  Out->DspCtrlEn = RKG_DISP_VOP2_VP_DSP_LUT_EN;
  Out->DspCtrlUpdate = RKG_DISP_VOP2_VP_DSP_GAMMA_UPDATE;
  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_GAMMA_BAD_PORT;
  }
  if (PortUsable == 0u) {
    return RKG_DISP_GAMMA_PORT_OFF;
  }
  Out->Vp = RkgDispPortHw[Port].Vp;
  Out->LutPortSel = Out->Vp;
  return RKG_DISP_GAMMA_OK;
}

// 选端口：把计划里的端口选择值写进读回的 LUT_PORT_SEL，只改 [13:12]，其它位保留。
// 执行层与单测都调这一个函数，测试不另算驱动的读改写表达式。
uint32_t
RkgDispCalcGammaSel (uint32_t Old, const RKG_DISP_GAMMA_PLAN *Plan)
{
  if (Plan == NULL) {
    return Old;
  }
  return (Old & ~Plan->LutPortSelMask) |
         ((Plan->LutPortSel << RKG_DISP_VOP2_LUT_PORT_SEL_SHIFT) & Plan->LutPortSelMask);
}

// 结果码的英文名（日志与 gpudiag 共用同一套说法）。
const char *
RkgDispCalcGammaResultName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_GAMMA_OK:
      return "installed";
    case RKG_DISP_GAMMA_BAD_PORT:
      return "port number out of range";
    case RKG_DISP_GAMMA_PORT_OFF:
      return "port not in the port mask";
    case RKG_DISP_GAMMA_STANDBY:
      return "port is in standby (clone mode)";
    case RKG_DISP_GAMMA_BAD_ARG:
      return "null argument";
    case RKG_DISP_GAMMA_OFF_OK:
      return "table off";
    case RKG_DISP_GAMMA_SWITCH_OFF:
      return "GammaLut is 0";
    case RKG_DISP_GAMMA_NO_WINDOW:
      return "gamma LUT window not mapped";
    case RKG_DISP_GAMMA_BAD_ENTRIES:
      return "entry count is not 1024";
    case RKG_DISP_GAMMA_CFG_TIMEOUT:
      return "CFG_DONE did not self clear";
    case RKG_DISP_GAMMA_DSP_READBACK:
      return "DSP_CTRL readback changed other bits";
    case RKG_DISP_GAMMA_BAD_EVENT:
      return "event number out of range";
    default:
      return "unknown";
  }
}

// ---- 装表与关表的时机（单测 D52） -----------------------------------------------------------------------------------
// 装表与关表的时机。按（事件 RKG_DISP_GAMMA_EV_*，端口，端口状态）给处置 RKG_DISP_GAMMA_ACT_* 与原因，
// 返回 RKG_DISP_GAMMA_OK；端口号越界回 BAD_PORT、事件号越界回 BAD_EVENT、空指针回 BAD_ARG，三种情况 Out 清零。
// EventName/ActionName/WhyName 给日志用的英文名，不认识的值返回 "unknown"。
// 输入（事件，端口，端口状态），输出四种处置之一：重装、关表、不动、延后。判断全在这里，执行层只照做。
// "这个口的表要开着"看 On 与 Pending：On = 斜坡要求表参与输出（装上一层记 1、关表记 0），Pending = 上一次延后
// 留下的重装请求。Installed 只说明缓存里有表可装，不说明要装：缺省斜坡时表关着，缓存里仍是上一次的表。
// 共用的理由：
//   * 端口不在 PortMask 里或 Gamma 窗口没映射：任何事件都不写，回不动。
//   * 要装、但目标 VP 在待机：写不进去（待机的口不取影子寄存器），回延后并记请求。
// 事件与各自的口：
//   * 第二个口点亮、第二个口关输出只影响端口 1；第一口整组写回的三种只影响端口 0。
//   * 换模式成功、显示器电源恢复两个口都发。
//   * 停止设备两个口都关：交回固件之前表不能留着（快照里 bit28 是 0，留着也没人维护）。
uint32_t
RkgDispCalcGammaEvent (uint32_t Event, uint32_t Port, const RKG_DISP_GAMMA_STATE *State, RKG_DISP_GAMMA_DECISION *Out)
{
  uint32_t Want;

  if (Out == NULL) {
    return RKG_DISP_GAMMA_BAD_ARG;
  }
  // 先清零再判 State：头文件承诺三种拒绝都把 Out 清零，State 为空时也要兑现。
  Out->Action = RKG_DISP_GAMMA_ACT_NONE;
  Out->Why = RKG_DISP_GAMMA_WHY_NONE;
  Out->KeepWant = 0;
  if (State == NULL) {
    return RKG_DISP_GAMMA_BAD_ARG;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_GAMMA_BAD_PORT;
  }
  if (Event >= RKG_DISP_GAMMA_EV_COUNT) {
    return RKG_DISP_GAMMA_BAD_EVENT;
  }
  // 端口不可用：没有可写的口（或窗口没映射），任何事件都不动作。
  if (State->Usable == 0u) {
    Out->Why = RKG_DISP_GAMMA_WHY_NOT_USABLE;
    return RKG_DISP_GAMMA_OK;
  }
  // Want 在这里只表示"这个口有一套要用的表"。
  Want = ((State->On != 0u) || (State->Pending != 0u)) ? 1u : 0u;

  switch (Event) {
    case RKG_DISP_GAMMA_EV_PORT1_LIT:
      // 第二个口点亮：上一次关输出时关掉的表装回去。没装过表就不装（缺省斜坡时表关着）。
      if (Port != RKG_DISP_PORT1) {
        Out->Why = RKG_DISP_GAMMA_WHY_OTHER_PORT;
        return RKG_DISP_GAMMA_OK;
      }
      if (Want == 0u || State->Installed == 0u) {
        Out->Why = RKG_DISP_GAMMA_WHY_NO_TABLE;
        return RKG_DISP_GAMMA_OK;
      }
      if (State->Standby != 0u) {
        Out->Action = RKG_DISP_GAMMA_ACT_DEFER;
        Out->Why = RKG_DISP_GAMMA_WHY_STANDBY;
        return RKG_DISP_GAMMA_OK;
      }
      Out->Action = RKG_DISP_GAMMA_ACT_INSTALL;
      Out->Why = RKG_DISP_GAMMA_WHY_LIT;
      return RKG_DISP_GAMMA_OK;

    case RKG_DISP_GAMMA_EV_MODESET_OK:
      // 换模式成功：换模式重写了本口 VP 的 DSP_CTRL（时序与 standby 位），在用的表要按新状态重新装上。
      if (Want == 0u || State->Installed == 0u) {
        Out->Why = RKG_DISP_GAMMA_WHY_NO_TABLE;
        return RKG_DISP_GAMMA_OK;
      }
      if (State->Standby != 0u) {
        Out->Action = RKG_DISP_GAMMA_ACT_DEFER;
        Out->Why = RKG_DISP_GAMMA_WHY_STANDBY;
        return RKG_DISP_GAMMA_OK;
      }
      Out->Action = RKG_DISP_GAMMA_ACT_INSTALL;
      Out->Why = RKG_DISP_GAMMA_WHY_LIT;
      return RKG_DISP_GAMMA_OK;

    case RKG_DISP_GAMMA_EV_MODESET_FAIL:
    case RKG_DISP_GAMMA_EV_RESTORE_RETRY:
      // 第一个口的整组写回（换模式失败、10 秒重写回）：写回把 DSP_CTRL 按快照写了，快照里 bit28 是 0，
      // 所以在用的表要重装。只写第一个口，第二个口的事件在这里不动。
      if (Port != RKG_DISP_PORT0) {
        Out->Why = RKG_DISP_GAMMA_WHY_OTHER_PORT;
        return RKG_DISP_GAMMA_OK;
      }
      if (Want == 0u) {
        Out->Why = RKG_DISP_GAMMA_WHY_ALREADY_OFF;
        return RKG_DISP_GAMMA_OK;
      }
      if (State->Installed == 0u) {
        Out->Why = RKG_DISP_GAMMA_WHY_NO_TABLE;
        return RKG_DISP_GAMMA_OK;
      }
      if (State->Standby != 0u) {
        Out->Action = RKG_DISP_GAMMA_ACT_DEFER;
        Out->Why = RKG_DISP_GAMMA_WHY_STANDBY;
        return RKG_DISP_GAMMA_OK;
      }
      Out->Action = RKG_DISP_GAMMA_ACT_INSTALL;
      Out->Why = RKG_DISP_GAMMA_WHY_RESTORE;
      return RKG_DISP_GAMMA_OK;

    case RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED:
      // 10 秒重写回那一笔没自清（这时多半没有垂直同步）：表随写回关掉了，但这一刻装表的提交同样不会自清，持锁写
      // 1024 项再等满预算也装不上。在用的表只记请求，下一次点亮或换模式再装；表本来就不用时不记，免得把关掉的表装回去。
      if (Port != RKG_DISP_PORT0) {
        Out->Why = RKG_DISP_GAMMA_WHY_OTHER_PORT;
        return RKG_DISP_GAMMA_OK;
      }
      if (Want == 0u) {
        Out->Why = RKG_DISP_GAMMA_WHY_ALREADY_OFF;
        return RKG_DISP_GAMMA_OK;
      }
      if (State->Installed == 0u) {
        Out->Why = RKG_DISP_GAMMA_WHY_NO_TABLE;
        return RKG_DISP_GAMMA_OK;
      }
      Out->Action = RKG_DISP_GAMMA_ACT_DEFER;
      Out->Why = RKG_DISP_GAMMA_WHY_UNCOMMITTED;
      return RKG_DISP_GAMMA_OK;

    case RKG_DISP_GAMMA_EV_POWER_ON:
      // 显示器电源恢复：口重新点亮，在用的表装回去。电源恢复失败、口停在待机时延后。
      if (Want == 0u || State->Installed == 0u) {
        Out->Why = RKG_DISP_GAMMA_WHY_NO_TABLE;
        return RKG_DISP_GAMMA_OK;
      }
      if (State->Standby != 0u) {
        Out->Action = RKG_DISP_GAMMA_ACT_DEFER;
        Out->Why = RKG_DISP_GAMMA_WHY_STANDBY;
        return RKG_DISP_GAMMA_OK;
      }
      Out->Action = RKG_DISP_GAMMA_ACT_INSTALL;
      Out->Why = RKG_DISP_GAMMA_WHY_LIT;
      return RKG_DISP_GAMMA_OK;

    case RKG_DISP_GAMMA_EV_STOP:
      // 停止设备：交回固件之前关两个口的表。待机不延后：这次关掉就是终态，写不进去时由执行层记原因。
      if (State->On == 0u) {
        Out->Why = RKG_DISP_GAMMA_WHY_ALREADY_OFF;
        return RKG_DISP_GAMMA_OK;
      }
      Out->Action = RKG_DISP_GAMMA_ACT_OFF;
      Out->Why = RKG_DISP_GAMMA_WHY_STOP;
      return RKG_DISP_GAMMA_OK;

    case RKG_DISP_GAMMA_EV_PORT1_OFF:
      // 第二个口关输出：在 VP1 进待机之前关表，免得下一次会话接着用这张表。口还会再点亮，记着重装请求。
      if (Port != RKG_DISP_PORT1) {
        Out->Why = RKG_DISP_GAMMA_WHY_OTHER_PORT;
        return RKG_DISP_GAMMA_OK;
      }
      if (State->On == 0u) {
        Out->Why = RKG_DISP_GAMMA_WHY_ALREADY_OFF;
        return RKG_DISP_GAMMA_OK;
      }
      if (State->Standby != 0u) {
        Out->Action = RKG_DISP_GAMMA_ACT_DEFER;
        Out->Why = RKG_DISP_GAMMA_WHY_STANDBY;
        return RKG_DISP_GAMMA_OK;
      }
      Out->Action = RKG_DISP_GAMMA_ACT_OFF;
      Out->Why = RKG_DISP_GAMMA_WHY_PORT_OFF;
      Out->KeepWant = 1;
      return RKG_DISP_GAMMA_OK;

    default:
      Out->Why = RKG_DISP_GAMMA_WHY_NONE;
      return RKG_DISP_GAMMA_OK;
  }
}

// 事件、处置、原因的英文名（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcGammaEventName (uint32_t Event)
{
  switch (Event) {
    case RKG_DISP_GAMMA_EV_PORT1_LIT:
      return "port 1 lit";
    case RKG_DISP_GAMMA_EV_MODESET_OK:
      return "mode switch ok";
    case RKG_DISP_GAMMA_EV_MODESET_FAIL:
      return "mode switch failed";
    case RKG_DISP_GAMMA_EV_RESTORE_RETRY:
      return "10 s write back";
    case RKG_DISP_GAMMA_EV_POWER_ON:
      return "monitor power on";
    case RKG_DISP_GAMMA_EV_STOP:
      return "stop device";
    case RKG_DISP_GAMMA_EV_PORT1_OFF:
      return "port 1 off";
    case RKG_DISP_GAMMA_EV_RESTORE_UNCOMMITTED:
      return "10 s write back not committed";
    default:
      return "unknown";
  }
}

const char *
RkgDispCalcGammaActionName (uint32_t Action)
{
  switch (Action) {
    case RKG_DISP_GAMMA_ACT_NONE:
      return "nothing";
    case RKG_DISP_GAMMA_ACT_INSTALL:
      return "reinstall";
    case RKG_DISP_GAMMA_ACT_OFF:
      return "table off";
    case RKG_DISP_GAMMA_ACT_DEFER:
      return "deferred";
    default:
      return "unknown";
  }
}

const char *
RkgDispCalcGammaWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_GAMMA_WHY_NONE:
      return "no reason given";
    case RKG_DISP_GAMMA_WHY_OTHER_PORT:
      return "the event writes the other port";
    case RKG_DISP_GAMMA_WHY_NOT_USABLE:
      return "the port is not reported or the gamma window is not mapped";
    case RKG_DISP_GAMMA_WHY_NO_TABLE:
      return "no gamma table is in use on this port";
    case RKG_DISP_GAMMA_WHY_ALREADY_OFF:
      return "the table is already off";
    case RKG_DISP_GAMMA_WHY_STANDBY:
      return "the video port is in standby, the write would be dropped";
    case RKG_DISP_GAMMA_WHY_RESTORE:
      return "the port 0 write back put dsp_ctrl back to the snapshot, bit 28 is off";
    case RKG_DISP_GAMMA_WHY_LIT:
      return "the port was lit or reprogrammed, the table in use goes back in";
    case RKG_DISP_GAMMA_WHY_PORT_OFF:
      return "the second port stops displaying, the table goes off before vp1 enters standby";
    case RKG_DISP_GAMMA_WHY_STOP:
      return "stop device: the tables are closed before the firmware gets the ports back";
    case RKG_DISP_GAMMA_WHY_UNCOMMITTED:
      return "the port 0 write back did not commit (cfg_done stayed set), the table goes back in at the next mode set";
    default:
      return "unknown";
  }
}

// ---- Gamma 斜坡换算（单测 D53） -------------------------------------------------------------------------------------
// 系统送来的斜坡按 D3DDDI_GAMMARAMP_TYPE 分类型 [SDK: d3dukmdt.h D3DDDI_GAMMARAMP_TYPE]。本批只认两种表：
//   类型 2 RGB256x3x16：三个 256 项 USHORT 通道，相邻两项线性插值到 1024 项；
//   类型 3 DXGI_1：Scale、Offset 两个 RGB 加 1025 个 RGB 控制点，先把 Scale/Offset 作用在输入上，再查曲线插值
//   [SDK: d3dukmdt.h D3DDDI_GAMMA_RAMP_RGB256x3x16、D3DDDI_GAMMA_RAMP_DXGI_1][SDK: d3dkmdt.h D3DKMDT_GAMMA_RAMP]。
// 类型 0、1 是"还没定"/缺省斜坡，驱动关表即可，不算表；类型 4、5 是矩阵，本批不支持；其余值不认识。
// 换算结果固定 1024 项，每项就是查找表的一项（RkgDispCalcGammaPack 的位布局），直接交给装表。
// 本文件不包含 SDK 头，下面三个镜像结构按字节对应 SDK 结构，sizeof 由编译期断言钉住。float 只读 IEEE 754 位型，
// 内核里不做浮点运算；NaN 按 0，正负无穷与负数、大于 1 的数都夹到 [0, 1]。

// SDK 结构的字节数：3 × 256 × USHORT；(2 + 1025) × 3 × 4。

// 1024 项、10 位满量程。

typedef struct _RKG_DISP_RAMP_RGB256X3X16 {
  uint16_t Red[256];
  uint16_t Green[256];
  uint16_t Blue[256];
} RKG_DISP_RAMP_RGB256X3X16;

typedef struct _RKG_DISP_RAMP_DXGI_RGB {
  uint32_t Red;      // float 的位型
  uint32_t Green;
  uint32_t Blue;
} RKG_DISP_RAMP_DXGI_RGB;

typedef struct _RKG_DISP_RAMP_DXGI_1 {
  RKG_DISP_RAMP_DXGI_RGB Scale;
  RKG_DISP_RAMP_DXGI_RGB Offset;
  RKG_DISP_RAMP_DXGI_RGB GammaCurve[1025];
} RKG_DISP_RAMP_DXGI_1;

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_RAMP_RGB256X3X16) == RKG_DISP_RAMP_SIZE_RGB256x3x16,
                      "rgb256 ramp is 3 x 256 x ushort");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_RAMP_DXGI_1) == RKG_DISP_RAMP_SIZE_DXGI_1,
                      "dxgi1 ramp is (2 + 1025) x rgb x float");

// 四舍五入的整数除法。除数与被除数都小于 2^32，乘积按 64 位算，避免中间值溢出。
static uint32_t
RkgDispRampDivRound (uint64_t Num, uint32_t Den)
{
  return (uint32_t)((Num + (Den / 2u)) / Den);
}

// Check：按（类型，DataSize，数据指针）判可用与拒因，返回 RKG_DISP_RAMP_*。类型 0、1 不看数据；
// 类型 4 只在 Matrix 为 1 时接受（DataSize 49 204），类型 5 一律不支持。
// ToLut：判可用后换算成 1024 项。类型 2 按 i × 255 / 1023 在 256 项之间插值；类型 3 先算 x × Scale + Offset
// 并夹到 [0, 1]，再查 1025 点曲线插值。两项都四舍五入到 10 位。拒绝时 Out 一个字节都不写；Out 为空回 BAD_ARG。
// CtmPreset：造 kmtprobe ctm 的预设 0、1、2（类型 4 的 49 204 字节结构，1D 表恒等），其它预设返回 0、不写。
// 按（类型，DataSize，数据指针）判可用与拒因。顺序固定：先类型，再数据指针，最后 DataSize。
// 类型 0、1 不看数据（SDK 约定这时 DataSize 为 0、指针为空）。类型 4 只在 Matrix 为 1（开关 ColorTransform
// 为 1）时接受，DataSize 必须是 49 204；类型 5 一律不支持。
uint32_t
RkgDispCalcGammaRampCheck (uint32_t Type, uint64_t DataSize, const void *Data, uint32_t Matrix)
{
  if (Type == 0u || Type == RKG_DISP_RAMP_TYPE_DEFAULT) {
    return RKG_DISP_RAMP_DEFAULT;
  }
  if (Type == RKG_DISP_RAMP_TYPE_MATRIX_3X4) {
    if (Matrix == 0u) {
      return RKG_DISP_RAMP_UNSUPPORTED;
    }
    if (Data == NULL) {
      return RKG_DISP_RAMP_BAD_DATA;
    }
    return (DataSize == RKG_DISP_CTM_SIZE_3X4) ? RKG_DISP_RAMP_OK : RKG_DISP_RAMP_BAD_SIZE;
  }
  if (Type == RKG_DISP_RAMP_TYPE_MATRIX_V2) {
    return RKG_DISP_RAMP_UNSUPPORTED;
  }
  if (Type != RKG_DISP_RAMP_TYPE_RGB256x3x16 && Type != RKG_DISP_RAMP_TYPE_DXGI_1) {
    return RKG_DISP_RAMP_BAD_TYPE;
  }
  if (Data == NULL) {
    return RKG_DISP_RAMP_BAD_DATA;
  }
  if (Type == RKG_DISP_RAMP_TYPE_RGB256x3x16) {
    return (DataSize == RKG_DISP_RAMP_SIZE_RGB256x3x16) ? RKG_DISP_RAMP_OK : RKG_DISP_RAMP_BAD_SIZE;
  }
  return (DataSize == RKG_DISP_RAMP_SIZE_DXGI_1) ? RKG_DISP_RAMP_OK : RKG_DISP_RAMP_BAD_SIZE;
}

// 一个 16 位斜坡通道的第 i 项（i 取 0～1023）：先按 i × 255 / 1023 在 256 项里定位，再在相邻两项之间线性
// 插值，最后按 65535 折算到 0～1023 并四舍五入。插值权重与 1023 同乘，折算时分母正好是 65535，只舍入一次。
static uint32_t
RkgDispRampRgb256Entry (const uint16_t *Channel, uint32_t Index)
{
  uint32_t Pos = Index * 255u;              // 0～260865，单位是 1/1023 个斜坡项
  uint32_t J = Pos / RKG_DISP_RAMP_FULL;
  uint32_t F = Pos % RKG_DISP_RAMP_FULL;
  uint32_t A = (uint32_t)Channel[J];
  uint32_t B = (F == 0u) ? A : (uint32_t)Channel[J + 1u];   // F = 0 时 J 可能已是 255，不再读下一项

  return RkgDispRampDivRound((uint64_t)A * (RKG_DISP_RAMP_FULL - F) + (uint64_t)B * F, 65535u);
}

// IEEE 754 单精度位型 → Q16 定点（1.0 = 65536）。NaN 返回 0；正无穷、大于 1 的数回 65536；负数、负无穷、
// 0 与规格化以下的数返回 0。规则与 dispout.h 的注释一致：驱动报的能力范围是 0.0～1.0。
static uint32_t
RkgDispRampFloatToQ16 (uint32_t Bits)
{
  uint32_t Sign = Bits >> 31;
  uint32_t Exp = (Bits >> 23) & 0xFFu;
  uint32_t Mant = Bits & 0x7FFFFFu;
  uint32_t Sig;
  uint32_t Shift;
  uint32_t V;

  if (Exp == 0xFFu) {
    if (Mant != 0u) {
      return 0u;                            // NaN 按 0
    }
    return (Sign != 0u) ? 0u : 65536u;      // 正无穷夹到 1.0，负无穷夹到 0
  }
  if (Sign != 0u || Exp == 0u) {
    return 0u;                              // 负数、0、非规格化数都夹到 0
  }
  Sig = 0x800000u | Mant;                   // 24 位有效数，值 = Sig × 2^(Exp-150)
  if (Exp >= 134u) {
    return 65536u;                          // 128 及以上，越界
  }
  Shift = 134u - Exp;                       // Q16 = Sig × 2^(Exp-134)
  if (Shift > 24u) {
    return 0u;
  }
  V = (uint32_t)(((uint64_t)Sig + (1ull << (Shift - 1u))) >> Shift);
  return (V > 65536u) ? 65536u : V;
}

// DXGI_1 的 Scale 与 Offset：IEEE 754 单精度位型 → 有符号 Q16（1.0 = 65536）。D3DDDI_DXGI_RGB 的三个分量是 float，
// 没有限定符号 [SDK: shared/d3dukmdt.h 的 D3DDDI_DXGI_RGB 与 D3DDDI_GAMMA_RAMP_DXGI_1]，负偏移与大于 1 的缩放都要
// 保留到乘加之后，结果才夹到 [0, 1]。幅值夹到 32768（Q16 的 2^31）：输入 x 的最小非 0 值是 1/1023，Scale 不小于 1024
// 时 x × Scale 已越出 [0, 1]，再大的幅值不改变夹取后的结果，夹住只为乘加不溢出 int64。NaN 返回 0；正负无穷按符号取幅值上限。
#define RKG_DISP_RAMP_SIGNED_MAX_Q16 (1ll << 31)
static int64_t
RkgDispRampFloatToQ16Signed (uint32_t Bits)
{
  uint32_t Exp = (Bits >> 23) & 0xFFu;
  uint32_t Mant = Bits & 0x7FFFFFu;
  int64_t  Mag;

  if (Exp == 0xFFu && Mant != 0u) {
    return 0;                               // NaN 按 0
  }
  if (Exp == 0xFFu || Exp >= 150u) {
    Mag = RKG_DISP_RAMP_SIGNED_MAX_Q16;     // 无穷与 2^23 及以上：直接取幅值上限
  } else if (Exp == 0u) {
    Mag = 0;                                // 0 与非规格化数（小于 2^-126）
  } else {
    uint64_t Sig = 0x800000u | Mant;        // 值 = Sig × 2^(Exp-150)，Q16 = Sig × 2^(Exp-134)
    if (Exp >= 134u) {
      Mag = (int64_t)(Sig << (Exp - 134u));
    } else {
      uint32_t Shift = 134u - Exp;

      Mag = (Shift > 24u) ? 0 : (int64_t)((Sig + (1ull << (Shift - 1u))) >> Shift);
    }
    if (Mag > RKG_DISP_RAMP_SIGNED_MAX_Q16) {
      Mag = RKG_DISP_RAMP_SIGNED_MAX_Q16;
    }
  }
  return ((Bits >> 31) != 0u) ? -Mag : Mag;
}

// 类型 2：三个通道的 256 项相邻插值到 1024 项。
static void
RkgDispRampFromRgb256 (const RKG_DISP_RAMP_RGB256X3X16 *Ramp, uint32_t *Out)
{
  uint32_t I;

  for (I = 0; I < RKG_DISP_RAMP_ENTRIES; I++) {
    Out[I] = RkgDispCalcGammaPack(RkgDispRampRgb256Entry(Ramp->Red, I),
                                  RkgDispRampRgb256Entry(Ramp->Green, I),
                                  RkgDispRampRgb256Entry(Ramp->Blue, I));
  }
}

// 类型 3：每个通道先算 x = i/1023，再算 x × Scale + Offset 并夹到 [0, 1]，最后查 1025 点曲线。
// 曲线的第 k 点在 k/1024 处，相邻两点之间线性插值。全程 Q16 整数，不访问浮点。
static uint32_t
RkgDispRampCurveBits (const RKG_DISP_RAMP_DXGI_1 *Ramp, uint32_t Seg, uint32_t Ch)
{
  if (Ch == 0u) {
    return Ramp->GammaCurve[Seg].Red;
  }
  if (Ch == 1u) {
    return Ramp->GammaCurve[Seg].Green;
  }
  return Ramp->GammaCurve[Seg].Blue;
}

static void
RkgDispRampFromDxgi1 (const RKG_DISP_RAMP_DXGI_1 *Ramp, uint32_t *Out)
{
  int64_t  Scale[3];
  int64_t  Offset[3];
  uint32_t I;
  uint32_t Ch;

  Scale[0] = RkgDispRampFloatToQ16Signed(Ramp->Scale.Red);
  Scale[1] = RkgDispRampFloatToQ16Signed(Ramp->Scale.Green);
  Scale[2] = RkgDispRampFloatToQ16Signed(Ramp->Scale.Blue);
  Offset[0] = RkgDispRampFloatToQ16Signed(Ramp->Offset.Red);
  Offset[1] = RkgDispRampFloatToQ16Signed(Ramp->Offset.Green);
  Offset[2] = RkgDispRampFloatToQ16Signed(Ramp->Offset.Blue);

  for (I = 0; I < RKG_DISP_RAMP_ENTRIES; I++) {
    uint32_t Input = RkgDispRampDivRound((uint64_t)I * 65536u, RKG_DISP_RAMP_FULL);   // x 的 Q16
    uint32_t Value[3];

    for (Ch = 0; Ch < 3u; Ch++) {
      int64_t  Prod = (int64_t)Input * Scale[Ch];   // |Prod| ≤ 2^16 × 2^31，不溢出
      int64_t  Scaled;
      uint32_t Pos;
      uint32_t Seg;
      uint32_t Frac;
      uint32_t A;
      uint32_t B;
      uint64_t Samples;
      uint32_t Sample;

      // x × Scale 四舍五入到 Q16（负数按幅值舍入，与正数对称），加 Offset，再夹到 [0, 1]
      Scaled = (Prod >= 0) ? ((Prod + 32768) >> 16) : -((-Prod + 32768) >> 16);
      Scaled += Offset[Ch];
      if (Scaled < 0) {
        Scaled = 0;
      } else if (Scaled > 65536) {
        Scaled = 65536;
      }
      Pos = (uint32_t)Scaled * 1024u;       // 区间号 = 高 16 位，段内小数 = 低 16 位
      Seg = Pos >> 16;
      Frac = Pos & 0xFFFFu;
      if (Seg >= 1024u) {
        Seg = 1024u;                        // 末端点就是曲线的第 1024 点
        Frac = 0u;
      }
      A = RkgDispRampFloatToQ16(RkgDispRampCurveBits(Ramp, Seg, Ch));
      B = (Frac == 0u) ? A : RkgDispRampFloatToQ16(RkgDispRampCurveBits(Ramp, Seg + 1u, Ch));
      Samples = (uint64_t)A * (65536u - Frac) + (uint64_t)B * Frac;
      Sample = (uint32_t)((Samples + 32768u) >> 16);
      Value[Ch] = (Sample * RKG_DISP_RAMP_FULL + 32768u) >> 16;
    }
    Out[I] = RkgDispCalcGammaPack(Value[0], Value[1], Value[2]);
  }
}

// Identity：恒等表的第 Index 项（三个通道都是 Index，Index 取 0～1023；越界返回 0）。
// IsIdentity：1024 项逐项与恒等表比，1 = 恒等（驱动关表）。项数不是 1024 或指针为空返回 0。
// 恒等表的第 Index 项：三个通道都等于 Index（10 位满量程 1023 上的归一化位置 i/1023 就是 i）。
// 恒等斜坡换成 10 位后正好是 0、1、…、1023，所以这里与 RGB256、DXGI_1 的换算结果可以直接逐项比。
uint32_t
RkgDispCalcGammaRampIdentity (uint32_t Index)
{
  uint32_t V = (Index < RKG_DISP_RAMP_ENTRIES) ? Index : 0u;

  return RkgDispCalcGammaPack(V, V, V);
}

// 1024 项是不是恒等表：逐项比恒等表。项数不是 1024 或指针为空返回 0。
uint32_t
RkgDispCalcGammaRampIsIdentity (const uint32_t *Entries, uint32_t Count)
{
  uint32_t I;

  if (Entries == NULL || Count != RKG_DISP_RAMP_ENTRIES) {
    return 0u;
  }
  for (I = 0; I < RKG_DISP_RAMP_ENTRIES; I++) {
    if (Entries[I] != RkgDispCalcGammaRampIdentity(I)) {
      return 0u;
    }
  }
  return 1u;
}

// 有限范围压缩的一个 10 位值：0～1023 → 64～940（8 位的 16～235 × 4）。量化范围写"有限"时用这一步。
// Q16 定点（1.0 = 65536）转成 IEEE 754 单精度的位型。Q16 的小数部分最多 16 位，小于 1 的值在单精度
// 的 24 位有效数里可以精确表示，因此解码回来仍是同一个 Q16。内核不做浮点运算，这里只拼位型。
static uint32_t
RkgDispCalcQ16ToFloatBits (uint32_t Q16)
{
  uint32_t E = 0u;
  uint32_t Sig;

  if (Q16 == 0u) {
    return 0u;
  }
  while ((Q16 >> (E + 1u)) != 0u) {
    E++;
  }
  Sig = Q16 << (23u - E);
  return ((E + 111u) << 23) | (Sig & 0x7FFFFFu);
}

// 造一份类型 4 的 3×4 结构：12 个矩阵元素、ScalarMultiplier 与 4096 项恒等 1D 表。预设 0 = 单位矩阵，
// 1 = 通道轮换（R←G、G←B、B←R），2 = 全通道 × 0.5。Data 指向 49 204 字节的缓冲；其它预设返回 0，不写。
uint32_t
RkgDispCalcCtmPreset (uint32_t Preset, void *Data)
{
  uint32_t *Words = (uint32_t *)Data;
  uint32_t I;

  if (Data == NULL || Preset > 2u) {
    return 0u;
  }
  memset(Data, 0, RKG_DISP_CTM_SIZE_3X4);
  if (Preset == 0u) {
    Words[0] = 0x3F800000u;
    Words[5] = 0x3F800000u;
    Words[10] = 0x3F800000u;
  } else if (Preset == 1u) {
    Words[1] = 0x3F800000u;      // R ← G
    Words[6] = 0x3F800000u;      // G ← B
    Words[8] = 0x3F800000u;      // B ← R
  } else {
    Words[0] = 0x3F000000u;      // 0.5
    Words[5] = 0x3F000000u;
    Words[10] = 0x3F000000u;
  }
  Words[RKG_DISP_CTM_SCALAR_WORD] = 0x3F800000u;   // ScalarMultiplier = 1.0
  for (I = 0; I < RKG_DISP_CTM_LUT1D_IN; I++) {
    uint32_t Q16 = (I * 65536u + 2047u) / 4095u;
    uint32_t Bits = RkgDispCalcQ16ToFloatBits(Q16);

    Words[RKG_DISP_CTM_LUT1D_WORD + I * 3u + 0u] = Bits;
    Words[RKG_DISP_CTM_LUT1D_WORD + I * 3u + 1u] = Bits;
    Words[RKG_DISP_CTM_LUT1D_WORD + I * 3u + 2u] = Bits;
  }
  return 1u;
}

// Compress10 / Compress：有限范围压缩，10 位 0～1023 → 64～940（8 位的 16～235 × 4）。逐项压三个通道，
// 位布局不变，In 与 Out 可以是同一块。量化范围为有限时装表之前把这步叠上去。
uint32_t
RkgDispCalcGammaRampCompress10 (uint32_t Value)
{
  uint32_t V = Value & RKG_DISP_RAMP_FULL;

  return 64u + RkgDispRampDivRound((uint64_t)V * 876u, RKG_DISP_RAMP_FULL);
}

// 整表压缩：逐项把三个通道各压一次，位布局不变。In 与 Out 可以是同一块（逐项读写）。
void
RkgDispCalcGammaRampCompress (const uint32_t *In, uint32_t *Out, uint32_t Count)
{
  uint32_t I;

  if (In == NULL || Out == NULL) {
    return;
  }
  for (I = 0; I < Count; I++) {
    uint32_t Entry = In[I];

    Out[I] = RkgDispCalcGammaPack(RkgDispCalcGammaRampCompress10((Entry & RKG_DISP_GAMMA_LUT_R_MASK) >>
                                                                 RKG_DISP_GAMMA_LUT_R_SHIFT),
                                  RkgDispCalcGammaRampCompress10((Entry & RKG_DISP_GAMMA_LUT_G_MASK) >>
                                                                 RKG_DISP_GAMMA_LUT_G_SHIFT),
                                  RkgDispCalcGammaRampCompress10((Entry & RKG_DISP_GAMMA_LUT_B_MASK) >>
                                                                 RKG_DISP_GAMMA_LUT_B_SHIFT));
  }
}

// 判可用并换算。Out 是 1024 项输出；拒绝时 Out 一个字节都不写。返回 RKG_DISP_RAMP_*。
uint32_t
RkgDispCalcGammaRampToLut (uint32_t Type, uint64_t DataSize, const void *Data, uint32_t *Out)
{
  uint32_t R;

  if (Out == NULL) {
    return RKG_DISP_RAMP_BAD_ARG;
  }
  R = RkgDispCalcGammaRampCheck(Type, DataSize, Data, 0u);
  if (R != RKG_DISP_RAMP_OK) {
    return R;
  }
  if (Type == RKG_DISP_RAMP_TYPE_RGB256x3x16) {
    RkgDispRampFromRgb256((const RKG_DISP_RAMP_RGB256X3X16 *)Data, Out);
  } else {
    RkgDispRampFromDxgi1((const RKG_DISP_RAMP_DXGI_1 *)Data, Out);
  }
  return RKG_DISP_RAMP_OK;
}

// Reason：结果码的英文名（日志用）。不认识的值返回 "unknown"。
// 结果码的英文名（日志与单测共用）。SetTargetGamma 记日志时另外写类型值、DataSize 与目标号。
const char *
RkgDispCalcGammaRampReason (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_RAMP_OK:
      return "usable";
    case RKG_DISP_RAMP_DEFAULT:
      return "default ramp (type 0 or 1): no table";
    case RKG_DISP_RAMP_UNSUPPORTED:
      return "matrix ramp (type 4 or 5) is not supported in this batch";
    case RKG_DISP_RAMP_BAD_TYPE:
      return "unknown gamma ramp type";
    case RKG_DISP_RAMP_BAD_SIZE:
      return "DataSize does not match the gamma ramp type";
    case RKG_DISP_RAMP_BAD_DATA:
      return "gamma ramp data pointer is null";
    case RKG_DISP_RAMP_BAD_ARG:
      return "gamma ramp output buffer is null";
    default:
      return "unknown";
  }
}

// Gamma 表的期望状态（纯函数，任意 IRQL）：User = 系统给这个口的斜坡不是恒等表，Compress = 这个口按有限范围输出。
// 返回 RKG_DISP_GAMMA_WANT_*（dispout_regs.h）；WantName 给日志用的英文名。
// Gamma 表的期望状态：系统给这个口的斜坡不是恒等表（User = 1）时装它；没有用户斜坡而这个口按有限范围输出
// （Compress = 1）时装恒等表（装表时压到 64～940）；两样都没有时关表。取值见 dispout_regs.h 的 RKG_DISP_GAMMA_WANT_*。
uint32_t
RkgDispCalcGammaWant (uint32_t User, uint32_t Compress)
{
  if (User != 0u) {
    return RKG_DISP_GAMMA_WANT_USER;
  }
  return (Compress != 0u) ? RKG_DISP_GAMMA_WANT_IDENTITY : RKG_DISP_GAMMA_WANT_OFF;
}

const char *
RkgDispCalcGammaWantName (uint32_t Want)
{
  switch (Want) {
    case RKG_DISP_GAMMA_WANT_OFF:
      return "table off";
    case RKG_DISP_GAMMA_WANT_USER:
      return "the system ramp";
    case RKG_DISP_GAMMA_WANT_IDENTITY:
      return "the identity ramp for range compression";
    default:
      return "unknown";
  }
}

// ---- SetTargetGamma 的按目标处置（单测 D54） ------------------------------------------------------------------------
// 目标是 VidPn target，端口是物理口。本驱动里目标 0 对应端口 0（VP2）、目标 1 对应端口 1（VP1），但两者含义不同：
// 斜坡按目标号缓存，装表按端口走，每个目标装到自己那个口。
// 目标没接显示器或目标口在待机时只存不装（待机的口不取影子寄存器），返回成功并记一次重装请求。

// 目标个数（本文件不包含 dispout.h，取值与那里的 RKG_DISP_TGT_COUNT 相同）。
#define RKG_DISP_TGT_GAMMA_TARGETS 2u

// 按（目标，目标是否连接，目标口是否待机，端口是否可用，斜坡是否缺省或恒等，是否类型 4，3D 表是否可用）
// 给出处置：装到目标口、关表、或只存不装（目标没接、口在待机、端口不可用）。返回 RKG_DISP_TGT_GAMMA_OK；
// 类型 4 送到 3D 表不可用的口回 NO_CTM；目标号越界回 BAD_TARGET 并把 Out 清零，输出指针为空回 BAD_ARG。
// 目标号与端口号在本驱动里一一对应。
// 判处置。判序：目标号 → 类型 4 的 3D 表可用性（不可用返回 NO_CTM）→ 缺省/恒等（关表）→ 端口不可用 →
// 目标没接 → 口在待机 → 装表。
uint32_t
RkgDispCalcTgtGammaPlan (uint32_t Target, uint32_t Connected, uint32_t Standby,
                         uint32_t PortUsable, uint32_t Default, uint32_t Matrix, uint32_t CtmUsable,
                         RKG_DISP_TGT_GAMMA_PLAN *Out)
{
  if (Out == NULL) {
    return RKG_DISP_TGT_GAMMA_BAD_ARG;
  }
  Out->Port = 0;
  Out->Vp = 0;
  Out->Action = 0;
  Out->Why = 0;
  if (Target >= RKG_DISP_TGT_GAMMA_TARGETS) {
    return RKG_DISP_TGT_GAMMA_BAD_TARGET;
  }
  Out->Port = Target;
  Out->Vp = RkgDispPortHw[Target].Vp;
  // 类型 4 必须有本口的 3D 表缓冲；没有时按不支持拒绝，不落到"只存不装"。
  if (Matrix != 0u && CtmUsable == 0u) {
    return RKG_DISP_TGT_GAMMA_NO_CTM;
  }
  if (Default != 0u) {
    Out->Action = RKG_DISP_TGT_GAMMA_ACT_OFF;
    Out->Why = RKG_DISP_TGT_GAMMA_WHY_DEFAULT;
    return RKG_DISP_TGT_GAMMA_OK;
  }
  if (PortUsable == 0u) {
    Out->Action = RKG_DISP_TGT_GAMMA_ACT_STORE;
    Out->Why = RKG_DISP_TGT_GAMMA_WHY_PORT_OFF;
    return RKG_DISP_TGT_GAMMA_OK;
  }
  if (Connected == 0u) {
    Out->Action = RKG_DISP_TGT_GAMMA_ACT_STORE;
    Out->Why = RKG_DISP_TGT_GAMMA_WHY_NOT_CONNECTED;
    return RKG_DISP_TGT_GAMMA_OK;
  }
  if (Standby != 0u) {
    Out->Action = RKG_DISP_TGT_GAMMA_ACT_STORE;
    Out->Why = RKG_DISP_TGT_GAMMA_WHY_STANDBY;
    return RKG_DISP_TGT_GAMMA_OK;
  }
  Out->Action = RKG_DISP_TGT_GAMMA_ACT_INSTALL;
  Out->Why = RKG_DISP_TGT_GAMMA_WHY_NONE;
  return RKG_DISP_TGT_GAMMA_OK;
}

// 处置与原因的英文名（日志与单测共用）。
const char *
RkgDispCalcTgtGammaActionName (uint32_t Action)
{
  switch (Action) {
    case RKG_DISP_TGT_GAMMA_ACT_INSTALL:
      return "install";
    case RKG_DISP_TGT_GAMMA_ACT_OFF:
      return "table off";
    case RKG_DISP_TGT_GAMMA_ACT_STORE:
      return "store only";
    default:
      return "unknown";
  }
}

const char *
RkgDispCalcTgtGammaWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_TGT_GAMMA_WHY_NONE:
      return "the ramp goes to this target's own port";
    case RKG_DISP_TGT_GAMMA_WHY_DEFAULT:
      return "default or identity ramp: the table stays off";
    case RKG_DISP_TGT_GAMMA_WHY_NOT_CONNECTED:
      return "the target is not connected, the ramp is stored until it connects";
    case RKG_DISP_TGT_GAMMA_WHY_STANDBY:
      return "the target port is in standby, the ramp is stored until the port lights";
    case RKG_DISP_TGT_GAMMA_WHY_PORT_OFF:
      return "the port is not in the port mask or the gamma window is not mapped";
    default:
      return "unknown";
  }
}

// ---- AVI 的量化范围（单测 D55） -------------------------------------------------------------------------------------
// 规则照任务单：开关 RgbRange 优先；自动时 QS = 1 写全范围，QS = 0 且是 CE 格式（VIC ≥ 2）写有限并压缩；
// 其余写 0。TVI 格式（VIC 0、1）不压缩。

// Plan：按（有没有 EDID、QS、VIC、RgbRange 开关）给 Q 与来源。RgbRange 越界按 0（自动）处理；开关优先于 EDID。
// 返回 1 = 已填 Plan；Plan 为空返回 0。
uint32_t
RkgDispCalcAviRangePlan (uint32_t HasEdid, uint32_t Qs, uint32_t Vic, uint32_t RgbRange,
                         RKG_DISP_AVI_RANGE_PLAN *Plan)
{
  if (Plan == NULL) {
    return 0;
  }
  Plan->Q = RKG_DISP_AVI_RANGE_DEFAULT;
  Plan->Source = RKG_DISP_AVI_SRC_DEFAULT;
  Plan->Compress = 0;

  if (RgbRange == 1u) {
    Plan->Q = RKG_DISP_AVI_RANGE_LIMITED;
    Plan->Source = RKG_DISP_AVI_SRC_FORCED_LIMITED;
  } else if (RgbRange == 2u) {
    Plan->Q = RKG_DISP_AVI_RANGE_FULL;
    Plan->Source = RKG_DISP_AVI_SRC_FORCED_FULL;
  } else if ((HasEdid != 0u) && (Qs != 0u)) {
    Plan->Q = RKG_DISP_AVI_RANGE_FULL;
    Plan->Source = RKG_DISP_AVI_SRC_EDID_SELECTABLE;
  } else if ((HasEdid != 0u) && (Vic >= 2u)) {
    // QS = 0：显示器的 RGB 量化范围不可选，按有限范围发。CE 格式才有这个结论；TVI（VIC 0/1）写 0。
    Plan->Q = RKG_DISP_AVI_RANGE_LIMITED;
    Plan->Source = RKG_DISP_AVI_SRC_EDID_LIMITED;
  }

  // 只有有限范围才压表，而且 TVI 格式不压（任务单：VIC 0、1 不压缩）。
  Plan->Compress = ((Plan->Q == RKG_DISP_AVI_RANGE_LIMITED) && (Vic >= 2u)) ? 1u : 0u;
  return 1;
}

// SourceName：来源的英文名（日志用），不认识的值返回 "unknown"。
const char *
RkgDispCalcAviRangeSourceName (uint32_t Source)
{
  switch (Source) {
    case RKG_DISP_AVI_SRC_DEFAULT:
      return "default";
    case RKG_DISP_AVI_SRC_EDID_SELECTABLE:
      return "edid declared selectable";
    case RKG_DISP_AVI_SRC_EDID_LIMITED:
      return "edid declared non-selectable";
    case RKG_DISP_AVI_SRC_FORCED_LIMITED:
      return "forced limited (RgbRange 1)";
    case RKG_DISP_AVI_SRC_FORCED_FULL:
      return "forced full (RgbRange 2)";
    default:
      return "unknown";
  }
}

// QFromContents：从 PKT_AVI_CONTENTS0～4 的 5 个原值里取出 Q 与 VIC（第一个口的固件帧只读日志用）。
// 数据字节 3 在 CONTENTS1 的 bit31:24，VIC 在 CONTENTS2 的 bit7:0。返回 1 = 已填，指针为空返回 0。
uint32_t
RkgDispCalcAviQFromContents (const uint32_t *Contents, uint32_t *Vic, uint32_t *Q)
{
  uint32_t DataByte3;

  if (Contents == NULL) {
    return 0;
  }
  // 帧的第 3 个数据字节（缓冲下标 6）在 CONTENTS1 的最高字节；VIC（下标 7）在 CONTENTS2 的最低字节。
  DataByte3 = (Contents[1] >> 24) & 0xFFu;
  if (Vic != NULL) {
    *Vic = Contents[2] & 0xFFu;
  }
  if (Q != NULL) {
    *Q = (DataByte3 >> 2) & 0x03u;
  }
  return 1;
}

// ---- DRM 静态元数据信息帧的写序列（单测 D116） ----------------------------------------------------------------------
// 打包照 dw-hdmi-qp 的 dw_hdmi_qp_write_infoframe：第一个字只放头的版本与长度（类型 0x87 由硬件固定，不写），
// 之后从校验和（帧下标 3）起每 4 字节一个字，最后一字只放 3 个字节、高字节为 0。八个字写到 0xC60～0xC7C。
// 纯算术，不认端口、不访问寄存器。Frame 为空、Out 为空或 Max 小于 8 时返回 0，Out 一个字节都不写。

// 30 字节帧按 dw-hdmi-qp 的打包写进 PKT_DRMI_CONTENTS0～7（0xC60～0xC7C）八个字：第一个字放头的版本与长度
// （类型字节 0x87 由硬件固定，不写），之后从校验和起每 4 字节一个字，最后一字只放 3 个字节（高字节 0）。
// Out 的 Off 是控制器窗内偏移、Val 是整字写值。Frame 为空、Out 为空或 Max 小于 8 时返回 0、一个字节都不写。
// PktEn：按 On 置或清 PKTSCHED_PKT_EN 的 DRMI_TX_EN（bit17），其余位原样保留。两个函数都是纯算术，任意 IRQL。
uint32_t
RkgDispCalcDrmWriteTable (const uint8_t *Frame, RKG_DISP_BASE_WRITE *Out, uint32_t Max)
{
  uint32_t I;
  uint32_t J;

  if (Frame == NULL || Out == NULL || Max < RKG_DISP_DRM_WRITE_COUNT) {
    return 0;
  }
  Out[0].Off = RKG_DISP_DRM_CONTENTS0;
  Out[0].Val = ((uint32_t)Frame[1] << 8) | ((uint32_t)Frame[2] << 16);
  for (I = 1u; I < RKG_DISP_DRM_WRITE_COUNT; I++) {
    uint32_t Pack = 0u;

    for (J = 0u; J < 4u; J++) {
      uint32_t Idx = 3u + (I - 1u) * 4u + J;

      if (Idx < RKG_DISP_DRM_FRAME_BYTES) {
        Pack |= (uint32_t)Frame[Idx] << (8u * J);
      }
    }
    Out[I].Off = RKG_DISP_DRM_CONTENTS0 + 4u * I;
    Out[I].Val = Pack;
  }
  return RKG_DISP_DRM_WRITE_COUNT;
}

// PKTSCHED_PKT_EN 的 DRMI_TX_EN（bit17）：On 非 0 置位、为 0 清位，其余位原样保留。纯算术。
uint32_t
RkgDispCalcDrmPktEn (uint32_t Cur, uint32_t On)
{
  return (On != 0u) ? (Cur | RKG_DISP_DRM_TX_EN) : (Cur & ~RKG_DISP_DRM_TX_EN);
}

// ---- DxgkDdiSetTargetContentType：内容类型（单测 D98） --------------------------------------------------------------
// 系统给的 D3DKMDT_VIDPN_PRESENT_PATH_CONTENT 原值：0 = 未初始化、1 = 图形、2 = 视频、255 = 未指定。AVI 的
// CN 字段有四个类别（RKG_DISP_CONTENT_*，dispout_hdmiqp.h）。GRAPHICS 按图形；VIDEO 按影院（视频内容用影院
// 那一档声明）；未初始化、未指定与其它值按图形，即"未定按图形"。

// 系统给的 D3DKMDT_VIDPN_PRESENT_PATH_CONTENT 原值只有 GRAPHICS = 1、VIDEO = 2 两个有意义的值（另有
// UNINITIALIZED = 0、NOTSPECIFIED = 255）；AVI 的 CN 字段有四个类别（RKG_DISP_CONTENT_*，在 dispout_hdmiqp.h）。
// 映射：GRAPHICS → 图形；VIDEO → 影院（视频内容按影院声明）；未初始化、未指定与其它值按图形。
// 适用范围：第二个口一律发；第一个口只在 FirstPortModeset 非 0 时发（缺省由固件写 AVI，驱动不访问）。
// 这几个函数不读写任何状态，任意 IRQL 可调。
// 系统值 → 内容类型编号（RKG_DISP_CONTENT_*）。不认识的值按图形。
uint32_t
RkgDispCalcTargetContent (uint32_t DdiContentType)
{
  // 2 = D3DKMDT_VPPC_VIDEO；D3DKMDT_VPPC_GRAPHICS = 1，其余按图形。
  return (DdiContentType == 2u) ? RKG_DISP_CONTENT_CINEMA : RKG_DISP_CONTENT_GRAPHICS;
}

// 系统值的英文名（日志用）：graphics、video、uninitialized、not specified；其它值返回 "unknown"。
const char *
RkgDispCalcDdiContentName (uint32_t DdiContentType)
{
  switch (DdiContentType) {
    case 0u:
      return "uninitialized";
    case 1u:
      return "graphics";
    case 2u:
      return "video";
    case 255u:
      return "not specified";
    default:
      return "unknown";
  }
}

// 内容类型编号的英文名（日志与诊断工具用）：graphics、photo、cinema、game；没有收到过请求回 "not set"，
// 其它值返回 "unknown"。
const char *
RkgDispCalcContentName (uint32_t ContentType)
{
  switch (ContentType) {
    case RKG_DISP_CONTENT_GRAPHICS:
      return "graphics";
    case RKG_DISP_CONTENT_PHOTO:
      return "photo";
    case RKG_DISP_CONTENT_CINEMA:
      return "cinema";
    case RKG_DISP_CONTENT_GAME:
      return "game";
    case RKG_DISP_CONTENT_NONE:
      return "not set";
    default:
      return "unknown";
  }
}

// 这个目标这一次发不发内容类型：第二个口发；第一个口只在 FirstPortModeset 非 0 时发。端口号越界返回 0。
uint32_t
RkgDispCalcContentApplies (uint32_t Port, uint32_t FirstPortModeset)
{
  if (Port == 1u) {
    return 1u;
  }
  if (Port == 0u) {
    return (FirstPortModeset != 0u) ? 1u : 0u;
  }
  return 0u;
}

// ---- 休眠恢复后重新接管显示的判定（单测 D50） -----------------------------------------------------------------------
// 恢复入口读第一个口的扫描地址、VP2 时序与第二个口的使能，与驱动记下的软件状态比较。判定分三类：未变、
// 固件改写了第一个口、第二个口丢失。前两类互斥地判第一个口，第二类与第三个口各自可同时成立，所以回位图。
// 第一个口判"被改写"的三条之一：
//   * 扫描地址等于接管时记下的固件帧缓冲，且那不是驱动当前的主表面（MainPa = FwScanPa 时是合法的）；
//   * 读回的 VP2 时序与已应用的模式不同；
//   * VP2 进了待机（DSP_CTRL 的 standby 位为 1）。
// 第二个口只在"按软件状态应当出图、硬件却没使能"时算丢失。回执不参与判定，只决定日志写回执还是回退：
// 状态失败或宽度为 0 时按回退，与开机接管同一口径 [SDK: km/dispmprt.h DXGK_FRAMEBUFFER_STATE]。

// AcquireUsable：回执能不能当模式用（状态成功、宽高非 0、行距至少宽 × 4）。宽度为 0 时按回退。
// 回执能不能当模式用：状态成功、宽高非 0、行距至少宽 × 4（每像素 32 位）。
uint32_t
RkgDispCalcResumeAcquireUsable (uint32_t Status, uint32_t Width, uint32_t Height, uint32_t Pitch)
{
  if ((int32_t)Status < 0) {
    return 0u;
  }
  if (Width == 0u || Height == 0u) {
    return 0u;
  }
  if ((uint64_t)Pitch < (uint64_t)Width * 4u) {
    return 0u;
  }
  return 1u;
}

uint32_t RkgDispCalcResumeScanState(uint64_t ScanPa, uint64_t TargetPa, uint64_t FwScanPa);   // 定义在本文件

// ResumeClass：三类判定（RKG_DISP_RESUME_* 的位图）。纯函数，不访问状态、不读寄存器。
// 三类判定。Port0Wanted = 第一个口按开关应当出图；Port1Wanted = 第二个口按连接态与生效模式应当出图。MainPa 是驱动当前的
// 主表面（最近一次翻页记下的那块，0 = 还没有）。第一个口的扫描地址读回不等于主表面（固件帧缓冲、0 或别的地址，
// RkgDispCalcResumeScanState）就要重新接管；还没有主表面时没有可写的目标，不按地址判。
uint32_t
RkgDispCalcResumeClass (uint32_t Port0Wanted, uint32_t Port0Standby, uint32_t TimingSame,
                        uint64_t ScanPa, uint64_t MainPa, uint64_t FwScanPa,
                        uint32_t Port1Wanted, uint32_t Port1Enabled)
{
  uint32_t Class = RKG_DISP_RESUME_NONE;

  if (Port0Wanted != 0u) {
    if (MainPa != 0u && RkgDispCalcResumeScanState(ScanPa, MainPa, FwScanPa) != RKG_DISP_RESUME_SCAN_TARGET) {
      Class |= RKG_DISP_RESUME_PORT0;             // 读回不是主表面：固件帧缓冲、0 或别的地址
    } else if (TimingSame == 0u) {
      Class |= RKG_DISP_RESUME_PORT0;             // 时序与已应用的模式不同
    } else if (Port0Standby != 0u) {
      Class |= RKG_DISP_RESUME_PORT0;             // VP2 被固件停了
    }
  }
  if (Port1Wanted != 0u && Port1Enabled == 0u) {
    Class |= RKG_DISP_RESUME_PORT1;
  }
  return Class;
}

// ResumeName：判定结果的英文名（进日志）。
const char *
RkgDispCalcResumeName (uint32_t Class)
{
  switch (Class) {
    case RKG_DISP_RESUME_NONE:
      return "unchanged";
    case RKG_DISP_RESUME_PORT0:
      return "port 0 rewritten by the firmware";
    case RKG_DISP_RESUME_PORT1:
      return "port 1 lost";
    case (RKG_DISP_RESUME_PORT0 | RKG_DISP_RESUME_PORT1):
      return "port 0 rewritten by the firmware, port 1 lost";
    default:
      return "unknown";
  }
}

// ---- 模拟固件接管的测试入口（dispout_resume.c 的 RkgDispResumeSim；DSP-BOOT-RESM） ---------------------------------------
// 停顿固定 1 s，不做参数：画面从桌面切到背景色、停约 1 s、再回桌面，只切换一次（RKG_DISP_RESUME_SIM_HOLD_MS）。

// 停留时长（毫秒）。纯函数只为让主机单测核到这个固定值，没有别的分支。
uint32_t
RkgDispCalcResumeHoldMs (void)
{
  return RKG_DISP_RESUME_SIM_HOLD_MS;
}

// 开关判定：只有 PowerCycleTest 为 1 才受理；缺省 0 与其它任何值都拒绝。返回 1 = 受理，0 = 拒绝（写原因由调用方做）。
uint32_t
RkgDispCalcResumeTestAccept (uint32_t PowerCycleTest)
{
  return (PowerCycleTest == 1u) ? 1u : 0u;
}

// ---- 0xE04 查询现场读错误计数的门禁判定与取值（dispout_mode.c 的 RkgDispLinkQuery；单测见 tools/test/test-tools.ps1）----
// 查询先在 Disp->Lock 里拷状态，放锁后只持 DDC 锁读错误计数。要不要读这一笔、读到的 6 个字节怎么拆成三条通道的计数，都在下面这两个纯函数里判；执行（映射、拿锁、
// 传输）在 dispout_mode.c 与 dispout_ddc.c，本文件不访问硬件。
//   * 门禁判定只有一处：RkgDispCalcScdcErrReadGate。RkgDispCalcLinkSteps 判的是"源端与显示器的两位动
//     不动"，那是点亮与关输出那两路的决定；诊断查询要不要读一段状态与它无关，两处的输入与结论都不同，不合并。
//   * 一笔都不多发：三格不齐时调用方连 DDC 锁都不拿，本口的控制器与总线上一个偏移都不访问。
//   * 等待预算不在这里加：这一笔的轮询步长、单字节超时、重试次数与整笔 2 s 上限全部沿用 dispout_ddc.c 的现口径
//     （RKG_DISP_DDC_BUDGET_MS），读不到就是读不到，由出参的新鲜度字段说明，不重试、不排队、不影响换模式。
// 字段：0x50/0x52/0x54 是三条通道的低字节，0x51/0x53/0x55 是高字节，高字节 bit7 = SCDC_CHANNEL_VALID
// [参考: ref/linux/drm/drm_scdc.h SCDC_ERR_DET_0_L～SCDC_ERR_DET_2_H、SCDC_CHANNEL_VALID]。计数取高字节其余的 [6:0] 与低字节，共 15 位（0..0x7FFF）。
// drm_scdc.h 只定义到有效位，没有给出计数字段本身的名字与宽度；"其余 7 位都是计数"按有效位之外的位推出 [推断]。
#define RKG_DISP_SCDC_ERR_VALID    0x80u   // 每对字节的高字节 bit7 = 这一条通道的计数有效
#define RKG_DISP_SCDC_ERR_HI_MASK  0x7Fu   // 高字节 [6:0] = 15 位计数的[14:8]
#define RKG_DISP_SCDC_ERR_LO_MASK  0xFFu   // 低字节 = 计数的[7:0]
// 无效那一条写的标记值，等于 dispout.h 的 RKG_DISP_LINK_UNREAD（0xFFFFFFFF），主机侧的核对在
// tools/test/test-tools.ps1 第 210 条。
#define RKG_DISP_SCDC_ERR_INVALID  0xFFFFFFFFu

// 查询在放掉 Disp->Lock 之后只持 DDC 锁读错误计数。要不要读这一笔由下面第一个
// 纯函数判（这一口在出图、真实 HPD 高、这台显示器声明 SCDC 三格），驱动里判这一件事的只有它
// （RkgDispCalcLinkSteps 判的是"源端与显示器的两位动不动"，与"诊断要不要读一段状态"是两件事，互不替代）。
// 第二个纯函数把 SCDC 0x50～0x55 的 6 个字节拆成三条通道的 15 位字符错误计数：高字节 bit7 = 该通道计数有效、
// [6:0] = 计数的[14:8]，低字节 = 计数的[7:0] [参考: ref/linux/drm/drm_scdc.h SCDC_ERR_DET_0_L～SCDC_ERR_DET_2_H]。
// 两个都不访问硬件、不拿锁，任意 IRQL 可调。
// 门禁判定的三个输入：Lit = 这一口在出图（生效模式在输出）、ScdcPresent = 这台显示器的 EDID 论坛块声明 SCDC、
// HpdHigh = 本口 HPD 的原始电平位（不经 HdmiTestMask 的掩码，与 dispout_ddc.c 传输前的那道 HPD 检查同一份位）。
// 真值表（Lit, ScdcPresent, HpdHigh -> 1 = 读这一笔 / 0 = 一笔都不发）：
//   0,0,0 -> 0     0,0,1 -> 0     0,1,0 -> 0     0,1,1 -> 0      没在出图：这一口的控制器与 SCDC 都不访问
//   1,0,0 -> 0     1,0,1 -> 0     1,1,0 -> 0     1,1,1 -> 1      缺 SCDC 声明或 HPD 低：读它没有意义（拔线时读只会白等超时）
uint32_t
RkgDispCalcScdcErrReadGate (uint32_t Lit, uint32_t ScdcPresent, uint32_t HpdHigh)
{
  return (Lit != 0u && ScdcPresent != 0u && HpdHigh != 0u) ? 1u : 0u;
}

// 一条通道的一对字节：高字节的 bit7 没置时这一条的计数无效，写标记值；置了就取 15 位（0..0x7FFF）。
// [参考: ref/linux/drm/drm_scdc.h SCDC_ERR_DET_x_L/H 与 SCDC_CHANNEL_VALID (1 << 7)]
static uint32_t
RkgDispCalcScdcErrLane (uint32_t Low, uint32_t High, uint32_t *Out)
{
  if ((High & RKG_DISP_SCDC_ERR_VALID) == 0u) {
    *Out = RKG_DISP_SCDC_ERR_INVALID;
    return 0u;
  }
  *Out = ((High & RKG_DISP_SCDC_ERR_HI_MASK) << 8) | (Low & RKG_DISP_SCDC_ERR_LO_MASK);
  return 1u;
}

// SCDC 0x50～0x55 的 6 个字节拆成三条通道的字符错误计数：B0/B1 = 通道 0、B2/B3 = 通道 1、B4/B5 = 通道 2。
// 返回有效性位图（bit0/bit1/bit2 = 对应通道这一次读到了有效计数），调用方用它数这一笔读到了几条；三个计数本身
// 在 *Lane0/*Lane1/*Lane2 里，无效的那一条是 RKG_DISP_SCDC_ERR_INVALID。入参字节按 0..0xFF 的低 8 位用。
uint32_t
RkgDispCalcScdcErrCounts (uint32_t B0, uint32_t B1, uint32_t B2, uint32_t B3, uint32_t B4, uint32_t B5,
                          uint32_t *Lane0, uint32_t *Lane1, uint32_t *Lane2)
{
  uint32_t Valid;

  if (Lane0 == NULL || Lane1 == NULL || Lane2 == NULL) {
    return 0u;                                 // 参数不合格：三个输出都不写，调用方按"这一笔没读到"处理
  }
  Valid = RkgDispCalcScdcErrLane(B0, B1, Lane0);
  Valid |= RkgDispCalcScdcErrLane(B2, B3, Lane1) << 1u;
  Valid |= RkgDispCalcScdcErrLane(B4, B5, Lane2) << 2u;
  return Valid;
}

// 现场读之前先看这一口能不能访问：口关着（Lit = 0，没点亮）或 hdmi1 的三路时钟没全开（ClocksOn = 0）时整段不做——
// 不映射控制器窗、不拿 DDC 锁、不发事务，错误计数四项按"没有读"报。只在口点着时才判时钟（口关着时 ClocksOn
// 不看）。返回 RKG_DISP_SCDC_ERR_SKIP_*：0 = 可以往下走（再由 RkgDispCalcScdcErrReadGate 按出图、SCDC 声明与
// HPD 判要不要读）。

uint32_t
RkgDispCalcScdcErrSkip (uint32_t Lit, uint32_t ClocksOn)
{
  if (Lit == 0u) {
    return RKG_DISP_SCDC_ERR_SKIP_PORT_OFF;
  }
  if (ClocksOn == 0u) {
    return RKG_DISP_SCDC_ERR_SKIP_CLOCK_OFF;
  }
  return RKG_DISP_SCDC_ERR_SKIP_NONE;
}

const char *
RkgDispCalcScdcErrSkipName (uint32_t Skip)
{
  static const char *const Name[RKG_DISP_SCDC_ERR_SKIP_COUNT] = {
    "read allowed",
    "not read: the port is off",
    "not read: the hdmi clocks are off",
  };

  return (Skip < RKG_DISP_SCDC_ERR_SKIP_COUNT) ? Name[Skip] : "unknown";
}

// ---- 第二个口启动预检的收尾门禁判定（纯函数；单测 D45） ---------------------------------------------------------------
// 第二个口启动预检（dispout_mode.c 的 RkgDispPort1Preflight）就绪准备一步的两个纯函数。
// 第一个纯函数判门条件：DspIfEn 取预检原值，OtherMiss 是除 hdmi1_free 外的缺项数。第二个纯函数算清位后的值，
// 保留包括第一个口字段在内的其它位。
// 只有 hdmi1 仍被占用、HPD 为高、其余前提都满足时，启动入口才先跑停设备的第二个口收尾再复检。
// 其它缺项保持只读拒绝，避免在电源域或时钟门未准备好时写寄存器。DspIfEn 与 HpdHigh 用预检原值。
uint32_t
RkgDispCalcPort1StartCleanup (uint32_t DspIfEn, uint32_t HpdHigh, uint32_t OtherMiss)
{
  return ((DspIfEn & RKG_DISP_VOP2_DSP_IF_HDMI1_EN) != 0u && HpdHigh != 0u && OtherMiss == 0u) ? 1u : 0u;
}

// 新驱动第一次启动时视频端口一层没有第二个口的点亮记录，通用撤回不会清固件留下的 hdmi1_en。启动专用路径只清这一位，
// 包括第一个口字段在内的其它位都保留。
uint32_t
RkgDispCalcPort1StartClearHdmi1 (uint32_t DspIfEn)
{
  return DspIfEn & ~RKG_DISP_VOP2_DSP_IF_HDMI1_EN;
}

// ---- 停机交回保留哪个口（纯函数；单测 D59） -------------------------------------------------------------------------
// DxgkDdiStopDeviceAndReleasePostDisplayOwnership 成功返回后，适配器已经停了，画面由基本显示驱动接着出；驱动要留一个口
// 在扫固件帧缓冲，并把这块缓冲的信息报给系统 [网页: learn/dxgkddi_stop_device_and_release_post_display_ownership]。
// 开发板的情形是系统传目标 1（两个口都接着），改动前只认目标 0、返回 STATUS_NOT_SUPPORTED，系统改调 StopDevice，
// 升级期间黑屏。
// 选择规则（两个口的收尾）：
//   * 两个口都在活动拓扑里（都点亮）时不接受交回，让系统改调 StopDevice，由普通停机路径收尾两个口；
//     判据是 Active 而不是 Connected：只接着显示器、没有源喂它的口不在活动拓扑里，停设备时按 Port1Used 关掉即可。
//   * 入参目标接着显示器、在活动拓扑、当前模式的宽高等于固件帧缓冲，且由自己的视频端口出画面：保留它；
//     目标是第二个口时还要把它的视频端口改指固件帧缓冲。
//   * 入参目标接着显示器，但模式不同或不在活动拓扑：改选第一个口（接着显示器时）。
//   * 入参目标没接显示器：不动硬件，回 NOT_SUPPORTED。
//   * 入参目标不是本驱动的目标号：回 NOT_SUPPORTED。
//   * 入参目标是目标 2（DP）：不能保留，按"不能保留"处理、改选第一个口；DpLit 只说明目标 2 此刻点亮没有。
//   * 两个口都不能用：返回失败，让系统调 StopDevice。
// 目标 2 不能保留的理由：固件帧缓冲在 VP2 上、几何按第一个口的初始模式，而 VP0 与 DP 链路按目标 2 自己的模式运行
// （V0PLL、VP0 时序、CLUSTER0 的窗口与链路训练都是那次提交定的）。让目标 2 交回要重设时钟、重训链路，交回只有
// 一笔写加一次提交；因此按"不能保留"处理。
// 行距不参与判定：表的判据只有宽高，32 位像素下宽高相同即行距相同。未初始化的目标号按目标 0 处理（与本模块改动前一致）。
// 取值 RKG_DISP_POST_KEEP_* 与结构 RKG_DISP_POST_PORT 在 dispout_calc.h。

// 当前模式能不能接着用固件帧缓冲：宽高都非 0 且与固件帧缓冲相同。
static uint32_t
RkgDispCalcPostModeFits (const RKG_DISP_POST_PORT *Port, uint32_t FwWidth, uint32_t FwHeight)
{
  return (Port->Width != 0u && Port->Height != 0u && Port->Width == FwWidth && Port->Height == FwHeight) ? 1u : 0u;
}

// 按上面的规则选保留哪个口。回值同 Out->Action；出入参为空时回 BAD_ARG 且不写 Out。
// DpLit 是目标 2（DP）此刻点亮没有：目标 2 一律不保留，这一位只进日志的规则名。
uint32_t
RkgDispCalcPostKeep (uint32_t Target, const RKG_DISP_POST_PORT *Port0, const RKG_DISP_POST_PORT *Port1,
                     uint32_t DpLit, uint32_t FwWidth, uint32_t FwHeight, RKG_DISP_POST_KEEP *Out)
{
  const RKG_DISP_POST_PORT *Me;
  uint32_t                  Tgt;
  uint32_t                  Port1Used;

  if (Out == NULL) {
    return RKG_DISP_POST_KEEP_BAD_ARG;
  }
  Out->Action = RKG_DISP_POST_KEEP_BAD_ARG;
  Out->Target = 0u;
  Out->Port1ToFw = 0u;
  Out->Port1Off = 0u;
  Out->Rule = "bad argument";
  if (Port0 == NULL || Port1 == NULL) {
    return RKG_DISP_POST_KEEP_BAD_ARG;
  }
  // 第二个口接不通但还在拓扑里时也要在停设备时关掉（否则它一直扫已释放的缓冲）。
  Port1Used = (Port1->Connected != 0u || Port1->Active != 0u) ? 1u : 0u;

  Tgt = (Target == RKG_DISP_POST_ID_UNINITIALIZED) ? 0u : Target;
  if (Tgt >= RKG_DISP_TGT_COUNT) {
    Out->Action = RKG_DISP_POST_KEEP_NOT_SUPPORTED;
    Out->Rule = "no such target (this driver owns targets 0, 1 and 2)";
    return Out->Action;
  }
  // 目标 2 不是 HDMI 口：连接态那条判据不适用（它由 DP 的接上处置写 Tgt[2].Connected）。
  if (Tgt != RKG_DISP_TGT_DP) {
    Me = (Tgt == 0u) ? Port0 : Port1;
    // 入参目标没接显示器：没有可交回的画面，不动硬件。
    if (Me->Connected == 0u) {
      Out->Action = RKG_DISP_POST_KEEP_NOT_SUPPORTED;
      Out->Rule = "the target has no monitor connected";
      return Out->Action;
    }
  }
  // 交回只保留一个口，另一个口不会被停设备收尾。两个 HDMI 口都在活动拓扑里（都点亮）时让系统走普通 StopDevice，
  // 不能把另一口留在旧状态。判据用 Active，不用 Connected：只接着显示器但没点亮的口不在活动拓扑里，停设备时按
  // Port1Used 关掉即可（现场 INS-HU-PROC:upgrade-once 第一个口 connected 1 active 0，旧判据把它当成"两个口都亮"
  // 而拒绝交回，迫使系统多走一次 StopDevice）。
  if (Port0->Active != 0u && Port1->Active != 0u) {
    Out->Action = RKG_DISP_POST_KEEP_NOT_SUPPORTED;
    Out->Rule = "both ports are lit; accepting the hand back would leave the other port without cleanup";
    return Out->Action;
  }

  if (Tgt == 0u) {
    // 第一个口：VP2 一直是它自己的视频端口，所以只差活动拓扑与模式这两条。
    Out->Action = RKG_DISP_POST_KEEP_PORT0;
    Out->Target = 0u;
    Out->Port1ToFw = 0u;
    Out->Port1Off = Port1Used;
    if (Port0->Active != 0u && RkgDispCalcPostModeFits(Port0, FwWidth, FwHeight) != 0u) {
      Out->Rule = "target 0 keeps the firmware framebuffer";
    } else if (Port0->Active == 0u) {
      Out->Rule = "target 0 is not in the active topology, the firmware framebuffer and timing go back";
    } else {
      Out->Rule = "the port 0 mode differs from the firmware framebuffer, the firmware timing goes back";
    }
    return Out->Action;
  }

  // 第二个口：VP1 是它自己的视频端口，与扩展模式同一条判据。
  if (Tgt == 1u) {
    if (Port1->Active != 0u && RkgDispCalcPostModeFits(Port1, FwWidth, FwHeight) != 0u) {
      Out->Action = RKG_DISP_POST_KEEP_PORT1;
      Out->Target = 1u;
      Out->Port1ToFw = 1u;
      Out->Port1Off = 0u;
      Out->Rule = "target 1 keeps its own port on the firmware framebuffer";
      return Out->Action;
    }
    if (Port0->Connected == 0u) {
      // 两个口都不能用：不回假信息，让系统调 StopDevice。
      Out->Action = RKG_DISP_POST_KEEP_FAIL;
      Out->Target = 0u;
      Out->Port1Off = Port1Used;
      Out->Rule = "neither port can be kept: target 1 cannot stay and port 0 has no monitor";
      return Out->Action;
    }
    Out->Action = RKG_DISP_POST_KEEP_PORT0;
    Out->Target = 0u;
    Out->Port1ToFw = 0u;
    Out->Port1Off = 1u;
    if (Port1->Active == 0u) {
      Out->Rule = "target 1 is not in the active topology, port 0 keeps the firmware framebuffer";
    } else {
      Out->Rule = "the port 1 mode differs from the firmware framebuffer, port 0 keeps the firmware framebuffer";
    }
    return Out->Action;
  }

  // 目标 2（DP）：不能保留，改选第一个口。第一个口也没接显示器时两个目标都不能用，让系统调 StopDevice。
  if (Port0->Connected == 0u) {
    Out->Action = RKG_DISP_POST_KEEP_FAIL;
    Out->Target = 0u;
    Out->Port1Off = Port1Used;
    Out->Rule = "neither port can be kept: target 2 cannot stay and port 0 has no monitor";
    return Out->Action;
  }
  Out->Action = RKG_DISP_POST_KEEP_PORT0;
  Out->Target = 0u;
  Out->Port1ToFw = 0u;
  Out->Port1Off = Port1Used;
  Out->Rule = (DpLit != 0u)
                  ? "target 2 cannot be kept (its dp output runs on vp0 at its own mode and link rate), port 0 keeps the "
                    "firmware framebuffer"
                  : "target 2 cannot be kept (its dp output is not lit), port 0 keeps the firmware framebuffer";
  return Out->Action;
}

// ---- 停机交回前的清理（清黑范围与可见性窗口；纯函数；单测 D60） -----------------------------------------------------
// 交回之前系统规定要清掉旧画面：清帧缓冲、关硬件光标与叠加层、Gamma 回缺省、把保留口的可见性置为打开
// [网页: learn/dxgkddi_stop_device_and_release_post_display_ownership]。清黑的范围按回报给系统的行距与高度算：
// 行距可以大于宽 × 4（开发板回执的 7680 正好等于 1920 × 4），大的部分一并映射，每行只写宽 × 4。
// 上限挡的是坏回执：宽、高、行距来自系统，没核对过时映射几百 MB 只会失败得更晚。
// 保留口的可见性写的是该口当前桌面窗口（调用方传 DeskWin[口]）的使能位：Esmart 在 REGION0_CTRL bit0，Cluster 在
// WIN_CTRL0 bit0（窗口编号与偏移见 dispout_regs.h、dispout_mpo.h）。第二个口的桌面按 DeskCluster bit1 可以是
// CLUSTER1，固定按 ESMART0 写会打开一个几何与地址都是旧值的窗口。

// 按回报的宽、高、行距算清黑范围，按保留口的桌面窗口 DeskWin 算使能位的偏移。回值同 RKG_DISP_POST_CLEAN_*；
// 失败时不写 Out 的可用值（窗口查不出偏移时回 BAD_ARG）。
uint32_t
RkgDispCalcPostClean (uint32_t KeepPort, uint32_t DeskWin, uint32_t Width, uint32_t Height, uint32_t Pitch,
                      RKG_DISP_POST_CLEAN *Out)
{
  RKG_DISP_LAYER_WIN Win;

  uint64_t RowBytes;
  uint64_t Bytes;

  if (Out == NULL) {
    return RKG_DISP_POST_CLEAN_BAD_ARG;
  }
  Out->RowBytes = 0u;
  Out->Pitch = 0u;
  Out->Rows = 0u;
  Out->Bytes = 0u;
  Out->Window = 0u;
  Out->EnOff = 0u;
  if (KeepPort >= 2u || RkgDispCalcLayerWindow(DeskWin, &Win) == 0u) {
    return RKG_DISP_POST_CLEAN_BAD_ARG;   // 本驱动只有两个口；桌面窗口查不出偏移
  }
  if (Width == 0u || Height == 0u) {
    return RKG_DISP_POST_CLEAN_BAD_GEOM;
  }
  RowBytes = (uint64_t)Width * 4u;
  if ((uint64_t)Pitch < RowBytes) {
    return RKG_DISP_POST_CLEAN_BAD_PITCH;
  }
  Bytes = (uint64_t)Pitch * (uint64_t)Height;
  if (Bytes > (uint64_t)RKG_DISP_POST_CLEAN_MAX) {
    return RKG_DISP_POST_CLEAN_TOO_BIG;
  }
  Out->RowBytes = (uint32_t)RowBytes;
  Out->Pitch = Pitch;
  Out->Rows = Height;
  Out->Bytes = Bytes;
  // 第一个口的记录在 RkgDispStop 之后已回到 ESMART2（DeskCluster bit0 换到 CLUSTER2 的，停设备路径先换回）。
  Out->Window = DeskWin;
  Out->EnOff = Win.Offset + ((DeskWin == RKG_DISP_WIN_CLUSTER0 || DeskWin == RKG_DISP_WIN_CLUSTER1 ||
                              DeskWin == RKG_DISP_WIN_CLUSTER2 || DeskWin == RKG_DISP_WIN_CLUSTER3)
                                 ? RKG_DISP_MPO_CL_CTRL0_OFF
                                 : RKG_DISP_WIN_REGION0_CTRL_OFF);
  return RKG_DISP_POST_CLEAN_OK;
}

// ---- 第二个口待机回执的处置（纯函数；单测 D61） ---------------------------------------------------------------------
// 停止设备时第二个口按显示器电源的关输出步骤关掉，等 VP1 的 INT_RAW bit6（DSP_HOLD_VALID，含义是"待机在当前帧
// 结束时生效"）。关完之后分四种：关之前本来就在待机、关之后读到回执、再关一次读到回执、两次都没读到。
// 第一种没有"进待机"这个动作可等，回执不会来：口本来就在待机时，关输出再置一次 standby 位
// 不会产生新的帧结束（driver/dispout_mode.c）。把它和"要求进待机但没回执"混在一起，这类停止
// 每次都会判成没确认。
// 入参是三个事实：关之前 DSP_CTRL 的待机位、关之后读到的回执、再关一次之后读到的回执。

// 三个事实决定接下来做什么。回值同 RKG_DISP_CALC_P1HOLD_*；"已在待机"先判，其余两种再看回执。
uint32_t
RkgDispCalcPort1HoldAction (uint32_t Held, uint32_t StandbyBefore, uint32_t RetryHeld)
{
  // "本来就在待机"先判：这一类的回执永远不会来，再关一次也不会来，不能算泄漏。
  if (StandbyBefore != 0u) {
    return RKG_DISP_CALC_P1HOLD_ALREADY;
  }
  if (Held != 0u) {
    return RKG_DISP_CALC_P1HOLD_NONE;
  }
  return (RetryHeld != 0u) ? RKG_DISP_CALC_P1HOLD_RETRIED : RKG_DISP_CALC_P1HOLD_LEAK;
}

// ---- 显示器 HDCP 端口只读探测的解码与结果码（纯函数；单测 D65） -----------------------------------------------------
// 探测读显示器上 I2C 从机 0x3A 的三处寄存器（读的实现在 dispout_ddc.c 的 RkgDispDdcHdcpRead）：0x40 Bcaps
// （1 字节）、0x00～0x04 Bksv（5 字节）、0x50 HDCP2Version（1 字节），按这个顺序。判定按 Linux 的 drm_hdcp.h：
// Bksv 40 位里恰好 20 个 1 才是有效的 HDCP 1.x 密钥选择向量；Bcaps bit6 = 中继器、bit5 = KSV FIFO 就绪、
// 其余位只报原值；HDCP2Version bit2 = 支持 HDCP 2.2 （见 docs/display/protected/hdcp-sink-probe/platform.md）。

// 显示器 HDCP 端口探测的解码与结果码（纯函数在 dispout_calc.c；单测 D65）。解码按 Linux 的
// drm_hdcp.h：Bksv 40 位里恰好 20 个 1 才有效（判支持 HDCP 1.x）；Bcaps bit6 = 中继器、bit5 = KSV FIFO 就绪；
// HDCP2Version bit2 = 支持 2.2。HdcpResult 按读到的字节（RKG_DISP_HDCP_READ_*）、失败原因（RKG_DISP_HDCP_WHY_*）
// 与 NACK/超时计数归出 RKG_DISP_HDCP_* 结果码；HdcpResultName 是结果码的固定英文名。RKG_DISP_HDCP_* 在 dispout_calc.h。
// Bksv 五个字节里 1 的个数（0～40）。Bksv 是每台显示器唯一的标识：驱动只算个数，不写日志、不保存原值。
uint32_t
RkgDispCalcHdcpKsvOnes (const uint8_t *Ksv)
{
  uint32_t Ones = 0u;
  uint32_t I;
  uint32_t B;

  for (I = 0u; I < 5u; I++) {
    for (B = Ksv[I]; B != 0u; B &= B - 1u) {
      Ones++;
    }
  }
  return Ones;
}

// Bksv 有效 = 40 位里恰好 20 个 1；有效的接收端才按"支持 HDCP 1.x"报。
uint32_t
RkgDispCalcHdcp14 (uint32_t KsvOnes)
{
  return (KsvOnes == 20u) ? 1u : 0u;
}

// Bcaps bit6 = 中继器。
uint32_t
RkgDispCalcHdcpRepeater (uint32_t Bcaps)
{
  return (Bcaps >> 6) & 1u;
}

// Bcaps bit5 = KSV FIFO 就绪。
uint32_t
RkgDispCalcHdcpKsvFifoReady (uint32_t Bcaps)
{
  return (Bcaps >> 5) & 1u;
}

// HDCP 2.2 支持三档：0x50 没读到记"未知"；读到了按 bit2 判（Linux 也只看这一位），原值由调用方另行照报。
uint32_t
RkgDispCalcHdcp22 (uint32_t Hdcp2Version, uint32_t Read)
{
  if (Read == 0u) {
    return RKG_DISP_HDCP22_UNKNOWN;
  }
  return ((Hdcp2Version & 0x04u) != 0u) ? RKG_DISP_HDCP22_YES : RKG_DISP_HDCP22_NO;
}

// 一趟探测的结果码。ReadMask 是读到的字节位；Why 是 RKG_DISP_HDCP_WHY_*；Nacks/Timeouts 是这一趟的计数。
// 判定次序：第一个字节（Bcaps）没读到时按原因分——只有 NACK（没有一次超时）= 0x3A 上没有 HDCP 端口；
// HPD 低、端口 0 被拒、本口没就绪各回各的；其余（超时、原因没记上）都按超时报。Bcaps 读到而 Bksv 不全 =
// partial；Bcaps 与 Bksv 都到（HDCP2Version 缺也算）= ok。
uint32_t
RkgDispCalcHdcpResult (uint32_t ReadMask, uint32_t Why, uint32_t Nacks, uint32_t Timeouts)
{
  if ((ReadMask & RKG_DISP_HDCP_READ_BCAPS) == 0u) {
    if (Why == RKG_DISP_HDCP_WHY_NACK && Timeouts == 0u && Nacks != 0u) {
      return RKG_DISP_HDCP_NO_PORT;
    }
    if (Why == RKG_DISP_HDCP_WHY_HPD) {
      return RKG_DISP_HDCP_HPD_LOW;
    }
    if (Why == RKG_DISP_HDCP_WHY_REFUSED) {
      return RKG_DISP_HDCP_PORT_REFUSED;
    }
    if (Why == RKG_DISP_HDCP_WHY_NOTREADY) {
      return RKG_DISP_HDCP_NOT_READY;
    }
    return RKG_DISP_HDCP_DDC_TIMEOUT;            // WHY_TIMEOUT，以及原因没记上的那一路
  }
  if ((ReadMask & RKG_DISP_HDCP_READ_KSV) == 0u) {
    return RKG_DISP_HDCP_PARTIAL;
  }
  return RKG_DISP_HDCP_OK;
}

// 结果码的固定英文名称（日志与诊断工具用，程序输出用英文）。不认识的值返回 "unknown"。
const char *
RkgDispCalcHdcpResultName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_HDCP_OK:
      return "ok";
    case RKG_DISP_HDCP_NO_PORT:
      return "no-hdcp-port";
    case RKG_DISP_HDCP_PARTIAL:
      return "partial";
    case RKG_DISP_HDCP_DDC_TIMEOUT:
      return "ddc-timeout";
    case RKG_DISP_HDCP_HPD_LOW:
      return "hpd-low";
    case RKG_DISP_HDCP_PORT_REFUSED:
      return "port-refused";
    case RKG_DISP_HDCP_BAD_PORT:
      return "bad-port";
    case RKG_DISP_HDCP_NOT_READY:
      return "not-ready";
    default:
      return "unknown";
  }
}

// ---- 时序提交路径的校验与提交计划输入 -------------------------------------------------------------------------------
// 系统送来的每条路径（DXGK_SET_TIMING_PATH_INFO 的输入字段）换成提交计划的输入并校验。纯函数，不读写状态。
// 调用方是 dispout_vidpn.c 的 RkgDispSetTimingsFromVidPn（入口、输出回填与目标记录）。
// 类型与常量在 dispout_calc.h。
// 校验口径：
//   * 路径数不超过已报告的目标数（Reported 位图里置位的个数，至多 RKG_DISP_TGT_COUNT），同一目标至多一条路径；
//   * 目标号小于 RKG_DISP_TGT_COUNT 且在 Reported 里（开关 DpPort = 0 时目标 2 不在，与没有第三个目标时逐项相同）；
//     更新类型 0～3；活动位 0/1；
//   * 线路格式：五个 6 位编码字段里恰好置一位，位深仅接受 8/10/12（驱动向系统报告的三档）；
//   * 输出色彩空间仅接受 G22_P709 与 G2084_P2020（早期系统仅传入这两种）；已定义但本驱动不支持的值
//     返回 color-unsupported，未定义的值按参数错返回 color。G2084_P2020 另判拓扑：复制模式或第一个口在
//     FirstPortModeset = 0 时返回 color-unsupported（系统要求 HDR 目标独占一个源）；
//   * 系统没有填的字段不判错，沿用该目标当前的值，并在输出的 Kept 里标出：
//       - 被移除的路径（更新类型 3）：目标正在离开拓扑，线路格式与输出色彩空间对它没有意义。合格的值仍然
//         解码；不合格的线路格式、本驱动不接受的色彩空间（含 RESERVED、30～33 与未定义的值）都沿用，
//         G2084_P2020 的拓扑判定也不做；
//       - 线路格式的五个编码字段合计 0 位的路径：线路格式沿用；输出色彩空间是 RESERVED（4）时同样是
//         "没有填"（开发板实测：停设备时被移除的路径线路格式 0、色彩空间 4），沿用。
//     选了线路格式的未移除路径上，RESERVED 仍是"已定义但不支持"。
// 拒绝时把第一条不合格的路径序号、字段与原值写进 Reject，调用方据此写日志（对象、字段与取值）。

// 本文件不包含 dispout.h，色彩空间在此另立，取值与那里的同名常量相同。目标数取 dispout_calc.h 的 RKG_DISP_TGT_COUNT。
#define RKG_DISP_SET_TIMING_CS_RESERVED     4u

// SelectedWireFormat 的五个 6 位字段各取出后置了几位。系统对选了编码的路径仅置一位；五个编码组合计 0 位的路径
// （Preference 占的 [1:0] 不进这五个字段）是"这次没有选编码"，不判参数错（见 RkgDispCalcSetTimingPaths 的输出一段）。
static uint32_t
RkgDispCalcSetTimingBitsSet (uint32_t V)
{
  uint32_t N = 0u;

  while (V != 0u) {
    V &= V - 1u;
    N++;
  }
  return N;
}

// 编码组合计 0 位的路径沿用该目标当前的编码与位深：CurEncoding/CurBits 是各目标的当前记录
// （RKG_DISP_TGT_COUNT 项，下标是目标号；可为 NULL，按各目标都没有记录处理）。没有记录、编码不是本驱动的
// 四种取值或位深不是 8/10/12 时，按 RGB 8 位。
static uint32_t
RkgDispCalcSetTimingKeepCurrent (const uint32_t *CurEncoding, const uint32_t *CurBits, uint32_t Target,
                                 uint32_t *Bits)
{
  uint32_t Enc = RKG_DISP_WIRE_RGB;
  uint32_t B = 8u;

  if (CurEncoding != NULL && Target < RKG_DISP_TGT_COUNT) {
    if (CurEncoding[Target] == RKG_DISP_WIRE_YUV422 || CurEncoding[Target] == RKG_DISP_WIRE_YUV444 ||
        CurEncoding[Target] == RKG_DISP_WIRE_YUV420) {
      Enc = CurEncoding[Target];
    }
    if (CurBits != NULL && (CurBits[Target] == 10u || CurBits[Target] == 12u)) {
      B = CurBits[Target];
    }
  }
  *Bits = B;
  return Enc;
}

// 一位位深标志换成位数：SDK 的 8 位 = 0x02、10 位 = 0x04、12 位 = 0x08；6、14、16 位本驱动不报告，返回 0。
static uint32_t
RkgDispCalcSetTimingDepth (uint32_t Bit)
{
  switch (Bit) {
    case 0x02u:
      return 8u;
    case 0x04u:
      return 10u;
    case 0x08u:
      return 12u;
    default:
      return 0u;
  }
}

// 把 Count 条路径换成提交计划的输入，按原顺序写 Out[0..Count-1]。返回 OK = 全部合格；否则 Reject 写第一条
// 不合格的路径序号、字段与原值（Reject 可为 NULL）。Out 的容量是 Max，至少要有 Count 项。不读写状态。
// Reported 是显示上下文已向系统报告的目标位图（bit n = 目标 n，调用方按 RkgDispTargetValid 取；开关 DpPort = 0 时
// 为 0x3）：路径数不超过其中置位的个数，目标号要在其中。位图只取 RKG_DISP_TGT_MASK_ALL 以内的位。
// CurEncoding 与 CurBits 是各目标当前的线路编码与位深（RKG_DISP_TGT_COUNT 项，可为 NULL），SelectedWireFormat
// 的五个编码组合计 0 位（Preference 忽略）的路径（VidPn 元素未变的请求，例如停设备、开关显示器电源，系统可以
// 不带编码）沿用它们，不判参数错。
// 输出色彩空间 12（G2084_P2020）另按拓扑判：复制模式（In[].Copy = 1）或第一个口在 FirstPortModeset = 0 时
// 返回 COLOR_UNSUPPORTED（系统要求 HDR 目标独占一个源，第一个口归固件时驱动不访问它的控制器）。
// 系统没有填的字段不判错、沿用当前的值，并在 Out[].Kept 里标出：被移除的路径（更新类型 3）上不合格的线路格式
// 与本驱动不接受的输出色彩空间（合格的值仍然解码，G2084_P2020 的拓扑判定不做）；没有选线路格式的路径上取值为
// RESERVED（4）的输出色彩空间。沿用的色彩空间取 In[].CurColorSpace。
// 目标 2（DP）在这里与两个 HDMI 目标同一套规则；它的线路格式另由调用方按 DP 的模式表核对（RkgDispSetTimingDpWireOk）。
uint32_t
RkgDispCalcSetTimingPaths (const RKG_DISP_SET_TIMING_IN *In, uint32_t Count, RKG_DISP_SET_TIMING_OUT *Out,
                           uint32_t Max, uint32_t Reported, const uint32_t *CurEncoding, const uint32_t *CurBits,
                           RKG_DISP_SET_TIMING_REJECT *Reject)
{
  uint32_t Seen = 0u;
  uint32_t i;

  if (Reject != NULL) {
    Reject->Path = RKG_DISP_SET_TIMING_NO_PATH;
    Reject->Field = RKG_DISP_SET_TIMING_FIELD_NONE;
    Reject->Value = 0u;
  }
  Reported &= RKG_DISP_TGT_MASK_ALL;
  if (Count > RkgDispCalcSetTimingBitsSet(Reported)) {
    if (Reject != NULL) {
      Reject->Path = RKG_DISP_SET_TIMING_NO_PATH;
      Reject->Field = RKG_DISP_SET_TIMING_FIELD_COUNT;
      Reject->Value = Count;
    }
    return RKG_DISP_SET_TIMING_PATH_COUNT;
  }
  if ((Count != 0u && In == NULL) || (Count != 0u && Out == NULL) || Max < Count) {
    if (Reject != NULL) {
      if (Count != 0u && In == NULL) {
        Reject->Field = RKG_DISP_SET_TIMING_FIELD_INPUT;
        Reject->Value = Count;
      } else if (Count != 0u && Out == NULL) {
        Reject->Field = RKG_DISP_SET_TIMING_FIELD_OUTPUT;
        Reject->Value = Count;
      } else {
        Reject->Field = RKG_DISP_SET_TIMING_FIELD_CAPACITY;
        Reject->Value = Max;
      }
    }
    return RKG_DISP_SET_TIMING_BAD_ARG;
  }
  for (i = 0u; i < Count; i++) {
    uint32_t Target = In[i].Target;
    uint32_t Update = In[i].Update;
    uint32_t Active = In[i].Active;
    uint32_t Wire = In[i].WireFormat;
    uint32_t Cs = In[i].ColorSpace;
    uint32_t Groups[5];
    uint32_t Enc = 0u;
    uint32_t Bits = 0u;
    uint32_t Encoding = RKG_DISP_WIRE_RGB;
    uint32_t Total = 0u;
    uint32_t Kept = 0u;
    uint32_t Removed = (Update == 3u) ? 1u : 0u;
    uint32_t WireBad;
    uint32_t j;

    // 目标号越界或不是已报告的目标、同一目标两条路径先判：它们决定后一条路径能不能进这张表。
    if (Target >= RKG_DISP_TGT_COUNT || (Reported & (1u << Target)) == 0u) {
      if (Reject != NULL) {
        Reject->Path = i;
        Reject->Field = RKG_DISP_SET_TIMING_FIELD_TARGET;
        Reject->Value = Target;
      }
      return RKG_DISP_SET_TIMING_TARGET;
    }
    if ((Seen & (1u << Target)) != 0u) {
      if (Reject != NULL) {
        Reject->Path = i;
        Reject->Field = RKG_DISP_SET_TIMING_FIELD_TARGET;
        Reject->Value = Target;
      }
      return RKG_DISP_SET_TIMING_DUP_TARGET;
    }
    if (Update > 3u) {
      if (Reject != NULL) {
        Reject->Path = i;
        Reject->Field = RKG_DISP_SET_TIMING_FIELD_UPDATE;
        Reject->Value = Update;
      }
      return RKG_DISP_SET_TIMING_UPDATE;
    }
    if (Active > 1u) {
      if (Reject != NULL) {
        Reject->Path = i;
        Reject->Field = RKG_DISP_SET_TIMING_FIELD_ACTIVE;
        Reject->Value = Active;
      }
      return RKG_DISP_SET_TIMING_ACTIVE;
    }

    // 线路格式：Preference（[1:0]）由系统置 0，驱动忽略；Rgb、YCbCr444、YCbCr422、YCbCr420、Intensity
    // 各 6 位。合计恰好置一位是选了编码的路径，置位所在字段给编码，置的是哪一位给位深；合计 0 位是
    // "这条路径没有选编码"，不是参数错（输出按当前编码沿用）；两位以上仍是参数错。
    Groups[0] = (Wire >> 2) & 0x3Fu;
    Groups[1] = (Wire >> 8) & 0x3Fu;
    Groups[2] = (Wire >> 14) & 0x3Fu;
    Groups[3] = (Wire >> 20) & 0x3Fu;
    Groups[4] = (Wire >> 26) & 0x3Fu;
    for (j = 0u; j < 5u; j++) {
      Total += RkgDispCalcSetTimingBitsSet(Groups[j]);
      if (Groups[j] != 0u) {
        Enc = j;
        Bits = RkgDispCalcSetTimingDepth(Groups[j]);
      }
    }
    WireBad = (Total > 1u || (Total == 1u && (Enc == 4u || Bits == 0u))) ? 1u : 0u;
    // 驱动没有报的位深也按线路格式参数错拒绝（RkgDispCalcWireFormat 的规则）：RGB、4:4:4 与 4:2:0 只有 8、10 位（PHY 的
    // 位深只配 8 或 10），4:2:2 有 8、10、12 位（同一个字符率）。
    if (Total == 1u && WireBad == 0u &&
        ((Enc == 2u) ? (Bits != 8u && Bits != 10u && Bits != 12u) : (Bits != 8u && Bits != 10u))) {
      WireBad = 1u;
    }
    // 被移除的路径：目标正在离开拓扑，系统不为它选线路格式与输出色彩空间，这两个字段里留的值对输出没有意义。
    // 合格的值仍然解码（只进日志与不生效的记录）；不合格的值不判参数错、不判不支持，沿用该目标当前的值：
    // 对它们回错会让停设备、换拓扑的提交无故失败或写出"拒绝"。
    if (WireBad != 0u && Removed == 0u) {
      if (Reject != NULL) {
        Reject->Path = i;
        Reject->Field = RKG_DISP_SET_TIMING_FIELD_WIRE;
        Reject->Value = Wire;
      }
      return RKG_DISP_SET_TIMING_WIRE;
    }
    if (Total == 0u || WireBad != 0u) {
      Kept |= RKG_DISP_SET_TIMING_KEPT_WIRE;
    }
    switch (Enc) {
      case 0u:
        Encoding = RKG_DISP_WIRE_RGB;
        break;
      case 1u:
        Encoding = RKG_DISP_WIRE_YUV444;
        break;
      case 2u:
        Encoding = RKG_DISP_WIRE_YUV422;
        break;
      default:
        Encoding = RKG_DISP_WIRE_YUV420;
        break;
    }

    if (Cs != RKG_DISP_SET_TIMING_CS_G22_P709 && Cs != RKG_DISP_SET_TIMING_CS_G2084_P2020) {
      // 系统没有填色彩空间的两种路径沿用该目标当前生效的值：被移除的路径（任何不接受的取值）；没有选线路格式
      // 的路径上的 RESERVED（这类请求不改变输出，例如停设备、开关显示器电源）。当前值不是本驱动接受的两种
      // 之一时（调用方没有生效的记录）按 G22_P709。沿用的值不过下面的拓扑判定：它在生效的那一次提交里判过。
      if (Removed != 0u || (Total == 0u && Cs == RKG_DISP_SET_TIMING_CS_RESERVED)) {
        Kept |= RKG_DISP_SET_TIMING_KEPT_COLOR;
        Cs = (In[i].CurColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020) ? RKG_DISP_SET_TIMING_CS_G2084_P2020
                                                                         : RKG_DISP_SET_TIMING_CS_G22_P709;
      } else {
        if (Reject != NULL) {
          Reject->Path = i;
          Reject->Field = RKG_DISP_SET_TIMING_FIELD_COLOR;
          Reject->Value = Cs;
        }
        // RESERVED（4）与 30～33 在 D3DDDI_OUTPUT_WIRE_COLOR_SPACE_TYPE 里已定义，本驱动不支持；
        // 其余值未定义，按参数错返回。前者不使整次提交失败，由调用方按路径报告不支持。
        if (Cs == RKG_DISP_SET_TIMING_CS_RESERVED || (Cs >= 30u && Cs <= 33u)) {
          return RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED;
        }
        return RKG_DISP_SET_TIMING_COLOR;
      }
    }
    // G2084_P2020 要求目标独占一个源（复制模式的从目标不满足），且第一个口归固件时驱动不访问它的
    // 控制器（FirstPortModeset = 0）。两者都按"已定义但本驱动不支持"回，调用方把这条路径报 0xD、不使整次
    // 提交失败，并在日志里写出是哪一条拓扑原因。被移除的路径不判：它不再输出，记录也不生效。
    if (Removed == 0u && (Kept & RKG_DISP_SET_TIMING_KEPT_COLOR) == 0u && Cs == RKG_DISP_SET_TIMING_CS_G2084_P2020 &&
        (In[i].Copy != 0u || (Target == RKG_DISP_PORT0 && In[i].FirstPortModeset == 0u))) {
      if (Reject != NULL) {
        Reject->Path = i;
        Reject->Field = RKG_DISP_SET_TIMING_FIELD_COLOR;
        Reject->Value = Cs;
      }
      return RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED;
    }

    Seen |= 1u << Target;
    Out[i].Target = Target;
    Out[i].Update = Update;
    Out[i].Active = Active;
    // 线路格式沿用：系统这次没有为这条路径选编码（合计 0 位；VidPn 元素未变的请求可以不带 SelectedWireFormat，
    // 开发板实测：停设备时一条路径整值为 0），或被移除的路径上留着不合格的值。用该目标当前的编码与位深。
    if ((Kept & RKG_DISP_SET_TIMING_KEPT_WIRE) != 0u) {
      Out[i].Encoding = RkgDispCalcSetTimingKeepCurrent(CurEncoding, CurBits, Target, &Out[i].Bits);
    } else {
      Out[i].Encoding = Encoding;
      Out[i].Bits = Bits;
    }
    Out[i].ColorSpace = Cs;
    Out[i].Kept = Kept;
  }
  return RKG_DISP_SET_TIMING_OK;
}

// 结果码与字段名的固定英文名称（日志与诊断工具用）。不认识的值返回 "unknown"。
// 结果码的固定英文名称（日志与诊断工具用，程序输出用英文）。不认识的值返回 "unknown"。
const char *
RkgDispCalcSetTimingName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_SET_TIMING_OK:
      return "ok";
    case RKG_DISP_SET_TIMING_BAD_ARG:
      return "bad-arg";
    case RKG_DISP_SET_TIMING_PATH_COUNT:
      return "path-count";
    case RKG_DISP_SET_TIMING_TARGET:
      return "target";
    case RKG_DISP_SET_TIMING_DUP_TARGET:
      return "dup-target";
    case RKG_DISP_SET_TIMING_UPDATE:
      return "update";
    case RKG_DISP_SET_TIMING_ACTIVE:
      return "active";
    case RKG_DISP_SET_TIMING_WIRE:
      return "wire";
    case RKG_DISP_SET_TIMING_COLOR:
      return "color";
    case RKG_DISP_SET_TIMING_COLOR_UNSUPPORTED:
      return "color-unsupported";
    default:
      return "unknown";
  }
}

// 字段名的固定英文名称。不认识的值返回 "unknown"。
const char *
RkgDispCalcSetTimingFieldName (uint32_t Field)
{
  switch (Field) {
    case RKG_DISP_SET_TIMING_FIELD_NONE:
      return "none";
    case RKG_DISP_SET_TIMING_FIELD_COUNT:
      return "count";
    case RKG_DISP_SET_TIMING_FIELD_TARGET:
      return "target";
    case RKG_DISP_SET_TIMING_FIELD_UPDATE:
      return "update";
    case RKG_DISP_SET_TIMING_FIELD_ACTIVE:
      return "active";
    case RKG_DISP_SET_TIMING_FIELD_WIRE:
      return "wire";
    case RKG_DISP_SET_TIMING_FIELD_COLOR:
      return "color";
    case RKG_DISP_SET_TIMING_FIELD_INPUT:
      return "input";
    case RKG_DISP_SET_TIMING_FIELD_OUTPUT:
      return "output";
    case RKG_DISP_SET_TIMING_FIELD_CAPACITY:
      return "capacity";
    default:
      return "unknown";
  }
}

// 线路编码（RKG_DISP_WIRE_*）的固定英文名称（日志用）：rgb、yuv422、yuv444、yuv420。不认识的值返回 "unknown"。
// 线路编码的固定英文名称（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcSetTimingWireName (uint32_t Encoding)
{
  switch (Encoding) {
    case RKG_DISP_WIRE_RGB:
      return "rgb";
    case RKG_DISP_WIRE_YUV422:
      return "yuv422";
    case RKG_DISP_WIRE_YUV444:
      return "yuv444";
    case RKG_DISP_WIRE_YUV420:
      return "yuv420";
    default:
      return "unknown";
  }
}

// 一条路径回给系统的 ConnectionStatus。0xE = LinkConfigurationSucceeded、0xD = LinkConfigurationFailed，
// 与 DXGK_CONNECTION_STATUS 的同名值相同。路径被移除时只能报 0xE（系统按输入逐条核对）；其余情况下提交失败或
// 色彩空间不支持报 0xD。正常成功必须报 0xE：单路径、活动时报 0xD 会让系统把这条路径置为不活动后再调一次。
uint32_t
RkgDispCalcSetTimingLinkStatus (uint32_t Update, uint32_t Unsupported, uint32_t CommitOk)
{
  if (Update == 3u) {
    return RKG_DISP_SET_TIMING_LINK_OK;
  }
  if (CommitOk == 0u || Unsupported != 0u) {
    return RKG_DISP_SET_TIMING_LINK_FAILED;
  }
  return RKG_DISP_SET_TIMING_LINK_OK;
}

// 一条路径在这一次时序提交里算不算设上了（给 RkgDispCalcSetTimingLinkStatus 的 CommitOk）。CommitOk = 提交本体成功；
// Update = 这条路径的更新类型；FailMask = 请求的模式没有生效的口（RkgDispCalcCommitFailMask，位同 PortMask）；
// Target = 这条路径的目标。提交本体成功时都算设上。本体失败时只有同时满足三条的路径算设上：本体给出了失败的口
// （FailMask 非 0）、这条路径没有变化（Update = 0）、它的目标不在失败的口里。原因：dxgkrnl 对报了链路配置失败的每条
// 路径不看更新类型，一律把它的源置为不活动并删掉这个源的路径；没有变化、仍然出图的路径报失败时，它的显示器也随之
// 没有画面。有变化的路径在本体失败时没有按请求生效（本驱动把记录退回提交前），仍报失败。FailMask 为 0 表示失败不在
// 某个口的硬件上（例如拓扑校验），所有路径都不算设上。
uint32_t
RkgDispCalcSetTimingPathOk (uint32_t CommitOk, uint32_t Update, uint32_t FailMask, uint32_t Target)
{
  if (CommitOk != 0u) {
    return 1u;
  }
  if (FailMask == 0u || Update != 0u || Target >= 32u) {
    return 0u;
  }
  return ((FailMask & (1u << Target)) == 0u) ? 1u : 0u;
}

// 一条路径的线路格式与色彩空间记录是否生效：路径被移除（Update = 3）或色彩空间不支持时为 0，其余为 1。
// 一条路径的线路格式与色彩空间记录是否生效：路径被移除（Update = 3）或色彩空间不支持时为 0，其余为 1。
// 提交失败时调用方不写记录，也不调本函数。
uint32_t
RkgDispCalcSetTimingValid (uint32_t Update, uint32_t Unsupported)
{
  if (Update == 3u || Unsupported != 0u) {
    return 0u;
  }
  return 1u;
}

// 开关 SetTimings 的取值非 0 时才挂 DxgkDdiSetTimingsFromVidPn；为 0 时返回 0，这一项槽位保持 NULL。
// 开关 SetTimings 的取值非 0 时才挂 DxgkDdiSetTimingsFromVidPn；为 0 时返回 0，这一项槽位保持 NULL。
uint32_t
RkgDispCalcSetTimingHook (uint32_t Switch)
{
  return (Switch != 0u) ? 1u : 0u;
}

// ---- 目标模式报的线路格式位 -----------------------------------------------------------------------------------------
// D3DKMDT_WIRE_FORMAT_AND_PREFERENCE 的 Preference 占 [1:0]，Rgb、YCbCr444、YCbCr422、YCbCr420、Intensity 各占
// 6 位，从低到高排在 [7:2]、[13:8]、[19:14]、[25:20]、[31:26]（D3DKMDT_BITS_PER_COMPONENT_08 = 0x02、
// _10 = 0x04、_12 = 0x08）。本函数只填 RGB、两种 YCbCr 与 4:2:0 的字段，Preference 由调用方按模式标。
// 规则：
// 能力按厂商驱动的模式能力（mode_color_caps_init 与 dw_hdmi_rockchip_get_mode_color_caps）
// [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:3228-3305]：
//   * RGB：8 位恒报（模式表已按链路上限过滤）；10 位取位深策略 RkgDispCalcDeepColor（DC_30BIT，字符率 ×10/8
//     不超过 min(链路上限, 600 MHz)，开关 DeepColor）。
//   * YCbCr 4:4:4：显示器声明（CtaYcbcr444）且字符率不超过链路上限时报 8 位；10 位另要 VSDB 的 DC_Y444 与 DC_30BIT，
//     字符率条件与 RGB 10 位相同。
//   * YCbCr 4:2:2：显示器声明（CtaYcbcr422）且像素时钟不超过链路上限时 8、10、12 位一起报：4:2:2 各位深在 TMDS 上是
//     同一种格式、同一个字符率（"yuv422 8bit and 10bit are the same format"，同文件 :3242-3246）。
//   * YCbCr 4:2:0：只在开关 SetTimings 非 0 时报（旧入口不传线路格式，只能出 RGB）。模式的 VIC 在 Y420CMDB 里时另加
//     4:2:0 的位；VIC 在 Y420VDB 里（只支持 4:2:0），或在 Y420CMDB 里而 RGB 8 位的字符率超过链路上限、4:2:0 8 位放得下
//     时（同文件 :3303-3311 的"only support YUV420"），只报 4:2:0 的位。8 位在字符率不超过链路上限时报；10 位另要论坛块的
//     DC_30bit_420。
//   * 12 位的 RGB、4:4:4 与 4:2:0 不报：PHY 的位深只配 8 或 10（同文件 :2700-2705），厂商的能力表也没有这三档。
// 字符率见 RkgDispCalcWireCharKhz（4:2:2 恒等于像素时钟）。链路上限取 EDID 算出的 LinkMaxKhz。
// 开关 WireFormat：0 自动；1、2、3 只报所选的一种编码（1 = 4:4:4、2 = 4:2:2、3 = 4:2:0，测试用）：凡报告所选
// 编码的模式，把 RGB、其余 YCbCr 编码与 4:2:0 全部置 0，只留所选的一组——联合体没有编码偏好字段，系统在有
// RGB 时总选 RGB，留着 RGB 上板验不到所选编码的输出；没有所选编码的模式照旧报 RGB，桌面仍能点亮。缺省 0。
// 其它取值与 0 相同按自动算。

// 帧封装输出交给 VP、PHY、链路与音频的像素时钟（kHz）。只有"立体源 + 模式可帧封装 + 逐行"同时成立才加倍；
// 缺任一条件都回原二维时钟。加倍装不进 32 位时返回 0，调用方按无可用时钟拒绝、一笔不写。纯函数，任意 IRQL。
uint32_t
RkgDispCalcFpOutClockKhz (uint32_t ClockKhz, uint32_t Stereo, uint32_t Fp3d, uint32_t Interlaced)
{
  if (Stereo == 0u || Fp3d == 0u || Interlaced != 0u) {
    return ClockKhz;
  }
  return (ClockKhz <= 0x7FFFFFFFu) ? ClockKhz * 2u : 0u;
}

// 一种编码、一种位深下的 TMDS 字符率（kHz）：4:2:2 恒等于像素时钟；4:2:0 = 像素时钟 × 位深 / 16；RGB 与 4:4:4 =
// 像素时钟 × 位深 / 8。模式表、位深策略、链路计划、音频 ACR、PHY 码率与诊断都按它。纯函数，任意 IRQL。
// 一种编码、一种位深下的 TMDS 字符率（kHz），模式表、位深策略、链路计划、音频 ACR、PHY 码率与诊断都按它：
//   * YCbCr 4:2:2：恒等于像素时钟，与位深无关（4:2:2 的 8、10、12 位在 TMDS 上是同一种 24 位格式）。
//   * YCbCr 4:2:0：像素时钟 × 位深 / 8 / 2（每两个像素共用色度，8 位是像素时钟的一半）。
//   * RGB 与 4:4:4：像素时钟 × 位深 / 8（10 位是像素时钟的 1.25 倍）。
// 依据：控制器 hdmi_get_tmdsclock 只对非 4:2:2 乘位深 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2551-2572]；厂商
// 胶层 4:2:2 或 8 位时 tmdsclock = pixclock、4:2:0 再除以 2 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2434-2440]。
// 64 位中间量避免像素时钟与位深相乘溢出。纯函数，任意 IRQL。
uint32_t
RkgDispCalcWireCharKhz (uint32_t PixelKhz, uint32_t Bits, uint32_t Encoding)
{
  if (Encoding == RKG_DISP_WIRE_YUV422) {
    return PixelKhz;
  }
  if (Encoding == RKG_DISP_WIRE_YUV420) {
    return (uint32_t)(((uint64_t)PixelKhz * (uint64_t)Bits) / 16u);
  }
  return (uint32_t)(((uint64_t)PixelKhz * (uint64_t)Bits) / 8u);
}

// YCbCr 4:2:0 一档位深交给 PHY 的码率（kHz）= 像素时钟 × 位深 × 10 ÷ 16，先乘后除：8 位 1080p60 是 742 500、
// 10 位是 928 125，两个都是锁相环表的表项。像素时钟为 0 或结果超出 32 位时返回 0。纯函数，任意 IRQL。
// YCbCr 4:2:0 的 PHY 码率（kHz）= 像素时钟 × 位深 × 10 ÷ 16，先乘后除：10 位的 1080p60 字符率是 92 812.5 kHz，
// 截成整数再乘 10 会得到 928 120，而表项是 928 125。8 位是像素时钟 × 5、10 位是像素时钟 × 6.25：
// 1080p60 的 742 500 与 928 125 kHz 都是锁相环表的表项 [参考: edk2 .../PhyRockchipSamsungHdptxHdmi.c:662-705]。
// 像素时钟为 0 或结果装不进 32 位时返回 0，调用方一笔都不写。
uint32_t
RkgDispCalcWireY420PhyRateKhz (uint32_t PixelKhz, uint32_t Bits)
{
  uint64_t Rate = (uint64_t)PixelKhz * (uint64_t)Bits * (uint64_t)RKG_DISP_PHY_TMDS_MULT / 16u;

  if (PixelKhz == 0u || Rate > 0xFFFFFFFFull) {
    return 0u;
  }
  return (uint32_t)Rate;
}

// 交给 PHY 的码率（kHz）= 字符率 × 10，先乘后除：4:2:2 = 像素时钟 × 10（PHY 位深恒按 8），4:2:0 走
// RkgDispCalcWireY420PhyRateKhz，RGB 与 4:4:4 = 像素时钟 × 位深 × 10 / 8。装不进 32 位时返回 0。纯函数，任意 IRQL。
// 一种编码、一种位深交给 PHY 的码率（kHz）= 字符率 × 10（RkgDispCalcWireCharKhz 的规则，先乘后除，不在字符率上截断）：
// 4:2:2 = 像素时钟 × 10（PHY 位深恒按 8 配，厂商同样 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2693-2705]），
// 4:2:0 = 像素时钟 × 位深 × 10 / 16，RGB 与 4:4:4 = 像素时钟 × 位深 × 10 / 8（10 位是像素时钟 × 12.5）。
// 结果装不进 32 位时返回 0。纯函数，任意 IRQL。
uint32_t
RkgDispCalcWirePhyRateKhz (uint32_t PixelKhz, uint32_t Bits, uint32_t Encoding)
{
  uint64_t Rate;

  if (Encoding == RKG_DISP_WIRE_YUV420) {
    return RkgDispCalcWireY420PhyRateKhz(PixelKhz, Bits);
  }
  if (Encoding == RKG_DISP_WIRE_YUV422) {
    Rate = (uint64_t)PixelKhz * (uint64_t)RKG_DISP_PHY_TMDS_MULT;
  } else {
    Rate = (uint64_t)PixelKhz * (uint64_t)Bits * (uint64_t)RKG_DISP_PHY_TMDS_MULT / 8u;
  }
  return (Rate > 0xFFFFFFFFull) ? 0u : (uint32_t)Rate;
}

// 交给 PHY（0x218 的 PLL_PCG_CLK_SEL）与 VO GRF 位深字段的位深：4:2:2 恒为 8（8、10、12 位在 TMDS 上是同一种 24 位
// 格式，码率按像素时钟），其余编码回 Bits。线路记录与 AVI 仍按系统选定的 Bits。纯函数，任意 IRQL。
// 交给 PHY 与 VO GRF 位深字段的位深。YCbCr 4:2:2 恒按 8：厂商配 PHY 时 4:2:2 一律 bpc = 8
// [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2700-2705]，GRF 位深在 8 位或 YUYV10_1X20（4:2:2
// 10 位）时写 8BPC [参考: 同文件 :2045-2048]；4:2:2 的 8、10、12 位在 TMDS 上是同一种 24 位格式，码率按像素时钟
// （RkgDispCalcWirePhyRateKhz）。12 位与 10 位同样按 8 配。其余编码回 Bits。纯函数，任意 IRQL。
uint32_t
RkgDispCalcWirePhyBpc (uint32_t Encoding, uint32_t Bits)
{
  return (Encoding == RKG_DISP_WIRE_YUV422) ? 8u : Bits;
}

// 这一档位深的字符率是否不超过链路上限。
static uint32_t
RkgDispCalcWireFits (uint32_t PixelKhz, uint32_t Bits, uint32_t Encoding, uint32_t LinkMaxKhz)
{
  return (RkgDispCalcWireCharKhz(PixelKhz, Bits, Encoding) <= LinkMaxKhz) ? 1u : 0u;
}

// 4:2:0 一组要报的位深位：8 位在字符率不超过链路上限时报；10 位另要显示器声明 DC_30bit_420
// [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:3248-3252]。12 位与 16 位不报（PHY 位深只配 8 或 10）。
static uint32_t
RkgDispCalcWireY420 (const RKG_DISP_EDID_INFO *Info, uint32_t PixelKhz, uint32_t LinkMaxKhz)
{
  uint32_t Bits = 0u;

  if (RkgDispCalcWireFits(PixelKhz, 8u, RKG_DISP_WIRE_YUV420, LinkMaxKhz) != 0u) {
    Bits |= RKG_DISP_WIRE_BITS_08;
  }
  if ((Info->HfDc30Bit420 != 0u) &&
      (RkgDispCalcWireFits(PixelKhz, 10u, RKG_DISP_WIRE_YUV420, LinkMaxKhz) != 0u)) {
    Bits |= RKG_DISP_WIRE_BITS_10;
  }
  return Bits;
}

// 位图（按 VIC 索引）里这一位是否置起；VIC 0 不是合法 VIC。
static uint32_t
RkgDispCalcWireVicBit (const uint8_t *Map, uint32_t Vic)
{
  if (Vic == 0u || Vic >= 128u) {
    return 0u;
  }
  return ((Map[Vic >> 3] >> (Vic & 7u)) & 1u);
}

// 填目标模式的线路格式位（纯函数，任意 IRQL）。输入位深开关与线路格式开关、端口号、这个目标的 EDID 能力
// （RKG_DISP_EDID_INFO）、模式的像素时钟（kHz）、模式的 CTA VIC（DTD 为 0）与开关 SetTimings 的取值，返回按上面
// 偏移排好的 30 位（Preference 为 0，可直接 OR 模式偏好），规则按厂商驱动的模式能力：RGB 8 位恒报（模式表已按链路
// 上限过滤）、10 位取位深策略；YCbCr 4:4:4 的 8 位要 YCbCr444 位、10 位另要 DC_Y444 与 DC_30BIT 且 10 位字符率不超过
// min(链路上限, 600 MHz)；4:2:2 的 8/10/12 位一起报（同一个字符率）；SetTimings 非 0 时，Y420CMDB 列出的模式另加 4:2:0
// 的 8/10 位，Y420VDB 列出的模式、或 Y420CMDB 列出而 RGB 8 位超过链路上限的模式只报 4:2:0 的位；12 位的 RGB、4:4:4
// 与 4:2:0 不报；Info 为空（没有 EDID）时只报 RGB 8 位。Intensity 不报。锁相环有没有参数由调用方另去掉。
// 定义在 dispout_calc.c；调用方是 dispout_vidpn.c 的目标模式集与两个建表函数的日志。
// 填目标模式的线路格式位（返回值已按联合体的位置排好，Preference 为 0，可直接 OR 模式偏好）。
// DeepColor 与 Port 只用于 RGB 10 位的策略；Info 为空（没有 EDID）时只报 RGB 8 位。Vic 是这一条模式的
// CTA VIC（DTD 为 0），SetTimings 是开关 SetTimings 的取值（0 时不报 4:2:0）。WireFormat 是开关
// WireFormat 的取值：1、2、3 只留所选编码的一组（见本文件"开关 WireFormat"一段），0 与 4 自动。
// 锁相环表对某一档码率有没有参数不在这里判（本文件不链锁相环表），由调用方按 PHY 码率去掉没有参数的位深。
uint32_t
RkgDispCalcWireFormat (uint32_t DeepColor, uint32_t WireFormat, uint32_t Port,
                       const RKG_DISP_EDID_INFO *Info, uint32_t PixelKhz, uint32_t Vic, uint32_t SetTimings)
{
  uint32_t Rgb = 0u;
  uint32_t Y444 = 0u;
  uint32_t Y422 = 0u;
  uint32_t Y420 = 0u;
  uint32_t Y420Cmdb = 0u;
  uint32_t Y420Vdb = 0u;
  uint32_t LinkMax;
  uint32_t Bits = 0u;
  uint32_t Rate = 0u;

  if (Info == NULL) {
    return RKG_DISP_WIRE_BITS_08 << RKG_DISP_WIRE_SHIFT_RGB;
  }
  LinkMax = (Info->LinkMaxKhz != 0u) ? Info->LinkMaxKhz : RKG_DISP_EDID_LINK_DEFAULT_KHZ;
  if (Vic != 0u) {
    Y420Cmdb = RkgDispCalcWireVicBit(Info->Y420CmdbVic, Vic);
    Y420Vdb  = RkgDispCalcWireVicBit(Info->Y420VdbVic, Vic);
  }
  // RGB 8 位的字符率（像素时钟）超过链路上限、4:2:0 8 位放得下，而 Y420CMDB 声明这一条也能 4:2:0 时，与 Y420VDB
  // 一样只报 4:2:0 一组。
  if (Y420Cmdb != 0u && RkgDispCalcWireFits(PixelKhz, 8u, RKG_DISP_WIRE_RGB, LinkMax) == 0u &&
      RkgDispCalcWireFits(PixelKhz, 8u, RKG_DISP_WIRE_YUV420, LinkMax) != 0u) {
    Y420Vdb = 1u;
  }

  // 只支持 4:2:0 的模式：只报 4:2:0 一组。开关 SetTimings 为 0 时这类模式不进模式表（解析时已过滤），返回 0 只是防御。
  if (Y420Vdb != 0u) {
    if (SetTimings == 0u) {
      return 0u;
    }
    return RkgDispCalcWireY420(Info, PixelKhz, LinkMax) << RKG_DISP_WIRE_SHIFT_Y420;
  }

  // RGB 8 位恒报：模式表已按链路上限过滤，表里的模式 RGB 8 位都放得下（厂商对这类模式同样不去掉 RGB 8 位）。
  Rgb = RKG_DISP_WIRE_BITS_08;
  if (RkgDispCalcDeepColor(DeepColor, Port, Info, PixelKhz, &Bits, &Rate) == RKG_DISP_DEEP_IS_10) {
    Rgb |= RKG_DISP_WIRE_BITS_10;
  }

  // 开关 3（测试用）：能报 4:2:0 的模式只留 4:2:0 一组（RGB 与其余 YCbCr 编码置 0），系统只能选 4:2:0；
  // 没有所选编码的模式仍按 RGB 一组报，桌面仍能点亮。
  if (WireFormat == RKG_DISP_WIRE_SWITCH_PREF420) {
    if ((Y420Cmdb != 0u) && (SetTimings != 0u)) {
      Y420 = RkgDispCalcWireY420(Info, PixelKhz, LinkMax);
      if (Y420 != 0u) {
        return Y420 << RKG_DISP_WIRE_SHIFT_Y420;
      }
    }
    return Rgb << RKG_DISP_WIRE_SHIFT_RGB;
  }

  if (Info->CtaYcbcr444 != 0u && WireFormat != RKG_DISP_WIRE_SWITCH_PREF422 &&
      RkgDispCalcWireFits(PixelKhz, 8u, RKG_DISP_WIRE_YUV444, LinkMax) != 0u) {
    Y444 = RKG_DISP_WIRE_BITS_08;
    if (Info->VsdbDcY444 != 0u && Info->VsdbDc30Bit != 0u &&
        RkgDispCalcWireCharKhz(PixelKhz, 10u, RKG_DISP_WIRE_YUV444) <= RkgDispCalcWireSinkMax(Info)) {
      Y444 |= RKG_DISP_WIRE_BITS_10;
    }
  }
  if (Info->CtaYcbcr422 != 0u && WireFormat != RKG_DISP_WIRE_SWITCH_PREF444 &&
      RkgDispCalcWireFits(PixelKhz, 8u, RKG_DISP_WIRE_YUV422, LinkMax) != 0u) {
    Y422 = RKG_DISP_WIRE_BITS_08 | RKG_DISP_WIRE_BITS_10 | RKG_DISP_WIRE_BITS_12;
  }
  // Y420CMDB 列出的模式：在 RGB/444/422 之外另加 4:2:0 的位。SetTimings 为 0 时一律不报（旧入口只能出 RGB）。
  if ((Y420Cmdb != 0u) && (SetTimings != 0u)) {
    Y420 = RkgDispCalcWireY420(Info, PixelKhz, LinkMax);
  }

  // 开关 1、2（测试用）：凡报告所选编码的模式，把 RGB、另一种 YCbCr 编码与 4:2:0 置 0，只留所选的一组，
  // 让系统只能选它；没有所选编码的模式保持上面算出的位（RGB 仍报），桌面仍能点亮。
  if (WireFormat == RKG_DISP_WIRE_SWITCH_PREF444 && Y444 != 0u) {
    return Y444 << RKG_DISP_WIRE_SHIFT_Y444;
  }
  if (WireFormat == RKG_DISP_WIRE_SWITCH_PREF422 && Y422 != 0u) {
    return Y422 << RKG_DISP_WIRE_SHIFT_Y422;
  }
  return (Rgb << RKG_DISP_WIRE_SHIFT_RGB) | (Y444 << RKG_DISP_WIRE_SHIFT_Y444) |
         (Y422 << RKG_DISP_WIRE_SHIFT_Y422) | (Y420 << RKG_DISP_WIRE_SHIFT_Y420);
}

// 开关 DeepColor 为 0 时去掉报给系统的深色位：RGB、YCbCr 4:4:4 与 4:2:0 只留 8 位一档，YCbCr 4:2:2 一组与 Preference
// 两位原样；非 0 时原样返回。
//   * 去掉的是提高 TMDS 字符率的那几档（RGB/4:4:4 10 位是像素时钟 × 1.25，4:2:0 10 位的 PHY 位深按 10 配）：
//     RkgDispCalcWireFormat 的 DeepColor 只经位深策略去掉 RGB 10 位，4:4:4 与 4:2:0 的 10 位仍按 EDID 报，系统打开 HDR
//     时就选了 YCbCr 4:4:4 10 位（开发板实测 DeepColor 0、Pixio 1080p60：`set timings: target 0 ... yuv444 10-bit`）。
//   * 4:2:2 的 8/10/12 位在 TMDS 上是同一种 24 位格式：字符率等于像素时钟，PHY 与 GRF 位深都按 8 配
//     （RkgDispCalcWirePhyRateKhz、RkgDispCalcWirePhyBpc），不是深色码率，留着不破坏"线路保持 8 位码率"。
//   * 必须留：曾把 4:2:2 也截成 8 位，每条模式没有一档 10 位以上，类型 19 的 FormatBitDepths 为 0x00208208，系统报
//     hdrSupported=0、打开 HDR 回 50（开发板实测 DeepColor 0、Pixio 第一个口）。留下后每条模式与缺省档的 Pixio 4K60
//     同形（rgb 8、yuv444 8、yuv422 8/10/12），那一组下系统认 HDR 并选 `rgb 8-bit cs 12`（开发板实测 wb-hdr4k）。
// 各编码的 8 位放得下才会有更高的位，所以截完不会是 0。纯函数，任意 IRQL；调用方是 dispout_vidpn.c 的
// RkgDispVidpnWireFormat。
uint32_t
RkgDispCalcWireDeepColorCap (uint32_t DeepColor, uint32_t Wire)
{
  uint32_t Keep = 0x3u | (RKG_DISP_WIRE_BITS_08 << RKG_DISP_WIRE_SHIFT_RGB) |
                  (RKG_DISP_WIRE_BITS_08 << RKG_DISP_WIRE_SHIFT_Y444) |
                  (RKG_DISP_WIRE_GROUP_MASK << RKG_DISP_WIRE_SHIFT_Y422) |
                  (RKG_DISP_WIRE_BITS_08 << RKG_DISP_WIRE_SHIFT_Y420);

  return (DeepColor != 0u) ? Wire : (Wire & Keep);
}

// ---- 线路格式输出的写清单（纯函数） -------------------------------------------------------------------
// 本口这一次要出的线路编码（0 = RGB、1 = YUV422、2 = YUV444、3 = YUV420）。第一个口只在 FirstPortModeset 非 0
// 时参与；记录未生效（SetTimingValid = 0）时回 RGB。两条路径各按自己的目标记录出编码。纯函数，任意 IRQL。
// 本口这一次要出的编码：0 = RGB、1 = YUV422、2 = YUV444、3 = YUV420。第一个口只在 FirstPortModeset 非 0 时由
// 本驱动换模式，为 0 时归固件；记录未生效（移除、色彩空间不支持或提交失败）时回 RGB。两条路径各按自己的
// 目标记录出编码（接口复用删除后没有"两个口同一路像素"的复制，原 Clone 恒 RGB 的分支随参数一并删去）。
uint32_t
RkgDispCalcYuvEncoding (uint32_t Port, uint32_t FirstPortModeset, uint32_t SetTimingValid, uint32_t Encoding)
{
  if (Port > 1u || SetTimingValid == 0u) {
    return RKG_DISP_WIRE_RGB;
  }
  if (Port == 0u && FirstPortModeset == 0u) {
    return RKG_DISP_WIRE_RGB;
  }
  if (Encoding == RKG_DISP_WIRE_YUV422 || Encoding == RKG_DISP_WIRE_YUV444 ||
      Encoding == RKG_DISP_WIRE_YUV420) {
    return Encoding;
  }
  return RKG_DISP_WIRE_RGB;
}

// 输出色彩空间对应的 CSC 模式：G22_P709（0）回 BT709L（1），G2084_P2020（12）回 BT2020（3），其余回 BT709L。
// 输出色彩空间换成 CSC 模式：G22_P709 用 BT709L，G2084_P2020 用 BT2020，其余按 BT709L（与 EDK2 的缺省一致）。
uint32_t
RkgDispCalcYuvCsc (uint32_t ColorSpace)
{
  return (ColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020) ? RKG_DISP_CSC_BT2020 : RKG_DISP_CSC_BT709L;
}

// 一个口 DSP_CTRL 的五个抖动位（[20:16]）按线路编码与位深的取值，见 dispout_calc.c 的定义处注释。HDMI 的各种线路
// 都不开 dither_down_en，dither_down_sel 恒为 ALLEGRO，dither_down_mode 恒为 0；pre_dither_down_en 只在 RGB 8 位
// 置位。纯函数，任意 IRQL。
// DSP_CTRL 的五个抖动位，按厂商内核 vop2_dither_setup 在设模式时由总线格式一次定
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:11089-11158]，五位都在这里写全：
// - 本驱动的 HDMI 线路对应的总线格式是 RGB888_1X24、RGB101010_1X30、YUV8_1X24 / YUV10_1X30（4:4:4）、
//   YUYV8_1X16 / YUYV10_1X20（4:2:2）、UYYVYY8_0_5X24 / UYYVYY10_0_5X30（4:2:0）。这些格式在参考里都写
//   dither_down_en = 0；dither_down_mode 只在 RGB565 与 RGB666 两类面板格式下才写，HDMI 不用，取从 0 拼整字时的 0
//   [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1614-1641、1856]。dither_down_en 为 0 时 mode 不起作用。
// - pre_dither_down_en：RGB 8 位置位，10 位以上清；YCbCr 输出在没有 VOP_FEATURE_POST_FRC_V2 的 VP 上清。RK3588 的
//   四个 VP 都没有这一特性 [参考: ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:3034-3093 的 rk3588_vop_video_ports]。
// - dither_down_sel：没有 POST_FRC_V2 时写 DITHER_DOWN_ALLEGRO（= 0）；主线对所有输出也写 ALLEGRO
//   [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop.h dither_down_mode_sel；rockchip_drm_vop2.c:1639-1640]。
// 主线另在 YUV8_1X24、UYYVYY8_0_5X24 与 OUT_MODE 不是 AAAA 时置 pre_dither_down_en，与厂商相反；本驱动取厂商口径
// （同一控制器的 RK3588 分支），YCbCr 都清。
uint32_t
RkgDispCalcVpDither (uint32_t Encoding, uint32_t Bits)
{
  uint32_t Dither = RKG_DISP_VOP2_DITHER_DOWN_ALLEGRO << RKG_DISP_VOP2_VP_DSP_CTRL_DITHER_SEL_SHIFT;

  uint32_t Yuv = (Encoding == RKG_DISP_WIRE_YUV422 || Encoding == RKG_DISP_WIRE_YUV444 ||
                  Encoding == RKG_DISP_WIRE_YUV420) ? 1u : 0u;

  if (Yuv == 0u && Bits != 10u && Bits != 12u) {
    Dither |= RKG_DISP_VOP2_VP_DSP_CTRL_PRE_DITHER;
  }
  return Dither;
}

// 一个口的 DSP_CTRL 整字：编码定 OUT_MODE、R2Y 与两位交换，抖动位取 RkgDispCalcVpDither，Standby 非 0 置 bit31，
// Interlaced 非 0 置 P2I、场极性与隔行三位（逐行时三位恒 0）；OWN 以外的位取 Keep。纯函数，任意 IRQL。
// DSP_CTRL 整字。按参考在设模式时从 0 拼出 out_mode、两位交换、R2Y 与抖动位
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1846-1856、1945-1947]，抖动位取 RkgDispCalcVpDither。
// 编码对应的 OUT_MODE 与交换位：4:2:2 是 9，4:2:0 是 0xE，RGB 与 4:4:4 是 0xF，4:4:4 另置 RB 与 RG 两位交换；
// YCbCr 都置 R2Y。隔行的三位照 Linux 的 p2i_en、field_pol 与 interlace 一起置上（0xE0）
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.h:650-653；rockchip_drm_vop2.c:1846-1856]。
uint32_t
RkgDispCalcVpDspCtrl (uint32_t Encoding, uint32_t Bits, uint32_t Standby, uint32_t Keep, uint32_t Interlaced)
{
  uint32_t Own;

  if (Encoding == RKG_DISP_WIRE_YUV422) {
    Own = RKG_DISP_VOP2_VP_DSP_CTRL_R2Y | RKG_DISP_VOP2_VP_DSP_CTRL_OUT_422;
  } else if (Encoding == RKG_DISP_WIRE_YUV444) {
    Own = RKG_DISP_VOP2_VP_DSP_CTRL_R2Y | RKG_DISP_VOP2_VP_DSP_CTRL_OUT_AAAA | RKG_DISP_VOP2_VP_DSP_CTRL_RB_SWAP |
          RKG_DISP_VOP2_VP_DSP_CTRL_RG_SWAP;
  } else if (Encoding == RKG_DISP_WIRE_YUV420) {
    Own = RKG_DISP_VOP2_VP_DSP_CTRL_R2Y | RKG_DISP_VOP2_VP_DSP_CTRL_OUT_420;
  } else {
    Own = RKG_DISP_VOP2_VP_DSP_CTRL_OUT_AAAA;
  }
  Own |= RkgDispCalcVpDither(Encoding, Bits);
  if (Interlaced != 0u) {
    Own |= RKG_DISP_VOP2_VP_DSP_CTRL_P2I | RKG_DISP_VOP2_VP_DSP_CTRL_FIELD_POL |
           RKG_DISP_VOP2_VP_DSP_CTRL_INTERLACE;
  }
  if (Standby != 0u) {
    Own |= RKG_DISP_VOP2_VP_STANDBY;
  }
  return (Keep & ~RKG_DISP_VOP2_VP_DSP_CTRL_OWN) | Own;
}

// 目标 2（DP）的 DSP_CTRL 整字。与 RkgDispCalcVpDspCtrl 同一套位，两处不同：
//   * OUT_MODE 按 DP 的编码表取：4:2:2 是 S888_DUMMY 12（0xC）、4:2:0 是 YUV420 14（0xE）、4:4:4 与 RGB 是 AAAA
//     15（0xF）；HDMI 的 4:2:2 是 9，所以不能共用那一支 [参考: ext-src/linux-mainline-typec-dp/drivers/gpu/drm/
//     rockchip/dw_dp-rockchip.c:32-68（4:2:0 → OUT_MODE_YUV420、4:2:2 → OUT_MODE_S888_DUMMY、其余 → AAAA）；
//     ext-src/linux-dp-helper-sdp/drivers/gpu/drm/rockchip/rockchip_drm_drv.h（P888 0、S888_DUMMY 12、
//     YUV420 14、AAAA 15）]。
//   * 两位交换只给 4:4:4（主线对 YUV8_1X24/YUV10_1X30 且 OUT_MODE 是 AAAA 时置；RK3588 两个都置）。
// YCbCr 都置 R2Y；抖动位取 RkgDispCalcVpDither（pre_dither_down_en 只在 RGB 8 位）；待机位按 Standby 置或清；其余位取
// Keep [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:314-371、:1820-1856]。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDpVpDspCtrl (uint32_t Encoding, uint32_t Bits, uint32_t Standby, uint32_t Keep)
{
  uint32_t Own;

  if (Encoding == RKG_DISP_WIRE_YUV422) {
    Own = RKG_DISP_VOP2_VP_DSP_CTRL_R2Y | RKG_DISP_VOP2_VP_DSP_CTRL_OUT_DP422;
  } else if (Encoding == RKG_DISP_WIRE_YUV444) {
    Own = RKG_DISP_VOP2_VP_DSP_CTRL_R2Y | RKG_DISP_VOP2_VP_DSP_CTRL_OUT_AAAA | RKG_DISP_VOP2_VP_DSP_CTRL_RB_SWAP |
          RKG_DISP_VOP2_VP_DSP_CTRL_RG_SWAP;
  } else if (Encoding == RKG_DISP_WIRE_YUV420) {
    Own = RKG_DISP_VOP2_VP_DSP_CTRL_R2Y | RKG_DISP_VOP2_VP_DSP_CTRL_OUT_420;
  } else {
    Own = RKG_DISP_VOP2_VP_DSP_CTRL_OUT_AAAA;
  }
  Own |= RkgDispCalcVpDither(Encoding, Bits);
  if (Standby != 0u) {
    Own |= RKG_DISP_VOP2_VP_STANDBY;
  }
  return (Keep & ~RKG_DISP_VOP2_VP_DSP_CTRL_OWN) | Own;
}

// 目标 2 的 DSP_CTRL 以外的三笔写：OVL_CTRL 的本 VP 位（共享寄存器，只动这一位）、DSP_BG（整字）、DSP_CLK_CTRL 的
// core 分频（[1:0]）与 out 分频（[3:2]）。编码为 RGB 时 OVL_CTRL 位与 DSP_BG 写 0，YCbCr 时写 1 与 0x20010200；
// 两个分频都由 RkgDispCalcDpDclk 给出（log2），HDMI 那一支只写 core 分频、值按编码固定，DP 的两个分频随 dclk 变
// [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:1586-1599、:1608-1653；rockchip_drm_vop2.c:1643-1680]。
// 回笔数（固定 3）；Out 为空或容量不足、或两个 log2 超出 [1:0] 时返回 0，一个字都不写。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDpVpWrites (uint32_t Vp, uint32_t Encoding, uint32_t CoreLog, uint32_t OutLog, RKG_DISP_WIN_WRITE *Out,
                       uint32_t Max)
{
  uint32_t Yuv = (Encoding == RKG_DISP_WIRE_RGB) ? 0u : 1u;

  if (Out == NULL || Max < RKG_DISP_YUV_VP_WRITES || (CoreLog & ~RKG_DISP_VOP2_VP_CLK_CTRL_CORE_MASK) != 0u ||
      (OutLog & ~RKG_DISP_VOP2_VP_CLK_CTRL_CORE_MASK) != 0u) {
    return 0u;
  }
  Out[0].Off = RKG_DISP_VOP2_OVL_CTRL;
  Out[0].Mask = RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(Vp);
  Out[0].Val = (Yuv != 0u) ? RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(Vp) : 0u;
  Out[1].Off = RKG_DISP_VOP2_VP_DSP_BG(Vp);
  Out[1].Mask = RKG_DISP_LAYER_ANY;
  Out[1].Val = (Yuv != 0u) ? RKG_DISP_VOP2_VP_DSP_BG_YUV_BLACK : 0u;
  Out[2].Off = RKG_DISP_VOP2_VP_CLK_CTRL(Vp);
  Out[2].Mask = RKG_DISP_VOP2_VP_CLK_CTRL_CORE_MASK | RKG_DISP_VOP2_VP_CLK_CTRL_OUT_MASK;
  Out[2].Val = CoreLog | (OutLog << RKG_DISP_VOP2_VP_CLK_CTRL_OUT_SHIFT);
  return RKG_DISP_YUV_VP_WRITES;
}

// 目标 2 这一次要出的线路编码与位深：系统选中且已生效（SetTimingValid 非 0）时取目标记录里的两项，否则 RGB 8 位
// （旧入口只能出 RGB）。编码值不在四个取值里时按 RGB；位深只有 10 位记 10，其余记 8（本驱动不输出 12 位，DP 控制器
// 的格式表也只有 8 与 10 位）。纯函数，任意 IRQL。
void
RkgDispCalcDpWireWant (uint32_t SetTimingValid, uint32_t Encoding, uint32_t Bits, uint32_t *Enc, uint32_t *BitDepth)
{
  uint32_t E = RKG_DISP_WIRE_RGB;
  uint32_t B = 8u;

  if (SetTimingValid != 0u) {
    if (Encoding == RKG_DISP_WIRE_YUV422 || Encoding == RKG_DISP_WIRE_YUV444 ||
        Encoding == RKG_DISP_WIRE_YUV420) {
      E = Encoding;
    }
    if (Bits == 10u) {
      B = 10u;
    }
  }
  if (Enc != NULL) {
    *Enc = E;
  }
  if (BitDepth != NULL) {
    *BitDepth = B;
  }
}

// 目标 2 的线路记录与这一次要出的编码与位深是否相同：两项都相同才返回 1。换模式比较用它与 RkgDispCalcModeSame 一起判
// （同模式而编码或位深变了也按换模式处理，照 RkgDispModeWireSame 对两个 HDMI 口的口径）[参考:
// ext-src/linux-hdmi-audio/drivers/gpu/drm/display/drm_hdmi_state_helper.c:917-927]。位深 0 按 8 位算。纯函数。
uint32_t
RkgDispCalcDpWireSame (uint32_t WantEnc, uint32_t WantBits, uint32_t NowEnc, uint32_t NowBits)
{
  uint32_t Wb = (WantBits == 0u) ? 8u : WantBits;
  uint32_t Nb = (NowBits == 0u) ? 8u : NowBits;

  return (uint32_t)((WantEnc == NowEnc && Wb == Nb) ? 1u : 0u);
}

// 回笔数（固定 3）；Out 为空或容量不足时返回 0、一个字都不写。
// VP 级 DSP_CTRL 以外的三笔写：OVL_CTRL 的本 VP 位（共享寄存器，只动这一位）、DSP_BG（整字）、DSP_CLK_CTRL 的
// core 分频（只动 [1:0]）。编码为 RGB 时 OVL_CTRL 位与 DSP_BG 写 0、core 分频返回 0x2；4:2:0 的 dclk 是像素时钟的
// 一半，core 分频由 log2(4) = 2 变为 log2(2) = 1，out 分频不动 [参考: ext-src/linux-mainline-vop2/rockchip_vop2_reg.c:
// 1586-1599；rockchip_drm_vop2.c:1643-1680 的背景色]。DSP_CTRL 由 RkgDispCalcVpDspCtrl 整字算。Out 为空或容量不足时
// 返回 0、一个字都不写。
uint32_t
RkgDispCalcYuvVpWrites (uint32_t Vp, uint32_t Encoding, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  uint32_t Yuv = (Encoding == RKG_DISP_WIRE_RGB) ? 0u : 1u;

  if (Out == NULL || Max < RKG_DISP_YUV_VP_WRITES) {
    return 0u;
  }
  Out[0].Off = RKG_DISP_VOP2_OVL_CTRL;
  Out[0].Mask = RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(Vp);
  Out[0].Val = (Yuv != 0u) ? RKG_DISP_VOP2_OVL_CTRL_YUV_BIT(Vp) : 0u;
  Out[1].Off = RKG_DISP_VOP2_VP_DSP_BG(Vp);
  Out[1].Mask = RKG_DISP_LAYER_ANY;
  Out[1].Val = (Yuv != 0u) ? RKG_DISP_VOP2_VP_DSP_BG_YUV_BLACK : 0u;
  Out[2].Off = RKG_DISP_VOP2_VP_CLK_CTRL(Vp);
  Out[2].Mask = RKG_DISP_VOP2_VP_CLK_CTRL_CORE_MASK;
  Out[2].Val = (Encoding == RKG_DISP_WIRE_YUV420) ? RKG_DISP_VOP2_VP_CLK_CTRL_DIV_420
                                                  : RKG_DISP_VOP2_VP_CLK_CTRL_DIV;
  return RKG_DISP_YUV_VP_WRITES;
}

// 一个窗口的转换写：编码非 RGB 时置 R2Y 与 CSC；RGB 时清 R2Y（Cluster 另清 CSC，Esmart 的 CSC 留给窗口写表）。
// 回笔数（固定 1）；Out 为空时返回 0。IsCluster 非 0 表示 Cluster 窗口。
// 一个窗口的转换写。Esmart/Smart 的 CTRL0 是 bit1 R2Y 与 [3:2] CSC；Cluster 的 WIN_CTRL0 是 bit9 R2Y 与
// [11:10] CSC。编码非 RGB 时置 R2Y 与 CSC；RGB 时清 R2Y。Cluster 的窗口写表不访问 CSC，所以 RGB 时也把 CSC
// 清 0 还原；Esmart 的窗口写表本来就写 CSC709L，RGB 时只清 R2Y，免得与它抢同一位。
uint32_t
RkgDispCalcYuvWinWrite (uint32_t IsCluster, uint32_t Encoding, uint32_t Csc, RKG_DISP_WIN_WRITE *Out)
{
  uint32_t R2yMask = (IsCluster != 0u) ? RKG_DISP_CL_CTRL0_R2Y : RKG_DISP_WIN_CTRL0_R2Y;
  uint32_t CscMask = (IsCluster != 0u) ? RKG_DISP_CL_CTRL0_CSC_MASK : RKG_DISP_WIN_CTRL0_CSC_MASK;
  uint32_t Shift = (IsCluster != 0u) ? RKG_DISP_CL_CTRL0_CSC_SHIFT : RKG_DISP_WIN_CTRL0_CSC_SHIFT;

  if (Out == NULL) {
    return 0u;
  }
  Out->Off = 0u;                                     // 调用方填窗口块基址 + 0x00
  if (Encoding == RKG_DISP_WIRE_RGB) {
    Out->Mask = R2yMask | ((IsCluster != 0u) ? CscMask : 0u);
    Out->Val = 0u;
  } else {
    Out->Mask = R2yMask | CscMask;
    Out->Val = R2yMask | ((Csc << Shift) & CscMask);
  }
  return 1u;
}

// 把上面那一笔并进窗口 Window 的整张写表：并在表里这个窗口 CTRL0（Cluster 是 WIN_CTRL0）的最后一笔上，掩码取并集。
// 整张表连转换位一笔定下来，窗口重开时不必记进入前的值。返回 1 = 并入；表里没有这一笔、窗口不在窗口表里或参数为空时返回 0，
// 表不动。纯函数。
uint32_t
RkgDispCalcWinTableYuv (RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window, uint32_t Encoding, uint32_t Csc)
{
  RKG_DISP_LAYER_WIN Win;
  RKG_DISP_WIN_WRITE Y;
  uint32_t           IsCluster;
  uint32_t           I;

  if (W == NULL || RkgDispCalcLayerWindow(Window, &Win) == 0u) {
    return 0u;
  }
  // Cluster 的 WIN_CTRL0 是 bit9 R2Y 与 [11:10] CSC；CLUSTER0 也算（目标 2 的桌面窗口用它）。写成
  // RkgDispCalcWinHasAfbc 的同一组窗口：四个 Cluster 窗口都有 AFBC 解码器。
  IsCluster = RkgDispCalcWinHasAfbc(Window);
  if (RkgDispCalcYuvWinWrite(IsCluster, Encoding, Csc, &Y) == 0u) {
    return 0u;
  }
  for (I = N; I > 0u; I--) {
    RKG_DISP_WIN_WRITE *E = &W[I - 1u];

    if (E->Off != Win.Offset + RKG_DISP_WIN_CTRL0_OFF) {
      continue;
    }
    if (E->Mask != RKG_DISP_LAYER_ANY) {
      E->Mask |= Y.Mask;
    }
    E->Val = (E->Val & ~Y.Mask) | (Y.Val & Y.Mask);
    return 1u;
  }
  return 0u;
}

uint32_t
RkgDispCalcWinTableIds (RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Window, uint32_t Ctrl1)
{
  RKG_DISP_LAYER_WIN Win;
  uint32_t           I;

  if (W == NULL || RkgDispCalcLayerWindow(Window, &Win) == 0u ||
      (Window != RKG_DISP_WIN_ESMART0 && Window != RKG_DISP_WIN_ESMART1 && Window != RKG_DISP_WIN_ESMART2 &&
       Window != RKG_DISP_WIN_ESMART3)) {
    return 0u;
  }
  for (I = 0u; I < N; I++) {
    if (W[I].Off != Win.Offset + RKG_DISP_WIN_CTRL1_OFF) {
      continue;
    }
    if (W[I].Mask != RKG_DISP_LAYER_ANY) {
      W[I].Mask |= RKG_DISP_WIN_CTRL1_ID_MASK;
    }
    W[I].Val = (W[I].Val & ~RKG_DISP_WIN_CTRL1_ID_MASK) | (Ctrl1 & RKG_DISP_WIN_CTRL1_ID_MASK);
    return 1u;
  }
  return 0u;
}

// 编码的固定英文名（rgb、yuv422、yuv444、yuv420），不认识的值返回 "unknown"。
// 编码的固定英文名（日志与诊断用，程序输出用英文）。不认识的值返回 "unknown"。
const char *
RkgDispCalcYuvName (uint32_t Encoding)
{
  switch (Encoding) {
    case RKG_DISP_WIRE_RGB:
      return "rgb";
    case RKG_DISP_WIRE_YUV422:
      return "yuv422";
    case RKG_DISP_WIRE_YUV444:
      return "yuv444";
    case RKG_DISP_WIRE_YUV420:
      return "yuv420";
    default:
      return "unknown";
  }
}

// 把一次提交的路径写成记录：Rec[目标] 填六项，回目标位图。Count 条（至多 RKG_DISP_TGT_COUNT），Rec 有 Max 项、
// 下标是目标号。目标号不小于 RKG_DISP_TGT_COUNT 或 Max、同一目标两条、In 或 Rec 为空时返回 0，一个字都不写（先核对
// 全部路径，再写）。时序提交入口在提交本体之前调它，本体的 RkgDispCommitPendingApply 再写进 Tgt[]。纯函数，任意 IRQL。
uint32_t
RkgDispCalcSetTimingRecord (const RKG_DISP_SET_TIMING_REC_IN *In, uint32_t Count, RKG_DISP_SET_TIMING_REC *Rec,
                            uint32_t Max)
{
  uint32_t Mask = 0u;
  uint32_t i;

  if (Count > RKG_DISP_TGT_COUNT || (Count != 0u && In == NULL) || Rec == NULL) {
    return 0u;
  }
  for (i = 0u; i < Count; i++) {
    uint32_t T = In[i].Target;

    if (T >= RKG_DISP_TGT_COUNT || T >= Max || (Mask & (1u << T)) != 0u) {
      return 0u;
    }
    Mask |= 1u << T;
  }
  for (i = 0u; i < Count; i++) {
    uint32_t T = In[i].Target;

    Rec[T].Valid = In[i].Valid;
    Rec[T].Update = In[i].Update;
    Rec[T].Active = In[i].Active;
    Rec[T].Encoding = In[i].Encoding;
    Rec[T].Bits = In[i].Bits;
    Rec[T].ColorSpace = In[i].ColorSpace;
  }
  return Mask;
}

// ---- 显示能力扩展结构的 HDR 两位 ------------------------------------------------------------------------------------
// 按编译级别与开关算扩展结构要报的位（纯函数，任意 IRQL）。DdiLevel 是 RKG_DDI_LEVEL 的数值（27、29、30……；
// 2.6 已不在支持的五档里，单测按 26 输入一遍）：开关不为 1 时一位都不报；2.5 及以上的档报 ARGB10，
// 2.7 及以上的档另报元数据。定义在 dispout_calc.c；调用方是 qai.c 的类型 16 与 dispout_core.c 的启动日志。
// DXGK_DISPLAY_DRIVERCAPS_EXTENSION 的位值：HdrARGB10ScanoutSupport = 0x08（2.5 段）、Hdr10MetadataSupport = 0x10
// （2.7 段）[SDK: d3dkmddi.h DXGK_DISPLAY_DRIVERCAPS_EXTENSION]。开关不为 1 时一位都不报；级别决定哪几位在头文件里有自己的名字：
// 2.6 只有 ARGB10 一位，2.7 起两位都有。本驱动现在的编译级别只有 27、29、30、31、32，26 只给单测输入。
// 纯函数：不读写状态，任意 IRQL。
uint32_t
RkgDispCalcHdrCaps (uint32_t DdiLevel, uint32_t HdrCaps)
{
  uint32_t Bits = 0u;

  if (HdrCaps != 1u) {
    return 0u;
  }
  if (DdiLevel >= 25u) {
    Bits |= 0x00000008u;               // HdrARGB10ScanoutSupport
  }
  if (DdiLevel >= 27u) {
    Bits |= 0x00000010u;               // Hdr10MetadataSupport
  }
  return Bits;
}

// 开关 HdrCaps 的有效值（纯函数，任意 IRQL）。HdrCaps 是注册表的原值（没写时是缺省值），GpuDisplay 与
// SetTimingsHooked 非 0 分别表示显示 DDI 与 DxgkDdiSetTimingsFromVidPn 挂着。开关不为 1 时回原值；为 1 时两项都
// 挂着才返回 1，否则返回 0。*Why（可为空）给出 RKG_DISP_HDR_EFF_*（dispout_regs.h）。定义在 dispout_calc.c；调用方是
// dispout_core.c 的 RkgDispCreate。
// 开关 HdrCaps 的有效值。HdrCaps 是注册表的原值（没写时是缺省值 RKG_DISP_DEF_HDR_CAPS）；GpuDisplay 非 0 = 显示
// DDI 挂着；SetTimingsHooked 非 0 = DxgkDdiSetTimingsFromVidPn 挂着（RkgDispCalcSetTimingHook 的结果）。
//   * 开关不为 1：回原值。各处判定都只认 1，0、2 与其它值一样是"HDR 各项都不做"，原值留给日志。
//   * 开关为 1 而 GpuDisplay 为 0：返回 0。显示 DDI 没挂，没有路径会用到 HDR。
//   * 开关为 1 而新入口没挂：返回 0。系统只经 DxgkDdiSetTimingsFromVidPn 下发 G2084_P2020 的输出色彩空间；没挂时
//     仍报 HDR 能力，系统会显示一个打不开的 HDR 开关。
//   * 其余：返回 1。
// *Why（可为空）给出 RKG_DISP_HDR_EFF_*（dispout_regs.h），启动日志按它写原因。纯函数：不读写状态，任意 IRQL。
uint32_t
RkgDispCalcHdrCapsEffective (uint32_t HdrCaps, uint32_t GpuDisplay, uint32_t SetTimingsHooked, uint32_t *Why)
{
  uint32_t Reason = RKG_DISP_HDR_EFF_ON;
  uint32_t Value = 1u;

  if (HdrCaps != 1u) {
    Reason = RKG_DISP_HDR_EFF_SWITCH;
    Value = HdrCaps;
  } else if (GpuDisplay == 0u) {
    Reason = RKG_DISP_HDR_EFF_NO_DISPLAY;
    Value = 0u;
  } else if (SetTimingsHooked == 0u) {
    Reason = RKG_DISP_HDR_EFF_NO_SET_TIMINGS;
    Value = 0u;
  }
  if (Why != NULL) {
    *Why = Reason;
  }
  return Value;
}

// ---- UpdateMonitorLinkInfo 报的 MonitorLinkInfo 能力位 --------------------------------------------------------------
// 按目标的 EDID 解析结果算要报的链路能力位（纯函数，任意 IRQL）：色度块声明 BT.2020（字节 1 的
// [7:5] 任一）或 xvYCC（字节 1 的 [1:0] 任一）报位 1；HDR 静态元数据块存在且声明 ST2084 或 HDR 一档
// 的传统 gamma（字节 1 的 bit2/bit1）报位 2；都没有返回 0。Info 为空（没有 EDID）返回 0。
// VariableRefresh 非 0 时报位 11（VariableRefresh，0x800）：这一位不来自 EDID，由调用方按本目标的链路
// 能力（RkgVrrCalcCaps 的 Capable）传入，且与 Info 无关；传 0 时结果与没有这一位时相同。
// DitheringSupport 不在本函数范围（归抖动判定）。定义在 dispout_calc.c；调用方是
// dispout_vidpn.c 的 RkgDispUpdateMonitorLinkInfo（开关 HdrCaps = 1 时才用位 1、位 2）。
// DXGK_MONITORLINKINFO_CAPABILITIES 的位 1（WideColorSpace，0x2）、位 2（HighColorSpace，0x4）与
// 位 11（VariableRefresh，0x800）[SDK: d3dkmdt.h DXGK_MONITORLINKINFO_CAPABILITIES]。系统的判定链
// （docs/external/dxgkrnl/advanced-color.md）以位 2 为 HDR 的驱动侧门槛、位 1 为广色域的驱动侧门槛，
// 再与系统自解显示器描述符的声明相与；EDID 侧的声明就来自
// CTA 的色度数据块与 HDR 静态元数据块（字段与字节位见 dispout_edid.h 的 RKG_DISP_EDID_INFO）：
//   * 位 1：色度块声明 BT.2020（字节 1 的 [7:5] BT2020cYCC/YCC/RGB 任一）或 xvYCC（字节 1 的 [1:0]
//     xvYCC601/709 任一）；
//   * 位 2：HDR 静态元数据块存在且声明 SMPTE ST2084 或 HDR 一档的传统 gamma（字节 1 的 bit2/bit1）。
// 两个条件都不成立返回 0；Info 为空（没有 EDID，字段全 0）同样返回 0。DitheringSupport 不在本函数范围：
// 抖动声明按实际做了的报（dispout_vidpn.c 现状不变）。纯函数：不读写状态，任意 IRQL。
uint32_t
RkgDispCalcMonitorLinkCaps (const RKG_DISP_EDID_INFO *Info, uint32_t VariableRefresh)
{
  uint32_t Caps = 0u;

  if (VariableRefresh != 0u) {
    Caps |= 0x00000800u;               // Capabilities 位 11：VariableRefresh（dispout.h 的 RKG_DISP_MLINK_CAP_VARIABLE_REFRESH）
  }
  if (Info == NULL) {
    return Caps;
  }
  if ((Info->CtaBt2020 != 0u) || (Info->CtaXvYcc != 0u)) {
    Caps |= 0x00000002u;               // Capabilities 位 1：WideColorSpace（dispout.h 的 RKG_DISP_MLINK_CAP_WIDE_COLOR）
  }
  if ((Info->HasCtaHdrStatic != 0u) &&
      ((Info->CtaHdrSt2084 != 0u) || (Info->CtaHdrGamma != 0u))) {
    Caps |= 0x00000004u;               // Capabilities 位 2：HighColorSpace（RKG_DISP_MLINK_CAP_HIGH_COLOR）
  }
  if (Info->Stereo3d != 0u) {
    Caps |= 0x00000001u;               // Capabilities 位 0：Stereo
  }
  return Caps;
}

// ---- 立体源模式与目标模式的配对 -----------------------------------------------------------------------------------
// 帧封装不缩放：立体源的宽高必须等于目标模式的有效宽高；目标模式还要是逐行且带帧封装能力。普通 GRAPHICS
// 源不受这组立体约束，仍走路径缩放原有的判定；STEREO_ADVANCED_SCAN、TEXT 与 UNINITIALIZED 不是本驱动
// 接受的提交类型。输入类型取 D3DKMDT_VIDPN_SOURCE_MODE_TYPE 的数值，纯函数用 dispout_calc.h 的镜像常量。
uint32_t
RkgDispCalcS3dPair (uint32_t SrcType, uint32_t SrcW, uint32_t SrcH, uint32_t TgtW, uint32_t TgtH,
                    uint32_t TgtFp3d, uint32_t TgtInterlaced)
{
  if (SrcType == RKG_DISP_RMT_GRAPHICS) {
    return RKG_DISP_S3D_PAIR_OK;
  }
  if (SrcType != RKG_DISP_RMT_GRAPHICS_STEREO) {
    return RKG_DISP_S3D_PAIR_TYPE;
  }
  if (TgtFp3d == 0u) {
    return RKG_DISP_S3D_PAIR_TARGET_NOT_FP;
  }
  if (TgtInterlaced != 0u) {
    return RKG_DISP_S3D_PAIR_INTERLACED;
  }
  if (SrcW == 0u || SrcH == 0u || SrcW != TgtW || SrcH != TgtH) {
    return RKG_DISP_S3D_PAIR_SIZE;
  }
  return RKG_DISP_S3D_PAIR_OK;
}

// 一条 VidPN 路径的立体配对门禁：源还没 pin 时是正常候选状态，立体门禁不介入；源已 pin 时普通 GRAPHICS 不受
// 约束，GRAPHICS_STEREO 先核目标是不是 HDMI，DP 目标即使还没 pin 目标模式也没有帧封装输出路径，立即回
// TARGET_NOT_FP。HDMI 目标还没 pin 时按候选拓扑放行，pin 后目标模式属性由调用方从报告过的 EDID 模式给出
// （对不上报告模式时传 Fp3d = 0，结果就是没有帧封装能力）。
uint32_t
RkgDispCalcS3dPairPath (uint32_t TgtIsHdmi, uint32_t SrcPinned, uint32_t SrcType, uint32_t TgtPinned, uint32_t SrcW,
                        uint32_t SrcH, uint32_t TgtW, uint32_t TgtH, uint32_t TgtFp3d, uint32_t TgtInterlaced)
{
  if (SrcPinned == 0u) {
    return RKG_DISP_S3D_PAIR_OK;
  }
  if (SrcType != RKG_DISP_RMT_GRAPHICS_STEREO) {
    return (SrcType == RKG_DISP_RMT_GRAPHICS) ? RKG_DISP_S3D_PAIR_OK : RKG_DISP_S3D_PAIR_TYPE;
  }
  if (TgtIsHdmi == 0u) {
    return RKG_DISP_S3D_PAIR_TARGET_NOT_FP;
  }
  if (TgtPinned == 0u) {
    return RKG_DISP_S3D_PAIR_OK;
  }
  return RkgDispCalcS3dPair(SrcType, SrcW, SrcH, TgtW, TgtH, TgtFp3d, TgtInterlaced);
}

// 能不能创建并交给系统一份新的目标模式集：空集不能 Assign（参数验证后的失败由系统释放该集合），所以条数为 0
// 时枚举必须保留原目标模式集或在创建对象前返回，不能先创建空集再交给系统。
uint32_t
RkgDispCalcTargetModeSetCreate (uint32_t ModeCount)
{
  return (ModeCount != 0u) ? 1u : 0u;
}

// 配对结论的英文短名（日志与主机单测用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcS3dPairName (uint32_t Result)
{
  switch (Result) {
    case RKG_DISP_S3D_PAIR_OK:
      return "ok";
    case RKG_DISP_S3D_PAIR_TYPE:
      return "unsupported source mode type";
    case RKG_DISP_S3D_PAIR_TARGET_NOT_FP:
      return "target mode has no frame packing capability";
    case RKG_DISP_S3D_PAIR_INTERLACED:
      return "target mode is interlaced";
    case RKG_DISP_S3D_PAIR_SIZE:
      return "stereo source size differs from the target active size";
    default:
      return "unknown";
  }
}

// 源模式类型的英文短名（拒绝日志用）。数值之外的取值返回 "unknown"。
const char *
RkgDispCalcS3dSourceTypeName (uint32_t SrcType)
{
  switch (SrcType) {
    case RKG_DISP_RMT_UNINITIALIZED:
      return "uninitialized";
    case RKG_DISP_RMT_GRAPHICS:
      return "graphics";
    case RKG_DISP_RMT_TEXT:
      return "text";
    case RKG_DISP_RMT_GRAPHICS_STEREO:
      return "graphics stereo";
    case RKG_DISP_RMT_GRAPHICS_STEREO_ADVANCED:
      return "graphics stereo advanced scan";
    default:
      return "unknown";
  }
}

// 提交接受的源模式类型：普通图形与帧封装立体图形。其它类型一律不由提交路径收下。
uint32_t
RkgDispCalcCommitSourceTypeOk (uint32_t SrcType)
{
  return (SrcType == RKG_DISP_RMT_GRAPHICS || SrcType == RKG_DISP_RMT_GRAPHICS_STEREO) ? 1u : 0u;
}

// ---- 打开 HDR 时的源模式像素格式 -----------------------------------------------------------------------------------
// 系统打开 HDR 时，最佳模式逻辑按输出色彩空间定一种 HDR 主表面像素格式，再拿它核对源模式的像素格式（dxgkrnl 的
// BmlPixelFormatMatchHdrPixelFormat：FP16 一档只认 113，10 位一档只认 31 或 35）。本驱动只声明 10 位 ARGB 扫描，
// 源模式集只有 21 时没有对得上的源模式，系统就保持 SDR：不调时序提交、不下发 G2084_P2020。所以 HDR 能用的目标
// 另报一份同尺寸、同行距的 31 源模式。
// 报 31 而不是 35：DXGI 的 R10G10B10A2_UNORM 在内核里就是 31，dwm 的 10 位主表面、扫描路径的 10 位 AFBC 表都按 31。
#define RKG_DISP_HDR_SRC_FMT_A2B10G10R10  31u   // D3DDDIFMT_A2B10G10R10（dispout.h 的 RKG_DISP_FMT_A2B10G10R10）
#define RKG_DISP_HDR_SRC_LINK_HIGH_COLOR  0x00000004u   // Capabilities 位 2：HighColorSpace

// 这条路径走不走 HDR 源模式，三个条件按顺序判，返回 RKG_DISP_HDR_SRC_*：开关 HdrCaps 恰为 1（口径同
// RkgDispCalcHdrCaps）、SetTimings 非 0（走 CommitVidPn 时驱动收不到 G2084_P2020，报了 10 位源模式系统也只会扫
// 一张没有 HDR 信令的 ST2084 画面）、这条路径的目标报了位 2。路径级与逐条模式的两个判定都从这里取，条件只写一份。
static uint32_t
RkgDispCalcHdrSourcePathWhy (uint32_t HdrCaps, uint32_t SetTimings, uint32_t LinkCaps)
{
  if (HdrCaps != 1u) {
    return RKG_DISP_HDR_SRC_SWITCH;
  }
  if (SetTimings == 0u) {
    return RKG_DISP_HDR_SRC_SET_TIMINGS;
  }
  if ((LinkCaps & RKG_DISP_HDR_SRC_LINK_HIGH_COLOR) == 0u) {
    return RKG_DISP_HDR_SRC_LINK;
  }
  return RKG_DISP_HDR_SRC_OK;
}

// 一条路径的源模式集要另报的 HDR 源模式格式（纯函数，任意 IRQL）：开关 HdrCaps 恰为 1、开关 SetTimings 非 0（驱动
// 才收得到 G2084_P2020）且这条路径的目标报了链路能力位 2（HighColorSpace）时返回 31，否则返回 0（只报 8 位格式）。
// LinkCaps 取 RkgDispCalcMonitorLinkCaps 的结果（目标 0 归固件时按 0）。定义在 dispout_calc.c。
// 三个条件都成立时返回 31；否则返回 0。
uint32_t
RkgDispCalcHdrSourceFormat (uint32_t HdrCaps, uint32_t SetTimings, uint32_t LinkCaps)
{
  return (RkgDispCalcHdrSourcePathWhy(HdrCaps, SetTimings, LinkCaps) == RKG_DISP_HDR_SRC_OK)
             ? RKG_DISP_HDR_SRC_FMT_A2B10G10R10
             : 0u;
}

// 一条源模式另报的 HDR 源模式格式（纯函数，任意 IRQL）：返回 31 或 0，*Why（可为空）给出 RKG_DISP_HDR_SRC_*
// （dispout_regs.h）。在上一个函数的三个条件之外再判两条硬件条件：这个口的桌面窗口 DeskWindow（RKG_DISP_WIN_*，取
// DeskWin[口]）是 Cluster 窗口（10 位 RGB 只能经 Cluster 的 AFBC 解码器扫）；模式的宽高不为 0、不超过窗口的源尺寸
// 上限 RKG_DISP_HDR_SRC_MAX_W × RKG_DISP_HDR_SRC_MAX_H。没有别的按尺寸或刷新率的限制，3840×2160 与 1920×1080
// 同样报。源模式枚举对每条模式调一次；因后两条被排除的模式由枚举写原因行。定义在 dispout_calc.c。
// 一条源模式另报的 HDR 源模式格式：返回 31 或 0，*Why（可为空）给出 RKG_DISP_HDR_SRC_*。源模式枚举对每条模式调一次。
// 在路径的三个条件之外再判两条硬件条件，判据与扫描路径相同，报出去的 10 位源模式一定扫得出来：
//   * 这个口的桌面窗口（DeskWindow，RKG_DISP_WIN_*）要能扫 10 位（RkgDispCalcWinHasAfbc：四个 Cluster 窗口
//     CLUSTER0～3 均有 AFBC 解码器，其中 CLUSTER0 是目标 2 的桌面窗口；未知时调用方传 0xFFFFFFFF 哨兵，不能传 0）。
//     桌面在 Esmart 窗口上时 dwm 的 10 位 AFBC 主表面每帧都被翻页核对降级，画面停在上一帧；不报 10 位源模式时系统保持
//     SDR，桌面不受影响。
//   * 模式的宽高不为 0、不超过窗口的源尺寸上限（RKG_DISP_HDR_SRC_MAX_W × RKG_DISP_HDR_SRC_MAX_H）。
// 除此之外没有按尺寸或刷新率的限制：10 位与 8 位的 AFBC 主表面都是每像素 32 位，走同一张 Cluster 写表，只有格式码
// 不同；Cluster 的行缓冲在输入宽 2048～4096 时按半行模式工作，3840×2160 在范围内
// [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:503-511]。线路位深与源模式无关：码率容不下 10 位的目标
// 模式（3840×2160@60）走 8 位线路加抖动。
uint32_t
RkgDispCalcHdrSourceModeFormat (uint32_t HdrCaps, uint32_t SetTimings, uint32_t LinkCaps, uint32_t DeskWindow,
                                uint32_t Width, uint32_t Height, uint32_t *Why)
{
  uint32_t Reason = RkgDispCalcHdrSourcePathWhy(HdrCaps, SetTimings, LinkCaps);

  if (Reason == RKG_DISP_HDR_SRC_OK && RkgDispCalcWinHasAfbc(DeskWindow) == 0u) {
    Reason = RKG_DISP_HDR_SRC_WINDOW;
  }
  if (Reason == RKG_DISP_HDR_SRC_OK &&
      (Width == 0u || Height == 0u || Width > RKG_DISP_HDR_SRC_MAX_W || Height > RKG_DISP_HDR_SRC_MAX_H)) {
    Reason = RKG_DISP_HDR_SRC_SIZE;
  }
  if (Why != NULL) {
    *Why = Reason;
  }
  return (Reason == RKG_DISP_HDR_SRC_OK) ? RKG_DISP_HDR_SRC_FMT_A2B10G10R10 : 0u;
}

// RKG_DISP_HDR_SRC_* 的固定英文说明（日志用）；不认识的值返回 "unknown"。定义在 dispout_calc.c。
// 原因码的固定英文说明（日志用）。不认识的值返回 "unknown"。
const char *
RkgDispCalcHdrSourceWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_HDR_SRC_OK:
      return "reported";
    case RKG_DISP_HDR_SRC_SWITCH:
      return "HdrCaps is not 1";
    case RKG_DISP_HDR_SRC_SET_TIMINGS:
      return "SetTimings is 0";
    case RKG_DISP_HDR_SRC_LINK:
      return "the target does not report HighColorSpace";
    case RKG_DISP_HDR_SRC_WINDOW:
      return "the desktop window is not a cluster window, only a cluster window scans 10-bit afbc";
    case RKG_DISP_HDR_SRC_SIZE:
      return "the size is empty or above the window source limit";
    default:
      return "unknown";
  }
}

// 提交时 pinned 源模式的像素格式收不收（纯函数）：21、22 恒收；31 只在 HdrCaps 恰为 1 且 SetTimings 非 0 时收（与
// 上一个函数报不报它同一组开关）；其余返回 0。定义在 dispout_calc.c；调用方是 dispout_vidpn.c 的源模式校验。
// 提交时收不收这种源模式像素格式：21、22 恒收；31 只在报它的那组开关下收（目标的链路能力位提交时不再核，
// 系统只会 pin 驱动报过的源模式）；其余格式不收（扫描路径按每像素 32 位算行距，其它格式算不对）。
uint32_t
RkgDispCalcCommitSourceFormatOk (uint32_t PixelFormat, uint32_t HdrCaps, uint32_t SetTimings)
{
  if (PixelFormat == RKG_DISP_FMT_A8R8G8B8 || PixelFormat == RKG_DISP_FMT_X8R8G8B8) {
    return 1u;
  }
  if (PixelFormat == RKG_DISP_HDR_SRC_FMT_A2B10G10R10 && HdrCaps == 1u && SetTimings != 0u) {
    return 1u;
  }
  return 0u;
}

// 提交记录（Src[].Mode.Format）里的扫描格式（纯函数）：31 记成 21（A8R8G8B8），其余原样。提交模式在扫描路径上只给
// 几何与行距（两种格式都是每像素 32 位），像素格式取每帧分配记录（10 位 AFBC 主表面按分配格式 31 配窗口），所以 10 位
// 源模式按 8 位记，翻页核对、蓝屏画面与绑定沿用 8 位源模式的路径。定义在 dispout_calc.c。
// 提交记录里的格式：31 记成 21，其余原样。提交模式在扫描路径上只给几何与行距（31 与 21 都是每像素 32 位），
// 像素格式取每帧的分配记录：10 位 AFBC 主表面按分配格式配 Cluster 的 10 位表，线性 31 按"扫不了"降级
// （RkgDispCalcDirectFlipAlloc）。记成 21 之后翻页核对、蓝屏画面与绑定都走 8 位源模式已有的路径。
uint32_t
RkgDispCalcCommitScanFormat (uint32_t PixelFormat)
{
  return (PixelFormat == RKG_DISP_HDR_SRC_FMT_A2B10G10R10) ? RKG_DISP_FMT_A8R8G8B8 : PixelFormat;
}

// ---- 模式行为请求（DxgkDdiControlModeBehavior）的应答判定 -----------------------------------------------------------
// 系统在适配器启动与翻页历史回调请求"枚举与设置模式时"的两个行为（DXGK_MODE_BEHAVIOR_FLAGS，接口版本属于
// WDDM 2.1 的块）：位 0 PrioritizeHDR、位 1 ColorimetricControl、[31:2] 保留。按本驱动已有的开关与挂接情况
// 如实回答：
//   * PrioritizeHDR：显示上下文在（GpuDisplay 非 0）且开关 HdrCaps 恰为 1 时满足——这一档下 HDR 能用的目标
//     另报格式 31 的源模式（RkgDispCalcHdrSourceFormat）、查询类型 16 报 0x18，枚举与提交两侧都已按这一档工作；开关不为 1 或显示上下文不在时 HDR 路径整条关着，报不满足。
//   * ColorimetricControl：恒不满足——系统下发校准色度的 DxgkDdiSetTargetAdjustedColorimetry 没挂，本驱动
//     没有按外部色度调输出的通路，报满足等于声明一件做不到的事。
// 没请求的位与保留位两个结果都写 0。原因码进 *WhyHdr（位 0 被请求时有效）与 *WhyColor（位 1 被请求时有效），
// 固定英文名由 RkgDispCalcModeBehaviorWhyName 给出。原因码 RKG_DISP_BEHAVIOR_WHY_* 在 dispout_calc.h。
// 纯函数，任意 IRQL。

// 两位的应答（纯函数，任意 IRQL）：PrioritizeHDR 在 GpuDisplay 非 0 且 HdrCaps 恰为 1 时满足，其余不满足；
// ColorimetricControl 恒不满足（系统下发校准色度的 DxgkDdiSetTargetAdjustedColorimetry 没挂）。没请求的位与
// 保留位两个结果都写 0。Satisfied 与 NotSatisfied 必须非空；两个原因指针可空。
void
RkgDispCalcModeBehaviorAnswer (uint32_t Request, uint32_t GpuDisplay, uint32_t HdrCaps,
                               uint32_t *Satisfied, uint32_t *NotSatisfied, uint32_t *WhyHdr, uint32_t *WhyColor)
{
  uint32_t Sat = 0u;
  uint32_t Not = 0u;
  uint32_t WhyH = RKG_DISP_BEHAVIOR_WHY_HDR_CAPS;
  uint32_t WhyC = RKG_DISP_BEHAVIOR_WHY_COLOR_NO_DDI;

  if ((Request & 0x1u) != 0u) {
    if (GpuDisplay == 0u) {
      WhyH = RKG_DISP_BEHAVIOR_WHY_HDR_DISPLAY;
      Not |= 0x1u;
    } else if (HdrCaps == 1u) {
      WhyH = RKG_DISP_BEHAVIOR_WHY_HDR_ON;
      Sat |= 0x1u;
    } else {
      WhyH = RKG_DISP_BEHAVIOR_WHY_HDR_CAPS;
      Not |= 0x1u;
    }
  }
  if ((Request & 0x2u) != 0u) {
    WhyC = RKG_DISP_BEHAVIOR_WHY_COLOR_NO_DDI;
    Not |= 0x2u;
  }
  *Satisfied = Sat;
  *NotSatisfied = Not;
  if (WhyHdr != NULL) {
    *WhyHdr = WhyH;
  }
  if (WhyColor != NULL) {
    *WhyColor = WhyC;
  }
}

// 原因码 → 固定英文名（日志用，不分配内存）。定义在 dispout_calc.c。
// 原因码 → 固定英文名（日志用）。请求里没有的位不进日志，由调用方写 "not requested"。
const char *
RkgDispCalcModeBehaviorWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_BEHAVIOR_WHY_HDR_ON:       return "hdr mode set rules are on (wire format 4, fmt 31 source modes)";
    case RKG_DISP_BEHAVIOR_WHY_HDR_CAPS:     return "hdr mode set rules are off (HdrCaps is not 1)";
    case RKG_DISP_BEHAVIOR_WHY_HDR_DISPLAY:  return "the display context is absent (GpuDisplay 0)";
    case RKG_DISP_BEHAVIOR_WHY_COLOR_NO_DDI: return "DxgkDdiSetTargetAdjustedColorimetry is not registered";
    default:                                 return "unknown";
  }
}

// ---- 休眠恢复时第一个口的扫描地址：读回值与目标是否一致（RkgDispCalcResumeClass 用；单测 D127、D50）----
// 恢复的判定要回答一个问题：这一口现在扫的是不是目标地址。判据只有扫描寄存器的读回值：软件记录的主表面地址只决定
// 目标是谁，不代表硬件现在的状态——固件可以把这一口改回自己的帧缓冲，而软件记录仍是桌面最后一次提交的地址。

// ResumeScanState：读回值属于哪一格。先比目标再比固件帧缓冲（目标本身可能就是固件帧缓冲）；FwScanPa 为 0 时不认
// 固件帧缓冲这一格。纯函数，不读寄存器、不访问状态，任意 IRQL 可调。
// 先比目标再比固件帧缓冲：目标本身可能就是固件帧缓冲（还没有主表面时），那一格算"已在扫目标"。FwScanPa 为 0（接管时
// 没读到）时不认固件帧缓冲这一格。
uint32_t
RkgDispCalcResumeScanState (uint64_t ScanPa, uint64_t TargetPa, uint64_t FwScanPa)
{
  if (ScanPa == TargetPa) {
    return RKG_DISP_RESUME_SCAN_TARGET;
  }
  if (FwScanPa != 0u && ScanPa == FwScanPa) {
    return RKG_DISP_RESUME_SCAN_FWFB;
  }
  if (ScanPa == 0u) {
    return RKG_DISP_RESUME_SCAN_ZERO;
  }
  return RKG_DISP_RESUME_SCAN_OTHER;
}

// ResumeScanName：读回状态的英文名（进日志，写读回值是什么）。
// 读回状态的英文名（进日志，写的是读回值是什么，不是该怎么做）。
const char *
RkgDispCalcResumeScanName (uint32_t State)
{
  switch (State) {
    case RKG_DISP_RESUME_SCAN_TARGET:
      return "already scanning the target";
    case RKG_DISP_RESUME_SCAN_FWFB:
      return "the readback is the firmware framebuffer";
    case RKG_DISP_RESUME_SCAN_ZERO:
      return "the readback is 0";
    case RKG_DISP_RESUME_SCAN_OTHER:
      return "the readback is another address";
    default:
      return "unknown";
  }
}

// ---- 显示器电源：子设备电源请求的处置（dispout_child.c 的 RkgDispChildPower）-----------------------------------------
// 取值在 dispout_regs.h（RKG_DISP_CHILD_PWR_*、RKG_DISP_P0RETRY_*、RKG_DISP_COLOR_PORT_*、RKG_DISP_PWRON_COLOR_*），
// 实现在 dispout_calc.c。五个都是纯函数，不读寄存器、不访问状态，任意 IRQL 可调。
// ChildPowerAction：子设备电源请求只记录、做硬件动作，还是凭恢复接管留下的待重试重做一次唤醒。
// Gate 是这个口的门槛：第二个口恒为 1，第一个口取 RkgDispCalcPowerPort0Gate。门槛为 1 时关停与唤醒都做硬件动作。
// 门槛为 0 时只记录，只有一种例外：恢复接管重做这一口失败、把它记成关着等重试（ResumeRetry 非 0），而这一次是 D0。
// 这时重做唤醒步骤，否则这一口停在"关着"的记录上：翻页、换模式与光标都只记不写，没有别的路径把它带回来。
// 门槛为 0 的 D3 不受待重试影响，仍只记录。取值 RKG_DISP_CHILD_PWR_* 在 dispout_regs.h。
uint32_t
RkgDispCalcChildPowerAction (uint32_t On, uint32_t Gate, uint32_t ResumeRetry)
{
  if (Gate != 0u) {
    return RKG_DISP_CHILD_PWR_HW;
  }
  if (On != 0u && ResumeRetry != 0u) {
    return RKG_DISP_CHILD_PWR_RESUME_RETRY;
  }
  return RKG_DISP_CHILD_PWR_RECORD;
}

// ---- 10 秒重写回线程：第一个口有没有出帧（dispout_mode.c 的 RkgDispModePort0RetryThread）---------------------------
// Port0RetryFirst：10 秒重写回线程按垂直同步计数的增量与中断使能镜像判在出帧、没有出帧，或要改看 INT_RAW。
// Port0RetryProbe：清 INT_RAW 的 FS_FIELD、等过观察窗口之后，按计数增量与 INT_RAW 的读回判在出帧或没有出帧。
// 第一步只看垂直同步计数与中断使能镜像。计数涨了就是在出帧。计数没涨时分两种：镜像里有 FS_FIELD（中断开着）说明
// 确实没有帧开始；镜像里没有（系统关着 CRTC_VSYNC，VP2 的 FS_FIELD 被屏蔽）时中断服务例程不会运行，计数不涨
// 不能说明没有出帧，要改看 INT_RAW。
uint32_t
RkgDispCalcPort0RetryFirst (uint64_t VsyncDelta, uint32_t IrqEnable)
{
  if (VsyncDelta != 0u) {
    return RKG_DISP_P0RETRY_ALIVE_VSYNC;
  }
  if ((IrqEnable & RKG_DISP_VOP2_INT_FS_FIELD) == 0u) {
    return RKG_DISP_P0RETRY_PROBE;
  }
  return RKG_DISP_P0RETRY_DEAD;
}

// 第二步：清掉 VP2 INT_RAW 的 FS_FIELD、等过观察窗口之后的判定。VsyncDelta 是整段时间（含观察窗口）的计数增量：
// 观察期间系统打开了 CRTC_VSYNC 时，中断服务例程会清 INT_RAW 并累加计数，所以计数先看。IntRaw 是窗口末尾读到的
// VP2 INT_RAW 整字，只看 FS_FIELD 一位，其它位（行标志、欠载等）不算出帧的证据。
uint32_t
RkgDispCalcPort0RetryProbe (uint64_t VsyncDelta, uint32_t IntRaw)
{
  if (VsyncDelta != 0u) {
    return RKG_DISP_P0RETRY_ALIVE_VSYNC;
  }
  if ((IntRaw & RKG_DISP_VOP2_INT_FS_FIELD) != 0u) {
    return RKG_DISP_P0RETRY_ALIVE_RAW;
  }
  return RKG_DISP_P0RETRY_DEAD;
}

// ---- 颜色表：系统送来 Gamma 表或 3D 表时这个口的状态（dispout_color.c、dispout_ctm.c）-------------------------------
// ColorPortState：系统送来颜色表时这个口在出帧、在待机，还是显示器电源关着而没有像素时钟。
// Standby 是本口 DSP_CTRL 的待机位，PowerOff 是 PortPowerOff[口]。待机优先：第二个口关停时 VP1 已进待机，沿用
// 待机的既有处置。只有"显示器电源关着而 VP 不在待机"才是没有像素时钟的那一种，即随显示器关停的第一个口。
uint32_t
RkgDispCalcColorPortState (uint32_t Standby, uint32_t PowerOff)
{
  if (Standby != 0u) {
    return RKG_DISP_COLOR_PORT_STANDBY;
  }
  if (PowerOff != 0u) {
    return RKG_DISP_COLOR_PORT_NO_CLOCK;
  }
  return RKG_DISP_COLOR_PORT_LIVE;
}

// ---- 显示器电源恢复的末尾还要补做哪几样颜色表（dispout_mode.c 的 RkgDispPortPower）---------------------------------
// PowerOnColor：显示器电源恢复的末尾还要补做 Gamma 表与 3D 表中的哪几样（按唤醒前后的装表次数）。
// 唤醒的步骤（换模式成功、按快照写回）自己会发颜色事件，事件里 Gamma 表与 3D 表各按当时的状态重装。末尾按
// "本次唤醒有没有真的装过"分别补做：比较唤醒前后的装表次数，没变的那一样补一次。两样分开判，是因为 Gamma 表不在用
// （次数不变）时 3D 表可能已经在事件里重装过，合在一起判会把整张 3D 表再写一遍。
// 返回 RKG_DISP_PWRON_COLOR_* 的位图。
uint32_t
RkgDispCalcPowerOnColor (uint32_t GammaBefore, uint32_t GammaAfter, uint32_t CtmBefore, uint32_t CtmAfter)
{
  uint32_t Redo = 0u;

  if (GammaAfter == GammaBefore) {
    Redo |= RKG_DISP_PWRON_COLOR_GAMMA;
  }
  if (CtmAfter == CtmBefore) {
    Redo |= RKG_DISP_PWRON_COLOR_CTM;
  }
  return Redo;
}

// ---- 显示器电源：时序提交的 Active 位（dispout_vidpn.c 的 RkgDispSetTimingsFromVidPn）-------------------------------
// 系统挂上 DxgkDdiSetTimingsFromVidPn 之后，关开显示器不再送子设备电源请求，改在时序提交里把每条路径的 Active 位
// 置 0 或 1（开发板实测：关显示器是两条路径、更新类型 0、Active 0；开显示器是同样两条、Active 1）。Active 的含义
// 是"主机应向目标输出信号" [SDK: d3dkmddi.h DXGK_SET_TIMING_PATH_INFO.Active]。本函数判一条路径要不要向显示器电源提请求、提哪个方向：
//   * 没被收下的路径（提交失败、色彩空间不支持）不动电源：记录已退回提交前。
//   * 被移除的路径（更新类型 3）不动电源：目标离开拓扑由提交本体处置（第一个口改扫固件帧缓冲），停设备与换拓扑
//     都送这种路径，把它当成关显示器会在这两条路上多出一遍关口序列。
//   * 其余路径按电平对账：Active 为 0 而口开着就提"关"，Active 为 1 而口记着关就提"开"。按电平而不只按变化判，
//     是为了同一个请求重复到达、上一次没做成、或子设备电源请求在这中间改过口的状态时结果仍然确定；口的状态已经
//     相符时不提请求，所以重复到达不会多走一遍序列。
//   * 门槛为 0（第一个口不随显示器关）时口的状态不会变，按电平判会每次提交都提一次只记录的请求。这时只在
//     Active 变化时提一次；恢复接管留下待重试（ResumeRetry 非 0）的"开"仍然提，由入口放行重做。
// 入口（RkgDispPortPowerRequest）再按门槛与待重试决定做硬件动作还是只记录，与子设备电源请求同一套判定。
// 纯函数，不读寄存器、不访问状态，任意 IRQL。返回 Out->Action；Out 为空时只回动作。
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_STPWR_IN) == 28 && sizeof(RKG_DISP_STPWR_OUT) == 12,
                      "set timings power input 7 x 4 bytes, output 3 x 4 bytes");

// SetTimingPower：时序提交的一条路径要不要向显示器电源提请求、提哪个方向（RKG_DISP_STPWR_*，结构与取值在
// dispout_regs.h）；被移除与没被收下的路径不提。SetTimingPowerWhyName 给原因的英文名，日志用。
uint32_t
RkgDispCalcSetTimingPower (const RKG_DISP_STPWR_IN *In, RKG_DISP_STPWR_OUT *Out)
{
  uint32_t Action = RKG_DISP_STPWR_NONE;
  uint32_t Why = RKG_DISP_STPWR_WHY_NOT_ACCEPTED;
  uint32_t Next = 1u;
  uint32_t Want;
  uint32_t Edge;

  if (In != NULL) {
    Want = (In->Active != 0u) ? 1u : 0u;
    Next = (In->PrevActive != 0u) ? 1u : 0u;
    Edge = (Want != Next) ? 1u : 0u;
    if (In->Accepted == 0u) {
      Why = RKG_DISP_STPWR_WHY_NOT_ACCEPTED;
    } else if (In->Update == 3u) {
      Why = RKG_DISP_STPWR_WHY_REMOVED;
    } else {
      Next = Want;
      if (Want == 0u) {
        if (In->PortOff != 0u) {
          Why = RKG_DISP_STPWR_WHY_SAME;
        } else if (In->Gate != 0u || Edge != 0u) {
          Action = RKG_DISP_STPWR_OFF;
          Why = (Edge != 0u) ? RKG_DISP_STPWR_WHY_EDGE : RKG_DISP_STPWR_WHY_LEVEL;
        } else {
          Why = RKG_DISP_STPWR_WHY_GATE_QUIET;
        }
      } else if (In->PortOff != 0u) {
        if (In->Gate != 0u || Edge != 0u || In->ResumeRetry != 0u) {
          Action = RKG_DISP_STPWR_ON;
          Why = (Edge != 0u) ? RKG_DISP_STPWR_WHY_EDGE : RKG_DISP_STPWR_WHY_LEVEL;
        } else {
          Why = RKG_DISP_STPWR_WHY_GATE_QUIET;
        }
      } else if (In->Gate == 0u && Edge != 0u) {
        // 门槛为 0：关的时候只记录了一行，开的时候同样记一行，日志里关与开成对。
        Action = RKG_DISP_STPWR_ON;
        Why = RKG_DISP_STPWR_WHY_EDGE;
      } else {
        Why = RKG_DISP_STPWR_WHY_SAME;
      }
    }
  }
  if (Out != NULL) {
    Out->Action = Action;
    Out->Why = Why;
    Out->NextActive = Next;
  }
  return Action;
}

// 原因的英文名（进日志）。
const char *
RkgDispCalcSetTimingPowerWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_STPWR_WHY_EDGE:
      return "active changed";
    case RKG_DISP_STPWR_WHY_LEVEL:
      return "active unchanged, the port state did not match it";
    case RKG_DISP_STPWR_WHY_SAME:
      return "the port state already matches active";
    case RKG_DISP_STPWR_WHY_REMOVED:
      return "the path is removed (topology change, not a display power change)";
    case RKG_DISP_STPWR_WHY_NOT_ACCEPTED:
      return "the path was not accepted (commit failed or color space not supported)";
    case RKG_DISP_STPWR_WHY_GATE_QUIET:
      return "the port does not follow display power and active is unchanged";
    default:
      return "unknown";
  }
}

// ---- 端口 0 上电时的窗口几何记录校验与三级求解 ----------------------------------------------------------------------
// 用途：将端口 0 关停期间提交记录几何与唤醒第 2 步求解几何统一到同一套校验与缩放计划，避免源与目标尺寸不同（例如
// 1920x1080 缩放到 3840x2160）时退回按"目标宽高 + 源行距"反推而丢失窗口。
// 调用条件：纯函数，任意 IRQL，不持锁、不访问寄存器。

// 返回端口 0 上电几何来源码（RKG_DISP_P0PWR_GEOM_*）对应的英文名称，供日志输出。
const char *
RkgDispCalcPowerPort0GeomSourceName (uint32_t Source)
{
  switch (Source) {
    case RKG_DISP_P0PWR_GEOM_NONE:
      return "none";
    case RKG_DISP_P0PWR_GEOM_RECORDED:
      return "recorded geometry";
    case RKG_DISP_P0PWR_GEOM_SRC_MODE:
      return "source mode fallback";
    case RKG_DISP_P0PWR_GEOM_WINDOW:
      return "window fallback";
    default:
      return "unknown";
  }
}

// 核对窗口几何是否完整且匹配目标模式有效区，供关停期间记录与唤醒直接采用。
// 调用条件：纯函数，任意 IRQL。
// 返回值：满足全部约束时写入 *OutGeom（可与 Geom 相同或为 NULL）并返回 1；否则清零 *OutGeom 并返回 0。
uint32_t
RkgDispCalcPowerPort0Record (const RKG_DISP_WIN_GEOM *Geom, const RKG_DISP_EDID_MODE *Desired,
                             RKG_DISP_WIN_GEOM *OutGeom)
{
  static const RKG_DISP_WIN_GEOM Zero = { 0u };
  uint32_t                       DstW;
  uint32_t                       DstH;

  if (Geom == NULL || Desired == NULL || Desired->HDisplay == 0u || Desired->VDisplay == 0u) {
    if (OutGeom != NULL) {
      *OutGeom = Zero;
    }
    return 0u;
  }
  DstW = (uint32_t)Desired->HDisplay;
  DstH = (uint32_t)Desired->VDisplay;
  if (Geom->DstW != DstW || Geom->DstH != DstH || Geom->Plan.Result != RKG_DISP_SCALE_OK ||
      Geom->Plan.DstW == 0u || Geom->Plan.DstH == 0u || Geom->Plan.DstX > DstW || Geom->Plan.DstY > DstH ||
      Geom->Plan.DstW > DstW - Geom->Plan.DstX || Geom->Plan.DstH > DstH - Geom->Plan.DstY ||
      RkgDispCalcPort0LayerFits(RkgDispCalcPort0WinPack(Geom->SrcW, Geom->SrcH, Geom->Pitch), NULL) == 0u) {
    if (OutGeom != NULL) {
      *OutGeom = Zero;
    }
    return 0u;
  }
  if (OutGeom != NULL && OutGeom != Geom) {
    *OutGeom = *Geom;
  }
  return 1u;
}

// 求解端口 0 唤醒编程所需的完整窗口几何。
// 判定次序：
//   1. 已记录几何：RecordedValid 非 0 且 Recorded 经 RkgDispCalcPowerPort0Record 核对匹配 Applied 时直接采用，来源
//      记为 RKG_DISP_P0PWR_GEOM_RECORDED；
//   2. 源模式回退：无有效已记录几何、而传入本口的源提交模式有效（SrcW/SrcH/SrcPitch 均非 0）时，以源宽高与源行距
//      为源、Applied 有效区为目标，经 RkgDispCalcPort0Geom 计算完整几何；若源与目标尺寸不等且记下的 Scaling 为 0
//      或 IDENTITY，则按未指定（0）交由缩放计划计算拉伸/缩小因子，来源记为 RKG_DISP_P0PWR_GEOM_SRC_MODE；若源模式
//      存在但自身不合法或超出窗口类缩放上限，返回 0 而不回退到陈旧的 Port0Win；
//   3. 窗口记录回退：既无有效已记录几何也无源提交模式时，经既有 RkgDispCalcPowerPort0Layer 与 RkgDispCalcPort0Geom
//      求解，来源记为 RKG_DISP_P0PWR_GEOM_WINDOW。
// 调用条件：纯函数，任意 IRQL。
// 返回值：求解成功返回 1 并写入 *OutGeom 与 *OutSource（可为 NULL）；失败返回 0，*OutGeom 清零、*OutSource 置 NONE。
uint32_t
RkgDispCalcPowerPort0Geom (uint32_t WinClass, const RKG_DISP_EDID_MODE *Applied, uint32_t RecordedValid,
                           const RKG_DISP_WIN_GEOM *Recorded, uint32_t SrcW, uint32_t SrcH, uint32_t SrcPitch,
                           uint32_t Scaling, uint64_t Win, uint32_t AppliedPitch, RKG_DISP_WIN_GEOM *OutGeom,
                           uint32_t *OutSource)
{
  static const RKG_DISP_WIN_GEOM Zero = { 0u };
  uint32_t                       DstW;
  uint32_t                       DstH;
  uint32_t                       EffScaling;
  uint32_t                       Lw = 0u;
  uint32_t                       Lh = 0u;
  uint32_t                       Lp = 0u;

  if (OutSource != NULL) {
    *OutSource = RKG_DISP_P0PWR_GEOM_NONE;
  }
  if (OutGeom != NULL) {
    *OutGeom = Zero;
  }
  if (OutGeom == NULL || Applied == NULL || Applied->HDisplay == 0u || Applied->VDisplay == 0u) {
    return 0u;
  }
  DstW = (uint32_t)Applied->HDisplay;
  DstH = (uint32_t)Applied->VDisplay;

  if (RecordedValid != 0u && RkgDispCalcPowerPort0Record(Recorded, Applied, OutGeom) != 0u) {
    if (OutSource != NULL) {
      *OutSource = RKG_DISP_P0PWR_GEOM_RECORDED;
    }
    return 1u;
  }

  if (SrcW != 0u && SrcH != 0u && SrcPitch != 0u) {
    if (RkgDispCalcPort0LayerFits(RkgDispCalcPort0WinPack(SrcW, SrcH, SrcPitch), NULL) != 0u) {
      EffScaling = Scaling;
      if ((SrcW != DstW || SrcH != DstH) && (EffScaling == 0u || EffScaling == RKG_DISP_SCALE_IDENTITY)) {
        EffScaling = 0u;
      }
      if (RkgDispCalcPort0Geom(WinClass, EffScaling, SrcW, SrcH, SrcPitch, DstW, DstH, OutGeom) != 0u) {
        if (OutSource != NULL) {
          *OutSource = RKG_DISP_P0PWR_GEOM_SRC_MODE;
        }
        return 1u;
      }
    }
    return 0u;
  }

  if (RkgDispCalcPowerPort0Layer(Win, Applied, AppliedPitch, &Lw, &Lh, &Lp) != 0u &&
      RkgDispCalcPort0LayerFits(RkgDispCalcPort0WinPack(Lw, Lh, Lp), NULL) != 0u) {
    EffScaling = Scaling;
    if ((Lw != DstW || Lh != DstH) && (EffScaling == 0u || EffScaling == RKG_DISP_SCALE_IDENTITY)) {
      EffScaling = 0u;
    }
    if (RkgDispCalcPort0Geom(WinClass, EffScaling, Lw, Lh, Lp, DstW, DstH, OutGeom) != 0u) {
      if (OutSource != NULL) {
        *OutSource = RKG_DISP_P0PWR_GEOM_WINDOW;
      }
      return 1u;
    }
  }
  return 0u;
}

// ---- 第一个口上电失败后的时序路径状态与延迟断开派发 -----------------------------------------------------------------

// 计算时序提交单条路径在显示器电源步骤执行完毕后的最终 TargetState.ConnectionStatus。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：被移除的路径（Update = 3）按 dxgkrnl 校验规则固定返回 0xE；当第一个口在本次唤醒中两次尝试均失败并已关输出
// （Port0WakeFailed 非 0）、提交本体失败或色彩空间不受支持时返回 0xD（LinkConfigurationFailed），其余返回 0xE。
uint32_t
RkgDispCalcSetTimingPathStatus (uint32_t Update, uint32_t Unsupported, uint32_t CommitOk, uint32_t Port0WakeFailed)
{
  if (Update == 3u) {
    return RKG_DISP_SET_TIMING_LINK_OK;
  }
  if (Port0WakeFailed != 0u) {
    return RKG_DISP_SET_TIMING_LINK_FAILED;
  }
  return RkgDispCalcSetTimingLinkStatus(Update, Unsupported, CommitOk);
}

// 判定第一个口上电失败后的待报断开请求在当前时刻如何派发。
// 当仍在 DxgkDdiSetTimingsFromVidPn 或子设备电源 DDI 调用栈内（DdiInFlight 非 0）时，系统尚未完成本次时序或电源状态
// 处理，同步或提前上报子设备断开会使目标 0 的监视器可用态保留。因此，仅当 Pending 非 0、Stopping 为 0 且 DdiInFlight
// 为 0 时派发：热插拔线程在运行时优先唤醒线程上报，线程未运行时排队系统工作项上报。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：RKG_DISP_P0DISC_ACT_NONE、RKG_DISP_P0DISC_ACT_HPD_THREAD 或 RKG_DISP_P0DISC_ACT_WORK_ITEM。
uint32_t
RkgDispCalcPort0DiscDispatch (uint32_t Pending, uint32_t DdiInFlight, uint32_t Stopping, uint32_t HpdThreadRunning)
{
  if (Pending == 0u || Stopping != 0u || DdiInFlight != 0u) {
    return RKG_DISP_P0DISC_ACT_NONE;
  }
  return (HpdThreadRunning != 0u) ? RKG_DISP_P0DISC_ACT_HPD_THREAD : RKG_DISP_P0DISC_ACT_WORK_ITEM;
}

// 返回第一个口断开上报来源（RKG_DISP_P0DISC_SRC_*）的英文名称，供日志输出。
// 调用条件：纯函数，任意 IRQL。
// 返回值：以零结尾的静态英文字符串。
const char *
RkgDispCalcPort0DiscSourceName (uint32_t Source)
{
  switch (Source) {
    case RKG_DISP_P0DISC_SRC_HOTPLUG:
      return "hotplug";
    case RKG_DISP_P0DISC_SRC_POWER_FAIL:
      return "power-on failure";
    default:
      return "unknown";
  }
}

// 返回第一个口断开上报所在上下文（RKG_DISP_P0DISC_CTX_*）的英文名称，供日志输出。
// 调用条件：纯函数，任意 IRQL。
// 返回值：以零结尾的静态英文字符串。
const char *
RkgDispCalcPort0DiscContextName (uint32_t Context)
{
  switch (Context) {
    case RKG_DISP_P0DISC_CTX_HPD_THREAD:
      return "hpd thread";
    case RKG_DISP_P0DISC_CTX_WORK_ITEM:
      return "work item";
    default:
      return "unknown";
  }
}

// 判定休眠恢复路径重做第一个口失败后的收口处置。
// 当重写回线程已停止并实际调用了 RkgDispPortPowerOn，且两次尝试均失败后已由 RkgDispModeOffLocked 关输出并清连接态
// （PowerFailDisc 非 0、LeftOff 非 0 且 Connected 为 0）时，继续置 PortPowerOff[0]=1 与 PortResumeRetry[0]=1 会与已清空的
// 生效模式及连接态矛盾（下次唤醒核对直接返回 DONE 而不重试），且系统未收到断开通知会导致黑屏僵死；此时应返回
// RKG_DISP_RESUME_P0FAIL_DISCONNECT，由调用方保持 PortPowerOff[0]=0/PortResumeRetry[0]=0 并在放锁后上报子设备 0 断开。
// 当未等到重写回线程退出或核对未改状态即失败时，返回 RKG_DISP_RESUME_P0FAIL_RETRY 留待下一次上电请求重试。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：RKG_DISP_RESUME_P0FAIL_DISCONNECT 或 RKG_DISP_RESUME_P0FAIL_RETRY。
uint32_t
RkgDispCalcResumePort0FailAction (uint32_t RetryStopped, uint32_t PowerFailDisc, uint32_t LeftOff, uint32_t Connected)
{
  if (RetryStopped != 0u && PowerFailDisc != 0u && LeftOff != 0u && Connected == 0u) {
    return RKG_DISP_RESUME_P0FAIL_DISCONNECT;
  }
  return RKG_DISP_RESUME_P0FAIL_RETRY;
}

// 判定启动接管时要不要先等一次 VP2 的提交位：DspCtrl 不带待机位、而 PHY0 快照的结论是 UNREAD（12 项没取全，PHY0
// 是否在出像素时钟不知道）时要等。PHY0 实际在出时钟只是读不到时，按不出帧处理会让接管只移记录、不等提交就关掉
// ESMART2，固件画面黑到系统第一次翻页；所以先只发 VP2 的 CFG_DONE，看它是否自清（本口在出帧才会取走影子寄存器）。
// 带待机位时 VP2 一定不出帧；DARK、NOCLOCK 已读到 PHY0 不出时钟；EXACT、RATE、FOREIGN 已读到在出时钟：都不等。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示要等一次提交位，0 表示不等。
uint32_t
RkgDispCalcPort0TakeoverProbe (uint32_t DspCtrl, uint32_t SnapPhyVerdict)
{
  return ((DspCtrl & RKG_DISP_VOP2_VP_STANDBY) == 0u && SnapPhyVerdict == RKG_DISP_P0SPHY_UNREAD) ? 1u : 0u;
}

// 判定启动接管时第一个口 VP2 是否处于不出帧状态。DspCtrl 带待机位、PHY0 快照结论为 DARK 或 NOCLOCK 时不出帧；结论为
// UNREAD 时按 Probe（RKG_DISP_P0TAKE_PROBE_*）定：等到提交位自清为出帧，等不到或没有等为不出帧。其余结论为出帧。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示 VP2 当前不出帧，0 表示 VP2 正在扫描出帧。
uint32_t
RkgDispCalcPort0TakeoverStandby (uint32_t DspCtrl, uint32_t SnapPhyVerdict, uint32_t Probe)
{
  if ((DspCtrl & RKG_DISP_VOP2_VP_STANDBY) != 0u) {
    return 1u;
  }
  if (SnapPhyVerdict == RKG_DISP_P0SPHY_DARK || SnapPhyVerdict == RKG_DISP_P0SPHY_NOCLOCK) {
    return 1u;
  }
  if (SnapPhyVerdict == RKG_DISP_P0SPHY_UNREAD) {
    return (Probe == RKG_DISP_P0TAKE_PROBE_FRAME) ? 0u : 1u;
  }
  return 0u;
}

// RkgDispCalcPort0TakeoverStandby 判定依据的英文说明（接管日志用），入参同该函数。
// 调用条件：纯函数，任意 IRQL。
// 返回值：以零结尾的静态英文字符串。
const char *
RkgDispCalcPort0TakeoverWhy (uint32_t DspCtrl, uint32_t SnapPhyVerdict, uint32_t Probe)
{
  if ((DspCtrl & RKG_DISP_VOP2_VP_STANDBY) != 0u) {
    return "dsp_ctrl has the standby bit";
  }
  if (SnapPhyVerdict == RKG_DISP_P0SPHY_DARK || SnapPhyVerdict == RKG_DISP_P0SPHY_NOCLOCK) {
    return "the phy0 snapshot says phy0 drives no pixel clock";
  }
  if (SnapPhyVerdict == RKG_DISP_P0SPHY_UNREAD) {
    if (Probe == RKG_DISP_P0TAKE_PROBE_FRAME) {
      return "phy0 was not read, but the vp2 cfg_done bit cleared within the wait";
    }
    if (Probe == RKG_DISP_P0TAKE_PROBE_NOFRAME) {
      return "phy0 was not read and the vp2 cfg_done bit did not clear within the wait";
    }
    return "phy0 was not read and vp2 was not probed";
  }
  return "the phy0 snapshot says phy0 drives a pixel clock";
}

// 改共用层序（OVL_LAYER_SEL）之前要等的别的 VP：CfgDone 里提交位还挂着的 VP，去掉本 VP（SelfVp）与已知不出帧的 VP
// （IdleVps 位图，bit n = VPn）。不出帧的 VP 不取影子寄存器，提交位不会自清，等它只会等满超时；它上一次写的层序没有
// 生效机会，新层序以最后写入的值为底，已包含那一笔，随本 VP 的帧同步一起生效。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：要等的 VP 位图（bit n = VPn），0 表示不等。
uint32_t
RkgDispCalcOvlWaitVps (uint32_t CfgDone, uint32_t SelfVp, uint32_t IdleVps)
{
  uint32_t All = (1u << RKG_DISP_MIX_VP_COUNT) - 1u;

  if (SelfVp >= RKG_DISP_MIX_VP_COUNT) {
    return CfgDone & All & ~IdleVps;
  }
  return CfgDone & All & ~(1u << SelfVp) & ~IdleVps;
}

// 计算当前实际在扫描出帧（会产生垂直同步）的目标位图（bit0 端口 0、bit1 端口 1、bit2 目标 2）。
// 端口 0 就绪要求已接管可用固件扫描地址（FwScanUsable 非 0）、未处于关输出态（Port0LeftOff 为 0），且 VP2 实际在扫描出帧
// （Port0VpStandby 为 0）。端口 1 依据驱动点亮记录（Port1Lit 非 0），目标 2 依据生效记录（DpLit 非 0）。
// 翻页目标筛选、翻页拒绝完成路由、中断确认与垂直同步代报统一使用本函数，消除多处不一致实现。
// 调用条件：纯函数，任意 IRQL，不获取锁。
uint32_t
RkgDispCalcReadyMask (uint32_t FwScanUsable, uint32_t Port0LeftOff, uint32_t Port0VpStandby,
                      uint32_t Port1Lit, uint32_t DpLit)
{
  uint32_t Ready = 0u;

  if (FwScanUsable != 0u && Port0LeftOff == 0u && Port0VpStandby == 0u) {
    Ready |= RKG_DISP_PORT_BIT(RKG_DISP_PORT0);
  }
  if (Port1Lit != 0u) {
    Ready |= RKG_DISP_PORT_BIT(RKG_DISP_PORT1);
  }
  if (DpLit != 0u) {
    Ready |= RKG_DISP_TGT_BIT_DP;
  }
  return Ready;
}

// 判定不出帧的 HDMI 目标当前是否存在可代报完成的已生效翻页记录。
// 多平面通知（Kind 为 RKG_DISP_VSYNC_MPO2）按图层 PresentId 比对，不依赖扫描物理地址；普通 CRTC_VSYNC 通知要求已生效记录与
// 当前提交同号（ScanSeq 等于 CommitSeq），且物理地址可用或来自被拒绝翻页（ScanRefused 非 0）。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示可上报并已写出 *OutPa，0 表示跳过。
uint32_t
RkgDispCalcOffTargetReportable (uint32_t Kind, uint64_t ScanPa, uint32_t ScanRefused,
                                int32_t ScanSeq, int32_t CommitSeq, uint64_t *OutPa)
{
  if (OutPa == NULL) {
    return 0u;
  }
  if (Kind == RKG_DISP_VSYNC_MPO2) {
    *OutPa = ScanPa;
    return 1u;
  }
  if (ScanSeq == CommitSeq && (RkgDispCalcScanAddrUsable(ScanPa) != 0u || ScanRefused != 0u)) {
    *OutPa = ScanPa;
    return 1u;
  }
  *OutPa = 0u;
  return 0u;
}

// 判定时序提交中目标 0 的活动路径在提交与电源步骤完成后是否仍处于未点亮状态。
// 当路径未被移除（Update 不为 3）、系统请求激活输出（Active 非 0）、第一个口归驱动管理（FirstPortModeset 非 0）、未处于显示器
// 电源关停态（PortOff 为 0）且子设备连接态为已连接（Connected 非 0），而端口 0 的 VP2 仍在待机或停在关输出态时，硬件未能按请求
// 输出信号，路径输出状态应报告 0xD（LinkConfigurationFailed）。息屏期间正常拔线（Connected 为 0）不命中本条件。
// 调用条件：纯函数，任意 IRQL，不获取锁。
uint32_t
RkgDispCalcSetTimingPort0Unlit (uint32_t Update, uint32_t Active, uint32_t FirstPortModeset, uint32_t PortOff,
                                uint32_t Connected, uint32_t Port0VpStandby, uint32_t Port0LeftOff)
{
  if (Update == 3u || Active == 0u || FirstPortModeset == 0u || PortOff != 0u || Connected == 0u) {
    return 0u;
  }
  return (Port0VpStandby != 0u || Port0LeftOff != 0u) ? 1u : 0u;
}

// 判定停止设备写回第一个口快照前是否需要先补读一次 EDID。
// 当上电失败关输出已清空 Tgt[0] 的 EDID 缓存时，若停止设备直接进入写回判定，缓存为空会使链路上限按缺省 340000 kHz 计算而跳过
// 4K60 快照写回。因此，当 FirstPortModeset 非 0、快照有效且当前 EDID 缓存无效时，先经 RkgDispPort0EdidRead 补读一次。
// 调用条件：纯函数，任意 IRQL，不获取锁。
uint32_t
RkgDispCalcRestoreStopReadEdid (uint32_t FirstPortModeset, uint32_t SnapValid, uint32_t EdidValid)
{
  return (FirstPortModeset != 0u && SnapValid != 0u && EdidValid == 0u) ? 1u : 0u;
}

// 判定第一个口当前是否处于不出帧状态（显示器电源关停、上电失败关输出或 VP2 待机/无像素时钟三者任一非 0）。
// 不出帧时 VP2 不产生帧起点事件，本口 CFG_DONE 不会自清；光标图层绑定与解绑、桌面换窗、停机交还、恢复图层重放与颜色表等
// 路径统一按本函数避免等待不会自清的 CFG_DONE。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示端口 0 当前不出帧，0 表示端口 0 正在扫描出帧。
uint32_t
RkgDispCalcPort0NotScanning (uint32_t PortPowerOff, uint32_t Port0LeftOff, uint32_t Port0VpStandby)
{
  return (PortPowerOff != 0u || Port0LeftOff != 0u || Port0VpStandby != 0u) ? 1u : 0u;
}

// 判定第一个口的 VP2 是否在出帧取数：取窗口影子寄存器、在帧起点自清本口 CFG_DONE、按窗口读内存。任一项不成立即判为
// 不出帧：
//   1. 固件扫描地址可用（FwScanUsable 非 0，已接管）；
//   2. 第一个口不在不出帧态：PortPowerOff、Port0LeftOff、Port0VpStandby 三项按 RkgDispCalcPort0NotScanning 的判据；
//   3. VP2 的 DSP_CTRL 读回不带待机位 bit31。
// 三项合起来是停扫描读窗口之前要不要等提交位、页错误注入选哪个口、平面全关能不能关桌面窗口的唯一判据。
// 与另两个共用判据的口径：RkgDispCalcPort0NotScanning 只判第 2 项；RkgDispCalcReadyMask 的端口 0 一位判第 1 项与第 2
// 项的 Port0LeftOff、Port0VpStandby 两项。本函数是两者的合并再补上 PortPowerOff 与 DSP_CTRL 的待机位。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示 VP2 正在出帧取数，0 表示不出帧。
uint32_t
RkgDispCalcVp2Scanning (uint32_t FwScanUsable, uint32_t PortPowerOff, uint32_t Port0LeftOff,
                        uint32_t Port0VpStandby, uint32_t DspCtrl)
{
  if (FwScanUsable == 0u || RkgDispCalcPort0NotScanning(PortPowerOff, Port0LeftOff, Port0VpStandby) != 0u) {
    return 0u;
  }
  return ((DspCtrl & RKG_DISP_VOP2_VP_STANDBY) == 0u) ? 1u : 0u;
}

// 判定第一个口点亮或唤醒恢复出帧后是否需要补做一次硬件光标图层绑定。
// 当启动接管时第一个口处于不出帧状态，RkgDispCursorStart 已预留并清零 CursorPa 缓冲，但跳过硬件写组（Bound 与 Failed 均
// 保持 0）；待第一个口真正扫描出帧（Port0NotScanning 为 0）时，按本函数判定补绑一次，已被拒绝过（Failed 非 0）时不重复尝试。
// 调用条件：纯函数，任意 IRQL，不获取锁。
uint32_t
RkgDispCalcPort0CursorLateBind (uint32_t HwCursor, uint64_t CursorPa, uint32_t Bound, uint32_t Failed,
                                uint32_t Port0NotScanning)
{
  if (HwCursor == 0u || CursorPa == 0u || Bound != 0u || Failed != 0u || Port0NotScanning != 0u) {
    return 0u;
  }
  return 1u;
}

// 计算第一个口桌面从 CLUSTER2 反向切回 ESMART2 时写入 ESMART2 YRGB_MST 的 32 位扫描地址。
// 当端口 0 处于不出帧态（NoScan 非 0，反向换窗仅用于停机交还且 VP2 当前无像素时钟）时，若将第 2 段的 ClusterMst 写入
// 影子寄存器，拔线停机会在影子寄存器残留即将释放的第 2 段地址，插线停机唤醒第 1 笔 CFG_DONE 也会按 4K60 几何越界扫描
// 1080p 缓冲。因此，不出帧时直接取可用的固件帧缓冲 FwScanPa；正在扫描出帧时优先取 ClusterMst，不可用时回退至 FwScanPa。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：可写入 ESMART2 YRGB_MST 的 32 位页对齐地址；均不可用时返回 0。
uint32_t
RkgDispCalcPort0DeskBackMst (uint32_t NoScan, uint32_t ClusterMst, uint64_t FwScanPa)
{
  if (NoScan == 0u && RkgDispCalcScanAddrUsable(ClusterMst) != 0u) {
    return ClusterMst;
  }
  return (RkgDispCalcScanAddrUsable(FwScanPa) != 0u) ? (uint32_t)FwScanPa : 0u;
}

// 整组写回那一笔提交前，ESMART2 的扫描地址写不写固件帧缓冲（RkgDispModeRestoreCommit 的判定），返回 RKG_DISP_RESTORE_MST_*
// 里的三档（WRITTEN 表示要写，写本身失败由调用方记 FAILED）：
//   * FwScanPa 不可用（没接管）：NOFW，不写。
//   * DeskOnly 非 0（保持当前模式那一档，项表一项不写）且桌面记录 DeskWin 不是 ESMART2：NOTDESK，不写。这时 ESMART2 关着、
//     不是桌面窗口，写进它的 MST 没有画面后果，日志却会说交回了固件帧缓冲。快照一档（DeskOnly 为 0）的项表把 ESMART2
//     开回来，地址必须与它同一笔写，不看记录。
//   * 写前读回 OldPa 已等于 FwScanPa：ALREADY，不写。
//   * 其余：WRITTEN。
// 纯函数，任意 IRQL。
uint32_t
RkgDispCalcRestoreMst (uint32_t DeskOnly, uint32_t DeskWin, uint64_t OldPa, uint64_t FwScanPa)
{
  if (RkgDispCalcScanAddrUsable(FwScanPa) == 0u) {
    return RKG_DISP_RESTORE_MST_NOFW;
  }
  if (DeskOnly != 0u && DeskWin != RKG_DISP_WIN_ESMART2) {
    return RKG_DISP_RESTORE_MST_NOTDESK;
  }
  if (OldPa == FwScanPa) {
    return RKG_DISP_RESTORE_MST_ALREADY;
  }
  return RKG_DISP_RESTORE_MST_WRITTEN;
}

// 判定停止设备交还第一个口（RkgDispStopHandover）在端口 0 不出帧时是否需要向影子寄存器与软件缓存写入 FwScanPa。
// 当端口 0 不出帧时，先前写入影子寄存器的地址尚未装载进活动寄存器，活动读回 CurPa 与软件缓存 CachedPa 可能不一致。
// 因此，当 CurPa 或 CachedPa 任一不等于 FwScanPa 时返回 1，确保影子寄存器与软件缓存最终都为 FwScanPa。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示需要写入 FwScanPa，0 表示活动读回与软件缓存均已等于 FwScanPa。
uint32_t
RkgDispCalcStopHandoverNoScanWrite (uint64_t CurPa, uint64_t CachedPa, uint64_t FwScanPa)
{
  return (CurPa != FwScanPa || CachedPa != FwScanPa) ? 1u : 0u;
}

// 停机交回的失败注入（Parameters\HandbackFailAt）：参数键的值归一成注入点。判据与用法见 dispout_calc.h。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1..RKG_DISP_HBFAIL_POINTS 原样，其余（含 0）返回 RKG_DISP_HBFAIL_OFF。
uint32_t
RkgDispCalcHandbackFailPoint (uint32_t Value)
{
  return (Value >= RKG_DISP_HBFAIL_WB_OK && Value <= RKG_DISP_HBFAIL_POINTS) ? Value : RKG_DISP_HBFAIL_OFF;
}

// 本次开机第一次读到注入值的判定（与 StartFailAt 用同一个依据：BootId 与持久状态键里的标记比较）。
// 参数键按系统规定只读，驱动不改它：上一次开机留下的值不能变成每次开机都失败，所以每次开机的第一次 StartDevice 读到它时
// 按 0 处理并写下这次开机的标记；同一次开机内再写值并重启 GPU 设备读到的是同一个标记，照常注入。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 = 按上一次开机留下的值处理；0 = 本次开机已经处理过，照常读参数键。
uint32_t
RkgDispCalcHandbackFailStale (uint32_t Boot, uint32_t Mark, uint32_t MarkOk, uint32_t CacheDone, uint32_t CacheBoot)
{
  if (CacheDone != 0u && CacheBoot == Boot) {
    return 0u;
  }
  return (MarkOk != 0u && Mark == Boot) ? 0u : 1u;
}

// 交回的写回这一步是否按没读回确认处理：注入点 1、2 都是这一步。调用条件：纯函数，任意 IRQL。
uint32_t
RkgDispCalcHandbackFailWriteback (uint32_t Armed)
{
  return (Armed == RKG_DISP_HBFAIL_WB_OK || Armed == RKG_DISP_HBFAIL_WB_NORB) ? 1u : 0u;
}

// 注入时报告的回滚结论：注入点 1 报告确认，注入点 2 报告没确认（E 行写 NOT confirmed，地址未知、要重启开发板）。
// 调用条件：纯函数，任意 IRQL。
uint32_t
RkgDispCalcHandbackFailRollback (uint32_t Armed)
{
  return (Armed == RKG_DISP_HBFAIL_WB_OK) ? 1u : 0u;
}

// 判定整组写回落入保持当前模式档（RKG_DISP_WB_KEPT）时是否允许执行第一个口的光标延后补绑。
// 当停止设备（RKG_DISP_RESTORE_KIND_STOP）在写回前已解绑光标时，若写回保持当前模式重新补绑，会将硬件指回即将释放的
// CursorPa 缓冲。因此，停止设备路径返回 0 禁止补绑，其余写回来源返回 1 允许按需补绑。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示允许调用光标补绑入口，0 表示停止设备路径禁止补绑。
uint32_t
RkgDispCalcWbKeptCursorLateBind (uint32_t Kind)
{
  return (Kind != RKG_DISP_RESTORE_KIND_STOP) ? 1u : 0u;
}

// 判定休眠恢复或电源循环接管（RkgDispResumePort0Standby）时第一个口 VP2 是否处于不出帧状态。
// 当 VP2 的 DSP_CTRL 未置待机位而 PHY0 未在输出 TMDS 像素时钟时，VP2 同样无帧起点事件，仅检查 bit31 会误将
// Port0VpStandby 清 0。因此，当 DSP_CTRL 置有待机位或 PhyLive 不等于 RKG_DISP_P0LIVE_YES 时均返回 1，与启动接管一致。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示 VP2 待机或无像素时钟，0 表示 VP2 与 PHY0 均在正常输出帧。
uint32_t
RkgDispCalcResumePort0Standby (uint32_t DspCtrl, uint32_t PhyLive)
{
  if ((DspCtrl & RKG_DISP_VOP2_VP_STANDBY) != 0u) {
    return 1u;
  }
  return (PhyLive == RKG_DISP_P0LIVE_YES) ? 0u : 1u;
}

// ---- 可见性关闭、多平面全部关闭与受控页错误注入的纯函数 --------------------------------------------------------------

// SetVidPnSourceVisibility(FALSE) 对一个口桌面窗口的处置：
//   口在出帧且窗口生效使能位仍为 1（或本口还有未自清的 CFG_DONE）时必须写关窗并等 CFG_DONE 自清再返回，避免返回后
//   VidMm 立即 UNMAP 光圈主表面、AFBC 解码器在同帧剩余行内读哑页拼出越界地址触发 vop_mmu 页错误。
uint32_t
RkgDispCalcVisCloseAction (uint32_t PortReady, uint32_t VpStandby, uint32_t WinEnabled, uint32_t CfgPending)
{
  if (PortReady == 0u) {
    return RKG_DISP_VIS_CLOSE_SKIP;
  }
  if (VpStandby != 0u) {
    return (WinEnabled != 0u) ? RKG_DISP_VIS_CLOSE_NOWAIT : RKG_DISP_VIS_CLOSE_ALREADY;
  }
  if (WinEnabled != 0u || CfgPending != 0u) {
    return RKG_DISP_VIS_CLOSE_WAIT;
  }
  return RKG_DISP_VIS_CLOSE_ALREADY;
}

// 目标 2（DP）各条收尾路径关 CLUSTER0 的处置（RKG_DISP_DPCLOSE_*）。与可见性关闭同一个判形，多一个扫描地址的输入：
// 收尾之后不再有翻页重写这张表，YRGB_MST 留着的旧地址会让点亮时的可见性打开（它只看 MST 非 0）把使能位写回旧表，
// 所以"已关净"要求生效使能位与扫描地址都为 0；两者都已是 0 且没有待取走的提交时一笔不写。VP0 在待机时写进影子
// 寄存器不等自清（待机的口不取影子寄存器，写了也不生效，但影子里的关窗会随下一次点亮的提交落进生效值）；
// 在出帧时写并等提交位自清——确认之后硬件不再读这块缓冲，收尾才能接着进待机、关输出。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDpDeskCloseAction (uint32_t WinEnabled, uint32_t MstNonzero, uint32_t CfgPending, uint32_t VpStandby)
{
  if (WinEnabled == 0u && MstNonzero == 0u && CfgPending == 0u) {
    return RKG_DISP_DPCLOSE_SKIP;
  }
  if (VpStandby != 0u) {
    return RKG_DISP_DPCLOSE_NOWAIT;
  }
  return RKG_DISP_DPCLOSE_WAIT;
}

// RKG_DISP_DPCLOSE_* 的英文说明，日志用；不认识的返回 "unknown"。
const char *
RkgDispCalcDpCloseActionName (uint32_t Action)
{
  switch (Action) {
    case RKG_DISP_DPCLOSE_SKIP:   return "already closed, nothing written";
    case RKG_DISP_DPCLOSE_NOWAIT: return "close written without waiting (vp0 in standby)";
    case RKG_DISP_DPCLOSE_WAIT:   return "close written, waiting for the commit bit";
    default:                      return "unknown";
  }
}

// 目标 2 收尾的 CLUSTER0 关窗写表：两个使能位清 0（与两个 HDMI 口关桌面窗口同一个纯函数
// RkgDispCalcPort0LayerEnWrite 的同一组寄存器与位）加 YRGB_MST 清 0 一笔。地址清 0 的原因：收尾之后不再有翻页
// 重写这张表，可见性打开只看 MST 非 0 就重开使能位，地址留着就是在旧缓冲上开窗；窗口已关时地址不参与取数，
// 清 0 不损失任何在扫内容。回笔数（RKG_DISP_DPCLOSE_WRITES = 3）；Out 为空只回笔数，Max 不够或 CLUSTER0 的
// 窗口记录取不到时返回 0。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDpDeskCloseWrites (RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  RKG_DISP_LAYER_WIN Win;
  uint32_t           EnN;

  EnN = RkgDispCalcPort0LayerEnWrite(RKG_DISP_WIN_CLUSTER0, 0u, Out, Max);
  if (EnN != 2u) {
    return 0u;
  }
  if (Out == NULL) {
    return RKG_DISP_DPCLOSE_WRITES;
  }
  if (Max < RKG_DISP_DPCLOSE_WRITES) {
    return 0u;
  }
  if (RkgDispCalcLayerWindow(RKG_DISP_WIN_CLUSTER0, &Win) == 0u) {
    return 0u;
  }
  Out[2].Off = Win.Offset + RKG_DISP_MPO_CL_YRGB_MST_OFF;
  Out[2].Mask = RKG_DISP_LAYER_ANY;
  Out[2].Val = 0u;
  return RKG_DISP_DPCLOSE_WRITES;
}

// 点亮没有扫描地址时按窗口使能位的生效读回决定要不要补一笔关窗（0 = 不写，1 = 补写关窗写表）。点亮在 ScanPa 为 0
// 时对 CLUSTER0 一笔不写：窗口能不开靠的是各条收尾路径已经把它关净。生效使能位仍读回 1 是这个不变量被破坏
// （收尾关窗没能生效，或收尾与翻页交错）的证据：VP0 一出帧硬件就按旧表扫已撤下的地址，这里补写关窗写表并进
// 同一笔提交，比放任页错误强。ScanPa 非 0 时点亮自己写整张表，不用补。纯函数，任意 IRQL。
uint32_t
RkgDispCalcDpLitCloseNeed (uint64_t ScanPa, uint32_t WinEnabled)
{
  return (ScanPa == 0u && WinEnabled != 0u) ? 1u : 0u;
}

// 平面全关时一个目标的桌面窗口按哪一条处置（次序与理由见 dispout_calc.h 的 RKG_DISP_ALLOFF_DESK_*）。
// 光圈是 [ApertureBase, ApertureBase + ApertureSize)；ApertureSize 为 0（没有页表规划）时任何地址都不在光圈之内。
// PortReady 为 0 的口（没有接管、关停或没有点亮）不写窗口，按第 3 条记：写进去也不会自清。
uint32_t
RkgDispCalcMpoAllOffDesk (uint32_t DeskWinOn, uint32_t PortReady, uint32_t MmuReady, uint64_t DeskScanAddr,
                          uint64_t ApertureBase, uint64_t ApertureSize)
{
  if (DeskWinOn == 0u) {
    return RKG_DISP_ALLOFF_DESK_IDLE;
  }
  if (PortReady != 0u && MmuReady != 0u && ApertureSize != 0ull && DeskScanAddr >= ApertureBase &&
      DeskScanAddr - ApertureBase < ApertureSize) {
    return RKG_DISP_ALLOFF_DESK_CLOSE;
  }
  return RKG_DISP_ALLOFF_DESK_KEEP;
}

const char *
RkgDispCalcMpoAllOffDeskName (uint32_t Desk)
{
  switch (Desk) {
    case RKG_DISP_ALLOFF_DESK_IDLE:  return "desktop window not open";
    case RKG_DISP_ALLOFF_DESK_CLOSE: return "aperture address, desktop window closed";
    case RKG_DISP_ALLOFF_DESK_KEEP:  return "not an aperture address, desktop window stays enabled";
    default:                         return "none";
  }
}

// 一笔平面全关的汇总类别（处置行按它分开只写第一次）：有目标关了桌面窗口为 CLOSE；否则有目标保持开启为 KEEP；
// 都没有开着的桌面窗口为 IDLE；一个目标都没有为 NONE。
uint32_t
RkgDispCalcMpoAllOffClass (uint32_t CloseMask, uint32_t KeepMask, uint32_t IdleMask)
{
  if (CloseMask != 0u) {
    return RKG_DISP_ALLOFF_DESK_CLOSE;
  }
  if (KeepMask != 0u) {
    return RKG_DISP_ALLOFF_DESK_KEEP;
  }
  if (IdleMask != 0u) {
    return RKG_DISP_ALLOFF_DESK_IDLE;
  }
  return RKG_DISP_ALLOFF_DESK_NONE;
}

// 平面全关时交给 RkgDispCalcMpoAllOffPlan 的"本口待机"一项（In->VpStandby）。第一个口不再只看本口 DSP_CTRL 的待机位，
// 而取停扫描读窗口、页错误注入选口与关窗口就绪共用的判据 RkgDispCalcVp2Scanning 的反值：PHY0 不出像素时钟或 VP2 在待机
// 时 VP2 不在帧起点取影子寄存器，本口 CFG_DONE 不会自清，等它只会等满 100 ms 的轮询预算。第二个口仍只看 VP1 DSP_CTRL
// 的待机位 bit31（RkgDispCalcVp2Scanning 只管 VP2）。
// Scanning 是第一个口的这一判据（RkgDispVpScanning 对 VP2 的结论），只在 Port 为第一个口时用；DspCtrl 是 VP 的 DSP_CTRL
// 读回，只在 Port 为第二个口时用。
// 调用条件：纯函数，任意 IRQL，不获取锁。
// 返回值：1 表示本口不在出帧（关桌面窗口之后不等本口 CFG_DONE），0 表示在出帧。
uint32_t
RkgDispCalcMpoAllOffVpStandby (uint32_t Port, uint32_t Scanning, uint32_t DspCtrl)
{
  if (Port == RKG_DISP_PORT0) {
    return (Scanning != 0u) ? 0u : 1u;
  }
  return ((DspCtrl & RKG_DISP_VOP2_VP_STANDBY) != 0u) ? 1u : 0u;
}

// 多平面设扫描地址全部平面关闭（第 1 版与第 3 版）的分类与桌面窗口关窗计划。叠加窗口总是关；桌面窗口只在
// RkgDispCalcMpoAllOffDesk 判为第 2 条（扫描地址在光圈之内）时关，其余保持原样。
uint32_t
RkgDispCalcMpoAllOffPlan (const RKG_DISP_MPO_ALLOFF_IN *In, RKG_DISP_MPO_ALLOFF_PLAN *Out)
{
  static const RKG_DISP_MPO_ALLOFF_PLAN Zero = { 0u };
  uint32_t                              Kind = RKG_DISP_ALLOFF_NONE;

  if (Out != NULL) {
    *Out = Zero;
  }
  if (In == NULL || Out == NULL) {
    return RKG_DISP_ALLOFF_NONE;
  }
  if (In->Version == 1u) {
    if (In->PlaneCount == 0u || (In->Layer0Listed != 0u && In->Layer0On == 0u)) {
      Kind = RKG_DISP_ALLOFF_V1;
    }
  } else if (In->Version == 3u) {
    if (In->PlaneCount == 0u) {
      Kind = RKG_DISP_ALLOFF_ZERO;
    } else if (In->Layer0Listed != 0u && In->Layer0On == 0u &&
               In->OverlayOnMask == 0u && In->UnlistedOpenMask == 0u) {
      Kind = (In->RawKind == RKG_DISP_MPO_RAW_KIND_OFF_ID || In->Layer0PresentId != 0ull)
                 ? RKG_DISP_ALLOFF_PRESENT
                 : RKG_DISP_ALLOFF_SYS;
    }
  }
  if (Kind == RKG_DISP_ALLOFF_NONE) {
    return RKG_DISP_ALLOFF_NONE;
  }
  Out->Kind = Kind;
  Out->CloseOverlays = 1u;
  if (In->Version == 3u && In->Layer0Listed != 0u && In->Layer0On == 0u) {
    Out->RecordPresentId = 1u;
    Out->PresentId = In->Layer0PresentId;
  }
  Out->Desk = RkgDispCalcMpoAllOffDesk(In->DeskWinOn, In->PortReady, In->MmuReady, In->DeskScanAddr,
                                       In->ApertureBase, In->ApertureSize);
  if (In->Port < RKG_DISP_PORT_COUNT && Out->Desk == RKG_DISP_ALLOFF_DESK_CLOSE) {
    Out->DeskWriteCount = RkgDispCalcPort0LayerEnWrite(In->DeskWin, 0u, Out->DeskWrites, 2u);
    if (Out->DeskWriteCount != 0u) {
      Out->CloseDesktop = 1u;
      Out->SendCfgDone = 1u;
      Out->CfgDone = (In->Port == RKG_DISP_PORT0) ? RKG_DISP_CFG_DONE_VP2 : RKG_DISP_CFG_DONE_VP1;
      if (In->Passive != 0u && In->VpStandby == 0u) {
        Out->WaitCfgDone = 1u;
      }
    }
  }
  if (Out->Desk == RKG_DISP_ALLOFF_DESK_CLOSE && Out->CloseDesktop == 0u) {
    Out->Desk = RKG_DISP_ALLOFF_DESK_KEEP;   // 没有口号或窗口号认不出：写不出关窗，如实记成保持开启
  }
  return Kind;
}

// 整卡复位返回之前的关窗计划（规则见 dispout_calc.h 的 RKG_DISP_TDR_*）。每个地址按平面全关的同一条判定
// （RkgDispCalcMpoAllOffDesk）判在不在光圈之内；PortReady 恒按 1 传：不出帧的口同样要关（写进影子寄存器，口恢复出帧
// 时第一帧就是关着的），只是不等。回要关的窗口数。
uint32_t
RkgDispCalcTdrScanClose (const RKG_DISP_TDR_CLOSE_IN *In, RKG_DISP_TDR_CLOSE_PLAN *Out)
{
  uint32_t Closed = 0u;
  uint32_t I;
  uint32_t A;

  if (Out == NULL) {
    return 0u;
  }
  memset(Out, 0, sizeof(*Out));
  if (In == NULL) {
    return 0u;
  }
  for (I = 0u; I < In->Count && I < RKG_DISP_TDR_WIN_MAX; I++) {
    const RKG_DISP_TDR_WIN_IN *W = &In->Win[I];

    if (W->Vp > RKG_DISP_VP2) {
      continue;
    }
    for (A = 0u; A < RKG_DISP_TDR_ADDR_COUNT; A++) {
      if (W->Addr[A] != 0ull &&
          RkgDispCalcMpoAllOffDesk(W->On, 1u, In->MmuReady, W->Addr[A], In->ApertureBase, In->ApertureSize) ==
              RKG_DISP_ALLOFF_DESK_CLOSE) {
        break;
      }
    }
    if (A == RKG_DISP_TDR_ADDR_COUNT) {
      continue;
    }
    Out->CloseMask |= 1u << I;
    Out->HitAddr[I] = W->Addr[A];
    Out->CfgVpMask |= 1u << W->Vp;
    if (W->Scanning != 0u) {
      Out->WaitVpMask |= 1u << W->Vp;
    }
    Closed++;
  }
  return Closed;
}

// VopMmuFaultTest 的候选空闲 Esmart 窗口。值 2 固定第二个口的 ESMART0（AXI0，组 0，读目录项无效的 0x3FC00000）；
// 值 1 优先选 Cluster 桌面窗口之下的底槽 Esmart（不盖桌面），桌面仍在 Esmart 时退选同口的光标 Esmart（仅在它未启用时
// 才由规划放行）。取值不是 1、2，或这一口没有可选的空闲窗口时返回 0。
uint32_t
RkgDispCalcVopMmuFaultTestWin (uint32_t SwitchVal, uint32_t Port, uint32_t DeskWin)
{
  if (SwitchVal == RKG_DISP_FAULTTEST_SWITCH2) {
    return (Port == RKG_DISP_PORT1) ? RKG_DISP_WIN_ESMART0 : 0u;
  }
  if (SwitchVal != RKG_DISP_FAULTTEST_SWITCH1) {
    return 0u;
  }
  if (Port == RKG_DISP_PORT0) {
    if (DeskWin == RKG_DISP_WIN_CLUSTER2) {
      return RKG_DISP_WIN_ESMART2;
    }
    if (DeskWin == RKG_DISP_WIN_ESMART2) {
      return RKG_DISP_WIN_ESMART3;
    }
    return 0u;
  }
  if (Port == RKG_DISP_PORT1) {
    if (DeskWin == RKG_DISP_WIN_CLUSTER1) {
      return RKG_DISP_WIN_ESMART0;
    }
    if (DeskWin == RKG_DISP_WIN_ESMART0) {
      return RKG_DISP_WIN_ESMART1;
    }
    return 0u;
  }
  return 0u;
}

uint32_t
RkgDispCalcVopMmuFaultTestPlan (uint32_t SwitchVal, uint32_t MmuReady, uint32_t AlreadyDone, uint32_t Port,
                                uint32_t PortScanning, uint32_t DeskWin, uint32_t CandidateWinEn,
                                RKG_DISP_FAULTTEST_PLAN *Out)
{
  static const RKG_DISP_FAULTTEST_PLAN Zero = { 0u };
  RKG_DISP_WIN_GEOM                    Geom;
  RKG_DISP_LAYER_WIN                   Lw;
  uint32_t                             Win;
  uint32_t                             Iova;

  if (Out != NULL) {
    *Out = Zero;
  }
  if (Out == NULL || (SwitchVal != RKG_DISP_FAULTTEST_SWITCH1 && SwitchVal != RKG_DISP_FAULTTEST_SWITCH2) ||
      MmuReady == 0u || AlreadyDone != 0u || Port >= RKG_DISP_PORT_COUNT || PortScanning == 0u || CandidateWinEn != 0u) {
    return 0u;
  }
  Win = RkgDispCalcVopMmuFaultTestWin(SwitchVal, Port, DeskWin);
  if (Win == 0u || RkgDispCalcLayerWindow(Win, &Lw) == 0u) {
    return 0u;
  }
  Iova = (SwitchVal == RKG_DISP_FAULTTEST_SWITCH2) ? RKG_DISP_FAULTTEST_IOVA2 : RKG_DISP_FAULTTEST_IOVA;
  RkgDispCalcGeomIdentity(16u, 16u, 64u, &Geom);
  Out->OpenCount = RkgDispCalcLayerWindowWrites(Win, Iova, &Geom, Out->OpenWrites, RKG_DISP_LAYER_WRITES);
  if (Out->OpenCount == 0u) {
    *Out = Zero;
    return 0u;
  }
  Out->Run = 1u;
  Out->Win = Win;
  Out->Iova = Iova;
  Out->CloseCount = 2u;
  Out->CloseWrites[0].Off = Lw.Offset + RKG_DISP_WIN_REGION0_CTRL_OFF;
  Out->CloseWrites[0].Mask = RKG_DISP_LAYER_WIN_EN | RKG_DISP_LAYER_UV_SWAP;
  Out->CloseWrites[0].Val = 0u;
  Out->CloseWrites[1].Off = Lw.Offset + RKG_DISP_WIN_CTRL0_OFF;
  Out->CloseWrites[1].Mask = 0x00000001u;
  Out->CloseWrites[1].Val = 0u;
  return 1u;
}

// =====================================================================================================================
// 连接变化队列（WDDM 2.2 起的连接变化模型；docs/display/monitors/connector-change/）
// 条目、合并、编号、出队与每目标的"最后给出的状态"都在这里；内核侧（dispout_hpd.c）只加锁、调系统回调与写日志。
// 依据：系统按编号最小取最老的一条、队列空时驱动必须返回 STATUS_ALREADY_COMPLETE、系统不校验编号
// （docs/external/dxgkrnl/connection-change.md 的"系统怎样把队列取空"）。
// =====================================================================================================================

// 状态属于哪一类：显示器类（0x8～0xA）与链路配置类（0xC～0xE）之外的状态一律不收（本驱动不产生目标类）。
static uint32_t
RkgDispCalcCchgClassOf (uint32_t Status)
{
  if (Status >= RKG_DISP_CCHG_ST_MON_DISCONNECTED && Status <= RKG_DISP_CCHG_ST_MON_CONNECTED) {
    return RKG_DISP_CCHG_CLASS_MONITOR;
  }
  if (Status >= RKG_DISP_CCHG_ST_LINK_STARTED && Status <= RKG_DISP_CCHG_ST_LINK_SUCCEEDED) {
    return RKG_DISP_CCHG_CLASS_LINK;
  }
  return RKG_DISP_CCHG_CLASS_NONE;
}

// 空队列：待取 0 条，编号从 1 起，每目标的记录都是"还没入过队"（LastId 全 0）。
void
RkgDispCalcCchgInit (RKG_DISP_CCHG_QUEUE *Q)
{
  uint32_t Target;
  uint32_t Class;

  if (Q == NULL) {
    return;
  }
  Q->Count = 0u;
  Q->NextId = 1u;
  for (Target = 0u; Target < RKG_DISP_TGT_COUNT; Target++) {
    for (Class = 0u; Class < RKG_DISP_CCHG_CLASS_COUNT; Class++) {
      Q->LastStatus[Target][Class] = RKG_DISP_CCHG_ST_UNINITIALIZED;
      Q->LastId[Target][Class] = 0u;
    }
  }
}

// 入队一条。目标号必须在 0～2、状态必须在两类之内，否则回拒绝码且不动队列、不加编号。
// 合并：同一目标、同一类已有待取条目时删去旧的，新条目取新编号排到队尾；取走的条目不参与合并。合并之后
// 待取最多 6 条（3 个目标 × 2 类），所以容量 8 不会满。*OutId 给这一条的编号。
uint32_t
RkgDispCalcCchgPush (RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Status, uint32_t LinkTargetType,
                     uint64_t *OutId)
{
  RKG_DISP_CCHG_ENTRY *Entry;
  uint32_t             Class;
  uint32_t             i;
  uint32_t             j;

  if (OutId != NULL) {
    *OutId = 0u;
  }
  if (Q == NULL || Target >= RKG_DISP_TGT_COUNT) {
    return RKG_DISP_CCHG_REJ_TARGET;
  }
  Class = RkgDispCalcCchgClassOf(Status);
  if (Class == RKG_DISP_CCHG_CLASS_NONE) {
    return RKG_DISP_CCHG_REJ_STATUS;
  }
  for (i = 0u; i < Q->Count && i < RKG_DISP_CCHG_CAPACITY; i++) {
    if (Q->Entry[i].Target == Target && RkgDispCalcCchgClassOf(Q->Entry[i].Status) == Class) {
      for (j = i + 1u; j < Q->Count && j < RKG_DISP_CCHG_CAPACITY; j++) {
        Q->Entry[j - 1u] = Q->Entry[j];
      }
      Q->Count--;
      break;
    }
  }
  if (Q->Count >= RKG_DISP_CCHG_CAPACITY) {
    return RKG_DISP_CCHG_REJ_FULL;
  }
  if (Q->NextId == 0u) {
    Q->NextId = 1u;                            // 防御：没初始化过的队列也从 1 起（系统要求编号非零）
  }
  Entry = &Q->Entry[Q->Count];
  Entry->Id = Q->NextId;
  Entry->Target = Target;
  Entry->Status = Status;
  Entry->Reserved = 0u;
  Entry->LinkTargetType = LinkTargetType;
  Q->Count++;
  Q->LastStatus[Target][Class] = Status;
  Q->LastId[Target][Class] = Q->NextId;
  if (OutId != NULL) {
    *OutId = Q->NextId;
  }
  Q->NextId++;
  return RKG_DISP_CCHG_OK;
}

// 出队：取编号最小的待取条目并从队列删去，返回 1；队列空时返回 0，调用方据此返回 STATUS_ALREADY_COMPLETE。
uint32_t
RkgDispCalcCchgPop (RKG_DISP_CCHG_QUEUE *Q, RKG_DISP_CCHG_ENTRY *Out)
{
  uint32_t Best = 0u;
  uint32_t i;

  if (Q == NULL || Q->Count == 0u || Q->Count > RKG_DISP_CCHG_CAPACITY) {
    return 0u;
  }
  for (i = 1u; i < Q->Count; i++) {
    if (Q->Entry[i].Id < Q->Entry[Best].Id) {
      Best = i;
    }
  }
  if (Out != NULL) {
    *Out = Q->Entry[Best];
  }
  for (i = Best + 1u; i < Q->Count; i++) {
    Q->Entry[i - 1u] = Q->Entry[i];
  }
  Q->Count--;
  return 1u;
}

// 某目标某一类最后入队的条目（出队不改它）。返回 1 = 有记录，*OutStatus 与 *OutId 已填；返回 0 = 还没有入过队。
uint32_t
RkgDispCalcCchgLast (const RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Class, uint32_t *OutStatus,
                     uint64_t *OutId)
{
  if (OutStatus != NULL) {
    *OutStatus = RKG_DISP_CCHG_ST_UNINITIALIZED;
  }
  if (OutId != NULL) {
    *OutId = 0u;
  }
  if (Q == NULL || Target >= RKG_DISP_TGT_COUNT || Class >= RKG_DISP_CCHG_CLASS_COUNT ||
      Q->LastId[Target][Class] == 0u) {
    return 0u;
  }
  if (OutStatus != NULL) {
    *OutStatus = Q->LastStatus[Target][Class];
  }
  if (OutId != NULL) {
    *OutId = Q->LastId[Target][Class];
  }
  return 1u;
}

// 设置时序的输出借用连接变化的编号：链路配置类不入队，只在每目标记录里出现。该目标"最后给出的链路状态"存在且与
// 本次相同就抄那一条的编号，否则用队列的同一个计数器取一个新编号并记进记录（编号非零）。返回这条路径要填的编号；
// 队列或目标号无效、状态不在链路配置类（0xC～0xE）之内时返回 0。调用方持 CchgLock，且只传 0xE 与 0xD。
uint64_t
RkgDispCalcCchgLinkId (RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Status)
{
  if (Q == NULL || Target >= RKG_DISP_TGT_COUNT || Status < RKG_DISP_CCHG_ST_LINK_STARTED ||
      Status > RKG_DISP_CCHG_ST_LINK_SUCCEEDED) {
    return 0u;
  }
  if (Q->LastId[Target][RKG_DISP_CCHG_CLASS_LINK] != 0u &&
      Q->LastStatus[Target][RKG_DISP_CCHG_CLASS_LINK] == Status) {
    return Q->LastId[Target][RKG_DISP_CCHG_CLASS_LINK];
  }
  if (Q->NextId == 0u) {
    Q->NextId = 1u;                            // 防御：没初始化过的队列也从 1 起（系统要求编号非零）
  }
  Q->LastStatus[Target][RKG_DISP_CCHG_CLASS_LINK] = Status;
  Q->LastId[Target][RKG_DISP_CCHG_CLASS_LINK] = Q->NextId;
  return Q->NextId++;
}

// 输出回填之后某条路径的 ConnectionStatus 再次落到 0xD（第一个口唤醒失败、第一个口仍未点亮）：把该目标的
// "最后给出的链路状态"记录写成实际给出的状态与这条路径这次用的编号，下一次同一路径抄到的才是同一个号。
// 链路状态仍不入队，这里只改记录。调用方持 CchgLock；目标号无效或编号为 0 时不动记录。
void
RkgDispCalcCchgLinkSet (RKG_DISP_CCHG_QUEUE *Q, uint32_t Target, uint32_t Status, uint64_t Id)
{
  if (Q == NULL || Target >= RKG_DISP_TGT_COUNT || Id == 0u) {
    return;
  }
  Q->LastStatus[Target][RKG_DISP_CCHG_CLASS_LINK] = Status;
  Q->LastId[Target][RKG_DISP_CCHG_CLASS_LINK] = Id;
}

// 这一条状态要不要入队（"与上次相同不报"的判据）：补报（ENABLEHPD）与上报汇口共用，还没报过的一律报。
uint32_t
RkgDispCalcCchgNeedsQueue (uint32_t HaveLast, uint32_t LastStatus, uint32_t Status)
{
  if (HaveLast == 0u) {
    return 1u;
  }
  return (LastStatus != Status) ? 1u : 0u;
}

// 连接态（非 0 = 接上）对应的显示器状态。
uint32_t
RkgDispCalcCchgMonStatus (uint32_t Reported)
{
  return (Reported != 0u) ? RKG_DISP_CCHG_ST_MON_CONNECTED : RKG_DISP_CCHG_ST_MON_DISCONNECTED;
}

// 子设备 UID 对应的接口类型，与 RkgDispQueryChildRelations 报给系统的子设备类型同源：UID 2 是 DP，其余是 HDMI。
// 越界的 UID 返回 0（这样的条目会被 RkgDispCalcCchgPush 拒掉，取不到这里）。
uint32_t
RkgDispCalcCchgLinkType (uint32_t Uid)
{
  if (Uid >= RKG_DISP_TGT_COUNT) {
    return 0u;
  }
  return (Uid == RKG_DISP_TGT_DP) ? RKG_DISP_CCHG_VOT_DP_EXTERNAL : RKG_DISP_CCHG_VOT_HDMI;
}

// 日志用的状态名（SDK 的 DXGK_CONNECTION_STATUS 名称）；枚举外的值返回 "unknown"。
const char *
RkgDispCalcCchgStatusName (uint32_t Status)
{
  switch (Status) {
    case RKG_DISP_CCHG_ST_UNINITIALIZED:    return "ConnectionStatusUninitialized";
    case 4u:                                return "TargetStatusDisconnected";
    case 5u:                                return "TargetStatusConnected";
    case 6u:                                return "TargetStatusJoined";
    case RKG_DISP_CCHG_ST_MON_DISCONNECTED: return "MonitorStatusDisconnected";
    case RKG_DISP_CCHG_ST_MON_UNKNOWN:      return "MonitorStatusUnknown";
    case RKG_DISP_CCHG_ST_MON_CONNECTED:    return "MonitorStatusConnected";
    case RKG_DISP_CCHG_ST_LINK_STARTED:     return "LinkConfigurationStarted";
    case RKG_DISP_CCHG_ST_LINK_FAILED:      return "LinkConfigurationFailed";
    case RKG_DISP_CCHG_ST_LINK_SUCCEEDED:   return "LinkConfigurationSucceeded";
    default:                                return "unknown";
  }
}

// 日志用的探测控制类型名；0 是 UNINITIALIZED，1～4 之外的其它值返回 "unknown"。
const char *
RkgDispCalcCchgDetectTypeName (uint32_t Type)
{
  switch (Type) {
    case RKG_DISP_CCHG_DDCT_UNINITIALIZED: return "UNINITIALIZED";
    case RKG_DISP_CCHG_DDCT_POLLONE:       return "POLLONE";
    case RKG_DISP_CCHG_DDCT_POLLALL:       return "POLLALL";
    case RKG_DISP_CCHG_DDCT_ENABLEHPD:     return "ENABLEHPD";
    case RKG_DISP_CCHG_DDCT_DISABLEHPD:    return "DISABLEHPD";
    default:                               return "unknown";
  }
}

// 日志用的拒绝原因名。
const char *
RkgDispCalcCchgDetectWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_CCHG_WHY_TYPE:        return "the type is not 1 to 4 (POLLONE, POLLALL, ENABLEHPD, DISABLEHPD)";
    case RKG_DISP_CCHG_WHY_POLL_TARGET: return "the POLLONE target was not reported by QueryChildRelations";
    case RKG_DISP_CCHG_WHY_POLL_OFF:    return "a poll was requested while the notifications are off";
    default:                            return "no reason";
  }
}

// 探测控制的判定次序：类型 → 通知开关 → 目标号。返回 0 = STATUS_SUCCESS，1 = STATUS_INVALID_PARAMETER；
// 动作码与拒绝原因经出参给出（*OutWalk 为 1 = 调用方要遍历报过的目标、按当前连接态补报）。
// 首次启用与之后的启用在纯函数里不做区分：调用方按每目标"最后给出的显示器状态"判，没报过的一律报。
uint32_t
RkgDispCalcCchgDetect (uint32_t Type, uint32_t Target, uint32_t HpdOn, uint32_t ReportedMask, uint32_t *OutAction,
                       uint32_t *OutWalk, uint32_t *OutWhy)
{
  if (OutAction != NULL) {
    *OutAction = RKG_DISP_CCHG_DETECT_NONE;
  }
  if (OutWalk != NULL) {
    *OutWalk = 0u;
  }
  if (OutWhy != NULL) {
    *OutWhy = RKG_DISP_CCHG_WHY_NONE;
  }
  if (Type == RKG_DISP_CCHG_DDCT_ENABLEHPD) {
    if (OutAction != NULL) {
      *OutAction = RKG_DISP_CCHG_DETECT_ENABLE;
    }
    if (OutWalk != NULL) {
      *OutWalk = 1u;
    }
    return 0u;
  }
  if (Type == RKG_DISP_CCHG_DDCT_DISABLEHPD) {
    if (OutAction != NULL) {
      *OutAction = RKG_DISP_CCHG_DETECT_DISABLE;
    }
    return 0u;
  }
  if (Type == RKG_DISP_CCHG_DDCT_POLLONE || Type == RKG_DISP_CCHG_DDCT_POLLALL) {
    if (HpdOn == 0u) {
      if (OutWhy != NULL) {
        *OutWhy = RKG_DISP_CCHG_WHY_POLL_OFF;
      }
      return 1u;
    }
    if (Type == RKG_DISP_CCHG_DDCT_POLLONE && (Target >= 32u || (ReportedMask & (1u << Target)) == 0u)) {
      if (OutWhy != NULL) {
        *OutWhy = RKG_DISP_CCHG_WHY_POLL_TARGET;
      }
      return 1u;
    }
    if (OutAction != NULL) {
      *OutAction = RKG_DISP_CCHG_DETECT_POLL;
    }
    return 0u;
  }
  if (OutWhy != NULL) {
    *OutWhy = RKG_DISP_CCHG_WHY_TYPE;
  }
  return 1u;
}

// 上报汇口的动作：接口没挂走子设备状态回调；挂着时通知关着只记待报，与最后给出的状态相同则不报，其余入队。
uint32_t
RkgDispCalcCchgIndicate (uint32_t Hooked, uint32_t HpdOn, uint32_t HaveLast, uint32_t LastStatus, uint32_t Status)
{
  if (Hooked == 0u) {
    return RKG_DISP_CCHG_ACT_CHILD;
  }
  if (HpdOn == 0u) {
    return RKG_DISP_CCHG_ACT_PENDING;
  }
  if (RkgDispCalcCchgNeedsQueue(HaveLast, LastStatus, Status) == 0u) {
    return RKG_DISP_CCHG_ACT_SAME;
  }
  return RKG_DISP_CCHG_ACT_QUEUE;
}

// ENABLEHPD 时一个目标要补报的状态：待报位已置时用关闭期间记下的那个状态，否则用本次锁外采样换算出来的状态。
// 待报状态比采样值新：一次翻转可能正好落在采样与取锁之间，那一路上报只置了待报位，不按它补报就丢这一次翻转。
uint32_t
RkgDispCalcCchgEnablePick (uint32_t PendingSet, uint32_t PendingStatus, uint32_t Sampled)
{
  return (PendingSet != 0u) ? PendingStatus : Sampled;
}

// 系统要求轮询（POLLONE、POLLALL，例如显示设置里的"检测"）之后那一拍的核对，只供日志：报过的每个目标，把这一拍
// 采完之后的连接态（ConnectedMask 的同号位）与该目标最后给出的显示器状态比。回不同的目标位：从没给出过显示器
// 状态的目标也算不同（系统还不知道它）；只看显示器类，链路配置类的记录不算。*OutGivenOn 写最后给出的是
// MonitorStatusConnected 的目标位。队列为 NULL 时报过的目标全算不同。调用方持 CchgLock。
uint32_t
RkgDispCalcCchgPollDiff (const RKG_DISP_CCHG_QUEUE *Q, uint32_t ReportedMask, uint32_t ConnectedMask,
                         uint32_t *OutGivenOn)
{
  uint32_t Differ = 0u;
  uint32_t GivenOn = 0u;
  uint32_t LastStatus = 0u;
  uint32_t i;

  for (i = 0u; i < RKG_DISP_TGT_COUNT; i++) {
    uint32_t Bit = 1u << i;

    if ((ReportedMask & Bit) == 0u) {
      continue;
    }
    if (RkgDispCalcCchgLast(Q, i, RKG_DISP_CCHG_CLASS_MONITOR, &LastStatus, NULL) == 0u) {
      Differ |= Bit;
      continue;
    }
    if (LastStatus == RKG_DISP_CCHG_ST_MON_CONNECTED) {
      GivenOn |= Bit;
    }
    if (RkgDispCalcCchgNeedsQueue(1u, LastStatus, RkgDispCalcCchgMonStatus(ConnectedMask & Bit)) != 0u) {
      Differ |= Bit;
    }
  }
  if (OutGivenOn != NULL) {
    *OutGivenOn = GivenOn;
  }
  return Differ;
}

// 连接变化开关与 SetTimings 的挂接结论合成挂不挂：取值非 0 且 SetTimings 挂着才挂。两路联动是本项目的约束
// （系统只要求两个槽位都非空），理由见 docs/display/monitors/connector-change/design.md 的"开关与挂接条件"。
uint32_t
RkgDispCalcConnChangeHook (uint32_t Switch, uint32_t SetTimingsHooked)
{
  return (Switch != 0u && SetTimingsHooked != 0u) ? 1u : 0u;
}

// ---- 显示引擎复位（纯函数） ----
// 文档：DSP-TOP-RST（docs/display/topology/display-reset/）。
// 内核的 RkgDispEngineReset 执行这里给的判定与步骤表；两者都不访问硬件、不持锁，任意 IRQL 可调。复位只做 VOP2 的
// AXI 主口：瑞芯微内核在最后一个口停用时先停 dma、分离 IOMMU，再做 "Reset AXI to get a clean state"
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c 的 vop2_crtc_atomic_disable]。寄存器总线与各视频端口像素
// 时钟的复位位不动：前者会清空全部寄存器，后者挂着手正用的 HDMI 像素时钟。
// 判定次序（一处拒绝不再看后面）：没有显示上下文 → 蓝屏之后 → 超时恢复进行中 → 另一次复位进行中 → Cluster 域关着
// （PwrPdOff）→ 执行。前四支拒绝的理由：没有显示上下文时没有可复位的寄存器；蓝屏之后显示已交给系统的蓝屏路径；超时恢复自己会
// 重建显示状态；互锁标志被占说明上一次复位还没做完。第 5 支不访问硬件：Cluster 域关着（PwrPdOff）时两个口都关着，点亮路径
// 先开域，再重新写窗口与光标。

// 两个口的帧长换成等提交位自清的上限：2 帧向上取整到 ms，帧长未知（0）时取 50 ms。VOP2 在帧起点取走影子寄存器并
// 自清提交位，2 帧跨过一个完整的帧间隔；50 ms 比 60 Hz 的两帧（34 ms）与 50 Hz 的两帧（40 ms）都长。
static uint32_t
RkgDispCalcResetWaitMs (uint32_t Period100ns)
{
  if (Period100ns == 0u) {
    return RKG_DISP_RST_WAIT_UNKNOWN_MS;
  }
  return (2u * Period100ns + 9999u) / 10000u;
}

// EngineResetPlan：判定次序与步骤表写进 Out，返回 1 = Out 填好；In 或 Out 为空返回 0、Out 不动。
//   结论码与 DDI 的返回值：前四支拒绝返回 STATUS_UNSUCCESSFUL，POWERED_DOWN 与 RUN 返回 STATUS_SUCCESS。
//   步骤表：缺口 2 的条件是任一口或目标 2 在出图（LitMask 的位 = 目标号）；缺口 3、7 的条件是 IOMMU 在用。其余
//   步骤恒在，顺序即设计给的执行次序。Code 不是 RUN 时 StepCount、Steps、WaitMs 全为 0，调用方一步都不做。
//   等待上限按各口自己的帧长算，两口不同模式时各用一个值。
uint32_t
RkgDispCalcEngineResetPlan (const RKG_DISP_RST_IN *In, RKG_DISP_RST_PLAN *Out)
{
  uint32_t N = 0u;
  uint32_t K;

  if (In == NULL || Out == NULL) {
    return 0u;
  }
  if (In->HaveDisp == 0u || In->GpuDisplay == 0u || In->VopMapped == 0u) {
    Out->Code = RKG_DISP_RST_NO_DISPLAY;
  } else if (In->Bugcheck != 0u) {
    Out->Code = RKG_DISP_RST_BUGCHECK;
  } else if (In->TdrActive != 0u) {
    Out->Code = RKG_DISP_RST_TDR_ACTIVE;
  } else if (In->ResetActive != 0u) {
    Out->Code = RKG_DISP_RST_BUSY;
  } else if (In->PoweredDown != 0u) {
    Out->Code = RKG_DISP_RST_POWERED_DOWN;
  } else {
    Out->Code = RKG_DISP_RST_RUN;
  }
  // 拒绝的四支（0～3）返回 STATUS_UNSUCCESSFUL，POWERED_DOWN 与 RUN 返回 STATUS_SUCCESS。
  Out->Status = (Out->Code <= RKG_DISP_RST_BUSY) ? RKG_DISP_RST_STATUS_FAIL : RKG_DISP_RST_STATUS_OK;
  Out->StepCount = 0u;
  for (K = 0u; K < RKG_DISP_RST_STEP_MAX; K++) {
    Out->Steps[K] = 0u;
  }
  for (K = 0u; K < RKG_DISP_PORT_COUNT; K++) {
    Out->WaitMs[K] = 0u;
  }
  if (Out->Code != RKG_DISP_RST_RUN) {
    return 1u;
  }
  Out->Steps[N++] = RKG_DISP_RST_STEP_HOLD;
  if ((In->LitMask & RKG_DISP_TGT_MASK_ALL) != 0u) {
    Out->Steps[N++] = RKG_DISP_RST_STEP_PORTS;
  }
  if (In->IommuOn != 0u) {
    Out->Steps[N++] = RKG_DISP_RST_STEP_IOMMU_OFF;
  }
  Out->Steps[N++] = RKG_DISP_RST_STEP_READ;
  Out->Steps[N++] = RKG_DISP_RST_STEP_AXI;
  Out->Steps[N++] = RKG_DISP_RST_STEP_COMPARE;
  if (In->IommuOn != 0u) {
    Out->Steps[N++] = RKG_DISP_RST_STEP_IOMMU_ON;
  }
  Out->Steps[N++] = RKG_DISP_RST_STEP_RELIGHT;
  Out->Steps[N++] = RKG_DISP_RST_STEP_VERDICT;
  for (K = 0u; K < RKG_DISP_PORT_COUNT; K++) {
    Out->WaitMs[K] = RkgDispCalcResetWaitMs(In->Period100ns[K]);
  }
  Out->StepCount = N;
  return 1u;
}

// EngineResetName：结论码的英文名（日志用）。表外的值回 "not a reset decision value"。
const char *
RkgDispCalcEngineResetName (uint32_t Code)
{
  switch (Code) {
    case RKG_DISP_RST_NO_DISPLAY:
      return "no display context or the vop2 block is not mapped";
    case RKG_DISP_RST_BUGCHECK:
      return "the display was handed to the bugcheck path";
    case RKG_DISP_RST_TDR_ACTIVE:
      return "a timeout recovery is in progress";
    case RKG_DISP_RST_BUSY:
      return "another display engine reset is in progress";
    case RKG_DISP_RST_POWERED_DOWN:
      return "the cluster power domains are off, only the pending planes are cleared";
    case RKG_DISP_RST_RUN:
      return "run";
    default:
      return "not a reset decision value";
  }
}

// EngineResetStepName：步骤码的英文名（日志用）。表外的值回 "not a reset step value"。
const char *
RkgDispCalcEngineResetStepName (uint32_t Step)
{
  switch (Step) {
    case RKG_DISP_RST_STEP_HOLD:
      return "hold the lock and mark the reset";
    case RKG_DISP_RST_STEP_PORTS:
      return "stop the lit outputs and wait for the commit bits";
    case RKG_DISP_RST_STEP_IOMMU_OFF:
      return "stop the vop2 iommu";
    case RKG_DISP_RST_STEP_READ:
      return "read the registers before the reset";
    case RKG_DISP_RST_STEP_AXI:
      return "reset the vop2 axi master";
    case RKG_DISP_RST_STEP_COMPARE:
      return "compare the registers after the reset";
    case RKG_DISP_RST_STEP_IOMMU_ON:
      return "attach the vop2 iommu again";
    case RKG_DISP_RST_STEP_RELIGHT:
      return "relight the outputs";
    case RKG_DISP_RST_STEP_VERDICT:
      return "check the outputs after the relight";
    default:
      return "not a reset step value";
  }
}

// EngineResetKept：复位前后的五项逐项比较。返回 1 = 全相同；ChangedMask 的 bit k = 第 k 项不同（编号见
// RKG_DISP_RST_RB_*）。任一组为空返回 0、ChangedMask 清 0；ChangedMask 为空时仍比较、只不写出掩码。
// AXI 复位之后寄存器是否保留没有文档，以这组读回为准：不同的项写一行 W，不判失败。
uint32_t
RkgDispCalcEngineResetKept (const uint32_t Before[RKG_DISP_RST_RB_COUNT],
                            const uint32_t After[RKG_DISP_RST_RB_COUNT], uint32_t *ChangedMask)
{
  uint32_t Mask = 0u;
  uint32_t K;

  if (ChangedMask != NULL) {
    *ChangedMask = 0u;
  }
  if (Before == NULL || After == NULL) {
    return 0u;
  }
  for (K = 0u; K < RKG_DISP_RST_RB_COUNT; K++) {
    if (Before[K] != After[K]) {
      Mask |= 1u << K;
    }
  }
  if (ChangedMask != NULL) {
    *ChangedMask = Mask;
  }
  return (Mask == 0u) ? 1u : 0u;
}

// EngineResetSaveOff：第 Index 项要在复位之前读下、重新点亮之前写回的 VOP2 偏移；Index 越界返回 0xFFFFFFFF。
//   SYS_CTRL 块的 19 项在前（DSP_INFACE_CTRL 排在 DSP_INFACE_EN 之前：分频先到位，接口使能再生效），OVERLAY 块
//   0x600～0x6F8 在后。不收的 SYS_CTRL 寄存器与原因：0x000 提交位（重新点亮按口写；同一寄存器的 bit15 全局提交使能由
//   RkgDispCalcEngineResetRestoreWrites 的第一笔单独置 1，不按读下的值写回，读下的值里还有未自清的提交位）、0x004
//   版本（只读）、0x00C 窗口提交位、0x034 窗口电源域（由 F0 的上电函数逐位打开并轮询）、0x040～0x04C 回写（写回只在
//   0xE10 的锁内打开，锁外恒关；复位也不保存与写回）、0x060～0x06C 状态（只读）、0x080 起的中断使能、清除与状态
//   （重新点亮入口按镜像重设）。
uint32_t
RkgDispCalcEngineResetSaveOff (uint32_t Index)
{
  static const uint32_t Sys[RKG_DISP_RST_SAVE_SYS_COUNT] = {
    0x008u,  // AUTO_GATING_CTRL_IMD：各接口像素时钟与自动门控
    0x010u,  // AXI_CTRL0_IMD
    0x014u,  // AXI_HURRY_CTRL0_IMD
    0x018u,  // AXI_HURRY_CTRL1_IMD
    0x01Cu,  // AXI_OUTSTANDING_CTRL0_IMD
    0x024u,  // AXI_LUT_CTRL_IMD：Gamma 与 3D 表的取数
    0x02Cu,  // DSP_INFACE_CTRL：各接口的像素时钟分频
    0x028u,  // DSP_INFACE_EN：接口使能与 VP 选择
    0x030u,  // DSP_INFACE_POL：同步极性、bit28 立即生效、[31:30] 同步口
    0x038u,  // VAR_FREQ_CTRL_IMD
    0x03Cu,  // MMU_RADDR_RANGE
    0x050u,  // OTP_WIN_EN_IMD
    0x054u,  // OTP_MIRR_CTRL_IMD
    0x058u,  // LUT_PORT_SEL：Gamma 表选口
    0x05Cu,  // POWER_STABLE_CTRL：窗口电源域上电的稳定计数
    0x070u,  // LINE_FLAG0
    0x074u,  // LINE_FLAG1
    0x078u,  // LINE_FLAG2
    0x07Cu,  // LINE_FLAG3
  };

  if (Index < RKG_DISP_RST_SAVE_SYS_COUNT) {
    return Sys[Index];
  }
  if (Index < RKG_DISP_RST_SAVE_COUNT) {
    return RKG_DISP_RST_SAVE_OVL_FIRST + 4u * (Index - RKG_DISP_RST_SAVE_SYS_COUNT);
  }
  return 0xFFFFFFFFu;
}

// EngineResetRestore：按复位前后的五项读回与复位前的出图掩码（bit0 第一个口、bit1 第二个口）给出重新点亮之前的恢复
//   动作。规则：
//   1. 复位之后 SYS_PD_CTRL 里有关着的窗口电源域（bit0～3、bit7）→ PD_ON。复位只在 Cluster 域开着（PwrPdOff 为 0）
//      时执行，此时五个域都应开着；上一次复位留下的关着的域（复位前就已关着）同样打开。
//   2. 五项里有任一项变化（寄存器被恢复为缺省值）→ REGS。五项全同时寄存器保留，不写回。
//   3. 复位前在出图的口、它的 VTOTAL_VS_END 变了 → PORT0 / PORT1（时序要由重新点亮入口重写）。
//   次序固定为 PD_ON、REGS、PORT0、PORT1，全部在第 8 步重新点亮之前（Step = RKG_DISP_RST_STEP_RELIGHT）。任一指针为空返回 0、
//   Out 不动；其余返回 1。
uint32_t
RkgDispCalcEngineResetRestore (const uint32_t Before[RKG_DISP_RST_RB_COUNT], const uint32_t After[RKG_DISP_RST_RB_COUNT],
                               uint32_t LitMask, RKG_DISP_RST_RESTORE *Out)
{
  uint32_t Changed = 0u;

  if (Before == NULL || After == NULL || Out == NULL) {
    return 0u;
  }
  Out->Step = RKG_DISP_RST_STEP_RELIGHT;
  Out->Count = 0u;
  Out->PdOnMask = After[RKG_DISP_RST_RB_SYS_PD_CTRL] & RKG_DISP_PD_MASK_ALL;
  (void)RkgDispCalcEngineResetKept(Before, After, &Changed);
  if (Out->PdOnMask != 0u) {
    Out->Actions[Out->Count++] = RKG_DISP_RST_ACT_PD_ON;
  }
  if (Changed != 0u) {
    Out->Actions[Out->Count++] = RKG_DISP_RST_ACT_REGS;
  }
  if ((LitMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0u && (Changed & (1u << RKG_DISP_RST_RB_VP2_TOTAL)) != 0u) {
    Out->Actions[Out->Count++] = RKG_DISP_RST_ACT_PORT0;
  }
  if ((LitMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0u && (Changed & (1u << RKG_DISP_RST_RB_VP1_TOTAL)) != 0u) {
    Out->Actions[Out->Count++] = RKG_DISP_RST_ACT_PORT1;
  }
  return 1u;
}

// EngineResetRestoreWrites：把复位前读下的 RKG_DISP_RST_SAVE_COUNT 项（下标与 RkgDispCalcEngineResetSaveOff 相同）排成
//   写回的写组，回笔数（RKG_DISP_RST_RESTORE_WRITES）；Saved 或 W 为空、Cap 不够时返回 0、一笔不写。次序：
//   0. CFG_DONE = RKG_DISP_VOP2_CFG_DONE_GLB_EN_SET：全局提交使能 bit15 与它的写掩码位，不带任何提交位。复位把 bit15
//      清成 0，不置回时之后各口的提交不生效；参考在复位之后的下一次启用里同样先置它（vop2_initial）
//      [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5572]。
//   1. DSP_INFACE_POL = 读下的值 | bit28：接口寄存器立即生效。复位后它是 0、同步口是 VP0，VP0 待机时下面两笔永远不生效。
//   2. OVL_CTRL = 读下的值 | bit28：层序与端口归属立即生效，不等某个视频端口的帧同步（几个口此刻都在待机）。
//   3. 其余各项按表的次序写读下的值。
//   4. OVL_CTRL、DSP_INFACE_POL 各写回读下的值：此后两个立即生效位与复位前相同，本驱动的层序与接口路径按复位前的口径运行。
//   立即生效位的先置与瑞芯微内核、EDK2 的初始化相同 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:5582-5603]。
uint32_t
RkgDispCalcEngineResetRestoreWrites (const uint32_t Saved[RKG_DISP_RST_SAVE_COUNT], RKG_DISP_BASE_WRITE *W, uint32_t Cap)
{
  uint32_t IfPol = 0u;
  uint32_t OvlCtrl = 0u;
  uint32_t N = 0u;
  uint32_t I;
  uint32_t Off;

  if (Saved == NULL || W == NULL || Cap < RKG_DISP_RST_RESTORE_WRITES) {
    return 0u;
  }
  for (I = 0u; I < RKG_DISP_RST_SAVE_COUNT; I++) {
    Off = RkgDispCalcEngineResetSaveOff(I);
    if (Off == RKG_DISP_VOP2_DSP_IF_POL) {
      IfPol = Saved[I];
    } else if (Off == RKG_DISP_VOP2_OVL_CTRL) {
      OvlCtrl = Saved[I];
    }
  }
  W[N].Off = RKG_DISP_VOP2_CFG_DONE;
  W[N++].Val = RKG_DISP_VOP2_CFG_DONE_GLB_EN_SET;
  W[N].Off = RKG_DISP_VOP2_DSP_IF_POL;
  W[N++].Val = IfPol | RKG_DISP_VOP2_DSP_IF_POL_CFG_DONE_IMD;
  W[N].Off = RKG_DISP_VOP2_OVL_CTRL;
  W[N++].Val = OvlCtrl | RKG_DISP_VOP2_OVL_CTRL_REGDONE_IMD;
  for (I = 0u; I < RKG_DISP_RST_SAVE_COUNT; I++) {
    Off = RkgDispCalcEngineResetSaveOff(I);
    if (Off == RKG_DISP_VOP2_DSP_IF_POL || Off == RKG_DISP_VOP2_OVL_CTRL) {
      continue;
    }
    W[N].Off = Off;
    W[N++].Val = Saved[I];
  }
  W[N].Off = RKG_DISP_VOP2_OVL_CTRL;
  W[N++].Val = OvlCtrl;
  W[N].Off = RKG_DISP_VOP2_DSP_IF_POL;
  W[N++].Val = IfPol;
  return N;
}

// EngineResetActName：恢复动作码的英文名（日志用）。表外的值回 "not a restore action value"。
const char *
RkgDispCalcEngineResetActName (uint32_t Act)
{
  switch (Act) {
    case RKG_DISP_RST_ACT_PD_ON:
      return "power on the window power domains";
    case RKG_DISP_RST_ACT_REGS:
      return "write back the vop2 global registers";
    case RKG_DISP_RST_ACT_PORT0:
      return "port 0 timing cleared, the relight runs the mode switch";
    case RKG_DISP_RST_ACT_PORT1:
      return "port 1 timing cleared, the relight lights it from the applied mode";
    default:
      return "not a restore action value";
  }
}

// ---- 显示控制器电源组件（纯函数） ----
// 文档：DSP-TOP-PWR（docs/display/topology/display-power/）。
// 内核的 RkgDispPwrRelease 用 RkgDispPwrAllOff 判"两个口与目标 2 都不需要硬件"；关停最后一个出帧的口时由
// RkgDispCalcPwrPdOffPlan 判关不关四个 Cluster 域、写什么、按什么次序；开电的逐笔写入由 RkgDispCalcPwrPdOnWrites
// 给出；F1 时只按 RkgDispCalcPwrF1Verdict 记录域的状态；点亮之前取不取活跃引用、在哪个线程取由
// RkgDispCalcPwrEnsureDecide 判。这些函数都不访问硬件、不持锁，任意 IRQL 可调。常量与结构在 dispout_calc.h 的同名一节。

// PwrEnsureDecide：点亮之前对显示组件活跃引用的处置（RKG_DISP_PWR_ENSURE_*）。Reported = 报告了显示组件
//   （DisplayRtpm 为 1），Started / Stopped = 收到电源管理的 STARTED / STOPPED，Held = 驱动持有一次引用，Ctx =
//   RKG_DISP_PWR_CTX_*，AdapterDown = 适配器已进 D3、还没有回 D0（D3 分支置 1，回 D0 的入口清 0）。判定次序：
//   没报告 → SKIP（开关为 0，任何上下文都与没有本组件时相同）；在回 D0 推迟的点亮的工作项里且 AdapterDown → DROP；
//   没 STARTED 或已 STOPPED → SKIP（此时不调任何运行时电源回调）；已持有 → HELD；在电源 IRP 或 F 状态 DDI 里 →
//   DEFER；其余 → TAKE。DROP 排在报告了组件之后的各项之前：适配器不在 D0 时工作项既不能写显示寄存器，也不能调阻塞的
//   Active（激活要等下一次 D0，而下一次 D0 的电源 IRP 要取同一把 PwrLock，两边互相等待）；已持有引用或已 STOPPED
//   也不例外。下一次回 D0 重新排工作项。
//   DEFER 的理由：组件级电源管理只在设备处于 D0 时进行 [参考: ext-src/ms-ddi-pofx-setpowerstate/
//   component-level-power-management.md:32]，回 D0 的电源 IRP 返回之前设备还不在 D0；dxgkrnl 的回调以阻塞方式激活
//   组件 [参考: ext-src/ms-ddi-pofx-setpowerstate/nf-wdm-pofxactivatecomponent.md:106]，在 IRP 里调它就与 D0 互相
//   等待。F 状态 DDI 的说明页对同类情形写明在它返回之前不调该回调
//   [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddisetpowercomponentfstate.md]。
uint32_t
RkgDispCalcPwrEnsureDecide (uint32_t Reported, uint32_t Started, uint32_t Stopped, uint32_t Held, uint32_t Ctx,
                            uint32_t AdapterDown)
{
  if (Reported == 0u) {
    return RKG_DISP_PWR_ENSURE_SKIP;
  }
  if (Ctx == RKG_DISP_PWR_CTX_UP_WORK && AdapterDown != 0u) {
    return RKG_DISP_PWR_ENSURE_DROP;
  }
  if (Started == 0u || Stopped != 0u) {
    return RKG_DISP_PWR_ENSURE_SKIP;
  }
  if (Held != 0u) {
    return RKG_DISP_PWR_ENSURE_HELD;
  }
  if (Ctx == RKG_DISP_PWR_CTX_POWER_IRP || Ctx == RKG_DISP_PWR_CTX_FSTATE) {
    return RKG_DISP_PWR_ENSURE_DEFER;
  }
  return RKG_DISP_PWR_ENSURE_TAKE;
}

// PwrAllOff：两个口都不需要硬件、目标 2 没有点亮、没有复位在进行时返回 1，其余返回 0。一个口不需要硬件指它已关停、
//   没有接显示器、或没有点亮——三者任一成立即不再驱动窗口（没接显示器时即使点亮标志还是旧值，也没有可驱动的接收端；
//   接着显示器但没点亮时窗口不在取数，F1 的核对只查使能位）。入参为空返回 0。
uint32_t
RkgDispPwrAllOff (const RKG_DISP_PD_OFF_IN *In)
{
  uint32_t K;

  if (In == NULL) {
    return 0u;
  }
  if (In->Tgt2Lit != 0u || In->ResetHold != 0u) {
    return 0u;
  }
  for (K = 0u; K < RKG_DISP_PORT_COUNT; K++) {
    if (In->Port[K].Off == 0u && In->Port[K].Connected != 0u && In->Port[K].Lit != 0u) {
      return 0u;                                       // 这个口接着显示器且在点亮：要硬件
    }
  }
  return 1u;
}

// PwrPdOffPlan：关停最后一个仍在出帧的口时，在写待机之前关哪些 Cluster 域、写什么、按什么次序。In 为空或 Out 为空回
//   0、Out 不动；其余返回 1 并填 Out。整次的判定次序：
//   1. 没有报告显示组件 → NOT_REPORTED：不动电源域（开关为 0 时与没有本功能时相同）。
//   2. 本口已不出帧（读回在待机，或没有像素时钟）→ NO_FRAME：关电位要等帧起点才生效，没有帧起点就永远不生效。
//   3. 另一个视频端口仍在出帧 → OTHER_LIVE：域关着时窗口块路径一律跳过，另一个口还要用它们。
//   逐域（先 Cluster1～3，再父域 Cluster0）：
//   a. 状态位已是 1 → ALREADY。
//   b. 窗口所挂的视频端口（OVL_PORT_SEL 的字段）不是本口的 → OTHER_VP：本口的帧起点不会让它生效
//      [参考: rockchip_drm_vop2.c:2303-2316 vop2_power_domain_can_off_by_vsync、2424-2440]。
//   c. 窗口 WIN_EN 读回为 1 → WIN_ON。
//   d. 父域另要求三个子域都已关或在这一笔里关，否则 → CHILD_ON（父域在子域之后放 [参考: rockchip_drm_vop2.c:2415-2446]）。
//   e. 否则 WRITE。
//   有域要写时 Action 为 WRITE：Value = 读回值 | 要关的位，ESMART 位清 0（PD_ESMART 保持打开），其余位（DSC 两域等）
//   不变；次序是写 SYS_PD_CTRL、本口 CFG_DONE、轮询这些位的状态为 1、写待机。没有要写的域时，四个都已关为 ALREADY，
//   否则为 KEPT。
uint32_t
RkgDispCalcPwrPdOffPlan (const RKG_DISP_PD_OFF_STATE *In, RKG_DISP_PD_OFF_PLAN *Out)
{
  static const uint32_t Order[RKG_DISP_PD_CLUSTERS] = { RKG_DISP_PD_DOMAIN_CLUSTER1, RKG_DISP_PD_DOMAIN_CLUSTER2,
                                                        RKG_DISP_PD_DOMAIN_CLUSTER3, RKG_DISP_PD_DOMAIN_CLUSTER0 };
  uint32_t Gate = RKG_DISP_PDOFF_WRITE;
  uint32_t Off = 0u;
  uint32_t Done = 0u;   // 已关或这一笔关的域
  uint32_t I;
  uint32_t D;
  uint32_t Bit;

  if (In == NULL || Out == NULL) {
    return 0u;
  }
  for (I = 0u; I < RKG_DISP_PDOFF_STEP_MAX; I++) {
    Out->Steps[I] = 0u;
  }
  for (D = 0u; D < RKG_DISP_PD_CLUSTERS; D++) {
    Out->Owner[D] = (In->PortSel >> RKG_DISP_VOP2_OVL_PORT_OWNER_SHIFT(D)) & RKG_DISP_VOP2_OVL_PORT_OWNER_MASK;
  }
  Out->Value = In->PdCtrl;
  Out->OffMask = 0u;
  Out->StatusMask = 0u;
  Out->N = 0u;
  if (In->Reported == 0u) {
    Gate = RKG_DISP_PDOFF_NOT_REPORTED;
  } else if (In->PortLive == 0u) {
    Gate = RKG_DISP_PDOFF_NO_FRAME;
  } else if (In->OtherLive != 0u) {
    Gate = RKG_DISP_PDOFF_OTHER_LIVE;
  }
  if (Gate != RKG_DISP_PDOFF_WRITE) {
    for (D = 0u; D < RKG_DISP_PD_CLUSTERS; D++) {
      Out->Why[D] = Gate;
    }
    Out->Action = Gate;
    return 1u;
  }
  for (I = 0u; I < RKG_DISP_PD_CLUSTERS; I++) {
    D = Order[I];
    Bit = 1u << D;
    if ((In->Status & (1u << (RKG_DISP_PD_STATUS_BASE + D))) != 0u) {
      Out->Why[D] = RKG_DISP_PDOFF_ALREADY;
      Done |= Bit;
    } else if (Out->Owner[D] != In->Vp) {
      Out->Why[D] = RKG_DISP_PDOFF_OTHER_VP;
    } else if ((In->ClusterWinOn & Bit) != 0u) {
      Out->Why[D] = RKG_DISP_PDOFF_WIN_ON;
    } else if (D == RKG_DISP_PD_DOMAIN_CLUSTER0 &&
               (Done & (RKG_DISP_PD_CLUSTER_MASK & ~Bit)) != (RKG_DISP_PD_CLUSTER_MASK & ~Bit)) {
      Out->Why[D] = RKG_DISP_PDOFF_CHILD_ON;
    } else {
      Out->Why[D] = RKG_DISP_PDOFF_WRITE;
      Off |= Bit;
      Done |= Bit;
    }
  }
  if (Off == 0u) {
    Out->Action = (Done == RKG_DISP_PD_CLUSTER_MASK) ? RKG_DISP_PDOFF_ALREADY : RKG_DISP_PDOFF_KEPT;
    return 1u;
  }
  Out->Action = RKG_DISP_PDOFF_WRITE;
  Out->OffMask = Off;
  Out->Value = (In->PdCtrl | Off) & ~RKG_DISP_PD_ESMART_BIT;
  Out->StatusMask = Off << RKG_DISP_PD_STATUS_BASE;
  Out->Steps[0] = RKG_DISP_PDOFF_STEP_WRITE;
  Out->Steps[1] = RKG_DISP_PDOFF_STEP_CFGDONE;
  Out->Steps[2] = RKG_DISP_PDOFF_STEP_POLL;
  Out->Steps[3] = RKG_DISP_PDOFF_STEP_STANDBY;
  Out->N = RKG_DISP_PDOFF_STEP_MAX;
  return 1u;
}

// PwrPdOffName：关 Cluster 域结论的英文名（日志用）。表外的值返回 "unknown"。
const char *
RkgDispCalcPwrPdOffName (uint32_t Action)
{
  switch (Action) {
    case RKG_DISP_PDOFF_WRITE:
      return "switched off with the cfg_done of this port";
    case RKG_DISP_PDOFF_ALREADY:
      return "already off";
    case RKG_DISP_PDOFF_OTHER_LIVE:
      return "another video port is still outputting";
    case RKG_DISP_PDOFF_NO_FRAME:
      return "this video port is not outputting, a power down would never take effect";
    case RKG_DISP_PDOFF_WIN_ON:
      return "the cluster window is still enabled";
    case RKG_DISP_PDOFF_NOT_REPORTED:
      return "the display power component is not reported";
    case RKG_DISP_PDOFF_OTHER_VP:
      return "the cluster window is attached to another video port, whose frame start would be needed";
    case RKG_DISP_PDOFF_CHILD_ON:
      return "a child cluster domain stays on, the parent cluster 0 cannot go off first";
    case RKG_DISP_PDOFF_KEPT:
      return "no cluster domain can be switched off";
    default:
      return "unknown";
  }
}

// PwrPdOnWrites：开电的五笔，写进 Out（容量 RKG_DISP_PD_ON_WRITES），回笔数。Cur 是此刻的 SYS_PD_CTRL 读回值，只用作
//   与窗口电源域无关的位的底值：五笔按 CLUSTER0、1、2、3、ESMART 的次序逐位清 0（父域 CLUSTER0 最先开），每一笔都写，
//   不因读回已是 0 跳过。理由：读回是生效值，一笔已写、没等到帧起点的关电请求读不出来，跳过就留着它；写 0 立即生效，
//   重写一遍不改变已开的域。Out 为空返回 0。
uint32_t
RkgDispCalcPwrPdOnWrites (uint32_t Cur, RKG_DISP_PD_WRITE *Out)
{
  static const uint32_t OnOrder[RKG_DISP_PD_ON_WRITES] = { RKG_DISP_PD_DOMAIN_CLUSTER0, RKG_DISP_PD_DOMAIN_CLUSTER1,
                                                          RKG_DISP_PD_DOMAIN_CLUSTER2, RKG_DISP_PD_DOMAIN_CLUSTER3,
                                                          RKG_DISP_PD_DOMAIN_ESMART };
  uint32_t V = Cur;
  uint32_t I;

  if (Out == NULL) {
    return 0u;
  }
  for (I = 0u; I < RKG_DISP_PD_ON_WRITES; I++) {
    V &= ~(1u << OnOrder[I]);
    Out[I].Domain = OnOrder[I];
    Out[I].Value = V;
    Out[I].StatusBit = 1u << (RKG_DISP_PD_STATUS_BASE + OnOrder[I]);
  }
  return RKG_DISP_PD_ON_WRITES;
}

// PwrF1Verdict：F1 时四个 Cluster 域的状态，只按 SYS_STATUS0 的 bit8～11 判（读回的 SYS_PD_CTRL 是生效值，与状态位
//   说的是同一件事，日志另写）。四位都是 1 → OFF；都是 0 → ON；其余 → PARTIAL。
uint32_t
RkgDispCalcPwrF1Verdict (uint32_t Status)
{
  uint32_t S = Status & RKG_DISP_PD_CLUSTER_STAT;

  if (S == RKG_DISP_PD_CLUSTER_STAT) {
    return RKG_DISP_PWRF1_OFF;
  }
  return (S == 0u) ? RKG_DISP_PWRF1_ON : RKG_DISP_PWRF1_PARTIAL;
}

// PwrF1VerdictName：F1 判定的英文名（日志用）。表外的值返回 "unknown"。
const char *
RkgDispCalcPwrF1VerdictName (uint32_t Verdict)
{
  switch (Verdict) {
    case RKG_DISP_PWRF1_OFF:
      return "the cluster power domains are off";
    case RKG_DISP_PWRF1_ON:
      return "the cluster power domains are on";
    case RKG_DISP_PWRF1_PARTIAL:
      return "only some cluster power domains are off";
    default:
      return "unknown";
  }
}

// ---- 每口的就绪结论（RkgDispCalcReadyLine） -------------------------------------------------------------------
// 输入是事件结束时已经读到的事实（端口、是否就绪、用时、步骤、连接、扫描、EDID 与两种模式），组装一行结论。
// 纯函数文件不能用 RtlStringCchPrintfA，这里用一个有界游标自己拼：超出容量时截断，结尾总有 NUL。
// 结论行与 Escape 0xE0E 的字段一一对应，判据只读这一行与 gpudiag ports，不解析别的日志去推断。

typedef struct _RKG_DISP_STR {
  char    *Buf;
  uint32_t Cap;
  uint32_t Len;
} RKG_DISP_STR;

static void
RkgDispStrAppend (RKG_DISP_STR *S, const char *Text)
{
  if (Text == NULL) {
    return;
  }
  while (*Text != '\0') {
    if (S->Len + 1u < S->Cap) {
      S->Buf[S->Len++] = *Text;
    }
    Text++;
  }
  if (S->Cap != 0u) {
    S->Buf[S->Len] = '\0';
  }
}

// 无符号十进制定点。0 也写一位数字。缓冲不足时按上面的规则截断。
static void
RkgDispStrAppendU (RKG_DISP_STR *S, uint32_t Value)
{
  char     Digits[11];
  uint32_t N = 0u;

  do {
    Digits[N++] = (char)('0' + (Value % 10u));
    Value /= 10u;
  } while (Value != 0u && N < sizeof(Digits));
  while (N != 0u) {
    char One[2];
    One[0] = Digits[--N];
    One[1] = '\0';
    RkgDispStrAppend(S, One);
  }
}

// 接收端名：只收可打印 ASCII，最多 RKG_DISP_READY_NAME_CHARS - 1 个字符；空串写 unknown。
// 名字来自 EDID 的 0xFC 描述符，坏字节换成 '?'，不把控制字符写进日志。
static void
RkgDispStrAppendName (RKG_DISP_STR *S, const char *Name, uint32_t HasEdid)
{
  uint32_t N = 0u;

  if (HasEdid == 0u || Name == NULL || Name[0] == '\0') {
    RkgDispStrAppend(S, "unknown");
    return;
  }
  while (Name[N] != '\0' && N + 1u < RKG_DISP_READY_NAME_CHARS) {
    char C = Name[N];
    char One[2];
    One[0] = ((C >= 0x20) && (C < 0x7F)) ? C : '?';
    One[1] = '\0';
    RkgDispStrAppend(S, One);
    N++;
  }
}

// 一个模式写 <w>x<h>@<hz>；没有点亮（宽或高为 0）时写 none。
static void
RkgDispStrAppendMode (RKG_DISP_STR *S, uint32_t W, uint32_t H, uint32_t Hz)
{
  if (W == 0u || H == 0u) {
    RkgDispStrAppend(S, "none");
    return;
  }
  RkgDispStrAppendU(S, W);
  RkgDispStrAppend(S, "x");
  RkgDispStrAppendU(S, H);
  RkgDispStrAppend(S, "@");
  RkgDispStrAppendU(S, Hz);
}

// 步骤名（结论行、gpudiag ports 与日志共用）。表外的值返回 "unknown"。
const char *
RkgDispCalcReadyStepName (uint32_t Step)
{
  switch (Step) {
    case RKGPU_DISP_READY_STEP_NONE:
      return "none";
    case RKGPU_DISP_READY_STEP_CONNECT:
      return "connect";
    case RKGPU_DISP_READY_STEP_APPLY:
      return "apply";
    case RKGPU_DISP_READY_STEP_BIND:
      return "bind";
    default:
      return "unknown";
  }
}

// ReadyLine：按 RKG_DISP_READY_IN 组装一行结论，回写出的字符数（不含 NUL）。Out 为空或 OutChars 为 0 时只返回 0；
// 缓冲不够时截断并仍以 NUL 结尾。格式见 dispout_calc.h 的"每口的就绪结论"。
uint32_t
RkgDispCalcReadyLine (const RKG_DISP_READY_IN *In, char *Out, uint32_t OutChars)
{
  RKG_DISP_STR S;
  const char  *Scan;

  if (In == NULL || Out == NULL || OutChars == 0u) {
    return 0u;
  }
  S.Buf = Out;
  S.Cap = OutChars;
  S.Len = 0u;
  Out[0] = '\0';
  Scan = (In->Connected == 0u) ? "not connected" : ((In->ScanOk != 0u) ? "scan ok" : "scan not ok");
  RkgDispStrAppend(&S, "port ");
  RkgDispStrAppendU(&S, In->Port);
  if (In->Ready != 0u) {
    RkgDispStrAppend(&S, ": ready in ");
    RkgDispStrAppendU(&S, In->ElapsedMs);
    RkgDispStrAppend(&S, " ms (receiver ");
  } else {
    RkgDispStrAppend(&S, ": not ready: ");
    RkgDispStrAppend(&S, RkgDispCalcReadyStepName(In->Step));
    RkgDispStrAppend(&S, " ");
    RkgDispStrAppend(&S, (In->Reason != NULL) ? In->Reason : "no reason recorded");
    RkgDispStrAppend(&S, " (receiver ");
  }
  RkgDispStrAppendName(&S, In->Receiver, In->HasEdid);
  RkgDispStrAppend(&S, ", preferred ");
  if (In->HasEdid != 0u) {
    RkgDispStrAppendMode(&S, In->PreferredW, In->PreferredH, In->PreferredHz);
  } else {
    RkgDispStrAppend(&S, "none");
  }
  RkgDispStrAppend(&S, ", committed ");
  RkgDispStrAppendMode(&S, In->CommittedW, In->CommittedH, In->CommittedHz);
  RkgDispStrAppend(&S, ", ");
  RkgDispStrAppend(&S, Scan);
  RkgDispStrAppend(&S, ")");
  return S.Len;
}

// ---- 画面回读的几何与写值（DSP-SCAN-WB-PLAN） -----------------------------------------------------------------------
// 写回的输出宽度按厂商的规则取 min(源宽, 1920) 并向下取 16 的倍数；源高超过 1080 时隔行丢，输出高为源高的一半。
// 因子照厂商的 vop2_scale_factor（BILI_SCL_DN 的双线性缩小，再逐次减一修正），只缩小不放大；不缩放时 0。
// [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:3447-3480（vop2_scale_factor）、:4560-4590（宽度对齐与
//  y 丢行）、:4459-4481（max_output 1920×1080）；ext-src/rockchip-kernel-vop2/rockchip_vop2_reg.c:1158-1180
//  （写回位表与 fifo_depth = 1920*4/16）]

// 宽度向下取 16 的倍数。
static uint32_t
RkgDispWbAlign16 (uint32_t Width)
{
  return Width & ~15u;
}

// 双线性缩小的因子。Dst 不小于 Src 时不缩放，返回 0；Dst 小于 2 时按 2 算避免除零（同厂商的 workaround）。
static uint32_t
RkgDispWbScaleFactor (uint32_t Src, uint32_t Dst)
{
  uint32_t Fac;
  uint32_t Iter;

  if (Dst >= Src || Dst < 2u) {
    return 0u;
  }
  Fac = (uint32_t)(((uint64_t)(Src - 1u) << 12) / (uint64_t)(Dst - 1u));
  for (Iter = 0u; Iter < 100u; Iter++) {
    if (((uint64_t)Fac * (uint64_t)(Dst - 1u)) >> 12 < (uint64_t)(Src - 1u)) {
      break;
    }
    Fac--;
  }
  return Fac;
}

// 算出一次取帧的几何与写值。拒绝原因码与英文名见 dispout_wb.h。出参先清零，拒绝时调用方拿到的是一份空计划。
uint32_t
RkgDispCalcWbPlan (uint32_t VpId, uint32_t SrcW, uint32_t SrcH, uint32_t Polarity, uint32_t Calib,
                   RKG_DISP_WB_PLAN *Plan)
{
  uint32_t OutW;
  uint32_t OutH;
  uint32_t ScaleX;
  uint32_t ThrowY;
  uint32_t Factor;
  uint32_t FifoThold;
  uint32_t XscaleBit;

  if (Plan == NULL) {
    return RKG_DISP_WB_BAD_ARG;
  }
  Plan->Vp = 0u;
  Plan->OutW = 0u;
  Plan->OutH = 0u;
  Plan->Stride = 0u;
  Plan->Bytes = 0u;
  Plan->ScaleX = 0u;
  Plan->ThrowY = 0u;
  Plan->ThrowMode = 0u;
  Plan->Factor = 0u;
  Plan->FifoThold = 0u;
  Plan->WbCtrl0 = 0u;
  Plan->XspdFactor = 0u;
  Plan->LutPortSel = 0u;
  Plan->LutPortSelMask = RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK;

  if (VpId > RKG_DISP_VP3) {
    return RKG_DISP_WB_BAD_PORT;
  }
  // 极性未定时不取帧：1:1 时要写 bit7 = 1（TRM 读法）还是 0（厂商读法）也取决于结论。
  if (Polarity != RKG_DISP_WB_POL_VENDOR && Polarity != RKG_DISP_WB_POL_TRM) {
    return RKG_DISP_WB_POLARITY;
  }

  if (Calib != 0u) {
    // 校准只在宽度不超过 1920 的口上做：两种读法下写出的字节数都不超过 1920×1080×4，落在缓冲里。
    if (SrcW > RKG_DISP_WB_MAX_WIDTH) {
      return RKG_DISP_WB_CALIB_WIDE;
    }
    OutW = RkgDispWbAlign16(SrcW / 2u);
  } else {
    OutW = RkgDispWbAlign16((SrcW < RKG_DISP_WB_MAX_WIDTH) ? SrcW : RKG_DISP_WB_MAX_WIDTH);
  }
  if (OutW == 0u) {
    return RKG_DISP_WB_SIZE;
  }

  if (SrcH > RKG_DISP_WB_MAX_HEIGHT) {
    OutH = SrcH / 2u;
    ThrowY = 1u;
  } else {
    OutH = SrcH;
    ThrowY = 0u;
  }
  if (OutH == 0u || OutH > RKG_DISP_WB_MAX_HEIGHT) {
    return RKG_DISP_WB_SIZE;
  }

  // 宽度被对齐到 16 的倍数而变小，同样算缩放：硬件要按因子给出这一宽度。
  ScaleX = (OutW < SrcW) ? 1u : 0u;
  Factor = (ScaleX != 0u) ? RkgDispWbScaleFactor(SrcW, OutW) : 0u;
  if (Factor > (RKG_DISP_VOP2_WB_FACTOR_MASK >> RKG_DISP_VOP2_WB_FACTOR_SHIFT)) {
    return RKG_DISP_WB_SIZE;   // 因子字段只有 14 位，超出说明这条时序不是写回能写出的尺寸
  }

  FifoThold = OutW * RKG_DISP_WB_BYTES_PER_PIXEL / 16u;
  if (FifoThold > RKG_DISP_VOP2_WB_FIFO_MAX) {
    FifoThold = RKG_DISP_VOP2_WB_FIFO_MAX;
  }
  // bit7 的两种读法：厂商读法缩放时 1、不缩放时 0；TRM 读法缩放时 0、不缩放时 1。
  XscaleBit = (Polarity == RKG_DISP_WB_POL_VENDOR) ? ScaleX : (ScaleX ^ 1u);

  Plan->Vp = VpId;
  Plan->OutW = OutW;
  Plan->OutH = OutH;
  Plan->Stride = OutW * RKG_DISP_WB_BYTES_PER_PIXEL;
  Plan->Bytes = Plan->Stride * OutH;
  Plan->ScaleX = ScaleX;
  Plan->ThrowY = ThrowY;
  Plan->ThrowMode = 0u;      // 丢奇数行
  Plan->Factor = Factor;
  Plan->FifoThold = FifoThold;
  Plan->WbCtrl0 = RKG_DISP_VOP2_WB_CTRL0_AXI_IDS | RKG_DISP_VOP2_WB_CTRL0_EN |
                  RKG_DISP_VOP2_WB_CTRL0_FMT_ARGB888 |
                  ((ScaleX != 0u) ? RKG_DISP_VOP2_WB_CTRL0_XSCALE : 0u) |
                  ((ThrowY != 0u) ? RKG_DISP_VOP2_WB_CTRL0_YTHROW_EN : 0u) |
                  ((Plan->ThrowMode != 0u) ? RKG_DISP_VOP2_WB_CTRL0_YTHROW_MODE : 0u);
  // 校准请求的假设是厂商读法：缩放时 bit7 写 1。结论未定时调用方传 RKG_DISP_WB_POL_VENDOR 做这一次请求。
  if (XscaleBit == 0u) {
    Plan->WbCtrl0 &= ~RKG_DISP_VOP2_WB_CTRL0_XSCALE;
  } else {
    Plan->WbCtrl0 |= RKG_DISP_VOP2_WB_CTRL0_XSCALE;
  }
  Plan->XspdFactor = ((Factor << RKG_DISP_VOP2_WB_FACTOR_SHIFT) & RKG_DISP_VOP2_WB_FACTOR_MASK) |
                     (FifoThold & RKG_DISP_VOP2_WB_FIFO_MASK);
  Plan->LutPortSel = VpId;
  Plan->LutPortSelMask = RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK;
  return RKG_DISP_WB_OK;
}

// LUT_PORT_SEL 的 [9:8] 写为视频端口号，其余位原样。与 Gamma 的选口（[13:12]）同一种读改写，互不影响。
uint32_t
RkgDispCalcWbLutPortSel (uint32_t Old, uint32_t VpId)
{
  if (VpId > RKG_DISP_VP3) {
    return Old;
  }
  return (Old & ~RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK) |
         ((VpId << RKG_DISP_VOP2_LUT_PORT_SEL_WB_SHIFT) & RKG_DISP_VOP2_LUT_PORT_SEL_WB_MASK);
}

// 写回的提交值：bit14（带写掩码）与 bit15 之外加写回所选端口自己的提交位；PORT_SYS 再加该口的 sys 提交位。
//   厂商打开写回靠本口提交 [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:16629-16631、2241-2270]。
//   PORT_SYS 不是厂商写法（厂商的保留面分支先写 SYS_WIN_REG_CFG_DONE、不带端口位，:2250-2256），只供诊断开关打开时试。
uint32_t
RkgDispCalcWbCommit (uint32_t VpId, uint32_t Mode)
{
  uint32_t Val;

  if (VpId > RKG_DISP_VP3) {
    return 0u;
  }
  Val = RKG_DISP_VOP2_CFG_DONE_WB | RKG_DISP_VOP2_CFG_DONE_PORT(VpId);
  if (Mode == RKG_DISP_WB_COMMIT_PORT) {
    return Val;
  }
  if (Mode == RKG_DISP_WB_COMMIT_PORT_SYS) {
    return Val | RKG_DISP_VOP2_CFG_DONE_SYS(VpId);
  }
  return 0u;
}

// 装填写表：次序照厂商 vop2_wb_commit——选口最先（立即生效），两个地址、因子、WB_CTRL0（使能在这一笔里）、
//   wb_dma_finish_and_en，最后是本口的提交值。CbCr 地址停在取帧缓冲里最大一帧之后（RKG_DISP_WB_UV_GUARD_OFF），
//   不留复位值 0：0 在 vop_mmu 的保护区里，CbCr 通道一写就是页错误（开发板实测 iova 0 写缺页）。厂商每次提交都写
//   yrgb_mst 与 uv_mst [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:4793-4851]。Enable = 0 的预装填
//   让地址先于使能进生效寄存器，执行层核对装上了才打开。
uint32_t
RkgDispCalcWbArmWrites (const RKG_DISP_WB_PLAN *Plan, uint32_t SelOld, uint32_t FreqOld, uint32_t Enable,
                        uint32_t Mode, RKG_DISP_WIN_WRITE *Out, uint32_t Max)
{
  uint32_t I;
  uint32_t Commit;

  if (Plan == NULL || Out == NULL || Max < RKG_DISP_WB_ARM_WRITES || Plan->WbCtrl0 == 0u) {
    return 0u;
  }
  Commit = RkgDispCalcWbCommit(Plan->Vp, Mode);
  if (Commit == 0u) {
    return 0u;
  }
  Out[0].Off = RKG_DISP_VOP2_LUT_PORT_SEL;
  Out[0].Val = RkgDispCalcWbLutPortSel(SelOld, Plan->Vp);
  Out[1].Off = RKG_DISP_VOP2_WB_YRGB_MST;
  Out[1].Val = (uint32_t)RKG_VOPMMU_WB_BASE;
  Out[2].Off = RKG_DISP_VOP2_WB_CBR_MST;
  Out[2].Val = (uint32_t)RKG_VOPMMU_WB_BASE + RKG_DISP_WB_UV_GUARD_OFF;
  Out[3].Off = RKG_DISP_VOP2_WB_XSPD_FACTOR;
  Out[3].Val = Plan->XspdFactor;
  Out[4].Off = RKG_DISP_VOP2_WB_CTRL0;
  Out[4].Val = (Enable != 0u) ? Plan->WbCtrl0 : (Plan->WbCtrl0 & ~RKG_DISP_VOP2_WB_CTRL0_EN);
  Out[5].Off = RKG_DISP_VOP2_VAR_FREQ_CTRL;
  Out[5].Val = (Enable != 0u) ? (FreqOld | RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH) : FreqOld;
  Out[6].Off = RKG_DISP_VOP2_CFG_DONE;
  Out[6].Val = Commit;
  for (I = 0u; I < RKG_DISP_WB_ARM_WRITES; I++) {
    Out[I].Mask = RKG_DISP_LAYER_ANY;
  }
  return RKG_DISP_WB_ARM_WRITES;
}

// 关闭写表：照厂商 vop2_wb_disable 的三笔——使能清 0、wb_dma_finish_and_en 换回原值、只写 bit14 的提交值
//   [参考: ext-src/rockchip-kernel-vop2/rockchip_drm_vop2.c:17248-17256]。VAR_FREQ_CTRL 的其余位取当前值。
uint32_t
RkgDispCalcWbOffWrites (const RKG_DISP_WB_PLAN *Plan, uint32_t FreqNow, uint32_t FreqOld, RKG_DISP_WIN_WRITE *Out,
                        uint32_t Max)
{
  uint32_t I;

  if (Plan == NULL || Out == NULL || Max < RKG_DISP_WB_OFF_WRITES || Plan->WbCtrl0 == 0u) {
    return 0u;
  }
  Out[0].Off = RKG_DISP_VOP2_WB_CTRL0;
  Out[0].Val = Plan->WbCtrl0 & ~RKG_DISP_VOP2_WB_CTRL0_EN;
  Out[1].Off = RKG_DISP_VOP2_VAR_FREQ_CTRL;
  Out[1].Val = (FreqNow & ~RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH) | (FreqOld & RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH);
  Out[2].Off = RKG_DISP_VOP2_CFG_DONE;
  Out[2].Val = RKG_DISP_VOP2_CFG_DONE_WB;
  for (I = 0u; I < RKG_DISP_WB_OFF_WRITES; I++) {
    Out[I].Mask = RKG_DISP_LAYER_ANY;
  }
  return RKG_DISP_WB_OFF_WRITES;
}

// 取帧期间关掉写回的自动门控（bit31 总开关与 bit11 写回 aclk），结束后只把这两位换回原值。其余位取当前值：0x008 同时
//   管各接口的像素时钟使能，取帧期间别处改过的位不被盖回旧值。
uint32_t
RkgDispCalcWbAutoGating (uint32_t Now, uint32_t Old, uint32_t Hold)
{
  if (Hold != 0u) {
    return Now & ~RKG_DISP_WB_GATING_MASK;
  }
  return (Now & ~RKG_DISP_WB_GATING_MASK) | (Old & RKG_DISP_WB_GATING_MASK);
}

// 打开写回之前核对地址、因子与 WB_CTRL0 的 [9:1] 已进生效寄存器。比较的期望值取预装填写表本身，与实际写下去的值只有
//   一份来源。四项各记一个状态：0 = 表里没有，1 = 相同，2 = 不同；四项都是 1 才算装上。
uint32_t
RkgDispCalcWbLatched (const RKG_DISP_WIN_WRITE *Prime, uint32_t N, uint32_t YrgbNow, uint32_t CbrNow,
                      uint32_t Ctrl0Now, uint32_t XspdNow)
{
  uint32_t I;
  uint32_t HaveY = 0u;
  uint32_t HaveC = 0u;
  uint32_t HaveX = 0u;
  uint32_t HaveW = 0u;

  if (Prime == NULL || N != RKG_DISP_WB_ARM_WRITES) {
    return RKG_DISP_WB_NOT_LATCHED;
  }
  for (I = 0u; I < N; I++) {
    if (Prime[I].Off == RKG_DISP_VOP2_WB_YRGB_MST) {
      HaveY = (Prime[I].Val == YrgbNow) ? 1u : 2u;
    } else if (Prime[I].Off == RKG_DISP_VOP2_WB_CBR_MST) {
      HaveC = (Prime[I].Val == CbrNow) ? 1u : 2u;
    } else if (Prime[I].Off == RKG_DISP_VOP2_WB_XSPD_FACTOR) {
      HaveX = (Prime[I].Val == XspdNow) ? 1u : 2u;
    } else if (Prime[I].Off == RKG_DISP_VOP2_WB_CTRL0) {
      HaveW = ((Prime[I].Val & RKG_DISP_WB_CTRL0_LATCH_MASK) == (Ctrl0Now & RKG_DISP_WB_CTRL0_LATCH_MASK)) ? 1u : 2u;
    }
  }
  return (HaveY == 1u && HaveC == 1u && HaveX == 1u && HaveW == 1u) ? RKG_DISP_WB_OK : RKG_DISP_WB_NOT_LATCHED;
}

// 校准结论：尾段全是哨兵（Written 为 0）是厂商读法（bit7 = 1 表示缩放，只写半宽帧）；尾段全被写（Written
//   等于 TailWords）是 TRM 读法（bit7 = 1 表示关闭缩放，按源宽写出整帧）；其余（含没有尾段字）两种都不是。
uint32_t
RkgDispCalcWbCalibVerdict (uint32_t TailWords, uint32_t TailWritten)
{
  if (TailWords == 0u || TailWritten > TailWords) {
    return RKG_DISP_WB_CALIB_NEITHER;
  }
  if (TailWritten == 0u) {
    return RKG_DISP_WB_CALIB_VENDOR;
  }
  if (TailWritten == TailWords) {
    return RKG_DISP_WB_CALIB_TRM;
  }
  return RKG_DISP_WB_CALIB_NEITHER;
}

// 尾段区间：期望字节数之后、核对终点之前，按 32 位字核。终点在校准请求时是整帧末尾（SrcW * OutH * 4），
//   在常规取帧时是 CbCr 停放处的起点（RKG_DISP_WB_UV_GUARD_OFF）。两个输入都要是 4 的倍数；期望大于终点时没有可核的区间。输入不合格或越界时清零并返回 0。
uint32_t
RkgDispCalcWbTailCheck (uint32_t ExpectedBytes, uint32_t EndBytes, RKG_DISP_WB_TAIL *Out)
{
  if (Out == NULL) {
    return 0u;
  }
  Out->Offset = 0u;
  Out->Bytes = 0u;
  if ((ExpectedBytes & 3u) != 0u || (EndBytes & 3u) != 0u || ExpectedBytes > EndBytes) {
    return 0u;
  }
  Out->Offset = ExpectedBytes;
  Out->Bytes = EndBytes - ExpectedBytes;
  return 1u;
}

// ---- 取帧序列（DSP-SCAN-WB-RUN） -----------------------------------------------------------------------------------
// 寄存器序列放在这里，驱动（dispout_wb.c）与主机单测各接一套钩子：单测用假寄存器钉住"没装上不打开""缺省不试备用写法"
//   "打开没生效就关闭""超时走关闭""写回关上之后才改回 vp_id"与三个读改写寄存器的复原。次序与理由见 dispout_wb.h。

// 帧开始之后读一份：dsp_vcnt、CFG_DONE 与四个写回寄存器（生效值）。
static void
RkgDispWbFsRead (const RKG_DISP_WB_HOOKS *H, void *Ctx, uint32_t Vp, RKG_DISP_WB_FS_READ *F)
{
  F->Vcnt = (H->Read(Ctx, RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp)) >> RKG_DISP_VOP2_VCNT_SHIFT) & RKG_DISP_VOP2_VCNT_MASK;
  F->Done = H->Read(Ctx, RKG_DISP_VOP2_CFG_DONE);
  F->Ctrl0 = H->Read(Ctx, RKG_DISP_VOP2_WB_CTRL0);
  F->Xspd = H->Read(Ctx, RKG_DISP_VOP2_WB_XSPD_FACTOR);
  F->Yrgb = H->Read(Ctx, RKG_DISP_VOP2_WB_YRGB_MST);
  F->Cbr = H->Read(Ctx, RKG_DISP_VOP2_WB_CBR_MST);
}

// 写一张装填写表（最后一笔是提交值），记下写前与写完立刻的 CFG_DONE 与写前的 dsp_vcnt。
static void
RkgDispWbTryWrite (const RKG_DISP_WB_HOOKS *H, void *Ctx, uint32_t Vp, const RKG_DISP_WIN_WRITE *W, uint32_t N,
                   RKG_DISP_WB_TRY *Tr)
{
  Tr->Commit = W[N - 1u].Val;
  Tr->DoneBefore = H->Read(Ctx, RKG_DISP_VOP2_CFG_DONE);
  Tr->VcntWrite = (H->Read(Ctx, RKG_DISP_VOP2_SYS_CTRL_STATUS(Vp)) >> RKG_DISP_VOP2_VCNT_SHIFT) &
                  RKG_DISP_VOP2_VCNT_MASK;
  Tr->DoneAfter = H->WriteSync(Ctx, W, N);
}

static void
RkgDispWbTraceStep (const RKG_DISP_WB_HOOKS *H, void *Ctx, uint32_t Step)
{
  if (H->Trace != NULL) {
    H->Trace(Ctx, Step);
  }
}

// 写表里某个偏移的写值；没有这一笔返回 0。
static uint32_t
RkgDispWbWriteOf (const RKG_DISP_WIN_WRITE *W, uint32_t N, uint32_t Off)
{
  uint32_t I;

  for (I = 0u; I < N; I++) {
    if (W[I].Off == Off) {
      return W[I].Val;
    }
  }
  return 0u;
}

// ---- 取帧序列的主函数：预装填写表、等帧开始核对、打开、取帧、关闭与复原 -------------------------------
// 调用条件：PASSIVE；钩子的 Read/Write/WriteSync/WaitFs 全部非空，Plan 的 WbCtrl0 非 0 且 Vp ≤ 3；不持 Disp->Lock。
// 返回 RKG_DISP_WB_*；过程与失败步骤写 R（Step、Why、Wrote、Try）。寄存器序列见本节开头的说明。
uint32_t
RkgDispCalcWbRun (const RKG_DISP_WB_HOOKS *H, void *Ctx, const RKG_DISP_WB_PLAN *Plan, uint32_t Flags,
                  RKG_DISP_WB_RUN *R)
{
  RKG_DISP_WIN_WRITE Prime[RKG_DISP_WB_ARM_WRITES];
  RKG_DISP_WIN_WRITE Arm[RKG_DISP_WB_ARM_WRITES];
  RKG_DISP_WIN_WRITE Off[RKG_DISP_WB_OFF_WRITES];
  RKG_DISP_WB_FS_READ *F;
  uint32_t           Vp;
  uint32_t           N;
  uint32_t           NArm;
  uint32_t           Mode;
  uint32_t           Modes;
  uint32_t           K;
  uint32_t           I;
  uint32_t           Why;
  uint32_t           FsMode;
  uint32_t           FreqNow;

  if (R == NULL) {
    return RKG_DISP_WB_BAD_ARG;
  }
  memset(R, 0, sizeof(*R));
  R->Why = RKG_DISP_WB_BAD_ARG;
  R->Step = RKGPU_DISP_WB_STEP_WRITE;
  if (H == NULL || H->Read == NULL || H->Write == NULL || H->WriteSync == NULL || H->WaitFs == NULL ||
      Plan == NULL || Plan->WbCtrl0 == 0u || Plan->Vp > RKG_DISP_VP3) {
    return RKG_DISP_WB_BAD_ARG;
  }
  Vp = Plan->Vp;

  // ---- 1. 原值与门控 ----------------------------------------------------------------------------------------------
  R->RawBefore = H->Read(Ctx, RKG_DISP_VOP2_INTR_RAW_STATUS0) & RKG_DISP_WB_INTR_BITS;
  R->VpRawBefore = H->Read(Ctx, RKG_DISP_VOP2_VP_INT_RAW(Vp)) & RKG_DISP_VOP2_INT_POST_BUF_EMPTY;
  R->SelOld = H->Read(Ctx, RKG_DISP_VOP2_LUT_PORT_SEL);
  R->FreqOld = H->Read(Ctx, RKG_DISP_VOP2_VAR_FREQ_CTRL);
  R->GateOld = H->Read(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL);
  RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_START);
  N = RkgDispCalcWbArmWrites(Plan, R->SelOld, R->FreqOld, 0u, RKG_DISP_WB_COMMIT_PORT, Prime, RKG_DISP_WB_ARM_WRITES);
  if (N != RKG_DISP_WB_ARM_WRITES) {
    return RKG_DISP_WB_BAD_ARG;
  }
  R->Wrote[0] = RkgDispWbWriteOf(Prime, N, RKG_DISP_VOP2_WB_CTRL0);
  R->Wrote[1] = RkgDispWbWriteOf(Prime, N, RKG_DISP_VOP2_WB_XSPD_FACTOR);
  R->Wrote[2] = RkgDispWbWriteOf(Prime, N, RKG_DISP_VOP2_WB_YRGB_MST);
  R->Wrote[3] = RkgDispWbWriteOf(Prime, N, RKG_DISP_VOP2_WB_CBR_MST);
  H->Write(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL, RkgDispCalcWbAutoGating(R->GateOld, R->GateOld, 1u));
  R->GateHeld = H->Read(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL);

  // ---- 2. 预装填：缺省只试 PORT ------------------------------------------------------------------------------------
  Modes = ((Flags & RKG_DISP_WB_RUN_TRY_SYS) != 0u) ? RKG_DISP_WB_COMMIT_MODES : 1u;
  Why = RKG_DISP_WB_NOT_LATCHED;
  for (Mode = RKG_DISP_WB_COMMIT_PORT; Mode < Modes; Mode++) {
    RKG_DISP_WB_TRY *Tr = &R->Try[Mode];

    R->Step = RKGPU_DISP_WB_STEP_WRITE;
    N = RkgDispCalcWbArmWrites(Plan, R->SelOld, R->FreqOld, 0u, Mode, Prime, RKG_DISP_WB_ARM_WRITES);
    if (N != RKG_DISP_WB_ARM_WRITES) {
      Why = RKG_DISP_WB_BAD_ARG;
      break;
    }
    R->Tries = Mode + 1u;
    RkgDispWbTryWrite(H, Ctx, Vp, Prime, N, Tr);
    if (Mode == RKG_DISP_WB_COMMIT_PORT) {
      RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_PRIME);
    }
    R->Step = RKGPU_DISP_WB_STEP_WAIT_ON;
    for (K = 0u; K < RKG_DISP_WB_LATCH_FS; K++) {
      if (H->WaitFs(Ctx, 0u) == 0u) {
        Why = RKG_DISP_WB_FS_TIMEOUT;
        break;
      }
      R->Waited++;
      F = &Tr->Fs[K];
      RkgDispWbFsRead(H, Ctx, Vp, F);
      Tr->Seen = K + 1u;
      Why = RkgDispCalcWbLatched(Prime, N, F->Yrgb, F->Cbr, F->Ctrl0, F->Xspd);
      if (Why == RKG_DISP_WB_OK) {
        Tr->Latched = 1u;
        break;
      }
    }
    if (Tr->Seen != 0u) {
      RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_FS1);
    }
    if (Why != RKG_DISP_WB_NOT_LATCHED) {
      break;                                       // 装上了（OK），或等帧开始超时
    }
  }
  if (Why == RKG_DISP_WB_NOT_LATCHED) {
    R->Step = RKGPU_DISP_WB_STEP_WRITE;            // 地址没装上：写回始终没打开
  }

  // ---- 3. 打开：装上了才写，核对使能已生效 --------------------------------------------------------------------------
  if (Why == RKG_DISP_WB_OK) {
    R->Mode = Mode;
    H->Write(Ctx, RKG_DISP_VOP2_INTR_CLR0, RKG_DISP_VOP2_INT_CLEAR(RKG_DISP_WB_INTR_BITS));
    R->RawBase = H->Read(Ctx, RKG_DISP_VOP2_INTR_RAW_STATUS0) &
                 (RKG_DISP_VOP2_WB_INTR_YRGB_FIFO_FULL | RKG_DISP_VOP2_WB_INTR_UV_FIFO_FULL);
    R->VpRawBase = H->Read(Ctx, RKG_DISP_VOP2_VP_INT_RAW(Vp)) & RKG_DISP_VOP2_INT_POST_BUF_EMPTY;
    R->Step = RKGPU_DISP_WB_STEP_WRITE;
    NArm = RkgDispCalcWbArmWrites(Plan, R->SelOld, R->FreqOld, 1u, Mode, Arm, RKG_DISP_WB_ARM_WRITES);
    if (NArm != RKG_DISP_WB_ARM_WRITES) {
      Why = RKG_DISP_WB_BAD_ARG;
    } else {
      RkgDispWbTryWrite(H, Ctx, Vp, Arm, NArm, &R->On);
      R->ArmWritten = 1u;
      RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_ARM);
      R->Step = RKGPU_DISP_WB_STEP_WAIT_ON;
      Why = RKG_DISP_WB_NOT_LATCHED;
      for (K = 0u; K < RKG_DISP_WB_LATCH_FS; K++) {
        if (H->WaitFs(Ctx, 0u) == 0u) {
          Why = RKG_DISP_WB_FS_TIMEOUT;
          break;
        }
        R->Waited++;
        F = &R->On.Fs[K];
        RkgDispWbFsRead(H, Ctx, Vp, F);
        R->On.Seen = K + 1u;
        if ((F->Ctrl0 & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u &&
            RkgDispCalcWbLatched(Arm, NArm, F->Yrgb, F->Cbr, F->Ctrl0, F->Xspd) == RKG_DISP_WB_OK) {
          R->On.Latched = 1u;
          Why = RKG_DISP_WB_OK;
          break;
        }
      }
      if (R->On.Seen != 0u) {
        RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_FS2);
      }
    }
  }

  // ---- 4. 关闭：写过打开表、超时或使能读到 1 时写关闭表；使能仍是 1 就等到它变 0（这一帧随之写完） --------------
  if (R->ArmWritten != 0u || Why == RKG_DISP_WB_FS_TIMEOUT ||
      (H->Read(Ctx, RKG_DISP_VOP2_WB_CTRL0) & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u) {
    if (Why == RKG_DISP_WB_OK) {
      R->Step = RKGPU_DISP_WB_STEP_DISABLE;
    }
    N = RkgDispCalcWbOffWrites(Plan, H->Read(Ctx, RKG_DISP_VOP2_VAR_FREQ_CTRL), R->FreqOld, Off,
                               RKG_DISP_WB_OFF_WRITES);
    for (I = 0u; I < N; I++) {
      H->Write(Ctx, Off[I].Off, Off[I].Val);
    }
    R->OffWritten = 1u;
    RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_OFF);
    if (Why == RKG_DISP_WB_OK) {
      R->Step = RKGPU_DISP_WB_STEP_WAIT_OFF;
    }
    // 成功路径用主预算；失败路径（以及主预算在这里用完之后）用失败收尾的预算。
    FsMode = (Why == RKG_DISP_WB_OK) ? 0u : 1u;
    K = 0u;
    while (K < RKG_DISP_WB_LATCH_FS &&
           (H->Read(Ctx, RKG_DISP_VOP2_WB_CTRL0) & RKG_DISP_VOP2_WB_CTRL0_EN) != 0u) {
      if (H->WaitFs(Ctx, FsMode) == 0u) {
        if (FsMode == 0u) {
          Why = RKG_DISP_WB_FS_TIMEOUT;
          FsMode = 1u;
          continue;
        }
        break;
      }
      R->Waited++;
      K++;
      R->OffSeen = K;
    }
    if (R->OffSeen != 0u) {
      RkgDispWbTraceStep(H, Ctx, RKG_DISP_WB_TRACE_FS3);
    }
  }
  R->Closed = ((H->Read(Ctx, RKG_DISP_VOP2_WB_CTRL0) & RKG_DISP_VOP2_WB_CTRL0_EN) == 0u) ? 1u : 0u;
  if (Why == RKG_DISP_WB_OK && R->Closed == 0u) {
    Why = RKG_DISP_WB_NOT_LATCHED;                 // 关闭两个帧开始都没生效：缓冲可能仍在被写
  }

  // ---- 5. 复原：写回关上之后才改回 vp_id ----------------------------------------------------------------------------
  if (Why == RKG_DISP_WB_OK) {
    R->Step = RKGPU_DISP_WB_STEP_RESTORE;
  }
  if (R->Closed != 0u) {
    H->Write(Ctx, RKG_DISP_VOP2_LUT_PORT_SEL, R->SelOld);
    R->SelRestored = 1u;
  }
  FreqNow = H->Read(Ctx, RKG_DISP_VOP2_VAR_FREQ_CTRL);
  H->Write(Ctx, RKG_DISP_VOP2_VAR_FREQ_CTRL,
           (FreqNow & ~RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH) | (R->FreqOld & RKG_DISP_VOP2_VAR_FREQ_WB_DMA_FINISH));
  H->Write(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL,
           RkgDispCalcWbAutoGating(H->Read(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL), R->GateOld, 0u));
  R->GateEnd = H->Read(Ctx, RKG_DISP_VOP2_AUTO_GATING_CTRL);
  R->RawAfter = H->Read(Ctx, RKG_DISP_VOP2_INTR_RAW_STATUS0) & RKG_DISP_WB_INTR_BITS;
  R->VpRawAfter = H->Read(Ctx, RKG_DISP_VOP2_VP_INT_RAW(Vp)) & RKG_DISP_VOP2_INT_POST_BUF_EMPTY;
  R->NewBits = (R->RawAfter & (RKG_DISP_VOP2_WB_INTR_YRGB_FIFO_FULL | RKG_DISP_VOP2_WB_INTR_UV_FIFO_FULL) &
                ~R->RawBase) | (R->VpRawAfter & ~R->VpRawBase);
  R->Why = Why;
  return Why;
}

// 总预算：每次等待一帧之内看到回绕，再迟一个睡眠粒度才看到，2 倍余量。
uint64_t
RkgDispCalcWbBudget (uint32_t Period100ns, uint32_t Tick100ns, uint32_t Waits)
{
  uint64_t Period = (Period100ns != 0u) ? Period100ns : RKG_DISP_WB_PERIOD_100NS_DEFAULT;
  uint64_t Tick = (Tick100ns != 0u) ? Tick100ns : RKG_DISP_WB_TICK_100NS_DEFAULT;

  return 2ull * (uint64_t)Waits * (Period + Tick);
}

// 取帧之后的判定：帧区全是哨兵最先判（写回没写时尾段同样全是哨兵，按旧次序会被当成厂商读法记下）。
uint32_t
RkgDispCalcWbJudge (uint32_t Calib, uint32_t FrameWritten, uint32_t TailWords, uint32_t TailWritten,
                    uint32_t NewBits, uint32_t *Polarity)
{
  uint32_t Verdict;

  if (Polarity != NULL) {
    *Polarity = RKG_DISP_WB_POL_UNKNOWN;
  }
  if (FrameWritten == 0u) {
    return RKG_DISP_WB_NO_WRITE;
  }
  if (NewBits != 0u) {
    return RKG_DISP_WB_FIFO_FULL;
  }
  if (Calib != 0u) {
    Verdict = RkgDispCalcWbCalibVerdict(TailWords, TailWritten);
    if (Verdict == RKG_DISP_WB_CALIB_NEITHER) {
      return RKG_DISP_WB_CALIB_BAD;
    }
    if (Polarity != NULL) {
      *Polarity = (Verdict == RKG_DISP_WB_CALIB_VENDOR) ? RKG_DISP_WB_POL_VENDOR : RKG_DISP_WB_POL_TRM;
    }
    return RKG_DISP_WB_OK;
  }
  return (TailWritten != 0u) ? RKG_DISP_WB_TAIL_DIRTY : RKG_DISP_WB_OK;
}

// 原因码 → 固定英文名（日志用）。同一个原因在日志、Escape 的返回与 gpudiag 的判读表里只对一种写法。
const char *
RkgDispCalcWbWhyName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_WB_OK:              return "ok";
    case RKG_DISP_WB_BAD_ARG:         return "the plan output is null";
    case RKG_DISP_WB_BAD_PORT:        return "the video port number is outside the port table";
    case RKG_DISP_WB_POLARITY:        return "x-scale polarity is not calibrated";
    case RKG_DISP_WB_CALIB_WIDE:      return "the calibration port is wider than 1920";
    case RKG_DISP_WB_SIZE:            return "the writeback output size is not usable";
    case RKG_DISP_WB_PORT_OFF:        return "the port is not lit";
    case RKG_DISP_WB_NO_LAYER:        return "the port has no open layer";
    case RKG_DISP_WB_NOT_D0:          return "the adapter is not in D0";
    case RKG_DISP_WB_MMU_NOT_READY:   return "vop_mmu paging is not ready";
    case RKG_DISP_WB_PHYS_ACCESS_OFF: return "DiagPhysAccess is not 1";
    case RKG_DISP_WB_FS_TIMEOUT:      return "waiting for the frame start timed out";
    case RKG_DISP_WB_FIFO_FULL:       return "the writeback FIFO was full";
    case RKG_DISP_WB_TAIL_DIRTY:      return "the buffer tail was written past the expected size";
    case RKG_DISP_WB_NO_CONTEXT:      return "the display context is absent";
    case RKG_DISP_WB_CALIB_BAD:       return "the calibration saw neither polarity reading";
    case RKG_DISP_WB_BAD_OP:          return "the operation is not one of calibrate, capture, read, release";
    case RKG_DISP_WB_READ_RANGE:      return "the read offset and byte count are outside the frame buffer";
    case RKG_DISP_WB_READ_NONE:       return "no capture has succeeded yet";
    case RKG_DISP_WB_READ_SIZE:       return "the read byte count does not fit the escape buffer";
    case RKG_DISP_WB_ALLOC:           return "the frame buffer pages or mapping are not available";
    case RKG_DISP_WB_NOT_LATCHED:     return "the writeback address registers did not take the written values";
    case RKG_DISP_WB_NO_WRITE:        return "the writeback wrote nothing into the frame";
    default:                          return "unknown";
  }
}

// 0xE10 的 Op 与端口号：Op 只能是 1（校准）、2（取帧）、3（读出）、4（释放），端口号（显示口/目标号）在端口表内。
uint32_t
RkgDispCalcWbArg (uint32_t Op, uint32_t Port)
{
  if (Op < 1u || Op > 4u) {
    return RKG_DISP_WB_BAD_OP;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_WB_BAD_PORT;
  }
  return RKG_DISP_WB_OK;
}

// 取帧与校准的前提，按文档的次序核对。入参由执行层在现场取（D0、显示上下文、RkgDispVpScanning、图层的使能位、
//   RkgVopMmuReady、极性结论），判定只在这里，Escape 与主机单测共用。
uint32_t
RkgDispCalcWbGate (uint32_t Port, uint32_t InD0, uint32_t HasDisp, uint32_t PortLit, uint32_t LayerOn,
                   uint32_t MmuReady, uint32_t Polarity)
{
  if (Port >= RKG_DISP_PORT_COUNT) {
    return RKG_DISP_WB_BAD_PORT;
  }
  if (InD0 == 0u) {
    return RKG_DISP_WB_NOT_D0;
  }
  if (HasDisp == 0u) {
    return RKG_DISP_WB_NO_CONTEXT;
  }
  if (PortLit == 0u) {
    return RKG_DISP_WB_PORT_OFF;
  }
  if (LayerOn == 0u) {
    return RKG_DISP_WB_NO_LAYER;
  }
  if (MmuReady == 0u) {
    return RKG_DISP_WB_MMU_NOT_READY;
  }
  if (Polarity != RKG_DISP_WB_POL_VENDOR && Polarity != RKG_DISP_WB_POL_TRM) {
    return RKG_DISP_WB_POLARITY;
  }
  return RKG_DISP_WB_OK;
}

// 读出（Op 3）的区间：按 32 位字取、不越出取帧缓冲、字节数不为 0；超过信封余量按"装不下"分开。调用方把缓冲长度
//   传成整段 8 MiB，MaxBytes 是信封减去信封头与出参固定部分。
uint32_t
RkgDispCalcWbReadRange (uint32_t Offset, uint32_t Bytes, uint32_t BufferBytes, uint32_t MaxBytes)
{
  if (Bytes == 0u || (Offset & 3u) != 0u || (Bytes & 3u) != 0u || Offset > BufferBytes ||
      Bytes > BufferBytes - Offset) {
    return RKG_DISP_WB_READ_RANGE;
  }
  if (Bytes > MaxBytes) {
    return RKG_DISP_WB_READ_SIZE;
  }
  return RKG_DISP_WB_OK;
}

// ---- 写回时与快照不同的项（RkgDispCalcSnapDiff*） --------------------------------------------------------------
// 写回的计数行只给"已同值"的总数，分不出是时序变了还是窗口留着桌面的值。写回逐项比对时把不同的项按组计数、
// 按组号排序记下前若干项（块、块内偏移、不同的位），整行由 RkgDispCalcSnapDiffText 拼出，判据读这一行。
// 组与列项的次序见 dispout_calc.h 的 RKG_DISP_SNAP_GRP_*。

// 项表的 VP 块是第一个口的 VP2（RkgDispPort0SnapTable 按 RKG_DISP_VP2 取偏移），组名照写 vp2。
RKGPU_W_STATIC_ASSERT(RKG_DISP_VP2 == 2u, "the snapshot table's vp block is vp2, its group is named vp2");
// 窗口块的槽号按快照值行的分组切开：ESMART2 9、光标 6、CLUSTER2 10、CLUSTER3 10、混合器 4 与 5 各 4。
RKGPU_W_STATIC_ASSERT(RKG_DISP_SNAP_WIN_MIXER_COUNT == 8u, "mixer 4 and mixer 5 have four alpha items each");

// 十六进制（小写）。Digits 为 0 时不补零，否则补足 Digits 位。
static void
RkgDispStrAppendHex (RKG_DISP_STR *S, uint32_t Value, uint32_t Digits)
{
  static const char Hex[] = "0123456789abcdef";
  char              Out[9];
  uint32_t          N = 0u;

  do {
    Out[N++] = Hex[Value & 0xFu];
    Value >>= 4;
  } while ((Value != 0u || N < Digits) && N < 8u);
  while (N != 0u) {
    char One[2];
    One[0] = Out[--N];
    One[1] = '\0';
    RkgDispStrAppend(S, One);
  }
}

// 一项所属的组。PHY0 的项与表外的块号、槽号返回 RKG_DISP_SNAP_GRP_NONE。
uint32_t
RkgDispCalcSnapGroup (const RKG_DISP_SNAP_ITEM *Item)
{
  uint32_t Cl;

  if (Item == NULL) {
    return RKG_DISP_SNAP_GRP_NONE;
  }
  switch (Item->Block) {
    case RKG_DISP_SNAP_BLK_GRF:
      return RKG_DISP_SNAP_GRP_GRF;
    case RKG_DISP_SNAP_BLK_IF:
      return RKG_DISP_SNAP_GRP_IF;
    case RKG_DISP_SNAP_BLK_HDMI:
      return RKG_DISP_SNAP_GRP_HDMI;
    case RKG_DISP_SNAP_BLK_VP2:
      // 槽 13～15：OVL_LAYER_SEL、OVL_PORT_SEL 与 BG_MIX 的 bg_dly（见项表）。
      return (Item->Slot >= 13u && Item->Slot <= 15u) ? RKG_DISP_SNAP_GRP_LAYER : RKG_DISP_SNAP_GRP_VP;
    case RKG_DISP_SNAP_BLK_WIN:
      Cl = RKG_DISP_SNAP_WIN_ESMART2_COUNT + RKG_DISP_SNAP_WIN_CURSOR_COUNT;
      if (Item->Slot < RKG_DISP_SNAP_WIN_ESMART2_COUNT) {
        return RKG_DISP_SNAP_GRP_ESMART2;
      }
      if (Item->Slot < Cl) {
        return RKG_DISP_SNAP_GRP_CURSOR;
      }
      if (Item->Slot < Cl + RKG_DISP_SNAP_WIN_CLUSTER_COUNT) {
        return RKG_DISP_SNAP_GRP_CLUSTER2;
      }
      if (Item->Slot < Cl + 2u * RKG_DISP_SNAP_WIN_CLUSTER_COUNT) {
        return RKG_DISP_SNAP_GRP_CLUSTER3;
      }
      if (Item->Slot < Cl + 2u * RKG_DISP_SNAP_WIN_CLUSTER_COUNT + RKG_DISP_SNAP_WIN_MIXER_COUNT / 2u) {
        return RKG_DISP_SNAP_GRP_MIXER4;
      }
      return (Item->Slot < RKG_DISP_SNAP_WIN_COUNT) ? RKG_DISP_SNAP_GRP_MIXER5 : RKG_DISP_SNAP_GRP_NONE;
    default:
      return RKG_DISP_SNAP_GRP_NONE;
  }
}

// 组名（日志用），与快照值行的分组同名；光标图层沿用快照值行的 esmart3。表外的值返回 "unknown"。
const char *
RkgDispCalcSnapGroupName (uint32_t Group)
{
  static const char *const Names[RKG_DISP_SNAP_GRP_COUNT] = {
    "grf", "if", "vp2", "hdmi0", "layer", "esmart2", "esmart3", "cluster2", "cluster3", "mixer4", "mixer5",
  };

  return (Group < RKG_DISP_SNAP_GRP_COUNT) ? Names[Group] : "unknown";
}

void
RkgDispCalcSnapDiffInit (RKG_DISP_SNAP_DIFF *Diff)
{
  uint32_t I;

  if (Diff == NULL) {
    return;
  }
  Diff->Total = 0u;
  Diff->Kept = 0u;
  for (I = 0u; I < RKG_DISP_SNAP_GRP_COUNT; I++) {
    Diff->Group[I] = 0u;
  }
  for (I = 0u; I < RKG_DISP_SNAP_DIFF_KEEP; I++) {
    Diff->Item[I].Group = 0u;
    Diff->Item[I].Off = 0u;
    Diff->Item[I].Bits = 0u;
  }
}

// 记一项与快照不同的项。Bits 是不同的位。插在组号比它大的第一项之前（同组按到达次序）；记满时组号最大、
// 最后到达的一项被挤掉，所以截掉的总是排在后面的组。PHY0 与表外的项不记。
void
RkgDispCalcSnapDiffAdd (RKG_DISP_SNAP_DIFF *Diff, const RKG_DISP_SNAP_ITEM *Item, uint32_t Bits)
{
  uint32_t Group = RkgDispCalcSnapGroup(Item);
  uint32_t At;
  uint32_t I;

  if (Diff == NULL || Group == RKG_DISP_SNAP_GRP_NONE) {
    return;
  }
  Diff->Total++;
  Diff->Group[Group]++;
  for (At = 0u; At < Diff->Kept && Diff->Item[At].Group <= Group; At++) {
  }
  if (At >= RKG_DISP_SNAP_DIFF_KEEP) {
    return;
  }
  I = (Diff->Kept < RKG_DISP_SNAP_DIFF_KEEP) ? Diff->Kept : (RKG_DISP_SNAP_DIFF_KEEP - 1u);
  for (; I > At; I--) {
    Diff->Item[I] = Diff->Item[I - 1u];
  }
  Diff->Item[At].Group = Group;
  Diff->Item[At].Off = Item->Off;
  Diff->Item[At].Bits = Bits;
  if (Diff->Kept < RKG_DISP_SNAP_DIFF_KEEP) {
    Diff->Kept++;
  }
}

// 拼出写回差异行的正文（"port 0 restore (<Where>): " 之后的部分），回写出的字符数（不含 NUL）：
//   <T> of <W> written item(s) differ from the snapshot: <项>, <项>, …[, +<k> more]; by group grf <n>, if <n>,
//   vp2 <n>, hdmi0 <n>, layer <n>, esmart2 <n>, esmart3 <n>, cluster2 <n>, cluster3 <n>, mixer4 <n>, mixer5 <n>
// 每项写 "<组> 0x<块内偏移>^<不同的位，8 位十六进制>"，按组号排；没有不同的项时写 none。各组的项数总写全：一行写不下
// 的项只少列，不少计。Buf 为空或 Cap 为 0 时只返回 0；Cap 小于正常长度时截断并仍以 NUL 结尾。
uint32_t
RkgDispCalcSnapDiffText (const RKG_DISP_SNAP_DIFF *Diff, uint32_t Written, char *Buf, uint32_t Cap)
{
  // 行尾的组计数：组名与 11 个至多两位的计数，约 125 个字符。
  char         TailBuf[160];
  char         TokBuf[48];
  RKG_DISP_STR S;
  RKG_DISP_STR Tail;
  RKG_DISP_STR Tok;
  uint32_t     Listed = 0u;
  uint32_t     More;
  uint32_t     I;

  if (Diff == NULL || Buf == NULL || Cap == 0u) {
    return 0u;
  }
  Tail.Buf = TailBuf;
  Tail.Cap = sizeof(TailBuf);
  Tail.Len = 0u;
  TailBuf[0] = '\0';
  RkgDispStrAppend(&Tail, "; by group");
  for (I = 0u; I < RKG_DISP_SNAP_GRP_COUNT; I++) {
    RkgDispStrAppend(&Tail, (I == 0u) ? " " : ", ");
    RkgDispStrAppend(&Tail, RkgDispCalcSnapGroupName(I));
    RkgDispStrAppend(&Tail, " ");
    RkgDispStrAppendU(&Tail, Diff->Group[I]);
  }
  S.Buf = Buf;
  S.Cap = Cap;
  S.Len = 0u;
  Buf[0] = '\0';
  RkgDispStrAppendU(&S, Diff->Total);
  RkgDispStrAppend(&S, " of ");
  RkgDispStrAppendU(&S, Written);
  RkgDispStrAppend(&S, " written item(s) differ from the snapshot: ");
  if (Diff->Total == 0u) {
    RkgDispStrAppend(&S, "none");
  }
  for (I = 0u; I < Diff->Kept && I < Diff->Total; I++) {
    Tok.Buf = TokBuf;
    Tok.Cap = sizeof(TokBuf);
    Tok.Len = 0u;
    TokBuf[0] = '\0';
    RkgDispStrAppend(&Tok, (I == 0u) ? "" : ", ");
    RkgDispStrAppend(&Tok, RkgDispCalcSnapGroupName(Diff->Item[I].Group));
    RkgDispStrAppend(&Tok, " 0x");
    RkgDispStrAppendHex(&Tok, Diff->Item[I].Off, 0u);
    RkgDispStrAppend(&Tok, "^");
    RkgDispStrAppendHex(&Tok, Diff->Item[I].Bits, 8u);
    // 后面还有项时留出 ", +<k> more"（至多 12 个字符）；行尾的组计数总要留出。
    More = (I + 1u < Diff->Total) ? 12u : 0u;
    if (S.Len + Tok.Len + More + Tail.Len + 1u > Cap) {
      break;
    }
    RkgDispStrAppend(&S, TokBuf);
    Listed++;
  }
  if (Listed < Diff->Total) {
    RkgDispStrAppend(&S, (Listed == 0u) ? "+" : ", +");
    RkgDispStrAppendU(&S, Diff->Total - Listed);
    RkgDispStrAppend(&S, " more");
  }
  RkgDispStrAppend(&S, TailBuf);
  return S.Len;
}

// ---- 真 UEFI 帧缓冲的易失记录：打包、解包、兼容规则 ----------------------------------------------------------------
// 逐字节小端写（与结构体的对齐和填充无关），布局见 dispout_calc.h 的 RKG_DISP_FWSCAN_REC。读回时标识、版本、长度
// 三项都要核：易失子键里可能是别的驱动映像写的格式，对不上就当"读不到"，绝不按半份记录选扫描地址。
static void
RkgDispFwScanPut32 (uint8_t *P, uint32_t V)
{
  P[0] = (uint8_t)(V & 0xFFu);
  P[1] = (uint8_t)((V >> 8) & 0xFFu);
  P[2] = (uint8_t)((V >> 16) & 0xFFu);
  P[3] = (uint8_t)((V >> 24) & 0xFFu);
}

static uint32_t
RkgDispFwScanGet32 (const uint8_t *P)
{
  return (uint32_t)P[0] | ((uint32_t)P[1] << 8) | ((uint32_t)P[2] << 16) | ((uint32_t)P[3] << 24);
}

uint32_t
RkgDispCalcFwScanPack (const RKG_DISP_FWSCAN_REC *In, void *Buf, uint32_t Size)
{
  uint8_t *P = (uint8_t *)Buf;

  if (In == NULL || Buf == NULL || Size < RKG_DISP_FWSCAN_BYTES) {
    return 0u;
  }
  RkgDispFwScanPut32(&P[0], RKG_DISP_FWSCAN_MAGIC);
  RkgDispFwScanPut32(&P[4], RKG_DISP_FWSCAN_VERSION);
  RkgDispFwScanPut32(&P[8], RKG_DISP_FWSCAN_BYTES);
  RkgDispFwScanPut32(&P[12], In->Have);
  RkgDispFwScanPut32(&P[16], In->Width);
  RkgDispFwScanPut32(&P[20], In->Height);
  RkgDispFwScanPut32(&P[24], In->Pitch);
  RkgDispFwScanPut32(&P[28], In->ColorFormat);
  RkgDispFwScanPut32(&P[32], (uint32_t)(In->Pa & 0xFFFFFFFFull));
  RkgDispFwScanPut32(&P[36], (uint32_t)((In->Pa >> 32) & 0xFFFFFFFFull));
  return RKG_DISP_FWSCAN_BYTES;
}

// 这份值为什么解不开（原因码见 dispout_calc.h）。
uint32_t
RkgDispCalcFwScanWhy (const void *Buf, uint32_t Size)
{
  const uint8_t *P = (const uint8_t *)Buf;

  if (Buf == NULL) {
    return RKG_DISP_FWSCAN_WHY_NULL;
  }
  if (Size < RKG_DISP_FWSCAN_BYTES) {
    return RKG_DISP_FWSCAN_WHY_SHORT;
  }
  if (RkgDispFwScanGet32(&P[0]) != RKG_DISP_FWSCAN_MAGIC) {
    return RKG_DISP_FWSCAN_WHY_MAGIC;
  }
  if (RkgDispFwScanGet32(&P[4]) != RKG_DISP_FWSCAN_VERSION) {
    return RKG_DISP_FWSCAN_WHY_VERSION;
  }
  if (RkgDispFwScanGet32(&P[8]) != RKG_DISP_FWSCAN_BYTES) {
    return RKG_DISP_FWSCAN_WHY_LEN;
  }
  return RKG_DISP_FWSCAN_WHY_OK;
}

// 解包不成原因名（日志用；越界回 unknown）。
const char *
RkgDispCalcFwScanWhyName (uint32_t Why)
{
  static const char *const Name[RKG_DISP_FWSCAN_WHY_COUNT] = {
    "the record is complete",
    "the value is empty",
    "the value is shorter than one record",
    "the record magic is not FWSK",
    "the record version is not 1",
    "the record length is not 40 bytes",
  };

  return (Why < RKG_DISP_FWSCAN_WHY_COUNT) ? Name[Why] : "unknown reason";
}

// 解包：先按三项头判完整，再逐字段填。不成时 Out 全 0（Have 为 0），调用者按"读不到"处理。
uint32_t
RkgDispCalcFwScanUnpack (const void *Buf, uint32_t Size, RKG_DISP_FWSCAN_REC *Out)
{
  const uint8_t *P = (const uint8_t *)Buf;

  if (Out == NULL) {
    return 0u;
  }
  Out->Have = 0u;
  Out->Width = 0u;
  Out->Height = 0u;
  Out->Pitch = 0u;
  Out->ColorFormat = 0u;
  Out->Pa = 0ull;
  if (RkgDispCalcFwScanWhy(Buf, Size) != RKG_DISP_FWSCAN_WHY_OK) {
    return 0u;
  }
  Out->Have = RkgDispFwScanGet32(&P[12]);
  Out->Width = RkgDispFwScanGet32(&P[16]);
  Out->Height = RkgDispFwScanGet32(&P[20]);
  Out->Pitch = RkgDispFwScanGet32(&P[24]);
  Out->ColorFormat = RkgDispFwScanGet32(&P[28]);
  Out->Pa = (uint64_t)RkgDispFwScanGet32(&P[32]) | ((uint64_t)RkgDispFwScanGet32(&P[36]) << 32);
  if (Out->Have != 1u || Out->Pa == 0ull) {
    // 不成一条完整记录：清回全 0，调用者不会拿半份记录里的地址或几何。
    Out->Have = 0u;
    Out->Width = 0u;
    Out->Height = 0u;
    Out->Pitch = 0u;
    Out->ColorFormat = 0u;
    Out->Pa = 0ull;
    return 0u;
  }
  return 1u;
}

// 记录里的几何能不能描述本次的固件帧缓冲（规则见 dispout_calc.h）。
uint32_t
RkgDispCalcFwScanCompatible (const RKG_DISP_FWSCAN_REC *Rec, uint32_t CurWidth, uint32_t CurHeight, uint32_t CurPitch,
                             uint32_t CurFormat)
{
  if (Rec == NULL || Rec->Have == 0u || Rec->Width == 0u || Rec->Height == 0u ||
      (uint64_t)Rec->Pitch < (uint64_t)Rec->Width * 4u) {
    return 0u;
  }
  if (Rec->ColorFormat != RKG_DISP_FMT_A8R8G8B8 && Rec->ColorFormat != RKG_DISP_FMT_X8R8G8B8) {
    return 0u;
  }
  if (CurWidth == 0u || CurHeight == 0u) {
    return 1u;                                   // 本次回执没有几何：没有可比的尺寸，记录自身有效即可
  }
  return (Rec->Width == CurWidth && Rec->Height == CurHeight && Rec->Pitch == CurPitch &&
          Rec->ColorFormat == CurFormat)
             ? 1u
             : 0u;
}

// 扫描地址的来源名（日志与单测用；越界回 unknown）。
const char *
RkgDispCalcScanSrcName (uint32_t Src)
{
  static const char *const Name[RKG_DISP_SCAN_SRC_COUNT] = {
    "no source (not taken over)",
    "the acquire receipt",
    "the per-boot record",
    "the esmart2 readback",
  };

  return (Src < RKG_DISP_SCAN_SRC_COUNT) ? Name[Src] : "unknown";
}
