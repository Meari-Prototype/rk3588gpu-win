// dispout_hdmiqp.c：HDMI 控制器——映射本口的控制器窗与 GRF，按 EDK2 DwHdmiQpSetup 的顺序配置，并清 avmute。
// 文档：DSP-HDMI-CTRL、DSP-HDMI-H20、DSP-HDR-HDR10
// SPDX-License-Identifier: MIT AND BSD-2-Clause-Patent
// Copyright (c) 2026 Meari
// Copyright (c) 2022 Rockchip Electronics Co. Ltd.
// Copyright (c) 2024-2025, Mario Bălănică <mariobalanica02@gmail.com>
// 取自 EDK2-rockchip 的部分按 BSD-2-Clause-Patent 发布，上面的 EDK2 权利人行照原文件保留；
//   本项目写的其余部分按 MIT 发布。两份许可正文见仓库根目录的 LICENSES/。
//
// 寄存器、步骤顺序与外部依据见 docs/display/hdmi/controller/。
//
// 本文件的范围：archive/display/hdmiqp.c 的五个入口（GrfIomux / TxOnSet / TxOnRestore / CtrlConfig / AvmuteClear）、
//   各步骤的顺序与写入值、以及每个寄存器偏移的注释依据。不做的：hdmiqp.c 的对照诊断（Hdmi1Diag 只读对照
//   hdmi0 与 hdmi1），本路径不在运行时读第一个口的控制器；也不调用 DispVop2Vp1ColorBarRestore（撤回彩条），
//   彩条本身不在本模块，撤回无对象。
//
// 与 archive/display/hdmiqp.c 的差别：
//   * 基址与 GRF 位从端口描述表 RKG_DISP_PORT_HW 与本模块的 RkgDispHdmiQpPort 取，不写死 hdmi1 的值。
//     第一个口另要 FirstPortModeset != 0。它的一次性准备（GRF 复用、HPD 通路、GRANT_SEL、TX_ON）固件已做好，
//     本模块只读核对、不写；控制器配置与清 avmute 照第二个口的写法，每笔过 hdmi0 白名单。
//   * 日志用 GpuLog，前缀 disp.hdmi:；风险步骤写之前 GpuLogPersist 落盘，停止响应时文件末行就是出错前的那一步。
//   * AVI 信息帧写的 VIC 是参数里的 AviVic（第二个口由 dispout_hdmiqp.h 的 RkgDispHdmiQpAviVic 按 CTA-861
//     与 HDMI 1.4b/2.0 的规则从模式 VIC 算出，第一个口等于模式 VIC）。HDMI VIC 的厂商信息帧仍不发：HDMI VIC 1～4 的四档 4K
//     （CTA VIC 95、94、93、98 [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/RockchipDisplayLib.c:158-169]）按 EDK2 的做法
//     该由厂商信息帧带 HDMI VIC（DwHdmiQpLib.c:926-947 对这四档发 VSI、AVI 写 0）；立体 3D 的厂商信息帧在控制器配置之后单独写，
//     不能兼作 HDMI VIC 的载体，这里的第 5/6 步先清 VSI_TX_EN。
//   * 不读注册表开关：调用与否属于点亮序列，由调用方决定。
//
// 控制器配置按厂商驱动 dw_hdmi_qp_setup 分 HDMI 与 DVI 两支（显示器有没有 HDMI VSDB），AVI 字段与打包照
//   Linux 的 hdmi_avi_infoframe（见 dispout_hdmiqp.h）。调用方：点亮、换模式、停止与电源路径（dispout_mode.c）。
//
// IRQL：PASSIVE（KeStallExecutionProcessor 等 50 µs）。本文件不拿锁：调用方持 Disp->Lock（RKG_LOCK 是 KMUTEX，
//   同一线程可以重入，但本文件不靠重入）。不分配内存。
#include "dispout.h"
#include "dispout_hdmiqp.h"
#include "dispout_audio.h"
#include "dispout_s3d.h"

// dispout.h 的 RKG_DISP_SOURCE 按这个数留拒绝计数的槽，两个头不能互相包含，用编译期断言钉住同值。
C_ASSERT(RKG_DISP_HDR_META_COUNT == RKG_DISP_HDR_META_REASON_COUNT);
// dispout_calc.h 的 RKG_DISP_DRM_FRAME_BYTES（RKG_DISP.InfoFrame.Drm[].Frame 的长度）是本头 RKG_DISP_DRM_IF_BYTES 的副本（包含次序成环，
// 那边另写一份），两处同布局：长度不同时信息帧按截断或越界的长度写进记录。
C_ASSERT(RKG_DISP_DRM_FRAME_BYTES == RKG_DISP_DRM_IF_BYTES);

// GPIO 控制器窗里的三个偏移（GpioLib.c:33-39）：数据、方向、只读的引脚电平。
#define RKG_DISP_HDMIQP_GPIO_LEN      0x1000u
#define RKG_DISP_HDMIQP_GPIO_DR_L     0x00u
#define RKG_DISP_HDMIQP_GPIO_DDR_L    0x08u
#define RKG_DISP_HDMIQP_GPIO_EXT_PORT 0x70u

// 一次执行用的映射窗与端口参数（函数内局部，用完即解，不存设备扩展；同 dispout_hdptx.c）
typedef struct _RKG_DISP_HDMIQP_CTX {
  const RKG_DISP_PORT_HW     *Hw;      // 端口描述表的表项
  const RKG_DISP_HDMIQP_PORT *Qp;      // 本模块的端口参数表项
  ULONG                       Port;
  volatile ULONG             *Hdmi;    // 本口 HDMI 控制器窗；NULL = 没映射
  volatile ULONG             *Grf;     // 本口 VO GRF 页；NULL = 没映射
  volatile ULONG             *SysGrf;  // 共享的 SYS_GRF 页（本口 HPD 通路位）；NULL = 没映射
  volatile ULONG             *Gpio;    // TX_ON 引脚所在 GPIO 控制器；NULL = 没映射
  ULONG                       Refused;     // 端口 0：被 hdmi0 白名单拒掉的笔数
  ULONG                       RefusedOff;  // 上一次被拒的偏移（同一偏移只写一行日志）
} RKG_DISP_HDMIQP_CTX, *PRKG_DISP_HDMIQP_CTX;

// 本次启动 TX_ON 写成了什么（恢复时写回进入前的状态）。用模块静态量：单适配器实例，本驱动的
// 显示上下文只有一个；这里按端口分开。
// 端口 0 跳过 GLOBAL_SWDISABLE 的那一行只写一次（原因是固定的白名单）。
static volatile LONG mSwDisableSkipLogged;
// 端口 0 在 FirstPortModeset = 0 时被拒的入口：每个入口名（调用处的字面量）只写第一行，之后只计数。
#define RKG_DISP_HDMIQP_P0_REFUSE_SLOTS 16u
static PCSTR mP0RefusedWhat[RKG_DISP_HDMIQP_P0_REFUSE_SLOTS];
static ULONG mP0RefusedCount;
static BOOLEAN mTxOnChanged[RKG_DISP_PORT_COUNT];
static ULONG   mTxOnEntryDr[RKG_DISP_PORT_COUNT];
static ULONG   mTxOnEntryDdr[RKG_DISP_PORT_COUNT];

// 一次性准备核对的拒绝计数与已写过日志的原因（按位）：同一原因只写第一次，之后只计数。调用方持 Disp->Lock。
static ULONG mPrepRefused[RKG_DISP_PORT_COUNT];
static ULONG mPrepLogged[RKG_DISP_PORT_COUNT];

// 链路设置的失败原因去重（位 = 1 << RKG_DISP_LINK_WHY_*）：守护每秒走一次，同一个口的同一个原因
// 只写第一行，之后只加 Disp->Link[Port].FailCount。调用方持 Disp->Lock。
static ULONG mLinkLogged[RKG_DISP_PORT_COUNT];

// ---- 小工具 --------------------------------------------------------------------------------------------------------
static PVOID
RkgDispHdmiQpMapPage (uint64_t Pa, uint32_t Len)
{
  PHYSICAL_ADDRESS Phys;

  Phys.QuadPart = (LONGLONG)Pa;
  return MmMapIoSpaceEx(Phys, Len, PAGE_READWRITE | PAGE_NOCACHE);
}

// 只读映射：一次性准备的核对只读不写，映射也不给写权限。
static PVOID
RkgDispHdmiQpMapPageRo (uint64_t Pa, uint32_t Len)
{
  PHYSICAL_ADDRESS Phys;

  Phys.QuadPart = (LONGLONG)Pa;
  return MmMapIoSpaceEx(Phys, Len, PAGE_READONLY | PAGE_NOCACHE);
}

static ULONG
RkgDispHdmiQpRead (volatile ULONG *Base, ULONG Off)
{
  return READ_REGISTER_ULONG(&Base[Off / sizeof(ULONG)]);
}

static VOID
RkgDispHdmiQpWrite (volatile ULONG *Base, ULONG Off, ULONG Val)
{
  WRITE_REGISTER_ULONG(&Base[Off / sizeof(ULONG)], Val);
}

// 读改写（DwHdmiQpRegMod 同语义，EDK2 :115-129）：Val &= ~Mask; Val |= Value
static VOID
RkgDispHdmiQpMod (volatile ULONG *Base, ULONG Off, ULONG Mask, ULONG Value)
{
  ULONG V = RkgDispHdmiQpRead(Base, Off);

  RkgDispHdmiQpWrite(Base, Off, (V & ~Mask) | (Value & Mask));
}

// GRF hiword 写（HIWORD_UPDATE 同语义，EDK2 :27）：(mask << 16) | (val & mask)
static VOID
RkgDispHdmiQpGrfWrite (volatile ULONG *Grf, ULONG Off, ULONG Mask, ULONG Val)
{
  RkgDispHdmiQpWrite(Grf, Off, (Mask << 16) | (Val & Mask));
}

// 端口 0 的控制器访问一笔一过 hdmi0 白名单；端口 1 的偏移早就在用，不过检查。被拒的那一笔不访问，
// 按偏移写一行 'E'（同一偏移只写一次），调用方据拒绝计数把整次判失败：偏移写错是代码问题，不能跳过接着做。
static BOOLEAN
RkgDispHdmiQpAccessAllowed (ULONG Port, ULONG Off, ULONG Write, PULONG Refused, PULONG RefusedOff)
{
  uint32_t Rej;

  if (Port != RKG_DISP_PORT0) {
    return TRUE;
  }
  Rej = RkgDispCalcHdmi0Access(Off, Write);
  if (Rej == RKG_DISP_HDMI0_ACCESS_OK) {
    return TRUE;
  }
  (*Refused)++;
  if (*Refused == 1u || *RefusedOff != Off) {
    *RefusedOff = Off;
    GpuLog('E', RKG_DISP_LOG_HDMI " port 0 hdmi0 offset 0x%03x: %s refused: %s (access check #%lu)", Off,
           (Write != 0) ? "write" : "read", RkgDispCalcHdmi0AccessName(Rej), *Refused);
  }
  return FALSE;
}

static BOOLEAN
RkgDispHdmiQpHdmiAllowed (PRKG_DISP_HDMIQP_CTX C, ULONG Off, ULONG Write)
{
  return RkgDispHdmiQpAccessAllowed(C->Port, Off, Write, &C->Refused, &C->RefusedOff);
}

static ULONG
RkgDispHdmiQpHdmiRead (PRKG_DISP_HDMIQP_CTX C, ULONG Off)
{
  if (!RkgDispHdmiQpHdmiAllowed(C, Off, 0)) {
    return 0;                                      // 本次已判失败，这一笔的值不再有人用
  }
  return RkgDispHdmiQpRead(C->Hdmi, Off);
}

static VOID
RkgDispHdmiQpHdmiWrite (PRKG_DISP_HDMIQP_CTX C, ULONG Off, ULONG Val)
{
  if (!RkgDispHdmiQpHdmiAllowed(C, Off, 1)) {
    return;
  }
  RkgDispHdmiQpWrite(C->Hdmi, Off, Val);
}

// 读改写要读、写两个方向都放行才做，否则一笔都不访问
static VOID
RkgDispHdmiQpHdmiMod (PRKG_DISP_HDMIQP_CTX C, ULONG Off, ULONG Mask, ULONG Value)
{
  if (!RkgDispHdmiQpHdmiAllowed(C, Off, 0) || !RkgDispHdmiQpHdmiAllowed(C, Off, 1)) {
    return;
  }
  RkgDispHdmiQpMod(C->Hdmi, Off, Mask, Value);
}

// 音频路径的白名单拒绝计数与上一次被拒的偏移。音频配置在每次链路设置之后整组重写，同一个偏移只在第一次被拒时
// 写日志，之后只计数；偏移写错是代码问题，整次配置由调用方按返回值判失败。
static ULONG mAudioRefused;
static ULONG mAudioRefusedOff = 0xFFFFFFFFu;

_Use_decl_annotations_
VOID
RkgDispHdmiQpAudioIoInit (ULONG Port, volatile ULONG *Hdmi, PRKG_DISP_HDMIQP_AUDIO_IO Io)
{
  if (Io == NULL) {
    return;
  }
  Io->Port = Port;
  Io->Hdmi = Hdmi;
}

static BOOLEAN
RkgDispHdmiQpAudioAllowed (PRKG_DISP_HDMIQP_AUDIO_IO Io, ULONG Off, ULONG Write)
{
  return RkgDispHdmiQpAccessAllowed(Io->Port, Off, Write, &mAudioRefused, &mAudioRefusedOff);
}

// 读一笔音频寄存器。端口 0 先过白名单；被拒时不访问、由白名单那一行写原因，返回 FALSE。
_Use_decl_annotations_
BOOLEAN
RkgDispHdmiQpAudioRead (PRKG_DISP_HDMIQP_AUDIO_IO Io, ULONG Off, PULONG Value)
{
  if (Io == NULL || Io->Hdmi == NULL || Value == NULL || !RkgDispHdmiQpAudioAllowed(Io, Off, 0)) {
    return FALSE;
  }
  *Value = RkgDispHdmiQpRead(Io->Hdmi, Off);
  return TRUE;
}

// 写一笔音频寄存器。端口 0 先过白名单；被拒时不访问，返回 FALSE。
_Use_decl_annotations_
BOOLEAN
RkgDispHdmiQpAudioWrite (PRKG_DISP_HDMIQP_AUDIO_IO Io, ULONG Off, ULONG Value)
{
  if (Io == NULL || Io->Hdmi == NULL || !RkgDispHdmiQpAudioAllowed(Io, Off, 1)) {
    return FALSE;
  }
  RkgDispHdmiQpWrite(Io->Hdmi, Off, Value);
  return TRUE;
}

// 读改写一笔音频寄存器。端口 0 要求读、写两个方向都放行，否则一笔都不访问、返回 FALSE。
_Use_decl_annotations_
BOOLEAN
RkgDispHdmiQpAudioMod (PRKG_DISP_HDMIQP_AUDIO_IO Io, ULONG Off, ULONG Mask, ULONG Value)
{
  ULONG V;

  if (Io == NULL || Io->Hdmi == NULL || !RkgDispHdmiQpAudioAllowed(Io, Off, 0) ||
      !RkgDispHdmiQpAudioAllowed(Io, Off, 1)) {
    return FALSE;
  }
  V = RkgDispHdmiQpRead(Io->Hdmi, Off);
  RkgDispHdmiQpWrite(Io->Hdmi, Off, (V & ~Mask) | (Value & Mask));
  return TRUE;
}

// 映射与解映射。各入口只映射自己用到的窗：收口路径（TX_ON 恢复）只访问 GPIO，
// 控制器配置失败时不把 TX_ON 那条路拖上。
static BOOLEAN
RkgDispHdmiQpMapHdmi (PRKG_DISP_HDMIQP_CTX C)
{
  C->Hdmi = (volatile ULONG *)RkgDispHdmiQpMapPage(C->Hw->HdmiPa, RKG_DISP_HDMIQP_HDMI_LEN);
  return (C->Hdmi != NULL);
}

static BOOLEAN
RkgDispHdmiQpMapGrf (PRKG_DISP_HDMIQP_CTX C)
{
  C->Grf = (volatile ULONG *)RkgDispHdmiQpMapPage(C->Hw->GrfPa, RKG_DISP_GRF_WIN_LEN);
  return (C->Grf != NULL);
}

static BOOLEAN
RkgDispHdmiQpMapSysGrf (PRKG_DISP_HDMIQP_CTX C)
{
  C->SysGrf = (volatile ULONG *)RkgDispHdmiQpMapPage(RKG_DISP_HDMIQP_SYS_GRF_PHYS, RKG_DISP_HDMIQP_SYS_GRF_LEN);
  return (C->SysGrf != NULL);
}

static BOOLEAN
RkgDispHdmiQpMapGpio (PRKG_DISP_HDMIQP_CTX C)
{
  C->Gpio = (volatile ULONG *)RkgDispHdmiQpMapPage(C->Qp->TxOnGpioPa, RKG_DISP_HDMIQP_GPIO_LEN);
  return (C->Gpio != NULL);
}

static VOID
RkgDispHdmiQpUnmap (PRKG_DISP_HDMIQP_CTX C)
{
  if (C->Gpio != NULL) {
    MmUnmapIoSpace((PVOID)C->Gpio, RKG_DISP_HDMIQP_GPIO_LEN);
    C->Gpio = NULL;
  }
  if (C->SysGrf != NULL) {
    MmUnmapIoSpace((PVOID)C->SysGrf, RKG_DISP_HDMIQP_SYS_GRF_LEN);
    C->SysGrf = NULL;
  }
  if (C->Grf != NULL) {
    MmUnmapIoSpace((PVOID)C->Grf, RKG_DISP_GRF_WIN_LEN);
    C->Grf = NULL;
  }
  if (C->Hdmi != NULL) {
    MmUnmapIoSpace((PVOID)C->Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
    C->Hdmi = NULL;
  }
}

// 共同的入口检查：开关、端口号、端口参数。返回 FALSE 时该打的日志已经打过（Disp 为空时不打日志，
// 缺省路径的行为与改动前相同）。
static BOOLEAN
RkgDispHdmiQpBegin (PRKG_DISP Disp, ULONG Port, PRKG_DISP_HDMIQP_CTX C, PCSTR What)
{
  if (Disp == NULL) {
    return FALSE;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('E', RKG_DISP_LOG_HDMI " %s: port %u is not a display port", What, Port);
    return FALSE;
  }
  C->Port = Port;
  C->Hw = &RkgDispPortHw[Port];
  C->Qp = &RkgDispHdmiQpPort[Port];
  if (Port == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0) {
    // 换模式的开关为 0：hdmi0 控制器一个偏移都不访问（连 CMU_STATUS 也不读）。内容类型、HDR 切换、DRM 信息帧与
    // 电源请求都会进来，同一入口只写第一行（对象与取值），之后只计数。
    ULONG I;
    ULONG Count = (ULONG)InterlockedIncrement((volatile LONG *)&mP0RefusedCount);

    for (I = 0; I < RKG_DISP_HDMIQP_P0_REFUSE_SLOTS; I++) {
      PCSTR Old = (PCSTR)InterlockedCompareExchangePointer((PVOID volatile *)&mP0RefusedWhat[I], (PVOID)What, NULL);

      if (Old == NULL) {
        GpuLog('W', RKG_DISP_LOG_HDMI " %s: port 0 refused (FirstPortModeset %lu, hdmi0 stays with the firmware); "
               "later refusals of this entry are counted (refusal #%lu on port 0)", What, Disp->FirstPortModeset, Count);
        break;
      }
      if (Old == What) {
        break;
      }
    }
    return FALSE;
  }
  if (!RkgDispHdmiQpPortUsable(C->Hw, C->Qp)) {
    // 两个口的表项现在都齐；这一条只防将来加口时漏填。
    GpuLog('W', RKG_DISP_LOG_HDMI " %s: port %u refused (no grf/tx_on entries for this port in RkgDispHdmiQpPort)",
           What, Port);
    return FALSE;
  }
  return TRUE;
}

// 一次性准备核对不通过：同一原因只写第一次（块、物理地址、偏移、读到的值、期望），之后只计数。
static VOID
RkgDispHdmiQpPrepRefuse (PRKG_DISP_HDMIQP_CTX C, uint32_t Why, PCSTR Block, uint64_t Pa, ULONG Off, ULONG Got,
                         ULONG Mask, ULONG Want)
{
  ULONG Bit = 1u << Why;

  mPrepRefused[C->Port]++;
  if ((mPrepLogged[C->Port] & Bit) != 0) {
    return;
  }
  mPrepLogged[C->Port] |= Bit;
  if (Why == RKG_DISP_HDMIQP_PREP_MAP) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u prep check refused: %s: %s 0x%08llx; nothing written, this mode change "
           "fails (refusal #%lu, this reason is logged once)", C->Port, RkgDispHdmiQpPrepName(Why), Block, Pa,
           mPrepRefused[C->Port]);
  } else {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u prep check refused: %s: %s 0x%08llx +0x%03x read 0x%08x, want "
           "(& 0x%08x) == 0x%08x; nothing written, this mode change fails (refusal #%lu, this reason is logged once)",
           C->Port, RkgDispHdmiQpPrepName(Why), Block, Pa, Off, Got, Mask, Want, mPrepRefused[C->Port]);
  }
  GpuLogPersist();
}

// 只读核对固件做好的一次性准备（PrepReadOnly 的口，即端口 0）：GRF 复用、HPD 通路、GRANT_SEL，再是 TX_ON。
// 四个页都只读映射，一笔不写。GPIO 只在 CRU 门开着时才读。任一项对不上、门关着或映射失败返回 FALSE。
// 调用方持 Disp->Lock，PASSIVE。
static BOOLEAN
RkgDispHdmiQpPrepVerify (PRKG_DISP_HDMIQP_CTX C)
{
  const RKG_DISP_HDMIQP_PORT *Qp = C->Qp;
  volatile ULONG             *Grf;
  volatile ULONG             *SysGrf;
  volatile ULONG             *Cru;
  volatile ULONG             *Gpio = NULL;
  ULONG                       VoCon, SocCon7, VoCon9, Gate;
  ULONG                       Dr = 0, Ddr = 0, Ext = 0;
  uint32_t                    Why;
  BOOLEAN                     Ok = FALSE;

  Grf = (volatile ULONG *)RkgDispHdmiQpMapPageRo(C->Hw->GrfPa, RKG_DISP_GRF_WIN_LEN);
  SysGrf = (volatile ULONG *)RkgDispHdmiQpMapPageRo(RKG_DISP_HDMIQP_SYS_GRF_PHYS, RKG_DISP_HDMIQP_SYS_GRF_LEN);
  Cru = (volatile ULONG *)RkgDispHdmiQpMapPageRo(RKG_DISP_CRU_PHYS, RKG_DISP_GRF_WIN_LEN);
  if (Grf == NULL) {
    RkgDispHdmiQpPrepRefuse(C, RKG_DISP_HDMIQP_PREP_MAP, "vo grf", C->Hw->GrfPa, 0, 0, 0, 0);
    goto Done;
  }
  if (SysGrf == NULL) {
    RkgDispHdmiQpPrepRefuse(C, RKG_DISP_HDMIQP_PREP_MAP, "sys grf", RKG_DISP_HDMIQP_SYS_GRF_PHYS, 0, 0, 0, 0);
    goto Done;
  }
  if (Cru == NULL) {
    RkgDispHdmiQpPrepRefuse(C, RKG_DISP_HDMIQP_PREP_MAP, "cru", RKG_DISP_CRU_PHYS, 0, 0, 0, 0);
    goto Done;
  }

  VoCon = RkgDispHdmiQpRead(Grf, Qp->VoConOff);
  SocCon7 = RkgDispHdmiQpRead(SysGrf, RKG_DISP_HDMIQP_SYS_CON7_OFF);
  VoCon9 = RkgDispHdmiQpRead(Grf, Qp->VoGrantOff);
  Why = RkgDispHdmiQpPrepGrfCheck(Qp, VoCon, SocCon7, VoCon9);
  if (Why == RKG_DISP_HDMIQP_PREP_IOMUX) {
    RkgDispHdmiQpPrepRefuse(C, Why, "vo grf", C->Hw->GrfPa, Qp->VoConOff, VoCon, Qp->VoIomuxBits, Qp->VoIomuxBits);
    goto Done;
  }
  if (Why == RKG_DISP_HDMIQP_PREP_HPD) {
    RkgDispHdmiQpPrepRefuse(C, Why, "sys grf", RKG_DISP_HDMIQP_SYS_GRF_PHYS, RKG_DISP_HDMIQP_SYS_CON7_OFF, SocCon7,
                            Qp->SocHpdBits, Qp->SocHpdBits);
    goto Done;
  }
  if (Why == RKG_DISP_HDMIQP_PREP_GRANT) {
    RkgDispHdmiQpPrepRefuse(C, Why, "vo grf", C->Hw->GrfPa, Qp->VoGrantOff, VoCon9, Qp->VoGrantBits, Qp->VoGrantBits);
    goto Done;
  }

  // TX_ON：GPIO 控制器的 pclk 门关着时不读它（也不为读而开门）
  Gate = (Qp->TxOnGateOff != 0) ? RkgDispHdmiQpRead(Cru, Qp->TxOnGateOff) : 0;
  if (!RkgDispHdmiQpPrepGateOpen(Qp, Gate)) {
    RkgDispHdmiQpPrepRefuse(C, RKG_DISP_HDMIQP_PREP_GATE, "cru", RKG_DISP_CRU_PHYS, Qp->TxOnGateOff, Gate,
                            1u << Qp->TxOnGateBit, 0);
    goto Done;
  }
  Gpio = (volatile ULONG *)RkgDispHdmiQpMapPageRo(Qp->TxOnGpioPa, RKG_DISP_HDMIQP_GPIO_LEN);
  if (Gpio == NULL) {
    RkgDispHdmiQpPrepRefuse(C, RKG_DISP_HDMIQP_PREP_MAP, "gpio", Qp->TxOnGpioPa, 0, 0, 0, 0);
    goto Done;
  }
  Dr = RkgDispHdmiQpRead(Gpio, RKG_DISP_HDMIQP_GPIO_DR_L);
  Ddr = RkgDispHdmiQpRead(Gpio, RKG_DISP_HDMIQP_GPIO_DDR_L);
  Ext = RkgDispHdmiQpRead(Gpio, RKG_DISP_HDMIQP_GPIO_EXT_PORT);
  Why = RkgDispHdmiQpPrepTxOnCheck(Qp, Gate, Ext);
  if (Why != RKG_DISP_HDMIQP_PREP_OK) {
    RkgDispHdmiQpPrepRefuse(C, Why, "gpio", Qp->TxOnGpioPa, RKG_DISP_HDMIQP_GPIO_EXT_PORT, Ext, 1u << Qp->TxOnBit,
                            1u << Qp->TxOnBit);
    goto Done;
  }

  GpuLog('I', RKG_DISP_LOG_HDMI " port %u prep check: firmware state ok, nothing written (vo_con 0x%02x 0x%08x, "
         "soc_con7 0x%08x, vo_con9 0x%02x 0x%08x, cru gate 0x%03x 0x%08x, gpio dr 0x%08x ddr 0x%08x ext_port 0x%08x: "
         "tx_on bit%u level 1 dir %s; earlier refusals %lu)", C->Port, Qp->VoConOff, VoCon, SocCon7, Qp->VoGrantOff,
         VoCon9, Qp->TxOnGateOff, Gate, Dr, Ddr, Ext, Qp->TxOnBit, ((Ddr >> Qp->TxOnBit) & 1u) ? "out" : "in",
         mPrepRefused[C->Port]);
  Ok = TRUE;

Done:
  if (Gpio != NULL) {
    MmUnmapIoSpace((PVOID)Gpio, RKG_DISP_HDMIQP_GPIO_LEN);
  }
  if (Cru != NULL) {
    MmUnmapIoSpace((PVOID)Cru, RKG_DISP_GRF_WIN_LEN);
  }
  if (SysGrf != NULL) {
    MmUnmapIoSpace((PVOID)SysGrf, RKG_DISP_HDMIQP_SYS_GRF_LEN);
  }
  if (Grf != NULL) {
    MmUnmapIoSpace((PVOID)Grf, RKG_DISP_GRF_WIN_LEN);
  }
  return Ok;
}

// GRF 复用：本口的 SCLIN / SDAIN / MODE / I2S_SEL、HPD 通路位、GRANT_SEL。
BOOLEAN
RkgDispHdmiQpGrfIomux (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_HDMIQP_CTX C;
  ULONG               Con, Need;

  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, "grf iomux")) {
    return FALSE;
  }
  if (C.Qp->PrepReadOnly) {
    return RkgDispHdmiQpPrepVerify(&C);           // 固件已做好：只读核对，一笔不写
  }
  if (!RkgDispHdmiQpMapGrf(&C) || !RkgDispHdmiQpMapSysGrf(&C)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u grf iomux: cannot map vo grf %08llx / sys grf %08llx, nothing written",
           Port, C.Hw->GrfPa, RKG_DISP_HDMIQP_SYS_GRF_PHYS);
    RkgDispHdmiQpUnmap(&C);
    return FALSE;
  }

  // 复用位：开发板开机固件已配好时读回就是目标值，跳过写（读回值记进日志便于对照）
  Con = RkgDispHdmiQpRead(C.Grf, C.Qp->VoConOff);
  Need = C.Qp->VoIomuxBits;
  if ((Con & Need) == Need) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u iomux: vo_con 0x%02x 0x%08x already has sclin/sdain/mode/i2s_sel "
           "(0x%04x), skip", Port, C.Qp->VoConOff, Con, Need);
  } else {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u iomux: vo_con 0x%02x 0x%08x -> set sclin/sdain/mode/i2s_sel "
           "(write 0x%08x)", Port, C.Qp->VoConOff, Con, (Need << 16) | Need);
    GpuLogPersist();
    RkgDispHdmiQpGrfWrite(C.Grf, C.Qp->VoConOff, Need, Need);
  }

  // SYS_GRF SOC_CON7：只写本口的 HPD 通路位（另一位的口不动：EDK2 一次写两个口，这里收窄到本口）
  Con = RkgDispHdmiQpRead(C.SysGrf, RKG_DISP_HDMIQP_SYS_CON7_OFF);
  Need = C.Qp->SocHpdBits;
  if ((Con & Need) != 0) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u iomux: soc_con7 0x%08x already has this port hpd path (0x%04x), skip",
           Port, Con, Need);
  } else {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u iomux: soc_con7 0x%08x -> set this port hpd path (write 0x%08x)",
           Port, Con, (Need << 16) | Need);
    GpuLogPersist();
    RkgDispHdmiQpGrfWrite(C.SysGrf, RKG_DISP_HDMIQP_SYS_CON7_OFF, Need, Need);
  }

  // VO GRF CON9：本口的 GRANT_SEL
  Con = RkgDispHdmiQpRead(C.Grf, C.Qp->VoGrantOff);
  Need = C.Qp->VoGrantBits;
  if ((Con & Need) != 0) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u iomux: vo_con9 0x%02x 0x%08x already has grant_sel (0x%04x), skip",
           Port, C.Qp->VoGrantOff, Con, Need);
  } else {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u iomux: vo_con9 0x%02x 0x%08x -> set grant_sel (write 0x%08x)",
           Port, C.Qp->VoGrantOff, Con, (Need << 16) | Need);
    GpuLogPersist();
    RkgDispHdmiQpGrfWrite(C.Grf, C.Qp->VoGrantOff, Need, Need);
  }
  GpuLogPersist();

  RkgDispHdmiQpUnmap(&C);
  return TRUE;
}

// TX_ON：本口引脚输出高。GPI0 整块归 rk3xgpio，只写本口那一位，hiword 单位写（掩码 bit31），不读改写。
BOOLEAN
RkgDispHdmiQpTxOnSet (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_HDMIQP_CTX C;
  ULONG               Bit;
  ULONG               HiMask;
  ULONG               Dr, Ddr;

  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, "tx_on set")) {
    return FALSE;
  }
  if (C.Qp->PrepReadOnly) {
    return RkgDispHdmiQpPrepVerify(&C);           // GPIO 归 Windows 的 GPIO 驱动：只读核对，一笔不写
  }
  if (!RkgDispHdmiQpMapGpio(&C)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u tx_on: cannot map gpio %08llx, gpio left untouched", Port,
           C.Qp->TxOnGpioPa);
    RkgDispHdmiQpUnmap(&C);
    return FALSE;
  }

  Bit = C.Qp->TxOnBit;
  HiMask = 1u << (Bit + 16);
  Dr = RkgDispHdmiQpRead(C.Gpio, RKG_DISP_HDMIQP_GPIO_DR_L);
  Ddr = RkgDispHdmiQpRead(C.Gpio, RKG_DISP_HDMIQP_GPIO_DDR_L);
  mTxOnEntryDr[C.Port] = Dr;
  mTxOnEntryDdr[C.Port] = Ddr;
  mTxOnChanged[C.Port] = FALSE;

  if (((Ddr >> Bit) & 1u) == 1u && ((Dr >> Bit) & 1u) == 1u) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u tx_on: gpio bit %u already output high (dr 0x%08x ddr 0x%08x), skip",
           Port, Bit, Dr, Ddr);
    RkgDispHdmiQpUnmap(&C);
    return TRUE;
  }
  // 先数据后方向：避免从输入切输出瞬间驱动低
  if (((Dr >> Bit) & 1u) != 0) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u tx_on: gpio bit %u dr already 1 (0x%08x), skip dr write", Port, Bit, Dr);
  } else {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u tx_on: set dr bit %u high (0x%08x -> write 0x%08x)", Port, Bit, Dr,
           HiMask | (1u << Bit));
    GpuLogPersist();
    RkgDispHdmiQpWrite(C.Gpio, RKG_DISP_HDMIQP_GPIO_DR_L, HiMask | (1u << Bit));
  }
  if (((Ddr >> Bit) & 1u) != 0) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u tx_on: gpio bit %u ddr already 1 (0x%08x), skip ddr write", Port, Bit,
           Ddr);
  } else {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u tx_on: set ddr bit %u output (0x%08x -> write 0x%08x)", Port, Bit, Ddr,
           HiMask | (1u << Bit));
    GpuLogPersist();
    RkgDispHdmiQpWrite(C.Gpio, RKG_DISP_HDMIQP_GPIO_DDR_L, HiMask | (1u << Bit));
  }
  mTxOnChanged[C.Port] = TRUE;
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u tx_on: output high (entry dr 0x%08x ddr 0x%08x)", Port,
         mTxOnEntryDr[C.Port], mTxOnEntryDdr[C.Port]);

  // 写完回读三个寄存器打一行：不是"输出高"打 'W'、流程继续（TX_ON 只管 TMDS 端接，不影响 HPD 与 DDC）
  {
    ULONG   DrRb = RkgDispHdmiQpRead(C.Gpio, RKG_DISP_HDMIQP_GPIO_DR_L);
    ULONG   DdrRb = RkgDispHdmiQpRead(C.Gpio, RKG_DISP_HDMIQP_GPIO_DDR_L);
    ULONG   ExtRb = RkgDispHdmiQpRead(C.Gpio, RKG_DISP_HDMIQP_GPIO_EXT_PORT);

    if ((((DdrRb >> Bit) & 1u) == 1u) && (((ExtRb >> Bit) & 1u) == 1u)) {
      GpuLog('I', RKG_DISP_LOG_HDMI " port %u tx_on: readback dr 0x%08x ddr 0x%08x ext_port 0x%08x (dir out level 1)",
             Port, DrRb, DdrRb, ExtRb);
    } else {
      GpuLog('W', RKG_DISP_LOG_HDMI " port %u tx_on: readback not output high: dr 0x%08x ddr 0x%08x ext_port "
             "0x%08x; continue (tx_on only drives tmds termination)", Port, DrRb, DdrRb, ExtRb);
    }
  }
  GpuLogPersist();
  RkgDispHdmiQpUnmap(&C);
  return TRUE;
}

// TX_ON 恢复到进入前状态：先数据后退电平，与置位同向。
VOID
RkgDispHdmiQpTxOnRestore (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_HDMIQP_CTX C;
  ULONG               Bit;
  ULONG               HiMask;

  // 没改过就不访问 GPIO，也不打日志：缺省路径与改动前相同。状态只在 TxOnSet 成功过之后才为真，
  // 那时 Disp 非空、端口参数可用，所以这里不必再判一次。只读核对的口（端口 0）从不改 TX_ON，没有要恢复的。
  if (Port >= RKG_DISP_PORT_COUNT || RkgDispHdmiQpPort[Port].PrepReadOnly || !mTxOnChanged[Port]) {
    return;
  }
  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, "tx_on restore")) {
    return;
  }
  if (!RkgDispHdmiQpMapGpio(&C)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u tx_on restore: cannot map gpio %08llx, pin left driven", Port,
           C.Qp->TxOnGpioPa);
    return;
  }

  Bit = C.Qp->TxOnBit;
  HiMask = 1u << (Bit + 16);
  RkgDispHdmiQpWrite(C.Gpio, RKG_DISP_HDMIQP_GPIO_DR_L, HiMask | (mTxOnEntryDr[C.Port] & (1u << Bit)));
  RkgDispHdmiQpWrite(C.Gpio, RKG_DISP_HDMIQP_GPIO_DDR_L, HiMask | (mTxOnEntryDdr[C.Port] & (1u << Bit)));
  mTxOnChanged[C.Port] = FALSE;
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u tx_on: restored to entry state (dr bit %u = %u, ddr bit %u = %u)", Port,
         Bit, (mTxOnEntryDr[C.Port] >> Bit) & 1u, Bit, (mTxOnEntryDdr[C.Port] >> Bit) & 1u);
  GpuLogPersist();
  RkgDispHdmiQpUnmap(&C);
}

// 控制器配置。Vic = 本口当前模式的 CEA-861 VIC（0 = 不发 VIC）。
// 时钟守卫的取值部分单独一个入口（RkgDispHdmiQpCmuClocksOn）：第一个口的 DDC 也要先过这道守卫，
// 两个口用同一份判据（判定本体是 dispout_calc.c 的纯函数 RkgDispCalcHdmiQpCmuClocksOn），
// 只是日志前缀与后面做的事不同。
BOOLEAN
RkgDispHdmiQpCmuClocksOn (_In_ volatile ULONG *Hdmi, _Out_ ULONG *Cmu, _Out_ ULONG *ClkOff)
{
  ULONG Val;

  if (Hdmi == NULL || Cmu == NULL || ClkOff == NULL) {
    return FALSE;
  }
  Val = RkgDispHdmiQpRead(Hdmi, RKG_DISP_HDMIQP_CMU_STATUS);
  *Cmu = Val;
  *ClkOff = Val & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK;
  return (RkgDispCalcHdmiQpCmuClocksOn(Val) != 0u) ? TRUE : FALSE;
}

// 只读一次本口的 CMU_STATUS，不访问控制器的其它偏移、不写日志。口关着时读 EDID 的入口用它看链路时钟开了没有。
// 前提：本口的 PHY 已出复位并锁相（PHY 在复位中时控制器窗口不可访问）。窗口只映射到 CMU_STATUS 为止，只读。PASSIVE。
BOOLEAN
RkgDispHdmiQpCmuPeek (_In_ ULONG Port, _Out_ ULONG *Cmu)
{
  PHYSICAL_ADDRESS Addr;
  volatile ULONG  *Hdmi;
  SIZE_T           Len = RKG_DISP_HDMIQP_CMU_STATUS + sizeof(ULONG);

  if (Cmu == NULL || Port >= RKG_DISP_PORT_COUNT || RkgDispPortHw[Port].HdmiPa == 0) {
    return FALSE;
  }
  Addr.QuadPart = (LONGLONG)RkgDispPortHw[Port].HdmiPa;
  Hdmi = (volatile ULONG *)MmMapIoSpaceEx(Addr, Len, PAGE_READONLY | PAGE_NOCACHE);
  if (Hdmi == NULL) {
    return FALSE;
  }
  *Cmu = RkgDispHdmiQpRead(Hdmi, RKG_DISP_HDMIQP_CMU_STATUS);
  MmUnmapIoSpace((PVOID)Hdmi, Len);
  return TRUE;
}

// 0x811 的 HDMI 只读窗口：见 dispout.h 的原型注释。本笔映射、读完即解，不建常驻映射、不访问 Disp->Hdmi。
// 时钟守卫读的是 CMU_STATUS（0xB0），它在许可表之外但必须最先读：三路时钟没全开时控制器窗口不可访问。
BOOLEAN
RkgDispHdmiQpPktRead (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Off, _In_ ULONG Count,
                      _Out_writes_(Count) PULONG Out, _Out_ PRKG_DISP_HDMI_PKT_RESULT Result)
{
  PHYSICAL_ADDRESS Addr;
  volatile ULONG  *Hdmi;
  uint32_t         Lit;
  uint32_t         Gate;
  uint32_t         Table;
  ULONG            Cmu = 0;
  ULONG            ClkOff = 0;
  ULONG            I;

  if (Result == NULL || Out == NULL) {
    return FALSE;
  }
  RtlZeroMemory(Result, sizeof(*Result));
  if (Disp == NULL) {
    Result->Reason = RKG_DISP_HDMIQP_PKT_NO_DISP;
    return FALSE;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    Result->Reason = RKG_DISP_HDMIQP_PKT_BAD_PORT;
    return FALSE;
  }
  if (RkgDispPortHw[Port].HdmiPa == 0) {
    Result->Reason = RKG_DISP_HDMIQP_PKT_NO_BASE;
    return FALSE;
  }
  // 端口点亮：与 HDR 开关同一个门禁判定（第一个口看 Port0AppliedValid，第二个口看 VP1 是否由本层点亮），
  // 显示器关着与没点亮分开写原因。两条不满足时一笔都不映射、不读控制器。
  Lit = (Port == RKG_DISP_PORT1) ? ((RkgDispVpLit(Disp, RKG_DISP_PORT1) != FALSE) ? 1u : 0u)
                                 : ((Disp->Port0.Port0AppliedValid != 0u) ? 1u : 0u);
  Gate = RkgDispCalcHdrSwitchGate(Lit, (uint32_t)Disp->Mon.PortPowerOff[Port]);
  if (Gate != RKG_DISP_HDR_SWITCH_DONE) {
    Result->Reason = (Gate == RKG_DISP_HDR_SWITCH_POWER_OFF) ? RKG_DISP_HDMIQP_PKT_POWER_OFF
                                                             : RKG_DISP_HDMIQP_PKT_NOT_LIT;
    return FALSE;
  }
  Addr.QuadPart = (LONGLONG)RkgDispPortHw[Port].HdmiPa;
  Hdmi = (volatile ULONG *)MmMapIoSpaceEx(Addr, RKG_DISP_HDMIQP_HDMI_LEN, PAGE_READONLY | PAGE_NOCACHE);
  if (Hdmi == NULL) {
    Result->Reason = RKG_DISP_HDMIQP_PKT_MAP;
    return FALSE;
  }
  if (!RkgDispHdmiQpCmuClocksOn(Hdmi, &Cmu, &ClkOff)) {
    Result->Reason = RKG_DISP_HDMIQP_PKT_CLOCKS;
    Result->Cmu = Cmu;
    Result->ClkOff = ClkOff;
    Result->CmuValid = 1u;
    MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
    return FALSE;
  }
  Result->Cmu = Cmu;
  Result->ClkOff = ClkOff;
  Result->CmuValid = 1u;
  // 许可表在时钟守卫之后判：守卫不过时一个许可偏移都不读。
  Table = RkgDispCalcHdmiDiagWindow(Off, Count);
  if (Table != RKG_DISP_HDMI_DIAG_WIN_OK) {
    Result->Reason = (Table == RKG_DISP_HDMI_DIAG_WIN_CROSS) ? RKG_DISP_HDMIQP_PKT_CROSS
                                                             : RKG_DISP_HDMIQP_PKT_DENIED;
    MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
    return FALSE;
  }
  for (I = 0; I < Count; I++) {
    Out[I] = RkgDispHdmiQpRead(Hdmi, Off + 4u * I);
  }
  MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
  Result->Reason = RKG_DISP_HDMIQP_PKT_OK;
  return TRUE;
}

// 上面原因码的固定英文名称（日志用，程序输出用英文）。不认识的值返回 "unknown"。
const char *
RkgDispHdmiQpPktReasonName (_In_ ULONG Reason)
{
  switch (Reason) {
    case RKG_DISP_HDMIQP_PKT_OK:
      return "read";
    case RKG_DISP_HDMIQP_PKT_NO_DISP:
      return "no display context";
    case RKG_DISP_HDMIQP_PKT_BAD_PORT:
      return "port is not 0 or 1";
    case RKG_DISP_HDMIQP_PKT_NO_BASE:
      return "the port has no controller window base";
    case RKG_DISP_HDMIQP_PKT_NOT_LIT:
      return "port not lit";
    case RKG_DISP_HDMIQP_PKT_POWER_OFF:
      return "display powered off";
    case RKG_DISP_HDMIQP_PKT_MAP:
      return "cannot map the controller window";
    case RKG_DISP_HDMIQP_PKT_CLOCKS:
      return "controller clocks off";
    case RKG_DISP_HDMIQP_PKT_DENIED:
      return "offset not in the 14-word table";
    case RKG_DISP_HDMIQP_PKT_CROSS:
      return "the request crosses the permitted segment";
    default:
      return "unknown";
  }
}

// 写一行 AVI 量化范围的结论（口、QS/QY、VIC、Q、来源、校验和）。同一（端口，来源）只写第一次，
// 之后只加计数。PASSIVE，调用方持 Disp->Lock；只在真正写过 AVI 的路径调用。
static VOID
RkgDispHdmiQpAviQuantNote (_Inout_ PRKG_DISP Disp, _In_ ULONG Port,
                           _In_ const RKG_DISP_HDMIQP_AVI_CFG *Avi, _In_ uint8_t Checksum)
{
  uint32_t Source = Avi->Source;
  ULONG    Bit;

  if (Source >= RKG_DISP_AVI_SRC_COUNT) {
    Source = RKG_DISP_AVI_SRC_DEFAULT;           // 未定义的来源：按缺省归并，始终写日志
  }
  Disp->InfoFrame.AviQuantCount[Port][Source]++;
  Bit = 1u << Source;
  if ((Disp->InfoFrame.AviQuantSeen[Port] & Bit) != 0) {
    return;
  }
  Disp->InfoFrame.AviQuantSeen[Port] |= Bit;
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u avi quant: qs %u qy %u vic %u q %u (%s), checksum 0x%02x "
         "(same reason on this port is counted, not logged again)", Port, Avi->Qs, Avi->Qy, Avi->Vic, Avi->Q,
         RkgDispCalcAviRangeSourceName(Source), Checksum);
}

// 本口这一次 AVI 的内容类型取值：目标记录收到过请求时 ITC = 1、CN = 内容类型编号；没有请求时两者都写 0，
// 与改动前的帧逐字节相同。PASSIVE，调用方持 Disp->Lock。
static VOID
RkgDispHdmiQpAviContentOf (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ uint32_t *Itc, _Out_ uint32_t *Cn)
{
  if (Port >= RKG_DISP_PORT_COUNT || Disp->Tgt[Port].ContentValid == 0u) {
    *Itc = 0u;
    *Cn = 0u;
    return;
  }
  *Itc = 1u;
  *Cn = RkgDispHdmiQpAviContentCn(Disp->Tgt[Port].ContentType);
}

// 记下本口这次真正写成的 AVI 参数与线路状态。只换内容类型时按 AviLast 的 VIC、Q 与线路编码重建同一帧；
// 0xE03 的 wire 块读 Wire.Port[]。两个口各一份，调用方持 Disp->Lock、PASSIVE。
static VOID
RkgDispHdmiQpAviNote (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_HDMIQP_AVI_CFG *Avi,
                      _In_ uint32_t Itc, _In_ uint32_t Cn)
{
  Disp->InfoFrame.AviLast[Port].Valid = 1;
  Disp->InfoFrame.AviLast[Port].Vic = Avi->Vic;
  Disp->InfoFrame.AviLast[Port].AviVic = Avi->AviVic;
  Disp->InfoFrame.AviLast[Port].Q = Avi->Q;
  Disp->InfoFrame.AviLast[Port].Qs = Avi->Qs;
  Disp->InfoFrame.AviLast[Port].Qy = Avi->Qy;
  Disp->InfoFrame.AviLast[Port].Source = Avi->Source;
  Disp->InfoFrame.AviLast[Port].Colorimetry = Avi->Colorimetry;
  Disp->Output.Wire.Port[Port].Valid = 1;
  Disp->Output.Wire.Port[Port].Encoding = Avi->Encoding;
  Disp->Output.Wire.Port[Port].ContentItc = (USHORT)Itc;
  Disp->Output.Wire.Port[Port].ContentCn = (USHORT)((Cn << RKG_DISP_HDMIQP_AVI_CN_SHIFT) & RKG_DISP_HDMIQP_AVI_CN_MASK);
}

// 本口显示器是不是 HDMI、是不是 HDMI 2.0：取目标 EDID 的解析结果（Tgt[Port].EdidInfo），判据在纯函数
// RkgDispHdmiQpSinkKindOf。PASSIVE，调用方持 Disp->Lock（EdidInfo 在锁内写）。
static VOID
RkgDispHdmiQpSinkKind (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ uint32_t *SinkHdmi, _Out_ uint32_t *SinkHdmi2)
{
  const RKG_DISP_EDID_INFO *E;
  ULONG                     I;
  uint32_t                  Y420 = 0u;

  if (Port >= RKG_DISP_PORT_COUNT || Disp->Tgt[Port].EdidInfoValid == 0) {
    RkgDispHdmiQpSinkKindOf(0u, 0u, 0u, 0u, SinkHdmi, SinkHdmi2);
    return;
  }
  E = &Disp->Tgt[Port].EdidInfo;
  for (I = 0; I < RKG_DISP_EDID_VIC_MAP_BYTES; I++) {
    Y420 |= (uint32_t)E->Y420CmdbVic[I] | (uint32_t)E->Y420VdbVic[I];
  }
  RkgDispHdmiQpSinkKindOf(1u, E->HasHdmiVsdb, E->HfScdcPresent, Y420, SinkHdmi, SinkHdmi2);
}

// 造 AVI 帧并写 PKT_AVI_CONTENTS0～4 五个字（使能位由调用方置）。控制器配置与只重写 AVI 两个入口共用。
// *ItcOut、*CnOut 写这一帧的内容类型取值，供 AviNote 记录。调用方已过时钟守卫，持 Disp->Lock。
static VOID
RkgDispHdmiQpAviWrite (_Inout_ PRKG_DISP Disp, _Inout_ PRKG_DISP_HDMIQP_CTX C, _In_ const RKG_DISP_HDMIQP_AVI_CFG *Avi,
                       _In_ uint32_t SinkHdmi2, _In_ PCSTR What, _Out_ uint32_t *ItcOut, _Out_ uint32_t *CnOut)
{
  RKG_DISP_HDMIQP_AVI_FIELDS F;
  uint8_t                    Buf[RKG_DISP_HDMIQP_AVI_BYTES];
  uint32_t                   Words[RKG_DISP_HDMIQP_AVI_WORDS];
  uint32_t                   Itc;
  uint32_t                   Cn;
  ULONG                      I;

  RkgDispHdmiQpAviContentOf(Disp, C->Port, &Itc, &Cn);
  RkgDispHdmiQpAviFieldsOf(Avi->Vic, Avi->AviVic, Avi->Q, Avi->Encoding, Avi->Colorimetry, Itc, Cn, SinkHdmi2, &F);
  RkgDispHdmiQpAviPack(&F, Buf);
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u %s: avi infoframe vic %u (mode vic %u) y %u a0 r %u m %u c %u ec %u q %u yq %u "
         "itc %u cn %u: data bytes 1-5 %02x %02x %02x %02x %02x, checksum 0x%02x (contents 0x%03x-0x%03x)", C->Port, What,
         F.Vic, Avi->Vic, F.Colorspace, F.ActiveAspect, F.PictureAspect, F.Colorimetry, F.ExtColorimetry, F.Quant,
         F.YccQuant, F.Itc, F.ContentType, (ULONG)Buf[4], (ULONG)Buf[5], (ULONG)Buf[6], (ULONG)Buf[7], (ULONG)Buf[8],
         (ULONG)Buf[3], RKG_DISP_HDMIQP_AVI_CONTENTS0, RKG_DISP_HDMIQP_AVI_CONTENTS0 + 4u * (RKG_DISP_HDMIQP_AVI_WORDS - 1u));
  RkgDispHdmiQpAviQuantNote(Disp, C->Port, Avi, Buf[3]);
  GpuLogPersist();
  RkgDispHdmiQpAviWords(Buf, Words);
  for (I = 0; I < RKG_DISP_HDMIQP_AVI_WORDS; I++) {
    RkgDispHdmiQpHdmiWrite(C, RKG_DISP_HDMIQP_AVI_CONTENTS0 + 4u * I, Words[I]);
  }
  *ItcOut = Itc;
  *CnOut = Cn;
}

// 显示引擎复位之后的重新点亮里时钟守卫拒绝控制器配置：多写一行复位的原因。三路时钟里 IPI 与 VIDQP 来自 VOP2 本口
// 接口输出的像素时钟（DSP_INFACE_EN 的接口使能与 VP 选择、DSP_INFACE_CTRL 的分频、AUTO_GATING 的接口像素时钟使能）
// [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:4415-4520、24399-24403]；LINKQP 随 HDPTX PHY 的链路时钟（开发板实测：
// 复位后 PHY 锁相、VOP2 接口未生效时 cmu_status 为 0x0000025a，只有 LINKQP 开着）[推断]。行里给出
// 这几项此刻的读回与窗口电源域，复位只有一次机会：这一口判失败，复位不重做，原因从这一行与复位的恢复行读出。
// VOP2 的这几项在 SYS_CTRL 块里，不在窗口电源域里，任意时刻可读。
static VOID
RkgDispHdmiQpResetWhy (_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Cmu, _In_ ULONG ClkOff, _In_ ULONG WaitedMs)
{
  GpuLog('E', RKG_DISP_LOG_HDMI " port %u display reset relight: controller clocks off (cmu_status 0x%08x: ipi_clk_off "
         "%u vidqpclk_off %u linkqpclk_off %u) after %u ms; vop2 now: dsp_if_en 0x%08x dsp_if_ctrl 0x%08x dsp_if_pol "
         "0x%08x auto_gating 0x%08x SYS_PD_CTRL 0x%08x SYS_STATUS0 0x%08x (written back before the relight: see the "
         "disp.reset restore lines); this port is judged failed, the reset is not retried", Port, Cmu,
         (ClkOff & RKG_DISP_HDMIQP_CMU_IPI_CLK_OFF) ? 1u : 0u, (ClkOff & RKG_DISP_HDMIQP_CMU_VIDQPCLK_OFF) ? 1u : 0u,
         (ClkOff & RKG_DISP_HDMIQP_CMU_LINKQPCLK_OFF) ? 1u : 0u, WaitedMs,
         RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN), RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_CTRL),
         RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_POL), RkgDispVop2ReadReg(Disp, RKG_DISP_RST_SAVE_AUTO_GATING),
         RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_PD_CTRL), RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_SYS_STATUS0));
}

BOOLEAN
RkgDispHdmiQpCtrlConfig (_Inout_ PRKG_DISP Disp, _In_ ULONG Port,
                         _In_ const RKG_DISP_HDMIQP_AVI_CFG *Avi, _In_ uint32_t Bpc)
{
  RKG_DISP_HDMIQP_CTX C;
  ULONG               Cmu;
  ULONG               ClkOff;
  ULONG               Val;
  ULONG               WaitedMs;
  ULONG64             Start100ns;
  ULONG64             Now100ns;
  ULONG64             Qpc;
  uint32_t            Vic;
  uint32_t            Itc;
  uint32_t            Cn;
  uint32_t            GrfBpc;      // VO GRF 位深字段按的位深（4:2:2 恒为 8）
  uint32_t            SinkHdmi;
  uint32_t            SinkHdmi2;
  uint32_t            SwDisableOk;
  uint32_t            Steps;
  uint32_t            StepIdx;
  RKG_DISP_HDMIQP_STEP Plan[RKG_DISP_HDMIQP_STEP_MAX];

  if (Avi == NULL) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u ctrl config: no avi parameter; nothing written", Port);
    return FALSE;
  }
  Vic = Avi->AviVic;                           // AVI 写这个 VIC（规则算出的值；模式的 VIC 在 Avi->Vic，量化范围与日志按它）
  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, "ctrl config")) {
    return FALSE;
  }
  // 端口 0：换模式第 0 步已经调 GrfIomux 只读核对过一次，这里在访问控制器之前再核一次，防第 0 步之后有变。
  // 对不上时控制器一个偏移都不访问，调用方按失败写回快照。
  if (C.Qp->PrepReadOnly && !RkgDispHdmiQpPrepVerify(&C)) {
    return FALSE;
  }
  if (!RkgDispHdmiQpMapHdmi(&C) || !RkgDispHdmiQpMapGrf(&C)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u ctrl config: cannot map hdmi %08llx / vo grf %08llx, nothing written",
           Port, C.Hw->HdmiPa, C.Hw->GrfPa);
    RkgDispHdmiQpUnmap(&C);
    return FALSE;
  }

  // 访问 0xB0 以外的控制器寄存器之前先读 CMU_STATUS：三路时钟（IPI / VIDQP / LINKQP）的 off 位全 0 才放行。
  // 有任一路关着时读改写这批寄存器会蓝屏（原因与判据见 docs/display/hdmi/controller/README.md 的排障一节）。
  if (!RkgDispHdmiQpHdmiAllowed(&C, RKG_DISP_HDMIQP_CMU_STATUS, 0)) {
    RkgDispHdmiQpUnmap(&C);
    return FALSE;
  }
  // 三路时钟随本口 VP 的像素流开与关（先出时序，时钟才全开）。换模式把 VP 撤回再点亮之后，CMU 重新放开
  // 这三路有滞后：开发板实测 74.25 MHz 的换模式在提交确认后
  // 13~26 µs 读是 0x24a（ipi+vidqp 关），同一拍重试或几十 ms 后是 0x255，而且提交确认之后的图层绑定按
  // 一帧（15~31 ms）自清——像素流当时已经在跑，只是守卫读得太早。因此关着时按预算轮询等它开，
  // 不再一读到关就跳过（跳过留下的输出没配控制器，开发板出的是错位与停格的画面）。等待时长按中断时刻
  // 实测（KeDelayExecutionThread 的 5 ms 会按 15.6 ms 的时钟中断取整，按名义值累计会少算）。
  if (!RkgDispHdmiQpCmuClocksOn(C.Hdmi, &Cmu, &ClkOff)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u ctrl config guard: cmu_status 0x%08x, clocks off (0x%02x); waiting up "
           "to %u ms for ipi/vidqp/linkqp (the vp pixel stream starts the controller clocks)", Port, Cmu, ClkOff,
           RKG_DISP_HDMIQP_CMU_WAIT_TIMEOUT_MS);
    GpuLogPersist();
    Start100ns = KeQueryInterruptTimePrecise(&Qpc);
    for (;;) {
      LARGE_INTEGER Interval;

      Interval.QuadPart = -(LONGLONG)(RKG_DISP_HDMIQP_CMU_WAIT_INTERVAL_MS * 10000u);
      KeDelayExecutionThread(KernelMode, FALSE, &Interval);
      if (RkgDispHdmiQpCmuClocksOn(C.Hdmi, &Cmu, &ClkOff)) {
        break;
      }
      Now100ns = KeQueryInterruptTimePrecise(&Qpc);
      WaitedMs = (ULONG)((Now100ns - Start100ns) / 10000ull);
      if (WaitedMs >= RKG_DISP_HDMIQP_CMU_WAIT_TIMEOUT_MS) {
        GpuLog('E', RKG_DISP_LOG_HDMI " port %u ctrl config: cmu_status 0x%08x, clocks off (0x%02x) after %u ms; "
               "controller config refused (ipi/vidqp/linkqp never came on; the mode change fails)", Port, Cmu, ClkOff,
               WaitedMs);
        if (InterlockedCompareExchange(&Disp->Reset.ResetRelight, 0, 0) != 0) {
          RkgDispHdmiQpResetWhy(Disp, Port, Cmu, ClkOff, WaitedMs);
        }
        GpuLogPersist();
        RkgDispHdmiQpUnmap(&C);
        return FALSE;
      }
    }
    Now100ns = KeQueryInterruptTimePrecise(&Qpc);
    WaitedMs = (ULONG)((Now100ns - Start100ns) / 10000ull);
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u ctrl config guard: clocks came on after %u ms (cmu_status 0x%08x)",
           Port, WaitedMs, Cmu);
  }
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u ctrl config guard: cmu_status 0x%08x, ipi/vidqp/linkqp all on", Port, Cmu);
  // 从第一笔写到 CMU_STATUS 读完持本口 DdcLock：控制器配置不与本口 DDC 事务交错（RkgDispDdcLinkHold）。点亮、换模式
  // 与电源恢复都经过控制器配置：本口 I2CM 在下一次 DDC 事务时重新初始化（厂商驱动在绑定与恢复时做初始化
  // [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:5135、5425]）。Hold 只清标记，不访问 I2CM。
  RkgDispDdcLinkHold(Disp, Port);

  // 音频寄存器在本口的时钟守卫之后只读记录一次（第二个口；第一个口不访问）。音频模块再核对 I2S6 MCLK 的
  // CRU 选择器、门控与复位，未按测试表配置时跳过整组读取；Cmu 直接复用上面的读值，不重复访问控制器。
  RkgDispAudioDumpOnce(C.Hdmi, Port, Cmu);

  GpuLog('I', RKG_DISP_LOG_HDMI " port %u ctrl config start (vic %u, vendor dw_hdmi_qp_setup order minus scdc/avmute)",
         Port, Vic);
  GpuLogPersist();

  // 步骤 1/6：颜色格式与位深（EDK2 :977 的 Rk3588SetColorFormat：[3:0] 编码、[7:4] 位深，hiword 写掩码
  // 是 [7:0]）。编码 0 = RGB、1 = YCbCr 4:2:2、2 = YCbCr 4:4:4、3 = YCbCr 4:2:0；位深字段按
  // RkgDispCalcWirePhyBpc 取：为 10 时在这一笔之后补一笔只改 [7:4] 的写（值 6），为 8 时不补。4:2:2 的 10、12 位
  // 按 8 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2045-2048]。Wire.Port[].Bits 仍记 Bpc。
  // EDK2 把它放在 DwHdmiQpSetup 体内，属配置阶段，所以随配置一起跳过。
  GrfBpc = RkgDispCalcWirePhyBpc(Avi->Encoding, Bpc);
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u step 1/6: color format %s %ubpc, grf depth %u bpc (vo_con 0x%02x [7:0] = %lu, "
         "write 0x%08x)%s", Port, RkgDispCalcYuvName(Avi->Encoding), Bpc, GrfBpc, C.Qp->VoConOff,
         (ULONG)(Avi->Encoding & 0xFu), C.Qp->VoColorMask << 16, (GrfBpc == 10u) ? " + depth [7:4] = 6" : "");
  GpuLogPersist();
  RkgDispHdmiQpGrfWrite(C.Grf, C.Qp->VoConOff, C.Qp->VoColorMask, Avi->Encoding & 0xFu);
  if (GrfBpc == 10u) {
    // 写入值 = (0xF0 << 16) | (6 << 4)；单测把 RkgDispHdmiQpDepthWrite(10) 钉成同一个数。
    RkgDispHdmiQpGrfWrite(C.Grf, C.Qp->VoConOff, RKG_DISP_HDMIQP_DEPTH_MASK, RKG_DISP_HDMIQP_DEPTH_10BPC);
  }

  // 步骤 2～5 按写入计划 RkgDispHdmiQpCtrlPlan 执行：厂商驱动 dw_hdmi_qp_setup 的 HDMI 与 DVI 两支。显示器是不是
  // HDMI 按目标 EDID 有没有 HDMI VSDB 判，没有解析出的 EDID 时按 HDMI（RkgDispHdmiQpSinkKind）。扰码与显示器
  // SCDC 由点亮序列随后的链路设置做。端口 0 的每笔仍过 hdmi0 的访问白名单（GLOBAL_SWDISABLE 0x044 与 LINK_CONFIG0
  // 都在名单里）；名单里没有 0x044 时计划不含这一笔，写一行原因。
  RkgDispHdmiQpSinkKind(Disp, Port, &SinkHdmi, &SinkHdmi2);
  SwDisableOk = (Port != RKG_DISP_PORT0 ||
                 RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_GLOBAL_SWDISABLE, 1u) == RKG_DISP_HDMI0_ACCESS_OK) ? 1u : 0u;
  if (SwDisableOk == 0u && InterlockedCompareExchange(&mSwDisableSkipLogged, 1, 0) == 0) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port 0 tmds op mode: GLOBAL_SWDISABLE (offset 0x%03x) not written: %s",
           RKG_DISP_HDMIQP_GLOBAL_SWDISABLE,
           RkgDispCalcHdmi0AccessName(RkgDispCalcHdmi0Access(RKG_DISP_HDMIQP_GLOBAL_SWDISABLE, 1u)));
  }
  Steps = RkgDispHdmiQpCtrlPlan(SinkHdmi, SwDisableOk, Plan);
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u steps 2-5: %s sink (edid valid %lu, hdmi 2.0 %u), %u write(s)%s", Port,
         (SinkHdmi != 0u) ? "hdmi" : "dvi", Disp->Tgt[Port].EdidInfoValid, SinkHdmi2, Steps,
         (SinkHdmi != 0u) ? "" : "; no infoframes for a dvi sink");
  GpuLogPersist();
  Itc = 0u;
  Cn = 0u;
  for (StepIdx = 0; StepIdx < Steps; StepIdx++) {
    const RKG_DISP_HDMIQP_STEP *S = &Plan[StepIdx];

    if (S->Off == RKG_DISP_HDMIQP_STEP_AVI) {
      RkgDispHdmiQpAviWrite(Disp, &C, Avi, SinkHdmi2, "step 4/6", &Itc, &Cn);
      continue;
    }
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u step %u/%u: 0x%03x [mask 0x%x] = 0x%x", Port, StepIdx + 1u, Steps, S->Off,
           S->Mask, S->Val);
    RkgDispHdmiQpHdmiMod(&C, S->Off, S->Mask, S->Val);
  }
  if (SinkHdmi != 0u) {
    // HDMI VIC 的厂商信息帧不发：HDMI VIC 1～4 的四档 4K24/25/30（CTA VIC 95、94、93、98）按 HDMI 1.4b 该由它带
    // HDMI VIC；本驱动只发立体 3D 的厂商信息帧，不能兼作 HDMI VIC 的载体，这一档的 AVI VIC 由 RkgDispHdmiQpAviVic
    // 的规则决定。立体 3D 的厂商信息帧在控制器配置之后由 VSI 写入函数写。
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u hdmi-vic vsi not sent (hdmi vic %u: %s)", Port, Avi->HdmiVic,
           (Avi->HdmiVic != 0u) ? "hdmi vic 1-4 mode; stereo 3d vsi cannot carry it" : "the mode has no hdmi vic");
  }

  // 步骤 6/6：读一次 CMU_STATUS 打日志（EDK2 与 Linux 都不读它，这里只为开发板对照时钟状态）
  Val = RkgDispHdmiQpHdmiRead(&C, RKG_DISP_HDMIQP_CMU_STATUS);
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u step 6/6: cmu_status 0x%08x (ipi_clk_off %u vidqpclk_off %u linkqpclk_off "
         "%u; 0 = on); ctrl config done", Port, Val, (Val & RKG_DISP_HDMIQP_CMU_IPI_CLK_OFF) ? 1u : 0u,
         (Val & RKG_DISP_HDMIQP_CMU_VIDQPCLK_OFF) ? 1u : 0u, (Val & RKG_DISP_HDMIQP_CMU_LINKQPCLK_OFF) ? 1u : 0u);
  GpuLogPersist();
  RkgDispDdcLinkRelease(Disp, Port);

  RkgDispHdmiQpUnmap(&C);
  if (C.Refused != 0) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u ctrl config: %lu controller access(es) refused by the hdmi0 check; "
           "treat the config as failed", Port, C.Refused);
    return FALSE;
  }
  // 真的写成了才记：只换内容类型时按这一份重建 AVI，0xE03 的 wire 块也读这一份。
  RkgDispHdmiQpAviNote(Disp, Port, Avi, Itc, Cn);
  Disp->Output.Wire.Port[Port].Bits = Bpc;
  return TRUE;
}

// 造帧、写五个字、置 AVI_TX_EN；颜色格式、HDCP 与 VSI 等其余步骤不重做。DVI 显示器不写，返回 TRUE、*Skipped = TRUE。
BOOLEAN
RkgDispHdmiQpAviRewrite (_Inout_ PRKG_DISP Disp, _In_ ULONG Port,
                         _In_ const RKG_DISP_HDMIQP_AVI_CFG *Avi, _Out_ BOOLEAN *Skipped)
{
  RKG_DISP_HDMIQP_CTX C;
  ULONG               Cmu;
  ULONG               ClkOff;
  uint32_t            Itc;
  uint32_t            Cn;
  uint32_t            SinkHdmi;
  uint32_t            SinkHdmi2;

  if (Skipped != NULL) {
    *Skipped = FALSE;
  }
  if (Avi == NULL) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u avi rewrite: no avi parameter; nothing written", Port);
    return FALSE;
  }
  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, "avi rewrite")) {
    return FALSE;
  }
  // 端口 0（FirstPortModeset = 1 时才会走到这里）：与控制器配置同一道只读核对，对不上就一笔不写。
  if (C.Qp->PrepReadOnly && !RkgDispHdmiQpPrepVerify(&C)) {
    return FALSE;
  }
  if (!RkgDispHdmiQpMapHdmi(&C)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u avi rewrite: cannot map hdmi %08llx; nothing written", Port,
           C.Hw->HdmiPa);
    return FALSE;
  }
  if (!RkgDispHdmiQpHdmiAllowed(&C, RKG_DISP_HDMIQP_CMU_STATUS, 0)) {
    RkgDispHdmiQpUnmap(&C);
    return FALSE;
  }
  if (!RkgDispHdmiQpCmuClocksOn(C.Hdmi, &Cmu, &ClkOff)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u avi rewrite guard: cmu_status 0x%08x, clocks off (0x%02x); avi not "
           "rewritten (needs ipi/vidqp/linkqp all on)", Port, Cmu, ClkOff);
    GpuLogPersist();
    RkgDispHdmiQpUnmap(&C);
    if (Skipped != NULL) {
      *Skipped = TRUE;
    }
    return TRUE;
  }

  RkgDispHdmiQpSinkKind(Disp, Port, &SinkHdmi, &SinkHdmi2);
  if (SinkHdmi == 0u) {
    // DVI 显示器不收信息帧（控制器配置的 DVI 一支已清 AVI 使能）：不写，按跳过返回
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u avi rewrite: dvi sink (edid has no hdmi vsdb); no avi is sent", Port);
    RkgDispHdmiQpUnmap(&C);
    if (Skipped != NULL) {
      *Skipped = TRUE;
    }
    return TRUE;
  }
  RkgDispHdmiQpAviWrite(Disp, &C, Avi, SinkHdmi2, "avi rewrite", &Itc, &Cn);
  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_AVI_TX_EN, RKG_DISP_HDMIQP_AVI_TX_EN);
  RkgDispHdmiQpUnmap(&C);
  if (C.Refused != 0) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u avi rewrite: %lu controller access(es) refused by the hdmi0 check; "
           "treat the rewrite as failed", Port, C.Refused);
    return FALSE;
  }
  RkgDispHdmiQpAviNote(Disp, Port, Avi, Itc, Cn);
  return TRUE;
}

// 只按目标记录的内容类型重写 AVI：用本口最后一次写成的 AVI 参数重建同一帧，五个字与 AVI_TX_EN 一起重写。
// 本口还没写成过 AVI 时没有可重建的帧，返回 FALSE 并写原因；CMU 守卫跳过时返回 FALSE、*Skipped = TRUE。
// PASSIVE，调用方持 Disp->Lock。
BOOLEAN
RkgDispHdmiQpAviContentSet (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ BOOLEAN *Skipped,
                            _Out_ PCSTR *Why)
{
  RKG_DISP_HDMIQP_AVI_CFG Avi;
  BOOLEAN                 GuardSkipped = FALSE;

  if (Skipped != NULL) {
    *Skipped = FALSE;
  }
  if (Why != NULL) {
    *Why = NULL;
  }
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    if (Why != NULL) {
      *Why = "bad parameter";
    }
    return FALSE;
  }
  if (Disp->InfoFrame.AviLast[Port].Valid == 0u) {
    if (Why != NULL) {
      *Why = "no avi frame has been written on this port";
    }
    return FALSE;
  }
  RtlZeroMemory(&Avi, sizeof(Avi));
  Avi.Vic = Disp->InfoFrame.AviLast[Port].Vic;
  Avi.AviVic = Disp->InfoFrame.AviLast[Port].AviVic;
  Avi.Q = Disp->InfoFrame.AviLast[Port].Q;
  Avi.Qs = Disp->InfoFrame.AviLast[Port].Qs;
  Avi.Qy = Disp->InfoFrame.AviLast[Port].Qy;
  Avi.Source = Disp->InfoFrame.AviLast[Port].Source;
  Avi.Encoding = Disp->Output.Wire.Port[Port].Encoding;   // 本口实际出的编码只记在 Wire.Port[] 一处
  Avi.Colorimetry = Disp->InfoFrame.AviLast[Port].Colorimetry;
  if (!RkgDispHdmiQpAviRewrite(Disp, Port, &Avi, &GuardSkipped)) {
    if (Skipped != NULL) {
      *Skipped = GuardSkipped;
    }
    if (Why != NULL) {
      *Why = (GuardSkipped != FALSE) ? "avi rewrite skipped (controller clocks are off)" : "avi rewrite failed";
    }
    return FALSE;
  }
  if (GuardSkipped != FALSE) {
    if (Skipped != NULL) {
      *Skipped = TRUE;
    }
    if (Why != NULL) {
      *Why = "avi rewrite skipped (controller clocks are off)";
    }
    return FALSE;
  }
  return TRUE;
}

// 状态的固定英文名称（日志用；程序输出英文）。
static const char *
RkgDispHdmiQpVsiStateName (uint32_t State)
{
  switch (State) {
    case RKG_DISP_VSI_STATE_3D:
      return "3d frame packing";
    case RKG_DISP_VSI_STATE_2D_TRAILER:
      return "2d trailer";
    case RKG_DISP_VSI_STATE_UNKNOWN:
      return "unknown";
    case RKG_DISP_VSI_STATE_OFF:
    default:
      return "off";
  }
}

// VSI 访问前的公共开场：端口前提、固件准备核对、映射与 CMU 时钟守卫。守卫跳过时返回 TRUE、*Skipped = TRUE。
static BOOLEAN
RkgDispHdmiQpVsiBegin (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR What, _Out_ PRKG_DISP_HDMIQP_CTX C,
                       _Out_opt_ BOOLEAN *Skipped, _Out_opt_ PCSTR *Why)
{
  ULONG Cmu;
  ULONG ClkOff;

  if (Skipped != NULL) {
    *Skipped = FALSE;
  }
  if (Why != NULL) {
    *Why = NULL;
  }
  RtlZeroMemory(C, sizeof(*C));
  if (!RkgDispHdmiQpBegin(Disp, Port, C, What)) {
    if (Why != NULL) {
      *Why = "port is not usable";
    }
    return FALSE;
  }
  if (C->Qp->PrepReadOnly && !RkgDispHdmiQpPrepVerify(C)) {
    if (Why != NULL) {
      *Why = "the firmware preparation check failed";
    }
    return FALSE;
  }
  if (!RkgDispHdmiQpMapHdmi(C)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u %s: cannot map hdmi %08llx; nothing written", Port, What, C->Hw->HdmiPa);
    if (Why != NULL) {
      *Why = "cannot map the controller window";
    }
    return FALSE;
  }
  if (!RkgDispHdmiQpHdmiAllowed(C, RKG_DISP_HDMIQP_CMU_STATUS, 0)) {
    RkgDispHdmiQpUnmap(C);
    if (Why != NULL) {
      *Why = "the cmu_status read was refused";
    }
    return FALSE;
  }
  if (!RkgDispHdmiQpCmuClocksOn(C->Hdmi, &Cmu, &ClkOff)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u %s guard: cmu_status 0x%08x, clocks off (0x%02x); not written (needs "
           "ipi/vidqp/linkqp all on)", Port, What, Cmu, ClkOff);
    GpuLogPersist();
    RkgDispHdmiQpUnmap(C);
    if (Skipped != NULL) {
      *Skipped = TRUE;
    }
    if (Why != NULL) {
      *Why = "controller clocks are off";
    }
    return TRUE;
  }
  return TRUE;
}

// 写成或停成之前的读回/访问失败不能把硬件说成确定没发：使能位或部分内容可能已经写进去。把状态记成
// UNKNOWN；下一次非立体编程仍会补 2D 尾随帧，关停与拔线也会再清一次。重复失败不刷行。
static VOID
RkgDispHdmiQpVsiMarkUnknown (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR What, _In_ PCSTR Detail)
{
  uint32_t Old;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  Old = (uint32_t)Disp->InfoFrame.VsiState[Port];
  if (Old == RKG_DISP_VSI_STATE_UNKNOWN) {
    return;
  }
  Disp->InfoFrame.VsiState[Port] = RKG_DISP_VSI_STATE_UNKNOWN;
  Disp->InfoFrame.VsiRepeat[Port] = 0;
  GpuLog('W', RKG_DISP_LOG_HDMI " port %u vsi unknown: state %s -> unknown during %s (%s); the hardware is not "
         "confirmed off", Port, RkgDispHdmiQpVsiStateName(Old), (What != NULL) ? What : "vsi access",
         (Detail != NULL) ? Detail : "readback or access failed");
  GpuLogPersist();
}

// 访问收尾统一核对白名单拒绝计数；有被拒的访问时写 E、返回 FALSE。
static BOOLEAN
RkgDispHdmiQpVsiEndCheck (_In_ ULONG Port, _In_ PCSTR What, _In_ PRKG_DISP_HDMIQP_CTX C, _Out_opt_ PCSTR *Why)
{
  if (C->Refused == 0) {
    return TRUE;
  }
  GpuLog('E', RKG_DISP_LOG_HDMI " port %u %s: %lu controller access(es) refused by the hdmi0 check; treat the write "
         "as failed", Port, What, C->Refused);
  if (Why != NULL) {
    *Why = "a controller access was refused";
  }
  return FALSE;
}

BOOLEAN
RkgDispHdmiQpVsiFrameSet (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t State,
                          _In_ uint32_t LogClockKhz, _In_ uint32_t LogWidth, _In_ uint32_t LogHeight,
                          _Out_opt_ BOOLEAN *Skipped, _Out_opt_ PCSTR *Why)
{
  RKG_DISP_HDMIQP_CTX C;
  uint8_t             Buf[RKG_S3D_VSI_FRAME_PACKING_LEN];
  uint32_t            Words[RKG_DISP_HDMIQP_VSI_WORDS];
  ULONG               Readback[RKG_DISP_HDMIQP_VSI_WORDS];
  ULONG               PktEn;
  ULONG               Config1;
  uint32_t            Kind;
  uint32_t            Len;
  uint32_t            N;
  uint32_t            I;
  uint32_t            Bad;
  uint32_t            Old;
  uint32_t            Repeat;
  BOOLEAN             Sk;

  if (Why != NULL) {
    *Why = NULL;
  }
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    if (Why != NULL) {
      *Why = "bad parameter";
    }
    return FALSE;
  }
  if (State == RKG_DISP_VSI_STATE_3D) {
    Kind = RKG_S3D_VSI_FRAME_PACKING;
  } else if (State == RKG_DISP_VSI_STATE_2D_TRAILER) {
    Kind = RKG_S3D_VSI_2D_TRAILER;
  } else {
    if (Why != NULL) {
      *Why = "bad vsi state";
    }
    return FALSE;
  }
  Len = RkgS3dVsiPack(Kind, Buf, sizeof(Buf));
  N = (Len != 0u) ? RkgS3dVsiWords(Buf, Len, Words, RKG_DISP_HDMIQP_VSI_WORDS) : 0u;
  if (N != RKG_DISP_HDMIQP_VSI_WORDS) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u vsi: the frame packer returned %u word(s), want %u", Port, N,
           RKG_DISP_HDMIQP_VSI_WORDS);
    if (Why != NULL) {
      *Why = "the frame packer did not return three words";
    }
    return FALSE;
  }
  Sk = FALSE;
  if (!RkgDispHdmiQpVsiBegin(Disp, Port, "vsi infoframe", &C, &Sk, Why)) {
    return FALSE;
  }
  if (Sk) {
    if (Skipped != NULL) {
      *Skipped = TRUE;
    }
    return TRUE;
  }

  // 与 Linux 的信息帧写序相同：先停这一类包，再写内容字，清 field-rate，最后开使能。
  GpuLogPersist();
  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_VSI_TX_EN, 0);
  for (I = 0; I < RKG_DISP_HDMIQP_VSI_WORDS; I++) {
    RkgDispHdmiQpHdmiWrite(&C, RKG_DISP_HDMIQP_VSI_CONTENTS0 + 4u * I, Words[I]);
  }
  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_CONFIG1, RKG_DISP_HDMIQP_VSI_FIELDRATE, 0);
  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_VSI_TX_EN, RKG_DISP_HDMIQP_VSI_TX_EN);
  for (I = 0; I < RKG_DISP_HDMIQP_VSI_WORDS; I++) {
    Readback[I] = RkgDispHdmiQpHdmiRead(&C, RKG_DISP_HDMIQP_VSI_CONTENTS0 + 4u * I);
  }
  Config1 = RkgDispHdmiQpHdmiRead(&C, RKG_DISP_HDMIQP_PKT_CONFIG1);
  PktEn = RkgDispHdmiQpHdmiRead(&C, RKG_DISP_HDMIQP_PKT_EN);
  RkgDispHdmiQpUnmap(&C);
  if (!RkgDispHdmiQpVsiEndCheck(Port, "vsi infoframe", &C, Why)) {
    RkgDispHdmiQpVsiMarkUnknown(Disp, Port, "vsi infoframe", "a controller access was refused");
    return FALSE;
  }
  Bad = 0xFFFFFFFFu;
  for (I = 0; I < RKG_DISP_HDMIQP_VSI_WORDS; I++) {
    if (Readback[I] != Words[I]) {
      Bad = I;
      break;
    }
  }
  if (Bad != 0xFFFFFFFFu) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u vsi infoframe: readback mismatch at word %u (wrote 0x%08x, read "
           "0x%08x), pkt_en 0x%08x", Port, Bad, Words[Bad], Readback[Bad], PktEn);
    if (Why != NULL) {
      *Why = "the readback does not match";
    }
    RkgDispHdmiQpVsiMarkUnknown(Disp, Port, "vsi infoframe", "the contents readback does not match");
    return FALSE;
  }
  if ((Config1 & RKG_DISP_HDMIQP_VSI_FIELDRATE) != 0 || (PktEn & RKG_DISP_HDMIQP_VSI_TX_EN) == 0) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u vsi infoframe: enable readback mismatch (pkt_en 0x%08x, pkt_config1 "
           "0x%08x)", Port, PktEn, Config1);
    if (Why != NULL) {
      *Why = "the enable readback does not match";
    }
    RkgDispHdmiQpVsiMarkUnknown(Disp, Port, "vsi infoframe", "the enable readback does not match");
    return FALSE;
  }

  Old = (uint32_t)Disp->InfoFrame.VsiState[Port];
  if (Old == State && Disp->InfoFrame.VsiRepeat[Port] != 0xFFFFFFFFul) {
    Disp->InfoFrame.VsiRepeat[Port]++;
  } else if (Old != State) {
    Disp->InfoFrame.VsiRepeat[Port] = 0;
  }
  Repeat = (uint32_t)Disp->InfoFrame.VsiRepeat[Port];
  Disp->InfoFrame.VsiState[Port] = State;
  // 状态变化写一行；同一状态因换模式重写只计数，每 16 次补一行。
  if (Old != State || (Repeat % 16u) == 0u) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u vsi %s: state %s -> %s, mode %ux%u clock %u khz, readback ok "
           "(contents 0x%08x 0x%08x 0x%08x, pkt_en 0x%08x, repeats %u)", Port, RkgDispHdmiQpVsiStateName(State),
           RkgDispHdmiQpVsiStateName(Old), RkgDispHdmiQpVsiStateName(State), LogWidth, LogHeight, LogClockKhz,
           Words[0], Words[1], Words[2], PktEn, Repeat);
    GpuLogPersist();
  }
  return TRUE;
}

BOOLEAN
RkgDispHdmiQpVsiOff (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_opt_ BOOLEAN *Skipped, _Out_opt_ PCSTR *Why)
{
  RKG_DISP_HDMIQP_CTX C;
  ULONG               PktEn;
  uint32_t            Old;
  BOOLEAN             Sk;

  if (Why != NULL) {
    *Why = NULL;
  }
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    if (Why != NULL) {
      *Why = "bad parameter";
    }
    return FALSE;
  }
  Sk = FALSE;
  if (!RkgDispHdmiQpVsiBegin(Disp, Port, "vsi infoframe off", &C, &Sk, Why)) {
    return FALSE;
  }
  if (Sk) {
    if (Skipped != NULL) {
      *Skipped = TRUE;
    }
    return TRUE;
  }
  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_VSI_TX_EN, 0);
  PktEn = RkgDispHdmiQpHdmiRead(&C, RKG_DISP_HDMIQP_PKT_EN);
  RkgDispHdmiQpUnmap(&C);
  if (!RkgDispHdmiQpVsiEndCheck(Port, "vsi infoframe off", &C, Why)) {
    RkgDispHdmiQpVsiMarkUnknown(Disp, Port, "vsi infoframe off", "a controller access was refused");
    return FALSE;
  }
  if ((PktEn & RKG_DISP_HDMIQP_VSI_TX_EN) != 0) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u vsi infoframe off: pkt_en readback 0x%08x, vsi_tx_en is still set", Port,
           PktEn);
    if (Why != NULL) {
      *Why = "the enable bit did not clear";
    }
    return FALSE;
  }
  Old = (uint32_t)Disp->InfoFrame.VsiState[Port];
  Disp->InfoFrame.VsiState[Port] = RKG_DISP_VSI_STATE_OFF;
  Disp->InfoFrame.VsiRepeat[Port] = 0;
  if (Old != RKG_DISP_VSI_STATE_OFF) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u vsi off: state %s -> off, pkt_en 0x%08x", Port,
           RkgDispHdmiQpVsiStateName(Old), PktEn);
    GpuLogPersist();
  }
  return TRUE;
}

// 写或停 DRM 静态元数据信息帧。顺序照 dw-hdmi-qp 的 write_hdr_drm_infoframe：先清 DRMI_TX_EN，再写
// 八个字，清 DRMI_FIELDRATE，最后置 DRMI_TX_EN；写后读回八个字与使能位比对。Frame 为空时只清使能。每口的状态在
// Disp->InfoFrame.Drm[Port]：在发与否、最后写成的帧、序号与同一帧重写的次数。换帧写一行日志，同一帧重写只加计数。
// Quiet = 0 时守卫跳过的 W 行照旧写并落盘；Quiet = 1 时这一行降为 D，由热插拔线程按（口，序号）限流后写 W。
// PASSIVE，调用方持 Disp->Lock。
static BOOLEAN
RkgDispHdmiQpDrmFrameSetEx (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_ const uint8_t *Frame,
                            _In_ uint32_t Seq, _Out_opt_ BOOLEAN *Skipped, _Out_opt_ PCSTR *Why,
                            _In_ BOOLEAN Quiet)
{
  RKG_DISP_HDMIQP_CTX C;
  RKG_DISP_BASE_WRITE Plan[RKG_DISP_DRM_WRITE_COUNT];
  ULONG               Readback[RKG_DISP_DRM_WRITE_COUNT];
  ULONG               Cmu;
  ULONG               ClkOff;
  ULONG               PktEn;
  uint32_t            N;
  uint32_t            I;
  uint32_t            Bad;
  BOOLEAN             Same = FALSE;

  if (Skipped != NULL) {
    *Skipped = FALSE;
  }
  if (Why != NULL) {
    *Why = NULL;
  }
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    if (Why != NULL) {
      *Why = "bad parameter";
    }
    return FALSE;
  }
  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, "drm infoframe")) {
    if (Why != NULL) {
      *Why = "port is not usable";
    }
    return FALSE;
  }
  // 端口 0：与控制器配置、AVI 重写同一道只读核对，对不上就一笔不写。
  if (C.Qp->PrepReadOnly && !RkgDispHdmiQpPrepVerify(&C)) {
    if (Why != NULL) {
      *Why = "the firmware preparation check failed";
    }
    return FALSE;
  }
  if (!RkgDispHdmiQpMapHdmi(&C)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u drm infoframe: cannot map hdmi %08llx; nothing written", Port,
           C.Hw->HdmiPa);
    if (Why != NULL) {
      *Why = "cannot map the controller window";
    }
    return FALSE;
  }
  if (!RkgDispHdmiQpHdmiAllowed(&C, RKG_DISP_HDMIQP_CMU_STATUS, 0)) {
    RkgDispHdmiQpUnmap(&C);
    if (Why != NULL) {
      *Why = "the cmu_status read was refused";
    }
    return FALSE;
  }
  if (!RkgDispHdmiQpCmuClocksOn(C.Hdmi, &Cmu, &ClkOff)) {
    if (Quiet) {
      GpuLog('D', RKG_DISP_LOG_HDMI " port %u drm infoframe guard: cmu_status 0x%08x, clocks off (0x%02x); not "
             "written (needs ipi/vidqp/linkqp all on)", Port, Cmu, ClkOff);
    } else {
      GpuLog('W', RKG_DISP_LOG_HDMI " port %u drm infoframe guard: cmu_status 0x%08x, clocks off (0x%02x); not "
             "written (needs ipi/vidqp/linkqp all on)", Port, Cmu, ClkOff);
      GpuLogPersist();
    }
    RkgDispHdmiQpUnmap(&C);
    if (Skipped != NULL) {
      *Skipped = TRUE;
    }
    if (Why != NULL) {
      *Why = "controller clocks are off";
    }
    return TRUE;
  }

  // 空帧：只清使能，读回确认这一位已经是 0。状态从"在发"变成"停"时写一行，已经是停的不再写。
  if (Frame == NULL) {
    RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_DRMI_TX_EN, 0);
    PktEn = RkgDispHdmiQpHdmiRead(&C, RKG_DISP_HDMIQP_PKT_EN);
    RkgDispHdmiQpUnmap(&C);
    if (C.Refused != 0) {
      GpuLog('E', RKG_DISP_LOG_HDMI " port %u drm infoframe off: %lu controller access(es) refused by the hdmi0 "
             "check; treat the stop as failed", Port, C.Refused);
      if (Why != NULL) {
        *Why = "a controller access was refused";
      }
      return FALSE;
    }
    if ((PktEn & RKG_DISP_HDMIQP_DRMI_TX_EN) != 0) {
      GpuLog('E', RKG_DISP_LOG_HDMI " port %u drm infoframe off: pkt_en readback 0x%08x, drmi_tx_en is still set",
             Port, PktEn);
      if (Why != NULL) {
        *Why = "the enable bit did not clear";
      }
      return FALSE;
    }
    if (Disp->InfoFrame.Drm[Port].On != 0) {
      Disp->InfoFrame.Drm[Port].On = 0;
      Disp->InfoFrame.Drm[Port].Seq = Seq;
      GpuLog('I', RKG_DISP_LOG_HDMI " port %u drm infoframe off (pkt_en 0x%08x, seq %u)", Port, PktEn, Seq);
      GpuLogPersist();
    }
    return TRUE;
  }

  N = RkgDispCalcDrmWriteTable(Frame, Plan, RKG_DISP_DRM_WRITE_COUNT);
  if (N != RKG_DISP_DRM_WRITE_COUNT) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u drm infoframe: the write table came back with %u word(s), want %u",
           Port, N, RKG_DISP_HDMIQP_DRMI_WORDS);
    RkgDispHdmiQpUnmap(&C);
    if (Why != NULL) {
      *Why = "the write table is not eight words";
    }
    return FALSE;
  }
  // 同一帧：内容与最后写成的那一帧逐字节相同，且这一口还在发。硬件照写（调用方可能换了序号），日志只加计数。
  Same = (Disp->InfoFrame.Drm[Port].Valid != 0 && Disp->InfoFrame.Drm[Port].On != 0 &&
          RtlEqualMemory(Frame, Disp->InfoFrame.Drm[Port].Frame, RKG_DISP_DRM_FRAME_BYTES) != FALSE);

  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_DRMI_TX_EN, 0);
  for (I = 0; I < N; I++) {
    RkgDispHdmiQpHdmiWrite(&C, Plan[I].Off, Plan[I].Val);
  }
  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_CONFIG1, RKG_DISP_HDMIQP_DRMI_FIELDRATE, 0);
  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_DRMI_TX_EN, RKG_DISP_HDMIQP_DRMI_TX_EN);
  for (I = 0; I < N; I++) {
    Readback[I] = RkgDispHdmiQpHdmiRead(&C, Plan[I].Off);
  }
  PktEn = RkgDispHdmiQpHdmiRead(&C, RKG_DISP_HDMIQP_PKT_EN);
  RkgDispHdmiQpUnmap(&C);
  if (C.Refused != 0) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u drm infoframe: %lu controller access(es) refused by the hdmi0 check; "
           "treat the write as failed", Port, C.Refused);
    if (Why != NULL) {
      *Why = "a controller access was refused";
    }
    return FALSE;
  }
  Bad = 0xFFFFFFFFu;
  for (I = 0; I < N; I++) {
    if (Readback[I] != Plan[I].Val) {
      Bad = I;
      break;
    }
  }
  if (Bad != 0xFFFFFFFFu) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u drm infoframe: readback mismatch at word %u (wrote 0x%08x, read 0x%08x), "
           "pkt_en 0x%08x", Port, Bad, Plan[Bad].Val, Readback[Bad], PktEn);
    if (Why != NULL) {
      *Why = "the readback does not match";
    }
    return FALSE;
  }
  if ((PktEn & RKG_DISP_HDMIQP_DRMI_TX_EN) == 0) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u drm infoframe: pkt_en readback 0x%08x, drmi_tx_en is not set", Port,
           PktEn);
    if (Why != NULL) {
      *Why = "the enable bit did not set";
    }
    return FALSE;
  }

  Disp->InfoFrame.Drm[Port].On = 1;
  Disp->InfoFrame.Drm[Port].Valid = 1;
  Disp->InfoFrame.Drm[Port].Seq = Seq;
  RtlCopyMemory(Disp->InfoFrame.Drm[Port].Frame, Frame, RKG_DISP_DRM_FRAME_BYTES);
  if (Same) {
    if (Disp->InfoFrame.Drm[Port].Repeat != 0xFFFFFFFFu) {
      Disp->InfoFrame.Drm[Port].Repeat++;
    }
    return TRUE;
  }
  Disp->InfoFrame.Drm[Port].Repeat = 0;
  {
    uint32_t Eotf = Frame[RKG_DISP_DRM_IF_EOTF_IDX];
    uint32_t MaxLum = (uint32_t)Frame[RKG_DISP_DRM_IF_MAX_LUM_IDX] |
                      ((uint32_t)Frame[RKG_DISP_DRM_IF_MAX_LUM_IDX + 1u] << 8);
    uint32_t MaxCll = (uint32_t)Frame[RKG_DISP_DRM_IF_MAX_CLL_IDX] |
                      ((uint32_t)Frame[RKG_DISP_DRM_IF_MAX_CLL_IDX + 1u] << 8);

    GpuLog('I', RKG_DISP_LOG_HDMI " port %u drm infoframe: eotf %u max mastering %u maxcll %u checksum 0x%02x, "
           "readback ok (seq %u)", Port, Eotf, MaxLum, MaxCll, Frame[3], Seq);
    GpuLogPersist();
  }
  return TRUE;
}

// 控制器配置、AVI 重写、时序提交、点亮与换模式的调用口：守卫跳过时照旧写 W 行并落盘。
BOOLEAN
RkgDispHdmiQpDrmFrameSet (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_ const uint8_t *Frame,
                          _In_ uint32_t Seq, _Out_opt_ BOOLEAN *Skipped, _Out_opt_ PCSTR *Why)
{
  return RkgDispHdmiQpDrmFrameSetEx(Disp, Port, Frame, Seq, Skipped, Why, FALSE);
}

// 每口被守卫跳过（控制器时钟关着）的累计次数，与最近一次写过 W 行的序号：W 行按（口，序号）只写一次，
// 写成时在 I 行里给出累计次数。只由热插拔线程写，PASSIVE。
static volatile LONG mDrmDeferSkips[RKG_DISP_PORT_COUNT];
static uint32_t      mDrmDeferSeq[RKG_DISP_PORT_COUNT];

// 热插拔线程每一拍调一次。对 HDR 开着、为本口提供画面的源待写序号与本口最后写成的序号不同的口，持
// Disp->Lock 用 RkgDispHdmiQpDrmFrameSetEx 重写信息帧。守卫跳过与写失败都不再每拍重发同一序号：
// 前者不记"已试"、下一拍重试（W 行按序号限流），后者记"已试"、不再重试。锁序：只拿 Disp->Lock，
// 不拿 DdcLock（写信息帧不访问显示器一侧的 I2C）。PASSIVE。回这一拍重写了几个口。
uint32_t
RkgDispHdmiQpDrmTick (_Inout_ PRKG_DISP Disp)
{
  RKG_DISP_HDR10_METADATA Meta;
  uint8_t                 Frame[RKG_DISP_DRM_IF_BYTES];
  uint32_t                Written = 0u;
  uint32_t                HdrOn;
  uint32_t                Pending;
  uint32_t                Prev;
  uint32_t                Seq;
  uint32_t                Outcome;
  ULONG                   Skips;
  ULONG                   Feed;
  ULONG                   Port;
  BOOLEAN                 Skipped;
  PCSTR                   Why;

  if (Disp == NULL) {
    return 0u;
  }
  for (Port = 0u; Port < RKG_DISP_PORT_COUNT; Port++) {
    RkgLockAcquire(&Disp->Lock);
    // 目标记录、源号与两个序号都在锁里取：这期间可能换过模式、色彩空间或为本口提供画面的源。
    HdrOn = ((Disp->Tgt[Port].SetTimingValid != 0u) &&
             (Disp->Tgt[Port].SetTimingColorSpace == RKG_DISP_SET_TIMING_CS_G2084_P2020)) ? 1u : 0u;
    Feed = Disp->Tgt[Port].Feed;
    Pending = 0u;
    RtlZeroMemory(&Meta, sizeof(Meta));
    if (Feed < RKG_DISP_SRC_COUNT && !RkgDispHdmiQpHdrMetaRead(Disp, Feed, &Meta, &Pending)) {
      RkgLockRelease(&Disp->Lock);               // 写侧正在改这一槽：这一拍不发，下一拍再读
      continue;
    }
    if (RkgDispHdmiQpDrmTickWant(HdrOn, Pending, (uint32_t)Disp->InfoFrame.Drm[Port].Seq,
                                 (uint32_t)Disp->InfoFrame.Drm[Port].Attempt) == 0u) {
      RkgLockRelease(&Disp->Lock);
      continue;
    }
    // 显示器关着的口不写（判定与色彩空间切换同一个纯函数）：第一个口的 PHY0 在复位里、没有像素时钟，第二个口
    // 已撤回。不记尝试序号——唤醒的换模式或点亮按当时的待写序号发帧（RkgDispModeHdrInfo），没发成时下一拍再试。
    if (RkgDispCalcHdrSwitchGate(1u, (uint32_t)Disp->Mon.PortPowerOff[Port]) != RKG_DISP_HDR_SWITCH_DONE) {
      RkgLockRelease(&Disp->Lock);
      continue;
    }
    Prev = (uint32_t)Disp->InfoFrame.Drm[Port].Attempt;
    // 序号非 0 才有待写槽的内容；序号 0 的缺省帧在开信息帧时已经发过（RkgDispHdmiQpDrmTickWant 已排除）。
    RkgDispHdmiQpDrmFrame(&Meta, Frame);
    Seq = Pending;
    Skipped = FALSE;
    Why = NULL;
    if (RkgDispHdmiQpDrmFrameSetEx(Disp, Port, Frame, Seq, &Skipped, &Why, TRUE)) {
      Outcome = Skipped ? RKG_DISP_DRM_TRY_DEFERRED : RKG_DISP_DRM_TRY_WRITTEN;
    } else {
      Outcome = RKG_DISP_DRM_TRY_FAILED;
    }
    // 守卫跳过与写失败的区别只在这里：前者保持上一个"已试"序号，下一拍按同一序号重试；后者记下这次的序号。
    Disp->InfoFrame.Drm[Port].Attempt = RkgDispHdmiQpDrmAttemptNext(Outcome, Seq, Prev);
    RkgLockRelease(&Disp->Lock);
    if (Outcome == RKG_DISP_DRM_TRY_DEFERRED) {
      (VOID)InterlockedIncrement(&mDrmDeferSkips[Port]);
      if (RkgDispHdmiQpDrmDeferLog(Seq, mDrmDeferSeq[Port]) != 0u) {
        GpuLog('W', RKG_DISP_LOG_HDMI " port %lu drm infoframe guard: controller clocks off; the pending metadata "
               "seq %lu is retried every tick until the clocks are on (this seq is logged once, later skips are "
               "counted)", Port, (ULONG)Seq);
        GpuLogPersist();
        mDrmDeferSeq[Port] = Seq;
      }
    } else if (Outcome == RKG_DISP_DRM_TRY_WRITTEN) {
      Skips = (ULONG)InterlockedExchange(&mDrmDeferSkips[Port], 0);
      if (Skips != 0u) {
        GpuLog('I', RKG_DISP_LOG_HDMI " port %lu drm infoframe: metadata seq %lu written after %lu guard skip(s)", Port,
               (ULONG)Seq, Skips);
        GpuLogPersist();
        mDrmDeferSeq[Port] = 0u;
      }
      Written++;
    } else {
      GpuLog('W', RKG_DISP_LOG_HDMI " port %lu drm infoframe: the pending metadata seq %u was not written (%s)",
             Port, Seq, (Why != NULL) ? Why : "unknown");
    }
  }
  return Written;
}

// 按源计重读用尽仍没读到一致的一份的次数：第一次写一行 I（源号与最后一次读到的两个序号），之后只计数。
static volatile LONG mHdrMetaTorn[RKG_DISP_SRC_COUNT];

BOOLEAN
RkgDispHdmiQpHdrMetaRead (_In_ PRKG_DISP Disp, _In_ ULONG Feed, _Out_ RKG_DISP_HDR10_METADATA *Meta,
                          _Out_ uint32_t *Seq)
{
  uint32_t Try;
  uint32_t Before = 0u;
  uint32_t After = 0u;

  RtlZeroMemory(Meta, sizeof(*Meta));
  *Seq = 0u;
  if (Disp == NULL || Feed >= RKG_DISP_SRC_COUNT) {
    return TRUE;                                   // 没有源：按"没收到过元数据"
  }
  for (Try = 0u; Try < RKG_DISP_HDR_META_READ_TRIES; Try++) {
    // InterlockedCompareExchange 是完整内存屏障：拷贝不会被挪到两次取序号之外
    Before = (uint32_t)InterlockedCompareExchange(&Disp->Src[Feed].HdrMetaSeq, 0, 0);
    if (Before == 0u) {
      return TRUE;                                 // 还没收到过元数据，*Meta 保持全 0
    }
    RtlCopyMemory(Meta, (const VOID *)Disp->Src[Feed].HdrMeta, sizeof(*Meta));
    After = (uint32_t)InterlockedCompareExchange(&Disp->Src[Feed].HdrMetaSeq, 0, 0);
    if (RkgDispHdmiQpHdrMetaSeqOk(Before, After) != 0u) {
      *Seq = Before;
      return TRUE;
    }
  }
  RtlZeroMemory(Meta, sizeof(*Meta));
  *Seq = Before;
  if (InterlockedIncrement(&mHdrMetaTorn[Feed]) == 1) {
    GpuLog('I', RKG_DISP_LOG_HDMI " source %lu hdr metadata: %lu reads did not see a stable copy (last seq %lu -> %lu); "
           "the caller retries on its next pass (logged once per source, later ones counted)", Feed,
           (ULONG)RKG_DISP_HDR_META_READ_TRIES, (ULONG)Before, (ULONG)After);
  }
  return FALSE;
}

// 清 avmute（EDK2 DwHdmiQpSetup 收尾 :1033-1038）
BOOLEAN
RkgDispHdmiQpAvmuteClear (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_HDMIQP_CTX C;

  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, "avmute clear")) {
    return FALSE;
  }
  if (!RkgDispHdmiQpMapHdmi(&C)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u avmute clear: cannot map hdmi %08llx, nothing written", Port,
           C.Hw->HdmiPa);
    RkgDispHdmiQpUnmap(&C);
    return FALSE;
  }
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u avmute clear (pktsched_pkt_control0 = 2 + gcp_tx_en)", Port);
  GpuLogPersist();
  KeStallExecutionProcessor(RKG_DISP_HDMIQP_AVMUTE_US);
  RkgDispHdmiQpHdmiWrite(&C, RKG_DISP_HDMIQP_PKT_CONTROL0, 2u);
  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_GCP_TX_EN, RKG_DISP_HDMIQP_GCP_TX_EN);
  RkgDispHdmiQpUnmap(&C);
  if (C.Refused != 0) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u avmute clear: %lu controller access(es) refused by the hdmi0 check",
           Port, C.Refused);
    return FALSE;
  }
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u avmute cleared", Port);
  GpuLogPersist();
  return TRUE;
}

// 置 avmute：PKTSCHED_PKT_CONTROL0 = 1（GCP 的 Set_AVMUTE）、PKTSCHED_PKT_EN 置 GCP_TX_EN，再等 50 ms 让显示器收到
// 静音的 GCP，之后调用方才关 PHY、撤回 VP 或改像素时钟 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:3234-3238、
// 4103-4105]。先读 CMU_STATUS（0xB0 本身可以读）：三路时钟有关着的位时一个高于 0xB0 的偏移都不访问（第二个口在 VP1
// 没出时序时访问会 SError），返回 FALSE、不等；这种跳过每口只在第一次写一行，之后只计数（拔线后关输出、显示器关停会
// 反复走到），计数在 Disp->InfoFrame.HdmiAvmuteSkipped。端口 0 的两笔过 hdmi0 白名单。PASSIVE，调用方持 Disp->Lock。
// 置 avmute 的写入部分：写 PKTSCHED_PKT_CONTROL0 = 1 与 GCP_TX_EN，记下时刻，不等 50 ms。停止路径按原次序做完 avmute
// 之前的步骤之后走这里，再由第一个口写回里的 100 ms 扰码稳定承担这段等待，最后 RkgDispHdmiQpAvmuteSetSettle 只等余下的
// 时间。其余调用方走 RkgDispHdmiQpAvmuteSetBegin（写入）再加 RkgDispHdmiQpAvmuteSetSettle（等满）。PASSIVE，
// 调用方持 Disp->Lock。
BOOLEAN
RkgDispHdmiQpAvmuteSetBegin (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RKG_DISP_HDMIQP_CTX C;
  ULONG               Cmu;

  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, "avmute set")) {
    return FALSE;
  }
  if (!RkgDispHdmiQpMapHdmi(&C)) {
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u avmute set: cannot map hdmi %08llx, nothing written", Port, C.Hw->HdmiPa);
    RkgDispHdmiQpUnmap(&C);
    return FALSE;
  }
  Cmu = RkgDispHdmiQpHdmiRead(&C, RKG_DISP_HDMIQP_CMU_STATUS);
  if ((Cmu & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK) != 0 || C.Refused != 0) {
    RkgDispHdmiQpUnmap(&C);
    if (++Disp->InfoFrame.HdmiAvmuteSkipped[Port] == 1u) {
      GpuLog('I', RKG_DISP_LOG_HDMI " port %u avmute set skipped: cmu_status 0x%08x has clock off bits 0x%02x (0 = on, "
             "refused %lu); no offset above 0x%03x written (logged once per port, later skips counted)", Port, Cmu,
             Cmu & RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK, C.Refused, RKG_DISP_HDMIQP_CMU_STATUS);
    }
    return FALSE;
  }
  RkgDispHdmiQpHdmiWrite(&C, RKG_DISP_HDMIQP_PKT_CONTROL0, 1u);
  RkgDispHdmiQpHdmiMod(&C, RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_GCP_TX_EN, RKG_DISP_HDMIQP_GCP_TX_EN);
  RkgDispHdmiQpUnmap(&C);
  if (C.Refused != 0) {
    GpuLog('E', RKG_DISP_LOG_HDMI " port %u avmute set: %lu controller access(es) refused by the hdmi0 check", Port,
           C.Refused);
    return FALSE;
  }
  Disp->InfoFrame.HdmiAvmuteSetAt[Port] = (ULONG64)KeQueryInterruptTime();
  Disp->InfoFrame.HdmiAvmutePending[Port] = TRUE;
  return TRUE;
}

// 等 avmute 写完之后剩下的时间（总时长仍是 RKG_DISP_HDMIQP_AVMUTE_SET_MS，出处不变）。写入到这里的间隔超过 50 ms
// 时（停止路径里中间做了第一个口的写回）不再等；日志写实际等了多少与总数。没有待等的写入时是空操作。
VOID
RkgDispHdmiQpAvmuteSetSettle (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  LARGE_INTEGER Interval;
  ULONG         WaitMs;

  if (!Disp->InfoFrame.HdmiAvmutePending[Port]) {
    return;
  }
  Disp->InfoFrame.HdmiAvmutePending[Port] = FALSE;
  WaitMs = RkgDispCalcAvmuteSettleMs((uint64_t)KeQueryInterruptTime() - Disp->InfoFrame.HdmiAvmuteSetAt[Port],
                                     RKG_DISP_HDMIQP_AVMUTE_SET_MS);
  if (WaitMs != 0u) {
    Interval.QuadPart = -(LONGLONG)WaitMs * 10000ll;
    KeDelayExecutionThread(KernelMode, FALSE, &Interval);
  }
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u avmute set (pktsched_pkt_control0 = 1 + gcp_tx_en), waited %u of %u ms "
         "(the rest overlapped the stop path's other wait; skipped before %lu)", Port, WaitMs,
         RKG_DISP_HDMIQP_AVMUTE_SET_MS, Disp->InfoFrame.HdmiAvmuteSkipped[Port]);
}

// ---- 扰码与显示器 SCDC 的开、关与重写 ------------------------------------------------------------------------------
// 开扰码的顺序照同一控制器的厂商驱动 dw_hdmi_qp_setup：读显示器版本 → 写源端版本 → 比率位 → 扰码位 →
// SCRAMB_CONFIG0 = 1 → 等 100 ms [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2870-2879]；比率位与扰码位之间按
// drm_scdc_set_high_tmds_clock_ratio 的注释等 1 ms [网页: drivers/gpu/drm/display/drm_scdc_helper.c]。Linux 主线的
// dw-hdmi-qp 拒绝高于 340 MHz 的模式，没有这段序列。位置在控制器配置之后、PHY lane 之前。
// 寄存器纪律：SCRAMB_CONFIG0（0x960）与 DDC 的 WRDATA（0xFC）在任何路径只写不读，所以源端的扰码状态记在
// Disp->Link[Port] 里；控制器自带的 SCDC 块（0x140～0x150）一个都不访问，其中 0x148 一读就挂住总线
// [参考: docs/display/hdmi/hdmi20-tmds/platform.md；driver/dispout_calc.c 的 RkgDispCalcHdmi0HangOff]。
// 三个入口都先取 dispout_calc.c 的 RkgDispCalcLinkSteps——"按扰码状态决定这一拍动不动、动哪几步"的地方
// 全仓库只有那一个函数，本模块只执行它给出的几步；日志里 set 与 off 两路各用自己的来由串，上板判据
// 要靠日志分辨"停设备在 PHY 复位之前关扰码"。

// 等若干毫秒：PASSIVE 睡眠，不占 CPU。等 I2CM 完成的轮询在 dispout_ddc.c（前 2 ms 忙等，之后睡眠轮询）。
static VOID
RkgDispHdmiQpDelayMs (ULONG Ms)
{
  LARGE_INTEGER Timeout;

  Timeout.QuadPart = -(LONGLONG)Ms * 10000;
  KeDelayExecutionThread(KernelMode, FALSE, &Timeout);
}

// 读显示器的一个 SCDC 字节。失败行由 dispout_ddc.c 的入口按"同一原因每口只写第一次"写，这里只回成败。
static BOOLEAN
RkgDispHdmiQpScdcRead8 (PRKG_DISP Disp, ULONG Port, ULONG Reg, PULONG Out)
{
  UCHAR Value = 0;

  if (!NT_SUCCESS(RkgDispDdcScdcRead(Disp, Port, Reg, 1u, &Value))) {
    return FALSE;
  }
  *Out = Value;
  Disp->Link[Port].RegTime100ns = KeQueryInterruptTime();
  return TRUE;
}

// 写显示器的一个 SCDC 字节，成功才加写次数（诊断与 0xE04 读这一格）。
static BOOLEAN
RkgDispHdmiQpScdcWrite8 (PRKG_DISP Disp, ULONG Port, ULONG Reg, ULONG Val)
{
  if (!NT_SUCCESS(RkgDispDdcScdcWrite(Disp, Port, Reg, Val))) {
    return FALSE;
  }
  Disp->Link[Port].WriteCount++;
  return TRUE;
}

// 本口的 HPD 原始电平（SYS_GRF +0x384 按端口取位）：判"显示器还连着"用，不经任何测试开关。
// 调用方要先映射 SysGrf。1 = 高。
static ULONG
RkgDispHdmiQpHpdHigh (PRKG_DISP_HDMIQP_CTX C)
{
  return (RkgDispHdmiQpRead(C->SysGrf, RKG_DISP_SYS_GRF_SOC_STATUS1_OFF) >>
          RkgDispPortHpdLevelBit[C->Port]) & 1u;
}

// 状态名一律取 dispout_calc.c 的 RkgDispCalcLinkStateName：三档都印得出来（把"未知"印成 off，上板时会读成
// "这一口从没开过扰码"），本模块不再自己比状态——按状态决定动不动的地方只有那一处。

// 链路这一层的一条结论或失败：写出对象（端口、这条链路的像素时钟与字符率）、字段与取值。
// CountFail 非 0 算一次失败（加 FailCount）；LastWhy 每次都记。同一个口的同一个原因只写第一行，
// 之后只计数——守护每秒走一次，不能每秒写一行。
// 级别：原因是 HPD 低时写 I——真实 HPD 低只出现在显示器已拔下或正在拔下，源端不写显示器的 SCDC 是正常处置；
// 其余原因（HPD 高而 SCDC 读写失败、守卫、映射、白名单、参数）写 E。
static VOID
RkgDispHdmiQpLinkWhy (PRKG_DISP Disp, ULONG Port, uint32_t Why, PCSTR Detail, PCSTR *Out, ULONG CountFail)
{
  PRKG_DISP_LINK L = &Disp->Link[Port];
  ULONG Bit = 1u << Why;
  CHAR  Level = (Why == RKG_DISP_LINK_WHY_HPD) ? 'I' : 'E';

  if (Out != NULL) {
    *Out = Detail;
  }
  if (CountFail != 0u) {
    L->FailCount++;
  }
  L->LastWhy = Why;
  if ((mLinkLogged[Port] & Bit) != 0u) {
    return;
  }
  mLinkLogged[Port] |= Bit;
  GpuLog(Level, RKG_DISP_LOG_HDMI " port %u link: %s (pixel %u khz, char rate %u khz, scramb_config0 last wrote "
         "0x%x, state %s; failures on this port %lu, one line per reason)", Port, Detail, L->PixelKhz,
         L->CharRateKhz, L->ScrambLast, RkgDispCalcLinkStateName(L->State), L->FailCount);
  GpuLogPersist();
}

// 关显示器的 SCDC：写入决定里要清（这台显示器声明 SCDC 且真实 HPD 高）就写 0x20 = 0。
// 写之前读一次 0x20 只为日志：读数不可信、读不到都不影响写，写不写只看决定。不按读数跳过：读回坏了时"两位都是 0"
// 可能是假的，留下"扰码开、1/40"会让显示器解不出下一次的低码率信号。
// *Before 是读数（读不到时 RKG_DISP_LINK_UNREAD），*After 是写进去的值（没写或写失败时 RKG_DISP_LINK_UNREAD）。
// 写失败不判失败：源端已经关了，失败的对象与原因由 DDC 那侧与 LinkWhy 写。
static VOID
RkgDispHdmiQpScdcClear (PRKG_DISP Disp, PRKG_DISP_HDMIQP_CTX C, uint32_t Steps, ULONG ScdcPresent,
                        ULONG *Before, ULONG *After)
{
  ULONG Config = 0;
  ULONG Cleared = RkgDispCalcScdcTmdsWrite(0u, 0u);

  if ((Steps & RKG_DISP_LINK_STEP_SCDC_CLEAR) == 0u) {
    if (ScdcPresent != 0u) {
      // 这一口声明了 SCDC 而决定没让清，只可能是真实 HPD 低（决定按 HPD 的原始电平算出来）：
      // 写一行 I 级的"显示器那侧留着不动"，不算失败——源端已经关了，拔线中的显示器不用源端管
      RkgDispHdmiQpLinkWhy(Disp, C->Port, RKG_DISP_LINK_WHY_HPD, "hpd is low, the sink scdc is left as is", NULL, 0u);
    }
    return;                                      // 这台显示器没声明 SCDC：一个偏移都不访问
  }
  if (C->SysGrf == NULL) {
    return;                                      // 保护：决定要清时调用方已经映射好 SYS_GRF，HPD 就从那一页读
  }
  if (RkgDispHdmiQpScdcRead8(Disp, C->Port, RKG_DISP_SCDC_TMDS_CONFIG, &Config)) {
    *Before = Config;
  }
  if (!RkgDispHdmiQpScdcWrite8(Disp, C->Port, RKG_DISP_SCDC_TMDS_CONFIG, Cleared)) {
    RkgDispHdmiQpLinkWhy(Disp, C->Port, RKG_DISP_LINK_WHY_SCDC_WRITE, "scdc tmds_config clear failed", NULL, 0u);
    return;
  }
  Disp->Link[C->Port].TmdsConfig = Cleared;
  *After = Cleared;
}

// 结论行里 0x20 那一段：读数（标出不合规范的）→ 写进去的值。读不到写 not read，没写写 not written。
static VOID
RkgDispHdmiQpTmdsText (PCHAR Text, size_t Size, ULONG Before, ULONG After)
{
  CHAR Was[32];

  if (Before == RKG_DISP_LINK_UNREAD) {
    (VOID)RtlStringCbCopyA(Was, sizeof(Was), "not read");
  } else {
    (VOID)RtlStringCbPrintfA(Was, sizeof(Was), "0x%02x%s", Before & 0xFFu,
                             (RkgDispCalcScdcByteValid(RKG_DISP_SCDC_TMDS_CONFIG, Before) != 0u) ? "" : " (not valid)");
  }
  if (After == RKG_DISP_LINK_UNREAD) {
    (VOID)RtlStringCbPrintfA(Text, Size, "%s, not written", Was);
  } else {
    (VOID)RtlStringCbPrintfA(Text, Size, "%s -> 0x%02x", Was, After & 0xFFu);
  }
}

// 一次链路步骤里真要写 SCRAMB_CONFIG0 之前的一行 + 落盘（停止响应时日志末行就是这一步）。
// 写完由调用方查 C->Refused：端口 0 的白名单已收 0x960（只写不读），名单之外的偏移仍是一笔不访问。
// What 是这一拍的来由（"link set" / "link off"）：上板判据要靠日志分辨"停设备在 PHY 复位之前关扰码"，
// 关输出那一路不能也写成 link set。
static VOID
RkgDispHdmiQpScrambWrite (PRKG_DISP_HDMIQP_CTX C, ULONG On, PCSTR What)
{
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u %s: scrambler %s (scramb_config0 0x%03x = %u; this offset is never read "
         "back)", C->Port, What, (On != 0u) ? "on" : "off", RKG_DISP_HDMIQP_SCRAMB_CONFIG0, On);
  GpuLogPersist();
  RkgDispHdmiQpHdmiWrite(C, RKG_DISP_HDMIQP_SCRAMB_CONFIG0, On);
}

// 结论行：端口、像素时钟、字符率、1/10 还是 1/40、扰码开关、显示器版本、0x20 的读数与写进去的值、最后写进 0x960
// 的值与状态。What 同上，分开 set 与 off 两路。上板判"关输出清了显示器的 0x20"就看这一行的 "-> 0x00"。
static VOID
RkgDispHdmiQpLinkDone (PRKG_DISP Disp, ULONG Port, const RKG_DISP_LINK_PLAN *Plan, ULONG Before, ULONG After,
                       PCSTR What)
{
  PRKG_DISP_LINK L = &Disp->Link[Port];
  CHAR           Tmds[64];

  RkgDispHdmiQpTmdsText(Tmds, sizeof(Tmds), Before, After);
  GpuLog('I', RKG_DISP_LOG_HDMI " port %u %s: pixel %u khz, char rate %u khz, tmds clock 1/%u, scrambler %s, sink version "
         "%u%s, scdc tmds_config %s, scramb_config0 wrote %u, state %s", Port, What, Plan->PixelKhz, Plan->CharRateKhz,
         (Plan->Lane140 != 0u) ? 40u : 10u, (Plan->Scramble != 0u) ? "on" : "off", L->SinkVer,
         (L->SinkVer == 0u || RkgDispCalcScdcByteValid(RKG_DISP_SCDC_SINK_VERSION, L->SinkVer) != 0u) ? "" : " (not valid)",
         Tmds, L->ScrambLast, RkgDispCalcLinkStateName(L->State));
  GpuLogPersist();
}

BOOLEAN
RkgDispHdmiQpLinkSet (_Inout_ PRKG_DISP Disp, _In_ ULONG Port,
                     _In_ const RKG_DISP_LINK_PLAN *Plan, _In_ ULONG ScdcPresent, _Out_opt_ PCSTR *Why)
{
  RKG_DISP_HDMIQP_CTX C;
  PRKG_DISP_LINK      L;
  RKG_DISP_LINK_PLAN  PlanEff;
  uint32_t            Steps;
  uint32_t            Scramble;
  ULONG               HpdHigh = 0u;
  ULONG               Cmu = 0;
  ULONG               ClkOff = 0;
  ULONG               Sink = 0;
  ULONG               Src = 0;
  ULONG               Config = 0;
  ULONG               Before = RKG_DISP_LINK_UNREAD;
  ULONG               After = RKG_DISP_LINK_UNREAD;
  ULONG               Ratio;
  uint32_t            Reached = RKG_DISP_LINK_ON_NONE;   // 开扰码那一路走到哪一步（失败时据此改状态）
  BOOLEAN             Ok = FALSE;
  const PCSTR         What = "link set";         // 日志里这一拍的来由（与关输出那一路分开）

  if (Why != NULL) {
    *Why = NULL;
  }
  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, What)) {
    if (Why != NULL) {
      *Why = "the port is refused by the display switches or the port table";
    }
    return FALSE;
  }
  if (Plan == NULL) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_PARAM, "no link plan given, nothing written", Why, 1u);
    return FALSE;
  }
  PlanEff = *Plan;                              // 实际生效的那一份：扰码被关口挡下时与 Plan 不同，末尾那一行按它写
  L = &Disp->Link[Port];
  // 这一拍动哪几步由纯函数决定（按状态决定动不动的地方只有 dispout_calc.c 那一处）。映射 SYS_GRF 之前读不到 HPD，先按高算：
  // HPD 只影响"清显示器那两位"这一格，源端要不要动、动哪一笔与它无关，所以下面零写入的判定不受影响。
  // 第一个口的显示器没声明 SCDC 时，扰码不开、显示器的 SCDC 一个偏移都不访问（任何路径都这样，
  // 不止写回这一条）。这里是最后一道关口：上层给的 Plan->Scramble 在这一拍还要过这一关——上层按快照时钟算出
  // "要扰码"时，显示器换成一台没声明 SCDC 的，那一档就不能照着开。端口 1 不走这道关口：它的计划里要扰码时，
  // 链路上限那一格已经保证这台显示器声明了 SCDC（dispout_calc.c 的七格拒绝）。
  Scramble = Plan->Scramble;
  if ((Port == RKG_DISP_PORT0) && (ScdcPresent == 0u) && (Scramble != 0u)) {
    Scramble = 0u;
    PlanEff.Scramble = 0u;
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u link set: the sink declares no scdc, the scrambler is not turned on and the "
           "sink scdc is not touched (pixel %u khz)", Port, Plan->PixelKhz);
  }
  Steps = RkgDispCalcLinkSteps(L->State, Scramble, ScdcPresent, 1u);
  if (Steps == RKG_DISP_LINK_STEP_NONE) {
    // 不扰码、而且这条链路从没开过扰码（状态"关"，或"未知"而这台显示器没声明 SCDC）：一笔不写、控制器与 DDC
    // 一个都不访问。Linkr 与缺省开机（1080p60）每次点亮都走这一条，所以它们的写入序列与改动前逐笔相同。
    // 这一拍不记 Plan 的两个率：这两格只跟真动过链路的那一拍（见 docs/display/hdmi/hdmi20-tmds/design.md 的字段说明）。
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u link set: pixel %u khz, char rate %u khz, tmds clock 1/10, scrambler "
           "off, %s: nothing written", Port, Plan->PixelKhz, Plan->CharRateKhz,
           (L->State == RKG_DISP_LINK_STATE_OFF) ? "scrambler state is already off"
                                                 : "scrambler state is unknown and the sink declares no scdc");
    return TRUE;
  }
  // 这一拍要动链路：先把 Plan 的像素时钟与字符率记进本口，失败行才写得出这一拍要动的对象与取值。
  // 记在动笔之前是必要的：从没动过扰码的口第一次失败时，日志不能打 pixel 0 khz, char rate 0 khz。
  L->PixelKhz = Plan->PixelKhz;
  L->CharRateKhz = Plan->CharRateKhz;
  L->TmdsRateKhz = Plan->TmdsRateKhz;
  L->Lane140 = Plan->Lane140;
  // 端口 0：与控制器配置同一道只读核对，对不上就一笔不写（FirstPortModeset = 0 在 Begin 里就拒了）
  if (C.Qp->PrepReadOnly && !RkgDispHdmiQpPrepVerify(&C)) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_PARAM, "port 0 firmware state does not match, the controller "
                         "is not touched", Why, 1u);
    return FALSE;
  }
  if (!RkgDispHdmiQpMapHdmi(&C)) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_MMAP, "cannot map the hdmi controller window", Why, 1u);
    return FALSE;
  }
  // 只有"关扰码并可能清显示器两位"那一路要看 HPD，所以只在那一路映射 SYS_GRF（口径同改前）
  if ((Steps & RKG_DISP_LINK_STEP_SCRAMB_OFF) != 0u && ScdcPresent != 0u && !RkgDispHdmiQpMapSysGrf(&C)) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_MMAP, "cannot map sys_grf for the hpd level", Why, 1u);
    goto Done;
  }
  if ((Steps & RKG_DISP_LINK_STEP_SCRAMB_OFF) != 0u) {
    // 读到真实电平后重算一次决定：清显示器两位那一格按它（HPD 低就留着不动）
    HpdHigh = (C.SysGrf != NULL) ? RkgDispHdmiQpHpdHigh(&C) : 0u;
    Steps = RkgDispCalcLinkSteps(L->State, Scramble, ScdcPresent, HpdHigh);
  }
  // 写 SCRAMB_CONFIG0 之前先过本口的时钟守卫：三路里任一路关着时访问控制器会蓝屏。
  // 守卫只读 0xB0（端口 0 的白名单里它是只读的），过不了就一个高位偏移都不访问。
  if (!RkgDispHdmiQpHdmiAllowed(&C, RKG_DISP_HDMIQP_CMU_STATUS, 0u)) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_GUARD, "the hdmi0 access check refused cmu_status", Why, 1u);
    goto Done;
  }
  if (!RkgDispHdmiQpCmuClocksOn(C.Hdmi, &Cmu, &ClkOff)) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_GUARD, "cmu_status has clock off bits, the controller is not "
                         "touched (needs ipi/vidqp/linkqp all on)", Why, 1u);
    goto Done;
  }

  if ((Steps & RKG_DISP_LINK_STEP_SCRAMB_ON) != 0u) {
    // 1) 源端版本：读 0x01，按纯函数写 0x02。失败与读数不合规范都只记不判失败——版本字节不参与解扰码，Linux 也把它
    //    当作不算错（写不进去时显示器按自己认识的版本解）。读数原样记进 SinkVer，诊断看得出读回是不是旧字节
    if (RkgDispHdmiQpScdcRead8(Disp, Port, RKG_DISP_SCDC_SINK_VERSION, &Sink)) {
      L->SinkVer = Sink;
      if (RkgDispCalcScdcByteValid(RKG_DISP_SCDC_SINK_VERSION, Sink) == 0u) {
        RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_SCDC_READ, "scdc sink version read back a value other than 1, "
                             "the source version is not written (not fatal; the value is in the link set line)", NULL, 0u);
        Sink = 0u;
      }
    } else {
      Sink = 0u;
      RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_SCDC_READ, "scdc sink version read failed (not fatal)",
                           NULL, 0u);
    }
    Src = RkgDispCalcScdcSourceVersion(Sink);
    if (Src != 0u && !RkgDispHdmiQpScdcWrite8(Disp, Port, RKG_DISP_SCDC_SRC_VERSION, Src)) {
      RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_SCDC_WRITE, "scdc source version write failed (not fatal)",
                           NULL, 0u);
    }
    // 2) 0x20 = 0x02（比率位）→ 等 1 ms → 0x20 = 0x03（扰码位）。两笔都是整字写，保留位写 0，不读改写：
    //    读数不可信时读改写会把旧字节写进显示器。写之前读一次只进日志。任一笔写失败都返回 FALSE：这时显示器一定解不出
    //    扰码信号，调用方按现有的回落改点 1080p60，不出高码率。从第一笔写尝试起，失败时状态记"未知"
    //    （RkgDispCalcLinkStateAfterOn）：显示器可能已收下比率位，下一次低码率设置要清它
    if (RkgDispHdmiQpScdcRead8(Disp, Port, RKG_DISP_SCDC_TMDS_CONFIG, &Config)) {
      Before = Config;
    }
    Reached = RKG_DISP_LINK_ON_SINK;
    Ratio = RkgDispCalcScdcTmdsWrite(1u, 1u);
    if (!RkgDispHdmiQpScdcWrite8(Disp, Port, RKG_DISP_SCDC_TMDS_CONFIG, Ratio)) {
      RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_SCDC_WRITE, "scdc tmds_config write failed", Why, 1u);
      goto Done;
    }
    RkgDispHdmiQpDelayMs(RKG_DISP_HDMIQP_RATIO_SETTLE_MS);
    Config = RkgDispCalcScdcTmdsWrite(1u, 0u);
    if (!RkgDispHdmiQpScdcWrite8(Disp, Port, RKG_DISP_SCDC_TMDS_CONFIG, Config)) {
      RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_SCDC_WRITE, "scdc tmds_config write failed", Why, 1u);
      goto Done;
    }
    After = Config;
    L->TmdsConfig = Config;
    // 3) 源端扰码：整字写 SCRAMB_CONFIG0 = 1。端口 0 的白名单已收 0x960、只写不读，这一笔走得通，
    //    被拒的那一档仍返回 FALSE 并写原因——绝不为"能过"而绕过白名单
    RkgDispHdmiQpScrambWrite(&C, RKG_DISP_HDMIQP_SCRAMB_ON, What);
    if (C.Refused != 0u) {
      RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_SCRAMB, "scramb_config0 write refused by the hdmi0 access "
                           "check (the offset is not whitelisted yet)", Why, 1u);
      goto Done;
    }
    L->ScrambLast = RKG_DISP_HDMIQP_SCRAMB_ON;
    RkgDispHdmiQpDelayMs(RKG_DISP_HDMIQP_SCRAMB_SETTLE_MS);   // 等 TMDS 时钟与数据恢复传输（厂商驱动的 100 ms）
    Reached = RKG_DISP_LINK_ON_DONE;
    L->State = RkgDispCalcLinkStateAfterOn(L->State, Reached);
    L->LastWhy = RKG_DISP_LINK_WHY_NONE;
    Ok = TRUE;
  } else {
    // 不扰码而状态是"开"，或"未知"而这台显示器声明 SCDC：关源端扰码、写显示器 0x20 = 0。"未知"这一档是第二个口
    // 设备启动、驱动加载与恢复之后的第一次低码率点亮：上一次留下的扰码在这里清掉
    RkgDispHdmiQpScrambWrite(&C, RKG_DISP_HDMIQP_SCRAMB_OFF, What);
    if (C.Refused != 0u) {
      RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_SCRAMB, "scramb_config0 write refused by the hdmi0 access "
                           "check (the offset is not whitelisted yet)", Why, 1u);
      goto Done;
    }
    L->ScrambLast = RKG_DISP_HDMIQP_SCRAMB_OFF;
    RkgDispHdmiQpScdcClear(Disp, &C, Steps, ScdcPresent, &Before, &After);
    L->State = RKG_DISP_LINK_STATE_OFF;
    L->LastWhy = RKG_DISP_LINK_WHY_NONE;
    Ok = TRUE;
  }
  RkgDispHdmiQpLinkDone(Disp, Port, &PlanEff, Before, After, What);

Done:
  if (!Ok && Reached != RKG_DISP_LINK_ON_NONE) {
    L->State = RkgDispCalcLinkStateAfterOn(L->State, Reached);
    GpuLog('W', RKG_DISP_LOG_HDMI " port %u link set: the scrambler-on sequence stopped after the sink tmds_config write "
           "attempt (pixel %u khz); scrambler state is now %s, the next link set or link off clears both ends", Port,
           Plan->PixelKhz, RkgDispCalcLinkStateName(L->State));
  }
  RkgDispHdmiQpUnmap(&C);
  return Ok;
}

BOOLEAN
RkgDispHdmiQpLinkOff (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG ScdcPresent)
{
  RKG_DISP_HDMIQP_CTX C;
  PRKG_DISP_LINK      L;
  RKG_DISP_LINK_PLAN  Plan;
  uint32_t            Steps;
  ULONG               HpdHigh = 0u;
  ULONG               Cmu = 0;
  ULONG               ClkOff = 0;
  ULONG               Before = RKG_DISP_LINK_UNREAD;
  ULONG               After = RKG_DISP_LINK_UNREAD;
  BOOLEAN             Ok = FALSE;
  const PCSTR         What = "link off";         // 日志里这一拍的来由：关输出那一路要与链路设置分得开

  RtlZeroMemory(&C, sizeof(C));
  if (!RkgDispHdmiQpBegin(Disp, Port, &C, What)) {
    return FALSE;
  }
  L = &Disp->Link[Port];
  // 与链路设置的"关"那一路同一个决定（不扰码 + 这一口的状态 + 这台显示器声明没声明 SCDC）：状态"关"、或"未知"而
  // 显示器没声明 SCDC 时零写入；"开"、或"未知"而声明了 SCDC 时要关。
  // HPD 此刻还读不到，先按高算：它只影响清显示器两位那一格，零写入的判定与它无关。
  Steps = RkgDispCalcLinkSteps(L->State, 0u, ScdcPresent, 1u);
  if (Steps == RKG_DISP_LINK_STEP_NONE) {
    GpuLog('I', RKG_DISP_LOG_HDMI " port %u link off: %s, nothing written", Port,
           (L->State == RKG_DISP_LINK_STATE_OFF) ? "scrambler state is already off"
                                                 : "scrambler state is unknown and the sink declares no scdc");
    return TRUE;
  }
  if (C.Qp->PrepReadOnly && !RkgDispHdmiQpPrepVerify(&C)) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_PARAM, "port 0 firmware state does not match, the controller "
                         "is not touched", NULL, 1u);
    return FALSE;
  }
  if (!RkgDispHdmiQpMapHdmi(&C)) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_MMAP, "cannot map the hdmi controller window", NULL, 1u);
    return FALSE;
  }
  if (ScdcPresent != 0u && !RkgDispHdmiQpMapSysGrf(&C)) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_MMAP, "cannot map sys_grf for the hpd level", NULL, 1u);
    goto Done;
  }
  // 读到真实电平与时钟状态后按纯函数确定本拍动作：时钟全开才写，状态未知而本口时钟已关时一笔不写、不算失败。
  HpdHigh = (C.SysGrf != NULL) ? RkgDispHdmiQpHpdHigh(&C) : 0u;
  if (!RkgDispHdmiQpHdmiAllowed(&C, RKG_DISP_HDMIQP_CMU_STATUS, 0u)) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_GUARD, "the hdmi0 access check refused cmu_status", NULL, 1u);
    goto Done;
  }
  (VOID)RkgDispHdmiQpCmuClocksOn(C.Hdmi, &Cmu, &ClkOff);
  switch (RkgDispCalcLinkOffCmuPlan(L->State, ScdcPresent, HpdHigh, Cmu, &Steps)) {
    case RKG_DISP_LINK_OFF_WRITE:
      break;
    case RKG_DISP_LINK_OFF_SKIP_OK:
      // 状态未知而本口时钟已经关着：本驱动在这一口上尚未写过扰码，无可关闭项。状态保持未知，下一次点亮按它写源端与显示器，不算失败。
      GpuLog('I', RKG_DISP_LOG_HDMI " port %u link off: cmu_status 0x%08x has clock off bits 0x%02x and the scrambler "
             "state is %s: nothing written, the next light writes the link", Port, Cmu, ClkOff,
             RkgDispCalcLinkStateName(L->State));
      Ok = TRUE;
      goto Done;
    default:
      RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_GUARD, "cmu_status has clock off bits, the controller is not "
                           "touched (needs ipi/vidqp/linkqp all on)", NULL, 1u);
      goto Done;
  }
  RkgDispHdmiQpScrambWrite(&C, RKG_DISP_HDMIQP_SCRAMB_OFF, What);
  if (C.Refused != 0u) {
    RkgDispHdmiQpLinkWhy(Disp, Port, RKG_DISP_LINK_WHY_SCRAMB, "scramb_config0 write refused by the hdmi0 access "
                         "check (the offset is not whitelisted yet)", NULL, 1u);
    goto Done;
  }
  L->ScrambLast = RKG_DISP_HDMIQP_SCRAMB_OFF;
  RkgDispHdmiQpScdcClear(Disp, &C, Steps, ScdcPresent, &Before, &After);
  L->State = RKG_DISP_LINK_STATE_OFF;
  L->LastWhy = RKG_DISP_LINK_WHY_NONE;
  // 结论行与链路设置同一形状：Plan 用记着的那一拍填，只是"关"
  RtlZeroMemory(&Plan, sizeof(Plan));
  Plan.PixelKhz = L->PixelKhz;
  Plan.CharRateKhz = L->CharRateKhz;
  Plan.TmdsRateKhz = L->TmdsRateKhz;
  Plan.Lane140 = 0u;
  Plan.Scramble = 0u;
  RkgDispHdmiQpLinkDone(Disp, Port, &Plan, Before, After, What);
  Ok = TRUE;

Done:
  RkgDispHdmiQpUnmap(&C);
  return Ok;
}

// 守护重写 0x20 的一笔。失败行由守护定级并写：入口不写 E 行，失败细节经 Info 带出去。写的那一刻显示器撤销 HPD
// （或本口时钟被关）不是链路故障，入口不计失败，这里也不加 FailCount；其余失败（超时、NACK）两处都计。
// LastWhy 都记，守护按它做"一个原因一行 W"的去重。
static BOOLEAN
RkgDispHdmiQpScdcRestoreWrite (PRKG_DISP Disp, ULONG Port, ULONG Val, PCSTR *Why, PRKG_DISP_DDC_FAILINFO Info)
{
  PRKG_DISP_LINK L = &Disp->Link[Port];
  NTSTATUS       St;
  PCSTR          Text;

  St = RkgDispDdcScdcWriteEx(Disp, Port, RKG_DISP_SCDC_TMDS_CONFIG, Val, Info);
  if (NT_SUCCESS(St)) {
    L->WriteCount++;
    return TRUE;
  }
  if (St == STATUS_DEVICE_NOT_CONNECTED) {
    Text = "hpd is low, scdc tmds_config not written";
    L->LastWhy = RKG_DISP_LINK_WHY_HPD;
  } else if (St == STATUS_DEVICE_POWERED_OFF) {
    Text = "the port clocks are off, scdc tmds_config not written";
    L->LastWhy = RKG_DISP_LINK_WHY_GUARD;
  } else {
    Text = "scdc tmds_config write failed";
    L->FailCount++;
    L->LastWhy = RKG_DISP_LINK_WHY_SCDC_WRITE;
  }
  if (Why != NULL) {
    *Why = Text;
  }
  return FALSE;
}

BOOLEAN
RkgDispHdmiQpScdcRestore (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_opt_ PCSTR *Why,
                          _Out_opt_ RKG_DISP_DDC_FAILINFO *Info)
{
  PRKG_DISP_LINK L;
  ULONG          Config;
  ULONG          Ratio;

  if (Why != NULL) {
    *Why = NULL;
  }
  if (Info != NULL) {
    RkgDispDdcFailInfoInit(Info, RKG_DISP_SCDC_TMDS_CONFIG, 0u);
  }
  // Disp 为空：与 DDC 两个 Ex 入口同一份判定、同一句原因（参数不合格）。*Info 非空时写出，守护的行不会读成
  // "没有 DDC 失败"；为空时不写，返回 FALSE 与改前相同。
  if (RkgDispDdcFailInfoParam(Info, Disp, NULL, 0u) != RKG_DISP_DDC_FAIL_NONE) {
    return FALSE;
  }
  // 端口号不是显示口：先定级再写行。归类与 DDC 入口那一行相同（参数不合格），守护按它写自己的行。
  if (RkgDispDdcFailInfoRestorePort(Info, Port) != RKG_DISP_DDC_FAIL_NONE) {
    GpuLog('E', RKG_DISP_LOG_HDMI " scdc restore: port %u is not a display port", Port);
    if (Why != NULL) {
      *Why = "the port is not a display port";
    }
    return FALSE;
  }
  L = &Disp->Link[Port];
  // 受理与否取同一个决定的"重写"那一格（按状态决定动不动的地方只有 dispout_calc.c 那一处）：源端没在扰码时
  // 不动显示器的 SCDC，写两位反而把不扰码的模式带偏。守护也只在状态"开"时才调进来。
  // 后两格只影响"清显示器那两位"，重写用不到，按 0 传。这一条不算失败：不动 LastWhy、不加 FailCount，
  // 只回"现在不该重写"。*Info 非空时带出归类与按状态取值分句的原因，守护的行不会读成"没有 DDC 失败"。
  if ((RkgDispCalcLinkSteps(L->State, 1u, 0u, 0u) & RKG_DISP_LINK_STEP_SCDC_REWRITE) == 0u) {
    (VOID)RkgDispDdcFailInfoRestoreState(Info, L->State);
    if (Why != NULL) {
      *Why = "the scrambler state is not on";
    }
    return FALSE;
  }
  // 只重写显示器的两位，不动 SCRAMB_CONFIG0：源端一直在扰码，掉的只是显示器那侧的配置位。
  // 两笔都是整字写（0x02 → 等 1 ms → 0x03），不读改写：读数不可信时读改写会把旧字节写进显示器
  Ratio = RkgDispCalcScdcTmdsWrite(1u, 1u);
  if (!RkgDispHdmiQpScdcRestoreWrite(Disp, Port, Ratio, Why, Info)) {
    return FALSE;
  }
  RkgDispHdmiQpDelayMs(RKG_DISP_HDMIQP_RATIO_SETTLE_MS);
  Config = RkgDispCalcScdcTmdsWrite(1u, 0u);
  if (!RkgDispHdmiQpScdcRestoreWrite(Disp, Port, Config, Why, Info)) {
    return FALSE;
  }
  L->TmdsConfig = Config;
  L->RestoreCount++;
  L->LastWhy = RKG_DISP_LINK_WHY_NONE;
  // 成功不写日志：守护每秒一次，一行一秒会把别的行挤掉。计数与最后读数由 0xE04 读
  return TRUE;
}
