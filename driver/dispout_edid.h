// dispout_edid.h：EDID / CTA-861 解析与时间参数表的纯函数接口。
// 文档：DSP-MON-EDID
// SPDX-License-Identifier: MIT AND BSD-2-Clause-Patent
// Copyright (c) 2026 Meari
// Copyright (c) 2025, Mario Bălănică <mariobalanica02@gmail.com>
// 取自 EDK2-rockchip 的部分按 BSD-2-Clause-Patent 发布，上面的 EDK2 权利人行照原文件保留；
//   本项目写的其余部分按 MIT 发布。两份许可正文见仓库根目录的 LICENSES/。
//
// 依据：纯函数文件不包含 rk3588gpu.h、ntddk.h；整文件搬自 archive/display/edid.c、archive/display/edid.h，前缀用
//   RkgDispEdid / RKG_DISP_EDID。时间参数结构名 RKG_DISP_EDID_MODE，避让 dispout.h 的提交模式 RKG_DISP_MODE。
//
// 时间参数表与解析逻辑部分移自 EDK2-rockchip：
//   Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/Edid.c（DTD 解析 :343-407，SVD→VIC :191-215）
//   Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/DisplayModes.c（VIC 1/4/16/90/95/100 数据）
//   Copyright (c) 2025, Mario Bălănică <mariobalanica02@gmail.com>
//   SPDX-License-Identifier: BSD-2-Clause-Patent
// 其余 VIC 数值依据 CTA-861 标准（对照 Linux drm_edid.c edid_cea_modes_1 逐条校对）。
//
// 设计约束（上限由调用方传入）：
//   * 像素时钟上限由 RKG_DISP_EDID_LIMITS 给：旧入口仍是 297 MHz（4K30），新入口按调用方的开关、
//     这台显示器的链路上限与视频端口上限三者取小。隔行、立体声、时钟为 0 的 DTD 一律丢弃。
//   * SVD 经 VIC 表映射，表内仅收逐行 VIC（594 MHz 的六档也收下，仍要过上面的时钟上限）；
//     查表失败或超出上限即跳过。
//   * 超过 600 MHz 字符率的模式不报：HDMI 2.1 FRL 不实施，见 RKG_DISP_EDID_SOURCE_MAX_KHZ。
//   * 去重 = 完整时间参数一致（时钟 + h/v 边界 + 极性，对齐 drm_mode_equal）；
//     重复项合并 Vic（取最小非零）与 Native 位。注：drm_mode_equal 还比宽高比，
//     这里不比（WDDM 模式不带宽高比），所以 VIC 2/3、16/76 这类只差宽高比的会合并。
//   * 输出排序：preferred 置顶，其次按面积（HDisplay×VDisplay）降序、刷新率降序。
//   * 先扫一遍 CTA 数据块算链路上限（Info 的 LinkMaxKhz 与 LinkWhy），再按上限收模式：
//     首选模式被滤掉时，上面那条"首选落到下一个 DTD"的规则照旧生效。
//
// 编译约束：内核态与用户态双通。定宽整数取 rk3588gpu_wddm.h（内核态内建 typedef，用户态 <stdint.h>），
// 与 dispout_regs.h 同一做法；不包含 rk3588gpu.h、ntddk.h，所以本文件与 .c 都能进主机单测 test/edid_test.c。
#pragma once

#include "rk3588gpu_wddm.h"
#include "dispout_s3d.h"

#define RKG_DISP_EDID_BLOCK_SIZE           128       // 单个 EDID 块字节数
#define RKG_DISP_EDID_MAX_BLOCKS           8         // 基础块 + 最多 7 个扩展块
#define RKG_DISP_EDID_MAX_MODES            32        // 单次解析最多缓存/输出的模式数
#define RKG_DISP_EDID_FP3D_LIST_CHARS      576       // Fp3d 列表缓冲字节数（含 NUL）：32 条各最长 16 字符、
                                                     // 31 个分隔符各 2 字符，再留 1 字节余量
#define RKG_DISP_EDID_CLOCK_LIMIT_KHZ      297000    // 主机单测按固定上限解析时的像素时钟上限（kHz），4K30 = 297 MHz
#define RKG_DISP_EDID_LINK_DEFAULT_KHZ     340000    // HDMI 1.4 的 TMDS 字符率上限（kHz），没有能力块时按它
#define RKG_DISP_EDID_SOURCE_MAX_KHZ       600000    // 源端能出的最大字符率（kHz）：HDMI 2.0 的 TMDS 上限，
                                                     // 也是 VOP2 每个视频端口的 600 MHz。超过它要 HDMI 2.1
                                                     // 的 FRL 链路，本项目不实施，一律不报
#define RKG_DISP_EDID_PORT_MAX_HACTIVE     4096      // VP1 与 VP2 的最大有效宽（像素）
#define RKG_DISP_EDID_PORT_MAX_VACTIVE     2304      // VP1 与 VP2 的最大有效高（像素）
#define RKG_DISP_EDID_VIC_MAP_BYTES        16        // 按 VIC 索引的位图字节数（128 位，位号 = VIC 1～127）

// 校验/解析结果码。
typedef enum _RKG_DISP_EDID_STATUS {
    RKG_DISP_EDID_OK = 0,          // 通过
    RKG_DISP_EDID_SHORT,           // 缓冲区不足（含声明扩展块未给全）
    RKG_DISP_EDID_BAD_HEADER,      // 基础块头 00 FF FF FF FF FF FF 00 不匹配
    RKG_DISP_EDID_BAD_CHECKSUM,    // 某块 128 字节和 mod 256 != 0
    RKG_DISP_EDID_BAD_EXT_COUNT,   // 扩展块数超过 RKG_DISP_EDID_MAX_BLOCKS-1
    RKG_DISP_EDID_BAD_PARAM,       // 空指针等调用方参数错误
} RKG_DISP_EDID_STATUS;

// 链路上限的来源，供日志写"上限是多少、按哪块算出来的"。
typedef enum _RKG_DISP_EDID_LINK_WHY {
    RKG_DISP_EDID_LINK_WHY_NO_CAP = 0,     // 没有 EDID，或有 EDID 但没有能力块：按 340 MHz
    RKG_DISP_EDID_LINK_WHY_VSDB,           // HDMI VSDB 声明了最大 TMDS 时钟，取它与 340 MHz 的小者
    RKG_DISP_EDID_LINK_WHY_FORUM,          // HDMI 论坛能力块（有 SCDC_Present）：候选上限 min(字符率, 600 MHz)，
                                           // 只在它高于 VSDB 那条的结果时覆盖
    RKG_DISP_EDID_LINK_WHY_FORUM_NO_SCDC,  // 有论坛块但 SCDC_Present = 0：高码率解不出来，候选上限 340 MHz，
                                           // 同样只在高于 VSDB 那条的结果时覆盖
} RKG_DISP_EDID_LINK_WHY;

// EDID 基础块（Block 0）中与显示决策相关的信息。字段均为原始 EDID 语义。
typedef struct _RKG_DISP_EDID_INFO {
    uint16_t ManufacturerId;     // 大端 5:5:5 厂商 ID（如 0x0DD4 = "CNT"）
    uint16_t ProductCode;        // 小端产品码
    uint32_t SerialNumber;       // 小端序列号
    uint8_t  Week;               // 生产周；0xFF 置 0
    uint16_t Year;               // 生产年（EDID 字节 + 1990）；0xFF 字段置 0
    uint8_t  Version;            // EDID 版本（通常 1）
    uint8_t  Revision;           // EDID 修订（1.3 = 3，1.4 = 4）
    // 基本块字节 24（特征字节）原值。bit0 是"支持连续频率"，可变刷新率的范围判定看它（照 Linux
    // drm_edid.c 的 get_monitor_range）；bit3/bit4 在 EDID 1.4 里是 YCbCr 4:4:4 / 4:2:2 的支持位，
    // 解析结果另记在 Edid14Ycbcr444 / Edid14Ycbcr422。
    uint8_t  Features;
    char     MonitorName[14];    // 0xFC 描述符，NUL 结尾（最长 13 字符）
    uint8_t  HasRangeLimits;     // 存在 0xFD 范围限制描述符
    uint8_t  MinVertRate;        // Hz
    uint8_t  MaxVertRate;        // Hz
    uint8_t  MinHorzKhz;         // kHz
    uint8_t  MaxHorzKhz;         // kHz
    uint16_t MaxPixelClockMhz;   // 0xFD 字段 ×10 后的 MHz 值（0 = 未声明）
    // 范围描述符的两个字节：字节 4 是 +255 偏移位（bit0 给最低、bit1 给最高），字节 10 是时序公式标志
    // （0x00 = 缺省 GTF、0x01 = 只给范围、0x02 = 第二套 GTF、0x04 = CVT）。可变刷新率只认 0x01。
    uint8_t  RangeOffsets;
    uint8_t  RangeFlags;
    uint8_t  HasCta;             // 存在 CTA-861 扩展块（tag 0x02）
    uint8_t  CtaRevision;        // CTA 修订号
    uint8_t  CtaNativeDtdCount;  // CTA 字节 3 低 4 位（native DTD 个数）
    // CTA 块头字节 3 的两种 YCbCr 支持位与视频能力数据块（扩展标签 0）。
    // CtaQy/CtaQs 是能力字节 bit7/bit6：1 = 该量化范围可选（sink 按 AVI 的 YQ/Q 解释像素）。
    uint8_t  CtaYcbcr444;        // CTA 头字节 3 bit5：支持 YCbCr 444（bit7 是 underscan、bit6 是 basic audio）
    uint8_t  CtaYcbcr422;        // CTA 头字节 3 bit4：支持 YCbCr 422
    uint8_t  HasCtaVcdb;         // 存在视频能力数据块（扩展标签 0）
    uint8_t  CtaQy;              // VCDB bit7：YCbCr 量化范围可选（1 = 可选）
    uint8_t  CtaQs;              // VCDB bit6：RGB 量化范围可选（1 = 可选）
    // CTA 数据块里的三种 HDMI 能力块与按它们算出的链路上限。
    // 识别与字节位置见 docs/display/monitors/edid/reference.md 的"能力块"一节。
    uint8_t  HasHdmiVsdb;        // 存在 HDMI VSDB（标签 3、OUI 字节 03 0C 00、载荷 >= 5 字节）
    uint16_t VsdbMaxTmdsMhz;     // VSDB 字节 7 x 5 = 最大 TMDS 时钟（MHz）；0 = 未声明或载荷不足 7 字节
    uint8_t  Stereo3d;           // 1 = 显示器声明 3D 且至少一条收下的模式可帧封装
    RKG_S3D_CAPS S3dCaps;        // 第一条带 HDMI_Video_Present 的 HDMI VSDB 的 3D 字段
    // VSDB 字节 6 的深色能力位（HDMI 1.4 的 DC_* 位）。输出位深策略读这四个位。
    uint8_t  VsdbDc30Bit;        // VSDB 字节 6 bit4：DC_30BIT（能收 30 位深色）
    uint8_t  VsdbDc36Bit;        // VSDB 字节 6 bit5：DC_36BIT
    uint8_t  VsdbDc48Bit;        // VSDB 字节 6 bit6：DC_48BIT
    uint8_t  VsdbDcY444;         // VSDB 字节 6 bit3：DC_Y444（深色下仍支持 YCbCr 4:4:4）
    uint8_t  HasHfBlock;         // 存在 HDMI 论坛能力块（载荷 >= 7 字节）
    uint8_t  HfFromScdb;         // 论坛块形式：1 = 标签 7 与扩展标签 0x79，0 = 标签 3 与 OUI 字节 D8 5D C4
    uint8_t  HfVersion;          // 论坛块字节 4 的版本号
    uint16_t HfMaxTmdsCharMhz;   // 论坛块字节 5 x 5 = 最大 TMDS 字符率（MHz）
    uint8_t  HfScdcPresent;      // 论坛块字节 6 bit7：显示器有 SCDC（1 = 能收高码率并重配比率）
    uint8_t  HfLte340Scramble;   // 论坛块字节 6 bit3：340 MHz 以下也要扰码
    // 论坛块里的 VRRmin 与 VRRmax：VRRmin 在字节 9 的 [5:0]，VRRmax 在字节 9 的 [7:6] 与字节 10（共 10 位）。
    // 这两项只写日志（本包对 HDMI 口一律判不支持，DP 口的范围来自范围描述符），不参与任何判定。
    // 同一份 EDID 有多条论坛块时取版本与字符率选中的那一条（见 RkgDispEdidNoteHfBlock）。
    uint8_t  HfVrrMin;
    uint16_t HfVrrMax;
    // YCbCr 4:2:0：论坛块字节 7 的 bit0～bit2 是 4:2:0 的深色位；Y420CMDB 的位图按 SVD 下标标出哪些
    // 视频数据块里的模式也能以 4:2:0 输出，解析时换成按 VIC 索引的位图；Y420VDB 列出只支持 4:2:0 的 VIC。
    uint8_t  HfDc30Bit420;       // 论坛块字节 7 bit0：DC_30bit_420（能收 10 位 4:2:0）
    uint8_t  HfDc36Bit420;       // 论坛块字节 7 bit1：DC_36bit_420（12 位）
    uint8_t  HfDc48Bit420;       // 论坛块字节 7 bit2：DC_48bit_420（16 位，本项目不报）
    uint8_t  Y420CmdbVic[RKG_DISP_EDID_VIC_MAP_BYTES];   // Y420CMDB 换成的 VIC 位图：该 VIC 也能 4:2:0
    uint8_t  Y420VdbVic[RKG_DISP_EDID_VIC_MAP_BYTES];    // Y420VDB：只支持 4:2:0 的 VIC
    // CTA 的色度数据块（扩展标签 0x05，CTA-861 里叫 Colorimetry Data Block）与 HDR 静态
    // 元数据块（扩展标签 0x06）。系统判广色域与 HDR 的高级颜色读数时，显示器描述符这道门槛就按这两块
    // 的声明解析（本驱动的口是外部 HDMI，系统退用 EDID，见 docs/external/dxgkrnl/advanced-color.md）；
    // 链路能力位的取值见 dispout_calc.c 的 RkgDispCalcMonitorLinkCaps。
    uint8_t  HasCtaColorimetry;  // 存在色度数据块（扩展标签 0x05）
    uint8_t  CtaXvYcc;           // 字节 1 的 [1:0]（xvYCC601/xvYCC709）任一置位
    uint8_t  CtaBt2020;          // 字节 1 的 [7:5]（BT2020cYCC/YCC/RGB）任一置位
    uint8_t  HasCtaHdrStatic;    // 存在 HDR 静态元数据块（扩展标签 0x06）
    uint8_t  CtaHdrSt2084;       // 字节 1 bit2：SMPTE ST2084 传递特性
    uint8_t  CtaHdrGamma;        // 字节 1 bit1：传统 gamma（HDR 亮度范围）
    // 能力扫描（唯一的 CTA 数据块迭代）一并记下的原始声明，色度覆盖与模式表都从这里取，不再各自扫一遍。
    // 多条同类块的合并：HDR 静态元数据块取最后一条（Linux drm_parse_hdr_metadata_block 每条都覆盖）；色度块的声明
    // 字节按位或。
    uint8_t  CtaColorimetryBits; // 色度块字节 1 的原值（各块按位或）
    uint8_t  CtaHdrEotf;         // HDR 静态元数据块字节 1 的 [3:0]：传递特性
    uint8_t  CtaHdrMetaType1;    // 字节 2 bit0：支持静态元数据类型 1（三个亮度码只在它为 1 时有意义）
    uint8_t  CtaHdrLumCodes;     // 载荷里有几个亮度码（0～3：字节 3 最大亮度、4 最大帧平均、5 最小亮度）
    uint8_t  CtaHdrMaxCll;       // 字节 3：最大亮度码
    uint8_t  CtaHdrMaxFall;      // 字节 4：最大帧平均亮度码
    uint8_t  CtaHdrMinCll;       // 字节 5：最小亮度码
    uint8_t  Chroma[10];         // 基本块字节 25～34 原值：两字节色度低位与红、绿、蓝、白 x/y 的高 8 位（类型 19 的色度坐标）
    uint32_t LinkMaxKhz;         // 链路上限：这台显示器能收的最大字符率（kHz）
    RKG_DISP_EDID_LINK_WHY LinkWhy;   // 上面那个值的来源
    // EDID 1.4 基本块的数字输入位深与两种 YCbCr 编码位。字节 20（输入）的 bit7 是数字输入、bit6:4 是位深码；
    // 字节 24（特性）的 bit3/bit4 是 YCbCr 4:4:4 与 4:2:2 的支持位。取法照主线的 update_display_info
    // [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6835-6879]：只有 1.4 且数字输入才有这三项，
    // 修订号小于 4 或模拟输入时三项全 0。目标 2（DP）的线路格式位读这三项，两个 HDMI 口的
    // 模式表仍按 CTA 头与 HDMI 能力块判。
    uint8_t  DigitalBpc;         // 位深码 1/2/3/4/5/6 → 6/8/10/12/14/16 位；0（未定义）与 7（保留值）记 0
    uint8_t  Edid14Ycbcr444;     // 1 = 字节 24 bit3：能收 YCbCr 4:4:4
    uint8_t  Edid14Ycbcr422;     // 1 = 字节 24 bit4：能收 YCbCr 4:2:2
} RKG_DISP_EDID_INFO;

// DRM 风格时间参数（与 drm_display_mode 的 h/v 六元组对应）。
typedef struct _RKG_DISP_EDID_MODE {
    uint32_t ClockKhz;           // 像素时钟，kHz（EDID 单位 10 kHz ×10）
    uint16_t HDisplay;           // 水平有效像素
    uint16_t HSyncStart;         // = HDisplay + 前肩
    uint16_t HSyncEnd;           // = HSyncStart + 同步脉宽
    uint16_t HTotal;             // = HDisplay + 消隐区
    uint16_t VDisplay;           // 垂直有效行
    uint16_t VSyncStart;
    uint16_t VSyncEnd;
    uint16_t VTotal;
    uint8_t  HSyncPositive;      // 1 = 正极性（高电平有效），0 = 负极性
    uint8_t  VSyncPositive;      // 同上
    uint8_t  Preferred;          // 本显示器首选模式（至多一个）
    uint8_t  Native;             // 来自 CTA native SVD
    uint8_t  Vic;                // CTA VIC；0 = 仅来自 DTD
    // 1 = 隔行，0 = 逐行。纵向四值是整帧的值（与 Linux drm_display_mode 的口径相同：1080i60 存 1080/1084/1094/1125），
    // 不存一场的值。DTD 的隔行项按标志位 bit7 与 CEA 隔行表换算成整帧值，VIC 的隔行项直接取 CTA 表的整帧值。
    uint8_t  Interlaced;
    uint8_t  Fp3d;               // 1 = 这条逐行模式可按 HDMI 1.4 帧封装输出（含链路上限核对）
} RKG_DISP_EDID_MODE;

// 把模式表里 Fp3d = 1 的条目按原顺序写成 `1920x1080@24, 1280x720@50` 形式的列表，返回条目数；
// 没有可帧封装的条目时写空字符串。刷新率由像素时钟与总像素数算出毫赫，再四舍五入到整数赫兹。
// Out 为空或 OutChars 为 0 时只计数；缓冲不足时列表截断。输入是解析输出的完整模式表且
// OutChars 不小于 RKG_DISP_EDID_FP3D_LIST_CHARS 时不会截断。
uint32_t
RkgDispEdidFp3dList(
    const RKG_DISP_EDID_MODE *Modes,
    uint32_t                  Count,
    char                     *Out,
    uint32_t                  OutChars);

// 收模式的上限。调用方按自己的开关与硬件上限填，本模块只按这些数过滤，不猜。
typedef struct _RKG_DISP_EDID_LIMITS {
    // 调用方必须传不小于 25000 的值（TMDS 点时钟下限），否则所有模式都被挡掉、模式表为空而
    // 解析仍返回 RKG_DISP_EDID_OK。注册表开关 HdmiMaxPixelKhz 夹到 [25000, 600000]
    // 再与 PHY 的像素上限取小者传进来。
    uint32_t MaxClockKhz;        // 像素时钟上限（kHz）：调用方的开关与 PHY 的像素上限取小者
    uint16_t MaxHActive;         // 有效宽上限：视频端口是 RKG_DISP_EDID_PORT_MAX_HACTIVE
    uint16_t MaxVActive;         // 有效高上限：视频端口是 RKG_DISP_EDID_PORT_MAX_VACTIVE
    uint8_t  UseLinkMax;         // 1 = 再与 Info.LinkMaxKhz 取小者；0 = 只看上面三个数（旧入口传 0）
    // 1 = 4:2:0 可用（系统经新接口提交时序时传 1：它可以选 4:2:0）：收 Y420VDB 里只支持 4:2:0 的模式，
    // Y420CMDB 声明也能 4:2:0 的模式按 4:2:0 的字符率放行。0 = 只按 RGB 收（旧入口只能出 RGB）。
    // 链路上限 Info.LinkMaxKhz 只看显示器的能力块，与这一格无关。
    uint8_t  Y420;
} RKG_DISP_EDID_LIMITS;

// 收模式的上限的唯一构造（纯函数）：模式枚举、类型 19 的位深并集与写缓存时的解析都用它，口径相同。
//   * 像素时钟上限 = min(回退开关 HdmiMaxPixelKhz, 源端上限 RKG_DISP_EDID_SOURCE_MAX_KHZ)；PHY 的像素上限
//     （dispout_hdptx.h 的 RKG_DISP_PHY_PIXEL_MAX_KHZ）与源端上限同为 600 000 kHz，驱动侧有编译期断言。
//   * 宽高上限是视频端口的 4096×2304；再与这台显示器的链路上限取小（UseLinkMax = 1）。
//   * SetTimings 非 0 时 4:2:0 可用（Y420 = 1）。
void
RkgDispEdidLimitsFor(
    uint32_t              HdmiMaxPixelKhz,
    uint32_t              SetTimings,
    RKG_DISP_EDID_LIMITS *Lim);

// 按 EDID 填出的色度覆盖，字段与 WDK 的 DXGK_COLORIMETRY 一一对应，但不引用 WDK 类型，
// 内核与主机单测编同一份。
//   * 八个坐标是 EDID 1.4 基本块字节 25～34 的 10 位编码（值 = 坐标 × 1024），与 DXGK_COLORIMETRY 的
//     "每个维度是 10 位、存在低位"同口径，按原样写入即可；系统只收 1～1023，任一为 0 时整份不报。
//   * 三档亮度的单位是 1/10000 nit（DXGK_COLORIMETRY 的口径）。取 CTA HDR 静态元数据块（扩展标签 0x06）
//     的三个码：最大亮度与最大帧平均亮度按 CTA-861.3 的 50 × 2^(码/32) nit，最小亮度按
//     最大亮度 × (码/255)^2 / 100 nit。
//   * FormatBitDepths 由调用方传入：本模块不判线路位深，调用方传 RkgDispCalcWireFormat 排好位的结论——
//     目标模式表传每条模式各自的返回值，类型 19 传全部可报模式的并集（位序与 D3DKMDT_WIRE_FORMAT_AND_PREFERENCE
//     相同）。
//   * 标准色度位取色度数据块（扩展标签 0x05）的 BT.2020 三位与 HDR 静态元数据块的 ST2084 位。
typedef struct _RKG_DISP_COLORIMETRY {
    uint32_t FormatBitDepths;      // 各编码的位深标志（Preference 两位为 0）
    uint16_t RedX;                 // 红原色 x，EDID 10 位编码
    uint16_t RedY;                 // 红原色 y
    uint16_t GreenX;               // 绿原色 x
    uint16_t GreenY;               // 绿原色 y
    uint16_t BlueX;                // 蓝原色 x
    uint16_t BlueY;                // 蓝原色 y
    uint16_t WhiteX;               // 白点 x
    uint16_t WhiteY;               // 白点 y
    uint32_t MinLuminance;         // 最小亮度，1/10000 nit
    uint32_t MaxLuminance;         // 最大亮度（小面积），1/10000 nit
    uint32_t MaxFullFrameLuminance;// 最大帧平均亮度（全屏），1/10000 nit
    uint8_t  Bt2020Ycc;            // 色度块声明 BT2020cYCC 或 BT2020YCC
    uint8_t  Bt2020Rgb;            // 色度块声明 BT2020RGB
    uint8_t  St2084;               // HDR 静态元数据块声明 ST2084
    uint8_t  Override;             // 1 = 上面各字段可用；0 = 没有可报的覆盖（结构全 0）
} RKG_DISP_COLORIMETRY;

// 由一份解析成功的 EDID 结果算色度覆盖（纯函数）。Info 是 RkgDispEdidParseEx 的输出（驱动里是写缓存时存下的
// Tgt[].EdidInfo），两个参数都不可空；FormatBitDepths 见上面的说明，原样写进结果。返回 1 = 已填（Override = 1），
// 0 = 没有可报的覆盖（结果全 0：基本块色度有 0、没有 HDR 静态元数据块、没声明静态元数据类型 1 或块里没有三个
// 亮度码）。系统约定 DXGK_COLORIMETRY 要么整份填满、要么整份清零，所以这里不填一半。
int
RkgDispEdidColorimetryOf(
    const RKG_DISP_EDID_INFO *Info,
    uint32_t                  FormatBitDepths,
    RKG_DISP_COLORIMETRY     *Out);

// ---- 类型 19（QUERYCOLORIMETRYOVERRIDES）的判定与 52 字节应答（纯函数） -----------------------------------------------
// 系统在生成目标模式表之前就来问这个类型：DDC 读完 EDID 紧接着是类型 20 与类型 19，模式表随后才建。那时 EDID 字节
// 已在缓存（Tgt[].EdidValid 为 1、EdidLen 是实际字节数），解析结果还没写进目标（Tgt[].EdidInfoValid 仍为 0）。
// 判定因此只看缓存字节：EdidInfoValid 原样传入，不参与判定。解析走建模式表同一个纯函数 RkgDispEdidParseEx，
// 线路位深走建模式表同一个 RkgDispCalcWireFormat（由调用方传入入口，见下面 WireFormatFn 的说明）。
//
// 应答是 52 字节，逐字段与 DXGK_COLORIMETRY 同宽同序（4 个坐标各 8 字节、三档亮度各 4、FormatBitDepths 4、
// StandardColorimetryFlags 4）[SDK: shared/d3dkmddi.h 的 DXGK_COLORIMETRY]；本头不引用 WDK 类型，驱动侧把这一份按字节
// 拷进 DXGK_COLORIMETRY 并在那里核两块的大小相同。
typedef struct _RKG_DISP_COLORIMETRY_ANSWER {
    uint32_t RedCx;               // RedPoint.cx：红原色 x，EDID 10 位编码
    uint32_t RedCy;               // RedPoint.cy
    uint32_t GreenCx;             // GreenPoint.cx
    uint32_t GreenCy;
    uint32_t BlueCx;              // BluePoint.cx
    uint32_t BlueCy;
    uint32_t WhiteCx;             // WhitePoint.cx
    uint32_t WhiteCy;
    uint32_t MinLuminance;        // 1/10000 nit
    uint32_t MaxLuminance;        // 1/10000 nit
    uint32_t MaxFullFrameLuminance;
    uint32_t FormatBitDepths;     // 与目标模式表上报的位序相同
    uint32_t StandardColorimetryFlags;   // 位 0 BT2020YCC、位 1 BT2020RGB、位 2 ST2084
} RKG_DISP_COLORIMETRY_ANSWER;

#define RKG_DISP_COLORIMETRY_FLAG_BT2020YCC 0x00000001u   // DXGK_STANDARD_COLORIMETRY_FLAGS.BT2020YCC
#define RKG_DISP_COLORIMETRY_FLAG_BT2020RGB 0x00000002u   // 同上 .BT2020RGB
#define RKG_DISP_COLORIMETRY_FLAG_ST2084    0x00000004u   // 同上 .ST2084

// 判定结果。每个值对应驱动侧的一个 NTSTATUS 与一行日志原因；两个成功值都要把应答整份写出。
typedef enum _RKG_DISP_COLORIMETRY_RESULT {
    RKG_DISP_COLORIMETRY_NO_CONTEXT = 0,  // 显示上下文没建起来（Disp 为空或 GpuDisplay 0 或入参结构为空）
    RKG_DISP_COLORIMETRY_BAD_INPUT,       // 完成一次应答所需的结构为空（DDI 层的长度核对在驱动里）
    RKG_DISP_COLORIMETRY_SMALL_OUT,       // 应答结构为空
    RKG_DISP_COLORIMETRY_BAD_TARGET,      // 目标号不在 0..TargetCount-1
    RKG_DISP_COLORIMETRY_NO_EDID,         // 缓存为空，或写缓存时那一次校验与解析没有成功（EdidInfoValid 为 0）
    RKG_DISP_COLORIMETRY_NOTHING,         // 有字节但没有可报的覆盖：应答整份 0、按成功返回
    RKG_DISP_COLORIMETRY_FILLED,          // 应答已填
} RKG_DISP_COLORIMETRY_RESULT;

// 线路位深的计算入口，签名与 dispout.h 的 RkgDispCalcWireFormat 相同（建模式表用的就是它）。做成入参是为了
// 本模块不直接链 dispout_calc.c：主机自测的 edid_test 只链本文件。驱动传 RkgDispVidpnWireFormat（RkgDispCalcWireFormat
// 再去掉锁相环算不出参数的位深，与目标模式集同一份），hosttest_disp 传 RkgDispCalcWireFormat。
typedef uint32_t (RKG_DISP_EDID_WIRE_FORMAT_FN)(
    uint32_t        DeepColor,
    uint32_t        WireFormat,
    uint32_t        Port,
    const RKG_DISP_EDID_INFO *Info,
    uint32_t        PixelKhz,
    uint32_t        Vic,
    uint32_t        SetTimings);

// 带上下文的整条模式线路位深计算入口：目标 2（DP）需要把链路通道数、速率与对端 VSC 能力随上下文传给
// RkgDispCalcDpWireFormat，并按目标 2 的时序判据过滤隔行与不可点亮模式。WireFormatModeFn 非空时优先于
// WireFormatFn 使用，零初始化的既有调用方不受影响。
typedef uint32_t (RKG_DISP_EDID_WIRE_FORMAT_MODE_FN)(
    const void               *Ctx,
    const RKG_DISP_EDID_INFO *Info,
    const RKG_DISP_EDID_MODE *Mode);

// 一次类型 19 查询的输入。显示上下文一栏由驱动持锁拷出后在锁外填；EDID 一栏是目标缓存写入时解析一次存下的能力与
// 模式列表（Tgt[].EdidInfo、Tgt[].EdidModes），原样传入，本判定不再解析字节。
typedef struct _RKG_DISP_COLORIMETRY_QUERY {
    uint32_t        ContextValid;     // 1 = 显示上下文在（Disp 非空且 GpuDisplay 非 0）
    uint32_t        Target;           // 目标号
    uint32_t        TargetCount;      // 显示上下文上报的目标个数（驱动传 RKG_DISP_TGT_COUNT）
    uint32_t        DeepColor;        // 开关 DeepColor 的原值
    uint32_t        WireFormat;       // 开关 WireFormat 的原值
    uint32_t        SetTimings;       // 开关 SetTimings：建模式表同一个入口读进的缓存值
    uint32_t        PixelKhz;         // 当前生效模式的像素时钟：原样传入，本判定不看（位深按并集，不取当前模式）
    uint32_t        Vic;              // 当前生效模式的 CTA VIC：同上
    uint32_t        EdidInfoValid;    // Tgt[].EdidInfoValid：缓存里的 EDID 校验与解析都成功时为 1
    const RKG_DISP_EDID_INFO *Info;   // Tgt[].EdidInfo：写缓存时解析一次的能力（含基本块的色度坐标）
    const RKG_DISP_EDID_MODE *Modes;  // Tgt[].EdidModes：同一次解析收下的模式（与模式表同一组上限）
    uint32_t        ModeCount;        // Tgt[].EdidModeCount（不超过 RKG_DISP_EDID_MAX_MODES）
    RKG_DISP_EDID_WIRE_FORMAT_FN      *WireFormatFn;     // 线路位深入口，见上面 RKG_DISP_EDID_WIRE_FORMAT_FN 的说明
    uint32_t                          *SampledModes;     // 出参：位深并集取样的模式数；可空（空时不回传）。驱动侧日志用
    RKG_DISP_EDID_WIRE_FORMAT_MODE_FN *WireFormatModeFn; // 可选：非空时优先于 WireFormatFn，供目标 2（DP）带链路快照用
    const void                        *WireFormatCtx;    // 原样传给 WireFormatModeFn 的调用方上下文
} RKG_DISP_COLORIMETRY_QUERY;

// 类型 19 的判定与应答（纯函数）。Q 与 Out 由调用方保证非空；Out 只在返回 FILLED / NOTHING 时写出 52 字节。
// FormatBitDepths 是显示器对每种线路编码支持的位深（SDK d3dkmdt.h 的 D3DKMDT_WIRE_FORMAT_AND_PREFERENCE 在
// 目标模式结构里的注释），系统只在显示器登记时查一次、换模式后没有重查的通知手段，所以按全部可报模式的并集报：
// 模式取写缓存时那一次解析收下的列表（生成模式表同一个纯函数 RkgDispEdidParseEx 与同一组上限），每条模式按它自己的
// 像素时钟与 VIC 过一遍 WireFormatFn，四组位深逐位或起来；并集为 0 时按 8 位 RGB 报。取样的模式数经 Q->SampledModes 回传（非空时）。日志与单测的期望值见 docs/display/hdr/hdr10-signaling/
// design.md 的"类型 19 的应答"。
RKG_DISP_COLORIMETRY_RESULT
RkgDispEdidColorimetryQuery(
    const RKG_DISP_COLORIMETRY_QUERY *Q,
    RKG_DISP_COLORIMETRY_ANSWER      *Out);

// 校验 EDID 合法性（头、块数、逐块校验和）。OutBlocks 可空，成功时回传总块数。
RKG_DISP_EDID_STATUS
RkgDispEdidValidate(
    const uint8_t *Edid,
    uint32_t       Len,
    uint32_t      *OutBlocks);

// 单块校验：块内 128 字节和按 256 取模为 0；Index 为 0 时另核基础块头 8 字节。
// 返回 1 = 通过，0 = 不通过（含空指针）。DDC 每读完一块就调它，坏了只重读这一块，不必等整份读完。
int
RkgDispEdidBlockOk(
    const uint8_t *Block,
    uint32_t       Index);

// 缓存放不下块 0 声明的扩展块数时，把块 0 的扩展块数字节置为实际读到的块数，并按差值补块 0 的校验和字节；
// 写完后缓存仍自洽（块 0 的校验和为 0，后续块不受影响）。DDC 读缓存与目标 2 的接上处置共用。调用方保证 Blocks >= 1。
static __inline void
RkgDispEdidClampExtCount(
    uint8_t  *Edid,
    uint32_t  Blocks)
{
    uint8_t Old = Edid[126];
    uint8_t New = (uint8_t)(Blocks - 1u);

    Edid[126] = New;
    Edid[RKG_DISP_EDID_BLOCK_SIZE - 1] = (uint8_t)(Edid[RKG_DISP_EDID_BLOCK_SIZE - 1] + Old - New);
}

// 带上限的解析：先扫一遍所有 CTA 块的数据块填能力字段与链路上限，再按上限收模式。
// 时钟上限 = UseLinkMax ? min(Lim->MaxClockKhz, Info->LinkMaxKhz) : Lim->MaxClockKhz；
// 有效宽或高超过 Lim->MaxHActive / MaxVActive 的模式丢弃。
// Lim 为空返回 RKG_DISP_EDID_BAD_PARAM。模式最多写出 MaxModes 个，实际个数回传 OutCount；Info/Modes 可为 NULL 以跳过；
// 校验失败时 OutCount = 0、Info 全 0。
RKG_DISP_EDID_STATUS
RkgDispEdidParseEx(
    const uint8_t             *Edid,
    uint32_t                   Len,
    const RKG_DISP_EDID_LIMITS *Lim,
    RKG_DISP_EDID_INFO         *Info,
    RKG_DISP_EDID_MODE         *Modes,
    uint32_t                   MaxModes,
    uint32_t                  *OutCount);

// 查表：VIC → 时间参数（逐行 VIC；含 594 MHz 的六档，超不超上限由调用方按 LIM 判）。
// 命中回传 1 并填充 Out，否则 0。
int
RkgDispEdidModeFromVic(
    uint32_t            Vic,
    RKG_DISP_EDID_MODE *Out);

// 5:5:5 厂商 ID → 三字母字符串（本机对厂商 ID 合法性不做校验）。
void
RkgDispEdidManufacturerString(
    uint16_t  ManufacturerId,
    char      Out[4]);

// 结果码 → 固定英文名（日志用，不分配内存）。
const char *
RkgDispEdidStatusName(
    RKG_DISP_EDID_STATUS Status);
