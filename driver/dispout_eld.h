// dispout_eld.h：HDMI 音频——由 EDID 的 CTA 扩展块构造 CEA-861 第 2 版 ELD，并判定显示器是否声明支持基本音频。
// 文档：DSP-AUD-ELD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// ELD 的构造移植 Linux 的 drm_edid_to_eld 与 get_monitor_name（drivers/gpu/drm/drm_edid.c），字节偏移取
//   include/drm/drm_eld.h，两处都按 MIT 许可发布。MIT 许可的正文与两处版权行的原文见
//   docs/display/audio/eld/README.md 的"移植来源与许可"；本文件按该许可保留以下版权行：
//
//   drm_edid.c：
//     Copyright (c) 2006 Luc Verhaegen (quirks list)
//     Copyright (c) 2007-2008 Intel Corporation
//       Jesse Barnes <jesse.barnes@intel.com>
//     Copyright 2010 Red Hat, Inc.
//   drm_eld.h：
//     Copyright © 2023 Intel Corporation
//
// 依据：docs/display/audio/eld/README.md（职责与来源、与 Linux 的偏差）、docs/display/audio/design.md 的"驱动间接口"（ELD 的字节布局），
//   docs/display/audio/platform.md 的"HDMI 控制器的音频寄存器"（谁使用 ELD）。移植时只做了四处改动：
//   * 从原始 EDID 字节里读，不经过 Linux 的 drm_edid / struct edid 包装（本项目的缓存就是原始字节）。
//   * CTA 数据块的遍历规则与本项目 EDID 解析器（driver/dispout_edid.c）相同：修订 < 3 没有数据块，
//     d（字节 2）不在 4～127 时整块的 DTD 区都不读。
//   * 显示器名与音频块跨扩展块按 Linux 的做法取：名字遍历完全部描述符，后命中的覆盖先命中的；音频描述符最多 15 个，
//     扬声器分配块每遇到一个就覆盖。
//   * 连接类型由调用方给出，不按连接器判：Linux 在 drm_edid_to_eld 里按 connector_type 写 HDMI 或 DP
//     [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5767-5769]；本驱动的两个 HDMI 口传 HDMI、
//     目标 2（DP0）传 DP。字节 5 的 bit3:2 取 DRM_ELD_CONN_TYPE_*（include/drm/drm_eld.h）。
//   另有两点不实现：Linux 的 drm_for_each_detailed_block 还会扫 VTB 扩展块（标签 0x10），cea_db_iter 会收 DisplayID
//   里的 CTA 数据块；本实现只读 CTA 扩展块（标签 0x02），不读 VTB 与 DisplayID。
//
// 为什么纯函数放本头：主机单测 test/run-disp.ps1 只链接固定的几份 .c，本头的函数写成 static __inline 后，
//   驱动与主机单测包含同一个头即可，不必改单测脚本；按设备缓存取 EDID 的一层在 dispout_eld.c。
//   本头不包含 rk3588gpu.h、ntddk.h，执行入口原型在末尾的 _NTDDK_ 段。
#pragma once

#include "rk3588gpu_wddm.h"

// ---- ELD 的字节布局（drm_eld.h） ------------------------------------------------------------------------------------
// 头部块 4 字节（版本、保留、基线块长度、保留），基线块从字节 4 起：版本与显示器名长度、SAD 数与连接类型、
// 音频同步延迟、扬声器分配、端口 ID、厂商与产品码、显示器名、若干 3 字节 SAD。
// 端口 ID 与音频同步延迟留给驱动填（Linux 同样留空），本模块写 0。
#define RKG_DISP_ELD_BYTES             128u   // ELD 缓冲的字节数，消息里的 Eld[128]
#define RKG_DISP_ELD_MAX_SAD           15u    // 基线块最多 15 个短音频描述符
#define RKG_DISP_ELD_MAX_MNL           13u    // 显示器名最长 13 字节（Linux get_monitor_name 的上限）
#define RKG_DISP_ELD_MAX_BLOCKS        8u     // 基础块加最多 7 个扩展块，同 RKG_DISP_EDID_MAX_BLOCKS

#define RKG_DISP_ELD_OFF_VER           0u     // 版本：2 = CEA-861D 及以下
#define RKG_DISP_ELD_VER_SHIFT         3u
#define RKG_DISP_ELD_VER_CEA861D       2u
#define RKG_DISP_ELD_OFF_BASELINE_LEN  2u     // 基线块长度，单位 4 字节（不算头部 4 字节）
#define RKG_DISP_ELD_OFF_CEA_VER_MNL   4u     // [7:5] = CTA 修订号，[4:0] = 显示器名长度
#define RKG_DISP_ELD_CEA_VER_SHIFT     5u
#define RKG_DISP_ELD_OFF_SAD_COUNT_CONN 5u    // [7:4] = SAD 数，[3:2] = 连接类型
#define RKG_DISP_ELD_SAD_COUNT_SHIFT   4u
#define RKG_DISP_ELD_CONN_TYPE_SHIFT   2u
#define RKG_DISP_ELD_CONN_TYPE_HDMI    0u     // 两个 HDMI 口
#define RKG_DISP_ELD_CONN_TYPE_DP      1u     // 目标 2（DP0）；音频驱动据此报 KSJACK_SINK_CONNECTIONTYPE_DISPLAYPORT
#define RKG_DISP_ELD_CONN_TYPE_COUNT   2u     // 只定义 HDMI 与 DP 两种；其余取值按参数错误拒收
#define RKG_DISP_ELD_OFF_AUD_SYNCH_DELAY 6u   // 音频同步延迟，单位 2 ms；本模块写 0
#define RKG_DISP_ELD_OFF_SPEAKER       7u     // 扬声器分配，CTA 的位定义，低 7 位有效
#define RKG_DISP_ELD_SPEAKER_MASK      0x7Fu
#define RKG_DISP_ELD_OFF_PORT_ID       8u     // 端口 ID（8 字节）；本模块写 0
#define RKG_DISP_ELD_PORT_ID_LEN       8u
#define RKG_DISP_ELD_OFF_MFG           16u    // 厂商 ID 两个字节，原样取 EDID 字节 8、9
#define RKG_DISP_ELD_OFF_PRODUCT       18u    // 产品码两个字节，原样取 EDID 字节 10、11
#define RKG_DISP_ELD_OFF_MONITOR_NAME  20u    // 显示器名从字节 20 起，按 EDID 原样字节复制

// 第 i 个 SAD 的偏移。i < RKG_DISP_ELD_MAX_SAD，最后一个 SAD 的末字节是 20 + 13 + 45 - 1 = 77。
#define RKG_DISP_ELD_SAD_OFF(mnl, i)   (RKG_DISP_ELD_OFF_MONITOR_NAME + (mnl) + 3u * (i))

// CTA 扩展块头（字节 3）的 bit6：声明支持基本音频。开发板上三份 EDID 的该字节是 Linkr 0x31（无）、
//   SAMZHE 0xF4、Pixio 0x71（都有），与 edid-decode 的 "Basic audio support" 一行一致
//   Linux 同一个位是 EDID_BASIC_AUDIO。
#define RKG_DISP_ELD_CTA_BASIC_AUDIO   0x40u

// CTA 扩展块的标签，以及数据块的两个标签。
#define RKG_DISP_ELD_EXT_TAG_CTA       0x02u
#define RKG_DISP_ELD_DB_TAG_AUDIO      1u     // 音频数据块，载荷是 3 字节一个的 SAD
#define RKG_DISP_ELD_DB_TAG_SPEAKER    4u     // 扬声器分配数据块，载荷首个字节是分配位
#define RKG_DISP_ELD_CTA_DATA_OFF      4u     // 数据块集合从字节 4 起
#define RKG_DISP_ELD_CTA_DTD_MAX       (RKG_DISP_ELD_BYTES - 1u)   // d（字节 2）的上限：DTD 区不得触及校验和

// 构造结果的字节数上限：16 + 13 + 15 × 3 = 74 字节的基线块，进位后 19 个双字，加头部 4 字节 = 80。
#define RKG_DISP_ELD_MAX_SIZE          80u

// ---- 结果码 -------------------------------------------------------------------------------------------------------
#define RKG_DISP_ELD_OK                0u    // 造出 ELD
#define RKG_DISP_ELD_NO_EDID           1u    // 没有 EDID（空指针，或不足一个 128 字节的块）
#define RKG_DISP_ELD_PARAM             2u    // Eld 为空指针
#define RKG_DISP_ELD_COUNT             3u

// 构造的摘要。Length 是 ELD 的有效字节数（4 + 基线块长度 × 4），按它把缓冲交给音频驱动。
// HasCta、BasicAudio 也用于打开音频包的门禁判定（dispout_audio.h 的 RkgDispAudioOpenGate）。
typedef struct _RKG_DISP_ELD_INFO {
  uint32_t Length;        // ELD 的有效字节数；0 = 没有造出来
  uint32_t HasCta;        // 1 = EDID 里有 CTA 扩展块
  uint32_t CtaRevision;   // 第一个 CTA 扩展块的修订号（字节 1）；没有 CTA 时为 0
  uint32_t BasicAudio;    // 1 = 某个 CTA 扩展块头的 bit6 声明支持基本音频
  uint32_t SadCount;      // 写进 ELD 的 SAD 数（0～15）
  uint32_t SpeakerAlloc;  // 扬声器分配字节的原值（低 7 位有效）；没有该块时为 0
  uint32_t Mnl;           // 显示器名的字节数（0～13）
} RKG_DISP_ELD_INFO, *PRKG_DISP_ELD_INFO;

// ---- 内部：块的遍历 -------------------------------------------------------------------------------------------------
// 可读的 EDID 块数：基础块要满 128 字节；按基础块字节 126 的声明取扩展块，但不超过 Len 与 8 块。
static __inline uint32_t
RkgDispEldBlockCount (const uint8_t *Edid, uint32_t Len)
{
  uint32_t Blocks;

  if (Edid == NULL || Len < RKG_DISP_ELD_BYTES) {
    return 0u;
  }
  Blocks = 1u + (uint32_t)Edid[126];
  if (Blocks > RKG_DISP_ELD_MAX_BLOCKS) {
    Blocks = RKG_DISP_ELD_MAX_BLOCKS;
  }
  while (Blocks > 1u && Blocks * RKG_DISP_ELD_BYTES > Len) {
    Blocks--;
  }
  return Blocks;
}

// 一个 18 字节的描述符是不是显示器名（0xFC）：是则把名字复制到 Out，回传字节数与"找到了"（名字可以是空）。
// 判定与 Linux is_display_descriptor 相同：字节 0、1 为 0，字节 2（pad1）也为 0，字节 3 是 0xFC。
// 名字从描述符字节 5 起，遇 0x0A 或满 13 字节为止。与 Linux get_monitor_name 相同，遇 0x00 不截断：
//   SAMZHE 的描述符用 7 个空格补满 13 字节、没有 0x0A，Linux 同样把这 13 个字节原样当作名字。
static __inline int
RkgDispEldNameDescriptor (const uint8_t *D, uint8_t Name[RKG_DISP_ELD_MAX_MNL], uint32_t *OutMnl)
{
  uint32_t I;

  if (D[0] != 0u || D[1] != 0u || D[2] != 0u || D[3] != 0xFCu) {
    return 0;
  }
  *OutMnl = 0u;
  for (I = 0u; I < RKG_DISP_ELD_MAX_MNL; I++) {
    if (D[5u + I] == 0x0Au) {
      break;
    }
    Name[I] = D[5u + I];
    (*OutMnl)++;
  }
  return 1;
}

// 显示器名：基础块的 4 个描述符在前，各 CTA 扩展块的 DTD 区在后，遍历完全部描述符，后命中的覆盖先命中的
// （Linux get_monitor_name 对每个命中都赋值，因此取最后一个）。回传 1 = 至少找到过一个 0xFC。
static __inline int
RkgDispEldMonitorName (const uint8_t *Edid, uint32_t Blocks, uint8_t Name[RKG_DISP_ELD_MAX_MNL], uint32_t *OutMnl)
{
  uint32_t I;
  uint32_t B;
  uint32_t Dtd;
  uint32_t Off;
  int      Found = 0;

  for (I = 0u; I < 4u; I++) {
    if (RkgDispEldNameDescriptor (Edid + 54u + 18u * I, Name, OutMnl) != 0) {
      Found = 1;
    }
  }
  for (B = 1u; B < Blocks; B++) {
    const uint8_t *Block = Edid + B * RKG_DISP_ELD_BYTES;

    if (Block[0] != RKG_DISP_ELD_EXT_TAG_CTA) {
      continue;
    }
    Dtd = (uint32_t)Block[2];
    if (Dtd < RKG_DISP_ELD_CTA_DATA_OFF || Dtd > RKG_DISP_ELD_CTA_DTD_MAX) {
      continue;
    }
    for (Off = Dtd; (Off + 18u) <= RKG_DISP_ELD_CTA_DTD_MAX; Off += 18u) {
      if (RkgDispEldNameDescriptor (Block + Off, Name, OutMnl) != 0) {
        Found = 1;
      }
    }
  }
  return Found;
}

// ---- 内部：造 ELD ---------------------------------------------------------------------------------------------------
// 按 Linux drm_edid_to_eld 的顺序写：清 0、显示器名、版本、厂商与产品码、遍历 CTA 数据块收 SAD 与扬声器分配、
//   写 SAD 数与连接类型、写基线块长度。Out 为空时只写 Eld。ConnType 取 RKG_DISP_ELD_CONN_TYPE_*，写进字节 5 的
//   bit3:2，其余字节不随它改。
static __inline uint32_t
RkgDispEldBuildWalk (const uint8_t *Edid, uint32_t Len, uint32_t ConnType, uint8_t Eld[RKG_DISP_ELD_BYTES],
                     RKG_DISP_ELD_INFO *Out)
{
  uint8_t  Name[RKG_DISP_ELD_MAX_MNL];
  uint32_t Blocks;
  uint32_t Mnl = 0u;
  uint32_t Sad = 0u;
  uint32_t Speaker = 0u;
  uint32_t HasCta = 0u;
  uint32_t Revision = 0u;
  uint32_t BasicAudio = 0u;
  uint32_t B;
  uint32_t I;

  for (I = 0u; I < RKG_DISP_ELD_BYTES; I++) {
    Eld[I] = 0u;
  }
  if (Out != NULL) {
    Out->Length = 0u;
    Out->HasCta = 0u;
    Out->CtaRevision = 0u;
    Out->BasicAudio = 0u;
    Out->SadCount = 0u;
    Out->SpeakerAlloc = 0u;
    Out->Mnl = 0u;
  }

  Blocks = RkgDispEldBlockCount (Edid, Len);
  if (Blocks == 0u) {
    return RKG_DISP_ELD_NO_EDID;
  }

  for (I = 0u; I < RKG_DISP_ELD_MAX_MNL; I++) {
    Name[I] = 0u;
  }
  (void)RkgDispEldMonitorName (Edid, Blocks, Name, &Mnl);

  // 头部：版本 2（CEA-861D 及以下）；基线块长度最后算。
  Eld[RKG_DISP_ELD_OFF_VER] = (uint8_t)(RKG_DISP_ELD_VER_CEA861D << RKG_DISP_ELD_VER_SHIFT);

  // 厂商与产品码：EDID 基础块的原始字节 8～11，与 Linux 的 mfg_id / prod_code 逐字节相同。
  Eld[RKG_DISP_ELD_OFF_MFG]     = Edid[8];
  Eld[RKG_DISP_ELD_OFF_MFG + 1] = Edid[9];
  Eld[RKG_DISP_ELD_OFF_PRODUCT]     = Edid[10];
  Eld[RKG_DISP_ELD_OFF_PRODUCT + 1] = Edid[11];

  // CTA 扩展块：修订 < 3 的块（861/861-A）没有数据块集合；d 不在 4～127 时数据块与 DTD 区都不读。
  for (B = 1u; B < Blocks; B++) {
    const uint8_t *Block = Edid + B * RKG_DISP_ELD_BYTES;
    uint32_t       Dtd;
    uint32_t       Off;

    if (Block[0] != RKG_DISP_ELD_EXT_TAG_CTA) {
      continue;
    }
    if (HasCta == 0u) {
      HasCta = 1u;
      Revision = (uint32_t)Block[1];
    }
    if ((Block[3] & RKG_DISP_ELD_CTA_BASIC_AUDIO) != 0u) {
      BasicAudio = 1u;
    }
    if (Block[1] < 3u) {
      continue;
    }
    Dtd = (uint32_t)Block[2];
    if (Dtd < RKG_DISP_ELD_CTA_DATA_OFF || Dtd > RKG_DISP_ELD_CTA_DTD_MAX) {
      continue;
    }

    Off = RKG_DISP_ELD_CTA_DATA_OFF;
    while (Off < Dtd) {
      uint32_t Tag = (uint32_t)Block[Off] >> 5;
      uint32_t Length = (uint32_t)Block[Off] & 0x1Fu;
      uint32_t Count;
      uint32_t J;

      if ((Off + 1u + Length) > Dtd) {
        break;                     // 越界视为损坏，停止本块
      }
      if (Tag == RKG_DISP_ELD_DB_TAG_AUDIO) {
        // 载荷按 3 字节一个 SAD 取整，最多写到第 15 个；多个音频块的 SAD 依次接在后面。
        Count = Length / 3u;
        if (Count > (RKG_DISP_ELD_MAX_SAD - Sad)) {
          Count = RKG_DISP_ELD_MAX_SAD - Sad;
        }
        for (J = 0u; J < Count * 3u; J++) {
          Eld[RKG_DISP_ELD_SAD_OFF (Mnl, Sad) + J] = Block[Off + 1u + J];
        }
        Sad += Count;
      } else if (Tag == RKG_DISP_ELD_DB_TAG_SPEAKER) {
        if (Length >= 1u) {
          Speaker = (uint32_t)Block[Off + 1u];   // 多个扬声器分配块时后一个覆盖前一个（Linux 如此）
        }
      }
      Off += 1u + Length;
    }
  }

  for (I = 0u; I < Mnl; I++) {
    Eld[RKG_DISP_ELD_OFF_MONITOR_NAME + I] = Name[I];
  }
  Eld[RKG_DISP_ELD_OFF_CEA_VER_MNL] =
      (uint8_t)(((Revision & 7u) << RKG_DISP_ELD_CEA_VER_SHIFT) | (Mnl & 0x1Fu));
  Eld[RKG_DISP_ELD_OFF_SAD_COUNT_CONN] =
      (uint8_t)((Sad << RKG_DISP_ELD_SAD_COUNT_SHIFT) |
                (((uint32_t)ConnType & 0x3u) << RKG_DISP_ELD_CONN_TYPE_SHIFT));
  Eld[RKG_DISP_ELD_OFF_SPEAKER] = (uint8_t)Speaker;
  Eld[RKG_DISP_ELD_OFF_BASELINE_LEN] =
      (uint8_t)((RKG_DISP_ELD_OFF_MONITOR_NAME - RKG_DISP_ELD_OFF_CEA_VER_MNL + Mnl + Sad * 3u + 3u) / 4u);

  if (Out != NULL) {
    Out->Length       = 4u + (uint32_t)Eld[RKG_DISP_ELD_OFF_BASELINE_LEN] * 4u;
    Out->HasCta       = HasCta;
    Out->CtaRevision  = Revision;
    Out->BasicAudio   = BasicAudio;
    Out->SadCount     = Sad;
    Out->SpeakerAlloc = Speaker;
    Out->Mnl          = Mnl;
  }
  return RKG_DISP_ELD_OK;
}

// ---- 对外的纯函数 ---------------------------------------------------------------------------------------------------
// 由 EDID 原始字节造 CEA-861 第 2 版 ELD，连接类型由调用方给（RKG_DISP_ELD_CONN_TYPE_HDMI 或 _DP）。Eld 必须给满
// 128 字节，缓冲先整体清 0，有效字节数是 Info->Length。Info 可空（只要字节时）。返回 RKG_DISP_ELD_OK /
// RKG_DISP_ELD_NO_EDID / RKG_DISP_ELD_PARAM；返回 PARAM（Eld 为空，或 ConnType 不是上面两种）时 Info 与缓冲都不动。
static __inline uint32_t
RkgDispEldBuildEx (const uint8_t *Edid, uint32_t Len, uint32_t ConnType, uint8_t Eld[RKG_DISP_ELD_BYTES],
                   RKG_DISP_ELD_INFO *Out)
{
  if (Eld == NULL || ConnType >= RKG_DISP_ELD_CONN_TYPE_COUNT) {
    return RKG_DISP_ELD_PARAM;
  }
  return RkgDispEldBuildWalk (Edid, Len, ConnType, Eld, Out);
}

// 连接类型取 HDMI 的那一份，供两个 HDMI 口与 dispout_eld.c 的按口入口（RkgDispEldBuildPort）用；字节与加连接类型
//   之前逐字节相同。目标 2 用 RkgDispEldBuildEx 传 DP（调用点在 dispout_audio.c 的 RkgDispAudioBuildStatus）。
static __inline uint32_t
RkgDispEldBuild (const uint8_t *Edid, uint32_t Len, uint8_t Eld[RKG_DISP_ELD_BYTES], RKG_DISP_ELD_INFO *Out)
{
  return RkgDispEldBuildEx (Edid, Len, RKG_DISP_ELD_CONN_TYPE_HDMI, Eld, Out);
}

// 显示器是否声明支持基本音频。判据只是 CTA 扩展块头（字节 3）的 bit6，不含音频数据块存在与否；
//   这是本模块与音频包模块共用的判定（docs/display/audio/README.md 的"下级模块怎样配合"）。
// HasCta / BasicAudio 可空。返回 RKG_DISP_ELD_OK，或没有 EDID 时的 RKG_DISP_ELD_NO_EDID（两个输出都写 0）。
static __inline uint32_t
RkgDispEldCtaAudio (const uint8_t *Edid, uint32_t Len, uint32_t *HasCta, uint32_t *BasicAudio)
{
  uint32_t Blocks;
  uint32_t B;
  uint32_t Seen = 0u;
  uint32_t Audio = 0u;

  Blocks = RkgDispEldBlockCount (Edid, Len);
  if (Blocks == 0u) {
    if (HasCta != NULL) {
      *HasCta = 0u;
    }
    if (BasicAudio != NULL) {
      *BasicAudio = 0u;
    }
    return RKG_DISP_ELD_NO_EDID;
  }
  for (B = 1u; B < Blocks; B++) {
    const uint8_t *Block = Edid + B * RKG_DISP_ELD_BYTES;

    if (Block[0] != RKG_DISP_ELD_EXT_TAG_CTA) {
      continue;
    }
    Seen = 1u;
    if ((Block[3] & RKG_DISP_ELD_CTA_BASIC_AUDIO) != 0u) {
      Audio = 1u;
    }
  }
  if (HasCta != NULL) {
    *HasCta = Seen;
  }
  if (BasicAudio != NULL) {
    *BasicAudio = Audio;
  }
  return RKG_DISP_ELD_OK;
}

// ---- 执行入口（只有驱动侧用；主机单测不包含这一段） ---------------------------------------------------------------
#ifdef _NTDDK_

// 按 Tgt[Port] 缓存的 EDID 造 ELD（回调对象的状态消息与查询应答用），连接类型固定 HDMI。EDID 空白或无效时把 Eld
// 清 0、Info 清零，返回 FALSE。只读目标缓存，不取锁、不写寄存器；调用方在 PASSIVE 调用，持 Disp->Lock 或对副本调用。
// 目标 2（DP0）不走这一入口：它的 EDID 缓存在 Tgt[2]，连接类型要写 DP，由 RkgDispAudioBuildStatus 在锁内对缓存
// 调 RkgDispEldBuildEx。
BOOLEAN RkgDispEldBuildPort(_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ PRKG_DISP_ELD_INFO Info,
                            _Out_writes_(RKG_DISP_ELD_BYTES) UCHAR *Eld);

#endif // _NTDDK_
