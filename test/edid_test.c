// edid_test.c：driver/dispout_edid.c 的 PC 侧单元测试（原 display/test/edid_test.c）。
// 文档：TST-HOST-DISP
// 数据来源：
//   * g_EdidLinkr   —— 名字是旧称，内容不是 Linkr：SAMZHE 显示器（2 块 256 字节，最高像素时钟 600 MHz）。
//                      EDK2 开机时 HDMI0 未检测到、从 HDMI1 读到这一份，逐字节照抄自 EDK2 开机日志（两块校验和均为 0）。
//                      开发板第一个口上的 Linkr 采集端（"Linkr 1080P60"，厂商 RDX，最高 170 MHz）的 EDID 是
//                      开发板实测的采集文件，在 test/hosttest_disp.c 的 kEdidLinkr（D32）。
//   * g_EdidPixio   —— 丝印 HDMI 2（SoC hdmi1）上的 Pixio PX27U Wave，3 块 384 字节（基本块 +
//                      CTA-861 + DisplayID），逐字节取自 Armbian 下 /sys/class/drm/card0-HDMI-A-2/edid。
//   * g_EdidBoardLinkr —— 第一个口上的 Linkr 采集端 "Linkr 1080P60"，2 块 256 字节，逐字节取自开发板实测。
//   * g_EdidCtest4k / g_EdidDummy / g_EdidNative —— 手工构造。
//   * 三份真实 EDID 上还派生构造变体：论坛块置为 HF-SCDB 形式、SCDC_Present 清 0、
//     字符率字节取 0x64 与 0x44 与 0x28、字符率缺值 0、SVD 取 VIC 101、DTD 的有效宽取 4000、
//     DTD 的有效高取 2300、SAMZHE 的 VSDB 载荷取 5 字节。
//   * EDID 1.4 的数字输入位深与两种 YCbCr 编码位（字节 20 的 bit7 与 bit6:4、字节 24 的 bit3/bit4）：
//     三份真实 EDID 各核对三项，另在副本上置字节 19、20、24 逐档核对，写字节后同样用 FixChecksum 重算校验和。
//   * 负例（CTA d 越界、数据块越界、DTD 合理性、扩展块数边界等）在这些数组的副本上
//     写字节后用 FixChecksum 重算校验和；末尾另有确定性模糊循环核输出不变量。
// 运行：pwsh -NoProfile -File test\run-disp.ps1（本文件随该脚本编成 edid_test.exe）
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include <stdio.h>
#include <string.h>
#include "dispout_edid.h"

static int g_fail  = 0;
static int g_checks = 0;

#define CHECK(cond) \
    do { \
        g_checks++; \
        if (!(cond)) { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

#define CHECK_EQ(a, b) \
    do { \
        unsigned long long va_ = (unsigned long long)(a), vb_ = (unsigned long long)(b); \
        g_checks++; \
        if (va_ != vb_) { g_fail++; printf("FAIL %s:%d: %s == %s (got 0x%llx, want 0x%llx)\n", __FILE__, __LINE__, #a, #b, va_, vb_); } \
    } while (0)

// 按 VIC 索引的位图（RKG_DISP_EDID_INFO 的 Y420CmdbVic / Y420VdbVic）取一位。
#define EDID_VIC_BIT(Map, Vic) (((Map)[(Vic) >> 3] >> ((Vic) & 7u)) & 1u)

// 按 RGB、297 MHz 上限收模式（显式写出的上限，与驱动里只取能力的旧入口同一组数）：不限宽高、不看链路上限、
// 不收 4:2:0 模式。能力字段（含链路上限）与新入口同一口径。
static RKG_DISP_EDID_STATUS
ParseRgb297 (const uint8_t *Edid, uint32_t Len, RKG_DISP_EDID_INFO *Info, RKG_DISP_EDID_MODE *Modes,
             uint32_t MaxModes, uint32_t *OutCount)
{
    RKG_DISP_EDID_LIMITS Lim;

    Lim.MaxClockKhz = RKG_DISP_EDID_CLOCK_LIMIT_KHZ;
    Lim.MaxHActive  = 0xFFFFu;
    Lim.MaxVActive  = 0xFFFFu;
    Lim.UseLinkMax  = 0u;
    Lim.Y420        = 0u;
    return RkgDispEdidParseEx(Edid, Len, &Lim, Info, Modes, MaxModes, OutCount);
}

// Linkr 显示器 EDID（2 块，256 字节；来源见文件头注释）
static const uint8_t g_EdidLinkr[256] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x54, 0xF2, 0xFF, 0xFF, 0x10, 0x02, 0x20, 0x20,
    0x1C, 0x1A, 0x01, 0x03, 0x80, 0x3E, 0x22, 0x78, 0xEA, 0x08, 0xA5, 0xA2, 0x57, 0x4F, 0xA2, 0x28,
    0x0F, 0x50, 0x54, 0xA5, 0x4B, 0x00, 0xD1, 0xC0, 0xA9, 0x40, 0x81, 0x80, 0x81, 0x00, 0x71, 0x4F,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C,
    0x45, 0x00, 0x20, 0xC2, 0x31, 0x00, 0x00, 0x1E, 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20,
    0x6E, 0x28, 0x55, 0x00, 0x20, 0xC2, 0x31, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0xFC, 0x00, 0x53,
    0x41, 0x4D, 0x5A, 0x48, 0x45, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xFD,
    0x00, 0x1D, 0x78, 0x1F, 0x8C, 0x3C, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0xF9,
    0x02, 0x03, 0x2B, 0xF4, 0x4C, 0x10, 0x05, 0x04, 0x03, 0x02, 0x01, 0x5D, 0x5E, 0x5F, 0x20, 0x21,
    0x22, 0x23, 0x09, 0x07, 0x07, 0x83, 0x01, 0x00, 0x00, 0x6D, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x38,
    0x3C, 0x20, 0x00, 0x60, 0x01, 0x02, 0x03, 0xE3, 0x0E, 0x60, 0x61, 0x35, 0x2F, 0x00, 0xA0, 0xA0,
    0xA0, 0x29, 0x50, 0x30, 0x20, 0x35, 0x00, 0x80, 0x68, 0x21, 0x00, 0x00, 0x1A, 0x71, 0x34, 0x00,
    0xA0, 0xA0, 0x40, 0x2E, 0x60, 0x30, 0x20, 0x36, 0x00, 0x80, 0x90, 0x21, 0x00, 0x00, 0x1A, 0x04,
    0x74, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C, 0x45, 0x00, 0xE0, 0x0E, 0x11, 0x00, 0x00,
    0x1E, 0x06, 0x3B, 0x00, 0xA0, 0xF0, 0x70, 0x3E, 0x80, 0x30, 0x20, 0x35, 0x00, 0xC0, 0x1C, 0x32,
    0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x59,
};

// Pixio PX27U Wave（丝印 HDMI 2 实测，3 块 384 字节；来源见文件头注释）。要点（edid-decode 对照）：
// DTD1 = 3840x2160@60 594 MHz（显示器
// 首选，超 297 MHz 被滤）；DTD2 = 1920x1080@60 148.5 MHz，H+ V-；CTA VDB{1,2,3,4,16(native),31,63,96,97,118}
// （没有 VIC 95 = 4K30）；CTA DTD3 = 2560x1440@60 241.7 MHz；DTD4 = 2560x1440@120 497.76 MHz（被滤）；
// 第 3 块是 DisplayID（tag 0x70），本解析器不读。
static const uint8_t g_EdidPixio[384] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x43, 0x0F, 0x00, 0x27, 0x00, 0x00, 0x00, 0x00,
    0x16, 0x22, 0x01, 0x03, 0x80, 0x3C, 0x21, 0x78, 0x2A, 0x64, 0xC8, 0xAC, 0x50, 0x45, 0xA4, 0x25,
    0x09, 0x4F, 0x4F, 0xAD, 0xCF, 0x00, 0x81, 0x80, 0x95, 0x00, 0xB3, 0x00, 0xD1, 0xC0, 0x71, 0x4F,
    0xA9, 0xC0, 0xB3, 0x3C, 0xD1, 0xFC, 0x08, 0xE8, 0x00, 0x30, 0xF2, 0x70, 0x5A, 0x80, 0xB0, 0x58,
    0x8A, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00, 0x1A, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40,
    0x58, 0x2C, 0x45, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00, 0x1A, 0x00, 0x00, 0x00, 0xFD, 0x00, 0x30,
    0xA0, 0x6C, 0xFF, 0x95, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xFC,
    0x00, 0x50, 0x58, 0x32, 0x37, 0x55, 0x20, 0x57, 0x61, 0x76, 0x65, 0x0A, 0x20, 0x20, 0x02, 0x69,
    0x02, 0x03, 0x3F, 0x71, 0x4A, 0x01, 0x02, 0x03, 0x04, 0x90, 0x1F, 0x3F, 0x60, 0x61, 0x76, 0x23,
    0x09, 0x17, 0x07, 0x83, 0x01, 0x00, 0x00, 0x67, 0x03, 0x0C, 0x00, 0x20, 0x00, 0x18, 0x42, 0x6D,
    0xD8, 0x5D, 0xC4, 0x01, 0x78, 0x80, 0x67, 0x02, 0x00, 0x00, 0xC1, 0x67, 0x3F, 0xE3, 0x05, 0xE0,
    0x01, 0xE3, 0x0F, 0x30, 0x00, 0xE6, 0x06, 0x07, 0x01, 0x74, 0x72, 0x25, 0xE2, 0x00, 0xFF, 0x6A,
    0x5E, 0x00, 0xA0, 0xA0, 0xA0, 0x29, 0x50, 0x30, 0x20, 0x35, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00,
    0x1A, 0x70, 0xC2, 0x00, 0xA0, 0xA0, 0xA0, 0x55, 0x50, 0x30, 0x20, 0x35, 0x00, 0x55, 0x4C, 0x21,
    0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x82,
    0x70, 0x12, 0x79, 0x03, 0x00, 0x03, 0x01, 0x28, 0x5E, 0xF2, 0x01, 0x04, 0xFF, 0x0E, 0x9F, 0x00,
    0x2F, 0x80, 0x1F, 0x00, 0x6F, 0x08, 0x36, 0x00, 0x02, 0x00, 0x04, 0x00, 0xA1, 0x41, 0x02, 0x04,
    0xFF, 0x0E, 0x7F, 0x01, 0x2F, 0x80, 0x1F, 0x00, 0x6F, 0x08, 0x1B, 0x00, 0x02, 0x00, 0x04, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE9, 0x90,
};

// g_EdidPixio 的注入变体（expect.txt 第 9 节）：CTA 的 HDMI VSDB 换成 3D_Present = 1 的 A 例，
// 其后的数据块与 DTD 顺移 3 字节，块 1 的校验和为 0x28。论坛块仍是 600 MHz，模式表除 Fp3d 位外不变。
static const uint8_t g_EdidPixioFp3d[384] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x43, 0x0F, 0x00, 0x27, 0x00, 0x00, 0x00, 0x00,
    0x16, 0x22, 0x01, 0x03, 0x80, 0x3C, 0x21, 0x78, 0x2A, 0x64, 0xC8, 0xAC, 0x50, 0x45, 0xA4, 0x25,
    0x09, 0x4F, 0x4F, 0xAD, 0xCF, 0x00, 0x81, 0x80, 0x95, 0x00, 0xB3, 0x00, 0xD1, 0xC0, 0x71, 0x4F,
    0xA9, 0xC0, 0xB3, 0x3C, 0xD1, 0xFC, 0x08, 0xE8, 0x00, 0x30, 0xF2, 0x70, 0x5A, 0x80, 0xB0, 0x58,
    0x8A, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00, 0x1A, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40,
    0x58, 0x2C, 0x45, 0x00, 0x55, 0x4C, 0x21, 0x00, 0x00, 0x1A, 0x00, 0x00, 0x00, 0xFD, 0x00, 0x30,
    0xA0, 0x6C, 0xFF, 0x95, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00, 0x00, 0x00, 0xFC,
    0x00, 0x50, 0x58, 0x32, 0x37, 0x55, 0x20, 0x57, 0x61, 0x76, 0x65, 0x0A, 0x20, 0x20, 0x02, 0x69,
    0x02, 0x03, 0x42, 0x71, 0x4A, 0x01, 0x02, 0x03, 0x04, 0x90, 0x1F, 0x3F, 0x60, 0x61, 0x76, 0x23,
    0x09, 0x17, 0x07, 0x83, 0x01, 0x00, 0x00, 0x6A, 0x03, 0x0C, 0x00, 0x10, 0x00, 0x00, 0x1E, 0x20,
    0x80, 0x00, 0x6D, 0xD8, 0x5D, 0xC4, 0x01, 0x78, 0x80, 0x67, 0x02, 0x00, 0x00, 0xC1, 0x67, 0x3F,
    0xE3, 0x05, 0xE0, 0x01, 0xE3, 0x0F, 0x30, 0x00, 0xE6, 0x06, 0x07, 0x01, 0x74, 0x72, 0x25, 0xE2,
    0x00, 0xFF, 0x6A, 0x5E, 0x00, 0xA0, 0xA0, 0xA0, 0x29, 0x50, 0x30, 0x20, 0x35, 0x00, 0x55, 0x4C,
    0x21, 0x00, 0x00, 0x1A, 0x70, 0xC2, 0x00, 0xA0, 0xA0, 0xA0, 0x55, 0x50, 0x30, 0x20, 0x35, 0x00,
    0x55, 0x4C, 0x21, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x28,
    0x70, 0x12, 0x79, 0x03, 0x00, 0x03, 0x01, 0x28, 0x5E, 0xF2, 0x01, 0x04, 0xFF, 0x0E, 0x9F, 0x00,
    0x2F, 0x80, 0x1F, 0x00, 0x6F, 0x08, 0x36, 0x00, 0x02, 0x00, 0x04, 0x00, 0xA1, 0x41, 0x02, 0x04,
    0xFF, 0x0E, 0x7F, 0x01, 0x2F, 0x80, 0x1F, 0x00, 0x6F, 0x08, 0x1B, 0x00, 0x02, 0x00, 0x04, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE9, 0x90
};

// 第一个口（丝印 HDMI 1）上的 Linkr 采集端 "Linkr 1080P60"，厂商 RDX，2 块 256 字节。
// 前 128 字节逐字节取自开发板 Armbian 下读到的 /sys/class/drm/card0-HDMI-A-1.bin，
// 与 test/hosttest_disp.c 的 kEdidLinkr 相同；CEA 扩展块取自开发板 Windows 注册表里
// 同一台显示器当前的 EDID。
// 能力块：HDMI VSDB 的载荷只有 5 字节（没有最大 TMDS 字段）、没有论坛块、没有 Y420VDB
// → 链路上限按 HDMI 1.4 的 340 MHz。
static const uint8_t g_EdidBoardLinkr[256] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x48, 0x98, 0x04, 0x04, 0x01, 0x00, 0x00, 0x00,
    0x20, 0x23, 0x01, 0x03, 0x80, 0x3C, 0x22, 0x78, 0x0A, 0x0D, 0xC9, 0xA0, 0x57, 0x47, 0x98, 0x27,
    0x12, 0x48, 0x4C, 0x21, 0x08, 0x00, 0x81, 0x00, 0x95, 0x00, 0xA9, 0xC0, 0xA9, 0x40, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C,
    0x45, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20,
    0x6E, 0x28, 0x55, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0xFC, 0x00, 0x4C,
    0x69, 0x6E, 0x6B, 0x72, 0x20, 0x31, 0x30, 0x38, 0x30, 0x50, 0x36, 0x30, 0x00, 0x00, 0x00, 0xFD,
    0x00, 0x1E, 0x4B, 0x16, 0x55, 0x11, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0xC7,
    0x02, 0x03, 0x1D, 0x71, 0x47, 0x90, 0x22, 0x04, 0x3E, 0x11, 0x02, 0x01, 0x65, 0x03, 0x0C, 0x00,
    0x10, 0x00, 0xE2, 0x00, 0xCB, 0x23, 0x09, 0x07, 0x01, 0x83, 0x01, 0x00, 0x00, 0xA4, 0x1F, 0x40,
    0x30, 0x62, 0xB0, 0x32, 0x40, 0x40, 0xC0, 0x13, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00, 0x1E, 0x01,
    0x1D, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C, 0x45, 0x00, 0x55, 0x50, 0x21, 0x00, 0x00,
    0x18, 0xB2, 0x0C, 0x00, 0x40, 0x41, 0x00, 0x26, 0x30, 0x18, 0x88, 0x36, 0x00, 0x55, 0x50, 0x21,
    0x00, 0x00, 0x1E, 0x66, 0x21, 0x50, 0xB0, 0x51, 0x00, 0x1B, 0x30, 0x40, 0x70, 0x36, 0x00, 0x55,
    0x50, 0x21, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xD8,
};

// 构造 EDID "CTEST-4K"：DTD0 = 4K30（首选），DTD1 = 1080p60，FD 24-120Hz/140kHz/620MHz；
// CTA：VDB{95,16,4,1} + Y420VDB{96} + VDB{97} + 隔行/594MHz/立体声 DTD 各一（均应被丢弃）。
static const uint8_t g_EdidCtest4k[256] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x0D, 0xD4, 0x34, 0x12, 0x01, 0x00, 0x00, 0x00,
    0x05, 0x1E, 0x01, 0x03, 0x80, 0x3C, 0x23, 0x78, 0x0F, 0xEE, 0x95, 0xA3, 0x54, 0x4C, 0x9B, 0x26,
    0x10, 0x4C, 0x3F, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x04, 0x74, 0x00, 0x30, 0xF2, 0x70, 0x5A, 0x80, 0xB0, 0x58,
    0x8A, 0x00, 0x0F, 0x08, 0xAC, 0x00, 0x00, 0x1E, 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40,
    0x58, 0x2C, 0x45, 0x00, 0x0F, 0x08, 0xAC, 0x00, 0x00, 0x1E, 0x00, 0x00, 0x00, 0xFC, 0x00, 0x43,
    0x54, 0x45, 0x53, 0x54, 0x2D, 0x34, 0x4B, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFD,
    0x00, 0x18, 0x78, 0x1E, 0x8C, 0x3E, 0x00, 0x0A, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x01, 0xBF,
    0x02, 0x03, 0x0E, 0x80, 0x44, 0x5F, 0x10, 0x04, 0x01, 0xE2, 0x0E, 0x60, 0x41, 0x61, 0x01, 0x1D,
    0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C, 0x4A, 0x00, 0x0F, 0x08, 0xAC, 0x00, 0x00, 0x9E,
    0x08, 0xE8, 0x00, 0x30, 0xF2, 0x70, 0x5A, 0x80, 0xB0, 0x58, 0x8A, 0x00, 0x0F, 0x08, 0xAC, 0x00,
    0x00, 0x1E, 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20, 0x6E, 0x28, 0x55, 0x00, 0x0F, 0x08,
    0xAC, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xDE,
};

// 构造 EDID "DUMMY"：4 个 0x10 哑描述符、无 CTA —— 预期 0 个模式。
static const uint8_t g_EdidDummy[128] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x12, 0xAD, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x1E, 0x01, 0x03, 0x80, 0x00, 0x00, 0x78, 0x0F, 0xEE, 0x95, 0xA3, 0x54, 0x4C, 0x9B, 0x26,
    0x10, 0x4C, 0x3F, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xAA,
};

// 构造 EDID "NATIVE"：无 DTD；CTA VDB = {native VIC16 (0x90), VIC4}
// —— 预期首选落到首个 native SVD。
static const uint8_t g_EdidNative[256] = {
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x4E, 0xC4, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x1E, 0x01, 0x03, 0x80, 0x00, 0x00, 0x78, 0x0F, 0xEE, 0x95, 0xA3, 0x54, 0x4C, 0x9B, 0x26,
    0x10, 0x4C, 0x3F, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
    0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x55,
    0x02, 0x03, 0x07, 0x80, 0x42, 0x90, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x9E,
};

// 重算一个 128 字节块的校验和（构造负例用）。
static void FixChecksum(uint8_t *Block)
{
    uint32_t Sum = 0;
    uint32_t Index;

    for (Index = 0; Index < 127; Index++) {
        Sum += Block[Index];
    }

    Block[127] = (uint8_t)(0x100 - (Sum & 0xFF));
}

// 输出模式不变量：时钟 (0, 297 MHz]、有效区 ≥ 64、
// display ≤ sync_start < sync_end ≤ total（h / v 各一组）。违反返回 1。
static int ModeBrokenCap(const RKG_DISP_EDID_MODE *M, uint32_t CapKhz)
{
    return (M->ClockKhz == 0) || (M->ClockKhz > CapKhz) ||
           (M->HDisplay < 64) || (M->VDisplay < 64) ||
           (M->HSyncStart < M->HDisplay) || (M->HSyncEnd <= M->HSyncStart) || (M->HTotal < M->HSyncEnd) ||
           (M->VSyncStart < M->VDisplay) || (M->VSyncEnd <= M->VSyncStart) || (M->VTotal < M->VSyncEnd);
}

static int ModeBroken(const RKG_DISP_EDID_MODE *M)
{
    return ModeBrokenCap(M, RKG_DISP_EDID_CLOCK_LIMIT_KHZ);
}

// 逐字段核对一个模式（下标 + 12 个时间字段 + 极性/首选/native/VIC）。
static void CheckMode(
    const RKG_DISP_EDID_MODE *Modes, uint32_t Index,
    uint32_t ClockKhz,
    uint32_t Hd, uint32_t Hss, uint32_t Hse, uint32_t Ht,
    uint32_t Vd, uint32_t Vss, uint32_t Vse, uint32_t Vt,
    uint32_t HPos, uint32_t VPos, uint32_t Pref, uint32_t Native, uint32_t Vic)
{
    const RKG_DISP_EDID_MODE *M = &Modes[Index];

    CHECK_EQ(M->ClockKhz,    ClockKhz);
    CHECK_EQ(M->HDisplay,    Hd);
    CHECK_EQ(M->HSyncStart,  Hss);
    CHECK_EQ(M->HSyncEnd,    Hse);
    CHECK_EQ(M->HTotal,      Ht);
    CHECK_EQ(M->VDisplay,    Vd);
    CHECK_EQ(M->VSyncStart,  Vss);
    CHECK_EQ(M->VSyncEnd,    Vse);
    CHECK_EQ(M->VTotal,      Vt);
    CHECK_EQ(M->HSyncPositive, HPos);
    CHECK_EQ(M->VSyncPositive, VPos);
    CHECK_EQ(M->Preferred,   Pref);
    CHECK_EQ(M->Native,      Native);
    CHECK_EQ(M->Vic,         Vic);
}

// 逐字段核对一个隔行模式：字段与 CheckMode 相同，另核 Interlaced 位（1 = 隔行）。
static void CheckModeIlaced(
    const RKG_DISP_EDID_MODE *Modes, uint32_t Index,
    uint32_t ClockKhz,
    uint32_t Hd, uint32_t Hss, uint32_t Hse, uint32_t Ht,
    uint32_t Vd, uint32_t Vss, uint32_t Vse, uint32_t Vt,
    uint32_t HPos, uint32_t VPos, uint32_t Pref, uint32_t Native, uint32_t Vic,
    uint32_t Ilaced)
{
    CheckMode(Modes, Index, ClockKhz, Hd, Hss, Hse, Ht, Vd, Vss, Vse, Vt, HPos, VPos, Pref, Native, Vic);
    CHECK_EQ(Modes[Index].Interlaced, Ilaced);
}

// 两个模式逐项相同（不比结构体的填充字节：解析器逐字段赋值，填充位可能留栈上的旧值）。
static int ModeSame(const RKG_DISP_EDID_MODE *A, const RKG_DISP_EDID_MODE *B)
{
    return (A->ClockKhz == B->ClockKhz) &&
           (A->HDisplay == B->HDisplay) &&
           (A->HSyncStart == B->HSyncStart) &&
           (A->HSyncEnd == B->HSyncEnd) &&
           (A->HTotal == B->HTotal) &&
           (A->VDisplay == B->VDisplay) &&
           (A->VSyncStart == B->VSyncStart) &&
           (A->VSyncEnd == B->VSyncEnd) &&
           (A->VTotal == B->VTotal) &&
           (A->HSyncPositive == B->HSyncPositive) &&
           (A->VSyncPositive == B->VSyncPositive) &&
           (A->Preferred == B->Preferred) &&
           (A->Native == B->Native) &&
           (A->Vic == B->Vic) &&
           (A->Interlaced == B->Interlaced);
}

// 两张模式表逐项相同（"旧入口输出不变"与新入口的对照都用它）。
static int ModeTablesSame(const RKG_DISP_EDID_MODE *A, uint32_t CountA,
                          const RKG_DISP_EDID_MODE *B, uint32_t CountB)
{
    uint32_t Index;

    if (CountA != CountB) {
        return 0;
    }

    for (Index = 0; Index < CountA; Index++) {
        if (!ModeSame(&A[Index], &B[Index])) {
            return 0;
        }
    }

    return 1;
}

// 非立体样本的核对：不声明 3D 时 Stereo3d 与每条 Fp3d 都必须是 0。
static void CheckEdidNoStereo(const uint8_t *Edid, uint32_t Len, const RKG_DISP_EDID_LIMITS *Lim,
                              const char *Name)
{
    RKG_DISP_EDID_INFO Info;
    RKG_DISP_EDID_MODE Modes[RKG_DISP_EDID_MAX_MODES];
    uint32_t           Count = 0;
    uint32_t           Index;

    CHECK_EQ(RkgDispEdidParseEx(Edid, Len, Lim, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count),
             RKG_DISP_EDID_OK);
    CHECK_EQ(Info.Stereo3d, 0);
    CHECK_EQ(Info.S3dCaps.Present, 0);
    CHECK_EQ(Info.S3dCaps.Mandatory, 0);
    CHECK_EQ(Info.S3dCaps.FpSvdMask, 0);
    for (Index = 0; Index < Count; Index++) {
        CHECK_EQ(Modes[Index].Fp3d, 0);
    }
    printf("edid sample %s: stereo 0, %u mode(s) fp3d 0\n", Name, Count);
}

// DSP-TOP 的 EDID 立体接入：注入变体只改 VSDB 的 3D 字段，模式表其余字段与原 Pixio 逐项相同。
static void TestS3dEdid(void)
{
    RKG_DISP_EDID_LIMITS Lim;
    RKG_DISP_EDID_INFO   Info;
    RKG_DISP_EDID_INFO   RefInfo;
    RKG_DISP_EDID_MODE   Modes[RKG_DISP_EDID_MAX_MODES];
    RKG_DISP_EDID_MODE   RefModes[RKG_DISP_EDID_MAX_MODES];
    uint8_t              Buf[384];
    uint32_t             Count = 0;
    uint32_t             RefCount = 0;
    uint32_t             Index;
    uint32_t             FpCount;
    char                 FpList[RKG_DISP_EDID_FP3D_LIST_CHARS];
    RKG_DISP_EDID_MODE   ListModes[2];

    RkgDispEdidLimitsFor(RKG_DISP_EDID_SOURCE_MAX_KHZ, 0u, &Lim);

    // 三份真实 EDID 都没有 3D 字段；CTEST-4K 是构造样本，也没有 VSDB。四份都按非立体输入核对。
    CheckEdidNoStereo(g_EdidLinkr, sizeof(g_EdidLinkr), &Lim, "SAMZHE");
    CheckEdidNoStereo(g_EdidPixio, sizeof(g_EdidPixio), &Lim, "Pixio");
    CheckEdidNoStereo(g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr), &Lim, "board Linkr");
    CheckEdidNoStereo(g_EdidCtest4k, sizeof(g_EdidCtest4k), &Lim, "CTEST-4K");

    // 注入变体：A 例只声明必备三条。Pixio 的模式表里只有 720p60；1080p24 与 720p50 不在表内，不置位。
    CHECK_EQ(g_EdidPixioFp3d[255], 0x28);      // CTA 校验和：按 CTA-861 对 128 字节块取补（模 256 和为 0）
    CHECK_EQ(RkgDispEdidValidate(g_EdidPixioFp3d, sizeof(g_EdidPixioFp3d), NULL), RKG_DISP_EDID_OK);
    CHECK_EQ(RkgDispEdidParseEx(g_EdidPixioFp3d, sizeof(g_EdidPixioFp3d), &Lim, &Info, Modes,
                                RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(RkgDispEdidParseEx(g_EdidPixio, sizeof(g_EdidPixio), &Lim, &RefInfo, RefModes,
                                RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
    CHECK_EQ(Count, RefCount);
    CHECK_EQ(ModeTablesSame(Modes, Count, RefModes, RefCount), 1);   // 其余字段逐项相同（本函数不比 Fp3d）
    CHECK_EQ(Info.HasHdmiVsdb, 1);
    CHECK_EQ(Info.VsdbMaxTmdsMhz, 150);
    CHECK_EQ(Info.LinkMaxKhz, 600000);
    CHECK_EQ(Info.S3dCaps.Present, 1);
    CHECK_EQ(Info.S3dCaps.Multi, 0);
    CHECK_EQ(Info.S3dCaps.Mandatory, 1);
    CHECK_EQ(Info.S3dCaps.FpSvdMask, 0);
    CHECK_EQ(Info.S3dCaps.Reason, RKG_S3D_VSDB_REASON_NONE);
    CHECK_EQ(Info.Stereo3d, 1);

    FpCount = 0;
    for (Index = 0; Index < Count; Index++) {
        uint32_t ExpectFp = (Modes[Index].Vic == 4) ? 1u : 0u;

        CHECK_EQ(Modes[Index].Fp3d, ExpectFp);
        FpCount += Modes[Index].Fp3d;
    }
    CHECK_EQ(FpCount, 1);

    // 日志用的列表 helper：注入变体里只有 720p60 一条；空表写空字符串；非整赫兹按毫赫四舍五入。
    CHECK_EQ(RkgDispEdidFp3dList(Modes, Count, FpList, (uint32_t)sizeof(FpList)), 1);
    CHECK(strcmp(FpList, "1280x720@60") == 0);
    CHECK_EQ(RkgDispEdidFp3dList(Modes, 0, FpList, (uint32_t)sizeof(FpList)), 0);
    CHECK(strcmp(FpList, "") == 0);
    memset(ListModes, 0, sizeof(ListModes));
    ListModes[0].Fp3d = 1;
    ListModes[0].ClockKhz = 74250;
    ListModes[0].HDisplay = 1920;
    ListModes[0].VDisplay = 1080;
    ListModes[0].HTotal = 2750;
    ListModes[0].VTotal = 1125;
    ListModes[1].Fp3d = 1;
    ListModes[1].ClockKhz = 74176;
    ListModes[1].HDisplay = 1280;
    ListModes[1].VDisplay = 720;
    ListModes[1].HTotal = 1650;
    ListModes[1].VTotal = 750;
    CHECK_EQ(RkgDispEdidFp3dList(ListModes, 2, FpList, (uint32_t)sizeof(FpList)), 2);
    CHECK(strcmp(FpList, "1920x1080@24, 1280x720@60") == 0);

    // 同一副本链路上限为 200000（VSDB 与论坛块同值）：148500 kHz 的 720p60 帧封装仍置位。
    memcpy(Buf, g_EdidPixioFp3d, sizeof(Buf));
    Buf[158] = 0x28;                 // VSDB 最大 TMDS：150 -> 200 MHz（expect.txt 第 9 节）
    Buf[167] = 0x28;                 // 论坛块最大字符率：600 -> 200 MHz
    FixChecksum(Buf + 128);
    CHECK_EQ(Buf[255], 0x6E);                  // expect.txt 第 9 节的 200000 kHz 变体
    CHECK_EQ(RkgDispEdidParseEx(Buf, sizeof(Buf), &Lim, &Info, Modes,
                                RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Info.LinkMaxKhz, 200000);
    CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_VSDB);
    CHECK_EQ(Info.Stereo3d, 1);
    FpCount = 0;
    for (Index = 0; Index < Count; Index++) {
        CHECK_EQ(Modes[Index].Fp3d, (Modes[Index].Vic == 4) ? 1u : 0u);
        FpCount += Modes[Index].Fp3d;
    }
    CHECK_EQ(FpCount, 1);

    // 过滤的负例：链路上限 140000 低于 720p60 帧封装的 148500 kHz，唯一的 Fp3d 消失，整台显示器不报立体。
    Buf[158] = 0x1C;
    Buf[167] = 0x1C;
    FixChecksum(Buf + 128);
    CHECK_EQ(RkgDispEdidParseEx(Buf, sizeof(Buf), &Lim, &Info, Modes,
                                RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Info.LinkMaxKhz, 140000);
    CHECK_EQ(Info.Stereo3d, 0);
    for (Index = 0; Index < Count; Index++) {
        CHECK_EQ(Modes[Index].Fp3d, 0);
    }
}

// 一个色度覆盖结构是否整份为 0（返回 1 = 全 0）。
static int ColorimetryAllZero(const RKG_DISP_COLORIMETRY *C)
{
    uint32_t Index;

    for (Index = 0; Index < (uint32_t)sizeof(*C); Index++) {
        if (((const uint8_t *)C)[Index] != 0u) {
            return 0;
        }
    }
    return 1;
}

// 驱动的走法：写缓存时按 RkgDispEdidLimitsFor 的上限解析一次（能力字段不随上限变），类型 19 由
// RkgDispEdidColorimetryOf 从解析结果填。解析不成功时回 0、结果全 0，与驱动"EdidInfoValid 为 0 时不报"同口径。
static int ColorimetryFromEdid(const uint8_t *Edid, uint32_t Len, uint32_t Wire, RKG_DISP_COLORIMETRY *Out)
{
    RKG_DISP_EDID_LIMITS Lim;
    RKG_DISP_EDID_INFO   Info;
    uint32_t             Count = 0;

    memset(Out, 0, sizeof(*Out));
    RkgDispEdidLimitsFor(RKG_DISP_EDID_SOURCE_MAX_KHZ, 1u, &Lim);
    if (RkgDispEdidParseEx(Edid, Len, &Lim, &Info, NULL, 0, &Count) != RKG_DISP_EDID_OK) {
        return 0;
    }
    return RkgDispEdidColorimetryOf(&Info, Wire, Out);
}

// 按 EDID 填 DXGK_COLORIMETRY 的字段。两台真实 EDID 逐字段核对：Pixio PX27U Wave 有 HDR 静态
// 元数据块（最大/最大帧平均/最小亮度码 = 0x74/0x72/0x25，色度块 = 0xE0），第一个口的 Linkr 与 SAMZHE 都没有
// 这一块。线路位深由调用方给，这里同时核对它原样转交（值取 Pixio 1080p60、三个开关为缺省时目标模式表的那几位）。
static void TestColorimetry(void)
{
    // rgb 8、yuv444 8/10、yuv422 8/10/12（RkgDispCalcWireFormat 另行核对）。
    const uint32_t      Wire = 0x00038608u;
    RKG_DISP_COLORIMETRY Col;
    uint8_t             Buf[384];

    // ---- Pixio：基本块原色与白点（10 位编码）、HDR 静态元数据块的三个亮度码、色度块的 BT.2020 三位 ----
    memset(&Col, 0xAA, sizeof(Col));
    CHECK_EQ(ColorimetryFromEdid(g_EdidPixio, sizeof(g_EdidPixio), Wire, &Col), 1);
    CHECK_EQ(Col.Override, 1);
    CHECK_EQ(Col.RedX,   689);       // 0.673 × 1024
    CHECK_EQ(Col.RedY,   322);
    CHECK_EQ(Col.GreenX, 277);       // 0.270 × 1024
    CHECK_EQ(Col.GreenY, 656);       // 0.641 × 1024
    CHECK_EQ(Col.BlueX,  151);       // 0.147 × 1024
    CHECK_EQ(Col.BlueY,   36);       // 0.035 × 1024
    CHECK_EQ(Col.WhiteX, 318);       // 0.310 × 1024
    CHECK_EQ(Col.WhiteY, 316);
    CHECK_EQ(Col.MaxLuminance,          6160000u);   // 50 × 2^(116/32) = 616 nit，1/10000 nit
    CHECK_EQ(Col.MaxFullFrameLuminance, 5920000u);   // 50 × 2^(114/32) = 592 nit
    CHECK_EQ(Col.MinLuminance,          1297u);      // 616 × (37/255)^2 / 100 = 0.1297 nit
    CHECK_EQ(Col.Bt2020Rgb, 1);
    CHECK_EQ(Col.Bt2020Ycc, 1);
    CHECK_EQ(Col.St2084,    1);
    CHECK_EQ(Col.FormatBitDepths, Wire);

    // ---- 第一个口的 Linkr 与 SAMZHE：EDID 有效，但没有 HDR 静态元数据块 → 整份 0（系统约定全 0 = 不覆盖）----
    memset(&Col, 0xAA, sizeof(Col));
    CHECK_EQ(ColorimetryFromEdid(g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr), Wire, &Col), 0);
    CHECK_EQ(ColorimetryAllZero(&Col), 1);
    memset(&Col, 0xAA, sizeof(Col));
    CHECK_EQ(ColorimetryFromEdid(g_EdidLinkr, sizeof(g_EdidLinkr), Wire, &Col), 0);
    CHECK_EQ(ColorimetryAllZero(&Col), 1);

    // ---- 边界：不足一个块、头不对（解析不成功，不报）----
    memset(&Col, 0xAA, sizeof(Col));
    CHECK_EQ(ColorimetryFromEdid(g_EdidPixio, 100, Wire, &Col), 0);
    CHECK_EQ(ColorimetryAllZero(&Col), 1);
    memcpy(Buf, g_EdidPixio, sizeof(Buf));
    Buf[0] = 0x01;
    CHECK_EQ(ColorimetryFromEdid(Buf, sizeof(Buf), Wire, &Col), 0);

    // ---- 构造：最小亮度码 0（0 nit 是合法的覆盖值），最大亮度不变 ----
    memcpy(Buf, g_EdidPixio, sizeof(Buf));
    Buf[187] = 0x00;                 // HDR 静态元数据块的最小亮度码（块 1 的 181 起：0xE6 06 07 01 74 72 25）
    FixChecksum(Buf + 128);
    memset(&Col, 0, sizeof(Col));
    CHECK_EQ(ColorimetryFromEdid(Buf, sizeof(Buf), Wire, &Col), 1);
    CHECK_EQ(Col.MinLuminance, 0u);
    CHECK_EQ(Col.MaxLuminance, 6160000u);

    // ---- 构造：HDR 静态元数据块不声明静态元数据类型 1（字节 184 由 0x01 改 0x00）：三个亮度码不可用，整份不报 ----
    memcpy(Buf, g_EdidPixio, sizeof(Buf));
    Buf[184] = 0x00;
    FixChecksum(Buf + 128);
    memset(&Col, 0xAA, sizeof(Col));
    CHECK_EQ(ColorimetryFromEdid(Buf, sizeof(Buf), Wire, &Col), 0);
    CHECK_EQ(ColorimetryAllZero(&Col), 1);

    // ---- 构造：HDR 静态元数据块只有两个亮度码（载荷 5：去掉最小亮度码）：整份不报 ----
    memcpy(Buf, g_EdidPixio, sizeof(Buf));
    Buf[181] = 0xE5;                 // 头字节：标签 7、载荷 6 → 5；最小亮度码字节成为下一块的头（0x25 = 标签 1、载荷 5）
    FixChecksum(Buf + 128);
    memset(&Col, 0xAA, sizeof(Col));
    CHECK_EQ(ColorimetryFromEdid(Buf, sizeof(Buf), Wire, &Col), 0);

    // ---- 构造：色度块的声明字节清 0（只有亮度与原色，标准色度位全 0）----
    memcpy(Buf, g_EdidPixio, sizeof(Buf));
    Buf[175] = 0x00;                 // 色度数据块的声明字节（块 1 的 173 起：0xE3 05 0xE0 01，174 是扩展标签 0x05）
    FixChecksum(Buf + 128);
    memset(&Col, 0, sizeof(Col));
    CHECK_EQ(ColorimetryFromEdid(Buf, sizeof(Buf), Wire, &Col), 1);
    CHECK_EQ(Col.Bt2020Rgb, 0);
    CHECK_EQ(Col.Bt2020Ycc, 0);
    CHECK_EQ(Col.St2084,    1);      // ST2084 来自 HDR 静态元数据块，与色度块无关
    CHECK_EQ(Col.MaxLuminance, 6160000u);
}

// 一个 52 字节应答是否整份为 0（返回 1 = 全 0）。
static int AnswerAllZero(const RKG_DISP_COLORIMETRY_ANSWER *A)
{
    uint32_t Index;

    for (Index = 0; Index < (uint32_t)sizeof(*A); Index++) {
        if (((const uint8_t *)A)[Index] != 0u) {
            return 0;
        }
    }
    return 1;
}

// 线路位深的桩：edid_test 只链 dispout_edid.c（真的那份 RkgDispCalcWireFormat 在 dispout_calc.c，由
// hosttest_disp 的 D107 用真的那一个核对）。这里只把固定值转交给 52 字节里的 FormatBitDepths。
static uint32_t Type19StubWire(uint32_t DeepColor, uint32_t WireFormat, uint32_t Port,
                               const RKG_DISP_EDID_INFO *Info, uint32_t PixelKhz, uint32_t Vic, uint32_t SetTimings)
{
    (void)DeepColor;
    (void)WireFormat;
    (void)Port;
    (void)Info;
    (void)PixelKhz;
    (void)Vic;
    (void)SetTimings;
    return 0x00038608u;
}

// 类型 19 的判定与 52 字节应答（RkgDispEdidColorimetryQuery）。开发板次序是 DDC 把 EDID 读进缓存之后系统马上查
// 类型 19（`read: 256 byte(s) into target 0 cache, edid valid` 之后是类型 19），模式表随后才建。DDC 写缓存的同一处
// 解析一次、存下能力与模式列表（Tgt[].EdidInfo、EdidModes），类型 19 只读这两项。下面的 Q19FromCache 照写缓存那一处
// （dispout_ddc.c 的 RkgDispDdcLogEdid）按同一组上限解析，结果按 Tgt[] 的样子填进输入。
static RKG_DISP_EDID_INFO g_Q19Info;
static RKG_DISP_EDID_MODE g_Q19Modes[RKG_DISP_EDID_MAX_MODES];

static void Q19FromCache(RKG_DISP_COLORIMETRY_QUERY *Q, const uint8_t *Edid, uint32_t Len)
{
    RKG_DISP_EDID_LIMITS Lim;
    uint32_t             Count = 0;

    memset(&g_Q19Info, 0, sizeof(g_Q19Info));
    RkgDispEdidLimitsFor(600000u, Q->SetTimings, &Lim);
    Q->EdidInfoValid = (RkgDispEdidParseEx(Edid, Len, &Lim, &g_Q19Info, g_Q19Modes, RKG_DISP_EDID_MAX_MODES, &Count) ==
                        RKG_DISP_EDID_OK) ? 1u : 0u;
    Q->Info      = &g_Q19Info;
    Q->Modes     = g_Q19Modes;
    Q->ModeCount = (Q->EdidInfoValid != 0u) ? Count : 0u;
}

static uint32_t Type19ModeCtxWire(const void *Ctx, const RKG_DISP_EDID_INFO *Info, const RKG_DISP_EDID_MODE *Mode)
{
    uint32_t Extra = (Ctx != NULL) ? *(const uint32_t *)Ctx : 0u;

    (void)Info;
    if (Mode == NULL || Mode->Interlaced != 0u) {
        return 0u;
    }
    return Extra | 0x00000008u;
}

static void TestColorimetryQuery(void)
{
    RKG_DISP_COLORIMETRY_QUERY  Q;
    RKG_DISP_COLORIMETRY_ANSWER A;

    // 应答与 DXGK_COLORIMETRY 同为 52 字节（qai.c 的 C_ASSERT 在驱动构建里核同一件事）。
    CHECK_EQ(sizeof(A), 52u);

    // 两台显示器的开发板实测缓存：第一个口 Linkr 256 字节、第二个口 Pixio 384 字节，写缓存时都解析成功。
    memset(&Q, 0, sizeof(Q));
    Q.ContextValid    = 1;
    Q.TargetCount     = 2;
    Q.Target          = 1;
    Q.PixelKhz        = 148500;
    Q.Vic             = 16;
    Q.WireFormatFn    = Type19StubWire;
    Q19FromCache(&Q, g_EdidPixio, sizeof(g_EdidPixio));
    CHECK_EQ(Q.EdidInfoValid, 1u);

    // ---- Pixio（target 1，开发板实测 384 字节）：52 字节逐字段与 TestColorimetry 相同，色度坐标取存下的基本块字节 ----
    memset(&A, 0xAA, sizeof(A));
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_FILLED);
    CHECK_EQ(A.RedCx,   689);
    CHECK_EQ(A.RedCy,   322);
    CHECK_EQ(A.GreenCx, 277);
    CHECK_EQ(A.GreenCy, 656);
    CHECK_EQ(A.BlueCx,  151);
    CHECK_EQ(A.BlueCy,   36);
    CHECK_EQ(A.WhiteCx, 318);
    CHECK_EQ(A.WhiteCy, 316);
    CHECK_EQ(A.MaxLuminance,          6160000u);
    CHECK_EQ(A.MaxFullFrameLuminance, 5920000u);
    CHECK_EQ(A.MinLuminance,          1297u);
    CHECK_EQ(A.FormatBitDepths,       0x00038608u);
    CHECK_EQ(A.StandardColorimetryFlags, RKG_DISP_COLORIMETRY_FLAG_BT2020YCC |
                                         RKG_DISP_COLORIMETRY_FLAG_BT2020RGB |
                                         RKG_DISP_COLORIMETRY_FLAG_ST2084);
    // 存下的色度字节就是基本块字节 25～34
    CHECK_EQ(memcmp(g_Q19Info.Chroma, &g_EdidPixio[25], sizeof(g_Q19Info.Chroma)), 0);

    // ---- 第一个口的 Linkr（target 0，开发板实测 256 字节）：没有 HDR 静态元数据块 → 返回成功、52 字节整份 0（"不覆盖"） ----
    Q.Target = 0;
    Q19FromCache(&Q, g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr));
    memset(&A, 0xAA, sizeof(A));
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_NOTHING);
    CHECK_EQ(AnswerAllZero(&A), 1);
    Q19FromCache(&Q, g_EdidLinkr, sizeof(g_EdidLinkr));
    memset(&A, 0xAA, sizeof(A));
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_NOTHING);
    CHECK_EQ(AnswerAllZero(&A), 1);

    // ---- 写缓存时那一次没有校验或解析成功（缓存为空、长度不符）才拒绝：Pixio 声明 3 块 ----
    Q.Target = 1;
    Q19FromCache(&Q, g_EdidPixio, 128);
    CHECK_EQ(Q.EdidInfoValid, 0u);
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_NO_EDID);
    Q19FromCache(&Q, g_EdidPixio, 256);                 // 声明 3 块却只有 2 块（Pixio 的前 256 字节）
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_NO_EDID);
    Q19FromCache(&Q, g_EdidPixio, sizeof(g_EdidPixio) - 1);
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_NO_EDID);
    Q19FromCache(&Q, g_EdidPixio, sizeof(g_EdidPixio));
    Q.EdidInfoValid = 0;                                // 缓存为空（拔线清缓存后）
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_NO_EDID);
    Q.EdidInfoValid = 1;
    Q.Info = NULL;
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_NO_EDID);
    Q.Info = &g_Q19Info;
    // 没有模式列表：位深并集为 0，按 8 位 RGB 报
    Q.Modes = NULL;
    memset(&A, 0xAA, sizeof(A));
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_FILLED);
    CHECK_EQ(A.FormatBitDepths, 0x00000008u);
    Q.Modes = g_Q19Modes;

    // ---- 可选带上下文整条模式回调 WireFormatModeFn：非空时优先于 WireFormatFn，并透传 WireFormatCtx ----
    {
        uint32_t CtxBits = 0x00000010u;                 // RGB 10-bit 位（与回调内 8-bit 合成 0x18）

        Q.Target = 1;
        Q19FromCache(&Q, g_EdidPixio, sizeof(g_EdidPixio));
        Q.WireFormatFn     = Type19StubWire;
        Q.WireFormatModeFn = Type19ModeCtxWire;
        Q.WireFormatCtx    = &CtxBits;
        memset(&A, 0xAA, sizeof(A));
        CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_FILLED);
        CHECK_EQ(A.FormatBitDepths, 0x00000018u);
        Q.WireFormatModeFn = NULL;
        Q.WireFormatCtx    = NULL;
    }

    // ---- 其余拒绝：没有上下文、目标号越界、空指针 ----
    Q.ContextValid = 0;
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_NO_CONTEXT);
    Q.ContextValid = 1;
    Q.Target = 2;
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, &A), RKG_DISP_COLORIMETRY_BAD_TARGET);
    Q.Target = 1;
    CHECK_EQ(RkgDispEdidColorimetryQuery(NULL, &A), RKG_DISP_COLORIMETRY_BAD_INPUT);
    CHECK_EQ(RkgDispEdidColorimetryQuery(&Q, NULL), RKG_DISP_COLORIMETRY_SMALL_OUT);
}

int main(void)
{
    RKG_DISP_EDID_STATUS Status;
    RKG_DISP_EDID_INFO   Info;
    RKG_DISP_EDID_MODE        Modes[RKG_DISP_EDID_MAX_MODES];
    RKG_DISP_EDID_MODE        Vic;
    uint32_t           Count;
    uint32_t           Blocks;
    char               Mfg[4];
    uint8_t            Buffer[256];

    // ---- 校验：正例 ----
    Status = RkgDispEdidValidate(g_EdidLinkr, sizeof(g_EdidLinkr), &Blocks);
    CHECK_EQ(Status, RKG_DISP_EDID_OK);
    CHECK_EQ(Blocks, 2);

    Status = RkgDispEdidValidate(g_EdidCtest4k, sizeof(g_EdidCtest4k), &Blocks);
    CHECK_EQ(Status, RKG_DISP_EDID_OK);
    CHECK_EQ(Blocks, 2);

    Status = RkgDispEdidValidate(g_EdidDummy, sizeof(g_EdidDummy), &Blocks);
    CHECK_EQ(Status, RKG_DISP_EDID_OK);
    CHECK_EQ(Blocks, 1);

    CHECK_EQ(RkgDispEdidValidate(g_EdidNative, sizeof(g_EdidNative), NULL), RKG_DISP_EDID_OK);

    // ---- 校验：负例 ----
    CHECK_EQ(RkgDispEdidValidate(NULL, 256, &Blocks), RKG_DISP_EDID_BAD_PARAM);

    Status = RkgDispEdidValidate(g_EdidLinkr, 100, &Blocks);          // 截断输入
    CHECK_EQ(Status, RKG_DISP_EDID_SHORT);

    memcpy(Buffer, g_EdidLinkr, sizeof(Buffer));
    Buffer[127] ^= 0x01;                                             // 基础块校验和坏
    CHECK_EQ(RkgDispEdidValidate(Buffer, 256, &Blocks), RKG_DISP_EDID_BAD_CHECKSUM);

    memcpy(Buffer, g_EdidLinkr, sizeof(Buffer));
    Buffer[128 + 127] ^= 0x01;                                       // 扩展块校验和坏
    CHECK_EQ(RkgDispEdidValidate(Buffer, 256, &Blocks), RKG_DISP_EDID_BAD_CHECKSUM);

    memcpy(Buffer, g_EdidLinkr, sizeof(Buffer));
    Buffer[1] = 0xFE;                                                // 头损坏（应 FF）
    CHECK_EQ(RkgDispEdidValidate(Buffer, 256, &Blocks), RKG_DISP_EDID_BAD_HEADER);

    memcpy(Buffer, g_EdidDummy, sizeof(g_EdidDummy));                // 只有 128 字节的基础块，下面也只校验 128 字节
    Buffer[126] = 0xFF;                                              // 声明 255 个扩展块
    CHECK_EQ(RkgDispEdidValidate(Buffer, 128, &Blocks), RKG_DISP_EDID_BAD_EXT_COUNT);

    Status = RkgDispEdidValidate(g_EdidCtest4k, 128, &Blocks);        // 声明 2 块只给 1 块
    CHECK_EQ(Status, RKG_DISP_EDID_SHORT);

    // ---- 单块校验：DDC 逐块读时用 ----
    CHECK_EQ(RkgDispEdidBlockOk(NULL, 0), 0);
    CHECK_EQ(RkgDispEdidBlockOk(g_EdidLinkr, 0), 1);                 // 基础块：头与校验和都对
    CHECK_EQ(RkgDispEdidBlockOk(g_EdidLinkr + 128, 1), 1);           // 扩展块只核校验和
    CHECK_EQ(RkgDispEdidBlockOk(g_EdidPixio + 256, 2), 1);           // 第 3 块（DisplayID）自洽，解析器才跳过它
    memcpy(Buffer, g_EdidLinkr, sizeof(Buffer));
    Buffer[1] = 0xFE;                                                // 头坏：块 0 不通过
    CHECK_EQ(RkgDispEdidBlockOk(Buffer, 0), 0);
    CHECK_EQ(RkgDispEdidBlockOk(Buffer + 128, 1), 1);                // 只看自己那块：头坏不影响扩展块
    memcpy(Buffer, g_EdidLinkr, sizeof(Buffer));
    Buffer[127] ^= 0x01;                                             // 基础块校验和坏、头仍对
    CHECK_EQ(RkgDispEdidBlockOk(Buffer, 0), 0);
    memcpy(Buffer, g_EdidLinkr + 128, 128);
    Buffer[127] ^= 0x01;                                             // 扩展块校验和坏
    CHECK_EQ(RkgDispEdidBlockOk(Buffer, 1), 0);

    // ---- VIC 查表 ----
    CHECK_EQ(RkgDispEdidModeFromVic(16, &Vic), 1);
    CHECK_EQ(Vic.ClockKhz, 148500);
    CHECK_EQ(Vic.HTotal, 2200);
    CHECK_EQ(Vic.VTotal, 1125);
    CHECK_EQ(Vic.HSyncPositive, 1);
    CHECK_EQ(Vic.VSyncPositive, 1);

    CHECK_EQ(RkgDispEdidModeFromVic(95, &Vic), 1);
    CHECK_EQ(Vic.ClockKhz, 297000);
    CHECK_EQ(Vic.HTotal, 4400);
    CHECK_EQ(Vic.VTotal, 2250);

    CHECK_EQ(RkgDispEdidModeFromVic(1, &Vic), 1);                          // 640x480@60，负极性
    CHECK_EQ(Vic.HSyncPositive, 0);
    CHECK_EQ(Vic.VSyncPositive, 0);

    // VIC 表含 4K50/60 的六档，97 在表内（3840x2160@60，594 MHz）。4K60 要能由 EDID 解析出来。
    // 594 MHz 会不会报到系统由调用方传的时钟上限判，旧入口仍收不到它。
    CHECK_EQ(RkgDispEdidModeFromVic(97, &Vic), 1);                         // 3840x2160@60，594 MHz
    CHECK_EQ(Vic.ClockKhz, 594000);
    CHECK_EQ(Vic.HDisplay, 3840);
    CHECK_EQ(Vic.HTotal, 4400);
    CHECK_EQ(Vic.VTotal, 2250);
    CHECK_EQ(Vic.HSyncPositive, 1);
    CHECK_EQ(Vic.VSyncPositive, 1);
    // VIC 91、92 与 108～116 按 Linux edid_cea_modes_1 补入。期望值逐档转抄
    // ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c 的 DRM_MODE 一行：时钟、八个边界、两个极性都是正
    {
        static const uint32_t kAdded[11][10] = {
            {  91, 371250, 2560, 2778, 2822, 2970, 1080, 1084, 1089, 1250 },
            {  92, 495000, 2560, 3108, 3152, 3300, 1080, 1084, 1089, 1250 },
            { 108,  90000, 1280, 2240, 2280, 2500,  720,  725,  730,  750 },
            { 109,  90000, 1280, 2240, 2280, 2500,  720,  725,  730,  750 },
            { 110,  99000, 1680, 2490, 2530, 2750,  720,  725,  730,  750 },
            { 111, 148500, 1920, 2558, 2602, 2750, 1080, 1084, 1089, 1125 },
            { 112, 148500, 1920, 2558, 2602, 2750, 1080, 1084, 1089, 1125 },
            { 113, 198000, 2560, 3558, 3602, 3750, 1080, 1084, 1089, 1100 },
            { 114, 594000, 3840, 5116, 5204, 5500, 2160, 2168, 2178, 2250 },
            { 115, 594000, 4096, 5116, 5204, 5500, 2160, 2168, 2178, 2250 },
            { 116, 594000, 3840, 5116, 5204, 5500, 2160, 2168, 2178, 2250 },
        };
        uint32_t K;

        for (K = 0; K < 11u; K++) {
            CHECK_EQ(RkgDispEdidModeFromVic((uint8_t)kAdded[K][0], &Vic), 1);
            CHECK_EQ(Vic.ClockKhz, kAdded[K][1]);
            CHECK_EQ(Vic.HDisplay, kAdded[K][2]);
            CHECK_EQ(Vic.HSyncStart, kAdded[K][3]);
            CHECK_EQ(Vic.HSyncEnd, kAdded[K][4]);
            CHECK_EQ(Vic.HTotal, kAdded[K][5]);
            CHECK_EQ(Vic.VDisplay, kAdded[K][6]);
            CHECK_EQ(Vic.VSyncStart, kAdded[K][7]);
            CHECK_EQ(Vic.VSyncEnd, kAdded[K][8]);
            CHECK_EQ(Vic.VTotal, kAdded[K][9]);
            CHECK(Vic.HSyncPositive == 1 && Vic.VSyncPositive == 1);
        }
    }
    CHECK_EQ(RkgDispEdidModeFromVic(117, &Vic), 0);                        // 4K100（1188 MHz，FRL）不收
    CHECK_EQ(RkgDispEdidModeFromVic(121, &Vic), 0);                        // 5120x2160，宽度超过视频端口上限
    // 隔行的九项按 Linux edid_cea_modes_1 的 INTERLACE 各项收录，数值逐档转抄（时钟、八个边界、两个极性、
    // 隔行位）。VIC 39 是 1080i50 的 72 MHz 一档（V 负极性），与 VIC 20 的 74.25 MHz 不是同一条。
    {
        static const uint32_t kIlaced[9][11] = {
            {   5,  74250, 1920, 2008, 2052, 2200, 1080, 1084, 1094, 1125, 0x3 },
            {  10,  54000, 2880, 2956, 3204, 3432,  480,  488,  494,  525, 0x0 },
            {  11,  54000, 2880, 2956, 3204, 3432,  480,  488,  494,  525, 0x0 },
            {  20,  74250, 1920, 2448, 2492, 2640, 1080, 1084, 1094, 1125, 0x3 },
            {  25,  54000, 2880, 2928, 3180, 3456,  576,  580,  586,  625, 0x0 },
            {  26,  54000, 2880, 2928, 3180, 3456,  576,  580,  586,  625, 0x0 },
            {  39,  72000, 1920, 1952, 2120, 2304, 1080, 1126, 1136, 1250, 0x1 },
            {  40, 148500, 1920, 2448, 2492, 2640, 1080, 1084, 1094, 1125, 0x3 },
            {  46, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1094, 1125, 0x3 },
        };
        uint32_t K;

        for (K = 0; K < 9u; K++) {
            CHECK_EQ(RkgDispEdidModeFromVic(kIlaced[K][0], &Vic), 1);
            CHECK_EQ(Vic.ClockKhz, kIlaced[K][1]);
            CHECK_EQ(Vic.HDisplay, kIlaced[K][2]);
            CHECK_EQ(Vic.HSyncStart, kIlaced[K][3]);
            CHECK_EQ(Vic.HSyncEnd, kIlaced[K][4]);
            CHECK_EQ(Vic.HTotal, kIlaced[K][5]);
            CHECK_EQ(Vic.VDisplay, kIlaced[K][6]);
            CHECK_EQ(Vic.VSyncStart, kIlaced[K][7]);
            CHECK_EQ(Vic.VSyncEnd, kIlaced[K][8]);
            CHECK_EQ(Vic.VTotal, kIlaced[K][9]);
            CHECK_EQ(Vic.HSyncPositive, kIlaced[K][10] & 1u);
            CHECK_EQ(Vic.VSyncPositive, (kIlaced[K][10] >> 1) & 1u);
            CHECK_EQ(Vic.Interlaced, 1u);
        }
    }
    CHECK_EQ(RkgDispEdidModeFromVic(6, &Vic), 0);                          // 720(1440)x480i，像素重复，不收
    CHECK_EQ(RkgDispEdidModeFromVic(22, &Vic), 0);                         // 720(1440)x576i，像素重复，不收
    CHECK_EQ(RkgDispEdidModeFromVic(0, &Vic), 0);

    // ---- 厂商字符串 / 状态名 ----
    RkgDispEdidManufacturerString(0x54F2, Mfg);
    CHECK_EQ(strcmp(Mfg, "UGR"), 0);
    RkgDispEdidManufacturerString(0x0DD4, Mfg);
    CHECK_EQ(strcmp(Mfg, "CNT"), 0);
    RkgDispEdidManufacturerString(0x12AD, Mfg);
    CHECK_EQ(strcmp(Mfg, "DUM"), 0);

    CHECK_EQ(strcmp(RkgDispEdidStatusName(RKG_DISP_EDID_OK), "OK"), 0);
    CHECK_EQ(strcmp(RkgDispEdidStatusName(RKG_DISP_EDID_BAD_CHECKSUM), "BAD_CHECKSUM"), 0);
    CHECK_EQ(strcmp(RkgDispEdidStatusName(RKG_DISP_EDID_BAD_EXT_COUNT), "BAD_EXT_COUNT"), 0);

    // ---- Parse 参数检查 ----
    CHECK_EQ(ParseRgb297(g_EdidLinkr, 256, &Info, Modes, RKG_DISP_EDID_MAX_MODES, NULL), RKG_DISP_EDID_BAD_PARAM);
    CHECK_EQ(ParseRgb297(g_EdidLinkr, 256, &Info, NULL, 2, &Count), RKG_DISP_EDID_BAD_PARAM);
    CHECK_EQ(ParseRgb297(g_EdidLinkr, 100, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_SHORT);

    // ---- Linkr：完整解析（info + 15 个去重排序后的模式；VIC 5 的 1080i60 是新收的隔行一条）----
    Status = ParseRgb297(g_EdidLinkr, sizeof(g_EdidLinkr), &Info, Modes,
                             RKG_DISP_EDID_MAX_MODES, &Count);
    CHECK_EQ(Status, RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 15);

    CHECK_EQ(Info.ManufacturerId, 0x54F2);
    CHECK_EQ(Info.ProductCode, 0xFFFF);
    CHECK_EQ(Info.SerialNumber, 0x20200210);
    CHECK_EQ(Info.Week, 28);
    CHECK_EQ(Info.Year, 2016);
    CHECK_EQ(Info.Version, 1);
    CHECK_EQ(Info.Revision, 3);
    CHECK_EQ(strcmp(Info.MonitorName, "SAMZHE"), 0);
    CHECK_EQ(Info.HasRangeLimits, 1);
    CHECK_EQ(Info.MinVertRate, 29);
    CHECK_EQ(Info.MaxVertRate, 120);
    CHECK_EQ(Info.MinHorzKhz, 31);
    CHECK_EQ(Info.MaxHorzKhz, 140);
    CHECK_EQ(Info.MaxPixelClockMhz, 600);
    // 可变刷新率判定要读的三个字节与论坛块的两个 VRR 值：特征字节 bit0 = 0（没有连续频率），
    // 范围描述符的偏移位与标志都是 0x00，没有论坛块所以两个 VRR 值都是 0。
    CHECK_EQ(Info.Features, 0xEA);
    CHECK_EQ(Info.RangeOffsets, 0x00);
    CHECK_EQ(Info.RangeFlags, 0x00);
    CHECK_EQ(Info.HfVrrMin, 0);
    CHECK_EQ(Info.HfVrrMax, 0);
    CHECK_EQ(Info.HasCta, 1);
    CHECK_EQ(Info.CtaRevision, 3);
    CHECK_EQ(Info.CtaNativeDtdCount, 4);

    // 排序：首选 1080p60 置顶；4K30/25/24/17 → 1600p@30 → 1440p@30 → 1080p120 → 1080i60/30 → 1080p25/24
    // → 720p60 → 720x480 → 640x480。720x480 由 SVD 2/3 合并（vic 保留 2）。1080i60（VIC 5）与 1080p30（VIC 34）
    // 的面积与刷新率相同，按收集顺序排在 1080p30 之前（VIC 5 在 VDB 里先出现）；二者不是同一条模式，不合并。
    CheckMode(Modes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 1, 0, 16);
    CheckMode(Modes, 1, 297000, 3840, 4016, 4104, 4400, 2160, 2168, 2178, 2250, 1, 1, 0, 0, 95);
    CheckMode(Modes, 2, 297000, 3840, 4896, 4984, 5280, 2160, 2168, 2178, 2250, 1, 1, 0, 0, 94);
    CheckMode(Modes, 3, 297000, 3840, 5116, 5204, 5500, 2160, 2168, 2178, 2250, 1, 1, 0, 0, 93);
    CheckMode(Modes, 4, 151100, 3840, 3888, 3920, 4000, 2160, 2163, 2168, 2222, 1, 1, 0, 0, 0);
    CheckMode(Modes, 5, 134250, 2560, 2608, 2640, 2720, 1600, 1603, 1609, 1646, 1, 0, 0, 0, 0);
    CheckMode(Modes, 6, 120850, 2560, 2608, 2640, 2720, 1440, 1443, 1448, 1481, 1, 0, 0, 0, 0);
    CheckMode(Modes, 7, 297000, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0, 0, 0);
    CheckModeIlaced(Modes, 8, 74250, 1920, 2008, 2052, 2200, 1080, 1084, 1094, 1125, 1, 1, 0, 0, 5, 1);
    CheckMode(Modes, 9, 74250, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0, 0, 34);
    CheckMode(Modes, 10, 74250, 1920, 2448, 2492, 2640, 1080, 1084, 1089, 1125, 1, 1, 0, 0, 33);
    CheckMode(Modes, 11, 74250, 1920, 2558, 2602, 2750, 1080, 1084, 1089, 1125, 1, 1, 0, 0, 32);
    CheckMode(Modes, 12, 74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, 1, 1, 0, 0, 4);
    CheckMode(Modes, 13, 27000, 720, 736, 798, 858, 480, 489, 495, 525, 0, 0, 0, 0, 2);
    CheckMode(Modes, 14, 25175, 640, 656, 752, 800, 480, 490, 492, 525, 0, 0, 0, 0, 1);

    // ---- Pixio PX27U Wave（丝印 HDMI 2 实测）：3 块，DisplayID 块跳过 ----
    {
        uint32_t PixioBlocks = 0;
        uint32_t PrefCount   = 0;
        uint32_t Index;

        CHECK_EQ(RkgDispEdidValidate(g_EdidPixio, sizeof(g_EdidPixio), &PixioBlocks), RKG_DISP_EDID_OK);
        CHECK_EQ(PixioBlocks, 3);
        Status = ParseRgb297(g_EdidPixio, sizeof(g_EdidPixio), &Info, Modes,
                                 RKG_DISP_EDID_MAX_MODES, &Count);
        CHECK_EQ(Status, RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 8);

        RkgDispEdidManufacturerString(Info.ManufacturerId, Mfg);
        CHECK_EQ(Info.ManufacturerId, 0x430F);
        CHECK_EQ(strcmp(Mfg, "PXO"), 0);
        CHECK_EQ(Info.ProductCode, 0x2700);           // edid-decode "Model: 9984"
        CHECK_EQ(Info.SerialNumber, 0);
        CHECK_EQ(Info.Week, 22);
        CHECK_EQ(Info.Year, 2024);
        CHECK_EQ(Info.Version, 1);
        CHECK_EQ(Info.Revision, 3);
        CHECK_EQ(strcmp(Info.MonitorName, "PX27U Wave"), 0);
        CHECK_EQ(Info.HasRangeLimits, 1);
        CHECK_EQ(Info.MinVertRate, 48);
        CHECK_EQ(Info.MaxVertRate, 160);
        CHECK_EQ(Info.MinHorzKhz, 108);
        CHECK_EQ(Info.MaxHorzKhz, 255);
        CHECK_EQ(Info.MaxPixelClockMhz, 1490);
        // 特征字节 bit0 = 0（0x2A，没有连续频率）；范围描述符的偏移位与标志都是 0x00；论坛块存在但
        // VRRmin 与 VRRmax 都是 0（"参考待补"的 HF-VSDB 只有 ALLM）。
        CHECK_EQ(Info.Features, 0x2A);
        CHECK_EQ(Info.RangeOffsets, 0x00);
        CHECK_EQ(Info.RangeFlags, 0x00);
        CHECK_EQ(Info.HasHfBlock, 1);
        CHECK_EQ(Info.HfVrrMin, 0);
        CHECK_EQ(Info.HfVrrMax, 0);
        CHECK_EQ(Info.HasCta, 1);
        CHECK_EQ(Info.CtaRevision, 3);
        CHECK_EQ(Info.CtaNativeDtdCount, 1);

        // 首选 = 第一个过滤后仍可用的 DTD（DTD2 1080p60，V 负极性）；显示器真首选 DTD1（4K60 594 MHz）
        // 已被 297 MHz 上限滤掉。面积最大的可用模式 2560x1440@60（CTA DTD3）排第二。
        // VIC16 是 1080p60 的正极性版本，与 DTD2 极性不同，不合并（下标 3，native）。
        // 被滤掉的：DTD1 / DTD4、VIC 96 / 97 / 118（594 / 1188 MHz）、VIC 3（与 VIC 2 合并）。
        CheckMode(Modes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 0, 1, 0, 0);
        CheckMode(Modes, 1, 241700, 2560, 2608, 2640, 2720, 1440, 1443, 1448, 1481, 1, 0, 0, 0, 0);
        CheckMode(Modes, 2, 297000, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0, 0, 63);
        CheckMode(Modes, 3, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0, 1, 16);
        CheckMode(Modes, 4, 148500, 1920, 2448, 2492, 2640, 1080, 1084, 1089, 1125, 1, 1, 0, 0, 31);
        CheckMode(Modes, 5, 74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, 1, 1, 0, 0, 4);
        CheckMode(Modes, 6, 27000, 720, 736, 798, 858, 480, 489, 495, 525, 0, 0, 0, 0, 2);
        CheckMode(Modes, 7, 25175, 640, 656, 752, 800, 480, 490, 492, 525, 0, 0, 0, 0, 1);

        for (Index = 0; Index < Count; Index++) {
            PrefCount += Modes[Index].Preferred;
            CHECK_EQ(ModeBroken(&Modes[Index]), 0);
            CHECK(Modes[Index].HDisplay != 3840);     // 没有 ≤ 297 MHz 的 4K 模式（无 VIC 95）
        }
        CHECK_EQ(PrefCount, 1);
    }

    TestS3dEdid();
    TestColorimetry();
    TestColorimetryQuery();
    // ---- CTEST-4K：CTA 合并/过滤（594MHz、立体声 DTD 与 Y420VDB 全部丢弃，隔行 DTD 收下）----
    Status = ParseRgb297(g_EdidCtest4k, sizeof(g_EdidCtest4k), &Info, Modes,
                             RKG_DISP_EDID_MAX_MODES, &Count);
    CHECK_EQ(Status, RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 5);

    CHECK_EQ(Info.ManufacturerId, 0x0DD4);
    CHECK_EQ(Info.ProductCode, 0x1234);
    CHECK_EQ(Info.SerialNumber, 1);
    CHECK_EQ(Info.Week, 5);
    CHECK_EQ(Info.Year, 2020);
    CHECK_EQ(strcmp(Info.MonitorName, "CTEST-4K"), 0);
    CHECK_EQ(Info.HasRangeLimits, 1);
    CHECK_EQ(Info.MinVertRate, 24);
    CHECK_EQ(Info.MaxVertRate, 120);
    CHECK_EQ(Info.MinHorzKhz, 30);
    CHECK_EQ(Info.MaxHorzKhz, 140);
    CHECK_EQ(Info.MaxPixelClockMhz, 620);
    CHECK_EQ(Info.HasCta, 1);
    CHECK_EQ(Info.CtaNativeDtdCount, 0);

    CheckMode(Modes, 0, 297000, 3840, 4016, 4104, 4400, 2160, 2168, 2178, 2250, 1, 1, 1, 0, 95);
    CheckMode(Modes, 1, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0, 0, 16);
    // 扩展块第 0 个 DTD（01 1D 80 18 71 38 2D 40 58 2C 4A 00 0F 08 AC 00 00 9E）：标志位为隔行，DTD 里已是整帧值
    // （场高 1080 不在 CEA 隔行表的"高的一半"里），按 Linux 规则不再翻倍。
    CheckModeIlaced(Modes, 2, 74250, 1920, 2008, 2052, 2200, 1080, 1084, 1094, 1125, 1, 1, 0, 0, 0, 1);
    CheckMode(Modes, 3, 74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, 1, 1, 0, 0, 4);
    CheckMode(Modes, 4, 25175, 640, 656, 752, 800, 480, 490, 492, 525, 0, 0, 0, 0, 1);

    // ---- DUMMY：无 DTD / 无 CTA → 0 个模式 ----
    Status = ParseRgb297(g_EdidDummy, sizeof(g_EdidDummy), &Info, Modes,
                             RKG_DISP_EDID_MAX_MODES, &Count);
    CHECK_EQ(Status, RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 0);
    CHECK_EQ(strcmp(Info.MonitorName, ""), 0);
    CHECK_EQ(Info.HasRangeLimits, 0);
    CHECK_EQ(Info.HasCta, 0);

    // ---- NATIVE：首选回退到首个 native SVD ----
    Status = ParseRgb297(g_EdidNative, sizeof(g_EdidNative), &Info, Modes,
                             RKG_DISP_EDID_MAX_MODES, &Count);
    CHECK_EQ(Status, RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 2);
    CheckMode(Modes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 1, 1, 16);
    CheckMode(Modes, 1, 74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, 1, 1, 0, 0, 4);

    // ---- 输出截断：max_modes 小于实际模式数 ----
    Status = ParseRgb297(g_EdidCtest4k, sizeof(g_EdidCtest4k), NULL, Modes, 2, &Count);
    CHECK_EQ(Status, RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 2);
    CHECK_EQ(Modes[0].ClockKhz, 297000);
    CHECK_EQ(Modes[0].Preferred, 1);
    CHECK_EQ(Modes[1].ClockKhz, 148500);

    // ---- info/modes 可空：只要 out_count ----
    Status = ParseRgb297(g_EdidDummy, sizeof(g_EdidDummy), NULL, NULL, 0, &Count);
    CHECK_EQ(Status, RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 0);

    // ---- 两个 CTA 块：数据块只走一遍，收模式按记下的 SVD 逐块收 ----
    // 基础块取 NATIVE（无 DTD），扩展块数改 2。块 1：VDB{4}。块 2：Y420VDB{97}、VDB{native 16}、空的 Y420CMDB。
    // 期望：块 1 的 SVD 先收（首个 SVD 是 VIC 4），块 2 的 Y420VDB 项按 4:2:0 收、不带 native，块 2 的 VDB 项带 native
    // 并成为首选；空的 Y420CMDB 只覆盖视频数据块的 SVD（4 与 16），不含 Y420VDB 的 97。
    {
        static uint8_t   Cta3[384];
        RKG_DISP_EDID_LIMITS Lim3;
        static const uint8_t Blk1[] = { 0x02, 0x03, 0x06, 0x00, 0x41, 0x04 };
        static const uint8_t Blk2[] = { 0x02, 0x03, 0x0B, 0x00, 0xE2, 0x0E, 0x61, 0x41, 0x90, 0xE1, 0x0F };

        memset(Cta3, 0, sizeof(Cta3));
        memcpy(Cta3, g_EdidNative, 128);
        Cta3[126] = 2;
        FixChecksum(Cta3);
        memcpy(Cta3 + 128, Blk1, sizeof(Blk1));
        FixChecksum(Cta3 + 128);
        memcpy(Cta3 + 256, Blk2, sizeof(Blk2));
        FixChecksum(Cta3 + 256);
        Lim3.MaxClockKhz = 600000u;
        Lim3.MaxHActive  = 0xFFFFu;
        Lim3.MaxVActive  = 0xFFFFu;
        Lim3.UseLinkMax  = 0u;
        Lim3.Y420        = 1u;
        Status = RkgDispEdidParseEx(Cta3, sizeof(Cta3), &Lim3, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count);
        CHECK_EQ(Status, RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 3);
        CHECK_EQ(Modes[0].Vic, 16);
        CHECK_EQ(Modes[0].Preferred, 1);
        CHECK_EQ(Modes[0].Native, 1);
        CHECK_EQ(Modes[1].Vic, 97);
        CHECK_EQ(Modes[1].Native, 0);
        CHECK_EQ(Modes[2].Vic, 4);
        CHECK_EQ(Modes[2].Preferred, 0);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420VdbVic, 97), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 4), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 16), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 97), 0);

        // 块 2 置为修订 2：没有数据块集合，块 2 的三个数据块都不读，仅剩块 1 的 VIC 4（首个 SVD 即首选）。
        Cta3[256 + 1] = 0x02;
        FixChecksum(Cta3 + 256);
        Status = RkgDispEdidParseEx(Cta3, sizeof(Cta3), &Lim3, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count);
        CHECK_EQ(Status, RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 1);
        CHECK_EQ(Modes[0].Vic, 4);
        CHECK_EQ(Modes[0].Preferred, 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420VdbVic, 97), 0);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 4), 0);
    }

    // ======== 健壮性负例与小修回归 ========

    // ---- 校验失败时 Info 清零 ----
    memset(&Info, 0xCC, sizeof(Info));
    CHECK_EQ(ParseRgb297(g_EdidLinkr, 100, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_SHORT);
    CHECK_EQ(Info.HasCta, 0);
    CHECK_EQ(Info.MonitorName[0], 0);

    // ---- 扩展块数边界：8 个扩展超限；7 个但只给 256 字节 → SHORT（不越界读）----
    memcpy(Buffer, g_EdidDummy, 128);
    Buffer[126] = 8;
    FixChecksum(Buffer);
    CHECK_EQ(RkgDispEdidValidate(Buffer, 256, &Blocks), RKG_DISP_EDID_BAD_EXT_COUNT);
    Buffer[126] = 7;
    FixChecksum(Buffer);
    CHECK_EQ(RkgDispEdidValidate(Buffer, 256, &Blocks), RKG_DISP_EDID_SHORT);

    // ---- CTA d（字节 2）< 4 或 > 127：整块不解析，不出垃圾模式 ----
    {
        static const uint8_t BadD[] = { 0, 1, 2, 3, 128, 200, 255 };
        uint32_t k;

        for (k = 0; k < sizeof(BadD); k++) {
            memcpy(Buffer, g_EdidNative, 256);
            Buffer[128 + 2] = BadD[k];
            FixChecksum(Buffer + 128);
            Status = ParseRgb297(Buffer, 256, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count);
            CHECK_EQ(Status, RKG_DISP_EDID_OK);
            CHECK_EQ(Count, 0);
            CHECK_EQ(Info.HasCta, 1);
        }
    }

    // d = 127：数据块区到校验和前一字节为止（其余全 0 = 长度 0 的块），无 DTD 区
    memcpy(Buffer, g_EdidNative, 256);
    Buffer[128 + 2] = 127;
    FixChecksum(Buffer + 128);
    CHECK_EQ(ParseRgb297(Buffer, 256, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 2);

    // ---- 数据块长度越过 d：停止扫描，越界块里的 SVD 不收 ----
    memcpy(Buffer, g_EdidNative, 256);
    Buffer[128 + 4] = 0x45;                                          // VDB 声明 5 字节，d = 7
    FixChecksum(Buffer + 128);
    CHECK_EQ(ParseRgb297(Buffer, 256, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 0);

    // ---- CTA 修订 2：无数据块集合，但 DTD 照收（对齐 EDK2）----
    memcpy(Buffer, g_EdidNative, 256);
    Buffer[128 + 1] = 2;
    Buffer[128 + 2] = 4;
    memcpy(Buffer + 128 + 4, g_EdidLinkr + 54, 18);                   // 1080p60 DTD
    FixChecksum(Buffer + 128);
    CHECK_EQ(ParseRgb297(Buffer, 256, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 1);
    CheckMode(Modes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 1, 0, 0);

    // ---- 首选 = 首个 DTD，即使它与先收的 SVD 重复（VDB{4,16} + CTA DTD 1080p60）----
    memcpy(Buffer, g_EdidNative, 256);
    Buffer[128 + 5] = 0x04;
    Buffer[128 + 6] = 0x10;
    memcpy(Buffer + 128 + 7, g_EdidLinkr + 54, 18);
    FixChecksum(Buffer + 128);
    CHECK_EQ(ParseRgb297(Buffer, 256, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 2);
    CheckMode(Modes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 1, 0, 16);
    CheckMode(Modes, 1, 74250, 1280, 1390, 1430, 1650, 720, 725, 730, 750, 1, 1, 0, 0, 4);

    // ---- 基础块 DTD 合理性：有效区 < 64、同步脉宽 0 拒收；total 不够时撑到 sync_end + 1 ----
    memcpy(Buffer, g_EdidDummy, 128);
    memcpy(Buffer + 54, g_EdidLinkr + 54, 18);
    Buffer[54 + 2] = 0x20;
    Buffer[54 + 4] &= 0x0F;                                          // HActive = 32
    FixChecksum(Buffer);
    CHECK_EQ(ParseRgb297(Buffer, 128, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 0);

    memcpy(Buffer + 54, g_EdidLinkr + 54, 18);
    Buffer[54 + 9] = 0;
    Buffer[54 + 11] &= (uint8_t)~0x30;                               // HSync 脉宽 0
    FixChecksum(Buffer);
    CHECK_EQ(ParseRgb297(Buffer, 128, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 0);

    memcpy(Buffer + 54, g_EdidLinkr + 54, 18);
    Buffer[54 + 3] = 0x10;
    Buffer[54 + 4] &= 0xF0;                                          // HBlank = 16 → HTotal 1936 < HSyncEnd 2052
    Buffer[54 + 6] = 0x02;
    Buffer[54 + 7] &= 0xF0;                                          // VBlank = 2 → VTotal 1082 < VSyncEnd 1089
    FixChecksum(Buffer);
    CHECK_EQ(ParseRgb297(Buffer, 128, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 1);
    CheckMode(Modes, 0, 148500, 1920, 2008, 2052, 2053, 1080, 1084, 1089, 1090, 1, 1, 1, 0, 0);

    // ---- 隔行 DTD：CEA 隔行表的换算（expect.txt 第 4 节五例）----
    // EDID 对隔行有两种编码口径：1080i60 与 1080i50 的场高 540 命中 CEA 隔行表（1920，1080 的一半）→ 纵向四值
    // 乘 2、总行数再或 1；1600×540 的宽不在表里 → 纵向值不变、只记隔行；1080p60 参照不变；立体位（bits 6:5）仍丢。
    {
        static const uint8_t kField60[18] = { 0x01, 0x1D, 0x80, 0x18, 0x71, 0x1C, 0x16, 0x20, 0x58,
                                              0x2C, 0x25, 0x00, 0x10, 0x1E, 0x21, 0x00, 0x00, 0x9E };
        static const uint8_t kField50[18] = { 0x01, 0x1D, 0x80, 0xD0, 0x72, 0x1C, 0x16, 0x20, 0x10,
                                              0x2C, 0x25, 0x80, 0x10, 0x1E, 0x21, 0x00, 0x00, 0x9E };
        static const uint8_t kNonCea[18] = { 0x01, 0x1D, 0x40, 0x58, 0x62, 0x1C, 0x16, 0x20, 0x58,
                                             0x2C, 0x25, 0x00, 0x10, 0x1E, 0x21, 0x00, 0x00, 0x9E };
        static const uint8_t kProg[18]   = { 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58,
                                             0x2C, 0x45, 0x00, 0x10, 0x1E, 0x21, 0x00, 0x00, 0x1E };
        static const uint8_t kStereo[18] = { 0x01, 0x1D, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58,
                                             0x2C, 0x45, 0x00, 0x10, 0x1E, 0x21, 0x00, 0x00, 0x3E };

        memcpy(Buffer, g_EdidDummy, 128);
        memcpy(Buffer + 54, kField60, 18);
        FixChecksum(Buffer);
        CHECK_EQ(ParseRgb297(Buffer, 128, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 1);
        CheckModeIlaced(Modes, 0, 74250, 1920, 2008, 2052, 2200, 1080, 1084, 1094, 1125, 1, 1, 1, 0, 0, 1);

        memcpy(Buffer + 54, kField50, 18);
        FixChecksum(Buffer);
        CHECK_EQ(ParseRgb297(Buffer, 128, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 1);
        CheckModeIlaced(Modes, 0, 74250, 1920, 2448, 2492, 2640, 1080, 1084, 1094, 1125, 1, 1, 1, 0, 0, 1);

        memcpy(Buffer + 54, kNonCea, 18);
        FixChecksum(Buffer);
        CHECK_EQ(ParseRgb297(Buffer, 128, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 1);
        CheckModeIlaced(Modes, 0, 74250, 1600, 1688, 1732, 2200, 540, 542, 547, 562, 1, 1, 1, 0, 0, 1);

        memcpy(Buffer + 54, kProg, 18);
        FixChecksum(Buffer);
        CHECK_EQ(ParseRgb297(Buffer, 128, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 1);
        CheckModeIlaced(Modes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 1, 0, 0, 0);

        memcpy(Buffer + 54, kStereo, 18);
        FixChecksum(Buffer);
        CHECK_EQ(ParseRgb297(Buffer, 128, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 0);                                   // 立体位 bits6:5 = 01，仍丢
    }

    // ---- 0xFC 名字 13 字符无 0x0A 结尾：截在 13 字符并 NUL 结尾 ----
    memcpy(Buffer, g_EdidDummy, 128);
    Buffer[72 + 3] = 0xFC;
    memcpy(Buffer + 72 + 5, "ABCDEFGHIJKLM", 13);
    FixChecksum(Buffer);
    CHECK_EQ(ParseRgb297(Buffer, 128, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(strcmp(Info.MonitorName, "ABCDEFGHIJKLM"), 0);

    // ---- VIC 表：像素重复的 13.5 MHz VIC 不收；103-105（4K 64:27，297 MHz）收；全表自检 ----
    CHECK_EQ(RkgDispEdidModeFromVic(8, &Vic), 0);
    CHECK_EQ(RkgDispEdidModeFromVic(23, &Vic), 0);
    CHECK_EQ(RkgDispEdidModeFromVic(103, &Vic), 1);
    CHECK_EQ(Vic.ClockKhz, 297000);
    CHECK_EQ(Vic.HTotal, 5500);
    CHECK_EQ(RkgDispEdidModeFromVic(105, &Vic), 1);
    CHECK_EQ(Vic.HSyncStart, 4016);
    // 106 = 96 的 64:27 版（时序相同），一起在表内，理由同上面的 97
    CHECK_EQ(RkgDispEdidModeFromVic(106, &Vic), 1);
    CHECK_EQ(Vic.ClockKhz, 594000);
    CHECK_EQ(Vic.HTotal, 5280);
    {
        uint32_t v;
        uint32_t Found = 0;
        uint32_t Broken = 0;

        for (v = 0; v < 256; v++) {
            if (RkgDispEdidModeFromVic(v, &Vic) != 0) {
                Found++;
                // 表内的时钟上限按源端能出的 600 MHz 判（含 594 MHz 的六档）
                if (ModeBrokenCap(&Vic, RKG_DISP_EDID_SOURCE_MAX_KHZ) || (Vic.ClockKhz < 25000) ||
                    (Vic.Vic != v)) {
                    Broken++;
                    printf("bad VIC %u\n", v);
                }
            }
        }

        CHECK_EQ(Found, 100);                      // 91 档 + 按 Linux 补入的隔行九项（5/10/11/20/25/26/39/40/46）
        CHECK_EQ(Broken, 0);
    }

    // VDB{93, 103}：同时序合并成一项，Vic 取 93
    memcpy(Buffer, g_EdidNative, 256);
    Buffer[128 + 5] = 93;
    Buffer[128 + 6] = 103;
    FixChecksum(Buffer + 128);
    CHECK_EQ(ParseRgb297(Buffer, 256, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
    CHECK_EQ(Count, 1);
    CHECK_EQ(Modes[0].Vic, 93);

    // ---- D55：CTA 视频能力块 ----
    // Pixio PX27U Wave 的扩展块：[128] = 02 03 3F 71，数据块里有 67 03 0C ... 与 0xE2 00 FF，
    // 即视频能力数据块的能力字节 0xFF（bit7 QY = 1、bit6 QS = 1）。
    // CTA 块头字节 3 = 0x71 = 0111_0001：bit7 为 0（不要求 underscan）、bit6 为 1（有 basic audio）、
    // bit5 为 1（支持 YCbCr 444）、bit4 为 1（支持 YCbCr 422）、bit3..0 为 1（一个原生 DTD）。
    CHECK_EQ(ParseRgb297(g_EdidPixio, sizeof(g_EdidPixio), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count),
             RKG_DISP_EDID_OK);
    CHECK_EQ(Info.HasCtaVcdb, 1);
    CHECK_EQ(Info.CtaQy, 1);
    CHECK_EQ(Info.CtaQs, 1);
    CHECK_EQ(Info.CtaYcbcr444, 1);
    CHECK_EQ(Info.CtaYcbcr422, 1);
    // SAMZHE（g_EdidLinkr，不是第一个口上的 Linkr）：扩展块里仅有厂商块与 Y420VDB（0xE3 0E 60 61），
    // 没有视频能力数据块，QS/QY 按 0（不可选）。
    // CTA 块头字节 3 = 0xF4 = 1111_0100：bit7 为 1（要求 underscan）、bit6 为 1（有 basic audio）、
    // bit5 为 1（支持 YCbCr 444）、bit4 为 1（支持 YCbCr 422）、bit3..0 为 4（四个原生 DTD）。
    CHECK_EQ(ParseRgb297(g_EdidLinkr, sizeof(g_EdidLinkr), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count),
             RKG_DISP_EDID_OK);
    CHECK_EQ(Info.HasCtaVcdb, 0);
    CHECK_EQ(Info.CtaQy, 0);
    CHECK_EQ(Info.CtaQs, 0);
    CHECK_EQ(Info.CtaYcbcr444, 1);
    CHECK_EQ(Info.CtaYcbcr422, 1);
    // 锁位号：把 Pixio 的块头字节 3 置为 0xC0 = 1100_0000，即仅置 underscan 与 basic audio 两位，
    // bit5/bit4 清零。若解析读的是 bit7/bit6，两个 YCbCr 字段会是 1/1；正确读 bit5/bit4 时必须都是 0。
    {
        uint8_t Buf384[384];

        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[128 + 3] = 0xC0;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(ParseRgb297(Buf384, sizeof(Buf384), &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count),
                 RKG_DISP_EDID_OK);
        CHECK_EQ(Info.CtaYcbcr444, 0);
        CHECK_EQ(Info.CtaYcbcr422, 0);
        // 同一字节的低 4 位是原生 DTD 个数，0xC0 的低 4 位为 0
        CHECK_EQ(Info.CtaNativeDtdCount, 0);
    }

    // ======== 三种能力块、链路上限与带上限的新解析入口 ========
    // 上面已经用旧入口逐条核过 Pixio（8 个模式）与 SAMZHE（14 个模式），旧入口输出逐字节不变。
    // 第一个口的 Linkr 的旧入口期望写在下面。
    {
        RKG_DISP_EDID_LIMITS Lim;
        RKG_DISP_EDID_LIMITS Lim420;
        RKG_DISP_EDID_LIMITS Narrow;
        RKG_DISP_EDID_MODE   OldModes[RKG_DISP_EDID_MAX_MODES];
        RKG_DISP_EDID_MODE   RefModes[RKG_DISP_EDID_MAX_MODES];
        uint8_t              Buf384[384];
        uint32_t             OldCount;
        uint32_t             RefCount;
        uint32_t             Index;
        uint32_t             PrefCount;

        Lim.MaxClockKhz = RKG_DISP_EDID_SOURCE_MAX_KHZ;
        Lim.MaxHActive  = RKG_DISP_EDID_PORT_MAX_HACTIVE;
        Lim.MaxVActive  = RKG_DISP_EDID_PORT_MAX_VACTIVE;
        Lim.UseLinkMax  = 1u;
        Lim.Y420        = 0u;
        Lim420 = Lim;
        Lim420.Y420 = 1u;

        // ---- 新入口的参数检查 ----
        CHECK_EQ(RkgDispEdidParseEx(g_EdidPixio, sizeof(g_EdidPixio), NULL, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_BAD_PARAM);
        CHECK_EQ(RkgDispEdidParseEx(g_EdidPixio, sizeof(g_EdidPixio), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, NULL), RKG_DISP_EDID_BAD_PARAM);
        CHECK_EQ(RkgDispEdidParseEx(g_EdidPixio, sizeof(g_EdidPixio), &Lim, &Info, NULL, 2, &Count),
                 RKG_DISP_EDID_BAD_PARAM);

        // ---- Pixio（第二个口的真实输入）：HF-VSDB 声明 600 MHz，4K60 报出来且是首选 ----
        Status = RkgDispEdidParseEx(g_EdidPixio, sizeof(g_EdidPixio), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count);
        CHECK_EQ(Status, RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 12);
        CHECK_EQ(Info.HasHdmiVsdb, 1);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 330);              // VSDB 字节 7 = 0x42 = 66 × 5 MHz
        CHECK_EQ(Info.HasHfBlock, 1);
        CHECK_EQ(Info.HfFromScdb, 0);                    // OUI 字节 D8 5D C4 的 VSDB 形式
        CHECK_EQ(Info.HfVersion, 1);                     // 字节 4
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 600);            // 字节 5 = 0x78 = 120 × 5 MHz
        CHECK_EQ(Info.HfScdcPresent, 1);                 // 字节 6 bit7
        CHECK_EQ(Info.HfLte340Scramble, 0);              // 字节 6 bit3
        CHECK_EQ(Info.LinkMaxKhz, 600000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM);

        // [0] 是 DTD1 = 3840x2160@60 594 MHz（V 负极性，显示器真首选），现在没被上限滤掉；
        // [1]/[2] 是 SVD 97/96（4K60 与 4K50），[3] 是 DTD4 = 2560x1440@120 497.76 MHz
        CheckMode(Modes, 0, 594000, 3840, 4016, 4104, 4400, 2160, 2168, 2178, 2250, 1, 0, 1, 0, 0);
        CheckMode(Modes, 1, 594000, 3840, 4016, 4104, 4400, 2160, 2168, 2178, 2250, 1, 1, 0, 0, 97);
        CheckMode(Modes, 2, 594000, 3840, 4896, 4984, 5280, 2160, 2168, 2178, 2250, 1, 1, 0, 0, 96);
        CheckMode(Modes, 3, 497760, 2560, 2608, 2640, 2720, 1440, 1443, 1448, 1525, 0, 0, 0, 0, 0);
        CheckMode(Modes, 11, 25175, 640, 656, 752, 800, 480, 490, 492, 525, 0, 0, 0, 0, 1);

        PrefCount = 0;
        for (Index = 0; Index < Count; Index++) {
            CHECK_EQ(ModeBrokenCap(&Modes[Index], RKG_DISP_EDID_SOURCE_MAX_KHZ), 0);
            CHECK(Modes[Index].ClockKhz <= RKG_DISP_EDID_SOURCE_MAX_KHZ);   // VIC 118（4K120）不在表内
            CHECK(Modes[Index].HDisplay <= Lim.MaxHActive);
            CHECK(Modes[Index].VDisplay <= Lim.MaxVActive);
            PrefCount += Modes[Index].Preferred;
        }

        CHECK_EQ(PrefCount, 1);

        // ---- SAMZHE（真实输入）：VSDB 300 MHz 且 Y420VDB 列了 96/97 → 上限 300 000，不报 4K50/60 ----
        Status = RkgDispEdidParseEx(g_EdidLinkr, sizeof(g_EdidLinkr), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count);
        CHECK_EQ(Status, RKG_DISP_EDID_OK);
        CHECK_EQ(Count, 15);                     // 300 000 挡不掉 297 000 的模式；隔行的 VIC 5 也收
        CHECK_EQ(Info.HasHdmiVsdb, 1);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 300);      // VSDB 字节 7 = 0x3C = 60 × 5 MHz
        CHECK_EQ(Info.HasHfBlock, 0);
        CHECK_EQ(Info.LinkMaxKhz, 300000);       // 已低于 340 MHz，Y420 那条不再改来源
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_VSDB);
        for (Index = 0; Index < Count; Index++) {
            CHECK(Modes[Index].ClockKhz <= 300000);
            CHECK(!(Modes[Index].ClockKhz == 594000));       // 4K50/60 一律不报
        }

        CHECK_EQ(ParseRgb297(g_EdidLinkr, sizeof(g_EdidLinkr), &Info, OldModes,
                                  RKG_DISP_EDID_MAX_MODES, &OldCount), RKG_DISP_EDID_OK);
        CHECK_EQ(ModeTablesSame(Modes, Count, OldModes, OldCount), 1);

        // ---- 第一个口的 Linkr（真实输入）：VSDB 载荷 5 字节（没有最大 TMDS 字段）→ 上限 340 000 ----
        CHECK_EQ(ParseRgb297(g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr), &Info, OldModes,
                                  RKG_DISP_EDID_MAX_MODES, &OldCount), RKG_DISP_EDID_OK);
        CHECK_EQ(OldCount, 11);
        CheckMode(OldModes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 1, 1, 16);
        CheckMode(OldModes, 1,  74250, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0, 0, 34);
        CheckMode(OldModes, 2,  74250, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 0, 0, 0, 0, 0);
        CheckMode(OldModes, 3,  81000, 1600, 1664, 1856, 2160, 1200, 1201, 1204, 1250, 1, 1, 0, 0, 0);
        CheckMode(OldModes, 4,  85500, 1360, 1424, 1536, 1792,  768,  771,  777,  795, 1, 1, 0, 0, 0);
        CheckMode(OldModes, 5,  74250, 1280, 1390, 1430, 1650,  720,  725,  730,  750, 1, 1, 0, 0, 4);
        CheckMode(OldModes, 6,  74250, 1280, 3040, 3080, 3300,  720,  725,  730,  750, 1, 1, 0, 0, 62);
        CheckMode(OldModes, 7,  32500, 1024, 1048, 1184, 1344,  768,  771,  777,  806, 1, 1, 0, 0, 0);
        CheckMode(OldModes, 8,  27000,  720,  732,  796,  864,  576,  581,  586,  625, 0, 0, 0, 0, 17);
        CheckMode(OldModes, 9,  27000,  720,  736,  798,  858,  480,  489,  495,  525, 0, 0, 0, 0, 2);
        CheckMode(OldModes, 10, 25175,  640,  656,  752,  800,  480,  490,  492,  525, 0, 0, 0, 0, 1);

        Status = RkgDispEdidParseEx(g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count);
        CHECK_EQ(Status, RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHdmiVsdb, 1);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 0);        // 载荷 5 字节（头 0x65），没有字节 7
        CHECK_EQ(Info.HasHfBlock, 0);
        CHECK_EQ(Info.LinkMaxKhz, 340000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_NO_CAP);
        // 特征字节 0x0A（bit0 = 0，没有连续频率）；范围描述符的偏移位与标志都是 0x00，范围 30-75 Hz；
        // 没有论坛块，两个 VRR 值都是 0。
        CHECK_EQ(Info.Features, 0x0A);
        CHECK_EQ(Info.RangeOffsets, 0x00);
        CHECK_EQ(Info.RangeFlags, 0x00);
        CHECK_EQ(Info.MinVertRate, 30);
        CHECK_EQ(Info.MaxVertRate, 75);
        CHECK_EQ(Info.HfVrrMin, 0);
        CHECK_EQ(Info.HfVrrMax, 0);
        CHECK_EQ(ModeTablesSame(Modes, Count, OldModes, OldCount), 1);   // 模式与旧入口逐条相同

        // ---- 没有 EDID 能力块（无 CTA 的 DUMMY）也按 340 000 ----
        CHECK_EQ(RkgDispEdidParseEx(g_EdidDummy, sizeof(g_EdidDummy), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHdmiVsdb, 0);
        CHECK_EQ(Info.LinkMaxKhz, 340000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_NO_CAP);

        // ---- 变体：论坛块置为扩展标签 0x79 的 HF-SCDB 形式，结果与 VSDB 形式相同 ----
        // 头字节 159 由 0x6D（标签 3、载荷 13）置为 0xED（标签 7、载荷 13），字节 160 置为扩展标签；
        // 字节 4/5/6 的位置与含义两种形式相同（照 EDK2 Edid.c 的口径）。
        CHECK_EQ(RkgDispEdidParseEx(g_EdidPixio, sizeof(g_EdidPixio), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[159] = 0xED;
        Buf384[160] = 0x79;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHfBlock, 1);
        CHECK_EQ(Info.HfFromScdb, 1);
        CHECK_EQ(Info.HfVersion, 1);
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 600);
        CHECK_EQ(Info.HfScdcPresent, 1);
        CHECK_EQ(Info.LinkMaxKhz, 600000);
        CHECK_EQ(ModeTablesSame(RefModes, RefCount, Modes, Count), 1);

        // ---- 变体：论坛块的 VRRmin 与 VRRmax（块内字节 9 的 [5:0]、[7:6] 与字节 10）：构造 48 与 300 ----
        // 论坛块头在字节 159，块内字节 9、10 就是 168、169（载荷第 8、9 字节）；300 = 0x12C 的高两位进字节 168 的 [7:6]。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[168] = (uint8_t)(0x30u | 0x40u);
        Buf384[169] = 0x2C;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHfBlock, 1);
        CHECK_EQ(Info.HfVrrMin, 48);
        CHECK_EQ(Info.HfVrrMax, 300);

        // ---- 变体：SCDC_Present 清 0 → 上限 340 000，首选落回 1080p60 的 DTD ----
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[165] = 0x00;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HfScdcPresent, 0);
        CHECK_EQ(Info.LinkMaxKhz, 340000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM_NO_SCDC);
        CHECK_EQ(RefCount, 8);
        CheckMode(RefModes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 0, 1, 0, 0);

        // ---- 变体：字符率字节 0x64（100 × 5 = 500 MHz）→ 4K60 滤掉、2560x1440@120 保留 ----
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[164] = 0x64;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 500);
        CHECK_EQ(Info.LinkMaxKhz, 500000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM);
        CHECK_EQ(RefCount, 9);
        CheckMode(RefModes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 0, 1, 0, 0);
        CheckMode(RefModes, 1, 497760, 2560, 2608, 2640, 2720, 1440, 1443, 1448, 1525, 0, 0, 0, 0, 0);
        for (Index = 0; Index < RefCount; Index++) {
            CHECK(RefModes[Index].ClockKhz != 594000);      // 594 MHz 的两条都被 500 MHz 挡掉
        }

        // ---- 变体：字符率字节 0x44（68 × 5 = 340 MHz）→ 上限 340 000 ----
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[164] = 0x44;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 340);
        CHECK_EQ(Info.LinkMaxKhz, 340000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM);
        CHECK_EQ(RefCount, 8);

        // ---- 变体：字符率字节 0xFF（1275 MHz）→ 上限夹到 600 000，不报超过它的模式 ----
        // 夹到 600 MHz 是因为 HDMI 2.1 的 FRL 链路不实施；Pixio 的 VIC 118（4K120）本来就不在表内。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[164] = 0xFF;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 1275);
        CHECK_EQ(Info.LinkMaxKhz, RKG_DISP_EDID_SOURCE_MAX_KHZ);
        CHECK_EQ(RefCount, 12);

        // ---- 变体：VSDB 300 MHz + 论坛块字符率 0x28（40 × 5 = 200 MHz）且 SCDC_Present ----
        // 论坛块的候选上限 200 000 不高于 VSDB 的 300 000：保留 VSDB 的上限与来源，
        // 不把 300 000 抬到 340 000（门槛是字符率 > 340 MHz 才覆盖）。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[158] = 0x3C;                         // HDMI VSDB 字节 7：330 → 300 MHz
        Buf384[164] = 0x28;                         // 论坛块字节 5：600 → 200 MHz
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHdmiVsdb, 1);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 300);
        CHECK_EQ(Info.HasHfBlock, 1);
        CHECK_EQ(Info.HfScdcPresent, 1);
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 200);
        CHECK_EQ(Info.LinkMaxKhz, 300000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_VSDB);
        CHECK_EQ(RefCount, 8);                      // 300 000 以内没有 594 000 与 497 760 的模式

        // ---- 变体：同上，但论坛块字符率字节是 0（缺值）→ 同样保留 VSDB 的 300 000 ----
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[158] = 0x3C;
        Buf384[164] = 0x00;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHfBlock, 1);
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 0);
        CHECK_EQ(Info.LinkMaxKhz, 300000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_VSDB);

        // ---- 变体：VSDB 300 MHz + 论坛块字符率 0x78（600 MHz）→ 候选高于 VSDB，来源换成论坛块 ----
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[158] = 0x3C;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 300);
        CHECK_EQ(Info.LinkMaxKhz, 600000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM);

        // ---- 变体：两条论坛块（先 HF-VSDB 600 MHz 版本 1，后 HF-SCDB 同字符率版本 2）----
        // 字符率相同时取先扫到的那条：版本与形式不被后一条改写（RkgDispEdidNoteHfBlock 用 > 比较）。
        // 后一条写在字节 173 起：扩展标签块（0xE3 05）置为 ED 79 的 HF-SCDB，长度 13。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[173] = 0xED;                         // 标签 7、载荷 13
        Buf384[174] = 0x79;                         // 扩展标签：HF-SCDB
        Buf384[177] = 0x02;                         // 字节 4：版本 2
        Buf384[178] = 0x78;                         // 字节 5：120 × 5 = 600 MHz（与第一条相同）
        Buf384[179] = 0x80;                         // 字节 6：SCDC_Present
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHfBlock, 1);
        CHECK_EQ(Info.HfFromScdb, 0);               // 仍是第一条 HF-VSDB 的形式
        CHECK_EQ(Info.HfVersion, 1);                // 仍是第一条的版本
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 600);
        CHECK_EQ(Info.LinkMaxKhz, 600000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM);
        CHECK_EQ(RefCount, 12);                     // 模式表与没加第二条时相同

        // ---- 变体：同上，但后一条字符率更高（0x8C = 700 MHz）→ 取后一条，上限夹到 600 000 ----
        Buf384[178] = 0x8C;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HfFromScdb, 1);
        CHECK_EQ(Info.HfVersion, 2);
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 700);
        CHECK_EQ(Info.LinkMaxKhz, RKG_DISP_EDID_SOURCE_MAX_KHZ);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM);

        // ---- 变体：宽 4096 的模式（VIC 101）在 4096 上限内保留、在 3840 上限里丢弃 ----
        // DTD 的宽高各 12 位（最大 4095），4096 与 5120 的宽度无法编码，
        // 所以把 Pixio 的 SVD 118 换成 101（4096x2160@50），再用两个宽度上限验保留与丢弃两条分支。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[142] = 0x65;                          // VDB 最后一条 SVD：118 → 101
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(RefCount, 13);
        CheckMode(RefModes, 1, 594000, 4096, 5064, 5152, 5280, 2160, 2168, 2178, 2250, 1, 1, 0, 0, 101);

        Narrow = Lim;
        Narrow.MaxHActive = 3840u;
        Narrow.MaxVActive = 2160u;
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Narrow, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(RefCount, 12);                      // 宽 4096 的那一条被丢弃，其余 12 条不变
        for (Index = 0; Index < RefCount; Index++) {
            CHECK(RefModes[Index].HDisplay <= 3840);
            CHECK(RefModes[Index].VDisplay <= 2160);
        }

        // ---- 变体：DTD 的有效宽取 4000：4096 上限里保留、3840 上限里按宽丢弃 ----
        // DTD 的宽、高各 12 位（最大 4095），4096 与 5120 宽的 DTD 无法编码，
        // 用 4000 宽的 DTD 验 RkgDispEdidDtdToMode 的宽判据；SVD 那条已按 VIC 101 验过。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[56] = 0xA0;                          // 基础块 DTD1 的 HActive：3840 → 4000（0xFA0）
        FixChecksum(Buf384);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(RefCount, 12);                     // 4000 ≤ 4096：保留，仍是首选
        CheckMode(RefModes, 0, 594000, 4000, 4176, 4264, 4560, 2160, 2168, 2178, 2250, 1, 0, 1, 0, 0);

        Narrow = Lim;
        Narrow.MaxHActive = 3840u;
        Narrow.MaxVActive = 2160u;
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Narrow, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(RefCount, 11);                     // 4000 > 3840：按宽丢弃这条 DTD，其余 11 条不变
        for (Index = 0; Index < RefCount; Index++) {
            CHECK(RefModes[Index].HDisplay <= 3840);
        }

        CheckMode(RefModes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 0, 1, 0, 0);

        // ---- 变体：DTD 的有效高取 2300：2304 上限里保留、2160 上限里按高丢弃 ----
        // 宽不动（3840 ≤ 3840），所以丢弃只由高这一条判据触发。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[59] = 0xFC;                          // 基础块 DTD1 的 VActive：2160 → 2300（0x8FC）
        FixChecksum(Buf384);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(RefCount, 12);                     // 2300 ≤ 2304：保留，仍是首选
        CheckMode(RefModes, 0, 594000, 3840, 4016, 4104, 4400, 2300, 2308, 2318, 2390, 1, 0, 1, 0, 0);

        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Narrow, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(RefCount, 11);                     // 2300 > 2160：按高丢弃这条 DTD，其余 11 条不变
        for (Index = 0; Index < RefCount; Index++) {
            CHECK(RefModes[Index].VDisplay <= 2160);
        }

        CheckMode(RefModes, 0, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 0, 1, 0, 0);

        // ---- 变体：SAMZHE 的 HDMI VSDB 载荷取 5 字节 → 没有最大 TMDS 字段，上限回到 340 000 ----
        // 头字节 153 由 0x6D（载荷 13）置为 0x65（载荷 5），把后面的 Y420VDB 挪到 159 起、
        // 159 到 d 之间补 0（长度 0 的数据块，扫描按 1 前进），这样只有 VSDB 变短。
        memcpy(Buffer, g_EdidLinkr, sizeof(Buffer));
        Buffer[153] = 0x65;
        Buffer[159] = 0xE3;
        Buffer[160] = 0x0E;
        Buffer[161] = 0x60;
        Buffer[162] = 0x61;
        for (Index = 163; Index < 171; Index++) {
            Buffer[Index] = 0;
        }

        FixChecksum(Buffer + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buffer, sizeof(Buffer), &Lim, &Info, RefModes,
                                    RKG_DISP_EDID_MAX_MODES, &RefCount), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHdmiVsdb, 1);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 0);            // 载荷不足 7 字节，不读字节 7
        CHECK_EQ(Info.LinkMaxKhz, 340000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_NO_CAP);
        CHECK_EQ(RefCount, 15);                      // 14 条逐行 + VIC 5 的隔行一条

        // ---- YCbCr 4:2:0 的能力：Pixio 的 Y420CMDB {16, 31} 与论坛块的 10/12/16 位 4:2:0 深色位 ----
        // 扩展块 1 的 0xE3 0F 30 00 是 Y420CMDB：位图 0x30 对应视频数据块里的第 5、6 个 SVD（VIC 16、31）。
        // 论坛块字节 7 = 0x67：bit0～bit2 全置，声明 DC_30bit_420、DC_36bit_420、DC_48bit_420。
        CHECK_EQ(RkgDispEdidParseEx(g_EdidPixio, sizeof(g_EdidPixio), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 16), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 31), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 96), 0);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 118), 0);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420VdbVic, 16), 0);
        CHECK_EQ(Info.Y420VdbVic[0], 0);
        CHECK_EQ(Info.HfDc30Bit420, 1);
        CHECK_EQ(Info.HfDc36Bit420, 1);
        CHECK_EQ(Info.HfDc48Bit420, 1);
        CHECK_EQ(Info.LinkMaxKhz, 600000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM);

        // 第一个口的 Linkr：三份真实 EDID 里唯一没有 4:2:0 的，两份位图与三个深色位都按未声明记。
        CHECK_EQ(RkgDispEdidParseEx(g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.Y420CmdbVic[0], 0);
        CHECK_EQ(Info.Y420CmdbVic[15], 0);
        CHECK_EQ(Info.Y420VdbVic[0], 0);
        CHECK_EQ(Info.Y420VdbVic[15], 0);
        CHECK_EQ(Info.HfDc30Bit420, 0);
        CHECK_EQ(Info.HfDc36Bit420, 0);
        CHECK_EQ(Info.HfDc48Bit420, 0);

        // ---- SAMZHE 的 Y420VDB {96, 97}：开关为 0 时不收 4K50/60、第 4 条把上限压回 340 MHz 的口径不变 ----
        // VSDB 声明 300 MHz（低于 340），所以上限与来源本来就不受第 4 条影响；4K50/60 被 300 MHz 挡掉。
        CHECK_EQ(RkgDispEdidParseEx(g_EdidLinkr, sizeof(g_EdidLinkr), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420VdbVic, 96), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420VdbVic, 97), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 96), 0);
        CHECK_EQ(Info.LinkMaxKhz, 300000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_VSDB);
        CHECK_EQ(Count, 15);                         // 隔行的 VIC 5 与 300 MHz 无关，照收
        for (Index = 0; Index < Count; Index++) {
            CHECK(Modes[Index].ClockKhz != 594000);
        }

        // 开关为 1：第 4 条不压回（上限仍是 VSDB 的 300 000），只支持 4:2:0 的 4K50/60 按 4:2:0 的字符率收进表。
        CHECK_EQ(RkgDispEdidParseEx(g_EdidLinkr, sizeof(g_EdidLinkr), &Lim420, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.LinkMaxKhz, 300000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_VSDB);
        CHECK_EQ(Count, 17);                         // 15 条 + 4:2:0 的 VIC 96、97
        {
            uint32_t Vic96 = 0;
            uint32_t Vic97 = 0;

            for (Index = 0; Index < Count; Index++) {
                if (Modes[Index].Vic == 96) {
                    Vic96 = 1;
                }
                if (Modes[Index].Vic == 97) {
                    Vic97 = 1;
                }
                CHECK(Modes[Index].ClockKhz <= 600000);
            }
            CHECK_EQ(Vic96, 1);
            CHECK_EQ(Vic97, 1);
        }

        // ---- 构造：Pixio 的 Y420CMDB 置为 Y420VDB {96, 97}，保留 HF-VSDB 的 600 MHz ----
        // 块 1 的 177 起由 0xE3 0F 30 00 置为 0xE3 0E 60 61（扩展标签 0x0e、VIC 96/97）。
        // 两种开关下链路上限都是论坛块的 600 MHz；开关为 0 时只支持 4:2:0 的两档不进表，开关为 1 时按 4:2:0 放行。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[177] = 0xE3;
        Buf384[178] = 0x0E;
        Buf384[179] = 0x60;
        Buf384[180] = 0x61;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.LinkMaxKhz, 600000);              // 链路上限只看显示器的能力块，开关为 0 也不压回
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM);
        for (Index = 0; Index < Count; Index++) {
            CHECK(Modes[Index].Vic != 96 && Modes[Index].Vic != 97);   // 只支持 4:2:0 的两档不按 RGB 报
        }
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim420, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.LinkMaxKhz, 600000);
        CHECK_EQ(Info.LinkWhy, RKG_DISP_EDID_LINK_WHY_FORUM);

        // ---- SVD 为 0 也占一格：Pixio 视频数据块的第 1 个 SVD（133，VIC 1）置为 0，Y420CMDB 的位图 0x30 仍指第 5、6 个
        // SVD（VIC 16、31），不错位到 31、63（drm_edid.c 的 parse_cta_vdb 同样记 0 占位）----
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[133] = 0x00;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim420, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 16), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 31), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 63), 0);
        CHECK_EQ(Info.Y420CmdbVic[0] & 1u, 0);          // VIC 0 不置位

        // ---- 唯一的 CTA 扫描记下的原始声明：Pixio 的 HDR 静态元数据块 0xE6 06 07 01 74 72 25、色度块 0xE3 05 0xE0 01、VCDB ----
        CHECK_EQ(RkgDispEdidParseEx(g_EdidPixio, sizeof(g_EdidPixio), &Lim, &Info, 0, 0, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.CtaHdrEotf, 0x07);
        CHECK_EQ(Info.CtaHdrMetaType1, 1);
        CHECK_EQ(Info.CtaHdrLumCodes, 3);
        CHECK_EQ(Info.CtaHdrMaxCll, 0x74);
        CHECK_EQ(Info.CtaHdrMaxFall, 0x72);
        CHECK_EQ(Info.CtaHdrMinCll, 0x25);
        CHECK_EQ(Info.CtaColorimetryBits, 0xE0);

        // ---- Y420CMDB 声明也能 4:2:0、RGB 超出链路上限的模式按 4:2:0 放行（drm_hdmi_connector_mode_valid 同口径）----
        // Pixio 的论坛块字节 5（164）0x78 = 600 MHz 置为 0x3C = 300 MHz，链路上限回到 VSDB 的 330 MHz；Y420CMDB 位图
        // 第 2 字节（180）置 bit0 = 视频数据块第 9 个 SVD（VIC 97，4K60 594 MHz）。VIC 96 不在位图里。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[164] = 0x3C;
        Buf384[180] = 0x01;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim420, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.LinkMaxKhz, 330000);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 97), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 96), 0);
        {
            uint32_t Vic96 = 0;
            uint32_t Vic97 = 0;

            for (Index = 0; Index < Count; Index++) {
                Vic96 += (Modes[Index].Vic == 96) ? 1u : 0u;
                Vic97 += (Modes[Index].Vic == 97) ? 1u : 0u;
            }
            CHECK_EQ(Vic97, 1);                         // 594 MHz > 330 MHz（RGB），≤ 660 MHz（4:2:0）：放行
            CHECK_EQ(Vic96, 0);                         // 没在 Y420CMDB 里：按 RGB 挡掉
        }
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        for (Index = 0; Index < Count; Index++) {
            CHECK(Modes[Index].Vic != 97);              // 开关为 0（只按 RGB）：4K60 不报
        }

        // ---- 上限的唯一构造：像素时钟夹到源端 600 MHz，宽高 4096×2304，看链路上限，SetTimings 定 4:2:0 ----
        {
            RKG_DISP_EDID_LIMITS Built;

            RkgDispEdidLimitsFor(700000u, 1u, &Built);
            CHECK_EQ(Built.MaxClockKhz, RKG_DISP_EDID_SOURCE_MAX_KHZ);
            CHECK_EQ(Built.MaxHActive, RKG_DISP_EDID_PORT_MAX_HACTIVE);
            CHECK_EQ(Built.MaxVActive, RKG_DISP_EDID_PORT_MAX_VACTIVE);
            CHECK_EQ(Built.UseLinkMax, 1);
            CHECK_EQ(Built.Y420, 1);
            RkgDispEdidLimitsFor(297000u, 0u, &Built);
            CHECK_EQ(Built.MaxClockKhz, 297000);
            CHECK_EQ(Built.Y420, 0);
            RkgDispEdidLimitsFor(600000u, 1u, NULL);    // 空指针：什么都不做
        }

        // ---- Y420CMDB 的位图长度为 0：按标准表示视频数据块里所有 SVD 都支持 4:2:0 ----
        // Pixio 的 Y420CMDB 在块 1 的 177 起（0xE3 0F 30 00），置为 0xE1 0F（标签 7、载荷 1，仅有扩展标签）。
        // 后面的字节被当成数据块头时马上越过 d，扫描停下；DTD 仍从 d 起。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[177] = 0xE1;
        Buf384[178] = 0x0F;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(RkgDispEdidParseEx(Buf384, sizeof(Buf384), &Lim420, &Info, Modes,
                                    RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 1), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 4), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 16), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 63), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 97), 1);
        CHECK_EQ(EDID_VIC_BIT(Info.Y420CmdbVic, 118), 1);
    }

    // ======== HDMI VSDB 的深色能力位（字节 6 的 bit3～bit6） ========
    // 三份真实 EDID 原样输入，核对深色位、DC_Y444、最大 TMDS 时钟与论坛块的最大字符率；
    // 再输入没有 VSDB、VSDB 载荷只有 5 字节两种，最后一个构造变体覆盖 DC_48BIT。
    // 位定义：bit4/5/6 = DC_30BIT/DC_36BIT/DC_48BIT，bit3 = DC_Y444
    // [网页: HDMI 1.4a 的 HDMI VSDB 字节 D]。
    {
        uint8_t Buf384[384];

        // Pixio（第二个口的真实输入）：VSDB 字节 6 = 0x18（bit4 DC_30BIT、bit3 DC_Y444），
        // 字节 7 = 0x42 = 330 MHz，HF-VSDB 字节 5 = 0x78 = 600 MHz。
        CHECK_EQ(ParseRgb297(g_EdidPixio, sizeof(g_EdidPixio), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHdmiVsdb, 1);
        CHECK_EQ(Info.VsdbDc30Bit, 1);
        CHECK_EQ(Info.VsdbDc36Bit, 0);
        CHECK_EQ(Info.VsdbDc48Bit, 0);
        CHECK_EQ(Info.VsdbDcY444, 1);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 330);
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 600);

        // SAMZHE（g_EdidLinkr，真实输入）：VSDB 字节 6 = 0x38（bit5 DC_36BIT、bit4 DC_30BIT、
        // bit3 DC_Y444），字节 7 = 0x3C = 300 MHz；没有论坛块，HF 字符率为 0。
        CHECK_EQ(ParseRgb297(g_EdidLinkr, sizeof(g_EdidLinkr), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHdmiVsdb, 1);
        CHECK_EQ(Info.VsdbDc30Bit, 1);
        CHECK_EQ(Info.VsdbDc36Bit, 1);
        CHECK_EQ(Info.VsdbDc48Bit, 0);
        CHECK_EQ(Info.VsdbDcY444, 1);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 300);
        CHECK_EQ(Info.HasHfBlock, 0);
        CHECK_EQ(Info.HfMaxTmdsCharMhz, 0);

        // 第一个口的 Linkr（真实输入）：VSDB 载荷只有 5 字节，没有字节 6 与字节 7，
        // 深色位与最大 TMDS 都按 0（未声明）记。
        CHECK_EQ(ParseRgb297(g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasHdmiVsdb, 1);
        CHECK_EQ(Info.VsdbDc30Bit, 0);
        CHECK_EQ(Info.VsdbDc36Bit, 0);
        CHECK_EQ(Info.VsdbDc48Bit, 0);
        CHECK_EQ(Info.VsdbDcY444, 0);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 0);

        // 没有 VSDB 的两种：NATIVE 的 CTA 只有视频数据块，DUMMY 连 CTA 都没有。
        CHECK_EQ(ParseRgb297(g_EdidNative, sizeof(g_EdidNative), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCta, 1);
        CHECK_EQ(Info.HasHdmiVsdb, 0);
        CHECK_EQ(Info.VsdbDc30Bit, 0);
        CHECK_EQ(Info.VsdbDcY444, 0);
        CHECK_EQ(ParseRgb297(g_EdidDummy, sizeof(g_EdidDummy), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCta, 0);
        CHECK_EQ(Info.HasHdmiVsdb, 0);
        CHECK_EQ(Info.VsdbDc48Bit, 0);

        // 构造变体（Pixio 的副本）：VSDB 字节 6 置为 0x70 → DC_30BIT/DC_36BIT/DC_48BIT 置起、
        // DC_Y444 清掉；字节 7 不动，最大 TMDS 仍是 330。偏移 157 = VSDB 的字节 6
        //（158 是字节 7，与上面的变体同一定位）。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[157] = 0x70;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(ParseRgb297(Buf384, sizeof(Buf384), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.VsdbDc30Bit, 1);
        CHECK_EQ(Info.VsdbDc36Bit, 1);
        CHECK_EQ(Info.VsdbDc48Bit, 1);
        CHECK_EQ(Info.VsdbDcY444, 0);
        CHECK_EQ(Info.VsdbMaxTmdsMhz, 330);
    }

    // ======== 色度数据块（扩展标签 0x05）与 HDR 静态元数据块（扩展标签 0x06） ========
    // 位定义（edid-decode 的 colorimetry_map 同一位序；HDR 块照 Linux drm_edid.c 的 eotf_supported，
    // [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5474-5481]）：色度块字节 1 的
    // bit0/bit1 = xvYCC601/xvYCC709、bit5/bit6/bit7 = BT2020cYCC/YCC/RGB；HDR 块字节 1 的 bit2/bit1 =
    // ST2084/传统 gamma（HDR 亮度范围）。字段是链路能力位（RkgDispCalcMonitorLinkCaps）的取值来源。
    {
        uint8_t Buf384[384];

        // Pixio（开发板实测，丝印 HDMI 2）：色度块载荷 0xE0 01（字节 1 = 0xE0，三种 BT.2020 全声明、
        // 无 xvYCC），HDR 静态元数据块载荷 07 01 74 72 25（字节 1 = 0x07，SDR gamma、HDR gamma 与
        // ST2084 三位全置）。
        CHECK_EQ(ParseRgb297(g_EdidPixio, sizeof(g_EdidPixio), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCtaColorimetry, 1);
        CHECK_EQ(Info.CtaBt2020, 1);
        CHECK_EQ(Info.CtaXvYcc, 0);
        CHECK_EQ(Info.HasCtaHdrStatic, 1);
        CHECK_EQ(Info.CtaHdrSt2084, 1);
        CHECK_EQ(Info.CtaHdrGamma, 1);

        // 第一个口的 Linkr（开发板实测）：CTA 里两个块都没有，六个字段全 0。
        CHECK_EQ(ParseRgb297(g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCtaColorimetry, 0);
        CHECK_EQ(Info.CtaBt2020, 0);
        CHECK_EQ(Info.CtaXvYcc, 0);
        CHECK_EQ(Info.HasCtaHdrStatic, 0);
        CHECK_EQ(Info.CtaHdrSt2084, 0);
        CHECK_EQ(Info.CtaHdrGamma, 0);

        // SAMZHE（g_EdidLinkr，旧名，真实输入）：CTA 只有视频/音频/能力图与 Y420VDB，两块都没有。
        // NATIVE 有 CTA 没有这两块；DUMMY 连 CTA 都没有。
        CHECK_EQ(ParseRgb297(g_EdidLinkr, sizeof(g_EdidLinkr), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCtaColorimetry, 0);
        CHECK_EQ(Info.HasCtaHdrStatic, 0);
        CHECK_EQ(ParseRgb297(g_EdidNative, sizeof(g_EdidNative), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCta, 1);
        CHECK_EQ(Info.HasCtaColorimetry, 0);
        CHECK_EQ(Info.CtaBt2020, 0);
        CHECK_EQ(Info.HasCtaHdrStatic, 0);
        CHECK_EQ(Info.CtaHdrSt2084, 0);
        CHECK_EQ(ParseRgb297(g_EdidDummy, sizeof(g_EdidDummy), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCtaColorimetry, 0);
        CHECK_EQ(Info.HasCtaHdrStatic, 0);

        // 构造一：只有色度块（带 BT.2020）。Pixio 副本把 HDR 静态元数据块的块头（块 1 的 181，
        // 0xE6 = 标签 7 载荷 6）置为 80（载荷 0，没有扩展标签声明字节，块等于不存在），再把色度块的
        // 声明字节（175，0xE0）置为 0x20 只留 BT2020RGB 一位。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[181] = 0x80;
        Buf384[175] = 0x20;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(ParseRgb297(Buf384, sizeof(Buf384), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCtaColorimetry, 1);
        CHECK_EQ(Info.CtaBt2020, 1);
        CHECK_EQ(Info.CtaXvYcc, 0);
        CHECK_EQ(Info.HasCtaHdrStatic, 0);
        CHECK_EQ(Info.CtaHdrSt2084, 0);
        CHECK_EQ(Info.CtaHdrGamma, 0);

        // 构造二：仅有静态元数据块（带 ST2084）。色度块的块头（173，0xE3）置为 80；HDR 块字节 1 不动
        //（0x07，ST2084 与 HDR gamma 都置）。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[173] = 0x80;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(ParseRgb297(Buf384, sizeof(Buf384), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCtaColorimetry, 0);
        CHECK_EQ(Info.CtaBt2020, 0);
        CHECK_EQ(Info.HasCtaHdrStatic, 1);
        CHECK_EQ(Info.CtaHdrSt2084, 1);
        CHECK_EQ(Info.CtaHdrGamma, 1);

        // 构造三：两块都有但什么都不声明。色度块字节 1 清 0（无 xvYCC 无 BT.2020），HDR 块字节 1
        // 只留 SDR gamma 一位（0x01，bit2/bit1 清），链路能力位按 0x0 判。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[175] = 0x00;
        Buf384[183] = 0x01;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(ParseRgb297(Buf384, sizeof(Buf384), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.HasCtaColorimetry, 1);
        CHECK_EQ(Info.CtaBt2020, 0);
        CHECK_EQ(Info.CtaXvYcc, 0);
        CHECK_EQ(Info.HasCtaHdrStatic, 1);
        CHECK_EQ(Info.CtaHdrSt2084, 0);
        CHECK_EQ(Info.CtaHdrGamma, 0);

        // 构造四：xvYCC 一档（字节 1 = 0x02，只有 xvYCC709）与 HDR 块只有传统 gamma（0x07 改 0x02）。
        memcpy(Buf384, g_EdidPixio, sizeof(Buf384));
        Buf384[175] = 0x02;
        Buf384[183] = 0x02;
        FixChecksum(Buf384 + 128);
        CHECK_EQ(ParseRgb297(Buf384, sizeof(Buf384), &Info, Modes,
                                  RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.CtaXvYcc, 1);
        CHECK_EQ(Info.CtaBt2020, 0);
        CHECK_EQ(Info.CtaHdrSt2084, 0);
        CHECK_EQ(Info.CtaHdrGamma, 1);
    }

    // ======== EDID 1.4 的数字输入位深与两种 YCbCr 编码位 ========
    // 取法照主线的 update_display_info：只有修订号 4 及以上的数字输入（字节 20 的 bit7）才有这三项。位深码是
    // 字节 20 的 bit6:4，1～6 对应 6、8、10、12、14、16 位，0 未定义、7 保留值都记 0；字节 24 的 bit3 是
    // YCbCr 4:4:4、bit4 是 YCbCr 4:2:2 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6817-6821、:6843-6879]。
    // 三项供目标 2（DP）的线路格式位用，两个 HDMI 口不读。
    {
        // 三份真实 EDID（开发板实测）：都是 1.3，三项皆 0。字节 20 与字节 24 的原值写进消息串，供手算核对；
        // 1.3 的字节 24 是特性字节，bit4:3 是显示器类型码，不是 YCbCr 两位。
        static const struct {
            const uint8_t *Edid;
            uint32_t       Len;
            const char    *Name;
        } Real[3] = {
            { g_EdidLinkr,      256u, "SAMZHE" },
            { g_EdidPixio,      384u, "Pixio"  },
            { g_EdidBoardLinkr, 256u, "Linkr"  },
        };
        uint32_t K;

        for (K = 0; K < 3u; K++) {
            CHECK_EQ(ParseRgb297(Real[K].Edid, Real[K].Len, &Info, Modes,
                                 RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
            printf("edid_test: edid14 %s byte20 0x%02x byte24 0x%02x revision %u -> bpc %u, ycbcr444 %u, "
                   "ycbcr422 %u\n", Real[K].Name, (unsigned)Real[K].Edid[20], (unsigned)Real[K].Edid[24],
                   (unsigned)Info.Revision, (unsigned)Info.DigitalBpc, (unsigned)Info.Edid14Ycbcr444,
                   (unsigned)Info.Edid14Ycbcr422);
            CHECK_EQ(Info.Revision, 3);
            CHECK_EQ(Info.DigitalBpc, 0);
            CHECK_EQ(Info.Edid14Ycbcr444, 0);
            CHECK_EQ(Info.Edid14Ycbcr422, 0);
        }

        // 位深码逐档输入一遍（1.4、数字输入，字节 24 = 0，因此两位 YCbCr 都是 0）。低 4 位写 5（DisplayPort
        // 接口），本驱动不看接口字段。
        {
            static const uint8_t Code[8] = { 0x80u, 0x90u, 0xA0u, 0xB0u, 0xC0u, 0xD0u, 0xE0u, 0xF0u };
            static const uint8_t Bpc[8]  = { 0u, 6u, 8u, 10u, 12u, 14u, 16u, 0u };

            for (K = 0; K < 8u; K++) {
                memcpy(Buffer, g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr));
                Buffer[19] = 0x04;                          // 修订号 4
                Buffer[20] = (uint8_t)(Code[K] | 0x05u);
                Buffer[24] = 0x00;
                FixChecksum(Buffer);
                CHECK_EQ(ParseRgb297(Buffer, sizeof(g_EdidBoardLinkr), &Info, Modes,
                                     RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
                CHECK_EQ(Info.Revision, 4);
                CHECK_EQ(Info.DigitalBpc, Bpc[K]);
                CHECK_EQ(Info.Edid14Ycbcr444, 0);
                CHECK_EQ(Info.Edid14Ycbcr422, 0);
            }
        }

        // 修订号 3 与模拟输入：字节里留着像位深码与 YCbCr 位的值，也不读，三项仍为 0。
        memcpy(Buffer, g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr));
        Buffer[19] = 0x03;                                  // 修订号 3
        Buffer[20] = 0xB5;                                  // 数字输入、位深码 3
        Buffer[24] = 0x18;                                  // bit3 与 bit4 都置
        FixChecksum(Buffer);
        CHECK_EQ(ParseRgb297(Buffer, sizeof(g_EdidBoardLinkr), &Info, Modes,
                             RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.Revision, 3);
        CHECK_EQ(Info.DigitalBpc, 0);
        CHECK_EQ(Info.Edid14Ycbcr444, 0);
        CHECK_EQ(Info.Edid14Ycbcr422, 0);

        memcpy(Buffer, g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr));
        Buffer[19] = 0x04;                                  // 修订号 4
        Buffer[20] = 0x35;                                  // 模拟输入（bit7 = 0）、bit6:4 = 3
        Buffer[24] = 0x18;
        FixChecksum(Buffer);
        CHECK_EQ(ParseRgb297(Buffer, sizeof(g_EdidBoardLinkr), &Info, Modes,
                             RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
        CHECK_EQ(Info.Revision, 4);
        CHECK_EQ(Info.DigitalBpc, 0);
        CHECK_EQ(Info.Edid14Ycbcr444, 0);
        CHECK_EQ(Info.Edid14Ycbcr422, 0);

        // 字节 24 的两位：bit3 = YCbCr 4:4:4、bit4 = YCbCr 4:2:2（1.4、数字输入，位深码 2 = 8 位）。
        {
            static const uint8_t Feature[4] = { 0x00u, 0x08u, 0x10u, 0x18u };
            static const uint8_t Y444[4]    = { 0u, 1u, 0u, 1u };
            static const uint8_t Y422[4]    = { 0u, 0u, 1u, 1u };

            for (K = 0; K < 4u; K++) {
                memcpy(Buffer, g_EdidBoardLinkr, sizeof(g_EdidBoardLinkr));
                Buffer[19] = 0x04;
                Buffer[20] = 0xA5;                          // 数字输入、位深码 2
                Buffer[24] = Feature[K];
                FixChecksum(Buffer);
                CHECK_EQ(ParseRgb297(Buffer, sizeof(g_EdidBoardLinkr), &Info, Modes,
                                     RKG_DISP_EDID_MAX_MODES, &Count), RKG_DISP_EDID_OK);
                CHECK_EQ(Info.DigitalBpc, 8);
                CHECK_EQ(Info.Edid14Ycbcr444, Y444[K]);
                CHECK_EQ(Info.Edid14Ycbcr422, Y422[K]);
            }
        }
    }

    // ---- 确定性模糊：随机 EDID（头 / 校验和正确，CTA 结构偏置），核输出不变量 ----
    // 只能抓不变量；越界读要靠 /fsanitize=address 另编一次跑。
    {
        uint64_t Seed = 0x9E3779B97F4A7C15ull;
        uint32_t Iter;
        uint32_t i;
        uint32_t Violations = 0;
        uint32_t Parsed = 0;
        uint32_t TotalModes = 0;

        for (Iter = 0; Iter < 20000; Iter++) {
            uint32_t Pref = 0;
            uint32_t Len;

            for (i = 0; i < 256; i++) {
                Seed ^= Seed << 13; Seed ^= Seed >> 7; Seed ^= Seed << 17;
                Buffer[i] = (uint8_t)(Seed >> 24);
            }

            memcpy(Buffer, g_EdidLinkr, 8);
            Buffer[126] = (uint8_t)(Iter & 1);
            if ((Iter & 6) != 0) {
                Buffer[128] = 0x02;
                Buffer[129] = (uint8_t)(Buffer[129] % 5);
                if ((Iter & 8) != 0) {
                    Buffer[130] = (uint8_t)(4 + Buffer[130] % 124);
                }
            }

            if ((Iter % 5) == 0) {
                Buffer[54] = 0;
                Buffer[55] = 0;
                Buffer[56] = 0;
                Buffer[57] = (uint8_t)(((Iter / 5) & 1) ? 0xFC : 0xFD);
            }

            FixChecksum(Buffer);
            FixChecksum(Buffer + 128);
            Len = (Buffer[126] != 0) ? 256u : 128u;
            Status = ParseRgb297(Buffer, Len, &Info, Modes, RKG_DISP_EDID_MAX_MODES, &Count);
            if (Status != RKG_DISP_EDID_OK) {
                Violations++;
                continue;
            }

            Parsed++;
            TotalModes += Count;
            if (Count > RKG_DISP_EDID_MAX_MODES) {
                Violations++;
                continue;
            }

            for (i = 0; i < Count; i++) {
                Pref += Modes[i].Preferred;
                if (ModeBroken(&Modes[i])) {
                    Violations++;
                }
            }

            if ((Count != 0) && (Pref != 1)) {
                Violations++;
            }

            if (strlen(Info.MonitorName) > 13) {
                Violations++;
            }
        }

        printf("edid_test: fuzz 20000 iters, %u parsed, %u modes, %u violations\n",
               Parsed, TotalModes, Violations);
        CHECK_EQ(Parsed, 20000);
        CHECK_EQ(Violations, 0);
    }


    printf("edid_test: %d checks, %d failures\n", g_checks, g_fail);
    return (g_fail != 0) ? 1 : 0;
}
