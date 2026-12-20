// usbc_ioctl.h：连接器驱动 rk3588usbc.sys 的诊断接口契约——设备接口 GUID、五个 IOCTL 号、状态、日志、轨迹与两个快照的布局。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 内核（usbc/device.c、usbc/diag.c）与工具（tools/usbcdiag.ps1 按本文件的数值解码）共用。本文件不含内核头，
// 主机单测（test/hosttest_usbc.c）也包含它，用来核对结构大小与偏移。
// 结构只追加、不改已有字段：改动任何布局时把 USBC_STATE_VERSION 加 1，并同时改 tools/usbcdiag.ps1。
#pragma once

// ---- 定宽整数：用户态用 <stdint.h>；内核态（WDK 的 km/crt 里没有 stdint.h）用编译器内建类型 ------------------------
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(USBC_HAVE_STDINT_TYPES)
#    define USBC_HAVE_STDINT_TYPES 1
typedef unsigned char  uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int   uint32_t;
#  endif
#else
#  include <stdint.h>
#endif

// ---- 诊断设备接口 ---------------------------------------------------------------------------------------------------
// 设备接口类 GUID {5D0D4A3C-3F1E-4B2A-9C7D-6E1A2B3C4D5E}。内核里在 usbc/diag.c 定义，数值必须与本行相同；
// tools/usbcdiag.ps1 按本行枚举设备。接口在 EvtDriverDeviceAdd 里创建，设备移除时由框架撤销。
#define USBC_DIAG_INTERFACE_GUID_TEXT "{5D0D4A3C-3F1E-4B2A-9C7D-6E1A2B3C4D5E}"

// ---- IOCTL 号 -------------------------------------------------------------------------------------------------------
// 五个请求都是 METHOD_BUFFERED、FILE_ANY_ACCESS。访问控制靠设备对象的安全描述符（INF 的 Security 项：仅 SYSTEM 与
// Administrators）；ioctl 本身不再分权限。
//   CTL_CODE(FILE_DEVICE_UNKNOWN(0x22), 0x800, METHOD_BUFFERED(0), FILE_ANY_ACCESS(0)) = 0x00222000
//   CTL_CODE(FILE_DEVICE_UNKNOWN(0x22), 0x801, METHOD_BUFFERED(0), FILE_ANY_ACCESS(0)) = 0x00222004
//   CTL_CODE(FILE_DEVICE_UNKNOWN(0x22), 0x802, METHOD_BUFFERED(0), FILE_ANY_ACCESS(0)) = 0x00222008
//   CTL_CODE(FILE_DEVICE_UNKNOWN(0x22), 0x803, METHOD_BUFFERED(0), FILE_ANY_ACCESS(0)) = 0x0022200C
//   CTL_CODE(FILE_DEVICE_UNKNOWN(0x22), 0x804, METHOD_BUFFERED(0), FILE_ANY_ACCESS(0)) = 0x00222010
#define USBC_IOCTL_GET_STATE  0x00222000u  // 出参：USBC_STATE
#define USBC_IOCTL_GET_LOG    0x00222004u  // 出参：USBC_LOG_REPLY
#define USBC_IOCTL_GET_FUSB   0x00222008u  // 出参：USBC_FUSB_SNAPSHOT
#define USBC_IOCTL_GET_PHY    0x0022200Cu  // 出参：USBC_PHY_SNAPSHOT
#define USBC_IOCTL_GET_TRACE  0x00222010u  // 出参：USBC_TRACE_REPLY

// ---- 契约版本与驱动版本 ---------------------------------------------------------------------------------------------
// 驱动版本只在生成驱动包的脚本写的头 usbcversion.h 里（tools\build-usbc.ps1 每次生成驱动包改写）：驱动报告的版本（device.c 的
// init 行与 diag.c 的 DriverVersion）、.rc 的版本资源与包内 INF 的 DriverVer 是同一个值，不会各说一个版本。
// 报告版本的源文件先包含 usbcversion.h；不经过生成驱动包的脚本的编译（主机单测 test/hosttest_usbc.c 只包含本文件）用下面
// 的缺省值 0.1.0.0，使主机单测不依赖生成的头。
#define USBC_STATE_VERSION   7u           // USBC_STATE 的布局版本
#ifndef USBC_DRIVER_VERSION
#define USBC_DRIVER_VERSION  0x00010000u  // 0.1.0.0
#endif

// 版本串的四段，按 主.次.修订.生成 排列。日志与状态都从这里取。
#define USBC_VER_MAJOR       ((USBC_DRIVER_VERSION >> 24) & 0xFFu)
#define USBC_VER_MINOR       ((USBC_DRIVER_VERSION >> 16) & 0xFFu)
#define USBC_VER_REVISION    ((USBC_DRIVER_VERSION >> 8) & 0xFFu)
#define USBC_VER_BUILD       (USBC_DRIVER_VERSION & 0xFFu)

// ---- 日志 -----------------------------------------------------------------------------------------------------------
#define USBC_LOG_LINE_MAX    160u         // 一行文本的字节数，含结尾的 0
#define USBC_LOG_RING_LINES  32u          // 环里的行数；日志请求一次最多返回这么多行

typedef struct _USBC_LOG_LINE {
  uint32_t Seq;                       // 序号，从 1 起，按写入顺序递增
  uint32_t Ms;                        // 距驱动加载的毫秒数
  uint32_t Repeat;                    // 这一行之后被省略的重复行数（同一原因的重复只写第一次）
  char     Text[USBC_LOG_LINE_MAX];   // 英文，结尾有 0
} USBC_LOG_LINE;                      // 172 字节

typedef struct _USBC_LOG_REPLY {
  uint32_t Size;                                  // 本回复的字节数（= sizeof(USBC_LOG_REPLY)）
  uint32_t Count;                                 // Lines 里的行数，最老的一行在前
  uint32_t Dropped;                               // 环满时丢弃的行数
  uint32_t Reserved;                              // 0
  USBC_LOG_LINE Lines[USBC_LOG_RING_LINES];
} USBC_LOG_REPLY;

// ---- 轨迹 -----------------------------------------------------------------------------------------------------------
// 轨迹环 256 项，不去重，回绕覆盖最旧的一项。用途：UcmTcpciCx 的内部状态不可见，只能从它发出的请求与收到的告警
// 推出每一步；日志环去重且只有 32 行，没有时间线。它与日志环分开记账，写入与读出都持日志锁。
#define USBC_TRACE_VERSION       1u      // 轨迹布局版本
#define USBC_TRACE_RING_ENTRIES  256u    // 环里的项数；日志请求一次返回这么多项

// 类别（Entry.Kind）。A～D 的内容按类别解释，见 docs/usbc-dp/typec/connector/reference.md。
#define USBC_TRACE_KIND_REQUEST   1u     // 收到的硬件请求
#define USBC_TRACE_KIND_ALERT     2u     // 上报的告警
#define USBC_TRACE_KIND_TX        3u     // 发送
#define USBC_TRACE_KIND_TX_RESULT 4u     // 发送结果
#define USBC_TRACE_KIND_RX        5u     // 接收
#define USBC_TRACE_KIND_CC        6u     // 本驱动改动的 CC 状态
#define USBC_TRACE_KIND_SWITCH    7u     // 5V、VCONN、VBUS 检测、受电的开关
#define USBC_TRACE_KIND_ALT       8u     // 交替模式的通知

// 发送结果（Kind 为 TX_RESULT 时 A 的取值）。
#define USBC_TRACE_TX_SUCCESS   1u
#define USBC_TRACE_TX_FAILED    2u
#define USBC_TRACE_TX_DISCARDED 3u

// 开关对象（Kind 为 SWITCH 时 A 的取值）。
#define USBC_TRACE_SWITCH_VBUS5V     1u
#define USBC_TRACE_SWITCH_VCONN      2u
#define USBC_TRACE_SWITCH_VBUS_DETECT 3u
#define USBC_TRACE_SWITCH_SINK       4u

// 交替模式的通知（Kind 为 ALT 时 A 的取值）。
#define USBC_TRACE_ALT_ENTERED    1u
#define USBC_TRACE_ALT_EXITED     2u
#define USBC_TRACE_ALT_CONFIGURED 3u
#define USBC_TRACE_ALT_HPD        4u
#define USBC_TRACE_ALT_DISPLAY_OUT 5u

typedef struct _USBC_TRACE_ENTRY {
  uint32_t Seq;        // 序号，从 1 起，按写入顺序递增
  uint32_t Ms;         // 距驱动加载的毫秒数
  uint32_t Kind;       // USBC_TRACE_KIND_*
  uint32_t A;
  uint32_t B;
  uint32_t C;
  uint32_t D;
  uint32_t Reserved;   // 0
} USBC_TRACE_ENTRY;    // 32 字节

typedef struct _USBC_TRACE_REPLY {
  uint32_t Size;                                  // 本回复的字节数（= sizeof(USBC_TRACE_REPLY)），8208
  uint32_t Version;                               // USBC_TRACE_VERSION
  uint32_t Count;                                 // Entries 里的项数，最老的一项在前
  uint32_t Dropped;                               // 回绕时覆盖的项数
  USBC_TRACE_ENTRY Entries[USBC_TRACE_RING_ENTRIES];
} USBC_TRACE_REPLY;                                 // 8208 字节

// ---- FUSB302 快照 ---------------------------------------------------------------------------------------------------
// 快照读 FUSB302 的 22 个寄存器：0x01～0x0F 与 0x3C～0x42，按地址顺序排在 Raw 里。0x43 是收发共用的 FIFO 口，
// 读它会取走数据，因此不读。全部只读；其中 0x3E、0x3F、0x42 三个中断寄存器读后清零（ClearedMask 标出）。
// 寄存器与位的定义见 docs/external/fusb302/README.md 的"寄存器"一节。
#define USBC_FUSB_VERSION      1u    // 快照布局版本
#define USBC_FUSB_REG_FIRST    0x01u // 第一段：0x01～0x0F
#define USBC_FUSB_REG_FIRST_N  15u
#define USBC_FUSB_REG_SECOND   0x3Cu // 第二段：0x3C～0x42
#define USBC_FUSB_REG_SECOND_N 7u
#define USBC_FUSB_REG_COUNT    (USBC_FUSB_REG_FIRST_N + USBC_FUSB_REG_SECOND_N)   // 22

// 解码结果的有效位（DecodedMask），一位对应一组字段
#define USBC_FUSB_DECODE_DEVICE_ID  1u   // Decoded.Id、Version、IdOk
#define USBC_FUSB_DECODE_SWITCHES0  2u   // Decoded.Cc1Pu 等八项
#define USBC_FUSB_DECODE_SWITCHES1  4u   // Decoded.PowerRole 等六项
#define USBC_FUSB_DECODE_CONTROL0   8u   // Decoded.HostCur 等四项
#define USBC_FUSB_DECODE_CONTROL2   16u  // Decoded.Mode、Toggle
#define USBC_FUSB_DECODE_STATUS0    32u  // Decoded.BcLevel、Comp、VbusOk
#define USBC_FUSB_DECODE_STATUS1A   64u  // Decoded.TogSs

// 七个寄存器的解码结果。位与取值的含义见 docs/external/fusb302/README.md；值的名称由工具按数值给出，
// 驱动不保存名称，日志与程序输出里的英文名在 tools/usbcdiag.ps1。
typedef struct _USBC_FUSB_DECODED {
  uint32_t Id;          // 0x01 DEVICE_ID 的原值
  uint32_t Version;     // 0x01 的高 4 位
  uint32_t IdOk;        // 1 = 高 4 位为 8（本板开发板实测 0x81）
  uint32_t Cc1Pu;       // 0x02 bit6 CC1_PU_EN（本端在 CC1 上出 Rp）
  uint32_t Cc2Pu;       // 0x02 bit7 CC2_PU_EN
  uint32_t VconnCc1;    // 0x02 bit4 VCONN_CC1
  uint32_t VconnCc2;    // 0x02 bit5 VCONN_CC2
  uint32_t MeasCc1;     // 0x02 bit2 MEAS_CC1（比较器接 CC1）
  uint32_t MeasCc2;     // 0x02 bit3 MEAS_CC2
  uint32_t Cc1Pd;       // 0x02 bit0 CC1_PD_EN（本端在 CC1 上出 Rd）
  uint32_t Cc2Pd;       // 0x02 bit1 CC2_PD_EN
  uint32_t PowerRole;   // 0x03 bit7 POWERROLE
  uint32_t SpecRev;     // 0x03 bit6:5 SPECREV
  uint32_t DataRole;    // 0x03 bit4 DATAROLE
  uint32_t AutoGcrc;    // 0x03 bit2 AUTO_GCRC
  uint32_t TxCc1En;     // 0x03 bit0 TXCC1_EN
  uint32_t TxCc2En;     // 0x03 bit1 TXCC2_EN
  uint32_t HostCur;     // 0x06 bit3:2 HOST_CUR，Rp 电流档
  uint32_t IntMask;     // 0x06 bit5 INT_MASK
  uint32_t TxFlush;     // 0x06 bit6 TX_FLUSH
  uint32_t TxStart;     // 0x06 bit0 TX_START
  uint32_t Mode;        // 0x08 bit2:1 MODE，轮询方式
  uint32_t Toggle;      // 0x08 bit0 TOGGLE
  uint32_t BcLevel;     // 0x40 bit1:0 BC_LVL
  uint32_t Comp;        // 0x40 bit5 COMP
  uint32_t VbusOk;      // 0x40 bit7 VBUSOK
  uint32_t TogSs;       // 0x3D bit5:3 TOGSS，硬件轮询的结果
} USBC_FUSB_DECODED;    // 27 个 32 位字段，108 字节

typedef struct _USBC_FUSB_SNAPSHOT {
  uint32_t Size;         // sizeof(USBC_FUSB_SNAPSHOT)
  uint32_t Version;      // USBC_FUSB_VERSION
  uint32_t RegCount;     // 请求读取的寄存器个数，22
  uint32_t ReadCount;    // 读成功的个数
  uint32_t FailCount;    // 读失败的个数
  uint32_t LastStatus;   // 第一个读失败的寄存器的 NTSTATUS；全部成功为 0
  uint32_t LastReg;      // 第一个读失败的寄存器地址；全部成功为 0
  uint32_t ValidMask;    // bit i = Raw[i] 读到；为 0 的项读出的是 0，不代表寄存器为 0
  uint32_t ClearedMask;  // bit i = 该寄存器读后清零（0x3E、0x3F、0x42）
  uint32_t DecodedMask;  // USBC_FUSB_DECODE_*：哪几组解码有效
  uint8_t  Raw[USBC_FUSB_REG_COUNT];  // 按地址顺序的原值：0x01～0x0F，再 0x3C～0x42
  uint8_t  Reserved[2];               // 0
  USBC_FUSB_DECODED Decoded;
} USBC_FUSB_SNAPSHOT;    // 172 字节

// ---- 组合 PHY0 的只读探测 -------------------------------------------------------------------------------------------
// 探测读 17 个寄存器，按地址顺序排在 Raw 里：CRU 的六个、PMA 的八个、两个 GRF 的三个。全部只读，不写任何寄存器。
// 寄存器、位与读前的前提见 docs/external/rk3588-usbdp-phy/README.md；不读的条件见
// docs/usbc-dp/typec/usbdp-phy/design.md 的 DPA-TC-PHY-PROBE 一节。
#define USBC_PHY_VERSION       1u    // 快照布局版本

// Raw 的下标。前六个在 CRU 与 PMU1，之后八个在 PMA（PHY 基址 +0x8000），最后三个在 GRF。
#define USBC_PHY_RAW_GATE_CON02      0u   // CRU +0x808：bit8 clk_usbdp_phy0_immortal，1 = 门关
#define USBC_PHY_RAW_GATE_CON72      1u   // CRU +0x920：bit2 pclk_usbdpphy0，1 = 门关
#define USBC_PHY_RAW_SOFTRST_CON02   2u   // CRU +0xA08：bit8 init、bit9 cmn、bit10 lane、bit11 pcs_apb，1 = 复位中
#define USBC_PHY_RAW_SOFTRST_CON72   3u   // CRU +0xB20：bit2 pma_apb，1 = 复位中
#define USBC_PHY_RAW_GATE_CON55      4u   // CRU +0x8DC：bit10 pclk_vo0grf，1 = 门关
#define USBC_PHY_RAW_PMU1_STATUS     5u   // PMU1 +0x290：bit17 PD_VO0 上电完成
#define USBC_PHY_RAW_PMA_LANE_MUX    6u   // PMA 0x0288 CMN_LANE_MUX_AND_EN
#define USBC_PHY_RAW_PMA_DP_LINK     7u   // PMA 0x028C CMN_DP_LINK
#define USBC_PHY_RAW_PMA_SSC_EN      8u   // PMA 0x02D0 CMN_SSC_EN
#define USBC_PHY_RAW_PMA_LCPLL       9u   // PMA 0x0350 CMN_ANA_LCPLL_DONE
#define USBC_PHY_RAW_PMA_ROPLL      10u   // PMA 0x0354 CMN_ANA_ROPLL_DONE
#define USBC_PHY_RAW_PMA_DP_RSTN    11u   // PMA 0x038C CMN_DP_RSTN
#define USBC_PHY_RAW_PMA_CDR_LANE0  12u   // PMA 0x0B84 TRSV_LN0_MON_RX_CDR_DONE
#define USBC_PHY_RAW_PMA_CDR_LANE2  13u   // PMA 0x1B84 TRSV_LN2_MON_RX_CDR_DONE
#define USBC_PHY_RAW_USBDP_GRF      14u   // USBDPPHY GRF +0x0004：bit13 low_pwrn、bit14 rx_lfps
#define USBC_PHY_RAW_USB_GRF        15u   // USB GRF +0x001C：bit15:0 usb3otg0_cfg
#define USBC_PHY_RAW_VO0_GRF        16u   // VO0 GRF +0x0000：DP 通道选择、AUX 极性、HPD 模拟位
#define USBC_PHY_RAW_COUNT          17u

// 没有读的块，一位一块。原因写进日志行，也在这里给出。
#define USBC_PHY_SKIP_MAP       0x01u  // 块没有映射成功
#define USBC_PHY_SKIP_PMA_GATE  0x02u  // PMA 的两个时钟门没有都开
#define USBC_PHY_SKIP_PMA_RESET 0x04u  // PMA 的 pma_apb 或 pcs_apb 还在复位
#define USBC_PHY_SKIP_VO0_POWER 0x08u  // PD_VO0 没有上电
#define USBC_PHY_SKIP_VO0_GATE  0x10u  // pclk_vo0grf 的门关

// 解码结果的有效位（DecodedMask），一位对应一组。
#define USBC_PHY_DECODE_PMA     1u  // Decoded 的 Mode、Direction 等取自 PMA
#define USBC_PHY_DECODE_GRF     2u  // Decoded 的 LowPwrn、RxLfps、SuperSpeedPort
#define USBC_PHY_DECODE_VO0     4u  // Decoded 的 VoLaneSelect、VoAuxInverted、VoHpd

// 模式与方向的取值。Mode 由每个 PHY 通道的用途位推出：两个通道给 DP 是 UsbDp2，四个都是 Dp4。
#define USBC_PHY_MODE_NONE      0u  // 未初始化、全部复位或用途位不是两种已知组合
#define USBC_PHY_MODE_USBDP2    1u  // USB3 加 DP 2 通道
#define USBC_PHY_MODE_DP4       2u  // DP 4 通道
#define USBC_PHY_FLIP_NORMAL    0u  // 正插：PHY 通道 0、1 为 USB，2、3 为 DP
#define USBC_PHY_FLIP_FLIP      1u  // 反插：PHY 通道 0、1 为 DP，2、3 为 USB
#define USBC_PHY_FLIP_UNKNOWN   2u  // 纯 DP 或用途位不构成一对，方向不由读数决定

// SuperSpeed 口的状态：按 USB GRF +0x001C 的 bit15:0 判定。
#define USBC_PHY_SS_CLOSED      0u  // 0x1100
#define USBC_PHY_SS_OPEN        1u  // 0x0188
#define USBC_PHY_SS_OTHER       2u  // 其他取值

typedef struct _USBC_PHY_DECODED {
  uint32_t Mode;             // USBC_PHY_MODE_*
  uint32_t Direction;        // USBC_PHY_FLIP_*
  uint32_t DpLanes;          // 用途位为 DP 的 PHY 通道个数
  uint32_t LaneMux;          // 0x0288 的 bit7:4 原值，一位一个 PHY 通道
  uint32_t DpTxEnable;       // 0x0288 的 bit3:0
  uint32_t DpRate;           // 0x028C 的 bit6:5：0 RBR、1 HBR、2 HBR2、3 HBR3
  uint32_t LaneSwap;         // 0x028C 的 bit2
  uint32_t LcpllLocked;      // 0x0350 的 bit7
  uint32_t RopllLocked;      // 0x0354 的 bit1
  uint32_t DpResetReleased;  // 0x038C 的 bit3 与 bit2 都为 1
  uint32_t CdrLane0;         // 0x0B84 的 bit0
  uint32_t CdrLane2;         // 0x1B84 的 bit0
  uint32_t LowPwrn;          // USBDPPHY GRF +0x0004 的 bit13
  uint32_t RxLfps;           // 同上的 bit14
  uint32_t SuperSpeedPort;   // USBC_PHY_SS_*
  uint32_t VoLaneSelect;     // VO0 GRF +0x0000 的 bit7:0：PHY 通道 k 占 [2k+1:2k]
  uint32_t VoAuxInverted;    // 同上的 bit9:8：bit8 输出、bit9 输入
  uint32_t VoHpd;            // 同上的 bit11:10：bit10 选择、bit11 电平
  uint32_t ReuseFirmware;    // 1 = 判定为可沿用固件状态（只记录，不执行任何动作）
} USBC_PHY_DECODED;          // 19 个 32 位字段，76 字节

typedef struct _USBC_PHY_SNAPSHOT {
  uint32_t Size;                        // sizeof(USBC_PHY_SNAPSHOT)
  uint32_t Version;                     // USBC_PHY_VERSION
  uint32_t ReadCount;                   // 读到的寄存器个数
  uint32_t SkippedMask;                 // USBC_PHY_SKIP_*：哪几个块没有读
  uint32_t ValidMask;                   // bit i = Raw[i] 读到
  uint32_t Mapped;                      // 1 = 全部块已映射
  uint32_t Raw[USBC_PHY_RAW_COUNT];     // 按上表的顺序
  uint32_t DecodedMask;                 // USBC_PHY_DECODE_*
  USBC_PHY_DECODED Decoded;             // 解码结果
} USBC_PHY_SNAPSHOT;                    // 172 字节

// ---- 状态 -----------------------------------------------------------------------------------------------------------
// 资源分类的结果：按 CmResourceTypeConnection 的（Class, Type）与 Memory、Interrupt 归到五类。
// Other 记其余描述符的个数（例如设备私有的描述符），不影响判据。
typedef struct _USBC_RES_COUNTS {
  uint32_t I2c;            // Class SERIAL、Type I2C 的连接（FUSB302 所在的 I2C4）
  uint32_t GpioInterrupt;  // CmResourceTypeInterrupt（本设备只有一个，来自 GpioInt）
  uint32_t GpioOutput;     // Class GPIO、Type GPIO_IO 的连接（5V 开关、SBU 偏置）
  uint32_t Memory;         // CmResourceTypeMemory 或 MemoryLarge（组合 PHY0 的窗口）
  uint32_t Other;          // 其余
} USBC_RES_COUNTS;

// 缺项的位掩码，UsbcMissingResources 的返回值
#define USBC_MISSING_I2C       0x01u
#define USBC_MISSING_GPIOINT   0x02u
#define USBC_MISSING_GPIOOUT   0x04u
#define USBC_MISSING_MEMORY    0x08u

// 设备状态
#define USBC_DEVICE_STOPPED    0u  // PrepareHardware 未完成
#define USBC_DEVICE_STARTED    1u  // 资源已分类，启动完成

typedef struct _USBC_STATE {
  uint32_t Size;              // sizeof(USBC_STATE)
  uint32_t Version;           // USBC_STATE_VERSION
  uint32_t DriverVersion;     // 0xMMmmrrbb：主、次、修订、生成
  uint32_t DeviceState;       // USBC_DEVICE_STOPPED 或 USBC_DEVICE_STARTED
  uint32_t ResourcesOk;       // 1 = 四项资源齐；0 = 缺项（Missing 给出哪几项）
  uint32_t Missing;           // USBC_MISSING_* 的位或
  USBC_RES_COUNTS Counts;     // 分类结果
  uint32_t SpbOpen;           // 1 = I2C 目标已打开
  uint32_t SpbOpenAttempts;   // 打开次数（含重试）
  uint32_t SpbOpenFailures;   // 打开失败的次数
  uint32_t SpbLastStatus;     // 最近一次打开失败的 NTSTATUS；从未失败为 0
  uint32_t DiagRequests;      // 收到的诊断请求数
  uint32_t LogLines;          // 写过的日志行数（含被省略的重复）
  uint32_t LogRepeatSkipped;  // 因同一原因而省略的行数
  uint32_t LogDropped;        // 环满丢弃的行数
  uint32_t LogRingCount;      // 环里现有的行数
  uint32_t Reserved[2];       // 0
  uint32_t FusbDeviceId;      // 最近一次快照读到的 DEVICE_ID；还没读到为 0
  uint32_t FusbDeviceIdOk;    // 1 = 高 4 位为 8；0 = 不是或还没读到
  uint32_t FusbSnapshots;     // 完成的快照次数（含个别寄存器失败的）
  uint32_t FusbReadFailures;  // 单个寄存器读失败的累计次数
  // ---- CC 的状态（usbc/alert.c、usbc/tcpci.c） ----
  // 状态字段是"现在"，计数与最近一次的读数供判读用。日志不写这些数，同样的原因只写一行。
  uint32_t FusbAlertsSwallowed; // 快照读到 0x3E、0x3F、0x42 里尚未处理的中断位、转交告警处理的次数
  uint32_t CcPolling;         // 1 = 正在硬件轮询找对端
  uint32_t CcAttached;        // 1 = 有对端
  uint32_t CcDirection;       // 通信用的 CC：0 无、1 CC1、2 CC2
  uint32_t CcPeer;            // 不再使用，恒为 0；对端的类型看 TcpcCcStatus
  uint32_t CcOtherRa;         // 不再使用，恒为 0
  uint32_t CcAttachCount;     // 硬件轮询的结果复核通过、记"有对端"的次数
  uint32_t CcDetachCount;     // 对端离开的次数
  uint32_t CcRecheckRuns;     // 不再使用，恒为 0
  uint32_t CcPeerChanged;     // 不再使用，恒为 0
  uint32_t CcInterrupts;      // 中断回调的次数
  uint32_t CcUnhandled;       // 中断里出现了驱动不处理的位的次数
  uint32_t CcFailures;        // 读写 FUSB302 失败的次数
  uint32_t CcPollRestarts;    // 轮询的结果复核不通过、重新开始轮询的次数
  uint32_t CcAudioAccessories; // 判出音频附件的次数
  uint32_t CcLastStatus;      // 最近一次失败的 NTSTATUS；从未失败为 0
  uint32_t CcLastReg;         // 最近一次失败的寄存器地址；从未失败为 0
  uint32_t CcLastTogSs;       // 最近一次读到的 STATUS1A.TOGSS
  uint32_t CcLastInterruptA;  // 最近一次读到的 0x3E INTERRUPTA（读后清零）
  uint32_t CcLastInterrupt;   // 最近一次读到的 0x42 INTERRUPT（读后清零）
  uint32_t CcLastStatus0;     // 最近一次读到的 0x40 STATUS0
  // ---- 组合 PHY0 的只读探测（usbc/phy_usbdp.c） ----
  // 同样是"现在"的状态加计数：日志不写这些数，同样的原因只写一行。
  uint32_t PhyMapped;         // 1 = PHY 本体与五个固定块都已映射
  uint32_t PhyProbes;         // 探测次数（含没有映射成功的）
  uint32_t PhyMapFailures;    // 映射失败的次数
  uint32_t PhySkippedPma;     // 因时钟门关或复位中而没有读 PMA 的次数
  uint32_t PhySkippedVo0;     // 因 PD_VO0 断电或门关而没有读 VO0 GRF 的次数
  uint32_t PhyReuseFirmware;  // 判定为可沿用固件状态的次数
  uint32_t PhyMode;           // 最近一次解出的模式：USBC_PHY_MODE_*
  uint32_t PhyDirection;      // 最近一次解出的方向：USBC_PHY_FLIP_*
  uint32_t PhyDpLanes;        // 最近一次解出的 DP 通道数
  uint32_t PhyLcpllLocked;    // 1 = LCPLL 锁定
  uint32_t PhyRopllLocked;    // 1 = ROPLL 锁定
  uint32_t PhySuperSpeedPort; // 最近一次解出的 SuperSpeed 口：USBC_PHY_SS_*
  // ---- 端口控制器接口的映射（usbc/tcpci.c、usbc/alert.c），偏移 236 起 ----
  uint32_t TcpcCreated;       // 1 = 端口控制器对象已建立
  uint32_t TcpcStarted;       // 1 = 已交给 UcmTcpciCx 运行
  uint32_t TcpcChipReady;     // 1 = FUSB302 已复位并识别
  uint32_t TcpcRoleControl;   // 最近一次写入的 ROLE_CONTROL
  uint32_t TcpcTcpcControl;   // 最近一次写入的 TCPC_CONTROL（bit0 插头方向）
  uint32_t TcpcPowerControl;  // 最近一次写入的 POWER_CONTROL（bit0 VCONN）
  uint32_t TcpcMessageHeaderInfo;     // 最近一次写入的 MESSAGE_HEADER_INFO
  uint32_t TcpcReceiveDetect;         // 最近一次写入的 RECEIVE_DETECT
  uint32_t TcpcConfigStandardOutput;  // 最近一次写入的 CONFIG_STANDARD_OUTPUT
  uint32_t TcpcCcStatus;      // 最近一次上报的 CC_STATUS
  uint32_t TcpcPresentRp;     // 1 = 有对端时本端出 Rp（供电端）；0 = 出 Rd（受电端）
  uint32_t TcpcVbusDetect;    // 1 = VBUS 检测已打开
  uint32_t TcpcSourcingVbus;  // 1 = 5V 开关已打开
  uint32_t TcpcSinkingVbus;   // 1 = 系统通知本端在受电
  uint32_t TcpcVconn;         // 1 = VCONN 已打开
  uint32_t TcpcRequests;      // 收到的硬件请求数
  uint32_t TcpcRejected;      // 拒绝或失败的硬件请求数
  uint32_t TcpcAlerts;        // 上报的告警条数
  uint32_t TcpcRxMessages;    // 收到的 PD 消息数（不含 GoodCRC）
  uint32_t TcpcTxSuccess;     // 发送成功的次数
  uint32_t TcpcTxFailed;      // 重发用尽的次数
  uint32_t TcpcTxDiscarded;   // 因冲突被丢弃的次数
  uint32_t TcpcHardResetsReceived;    // 收到硬复位的次数
  uint32_t TcpcHardResetsSent;        // 发出硬复位的次数
  uint32_t TcpcVbusRefused;   // 因 VBUS 上已有电压而拒绝开 5V 的次数
  uint32_t TcpcFaults;        // VCONN 过流或过温的次数
  uint32_t TcpcLastIoctl;     // 最近一个硬件请求的 IOCTL 号
  uint32_t TcpcLastInterruptB;        // 最近一次读到的 0x3F INTERRUPTB
  uint32_t TcpcLastStatus1;   // 最近一次读到的 0x41 STATUS1
  // ---- 5V 开关与 SBU 偏置（usbc/vbus.c） ----
  uint32_t GpioVbusOpen;      // 1 = 5V 开关的 GPIO 连接已打开
  uint32_t GpioSbuOpen;       // 1 = SBU 偏置的 GPIO 连接已打开
  uint32_t GpioFailures;      // 打开或写 GPIO 失败的次数
  uint32_t GpioLastStatus;    // 最近一次失败的 NTSTATUS；从未失败为 0
  uint32_t VbusOn;            // 最近一次写进 5V 开关的值
  uint32_t Sbu1;              // 最近一次写进 SBU1 偏置的值
  uint32_t Sbu2;              // 最近一次写进 SBU2 偏置的值
  // ---- 组合 PHY0 的切换（usbc/phy_usbdp.c） ----
  uint32_t PhyCurMode;        // 本驱动认定的当前模式：USBC_PHY_MODE_*
  uint32_t PhyCurFlip;        // 当前方向：USBC_PHY_FLIP_*
  uint32_t PhyCurDpLanes;     // 当前映射提供给 DP 的通道数
  uint32_t PhyReinits;        // 重新初始化的次数
  uint32_t PhyReinitRetries;  // 因 LCPLL 第一次没有锁定而重做的次数
  uint32_t PhyReinitFailures; // 重新初始化失败的次数
  uint32_t PhyU3Disabled;     // 1 = USB3 OTG0 的 SuperSpeed 口被本驱动关闭
  uint32_t PhyCdrLocked;      // 最近一次重新初始化后 USB 接收 CDR 是否锁定
  uint32_t PhyDpPowered;      // 1 = DP 侧已上电
  uint32_t PhyDpRate;         // 当前的 DP 速率档 0～3
  uint32_t PhyDpActiveLanes;  // 当前使用的 DP 通道数
  uint32_t PhyHpdHigh;        // 要写进 VO0 GRF 的 HPD 电平
  uint32_t PhyVoGrfPending;   // 1 = VO0 GRF 不可写时记下的待写标志
  uint32_t PhyFailed;         // 1 = 最近一次切换失败
  uint32_t PhyFailStep;       // 失败的步号：USBC_PHY_STEP_*
  uint32_t PhyFailValue;      // 失败时读到的寄存器值
  // ---- 交替模式与对 GPU 内核驱动的接口（usbc/altmode.c、usbc/dpif.c） ----
  uint32_t AltAttached;       // 1 = 有对端且方向已设
  uint32_t AltOrientation;    // USBC_ORIENTATION_*（usbc_dpif.h）
  uint32_t AltDpEntered;      // 1 = 已进入 DP 交替模式
  uint32_t AltDpConfigured;   // 1 = DP 已配置且组合 PHY 已切到对应的模式
  uint32_t AltPinAssignment;  // USBC_PIN_ASSIGNMENT_*
  uint32_t AltDpLanes;        // DP 通道数
  uint32_t AltHpdHigh;        // 当前 HPD 电平
  uint32_t AltHpdSeq;         // HPD 变化的累计次数
  uint32_t AltIrqHpdSeq;      // IRQ_HPD 的累计次数
  uint32_t AltDisplayOut;     // 1 = 系统通知 DP 输出已打开
  uint32_t AltSubscribers;    // 已登记的事件回调个数
  uint32_t AltEvents;         // 发出的事件次数
  // ---- 发送结果按起始序列计数与轨迹环（usbc/tcpci.c、usbc/alert.c、usbc/diag.c），偏移 492 起 ----
  // 起始序列分 SOP、SOP'、SOP''、硬复位、线缆复位五类。两种调试序列与 BIST 载波模式被拒绝，不计数。
  // 线缆复位没有应答，写完即计成功。总次数仍看上面 TcpcTxSuccess、TcpcTxFailed、TcpcHardResetsSent。
  uint32_t TcpcTxSopSuccess;              // SOP 的发送成功次数
  uint32_t TcpcTxSopFailed;               // SOP 的发送失败次数（重发用尽）
  uint32_t TcpcTxSopPrimeSuccess;         // SOP' 的发送成功次数
  uint32_t TcpcTxSopPrimeFailed;          // SOP' 的发送失败次数
  uint32_t TcpcTxSopDoublePrimeSuccess;   // SOP'' 的发送成功次数
  uint32_t TcpcTxSopDoublePrimeFailed;    // SOP'' 的发送失败次数
  uint32_t TcpcTxHardResetSuccess;        // 硬复位发出并报完成的次数
  uint32_t TcpcTxHardResetFailed;         // 硬复位重发用尽的次数
  uint32_t TcpcTxCableResetSuccess;       // 线缆复位写进 FIFO 的次数
  uint32_t TcpcTxCableResetFailed;        // 线缆复位写不进 FIFO 的次数
  uint32_t TcpcTraceCount;                // 轨迹环写过的项数
  uint32_t TcpcTraceDropped;              // 轨迹环满时覆盖的项数
  // ---- 最近一次接入的结论（usbc/altmode.c），偏移 540 起 ----
  // 每次接上写一行结论（日志环与这里同一组字段），从检测到结论的用时、CC 与方向、PD 合约、
  // DP 交替模式与结果都在这一组里。字段只由驱动在接入期间改写，读回的是最近一次结论。
  uint32_t ConnectOutcome;    // USBC_CONNECT_*：ready 或 not ready
  uint32_t ConnectStep;       // 不是 ready 时停在哪一步：USBC_CONNECT_STEP_*
  uint32_t ConnectCc;         // 接入时通信用的 CC：0 无、1 CC1、2 CC2
  uint32_t ConnectOrientation; // USBC_ORIENTATION_*
  uint32_t ConnectPresentRp;  // 1 = 本端出 Rp（供电端）；0 = 出 Rd（受电端）
  uint32_t ConnectElapsedMs;  // 从检测到结论的毫秒数
  uint32_t ConnectVoltageMv;  // PD 合约的电压；ConnectPdValid 为 0 时无意义
  uint32_t ConnectCurrentMa;  // PD 合约的执行电流；ConnectPdValid 为 0 时无意义
  uint32_t ConnectPdValid;    // 1 = 收到了对端对源能力的请求，电压与电流已解出
  uint32_t ConnectDpEntered;  // 1 = 进入了 DP 交替模式
  uint32_t ConnectPinAssignment;  // USBC_PIN_ASSIGNMENT_*
  uint32_t ConnectLanes;      // DP 通道数
  uint32_t ConnectPhyFailStep;    // 方向设置失败时的步号：USBC_PHY_STEP_*
  uint32_t ConnectPhyFailValue;   // 方向设置失败时读到的寄存器值
  uint32_t ConnectTimeMs;     // 结论的时刻，距驱动加载的毫秒数
  uint32_t ConnectCount;      // 写出过的结论条数
} USBC_STATE;   // 151 个 32 位字段，604 字节

// 组合 PHY 切换失败的步号（USBC_STATE.PhyFailStep 与 RK3588USBC_DP_STATE.PhyLastStep）。
#define USBC_PHY_STEP_NONE        0u  // 没有失败
#define USBC_PHY_STEP_MAP         1u  // 寄存器没有映射
#define USBC_PHY_STEP_CLOCK       2u  // PHY 的时钟门关着，不能访问 PMA
#define USBC_PHY_STEP_LCPLL       3u  // LCPLL 两次都没有锁定
#define USBC_PHY_STEP_ROPLL       4u  // ROPLL 没有锁定
#define USBC_PHY_STEP_VO0         5u  // PD_VO0 断电或 pclk_vo0grf 的门关着
#define USBC_PHY_STEP_PIN         6u  // 引脚分配不支持
