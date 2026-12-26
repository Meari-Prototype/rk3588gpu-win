// test_pin.c：hosttest_hrx 的用例之一，覆盖采集引脚——最近一秒的交帧读数、过滤器的模式表与交集、引脚处理
//   函数的判定。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-AVS-FLT（过滤器的模式表与交集，hrx_calc.h 的 HrxModeTableBuild、
//   HrxModeIntersect 与 HrxModeImageBytes）：模式数与顺序按 avstream/design.md 的
//   "数据范围"（第 0 档 13 个、第 1 档 15 个，当前信号排第一且与表中的模式不重复）；
//   帧间隔的容差按设计的 ±0.5%（60 档 165 833～167 668、50 档 199 000～201 000、
//   30 档 331 666～335 335、25 档 398 000～402 000、24 档 414 583～419 169，标称值
//   166 667、200 000、333 333、400 000、416 667）。交集与 biSizeImage（紧密排列）
//   逐项核对：NV12 1920×1080 间隔 166 667 接受、间隔 200 000 对 1080p60 档拒绝、
//   不在三种子类型之内的码拒绝、宽 1919 拒绝、间隔 0 取模式的标称值。数据范围个数
//   是模式数 × 3（13 × 3 = 39），前三个子类型依次 NV12、YUY2、RGB32（顺序常量核对）。
//   真实输入：开发板实测的 1080p 读数（BoardRawDiag）与 720p 读数（BoardRaw720a）
//   解码出的信号描述——1080p 的实测帧间隔 166 662 落在 60 档内，替换该档并保留范围。
// - HRX-CAP-AVS-PIN（引脚处理函数的判定，hrx_calc.h 的 HrxPinInputReady、
//   HrxPinGenerationChanged、HrxPinStride 与 HrxPinFrameAction）：输入画面能否交出按
//   avstream/design.md 的"引脚与帧交付"——未锁定、不受支持或锁定不足 1 秒交无信号帧
//   （HRX_PIN_LOCK_STABLE_100NS 是 1 秒），连续锁定 1 秒以上才从黑色切到输入画面；一个领先
//   边沿的处置按"处理函数"第 2～5 步（"可能不完整"的归还并计丢帧继续取、锁定不足 1 秒的
//   归还并计丢帧交黑帧、可交出的转换交出、节拍到期的黑帧只在无画面可交时写、其余 PENDING）。
//   行距固定为协商格式的紧密值，lSurfacePitch 的 0、正负短值与补齐值都夹到同一结果；
//   同引脚 720p→1080p 的映射表分开核对实际容量与需要量，扩容失败保留旧表，成功后才替换。
//   代号变化判定
//   （持有与当前不同）。真实输入：开发板实测的 1080p 读数（BoardRawDiag）与 720p 读数
//   （BoardRaw720a）解码出的信号描述。
#include "hosttest_hrx.h"

// =====================================================================================================================
// 最近一秒的交帧读数（hrx_calc.h 的 HrxPinRateRecord、HrxPinRateRunTotal、HrxPinRateCentiFps）
// =====================================================================================================================
void
TestPinRate (void)
{
  HRX_PIN_RATE_WINDOW w;
  HRX_PIN_RATE_REPORT r;
  uint64_t t;
  uint32_t i;
  uint32_t reports = 0u;
  uint32_t lastFps = 0u;

  Section("pin rate");
  // 开发板实测：Edge 一轮 delivered 7752 用了 310.40 s → 24.97 帧每秒。
  Check(HrxPinRateCentiFps(7752u, 3104000000ull) == 2497u, "7752 frames in 310.40 s: 24.97 fps (board)");
  Check(HrxPinRateCentiFps(0u, 0ull) == 0u, "zero elapsed: 0");
  // 开发板实测的帧间隔 166 662（100 ns）：一秒的窗口结算 60 个间隔、60.00 fps。
  HrxPinRateReset(&w);
  t = 5000000000ull;
  // 一窗在第 61 个间隔（10 166 382 ≥ 10 000 000）结算，第二窗从那一刻起再过 61 个间隔：共 123 个样本。
  for (i = 0u; i <= 122u; i++) {
    if (HrxPinRateRecord(&w, t, 1u, 1747u + (i % 3u), 0u, 0u, &r) != 0u) {
      reports++;
      lastFps = r.CentiFps;
    }
    t += 166662ull;
  }
  Check(reports == 2u && lastFps == 6000u && r.Samples == 61u && r.Input == 61u && r.ConvMaxUs == 1749u,
        "1080p60 frames (interval 166662): a report per second, 60.00 fps, conversion max 1749 us");
  HrxPinRateRunTotal(&w, &r);
  Check(r.Samples == 122u && r.Input == 123u && r.Elapsed == 122ull * 166662ull && r.CentiFps == 6000u,
        "run total: 122 samples after the first, 123 input frames, 60.00 fps");
  // 丢帧与 FIFO 上溢的增量；FIFO 计数在 DMA 重开时清零（小于基准按从 0 起算）。
  HrxPinRateReset(&w);
  (void)HrxPinRateRecord(&w, 1000ull, 0u, 0u, 5u, 77u, &r);   // 开发板实测 fifo overflow 77
  Check(HrxPinRateRecord(&w, 1000ull + HRX_PIN_RATE_WINDOW_100NS, 1u, 900u, 7u, 80u, &r) == 1u &&
        r.Dropped == 2u && r.FifoOverflow == 3u && r.Samples == 1u && r.Input == 1u,
        "window deltas: dropped 7 - 5 = 2, fifo overflow 80 - 77 = 3");
  Check(HrxPinRateRecord(&w, 1000ull + 2u * HRX_PIN_RATE_WINDOW_100NS, 0u, 0u, 7u, 4u, &r) == 1u &&
        r.FifoOverflow == 4u && r.Input == 0u,
        "fifo counter reset by a DMA restart (4 < 80): counted from 0");
  // 黑帧（无信号节拍，开发板实测 25 帧每秒交不上时的另一种可能）：样本计入、输入画面不计入。
  HrxPinRateReset(&w);
  t = 1ull;
  for (i = 0u; i <= 25u; i++) {
    (void)HrxPinRateRecord(&w, t, 0u, 0u, 0u, 0u, &r);
    t += 400000ull;
  }
  Check(r.Samples == 25u && r.Input == 0u && r.CentiFps == 2500u, "25 black samples per second: 25.00 fps, input 0");
}

// =====================================================================================================================
// 过滤器的模式表与交集（HRX-CAP-AVS-FLT，hrx_calc.h 的 HrxModeTableBuild、HrxModeIntersect、
// HrxModeImageBytes）。期望值按 avstream/design.md 的"数据范围"（EDID 两档声明的模式表、
// 当前信号排第一且与表中的模式不重复）与 ±0.5% 的帧间隔容差逐项算出（见文件头的组说明）。
// =====================================================================================================================

// 构造一份信号描述：只填模式表用到的字段（锁定、宽高、帧率、位深、色彩格式与
// "支持"判定用的像素时钟）。
static void
MakeModeSig (HRX_SIGNAL *s, unsigned locked, unsigned w, unsigned h,
             unsigned long long num, unsigned long long den)
{
  memset (s, 0, sizeof (*s));
  s->Locked = locked;
  s->Width = w;
  s->Height = h;
  s->BitDepth = 24u;
  s->ColorFormat = HRX_COLOR_FMT_RGB;
  s->PixelClock = 148500000ull;
  s->FrameNum = num;
  s->FrameDen = den;
}

void
TestFilterModes (void)
{
  HRX_SIGNAL      sig;
  HRX_MODE_TABLE  table;
  HRX_MODE_MATCH  match;

  Section ("filter modes");

  // 子类型的顺序常量：数据范围按模式 × 三种子类型生成，前三个依次 NV12、YUY2、RGB32；
  // 13 个模式的第 0 档生成 39 个数据范围。三个码与格式转换的输出码同值（hrx_filter.c
  // 里有 C_ASSERT，这里同样锁定）。
  Check (HRX_MODE_FMT_NV12 == 0u && HRX_MODE_FMT_YUY2 == 1u && HRX_MODE_FMT_RGB32 == 2u,
         "subtype order is NV12, YUY2, RGB32 (codes 0, 1, 2)");
  Check (HRX_MODE_FMT_NV12 == HRX_CONV_OUT_NV12 && HRX_MODE_FMT_YUY2 == HRX_CONV_OUT_YUY2 &&
         HRX_MODE_FMT_RGB32 == HRX_CONV_OUT_RGB32,
         "the mode subtypes and the conversion output formats use the same codes");

  // 未锁定（设想值）：只有 EDID 第 0 档声明的 13 个模式，第一项 1920×1080 60 Hz。
  memset (&sig, 0, sizeof (sig));
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u,
         "profile 0, unlocked: 13 modes");
  Check (table.Mode[0].Width == 1920u && table.Mode[0].Height == 1080u &&
         table.Mode[0].AvgTimePerFrame == 166667ull &&
         table.Mode[0].MinFrameInterval == 165833ull &&
         table.Mode[0].MaxFrameInterval == 167668ull,
         "mode 0 is 1920x1080 60 Hz, interval 166667, range 165833..167668 (60 and 59.94)");

  // 五个帧间隔档的容差与标称值（1080p 的 60、50、30、25、24 五行）。
  Check (table.Mode[1].Width == 1920u && table.Mode[1].AvgTimePerFrame == 200000ull &&
         table.Mode[1].MinFrameInterval == 199000ull &&
         table.Mode[1].MaxFrameInterval == 201000ull,
         "1080p50: interval 200000, range 199000..201000 (single 50 Hz)");
  Check (table.Mode[2].AvgTimePerFrame == 333333ull &&
         table.Mode[2].MinFrameInterval == 331666ull &&
         table.Mode[2].MaxFrameInterval == 335335ull,
         "1080p30: interval 333333, range 331666..335335 (30 and 29.97)");
  Check (table.Mode[3].AvgTimePerFrame == 400000ull &&
         table.Mode[3].MinFrameInterval == 398000ull &&
         table.Mode[3].MaxFrameInterval == 402000ull,
         "1080p25: interval 400000, range 398000..402000 (single 25 Hz)");
  Check (table.Mode[4].AvgTimePerFrame == 416667ull &&
         table.Mode[4].MinFrameInterval == 414583ull &&
         table.Mode[4].MaxFrameInterval == 419169ull,
         "1080p24: interval 416667, range 414583..419169 (24 and 23.976)");
  Check (table.Mode[5].Width == 1280u && table.Mode[5].Height == 720u &&
         table.Mode[5].AvgTimePerFrame == 166667ull,
         "mode 5 is 1280x720 60 Hz");
  Check (table.Mode[12].Width == 640u && table.Mode[12].Height == 480u,
         "mode 12 is 640x480 60 Hz (the last of profile 0)");

  // EDID 第 1 档：3840×2160 另加 60 与 50 Hz，共 15 个模式。
  Check (HrxModeTableBuild (&sig, 1u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 15u,
         "profile 1: 15 modes");
  Check (table.Mode[7].Width == 3840u && table.Mode[7].Height == 2160u &&
         table.Mode[7].AvgTimePerFrame == 166667ull &&
         table.Mode[8].Width == 3840u && table.Mode[8].AvgTimePerFrame == 200000ull,
         "profile 1 adds 4K 60 Hz and 50 Hz (modes 7 and 8)");

  // 真实输入：开发板实测的 1080p 读数（BoardRawDiag，事实第 3 条）解码出的信号描述。
  // 实测帧间隔 166 662 落在 60 档的容差范围内：当前信号排第一（实测帧率），替换 60 档
  // 并保留该档的范围，模式数不变。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.Locked == 1u && sig.FrameNum == 148504ull && sig.FrameDen == 2475ull,
         "board reading decodes to the frame rate 148504/2475 (60.002 Hz, the real input)");
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u,
         "profile 0, board signal: still 13 modes (the 60 Hz entry is replaced, not added)");
  Check (table.Mode[0].Width == 1920u && table.Mode[0].Height == 1080u &&
         table.Mode[0].AvgTimePerFrame == 166662ull,
         "mode 0 is the board signal: 1920x1080 with the measured interval 166662");
  Check (table.Mode[0].MinFrameInterval == 165833ull &&
         table.Mode[0].MaxFrameInterval == 167668ull,
         "the replaced entry keeps the 60 Hz range 165833..167668");
  Check (table.Mode[1].AvgTimePerFrame == 200000ull,
         "mode 1 is back to 1080p50 (interval 200000): no duplicate 1080p 60 Hz entry");

  // 隔行（设想值）：FrameNum/FrameDen 是场率，一帧含两场，HrxModeTableBuild 的
  // AvgTimePerFrame 与范围都按交帧率（场率 ÷ 2）算。1080i50 的交帧间隔 40000 µs
  //（400000 个 100 ns）落在 1080p25 档的容差内：替换那一档、保留 25 Hz 的范围，
  // 模式数仍是 13。
  MakeModeSig (&sig, 1u, 1920u, 1080u, 50u, 1u);
  sig.Interlaced = 1u;
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u,
         "interlaced 1080i50 (field rate 50/1): 13 modes (the 1080p25 entry is replaced)");
  Check (table.Mode[0].Width == 1920u && table.Mode[0].Height == 1080u &&
         table.Mode[0].AvgTimePerFrame == 400000ull &&
         table.Mode[0].MinFrameInterval == 398000ull &&
         table.Mode[0].MaxFrameInterval == 402000ull,
         "1080i50 delivers frames at 25 Hz: interval 400000 (40000 us), range 398000..402000");
  Check (table.Mode[1].AvgTimePerFrame == 166667ull &&
         table.Mode[4].AvgTimePerFrame == 416667ull,
         "the 1080p 60, 50, 30 and 24 Hz entries follow the 1080i50 signal (25 Hz was replaced)");

  // 480i60（设想值）：交帧率 30 Hz，交帧间隔 333333（33333 µs）；表中的 720×480 60 Hz
  // 档的帧间隔是逐行的 166667，不含它，因此自成一档排第一，共 14 个模式；范围按
  // 交帧间隔 ±0.5%（331666..335000）。
  MakeModeSig (&sig, 1u, 720u, 480u, 60u, 1u);
  sig.Interlaced = 1u;
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 14u,
         "interlaced 480i60: 14 modes (its own entry, the 720x480 progressive entry does not match)");
  Check (table.Mode[0].Width == 720u && table.Mode[0].Height == 480u &&
         table.Mode[0].AvgTimePerFrame == 333333ull &&
         table.Mode[0].MinFrameInterval == 331666ull &&
         table.Mode[0].MaxFrameInterval == 335000ull,
         "480i60 delivers frames at 30 Hz: interval 333333, range 331666..335000");

  // 真实输入：开发板实测的 720p 读数（BoardRaw720a）。实测帧率落在 60 档内：同样替换
  // 第一行并保留范围（标称值按实测帧率四舍五入，公式由上面的整值核对锁定）。
  HrxSignalDecode (&BoardRaw720a, &sig);
  Check (sig.Locked == 1u && sig.Width == 1280u && sig.Height == 720u,
         "board 720p reading decodes to 1280x720 (the real input)");
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u &&
         table.Mode[0].Width == 1280u && table.Mode[0].Height == 720u &&
         table.Mode[0].AvgTimePerFrame == HrxModeIntervalRound (sig.FrameNum, sig.FrameDen) &&
         table.Mode[0].MinFrameInterval == 165833ull &&
         table.Mode[0].MaxFrameInterval == 167668ull,
         "board 720p replaces the 60 Hz entry and keeps its range (interval within 0.5%)");

  // 支持但不在 EDID 表里的信号（1024×768 60 Hz，设想值）：排第一，范围按实测值 ±0.5%
  //（没有配对的低场频，上限按它自己的间隔 × 1.005：166 666.67 × 1.005 = 167 500）。
  MakeModeSig (&sig, 1u, 1024u, 768u, 60u, 1u);
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 14u &&
         table.Mode[0].Width == 1024u && table.Mode[0].Height == 768u &&
         table.Mode[0].AvgTimePerFrame == 166667ull &&
         table.Mode[0].MinFrameInterval == 165833ull &&
         table.Mode[0].MaxFrameInterval == 167500ull,
         "a supported signal outside the EDID table (1024x768 60) is prepended with its own 0.5% range");
  Check (table.Mode[1].Width == 1920u && table.Mode[1].AvgTimePerFrame == 166667ull,
         "the EDID modes follow the current signal (mode 1 is 1080p60)");

  // 不支持的信号（宽大于 4096）不进表：只有 EDID 的 13 个。
  MakeModeSig (&sig, 1u, 4200u, 1080u, 60u, 1u);
  Check (HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 13u && table.Mode[0].Width == 1920u,
         "an unsupported signal (width 4200) is not added");

  // 档位 1（EDID 15 个模式）加表外的受支持信号：另插一行共 16 个，正好是上限之内，
  // 过滤器照常建立（hrx_filter.c 的 Create 按同一上限传 HRX_MODE_MAX）。
  MakeModeSig (&sig, 1u, 1024u, 768u, 60u, 1u);
  Check (HRX_MODE_MAX == 16u &&
         HrxModeTableBuild (&sig, 1u, &table, HRX_MODE_MAX) == HRX_MODE_TABLE_OK &&
         table.Count == 16u &&
         table.Mode[0].Width == 1024u && table.Mode[1].Width == 1920u,
         "profile 1 plus an out-of-table signal: 16 modes (the maximum), filter create succeeds");

  // 容量不足：Max 放不下生成的模式数时返回 SPACE。
  MakeModeSig (&sig, 0u, 0u, 0u, 0u, 1u);
  Check (HrxModeTableBuild (&sig, 0u, &table, 12u) == HRX_MODE_TABLE_SPACE,
         "a table of 12 entries cannot hold profile 0's 13 modes");

  // biSizeImage（紧密排列）：1920×1080 与 1280×720 的三种输出。
  Check (HrxModeImageBytes (HRX_MODE_FMT_NV12, 1920u, 1080u) == 3110400u &&
         HrxModeImageBytes (HRX_MODE_FMT_YUY2, 1920u, 1080u) == 4147200u &&
         HrxModeImageBytes (HRX_MODE_FMT_RGB32, 1920u, 1080u) == 8294400u,
         "1920x1080 image bytes: NV12 3110400, YUY2 4147200, RGB32 8294400");
  Check (HrxModeImageBytes (HRX_MODE_FMT_NV12, 1280u, 720u) == 1382400u &&
         HrxModeImageBytes (HRX_MODE_FMT_YUY2, 1280u, 720u) == 1843200u &&
         HrxModeImageBytes (HRX_MODE_FMT_RGB32, 1280u, 720u) == 3686400u,
         "1280x720 image bytes: NV12 1382400, YUY2 1843200, RGB32 3686400");

  // 交集：用真实输入（BoardRawDiag）生成的表逐项判定。
  HrxSignalDecode (&BoardRawDiag, &sig);
  HrxModeTableBuild (&sig, 0u, &table, HRX_MODE_MAX);
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_NV12, 1920u, 1080u, 166667ull, &match) == 1 &&
         match.Subtype == HRX_MODE_FMT_NV12 && match.Width == 1920u && match.Height == 1080u &&
         match.AvgTimePerFrame == 166667ull && match.SizeImage == 3110400u,
         "intersect: NV12 1920x1080 interval 166667 is accepted on the board 60 Hz entry");
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_YUY2, 1920u, 1080u, 166662ull, &match) == 1 &&
         match.AvgTimePerFrame == 166662ull && match.SizeImage == 4147200u,
         "intersect: the measured interval 166662 is inside the tolerance, YUY2 is accepted");
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_NV12, 1920u, 1080u, 200000ull, &match) == 0,
         "intersect: interval 200000 (50 Hz) is rejected on the 1080p60 entry (above 167668)");
  Check (HrxModeIntersect (&table.Mode[0], 3u, 1920u, 1080u, 166667ull, &match) == 0,
         "intersect: a subtype outside NV12/YUY2/RGB32 (code 3, NV16 and the like) is rejected");
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_NV12, 1919u, 1080u, 166667ull, &match) == 0,
         "intersect: width 1919 is rejected (not the mode's width)");
  Check (HrxModeIntersect (&table.Mode[0], HRX_MODE_FMT_RGB32, 1920u, 1080u, 0ull, &match) == 1 &&
         match.AvgTimePerFrame == 166662ull && match.SizeImage == 8294400u,
         "intersect: interval 0 means no preference and takes the mode's nominal value");
  Check (HrxModeIntersect (&table.Mode[5], HRX_MODE_FMT_NV12, 1280u, 720u, 167000ull, &match) == 1 &&
         match.SizeImage == 1382400u,
         "intersect: 1280x720 interval 167000 is accepted on the 720p60 entry");
}

// =====================================================================================================================
// 引脚处理函数的判定（HRX-CAP-AVS-PIN，hrx_calc.h 的 HrxPinInputReady、
// HrxPinGenerationChanged、HrxPinStride 与 HrxPinFrameAction）。
// 输入画面能否交出、一个领先边沿的处置与行距的规则见 avstream/design.md 的
// "引脚与帧交付"一节；黑到画面的切换要求连续锁定 1 秒以上（frame-dma/design.md 的
// "无信号帧"）。真实输入是开发板实测的 1080p（BoardRawDiag）与 720p（BoardRaw720a）读数
// 解码出的信号描述。
// =====================================================================================================================
void
TestPinDecisions (void)
{
  HRX_SIGNAL sig1080, sig720;
  uint64_t   held;

  Section ("avs pin");

  {
    uint64_t owner = 0ull, serial = 0ull, first = 0ull, second = 0ull;

    Check (HrxPinDmaClaim (&owner, &serial, &first) && HrxPinOwnsDma (owner, first),
           "the first pin claims the frame DMA");
    Check (!HrxPinDmaClaim (&owner, &serial, &second),
           "a second filter pin cannot replace the current DMA owner");
    HrxPinDmaRelease (&owner, second, 1u);
    Check (HrxPinOwnsDma (owner, first), "STOP of a refused non-owner preserves the first pin");
    HrxPinDmaRelease (&owner, first, 0u);
    Check (HrxPinOwnsDma (owner, first) && !HrxPinDmaClaim (&owner, &serial, &second),
           "a failed stop keeps the integer claim and refuses a new capture");
    // 设备成功释放适配器后清占用、保留 serial；旧引脚的迟到 STOP 不得停止新一轮。
    owner = 0ull;
    Check (HrxPinDmaClaim (&owner, &serial, &second) && second != first,
           "after device resource release a new claim has a different token");
    HrxPinDmaRelease (&owner, first, 1u);
    Check (HrxPinOwnsDma (owner, second), "a stale pin token cannot release the new DMA owner");
    HrxPinDmaRelease (&owner, second, 1u);
    Check (owner == 0ull, "a successful owner STOP releases the claim");
    serial = UINT64_MAX;
    second = 0ull;
    Check (HrxPinDmaClaim (&owner, &serial, &second) && second == 1ull,
           "claim serial wraps past zero without issuing the empty token");
  }

  // 设备释放与旧引脚 STOP 交错：释放中即使 owner 被旧 STOP 清零，也不能提前发新 token；
  // 释放结束后才允许新一轮，旧 token 的登记与重复 STOP 都不影响新 owner。
  {
    uint64_t owner = 0ull, serial = 40ull, stale = 0ull, current = 0ull;
    uint32_t releasing = 1u;

    Check (HrxPinDmaClaimGated (&owner, &serial, &stale, 0u) && stale == 41ull,
           "a pre-release pin owns token 41");
    HrxPinDmaRelease (&owner, stale, 1u);   // 旧引脚 STOP 在设备释放等待期间清 owner。
    Check (owner == 0ull &&
           !HrxPinDmaClaimGated (&owner, &serial, &current, releasing) &&
           owner == 0ull && serial == 41ull && current == 0ull,
           "resource release blocks a new claim even after the stale STOP clears the owner");
    releasing = 0u;
    Check (HrxPinDmaClaimGated (&owner, &serial, &current, releasing) && current == 42ull &&
           HrxPinDmaRegistrationValid (owner, current, releasing) &&
           !HrxPinDmaRegistrationValid (owner, stale, releasing) &&
           !HrxPinDmaRegistrationValid (owner, current, 1u),
           "after release only the new token registers; release-in-progress and stale tokens fail");
    HrxPinDmaRelease (&owner, stale, 1u);
    Check (HrxPinOwnsDma (owner, current), "the stale repeated STOP preserves the post-release owner");
    HrxPinDmaRelease (&owner, current, 1u);
    HrxPinDmaRelease (&owner, current, 1u);
    Check (owner == 0ull, "repeated successful STOP of the same token is idempotent");
  }

  // "锁定已满 1 秒"的时长常量：1 秒（100 ns 单位，KeQueryInterruptTime 的单位）。
  Check (HRX_PIN_LOCK_STABLE_100NS == 10000000ull,
         "the lock-stable span is 1 s in 100 ns units (HRX_PIN_LOCK_STABLE_100NS = %llu)",
         (unsigned long long)HRX_PIN_LOCK_STABLE_100NS);

  // 代号变化的判定：持有与当前不同时要先停后开，相同时不重开。
  Check (HrxPinGenerationChanged (5u, 6u) == 1u,
         "held generation 5 vs current 6 -> changed (stop, then start)");
  Check (HrxPinGenerationChanged (5u, 5u) == 0u,
         "held generation 5 vs current 5 -> unchanged");

  // 拔插与改分辨率时流的规则（HrxPinStreamRule），按开发板实测的代号序列（拔插窗口的驱动日志）：
  // 第 3 代锁定 1920x1080p60（协商 1920x1080 NV12、帧间隔 166,666）→ 第 4 代拔线（无 5V）→
  // 第 5 代锁定 1920x1080p60 → 第 6 代无信号 → 第 7 代锁定 1280x720p 59.93 Hz（引脚重开时协商
  // 帧间隔 166,864）。信号描述由开发板原始读数（BoardRawDiag、BoardRaw720a）解码后经
  // HrxSignalPublish 逐代发布，代号与驱动日志相同。
  {
    HRX_SIGNAL       dec1080, dec720, g3, g4, g5, g6, g7;
    HRX_FRAME_LAYOUT heldSrc, lay720;
    HRX_PIN_RULE     r, r56, r46;
    const uint64_t   lock5 = 53287838170ull;          // 第 5 代锁定的时刻（100 ns，取驱动日志 5328.783817 s）
    HRX_PIN_STREAM_STATS st;

    HrxSignalDecode (&BoardRawDiag, &dec1080);
    dec1080.Locked = 1u;
    HrxSignalDecode (&BoardRaw720a, &dec720);
    dec720.Locked = 1u;
    dec720.FrameNum = 10000000ull;                    // 开发板实测 59.93 Hz：帧间隔 166,864
    dec720.FrameDen = 166864ull;
    memset (&g3, 0, sizeof (g3));
    g3.Generation = 2u;
    HrxSignalPublish (&g3, &dec1080, 1u);
    g4 = g3;
    HrxSignalPublish (&g4, &dec1080, 0u);
    g5 = g4;
    HrxSignalPublish (&g5, &dec1080, 1u);
    g6 = g5;
    HrxSignalPublish (&g6, &dec1080, 0u);
    g7 = g6;
    HrxSignalPublish (&g7, &dec720, 1u);
    Check (g3.Generation == 3u && g4.Generation == 4u && g5.Generation == 5u && g6.Generation == 6u &&
           g7.Generation == 7u && g4.Locked == 0u && g7.Width == 1280u && g7.Height == 720u,
           "board generation sequence 3 (1080p) -> 4 (unplugged) -> 5 (1080p) -> 6 (no signal) -> 7 (720p)");
    Check (HrxFrameLayoutCompute (&g3, &heldSrc) == HRX_UNSUPPORTED_NONE && heldSrc.Width == 1920u &&
           HrxFrameLayoutCompute (&g7, &lay720) == HRX_UNSUPPORTED_NONE && lay720.Width == 1280u,
           "the board 1080p and 720p signals have frame layouts");

    HrxPinStreamRule (3u, &heldSrc, &g3, 1920u, 1080u, &r);
    Check (r.Mode == HRX_PIN_RULE_NONE && r.StopDma == 0u && r.StartDma == 0u,
           "generation 3 held, signal still generation 3 -> nothing to do");

    HrxPinStreamRule (3u, &heldSrc, &g4, 1920u, 1080u, &r);
    Check (r.Mode == HRX_PIN_RULE_BLACK && r.StopDma == 1u && r.BuildPlan == 0u && r.StartDma == 0u &&
           r.MarkResume == 0u,
           "3 -> 4 unplugged (no 5V): stop DMA, do not reopen it, show black frames");
    Check (HrxPinTickWantsProcess (HrxPinInputReady (&g4, 0ull), 4u, 4u, 0u, 0u) == 1u &&
           HrxPinFrameAction (-1, 0u, 0u, 1u) == HRX_PIN_ACT_BLACK,
           "during generation 4 every due tick runs the process function and it writes a black frame");

    HrxPinStreamRule (4u, &heldSrc, &g5, 1920u, 1080u, &r);
    Check (r.Mode == HRX_PIN_RULE_SAME && r.StopDma == 1u && r.BuildPlan == 1u && r.StartDma == 1u &&
           r.MarkResume == 1u && r.Scaled == 0u,
           "4 -> 5 locked 1920x1080p60: reopen DMA, the source side of the plan is unchanged");
    Check (HrxPinInputReady (&g5, HrxPinLockHeld100ns (&g5, lock5, lock5 + 5000000ull)) == 0u &&
           HrxPinFrameAction (0, 0u, 0u, 0u) == HRX_PIN_ACT_DROP_BLACK &&
           HrxPinInputReady (&g5, HrxPinLockHeld100ns (&g5, lock5, lock5 + 10000000ull)) == 1u &&
           HrxPinFrameAction (0, 0u, 1u, 0u) == HRX_PIN_ACT_FRAME,
           "generation 5: black frames until the lock has held 1 s, input pictures after that");
    // 开发板上流停住的原因：第 5 代锁定满 1 秒以后节拍只在"交不出输入画面"时调处理函数，而
    // 引脚还持有第 4 代、DMA 关着。按新规则代号未处理或 DMA 未开时节拍仍调处理函数。
    Check (HrxPinTickWantsProcess (1u, 4u, 5u, 0u, 0u) == 1u && HrxPinTickWantsProcess (1u, 4u, 5u, 1u, 0u) == 1u &&
           HrxPinTickWantsProcess (1u, 5u, 5u, 0u, 0u) == 1u && HrxPinTickWantsProcess (1u, 5u, 5u, 1u, 0u) == 0u,
           "after a 1 s lock the tick still runs the pin while generation 5 is unhandled or DMA is closed");
    HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
    st.ResumePending = r.MarkResume;
    Check (HrxPinConsumeSampleDiscontinuity (&st, 0u) == 0u && st.ResumePending == 1u &&
           HrxPinConsumeSampleDiscontinuity (&st, 1u) == 1u && st.ResumePending == 0u &&
           HrxPinConsumeSampleDiscontinuity (&st, 1u) == 0u,
           "black frames keep the resume mark; the first input picture of generation 5 carries discontinuity");

    HrxPinStreamRule (5u, &heldSrc, &g6, 1920u, 1080u, &r56);
    Check (r56.Mode == HRX_PIN_RULE_BLACK && r56.StopDma == 1u && r56.StartDma == 0u,
           "5 -> 6 no signal: stop DMA, black frames");
    HrxPinStreamRule (4u, &heldSrc, &g6, 1920u, 1080u, &r46);
    Check (memcmp (&r46, &r56, sizeof (r46)) == 0,
           "a pin that missed generation 5 (4 -> 6) acts exactly as 5 -> 6");

    HrxPinStreamRule (6u, &heldSrc, &g7, 1920u, 1080u, &r);
    Check (r.Mode == HRX_PIN_RULE_RESOURCE && r.BuildPlan == 1u && r.StartDma == 1u && r.Scaled == 1u &&
           r.MarkResume == 1u && !HrxPinLayoutMatches (&heldSrc, &lay720, lay720.BufferBytes),
           "6 -> 7 locked 1280x720p 59.93 Hz: rebuild the source side (1280x720 -> 1920x1080 scaled), reopen DMA");
    HrxPinStreamRule (6u, &lay720, &g7, 1280u, 720u, &r);
    Check (r.Mode == HRX_PIN_RULE_SAME && r.Scaled == 0u,
           "a 1280x720 pin that held a 720p plan sees the same source layout, no scaling");
    {
      HRX_SIGNAL bad = g7;

      bad.Width = 4098u;
      HrxPinStreamRule (6u, &heldSrc, &bad, 1920u, 1080u, &r);
      Check (r.Mode == HRX_PIN_RULE_BLACK && r.StartDma == 0u && r.Unsupported == HRX_UNSUPPORTED_WIDTH,
             "a locked but unsupported signal (width 4098) stops DMA and shows black frames");
      HrxPinStreamRule (6u, NULL, &g5, 1920u, 1080u, &r);
      Check (r.Mode == HRX_PIN_RULE_RESOURCE && r.StartDma == 1u,
             "a pin that never built a plan treats a locked signal as a new source layout");
    }
  }

  // 无信号节拍到期而 DMA 没有打开（信号未锁定或计划未建成）：照样交黑帧。
  Check (HrxPinTickWantsProcess (1u, 7u, 7u, 0u, 0u) == 1u && HrxPinFrameAction (-1, 0u, 0u, 1u) == HRX_PIN_ACT_BLACK,
         "a due tick with DMA closed still runs the pin and writes one black frame");

  // 黑帧节拍（HrxPinBlackDue / HrxPinBlackDefer）：协商帧间隔 166,666（开发板实测）。定时器 DPC
  // 受 15.625 ms 时钟粒度限制、每 312,500（两个时钟中断）才触发一次时，1 秒内仍交出 60 张黑帧，
  // 采集时刻恰差一个帧间隔，全部通过时间戳守护。
  {
    const uint64_t   interval = 166666ull;
    const uint64_t   t0 = 14543978310ull;             // 开发板帧导出的 isr time
    uint64_t         next = 0ull, ft = 0ull, prevFt = 0ull, now;
    uint32_t         count = 0u, stepsOk = 1u, guardOk = 1u, k;
    HRX_PIN_TS_STATE ts;
    int64_t          pts;

    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 0, t0);
    for (k = 0u; k <= 32u; k++) {
      now = t0 + (uint64_t)k * 312500ull;
      while (HrxPinBlackDue (&next, now, interval, &ft)) {
        if (count != 0u && ft - prevFt != interval) {
          stepsOk = 0u;
        }
        if (!HrxPinTimestampNext (&ts, ft, interval, &pts)) {
          guardOk = 0u;
        }
        prevFt = ft;
        count++;
      }
    }
    Check (count == 61u && stepsOk == 1u && guardOk == 1u,
           "33 coarse ticks over 1 s (every 312500) deliver %u black frames spaced 166666 apart, none guarded",
           count);

    next = t0 + interval;
    Check (HrxPinBlackDue (&next, t0 + 600ull * 10000ull, interval, &ft) == 1u && ft == t0 + 6000000ull &&
           next == t0 + 6000000ull + interval,
           "after a 600 ms gap (dma stop waited 500 ms) the black cadence restarts from now, no backlog burst");

    HrxPinBlackDefer (&next, t0, interval);
    Check (HrxPinBlackDue (&next, t0 + interval, interval, &ft) == 0u &&
           HrxPinBlackDue (&next, t0 + 249999ull, interval, &ft) == 1u && ft == t0 + 249999ull,
           "a DMA frame at t defers the next black frame to t + 1.5 frame intervals (249999)");
  }

  // 同一代号内的恢复（HrxPinStartNeedsRetry / HrxPinStartRetryDue / HrxPinDmaLost / HrxPinDmaStall）：
  // 协商帧间隔 166,666（开发板实测），ISR 时刻基值取开发板帧导出的 isr time。
  {
    const uint64_t   interval = 166666ull;
    const uint64_t   t0 = 14543978310ull;
    const uint64_t   last = t0 + 9ull * interval;     // DMA 停止出帧之前最后一帧的完成时刻
    uint64_t         next = 0ull, ft = 0ull, prevPts = 0ull;
    uint32_t         j, blacks = 0u, firstStallJ = 0u, restartJ = 0u, stepsOk = 1u, guardOk = 1u;
    uint32_t         blacksAt30 = 0u, runEntered = 0u;
    HRX_PIN_TS_STATE ts;
    int64_t          pts;

    // 情形 1："开始"没有打开 DMA。
    Check (HrxPinStartNeedsRetry (1u, 1u, 0u, 0u) == 1u && HrxPinStartNeedsRetry (1u, 0u, 1u, 0u) == 1u &&
           HrxPinStartNeedsRetry (1u, 0u, 1u, 1u) == 0u && HrxPinStartNeedsRetry (0u, 1u, 0u, 0u) == 0u &&
           HrxPinStartNeedsRetry (1u, 0u, 0u, 0u) == 0u,
           "start retry: gate busy or success without open (control state not IDLE) with a plan -> retry;"
           " opened, no plan or a hard failure -> no retry");
    Check (HrxPinStartRetryDue (1u, 1u, 1u, 0u, t0 + HRX_PIN_START_RETRY_100NS, t0 + 1999999ull) == 0u &&
           HrxPinStartRetryDue (1u, 1u, 1u, 0u, t0 + HRX_PIN_START_RETRY_100NS, t0 + 2000000ull) == 1u &&
           HrxPinStartRetryDue (1u, 1u, 0u, 0u, 0ull, t0) == 0u &&
           HrxPinStartRetryDue (1u, 1u, 1u, 1u, 0ull, t0) == 0u &&
           HrxPinStartRetryDue (0u, 1u, 1u, 0u, 0ull, t0) == 0u,
           "a busy start at t is retried from t + 200 ms, not while the generation is unhandled or DMA is open");
    Check (HrxPinTickWantsProcess (1u, 5u, 5u, 0u, HRX_PIN_STALL_NONE) == 1u,
           "locked 1 s but DMA not opened (start pending retry): the tick runs the process function");

    // 情形 2：DPC 因总线错误关掉 DMA。
    Check (HrxPinDmaLost (1u, 0u, 1u) == 1u && HrxPinDmaLost (1u, 0u, 0u) == 0u &&
           HrxPinDmaLost (0u, 0u, 1u) == 0u && HrxPinDmaLost (1u, 1u, 1u) == 0u,
           "dma closed without a pin stop in the same generation -> lost; a generation change or a pin stop is not");

    // 情形 3：DMA 开着却不出帧。
    Check (HrxPinDmaStall (1u, last, t0, last + 3ull * interval, interval) == HRX_PIN_STALL_NONE &&
           HrxPinDmaStall (1u, last, t0, last + 3ull * interval + 1ull, interval) == HRX_PIN_STALL_BLACK &&
           HrxPinDmaStall (1u, last, t0, last + 4999999ull, interval) == HRX_PIN_STALL_BLACK &&
           HrxPinDmaStall (1u, last, t0, last + 5000000ull, interval) == HRX_PIN_STALL_RESTART &&
           HrxPinDmaStall (0u, last, t0, last + 5000000ull, interval) == HRX_PIN_STALL_NONE,
           "no DMA idle interrupt for more than 3 intervals -> black frames, for 500 ms -> stop and restart");
    Check (HrxPinDmaStall (1u, last, last + 4000000ull, last + 5000000ull, interval) == HRX_PIN_STALL_BLACK &&
           HrxPinDmaStall (1u, 0ull, last, last + interval, interval) == HRX_PIN_STALL_NONE,
           "the stall age counts from the later of the last idle interrupt and the dma open time");
    Check (HrxPinDmaStall (1u, last, t0, last + 5000000ull, 2000000ull) == HRX_PIN_STALL_NONE &&
           HrxPinDmaStall (1u, last, t0, last + 6000001ull, 2000000ull) == HRX_PIN_STALL_RESTART,
           "at 5 fps (interval 2000000) a normal 400 ms gap is not a stall");
    Check (HrxPinTickWantsProcess (1u, 5u, 5u, 1u, HRX_PIN_STALL_BLACK) == 1u &&
           HrxPinTickWantsProcess (1u, 5u, 5u, 1u, HRX_PIN_STALL_NONE) == 0u,
           "an open but stalled DMA makes the tick run the process function");

    // 开发板拔线时 DMA 开着却没有中断：最后一帧之后每个帧间隔调一次处理函数。超过 3 个帧间隔
    // 起按黑帧节拍补交（首张黑帧在最后一帧之后 1.5 个帧间隔），全部通过时间戳守护；满 500 ms
    // 时停 DMA 并重新"开始"。
    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 1000000, last);
    (void)HrxPinTimestampNext (&ts, last, interval, &pts);
    prevPts = (uint64_t)pts;
    HrxPinBlackDefer (&next, last, interval);
    for (j = 1u; j <= 40u; j++) {
      uint64_t now = last + (uint64_t)j * interval;
      uint32_t stall = HrxPinDmaStall (1u, last, t0, now, interval);

      if (stall != HRX_PIN_STALL_NONE && firstStallJ == 0u) {
        firstStallJ = j;
      }
      if (stall == HRX_PIN_STALL_RESTART && restartJ == 0u) {
        restartJ = j;
      }
      while (stall != HRX_PIN_STALL_NONE && HrxPinBlackDue (&next, now, interval, &ft)) {
        if (!HrxPinTimestampNext (&ts, ft, interval, &pts)) {
          guardOk = 0u;
        } else {
          if ((uint64_t)pts - prevPts != ((blacks == 0u) ? 249999ull : interval)) {
            stepsOk = 0u;
          }
          prevPts = (uint64_t)pts;
        }
        blacks++;
      }
      if (j == 30u) {
        blacksAt30 = blacks;
      }
    }
    Check (firstStallJ == 4u && restartJ == 31u && blacksAt30 == 29u && stepsOk == 1u && guardOk == 1u,
           "unplugged with DMA open: stall from interval 4, %u black frames by interval 30 (first 249999 after"
           " the last frame, then 166666 apart, none guarded), stop and restart at interval %u",
           blacksAt30, restartJ);

    // 首次进 RUN：RUN -> PAUSE -> RUN（暂停之前一帧也没有交出）不再清零环计数；下一次 ACQUIRE 清标志。
    Check (HrxPinRunEnterFirst (&runEntered) == 1u && HrxPinRunEnterFirst (&runEntered) == 0u &&
           runEntered == 1u,
           "the first RUN after ACQUIRE clears the warm-up ring counters, a RUN after PAUSE does not");
    runEntered = 0u;
    Check (HrxPinRunEnterFirst (&runEntered) == 1u, "a new ACQUIRE clears the flag, its first RUN clears again");
  }

  {
    HRX_SIGNAL real;
    HRX_FRAME_LAYOUT plan, dma;
    HRX_RING ring;
    HRX_COPY_GATE gate;
    HRX_RING_TAKEN taken;
    int block;

    HrxSignalDecode (&BoardRawDiag, &real);
    HrxFrameLayoutCompute (&real, &plan);
    dma = plan;
    Check (HrxPinLayoutMatches (&plan, &dma, plan.BufferBytes),
           "the board 1080p RGB plan matches its DMA layout and allocated block");
    Check (!HrxPinLayoutMatches (&plan, &dma, plan.BufferBytes - 1u),
           "a shorter actual DMA allocation cannot be read using the full plan size");
    HrxSignalDecode (&BoardRaw720a, &real);
    HrxFrameLayoutCompute (&real, &dma);
    Check (!HrxPinLayoutMatches (&plan, &dma, dma.BufferBytes),
           "the board 720p DMA layout is not read with the previous 1080p plan");
    memset (&ring, 0, sizeof (ring));
    memset (&gate, 0, sizeof (gate));
    ring.Blocks = 1u;
    ring.Block[0].State = HRX_RING_DONE;
    ring.Block[0].Sequence = 1ull;
    block = HrxRingTakeTracked (&ring, &gate, &taken);
    Check (block == 0 && gate.Active == 1u && !HrxPinLayoutMatches (&plan, &dma, dma.BufferBytes) &&
           HrxRingReturnTracked (&ring, &gate, (uint32_t)block) == 1u && gate.Active == 0u &&
           ring.Block[0].State == HRX_RING_FREE,
           "a real 1080p -> 720p layout mismatch returns its tracked block and completes release");
  }

  // 同一引脚从 720p 改为 1080p：实际容量先为 8000 字节，新需要量为 12000 字节。
  // 输入源使用开发板实测的 1080p 读数；用两个独立存储模拟先分配成功再替换，并检查尾部哨兵。
  {
    HRX_SIGNAL real;
    HRX_FRAME_LAYOUT layout;
    HRX_CONV_PLAN plan;
    static uint32_t map720[2000u + 4u];
    static uint32_t map1080[3000u + 4u];
    uint32_t *map = map720;
    uint32_t *candidate = NULL;
    uint32_t actual = HrxPinMapBytes (1280u, 720u);
    uint32_t needed = HrxPinMapBytes (1920u, 1080u);
    uint32_t i;

    for (i = 0u; i < 4u; i++) {
      map720[2000u + i] = 0xA5A5A5A5u;
      map1080[3000u + i] = 0x5A5A5A5Au;
    }
    Check (actual == 8000u && needed == 12000u &&
           HrxPinMapCapacityEnough (actual, actual) &&
           !HrxPinMapCapacityEnough (actual, needed),
           "same pin 720p -> 1080p: actual capacity 8000 remains distinct from required 12000");
    HrxSignalDecode (&BoardRawDiag, &real);
    HrxFrameLayoutCompute (&real, &layout);
    Check (HrxConvPlanInit (&plan, &real, &layout, HRX_CONV_OUT_NV12, 1280u, 720u,
                            HrxPinStride (0, HRX_MODE_FMT_NV12, 1280u), 0u,
                            map, actual) == HRX_CONV_OK &&
           plan.MapX[1279] == 1918u && plan.MapY[719] == 1078u &&
           map720[2000] == 0xA5A5A5A5u && map720[2003] == 0xA5A5A5A5u,
           "the initial 720p plan uses the real 8000-byte allocation without touching its guards");

    // 分配失败时指针与实际容量都不变；把新需要量误记成容量会使这里错误通过并写越界。
    if (candidate != NULL) {
      map = candidate;
      actual = needed;
    }
    Check (map == map720 && actual == 8000u &&
           HrxConvPlanInit (&plan, &real, &layout, HRX_CONV_OUT_NV12, 1920u, 1080u,
                            HrxPinStride (0, HRX_MODE_FMT_NV12, 1920u), 0u,
                            map, actual) == HRX_CONV_MAP_SPACE &&
           map720[2000] == 0xA5A5A5A5u && map720[2003] == 0xA5A5A5A5u,
           "a failed 1080p map allocation retains the old pointer/capacity and rejects the large plan");

    candidate = map1080;
    if (candidate != NULL) {
      map = candidate;
      actual = needed;
    }
    Check (map == map1080 && actual == 12000u &&
           HrxConvPlanInit (&plan, &real, &layout, HRX_CONV_OUT_NV12, 1920u, 1080u,
                            HrxPinStride (0, HRX_MODE_FMT_NV12, 1920u), 0u,
                            map, actual) == HRX_CONV_OK &&
           plan.MapX[1919] == 1919u && plan.MapY[1079] == 1079u &&
           map1080[3000] == 0x5A5A5A5Au && map1080[3003] == 0x5A5A5A5Au,
           "the same pin grows 720p -> 1080p only after replacement and writes 3000 entries in bounds");
  }

  // 行距：分配器帧固定为紧密排列。lSurfacePitch 为 0、正负短值或补齐值都夹到同一
  // 紧密值，既不能按短行距重叠写行，也不能按长行距越过帧尾。
  Check (HrxPinStride (-7680, HRX_MODE_FMT_RGB32, 1920u) == 7680u,
         "surface pitch -7680 (RGB32 1920 wide, bottom-up) -> stride 7680");
  Check (HrxPinStride (8192, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (7681, HRX_MODE_FMT_RGB32, 1920u) == 7680u,
         "surface pitch 8192 or 7681 on RGB32 1920 (tight 7680) clamps to 7680");
  Check (HrxPinStride (0, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (0, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (0, HRX_MODE_FMT_YUY2, 1280u) == 2560u,
         "pitch 0 -> tight strides (RGB32 x4, NV12 x1, YUY2 x2)");
  Check (HrxPinStride (-3840, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (4096, HRX_MODE_FMT_NV12, 1920u) == 1920u,
         "negative and padded pitches beyond the NV12 tight stride (1920) clamp to 1920");
  Check (HrxPinStride (3840, HRX_MODE_FMT_YUY2, 1920u) == 3840u,
         "surface pitch equal to the tight stride (YUY2 1920, 3840) is kept");
  Check (HrxPinStride (1, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (-1, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (1919, HRX_MODE_FMT_NV12, 1920u) == 1920u &&
         HrxPinStride (-1919, HRX_MODE_FMT_NV12, 1920u) == 1920u,
         "NV12 positive/negative short pitches clamp to tight 1920 instead of overlapping rows");
  Check (HrxPinStride (1, HRX_MODE_FMT_YUY2, 1920u) == 3840u &&
         HrxPinStride (-1, HRX_MODE_FMT_YUY2, 1920u) == 3840u &&
         HrxPinStride (3839, HRX_MODE_FMT_YUY2, 1920u) == 3840u &&
         HrxPinStride (-3839, HRX_MODE_FMT_YUY2, 1920u) == 3840u,
         "YUY2 positive/negative short pitches clamp to tight 3840 instead of overlapping rows");
  Check (HrxPinStride (1, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (-1, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (7679, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (-7679, HRX_MODE_FMT_RGB32, 1920u) == 7680u &&
         HrxPinStride (INT32_MIN, HRX_MODE_FMT_RGB32, 1920u) == 7680u,
         "RGB32 positive/negative short pitches, including INT32_MIN, clamp to tight 7680");
  Check (HrxPinStride (0, 3u, 1920u) == 0u,
         "a subtype outside NV12/YUY2/RGB32 yields no stride (0)");

  // 输入画面能否交出：真实输入（开发板实测的 1080p 与 720p 读数解码出的信号描述）。
  HrxSignalDecode (&BoardRawDiag, &sig1080);
  HrxSignalDecode (&BoardRaw720a, &sig720);
  Check (sig1080.Locked == 1u && sig1080.Width == 1920u && sig720.Locked == 1u,
         "board readings decode to locked signals (1080p %ux%u, 720p %ux%u)",
         sig1080.Width, sig1080.Height, sig720.Width, sig720.Height);
  Check (HrxPinInputReady (&sig1080, HRX_PIN_LOCK_STABLE_100NS) == 1u,
         "board 1080p RGB locked, held exactly 1 s -> input is ready");
  Check (HrxPinInputReady (&sig720, HRX_PIN_LOCK_STABLE_100NS + 2000000ull) == 1u,
         "board 720p locked, held 1.2 s -> input is ready");
  Check (HrxPinInputReady (&sig1080, 5000000ull) == 0u,
         "board 1080p locked only 0.5 s -> black frames (not ready)");
  Check (HrxPinInputReady (&sig1080, HRX_PIN_LOCK_STABLE_100NS - 1ull) == 0u,
         "held 1 s minus one 100 ns tick -> still black (not ready)");
  {
    HRX_SIGNAL unlocked = sig1080;

    unlocked.Locked = 0u;
    Check (HrxPinInputReady (&unlocked, HRX_PIN_LOCK_STABLE_100NS * 10ull) == 0u,
           "the same board signal unlocked -> black frames regardless of the held time");
  }
  {
    HRX_SIGNAL       deep = sig1080;
    HRX_FRAME_LAYOUT layout;

    deep.BitDepth = 30u;   // 主线只按 8 位存储：两处"不支持"用同一套原因码，HrxSignalUnsupported 与
                           // HrxFrameLayoutCompute 都判 HRX_UNSUPPORTED_BIT_DEPTH——计划建不起来，
                           // 处理函数交黑帧
    Check (HrxSignalUnsupported (&deep) == HRX_UNSUPPORTED_BIT_DEPTH &&
           HrxFrameLayoutCompute (&deep, &layout) == HRX_UNSUPPORTED_BIT_DEPTH,
           "a board-sized 30-bit signal: the signal check and the frame layout give the same reason"
           " (bit depth), so the pin shows black frames");
  }

  // 一个领先边沿的处置（HrxPinFrameAction）：
  // 未锁定（InputReady 0）：有帧也要归还并交黑帧；没有帧而节拍到期交黑帧；否则 PENDING。
  Check (HrxPinFrameAction (-1, 0u, 0u, 1u) == HRX_PIN_ACT_BLACK,
         "no frame, tick due, not locked -> black frame");
  Check (HrxPinFrameAction (0, 0u, 0u, 1u) == HRX_PIN_ACT_DROP_BLACK,
         "a frame while not locked -> return it, count the drop, deliver black");
  Check (HrxPinFrameAction (-1, 0u, 0u, 0u) == HRX_PIN_ACT_PENDING,
         "no frame, no tick -> STATUS_PENDING");
  // 锁定 0.5 秒（InputReady 0）：同样归还并交黑帧。
  held = 5000000ull;
  Check (HrxPinInputReady (&sig1080, held) == 0u &&
         HrxPinFrameAction (1, 0u, HrxPinInputReady (&sig1080, held), 0u) == HRX_PIN_ACT_DROP_BLACK,
         "locked 0.5 s with a completed frame -> return it, deliver black");
  // 锁定 1.2 秒且有完成帧：转换并交出。
  held = HRX_PIN_LOCK_STABLE_100NS + 2000000ull;
  Check (HrxPinInputReady (&sig1080, held) == 1u &&
         HrxPinFrameAction (2, 0u, HrxPinInputReady (&sig1080, held), 1u) == HRX_PIN_ACT_FRAME,
         "locked 1.2 s with a completed frame -> convert and deliver");
  // "可能不完整"的帧：归还并计丢帧，继续取（即使锁定已满 1 秒）。
  Check (HrxPinFrameAction (0, 1u, 1u, 0u) == HRX_PIN_ACT_DROP_CONTINUE,
         "a maybe-incomplete frame -> return it, count the drop, keep taking");
  // 节拍残留而画面可交出：不写黑帧（等帧 DMA 的下一次 KsPinAttemptProcessing）。
  Check (HrxPinFrameAction (-1, 0u, 1u, 1u) == HRX_PIN_ACT_PENDING,
         "stale tick while the input is ready -> PENDING (no black flash)");

  {
    uint64_t total = 0ull, cacheTotal = 0ull;
    uint32_t count = 0u, maximum = 0u, cacheCount = 0u, cacheMax = 0u, i;
    HRX_PIN_TS_STATE ts;
    int64_t stamp = 0, prev = -1;

    // 原始间隔 16,667 微秒等于 166,670 个 100 ns，不能取近似 60 Hz 的 166,667。
    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 0, 13430057335ull);
    for (i = 0u; i < 3u; i++) {
      uint32_t ok = HrxPinTimestampNext (&ts, 13430057335ull + (uint64_t)i * 16667ull * 10ull,
                                         166666ull, &stamp);

      Check (ok == 1u && stamp == (int64_t)i * 166670 && stamp > prev,
             "frame %u: 16667 us completion spacing gives timestamp %lld in 100 ns", i, (long long)stamp);
      prev = stamp;
      HrxPinConvertAccount (&total, &count, &maximum, (i + 1u) * 100u);
      HrxPinConvertAccount (&cacheTotal, &cacheCount, &cacheMax, (i + 2u) * 200u);
    }
    Check (total / count == 200ull && maximum == 300u,
           "conversion samples 100/200/300 us: average 200, maximum 300");
    Check (cacheTotal / cacheCount == 600ull && cacheMax == 800u,
           "cache maintenance samples 400/600/800 us: average 600, maximum 800");
    Check (HrxPinTimestampNext (&ts, 13430057335ull, 166666ull, &stamp) == 0u &&
           ts.LastPresentation == prev,
           "non-increasing completion time is rejected by timestamp guard instead of previous + 1");
  }

  // 开发板实测基值（帧导出 isr time = 14,543,978,310）：k = 0..5 按 166,667 递增，首帧帧龄
  // 20,000，锚点流时间 1,000,000，k = 2 丢弃 -> 交出 980,000、1,146,667、1,480,001、1,646,668、
  // 1,813,335，相邻差 166,667、333,334、166,667、166,667，且 k = 3 携带一次不连续标志。
  {
    const uint64_t       baseIsr = 14543978310ull;
    const uint64_t       step = 166667ull;
    static const int64_t wantPts[5] = { 980000, 1146667, 1480001, 1646668, 1813335 };
    static const int64_t wantDiff[4] = { 166667, 333334, 166667, 166667 };
    static const uint32_t wantDisc[5] = { 0u, 0u, 1u, 0u, 0u };
    HRX_PIN_TS_STATE     ts;
    HRX_PIN_STREAM_STATS st;
    int64_t              outPts[5];
    uint32_t             outDisc[5];
    uint32_t             k, outIdx = 0u;

    Check (HrxPinTimestampMinStep (166666ull) == 83333ull &&
           HrxPinTimestampMinStep (166667ull) == 83333ull &&
           HrxPinTimestampMinStep (333333ull) == 166666ull &&
           HrxPinTimestampMinStep (0ull) == 83333ull,
           "half-frame minimum step: 1080p60 (166666 / 166667) -> 83333, 30 Hz -> 166666");

    HrxPinTimestampReset (&ts);
    HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
    for (k = 0u; k <= 5u; k++) {
      uint64_t frameTime = baseIsr + (uint64_t)k * step;
      int64_t  pts = 0;

      if (k == 2u) {
        HrxPinRecordDrop (&st, HRX_DROP_REASON_INCOMPLETE);
        continue;
      }
      if (ts.AnchorValid == 0u) {
        HrxPinTimestampAnchor (&ts, 1000000, frameTime + 20000ull);
      }
      Check (HrxPinTimestampNext (&ts, frameTime, step, &pts) == 1u,
             "board isr base sequence k=%u accepted (pts %lld)", k, (long long)pts);
      outPts[outIdx] = pts;
      outDisc[outIdx] = HrxPinConsumeDiscontinuity (&st);
      st.PictureNumber++;
      outIdx++;
    }
    Check (outIdx == 5u && memcmp (outPts, wantPts, sizeof (wantPts)) == 0,
           "k=0..5 with k=2 dropped delivers 980000, 1146667, 1480001, 1646668, 1813335");
    Check ((outPts[1] - outPts[0]) == wantDiff[0] &&
           (outPts[2] - outPts[1]) == wantDiff[1] &&
           (outPts[3] - outPts[2]) == wantDiff[2] &&
           (outPts[4] - outPts[3]) == wantDiff[3],
           "adjacent deltas are 166667, 333334, 166667, 166667");
    Check (memcmp (outDisc, wantDisc, sizeof (wantDisc)) == 0 && st.DropCount == 1ull,
           "discontinuity flag is set on k=3 right after dropped k=2 and cleared thereafter");
  }

  // 首帧帧龄大于当前流时间（age > StreamNow）：首帧钳为 0，锚点随之平移 age - StreamNow，第 2 帧
  // 起与首帧相差真实的采集间隔。
  {
    const uint64_t   baseIsr = 14543978310ull;
    const uint64_t   step = 166667ull;
    HRX_PIN_TS_STATE ts;
    int64_t          pts0 = -1, pts1 = -1, pts2 = -1;

    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 50000, baseIsr + 120000ull);
    Check (HrxPinTimestampNext (&ts, baseIsr, step, &pts0) == 1u && pts0 == 0 && ts.StreamAnchor == 120000,
           "age (120000) > StreamNow (50000): frame 0 clamps to 0 and the stream anchor moves by 70000");
    Check (HrxPinTimestampNext (&ts, baseIsr + step, step, &pts1) == 1u && pts1 == 166667,
           "frame 1 lands one capture interval after frame 0 (166667)");
    Check (HrxPinTimestampNext (&ts, baseIsr + 2ull * step, step, &pts2) == 1u &&
           pts2 == 333334 && (pts2 - pts1) == 166667,
           "frame 2 continues at 333334 (+166667)");

    HrxPinTimestampReset (&ts);
    HrxPinTimestampAnchor (&ts, 0, baseIsr + 2000ull);
    Check (HrxPinTimestampNext (&ts, baseIsr, step, &pts0) == 1u && pts0 == 0 &&
           HrxPinTimestampNext (&ts, baseIsr + step, step, &pts1) == 1u && pts1 == 166667,
           "StreamNow 0 with 0.2 ms frame age: frame 0 clamps to 0, frame 1 lands at 166667 without ts_guard drop");

    // 首帧帧龄 200,000 大于"当前流时间 10,000 + 半帧 83,333"：旧做法第 2 帧为
    // 10,000 + 166,667 - 200,000 = -23,333，与被钳为 0 的首帧相差不到半帧而被守护丢弃并计真实丢帧。
    // 锚点平移之后 k = 0～5 全部交出，相邻差都是 166,667。ISR 完成时刻取开发板帧导出的 isr time。
    {
      static const int64_t want[6] = { 0, 166667, 333334, 500001, 666668, 833335 };
      HRX_PIN_STREAM_STATS st;
      int64_t              got[6];
      uint32_t             k, delivered = 0u;

      HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
      HrxPinTimestampReset (&ts);
      HrxPinTimestampAnchor (&ts, 10000, baseIsr + 200000ull);
      for (k = 0u; k < 6u; k++) {
        int64_t pts = -1;

        if (HrxPinTimestampNext (&ts, baseIsr + (uint64_t)k * step, 166666ull, &pts)) {
          got[delivered++] = pts;
        } else {
          (void)HrxPinRecordTsGuard (&st, HRX_PIN_ACT_FRAME);
        }
      }
      Check (delivered == 6u && memcmp (got, want, sizeof (want)) == 0 && st.DropTsGuard == 0ull &&
             st.DropCount == 0ull,
             "first frame age 200000 > StreamNow 10000 + half frame: k=0..5 delivered 0, 166667 .. 833335,"
             " no ts_guard drop (delivered %u)", delivered);
    }
  }

  // 黑帧在 k = 1 的 ISR 完成时刻之后 10,000 写出，随后到达 k = 1 与 k = 2：
  // k = 1 因时间倒退被守护丢弃、ts_guard 计数加 1；随后交出的 k = 2 严格递增且差 >= 83,333。
  // 同时核对稳定期换黑帧与纯节拍黑帧触发守护时不计入 dropped。
  {
    const uint64_t       baseIsr = 14543978310ull;
    const uint64_t       step = 166667ull;
    HRX_PIN_TS_STATE     ts;
    HRX_PIN_STREAM_STATS st;
    int64_t              pts0 = 0, ptsBlack = 0, ptsK1 = 0, ptsEarly = 0, ptsK2 = 0;

    HrxPinTimestampReset (&ts);
    HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
    HrxPinTimestampAnchor (&ts, 1000000, baseIsr + 20000ull);
    Check (HrxPinTimestampNext (&ts, baseIsr, step, &pts0) == 1u && pts0 == 980000,
           "k=0 delivered at 980000");
    Check (HrxPinTimestampNext (&ts, baseIsr + step + 10000ull, step, &ptsBlack) == 1u &&
           ptsBlack == 1156667 && (ptsBlack - pts0) >= 83333,
           "black frame at k=1 + 10000 delivered at 1156667 (delta 176667 >= 83333)");
    Check (HrxPinTimestampNext (&ts, baseIsr + step, step, &ptsK1) == 0u,
           "late k=1 (1146667 < 1156667) is rejected by timestamp guard");
    Check (HrxPinRecordTsGuard (&st, HRX_PIN_ACT_FRAME) == 1u &&
           st.DropTsGuard == 1ull && st.DropCount == 1ull && st.Discontinuity == 1u,
           "ts_guard on live frame increments DropTsGuard, DropCount and sets Discontinuity");
    Check (HrxPinTimestampNext (&ts, baseIsr + step + 10000ull + 83332ull, step, &ptsEarly) == 0u,
           "forward sample with delta 83332 (< half frame 83333) is also rejected");
    Check (HrxPinTimestampNext (&ts, baseIsr + 2ull * step, step, &ptsK2) == 1u &&
           ptsK2 == 1313334 && (ptsK2 - ptsBlack) == 156667 && (ptsK2 - ptsBlack) >= 83333 &&
           HrxPinConsumeDiscontinuity (&st) == 1u,
           "k=2 delivered at 1313334 (delta 156667 >= 83333) with discontinuity flag set");

    Check (HrxPinRecordTsGuard (&st, HRX_PIN_ACT_DROP_BLACK) == 0u &&
           st.StabilizeBlack == 1ull && st.DropTsGuard == 1ull && st.DropCount == 1ull &&
           st.Discontinuity == 0u,
           "ts_guard on stabilization black frame accounts StabilizeBlack without incrementing dropped or Discontinuity");
    Check (HrxPinRecordTsGuard (&st, HRX_PIN_ACT_BLACK) == 0u &&
           st.StabilizeBlack == 1ull && st.DropTsGuard == 1ull && st.DropCount == 1ull &&
           st.Discontinuity == 0u,
           "ts_guard on synthetic no-signal tick black frame does not count a dropped input frame");
  }

  // 开流锁定起点与稳定期换黑帧统计：
  // 1) 信号已连续锁定 300 秒时开流 -> 第一帧即交输入画面，dropped 为 0；
  // 2) 开流前 0.5 秒才锁定 -> 前 30 帧（未满 1 秒）交黑帧且计入 stabilize_black、dropped 保持 0，
  //    满 1 秒起（第 31 帧）切换为输入画面；
  // 3) 开流前缓冲环残留计数（stats-start.txt 实测 completed 4, dropped 1）不计入新流。
  {
    const uint64_t       lockAt = 500000000ull;
    uint64_t             acquire300s = lockAt + 300ull * HRX_PIN_LOCK_STABLE_100NS;
    uint64_t             acquireHalf = lockAt + 5000000ull;
    HRX_PIN_STREAM_STATS st;
    uint32_t             k, blackFrames = 0u, liveFrames = 0u;

    HrxPinStreamStatsInit (&st, 1ull, 4ull, 1ull);
    HrxPinSyncRingCounters (&st, 1ull, 4ull, 1ull);
    Check (st.CompletedFrames == 0ull && st.DropCount == 0ull && st.DropRing == 0ull,
           "pre-stream residual ring counts (completed 4, dropped 1) do not leak into the new stream");

    held = HrxPinLockHeld100ns (&sig1080, lockAt, acquire300s);
    Check (held == 300ull * HRX_PIN_LOCK_STABLE_100NS &&
           HrxPinInputReady (&sig1080, held) == 1u &&
           HrxPinFrameAction (0, 0u, HrxPinInputReady (&sig1080, held), 0u) == HRX_PIN_ACT_FRAME &&
           st.DropCount == 0ull && st.StabilizeBlack == 0ull,
           "signal locked for 300 s before ACQUIRE: frame 0 delivers input video with 0 drops");

    HrxPinStreamStatsInit (&st, 2ull, 0ull, 0ull);
    for (k = 0u; k < 60u; k++) {
      uint64_t now = acquireHalf + (uint64_t)k * 166667ull;
      uint32_t ready = HrxPinInputReady (&sig1080, HrxPinLockHeld100ns (&sig1080, lockAt, now));
      uint32_t act = HrxPinFrameAction (0, 0u, ready, 0u);

      if (act == HRX_PIN_ACT_DROP_BLACK) {
        HrxPinRecordStabilizeBlack (&st);
        blackFrames++;
      } else if (act == HRX_PIN_ACT_FRAME) {
        liveFrames++;
      }
      st.PictureNumber++;
    }
    Check (blackFrames == 30u && liveFrames == 30u &&
           st.StabilizeBlack == 30ull && st.DropCount == 0ull && st.Discontinuity == 0u,
           "locked 0.5 s before ACQUIRE: 30 stabilization black frames, then 30 live frames, dropped stays 0");
    Check (HrxPinLockHeld100ns (&sig1080, 0ull, acquire300s) == 0ull &&
           HrxPinLockHeld100ns (&sig1080, acquire300s, lockAt) == 0ull,
           "HrxPinLockHeld100ns guards zero lock timestamp and clock skew");
  }
}

