// test_signal.c：hosttest_hrx 的用例之一，覆盖信号的就绪与解析——就绪结论与帧 DMA 自检、锁定条件、时序、
//   色彩格式、合理性规则、"不支持"规则、信号源与交叉核对。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-CTRL-SIG（锁定条件、时序与色彩格式的解析，hrx_calc.h 的 HrxSignalLockCondition、
//   HrxSignalDecode、HrxSignalTimingValid、HrxSignalUnsupported）：三个锁定条件的判定；
//   时序的输入由解码结果反推，不是开发板读数——依据是开发板那次锁定的解码结果
//   （1920x1080p59.94、总长 2200x1125、行前沿 88、行同步 44、
//   行后沿 148、场前沿 4、场同步 5、两个同步极性都为负、像素时钟 148,356,000 Hz）与
//   docs/external/rk3588-hdmirx/registers.md 的字段定义反推：宽高、总长、同步宽与前后沿
//   按寄存器的位拆开，TMDS 时钟按 4 kHz 为单位（148,356,000 ÷ 4000 = 37089）。其余几组
//   （3840×2160 30 Hz、1280×720 60 Hz、720×480 59.94 Hz、1080i 隔行）按同一规则构造，
//   同样是反推值。覆盖：四种色彩格式、AVI 信息帧缺失（版本或长度不符）与为缺省值时的
//   VIC 规则、DVI 模式、每条合理性规则各一个不通过的输入、三条"不支持"（宽大于 4096、
//   高大于 2160、像素时钟在 20～600 MHz 之外）。
#include "hosttest_hrx.h"

// =====================================================================================================================
// 就绪结论（hrx_calc.h 的 HrxReadyVerdict、HrxReadyCodeText）与帧 DMA 自检的时限、亮度取点
// =====================================================================================================================
static void
ReadyIn (HRX_READY_IN *In)
{
  memset(In, 0, sizeof(*In));
  In->Enabled = 1u;
  In->ThreadAlive = 1u;
  In->BringUp = HRX_BRINGUP_DONE;
}

void
TestReadyVerdict (void)
{
  HRX_READY_IN in;
  HRX_READY_OUT out;
  uint32_t c;
  int allText = 1;

  Section("ready verdict");
  ReadyIn(&in);
  in.Enabled = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_SWITCH_OFF && out.Video == HRX_READY_VIDEO_NO_APP && out.Audio == HRX_READY_AUDIO_NA,
        "switch 0: SWITCH_OFF first, video and audio not judged");
  ReadyIn(&in);
  in.BringUp = HRX_BRINGUP_FAILED;
  in.ThreadAlive = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_BRINGUP_FAILED, "bring-up failed is reported even though the thread only waits");
  ReadyIn(&in);
  in.ThreadAlive = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_NO_THREAD, "no thread: NO_THREAD");
  ReadyIn(&in);
  in.BringUp = HRX_BRINGUP_PENDING;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_BRINGUP, "bring-up pending: BRINGUP");
  // 没有 5V、有 5V 等锁定、等锁定失败过（开发板实测的状态 IDLE 0、WAIT 1、LOCKED 2）。
  ReadyIn(&in);
  in.SigState = HRX_SIG_STATE_IDLE;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_NO_SOURCE, "IDLE without 5V: NO_SOURCE");
  in.FiveV = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_WAIT_LOCK, "IDLE with 5V (HPD about to be asserted): WAIT_LOCK");
  in.SigState = HRX_SIG_STATE_WAIT;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_WAIT_LOCK, "WAIT with 5V and no failure: WAIT_LOCK");
  in.FailCount = 3u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_LOCK_FAILED, "WAIT with 3 failures: LOCK_FAILED");
  in.SigState = HRX_SIG_STATE_IDLE;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_LOCK_FAILED, "IDLE with 5V after failures (retrying): LOCK_FAILED");
  // 锁定：开发板实测 1920x1080p60 HDMI，音频 48000 Hz 有效，没有应用在采集。
  ReadyIn(&in);
  in.SigState = HRX_SIG_STATE_LOCKED;
  in.FiveV = 1u;
  in.AudioValid = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_OK && out.Video == HRX_READY_VIDEO_NO_APP && out.Audio == HRX_READY_AUDIO_VALID,
        "locked 1080p60 HDMI with audio, no application: OK, NO_APP, VALID");
  in.DmaOpen = 1u;
  in.FramesInWindow = 60u;
  HrxReadyVerdict(&in, &out);
  Check(out.Video == HRX_READY_VIDEO_FLOWING, "DMA open, 60 frames in the window: FLOWING");
  in.FramesInWindow = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Video == HRX_READY_VIDEO_STALLED, "DMA open, no frame in the window: STALLED");
  in.AudioValid = 0u;
  HrxReadyVerdict(&in, &out);
  Check(out.Audio == HRX_READY_AUDIO_NONE, "HDMI without valid audio (board reading: present 0): NONE");
  // Audio 信息帧写的编码类型不是 PCM（交叉核对置 AudioNotPcm）：ACR 有效时判 NOT_PCM；ACR 无效时仍是 NONE。
  in.AudioNotPcm = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Audio == HRX_READY_AUDIO_NONE, "not-PCM info frame but no valid ACR rate: still NONE");
  in.AudioValid = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Audio == HRX_READY_AUDIO_NOT_PCM && out.Code == HRX_READY_OK,
        "valid ACR rate and an AC-3 audio info frame: audio NOT_PCM, the overall code stays OK");
  in.AudioNotPcm = 0u;
  in.AudioValid = 0u;
  in.DviMode = 1u;
  HrxReadyVerdict(&in, &out);
  Check(out.Audio == HRX_READY_AUDIO_DVI, "DVI mode: DVI");
  in.Unsupported = HRX_UNSUPPORTED_WIDTH;
  HrxReadyVerdict(&in, &out);
  Check(out.Code == HRX_READY_UNSUPPORTED, "locked but unsupported: UNSUPPORTED");
  for (c = HRX_READY_OK; c <= HRX_READY_UNSUPPORTED; c++) {
    if (HrxReadyCodeText(c) == NULL) {
      allText = 0;
    }
  }
  Check(allText != 0 && HrxReadyCodeText(HRX_READY_UNSUPPORTED + 1u) == NULL &&
        strncmp(HrxReadyCodeText(HRX_READY_OK), "ready", 5) == 0 &&
        strncmp(HrxReadyCodeText(HRX_READY_NO_SOURCE), "not ready: ", 11) == 0,
        "every code has a text, OK starts with 'ready', the rest with 'not ready: ', unknown codes give NULL");

  Section("dma probe");
  // 开发板实测的 1080p60：帧率 148504/2475 → 12 × 16.67 + 20 = 220 ms（改动前 3 帧 70 ms，自检每次超时）。
  Check(HrxDmaProbeWaitMs(148504u, 2475u) == 220u, "1080p60 (148504/2475): 220 ms");
  // 开发板实测 1080p60 连续 7 次锁定后的自检：第一帧在开始后 139、152、158、158、142、149、155 ms 到。
  // 时限要比最长的 158 ms 至少多 2 个帧间隔（2 × 16.67 ms）。
  Check(HrxDmaProbeWaitMs(148504u, 2475u) >= 158u + 34u, "1080p60: the limit is 2 frame intervals beyond the measured 158 ms");
  Check(HrxDmaProbeWaitMs(24u, 1u) == 520u, "24 Hz: 520 ms");
  Check(HrxDmaProbeWaitMs(24000u, 1001u) == 521u, "23.976 Hz: 521 ms");
  Check(HrxDmaProbeWaitMs(240u, 1u) == 70u, "240 Hz: 70 ms");
  Check(HrxDmaProbeWaitMs(500u, 1u) == HRX_DMA_PROBE_WAIT_MIN_MS, "500 Hz: clamped to the 50 ms floor");
  Check(HrxDmaProbeWaitMs(0u, 0u) == HRX_DMA_PROBE_WAIT_MAX_MS, "unknown rate: 600 ms");
  Check(HrxDmaProbeWaitMs(1u, 1u) == HRX_DMA_PROBE_WAIT_MAX_MS, "1 Hz: clamped to the 600 ms ceiling");
  Check(HRX_DMA_PROBE_YIELD_MS >= HRX_DMA_PROBE_WAIT_MAX_MS + 150u,
        "the pin yield limit covers the longest self-check plus DMA start and stop");
  // 读数距今：开发板实测读数方的时间比结算时刻早约 1 ms，旧算法折成 3133608138 ms；新函数给 0。
  Check(HrxIntTimeAgeMs(12000000000ull, 12000010000ull) == 0u, "age: now 1 ms before the settle time gives 0, not a wrapped value");
  Check(HrxIntTimeAgeMs(12000000000ull, 12000000000ull) == 0u, "age: same time gives 0");
  Check(HrxIntTimeAgeMs(12005470000ull, 12000000000ull) == 547u, "age: 547 ms");
  Check(HrxIntTimeAgeMs(0xFFFFFFFFFFFFFFFFull, 0ull) == 0xFFFFFFFEu, "age: beyond 32 bits saturates below the none marker");
  {
    volatile uint64_t oldNow = 12000000000ull, oldThen = 12000010000ull;
    uint64_t          wrapped = (oldNow - oldThen) / 10000ull;

    Check((uint32_t)(wrapped & 0xFFFFFFFFull) == 3133608138u,
          "age: the old unsigned subtraction reproduces the board reading 3133608138 ms");
  }
  {
    // 自检时限要盖住缓冲状态机的过滤：逐场（逐行时一场即一帧）喂事件，每场先行标志（场的中间，行标志行
    // 取半场）、后 DMA 空闲（场末）。两种开法：开在 DMA 空闲之后（第 k 次 DMA 空闲在 k 场处）与开在行标志
    // 之后（先到一次只隔半场的 DMA 空闲，第 k 次在 k - 0.5 场处）。时刻以四分之一帧间隔计：逐行一场 4 份，
    // 隔行一场 2 份。最坏情形是逐行、开在行标志之后：第 8 次 DMA 空闲，7.5 个帧间隔；开发板实测另有约 2 帧的
    // 生效延迟（最长 9.5 帧），12 帧再多出 2.5 帧。
    HRX_RING        ring;
    HRX_RING_EVENTS ev;
    uint32_t        worstQuarters = 0u;
    uint32_t        il, afterLf;

    for (il = 0u; il < 2u; il++) {
      for (afterLf = 0u; afterLf < 2u; afterLf++) {
        uint32_t fieldQ = (il != 0u) ? 2u : 4u;
        uint32_t idles = 0u, step, atQ;
        int      done = -1;

        (void)HrxRingReset(&ring, 4u);
        for (step = 0u; step < 64u && done < 0; step++) {
          if (step > 0u || afterLf == 0u) {
            HrxRingOnEvents(&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)step, il, &ev);
          }
          HrxRingOnEvents(&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)step, il, &ev);
          idles++;
          done = ev.DoneBlock;
        }
        Check(done >= 0, "the ring completes a first frame after the filtered events");
        atQ = idles * fieldQ - ((afterLf != 0u) ? fieldQ / 2u : 0u);
        if (atQ > worstQuarters) {
          worstQuarters = atQ;
        }
      }
    }
    Check(worstQuarters == 30u, "worst case: progressive, DMA opened after a line flag, 8th DMA idle at 7.5 frame intervals");
    Check(HRX_DMA_PROBE_WAIT_FRAMES * 4u >= worstQuarters + 8u + 8u,
          "the self-check waits the worst case plus the measured 2-frame start latency plus 2 frame intervals");
  }
  {
    // 开发板实测的布局：1920x1080 BGR24（存储格式码 0）、Y 行距 5760、一块 6225920 字节；NV12（码 2）Y 行距 1920。
    static uint8_t buf[6225920];
    uint32_t max;
    uint32_t mean;
    uint32_t pts;

    memset(buf, 0, sizeof(buf));
    pts = HrxFrameLumaProbe(buf, sizeof(buf), 0u, 1920u, 1080u, 5760u, &max, &mean);
    Check(pts == 144u && max == 0u && mean == 0u && max <= HRX_FRAME_PROBE_BLACK_MAX,
          "BGR24 all zero: 144 points, max 0, black");
    memset(buf, 16, sizeof(buf));
    pts = HrxFrameLumaProbe(buf, sizeof(buf), 0u, 1920u, 1080u, 5760u, &max, &mean);
    Check(pts == 144u && max == 16u && max <= HRX_FRAME_PROBE_BLACK_MAX, "BGR24 limited-range black 16: still black");
    // 一个取点（第 0 行第 0 列：x = 60、y = 60）放白色：(77 + 150 + 29) × 255 >> 8 = 255。
    buf[60u * 5760u + 60u * 3u + 0u] = 255u;
    buf[60u * 5760u + 60u * 3u + 1u] = 255u;
    buf[60u * 5760u + 60u * 3u + 2u] = 255u;
    pts = HrxFrameLumaProbe(buf, sizeof(buf), 0u, 1920u, 1080u, 5760u, &max, &mean);
    Check(max == 255u && max > HRX_FRAME_PROBE_BLACK_MAX, "BGR24 one white point: max 255, not black");
    memset(buf, 0, sizeof(buf));
    buf[1020u * 1920u + 1860u] = 200u;     // NV12 Y 平面最后一个取点（x = 1860、y = 1020）
    pts = HrxFrameLumaProbe(buf, 1920u * 1080u, 2u, 1920u, 1080u, 1920u, &max, &mean);
    Check(pts == 144u && max == 200u, "NV12 Y plane: the last grid point is read (200)");
    pts = HrxFrameLumaProbe(buf, 1920u * 540u, 2u, 1920u, 1080u, 1920u, &max, &mean);
    Check(pts == 64u, "points beyond the buffer are skipped (half the rows: 4 of 9 rows x 16)");
    pts = HrxFrameLumaProbe(NULL, 0u, 0u, 1920u, 1080u, 5760u, &max, &mean);
    Check(pts == 0u && max == 0u, "NULL buffer: no point");
  }
}

// 3840×2160 30 Hz：同一规则构造的反推值。TMDS 时钟 297,000,000 Hz（74250 × 4000），
// 总长 4400×2250，帧率 30 Hz。
static const SignalInput Sig4k30 = {
  3840u, 2160u, 0u, 44u, 4u, 88u, 4u, 428u, 82u,
  74250u, 4u, HRX_COLOR_FMT_RGB, 0u, 1u, HRX_RANGE_FULL, HRX_RANGE_LIMITED, 93u
};

// 1280×720 60 Hz：反推值。74.25 MHz 在 4 kHz 为单位的寄存器里表示不了（18562.5），
// 取 18562（74,248,000 Hz），因此帧率是 148496/2475 Hz 而不是整 60。
static const SignalInput Sig720p60 = {
  1280u, 720u, 0u, 40u, 5u, 110u, 5u, 220u, 20u,
  18562u, 4u, HRX_COLOR_FMT_RGB, 0u, 1u, HRX_RANGE_DEFAULT, HRX_RANGE_DEFAULT, 4u
};

// 720×480 59.94 Hz：反推值。TMDS 时钟 27,000,000 Hz（6750 × 4000），总长 858×525，
// 帧率 60000/1001 Hz。高小于 720，色度标准是 BT.601。色彩格式取 4:2:2。
static const SignalInput Sig480p5994 = {
  720u, 480u, 0u, 62u, 6u, 16u, 10u, 60u, 29u,
  6750u, 4u, HRX_COLOR_FMT_422, 0u, 1u, HRX_RANGE_DEFAULT, HRX_RANGE_LIMITED, 18u
};

// 1920×1080i：反推值。隔行时寄存器里的有效高是场高 540，场总长 563；
// TMDS 时钟取 74,248,000 Hz（同 720p60 的 4 kHz 取整）。
static const SignalInput Sig1080i = {
  1920u, 1080u, 1u, 44u, 5u, 88u, 4u, 148u, 14u,
  18562u, 4u, HRX_COLOR_FMT_RGB, 0u, 1u, HRX_RANGE_LIMITED, HRX_RANGE_LIMITED, 20u
};

// 改一项之后的输入是否被合理性检查拒绝。
static int
TimingRejected (SignalInput In)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;

  BuildRaw (&In, &raw);
  HrxSignalDecode (&raw, &sig);
  return HrxSignalTimingValid (&sig) ? 0 : 1;
}

// =====================================================================================================================
// 三个锁定条件
// =====================================================================================================================
void
TestSignalLock (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_LOCK_CONDITION lock;

  Section ("signal lock");
  BuildRaw (&Sig1080p5994, &raw);
  HrxSignalLockCondition (&raw, &lock);
  Check (lock.TmdsValidStable == 1u && lock.DmaLock == 1u && lock.TmdsClockLocked == 1u && lock.All == 1u,
         "MAINUNIT_STATUS bit1, DMA_STATUS10 bit3 and CMU_STATUS bit4 all set -> locked");
  raw.MainUnitStatus = 0u;
  HrxSignalLockCondition (&raw, &lock);
  Check (lock.TmdsValidStable == 0u && lock.DmaLock == 1u && lock.TmdsClockLocked == 1u && lock.All == 0u,
         "MAINUNIT_STATUS bit1 clear -> not locked");
  raw.MainUnitStatus = HRX_CTRL_TMDSVALID_STABLE_MASK;
  raw.DmaStatus10 = 0u;
  HrxSignalLockCondition (&raw, &lock);
  Check (lock.DmaLock == 0u && lock.TmdsValidStable == 1u && lock.TmdsClockLocked == 1u && lock.All == 0u,
         "DMA_STATUS10 bit3 clear -> not locked");
  raw.DmaStatus10 = HRX_CTRL_HDMIRX_LOCK_MASK;
  raw.CmuStatus = 0u;
  HrxSignalLockCondition (&raw, &lock);
  Check (lock.TmdsClockLocked == 0u && lock.TmdsValidStable == 1u && lock.DmaLock == 1u && lock.All == 0u,
         "CMU_STATUS bit4 clear -> not locked");
}

// =====================================================================================================================
// 时序：1920×1080 59.94、3840×2160 30、1280×720 60、720×480 59.94（BT.601）、1080i 隔行
// =====================================================================================================================
void
TestSignalTiming (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;

  Section ("signal timing");

  BuildRaw (&Sig1080p5994, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Locked == 1u && sig.Width == 1920u && sig.Height == 1080u && sig.Interlaced == 0u,
         "1080p59.94: 1920x1080 progressive, locked");
  Check (sig.HTotal == 2200u && sig.VTotal == 1125u && sig.HSync == 44u && sig.VSync == 5u &&
         sig.HFrontPorch == 88u && sig.VFrontPorch == 4u && sig.HBackPorch == 148u && sig.VBackPorch == 36u,
         "1080p59.94: totals 2200x1125, sync 44/5, front porch 88/4, back porch 148/36");
  Check (sig.PixelClock == 148356000ull,
         "1080p59.94: pixel clock 148356000 Hz (TMDS 37089 x 4000 x 24 / 24)");
  Check (sig.FrameNum == 16484ull && sig.FrameDen == 275ull,
         "1080p59.94: frame rate 16484/275 Hz (reduced from 148356000 / 2475000)");
  Check (sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.BitDepth == 24u &&
         sig.QuantRange == HRX_RANGE_LIMITED && sig.ChromaStandard == HRX_CHROMA_BT709,
         "1080p59.94: RGB 24-bit, limited range, BT.709 (height 1080)");
  Check (sig.Vic == 16u && sig.DviMode == 0u && sig.TmdsRatio40 == 0u,
         "1080p59.94: VIC 16, HDMI, 1/1 TMDS clock ratio");

  BuildRaw (&Sig4k30, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Width == 3840u && sig.Height == 2160u && sig.Interlaced == 0u &&
         sig.HTotal == 4400u && sig.VTotal == 2250u,
         "4K30: 3840x2160 progressive, totals 4400x2250");
  Check (sig.PixelClock == 297000000ull && sig.FrameNum == 30ull && sig.FrameDen == 1ull,
         "4K30: pixel clock 297000000 Hz, frame rate 30/1 Hz");
  Check (sig.QuantRange == HRX_RANGE_FULL && sig.ChromaStandard == HRX_CHROMA_BT709 && sig.Vic == 93u,
         "4K30: full range (AVI says so), BT.709, VIC 93");

  BuildRaw (&Sig720p60, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Width == 1280u && sig.Height == 720u && sig.HTotal == 1650u && sig.VTotal == 750u,
         "720p60: 1280x720, totals 1650x750");
  Check (sig.PixelClock == 74248000ull,
         "720p60: pixel clock 74248000 Hz (18562 x 4000; 74.25 MHz is not representable)");
  Check (sig.FrameNum == 148496ull && sig.FrameDen == 2475ull,
         "720p60: frame rate 148496/2475 Hz (the 4 kHz granularity keeps it off 60.000)");
  Check (sig.QuantRange == HRX_RANGE_LIMITED,
         "720p60: AVI range is the default value, VIC 4 -> limited range");
  Check (sig.ChromaStandard == HRX_CHROMA_BT709,
         "720p60: height 720 is not below 720 -> BT.709");

  BuildRaw (&Sig480p5994, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Width == 720u && sig.Height == 480u && sig.HTotal == 858u && sig.VTotal == 525u,
         "480p59.94: 720x480, totals 858x525");
  Check (sig.PixelClock == 27000000ull && sig.FrameNum == 60000ull && sig.FrameDen == 1001ull,
         "480p59.94: pixel clock 27000000 Hz, frame rate 60000/1001 Hz");
  Check (sig.ColorFormat == HRX_COLOR_FMT_422 && sig.QuantRange == HRX_RANGE_LIMITED,
         "480p59.94: 4:2:2, limited range (AVI YCbCr range)");
  Check (sig.ChromaStandard == HRX_CHROMA_BT601,
         "480p59.94: height 480 is below 720 -> BT.601");

  BuildRaw (&Sig1080i, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.Interlaced == 1u && sig.Width == 1920u && sig.Height == 1080u,
         "1080i: interlaced, 1920x1080 (field height 540 doubled)");
  Check (sig.HTotal == 2200u && sig.VTotal == 563u && sig.VSync == 5u && sig.VFrontPorch == 4u,
         "1080i: totals 2200x563 per field, vertical sync 5, vertical front porch 4");
  Check (sig.PixelClock == 74248000ull && sig.FrameNum == 371240ull && sig.FrameDen == 6193ull,
         "1080i: pixel clock 74248000 Hz, frame rate 371240/6193 Hz");
  Check (sig.ChromaStandard == HRX_CHROMA_BT709 && sig.Vic == 20u,
         "1080i: BT.709 (height 1080), VIC 20");

  // 前沿：前沿 = 总长 − 有效 − 同步 − 后沿，总长小于三项之和时按 0 计（无符号直接相减会下溢成
  // 约 42.9 亿的读数）。开发板实测的四份读数解码后前沿不变、合理性检查通过。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.HFrontPorch == 84u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "board 1080p (diag path): front porch 84 / 4, the timing check passes");
  HrxSignalDecode (&BoardRawThread, &sig);
  Check (sig.HFrontPorch == 88u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "board 1080p (signal thread): front porch 88 / 4, the timing check passes");
  HrxSignalDecode (&BoardRaw720a, &sig);
  Check (sig.HFrontPorch == 108u && sig.VFrontPorch == 5u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "board 720p (h total 1652): front porch 108 / 5, the timing check passes");
  HrxSignalDecode (&BoardRaw720b, &sig);
  Check (sig.HFrontPorch == 108u && sig.VFrontPorch == 5u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "board 720p (h total 1648): front porch 108 / 5, the timing check passes");

  // 总长偏小的读数：开发板上没有采到过，以下五行是以开发板实测的 1080p 读数为底改一个寄存器
  // 构造的设想值，期望值按修法算出。合理性检查照旧判前沿为 0 不合格（HFRONT / VFRONT）。
  raw = BoardRawThread;
  raw.DmaStatus3 = 0x07D00465u;                 // 行总长 2000 < 1920 + 44 + 148
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 0u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_HFRONT,
         "h total 2000 below active + sync + back porch: h front 0 (was 4294967184), HFRONT");
  raw = BoardRawThread;
  raw.DmaStatus3 = 0x08980400u;                 // 场总长 1024 < 1080 + 5 + 36
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 88u && sig.VFrontPorch == 0u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_VFRONT,
         "v total 1024 below active + sync + back porch: v front 0 (was 4294967199), VFRONT");
  raw = BoardRawThread;
  raw.DmaStatus3 = 0x08400465u;                 // 行总长 2112 = 1920 + 44 + 148
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 0u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_HFRONT,
         "h total equal to active + sync + back porch: h front 0, HFRONT");
  raw = BoardRawThread;                         // 4:2:0：行总长、同步与后沿乘 2 后为 2200、44、148
  raw.DmaStatus11 = 0x01111023u;
  raw.DmaStatus3 = 0x044C0465u;
  raw.DmaStatus4 = 0x00160005u;
  raw.DmaStatus5 = 0x004A0024u;
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 88u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_NONE,
         "4:2:0 with h total, sync and back porch doubled: front porch 88 / 4, the timing check passes");
  raw.DmaStatus3 = 0x03E80465u;                 // 4:2:0，乘 2 后行总长 2000 < 1920 + 44 + 148
  HrxSignalDecode (&raw, &sig);
  Check (sig.HFrontPorch == 0u && sig.VFrontPorch == 4u &&
         HrxSignalTimingReason (&sig) == HRX_SIG_REASON_HFRONT,
         "4:2:0 h total 2000 after doubling: h front 0 (was 4294967184), HFRONT");
}

// =====================================================================================================================
// 色彩格式：四种格式、AVI 缺失与缺省值、DVI 模式
// =====================================================================================================================
void
TestSignalColor (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;
  SignalInput in;

  Section ("signal color");

  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_RGB;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.PixelClock == 148356000ull && sig.HTotal == 2200u,
         "RGB: format 0, pixel clock and totals unchanged");

  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_422;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_422 && sig.PixelClock == 148356000ull && sig.HTotal == 2200u,
         "4:2:2: format 1, pixel clock and totals unchanged");

  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_444;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_444 && sig.PixelClock == 148356000ull && sig.HTotal == 2200u,
         "4:4:4: format 2, pixel clock and totals unchanged");

  // 4:2:0：TMDS 时钟是同分辨率 RGB 的一半（74.25 MHz，寄存器以 4 kHz 为单位，取 18562
  // 即 74,248,000 Hz；74.25 MHz 在这个单位下表示不了），时序寄存器记的是字符单位。
  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_420;
  in.TmdsFreq = 18562u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_420 && sig.PixelClock == 148496000ull && sig.HTotal == 2200u &&
         sig.HSync == 44u && sig.HBackPorch == 148u && sig.HFrontPorch == 88u,
         "4:2:0: format 3, char-unit registers doubled back to the RGB totals, pixel clock 148496000 Hz");
  Check (sig.FrameNum == 148496ull && sig.FrameDen == 2475ull,
         "4:2:0: frame rate 148496/2475 Hz (60 Hz as far as the 4 kHz TMDS clock register allows)");

  in = Sig1080p5994;
  in.DepthCode = 5u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.BitDepth == 30u && sig.PixelClock == 118684800ull,
         "depth code 5 -> 30 bits, pixel clock 148356000 x 24 / 30");

  // AVI 信息帧缺失：版本与长度都不对，寄存器里的值当作没有信息帧。
  in = Sig1080p5994;
  in.AviValid = 0u;
  in.Vic = 0u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_FULL,
         "AVI missing and VIC 0 -> full range for RGB");
  in.Vic = 16u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_LIMITED,
         "AVI missing and VIC 16 -> limited range for RGB");

  // AVI 信息帧在但量化范围是缺省值：同样按 VIC 决定。
  in = Sig1080p5994;
  in.RgbRange = HRX_RANGE_DEFAULT;
  in.Vic = 16u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_LIMITED,
         "AVI range is the default value and VIC 16 -> limited range");
  in.Vic = 1u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_FULL,
         "AVI range is the default value and VIC 1 -> full range");

  // YCbCr：AVI 缺失或为缺省值时一律有限范围。
  in = Sig480p5994;
  in.AviValid = 0u;
  in.YRange = HRX_RANGE_DEFAULT;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ColorFormat == HRX_COLOR_FMT_422 && sig.QuantRange == HRX_RANGE_LIMITED,
         "YCbCr with the AVI missing -> limited range");
  in.YRange = HRX_RANGE_FULL;
  in.AviValid = 1u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.QuantRange == HRX_RANGE_FULL,
         "YCbCr with the AVI saying full range -> full range");

  // DVI 模式：没有 AVI 信息帧，RGB 按全范围。
  in = Sig1080p5994;
  in.Dvi = 1u;
  in.AviValid = 0u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.DviMode == 1u && sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.QuantRange == HRX_RANGE_FULL,
         "DVI mode (DEFRAMER_STATUS[6:4] = 0): RGB full range, no AVI info frame");

  // TMDS 1/40 时钟比取自 SCDC_REGBANK_STATUS1 bit1。
  BuildRaw (&Sig1080p5994, &raw);
  raw.ScdcRegbankStatus1 = HRX_CTRL_SCDC_TMDS_RATIO;
  HrxSignalDecode (&raw, &sig);
  Check (sig.TmdsRatio40 == 1u, "SCDC_REGBANK_STATUS1 bit1 set -> TMDS 1/40 clock ratio");
}

// =====================================================================================================================
// 合理性检查：每条规则各一个不通过的输入
// =====================================================================================================================
void
TestSignalTimingValid (void)
{
  SignalInput in;

  Section ("signal sanity");

  Check (!TimingRejected (Sig1080p5994), "the 1080p59.94 input passes the sanity check");

  in = Sig1080p5994; in.Width = 99u;
  Check (TimingRejected (in), "width 99 (< 100) is rejected");
  in = Sig1080p5994; in.Width = 5001u;
  Check (TimingRejected (in), "width 5001 (> 5000) is rejected");
  in = Sig1080p5994; in.Height = 99u;
  Check (TimingRejected (in), "height 99 (< 100) is rejected");
  in = Sig1080p5994; in.Height = 5001u;
  Check (TimingRejected (in), "height 5001 (> 5000) is rejected");
  in = Sig1080p5994; in.HSync = 0u;
  Check (TimingRejected (in), "horizontal sync 0 is rejected");
  in = Sig1080p5994; in.HSync = 201u;
  Check (TimingRejected (in), "horizontal sync 201 (> 200) is rejected");
  in = Sig1080p5994; in.VSync = 0u;
  Check (TimingRejected (in), "vertical sync 0 is rejected");
  in = Sig1080p5994; in.VSync = 101u;
  Check (TimingRejected (in), "vertical sync 101 (> 100) is rejected");
  in = Sig1080p5994; in.HBack = 0u;
  Check (TimingRejected (in), "horizontal back porch 0 is rejected");
  in = Sig1080p5994; in.HBack = 3001u;
  Check (TimingRejected (in), "horizontal back porch 3001 (> 3000) is rejected");
  in = Sig1080p5994; in.VBack = 0u;
  Check (TimingRejected (in), "vertical back porch 0 is rejected");
  in = Sig1080p5994; in.VBack = 3001u;
  Check (TimingRejected (in), "vertical back porch 3001 (> 3000) is rejected");
  in = Sig1080p5994; in.HFront = 0u;
  Check (TimingRejected (in), "horizontal front porch 0 is rejected");
  in = Sig1080p5994; in.HFront = 3001u;
  Check (TimingRejected (in), "horizontal front porch 3001 (> 3000) is rejected");
  in = Sig1080p5994; in.VFront = 0u;
  Check (TimingRejected (in), "vertical front porch 0 is rejected");
  in = Sig1080p5994; in.VFront = 3001u;
  Check (TimingRejected (in), "vertical front porch 3001 (> 3000) is rejected");
}

// =====================================================================================================================
// "不支持"：宽大于 4096、高大于 2160、像素时钟在 20～600 MHz 之外
// =====================================================================================================================
void
TestSignalUnsupported (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;
  SignalInput in;

  Section ("signal unsupported");

  in = Sig1080p5994;
  in.Width = 4097u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_WIDTH,
         "width 4097 (> 4096) -> unsupported (width)");
  in.Width = 4096u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "width 4096 is within the limit");

  in = Sig1080p5994;
  in.Height = 2161u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_HEIGHT,
         "height 2161 (> 2160) -> unsupported (height)");
  in.Height = 2160u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "height 2160 is within the limit");

  in = Sig1080p5994;
  in.TmdsFreq = 4999u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.PixelClock == 19996000ull && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_PIXEL_CLOCK,
         "pixel clock 19996000 Hz (< 20 MHz) -> unsupported (pixel clock)");
  in.TmdsFreq = 5000u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.PixelClock == 20000000ull && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "pixel clock 20000000 Hz is within the limit");
  in.TmdsFreq = 150001u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.PixelClock == 600004000ull && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_PIXEL_CLOCK,
         "pixel clock 600004000 Hz (> 600 MHz) -> unsupported (pixel clock)");
  in.TmdsFreq = 150000u;
  BuildRaw (&in, &raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.PixelClock == 600000000ull && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "pixel clock 600000000 Hz is within the limit");

  // 两处"不支持"共用一套原因码：HrxSignalUnsupported 含帧布局的各项，HrxFrameLayoutCompute 对布局的各项给出
  // 同一个码；EOTF 与色度只由 HrxSignalUnsupported 判，不影响布局。底是开发板实测的 1080p 读数（BoardRawDiag）。
  {
    HRX_SIGNAL base, s;
    HRX_FRAME_LAYOUT lay;
    uint32_t r;
    int named = 1;

    HrxSignalDecode (&BoardRawDiag, &base);
    Check (HrxSignalUnsupported (&base) == HRX_UNSUPPORTED_NONE &&
           HrxFrameLayoutCompute (&base, &lay) == HRX_UNSUPPORTED_NONE,
           "board 1080p: both checks give NONE");
    s = base;
    s.Width = 1921u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_SIZE_PARITY && HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_SIZE_PARITY &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_SIZE_PARITY) == 1921u,
           "odd width 1921: both give size_parity, value 1921");
    s = base;
    s.Height = 1079u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_SIZE_PARITY && HrxUnsupportedValue (&s, HRX_UNSUPPORTED_SIZE_PARITY) == 1079u,
           "odd height 1079: size_parity, value 1079 (the odd side)");
    s = base;
    s.BitDepth = 36u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_BIT_DEPTH && HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_BIT_DEPTH &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_BIT_DEPTH) == 36u,
           "36-bit: both give bit_depth, value 36");
    s = base;
    s.ColorFormat = 4u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_COLOR_FORMAT &&
           HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_COLOR_FORMAT &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_COLOR_FORMAT) == 4u,
           "color format 4 (reserved): both give color_format, value 4");
    s = base;
    s.Eotf = HRX_EOTF_HLG;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_HDR && HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_NONE &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_HDR) == HRX_EOTF_HLG,
           "EOTF HLG: the signal check gives eotf 3, the frame layout is still computable");
    s = base;
    s.Width = 4098u;
    s.BitDepth = 30u;
    Check (HrxSignalUnsupported (&s) == HRX_UNSUPPORTED_WIDTH && HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_WIDTH,
           "width 4098 and 30-bit: width is judged first by both");
    s = base;
    s.Locked = 0u;
    Check (HrxFrameLayoutCompute (&s, &lay) == HRX_UNSUPPORTED_NOT_LOCKED &&
           strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_NOT_LOCKED), "locked") == 0 &&
           HrxUnsupportedValue (&s, HRX_UNSUPPORTED_NOT_LOCKED) == 0u,
           "not locked: the frame layout gives 'locked' (value 0)");
    for (r = 0u; r < HRX_UNSUPPORTED_COUNT; r++) {
      if (strcmp (HrxUnsupportedName (r), "unknown") == 0) {
        named = 0;
      }
    }
    Check (named != 0 && strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_COUNT), "unknown") == 0 &&
           strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_PIXEL_CLOCK), "pixel_clock") == 0,
           "every reason code has a field name; out-of-range codes give 'unknown'");
  }
}

// =====================================================================================================================
// 信号源属性（hrx_calc.h 的 HrxSignalSourceDecode）与交叉核对（HrxSignalCrossCheck）
// =====================================================================================================================
// 开发板实测：1920x1080p60 RGB 信号源，hrxdiag signal 的 14 个原始读数（先后两次读取相同）。AVI 的 PB0～PB4
// 是 1F 10 28 08 10：Y 0（RGB）、C 0、EC 0、Q 2（全范围）、VIC 16，校验和为 0。其后 16 个寄存器（AVI 的
// PB8～PB27、Audio 与 DRM 信息帧、HDCP、字符误码与解扰）开发板上还没有读过，取 0。
static const HRX_SIGNAL_RAW BoardRawSig1080 = {
  0x00000002u, 0x0000001Cu, 0x10000051u, 0x00009106u, 0x07800438u, 0x08980465u, 0x00300005u,
  0x00940024u, 0x01111020u, 0x00000011u, 0x00000D02u, 0x0828101Fu, 0x00000010u, 0x00000000u
};

// 写 AVI 的第 N 个包体字节（PB0～PB27）。
static void
SetAviPb (HRX_SIGNAL_RAW *Raw, uint32_t N, uint32_t Value)
{
  uint32_t *word;
  uint32_t shift = 8u * (N % 4u);

  switch (N / 4u) {
  case 0u: word = &Raw->AviPb3_0; break;
  case 1u: word = &Raw->AviPb7_4; break;
  case 2u: word = &Raw->AviPb11_8; break;
  case 3u: word = &Raw->AviPb15_12; break;
  case 4u: word = &Raw->AviPb19_16; break;
  case 5u: word = &Raw->AviPb23_20; break;
  default: word = &Raw->AviPb27_24; break;
  }
  *word = (*word & ~(0xFFu << shift)) | ((Value & 0xFFu) << shift);
}

// 重算 PB0，使 AVI 的校验和为 0。
static void
FixAviChecksum (HRX_SIGNAL_RAW *Raw)
{
  SetAviPb (Raw, 0u, 0u);
  SetAviPb (Raw, 0u, (0x100u - HrxAviChecksum (Raw)) & 0xFFu);
}

// 写 Audio 信息帧：版本 1、长度 10，PB1 = 编码类型 << 4 | 声道码，PB2 = 采样率码 << 2 | 样本位数码，PB4 = 声道分配。
static void
SetAudIf (HRX_SIGNAL_RAW *Raw, uint32_t Coding, uint32_t ChannelCode, uint32_t RateCode, uint32_t SizeCode,
          uint32_t Allocation)
{
  Raw->AudPh2_1 = HRX_AUDIF_VERSION | (HRX_AUDIF_LENGTH << 8);
  Raw->AudPb3_0 = (((Coding << 4) | ChannelCode) << 8) | (((RateCode << 2) | SizeCode) << 16);
  Raw->AudPb7_4 = Allocation;
}

// 解码一份读数并交叉核对（ACR 求出的采样率给 AcrRate）。
static void
DecodeAndCheck (const HRX_SIGNAL_RAW *Raw, uint32_t AcrRate, HRX_SIGNAL *Sig, HRX_SIGNAL_SOURCE *Src,
                HRX_SIG_XCHK *Xchk)
{
  HrxSignalDecode (Raw, Sig);
  HrxSignalSourceDecode (Raw, Src);
  HrxSignalCrossCheck (Sig, Src, AcrRate, Xchk);
}

void
TestSignalSource (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;
  HRX_SIGNAL_SOURCE src;
  HRX_SIG_XCHK x;
  RKG_DISP_EDID_MODE mode;
  uint32_t i, vic, found, same;

  Section ("signal source");

  // 开发板实测（BoardRawSig1080）：AVI 版本 2、长度 13、校验和 0，字段按 PB1～PB5 解出。
  DecodeAndCheck (&BoardRawSig1080, 0u, &sig, &src, &x);
  Check (HrxAviChecksum (&BoardRawSig1080) == 0u && HrxAviUsable (&BoardRawSig1080) == 1u &&
         src.AviState == HRX_IF_DECODED && src.AviVersion == 2u && src.AviLength == 13u && src.AviChecksum == 0u,
         "board 1080p (AVI PB0..PB4 1F 10 28 08 10): version 2, length 13, checksum 0 -> decoded");
  Check (src.AviY == 0u && src.AviC == 0u && src.AviEc == 0u && src.AviQ == HRX_RANGE_FULL && src.AviVic == 16u &&
         src.AviYq == 0u && src.AviCn == 0u && src.AviPr == 0u,
         "board 1080p: Y 0 (RGB), C 0, EC 0, Q 2 (full), VIC 16, YQ 0, CN 0, PR 0");
  Check (sig.Locked == 1u && sig.Width == 1920u && sig.Height == 1080u && sig.PixelClock == 148504000ull &&
         sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.QuantRange == HRX_RANGE_FULL &&
         sig.ChromaStandard == HRX_CHROMA_BT709 && sig.Eotf == HRX_EOTF_SDR && sig.AviVersion == 2u &&
         sig.Vic == 16u,
         "board 1080p: 1920x1080, 148504 kHz, RGB full range, BT.709 (RGB by height), EOTF SDR, AVI version 2");
  Check (x.Mismatch == 0u && x.Mask == 0u && x.VicCheck == HRX_VIC_CHECK_DONE && x.AudioNotPcm == 0u &&
         HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "board 1080p: VIC 16 agrees with 1920x1080, 2200x1125 and 148504 kHz; no mismatch; supported");
  Check (src.AudState == HRX_IF_ABSENT && src.DrmState == HRX_IF_ABSENT && src.Hdcp14 == HRX_HDCP14_OFF &&
         src.Hdcp2Selected == 0u && src.Hdcp2Decrypted == 0u && HrxHdcpActive (&src) == 0u &&
         src.CedCh0 == 0u && src.CedCh1 == 0u && src.CedCh2 == 0u && src.Scrambled == 0u &&
         src.DescramblerSync == 0u,
         "board 1080p (the 16 new registers read 0): audio and DRM info frames absent, HDCP off, no errors");

  // 开发板实测的另外三份读数：BoardRawDiag（1080p，AVI F7 00 20 08 10 40）与 720p 的两份（AVI 2B 10 28 08 04）。
  // 720p 的行总长在 1652 与 1648 之间交替（标准 1650），在 1% 的容差内，不算不一致。
  DecodeAndCheck (&BoardRawDiag, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_DECODED && src.AviVic == 16u && src.AviYq == 1u && x.Mismatch == 0u &&
         x.VicCheck == HRX_VIC_CHECK_DONE,
         "board 1080p (diag path): checksum 0, VIC 16 agrees, no mismatch");
  DecodeAndCheck (&BoardRaw720a, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_DECODED && src.AviVic == 4u && sig.HTotal == 1652u && sig.PixelClock == 74248000ull &&
         x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_DONE,
         "board 720p (h total 1652, 74248 kHz): VIC 4 agrees within the 1% total tolerance");
  DecodeAndCheck (&BoardRaw720b, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_DECODED && src.AviVic == 4u && sig.HTotal == 1648u && x.Mismatch == 0u,
         "board 720p (h total 1648, 74252 kHz): VIC 4 agrees");

  // VIC 表与 driver/dispout_edid.c 的表逐档相同（同一张 Linux 表抄出），档数也相同。
  same = 1u;
  for (i = 0u; i < (uint32_t)HRX_VIC_TIMING_COUNT; i++) {
    const HRX_VIC_TIMING *t = &HrxVicTimings[i];

    if (RkgDispEdidModeFromVic (t->Vic, &mode) == 0 || mode.HDisplay != t->HActive || mode.HTotal != t->HTotal ||
        mode.VDisplay != t->VActive || mode.VTotal != t->VTotal || mode.ClockKhz != t->ClockKhz ||
        mode.Interlaced != t->Interlaced || HrxVicLookup (t->Vic) != t) {
      same = 0u;
    }
  }
  found = 0u;
  for (vic = 1u; vic < 256u; vic++) {
    if (RkgDispEdidModeFromVic (vic, &mode) != 0) {
      found++;
    }
  }
  Check (same == 1u && found == (uint32_t)HRX_VIC_TIMING_COUNT && HRX_VIC_TIMING_COUNT == 100u,
         "the VIC table (100 entries) matches driver/dispout_edid.c entry by entry");

  // 尚未在开发板上读过的寄存器：按头文件把"看码流""无数据""保留"一类的取值各输入一遍。
  raw = BoardRawSig1080;
  SetAudIf (&raw, HRX_AUD_CODING_STREAM, 0u, 0u, 0u, 0u);
  HrxSignalSourceDecode (&raw, &src);
  Check (src.AudState == HRX_IF_DECODED && src.AudVersion == 1u && src.AudCodingType == HRX_AUD_CODING_STREAM &&
         src.AudChannels == 0u && src.AudSampleRate == 0u && src.AudSampleSize == 0u,
         "audio info frame with every field 'refer to stream header': decoded, channels 0, rate 0");
  same = 1u;
  for (i = 1u; i <= 7u; i++) {
    static const uint32_t rates[8] = { 0u, 32000u, 44100u, 48000u, 88200u, 96000u, 176400u, 192000u };

    if (HrxAudIfRateHz (i) != rates[i]) {
      same = 0u;
    }
  }
  Check (same == 1u && HrxAudIfRateHz (0u) == 0u && HrxAudIfRateHz (8u) == 0u,
         "audio sample rate codes 1..7 -> 32, 44.1, 48, 88.2, 96, 176.4, 192 kHz; 0 (stream) -> 0");
  raw.AudPh2_1 = 2u | (HRX_AUDIF_LENGTH << 8);
  HrxSignalSourceDecode (&raw, &src);
  Check (src.AudState == HRX_IF_UNKNOWN && src.AudVersion == 2u && src.AudCodingType == 0u && src.AudChannels == 0u,
         "audio info frame version 2 (unknown): fields not decoded");
  raw = BoardRawSig1080;
  raw.DrmPh2_1 = HRX_DRMIF_VERSION | (HRX_DRMIF_LENGTH << 8);
  raw.DrmPb3_0 = (4u << 8) | (1u << 16);   // EOTF 4（保留）、元数据类型 1（保留）
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.DrmState == HRX_IF_DECODED && src.DrmEotf == 4u && src.DrmMetadata == 1u && sig.Eotf == 4u &&
         HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_HDR,
         "DRM info frame with the reserved EOTF 4: not SDR -> unsupported (eotf 4)");
  raw.DrmPh2_1 = 2u | (HRX_DRMIF_LENGTH << 8);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.DrmState == HRX_IF_UNKNOWN && src.DrmEotf == 0u && sig.Eotf == HRX_EOTF_SDR,
         "DRM info frame version 2 (unknown): EOTF taken as SDR");
  raw = BoardRawSig1080;
  SetAviPb (&raw, 2u, 0xC0u | 0x28u);   // C 3（看 EC）
  SetAviPb (&raw, 3u, (7u << 4) | 0x08u);   // EC 7（保留）
  FixAviChecksum (&raw);
  raw.DmaStatus11 = (raw.DmaStatus11 & ~7u) | HRX_COLOR_FMT_444;
  SetAviPb (&raw, 1u, 0x10u | (HRX_COLOR_FMT_444 << 5));
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviC == 3u && src.AviEc == 7u && sig.ChromaStandard == HRX_CHROMA_BT709 && x.Mismatch == 0u,
         "4:4:4 with C 3 and the reserved EC 7: colorimetry by height (BT.709 for 1080)");

  // 色度按 C 与 EC 取（YCbCr 输入）；RGB 与 AVI 不能用时按高。
  Check (HrxSignalChroma (HRX_COLOR_FMT_444, 1080u, 1u, 1u, 0u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_422, 480u, 1u, 2u, 0u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_444, 1080u, 1u, 0u, 6u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_444, 480u, 1u, 0u, 6u) == HRX_CHROMA_BT601,
         "C 1 -> BT.601 at 1080, C 2 -> BT.709 at 480, C 0 (no data) -> by height");
  Check (HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 0u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 480u, 1u, 3u, 1u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 2u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 3u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 480u, 1u, 3u, 4u) == HRX_CHROMA_BT601 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 5u) == HRX_CHROMA_BT2020 &&
         HrxSignalChroma (HRX_COLOR_FMT_420, 2160u, 1u, 3u, 6u) == HRX_CHROMA_BT2020,
         "C 3: EC 0/2/3 -> BT.601, EC 1 -> BT.709, EC 4 (opRGB) -> by height, EC 5/6 -> BT.2020");
  Check (HrxSignalChroma (HRX_COLOR_FMT_RGB, 2160u, 1u, 3u, 6u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_444, 2160u, 0u, 3u, 6u) == HRX_CHROMA_BT709 &&
         HrxSignalChroma (HRX_COLOR_FMT_444, 576u, 0u, 2u, 0u) == HRX_CHROMA_BT601,
         "RGB input or an unusable AVI: by height regardless of C and EC");

  // HDCP 1.4 的四种状态与 HDCP 2。
  raw = BoardRawSig1080;
  raw.Hdcp14Status = 0u;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_OFF && HrxHdcpActive (&src) == 0u, "HDCP 1.4 state 0 -> off, picture not encrypted");
  raw.Hdcp14Status = 1u;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_AUTHENTICATING && HrxHdcpActive (&src) == 1u,
         "HDCP 1.4 state 1 -> authenticating (encrypted)");
  raw.Hdcp14Status = 2u | HRX_CTRL_HDCP14_DECRYPT_ON;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_AUTHENTICATED && HrxHdcpActive (&src) == 1u,
         "HDCP 1.4 state 2 with decryption on -> authenticated (encrypted)");
  raw.Hdcp14Status = 3u | HRX_CTRL_HDCP14_DECRYPT_ON;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_AUTHENTICATED, "HDCP 1.4 state 3 with decryption on -> authenticated");
  raw.Hdcp14Status = 3u;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp14 == HRX_HDCP14_FAILED && HrxHdcpActive (&src) == 0u,
         "HDCP 1.4 state 3 with decryption off -> failed (picture not encrypted)");
  raw.Hdcp14Status = 0u;
  raw.Hdcp2Status = HRX_CTRL_HDCP2_TYPE_SEL | HRX_CTRL_HDCP2_DECRYPTED;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.Hdcp2Selected == 1u && src.Hdcp2Decrypted == 1u && HrxHdcpActive (&src) == 1u,
         "HDCP 2 selected and decrypted -> encrypted");

  // 字符误码计数与解扰状态：每个通道 15 位。
  raw = BoardRawSig1080;
  raw.CedDynStatus1 = 0xFFFF0012u;
  raw.CedDynStatus2 = 0x80000034u;
  raw.DescrandStatus = HRX_CTRL_DESCRAND_SCRAMBLED | HRX_CTRL_DESCRAND_SYNC;
  HrxSignalSourceDecode (&raw, &src);
  Check (src.CedCh0 == 0x12u && src.CedCh1 == 0x7FFFu && src.CedCh2 == 0x34u && src.Scrambled == 1u &&
         src.DescramblerSync == 1u,
         "CED counts take 15 bits per channel; scrambling detected and the descrambler synchronised");
}

void
TestSignalCrossCheck (void)
{
  HRX_SIGNAL_RAW raw;
  HRX_SIGNAL sig;
  HRX_SIGNAL_SOURCE src;
  HRX_SIG_XCHK x;
  SignalInput in;

  Section ("signal xchk");

  // 4:2:2 + BT.2020 + PQ：EOTF 先于色度判，原因是 eotf。
  in = Sig1080p5994;
  in.Format = HRX_COLOR_FMT_422;
  BuildRaw (&in, &raw);
  SetAviPb (&raw, 2u, 0xC0u | 0x28u);   // C 3（看 EC）、M 2、R 8
  SetAviPb (&raw, 3u, 6u << 4);          // EC 6（BT.2020）
  FixAviChecksum (&raw);
  raw.DrmPh2_1 = HRX_DRMIF_VERSION | (HRX_DRMIF_LENGTH << 8);
  raw.DrmPb3_0 = HRX_EOTF_PQ << 8;       // PB1 = EOTF 2（PQ），PB2 = 元数据类型 0
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (sig.ColorFormat == HRX_COLOR_FMT_422 && sig.ChromaStandard == HRX_CHROMA_BT2020 && sig.Eotf == HRX_EOTF_PQ &&
         src.AviY == HRX_COLOR_FMT_422 && src.AviC == 3u && src.AviEc == 6u && src.DrmState == HRX_IF_DECODED &&
         src.DrmEotf == HRX_EOTF_PQ && src.DrmMetadata == 0u,
         "4:2:2 + BT.2020 + PQ: Y 1, C 3, EC 6 -> BT.2020; DRM EOTF 2 -> PQ");
  Check (HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_HDR &&
         strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_HDR), "eotf") == 0 &&
         HrxUnsupportedValue (&sig, HRX_UNSUPPORTED_HDR) == HRX_EOTF_PQ,
         "4:2:2 + BT.2020 + PQ -> unsupported (eotf 2): EOTF is judged before the colorimetry");
  Check (x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_DONE,
         "4:2:2 + BT.2020 + PQ: AVI Y agrees with DMA_STATUS11, VIC 16 agrees with the timing");
  raw.DrmPh2_1 = 0u;
  raw.DrmPb3_0 = 0u;
  HrxSignalDecode (&raw, &sig);
  Check (sig.Eotf == HRX_EOTF_SDR && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_COLORIMETRY &&
         strcmp (HrxUnsupportedName (HRX_UNSUPPORTED_COLORIMETRY), "colorimetry") == 0 &&
         HrxUnsupportedValue (&sig, HRX_UNSUPPORTED_COLORIMETRY) == HRX_CHROMA_BT2020,
         "4:2:2 + BT.2020 without a DRM info frame (SDR) -> unsupported (colorimetry 2)");
  SetAviPb (&raw, 3u, 5u << 4);          // EC 5（BT.2020 恒定亮度）
  FixAviChecksum (&raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ChromaStandard == HRX_CHROMA_BT2020, "EC 5 (BT.2020 constant luminance) is BT.2020 as well");
  in.Format = HRX_COLOR_FMT_RGB;
  BuildRaw (&in, &raw);
  SetAviPb (&raw, 2u, 0xC0u | 0x28u);
  SetAviPb (&raw, 3u, 6u << 4);
  FixAviChecksum (&raw);
  HrxSignalDecode (&raw, &sig);
  Check (sig.ChromaStandard == HRX_CHROMA_BT709 && HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "RGB with C 3 / EC 6: colorimetry by height, supported (only YCbCr BT.2020 is rejected)");

  // AVI 缺失（开发板实测的 1080p 读数去掉 PH2_1）：按缺省取值，VIC 不核。
  raw = BoardRawSig1080;
  raw.AviPh2_1 = 0u;
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_ABSENT && src.AviVic == 0u && sig.AviVersion == 0u &&
         sig.QuantRange == HRX_RANGE_LIMITED && sig.ChromaStandard == HRX_CHROMA_BT709 &&
         x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NO_AVI,
         "AVI absent: Q ignored (RGB by VIC 16 -> limited), BT.709 by height, VIC not checked, no mismatch");

  // AVI 版本 3 与 4：字节布局未查到，不解码，按缺失取缺省值（校验和照样算，为 0）。
  raw = BoardRawSig1080;
  raw.AviPh2_1 = 3u | (13u << 8);
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_UNKNOWN && src.AviVersion == 3u && src.AviChecksum == 0u && src.AviVic == 0u &&
         sig.AviVersion == 3u && sig.QuantRange == HRX_RANGE_LIMITED && x.Mismatch == 0u &&
         x.VicCheck == HRX_VIC_CHECK_NO_AVI,
         "AVI version 3 (length 13, checksum 0): not decoded, defaults used, no mismatch");
  raw.AviPh2_1 = 4u | (14u << 8);
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_UNKNOWN && src.AviVersion == 4u && src.AviLength == 14u && sig.AviVersion == 4u &&
         x.VicCheck == HRX_VIC_CHECK_NO_AVI,
         "AVI version 4 (length 14): not decoded");

  // 校验和错（开发板实测的 1080p 读数，PB0 加 1）：字段不用，交叉核对记一项。
  raw = BoardRawSig1080;
  SetAviPb (&raw, 0u, 0x20u);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviState == HRX_IF_BAD_CHECKSUM && src.AviChecksum == 1u && HrxAviUsable (&raw) == 0u &&
         sig.QuantRange == HRX_RANGE_LIMITED,
         "AVI checksum 1: bad checksum, Q 2 not used (RGB by VIC 16 -> limited)");
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_AVI_CHECKSUM) && x.Want[HRX_XCHK_AVI_CHECKSUM] == 0u &&
         x.Got[HRX_XCHK_AVI_CHECKSUM] == 1u && x.VicCheck == HRX_VIC_CHECK_NO_AVI &&
         strcmp (HrxXchkObj (HRX_XCHK_AVI_CHECKSUM), "avi") == 0 &&
         strcmp (HrxXchkField (HRX_XCHK_AVI_CHECKSUM), "checksum") == 0,
         "AVI checksum 1: one mismatch {obj=avi field=checksum want=0 got=1}, VIC not checked");

  // VIC 与时序不符。
  raw = BoardRawSig1080;
  SetAviPb (&raw, 4u, 4u);              // VIC 4（1280x720p60）写在 1080p 上
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.VicCheck == HRX_VIC_CHECK_DONE && x.Mismatch == 5u &&
         x.Mask == ((1u << HRX_XCHK_VIC_WIDTH) | (1u << HRX_XCHK_VIC_HEIGHT) | (1u << HRX_XCHK_VIC_HTOTAL) |
                    (1u << HRX_XCHK_VIC_VTOTAL) | (1u << HRX_XCHK_VIC_CLOCK)) &&
         x.Want[HRX_XCHK_VIC_WIDTH] == 1280u && x.Got[HRX_XCHK_VIC_WIDTH] == 1920u &&
         x.Want[HRX_XCHK_VIC_VTOTAL] == 750u && x.Got[HRX_XCHK_VIC_VTOTAL] == 1125u &&
         x.Want[HRX_XCHK_VIC_CLOCK] == 74250u && x.Got[HRX_XCHK_VIC_CLOCK] == 148504u,
         "VIC 4 on the board 1080p reading: width, height, h/v total and pixel clock disagree");
  SetAviPb (&raw, 4u, 34u);             // VIC 34（1080p30，74.25 MHz）写在 148.5 MHz 上
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_VIC_CLOCK) && x.Want[HRX_XCHK_VIC_CLOCK] == 74250u &&
         x.Got[HRX_XCHK_VIC_CLOCK] == 148504u && strcmp (HrxXchkObj (HRX_XCHK_VIC_CLOCK), "vic") == 0 &&
         strcmp (HrxXchkField (HRX_XCHK_VIC_CLOCK), "pixel_clock_khz") == 0,
         "VIC 34 at 148504 kHz: same totals as VIC 16, the clock is nearer VIC 16 -> {vic pixel_clock_khz 74250 148504}");
  SetAviPb (&raw, 4u, 0u);
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NO_VIC, "VIC 0: not a CTA timing, not checked");
  SetAviPb (&raw, 4u, 120u);
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NOT_IN_TABLE, "VIC 120: not in the table, not checked");
  SetAviPb (&raw, 4u, 16u);
  SetAviPb (&raw, 5u, 1u);              // PR 1（像素重复一次）
  FixAviChecksum (&raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (src.AviPr == 1u && x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_REPEAT,
         "PR 1: whether the measured width includes the repetition is unknown, VIC not checked");
  in = Sig1080i;
  in.Vic = 5u;
  BuildRaw (&in, &raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_DONE, "1080i with VIC 5: width, height, scan, h total agree");
  in.Vic = 20u;
  BuildRaw (&in, &raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_VIC_HTOTAL) && x.Want[HRX_XCHK_VIC_HTOTAL] == 2640u &&
         x.Got[HRX_XCHK_VIC_HTOTAL] == 2200u,
         "1080i60 timing with VIC 20 (1080i50): h total 2640 vs 2200; v total and clock not checked when interlaced");
  in = Sig1080p5994;
  in.Vic = 5u;
  BuildRaw (&in, &raw);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check ((x.Mask & (1u << HRX_XCHK_VIC_SCAN)) != 0u && x.Want[HRX_XCHK_VIC_SCAN] == 1u && x.Got[HRX_XCHK_VIC_SCAN] == 0u,
         "progressive 1080p with VIC 5 (1080i): {vic interlaced want 1 got 0}");

  // AVI 的 Y 与 DMA_STATUS11 的色彩格式不符（以开发板实测的 1080p 读数为底，DMA_STATUS11 取 4:4:4，AVI 写 RGB）。
  raw = BoardRawSig1080;
  raw.DmaStatus11 = (raw.DmaStatus11 & ~7u) | HRX_COLOR_FMT_444;
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_AVI_Y) && x.Want[HRX_XCHK_AVI_Y] == HRX_COLOR_FMT_444 &&
         x.Got[HRX_XCHK_AVI_Y] == HRX_COLOR_FMT_RGB,
         "DMA_STATUS11 4:4:4 but AVI Y 0: {avi y want 2 got 0}");

  // DVI：没有信息帧，包寄存器里的旧内容（校验和错的 AVI、PQ 的 DRM）一概不用、不核。
  in = Sig1080p5994;
  in.Dvi = 1u;
  BuildRaw (&in, &raw);
  raw.AviPh2_1 = HRX_AVIIF_VERSION | (HRX_AVIIF_LENGTH << 8);
  raw.AviPb3_0 |= 0x55u;
  raw.DrmPh2_1 = HRX_DRMIF_VERSION | (HRX_DRMIF_LENGTH << 8);
  raw.DrmPb3_0 = HRX_EOTF_PQ << 8;
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (sig.DviMode == 1u && sig.Eotf == HRX_EOTF_SDR && sig.QuantRange == HRX_RANGE_FULL &&
         HrxAviUsable (&raw) == 0u && x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NO_AVI &&
         HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE,
         "DVI: stale AVI and DRM registers ignored (SDR, RGB full), no cross-check, supported");

  // 未锁定：整个交叉核对不做（时序没有意义）。
  raw = BoardRawSig1080;
  raw.CmuStatus = 0u;
  SetAviPb (&raw, 0u, 0x20u);
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (sig.Locked == 0u && x.Mismatch == 0u && x.VicCheck == HRX_VIC_CHECK_NOT_LOCKED,
         "not locked: no cross-check even with a bad AVI checksum");

  // Audio 信息帧：8 声道 LPCM 48 kHz（声道码 7，分配 0x13）；ACR 48000 一致，声道数多于 EDID 的 2。
  raw = BoardRawSig1080;
  SetAudIf (&raw, HRX_AUD_CODING_PCM, 7u, 3u, 1u, 0x13u);
  DecodeAndCheck (&raw, 48000u, &sig, &src, &x);
  Check (src.AudState == HRX_IF_DECODED && src.AudCodingType == HRX_AUD_CODING_PCM && src.AudChannels == 8u &&
         src.AudSampleRate == 48000u && src.AudSampleSize == 1u && src.AudAllocation == 0x13u,
         "audio info frame 8-channel LPCM 48 kHz 16-bit, allocation 0x13: decoded");
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_AUD_CHANNELS) && x.Want[HRX_XCHK_AUD_CHANNELS] == 2u &&
         x.Got[HRX_XCHK_AUD_CHANNELS] == 8u && x.AudioNotPcm == 0u &&
         strcmp (HrxXchkObj (HRX_XCHK_AUD_CHANNELS), "audio_if") == 0,
         "8 channels: {audio_if channels want 2 got 8}; the EDID declares 2-channel LPCM only");
  // 2 声道 LPCM 44.1 kHz，ACR 求出 48000：采样率不一致；ACR 没有读数时不核。
  SetAudIf (&raw, HRX_AUD_CODING_PCM, 1u, 2u, 1u, 0u);
  DecodeAndCheck (&raw, 48000u, &sig, &src, &x);
  Check (x.Mismatch == 1u && x.Mask == (1u << HRX_XCHK_AUD_RATE) && x.Want[HRX_XCHK_AUD_RATE] == 48000u &&
         x.Got[HRX_XCHK_AUD_RATE] == 44100u,
         "info frame 44.1 kHz, ACR 48 kHz: {audio_if sample_rate want 48000 got 44100}");
  DecodeAndCheck (&raw, 0u, &sig, &src, &x);
  Check (x.Mismatch == 0u, "no ACR rate: the sample rate is not checked");
  // AC-3（编码类型 2）：不是 PCM，置 AudioNotPcm；"看码流"（0）不核。
  SetAudIf (&raw, HRX_AUD_CODING_AC3, 1u, 0u, 0u, 0u);
  DecodeAndCheck (&raw, 48000u, &sig, &src, &x);
  Check (src.AudCodingType == HRX_AUD_CODING_AC3 && x.AudioNotPcm == 1u && x.Mismatch == 1u &&
         x.Mask == (1u << HRX_XCHK_AUD_CODING) && x.Want[HRX_XCHK_AUD_CODING] == HRX_AUD_CODING_PCM &&
         x.Got[HRX_XCHK_AUD_CODING] == HRX_AUD_CODING_AC3,
         "AC-3: {audio_if coding_type want 1 got 2}, AudioNotPcm set");
  SetAudIf (&raw, HRX_AUD_CODING_STREAM, 0u, 0u, 0u, 0u);
  DecodeAndCheck (&raw, 48000u, &sig, &src, &x);
  Check (x.Mismatch == 0u && x.AudioNotPcm == 0u, "coding type 0 (refer to stream header): not checked");

  // 字段名表：每项都有名字，越界为 unknown。
  Check (strcmp (HrxXchkField (HRX_XCHK_AUD_RATE), "sample_rate") == 0 &&
         strcmp (HrxXchkField (HRX_XCHK_AUD_CODING), "coding_type") == 0 &&
         strcmp (HrxXchkField (HRX_XCHK_COUNT), "unknown") == 0 && strcmp (HrxXchkObj (HRX_XCHK_COUNT), "unknown") == 0,
         "cross-check field names; out-of-range items give 'unknown'");

  // TMDS 时钟为 0 的时长（代码 6、7 区分信号源睡着与锁不上）。
  Check (HrxTmdsZeroSince (0u, 0u, 5000u) == 5000u && HrxTmdsZeroSince (5000u, 0u, 6000u) == 5000u &&
         HrxTmdsZeroSince (5000u, 37126u, 7000u) == 0u && HrxTmdsZeroSince (0u, 0u, 0u) == 1u,
         "TMDS zero since: set on the first zero reading, kept while zero, cleared by a non-zero reading (37126)");
  Check (HrxTmdsZeroMs (5000u, 7500u) == 2500u && HrxTmdsZeroMs (0u, 7500u) == 0u &&
         HrxTmdsZeroMs (0xFFFFFF00u, 0x100u) == 0x200u,
         "TMDS zero duration: 2500 ms; 0 when the clock is present; survives the 32-bit wrap");
}

