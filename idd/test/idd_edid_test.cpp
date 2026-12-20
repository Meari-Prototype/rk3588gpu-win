// idd_edid_test.cpp：idd/idd_edid.h 的 PC 单测。
// 编译运行：pwsh -NoProfile -File idd\test\run.ps1（与 idd_render_policy_test.cpp、idd_vmon_policy_test.cpp
// 编进同一个 exe，共用计数）。覆盖：
//   - ParseModeString：合法值（含 1280x720@60 开发板验证用的缺省模式、CVT-RB 公式模式）、首尾空白与大小写 x、
//     abc / 缺 @ / 带尾巴、0x0@60、超大值、刷新率越界、像素时钟越界——回缺省并给原因；空指针 = 没有值。
//   - EDID：128 字节校验和为 0；头、版本 1.4、无扩展块、HDMI-a 数字输入、显示器名描述符。
//   - 模式表：28 项、无重复、顺序按 idd_edid.h 的模式表；Mode 在表里与不在表里两种的首选下标；
//     BuildModeList 在缓冲容量 0、1、28、29 时的返回个数与写入项数。
//   - 模式回调的两趟调用计划 PlanModeList：输入 0、1、28、29、30 的动作、个数与首选下标。
//   - EDID 的建立时序两字节、8 格标准时序逐字节、字节 24 的首选时序位。
//   - 台号 0～3 的序列号与名字，越界台号按最近的边界。
//   - 详细时序描述符：1920x1080@60 与 1280x720@60 逐字段等于 DMT 4 / DMT 82（= CTA-861 VIC 4 / VIC 16）
//     的标准时序（像素时钟、消隐、前廊、同步宽、极性）；800x600@60、1024x768@60、1280x1024@60 同样按表核对。
//   - 详细时序描述符的字节版面：1920x1080@60（CTA-861 常见描述符）、1280x720@60、1024x768@60 的 18 字节
//     逐字节等于固定向量；字节 11 的四组高 2 位与字节 17 的同步类型、极性；模式表 28 项解码后同步落在消隐之内。
//   - 公式模式（CVT-RB）：消隐常量、实际刷新率回到整 60 Hz、往返一致。
//   - ParseEdidPreferredMode：坏头、坏校验和、坏版本、全零时序、缓冲太小的拒绝原因。
// idd_edid.h 不依赖 Windows 头，本文件也不 include windows.h。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VDP-CFG-MODE-EDID、VDP-CFG-MODE-PLAN
#include "../idd_edid.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

extern int g_fail;
extern int g_checks;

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

// 18 字节详细时序描述符解出的字段（核对字节版面用）
struct DtdFields
{
    uint32_t clk, hActive, hBlank, hFporch, hSync, vActive, vBlank, vFporch, vSync;
    bool hPos, vPos;
    uint32_t syncType;   // 字节 17 的 bit4-3：3 = 数字分离同步
    bool interlaced;     // 字节 17 的 bit7
    uint32_t stereo;     // 字节 17 的 bit6-5 与 bit0
};

// 按 EDID 1.4 的详细时序描述符版面解码，拆法与内核驱动 driver/dispout_edid.c 的 RkgDispEdidDtdToMode 相同：
// 水平前廊、水平同步宽各 10 位，垂直前廊、垂直同步宽各 6 位，四者的高 2 位都在字节 11；
// 同步类型与极性在字节 17。解码与 FillDtd 分开写，不能用 FillDtd 的写法反推。
static DtdFields DtdDecode(const uint8_t* p)
{
    DtdFields d;
    d.clk = p[0] | ((uint32_t)p[1] << 8);
    d.hActive = p[2] | (((uint32_t)p[4] & 0xF0) << 4);
    d.hBlank = p[3] | (((uint32_t)p[4] & 0x0F) << 8);
    d.vActive = p[5] | (((uint32_t)p[7] & 0xF0) << 4);
    d.vBlank = p[6] | (((uint32_t)p[7] & 0x0F) << 8);
    d.hFporch = (uint32_t)p[8] | (((uint32_t)p[11] & 0xC0) << 2);
    d.hSync = (uint32_t)p[9] | (((uint32_t)p[11] & 0x30) << 4);
    d.vFporch = (((uint32_t)p[11] & 0x0C) << 2) | ((uint32_t)p[10] >> 4);
    d.vSync = (((uint32_t)p[11] & 0x03) << 4) | ((uint32_t)p[10] & 0x0F);
    d.syncType = ((uint32_t)p[17] >> 3) & 0x03;
    d.hPos = (p[17] & 0x02) != 0;
    d.vPos = (p[17] & 0x04) != 0;
    d.interlaced = (p[17] & 0x80) != 0;
    d.stereo = ((uint32_t)p[17] & 0x61);
    return d;
}

// EDID 偏移 54 的第一描述符
static DtdFields DtdOf(const uint8_t* e)
{
    return DtdDecode(e + 54);
}

static uint32_t EdidChecksum(const uint8_t* e)
{
    uint32_t sum = 0;
    for (uint32_t i = 0; i < 128; i++) { sum += e[i]; }
    return sum & 0xFF;
}

static rkidd::ModeConfig ModeOf(const char* s)
{
    return rkidd::ParseModeString(s);
}

// 一个 DTD 字段组逐项等于期望（DMT / CVT-RB 的标准值）
static void CheckDtd(const DtdFields& d, uint32_t clk, uint32_t hA, uint32_t hB, uint32_t hFp, uint32_t hSw,
                     uint32_t vA, uint32_t vB, uint32_t vFp, uint32_t vSw, bool hp, bool vp, int line)
{
    g_checks += 11;
    if (d.clk != clk || d.hActive != hA || d.hBlank != hB || d.hFporch != hFp || d.hSync != hSw ||
        d.vActive != vA || d.vBlank != vB || d.vFporch != vFp || d.vSync != vSw || d.hPos != hp || d.vPos != vp)
    {
        g_fail++;
        printf("FAIL %s:%d: DTD got clk=%u h=%u+%u (fp %u sw %u) v=%u+%u (fp %u sw %u) pol %d%d\n",
               __FILE__, line, d.clk, d.hActive, d.hBlank, d.hFporch, d.hSync, d.vActive, d.vBlank, d.vFporch, d.vSync,
               (int)d.hPos, (int)d.vPos);
    }
}

static void TestParseMode(void)
{
    // 合法值。1920x1080@60 也是开发板上虚拟显示器实际报的模式（开发板实测），缺省与它一致。
    {
        const rkidd::ModeConfig c = ModeOf("1920x1080@60");
        CHECK_EQ(c.width, 1920); CHECK_EQ(c.height, 1080); CHECK_EQ(c.refresh, 60);
        CHECK(c.source == rkidd::ModeSource::Value);
        CHECK_EQ(c.why[0], '\0');
    }
    {
        const rkidd::ModeConfig c = ModeOf("1280x720@60");
        CHECK_EQ(c.width, 1280); CHECK_EQ(c.height, 720); CHECK_EQ(c.refresh, 60);
        CHECK(c.source == rkidd::ModeSource::Value);
    }
    {
        // 表里没有的模式：范围内走 CVT-RB 公式
        const rkidd::ModeConfig c = ModeOf("2560x1440@60");
        CHECK_EQ(c.width, 2560); CHECK_EQ(c.height, 1440); CHECK_EQ(c.refresh, 60);
        CHECK(c.source == rkidd::ModeSource::Value);
    }
    {
        // 首尾空白与大写 X 都接受
        const rkidd::ModeConfig c = ModeOf("  1920X1080@60 ");
        CHECK_EQ(c.width, 1920); CHECK_EQ(c.height, 1080);
        CHECK(c.source == rkidd::ModeSource::Value);
    }
    // 没有值（键或值读不出）：按缺省，不算非法
    {
        const rkidd::ModeConfig c = ModeOf(nullptr);
        CHECK_EQ(c.width, rkidd::kModeDefaultWidth); CHECK_EQ(c.height, rkidd::kModeDefaultHeight);
        CHECK_EQ(c.refresh, rkidd::kModeDefaultRefresh);
        CHECK(c.source == rkidd::ModeSource::Missing);
    }
    // 格式解析不了：回缺省并给原因
    const char* badForm[] = { "abc", "1920x1080", "", "1920x1080@60x", "x1080@60", "1920x@60" };
    for (const char* s : badForm)
    {
        const rkidd::ModeConfig c = ModeOf(s);
        CHECK_EQ(c.width, 1920); CHECK_EQ(c.height, 1080); CHECK_EQ(c.refresh, 60);
        CHECK(c.source == rkidd::ModeSource::BadForm);
        CHECK(c.why[0] != '\0');
        if (c.why[0] == '\0') { printf("  (bad-form case '%s' gave no reason)\n", s); }
    }
    // 超出范围：回缺省并给原因。0x0@60 与超大值是任务单点名的两个
    {
        const rkidd::ModeConfig c = ModeOf("0x0@60");
        CHECK_EQ(c.width, 1920); CHECK_EQ(c.height, 1080); CHECK_EQ(c.refresh, 60);
        CHECK(c.source == rkidd::ModeSource::BadRange);
        CHECK(std::strstr(c.why, "width") != nullptr);
        CHECK(std::strstr(c.why, "0") != nullptr);
    }
    {
        const rkidd::ModeConfig c = ModeOf("99999x99999@999");
        CHECK_EQ(c.width, 1920); CHECK_EQ(c.height, 1080);
        CHECK(c.source == rkidd::ModeSource::BadRange);
        CHECK(c.why[0] != '\0');
    }
    {
        const rkidd::ModeConfig c = ModeOf("1920x1080@300");    // 刷新率越界
        CHECK(c.source == rkidd::ModeSource::BadRange);
        CHECK(std::strstr(c.why, "refresh") != nullptr);
        CHECK_EQ(c.refresh, 60);
    }
    {
        const rkidd::ModeConfig c = ModeOf("4096x2160@60");     // 宽度超过 DTD 的 12 位字段
        CHECK(c.source == rkidd::ModeSource::BadRange);
        CHECK(std::strstr(c.why, "width") != nullptr);
    }
    {
        // 在字段范围内但像素时钟超 655.35 MHz（CVT-RB 公式算出）
        const rkidd::ModeConfig c = ModeOf("4095x4095@240");
        CHECK(c.source == rkidd::ModeSource::BadRange);
        CHECK(std::strstr(c.why, "pixel clock") != nullptr);
        CHECK_EQ(c.width, 1920); CHECK_EQ(c.refresh, 60);
    }
}

static void TestEdidLayout(void)
{
    uint8_t e[rkidd::kEdidSize];
    const rkidd::ModeConfig c = ModeOf("1920x1080@60");
    rkidd::BuildEdid(c, e);
    // 校验和为 0（任务单点名的核对）
    CHECK_EQ(EdidChecksum(e), 0);
    static const uint8_t kHeader[8] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    CHECK(std::memcmp(e, kHeader, sizeof(kHeader)) == 0);
    CHECK_EQ(e[18], 1); CHECK_EQ(e[19], 4);          // EDID 1.4
    CHECK_EQ(e[126], 0);                              // 无扩展块
    CHECK_EQ(e[20], 0xA2);                            // 数字输入、8 bpc、HDMI-a
    CHECK_EQ(e[8], 0x49); CHECK_EQ(e[9], 0x74);      // PnP ID "RKT" 大端
    CHECK_EQ(e[10], 0x04); CHECK_EQ(e[11], 0x0E);    // 产品号 3588（0x0E04）小端
    // 显示器名描述符（第二描述符，0xFC）
    CHECK_EQ(e[72], 0); CHECK_EQ(e[73], 0); CHECK_EQ(e[74], 0);
    CHECK_EQ(e[75], 0xFC); CHECK_EQ(e[76], 0);
    CHECK(std::memcmp(e + 77, "RK3588 VMon", 11) == 0);
    CHECK_EQ(e[88], 0);                               // 名字区按 NUL 填满
    // 建立时序：字节 35 bit0 = 800×600@60，字节 36 bit3 = 1024×768@60，其余位不用
    CHECK_EQ(e[35], 0x01);
    CHECK_EQ(e[36], 0x08);
    // 8 格标准时序逐字节核对：第 1 字节 = 宽 / 8 − 31；第 2 字节高 2 位是宽高比（0 = 16:10、2 = 5:4、
    // 3 = 16:9），低 6 位 = 刷新率 − 60 = 0。顺序是 1920×1200、1920×1080、1680×1050、1600×900、
    // 1440×900、1280×1024、1280×800、1280×720。
    static const uint8_t kStdBytes[16] = {
        0xD1, 0x00,  0xD1, 0xC0,  0xB3, 0x00,  0xA9, 0xC0,
        0x95, 0x00,  0x81, 0x80,  0x81, 0x00,  0x81, 0xC0,
    };
    for (uint32_t i = 0; i < 16; i++) { CHECK_EQ(e[38 + i], kStdBytes[i]); }
    CHECK_EQ(e[24], 0x02);                            // 特性：首选时序是第一描述符
    // 第三、四描述符不用（全 0）
    bool tailZero = true;
    for (uint32_t i = 108; i < 126; i++) { if (e[i] != 0) { tailZero = false; } }
    CHECK(tailZero);
}

static void TestDmtDtd(void)
{
    // 1920x1080@60 = DMT 82 = CTA-861 VIC 16：148.500 MHz；2200x1125（消隐 280 = 88+44+148、45 = 4+5+36）；+/+
    {
        const rkidd::ModeTiming t = rkidd::BuildTiming(1920, 1080, 60);
        CHECK_EQ(t.clock10k, 14850);
        CHECK_EQ(t.hActive, 1920); CHECK_EQ(t.hBlank, 280); CHECK_EQ(t.hFporch, 88); CHECK_EQ(t.hSync, 44);
        CHECK_EQ(t.vActive, 1080); CHECK_EQ(t.vBlank, 45); CHECK_EQ(t.vFporch, 4); CHECK_EQ(t.vSync, 5);
        CHECK(t.hPos); CHECK(t.vPos);
        CHECK_EQ(t.hBlank - t.hFporch - t.hSync, 148);   // 行后廊 148
        CHECK_EQ(t.vBlank - t.vFporch - t.vSync, 36);    // 场后廊 36
    }
    // 1280x720@60 = DMT 4 = CTA-861 VIC 4：74.250 MHz；1650x750（370 = 110+40+220、30 = 5+5+20）；+/+
    {
        const rkidd::ModeTiming t = rkidd::BuildTiming(1280, 720, 60);
        CHECK_EQ(t.clock10k, 7425);
        CHECK_EQ(t.hActive, 1280); CHECK_EQ(t.hBlank, 370); CHECK_EQ(t.hFporch, 110); CHECK_EQ(t.hSync, 40);
        CHECK_EQ(t.vActive, 720); CHECK_EQ(t.vBlank, 30); CHECK_EQ(t.vFporch, 5); CHECK_EQ(t.vSync, 5);
        CHECK(t.hPos); CHECK(t.vPos);
        CHECK_EQ(t.hBlank - t.hFporch - t.hSync, 220);
        CHECK_EQ(t.vBlank - t.vFporch - t.vSync, 20);
    }
    // 字节版面：EDID 里的 DTD 与 BuildTiming 的字段一致，且往返解析回到同一模式
    const char* modes[] = { "1920x1080@60", "1280x720@60", "1024x768@60" };
    for (const char* s : modes)
    {
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(ModeOf(s), e);
        CHECK_EQ(EdidChecksum(e), 0);
        const DtdFields d = DtdOf(e);
        const rkidd::ModeTiming t = rkidd::BuildTiming(d.hActive, d.vActive, 60);
        CHECK_EQ(t.clock10k, d.clk);
        CHECK_EQ(t.hBlank, d.hBlank); CHECK_EQ(t.hFporch, d.hFporch); CHECK_EQ(t.hSync, d.hSync);
        CHECK_EQ(t.vBlank, d.vBlank); CHECK_EQ(t.vFporch, d.vFporch); CHECK_EQ(t.vSync, d.vSync);
        CHECK_EQ(t.hPos, d.hPos); CHECK_EQ(t.vPos, d.vPos);
        const rkidd::EdidTiming rt = rkidd::ParseEdidPreferredMode(e, rkidd::kEdidSize);
        CHECK(rt.ok);
        CHECK_EQ(rt.width, d.hActive); CHECK_EQ(rt.height, d.vActive); CHECK_EQ(rt.refresh, 60);
    }
    // 1080p 的 DTD 字节逐项核对（任务单点名的两个模式之一，另一见上）
    {
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(ModeOf("1920x1080@60"), e);
        const DtdFields d = DtdOf(e);
        CheckDtd(d, 14850, 1920, 280, 88, 44, 1080, 45, 4, 5, true, true, __LINE__);
    }
    // 表里其余三个 DMT 模式：时钟与消隐划分按表核对；800x600@60 的实际刷新率 60.3 Hz 四舍五入回 60
    {
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(ModeOf("800x600@60"), e);
        CheckDtd(DtdOf(e), 4000, 800, 256, 40, 128, 600, 28, 1, 4, true, true, __LINE__);
        CHECK_EQ(EdidChecksum(e), 0);
        const rkidd::EdidTiming rt = rkidd::ParseEdidPreferredMode(e, sizeof(e));
        CHECK(rt.ok);
        CHECK_EQ(rt.refresh, 60);
    }
    {
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(ModeOf("1024x768@60"), e);
        CheckDtd(DtdOf(e), 6500, 1024, 320, 24, 136, 768, 38, 3, 6, false, false, __LINE__);
        CHECK_EQ(EdidChecksum(e), 0);
    }
    {
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(ModeOf("1280x1024@60"), e);
        CheckDtd(DtdOf(e), 10800, 1280, 408, 48, 112, 1024, 42, 1, 3, true, true, __LINE__);
        CHECK_EQ(EdidChecksum(e), 0);
    }
}

// 固定向量：驱动写出的 18 字节与外部给出的标准描述符逐字节比较，不经过本文件的解码函数。
//   1920x1080@60（CTA-861 VIC 16）的字节：02 3A 80 18 71 38 2D 40 58 2C 45 00 xx xx xx 00 00 1E，
//   这是显示器 EDID 里常见的 1080p60 描述符；字节 12～14 是各显示器自己的图像尺寸，本驱动写 0，按 0 比较。
//   1280x720@60（CTA-861 VIC 4）：按 VIC 4 的标准时序（74.25 MHz，1280+370、720+30，前廊 110 / 5，
//   同步宽 40 / 5，正极性）手工编码：01 1D 00 72 51 D0 1E 20 6E 28 55 00 xx xx xx 00 00 1E。
//   1024x768@60（DMT）：负极性，字节 17 = 0x18。
static void TestDtdFixedVectors(void)
{
    struct Vector
    {
        const char* mode;
        uint8_t bytes[18];
    };
    static const Vector kVectors[] = {
        { "1920x1080@60", { 0x02, 0x3A, 0x80, 0x18, 0x71, 0x38, 0x2D, 0x40, 0x58, 0x2C, 0x45, 0x00,
                            0x00, 0x00, 0x00, 0x00, 0x00, 0x1E } },
        { "1280x720@60",  { 0x01, 0x1D, 0x00, 0x72, 0x51, 0xD0, 0x1E, 0x20, 0x6E, 0x28, 0x55, 0x00,
                            0x00, 0x00, 0x00, 0x00, 0x00, 0x1E } },
        { "1024x768@60",  { 0x64, 0x19, 0x00, 0x40, 0x41, 0x00, 0x26, 0x30, 0x18, 0x88, 0x36, 0x00,
                            0x00, 0x00, 0x00, 0x00, 0x00, 0x18 } },
    };
    for (const Vector& v : kVectors)
    {
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(ModeOf(v.mode), e);
        for (uint32_t i = 0; i < 18; i++)
        {
            g_checks++;
            if (e[54 + i] != v.bytes[i])
            {
                g_fail++;
                printf("FAIL %s:%d: %s DTD byte %u got 0x%02X, want 0x%02X\n", __FILE__, __LINE__, v.mode, i,
                       e[54 + i], v.bytes[i]);
            }
        }
    }

    // 字节 11 的四组高 2 位与字节 10 的拆分：用超过低位宽度的取值直接调 FillDtd，
    // 每组高位取不同的值，放错位置时解码结果必然不同。
    {
        rkidd::ModeTiming t;
        t.clock10k = 0x1234;
        t.hActive = 0xABC; t.hBlank = 0x5DE; t.hFporch = 0x2F1; t.hSync = 0x1A2;
        t.vActive = 0x987; t.vBlank = 0x3B4; t.vFporch = 0x2D; t.vSync = 0x3E;
        t.hPos = false; t.vPos = true;
        uint8_t d[18];
        std::memset(d, 0xEE, sizeof(d));
        rkidd::FillDtd(d, t);
        CHECK_EQ(d[8], 0xF1); CHECK_EQ(d[9], 0xA2);
        CHECK_EQ(d[10], 0xDE);                                   // 垂直前廊低 4 位 0xD、同步宽低 4 位 0xE
        CHECK_EQ(d[11], (2u << 6) | (1u << 4) | (2u << 2) | 3u); // 0x9B
        CHECK_EQ(d[17], 0x1C);                                   // 数字分离同步、垂直正、水平负
        const DtdFields f = DtdDecode(d);
        CHECK_EQ(f.clk, 0x1234);
        CHECK_EQ(f.hActive, 0xABC); CHECK_EQ(f.hBlank, 0x5DE); CHECK_EQ(f.hFporch, 0x2F1); CHECK_EQ(f.hSync, 0x1A2);
        CHECK_EQ(f.vActive, 0x987); CHECK_EQ(f.vBlank, 0x3B4); CHECK_EQ(f.vFporch, 0x2D); CHECK_EQ(f.vSync, 0x3E);
        CHECK(!f.hPos); CHECK(f.vPos);
        for (uint32_t i = 12; i < 17; i++) { CHECK_EQ(d[i], 0); }
    }

    // 模式表 28 项（另加表外的公式模式）：解码后同步落在消隐之内（前廊 + 同步宽 < 消隐，因而同步宽 < 消隐），
    // 字段等于 BuildTiming，字节 17 是数字分离同步、非隔行、非立体，极性与时序一致。
    for (uint32_t i = 0; i < rkidd::kModeTableCount; i++)
    {
        const rkidd::ModeEntry& m = rkidd::kModeTable[i];
        char s[32];
        std::snprintf(s, sizeof(s), "%ux%u@%u", m.width, m.height, m.refresh);
        const rkidd::ModeConfig c = ModeOf(s);
        CHECK(c.source == rkidd::ModeSource::Value);
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(c, e);
        const DtdFields d = DtdOf(e);
        const rkidd::ModeTiming t = rkidd::BuildTiming(m.width, m.height, m.refresh);
        const bool syncInBlank = d.hSync < d.hBlank && d.vSync < d.vBlank &&
                                 d.hFporch + d.hSync < d.hBlank && d.vFporch + d.vSync < d.vBlank;
        g_checks++;
        if (!syncInBlank)
        {
            g_fail++;
            printf("FAIL %s:%d: %s sync outside blanking: h fp %u sw %u blank %u, v fp %u sw %u blank %u\n",
                   __FILE__, __LINE__, s, d.hFporch, d.hSync, d.hBlank, d.vFporch, d.vSync, d.vBlank);
        }
        CheckDtd(d, t.clock10k, t.hActive, t.hBlank, t.hFporch, t.hSync, t.vActive, t.vBlank, t.vFporch, t.vSync,
                 t.hPos, t.vPos, __LINE__);
        CHECK_EQ(d.syncType, 3);
        CHECK(!d.interlaced);
        CHECK_EQ(d.stereo, 0);
        CHECK_EQ(EdidChecksum(e), 0);
    }
}

static void TestFormulaModes(void)
{
    // CVT-RB 的固定常量与内部一致性；实际刷新率回整 60 Hz
    const char* modes[] = { "2560x1440@60", "1920x1200@60", "1600x900@60", "3840x2160@60", "640x480@60" };
    for (const char* s : modes)
    {
        const rkidd::ModeConfig c = ModeOf(s);
        CHECK(c.source == rkidd::ModeSource::Value);
        const rkidd::ModeTiming t = rkidd::BuildTiming(c.width, c.height, c.refresh);
        CHECK_EQ(t.hBlank, 160); CHECK_EQ(t.hFporch, 48); CHECK_EQ(t.hSync, 32);   // RB 固定水平消隐
        CHECK_EQ(t.vFporch, 3);
        CHECK(t.vSync == 4 || t.vSync == 5);
        CHECK(t.vBlank >= t.vFporch + t.vSync + 6);                                // 460 µs 折算后的最少行数
        CHECK(t.clock10k <= rkidd::kMaxClock10k);
        // 时钟与总量一致：clock10k 是 total×refresh 向上取整到 10 kHz，偏差 < 10 kHz
        const uint64_t total = (uint64_t)(t.hActive + t.hBlank) * (t.vActive + t.vBlank);
        const uint64_t clockHz = (uint64_t)t.clock10k * 10000;
        const uint64_t wantHz = total * c.refresh;
        CHECK(clockHz >= wantHz && clockHz - wantHz < 10000ull);
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(c, e);
        CHECK_EQ(EdidChecksum(e), 0);
        const rkidd::EdidTiming rt = rkidd::ParseEdidPreferredMode(e, sizeof(e));
        CHECK(rt.ok);
        CHECK_EQ(rt.width, c.width); CHECK_EQ(rt.height, c.height);
        CHECK(rt.refresh >= c.refresh - 1 && rt.refresh <= c.refresh + 1);
    }
    // 4:3 模式同步宽 4 行、16:9 同步宽 5 行
    CHECK_EQ(rkidd::BuildTiming(640, 480, 60).vSync, 4);
    CHECK_EQ(rkidd::BuildTiming(2560, 1440, 60).vSync, 5);
}

static void TestModeTable(void)
{
    // 项数与无重复
    CHECK_EQ(rkidd::kModeTableCount, 28);
    CHECK_EQ(sizeof(rkidd::kModeTable) / sizeof(rkidd::kModeTable[0]), 28);
    bool unique = true;
    for (uint32_t i = 0; i < rkidd::kModeTableCount; i++)
    {
        for (uint32_t j = i + 1; j < rkidd::kModeTableCount; j++)
        {
            const rkidd::ModeEntry& a = rkidd::kModeTable[i];
            const rkidd::ModeEntry& b = rkidd::kModeTable[j];
            if (a.width == b.width && a.height == b.height && a.refresh == b.refresh) { unique = false; }
        }
    }
    CHECK(unique);
    // 顺序按模式表：分组顺序照表，组内刷新率从高到低
    static const struct { uint32_t w, h; uint32_t refreshes[4]; uint32_t n; } kGroups[] = {
        { 2560, 1440, { 60, 30 }, 2 },
        { 1920, 1200, { 60, 30 }, 2 },
        { 1920, 1080, { 144, 120, 60, 30 }, 4 },
        { 1680, 1050, { 60, 30 }, 2 },
        { 1600,  900, { 60, 30 }, 2 },
        { 1440,  900, { 60, 30 }, 2 },
        { 1366,  768, { 60, 30 }, 2 },
        { 1280, 1024, { 60, 30 }, 2 },
        { 1280,  800, { 60, 30 }, 2 },
        { 1280,  720, { 144, 120, 60, 30 }, 4 },
        { 1024,  768, { 60, 30 }, 2 },
        {  800,  600, { 60, 30 }, 2 },
    };
    uint32_t idx = 0;
    for (const auto& g : kGroups)
    {
        for (uint32_t k = 0; k < g.n; k++)
        {
            if (idx < rkidd::kModeTableCount)
            {
                CHECK_EQ(rkidd::kModeTable[idx].width, g.w);
                CHECK_EQ(rkidd::kModeTable[idx].height, g.h);
                CHECK_EQ(rkidd::kModeTable[idx].refresh, g.refreshes[k]);
            }
            idx++;
        }
    }
    CHECK_EQ(idx, rkidd::kModeTableCount);

    // Mode 在表里：首选下标指到表里的那一项，总项数仍是 28
    static const struct { const char* mode; uint32_t preferred; } kInTable[] = {
        { "1920x1080@60", 6 },
        { "1280x720@60", 22 },
    };
    for (const auto& c : kInTable)
    {
        rkidd::ModeEntry list[rkidd::kMaxModeListCount] = {};
        uint32_t preferred = 0xFFFFFFFF;
        const uint32_t n = rkidd::BuildModeList(ModeOf(c.mode), list, rkidd::kMaxModeListCount, &preferred);
        CHECK_EQ(n, 28);
        CHECK_EQ(preferred, c.preferred);
        CHECK_EQ(list[preferred].width, rkidd::kModeTable[c.preferred].width);
        CHECK_EQ(list[preferred].height, rkidd::kModeTable[c.preferred].height);
        CHECK_EQ(list[preferred].refresh, rkidd::kModeTable[c.preferred].refresh);
    }

    // Mode 不在表里：插到表头，共 29 项，首选下标 0
    static const struct { const char* mode; uint32_t w, h, r; } kNotInTable[] = {
        { "3840x2160@60", 3840, 2160, 60 },
        { "1234x567@50", 1234, 567, 50 },
    };
    for (const auto& c : kNotInTable)
    {
        rkidd::ModeEntry list[rkidd::kMaxModeListCount] = {};
        uint32_t preferred = 0xFFFFFFFF;
        const uint32_t n = rkidd::BuildModeList(ModeOf(c.mode), list, rkidd::kMaxModeListCount, &preferred);
        CHECK_EQ(n, 29);
        CHECK_EQ(preferred, 0);
        CHECK_EQ(list[0].width, c.w); CHECK_EQ(list[0].height, c.h); CHECK_EQ(list[0].refresh, c.r);
        // 表头之后原样是 28 项表
        bool same = true;
        for (uint32_t i = 0; i < rkidd::kModeTableCount; i++)
        {
            if (list[i + 1].width != rkidd::kModeTable[i].width ||
                list[i + 1].height != rkidd::kModeTable[i].height ||
                list[i + 1].refresh != rkidd::kModeTable[i].refresh) { same = false; }
        }
        CHECK(same);
    }

    // 缺省（值不存在）：1920x1080@60 在表里，首选下标 6
    {
        rkidd::ModeEntry list[rkidd::kMaxModeListCount] = {};
        uint32_t preferred = 0xFFFFFFFF;
        const uint32_t n = rkidd::BuildModeList(ModeOf(nullptr), list, rkidd::kMaxModeListCount, &preferred);
        CHECK_EQ(n, 28);
        CHECK_EQ(preferred, 6);
    }

    // 缓冲容量：0、1 是开发板系统先后给的两个值，28、29 是整表边界。返回个数与容量无关，写入项数受容量限制。
    static const struct { const char* mode; uint32_t capacity; uint32_t wantCount; uint32_t wantWritten; } kCaps[] = {
        { "1920x1080@60",  0, 28,  0 },
        { "1920x1080@60",  1, 28,  1 },
        { "1920x1080@60", 28, 28, 28 },
        { "1920x1080@60", 29, 28, 28 },
        { "3840x2160@60",  0, 29,  0 },
        { "3840x2160@60",  1, 29,  1 },
        { "3840x2160@60", 28, 29, 28 },
        { "3840x2160@60", 29, 29, 29 },
    };
    for (const auto& c : kCaps)
    {
        rkidd::ModeEntry list[rkidd::kMaxModeListCount];
        for (uint32_t i = 0; i < rkidd::kMaxModeListCount; i++) { list[i] = rkidd::ModeEntry{ 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF }; }
        uint32_t preferred = 0xFFFFFFFF;
        const uint32_t n = rkidd::BuildModeList(ModeOf(c.mode), list, c.capacity, &preferred);
        CHECK_EQ(n, c.wantCount);
        uint32_t written = 0;
        for (uint32_t i = 0; i < rkidd::kMaxModeListCount; i++)
        {
            if (list[i].width != 0xFFFFFFFF) { written++; }
        }
        CHECK_EQ(written, c.wantWritten);
        // 容量为 0 时也给出首选下标
        if (c.capacity == 0) { CHECK(preferred < c.wantCount); }
    }
    // 空指针缓冲：只回个数
    {
        uint32_t preferred = 0xFFFFFFFF;
        CHECK_EQ(rkidd::BuildModeList(ModeOf("1920x1080@60"), nullptr, 4, &preferred), 28);
        CHECK_EQ(preferred, 6);
    }
}

// 三个模式回调的两趟调用计划。输入个数 0、1、28、29、30 都按原样走一遍（0 与 1 是开发板系统
// 先后给的两个值，开发板实测），Mode 在表里（28 项）与
// 不在表里（29 项）各一遍，核对动作、个数与首选下标，并按计划填一次表核对写入。
static void TestModeListPlan(void)
{
    static const struct { const char* mode; uint32_t inputCount; rkidd::ModeListAction action; uint32_t count; uint32_t preferred; } kCases[] = {
        // Mode 在表里：1920x1080@60 是第 6 项
        { "1920x1080@60",  0, rkidd::ModeListAction::Count,    28, 6 },
        { "1920x1080@60",  1, rkidd::ModeListAction::TooSmall, 28, 6 },
        { "1920x1080@60", 28, rkidd::ModeListAction::Fill,     28, 6 },
        { "1920x1080@60", 29, rkidd::ModeListAction::Fill,     28, 6 },
        { "1920x1080@60", 30, rkidd::ModeListAction::Fill,     28, 6 },
        // Mode 不在表里：插到表头，共 29 项，首选下标 0。28 不够 29 项，回缓冲不够
        { "3840x2160@60",  0, rkidd::ModeListAction::Count,    29, 0 },
        { "3840x2160@60",  1, rkidd::ModeListAction::TooSmall, 29, 0 },
        { "3840x2160@60", 28, rkidd::ModeListAction::TooSmall, 29, 0 },
        { "3840x2160@60", 29, rkidd::ModeListAction::Fill,     29, 0 },
        { "3840x2160@60", 30, rkidd::ModeListAction::Fill,     29, 0 },
    };
    for (const auto& c : kCases)
    {
        const rkidd::ModeConfig m = ModeOf(c.mode);
        const rkidd::ModeListPlan plan = rkidd::PlanModeList(m, c.inputCount);
        CHECK(plan.action == c.action);
        CHECK_EQ(plan.count, c.count);
        CHECK_EQ(plan.preferred, c.preferred);
        // 填表这一趟：写入的项数等于个数，内容与表一致
        if (plan.action == rkidd::ModeListAction::Fill)
        {
            rkidd::ModeEntry list[rkidd::kMaxModeListCount] = {};
            uint32_t preferred = 0xFFFFFFFF;
            CHECK_EQ(rkidd::BuildModeList(m, list, plan.count, &preferred), plan.count);
            CHECK_EQ(preferred, plan.preferred);
            const bool inserted = (plan.count != rkidd::kModeTableCount);
            bool same = true;
            for (uint32_t i = 0; i < plan.count; i++)
            {
                const rkidd::ModeEntry want = inserted ? (i == 0 ? rkidd::ModeEntry{ m.width, m.height, m.refresh }
                                                                : rkidd::kModeTable[i - 1])
                                                       : rkidd::kModeTable[i];
                if (list[i].width != want.width || list[i].height != want.height || list[i].refresh != want.refresh) { same = false; }
            }
            CHECK(same);
        }
    }
}

static void TestEdidSlots(void)
{
    // 台号 0～3：序列号 = 台号 + 1；第 0 台名字没有编号，其余带 2～4
    static const char* kNames[4] = { "RK3588 VMon", "RK3588 VMon 2", "RK3588 VMon 3", "RK3588 VMon 4" };
    const rkidd::ModeConfig c = ModeOf("1920x1080@60");
    for (uint32_t slot = 0; slot < 4; slot++)
    {
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(c, e, slot);
        CHECK_EQ(e[12], slot + 1);
        CHECK_EQ(EdidChecksum(e), 0);
        const size_t len = std::strlen(kNames[slot]);
        CHECK(len <= 13);
        CHECK(std::memcmp(e + 77, kNames[slot], len) == 0);
        CHECK_EQ(e[77 + len], 0);                      // 不足 13 字节时按 NUL 填满
    }
    // 越界台号按最近的边界：4 及以上按 3，名字与序列号仍是允许的最后一台
    {
        uint8_t e[rkidd::kEdidSize];
        rkidd::BuildEdid(c, e, 4);
        CHECK_EQ(e[12], 4);
        CHECK(std::memcmp(e + 77, "RK3588 VMon 4", 13) == 0);
        CHECK_EQ(EdidChecksum(e), 0);
        rkidd::BuildEdid(c, e, 100);
        CHECK_EQ(e[12], 4);
        CHECK(std::memcmp(e + 77, "RK3588 VMon 4", 13) == 0);
        // 不给台号时按第 0 台，原有调用点行为不变
        rkidd::BuildEdid(c, e);
        CHECK_EQ(e[12], 1);
        CHECK(std::memcmp(e + 77, "RK3588 VMon", 11) == 0);
    }
}

static void TestEdidRejects(void)
{
    uint8_t e[rkidd::kEdidSize];
    rkidd::BuildEdid(ModeOf("1920x1080@60"), e);

    rkidd::EdidTiming r = rkidd::ParseEdidPreferredMode(e, 64);      // 缓冲太小
    CHECK(!r.ok); CHECK(r.why[0] != '\0');
    r = rkidd::ParseEdidPreferredMode(nullptr, rkidd::kEdidSize);    // 空指针
    CHECK(!r.ok);
    r = rkidd::ParseEdidPreferredMode(e, 0);
    CHECK(!r.ok);

    uint8_t bad[rkidd::kEdidSize];
    std::memcpy(bad, e, sizeof(bad));
    bad[127] = (uint8_t)(bad[127] ^ 0xFF);                            // 坏校验和
    r = rkidd::ParseEdidPreferredMode(bad, sizeof(bad));
    CHECK(!r.ok); CHECK(std::strstr(r.why, "checksum") != nullptr);

    std::memcpy(bad, e, sizeof(bad));
    bad[0] = 0xFF;                                                    // 坏头
    r = rkidd::ParseEdidPreferredMode(bad, sizeof(bad));
    CHECK(!r.ok); CHECK(std::strstr(r.why, "header") != nullptr);

    std::memcpy(bad, e, sizeof(bad));
    bad[18] = 2;                                                      // 版本不是 1
    {   // 修回校验和，让拒绝只由版本触发
        uint8_t sum = 0;
        for (uint32_t i = 0; i < 127; i++) { sum = (uint8_t)(sum + bad[i]); }
        bad[127] = (uint8_t)(0x100 - sum);
    }
    r = rkidd::ParseEdidPreferredMode(bad, sizeof(bad));
    CHECK(!r.ok); CHECK(std::strstr(r.why, "version") != nullptr);

    std::memcpy(bad, e, sizeof(bad));
    std::memset(bad + 54, 0, 18);                                     // 第一描述符全零（不是时序）
    {
        uint8_t sum = 0;
        for (uint32_t i = 0; i < 127; i++) { sum = (uint8_t)(sum + bad[i]); }
        bad[127] = (uint8_t)(0x100 - sum);
    }
    r = rkidd::ParseEdidPreferredMode(bad, sizeof(bad));
    CHECK(!r.ok); CHECK(std::strstr(r.why, "zero") != nullptr);
}

void TestEdid(void)
{
    TestParseMode();
    TestModeTable();
    TestModeListPlan();
    TestEdidLayout();
    TestDmtDtd();
    TestDtdFixedVectors();
    TestFormulaModes();
    TestEdidSlots();
    TestEdidRejects();
}
