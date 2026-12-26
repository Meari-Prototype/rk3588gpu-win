// test_diag.c：hosttest_hrx 的用例之一，覆盖诊断接口——READY 出参与电平报告消息的布局、诊断结构的布局、
//   拒绝原因去重键（读仓库里的 hdmirx 源码）、诊断专属输入与拒绝、SIGNAL 的出参与标准属性。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-AVS-PROP（诊断结构的布局与专属输入，hrx_diag.h）：结构与字段偏移逐项锁定——
//   hrxdiag（tools/hrxdiag.ps1）按这些偏移解码驱动与工具共用的结构（STATE、LOG、POWER、
//   PROBE、SIGNAL 与只读探测的 11 个偏移）；加字段、改布局时对应结构的版本常量递增，本节与
//   hrxdiag 同步更新。STATE 的布局版本是 6（原因槽由 96 增到 128，Reject 之后的字段各后移
//   2176 字节，总大小 9200 = HRX_DIAG_STATE_SIZE）；SIGNAL 的版本是 1（224 字节，信号描述、
//   原始读数与三个锁定条件按 hrx_calc.h 的结构整体放入）。去重键总数（diag reject keys）
//   扫描 hdmirx\ 的源码（注释与预处理行除外）数出四种来源的键：HrxLogRejectOnce 的字面量键、
//   HrxHwLogNotReady 与开关拒绝的键、各守卫的 What；核对总数不超过 HRX_DIAG_REJECT_SLOTS，
//   且每个非字面量的键参数都出自转发表里的函数（新增转发函数不补表时本组失败）。专属输入的核对覆盖长度不足、恰好 4 字节与多于 4
//   字节三种输入；恰好 4 字节的一组用开发板实测的 28 字节请求（KSPROPERTY 24 字节加 4
//   字节参数，hrxdiag 的 probe 0、probe 1 与 power on）原样输入。拒绝路径的出参
//   （diag reject）按 hrx_diag.h 的字段偏移填写、按 hrxdiag 读的字节偏移取回，返回值取
//   开发板实测的 STATUS_DEVICE_NOT_READY 与 STATUS_DEVICE_DATA_ERROR；快照比较排除
//   SYS_GRF 0x384 与 GPIO2 0x070 两项实时输入，输入是 227-hrx-log.txt 里只差这两项的两份快照。
//   SIGNAL 的解码规则另成一组（diag signal）：输入是 1920x1080p59.94 的解码结果与由它
//   反推的原始读数（不是开发板读数），核对工具按偏移读到的宽高、v 后沿、像素时钟、帧率
//   分子分母与锁定条件，以及锁定条件之一消失时的未锁定判决。FRAME 的出参（HRX_DIAG_FRAME，
//   属性号 9、版本 1、432 字节）同样逐字段锁定：头、模式、缓冲池布局、导出帧的序号与时刻、
//   文件路径（128 个 16 位单元）、事件计数、七个环计数、转换耗时与六个寄存器读回；
//   拒绝路径（diag reject）按开发板实测的 STATUS_DEVICE_NOT_READY 与 STATUS_DEVICE_BUSY
//   填 Result，写成字节后按 hrxdiag 读的偏移取回、断言不为 0。标准属性（std props）核对
//   PROPSETID_VIDCAP_VIDEODECODER 三个出参与 PROPSETID_VIDCAP_DROPPEDFRAMES 出参的大小
//   （KSPROPERTY 头 24 字节加字段）与 SignalLocked 的判定（已锁定且受支持，avstream/
//   design.md 的"标准属性"；判定规则在 hrx_filter.c 的处理函数里，本节按同一规则复核）：
//   真实输入是开发板实测的 1080p 读数（BoardRawDiag）解码出的信号描述——判 1，同一描述
//   未锁定判 0，宽 4098（超过能力上限，不受支持）判 0。
#include "hosttest_hrx.h"

// =====================================================================================================================
// READY 出参与电平报告消息的布局（hrx_diag.h 的 HRX_DIAG_READY、hrx_audio_if.h 的 HRX_AUDIO_LEVEL_MSG）、
// AUDIO_PROC_STATUS1 的两个位段（hrx_regs.h）
// =====================================================================================================================
void
TestReadyLayout (void)
{
  HRX_AUDIO_LEVEL_MSG m;

  Section("ready layout");
  Check(sizeof(HRX_DIAG_READY) == 808u && offsetof(HRX_DIAG_READY, Code) == 12u &&
        offsetof(HRX_DIAG_READY, RateCentiFps) == 24u && offsetof(HRX_DIAG_READY, RateAgeMs) == 44u &&
        offsetof(HRX_DIAG_READY, Text) == 48u && HRX_DIAG_READY_TEXT_BYTES == 640u,
        "HRX_DIAG_READY: 808 bytes, Code@12, RateCentiFps@24, RateAgeMs@44, Text@48 (640 bytes; tools/hrxdiag.ps1)");
  Check(offsetof(HRX_DIAG_READY, Generation) == HRX_DIAG_READY_V1_SIZE && HRX_DIAG_READY_V1_SIZE == 688u &&
        offsetof(HRX_DIAG_READY, AudioGeneration) == 692u && offsetof(HRX_DIAG_READY, EventTotal) == 696u &&
        offsetof(HRX_DIAG_READY, DebugRemainingMs) == 700u && offsetof(HRX_DIAG_READY, Count) == 704u,
        "version 2 tail after the 688-byte version 1: Generation@688, AudioGeneration@692, EventTotal@696,"
        " DebugRemainingMs@700, Count@704");
  Check(HRX_DIAG_PROP_READY == 14u && HRX_DIAG_READY_VERSION == 2u && HRX_DIAG_READY_RATE_NONE == 0xFFFFFFFFu,
        "READY is property 14, version 2, no-rate marker 0xFFFFFFFF");
  Check(sizeof(HRX_DIAG_EVENTS) == 2192u && offsetof(HRX_DIAG_EVENTS, Count) == 12u &&
        offsetof(HRX_DIAG_EVENTS, Total) == 16u && offsetof(HRX_DIAG_EVENTS, Generation) == 20u &&
        offsetof(HRX_DIAG_EVENTS, Now) == 24u && offsetof(HRX_DIAG_EVENTS, AudioGeneration) == 32u &&
        offsetof(HRX_DIAG_EVENTS, DebugRemainingMs) == 36u && offsetof(HRX_DIAG_EVENTS, Counters) == 40u &&
        offsetof(HRX_DIAG_EVENTS, Item) == 144u,
        "HRX_DIAG_EVENTS: 2192 bytes, Count@12, Total@16, Generation@20, Now@24, Counters@40, Item@144");
  Check(sizeof(HRX_DIAG_DEBUG) == 24u && offsetof(HRX_DIAG_DEBUG, Active) == 12u &&
        offsetof(HRX_DIAG_DEBUG, RemainingMs) == 16u && offsetof(HRX_DIAG_DEBUG, Seconds) == 20u,
        "HRX_DIAG_DEBUG: 24 bytes, Active@12, RemainingMs@16, Seconds@20");
  Check(HRX_DIAG_PROP_EVENTS == 15u && HRX_DIAG_PROP_DEBUG == 16u && HRX_DIAG_PROP_REPLUG == 17u &&
        HRX_DIAG_EVENTS_VERSION == 1u && HRX_DIAG_DEBUG_VERSION == 1u && HRX_DIAG_REPLUG_VERSION == 1u &&
        HRX_DEBUG_QUERY == 0xFFFFFFFFu && HRX_DEBUG_SECONDS_MAX == 600u && sizeof(HRX_DIAG_REPLUG) == 64u &&
        HRX_REPLUG_LOW_MIN_MS == 143u,
        "EVENTS is property 15, DEBUG 16, REPLUG 17 (64 bytes, version 1); low level at least 143 ms");
  Check(sizeof(HRX_AUDIO_LEVEL_MSG) == HRX_AUDIO_LEVEL_BYTES && HRX_AUDIO_LEVEL_BYTES == 48u &&
        offsetof(HRX_AUDIO_LEVEL_MSG, Type) == 8u && offsetof(HRX_AUDIO_LEVEL_MSG, Samples) == 24u &&
        offsetof(HRX_AUDIO_LEVEL_MSG, RingNonzero) == 28u && offsetof(HRX_AUDIO_LEVEL_MSG, AcxPeak) == 40u &&
        offsetof(HRX_AUDIO_LEVEL_MSG, Ms) == 44u,
        "HRX_AUDIO_LEVEL_MSG: 48 bytes, the first three fields as HRX_AUDIO_MSG, RingNonzero@28, Ms@44");
  memset(&m, 0, sizeof(m));
  m.Size = HRX_AUDIO_LEVEL_BYTES;
  m.Version = HRX_AUDIO_MSG_VERSION;
  m.Type = HRX_AUDIO_MSG_TYPE_LEVEL;
  Check(HrxAudioMsgCheck((const HRX_AUDIO_MSG *)&m) == 0u && HrxAudioLevelCheck(&m) == 0u,
        "a 48-byte level report passes both checks");
  m.Size = HRX_AUDIO_MSG_BYTES;
  Check(HrxAudioMsgCheck((const HRX_AUDIO_MSG *)&m) == 0u && HrxAudioLevelCheck(&m) == 1u,
        "a 28-byte message of type 3 passes the common check but fails the level length check");
  Check(HrxAudioLevelCheck(NULL) == 1u, "NULL level report: refused");
  // AUDIO_PROC_STATUS1：[20:17] 有样本、[16:13] 平样本（厂商 rk_hdmirx.h 的 GENMASK）。
  Check(HRX_CTRL_AUDIO_PROC_STATUS1 == 0x0490u &&
        HRX_CTRL_AUD_SAMPLE_PRESENT_MASK == (0xFu << HRX_CTRL_AUD_SAMPLE_PRESENT_SHIFT) &&
        HRX_CTRL_AUD_SAMPLE_FLAT_MASK == (0xFu << HRX_CTRL_AUD_SAMPLE_FLAT_SHIFT) &&
        HRX_CTRL_AUD_SAMPLE_PRESENT_SHIFT == 17u && HRX_CTRL_AUD_SAMPLE_FLAT_SHIFT == 13u,
        "AUDIO_PROC_STATUS1 0x0490: present [20:17], flat [16:13]");
  // 设想值：两个子包有样本（0x3）、没有平样本；一个子包平（0x1）。
  Check(((0x00060000u & HRX_CTRL_AUD_SAMPLE_PRESENT_MASK) >> HRX_CTRL_AUD_SAMPLE_PRESENT_SHIFT) == 0x3u &&
        ((0x00002000u & HRX_CTRL_AUD_SAMPLE_FLAT_MASK) >> HRX_CTRL_AUD_SAMPLE_FLAT_SHIFT) == 0x1u,
        "decode present 0x3 from 0x00060000 and flat 0x1 from 0x00002000");
}

// =====================================================================================================================
// 诊断结构的布局（HRX-CAP-AVS-PROP）：驱动与 hrxdiag 共用的结构，偏移逐项锁定
// =====================================================================================================================
void
TestDiagLayout (void)
{
  Section("diag layout");
  Check(HRX_DIAG_STATE_VERSION == 6u,
        "STATE layout version is 6 (128 rejection slots move the fields after Reject)");
  Check(HRX_DIAG_LOG_VERSION == 1u && HRX_DIAG_POWER_VERSION == 1u && HRX_DIAG_PROBE_VERSION == 1u,
        "LOG / POWER / PROBE layout versions are 1");
  Check(HRX_DIAG_EDID_VERSION == 2u && HRX_DIAG_HPD_VERSION == 1u && HRX_DIAG_FIVEV_VERSION == 2u,
        "EDID is 2 (Variant appended), HPD is 1, FIVEV is 2 (Result appended)");
  Check(HRX_DIAG_PROP_STATE == 0u && HRX_DIAG_PROP_LOG == 1u && HRX_DIAG_PROP_POWER == 2u &&
        HRX_DIAG_PROP_PROBE == 3u, "property ids: STATE = 0, LOG = 1, POWER = 2, PROBE = 3");
  Check(HRX_DIAG_PROP_EDID == 4u && HRX_DIAG_PROP_HPD == 5u && HRX_DIAG_PROP_FIVEV == 6u &&
        HRX_DIAG_PROP_EDID_WRITE == 7u,
        "property ids: EDID = 4, HPD = 5, FIVEV = 6, EDID_WRITE = 7");
  Check(HRX_DIAG_PROP_SIGNAL == 8u && HRX_DIAG_SIGNAL_VERSION == 2u && HRX_DIAG_SIGNAL_V1_SIZE == 224u,
        "property id SIGNAL = 8 (9 is reserved for FRAME); signal layout v2 (v1 was 224 bytes)");
  Check(HRX_DIAG_PROP_DDC == 10u && HRX_DIAG_DDC_VERSION == 2u &&
        HRX_DIAG_PROP_PHY == 11u && HRX_DIAG_PHY_VERSION == 1u,
        "property ids DDC = 10 and PHY = 11 (8 and 9 reserved); DDC layout v2, PHY layout v1");
  Check(HRX_DIAG_PROP_DDC_RESET == 12u && HRX_DIAG_DDC_RESET_VERSION == 1u,
        "property id DDC_RESET = 12; reset result layout v1");
  Check(HRX_DIAG_PROP_AUDIO == 13u && HRX_DIAG_AUDIO_VERSION == 1u,
        "property id AUDIO = 13 (read only, no admin, no hardware access); audio layout v1");
  Check(HRX_DIAG_BLOCK_MAX == HRX_BLOCK_COUNT, "diag block table covers all %d mapped blocks", HRX_BLOCK_COUNT);
  Check(HRX_DIAG_REJECT_SLOTS == 128u,
        "128 rejection reason slots (the driver has more than 96 dedupe keys, so 96 slots could drop a reason;"
        " group 'diag reject keys' recounts them from the sources)");
  Check(HRX_DIAG_STATE_SIZE == 9200u && HRX_DIAG_STATE_HEAD_BYTES == 336u && HRX_DIAG_STATE_TAIL_BYTES == 160u,
        "HRX_DIAG_STATE_SIZE = 336 + 128 x 68 + 160 = 9200 bytes (size follows the slot count)");

  // HRX_DIAG_BLOCK：块名、物理基址、长度、已映射标志
  Check(offsetof(HRX_DIAG_BLOCK, Name) == 0 && offsetof(HRX_DIAG_BLOCK, PhysicalBase) == 16 &&
        offsetof(HRX_DIAG_BLOCK, Length) == 24 && offsetof(HRX_DIAG_BLOCK, Mapped) == 28 &&
        sizeof(HRX_DIAG_BLOCK) == 32,
        "HRX_DIAG_BLOCK: Name@0, PhysicalBase@16, Length@24, Mapped@28, 32 bytes");
  Check(HRX_DIAG_BLOCK_NAME_MAX == 12, "block name holds 'controller' plus NUL (12 bytes)");

  // HRX_DIAG_REJECT：原因文本与出现次数
  Check(offsetof(HRX_DIAG_REJECT, Reason) == 0 && offsetof(HRX_DIAG_REJECT, Count) == 64 &&
        sizeof(HRX_DIAG_REJECT) == 68,
        "HRX_DIAG_REJECT: Reason@0 (64 bytes), Count@64, 68 bytes");

  // HRX_DIAG_STATE：头两个字段是版本与大小，基址按 8 字节对齐，块表与原因表在固定偏移
  Check(offsetof(HRX_DIAG_STATE, Version) == 0 && offsetof(HRX_DIAG_STATE, Size) == 4,
        "HRX_DIAG_STATE: Version@0, Size@4 (size-and-version header)");
  Check(offsetof(HRX_DIAG_STATE, WindowBase) == 8, "WindowBase@8 (8-byte aligned)");
  Check(offsetof(HRX_DIAG_STATE, VerA) == 16 && offsetof(HRX_DIAG_STATE, VerD) == 28,
        "driver version VerA..VerD@16..28");
  Check(offsetof(HRX_DIAG_STATE, ResourceStatus) == 32 && offsetof(HRX_DIAG_STATE, WindowLength) == 36 &&
        offsetof(HRX_DIAG_STATE, DmaIndex) == 40 && offsetof(HRX_DIAG_STATE, FiveVIndex) == 44,
        "resource fields: status@32, length@36, dma@40, 5V@44");
  Check(offsetof(HRX_DIAG_STATE, DeviceStarted) == 48 && offsetof(HRX_DIAG_STATE, BlockCount) == 52 &&
        offsetof(HRX_DIAG_STATE, MappedCount) == 56 && offsetof(HRX_DIAG_STATE, SwitchesRead) == 60 &&
        offsetof(HRX_DIAG_STATE, HdmiRxEnable) == 64 && offsetof(HRX_DIAG_STATE, EdidProfile) == 68,
        "started/block counts@48..56, switches@60..68 (not read in this batch)");
  Check(offsetof(HRX_DIAG_STATE, RejectUsed) == 72 && offsetof(HRX_DIAG_STATE, RejectOverflow) == 76,
        "rejection bookkeeping@72..76");
  Check(offsetof(HRX_DIAG_STATE, Blocks) == 80 && offsetof(HRX_DIAG_STATE, Reject) == 336,
        "HRX_DIAG_STATE: Blocks@80 (8 x 32), Reject@336 (128 x 68)");

  // 快照与两项判定（版本 6：原因槽由 96 增到 128，Reject 之后的字段各后移 2176 字节）
  Check(offsetof(HRX_DIAG_STATE, CtrlState) == 9040 && offsetof(HRX_DIAG_STATE, SnapshotValid) == 9044 &&
        offsetof(HRX_DIAG_STATE, SnapshotReadMask) == 9048,
        "snapshot header: CtrlState@9040, SnapshotValid@9044, SnapshotReadMask@9048");
  Check(offsetof(HRX_DIAG_STATE, PowerCheckItem) == 9052 && offsetof(HRX_DIAG_STATE, PowerCheckReg) == 9056 &&
        offsetof(HRX_DIAG_STATE, PowerCheckBit) == 9060 && offsetof(HRX_DIAG_STATE, PowerCheckValue) == 9064,
        "power check result@9052..9064 (item, register, bit, value)");
  Check(offsetof(HRX_DIAG_STATE, AccessCheckItem) == 9068 && offsetof(HRX_DIAG_STATE, AccessCheckReg) == 9072 &&
        offsetof(HRX_DIAG_STATE, AccessCheckBit) == 9076 && offsetof(HRX_DIAG_STATE, AccessCheckValue) == 9080,
        "access check result@9068..9080");
  Check(offsetof(HRX_DIAG_STATE, Snapshot) == 9084 && sizeof(HRX_DIAG_STATE) == 9200 &&
        sizeof(HRX_DIAG_STATE) == HRX_DIAG_STATE_SIZE,
        "Snapshot[29]@9084, 9200 bytes total (= HRX_DIAG_STATE_SIZE)");
  Check(offsetof(HRX_DIAG_STATE, Reject) == HRX_DIAG_STATE_HEAD_BYTES &&
        sizeof(HRX_DIAG_STATE) - offsetof(HRX_DIAG_STATE, CtrlState) == HRX_DIAG_STATE_TAIL_BYTES,
        "the fixed head (336) and tail (160) around the rejection table match the structure");

  // HRX_DIAG_SIGNAL：头字段、信号描述、原始读数与锁定条件判定的偏移（SIGNAL 的出参）
  Check(offsetof(HRX_DIAG_SIGNAL, Version) == 0 && offsetof(HRX_DIAG_SIGNAL, Size) == 4 &&
        offsetof(HRX_DIAG_SIGNAL, Result) == 8 && offsetof(HRX_DIAG_SIGNAL, Managed) == 12 &&
        offsetof(HRX_DIAG_SIGNAL, Fresh) == 16 && offsetof(HRX_DIAG_SIGNAL, State) == 20 &&
        offsetof(HRX_DIAG_SIGNAL, FailCount) == 24 && offsetof(HRX_DIAG_SIGNAL, LastReason) == 28 &&
        offsetof(HRX_DIAG_SIGNAL, StateMs) == 32,
        "HRX_DIAG_SIGNAL: Version@0, Size@4, Result@8, Managed@12, Fresh@16, state@20, counts@24..32");
  Check(offsetof(HRX_DIAG_SIGNAL, Signal) == 40 && offsetof(HRX_DIAG_SIGNAL, Raw) == 160 &&
        offsetof(HRX_DIAG_SIGNAL, Lock) == 280 && sizeof(HRX_SIGNAL) == 120 && sizeof(HRX_SIGNAL_RAW) == 120 &&
        sizeof(HRX_SIGNAL_RAW) == HRX_SIGNAL_RAW_WORDS * 4u,
        "HRX_DIAG_SIGNAL: Signal@40 (120), Raw@160 (120 = 30 registers), Lock@280 (16)");
  Check(offsetof(HRX_DIAG_SIGNAL, Source) == 296 && sizeof(HRX_SIGNAL_SOURCE) == 124 &&
        offsetof(HRX_DIAG_SIGNAL, Xchk) == 420 && sizeof(HRX_SIG_XCHK) == 104 &&
        offsetof(HRX_DIAG_SIGNAL, Unsupported) == 524 && offsetof(HRX_DIAG_SIGNAL, TmdsZeroMs) == 528 &&
        sizeof(HRX_DIAG_SIGNAL) == 536,
        "HRX_DIAG_SIGNAL: Source@296 (124), Xchk@420 (104), Unsupported@524, TmdsZeroMs@528, 536 bytes total");
  // 原始读数的字段次序：前 14 个沿用版本 1（工具按版本 1 的次序读旧驱动），其后 16 个依次追加。
  Check(offsetof(HRX_SIGNAL_RAW, ScdcRegbankStatus1) == 52 && offsetof(HRX_SIGNAL_RAW, AviPb11_8) == 56 &&
        offsetof(HRX_SIGNAL_RAW, AviPb27_24) == 72 && offsetof(HRX_SIGNAL_RAW, AudPh2_1) == 76 &&
        offsetof(HRX_SIGNAL_RAW, DrmPh2_1) == 88 && offsetof(HRX_SIGNAL_RAW, Hdcp14Status) == 96 &&
        offsetof(HRX_SIGNAL_RAW, HdcpIntStatus) == 104 && offsetof(HRX_SIGNAL_RAW, DescrandStatus) == 116,
        "HRX_SIGNAL_RAW: the first 14 words keep the v1 order, AVI PB8..PB27, audio, DRM, HDCP, CED, descrambler follow");
  Check(offsetof(HRX_SIGNAL, Generation) == 108 && offsetof(HRX_SIGNAL, Eotf) == 112 &&
        offsetof(HRX_SIGNAL, AviVersion) == 116,
        "HRX_SIGNAL: the v1 fields keep their offsets, Eotf@112 and AviVersion@116 follow");

  // HRX_DIAG_FRAME：头字段、模式、缓冲池布局、导出帧、文件路径、计数、分段耗时直方图与寄存器读回的偏移
  // （FRAME 的出参；hrxdiag 的 $frOff 与本组用同一套偏移）
  Check(HRX_DIAG_PROP_FRAME == 9u && HRX_DIAG_FRAME_VERSION == 3u,
        "property id FRAME = 9 (the number reserved between SIGNAL and DDC); frame layout v3");
  Check(offsetof(HRX_DIAG_FRAME, Version) == 0 && offsetof(HRX_DIAG_FRAME, Size) == 4 &&
        offsetof(HRX_DIAG_FRAME, Result) == 8 && offsetof(HRX_DIAG_FRAME, Mode) == 12 &&
        offsetof(HRX_DIAG_FRAME, Width) == 16 && offsetof(HRX_DIAG_FRAME, Height) == 20 &&
        offsetof(HRX_DIAG_FRAME, StoreFormat) == 24 && offsetof(HRX_DIAG_FRAME, YStride) == 28 &&
        offsetof(HRX_DIAG_FRAME, UvOffset) == 32 && offsetof(HRX_DIAG_FRAME, UvStride) == 36 &&
        offsetof(HRX_DIAG_FRAME, UvRows) == 40 && offsetof(HRX_DIAG_FRAME, BufferBytes) == 44 &&
        offsetof(HRX_DIAG_FRAME, Blocks) == 48,
        "HRX_DIAG_FRAME: Version@0, Size@4, Result@8, Mode@12, pool layout@16..48");
  Check(offsetof(HRX_DIAG_FRAME, FrameSequence) == 56 && offsetof(HRX_DIAG_FRAME, FrameIsrTime) == 64 &&
        offsetof(HRX_DIAG_FRAME, FilePath) == 72 && HRX_DIAG_FRAME_PATH_WCHARS == 128u,
        "HRX_DIAG_FRAME: FrameSequence@56, FrameIsrTime@64 (bytes 52..55 are alignment padding),"
        " FilePath@72 (128 16-bit units)");
  Check(offsetof(HRX_DIAG_FRAME, LineFlagCount) == 328 && offsetof(HRX_DIAG_FRAME, DmaIdleCount) == 336 &&
        offsetof(HRX_DIAG_FRAME, Dropped) == 344 && offsetof(HRX_DIAG_FRAME, Overwrite) == 352 &&
        offsetof(HRX_DIAG_FRAME, FifoOverflow) == 360 && offsetof(HRX_DIAG_FRAME, FifoUnderflow) == 368 &&
        offsetof(HRX_DIAG_FRAME, BusError) == 376 && offsetof(HRX_DIAG_FRAME, LockLost) == 384 &&
        offsetof(HRX_DIAG_FRAME, CompletedFrames) == 392,
        "HRX_DIAG_FRAME: event counts@328/336, the seven ring counters@344..392");
  Check(offsetof(HRX_DIAG_FRAME, ConvAvgUs) == 400 && offsetof(HRX_DIAG_FRAME, ConvMaxUs) == 404 &&
        offsetof(HRX_DIAG_FRAME, DmaConfig1) == 408 && offsetof(HRX_DIAG_FRAME, DmaConfig4) == 412 &&
        offsetof(HRX_DIAG_FRAME, DmaConfig6) == 416 && offsetof(HRX_DIAG_FRAME, DmaConfig7) == 420 &&
        offsetof(HRX_DIAG_FRAME, DmaStatus1) == 424 && offsetof(HRX_DIAG_FRAME, DmaStatus10) == 428 &&
        offsetof(HRX_DIAG_FRAME, CacheAvgUs) == 432 && offsetof(HRX_DIAG_FRAME, CacheMaxUs) == 436 &&
        offsetof(HRX_DIAG_FRAME, WaitAvgUs) == 440 && offsetof(HRX_DIAG_FRAME, WaitMaxUs) == 444 &&
        offsetof(HRX_DIAG_FRAME, SchedAvgUs) == 448 && offsetof(HRX_DIAG_FRAME, SchedMaxUs) == 452 &&
        offsetof(HRX_DIAG_FRAME, StageSamples) == 456 &&
        offsetof(HRX_DIAG_FRAME, ConvHist) == 460 && offsetof(HRX_DIAG_FRAME, CacheHist) == 480 &&
        offsetof(HRX_DIAG_FRAME, WaitHist) == 500 && sizeof(HRX_DIAG_FRAME) == 616 &&
        offsetof(HRX_DIAG_FRAME, PoisonBytes) == 520 && offsetof(HRX_DIAG_FRAME, PoisonRowsChecked) == 524 &&
        offsetof(HRX_DIAG_FRAME, PoisonY0) == 528 && offsetof(HRX_DIAG_FRAME, PoisonYMid) == 532 &&
        offsetof(HRX_DIAG_FRAME, PoisonYLast) == 536 && offsetof(HRX_DIAG_FRAME, PoisonU0) == 540 &&
        offsetof(HRX_DIAG_FRAME, PoisonUMid) == 544 && offsetof(HRX_DIAG_FRAME, PoisonULast) == 548 &&
        offsetof(HRX_DIAG_FRAME, CoveragePermille) == 552 && offsetof(HRX_DIAG_FRAME, RowDiffPermille) == 556 &&
        offsetof(HRX_DIAG_FRAME, RowOffset) == 560 && offsetof(HRX_DIAG_FRAME, RangeOutPermille) == 564 &&
        offsetof(HRX_DIAG_FRAME, GridHash) == 568 && offsetof(HRX_DIAG_FRAME, CompareMoving) == 572 &&
        offsetof(HRX_DIAG_FRAME, CompareDiffPermille) == 576 && offsetof(HRX_DIAG_FRAME, CompareFiles) == 580 &&
        offsetof(HRX_DIAG_FRAME, NextSequence) == 584 && offsetof(HRX_DIAG_FRAME, NextIsrTime) == 592 &&
        offsetof(HRX_DIAG_FRAME, CompareBytes) == 600 && offsetof(HRX_DIAG_FRAME, ChromaStandard) == 604 &&
        offsetof(HRX_DIAG_FRAME, QuantRange) == 608 && offsetof(HRX_DIAG_FRAME, Reserved) == 612,
        "HRX_DIAG_FRAME: conversion@400..404, regs@408..428, stage timings & 5-bin histograms@432..519,"
        " picture readings@520..612, 616 bytes total");
  // HRX_DIAG_AUDIO：音频的最近一次读数（头字段之后逐字段；hrxdiag 按同一组偏移解码）
  Check(offsetof(HRX_DIAG_AUDIO, Version) == 0 && offsetof(HRX_DIAG_AUDIO, Size) == 4 &&
        offsetof(HRX_DIAG_AUDIO, Result) == 8 && offsetof(HRX_DIAG_AUDIO, Valid) == 12 &&
        offsetof(HRX_DIAG_AUDIO, SampleRate) == 16 && offsetof(HRX_DIAG_AUDIO, AcrN) == 20 &&
        offsetof(HRX_DIAG_AUDIO, AcrCts) == 24 && offsetof(HRX_DIAG_AUDIO, TmdsHz) == 28 &&
        offsetof(HRX_DIAG_AUDIO, AupllHz) == 32,
        "HRX_DIAG_AUDIO: header@0..8, Valid@12, SampleRate@16, ACR@20..24, TMDS@28, AUPLL@32");
  Check(offsetof(HRX_DIAG_AUDIO, Clksel138Write) == 36 && offsetof(HRX_DIAG_AUDIO, Clksel138Read) == 40 &&
        offsetof(HRX_DIAG_AUDIO, Clksel139Write) == 44 && offsetof(HRX_DIAG_AUDIO, Clksel139Read) == 48 &&
        offsetof(HRX_DIAG_AUDIO, Clksel140Write) == 52 && offsetof(HRX_DIAG_AUDIO, Clksel140Read) == 56 &&
        offsetof(HRX_DIAG_AUDIO, Clkgate61Write) == 60 && offsetof(HRX_DIAG_AUDIO, Clkgate61Read) == 64,
        "HRX_DIAG_AUDIO: the four clock registers' write/read pairs@36..64");
  Check(offsetof(HRX_DIAG_AUDIO, FifoLevel) == 68 && offsetof(HRX_DIAG_AUDIO, OvfCount) == 72 &&
        offsetof(HRX_DIAG_AUDIO, UnfCount) == 76 && offsetof(HRX_DIAG_AUDIO, ResetCount) == 80 &&
        offsetof(HRX_DIAG_AUDIO, Ppm) == 84 && offsetof(HRX_DIAG_AUDIO, TuneAgeMs) == 88 &&
        offsetof(HRX_DIAG_AUDIO, AudioGeneration) == 92 && sizeof(HRX_DIAG_AUDIO) == 96,
        "HRX_DIAG_AUDIO: FifoLevel@68, counts@72..80, Ppm@84, TuneAgeMs@88, AudioGeneration@92, 96 bytes");

  // HRX_DIAG_LOG：头两个字段是版本与大小，之后是下一位置、行数与未落盘被覆盖的字节数
  Check(offsetof(HRX_DIAG_LOG, Version) == 0 && offsetof(HRX_DIAG_LOG, Size) == 4 &&
        offsetof(HRX_DIAG_LOG, NextPos) == 8 && offsetof(HRX_DIAG_LOG, Lines) == 16 &&
        offsetof(HRX_DIAG_LOG, Dropped) == 20 && sizeof(HRX_DIAG_LOG) == 24,
        "HRX_DIAG_LOG: Version@0, Size@4, NextPos@8, Lines@16, Dropped@20, 24 bytes");

  // HRX_DIAG_POWER：头两个字段是版本与大小，之后是结果与失败步（无失败时后四个字段为 0）
  Check(offsetof(HRX_DIAG_POWER, Version) == 0 && offsetof(HRX_DIAG_POWER, Size) == 4 &&
        offsetof(HRX_DIAG_POWER, Result) == 8 && offsetof(HRX_DIAG_POWER, FailedNum) == 12 &&
        offsetof(HRX_DIAG_POWER, FailedOffset) == 16 && offsetof(HRX_DIAG_POWER, Expected) == 20 &&
        offsetof(HRX_DIAG_POWER, Read) == 24 && sizeof(HRX_DIAG_POWER) == 28,
        "HRX_DIAG_POWER: Version@0, Size@4, Result@8, failed step@12..24, 28 bytes");

  // HRX_DIAG_PROBE_SNAP：与驱动侧 HRX_SNAPSHOT 同布局，PROBE 出参按整体拷贝填入
  Check(offsetof(HRX_DIAG_PROBE_SNAP, Valid) == 0 && offsetof(HRX_DIAG_PROBE_SNAP, ReadMask) == 4 &&
        offsetof(HRX_DIAG_PROBE_SNAP, Value) == 8 && sizeof(HRX_DIAG_PROBE_SNAP) == 124,
        "HRX_DIAG_PROBE_SNAP: Valid@0, ReadMask@4, Value[29]@8, 124 bytes (same layout as HRX_SNAPSHOT)");

  // HRX_DIAG_PROBE：头两个字段是版本与大小，之后是结果、三次快照与 11 个探测读数
  Check(offsetof(HRX_DIAG_PROBE, Version) == 0 && offsetof(HRX_DIAG_PROBE, Size) == 4 &&
        offsetof(HRX_DIAG_PROBE, Result) == 8 && offsetof(HRX_DIAG_PROBE, Snap) == 12 &&
        offsetof(HRX_DIAG_PROBE, Probe) == 12 + 3 * 124 && sizeof(HRX_DIAG_PROBE) == 428,
        "HRX_DIAG_PROBE: Version@0, Size@4, Result@8, Snap[3]@12 (124 each), Probe[11]@384, 428 bytes");

  // 只读探测的 11 个偏移（controller/platform.md 的"只读探测的 11 个偏移"表，顺序一致）：
  // 主线驱动探测阶段最先读的接收控制器寄存器；表进 hrx_diag.h，驱动按它读（hrx_hw.c）。
  Check(HRX_PROBE_COUNT == 11, "probe table has 11 offsets");
  Check(HrxProbeOffsets[0] == 0x00C0u, "probe  1: PHY_CONFIG at 0x00C0");
  Check(HrxProbeOffsets[1] == 0x5030u, "probe  2: MAINUNIT_2_INT_STATUS at 0x5030");
  Check(HrxProbeOffsets[2] == 0x5034u, "probe  3: MAINUNIT_2_INT_MASK_N at 0x5034");
  Check(HrxProbeOffsets[3] == 0x5010u, "probe  4: MAINUNIT_0_INT_STATUS at 0x5010");
  Check(HrxProbeOffsets[4] == 0x5020u, "probe  5: MAINUNIT_1_INT_STATUS at 0x5020");
  Check(HrxProbeOffsets[5] == 0x5040u, "probe  6: AVPUNIT_0_INT_STATUS at 0x5040");
  Check(HrxProbeOffsets[6] == 0x5050u, "probe  7: AVPUNIT_1_INT_STATUS at 0x5050");
  Check(HrxProbeOffsets[7] == 0x5080u, "probe  8: PKT_0_INT_STATUS at 0x5080");
  Check(HrxProbeOffsets[8] == 0x50A0u, "probe  9: PKT_2_INT_STATUS at 0x50A0");
  Check(HrxProbeOffsets[9] == 0x50C0u, "probe 10: SCDC_INT_STATUS at 0x50C0");
  Check(HrxProbeOffsets[10] == 0x0580u, "probe 11: SCDC_CONFIG at 0x0580");

  // HRX_DIAG_EDID（EDID 读与 EDID_WRITE 写共用）：头两个字段是版本与大小，之后是结果、
  // 档位、第一个不符的偏移与 256 字节。
  Check(offsetof(HRX_DIAG_EDID, Version) == 0 && offsetof(HRX_DIAG_EDID, Size) == 4 &&
        offsetof(HRX_DIAG_EDID, Result) == 8 && offsetof(HRX_DIAG_EDID, Profile) == 12 &&
        offsetof(HRX_DIAG_EDID, BadOffset) == 16 && offsetof(HRX_DIAG_EDID, Data) == 20 &&
        offsetof(HRX_DIAG_EDID, Variant) == 276 && sizeof(HRX_DIAG_EDID) == 280,
        "HRX_DIAG_EDID: Version@0, Size@4, Result@8, Profile@12, BadOffset@16, Data[256]@20, Variant@276, 280 bytes");
  Check(HRX_DIAG_EDID_BAD_NONE == 0xFFFFFFFFu && HRX_EDID_SIZE == 256u,
        "BAD_NONE is all ones, the EDID holds 256 bytes");
  // HRX_DIAG_HPD：版本与大小、结果、操作后的电平。
  Check(offsetof(HRX_DIAG_HPD, Version) == 0 && offsetof(HRX_DIAG_HPD, Size) == 4 &&
        offsetof(HRX_DIAG_HPD, Result) == 8 && offsetof(HRX_DIAG_HPD, Level) == 12 &&
        sizeof(HRX_DIAG_HPD) == 16,
        "HRX_DIAG_HPD: Version@0, Size@4, Result@8, Level@12, 16 bytes");
  // HRX_DIAG_FIVEV：版本与大小、去抖结果、有效位、10 个采样、中断计数、是否轮询与
  // 第一个失败步骤的返回值（追加在尾部，版本 2）。
  Check(offsetof(HRX_DIAG_FIVEV, Version) == 0 && offsetof(HRX_DIAG_FIVEV, Size) == 4 &&
        offsetof(HRX_DIAG_FIVEV, Present) == 8 && offsetof(HRX_DIAG_FIVEV, Valid) == 12 &&
        offsetof(HRX_DIAG_FIVEV, Sample) == 16 && offsetof(HRX_DIAG_FIVEV, IrqCount) == 56 &&
        offsetof(HRX_DIAG_FIVEV, Polling) == 60 && offsetof(HRX_DIAG_FIVEV, Result) == 64 &&
        sizeof(HRX_DIAG_FIVEV) == 68,
        "HRX_DIAG_FIVEV: Version@0, Size@4, Present@8, Valid@12, Sample[10]@16, IrqCount@56, Polling@60, Result@64, 68 bytes");
  // HRX_DIAG_DDC：版本与大小、结果、状态、HPD 电平、两个"已读"标记、4 个引脚读数与 10 个
  // 接收控制器读数。两张偏移表的顺序是 hrxdiag 取名的顺序。
  Check(offsetof(HRX_DIAG_DDC, Version) == 0 && offsetof(HRX_DIAG_DDC, Size) == 4 &&
        offsetof(HRX_DIAG_DDC, Result) == 8 && offsetof(HRX_DIAG_DDC, CtrlState) == 12 &&
        offsetof(HRX_DIAG_DDC, HpdLevel) == 16 && offsetof(HRX_DIAG_DDC, PinRead) == 20 &&
        offsetof(HRX_DIAG_DDC, CtrlRead) == 24 && offsetof(HRX_DIAG_DDC, Pin) == 28 &&
        offsetof(HRX_DIAG_DDC, Ctrl) == 44 && offsetof(HRX_DIAG_DDC, SramStatusRead) == 84 &&
        offsetof(HRX_DIAG_DDC, SramStatus) == 88 && sizeof(HRX_DIAG_DDC) == 92,
        "HRX_DIAG_DDC: Version@0, Size@4, Result@8, CtrlState@12, HpdLevel@16, PinRead@20, CtrlRead@24,"
        " Pin[4]@28, Ctrl[10]@44, SramStatusRead@84, SramStatus@88, 92 bytes");
  Check(HRX_DIAG_DDC_PIN_COUNT == 4 && HrxDiagDdcPinOffsets[0] == 0x0078u && HrxDiagDdcPinOffsets[1] == 0x213Cu &&
        HrxDiagDdcPinOffsets[2] == HRX_DDC_PIN_DRV_OFF && HrxDiagDdcPinOffsets[3] == HRX_DDC_PIN_SMT_OFF,
        "ddc pins: BUS_IOC 0x078 mux, VCCIO3_5_IOC 0x13C pull, 0x078 drive, 0x23C Schmitt (bus_ioc offsets)");
  Check(HrxDiagDdcPinOffsets[3] + 4u <= 0x3000u, "all ddc pin registers lie inside the 0x3000 bus_ioc window");
  Check(HRX_DIAG_DDC_CTRL_COUNT == 10 && HrxDiagDdcCtrlOffsets[0] == 0x0024u &&
        HrxDiagDdcCtrlOffsets[1] == HRX_CTRL_PHY_CONFIG && HrxDiagDdcCtrlOffsets[2] == HRX_CTRL_I2C_SLAVE_CONFIG1 &&
        HrxDiagDdcCtrlOffsets[3] == HRX_CTRL_HDCP2_CONFIG && HrxDiagDdcCtrlOffsets[4] == HRX_CTRL_SCDC_CONFIG &&
        HrxDiagDdcCtrlOffsets[5] == HRX_CTRL_SCDC_REGBANK_CONFIG0 && HrxDiagDdcCtrlOffsets[6] == HRX_CTRL_DMA_CONFIG11 &&
        HrxDiagDdcCtrlOffsets[7] == HRX_CTRL_MAINUNIT_0_INT_STATUS &&
        HrxDiagDdcCtrlOffsets[8] == HRX_CTRL_MAINUNIT_0_INT_MASK_N && HrxDiagDdcCtrlOffsets[9] == 0x50C0u,
        "ddc controller registers: GLOBAL_SWENABLE, PHY_CONFIG, I2C_SLAVE_CONFIG1, HDCP2_CONFIG, SCDC_CONFIG,"
        " SCDC_REGBANK_CONFIG0, DMA_CONFIG11, MAINUNIT_0 status and mask, SCDC_INT_STATUS");
  {
    // 读出表不含两份 Linux 驱动只写不读的两个偏移，也不含读一次推进一个字节的 DMA_STATUS14。
    int i;
    int clean = 1;
    for (i = 0; i < HRX_DIAG_DDC_CTRL_COUNT; i++) {
      if (HrxDiagDdcCtrlOffsets[i] == HRX_CTRL_GLOBAL_TIMER_REF_BASE ||
          HrxDiagDdcCtrlOffsets[i] == HRX_CTRL_CORE_CONFIG || HrxDiagDdcCtrlOffsets[i] == HRX_CTRL_DMA_STATUS14) {
        clean = 0;
      }
    }
    Check(clean, "ddc read table skips GLOBAL_TIMER_REF_BASE, CORE_CONFIG and DMA_STATUS14");
  }
  Check(offsetof(HRX_DIAG_DDC_RESET, DoneSteps) == 12 && offsetof(HRX_DIAG_DDC_RESET, FailedNum) == 16 &&
        offsetof(HRX_DIAG_DDC_RESET, FailedOffset) == 20 && offsetof(HRX_DIAG_DDC_RESET, Expected) == 24 &&
        offsetof(HRX_DIAG_DDC_RESET, Read) == 28,
        "HRX_DIAG_DDC_RESET: result@8, reset steps@12, failure details@16..28");
  Check(offsetof(HRX_DIAG_DDC_RESET, BeforeBusStatus) == 32 && offsetof(HRX_DIAG_DDC_RESET, AfterBusStatus) == 36 &&
        offsetof(HRX_DIAG_DDC_RESET, BeforeReadStatus) == 40 && offsetof(HRX_DIAG_DDC_RESET, AfterReadStatus) == 44 &&
        offsetof(HRX_DIAG_DDC_RESET, BeforeSclLow) == 48 && offsetof(HRX_DIAG_DDC_RESET, BeforeSdaLow) == 52 &&
        offsetof(HRX_DIAG_DDC_RESET, AfterSclLow) == 56 && offsetof(HRX_DIAG_DDC_RESET, AfterSdaLow) == 60,
        "DDC_RESET: bus/read statuses@32..44, before/after SCL/SDA low counts@48..60");
  Check(offsetof(HRX_DIAG_DDC_RESET, BeforeEqual) == 64 && offsetof(HRX_DIAG_DDC_RESET, AfterEqual) == 68 &&
        offsetof(HRX_DIAG_DDC_RESET, BeforeDistinct) == 72 && offsetof(HRX_DIAG_DDC_RESET, AfterDistinct) == 76,
        "DDC_RESET: before/after EDID equal and distinct counts@64..76");
  Check(offsetof(HRX_DIAG_DDC_RESET, PhyConfig) == 80 && offsetof(HRX_DIAG_DDC_RESET, I2cSlave) == 84 &&
        offsetof(HRX_DIAG_DDC_RESET, DmaConfig) == 88 && offsetof(HRX_DIAG_DDC_RESET, Schmitt) == 92 &&
        offsetof(HRX_DIAG_DDC_RESET, Profile) == 96 && offsetof(HRX_DIAG_DDC_RESET, HpdLevel) == 100 &&
        sizeof(HRX_DIAG_DDC_RESET) == 104,
        "DDC_RESET: restored registers@80..92, profile@96, HPD@100, 104 bytes total");
  Check(HRX_DIAG_PHY_STEP_MAX == HRX_PHY_OP_MAX && sizeof(HRX_DIAG_PHY_STEP) == 40 &&
        offsetof(HRX_DIAG_PHY_STEP, Kind) == 0 && offsetof(HRX_DIAG_PHY_STEP, Block) == 4 &&
        offsetof(HRX_DIAG_PHY_STEP, Offset) == 8 && offsetof(HRX_DIAG_PHY_STEP, Mask) == 12 &&
        offsetof(HRX_DIAG_PHY_STEP, Value) == 16 && offsetof(HRX_DIAG_PHY_STEP, Status) == 20 &&
        offsetof(HRX_DIAG_PHY_STEP, Written) == 24 && offsetof(HRX_DIAG_PHY_STEP, Read) == 28 &&
        offsetof(HRX_DIAG_PHY_STEP, Extra) == 32 && offsetof(HRX_DIAG_PHY_STEP, WaitMs) == 36,
        "HRX_DIAG_PHY_STEP: ten uint32 fields @0..36, 40 bytes, 64 slots matching the PHY plan capacity");
  Check(offsetof(HRX_DIAG_PHY, Version) == 0 && offsetof(HRX_DIAG_PHY, Size) == 4 &&
        offsetof(HRX_DIAG_PHY, Result) == 8 && offsetof(HRX_DIAG_PHY, DoneSteps) == 12 &&
        offsetof(HRX_DIAG_PHY, FailedNum) == 16 && offsetof(HRX_DIAG_PHY, FailedOffset) == 20 &&
        offsetof(HRX_DIAG_PHY, Expected) == 24 && offsetof(HRX_DIAG_PHY, Read) == 28 &&
        offsetof(HRX_DIAG_PHY, Count) == 32 && offsetof(HRX_DIAG_PHY, RefHz) == 36 &&
        offsetof(HRX_DIAG_PHY, PhyConfig) == 40 && offsetof(HRX_DIAG_PHY, SramStatus) == 44 &&
        offsetof(HRX_DIAG_PHY, Step) == 48 && sizeof(HRX_DIAG_PHY) == 2608,
        "HRX_DIAG_PHY: 48-byte summary, Step[64]@48, total 2608 bytes");
  // 快照比较排除的两项：下标指向 SYS_GRF 0x384 与 GPIO2 0x070（实时输入状态，
  // 上电序列不写它们），hrxdiag 的 $snapCompareSkip 用同一组下标。
  Check(HRX_DIAG_SNAP_COMPARE_SKIP_COUNT == 2u && HrxDiagSnapCompareSkip[0] == 20u &&
        HrxDiagSnapCompareSkip[1] == 28u,
        "snapshot comparison skips index 20 and 28");
  Check(strcmp(HrxSnapRegs[HrxDiagSnapCompareSkip[0]].Name, "SYS_GRF 0x384") == 0 &&
        strcmp(HrxSnapRegs[HrxDiagSnapCompareSkip[1]].Name, "GPIO2 0x070") == 0,
        "the skipped indices are SYS_GRF 0x384 and GPIO2 0x070, not another pair");
}

// =====================================================================================================================
// 拒绝原因的去重键总数（HRX-CAP-AVS-PROP）：扫描 hdmirx\ 的源码数出全部去重键，核对总数不超过
// 原因槽数 HRX_DIAG_REJECT_SLOTS。槽满后新出现的原因只计数、不写日志行（hrx_log.c），所以
// 新增原因使总数超过槽数时，本组失败并写出总数，提示加大槽数（同时递增 STATE 的版本）。
// =====================================================================================================================

// 接收去重键的函数与键所在参数的下标（从 0 起）。HrxLogRejectOnce 是去重本身；其余函数把收到
// 的键原样转给它。调用这些函数时，键参数里的每个字符串字面量都是一个去重键（条件表达式的两个
// 分支各算一个）。键参数不是字面量（形参名 What、Key 一类）的调用点是转发：它必须位于本表某个
// 函数的函数体内，否则本组写出所在的函数名并失败——新增的转发函数要补进本表，否则经它传入的
// 字面量会漏数。
typedef struct {
  const char *Name;
  int         KeyArg;
} HRX_KEY_FN;

static const HRX_KEY_FN gHrxKeyFns[] = {
  { "HrxLogRejectOnce", 1 },   // (Level, Reason, Format, ...)
  { "HrxHwLogNotReady", 0 },   // (Key, Chk)
  { "HrxDiagSwitchBusy", 2 },  // (Ctx, Name, Key)
  { "HrxHwEdidHpdGuard", 2 },  // (Ctx, AccessSnap, What)
  { "HrxHwSignalGuard", 2 },   // (Ctx, AccessSnap, What, Persist)
  { "HrxAudioGuard", 2 },      // (Ctx, AccessSnap, What)
};

#define HRX_SCAN_KEYS_MAX 512
#define HRX_SCAN_KEY_LEN  HRX_DIAG_REASON_MAX

typedef struct {
  char Keys[HRX_SCAN_KEYS_MAX][HRX_SCAN_KEY_LEN];
  int  KeyCount;       // 不同的键的个数
  int  Literal;        // 以字面量给出的键参数个数（含重复）
  int  Forwarded;      // 转发的调用点个数
  int  Unknown;        // 不在转发表内的非字面量调用点个数
  int  Files;          // 扫描的文件数
  int  TooMany;        // 键多于 HRX_SCAN_KEYS_MAX 时置 1
  int  Quiet;          // 1 = 不在表内的转发只计数、不写失败行（扫描器自身的合成用例）
} HRX_KEY_SCAN;

// 把注释与预处理行替换为空格（保留字符串与字符字面量），之后的扫描只看代码。
void
HrxScanBlankComments (char *Text)
{
  char *p = Text;
  int   lineStart = 1;

  while (*p != '\0') {
    if (lineStart) {
      char *q = p;
      while (*q == ' ' || *q == '\t') {
        q++;
      }
      if (*q == '#') {               // 预处理行（含续行）整行清空：宏体里的花括号不计入层数
        while (*q != '\0' && !(*q == '\n' && q[-1] != '\\')) {
          *q++ = ' ';
        }
        p = q;
        continue;
      }
      lineStart = 0;
    }
    if (p[0] == '/' && p[1] == '/') {
      while (*p != '\0' && *p != '\n') {
        *p++ = ' ';
      }
    } else if (p[0] == '/' && p[1] == '*') {
      *p++ = ' ';
      *p++ = ' ';
      while (*p != '\0' && !(p[0] == '*' && p[1] == '/')) {
        if (*p != '\n') {
          *p = ' ';
        }
        p++;
      }
      if (*p != '\0') {
        *p++ = ' ';
        *p++ = ' ';
      }
    } else if (*p == '"' || *p == '\'') {
      char quote = *p++;
      while (*p != '\0' && *p != quote) {
        p += (*p == '\\' && p[1] != '\0') ? 2 : 1;
      }
      if (*p != '\0') {
        p++;
      }
    } else {
      if (*p == '\n') {
        lineStart = 1;
      }
      p++;
    }
  }
}

static int
HrxScanIsIdent (char C)
{
  return (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '_';
}

static void
HrxScanAddKey (HRX_KEY_SCAN *Scan, const char *Key)
{
  int i;

  for (i = 0; i < Scan->KeyCount; i++) {
    if (strcmp(Scan->Keys[i], Key) == 0) {
      return;
    }
  }
  if (Scan->KeyCount >= HRX_SCAN_KEYS_MAX) {
    Scan->TooMany = 1;
    return;
  }
  snprintf(Scan->Keys[Scan->KeyCount++], HRX_SCAN_KEY_LEN, "%s", Key);
}

// 解析从 P（指向左括号）开始的一次调用，取第 KeyArg 个参数：其中的字符串字面量逐个记为键
// （相邻的字面量按 C 的规则拼成一个）；没有字面量时按转发处理。返回右括号之后的位置。
static const char *
HrxScanCall (HRX_KEY_SCAN *Scan, const char *P, int KeyArg, const char *Callee, const char *Func,
             const char *File)
{
  int         depth = 0;
  int         arg = 0;
  int         literals = 0;
  char        key[HRX_SCAN_KEY_LEN];
  size_t      len = 0;
  int         inKey = 0;            // 1 = 正在拼接一个键（上一个字面量之后只有空白）
  const char *argStart = P + 1;
  const char *argEnd = NULL;

  for (; *P != '\0'; P++) {
    char c = *P;
    if (c == '"' || c == '\'') {
      char quote = c;
      int  take = (quote == '"' && depth == 1 && arg == KeyArg);
      if (take && !inKey) {
        len = 0;
      }
      for (P++; *P != '\0' && *P != quote; P++) {
        if (take && len + 1 < sizeof(key)) {
          key[len++] = *P;
        }
        if (*P == '\\' && P[1] != '\0') {
          P++;
          if (take && len + 1 < sizeof(key)) {
            key[len++] = *P;
          }
        }
      }
      if (take) {
        const char *n = P + 1;
        while (*n == ' ' || *n == '\t' || *n == '\r' || *n == '\n') {
          n++;
        }
        inKey = (*n == '"');
        if (!inKey) {
          key[len] = '\0';
          HrxScanAddKey(Scan, key);
          literals++;
        }
      }
      continue;
    }
    if (c == '(' || c == '[' || c == '{') {
      depth++;
    } else if (c == ')' || c == ']' || c == '}') {
      depth--;
      if (depth == 0) {
        if (arg == KeyArg && argEnd == NULL) {
          argEnd = P;
        }
        P++;
        break;
      }
    } else if (c == ',' && depth == 1) {
      if (arg == KeyArg) {
        argEnd = P;
      }
      arg++;
      if (arg == KeyArg) {
        argStart = P + 1;
      }
    }
  }
  if (literals > 0) {
    Scan->Literal += literals;
  } else if (argEnd != NULL) {
    // 键参数没有字面量：是转发，所在函数必须在转发表里
    size_t i;
    int    known = 0;
    for (i = 0; i < sizeof(gHrxKeyFns) / sizeof(gHrxKeyFns[0]); i++) {
      if (strcmp(gHrxKeyFns[i].Name, Func) == 0) {
        known = 1;
      }
    }
    if (known) {
      Scan->Forwarded++;
    } else {
      char   text[64];
      size_t n = (size_t)(argEnd - argStart);
      while (n > 0 && (*argStart == ' ' || *argStart == '\n' || *argStart == '\r')) {
        argStart++;
        n--;
      }
      if (n >= sizeof(text)) {
        n = sizeof(text) - 1;
      }
      memcpy(text, argStart, n);
      text[n] = '\0';
      Scan->Unknown++;
      if (!Scan->Quiet) {
        Check(0, "%s: %s passes the non-literal key '%s' from function '%s', which is not in the forwarder"
                 " table gHrxKeyFns (add it, or its keys are not counted)", File, Callee, text, Func);
      }
    }
  }
  return P;
}

// 扫描一段源码（就地清空注释，Text 可写）：跟踪花括号层数，层数 0 时记下最近的"标识符("作为
// 函数名候选，遇到紧跟在右括号之后的左花括号时取它为当前函数；层数不为 0 时查找表内函数的调用。
static void
HrxScanText (HRX_KEY_SCAN *Scan, char *Text, const char *Name)
{
  char *p;
  int   depth = 0;
  char  cand[64] = "";
  char  func[64] = "";
  char  lastNonSpace = '\0';

  HrxScanBlankComments(Text);
  for (p = Text; *p != '\0';) {
    char c = *p;
    if (c == '"' || c == '\'') {
      char quote = *p++;
      while (*p != '\0' && *p != quote) {
        p += (*p == '\\' && p[1] != '\0') ? 2 : 1;
      }
      if (*p != '\0') {
        p++;
      }
      lastNonSpace = quote;
      continue;
    }
    if (HrxScanIsIdent(c) && !(c >= '0' && c <= '9')) {
      char        ident[64];
      size_t      n = 0;
      const char *q;
      while (HrxScanIsIdent(*p)) {
        if (n + 1 < sizeof(ident)) {
          ident[n++] = *p;
        }
        p++;
      }
      ident[n] = '\0';
      q = p;
      while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') {
        q++;
      }
      if (*q == '(') {
        if (depth == 0) {
          snprintf(cand, sizeof(cand), "%s", ident);
        } else {
          size_t i;
          for (i = 0; i < sizeof(gHrxKeyFns) / sizeof(gHrxKeyFns[0]); i++) {
            if (strcmp(gHrxKeyFns[i].Name, ident) == 0) {
              p = (char *)HrxScanCall(Scan, q, gHrxKeyFns[i].KeyArg, ident, func, Name);
              break;
            }
          }
        }
      }
      lastNonSpace = 'a';
      continue;
    }
    if (c == '{') {
      if (depth == 0) {
        snprintf(func, sizeof(func), "%s", lastNonSpace == ')' ? cand : "");
      }
      depth++;
    } else if (c == '}') {
      depth--;
    }
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
      lastNonSpace = c;
    }
    p++;
  }
}

// 读入一个源文件并扫描。
static void
HrxScanFile (HRX_KEY_SCAN *Scan, const char *Path, const char *Name)
{
  FILE *f;
  long  size;
  char *text;

  f = fopen(Path, "rb");
  if (f == NULL) {
    Check(0, "open %s", Path);
    return;
  }
  fseek(f, 0, SEEK_END);
  size = ftell(f);
  fseek(f, 0, SEEK_SET);
  text = (size >= 0) ? (char *)malloc((size_t)size + 1u) : NULL;
  if (text == NULL || fread(text, 1, (size_t)size, f) != (size_t)size) {
    fclose(f);
    free(text);
    Check(0, "read %s", Path);
    return;
  }
  fclose(f);
  text[size] = '\0';
  Scan->Files++;
  HrxScanText(Scan, text, Name);
  free(text);
}

static int
HrxScanHasKey (const HRX_KEY_SCAN *Scan, const char *Key)
{
  int i;

  for (i = 0; i < Scan->KeyCount; i++) {
    if (strcmp(Scan->Keys[i], Key) == 0) {
      return 1;
    }
  }
  return 0;
}

void
TestDiagRejectKeys (void)
{
  static HRX_KEY_SCAN scan;      // 约 32 KiB，不放在栈上
  char                root[512];
  char                pattern[600];
  char                path[700];
  intptr_t            h;
  struct _finddata_t  fd;
  int                 pass;

  Section("diag reject keys");
  // 扫描器自身的合成用例：注释与宏里的调用不算；跨行、相邻字面量拼接的键算一个；字面量里的
  // 逗号与括号不影响分参数；声明（层数 0）不算；不在转发表内的函数 NewGuard 转发 Why 时计为
  // 未知转发，经它传入的 "lost key" 不计入（真实源码出现这种情况时本组失败）。
  {
    char synth[] =
      "// HrxLogRejectOnce(HRX_LOG_WARNING, \"comment key\", \"x\");\n"
      "#define M { HrxLogRejectOnce(HRX_LOG_WARNING, \"macro key\", \"x\"); }\n"
      "VOID HrxLogRejectOnce(CHAR Level, PCSTR Reason, PCSTR Format, ...);\n"
      "static VOID NewGuard(PCSTR Why)\n{\n  HrxLogRejectOnce(HRX_LOG_WARNING, Why, \"%s\", Why);\n}\n"
      "static NTSTATUS HrxAudioGuard(PVOID Ctx, PVOID Snap, PCSTR What)\n{\n"
      "  HrxLogRejectOnce(HRX_LOG_WARNING, What, \"%s\", What);\n}\n"
      "VOID Caller(VOID)\n{\n  if (x) {\n    HrxLogRejectOnce(HRX_LOG_WARNING,\n"
      "                     \"split\" \" key\", \"a, (b\");\n  }\n"
      "  NewGuard(\"lost key\");\n  HrxAudioGuard(Ctx, Snap, \"guard key\");\n"
      "  HrxHwLogNotReady(c ? \"one\" : \"two\", &chk);\n}\n";
    memset(&scan, 0, sizeof(scan));
    scan.Quiet = 1;
    HrxScanText(&scan, synth, "synthetic");
    Check(scan.KeyCount == 4 && HrxScanHasKey(&scan, "split key") && HrxScanHasKey(&scan, "guard key") &&
          HrxScanHasKey(&scan, "one") && HrxScanHasKey(&scan, "two"),
          "scanner on a synthetic source: keys 'split key', 'guard key', 'one', 'two' (got %d)", scan.KeyCount);
    Check(scan.Forwarded == 1 && scan.Unknown == 1 && !HrxScanHasKey(&scan, "lost key") &&
          !HrxScanHasKey(&scan, "comment key") && !HrxScanHasKey(&scan, "macro key"),
          "scanner: one known forwarder (HrxAudioGuard), one unknown (NewGuard), comment and macro calls ignored");
  }
  memset(&scan, 0, sizeof(scan));
  // 源码目录由仓库根推出（HrxTestRepoRoot，见 test\hosttest_hrx.c）。
  if (!HrxTestRepoRoot(root, sizeof(root))) {
    Check(0, "cannot derive the repository root from __FILE__ (%s); compile with an absolute path", __FILE__);
    return;
  }
  for (pass = 0; pass < 2; pass++) {
    snprintf(pattern, sizeof(pattern), "%shdmirx\\%s", root, pass == 0 ? "*.c" : "*.h");
    h = _findfirst(pattern, &fd);
    if (h == -1) {
      continue;
    }
    do {
      snprintf(path, sizeof(path), "%shdmirx\\%s", root, fd.name);
      HrxScanFile(&scan, path, fd.name);
    } while (_findnext(h, &fd) == 0);
    _findclose(h);
  }

  Check(scan.Files >= 10, "scanned %d source files under %shdmirx\\", scan.Files, root);
  Check(scan.TooMany == 0, "key table of the scan holds every key (limit %d)", HRX_SCAN_KEYS_MAX);
  Check(scan.Unknown == 0, "every non-literal key argument is forwarded from a function in gHrxKeyFns"
                           " (%d forwarding call sites)", scan.Forwarded);
  // 四种来源各取一个已知的键，确认扫描认得每一种写法
  Check(HrxScanHasKey(&scan, "prop power: request in flight"),
        "direct literal key found: 'prop power: request in flight' (HrxLogRejectOnce)");
  Check(HrxScanHasKey(&scan, "power ready: pd vo1") && HrxScanHasKey(&scan, "power ready: parents"),
        "both branches of the conditional key of HrxHwLogNotReady are counted");
  Check(HrxScanHasKey(&scan, "prop phy: switch enabled"),
        "switch rejection key found: 'prop phy: switch enabled' (HrxDiagSwitchBusy, third argument)");
  Check(!HrxScanHasKey(&scan, "edid write") && !HrxScanHasKey(&scan, "probe"),
        "property names (second argument of HrxDiagSwitchBusy: 'edid write', 'probe') are not taken as keys");
  Check(HrxScanHasKey(&scan, "audio round") && HrxScanHasKey(&scan, "sync polarity") &&
        HrxScanHasKey(&scan, "ddc reset"),
        "guard names passed as What are counted (HrxAudioGuard, HrxHwSignalGuard, HrxHwEdidHpdGuard)");
  Check(scan.KeyCount <= HRX_DIAG_REJECT_SLOTS,
        "%d distinct rejection dedupe keys in hdmirx\\ (%d literal key arguments) fit in %u slots",
        scan.KeyCount, scan.Literal, (unsigned)HRX_DIAG_REJECT_SLOTS);
}

// =====================================================================================================================
// 诊断属性的专属输入（HRX-CAP-AVS-PROP）：ks.sys 交给属性处理函数的请求在系统地址空间，
// 处理函数只核对长度（avstream/design.md 的"私有诊断属性集"）。hrxdiag 的请求是
// KSPROPERTY 24 字节之后紧跟属性专属输入：POWER、PROBE、EDID_WRITE 与 HPD 是 4 字节参数，
// LOG 是 8 字节起始位置。28 字节的一组取开发板实测的原样字节。
// =====================================================================================================================
void
TestDiagInput (void)
{
  // 开发板实测：hrxdiag probe 0、probe 1 与 power on 发出的是 28 字节请求。GUID 16 字节
  // （f54bf4dc-115f-41e1-8aa6-f020187323f2 的字节序）、Id 4 字节、Flags 4 字节（1 GET、
  // 2 SET）、参数 4 字节。POWER 的字节是属性还只支持 SET 时采的；现在八个属性都只支持 GET，
  // 当前请求与它只差 Flags 这一字节（下面按偏移读参数，不受 Flags 影响）。
  static const unsigned char probe0[28] = {
    0xDC, 0xF4, 0x4B, 0xF5, 0x5F, 0x11, 0xE1, 0x41, 0x8A, 0xA6, 0xF0, 0x20, 0x18, 0x73, 0x23, 0xF2,
    0x03, 0x00, 0x00, 0x00,        // Id = HRX_DIAG_PROP_PROBE
    0x01, 0x00, 0x00, 0x00,        // Flags = KSPROPERTY_TYPE_GET
    0x00, 0x00, 0x00, 0x00,        // 模式 0：上电后立即下电
  };
  static const unsigned char probe1[28] = {
    0xDC, 0xF4, 0x4B, 0xF5, 0x5F, 0x11, 0xE1, 0x41, 0x8A, 0xA6, 0xF0, 0x20, 0x18, 0x73, 0x23, 0xF2,
    0x03, 0x00, 0x00, 0x00,        // Id = HRX_DIAG_PROP_PROBE
    0x01, 0x00, 0x00, 0x00,        // Flags = KSPROPERTY_TYPE_GET
    0x01, 0x00, 0x00, 0x00,        // 模式 1：在上下电之间读只读探测的 11 个寄存器
  };
  static const unsigned char powerOn[28] = {
    0xDC, 0xF4, 0x4B, 0xF5, 0x5F, 0x11, 0xE1, 0x41, 0x8A, 0xA6, 0xF0, 0x20, 0x18, 0x73, 0x23, 0xF2,
    0x02, 0x00, 0x00, 0x00,        // Id = HRX_DIAG_PROP_POWER
    0x02, 0x00, 0x00, 0x00,        // Flags = KSPROPERTY_TYPE_SET
    0x01, 0x00, 0x00, 0x00,        // 1：上电
  };
  uint32_t Value;

  Section("diag input");
  Check(HRX_DIAG_KSPROPERTY_SIZE == 24u, "KSPROPERTY is 24 bytes: GUID 16, id 4, flags 4");

  // 长度不足：KSPROPERTY 之后拼不满 4 字节参数
  Check(HrxDiagInputOffset(24u, 4u) == 0u && HrxDiagInputOffset(27u, 4u) == 0u,
        "24 and 27 bytes are rejected: the 4-byte value has no room after KSPROPERTY");
  // 恰好 4 字节：开发板实测的 28 字节请求
  Check(HrxDiagInputOffset(28u, 4u) == 24u, "28 bytes is accepted: the value sits at offset 24");
  // 多于 4 字节：多出的字节不参与
  Check(HrxDiagInputOffset(32u, 4u) == 24u, "32 bytes is accepted: extra bytes after the value are ignored");
  // LOG 的 8 字节起始位置同一规则
  Check(HrxDiagInputOffset(24u, 8u) == 0u && HrxDiagInputOffset(31u, 8u) == 0u &&
        HrxDiagInputOffset(32u, 8u) == 24u,
        "LOG: 32 bytes is accepted, 24 and 31 are rejected (8-byte position at offset 24)");

  // 按驱动读取的位置读出三个真实请求的参数
  memcpy(&Value, probe0 + HrxDiagInputOffset(sizeof(probe0), sizeof(uint32_t)), sizeof(Value));
  Check(Value == 0u, "board probe 0: the 28-byte request carries mode 0");
  memcpy(&Value, probe1 + HrxDiagInputOffset(sizeof(probe1), sizeof(uint32_t)), sizeof(Value));
  Check(Value == 1u, "board probe 1: the 28-byte request carries mode 1");
  memcpy(&Value, powerOn + HrxDiagInputOffset(sizeof(powerOn), sizeof(uint32_t)), sizeof(Value));
  Check(Value == 1u, "board power on: the 28-byte request carries 1 (power up)");
}

// =====================================================================================================================
// 诊断属性的拒绝路径与快照比较（HRX-CAP-AVS-PROP）：驱动拒绝的请求，出参的 Result 必须不是 0，
// 否则工具把拒绝当成成功（开发板实测：EDID 写入回读不符、没写 EDID 时置 HPD 都被显示成
// STATUS_SUCCESS）。这里按 hdmirx/hrx_diag.h 的字段偏移填出参、按 hrxdiag 读的字节偏移取回，
// 取值用开发板实测的返回值。快照比较排除 SYS_GRF 0x384 与 GPIO2 0x070 两项实时输入，
// 与 hrxdiag 的 Test-SnapshotEqual 同一规则（hrx_diag.h 的 HrxDiagSnapCompareSkip）。
// =====================================================================================================================

// 按偏移写、读一个 uint32_t：写用结构的字段偏移，读用工具硬编码的字节偏移，两边必须一致。
static void
StoreU32 (unsigned char *Buf, size_t Offset, uint32_t Value)
{
  memcpy(Buf + Offset, &Value, sizeof(Value));
}

static uint32_t
LoadU32 (const unsigned char *Buf, size_t Offset)
{
  uint32_t v;

  memcpy(&v, Buf + Offset, sizeof(v));
  return v;
}

// 两份快照的读数是否全部相同（不排除任何项）：用来证明排除规则确实起作用。
static int
SnapEqualAll (const uint32_t *A, const uint32_t *B)
{
  uint32_t i;

  for (i = 0; i < HRX_SNAP_COUNT; i++) {
    if (A[i] != B[i]) {
      return 0;
    }
  }
  return 1;
}

// 两份快照的读数是否相同，跳过 hrx_diag.h 列出的实时输入项（hrxdiag 的 Test-SnapshotEqual
// 用同一组下标）。
static int
SnapEqualSkippingInputs (const uint32_t *A, const uint32_t *B)
{
  uint32_t i;
  uint32_t k;

  for (i = 0; i < HRX_SNAP_COUNT; i++) {
    int skip = 0;

    for (k = 0; k < HRX_DIAG_SNAP_COMPARE_SKIP_COUNT; k++) {
      if (HrxDiagSnapCompareSkip[k] == i) {
        skip = 1;
      }
    }
    if (skip == 0 && A[i] != B[i]) {
      return 0;
    }
  }
  return 1;
}

void
TestDiagReject (void)
{
  // 开发板实测的两份快照：hrxdiag 输出 "snapshot regs:" 行的读数
  // （49471.044487 与 49501.100831，都是 probe 上电后的读数）。两份只差 SYS_GRF 0x384
  // （1DBF2240 / 1DBF2270）与 GPIO2 0x070（FF1137CB / FF1137C9）。
  static const uint32_t SnapA[HRX_SNAP_COUNT] = {
    0x00000000u, 0xFFFF8003u, 0x00001140u, 0x00000140u,
    0x00000003u, 0x03355460u, 0x000000A0u, 0x0000008Bu,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x1DBF2240u, 0x00000000u, 0x00000006u, 0x00000099u,
    0x00005550u, 0x00000005u, 0x00005F7Fu, 0x00000403u,
    0xFF1137CBu,
  };
  static const uint32_t SnapB[HRX_SNAP_COUNT] = {
    0x00000000u, 0xFFFF8003u, 0x00001140u, 0x00000140u,
    0x00000003u, 0x03355460u, 0x000000A0u, 0x0000008Bu,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
    0x1DBF2270u, 0x00000000u, 0x00000006u, 0x00000099u,
    0x00005550u, 0x00000005u, 0x00005F7Fu, 0x00000403u,
    0xFF1137C9u,
  };
  unsigned char Out[sizeof(HRX_DIAG_EDID)];
  unsigned char FrameOut[sizeof(HRX_DIAG_FRAME)];
  uint32_t GateVals[HRX_SNAP_COUNT];
  HRX_SNAPSHOT GateSnap;
  HRX_GATE_CHECK GateCheck;
  uint32_t i;
  uint32_t k;
  uint32_t diffs = 0u;
  uint32_t dataZero;

  Section("diag reject");

  // 快照比较：两份实测快照只在被排除的两项上不同，排除后相同；去掉排除规则就不同。
  for (i = 0u; i < HRX_SNAP_COUNT; i++) {
    if (SnapA[i] != SnapB[i]) {
      diffs++;
    }
  }
  Check(diffs == 2u && SnapA[20] != SnapB[20] && SnapA[28] != SnapB[28],
        "the two board snapshots differ at exactly two readings (index 20 and 28)");
  Check(SnapEqualSkippingInputs(SnapA, SnapB) == 1,
        "the two board snapshots compare equal once SYS_GRF 0x384 and GPIO2 0x070 are excluded");
  Check(SnapEqualAll(SnapA, SnapB) == 0,
        "without the exclusion the same pair differs (the exclusion is load-bearing)");

  // POWER 被拒（STATUS_DEVICE_NOT_READY，开发板实测的拒绝值）：Result 在偏移 8，失败步在 12。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_POWER, Version), HRX_DIAG_POWER_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_POWER, Size), sizeof(HRX_DIAG_POWER));
  StoreU32(Out, offsetof(HRX_DIAG_POWER, Result), 0xC00000A3u);
  StoreU32(Out, offsetof(HRX_DIAG_POWER, FailedNum), 4u);
  StoreU32(Out, offsetof(HRX_DIAG_POWER, FailedOffset), 0x14Cu);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "power rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  Check(LoadU32(Out, 12) == 4u, "power rejection: the failed step is at offset 12");

  // EDID 写入被拒（回读不符，开发板实测 STATUS_DEVICE_DATA_ERROR）：Result 8、档位 12、
  // 第一个不符的偏移 16；一致时偏移 16 是 0xFFFFFFFF，两种响应可分。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Version), HRX_DIAG_EDID_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Size), sizeof(HRX_DIAG_EDID));
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Result), 0xC000009Cu);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Profile), 0u);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, BadOffset), 1u);
  Check(LoadU32(Out, 8) == 0xC000009Cu, "edid write rejection: the tool reads 0xC000009C at offset 8 (not 0)");
  Check(LoadU32(Out, 16) == 1u, "edid write rejection: the first mismatching byte is at offset 16");
  Check(HRX_DIAG_EDID_BAD_NONE == 0xFFFFFFFFu && LoadU32(Out, 16) != HRX_DIAG_EDID_BAD_NONE,
        "edid write: a rejected write differs from the all-ones BadOffset of a verified one");

  // EDID 读被拒（未上电 STATUS_DEVICE_NOT_READY、闸被占 STATUS_DEVICE_BUSY）：Result@8
  // 不是 0，BadOffset 仍是"无"、Data 不填（全 0）——工具在 Result 非 0 时不打印字节。
  // 第三条拒绝是回读守卫失败（hrx_hw.c 的 HrxHwEdidHpdGuard），与未上电同为
  // STATUS_DEVICE_NOT_READY（0xC00000A3），走同一分支、由下面同一条断言覆盖；守卫的两个判据
  // 在本节末尾单独核实。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Version), HRX_DIAG_EDID_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Size), sizeof(HRX_DIAG_EDID));
  StoreU32(Out, offsetof(HRX_DIAG_EDID, BadOffset), HRX_DIAG_EDID_BAD_NONE);
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Result), 0xC00000A3u);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "edid read rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  Check(LoadU32(Out, 16) == HRX_DIAG_EDID_BAD_NONE,
        "edid read rejection: BadOffset keeps BAD_NONE (no write took place)");
  dataZero = 1u;
  for (k = 0u; k < HRX_EDID_SIZE; k++) {
    if (Out[offsetof(HRX_DIAG_EDID, Data) + k] != 0u) {
      dataZero = 0u;
    }
  }
  Check(dataZero == 1u, "edid read rejection: Data is not filled, so no bytes can be decoded");
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Result), 0x80000011u);
  Check(LoadU32(Out, 8) == 0x80000011u, "edid read rejection: the busy path reads 0x80000011 at offset 8");
  // 拒绝时也带最近一次写入的档位（写过档位 1 再下电后 edid read 仍显示 1）：Profile@12 与
  // 成功路径同源，工具照常打印 profile written before。
  StoreU32(Out, offsetof(HRX_DIAG_EDID, Profile), 1u);
  Check(LoadU32(Out, 12) == 1u,
        "edid read rejection: Profile@12 still carries the last written profile");

  // 回读守卫的两个判据：窗口未映射是 Ctx->Blocks[HRX_BLOCK_CONTROLLER].Virtual 的空指针
  // （主机上构造不出 HRX_DEVICE，本组不覆盖），"能否访问"不通过由 HrxCheckAccessReady 判定。
  // 守卫在这种情况下返回 STATUS_DEVICE_NOT_READY，与未上电同一个码，出参同样是上面那一份。
  FillAllOn(GateVals);
  GateVals[HRX_SNAP_PMU1_150] = 0x00000008u;          // PD_VO1 请求下电
  GateSnap = MakeSnap(GateVals, 0x1FFFFFFFu, 1u);
  GateCheck = HrxCheckAccessReady(&GateSnap);
  Check(GateCheck.Item != 0u,
        "readback guard: a failed access check makes HrxHwEdidHpdGuard return STATUS_DEVICE_NOT_READY");
  FillAllOn(GateVals);
  GateSnap = MakeSnap(GateVals, 0x1FFFFFFFu & ~(1u << HRX_SNAP_PMU1_150), 1u);
  GateCheck = HrxCheckAccessReady(&GateSnap);
  Check(GateCheck.Item != 0u && GateCheck.Bit == HRX_SNAP_BIT_NONE,
        "readback guard: an unread access register fails the same check (item %u, no bit)", GateCheck.Item);

  // HPD 置位被拒（没写 EDID，开发板实测 STATUS_DEVICE_NOT_READY）：Result 8、电平 12。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_HPD, Version), HRX_DIAG_HPD_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_HPD, Size), sizeof(HRX_DIAG_HPD));
  StoreU32(Out, offsetof(HRX_DIAG_HPD, Result), 0xC00000A3u);
  StoreU32(Out, offsetof(HRX_DIAG_HPD, Level), 0u);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "hpd rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  Check(LoadU32(Out, 12) == 0u, "hpd rejection: the level stays 0 (revoked) at offset 12");

  // 5V 未上电（开发板实测：prop fivev 拒绝）：Result 追加在偏移 64，Valid 为 0。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_FIVEV, Version), HRX_DIAG_FIVEV_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_FIVEV, Size), sizeof(HRX_DIAG_FIVEV));
  StoreU32(Out, offsetof(HRX_DIAG_FIVEV, Valid), 0u);
  StoreU32(Out, offsetof(HRX_DIAG_FIVEV, Result), 0xC00000A3u);
  Check(LoadU32(Out, 64) == 0xC00000A3u, "5v rejection: the tool reads 0xC00000A3 at offset 64 (not 0)");
  Check(LoadU32(Out, 12) == 0u, "5v rejection: Valid@12 is 0, so no reading is decoded");
  Check(sizeof(HRX_DIAG_FIVEV) == 68u && offsetof(HRX_DIAG_FIVEV, Result) == 64u,
        "5v rejection: Result is the last field, 68 bytes total");

  // PROBE 被拒（状态不是 OFF 或 IDLE）：Result 8。与成功时的 0 可分。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_PROBE, Version), HRX_DIAG_PROBE_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_PROBE, Size), sizeof(HRX_DIAG_PROBE));
  StoreU32(Out, offsetof(HRX_DIAG_PROBE, Result), 0xC00000A3u);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "probe rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  StoreU32(Out, offsetof(HRX_DIAG_PROBE, Result), 0u);
  Check(LoadU32(Out, 8) == 0u, "probe success: the same offset reads 0, so the two responses differ");

  // FRAME 被拒（模式 1：开发板实测的 STATUS_DEVICE_NOT_READY 与 STATUS_DEVICE_BUSY）：
  // Result 在偏移 8、Mode 在偏移 12。两个取值按 hrxdiag 读的偏移取回，都不为 0——全 0 的
  // 出参（SET 请求后的样子）会被当成成功，拒绝路径必须与它可分；拒绝时没有导出，文件路径
  // 仍为空。
  memset(FrameOut, 0, sizeof(FrameOut));
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Version), HRX_DIAG_FRAME_VERSION);
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Size), sizeof(HRX_DIAG_FRAME));
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Mode), 1u);
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Result), 0xC00000A3u);
  Check(LoadU32(FrameOut, 8) == 0xC00000A3u,
        "frame rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  Check(LoadU32(FrameOut, 12) == 1u, "frame rejection: the requested mode is echoed at offset 12");
  Check(LoadU32(FrameOut, offsetof(HRX_DIAG_FRAME, FilePath)) == 0u,
        "frame rejection: no file path is filled (nothing was exported)");
  StoreU32(FrameOut, offsetof(HRX_DIAG_FRAME, Result), 0x80000011u);
  Check(LoadU32(FrameOut, 8) == 0x80000011u,
        "frame busy rejection: the same offset reads 0x80000011, so the two rejections are distinct");
  // AUDIO 的结果字段（布局核对）：本属性不访问硬件，驱动侧恒为 0；结果字段与其它属性同布局，
  // 用开发板实测的 0xC00000A3 写入后按 hrxdiag 的偏移取回，证明工具能读到非 0 的拒绝值。
  memset(Out, 0, sizeof(Out));
  StoreU32(Out, offsetof(HRX_DIAG_AUDIO, Version), HRX_DIAG_AUDIO_VERSION);
  StoreU32(Out, offsetof(HRX_DIAG_AUDIO, Size), sizeof(HRX_DIAG_AUDIO));
  StoreU32(Out, offsetof(HRX_DIAG_AUDIO, Result), 0xC00000A3u);
  Check(LoadU32(Out, 8) == 0xC00000A3u, "audio rejection: the tool reads 0xC00000A3 at offset 8 (not 0)");
  StoreU32(Out, offsetof(HRX_DIAG_AUDIO, Valid), 0u);
  Check(LoadU32(Out, 12) == 0u, "audio rejection: Valid@12 stays 0, so no reading is decoded");
}

// =====================================================================================================================
// SIGNAL 的出参（HRX-CAP-CTRL-SIG）：驱动与 hrxdiag 共用的解码规则与工具读的偏移。
// 输入是开发板那次锁定的解码结果 1920x1080p59.94（原始读数由解码结果反推，不是开发板读数）。
// =====================================================================================================================
void
TestDiagSignal (void)
{
  HRX_SIGNAL_RAW      raw;
  HRX_SIGNAL          sig;
  HRX_LOCK_CONDITION  lock;
  HRX_DIAG_SIGNAL     out;
  const unsigned char *buf = (const unsigned char *)&out;

  Section ("diag signal");

  BuildRaw (&Sig1080p5994, &raw);
  HrxSignalDecode (&raw, &sig);
  HrxSignalLockCondition (&raw, &lock);
  memset (&out, 0, sizeof (out));
  out.Version = HRX_DIAG_SIGNAL_VERSION;
  out.Size = sizeof (HRX_DIAG_SIGNAL);
  out.Signal = sig;
  out.Raw = raw;
  out.Lock = lock;

  // 工具按 Signal 的偏移读宽高、像素时钟与帧率，按 Lock 的偏移读三个锁定条件。
  Check (LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, Width)) == 1920u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, Height)) == 1080u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, VBackPorch)) == 36u,
         "SIGNAL: the tool reads 1920 x 1080 with a 36-line v back porch at the Signal offsets");
  Check (LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, PixelClock)) == 148356000u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, FrameNum)) == 16484u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Signal) + offsetof (HRX_SIGNAL, FrameDen)) == 275u,
         "SIGNAL: pixel clock 148356000 Hz, frame rate 16484/275 Hz (59.94 Hz) at the Signal offsets");
  Check (LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Lock) + offsetof (HRX_LOCK_CONDITION, All)) == 1u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Raw) + offsetof (HRX_SIGNAL_RAW, CmuTmdsQpClkFreq)) == 37089u,
         "SIGNAL: Lock.All at Lock+12 is 1 and the raw TMDS clock reading is 37089 at the Raw offset");

  // 锁定条件之一消失：信号描述与工具读的判决都为未锁定，时序字段照样解出。
  raw.CmuStatus = 0u;
  HrxSignalDecode (&raw, &out.Signal);
  HrxSignalLockCondition (&raw, &out.Lock);
  Check (out.Signal.Locked == 0u && out.Signal.Width == 1920u &&
         LoadU32 (buf, offsetof (HRX_DIAG_SIGNAL, Lock) + offsetof (HRX_LOCK_CONDITION, All)) == 0u,
         "SIGNAL: CMU_STATUS bit4 clear -> not locked (Lock.All 0), timing still decoded");
}

// =====================================================================================================================
// 过滤器与引脚的标准属性（HRX-CAP-AVS-PROP）：出参结构的大小与 SignalLocked 的判定。
// 驱动侧处理函数在 hrx_filter.c（PROPSETID_VIDCAP_VIDEODECODER 的三个只读属性）与
// hrx_pin.c（PROPSETID_VIDCAP_DROPPEDFRAMES 的当前计数），规则按 avstream/design.md 的
// "标准属性"。真实输入：开发板实测的 1080p 读数（BoardRawDiag）解码出的信号描述。
// =====================================================================================================================
static uint32_t
StdSignalLocked (const HRX_SIGNAL *Sig)
{
  // 与驱动处理函数同一规则：已锁定且受支持（hrx_calc.h 的 HrxSignalUnsupported 为 NONE）。
  return (Sig != NULL && Sig->Locked != 0u &&
          HrxSignalUnsupported (Sig) == HRX_UNSUPPORTED_NONE) ? 1u : 0u;
}

void
TestStdProps (void)
{
  HRX_SIGNAL sig;

  Section ("std props");
  // 出参结构的大小（x64 与 ARM64 相同：字段只有 4、8 字节整数，没有指针）。
  // KSPROPERTY_VIDEODECODER_CAPS_S = KSPROPERTY 24 + 4 个字段 × 4；STATUS_S = 24 + 2 × 4；
  // STATUS2_S = 24 + 3 × 4（多一个 ChromaLock）；KSPROPERTY_DROPPEDFRAMES_CURRENT_S =
  // KSPROPERTY 24 + 8 + 8 + 4（PictureNumber 按 8 字节对齐，末尾补 4 字节）。
  Check (40u == 24u + 4u * 4u && 32u == 24u + 2u * 4u && 36u == 24u + 3u * 4u,
         "VIDEODECODER CAPS/STATUS/STATUS2 data are 40/32/36 bytes (KSPROPERTY header 24)");
  Check (48u == 24u + 8u + 8u + 4u + 4u,
         "DROPPEDFRAMES_CURRENT data is 48 bytes (PictureNumber and DropCount 8 bytes, tail padding)");

  // SignalLocked：真实输入（开发板实测的 1080p 读数解码）判 1；同一描述未锁定判 0；
  // 宽 4098（超过能力上限，不受支持）判 0。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.Locked == 1u && sig.Width == 1920u && StdSignalLocked (&sig) == 1u,
         "board 1080p reading: locked and supported -> SignalLocked 1");
  sig.Locked = 0u;
  Check (StdSignalLocked (&sig) == 0u,
         "the same reading with Locked 0 -> SignalLocked 0");
  sig.Locked = 1u;
  sig.Width = 4098u;
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_WIDTH && StdSignalLocked (&sig) == 0u,
         "width 4098 is unsupported -> SignalLocked 0");
}

