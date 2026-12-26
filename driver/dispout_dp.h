// dispout_dp.h：DP0 控制器（DesignWare DP 发送控制器）的寄存器、纯函数与执行入口——AUX 请求的编码与应答的
// 判读、DPCD 能力的解析、链路参数的选择与降速、链路训练的状态判读与调整、单流视频参数与 VSC SDP 的计算、HDR10 的
// 输出色彩空间与 HDR 静态元数据 SDP，以及 AUX 系统接口（GUID_DXGK_DP_INTERFACE）的入参核对与 I2C-over-AUX 的请求序列。
// 文档：DPA-OUT-CTRL
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 为什么放纯头：这些都是位操作与整数算式，放本头就能在电脑上逐项核对（test/hosttest_dp.c）；读写寄存器、
// 发 AUX、等待与调组合 PHY 放在 dispout_dp.c。
// 寄存器、AUX、链路训练与视频参数的外部事实见 docs/external/dw-dp/README.md，本模块的做法见
// docs/usbc-dp/output/controller/design.md。
// 本头的前半不包含 ntddk.h、rk3588gpu.h，可被主机自测直接包含；执行入口的结构与原型在末尾的 _NTDDK_ 段。
#pragma once

#include "dispout_regs.h"   // uint32_t/uint8_t

// ---- 寄存器（相对 DP0 窗口 0xFDE50000） -----------------------------------------------------------------------------
// TRM 第二册 9.4：三个寄存器均只读，CONFIG_REG1 的 bit18:16 为流数、bit21:19 为像素模式。
#define RKG_DP_REG_VERSION_NUMBER        0x0000u
#define RKG_DP_REG_VERSION_TYPE          0x0004u
#define RKG_DP_REG_CONFIG_REG1           0x0100u
#define RKG_DP_REG_CCTL                  0x0200u
#define RKG_DP_CCTL_SCRAMBLE_DIS         0x00000001u
#define RKG_DP_CCTL_ENHANCE_FRAMING      0x00000002u
#define RKG_DP_CCTL_FAST_LINK_TRAIN      0x00000004u
#define RKG_DP_CCTL_FORCE_HPD            0x00000010u
#define RKG_DP_REG_SOFT_RESET_CTRL       0x0204u
#define RKG_DP_SOFT_RESET_CONTROLLER     0x00000001u
#define RKG_DP_SOFT_RESET_AUDIO_SAMPLER  0x00000008u
#define RKG_DP_REG_VSAMPLE_CTRL          0x0300u
#define RKG_DP_VSAMPLE_STREAM_ENABLE     0x00000020u
#define RKG_DP_VSAMPLE_MAPPING_SHIFT     16u
#define RKG_DP_VSAMPLE_MAPPING_MASK      0x001F0000u
#define RKG_DP_VSAMPLE_PIXEL_MODE_SHIFT  21u
#define RKG_DP_VSAMPLE_PIXEL_MODE_MASK   0x00600000u
#define RKG_DP_REG_VINPUT_POLARITY       0x030Cu
#define RKG_DP_REG_VIDEO_CONFIG1         0x0310u
#define RKG_DP_REG_VIDEO_CONFIG2         0x0314u
#define RKG_DP_REG_VIDEO_CONFIG3         0x0318u
#define RKG_DP_REG_VIDEO_CONFIG4         0x031Cu
#define RKG_DP_REG_VIDEO_CONFIG5         0x0320u
#define RKG_DP_REG_VIDEO_MSA1            0x0324u
#define RKG_DP_REG_VIDEO_MSA2            0x0328u
#define RKG_DP_REG_VIDEO_MSA3            0x032Cu
#define RKG_DP_REG_VIDEO_HBLANK_INTERVAL 0x0330u
// 音频输入与 SDP：AUD_CONFIG1（TRM 第 9.3.6 节的音频采样与第 1648 行起的逐位、复位值 0x12001202）、两个控制
// 寄存器（第 1762、1829 行起）与 SDP 寄存器组（第 1958 行起，基址 0x0600）。
#define RKG_DP_REG_AUD_CONFIG1           0x0400u
#define RKG_DP_AUD_TIMESTAMP_VERSION_SHIFT 24u   // bit29:24，DP 1.3 起写 0x12
#define RKG_DP_AUD_TIMESTAMP_VERSION_MASK 0x3F000000u
#define RKG_DP_AUD_TIMESTAMP_VERSION_RESET 0x12u
#define RKG_DP_AUD_PACKET_ID_SHIFT       16u     // bit23:16，多路音频流时区分音频 SDP
#define RKG_DP_AUD_PACKET_ID_MASK        0x00FF0000u
#define RKG_DP_AUD_MUTE                  0x00008000u   // bit15，VB-ID 的 AudioMute_Flag
#define RKG_DP_AUD_NUM_CHANNELS_SHIFT    12u     // bit14:12：0 = 1 声道、1 = 2 声道、其余 = 8 声道
#define RKG_DP_AUD_NUM_CHANNELS_MASK     0x00007000u
#define RKG_DP_AUD_HBR_MODE              0x00000400u   // bit10
#define RKG_DP_AUD_DATA_WIDTH_SHIFT      5u      // bit9:5，16～24 直接写位宽本身
#define RKG_DP_AUD_DATA_WIDTH_MASK       0x000003E0u
#define RKG_DP_AUD_DATA_IN_EN_SHIFT      1u      // bit4:1，每位置一对声道；0 表示没有声道有采样
#define RKG_DP_AUD_DATA_IN_EN_MASK       0x0000001Eu
#define RKG_DP_AUD_INF_SELECT            0x00000001u   // bit0：0 = I2S、1 = SPDIF
#define RKG_DP_REG_SDP_VERTICAL_CTRL     0x0500u
#define RKG_DP_SDP_EN_AUDIO_TIMESTAMP    0x00000001u   // bit0：时间戳 SDP，载荷由控制器生成
#define RKG_DP_SDP_EN_AUDIO_STREAM       0x00000002u   // bit1：音频流 SDP
#define RKG_DP_SDP_EN_BANK_SHIFT         2u      // bit19:2 是第 0～17 组寄存器在竖/横消隐的使能
#define RKG_DP_REG_SDP_HORIZONTAL_CTRL   0x0504u
#define RKG_DP_REG_SDP_BANK              0x0600u
#define RKG_DP_SDP_BANK_WORDS            9u      // 每组 9 个字：头 1 个、载荷 8 个
#define RKG_DP_SDP_BANK_COUNT            3u      // 本驱动固定分配组 0～2
#define RKG_DP_SDP_BANK_AUDIO            0u      // 音频信息帧
#define RKG_DP_SDP_BANK_VSC              1u      // VSC SDP
#define RKG_DP_SDP_BANK_HDR              2u      // HDR 静态元数据
#define RKG_DP_REG_PHYIF_CTRL            0x0A00u
#define RKG_DP_PHYIF_TPS_MASK            0x0000000Fu
#define RKG_DP_PHYIF_LANES_SHIFT         6u
#define RKG_DP_PHYIF_LANES_MASK          0x000000C0u
#define RKG_DP_PHYIF_XMIT_SHIFT          8u
#define RKG_DP_PHYIF_XMIT_MASK           0x00000F00u
#define RKG_DP_PHYIF_POWERDOWN_SHIFT     17u
#define RKG_DP_PHYIF_POWERDOWN_MASK      0x001E0000u
#define RKG_DP_PHYIF_POWER_P0            0u
#define RKG_DP_PHYIF_POWER_P3            3u
#define RKG_DP_REG_AUX_CMD               0x0B00u
#define RKG_DP_REG_AUX_STATUS            0x0B04u
#define RKG_DP_REG_AUX_DATA0             0x0B08u
#define RKG_DP_REG_GENERAL_INTERRUPT     0x0D00u
#define RKG_DP_GENERAL_AUX_REPLY         0x00000002u
#define RKG_DP_REG_GENERAL_INTERRUPT_EN  0x0D04u
#define RKG_DP_REG_HPD_STATUS            0x0D08u
#define RKG_DP_REG_HPD_INTERRUPT_EN      0x0D0Cu
// 访问到的最后一个寄存器之后的偏移：映射的窗口不能比它短。
#define RKG_DP_REG_WINDOW_NEEDED         0x0D10u

// 像素模式与线路格式的编码。RK3588 用四像素（VSAMPLE_CTRL 的 bit22:21 写 2）。编码的四个取值与
// dispout_calc.h 的 RKG_DISP_WIRE_* 相同：那个头包含本头，所以这里另写一份、不引用它的名字。
#define RKG_DP_PIXEL_MODE_QUAD           2u
#define RKG_DP_ENC_RGB                   0u
#define RKG_DP_ENC_YUV422                1u
#define RKG_DP_ENC_YUV444                2u
#define RKG_DP_ENC_YUV420                3u
// MSA 的 MISC0 与 MISC1（按 MISC1 << 8 | MISC0 编号）：bit2:1 与 bit4:3 是颜色格式，bit7:5 是每分量位数，
// bit14 表示色度在 VSC SDP 里（落在 MISC1 的 bit6）[参考:
// ext-src/linux-mainline-typec-dp/include/drm/display/drm_dp.h 的 MSA MISC 位]。4:4:4 与 4:2:2 写 BT.709 那一组。
#define RKG_DP_MISC_BPC_8                0x20u   // bit7:5 = 1
#define RKG_DP_MISC_BPC_10               0x40u   // bit7:5 = 2
#define RKG_DP_MISC_COLOR_RGB            0x00u
#define RKG_DP_MISC_COLOR_YCBCR_444      0x1Cu   // bit4、bit3、bit2（2 = BT.709）
#define RKG_DP_MISC_COLOR_YCBCR_422      0x1Au   // bit4、bit3、bit1（1 = BT.709）
#define RKG_DP_MISC_COLOR_YCBCR_420      0x00u
#define RKG_DP_MISC_COLOR_VSC_SDP        0x4000u // bit14

// VSC SDP 的载荷字段：DB16 的高 4 位是像素编码、低 4 位是色度，DB17 的 bit3:0 是每分量位数、bit7 是动态范围
// [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:3609-3670][参考:
// ext-src/linux-mainline-typec-dp/include/drm/display/drm_dp.h 的像素编码与色度枚举]。修订号 5 与长度 0x13 是
// DP 1.4a 的 VSC SDP（表 2-119），头为 00 07 05 13，HB1 的 0x07 是 VSC SDP 的类型。
#define RKG_DP_VSC_PIXELFORMAT_RGB       0x0u
#define RKG_DP_VSC_PIXELFORMAT_YUV444    0x1u
#define RKG_DP_VSC_PIXELFORMAT_YUV422    0x2u
#define RKG_DP_VSC_PIXELFORMAT_YUV420    0x3u
#define RKG_DP_VSC_COLORIMETRY_DEFAULT   0x0u   // sRGB
#define RKG_DP_VSC_COLORIMETRY_BT709_YCC 0x1u
#define RKG_DP_VSC_COLORIMETRY_BT2020_RGB 0x6u
#define RKG_DP_VSC_COLORIMETRY_BT2020_YCC 0x7u
#define RKG_DP_VSC_BPC_8                 0x1u   // DB17 bit3:0
#define RKG_DP_VSC_BPC_10                0x2u
#define RKG_DP_VSC_DYNAMIC_RANGE_CTA     0x80u   // DB17 bit7：1 = CTA、0 = VESA
#define RKG_DP_VSC_REVISION              0x05u
#define RKG_DP_VSC_LENGTH                0x13u

// ---- AUX ------------------------------------------------------------------------------------------------------------
// 请求类型（AUX_CMD 的 bit31:28）。I2C 请求的 bit2 是"事务未结束"（MOT）。
#define RKG_DP_AUX_I2C_WRITE       0x0u
#define RKG_DP_AUX_I2C_READ        0x1u
#define RKG_DP_AUX_I2C_MOT         0x4u
#define RKG_DP_AUX_NATIVE_WRITE    0x8u
#define RKG_DP_AUX_NATIVE_READ     0x9u
#define RKG_DP_AUX_MAX_BYTES       16u
// AUX_STATUS 的位。
#define RKG_DP_AUX_STATUS_TIMEOUT  0x00020000u

// 一次 AUX 传输的结果。
#define RKG_DP_AUX_OK        0u
#define RKG_DP_AUX_TIMEOUT   1u   // 控制器等不到应答，或 AUX_STATUS 报超时
#define RKG_DP_AUX_NACK      2u
#define RKG_DP_AUX_DEFER     3u
#define RKG_DP_AUX_SHORT     4u   // 读到的字节数与请求的不同
#define RKG_DP_AUX_PARAM     5u   // 长度超过 16 或请求类型不认识

static __inline int
RkgDpCalcAuxIsRead (uint32_t Request)
{
  return ((Request & 0x1u) != 0) ? 1 : 0;
}

// AUX_CMD 的写入值：请求类型、20 位地址；长度大于 0 时写"长度减 1"，为 0 时置"仅地址"（bit4）。
static __inline uint32_t
RkgDpCalcAuxCmd (uint32_t Request, uint32_t Address, uint32_t Size)
{
  uint32_t value = ((Request & 0xFu) << 28) | ((Address & 0xFFFFFu) << 8);

  if (Size > 0) {
    value |= (Size - 1u) & 0xFu;
  } else {
    value |= 0x10u;
  }
  return value;
}

// 把最多 16 个字节按小端装进 AUX_DATA0～3。Words 的四个元素都写（用不到的写 0）。
static __inline void
RkgDpCalcAuxPack (const uint8_t *Buffer, uint32_t Size, uint32_t *Words)
{
  uint32_t index;

  Words[0] = 0; Words[1] = 0; Words[2] = 0; Words[3] = 0;
  for (index = 0; index < Size && index < RKG_DP_AUX_MAX_BYTES; index++) {
    Words[index / 4u] |= (uint32_t)Buffer[index] << (8u * (index % 4u));
  }
}

static __inline void
RkgDpCalcAuxUnpack (const uint32_t *Words, uint8_t *Buffer, uint32_t Size)
{
  uint32_t index;

  for (index = 0; index < Size && index < RKG_DP_AUX_MAX_BYTES; index++) {
    Buffer[index] = (uint8_t)(Words[index / 4u] >> (8u * (index % 4u)));
  }
}

// 判读 AUX_STATUS。应答在 bit7:4：原生请求看低两位（0 应答、1 拒绝、2 推迟）；I2C 请求看高两位（同样的三种），
// 低两位不为 0 时是 AUX 层的拒绝或推迟。读请求且应答时，bit23:19 减 1 应等于请求的长度。
static __inline uint32_t
RkgDpCalcAuxResult (uint32_t Status, uint32_t Request, uint32_t Size)
{
  uint32_t reply = (Status >> 4) & 0xFu;
  uint32_t native = reply & 0x3u;
  uint32_t i2c = (reply >> 2) & 0x3u;

  if ((Status & RKG_DP_AUX_STATUS_TIMEOUT) != 0) {
    return RKG_DP_AUX_TIMEOUT;
  }
  if (native == 1u) {
    return RKG_DP_AUX_NACK;
  }
  if (native != 0u) {
    return RKG_DP_AUX_DEFER;
  }
  if ((Request & RKG_DP_AUX_NATIVE_WRITE) == 0) {
    if (i2c == 1u) {
      return RKG_DP_AUX_NACK;
    }
    if (i2c != 0u) {
      return RKG_DP_AUX_DEFER;
    }
  }
  if (RkgDpCalcAuxIsRead(Request) != 0 && Size > 0 && ((Status >> 19) & 0x1Fu) != Size + 1u) {
    return RKG_DP_AUX_SHORT;
  }
  return RKG_DP_AUX_OK;
}

static __inline const char *
RkgDpCalcAuxResultName (uint32_t Result)
{
  switch (Result) {
  case RKG_DP_AUX_OK:
    return "ok";
  case RKG_DP_AUX_TIMEOUT:
    return "timeout";
  case RKG_DP_AUX_NACK:
    return "nack";
  case RKG_DP_AUX_DEFER:
    return "defer";
  case RKG_DP_AUX_SHORT:
    return "short-read";
  default:
    return "bad-parameter";
  }
}

// ---- DPCD -----------------------------------------------------------------------------------------------------------
#define RKG_DP_DPCD_CAPS               0x0000u   // 能力区，读 16 字节
#define RKG_DP_DPCD_CAPS_SIZE          16u
// drm_dp.h：DP_MSTM_CAP、DP_MSTM_CTRL 及其位定义。
#define RKG_DP_DPCD_MSTM_CAP           0x0021u
#define RKG_DP_DPCD_MST_CAP            0x01u
#define RKG_DP_DPCD_SINGLE_STREAM_SIDEBAND_MSG  0x02u
#define RKG_DP_DPCD_MSTM_CTRL          0x0111u
#define RKG_DP_DPCD_MST_EN             0x01u
#define RKG_DP_DPCD_UP_REQ_EN          0x02u
#define RKG_DP_DPCD_UPSTREAM_IS_SRC    0x04u
#define RKG_DP_DPCD_LINK_BW_SET        0x0100u
#define RKG_DP_DPCD_LANE_COUNT_SET     0x0101u
#define RKG_DP_DPCD_TRAINING_PATTERN   0x0102u
#define RKG_DP_DPCD_TRAINING_LANE0     0x0103u
#define RKG_DP_DPCD_DOWNSPREAD_CTRL    0x0107u
#define RKG_DP_DPCD_SINK_COUNT         0x0200u
#define RKG_DP_DPCD_SERVICE_IRQ        0x0201u
#define RKG_DP_DPCD_LANE0_1_STATUS     0x0202u   // 链路状态，读 6 字节：0x202～0x207
#define RKG_DP_DPCD_LINK_STATUS_SIZE   6u
#define RKG_DP_DPCD_SET_POWER          0x0600u
#define RKG_DP_DPCD_POWER_D0           0x01u
#define RKG_DP_DPCD_POWER_D3           0x02u
#define RKG_DP_DPCD_ENHANCED_FRAME_EN  0x80u     // LANE_COUNT_SET 的 bit7
#define RKG_DP_DPCD_SPREAD_AMP_0_5     0x10u     // DOWNSPREAD_CTRL 的 bit4
#define RKG_DP_DPCD_MSA_TIMING_PAR_IGNORE_EN 0x80u  // DOWNSPREAD_CTRL 的 bit7：显示器忽略主链路属性里的时序参数
#define RKG_DP_DPCD_MSA_TIMING_PAR_IGNORED 0x40u    // 能力区 0x007 的 bit6：显示器声明能忽略上面的时序参数
#define RKG_DP_DPCD_ANSI_8B10B         0x01u     // MAIN_LINK_CHANNEL_CODING_SET 的 bit0
#define RKG_DP_DPCD_FEATURE_ENUM       0x2210u   // DP 1.3 起的能力枚举表，读 1 字节
#define RKG_DP_DPCD_VSC_COLORIMETRY    0x08u     // 上面那一字节的 bit3：支持 VSC SDP 的色度扩展
#define RKG_DP_DPCD_REV_13             0x13u     // 能力枚举表与 VSC 色度扩展从这一版起有定义

// 多流能力只用于诊断与清除对端遗留的使能位；RK3588 的 DP0 始终发送单流。
#define RKG_DP_MST_SST           0u
#define RKG_DP_MST_MST           1u
#define RKG_DP_MST_SST_SIDEBAND  2u

static __inline uint32_t
RkgDpCalcHwStreams (uint32_t Config1)
{
  return (Config1 >> 16) & 7u;
}

// 返回 CONFIG_REG1 的原编码：1 单像素、2 双像素、4 四像素；与 VSAMPLE_CTRL 的编码不同。
static __inline uint32_t
RkgDpCalcHwPixelMode (uint32_t Config1)
{
  return (Config1 >> 19) & 7u;
}

// drm_dp_read_mst_cap：DPCD 版本低于 1.2 时不读 DP_MSTM_CAP。
static __inline uint32_t
RkgDpCalcMstNeedCap (uint32_t Revision)
{
  return Revision >= 0x12u;
}

static __inline uint32_t
RkgDpCalcMstKind (uint32_t Cap)
{
  if ((Cap & RKG_DP_DPCD_MST_CAP) != 0) {
    return RKG_DP_MST_MST;
  }
  if ((Cap & RKG_DP_DPCD_SINGLE_STREAM_SIDEBAND_MSG) != 0) {
    return RKG_DP_MST_SST_SIDEBAND;
  }
  return RKG_DP_MST_SST;
}

static __inline uint32_t
RkgDpCalcMstNeedClear (uint32_t Ctrl)
{
  return (Ctrl & RKG_DP_DPCD_MST_EN) != 0;
}

// 链路速率，单位是"每通道每秒的千字节数"（通道比特率 ÷ 10）：RBR 162 000、HBR 270 000、HBR2 540 000、
// HBR3 810 000。带宽判定里与"像素时钟（kHz）× 每像素位数 ÷ 8"直接比较。
#define RKG_DP_RATE_RBR   162000u
#define RKG_DP_RATE_HBR   270000u
#define RKG_DP_RATE_HBR2  540000u
#define RKG_DP_RATE_HBR3  810000u

// DPCD 的速率码换成速率：0x06、0x0A、0x14、0x1E；其余取值返回 0。
static __inline uint32_t
RkgDpCalcRateFromBwCode (uint32_t BwCode)
{
  switch (BwCode) {
  case 0x06u:
    return RKG_DP_RATE_RBR;
  case 0x0Au:
    return RKG_DP_RATE_HBR;
  case 0x14u:
    return RKG_DP_RATE_HBR2;
  case 0x1Eu:
    return RKG_DP_RATE_HBR3;
  default:
    return 0;
  }
}

static __inline uint8_t
RkgDpCalcBwCode (uint32_t Rate)
{
  return (uint8_t)(Rate / 27000u);
}

// 降一档；已是 RBR 或不是四档之一时返回 0。
static __inline uint32_t
RkgDpCalcRateDown (uint32_t Rate)
{
  switch (Rate) {
  case RKG_DP_RATE_HBR3:
    return RKG_DP_RATE_HBR2;
  case RKG_DP_RATE_HBR2:
    return RKG_DP_RATE_HBR;
  case RKG_DP_RATE_HBR:
    return RKG_DP_RATE_RBR;
  default:
    return 0;
  }
}

// 从能力区解出的能力。
typedef struct _RKG_DP_CAPS {
  uint32_t Revision;         // DPCD 版本，0x11、0x12、0x14 等
  uint32_t MaxRate;          // 显示器支持的最高速率；速率码不认识时为 0
  uint32_t MaxLanes;         // 显示器支持的最多通道数：1、2、4
  uint32_t EnhancedFraming;
  uint32_t Tps3;
  uint32_t Tps4;
  uint32_t Ssc;              // 支持 0.5% 向下扩频
  uint32_t ChannelCoding;    // 支持 8b/10b 编码
  uint32_t IsBranch;         // 对端是转接头（有下行端口）
  uint32_t TrainingInterval; // TRAINING_AUX_RD_INTERVAL 的低 7 位
  uint32_t MsaTimingParIgnored;  // 能力区 0x007 的 bit6：能忽略主链路属性里的时序参数（可变刷新率的前提之一）
} RKG_DP_CAPS;

// 解析 16 字节的能力区。返回 1 表示可用；版本为 0、速率码不认识或通道数不是 1、2、4 时返回 0。
static __inline int
RkgDpCalcParseCaps (const uint8_t *Dpcd, RKG_DP_CAPS *Caps)
{
  Caps->Revision = Dpcd[0];
  Caps->MaxRate = RkgDpCalcRateFromBwCode(Dpcd[1]);
  Caps->MaxLanes = (uint32_t)(Dpcd[2] & 0x1Fu);
  Caps->EnhancedFraming = (Dpcd[0] >= 0x11u && (Dpcd[2] & 0x80u) != 0) ? 1u : 0u;
  Caps->Tps3 = (Dpcd[0] >= 0x12u && (Dpcd[2] & 0x40u) != 0) ? 1u : 0u;
  Caps->Tps4 = (Dpcd[0] >= 0x14u && (Dpcd[3] & 0x80u) != 0) ? 1u : 0u;
  Caps->Ssc = ((Dpcd[3] & 0x01u) != 0) ? 1u : 0u;
  Caps->ChannelCoding = ((Dpcd[6] & 0x01u) != 0) ? 1u : 0u;
  Caps->IsBranch = ((Dpcd[5] & 0x01u) != 0) ? 1u : 0u;
  Caps->TrainingInterval = (uint32_t)(Dpcd[14] & 0x7Fu);
  // 0x007 是下行端口计数与能力：bit6 = MSA_TIMING_PAR_IGNORED [参考: ext-src/linux-mainline-typec-dp/
  // include/drm/display/drm_dp.h 的 DP_MSA_TIMING_PAR_IGNORED]。
  Caps->MsaTimingParIgnored = ((Dpcd[7] & RKG_DP_DPCD_MSA_TIMING_PAR_IGNORED) != 0) ? 1u : 0u;
  if (Caps->Revision == 0 || Caps->MaxRate == 0) {
    return 0;
  }
  return (Caps->MaxLanes == 1u || Caps->MaxLanes == 2u || Caps->MaxLanes == 4u) ? 1 : 0;
}

// SINK_COUNT 寄存器的计数：bit5:0 是低六位，bit7 是第七位。
static __inline uint32_t
RkgDpCalcSinkCount (uint32_t Value)
{
  return ((Value & 0x80u) >> 1) | (Value & 0x3Fu);
}

// 对端能否收 VSC SDP 的色度扩展：DPCD 版本不低于 1.3，且能力枚举表（0x2210）的 bit3 为 1 [参考:
// ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:3585-3599]。版本低于 1.3 时那一字节没有
// 定义，不读也不认。
static __inline uint32_t
RkgDpCalcVscOk (uint32_t DpcdRev, uint32_t Feature2210)
{
  if (DpcdRev < RKG_DP_DPCD_REV_13) {
    return 0u;
  }
  return ((Feature2210 & RKG_DP_DPCD_VSC_COLORIMETRY) != 0u) ? 1u : 0u;
}

// ---- 链路参数 -------------------------------------------------------------------------------------------------------
// 带宽够不够：像素时钟（kHz）× 每像素位数 ÷ 8 不超过通道数 × 速率。
static __inline int
RkgDpCalcBandwidthOk (uint32_t ClockKhz, uint32_t BitsPerPixel, uint32_t Lanes, uint32_t Rate)
{
  return ((uint64_t)ClockKhz * BitsPerPixel / 8u <= (uint64_t)Lanes * Rate) ? 1 : 0;
}

// 本次可用的上限：平台最高 HBR3，再与显示器的上限取小；通道数取连接器给的 DP 通道数与显示器上限的较小值。
static __inline void
RkgDpCalcLinkLimits (const RKG_DP_CAPS *Caps, uint32_t ConnectorLanes, uint32_t *MaxRate, uint32_t *MaxLanes)
{
  *MaxRate = (Caps->MaxRate < RKG_DP_RATE_HBR3) ? Caps->MaxRate : RKG_DP_RATE_HBR3;
  *MaxLanes = (Caps->MaxLanes < ConnectorLanes) ? Caps->MaxLanes : ConnectorLanes;
}

// 训练从本次可用的最高速率开始（与参考实现相同）。训练失败之后降一档再试：降后带宽装不下当前模式、
// 或已是 RBR 时返回 0，训练失败。
static __inline uint32_t
RkgDpCalcDowngrade (uint32_t Rate, uint32_t ClockKhz, uint32_t BitsPerPixel, uint32_t Lanes)
{
  uint32_t lower = RkgDpCalcRateDown(Rate);

  if (lower == 0 || RkgDpCalcBandwidthOk(ClockKhz, BitsPerPixel, Lanes, lower) == 0) {
    return 0;
  }
  return lower;
}

// 降不了档时，在同一速率上从配置链路开始再完整训练几次（不含第一次）。参考实现降不了档就判失败；这里多给两次：
// 开发板实测（Pixio 经 USB-C 接上）换到 3840x2160@60 时，4 x 540000 的通道均衡读满 4 次仍缺
// 通道间对齐（链路状态 `77 77 80`，各通道的时钟恢复、均衡与符号锁定都在），这个模式降一档带宽就不够，训练失败、
// 目标 2 报告断开；1.1 s 后同一速率重新接上，通道均衡读 2 次通过（`77 77 81`）。链路守护在通道间对齐丢失之后同一
// 速率重训也通过过（见 docs/usbc-dp/output/controller/testing.md）。两次之间等 20 ms。
#define RKG_DP_TRAIN_SAME_RATE_AGAIN  2u
#define RKG_DP_TRAIN_AGAIN_DELAY_US   20000u

// 一次训练没过之后要不要在同一速率再来：降不了档（Lower 为 0，见 RkgDpCalcDowngrade）且已经再来的次数 Again 少于
// RKG_DP_TRAIN_SAME_RATE_AGAIN 时返回 1。能降档时返回 0，照降档走；次数用完返回 0，训练失败。纯函数。
static __inline uint32_t
RkgDpCalcTrainAgain (uint32_t Lower, uint32_t Again)
{
  return (Lower == 0u && Again < RKG_DP_TRAIN_SAME_RATE_AGAIN) ? 1u : 0u;
}

// 链路守护重训的起始速率：参考实现沿用上一次训练通过的速率；记录不是四档之一（还没有训练过时为 0）时
// 回退到本次可用的上限。换模式与第一次点亮不用这个函数，它们仍从上限开始。
static __inline uint32_t
RkgDpCalcRetrainStartRate (uint32_t CurrentRate, uint32_t MaxRate)
{
  switch (CurrentRate) {
  case RKG_DP_RATE_RBR:
  case RKG_DP_RATE_HBR:
  case RKG_DP_RATE_HBR2:
  case RKG_DP_RATE_HBR3:
    return CurrentRate;
  default:
    return MaxRate;
  }
}

// PHYIF_CTRL 的发送使能位：前 Lanes 个通道各一位。
static __inline uint32_t
RkgDpCalcXmitEnable (uint32_t Lanes)
{
  switch (Lanes) {
  case 1u:
    return 0x1u;
  case 2u:
    return 0x3u;
  case 4u:
    return 0xFu;
  default:
    return 0;
  }
}

// ---- 链路训练 -------------------------------------------------------------------------------------------------------
// 训练图样：0 关，1～4 为 TPS1～TPS4。控制器的 TPS_SEL 用同样的编号；DPCD 的 TRAINING_PATTERN_SET 里 TPS4 写 7，
// 且除 TPS4 外发训练图样时要置"关扰码"（bit5）。
#define RKG_DP_TPS_NONE  0u
#define RKG_DP_TPS_1     1u
#define RKG_DP_TPS_2     2u
#define RKG_DP_TPS_3     3u
#define RKG_DP_TPS_4     4u

// 通道均衡用哪个图样：显示器支持 TPS4 用 TPS4，否则支持 TPS3 用 TPS3，否则 TPS2。
static __inline uint32_t
RkgDpCalcEqPattern (const RKG_DP_CAPS *Caps)
{
  if (Caps->Tps4 != 0) {
    return RKG_DP_TPS_4;
  }
  return (Caps->Tps3 != 0) ? RKG_DP_TPS_3 : RKG_DP_TPS_2;
}

// 这个图样要不要关扰码：TPS1～TPS3 关，TPS4 与不发图样时不关。
static __inline uint32_t
RkgDpCalcScrambleOff (uint32_t Pattern)
{
  return (Pattern != RKG_DP_TPS_NONE && Pattern != RKG_DP_TPS_4) ? 1u : 0u;
}

// 写进 DPCD TRAINING_PATTERN_SET 的字节。
static __inline uint8_t
RkgDpCalcPatternSet (uint32_t Pattern)
{
  uint8_t value = (Pattern == RKG_DP_TPS_4) ? 0x07u : (uint8_t)(Pattern & 0x3u);

  if (RkgDpCalcScrambleOff(Pattern) != 0) {
    value |= 0x20u;
  }
  return value;
}

// 每个通道当前的摆幅与预加重，以及是否已到上限。
typedef struct _RKG_DP_TRAIN_SET {
  uint8_t Swing[4];
  uint8_t PreEmphasis[4];
  uint8_t SwingMax[4];
  uint8_t PreMax[4];
} RKG_DP_TRAIN_SET;

// 写进 DPCD TRAINING_LANEx_SET 的字节：bit1:0 摆幅、bit2 摆幅已到上限、bit4:3 预加重、bit5 预加重已到上限。
static __inline uint8_t
RkgDpCalcTrainLaneSet (const RKG_DP_TRAIN_SET *Set, uint32_t Lane)
{
  return (uint8_t)((Set->Swing[Lane] & 0x3u) | ((Set->SwingMax[Lane] != 0) ? 0x04u : 0u) |
                   ((Set->PreEmphasis[Lane] & 0x3u) << 3) | ((Set->PreMax[Lane] != 0) ? 0x20u : 0u));
}

// 六字节链路状态里一个通道的四位状态：bit0 时钟恢复完成、bit1 通道均衡完成、bit2 符号锁定。
static __inline uint32_t
RkgDpCalcLaneStatus (const uint8_t *Status, uint32_t Lane)
{
  return (uint32_t)((Status[Lane / 2u] >> (4u * (Lane % 2u))) & 0xFu);
}

// 全部通道的时钟恢复是否完成。
static __inline int
RkgDpCalcClockRecoveryOk (const uint8_t *Status, uint32_t Lanes)
{
  uint32_t lane;

  for (lane = 0; lane < Lanes; lane++) {
    if ((RkgDpCalcLaneStatus(Status, lane) & 0x1u) == 0) {
      return 0;
    }
  }
  return 1;
}

// 通道均衡是否完成：通道间对齐（第 3 字节 bit0），且每个通道的三位都为 1。
static __inline int
RkgDpCalcChannelEqOk (const uint8_t *Status, uint32_t Lanes)
{
  uint32_t lane;

  if ((Status[2] & 0x01u) == 0) {
    return 0;
  }
  for (lane = 0; lane < Lanes; lane++) {
    if ((RkgDpCalcLaneStatus(Status, lane) & 0x7u) != 0x7u) {
      return 0;
    }
  }
  return 1;
}

// 链路与通道对齐标志。守护读出的第 3 字节 bit7（LINK_STATUS_UPDATED）表示寄存器组刚更新过，不属于健康位。
static __inline int
RkgDpCalcInterlaneAligned (const uint8_t *Status)
{
  return (Status[2] & 0x01u) != 0;
}

static __inline int
RkgDpCalcLinkStatusUpdated (const uint8_t *Status)
{
  return (Status[2] & 0x80u) != 0;
}

// 按显示器在链路状态里请求的值（第 5、6 字节，每通道四位：低两位摆幅、高两位预加重）更新摆幅与预加重。
// 摆幅加预加重不超过 3 档：预加重先取请求值（最高 3），摆幅再限制在"3 减预加重"之内。到上限时置上限标志。
// 返回 1 表示请求值与当前值不同。
static __inline int
RkgDpCalcAdjust (const uint8_t *Status, uint32_t Lanes, RKG_DP_TRAIN_SET *Set)
{
  int changed = 0;
  uint32_t lane;

  for (lane = 0; lane < Lanes && lane < 4u; lane++) {
    uint32_t request = (uint32_t)((Status[4u + lane / 2u] >> (4u * (lane % 2u))) & 0xFu);
    uint32_t swing = request & 0x3u;
    uint32_t pre = (request >> 2) & 0x3u;

    if (swing != Set->Swing[lane] || pre != Set->PreEmphasis[lane]) {
      changed = 1;
    }
    Set->PreEmphasis[lane] = (uint8_t)pre;
    Set->PreMax[lane] = (pre >= 3u) ? 1u : 0u;
    if (swing > 3u - pre) {
      swing = 3u - pre;
    }
    Set->Swing[lane] = (uint8_t)swing;
    Set->SwingMax[lane] = (swing >= 3u) ? 1u : 0u;
  }
  return changed;
}

// 读链路状态之前的等待，单位微秒。时钟恢复：间隔字段为 0 或 DPCD 1.4 起固定 100 µs，否则字段 × 4 ms。
// 通道均衡：字段为 0 时 400 µs，否则字段 × 4 ms。
static __inline uint32_t
RkgDpCalcCrDelayUs (const RKG_DP_CAPS *Caps)
{
  if (Caps->TrainingInterval == 0 || Caps->Revision >= 0x14u) {
    return 100u;
  }
  return Caps->TrainingInterval * 4000u;
}

static __inline uint32_t
RkgDpCalcEqDelayUs (const RKG_DP_CAPS *Caps)
{
  return (Caps->TrainingInterval == 0) ? 400u : Caps->TrainingInterval * 4000u;
}

// 训练失败发生在哪一步。执行侧用这个枚举把失败阶段交给显示目标；字符串只用于日志。
#define RKG_DP_TRAIN_STAGE_NONE           0u
#define RKG_DP_TRAIN_STAGE_BANDWIDTH      1u
#define RKG_DP_TRAIN_STAGE_SET_POWER      2u
#define RKG_DP_TRAIN_STAGE_LINK_CONFIGURE 3u
#define RKG_DP_TRAIN_STAGE_CLOCK_RECOVERY 4u
#define RKG_DP_TRAIN_STAGE_CHANNEL_EQ     5u

static __inline const char *
RkgDpCalcTrainStageName (uint32_t Stage)
{
  switch (Stage) {
  case RKG_DP_TRAIN_STAGE_BANDWIDTH:
    return "bandwidth";
  case RKG_DP_TRAIN_STAGE_SET_POWER:
    return "set-power";
  case RKG_DP_TRAIN_STAGE_LINK_CONFIGURE:
    return "link-configure";
  case RKG_DP_TRAIN_STAGE_CLOCK_RECOVERY:
    return "clock-recovery";
  case RKG_DP_TRAIN_STAGE_CHANNEL_EQ:
    return "channel-equalization";
  default:
    return "none";
  }
}

// 100 ns 时刻之差折成毫秒；还没有成功训练过时起点为 0，按 0 ms 写。超长间隔按 32 位上限截断，
// 这只影响日志里的数字，不影响状态转移。
static __inline uint32_t
RkgDpCalcElapsedMs100ns (uint64_t Start100ns, uint64_t End100ns)
{
  uint64_t ms;

  if (Start100ns == 0 || End100ns < Start100ns) {
    return 0;
  }
  ms = (End100ns - Start100ns) / 10000u;
  return (ms > 0xffffffffu) ? 0xffffffffu : (uint32_t)ms;
}

// 链路守护一次读状态的结果。Retrained 为 1 时这次已经尝试过完整重训；重训失败时 TrainStage 与
// TrainStatus 是这次失败的阶段和状态码（TrainStatus 按 NTSTATUS 的位组合存放）。
typedef struct _RKG_DP_WATCH_RESULT {
  uint32_t LinkLost;
  uint32_t SinceTrainMs;
  uint32_t Retrained;
  uint32_t TrainStage;
  uint32_t TrainStatus;
} RKG_DP_WATCH_RESULT;

// 守护一拍之后的处置。参考实现的重训失败只写警告，没有后续恢复；本驱动把重训失败交给显示目标断开，
// 由系统重新枚举。AUX 读状态失败仍保留连接，等下一拍再读。Status 是 RkgDpWatch 的返回值按 NTSTATUS
// 的位组合存放：最高位为 0 时 NT_SUCCESS 为真。
#define RKG_DP_WATCH_ACTION_NONE                    0u
#define RKG_DP_WATCH_ACTION_READ_AGAIN              1u
#define RKG_DP_WATCH_ACTION_DISCONNECT_SINK_GONE    2u
#define RKG_DP_WATCH_ACTION_DISCONNECT_RETRAIN_FAIL 3u

static __inline uint32_t
RkgDpCalcWatchAction (uint32_t Status, uint32_t SinkGone, uint32_t Retrained)
{
  if (SinkGone != 0) {
    return RKG_DP_WATCH_ACTION_DISCONNECT_SINK_GONE;
  }
  if ((Status & 0x80000000u) == 0) {
    return RKG_DP_WATCH_ACTION_NONE;
  }
  if (Retrained != 0) {
    return RKG_DP_WATCH_ACTION_DISCONNECT_RETRAIN_FAIL;
  }
  return RKG_DP_WATCH_ACTION_READ_AGAIN;
}

// ---- 视频 -----------------------------------------------------------------------------------------------------------
// 一个模式的时序与本次输出的线路格式。后四项（编码、每分量位数、是否发 VSC、VSC 的色度）由调用方按系统选中的
// 编码与位深填；RkgDpCalcTimingCheck 不看它们，它们不影响时序合不合格。
typedef struct _RKG_DP_TIMING {
  uint32_t ClockKhz;
  uint32_t HActive;
  uint32_t HFrontPorch;
  uint32_t HSync;
  uint32_t HBackPorch;
  uint32_t VActive;
  uint32_t VFrontPorch;
  uint32_t VSync;
  uint32_t VBackPorch;
  uint32_t HSyncPositive;
  uint32_t VSyncPositive;
  uint32_t Interlaced;
  uint32_t Encoding;      // RKG_DP_ENC_*：RGB、YCbCr 4:4:4、4:2:2、4:2:0
  uint32_t Bpc;           // 每分量位数：8 或 10
  uint32_t Vsc;           // 1 = 本次要发 VSC SDP（色度与动态范围不在 MSA 里）
  uint32_t Colorimetry;   // VSC SDP 的色度（RKG_DP_VSC_COLORIMETRY_*）；0 = 按 Encoding 取
} RKG_DP_TIMING;

// 缺省的线路格式：RGB、每分量 8 位、不发 VSC。时序从 EDID 的模式算出来之后由调用方补齐这四项；系统选中别的
// 编码或位深时按选中的填。
static __inline void
RkgDpCalcTimingFormatDefault (RKG_DP_TIMING *Timing)
{
  Timing->Encoding = RKG_DP_ENC_RGB;
  Timing->Bpc = 8u;
  Timing->Vsc = 0u;
  Timing->Colorimetry = 0u;
}

// 时序不合格的原因；0 表示合格。
#define RKG_DP_TIMING_OK          0u
#define RKG_DP_TIMING_INTERLACED  1u
#define RKG_DP_TIMING_TOO_LARGE   2u   // 有效区超过视频端口的 4096×2304
#define RKG_DP_TIMING_HFP_ODD     3u   // 行前肩不是偶数
#define RKG_DP_TIMING_HSYNC       4u   // 行同步小于 9 像素
#define RKG_DP_TIMING_HBP         5u   // 行后肩小于 16 像素
#define RKG_DP_TIMING_EMPTY       6u   // 像素时钟或有效区为 0

// DP 控制器与视频端口对时序的限制。不合格的模式在建模式表时丢弃，不修改时序。
static __inline uint32_t
RkgDpCalcTimingCheck (const RKG_DP_TIMING *Timing)
{
  if (Timing->ClockKhz == 0 || Timing->HActive == 0 || Timing->VActive == 0) {
    return RKG_DP_TIMING_EMPTY;
  }
  if (Timing->Interlaced != 0) {
    return RKG_DP_TIMING_INTERLACED;
  }
  if (Timing->HActive > 4096u || Timing->VActive > 2304u) {
    return RKG_DP_TIMING_TOO_LARGE;
  }
  if ((Timing->HFrontPorch & 1u) != 0) {
    return RKG_DP_TIMING_HFP_ODD;
  }
  if (Timing->HSync < 9u) {
    return RKG_DP_TIMING_HSYNC;
  }
  if (Timing->HBackPorch < 16u) {
    return RKG_DP_TIMING_HBP;
  }
  return RKG_DP_TIMING_OK;
}

// 写进控制器的视频参数。VsampleCtrl 只含像素模式与格式映射，视频流使能位由调用方最后单独置。
typedef struct _RKG_DP_VIDEO_REGS {
  uint32_t VsampleCtrl;
  uint32_t Polarity;
  uint32_t Config1;
  uint32_t Config2;
  uint32_t Config3;
  uint32_t Config4;
  uint32_t Config5;
  uint32_t Msa1;
  uint32_t Msa2;
  uint32_t Msa3;
  uint32_t HblankInterval;
  uint32_t AverageBytesPerTu;       // Config5 里的整数部分，供日志与单测
  uint32_t AverageBytesPerTuFrac;   // 一位小数
  uint32_t InitThreshold;
} RKG_DP_VIDEO_REGS;

// 编码与位深换成控制器的视频格式映射号与每像素位数。映射号照主线的输出格式表 [参考:
// ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:340-353]，每像素位数照同一张表
// [参考: 同一文件:390-399]：RGB 与 4:4:4 每分量 n 位是 3n 位，4:2:2 是 2n 位，4:2:0 是 1.5n 位。
// 返回 1 表示算出；表里没有的组合（6 位、12 位、16 位与不认识的编码）返回 0，Mapping 与 Bpp 不动。
static __inline int
RkgDpCalcVideoFormat (uint32_t Encoding, uint32_t Bpc, uint32_t *Mapping, uint32_t *Bpp)
{
  uint32_t mapping;
  uint32_t bpp;

  if (Bpc != 8u && Bpc != 10u) {
    return 0;
  }
  switch (Encoding) {
  case RKG_DP_ENC_RGB:
    mapping = (Bpc == 8u) ? 1u : 2u;
    bpp = (Bpc == 8u) ? 24u : 30u;
    break;
  case RKG_DP_ENC_YUV444:
    mapping = (Bpc == 8u) ? 5u : 6u;
    bpp = (Bpc == 8u) ? 24u : 30u;
    break;
  case RKG_DP_ENC_YUV422:
    mapping = (Bpc == 8u) ? 9u : 10u;
    bpp = (Bpc == 8u) ? 16u : 20u;
    break;
  case RKG_DP_ENC_YUV420:
    mapping = (Bpc == 8u) ? 13u : 14u;
    bpp = (Bpc == 8u) ? 12u : 15u;
    break;
  default:
    return 0;
  }
  if (Mapping != NULL) {
    *Mapping = mapping;
  }
  if (Bpp != NULL) {
    *Bpp = bpp;
  }
  return 1;
}

// 按时序、速率、通道数与线路格式算视频参数：像素模式固定四像素，映射号与每像素位数由编码与位深给出。
//   每 TU 平均字节数 = 像素时钟 × 每像素位数 ÷ 8 × 64 ÷（速率 ÷ 1000 × 通道数），取整数部分与一位小数。
//   初始阈值 = t1 × t2 × t3 ÷ 10^6：t1 按位深与编码取（四像素模式：8 位时 4:2:2 用 1000 ÷ 2、其余用 3000 ÷ 16，
//   10 位时 4:2:2 用 2000 ÷ 5、其余用 4000 ÷ 15，都再乘通道数），t2 =（速率 ÷ 4）× 1000 ÷ 像素时钟（4:2:0 除以
//   像素时钟的一半），t3 = 平均字节数（有小数时加 1）；结果不大于 16 或平均字节数小于 10 时取 40 [参考:
//   ext-src/linux-mainline-typec-dp/drivers/gpu/drm/bridge/synopsys/dw-dp.c:1299-1381]。
//   MSA 的 MISC0、MISC1 按编码取颜色格式、按位深取每分量位数；Vsc 为 1 时置 bit14（落在 MISC1 的 bit6），表示
//   色度在 VSC SDP 里 [参考: 同一文件:1157-1205]。
//   行消隐的链路符号数 = 行消隐 ×（速率 ÷ 4）÷ 像素时钟。
// 返回 1 表示算出；速率、通道数或像素时钟为 0，或编码与位深不在表里时返回 0。
static __inline int
RkgDpCalcVideo (const RKG_DP_TIMING *Timing, uint32_t Rate, uint32_t Lanes, RKG_DP_VIDEO_REGS *Regs)
{
  uint32_t hblank = Timing->HFrontPorch + Timing->HSync + Timing->HBackPorch;
  uint32_t vblank = Timing->VFrontPorch + Timing->VSync + Timing->VBackPorch;
  uint32_t clock = (Timing->Encoding == RKG_DP_ENC_YUV420) ? (Timing->ClockKhz / 2u) : Timing->ClockKhz;
  uint32_t mapping = 0;
  uint32_t bpp = 0;
  uint32_t misc;
  uint32_t peak;
  uint32_t link;
  uint32_t ts;
  uint32_t t1;
  uint32_t t2;
  uint32_t t3;
  uint32_t threshold;

  if (Rate == 0 || Lanes == 0 || Timing->ClockKhz == 0 || clock == 0) {
    return 0;
  }
  if (RkgDpCalcVideoFormat(Timing->Encoding, Timing->Bpc, &mapping, &bpp) == 0) {
    return 0;
  }
  Regs->VsampleCtrl = (RKG_DP_PIXEL_MODE_QUAD << RKG_DP_VSAMPLE_PIXEL_MODE_SHIFT) |
                      (mapping << RKG_DP_VSAMPLE_MAPPING_SHIFT);
  Regs->Polarity = ((Timing->HSyncPositive != 0) ? 0x2u : 0u) | ((Timing->VSyncPositive != 0) ? 0x1u : 0u);
  Regs->Config1 = (Timing->HActive << 16) | ((hblank & 0x3FFFu) << 2);
  Regs->Config2 = (vblank << 16) | (Timing->VActive & 0xFFFFu);
  Regs->Config3 = (Timing->HSync << 16) | (Timing->HFrontPorch & 0xFFFFu);
  Regs->Config4 = (Timing->VSync << 16) | (Timing->VFrontPorch & 0xFFFFu);
  // MSA 的起点：从同步脉冲的起点到有效区起点，即同步宽度加后肩。
  Regs->Msa1 = ((Timing->VSync + Timing->VBackPorch) << 16) | ((Timing->HSync + Timing->HBackPorch) & 0xFFFFu);
  switch (Timing->Encoding) {
  case RKG_DP_ENC_YUV444:
    misc = RKG_DP_MISC_COLOR_YCBCR_444;
    break;
  case RKG_DP_ENC_YUV422:
    misc = RKG_DP_MISC_COLOR_YCBCR_422;
    break;
  case RKG_DP_ENC_YUV420:
    misc = RKG_DP_MISC_COLOR_YCBCR_420;
    break;
  default:
    misc = RKG_DP_MISC_COLOR_RGB;
    break;
  }
  misc |= (Timing->Bpc == 8u) ? RKG_DP_MISC_BPC_8 : RKG_DP_MISC_BPC_10;
  if (Timing->Vsc != 0) {
    misc |= RKG_DP_MISC_COLOR_VSC_SDP;
  }
  Regs->Msa2 = (misc & 0xFFu) << 24;
  Regs->Msa3 = ((misc >> 8) & 0xFFu) << 24;

  peak = Timing->ClockKhz * bpp / 8u;
  link = (Rate / 1000u) * Lanes;
  ts = (uint32_t)((uint64_t)peak * 64u / link);
  Regs->AverageBytesPerTu = ts / 1000u;
  Regs->AverageBytesPerTuFrac = ts / 100u - Regs->AverageBytesPerTu * 10u;
  if (Timing->Bpc == 8u) {
    t1 = ((Timing->Encoding == RKG_DP_ENC_YUV422) ? (1000u / 2u) : (3000u / 16u)) * Lanes;
  } else {
    t1 = ((Timing->Encoding == RKG_DP_ENC_YUV422) ? (2000u / 5u) : (4000u / 15u)) * Lanes;
  }
  t2 = (uint32_t)((uint64_t)(Rate / 4u) * 1000u / clock);
  t3 = Regs->AverageBytesPerTu + ((Regs->AverageBytesPerTuFrac != 0) ? 1u : 0u);
  threshold = (uint32_t)((uint64_t)t1 * t2 * t3 / 1000000u);
  if (threshold <= 16u || Regs->AverageBytesPerTu < 10u) {
    threshold = 40u;
  }
  Regs->InitThreshold = threshold;
  Regs->Config5 = (((threshold >> 6) & 0x3u) << 21) | ((Regs->AverageBytesPerTuFrac & 0xFu) << 16) |
                  ((threshold & 0x7Fu) << 7) | (Regs->AverageBytesPerTu & 0x7Fu);
  Regs->HblankInterval = 0x00010000u |
                         ((uint32_t)((uint64_t)hblank * (Rate / 4u) / Timing->ClockKhz) & 0xFFFFu);
  return 1;
}

// VSC SDP 的色度按编码取：RGB 用 DEFAULT（sRGB/BT.601），YCbCr 用 BT.709。HDR 的 BT.2020 色度由调用方经
// RKG_DP_TIMING 的 Colorimetry 传入（点亮时按输出色彩空间取），那时不用这一支 [参考:
// ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2302-2385]。
static __inline uint32_t
RkgDpCalcVscColorimetry (uint32_t Encoding)
{
  return (Encoding == RKG_DP_ENC_RGB) ? RKG_DP_VSC_COLORIMETRY_DEFAULT : RKG_DP_VSC_COLORIMETRY_BT709_YCC;
}

// 动态范围按编码取：RGB 用 VESA，YCbCr 用 CTA（DB17 的 bit7）。与色度分开：HDR 的 BT.2020 色度不改变这一位。
static __inline uint32_t
RkgDpCalcVscCtaRange (uint32_t Encoding)
{
  return (Encoding == RKG_DP_ENC_RGB) ? 0u : 1u;
}

// VSC SDP 的 9 个字：字 0 是 SDP 头 00 07 05 13（HB1 0x07 是 VSC SDP、修订号 5、有效载荷 0x13 字节），字 1～8
// 是 32 字节载荷。载荷只用三个字节：DB16（像素编码的高 4 位与色度的低 4 位）、DB17（每分量位数的 bit3:0 与动态
// 范围的 bit7）、DB18（内容类型，本驱动不定义，写 0）。DB16 在字 5 的最低字节 [参考:
// ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:3609-3670]。
// Colorimetry 为 0 时按编码取；CtaRange 为 1 时置 DB17 的 bit7。Bpc 只收 8 与 10，其余返回 0 且 Words 不动。
static __inline int
RkgDpCalcVscSdp (uint32_t Encoding, uint32_t Colorimetry, uint32_t Bpc, uint32_t CtaRange, uint32_t *Words)
{
  uint32_t pixelformat;
  uint32_t db16;
  uint32_t db17;
  uint32_t index;

  switch (Encoding) {
  case RKG_DP_ENC_RGB:
    pixelformat = RKG_DP_VSC_PIXELFORMAT_RGB;
    break;
  case RKG_DP_ENC_YUV444:
    pixelformat = RKG_DP_VSC_PIXELFORMAT_YUV444;
    break;
  case RKG_DP_ENC_YUV422:
    pixelformat = RKG_DP_VSC_PIXELFORMAT_YUV422;
    break;
  case RKG_DP_ENC_YUV420:
    pixelformat = RKG_DP_VSC_PIXELFORMAT_YUV420;
    break;
  default:
    return 0;
  }
  switch (Bpc) {
  case 8u:
    db17 = RKG_DP_VSC_BPC_8;
    break;
  case 10u:
    db17 = RKG_DP_VSC_BPC_10;
    break;
  default:
    return 0;
  }
  if (CtaRange != 0u) {
    db17 |= RKG_DP_VSC_DYNAMIC_RANGE_CTA;
  }
  db16 = ((pixelformat & 0xFu) << 4) |
         (((Colorimetry != 0u) ? Colorimetry : RkgDpCalcVscColorimetry(Encoding)) & 0xFu);
  for (index = 0; index < RKG_DP_SDP_BANK_WORDS; index++) {
    Words[index] = 0u;
  }
  Words[0] = 0x00u | (0x07u << 8) | (RKG_DP_VSC_REVISION << 16) | (RKG_DP_VSC_LENGTH << 24);
  Words[5] = db16 | (db17 << 8);
  return 1;
}

// ---- HDR10：输出色彩空间与 HDR 静态元数据 SDP -----------------------------------------------------------------------
// 输出色彩空间的两个取值，与 RKG_DISP_SET_TIMING_CS_G22_P709、_G2084_P2020 同值（本头不包含 dispout_calc.h，那两个
// 常量在那张头里）。0 = SDR（BT.709 色度），12 = HDR10（BT.2020 色度）；其余取值在时序解码时已经拒绝。
#define RKG_DP_CS_SDR 0u
#define RKG_DP_CS_HDR 12u

// HDR 静态元数据 SDP 的头与载荷长度：HB1 0x87 是 CTA 的 DRM 静态元数据信息帧（CTA-861.3 类型 1）、HB2 0x1D 是
// 信息帧的长度 29、HB3 = 0x13 << 2 是 SDP 的有效载荷长度 0x13 字节 [参考:
// ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2387-2421]。
#define RKG_DP_HDR_SDP_TYPE  0x87u
#define RKG_DP_HDR_SDP_HB2   0x1Du
#define RKG_DP_HDR_SDP_LENGTH 0x13u

// 输出色彩空间是不是 HDR10（12）。点亮按它决定 VSC 必发、色度取 BT.2020 与组 2 写不写；热插拔线程按它判要不要重写
// 组 2。纯函数，任意 IRQL。
static __inline uint32_t
RkgDpCalcCsHdr (uint32_t ColorSpace)
{
  return (ColorSpace == RKG_DP_CS_HDR) ? 1u : 0u;
}

// 目标 2 的换模式比较里新加的一条：点亮时记下的输出色彩空间与这一次要出的不同（0 与 12 之间换了）就要按换模式整次
// 重做同一模式。VSC 的色度、MSA 的 MISC1 的 VSC 位与组 2 都随色彩空间变，瑞芯微驱动对色彩空间与 HDR 元数据的任何
// 变化都置 mode_changed [参考: ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:1541-1583]。
// 其余取值按 0 比。返回 1 = 要换模式，0 = 色彩空间没变。纯函数，任意 IRQL。
static __inline uint32_t
RkgDpCalcCsRedo (uint32_t WantColorSpace, uint32_t NowColorSpace)
{
  return (uint32_t)(RkgDpCalcCsHdr(WantColorSpace) != RkgDpCalcCsHdr(NowColorSpace));
}

// 色彩空间切换的结论（日志用，与两个 HDMI 口的 switched、deferred to the next lightup 同一对说法）：Lit = 目标 2
// 已点亮（DpAppliedValid），AppliedColorSpace = 点亮时记下的输出色彩空间，NewColorSpace = 这一次要出的。点亮时的记录
// 已经是这一次要出的那一个，说明换模式在本函数之前已经整次重做过，返回 1；否则这一次没动硬件，留给下一次点亮，返回 0。
// 纯函数，任意 IRQL。
static __inline uint32_t
RkgDpCalcCsSwitched (uint32_t Lit, uint32_t AppliedColorSpace, uint32_t NewColorSpace)
{
  return (uint32_t)((Lit != 0u && AppliedColorSpace == NewColorSpace) ? 1u : 0u);
}

// HDR 静态元数据 SDP（组 2）的 9 个字。字 0 是 SDP 头：HB0 0、HB1 0x87、HB2 0x1D、HB3 0x13 << 2；字 1～8 是 32 字节
// 载荷：DB0 = 信息帧的版本（帧的第 1 字节）、DB1 = 信息帧的长度（帧的第 2 字节）、DB2～DB27 = 帧的第 4～29 字节
// （校验和之后的 26 字节载荷），DB28～DB31 补 0 [参考:
// ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:2387-2443]。Frame 是
// RkgDispHdmiQpDrmFrame 造的 30 字节 DRM 静态元数据信息帧（头 4 字节、载荷 26 字节）。Frame 为空时返回 0、Words 不动；
// 否则返回 1。纯算术，任意 IRQL。
static __inline int
RkgDpCalcHdrSdp (const uint8_t *Frame, uint32_t *Words)
{
  uint32_t index;
  uint32_t base;

  if (Frame == NULL || Words == NULL) {
    return 0;
  }
  for (index = 0; index < RKG_DP_SDP_BANK_WORDS; index++) {
    Words[index] = 0u;
  }
  Words[0] = 0x00u | (RKG_DP_HDR_SDP_TYPE << 8) | (RKG_DP_HDR_SDP_HB2 << 16) | ((RKG_DP_HDR_SDP_LENGTH << 2) << 24);
  // 载荷前四个字节：版本、长度，再接帧的第 4、5 字节（EOTF 与描述符类型）。
  Words[1] = (uint32_t)Frame[1] | ((uint32_t)Frame[2] << 8) | ((uint32_t)Frame[4] << 16) | ((uint32_t)Frame[5] << 24);
  for (index = 0; index < 6u; index++) {
    base = 6u + index * 4u;
    Words[2u + index] = (uint32_t)Frame[base] | ((uint32_t)Frame[base + 1u] << 8) |
                        ((uint32_t)Frame[base + 2u] << 16) | ((uint32_t)Frame[base + 3u] << 24);
  }
  return 1;
}

// ---- 音频与 SDP 寄存器组 -------------------------------------------------------------------------------------------
// 音频输入固定为 I2S、2 声道、16 位：csaudiork3x 只支持这一种格式，DP 控制器的软复位每次都清掉这些寄存器。
// 声道与每对声道的使能照瑞芯微驱动的 dw_dp_audio_hw_params [参考:
// ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5181-5219]；位宽 16～24 直接写
// AUDIO_DATA_WIDTH（TRM 的取值表里 5'b10000 就是 16 位）。返回 1 表示算出，0 表示声道数或位宽不合法（Value 与
// Mask 不动）。掩码只含被写的四个字段；时间戳版本号、AUDIO_PACKET_ID、AUDIO_MUTE 与 HBR_MODE_ENABLE 保持原值。
static __inline int
RkgDpCalcAudConfig1 (uint32_t Channels, uint32_t Width, uint32_t Spdif, uint32_t *Value, uint32_t *Mask)
{
  uint32_t channels;
  uint32_t enable;

  switch (Channels) {
  case 1u:
    channels = 0u;
    enable = 0x1u;
    break;
  case 2u:
    channels = 1u;
    enable = 0x1u;
    break;
  case 8u:
    channels = 7u;
    enable = 0xFu;
    break;
  default:
    return 0;
  }
  if (Width < 16u || Width > 24u) {
    return 0;
  }
  if (Value != NULL) {
    *Value = (channels << RKG_DP_AUD_NUM_CHANNELS_SHIFT) | (Width << RKG_DP_AUD_DATA_WIDTH_SHIFT) |
             (enable << RKG_DP_AUD_DATA_IN_EN_SHIFT) | ((Spdif != 0u) ? RKG_DP_AUD_INF_SELECT : 0u);
  }
  if (Mask != NULL) {
    *Mask = RKG_DP_AUD_NUM_CHANNELS_MASK | RKG_DP_AUD_DATA_WIDTH_MASK | RKG_DP_AUD_DATA_IN_EN_MASK |
            RKG_DP_AUD_INF_SELECT;
  }
  return 1;
}

// 一组 SDP 在竖或横消隐的使能位：第 n 组是 bit19:2 的第 n 位。本驱动只用组 0～2，Bank 超过 2 时返回 0
// （收不了），调用方按参数错处理。
static __inline uint32_t
RkgDpCalcSdpEnableBit (uint32_t Bank)
{
  return (Bank < RKG_DP_SDP_BANK_COUNT) ? (1u << (RKG_DP_SDP_EN_BANK_SHIFT + Bank)) : 0u;
}

// 音频信息帧 SDP 的 9 个字。字 0 是 SDP 头（HB0 0、HB1 0x84、HB2 0x1B、HB3 0x48，同瑞芯微驱动的
// dw_dp_audio_infoframe_send）；载荷从信息帧的第 4 字节起，即头部之后的 5 字节，校验和不进寄存器 [参考:
// ext-src/armbian-linux-rockchip-typec-dp/drivers/gpu/drm/rockchip/dw-dp.c:5274-5285]。信息帧本身的字节排法照
// ext-src/linux-hdmi-audio/drivers/video/hdmi.c:392-456：第 1 个载荷字节是编码类型（高 4 位）与声道数减 1（低 3
// 位），第 2 个是采样频率（bit4:2）与采样位数（bit1:0），第 3～5 个是编码扩展、声道分配、电平位移与降混标志。
// 瑞芯微驱动把编码类型、采样频率、采样位数都取 STREAM（0，由音频流本身描述格式），只填声道数；本驱动同一口径。
// 字 4～8 为 0：音频信息帧共 14 字节，装不满 9 个字。
static __inline void
RkgDpCalcAudioInfoframeSdp (uint32_t Channels, uint32_t *Words)
{
  uint8_t payload[10];                    // HDMI 音频信息帧的 10 字节载荷（头 4 字节另算）
  uint32_t channels = (Channels >= 2u) ? ((Channels - 1u) & 0x7u) : 0u;
  uint32_t index;

  for (index = 0; index < RKG_DP_SDP_BANK_WORDS; index++) {
    Words[index] = 0u;
  }
  for (index = 0; index < sizeof(payload); index++) {
    payload[index] = 0u;
  }
  // coding_type = HDMI_AUDIO_CODING_TYPE_STREAM（0）、sample_frequency 与 sample_size 同为 STREAM（0）。
  payload[0] = (uint8_t)channels;
  Words[0] = 0x481B8400u;                 // HB0 0x00、HB1 0x84（音频信息帧）、HB2 0x1B、HB3 0x48
  for (index = 0; index < sizeof(payload); index++) {
    Words[1u + index / 4u] |= (uint32_t)payload[index] << (8u * (index % 4u));
  }
}

// ---- EDID -----------------------------------------------------------------------------------------------------------
// EDID 经 I2C-over-AUX 读：从机 0x50 的偏移，块号大于 1 时先写段指针从机 0x30。每块 128 字节，每次读 16 字节。
#define RKG_DP_EDID_I2C_ADDR      0x50u
#define RKG_DP_EDID_SEGMENT_ADDR  0x30u
#define RKG_DP_EDID_BLOCK         128u

// 一块 EDID 的校验：128 字节之和的低 8 位为 0。
static __inline int
RkgDpCalcEdidBlockOk (const uint8_t *Block)
{
  uint32_t sum = 0;
  uint32_t index;

  for (index = 0; index < RKG_DP_EDID_BLOCK; index++) {
    sum += Block[index];
  }
  return ((sum & 0xFFu) == 0) ? 1 : 0;
}

// 块 0 的头是否为 00 FF FF FF FF FF FF 00。
static __inline int
RkgDpCalcEdidHeaderOk (const uint8_t *Block)
{
  uint32_t index;

  if (Block[0] != 0x00u || Block[7] != 0x00u) {
    return 0;
  }
  for (index = 1; index < 7u; index++) {
    if (Block[index] != 0xFFu) {
      return 0;
    }
  }
  return 1;
}

// 一共要读几块：块 0 加它声明的扩展块数（第 126 字节），不超过缓存能放下的块数。
static __inline uint32_t
RkgDpCalcEdidBlocks (const uint8_t *Block0, uint32_t MaxBytes)
{
  uint32_t blocks = 1u + Block0[126];
  uint32_t fit = MaxBytes / RKG_DP_EDID_BLOCK;

  return (blocks < fit) ? blocks : fit;
}

// ---- AUX 系统接口（GUID_DXGK_DP_INTERFACE） -------------------------------------------------------------------------
// 系统五个 DDI 的入参在这里换成整数再判：I2C 的六个位域合成一个标志字，位号与 DXGKARG_DPI2CIOTRANSMISSION 的
// 匿名字段逐位相同 [SDK: km/dispmprt.h 的 DXGKARG_DPI2CIOTRANSMISSION]。主机单测不包含 Windows 头，按这些位号输入。
#define RKG_DP_I2C_READ          0x00000001u   // Read：读
#define RKG_DP_I2C_WRITE         0x00000002u   // Write：写（只放行 MCCS）
#define RKG_DP_I2C_EDDC          0x00000004u   // EDDCMode：E-DDC 设备（0xA0、0xA4）
#define RKG_DP_I2C_OFFSET_SHIFT  3u            // OffsetSizeInBytes：3 位
#define RKG_DP_I2C_OFFSET_MASK   0x00000007u

// 放行的 I2C 地址（系统给的是 8 位写法）：写只放行 MCCS 的 0x6E [网页:
// nc-dispmprt-dxgkddi_dpi2ciotransmission.md 的 Remarks]；E-DDC 只有 0xA0（EDID）与 0xA4（DisplayID）。
#define RKG_DP_I2C_MCCS     0x6Eu
#define RKG_DP_I2C_EDDC_A0  0xA0u
#define RKG_DP_I2C_EDDC_A4  0xA4u

// 一次请求的核对结论；0 = 合格，其余是拒绝的原因码。0 与 1～9 以及 MCCS 由下面两个核对函数返回，也用作日志
// 去重与计数的下标（RKG_DP 的 AuxiReasonSeen 与 AuxiReasonCount）；其余只在 DDI 里判（连接态、上电、入参、
// 传输、边带消息）。原因码只作下标与日志去重用，取值不要求连续；删去一项时其余取值与 REASON_COUNT 不变。
#define RKG_DP_AUXI_OK             0u
#define RKG_DP_AUXI_ROOTPORT       1u    // 根端口不是 0：本驱动只有一个根端口
#define RKG_DP_AUXI_LENGTH         2u    // DPCD 的长度为 0 或大于 16
#define RKG_DP_AUXI_ADDRESS        3u    // DPCD 的地址越界
#define RKG_DP_AUXI_WRITE          4u    // 写请求：DPCD 一律不许写
#define RKG_DP_AUXI_NOOP           5u    // I2C 的读与写都为 0
#define RKG_DP_AUXI_BUFFER         6u    // I2C 的缓冲小于读写的较大值，或大于 128
#define RKG_DP_AUXI_I2C_ADDRESS    7u    // I2C 地址大于 0xFF 或是奇数（按 8 位地址传入）
#define RKG_DP_AUXI_EDDC_ADDRESS   8u    // E-DDC 而地址不是 0xA0、0xA4
#define RKG_DP_AUXI_OFFSET         9u    // 偏移长大于 4 字节
#define RKG_DP_AUXI_IRQL          11u    // IRQL 不是 PASSIVE
#define RKG_DP_AUXI_PORT_OFF      12u    // 开关没把目标 2 报出来（PortMask 不含 bit2）
#define RKG_DP_AUXI_ARGS          13u    // 入参结构指针为空
#define RKG_DP_AUXI_NOT_CONNECTED 14u    // 目标 2 未连接
#define RKG_DP_AUXI_POWERED_OFF   15u    // DP 控制器或组合 PHY 未上电
#define RKG_DP_AUXI_XFER          16u    // AUX 或 I2C-over-AUX 传输失败
#define RKG_DP_AUXI_NO_TARGET     17u    // GetDPAddress 的目标不是目标 2
#define RKG_DP_AUXI_SIDEBAND      18u    // 边带消息：只支持单流，一律不转
#define RKG_DP_AUXI_MCCS          19u    // I2C 的写只放行 MCCS 的 0x6E。与 DPCD 的写分开：两种请求各写一次第一行
#define RKG_DP_AUXI_REASON_COUNT  20u

static __inline const char *
RkgDpCalcAuxiReasonName (uint32_t Reason)
{
  switch (Reason) {
  case RKG_DP_AUXI_ROOTPORT:
    return "root port index is not 0";
  case RKG_DP_AUXI_LENGTH:
    return "length is 0 or above 16 bytes";
  case RKG_DP_AUXI_ADDRESS:
    return "dpcd address is out of range";
  case RKG_DP_AUXI_WRITE:
    return "write is not allowed (dpcd is read only)";
  case RKG_DP_AUXI_NOOP:
    return "neither read nor write is set";
  case RKG_DP_AUXI_BUFFER:
    return "buffer size is below the larger of read and write, or above 128 bytes";
  case RKG_DP_AUXI_I2C_ADDRESS:
    return "i2c address is above 0xff or odd";
  case RKG_DP_AUXI_EDDC_ADDRESS:
    return "e-ddc address is not 0xa0 or 0xa4";
  case RKG_DP_AUXI_OFFSET:
    return "offset size is above 4 bytes";
  case RKG_DP_AUXI_IRQL:
    return "irql is not passive";
  case RKG_DP_AUXI_PORT_OFF:
    return "the dp target is not reported (PortMask bit2 clear)";
  case RKG_DP_AUXI_ARGS:
    return "argument pointer is null";
  case RKG_DP_AUXI_NOT_CONNECTED:
    return "the dp target is not connected";
  case RKG_DP_AUXI_POWERED_OFF:
    return "the dp controller or the combo phy is not powered";
  case RKG_DP_AUXI_XFER:
    return "the aux or i2c-over-aux transfer failed";
  case RKG_DP_AUXI_NO_TARGET:
    return "the target is not the dp target";
  case RKG_DP_AUXI_SIDEBAND:
    return "sideband messages are not supported (single stream only)";
  case RKG_DP_AUXI_MCCS:
    return "write is not allowed (i2c writes go only to the mccs address 0x6e)";
  default:
    return "ok";
  }
}

// 系统读 DPCD 的核对：一笔最多 16 字节、地址在 20 位的 DPCD 空间内、只放行读。次序就是拒绝时写出的原因。
static __inline uint32_t
RkgDpCalcAuxIoCheck (uint32_t Write, uint32_t RootPortIndex, uint32_t Address, uint32_t Size)
{
  if (RootPortIndex != 0u) {
    return RKG_DP_AUXI_ROOTPORT;
  }
  if (Size == 0u || Size > RKG_DP_AUX_MAX_BYTES) {
    return RKG_DP_AUXI_LENGTH;
  }
  if (Address > 0xFFFFFu || Address + Size > 0x100000u) {
    return RKG_DP_AUXI_ADDRESS;
  }
  return (Write != 0u) ? RKG_DP_AUXI_WRITE : RKG_DP_AUXI_OK;
}

// 系统经 AUX 读写 I2C 的核对：读写至少一个、缓冲不小于两者较大值且不超过 128 字节、地址是 8 位偶数、
// 写只放行 MCCS 的 0x6E、E-DDC 只对 0xA0 与 0xA4、偏移不超过 4 字节。次序就是拒绝时写出的原因。
// E-DDC 时偏移长用不到，但同一条上限对两种模式都判：系统送来大于 4 的值时一并拒绝并在日志里写出取值。
static __inline uint32_t
RkgDpCalcI2cIoCheck (uint32_t Flags, uint32_t RootPortIndex, uint32_t I2CAddress, uint32_t BufferSize,
                     uint32_t BytesToWrite, uint32_t BytesToRead)
{
  uint32_t larger = (BytesToWrite > BytesToRead) ? BytesToWrite : BytesToRead;

  if (RootPortIndex != 0u) {
    return RKG_DP_AUXI_ROOTPORT;
  }
  if ((Flags & (RKG_DP_I2C_READ | RKG_DP_I2C_WRITE)) == 0u) {
    return RKG_DP_AUXI_NOOP;
  }
  if (BufferSize < larger || BufferSize > 128u) {
    return RKG_DP_AUXI_BUFFER;
  }
  if (I2CAddress > 0xFFu || (I2CAddress & 1u) != 0u) {
    return RKG_DP_AUXI_I2C_ADDRESS;
  }
  if ((Flags & RKG_DP_I2C_WRITE) != 0u && I2CAddress != RKG_DP_I2C_MCCS) {
    return RKG_DP_AUXI_MCCS;
  }
  if ((Flags & RKG_DP_I2C_EDDC) != 0u && I2CAddress != RKG_DP_I2C_EDDC_A0 && I2CAddress != RKG_DP_I2C_EDDC_A4) {
    return RKG_DP_AUXI_EDDC_ADDRESS;
  }
  if (((Flags >> RKG_DP_I2C_OFFSET_SHIFT) & RKG_DP_I2C_OFFSET_MASK) > 4u) {
    return RKG_DP_AUXI_OFFSET;
  }
  return RKG_DP_AUXI_OK;
}

// 一次 I2C 请求排成的 AUX 请求序列里的一步。
typedef struct _RKG_DP_AUXI_STEP {
  uint32_t Request;      // RKG_DP_AUX_I2C_WRITE 或 RKG_DP_AUX_I2C_READ，非最后一笔都带 RKG_DP_AUX_I2C_MOT
  uint32_t Address;      // 7 位从机地址
  uint32_t Size;         // 这一笔的字节数；0 是结束请求
  uint32_t Prefix;       // 这一笔开头的偏移字节数：取自 Offset 字段，高位在前
  uint32_t PrefixValue;  // 偏移字节的值
  uint32_t Offset;       // 这一笔的数据在 Data 缓冲里的偏移
} RKG_DP_AUXI_STEP;

// 最长的一串：偏移 4 字节加写 128 字节按 16 字节拆成 9 笔，加上读 128 字节的 8 笔与结束一笔。
#define RKG_DP_AUXI_PLAN_MAX 18u

static __inline uint32_t
RkgDpCalcAuxiStep (RKG_DP_AUXI_STEP *Steps, uint32_t MaxSteps, uint32_t *Count, uint32_t Request, uint32_t Address,
                   uint32_t Size, uint32_t Prefix, uint32_t PrefixValue, uint32_t Offset)
{
  if (*Count >= MaxSteps) {
    return 0;
  }
  Steps[*Count].Request = Request;
  Steps[*Count].Address = Address;
  Steps[*Count].Size = Size;
  Steps[*Count].Prefix = Prefix;
  Steps[*Count].PrefixValue = PrefixValue;
  Steps[*Count].Offset = Offset;
  (*Count)++;
  return 1;
}

// 把一次请求排成 AUX 请求序列，返回步数；Steps 放不下时返回 0。
//   E-DDC：段指针不为 0 时先向 0x30 写一字节，再向 I2CAddress >> 1 写 WordOffset 一字节，再分笔读。
//   其余设备：偏移（OffsetSizeInBytes 个字节，高位在前）与要写的数据合成一段，按 16 字节拆开，再分笔读。
//   每一笔都带"事务未结束"，最后一笔零长度、不带，方向取最后一段的方向（读长为 0 时是写）。读到的数据从 Data
//   的起点写回：BufferSizeSupplied 只保证不小于读写的较大值，一写一读共用同一块缓冲。
//   次序与 Linux 的 drm_dp_i2c_xfer 相同 [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:2148-2226]，
//   差别在起始与收尾的两笔空地址包：起始包只在 aux->no_zero_sized 为假时发 [参考: 同一文件:2167-2176]，本驱动不发；
//   收尾包 Linux 在 no_zero_sized 为假时发 [参考: 同一文件:2215-2223]，与本驱动在 RkgDpI2cTransfer 里单独发的结束
//   请求相同；no_zero_sized 为真时 Linux 改为清掉最后一段的"事务未结束"位 [参考: 同一文件:2195-2196]。
static __inline uint32_t
RkgDpCalcI2cIoPlan (uint32_t Flags, uint32_t I2CAddress, uint32_t Offset, uint32_t BytesToWrite,
                    uint32_t BytesToRead, RKG_DP_AUXI_STEP *Steps, uint32_t MaxSteps)
{
  uint32_t count = 0;
  uint32_t address = (I2CAddress >> 1) & 0x7Fu;
  uint32_t prefix;
  uint32_t total;
  uint32_t pos;
  uint32_t size;

  if (Steps == NULL) {
    return 0;
  }
  if ((Flags & RKG_DP_I2C_EDDC) != 0u) {
    // 段指针在 Offset 的 bit14:8，WordOffset 在 bit7:0 [SDK: km/dispmprt.h 的 DXGKARG_DPI2CIOTRANSMISSION]。
    if ((Offset & 0x7F00u) != 0u) {
      if (RkgDpCalcAuxiStep(Steps, MaxSteps, &count, RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT,
                            RKG_DP_EDID_SEGMENT_ADDR, 1u, 1u, (Offset >> 8) & 0x7Fu, 0u) == 0) {
        return 0;
      }
    }
    if (RkgDpCalcAuxiStep(Steps, MaxSteps, &count, RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT, address, 1u, 1u,
                          Offset & 0xFFu, 0u) == 0) {
      return 0;
    }
  } else {
    prefix = (Flags >> RKG_DP_I2C_OFFSET_SHIFT) & RKG_DP_I2C_OFFSET_MASK;
    total = prefix + BytesToWrite;
    for (pos = 0; pos < total; pos += size) {
      size = (total - pos > RKG_DP_AUX_MAX_BYTES) ? RKG_DP_AUX_MAX_BYTES : total - pos;
      if (RkgDpCalcAuxiStep(Steps, MaxSteps, &count, RKG_DP_AUX_I2C_WRITE | RKG_DP_AUX_I2C_MOT, address, size,
                            (pos == 0u) ? prefix : 0u, Offset, (pos > prefix) ? (pos - prefix) : 0u) == 0) {
        return 0;
      }
    }
  }
  for (pos = 0; pos < BytesToRead; pos += size) {
    size = (BytesToRead - pos > RKG_DP_AUX_MAX_BYTES) ? RKG_DP_AUX_MAX_BYTES : BytesToRead - pos;
    if (RkgDpCalcAuxiStep(Steps, MaxSteps, &count, RKG_DP_AUX_I2C_READ | RKG_DP_AUX_I2C_MOT, address, size, 0u, 0u,
                          pos) == 0) {
      return 0;
    }
  }
  // 结束请求：方向取最后一段（读长为 0 时是写），不带"事务未结束"。
  if (RkgDpCalcAuxiStep(Steps, MaxSteps, &count, (BytesToRead > 0u) ? RKG_DP_AUX_I2C_READ : RKG_DP_AUX_I2C_WRITE,
                        address, 0u, 0u, 0u, 0u) == 0) {
    return 0;
  }
  return count;
}

// DXGK 缓存命中判定。执行侧在 Dp->Lock 内用同一个判定决定是否复制缓存；写缓存的一方也在同一把锁内整代发布。
// 减法写法避免地址加长度先溢出。
static __inline uint32_t
RkgDpCalcDpcdCacheHit (uint32_t CapsValid, uint32_t Address, uint32_t Size)
{
  if (CapsValid == 0u || Size == 0u || Address >= RKG_DP_DPCD_CAPS_SIZE) {
    return 0u;
  }
  return (Size <= RKG_DP_DPCD_CAPS_SIZE - Address) ? 1u : 0u;
}

static __inline uint32_t
RkgDpCalcEdidCacheHit (uint32_t EdidLen, uint32_t Base, uint32_t Size)
{
  if (Size == 0u || Base >= EdidLen) {
    return 0u;
  }
  return (Size <= EdidLen - Base) ? 1u : 0u;
}

// ---- 连接器绑定的并发判定与目标 2 翻页门（纯函数） ---------------------------------------------------------------------
// 绑定开始的判定。输入是 Bound/Binding/Started 的同一份快照，输出给执行侧决定要不要占用本次绑定尝试；
// 八种组合都进主机自测，执行侧不在锁外另造一份规则。
#define RKG_DPCONN_BIND_BEGIN     0u   // 未绑定、没有进行中的绑定且已启动：可以开始
#define RKG_DPCONN_BIND_ALREADY   1u   // 已绑定：本次到达通知是重复通知
#define RKG_DPCONN_BIND_BUSY      2u   // 另一次绑定正在进行
#define RKG_DPCONN_BIND_STOPPED   3u   // 显示模块已停止：不许再发布绑定

static __inline uint32_t
RkgDpCalcConnBindAction (uint32_t Bound, uint32_t Binding, uint32_t Started)
{
  if (Started == 0u) {
    return RKG_DPCONN_BIND_STOPPED;
  }
  if (Bound != 0u) {
    return RKG_DPCONN_BIND_ALREADY;
  }
  if (Binding != 0u) {
    return RKG_DPCONN_BIND_BUSY;
  }
  return RKG_DPCONN_BIND_BEGIN;
}

// 绑定发布判定。绑定尝试在锁外打开设备、取接口表与登记回调；这一段时间里 QUERY_REMOVE、REMOVE_COMPLETE
// 或 Stop 都可能先到。执行侧在尝试开始时取 BindSeq，解绑/停止会让它前进；发布前在同一个锁里按同一份规则判定，
// 代数不等、已被撤销、已绑定或已停止都不得发布。返回 1 = 可以发布。
static __inline uint32_t
RkgDpCalcConnBindPublish (uint32_t Started, uint32_t Bound, uint32_t BindSeq, uint32_t AttemptSeq)
{
  return (Started != 0u && Bound == 0u && BindSeq == AttemptSeq) ? 1u : 0u;
}

// 目标 2 的翻页门。bit31 是开放位，低 31 位是正在写 CLUSTER0/VP0 的翻页数；DIRQL 不能等 KMUTEX，
// 因此翻页只在真正写寄存器的微秒段进入门内，拆除路径在 PASSIVE 先关开放位、再等门内计数归零。
// 三个迁移都是纯函数，执行侧用比较交换循环落实；主机自测按状态矩阵核对。
#define RKG_DP_FLIPGATE_OPEN       0x80000000u
#define RKG_DP_FLIPGATE_COUNT_MASK 0x7FFFFFFFu

// 开放且计数未溢出时可以进入；Next 取计数加 1 后的整字。关门后为 0、溢出或未开放都返回 0。
static __inline uint32_t
RkgDpCalcFlipGateTryEnter (uint32_t State, uint32_t *Next)
{
  uint32_t count = State & RKG_DP_FLIPGATE_COUNT_MASK;

  if ((State & RKG_DP_FLIPGATE_OPEN) == 0u || count == RKG_DP_FLIPGATE_COUNT_MASK) {
    return 0u;
  }
  *Next = State + 1u;
  return 1u;
}

// 离开门内：计数减 1，开放位原样保留。计数已为 0 是执行侧的配对错误，返回 0 且 Next 不动。
static __inline uint32_t
RkgDpCalcFlipGateLeave (uint32_t State, uint32_t *Next)
{
  if ((State & RKG_DP_FLIPGATE_COUNT_MASK) == 0u) {
    return 0u;
  }
  *Next = State - 1u;
  return 1u;
}

// 关开放位：低 31 位的未完成计数保留，拆除侧随后等它归零。返回 1 = 开放位由本调用清掉。
static __inline uint32_t
RkgDpCalcFlipGateClose (uint32_t State, uint32_t *Next)
{
  *Next = State & RKG_DP_FLIPGATE_COUNT_MASK;
  return ((State & RKG_DP_FLIPGATE_OPEN) != 0u) ? 1u : 0u;
}

// 门内是否已经没有翻页（低 31 位为 0）。
static __inline uint32_t
RkgDpCalcFlipGateDrained (uint32_t State)
{
  return ((State & RKG_DP_FLIPGATE_COUNT_MASK) == 0u) ? 1u : 0u;
}

// 重新开放：只允许在计数归零后开门，避免把关门期间误进半段的状态重新放大。返回 1 = 可以开。
static __inline uint32_t
RkgDpCalcFlipGateOpen (uint32_t State, uint32_t *Next)
{
  if ((State & RKG_DP_FLIPGATE_COUNT_MASK) != 0u) {
    return 0u;
  }
  *Next = State | RKG_DP_FLIPGATE_OPEN;
  return 1u;
}

// ---- 执行入口（内核里才有） -----------------------------------------------------------------------------------------
#ifdef _NTDDK_

#include "../usbc/usbc_dpif.h"   // 连接器驱动的接口表与状态快照

#define RKG_DP_EDID_MAX  512u    // EDID 缓存上限，与两个 HDMI 口相同：4 块

// AuxiCalls 的下标：五个 DDI 各一个（顺序即 dispmprt.h 的 DXGK_DP_INTERFACE 成员顺序）。
#define RKG_DP_AUXI_CALL_CAPS  0u   // DxgkDdiQueryDPCaps
#define RKG_DP_AUXI_CALL_ADDR  1u   // DxgkDdiGetDPAddress
#define RKG_DP_AUXI_CALL_AUX   2u   // DxgkDdiDPAuxIoTransmission
#define RKG_DP_AUXI_CALL_I2C   3u   // DxgkDdiDPI2CIoTransmission
#define RKG_DP_AUXI_CALL_SBM   4u   // DxgkDdiDPSBMTransmission
#define RKG_DP_AUXI_CALL_COUNT 5u

// DP0 控制器的状态。OpLock 串行连接/训练/断开/换模式/电源/停止与系统 AUX 的慢操作；Lock 保护状态字段与
// DPCD/EDID 缓存的整代发布；AuxLock 串行化单笔 AUX。加锁顺序：OpLock → Lock → AuxLock。
// 全部入口在 PASSIVE_LEVEL：AUX 轮询与训练里的等待用 KeDelayExecutionThread，组合 PHY 的调用是跨驱动的
// 可等待调用。蓝屏与中断路径不调本模块。
typedef struct _RKG_DPCONN RKG_DPCONN;

// 组合 PHY 的 DP 侧三个操作。由连接器绑定模块（dispout_dpconn.c）在绑定时与连接器对象成对登记（RkgDpSetConnector），
// 控制器只经这张表调，不直接调绑定模块的函数；解绑时两者一起清。
typedef struct _RKG_DP_PHY_OPS {
  NTSTATUS (*Power)(_Inout_ RKG_DPCONN *Conn, _In_ BOOLEAN On);
  NTSTATUS (*SetRate)(_Inout_ RKG_DPCONN *Conn, _In_ ULONG RateMbps, _In_ ULONG Lanes, _In_ ULONG Ssc);
  NTSTATUS (*SetVoltages)(_Inout_ RKG_DPCONN *Conn, _In_ ULONG Lanes, _In_reads_(4) const UCHAR *Swing,
                          _In_reads_(4) const UCHAR *PreEmphasis);
} RKG_DP_PHY_OPS;

typedef struct _RKG_DP {
  FAST_MUTEX Lock;
  FAST_MUTEX AuxLock;
  RKG_LOCK OpLock;             // 目标 2 一次一个慢操作（连接/断开/守护、换模式、电源、停止与系统 AUX）；PASSIVE
  volatile UCHAR *Regs;        // DP0 的寄存器窗口（0xFDE50000，长 0x4000），由调用方映射
  ULONG RegsLength;
  volatile UCHAR *Cru;         // CRU（0xFD7C0000），至少映射到 +0xAE4
  volatile UCHAR *Pmu1;        // PMU1（0xFD8D8000），至少映射到 +0x294
  // 连接器绑定对象与 PHY 接口表，Conn 与 PhyOps 成对登记。未绑定时都为 NULL；由绑定模块（dispout_dpconn.c）在绑定与
  // 解绑时经 RkgDpSetConnector 改写，组合 PHY 的调用经 PhyOps 里那边的 rundown 包装发，不直接访问接口表。
  RKG_DPCONN *Conn;
  const RKG_DP_PHY_OPS *PhyOps;
  BOOLEAN Powered;             // PD_VO0、时钟与复位已就绪，控制器已初始化
  BOOLEAN PhyOn;               // 组合 PHY 的 DP 侧已上电
  BOOLEAN CapsValid;
  ULONG HwVersion;
  ULONG HwVersionType;
  ULONG HwConfig1;
  UCHAR MstCap;                // 未读或读失败为 0xFF；有效性由本次检测的日志区分
  UCHAR MstCtrl;               // 写零前的读数；未读或读失败为 0xFF
  ULONG MstKind;
  BOOLEAN MstCleared;          // 本次检测成功写零，不代表写后重读
  UCHAR Dpcd[RKG_DP_DPCD_CAPS_SIZE];
  RKG_DP_CAPS Caps;
  BOOLEAN VscOk;               // 对端支持 VSC SDP 的色度扩展（DPCD 0x2210 的 bit3）；RkgDpDetect 每次重读
  ULONG SinkCount;
  ULONG MaxRate;               // 本次可用的上限
  ULONG MaxLanes;
  ULONG Rate;                  // 当前链路参数
  ULONG Lanes;
  BOOLEAN Trained;
  RKG_DP_TRAIN_SET Train;
  UCHAR LinkStatus[RKG_DP_DPCD_LINK_STATUS_SIZE];   // 最近一次读到的链路状态
  ULONG64 LastTrainOk100ns;       // 最近一次训练通过的 100 ns 时刻（与日志行首同一时钟）；没有时为 0
  ULONG TrainFailStage;           // 最近一次训练失败的阶段（RKG_DP_TRAIN_STAGE_*）
  NTSTATUS TrainFailStatus;       // 最近一次训练失败的状态码；成功训练后两者都清 0
  BOOLEAN StreamOn;
  BOOLEAN AudioOn;             // 音频输入、时间戳 SDP、音频流 SDP 与组 0 已按本模块的固定格式打开
  BOOLEAN HdrSdpOn;            // 组 2（HDR 静态元数据 SDP）已写入并在竖消隐发；软复位清掉组 2 时一并清 0
  RKG_DP_TIMING Timing;
  UCHAR Edid[RKG_DP_EDID_MAX];
  ULONG EdidLen;
  // 计数与最近一次失败。
  ULONG AuxTransfers;
  ULONG AuxFailures;
  ULONG AuxLastAddress;
  ULONG AuxLastStatus;
  ULONG AuxLastResult;
  ULONG Trainings;
  ULONG TrainFailures;
  ULONG Retrains;
  // AUX 系统接口（GUID_DXGK_DP_INTERFACE）的计数，都由 Interlocked 改：系统可能从多个线程调这些 DDI。
  //   AuxiCalls[下标]：五个 DDI 各一个入口计数（RKG_DP_AUXI_CALL_*），含被拒绝的调用。
  //   AuxiReasonSeen：拒绝与失败的原因位图（位 = 1 << RKG_DP_AUXI_*），同一原因只有第一次写日志；
  //   AuxiReasonCount：每个原因的次数。驱动加载以来不清，换显示器也不清。
  volatile LONG AuxiCalls[RKG_DP_AUXI_CALL_COUNT];
  volatile LONG AuxiReasonSeen;
  volatile LONG AuxiReasonCount[RKG_DP_AUXI_REASON_COUNT];
} RKG_DP;

VOID RkgDpInit (_Out_ RKG_DP *Dp);
VOID RkgDpAttach (_Inout_ RKG_DP *Dp, _In_ volatile UCHAR *Regs, _In_ ULONG RegsLength, _In_ volatile UCHAR *Cru,
                  _In_ volatile UCHAR *Pmu1);
VOID RkgDpSetConnector (_Inout_ RKG_DP *Dp, _In_opt_ RKG_DPCONN *Conn, _In_opt_ const RKG_DP_PHY_OPS *Ops);
NTSTATUS RkgDpPowerOn (_Inout_ RKG_DP *Dp);
VOID RkgDpPowerOff (_Inout_ RKG_DP *Dp);
NTSTATUS RkgDpDpcdRead (_Inout_ RKG_DP *Dp, _In_ ULONG Address, _Out_writes_bytes_(Size) UCHAR *Buffer, _In_ ULONG Size);
NTSTATUS RkgDpDpcdWrite (_Inout_ RKG_DP *Dp, _In_ ULONG Address, _In_reads_bytes_(Size) const UCHAR *Buffer, _In_ ULONG Size);
NTSTATUS RkgDpDetect (_Inout_ RKG_DP *Dp, _In_ ULONG ConnectorLanes);
NTSTATUS RkgDpReadEdid (_Inout_ RKG_DP *Dp);
// ClockKhz 与线路格式（编码、每分量位数）一起给：带宽按"像素时钟 × 每像素位数 ÷ 8"判，4:2:0 与 4:2:2 的每像素
// 位数比 RGB 8 位少，同一模式能装在更窄的链路上。
NTSTATUS RkgDpLinkTrain (_Inout_ RKG_DP *Dp, _In_ ULONG ClockKhz, _In_ ULONG Encoding, _In_ ULONG Bpc);
// Timing 的 Encoding、Bpc、Vsc、Colorimetry 是本次的线路格式：视频参数按它算，Vsc 为 1 时开视频流之后写组 1
// 的 VSC SDP（只在竖消隐发），为 0 时清组 1 的使能。
NTSTATUS RkgDpVideoEnable (_Inout_ RKG_DP *Dp, _In_ const RKG_DP_TIMING *Timing);
VOID RkgDpOutputOff (_Inout_ RKG_DP *Dp, _In_ BOOLEAN SinkPresent);
NTSTATUS RkgDpWatch (_Inout_ RKG_DP *Dp, _Out_ BOOLEAN *SinkGone, _Out_ RKG_DP_WATCH_RESULT *Result);

// ---- 音频与 SDP 寄存器组（dispout_dp.c） ----------------------------------------------------------------------------
// 这几个入口都持 Dp->Lock 自己加解锁：调用方不得持 Disp->Lock（controller/design.md 的"并发与加锁"）。控制器未上电时
// 一笔不写，返回 STATUS_DEVICE_NOT_READY（RkgDpHdrSdpOff 没有返回值，只清记录）。控制寄存器写后读回
// 核对，不一致时写一行（偏移、写入值、读回值）；SDP 寄存器组只写不读（见 docs/external/dw-dp/README.md）。
//   RkgDpSdpWrite：写一组 SDP（9 个字：头 1 个、载荷 8 个）。先清这一组在两个控制寄存器里的使能位，写完再按
//     Vertical、Horizontal 置位：控制器在自动模式下边写边发会混进半旧的内容（TRM 要求先关该组）。
//     Bank 只收 0～2（RKG_DP_SDP_BANK_*）。
//   RkgDpSdpDisable：清一组 SDP 在两个控制寄存器里的使能位。
//   RkgDpAudioEnable：按固定格式（SPDIF、2 声道、16 位）写 AUD_CONFIG1 的四个字段，打开时间戳与音频流 SDP，再把音频
//     信息帧写进组 0、只在竖消隐发。AudConfig1 非空时带回 AUD_CONFIG1 的读回值。
//   RkgDpHdrSdpSet：把 HDR 静态元数据 SDP 写进组 2（只在竖消隐发）。Frame 是 RkgDispHdmiQpDrmFrame 造的 30 字节帧。
//   RkgDpHdrSdpOff：清组 2 在两个控制寄存器里的使能位。
NTSTATUS RkgDpSdpWrite (_Inout_ RKG_DP *Dp, _In_ ULONG Bank, _In_reads_(RKG_DP_SDP_BANK_WORDS) const uint32_t *Words,
                        _In_ ULONG Vertical, _In_ ULONG Horizontal);
NTSTATUS RkgDpSdpDisable (_Inout_ RKG_DP *Dp, _In_ ULONG Bank);
NTSTATUS RkgDpAudioEnable (_Inout_ RKG_DP *Dp, _Out_opt_ ULONG *AudConfig1);
NTSTATUS RkgDpHdrSdpSet (_Inout_ RKG_DP *Dp, _In_reads_bytes_(30) const uint8_t *Frame);
VOID RkgDpHdrSdpOff (_Inout_ RKG_DP *Dp);

// ---- 供 AUX 系统接口与以后的调用方用的两个通用入口（dispout_dp.c） -------------------------------------------------
// 两个都整段持 AuxLock：一笔 I2C 事务中间不能插进别的 AUX 请求，否则对端的"事务未结束"状态会错。调用方不得
// 持 Disp->Lock。未上电、组合 PHY 未上电时返回 STATUS_DEVICE_NOT_READY。
//   RkgDpAuxRead：原生 AUX 读，按 16 字节拆分。Done 是已读的字节数（失败时是失败前读到的）；Native 是最后一笔
//     的结果码（RKG_DP_AUX_*）与 AUX_STATUS 的应答四位（Native = 结果码 | 应答 << 8）。Size 为 0 时什么都不发。
//   RkgDpI2cTransfer：一次 I2C 事务。先写 WriteLen 个字节（每笔 16 字节，带"事务未结束"），再读 ReadLen 个字节
//     （同上），最后一笔零长度、不带"事务未结束"，方向取最后一段。WriteLen 为 0 时只读，ReadLen 为 0 时只写。
//     读到的字节数不足按失败处理（*Read 是已收到的字节数），*Written 是已写成的字节数；*Native 同上。
NTSTATUS RkgDpAuxRead (_Inout_ RKG_DP *Dp, _In_ ULONG Address, _Out_writes_bytes_(Size) UCHAR *Buffer, _In_ ULONG Size,
                       _Out_ ULONG *Done, _Out_ ULONG *Native);
NTSTATUS RkgDpI2cTransfer (_Inout_ RKG_DP *Dp, _In_ ULONG Addr7, _In_reads_bytes_opt_(WriteLen) const UCHAR *WriteBuf,
                           _In_ ULONG WriteLen, _Out_writes_bytes_opt_(ReadLen) UCHAR *ReadBuf, _In_ ULONG ReadLen,
                           _Out_ ULONG *Written, _Out_ ULONG *Read, _Out_ ULONG *Native);

// ---- AUX 系统接口的五个 DDI（dispout_dpaux.c） ---------------------------------------------------------------------
// 只在 WDDM 2.7 及以上的接口版本里有 GUID_DXGK_DP_INTERFACE [网页:
// ext-src/windows-driver-docs-ddi-dispmprt/wdk-ddi-src/content/dispmprt/ns-dispmprt-dxgk_dp_interface.md 的 Remarks]。
#if (DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM2_7)
_Function_class_(DXGKDDI_QUERYDPCAPS) NTSTATUS RkgDpAuxiQueryDPCaps (_In_ HANDLE Context, _Out_ PDXGKARG_QUERYDPCAPS pArgs);
_Function_class_(DXGKDDI_GETDPADDRESS) NTSTATUS RkgDpAuxiGetDPAddress (_In_ HANDLE Context, _Inout_ PDXGKARG_GETDPADDRESS pArgs);
_Function_class_(DXGKDDI_DPAUXIOTRANSMISSION) NTSTATUS RkgDpAuxiAuxIoTransmission (_In_ HANDLE Context, _Inout_ PDXGKARG_DPAUXIOTRANSMISSION pArgs);
_Function_class_(PDXGKDDI_DPI2CIOTRANSMISSION) NTSTATUS RkgDpAuxiI2cIoTransmission (_In_ HANDLE Context, _Inout_ PDXGKARG_DPI2CIOTRANSMISSION pArgs);
_Function_class_(DXGKDDI_DPSBMTRANSMISSION) NTSTATUS RkgDpAuxiSbmTransmission (_In_ HANDLE Context, _Inout_ PDXGKARG_DPSBMTRANSMISSION pArgs);
#endif

// ---- 与连接器驱动的绑定（dispout_dpconn.c） -------------------------------------------------------------------------
// 绑定的状态。Lock 保护绑定状态与接口表副本；Events 是事件回调里的近似诊断计数，用 InterlockedIncrement 改。
// 通知回调与启停都在 PASSIVE_LEVEL。
typedef struct _RKG_DPCONN {
  FAST_MUTEX Lock;
  EX_RUNDOWN_REF Rundown;      // 接口表调用的拆除保护：Bound 清零后等调用方离开才释放接口
  PDRIVER_OBJECT DriverObject;
  PVOID InterfaceNotify;       // 设备接口到达的通知句柄
  PVOID TargetNotify;          // 目标设备移除的通知句柄
  PFILE_OBJECT File;           // 打开连接器设备得到的文件对象；它使设备在关闭之前不会被移除
  PDEVICE_OBJECT Device;
  RK3588USBC_DP_INTERFACE Interface;
  BOOLEAN Bound;               // Interface 有效
  BOOLEAN Binding;             // 一次绑定尝试正在进行（打开设备到发布/收尾之间）
  BOOLEAN Unbinding;           // 已发布的一次解绑正在锁外等 rundown 与释放；完成时置 UnbindDone
  KEVENT UnbindDone;           // 初始即置位；Unbinding 为 1 时清除，绑定入口在它上面等上一代收尾
  BOOLEAN BindAbort;           // 本次尝试已被解绑或停止撤销（诊断用；代数同时前进）
  BOOLEAN BindRetry;           // 取消移除到达时另一次绑定未收尾，末尾要按同一名称补一次重绑
  ULONG BindSeq;               // 绑定/撤销代数：开始后解绑或停止都会让它前进
  BOOLEAN Started;
  PKEVENT WakeEvent;           // 连接器的 DP 状态变化时置它，唤醒热插拔线程
  RKG_DP *Dp;                  // 绑定与解绑时把接口表交给 DP 控制器
  UNICODE_STRING LinkName;     // 连接器设备接口的符号链接名（取消移除时重新打开用）
  WCHAR LinkBuffer[260];
  ULONG Binds;
  ULONG Unbinds;
  ULONG Events;
} RKG_DPCONN;

NTSTATUS RkgDpConnStart (_Out_ RKG_DPCONN *Conn, _In_ PDRIVER_OBJECT DriverObject, _In_ PKEVENT WakeEvent,
                         _In_opt_ RKG_DP *Dp);
VOID RkgDpConnStop (_Inout_ RKG_DPCONN *Conn);
VOID RkgDpConnQueryState (_Inout_ RKG_DPCONN *Conn, _Out_ RK3588USBC_DP_STATE *State);
// 组合 PHY 的接口调用包装：取 rundown 与 Bound 快照后在锁外调用；未绑定或正在拆除返回 STATUS_DEVICE_NOT_READY。
NTSTATUS RkgDpConnPhyPower (_Inout_ RKG_DPCONN *Conn, _In_ BOOLEAN On);
NTSTATUS RkgDpConnPhySetRate (_Inout_ RKG_DPCONN *Conn, _In_ ULONG RateMbps, _In_ ULONG Lanes, _In_ ULONG Ssc);
NTSTATUS RkgDpConnPhySetVoltages (_Inout_ RKG_DPCONN *Conn, _In_ ULONG Lanes, _In_reads_(4) const UCHAR *Swing,
                                  _In_reads_(4) const UCHAR *PreEmphasis);

#endif  // _NTDDK_
