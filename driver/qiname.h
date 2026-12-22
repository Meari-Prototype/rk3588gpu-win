// qiname.h：DxgkDdiQueryInterface 收到的接口 GUID 的名字与原因。
// 文档：DSP-PROT-OPM、DSP-MON-DDCCI
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 diaginfo.h：header-only 纯函数，不包含 ntddk.h / rk3588gpu.h，内核（ddi.c）与主机单测
// （test/hosttest_core.c 的 DSP-PROT-OPM 组）编同一份；只用定宽整数、字符串与内存比较。
// 名字照 WDK dispmprt.h 的 GUID_* 宏名翻译（面板缓冲控制一项取自反汇编）；原因与类别按查证结论的口径：
//   OPM 四个版本 = no OPM certificate (needs a vendor OPM license)——微软规定不支持 OPM 的驱动在这里回
//   STATUS_NOT_SUPPORTED，本驱动没有厂商 OPM 许可；
//   GPU 分区 = not implemented；名表里其余接口 = not provided；表外查不到（unknown）。
//   交出时不写原因的行 Why 为 NULL：显示诊断接口交出后没有原因可写，拒绝的原因由交出函数自己写（日志 I 行末尾因此为空）。
// GUID 取值依据与"返回值为什么不改"的完整说明见 docs/display/protected/opm/README.md。
#pragma once

#include "rk3588gpu_wddm.h"

// GUID：wdm.h（内核）与 guiddef.h（用户态 Windows 头）里已有定义；主机单测不包含 Windows 头，
// 缺定义时按 wdm.h 的原布局补一份同名的，两边布局逐字段相同。
#if !defined(_GUID_DEFINED) && !defined(GUID_DEFINED)
#define _GUID_DEFINED
#define GUID_DEFINED
typedef struct _GUID {
  unsigned long  Data1;
  unsigned short Data2;
  unsigned short Data3;
  unsigned char  Data4[8];
} GUID;
#endif

// 类别。日志行为只按"在不在名表"区分；类别供单测核对与以后按类统计用。
typedef enum _RKG_QI_KIND {
  RKG_QI_KIND_NONE = 0,      // 表外（5 个 WDK 头里没有的 GUID 与任何没登记的值）
  RKG_QI_KIND_OPM,           // OPM 的四个版本
  RKG_QI_KIND_PARTITION,     // GPU 分区
  RKG_QI_KIND_OTHER          // 名表里其余的接口（I2C、亮度、显示复用器等）
} RKG_QI_KIND;

// 名表一行。Name 与 Why 是静态字符串；Why 是返回 STATUS_NOT_SUPPORTED 时日志 I 行末尾的原因，已提供的接口与交出时
// 不写原因的接口除外（后者 Why 为 NULL）。
typedef struct _RKG_QI_DESC {
  GUID         Guid;
  const char  *Name;
  const char  *Why;
  RKG_QI_KIND  Kind;
} RKG_QI_DESC;

#define RKG_QI_WHY_OPM      "no OPM certificate (needs a vendor OPM license)"
#define RKG_QI_WHY_NOTIMPL  "not implemented"
#define RKG_QI_WHY_NOTPROV  "not provided"
#define RKG_QI_WHY_PROVIDED "provided"
#define RKG_QI_WHY_I2CV2    "no combined transmit and receive DDI, the OS falls back to I2C version 1"

// 依据：WDK dispmprt.h 的 GUID_* 宏（接口 GUID）；散热接口取自 wdmguid.h 的 GUID_*；
// 面板缓冲控制一项 dispmprt.h 里没有，名字取自反汇编。表内 24 个 GUID 互不相同。
// I2C 第 1 版、DisplayPort、被动散热接口与显示诊断接口由 RkgDxgkQueryInterface 提供。版本不符时返回 STATUS_NOT_SUPPORTED，
// 交出函数另写首次 W 说明请求与支持的版本/大小，RkgLogQueryInterface 不把 provided 接到 I 行末尾。
// DisplayPort 这一项只在开关把目标 2 报出来（PortMask 含 bit2）时交出，否则仍返回 STATUS_NOT_SUPPORTED 并写原因。
static const RKG_QI_DESC RkgQiTable[] = {
  { { 0xBF4672DEu, 0x6B4Eu, 0x4BE4u, { 0xA3, 0x25, 0x68, 0xA9, 0x1E, 0xA4, 0x9C, 0x09 } },
    "OPM v1", RKG_QI_WHY_OPM, RKG_QI_KIND_OPM },
  { { 0xE929EEA4u, 0xB9F1u, 0x407Bu, { 0xAA, 0xB9, 0xAB, 0x08, 0xBB, 0x44, 0xFB, 0xF4 } },
    "OPM v2 JTP", RKG_QI_WHY_OPM, RKG_QI_KIND_OPM },
  { { 0x7F098726u, 0x2EBBu, 0x4FF3u, { 0xA2, 0x7F, 0x10, 0x46, 0xB9, 0x5D, 0xC5, 0x17 } },
    "OPM v2", RKG_QI_WHY_OPM, RKG_QI_KIND_OPM },
  { { 0x693A2CB1u, 0x8C8Du, 0x4AB6u, { 0x95, 0x55, 0x4B, 0x85, 0xEF, 0x2C, 0x7C, 0x6B } },
    "OPM v3", RKG_QI_WHY_OPM, RKG_QI_KIND_OPM },
  { { 0x462BC153u, 0x40EBu, 0x484Au, { 0x81, 0x68, 0x99, 0x72, 0xE3, 0xCD, 0x5A, 0xEF } },
    "GPU partition", RKG_QI_WHY_NOTIMPL, RKG_QI_KIND_PARTITION },
  { { 0x2564AA4Fu, 0xDDDBu, 0x4495u, { 0xB4, 0x97, 0x6A, 0xD4, 0xA8, 0x41, 0x63, 0xD7 } },
    "I2C", RKG_QI_WHY_PROVIDED, RKG_QI_KIND_OTHER },
  { { 0x15CCA904u, 0x0671u, 0x4876u, { 0x94, 0x13, 0xE3, 0x02, 0xD8, 0x7D, 0x88, 0x7A } },
    "I2C v2", RKG_QI_WHY_I2CV2, RKG_QI_KIND_OTHER },
  { { 0xECBE47A8u, 0xC498u, 0x4BB9u, { 0xBD, 0x70, 0xE8, 0x67, 0xE0, 0x94, 0x0D, 0x22 } },
    "thermal cooling", RKG_QI_WHY_PROVIDED, RKG_QI_KIND_OTHER },
  { { 0x086467FBu, 0xDDDFu, 0x4C19u, { 0x97, 0xD5, 0xC4, 0x1D, 0x76, 0x72, 0x21, 0xC7 } },
    "display mux", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0x086467FBu, 0xDDDFu, 0x4C19u, { 0x97, 0xD5, 0xC4, 0x1D, 0x76, 0x72, 0x21, 0xC8 } },
    "display mux v2", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0xFDE5BBA4u, 0xB3F9u, 0x46FBu, { 0xBD, 0xAA, 0x07, 0x28, 0xCE, 0x31, 0x00, 0xB4 } },
    "brightness", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0x148A3C98u, 0x0ECDu, 0x465Au, { 0xB6, 0x34, 0xB0, 0x5F, 0x19, 0x5F, 0x77, 0x39 } },
    "brightness v2", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0x197A4A6Eu, 0x0391u, 0x4322u, { 0x96, 0xEA, 0xC2, 0x76, 0x0F, 0x88, 0x1D, 0x3A } },
    "brightness v3", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0xAF03F190u, 0x22AFu, 0x48CBu, { 0x94, 0xBB, 0xB7, 0x8E, 0x76, 0xA2, 0x51, 0x07 } },
    "Miracast display", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0x94BB3993u, 0xC6C3u, 0x4DA7u, { 0x89, 0x49, 0xA1, 0x13, 0x82, 0x32, 0xE7, 0x59 } },
    "WDDM feature", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0x14F9DB8Bu, 0x85E1u, 0x4AA5u, { 0x8D, 0xAF, 0xFF, 0x4A, 0x78, 0x06, 0xD5, 0xE9 } },
    "MIPI DSI", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0x2D09818Eu, 0xDFEBu, 0x4173u, { 0xB5, 0xE9, 0xAE, 0xFD, 0x66, 0xB2, 0x02, 0xF3 } },
    "DisplayPort", RKG_QI_WHY_PROVIDED, RKG_QI_KIND_OTHER },
  { { 0x962639F3u, 0xE9DCu, 0x42ABu, { 0x94, 0xEB, 0x06, 0x51, 0x6D, 0xEC, 0xA1, 0x26 } },
    "display diagnostics", NULL, RKG_QI_KIND_OTHER },
  { { 0x7D1788D3u, 0x92DBu, 0x4E8Bu, { 0x8E, 0x85, 0x6C, 0xC5, 0x6D, 0x87, 0xF1, 0xCC } },
    "panel buffer control", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  // 以下五项见 dispmprt.h 的 GUID_WDDM_INTERFACE_DISPLAY_CORE、GUID_WDDM_INTERFACE_WAITWAKE、GUID_DXGKDDI_SRIOV_INTERFACE、
  // GUID_DXGKDDI_MITIGABLE_DEVICE_INTERFACE、GUID_DXGKDDI_FLEXIOV_DEVICE_INTERFACE；本驱动都不提供
  { { 0x4F4E3ABCu, 0xEE6Bu, 0x4098u, { 0xB3, 0x1A, 0xB9, 0x19, 0xB0, 0xCA, 0xE5, 0x5F } },
    "display core", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0xD3A8EC81u, 0xBDEFu, 0x43D6u, { 0x94, 0x71, 0x22, 0x38, 0x14, 0x60, 0x5E, 0x38 } },
    "wait-wake", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0xD7172248u, 0xF296u, 0x4C50u, { 0xA6, 0xF5, 0xD2, 0x5D, 0x80, 0x73, 0x06, 0x3A } },
    "SR-IOV", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0x1387F270u, 0x121Au, 0x4A4Au, { 0xB2, 0x5E, 0x3B, 0x15, 0x89, 0x97, 0x6C, 0x61 } },
    "mitigable device", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
  { { 0x7B73A997u, 0x48E8u, 0x4CABu, { 0x9F, 0xAB, 0xE0, 0x77, 0x4B, 0x44, 0xF5, 0x99 } },
    "FlexIOV device", RKG_QI_WHY_NOTPROV, RKG_QI_KIND_OTHER },
};

// GUID 相等：逐段比较，不用运行库（内核与本头各编一份）
static __inline int
RkgQiGuidEq (const GUID *A, const GUID *B)
{
  unsigned I;

  if (A == NULL || B == NULL) {
    return 0;
  }
  if (A->Data1 != B->Data1 || A->Data2 != B->Data2 || A->Data3 != B->Data3) {
    return 0;
  }
  for (I = 0; I < 8u; I++) {
    if (A->Data4[I] != B->Data4[I]) {
      return 0;
    }
  }
  return 1;
}

// 查名表；表外与空指针返回 NULL
static __inline const RKG_QI_DESC *
RkgQiLookup (const GUID *G)
{
  unsigned I;
  unsigned N = (unsigned)(sizeof(RkgQiTable) / sizeof(RkgQiTable[0]));

  if (G == NULL) {
    return NULL;
  }
  for (I = 0; I < N; I++) {
    if (RkgQiGuidEq(G, &RkgQiTable[I].Guid)) {
      return &RkgQiTable[I];
    }
  }
  return NULL;
}

// 是否 OPM 第 1 版（GUID_DEVINTERFACE_OPM）：受保护内容能力汇总行仅跟着这一笔查询走（开发板实测每次添加设备仅问一次）
static __inline int
RkgQiIsOpmV1 (const GUID *G)
{
  static const GUID OpmV1 = { 0xBF4672DEu, 0x6B4Eu, 0x4BE4u, { 0xA3, 0x25, 0x68, 0xA9, 0x1E, 0xA4, 0x9C, 0x09 } };

  return RkgQiGuidEq(G, &OpmV1);
}
