// dispout_child.c：显示子设备表、连接状态、描述符与容器 ID；子设备电源请求，以及它与时序提交的 Active 位
// 共用的显示器电源请求入口。
// 文档：DSP-TOP-CHILD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：搬 archive/display/child.c 的框架，仅保留两源两目标所需的部分。
// 做法：
//   * 子设备数由 RKG_DISP.PortMask 决定：UID 0 = 第一个口（恒报），UID 1 = 第二个口（PortMask 含
//     bit1 才报），UID 2 = DP 目标（含 bit2 才报）。UID 固定等于端口号，某个口未报告时其余 UID 不重编号。
//     PortMask 在 StartDevice 建上下文时定，因此 QueryChildRelations 列出的是当前与潜在的子设备。
//   * 接口类型按 UID 给：UID 0 与 UID 1 是两个 HDMI 口，报 D3DKMDT_VOT_HDMI [SDK: shared/d3dkmdt.h]；
//     UID 2 报 D3DKMDT_VOT_DISPLAYPORT_EXTERNAL [SDK: shared/d3dkmdt.h]，三个都报 HpdAwarenessInterruptible。
//   * 容器 ID 由系统按 EDID 去重（见下）：两个口接同一台显示器时归到一台设备，驱动不另造 ID。
//   * UID 0 的连接态：Port0Hotplug = 1 时取热插拔线程去抖后的 Tgt[0].Connected，为 0 时恒连接。
//   * 两个口的描述符都取本口的 Tgt[].Edid 缓存（UID 与端口同号）。第一个口只在 FirstPortModeset != 0 时读
//     并回描述符（缓存空着时由描述符查询读一次）；开关为 0 时返回 STATUS_MONITOR_NO_DESCRIPTOR
//     （OS 用通用监视器）。
//   * 第二个口取 Tgt[1].Edid 缓存；缓存空时同样回 NO_DESCRIPTOR。
//   * 容器 ID 沿用 OS 按 EDID 生成的缺省 ID：不改 ContainerId，返回 STATUS_SUCCESS。
//   * 开关为 0 时不走本文件：ddi.c 的路由只在 Dev->Disp 非空且 GpuDisplay = 1 时进来。
#include "wddmif.h"                                  // RkgDiagCountDdi（显示 DDI 也计数）
#include "dispout.h"
#include "dispout_audio.h"                           // 容器 ID 记进上下文后发一次状态

// 子设备的简称，写进日志：UID 0 = 第一个口、1 = 第二个口（都经 HDMI）、2 = DP 目标。子设备号越界时回 "?"。
static PCSTR
RkgDispChildName (ULONG Uid)
{
  if (Uid == RKG_DISP_PORT0) {
    return "hdmi0";
  }
  if (Uid == RKG_DISP_PORT1) {
    return "hdmi1";
  }
  return (Uid == RKG_DISP_TGT_DP) ? "dp" : "?";
}

// 描述符缓冲的拷贝量：返回实际拷贝字节数；偏移越界返回 0，调用方回 NO_MORE_DESCRIPTOR_DATA。调用方持 Disp->Lock。
static ULONG
RkgDispChildCopyEdid (PRKG_DISP Disp, ULONG Port, INOUT_PDXGK_DEVICE_DESCRIPTOR Desc)
{
  ULONG Len = Disp->Tgt[Port].EdidLen;
  ULONG Copy;

  if (Len > RKG_DISP_EDID_MAX) {
    Len = RKG_DISP_EDID_MAX;
  }
  if (Desc->DescriptorOffset >= Len) {
    return 0;
  }
  Copy = Len - Desc->DescriptorOffset;
  if (Copy > Desc->DescriptorLength) {
    Copy = Desc->DescriptorLength;
  }
  if (Copy != 0) {
    RtlCopyMemory(Desc->DescriptorBuffer, &Disp->Tgt[Port].Edid[Desc->DescriptorOffset], Copy);
  }
  return Copy;
}

NTSTATUS APIENTRY
RkgDispQueryChildRelations (IN_CONST_PVOID MiniportDeviceContext,
                            _Inout_updates_bytes_(ChildRelationsSize) PDXGK_CHILD_DESCRIPTOR ChildRelations,
                            _In_ ULONG ChildRelationsSize)
{
  PGPU_DEVICE         Dev = (PGPU_DEVICE)MiniportDeviceContext;
  PRKG_DISP           Disp;
  RKG_DISP_CHILD_DESC Table[RKG_DISP_TGT_COUNT];
  ULONG               Count;
  ULONG               Need;
  ULONG               Got;
  ULONG               i;

  if (Dev == NULL || Dev->Disp == NULL || ChildRelations == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  RkgDiagCountDdi(Dev, RKG_DDI_QUERY_CHILD_RELATIONS);

  Got = RkgDispCalcChildTable(Disp->PortMask, Table, RKG_DISP_TGT_COUNT);
  Need = Got + 1;                                    // 结尾全 0 描述符（枚举终止符）
  Count = ChildRelationsSize / (ULONG)sizeof(DXGK_CHILD_DESCRIPTOR);
  RtlZeroMemory(ChildRelations, ChildRelationsSize);
  if (Count < Need) {
    GpuLog('E', RKG_DISP_LOG_CHILD " relations: buffer too small: %u bytes = %u descriptor(s), need %u",
           (ULONG)ChildRelationsSize, Count, Need);
    return STATUS_BUFFER_TOO_SMALL;
  }
  for (i = 0; i < Got; i++) {
    // UID 2 是 DP 目标（D3DKMDT_VOT_DISPLAYPORT_EXTERNAL），其余两个口都是 HDMI；热插拔感知三个都报可中断。
    ChildRelations[i].ChildDeviceType = TypeVideoOutput;
    ChildRelations[i].ChildCapabilities.Type.VideoOutput.InterfaceTechnology =
        (Table[i].Uid == RKG_DISP_TGT_DP) ? D3DKMDT_VOT_DISPLAYPORT_EXTERNAL : D3DKMDT_VOT_HDMI;
    ChildRelations[i].ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness = D3DKMDT_MOA_NONE;
    ChildRelations[i].ChildCapabilities.Type.VideoOutput.SupportsSdtvModes = FALSE;
    ChildRelations[i].ChildCapabilities.HpdAwareness = HpdAwarenessInterruptible;
    ChildRelations[i].AcpiUid = 0;
    ChildRelations[i].ChildUid = Table[i].Uid;
  }
  GpuLog('I', RKG_DISP_LOG_CHILD " relations: %u child(ren) (uid 0 VOT_HDMI %s%s%s), PortMask 0x%lx", Got,
         ((Disp->Hpd.HpdPorts & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) != 0) ? "hpd polled" : "always-connected",
         ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0) ? "; uid 1 VOT_HDMI hpd interruptible" : "",
         ((Disp->PortMask & RKG_DISP_TGT_BIT_DP) != 0) ? "; uid 2 VOT_DISPLAYPORT_EXTERNAL hpd interruptible" : "",
         Disp->PortMask);
  return STATUS_SUCCESS;
}

// DxgkDdiQueryChildStatus：保留，回答口径不变（第一个口用 RkgDispPort0Connected，目标 1 与目标 2 用
// Tgt[].Connected）。连接变化接口挂着时系统不再调它（依据见 docs/external/dxgkrnl/connection-change.md 的
// "驱动接管之后还调不调查询子设备状态"）：这时子设备表由 DxgkDdiQueryChildRelations 给出，插拔由两个连接变化接口
// 上报，本接口不被调用。接口没挂（开关 ConnChange 或 SetTimings 写成 0）时它仍是子设备状态上报之后的查询入口。
NTSTATUS APIENTRY
RkgDispQueryChildStatus (IN_CONST_PVOID MiniportDeviceContext, INOUT_PDXGK_CHILD_STATUS ChildStatus,
                         IN_BOOLEAN NonDestructiveOnly)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  PRKG_DISP   Disp;

  UNREFERENCED_PARAMETER(NonDestructiveOnly);        // 两个口都无破坏性动作可区分

  if (Dev == NULL || Dev->Disp == NULL || ChildStatus == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  RkgDiagCountDdi(Dev, RKG_DDI_QUERY_CHILD_STATUS);
  if (!RkgDispCalcChildUidValid(Disp->PortMask, ChildStatus->ChildUid)) {
    GpuLog('E', RKG_DISP_LOG_CHILD " status: uid %u is not reported (PortMask 0x%lx)", ChildStatus->ChildUid,
           Disp->PortMask);
    return STATUS_INVALID_PARAMETER;
  }
  switch (ChildStatus->Type) {
    case StatusConnection:
      if (ChildStatus->ChildUid == 0) {
        // 热插拔线程在采端口 0 时取去抖后的 Tgt[0].Connected（开机没接显示器时从第一次查询起就是 0），
        // 没在采（Port0Hotplug = 0、线程没起来）时恒在连。判据仅有 RkgDispCalcPort0Reported 一处。
        ChildStatus->HotPlug.Connected = RkgDispPort0Connected(Disp);
        if ((Disp->Hpd.HpdPorts & RKG_DISP_PORT_BIT(RKG_DISP_PORT0)) == 0) {
          if (ChildStatus->HotPlug.Connected) {
            GpuLog('I', RKG_DISP_LOG_CHILD " status: uid 0 connection = connected (always)");
          } else {
            GpuLog('I', RKG_DISP_LOG_CHILD " status: uid 0 connection = connected 0 (power-on failure, Port0PwrDisc %lu)",
                   (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 0));
          }
        } else {
          ULONG PwrDisc = (ULONG)InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 0);

          // 在采端口 0 时，上电两次失败关输出之后 Tgt[0].Connected 为 0 且 Port0PwrDisc 为 1：这个 0 来自失败处置，
          // 不是去抖后的 HPD（显示器可能仍接着），日志写明来源，避免排障时误读成拔线。
          if (!ChildStatus->HotPlug.Connected && PwrDisc != 0u) {
            GpuLog('I', RKG_DISP_LOG_CHILD " status: uid 0 connection = connected 0 (power-on failure, Port0PwrDisc %lu, "
                   "Tgt[0].Connected 0)", PwrDisc);
          } else {
            GpuLog('I', RKG_DISP_LOG_CHILD " status: uid 0 connection = connected %u (debounced hpd)",
                   (ULONG)ChildStatus->HotPlug.Connected);
          }
        }
      } else if (ChildStatus->ChildUid == RKG_DISP_PORT1) {
        // 第二个口取 HPD 去抖后的连接态（热插拔线程经接上/关输出两个入口写它）
        ChildStatus->HotPlug.Connected = (Disp->Tgt[RKG_DISP_PORT1].Connected != 0) ? TRUE : FALSE;
        GpuLog('I', RKG_DISP_LOG_CHILD " status: uid 1 connection = connected %u (debounced hpd)",
               (ULONG)ChildStatus->HotPlug.Connected);
      } else {
        // 目标 2（DP）：取 Tgt[2].Connected（DP 的热插拔处置写它；在 DP 的接上处置接进来之前恒为 0）。
        // 这个值只在连接器报告 DP 已配置且 HPD 为高、DPCD 与 EDID 读完、模式表非空之后才置 1。
        ChildStatus->HotPlug.Connected = (Disp->Tgt[RKG_DISP_TGT_DP].Connected != 0) ? TRUE : FALSE;
        GpuLog('I', RKG_DISP_LOG_CHILD " status: uid %u (%s) connection = connected %u (Tgt[%u].Connected)",
               ChildStatus->ChildUid, RkgDispChildName(ChildStatus->ChildUid),
               (ULONG)ChildStatus->HotPlug.Connected, RKG_DISP_TGT_DP);
      }
      return STATUS_SUCCESS;
    case StatusRotation:
      GpuLog('E', RKG_DISP_LOG_CHILD " status: uid %u rotation not supported (MOA_NONE)",
             ChildStatus->ChildUid);
      return STATUS_INVALID_PARAMETER;               // OrientationAwareness = NONE 时不报角度
    default:
      GpuLog('W', RKG_DISP_LOG_CHILD " status: uid %u type %u not supported", ChildStatus->ChildUid,
             (ULONG)ChildStatus->Type);
      return STATUS_NOT_SUPPORTED;
  }
}

NTSTATUS APIENTRY
RkgDispQueryDeviceDescriptor (IN_CONST_PVOID MiniportDeviceContext, IN_ULONG ChildUid,
                              INOUT_PDXGK_DEVICE_DESCRIPTOR DeviceDescriptor)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  PRKG_DISP   Disp;
  ULONG       Copy = 0;
  ULONG       Valid;
  ULONG       Len;
  ULONG       Seq;
  uint32_t    Saved;
  NTSTATUS    St;

  if (Dev == NULL || Dev->Disp == NULL || DeviceDescriptor == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  RkgDiagCountDdi(Dev, RKG_DDI_QUERY_DEVICE_DESCRIPTOR);
  if (!RkgDispCalcChildUidValid(Disp->PortMask, ChildUid)) {
    GpuLog('E', RKG_DISP_LOG_CHILD " descriptor: uid %u is not reported (PortMask 0x%lx)", ChildUid,
           Disp->PortMask);
    return STATUS_INVALID_PARAMETER;
  }
  // 空缓冲先拒：第二个口在下面的等待里最多等 2200 ms（RkgDispPort1EdidWait），参数不合格时不白等，也不为一次拿不到
  // 字节的查询去读第一个口的 EDID。
  if (DeviceDescriptor->DescriptorBuffer == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (ChildUid == RKG_DISP_PORT0 && Disp->FirstPortModeset == 0) {
    // 开关为 0 时第一个口的描述符回专用错误码，OS 退回通用监视器
    GpuLog('I', RKG_DISP_LOG_CHILD " descriptor: uid 0 (hdmi0): no descriptor while FirstPortModeset %lu -> generic "
           "monitor", Disp->FirstPortModeset);
    return STATUS_MONITOR_NO_DESCRIPTOR;
  }
  if (ChildUid == RKG_DISP_PORT0) {
    // 系统先查子设备 0 的描述符，后调 RecommendMonitorModes 与模式枚举。缓存空着就在这里读一次 EDID，
    // 不然描述符总回"没有"，第一个口的 EDID 到不了系统。与模式表重建共用同一个补读入口 RkgDispPort0EdidReadOnce
    // （谁先遇到空缓存谁读，成功与否都只读一次）。本接口在 PASSIVE；DDC 自己持 Disp->Lock，只能在锁外调。
    (VOID)RkgDispPort0EdidReadOnce(Disp, "descriptor");
  }
  if (ChildUid == RKG_DISP_PORT1) {
    // 开机时第二个口的 EDID 由热插拔线程在后台读（dispout_hpd.c 的 RkgDispHpdPort1BootConnect）：StartDevice 只记了
    // 连接态，子设备状态查询先报已连接。读完之前系统就来查描述符时在这里等这一次读完，上限 RKG_DISP_PORT1_EDID_WAIT_MS
    // （出处见 dispout.h）；等不到就按"没有描述符"返回，读完那次连接变化上报之后系统会再查一次。PASSIVE，不持锁。
    ULONG WaitedMs = 0;

    if (!RkgDispPort1EdidWait(Disp, &WaitedMs)) {
      GpuLog('W', RKG_DISP_LOG_CHILD " descriptor: uid 1 (%s): the boot edid read is still in progress after %u ms "
             "(limit %u ms); no descriptor now, the connect report after the read makes the os query again",
             RkgDispChildName(ChildUid), WaitedMs, RKG_DISP_PORT1_EDID_WAIT_MS);
    } else if (WaitedMs != 0u) {
      GpuLog('I', RKG_DISP_LOG_CHILD " descriptor: uid 1 (%s): waited %u ms for the boot edid read (limit %u ms)",
             RkgDispChildName(ChildUid), WaitedMs, RKG_DISP_PORT1_EDID_WAIT_MS);
    }
  }
  // 判有效、核序号与拷贝都在 Disp->Lock 里：热插拔线程的拔线清缓存、被忽略脉冲之后的重读与测试开关的替换都在锁内
  // 换缓存。系统按块查询，两块之间换过缓存（序号变了）时不拷，返回失败让系统重新查询，不拼出两份 EDID。
  RkgLockAcquire(&Disp->Lock);
  Valid = Disp->Tgt[ChildUid].EdidValid;
  Len = Disp->Tgt[ChildUid].EdidLen;
  Seq = Disp->Tgt[ChildUid].EdidSeq;
  Saved = (uint32_t)Disp->Tgt[ChildUid].DescSeq;
  if (Len > RKG_DISP_EDID_MAX) {
    Len = RKG_DISP_EDID_MAX;
  }
  if (Valid == 0 || Len == 0) {
    St = STATUS_MONITOR_NO_DESCRIPTOR;
  } else if (DeviceDescriptor->DescriptorOffset >= Len) {
    St = STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA;
  } else if (RkgDispCalcConnDescSeq(DeviceDescriptor->DescriptorOffset, (uint32_t)Seq, &Saved) == 0u) {
    St = STATUS_UNSUCCESSFUL;
  } else {
    Copy = RkgDispChildCopyEdid(Disp, ChildUid, DeviceDescriptor);
    St = STATUS_SUCCESS;
  }
  Disp->Tgt[ChildUid].DescSeq = (ULONG)Saved;
  RkgLockRelease(&Disp->Lock);
  switch (St) {
    case STATUS_MONITOR_NO_DESCRIPTOR:
      GpuLog('I', RKG_DISP_LOG_CHILD " descriptor: uid %u (%s): no EDID cached yet -> generic monitor", ChildUid,
             RkgDispChildName(ChildUid));
      break;
    case STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA:
      GpuLog('I', RKG_DISP_LOG_CHILD " descriptor: uid %u (%s): offset %u past EDID %u bytes", ChildUid,
             RkgDispChildName(ChildUid), DeviceDescriptor->DescriptorOffset, Len);
      break;
    case STATUS_UNSUCCESSFUL:
      GpuLog('W', RKG_DISP_LOG_CHILD " descriptor: uid %u (%s): offset %u refused: the EDID cache changed since "
             "offset 0 (cache sequence %u, query started at %u); STATUS_UNSUCCESSFUL so the os queries again", ChildUid,
             RkgDispChildName(ChildUid), DeviceDescriptor->DescriptorOffset, Seq, Saved);
      break;
    default:
      GpuLog('I', RKG_DISP_LOG_CHILD " descriptor: uid %u (%s): %u byte(s) at offset %u of %u (cache sequence %u)",
             ChildUid, RkgDispChildName(ChildUid), Copy, DeviceDescriptor->DescriptorOffset, Len, Seq);
      break;
  }
  return St;
}

// ---- 显示器容器 ID ------------------------------------------------------------------------------------------------
// DDI 声明在 dispmprt.h 的 DxgkDdiGetChildContainerId，IRQL PASSIVE_LEVEL [SDK: dispmprt.h 的 DxgkDdiGetChildContainerId]。
// 契约：OS 先按 EDID 生成缺省 ID 填进 ContainerId，再问驱动认不认 [文档: DxgkDdiGetChildContainerId]。
// 文档把这个“沿用缺省”的返回码写作 STATUS_MONITOR_NODESCRIPTOR，但 WDK 10.0.26100 的 km/ 与 SDK 的
// shared/ntstatus.h 都没有这个常量，仅有 STATUS_MONITOR_NO_DESCRIPTOR [SDK: ntstatus.h 的 STATUS_MONITOR_NO_DESCRIPTOR]；
// 因此不改结构、返回 STATUS_SUCCESS，让 dxgkrnl 取结构里 OS 填好的那个 GUID [推断]。
// 三个子设备都沿用 OS 按 EDID 生成的缺省 ID（0、1 是两个 HDMI 口，2 是 DP 目标）：第一个口在开关为 0 时没有 EDID，
// ID 由 OS 按同一路径生成。记录按子设备号写下（ContainerId[ChildUid]），回调对象 \Callback\RkHdmiAudio 的状态快照
// 与查询应答按同一个号取用（dispout_audio.c 的 RkgDispAudioBuildStatus）。
NTSTATUS APIENTRY
RkgDispGetChildContainerId (PVOID MiniportDeviceContext, ULONG ChildUid, PDXGK_CHILD_CONTAINER_ID ContainerId)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)MiniportDeviceContext;
  PRKG_DISP   Disp;
  GUID        Id;

  if (Dev == NULL || Dev->Disp == NULL || ContainerId == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Disp = Dev->Disp;
  RkgDiagCountDdi(Dev, RKG_DDI_GETCHILDCONTAINERID);
  if (!RkgDispCalcChildUidValid(Disp->PortMask, ChildUid)) {
    GpuLog('E', RKG_DISP_LOG_CHILD " container id: uid %u is not reported (PortMask 0x%lx)", ChildUid,
           Disp->PortMask);
    return STATUS_INVALID_PARAMETER;
  }
  Id = ContainerId->ContainerId;                       // 只读：下面只记日志，不回写结构
  // 同一个 GUID 记进显示上下文，音频驱动的查询与状态消息按口转发它。锁内写、音频快照锁内读；
  // 回写结构仍然不做（沿用 OS 填好的缺省值）。
  RkgLockAcquire(&Disp->Lock);
  Disp->ContainerId[ChildUid] = Id;
  Disp->ContainerIdValid[ChildUid] = 1;
  // 容器 ID 变了也发一次状态：音频驱动按它把端点与显示器归到同一台设备下。通知仍在工作项里发。
  RkgDispAudioStatusCapture(Disp, ChildUid);
  RkgLockRelease(&Disp->Lock);
  GpuLog('I', RKG_DISP_LOG_CHILD " container id: uid %u accepts the OS default "
         "{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", ChildUid, Id.Data1, Id.Data2, Id.Data3, Id.Data4[0],
         Id.Data4[1], Id.Data4[2], Id.Data4[3], Id.Data4[4], Id.Data4[5], Id.Data4[6], Id.Data4[7]);
  return STATUS_SUCCESS;
}

// 把指定 HDMI 口的连接态报给系统（点不亮、唤醒失败等处）：报法与热插拔线程同一个入口 RkgDispHpdIndicate。
// 报的是 Tgt[Port].Connected 的实际值：唤醒失败时 RkgDispPortPowerOn 已按关输出收口，这里是 0。
// PASSIVE，不持 Disp->Lock（调用方在放锁之后调）。
static VOID
RkgDispChildReportConnection (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG Port, ULONG Connected, PCSTR Why)
{
  if (RkgDispHpdIndicate(Dev, Disp, Port, Connected)) {
    GpuLog('I', RKG_DISP_LOG_CHILD " child %lu reported connected %lu after the power request (Tgt[%lu].Connected %lu%s%s)",
           Port, Connected, Port, Disp->Tgt[Port].Connected,
           (Why != NULL) ? "; reason: " : "", (Why != NULL) ? Why : "");
  }
}

// ---- 显示器电源请求的共用入口 ------------------------------------------------------------------------------------
// 关开显示器有两个来源：子设备电源请求（RkgDispChildPower；系统没挂 DxgkDdiSetTimingsFromVidPn 时用），与时序提交里
// 每条路径的 Active 位（RkgDispSetTimingsFromVidPn；挂上之后系统改用它，开发板实测这时不再送子设备电源请求）。
// 两个来源都调 RkgDispPortPowerRequest，门槛、步骤表与失败处置只有这一份。
// 关（On = 0）：端口 1 做拔线撤回的六步（不放缓冲、不改连接态），端口 0 只在 Port0PowerOff 与 FirstPortModeset 都为
// 非 0 时停输出。开：端口 1 按 Port1Applied 重做点亮（失败回落 1080p60，再失败关输出并报断开），端口 0 按 Port0Applied
// 重做六步尝试（失败回落 1080p60，再失败关输出并报断开；绝不写回固件快照、绝不排 10 秒重写回）。步骤表与失败处置
// 归[显示器电源]（dispout_mode.c 的 RkgDispPortPower）。
// 幂等与并发：
//   * 口的关开状态只有 PortPowerOff 一份，步骤表按它取：已关再关、已开再开时表为空，一笔不写。所以同一个请求
//     重复到达、两个来源先后送来同一方向，都不会多走一遍序列；方向相反时后到的那一个生效。
//   * 一次请求从头到尾持 PowerReqLock：两个来源同时到达时一个做完另一个才开始，不会出现一边在收重写回线程、
//     另一边已经把口唤醒的交错。锁序是先 PowerReqLock、后 Disp->Lock。
//   * 全部在 PASSIVE、持 Disp->Lock 做硬件；持锁时不拿 GPU 的 CtlLock。翻页不拿锁、可在 DIRQL：它读 PortPowerOff
//     与 Port0LeftOff，关着的口只记地址（RkgDispCalcPowerEvent）。
//   * 关停或唤醒第一个口之前都在 Disp->Lock 外先收掉 10 秒重写回线程，避免线程到点写回快照干扰关停或覆盖唤醒结果；
//     上电之后不再排 10 秒重写回。
//   * 两个口各按自己的请求唤醒，第二个口不等第一个口。第一个口唤醒成功之后，第二个口最后一次请求是"开"而这一口
//     仍记着关时补唤醒一次：这只在恢复接管（dispout_resume.c）重做第二个口失败、把它记回关着时出现。
//   * 端口 0 或端口 1 唤醒失败：RkgDispPortPowerOn 已按关输出收口（Tgt[Port].Connected = 0），放锁后向系统报断开。
//   * 恢复接管重做某个口失败时把它记回关着并置 PortResumeRetry。第一个口的门槛为 0（请求只记录）时，"开"的请求
//     凭这个标志重做一次唤醒步骤（RkgDispCalcChildPowerAction）；门槛为 0 的其余请求仍只记录。
// Who 是这次请求的说明，作每一行结果日志的开头：子设备来源是 "disp.child: power: uid <n> -> D<m>"，时序提交来源是
// "disp.mode: set timings: power: target <n> active <a> -> <b>"。开关为 0（Disp 为 NULL）时一行都不走。
static VOID
RkgDispPortPowerRequestLocked (PGPU_DEVICE Dev, PRKG_DISP Disp, ULONG Port, ULONG On, ULONG Source, PCSTR Who,
                               BOOLEAN *OutWakeFailedDisc)
{
  PCSTR     Why = NULL;
  PCSTR     Why1 = NULL;
  ULONG     Gate;
  ULONG     WasOff;
  ULONG     Port1Off;
  ULONG     Port1Want;
  ULONG     Port1Retry;
  ULONG     Retry;
  uint32_t  Action;
  BOOLEAN   Ok;
  BOOLEAN   Ok1;
  BOOLEAN   Port0FailedDisc = FALSE;

  // 第一个口的门槛：Port0PowerOff 与 FirstPortModeset 都为非 0 才动硬件（纯函数，四种组合单测）。第二个口总是跟着走。
  Gate = (Port == RKG_DISP_PORT0) ? RkgDispCalcPowerPort0Gate(Disp->Port0PowerOff, Disp->FirstPortModeset) : 1u;

  RkgLockAcquire(&Disp->Lock);
  Disp->Mon.PowerWant[Port] = (On != 0u) ? 1u : 0u;
  Disp->Mon.PowerWantSrc[Port] = Source;
  Disp->Mon.PowerRequests[Port]++;
  WasOff = Disp->Mon.PortPowerOff[Port];
  Retry = Disp->Mon.PortResumeRetry[Port];
  RkgLockRelease(&Disp->Lock);

  Action = RkgDispCalcChildPowerAction((On != 0u) ? 1u : 0u, Gate, Retry);
  if (Action == RKG_DISP_CHILD_PWR_RECORD) {
    // 只记录：第一个口不跟着显示器关，一笔寄存器都不写。原因按开关组合给出。
    GpuLog('I', "%s recorded, no hardware action (Port0PowerOff %lu, FirstPortModeset %lu: %s)", Who, Disp->Port0PowerOff,
           Disp->FirstPortModeset, RkgDispCalcPowerGateName(Disp->Port0PowerOff, Disp->FirstPortModeset));
    if (Retry != 0u) {
      // 恢复接管留下的待重试还在：这一次不是"开"，不重做，写明它在等什么。
      GpuLog('I', "%s: the port is still recorded off after a failed resume takeover (PortPowerOff %lu, "
             "PortResumeRetry %lu); it is retried at the next power-on request for this port", Who, WasOff, Retry);
    }
    return;
  }
  if (Action == RKG_DISP_CHILD_PWR_RESUME_RETRY) {
    // 门槛为 0，仍然只记录；但恢复接管重做这一口失败后把它记成了关着，不重做就没有路径把它带回来。
    GpuLog('W', "%s: display power requests are only recorded on this port (Port0PowerOff %lu, FirstPortModeset %lu: "
           "%s), but an earlier resume takeover failed and left it recorded off (PortPowerOff %lu, PortResumeRetry "
           "%lu): running the wake-up steps once to bring it back", Who, Disp->Port0PowerOff, Disp->FirstPortModeset,
           RkgDispCalcPowerGateName(Disp->Port0PowerOff, Disp->FirstPortModeset), WasOff, Retry);
  }

  if (On == 0u) {
    // 关第一个口之前先在锁外收掉 10 秒重写回线程：它到点会在锁里按快照写回，把关着的第一个口重新点亮。收不掉就不关。
    if (Port == RKG_DISP_PORT0 && WasOff == 0u && !RkgDispPort0RetryStop(Disp, "power off")) {
      GpuLog('W', "%s NOT stopped: the retry thread of an earlier port 0 failure did not exit within the join timeout "
             "(reason in the disp.mode E line above), port 0 keeps its output and PortPowerOff stays %lu", Who, WasOff);
      return;
    }
    RkgLockAcquire(&Disp->Lock);
    Ok = RkgDispPortPowerOff(Disp, Port, &Why);
    RkgLockRelease(&Disp->Lock);
    GpuLog(Ok ? 'I' : 'W', "%s %s: %s (PortPowerOff %lu, off cycles %lu)", Who, Ok ? "stopped" : "NOT stopped",
           Ok ? "the port sequence in the disp.power lines above" : ((Why != NULL) ? Why : "unknown step"),
           Disp->Mon.PortPowerOff[Port], Disp->Mon.PowerRequests[Port]);
    return;
  }

  // 唤醒第一个口之前先在 Disp->Lock 外收掉 10 秒重写回线程：防止线程到点写回快照覆盖唤醒后的模式；仅在当前记着关
  // （WasOff != 0）时收，避免已开口的幂等上电请求误取消 Commit 失败排上的重写回。收不掉就不唤醒、不动硬件。
  if (Port == RKG_DISP_PORT0 && WasOff != 0u && !RkgDispPort0RetryStop(Disp, "power on")) {
    GpuLog('W', "%s NOT woken: the retry thread of an earlier port 0 failure did not exit within the join timeout "
           "(reason in the disp.mode E line above), port 0 stays off and PortPowerOff stays %lu", Who, WasOff);
    return;
  }

  // 唤醒。持 Disp->Lock 做硬件，并在放锁前于同一把锁内采样是否因端口 0 上电失败而关输出收口断开，
  // 避免调用方在放锁后无锁猜测（例如将息屏期间正常拔线后核对返回 DONE 误判为唤醒失败）。
  // 点亮之前先取显示组件的活跃引用并等到"在 F0"：PwrLock 是 PASSIVE 互斥量、等待最长 2 s，这里不在 Disp->Lock 里。
  // 引用由 RkgDispPortPowerRequest 在关停完成之后配对（RkgDispPwrRelease）。
  RkgDispPwrEnsure(Dev, "port power on");
  RkgLockAcquire(&Disp->Lock);
  Ok = RkgDispPortPowerOn(Disp, Port, &Why);
  if (!Ok && Port == RKG_DISP_PORT0 && Disp->FirstPortModeset != 0 &&
      InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0) != 0 &&
      InterlockedCompareExchange((volatile LONG *)&Disp->Port0Disc.Port0PwrDisc, 0, 0) != 0 &&
      InterlockedCompareExchange((volatile LONG *)&Disp->Tgt[RKG_DISP_PORT0].Connected, 0, 0) == 0) {
    Port0FailedDisc = TRUE;
  }
  RkgLockRelease(&Disp->Lock);
  GpuLog(Ok ? 'I' : 'W', "%s %s: %s%s (PortPowerOff %lu, failures %lu)", Who, Ok ? "woken" : "NOT woken",
         (Why != NULL) ? Why : (Ok ? "all power steps done" : "unknown step"),
         (Ok && Why != NULL) ? " (fell back, see the disp.power lines above)" : "", Disp->Mon.PortPowerOff[Port],
         Disp->Mon.PowerFails[Port]);
  if (!Ok && Port == RKG_DISP_PORT1) {
    // 第二个口点亮失败时 RkgDispPortPowerOn 已按关输出收口（Tgt[1].Connected = 0），释放锁后向系统报告断开。
    RkgDispChildReportConnection(Dev, Disp, Port, 0, Why);
  } else if (Port0FailedDisc) {
    // 第一个口上电两次均失败时 RkgDispPortPowerOn 已关输出并清空目标 0 的 EDID 缓存与模式表，登记在离开 DDI 后由热插拔
    // 线程（或工作项）上报断开，不在 DDI 调用栈内同步调用 DxgkCbIndicateChildStatus。
    RkgDispHpdQueuePort0PowerDisc(Dev, Disp, Why);
    if (OutWakeFailedDisc != NULL) {
      *OutWakeFailedDisc = TRUE;
    }
  }
  if (Port == RKG_DISP_PORT0 && Ok) {
    // 关闭期间跳过第一个口的光标寄存器写入（每笔 CFG_DONE 都不会自清，会等满轮询预算）。仅当第一个口真正点亮
    // （Port0LeftOff == 0）时按当前形状与位置重写一次窗口；若核对判无输出可恢复（Port0LeftOff == 1）则跳过。
    RkgLockAcquire(&Disp->Lock);
    if (InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0) == 0) {
      RkgDispCursorAfterPowerOn(Disp);
    }
    Port1Off = Disp->Mon.PortPowerOff[RKG_DISP_PORT1];
    Port1Want = Disp->Mon.PowerWant[RKG_DISP_PORT1];
    Port1Retry = Disp->Mon.PortResumeRetry[RKG_DISP_PORT1];
    RkgLockRelease(&Disp->Lock);
    // 第二个口最后一次请求是"开"而这一口仍记着关：它自己的请求不会再来，在这里补唤醒一次。第二个口的请求到了就
    // 直接唤醒、不等第一个口，所以这种状态只在恢复接管重做第二个口失败、把它记回关着（PortResumeRetry[1]）时出现。
    // 按最后一次请求的方向判，不按子设备的电源态判：时序提交让第二个口关着、只唤醒第一个口时，不能把第二个口
    // 一起唤醒。
    if ((Disp->PortMask & RKG_DISP_PORT_BIT(RKG_DISP_PORT1)) != 0 && Port1Off != 0 && Port1Want != 0) {
      RkgLockAcquire(&Disp->Lock);
      Ok1 = RkgDispPortPowerOn(Disp, RKG_DISP_PORT1, &Why1);
      RkgLockRelease(&Disp->Lock);
      GpuLog(Ok1 ? 'I' : 'W', "%s: port 1 %s after port 0 (the last power request for port 1 was on but the port was "
             "still recorded off: %s): %s (PortPowerOff %lu)", Who, Ok1 ? "woken" : "NOT woken",
             (Port1Retry != 0u) ? "left by a failed resume takeover" : "no resume retry was pending",
             (Why1 != NULL) ? Why1 : (Ok1 ? "all power steps done" : "unknown step"), Disp->Mon.PortPowerOff[RKG_DISP_PORT1]);
      if (!Ok1) {
        RkgDispChildReportConnection(Dev, Disp, RKG_DISP_PORT1, 0, Why1);
      }
    }
  }
}

_Use_decl_annotations_
VOID
RkgDispPortPowerRequest (PGPU_DEVICE Dev, ULONG Port, ULONG On, ULONG Source, PCSTR Who, BOOLEAN *OutWakeFailedDisc)
{
  PRKG_DISP Disp;

  if (OutWakeFailedDisc != NULL) {
    *OutWakeFailedDisc = FALSE;
  }
  if (Dev == NULL || Dev->Disp == NULL || Who == NULL) {
    return;
  }
  Disp = Dev->Disp;
  if (Disp->GpuDisplay == 0) {
    return;
  }
  if (!RkgDispCalcChildUidValid(Disp->PortMask, Port)) {
    GpuLog('W', "%s: port %lu is not reported (PortMask 0x%lx), no hardware action", Who, Port, Disp->PortMask);
    return;
  }
  if (RkgDispCalcTgtIsHdmiPort(Port) == 0u) {
    // 目标 2（DP）不是物理口，没有按口的停输出与唤醒步骤，也没有按口定长的电源记录：只记请求，一步硬件都不写，
    // 不等任何提交位。子设备来源的电源态已由 RkgDispChildPower 记进 Tgt[2].PowerState。
    GpuLog('I', "%s: target %lu is not a port (displayport): no hardware action, recorded by the child power path "
           "(On %lu)", Who, Port, On);
    return;
  }
  RkgLockAcquire(&Disp->Mon.PowerReqLock);
  RkgDispPortPowerRequestLocked(Dev, Disp, Port, On, Source, Who, OutWakeFailedDisc);
  RkgLockRelease(&Disp->Mon.PowerReqLock);
  if (On == 0u) {
    // 关停完成（含只记录与关停失败：都在放锁之后）：两个口与目标 2 都不需要硬件时释放显示组件的活跃引用。
    RkgDispPwrRelease(Dev, "port power off");
  }
}

// 子设备电源请求：RkgDxgkSetPowerState 把非适配器 UID 的电源请求转到这里。D3（D1/D2 按 D3 处理，同 device.c 的适配器
// 路径）= 显示器关闭，D0 = 唤醒。这里只记子设备的电源态，硬件动作交共用入口。
_Use_decl_annotations_
VOID
RkgDispChildPower (PGPU_DEVICE Dev, ULONG ChildUid, DEVICE_POWER_STATE State)
{
  PRKG_DISP Disp;
  CHAR      Who[RKG_DISP_PWR_WHO_LEN];

  if (Dev == NULL || Dev->Disp == NULL) {
    return;
  }
  Disp = Dev->Disp;
  if (Disp->GpuDisplay == 0) {
    return;
  }
  if (!RkgDispCalcChildUidValid(Disp->PortMask, ChildUid)) {
    GpuLog('W', RKG_DISP_LOG_CHILD " power: uid %u is not reported (PortMask 0x%lx)", ChildUid, Disp->PortMask);
    return;
  }
  if (ChildUid == RKG_DISP_TGT_DP) {
    // 目标 2（DP）的子设备电源：记下请求，再走目标 2 自己的关开——D3 关视频流与链路、VP0 待机（控制器保持上电，
    // 连接态保留）；D0 在目标 2 仍连接时按记录的模式整次重做点亮。没有按口的电源记录与步骤表（目标 2 不是物理口）。
    RkgLockAcquire(&Disp->Lock);
    Disp->Tgt[ChildUid].PowerState = (ULONG)State;
    RkgLockRelease(&Disp->Lock);
    (VOID)RtlStringCbPrintfA(Who, sizeof(Who), RKG_DISP_LOG_CHILD " power: uid %lu (%s) -> D%d", ChildUid,
                             RkgDispChildName(ChildUid), (int)State - 1);
    RkgDispDpPowerRequest(Dev, (State == PowerDeviceD0) ? 1u : 0u, Who);
    return;
  }
  RkgLockAcquire(&Disp->Lock);
  Disp->Tgt[ChildUid].PowerState = (ULONG)State;
  RkgLockRelease(&Disp->Lock);
  (VOID)RtlStringCbPrintfA(Who, sizeof(Who), RKG_DISP_LOG_CHILD " power: uid %lu -> D%d", ChildUid, (int)State - 1);
  (VOID)InterlockedIncrement(&Disp->Port0Disc.PowerDdiInFlight);
  RkgDispPortPowerRequest(Dev, ChildUid, (State == PowerDeviceD0) ? 1u : 0u, RKG_DISP_PWR_SRC_CHILD, Who, NULL);
  (VOID)InterlockedDecrement(&Disp->Port0Disc.PowerDdiInFlight);
  RkgDispHpdKickPort0PowerDisc(Dev, Disp);
}

// 第一个口的 EDID 每次接上仅自动补读一次：缓存为空且本次接上尚未尝试（Port0EdidTried 为 0）时置位，经统一入口
// RkgDispPort0EdidRead 读取（端口在出图时直接读；端口处于待机或关断态时先对 PHY0 临时锁相打开链路时钟再读，读完按原状态
// 将 PHY0 置回复位；热插拔为低时不读，按没有 EDID 处置）。开关 FirstPortModeset 为 0 时不读取。子设备 0 描述符查询与目标 0 模式表重建共用本入口。
// 调用条件：PASSIVE_LEVEL，调用方不持 Disp->Lock（RkgDispPort0EdidRead 内部获取锁）。
_Use_decl_annotations_
NTSTATUS
RkgDispPort0EdidReadOnce (PRKG_DISP Disp, PCSTR Where)
{
  NTSTATUS St;
  BOOLEAN  TryRead;
  ULONG    Len;
  uint32_t Plan = RKG_DISP_P0EDID_REFUSE;
  PCSTR    Why = NULL;
  PCSTR    PlanName;

  if (Disp == NULL || Disp->FirstPortModeset == 0) {
    return STATUS_SUCCESS;
  }
  RkgLockAcquire(&Disp->Lock);
  TryRead = (BOOLEAN)(Disp->Port0.Port0EdidTried == 0 && Disp->Tgt[RKG_DISP_PORT0].EdidValid == 0);
  if (TryRead) {
    Disp->Port0.Port0EdidTried = 1;
  }
  RkgLockRelease(&Disp->Lock);
  if (!TryRead) {
    return STATUS_SUCCESS;
  }
  St = RkgDispPort0EdidRead(Disp, &Plan, &Why);
  RkgLockAcquire(&Disp->Lock);
  Len = (Disp->Tgt[RKG_DISP_PORT0].EdidValid != 0) ? Disp->Tgt[RKG_DISP_PORT0].EdidLen : 0;
  RkgLockRelease(&Disp->Lock);
  PlanName = RkgDispCalcPort0EdidPlanName(Plan);
  // 没有接收端（NO_SINK）是预期情况，记 I；读了而失败或被拒仍记 W。
  GpuLog((NT_SUCCESS(St) || Plan == RKG_DISP_P0EDID_NO_SINK) ? 'I' : 'W',
         RKG_DISP_LOG_CHILD " %s: uid 0 (hdmi0) edid read once (%s): status 0x%08x, %lu byte(s) cached%s%s%s", Where,
         PlanName, (ULONG)St, Len,
         (Why != NULL) ? " (" : "", (Why != NULL) ? Why : "", (Why != NULL) ? ")" : "");
  return St;
}
