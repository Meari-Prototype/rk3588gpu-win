// dispout_s3d.h：HDMI 1.4 帧封装与立体主表面的纯函数接口——VSDB 3D 字段、模式能力、输出时序、
//   厂商信息帧、右视图布局核对与两个扫描窗口的几何。
// 文档：DSP-TOP-S3D
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本头不包含 WDK 头、rk3588gpu.h 或 ntddk.h；类型只用定宽整数，主机单测与内核编同一份判定。
// RKG_DISP_EDID_MODE 的完整定义在 dispout_edid.h。这里只前向声明它的结构标签，包含本头不拖入 EDID 解析；
// 调 RkgS3dTiming 的编译单元再包含 dispout_edid.h（它是纯头）。
#pragma once

// 与 rk3588gpu_wddm.h 同一套定宽整数写法：用户态取 <stdint.h>；内核态 km/crt 没有 stdint.h，
// 用编译器内建类型。RKGPU_HAVE_STDINT_TYPES 防止与本项目的契约头重复 typedef。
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

struct _RKG_DISP_EDID_MODE;

// ---- HDMI VSDB 的 3D 能力 -------------------------------------------------------------------------------------------
// RkgS3dVsdbParse 的原因码。NONE 不表示显示器声明了 3D：3D_Present 为 0 的完整块同样回 NONE，
// 是否声明看 RKG_S3D_CAPS.Present。其余值写清第一条让 3D 字段读不出来的边界条件。
#define RKG_S3D_VSDB_REASON_NONE          0u
#define RKG_S3D_VSDB_REASON_BAD_ARG       1u   // Db 或 Out 为空，或 Len 连块头都装不下
#define RKG_S3D_VSDB_REASON_TRUNCATED     2u   // Len 小于块头声明的载荷长度
#define RKG_S3D_VSDB_REASON_SHORT         3u   // 载荷不足 8 字节
#define RKG_S3D_VSDB_REASON_NO_VIDEO      4u   // 字节 8 的 HDMI_Video_Present 为 0
#define RKG_S3D_VSDB_REASON_SHORT_CAPS    5u   // 延迟字节之后装不下两个视频能力字节
#define RKG_S3D_VSDB_REASON_PAST_END      6u   // HDMI_3D_LEN 越过块尾
#define RKG_S3D_VSDB_REASON_SHORT_MULTI   7u   // HDMI_3D_LEN 装不下 3D_Multi_present 声明的字段

// VSDB 里与帧封装有关的结果。FpSvdMask 的第 i 位 = 视频数据块里第 i 个 SVD 可帧封装；
// 必备三条不进这个位图，由 Mandatory 单独表示。Multi 只在 3D_Present 置位时有意义。
typedef struct _RKG_S3D_CAPS {
  uint32_t Present;       // 1 = 3D_Present 置位
  uint32_t Multi;         // 3D_Multi_present 原值（0～3）
  uint32_t Mandatory;     // 1 = 3D_Present 置位，必备三条可帧封装
  uint32_t FpSvdMask;     // bit0～bit15：structure_all × mask 与 2D_VIC_order 指出的帧封装 SVD 序号
  uint32_t Reason;        // RKG_S3D_VSDB_REASON_*
} RKG_S3D_CAPS;

// 不来自 SVD 的模式（DTD）用这个数字当 SvdIndex；位图只有 0～15，序号 16 及以上同样只按必备三条判。
#define RKG_S3D_SVD_NONE                  0xFFFFFFFFu
// 源端能出的最大字符率（kHz）：超过它要 HDMI 2.1 FRL，本模块不实施。
#define RKG_S3D_SOURCE_MAX_KHZ            600000u

// ---- HDMI 厂商信息帧 ------------------------------------------------------------------------------------------------
#define RKG_S3D_VSI_FRAME_PACKING         0u   // video format 2、3D_Structure 0（帧封装）
#define RKG_S3D_VSI_2D_TRAILER            1u   // video format 0：离开 3D 后的 2D 尾随帧
#define RKG_S3D_VSI_FRAME_PACKING_LEN     9u
#define RKG_S3D_VSI_2D_TRAILER_LEN        8u

// ---- 立体主表面布局 -------------------------------------------------------------------------------------------------
// 与 RKG_SURF_PRIV.Flags 的 bit0 同值。写本头一份是为了让纯函数不依赖契约头；契约头另有同名常量。
#define RKG_S3D_SURF_F_STEREO             0x1u
#define RKG_S3D_RIGHT_ALIGN               4096u

// RkgS3dSurfCheck 写进 *Reason 的结论。OK 只在立体位置位且五项布局核对全过时出现；
// NOT_STEREO 表示立体位没置，调用方交回现有的非立体核对。
#define RKG_S3D_SURF_OK                   0u
#define RKG_S3D_SURF_NOT_STEREO           1u
#define RKG_S3D_SURF_BAD_MODIFIER         2u   // 修饰符不是线性（非 0）
#define RKG_S3D_SURF_BAD_ARRAY_SIZE       3u   // ArraySize 不是 2
#define RKG_S3D_SURF_BAD_ALIGNMENT        4u   // RightOffset 不是 4096 的倍数
#define RKG_S3D_SURF_SMALL_OFFSET         5u   // RightOffset 小于行距 × 高
#define RKG_S3D_SURF_ALLOCATION_SHORT     6u   // RightOffset + 行距 × 高 超过分配大小
#define RKG_S3D_SURF_BAD_FLAGS            7u   // Flags 除立体位外还有未知位置位

// ---- 立体翻页的两个窗口 ---------------------------------------------------------------------------------------------
// 结论码。MAIN 是本口桌面窗口；RIGHT 是叠加平面池让出的右视图窗口。RIGHT 关闭时它的地址与矩形清 0。
#define RKG_S3D_WIN_BOTH                  0u   // 立体源：左视图与右视图各扫各的
#define RKG_S3D_WIN_MONO_ON_STEREO        1u   // 立体源上的单视图内容：两个窗口扫同一起点
#define RKG_S3D_WIN_PREFER_RIGHT          2u   // 单目源扫立体分配的右视图
#define RKG_S3D_WIN_LEFT                  3u   // 单目源扫左视图或普通单视图分配
#define RKG_S3D_WIN_TEMPMONO_UNEXPECTED   4u   // 不该出现的 FlipStereoTemporaryMono：两个窗口扫左视图

typedef struct _RKG_S3D_WIN_IN {
  uint32_t SourceStereo;                 // 1 = 本源按帧封装输出
  uint32_t AllocationStereo;             // 1 = 分配带立体位
  uint32_t FlipStereo;                   // 调用要求两个视图一起换
  uint32_t FlipStereoTemporaryMono;      // 调用要求左视图当两个视图（本驱动不应收到）
  uint32_t FlipStereoPreferRight;        // 复制到单目口时取右视图
  uint64_t BaseAddress;                  // 整个分配的起点
  uint64_t RightOffset;                  // 右视图相对 BaseAddress 的字节偏移
  uint32_t Width;                        // 一个视图的有效宽（像素）
  uint32_t Height;                       // 一个视图的有效高（行）
  uint32_t RightLine;                    // 帧封装有效区里右视图的起始行（2D 总行数）
} RKG_S3D_WIN_IN;

typedef struct _RKG_S3D_WINDOW {
  uint32_t Enable;                       // 1 = 这个窗口开
  uint64_t Address;                      // 扫描起点
  uint32_t X;                            // 目标矩形左列（本模块恒 0）
  uint32_t Y;                            // 目标矩形首行：主窗 0，右视图窗 RightLine
  uint32_t Width;
  uint32_t Height;
} RKG_S3D_WINDOW;

typedef struct _RKG_S3D_WIN_OUT {
  RKG_S3D_WINDOW Main;                   // 桌面窗口；单目源只用它
  RKG_S3D_WINDOW Right;                  // 右视图窗口；单目源关闭
  uint32_t Verdict;                      // RKG_S3D_WIN_*
} RKG_S3D_WIN_OUT;

// VsdbParse：Db 指向数据块头字节（标签与长度），Len 是含块头的总长度。返回值与 Out->Reason 相同；
// 任何入口都先把 Out 清 0，解析到哪一步失败就留下已经读出的字段。位图与边界条件照 Linux do_hdmi_vsdb_modes。
uint32_t RkgS3dVsdbParse(const uint8_t *Db, uint32_t Len, RKG_S3D_CAPS *Out);

// ModeFp：判一条逐行 2D 模式能否按帧封装输出。必备三条只按逐行匹配；SVD 位图、链路上限与源端 600 MHz 上限
// 同时满足才返回 1。MilliHz 先四舍五入到整数 Hz 再与 24/50/60 比较（与 Linux drm_mode_vrefresh 的口径相同）。
uint32_t RkgS3dModeFp(const RKG_S3D_CAPS *Caps, uint32_t SvdIndex, uint32_t W, uint32_t H, uint32_t MilliHz,
                      uint32_t Interlaced, uint32_t ClockKhz, uint32_t LinkMaxKhz);

// Timing：由一条 2D 模式得出帧封装的输出时序。除时钟与纵向四值外的字段保持不变；*RightLine 是右视图在
// 有效区里的起始行（2D 总行数），*GapLines 是两个视图之间的有效空白行数（2D 纵向消隐）。参数为空返回 0。
uint32_t RkgS3dTiming(const struct _RKG_DISP_EDID_MODE *In, struct _RKG_DISP_EDID_MODE *Out,
                      uint32_t *RightLine, uint32_t *GapLines);

// VsiPack：在 Buf 里生成一种厂商信息帧，回帧长；Size 不足或 Kind 不认识返回 0，一个字节都不写。
// VsiWords：按控制器 PKT_VSI_CONTENTS 的格式打包：第一个字是类型/版本/长度，载荷从第二个字起小端存放，
// 末尾不足四个字节补 0。缓冲不够返回 0，一个字都不写。
uint32_t RkgS3dVsiPack(uint32_t Kind, uint8_t *Buf, uint32_t Size);
uint32_t RkgS3dVsiWords(const uint8_t *Buf, uint32_t Len, uint32_t *Words, uint32_t Max);

// RightOffset：右视图相对分配起点的字节偏移，⌈行距 × 高 ÷ 4096⌉ × 4096。全用 64 位乘法。
// SurfCheck：立体位没置时写 RKG_S3D_SURF_NOT_STEREO 并返回 0；立体位置位时先拒其余未知 Flags 位，再按
// 修饰符 → ArraySize → 对齐 → 下限 → 上限的顺序核对，合格返回 1 且 *Reason 是 RKG_S3D_SURF_OK。
uint64_t RkgS3dRightOffset(uint32_t Pitch, uint32_t Height);
uint32_t RkgS3dSurfCheck(uint32_t Width, uint32_t Height, uint32_t Pitch, uint64_t Modifier, uint32_t ArraySize,
                         uint32_t Flags, uint64_t RightOffset, uint64_t AllocSize, uint32_t *Reason);

// Windows：按源、分配与三个翻页标志算桌面窗口与右视图窗口。成功返回 1 并填 *Out；In 或 Out 为空返回 0。
// 关闭的窗口地址与矩形为 0。Width/Height 不缩放，左右两个窗口只在目标矩形首行与扫描地址上不同。
uint32_t RkgS3dWindows(const RKG_S3D_WIN_IN *In, RKG_S3D_WIN_OUT *Out);

// 三类码的英文名，日志与单测共用；不认识的值返回 "unknown"。
const char *RkgS3dVsdbReasonName(uint32_t Reason);
const char *RkgS3dSurfReasonName(uint32_t Reason);
const char *RkgS3dWinVerdictName(uint32_t Verdict);
