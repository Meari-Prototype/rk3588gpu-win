// hosttest_hrx.c：采集驱动纯函数的主机自测。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（组名用文档号）：
//   各组的用例与说明在 test/hrx/ 下的 10 份 test_*.c（说明在各自的文件头），共用声明在 test/hrx/hosttest_hrx.h。
//   本文件只留检查骨架（Check、Section 与分节小计）、几组共用的输入与夹具（快照、原始读数的构造与开发板实测
//   读数、轮询模拟、信号描述）、推仓库根的 HrxTestRepoRoot 与 main；main 的调用次序就是报告次序。各文件放的组：
//   - test_res.c：HRX-CAP-AVS-DRV、HRX-CAP-CTRL-REG，另有注册表开关、常量与状态分类
//   - test_power.c：HRX-CAP-CTRL-PWR、HRX-CAP-CTRL-HPD（5V 去抖与 5V 检测脚），另有子模块与 PHY 的步骤表与
//     HPD 后的采样时刻表；HRX-CAP-CTRL-HPD 一段末尾讲的 HPD 读改写一节在 test_edid.c
//   - test_edid.c：HRX-CAP-CTRL-EDID，另有 HPD 读改写（hpd update bits、powerprovided）
//   - test_diag.c：HRX-CAP-AVS-PROP，另有 READY 出参的布局、SIGNAL 的出参与标准属性（std props）
//   - test_signal.c：HRX-CAP-CTRL-SIG，另有就绪结论与帧 DMA 自检（ready verdict、dma probe）
//   - test_sigstate.c：HRX-CAP-CTRL-SIG-STATE、HRX-CAP-CTRL-SIG-THREAD、HRX-CAP-CTRL-SIG-EXIT、HRX-CAP-CTRL-SIG-PHY
//   - test_fdma.c：HRX-CAP-FDMA-BUF、HRX-CAP-FDMA-DMA、HRX-CAP-AVS-PIN 文档的 dma start fence 节，另有画面判读
//   - test_conv.c：HRX-CAP-FDMA-CONV，另有分段耗时、选核、NEON 等价、分带、线程池停止与 pin kick drain
//   - test_pin.c：HRX-CAP-AVS-FLT、HRX-CAP-AVS-PIN，另有最近一秒的交帧读数（pin rate）
//   - test_audio.c：HRX-CAP-AUD-SRC、HRX-CAP-AUD-IF、HRX-CAP-AUD-EP 与输入音频驱动的启动与收尾、_DSD 解析、
//     上下文清理回调
// 用法：hosttest_hrx.exe；标准输出逐条 ok/FAIL，每节小计，最后一行 "RESULT: PASS"
// 或 "RESULT: FAIL (n)"；退出码 = 失败条数。编译与运行见 test\run-hrx.ps1。
#include "hrx/hosttest_hrx.h"

// ---- 检查与分节小计（格式与 test\hosttest_core.c 相同） --------------------------------------------------------------
static int         gFail;
static int         gSecPass;
static int         gSecFail;
static const char *gSecName;
static char        gSummary[96][96];
static int         gSecCount;

void
Check (int Ok, const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  printf("  %s  ", Ok ? "ok  " : "FAIL");
  vprintf(Fmt, Ap);
  printf("\n");
  va_end(Ap);
  if (Ok) {
    gSecPass++;
  } else {
    gSecFail++;
    gFail++;
  }
}

void
Section (const char *Name)
{
  if (gSecName != NULL && gSecCount < (int)(sizeof(gSummary) / sizeof(gSummary[0]))) {
    snprintf(gSummary[gSecCount++], sizeof(gSummary[0]), "%-12s %3d passed, %d failed", gSecName, gSecPass, gSecFail);
  }
  gSecName = Name;
  gSecPass = 0;
  gSecFail = 0;
  if (Name != NULL) {
    printf("\n=== %s\n", Name);
  }
}

// 仓库根（带结尾的反斜杠）：run-hrx.ps1 以绝对路径编译本文件，__FILE__ 即 <仓库根>\test\hosttest_hrx.c，去掉末两级
// 得到仓库根。diag reject keys、audio ep packets（INF 一致性一段）与 audio cleanup 三节读仓库里的源文件与 INF，
// 都经这里取根：它们挪进 test\hrx\ 以后，自己的 __FILE__ 多一级。推不出（不是绝对路径）时返回 0。
int
HrxTestRepoRoot (char *Root, size_t Bytes)
{
  char *sep;

  snprintf(Root, Bytes, "%s", __FILE__);
  sep = strrchr(Root, '\\');
  if (sep != NULL) {
    *sep = '\0';
    sep = strrchr(Root, '\\');
  }
  if (sep == NULL) {
    return 0;
  }
  sep[1] = '\0';
  return 1;
}

// 构造一次快照：掩码为 0 的项不填（保持 0）。Valid 由调用方按读数器的规则给定。
HRX_SNAPSHOT
MakeSnap (const uint32_t *Vals, uint32_t Mask, uint32_t Valid)
{
  HRX_SNAPSHOT s;
  uint32_t i;

  memset(&s, 0, sizeof(s));
  s.Valid = Valid;
  s.ReadMask = Mask;
  for (i = 0; i < HRX_SNAP_COUNT; i++) {
    if ((Mask >> i) & 1u) {
      s.Value[i] = Vals[i];
    }
  }
  return s;
}

// "能否上电"通过的基础输入（全开组）：PD_VO1 已上电、门控全开、复位全撤销。
void
FillAllOn (uint32_t *V)
{
  memset(V, 0, HRX_SNAP_COUNT * sizeof(uint32_t));
  V[HRX_SNAP_PMU1_290] = 0x00040000u;  // bit18 = 1：PD_VO1 已上电
}

// =====================================================================================================================
// =====================================================================================================================
// HRX-CAP-CTRL-SIG：锁定条件、时序与色彩格式的解析
// =====================================================================================================================

// 由输入构造一次原始读数。行总长、场总长按"有效 + 同步 + 前沿 + 后沿"算出；
// 4:2:0 时原始寄存器记的是字符（半个亮度样本）单位，总长、行同步与行后沿是 RGB 同分辨率的
// 一半，驱动按 4:2:0 乘 2 换回亮度样本单位。依据：两份 Linux 驱动在 4:2:0 时只把行总长、
// 行同步与行后沿乘 2，有效宽不乘 2
// （参考厂商 snps_hdmirx.c 与 rk_hdmirx.c 的实现）。
// 输入由解码结果反推，不是开发板读数。
// AVI 的三个包寄存器：版本与长度对得上才是收到了 AVI 信息帧；包体里留着上一次收到的值
// （VIC 等）在信息帧缺失时仍按缺省处理。收到时 PB1 的 Y 写成输入的色彩格式（两者同编码），PB0 写成使
// 校验和为 0 的值（驱动校验和不为 0 时不用这一份）；C 与 EC 为 0（无数据），色度按高取缺省值。
void
BuildRaw (const SignalInput *In, HRX_SIGNAL_RAW *Raw)
{
  uint32_t htotal, vtotal, vact, hsync, hback;

  memset (Raw, 0, sizeof (*Raw));
  Raw->MainUnitStatus = HRX_CTRL_TMDSVALID_STABLE_MASK;
  Raw->DmaStatus10 = HRX_CTRL_HDMIRX_LOCK_MASK;
  Raw->CmuStatus = HRX_CTRL_TMDSQPCLK_LOCKED_MASK;
  Raw->CmuTmdsQpClkFreq = In->TmdsFreq;
  vact = In->Interlaced ? In->Height / 2u : In->Height;
  htotal = In->Width + In->HSync + In->HFront + In->HBack;
  vtotal = vact + In->VSync + In->VFront + In->VBack;
  hsync = In->HSync;
  hback = In->HBack;
  if (In->Format == HRX_COLOR_FMT_420) {
    // 4:2:0：总长、行同步与行后沿在寄存器里是字符单位，是亮度样本单位的一半。
    htotal /= 2u;
    hsync /= 2u;
    hback /= 2u;
  }
  Raw->DmaStatus2 = (In->Width << 16) | vact;
  Raw->DmaStatus3 = (htotal << 16) | vtotal;
  Raw->DmaStatus4 = (hsync << 16) | In->VSync;
  Raw->DmaStatus5 = (hback << 16) | In->VBack;
  Raw->DmaStatus11 = (In->Interlaced ? (1u << HRX_CTRL_DMA_STATUS_INTERLACED_BIT) : 0u) |
                     (In->DepthCode << HRX_CTRL_DMA_STATUS_DEPTH_SHIFT) | In->Format;
  Raw->DeframerStatus = In->Dvi ? 0u : 0x70u;
  if (In->AviValid) {
    Raw->AviPh2_1 = HRX_AVIIF_VERSION | (HRX_AVIIF_LENGTH << 8);
  }
  Raw->AviPb3_0 = In->RgbRange << HRX_CTRL_AVIIF_RGB_RANGE_SHIFT;
  Raw->AviPb7_4 = (In->Vic & HRX_CTRL_AVIIF_VIC_MASK) |
                  (In->YRange << HRX_CTRL_AVIIF_Y_RANGE_SHIFT);
  Raw->ScdcRegbankStatus1 = 0u;
  if (In->AviValid) {
    Raw->AviPb3_0 |= (In->Format & 3u) << 13;   // PB1 的 [6:5]：Y
    Raw->AviPb3_0 |= (0x100u - HrxAviChecksum (Raw)) & 0xFFu;
  }
}

// 1920×1080 59.94 Hz：由解码结果反推的输入，不是开发板读数。
// 依据：开发板那次锁定的解码结果——1920x1080p59.94、
// 总长 2200x1125、行前沿 88、行同步 44、行后沿 148、场前沿 4、场同步 5，两个同步极性都为负；
// 像素时钟 148,356,000 Hz 是同一条解码结果里的读数。TMDS 时钟寄存器以 4 kHz 为单位：
// 148,356,000 ÷ 4000 = 37089。位深编码 4 是 24 位。
const SignalInput Sig1080p5994 = {
  1920u, 1080u, 0u, 44u, 5u, 88u, 4u, 148u, 36u,
  37089u, 4u, HRX_COLOR_FMT_RGB, 0u, 1u, HRX_RANGE_LIMITED, HRX_RANGE_LIMITED, 16u
};

// =====================================================================================================================
// 开发板实测的原始读数：同一路 1920x1080 信号源，诊断路径一次、信号线程两次；另有两份
// 1280x720p60 的读数。时序、锁定后的比较与 PHY 失败几组都用这几份输入（读数原样抄自
// hrxdiag signal 的 raw reads）。
// =====================================================================================================================

// 开发板实测：诊断路径 power on → edid write 0 → hpd on → phy，5 秒后读。
const HRX_SIGNAL_RAW BoardRawDiag = {
  0x00000002u, 0x0000001Cu, 0x10000051u, 0x00009106u, 0x07800438u, 0x08980465u, 0x00300005u,
  0x00940024u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x082000F7u, 0x00004010u, 0x00000000u
};
// 开发板实测：信号线程管理时的读数（行同步宽 0x2C，其余与诊断路径相同）。
const HRX_SIGNAL_RAW BoardRawThread = {
  0x00000002u, 0x0000001Cu, 0x10000051u, 0x00009106u, 0x07800438u, 0x08980465u, 0x002C0005u,
  0x00940024u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x082000F7u, 0x00004010u, 0x00000000u
};
// 开发板实测：1280x720p60 信号源，信号线程的两份读数。行总长（DMA_STATUS3 的高 16 位）在
// 0x0674 与 0x0670（1652 与 1648）之间交替，标准值是 1650；TMDS 时钟 0x4882 与 0x4883。
const HRX_SIGNAL_RAW BoardRaw720a = {
  0x00000002u, 0x00000018u, 0x10000051u, 0x00004882u, 0x050002D0u, 0x067402EEu, 0x002C0005u,
  0x00DC0014u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x0828102Bu, 0x00000004u, 0x00000000u
};
const HRX_SIGNAL_RAW BoardRaw720b = {
  0x00000002u, 0x00000018u, 0x10000051u, 0x00004883u, 0x050002D0u, 0x067002EEu, 0x00280005u,
  0x00DC0014u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x0828102Bu, 0x00000004u, 0x00000000u
};

// 轮询等待按 HrxPollStep 走一遍（模拟时钟）：从 Since 起每 StepMs 查一次，条件在 DoneAtMs 满足
// （UINT32_MAX = 一直不满足）。返回最后一步的结果，*ExitMs 带回退出时距 Since 的毫秒数。
// 与 hrx_filter.c 的 HrxFilterCacheRelease（1 ms 一步）、hrx_log.c 的 HrxLogDetachDevice（10 ms
// 一步）的循环同一写法：先判一次，AGAIN 时睡一步再判。
uint32_t
PollRun (uint32_t Since, uint32_t StepMs, uint32_t LimitMs, uint32_t DoneAtMs, uint32_t *ExitMs)
{
  uint32_t elapsed = 0u;
  uint32_t r;

  for (;;) {
    r = HrxPollStep ((DoneAtMs != 0xFFFFFFFFu && elapsed >= DoneAtMs) ? 1u : 0u, Since + elapsed, Since, LimitMs);
    if (r != HRX_POLL_AGAIN) {
      break;
    }
    elapsed += StepMs;
  }
  *ExitMs = elapsed;
  return r;
}

void
MakeSignal (HRX_SIGNAL *Sig, uint32_t Locked, uint32_t Width, uint32_t Height, uint32_t Interlaced,
            uint32_t ColorFormat, uint32_t BitDepth)
{
  memset (Sig, 0, sizeof (*Sig));
  Sig->Locked = Locked;
  Sig->Width = Width;
  Sig->Height = Height;
  Sig->Interlaced = Interlaced;
  Sig->ColorFormat = ColorFormat;
  Sig->BitDepth = BitDepth;
}

int
main (void)
{
  int s;

  TestConstants();
  TestSwitches();
  TestSwitchEnable();
  TestElapsedMs();
  TestReadyVerdict();
  TestFrameJudge();
  TestPinRate();
  TestReadyLayout();
  TestRealCrs();
  TestFailures();
  TestFiveVPolling();
  TestIgnored();
  TestBlockTable();
  TestSnapshotTable();
  TestDecodeArmbian();
  TestDecodeWindows();
  TestPowerGate();
  TestAccessGate();
  TestPowerOnPlan();
  TestPowerOffPlan();
  TestDdcResetPlan();
  TestPowerRun();
  TestPhyPlan();
  TestHpdDdcSchedule();
  TestDiagLayout();
  TestDiagRejectKeys();
  TestDiagInput();
  TestDiagReject();
  TestFiveVDebounce();
  TestFiveVPin();
  TestEdidSequence();
  TestEdidCompare();
  TestHpdUpdateBits();
  TestPowerProvided();
  TestDdcPins();
  TestDdcLines();
  TestEdid();
  TestSignalLock();
  TestSignalTiming();
  TestSignalColor();
  TestSignalTimingValid();
  TestSignalUnsupported();
  TestSignalSource();
  TestSignalCrossCheck();
  TestSignalState();
  TestSignalWait();
  TestSignalLocked();
  TestSignalThread();
  TestSignalExit();
  TestTeardown();
  TestTeardownWaits();
  TestSignalCompare();
  TestSignalCommit();
  TestSignalPhyFail();
  TestSignalCounters();
  TestSignalEventRing();
  TestDebugTimer();
  TestFrameLayout();
  TestBufferRing();
  TestDmaConfigWords();
  TestConv();
  TestFilterModes();
  TestPinDecisions();
  TestDmaStartFence();
  TestDiagSignal();
  TestStdProps();
  TestStageTimingHist();
  TestCpuPick();
  TestConvNeon();
  TestConvBands();
  TestConvPoolStop();
  TestPinKickDrain();
  TestAudioFs();
  TestAudioPll();
  TestAudioPlan();
  TestAudioTune();
  TestAudioMsg();
  TestAudioEp();
  TestAudioPrepare();
  TestAudioDsd();
  TestAudioEpPackets();
  TestAudioLevel();
  TestAudioFormatList();
  TestAudioCleanup();
  Section(NULL);

  printf("\n=== summary\n");
  for (s = 0; s < gSecCount; s++) {
    printf("  %s\n", gSummary[s]);
  }
  if (gFail != 0) {
    printf("RESULT: FAIL (%d)\n", gFail);
    return gFail;
  }
  printf("RESULT: PASS\n");
  return 0;
}
