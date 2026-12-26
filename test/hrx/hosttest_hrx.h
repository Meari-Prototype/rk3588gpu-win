// hosttest_hrx.h：主机自测 hosttest_hrx 各源文件共用的声明。
//   test/hosttest_hrx.c 是主文件：检查骨架（Check、Section 与分节小计）、几组共用的输入与夹具、HrxTestRepoRoot
//   与 main，main 按固定顺序调用各节入口，输出的节序与逐条 ok/FAIL 由它决定。各组的用例分在 test/hrx/test_*.c，
//   每份单独编译，只改一份时 test/run-hrx.ps1 只重编这一份再链接。
//   本头文件只放跨源文件用到的东西：原文件的包含块、两个以上源文件共用的类型（SignalInput）、共用辅助函数与
//   数据的声明（定义在注明的源文件里）、各节入口的原型。只在一个源文件里用到的保持 static，留在那个文件里。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#ifndef HOSTTEST_HRX_H
#define HOSTTEST_HRX_H

#include <io.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "hrx_calc.h"
#include "hrx_conv.h"
#include "hrx_diag.h"
#include "hrx_edid.h"
#include "hrx_audio_if.h"
#include "../../hdmirxaud/aud_calc.h"
#include "dispout_edid.h"

// 一次输入的构造：把有效宽高、同步宽、前沿与后沿、TMDS 时钟、色彩格式与位深、AVI 信息帧的
// 三个字段换算成寄存器读数。
typedef struct {
    uint32_t Width;        // 有效宽
    uint32_t Height;       // 有效高（隔行时是帧高，寄存器里是场高）
    uint32_t Interlaced;   // 1 = 隔行
    uint32_t HSync;        // 行同步宽
    uint32_t VSync;        // 场同步宽
    uint32_t HFront;       // 行前沿
    uint32_t VFront;       // 场前沿
    uint32_t HBack;        // 行后沿
    uint32_t VBack;        // 场后沿
    uint32_t TmdsFreq;     // CMU_TMDSQPCLK_FREQ，单位 4 kHz
    uint32_t DepthCode;    // DMA_STATUS11[6:3]
    uint32_t Format;       // DMA_STATUS11[2:0]
    uint32_t Dvi;          // 1 = DVI 模式
    uint32_t AviValid;     // 1 = 收到了 AVI 信息帧（版本与长度都对）
    uint32_t RgbRange;     // AVI 数据字节 2 的 [3:2]
    uint32_t YRange;       // AVI 数据字节 4 的 [7:6]
    uint32_t Vic;          // AVI 数据字节 3 的 [6:0]
} SignalInput;

// ---- 定义在 test/hosttest_hrx.c：检查骨架、仓库根、共用的输入与夹具 ----------------------------------------------
void Check (int Ok, const char *Fmt, ...);
void Section (const char *Name);
int HrxTestRepoRoot (char *Root, size_t Bytes);
HRX_SNAPSHOT MakeSnap (const uint32_t *Vals, uint32_t Mask, uint32_t Valid);
void FillAllOn (uint32_t *V);
void BuildRaw (const SignalInput *In, HRX_SIGNAL_RAW *Raw);
uint32_t PollRun (uint32_t Since, uint32_t StepMs, uint32_t LimitMs, uint32_t DoneAtMs, uint32_t *ExitMs);
void MakeSignal (HRX_SIGNAL *Sig, uint32_t Locked, uint32_t Width, uint32_t Height, uint32_t Interlaced,
                 uint32_t ColorFormat, uint32_t BitDepth);
extern const SignalInput    Sig1080p5994;
extern const HRX_SIGNAL_RAW BoardRawDiag;
extern const HRX_SIGNAL_RAW BoardRawThread;
extern const HRX_SIGNAL_RAW BoardRaw720a;
extern const HRX_SIGNAL_RAW BoardRaw720b;

// ---- 定义在 test/hrx/test_diag.c --------------------------------------------------------------------------------
void HrxScanBlankComments (char *Text);    // test_audio.c 的 audio cleanup 也用

// ---- 各节入口：按 main 的调用次序，注释是所在的 test/hrx/ 下的文件 ------------------------------------------------
// test_res.c
void TestConstants (void);
void TestSwitches (void);
void TestSwitchEnable (void);
void TestElapsedMs (void);
// test_signal.c
void TestReadyVerdict (void);
// test_fdma.c
void TestFrameJudge (void);
// test_pin.c
void TestPinRate (void);
// test_diag.c
void TestReadyLayout (void);
// test_res.c
void TestRealCrs (void);
void TestFailures (void);
void TestFiveVPolling (void);
void TestIgnored (void);
void TestBlockTable (void);
void TestSnapshotTable (void);
void TestDecodeArmbian (void);
void TestDecodeWindows (void);
void TestPowerGate (void);
void TestAccessGate (void);
// test_power.c
void TestPowerOnPlan (void);
void TestPowerOffPlan (void);
void TestDdcResetPlan (void);
void TestPowerRun (void);
void TestPhyPlan (void);
void TestHpdDdcSchedule (void);
// test_diag.c
void TestDiagLayout (void);
void TestDiagRejectKeys (void);
void TestDiagInput (void);
void TestDiagReject (void);
// test_power.c
void TestFiveVDebounce (void);
void TestFiveVPin (void);
// test_edid.c
void TestEdidSequence (void);
void TestEdidCompare (void);
void TestHpdUpdateBits (void);
void TestPowerProvided (void);
void TestDdcPins (void);
void TestDdcLines (void);
void TestEdid (void);
// test_signal.c
void TestSignalLock (void);
void TestSignalTiming (void);
void TestSignalColor (void);
void TestSignalTimingValid (void);
void TestSignalUnsupported (void);
void TestSignalSource (void);
void TestSignalCrossCheck (void);
// test_sigstate.c
void TestSignalState (void);
void TestSignalWait (void);
void TestSignalLocked (void);
void TestSignalThread (void);
void TestSignalExit (void);
void TestTeardown (void);
void TestTeardownWaits (void);
void TestSignalCompare (void);
void TestSignalCommit (void);
void TestSignalPhyFail (void);
void TestSignalCounters (void);
void TestSignalEventRing (void);
void TestDebugTimer (void);
// test_fdma.c
void TestFrameLayout (void);
void TestBufferRing (void);
void TestDmaConfigWords (void);
// test_conv.c
void TestConv (void);
// test_pin.c
void TestFilterModes (void);
void TestPinDecisions (void);
// test_fdma.c
void TestDmaStartFence (void);
// test_diag.c
void TestDiagSignal (void);
void TestStdProps (void);
// test_conv.c
void TestStageTimingHist (void);
void TestCpuPick (void);
void TestConvNeon (void);
void TestConvBands (void);
void TestConvPoolStop (void);
void TestPinKickDrain (void);
// test_audio.c
void TestAudioFs (void);
void TestAudioPll (void);
void TestAudioPlan (void);
void TestAudioTune (void);
void TestAudioMsg (void);
void TestAudioEp (void);
void TestAudioPrepare (void);
void TestAudioDsd (void);
void TestAudioEpPackets (void);
void TestAudioLevel (void);
void TestAudioFormatList (void);
void TestAudioCleanup (void);

#endif
