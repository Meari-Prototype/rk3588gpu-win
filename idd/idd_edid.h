// idd_edid.h：虚拟显示器的模式配置与 EDID 生成。纯函数，无 Windows 依赖，PC 单测
// idd/test/idd_edid_test.cpp 直接 include 同一份；rk3588idd.cpp 只负责读注册表与调 IddCx。
// 行为：
// 设备硬件键（HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters）的 Mode（REG_SZ，形如 1920x1080@60，缺省 1920x1080@60）是首选模式，
// 并给出 28 项常用模式表（12 种分辨率、30/60 Hz，1920×1080 与 1280×720 另加 120/144 Hz）。
// 驱动按需要生成 128 字节 EDID 1.4（头、厂商与产品号、序列号与名字、建立时序、8 格标准时序、
// 一个详细时序描述符、校验和），显示器描述与目标模式报整张表。取值解析不了或超出能报的范围时用缺省值，
// 并写一行原因（原值与理由）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VDP-CFG-MODE-EDID、VDP-CFG-MODE-PLAN
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace rkidd
{

// ---- 缺省与范围 ------------------------------------------------------------------------------------------------------
// 缺省模式为 1920x1080@60。范围按 EDID 详细时序描述符（DTD）的字段宽度定：宽 / 高各 12 位（≤ 4095），
// 像素时钟 16 位 10 kHz 单位（≤ 655.35 MHz）；刷新率 10～240 Hz 覆盖常见值。
static constexpr uint32_t kModeDefaultWidth = 1920;
static constexpr uint32_t kModeDefaultHeight = 1080;
static constexpr uint32_t kModeDefaultRefresh = 60;
static constexpr uint32_t kModeMinWidth = 64;
static constexpr uint32_t kModeMaxWidth = 4095;
static constexpr uint32_t kModeMinHeight = 64;
static constexpr uint32_t kModeMaxHeight = 4095;
static constexpr uint32_t kModeMinRefresh = 10;
static constexpr uint32_t kModeMaxRefresh = 240;
static constexpr uint32_t kEdidSize = 128;
static constexpr uint32_t kMaxClock10k = 65535;   // 655.35 MHz：DTD 像素时钟字段的极限

// 读到的是什么：正常值、没有 / 读不出、格式解析不了、超出范围。后两种用缺省并写一行原因。
enum class ModeSource
{
    Value,      // 解析出有效模式
    Missing,    // 值不存在或读不出（按缺省，不写原因）
    BadForm,    // 不是 <宽>x<高>@<刷新> 的形式（按缺省，写原因）
    BadRange,   // 形式对但超出范围（按缺省，写原因）
};

inline const char* ModeSourceName(ModeSource s)
{
    switch (s)
    {
    case ModeSource::Value: return "value";
    case ModeSource::Missing: return "missing";
    case ModeSource::BadForm: return "bad-form";
    case ModeSource::BadRange: return "bad-range";
    }
    return "?";
}

struct ModeConfig
{
    uint32_t width = kModeDefaultWidth;     // 生效的模式（含缺省）
    uint32_t height = kModeDefaultHeight;
    uint32_t refresh = kModeDefaultRefresh;
    ModeSource source = ModeSource::Missing;
    char raw[40] = {};                       // 原值（窄字符，截到 39 字节，写日志用）
    char why[96] = {};                       // BadForm / BadRange 的英文原因（进日志）
};

// 解析 "<宽>x<高>@<刷新>"（允许首尾空白、x 大小写）。s 为空指针表示值不存在 / 读不出（按缺省，不写原因）。
// 数字超出 4095×4095@999 之外先截断再判范围，原因里带截断后的值。范围核对包括 CVT-RB 公式算出的像素时钟。
ModeConfig ParseModeString(const char* s);

// ---- 模式表 ---------------------------------------------------------------------------------------------------------
// 常用模式表：12 种分辨率、30/60 Hz，1920×1080 与 1280×720 另加 120/144 Hz，共 28 项。
// 顺序：面积从大到小，同分辨率按刷新率从高到低。
// 表里不放 3840×2160：多台高分辨率会用尽 GPU 段 1 的 256 MiB，要 4K 时设 Mode = 3840x2160@60。
struct ModeEntry
{
    uint32_t width, height, refresh;
};

static constexpr uint32_t kModeTableCount = 28;
static constexpr uint32_t kMaxModeListCount = kModeTableCount + 1;   // Mode 不在表里时插到表头，共 29 项

static constexpr ModeEntry kModeTable[kModeTableCount] = {
    { 2560, 1440,  60 }, { 2560, 1440,  30 },
    { 1920, 1200,  60 }, { 1920, 1200,  30 },
    { 1920, 1080, 144 }, { 1920, 1080, 120 }, { 1920, 1080,  60 }, { 1920, 1080,  30 },
    { 1680, 1050,  60 }, { 1680, 1050,  30 },
    { 1600,  900,  60 }, { 1600,  900,  30 },
    { 1440,  900,  60 }, { 1440,  900,  30 },
    { 1366,  768,  60 }, { 1366,  768,  30 },
    { 1280, 1024,  60 }, { 1280, 1024,  30 },
    { 1280,  800,  60 }, { 1280,  800,  30 },
    { 1280,  720, 144 }, { 1280,  720, 120 }, { 1280,  720,  60 }, { 1280,  720,  30 },
    { 1024,  768,  60 }, { 1024,  768,  30 },
    {  800,  600,  60 }, {  800,  600,  30 },
};

// 生成监视器模式表并把首选模式（Mode）并入：Mode 在表里时就是表里的那一项；不在表里时插到表头，共 29 项。
// 返回需要的项数（与 capacity 无关），实际写入 min(需要, capacity) 项；preferred 回首选模式的下标。
// 系统对模式回调调用两趟：先给 capacity 0 只要个数，再给缓冲（开发板先后给 0 和 1）。
inline uint32_t BuildModeList(const ModeConfig& m, ModeEntry* out, uint32_t capacity, uint32_t* preferred)
{
    uint32_t inTable = kModeTableCount;
    for (uint32_t i = 0; i < kModeTableCount; i++)
    {
        if (kModeTable[i].width == m.width && kModeTable[i].height == m.height && kModeTable[i].refresh == m.refresh)
        {
            inTable = i;
            break;
        }
    }
    const bool inserted = (inTable == kModeTableCount);
    const uint32_t count = kModeTableCount + (inserted ? 1u : 0u);
    if (preferred != nullptr) { *preferred = inserted ? 0u : inTable; }
    if (out == nullptr) { return count; }
    if (capacity > count) { capacity = count; }
    for (uint32_t i = 0; i < capacity; i++)
    {
        if (inserted && i == 0) { out[i] = ModeEntry{ m.width, m.height, m.refresh }; }
        else { out[i] = kModeTable[inserted ? (i - 1) : i]; }
    }
    return count;
}

// ---- 模式回调的填表计划 ----------------------------------------------------------------------------------------------
// 三个模式回调（解析监视器描述、缺省模式、目标模式）都按两趟调用：输入个数为 0 时只回个数；不为 0 但比需要的少时
// 回 STATUS_BUFFER_TOO_SMALL，一项都不写；够时填满整表。开发板实测系统先用 0、再用 1 调用，
// 所以第二趟必然不够，不能只写一项就回成功。
enum class ModeListAction
{
    Count,      // 输入 0：只回个数
    TooSmall,   // 输入不为 0 但不够：回缓冲不够，不写
    Fill,       // 输入够：填满整表
};

struct ModeListPlan
{
    ModeListAction action = ModeListAction::Count;
    uint32_t count = 0;       // 需要的项数，回给系统的个数就是这个
    uint32_t preferred = 0;   // 首选模式下标
};

inline ModeListPlan PlanModeList(const ModeConfig& m, uint32_t inputCount)
{
    ModeListPlan p;
    p.count = BuildModeList(m, nullptr, 0, &p.preferred);
    if (inputCount == 0) { p.action = ModeListAction::Count; }
    else if (inputCount < p.count) { p.action = ModeListAction::TooSmall; }
    else { p.action = ModeListAction::Fill; }
    return p;
}

// ---- 时序 -----------------------------------------------------------------------------------------------------------
// DTD 的字段（消隐含前廊、同步宽、后廊；后廊 = 消隐 − 前廊 − 同步宽）。
struct ModeTiming
{
    uint32_t clock10k = 0;   // 像素时钟，10 kHz 单位（EDID 的存储单位）
    uint32_t hActive = 0, hBlank = 0, hFporch = 0, hSync = 0;
    uint32_t vActive = 0, vBlank = 0, vFporch = 0, vSync = 0;
    bool hPos = true;        // 行同步极性
    bool vPos = true;        // 场同步极性
};

// 按模式生成时序。五个常见模式用 DMT / CTA-861 的标准时序（像素时钟、消隐、前廊、同步宽、极性全按表）；
// 其它模式用 CVT-RB v1 公式（CVT 1.2 的 Reduced Blanking：水平消隐固定 160 = 前廊 48 + 同步 32 + 后廊 80，
// 垂直前廊 3 行，同步宽 4:3 与 5:4 取 4 行、其它取 5 行，最少垂直消隐 460 µs 且不少于 3+同步+6 行）。
// 公式的像素时钟进到 10 kHz（EDID 字段粒度），实际刷新率与要求值最多差约 0.1%。
// 调用方先经 ParseModeString 核对范围（公式可能超 655.35 MHz 时会落在 BadRange）。
struct DmtEntry
{
    uint32_t w, h, r, clk;                       // 分辨率、刷新率、像素时钟（10 kHz）
    uint32_t hb, hfp, hsw, vb, vfp, vsw;         // 水平 / 垂直消隐及内部划分
    bool hp, vp;
};

// 依据：VESA DMT v1.0 与 CTA-861 的时序表（数值两个标准一致）。
// 1280x720@60 = DMT 4 = VIC 4；1920x1080@60 = DMT 82 = VIC 16。
static constexpr DmtEntry kDmtTimings[] = {
    {  800,  600, 60,  4000, 256,  40, 128, 28, 1, 4, true,  true  },
    { 1024,  768, 60,  6500, 320,  24, 136, 38, 3, 6, false, false },
    { 1280,  720, 60,  7425, 370, 110,  40, 30, 5, 5, true,  true  },
    { 1280, 1024, 60, 10800, 408,  48, 112, 42, 1, 3, true,  true  },
    { 1920, 1080, 60, 14850, 280,  88,  44, 45, 4, 5, true,  true  },
};

inline ModeTiming BuildTiming(uint32_t width, uint32_t height, uint32_t refresh)
{
    ModeTiming t;
    for (const DmtEntry& e : kDmtTimings)
    {
        if (e.w == width && e.h == height && e.r == refresh)
        {
            t.clock10k = e.clk;
            t.hActive = e.w; t.hBlank = e.hb; t.hFporch = e.hfp; t.hSync = e.hsw;
            t.vActive = e.h; t.vBlank = e.vb; t.vFporch = e.vfp; t.vSync = e.vsw;
            t.hPos = e.hp; t.vPos = e.vp;
            return t;
        }
    }

    // CVT-RB v1。整数运算：帧时间取 ns（60 Hz → 16666666 ns），行周期估算先按最少消隐行摊。
    t.hActive = width; t.hBlank = 160; t.hFporch = 48; t.hSync = 32;
    t.vActive = height;
    t.vFporch = 3;
    t.vSync = (height * 4 == width * 3 || height * 5 == width * 4) ? 4 : 5;   // 4:3 与 5:4 → 4 行
    t.hPos = true; t.vPos = true;
    const uint64_t frameNs = 1000000000ull / refresh;
    const uint32_t denom = height + t.vFporch + t.vSync + 6;
    const uint64_t hperiodNs = (frameNs > 460000ull) ? (frameNs - 460000ull) / denom : 1;
    uint32_t vblank = (uint32_t)((460000ull + hperiodNs - 1) / hperiodNs);    // 460 µs → 行数，向上取整
    const uint32_t vblankMin = t.vFporch + t.vSync + 6;
    if (vblank < vblankMin) { vblank = vblankMin; }
    t.vBlank = vblank;
    t.clock10k = (uint32_t)(((uint64_t)(width + t.hBlank) * (height + vblank) * refresh + 9999) / 10000);
    return t;
}

// CVT-RB 公式的时序（范围核对与生成共用）。超出 DTD 能表示的范围（像素时钟 > 655.35 MHz）返回 false，
// out 里仍填好算出的值（原因日志用）。
inline bool BuildRbTiming(uint32_t width, uint32_t height, uint32_t refresh, ModeTiming* out)
{
    ModeTiming t = BuildTiming(width, height, refresh);
    if (out != nullptr) { *out = t; }
    return t.clock10k <= kMaxClock10k;
}

// ---- EDID 生成 ------------------------------------------------------------------------------------------------------
// 厂商 PnP ID "RKT"（自造的三字母，压缩成 2 字节大端）、产品号 3588（2 字节小端）。
// 两者只影响 Windows 显示的设备标识，不影响时序。
static constexpr uint16_t kEdidMfrId = (18u << 10) | (11u << 5) | 20u;   // R=18, K=11, T=20
static constexpr uint16_t kEdidProduct = 3588;
static constexpr uint16_t kEdidModelYear = 2026 - 1990;                  // EDID 的年份基准是 1990
static constexpr uint32_t kEdidSlotCount = 4;                            // 台号 0～3，对应 1～4 台虚拟显示器

// 建立时序的两个位（EDID 1.4 字节 35、36 的版面）：800×600@60 在字节 35 bit0，1024×768@60 在字节 36 bit3。
static constexpr uint8_t kEstablished1 = 0x01;   // 800×600@60
static constexpr uint8_t kEstablished2 = 0x08;   // 1024×768@60

// 标准时序 8 格，都是 60 Hz。第 1 字节 = 宽 / 8 − 31（宽最多 2288，2560 与 1366 写不进）；
// 第 2 字节高 2 位是宽高比（0 = 16:10、2 = 5:4、3 = 16:9），低 6 位 = 刷新率 − 60。
struct StdTimingEntry
{
    uint16_t width;
    uint8_t aspect;
};

static constexpr StdTimingEntry kStdTimings[] = {
    { 1920, 0 },   // 1920×1200，16:10
    { 1920, 3 },   // 1920×1080，16:9
    { 1680, 0 },   // 1680×1050，16:10
    { 1600, 3 },   // 1600×900，16:9
    { 1440, 0 },   // 1440×900，16:10
    { 1280, 2 },   // 1280×1024，5:4
    { 1280, 0 },   // 1280×800，16:10
    { 1280, 3 },   // 1280×720，16:9
};

// 把 DTD 填进 18 字节（EDID 偏移 54 起的第一描述符）。版面按 EDID 1.4 的详细时序描述符。
// VESA E-EDID 规范原文本机没有；逐字节与本项目内核驱动解析真实显示器 EDID 的
// driver/dispout_edid.c 的 RkgDispEdidDtdToMode 对照，并与 CTA-861 1080p60 的常见描述符
// 02 3A 80 18 71 38 2D 40 58 2C 45 00 xx xx xx 00 00 1E 逐字节一致（单测 TestDtdFixedVectors）。
//   字节 0-1    像素时钟，16 位小端，10 kHz 单位。
//   字节 2-4    水平有效与水平消隐各 12 位：2、3 是低 8 位，4 的高半字节是有效的高 4 位、低半字节是消隐的高 4 位。
//   字节 5-7    垂直有效与垂直消隐，拆法同上。
//   字节 8、9   水平前廊、水平同步宽的低 8 位（两者各 10 位）。
//   字节 10     高半字节是垂直前廊的低 4 位，低半字节是垂直同步宽的低 4 位（两者各 6 位）。
//   字节 11     四个字段的高 2 位：bit7-6 水平前廊、bit5-4 水平同步宽、bit3-2 垂直前廊、bit1-0 垂直同步宽。
//   字节 12～14 图像尺寸（mm），本驱动写 0（未定义）。
//   字节 15、16 水平、垂直边框，写 0。
//   字节 17     标志：bit7 隔行、bit6-5 与 bit0 立体，写 0；bit4-3 = 11 表示数字分离同步；
//               bit2 垂直同步正极性、bit1 水平同步正极性。
// 各字段先截到它在描述符里的位宽再拆分。BuildTiming 的取值（DMT 表与 CVT-RB 常量）都在位宽之内，
// 截位只防止越界的值写进相邻字段。
inline void FillDtd(uint8_t* d, const ModeTiming& t)
{
    const uint32_t clk = t.clock10k & 0xFFFF;
    const uint32_t hA = t.hActive & 0xFFF, hB = t.hBlank & 0xFFF;
    const uint32_t vA = t.vActive & 0xFFF, vB = t.vBlank & 0xFFF;
    const uint32_t hFp = t.hFporch & 0x3FF, hSw = t.hSync & 0x3FF;
    const uint32_t vFp = t.vFporch & 0x3F, vSw = t.vSync & 0x3F;
    d[0] = (uint8_t)(clk & 0xFF);
    d[1] = (uint8_t)(clk >> 8);
    d[2] = (uint8_t)(hA & 0xFF);
    d[3] = (uint8_t)(hB & 0xFF);
    d[4] = (uint8_t)(((hA >> 8) << 4) | (hB >> 8));
    d[5] = (uint8_t)(vA & 0xFF);
    d[6] = (uint8_t)(vB & 0xFF);
    d[7] = (uint8_t)(((vA >> 8) << 4) | (vB >> 8));
    d[8] = (uint8_t)(hFp & 0xFF);
    d[9] = (uint8_t)(hSw & 0xFF);
    d[10] = (uint8_t)(((vFp & 0x0F) << 4) | (vSw & 0x0F));
    d[11] = (uint8_t)(((hFp >> 8) << 6) | ((hSw >> 8) << 4) | ((vFp >> 4) << 2) | (vSw >> 4));
    d[12] = 0; d[13] = 0; d[14] = 0;
    d[15] = 0; d[16] = 0;
    d[17] = (uint8_t)(0x18 | (t.vPos ? 0x04 : 0) | (t.hPos ? 0x02 : 0));
}

// 生成 128 字节 EDID 1.4。版面：头 8 字节；厂商 / 产品号 / 序列号；EDID 1.4；数字输入 8bpc HDMI-a；
// sRGB 原色（字节 25-34 按 10 位定点拆分）；建立时序两位、标准时序 8 格（与模式表一致）；
// 第一描述符（54-71）= 配置模式的 DTD；第二描述符（72-89）= 显示器名；第三、四描述符不用；
// 无扩展块；末字节校验和（前 127 字节之和模 256 为 0）。
// slot 是台号 0～3：序列号 = 台号 + 1，第 0 台叫 "RK3588 VMon"，其余 "RK3588 VMon 2"～"RK3588 VMon 4"。
// 台号 4 及以上按第 3 台，保证名字与序列号始终在多台允许的范围内。
inline void BuildEdid(const ModeConfig& m, uint8_t* out, uint32_t slot = 0)
{
    const uint32_t idx = (slot < kEdidSlotCount) ? slot : (kEdidSlotCount - 1);
    std::memset(out, 0, kEdidSize);
    static const uint8_t kHeader[8] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    std::memcpy(out, kHeader, sizeof(kHeader));
    out[8] = (uint8_t)(kEdidMfrId >> 8);          // PnP ID 大端
    out[9] = (uint8_t)(kEdidMfrId & 0xFF);
    out[10] = (uint8_t)(kEdidProduct & 0xFF);     // 产品号小端
    out[11] = (uint8_t)(kEdidProduct >> 8);
    out[12] = (uint8_t)(idx + 1);                 // 序列号 1～4（低字节，小端）：系统靠它分辨各台
    out[16] = 0;                                  // 生产周：未定义
    out[17] = (uint8_t)kEdidModelYear;            // 型号年
    out[18] = 1; out[19] = 4;                     // EDID 1.4
    out[20] = 0x80 | (2 << 4) | 2;                // 数字输入、8 bpc、HDMI-a
    out[21] = 0; out[22] = 0;                     // 屏幕尺寸（cm）：未定义
    out[23] = 120;                                // gamma = 120/100 + 1 = 2.2
    out[24] = 0x02;                               // 特性：bit1 = 首选时序是第一描述符（EDID 1.4）
    // sRGB / D65 原色坐标（×1024 取整后按 10 位拆：高 8 位各占一字节，低 2 位拼在首尾两字节）
    const uint16_t redX = 655, redY = 338, greenX = 307, greenY = 614, blueX = 154, blueY = 61, whiteX = 320, whiteY = 337;
    out[25] = (uint8_t)(((redX & 3) << 6) | ((redY & 3) << 4) | ((greenX & 3) << 2) | (greenY & 3));
    out[26] = (uint8_t)(redX >> 2);
    out[27] = (uint8_t)(redY >> 2);
    out[28] = (uint8_t)(greenX >> 2);
    out[29] = (uint8_t)(greenY >> 2);
    out[30] = (uint8_t)(blueX >> 2);
    out[31] = (uint8_t)(blueY >> 2);
    out[32] = (uint8_t)(whiteX >> 2);
    out[33] = (uint8_t)(whiteY >> 2);
    out[34] = (uint8_t)(((blueX & 3) << 6) | ((blueY & 3) << 4) | ((whiteX & 3) << 2) | (whiteY & 3));
    out[35] = kEstablished1;                      // 建立时序 I
    out[36] = kEstablished2;                      // 建立时序 II
    for (uint32_t i = 0; i < sizeof(kStdTimings) / sizeof(kStdTimings[0]); i++)
    {
        out[38 + 2 * i] = (uint8_t)(kStdTimings[i].width / 8 - 31);
        out[39 + 2 * i] = (uint8_t)(kStdTimings[i].aspect << 6);   // 都是 60 Hz，低 6 位为 0
    }
    FillDtd(out + 54, BuildTiming(m.width, m.height, m.refresh));
    // 第二描述符：显示器名（0xFC，最多 13 字节，13 字符时没有结尾的 NUL）
    out[75] = 0xFC;
    char name[14] = {};
    if (idx == 0) { std::snprintf(name, sizeof(name), "RK3588 VMon"); }
    else { std::snprintf(name, sizeof(name), "RK3588 VMon %u", idx + 1); }
    for (uint32_t i = 0; i < 13 && name[i] != '\0'; i++) { out[77 + i] = (uint8_t)name[i]; }
    out[126] = 0;                                 // 无扩展块
    uint8_t sum = 0;
    for (uint32_t i = 0; i < 127; i++) { sum = (uint8_t)(sum + out[i]); }
    out[127] = (uint8_t)(0x100 - sum);
}

// ---- EDID 解析（ParseMonitorDescription 用，也是单测的往返核对）------------------------------------------------------
struct EdidTiming
{
    bool ok = false;
    const char* why = "";     // ok = false 的英文原因（进日志）
    uint32_t width = 0, height = 0;
    uint32_t refresh = 0;     // 实际刷新率四舍五入到整 Hz（DMT 表里 800x600@60 实为 60.3 Hz → 60）
};

// 校验头、长度、校验和、版本，再取第一描述符（首选时序）。EDID 是我们自己生成的；不认得时驱动按配置的模式报。
inline EdidTiming ParseEdidPreferredMode(const uint8_t* edid, uint32_t size)
{
    EdidTiming r;
    if (edid == nullptr || size < kEdidSize) { r.why = "EDID smaller than 128 bytes"; return r; }
    static const uint8_t kHeader[8] = { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    if (std::memcmp(edid, kHeader, sizeof(kHeader)) != 0) { r.why = "EDID header is not 00 FF FF FF FF FF FF 00"; return r; }
    uint8_t sum = 0;
    for (uint32_t i = 0; i < kEdidSize; i++) { sum = (uint8_t)(sum + edid[i]); }
    if (sum != 0) { r.why = "EDID checksum is not 0"; return r; }
    if (edid[18] != 1) { r.why = "EDID version is not 1"; return r; }
    const uint32_t clock10k = edid[54] | ((uint32_t)edid[55] << 8);
    const uint32_t hActive = edid[56] | (((uint32_t)edid[58] & 0xF0) << 4);
    const uint32_t hBlank = edid[57] | (((uint32_t)edid[58] & 0x0F) << 8);
    const uint32_t vActive = edid[59] | (((uint32_t)edid[61] & 0xF0) << 4);
    const uint32_t vBlank = edid[60] | (((uint32_t)edid[61] & 0x0F) << 8);
    if (clock10k == 0 || hActive == 0 || vActive == 0 || hBlank == 0 || vBlank == 0)
    {
        r.why = "first detailed timing has a zero field (not a timing)";
        return r;
    }
    const uint64_t total = (uint64_t)(hActive + hBlank) * (vActive + vBlank);
    r.refresh = (uint32_t)(((uint64_t)clock10k * 10000 + total / 2) / total);
    r.width = hActive;
    r.height = vActive;
    r.ok = true;
    return r;
}

// ---- 模式解析 -------------------------------------------------------------------------------------------------------
inline ModeConfig ParseModeString(const char* s)
{
    ModeConfig c;
    if (s == nullptr) { c.source = ModeSource::Missing; return c; }   // 值不存在 / 读不出：按缺省，不写原因
    size_t n = 0;
    while (s[n] != '\0' && n < sizeof(c.raw) - 1) { c.raw[n] = s[n]; n++; }
    c.raw[n] = '\0';

    // 首尾空白跳过；数字分段累计，超过 9999999 截断（原因里带截断值即可）
    const char* p = c.raw;
    while (*p == ' ' || *p == '\t') { p++; }
    uint32_t vals[3] = { 0, 0, 0 };
    int part = 0;
    bool formOk = true;
    while (part < 3)
    {
        if (*p < '0' || *p > '9') { formOk = false; break; }
        uint32_t v = 0;
        while (*p >= '0' && *p <= '9')
        {
            if (v <= 9999999) { v = v * 10 + (uint32_t)(*p - '0'); }
            p++;
        }
        vals[part] = v;
        part++;
        if (part == 1 && *p != 'x' && *p != 'X') { formOk = false; break; }
        if (part == 1) { p++; continue; }
        if (part == 2 && *p != '@') { formOk = false; break; }
        if (part == 2) { p++; continue; }
    }
    if (formOk)
    {
        while (*p == ' ' || *p == '\t') { p++; }
        if (*p != '\0') { formOk = false; }
    }
    if (!formOk || part != 3)
    {
        c.source = ModeSource::BadForm;
        std::snprintf(c.why, sizeof(c.why), "%s", (*c.raw == '\0') ? "value is empty" : "not in <width>x<height>@<refresh> form");
        return c;
    }
    const uint32_t w = vals[0], h = vals[1], refresh = vals[2];
    if (w < kModeMinWidth || w > kModeMaxWidth)
    {
        c.source = ModeSource::BadRange;
        std::snprintf(c.why, sizeof(c.why), "width %u outside %u..%u", w, kModeMinWidth, kModeMaxWidth);
        return c;
    }
    if (h < kModeMinHeight || h > kModeMaxHeight)
    {
        c.source = ModeSource::BadRange;
        std::snprintf(c.why, sizeof(c.why), "height %u outside %u..%u", h, kModeMinHeight, kModeMaxHeight);
        return c;
    }
    if (refresh < kModeMinRefresh || refresh > kModeMaxRefresh)
    {
        c.source = ModeSource::BadRange;
        std::snprintf(c.why, sizeof(c.why), "refresh %u outside %u..%u", refresh, kModeMinRefresh, kModeMaxRefresh);
        return c;
    }
    // 表里没有的模式走 CVT-RB 公式；先核对公式算出的像素时钟在 DTD 能表示的范围内
    bool inTable = false;
    for (const DmtEntry& e : kDmtTimings) { if (e.w == w && e.h == h && e.r == refresh) { inTable = true; break; } }
    if (!inTable)
    {
        ModeTiming t;
        if (!BuildRbTiming(w, h, refresh, &t))
        {
            c.source = ModeSource::BadRange;
            std::snprintf(c.why, sizeof(c.why), "pixel clock %u.%u MHz above the %.2f MHz limit of the EDID detailed timing",
                          t.clock10k / 100, t.clock10k % 100, (double)kMaxClock10k / 100.0);
            return c;
        }
    }
    c.width = w; c.height = h; c.refresh = refresh;
    c.source = ModeSource::Value;
    return c;
}

}  // namespace rkidd
