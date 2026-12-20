// dispout_edid.c：EDID 解析——整块校验、DTD 与 CEA 短模式。
// 文档：DSP-MON-EDID
// SPDX-License-Identifier: MIT AND BSD-2-Clause-Patent
// Copyright (c) 2026 Meari
// Copyright (c) 2025, Mario Bălănică <mariobalanica02@gmail.com>
// 取自 EDK2-rockchip 的部分按 BSD-2-Clause-Patent 发布，上面的 EDK2 权利人行照原文件保留；
//   本项目写的其余部分按 MIT 发布。两份许可正文见仓库根目录的 LICENSES/。
//
// 本文件是纯函数：不含寄存器访问、日志、注册表与锁，内核与主机单测编同一份。
//
// 移植说明（保留原版权）：
//   * DTD → DRM 风格时间参数的字段拆解与合法性判断移自 EDK2-rockchip
//     Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/Edid.c:343-407
//     （EdidDetailedTimingToDisplayMode：拒时钟 0 / 隔行 / 立体声；字段掩码一致）。隔行的接收改按 Linux
//     drm_mode_do_interlace_quirk 的 CEA 隔行表换算成整帧值（EDK2 拒收隔行）。
//   * SVD → VIC / native 位解码移自同文件 :191-215（CeaSvdToVic / CeaSvdIsNative），
//     数据块扫描框架对照同文件 :217-260（EdidGetFeaturesCea）。
//   * VIC 1/4/16/90/95/100 数值移自同目录 DisplayModes.c:18-30/:73-86/:227-240/
//     :269-282/:325-338/:353-366（DISPLAY_MODE 表，数值逐项一致）。
//   * 原版权：Copyright (c) 2025, Mario Bălănică <mariobalanica02@gmail.com>，
//     SPDX-License-Identifier: BSD-2-Clause-Patent。
//   * 其余 VIC（2/3/12-19/27-64/65-89/93-100/103-105）数值依据 CTA-861 标准，
//     逐条对照 Linux 内核 drm_edid.c edid_cea_modes_1。
//   * 96/97/101/102/106/107（4K50/60）六档的时序逐条对照 Linux 主线 drm_edid.c 的 edid_cea_modes_1。
//
// 过滤策略（上限由调用方传）：按 RKG_DISP_EDID_LIMITS 的时钟与宽高上限过滤；立体声/时钟 0 的 DTD 丢弃，
// 隔行 DTD 按 CEA 隔行表换算成整帧值后收下；隔行的像素重复宽（1440、2880）不输出；
// SVD 查表失败或查到的模式超上限也跳过。CTA 数据块只走一遍：先记下 HDMI VSDB、HDMI 论坛块、4:2:0 两块与各块的
// SVD，算出链路上限，再按上限收模式。
#include "dispout_edid.h"

// ---------------------------------------------------------------------------
// CTA-861 VIC → 时间参数表（逐行模式，VIC 升序；时钟上限由调用方过滤）
// ---------------------------------------------------------------------------
typedef struct _RKG_DISP_EDID_VIC_ENTRY {
    uint16_t Vic;
    uint32_t ClockKhz;
    uint16_t HDisplay;
    uint16_t HSyncStart;
    uint16_t HSyncEnd;
    uint16_t HTotal;
    uint16_t VDisplay;
    uint16_t VSyncStart;
    uint16_t VSyncEnd;
    uint16_t VTotal;
    uint8_t  HSyncPositive;
    uint8_t  VSyncPositive;
    uint8_t  Interlaced;           // 1 = 隔行；纵向四值是整帧值（CTA 表直接给出整帧值，不翻倍）
} RKG_DISP_EDID_VIC_ENTRY;

// 数值逐档取自 Linux edid_cea_modes_1 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c]，含 VIC 91、92
// （2560x1080@100/120，371.25 与 495 MHz）与 108～116（48 Hz 各档，4K48 与 4096x2160@48 是 594 MHz）。
// 隔行的九项（5、10、11、20、25、26、39、40、46）取自同一张表里带 DRM_MODE_FLAG_INTERLACE、不带 DRM_MODE_FLAG_DBLCLK
// 的各档：纵向四值直接取 CTA 表的整帧值，不翻倍；每行最后一个 1 表示隔行，0 表示逐行。
// VIC 10/11（2880x480i）与 25/26（2880x576i）是 2880 宽的像素重复格式（逻辑宽 1440），列出它们是为了让
// RkgDispEdidModeWithinLimits 的像素重复过滤有一处可核对的输入，实际不会进模式表。
// 带 DRM_MODE_FLAG_DBLCLK 的隔行 VIC（6/7/21/22/44/45/50/51/54/55/58/59）不收录：720(1440) 宽的像素重复格式，
// 本结构没有重复标记，与下面 VIC 8/9/23/24 同一条理由。
// 表中不收录：字符率高于 600 MHz 的 VIC 117 起各档（4K100/120 等，HDMI 2.1 FRL 不实施）与 5120x2160 档
// （121 起，宽度超过视频端口上限）。
// 能不能报给系统由调用方传的时钟上限与宽高上限判。
// 另外不收 VIC 8/9/23/24：720(1440)x240/288p 的逻辑时钟 13.5 MHz，HDMI 上必须像素重复
// （Linux 以 DBLCLK 标记），本结构没有重复标记，原样输出会给出低于 TMDS 下限 25 MHz 的模式。
// clang-format off
static const RKG_DISP_EDID_VIC_ENTRY g_RkgDispEdidVicTable[] = {
    {   1,  25175,  640,  656,  752,  800,  480,  490,  492,  525, 0, 0, 0 }, // 640x480@60
    {   2,  27000,  720,  736,  798,  858,  480,  489,  495,  525, 0, 0, 0 }, // 720x480@60 4:3
    {   3,  27000,  720,  736,  798,  858,  480,  489,  495,  525, 0, 0, 0 }, // 720x480@60 16:9（与 VIC2 同时序）
    {   4,  74250, 1280, 1390, 1430, 1650,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@60
    {   5,  74250, 1920, 2008, 2052, 2200, 1080, 1084, 1094, 1125, 1, 1, 1 }, // 1920x1080i@60
    {  10,  54000, 2880, 2956, 3204, 3432,  480,  488,  494,  525, 0, 0, 1 }, // 2880x480i@60 4:3（像素重复）
    {  11,  54000, 2880, 2956, 3204, 3432,  480,  488,  494,  525, 0, 0, 1 }, // 2880x480i@60 16:9（像素重复）
    {  12,  54000, 2880, 2956, 3204, 3432,  240,  244,  247,  262, 0, 0, 0 }, // 2880x240@60
    {  13,  54000, 2880, 2956, 3204, 3432,  240,  244,  247,  262, 0, 0, 0 }, // 2880x240@60 16:9
    {  14,  54000, 1440, 1472, 1596, 1716,  480,  489,  495,  525, 0, 0, 0 }, // 1440x480@60
    {  15,  54000, 1440, 1472, 1596, 1716,  480,  489,  495,  525, 0, 0, 0 }, // 1440x480@60 16:9
    {  16, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@60
    {  17,  27000,  720,  732,  796,  864,  576,  581,  586,  625, 0, 0, 0 }, // 720x576@50
    {  18,  27000,  720,  732,  796,  864,  576,  581,  586,  625, 0, 0, 0 }, // 720x576@50 16:9
    {  19,  74250, 1280, 1720, 1760, 1980,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@50
    {  20,  74250, 1920, 2448, 2492, 2640, 1080, 1084, 1094, 1125, 1, 1, 1 }, // 1920x1080i@50
    {  25,  54000, 2880, 2928, 3180, 3456,  576,  580,  586,  625, 0, 0, 1 }, // 2880x576i@50 4:3（像素重复）
    {  26,  54000, 2880, 2928, 3180, 3456,  576,  580,  586,  625, 0, 0, 1 }, // 2880x576i@50 16:9（像素重复）
    {  27,  54000, 2880, 2928, 3180, 3456,  288,  290,  293,  312, 0, 0, 0 }, // 2880x288@50
    {  28,  54000, 2880, 2928, 3180, 3456,  288,  290,  293,  312, 0, 0, 0 }, // 2880x288@50 16:9
    {  29,  54000, 1440, 1464, 1592, 1728,  576,  581,  586,  625, 0, 0, 0 }, // 1440x576@50
    {  30,  54000, 1440, 1464, 1592, 1728,  576,  581,  586,  625, 0, 0, 0 }, // 1440x576@50 16:9
    {  31, 148500, 1920, 2448, 2492, 2640, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@50
    {  32,  74250, 1920, 2558, 2602, 2750, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@24
    {  33,  74250, 1920, 2448, 2492, 2640, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@25
    {  34,  74250, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@30
    {  35, 108000, 2880, 2944, 3192, 3432,  480,  489,  495,  525, 0, 0, 0 }, // 2880x480@60
    {  36, 108000, 2880, 2944, 3192, 3432,  480,  489,  495,  525, 0, 0, 0 }, // 2880x480@60 16:9
    {  37, 108000, 2880, 2928, 3184, 3456,  576,  581,  586,  625, 0, 0, 0 }, // 2880x576@50
    {  38, 108000, 2880, 2928, 3184, 3456,  576,  581,  586,  625, 0, 0, 0 }, // 2880x576@50 16:9
    {  39,  72000, 1920, 1952, 2120, 2304, 1080, 1126, 1136, 1250, 1, 0, 1 }, // 1920x1080i@50（72 MHz，V 负极性）
    {  40, 148500, 1920, 2448, 2492, 2640, 1080, 1084, 1094, 1125, 1, 1, 1 }, // 1920x1080i@100
    {  41, 148500, 1280, 1720, 1760, 1980,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@100
    {  42,  54000,  720,  732,  796,  864,  576,  581,  586,  625, 0, 0, 0 }, // 720x576@100
    {  43,  54000,  720,  732,  796,  864,  576,  581,  586,  625, 0, 0, 0 }, // 720x576@100 16:9
    {  46, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1094, 1125, 1, 1, 1 }, // 1920x1080i@120
    {  47, 148500, 1280, 1390, 1430, 1650,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@120
    {  48,  54000,  720,  736,  798,  858,  480,  489,  495,  525, 0, 0, 0 }, // 720x480@120
    {  49,  54000,  720,  736,  798,  858,  480,  489,  495,  525, 0, 0, 0 }, // 720x480@120 16:9
    {  52, 108000,  720,  732,  796,  864,  576,  581,  586,  625, 0, 0, 0 }, // 720x576@200
    {  53, 108000,  720,  732,  796,  864,  576,  581,  586,  625, 0, 0, 0 }, // 720x576@200 16:9
    {  56, 108000,  720,  736,  798,  858,  480,  489,  495,  525, 0, 0, 0 }, // 720x480@240
    {  57, 108000,  720,  736,  798,  858,  480,  489,  495,  525, 0, 0, 0 }, // 720x480@240 16:9
    {  60,  59400, 1280, 3040, 3080, 3300,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@24
    {  61,  74250, 1280, 3700, 3740, 3960,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@25
    {  62,  74250, 1280, 3040, 3080, 3300,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@30
    {  63, 297000, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@120
    {  64, 297000, 1920, 2448, 2492, 2640, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@100
    {  65,  59400, 1280, 3040, 3080, 3300,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@24 64:27
    {  66,  74250, 1280, 3700, 3740, 3960,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@25 64:27
    {  67,  74250, 1280, 3040, 3080, 3300,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@30 64:27
    {  68,  74250, 1280, 1720, 1760, 1980,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@50 64:27
    {  69,  74250, 1280, 1390, 1430, 1650,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@60 64:27
    {  70, 148500, 1280, 1720, 1760, 1980,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@100 64:27
    {  71, 148500, 1280, 1390, 1430, 1650,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@120 64:27
    {  72,  74250, 1920, 2558, 2602, 2750, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@24 64:27
    {  73,  74250, 1920, 2448, 2492, 2640, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@25 64:27
    {  74,  74250, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@30 64:27
    {  75, 148500, 1920, 2448, 2492, 2640, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@50 64:27
    {  76, 148500, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@60 64:27
    {  77, 297000, 1920, 2448, 2492, 2640, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@100 64:27
    {  78, 297000, 1920, 2008, 2052, 2200, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@120 64:27
    {  79,  59400, 1680, 3040, 3080, 3300,  720,  725,  730,  750, 1, 1, 0 }, // 1680x720@24 64:27
    {  80,  59400, 1680, 2908, 2948, 3168,  720,  725,  730,  750, 1, 1, 0 }, // 1680x720@25 64:27
    {  81,  59400, 1680, 2380, 2420, 2640,  720,  725,  730,  750, 1, 1, 0 }, // 1680x720@30 64:27
    {  82,  82500, 1680, 1940, 1980, 2200,  720,  725,  730,  750, 1, 1, 0 }, // 1680x720@50 64:27
    {  83,  99000, 1680, 1940, 1980, 2200,  720,  725,  730,  750, 1, 1, 0 }, // 1680x720@60 64:27
    {  84, 165000, 1680, 1740, 1780, 2000,  720,  725,  730,  825, 1, 1, 0 }, // 1680x720@100 64:27
    {  85, 198000, 1680, 1740, 1780, 2000,  720,  725,  730,  825, 1, 1, 0 }, // 1680x720@120 64:27
    {  86,  99000, 2560, 3558, 3602, 3750, 1080, 1084, 1089, 1100, 1, 1, 0 }, // 2560x1080@24 64:27
    {  87,  90000, 2560, 3008, 3052, 3200, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 2560x1080@25 64:27
    {  88, 118800, 2560, 3328, 3372, 3520, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 2560x1080@30 64:27
    {  89, 185625, 2560, 3108, 3152, 3300, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 2560x1080@50 64:27
    {  90, 198000, 2560, 2808, 2852, 3000, 1080, 1084, 1089, 1100, 1, 1, 0 }, // 2560x1080@60 64:27
    {  91, 371250, 2560, 2778, 2822, 2970, 1080, 1084, 1089, 1250, 1, 1, 0 }, // 2560x1080@100 64:27
    {  92, 495000, 2560, 3108, 3152, 3300, 1080, 1084, 1089, 1250, 1, 1, 0 }, // 2560x1080@120 64:27
    {  93, 297000, 3840, 5116, 5204, 5500, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@24
    {  94, 297000, 3840, 4896, 4984, 5280, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@25
    {  95, 297000, 3840, 4016, 4104, 4400, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@30
    {  96, 594000, 3840, 4896, 4984, 5280, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@50（4K50）
    {  97, 594000, 3840, 4016, 4104, 4400, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@60（4K60）
    {  98, 297000, 4096, 5116, 5204, 5500, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 4096x2160@24
    {  99, 297000, 4096, 5064, 5152, 5280, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 4096x2160@25
    { 100, 297000, 4096, 4184, 4272, 4400, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 4096x2160@30
    { 101, 594000, 4096, 5064, 5152, 5280, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 4096x2160@50
    { 102, 594000, 4096, 4184, 4272, 4400, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 4096x2160@60
    // VIC 103-105 = VIC 93-95 的 64:27 版，时序相同
    { 103, 297000, 3840, 5116, 5204, 5500, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@24 64:27
    { 104, 297000, 3840, 4896, 4984, 5280, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@25 64:27
    { 105, 297000, 3840, 4016, 4104, 4400, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@30 64:27
    // VIC 106/107 = VIC 96/97 的 64:27 版，时序相同
    { 106, 594000, 3840, 4896, 4984, 5280, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@50 64:27
    { 107, 594000, 3840, 4016, 4104, 4400, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@60 64:27
    { 108,  90000, 1280, 2240, 2280, 2500,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@48
    { 109,  90000, 1280, 2240, 2280, 2500,  720,  725,  730,  750, 1, 1, 0 }, // 1280x720@48 64:27
    { 110,  99000, 1680, 2490, 2530, 2750,  720,  725,  730,  750, 1, 1, 0 }, // 1680x720@48 64:27
    { 111, 148500, 1920, 2558, 2602, 2750, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@48
    { 112, 148500, 1920, 2558, 2602, 2750, 1080, 1084, 1089, 1125, 1, 1, 0 }, // 1920x1080@48 64:27
    { 113, 198000, 2560, 3558, 3602, 3750, 1080, 1084, 1089, 1100, 1, 1, 0 }, // 2560x1080@48 64:27
    { 114, 594000, 3840, 5116, 5204, 5500, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@48
    { 115, 594000, 4096, 5116, 5204, 5500, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 4096x2160@48
    { 116, 594000, 3840, 5116, 5204, 5500, 2160, 2168, 2178, 2250, 1, 1, 0 }, // 3840x2160@48 64:27
};
// clang-format on

#define RKG_DISP_EDID_VIC_TABLE_COUNT \
    (sizeof (g_RkgDispEdidVicTable) / sizeof (g_RkgDispEdidVicTable[0]))

// ---------------------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------------------

#define RKG_DISP_EDID_CEA_TAG  0x02

// CTA 数据块的标签与扩展标签（识别口径照 EDK2-rockchip Edid.c:56-67 的宏）。
#define RKG_DISP_EDID_BLOCK_VENDOR  3      // 厂商特定数据块（VSDB）：字节 1～3 是 IEEE OUI
#define RKG_DISP_EDID_BLOCK_EXT     7      // 扩展数据块：字节 1 是扩展标签
#define RKG_DISP_EDID_EXT_VCDB      0x00   // 视频能力数据块（含 QS/QY 标志）
#define RKG_DISP_EDID_EXT_COLORIMETRY 0x05 // 色度数据块：字节 1 声明 xvYCC 与 BT.2020
#define RKG_DISP_EDID_EXT_HDR_STATIC  0x06 // HDR 静态元数据块：字节 1 声明传递特性
#define RKG_DISP_EDID_EXT_Y420VDB   0x0E   // YCbCr 4:2:0 兼容视频数据块（只支持 4:2:0 的 VIC）
#define RKG_DISP_EDID_EXT_Y420CMDB  0x0F   // YCbCr 4:2:0 能力图数据块（按 SVD 下标标出也能 4:2:0 的模式）
#define RKG_DISP_EDID_EXT_HF_SCDB   0x79   // HDMI 论坛 sink 能力块（与 OUI 字节 D8 5D C4 的 HF-VSDB 同内容）
#define RKG_DISP_EDID_CMDB_BYTES    8      // 能力图最多 8 字节：位图能寻址前 64 个 SVD（Linux 同样夹到 8 字节）

// 收模式的上限：由公开入口的 RKG_DISP_EDID_LIMITS 换进来，链路上限已经取过小者。
typedef struct _RKG_DISP_EDID_FILTER {
    uint32_t MaxClockKhz;
    uint16_t MaxHActive;
    uint16_t MaxVActive;
    // 只支持 4:2:0 的模式的像素时钟上限：min(MaxClockKhz, 链路上限 × 2)。4:2:0 的字符率是像素时钟的一半
    // （8 位），所以 594 MHz 的 4K60 在 300 MHz 的链路上也能传。0 = 不收这类模式。
    uint32_t Y420ClockKhz;
    uint8_t  Y420VdbVic[RKG_DISP_EDID_VIC_MAP_BYTES];
    // Y420CMDB：也能 4:2:0 的 VIC。RGB 上限挡掉时按 Y420ClockKhz 再判一次（drm_hdmi_connector_mode_valid 对
    // drm_mode_is_420_also 的模式同样先按 RGB、不行再按 4:2:0 判）。
    uint8_t  Y420CmdbVic[RKG_DISP_EDID_VIC_MAP_BYTES];
} RKG_DISP_EDID_FILTER;

// CTA 数据块只走一遍（能力扫描 RkgDispEdidScanCtaCaps），走的时候把两类模式来源按出现的先后记进 Svd[]：
// 视频数据块的 SVD 原字节，与 Y420VDB 列出的 SVD 原字节（Y420Only 里对应位置 1）。收模式那一步只读这份记录与块内
// DTD，不再走数据块头；Linux 的 drm_edid.c 同样只用一个迭代器（cea_db_iter）走 CTA 数据块
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4996-5002、5196-5199]。
// Y420CMDB 的位图按视频数据块里 SVD 的顺序排、要按 VIC 索引，扫完所有块后按 Svd[] 里视频数据块的那些项翻译。
// 容量按最坏情形取：一个 CTA 块的数据块区是 [4, d)，d ≤ 127，至多 123 个字节，每个字节至多是一个 SVD；
// 7 个扩展块共 861 项，所以记录不会被截断。
#define RKG_DISP_EDID_CTA_DB_BYTES  (RKG_DISP_EDID_BLOCK_SIZE - 5)
#define RKG_DISP_EDID_SVD_MAX       ((RKG_DISP_EDID_MAX_BLOCKS - 1) * RKG_DISP_EDID_CTA_DB_BYTES)
typedef struct _RKG_DISP_EDID_CAPSCAN {
    uint8_t  Svd[RKG_DISP_EDID_SVD_MAX];                   // SVD 原字节，按在 EDID 里出现的先后
    uint8_t  Y420Only[(RKG_DISP_EDID_SVD_MAX + 7) / 8];     // 位 i = Svd[i] 出自 Y420VDB（只支持 4:2:0）
    uint16_t SvdCount;
    uint16_t BlockEnd[RKG_DISP_EDID_MAX_BLOCKS];           // 第 b 块扫完时的 SvdCount：第 b 块的项是 [BlockEnd[b-1], BlockEnd[b])
    uint8_t  CmdbMap[RKG_DISP_EDID_CMDB_BYTES];
    uint32_t CmdbLen;            // 收到的位图字节数；0 且 CmdbSeen = 1 表示"所有 SVD 都支持 4:2:0"
    uint8_t  CmdbSeen;
    uint8_t  S3dVideoSeen;       // 已取到第一条带 HDMI_Video_Present 的 HDMI VSDB
} RKG_DISP_EDID_CAPSCAN;

// 记一项 SVD。容量按最坏情形定（见上），越界只可能来自调用错误，这时丢弃该项。
static void
RkgDispEdidScanAddSvd (
    RKG_DISP_EDID_CAPSCAN *Scan,
    uint8_t                Svd,
    int                    Y420Only
    )
{
    uint32_t Slot = Scan->SvdCount;

    if (Slot >= RKG_DISP_EDID_SVD_MAX) {
        return;
    }

    Scan->Svd[Slot] = Svd;
    if (Y420Only != 0) {
        Scan->Y420Only[Slot >> 3] |= (uint8_t)(1u << (Slot & 7u));
    }

    Scan->SvdCount = (uint16_t)(Slot + 1);
}

static int
RkgDispEdidScanIsY420Only (
    const RKG_DISP_EDID_CAPSCAN *Scan,
    uint32_t                     Slot
    )
{
    return (Scan->Y420Only[Slot >> 3] & (uint8_t)(1u << (Slot & 7u))) != 0;
}

// HDMI VSDB 的 2D_VIC_order 与 3D_MASK 只数视频数据块里的 SVD：多个视频数据块按出现次序接着编号，
// 换不出 VIC 的字节也占一格；Y420VDB 的项不进这个序号。Slot 是 Scan->Svd 的下标。
static uint32_t
RkgDispEdidScanVideoIndex (
    const RKG_DISP_EDID_CAPSCAN *Scan,
    uint32_t                     Slot
    )
{
    uint32_t Index;
    uint32_t VideoIndex = 0;

    if (RkgDispEdidScanIsY420Only (Scan, Slot) != 0) {
        return RKG_S3D_SVD_NONE;
    }

    for (Index = 0; Index < Slot; Index++) {
        if (RkgDispEdidScanIsY420Only (Scan, Index) == 0) {
            VideoIndex++;
        }
    }

    return VideoIndex;
}

// 按 VIC 索引的位图（位号 = VIC）。VIC 0 不是合法 VIC，读写都跳过。
static int
RkgDispEdidVicMapGet (
    const uint8_t *Map,
    uint32_t       Vic
    )
{
    if ((Vic == 0) || (Vic >= 128)) {
        return 0;
    }

    return (Map[Vic >> 3] & (uint8_t)(1u << (Vic & 7u))) != 0;
}

static void
RkgDispEdidVicMapSet (
    uint8_t  *Map,
    uint32_t  Vic
    )
{
    if ((Vic == 0) || (Vic >= 128)) {
        return;
    }

    Map[Vic >> 3] |= (uint8_t)(1u << (Vic & 7u));
}

// 追加一个字符。Pos 是不含 NUL 的需要长度：缓冲不足时它继续增加，调用收尾处据此截断，
// 写入动作本身不会越界。
static void
RkgDispEdidAppendChar (
    char     *Out,
    uint32_t  OutChars,
    uint64_t *Pos,
    char      Ch
    )
{
    if ((Out != 0) && ((*Pos + 1u) < (uint64_t)OutChars)) {
        Out[(uint32_t)*Pos] = Ch;
    }

    (*Pos)++;
}

// 追加一个无符号整数的十进制写法（无前导 0；0 写成一个 0）。
static void
RkgDispEdidAppendU64 (
    char     *Out,
    uint32_t  OutChars,
    uint64_t *Pos,
    uint64_t  Value
    )
{
    char     Digits[20];
    uint32_t Count = 0;

    do {
        Digits[Count++] = (char)('0' + (Value % 10u));
        Value /= 10u;
    } while (Value != 0);

    while (Count != 0) {
        Count--;
        RkgDispEdidAppendChar (Out, OutChars, Pos, Digits[Count]);
    }
}

// 隔行的像素重复格式：逻辑宽 1440 或 2880，HDMI 上每个像素重复一次（CTA 表的 VIC 10/11、25/26 与 DTD 的同类项）。
// 本结构没有重复标记，输出原样会让 VOP2 按 2880 个像素取数，所以不输出。逐行模式不受影响。
static int
RkgDispEdidModeIsIlaceRepeat (
    const RKG_DISP_EDID_MODE   *M
    )
{
    return (M->Interlaced != 0) && ((M->HDisplay == 1440) || (M->HDisplay == 2880));
}

// 时间参数是否落在上限内。VIC 表里的 4K50/60 与 4096 宽的模式就是靠它被旧入口挡在外面的
// （旧入口传 297000，新入口传调用方的开关与这台显示器的链路上限取小者）。
// 只支持 4:2:0 的模式（Y420VDB 列出的 VIC）另有一个像素时钟上限：链路按 4:2:0 的字符率（像素时钟的一半，
// 8 位）算，所以 594 MHz 的 4K60 也能落在 300 MHz 的链路上。Y420ClockKhz 为 0（旧入口或开关为 0）时不收。
// 也能 4:2:0 的模式（Y420CMDB 声明的 VIC）先按 RGB 判，RGB 超出时再按同一个 4:2:0 上限判。
// 隔行模式的像素时钟就是一场的像素时钟，不翻倍；纵向存整帧值，按端口上限判。
static int
RkgDispEdidModeWithinLimits (
    const RKG_DISP_EDID_MODE   *M,
    const RKG_DISP_EDID_FILTER *F
    )
{
    int SizeOk = (M->ClockKhz != 0) && (RkgDispEdidModeIsIlaceRepeat (M) == 0) &&
                 ((uint32_t)M->HDisplay <= (uint32_t)F->MaxHActive) &&
                 ((uint32_t)M->VDisplay <= (uint32_t)F->MaxVActive);
    int Y420Ok = SizeOk && (F->Y420ClockKhz != 0) && (M->ClockKhz <= F->Y420ClockKhz);

    if ((M->Vic != 0) && (RkgDispEdidVicMapGet (F->Y420VdbVic, M->Vic) != 0)) {
        return Y420Ok;                  // 只支持 4:2:0
    }
    if (SizeOk && (M->ClockKhz <= F->MaxClockKhz)) {
        return 1;                       // RGB 放得下
    }
    // 也能 4:2:0 的模式：RGB 超出时按 4:2:0 的字符率放行 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/display/
    // drm_hdmi_state_helper.c:941-965]
    return (M->Vic != 0) && (RkgDispEdidVicMapGet (F->Y420CmdbVic, M->Vic) != 0) && Y420Ok;
}

// 数据块头字节 1～3 是否是指定的 IEEE OUI（EDK2 Edid.c:98 按小端三字节比）。
static int
RkgDispEdidOuiIs (
    const uint8_t *Blk,
    uint8_t        B0,
    uint8_t        B1,
    uint8_t        B2
    )
{
    return (Blk[1] == B0) && (Blk[2] == B1) && (Blk[3] == B2);
}

static uint16_t
RkgDispEdidReadLe16 (
    const uint8_t *P
    )
{
    return (uint16_t)((uint16_t)P[0] | ((uint16_t)P[1] << 8));
}

// 描述符区：字节 0/1 全 0 视为描述符（否则是 18 字节 DTD）。
static int
RkgDispEdidIsDisplayDescriptor (
    const uint8_t *D
    )
{
    return (D[0] == 0) && (D[1] == 0);
}

// SVD → VIC：1-64 或 129-192 取低 7 位；其余原样（供查表判定）。
// 与 EDK2 Edid.c:191-202 CeaSvdToVic 一致。
static uint8_t
RkgDispEdidSvdToVic (
    uint8_t Svd
    )
{
    if (((Svd >= 1) && (Svd <= 64)) || ((Svd >= 129) && (Svd <= 192))) {
        return (uint8_t)(Svd & 0x7F);
    }

    return Svd;
}

// SVD native 位：仅 129-192 段有效。与 EDK2 Edid.c:204-215 CeaSvdIsNative 一致。
static int
RkgDispEdidSvdIsNative (
    uint8_t Svd
    )
{
    if ((Svd >= 129) && (Svd <= 192)) {
        return (Svd & 0x80) != 0;
    }

    return 0;
}

// 隔行 DTD 的换算：照 Linux drm_mode_do_interlace_quirk [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:3483-3514]。
// EDID 对隔行的编码有两种口径：一部分 HDTV 的详细时序按时场高编码（1080i60 的场高 540），其余按整帧高编码。
// 有效宽高等于 CEA 隔行表某项（宽，高的一半）时纵向四值乘 2、总行数再或 1，否则纵向值不变；两种情形都记隔行。
static void
RkgDispEdidModeInterlaceQuirk (
    RKG_DISP_EDID_MODE        *M
    )
{
    static const uint16_t CeaIlaced[][2] = {
        { 1920, 1080 }, { 720, 480 }, { 1440, 480 }, { 2880, 480 },
        { 720, 576 }, { 1440, 576 }, { 2880, 576 },
    };
    uint32_t Index;

    for (Index = 0; Index < (uint32_t)(sizeof (CeaIlaced) / sizeof (CeaIlaced[0])); Index++) {
        if (((uint32_t)M->HDisplay == (uint32_t)CeaIlaced[Index][0]) &&
            ((uint32_t)M->VDisplay == (uint32_t)CeaIlaced[Index][1] / 2u)) {
            M->VDisplay   = (uint16_t)(M->VDisplay * 2u);
            M->VSyncStart = (uint16_t)(M->VSyncStart * 2u);
            M->VSyncEnd   = (uint16_t)(M->VSyncEnd * 2u);
            M->VTotal     = (uint16_t)((M->VTotal * 2u) | 1u);
        }
    }
}

// DTD（18 字节）→ RKG_DISP_EDID_MODE。返回 1 = 接受。
// 规则（对照 EDK2 Edid.c:350-360、Linux drm_mode_detailed 与 drm_mode_do_interlace_quirk，以及调用方传的上限）：
//   时钟 0 / 立体声 / 时钟超过 F->MaxClockKhz / 有效宽高超过 F 的宽高上限 一律拒绝；隔行按上面的换算收下。
// EDID 不可信，结果将来直接编进 VOP2 / HDMI 时序，口径同 Linux drm_mode_detailed：
//   有效区 < 64 或同步脉宽为 0 拒绝；同步结束越过 total 时把 total 撑到 sync_end + 1，
//   保证输出恒满足 display ≤ sync_start < sync_end ≤ total（下游算后肩不会下溢）。撑大的 V 四值随隔行换算一起乘 2。
static int
RkgDispEdidDtdToMode (
    const uint8_t              *D,
    const RKG_DISP_EDID_FILTER *F,
    RKG_DISP_EDID_MODE         *M
    )
{
    uint32_t ClockKhz;
    uint32_t HBlank;
    uint32_t VBlank;
    uint32_t HFrontPorch;
    uint32_t HSyncWidth;
    uint32_t VFrontPorch;
    uint32_t VSyncWidth;
    uint8_t  Flags;

    ClockKhz = (uint32_t)RkgDispEdidReadLe16 (D) * 10;
    if ((ClockKhz == 0) || (ClockKhz > F->MaxClockKhz)) {
        return 0;
    }

    Flags = D[17];
    if ((Flags & 0x60) != 0) {         // 立体声编码（bits 6:5）
        return 0;
    }

    HBlank = (uint32_t)D[3] | (((uint32_t)D[4] & 0x0F) << 8);
    VBlank = (uint32_t)D[6] | (((uint32_t)D[7] & 0x0F) << 8);
    HFrontPorch = (uint32_t)D[8] | (((uint32_t)D[11] & 0xC0) << 2);
    HSyncWidth  = (uint32_t)D[9] | (((uint32_t)D[11] & 0x30) << 4);
    VFrontPorch = ((uint32_t)(D[11] & 0x0C) << 2) | ((uint32_t)D[10] >> 4);
    VSyncWidth  = ((uint32_t)(D[11] & 0x03) << 4) | ((uint32_t)D[10] & 0x0F);

    M->ClockKhz = ClockKhz;
    M->HDisplay = (uint16_t)(D[2] | ((uint32_t)(D[4] & 0xF0) << 4));
    M->VDisplay = (uint16_t)(D[5] | ((uint32_t)(D[7] & 0xF0) << 4));
    M->HTotal   = (uint16_t)(M->HDisplay + HBlank);
    M->VTotal   = (uint16_t)(M->VDisplay + VBlank);
    M->HSyncStart = (uint16_t)(M->HDisplay + HFrontPorch);
    M->HSyncEnd   = (uint16_t)(M->HSyncStart + HSyncWidth);
    M->VSyncStart = (uint16_t)(M->VDisplay + VFrontPorch);
    M->VSyncEnd   = (uint16_t)(M->VSyncStart + VSyncWidth);

    // 各分量 ≤ 12 / 10 / 6 位，和最大 4095+1023+1023+1 = 6142，uint16 不溢出。
    // DTD 的宽、高各 12 位（最大 4095），宽 5120 的模式无法用 DTD 编码。
    // 下面两条丢弃有效宽或有效高超过 RKG_DISP_EDID_LIMITS 所传上限的 DTD。
    if ((M->HDisplay < 64) || (M->VDisplay < 64) || (HSyncWidth == 0) || (VSyncWidth == 0) ||
        ((uint32_t)M->HDisplay > (uint32_t)F->MaxHActive) ||
        ((uint32_t)M->VDisplay > (uint32_t)F->MaxVActive)) {
        return 0;
    }

    if (M->HSyncEnd > M->HTotal) {
        M->HTotal = (uint16_t)(M->HSyncEnd + 1);
    }

    if (M->VSyncEnd > M->VTotal) {
        M->VTotal = (uint16_t)(M->VSyncEnd + 1);
    }

    M->HSyncPositive = (Flags & 0x02) != 0;
    M->VSyncPositive = (Flags & 0x04) != 0;
    M->Preferred = 0;
    M->Native    = 0;
    M->Vic       = 0;
    M->Interlaced = (uint8_t)(((Flags & 0x80) != 0) ? 1 : 0);
    if (M->Interlaced != 0) {
        RkgDispEdidModeInterlaceQuirk (M);
        // 换算后的纵向是整帧值，按端口上限再核一次；像素重复的宽（1440、2880）不输出。
        if (((uint32_t)M->VDisplay > (uint32_t)F->MaxVActive) || (RkgDispEdidModeIsIlaceRepeat (M) != 0)) {
            return 0;
        }
    }

    return 1;
}

// 描述符 0xFC（名称）/ 0xFD（范围限制）；其余（0x10 哑描述符、0xFE 等）忽略。
static void
RkgDispEdidParseDisplayDescriptor (
    const uint8_t        *D,
    RKG_DISP_EDID_INFO   *Info
    )
{
    uint32_t Index;
    uint32_t Count;

    if (D[3] == 0xFC) {
        Count = 0;
        for (Index = 5; Index < 18; Index++) {
            if ((D[Index] == 0x0A) || (D[Index] == 0x00)) {
                break;
            }

            if (Count < 13) {
                Info->MonitorName[Count] = (char)D[Index];
                Count++;
            }
        }

        while ((Count > 0) && (Info->MonitorName[Count - 1] == ' ')) {
            Count--;
        }

        Info->MonitorName[Count] = '\0';
    } else if (D[3] == 0xFD) {
        Info->HasRangeLimits   = 1;
        Info->RangeOffsets     = D[4];
        Info->MinVertRate      = D[5];
        Info->MaxVertRate      = D[6];
        Info->MinHorzKhz       = D[7];
        Info->MaxHorzKhz       = D[8];
        Info->MaxPixelClockMhz = (uint16_t)D[9] * 10;
        Info->RangeFlags       = D[10];
    }
}

// ---------------------------------------------------------------------------
// 模式收集（去重合并）
// ---------------------------------------------------------------------------

typedef enum _RKG_DISP_EDID_ORIGIN {
    RKG_DISP_EDID_ORIGIN_DTD = 0,   // 来自 DTD（基础块或 CTA 块）
    RKG_DISP_EDID_ORIGIN_SVD,       // 来自普通 SVD
    RKG_DISP_EDID_ORIGIN_SVD_NATIVE,// 来自 native SVD（129-192）
} RKG_DISP_EDID_ORIGIN;

typedef struct _RKG_DISP_EDID_COLLECT {
    RKG_DISP_EDID_MODE Modes[RKG_DISP_EDID_MAX_MODES];
    uint32_t            Count;
    int32_t             FirstDtd;       // 首个 DTD 模式槽位，-1 表示无
    int32_t             FirstNativeSvd;
    int32_t             FirstSvd;
} RKG_DISP_EDID_COLLECT;

// 去重判定：完整时间参数一致才算重复（时钟 + 8 个 h/v 边界 + 极性），
// 对齐 drm_mode_equal 语义——4K24/25/30 等同分辨率不同消隐的模式必须并存，
// 仅 VIC 2/3、DTD 与同时间 SVD（如 1080p60 DTD + VIC16）这类真重复才合并。
static int
RkgDispEdidModeTimingEqual (
    const RKG_DISP_EDID_MODE *A,
    const RKG_DISP_EDID_MODE *B
    )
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
           (A->Interlaced == B->Interlaced);
}

// 命中重复则合并标记后返回。Native 只增不减；Vic 取最小非零
// （DTD 的 Vic=0 可被 SVD 填充；VIC2/VIC3 这类同时序对取小者 VIC2）。
// 隔行与逐行不算同时序：1080i60 与 1080p30 的时间参数完全相同，二者是两条不同的模式。
static void
RkgDispEdidCollect (
    RKG_DISP_EDID_COLLECT    *C,
    const RKG_DISP_EDID_MODE *M,
    RKG_DISP_EDID_ORIGIN      Origin,
    uint32_t                  SvdIndex,
    const RKG_DISP_EDID_INFO *Info
    )
{
    RKG_DISP_EDID_MODE Mode;
    uint32_t          Index;
    uint32_t          Divisor;
    uint32_t          MilliHz = 0;
    int32_t           Slot;

    // 帧封装能力在收集时就算好：去重后同一条时序只保留一项，重复项的能力位按或合并。
    // RkgS3dModeFp 要整数毫赫：像素时钟 kHz × 1 000 000 / 一帧像素数。刷新率只用来认必备三条，
    // 这三条都是逐行模式，不按隔行的场频翻倍。
    Mode = *M;
    Divisor = (uint32_t)Mode.HTotal * (uint32_t)Mode.VTotal;
    if (Divisor != 0) {
        MilliHz = (uint32_t)(((uint64_t)Mode.ClockKhz * 1000000u) / Divisor);
    }
    Mode.Fp3d = (uint8_t)RkgS3dModeFp (&Info->S3dCaps, SvdIndex, (uint32_t)Mode.HDisplay,
                                       (uint32_t)Mode.VDisplay, MilliHz, (uint32_t)Mode.Interlaced,
                                       Mode.ClockKhz, Info->LinkMaxKhz);

    for (Index = 0; Index < C->Count; Index++) {
        if (RkgDispEdidModeTimingEqual (&C->Modes[Index], &Mode)) {
            if ((Mode.Vic != 0) &&
                ((C->Modes[Index].Vic == 0) || (Mode.Vic < C->Modes[Index].Vic)))
            {
                C->Modes[Index].Vic = Mode.Vic;
            }

            if (Mode.Native != 0) {
                C->Modes[Index].Native = 1;
            }

            if (Mode.Fp3d != 0) {
                C->Modes[Index].Fp3d = 1;
            }

            // CTA 块内 SVD 先于 DTD 收集，DTD 与已收 SVD 重复时也要记作"首个 DTD"。
            if ((Origin == RKG_DISP_EDID_ORIGIN_DTD) && (C->FirstDtd < 0)) {
                C->FirstDtd = (int32_t)Index;
            }

            return;
        }
    }

    if (C->Count >= RKG_DISP_EDID_MAX_MODES) {
        return;
    }

    Slot = (int32_t)C->Count;
    C->Modes[Slot] = Mode;
    if (Origin == RKG_DISP_EDID_ORIGIN_DTD) {
        if (C->FirstDtd < 0) {
            C->FirstDtd = Slot;
        }
    } else {
        if (C->FirstSvd < 0) {
            C->FirstSvd = Slot;
        }

        if ((Mode.Native != 0) && (C->FirstNativeSvd < 0)) {
            C->FirstNativeSvd = Slot;
        }
    }

    C->Count++;
}

// ---------------------------------------------------------------------------
// 排序：preferred 置顶 → 面积降序 → 刷新率降序（稳定插入排序，平局保持收集顺序）
// ---------------------------------------------------------------------------

static uint32_t
RkgDispEdidModeArea (
    const RKG_DISP_EDID_MODE *M
    )
{
    return (uint32_t)M->HDisplay * (uint32_t)M->VDisplay;
}

// 刷新率近似值，单位 mHz。模式时钟最大 655350 kHz（DTD 的时钟字段 16 位 × 10，VIC 表里最高 594000），
// 乘 1000 得 655 350 000，uint32 不溢出。排序按帧频算（隔行模式的两场共用一个像素时钟，场频是它的两倍）：
// 这里只用来在面积相同的模式之间排先后，不影响报告给系统的刷新率（那个由 RkgDispCalcModeHz/MilliHz 按场频算）。
static uint32_t
RkgDispEdidModeRefreshMhz (
    const RKG_DISP_EDID_MODE *M
    )
{
    uint32_t Divisor;
    uint32_t Area;

    Area = RkgDispEdidModeArea (M);
    Divisor = (uint32_t)M->HTotal * (uint32_t)M->VTotal;
    if ((Area == 0) || (Divisor == 0)) {
        return 0;
    }

    return M->ClockKhz * 1000u / Divisor;
}

// A 应排在 B 前时返回负值。
static int
RkgDispEdidCompareModes (
    const RKG_DISP_EDID_MODE *A,
    const RKG_DISP_EDID_MODE *B
    )
{
    uint32_t AreaA;
    uint32_t AreaB;
    uint32_t RefreshA;
    uint32_t RefreshB;

    if (A->Preferred != B->Preferred) {
        return (A->Preferred != 0) ? -1 : 1;
    }

    AreaA = RkgDispEdidModeArea (A);
    AreaB = RkgDispEdidModeArea (B);
    if (AreaA != AreaB) {
        return (AreaA > AreaB) ? -1 : 1;
    }

    RefreshA = RkgDispEdidModeRefreshMhz (A);
    RefreshB = RkgDispEdidModeRefreshMhz (B);
    if (RefreshA != RefreshB) {
        return (RefreshA > RefreshB) ? -1 : 1;
    }

    return 0;
}

static void
RkgDispEdidSortModes (
    RKG_DISP_EDID_MODE *Modes,
    uint32_t            Count
    )
{
    uint32_t           Index;
    uint32_t           Scan;
    RKG_DISP_EDID_MODE Key;

    for (Index = 1; Index < Count; Index++) {
        Key = Modes[Index];
        Scan = Index;
        while ((Scan > 0) && (RkgDispEdidCompareModes (&Key, &Modes[Scan - 1]) < 0)) {
            Modes[Scan] = Modes[Scan - 1];
            Scan--;
        }

        Modes[Scan] = Key;
    }
}

// ---------------------------------------------------------------------------
// 块解析
// ---------------------------------------------------------------------------

// HDMI 论坛能力块（HF-VSDB 或 HF-SCDB）：字节 4 版本、字节 5 × 5 MHz 最大字符率、
// 字节 6 bit7 = SCDC_Present、bit3 = 340 MHz 以下也要扰码。位置与识别口径照 EDK2
// Edid.c:174-186（要求载荷 ≥ 7 字节）与 :262-271（读字节 5、6）。
// 同一份 EDID 里有多条论坛块时：版本、字符率与形式取字符率最大的那条，字符率相同时保留先扫到的
// 那条（后一条不会把前面的版本号与形式改写掉）；两个能力位按或合并（任一条声明就算声明，
// 与 EDK2 的逐块累积同口径）。
static void
RkgDispEdidNoteHfBlock (
    const uint8_t        *Blk,
    uint32_t              Length,
    uint8_t               FromScdb,
    RKG_DISP_EDID_INFO   *Info
    )
{
    uint16_t CharMhz;

    if (Length < 7) {
        return;
    }

    CharMhz = (uint16_t)(Blk[5] * 5u);
    if ((Info->HasHfBlock == 0) || (CharMhz > Info->HfMaxTmdsCharMhz)) {
        Info->HasHfBlock       = 1;
        Info->HfFromScdb       = FromScdb;
        Info->HfVersion        = Blk[4];
        Info->HfMaxTmdsCharMhz = CharMhz;
        // VRRmin 在字节 9 的 [5:0]，VRRmax 在字节 9 的 [7:6] 与字节 10 [参考: ext-src/linux-drm-vrr/drm_edid.h
        // 的 DRM_EDID_VRR_MIN_MASK、DRM_EDID_VRR_MAX_UPPER_MASK 与 DRM_EDID_VRR_MAX_LOWER_MASK]；
        // 与 RkgVrrCalcHfVsdbVrr 同一口径，只写日志。载荷不足这几个字节时写 0。
        Info->HfVrrMin = (Length >= 9) ? (uint8_t)(Blk[9] & 0x3Fu) : 0;
        Info->HfVrrMax = (Length >= 10)
                             ? (uint16_t)((((uint16_t)(Blk[9] >> 6) & 0x03u) << 8) | (uint16_t)Blk[10])
                             : 0;
    }

    if ((Blk[6] & 0x80u) != 0) {
        Info->HfScdcPresent = 1;
    }

    if ((Blk[6] & 0x08u) != 0) {
        Info->HfLte340Scramble = 1;
    }

    // 字节 7 的 bit0～bit2 是 4:2:0 的深色位：DC_30bit_420、DC_36bit_420、DC_48bit_420
    // [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6175-6183]（读 db[7] 的低 3 位）。
    if ((Blk[7] & 0x01u) != 0) {
        Info->HfDc30Bit420 = 1;
    }

    if ((Blk[7] & 0x02u) != 0) {
        Info->HfDc36Bit420 = 1;
    }

    if ((Blk[7] & 0x04u) != 0) {
        Info->HfDc48Bit420 = 1;
    }
}

// 标签 3 的厂商数据块：按字节 1～3 的 IEEE OUI 分成 HDMI VSDB（03 0C 00）与 HF-VSDB（D8 5D C4）。
// HDMI VSDB 要载荷 ≥ 5 字节才算（EDK2 Edid.c）；字节 6 是深色能力位，
// 最大 TMDS 时钟在字节 7，载荷不足 7 字节时没有这个字段（第一个口上的 Linkr 就是这样，
// 见 docs/display/monitors/edid/reference.md 的能力块表）。
static void
RkgDispEdidNoteVendorBlock (
    const uint8_t        *Blk,
    uint32_t              Length,
    RKG_DISP_EDID_INFO   *Info,
    RKG_DISP_EDID_CAPSCAN *Scan
    )
{
    uint16_t MaxMhz;

    if (Length < 3) {
        return;
    }

    if (RkgDispEdidOuiIs (Blk, 0x03, 0x0C, 0x00) != 0) {
        if (Length < 5) {
            return;
        }

        Info->HasHdmiVsdb = 1;
        if (Length >= 6) {
            // 字节 6 是深色能力位（HDMI 1.4 的 byte D）：bit4/5/6 = DC_30BIT/DC_36BIT/DC_48BIT、
            // bit3 = DC_Y444 [网页: HDMI 1.4a 的 HDMI VSDB 字节 D]。
            // 多条 VSDB 按或合并（任一条声明就算声明），与论坛块能力位的口径相同。
            if ((Blk[6] & 0x10u) != 0) {
                Info->VsdbDc30Bit = 1;
            }

            if ((Blk[6] & 0x20u) != 0) {
                Info->VsdbDc36Bit = 1;
            }

            if ((Blk[6] & 0x40u) != 0) {
                Info->VsdbDc48Bit = 1;
            }

            if ((Blk[6] & 0x08u) != 0) {
                Info->VsdbDcY444 = 1;
            }
        }

        if (Length >= 7) {
            MaxMhz = (uint16_t)(Blk[7] * 5u);
            if (MaxMhz > Info->VsdbMaxTmdsMhz) {
                Info->VsdbMaxTmdsMhz = MaxMhz;
            }
        }

        // 3D 字段只取第一条带 HDMI_Video_Present（字节 8 bit5）的 HDMI VSDB；没有这一位的块不参选。
        // 深色位与最大 TMDS 仍按上面的规则跨块合并，二者互不影响。
        if ((Scan->S3dVideoSeen == 0) && (Length >= 8) && ((Blk[8] & 0x20u) != 0)) {
            RKG_S3D_CAPS Caps;

            (void)RkgS3dVsdbParse (Blk, Length + 1u, &Caps);
            Info->S3dCaps = Caps;
            Scan->S3dVideoSeen = 1;
        }

        return;
    }

    if (RkgDispEdidOuiIs (Blk, 0xD8, 0x5D, 0xC4) != 0) {
        RkgDispEdidNoteHfBlock (Blk, Length, 0, Info);
    }
}

// 标签 7 的扩展数据块：字节 1 是扩展标签。这里认 HF-SCDB（0x79）、Y420VDB（0x0E）、Y420CMDB（0x0F）、
// 色度块（0x05）、HDR 静态元数据块（0x06）与视频能力数据块（0x00）：CTA 数据块只在能力扫描这一处迭代。
static void
RkgDispEdidNoteExtBlock (
    const uint8_t              *Blk,
    uint32_t                    Length,
    RKG_DISP_EDID_INFO         *Info,
    RKG_DISP_EDID_CAPSCAN      *Scan
    )
{
    uint32_t Index;
    uint8_t  Vic;

    if (Length < 1) {
        return;
    }

    if (Blk[1] == RKG_DISP_EDID_EXT_HF_SCDB) {
        RkgDispEdidNoteHfBlock (Blk, Length, 1, Info);
        return;
    }

    if (Blk[1] == RKG_DISP_EDID_EXT_VCDB) {
        // 视频能力数据块（扩展标签 0）。能力字节 bit7 = QY、bit6 = QS；长度只有扩展标签时没有能力字节，
        // 两个位按 0（不可选）处理。
        Info->HasCtaVcdb = 1;
        if (Length >= 2) {
            Info->CtaQy = ((Blk[2] & 0x80u) != 0) ? 1 : 0;
            Info->CtaQs = ((Blk[2] & 0x40u) != 0) ? 1 : 0;
        }

        return;
    }

    if (Blk[1] == RKG_DISP_EDID_EXT_COLORIMETRY) {
        // 色度数据块（CTA-861 的 Colorimetry Data Block）：载荷字节 1（Blk[2]）是声明位，bit0/bit1 =
        // xvYCC601/xvYCC709，bit5/bit6/bit7 = BT2020cYCC/YCC/RGB（edid-decode 的 colorimetry_map 同一位序；
        // 开发板实测 Pixio 的 0xE0 = 三种 BT.2020 全声明）。载荷只有扩展标签（长度 1）时没有声明字节，只记块存在。
        Info->HasCtaColorimetry = 1;
        if (Length >= 2) {
            Info->CtaColorimetryBits = (uint8_t)(Info->CtaColorimetryBits | Blk[2]);
            if ((Blk[2] & 0x03u) != 0u) {
                Info->CtaXvYcc = 1;
            }

            if ((Blk[2] & 0xE0u) != 0u) {
                Info->CtaBt2020 = 1;
            }
        }

        return;
    }

    if (Blk[1] == RKG_DISP_EDID_EXT_HDR_STATIC) {
        // HDR 静态元数据块：载荷字节 1（Blk[2]）的 bit0～bit3 是传递特性（SDR gamma、HDR gamma、
        // ST2084、HLG），链路能力位取 bit2 与 bit1；位定义照 Linux drm_edid.c 的 eotf_supported
        // [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5474-5481]。载荷只有扩展标签时
        // 没有声明字节，只记块存在。
        // 多条时最后一条为准（与 Linux 相同），这一条的字段整组重写。元数据类型与三个亮度码的位置照
        // drm_parse_hdr_metadata_block [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5483-5510]。
        Info->HasCtaHdrStatic = 1;
        Info->CtaHdrSt2084    = 0;
        Info->CtaHdrGamma     = 0;
        Info->CtaHdrEotf      = 0;
        Info->CtaHdrMetaType1 = 0;
        Info->CtaHdrLumCodes  = 0;
        Info->CtaHdrMaxCll    = 0;
        Info->CtaHdrMaxFall   = 0;
        Info->CtaHdrMinCll    = 0;
        if (Length >= 2) {
            Info->CtaHdrEotf = (uint8_t)(Blk[2] & 0x0Fu);
            if ((Blk[2] & 0x04u) != 0u) {
                Info->CtaHdrSt2084 = 1;
            }

            if ((Blk[2] & 0x02u) != 0u) {
                Info->CtaHdrGamma = 1;
            }
        }

        if (Length >= 3) {
            Info->CtaHdrMetaType1 = (uint8_t)(Blk[3] & 0x01u);
        }

        for (Index = 4; (Index <= Length) && (Index <= 6); Index++) {
            Info->CtaHdrLumCodes++;
        }

        Info->CtaHdrMaxCll  = (Length >= 4) ? Blk[4] : 0;
        Info->CtaHdrMaxFall = (Length >= 5) ? Blk[5] : 0;
        Info->CtaHdrMinCll  = (Length >= 6) ? Blk[6] : 0;
        return;
    }

    if (Blk[1] == RKG_DISP_EDID_EXT_Y420VDB) {
        // Y420VDB：载荷字节 1 是扩展标签，SVD 列表从字节 2 起（EDK2 Edid.c:279-280）。
        // 列出的 VIC 只支持 4:2:0：记进 Scan，开关允许时由收模式那一步加进表；链路上限不因它变。
        for (Index = 2; Index <= Length; Index++) {
            RkgDispEdidScanAddSvd (Scan, Blk[Index], 1);
            Vic = RkgDispEdidSvdToVic (Blk[Index]);
            if (Vic == 0) {
                continue;
            }

            RkgDispEdidVicMapSet (Info->Y420VdbVic, Vic);
        }

        return;
    }

    if (Blk[1] == RKG_DISP_EDID_EXT_Y420CMDB) {
        // Y420CMDB：位图按视频数据块里 SVD 的顺序排，这里的位图由扫完所有块之后按 VDB 的 VIC 翻译。
        // 载荷只有扩展标签（位图长度 0）表示视频数据块里所有 SVD 都支持 4:2:0。
        Scan->CmdbSeen = 1;
        Scan->CmdbLen  = 0;
        for (Index = 2; (Index <= Length) && (Scan->CmdbLen < RKG_DISP_EDID_CMDB_BYTES); Index++) {
            Scan->CmdbMap[Scan->CmdbLen++] = Blk[Index];
        }
    }
}

// 一个 CTA 块的数据块集合：驱动里唯一走 CTA 数据块头的地方。守卫：修订 < 3（861/861-A）没有数据块集合
// （EDK2 Edid.c:239 同样要求修订 ≥ 3）；d（字节 2）< 4 或 > 127 整块不读；块长度越过 d 就停（视为损坏）。
// 能力块记进 Info；视频数据块与 Y420VDB 的 SVD 按出现的先后记进 Scan，收模式按这份记录收，Y420CMDB 的位图
// 也按其中视频数据块的那些项的顺序翻译。
static void
RkgDispEdidScanCtaCaps (
    const uint8_t              *Block,
    RKG_DISP_EDID_INFO         *Info,
    RKG_DISP_EDID_CAPSCAN      *Scan
    )
{
    uint32_t DataBlocksEnd;
    uint32_t Offset;
    uint32_t Tag;
    uint32_t Length;
    uint32_t Index;

    if (Block[1] < 3) {
        return;
    }

    DataBlocksEnd = Block[2];
    if ((DataBlocksEnd < 4) || (DataBlocksEnd > (RKG_DISP_EDID_BLOCK_SIZE - 1))) {
        return;
    }

    Offset = 4;
    while (Offset < DataBlocksEnd) {
        Tag = Block[Offset] >> 5;
        Length = Block[Offset] & 0x1F;
        if ((Offset + 1 + Length) > DataBlocksEnd) {
            break;
        }

        if (Tag == RKG_DISP_EDID_BLOCK_VENDOR) {
            RkgDispEdidNoteVendorBlock (Block + Offset, Length, Info, Scan);
        } else if (Tag == RKG_DISP_EDID_BLOCK_EXT) {
            RkgDispEdidNoteExtBlock (Block + Offset, Length, Info, Scan);
        } else if (Tag == 2) {
            // 视频数据块：SVD 原字节按顺序记下。换不出 VIC 的 SVD 也占一格，Y420CMDB 位图的下标才与 SVD 的序号
            // 对齐 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6063-6069]。
            for (Index = Offset + 1; Index <= Offset + Length; Index++) {
                RkgDispEdidScanAddSvd (Scan, Block[Index], 0);
            }
        }

        Offset += 1 + Length;
    }
}

// 扫完所有 CTA 块之后，把 Y420CMDB 的位图（按 SVD 顺序）翻译成按 VIC 索引的位图。
// 位图长度为 0 时，视频数据块里的每个 SVD 都支持 4:2:0（Linux drm_edid.c:5320-5324 同一口径）。
// 位图只能寻址前 64 个视频数据块 SVD（8 字节），长度为 0 的"全部支持"同样只覆盖这 64 个（Linux 把它记成 U64_MAX）。
static void
RkgDispEdidFinishY420 (
    RKG_DISP_EDID_INFO           *Info,
    const RKG_DISP_EDID_CAPSCAN  *Scan
    )
{
    uint32_t Slot;
    uint32_t Index = 0;          // 视频数据块 SVD 的序号（跳过 Y420VDB 的项）
    uint32_t Limit;
    uint8_t  Vic;

    if (Scan->CmdbSeen == 0) {
        return;
    }

    Limit = (Scan->CmdbLen == 0) ? (RKG_DISP_EDID_CMDB_BYTES * 8u) : (Scan->CmdbLen * 8u);
    for (Slot = 0; (Slot < Scan->SvdCount) && (Index < Limit); Slot++) {
        if (RkgDispEdidScanIsY420Only (Scan, Slot) != 0) {
            continue;
        }

        Vic = RkgDispEdidSvdToVic (Scan->Svd[Slot]);
        if ((Vic != 0) &&
            ((Scan->CmdbLen == 0) || ((Scan->CmdbMap[Index >> 3] & (uint8_t)(1u << (Index & 7u))) != 0))) {
            RkgDispEdidVicMapSet (Info->Y420CmdbVic, Vic);
        }

        Index++;
    }
}

// 链路上限：这台显示器能收的最大字符率（kHz），只看显示器的能力块，与 Linux 的 max_tmds_clock 同口径
// [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6284-6290]：没有能力块按 340 MHz；VSDB 声明了
// 最大 TMDS 时钟时取它与 340 MHz 的小者；论坛块的候选值只在高于前面的结果时覆盖。Y420VDB 的高码率档"只能 4:2:0"
// 不在这里压上限，由收模式的过滤（RKG_DISP_EDID_FILTER）挡掉它们的 RGB。
static void
RkgDispEdidCalcLinkMax (
    RKG_DISP_EDID_INFO *Info
    )
{
    uint32_t                   CharKhz;
    uint32_t                   Candidate;
    RKG_DISP_EDID_LINK_WHY     CandidateWhy;

    // 没有 EDID、或有 EDID 但三种能力块都没有：按 HDMI 1.4 的 340 MHz
    Info->LinkMaxKhz = RKG_DISP_EDID_LINK_DEFAULT_KHZ;
    Info->LinkWhy    = RKG_DISP_EDID_LINK_WHY_NO_CAP;

    if ((Info->HasHdmiVsdb != 0) && (Info->VsdbMaxTmdsMhz != 0)) {
        CharKhz = (uint32_t)Info->VsdbMaxTmdsMhz * 1000u;
        Info->LinkMaxKhz = (CharKhz < RKG_DISP_EDID_LINK_DEFAULT_KHZ)
                               ? CharKhz : RKG_DISP_EDID_LINK_DEFAULT_KHZ;
        Info->LinkWhy    = RKG_DISP_EDID_LINK_WHY_VSDB;
    }

    // 论坛块的两个分支各算一个候选上限，仅在候选值高于前面的结果时覆盖（门槛是"字符率 > 340 MHz"）；低于或等于时保留 VSDB 那条的上限与来源。
    if (Info->HasHfBlock != 0) {
        if (Info->HfScdcPresent != 0) {
            // 候选值 = min(声明的字符率, 源端 600 MHz)。再高要 FRL，不实施。
            // 字符率是 0 或个位数 MHz 这类缺值时不另作处理：候选值不超过前面的规则，
            // 保留 VSDB 那条的结果（没有 VSDB 时是 340 MHz 的缺省值）。
            Candidate = (uint32_t)Info->HfMaxTmdsCharMhz * 1000u;
            if (Candidate > RKG_DISP_EDID_SOURCE_MAX_KHZ) {
                Candidate = RKG_DISP_EDID_SOURCE_MAX_KHZ;
            }

            CandidateWhy = RKG_DISP_EDID_LINK_WHY_FORUM;
        } else {
            // 没有 SCDC 的论坛块：高码率的比率与扰码写不进去，显示器解不出信号，最多 340 MHz
            Candidate = RKG_DISP_EDID_LINK_DEFAULT_KHZ;
            CandidateWhy = RKG_DISP_EDID_LINK_WHY_FORUM_NO_SCDC;
        }

        if (Candidate > Info->LinkMaxKhz) {
            Info->LinkMaxKhz = Candidate;
            Info->LinkWhy    = CandidateWhy;
        }
    }
}

// CTA-861 扩展块的收模式：先收能力扫描记下的本块 SVD（视频数据块与 Y420VDB 的项按出现的先后），再收块内 DTD。
// 数据块集合只在能力扫描（RkgDispEdidScanCtaCaps）里走一遍，本函数不读数据块头。BlockIndex 是本块在 EDID 里的块号。
static void
RkgDispEdidParseCtaBlock (
    const uint8_t               *Block,
    uint32_t                     BlockIndex,
    const RKG_DISP_EDID_CAPSCAN *Scan,
    const RKG_DISP_EDID_FILTER  *F,
    RKG_DISP_EDID_COLLECT       *C,
    RKG_DISP_EDID_INFO          *Info
    )
{
    uint32_t           DataBlocksEnd;
    uint32_t           Offset;
    uint32_t           Slot;
    uint32_t           SvdIndex;
    uint8_t            Svd;
    uint8_t            Vic;
    RKG_DISP_EDID_MODE Mode;

    Info->HasCta           = 1;
    Info->CtaRevision      = Block[1];
    Info->CtaNativeDtdCount = (uint8_t)(Block[3] & 0x0F);
    // CTA 块头字节 3 的 bit5/bit4 是 YCbCr 444/422 支持位，记下来备用。
    // 同一字节的 bit7 是 underscan、bit6 是 basic audio，与本结构的能力字段无关。
    Info->CtaYcbcr444      = ((Block[3] & 0x20u) != 0) ? 1 : 0;
    Info->CtaYcbcr422      = ((Block[3] & 0x10u) != 0) ? 1 : 0;

    // d（字节 2）= DTD 起点；d < 4（含 d = 0"无 DTD 无数据块"）或 d > 127 都不解析，
    // 否则 DTD 循环会把块头 / 数据块当 DTD 读成垃圾模式（对照 EDK2 Edid.c:466-471
    // EdidGetPreferredModeDetailed 的 DtdOffset < CEA_DATA_OFFSET 守卫）。
    DataBlocksEnd = Block[2];
    if ((DataBlocksEnd < 4) || (DataBlocksEnd > (RKG_DISP_EDID_BLOCK_SIZE - 1))) {
        return;
    }

    // 本块的 SVD：能力扫描按同一组守卫记下（修订 < 3 的块没有数据块集合，记录为空；EDK2 Edid.c:466-471 的 DTD
    // 不看修订）。Y420VDB 的项只支持 4:2:0：开关允许时加进模式表（过滤按 4:2:0 的字符率算像素时钟上限），
    // 不允许时 Filter.Y420ClockKhz 为 0，这些项全部被过滤掉；它们不带 native 位。
    for (Slot = (BlockIndex > 0) ? Scan->BlockEnd[BlockIndex - 1] : 0u; Slot < Scan->BlockEnd[BlockIndex]; Slot++) {
        Svd = Scan->Svd[Slot];
        SvdIndex = RkgDispEdidScanVideoIndex (Scan, Slot);
        Vic = RkgDispEdidSvdToVic (Svd);
        if ((Vic == 0) || (RkgDispEdidModeFromVic (Vic, &Mode) == 0) || (RkgDispEdidModeWithinLimits (&Mode, F) == 0)) {
            continue;
        }

        if (RkgDispEdidScanIsY420Only (Scan, Slot) != 0) {
            RkgDispEdidCollect (C, &Mode, RKG_DISP_EDID_ORIGIN_SVD, SvdIndex, Info);
            continue;
        }

        Mode.Native = (uint8_t)RkgDispEdidSvdIsNative (Svd);
        RkgDispEdidCollect (C, &Mode,
                            (Mode.Native != 0) ? RKG_DISP_EDID_ORIGIN_SVD_NATIVE : RKG_DISP_EDID_ORIGIN_SVD,
                            SvdIndex, Info);
    }

    // CTA 块内 DTD：从 DataBlocksEnd 起，每 18 字节一个，不得触及校验和字节（127）。
    for (Offset = DataBlocksEnd; (Offset + 18) <= (RKG_DISP_EDID_BLOCK_SIZE - 1); Offset += 18) {
        const uint8_t *Descriptor;

        Descriptor = Block + Offset;
        if (RkgDispEdidIsDisplayDescriptor (Descriptor)) {
            continue;                  // CTA 区内不应出现描述符；容错跳过
        }

        if (RkgDispEdidDtdToMode (Descriptor, F, &Mode) != 0) {
            RkgDispEdidCollect (C, &Mode, RKG_DISP_EDID_ORIGIN_DTD, RKG_S3D_SVD_NONE, Info);
        }
    }
}

// EDID 1.4 的数字输入位深与两种 YCbCr 编码位：字节 20 的 bit7 是数字输入、bit6:4 是位深码（1～6 = 6、8、10、12、
// 14、16 位，0 未定义、7 保留）；字节 24 的 bit3 是 YCbCr 4:4:4、bit4 是 YCbCr 4:2:2 [参考:
// ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6817-6821、:6843-6879]。只有修订号为 4 及以上的数字输入才有
// 这三项：1.3 的基本块里字节 20 的 bit6:4 不是位深、字节 24 的 bit4:3 是显示器类型码；模拟输入时字节 20 的
// bit6:4 同样是别的含义。不满足时三项写 0（位深 0 = 未定义），解析结果因此可以按"有没有声明"直接判。
static void
RkgDispEdidParseDigitalInput (
    const uint8_t      *Edid,
    RKG_DISP_EDID_INFO *Info
    )
{
    static const uint8_t Depth[8] = { 0, 6, 8, 10, 12, 14, 16, 0 };
    uint8_t              Input;
    uint8_t              Features;

    Info->DigitalBpc      = 0;
    Info->Edid14Ycbcr444  = 0;
    Info->Edid14Ycbcr422  = 0;

    Input    = Edid[20];
    Features = Edid[24];
    if ((Info->Revision < 4) || ((Input & 0x80u) == 0)) {
        return;
    }

    Info->DigitalBpc     = Depth[(Input >> 4) & 0x07u];
    Info->Edid14Ycbcr444 = ((Features & 0x08u) != 0) ? 1 : 0;
    Info->Edid14Ycbcr422 = ((Features & 0x10u) != 0) ? 1 : 0;
}

// 基础块：头 8 字节固定序列 + 4 个描述符（DTD 或显示描述符）。
static void
RkgDispEdidParseBaseBlock (
    const uint8_t              *Edid,
    const RKG_DISP_EDID_FILTER *F,
    RKG_DISP_EDID_COLLECT      *C,
    RKG_DISP_EDID_INFO         *Info
    )
{
    uint32_t            Offset;
    const uint8_t      *Descriptor;
    RKG_DISP_EDID_MODE  Mode;

    Info->ManufacturerId = (uint16_t)(((uint16_t)Edid[8] << 8) | Edid[9]);
    for (Offset = 0; Offset < (uint32_t)sizeof (Info->Chroma); Offset++) {
        Info->Chroma[Offset] = Edid[25u + Offset];   // 色度坐标在基本块的固定位置，类型 19 的应答从这里取
    }
    Info->ProductCode    = RkgDispEdidReadLe16 (Edid + 10);
    Info->SerialNumber   =
        (uint32_t)Edid[12] |
        ((uint32_t)Edid[13] << 8) |
        ((uint32_t)Edid[14] << 16) |
        ((uint32_t)Edid[15] << 24);
    Info->Week     = (Edid[16] != 0xFF) ? Edid[16] : 0;
    Info->Year     = (Edid[17] != 0xFF) ? (uint16_t)(Edid[17] + 1990) : 0;
    Info->Version  = Edid[18];
    Info->Revision = Edid[19];
    Info->Features = Edid[24];
    RkgDispEdidParseDigitalInput (Edid, Info);

    for (Offset = 54; Offset <= 108; Offset += 18) {
        Descriptor = Edid + Offset;
        if (RkgDispEdidIsDisplayDescriptor (Descriptor)) {
            RkgDispEdidParseDisplayDescriptor (Descriptor, Info);
        } else if (RkgDispEdidDtdToMode (Descriptor, F, &Mode) != 0) {
            RkgDispEdidCollect (C, &Mode, RKG_DISP_EDID_ORIGIN_DTD, RKG_S3D_SVD_NONE, Info);
        }
    }
}

// ---------------------------------------------------------------------------
// 公开接口
// ---------------------------------------------------------------------------

// Fp3d 列表（实现见头的注释）：按输入模式表的顺序写，不在此处重排；一条都不置位时 Out 是空字符串。
uint32_t
RkgDispEdidFp3dList (
    const RKG_DISP_EDID_MODE *Modes,
    uint32_t                  Count,
    char                     *Out,
    uint32_t                  OutChars
    )
{
    uint32_t Index;
    uint32_t FpCount = 0;
    uint64_t Pos = 0;

    if ((Out != 0) && (OutChars != 0)) {
        Out[0] = '\0';
    }

    if (Modes != 0) {
        for (Index = 0; Index < Count; Index++) {
            const RKG_DISP_EDID_MODE *Mode = &Modes[Index];
            uint64_t                  Divisor;
            uint64_t                  MilliHz = 0;
            uint64_t                  Hz;

            if (Mode->Fp3d == 0) {
                continue;
            }

            Divisor = (uint64_t)Mode->HTotal * (uint64_t)Mode->VTotal;
            if (Divisor != 0) {
                MilliHz = ((uint64_t)Mode->ClockKhz * 1000000ull) / Divisor;
            }
            Hz = (MilliHz + 500ull) / 1000ull;

            if (FpCount != 0) {
                RkgDispEdidAppendChar (Out, OutChars, &Pos, ',');
                RkgDispEdidAppendChar (Out, OutChars, &Pos, ' ');
            }
            RkgDispEdidAppendU64 (Out, OutChars, &Pos, Mode->HDisplay);
            RkgDispEdidAppendChar (Out, OutChars, &Pos, 'x');
            RkgDispEdidAppendU64 (Out, OutChars, &Pos, Mode->VDisplay);
            RkgDispEdidAppendChar (Out, OutChars, &Pos, '@');
            RkgDispEdidAppendU64 (Out, OutChars, &Pos, Hz);
            FpCount++;
        }
    }

    if ((Out != 0) && (OutChars != 0)) {
        uint32_t End = (Pos < (uint64_t)OutChars) ? (uint32_t)Pos : (OutChars - 1u);

        Out[End] = '\0';
    }

    return FpCount;
}

// 单块校验（DDC 逐块读用）：一块自洽 = 128 字节和按 256 取模为 0，块 0 另核基础块头。
// 只看这一块：不读块 0 的扩展块数字节，所以 DDC 读完第 0 块就能决定是重读还是接着读。
int
RkgDispEdidBlockOk (
    const uint8_t *Block,
    uint32_t       Index
    )
{
    static const uint8_t ExpectedHeader[8] =
        { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    uint32_t ByteIndex;
    uint32_t Sum;

    if (Block == 0) {
        return 0;
    }

    for (ByteIndex = 0; ByteIndex < 8; ByteIndex++) {
        if (Index == 0 && Block[ByteIndex] != ExpectedHeader[ByteIndex]) {
            return 0;
        }
    }

    Sum = 0;
    for (ByteIndex = 0; ByteIndex < RKG_DISP_EDID_BLOCK_SIZE; ByteIndex++) {
        Sum += Block[ByteIndex];
    }

    return ((Sum & 0xFFu) == 0) ? 1 : 0;
}

RKG_DISP_EDID_STATUS
RkgDispEdidValidate (
    const uint8_t *Edid,
    uint32_t       Len,
    uint32_t      *OutBlocks
    )
{
    static const uint8_t ExpectedHeader[8] =
        { 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    uint32_t BlockIndex;
    uint32_t ByteIndex;
    uint32_t Blocks;

    if (Edid == 0) {
        return RKG_DISP_EDID_BAD_PARAM;
    }

    if (Len < RKG_DISP_EDID_BLOCK_SIZE) {
        return RKG_DISP_EDID_SHORT;
    }

    for (ByteIndex = 0; ByteIndex < 8; ByteIndex++) {
        if (Edid[ByteIndex] != ExpectedHeader[ByteIndex]) {
            return RKG_DISP_EDID_BAD_HEADER;
        }
    }

    Blocks = 1 + (uint32_t)Edid[126];
    if (Blocks > RKG_DISP_EDID_MAX_BLOCKS) {
        return RKG_DISP_EDID_BAD_EXT_COUNT;
    }

    if (Len < Blocks * RKG_DISP_EDID_BLOCK_SIZE) {
        return RKG_DISP_EDID_SHORT;
    }

    // 逐块校验和走同一个 RkgDispEdidBlockOk：DDC 读一块就判一块，与整份校验的口径只有这一处
    for (BlockIndex = 0; BlockIndex < Blocks; BlockIndex++) {
        if (RkgDispEdidBlockOk(&Edid[BlockIndex * RKG_DISP_EDID_BLOCK_SIZE], BlockIndex) == 0) {
            return RKG_DISP_EDID_BAD_CHECKSUM;
        }
    }

    if (OutBlocks != 0) {
        *OutBlocks = Blocks;
    }

    return RKG_DISP_EDID_OK;
}

void
RkgDispEdidLimitsFor (
    uint32_t              HdmiMaxPixelKhz,
    uint32_t              SetTimings,
    RKG_DISP_EDID_LIMITS *Lim
    )
{
    if (Lim == 0) {
        return;
    }
    Lim->MaxClockKhz = (HdmiMaxPixelKhz < (uint32_t)RKG_DISP_EDID_SOURCE_MAX_KHZ)
                           ? HdmiMaxPixelKhz : (uint32_t)RKG_DISP_EDID_SOURCE_MAX_KHZ;
    Lim->MaxHActive  = RKG_DISP_EDID_PORT_MAX_HACTIVE;
    Lim->MaxVActive  = RKG_DISP_EDID_PORT_MAX_VACTIVE;
    Lim->UseLinkMax  = 1u;
    Lim->Y420        = (SetTimings != 0u) ? 1u : 0u;
}

RKG_DISP_EDID_STATUS
RkgDispEdidParseEx (
    const uint8_t              *Edid,
    uint32_t                    Len,
    const RKG_DISP_EDID_LIMITS *Lim,
    RKG_DISP_EDID_INFO         *Info,
    RKG_DISP_EDID_MODE         *Modes,
    uint32_t                    MaxModes,
    uint32_t                   *OutCount
    )
{
    RKG_DISP_EDID_STATUS  Status;
    RKG_DISP_EDID_INFO    LocalInfo;
    RKG_DISP_EDID_FILTER  Filter;
    RKG_DISP_EDID_COLLECT Collect;
    RKG_DISP_EDID_CAPSCAN CapScan;
    uint32_t              Blocks;
    uint32_t              BlockIndex;
    uint32_t              Index;
    uint32_t              CopyCount;
    int32_t               PreferredSlot;

    if (OutCount == 0) {
        return RKG_DISP_EDID_BAD_PARAM;
    }

    *OutCount = 0;

    if (Lim == 0) {
        return RKG_DISP_EDID_BAD_PARAM;
    }

    if ((Modes == 0) && (MaxModes != 0)) {
        return RKG_DISP_EDID_BAD_PARAM;
    }

    if (Info == 0) {
        Info = &LocalInfo;
    }

    // 清零（源码不调 memset；/O2 下编译器可能自行生成 memset / memcpy 调用，内核库有导出）。
    // 挪到校验之前：校验失败时调用方拿到的也是全 0 的 Info，不是未初始化栈数据。
    for (Index = 0; Index < (uint32_t)sizeof (*Info); Index++) {
        ((uint8_t *)Info)[Index] = 0;
    }

    Status = RkgDispEdidValidate (Edid, Len, &Blocks);
    if (Status != RKG_DISP_EDID_OK) {
        return Status;
    }

    for (Index = 0; Index < (uint32_t)sizeof (Collect); Index++) {
        ((uint8_t *)&Collect)[Index] = 0;
    }

    for (Index = 0; Index < (uint32_t)sizeof (CapScan); Index++) {
        ((uint8_t *)&CapScan)[Index] = 0;
    }

    Collect.FirstDtd       = -1;
    Collect.FirstNativeSvd = -1;
    Collect.FirstSvd       = -1;

    // 先走一遍 CTA 数据块：记下能力块与各块的 SVD，算出这台显示器的链路上限，再按上限收模式。先算上限是因为
    // 首选模式可能正是要被滤掉的那条，先收再过滤的话，"首选落到下一个 DTD"的规则就用不上了。
    for (BlockIndex = 1; BlockIndex < Blocks; BlockIndex++) {
        const uint8_t *Block;

        Block = Edid + BlockIndex * RKG_DISP_EDID_BLOCK_SIZE;
        if (Block[0] == RKG_DISP_EDID_CEA_TAG) {
            RkgDispEdidScanCtaCaps (Block, Info, &CapScan);
        }

        CapScan.BlockEnd[BlockIndex] = CapScan.SvdCount;
    }

    // Y420CMDB 的位图按 SVD 顺序排，扫完所有块后按视频数据块的 VIC 翻译成按 VIC 索引的位图。
    RkgDispEdidFinishY420 (Info, &CapScan);

    RkgDispEdidCalcLinkMax (Info);

    Filter.MaxClockKhz = Lim->MaxClockKhz;
    if ((Lim->UseLinkMax != 0) && (Info->LinkMaxKhz < Filter.MaxClockKhz)) {
        Filter.MaxClockKhz = Info->LinkMaxKhz;
    }

    Filter.MaxHActive = Lim->MaxHActive;
    Filter.MaxVActive = Lim->MaxVActive;

    // 只支持 4:2:0 的模式的像素时钟上限：4:2:0 按像素时钟的一半（8 位）算字符率，因此链路上限可以乘 2。
    // 开关为 0 时 Y420ClockKhz = 0，这类模式全部被过滤掉（旧入口只能出 RGB）。
    Filter.Y420ClockKhz = 0;
    for (Index = 0; Index < RKG_DISP_EDID_VIC_MAP_BYTES; Index++) {
        Filter.Y420VdbVic[Index] = Info->Y420VdbVic[Index];
        Filter.Y420CmdbVic[Index] = Info->Y420CmdbVic[Index];
    }

    if (Lim->Y420 != 0) {
        uint32_t Y420Clock = Lim->MaxClockKhz;

        if (Lim->UseLinkMax != 0) {
            uint32_t Y420Link = (Info->LinkMaxKhz <= 0x7FFFFFFFu) ? (Info->LinkMaxKhz * 2u) : 0xFFFFFFFFu;

            if (Y420Link < Y420Clock) {
                Y420Clock = Y420Link;
            }
        }

        Filter.Y420ClockKhz = Y420Clock;
    }

    RkgDispEdidParseBaseBlock (Edid, &Filter, &Collect, Info);

    for (BlockIndex = 1; BlockIndex < Blocks; BlockIndex++) {
        const uint8_t *Block;

        Block = Edid + BlockIndex * RKG_DISP_EDID_BLOCK_SIZE;
        if (Block[0] == RKG_DISP_EDID_CEA_TAG) {
            RkgDispEdidParseCtaBlock (Block, BlockIndex, &CapScan, &Filter, &Collect, Info);
        }
    }

    // 首选模式：第一个有效 DTD > 第一个 native SVD > 第一个 SVD。
    PreferredSlot = Collect.FirstDtd;
    if (PreferredSlot < 0) {
        PreferredSlot = Collect.FirstNativeSvd;
    }

    if (PreferredSlot < 0) {
        PreferredSlot = Collect.FirstSvd;
    }

    if (PreferredSlot >= 0) {
        Collect.Modes[PreferredSlot].Preferred = 1;
    }

    RkgDispEdidSortModes (Collect.Modes, Collect.Count);

    // 显示器声明 3D 且收下的模式里至少有一条能帧封装时，才向 VidPN 报立体能力。
    // 能力位已经在收集时逐条算好，这里只汇总，不再看被内部上限丢弃的模式。
    Info->Stereo3d = 0;
    if (Info->S3dCaps.Present != 0) {
        for (Index = 0; Index < Collect.Count; Index++) {
            if (Collect.Modes[Index].Fp3d != 0) {
                Info->Stereo3d = 1;
                break;
            }
        }
    }

    CopyCount = Collect.Count;
    if (CopyCount > MaxModes) {
        CopyCount = MaxModes;
    }

    for (Index = 0; Index < CopyCount; Index++) {
        Modes[Index] = Collect.Modes[Index];
    }

    *OutCount = CopyCount;

    return RKG_DISP_EDID_OK;
}

int
RkgDispEdidModeFromVic (
    uint32_t             Vic,
    RKG_DISP_EDID_MODE  *Out
    )
{
    uint32_t Index;

    if (Out == 0) {
        return 0;
    }

    for (Index = 0; Index < (uint32_t)RKG_DISP_EDID_VIC_TABLE_COUNT; Index++) {
        const RKG_DISP_EDID_VIC_ENTRY *Entry;

        Entry = &g_RkgDispEdidVicTable[Index];
        if ((uint32_t)Entry->Vic != Vic) {
            continue;
        }

        Out->ClockKhz      = Entry->ClockKhz;
        Out->HDisplay      = Entry->HDisplay;
        Out->HSyncStart    = Entry->HSyncStart;
        Out->HSyncEnd      = Entry->HSyncEnd;
        Out->HTotal        = Entry->HTotal;
        Out->VDisplay      = Entry->VDisplay;
        Out->VSyncStart    = Entry->VSyncStart;
        Out->VSyncEnd      = Entry->VSyncEnd;
        Out->VTotal        = Entry->VTotal;
        Out->HSyncPositive = Entry->HSyncPositive;
        Out->VSyncPositive = Entry->VSyncPositive;
        Out->Preferred     = 0;
        Out->Native        = 0;
        Out->Vic           = (uint8_t)Entry->Vic;
        Out->Interlaced    = Entry->Interlaced;
        Out->Fp3d          = 0;          // 查表本身不知道显示器能力与链路上限；接入解析在收集时重算

        return 1;
    }

    return 0;
}

void
RkgDispEdidManufacturerString (
    uint16_t  ManufacturerId,
    char      Out[4]
    )
{
    uint32_t Index;
    uint8_t  Code;

    if (Out == 0) {
        return;
    }

    for (Index = 0; Index < 3; Index++) {
        Code = (uint8_t)((ManufacturerId >> (10 - (int)Index * 5)) & 0x1F);
        if ((Code >= 1) && (Code <= 26)) {
            Out[Index] = (char)('A' + Code - 1);
        } else {
            Out[Index] = '?';
        }
    }

    Out[3] = '\0';
}

const char *
RkgDispEdidStatusName (
    RKG_DISP_EDID_STATUS Status
    )
{
    switch (Status) {
    case RKG_DISP_EDID_OK:
        return "OK";
    case RKG_DISP_EDID_SHORT:
        return "SHORT";
    case RKG_DISP_EDID_BAD_HEADER:
        return "BAD_HEADER";
    case RKG_DISP_EDID_BAD_CHECKSUM:
        return "BAD_CHECKSUM";
    case RKG_DISP_EDID_BAD_EXT_COUNT:
        return "BAD_EXT_COUNT";
    case RKG_DISP_EDID_BAD_PARAM:
        return "BAD_PARAM";
    default:
        return "UNKNOWN";
    }
}

// ---------------------------------------------------------------------------
// 点亮序列里读 EDID 的判定（纯函数，主机单测可直接链）
// ---------------------------------------------------------------------------
// 第二个口点亮之前读不了 EDID：DDC 走本口 HDMI 控制器里的 I2CM（0x0EC-0x118），PHY1 在复位中时读它
// 触发 ARM SError 蓝屏；PHY 出复位、锁相环锁定而 VP1 还没出时序时，控制器的 IPI 与视频时钟
// 仍关（开发板实测 cmu_status 0x25a），这一档访问控制器 0xB0 以上寄存器同样 SError。
// 三路时钟全开最早发生在点亮序列 VP1 出时序之后（开发板实测 ctrl config 守卫在 vp1 timing on 之后放行），
// 所以 EDID 只能在点亮序列内读，读不了就先按 8 位配、读到之后再定一次。
// 这里判"这一次点亮要不要在序列内读一次"：只对第二个口（RKG_DISP_PORT1 = 1）、开关 DeepColor 非 0、
// 目标缓存没有有效 EDID 的点亮为真。开关为 0 时恒为假：点亮路径不读 EDID。
uint32_t
RkgDispEdidLightPending (
    uint32_t Port,
    uint32_t DeepColor,
    uint32_t EdidValid,
    uint32_t EdidLen
    )
{
    if (Port != 1u || DeepColor == 0u) {
        return 0u;
    }
    if (EdidValid != 0u && EdidLen >= RKG_DISP_EDID_BLOCK_SIZE) {
        return 0u;                  // 缓存有效：按已有能力定一次，不重读（同一次连接已读过的不再读）
    }
    return 1u;
}

// 点亮序列内读 EDID 失败时，位深结论行的覆盖原因名：原因码表（RkgDispCalcDeepColorWhyName）之外的一个
// 固定英文名。定义在纯函数段，主机单测核对字符串；点亮序列的调用点在 dispout_mode.c 的 RkgDispModeProgram。
const char RkgDispDeepEdidFailName[] = "edid read failed";

// ---------------------------------------------------------------------------
// 按 EDID 算 DXGK_COLORIMETRY 的字段（纯函数，主机单测可直接链）
// ---------------------------------------------------------------------------
// 依据：
//   * 字段与单位见 WDK 的 DXGK_COLORIMETRY（d3dkmddi.h 的 DXGK_COLORIMETRY）：八个坐标"每个维度是存在低位的 10 位值、
//     0 = 不覆盖、系统只收 1～1023"，三档亮度单位 1/10000 nit，MaxLuminance 为 0 表示三档亮度都不覆盖，
//     MaxFullFrameLuminance 为 0 不是合法的覆盖值，FormatBitDepths 至少要有一位 [网页:
//     https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_colorimetry]。
//     同一页写明系统要么收下整份字段、要么看到整份清零，所以没有一项可填时整份按 0 报，不填一半。
//   * 基本块字节 25～34 是 EDID 1.4 的色度编码：每个坐标 10 位 = 一个高 8 位字节的低 8 位与低位字节的 2 位，
//     值 = 坐标 × 1024。位序与 edid-decode 相同。
//   * HDR 静态元数据块（扩展标签 0x06）的载荷：字节 1 是传递特性位（bit2 = ST2084），字节 2 是元数据类型，
//     字节 3/4/5 依次是最大亮度、最大帧平均亮度、最小亮度的码。亮度按 CTA-861.3 的
//     50 × 2^(码/32) nit（最小亮度再乘 (码/255)^2 / 100）；换算式与 32 项前置表照 Linux drm_edid.c 的
//     drm_calculate_luminance_range，区别只在结果保留 1/10000 nit 而 Linux 只取整 nit
//     [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5428-5472]。
//   * 色度数据块（扩展标签 0x05）的载荷字节 1：bit7/bit6/bit5 = BT2020RGB/BT2020YCC/BT2020cYCC
//     （与 RkgDispEdidNoteExtBlock 的解析同一位序）。
static const uint8_t g_RkgDispEdidLum50[32] = {
    50, 51, 52, 53, 55, 56, 57, 58, 59, 61, 62, 63, 65, 66, 68, 69,
    71, 72, 74, 75, 77, 79, 81, 82, 84, 86, 88, 90, 92, 94, 96, 98
};

// 把一个坐标从高 8 位与两位低位拼成 10 位值（EDID 1.4 的基本块色度编码）。
static uint16_t
RkgDispEdidChroma (
    uint8_t  High,
    uint8_t  Low,
    uint32_t Shift
    )
{
    return (uint16_t)(((uint16_t)High << 2) | (uint16_t)((Low >> Shift) & 0x03u));
}

// 一个亮度码（0～255）换成 1/10000 nit：50 × 2^(码/32) nit × 10000，用 32 项前置表避免浮点。
static uint32_t
RkgDispEdidLuminance10k (
    uint8_t Code
    )
{
    uint32_t Nits = ((uint32_t)1u << (Code >> 5)) * (uint32_t)g_RkgDispEdidLum50[Code & 0x1Fu];

    return Nits * 10000u;
}

// 由解析结果与基本块的色度字节填色度覆盖（Edid 已过校验，Info 是同一份字节的解析结果）。
//   * 原色与白点取基本块字节 25～34；任一为 0 时系统判不合法，整份不报。
//   * 亮度取 HDR 静态元数据块的三个码，只在块声明静态元数据类型 1 时有意义（Linux 同样只在类型 1 时算亮度
//     [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5440]）；没有这一块、没声明类型 1 或码不足三个时，
//     DXGK 要求的 MaxLuminance 与 MaxFullFrameLuminance 填不出来，整份不报。
//   * 亮度码为 0 按公式算（最大亮度 50 nit、最小亮度 0）：CTA-861.3 对码 0 的规定本地没有原文，未作特殊处理。
//   * 标准色度位取色度块的 BT.2020 三位与 HDR 静态元数据块的 ST2084 位。
int
RkgDispEdidColorimetryOf (
    const RKG_DISP_EDID_INFO *Info,
    uint32_t                  FormatBitDepths,
    RKG_DISP_COLORIMETRY     *Out
    )
{
    const uint8_t *C = Info->Chroma;                 // 基本块字节 25～34
    uint8_t        Low1 = C[0];
    uint8_t        Low2 = C[1];
    uint32_t Max;
    uint64_t Min;
    uint32_t Zero;

    Out->RedX   = RkgDispEdidChroma(C[2], Low1, 6u);
    Out->RedY   = RkgDispEdidChroma(C[3], Low1, 4u);
    Out->GreenX = RkgDispEdidChroma(C[4], Low1, 2u);
    Out->GreenY = RkgDispEdidChroma(C[5], Low1, 0u);
    Out->BlueX  = RkgDispEdidChroma(C[6], Low2, 6u);
    Out->BlueY  = RkgDispEdidChroma(C[7], Low2, 4u);
    Out->WhiteX = RkgDispEdidChroma(C[8], Low2, 2u);
    Out->WhiteY = RkgDispEdidChroma(C[9], Low2, 0u);
    if ((Out->RedX == 0u) || (Out->RedY == 0u) || (Out->GreenX == 0u) || (Out->GreenY == 0u) ||
        (Out->BlueX == 0u) || (Out->BlueY == 0u) || (Out->WhiteX == 0u) || (Out->WhiteY == 0u) ||
        (Info->HasCtaHdrStatic == 0u) || (Info->CtaHdrMetaType1 == 0u) || (Info->CtaHdrLumCodes < 3u)) {
        for (Zero = 0; Zero < (uint32_t)sizeof (*Out); Zero++) {
            ((uint8_t *)Out)[Zero] = 0;
        }
        return 0;
    }

    Out->MaxLuminance          = RkgDispEdidLuminance10k(Info->CtaHdrMaxCll);
    Out->MaxFullFrameLuminance = RkgDispEdidLuminance10k(Info->CtaHdrMaxFall);
    // 最小亮度 = 最大亮度 × (码/255)^2 / 100：MaxLuminance 已是 1/10000 nit，结果也按这个单位取整。
    Max = Out->MaxLuminance;
    Min = (uint64_t)Max * (uint64_t)Info->CtaHdrMinCll * (uint64_t)Info->CtaHdrMinCll;
    Out->MinLuminance = (uint32_t)((Min + (255u * 255u * 100u) / 2u) / (255u * 255u * 100u));
    Out->St2084 = (Info->CtaHdrSt2084 != 0u) ? 1u : 0u;
    Out->Bt2020Ycc = ((Info->CtaColorimetryBits & 0x60u) != 0u) ? 1u : 0u;   // BT2020YCC 与 BT2020cYCC 都归 YCC
    Out->Bt2020Rgb = ((Info->CtaColorimetryBits & 0x80u) != 0u) ? 1u : 0u;
    Out->FormatBitDepths = FormatBitDepths;
    Out->Override = 1;
    return 1;
}

// 类型 19 的判定与应答读写缓存时解析一次存下的能力与模式列表（Tgt[].EdidInfo、Tgt[].EdidModes）：DDC 把 EDID 写进
// 缓存的同一处就填好这两项，系统在生成模式表之前来问时它们已经在了。门槛是"这份 EDID 校验与解析都成功"
// （EdidInfoValid）。RkgDispCalcWireFormat 返回 0 的情况（只支持 4:2:0 的模式在 SetTimings = 0 时一位都不报）按 8 位
// RGB 报，与 dispout.h 的 RKG_DISP_WIRE_BITS_08 << RKG_DISP_WIRE_SHIFT_RGB 相同（0x02 << 2）。
#define RKG_DISP_EDID_WIRE_RGB8  0x00000008u

// 四组位深占 [25:2]（dispout_edid.h 的位序）：Preference 两位与 Intensity 一组不进并集。与 dispout.h 的
// RKG_DISP_WIRE_GROUP_MASK 的用法相同（本文件不包含 dispout.h，掩码按同一份位序在此另写一份）。
#define RKG_DISP_EDID_WIRE_GROUPS_MASK  0x03FFFFFCu

static uint32_t
RkgDispEdidWireBitsUnion (
    const RKG_DISP_COLORIMETRY_QUERY *Q,
    uint32_t                         *Sampled
    )
{
    uint32_t Count = (Q->Modes != 0) ? Q->ModeCount : 0u;
    uint32_t Wire = 0;
    uint32_t Index;

    if (Count > RKG_DISP_EDID_MAX_MODES) {
        Count = RKG_DISP_EDID_MAX_MODES;
    }
    for (Index = 0; Index < Count; Index++) {
        uint32_t Bits = 0u;

        if (Q->WireFormatModeFn != 0) {
            Bits = Q->WireFormatModeFn(Q->WireFormatCtx, Q->Info, &Q->Modes[Index]);
        } else if (Q->WireFormatFn != 0) {
            Bits = Q->WireFormatFn(Q->DeepColor, Q->WireFormat, Q->Target, Q->Info, Q->Modes[Index].ClockKhz,
                                   Q->Modes[Index].Vic, Q->SetTimings);
        }

        Wire |= Bits & RKG_DISP_EDID_WIRE_GROUPS_MASK;
    }
    if (Sampled != 0) {
        *Sampled = Count;
    }
    return Wire;
}

RKG_DISP_COLORIMETRY_RESULT
RkgDispEdidColorimetryQuery (
    const RKG_DISP_COLORIMETRY_QUERY *Q,
    RKG_DISP_COLORIMETRY_ANSWER      *Out
    )
{
    RKG_DISP_COLORIMETRY  Col;
    uint32_t              Wire;
    uint32_t              Index;

    if (Q == 0) {
        return RKG_DISP_COLORIMETRY_BAD_INPUT;
    }
    if (Out == 0) {
        return RKG_DISP_COLORIMETRY_SMALL_OUT;
    }
    if (Q->ContextValid == 0) {
        return RKG_DISP_COLORIMETRY_NO_CONTEXT;
    }
    if ((Q->TargetCount == 0u) || (Q->Target >= Q->TargetCount)) {
        return RKG_DISP_COLORIMETRY_BAD_TARGET;
    }

    // 写缓存时那一次校验与解析没有成功（或缓存为空）才拒绝。
    if ((Q->EdidInfoValid == 0u) || (Q->Info == 0)) {
        return RKG_DISP_COLORIMETRY_NO_EDID;
    }

    // 线路位深：全部可报模式的并集（取样的模式数经 Q->SampledModes 回传给调用方的日志）。
    Wire = RkgDispEdidWireBitsUnion(Q, Q->SampledModes);
    if (Wire == 0u) {
        Wire = RKG_DISP_EDID_WIRE_RGB8;
    }

    // 色度坐标与 HDR 能力都取同一次解析存下的能力。
    if (RkgDispEdidColorimetryOf(Q->Info, Wire, &Col) == 0) {
        for (Index = 0; Index < (uint32_t)sizeof (*Out); Index++) {
            ((uint8_t *)Out)[Index] = 0;
        }
        return RKG_DISP_COLORIMETRY_NOTHING;
    }

    Out->RedCx   = Col.RedX;
    Out->RedCy   = Col.RedY;
    Out->GreenCx = Col.GreenX;
    Out->GreenCy = Col.GreenY;
    Out->BlueCx  = Col.BlueX;
    Out->BlueCy  = Col.BlueY;
    Out->WhiteCx = Col.WhiteX;
    Out->WhiteCy = Col.WhiteY;
    Out->MinLuminance          = Col.MinLuminance;
    Out->MaxLuminance          = Col.MaxLuminance;
    Out->MaxFullFrameLuminance = Col.MaxFullFrameLuminance;
    Out->FormatBitDepths       = Col.FormatBitDepths;
    Out->StandardColorimetryFlags = 0;
    if (Col.Bt2020Ycc != 0u) {
        Out->StandardColorimetryFlags |= RKG_DISP_COLORIMETRY_FLAG_BT2020YCC;
    }
    if (Col.Bt2020Rgb != 0u) {
        Out->StandardColorimetryFlags |= RKG_DISP_COLORIMETRY_FLAG_BT2020RGB;
    }
    if (Col.St2084 != 0u) {
        Out->StandardColorimetryFlags |= RKG_DISP_COLORIMETRY_FLAG_ST2084;
    }
    return RKG_DISP_COLORIMETRY_FILLED;
}
