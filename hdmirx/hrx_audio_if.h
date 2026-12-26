// hrx_audio_if.h：采集驱动与输入音频驱动的驱动间接口（HRX-CAP-AUD-IF）——回调对象名、
// 消息布局与消息核对。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 两个工程共用本头：采集驱动 hdmirx（经 hrx.h 包含）与输入音频驱动 hdmirxaud（以相对路径
// ..\hdmirx\hrx_audio_if.h 包含），主机单测的共用头 test/hrx/hosttest_hrx.h 也直接包含它，布局由
// test/hrx/test_audio.c 的 audio msg 与 test/hrx/test_diag.c 的 ready layout 两节锁定。
// 本头不包含任何头文件：字段用 unsigned int（与 uint32_t 同型的 32 位无符号；WDK 的 km/crt
// 没有 stdint.h，本头不引入定宽整数的准备，两个工程在各自的内核头之后包含都能编译）。
// 创建对象、登记、广播与收尾在 hdmirx/hrx_audio.c；接口的约定见
// [HRX-CAP-AUD-IF] 的"驱动间接口"。

#pragma once

// 回调对象名。两方都按它 ExCreateCallback(Create = TRUE, AllowMultipleCallbacks = TRUE) 再
// 登记自己的回调，因此加载先后不影响接口。
#define HRX_AUDIO_CALLBACK_NAME     L"\\Callback\\RkHdmiRxAudio"

// 消息版本与类型。以后的版本只在末尾追加字段：先比 Size 与 Version，再读其余字段。
#define HRX_AUDIO_MSG_VERSION       1u
#define HRX_AUDIO_MSG_TYPE_STATUS   1u    // 采集驱动发出：当前音频状态
#define HRX_AUDIO_MSG_TYPE_QUERY    2u    // 输入音频驱动发出：请求采集驱动广播当前状态
#define HRX_AUDIO_MSG_BYTES         28u   // 七个 32 位字段
#define HRX_AUDIO_MSG_CHANNELS      2u    // 声道数：EDID 只声明 2 声道 LPCM

typedef struct {
    unsigned int Size;        // 本结构的字节数，先比它再读其它字段
    unsigned int Version;     // HRX_AUDIO_MSG_VERSION
    unsigned int Type;        // HRX_AUDIO_MSG_TYPE_STATUS 或 HRX_AUDIO_MSG_TYPE_QUERY
    unsigned int Generation;  // 采集驱动的音频状态代号，每次有效性或采样率变化加 1
    unsigned int Valid;       // 1 = 接收控制器正在输出音频
    unsigned int SampleRate;  // 32000、44100 或 48000；Valid 为 0 时为 0
    unsigned int Channels;    // 声道数，2
} HRX_AUDIO_MSG, *PHRX_AUDIO_MSG;

// 输入样本的电平报告（输入音频驱动发出，采集驱动收下写进就绪结论）。头三个字段与 HRX_AUDIO_MSG
// 相同，先按 HrxAudioMsgCheck 核对，Type 为 3 时再按 HrxAudioLevelCheck 核对长度。两处样本分开计：
// I2S7 的 DMA 环里是接收控制器经 I2S 送来的原始样本，包缓冲里是交给 ACX 的样本；静音时据两者
// 判断哪一侧为零（[HRX-CAP-AUD] 的"输入电平"）。样本按 16 位有符号、每声道每帧一个计。
#define HRX_AUDIO_MSG_TYPE_LEVEL    3u
#define HRX_AUDIO_LEVEL_BYTES       48u   // 十二个 32 位字段
#define HRX_AUDIO_LEVEL_SRC_STREAM  1u    // 统计取自录音流（样本同时交给了 ACX）
#define HRX_AUDIO_LEVEL_SRC_PROBE   2u    // 统计取自输入音频驱动的短时接收自检（没有录音流，不交给 ACX）

typedef struct {
    unsigned int Size;        // HRX_AUDIO_LEVEL_BYTES
    unsigned int Version;     // HRX_AUDIO_MSG_VERSION
    unsigned int Type;        // HRX_AUDIO_MSG_TYPE_LEVEL
    unsigned int Generation;  // 统计时输入音频驱动收到的最新状态代号（STATUS 的 Generation）
    unsigned int SampleRate;  // 统计时的采样率（Hz）
    unsigned int Source;      // HRX_AUDIO_LEVEL_SRC_*
    unsigned int Samples;     // 统计的样本数
    unsigned int RingNonzero; // I2S7 的 DMA 环里不为 0 的样本数
    unsigned int RingPeak;    // 其中绝对值最大的一个（0～32768）
    unsigned int AcxNonzero;  // 交给 ACX 的包缓冲里不为 0 的样本数；自检时为 0
    unsigned int AcxPeak;     // 同上的绝对值最大值；自检时为 0
    unsigned int Ms;          // 统计覆盖的毫秒数
} HRX_AUDIO_LEVEL_MSG, *PHRX_AUDIO_LEVEL_MSG;

// 电平报告的长度核对：HrxAudioMsgCheck 通过、Type 为 HRX_AUDIO_MSG_TYPE_LEVEL 之后调用。
// 回 0 = 通过；1 = Size 小于 HRX_AUDIO_LEVEL_BYTES。
static __inline unsigned int
HrxAudioLevelCheck (const HRX_AUDIO_LEVEL_MSG *Msg)
{
  return (Msg != NULL && Msg->Size >= HRX_AUDIO_LEVEL_BYTES) ? 0u : 1u;
}

// 消息核对（两个驱动共用）：先比 Size 与 Version，再由调用方读 Type。
// 回 0 = 通过；1 = Size 小于本版本的消息长度（旧版本的消息按它的 Size 判短）；
// 2 = Version 不是 1。Result 不为 0 时消息保持原样，调用方按 Result 写拒绝日志
// （消息指针与字段取值在调用方手里）。
static __inline unsigned int
HrxAudioMsgCheck (const HRX_AUDIO_MSG *Msg)
{
  if (Msg == NULL) {
    return 1u;
  }
  if (Msg->Size < HRX_AUDIO_MSG_BYTES) {
    return 1u;
  }
  if (Msg->Version != HRX_AUDIO_MSG_VERSION) {
    return 2u;
  }
  return 0u;
}
