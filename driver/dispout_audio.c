// dispout_audio.c：HDMI 音频——两个口共用的音频配置入口（点亮后配置音频寄存器、第一次点亮时只读记录），以及驱动间接口的回调对象
// \Callback\RkHdmiAudio（状态消息与查询应答）。
// 文档：DSP-AUD-PKT、DSP-AUD-ELD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：docs/display/audio/platform.md 的"HDMI 控制器的音频寄存器""配置顺序"与"时钟与复位"三节；
//   docs/display/audio/design.md 的"GPU 内核驱动的接入点""设计选择"。寄存器取值的纯函数在 dispout_audio.h。
//
// 本文件有四段：第一次点亮的只读记录（RkgDispAudioDumpOnce）、点亮与热插拔之后的音频配置
// （RkgDispAudioPort1Apply）、第一个口不换模式的提交结果与插拔之后的补配与记录（RkgDispAudioPort0Ensure、
// RkgDispAudioPort0Hotplug），以及驱动间接口的回调对象（\Callback\RkHdmiAudio）。配置按 platform.md
// "配置顺序"的第 2～8 步写：第 1 步的 0x040 不写，读它会挂住总线，用清 FIFO 代替复位；0x82C 只写，一笔都不读。
// 打开条件（三路视频时钟与音频时钟都开、EDID 的 CTA 扩展块头声明基本音频）不满足时只写原因与取值；显示器不收音频
// 而本口不是确知关着时，按关闭计划清三个音频包使能位（时钟关着与本口没点亮时一笔不写）。
// 回调对象每口留一份状态快照（mStatusLock 保护），状态变化时把设备启动时预先分配的一份 IO_WORKITEM 排进系统工作
// 队列（IoQueueWorkItemEx），工作项在 PASSIVE 调 ExNotifyCallback；发出时不持 Disp->Lock 与 Disp->Ddc.DdcLock[]。设备停止
// 先置停止标志、不设超时地等"没有工作项在排队或执行"的空闲事件，再发 Flags = 0 的末条状态并注销。音频配置两个口
// 共用；第一个口的每一笔读写经 dispout_hdmiqp.c 的 hdmi0 白名单。
// 状态快照按三个口各一份：0、1 是两个 HDMI 口，2 是目标 2（DP0）。口 2 的 ELD 连接类型写 DP，音频状态取
// Tgt[2].AudioOn（dispout_dptgt.c 在每次打开视频流之后写），容器 ID 同样取 DxgkDdiGetChildContainerId 按子设备记下
// 的那一份。其余按口定长的数组只对两个 HDMI 口有意义，见下面各数组的注释。
#include "dispout.h"
#include "dispout_audio.h"
#include "dispout_eld.h"

#ifdef _NTDDK_

// 仅判断一次：设备启动后第一个模式点亮时调用；停止设备再启动时不重复。
static BOOLEAN mAudioDumpDone;

// 下面四组日志去重都按口分开：同一个口的同一原因只写第一次，之后只计数；另一个口的同一原因照样写第一行，
// 日志行里的口号因此总是这一行说的那个口。都在 Disp->Lock 内改（配置入口的调用方持锁）。
// 这几组按 HDMI 口号定长（RKG_DISP_PORT_COUNT）：它们记的是 HDMI 控制器那一侧的配置与访问，目标 2（DP0，消息里的
// 口 2）的音频由 DP 控制器写、原因记在 dispout_dptgt.c 的 RkgDispDpAudioSkip 里，不访问这些数组。
// 音频配置跳过的原因：位 = 1 << 原因码。
static ULONG mCfgSkipSeen[RKG_DISP_PORT_COUNT];
static ULONG mCfgSkipCount[RKG_DISP_PORT_COUNT][16];

// 控制器窗映射失败：映射失败在每次换模式与热插拔重连都会遇到。
static ULONG mMapFailSeen[RKG_DISP_PORT_COUNT];
static ULONG mMapFailCount[RKG_DISP_PORT_COUNT];

// 音频访问被拒（第一个口的 hdmi0 白名单）。
static ULONG mAccessFailSeen[RKG_DISP_PORT_COUNT];
static ULONG mAccessFailCount[RKG_DISP_PORT_COUNT];

// 本口的音频包是否确知关着：关闭计划写成功置 1，打开成功清 0。设备启动时为 0（不确知），第一次遇到不收音频的
// 显示器就写一次关闭计划。只在 Disp->Lock 内读写。
static ULONG mPktKnownClosed[RKG_DISP_PORT_COUNT];

// 每口的音频包是否已打开：配置成功置 1，条件不满足、映射失败或访问被拒置 0；设备启动时两个口清 0（停止设备的写回
// 已按快照关掉第一个口的音频包，冷开机时固件也不开），第一个口插拔时也清 0。状态快照的 Flags bit2 用它，并且只在
// 显示器已连接（bit0）时置位。mPktKhz 是配置成功时的字符率，第一个口的提交路径按它判字符率变没变。
// 写与读都在 Disp->Lock 内（配置入口、状态快照、提交路径的判定与插拔；设备启动时也取这把锁）。
// 只有两个 HDMI 口的音频包记在这里；目标 2 的音频状态记在 Tgt[2].AudioOn（dispout_dptgt.c 写、状态快照读）。
static ULONG mPktOpen[RKG_DISP_PORT_COUNT];
static ULONG mPktKhz[RKG_DISP_PORT_COUNT];

// 第一个口提交路径的日志去重：音频包已开着时每次配置成功之后只写第一次（mKeepLogged），之后只计数；
// 其余不配置的原因按位记"写过"，同一原因只写第一次。都在 Disp->Lock 内改（停止设备那一点没有并发的调用方）。
static ULONG mKeepLogged;
static ULONG mKeepCount;
static ULONG mP0SkipSeen;
static ULONG mP0SkipCount[RKG_DISP_AUDIO_P0_COUNT];

// 记下这一口音频包的状态。Khz 是打开时的字符率，关着时记 0；第一个口每次打开都重新允许写一次"已开着"那一行。
// 只收两个 HDMI 口：目标 2 的音频状态记在 Tgt[2].AudioOn，不在这里。调用方持 Disp->Lock。
static VOID
RkgDispAudioPktRecord (_In_ ULONG Port, _In_ ULONG Open, _In_ uint32_t Khz)
{
  if (Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  mPktOpen[Port] = Open;
  mPktKhz[Port] = (Open != 0u) ? (ULONG)Khz : 0u;
  if (Port == RKG_DISP_PORT0 && Open != 0u) {
    mKeepLogged = 0u;
  }
}

C_ASSERT(RKG_DISP_AUDIO_COUNT(RkgDispAudioRegs) == 12u);
C_ASSERT(sizeof(RKG_DISP_AUDIO_MSG) == RKG_DISP_AUDIO_MSG_BYTES);
C_ASSERT(FIELD_OFFSET(RKG_DISP_AUDIO_MSG, Eld) == 24u);
C_ASSERT(FIELD_OFFSET(RKG_DISP_AUDIO_MSG, ContainerId) == 152u);

VOID
RkgDispAudioDumpOnce (_In_ volatile ULONG *Hdmi, _In_ ULONG Port, _In_ ULONG CmuStatus)
{
  RKG_DISP_AUDIO_DUMP_STATE S;
  PHYSICAL_ADDRESS        Pa;
  volatile ULONG          *Cru;
  uint32_t                Why;
  uint32_t                N;
  uint32_t                I;
  ULONG                   Off;
  ULONG                   RegVal;

  // 第一个口不访问：它的控制器由固件配置，音频写回的白名单在之后单独加。
  if (Hdmi == NULL || Port != RKG_DISP_PORT1 || mAudioDumpDone) {
    return;
  }
  mAudioDumpDone = TRUE;
  RtlZeroMemory(&S, sizeof(S));
  S.CmuStatus = CmuStatus;

  // CRU 的选择器、门控与复位页在任何状态都可读；只读映射取完快照立即释放。
  Pa.QuadPart = (LONGLONG)RKG_DISP_CRU_PHYS;
  Cru = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_GRF_WIN_LEN, PAGE_READONLY | PAGE_NOCACHE);
  if (Cru == NULL) {
    GpuLog('W', RKG_DISP_AUDIO_LOG " port 1 first lightup: skip audio register dump: cannot map cru "
           "0xfd7c0000 read-only (cmu_status 0x%08x); no audio register was read", CmuStatus);
    GpuLogPersist();
    return;
  }
  S.Sel144 = READ_REGISTER_ULONG(&Cru[RKG_DISP_AUDIO_SEL144_OFF / sizeof(ULONG)]);
  S.Frac145 = READ_REGISTER_ULONG(&Cru[RKG_DISP_AUDIO_FRAC145_OFF / sizeof(ULONG)]);
  S.Sel146 = READ_REGISTER_ULONG(&Cru[RKG_DISP_AUDIO_SEL146_OFF / sizeof(ULONG)]);
  S.Gate62 = READ_REGISTER_ULONG(&Cru[RKG_DISP_AUDIO_GATE62_OFF / sizeof(ULONG)]);
  S.Reset62 = READ_REGISTER_ULONG(&Cru[RKG_DISP_AUDIO_RESET62_OFF / sizeof(ULONG)]);
  MmUnmapIoSpace((PVOID)Cru, RKG_DISP_GRF_WIN_LEN);

  // 守卫不通过时不读清单，写跳过行。
  Why = RkgDispAudioDumpGate(&S);
  if (Why != RKG_DISP_AUDIO_DUMP_OK) {
    GpuLog('W', RKG_DISP_AUDIO_DUMP_SKIP_FMT,
           RkgDispAudioDumpName(Why), S.CmuStatus, S.Sel144, S.Frac145, S.Sel146, S.Gate62, S.Reset62);
    GpuLogPersist();
    return;
  }

  // 整组读取之前落盘一次：读取本身若使整机复位，文件里留着首行。
  GpuLog('I', RKG_DISP_AUDIO_DUMP_INTRO_FMT);
  GpuLogPersist();
  N = RkgDispAudioDumpList(Why, NULL);
  for (I = 0; I < N; I++) {
    Off = RkgDispAudioRegs[I].Off;
    RegVal = READ_REGISTER_ULONG(&Hdmi[Off / sizeof(ULONG)]);
    GpuLog('I', RKG_DISP_AUDIO_DUMP_VALUE_FMT, Off, RkgDispAudioRegs[I].Name, RegVal);
  }
  GpuLogPersist();
}

// 只读取该口 I2S 的三个 MCLK 选择器（配置结论之后的核对行用）。CRU 页在任何时钟状态下都可读；映射失败时三个值记 0，
// 返回 FALSE，调用方按"没有读到"写日志。读完立即解映射。
static BOOLEAN
RkgDispAudioMclkRead (_In_ ULONG Port, _Out_ ULONG *Sel, _Out_ ULONG *Frac, _Out_ ULONG *Mux)
{
  const RKG_DISP_AUDIO_MCLK_REGS *R;
  PHYSICAL_ADDRESS               Pa;
  volatile ULONG                 *Cru;

  *Sel = 0;
  *Frac = 0;
  *Mux = 0;
  if (Port >= RKG_DISP_AUDIO_COUNT(RkgDispAudioMclkRegs)) {
    return FALSE;
  }
  R = &RkgDispAudioMclkRegs[Port];
  Pa.QuadPart = (LONGLONG)RKG_DISP_CRU_PHYS;
  Cru = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_GRF_WIN_LEN, PAGE_READONLY | PAGE_NOCACHE);
  if (Cru == NULL) {
    return FALSE;
  }
  *Sel = READ_REGISTER_ULONG(&Cru[R->SelOff / sizeof(ULONG)]);
  *Frac = READ_REGISTER_ULONG(&Cru[R->FracOff / sizeof(ULONG)]);
  *Mux = READ_REGISTER_ULONG(&Cru[R->MuxOff / sizeof(ULONG)]);
  MmUnmapIoSpace((PVOID)Cru, RKG_DISP_GRF_WIN_LEN);
  return TRUE;
}

// 写一行跳过原因（同一原因只写第一次，之后只计数）。Reason 是打开条件或写入计划的拒因码。
static VOID
RkgDispAudioCfgSkip (_In_ uint32_t Reason, _In_ ULONG Port, _In_ ULONG CmuStatus, _In_ uint32_t CharRateKhz,
                     _In_ const RKG_DISP_TARGET *Tgt, _In_ uint32_t HasCta, _In_ uint32_t BasicAudio)
{
  ULONG Bit;
  ULONG Count;

  if (Reason >= 16u) {
    Reason = 15u;
  }
  if (Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  Bit = 1u << Reason;
  mCfgSkipCount[Port][Reason]++;
  Count = mCfgSkipCount[Port][Reason];
  if ((mCfgSkipSeen[Port] & Bit) != 0) {
    return;
  }
  mCfgSkipSeen[Port] |= Bit;
  GpuLog('W', RKG_DISP_AUDIO_CFG_SKIP_FMT, (ULONG)Port, RkgDispAudioCfgSkipName(Reason), (ULONG)CmuStatus,
         CharRateKhz, (ULONG)Tgt->EdidValid, (ULONG)Tgt->EdidLen, HasCta, BasicAudio, Count);
  GpuLogPersist();
}

// 一份写入计划的执行：整字写只写不读，其余读改写。第一个口的每一笔都经 hdmi0 白名单，被拒时停在那一笔。
// 回执行完的笔数（= Count 表示全部写完）；没写完时 *Dir、*Off、*Mask、*Val 回被拒的那一笔。
static uint32_t
RkgDispAudioRun (_In_ PRKG_DISP_HDMIQP_AUDIO_IO Io, _In_reads_(Count) const RKG_DISP_AUDIO_WRITE *Plan, _In_ uint32_t Count,
                 _Out_ PCSTR *Dir, _Out_ ULONG *Off, _Out_ ULONG *Mask, _Out_ ULONG *Val)
{
  uint32_t I;

  *Dir = "write";
  *Off = 0;
  *Mask = 0;
  *Val = 0;
  for (I = 0; I < Count; I++) {
    if (Plan[I].Mask == RKG_DISP_AUDIO_WRITE_FULL) {
      if (!RkgDispHdmiQpAudioWrite(Io, Plan[I].Off, Plan[I].Val)) {
        *Dir = "write";
        break;
      }
    } else if (!RkgDispHdmiQpAudioMod(Io, Plan[I].Off, Plan[I].Mask, Plan[I].Val)) {
      *Dir = "read-modify-write";
      break;
    }
  }
  if (I < Count) {
    *Off = Plan[I].Off;
    *Mask = Plan[I].Mask;
    *Val = Plan[I].Val;
  }
  return I;
}

// 显示器不收音频时关本口的音频包（RkgDispAudioClosePlan）。Reason 是跳过原因码；按 RkgDispAudioCloseWant 判要不要写。
// 写成功记"确知关着"并写一行 I（同一口两次关闭之间必有一次打开，所以这一行不会重复占满日志）；被拒时写一行 W。
static VOID
RkgDispAudioCloseIfNeeded (_In_ PRKG_DISP_HDMIQP_AUDIO_IO Io, _In_ ULONG Port, _In_ uint32_t Reason)
{
  RKG_DISP_AUDIO_WRITE Plan[1];
  uint32_t             Count = 0;
  uint32_t             Done;
  PCSTR                Dir;
  ULONG                Off;
  ULONG                Mask;
  ULONG                Val;

  if (Port >= RKG_DISP_PORT_COUNT || RkgDispAudioCloseWant(Reason, mPktKnownClosed[Port]) == 0u) {
    return;
  }
  if (RkgDispAudioClosePlan(Plan, RKG_DISP_AUDIO_COUNT(Plan), &Count) != RKG_DISP_AUDIO_CFG_OK || Count == 0u) {
    return;
  }
  Done = RkgDispAudioRun(Io, Plan, Count, &Dir, &Off, &Mask, &Val);
  if (Done != Count) {
    GpuLog('W', RKG_DISP_AUDIO_LOG " port %lu close: %s refused at offset 0x%03x (mask 0x%08lx); the audio packets of "
           "the previous display may still be sent (reason %s)", (ULONG)Port, Dir, Off, Mask,
           RkgDispAudioCfgSkipName(Reason));
    return;
  }
  mPktKnownClosed[Port] = 1u;
  GpuLog('I', RKG_DISP_AUDIO_LOG " port %lu close: acr, audio sample and audio infoframe packets disabled "
         "(pktsched_pkt_en 0x%03x mask 0x%08lx cleared) because %s", (ULONG)Port, RKG_DISP_AUDIO_REG_PKT_EN,
         (ULONG)RKG_DISP_AUDIO_CLOSE_MASK, RkgDispAudioCfgSkipName(Reason));
}

// 两个口共用的音频配置入口（名字沿用第二个口的入口）。先读 CMU_STATUS（0xB0 任何时钟状态下都可读），再按缓存里的
// EDID 判 CTA 基本音频，再算这一口的字符率与打开条件。条件不满足时写一行原因与取值；显示器不收音频时另按关闭计划
// 清三个音频包使能位（RkgDispAudioCloseIfNeeded）。
// 满足时按 RkgDispAudioWritePlan 的 14 笔写入；写入之前落盘首行，写完再落盘结论行。
// 0x040 不在计划里；0x82C 只写、不读。第一个口的每一笔读写都经 dispout_hdmiqp.c 的白名单入口，被拒时整次配置
// 判失败、不再写后面的笔。PASSIVE，调用方持 Disp->Lock。
BOOLEAN
RkgDispAudioPort1Apply (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t CharRateKhz)
{
  RKG_DISP_AUDIO_WRITE       Plan[RKG_DISP_AUDIO_WRITE_MAX];
  RKG_DISP_AUDIO_ACR         Acr;
  RKG_DISP_HDMIQP_AUDIO_IO   Io;
  const RKG_DISP_TARGET      *Tgt;
  PHYSICAL_ADDRESS           Pa;
  volatile ULONG             *Hdmi;
  PCSTR                      FailedDir = "read";
  uint32_t                   HasCta = 0;
  uint32_t                   BasicAudio = 0;
  uint32_t                   Gate;
  uint32_t                   Why;
  uint32_t                   Count = 0;
  uint32_t                   I = 0;
  ULONG                      CmuStatus = 0;
  ULONG                      FailedOff = 0;
  ULONG                      FailedMask = 0;
  ULONG                      FailedVal = 0;
  ULONG                      AcrCtrl0 = 0;
  ULONG                      AcrCtrl1 = 0;
  ULONG                      MclkSel = 0;
  ULONG                      MclkFrac = 0;
  ULONG                      MclkMux = 0;
  uint32_t                   MclkWhy;

  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    GpuLog('W', RKG_DISP_AUDIO_LOG " port %lu config: refused (no display context or port out of range); "
           "no audio register was written", (ULONG)Port);
    return FALSE;
  }
  // 开关为 0 时第一个口的控制器归固件，与换模式入口同一口径：一个音频偏移都访问。
  if (Port == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0) {
    GpuLog('W', RKG_DISP_AUDIO_LOG " port 0 config: refused (FirstPortModeset %lu, hdmi0 stays with the firmware); "
           "no audio register was written", (ULONG)Disp->FirstPortModeset);
    RkgDispAudioPktRecord(Port, 0u, 0u);
    RkgDispAudioStatusCapture(Disp, Port);
    return FALSE;
  }
  Tgt = &Disp->Tgt[Port];
  if (Tgt->EdidValid != 0u && Tgt->EdidLen != 0u) {
    (VOID)RkgDispEldCtaAudio(Tgt->Edid, (uint32_t)Tgt->EdidLen, &HasCta, &BasicAudio);
  }

  Pa.QuadPart = (LONGLONG)RkgDispPortHw[Port].HdmiPa;
  Hdmi = (volatile ULONG *)MmMapIoSpaceEx(Pa, RKG_DISP_HDMIQP_HDMI_LEN, PAGE_READWRITE | PAGE_NOCACHE);
  if (Hdmi == NULL) {
    mMapFailCount[Port]++;
    if (mMapFailSeen[Port] == 0u) {
      mMapFailSeen[Port] = 1u;
      GpuLog('W', RKG_DISP_AUDIO_LOG " port %lu config: cannot map hdmi 0x%08llx read-write; no audio register "
             "was written (char_rate_khz %u, edid_valid %lu, edid_len %lu); occurrence %lu",
             (ULONG)Port, (ULONGLONG)Pa.QuadPart, CharRateKhz, (ULONG)Tgt->EdidValid, (ULONG)Tgt->EdidLen,
             mMapFailCount[Port]);
      GpuLogPersist();
    }
    RkgDispAudioPktRecord(Port, 0u, 0u);
    RkgDispAudioStatusCapture(Disp, Port);
    return FALSE;
  }
  RkgDispHdmiQpAudioIoInit(Port, Hdmi, &Io);
  if (!RkgDispHdmiQpAudioRead(&Io, RKG_DISP_HDMIQP_CMU_STATUS, &CmuStatus)) {
    FailedOff = RKG_DISP_HDMIQP_CMU_STATUS;
    FailedDir = "read";
    goto AccessFail;
  }

  Gate = RkgDispAudioOpenGate(CmuStatus, CharRateKhz, HasCta, BasicAudio);
  // 点亮早于读 EDID：缓存里还没有 EDID 时门禁判定只返回"没有 CTA"。这里按"缓存里还没有有效 EDID"记为单独原因，
  // 与"EDID 已读、扩展块头没有基本音频"分开，同一原因的去重不会把后一种遮掉。
  if (Gate == RKG_DISP_AUDIO_OPEN_NO_CTA && (Tgt->EdidValid == 0u || Tgt->EdidLen == 0u)) {
    Gate = RKG_DISP_AUDIO_OPEN_NO_EDID;
  }
  if (Gate != RKG_DISP_AUDIO_OPEN_OK) {
    RkgDispAudioCfgSkip(Gate, Port, CmuStatus, CharRateKhz, Tgt, HasCta, BasicAudio);
    RkgDispAudioCloseIfNeeded(&Io, Port, Gate);
    RkgDispAudioPktRecord(Port, 0u, 0u);
    RkgDispAudioStatusCapture(Disp, Port);
    MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
    return FALSE;
  }

  Why = RkgDispAudioWritePlan(Gate, CharRateKhz, RKG_DISP_AUDIO_FS_HZ, 16u, 2u, Plan, RKG_DISP_AUDIO_WRITE_MAX, &Count);
  if (Why != RKG_DISP_AUDIO_CFG_OK || Count == 0u) {
    RkgDispAudioCfgSkip(RKG_DISP_AUDIO_OPEN_COUNT + Why, Port, CmuStatus, CharRateKhz, Tgt, HasCta, BasicAudio);
    RkgDispAudioCloseIfNeeded(&Io, Port, RKG_DISP_AUDIO_OPEN_COUNT + Why);
    RkgDispAudioPktRecord(Port, 0u, 0u);
    RkgDispAudioStatusCapture(Disp, Port);
    MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
    return FALSE;
  }

  GpuLog('I', RKG_DISP_AUDIO_CFG_INTRO_FMT, (ULONG)Port, Count);
  GpuLogPersist();
  I = RkgDispAudioRun(&Io, Plan, Count, &FailedDir, &FailedOff, &FailedMask, &FailedVal);
  if (I != Count) {
    goto AccessFail;
  }
  mPktKnownClosed[Port] = 0u;
  // 结论行写出这一次 N 与 CTS 的取法与依据；核对行回读两个 ACR 寄存器、读该口 I2S 的 MCLK 选择器，
  // 上板据此确认写进去的 20 位值、覆盖位与 48 kHz 的前提。回读与 CRU 读取都不影响配置结果。
  (VOID)RkgDispAudioAcr(CharRateKhz, RKG_DISP_AUDIO_FS_HZ, &Acr);
  GpuLog('I', RKG_DISP_AUDIO_CFG_DONE_FMT, (ULONG)Port, CharRateKhz, RKG_DISP_AUDIO_FS_HZ, Acr.N, Acr.Cts,
         RkgDispAudioAcrCtsMode(&Acr), RkgDispAudioAcrBasisName(Acr.Basis), Acr.CtsFloor, Acr.CtsRem, Count);
  (VOID)RkgDispHdmiQpAudioRead(&Io, RKG_DISP_AUDIO_REG_ACR_CTRL0, &AcrCtrl0);
  (VOID)RkgDispHdmiQpAudioRead(&Io, RKG_DISP_AUDIO_REG_ACR_CTRL1, &AcrCtrl1);
  MclkWhy = RkgDispAudioMclkRead(Port, &MclkSel, &MclkFrac, &MclkMux)
                ? RkgDispAudioMclkCheck(Port, MclkSel, MclkFrac, MclkMux) : RKG_DISP_AUDIO_MCLK_UNMAPPED;
  GpuLog('I', RKG_DISP_AUDIO_CFG_CHECK_FMT, (ULONG)Port, AcrCtrl0, AcrCtrl0 & RKG_DISP_AUDIO_ACR_FIELD_MAX, AcrCtrl1,
         (AcrCtrl1 >> 4) & RKG_DISP_AUDIO_ACR_FIELD_MAX, (AcrCtrl1 & RKG_DISP_AUDIO_CTS_OVR_EN) ? 1ul : 0ul,
         RkgDispAudioMclkRegs[Port].I2sIndex, MclkSel, MclkFrac, MclkMux, RkgDispAudioMclkName(MclkWhy));
  GpuLogPersist();
  MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
  RkgDispAudioPktRecord(Port, 1u, CharRateKhz);
  RkgDispAudioStatusCapture(Disp, Port);
  return TRUE;

AccessFail:
  // 打开计划写了一半：音频包的状态不确知，下一次遇到不收音频的显示器要重新关
  mPktKnownClosed[Port] = 0u;
  mAccessFailCount[Port]++;
  if (mAccessFailSeen[Port] == 0u) {
    mAccessFailSeen[Port] = 1u;
    GpuLog('W', RKG_DISP_AUDIO_LOG " port %lu config: %s refused at offset 0x%03x (mask 0x%08lx, value 0x%08lx) "
           "after %u of %u step(s); no further audio register was written (reason in the hdmi0 access line above); "
           "occurrence %lu", (ULONG)Port, FailedDir, FailedOff, FailedMask, FailedVal, I, Count, mAccessFailCount[Port]);
    GpuLogPersist();
  }
  RkgDispAudioPktRecord(Port, 0u, 0u);
  RkgDispAudioStatusCapture(Disp, Port);
  MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_HDMIQP_HDMI_LEN);
  return FALSE;
}

// ---- 第一个口：不换模式的提交结果、整组写回与插拔之后 ----------------------------------------------------------------
// 判据在 dispout_audio.h 的 RkgDispAudioPort0Need；本段只取输入、调配置入口与写日志。

BOOLEAN
RkgDispAudioPort0Ensure (_Inout_ PRKG_DISP Disp, _In_ uint32_t Point, _In_ uint32_t CharRateKhz)
{
  RKG_DISP_AUDIO_P0_IN In;
  uint32_t             Need;
  ULONG                Bit;

  if (Disp == NULL) {
    return FALSE;
  }
  In.FirstPortModeset = (Disp->FirstPortModeset != 0u) ? 1u : 0u;
  In.Lit = (Disp->Port0.Port0AppliedValid != 0u && Disp->Mon.PortPowerOff[RKG_DISP_PORT0] == 0u) ? 1u : 0u;
  In.Connected = RkgDispPort0Connected(Disp) ? 1u : 0u;
  In.CharRateKhz = CharRateKhz;
  In.PktOpen = (mPktOpen[RKG_DISP_PORT0] != 0u) ? 1u : 0u;
  In.OpenKhz = (uint32_t)mPktKhz[RKG_DISP_PORT0];
  Need = RkgDispAudioPort0Need(Point, &In);
  if (Need == RKG_DISP_AUDIO_P0_CONFIG) {
    return RkgDispAudioPort1Apply(Disp, RKG_DISP_PORT0, CharRateKhz);
  }
  if (Need == RKG_DISP_AUDIO_P0_KEEP) {
    mKeepCount++;
    if (mKeepLogged == 0u) {
      mKeepLogged = 1u;
      GpuLog('I', RKG_DISP_AUDIO_P0_KEEP_FMT, RkgDispAudioAtName(Point), CharRateKhz, mKeepCount);
    }
    return TRUE;
  }
  if (Need >= RKG_DISP_AUDIO_P0_COUNT) {
    Need = RKG_DISP_AUDIO_P0_PARAM;
  }
  Bit = 1u << Need;
  mP0SkipCount[Need]++;
  if ((mP0SkipSeen & Bit) == 0u) {
    mP0SkipSeen |= Bit;
    GpuLog((Need == RKG_DISP_AUDIO_P0_PARAM) ? 'W' : 'I', RKG_DISP_AUDIO_P0_SKIP_FMT, RkgDispAudioAtName(Point),
           RkgDispAudioPort0NeedName(Need), In.FirstPortModeset, In.Lit, In.Connected, CharRateKhz, In.PktOpen,
           In.OpenKhz, mP0SkipCount[Need]);
  }
  return FALSE;
}

VOID
RkgDispAudioPort0Hotplug (_Inout_ PRKG_DISP Disp, _In_ ULONG Connected)
{
  ULONG WasOpen;
  ULONG WasKhz;

  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  WasOpen = mPktOpen[RKG_DISP_PORT0];
  WasKhz = mPktKhz[RKG_DISP_PORT0];
  RkgDispAudioPktRecord(RKG_DISP_PORT0, 0u, 0u);
  // 状态按 RkgDispPort0Hotplug 刚写好的 Tgt[0] 造：拔掉时连接态为 0、EDID 缓存已清，Flags 为 0。
  RkgDispAudioStatusCapture(Disp, RKG_DISP_PORT0);
  RkgLockRelease(&Disp->Lock);
  GpuLog('I', RKG_DISP_AUDIO_P0_PLUG_FMT, (Connected != 0u) ? "connected" : "disconnected", WasOpen, WasKhz,
         (Connected != 0u) ? "the next port 0 commit configures audio for this display"
                           : "a port 0 status with connected 0 follows, port 0 keeps its output");
}

// ---- 回调对象 \Callback\RkHdmiAudio：状态消息、查询应答 ----------------------------------------------------------------
// 约定见 dispout_audio.h 的"回调对象与消息"与 docs/display/audio/design.md 的"驱动间接口"。要点：
//   * 只在 PASSIVE 访问回调对象与消息；通知在系统工作项里发出，发出时不持 Disp->Lock 与 Disp->Ddc.DdcLock[]。
//   * 状态在 Disp->Lock 内按 Tgt[Port] 的快照造好并存进本模块；工作项只复制这份快照，不读显示上下文。
//   * 查询由本驱动登记的回调在同一缓冲内作答：先比 Size 与 Version，再看 Type 与 Port；不是查询（包括本驱动
//     自己广播的状态）一律不动消息。音频驱动不在或本驱动不在时，Type 保持 2，音频驱动按基本播放工作。
//   * 对象与登记都按需建立：ExCreateCallback(Create = TRUE, AllowMultipleCallbacks = TRUE)，因此两个驱动的加载
//     先后不影响接口。设备停止时注销登记、三个口记成未连接；下次启动的第一次状态更新重新登记。
//   * 同一原因只在第一次写日志，之后只计数。

typedef struct _RKG_DISP_AUDIO_REFUSE {
  LONG Seen;                                    // 1 << 原因码：已经写过第一次（InterlockedOr）
  LONG Count[RKG_DISP_AUDIO_MSG_COUNT];         // 每个原因的总次数（InterlockedIncrement）
} RKG_DISP_AUDIO_REFUSE;

// 状态通知的工作项：IoInitializeWorkItem 以本驱动的驱动对象为 IoObject、IoQueueWorkItemEx 排队，系统在例程返回之前
// 保持驱动映像加载 [参考: ext-src/ms-ddi-wdm-workitem/nf-wdm-ioinitializeworkitem.md:55（IoObject 可以是调用者自己的驱动
// 对象；只有交给 IoQueueWorkItem 的才必须是设备对象）]。同一时刻至多一个工作项在排队或执行（mNotifyPending），所以只用一份预先分配的工作项：
// 设备启动时分配并初始化，停止时等它空闲之后反初始化并释放。mIdleEvent 是"没有工作项在排队或执行"的通知事件，
// 停止路径不设超时地等它。
static PDRIVER_OBJECT             mDriverObject;                 // DriverEntry 交来的驱动对象（工作项的 IoObject）
static PIO_WORKITEM               mWorkItem;                     // 预先分配的工作项；NULL = 没有（启动时分配失败或已停止）
static KEVENT                     mIdleEvent;                    // 置位 = 没有工作项在排队或执行

static KSPIN_LOCK                 mStatusLock;                   // 保护每口快照、Dirty 位、Pending 与停止标志
static RKG_DISP_AUDIO_STATUS      mStatus[RKG_DISP_AUDIO_PORT_COUNT];
static LONG                       mStatusDirty[RKG_DISP_AUDIO_PORT_COUNT];
static LONG                       mNotifyPending;                // 1 = 工作项在排队或正在跑（mStatusLock 保护）
static LONG                       mNotifyInit;
static LONG                       mShutdown;                    // 1 = 设备已停止：不再排队、不再登记（mStatusLock 保护）
static RKG_LOCK                   mCallbackLock;                 // 建立对象与登记/注销的串行化（KMUTEX）
static PCALLBACK_OBJECT           mCallbackObject;               // 等到工作项空闲、注销之后释放，见 RkgDispAudioShutdown
static PVOID                      mCallbackReg;                  // ExRegisterCallback 的登记句柄
static ULONG                      mCallbackCreateSeen;
static ULONG                      mCallbackCreateCount;
static ULONG                      mCallbackRegisterSeen;
static ULONG                      mCallbackRegisterCount;
static ULONG                      mWorkAllocSeen;                // 没有工作项可排（分配失败或没有驱动对象）的日志去重
static ULONG                      mWorkAllocCount;
static RKG_DISP_AUDIO_REFUSE      mRefuse;

static IO_WORKITEM_ROUTINE_EX RkgDispAudioNotifyWorker;
_Function_class_(CALLBACK_FUNCTION)
static VOID     RkgDispAudioCallback(_In_opt_ PVOID Context, _In_opt_ PVOID Argument1, _In_opt_ PVOID Argument2);
static BOOLEAN  RkgDispAudioEnsureCallback(VOID);
static BOOLEAN  RkgDispAudioSendDirty(VOID);
static VOID     RkgDispAudioStatusStore(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Force);

// GUID 是否已取得（全 0 = 未知；系统按 EDID 生成的容器 ID 不会是全 0）。
static BOOLEAN
RkgDispAudioGuidValid (_In_ const GUID *Id)
{
  return (BOOLEAN)((Id->Data1 != 0u || Id->Data2 != 0u || Id->Data3 != 0u || Id->Data4[0] != 0u ||
                    Id->Data4[1] != 0u || Id->Data4[2] != 0u || Id->Data4[3] != 0u || Id->Data4[4] != 0u ||
                    Id->Data4[5] != 0u || Id->Data4[6] != 0u || Id->Data4[7] != 0u) ? TRUE : FALSE);
}

// 造这一口的当前状态。调用方持 Disp->Lock：ELD 从 Tgt[Port] 的 EDID 缓存构造，容器 ID 从本上下文的每口记录取。
// 没接显示器、EDID 无效或 EDID 不足一个块时 EldOk = 0，状态为全 0（Flags 0、EldLength 0、容器 ID 0）。
// 三个口的差别只有两处：目标 2（口 2）的 ELD 连接类型写 DP、音频状态取 Tgt[2].AudioOn（dispout_dptgt.c 在每次打开
// 视频流之后写它）；两个 HDMI 口的 ELD 仍是 HDMI，音频包状态取本文件的按口数组 mPktOpen[]。
static VOID
RkgDispAudioBuildStatus (_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ PRKG_DISP_AUDIO_STATUS S)
{
  const RKG_DISP_TARGET *Tgt;
  RKG_DISP_ELD_INFO      Info;
  UCHAR                  Eld[RKG_DISP_AUDIO_MSG_ELD_MAX];
  GUID                   Cid;
  uint32_t               EldOk = 0;
  uint32_t               BasicAudio = 0;
  uint32_t               EldLen = 0;
  uint32_t               CidValid = 0;
  uint32_t               PktOpen = 0;
  uint32_t               Status;
  uint32_t               I;

  RtlZeroMemory(Eld, sizeof(Eld));
  RtlZeroMemory(&Cid, sizeof(Cid));
  Tgt = &Disp->Tgt[Port];
  if (Tgt->Connected != 0u && Tgt->EdidValid != 0u && Tgt->EdidLen >= RKG_DISP_EDID_BLOCK_SIZE) {
    RtlZeroMemory(&Info, sizeof(Info));
    if (Port == RKG_DISP_TGT_DP) {
      // 目标 2：连接类型 DP（RKG_DISP_ELD_CONN_TYPE_DP），EDID 取同一份 Tgt[2] 缓存。
      Status = RkgDispEldBuildEx(Tgt->Edid, (uint32_t)Tgt->EdidLen, RKG_DISP_ELD_CONN_TYPE_DP, Eld, &Info);
      EldOk = (Status == RKG_DISP_ELD_OK) ? 1u : 0u;
    } else if (RkgDispEldBuildPort(Disp, Port, &Info, Eld)) {
      EldOk = 1u;
    }
    if (EldOk != 0u) {
      BasicAudio = Info.BasicAudio;
      EldLen = Info.Length;
    }
  }
  if (Disp->ContainerIdValid[Port] != 0u) {
    Cid = Disp->ContainerId[Port];
    CidValid = 1u;
  }
  PktOpen = (Port == RKG_DISP_TGT_DP) ? (uint32_t)Disp->Tgt[RKG_DISP_TGT_DP].AudioOn : (uint32_t)mPktOpen[Port];
  RkgDispAudioStatusFrom(EldOk, BasicAudio, PktOpen, Eld, EldLen,
                         (CidValid != 0u) ? &Cid : NULL, S);
  for (I = 0; I < RKG_DISP_AUDIO_MSG_ELD_MAX; I++) {
    if (I >= S->EldLength) {
      S->Eld[I] = 0u;                          // 有效字节之后保持 0，消息逐字节可比
    }
  }
}

// 把状态消息排进工作项。至多一个工作项在排队或执行：Pending 在同一个自旋锁里与停止标志一起判，设备停止之后
// 不会再排新项；排队前清空闲事件，例程在清 Pending 的同一段临界区之后置位它。PASSIVE 或 DISPATCH 都可调。
static VOID
RkgDispAudioQueueNotify (VOID)
{
  KIRQL   Old;
  BOOLEAN Queue = FALSE;

  KeAcquireSpinLock(&mStatusLock, &Old);
  if (mShutdown == 0 && mNotifyPending == 0 && mWorkItem != NULL) {
    mNotifyPending = 1;
    KeClearEvent(&mIdleEvent);
    Queue = TRUE;
  } else if (mShutdown == 0 && mWorkItem == NULL) {
    mWorkAllocCount++;
    if (mWorkAllocSeen == 0u) {
      mWorkAllocSeen = 1u;
      KeReleaseSpinLock(&mStatusLock, Old);
      GpuLog('W', RKG_DISP_AUDIO_LOG " callback: no status work item (driver object %p): the state is kept and is sent "
             "after the next device start; occurrence %lu", (PVOID)mDriverObject, mWorkAllocCount);
      return;
    }
  }
  KeReleaseSpinLock(&mStatusLock, Old);
  if (Queue) {
    IoQueueWorkItemEx(mWorkItem, RkgDispAudioNotifyWorker, DelayedWorkQueue, NULL);
  }
}

// 发完所有 Dirty 位标着的状态，返回 TRUE = 至少发了一条。只由工作项调；调用时不得持 Disp->Lock、不得持
// DdcLock[]。消息只由本模块的快照造出，不读 Tgt、不映射寄存器。设备已停止时一条都不发。
static BOOLEAN
RkgDispAudioSendDirty (VOID)
{
  RKG_DISP_AUDIO_STATUS S;
  RKG_DISP_AUDIO_MSG    Msg;
  KIRQL                 Old;
  ULONG                 Port;
  ULONG                 ContainerValid;
  BOOLEAN               Sent = FALSE;

  if (mShutdown != 0) {
    return FALSE;
  }
  if (!RkgDispAudioEnsureCallback()) {
    return FALSE;                              // 原因与计数已在 EnsureCallback 里写过
  }
  for (Port = 0; Port < RKG_DISP_AUDIO_PORT_COUNT; Port++) {
    if (InterlockedExchange(&mStatusDirty[Port], 0) == 0) {
      continue;
    }
    KeAcquireSpinLock(&mStatusLock, &Old);
    S = mStatus[Port];
    KeReleaseSpinLock(&mStatusLock, Old);
    ContainerValid = (ULONG)RkgDispAudioGuidValid(&S.ContainerId);
    RkgDispAudioMsgFill(Port, &S, &Msg);
    ExNotifyCallback(mCallbackObject, &Msg, NULL);
    Sent = TRUE;
    GpuLog('I', RKG_DISP_AUDIO_CB_STATUS_FMT, (ULONG)Port, S.Flags, (ULONG)((S.Flags & RKG_DISP_AUDIO_MSG_FLAG_CONNECTED) != 0u),
           (ULONG)((S.Flags & RKG_DISP_AUDIO_MSG_FLAG_AUDIO) != 0u),
           (ULONG)((S.Flags & RKG_DISP_AUDIO_MSG_FLAG_PKT_OPEN) != 0u), (ULONG)S.EldLength, ContainerValid);
  }
  return Sent;
}

// 有没有待发的状态（三个口都看）。只在 mStatusLock 内调。
static BOOLEAN
RkgDispAudioAnyDirty (VOID)
{
  ULONG Port;

  for (Port = 0; Port < RKG_DISP_AUDIO_PORT_COUNT; Port++) {
    if (mStatusDirty[Port] != 0) {
      return TRUE;
    }
  }
  return FALSE;
}

// 工作项例程：把发消息期间新置的 Dirty 位一并发完。退出时"没有 Dirty 就清 Pending"在同一个 mStatusLock 临界区内
// 完成：若这一步与 StatusStore 交错，StatusStore 要么在临界区之前置 Dirty（本例程继续循环发），要么在 Pending 清 0
// 之后置 Dirty（QueueNotify 会再排一次），不会出现 Dirty 留下而没有工作项的窗口。清 Pending 之后置空闲事件；系统在
// 本例程返回之前保持驱动映像加载（IoObject 是驱动对象），停止路径等到空闲事件之后才释放工作项。PASSIVE 的系统工作线程里跑。
static VOID
RkgDispAudioNotifyWorker (_In_ PVOID IoObject, _In_opt_ PVOID Context, _In_ PIO_WORKITEM IoWorkItem)
{
  KIRQL   Old;
  BOOLEAN Done;

  UNREFERENCED_PARAMETER(IoObject);
  UNREFERENCED_PARAMETER(Context);
  UNREFERENCED_PARAMETER(IoWorkItem);
  for (;;) {
    Done = FALSE;
    KeAcquireSpinLock(&mStatusLock, &Old);
    if (mShutdown != 0 || !RkgDispAudioAnyDirty()) {
      mNotifyPending = 0;                      // 停止或没有 Dirty：判空与清 Pending 是同一笔
      Done = TRUE;
    }
    KeReleaseSpinLock(&mStatusLock, Old);
    if (!Done && !RkgDispAudioSendDirty()) {
      KeAcquireSpinLock(&mStatusLock, &Old);
      mNotifyPending = 0;                      // 登记失败等：状态留着，下一次状态变化再发
      KeReleaseSpinLock(&mStatusLock, Old);
      Done = TRUE;
    }
    if (Done) {
      KeSetEvent(&mIdleEvent, IO_NO_INCREMENT, FALSE);
      return;
    }
  }
}

// 按需建立回调对象与登记。PASSIVE。已经建立时只补登记（设备停止会注销登记并释放对象）。
// mCallbackLock 串行化对象建立与登记/注销；停止之后（mShutdown = 1）不再登记。
static BOOLEAN
RkgDispAudioEnsureCallbackLocked (VOID)
{
  NTSTATUS         St;
  UNICODE_STRING   Name;
  OBJECT_ATTRIBUTES Attr;

  if (mShutdown != 0) {
    return FALSE;                              // 设备已停止：工作项里即使有状态也不再发，等下一次启动
  }
  if (mCallbackObject != NULL) {
    if (mCallbackReg != NULL) {
      return TRUE;
    }
    mCallbackReg = ExRegisterCallback(mCallbackObject, RkgDispAudioCallback, NULL);
    if (mCallbackReg == NULL) {
      mCallbackRegisterCount++;
      if ((mCallbackRegisterSeen & 1u) == 0u) {
        mCallbackRegisterSeen |= 1u;
        GpuLog('W', RKG_DISP_AUDIO_CB_REGISTER_FMT, mCallbackReg, mCallbackRegisterCount);
      }
      return FALSE;
    }
    return TRUE;
  }

  RtlInitUnicodeString(&Name, RKG_DISP_AUDIO_CALLBACK_NAME);
  InitializeObjectAttributes(&Attr, &Name,
                             OBJ_KERNEL_HANDLE | OBJ_OPENIF | OBJ_CASE_INSENSITIVE | OBJ_PERMANENT, NULL, NULL);
  St = ExCreateCallback(&mCallbackObject, &Attr, TRUE, TRUE);
  if (!NT_SUCCESS(St)) {
    mCallbackCreateCount++;
    if (mCallbackCreateSeen == 0u) {
      mCallbackCreateSeen = 1u;
      GpuLog('W', RKG_DISP_AUDIO_CB_CREATE_FMT, (ULONG)St, mCallbackCreateCount);
    }
    return FALSE;
  }
  mCallbackReg = ExRegisterCallback(mCallbackObject, RkgDispAudioCallback, NULL);
  if (mCallbackReg == NULL) {
    mCallbackRegisterCount++;
    if (mCallbackRegisterSeen == 0u) {
      mCallbackRegisterSeen = 1u;
      GpuLog('W', RKG_DISP_AUDIO_CB_REGISTER_FMT, mCallbackReg, mCallbackRegisterCount);
    }
    return FALSE;
  }
  GpuLog('I', RKG_DISP_AUDIO_CB_INTRO_FMT, "ok");
  return TRUE;
}

static BOOLEAN
RkgDispAudioEnsureCallback (VOID)
{
  BOOLEAN Ret;

  RkgLockAcquire(&mCallbackLock);
  Ret = RkgDispAudioEnsureCallbackLocked();
  RkgLockRelease(&mCallbackLock);
  return Ret;
}

// 拒绝一行：对象（消息指针）、字段（Size、Version、Type、Port）与原因都写出；同一原因只在第一次写，之后计数。
static VOID
RkgDispAudioRefuse (_In_ uint32_t Why, _In_ const RKG_DISP_AUDIO_MSG *Msg)
{
  LONG Bit;
  LONG Old;
  LONG Count;

  if (Why >= RKG_DISP_AUDIO_MSG_COUNT) {
    Why = RKG_DISP_AUDIO_MSG_PARAM;
  }
  Bit = (LONG)(1u << Why);
  Count = InterlockedIncrement(&mRefuse.Count[Why]);
  Old = InterlockedOr(&mRefuse.Seen, Bit);
  if ((Old & Bit) != 0) {
    return;                                    // 别的线程已经写过第一次
  }
  GpuLog('W', RKG_DISP_AUDIO_CB_REFUSE_FMT, RkgDispAudioMsgName(Why), (PVOID)Msg,
         (Msg != NULL) ? Msg->Size : 0u, (Msg != NULL) ? Msg->Version : 0u,
         (Msg != NULL) ? Msg->Type : 0u, (Msg != NULL) ? Msg->Port : 0u, (ULONG)Count);
}

// 本驱动登记的回调：音频驱动启动时发查询，本驱动在同一缓冲内填好状态并把 Type 置为 1。回调里只复制本模块的
// 快照、写消息，不取 Disp->Lock、不映射寄存器，写完立即返回。本驱动自己广播的状态（Type = 1）直接忽略；
// 不认识的 Type 记一次原因后忽略。
_Function_class_(CALLBACK_FUNCTION)
static VOID
RkgDispAudioCallback (_In_opt_ PVOID Context, _In_opt_ PVOID Argument1, _In_opt_ PVOID Argument2)
{
  PRKG_DISP_AUDIO_MSG   Msg = (PRKG_DISP_AUDIO_MSG)Argument1;
  RKG_DISP_AUDIO_STATUS S;
  RKG_DISP_AUDIO_MSG    Out;
  KIRQL                 Old;
  uint32_t              Why;

  UNREFERENCED_PARAMETER(Context);
  UNREFERENCED_PARAMETER(Argument2);
  if (Msg == NULL) {
    RkgDispAudioRefuse(RKG_DISP_AUDIO_MSG_PARAM, NULL);
    return;
  }
  Why = RkgDispAudioMsgCheck(Msg, RKG_DISP_AUDIO_MSG_BYTES);
  if (Why != RKG_DISP_AUDIO_MSG_OK) {
    RkgDispAudioRefuse(Why, Msg);
    return;
  }
  if (Msg->Type == RKG_DISP_AUDIO_MSG_TYPE_STATUS) {
    return;                                    // 本驱动（或另一个显示驱动）广播的状态：复制由音频驱动自己做
  }
  if (Msg->Type != RKG_DISP_AUDIO_MSG_TYPE_QUERY) {
    RkgDispAudioRefuse(RKG_DISP_AUDIO_MSG_TYPE, Msg);
    return;
  }
  if (Msg->Port >= RKG_DISP_AUDIO_PORT_COUNT) {
    RkgDispAudioRefuse(RKG_DISP_AUDIO_MSG_PORT, Msg);
    return;
  }
  KeAcquireSpinLock(&mStatusLock, &Old);
  S = mStatus[Msg->Port];
  KeReleaseSpinLock(&mStatusLock, Old);
  Why = RkgDispAudioMsgAnswerQuery(Msg, &S, &Out);
  if (Why != RKG_DISP_AUDIO_MSG_OK) {
    RkgDispAudioRefuse(Why, Msg);
    return;
  }
  *Msg = Out;                                  // 在原缓冲内作答：Type 变成 1，Size 与 Version 保持 1 版
  GpuLog('I', RKG_DISP_AUDIO_CB_QUERY_FMT, Msg->Port, Msg->Flags, Msg->EldLength,
         (ULONG)RkgDispAudioGuidValid(&S.ContainerId));
}

// 初始化一次：状态自旋锁与登记用的 KMUTEX。工作项在每次排队时单独申请，不在这里准备。
static VOID
RkgDispAudioEnsureInit (VOID)
{
  if (InterlockedCompareExchange(&mNotifyInit, 1, 0) == 0) {
    KeInitializeSpinLock(&mStatusLock);
    RkgLockInit(&mCallbackLock);
    KeInitializeEvent(&mIdleEvent, NotificationEvent, TRUE);
  }
}

// 状态快照的本体：Force = 0 时状态有变化才排工作项，Force = 1 时同一状态也发（设备启动要更正音频驱动启动时
// 得到的旧答复）。调用方持 Disp->Lock；消息在系统工作项里发，发出时不持这把锁。
static VOID
RkgDispAudioStatusStore (_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Force)
{
  RKG_DISP_AUDIO_STATUS S;
  KIRQL                 Old;

  if (Disp == NULL || Port >= RKG_DISP_AUDIO_PORT_COUNT) {
    RkgDispAudioRefuse(RKG_DISP_AUDIO_MSG_PORT, NULL);
    return;
  }
  RkgDispAudioEnsureInit();
  RkgDispAudioBuildStatus(Disp, Port, &S);
  KeAcquireSpinLock(&mStatusLock, &Old);
  if (Force == FALSE && RkgDispAudioStatusEqual(&mStatus[Port], &S) != 0u) {
    KeReleaseSpinLock(&mStatusLock, Old);
    return;                                    // 同一状态不重复发消息
  }
  mStatus[Port] = S;
  mStatusDirty[Port] = 1;                      // 与快照同一笔：工作项的判空与清 Pending 也在这一把锁里
  KeReleaseSpinLock(&mStatusLock, Old);
  RkgDispAudioQueueNotify();
}

// 状态快照的入口：调用方持 Disp->Lock。状态有变化才排工作项。
VOID
RkgDispAudioStatusCapture (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  RkgDispAudioStatusStore(Disp, Port, FALSE);
}

VOID
RkgDispAudioStatusSync (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  RkgDispAudioStatusCapture(Disp, Port);
  RkgLockRelease(&Disp->Lock);
}

// 设备启动：登记回调，并把三个口的状态各发一次。强制发的原因：音频驱动可能在本驱动登记之前就查询过，
// 那时拿到的是"没有答复"，端点按基本播放报成已连接；这里用当前状态（没接显示器时 Flags 0）更正它。
// PASSIVE，自己取 Disp->Lock 取快照；消息仍由工作项发出，不持锁。
VOID
RkgDispAudioStart (_Inout_ PRKG_DISP Disp)
{
  KIRQL Old;
  ULONG Port;

  RkgDispAudioEnsureInit();                    // 先初始化锁，再登记（回调可能在别的线程上随即被调用）
  // 工作项：上一次停止已在空闲之后释放，这里按驱动对象重新分配一份。分配不到时状态仍然记，不发消息（一行原因）。
  if (mWorkItem == NULL && mDriverObject != NULL) {
    PIO_WORKITEM Item = (PIO_WORKITEM)ExAllocatePool2(POOL_FLAG_NON_PAGED, IoSizeofWorkItem(), RKG_DISP_POOL_TAG);

    if (Item != NULL) {
      IoInitializeWorkItem(mDriverObject, Item);
      mWorkItem = Item;
    }
  }
  if (mWorkItem == NULL) {
    GpuLog('W', RKG_DISP_AUDIO_LOG " start: no status work item (driver object %p, %lu byte(s) needed): status "
           "messages are not sent until the next device start", (PVOID)mDriverObject, (ULONG)IoSizeofWorkItem());
  }
  KeAcquireSpinLock(&mStatusLock, &Old);
  mShutdown = 0;                               // 上一次停止已等到工作项空闲，这里重新允许排队与登记
  KeReleaseSpinLock(&mStatusLock, Old);
  if (Disp == NULL) {
    return;
  }
  (VOID)RkgDispAudioEnsureCallback();          // 先登记：音频驱动下一次查询就能得到答复
  for (Port = 0; Port < RKG_DISP_AUDIO_PORT_COUNT; Port++) {
    RkgLockAcquire(&Disp->Lock);
    // 两个口的音频包都记成未打开：停止设备的写回已按快照关掉第一个口的音频包（快照里音频包是关的），冷开机时固件
    // 也不开；第二个口在本次启动点亮时重新配置。驱动映像没有卸载时上一次启动记下的 1 会留着，不清掉的话第一个口
    // 的提交路径会按"已开着"跳过配置。目标 2 的音频状态不在这里：它取 Tgt[2].AudioOn，接上处置与打开视频流时改写。
    if (Port < RKG_DISP_PORT_COUNT) {
      RkgDispAudioPktRecord(Port, 0u, 0u);
      mPktKnownClosed[Port] = 0u;              // 本次启动还没按关闭计划关过：不确知
    }
    RkgDispAudioStatusStore(Disp, Port, TRUE);
    RkgLockRelease(&Disp->Lock);
  }
}

// 设备停止：先置停止标志（不再排新项、工作项不再发消息），不设超时地等工作项空闲，再反初始化并释放工作项、发最后的
// Flags = 0 状态、注销登记，最后释放对象引用。工作项没结束之前不注销、不返回：工作项要用回调对象，驱动映像在它返回
// 之前由系统保持加载（IoObject 是驱动对象）。等待只在工作项真正卡住时不返回；工作项只发两条短消息。
// PASSIVE，不持 Disp->Lock 调用；调用方可以是 RkgDispStop（设备启停的单线程）。
VOID
RkgDispAudioShutdown (VOID)
{
  RKG_DISP_AUDIO_STATUS Zero;
  RKG_DISP_AUDIO_MSG    Msg;
  KIRQL                 Old;
  ULONG                 Port;
  PIO_WORKITEM          Item;

  RkgDispAudioEnsureInit();
  KeAcquireSpinLock(&mStatusLock, &Old);
  mShutdown = 1;                               // 1. 先停新通知：之后 QueueNotify 不再排队
  KeReleaseSpinLock(&mStatusLock, Old);
  // 2. 等未完成的工作项退出（例程清 Pending 之后置空闲事件）。不设超时：超时之后释放会留下仍在执行的工作项。
  (VOID)KeWaitForSingleObject(&mIdleEvent, Executive, KernelMode, FALSE, NULL);
  Item = mWorkItem;
  mWorkItem = NULL;
  if (Item != NULL) {
    IoUninitializeWorkItem(Item);
    ExFreePoolWithTag(Item, RKG_DISP_POOL_TAG);
  }

  // 3. 三个口的末条状态记成未连接（Flags 0、ELD 与容器 ID 全 0）；这一段不再经过工作项。
  RkgDispAudioStatusFrom(0u, 0u, 0u, NULL, 0u, NULL, &Zero);
  KeAcquireSpinLock(&mStatusLock, &Old);
  for (Port = 0; Port < RKG_DISP_AUDIO_PORT_COUNT; Port++) {
    mStatus[Port] = Zero;
    mStatusDirty[Port] = 0;
  }
  KeReleaseSpinLock(&mStatusLock, Old);

  if (mCallbackReg != NULL) {                  // 4. 末条零状态直接发，仍在 PASSIVE、不持显示锁
    for (Port = 0; Port < RKG_DISP_AUDIO_PORT_COUNT; Port++) {
      RkgDispAudioMsgFill(Port, &Zero, &Msg);
      ExNotifyCallback(mCallbackObject, &Msg, NULL);
      GpuLog('I', RKG_DISP_AUDIO_CB_STATUS_FMT, (ULONG)Port, Zero.Flags, (ULONG)0, (ULONG)0, (ULONG)0,
             (ULONG)Zero.EldLength, (ULONG)0);
    }
  }

  // 5. 注销登记并释放对象引用；登记串行化在同一把 KMUTEX 里，停止后不会再登记。
  RkgLockAcquire(&mCallbackLock);
  if (mCallbackReg != NULL) {
    ExUnregisterCallback(mCallbackReg);
    mCallbackReg = NULL;
    GpuLog('I', RKG_DISP_AUDIO_CB_SHUTDOWN_FMT);
  }
  if (mCallbackObject != NULL) {
    ObfDereferenceObject(mCallbackObject);
    mCallbackObject = NULL;
  }
  RkgLockRelease(&mCallbackLock);
}

// DriverEntry 交来本驱动的驱动对象：状态通知的工作项以它为 IoObject（见上面工作项一节）。PASSIVE，只调一次。
VOID
RkgDispAudioDriverEntry (_In_ PDRIVER_OBJECT DriverObject)
{
  mDriverObject = DriverObject;
}

#endif // _NTDDK_
