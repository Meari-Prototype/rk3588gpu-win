// dispout_hdmiqp.h：HDMI 控制器——每口的 GRF 复用、TX_ON、控制器配置与清 avmute 的常量、端口参数与 AVI 信息帧。
// 文档：DSP-HDMI-CTRL、DSP-HDMI-H20、DSP-HDR-HDR10
// SPDX-License-Identifier: MIT AND BSD-2-Clause-Patent
// Copyright (c) 2026 Meari
// Copyright (c) 2022 Rockchip Electronics Co. Ltd.
// Copyright (c) 2017, ARM Ltd. All rights reserved.
// Copyright (c) 2024-2025, Mario Bălănică <mariobalanica02@gmail.com>
// 取自 EDK2-rockchip 的部分按 BSD-2-Clause-Patent 发布，上面的 EDK2 权利人行照原文件保留；
//   本项目写的其余部分按 MIT 发布。两份许可正文见仓库根目录的 LICENSES/。
//
// 寄存器事实见 docs/display/hdmi/controller/platform.md；步骤顺序见同目录 design.md。
//
// 为什么常量、端口参数表与 AVI 帧放本头（与 dispout_hdptx.h 同一做法）：执行部分要访问 MmMapIoSpaceEx 与 ntddk.h，
//   进不了主机单测；而"每口取哪一组 GRF 位"与"AVI 帧长什么样"是纯数据与算术，放本头就能在电脑上核对。
//   本头不包含 rk3588gpu.h、ntddk.h；执行入口原型在末尾的 _NTDDK_ 段。
//
// 与 archive/display/hdmiqp.c 的差别：
//   * 基址与 GRF 位从端口描述表 RKG_DISP_PORT_HW 与本文件的 RkgDispHdmiQpPort 取，不写死 hdmi1 的值。
//     端口 0 的一次性准备（GRF 复用、HPD 通路、GRANT_SEL、TX_ON）由固件做好，本模块只读核对、不写。
//   * AVI 信息帧的 VIC 由调用方按模式给，不固定 1080p60 的 16。
//   * 不做对照诊断（不读 hdmi0 的寄存器）：本路径不在运行时读第一个口的控制器。
//
// 步骤顺序照 EDK2 DwHdmiQpSetup（Library/DisplayLib/DwHdmiQpLib.c，BSD-2-Clause-Patent，只抄常量）：
//   PHY 锁相环（dispout_hdptx.c 的 CMN 相）之后、PHY lane 之前插控制器配置——由点亮序列编排，本模块只提供
//   GRF 复用、TX_ON、控制器配置、清 avmute 四步。
#ifndef DISPOUT_HDMIQP_H
#define DISPOUT_HDMIQP_H

#include "dispout_regs.h"   // uint32_t/uint64_t、RKG_DISP_PORT_HW、窗长

#define RKG_DISP_HDMIQP_COUNT(A)  (sizeof(A) / sizeof((A)[0]))

// ---- 共享的 SYS_GRF（HPD 通路位按端口取自下表；只动本口那一位） -----------------------------------------------------
// [参考: archive/display/hdmiqp.c；EDK2 DwHdmiQpLib.h]
#define RKG_DISP_HDMIQP_SYS_GRF_PHYS   0xFD58C000ull
#define RKG_DISP_HDMIQP_SYS_GRF_LEN    0x1000u
#define RKG_DISP_HDMIQP_SYS_CON7_OFF   0x31Cu

// ---- HDMI 控制器窗（本口 HdmiPa）：本模块用到的最大偏移 0xBF0，一页够 ------------------------------------------------
// [参考: archive/display/hdmiqp.c；EDK2 DwHdmiQpLib.h]
#define RKG_DISP_HDMIQP_HDMI_LEN       0x1000u
#define RKG_DISP_HDMIQP_CMU_STATUS     0x0B0u          // CMU_STATUS；三路时钟的 off 位（0 = 开）
#define RKG_DISP_HDMIQP_CMU_IPI_CLK_OFF    (1u << 1)
#define RKG_DISP_HDMIQP_CMU_VIDQPCLK_OFF   (1u << 3)
#define RKG_DISP_HDMIQP_CMU_LINKQPCLK_OFF  (1u << 5)
#define RKG_DISP_HDMIQP_CMU_CLK_OFF_MASK                                                   \
    (RKG_DISP_HDMIQP_CMU_IPI_CLK_OFF | RKG_DISP_HDMIQP_CMU_VIDQPCLK_OFF |                   \
     RKG_DISP_HDMIQP_CMU_LINKQPCLK_OFF)
// 控制器配置的时钟守卫在 off 位不全 0 时等多久：CMU 把 IPI/VIDQP 三路时钟重新放开要等 VOP 的像素流
// 稳定（开发板实测滞后至 28 ms 以上，74.25 MHz 的换模式在提交后 13~26 µs 读仍可能是 0x24a），预算与轮询间隔
// 照 VOP2 提交轮询的 100 ms / 5 ms。超时仍关着时控制器配置判失败（跳过会留下没配控制器的输出）。
#define RKG_DISP_HDMIQP_CMU_WAIT_TIMEOUT_MS   100u
#define RKG_DISP_HDMIQP_CMU_WAIT_INTERVAL_MS  5u
#define RKG_DISP_HDMIQP_FC_CONFIG9     0x864u          // FRAME_COMPOSER_CONFIG9
#define RKG_DISP_HDMIQP_KEEPOUT_MASK   0x300u          // KEEPOUT_REKEY_CFG [9:8]
#define RKG_DISP_HDMIQP_KEEPOUT_ALWAYS 0x200u          // KEEPOUT_REKEY_ALWAYS = 2 << 8
#define RKG_DISP_HDMIQP_HDCP2_CONFIG0  0x8E0u          // HDCP2LOGIC_CONFIG0
#define RKG_DISP_HDMIQP_HDCP2_BYPASS   0x1u            // HDCP2_BYPASS bit0
#define RKG_DISP_HDMIQP_LINK_CONFIG0   0x968u          // LINK_CONFIG0
#define RKG_DISP_HDMIQP_OPMODE_DVI     0x10u           // OPMODE_DVI bit4（清 = HDMI 模式）
#define RKG_DISP_HDMIQP_OPMODE_FRL     0x1u            // OPMODE_FRL bit0（TMDS 时清）
#define RKG_DISP_HDMIQP_OPMODE_FRL_4LANES 0x100u        // OPMODE_FRL_4LANES bit8（TMDS 时清）
// GLOBAL_SWDISABLE 的视频通路禁用位 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.h]
#define RKG_DISP_HDMIQP_GLOBAL_SWDISABLE 0x044u
#define RKG_DISP_HDMIQP_VIDEO_SWDISABLE  0x40u          // AVP_DATAPATH_VIDEO_SWDISABLE bit6
#define RKG_DISP_HDMIQP_PKT_CONFIG1    0xA9Cu          // PKTSCHED_PKT_CONFIG1
#define RKG_DISP_HDMIQP_AVI_FIELDRATE  0x1000u         // PKTSCHED_AVI_FIELDRATE bit12
#define RKG_DISP_HDMIQP_PKT_EN         0xAA8u          // PKTSCHED_PKT_EN
#define RKG_DISP_HDMIQP_AVI_TX_EN      0x2000u         // PKTSCHED_AVI_TX_EN bit13
#define RKG_DISP_HDMIQP_VSI_TX_EN      0x1000u         // PKTSCHED_VSI_TX_EN bit12
#define RKG_DISP_HDMIQP_GCP_TX_EN      0x8u            // PKTSCHED_GCP_TX_EN bit3
#define RKG_DISP_HDMIQP_PKT_CONTROL0   0xAACu          // PKTSCHED_PKT_CONTROL0（写 2 = 清 avmute）
#define RKG_DISP_HDMIQP_AVI_CONTENTS0  0xBE0u          // PKT_AVI_CONTENTS0..4（+0xBE4、…、+0xBF0）
#define RKG_DISP_HDMIQP_AVI_WORDS      5u
// 厂商信息帧：PKT_VSI_CONTENTS0～7 是 0xBC0～0xBDC（步长 4）。HDMI 1.4 立体帧最长 9 字节，
// 头一个字加载荷两个字，共写三个内容字；FIELDRATE 是 PKT_CONFIG1 的 bit14。
#define RKG_DISP_HDMIQP_VSI_CONTENTS0  0xBC0u          // PKT_VSI_CONTENTS0..7（步长 4）
#define RKG_DISP_HDMIQP_VSI_WORDS      3u
#define RKG_DISP_HDMIQP_VSI_FIELDRATE  0x4000u         // PKTSCHED_VSI_FIELDRATE bit14
#define RKG_DISP_HDMIQP_AVMUTE_US      50u            // EDK2 MicroSecondDelay(50)
#define RKG_DISP_HDMIQP_AVMUTE_SET_MS  50u            // 置 avmute 之后等多久再关 PHY（BSP 的 msleep(50)/mdelay(50)）

// ---- AVI 信息帧（EDK2 HdmiConfigAviInfoframe :787-842） ------------------------------------------------------------
// 17 字节 = 3 字节头 + 校验 + 13 数据字节（VIC 在数据字节第 4 个）。
// Scan Information = Underscan（:807）：EDK2 只在 sink 声明时改这一位，本模块固定 underscan。
// 量化范围在数据字节 3 的 [3:2]：0 = 缺省、1 = 有限、2 = 全范围。选法见 dispout.h 的
// RkgDispCalcAviRangePlan：显示器声明可选时写 2，不可选的 CE 格式写 1 并压表，其余写 0。
#define RKG_DISP_HDMIQP_AVI_BYTES      17u
#define RKG_DISP_HDMIQP_AVI_TYPE       0x82u           // Type = AVI
#define RKG_DISP_HDMIQP_AVI_VERSION    0x02u           // Version 2
#define RKG_DISP_HDMIQP_AVI_LENGTH     0x0Du           // Length 13
#define RKG_DISP_HDMIQP_AVI_UNDERSCAN  0x02u           // Scan Information = Underscan
#define RKG_DISP_HDMIQP_AVI_Q_IDX      6u              // 数据字节 3 在缓冲里的下标
#define RKG_DISP_HDMIQP_AVI_Q_SHIFT    2u              // Q 在这一字节的 [3:2]
#define RKG_DISP_HDMIQP_AVI_Q_MASK     0x03u
#define RKG_DISP_HDMIQP_AVI_VIC_IDX    7u              // VIC 在缓冲里的下标
// 数据字节 1 的 [6:5] 是 Y1:Y0（线路编码）：00 = RGB、01 = YCbCr 4:2:2、10 = YCbCr 4:4:4、11 = YCbCr 4:2:0。
// 取值与 RKG_DISP_WIRE_* 同值，所以直接左移 5 位。扫描方式（underscan = 2）占 [1:0]。
#define RKG_DISP_HDMIQP_AVI_Y_IDX      4u              // 数据字节 1 在缓冲里的下标
#define RKG_DISP_HDMIQP_AVI_Y_SHIFT    5u
#define RKG_DISP_HDMIQP_AVI_Y_MASK     0x60u
// IT 内容位（ITC）在数据字节 3 的 [7]，与量化范围 Q 的 [3:2] 同一字节，[6:4] 与 [1:0] 保持 0。
// 内容类型（CN）只有 2 位，在数据字节 5 的 [5:4]：00 图形、01 照片、10 影院、11 游戏。CN 的取值就是
// RKG_DISP_CONTENT_* 的编号，所以这一字节是 CN << 4，即 0x00、0x10、0x20、0x30。
// ITC 在 ptr[2]（数据字节 3）的 bit7、CN 在 ptr[4]（数据字节 5）的 [5:4]
// [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/hdmi.c:156-167]。
#define RKG_DISP_HDMIQP_AVI_ITC        0x80u            // ITC：这一帧声明 IT 内容，写在 Q 那一字节的 bit7
#define RKG_DISP_HDMIQP_AVI_CN_IDX     8u               // 数据字节 5 在缓冲里的下标
#define RKG_DISP_HDMIQP_AVI_CN_SHIFT   4u               // CN 字段在数据字节 5 的起始位
#define RKG_DISP_HDMIQP_AVI_CN_MASK    0x30u            // CN 字段的 2 位掩码
// 色度（Colorimetry）：数据字节 2（缓冲下标 5）的 [7:6] 是 C，数据字节 3（缓冲下标 6）的 [6:4] 是 EC。
// 0 = 不写（两个字段都保持 0，帧与改动前逐字节相同）；1 = BT.2020（C = 3 扩展色彩空间、EC = 6 BT.2020 RGB 或
// YCbCr）。其余值按 0 算。依据见 docs/display/hdr/hdr10-signaling/platform.md 的"AVI 信息帧的色度字段"。
#define RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE    0u
#define RKG_DISP_HDMIQP_AVI_COLORIMETRY_BT2020  1u
#define RKG_DISP_HDMIQP_AVI_C_IDX      5u               // 数据字节 2 在缓冲里的下标
#define RKG_DISP_HDMIQP_AVI_C_SHIFT    6u               // C 字段的起始位
#define RKG_DISP_HDMIQP_AVI_C_MASK     0xC0u            // C 字段的 2 位掩码
#define RKG_DISP_HDMIQP_AVI_C_BT2020   3u               // C = 3：扩展色彩空间
#define RKG_DISP_HDMIQP_AVI_EC_SHIFT   4u               // EC 字段在数据字节 3 的起始位
#define RKG_DISP_HDMIQP_AVI_EC_MASK    0x70u            // EC 字段的 3 位掩码
#define RKG_DISP_HDMIQP_AVI_EC_BT2020  6u               // EC = 6：BT.2020 RGB 或 YCbCr

// 内容类型的编号（CN 的取值）。RKG_DISP_CONTENT_NONE 表示这个目标还没有收到过请求，ITC 与 CN 都写 0，
// 与没有内容类型之前的帧逐字节相同。
#define RKG_DISP_CONTENT_GRAPHICS         0u
#define RKG_DISP_CONTENT_PHOTO            1u
#define RKG_DISP_CONTENT_CINEMA           2u
#define RKG_DISP_CONTENT_GAME             3u
#define RKG_DISP_CONTENT_COUNT            4u
#define RKG_DISP_CONTENT_NONE             0xFFu

// ---- 每口的本模块参数 -----------------------------------------------------------------------------------------------
// VO GRF 里本口的那一组：复用位、颜色格式、HPD 通路位、GRANT_SEL；TX_ON 引脚在 GPIO 控制器里的位置。
// 查表遇到 0 一律拒绝该口。尾部三项（只读核对标记、门寄存器偏移与门位）端口 1 全为 0。
// 端口 1 的取值 [参考: archive/display/hdmiqp.c]。
typedef struct _RKG_DISP_HDMIQP_PORT {
  uint32_t VoConOff;        // 复用与颜色格式所在的 VO GRF 寄存器偏移；0 = 未提供
  uint32_t VoIomuxBits;     // SCLIN | SDAIN | MODE | I2S_SEL
  uint32_t VoColorMask;     // 颜色格式字段的掩码（[3:0] 格式、[7:4] 位深）
  uint32_t VoGrantOff;      // VO GRF CON9 的偏移；0 = 未提供
  uint32_t VoGrantBits;     // HDMI_GRANT_SEL 的位
  uint32_t SocHpdBits;      // SYS_GRF SOC_CON7 里本口的 HPD 通路位
  uint32_t TxOnBit;         // TX_ON 引脚在 GPIO 控制器里的位号
  uint64_t TxOnGpioPa;      // TX_ON 引脚所在 GPIO 控制器的物理基址
  uint32_t PrepReadOnly;    // 1 = 一次性准备（GRF 复用、HPD 通路、GRANT_SEL、TX_ON）只读核对，一笔不写
  uint32_t TxOnGateOff;     // 读 GPIO 之前要查的 CRU（0xFD7C0000）门寄存器偏移；0 = 不查
  uint32_t TxOnGateBit;     // 上面那个门寄存器里 GPIO 控制器的 pclk 门位（0 = 门开）
} RKG_DISP_HDMIQP_PORT, *PRKG_DISP_HDMIQP_PORT;

static const RKG_DISP_HDMIQP_PORT RkgDispHdmiQpPort[RKG_DISP_PORT_COUNT] = {
    // 端口 0（丝印 HDMI 1）：VO1_CON3 0x0C（复用位同端口 1 = 0x2E00）、VO1_CON9 0x24（HDMI0_GRANT_SEL bit10）、
    // SYS_GRF SOC_CON7 bit12、TX_ON = GPIO4_PB1（bit9，GPIO4 0xFEC50000，门 GATE_CON17 bit4）。固件已做好这些，
    // GPIO4 归 Windows 的 GPIO 驱动，所以只读核对（PrepReadOnly = 1）。
    // [参考: EDK2 DwHdmiQpLib.c（bit12 属 hdmi0、bit13 属 hdmi1）；TX_ON 与门位见 dispout_regs.h 的
    //  "第一个口的 TX_ON 引脚"]
    { 0x0Cu, 0x2E00u, 0xFFu, 0x24u, 0x0400u, 0x1000u, RKG_DISP_PORT0_TX_ON_BIT, RKG_DISP_GPIO4_PHYS,
      1u, RKG_DISP_CRU_GATE_CON(17), RKG_DISP_CRU_GATE17_PCLK_GPIO4_BIT },
    // 端口 1（丝印 HDMI 2）：VO1_CON6 0x18（SCLIN bit9 / SDAIN bit10 / MODE bit11 / I2S_SEL bit13 = 0x2E00）、
    // VO1_CON9 0x24（HDMI1_GRANT_SEL bit12）、SYS_GRF SOC_CON7 bit13、TX_ON = GPIO0_PB7（bit15，GPIO0 0xFD8A0000）。
    { 0x18u, 0x2E00u, 0xFFu, 0x24u, 0x1000u, 0x2000u, 15u, 0xFD8A0000ull, 0u, 0u, 0u },
};

// 本模块能用这个端口吗：要 HDMI 基址、VO GRF 页（端口描述表）与上表的 GRF 位、TX_ON 引脚。
// 参数不合格（NULL、端口号越界）也返回 0。
static __inline uint32_t
RkgDispHdmiQpPortUsable (const RKG_DISP_PORT_HW *Hw, const RKG_DISP_HDMIQP_PORT *Port)
{
  if (Hw == NULL || Port == NULL) {
    return 0;
  }
  if (Hw->HdmiPa == 0 || Hw->GrfPa == 0) {
    return 0;
  }
  if (Port->VoConOff == 0 || Port->VoIomuxBits == 0 || Port->SocHpdBits == 0) {
    return 0;
  }
  if (Port->VoGrantOff == 0 || Port->VoGrantBits == 0 || Port->VoColorMask == 0) {
    return 0;
  }
  if (Port->TxOnBit == 0 || Port->TxOnGpioPa == 0) {
    return 0;
  }
  return 1;
}

// ---- 一次性准备的只读核对（PrepReadOnly 的口） ----------------------------------------------------------------------
// 判据只看本口的位：别的口、别的功能的位不管。读值与比较拆成纯函数，开发板读数可以原样传入单测。
#define RKG_DISP_HDMIQP_PREP_OK        0u
#define RKG_DISP_HDMIQP_PREP_IOMUX     1u    // VO GRF 复用寄存器缺 SCLIN/SDAIN/MODE/I2S_SEL 中的位
#define RKG_DISP_HDMIQP_PREP_HPD       2u    // SYS_GRF SOC_CON7 缺本口的 HPD 通路位
#define RKG_DISP_HDMIQP_PREP_GRANT     3u    // VO GRF CON9 缺本口的 GRANT_SEL
#define RKG_DISP_HDMIQP_PREP_GATE      4u    // GPIO 控制器的 pclk 门关着：GPIO 不读
#define RKG_DISP_HDMIQP_PREP_TX_ON     5u    // TX_ON 引脚读回低电平
#define RKG_DISP_HDMIQP_PREP_MAP       6u    // 映射失败（驱动侧用；纯函数不回它）
#define RKG_DISP_HDMIQP_PREP_PARAM     7u    // 参数不合格（NULL）
#define RKG_DISP_HDMIQP_PREP_REASONS   8u

// GRF 三项与 EDK2 写入的值比（DwHdmiQpSetIomux 的本口分支）：本口的复用位、HPD 通路位、GRANT_SEL 都在才通过。
static __inline uint32_t
RkgDispHdmiQpPrepGrfCheck (const RKG_DISP_HDMIQP_PORT *Port, uint32_t VoCon, uint32_t SocCon7, uint32_t VoCon9)
{
  if (Port == NULL) {
    return RKG_DISP_HDMIQP_PREP_PARAM;
  }
  if ((VoCon & Port->VoIomuxBits) != Port->VoIomuxBits) {
    return RKG_DISP_HDMIQP_PREP_IOMUX;
  }
  if ((SocCon7 & Port->SocHpdBits) != Port->SocHpdBits) {
    return RKG_DISP_HDMIQP_PREP_HPD;
  }
  if ((VoCon9 & Port->VoGrantBits) != Port->VoGrantBits) {
    return RKG_DISP_HDMIQP_PREP_GRANT;
  }
  return RKG_DISP_HDMIQP_PREP_OK;
}

// GPIO 控制器的 pclk 门开着吗（门位 = 0）。不查门的口（TxOnGateOff = 0）返回 1。门关着时读 GPIO 寄存器不可靠，
// 调用方据此决定读不读 EXT_PORT。
static __inline uint32_t
RkgDispHdmiQpPrepGateOpen (const RKG_DISP_HDMIQP_PORT *Port, uint32_t GateCon)
{
  if (Port == NULL) {
    return 0;
  }
  if (Port->TxOnGateOff == 0) {
    return 1;
  }
  return ((GateCon >> Port->TxOnGateBit) & 1u) == 0u ? 1u : 0u;
}

// TX_ON：门开且 EXT_PORT 的本口位 = 1 算通过。方向位是输入还是输出都行：固件不访问这根脚，开发板方向是输入、
// 电平已是高（dispout_regs.h 的"第一个口的 TX_ON 引脚"）。
// 门关着时回 GATE，ExtPort 不看（调用方没读它）。
static __inline uint32_t
RkgDispHdmiQpPrepTxOnCheck (const RKG_DISP_HDMIQP_PORT *Port, uint32_t GateCon, uint32_t ExtPort)
{
  if (Port == NULL) {
    return RKG_DISP_HDMIQP_PREP_PARAM;
  }
  if (!RkgDispHdmiQpPrepGateOpen(Port, GateCon)) {
    return RKG_DISP_HDMIQP_PREP_GATE;
  }
  if (((ExtPort >> Port->TxOnBit) & 1u) == 0u) {
    return RKG_DISP_HDMIQP_PREP_TX_ON;
  }
  return RKG_DISP_HDMIQP_PREP_OK;
}

// 核对结果的固定名称（日志用，英文）。不认识的值返回 "unknown"。
static __inline const char *
RkgDispHdmiQpPrepName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_HDMIQP_PREP_OK:
      return "ok";
    case RKG_DISP_HDMIQP_PREP_IOMUX:
      return "vo grf iomux bits missing";
    case RKG_DISP_HDMIQP_PREP_HPD:
      return "sys grf hpd path bit missing";
    case RKG_DISP_HDMIQP_PREP_GRANT:
      return "vo grf grant_sel bit missing";
    case RKG_DISP_HDMIQP_PREP_GATE:
      return "gpio pclk gate closed";
    case RKG_DISP_HDMIQP_PREP_TX_ON:
      return "tx_on pin reads low";
    case RKG_DISP_HDMIQP_PREP_MAP:
      return "cannot map a register page";
    case RKG_DISP_HDMIQP_PREP_PARAM:
      return "bad parameter";
    default:
      return "unknown";
  }
}

// ---- AVI 信息帧的字段与打包 ----------------------------------------------------------------------------------------
// 字段集合与打包同 Linux 的 struct hdmi_avi_infoframe 与 hdmi_avi_infoframe_pack_only（第 2 版、长 13、不发边条）
// [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:110-175]。厂商驱动造帧走同一个打包函数
// [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1553-1626]。
typedef struct _RKG_DISP_HDMIQP_AVI_FIELDS {
  uint32_t Colorspace;     // Y：0 RGB、1 YCbCr 4:2:2、2 YCbCr 4:4:4、3 YCbCr 4:2:0（数据字节 1 [6:5]）
  uint32_t ScanMode;       // S：2 = underscan（数据字节 1 [1:0]）
  uint32_t ActiveAspect;   // R：8 = 与图像宽高比相同；非 0 时数据字节 1 的 A0（bit4）置 1（数据字节 2 [3:0]）
  uint32_t PictureAspect;  // M：0 无、1 4:3、2 16:9（数据字节 2 [5:4]）
  uint32_t Colorimetry;    // C：0 无、1 ITU-601、2 ITU-709、3 扩展（数据字节 2 [7:6]）
  uint32_t ExtColorimetry; // EC：C = 3 时有效，6 = BT.2020（数据字节 3 [6:4]）
  uint32_t Quant;          // Q：0 缺省、1 有限、2 全范围（数据字节 3 [3:2]）
  uint32_t Itc;            // ITC：非 0 时数据字节 3 的 bit7 置 1
  uint32_t Vic;            // VIC（数据字节 4 [6:0]）
  uint32_t YccQuant;       // YQ：0 有限、1 全范围（数据字节 5 [7:6]）
  uint32_t ContentType;    // CN：0 图形、1 照片、2 影院、3 游戏（数据字节 5 [5:4]）
  uint32_t PixelRepeat;    // PR（数据字节 5 [3:0]）
} RKG_DISP_HDMIQP_AVI_FIELDS;

#define RKG_DISP_HDMIQP_AVI_ACTIVE_PICTURE  8u   // HDMI_ACTIVE_ASPECT_PICTURE
#define RKG_DISP_HDMIQP_AVI_ASPECT_NONE     0u
#define RKG_DISP_HDMIQP_AVI_ASPECT_4_3      1u
#define RKG_DISP_HDMIQP_AVI_ASPECT_16_9     2u
#define RKG_DISP_HDMIQP_AVI_C_NONE          0u
#define RKG_DISP_HDMIQP_AVI_C_601           1u
#define RKG_DISP_HDMIQP_AVI_C_709           2u

// 按字段打 17 字节（3 字节头 + 校验 + 13 数据字节），逐字节同 hdmi_avi_infoframe_pack_only。纯算术，任意 IRQL。
static __inline void
RkgDispHdmiQpAviPack (const RKG_DISP_HDMIQP_AVI_FIELDS *F, uint8_t Out[RKG_DISP_HDMIQP_AVI_BYTES])
{
  uint32_t I;
  uint32_t Sum = 0;

  for (I = 0; I < RKG_DISP_HDMIQP_AVI_BYTES; I++) {
    Out[I] = 0;
  }
  Out[0] = (uint8_t)RKG_DISP_HDMIQP_AVI_TYPE;
  Out[1] = (uint8_t)RKG_DISP_HDMIQP_AVI_VERSION;
  Out[2] = (uint8_t)RKG_DISP_HDMIQP_AVI_LENGTH;
  Out[4] = (uint8_t)(((F->Colorspace & 0x3u) << 5) | (F->ScanMode & 0x3u) |
                     (((F->ActiveAspect & 0xFu) != 0u) ? 0x10u : 0u));
  Out[5] = (uint8_t)(((F->Colorimetry & 0x3u) << 6) | ((F->PictureAspect & 0x3u) << 4) | (F->ActiveAspect & 0xFu));
  Out[6] = (uint8_t)(((F->ExtColorimetry & 0x7u) << 4) | ((F->Quant & 0x3u) << 2) | ((F->Itc != 0u) ? 0x80u : 0u));
  Out[7] = (uint8_t)(F->Vic & 0x7Fu);
  Out[8] = (uint8_t)(((F->YccQuant & 0x3u) << 6) | ((F->ContentType & 0x3u) << 4) | (F->PixelRepeat & 0xFu));
  for (I = 0; I < RKG_DISP_HDMIQP_AVI_BYTES; I++) {
    Sum += Out[I];
  }
  Out[3] = (uint8_t)(0u - Sum);                     // 校验和 = 256 − 全部字节之和（模 256）
}

// 17 字节 → PKT_AVI_CONTENTS0～4 的五个字：头两个字节（版本、长度）进第 0 个字的 [15:8] 与 [23:16]，校验和与
// 13 个数据字节按 4 字节一组、低字节在前进第 1～4 个字 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1658-1672]。
static __inline void
RkgDispHdmiQpAviWords (const uint8_t Buf[RKG_DISP_HDMIQP_AVI_BYTES], uint32_t Words[RKG_DISP_HDMIQP_AVI_WORDS])
{
  uint32_t I;
  uint32_t J;

  Words[0] = ((uint32_t)Buf[1] << 8) | ((uint32_t)Buf[2] << 16);
  for (I = 0; I + 1u < RKG_DISP_HDMIQP_AVI_WORDS; I++) {
    Words[I + 1u] = 0;
    for (J = 0; J < 4u; J++) {
      uint32_t Idx = 3u + I * 4u + J;

      if (Idx < RKG_DISP_HDMIQP_AVI_BYTES) {
        Words[I + 1u] |= (uint32_t)Buf[Idx] << (8u * J);
      }
    }
  }
}

// CTA VIC 的图像宽高比，只回 AVI 能写的三档：4:3、16:9，其余（64:27、256:135、表外与 0）回"无"。
// 取值照 drm_edid.c 的 CEA 模式表（edid_cea_modes_1 与 edid_cea_modes_193 的 picture_aspect_ratio）；宽高比大于
// 16:9 时 Linux 写"无"、由 VIC 带宽高比 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:7447-7480]。
static __inline uint32_t
RkgDispHdmiQpCeaAspect (uint32_t Vic)
{
  static const uint64_t Ar43[2] = { 0x055514282AA25546ull, 0x0ull };                  // VIC 0～127，位号 = VIC
  static const uint64_t Ar169[2] = { 0xFAAAEBD7D55DAAB8ull, 0x00649003E0000001ull };

  if (Vic < 128u) {
    if (((Ar43[Vic >> 6] >> (Vic & 63u)) & 1u) != 0u) {
      return RKG_DISP_HDMIQP_AVI_ASPECT_4_3;
    }
    if (((Ar169[Vic >> 6] >> (Vic & 63u)) & 1u) != 0u) {
      return RKG_DISP_HDMIQP_AVI_ASPECT_16_9;
    }
    return RKG_DISP_HDMIQP_AVI_ASPECT_NONE;
  }
  return (Vic >= 194u && Vic <= 201u) ? RKG_DISP_HDMIQP_AVI_ASPECT_16_9 : RKG_DISP_HDMIQP_AVI_ASPECT_NONE;
}

// 一个 CTA VIC 是不是 SD 档（ITU-601 色度）：厂商驱动对 VIC 2、3、6、7、17、18、21、22 用 BT.601，其余用 BT.709
// [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2754-2763]。
static __inline uint32_t
RkgDispHdmiQpAviSdVic (uint32_t Vic)
{
  return (Vic == 2u || Vic == 3u || Vic == 6u || Vic == 7u || Vic == 17u || Vic == 18u || Vic == 21u || Vic == 22u)
             ? 1u
             : 0u;
}

// 按点亮参数填 AVI 字段，规则照厂商驱动的 hdmi_config_AVI 与 Linux 的 drm_hdmi_avi_infoframe_from_display_mode
// [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1553-1624][参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:7447-7536]：
//   * R = 与图像相同（A0 = 1），M 按模式的 CTA VIC 查宽高比，S = underscan（同 Linux 与 EDK2）。
//   * C：BT.2020 时 C = 扩展、EC = BT.2020；否则 YCbCr 线路按 VIC 写 601 或 709；RGB 写"无"（同 Linux）。
//   * YQ：只在 RGB 线路、显示器是 HDMI 2.0（有 SCDC 或声明 4:2:0）且 Q = 全范围时写全范围，其余写有限（同厂商驱动）。
// Vic 是模式的 CTA VIC（宽高比与色度按它），AviVic 是 AVI 实际写的 VIC。纯算术，任意 IRQL。
static __inline void
RkgDispHdmiQpAviFieldsOf (uint32_t Vic, uint32_t AviVic, uint32_t Q, uint32_t Encoding, uint32_t Colorimetry,
                          uint32_t Itc, uint32_t Cn, uint32_t SinkHdmi2, RKG_DISP_HDMIQP_AVI_FIELDS *F)
{
  F->Colorspace = Encoding;
  F->ScanMode = RKG_DISP_HDMIQP_AVI_UNDERSCAN;
  F->ActiveAspect = RKG_DISP_HDMIQP_AVI_ACTIVE_PICTURE;
  F->PictureAspect = RkgDispHdmiQpCeaAspect(Vic);
  F->ExtColorimetry = 0u;
  if (Colorimetry == RKG_DISP_HDMIQP_AVI_COLORIMETRY_BT2020) {
    F->Colorimetry = RKG_DISP_HDMIQP_AVI_C_BT2020;
    F->ExtColorimetry = RKG_DISP_HDMIQP_AVI_EC_BT2020;
  } else if (Encoding != 0u) {
    F->Colorimetry = (RkgDispHdmiQpAviSdVic(Vic) != 0u) ? RKG_DISP_HDMIQP_AVI_C_601 : RKG_DISP_HDMIQP_AVI_C_709;
  } else {
    F->Colorimetry = RKG_DISP_HDMIQP_AVI_C_NONE;
  }
  F->Quant = Q & RKG_DISP_HDMIQP_AVI_Q_MASK;
  F->Itc = (Itc != 0u) ? 1u : 0u;
  F->Vic = AviVic;
  F->YccQuant = (Encoding == 0u && SinkHdmi2 != 0u && F->Quant == 2u) ? 1u : 0u;
  F->ContentType = Cn & 0x3u;
  F->PixelRepeat = 0u;
}

// 只带 VIC、Q、编码、ITC、CN 与色度的帧：宽高比、A0、YQ 与 YCbCr 的 601/709 都写 0。它是固件（EDK2）写出的那一种帧，
// 只给接管时的对照与单测用；点亮写的帧走 RkgDispHdmiQpAviFieldsOf。打包与上面同一个函数。
static __inline void
RkgDispHdmiQpAviFrameEx (uint32_t Vic, uint32_t Range, uint32_t Encoding, uint32_t Itc, uint32_t Cn,
                         uint32_t Colorimetry, uint8_t Out[RKG_DISP_HDMIQP_AVI_BYTES])
{
  RKG_DISP_HDMIQP_AVI_FIELDS F;
  uint32_t                   Bt2020 = (Colorimetry == RKG_DISP_HDMIQP_AVI_COLORIMETRY_BT2020) ? 1u : 0u;

  F.Colorspace = Encoding;
  F.ScanMode = RKG_DISP_HDMIQP_AVI_UNDERSCAN;
  F.ActiveAspect = 0u;
  F.PictureAspect = RKG_DISP_HDMIQP_AVI_ASPECT_NONE;
  F.Colorimetry = (Bt2020 != 0u) ? RKG_DISP_HDMIQP_AVI_C_BT2020 : RKG_DISP_HDMIQP_AVI_C_NONE;
  F.ExtColorimetry = (Bt2020 != 0u) ? RKG_DISP_HDMIQP_AVI_EC_BT2020 : 0u;
  F.Quant = Range & RKG_DISP_HDMIQP_AVI_Q_MASK;
  F.Itc = Itc;
  F.Vic = Vic;
  F.YccQuant = 0u;
  F.ContentType = Cn;
  F.PixelRepeat = 0u;
  RkgDispHdmiQpAviPack(&F, Out);
}

// 没有内容类型、没有色度的固件帧（ITC、CN、C 与 EC 都写 0）。
static __inline void
RkgDispHdmiQpAviFrame (uint32_t Vic, uint32_t Range, uint32_t Encoding, uint8_t Out[RKG_DISP_HDMIQP_AVI_BYTES])
{
  RkgDispHdmiQpAviFrameEx(Vic, Range, Encoding, 0u, 0u, RKG_DISP_HDMIQP_AVI_COLORIMETRY_NONE, Out);
}

// ---- 显示器类型与控制器配置的写入计划 --------------------------------------------------------------------------------
// 显示器是不是 HDMI、是不是 HDMI 2.0（纯函数）：EdidValid = 目标有解析出的 EDID。
//   * HDMI：EDID 有 HDMI VSDB（厂商驱动 support_hdmi = drm_detect_hdmi_monitor）；没有 EDID 时按 HDMI。
//   * HDMI 2.0：论坛块声明 SCDC，或声明了 4:2:0（Y420VDB 或 Y420CMDB）
//     [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1512-1519 的 is_hdmi2_sink]；没有 EDID 时按否。
static __inline void
RkgDispHdmiQpSinkKindOf (uint32_t EdidValid, uint32_t HasHdmiVsdb, uint32_t HfScdc, uint32_t Y420Any,
                         uint32_t *SinkHdmi, uint32_t *SinkHdmi2)
{
  if (EdidValid == 0u) {
    *SinkHdmi = 1u;
    *SinkHdmi2 = 0u;
    return;
  }
  *SinkHdmi = (HasHdmiVsdb != 0u) ? 1u : 0u;
  *SinkHdmi2 = (HfScdc != 0u || Y420Any != 0u) ? 1u : 0u;
}

// 控制器配置第 2～5 步的一笔读改写：Off 的 Mask 位写为 Val。Off = RKG_DISP_HDMIQP_STEP_AVI 表示"在这里写 AVI 五个字"。
typedef struct _RKG_DISP_HDMIQP_STEP {
  uint32_t Off;
  uint32_t Mask;
  uint32_t Val;
} RKG_DISP_HDMIQP_STEP;

#define RKG_DISP_HDMIQP_STEP_AVI   0xFFFFFFFFu
#define RKG_DISP_HDMIQP_STEP_MAX   10u

// 写入计划，按厂商驱动 dw_hdmi_qp_setup 的两支 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2853-2903]：
//   * HDMI：清 OPMODE_DVI → HDCP2 bypass → KEEPOUT_REKEY always → AVI 五个字 → 清 AVI_FIELDRATE → 置 AVI_TX_EN →
//     清 VSI_TX_EN（本驱动不发厂商信息帧）→ TMDS 工作模式：清视频通路禁用位与两个 FRL 位
//     [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2515-2519]。
//   * DVI：HDCP2 bypass → 置 OPMODE_DVI → 清 AVI_TX_EN 与 VSI_TX_EN。厂商驱动随后写 PKT_CONTROL0 = 2 并置 GCP_TX_EN，
//     这两笔由点亮序列随后的清 avmute 一步写；清两个信息帧使能是本驱动加的 [推断]：DVI 模式不发数据岛，
//     清掉只为寄存器状态与"不发信息帧"一致。
// SwDisableOk = 0 时（端口的访问白名单里没有 0x044）不写 GLOBAL_SWDISABLE。回计划的笔数。纯函数。
static __inline uint32_t
RkgDispHdmiQpCtrlPlan (uint32_t SinkHdmi, uint32_t SwDisableOk, RKG_DISP_HDMIQP_STEP Plan[RKG_DISP_HDMIQP_STEP_MAX])
{
  uint32_t N = 0;

#define RKG_DISP_HDMIQP_STEP_ADD(O, M, V) \
  do {                                    \
    Plan[N].Off = (O);                    \
    Plan[N].Mask = (M);                   \
    Plan[N].Val = (V);                    \
    N++;                                  \
  } while (0)
  if (SinkHdmi == 0u) {
    RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_HDCP2_CONFIG0, RKG_DISP_HDMIQP_HDCP2_BYPASS, RKG_DISP_HDMIQP_HDCP2_BYPASS);
    RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_LINK_CONFIG0, RKG_DISP_HDMIQP_OPMODE_DVI, RKG_DISP_HDMIQP_OPMODE_DVI);
    RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_AVI_TX_EN | RKG_DISP_HDMIQP_VSI_TX_EN, 0u);
    return N;
  }
  RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_LINK_CONFIG0, RKG_DISP_HDMIQP_OPMODE_DVI, 0u);
  RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_HDCP2_CONFIG0, RKG_DISP_HDMIQP_HDCP2_BYPASS, RKG_DISP_HDMIQP_HDCP2_BYPASS);
  RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_FC_CONFIG9, RKG_DISP_HDMIQP_KEEPOUT_MASK, RKG_DISP_HDMIQP_KEEPOUT_ALWAYS);
  RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_STEP_AVI, 0u, 0u);
  RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_PKT_CONFIG1, RKG_DISP_HDMIQP_AVI_FIELDRATE, 0u);
  RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_AVI_TX_EN, RKG_DISP_HDMIQP_AVI_TX_EN);
  RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_PKT_EN, RKG_DISP_HDMIQP_VSI_TX_EN, 0u);
  if (SwDisableOk != 0u) {
    RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_GLOBAL_SWDISABLE, RKG_DISP_HDMIQP_VIDEO_SWDISABLE, 0u);
  }
  RKG_DISP_HDMIQP_STEP_ADD(RKG_DISP_HDMIQP_LINK_CONFIG0, RKG_DISP_HDMIQP_OPMODE_FRL | RKG_DISP_HDMIQP_OPMODE_FRL_4LANES,
                           0u);
#undef RKG_DISP_HDMIQP_STEP_ADD
  return N;
}

// 内容类型编号（RKG_DISP_CONTENT_*）→ AVI 的 CN 取值（0～3）。0～3 按自身；其余编号（含
// RKG_DISP_CONTENT_NONE）按图形（0），即"未定按图形"。ITC 由调用方按"收到过请求"置 1。纯算术，任意 IRQL。
static __inline uint32_t
RkgDispHdmiQpAviContentCn (uint32_t ContentType)
{
  return (ContentType < RKG_DISP_CONTENT_COUNT) ? ContentType : RKG_DISP_CONTENT_GRAPHICS;
}

// ---- AVI 的 VIC 规则（点亮时按 CTA-861 与 HDMI 1.4b/2.0 的规则写哪个 VIC） ------------------------------------------
// 依据：
//   * AVI 第 2 版的 VIC 字段只有 7 位；Linux 只造第 2 版、写 ptr[3] = video_code & 0x7f
//     [参考: ext-src/linux-hdmi-audio/drivers/video/hdmi.c:58-66、:163]。VIC 大于 127 需要第 3 版的帧
//     [推断：CTA-861 的第 3 版原文本机未查到]。
//   * HDMI 1.4b 的四档 4K 用 HDMI VIC、由厂商信息帧带出，AVI 写 0 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:7373-7386]。
//   * 不是 HDMI 2.0 的显示器不收 VIC 大于 64 的 AVI（EDID 的 CTA VDB 列了这个 VIC 时除外）
//     [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:7388-7405]。
//   * CTA VIC 与 HDMI VIC 的对应：95→1、94→2、93→3、98→4
//     [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/RockchipDisplayLib.c:158-170]。
#define RKG_DISP_HDMIQP_AVI_VIC_MODE        0u  // AVI 写模式的 CTA VIC
#define RKG_DISP_HDMIQP_AVI_VIC_NONE        1u  // 模式没有 CTA VIC（详细时序、CVT）：AVI 写 0
#define RKG_DISP_HDMIQP_AVI_VIC_OVER127     2u  // VIC 超过 AVI 第 2 版的 7 位：AVI 写 0
#define RKG_DISP_HDMIQP_AVI_VIC_HDMI_VSI    3u  // HDMI VIC 1～4 的模式，厂商信息帧带 HDMI VIC：AVI 写 0
#define RKG_DISP_HDMIQP_AVI_VIC_HDMI_ONLY   4u  // 这个 VIC 只来自 HDMI VIC 表、不来自显示器 EDID，而本驱动不发厂商信息帧：AVI 写 0
#define RKG_DISP_HDMIQP_AVI_VIC_HDMI_NO_VSI 5u  // HDMI VIC 1～4 的模式但不发厂商信息帧：AVI 写 CTA VIC（显示器 VDB 列了它，认得）
#define RKG_DISP_HDMIQP_AVI_VIC_HDMI14      6u  // 显示器不是 HDMI 2.0、VIC 大于 64 且不来自它的 EDID：AVI 写 0
#define RKG_DISP_HDMIQP_AVI_VIC_WHY_COUNT   7u

// CTA VIC → HDMI VIC（HDMI 1.4b 的四档 4K24/25/30 与 4096×2160@24）：95→1、94→2、93→3、98→4，其余返回 0。
// 纯算术，任意 IRQL。
static __inline uint32_t
RkgDispHdmiQpHdmiVicOf (uint32_t CtaVic)
{
  switch (CtaVic) {
    case 95u:
      return 1u;
    case 94u:
      return 2u;
    case 93u:
      return 3u;
    case 98u:
      return 4u;
    default:
      return 0u;
  }
}

// AVI 的 VIC。ModeVic 是点亮模式的 CTA VIC；VsiSent 非 0 = 这一次给这台显示器发厂商信息帧（本驱动不发，恒传 0）；
// SinkHdmi20 非 0 = 显示器是 HDMI 2.0，按 Linux 的 is_hdmi2_sink 同一口径：HDMI 论坛能力块声明 SCDC，或 EDID 列了
// 4:2:0（Y420VDB 或 Y420CMDB 有任一 VIC）[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6093-6108]；
// VicFromEdid 非 0 = 这个 VIC 来自显示器 EDID 的视频数据块（目标模式表里带 VIC 的模式都是；0 = 驱动自己的回退）。
// *AviVic 写 AVI 实际写的 VIC，*HdmiVic 是这四档的 HDMI VIC（其余为 0）。判序从上到下，回原因码
// RKG_DISP_HDMIQP_AVI_VIC_*。出参可空。纯函数，任意 IRQL。
static __inline uint32_t
RkgDispHdmiQpAviVic (uint32_t ModeVic, uint32_t VsiSent, uint32_t SinkHdmi20,
                     uint32_t VicFromEdid, uint32_t *AviVic, uint32_t *HdmiVic)
{
  uint32_t Hv = RkgDispHdmiQpHdmiVicOf(ModeVic);
  uint32_t Why;

  if (AviVic != NULL) {
    *AviVic = 0u;
  }
  if (HdmiVic != NULL) {
    *HdmiVic = 0u;
  }
  if (Hv != 0u && HdmiVic != NULL) {
    *HdmiVic = Hv;
  }
  if (ModeVic == 0u) {
    Why = RKG_DISP_HDMIQP_AVI_VIC_NONE;                  // 没有格式号可写：AVI 写 0
  } else if (ModeVic > 127u) {
    Why = RKG_DISP_HDMIQP_AVI_VIC_OVER127;               // 第 2 版的 7 位装不下：AVI 写 0
  } else if (Hv != 0u && VsiSent != 0u) {
    Why = RKG_DISP_HDMIQP_AVI_VIC_HDMI_VSI;              // HDMI VIC 由厂商信息帧带出：AVI 写 0
  } else if (Hv != 0u && VicFromEdid == 0u) {
    Why = RKG_DISP_HDMIQP_AVI_VIC_HDMI_ONLY;             // 只有 HDMI VIC 又没处带出：AVI 写 0
  } else if (Hv != 0u) {
    Why = RKG_DISP_HDMIQP_AVI_VIC_HDMI_NO_VSI;           // 不发厂商信息帧：AVI 写 CTA VIC，显示器 VDB 里列了它
    if (AviVic != NULL) {
      *AviVic = ModeVic;
    }
  } else if (ModeVic > 64u && SinkHdmi20 == 0u && VicFromEdid == 0u) {
    Why = RKG_DISP_HDMIQP_AVI_VIC_HDMI14;                // HDMI 1.4 显示器不认 VIC 大于 64：AVI 写 0
  } else {
    Why = RKG_DISP_HDMIQP_AVI_VIC_MODE;                  // 其余：AVI 写模式的 CTA VIC
    if (AviVic != NULL) {
      *AviVic = ModeVic;
    }
  }
  return Why;
}

// 原因码 → 固定英文名（日志用，程序输出用英文）。WHY_COUNT 及以上返回 "unknown"。
static __inline const char *
RkgDispHdmiQpAviVicName (uint32_t Why)
{
  switch (Why) {
    case RKG_DISP_HDMIQP_AVI_VIC_MODE:
      return "mode vic";
    case RKG_DISP_HDMIQP_AVI_VIC_NONE:
      return "no cta vic (detailed or cvt timing)";
    case RKG_DISP_HDMIQP_AVI_VIC_OVER127:
      return "vic above 127 needs avi version 3";
    case RKG_DISP_HDMIQP_AVI_VIC_HDMI_VSI:
      return "hdmi vic in the vendor infoframe";
    case RKG_DISP_HDMIQP_AVI_VIC_HDMI_ONLY:
      return "hdmi vic 1-4 mode not from the edid: only the vendor infoframe could carry it";
    case RKG_DISP_HDMIQP_AVI_VIC_HDMI_NO_VSI:
      return "hdmi vic 1-4 mode, no vendor infoframe sent: the avi keeps the cta vic";
    case RKG_DISP_HDMIQP_AVI_VIC_HDMI14:
      return "hdmi 1.4 sink: vic above 64 not from its edid";
    default:
      return "unknown";
  }
}

// ---- HDR10 静态元数据与 DRM 信息帧 -----------------------------------------------------------------------------------
// 系统经第 3 版设扫描地址的 pHDRMetaData 下发 D3DDDI_HDR_METADATA_HDR10：三个原色与白点各两个 UINT16（x、y，
// 单位 0.00002，归一化到 50 000），两个母版亮度各 UINT32（1 与 0.0001 cd/m²），MaxCLL 与 MaxFALL 各 UINT16
// （1 cd/m²），共 28 字节 [SDK: d3dukmdt.h]。本结构逐字段同宽同序，驱动按指针原样收下。
typedef struct _RKG_DISP_HDR10_METADATA {
  uint16_t RedPrimary[2];             // 红 x、y
  uint16_t GreenPrimary[2];           // 绿 x、y
  uint16_t BluePrimary[2];            // 蓝 x、y
  uint16_t WhitePoint[2];             // 白点 x、y
  uint32_t MaxMasteringLuminance;     // 最大母版亮度，1 cd/m²
  uint32_t MinMasteringLuminance;     // 最小母版亮度，0.0001 cd/m²
  uint16_t MaxContentLightLevel;      // MaxCLL，1 cd/m²
  uint16_t MaxFrameAverageLightLevel; // MaxFALL，1 cd/m²
} RKG_DISP_HDR10_METADATA, *PRKG_DISP_HDR10_METADATA;

// DRM 静态元数据信息帧（CTA-861.3 类型 1）：30 字节 = 头 3 字节 + 校验和 + 26 字节载荷。
// 头：类型 0x87、版本 1、长度 26；PB1 = EOTF 2（ST2084）；PB2 = 描述符类型 0（类型 1）；
// PB3～PB14 三个原色各 x、y（红、绿、蓝，每个 16 位低字节在前）；PB15～PB18 白点；PB19～PB20 最大母版亮度；
// PB21～PB22 最小母版亮度；PB23～PB24 MaxCLL；PB25～PB26 MaxFALL。超出 16 位的值截到 0xFFFF。
// Meta 为空时发缺省帧：EOTF = 2、描述符类型 1、描述字段全 0（CTA-861.3 的"未知"）。
// 依据见 docs/display/hdr/hdr10-signaling/platform.md 的"DRM 静态元数据信息帧的字节布局"。
#define RKG_DISP_DRM_IF_BYTES        30u
#define RKG_DISP_DRM_IF_TYPE         0x87u
#define RKG_DISP_DRM_IF_VERSION      1u
#define RKG_DISP_DRM_IF_LENGTH       26u
#define RKG_DISP_DRM_IF_EOTF_IDX     4u
#define RKG_DISP_DRM_IF_EOTF_ST2084  2u
#define RKG_DISP_DRM_IF_DESC_IDX     5u
#define RKG_DISP_DRM_IF_DESC_TYPE1   0u
#define RKG_DISP_DRM_IF_PRIMARY_IDX  6u
#define RKG_DISP_DRM_IF_WHITE_IDX    18u
#define RKG_DISP_DRM_IF_MAX_LUM_IDX  22u
#define RKG_DISP_DRM_IF_MIN_LUM_IDX  24u
#define RKG_DISP_DRM_IF_MAX_CLL_IDX  26u
#define RKG_DISP_DRM_IF_MAX_FALL_IDX 28u

// DRM 信息帧在控制器里的八个字与两个使能位（dw-hdmi-qp 的写法）。
// 第一个字放头的版本与长度（类型字节 0x87 由硬件固定，不写），之后从校验和起每 4 字节一个字，写到 0xC7C。
// 写内容之前先清 PKTSCHED_PKT_EN 的 DRMI_TX_EN，写完清 PKTSCHED_PKT_CONFIG1 的 DRMI_FIELDRATE，最后置 DRMI_TX_EN。
// 依据见 docs/display/hdr/hdr10-signaling/platform.md 的"控制器寄存器"一节。
#define RKG_DISP_HDMIQP_DRMI_CONTENTS0  0xC60u        // PKT_DRMI_CONTENTS0
#define RKG_DISP_HDMIQP_DRMI_WORDS      8u            // CONTENTS0～7，写到 0xC7C
#define RKG_DISP_HDMIQP_DRMI_FIELDRATE  0x2000u       // PKTSCHED_PKT_CONFIG1 bit13
#define RKG_DISP_HDMIQP_DRMI_TX_EN      0x00020000u   // PKTSCHED_PKT_EN bit17

// 0x811 的 HDMI 只读窗口被拒的原因（RkgDispHdmiQpPktRead 的 Result.Reason）。
#define RKG_DISP_HDMIQP_PKT_OK          0u   // 读到了
#define RKG_DISP_HDMIQP_PKT_NO_DISP     1u   // 没有显示上下文
#define RKG_DISP_HDMIQP_PKT_BAD_PORT    2u   // 端口号不是 0 或 1
#define RKG_DISP_HDMIQP_PKT_NO_BASE     3u   // 这个口没有控制器基址（RKG_DISP_PORT_HW.HdmiPa 为 0）
#define RKG_DISP_HDMIQP_PKT_NOT_LIT     4u   // 端口没点亮
#define RKG_DISP_HDMIQP_PKT_POWER_OFF   5u   // 显示器关着（PortPowerOff 非 0）
#define RKG_DISP_HDMIQP_PKT_MAP         6u   // 映射控制器窗失败
#define RKG_DISP_HDMIQP_PKT_CLOCKS      7u   // CMU_STATUS 的三路时钟没有全开
#define RKG_DISP_HDMIQP_PKT_DENIED      8u   // 偏移不在 14 个字的许可表里
#define RKG_DISP_HDMIQP_PKT_CROSS       9u   // 整段跨出许可表的连续段，或 Count 超过 8


// 16 位字段写进信息帧：低字节在前，超出 0xFFFF 的值截到 0xFFFF。纯算术。
static __inline void
RkgDispHdmiQpDrmPut16 (uint8_t *Out, uint32_t Idx, uint32_t Value)
{
  uint32_t V = (Value > 0xFFFFu) ? 0xFFFFu : Value;

  Out[Idx] = (uint8_t)(V & 0xFFu);
  Out[Idx + 1u] = (uint8_t)((V >> 8) & 0xFFu);
}

// 造 30 字节的 DRM 静态元数据信息帧，含校验和（30 字节之和模 256 为 0）。Meta 为空时按缺省帧。
// 纯算术，不访问寄存器、不认端口，任意 IRQL。
static __inline void
RkgDispHdmiQpDrmFrame (const RKG_DISP_HDR10_METADATA *Meta, uint8_t Out[RKG_DISP_DRM_IF_BYTES])
{
  uint32_t I;
  uint32_t Sum = 0;

  for (I = 0; I < RKG_DISP_DRM_IF_BYTES; I++) {
    Out[I] = 0;
  }
  Out[0] = (uint8_t)RKG_DISP_DRM_IF_TYPE;
  Out[1] = (uint8_t)RKG_DISP_DRM_IF_VERSION;
  Out[2] = (uint8_t)RKG_DISP_DRM_IF_LENGTH;
  Out[RKG_DISP_DRM_IF_EOTF_IDX] = (uint8_t)RKG_DISP_DRM_IF_EOTF_ST2084;
  Out[RKG_DISP_DRM_IF_DESC_IDX] = (uint8_t)RKG_DISP_DRM_IF_DESC_TYPE1;
  if (Meta != NULL) {
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_PRIMARY_IDX + 0u, Meta->RedPrimary[0]);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_PRIMARY_IDX + 2u, Meta->RedPrimary[1]);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_PRIMARY_IDX + 4u, Meta->GreenPrimary[0]);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_PRIMARY_IDX + 6u, Meta->GreenPrimary[1]);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_PRIMARY_IDX + 8u, Meta->BluePrimary[0]);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_PRIMARY_IDX + 10u, Meta->BluePrimary[1]);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_WHITE_IDX, Meta->WhitePoint[0]);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_WHITE_IDX + 2u, Meta->WhitePoint[1]);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_MAX_LUM_IDX, Meta->MaxMasteringLuminance);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_MIN_LUM_IDX, Meta->MinMasteringLuminance);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_MAX_CLL_IDX, Meta->MaxContentLightLevel);
    RkgDispHdmiQpDrmPut16(Out, RKG_DISP_DRM_IF_MAX_FALL_IDX, Meta->MaxFrameAverageLightLevel);
  }
  for (I = 0; I < RKG_DISP_DRM_IF_BYTES; I++) {
    Sum += Out[I];
  }
  Out[3] = (uint8_t)(0u - Sum);
}

// 元数据收取的结果码（0 = 收下；其余为不收的原因）。
#define RKG_DISP_HDR_META_OK        0u   // Type = 1、Size = 28、指针非空：收下
#define RKG_DISP_HDR_META_DEFAULT   1u   // Type = 0：清回缺省帧
#define RKG_DISP_HDR_META_BAD_TYPE  2u   // 其它类型（2 = HDR10+、未定义）
#define RKG_DISP_HDR_META_BAD_SIZE  3u   // Type = 1 但 Size 不是 28
#define RKG_DISP_HDR_META_BAD_DATA  4u   // Type = 1、Size = 28 但指针为空
#define RKG_DISP_HDR_META_BAD_ARG   5u   // 输出缓冲为空
#define RKG_DISP_HDR_META_COUNT     6u

// 收取系统下发的 HDR10 元数据：Type = 1 且 Size = 28 时把 28 字节拷进 Out 并回 OK；Type = 0 视为清回缺省，
// 把 Out 清零并回 DEFAULT；其余类型、长度不对、空指针都不收，Out 一个字节都不写。纯算术，任意 IRQL。
static __inline uint32_t
RkgDispHdmiQpHdrMetaTake (uint32_t Type, uint32_t Size, const void *Data, RKG_DISP_HDR10_METADATA *Out)
{
  RKG_DISP_HDR10_METADATA Zero = {0};

  if (Out == NULL) {
    return RKG_DISP_HDR_META_BAD_ARG;
  }
  if (Type == 0u) {
    *Out = Zero;
    return RKG_DISP_HDR_META_DEFAULT;
  }
  if (Type != 1u) {
    return RKG_DISP_HDR_META_BAD_TYPE;
  }
  if (Size != (uint32_t)sizeof(RKG_DISP_HDR10_METADATA)) {
    return RKG_DISP_HDR_META_BAD_SIZE;
  }
  if (Data == NULL) {
    return RKG_DISP_HDR_META_BAD_DATA;
  }
  *Out = *(const RKG_DISP_HDR10_METADATA *)Data;
  return RKG_DISP_HDR_META_OK;
}

// 收取结果码的固定英文名（日志用，程序输出用英文）。不认识的值返回 "unknown"。
static __inline const char *
RkgDispHdmiQpHdrMetaName (uint32_t Reason)
{
  switch (Reason) {
    case RKG_DISP_HDR_META_OK:
      return "accepted";
    case RKG_DISP_HDR_META_DEFAULT:
      return "type 0: back to the default frame";
    case RKG_DISP_HDR_META_BAD_TYPE:
      return "not hdr10 metadata (type is not 1)";
    case RKG_DISP_HDR_META_BAD_SIZE:
      return "hdr10 metadata size is not 28 bytes";
    case RKG_DISP_HDR_META_BAD_DATA:
      return "hdr10 metadata pointer is null";
    case RKG_DISP_HDR_META_BAD_ARG:
      return "metadata output buffer is null";
    default:
      return "unknown";
  }
}

// 收取结果能不能落进本源的待写槽。OK 与 DEFAULT 收下（DEFAULT 的 28 字节全是 0，表示回到缺省帧），
// 其余不收。纯算术，任意 IRQL。
static __inline uint32_t
RkgDispHdmiQpHdrMetaKeep (uint32_t Reason)
{
  return (Reason == RKG_DISP_HDR_META_OK || Reason == RKG_DISP_HDR_META_DEFAULT) ? 1u : 0u;
}

// 把收下的元数据拷进 28 字节待写槽。Keep 非 0 时逐字节拷 28 字节并返回 1；否则一个字节都不写、返回 0。
// 输出缓冲按字节访问：待写槽在 RKG_DISP_SOURCE 里是 UCHAR[28]，不保证 4 字节对齐。纯算术，任意 IRQL。
static __inline uint32_t
RkgDispHdmiQpHdrMetaSlot (const RKG_DISP_HDR10_METADATA *Meta, uint32_t Reason, uint8_t *Out)
{
  const uint8_t *Src = (const uint8_t *)Meta;
  uint32_t       I;

  if (Out == NULL || Meta == NULL || RkgDispHdmiQpHdrMetaKeep(Reason) == 0u) {
    return 0u;
  }
  for (I = 0u; I < (uint32_t)sizeof(RKG_DISP_HDR10_METADATA); I++) {
    Out[I] = Src[I];
  }
  return 1u;
}

// 待写槽的序号锁：写侧（翻页路径，任意 IRQL）拷之前把序号加 1 成奇数、拷完再加 1 成偶数；读侧拷之前与拷之后各取
// 一次序号，两次相同且是偶数才算读到一份完整的元数据，否则重读。序号 0 = 还没收到过元数据。读侧在 PASSIVE 持
// Disp->Lock，不能等写侧，所以重读有次数上限，用完仍不稳定时这一拍放弃（下一拍再读）。
// 前提：同一个源的写侧不并发（系统对同一个源的设扫描地址调用依次进行）。纯算术，任意 IRQL。
#define RKG_DISP_HDR_META_READ_TRIES 4u
static __inline uint32_t
RkgDispHdmiQpHdrMetaSeqOk (uint32_t Before, uint32_t After)
{
  return (Before == After && (Before & 1u) == 0u) ? 1u : 0u;
}

// 热插拔线程这一拍要不要给这个口重写 DRM 信息帧。HdrOn = 本目标记录生效且输出色彩空间是 12；
// PendingSeq = 为本口提供画面的源的待写序号；WrittenSeq = 本口最后写成的序号；AttemptSeq = 本口最近一次尝试写的序号。
// 序号 0 表示没有收到过元数据，开信息帧时已经发过缺省帧，不需要重写。写失败也记 AttemptSeq，同一个序号
// 只试一次，避免控制器时钟还关着时每 250 ms 重试并刷日志；时钟守卫跳过与控制器没上电不记，下一拍重试。
// 纯算术，任意 IRQL。
static __inline uint32_t
RkgDispHdmiQpDrmTickWant (uint32_t HdrOn, uint32_t PendingSeq, uint32_t WrittenSeq, uint32_t AttemptSeq)
{
  return (HdrOn != 0u && PendingSeq != 0u && PendingSeq != WrittenSeq && PendingSeq != AttemptSeq) ? 1u : 0u;
}

// 这一拍尝试写 DRM 信息帧的结果：写成了；硬件一笔没写（HDMI 的时钟守卫，或 DP 控制器没上电）；写失败。
#define RKG_DISP_DRM_TRY_WRITTEN  0u
#define RKG_DISP_DRM_TRY_DEFERRED 1u
#define RKG_DISP_DRM_TRY_FAILED   2u

// 这一拍之后本口"已试"序号的新值：硬件一笔没写时保持 PrevAttempt，下一拍按同一个待写序号重试；
// 写成与写失败都记这次的序号（写失败仍不每拍重试）。纯算术，任意 IRQL。
static __inline uint32_t
RkgDispHdmiQpDrmAttemptNext (uint32_t Outcome, uint32_t Pending, uint32_t PrevAttempt)
{
  return (Outcome == RKG_DISP_DRM_TRY_DEFERRED) ? PrevAttempt : Pending;
}

// 被守卫跳过（或控制器没上电）的序号要不要写一行 W：与上一次写过的序号不同才写，同一序号之后只计数。
// 纯算术，任意 IRQL。
static __inline uint32_t
RkgDispHdmiQpDrmDeferLog (uint32_t Seq, uint32_t LoggedSeq)
{
  return (Seq != LoggedSeq) ? 1u : 0u;
}

// ---- HDMI 2.0 高码率：显示器的 SCDC 与源端扰码 -----------------------------------------------------------------------
// 字符率高于 340 MHz 的 TMDS 输出要两端同时改：源端写控制器的 SCRAMB_CONFIG0 开扰码，显示器一侧经 DDC
// 写 SCDC 的 TMDS 配置（1/40 时钟比 + 扰码使能）。SCDC 的寄存器号与位取自
// [参考: EDK2 DwHdmiQpLib.h]，读写走 dispout_ddc.c 的 RkgDispDdcScdcRead / Write。
#define RKG_DISP_HDMIQP_SCRAMB_CONFIG0    0x960u   // SCRAMB_CONFIG0：写 1 开源自端扰码、写 0 关
#define RKG_DISP_HDMIQP_SCRAMB_ON         1u
#define RKG_DISP_HDMIQP_SCRAMB_OFF        0u

// 扰码状态的三档取值（这一口现在扰码开着没有）。SCRAMB_CONFIG0 与 DDC 的写数据寄存器都读不回来，所以状态只能
// 记在软件里：字段 Disp->Link[Port].State 所在的 RKG_DISP_LINK 结构体在 dispout.h，取值定义放本头，因为
// "这一拍动哪几步"的决定是纯函数（RkgDispCalcLinkSteps），它和主机单测都只包含本头，包含不进内核头 dispout.h。
#define RKG_DISP_LINK_STATE_OFF      0u   // 不扰码（字符率 ≤ 340 MHz，或已经关掉了）
#define RKG_DISP_LINK_STATE_ON       1u   // 正在扰码，SCRAMB_CONFIG0 最后一次写的是 1
#define RKG_DISP_LINK_STATE_UNKNOWN  2u   // 本驱动还没写过：源端与显示器可能留着上一次的扰码，见 RkgDispCalcLinkSteps
#define RKG_DISP_LINK_STATE_COUNT    3u   // 三档之外第一个没有定义的值：单测按它传入"未定义"的取值
// 开扰码那一路走到哪一步之后的扰码状态（实现在 dispout_calc.c）。Reached 取 RKG_DISP_LINK_ON_*：
//   NONE = 还没向显示器写 0x20（源端版本的读写不改扰码）：状态不变，回 Prev；
//   SINK = 已尝试写显示器的 0x20、序列没走完（第二笔失败、SCRAMB_CONFIG0 被拒）：两端可能各留一半，回"未知"，
//          下一次链路设置或关输出按"未知"清源端与显示器；
//   DONE = 两端都写完：回"开"。
#define RKG_DISP_LINK_ON_NONE  0u
#define RKG_DISP_LINK_ON_SINK  1u
#define RKG_DISP_LINK_ON_DONE  2u

#define RKG_DISP_SCDC_SINK_VERSION        0x01u    // 显示器版本（读）
#define RKG_DISP_SCDC_SRC_VERSION         0x02u    // 源端版本（写 min(显示器版本, 1)）
#define RKG_DISP_SCDC_TMDS_CONFIG         0x20u    // TMDS 配置（整字写低两位，保留位写 0；读只用于日志与守护）
#define RKG_DISP_SCDC_SCRAMBLER_STATUS    0x21u    // 扰码状态（读）
#define RKG_DISP_SCDC_STATUS_FLAGS        0x40u    // 状态标志（读）
#define RKG_DISP_SCDC_TMDS_RATIO_1_40     0x02u    // bit1：TMDS 时钟走字符率的 1/40
#define RKG_DISP_SCDC_TMDS_SCRAMBLE_EN    0x01u    // bit0：扰码使能
#define RKG_DISP_SCDC_TMDS_BOTH           0x03u    // 上面两位合起来
#define RKG_DISP_SCDC_STATUS_SCRAMBLED    0x01u    // 0x21 bit0 = 1：显示器已经在解扰码
#define RKG_DISP_SCDC_FLAGS_ALL           0x0Fu    // 0x40 的 bit0（时钟检测到）与 bit1~3（三条通道锁定）

// 两个等待：写比率位之后至少 1 ms 才写扰码位（Linux 的 drm_scdc_set_high_tmds_clock_ratio 注释写"至少 1 ms、
// 至多 100 ms"）[网页: drivers/gpu/drm/display/drm_scdc_helper.c]；源端 SCRAMB_CONFIG0 = 1 之后等 100 ms 再配信息帧
// 与工作模式，同一控制器的厂商驱动在这里 msleep(100)，注释 "Wait for resuming transmission of TMDS clock and data"
// [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:2870-2879]。
#define RKG_DISP_HDMIQP_RATIO_SETTLE_MS   1u
#define RKG_DISP_HDMIQP_SCRAMB_SETTLE_MS  100u

// 链路计划的拒因（RkgDispCalcLinkPlan 的返回值；0 = 通过）。判序从上到下，第一个命中的就是返回值：本表 1～7 的
// 行序与 dispout_calc.c 里比较的先后一致（PARAM 是接口检查，函数第一件事就判），改判序时两处一起改（英文名跟上）。
#define RKG_DISP_LINK_PLAN_OK         0u
#define RKG_DISP_LINK_PLAN_ZERO       1u    // 像素时钟为 0
#define RKG_DISP_LINK_PLAN_BPC        2u    // 位深不是 8 / 10 / 12 / 16 之一
#define RKG_DISP_LINK_PLAN_FRL        3u    // 字符率高于 600 000 kHz：要 HDMI 2.1 的 FRL 链路，不实施
#define RKG_DISP_LINK_PLAN_SWITCH     4u    // 像素时钟高于调用方给的上限（注册表开关 HdmiMaxPixelKhz 那条路按像素时钟比）
#define RKG_DISP_LINK_PLAN_SINK       5u    // 高于这台显示器的链路上限（按 EDID 算出来的值）
#define RKG_DISP_LINK_PLAN_NOEDID     6u    // 没有 EDID 且字符率高于 340 000 kHz：不知道显示器收不收，先命中这一条
#define RKG_DISP_LINK_PLAN_SCDC       7u    // 要扰码但显示器没声明 SCDC，写了它也解不出来
#define RKG_DISP_LINK_PLAN_PARAM      8u    // Out 为空指针
#define RKG_DISP_LINK_PLAN_COUNT      9u

// 一条模式要不要扰码、走哪一档时钟比，连同算出来的两个率一起返回。纯算术，实现在 dispout_calc.c。
typedef struct _RKG_DISP_LINK_PLAN {
  uint32_t PixelKhz;      // 输入的像素时钟（kHz），原样带回，日志与拒绝行都用它
  uint32_t Bpc;           // 每通道位数（8 / 10 / 12 / 16）
  uint32_t CharRateKhz;   // TMDS 字符率 = 像素时钟 × 位深 / 8（8 位 RGB 时等于像素时钟）
  uint32_t TmdsRateKhz;   // TMDS 码率 = 字符率 × 10，是 PHY 锁相环表与 lane 档位的单位
  uint32_t Scramble;      // 1 = 要扰码（字符率高于 340 000 kHz）
  uint32_t Lane140;       // 1 = TMDS 时钟走 1/40 档；与 Scramble 是同一个门槛的两种单位
} RKG_DISP_LINK_PLAN, *PRKG_DISP_LINK_PLAN;

// SCDC 的健康判定（每秒守护用）：判序是配置位 → 扰码状态 → 通道锁定，第一个不齐的项就是结果。
#define RKG_DISP_SCDC_HEALTH_OK         0u   // 三项都齐：链路是好的
#define RKG_DISP_SCDC_HEALTH_CFG_LOST   1u   // 0x20 的两位不齐：显示器重新上电或被别人清过，要重写
#define RKG_DISP_SCDC_HEALTH_NOT_SCRAMB 2u   // 0x21 bit0 = 0：配置位在，但显示器没在解扰码
#define RKG_DISP_SCDC_HEALTH_LANES      3u   // 0x40 不齐：没检到时钟或三条数据通道没都锁上
#define RKG_DISP_SCDC_HEALTH_COUNT      4u

// 这一拍的写入决定：扰码状态、要不要扰码、显示器是否声明 SCDC、真实 HPD 电平四格进函数，
// 出来的是"要不要动、动哪几步"。三个执行入口（LinkSet、LinkOff、守护的 ScdcRestore）都调它，"按扰码状态决定
// 动不动"的地方全仓库只有 dispout_calc.c 的这一处——决定与执行分成两处，接线与诊断才能核同一份判据。
// 返回下面的位或起来；0 = 零写入（一笔不写、控制器与 DDC 一个偏移都不访问）。纯函数，任意 IRQL。
#define RKG_DISP_LINK_STEP_NONE          0u     // 零写入
#define RKG_DISP_LINK_STEP_SCRAMB_ON     0x1u   // 整字写 SCRAMB_CONFIG0 = 1（这一偏移从不读）
#define RKG_DISP_LINK_STEP_SCDC_SET      0x2u   // 写显示器的 0x20：比率位 → 等 1 ms → 扰码位
#define RKG_DISP_LINK_STEP_SCRAMB_OFF    0x4u   // 整字写 SCRAMB_CONFIG0 = 0
#define RKG_DISP_LINK_STEP_SCDC_CLEAR    0x8u   // 写显示器的 0x20 = 0（不按读数决定写不写）
#define RKG_DISP_LINK_STEP_SCDC_REWRITE  0x10u  // 允许只重写显示器的两位（守护：源端还在扰码）

// ---- 输出位深：VO GRF 颜色字段的 [7:4] ------------------------------------------------------------------------------
// [7:4] 是位深（8 位 = 0、10 位 = 6），[3:0] 是编码（RGB = 0）。10 位时控制器配置在颜色格式那笔（掩码 [7:0]、
// 值 0）之后补一笔只改 [7:4] 的 hiword 写：写入值 = (0xF0 << 16) | (6 << 4)。8 位不补这一笔，写入与改前相同。
// [参考: docs/display/hdmi/controller/platform.md 的 GRF 颜色字段一节；主线 dw_hdmi_qp-rockchip.c
// （RK3588_COLOR_DEPTH_MASK GENMASK(7, 4)、RK3588_10BPC 0x6）]
#define RKG_DISP_HDMIQP_DEPTH_MASK      0xF0u    // [7:4] 位深字段
#define RKG_DISP_HDMIQP_DEPTH_8BPC      0u       // 8 位：[7:4] = 0
#define RKG_DISP_HDMIQP_DEPTH_10BPC     (6u << 4)  // 10 位：[7:4] = 6（10BPC）
// 颜色格式那一笔里的编码 [3:0]（0 = RGB、1 = YCbCr 4:2:2、2 = YCbCr 4:4:4、3 = YCbCr 4:2:0），与 RKG_DISP_WIRE_* 同值。
static __inline uint32_t
RkgDispHdmiQpColorVal (uint32_t Encoding)
{
  return Encoding & 0xFu;
}
// 位深那一笔的 hiword 写值。8 位回 (0xF0 << 16) | 0（驱动侧 8 位不写这一笔，只取 10 位的值）；其它值按 8 位算。
static __inline uint32_t
RkgDispHdmiQpDepthWrite (uint32_t Bpc)
{
  return ((uint32_t)RKG_DISP_HDMIQP_DEPTH_MASK << 16) |
         ((Bpc == 10u) ? (uint32_t)RKG_DISP_HDMIQP_DEPTH_10BPC : (uint32_t)RKG_DISP_HDMIQP_DEPTH_8BPC);
}

// ---- 执行入口（只有驱动侧用；主机单测不包含这一段） -----------------------------------------------------------------
// ---- DDC 的 I2CM：初始化与事务两层（实现在 dispout_calc.c，dispout_ddc.c 按它们的结果访问寄存器）。纯函数，任意 IRQL。
//   * RkgDispCalcDdcSclConfig：标准模式 SCL 高低电平计数（I2CM_SM_SCL_CONFIG0 的整字）。
//   * RkgDispCalcDdcStartActs：事务开头，Ready = 本口"已初始化"标记。
//   * RkgDispCalcDdcByteActs：一笔字节传输等到 Status（MAINUNIT_1_INT_STATUS 的三位，0 = 超时）之后。
//     上面两个函数的 NoFlush 非 0 时软复位之后不丢弃一笔（HdmiTestMask bit11 的对照），回值是 RKG_DISP_DDC_ACT_* 的组合。
//   * RkgDispCalcDdcWaitStep：等完成位的下一步（忙等、睡眠或超时），见下面的常量。
//   * RkgDispCalcDdcReadyNext：本口"已初始化"标记在一次初始化做完、初始化失败或被清除（RKG_DISP_DDC_READY_EV_*）之后的
//     新值。读、改、写都在本口 DdcLock 里，清除因此不会落在"读到 0"与"初始化后置 1"之间而丢失，标记不需要代号。
#define RKG_DISP_DDC_STATUS_DONE      0x1u   // MAINUNIT_1_INT_STATUS：I2CM 操作完成
#define RKG_DISP_DDC_STATUS_READ_REQ  0x2u   // 读请求
#define RKG_DISP_DDC_STATUS_NACK      0x4u   // 收到 NACK
#define RKG_DISP_DDC_ACT_INIT   0x01u  // 初始化：软复位、写 SCL 计数、清 FM_EN、清完成与 NACK，随后置"已初始化"
#define RKG_DISP_DDC_ACT_RESET  0x02u  // 出错后的软复位：写 I2CM_CONTROL0 = 1、清操作位
#define RKG_DISP_DDC_ACT_FLUSH  0x04u  // 丢弃读一笔（软复位之后的第一笔早报完成）
#define RKG_DISP_DDC_ACT_DELAY  0x08u  // NACK 之后等 10 ms
#define RKG_DISP_DDC_ACT_RETRY  0x10u  // 重试这一字节
#define RKG_DISP_DDC_ACT_TAKE   0x20u  // 这一笔成功：读则取 RDDATA
// 一笔字节传输等完成位的两段（RkgDispCalcDdcWaitStep，Elapsed 是自触发起的微秒数）：前 RKG_DISP_DDC_SPIN_US 内每
// 50 µs 忙等一次，正常的一笔都在这一段里结束（单字节读约 0.4 ms，EDID 128 字节 59～80 ms，开发板实测）；之后每次睡
// 1 ms（KeDelayExecutionThread，实际按系统时钟中断的粒度醒来，常见 15.6 ms）再读，满 20 ms 判超时。超时与卡住的总线
// 因此不再整段忙等。厂商驱动同一处用 wait_for_completion_timeout(HZ / 10) 睡着等中断
// [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1174]；本驱动不接控制器的中断线，只能轮询。
// 忙等段的长度无参考：取正常一笔耗时的 3 倍以上，又不至于让睡眠的粒度落在正常一笔上 [推断]。
#define RKG_DISP_DDC_POLL_US      50u
#define RKG_DISP_DDC_SPIN_US      2000u
#define RKG_DISP_DDC_BYTE_TMO_US  20000u
#define RKG_DISP_DDC_SLEEP_MS     1u
#define RKG_DISP_DDC_WAIT_SPIN    0u    // 忙等 50 µs 再读
#define RKG_DISP_DDC_WAIT_SLEEP   1u    // 睡 1 ms 再读
#define RKG_DISP_DDC_WAIT_TIMEOUT 2u    // 不再等：这一笔超时
#define RKG_DISP_DDC_READY_EV_INIT_OK   0u   // 事务开头做了初始化，过程中没有失败：置 1
#define RKG_DISP_DDC_READY_EV_INIT_FAIL 1u   // 做了初始化但有一笔被拒或失败：保持 0，下一次事务再做
#define RKG_DISP_DDC_READY_EV_INVALIDATE 2u  // PHY 写锁相环、lane 或关断，控制器配置，DDC/CI 切回 HDMI 功能：清 0
#define RKG_DISP_DDC_REFCLK_HZ  428571429u  // hdmi 控制器参考时钟（TIMER_BASE_CONFIG0 的开发板实测值）
#define RKG_DISP_DDC_SCL_NS     5000u       // 标准模式 SCL 高低电平各 5000 ns（厂商驱动的缺省值）

// ---- DDC 入口失败的归类与交给调用方的细节 ----------------------------------------------------------------------------
// DDC 入口（dispout_ddc.c）、SCDC 守护（dispout_hpd.c）、守护的重写入口（dispout_hdmiqp.c）与定级别的两个纯函数
// RkgDispCalcDdcFailLevel、RkgDispCalcScdcWatchFailLevel（dispout_calc.c）共用。本头末尾内核段的原型也要用，
// 所以放在纯头段。

// 经 I2CM 的 SCDC 读写与 HDCP 探测的失败归类。Disp->DdcScdcFail* 与 DdcHdcpFail* 按它计数，位图的位 = 1 << 归类。
#define RKG_DISP_DDC_FAIL_CMU      0u   // CMU_STATUS 有三路时钟没全开，本口一个高位偏移都不访问
#define RKG_DISP_DDC_FAIL_HPD      1u   // HPD 是低的：进传输之前就是低的，或传输途中掉下去
#define RKG_DISP_DDC_FAIL_BUDGET   2u   // 超过整次传输的时间上限
#define RKG_DISP_DDC_FAIL_RETRY    3u   // 单字节重试到顶：超时或 NACK
#define RKG_DISP_DDC_FAIL_REFUSED  4u   // 传输被拒：端口 0 的控制器访问白名单，或开关不许第一个口访问 hdmi0
#define RKG_DISP_DDC_FAIL_MMAP     5u   // 本口的控制器窗或 SYS_GRF 没映射上
#define RKG_DISP_DDC_FAIL_PARAM    6u   // 调用方传的寄存器号、字节数或值不合格，端口号不是显示口，显示上下文或读缓冲为空
#define RKG_DISP_DDC_FAIL_NOTREADY 7u   // 本口现在做不了：没有显示源、端口表没有本口的基址，或重写入口受理时扰码不是"开"
#define RKG_DISP_DDC_FAIL_COUNT    8u
#define RKG_DISP_DDC_FAIL_NONE     0xFFFFFFFFu   // DDC 入口没有失败（RKG_DISP_DDC_FAILINFO 的初值）

// RkgDispDdcScdcReadEx 与 RkgDispDdcScdcWriteEx 交给调用方的失败细节。调用方传非空 Info = 失败由调用方定级并写行：
// 入口不写 E 行、不置"这个口这个原因写过 E"的位，调用方按这里的各项写自己的行。每秒守护传 Info，其余调用方不传。
typedef struct _RKG_DISP_DDC_FAILINFO {
  uint32_t    Why;       // 失败的归类（RKG_DISP_DDC_FAIL_*）；没有失败时是 RKG_DISP_DDC_FAIL_NONE
  const char *Reason;    // 失败原因的英文文字；不为空
  uint32_t    Reg;       // SCDC 寄存器号
  uint32_t    Val;       // 读是请求的字节数，写是要写的值
  uint32_t    Timeouts;  // 这次事务里超时的笔数；进传输之前就失败的为 0
  uint32_t    Nacks;     // 这次事务里收到 NACK 的笔数；进传输之前就失败的为 0
} RKG_DISP_DDC_FAILINFO, *PRKG_DISP_DDC_FAILINFO;

// 写成"没有失败"。DDC 的两个 Ex 入口与重写入口一进来先调它，所以调用方在任何返回值之后读到的都是有定义的值。
static __inline void
RkgDispDdcFailInfoInit (RKG_DISP_DDC_FAILINFO *Info, uint32_t Reg, uint32_t Val)
{
  Info->Why = RKG_DISP_DDC_FAIL_NONE;
  Info->Reason = "no ddc failure";
  Info->Reg = Reg;
  Info->Val = Val;
  Info->Timeouts = 0u;
  Info->Nacks = 0u;
}

// 空参数判定：DDC 的两个 Ex 入口在 Init 之后调它，写入口没有字节缓冲，HasBuf 传 0。*Info 非空时写入归类
// RKG_DISP_DDC_FAIL_PARAM 与具体原因（对象、参数名与取值），调用方就不会把这一次 STATUS_INVALID_PARAMETER
// 读成"没有 DDC 失败"；*Info 为空时一个字段都不写，不带失败细节的调用方与改前相同。返回 RKG_DISP_DDC_FAIL_NONE
// 表示参数合格。Reg、Val、Timeouts、Nacks 保持 Init 填的请求值，调用方的行里照旧写出偏移与取值。
static __inline uint32_t
RkgDispDdcFailInfoParam (RKG_DISP_DDC_FAILINFO *Info, const void *Disp, const void *Buf, uint32_t HasBuf)
{
  if (Disp != NULL && (HasBuf == 0u || Buf != NULL)) {
    return RKG_DISP_DDC_FAIL_NONE;
  }
  if (Info != NULL) {
    Info->Why = RKG_DISP_DDC_FAIL_PARAM;
    Info->Reason = (Disp == NULL) ? "the display context is null (parameter disp, value null)"
                                  : "the read buffer is null (parameter buf, value null)";
  }
  return RKG_DISP_DDC_FAIL_PARAM;
}

// 重写入口自己的两个防御分支的失败归类。这两条不经过 DDC 入口，*Info 若不写就留着"没有 DDC 失败"，守护按它写出的
// 行会说 "no ddc failure"：端口号不是显示口按参数不合格（RKG_DISP_DDC_FAIL_PARAM）归类；扰码状态不是"开"时入口
// 现在不该动显示器，按"本口现在做不了"（RKG_DISP_DDC_FAIL_NOTREADY）归类，原因里的取值按关、未知、三档之外分三句，
// 与 RkgDispCalcLinkStateName 同一套说法。*Info 为空时一个字段都不写，不带失败细节的调用方与改前相同。Reg、Val、
// Timeouts、Nacks 保持 Init 填的值。两个都回写入的归类；这一步不该判失败时返回 RKG_DISP_DDC_FAIL_NONE。
static __inline uint32_t
RkgDispDdcFailInfoRestorePort (RKG_DISP_DDC_FAILINFO *Info, uint32_t Port)
{
  if (Port < RKG_DISP_PORT_COUNT) {
    return RKG_DISP_DDC_FAIL_NONE;
  }
  if (Info != NULL) {
    Info->Why = RKG_DISP_DDC_FAIL_PARAM;
    Info->Reason = "the port is not a display port";
  }
  return RKG_DISP_DDC_FAIL_PARAM;
}

// 扰码状态不是"开"：源端没在扰码，写那两位反而把不扰码的模式带偏，所以这一拍一笔都不写。State 是调用方读到的
// 扰码状态（RKG_DISP_LINK_STATE_*）。原因按实际取值分句，调用方的行里能看出是哪一档，不必再去看别处。
static __inline uint32_t
RkgDispDdcFailInfoRestoreState (RKG_DISP_DDC_FAILINFO *Info, uint32_t State)
{
  const char *Text;

  if (State == RKG_DISP_LINK_STATE_ON) {
    return RKG_DISP_DDC_FAIL_NONE;
  }
  if (State == RKG_DISP_LINK_STATE_OFF) {
    Text = "the scrambler state is off, the sink tmds config is not rewritten";
  } else if (State == RKG_DISP_LINK_STATE_UNKNOWN) {
    Text = "the scrambler state is unknown, the sink tmds config is not rewritten";
  } else {
    Text = "the scrambler state is not a state value, the sink tmds config is not rewritten";
  }
  if (Info != NULL) {
    Info->Why = RKG_DISP_DDC_FAIL_NOTREADY;
    Info->Reason = Text;
  }
  return RKG_DISP_DDC_FAIL_NOTREADY;
}

#endif  // DISPOUT_HDMIQP_H

// 执行入口段另有守卫：纯函数段可能经 dispout_calc.h 先于 dispout.h 的 RKG_DISP 被包含，这一段的原型用
// PRKG_DISP，要等 dispout.h 定义了 RKG_DISP_CTX_DECLARED 之后再包含本头时才展开。
#if defined(_NTDDK_) && defined(RKG_DISP_CTX_DECLARED) && !defined(DISPOUT_HDMIQP_KERNEL_H)
#define DISPOUT_HDMIQP_KERNEL_H

#include "rk3588gpu.h"

// GRF 复用（EDK2 DwHdmiQpSetIomux 的 hdmi1 分支）：本口 VO GRF 的 SCLIN/SDAIN/MODE/I2S_SEL、
// SYS_GRF 的 HPD 通路位（只动本口那一位）、VO GRF 的 GRANT_SEL。读回已是目标值的寄存器跳过并记日志。
// PrepReadOnly 的口（端口 0）只读核对 GRF 与 TX_ON、一笔不写，结果同 CtrlConfig 开头那道核对。
// 成功返回 TRUE；参数不合格或映射失败返回 FALSE（此时一笔寄存器都不写）。PASSIVE，调用方持 Disp->Lock。
BOOLEAN RkgDispHdmiQpGrfIomux(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// TX_ON：本口 GPIO 引脚置输出高（先将数据寄存器置高再切方向，避免切换瞬间驱动低），不读改写，hiword 单位写。
// 读回已是输出高就不写。进入前的状态记在模块静态量里，RkgDispHdmiQpTxOnRestore 按它恢复。
// PrepReadOnly 的口（端口 0）只读核对，GPIO 一笔不写。
// 成功返回 TRUE；参数不合格或映射失败返回 FALSE（此时未改任何寄存器）。
BOOLEAN RkgDispHdmiQpTxOnSet(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// TX_ON 恢复到进入前状态：本次启动改过才写回（先数据后退电平，顺序与置位同向）；没改过是空操作，不打日志。
// PrepReadOnly 的口（端口 0）从不改 TX_ON，恢复什么都不做。停止设备与失败收口共用。PASSIVE。
VOID RkgDispHdmiQpTxOnRestore(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// 控制器配置（EDK2 DwHdmiQpSetup :977-1031 去掉 SCDC 与 avmute）：Avi 是本口当前模式的 AVI 参数
// （模式的 VIC、AVI 实际写的 AviVic、量化范围 Q、QS/QY 与来源，来源只用于日志与去重）；Bpc 是线路位深（8 或 10，位深策略的输出），
// 10 位时步骤 1 补一笔 GRF [7:4] = 6 的写。
// 访问 0xB0 以外的任何控制器寄存器之前先读 CMU_STATUS，IPI_CLK_OFF / VIDQPCLK_OFF / LINKQPCLK_OFF 全 0
// 才放行（三路时钟都开）。三路时钟随本口 VP 的像素流开与关：换模式把 VP 撤回再点亮之后，CMU 重新放开
// 这三路要等像素流稳定（开发板实测：提交确认后 13~26 µs 读仍是 0x24a，同一拍重读或几十 ms 后是 0x255），
// 因此 off 位不全 0 时按 RKG_DISP_HDMIQP_CMU_WAIT_* 的预算与间隔轮询；超时仍关着时判失败返回 FALSE
// （跳过会留下没配控制器的输出，第二个口会出坏画面、第一个口会停在旧内容，开发板已有记录）。
// 顺序：颜色格式（RGB，位深按 Bpc）→ HDCP2LOGIC_CONFIG0 bypass → LINK_CONFIG0 HDMI 模式 →
// FRAME_COMPOSER_CONFIG9 KEEPOUT_REKEY → AVI 信息帧（AviVic 与 Q，使能 PKTSCHED 的 AVI）→ 清 VSI_TX_EN →
// 读 CMU_STATUS 打日志。每步写之前落盘（GpuLogPersist）。
// 端口 0：先只读核对固件做好的一次性准备（GRF 与 TX_ON），对不上返回 FALSE、控制器一个偏移都不访问；
// 之后每笔控制器访问过 hdmi0 白名单（RkgDispCalcHdmi0Access），有一笔被拒就整次返回 FALSE。
// 时钟全开（含等待后开）返回 TRUE；参数不合格、映射失败、白名单拒笔或等待超时返回 FALSE。
typedef struct _RKG_DISP_HDMIQP_AVI_CFG {
  uint32_t Vic;       // 点亮模式的 CTA VIC；量化范围与日志按它，0 = 模式没有 CTA VIC
  uint32_t AviVic;    // AVI 实际写的 VIC（第二个口由 RkgDispHdmiQpAviVic 的规则算出，第一个口等于 Vic）
  uint32_t HdmiVic;   // HDMI 1.4b 四档 4K 的 HDMI VIC（95→1、94→2、93→3、98→4，其余 0；日志用）
  uint32_t Q;         // RKG_DISP_AVI_RANGE_*（0 缺省、1 有限、2 全范围）
  uint32_t Qs;        // EDID 视频能力块的 QS（bit6，1 = RGB 量化范围可选）
  uint32_t Qy;        // EDID 视频能力块的 QY（bit7，1 = YCbCr 量化范围可选）
  uint32_t Source;    // RKG_DISP_AVI_SRC_*（日志与"同一原因只写第一次"的键）
  uint32_t Encoding;  // 线路编码（0 RGB、1 YCbCr 4:2:2、2 YCbCr 4:4:4、3 YCbCr 4:2:0），写 AVI 的 Y 字段
  uint32_t Colorimetry; // 色度（0 = 不写、1 = BT.2020），写 AVI 数据字节 2 的 C 与数据字节 3 的 EC
} RKG_DISP_HDMIQP_AVI_CFG, *PRKG_DISP_HDMIQP_AVI_CFG;

BOOLEAN RkgDispHdmiQpCtrlConfig(_Inout_ PRKG_DISP Disp, _In_ ULONG Port,
                                _In_ const RKG_DISP_HDMIQP_AVI_CFG *Avi, _In_ uint32_t Bpc);

// 只重写 AVI 信息帧五个字与 PKT_EN 的 AVI 使能位。第二个口第一次点亮时 AVI 在 EDID 读之前写，
// 只能写 Q = 0；EDID 读到之后同一模式不再重配控制器时用这个入口按新的 Q 补写一次。CMU 守卫照 CtrlConfig：
// 时钟没全开时不写，*Skipped = TRUE 并返回 TRUE。PASSIVE，调用方持 Disp->Lock。
BOOLEAN RkgDispHdmiQpAviRewrite(_Inout_ PRKG_DISP Disp, _In_ ULONG Port,
                                _In_ const RKG_DISP_HDMIQP_AVI_CFG *Avi, _Out_ BOOLEAN *Skipped);

// 只按目标记录的内容类型重写 AVI 数据字节 3 的 ITC 与数据字节 5 的 CN，不重配控制器、不改线路编码与位深。用本口最后一次
// 真正写成的 AVI 参数（Disp->InfoFrame.AviLast[Port]）重建同一帧。本口还没有写成过 AVI、参数不合格或映射失败时返回 FALSE 并
// 写 *Why；CMU 守卫放行才写，跳过时返回 FALSE、*Skipped = TRUE（原因写进 *Why）。返回 TRUE 表示五个字真的写了。
// PASSIVE，调用方持 Disp->Lock。
BOOLEAN RkgDispHdmiQpAviContentSet(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ BOOLEAN *Skipped,
                                   _Out_ PCSTR *Why);

// 写或停 DRM 静态元数据信息帧。Frame 是 30 字节帧（RkgDispHdmiQpDrmFrame 的输出），为空表示只清
// DRMI_TX_EN；Seq 是调用方给的待写序号，写成功后记进本口状态。给帧时：清 DRMI_TX_EN → 写八个字（0xC60～0xC7C）
// → 清 DRMI_FIELDRATE → 置 DRMI_TX_EN → 读回八个字与使能位比对；给空时只清使能并读回。每口记"在发与否、当前帧、
// 已写序号"（Disp->InfoFrame.Drm[Port]）。换帧写一行（端口、EOTF、最大母版亮度、MaxCLL、校验和、读回结果），同一帧重写只加
// 计数、不再写日志。CMU 守卫照 AviRewrite：时钟没全开时不写、*Skipped = TRUE 并返回 TRUE。端口 0 先做一次性准备
// 核对，每笔访问过 hdmi0 白名单。PASSIVE，调用方持 Disp->Lock。
BOOLEAN RkgDispHdmiQpDrmFrameSet(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_ const uint8_t *Frame,
                                 _In_ uint32_t Seq, _Out_opt_ BOOLEAN *Skipped, _Out_opt_ PCSTR *Why);

// 写 HDMI 厂商信息帧。State 只取 RKG_DISP_VSI_STATE_3D / RKG_DISP_VSI_STATE_2D_TRAILER：
// 清 VSI_TX_EN → 写三个 PKT_VSI_CONTENTS 字 → 清 VSI_FIELDRATE → 置 VSI_TX_EN → 读回三个内容字、
// FIELDRATE 与使能位比对。LogClockKhz / LogWidth / LogHeight 只进状态行，帧内容不依赖它们。
// 只有读回全部吻合才记 State；写入后的访问或读返回失败记 UNKNOWN（硬件可能已经在发另一份帧），开头前提失败的
// 一笔未写、状态不动。时钟守卫与 DRM 信息帧同一口径；时钟关着时返回 TRUE 且 *Skipped = TRUE，状态同样不动。
// PASSIVE，调用方持 Disp->Lock。
BOOLEAN RkgDispHdmiQpVsiFrameSet(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t State,
                                 _In_ uint32_t LogClockKhz, _In_ uint32_t LogWidth, _In_ uint32_t LogHeight,
                                 _Out_opt_ BOOLEAN *Skipped, _Out_opt_ PCSTR *Why);

// 停 HDMI 厂商信息帧：只清 VSI_TX_EN 并读回核对，只有读回确认清掉才记 RKG_DISP_VSI_STATE_OFF。
// 清位后的访问失败记 UNKNOWN；读回确认使能仍在时状态不动（硬件确定还在发原先那份）。时钟守卫跳过一笔未写、
// 状态也不动。用于拔线、停止设备与关输出；从未发过的口通常由调用方先判掉，不多一笔访问。
BOOLEAN RkgDispHdmiQpVsiOff(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_opt_ BOOLEAN *Skipped,
                            _Out_opt_ PCSTR *Why);

// 热插拔线程每一拍调一次。对 HDR 开着（本目标记录生效且输出色彩空间是 12）、为本口提供画面的源待写序号
// 与本口最后写成的序号不同的口，持 Disp->Lock 用 RkgDispHdmiQpDrmFrameSet 重写信息帧。锁序：只拿
// Disp->Lock，不拿 DdcLock。PASSIVE。回这一拍重写了几个口（0 表示没有要写的）。
uint32_t RkgDispHdmiQpDrmTick(_Inout_ PRKG_DISP Disp);

// 按序号锁读源 Feed 的待写槽（RkgDispHdmiQpHdrMetaSeqOk）：读到一份完整的元数据时 *Meta 是那 28 字节、*Seq 是它的
// 序号（偶数；0 = 还没收到过元数据，*Meta 清零），返回 TRUE；重读 RKG_DISP_HDR_META_READ_TRIES 次仍在写，返回 FALSE，
// *Seq 回最后一次读到的序号。RkgDispModeHdrInfo 与 RkgDispHdmiQpDrmTick 共用。任意 IRQL（不拿锁、不等待）。
BOOLEAN RkgDispHdmiQpHdrMetaRead(_In_ PRKG_DISP Disp, _In_ ULONG Feed, _Out_ RKG_DISP_HDR10_METADATA *Meta,
                                 _Out_ uint32_t *Seq);

// 清 avmute（EDK2 DwHdmiQpSetup 收尾 :1033-1038：延时 50 µs → PKTSCHED_PKT_CONTROL0 = 2 →
// PKTSCHED_PKT_EN 置 GCP_TX_EN）。前提由调用方保证：控制器配置已实际做过（CMU 守卫放行）——守卫跳过时
// 绝不调用（没有控制器配置就没有 avmute 清除）。端口 0 的两笔同样过 hdmi0 白名单。PASSIVE。
BOOLEAN RkgDispHdmiQpAvmuteClear(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// 置 avmute 分两步的入口（BSP 停用与换模式之前）：控制器三路时钟有关着的位时一笔不写、返回 FALSE（原因每口只写一次）。
// Begin 只写并记下时刻（不等），Settle 等余下的时间（总时长仍是 50 ms）。停止路径按原次序做完
// avmute 之前的步骤之后调 Begin，由第一个口写回里的 100 ms 扰码稳定承担这段等待，再调 Settle；单独调 Begin 而不调
// Settle 时不会等。PASSIVE，持 Disp->Lock。
BOOLEAN RkgDispHdmiQpAvmuteSetBegin(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
VOID RkgDispHdmiQpAvmuteSetSettle(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// ---- 扰码与显示器 SCDC 的开、关与重写 -------------------------------------------------------------------------------
// 链路设置：按 Plan 决定开还是关扰码。调用方持 Disp->Lock、PASSIVE，位置在控制器配置之后、PHY lane 之前
// （点亮序列编排，本张没有调用方）。动哪几步由 RkgDispCalcLinkSteps 算（按状态决定动不动的地方只有那一处），本入口只执行。
// 开（Plan->Scramble = 1）：本口过 CMU_STATUS 守卫 → 读 0x01（失败或读数不合规范只记，不写 0x02）→ 按
// RkgDispCalcScdcSourceVersion 写 0x02（失败只记）→ 读 0x20（只进日志）→ 写 0x20 = 0x02 → 等 1 ms → 写 0x20 = 0x03
// → 整字写 SCRAMB_CONFIG0 = 1（从不读它）→ 等 SCRAMB_SETTLE_MS（100 ms）→ 状态记"开"。0x20 的两笔写任一笔失败都返回 FALSE 并把 *Why 写成
// "scdc tmds_config write failed"：这时显示器一定解不出扰码信号，调用方按现有的回落改点 1080p60。
// 关（Plan->Scramble = 0）：取 RkgDispCalcLinkSteps 的决定。状态"开"时写 SCRAMB_CONFIG0 = 0；状态"未知"且显示器声明
// SCDC 时也写这一笔；显示器声明 SCDC（ScdcPresent = 1）且本口真实 HPD 为高时再读 0x20（只进日志）、写 0x20 = 0；
// 状态记"关"。状态是"关"、或"未知"而显示器没声明 SCDC 时一笔不写、一个偏移也不访问，所以 Linkr 与缺省开机
// （1080p60）的写入序列与改动前相同。
// ScdcPresent 由调用方按这台显示器的 EDID 给（HfScdcPresent）；HPD 判的是 SYS_GRF 的原始电平位，
// 不经测试开关。成功返回 TRUE（*Why = NULL）；参数不合格、时钟守卫不过、映射失败、0x20 读写失败或端口 0 的
// 白名单拒掉 SCRAMB_CONFIG0 时返回 FALSE 并写 *Why。
BOOLEAN RkgDispHdmiQpLinkSet(_Inout_ PRKG_DISP Disp, _In_ ULONG Port,
                             _In_ const RKG_DISP_LINK_PLAN *Plan, _In_ ULONG ScdcPresent,
                             _Out_opt_ PCSTR *Why);

// 关扰码并清显示器的 SCDC：停设备与关输出用。调用方在关图层与撤回视频端口之前调：撤回 VP1 之后
// 控制器的 ipi 与 vidqp 两路时钟就关了，时钟守卫不放行，扰码关不掉。
// 动哪几步与链路设置的"关"那一路同一个决定（RkgDispCalcLinkSteps 按状态、不扰码、ScdcPresent 与真实 HPD 算）。
// 状态"未知"而控制器时钟已经关着时（恢复路径里本口已被停掉）一笔不写、不算失败，状态留"未知"，下一次点亮按它写；
// 状态"开"时时钟关着仍按失败写 E 行。返回 FALSE 时状态不变（调用方记一行，不改点亮的成败）。
// PASSIVE，调用方持 Disp->Lock。
BOOLEAN RkgDispHdmiQpLinkOff(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG ScdcPresent);

// 重写显示器的 SCDC：只给每秒守护用。调用方持 Disp->Lock。只写 0x20 = 0x02 → 等 1 ms → 0x20 = 0x03（不读），
// 不动 SCRAMB_CONFIG0（源端一直在扰码，只有显示器那侧的配置位掉了）。受理与否取同一个决定的
// RKG_DISP_LINK_STEP_SCDC_REWRITE 那一格（源端状态是"开"才受理），本入口不再自己比状态。
// 成功不写日志（每秒一次会让重复行占满日志）。返回 FALSE 时 *Why 给这一步的英文原因，*Info 给失败细节：DDC 入口失败时是入口的
// 归类与原因，入口没访问总线就返回的两条（Disp 为空、端口号越界）按 RKG_DISP_DDC_FAIL_PARAM，扰码状态不是"开"
// （这一拍不该重写）按 RKG_DISP_DDC_FAIL_NOTREADY；守护按 Info->Why 定级并写行，不会印出"没有 DDC 失败"。
// *Info 为空时一个字段都不写，不带失败细节的调用方与改前相同。
// 写的那一刻 HPD 低或本口时钟关着时不加 FailCount：这两种不是链路的故障。
BOOLEAN RkgDispHdmiQpScdcRestore(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_opt_ PCSTR *Why,
                                 _Out_opt_ RKG_DISP_DDC_FAILINFO *Info);

// ---- 音频寄存器的访问：第一个口逐笔过 hdmi0 白名单 ---------------------------------------------------------------
// 音频配置的两个口共用一份写入计划。端口 1 的控制器不受白名单限制；端口 0 的每一笔读写都要过
// RkgDispCalcHdmi0Access，被拒的那一笔不访问，按偏移写一行 E（同一笔只写第一次，之后计数）。调用方先给出本口的
// 控制器窗（调用方自己映射与解映射），再用 Read / Write / Mod；Mod 要求读、写两个方向都放行。
// PASSIVE，调用方持 Disp->Lock。
typedef struct _RKG_DISP_HDMIQP_AUDIO_IO {
  volatile ULONG *Hdmi;      // 本口控制器窗；NULL = 没映射
  ULONG           Port;      // 0 = hdmi0（过白名单），1 = hdmi1
} RKG_DISP_HDMIQP_AUDIO_IO, *PRKG_DISP_HDMIQP_AUDIO_IO;

VOID RkgDispHdmiQpAudioIoInit(_In_ ULONG Port, _In_ volatile ULONG *Hdmi, _Out_ PRKG_DISP_HDMIQP_AUDIO_IO Io);
BOOLEAN RkgDispHdmiQpAudioRead(_In_ PRKG_DISP_HDMIQP_AUDIO_IO Io, _In_ ULONG Off, _Out_ PULONG Value);
BOOLEAN RkgDispHdmiQpAudioWrite(_In_ PRKG_DISP_HDMIQP_AUDIO_IO Io, _In_ ULONG Off, _In_ ULONG Value);
BOOLEAN RkgDispHdmiQpAudioMod(_In_ PRKG_DISP_HDMIQP_AUDIO_IO Io, _In_ ULONG Off, _In_ ULONG Mask, _In_ ULONG Value);

#endif // _NTDDK_
