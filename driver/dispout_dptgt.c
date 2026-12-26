// dispout_dptgt.c：目标 2（DP）的热插拔处置——取连接器的状态快照，与上一次比较，接上时上电、读 DPCD 与 EDID、
// 建模式表并报告连接，断开时关输出、清缓存并报告断开；重连按先断开再接上处置，IRQ_HPD 与训练通过后的每秒一拍交给
// 链路守护（RkgDpWatch）。快照与计数记进 RKG_DISP 的 DpStats，供 0xE03 的 DP 块读取。
// 文档：DPA-OUT-TGT-HPD、DPA-OUT-TGT-SET
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 所属模块 DPA-OUT-TGT-HPD（docs/usbc-dp/output/target/README.md 的"组成"表）。做法见
// docs/usbc-dp/output/target/design.md 的"DPA-OUT-TGT-HPD 热插拔"与 docs/display/monitors/hotplug/design.md 的
// "DP 目标（目标 2）"一节；连接器的接口契约在 usbc/usbc_dpif.h，说明在 docs/usbc-dp/typec/connector/design.md 的
// "DPA-TC-CONN-IF 与 GPU 内核驱动的接口"一节；DP 控制器的入口与并发约束在 docs/usbc-dp/output/controller/design.md。
// 文件末尾另有 DPA-OUT-TGT-SET：VP0 的像素时钟（RkgDispDpSetClock，V0PLL 与 dclk_vop0 的写入）与换模式点亮
// （RkgDispDpSetMode：关流、时钟、VP0 的时序与接口位、CLUSTER0 的窗口、提交、链路训练与视频流），以及子设备电源
// 请求（RkgDispDpPowerRequest）与停止设备的关输出（RkgDispDpOutputStop）。DPA-OUT-AUD 一节是开流之后的 DP 音频
// 配置（RkgDispDpAudioOpen），打开的条件见 docs/usbc-dp/output/audio/design.md。HDR10 同时涉及这两节：
// 输出色彩空间是生效的 12 时，开流之后写组 2 的 HDR 静态元数据 SDP（RkgDispDpHdrSdpApply），热插拔线程每一拍按为本口提供画面
// 的源的元数据序号重写（RkgDispDpHdrTick）；VSC 与色度在开流之前由 RkgDispDpTimingFormat 定。
//
// 线程：唯一的调用方是 dispout_hpd.c 的 RkgDispHpdThread，每拍（250 ms，连接器的事件让它提前醒）在 PortMask 含
// bit2 时调 RkgDispDpTick 一次。上一次快照归线程所有（RkgDispHpdThread 的栈上），本文件不保存；同一个变化因此
// 只处置一次。处置失败已报告断开而快照不再变化时，由线程栈上的重连预算按 1、2、4、8 秒退避最多重走 4 次完整接上。
// 换模式由系统提交 VidPn 时经
// dispout_vidpn.c 的提交本体调进来（PASSIVE）。
//
// 并发与锁：
//   * AUX、读 DPCD 与 EDID、组合 PHY 的上电、链路训练都不持 Disp->Lock：一次 AUX 最长 10 ms，读四块 EDID 可达
//     数百毫秒，持着它会把系统的提交与显示器电源请求挡住。DP 控制器自己用 Dp->Lock 与 Dp->AuxLock 串行化（锁序见
//     dispout_dp.c 的文件头）。
//   * 只写 Tgt[2] 的 EDID 缓存、模式列表、模式表、连接态与 DpApplied 时短暂持 Disp->Lock。EDID 的校验与解析、
//     模式表的过滤都在锁外做完，成功之后一次写进缓存：接上失败时 Tgt[2] 保持原样（断开处置已经清空）。
//   * 报告连接态调 RkgDispHpdIndicate，不持任何锁（它调系统的 DxgkCbIndicateChildStatus）。
// 全部在 PASSIVE_LEVEL。蓝屏与中断路径不调本文件。
#include "dispout.h"
#include "dispout_eld.h"   // DPA-OUT-AUD：目标 2 的音频打开条件按 EDID 的 CTA 基本音频位判（纯头）
#include "dispout_audio.h" // DPA-OUT-AUD：口 2 的音频状态消息（RkgDispAudioStatusSync）
#include "vopmmu.h"         // 恢复扫描地址之前核对光圈页（RkgVopMmuScanCheck）

#define RKG_DPTGT_LOG "disp.dp:"

// 组 2（HDR 静态元数据 SDP）的重写，实现在文件末尾的 DPA-OUT-TGT-SET 一节（点亮与热插拔线程共用）。
static VOID RkgDispDpHdrTick (_Inout_ PRKG_DISP Disp);
static VOID RkgDispDpRetryTick (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_DP_WATCH *Watch,
                                _In_ const RK3588USBC_DP_STATE *State, _In_ const RKG_DISP_DP_SNAP *Now,
                                _In_ uint32_t Event, _In_ uint32_t HpdChanged);
static VOID RkgDispDpTickLocked (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_DP_SNAP *Prev,
                                 _Inout_ RKG_DISP_DP_WATCH *Watch);
static NTSTATUS RkgDispDpSetModeLocked (_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_EDID_MODE *Mode,
                                        _In_ ULONG64 ScanPa);
VOID RkgDispDpPowerRequestLocked (_Inout_ PGPU_DEVICE Dev, _In_ ULONG On, _In_ PCSTR Who);
static BOOLEAN RkgDispDpOutputStopLocked (_Inout_ PRKG_DISP Disp, _In_ PCSTR Why);
// 第二个口的关键状态快照与前后对照（实现见下面 RkgDispDpP1Snap 一段）。
static VOID RkgDispDpP1Snap (_Inout_ PRKG_DISP Disp, _Out_ RKG_DISP_P1_CHECK *Snap);
static VOID RkgDispDpP1Check (_Inout_ PRKG_DISP Disp, _In_ PCSTR Event, _In_ const RKG_DISP_P1_CHECK *Before);

// 把连接器的状态快照（RK3588USBC_DP_STATE）里比较要用的六项抄进纯头的视图（RKG_DISP_DP_SNAP）。
// 其余字段（Attached、Orientation、DpEntered、HpdSeq、DisplayOut、PhyFailed 等）不参与比较：前三项由
// DpConfigured 与 HpdHigh 覆盖，DisplayOut 是系统通知不是连接状态，PHY 失败按"没有配置"落在 Available/DpConfigured
// 上。Event 只在这里用一次，不写进显示上下文。
static VOID
RkgDispDpSnapOf (_In_ const RK3588USBC_DP_STATE *State, _Out_ RKG_DISP_DP_SNAP *Snap)
{
  RtlZeroMemory(Snap, sizeof(*Snap));
  Snap->Available = State->Available;
  Snap->DpConfigured = State->DpConfigured;
  Snap->PinAssignment = State->PinAssignment;
  Snap->DpLanes = State->DpLanes;
  Snap->HpdHigh = State->HpdHigh;
  Snap->HpdSeq = State->HpdSeq;
  Snap->IrqHpdSeq = State->IrqHpdSeq;
}

// ---- 统计与最近一次快照 -------------------------------------------------------------------------------------------
// 快照与计数记进 RKG_DISP 的 DpStats：0xE03 的 DP 块从这里取，不再把热插拔处置拿不到的字段写成"未读取"。快照每拍
// 抄一次（连接器不可用时是真实的全 0 快照，不是"没有记录"）；接上与断开由处置计数；训练与 AUX 的四个计数抄
// RKG_DP 的同名计数——它们由 dispout_dp.c 在训练与 AUX 里更新，本文件只同步，不另计一份。全部是尽力写：诊断在
// 另一线程读，可能读到半更新的一份（与本驱动其他块的诊断口径相同）。

// 这一拍的连接器快照。SnapValid 最后写，八个字段写完之后过一道屏障：读者看到 1 时八个字段已经都到位。
static VOID
RkgDispDpStatsSnapshot (_Inout_ PRKG_DISP Disp, _In_ const RK3588USBC_DP_STATE *State)
{
  Disp->DpTgt.DpStats.Available = State->Available;
  Disp->DpTgt.DpStats.DpConfigured = State->DpConfigured;
  Disp->DpTgt.DpStats.PinAssignment = State->PinAssignment;
  Disp->DpTgt.DpStats.DpLanes = State->DpLanes;
  Disp->DpTgt.DpStats.HpdHigh = State->HpdHigh;
  Disp->DpTgt.DpStats.HpdSeq = State->HpdSeq;
  Disp->DpTgt.DpStats.IrqHpdSeq = State->IrqHpdSeq;
  Disp->DpTgt.DpStats.PhyFailed = State->PhyFailed;
  KeMemoryBarrier();                               // 八项要先于 SnapValid 可见：ARM64 上普通存储可以重排
  Disp->DpTgt.DpStats.SnapValid = 1u;
}

// 把 RKG_DP 的四个计数抄进 DpStats。训练次数与失败次数在 RkgDpLinkTrain 里加（失败含降速后仍失败的整次训练），
// 重训次数在 RkgDpWatch 里加，AUX 失败次数在每一次 AUX 传输里加。换模式与链路守护之后各同步一次，诊断看到的与
// 控制器自己的记录一致。
static VOID
RkgDispDpStatsSync (_Inout_ PRKG_DISP Disp)
{
  ULONG Ok = (Disp->DpTgt.Dp.Trainings > Disp->DpTgt.Dp.TrainFailures) ? (Disp->DpTgt.Dp.Trainings - Disp->DpTgt.Dp.TrainFailures) : 0u;

  InterlockedExchange(&Disp->DpTgt.DpStats.TrainOk, (LONG)Ok);
  InterlockedExchange(&Disp->DpTgt.DpStats.TrainFail, (LONG)Disp->DpTgt.Dp.TrainFailures);
  InterlockedExchange(&Disp->DpTgt.DpStats.Retrains, (LONG)Disp->DpTgt.Dp.Retrains);
  InterlockedExchange(&Disp->DpTgt.DpStats.AuxFails, (LONG)Disp->DpTgt.Dp.AuxFailures);
}

// 记一次失败：阶段号与那个阶段读到的值，给 0xE03 的 DP 块。日志另按各路径写（含阶段名与更多读数）。
static VOID
RkgDispDpFail (_Inout_ PRKG_DISP Disp, ULONG Stage, ULONG Read)
{
  Disp->DpTgt.DpStats.FailStage = Stage;
  Disp->DpTgt.DpStats.FailRead = Read;
}

// 接上处置失败时那个阶段最相关的一笔读数：哪一步读到的量与它的失败有关。
static ULONG
RkgDispDpFailReadOf (_In_ PRKG_DISP Disp, _In_ const RK3588USBC_DP_STATE *State, _In_ ULONG Stage)
{
  switch (Stage) {
    case RKG_DISP_DPFAIL_LANE_COUNT:
      return (ULONG)State->DpLanes;
    case RKG_DISP_DPFAIL_DETECT:
      return Disp->DpTgt.Dp.SinkCount;
    case RKG_DISP_DPFAIL_EDID_READ:
      return Disp->DpTgt.Dp.AuxLastStatus;
    case RKG_DISP_DPFAIL_EDID_CHECK:
    case RKG_DISP_DPFAIL_EDID_PARSE:
      return Disp->DpTgt.Dp.EdidLen;
    case RKG_DISP_DPFAIL_MODE_LIST:
      return Disp->DpTgt.Dp.MaxRate;
    default:
      return 0u;                                   // 上电一步的读数是 PMU1 的两个寄存器，失败行里已写出
  }
}

// 接上处置失败时的统一行：阶段、状态码与当时的读数。读数取自 DP 控制器（DPCD 能力区的前三个字节、转接头后面的
// 显示器数）与连接器的快照（引脚分配、通道数）。写完按关输出的次序收尾（关视频流与发送、组合 PHY 下电并清
// PhyOn、控制器软复位），再关 DP 控制器：目标不报告连接，由热插拔线程的重连预算按退避再试（见 RkgDispDpRetryTick）。
// 每次接上尝试失败都写这一行；重连受预算与退避限制，不会因快照不变而每拍重写，最后一次之后另有一行预算用完。
static VOID
RkgDispDpConnectFailed (_Inout_ PRKG_DISP Disp, _In_ const RK3588USBC_DP_STATE *State, _In_ PCSTR Stage, _In_ ULONG Code,
                        _In_ NTSTATUS Status, _In_opt_ PCSTR Detail)
{
  RKG_DISP_P1_CHECK P1;

  GpuLog('W', RKG_DPTGT_LOG " target 2 connect failed at %s (status 0x%08lx%s%s; dpcd rev 0x%02x, max rate code "
         "0x%02x, max lanes 0x%02x, sink count %lu, connector pin assignment %lu, connector lanes %lu): the target "
         "stays disconnected and is retried with the bounded hotplug backoff",
         Stage, (ULONG)Status, (Detail != NULL) ? ", " : "", (Detail != NULL) ? Detail : "",
         Disp->DpTgt.Dp.Dpcd[0], Disp->DpTgt.Dp.Dpcd[1], Disp->DpTgt.Dp.Dpcd[2], Disp->DpTgt.Dp.SinkCount, (ULONG)State->PinAssignment,
         (ULONG)State->DpLanes);
  RkgDispDpFail(Disp, Code, RkgDispDpFailReadOf(Disp, State, Code));
  RkgDispDpP1Snap(Disp, &P1);
  RkgDpOutputOff(&Disp->DpTgt.Dp, FALSE);
  RkgDpPowerOff(&Disp->DpTgt.Dp);
  RkgDispDpP1Check(Disp, "power off", &P1);
}

// 接上：DP 控制器上电 → 读 DPCD 能力（转接头后面没有显示器时 RkgDpDetect 返回 STATUS_NO_SUCH_DEVICE）→ 读 EDID →
// 按实读块数夹取扩展块数 → 按与两个 HDMI 口同一组上限校验与解析（缓存上限 512 字节、4 块）→ 按 DP 判据过滤
// 模式（时序、线路格式位、视频端口的 dclk 与 V0PLL 可得；与上报给系统的模式表同一组规则）→ 模式表非空时写 Tgt[2]
// 的缓存与模式表、置连接态、报告连接。任一步失败都走 RkgDispDpConnectFailed：写一行原因、关控制器、不报告连接，
// Tgt[2] 保持断开处置之后的样子。转接头后面没有显示器不是失败：不写失败行；NoSink 非空时置 1，调用方用它抑制
// 失败重连预算。PASSIVE，调用方不持锁。
static VOID
RkgDispDpConnect (_Inout_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _In_ const RK3588USBC_DP_STATE *State,
                  _Out_opt_ uint32_t *NoSink)
{
  RKG_DISP_EDID_LIMITS Lim;
  RKG_DISP_EDID_INFO   Info;
  RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_EDID_MODE   Usable[RKG_DISP_EDID_MAX_MODES];
  RKG_DISP_DP_WIRE_IN  Wire;
  uint32_t             Reasons[RKG_DISP_DPMODE_COUNT];
  RKG_DISP_EDID_STATUS EdidStatus;
  RKG_DISP_P1_CHECK    P1;
  uint32_t             Blocks = 0;
  uint32_t             Count = 0;
  uint32_t             UsableCount;
  uint32_t             Len;
  uint32_t             Lanes;
  uint32_t             Rate;
  ULONG                Index;
  NTSTATUS             Status;

  if (NoSink != NULL) {
    *NoSink = 0u;
  }
  if (State->DpLanes != 2u && State->DpLanes != 4u) {
    // 事件判据已经拦下这一档（RkgDispCalcDpLinked），这里只防御：没有通道数就没有组合 PHY 的配置。
    RkgDispDpConnectFailed(Disp, State, "lane count", RKG_DISP_DPFAIL_LANE_COUNT, STATUS_INVALID_PARAMETER,
                           "the connector reports no 2 or 4 lanes");
    return;
  }
  RkgDispDpP1Snap(Disp, &P1);
  Status = RkgDpPowerOn(&Disp->DpTgt.Dp);
  RkgDispDpP1Check(Disp, "power on", &P1);
  if (!NT_SUCCESS(Status)) {
    RkgDispDpConnectFailed(Disp, State, "power-on", RKG_DISP_DPFAIL_POWER_ON, Status, NULL);
    return;
  }
  Status = RkgDpDetect(&Disp->DpTgt.Dp, State->DpLanes);
  if (!NT_SUCCESS(Status)) {
    if (Status == STATUS_NO_SUCH_DEVICE) {
      // 转接头（USB-C 转 HDMI 一类）接着而它后面没有显示器：不是失败，是"没有可显示的对端"，只写这一行。
      // RkgDpDetect 已经给组合 PHY 上过电；控制器下电之前先按关输出的次序把它关掉。
      GpuLog('I', RKG_DPTGT_LOG " branch device without sink");
      if (NoSink != NULL) {
        *NoSink = 1u;
      }
      RkgDpOutputOff(&Disp->DpTgt.Dp, FALSE);
      RkgDpPowerOff(&Disp->DpTgt.Dp);
      return;
    }
    RkgDispDpConnectFailed(Disp, State, "detect", RKG_DISP_DPFAIL_DETECT, Status, NULL);
    return;
  }
  Status = RkgDpReadEdid(&Disp->DpTgt.Dp);
  if (!NT_SUCCESS(Status)) {
    RkgDispDpConnectFailed(Disp, State, "edid read", RKG_DISP_DPFAIL_EDID_READ, Status, NULL);
    return;
  }
  Len = Disp->DpTgt.Dp.EdidLen;
  if (Len == 0u) {
    RkgDispDpConnectFailed(Disp, State, "edid check", RKG_DISP_DPFAIL_EDID_CHECK, STATUS_DEVICE_DATA_ERROR,
                           "no bytes were read");
    return;
  }
  if (Len > RKG_DISP_EDID_MAX) {
    Len = RKG_DISP_EDID_MAX;                 // 控制器缓存与目标缓存同为 512 字节；防御越界
  }
  // 块 0 声明的扩展块数可能超过实读块数（扩展块读失败时只保留前面的块）：按实读块数改小并补校验和，
  // 与 DDC 读缓存同一处做法，否则 RkgDispEdidValidate 回 SHORT。
  if ((uint32_t)Disp->DpTgt.Dp.Edid[126] + 1u > Len / RKG_DISP_EDID_BLOCK_SIZE) {
    RkgDispEdidClampExtCount(Disp->DpTgt.Dp.Edid, Len / RKG_DISP_EDID_BLOCK_SIZE);
  }
  // 与 DDC 读缓存同一份核对：头、块数与每块校验和。解析也用同一组上限（回退开关、源端上限、视频端口宽高、链路
  // 上限与 SetTimings），所以目标 2 的缓存与两个 HDMI 口的缓存口径相同。
  EdidStatus = RkgDispEdidValidate(Disp->DpTgt.Dp.Edid, Len, &Blocks);
  if (EdidStatus != RKG_DISP_EDID_OK) {
    RkgDispDpConnectFailed(Disp, State, "edid check", RKG_DISP_DPFAIL_EDID_CHECK, STATUS_DEVICE_DATA_ERROR,
                           RkgDispEdidStatusName(EdidStatus));
    return;
  }
  RkgDispEdidLimitsFor(Disp->HdmiMaxPixelKhz, RkgDispVidpnSetTimings(Disp), &Lim);
  EdidStatus = RkgDispEdidParseEx(Disp->DpTgt.Dp.Edid, Len, &Lim, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count);
  if (EdidStatus != RKG_DISP_EDID_OK) {
    RkgDispDpConnectFailed(Disp, State, "edid parse", RKG_DISP_DPFAIL_EDID_PARSE, STATUS_DEVICE_DATA_ERROR,
                           RkgDispEdidStatusName(EdidStatus));
    return;
  }
  if (Count > RKG_DISP_EDID_MAX_MODES) {
    Count = RKG_DISP_EDID_MAX_MODES;
  }
  // 可用通道数与最高速率取 RkgDpDetect 算好的上限（连接器 DpLanes 与 DPCD MAX_LANE_COUNT 的较小值、HBR3 与 DPCD
  // MAX_LINK_RATE 的较小值）。过滤与上报给系统的模式表同一组线路格式规则（RkgDispDpModeTable 用同一个函数与同一份
  // 输入）：EDID 的位深与编码能力、对端的 VSC 色度扩展能力、三个开关与本次链路都进 RkgDispCalcDpModesEx。
  RtlZeroMemory(Reasons, sizeof(Reasons));
  RtlZeroMemory(&Wire, sizeof(Wire));
  Lanes = Disp->DpTgt.Dp.MaxLanes;
  Rate = Disp->DpTgt.Dp.MaxRate;
  Wire.Lanes      = Lanes;
  Wire.MaxRateKhz = Rate;
  Wire.VscOk      = (uint32_t)Disp->DpTgt.Dp.VscOk;
  Wire.DeepColor  = Disp->DeepColor;
  Wire.WireFormat = Disp->Output.WireFormat;
  Wire.SetTimings = RkgDispVidpnSetTimings(Disp);
  Wire.Info       = &Info;                     // 刚解析出的这一份 EDID；解析失败已在上面返回
  UsableCount = RkgDispCalcDpModesEx(Modes, Count, &Wire, Usable, RKG_DISP_EDID_MAX_MODES, Reasons);
  if (UsableCount == 0u) {
    // 不回落 1080p60：带宽、时钟与对端的编码能力都是接上时才知道的量，回落可能点不亮（target/design.md 的模式表一节）。
    // 判据：每条模式要能按一种线路格式点亮（EDID 声明的位深与编码、VSC 色度扩展、三个开关与本次链路放得下），
    // 且视频端口给得出 dclk、V0PLL 有频点。
    RkgDispDpConnectFailed(Disp, State, "mode list", RKG_DISP_DPFAIL_MODE_LIST, STATUS_UNSUCCESSFUL,
                           "no edid mode can be lit with a wire format the sink and the link allow, or the video port "
                           "cannot clock it");
    return;
  }
  if (UsableCount > RKG_DISP_EDID_MAX_MODES) {
    UsableCount = RKG_DISP_EDID_MAX_MODES;
  }

  // 成功：一次写进 Tgt[2]。EDID 字节、解析结果、模式列表、模式表与连接态在同一把锁里换，读的一方（描述符查询、
  // 模式枚举与子设备状态）看不到中间态。EdidSeq 加 1 让分块查询认出缓存换过（与 DDC 写缓存那一处相同）。
  RkgLockAcquire(&Disp->Lock);
  RtlCopyMemory(Disp->Tgt[RKG_DISP_TGT_DP].Edid, Disp->DpTgt.Dp.Edid, Len);
  Disp->Tgt[RKG_DISP_TGT_DP].EdidLen = Len;
  Disp->Tgt[RKG_DISP_TGT_DP].EdidValid = 1;
  Disp->Tgt[RKG_DISP_TGT_DP].EdidInfo = Info;
  Disp->Tgt[RKG_DISP_TGT_DP].EdidInfoValid = 1;
  // 模式表由 RkgDispDpModeTable 从这份列表里按 EdidModeCount 取；不写它，目标 2 的模式集就是空的。
  RtlCopyMemory(Disp->Tgt[RKG_DISP_TGT_DP].EdidModes, Modes, Count * sizeof(Modes[0]));
  Disp->Tgt[RKG_DISP_TGT_DP].EdidModeCount = Count;
  Disp->Tgt[RKG_DISP_TGT_DP].EdidSeq++;
  for (Index = 0; Index < UsableCount && Index < RKG_DISP_MODE_MAX; Index++) {
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[Index].Width = Usable[Index].HDisplay;
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[Index].Height = Usable[Index].VDisplay;
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[Index].Pitch = RkgDispCalcPrimaryPitch((uint32_t)Usable[Index].HDisplay);
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[Index].Format = RKG_DISP_FMT_A8R8G8B8;
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[Index].Rotation = (ULONG)D3DDDI_ROTATION_IDENTITY;
    Disp->Tgt[RKG_DISP_TGT_DP].Mode[Index].Reserved = 0;
  }
  Disp->Tgt[RKG_DISP_TGT_DP].ModeCount = (UsableCount < RKG_DISP_MODE_MAX) ? UsableCount : RKG_DISP_MODE_MAX;
  Disp->Tgt[RKG_DISP_TGT_DP].Connected = 1;
  RkgLockRelease(&Disp->Lock);

  InterlockedIncrement(&Disp->DpTgt.DpStats.Connects);
  GpuLog('I', RKG_DPTGT_LOG " target 2 connected: %lu lane(s) at %lu khz (connector pin assignment %lu, hpd high), "
         "edid %lu byte(s) in %u block(s), %lu of %lu mode(s) usable; child %u is reported connected",
         (ULONG)Lanes, (ULONG)Rate, (ULONG)State->PinAssignment, (ULONG)Len, (UINT)Blocks, (ULONG)UsableCount,
         (ULONG)Count, (UINT)RKG_DISP_TGT_DP);
  // 连接变化通知（同两个 HDMI 口的热插拔处置）：Tgt[2].Connected 已写好，虚拟显示器收到后读 0xE03，掩码的 bit2
  // 已经是 1，不等它的 2 s 轮询就撤掉。
  RkgCpuEvPost(Dev, NULL, RKG_CPUEV_KIND_DISPLAY_CHANGE, 0u);
  (VOID)RkgDispHpdIndicate(Dev, Disp, RKG_DISP_TGT_DP, 1);
  // 音频驱动按这份 EDID 的 ELD 报插孔状态与显示器信息：读完 EDID、写进 Tgt[2] 之后发一次口 2 的状态（与两个 HDMI
  // 口"接上并读完 EDID 之后"同一个时机）。通知在工作项里发，本函数不持 Disp->Lock。
  RkgDispAudioStatusSync(Disp, RKG_DISP_TGT_DP);
}

// 断开：先让 VP0 待机、清 DP0 的接口位，再关 DP 输出与控制器，然后清 Tgt[2] 的 EDID 缓存、模式表、连接态与生效模式
// 记录，最后报告断开。SinkPresent 只决定关输出时要不要给显示器写 DPCD D3：HPD 已经为低、连接器不可用或没有配置时
// 不发 AUX（那样只会等超时并写失败行）。VP0 的待机与接口位在关输出之前：目标 2 可能在扫源 2 的缓冲，先把视频端口停掉
// 再断链路（controller/design.md 的"关输出"：先停视频端口，再关 DP 链路）。PASSIVE，调用方不持锁。
static VOID
RkgDispDpDisconnect (_Inout_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _In_ const RK3588USBC_DP_STATE *State,
                     _In_ PCSTR Why)
{
  BOOLEAN SinkPresent = (State->Available != 0u && State->HpdHigh != 0u && State->DpConfigured != 0u) ? TRUE : FALSE;
  RKG_DISP_P1_CHECK P1;
  ULONG   EdidValid;
  ULONG   EdidLen;
  ULONG   WasConnected;

  // 先清 DpAppliedValid 与线路记录：之后的翻页按"目标 2 未点亮"拒绝、不再重写 CLUSTER0 的表，关窗因此是最后一笔
  // 窗口写入（不清时关输出的一段里翻页还会把整张表写回影子寄存器，下一次点亮又按旧地址开窗）。已在写的翻页由
  // 它自己的核对收尾，目标 2 的操作串行归它自己的操作锁。
  RkgLockAcquire(&Disp->Lock);
  Disp->DpTgt.DpAppliedValid = 0;
  Disp->Output.DpWire.Valid = 0;                    // 断开处置关过输出：线路记录作废
  RkgLockRelease(&Disp->Lock);
  // 关窗排在待机之前（与两个 HDMI 口关输出同一顺序）：VP0 还在出帧时关窗随下一帧生效并等提交位自清，
  // 之后硬件不再读已撤下的缓冲；不关时最后一笔翻页的表留在窗口里，无扫描地址的点亮会把它再扫出来。
  RkgDispDpFlipGateCloseAndDrain(Disp);
  RkgDispDpP1Snap(Disp, &P1);
  (VOID)RkgDispDpDeskClose(Disp, "disconnect");
  RkgDispDpStandby(Disp, FALSE);
  RkgDispDpIfOff(Disp);
  RkgDpOutputOff(&Disp->DpTgt.Dp, SinkPresent);
  RkgDpPowerOff(&Disp->DpTgt.Dp);
  RkgDispDpP1Check(Disp, "power off", &P1);
  InterlockedIncrement(&Disp->DpTgt.DpStats.Disconnects);

  RkgLockAcquire(&Disp->Lock);
  WasConnected = Disp->Tgt[RKG_DISP_TGT_DP].Connected;
  EdidValid = Disp->Tgt[RKG_DISP_TGT_DP].EdidValid;
  EdidLen = Disp->Tgt[RKG_DISP_TGT_DP].EdidLen;
  Disp->Tgt[RKG_DISP_TGT_DP].EdidValid = 0;
  Disp->Tgt[RKG_DISP_TGT_DP].EdidLen = 0;
  Disp->Tgt[RKG_DISP_TGT_DP].EdidInfoValid = 0;
  Disp->Tgt[RKG_DISP_TGT_DP].EdidModeCount = 0;
  Disp->Tgt[RKG_DISP_TGT_DP].ModeCount = 0;
  Disp->Tgt[RKG_DISP_TGT_DP].Connected = 0;
  Disp->DpTgt.DpAppliedValid = 0;
  Disp->Output.DpWire.Valid = 0;                    // 断开处置关过输出：线路记录作废（上面已清，这里再清一次）
  Disp->Tgt[RKG_DISP_TGT_DP].AudioOn = 0;    // 关输出做的软复位已清掉音频配置与 SDP
  RtlZeroMemory(&Disp->Tgt[RKG_DISP_TGT_DP].EdidInfo, sizeof(Disp->Tgt[RKG_DISP_TGT_DP].EdidInfo));
  RkgLockRelease(&Disp->Lock);

  if (EdidValid != 0u || EdidLen != 0u) {
    // 换显示器或同一台重新上电之后，模式表与链路上限都要按新的 EDID 算（与第二个口拔掉清缓存同一原因）。
    GpuLog('I', RKG_DPTGT_LOG " target 2 edid cache cleared (EdidValid %lu, EdidLen %lu): the next connect reads it "
           "again", EdidValid, EdidLen);
  }
  GpuLog('I', RKG_DPTGT_LOG " target 2 disconnected: %s (available %lu, configured %lu, hpd %lu, lanes %lu, connected "
         "%lu -> 0): output off, child %u is reported disconnected",
         (Why != NULL) ? Why : "the connector reports no display", (ULONG)State->Available,
         (ULONG)State->DpConfigured, (ULONG)State->HpdHigh, (ULONG)State->DpLanes, WasConnected,
         (UINT)RKG_DISP_TGT_DP);
  // 连接变化通知：Tgt[2].Connected 已清 0，虚拟显示器读 0xE03 时 bit2 已经是 0。处置之前就没接（重复的断开处置）
  // 时不发，免得它白读一次。
  if (WasConnected != 0u) {
    RkgCpuEvPost(Dev, NULL, RKG_CPUEV_KIND_DISPLAY_CHANGE, 0u);
  }
  (VOID)RkgDispHpdIndicate(Dev, Disp, RKG_DISP_TGT_DP, 0);
  // 断开之后发一次口 2 的状态：EDID 缓存与连接态都已清，Flags 为 0、EldLength 为 0，音频端点显示未连接（与两个
  // HDMI 口拔掉之后同一个时机）。通知在工作项里发，本函数不持 Disp->Lock。
  RkgDispAudioStatusSync(Disp, RKG_DISP_TGT_DP);
}

// 链路守护的一拍。判据是纯函数 RkgDispCalcDpWatchDue：训练通过后每 1 s 读一次；IrqHpdSeq 与上一次守护看到的序号
// 不同就立即读。RkgDpWatch 读 SINK_COUNT、服务中断向量与链路状态，链路不再满足时自己重新训练——它内部的重训不关
// 视频流（controller/design.md 的 DPA-OUT-CTRL-WATCH），本文件不访问 VP0 与接口位。转接头后面的显示器没了时按断开
// 处置（与连接器报告的断开同一份收尾）。
// 重训失败不再把目标留在"已连接、没有视频流"：控制器已经清掉 Trained，继续等不会改变状态；参考实现只写一行警告，
// 没有恢复路径。这里按失败阶段与状态码走同一份断开收尾，报告断开后由系统重新枚举。AUX 读状态失败不是训练失败：
// 只记阶段与读数，链路保持原样，下一拍按超时再读。
static VOID
RkgDispDpWatchStep (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_DP_WATCH *Watch,
                    _In_ const RK3588USBC_DP_STATE *State, _In_ const RKG_DISP_DP_SNAP *Now)
{
  ULONG64             Now100ns;
  uint32_t            SinceMs;
  uint32_t            Trained;
  uint32_t            Action;
  BOOLEAN             SinkGone = FALSE;
  RKG_DP_WATCH_RESULT WatchResult;
  CHAR                Why[96];
  NTSTATUS            Status;

  if (Watch == NULL) {
    return;
  }
  Now100ns = GpuNow100ns();
  SinceMs = (uint32_t)RkgDispCalcQpcAgeMs(Watch->Last100ns, Now100ns);
  Trained = (Disp->DpTgt.Dp.Trained != FALSE) ? 1u : 0u;
  if (RkgDispCalcDpWatchDue(Trained, SinceMs, Now->IrqHpdSeq, Watch->LastIrqHpdSeq) == 0u) {
    return;
  }
  Watch->Last100ns = Now100ns;
  Watch->LastIrqHpdSeq = Now->IrqHpdSeq;
  Status = RkgDpWatch(&Disp->DpTgt.Dp, &SinkGone, &WatchResult);
  Action = RkgDpCalcWatchAction((uint32_t)Status, (SinkGone != FALSE) ? 1u : 0u, WatchResult.Retrained);
  if (Action == RKG_DP_WATCH_ACTION_DISCONNECT_SINK_GONE) {
    // 转接头接着、它后面的显示器没了：与连接器报告的拔出同一份收尾，连接态清 0 并报告断开。
    RkgDispDpDisconnect(Dev, Disp, State, "the display behind the adapter is gone");
    return;
  }
  if (Action == RKG_DP_WATCH_ACTION_DISCONNECT_RETRAIN_FAIL) {
    (VOID)RtlStringCbPrintfA(Why, sizeof(Why), "link retraining failed at %s (ntstatus 0x%08lx)",
                             RkgDpCalcTrainStageName(WatchResult.TrainStage), (ULONG)WatchResult.TrainStatus);
    RkgDispDpDisconnect(Dev, Disp, State, Why);
    RkgDispDpFail(Disp, RKG_DISP_DPFAIL_WATCH, WatchResult.TrainStatus);
    return;
  }
  if (!NT_SUCCESS(Status)) {
    if (Disp->DpTgt.DpStats.FailStage != RKG_DISP_DPFAIL_WATCH || Disp->DpTgt.DpStats.FailRead != Disp->DpTgt.Dp.AuxLastStatus) {
      GpuLog('W', RKG_DPTGT_LOG " watch: the link status could not be read (status 0x%08lx; aux_status 0x%08lx at "
             "address 0x%05lx, result %lu): the link is left as it is, the next watch reads again",
             (ULONG)Status, Disp->DpTgt.Dp.AuxLastStatus, Disp->DpTgt.Dp.AuxLastAddress, Disp->DpTgt.Dp.AuxLastResult);
    }
    RkgDispDpFail(Disp, RKG_DISP_DPFAIL_WATCH, Disp->DpTgt.Dp.AuxLastStatus);
  }
}

// 取这一拍重连判定要用的两个驱动记录。Tgt[2].Connected 与 DpAppliedValid 都在 Disp->Lock 里写；这里只读一份。
static VOID
RkgDispDpRetrySample (_Inout_ PRKG_DISP Disp, _Out_ uint32_t *Connected, _Out_ uint32_t *AppliedValid)
{
  RkgLockAcquire(&Disp->Lock);
  *Connected = (Disp->Tgt[RKG_DISP_TGT_DP].Connected != 0u) ? 1u : 0u;
  *AppliedValid = (Disp->DpTgt.DpAppliedValid != 0u) ? 1u : 0u;
  RkgLockRelease(&Disp->Lock);
}

// 重连预算动作的日志。ARMED 写下一第几次与退避；EXHAUSTED 是预算用完的第一行（状态机保证只回一次）。
static VOID
RkgDispDpRetryLogAction (_In_ const RKG_DISP_DP_WATCH *Watch, _In_ uint32_t Action, _In_ uint64_t Now100ns)
{
  uint64_t DueMs = 0u;

  if (Watch == NULL) {
    return;
  }
  if (Action == RKG_DISP_DP_RETRY_ACT_ARMED) {
    if (Watch->Retry.Due100ns > Now100ns) {
      DueMs = (Watch->Retry.Due100ns - Now100ns) / 10000ull;
    }
    GpuLog('I', RKG_DPTGT_LOG " target 2 reconnect retry %lu of %u scheduled in %llu ms (%s): the connector snapshot "
           "still reports a display, while child 2 is disconnected after a failed connect or output restore",
           (ULONG)(Watch->Retry.Attempts + 1u), (UINT)RKG_DISP_DP_RETRY_MAX, (ULONGLONG)DueMs,
           RkgDispCalcDpRetryEpisodeName(Watch->Retry.Episode));
  } else if (Action == RKG_DISP_DP_RETRY_ACT_EXHAUSTED) {
    GpuLog('E', RKG_DPTGT_LOG " target 2 reconnect retry budget exhausted (%lu of %u, %s): child 2 stays disconnected "
           "although the connector snapshot still reports a display; no more retries until a real unplug/replug. A "
           "successful initial connect or a recovery that reaches an applied mode would have reset this budget",
           (ULONG)Watch->Retry.Attempts, (UINT)RKG_DISP_DP_RETRY_MAX,
           RkgDispCalcDpRetryEpisodeName(Watch->Retry.Episode));
  }
}

// 快照事件处置之后跑重连预算。快照仍 linked 而驱动连接态为 0 是三类缺口的共同形状：初次接上失败、链路守护重训
// 失败断开、换模式/子设备 D0 恢复失败断开。到点时直接按接上处置重走一遍（上电、DPCD、EDID、模式表、报告 connect）。
// 系统因此看到清楚的 disconnect → connect；不是在同一条已失败连接上无声重试。CONNECT 动作先由状态机记账再调接上，
// 失败后下一步按下一档退避，成功时由第二次数值采样收尾（恢复段还要等 DpAppliedValid）。
static VOID
RkgDispDpRetryTick (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_DP_WATCH *Watch,
                    _In_ const RK3588USBC_DP_STATE *State, _In_ const RKG_DISP_DP_SNAP *Now, _In_ uint32_t Event,
                    _In_ uint32_t HpdChanged)
{
  uint64_t Now100ns;
  uint32_t Connected = 0u;
  uint32_t AppliedValid = 0u;
  uint32_t ResetGeneration;
  uint32_t RetryNoSink = 0u;
  uint32_t Action;

  if (Watch == NULL || State == NULL || Now == NULL) {
    return;
  }
  Now100ns = GpuNow100ns();
  ResetGeneration = (Event == RKG_DISP_DP_EVENT_DISCONNECT || Event == RKG_DISP_DP_EVENT_REPLUG || HpdChanged != 0u) ? 1u : 0u;
  RkgDispDpRetrySample(Disp, &Connected, &AppliedValid);
  if (ResetGeneration != 0u || Event == RKG_DISP_DP_EVENT_IRQ_HPD || Connected != 0u) {
    Watch->NoSink = 0u;
  }
  if (Watch->NoSink != 0u) {
    // 转接头后面没有显示器不是失败：它只表示现在没有可枚举的对端。保持子设备断开，等 IRQ_HPD 或物理世代变化；
    // 不把这种静止状态消耗进失败重连预算，也不每 1、2、4、8 秒反复打扰一条已经确认没有显示器的转接链路。
    RkgDispCalcDpRetryClearEpisode(&Watch->Retry);
    Watch->Retry.LastConnected = 0u;
    return;
  }
  Action = RkgDispCalcDpRetryStep(&Watch->Retry, RkgDispCalcDpLinked(Now), Connected, AppliedValid, ResetGeneration,
                                  Now100ns);
  if (Action == RKG_DISP_DP_RETRY_ACT_ARMED || Action == RKG_DISP_DP_RETRY_ACT_EXHAUSTED) {
    RkgDispDpRetryLogAction(Watch, Action, Now100ns);
    return;
  }
  if (Action != RKG_DISP_DP_RETRY_ACT_CONNECT) {
    return;
  }

  GpuLog('I', RKG_DPTGT_LOG " target 2 reconnect retry %lu of %u (%s): the connector snapshot did not change, "
         "connecting again so the os sees disconnect followed by a new connect", (ULONG)Watch->Retry.Attempts,
         (UINT)RKG_DISP_DP_RETRY_MAX, RkgDispCalcDpRetryEpisodeName(Watch->Retry.Episode));
  RkgDispDpConnect(Dev, Disp, State, &RetryNoSink);
  if (RetryNoSink != 0u) {
    Watch->NoSink = 1u;
    RkgDispCalcDpRetryClearEpisode(&Watch->Retry);
    Watch->Retry.LastConnected = 0u;
    return;
  }
  RkgDispDpRetrySample(Disp, &Connected, &AppliedValid);
  Action = RkgDispCalcDpRetryStep(&Watch->Retry, RkgDispCalcDpLinked(Now), Connected, AppliedValid, 0u, GpuNow100ns());
  if (Action == RKG_DISP_DP_RETRY_ACT_ARMED || Action == RKG_DISP_DP_RETRY_ACT_EXHAUSTED) {
    RkgDispDpRetryLogAction(Watch, Action, GpuNow100ns());
  }
}

// 热插拔线程的一拍：查一次连接器快照，与 Prev 比较，按结论处置。Prev 与 Watch 由调用方持有（线程栈上的
// RKG_DISP_DP_SNAP 与 RKG_DISP_DP_WATCH），返回前更新为这一拍的快照。连接器不可用（快照全 0）或没有变化时什么
// 也不做，也不写日志；链路守护与快照变化无关，每拍按自己的节拍判一次。重连预算是唯一的例外：快照没有变化而
// 驱动连接态为 0 时，它按退避重走接上，见 RkgDispDpRetryTick。
static VOID
RkgDispDpTickLocked (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_DP_SNAP *Prev,
                     _Inout_ RKG_DISP_DP_WATCH *Watch)
{
  RK3588USBC_DP_STATE State;
  RKG_DISP_DP_SNAP    Now;
  uint32_t            Event;
  uint32_t            HpdChanged;
  uint32_t            ConnectNoSink = 0u;
  uint32_t            Connected = 0u;
  uint32_t            AppliedValid = 0u;
  uint32_t            Seq;

  if (Disp == NULL || Prev == NULL) {
    return;
  }
  RkgDpConnQueryState(&Disp->DpTgt.DpConn, &State);
  RkgDispDpStatsSnapshot(Disp, &State);
  RkgDispDpSnapOf(&State, &Now);
  Event = RkgDispCalcDpEvent(Prev, &Now);
  // HpdSeq 不参与事件比较，但它是物理 HPD 电平变化的累计次数：两次轮询之间完成的短拔出/插回会让前后快照的
  // 电平字段相同而序号已经增加。只在前后都表示接着时把它当作连接世代变化；HPD 真正停在低位时由断开事件处置。
  HpdChanged = RkgDispCalcDpHiddenReconnect(Prev, &Now);
  // 任何快照事件或 HpdSeq 世代变化都推翻"转接头后面没有显示器"的静止结论。IRQ_HPD 也算：下游显示器插到转接头
  // 后面时，HPD 电平可以已经是高，唯一可见的变化就是重复高被计成 IRQ_HPD。
  if (Watch != NULL && (Event != RKG_DISP_DP_EVENT_NONE || HpdChanged != 0u)) {
    Watch->NoSink = 0u;
  }
  switch (Event) {
    case RKG_DISP_DP_EVENT_CONNECT:
      RkgDispDpConnect(Dev, Disp, &State, &ConnectNoSink);
      break;
    case RKG_DISP_DP_EVENT_DISCONNECT:
      RkgDispDpDisconnect(Dev, Disp, &State, "the connector reports the display is gone");
      break;
    case RKG_DISP_DP_EVENT_REPLUG:
      // 引脚分配在 C、E（4 通道）与 D（2 通道）之间切换：通道数决定模式表与链路参数，先按拔掉处置再按接上处置。
      RkgDispDpDisconnect(Dev, Disp, &State, "the dp lane count changed");
      RkgDispDpConnect(Dev, Disp, &State, &ConnectNoSink);
      break;
    case RKG_DISP_DP_EVENT_IRQ_HPD:
      // 序号增加：这一拍只记录，读链路状态与重训归下面的链路守护（它立即按新序号读一次）。
      Seq = Now.IrqHpdSeq - Prev->IrqHpdSeq;
      GpuLog('I', RKG_DPTGT_LOG " irq hpd (%lu new of %lu; available %lu, configured %lu, hpd %lu, lanes %lu): "
             "recorded, the link watch handles the retrain", (ULONG)Seq, (ULONG)Now.IrqHpdSeq, (ULONG)Now.Available,
             (ULONG)Now.DpConfigured, (ULONG)Now.HpdHigh, (ULONG)Now.DpLanes);
      break;
    default:
      break;                                 // 无变化：一个寄存器都不访问，不写日志
  }
  if (HpdChanged != 0u && Event != RKG_DISP_DP_EVENT_REPLUG) {
    // 高→低→高在两次轮询之间完成：六字段事件比较看不到它，但连接器已经把 PHY/链路状态清掉过一次。先按断开收尾
    // （已经断开时 RkgDispDpDisconnect 幂等），再按当前快照整次接上；IRQ_HPD 同时出现时也不再只按链路抖动处理。
    RkgDispDpRetrySample(Disp, &Connected, &AppliedValid);
    GpuLog('W', RKG_DPTGT_LOG " target 2 hpd cycled between snapshots (hpd seq %lu -> %lu, connected %lu): treating "
           "it as unplug followed by replug", (ULONG)Prev->HpdSeq, (ULONG)Now.HpdSeq, (ULONG)Connected);
    if (Connected != 0u) {
      RkgDispDpDisconnect(Dev, Disp, &State, "hpd cycled between snapshots");
    }
    RkgDispDpConnect(Dev, Disp, &State, &ConnectNoSink);
  }
  if (Watch != NULL && ConnectNoSink != 0u) {
    Watch->NoSink = 1u;
  }
  *Prev = Now;
  // 组 2（HDR 静态元数据 SDP）的重写排在链路处置之前：翻页送来的元数据与连接变化无关，每一拍都要判一次；判定与写
  // 都不持 Disp->Lock 调控制器。
  RkgDispDpHdrTick(Disp);
  // 链路守护排在处置之后：接上的那一拍还没有训练，守护按未训练直接返回；断开的那一拍训练已清。
  RkgDispDpWatchStep(Dev, Disp, Watch, &State, &Now);
  // 快照边沿与链路守护都处置完之后核对重连预算：边沿带来的接上失败、守护重训失败断开都会在同一拍排第一次退避；
  // 快照没有变化而失败断开仍在时，到点按同一接上路径重试。真实断开/重插事件先把预算清掉。
  RkgDispDpRetryTick(Dev, Disp, Watch, &State, &Now, Event, HpdChanged);
  // 训练与 AUX 的计数在接上、断开与守护里都会变（AUX 失败可能就在接上的那几步），每拍同步一次，诊断不必等下一次
  // 训练或换模式才看到新值。
  RkgDispDpStatsSync(Disp);
}

// 目标 2 慢操作锁之外的公开入口。连接、断开、重连、IRQ_HPD 与链路守护是一整拍：同一时刻只能有一个目标 2
// 操作在读连接器状态、发 AUX、训练或收尾。锁序固定 DpOpLock → Disp->Lock → Dp->Lock → Dp->AuxLock；调用方不得
// 持其中任何一把进入。
VOID
RkgDispDpTick (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_DP_SNAP *Prev,
               _Inout_ RKG_DISP_DP_WATCH *Watch)
{
  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->DpTgt.Dp.OpLock);
  RkgDispDpTickLocked(Dev, Disp, Prev, Watch);
  RkgLockRelease(&Disp->DpTgt.Dp.OpLock);
}

// =====================================================================================================================
// DPA-OUT-TGT-SET：VP0 的像素时钟（V0PLL 与 dclk_vop0）
// =====================================================================================================================
// 十笔写入的偏移、位与次序在 dispout_regs.h 的 RkgDispCalcDpClkWrites 与 RkgDispCalcDpClkSame（纯函数，单测
// DPA-OUT-TGT-SET）；这里只做寄存器读写、每笔写后的读回比对、等锁定与日志。十笔全部是 CRU 的高 16 位写使能，
// 不读改写：MODE_CON0 里别的锁相环的模式、CLKSEL_CON112 里两个 HDMI 口的 dclk 源都不受影响。
//
// 锁相环的次序照 clk-pll.c 的 rockchip_rk3588_pll_set_params：先切慢速（V0PLL 旁路 24 MHz）→ 断电 → 写 m、p 与 s、
// k → 上电 → 等锁定（PLL_CON(94) 的 bit15，典型 250、最长 500 个 24 MHz 输入时钟，预算 1 ms）→ 切回正常；再让
// dclk_vop0_src 选 V0PLL 并设分频、dclk_vop0 选 dclk_vop0_src、开两个门。切慢速在设参数之前，是因为改分频时
// 锁相环的输出会抖，而这时它还不是任何人（本驱动只用它给 VP0）的时钟源。
//
// 等锁定是逐次读 PLL_CON(94) 的忙等，不调任何会睡眠的函数：延迟执行线程的最小分辨率超过 1 ms，睡一下就把 1 ms 的
// 预算用光。调用方不持 Disp->Lock、在 PASSIVE 调用；设频在锁外做，锁只用于记录状态。超时之后 MODE_CON0 留在慢速，
// 不切回正常：没有锁上的锁相环不能给视频端口当时钟；返回失败，由换模式与点亮按第 7 步收尾（VP0 待机、清
// DSP_IF_EN 的 bit0）。
//
// 新频率与当前相同时一笔不写：判据是七个寄存器与锁定位的读回，不看软件缓存——别的模块（固件、系统恢复）可能已经
// 把同一个频点写进去了。

// CRU 页的读写。Disp->Cru 是 CRU 主块的映射（建立显示上下文时映射一页），按字节偏移访问。
static ULONG
RkgDispDpCruRead (_In_ PRKG_DISP Disp, _In_ uint32_t Off)
{
  return READ_REGISTER_ULONG((PULONG)((volatile UCHAR *)Disp->Cru + Off));
}

// 高 16 位写使能：写值 = (掩码 << 16) | 值。写完读回并返回读回值（每笔写后都要核对字段）。
static ULONG
RkgDispDpCruWrite (_In_ PRKG_DISP Disp, _In_ uint32_t Off, _In_ uint32_t Val)
{
  WRITE_REGISTER_ULONG((PULONG)((volatile UCHAR *)Disp->Cru + Off), (ULONG)Val);
  return RkgDispDpCruRead(Disp, Off);
}

// ---- 第二个口的关键状态快照与前后对照（日志行 `disp.dp: port 1 check`） -------------------------------------------
// 目标 2 的换模式、关输出与控制器上下电会写 VOP2 的共享寄存器与 CRU。第二个口有没有被牵连，只能按同一件事前后两次
// 读回里属于它的字段比较得出：快照的结构、每项的掩码、比较与一行的正文都是纯函数（dispout_regs.h 的
// RKG_DISP_P1_CHECK、RkgDispCalcP1CheckDiff、RkgDispCalcP1CheckText），本函数只读寄存器。
//   * VOP2 主窗、CRU 用显示上下文已有的映射；
//   * HDMI1 控制器、HDPTX1 GRF 与 PMU1CRU 三页没有常驻映射，读时临时映射一页、读完解映射（与 PHY 上电那条序列的
//     做法相同）。
// 窗口没映射、映射失败或长度不够时那一项留在 Valid 之外，日志在括号里写读到几项之外的个数。VP1 是否仍在出帧不判：
// VOP2 没有行号或帧计数寄存器，INT_RAW 是锁存位、读它判不出进度（清它是中断服务例行的事），VP1 的 DSP_CTRL（含
// bit31 待机位）已在快照里。PASSIVE（与换模式的锁序相同），不新增锁、不写任何寄存器。
static volatile ULONG *
RkgDispDpP1MapPage (_In_ uint64_t Phys, _In_ uint32_t Len)
{
  PHYSICAL_ADDRESS Pa;

  if (Phys == 0u || Len == 0u) {
    return NULL;
  }
  Pa.QuadPart = (LONGLONG)Phys;
  return (volatile ULONG *)MmMapIoSpaceEx(Pa, Len, PAGE_READWRITE | PAGE_NOCACHE);
}

static VOID
RkgDispDpP1Snap (_Inout_ PRKG_DISP Disp, _Out_ RKG_DISP_P1_CHECK *Snap)
{
  volatile ULONG         *Hdmi;
  volatile ULONG         *PhyGrf;
  volatile ULONG         *PmuCru;
  const RKG_DISP_PORT_HW *Hw;
  uint32_t                Vp;

  RtlZeroMemory(Snap, sizeof(*Snap));
  if (Disp == NULL) {
    return;
  }
  Hw = &RkgDispPortHw[RKG_DISP_PORT1];
  Vp = Hw->Vp;

  // VOP2：第二个口的 VP1 的三项、桌面窗口 ESMART0 的两项与三个共享寄存器。
  if (Disp->Vop2 != NULL) {
    Snap->V[RKG_DISP_P1CHK_VP_DSP_CTRL] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(Vp));
    Snap->V[RKG_DISP_P1CHK_VP_BG_MIX] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_BG_MIX(Vp));
    Snap->V[RKG_DISP_P1CHK_VP_PRE_SCAN] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_PRE_SCAN_HTIMING(Vp));
    Snap->V[RKG_DISP_P1CHK_DSP_IF_EN] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
    Snap->V[RKG_DISP_P1CHK_DSP_IF_CTRL] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_CTRL);
    Snap->V[RKG_DISP_P1CHK_OVL_CTRL] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_CTRL);
    Snap->V[RKG_DISP_P1CHK_OVL_PORT_SEL] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
    Snap->V[RKG_DISP_P1CHK_OVL_LAYER_SEL] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
    Snap->Valid |= (1u << RKG_DISP_P1CHK_VP_DSP_CTRL) | (1u << RKG_DISP_P1CHK_VP_BG_MIX) |
                   (1u << RKG_DISP_P1CHK_VP_PRE_SCAN) | (1u << RKG_DISP_P1CHK_DSP_IF_EN) |
                   (1u << RKG_DISP_P1CHK_DSP_IF_CTRL) | (1u << RKG_DISP_P1CHK_OVL_CTRL) |
                   (1u << RKG_DISP_P1CHK_OVL_PORT_SEL) | (1u << RKG_DISP_P1CHK_OVL_LAYER_SEL);
    // 第二个口的桌面窗口（ESMART0）在窗口块里：Cluster 或 Esmart 的电源域关着时不读（与诊断读法同一条守卫），
    // 那两项留在 Valid 之外。
    if (!RkgDispPwrWindowBlocked(Disp, RKG_DISP_PWR_SKIP_DIAG)) {
      Snap->V[RKG_DISP_P1CHK_ESMART0_CTRL] = RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_ESMART0_CTRL);
      Snap->V[RKG_DISP_P1CHK_ESMART0_MST] = RkgDispVop2ReadReg(Disp, Hw->MstOff);
      Snap->Valid |= (1u << RKG_DISP_P1CHK_ESMART0_CTRL) | (1u << RKG_DISP_P1CHK_ESMART0_MST);
    }
  }

  // CRU：第二个口的 dclk 源与两个门，以及 HDMI1 与 HDPTX PHY1 的 APB 复位。
  if (Disp->Cru != NULL && Disp->CruLen >= RKG_DISP_CRU_SRST_CON72_OFF + sizeof(ULONG)) {
    Snap->V[RKG_DISP_P1CHK_SEL111] = (uint32_t)RkgDispDpCruRead(Disp, RKG_DISP_CRU_CLKSEL111_OFF);
    Snap->V[RKG_DISP_P1CHK_SEL112] = (uint32_t)RkgDispDpCruRead(Disp, RKG_DISP_CRU_CLKSEL112_OFF);
    Snap->V[RKG_DISP_P1CHK_GATE52] = (uint32_t)RkgDispDpCruRead(Disp, RKG_DISP_CRU_GATE52_OFF);
    Snap->V[RKG_DISP_P1CHK_GATE53] = (uint32_t)RkgDispDpCruRead(Disp, RKG_DISP_CRU_GATE53_OFF);
    Snap->V[RKG_DISP_P1CHK_SOFTRST61] = (uint32_t)RkgDispDpCruRead(Disp, RKG_DISP_CRU_SRST_CON61_OFF);
    Snap->V[RKG_DISP_P1CHK_SOFTRST72] = (uint32_t)RkgDispDpCruRead(Disp, RKG_DISP_CRU_SRST_CON72_OFF);
    Snap->Valid |= (1u << RKG_DISP_P1CHK_SEL111) | (1u << RKG_DISP_P1CHK_SEL112) |
                   (1u << RKG_DISP_P1CHK_GATE52) | (1u << RKG_DISP_P1CHK_GATE53) |
                   (1u << RKG_DISP_P1CHK_SOFTRST61) | (1u << RKG_DISP_P1CHK_SOFTRST72);
  }

  // PMU1CRU：PHY1 的 init、cmn 与 lane 复位。
  PmuCru = RkgDispDpP1MapPage(RKG_DISP_PMU1CRU_PHYS, RKG_DISP_PMU1CRU_LEN);
  if (PmuCru != NULL) {
    Snap->V[RKG_DISP_P1CHK_PMU_SOFTRST03] =
      (uint32_t)READ_REGISTER_ULONG((PULONG)((volatile UCHAR *)PmuCru + RKG_DISP_PMU1CRU_SRST_CON03_OFF));
    Snap->V[RKG_DISP_P1CHK_PMU_SOFTRST04] =
      (uint32_t)READ_REGISTER_ULONG((PULONG)((volatile UCHAR *)PmuCru + RKG_DISP_PMU1CRU_SRST_CON04_OFF));
    Snap->Valid |= (1u << RKG_DISP_P1CHK_PMU_SOFTRST03) | (1u << RKG_DISP_P1CHK_PMU_SOFTRST04);
    MmUnmapIoSpace((PVOID)PmuCru, RKG_DISP_PMU1CRU_LEN);
  }

  // HDMI1 控制器：CMU_STATUS（任何时钟状态下都可读）。
  Hdmi = RkgDispDpP1MapPage(Hw->HdmiPa, RKG_DISP_GRF_WIN_LEN);
  if (Hdmi != NULL) {
    Snap->V[RKG_DISP_P1CHK_CMU_STATUS] =
      (uint32_t)READ_REGISTER_ULONG((PULONG)((volatile UCHAR *)Hdmi + RKG_DISP_HDMIQP_CMU_STATUS));
    Snap->Valid |= (1u << RKG_DISP_P1CHK_CMU_STATUS);
    MmUnmapIoSpace((PVOID)Hdmi, RKG_DISP_GRF_WIN_LEN);
  }

  // HDPTX1 GRF：PHY1 的锁相环与像素时钟就绪。
  PhyGrf = RkgDispDpP1MapPage(Hw->HdptxGrfPa, RKG_DISP_GRF_WIN_LEN);
  if (PhyGrf != NULL) {
    Snap->V[RKG_DISP_P1CHK_PHY_GRF] =
      (uint32_t)READ_REGISTER_ULONG((PULONG)((volatile UCHAR *)PhyGrf + RKG_DISP_PHY_GRF_STATUS));
    Snap->Valid |= (1u << RKG_DISP_P1CHK_PHY_GRF);
    MmUnmapIoSpace((PVOID)PhyGrf, RKG_DISP_GRF_WIN_LEN);
  }
}

// 一件事做完之后写那一行 `port 1 check`：读一次快照，与 Before 比较，一项都没变写 I 级、有变化写 W 级。
// Event 是事件名（`set mode <宽>x<高>`、`output off`、`power on`、`power off`），由调用方给出。PASSIVE。
static VOID
RkgDispDpP1Check (_Inout_ PRKG_DISP Disp, _In_ PCSTR Event, _In_ const RKG_DISP_P1_CHECK *Before)
{
  RKG_DISP_P1_CHECK After;
  char              Text[400];
  uint32_t          Changed;

  RkgDispDpP1Snap(Disp, &After);
  Changed = RkgDispCalcP1CheckDiff(Before, &After, NULL, 0u);
  (VOID)RkgDispCalcP1CheckText(Before, &After, Text, sizeof(Text));
  GpuLog((Changed != 0u) ? 'W' : 'I', RKG_DPTGT_LOG " port 1 check (%s): %s", Event, Text);
}

// 写一组从 First 到 Last（含）的写入，每笔写后读回、核对字段；字段不符时记一笔并写一行（偏移、写入值、读回值、
// 掩码）。返回不符的笔数。
static uint32_t
RkgDispDpClockWriteSteps (_In_ PRKG_DISP Disp, _In_reads_(Count) const RKG_DISP_DPCLK_WRITE *W, _In_ uint32_t First,
                          _In_ uint32_t Last, _In_ uint32_t Count)
{
  ULONG    Rb;
  ULONG    Mask;
  uint32_t I;
  uint32_t Bad = 0;

  for (I = First; I <= Last && I < Count; I++) {
    Rb = RkgDispDpCruWrite(Disp, W[I].Off, W[I].Val);
    Mask = W[I].Val >> 16;
    if ((Rb & Mask) != (W[I].Val & Mask)) {
      Bad++;
      GpuLog('W', RKG_DPTGT_LOG " v0pll step %lu (cru +0x%03x): wrote 0x%08lx, readback 0x%08lx, field mask 0x%04lx",
             (ULONG)(I + 1u), (ULONG)W[I].Off, (ULONG)W[I].Val, Rb, Mask);
    }
  }
  return Bad;
}

// 按 dclk 设 VP0 的时钟：取 RkgDispCalcV0pllPick 的频点与分频，按上面的次序写 V0PLL、dclk_vop0_src 与
// dclk_vop0。DclkHz 是 RkgDispCalcDpDclk 算出的 dclk（4:2:0 时是像素时钟的一半，其余等于像素时钟）：换模式按它设频，
// 与 DSP_CLK_CTRL 的两个分频同一份来源。成功返回 STATUS_SUCCESS；CRU 没有映射返回 STATUS_DEVICE_NOT_READY；这个 dclk
// 没有可用的频点或参数超出寄存器范围（都不写一笔）返回 STATUS_INVALID_PARAMETER；锁定超时或读回不符回
// STATUS_UNSUCCESSFUL（前者不切回正常）。
// 不睡眠、不入队：只用寄存器访问与忙等。调用方不持 Disp->Lock、在 PASSIVE 调用，设频在锁外做，锁只用于记录状态。
NTSTATUS
RkgDispDpSetClock (_Inout_ PRKG_DISP Disp, _In_ uint32_t DclkHz)
{
  RKG_DISP_V0PLL_PICK  Pick;
  RKG_DISP_DPCLK_WRITE W[RKG_DISP_DPCLK_WRITE_COUNT];
  RKG_DISP_DPCLK_CUR   Cur;
  ULONG64              Qpc;
  ULONG64              Start;
  ULONG64              Now;
  ULONG                Rb;
  ULONG                Polls = 0;
  ULONG                ElapsedUs;
  uint32_t             Count;
  uint32_t             Bad;
  BOOLEAN              Locked = FALSE;

  if (Disp == NULL || Disp->Cru == NULL || Disp->CruLen < RKG_DISP_CRU_GATE52_OFF + 4u) {
    GpuLog('E', RKG_DPTGT_LOG " v0pll: cru window not usable (mapped %d, length 0x%lx, need 0x%x), clock %lu khz not set",
           (Disp != NULL && Disp->Cru != NULL) ? 1 : 0, (Disp != NULL) ? (ULONG)Disp->CruLen : 0ul,
           RKG_DISP_CRU_GATE52_OFF + 4u, (ULONG)DclkHz);
    return STATUS_DEVICE_NOT_READY;
  }
  if (RkgDispCalcV0pllPick(DclkHz, &Pick) == 0u) {
    // 拒绝：像素时钟超出 V0PLL 与整数分频能给出的范围（表外的频点要小数分频，本驱动不实现）。
    GpuLog('E', RKG_DPTGT_LOG " v0pll: clock %lu khz is not reachable (no rk3588_pll_rates point over a divider of "
           "1 to %lu within 0.5%%, or above %lu khz), nothing written", (ULONG)DclkHz,
           (ULONG)RKG_DISP_V0PLL_DIV_MAX, (ULONG)RKG_DISP_V0PLL_CLOCK_MAX_KHZ);
    return STATUS_INVALID_PARAMETER;
  }
  if (Pick.DclkHz > RKG_DISP_V0PLL_DCLK_MAX_HZ) {
    // 防御：选频已经卡住 600 MHz 的 dclk 上限，这里再核一遍，免得把超出上限的频点写给视频端口。
    GpuLog('E', RKG_DPTGT_LOG " v0pll: clock %lu khz picked dclk %lu hz above %lu hz, nothing written",
           (ULONG)DclkHz, (ULONG)Pick.DclkHz, (ULONG)RKG_DISP_V0PLL_DCLK_MAX_HZ);
    return STATUS_INVALID_PARAMETER;
  }
  Count = RkgDispCalcDpClkWrites(Pick.Rate.P, Pick.Rate.M, Pick.Rate.S, Pick.Rate.K, Pick.Div, W,
                                 RKG_DISP_DPCLK_WRITE_COUNT);
  if (Count != RKG_DISP_DPCLK_WRITE_COUNT) {
    GpuLog('E', RKG_DPTGT_LOG " v0pll: %lu khz picked p %lu m %lu s %lu k %ld over a divider of %lu, out of the "
           "register range, nothing written", (ULONG)DclkHz, (ULONG)Pick.Rate.P, (ULONG)Pick.Rate.M,
           (ULONG)Pick.Rate.S, (LONG)Pick.Rate.K, (ULONG)Pick.Div);
    return STATUS_INVALID_PARAMETER;
  }

  // 当前值：七个寄存器与锁定位的读回。
  Cur.ModeCon0 = RkgDispDpCruRead(Disp, RKG_DISP_CRU_MODE_CON0_OFF);
  Cur.PllConM = RkgDispDpCruRead(Disp, RKG_DISP_CRU_V0PLL_M_OFF);
  Cur.PllConP = RkgDispDpCruRead(Disp, RKG_DISP_CRU_V0PLL_P_OFF);
  Cur.PllConK = RkgDispDpCruRead(Disp, RKG_DISP_CRU_V0PLL_K_OFF);
  Cur.ClkSel111 = RkgDispDpCruRead(Disp, RKG_DISP_CRU_CLKSEL111_OFF);
  Cur.ClkSel112 = RkgDispDpCruRead(Disp, RKG_DISP_CRU_CLKSEL112_OFF);
  Cur.GateCon52 = RkgDispDpCruRead(Disp, RKG_DISP_CRU_GATE52_OFF);
  Cur.PllLock = RkgDispDpCruRead(Disp, RKG_DISP_CRU_V0PLL_LOCK_OFF);
  if (RkgDispCalcDpClkSame(&Cur, W, Count) != 0u) {
    GpuLog('I', RKG_DPTGT_LOG " v0pll %lu khz already set (p %lu m %lu s %lu k %ld, divider %lu, dclk %lu hz; "
           "mode_con0 0x%08lx, clksel_con111 0x%08lx, clksel_con112 0x%08lx, gate_con52 0x%08lx, pll_con94 0x%08lx): "
           "nothing written", (ULONG)DclkHz, (ULONG)Pick.Rate.P, (ULONG)Pick.Rate.M, (ULONG)Pick.Rate.S,
           (LONG)Pick.Rate.K, (ULONG)Pick.Div, (ULONG)Pick.DclkHz, Cur.ModeCon0, Cur.ClkSel111, Cur.ClkSel112,
           Cur.GateCon52, Cur.PllLock);
    return STATUS_SUCCESS;
  }

  // 1～5：切慢速、断电、m、p 与 s、k。
  Bad = RkgDispDpClockWriteSteps(Disp, W, RKG_DISP_DPCLK_STEP_MODE_SLOW, RKG_DISP_DPCLK_STEP_K, Count);

  // 6：上电，随后等锁定。预算 1 ms，忙等。
  Bad += RkgDispDpClockWriteSteps(Disp, W, RKG_DISP_DPCLK_STEP_PWR_UP, RKG_DISP_DPCLK_STEP_PWR_UP, Count);
  Start = KeQueryInterruptTimePrecise(&Qpc);
  for (;;) {
    Polls++;
    Rb = RkgDispDpCruRead(Disp, RKG_DISP_CRU_V0PLL_LOCK_OFF);
    if ((Rb & RKG_DISP_CRU_V0PLL_LOCK) != 0u) {
      Locked = TRUE;
      break;
    }
    Now = KeQueryInterruptTimePrecise(&Qpc);
    if (Now - Start >= (ULONG64)RKG_DISP_CRU_V0PLL_LOCK_POLL_US * 10ull) {
      break;
    }
  }
  Now = KeQueryInterruptTimePrecise(&Qpc);
  ElapsedUs = (ULONG)((Now - Start) / 10ull);
  if (!Locked) {
    // 超时：写出 PLL_CON(94) 的读数与这次的参数；MODE_CON0 留在慢速，锁相环的输出不接到视频端口。
    GpuLog('E', RKG_DPTGT_LOG " v0pll %lu khz did not lock in %lu us (p %lu m %lu s %lu k %ld, divider %lu, %lu "
           "poll(s); pll_con94 = 0x%08lx, mode_con0 = 0x%08lx, left at slow): the clock is not set",
           (ULONG)DclkHz, ElapsedUs, (ULONG)Pick.Rate.P, (ULONG)Pick.Rate.M, (ULONG)Pick.Rate.S, (LONG)Pick.Rate.K,
           (ULONG)Pick.Div, Polls, Rb, RkgDispDpCruRead(Disp, RKG_DISP_CRU_MODE_CON0_OFF));
    return STATUS_UNSUCCESSFUL;
  }

  // 7～10：切回正常、dclk_vop0_src 选 V0PLL 并设分频、dclk_vop0 选 src、开两个门。
  Bad += RkgDispDpClockWriteSteps(Disp, W, RKG_DISP_DPCLK_STEP_MODE_NORM, RKG_DISP_DPCLK_STEP_GATE52, Count);
  GpuLog((Bad != 0u) ? 'W' : 'I', RKG_DPTGT_LOG " v0pll %lu khz: p %lu m %lu s %lu k %ld, divider %lu, dclk %lu hz "
         "(%lu ppm), locked in %lu us after %lu poll(s), %lu write(s) with %lu readback mismatch(es)",
         (ULONG)DclkHz, (ULONG)Pick.Rate.P, (ULONG)Pick.Rate.M, (ULONG)Pick.Rate.S, (LONG)Pick.Rate.K,
         (ULONG)Pick.Div, (ULONG)Pick.DclkHz, (ULONG)Pick.ErrPpm, ElapsedUs, Polls, (ULONG)Count, (ULONG)Bad);
  return (Bad != 0u) ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}

// =====================================================================================================================
// DPA-OUT-AUD：目标 2 的 DP 音频
// =====================================================================================================================
// 打开音频的时机是每次打开视频流之后（换模式的第 6 步与子设备 D0 的恢复）：RkgDpOutputOff 做的控制器软复位会清掉
// 音频配置与 SDP 寄存器组，而音频输入的格式不随音频流的开关改变。判据与两个 HDMI 口相同：EDID 有 CTA 扩展块且
// 声明基本音频（RkgDispEldCtaAudio）。持 Disp->Lock 时不调 RkgDp* 的入口：锁内只把 Tgt[2] 的 EDID 缓存拷一份、
// 写"音频已打开"的记录，放锁后写控制器。
// 音频状态消息（回调对象 \Callback\RkHdmiAudio 的口 2）在接上、断开、每次开流与关流之后各发一次，入口是
// RkgDispAudioStatusSync：它在锁内按 Tgt[2] 的 EDID 缓存造 ELD（连接类型 DP）与 Tgt[2].AudioOn，通知由工作项发出。
//
// 没打开的原因按"同一原因只写第一次"计：换模式可能每次提交都执行一次，逐次写会占满日志。换模式与恢复两条路径
// 可能同时走到这里，标志与次数按原子操作改写（与 dispout_audio.c 的 RkgDispAudioRefuse 相同）。
#define RKG_DPTGT_AUDIO_NO_EDID        0u   // Tgt[2] 的 EDID 缓存为空（还没有读到）
#define RKG_DPTGT_AUDIO_NO_CTA         1u   // EDID 没有 CTA 扩展块
#define RKG_DPTGT_AUDIO_NO_BASIC_AUDIO 2u   // CTA 扩展块头没有基本音频位
#define RKG_DPTGT_AUDIO_CONTROLLER     3u   // DP 控制器没有接受写入（未上电等）
#define RKG_DPTGT_AUDIO_REASON_COUNT   4u

static LONG mDpAudioSkipSeen;                                   // 1 << 原因码：已经写过第一次（InterlockedOr）
static LONG mDpAudioSkipCount[RKG_DPTGT_AUDIO_REASON_COUNT];    // 每个原因的总次数（InterlockedIncrement）

static PCSTR
RkgDispDpAudioReasonName (_In_ uint32_t Reason)
{
  switch (Reason) {
    case RKG_DPTGT_AUDIO_NO_EDID:
      return "no edid in the target 2 cache";
    case RKG_DPTGT_AUDIO_NO_CTA:
      return "the edid has no cta extension block";
    case RKG_DPTGT_AUDIO_NO_BASIC_AUDIO:
      return "the cta block does not declare basic audio";
    default:
      return "the dp controller did not take the audio registers";
  }
}

// 音频没打开的一行原因：对象、判定用到的字段与取值、次数。同一原因只在第一次写出。
static VOID
RkgDispDpAudioSkip (_In_ uint32_t Reason, _In_ ULONG EdidValid, _In_ ULONG EdidLen, _In_ uint32_t HasCta,
                    _In_ uint32_t BasicAudio, _In_ NTSTATUS Status)
{
  LONG   Bit;
  LONG   Old;
  LONG   Count;

  if (Reason >= RKG_DPTGT_AUDIO_REASON_COUNT) {
    Reason = RKG_DPTGT_AUDIO_REASON_COUNT - 1u;
  }
  Bit = (LONG)(1u << Reason);
  Count = InterlockedIncrement(&mDpAudioSkipCount[Reason]);
  Old = InterlockedOr(&mDpAudioSkipSeen, Bit);
  if ((Old & Bit) != 0) {
    return;                                    // 别的线程已经写过第一次
  }
  GpuLog('W', RKG_DPTGT_LOG " audio not enabled: %s (edid valid %lu, edid %lu byte(s), cta %u, basic audio %u, "
         "status 0x%08lx); occurrence %ld", RkgDispDpAudioReasonName(Reason), EdidValid, EdidLen, HasCta, BasicAudio,
         (ULONG)Status, Count);
}

// 打开 DP0 的音频，结果写进 Tgt[2].AudioOn（音频状态消息的 Flags bit2 取它）。成功与失败各写一行。PASSIVE，
// 调用方不持 Disp->Lock。控制器只在视频流已打开时才有音频要发；调用点都在 RkgDpVideoEnable 成功之后。
static VOID
RkgDispDpAudioOpen (_Inout_ PRKG_DISP Disp)
{
  UCHAR    Edid[RKG_DISP_EDID_MAX];
  ULONG    EdidValid = 0;
  ULONG    Len = 0;
  ULONG    AudConfig1 = 0;
  uint32_t HasCta = 0;
  uint32_t BasicAudio = 0;
  NTSTATUS Status = STATUS_SUCCESS;
  BOOLEAN  On = FALSE;

  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  EdidValid = Disp->Tgt[RKG_DISP_TGT_DP].EdidValid;
  Len = Disp->Tgt[RKG_DISP_TGT_DP].EdidLen;
  if (Len > RKG_DISP_EDID_MAX) {
    Len = RKG_DISP_EDID_MAX;                 // 防御越界：缓存上限与 Tgt[2] 的 Edid 数组相同
  }
  if (EdidValid != 0u && Len != 0u) {
    RtlCopyMemory(Edid, Disp->Tgt[RKG_DISP_TGT_DP].Edid, Len);
  }
  RkgLockRelease(&Disp->Lock);

  if (EdidValid == 0u || Len == 0u) {
    RkgDispDpAudioSkip(RKG_DPTGT_AUDIO_NO_EDID, EdidValid, Len, 0u, 0u, Status);
    goto Done;
  }
  (VOID)RkgDispEldCtaAudio(Edid, Len, &HasCta, &BasicAudio);
  if (HasCta == 0u) {
    RkgDispDpAudioSkip(RKG_DPTGT_AUDIO_NO_CTA, EdidValid, Len, HasCta, BasicAudio, Status);
    goto Done;
  }
  if (BasicAudio == 0u) {
    RkgDispDpAudioSkip(RKG_DPTGT_AUDIO_NO_BASIC_AUDIO, EdidValid, Len, HasCta, BasicAudio, Status);
    goto Done;
  }
  Status = RkgDpAudioEnable(&Disp->DpTgt.Dp, &AudConfig1);
  if (!NT_SUCCESS(Status)) {
    RkgDispDpAudioSkip(RKG_DPTGT_AUDIO_CONTROLLER, EdidValid, Len, HasCta, BasicAudio, Status);
    goto Done;
  }
  On = TRUE;
  GpuLog('I', RKG_DPTGT_LOG " audio on: spdif 2ch 16bit, aud_config1 0x%08lx", AudConfig1);

Done:
  RkgLockAcquire(&Disp->Lock);
  Disp->Tgt[RKG_DISP_TGT_DP].AudioOn = (On != FALSE) ? 1u : 0u;
  RkgLockRelease(&Disp->Lock);
}

// =====================================================================================================================
// DPA-OUT-TGT-SET：目标 2（DP）的换模式与点亮
// =====================================================================================================================
// 系统提交含"源 2 → 目标 2"的路径时由 dispout_vidpn.c 的提交本体调进来。七步照 docs/usbc-dp/output/target/design.md
// 的"换模式与点亮"：
//   1. 关视频流（已开时），VP0 进待机并等回执；本次的线路编码与位深在这一步按 Tgt[2] 的记录取下（RkgDispDpWireOf），
//      记进 Disp->Output.DpWire；
//   2. 按 RkgDispCalcDpDclk 算出的 dclk 设 V0PLL 与 dclk_vop0（RkgDispDpSetClock；4:2:0 的 dclk 是像素时钟的一半）；
//   3. VP0 的时序、DSP_CLK_CTRL 的两个分频、DSP_CTRL 整字（按编码）、背景与 OVL_CTRL、DSP_IF_EN 的 DP0 字段与
//      DSP_IF_POL 的同步极性；
//   4. CLUSTER0 的桌面窗口（扫描地址属于这次提交时；没有地址时留背景，等翻页那一笔再绑）；
//   5. 一笔 VP0 的 CFG_DONE 提交，等提交位被取走；
//   6. 链路训练（RkgDpLinkTrain）通过后打开视频流（RkgDpVideoEnable）：两者都按第 1 步记下的编码与位深传，
//      4:2:0 且对端支持 VSC 色度扩展时另发 VSC SDP；
//   7. 任一步失败：VP0 待机、清 DSP_IF_EN 的 DP0 使能位，再按关输出的次序关视频流与发送、组合 PHY 下电并清
//      PhyOn、控制器软复位与下电；Tgt[2].Connected 清 0 并报告断开，日志写出失败的步号与读数。
//
// 第 1 步与第 6 步之间的衔接：控制器没有"只关视频流"的入口，RkgDpOutputOff 会把组合 PHY 一起关、控制器复位。所以
// 关输出时 SinkPresent 传 FALSE（不把显示器送进 DPCD D3，马上要重开），第 6 步训练之前按"接上"的次序重新
// RkgDpDetect（上电 PHY、读回能力），再训练。不重新读 EDID 与模式表：它们由接上处置建好，这次只换模式。
// 提交把目标 2 摘出拓扑时也这样关输出，下一次加回目标 2 的第一次换模式按同一处重新检测。
//
// 锁：AUX、训练与等锁相环都不持 Disp->Lock（DP 控制器自己的 Dp->Lock/AuxLock 串行化），只有写 Tgt[2]、DpApplied
// 时短暂持锁。PASSIVE。返回值给提交本体判日志，不判提交失败（与第二个口的规则相同）。
// 本次要出的线路格式：系统选中且已生效时取 Tgt[2] 记录的编码与位深，否则 RGB 8 位（旧入口只能出 RGB，
// RkgDispCalcDpWireWant）；CSC 按同一记录的输出色彩空间取（G22_P709 → BT709L、G2084_P2020 → BT2020，
// RkgDispCalcYuvCsc）；ColorSpace 一并带回（记录生效时是记录值，否则 0），点亮与换模式比较按它判 HDR。
// 调用方持 Disp->Lock。
static VOID
RkgDispDpWireOf (_In_ PRKG_DISP Disp, _Out_ uint32_t *Encoding, _Out_ uint32_t *Bits, _Out_ uint32_t *Csc,
                 _Out_ uint32_t *ColorSpace)
{
  uint32_t Enc = RKG_DISP_WIRE_RGB;
  uint32_t BitDepth = 8u;

  RkgDispCalcDpWireWant(Disp->Tgt[RKG_DISP_TGT_DP].SetTimingValid, Disp->Tgt[RKG_DISP_TGT_DP].SetTimingEncoding,
                        Disp->Tgt[RKG_DISP_TGT_DP].SetTimingBits, &Enc, &BitDepth);
  if (Encoding != NULL) {
    *Encoding = Enc;
  }
  if (Bits != NULL) {
    *Bits = BitDepth;
  }
  if (Csc != NULL) {
    *Csc = RkgDispCalcYuvCsc(Disp->Tgt[RKG_DISP_TGT_DP].SetTimingColorSpace);
  }
  if (ColorSpace != NULL) {
    // 记录生效且是 12 时输出按 HDR（BT.2020）；其余情形（旧入口、被移除的路径、不认识的取值）按 SDR，与
    // RkgDispCalcYuvCsc 对不认识的取值按 BT.709 同一口径。
    *ColorSpace = ((Disp->Tgt[RKG_DISP_TGT_DP].SetTimingValid != 0u) &&
                   (RkgDpCalcCsHdr(Disp->Tgt[RKG_DISP_TGT_DP].SetTimingColorSpace) != 0u)) ? RKG_DP_CS_HDR
                                                                                         : RKG_DP_CS_SDR;
  }
}

// 开流之前按编码与输出色彩空间定 VSC 与色度：4:2:0 要发 VSC（色度不在 MSA 里），HDR（12）也一定要发——BT.2020 的
// 色度与动态范围只能在 VSC 里告诉显示器。两者都要对端支持 VSC 色度扩展（Dp->VscOk，RkgDpDetect 每次重读）；不支持时
// 按不发处理，RkgDpVideoEnable 另有同一道防御。HDR 的色度按编码取 BT.2020：RGB 用 BT2020_RGB、YCbCr 用 BT2020_YCC
// [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2364-2377]。调用方已填好 Encoding 与
// Bpc，不持 Disp->Lock。
static VOID
RkgDispDpTimingFormat (_In_ PRKG_DISP Disp, _Inout_ RKG_DP_TIMING *Timing, _In_ uint32_t Cs)
{
  uint32_t Vsc = (Timing->Encoding == RKG_DISP_WIRE_YUV420) ? 1u : 0u;

  if (RkgDpCalcCsHdr(Cs) != 0u) {
    Vsc = 1u;
    Timing->Colorimetry = (Timing->Encoding == RKG_DISP_WIRE_RGB) ? RKG_DP_VSC_COLORIMETRY_BT2020_RGB
                                                                 : RKG_DP_VSC_COLORIMETRY_BT2020_YCC;
  }
  Timing->Vsc = ((Vsc != 0u) && (Disp->DpTgt.Dp.VscOk != FALSE)) ? 1u : 0u;
}

// 开流之后的组 2（HDR 静态元数据 SDP）。Cs 是 12 时按为本口提供画面的源待写槽的元数据造帧写进组 2：序号 0（还没收到过
// 元数据，或写侧正在改这一槽）按缺省帧（EOTF 2、其余 0）发，热插拔线程下一拍按稳定的序号重发。Cs 不是 12 时清组 2
// 的使能。对端不支持 VSC 色度扩展时照样写，另写一行说明 BT.2020 的色度没有告诉显示器。
// 锁：读记录与元数据持 Disp->Lock，写控制器（RkgDpHdrSdpSet 自己拿 Dp->Lock）在放锁之后；序号记录在写完之后持
// Disp->Lock 写。PASSIVE，调用方不持 Disp->Lock。
static VOID
RkgDispDpHdrSdpApply (_Inout_ PRKG_DISP Disp, _In_ uint32_t Cs)
{
  RKG_DISP_HDR10_METADATA Meta;
  uint8_t                 Frame[RKG_DISP_DRM_IF_BYTES];
  uint32_t                HasMeta = 0u;
  uint32_t                Seq = 0u;
  ULONG                   PrevAttempt = 0u;
  ULONG                   Feed;
  NTSTATUS                Status;

  if (RkgDpCalcCsHdr(Cs) == 0u) {
    RkgDpHdrSdpOff(&Disp->DpTgt.Dp);
    RkgLockAcquire(&Disp->Lock);
    Disp->Output.DpHdr.Seq = 0u;
    Disp->Output.DpHdr.Attempt = 0u;
    RkgLockRelease(&Disp->Lock);
    return;
  }
  RtlZeroMemory(&Meta, sizeof(Meta));
  RkgLockAcquire(&Disp->Lock);
  Feed = Disp->Tgt[RKG_DISP_TGT_DP].Feed;
  PrevAttempt = Disp->Output.DpHdr.Attempt;
  if (RkgDispHdmiQpHdrMetaRead(Disp, Feed, &Meta, &Seq) && Seq != 0u) {
    HasMeta = 1u;
  } else {
    Seq = 0u;
  }
  RkgLockRelease(&Disp->Lock);
  RkgDispHdmiQpDrmFrame((HasMeta != 0u) ? &Meta : NULL, Frame);
  Status = RkgDpHdrSdpSet(&Disp->DpTgt.Dp, Frame);
  RkgLockAcquire(&Disp->Lock);
  if (NT_SUCCESS(Status)) {
    Disp->Output.DpHdr.Seq = Seq;
    Disp->Output.DpHdr.Attempt = Seq;
  } else if (Status == STATUS_DEVICE_NOT_READY) {
    // 读与写之间控制器下电：硬件一笔没写，不记这一次的序号，下一次点亮、换模式或下一拍重试。
    Disp->Output.DpHdr.Attempt = RkgDispHdmiQpDrmAttemptNext(RKG_DISP_DRM_TRY_DEFERRED, Seq, PrevAttempt);
  } else {
    Disp->Output.DpHdr.Attempt = Seq;               // 写失败也记：同一个序号不每拍重试，下一次点亮或换模式再写
  }
  RkgLockRelease(&Disp->Lock);
  if (!NT_SUCCESS(Status)) {
    GpuLog('W', RKG_DPTGT_LOG " target 2 hdr static metadata sdp: the frame for metadata seq %lu was not written (status "
           "0x%08lx)", (ULONG)Seq, (ULONG)Status);
  }
  if (Disp->DpTgt.Dp.VscOk == FALSE) {
    GpuLog('W', RKG_DPTGT_LOG " target 2 hdr: the sink does not report the vsc colorimetry extension (dpcd 0x%04x bit3, "
           "revision 0x%02lx), so the bt.2020 colorimetry is not told to the display; the hdr static metadata sdp is sent "
           "anyway (metadata seq %lu, colorimetry %lu)", RKG_DP_DPCD_FEATURE_ENUM, Disp->DpTgt.Dp.Caps.Revision, (ULONG)Seq,
           (ULONG)((Disp->DpTgt.Dp.Timing.Encoding == RKG_DISP_WIRE_RGB) ? RKG_DP_VSC_COLORIMETRY_BT2020_RGB
                                                                   : RKG_DP_VSC_COLORIMETRY_BT2020_YCC));
  }
}

// 目标 2 的控制器没上电时被跳过的累计次数，与最近一次写过 W 行的序号：W 行按序号只写一次，写成时在 I 行里
// 给出累计次数。只由热插拔线程写，PASSIVE。
static volatile LONG mDpHdrDeferSkips;
static uint32_t      mDpHdrDeferSeq;

// 热插拔线程每一拍：目标 2 的组 2 按与两个 HDMI 口相同的判定重写（RkgDispHdmiQpDrmTickWant：HDR 开着、待写序号非 0
// 且与已写、已试的都不同）。HDR 开着 = 目标 2 的记录生效且是 12、目标 2 已点亮（没点亮时组 2 随软复位清掉，点亮那一步
// 自己写）。锁：判定、取帧与记"已试"序号持 Disp->Lock，写控制器在放锁之后。控制器没上电时一笔不写、不记"已试"，
// 下一拍重试；读上电状态只取 Dp->Lock，不与 Disp->Lock 嵌套。
static VOID
RkgDispDpHdrTick (_Inout_ PRKG_DISP Disp)
{
  RKG_DISP_HDR10_METADATA Meta;
  uint8_t                 Frame[RKG_DISP_DRM_IF_BYTES];
  uint32_t                HdrOn;
  uint32_t                Pending = 0u;
  uint32_t                Prev;
  uint32_t                Seq;
  ULONG                   Skips;
  ULONG                   Feed;
  BOOLEAN                 Powered;
  NTSTATUS                Status;

  // 先在锁外读控制器是否上电：上电状态由 Dp->Lock 保护，而下面的判定要持 Disp->Lock（锁序是先 Disp->Lock
  // 后 Dp->Lock），两把锁不能嵌套。
  ExAcquireFastMutex(&Disp->DpTgt.Dp.Lock);
  Powered = Disp->DpTgt.Dp.Powered;
  ExReleaseFastMutex(&Disp->DpTgt.Dp.Lock);

  RkgLockAcquire(&Disp->Lock);
  HdrOn = ((Disp->Tgt[RKG_DISP_TGT_DP].SetTimingValid != 0u) &&
           (RkgDpCalcCsHdr(Disp->Tgt[RKG_DISP_TGT_DP].SetTimingColorSpace) != 0u) &&
           (Disp->DpTgt.DpAppliedValid != 0u)) ? 1u : 0u;
  // 目标 2 不再是 HDR（色彩空间回到 0，或没点亮）：组 2 还开着就停掉。点亮那一步按记录停过一次，这里兜住判定与写
  // 错身的情形（本函数算完 HdrOn 之后、写组 2 之前换了一次模式）。序号一并清返回 0，下一次点亮按记录重写。
  if (HdrOn == 0u) {
    uint32_t WasOn = (Disp->DpTgt.Dp.HdrSdpOn != FALSE) ? 1u : 0u;

    Disp->Output.DpHdr.Seq = 0u;
    Disp->Output.DpHdr.Attempt = 0u;
    RkgLockRelease(&Disp->Lock);
    if (WasOn != 0u) {
      RkgDpHdrSdpOff(&Disp->DpTgt.Dp);
    }
    return;
  }
  Feed = Disp->Tgt[RKG_DISP_TGT_DP].Feed;
  RtlZeroMemory(&Meta, sizeof(Meta));
  if (!RkgDispHdmiQpHdrMetaRead(Disp, Feed, &Meta, &Pending)) {
    RkgLockRelease(&Disp->Lock);             // 写侧正在改这一槽：这一拍不发，下一拍再读
    return;
  }
  if (RkgDispHdmiQpDrmTickWant(HdrOn, Pending, (uint32_t)Disp->Output.DpHdr.Seq, (uint32_t)Disp->Output.DpHdr.Attempt) == 0u) {
    RkgLockRelease(&Disp->Lock);
    return;
  }
  // 控制器没上电：一笔不写（RkgDpSdpWrite 会每拍写一行 E），不记"已试"，下一拍按同一个序号重试。
  if (!Powered) {
    RkgLockRelease(&Disp->Lock);
    (VOID)InterlockedIncrement(&mDpHdrDeferSkips);
    if (RkgDispHdmiQpDrmDeferLog(Pending, mDpHdrDeferSeq) != 0u) {
      GpuLog('W', RKG_DPTGT_LOG " target 2 hdr static metadata sdp guard: the controller is not powered; the pending "
             "metadata seq %lu is retried every tick until it is powered (this seq is logged once, later skips are "
             "counted)", (ULONG)Pending);
      GpuLogPersist();
      mDpHdrDeferSeq = Pending;
    }
    return;
  }
  Prev = (uint32_t)Disp->Output.DpHdr.Attempt;
  Disp->Output.DpHdr.Attempt = Pending;             // 写之前记下：写失败时同一个序号不再每拍重试
  Seq = Pending;
  RkgLockRelease(&Disp->Lock);
  RkgDispHdmiQpDrmFrame(&Meta, Frame);
  Status = RkgDpHdrSdpSet(&Disp->DpTgt.Dp, Frame);
  RkgLockAcquire(&Disp->Lock);
  if (NT_SUCCESS(Status)) {
    Disp->Output.DpHdr.Seq = Seq;
  } else if (Status == STATUS_DEVICE_NOT_READY) {
    // 读与写之间控制器下电：硬件一笔没写，把"已试"改回这一次之前的序号，下一拍重试。
    if ((uint32_t)Disp->Output.DpHdr.Attempt == Seq) {
      Disp->Output.DpHdr.Attempt = Prev;
    }
  }
  RkgLockRelease(&Disp->Lock);
  if (NT_SUCCESS(Status)) {
    Skips = (ULONG)InterlockedExchange(&mDpHdrDeferSkips, 0);
    if (Skips != 0u) {
      GpuLog('I', RKG_DPTGT_LOG " target 2 hdr static metadata sdp: metadata seq %lu written after %lu power-off "
             "skip(s)", (ULONG)Seq, Skips);
      GpuLogPersist();
      mDpHdrDeferSeq = 0u;
    }
  } else if (Status == STATUS_DEVICE_NOT_READY) {
    (VOID)InterlockedIncrement(&mDpHdrDeferSkips);
    if (RkgDispHdmiQpDrmDeferLog(Seq, mDpHdrDeferSeq) != 0u) {
      GpuLog('W', RKG_DPTGT_LOG " target 2 hdr static metadata sdp guard: the controller went off between the read and "
             "the write; the pending metadata seq %lu is retried every tick (this seq is logged once, later skips are "
             "counted)", (ULONG)Seq);
      GpuLogPersist();
      mDpHdrDeferSeq = Seq;
    }
  } else {
    GpuLog('W', RKG_DPTGT_LOG " target 2 hdr static metadata sdp: the pending metadata seq %lu was not written (status "
           "0x%08lx); the same seq is not retried every tick", (ULONG)Seq, (ULONG)Status);
  }
}

static NTSTATUS
RkgDispDpSetModeLocked (_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_EDID_MODE *Mode, _In_ ULONG64 ScanPa)
{
  RKG_DP_TIMING       Timing;
  RKG_DISP_DPSET_FAIL Fail;
  NTSTATUS            Status = STATUS_SUCCESS;
  ULONG               Step = RKG_DISP_DPSET_STEP_STREAM;
  uint32_t            VpStep = RKG_DISP_DPSET_STEP_NONE;
  uint32_t            Enc = RKG_DISP_WIRE_RGB;
  uint32_t            Bits = 8u;
  uint32_t            Csc = RKG_DISP_CSC_BT709L;
  uint32_t            Cs = RKG_DP_CS_SDR;
  uint32_t            DclkHz = 0u;
  uint32_t            CoreLog = 0u;
  uint32_t            OutLog = 0u;
  ULONG               IfEn = 0;
  ULONG               VpCtrl = 0;
  ULONG               PllLock = 0;
  ULONG               WasConnected = 0;
  PCSTR               Why = NULL;
  BOOLEAN             StreamWasOn;
  BOOLEAN             WasApplied;
  RKG_DISP_P1_CHECK   P1;
  char                P1Event[40];

  if (Disp == NULL || Mode == NULL || Mode->ClockKhz == 0u || Mode->HDisplay == 0u || Mode->VDisplay == 0u) {
    GpuLog('E', RKG_DPTGT_LOG " target 2 mode change rejected: display %s, mode %s, clock %lu khz, %lux%lu (need a "
           "display context, a mode, a pixel clock and a non-empty active area); nothing written",
           (Disp != NULL) ? "set" : "missing", (Mode != NULL) ? "set" : "missing",
           (Mode != NULL) ? (ULONG)Mode->ClockKhz : 0ul, (Mode != NULL) ? (ULONG)Mode->HDisplay : 0ul,
           (Mode != NULL) ? (ULONG)Mode->VDisplay : 0ul);
    return STATUS_INVALID_PARAMETER;
  }

  // 第二个口的关键状态：第 1 步之前读一次，成功与失败的两条出口各写一行 `port 1 check (set mode <宽>x<高>)`
  // （格式见 docs/usbc-dp/output/target/reference.md 的"日志行"一节）。
  (VOID)RtlStringCbPrintfA(P1Event, sizeof(P1Event), "set mode %lux%lu", (ULONG)Mode->HDisplay,
                           (ULONG)Mode->VDisplay);
  RkgDispDpP1Snap(Disp, &P1);

  // 1. 先停视频端口：VP0 进待机、清 DP0 的使能位；视频流已开时再关输出。与断开路径同一顺序（controller/design.md
  //    的"先停视频端口，再关输出"）。VP0 此前在出时序时等待机生效的回执（帧结束才生效），第一次点亮不必等：
  //    没有帧就没有回执，只会等满预算。
  StreamWasOn = (Disp->DpTgt.Dp.StreamOn != FALSE) ? TRUE : FALSE;
  WasApplied = (Disp->DpTgt.DpAppliedValid != FALSE) ? TRUE : FALSE;
  // 本次的线路格式与记录：系统选中的编码、位深与输出色彩空间（旧入口是 RGB 8 位、SDR）在放锁之后由下面几步共用。
  // 记录先写，失败时按第 7 步与 DpAppliedValid 一起清 0。
  RkgLockAcquire(&Disp->Lock);
  RkgDispDpWireOf(Disp, &Enc, &Bits, &Csc, &Cs);
  Disp->Output.DpWire.Valid = 1;
  Disp->Output.DpWire.Encoding = Enc;
  Disp->Output.DpWire.Bits = Bits;
  Disp->Output.DpWire.ColorSpace = Cs;
  RkgLockRelease(&Disp->Lock);
  // 关窗排在待机之前：这次点亮可能没有扫描地址（系统先提交模式、后送地址），那一支对 CLUSTER0 一笔不写，
  // 窗口要保持关着等第一笔翻页；不关时上一次翻页的表会随点亮提交落回生效值，按旧地址扫已撤下的缓冲。
  // 换模式期间的翻页重写整张表（地址是系统在扫的缓冲），关窗不妨碍它们。
  RkgDispDpFlipGateCloseAndDrain(Disp);
  (VOID)RkgDispDpDeskClose(Disp, "mode change");
  RkgDispDpStandby(Disp, WasApplied);
  RkgDispDpIfOff(Disp);
  if (StreamWasOn) {
    RkgDpOutputOff(&Disp->DpTgt.Dp, FALSE);
  }

  // 1b. CLUSTER0 要从第二个口搬给 VP0：点亮写的是这个窗口，归属还归第二个口时写进去的桌面会落到它的槽里，所以搬口排在
  //     点亮之前、CLUSTER0 一笔窗口写入之前。搬口自己按次序关掉第二个口放在 CLUSTER0 上的叠加窗口、写两个共享寄存器、
  //     排层序，两笔读回都等于目标值才算搬成；搬不过去时不点亮，交给下面的失败收尾（CLUSTER0 的窗口这时一笔都没写）。
  //     锁序 DpOpLock → Disp->Lock：本函数由 RkgDispDpSetMode 与 D0 恢复在目标 2 的操作锁里调用，这里只加第二把锁。
  {
    BOOLEAN Moved;
    ULONG   ClPort;
    ULONG   ClLayer;

    RkgLockAcquire(&Disp->Lock);
    Moved = RkgDispCluster0Move(Disp, TRUE, "target 2 mode set");
    ClPort = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
    ClLayer = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
    RkgLockRelease(&Disp->Lock);
    if (!Moved) {
      Step = RKG_DISP_DPSET_STEP_CL0;
      Status = STATUS_UNSUCCESSFUL;
      Why = "cluster0 did not move from the second port to vp0";
      GpuLog('W', RKG_DPTGT_LOG " target 2: cluster0 could not be moved from the second port to vp0, so target 2 is not "
             "lit: no cluster0 window is written, ovl_port_sel reads 0x%08lx and ovl_layer_sel reads 0x%08lx (the reason "
             "of the move is the line above; the mode change failure below closes what this step opened)",
             ClPort, ClLayer);
      goto Fail;
    }
  }

  // 2. 时钟：先按编码算 dclk 与两个分频（4:2:0 的 dclk 是像素时钟的一半），再按 dclk 设 V0PLL 与 dclk_vop0。
  Step = RKG_DISP_DPSET_STEP_CLOCK;
  if (RkgDispCalcDpDclk((uint32_t)Mode->ClockKhz, Enc, &DclkHz, &CoreLog, &OutLog) == 0u) {
    Status = STATUS_INVALID_PARAMETER;
    Why = "the pixel clock cannot be divided for this encoding";
    GpuLog('E', RKG_DPTGT_LOG " target 2: %lux%lu clk %lu khz as %s cannot be clocked (no dclk at or below %lu hz whose "
           "core and out dividers are powers of two); nothing written", (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay,
           (ULONG)Mode->ClockKhz, RkgDispCalcYuvName(Enc), (ULONG)RKG_DISP_V0PLL_DCLK_MAX_HZ);
    goto Fail;
  }
  Status = RkgDispDpSetClock(Disp, DclkHz);
  if (!NT_SUCCESS(Status)) {
    Why = "the pixel clock was not set";
    goto Fail;
  }

  // 3～5. VP0 的时序与接口位、CLUSTER0 的窗口、提交与等提交位。
  Step = RKG_DISP_DPSET_STEP_VP;
  if (!RkgDispDpLightUp(Disp, Mode, ScanPa, Enc, Bits, Csc, CoreLog, OutLog, &VpStep, &Why)) {
    if (VpStep != RKG_DISP_DPSET_STEP_NONE) {
      Step = VpStep;
    }
    Status = STATUS_UNSUCCESSFUL;
    goto Fail;
  }

  // 6. 链路训练与视频流。第 1 步关过输出（换模式、或上一次提交把目标 2 摘出拓扑）时组合 PHY 已下电、控制器已
  //    复位，训练之前按"接上"的次序重新检测：上电 PHY、读回能力。只要 PHY 不在了就重做，不看视频流开没开。
  Step = RKG_DISP_DPSET_STEP_TRAIN;
  if (StreamWasOn || Disp->DpTgt.Dp.PhyOn == FALSE) {
    Status = RkgDpDetect(&Disp->DpTgt.Dp, Disp->DpTgt.Dp.MaxLanes);
    if (!NT_SUCCESS(Status)) {
      Why = "the controller was not detected again after the output off";
      goto Fail;
    }
  }
  // 线路格式：按第 1 步记下的编码、位深与输出色彩空间传（旧入口是 RGB 8 位）。4:2:0 与 HDR 且对端支持 VSC 色度扩展时
  // 发 VSC SDP，HDR 的色度取 BT.2020（RkgDispDpTimingFormat）。
  RkgDispCalcDpTimingFromMode(Mode, &Timing);
  RkgDpCalcTimingFormatDefault(&Timing);
  Timing.Encoding = Enc;
  Timing.Bpc = Bits;
  RkgDispDpTimingFormat(Disp, &Timing, Cs);
  Status = RkgDpLinkTrain(&Disp->DpTgt.Dp, (ULONG)Mode->ClockKhz, (ULONG)Timing.Encoding, (ULONG)Timing.Bpc);
  if (!NT_SUCCESS(Status)) {
    Why = "link training failed";
    goto Fail;
  }
  Status = RkgDpVideoEnable(&Disp->DpTgt.Dp, &Timing);
  if (!NT_SUCCESS(Status)) {
    Why = "the video stream was not enabled";
    goto Fail;
  }
  // 开流之后的组 2：HDR 时写 HDR 静态元数据 SDP（该源待写槽的元数据，没有时缺省帧），不是 HDR 时停组 2。
  RkgDispDpHdrSdpApply(Disp, Cs);
  // 开流之后的音频配置：控制器软复位清掉了音频配置与 SDP 寄存器组，这里按固定格式重写。写完（成功或失败）发一次
  // 口 2 的状态：Flags bit2 取刚记下的 Tgt[2].AudioOn，音频端点据此报已连接并播放。通知在工作项里发。
  RkgDispDpAudioOpen(Disp);
  RkgDispAudioStatusSync(Disp, RKG_DISP_TGT_DP);

  RkgLockAcquire(&Disp->Lock);
  Disp->DpTgt.DpApplied = *Mode;
  Disp->DpTgt.DpAppliedValid = 1;
  RkgLockRelease(&Disp->Lock);
  RkgDispDpFlipGateOpen(Disp);                       // DpAppliedValid 已发布：DIRQL 翻页可以进写寄存器段
  RkgDispDpStatsSync(Disp);
  GpuLog('I', RKG_DPTGT_LOG " target 2 mode set: %lux%lu clk %lu khz as %s %lu bit on vp0 (dclk %lu khz, core div log2 "
         "%lu, out div log2 %lu, cluster0 at 0x%016llx), link %lu x %lu, video on (vsc %lu, colorimetry %lu, hdr %s)",
         (ULONG)Mode->HDisplay, (ULONG)Mode->VDisplay, (ULONG)Mode->ClockKhz, RkgDispCalcYuvName(Enc), (ULONG)Bits,
         (ULONG)DclkHz, (ULONG)CoreLog, (ULONG)OutLog, (ULONGLONG)ScanPa, Disp->DpTgt.Dp.Lanes, Disp->DpTgt.Dp.Rate,
         (ULONG)Timing.Vsc, (ULONG)Timing.Colorimetry,
         (RkgDpCalcCsHdr(Cs) != 0u) ? "on (bt.2020)" : "off");
  RkgDispDpP1Check(Disp, P1Event, &P1);
  return STATUS_SUCCESS;

Fail:
  // 7. 收尾：先停 VP0、清 DP0 的接口位，再把 DP 输出与控制器关掉（含组合 PHY 下电、清 PhyOn），连接态清 0
  // 并报告断开。系统随后按一次新的连接与提交重新点亮；不能留下"已连接、没有视频流"的状态。
  // 关窗排在待机之前（与断开处置同一顺序）；先清 DpAppliedValid，之后的翻页不再重写 CLUSTER0 的表。
  RkgLockAcquire(&Disp->Lock);
  Disp->DpTgt.DpAppliedValid = 0;
  RkgLockRelease(&Disp->Lock);
  RkgDispDpFlipGateCloseAndDrain(Disp);
  (VOID)RkgDispDpDeskClose(Disp, "mode change failure");
  RkgDispDpStandby(Disp, FALSE);
  RkgDispDpIfOff(Disp);
  RkgDpOutputOff(&Disp->DpTgt.Dp, FALSE);
  RkgDpPowerOff(&Disp->DpTgt.Dp);
  if (Disp->Vop2 != NULL) {
    IfEn = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
    VpCtrl = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_VP_DSP_CTRL(RKG_DISP_VP0));
  }
  if (Disp->Cru != NULL && Disp->CruLen >= RKG_DISP_CRU_V0PLL_LOCK_OFF + 4u) {
    PllLock = RkgDispDpCruRead(Disp, RKG_DISP_CRU_V0PLL_LOCK_OFF);
  }
  RtlZeroMemory(&Fail, sizeof(Fail));
  RkgDispCalcDpSetFailure(Step, &Fail);
  RkgLockAcquire(&Disp->Lock);
  WasConnected = Disp->Tgt[RKG_DISP_TGT_DP].Connected;
  Disp->Tgt[RKG_DISP_TGT_DP].Connected = Fail.Connected;
  Disp->DpTgt.DpAppliedValid = 0;
  Disp->Output.DpWire.Valid = 0;                    // VP0 回到待机、DP0 的接口位已清：线路记录与 DpAppliedValid 一起作废
  RkgLockRelease(&Disp->Lock);
  // 阶段号 = 换模式的基础码加失败的步号；读数取那一步最相关的一笔（第 2 步是锁定位，其余是 DSP_IF_EN 的读回）。
  RkgDispDpFail(Disp, RKG_DISP_DPFAIL_MODE_SET + Step,
                (Step == RKG_DISP_DPSET_STEP_CLOCK) ? PllLock : IfEn);
  RkgDispDpStatsSync(Disp);
  GpuLog('E', RKG_DPTGT_LOG " target 2 mode change failed at step %lu (%s, status 0x%08lx): vp0 in standby, dsp_if_en "
         "0x%08lx, vp0 dsp_ctrl 0x%08lx, pll_con94 0x%08lx, link %lu x %lu status %02x %02x %02x %02x %02x %02x, connected "
         "%lu -> 0; the child is reported disconnected", Step, (Why != NULL) ? Why : "unknown step", (ULONG)Status, IfEn,
         VpCtrl, PllLock, Disp->DpTgt.Dp.Lanes, Disp->DpTgt.Dp.Rate, Disp->DpTgt.Dp.LinkStatus[0], Disp->DpTgt.Dp.LinkStatus[1],
         Disp->DpTgt.Dp.LinkStatus[2], Disp->DpTgt.Dp.LinkStatus[3], Disp->DpTgt.Dp.LinkStatus[4], Disp->DpTgt.Dp.LinkStatus[5], WasConnected);
  RkgDispDpP1Check(Disp, P1Event, &P1);
  if (Disp->Owner != NULL) {
    if (WasConnected != 0u && Fail.Connected == 0u) {
      RkgCpuEvPost(Disp->Owner, NULL, RKG_CPUEV_KIND_DISPLAY_CHANGE, 0u);   // 连接态清 0：通知虚拟显示器重读 0xE03
    }
    (VOID)RkgDispHpdIndicate(Disp->Owner, Disp, (ULONG)RKG_DISP_TGT_DP, 0);
  }
  RkgDispAudioStatusSync(Disp, RKG_DISP_TGT_DP); // 连接态已清 0 并报过断开：发一次口 2 的状态，Flags 归 0
  return Status;
}

// 换模式公开入口：CommitVidPn 调这里。锁内版本供 D0 电源恢复调用，避免递归取 KMUTEX。
NTSTATUS
RkgDispDpSetMode (_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_EDID_MODE *Mode, _In_ ULONG64 ScanPa)
{
  NTSTATUS status;

  if (Disp == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgLockAcquire(&Disp->DpTgt.Dp.OpLock);
  status = RkgDispDpSetModeLocked(Disp, Mode, ScanPa);
  RkgLockRelease(&Disp->DpTgt.Dp.OpLock);
  return status;
}

// =====================================================================================================================
// DPA-OUT-TGT-SET：目标 2 的子设备电源请求与停止设备的关输出
// =====================================================================================================================
// 子设备电源的两个方向与两个 HDMI 口同一套判定之外，目标 2 多一层：断开处置已经把输出与控制器全关掉，重新点亮要
// 先检测链路。D3 只停视频流与链路、把 VP0 放进待机，控制器保持上电（PD_VO0 与 VO0 的时钟不关，组合 PHY 还要写
// VO0 GRF），连接态保留：显示器没有拔，系统不该看到一次断开。
//
// D0 按仍生效的同一份模式整次重做换模式点亮：VP0 时序、DSP_IF_EN 的 DP0 位、CLUSTER0 窗口、链路训练与视频流。
// 扫描地址只取系统仍记着扫描、能命中目标 2 表面描述且光圈首页/末页仍有效的地址；取不到或核对失败时点亮背景、
// CLUSTER0 保持关，绝不把已失效的 IOVA 写进扫描寄存器。与"接上"处置同一口径：不回落、不猜模式。
//
// 两者都在 PASSIVE、不持 Disp->Lock 做 AUX 与训练，只在读连接态、写 DpAppliedValid 与记失败时短暂持锁。

VOID
RkgDispDpPowerRequestLocked (_Inout_ PGPU_DEVICE Dev, _In_ ULONG On, _In_ PCSTR Who)
{
  PRKG_DISP           Disp;
  RKG_DISP_EDID_MODE  Mode;
  RKG_DP_TIMING       Timing;
  NTSTATUS            Status;
  ULONG               IfEn = 0;
  ULONG               Connected;
  ULONG               ChildPowerState;
  ULONG               TimingActive;
  ULONG               PwrDecide = RKG_DISP_PWR_ENSURE_SKIP;
  uint32_t            Enc = RKG_DISP_WIRE_RGB;
  uint32_t            Bits = 8u;
  uint32_t            Csc = RKG_DISP_CSC_BT709L;
  uint32_t            Cs = RKG_DP_CS_SDR;
  BOOLEAN             HadOutput;

  if (Dev == NULL || (Disp = Dev->Disp) == NULL || Who == NULL) {
    return;
  }
  RkgLockAssertHeld(&Disp->DpTgt.Dp.OpLock);
  if (On == 0u) {
    // 关：与断开处置同一顺序——先停视频端口（VP0 待机、清 DP0 的使能位），再关视频流与链路。控制器不下电：D0
    // 回来时要接着用它，链路的重新检测由下面 D0 一支做。目标 2 本来就没有输出时一笔不写，只记录。
    HadOutput = ((Disp->DpTgt.Dp.StreamOn != FALSE) || (Disp->DpTgt.DpAppliedValid != 0)) ? TRUE : FALSE;
    if (!HadOutput) {
      GpuLog('I', RKG_DPTGT_LOG " target 2 power: %s: no output on this target, nothing written (video stream %s, "
             "applied mode %s)", Who, (Disp->DpTgt.Dp.StreamOn != FALSE) ? "on" : "off",
             (Disp->DpTgt.DpAppliedValid != 0) ? "recorded" : "none");
      return;
    }
    // 先清 DpAppliedValid：之后的翻页不再重写 CLUSTER0 的表。关窗排在待机之前（与断开处置同一顺序）。
    RkgLockAcquire(&Disp->Lock);
    Disp->DpTgt.DpAppliedValid = 0;
    RkgLockRelease(&Disp->Lock);
    RkgDispDpFlipGateCloseAndDrain(Disp);
    (VOID)RkgDispDpDeskClose(Disp, Who);
    RkgDispDpStandby(Disp, FALSE);
    RkgDispDpIfOff(Disp);
    RkgDpOutputOff(&Disp->DpTgt.Dp, FALSE);
    if (Disp->Vop2 != NULL) {
      IfEn = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
    }
    RkgLockAcquire(&Disp->Lock);
    Disp->DpTgt.DpAppliedValid = 0;
    Disp->Output.DpWire.Valid = 0;                  // VP0 已进待机、输出已关：线路记录与 DpAppliedValid 一起作废
    Disp->Tgt[RKG_DISP_TGT_DP].AudioOn = 0;  // RkgDpOutputOff 的软复位已清掉音频配置与 SDP
    RkgLockRelease(&Disp->Lock);
    GpuLog('I', RKG_DPTGT_LOG " target 2 power: %s: video stream off, vp0 in standby, dsp_if_en 0x%08lx (%s), "
           "the controller keeps its power and the child stays connected", Who, IfEn,
           ((IfEn & RKG_DISP_VOP2_DSP_IF_EN_DP0_EN) == 0u) ? "dp0 enable cleared" : "dp0 enable still set");
    // 音频包随视频流停了：Tgt[2].AudioOn 已清 0，发一次口 2 的状态让音频端点跟着报未播放（显示器仍接着，Flags 的
    // bit0 与 bit1 不变）。通知在工作项里发，本函数此时不持 Disp->Lock。
    RkgDispAudioStatusSync(Disp, RKG_DISP_TGT_DP);
    // D3 关停完成：目标 2 不再需要硬件，两个口与目标 2 都关时配对显示组件的引用（PASSIVE、此时不持 Disp->Lock）
    RkgDispPwrRelease(Dev, "dp target off");
    return;
  }

  // 开：目标 2 仍连接且记着上一次的模式时才动硬件。没有连接态或没有模式时只写一行：接上处置会把模式表与连接态
  // 建好，那之后系统的提交自己点亮。
  RkgLockAcquire(&Disp->Lock);
  Connected = Disp->Tgt[RKG_DISP_TGT_DP].Connected;
  ChildPowerState = Disp->Tgt[RKG_DISP_TGT_DP].PowerState;
  TimingActive = Disp->Mon.PowerTimingActive[RKG_DISP_TGT_DP];
  Mode = Disp->DpTgt.DpApplied;
  // 恢复用的线路格式与换模式同一口径：取目标 2 记录里的编码、位深与输出色彩空间（旧入口是 RGB 8 位）；开流成功
  // 之后再把这一份写回线路记录。
  RkgDispDpWireOf(Disp, &Enc, &Bits, &Csc, &Cs);
  RkgLockRelease(&Disp->Lock);
  if (RkgDispCalcDpPowerRestoreAllowed(Connected, Mode.ClockKhz, ChildPowerState, TimingActive) == 0u) {
    GpuLog('I', RKG_DPTGT_LOG " target 2 power: %s: no output to restore (connected %lu, applied mode %s, child power "
           "state %lu, timing active %lu): the next active d0 power request or commit lights the target", Who, Connected,
           (Mode.ClockKhz != 0u) ? "recorded" : "none", ChildPowerState, TimingActive);
    return;
  }
  // 日志里的 VSC 与色度按同一份线路格式先算出来；硬件训练在 RkgDispDpSetMode 里另算同一份。
  RkgDispCalcDpTimingFromMode(&Mode, &Timing);
  RkgDpCalcTimingFormatDefault(&Timing);
  Timing.Encoding = Enc;
  Timing.Bpc = Bits;
  RkgDispDpTimingFormat(Disp, &Timing, Cs);

  // 视频流本来就开着、且 VP0 的生效模式仍在时，输出已经恢复，什么都不写。DpAppliedValid 为 0 而 StreamOn 仍置位
  // 是半开状态（上一次恢复中途失败）：不能按"已恢复"返回，要按同一模式整次重做。
  if (Disp->DpTgt.Dp.StreamOn != FALSE && Disp->DpTgt.DpAppliedValid != 0) {
    GpuLog('I', RKG_DPTGT_LOG " target 2 power: %s: the video stream is already on (%lux%lu clk %lu khz), nothing "
           "written", Who, (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay, (ULONG)Mode.ClockKhz);
    return;
  }

  // 这里要写 VOP2 与 DP 控制器：与两个 HDMI 口的电源开启同一口径，先取显示组件活跃引用并等在 F0。
  // 判定值留下来：只有这一次真的新取了引用（TAKE），失败收尾才由本路径配对释放；HELD 表示引用属于仍在
  // 进行的复位、提交或另一个出帧口，不能在这里提前放掉。
  PwrDecide = RkgDispPwrEnsureCtx(Dev, "dp target power on", RKG_DISP_PWR_CTX_NORMAL);

  // D0 恢复不是只重开视频流：D3 已把关窗、VP0 待机、DP0 接口位与链路依次拆掉，这里按仍生效的同一模式整次重做
  // RkgDispDpSetMode（时钟、VP0 时序、DSP_IF_EN 的 DP0 位、CLUSTER0 窗口、提交、训练与开流）。扫描地址只取为目标 2 提供画面
  // 的源在本次提交里记下的地址，并且要先过三道门：复位关窗标记不许用复位前的旧地址；目标 2 的表面描述必须按同一
  // 地址命中（否则布局无从核对，不能把 AFBC 面按线性扫）；光圈首页/末页不能已撤成哑页。任一道不满足时仍恢复时序、
  // 链路与背景，但不把地址交给点亮，CLUSTER0 保持关，等下一笔翻页写整张表。
  {
    RKG_DISP_DESKEN_PLAN EnPlan;
    PRKG_DISP_SOURCE     Src;
    ULONG64              RecPa = 0;
    ULONG64              LitPaU = 0;
    uint64_t             LitPa = 0;
    uint32_t             TdrWas;
    uint32_t             Clear;
    uint32_t             Layout = 0;
    uint32_t             Format = 0;
    uint32_t             BufW = 0;
    uint32_t             BufH = 0;
    uint32_t             Pitch = 0;
    ULONG                Feed;
    PCSTR                ScanWhy = "no source feeds target 2 in this commit";

    TdrWas = RkgDispDeskEnTake(Disp, RKG_DISP_TGT_DP, RKG_DISP_DESKEN_REPLAY, &EnPlan);
    Feed = Disp->Tgt[RKG_DISP_TGT_DP].Feed;
    if (Feed < RKG_DISP_SRC_COUNT) {
      Src = &Disp->Src[Feed];
      if ((Src->TargetMask & RKG_DISP_TGT_BIT_DP) != 0) {
        // 不按提交号筛：显示器电源的 Active 翻转本身也是一次提交，最后一笔翻页多半属于上一次提交；模式没变时
        // 它仍是系统承认正在扫的主表面。是否真的可扫由下面的表面描述、复位标记与光圈页三道门禁判定。
        RecPa = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Src->ScanPa, 0, 0);
        ScanWhy = (RecPa != 0u) ? NULL : "no scan address recorded as scanned";
      } else {
        ScanWhy = "target 2 is not in the source target mask";
      }
    }
    Clear = RkgDispCalcDpLitPa(TdrWas, EnPlan.En, RecPa, &LitPaU);
    LitPa = LitPaU;
    if (LitPa != 0u && RkgDispFlipDpSurface(LitPa, &Layout, &Format, &BufW, &BufH, &Pitch) == 0u) {
      LitPa = 0;
      ScanWhy = "no target 2 surface description matches the recorded scan address";
    }
    if (LitPa != 0u) {
      uint64_t Span = RkgDispCalcFlipSpanLayout(BufW, BufH, Pitch, Layout);
      uint32_t ScanRej = (Span != 0u) ? RkgVopMmuScanCheck(LitPa, Span) : RKG_VOPMMU_SCAN_RANGE;

      if (ScanRej != RKG_VOPMMU_SCAN_OK) {
        GpuLog('W', RKG_DPTGT_LOG " target 2 power: %s: recorded scan address 0x%016llx is not usable (span %llu, "
               "scan check %lu); cluster0 stays closed until the next flip", Who, (ULONGLONG)LitPa,
               (ULONGLONG)Span, (ULONG)ScanRej);
        LitPa = 0;
        ScanWhy = "the recorded scan address failed the aperture scan check";
      }
    }
    if (LitPa == 0u && ScanWhy != NULL) {
      GpuLog('I', RKG_DPTGT_LOG " target 2 power: %s: vp0 is restored without a scan address (%s); cluster0 stays "
             "closed until the next flip", Who, ScanWhy);
    }
    GpuLog('I', RKG_DPTGT_LOG " target 2 power: %s: restoring vp0, dsp_if_en dp0, cluster0 and the dp stream at "
           "%lux%lu clk %lu khz, scan address 0x%016llx", Who, (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay,
           (ULONG)Mode.ClockKhz, (ULONGLONG)LitPa);
    Status = RkgDispDpSetModeLocked(Disp, &Mode, LitPa);
    if (NT_SUCCESS(Status) && Clear != 0u) {
      RkgDispDeskEnDone(Disp, RKG_DISP_TGT_DP, &EnPlan, TdrWas);
      GpuLog('I', RKG_DPTGT_LOG " target 2 desktop window %lu (cluster0) after the tdr reset: %s by the d0 power "
             "restore (%s, pa %016llx, source visible)", (ULONG)RKG_DISP_WIN_CLUSTER0,
             RkgDispCalcDeskEnName(EnPlan.En), RkgDispCalcDeskEnPathName(RKG_DISP_DESKEN_REPLAY), (ULONGLONG)LitPa);
    }
  }
  // 音频状态不论成败都发一次：D3 已把 Tgt[2].AudioOn 清 0，D0 打开时按结果改写，口 2 的状态跟着这次电源请求走。
  RkgDispAudioStatusSync(Disp, RKG_DISP_TGT_DP);
  RkgDispDpStatsSync(Disp);
  if (!NT_SUCCESS(Status)) {
    // RkgDispDpSetMode 的失败收尾与换模式同一条：VP0 待机、清接口位、关输出与 PHY、控制器下电，并按同样的口径上报断开。
    GpuLog('E', RKG_DPTGT_LOG " target 2 power: %s: %lux%lu clk %lu khz was not brought back (status 0x%08lx; powered "
           "%d, phy %d, trained %d, aux_status 0x%08lx): the link and power cleanup follows the mode-set failure path",
           Who, (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay, (ULONG)Mode.ClockKhz, (ULONG)Status, Disp->DpTgt.Dp.Powered ? 1 : 0,
           Disp->DpTgt.Dp.PhyOn ? 1 : 0, Disp->DpTgt.Dp.Trained ? 1 : 0, Disp->DpTgt.Dp.AuxLastStatus);
    // 恢复已经失败并按断开收尾：这次点亮新取的显示组件引用不能留在半开状态里。两个口仍需要硬件时
    // RkgDispPwrRelease 自己判定不放；DP-only 的失败恢复在这里配对，组件才能回到可进 F1 的状态。
    if (PwrDecide == RKG_DISP_PWR_ENSURE_TAKE) {
      RkgDispPwrRelease(Dev, "dp target d0 restore failed");
    }
    return;
  }
  GpuLog('I', RKG_DPTGT_LOG " target 2 power: %s: link retrained (%lu x %lu) and the video stream is back on at %lux%lu "
         "clk %lu khz as %s %lu bit (vsc %lu, colorimetry %lu, hdr %s); vp0, dsp_if_en and the recorded window are restored", Who,
         Disp->DpTgt.Dp.Lanes, Disp->DpTgt.Dp.Rate, (ULONG)Mode.HDisplay, (ULONG)Mode.VDisplay, (ULONG)Mode.ClockKhz,
         RkgDispCalcYuvName(Enc), (ULONG)Bits, (ULONG)Timing.Vsc, (ULONG)Timing.Colorimetry,
         (RkgDpCalcCsHdr(Cs) != 0u) ? "on (bt.2020)" : "off");
}

// 目标 2 关输出并下电（停止设备、适配器离开 D0）：VP0 待机、清 DSP_IF_EN 的 DP0 位、关视频流与链路、控制器下电。
// 四个状态（视频流、生效模式、控制器 Powered、组合 PHY PhyOn）都为 0 时一笔不写；connect/detect 后从未点亮的
// Powered/PhyOn 半开状态也要收口。顺序与断开处置相同：先停视频端口再关 DP 输出；不给显示器写 DPCD D3——停止设备与
// 断电途中不发 AUX。PASSIVE，调用方不持 Disp->Lock，各步都可重复调。停止设备时热插拔线程已经退出，没有别的写入方；
// 适配器离开 D0 时线程仍在跑，它的断开处置与链路守护可能和这几步重叠：VOP2 的写经 CFG_DONE 的中断同步串行，控制器
// 的上电与下电经 Dp->Lock 串行，重叠只多出一次失败的 AUX 读或一次重复的关输出，输出保持关闭。
static BOOLEAN
RkgDispDpOutputStopLocked (_Inout_ PRKG_DISP Disp, _In_ PCSTR Why)
{
  RKG_DISP_P1_CHECK P1;
  ULONG   IfEn = 0;
  BOOLEAN WasOn;

  if (Disp == NULL) {
    return FALSE;
  }
  // 一次读四个记录：视频流开着、上一次换模式已生效、控制器已上电或组合 PHY 已上电。connect/detect 可能停在
  // 后两种半开状态而从未点亮；它们也要走同一份 OutputOff/PowerOff，否则适配器 D3 会漏关 PHY 与控制器。
  WasOn = ((Disp->DpTgt.Dp.StreamOn != FALSE) || (Disp->DpTgt.DpAppliedValid != 0) || (Disp->DpTgt.Dp.Powered != FALSE) ||
           (Disp->DpTgt.Dp.PhyOn != FALSE)) ? TRUE : FALSE;
  if (!WasOn) {
    return FALSE;
  }
  // 先清 DpAppliedValid：之后的翻页不再重写 CLUSTER0 的表。关窗排在待机之前（与断开处置同一顺序）。
  RkgLockAcquire(&Disp->Lock);
  Disp->DpTgt.DpAppliedValid = 0;
  RkgLockRelease(&Disp->Lock);
  RkgDispDpFlipGateCloseAndDrain(Disp);
  RkgDispDpP1Snap(Disp, &P1);
  (VOID)RkgDispDpDeskClose(Disp, Why);
  RkgDispDpStandby(Disp, FALSE);
  RkgDispDpIfOff(Disp);
  RkgDpOutputOff(&Disp->DpTgt.Dp, FALSE);
  RkgDpPowerOff(&Disp->DpTgt.Dp);
  RkgDispDpP1Check(Disp, "output off", &P1);
  if (Disp->Vop2 != NULL) {
    IfEn = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
  }
  RkgLockAcquire(&Disp->Lock);
  Disp->DpTgt.DpAppliedValid = 0;
  Disp->Output.DpWire.Valid = 0;                    // 同上：VP0 与 DP0 都已关掉（上面已清，这里再清一次）
  Disp->Tgt[RKG_DISP_TGT_DP].AudioOn = 0;    // 同上：音频配置与 SDP 已随软复位清掉
  RkgLockRelease(&Disp->Lock);
  GpuLog('I', RKG_DPTGT_LOG " target 2 output stopped for %s: vp0 in standby, dsp_if_en 0x%08lx (%s), video stream off, "
         "controller powered off", (Why != NULL) ? Why : "power down", IfEn,
         ((IfEn & RKG_DISP_VOP2_DSP_IF_EN_DP0_EN) == 0u) ? "dp0 enable cleared" : "dp0 enable still set");
  // 音频包随输出一起停了：Tgt[2].AudioOn 已清 0，发一次口 2 的状态。停止设备的路径在这一步之前已经停了状态通知
  // （RkgDispAudioShutdown 先发末条 Flags 0），这里只更新本模块的快照；适配器离开 D0 时通知仍然发出。
  RkgDispAudioStatusSync(Disp, RKG_DISP_TGT_DP);
  return TRUE;
}



// 子设备电源公开入口：整次 D3 拆除或 D0 恢复都在目标 2 慢操作锁里，内部调锁内换模式。
VOID
RkgDispDpPowerRequest (_Inout_ PGPU_DEVICE Dev, _In_ ULONG On, _In_ PCSTR Who)
{
  if (Dev == NULL || Dev->Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Dev->Disp->DpTgt.Dp.OpLock);
  RkgDispDpPowerRequestLocked(Dev, On, Who);
  RkgLockRelease(&Dev->Disp->DpTgt.Dp.OpLock);
}

// 停止设备/适配器离开 D0 的公开入口。
BOOLEAN
RkgDispDpOutputStop (_Inout_ PRKG_DISP Disp, _In_ PCSTR Why)
{
  BOOLEAN result;

  if (Disp == NULL) {
    return FALSE;
  }
  RkgLockAcquire(&Disp->DpTgt.Dp.OpLock);
  result = RkgDispDpOutputStopLocked(Disp, Why);
  RkgLockRelease(&Disp->DpTgt.Dp.OpLock);
  return result;
}

// 提交把目标 2 摘出拓扑时的输出去除。与断开处置同一硬件次序，但保留连接态、不给显示器写 DPCD D3；
// 自带给目标 2 的操作锁，CommitVidPn 不再在锁外散写这几步。
VOID
RkgDispDpTopologyRemove (_Inout_ PRKG_DISP Disp, _In_ PCSTR Why)
{
  ULONG   ifEn = 0;
  BOOLEAN streamWasOn;
  BOOLEAN Back = TRUE;
  ULONG   ClPort = 0;
  ULONG   ClLayer = 0;

  if (Disp == NULL) {
    return;
  }
  RkgLockAcquire(&Disp->DpTgt.Dp.OpLock);
  streamWasOn = (Disp->DpTgt.Dp.StreamOn != FALSE) ? TRUE : FALSE;
  RkgLockAcquire(&Disp->Lock);
  Disp->DpTgt.DpAppliedValid = 0;
  RkgLockRelease(&Disp->Lock);
  RkgDispDpFlipGateCloseAndDrain(Disp);
  (VOID)RkgDispDpDeskClose(Disp, (Why != NULL) ? Why : "target 2 left the topology");
  RkgDispDpStandby(Disp, FALSE);
  RkgDispDpIfOff(Disp);
  if (streamWasOn != FALSE) {
    RkgDpOutputOff(&Disp->DpTgt.Dp, FALSE);
  }
  // 目标 2 的桌面窗口已经关净、VP0 已待机：CLUSTER0 还给第二个口作它的第二个叠加窗口，它的池回到三个平面，窗口由
  // 下一次翻页打开（搬口自己按池核对）。排在关窗与待机之后：窗口还开着时改归属会让它在两个 VP 之间被两条混合链
  // 同时选中，厂商内核明确避免。搬不回去时第二个口少一个 Cluster 叠加窗口（AFBC 应用缓冲由 dwm 合成），两笔读回
  // 写在下面那一行里，不影响本次摘拓扑的其余收尾。
  RkgLockAcquire(&Disp->Lock);
  Back = RkgDispCluster0Move(Disp, FALSE, "target 2 left the topology");
  ClPort = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_PORT_SEL);
  ClLayer = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_OVL_LAYER_SEL);
  RkgLockRelease(&Disp->Lock);
  if (!Back) {
    GpuLog('W', RKG_DPTGT_LOG " target 2: cluster0 was not given back to the second port, so the second port keeps one "
           "cluster overlay window fewer (its afbc application buffers stay composed by dwm): ovl_port_sel reads "
           "0x%08lx and ovl_layer_sel reads 0x%08lx (the reason of the move is the line above)", ClPort, ClLayer);
  }
  if (Disp->Vop2 != NULL) {
    ifEn = (ULONG)RkgDispVop2ReadReg(Disp, RKG_DISP_VOP2_DSP_IF_EN);
  }
  RkgLockAcquire(&Disp->Lock);
  Disp->DpTgt.DpAppliedValid = 0;
  Disp->Output.DpWire.Valid = 0;
  Disp->Tgt[RKG_DISP_TGT_DP].AudioOn = 0;
  RkgLockRelease(&Disp->Lock);
  GpuLog('I', RKG_DPTGT_LOG " target 2 commit: target 2 left the topology (%s); vp0 in standby, dsp_if_en 0x%08lx "
         "(%s), video stream %s -> %s; the target stays connected", (Why != NULL) ? Why : "removed", ifEn,
         ((ifEn & RKG_DISP_VOP2_DSP_IF_EN_DP0_EN) == 0u) ? "dp0 enable cleared" : "dp0 enable still set",
         (streamWasOn != FALSE) ? "on" : "off", (Disp->DpTgt.Dp.StreamOn != FALSE) ? "on" : "off");
  RkgLockRelease(&Disp->DpTgt.Dp.OpLock);
}
