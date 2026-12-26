// dispout_vrr.h：可变刷新率、呈现时长与周期帧通知的纯函数——链路能力、最长帧、不撕裂翻页的写入值、
// 当前行连读、可达时长、周期帧通知的行号与句柄。
// 文档：DSP-SCAN-VRR、DSP-SCAN-PDUR、DSP-SCAN-PFN
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 系统的规则见微软的 ns-d3dkmddi-_dxgk_plane_specific_input_flags.md（不撕裂立即翻页）、
// ns-d3dkmddi-_dxgkarg_setvidpnsourceaddress.md（Duration）与
// ns-d3dkmddi-_dxgkarg_createperiodicframenotification.md（周期帧通知）；EDID 的范围判定照 Linux 的
// drm_edid.c 的 get_monitor_range；VOP2 的 dsp_vtotal 与 dsp_vcnt 见 RK3588 TRM 第二册第 7 章。
// 本头只用定宽整数，不包含 rk3588gpu.h、ntddk.h、d3dkmddi.h，因此能进主机自测（test/run-disp.ps1 的
// hosttest_vrr）。
#pragma once

#include <stddef.h>

// ---- 定宽整数：与 rk3588gpu_wddm.h 同款（用户态用 <stdint.h>；内核态 km/crt 里没有 stdint.h，用编译器内建类型） --------
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(RKGPU_HAVE_STDINT_TYPES)
#    define RKGPU_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// ---- 常量 -------------------------------------------------------------------------------------------------------------
// 不撕裂立即翻页的保护行数：写入的 dsp_vtotal 永远不小于"当前行 + 8 行"，避开 TRM 没有写的"新值小于当前行"。
// 8 行在 1080p60 下约 119 µs、在 2160p60 下约 59 µs，远大于读当前行与写寄存器之间的耗时。
#define RKG_VRR_GUARD_LINES     8u
// dsp_vtotal 是 [28:16] 的 13 位字段。
#define RKG_VRR_VTOTAL_LIMIT    8191u
// 链路的垂直频率范围：最高减最低不大于 10 Hz 的显示器不算支持可变刷新率（照 Linux i915 的 intel_vrr_is_capable）。
#define RKG_VRR_MIN_SPAN_HZ     10u

// 呈现时长：可达帧长是名义帧长的 k 倍，k 最大 4。
#define RKG_PDUR_MAX_K          4u
// 呈现时长的源判定按目标号索引：三个目标与帧长引擎的端口数相同。
#define RKG_PDUR_TARGETS        3u
// DURATION_MAX（d3dkmddi.h 的 DXGK_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3_DURATION_MAX）：按 0 处理。
#define RKG_VRR_DURATION_MAX    0xFFFFFFFFu

// 周期帧通知：每个目标 4 项、共 3 个目标，表在启动时一次分配；句柄是表下标加魔数编码。
#define RKG_PFN_PER_TARGET      4u
#define RKG_PFN_TARGETS         3u
#define RKG_PFN_COUNT           (RKG_PFN_PER_TARGET * RKG_PFN_TARGETS)
#define RKG_PFN_HANDLE_MAGIC    0x50464E00u   // "PFN" 三个字节在高位，低 4 位留给下标
#define RKG_PFN_HANDLE_MASK     0xFFFFFFF0u

// 行标志 1（LINE_FLAG1）的使能在中断镜像（RKG_DISP.Irq.IrqEnable）里按目标各记一位：位号 = 8 + 目标号，
// 右移 RKG_DISP_IRQ_LINE1_SHIFT 就是端口位图，RkgDispCalcIrqRearmPorts 按它把对应 VP 的 INT_EN 打开——
// 系统关掉 CRTC_VSYNC 时周期帧通知仍要按行上报。位 8～10 在镜像现有的 0x04（目标 2 在运行）、0x20（帧开始）、
// 0x40（第二个口在运行）与 0x80（硬件翻转队列保持）之外。
#define RKG_DISP_IRQ_LINE1_SHIFT  8u
#define RKG_DISP_IRQ_LINE1(Target) (1u << (RKG_DISP_IRQ_LINE1_SHIFT + (Target)))
#define RKG_DISP_IRQ_LINE1_ALL    0x00000700u

// LINE_FLAG 的 [28:16] 是比较行 1（NUM1），[12:0] 是 NUM0（场有效结束行，由模式设置的时序写组写）。周期帧通知只写
// NUM1，掩码与位移与寄存器头同值（dispout_vop2.c 有编译期断言钉住）。
#define RKG_PFN_LINE_FLAG_SHIFT   16u
#define RKG_PFN_LINE_FLAG_NUM1    0x1FFF0000u

// ---- 原因码 -----------------------------------------------------------------------------------------------------------
// 链路能力与 EDID 判读共用一套原因码。判定按下面的次序给第一个不成立的原因，成立时为 OK。
#define RKG_VRR_REASON_OK               0u   // 成立
#define RKG_VRR_REASON_SWITCH_OFF       1u   // 开关 Parameters\Vrr 不是 1
#define RKG_VRR_REASON_NO_EDID          2u   // 这个目标还没有 EDID（缓存为空，或字节数不足一块）
#define RKG_VRR_REASON_HDMI             3u   // HDMI 口：HDMI 2.1 的可变刷新率不在扫描模块
#define RKG_VRR_REASON_NO_MSA_IGNORE    4u   // DP 口的 DPCD 0x007 bit6（MSA_TIMING_PAR_IGNORED）为 0
#define RKG_VRR_REASON_EDID_BELOW_1_4   5u   // EDID 版本低于 1.4
#define RKG_VRR_REASON_NO_CONTINUOUS    6u   // EDID 特征字节 bit0（连续频率）为 0
#define RKG_VRR_REASON_NO_RANGE         7u   // 没有范围描述符（tag 0xFD）
#define RKG_VRR_REASON_NOT_LIMITS_ONLY  8u   // 范围描述符的标志字节不是 0x01（只给范围）
#define RKG_VRR_REASON_RANGE_TOO_NARROW 9u   // 最高频率减最低频率不大于 10 Hz
#define RKG_VRR_REASON_BAD_EDID         10u  // 送来的字节数不足一块（128 字节）
#define RKG_VRR_REASON_COUNT            11u

// 链路类型。目标 0、1 是 HDMI，目标 2 是 DP。
#define RKG_VRR_LINK_HDMI       0u
#define RKG_VRR_LINK_DP         1u

// 不撕裂立即翻页的处置：写 dsp_vtotal（Write 给出值）或不写。
#define RKG_VRR_WRITE_NONE      0u
#define RKG_VRR_WRITE_VALUE     1u

// dsp_vtotal 的写值布局：总行数在 [28:16]，bit15 是 sw_dsp_vtotal_imd（1 = 立即生效），[12:0] 是场同步结束行。
// 与 dispout_regs.h 的 RKG_DISP_VOP2_VP_VTOTAL_* 同值，dispout_vrr.c 有编译期断言钉住两组常量。
#define RKG_VRR_VTOTAL_SHIFT    16u
#define RKG_VRR_VTOTAL_IMD      0x00008000u
#define RKG_VRR_VS_END_MASK     0x00001FFFu

// 每口的帧长引擎的模式：向系统报的刷新率由名义时序决定，可变刷新率与呈现时长只改 dsp_vtotal。
//   NOMINAL：按名义时序扫描（每一帧都是 Vnom 行）。
//   VARIABLE：可变刷新率，帧开始把 dsp_vtotal 拉到 VtotalMax，不撕裂立即翻页时按当前行结束前肩。
//   FIXED：呈现时长定下的固定帧长（k 倍名义帧长），帧开始写入。
#define RKG_VRR_MODE_NOMINAL    0u
#define RKG_VRR_MODE_VARIABLE   1u
#define RKG_VRR_MODE_FIXED      2u
#define RKG_VRR_MODE_COUNT      3u

// 当前行连读：两次读数的差按 13 位回绕，不大于 1 才认后一次。
#define RKG_VRR_VCNT_MASK       0x1FFFu

// ---- 开关 -------------------------------------------------------------------------------------------------------------
// 两个开关共用。Present = 0（注册表里没有这个值）或 Value = 0 时取 0；Value = 1 时取 1；其它值取 0 并把
// Invalid（可空）置 1，调用方写一行 W 说明取值。开关只在驱动加载时读一次，改了要重载驱动。
uint32_t RkgVrrCalcSwitch(uint32_t Present, uint32_t Value, uint32_t *Invalid);

// Parameters\Vrr 的当前值（0 或 1）。定义在 feature.c 的开关读取处，在 DriverEntry 读一次。显示变体的能力判定
// （dispout_vidpn.c）与 DP 链路配置（dispout_dp.c）读它；本头的纯函数不调用它，主机自测只取类型与纯函数原型。
uint32_t RkgDispVrrSwitchValue(void);

// ---- EDID 的范围 ------------------------------------------------------------------------------------------------------
// 读到的字段按 EDID 原样记下，判定只看 Reason：版本、特征字节 bit0、范围描述符的有无、标志字节依次判。
// MinHz 与 MaxHz 是范围描述符的字节 5、6，按偏移位（字节 4）的 bit0、bit1 各加 255。Range 成立时才有意义，
// 其余情形仍写出读数供日志使用。
typedef struct _RKG_VRR_EDID_RANGE {
  uint32_t Major;                              // EDID 版本整数（字节 18）
  uint32_t Minor;                              // EDID 版本小数（字节 19）
  uint32_t Features;                           // 特征字节（字节 24）
  uint32_t Continuous;                         // 特征字节 bit0：支持连续频率
  uint32_t HasRange;                           // 1 = 找到范围描述符
  uint32_t Flags;                              // 范围描述符的字节 10（标志）
  uint32_t Offsets;                            // 范围描述符的字节 4（+255 偏移位）
  uint32_t MinHz;                              // 最低垂直频率（Hz，含 +255）
  uint32_t MaxHz;                              // 最高垂直频率（Hz，含 +255）
  uint32_t Reason;                             // RKG_VRR_REASON_*
} RKG_VRR_EDID_RANGE, *PRKG_VRR_EDID_RANGE;

// EdidRange：从一块以上的 EDID 读出版本、特征字节、范围描述符与判定原因。成立时返回 1。
// Edid 为空或不足 128 字节时 Reason 置 BAD_EDID 并返回 0，Out 的其余字段清零。Out 为空时返回 0。
uint32_t RkgVrrCalcEdidRange(const uint8_t *Edid, uint32_t Len, RKG_VRR_EDID_RANGE *Out);

// HfVsdbVrr：读 CTA 扩展块里 HDMI Forum VSDB 的 VRRmin 与 VRRmax（只写日志，不参与判定）。
// 字节 9 的 [5:0] 是 VRRmin，字节 9 的 [7:6] 与字节 10 是 VRRmax。找到时返回 1 并写 Min、Max；
// 没有论坛块时返回 0，Min、Max 写 0。Min、Max 为空时不写。
uint32_t RkgVrrCalcHfVsdbVrr(const uint8_t *Edid, uint32_t Len, uint32_t *Min, uint32_t *Max);

// ---- 链路能力 ---------------------------------------------------------------------------------------------------------
// 判定次序：开关 → 有没有 EDID → 链路类型（HDMI 一律不支持）→ DPCD 0x007 bit6 → EDID 的四个条件 → 范围宽度。
// HasEdid 为 0 时只看前两条：没有 EDID 就无从判断显示器的范围，原因写 no edid。
typedef struct _RKG_VRR_CAPS_IN {
  uint32_t           Switch;                   // 1 = Parameters\Vrr 为 1
  uint32_t           HasEdid;                  // 1 = 这个目标有至少一块 EDID
  uint32_t           Link;                     // RKG_VRR_LINK_*
  uint32_t           MsaIgnore;                // DPCD 0x007 bit6 的当前值（DP 口才用）
  RKG_VRR_EDID_RANGE Edid;                     // RkgVrrCalcEdidRange 的结果
} RKG_VRR_CAPS_IN;

// 成立时 Capable = 1，MinMilliHz、MaxMilliHz 是链路的垂直频率范围（毫赫兹）；不成立时 Capable = 0，
// 两个范围写 0，Reason 给第一个不成立的原因。
typedef struct _RKG_VRR_CAPS {
  uint32_t Capable;
  uint32_t MinMilliHz;
  uint32_t MaxMilliHz;
  uint32_t Reason;
} RKG_VRR_CAPS, *PRKG_VRR_CAPS;

// Caps：按上面的次序判链路能力。成立时返回 1，不成立时返回 0。In 或 Out 为空时返回 0，Out 一个字段都不写。
uint32_t RkgVrrCalcCaps(const RKG_VRR_CAPS_IN *In, RKG_VRR_CAPS *Out);

// CapsReasonName：原因码的英文名（日志与单测共用）。不认识的值返回 "unknown"。
const char *RkgVrrCalcCapsReasonName(uint32_t Reason);

// ---- 最长帧与当前行 ---------------------------------------------------------------------------------------------------
// VtotalMax：最长帧的总行数 = floor(像素时钟 kHz × 10^6 / (htotal × 最低频率毫赫兹))，夹到 [Vnom, 8191]。
// 名义刷新率高于链路最高频率的情形由调用方判（原因 mode above range），本函数只按最低频率算。
// 任一入参为 0 或 Vnom 超过 8191 时返回 0，调用方按不支持处理。
uint32_t RkgVrrCalcVtotalMax(uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t MinMilliHz);

// AboveRange：名义模式的刷新率（PclkKhz × 10^6 / (Htotal × Vnom)，毫赫兹）高于链路的最高频率时返回 1。
// 可变刷新率只能把帧拉长、不能拉短，模式本身已经超出链路范围时按不支持处理（原因 mode above range）。
// 任一入参为 0 或 MaxMilliHz 为 0（没有最高频率可用）时返回 0。
uint32_t RkgVrrCalcAboveRange(uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t MaxMilliHz);

// VcntPick：两次读 dsp_vcnt 的结果，按 13 位回绕的差不大于 1 时 Ok（可空）置 1，返回后一次读数；
// 否则 Ok 置 0，仍返回后一次读数（调用方重读）。照瑞芯微内核 vop2_read_vcnt 的判据。
uint32_t RkgVrrCalcVcntPick(uint32_t A, uint32_t B, uint32_t *Ok);

// ScanLine：可变模式与固定模式下的扫描行。dsp_vcnt 数的是整帧（帧首为 0），DXGK 要的是场有效区内的行号：
//   当前行在场有效区内（VactSt 起、共 ActiveLines 行）：行号 = 当前行 - VactSt，不置消隐；
//   其余情形（垂直同步与前后肩，含拉长的那一段）：行号报最后一个有效行，置消隐。
// DXGKARG_GETSCANLINE 的扫描行范围是 0～有效高−1，与 RkgDispCalcScanLine 的消隐规则相同。
// ActiveLines 为 0 时返回 0（没有可报的行），两个输出清零；其余返回 1。ScanLine 或 InVerticalBlank 为空时返回 0。
uint32_t RkgVrrCalcScanLine(uint32_t Vcnt, uint32_t VactSt, uint32_t ActiveLines, uint32_t *ScanLine,
                            uint32_t *InVerticalBlank);

// ---- 不撕裂立即翻页 ---------------------------------------------------------------------------------------------------
// NoTear：可变模式下翻页之后按当前行 Line 决定这一帧的总行数。照 d3dkmddi.h 的 FlipImmediateNoTearing 三条规则：
//   Line + Guard <= Vnom：写 Vnom（还在有效区或名义消隐内，这一帧在名义长度结束）；
//   Line + Guard <  VtotalMax：写 Line + Guard（在拉长的前肩里，Guard 行之后结束）；
//   否则：不写（这一帧本就在 VtotalMax 结束）。
// 返回 RKG_VRR_WRITE_*；写时 Vtotal（可空）给要写的值。写入值总是 Vnom 或"当前行 + Guard"，不小于当前行。
uint32_t RkgVrrCalcNoTear(uint32_t Line, uint32_t Vnom, uint32_t VtotalMax, uint32_t Guard, uint32_t *Vtotal);

// 第 3 版翻页的平面标志（d3dkmddi.h 的 DXGK_PLANE_SPECIFIC_INPUT_FLAGS 的 Value）：bit0 平面开着、bit5 不撕裂
// 立即翻页。纯函数只看位值，不包含 WDK 头；第 1 版的普通翻页与多平面翻页没有这一位。
#define RKG_VRR_PLANE_ENABLED     0x00000001u
#define RKG_VRR_PLANE_NO_TEAR     0x00000020u

// PlaneNoTear：这一笔翻页的平面标志里有没有"不撕裂立即翻页"：任一开着的平面带这一位即成立。
// 系统只对支持可变刷新率的驱动发这一位，因此它成立就表示系统要这一帧尽快上屏。Flags 为空或 Count 为 0 时返回 0。
// Flags 是各平面标志的 Value 数组（每平面一项），返回值 1 = 成立、0 = 不成立。
uint32_t RkgVrrCalcPlaneNoTear(const uint32_t *Flags, uint32_t Count);

// Write：帧长引擎唯一写函数 RkgDispVrrWriteVtotal 的判定，单独写成纯函数以便单测。
// 不写的情形：Stale 不为 0（模式写组进行中或名义时序未知）、Vnom 为 0、Vtotal 小于 Vnom 或大于 8191、
// Line 超出 13 位、Line + Guard 大于 Vtotal（写下去会比当前行还短，TRM 没有写这种行为）。
// 写的情形：Word（可空）= Vtotal << 16 | bit15 立即生效 | 场同步结束行的低 13 位（VsEnd）。
// 返回 RKG_VRR_WRITE_*。
uint32_t RkgVrrCalcWrite(uint32_t Stale, uint32_t Line, uint32_t Vnom, uint32_t Vtotal, uint32_t VsEnd, uint32_t Guard,
                         uint32_t *Word);

// Note：把一组名义时序与链路能力合成引擎要记的状态，单独写成纯函数以便单测（三个目标共用，DP 目标没有区别）。
// 返回 RKG_VRR_NOTE_*；Out（可空）只在返回 BAD_TIMING 以外时写。两个 HDMI 与一个 DP 目标的名义时序都按这套判：
//   BAD_TIMING：像素时钟、htotal 或总行数不可用（0，或总行数超过 8191）→ Stale = 1，Vnom、VtotalMax 写 0。
//   NOT_CAPABLE：链路不支持可变刷新率（开关 0、HDMI、没有 MSA、EDID 不成立）→ VtotalMax = Vnom。
//   ABOVE_RANGE：名义模式的刷新率高于链路最高频率 → VtotalMax = Vnom。
//   OK：VtotalMax 按链路最低频率算（RkgVrrCalcVtotalMax，夹到 [Vnom, 8191]）。
// 记下时 Mode = NOMINAL、Stale = 0：引擎本身不改刷新率，拉长与固定交给翻页与帧开始那两步。
#define RKG_VRR_NOTE_OK               0u
#define RKG_VRR_NOTE_NOT_CAPABLE      1u
#define RKG_VRR_NOTE_ABOVE_RANGE      2u
#define RKG_VRR_NOTE_BAD_TIMING       3u

typedef struct _RKG_VRR_NOTE_STATE {
  uint32_t Vnom;                               // 名义一帧的总行数
  uint32_t VtotalMax;                          // 最长帧的总行数（= Vnom 表示不拉长）
  uint32_t Mode;                               // RKG_VRR_MODE_*
  uint32_t Stale;                              // 1 = 时序不可用，引擎不写
} RKG_VRR_NOTE_STATE, *PRKG_VRR_NOTE_STATE;

uint32_t RkgVrrCalcNote(uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t Capable, uint32_t MinMilliHz,
                        uint32_t MaxMilliHz, RKG_VRR_NOTE_STATE *Out);

// Exit：退出可变模式或固定模式、而这一次没有重写整组时序时的状态（提交 VidPn 的"时序没变"分支、不带不撕裂位的
// 翻页）。提交 VidPn 在时序相同时一笔寄存器都不写，所以寄存器里可能还是拉长的 dsp_vtotal：记下"下一次帧开始写
// Vnom"，同时置 Stale（之后引擎不按模式写，只等这一笔把名义值写回），当前值记成未知。
// Vnom 为 0（还没有名义时序）时 FsWriteValid、FsWrite 为 0。
typedef struct _RKG_VRR_EXIT_STATE {
  uint32_t Mode;                               // RKG_VRR_MODE_*
  uint32_t Stale;                              // 1 = 不按模式写
  uint32_t FsWrite;                            // 帧开始要写下的 dsp_vtotal
  uint32_t FsWriteValid;                       // 1 = 有要写的值
  uint32_t CurVtotal;                          // 0 = 不知道寄存器里现在是多少
} RKG_VRR_EXIT_STATE, *PRKG_VRR_EXIT_STATE;

void RkgVrrCalcExit(uint32_t Vnom, RKG_VRR_EXIT_STATE *Out);

// SameTiming：提交 VidPn 落在"时序没变"的分支（一笔时序寄存器都不写）时，引擎对本口做哪一件事。
//   已有名义时序（Vnom 不为 0）：按 Exit 处理，不重记（重记会清掉"下一次帧开始写 Vnom"）。
//   还没有名义时序（Vnom 为 0）：记下本口现在生效的那一条。设备启动后本口的第一次提交就落在这一支时是这种情形：
//   第一个口沿用固件的 2160p 时序、源是 1080p，只重写图层。此前引擎没有写过本口的总行数，寄存器里就是名义值。
//   不记的话本口一直没有名义时序：引擎不写，周期帧通知也算不出比较行。
#define RKG_VRR_SAME_EXIT 0u
#define RKG_VRR_SAME_NOTE 1u
uint32_t RkgVrrCalcSameTiming(uint32_t Vnom);

// Flip：一笔翻页写完扫描地址与总行数提交之后，本口的模式与帧长怎么变。
//   Extendable：1 = 本口可以拉长（最长帧大于名义帧长）。链路不支持可变刷新率、名义模式高于链路范围、还没有名义时序
//     这三种情形最长帧等于名义帧长，这样的口不离开名义模式，这里什么都不做（返回 0）。
//   Duration：这一笔翻页的呈现时长（100 ns）。DurationOk 为 1 且选中项是固定的可达帧长时本口固定成那一帧长，
//     记下"下一次帧开始写入"；D 为 0、选中项等于名义帧长或 DurationOk 为 0（本源有目标不支持、复制时
//     各目标时序不同）时按没有时长处理。不撕裂位同时成立时以固定为准（固定帧长比名义帧长省电，
//     下一帧开始就生效）。
//   NoTear：这一笔翻页有开着的平面带"不撕裂立即翻页"（RkgVrrCalcPlaneNoTear）。成立时本口进入可变模式，并按
//     RkgVrrCalcNoTear 给出这一笔要立刻写下的总行数；同时记下"下一次帧开始写最长帧"，下一帧又从最长帧开始等翻页。
//   其余情形（D 为 0 或按 0 处理、又没有不撕裂位）：模式改名义、置"过期"位、记下"下一次帧开始写 Vnom"。
// Line 是写完扫描地址之后读到的当前行。
#define RKG_VRR_WHY_NONE        0u
#define RKG_VRR_WHY_NOTEAR      1u   // 不撕裂立即翻页：进入可变模式
#define RKG_VRR_WHY_PLAIN       2u   // 普通翻页：退出可变模式，下一次帧开始写回名义值
#define RKG_VRR_WHY_COMMIT      3u   // 提交 VidPn 或清空点把模式改回名义
#define RKG_VRR_WHY_DURATION    4u   // 呈现时长：固定成可达帧长，或从固定帧长回到名义
#define RKG_VRR_WHY_COUNT       5u

typedef struct _RKG_VRR_FLIP_IN {
  uint32_t Extendable;                         // 1 = 最长帧大于名义帧长
  uint32_t Mode;                               // 这一笔之前的模式
  uint32_t Vnom;
  uint32_t VtotalMax;
  uint32_t NoTear;                             // 1 = 有开着的平面带不撕裂立即翻页
  uint32_t Duration;                           // 这一笔的呈现时长（100 ns，0 = 系统没有指定）
  uint32_t DurationOk;                         // 1 = 本源每个目标都支持可变刷新率且时序相同
  uint32_t PclkKhz;                            // 本口的像素时钟（kHz）
  uint32_t Htotal;                             // 本口一行的总像素数
  uint32_t Line;                               // 写完之后读到的当前行
} RKG_VRR_FLIP_IN;

typedef struct _RKG_VRR_FLIP_STATE {
  uint32_t Mode;                               // 这一笔之后的模式
  uint32_t Changed;                            // 1 = 模式与 In->Mode 不同
  uint32_t Why;                                // RKG_VRR_WHY_*，日志里的原因
  uint32_t Exit;                               // 1 = 按退出的状态改：置"过期"位、当前值记成未知
  uint32_t Write;                              // RKG_VRR_WRITE_*：这一笔之后立刻要写的总行数
  uint32_t Vtotal;                             // Write 为 VALUE 时是写入值
  uint32_t Arm;                                // 1 = 记下"帧开始要写" FsWrite
  uint32_t FsWrite;
  uint32_t K;                                  // 固定帧长选中的 k（只用于日志；其余情形为 0）
} RKG_VRR_FLIP_STATE;

// 返回 1 = 本口可以拉长、结果写在 Out（模式可能没变）；0 = 不可拉长，Out 的所有字段写 0（调用方不改状态）。
// In 或 Out 为空时返回 0，Out 一个字段都不写。
uint32_t RkgVrrCalcFlip(const RKG_VRR_FLIP_IN *In, RKG_VRR_FLIP_STATE *Out);

// 模式与原因的英文名（日志与单测共用）。不认识的值返回 "unknown"。
const char *RkgVrrCalcModeName(uint32_t Mode);
const char *RkgVrrCalcWhyName(uint32_t Why);

// ---- 呈现时长 ---------------------------------------------------------------------------------------------------------
// 回答的种类：NOMINAL 是名义帧长（等于 Vnom），FIXED 是固定的可达帧长，UNSUPPORTED 是没有可达帧长。
#define RKG_PDUR_NOMINAL        0u
#define RKG_PDUR_FIXED          1u
#define RKG_PDUR_UNSUPPORTED    2u

// 不支持的原因码：0 = 支持。查询码把它填进 RKG_PRESENT_DURATION_QUERY.Reason，翻页日志行写对应的英文名。
// 码与名字的对照只在 RkgVrrCalcPdurReasonName 写一处，用户态与文档都按它。
#define RKG_PDUR_REASON_OK                 0u   // 支持
#define RKG_PDUR_REASON_DURATION_MAX       1u   // 系统发来 DURATION_MAX，按 0 处理
#define RKG_PDUR_REASON_TARGET_NOT_CAPABLE 2u   // 本源有目标不支持可变刷新率
#define RKG_PDUR_REASON_CLONE_DIFFERS      3u   // 复制模式下各目标的时序不同
#define RKG_PDUR_REASON_NO_TIMING          4u   // 本源的某个目标还没有名义时序
#define RKG_PDUR_REASON_NO_DURATION        5u   // 可达集合里没有与 D 相邻的项
#define RKG_PDUR_REASON_COUNT              6u

// 原因码的英文名（查询码的日志行、翻页日志行与单测共用）。不认识的值返回 "unknown"。
const char *RkgVrrCalcPdurReasonName(uint32_t Reason);

// 源判定：本源接的每个目标是否都支持可变刷新率，复制时各目标的时序是否相同。只有三者都成立才有可达帧长：
// 呈现时长靠拉长或缩短一帧的总行数实现，链路不支持时改帧长会让显示器重新同步。
// 支持时输出一份时序（取本源的第一个目标）供 RkgVrrCalcDuration 用；不支持时 Reason 写原因码。
// 判定次序：位图为空或含目标号以外的位 → NO_TIMING；任一目标不 Capable → TARGET_NOT_CAPABLE；
// 任一目标还没有名义时序 → NO_TIMING；各目标的像素时钟、htotal、总行数、最长帧不全等 → CLONE_DIFFERS。
typedef struct _RKG_PDUR_TARGET_IN {
  uint32_t Capable;                            // 1 = 这个目标的链路支持可变刷新率
  uint32_t Stale;                              // 1 = 这个目标还没有名义时序
  uint32_t PclkKhz;
  uint32_t Htotal;
  uint32_t Vnom;
  uint32_t VtotalMax;
} RKG_PDUR_TARGET_IN;

typedef struct _RKG_PDUR_SRC_IN {
  uint32_t          Targets;                   // 本源接的目标位图（bit t = 目标 t）
  RKG_PDUR_TARGET_IN Target[RKG_PDUR_TARGETS];
} RKG_PDUR_SRC_IN;

typedef struct _RKG_PDUR_SRC {
  uint32_t Supported;                          // 1 = 可以回答可达时长
  uint32_t Reason;                             // RKG_PDUR_REASON_*
  uint32_t PclkKhz;                            // 基准目标的时序（Supported 为 0 时全写 0）
  uint32_t Htotal;
  uint32_t Vnom;
  uint32_t VtotalMax;
} RKG_PDUR_SRC;

// 返回 1 = 本源可以回答可达时长，Out 写时序与 Reason = OK；0 = 不可以，Out 的时序写 0、Reason 写原因码。
// In 或 Out 为空时返回 0，Out 一个字段都不写。
uint32_t RkgVrrCalcPdurSource(const RKG_PDUR_SRC_IN *In, RKG_PDUR_SRC *Out);

// 可达帧长集合是 { k × v × htotal × 10000 / 像素时钟 kHz 四舍五入 : k = 1～4, v ∈ [Vnom, VtotalMax] }，
// 单位 100 ns。Smaller 是不大于 D 的最大值（没有为 0），Larger 是不小于 D 的最小值（没有为 0），
// K、Vtotal 是与 D 最接近的那一项（相等时取较小的 K）。Kind 为 NOMINAL 时 K 写选中的 k、Vtotal 写 Vnom，
// D = 0 与 DURATION_MAX 都按 0 处理（Kind = NOMINAL、K = 0、Smaller、Larger 都是 0）。
typedef struct _RKG_PDUR_RESULT {
  uint32_t Kind;                               // RKG_PDUR_*
  uint32_t Smaller;
  uint32_t Larger;
  uint32_t K;
  uint32_t Vtotal;
} RKG_PDUR_RESULT, *PRKG_PDUR_RESULT;

// Duration：按上面的集合回答可达帧长。Out 为空时返回 0 且不写。D = 0 与 DURATION_MAX 写 NOMINAL、K = 0 并
// 返回 1，不看其它入参。其余情形下像素时钟、htotal、Vnom 为 0 或 VtotalMax 小于 Vnom 时写 UNSUPPORTED 并返回 0。
// 没有可达项时 Kind = UNSUPPORTED、K = 0、Vtotal 写 Vnom、两个回答写 0。其余情形返回 1。
uint32_t RkgVrrCalcDuration(uint32_t D, uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t VtotalMax,
                            RKG_PDUR_RESULT *Out);

// ---- 周期帧通知 -------------------------------------------------------------------------------------------------------
// CalcLine：把系统给的 Time（100 ns，VSync 之前的偏移）换成行标志的比较行。
//   lines = ceil(Time × 像素时钟 kHz / (htotal × 10000))；lines > Vnom 时拒绝（Time 长于一帧）；
//   Line = (FsLine + Vnom - lines) mod Vnom。
// FsLine 是本口帧开始（场）中断触发时的当前行，还没有读到时取 0。成功时返回 1，Reason（可空）写 NULL；
// 拒绝时返回 0，Line 不写，Reason 写英文原因（调用方写日志）。
uint32_t RkgPfnCalcLine(uint32_t TimeHns, uint32_t PclkKhz, uint32_t Htotal, uint32_t Vnom, uint32_t FsLine,
                        uint32_t *Line, const char **Reason);

// CalcFsMoved：这一帧读到的帧开始行 New 相对上一次用的值 Old 动了没有（1 = 动了，要重写日志或重算比较行）。
// 中断触发到读当前行之间隔着不定的一小段时间，行时间短的时序上读数会在相邻两行之间来回（2160p60 一行约 7.4 µs，
// 开发板上读到 0 与 1 交替）。相差不超过一行不算动；差按总行数 Vnom 回绕（第 0 行与最后一行相邻），Vnom 为 0 时
// 不回绕。Old 为 RKG_PFN_FS_UNSET（还没有值）时一律算动。
#define RKG_PFN_FS_UNSET 0xFFFFFFFFu
uint32_t RkgPfnCalcFsMoved(uint32_t Old, uint32_t New, uint32_t Vnom);

// CalcHandle：表下标 → 句柄（魔数 | 下标）。CalcHandleIndex：句柄 → 下标，魔数不符或下标不小于表长时返回 0。
// 毁通知与 ISR 都不解引用系统给的句柄，只按编码查表。
uint32_t RkgPfnCalcHandle(uint32_t Index);
uint32_t RkgPfnCalcHandleIndex(uint32_t Handle, uint32_t *Index);

// ---- 内核一侧的帧长引擎（dispout_vrr.c） -----------------------------------------------------------------------------
// 本头只放纯函数与纯类型：主机单测在用户态编译它，不能出现 BOOLEAN、VOID 与内核类型。内核一侧的原型与清空点的
// 原因码在 dispout_vrr_k.h，由 dispout.h 包含。
