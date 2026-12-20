// dispout_eld.c：HDMI 音频——按 Tgt[Port] 缓存的 EDID 造 ELD。
// 文档：DSP-AUD-ELD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：docs/display/audio/eld/README.md（代码落点与职责）、docs/display/audio/design.md 的"驱动间接口"
//   （消息里的 Eld 与 EldLength）。ELD 的构造与基本音频判定是纯函数，放在 dispout_eld.h 里进主机单测；
//   本文件只有按设备缓存取 EDID 的一层，由回调对象在状态消息与查询应答里调用。
//
// 本文件不分配内存、不取锁、不写寄存器：只读 Tgt[Port] 的 EDID 缓存，IRQL 为 PASSIVE。
#include "dispout.h"
#include "dispout_eld.h"

#ifdef _NTDDK_

BOOLEAN
RkgDispEldBuildPort (
  _In_ PRKG_DISP Disp,
  _In_ ULONG Port,
  _Out_ PRKG_DISP_ELD_INFO Info,
  _Out_writes_(RKG_DISP_ELD_BYTES) UCHAR *Eld)
{
  uint32_t Status;

  if (Disp == NULL || Port >= RKG_DISP_TGT_COUNT || Info == NULL || Eld == NULL) {
    if (Info != NULL) {
      RtlZeroMemory(Info, sizeof(*Info));
    }
    return FALSE;
  }

  if (Disp->Tgt[Port].EdidValid == 0u || Disp->Tgt[Port].EdidLen < RKG_DISP_EDID_BLOCK_SIZE) {
    // 没接显示器、EDID 没读到或不足一个块：清 0 交回，调用方按"没有 ELD"处理。
    RtlZeroMemory(Info, sizeof(*Info));
    RtlZeroMemory(Eld, RKG_DISP_ELD_BYTES);
    return FALSE;
  }

  Status = RkgDispEldBuild(Disp->Tgt[Port].Edid, Disp->Tgt[Port].EdidLen, Eld, Info);
  return (Status == RKG_DISP_ELD_OK) ? TRUE : FALSE;
}

#endif // _NTDDK_
