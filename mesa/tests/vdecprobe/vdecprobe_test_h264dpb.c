/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_h264dpb.c：H.264 参考标记与 DPB 组：片头的参考标记命令与 DPB 大小、h264-dpb-*、场对、JVT 真实码流（-scan）与 POC 类型 0/1
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunH264Dpb 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * 本组覆盖片头的参考标记命令（MMCO、滑窗、mr1/mr2 等真实片）与 DPB 大小、参考 DPB 的扩展（h264-dpb-*：MMCO 1～6、
 * frame_num 缺口、不存在帧、场对与第二场的标记）、参考场对/非参考场对/单场参考、H.264 一致性码流的真实输入（-scan
 * 路径的表面号、场图当前 POC 与缺省参考数；码流在 ext-src 下，不在时写 SKIP），以及 POC 类型 0 与 1 的最小流。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_vectors.h"
#include "vdecprobe_test_conf_priv.h"


/* ---- 片头的参考标记命令与 DPB 大小 ----------------------------------------------------------------------------- */

/*
 * MR1_BT_A 的 SPS、PPS 与第一个带参考标记命令的片 NAL，按原样取自
 * ext-src/jvt-conformance-full/extracted/MR1_BT_A/MR1_BT_A.h264：SPS 与 PPS 是文件开头的两个 NAL，
 * 片 NAL 在偏移 4338。开发板实测这一片由旧的片头入口得出返回码 6（VPH_ERR_MMCO），扫描行的原因
 * 字段是片头偏移 4338、解码序号 0。
 */
static const uint8_t k_mr1_sps[] = {
  0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xE0, 0x0B, 0xA5, 0x74, 0x84, 0x05,
  0x89, 0xC8,
};

static const uint8_t k_mr1_pps[] = {
  0x00, 0x00, 0x00, 0x01, 0x68, 0xC9, 0xE3, 0x88,
};

static const uint8_t k_mr1_slice4338[] = {
  0x00, 0x00, 0x00, 0x01, 0x41, 0xE1, 0xD2, 0xBB, 0xBC, 0xA8, 0x64, 0xE7,
  0xD5, 0x80, 0x08, 0x0C, 0x6E, 0x0A, 0xBB, 0x38, 0xF7, 0x07, 0x6B, 0x0A,
  0x65, 0x60, 0xAC, 0x77, 0xFF, 0x94, 0x0C, 0x04, 0x4A, 0x70, 0x15, 0xCE,
  0x61, 0xF0, 0x89, 0xC9, 0x17, 0x21, 0xF8, 0xFA, 0x45, 0x59, 0xAD, 0xCB,
  0xA6, 0xAA, 0x9D, 0x6D, 0x59, 0x89, 0x87, 0xDD, 0x3B, 0x2E, 0x5F, 0x1A,
  0x61, 0xC3, 0x5E, 0x1E, 0x0F, 0x7C, 0x00, 0x8B, 0xED, 0x1E, 0x47, 0xBF,
  0xAE, 0x39, 0xB1, 0x90, 0x7A, 0xF0, 0x00, 0xC6, 0x42, 0x52, 0xEE, 0x85,
  0x82, 0x54, 0x99, 0xED, 0x9D, 0x5B, 0x6F, 0xFF, 0x2D, 0xC0, 0x0B, 0x01,
  0x04, 0x65, 0x25, 0x40, 0x3F, 0xFD, 0x10, 0xD8, 0x89, 0xF5, 0xBE, 0x30,
  0x33, 0x11, 0xF2, 0xAD, 0xFA, 0xF6, 0x66, 0x0F, 0xC2, 0x15, 0xC2, 0x51,
  0x81, 0x34, 0x2E, 0x87, 0x79, 0xF0, 0x0B, 0x00, 0x33, 0x0C, 0xE5, 0xA6,
  0xDC, 0xDD, 0x1C, 0xB8, 0x36, 0x45, 0x40, 0x95, 0xF7, 0xC5, 0xE8, 0xD7,
  0x34, 0x64, 0x18, 0x84, 0xAC, 0x3B, 0xCF, 0xA9, 0xD1, 0x7C, 0x38, 0xDC,
  0xB3, 0x3A, 0x82, 0x53, 0x6C, 0x73, 0x05, 0xA0, 0xAC, 0x7F, 0x0C, 0x29,
  0x1D, 0x64, 0x64, 0x58, 0x06, 0x35, 0xCC, 0xEB, 0x60, 0x5D, 0xBB, 0xED,
  0xFC, 0x5E, 0x5C, 0xC7, 0x87, 0x17, 0xB7, 0xA5, 0xBD, 0x5E, 0x7B, 0xEE,
  0x39, 0xEF, 0x34, 0xF7, 0xDA, 0x78, 0x7E, 0xA6, 0xDE, 0x42, 0xFA, 0x82,
  0x8D, 0x86, 0x10, 0x38, 0xC8, 0x38, 0x7A, 0x2C, 0xFF, 0x96, 0x5F, 0xC6,
  0x87, 0x31, 0x67, 0x72, 0x0A, 0xA3, 0xD7, 0x07, 0x18, 0x98, 0xFF, 0x16,
  0x50, 0xE8, 0x7C, 0x50, 0xBE, 0xD0, 0x24, 0x1B, 0x9E, 0x50, 0xE3, 0xC3,
  0xEC, 0x25, 0xF6, 0x09, 0xC5, 0x0B, 0xE0, 0xFE, 0x8D, 0x20, 0xE0, 0xFE,
  0xC4, 0x24, 0x65, 0x25, 0x83, 0x13, 0x0B, 0x83, 0xC7, 0x40, 0x3F, 0x7C,
  0x8D, 0x1D, 0xA6, 0x5C, 0x76, 0xC0, 0x34, 0x71, 0x0C, 0x0E, 0x7B, 0x95,
  0xCF, 0x58, 0xC7, 0xC6, 0x5F, 0x8F, 0x0B, 0x61, 0x01, 0x43, 0x81, 0x47,
  0x5B, 0xC0, 0xC6, 0xF8, 0xA6, 0x2F, 0x6C, 0x5A, 0xCA, 0xC2, 0x78, 0x4F,
  0xC0, 0xD9, 0xC6, 0xEE, 0x3B, 0x84, 0xB7, 0x23, 0xF5, 0xEF, 0xF1, 0x72,
  0x00, 0x09, 0x76, 0x80, 0x21, 0xF4, 0x1D, 0x3F, 0x0F, 0xC1, 0x2F, 0xF1,
  0x1E, 0x12, 0x38, 0x3A, 0xED, 0x9A, 0xB8, 0xEE, 0xEB, 0x13, 0x19, 0x1F,
  0x71, 0x18, 0xB3, 0xCB, 0x78, 0xFD, 0xD5, 0xD4, 0xA3, 0x5A, 0x3F, 0xCE,
  0xA8, 0xBE, 0x34, 0x53, 0x30, 0xC3, 0x94, 0x70, 0x53, 0x96, 0x01, 0xFF,
  0x83, 0x26, 0xE0, 0x61, 0x97, 0x5C, 0x85, 0x3F, 0x7E, 0x1E, 0x7E, 0x1E,
  0x34, 0x94, 0x18, 0xC7, 0xDA, 0x21, 0xF2, 0xF0, 0x33, 0xB5, 0x08, 0xD4,
  0x1E, 0xD4, 0xED, 0x84, 0xC4, 0x0E, 0x84, 0x3B, 0xF7, 0x3F, 0x6F, 0x21,
  0x88, 0xA9, 0x3E, 0xC4, 0xC5, 0x10, 0x23, 0x73, 0xD2, 0x0E, 0x4D, 0x77,
  0x77, 0x76, 0xDA, 0xC7, 0x1C, 0x75, 0x99, 0xBB, 0xEA, 0x58, 0xF7, 0xDE,
  0xC5, 0x30, 0x80, 0xA0, 0x8C, 0xB8, 0x4F, 0x19, 0x01, 0xDF, 0x2C, 0x5D,
  0x9E, 0x3F, 0x88, 0x31, 0xDA, 0x40, 0x80, 0xD8, 0xF2, 0x93, 0x51, 0xCA,
  0x4A, 0x4D, 0x4B, 0xE1, 0x03, 0x8A, 0x1A, 0x12, 0xCE, 0x32, 0xFE, 0xA6,
  0xE6, 0x64, 0x6F, 0xC7, 0x0B, 0x76, 0x2B, 0xF7, 0x76, 0xCA, 0xB1, 0x32,
  0x6C, 0x7E, 0x80, 0xDE, 0x7F, 0x7B, 0xC2, 0x0B, 0x04, 0x02, 0x4D, 0xD1,
  0x9D, 0xF3, 0xD7, 0xE4, 0x90, 0x08, 0xD4, 0xB2, 0x80, 0x00, 0x7B, 0x2C,
  0x31, 0x0A, 0x64, 0x01, 0x7F, 0x37, 0x28, 0x78, 0x23, 0x79, 0xB5, 0xD0,
  0xEE, 0x81, 0x8E, 0x7A, 0x1D, 0x9E, 0xA5, 0x1E, 0xE5, 0x05, 0x29, 0xD3,
  0xF9, 0x3C, 0x10, 0x51, 0x7D, 0xA8, 0x22, 0x08, 0xB9, 0x86, 0xC8, 0x9F,
  0x26, 0xA5, 0xAA, 0x27, 0x0C, 0x5A, 0xC2, 0xC4, 0xD1, 0xF6, 0xEF, 0x39,
  0x14, 0x21, 0xBE, 0x42, 0x80, 0xBE, 0xE0, 0xB1, 0x96, 0x1A, 0x55, 0x71,
  0x6E, 0x52, 0xEC, 0x65, 0x3A, 0x68, 0x54, 0x52, 0x61, 0xA7, 0x53, 0x2F,
  0xC5, 0x79, 0x7C, 0x81, 0x79, 0x50, 0x60, 0x22, 0x2B, 0xB6, 0x32, 0x7B,
  0x76, 0x45, 0x4D, 0xF9, 0x6D, 0x83, 0x3C, 0xF8, 0xAE, 0xA5, 0x5C, 0xF3,
  0xA1, 0x5A, 0x38, 0x48, 0x9F, 0x89, 0xEC, 0x03, 0x4A, 0xB3, 0x3C, 0xBF,
  0x12, 0x2C, 0x29, 0x28, 0x70, 0x2A, 0x32, 0x2B, 0xE1, 0x20, 0x89, 0x3A,
  0x3B, 0x31, 0x04, 0x0D, 0x96, 0x67, 0xB9, 0x92, 0x17, 0xD2, 0x64, 0x22,
  0xDD, 0xF3, 0x75, 0xA1, 0x78, 0xF3, 0x7A, 0x47, 0x31, 0xCC, 0xD7, 0xF3,
  0xFF, 0x67, 0x28, 0x74, 0x32, 0x2A, 0x4C, 0xE0, 0x4C, 0xF5, 0xBD, 0xBF,
  0x0C, 0x4B, 0xC0, 0x78, 0xF1, 0xA4, 0x87, 0x88, 0x03, 0x30, 0xB6, 0x77,
  0xDF, 0xA0, 0x45, 0x7D, 0xDB, 0x95, 0xEC, 0x41, 0x83, 0x81, 0x50, 0xA6,
  0xAA, 0x3A, 0x34, 0x58, 0xC1, 0x80, 0x83, 0xCA, 0x63, 0x05, 0xDA, 0x8B,
  0x72, 0x1B, 0x3A, 0x85, 0x46, 0xD3, 0x25, 0x05, 0xE7, 0xCB, 0x90, 0x97,
  0xB6, 0x1B, 0x88, 0x30, 0x29, 0xC7, 0x6F, 0xAA, 0xD4, 0xFB, 0x6C, 0xD3,
  0xFA, 0xB7, 0x76, 0x8D, 0xD5, 0x71, 0xA8, 0x29, 0xBD, 0x27, 0xE5, 0xDA,
  0x20, 0xE0, 0x30, 0x30, 0xB7, 0x8A, 0xCF, 0x8B, 0x97, 0x2F, 0xCB, 0x61,
  0x41, 0x60, 0x84, 0x13, 0x0C, 0xE0, 0xCD, 0x4E, 0x00, 0xFF, 0xF0, 0xDE,
  0x1B, 0xA7, 0x1F, 0xB7, 0xBE, 0x31, 0x2F, 0xEC, 0x24, 0x0C, 0x52, 0xE9,
  0x73, 0x94, 0x45, 0x80, 0x58, 0x06, 0x30, 0x30, 0xD8, 0x5A, 0x80, 0xA3,
  0xD2, 0xAF, 0x7E, 0xB4, 0x5F, 0x5A, 0x37, 0x04, 0xF1, 0x2C, 0x09, 0x06,
  0x58, 0xAC, 0x94, 0x68, 0x25, 0xC5, 0xFE, 0xFD, 0xB2, 0x89, 0x08, 0x0D,
  0x08, 0x46, 0x80, 0x1B, 0x2C, 0x14, 0x1F, 0x1F, 0xC9, 0xA8, 0x7B, 0xF8,
  0x47, 0x03, 0x80, 0x26, 0x19, 0x3D, 0x6F, 0xF2, 0x20, 0xE2, 0x58, 0xE5,
  0x14, 0xFA, 0x5D, 0x14, 0x16, 0x70, 0x31, 0xBA, 0x65, 0x6F, 0xB0, 0x3B,
  0x09, 0x73, 0xCF, 0x07, 0x42, 0xC4, 0x29, 0xA4, 0x4D, 0x60, 0xE3, 0xCC,
  0x4C, 0x69, 0x7F, 0x72, 0x89, 0x1B, 0x37, 0x28, 0xA6, 0x80, 0x6D, 0xD8,
  0x3E, 0x94, 0x77, 0x2C, 0xF9, 0x8D, 0xCC, 0x60, 0x9C, 0xE0, 0xE9, 0x84,
  0x67, 0x70, 0x1B, 0xF3, 0x93, 0x83, 0x15, 0xD0, 0xD8, 0x8C, 0xBC, 0x29,
  0xA1, 0xC6, 0x8B, 0xD8, 0xA8, 0x98, 0x3F, 0xA3, 0x73, 0x07, 0x34, 0xF2,
  0x5F, 0x5F, 0x69, 0xAB, 0x72, 0xF8, 0xC4, 0x28, 0x33, 0x61, 0x48, 0xCD,
  0xDF, 0x7C, 0x7F, 0x16, 0x43, 0xAF, 0x1F, 0x53, 0x74, 0x73, 0x84, 0xA0,
  0x38, 0x44, 0x00, 0xD5, 0x3C, 0x3C, 0x6E, 0xBF, 0x84, 0x04, 0x72, 0x2E,
  0x52, 0xEE, 0x5E, 0xB7, 0xA7, 0xF2, 0xFE, 0x10, 0x12, 0x88, 0xE3, 0x63,
  0x5B, 0x76, 0x96, 0xBA, 0x41, 0x4E, 0x24, 0x8A, 0x37, 0x0D, 0x12, 0xA6,
  0x10, 0x4A, 0x15, 0x15, 0xF5, 0x69, 0x78, 0x11, 0x1C, 0x5D, 0x9F, 0x19,
  0x07, 0x90, 0xA8, 0xD6, 0x25, 0x2D, 0x18, 0x08, 0x14, 0x13, 0x15, 0x48,
  0x60, 0x7A, 0xF9, 0xBE, 0xE8, 0xC8, 0xF8, 0xA9, 0x37, 0xD0, 0xB1, 0xF5,
  0xCD, 0x62, 0x30, 0x91, 0x46, 0x5F, 0x1D, 0x8B, 0x04, 0xE0, 0xEE, 0x81,
  0x44, 0x54, 0xF8, 0x12, 0xAB, 0x69, 0xB9, 0xAF, 0x8F, 0xA3, 0x74, 0xDE,
  0x8D, 0x11, 0x87, 0x12, 0x86, 0x45, 0x65, 0x8C, 0x2C, 0xA9, 0xC0, 0xD0,
  0xB6, 0xE3, 0xC7, 0x42, 0xDE, 0xF1, 0x59, 0x6C, 0x56, 0x25, 0xC2, 0xC7,
  0x2F, 0x99, 0xCA, 0x1A, 0x04, 0xA1, 0x83, 0x05, 0xA5, 0x53, 0x40, 0x42,
  0x5D, 0x2A, 0x23, 0x53, 0xF8, 0x07, 0x99, 0x2E, 0x0B, 0xA2, 0x31, 0x90,
  0xD7, 0x67, 0x62, 0x14, 0x91, 0x67, 0xF0, 0x8A, 0xCD, 0xFA, 0xBF, 0x4A,
  0xE6, 0x40, 0x8F, 0x68, 0xF4, 0xD8, 0xE8, 0x80, 0xB3, 0x02, 0x6B, 0x97,
  0x7B, 0x01, 0xDE, 0x33, 0x43, 0x89, 0x9C, 0x47, 0xCB, 0x44, 0xA7, 0xD8,
  0x11, 0x73, 0x2C,
};

/*
 * 另外三段码流的 SPS NAL 原样嵌入，取自 jvt-conformance-full：MR2_TANDBERG_E.264、
 * HCHP1_HHI_B.264 与 SP1_BT_A 下的 sp1_bt_a.h264，各取文件开头的第一个 SPS。
 */
static const uint8_t k_mr2_sps[] = {
  0x00, 0x00, 0x00, 0x01, 0x27, 0x42, 0xA0, 0x1F, 0x95, 0x84, 0x02, 0xC4,
  0xE4,
};

static const uint8_t k_hchp1_sps[] = {
  0x00, 0x00, 0x00, 0x01, 0x67, 0x64, 0x00, 0x15, 0xAC, 0x54, 0x26, 0x16,
  0x09, 0x64, 0x00,
};

static const uint8_t k_sp1_sps[] = {
  0x00, 0x00, 0x00, 0x01, 0x67, 0x58, 0x20, 0x0A, 0xD1, 0xD2, 0x41, 0x62,
  0x72,
};

/* 读一段带起始码的 SPS NAL（起始码 4 字节、NAL 头 1 字节），返回 VphParseSpsNal 的返回码。 */
static int
ReadSpsNal (const uint8_t *Nal, size_t Bytes, VPH_SPS *Sps)
{
  uint8_t Rbsp[256];
  int Rc;

  if (Bytes < 6u) {
    Why ("SPS NAL is %u bytes, expected at least 6", (unsigned)Bytes);
    return VPH_ERR_TRUNC;
  }
  Rc = VphParseSpsNal (Nal + 4u, Bytes - 4u, Rbsp, sizeof (Rbsp), Sps);
  if (Rc != VPH_OK) {
    Why ("SPS parse returned %d", Rc);
  }
  return Rc;
}

/*
 * 读一段带起始码的片 NAL（起始码 4 字节、NAL 头 1 字节），返回片头入口的返回码。
 * Marking 为 NULL 时走旧入口，否则走新入口并把参考标记的整份命令表读进 Marking。
 * NalOffset 原样写进 VPH_SLICE，用例据此核对读的是哪一片。
 */
static int
ReadSliceNal (const uint8_t *Nal, size_t Bytes, const VPH_SPS *Sps, const VPH_PPS *Pps,
              uint32_t NalOffset, VPH_SLICE *Slice, VPH_MARKING *Marking)
{
  uint8_t Rbsp[2048];
  size_t  RbspBytes = 0u;
  VPH_BITS R;
  int Rc;

  if ((Bytes < 6u) || ((Bytes - 5u) > sizeof (Rbsp))) {
    Why ("slice NAL is %u bytes, out of range", (unsigned)Bytes);
    return VPH_ERR_SMALL;
  }
  Rc = VphUnescape (Nal + 5u, Bytes - 5u, Rbsp, sizeof (Rbsp), &RbspBytes);
  if (Rc != VPH_OK) {
    Why ("slice NAL unescape returned %d", Rc);
    return Rc;
  }
  VphBitsInit (&R, Rbsp, RbspBytes);
  if (Marking == NULL) {
    return VphParseSliceHeader (&R, Sps, Pps, Nal[4], NalOffset, (uint32_t)Bytes, Slice);
  }
  return VphParseSliceHeaderEx (&R, Sps, Pps, Nal[4], NalOffset, (uint32_t)Bytes, Slice, Marking);
}

/*
 * 写一个有参考标记命令的片头（非 IDR、nal_ref_idc 不为 0）。字段次序与 BuildTestSlice 相同，
 * 只把 adaptive_ref_pic_marking_mode_flag 之后换成 Ops 给出的命令：Ops[I] 是第 I 条的命令号，
 * Args[I][0]、Args[I][1] 是它的两个操作数（次序见 VPH_MARKING_CMD），遇到 Ops[I] 为 0 时写结束。
 * 读完的结果由 Marking 是否为 NULL 决定走新入口还是旧入口。
 */
static int
BuildMarkedSlice (uint8_t *Buf, size_t Cap, const VPH_SPS *Sps, const VPH_PPS *Pps, uint8_t Header,
                  uint32_t SliceType, uint32_t FrameNum, const uint32_t *Ops,
                  const uint32_t Args[][2], int32_t QpDelta, VPH_SLICE *Slice, VPH_MARKING *Marking)
{
  VPG_WRITER W;
  uint32_t I;

  if (((Header & 0x1Fu) == 5u) || (((Header >> 5) & 3u) == 0u)) {
    Why ("the built slice is not a non-IDR reference picture");
    return VPH_ERR_STATE;
  }
  VpgInit (&W, Buf, Cap);
  VpgBeginNal (&W, Header);
  VpgPutUe (&W, 0u); /* first_mb_in_slice */
  VpgPutUe (&W, SliceType);
  VpgPutUe (&W, 0u); /* pic_parameter_set_id */
  VpgPutBits (&W, FrameNum, Sps->Log2MaxFrameNumMinus4 + 4u);
  if (Sps->FrameMbsOnlyFlag == 0u) {
    VpgPutBits (&W, 0u, 1); /* field_pic_flag：帧图 */
  }
  if (Sps->PicOrderCntType == 0u) {
    VpgPutBits (&W, 0u, Sps->Log2MaxPicOrderCntLsbMinus4 + 4u);
    if (Pps->BottomFieldPicOrderInFramePresentFlag != 0u) {
      VpgPutSe (&W, 0);
    }
  } else if ((Sps->PicOrderCntType == 1u) && (Sps->DeltaPicOrderAlwaysZeroFlag == 0u)) {
    VpgPutSe (&W, 0);
    if (Pps->BottomFieldPicOrderInFramePresentFlag != 0u) {
      VpgPutSe (&W, 0);
    }
  }
  if (VphSliceTypeKind (SliceType) == 1u) {
    VpgPutBits (&W, 1u, 1); /* direct_spatial_mv_pred_flag */
  }
  VpgPutBits (&W, 0u, 1); /* num_ref_idx_active_override_flag */
  VpgPutBits (&W, 0u, 1); /* ref_pic_list_modification_flag_l0 */
  if (VphSliceTypeKind (SliceType) == 1u) {
    VpgPutBits (&W, 0u, 1); /* ref_pic_list_modification_flag_l1 */
  }
  VpgPutBits (&W, 1u, 1); /* adaptive_ref_pic_marking_mode_flag */
  for (I = 0; I < VPH_MAX_MARKING; I++) {
    VpgPutUe (&W, Ops[I]);
    if (Ops[I] == 0u) {
      break;
    }
    if ((Ops[I] == 1u) || (Ops[I] == 2u) || (Ops[I] == 3u) || (Ops[I] == 4u)) {
      VpgPutUe (&W, Args[I][0]);
    }
    if ((Ops[I] == 3u) || (Ops[I] == 6u)) {
      VpgPutUe (&W, Args[I][1]);
    }
  }
  VpgPutSe (&W, QpDelta); /* slice_qp_delta */
  VpgPutUe (&W, 1u);      /* disable_deblocking_filter_idc */
  VpgTrailingBits (&W);
  if ((W.Overflow != 0) || (VpgEndNal (&W) != VPG_OK)) {
    Why ("the built slice does not fit in %u bytes", (unsigned)Cap);
    return VPH_ERR_SMALL;
  }
  return ReadSliceNal (Buf, W.Len, Sps, Pps, 0u, Slice, Marking);
}

/* 取内置 baseline 段的 SPS 与 PPS，供下面三个用例共用。 */
static int
BaselineParams (VPH_SPS *Sps, VPH_PPS *Pps)
{
  VPH_SLICE Slices[VPH_MAX_SLICES];
  unsigned  SliceCount = 0;

  memset (Sps, 0, sizeof (*Sps));
  memset (Pps, 0, sizeof (*Pps));
  return ParsePictureStream (k_vdv_baseline_data, sizeof (k_vdv_baseline_data), Sps, Pps, Slices,
                             VPH_MAX_SLICES, &SliceCount);
}

/*
 * 参考标记命令读全：非 IDR、nal_ref_idc 1 的片头，命令依次是 4（操作数 3）、3（0、2）、1（5）、
 * 2（1）、6（0），结束用命令 0；其后是 slice_qp_delta 3 与 disable_deblocking_filter_idc 1。
 * 新入口把五条命令原样读进 VPH_MARKING 并读到底，旧入口在第一条非 0 命令处停下、返回 VPH_ERR_MMCO。
 */
static void
TestH264MarkCommands (void)
{
  static const uint32_t k_ops[] = { 4u, 3u, 1u, 2u, 6u, 0u };
  static const uint32_t k_args[][2] = {
    { 3u, 0u }, { 0u, 2u }, { 5u, 0u }, { 1u, 0u }, { 0u, 0u }, { 0u, 0u }
  };
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_SLICE Slice;
  VPH_MARKING Marking;
  uint8_t Buf[128];
  unsigned I;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (BaselineParams (&Sps, &Pps) == 0) {
    Expect ("h264-mark-commands", 0);
    return;
  }
  memset (&Slice, 0, sizeof (Slice));
  memset (&Marking, 0, sizeof (Marking));
  Rc = BuildMarkedSlice (Buf, sizeof (Buf), &Sps, &Pps, 0x21u, 0u, 1u, k_ops, k_args, 3, &Slice,
                         &Marking);
  if (Rc != VPH_OK) {
    Why ("new slice header entry returned %d, expected %d", Rc, VPH_OK);
    Expect ("h264-mark-commands", 0);
    return;
  }
  Ok = Ok && ExpectU32 ("adaptive_ref_pic_marking_mode_flag", Marking.AdaptiveFlag, 1u);
  Ok = Ok && ExpectU32 ("command count", Marking.Count, 5u);
  for (I = 0; (I < 5u) && (I < Marking.Count); I++) {
    Ok = Ok && ExpectU32 ("command operation", Marking.Cmd[I].Op, k_ops[I]);
    Ok = Ok && ExpectU32 ("command first operand", Marking.Cmd[I].First, k_args[I][0]);
    Ok = Ok && ExpectU32 ("command second operand", Marking.Cmd[I].Second, k_args[I][1]);
  }
  Ok = Ok && ExpectI32 ("slice_qp_delta", Slice.SliceQpDelta, 3);
  Ok = Ok && ExpectU32 ("VPH_SLICE adaptive flag", Slice.AdaptiveRefPicMarkingModeFlag, 1u);
  Ok = Ok && ExpectU32 ("VPH_SLICE frame_num", Slice.FrameNum, 1u);
  Expect ("h264-mark-commands", Ok);

  /* 同一片头走旧入口：停在命令 4，返回 VPH_ERR_MMCO。 */
  memset (&Slice, 0, sizeof (Slice));
  Rc = BuildMarkedSlice (Buf, sizeof (Buf), &Sps, &Pps, 0x21u, 0u, 1u, k_ops, k_args, 3, &Slice,
                         NULL);
  Ok = 1;
  if (Rc != VPH_ERR_MMCO) {
    Why ("old slice header entry returned %d, expected %d", Rc, VPH_ERR_MMCO);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("VPH_SLICE Mmco", Slice.Mmco, 4u);
  }
  Expect ("h264-mark-legacy", Ok);
}

/* MMCO5 的两条语法约束（7.3.3.3 与 7.4.3.3 的约束）：同一片头里出现两条命令 5；命令 1 之后跟命令 5。 */
static void
TestH264MarkMmco5 (void)
{
  static const uint32_t k_twice[] = { 5u, 5u, 0u };
  static const uint32_t k_after1[] = { 1u, 5u, 0u };
  static const uint32_t k_args[][2] = { { 0u, 0u }, { 0u, 0u }, { 0u, 0u } };
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_SLICE Slice;
  VPH_MARKING Marking;
  uint8_t Buf[128];
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (BaselineParams (&Sps, &Pps) == 0) {
    Expect ("h264-mark-mmco5", 0);
    return;
  }
  memset (&Slice, 0, sizeof (Slice));
  memset (&Marking, 0, sizeof (Marking));
  Rc = BuildMarkedSlice (Buf, sizeof (Buf), &Sps, &Pps, 0x21u, 0u, 2u, k_twice, k_args, 0, &Slice,
                         &Marking);
  if (Rc != VPH_ERR_SYNTAX) {
    Why ("two commands 5 returned %d, expected %d", Rc, VPH_ERR_SYNTAX);
    Ok = 0;
  }
  Rc = BuildMarkedSlice (Buf, sizeof (Buf), &Sps, &Pps, 0x21u, 0u, 2u, k_after1, k_args, 0, &Slice,
                         &Marking);
  if (Rc != VPH_ERR_SYNTAX) {
    Why ("command 5 after command 1 returned %d, expected %d", Rc, VPH_ERR_SYNTAX);
    Ok = 0;
  }
  Expect ("h264-mark-mmco5", Ok);
}

/*
 * 真实输入：MR1_BT_A 偏移 4338 处的片。开发板实测旧的片头入口在这一片返回码 6，扫描行的原因字段
 * 是片头偏移 4338、解码序号 0。SPS 与 PPS 也按原样取自同一文件。新入口读到底并
 * 给出非空的命令表，旧入口仍然返回 VPH_ERR_MMCO。
 */
static void
TestH264MarkMr1Slice (void)
{
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_SLICE Slice;
  VPH_MARKING Marking;
  uint8_t Rbsp[32];
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  memset (&Pps, 0, sizeof (Pps));
  memset (&Slice, 0, sizeof (Slice));
  memset (&Marking, 0, sizeof (Marking));
  if (ReadSpsNal (k_mr1_sps, sizeof (k_mr1_sps), &Sps) != VPH_OK) {
    Expect ("h264-mark-mr1-slice", 0);
    return;
  }
  Rc = VphParsePpsNal (k_mr1_pps + 4u, sizeof (k_mr1_pps) - 4u, Rbsp, sizeof (Rbsp), &Sps, &Pps);
  if (Rc != VPH_OK) {
    Why ("MR1_BT_A PPS parse returned %d", Rc);
    Expect ("h264-mark-mr1-slice", 0);
    return;
  }
  Rc = ReadSliceNal (k_mr1_slice4338, sizeof (k_mr1_slice4338), &Sps, &Pps, 4338u, &Slice,
                     &Marking);
  if (Rc != VPH_OK) {
    Why ("new slice header entry returned %d, expected %d", Rc, VPH_OK);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("the command table is not empty", (Marking.Count > 0u) ? 1u : 0u, 1u);
    Ok = Ok && ExpectU32 ("slice NAL offset", Slice.NalOffset, 4338u);
    Ok = Ok && ExpectU32 ("slice NAL bytes", Slice.NalBytes, (uint32_t)sizeof (k_mr1_slice4338));
  }
  Rc = ReadSliceNal (k_mr1_slice4338, sizeof (k_mr1_slice4338), &Sps, &Pps, 4338u, &Slice, NULL);
  if (Rc != VPH_ERR_MMCO) {
    Why ("old slice header entry returned %d, expected %d", Rc, VPH_ERR_MMCO);
    Ok = 0;
  }
  Expect ("h264-mark-mr1-slice", Ok);
}

/*
 * sizeof (VPH_SLICE) 是共享结构的尺寸：编码探针与 D3D12 探针按值保存它，改了会让两侧的结构错位。
 * 128 是当前的值（x64、/MT、/W4）；新增功能一律另存新结构，见 VPH_MARKING。
 */
static void
TestH264MarkSliceSize (void)
{
  g_why[0] = '\0';
  Expect ("h264-mark-slice-size",
          ExpectU32 ("sizeof (VPH_SLICE)", (uint32_t)sizeof (VPH_SLICE), 128u));
}

/*
 * 写一份本组用例需要的 SPS：profile、约束标志、level_idc 与图像尺寸由参数给出；MaxDec 不为负时
 * 写一份带 bitstream_restriction 的 VUI，并把 max_dec_frame_buffering 写成它。
 */
static void
WriteDpbSps (VPG_WRITER *W, uint32_t ProfileIdc, uint32_t ConstraintFlags, uint32_t LevelIdc,
             uint32_t WidthMbs, uint32_t HeightMapUnits, int MaxDec)
{
  VpgBeginNal (W, 0x67u);
  VpgPutBits (W, ProfileIdc, 8);
  VpgPutBits (W, ConstraintFlags, 8);
  VpgPutBits (W, LevelIdc, 8);
  VpgPutUe (W, 0u);      /* seq_parameter_set_id */
  VpgPutUe (W, 0u);      /* log2_max_frame_num_minus4 */
  VpgPutUe (W, 2u);      /* pic_order_cnt_type：2 */
  VpgPutUe (W, 1u);      /* max_num_ref_frames */
  VpgPutBits (W, 0u, 1); /* gaps_in_frame_num_value_allowed_flag */
  VpgPutUe (W, WidthMbs - 1u);
  VpgPutUe (W, HeightMapUnits - 1u);
  VpgPutBits (W, 1u, 1); /* frame_mbs_only_flag */
  VpgPutBits (W, 1u, 1); /* direct_8x8_inference_flag */
  VpgPutBits (W, 0u, 1); /* frame_cropping_flag */
  if (MaxDec < 0) {
    VpgPutBits (W, 0u, 1); /* vui_parameters_present_flag */
  } else {
    VpgPutBits (W, 1u, 1); /* vui_parameters_present_flag */
    VpgPutBits (W, 0u, 1); /* aspect_ratio_info_present_flag */
    VpgPutBits (W, 0u, 1); /* overscan_info_present_flag */
    VpgPutBits (W, 0u, 1); /* video_signal_type_present_flag */
    VpgPutBits (W, 0u, 1); /* chroma_loc_info_present_flag */
    VpgPutBits (W, 0u, 1); /* timing_info_present_flag */
    VpgPutBits (W, 0u, 1); /* nal_hrd_parameters_present_flag */
    VpgPutBits (W, 0u, 1); /* vcl_hrd_parameters_present_flag */
    VpgPutBits (W, 0u, 1); /* pic_struct_present_flag */
    VpgPutBits (W, 1u, 1); /* bitstream_restriction_flag */
    VpgPutBits (W, 1u, 1); /* motion_vectors_over_pic_boundaries_flag */
    VpgPutUe (W, 0u);      /* max_bytes_per_pic_denom */
    VpgPutUe (W, 0u);      /* max_bits_per_mb_denom */
    VpgPutUe (W, 0u);      /* log2_max_mv_length_horizontal */
    VpgPutUe (W, 0u);      /* log2_max_mv_length_vertical */
    VpgPutUe (W, 0u);      /* max_num_reorder_frames */
    VpgPutUe (W, (uint32_t)MaxDec); /* max_dec_frame_buffering */
  }
  VpgTrailingBits (W);
  VpgEndNal (W);
}

/* 写一份上面的 SPS 并用 VphParseSpsNal 读回。 */
static int
BuildDpbSps (uint32_t ProfileIdc, uint32_t ConstraintFlags, uint32_t LevelIdc, uint32_t WidthMbs,
             uint32_t HeightMapUnits, int MaxDec, VPH_SPS *Sps)
{
  VPG_WRITER W;
  uint8_t Buf[128];
  uint8_t Rbsp[256];
  int Rc;

  VpgInit (&W, Buf, sizeof (Buf));
  WriteDpbSps (&W, ProfileIdc, ConstraintFlags, LevelIdc, WidthMbs, HeightMapUnits, MaxDec);
  if ((W.Overflow != 0) || (VpgEndNal (&W) != VPG_OK)) {
    Why ("the DPB test SPS does not fit in %u bytes", (unsigned)sizeof (Buf));
    return 0;
  }
  memset (Sps, 0, sizeof (*Sps));
  Rc = VphParseSpsNal (Buf + 4u, (size_t)W.Len - 4u, Rbsp, sizeof (Rbsp), Sps);
  if (Rc != VPH_OK) {
    Why ("the DPB test SPS parse returned %d", Rc);
    return 0;
  }
  return 1;
}

/*
 * DPB 的大小（A.3.1 与表 A-1、E.2.1）：MaxDpbMbs 按 level_idc 取，除以宏块数后封顶 16；
 * level_idc 为 11 且 constraint_set3_flag 为 1 的 Baseline 是 level 1b（396）；带
 * bitstream_restriction 时取 Max( 1, max_dec_frame_buffering )；表里没有的 level_idc 取 16，
 * 并由出参报出（调用方据此写一行 INFO）。期望值由
 * python -I -c "print(min(8100//(22*18),16), min(32768//(120*68),16), min(396//99,16),
 * min(900//99,16), min(184320//(240*135),16))" 得出 16 4 4 9 5。
 */
static void
TestH264MarkDpbSize (void)
{
  static const struct {
    const char *Name;
    uint32_t    ConstraintFlags;
    uint32_t    LevelIdc;
    uint32_t    WidthMbs;
    uint32_t    HeightMapUnits;
    int         MaxDec; /* 负值表示不写 VUI */
    uint32_t    Want;
    uint32_t    WantUnknown;
  } k_cases[] = {
    { "h264-mark-dpb-352x288-level30",   0x00u, 30u, 22u,  18u,  -1, 16u, 0u },
    { "h264-mark-dpb-1920x1088-level40", 0x00u, 40u, 120u, 68u,  -1, 4u,  0u },
    { "h264-mark-dpb-level1b",           0x10u, 11u, 11u,  9u,   -1, 4u,  0u },
    { "h264-mark-dpb-level11",           0x00u, 11u, 11u,  9u,   -1, 9u,  0u },
    { "h264-mark-dpb-3840x2160-level51", 0x00u, 51u, 240u, 135u, -1, 5u,  0u },
    { "h264-mark-dpb-restriction2",      0x00u, 30u, 22u,  18u,  2,  2u,  0u },
    { "h264-mark-dpb-restriction0",      0x00u, 30u, 22u,  18u,  0,  1u,  0u },
    { "h264-mark-dpb-unknown-level63",   0x00u, 63u, 22u,  18u,  -1, 16u, 1u }
  };
  unsigned I;
  int Unknown = 0;
  int Ok;
  VPH_SPS Sps;

  g_why[0] = '\0';
  for (I = 0; I < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); I++) {
    Ok = 1;
    if (BuildDpbSps (66u, k_cases[I].ConstraintFlags, k_cases[I].LevelIdc, k_cases[I].WidthMbs,
                     k_cases[I].HeightMapUnits, k_cases[I].MaxDec, &Sps) == 0) {
      Expect (k_cases[I].Name, 0);
      continue;
    }
    Ok = Ok && ExpectU32 ("constraint_set3_flag", Sps.ConstraintSet3Flag,
                          (k_cases[I].ConstraintFlags & 0x10u) ? 1u : 0u);
    Ok = Ok && ExpectU32 ("bitstream_restriction_flag", Sps.BitstreamRestrictionFlag,
                          (k_cases[I].MaxDec < 0) ? 0u : 1u);
    if (k_cases[I].MaxDec >= 0) {
      Ok = Ok && ExpectU32 ("max_dec_frame_buffering", Sps.MaxDecFrameBuffering,
                            (uint32_t)k_cases[I].MaxDec);
    }
    Unknown = 0;
    Ok = Ok && ExpectU32 ("DPB size", VphDpbSizeFrames (&Sps, &Unknown), k_cases[I].Want);
    Ok = Ok && ExpectU32 ("unknown level", (uint32_t)Unknown, k_cases[I].WantUnknown);
    Expect (k_cases[I].Name, Ok);
  }
}

/* 真实 SPS 的 DPB 大小：MR1_BT_A 9、MR2_TANDBERG_E 16、HCHP1_HHI_B 12、SP1_BT_A 4。 */
static void
TestH264MarkDpbReal (void)
{
  static const struct {
    const char    *Name;
    const uint8_t *Nal;
    size_t         Bytes;
    uint32_t       Want;
  } k_cases[] = {
    { "h264-mark-dpb-mr1",    k_mr1_sps,   sizeof (k_mr1_sps),   9u  },
    { "h264-mark-dpb-mr2",    k_mr2_sps,   sizeof (k_mr2_sps),   16u },
    { "h264-mark-dpb-hchp1",  k_hchp1_sps, sizeof (k_hchp1_sps), 12u },
    { "h264-mark-dpb-sp1",    k_sp1_sps,   sizeof (k_sp1_sps),   4u  }
  };
  unsigned I;
  int Unknown = 0;
  int Ok;
  VPH_SPS Sps;

  g_why[0] = '\0';
  for (I = 0; I < (unsigned)(sizeof (k_cases) / sizeof (k_cases[0])); I++) {
    if (ReadSpsNal (k_cases[I].Nal, k_cases[I].Bytes, &Sps) != VPH_OK) {
      Expect (k_cases[I].Name, 0);
      continue;
    }
    Ok = ExpectU32 ("DPB size", VphDpbSizeFrames (&Sps, &Unknown), k_cases[I].Want);
    Ok = Ok && ExpectU32 ("unknown level", (uint32_t)Unknown, 0u);
    Expect (k_cases[I].Name, Ok);
  }
}

/* 生成一个片头并立即解码，供场图与 POC 用例复用。 */
static int
DecodeTestSlice (VPH_DPB *Dpb, const VPH_SPS *Sps, const VPH_PPS *Pps, uint8_t *Buf, size_t Cap,
                 uint8_t Header, uint32_t SliceType, uint32_t FrameNum, uint32_t FieldPicFlag,
                 uint32_t BottomFieldFlag, uint32_t IdrPicId, uint32_t PocLsb, int32_t Delta0,
                 int32_t Delta1, uint32_t SurfaceIndex, VPH_SLICE *Slice,
                 DXVA_PicParams_H264 *PicParams)
{
  DXVA_Qmatrix_H264 Qmatrix;
  DXVA_Slice_H264_Short SliceShort[1];
  int Rc;

  Rc = BuildTestSlice (Buf, Cap, Sps, Pps, Header, SliceType, FrameNum, FieldPicFlag,
                       BottomFieldFlag, IdrPicId, PocLsb, Delta0, Delta1, Slice);
  if (Rc != VPH_OK) {
    return Rc;
  }
  return VphDecodePicture (Dpb, Sps, Pps, Slice, 1u, SurfaceIndex, PicParams, &Qmatrix,
                           SliceShort, NULL);
}

/* 场图 176x144 的参考场对：IDR 顶场、底场各一次，两场并进 DPB 的同一项。 */
static int
PrepareFieldRefPair (uint8_t *Params, size_t Cap, VPH_SPS *Sps, VPH_PPS *Pps, VPH_DPB *Dpb)
{
  uint8_t Buf[128];
  VPH_SLICE Slice;
  DXVA_PicParams_H264 PicParams;
  int Rc;

  if (BuildTestParams (Params, Cap, 11u, 5u, 2u, 0u, 0u, 0u, 0, 0, 0u, 0, 0u, 4u, 2u,
                       Sps, Pps) == 0) {
    return 0;
  }
  VphDpbInit (Dpb);
  Rc = DecodeTestSlice (Dpb, Sps, Pps, Buf, sizeof (Buf), 0x65u, 2u, 0u, 1u, 0u, 0u, 0u,
                        0, 0, 0u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("field IDR top decode returned %d", Rc);
    return 0;
  }
  Rc = DecodeTestSlice (Dpb, Sps, Pps, Buf, sizeof (Buf), 0x65u, 2u, 0u, 1u, 1u, 0u, 0u,
                        0, 0, 0u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("field IDR bottom decode returned %d", Rc);
    return 0;
  }
  return 1;
}

static void
TestFieldRefPair (void)
{
  uint8_t Params[512];
  uint8_t Buf[128];
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_DPB Dpb;
  VPH_SLICE Slice;
  DXVA_PicParams_H264 PicParams;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (PrepareFieldRefPair (Params, sizeof (Params), &Sps, &Pps, &Dpb) == 0) {
    Expect ("h264-field-ref-pair", 0);
    return;
  }
  Ok = Ok && ExpectU32 ("field SPS frame_mbs_only_flag", Sps.FrameMbsOnlyFlag, 0u);
  Ok = Ok && ExpectU32 ("field SPS cropped height", Sps.Height, 144u);

  VphDpbInit (&Dpb);
  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x65u, 2u, 0u, 1u, 0u, 0u, 0u,
                        0, 0, 0u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("field IDR top decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("field top CurrPic.AssociatedFlag",
                           PicParams.CurrPic.AssociatedFlag, 0u);
    Ok = Ok && ExpectU32 ("field top field_pic_flag", PicParams.field_pic_flag, 1u);
    Ok = Ok && ExpectI32 ("field top CurrFieldOrderCnt[0]", PicParams.CurrFieldOrderCnt[0], 0);
    Ok = Ok && ExpectI32 ("field top CurrFieldOrderCnt[1]", PicParams.CurrFieldOrderCnt[1], 0);
    Ok = Ok && ExpectU32 ("field top RefFrameList[0].bPicEntry",
                           PicParams.RefFrameList[0].bPicEntry, 0xFFu);
    Ok = Ok && ExpectU32 ("field top UsedForReferenceFlags",
                           PicParams.UsedForReferenceFlags, 0u);
    Ok = Ok && ExpectU32 ("field top DPB count", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("field top DPB HasTop", Dpb.Entry[0].HasTop, 1u);
    Ok = Ok && ExpectU32 ("field top DPB HasBottom", Dpb.Entry[0].HasBottom, 0u);
    Ok = Ok && ExpectU32 ("field top DPB TopUsed", Dpb.Entry[0].TopUsed, 1u);
    Ok = Ok && ExpectU32 ("field top DPB BottomUsed", Dpb.Entry[0].BottomUsed, 0u);
    Ok = Ok && ExpectI32 ("field top DPB TopPOC", Dpb.Entry[0].TopFieldOrderCnt, 0);
    Ok = Ok && ExpectU32 ("field top DPB LastWasRefField", Dpb.LastWasRefField, 1u);
  }

  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x65u, 2u, 0u, 1u, 1u, 0u, 0u,
                        0, 0, 0u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("field IDR bottom decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("field bottom CurrPic.AssociatedFlag",
                           PicParams.CurrPic.AssociatedFlag, 1u);
    Ok = Ok && ExpectI32 ("field bottom CurrFieldOrderCnt[0]",
                           PicParams.CurrFieldOrderCnt[0], 0);
    Ok = Ok && ExpectI32 ("field bottom CurrFieldOrderCnt[1]",
                           PicParams.CurrFieldOrderCnt[1], 0);
    Ok = Ok && ExpectU32 ("field bottom RefFrameList[0].Index7Bits",
                           PicParams.RefFrameList[0].Index7Bits, 0u);
    Ok = Ok && ExpectU32 ("field bottom FrameNumList[0]", PicParams.FrameNumList[0], 0u);
    Ok = Ok && ExpectI32 ("field bottom FieldOrderCntList[0][0]",
                           PicParams.FieldOrderCntList[0][0], 0);
    Ok = Ok && ExpectI32 ("field bottom FieldOrderCntList[0][1]",
                           PicParams.FieldOrderCntList[0][1], 0);
    Ok = Ok && ExpectU32 ("field bottom UsedForReferenceFlags",
                           PicParams.UsedForReferenceFlags, 1u);
    Ok = Ok && ExpectU32 ("field bottom DPB count", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("field bottom DPB HasTop", Dpb.Entry[0].HasTop, 1u);
    Ok = Ok && ExpectU32 ("field bottom DPB HasBottom", Dpb.Entry[0].HasBottom, 1u);
    Ok = Ok && ExpectU32 ("field bottom DPB TopUsed", Dpb.Entry[0].TopUsed, 1u);
    Ok = Ok && ExpectU32 ("field bottom DPB BottomUsed", Dpb.Entry[0].BottomUsed, 1u);
    Ok = Ok && ExpectU32 ("field bottom DPB LastWasRefField", Dpb.LastWasRefField, 1u);
  }
  Expect ("h264-field-ref-pair", Ok);
}

/* 非参考场对（B）：frame_num 与上一参考场相同，不能并进参考 DPB 或改写它的 POC。 */
static void
TestFieldNonRefPair (void)
{
  uint8_t Params[512];
  uint8_t Buf[128];
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_DPB Dpb;
  VPH_SLICE Slice;
  DXVA_PicParams_H264 PicParams;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (PrepareFieldRefPair (Params, sizeof (Params), &Sps, &Pps, &Dpb) == 0) {
    Expect ("h264-field-nonref-pair", 0);
    return;
  }
  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x01u, 1u, 0u, 1u, 0u, 0u, 0u,
                        0, 0, 2u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("field B top decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("field B top RefPicFlag", PicParams.RefPicFlag, 0u);
    Ok = Ok && ExpectU32 ("field B top CurrPic.AssociatedFlag",
                           PicParams.CurrPic.AssociatedFlag, 0u);
    Ok = Ok && ExpectI32 ("field B top CurrFieldOrderCnt[0]",
                           PicParams.CurrFieldOrderCnt[0], -1);
    Ok = Ok && ExpectI32 ("field B top CurrFieldOrderCnt[1]",
                           PicParams.CurrFieldOrderCnt[1], 0);
    Ok = Ok && ExpectU32 ("field B top RefFrameList[0].Index7Bits",
                           PicParams.RefFrameList[0].Index7Bits, 0u);
    Ok = Ok && ExpectI32 ("field B top FieldOrderCntList[0][0]",
                           PicParams.FieldOrderCntList[0][0], 0);
    Ok = Ok && ExpectI32 ("field B top FieldOrderCntList[0][1]",
                           PicParams.FieldOrderCntList[0][1], 0);
    Ok = Ok && ExpectU32 ("field B top UsedForReferenceFlags",
                           PicParams.UsedForReferenceFlags, 3u);
    Ok = Ok && ExpectU32 ("field B top DPB count", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("field B top DPB surface", Dpb.Entry[0].SurfaceIndex, 0u);
    Ok = Ok && ExpectI32 ("field B top DPB TopPOC", Dpb.Entry[0].TopFieldOrderCnt, 0);
    Ok = Ok && ExpectI32 ("field B top DPB BottomPOC", Dpb.Entry[0].BottomFieldOrderCnt, 0);
    Ok = Ok && ExpectU32 ("field B top DPB LastWasRefField", Dpb.LastWasRefField, 0u);
  }

  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x01u, 1u, 0u, 1u, 1u, 0u, 0u,
                        0, 0, 2u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("field B bottom decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("field B bottom CurrPic.AssociatedFlag",
                           PicParams.CurrPic.AssociatedFlag, 1u);
    Ok = Ok && ExpectI32 ("field B bottom CurrFieldOrderCnt[0]",
                           PicParams.CurrFieldOrderCnt[0], 0);
    Ok = Ok && ExpectI32 ("field B bottom CurrFieldOrderCnt[1]",
                           PicParams.CurrFieldOrderCnt[1], -1);
    Ok = Ok && ExpectU32 ("field B bottom RefFrameList[0].Index7Bits",
                           PicParams.RefFrameList[0].Index7Bits, 0u);
    Ok = Ok && ExpectI32 ("field B bottom FieldOrderCntList[0][1]",
                           PicParams.FieldOrderCntList[0][1], 0);
    Ok = Ok && ExpectU32 ("field B bottom UsedForReferenceFlags",
                           PicParams.UsedForReferenceFlags, 3u);
    Ok = Ok && ExpectU32 ("field B bottom DPB count", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("field B bottom DPB surface", Dpb.Entry[0].SurfaceIndex, 0u);
    Ok = Ok && ExpectI32 ("field B bottom DPB TopPOC", Dpb.Entry[0].TopFieldOrderCnt, 0);
    Ok = Ok && ExpectI32 ("field B bottom DPB BottomPOC",
                           Dpb.Entry[0].BottomFieldOrderCnt, 0);
  }
  Expect ("h264-field-nonref-pair", Ok);
}

/* 上一场非参考、下一场参考：参考底场新建一项，不并进更早的参考场对。 */
static void
TestFieldSingleRef (void)
{
  uint8_t Params[512];
  uint8_t Buf[128];
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_DPB Dpb;
  VPH_SLICE Slice;
  DXVA_PicParams_H264 PicParams;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (PrepareFieldRefPair (Params, sizeof (Params), &Sps, &Pps, &Dpb) == 0) {
    Expect ("h264-field-single-ref", 0);
    return;
  }
  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x01u, 1u, 0u, 1u, 0u, 0u, 0u,
                        0, 0, 2u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("single-ref non-reference top decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("single-ref nonref top DPB count", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("single-ref nonref top LastWasRefField",
                           Dpb.LastWasRefField, 0u);
  }

  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x41u, 0u, 0u, 1u, 1u, 0u, 0u,
                        0, 0, 3u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("single reference bottom decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("single-ref bottom CurrPic.AssociatedFlag",
                           PicParams.CurrPic.AssociatedFlag, 1u);
    Ok = Ok && ExpectI32 ("single-ref bottom CurrFieldOrderCnt[0]",
                           PicParams.CurrFieldOrderCnt[0], 0);
    Ok = Ok && ExpectI32 ("single-ref bottom CurrFieldOrderCnt[1]",
                           PicParams.CurrFieldOrderCnt[1], 0);
    Ok = Ok && ExpectU32 ("single-ref bottom RefFrameList[0].Index7Bits",
                           PicParams.RefFrameList[0].Index7Bits, 0u);
    Ok = Ok && ExpectU32 ("single-ref bottom UsedForReferenceFlags",
                           PicParams.UsedForReferenceFlags, 3u);
    Ok = Ok && ExpectU32 ("single-ref bottom DPB count", Dpb.Count, 2u);
    Ok = Ok && ExpectU32 ("single-ref first DPB surface", Dpb.Entry[0].SurfaceIndex, 0u);
    Ok = Ok && ExpectI32 ("single-ref first DPB top POC", Dpb.Entry[0].TopFieldOrderCnt, 0);
    Ok = Ok && ExpectI32 ("single-ref first DPB bottom POC",
                           Dpb.Entry[0].BottomFieldOrderCnt, 0);
    Ok = Ok && ExpectU32 ("single-ref second DPB surface", Dpb.Entry[1].SurfaceIndex, 3u);
    Ok = Ok && ExpectU32 ("single-ref second DPB HasTop", Dpb.Entry[1].HasTop, 0u);
    Ok = Ok && ExpectU32 ("single-ref second DPB HasBottom", Dpb.Entry[1].HasBottom, 1u);
    Ok = Ok && ExpectU32 ("single-ref second DPB TopUsed", Dpb.Entry[1].TopUsed, 0u);
    Ok = Ok && ExpectU32 ("single-ref second DPB BottomUsed", Dpb.Entry[1].BottomUsed, 1u);
    Ok = Ok && ExpectU32 ("single-ref second DPB LastWasRefField",
                           Dpb.LastWasRefField, 1u);
  }
  Expect ("h264-field-single-ref", Ok);
}

/* ---- 参考标记与不存在帧：参考 DPB 的扩展（h264-dpb-*） ------------------------------------------ */

/*
 * 写一份本组用例的 SPS 与 PPS 并读回：POC 类型 0、log2_max_frame_num_minus4 与
 * log2_max_pic_order_cnt_lsb_minus4 都是 0（MaxFrameNum 与 MaxPicOrderCntLsb 都是 16）、
 * 176 × 144（宽 11 个宏块、高 9 个宏块行）；max_num_ref_frames、gaps_in_frame_num_value_allowed_flag
 * 与帧图还是场图由参数给出。参考表修改与加权表都不出现，PPS 的几个present_flag 全为 0。
 */
static int
BuildDpbParams (uint32_t MaxRef, uint32_t Gaps, uint32_t FrameMbsOnly, VPH_SPS *Sps, VPH_PPS *Pps)
{
  VPG_WRITER W;
  uint8_t    Buf[256];
  unsigned   Count = 0;

  VpgInit (&W, Buf, sizeof (Buf));
  VpgBeginNal (&W, 0x67u);
  VpgPutBits (&W, 66u, 8);  /* profile_idc：Baseline */
  VpgPutBits (&W, 0u, 8);   /* constraint_set0～5 */
  VpgPutBits (&W, 40u, 8);  /* level_idc */
  VpgPutUe (&W, 0u);        /* seq_parameter_set_id */
  VpgPutUe (&W, 0u);        /* log2_max_frame_num_minus4 */
  VpgPutUe (&W, 0u);        /* pic_order_cnt_type：0 */
  VpgPutUe (&W, 0u);        /* log2_max_pic_order_cnt_lsb_minus4 */
  VpgPutUe (&W, MaxRef);    /* max_num_ref_frames */
  VpgPutBits (&W, Gaps, 1); /* gaps_in_frame_num_value_allowed_flag */
  VpgPutUe (&W, 10u);       /* pic_width_in_mbs_minus1 */
  VpgPutUe (&W, 8u);        /* pic_height_in_map_units_minus1 */
  VpgPutBits (&W, FrameMbsOnly, 1);
  if (FrameMbsOnly == 0u) {
    VpgPutBits (&W, 0u, 1); /* mb_adaptive_frame_field_flag */
  }
  VpgPutBits (&W, 1u, 1);   /* direct_8x8_inference_flag */
  VpgPutBits (&W, 0u, 1);   /* frame_cropping_flag */
  VpgPutBits (&W, 0u, 1);   /* vui_parameters_present_flag */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  VpgWritePps (&W, NULL);
  if ((W.Overflow != 0) || (VpgEndNal (&W) != VPG_OK)) {
    Why ("the DPB test parameter sets do not fit in %u bytes", (unsigned)sizeof (Buf));
    return 0;
  }
  memset (Sps, 0, sizeof (*Sps));
  memset (Pps, 0, sizeof (*Pps));
  return ParsePictureStream (Buf, W.Len, Sps, Pps, NULL, 0u, &Count);
}

/*
 * 一组用例里的一张图像（解码序）。Header 是 NAL 头字节：0x65 是 IDR 参考片、0x41 是非 IDR 参考片、
 * 0x01 是非参考片；片类型由 NAL 头推出（类型 5 写 I 片、其余写 P 片）。Ops 为 NULL 时写
 * adaptive_ref_pic_marking_mode_flag 0，否则按 Ops、Args 写整份命令表（两个操作数的次序见
 * VPH_MARKING_CMD）。Surface 是这一张分到的表面号，互补场对的两场用同一个号。
 */
typedef struct {
  const char     *Name;
  uint32_t        Header;
  uint32_t        FrameNum;
  uint32_t        PocLsb;
  uint32_t        FieldPic;
  uint32_t        BottomField;
  uint32_t        LongTermRefFlag;
  const uint32_t *Ops;
  const uint32_t (*Args)[2];
  uint32_t        Surface;
} DPB_PIC;

/* 写一张用例图像的片头并读回，命令表由新入口读出。返回片头入口的返回码。 */
static int
BuildDpbSlice (uint8_t *Buf, size_t Cap, const VPH_SPS *Sps, const VPH_PPS *Pps, const DPB_PIC *Pic,
               VPH_SLICE *Slice, VPH_MARKING *Marking)
{
  VPG_WRITER W;
  uint32_t   NalType = Pic->Header & 0x1Fu;
  uint32_t   SliceType = (NalType == 5u) ? 2u : 0u;
  uint32_t   I;

  VpgInit (&W, Buf, Cap);
  VpgBeginNal (&W, (uint8_t)Pic->Header);
  VpgPutUe (&W, 0u); /* first_mb_in_slice */
  VpgPutUe (&W, SliceType);
  VpgPutUe (&W, 0u); /* pic_parameter_set_id */
  VpgPutBits (&W, Pic->FrameNum, Sps->Log2MaxFrameNumMinus4 + 4u);
  if (Sps->FrameMbsOnlyFlag == 0u) {
    VpgPutBits (&W, Pic->FieldPic, 1);
    if (Pic->FieldPic != 0u) {
      VpgPutBits (&W, Pic->BottomField, 1);
    }
  }
  if (NalType == 5u) {
    VpgPutUe (&W, 0u); /* idr_pic_id */
  }
  VpgPutBits (&W, Pic->PocLsb, Sps->Log2MaxPicOrderCntLsbMinus4 + 4u);
  if (SliceType == 0u) {
    VpgPutBits (&W, 0u, 1); /* num_ref_idx_active_override_flag */
    VpgPutBits (&W, 0u, 1); /* ref_pic_list_modification_flag_l0 */
  }
  if (NalType == 5u) {
    VpgPutBits (&W, 0u, 1);                  /* no_output_of_prior_pics_flag */
    VpgPutBits (&W, Pic->LongTermRefFlag, 1); /* long_term_reference_flag */
  } else if (((Pic->Header >> 5) & 3u) != 0u) {
    if (Pic->Ops == NULL) {
      VpgPutBits (&W, 0u, 1); /* adaptive_ref_pic_marking_mode_flag */
    } else {
      VpgPutBits (&W, 1u, 1);
      for (I = 0; I < VPH_MAX_MARKING; I++) {
        VpgPutUe (&W, Pic->Ops[I]);
        if (Pic->Ops[I] == 0u) {
          break;
        }
        if ((Pic->Ops[I] == 1u) || (Pic->Ops[I] == 2u) || (Pic->Ops[I] == 3u) ||
            (Pic->Ops[I] == 4u)) {
          VpgPutUe (&W, Pic->Args[I][0]);
        }
        if ((Pic->Ops[I] == 3u) || (Pic->Ops[I] == 6u)) {
          VpgPutUe (&W, Pic->Args[I][1]);
        }
      }
    }
  }
  VpgPutSe (&W, 0);  /* slice_qp_delta */
  VpgPutUe (&W, 1u); /* disable_deblocking_filter_idc */
  VpgTrailingBits (&W);
  if ((W.Overflow != 0) || (VpgEndNal (&W) != VPG_OK)) {
    Why ("the DPB test slice does not fit in %u bytes", (unsigned)Cap);
    return VPH_ERR_SMALL;
  }
  return ReadSliceNal (Buf, W.Len, Sps, Pps, 0u, Slice, Marking);
}

/*
 * 用例用的表面号分配（给 8.2.5.2 的不存在帧）：号取 2 × frame_num + 1，与用例里当前图的偶数号
 * 不会撞上，同一段码流里也不重复。
 */
static int
DpbPickSurface (void *Ctx, uint32_t FrameNum, uint32_t *SurfaceIndex)
{
  (void)Ctx;
  if (FrameNum > 60u) {
    return VPH_ERR_RANGE;
  }
  *SurfaceIndex = (2u * FrameNum) + 1u;
  return VPH_OK;
}

/* 解用例里的一张图：返回入口的返回码，出参写 Info 与填好的 DXVA 两结构。 */
static int
DpbStep (VPH_DPB *Dpb, const VPH_SPS *Sps, const VPH_PPS *Pps, const DPB_PIC *Pic,
         DXVA_PicParams_H264 *Params, VPH_PICTURE_INFO *Info)
{
  uint8_t               Buf[128];
  VPH_SLICE             Slice;
  VPH_MARKING           Marking;
  DXVA_Qmatrix_H264     Qm;
  DXVA_Slice_H264_Short Short[1];
  int                   Rc;

  memset (&Slice, 0, sizeof (Slice));
  memset (&Marking, 0, sizeof (Marking));
  memset (Params, 0, sizeof (*Params));
  memset (Info, 0, sizeof (*Info));
  Rc = BuildDpbSlice (Buf, sizeof (Buf), Sps, Pps, Pic, &Slice, &Marking);
  if (Rc != VPH_OK) {
    Why ("%s: the built slice header returned %d", Pic->Name, Rc);
    return Rc;
  }
  return VphDecodePictureEx (Dpb, Sps, Pps, &Slice, 1u, Pic->Surface, &Marking, DpbPickSurface, NULL,
                             Params, &Qm, Short, Info);
}

/*
 * 参考 DPB 的短期集合与长期表，写成 dpb_ref.py 的 dpb-cases.txt 的原样："st=[0,2] lt=[0:0]"
 * （短期按 frame_num 升序，长期按 LongTermFrameIdx 升序，每项"下标:frame_num"）。两场一场短期、
 * 一场长期的项只进 lt 一项。
 */
static int
ExpectDpbState (const VPH_DPB *Dpb, const char *Want)
{
  uint32_t St[VPH_MAX_DPB];
  uint32_t LtIdx[VPH_MAX_DPB];
  uint32_t LtFn[VPH_MAX_DPB];
  uint32_t StCount = 0;
  uint32_t LtCount = 0;
  uint32_t I;
  uint32_t K;
  char     Got[256];
  size_t   Pos = 0u;

  for (I = 0; I < Dpb->Count; I++) {
    const VPH_DPB_ENTRY *Entry = &Dpb->Entry[I];

    if (VphEntryIsUsed (Entry) == 0) {
      continue;
    }
    if (Entry->IsLongTerm != 0u) {
      K = LtCount;
      while ((K > 0u) && (LtIdx[K - 1u] > Entry->LongTermFrameIdx)) {
        LtIdx[K] = LtIdx[K - 1u];
        LtFn[K]  = LtFn[K - 1u];
        K--;
      }
      LtIdx[K] = Entry->LongTermFrameIdx;
      LtFn[K]  = Entry->FrameNum;
      LtCount++;
    } else {
      K = StCount;
      while ((K > 0u) && (St[K - 1u] > Entry->FrameNum)) {
        St[K] = St[K - 1u];
        K--;
      }
      St[K] = Entry->FrameNum;
      StCount++;
    }
  }
  Got[0] = '\0';
  Pos = (size_t)snprintf (Got, sizeof (Got), "st=[");
  for (I = 0; I < StCount; I++) {
    Pos += (size_t)snprintf (Got + Pos, sizeof (Got) - Pos, "%s%u", (I > 0u) ? "," : "",
                             (unsigned)St[I]);
  }
  Pos += (size_t)snprintf (Got + Pos, sizeof (Got) - Pos, "] lt=[");
  for (I = 0; I < LtCount; I++) {
    Pos += (size_t)snprintf (Got + Pos, sizeof (Got) - Pos, "%s%u:%u", (I > 0u) ? "," : "",
                             (unsigned)LtIdx[I], (unsigned)LtFn[I]);
  }
  (void)snprintf (Got + Pos, sizeof (Got) - Pos, "]");
  if (strcmp (Got, Want) != 0) {
    Why ("the DPB state is %s, expected %s", Got, Want);
    return 0;
  }
  return 1;
}

/*
 * 按次序解一组图像，每一步之后比参考 DPB 的状态。Wants[I] 是第 I 张解完之后的期望，格式见
 * ExpectDpbState。参数集相同（max_num_ref_frames、跳号、帧图或场图相同）。
 */
static void
RunDpbCase (const char *Name, uint32_t MaxRef, uint32_t Gaps, uint32_t FrameMbsOnly,
            const DPB_PIC *Pics, const char *const *Wants, unsigned Count)
{
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info;
  unsigned            I;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (MaxRef, Gaps, FrameMbsOnly, &Sps, &Pps) == 0) {
    Expect (Name, 0);
    return;
  }
  VphDpbInit (&Dpb);
  for (I = 0; (I < Count) && (Ok != 0); I++) {
    Rc = DpbStep (&Dpb, &Sps, &Pps, &Pics[I], &Params, &Info);
    if (Rc != VPH_OK) {
      Why ("%s: %s returned %d, expected %d (%s)", Name, Pics[I].Name, Rc, VPH_OK, g_why);
      Ok = 0;
      break;
    }
    if (ExpectDpbState (&Dpb, Wants[I]) == 0) {
      Why ("%s: %s: %s", Name, Pics[I].Name, g_why);
      Ok = 0;
    }
  }
  Expect (Name, Ok);
}

/* 8.2.5.4.1 命令 1：fn 3 用命令 1(1)（picNumX = 1，指 fn 1）把 fn 1 标为不再被参考。 */
static void
TestH264DpbMmco1 (void)
{
  static const uint32_t k_ops[] = { 1u, 0u };
  static const uint32_t k_args[][2] = { { 1u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 2u, 0u, 0u, 0u, NULL, NULL, 2u },
    { "c", 0x41u, 2u, 4u, 0u, 0u, 0u, NULL, NULL, 4u },
    { "d", 0x41u, 3u, 6u, 0u, 0u, 0u, k_ops, k_args, 6u },
    { "e", 0x41u, 4u, 8u, 0u, 0u, 0u, NULL, NULL, 8u }
  };
  static const char *const k_wants[] = {
    "st=[0] lt=[]", "st=[0,1] lt=[]", "st=[0,1,2] lt=[]", "st=[0,2,3] lt=[]", "st=[2,3,4] lt=[]"
  };

  RunDpbCase ("h264-dpb-mmco1", 3u, 0u, 1u, k_pics, k_wants, 5u);
}

/*
 * 8.2.5.4.3 命令 3 与 8.2.5.4.2 命令 2：c 先用命令 4(2) 把 MaxLongTermFrameIdx 定为 1，再用
 * 命令 3(1,0) 把 fn 0 记为长期下标 0；d 用命令 3(0,1) 把 fn 2 记为长期下标 1；e 用命令 2(0) 取消
 * 长期下标 0 的那一帧；f 走滑动窗口。
 */
static void
TestH264DpbMmco3Mmco2 (void)
{
  static const uint32_t k_ops_c[] = { 4u, 3u, 0u };
  static const uint32_t k_args_c[][2] = { { 2u, 0u }, { 1u, 0u }, { 0u, 0u } };
  static const uint32_t k_ops_d[] = { 3u, 0u };
  static const uint32_t k_args_d[][2] = { { 0u, 1u }, { 0u, 0u } };
  static const uint32_t k_ops_e[] = { 2u, 0u };
  static const uint32_t k_args_e[][2] = { { 0u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 2u, 0u, 0u, 0u, NULL, NULL, 2u },
    { "c", 0x41u, 2u, 4u, 0u, 0u, 0u, k_ops_c, k_args_c, 4u },
    { "d", 0x41u, 3u, 6u, 0u, 0u, 0u, k_ops_d, k_args_d, 6u },
    { "e", 0x41u, 4u, 8u, 0u, 0u, 0u, k_ops_e, k_args_e, 8u },
    { "f", 0x41u, 5u, 10u, 0u, 0u, 0u, NULL, NULL, 10u }
  };
  static const char *const k_wants[] = {
    "st=[0] lt=[]", "st=[0,1] lt=[]", "st=[1,2] lt=[0:0]", "st=[1,3] lt=[0:0,1:2]",
    "st=[1,3,4] lt=[1:2]", "st=[3,4,5] lt=[1:2]"
  };

  RunDpbCase ("h264-dpb-mmco3-mmco2", 4u, 0u, 1u, k_pics, k_wants, 6u);
}

/*
 * 8.2.5.4.4 命令 4 与 8.2.5.4.6 命令 6：b 用命令 4(3) 把 MaxLongTermFrameIdx 定为 2、命令 3(0,2)
 * 把 fn 0 记为长期下标 2；c 用命令 6(1) 把本张记成长期下标 1；d 用命令 4(2) 取消下标 2；e 用
 * 命令 4(0) 取"没有长期下标"，长期参考全部取消。
 */
static void
TestH264DpbMmco4 (void)
{
  static const uint32_t k_ops_b[] = { 4u, 3u, 0u };
  static const uint32_t k_args_b[][2] = { { 3u, 0u }, { 0u, 2u }, { 0u, 0u } };
  static const uint32_t k_ops_c[] = { 6u, 0u };
  static const uint32_t k_args_c[][2] = { { 0u, 1u }, { 0u, 0u } };
  static const uint32_t k_ops_d[] = { 4u, 0u };
  static const uint32_t k_args_d[][2] = { { 2u, 0u }, { 0u, 0u } };
  static const uint32_t k_ops_e[] = { 4u, 0u };
  static const uint32_t k_args_e[][2] = { { 0u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 2u, 0u, 0u, 0u, k_ops_b, k_args_b, 2u },
    { "c", 0x41u, 2u, 4u, 0u, 0u, 0u, k_ops_c, k_args_c, 4u },
    { "d", 0x41u, 3u, 6u, 0u, 0u, 0u, k_ops_d, k_args_d, 6u },
    { "e", 0x41u, 4u, 8u, 0u, 0u, 0u, k_ops_e, k_args_e, 8u }
  };
  static const char *const k_wants[] = {
    "st=[0] lt=[]", "st=[1] lt=[2:0]", "st=[1] lt=[1:2,2:0]", "st=[1,3] lt=[1:2]", "st=[1,3,4] lt=[]"
  };

  RunDpbCase ("h264-dpb-mmco4", 4u, 0u, 1u, k_pics, k_wants, 5u);
}

/* 8.2.5.4.6 命令 6 的替换：IDR 带 long_term_reference_flag 1 占长期下标 0，c 用命令 6(0) 顶掉它。 */
static void
TestH264DpbMmco6Replace (void)
{
  static const uint32_t k_ops[] = { 6u, 0u };
  static const uint32_t k_args[][2] = { { 0u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 1u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 2u, 0u, 0u, 0u, NULL, NULL, 2u },
    { "c", 0x41u, 2u, 4u, 0u, 0u, 0u, k_ops, k_args, 4u },
    { "d", 0x41u, 3u, 6u, 0u, 0u, 0u, NULL, NULL, 6u }
  };
  static const char *const k_wants[] = {
    "st=[] lt=[0:0]", "st=[1] lt=[0:0]", "st=[1] lt=[0:2]", "st=[1,3] lt=[0:2]"
  };

  RunDpbCase ("h264-dpb-mmco6-replace", 3u, 0u, 1u, k_pics, k_wants, 4u);
}

/*
 * 8.2.5.4.5 命令 5 与之后的 POC（第 8.2.1 节末段、第 8.2.1.1 节）：d 含命令 5，两场 POC 归零、
 * frame_num 记 0、PrevRefFrameNum 取 0；e 的 POC 从归零之后的 prevPicOrderCntLsb 起算。
 */
static void
TestH264DpbMmco5 (void)
{
  static const uint32_t k_ops[] = { 5u, 0u };
  static const uint32_t k_args[][2] = { { 0u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 8u, 0u, 0u, 0u, NULL, NULL, 2u },
    { "c", 0x01u, 2u, 4u, 0u, 0u, 0u, NULL, NULL, 4u },
    { "d", 0x41u, 2u, 12u, 0u, 0u, 0u, k_ops, k_args, 6u },
    { "e", 0x41u, 1u, 4u, 0u, 0u, 0u, NULL, NULL, 8u },
    { "f", 0x01u, 2u, 2u, 0u, 0u, 0u, NULL, NULL, 10u }
  };
  static const char *const k_wants[] = {
    "st=[0] lt=[]", "st=[0,1] lt=[]", "st=[0,1] lt=[]", "st=[0] lt=[]", "st=[0,1] lt=[]",
    "st=[0,1] lt=[]"
  };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info[6];
  unsigned            I;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (2u, 0u, 1u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-mmco5", 0);
    return;
  }
  VphDpbInit (&Dpb);
  for (I = 0; I < 6u; I++) {
    Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[I], &Params, &Info[I]);
    if (Rc != VPH_OK) {
      Why ("%s returned %d, expected %d", k_pics[I].Name, Rc, VPH_OK);
      Ok = 0;
      break;
    }
    if (ExpectDpbState (&Dpb, k_wants[I]) == 0) {
      Why ("%s: %s", k_pics[I].Name, g_why);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("d has MMCO5", Info[3].HasMmco5, 1u);
    Ok = Ok && ExpectI32 ("d POC after the reset", Info[3].TopFieldOrderCnt, 0);
    Ok = Ok && ExpectI32 ("d bottom POC after the reset", Info[3].BottomFieldOrderCnt, 0);
    Ok = Ok && ExpectI32 ("e POC from the reset values", Info[4].TopFieldOrderCnt, 4);
    Ok = Ok && ExpectU32 ("e has no MMCO5", Info[4].HasMmco5, 0u);
    Ok = Ok && ExpectU32 ("d released the surfaces of a and b",
                          (Info[3].UnusedCount == 2u) ? 1u : 0u, 1u);
  }
  Expect ("h264-dpb-mmco5", Ok);
}

/* 8.2.5.2 跳号：fn 4 之前缺 fn 2、3，两张都不存在帧都进参考 DPB，fn 2 被滑动窗口移出。 */
static void
TestH264DpbGap (void)
{
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 2u, 0u, 0u, 0u, NULL, NULL, 2u },
    { "c", 0x41u, 4u, 8u, 0u, 0u, 0u, NULL, NULL, 4u },
    { "d", 0x41u, 5u, 10u, 0u, 0u, 0u, NULL, NULL, 6u }
  };
  static const char *const k_wants[] = { "st=[0] lt=[]", "st=[0,1] lt=[]", "st=[3,4] lt=[]",
                                        "st=[4,5] lt=[]" };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info[4];
  unsigned            I;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (2u, 1u, 1u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-gap", 0);
    return;
  }
  VphDpbInit (&Dpb);
  for (I = 0; I < 4u; I++) {
    Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[I], &Params, &Info[I]);
    if (Rc != VPH_OK) {
      Why ("%s returned %d, expected %d", k_pics[I].Name, Rc, VPH_OK);
      Ok = 0;
      break;
    }
    if (ExpectDpbState (&Dpb, k_wants[I]) == 0) {
      Why ("%s: %s", k_pics[I].Name, g_why);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("new non-existing frames", Info[2].NewNonExistingCount, 2u);
    Ok = Ok && ExpectU32 ("first non-existing frame", Info[2].NewNonExistingFrameNum[0], 2u);
    Ok = Ok && ExpectU32 ("second non-existing frame", Info[2].NewNonExistingFrameNum[1], 3u);
    Ok = Ok && ExpectU32 ("first non-existing surface", Info[2].NewNonExistingSurface[0], 5u);
    Ok = Ok && ExpectU32 ("second non-existing surface", Info[2].NewNonExistingSurface[1], 7u);
    Ok = Ok && ExpectU32 ("the frame after the gap adds none", Info[3].NewNonExistingCount, 0u);
  }
  Expect ("h264-dpb-gap", Ok);
}

/* 8.2.5.2 的式 7-26 绕过 MaxFrameNum：fn 14 之前缺 13 帧、fn 1 之前缺 fn 15 与 fn 0。 */
static void
TestH264DpbGapWrap (void)
{
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 14u, 2u, 0u, 0u, 0u, NULL, NULL, 2u },
    { "c", 0x41u, 1u, 6u, 0u, 0u, 0u, NULL, NULL, 4u }
  };
  static const char *const k_wants[] = { "st=[0] lt=[]", "st=[12,13,14] lt=[]", "st=[0,1,15] lt=[]" };

  RunDpbCase ("h264-dpb-gap-wrap", 3u, 1u, 1u, k_pics, k_wants, 3u);
}

/*
 * gaps_in_frame_num_value_allowed_flag 为 0 时的跳号：返回 VPH_ERR_GAP，出参写 frame_num 与
 * PrevRefFrameNum（第 7.4.3 节 b 款、第 8.2.5.2 节的 NOTE 2）。
 */
static void
TestH264DpbGapRejected (void)
{
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 2u, 0u, 0u, 0u, NULL, NULL, 2u },
    { "c", 0x41u, 4u, 8u, 0u, 0u, 0u, NULL, NULL, 4u }
  };
  static const char *const k_wants[] = { "st=[0] lt=[]", "st=[0,1] lt=[]" };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (2u, 0u, 1u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-gap-rejected", 0);
    return;
  }
  VphDpbInit (&Dpb);
  Ok = Ok && (ExpectDpbState (&Dpb, "st=[] lt=[]") != 0);
  Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[0], &Params, &Info);
  Ok = Ok && ExpectU32 ("first picture return code", (uint32_t)Rc, VPH_OK);
  Ok = Ok && (ExpectDpbState (&Dpb, k_wants[0]) != 0);
  Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[1], &Params, &Info);
  Ok = Ok && ExpectU32 ("second picture return code", (uint32_t)Rc, VPH_OK);
  Ok = Ok && (ExpectDpbState (&Dpb, k_wants[1]) != 0);
  Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[2], &Params, &Info);
  Ok = Ok && ExpectU32 ("gap return code", (uint32_t)Rc, VPH_ERR_GAP);
  Ok = Ok && ExpectU32 ("gap frame_num", Info.GapFrameNum, 4u);
  Ok = Ok && ExpectU32 ("gap PrevRefFrameNum", Info.GapPrevRefFrameNum, 1u);
  Ok = Ok && (ExpectDpbState (&Dpb, "st=[0,1] lt=[]") != 0);
  Expect ("h264-dpb-gap-rejected", Ok);
}

/*
 * 8.2.5.4.1 的约束：命令 1 指的图像不在参考 DPB 里时返回 VPH_ERR_STATE，出参写命令号、picNumX
 * 与 frame_num（consistency 码流合规，找不到说明探针的 DPB 与码流不一致）。
 */
static void
TestH264DpbMarkNotFound (void)
{
  static const uint32_t k_ops[] = { 1u, 0u };
  static const uint32_t k_args[][2] = { { 5u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 2u, 0u, 0u, 0u, k_ops, k_args, 2u }
  };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (3u, 0u, 1u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-mark-not-found", 0);
    return;
  }
  VphDpbInit (&Dpb);
  Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[0], &Params, &Info);
  Ok = Ok && ExpectU32 ("IDR return code", (uint32_t)Rc, VPH_OK);
  Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[1], &Params, &Info);
  Ok = Ok && ExpectU32 ("marking return code", (uint32_t)Rc, VPH_ERR_STATE);
  Ok = Ok && ExpectU32 ("marking command", Info.ErrorOp, 1u);
  Ok = Ok && ExpectI32 ("picNumX", Info.ErrorPicNum, -5);
  Ok = Ok && ExpectU32 ("marking frame_num", Info.ErrorFrameNum, 1u);
  Expect ("h264-dpb-mark-not-found", Ok);
}

/*
 * DXVA 的填法（第 8.2.4 节、库的 DXVA 结构说明）：长期参考的 FrameNumList 填 LongTermFrameIdx、
 * AssociatedFlag 置位；不存在帧的位与非存在的 frame_num。参考表按参考 DPB 的项次序填。
 */
static void
TestH264DpbDxvaLong (void)
{
  static const uint32_t k_ops_c[] = { 4u, 3u, 0u };
  static const uint32_t k_args_c[][2] = { { 2u, 0u }, { 1u, 0u }, { 0u, 0u } };
  static const uint32_t k_ops_d[] = { 3u, 0u };
  static const uint32_t k_args_d[][2] = { { 0u, 1u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 2u, 0u, 0u, 0u, NULL, NULL, 2u },
    { "c", 0x41u, 2u, 4u, 0u, 0u, 0u, k_ops_c, k_args_c, 4u },
    { "d", 0x41u, 3u, 6u, 0u, 0u, 0u, k_ops_d, k_args_d, 6u },
    { "e", 0x41u, 4u, 8u, 0u, 0u, 0u, NULL, NULL, 8u }
  };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info;
  unsigned            I;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (4u, 0u, 1u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-dxva-long", 0);
    return;
  }
  VphDpbInit (&Dpb);
  for (I = 0; I < 5u; I++) {
    Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[I], &Params, &Info);
    if (Rc != VPH_OK) {
      Why ("%s returned %d, expected %d", k_pics[I].Name, Rc, VPH_OK);
      Ok = 0;
      break;
    }
  }
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("RefFrameList[0] surface", Params.RefFrameList[0].Index7Bits, 0u);
    Ok = Ok && ExpectU32 ("RefFrameList[0] AssociatedFlag", Params.RefFrameList[0].AssociatedFlag, 1u);
    Ok = Ok && ExpectU32 ("RefFrameList[0] FrameNumList", Params.FrameNumList[0], 0u);
    Ok = Ok && ExpectU32 ("RefFrameList[1] AssociatedFlag", Params.RefFrameList[1].AssociatedFlag, 0u);
    Ok = Ok && ExpectU32 ("RefFrameList[1] FrameNumList", Params.FrameNumList[1], 1u);
    Ok = Ok && ExpectU32 ("RefFrameList[2] AssociatedFlag", Params.RefFrameList[2].AssociatedFlag, 1u);
    Ok = Ok && ExpectU32 ("RefFrameList[2] FrameNumList", Params.FrameNumList[2], 1u);
    Ok = Ok && ExpectU32 ("RefFrameList[3] AssociatedFlag", Params.RefFrameList[3].AssociatedFlag, 0u);
    Ok = Ok && ExpectU32 ("RefFrameList[3] FrameNumList", Params.FrameNumList[3], 3u);
    Ok = Ok && ExpectU32 ("RefFrameList[4] is free", Params.RefFrameList[4].bPicEntry, 0xFFu);
    Ok = Ok && ExpectU32 ("UsedForReferenceFlags", Params.UsedForReferenceFlags, 0xFFu);
    Ok = Ok && ExpectU32 ("NonExistingFrameFlags", Params.NonExistingFrameFlags, 0u);
  }
  Expect ("h264-dpb-dxva-long", Ok);
}

/*
 * DXVA 里的不存在帧：位图对应 RefFrameList 的项，两项 POC 为 0。参考表取标记之前的参考 DPB
 * （第 8.2.4 节在 8.2.5 之前），因此 fn 2 与 fn 3 都还在表里；fn 2 是滑动窗口在标记那一步才移走的。
 */
static void
TestH264DpbDxvaNonexisting (void)
{
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 0u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 1u, 2u, 0u, 0u, 0u, NULL, NULL, 2u },
    { "c", 0x41u, 4u, 8u, 0u, 0u, 0u, NULL, NULL, 4u }
  };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info;
  unsigned            I;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (2u, 1u, 1u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-dxva-nonexisting", 0);
    return;
  }
  VphDpbInit (&Dpb);
  for (I = 0; I < 3u; I++) {
    Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[I], &Params, &Info);
    if (Rc != VPH_OK) {
      Why ("%s returned %d, expected %d", k_pics[I].Name, Rc, VPH_OK);
      Ok = 0;
      break;
    }
  }
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("RefFrameList[0] FrameNumList", Params.FrameNumList[0], 2u);
    Ok = Ok && ExpectU32 ("RefFrameList[0] surface", Params.RefFrameList[0].Index7Bits, 5u);
    Ok = Ok && ExpectU32 ("RefFrameList[0] AssociatedFlag", Params.RefFrameList[0].AssociatedFlag, 0u);
    Ok = Ok && ExpectI32 ("RefFrameList[0] top POC", Params.FieldOrderCntList[0][0], 0);
    Ok = Ok && ExpectI32 ("RefFrameList[0] bottom POC", Params.FieldOrderCntList[0][1], 0);
    Ok = Ok && ExpectU32 ("RefFrameList[1] FrameNumList", Params.FrameNumList[1], 3u);
    Ok = Ok && ExpectU32 ("RefFrameList[1] surface", Params.RefFrameList[1].Index7Bits, 7u);
    Ok = Ok && ExpectU32 ("the non-existing frame bits", Params.NonExistingFrameFlags, 0x3u);
    Ok = Ok && ExpectU32 ("UsedForReferenceFlags", Params.UsedForReferenceFlags, 0xFu);
    Ok = Ok && ExpectU32 ("RefFrameList[2] is free", Params.RefFrameList[2].bPicEntry, 0xFFu);
  }
  Expect ("h264-dpb-dxva-nonexisting", Ok);
}

/*
 * 场：8.2.5.3 首款。max_num_ref_frames 为 1，IDR 顶场与同一帧的非 IDR 底场并成一项、两场都被
 * 参考；fn 1 的顶场进来时滑出 fn 0 整帧，底场再并入 fn 1 那一项，项数始终是 1。
 */
static void
TestH264DpbFieldSecond (void)
{
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 1u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 0u, 0u, 1u, 1u, 0u, NULL, NULL, 0u },
    { "c", 0x41u, 1u, 2u, 1u, 0u, 0u, NULL, NULL, 2u },
    { "d", 0x41u, 1u, 2u, 1u, 1u, 0u, NULL, NULL, 2u }
  };
  static const char *const k_wants[] = { "st=[0] lt=[]", "st=[0] lt=[]", "st=[1] lt=[]",
                                        "st=[1] lt=[]" };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info;
  int                 Rc;
  int                 Ok = 1;

  RunDpbCase ("h264-dpb-field-second", 1u, 0u, 0u, k_pics, k_wants, 4u);

  g_why[0] = '\0';
  if (BuildDpbParams (1u, 0u, 0u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-field-second-fields", 0);
    return;
  }
  VphDpbInit (&Dpb);
  Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[0], &Params, &Info);
  if (Rc != VPH_OK) {
    Why ("the IDR top field returned %d", Rc);
    Ok = 0;
  }
  Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[1], &Params, &Info);
  if (Rc != VPH_OK) {
    Why ("the non-IDR bottom field returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("one entry after the second field", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("second field HasTop", Dpb.Entry[0].HasTop, 1u);
    Ok = Ok && ExpectU32 ("second field HasBottom", Dpb.Entry[0].HasBottom, 1u);
    Ok = Ok && ExpectU32 ("second field TopUsed", Dpb.Entry[0].TopUsed, 1u);
    Ok = Ok && ExpectU32 ("second field BottomUsed", Dpb.Entry[0].BottomUsed, 1u);
    Ok = Ok && ExpectU32 ("second field surface", Dpb.Entry[0].SurfaceIndex, 0u);
    Ok = Ok && ExpectU32 ("second field frame_num", Dpb.Entry[0].FrameNum, 0u);
  }
  Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[2], &Params, &Info);
  if (Rc != VPH_OK) {
    Why ("the next top field returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("fn 0 slid out whole", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("fn 1 is the only entry", Dpb.Entry[0].FrameNum, 1u);
    Ok = Ok && ExpectU32 ("fn 1 has the top field only", Dpb.Entry[0].HasBottom, 0u);
  }
  Expect ("h264-dpb-field-second-fields", Ok);
}

/*
 * 场：8.2.5.4.1。当前是顶场 fn 2 时 CurrPicNum 为 5，fn 1 的顶场 PicNum 为 3、底场为 2，
 * 故命令 1(2) 取 picNumX 2、只取消 fn 1 的底场。下一张（fn 3 顶场）的参考表里 fn 1 只剩顶场
 * （UsedForReferenceFlags 一位），fn 2 的顶场也在表里。
 */
static void
TestH264DpbFieldMarkOne (void)
{
  static const uint32_t k_ops[] = { 1u, 0u };
  static const uint32_t k_args[][2] = { { 2u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 1u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x41u, 0u, 2u, 1u, 1u, 0u, NULL, NULL, 0u },
    { "c", 0x41u, 1u, 4u, 1u, 0u, 0u, NULL, NULL, 2u },
    { "d", 0x41u, 1u, 4u, 1u, 1u, 0u, NULL, NULL, 2u },
    { "e", 0x41u, 2u, 6u, 1u, 0u, 0u, k_ops, k_args, 4u },
    { "f", 0x41u, 3u, 8u, 1u, 0u, 0u, NULL, NULL, 6u }
  };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info;
  unsigned            I;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (4u, 0u, 0u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-field-mark-one", 0);
    return;
  }
  VphDpbInit (&Dpb);
  for (I = 0; I < 6u; I++) {
    Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[I], &Params, &Info);
    if (Rc != VPH_OK) {
      Why ("%s returned %d, expected %d", k_pics[I].Name, Rc, VPH_OK);
      Ok = 0;
      break;
    }
    if ((I == 4u) && (Ok != 0)) {
      /* fn 1 那一项只剩顶场被参考，fn 0 的两场都还在 */
      Ok = Ok && ExpectU32 ("fn 1 entry TopUsed", Dpb.Entry[1].TopUsed, 1u);
      Ok = Ok && ExpectU32 ("fn 1 entry BottomUsed", Dpb.Entry[1].BottomUsed, 0u);
      Ok = Ok && ExpectU32 ("fn 0 entry BottomUsed", Dpb.Entry[0].BottomUsed, 1u);
      Ok = Ok && ExpectU32 ("three entries", Dpb.Count, 3u);
    }
  }
  if (Ok != 0) {
    /* fn 3 顶场看到的参考表：fn 0 两场、fn 1 只有顶场、fn 2 只有顶场 */
    Ok = Ok && ExpectU32 ("RefFrameList[0] both fields", (Params.UsedForReferenceFlags & 0x3u), 0x3u);
    Ok = Ok && ExpectU32 ("RefFrameList[1] top field only", (Params.UsedForReferenceFlags >> 2) & 0x3u,
                          0x1u);
    Ok = Ok && ExpectU32 ("RefFrameList[2] top field only", (Params.UsedForReferenceFlags >> 4) & 0x3u,
                          0x1u);
    Ok = Ok && ExpectU32 ("UsedForReferenceFlags", Params.UsedForReferenceFlags, 0x17u);
    Ok = Ok && ExpectU32 ("RefFrameList[1] surface", Params.RefFrameList[1].Index7Bits, 2u);
    Ok = Ok && ExpectU32 ("RefFrameList[3] is free", Params.RefFrameList[3].bPicEntry, 0xFFu);
  }
  Expect ("h264-dpb-field-mark-one", Ok);
}

/*
 * 场：第二场仍然执行 MMCO（第 8.2.5.1 节第 2 步、第 8.2.5.4 节）。d 是 fn 1 的底场，先用命令 4(1)
 * 把 MaxLongTermFrameIdx 定为 0，再用命令 3(0,0) 把同一帧的顶场记成长期下标 0（当前是底场时
 * CurrPicNum 为 3，fn 1 的顶场 PicNum 为 2）；f 是 fn 2 的底场，用命令 6(0) 顶掉那个下标，占用者
 * fn 1 的顶场因此不再被参考，fn 1 那一项只剩底场。e 那一步的参考表里 fn 1 是"一场长期、一场短期"，
 * 由出参的 MixedFrameNum 报出。
 */
static void
TestH264DpbFieldSecondMark (void)
{
  static const uint32_t k_ops_d[] = { 4u, 3u, 0u };
  static const uint32_t k_args_d[][2] = { { 1u, 0u }, { 0u, 0u }, { 0u, 0u } };
  static const uint32_t k_ops_f[] = { 6u, 0u };
  static const uint32_t k_args_f[][2] = { { 0u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 1u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x65u, 0u, 0u, 1u, 1u, 0u, NULL, NULL, 0u },
    { "c", 0x41u, 1u, 2u, 1u, 0u, 0u, NULL, NULL, 2u },
    { "d", 0x41u, 1u, 2u, 1u, 1u, 0u, k_ops_d, k_args_d, 2u },
    { "e", 0x41u, 2u, 4u, 1u, 0u, 0u, NULL, NULL, 4u },
    { "f", 0x41u, 2u, 4u, 1u, 1u, 0u, k_ops_f, k_args_f, 4u }
  };
  static const char *const k_wants[] = { "st=[0] lt=[]", "st=[0] lt=[]", "st=[0,1] lt=[]",
                                        "st=[0] lt=[0:1]", "st=[0,2] lt=[0:1]", "st=[0,1] lt=[0:2]" };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info[6];
  unsigned            I;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (3u, 0u, 0u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-field-second-mark", 0);
    return;
  }
  VphDpbInit (&Dpb);
  for (I = 0; I < 6u; I++) {
    Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[I], &Params, &Info[I]);
    if (Rc != VPH_OK) {
      Why ("%s returned %d, expected %d", k_pics[I].Name, Rc, VPH_OK);
      Ok = 0;
      break;
    }
    if (ExpectDpbState (&Dpb, k_wants[I]) == 0) {
      Why ("%s: %s", k_pics[I].Name, g_why);
      Ok = 0;
    }
    if ((I == 3u) && (Ok != 0)) {
      /* d 之后：fn 1 那一项顶场长期下标 0、底场短期，两场都用 */
      Ok = Ok && ExpectU32 ("d: fn 1 entry TopLongTerm", Dpb.Entry[1].TopLongTerm, 1u);
      Ok = Ok && ExpectU32 ("d: fn 1 entry BottomLongTerm", Dpb.Entry[1].BottomLongTerm, 0u);
      Ok = Ok && ExpectU32 ("d: fn 1 entry LongTermFrameIdx", Dpb.Entry[1].LongTermFrameIdx, 0u);
      Ok = Ok && ExpectU32 ("d: fn 1 entry TopUsed", Dpb.Entry[1].TopUsed, 1u);
      Ok = Ok && ExpectU32 ("d: fn 1 entry BottomUsed", Dpb.Entry[1].BottomUsed, 1u);
    }
  }
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("e: frame_num", Info[4].FrameNum, 2u);
    Ok = Ok && ExpectU32 ("e: one mixed frame", Info[4].MixedCount, 1u);
    Ok = Ok && ExpectU32 ("e: the mixed frame is fn 1", Info[4].MixedFrameNum[0], 1u);
    /* f 之后：命令 6 把 fn 1 的顶场顶掉，fn 2 那一项底场长期下标 0 */
    Ok = Ok && ExpectU32 ("f: fn 1 entry TopUsed", Dpb.Entry[1].TopUsed, 0u);
    Ok = Ok && ExpectU32 ("f: fn 1 entry BottomUsed", Dpb.Entry[1].BottomUsed, 1u);
    Ok = Ok && ExpectU32 ("f: fn 1 entry is short term again", Dpb.Entry[1].IsLongTerm, 0u);
    Ok = Ok && ExpectU32 ("f: fn 2 entry BottomLongTerm", Dpb.Entry[2].BottomLongTerm, 1u);
    Ok = Ok && ExpectU32 ("f: fn 2 entry TopLongTerm", Dpb.Entry[2].TopLongTerm, 0u);
    Ok = Ok && ExpectU32 ("f: fn 2 entry LongTermFrameIdx", Dpb.Entry[2].LongTermFrameIdx, 0u);
    Ok = Ok && ExpectU32 ("f: two entries still", Dpb.Count, 3u);
  }
  Expect ("h264-dpb-field-second-mark", Ok);
}

/*
 * 场：第一场是长期参考时第二场仍然做滑动窗口（第 8.2.5.3 节首款的豁免只针对"第一场已是短期参考"）。
 * max_num_ref_frames 为 2：c 是 fn 1 的顶场，用命令 4(1)、6(0) 记成长期下标 0；d 是同一帧的底场、
 * 走滑动窗口，移走 FrameNumWrap 最小的短期参考 fn 0，之后本场按第 8.2.5.1 节第 3 步记短期参考，
 * 于是 fn 1 那一项一场长期、一场短期。fn 0 的表面在出参的 UnusedSurface 里。
 */
static void
TestH264DpbFieldSecondSlide (void)
{
  static const uint32_t k_ops_c[] = { 4u, 6u, 0u };
  static const uint32_t k_args_c[][2] = { { 1u, 0u }, { 0u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 1u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x65u, 0u, 0u, 1u, 1u, 0u, NULL, NULL, 0u },
    { "c", 0x41u, 1u, 2u, 1u, 0u, 0u, k_ops_c, k_args_c, 2u },
    { "d", 0x41u, 1u, 2u, 1u, 1u, 0u, NULL, NULL, 2u }
  };
  static const char *const k_wants[] = { "st=[0] lt=[]", "st=[0] lt=[]", "st=[0] lt=[0:1]",
                                        "st=[] lt=[0:1]" };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info[4];
  unsigned            I;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (2u, 0u, 0u, &Sps, &Pps) == 0) {
    Expect ("h264-dpb-field-second-slide", 0);
    return;
  }
  VphDpbInit (&Dpb);
  for (I = 0; I < 4u; I++) {
    Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[I], &Params, &Info[I]);
    if (Rc != VPH_OK) {
      Why ("%s returned %d, expected %d", k_pics[I].Name, Rc, VPH_OK);
      Ok = 0;
      break;
    }
    if (ExpectDpbState (&Dpb, k_wants[I]) == 0) {
      Why ("%s: %s", k_pics[I].Name, g_why);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    /* 滑动窗口在第二场那一步移走了 fn 0：只剩一项，fn 0 的表面被报为不再被参考 */
    Ok = Ok && ExpectU32 ("one entry after the second field", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("the remaining entry is fn 1", Dpb.Entry[0].FrameNum, 1u);
    Ok = Ok && ExpectU32 ("fn 1 keeps its long-term top field", Dpb.Entry[0].TopLongTerm, 1u);
    Ok = Ok && ExpectU32 ("fn 1 bottom field is short term", Dpb.Entry[0].BottomLongTerm, 0u);
    Ok = Ok && ExpectU32 ("fn 1 both fields are used", Dpb.Entry[0].BottomUsed, 1u);
    Ok = Ok && ExpectU32 ("the slid-out surface is reported",
                          (Info[3].UnusedCount >= 1u) ? Info[3].UnusedSurface[0] : 0xFFu, 0u);
  }
  Expect ("h264-dpb-field-second-slide", Ok);
}

/*
 * 场：第一场含 MMCO5 时第二场照样认得出第一场那一项。含 MMCO5 的图像按第 7.4.3 节进 DPB 时
 * frame_num 记 0，场对识别不能拿这个值（VphDpbPairIndex 只看表面号与相反奇偶）。
 * a、b 是 fn 0 的两个 IDR 场；c 是 fn 1 的顶场、带命令 5(0)；d 是同一帧的底场、
 * adaptive_ref_pic_marking_mode_flag 为 0。c 的命令 5 把参考全部标为不再被参考，c 自己照
 * 第 8.2.5.1 节第 3 步记短期参考、frame_num 记 0；d 是互补参考场对的第二场、第一场已是短期参考，
 * 按第 8.2.5.3 节首款不做滑动窗口，并入 c 那一项。d 之后仍是一项、两场都被参考。
 * MaxRef 为 1 时窗口只放得下 d 所在的那一帧：滑一下就把 c 自己滑出去，这一例专看那条豁免。
 */
static void
RunDpbFieldMmco5Pair (const char *Name, uint32_t MaxRef)
{
  static const uint32_t k_ops_c[] = { 5u, 0u };
  static const uint32_t k_args_c[][2] = { { 0u, 0u }, { 0u, 0u } };
  static const DPB_PIC k_pics[] = {
    { "a", 0x65u, 0u, 0u, 1u, 0u, 0u, NULL, NULL, 0u },
    { "b", 0x65u, 0u, 0u, 1u, 1u, 0u, NULL, NULL, 0u },
    { "c", 0x41u, 1u, 2u, 1u, 0u, 0u, k_ops_c, k_args_c, 2u },
    { "d", 0x41u, 1u, 2u, 1u, 1u, 0u, NULL, NULL, 2u }
  };
  static const char *const k_wants[] = { "st=[0] lt=[]", "st=[0] lt=[]", "st=[0] lt=[]",
                                        "st=[0] lt=[]" };
  VPH_SPS             Sps;
  VPH_PPS             Pps;
  VPH_DPB             Dpb;
  DXVA_PicParams_H264 Params;
  VPH_PICTURE_INFO    Info[4];
  unsigned            I;
  int                 Rc;
  int                 Ok = 1;

  g_why[0] = '\0';
  if (BuildDpbParams (MaxRef, 0u, 0u, &Sps, &Pps) == 0) {
    Expect (Name, 0);
    return;
  }
  VphDpbInit (&Dpb);
  for (I = 0; (I < 4u) && (Ok != 0); I++) {
    Rc = DpbStep (&Dpb, &Sps, &Pps, &k_pics[I], &Params, &Info[I]);
    if (Rc != VPH_OK) {
      Why ("%s: %s returned %d, expected %d", Name, k_pics[I].Name, Rc, VPH_OK);
      Ok = 0;
      break;
    }
    if (ExpectDpbState (&Dpb, k_wants[I]) == 0) {
      Why ("%s: %s", k_pics[I].Name, g_why);
      Ok = 0;
    }
  }
  if (Ok != 0) {
    /* c 含 MMCO5：fn 0 那一帧被标为不再被参考，c 记短期参考、frame_num 记 0、POC 归零 */
    Ok = Ok && ExpectU32 ("c: MMCO5 reported", Info[2].HasMmco5, 1u);
    Ok = Ok && ExpectI32 ("c: top field POC zeroed", Info[2].TopFieldOrderCnt, 0);
    Ok = Ok && ExpectU32 ("c: the frame was released by command 5", Info[2].UnusedCount, 1u);
    Ok = Ok && ExpectU32 ("c: the released surface", (Info[2].UnusedCount >= 1u) ?
                          Info[2].UnusedSurface[0] : 0xFFu, 0u);
    /* d 是第二场，按首款不做滑动窗口：一项、两场都被参考 */
    Ok = Ok && ExpectU32 ("d: second field detected", Info[3].SecondField, 1u);
    Ok = Ok && ExpectU32 ("d: nothing slid out", Info[3].UnusedCount, 0u);
    Ok = Ok && ExpectU32 ("one entry after the second field", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("the entry keeps the MMCO5 frame_num", Dpb.Entry[0].FrameNum, 0u);
    Ok = Ok && ExpectU32 ("the entry surface", Dpb.Entry[0].SurfaceIndex, 2u);
    Ok = Ok && ExpectU32 ("the top field is present", Dpb.Entry[0].HasTop, 1u);
    Ok = Ok && ExpectU32 ("the bottom field is present", Dpb.Entry[0].HasBottom, 1u);
    Ok = Ok && ExpectU32 ("the top field is referenced", Dpb.Entry[0].TopUsed, 1u);
    Ok = Ok && ExpectU32 ("the bottom field is referenced", Dpb.Entry[0].BottomUsed, 1u);
    Ok = Ok && ExpectU32 ("both fields are short term", Dpb.Entry[0].IsLongTerm, 0u);
  }
  Expect (Name, Ok);
}

/* 第一场含 MMCO5、第二场随后进入，max_num_ref_frames 为 2（窗口放得下两帧）。 */
static void
TestH264DpbFieldMmco5Pair (void)
{
  RunDpbFieldMmco5Pair ("h264-dpb-field-mmco5-pair", 2u);
}

/* 同一场景，max_num_ref_frames 为 1：第二场不做滑动窗口，第一场不会被自己滑出去。 */
static void
TestH264DpbFieldMmco5PairMinRef (void)
{
  RunDpbFieldMmco5Pair ("h264-dpb-field-mmco5-pair-min-ref", 1u);
}

/* ---- H.264 一致性码流的真实输入：-scan 路径的表面号、场图当前 POC 与缺省参考数 ---------------- */

/* JVT 一致性码流的解压目录，只读打开，不复制、不改写。目录用环境变量 VDECPROBE_JVT_STREAMS 覆盖，
   缺省是 ext-src 下的 jvt-conformance-full/extracted。码流不在时用例写 SKIP 与路径，不判失败。 */
#define JVT_STREAM_SUBDIR "jvt-conformance-full/extracted"

static const char *
JvtStreamDir (void)
{
  static char Def[512];
  const char *Env = getenv ("VDECPROBE_JVT_STREAMS");

  return ((Env != NULL) && (Env[0] != '\0')) ? Env : ExtSrcDir (Def, sizeof (Def), JVT_STREAM_SUBDIR);
}

/* 按 -scan 的做法走一段码流的前 Want 张图（第一个子段）：VcfBuildH264 建段（单元表、次序表与丢弃表
   都在这里定下），每张图按单元表取表面号、VcfH264Prepare 填 DXVA。每张图记下填好的 DXVA、表面号与
   解完之后的 DPB（数组各有 Want 项，由调用方分配）。码流不在时 *Skip 置 1 并返回 0；其余失败写
   g_why。 */
static int
JvtScanPictures (const char *Rel, uint32_t Want, DXVA_PicParams_H264 *Params, uint32_t *Surface,
                 VPH_DPB *DpbAfter, int *Skip)
{
  VCF_H264_SEG          Seg;
  VCF_H264_PREP         Prep;
  VCF_H264_SURFACES     Surf;
  VPH_DPB               Dpb;
  VPH_SLICE            *Slices = NULL;
  DXVA_Slice_H264_Short Short[VPH_MAX_SLICES];
  uint8_t              *Rbsp = NULL;
  uint8_t              *StreamCpu = NULL;
  size_t                StreamCap;
  char                  Path[512];
  char                  Reason[512];
  struct _stat          St;
  uint32_t              SurfCount;
  uint32_t              Frame;
  uint32_t              Rc;
  int                   Ok = 0;

  *Skip = 0;
  snprintf (Path, sizeof (Path), "%s/%s", JvtStreamDir (), Rel);
  if (_stat (Path, &St) != 0) {
    *Skip = 1;
    Why ("stream not found: %s (set VDECPROBE_JVT_STREAMS to the extracted JVT directory)", Path);
    return 0;
  }
  memset (&Seg, 0, sizeof (Seg));
  memset (&Surf, 0, sizeof (Surf));
  Reason[0] = '\0';
  Rc = VcfBuildH264 (Path, &Seg, Reason, sizeof (Reason));
  if (Rc != VCF_PASS) {
    Why ("%s: build returned %u (%s)", Path, (unsigned)Rc, Reason);
    VcfH264Free (&Seg);
    return 0;
  }
  if ((Seg.C.FrameCount < Want) || ((Seg.C.SubSegments > 1u) && (Seg.SubStart[1] < Want))) {
    Why ("%s: %u picture(s) in the first sub-segment, %u wanted", Path, (unsigned)Seg.C.FrameCount,
         (unsigned)Want);
    VcfH264Free (&Seg);
    return 0;
  }
  Rbsp = (uint8_t *)malloc (Seg.C.Bytes + 1u);
  Slices = (VPH_SLICE *)calloc (VPH_MAX_SLICES, sizeof (Slices[0]));
  StreamCap = ((size_t)Seg.C.Bytes + 64u + 15u) & ~(size_t)15u;
  StreamCpu = (uint8_t *)calloc (1u, StreamCap);
  if ((Rbsp == NULL) || (Slices == NULL) || (StreamCpu == NULL)) {
    Why ("%s: malloc failed for %u byte(s)", Path, (unsigned)Seg.C.Bytes);
    goto Done;
  }
  /* 与 -scan 相同：表面数取图像数，不超过 16（VPD_MAX_SURFACES，等于 H.264 的 DPB 上限 VPH_MAX_DPB） */
  SurfCount = (Seg.C.FrameCount < VPH_MAX_DPB) ? Seg.C.FrameCount : VPH_MAX_DPB;
  VphDpbInit (&Dpb);
  for (Frame = 0u; Frame < Want; Frame++) {
    VCF_H264_UNIT *U = &Seg.Units[Seg.UnitOf[Frame]];

    if (U->Second == Frame) {
      Surface[Frame] = U->Surface;
    } else if (VcfH264PickSurface (&Dpb, NULL, 0u, 0u, Frame, SurfCount, &Surface[Frame], Reason,
                                   sizeof (Reason)) == 0) {
      Why ("%s: %s", Path, Reason);
      goto Done;
    } else {
      U->Surface = Surface[Frame];
    }
    Surf.SurfaceCount = SurfCount;
    Rc = VcfH264Prepare (&Seg, Frame, &Dpb, Surface[Frame], Slices, Short, Rbsp, Seg.C.Bytes + 1u, StreamCpu,
                         StreamCap, &Prep, &Surf, Reason, sizeof (Reason));
    if (Rc != VCF_PASS) {
      Why ("%s: prepare returned %u (%s)", Path, (unsigned)Rc, Reason);
      goto Done;
    }
    Params[Frame]   = Prep.Params;
    DpbAfter[Frame] = Dpb;
  }
  Ok = 1;

Done:
  free (StreamCpu);
  free (Slices);
  free (Rbsp);
  VcfH264Free (&Seg);
  return Ok;
}

/* 码流不在时写 SKIP；其余按 Ok 判。 */
void
JvtExpect (const char *Name, int Ok, int Skip)
{
  if (Skip != 0) {
    printf ("TEST %s SKIP  %s\n", Name, g_why);
    return;
  }
  Expect (Name, Ok);
}

/*
 * CVFI1_Sony_D（全部为场图，第 0 张 IDR 顶场、第 1 张同帧的非 IDR 底场）前三张。期望取自 MPP 对这份
 * 码流的实测：第 1 张 0x104 为 0（场图只填当前场），第 2 张 0x108 为 0；第 2 张的参考是第 0 帧一项、
 * 两场 POC 0 与 1（0x110 为 1），UsedForReferenceFlags 0x3。底场与顶场共用第 0 张的表面号。
 */
static void
TestJvtFieldPairScan (void)
{
  DXVA_PicParams_H264 Params[3];
  uint32_t            Surface[3];
  VPH_DPB             Dpb[3];
  int                 Skip = 0;
  int                 Ok;

  g_why[0] = '\0';
  Ok = JvtScanPictures ("CVFI1_Sony_D/CVFI1_Sony_D.jsv", 3u, Params, Surface, Dpb, &Skip);
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("CVFI1 pic 1 field_pic_flag", Params[1].field_pic_flag, 1u);
    Ok = Ok && ExpectU32 ("CVFI1 pic 1 CurrPic.AssociatedFlag", Params[1].CurrPic.AssociatedFlag, 1u);
    Ok = Ok && ExpectI32 ("CVFI1 pic 1 CurrFieldOrderCnt[0]", Params[1].CurrFieldOrderCnt[0], 0);
    Ok = Ok && ExpectI32 ("CVFI1 pic 1 CurrFieldOrderCnt[1]", Params[1].CurrFieldOrderCnt[1], 1);
    Ok = Ok && ExpectI32 ("CVFI1 pic 1 VphCurrPicPoc", VphCurrPicPoc (&Params[1]), 1);
    Ok = Ok && ExpectU32 ("CVFI1 pic 1 surface", Surface[1], Surface[0]);
    Ok = Ok && ExpectU32 ("CVFI1 pic 1 CurrPic.Index7Bits", Params[1].CurrPic.Index7Bits, Surface[0]);
    Ok = Ok && ExpectU32 ("CVFI1 DPB count after pic 1", Dpb[1].Count, 1u);
    Ok = Ok && ExpectU32 ("CVFI1 DPB HasTop after pic 1", Dpb[1].Entry[0].HasTop, 1u);
    Ok = Ok && ExpectU32 ("CVFI1 DPB HasBottom after pic 1", Dpb[1].Entry[0].HasBottom, 1u);
    Ok = Ok && ExpectI32 ("CVFI1 DPB top POC after pic 1", Dpb[1].Entry[0].TopFieldOrderCnt, 0);
    Ok = Ok && ExpectI32 ("CVFI1 DPB bottom POC after pic 1", Dpb[1].Entry[0].BottomFieldOrderCnt, 1);

    Ok = Ok && ExpectU32 ("CVFI1 pic 2 CurrPic.AssociatedFlag", Params[2].CurrPic.AssociatedFlag, 0u);
    Ok = Ok && ExpectI32 ("CVFI1 pic 2 CurrFieldOrderCnt[0]", Params[2].CurrFieldOrderCnt[0], 2);
    Ok = Ok && ExpectI32 ("CVFI1 pic 2 CurrFieldOrderCnt[1]", Params[2].CurrFieldOrderCnt[1], 0);
    Ok = Ok && ExpectU32 ("CVFI1 pic 2 surface differs from the reference", (Surface[2] != Surface[0]) ? 1u : 0u,
                          1u);
    Ok = Ok && ExpectU32 ("CVFI1 pic 2 RefFrameList[0].Index7Bits", Params[2].RefFrameList[0].Index7Bits,
                          Surface[0]);
    Ok = Ok && ExpectU32 ("CVFI1 pic 2 RefFrameList[1].bPicEntry", Params[2].RefFrameList[1].bPicEntry, 0xFFu);
    Ok = Ok && ExpectI32 ("CVFI1 pic 2 FieldOrderCntList[0][0]", Params[2].FieldOrderCntList[0][0], 0);
    Ok = Ok && ExpectI32 ("CVFI1 pic 2 FieldOrderCntList[0][1]", Params[2].FieldOrderCntList[0][1], 1);
    Ok = Ok && ExpectU32 ("CVFI1 pic 2 UsedForReferenceFlags", Params[2].UsedForReferenceFlags, 0x3u);
  }
  JvtExpect ("h264-jvt-field-pair-scan", Ok, Skip);
}

/*
 * 片头覆盖缺省参考数的两份场码流：DXVA 的 num_ref_idx_l0/l1_active_minus1 取 PPS 缺省值，与 MPP 写进
 * spspps 的值相同（Sharp_MP_Field_1_B 第 34 字节 MPP 恒为 0x42，即 l0 = l1 = 4；camp_mot_picaff0_full
 * 第 33、34 字节 MPP 为 0x7F、0x01，即 l0 = 2）。两份第 1 张的片头分别把 l0 覆盖为 0 与 1。
 * Sharp_MP_Field_1_B 第 1 张是 POC 类型 1 的底场：顶场一项为 0，底场一项与 MPP 的 0x108 = 1 相同。
 */
static void
TestJvtDefaultRefIdx (void)
{
  DXVA_PicParams_H264 Params[2];
  uint32_t            Surface[2];
  VPH_DPB             Dpb[2];
  int                 Skip = 0;
  int                 Ok;

  g_why[0] = '\0';
  Ok = JvtScanPictures ("Sharp_MP_Field_1_B/Sharp_MP_Field_1_B.jvt", 2u, Params, Surface, Dpb, &Skip);
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("Sharp pic 1 field_pic_flag", Params[1].field_pic_flag, 1u);
    Ok = Ok && ExpectU32 ("Sharp pic 1 CurrPic.AssociatedFlag", Params[1].CurrPic.AssociatedFlag, 1u);
    Ok = Ok && ExpectU32 ("Sharp pic 1 num_ref_idx_l0_active_minus1", Params[1].num_ref_idx_l0_active_minus1, 4u);
    Ok = Ok && ExpectU32 ("Sharp pic 1 num_ref_idx_l1_active_minus1", Params[1].num_ref_idx_l1_active_minus1, 4u);
    Ok = Ok && ExpectI32 ("Sharp pic 1 CurrFieldOrderCnt[0]", Params[1].CurrFieldOrderCnt[0], 0);
    Ok = Ok && ExpectI32 ("Sharp pic 1 CurrFieldOrderCnt[1]", Params[1].CurrFieldOrderCnt[1], 1);
  }
  JvtExpect ("h264-jvt-default-ref-idx-sharp", Ok, Skip);

  g_why[0] = '\0';
  Ok = JvtScanPictures ("cabac_mot_picaff0_full/camp_mot_picaff0_full.26l", 2u, Params, Surface, Dpb, &Skip);
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("camp pic 1 num_ref_idx_l0_active_minus1", Params[1].num_ref_idx_l0_active_minus1, 2u);
  }
  JvtExpect ("h264-jvt-default-ref-idx-camp", Ok, Skip);
}

/*
 * CVPA1_TOSHIBA_B 第 16 张（帧图）：表面号循环复用时曾与仍在 DPB 里的 IDR 帧的表面相同，库因此把参考槽
 * 的 POC 高位写成 3（MPP 实测 0x320～0x32C 全 0）。改为取不在 DPB 里的号之后，帧图每个有效参考的表面号
 * 都不等于当前图的表面号；第 0～16 张里的帧图逐张核对。
 */
static void
TestJvtSurfaceNotInDpb (void)
{
  DXVA_PicParams_H264 *Params;
  uint32_t             Surface[17];
  VPH_DPB             *Dpb;
  uint32_t             F;
  uint32_t             I;
  int                  Skip = 0;
  int                  Ok;

  g_why[0] = '\0';
  Params = (DXVA_PicParams_H264 *)calloc (17u, sizeof (Params[0]));
  Dpb    = (VPH_DPB *)calloc (17u, sizeof (Dpb[0]));
  if ((Params == NULL) || (Dpb == NULL)) {
    Why ("calloc failed for 17 pictures");
    free (Params);
    free (Dpb);
    Expect ("h264-jvt-surface-not-in-dpb", 0);
    return;
  }
  Ok = JvtScanPictures ("CVPA1_TOSHIBA_B/CVPA1_TOSHIBA_B.264", 17u, Params, Surface, Dpb, &Skip);
  if (Ok != 0) {
    Ok = Ok && ExpectU32 ("CVPA1 pic 16 field_pic_flag", Params[16].field_pic_flag, 0u);
    Ok = Ok && ExpectU32 ("CVPA1 pic 16 has a reference", (Params[16].RefFrameList[0].bPicEntry != 0xFFu) ? 1u : 0u,
                          1u);
    for (F = 0u; (Ok != 0) && (F < 17u); F++) {
      /* 场图的第二场以同帧第一场为参考，两者本来就是同一块表面，只核帧图 */
      if (Params[F].field_pic_flag != 0u) {
        continue;
      }
      for (I = 0u; I < 16u; I++) {
        if ((Params[F].RefFrameList[I].bPicEntry != 0xFFu) &&
            (Params[F].RefFrameList[I].Index7Bits == Params[F].CurrPic.Index7Bits)) {
          Why ("CVPA1 pic %u: RefFrameList[%u].Index7Bits = %u equals CurrPic.Index7Bits", (unsigned)F,
               (unsigned)I, (unsigned)Params[F].RefFrameList[I].Index7Bits);
          Ok = 0;
          break;
        }
      }
    }
  }
  free (Params);
  free (Dpb);
  JvtExpect ("h264-jvt-surface-not-in-dpb", Ok, Skip);
}

/*
 * 连续两个 IDR 场对：上一对（idr_pic_id 0）的底场之后，再解 idr_pic_id 1 的首场。
 * 首场不是上一图的第二场，应清空 DPB、新建首场项，参考表为空；同一 idr_pic_id 的底场仍并入该项。
 */
static void
TestIdrFieldRestart (void)
{
  uint8_t Params[512];
  uint8_t Buf[128];
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_DPB Dpb;
  VPH_SLICE Slice;
  DXVA_PicParams_H264 PicParams;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (PrepareFieldRefPair (Params, sizeof (Params), &Sps, &Pps, &Dpb) == 0) {
    Expect ("h264-idr-field-restart", 0);
    return;
  }
  Ok = Ok && ExpectU32 ("idr restart previous DPB count", Dpb.Count, 1u);

  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x65u, 2u, 0u, 1u, 0u, 1u, 0u,
                        0, 0, 4u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("restart IDR top decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("idr restart top DPB count", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("idr restart top DPB surface", Dpb.Entry[0].SurfaceIndex, 4u);
    Ok = Ok && ExpectU32 ("idr restart top DPB HasTop", Dpb.Entry[0].HasTop, 1u);
    Ok = Ok && ExpectU32 ("idr restart top DPB HasBottom", Dpb.Entry[0].HasBottom, 0u);
    Ok = Ok && ExpectU32 ("idr restart top DPB frame_num", Dpb.Entry[0].FrameNum, 0u);
    Ok = Ok && ExpectU32 ("idr restart top RefFrameList[0].bPicEntry",
                           PicParams.RefFrameList[0].bPicEntry, 0xFFu);
    Ok = Ok && ExpectU32 ("idr restart top UsedForReferenceFlags",
                           PicParams.UsedForReferenceFlags, 0u);
    Ok = Ok && ExpectU32 ("idr restart top LastWasIdr", Dpb.LastWasIdr, 1u);
    Ok = Ok && ExpectU32 ("idr restart top LastIdrPicId", Dpb.LastIdrPicId, 1u);
  }

  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x65u, 2u, 0u, 1u, 1u, 1u, 0u,
                        0, 0, 4u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("restart IDR bottom decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectU32 ("idr restart bottom DPB count", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("idr restart bottom DPB HasTop", Dpb.Entry[0].HasTop, 1u);
    Ok = Ok && ExpectU32 ("idr restart bottom DPB HasBottom", Dpb.Entry[0].HasBottom, 1u);
  }
  Expect ("h264-idr-field-restart", Ok);
}

/* 参考项的未用场不写 POC：直接构造一项"顶场未用、底场已用"的 DPB 状态。 */
static void
TestUnusedFieldOrderCnt (void)
{
  VPH_DPB Dpb;
  DXVA_PicParams_H264 PicParams;
  int Ok = 1;

  g_why[0] = '\0';
  VphDpbInit (&Dpb);
  Dpb.Count = 1;
  Dpb.Entry[0].SurfaceIndex          = 5u;
  Dpb.Entry[0].FrameNum              = 1u;
  Dpb.Entry[0].HasTop                = 1u;
  Dpb.Entry[0].HasBottom             = 1u;
  Dpb.Entry[0].TopFieldOrderCnt      = 7;
  Dpb.Entry[0].BottomFieldOrderCnt   = 9;
  Dpb.Entry[0].TopUsed               = 0u;
  Dpb.Entry[0].BottomUsed            = 1u;

  memset (&PicParams, 0, sizeof (PicParams));
  VphFillReferences (&Dpb, &PicParams);
  Ok = Ok && ExpectU32 ("unused field RefFrameList[0].Index7Bits",
                        PicParams.RefFrameList[0].Index7Bits, 5u);
  Ok = Ok && ExpectU32 ("unused field FrameNumList[0]", PicParams.FrameNumList[0], 1u);
  Ok = Ok && ExpectI32 ("unused field FieldOrderCntList[0][0]",
                        PicParams.FieldOrderCntList[0][0], 0);
  Ok = Ok && ExpectI32 ("unused field FieldOrderCntList[0][1]",
                        PicParams.FieldOrderCntList[0][1], 9);
  Ok = Ok && ExpectU32 ("unused field UsedForReferenceFlags",
                        PicParams.UsedForReferenceFlags, 2u);
  Expect ("h264-fill-unused-field", Ok);
}

/* POC 类型 0 的最小流：IDR 的 lsb 0 得 POC 0，接着的 P 帧 lsb 2 得 POC 2。 */
static void
TestPocType0 (void)
{
  uint8_t Params[512];
  uint8_t Buf[128];
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_DPB Dpb;
  VPH_SLICE Slice;
  DXVA_PicParams_H264 PicParams;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (BuildTestParams (Params, sizeof (Params), 11u, 9u, 0u, 0u, 0u, 0u, 0, 0, 0u, 0, 1u,
                       0u, 1u, &Sps, &Pps) == 0) {
    Expect ("h264-poc-type0", 0);
    return;
  }
  VphDpbInit (&Dpb);
  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x65u, 2u, 0u, 0u, 0u, 0u, 0u,
                        0, 0, 0u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("POC type 0 IDR decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectI32 ("type 0 IDR CurrFieldOrderCnt[0]", PicParams.CurrFieldOrderCnt[0], 0);
    Ok = Ok && ExpectI32 ("type 0 IDR CurrFieldOrderCnt[1]", PicParams.CurrFieldOrderCnt[1], 0);
    Ok = Ok && ExpectU32 ("type 0 SPS pic_order_cnt_type", Sps.PicOrderCntType, 0u);
  }
  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x41u, 0u, 1u, 0u, 0u, 0u, 2u,
                        0, 0, 1u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("POC type 0 P decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectI32 ("type 0 P CurrFieldOrderCnt[0]", PicParams.CurrFieldOrderCnt[0], 2);
    Ok = Ok && ExpectI32 ("type 0 P CurrFieldOrderCnt[1]", PicParams.CurrFieldOrderCnt[1], 2);
    Ok = Ok && ExpectU32 ("type 0 P RefFrameList[0].Index7Bits",
                           PicParams.RefFrameList[0].Index7Bits, 0u);
    Ok = Ok && ExpectI32 ("type 0 P FieldOrderCntList[0][0]",
                           PicParams.FieldOrderCntList[0][0], 0);
    Ok = Ok && ExpectU32 ("type 0 P DPB count", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("type 0 P DPB frame_num", Dpb.Entry[0].FrameNum, 1u);
    Ok = Ok && ExpectI32 ("type 0 P DPB top POC", Dpb.Entry[0].TopFieldOrderCnt, 2);
  }
  Expect ("h264-poc-type0", Ok);
}

/* POC 类型 1 的最小流：一个 2 的循环偏置，IDR 得 0，frame_num 1 的 P 帧得 2。 */
static void
TestPocType1 (void)
{
  uint8_t Params[512];
  uint8_t Buf[128];
  VPH_SPS Sps;
  VPH_PPS Pps;
  VPH_DPB Dpb;
  VPH_SLICE Slice;
  DXVA_PicParams_H264 PicParams;
  int Rc;
  int Ok = 1;

  g_why[0] = '\0';
  if (BuildTestParams (Params, sizeof (Params), 11u, 9u, 1u, 0u, 0u, 0u, -1, 0, 1u, 2, 1u,
                       0u, 1u, &Sps, &Pps) == 0) {
    Expect ("h264-poc-type1", 0);
    return;
  }
  VphDpbInit (&Dpb);
  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x65u, 2u, 0u, 0u, 0u, 0u, 0u,
                        0, 0, 0u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("POC type 1 IDR decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectI32 ("type 1 IDR CurrFieldOrderCnt[0]", PicParams.CurrFieldOrderCnt[0], 0);
    Ok = Ok && ExpectI32 ("type 1 IDR CurrFieldOrderCnt[1]", PicParams.CurrFieldOrderCnt[1], 0);
    Ok = Ok && ExpectU32 ("type 1 SPS num_ref_frames_in_pic_order_cnt_cycle",
                           Sps.NumRefFramesInPicOrderCntCycle, 1u);
  }
  Rc = DecodeTestSlice (&Dpb, &Sps, &Pps, Buf, sizeof (Buf), 0x41u, 0u, 1u, 0u, 0u, 0u, 0u,
                        0, 0, 1u, &Slice, &PicParams);
  if (Rc != VPH_OK) {
    Why ("POC type 1 P decode returned %d", Rc);
    Ok = 0;
  } else {
    Ok = Ok && ExpectI32 ("type 1 P CurrFieldOrderCnt[0]", PicParams.CurrFieldOrderCnt[0], 2);
    Ok = Ok && ExpectI32 ("type 1 P CurrFieldOrderCnt[1]", PicParams.CurrFieldOrderCnt[1], 2);
    Ok = Ok && ExpectU32 ("type 1 P RefFrameList[0].Index7Bits",
                           PicParams.RefFrameList[0].Index7Bits, 0u);
    Ok = Ok && ExpectI32 ("type 1 P FieldOrderCntList[0][0]",
                           PicParams.FieldOrderCntList[0][0], 0);
    Ok = Ok && ExpectU32 ("type 1 P DPB count", Dpb.Count, 1u);
    Ok = Ok && ExpectU32 ("type 1 P DPB frame_num", Dpb.Entry[0].FrameNum, 1u);
    Ok = Ok && ExpectI32 ("type 1 P DPB top POC", Dpb.Entry[0].TopFieldOrderCnt, 2);
  }
  Expect ("h264-poc-type1", Ok);
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunH264Dpb (void)
{
  TestH264MarkCommands ();
  TestH264MarkMmco5 ();
  TestH264MarkMr1Slice ();
  TestH264MarkSliceSize ();
  TestH264MarkDpbSize ();
  TestH264MarkDpbReal ();
  TestFieldRefPair ();
  TestFieldNonRefPair ();
  TestFieldSingleRef ();
  TestH264DpbMmco1 ();
  TestH264DpbMmco3Mmco2 ();
  TestH264DpbMmco4 ();
  TestH264DpbMmco6Replace ();
  TestH264DpbMmco5 ();
  TestH264DpbGap ();
  TestH264DpbGapWrap ();
  TestH264DpbGapRejected ();
  TestH264DpbMarkNotFound ();
  TestH264DpbDxvaLong ();
  TestH264DpbDxvaNonexisting ();
  TestH264DpbFieldSecond ();
  TestH264DpbFieldMarkOne ();
  TestH264DpbFieldSecondMark ();
  TestH264DpbFieldSecondSlide ();
  TestH264DpbFieldMmco5Pair ();
  TestH264DpbFieldMmco5PairMinRef ();
  TestJvtFieldPairScan ();
  TestJvtDefaultRefIdx ();
  TestJvtSurfaceNotInDpb ();
  TestIdrFieldRestart ();
  TestUnusedFieldOrderCnt ();
  TestPocType0 ();
  TestPocType1 ();
}
