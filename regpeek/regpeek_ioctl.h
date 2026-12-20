// regpeek_ioctl.h：只读寄存器读取驱动 rk3588regpeek.sys 的接口契约——符号链接名、IOCTL 号、请求与回复的布局、
// 拒绝原因码。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HLP-DIAG
//
// 内核（regpeek/rk3588regpeek.c）与工具（tools/regpeek.ps1 按本文件的数值解码）共用；本文件不含内核头，
// 主机单测（test/hosttest_regpeek.c）也包含它，用来核对结构大小与偏移。
// 结构只追加、不改已有字段：改动任何布局时把 REGPEEK_REPLY_VERSION 加 1，并同时改 tools/regpeek.ps1。
#pragma once

// ---- 定宽整数：用户态用 <stdint.h>；内核态（WDK 的 km/crt 里没有 stdint.h）用编译器内建类型 ------------------------
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(REGPEEK_HAVE_STDINT_TYPES)
#    define REGPEEK_HAVE_STDINT_TYPES 1
typedef unsigned char      uint8_t;
typedef unsigned short     uint16_t;
typedef unsigned int       uint32_t;
typedef unsigned long long uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// ---- 设备路径 -------------------------------------------------------------------------------------------------------
// 驱动在 AddDevice 里建同名的设备对象与符号链接。脚本用 CreateFileW 打开 L"\\\\.\\RK3588REGPEEK"；
// 设备对象的安全描述符只给 SYSTEM 与 Administrators（见 rk3588regpeek.inf 的 Security 项与驱动里的 SDDL）。
#define REGPEEK_DEVICE_PATH       "\\\\.\\RK3588REGPEEK"
#define REGPEEK_SYMBOLIC_LINK     "\\??\\RK3588REGPEEK"
#define REGPEEK_DEVICE_NAME       "\\Device\\RK3588REGPEEK"
#define REGPEEK_HARDWARE_ID       "Root\\RK3588REGPEEK"

// ---- IOCTL 号 -------------------------------------------------------------------------------------------------------
// 一个请求，只读：取一段 32 位寄存器的值。
//   CTL_CODE(FILE_DEVICE_UNKNOWN(0x22), 0x900, METHOD_BUFFERED(0), FILE_ANY_ACCESS(0)) = 0x00222400
// 访问控制靠设备对象的安全描述符；ioctl 本身不再分权限。驱动没有写入口：其余请求一律拒绝。
#define REGPEEK_IOCTL_READ        0x00222400u  // 入参：REGPEEK_READ_IN；出参：REGPEEK_REPLY

// ---- 契约版本与驱动版本 ---------------------------------------------------------------------------------------------
// 驱动版本只在出包脚本写的头 regpeekversion.h 里（tools\build-regpeek.ps1 每次出包改写）：.rc 的版本资源与包内
// INF 的 DriverVer 都取它。不经过出包脚本的编译（主机单测 test/hosttest_regpeek.c 只包含本文件）用下面的缺省值
// 0.1.0.0，使主机单测不依赖生成的头。
#define REGPEEK_REPLY_VERSION     1u           // REGPEEK_REPLY 的布局版本
#ifndef REGPEEK_DRIVER_VERSION
#define REGPEEK_DRIVER_VERSION    0x00010000u  // 0.1.0.0
#endif
#define REGPEEK_MAX_WORDS         64u          // 一次请求最多的 32 位字数
#define REGPEEK_CHECK_COUNT       7u           // 读 HDMI 控制器前的判定项数（regpeek_calc.h 的表）

// ---- 请求 -----------------------------------------------------------------------------------------------------------
// 物理地址 4 字节对齐，Count 个 32 位字整段落在一个窗口内（窗口表见 regpeek_calc.h）。
typedef struct _REGPEEK_READ_IN {
  uint64_t PhysicalAddress;   // 第一个字的物理地址
  uint32_t Count;             // 1～REGPEEK_MAX_WORDS
  uint32_t Reserved;          // 0
} REGPEEK_READ_IN;            // 16 字节

// ---- 回复 -----------------------------------------------------------------------------------------------------------
// 结果码。拒绝也按 STATUS_SUCCESS 完成，原因与判定用的寄存器值在回复里；只有缓冲长度与请求类型不对时才返回失败状态。
#define REGPEEK_RESULT_OK         0u   // Values 里是读到的 Count 个字
#define REGPEEK_RESULT_REFUSED    1u   // 没有读目标窗口；Reason 与 Checks 说明原因

// 拒绝原因码。数值进回复的 Reason 字段，名字由脚本按 RegpeekReasonName 的同一份表打出来。
#define REGPEEK_REFUSE_NONE              0u  // 没有拒绝
#define REGPEEK_REFUSE_INPUT_LENGTH      1u  // 入参短于 REGPEEK_READ_IN
#define REGPEEK_REFUSE_IRQL              2u  // 调用不在 PASSIVE_LEVEL，不能映射物理内存
#define REGPEEK_REFUSE_COUNT             3u  // Count 为 0 或超过 REGPEEK_MAX_WORDS
#define REGPEEK_REFUSE_UNALIGNED         4u  // 地址不是 4 字节对齐
#define REGPEEK_REFUSE_OUTSIDE           5u  // 地址不在任何窗口内
#define REGPEEK_REFUSE_CROSS             6u  // 整段跨出窗口末尾
#define REGPEEK_REFUSE_MAP_FAILED        7u  // MmMapIoSpaceEx 返回 NULL
#define REGPEEK_REFUSE_PD_VO1            8u  // PMU1_STATUS 的 PD_VO1 状态位不是 1
#define REGPEEK_REFUSE_VO1_NOT_IDLE      9u  // PMU1_IDLE 的 VO1 空闲位不是 0
#define REGPEEK_REFUSE_VO1_CLK_GATED     10u  // CLKGATE_CON59 的 bit2、bit4、bit9 有一位不是 0
#define REGPEEK_REFUSE_HDMITX0_CLK_GATED 11u  // CLKGATE_CON60 的 bit11 不是 0
#define REGPEEK_REFUSE_HDMITX1_CLK_GATED 12u  // CLKGATE_CON61 的 bit2 不是 0
#define REGPEEK_REFUSE_HDMITX0_IN_RESET  13u  // SOFTRST_CON60 的 bit11 不是 0
#define REGPEEK_REFUSE_HDMITX1_IN_RESET  14u  // SOFTRST_CON61 的 bit2 不是 0
#define REGPEEK_REFUSE_OUTPUT_TOO_SMALL  15u  // 出参短于 REGPEEK_REPLY，没有可写回复的位置，只记调试输出与计数
#define REGPEEK_REFUSE_HDMI_NO_READ      16u  // 整段覆盖 HDMI 控制器里不读的偏移（regpeek_calc.h 的名单）；CheckCount 为 0
#define REGPEEK_REFUSE_HDMI_CLOCKS_OFF   17u  // 整段越过 CMU_STATUS，而 CMU_STATUS 的 bit1、bit3、bit5、bit7 有一位不是 0；
                                              // CheckCount 为 7（七项都已满足），CMU_STATUS 的读数只在调试输出里
#define REGPEEK_REFUSE_I2S_HCLK_GATED    18u  // I2S 窗口：本控制器的 HCLK 门关（I2S5 为 CLKGATE_CON62 bit12，
                                              // I2S6 为 CLKGATE_CON63 bit3）；CheckCount 为 3，读数只在调试输出里
#define REGPEEK_REFUSE_I2S_IN_RESET      19u  // I2S 窗口：本控制器的 HCLK 域在复位中（I2S5 为 SOFTRST_CON62 bit12，
                                              // I2S6 为 SOFTRST_CON63 bit3）；CheckCount 为 3，读数只在调试输出里
#define REGPEEK_REFUSE_UDPHY_CLK_GATED   20u  // USB-DP PHY0 的 PMA 窗口：CLKGATE_CON02 bit8（clk_usbdp_phy0_immortal）或
                                              // CLKGATE_CON72 bit2（pclk_usbdpphy0）不是 0；CheckCount 为 0，读数只在调试输出里
#define REGPEEK_REFUSE_UDPHY_IN_RESET    21u  // USB-DP PHY0 的 PMA 窗口：SOFTRST_CON02 bit11（PCS 的 APB 复位）或
                                              // SOFTRST_CON72 bit2（PMA 的 APB 复位）不是 0；CheckCount 为 0，读数只在调试输出里
#define REGPEEK_REFUSE_KIND_COUNT        22u

// 判定项的一份记录：这一项读了哪个地址、掩掉哪些位、要求什么值、读到什么。
typedef struct _REGPEEK_CHECK {
  uint32_t Index;     // 判定项下标 0～REGPEEK_CHECK_COUNT-1，与 regpeek_calc.h 的表同序
  uint32_t Address;   // 寄存器物理地址
  uint32_t Value;     // 读到的原值
  uint32_t Mask;      // 参与判定的位
  uint32_t Want;      // 这些位要求的取值
} REGPEEK_CHECK;      // 20 字节

typedef struct _REGPEEK_REPLY {
  uint32_t Size;               // sizeof(REGPEEK_REPLY)
  uint32_t Version;            // REGPEEK_REPLY_VERSION
  uint32_t Result;             // REGPEEK_RESULT_*
  uint32_t Reason;             // REGPEEK_REFUSE_*，Result 为 OK 时是 REGPEEK_REFUSE_NONE
  uint32_t Address;            // 请求的第一个字的物理地址（窗口都在 4 GiB 以下，高 32 位恒为 0）
  uint32_t Count;              // 请求的字数
  uint32_t ReadCount;          // Values 里有效的字数；拒绝时为 0
  uint32_t CheckCount;         // Checks 里有效的项数：HDMI 窗口最多 7，I2S 窗口最多 3（判定表前三项），
                               // 读的是 CRU、PMU1 或 USB-DP PHY0 的 PMA 时为 0
  uint32_t Requests;           // 驱动加载以来收到的读请求数（含这一次与所有被拒绝的）
  uint32_t RefusedTotal;       // 其中被拒绝的次数（同一原因只在调试输出里写第一次，之后只计数）
  REGPEEK_CHECK Checks[REGPEEK_CHECK_COUNT];
  uint32_t Values[REGPEEK_MAX_WORDS];
} REGPEEK_REPLY;               // 436 字节
