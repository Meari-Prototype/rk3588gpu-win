// test_fdma.c：hosttest_hrx 的用例之一，覆盖帧 DMA——缓存维护与读取的先后、画面判读、帧布局、缓冲状态机、
//   DMA 寄存器写值与"开始"挡标志（dma start fence）。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-FDMA-BUF（帧布局，hrx_calc.h 的 HrxFrameLayoutCompute）：存储格式码、DMA_CONFIG6
//   的交换位、Y 与 UV 的行距与偏移、缓冲字节数（按 64 KB 向上取整）与行标志行号，期望值按
//   frame-dma/design.md 的"大小"表算出。覆盖 RGB、4:4:4、
//   4:2:2、4:2:0 四种存储格式的整十行（开发板实测的 1080p 与 720p 在内）、隔行的行标志行号
//   （帧高 1080 为 270，逐行为 540）、五条不支持（宽 4098、高 2162、宽 721、未锁定、位深 30）。
//   按原样输入的开发板实测值：14 个原始读数（DMA_STATUS11 = 0x01111020、DMA_STATUS2 = 0x07800438 等）
//   经 HrxSignalDecode 得到的信号描述——期望 1920×1080 RGB、Y 行距 5760、缓冲 6 225 920 字节、行标志 540。
// - HRX-CAP-FDMA-DMA（缓冲状态机，hrx_calc.h 的 HRX_RING、HRX_COPY_GATE 与取还/释放协调函数）：
//   按 frame-dma/design.md"缓冲状态机"的两张表，并交错核对关闭新取、活动计数与最后归还。
//   逐条核对。4 块逐行：前 6 次事件不处理，第 7 次行标志写块 1、
//   第 7 次 DMA 空闲块 0 完成（序号 1），连续 20 帧每帧取走并归还后完成帧数 14、丢帧 0；不取帧
//   时行标志取最旧的完成块计丢帧 11 次、Take 取序号最大的块（14）、其余两块各计丢帧（合计 13）；
//   只来 DMA 空闲的帧计覆盖 1；隔行只在偶数次处理（第 8、10、12 次，完成 3 帧）；DMA 空闲、
//   行标志与 FIFO 上溢同批（0x184）时先完成再写地址且完成块带"可能不完整"、标记用掉即清除；
//   总线错误（0x1）要求停止 DMA、锁定丢失（0x40）要求唤醒信号线程；2 块与 3 块各跑一遍 20 帧
//   （分配降级后的块数）；中止时复制中的块留待归还、复位后全部回到块 0 为当前。真实输入：
//   开发板实测的 DMA_STATUS10 = 0x0000001C（只核对位定义，不进 OnEvents，说明见
//   TestBufferRing 末尾的真实输入一段）。同一组另有寄存器写值的核对（TestDmaConfigWords，
//   hrx_regs.h 的 HrxDmaConfig1Word、HrxDmaConfig6Update、HrxDmaConfig7Word 与
//   HRX_CTRL_DMA_INT_OPEN_MASK）：真实输入是 BoardRawDiag 解码出的 1080p 信号描述——
//   DMA_CONFIG1 整字 0x12000001（[15:12] 存储格式 0、UV_WID 1、Y_WID 2、ABANDON_EN 1）、
//   DMA_CONFIG6 读改写 bit9（RGB 置 1、4:2:2 清 0，其余位不动）、DMA_CONFIG7 整字
//   0x021C0002（行号 540、锁定帧数 2）、DMA_CONFIG4 的打开位 0x1E7（bit0、1、2、5、6、7、8）。
//   同文档的 `dma start fence` 节核对"开始"的挡标志 `HrxDmaStartGate` 与占用凭据的交接：挡
//   标志、开关与控制状态的 8 组取值（挡标志 1 与 2 都判 FENCED，且先于开关与控制状态）；收尾
//   序列置挡之后"停止"关掉 DMA 时的先后（`HrxPinDmaLost` 判 DMA 丢失、`HrxPinStartRetryDue`
//   判重试到期、下电之前控制状态仍是 IDLE 时判 FENCED、"开始"成功而未打开时
//   `HrxPinStartNeedsRetry` 保留重试）与回到 D0 清挡之后可以打开；`FRAME` 导出与采集引脚按
//   同一规则领、放占用凭据（`HrxPinDmaClaimGated` 与 `HrxPinDmaRelease`，起始 serial 41，
//   依次领到 42、43、44，停止失败保留，适配器释放期间拒绝）。真实输入是开发板实测的 1080p
//   读数（BoardRawDiag）解码出的信号描述——计划可建成；置挡、重试与凭据交接的先后在开发板上
//   没有出现过，先后是设想值。
#include "hosttest_hrx.h"

// 缓存维护单测的事件记录器：记录整块缓存维护调用与 CPU 读取发生的先后次序。
#define HRX_TEST_CACHE_EVT_SYNC 1u
#define HRX_TEST_CACHE_EVT_READ 2u

typedef struct {
  uint32_t Kind;
  uint32_t Block;
  uint32_t Bytes;
  uint32_t Op;
} HRX_TEST_CACHE_EVENT;

typedef struct {
  HRX_TEST_CACHE_EVENT Evt[32];
  uint32_t             Count;
} HRX_TEST_CACHE_LOG;

static void
TestCacheSyncRecord (void *Context, uint32_t Block, uint32_t Bytes, uint32_t Op)
{
  HRX_TEST_CACHE_LOG *log = (HRX_TEST_CACHE_LOG *)Context;

  if (log->Count < (uint32_t)(sizeof (log->Evt) / sizeof (log->Evt[0]))) {
    log->Evt[log->Count].Kind = HRX_TEST_CACHE_EVT_SYNC;
    log->Evt[log->Count].Block = Block;
    log->Evt[log->Count].Bytes = Bytes;
    log->Evt[log->Count].Op = Op;
    log->Count++;
  }
}

// =====================================================================================================================
// 画面判读（hrx_calc.h 的 HrxFramePoisonFill/Left/RowLeft/RowRows、HrxFrameCoverage、HrxFrameRowDiff/Offset、
// HrxFrameRangeOut、HrxFrameGridHash、HrxFrameCompare、HrxFrameByteDiff、HrxFrameFresh）：合成帧覆盖六种
// （正确布局、行距少 64 字节、UV 互换、末 10 行没写、毒值残留、随机噪声）。
// 开发板实测的 frame-a.bmp（1920×1080 BGR24，6 220 854 字节）：tools/test/analyze-hrx-frame-a.ps1 算得 16×9
// 网格的 144 个点全部有内容（覆盖 1000），相邻行平均绝对亮度差在 0 偏移最小（1.558，64 字节偏移 6.564），
// 也就是行距与打包正确。数值写进 test-hrx-check.ps1 的合成出参（覆盖率 1000、RowOffset 0、RowDiff 1558）。
// =====================================================================================================================
void
TestFrameJudge (void)
{
  static uint8_t a[6225920];
  static uint8_t b[6225920];
  HRX_FRAME_LAYOUT layout;
  HRX_FRAME_LAYOUT shifted;
  HRX_FRAME_LAYOUT nv12;
  uint32_t left;
  uint32_t checked;
  uint32_t milli0;
  uint32_t milli64;
  uint32_t milli;
  uint32_t first;
  uint32_t diff;
  uint32_t seed;
  uint32_t y;
  uint32_t x;
  uint32_t p;

  Section("frame judge");
  memset(&layout, 0, sizeof(layout));
  layout.StoreFormat = 0u;      // BGR24（开发板实测的 1080p RGB）
  layout.YStride = 5760u;
  layout.UvOffset = 0u;
  layout.UvStride = 0u;
  layout.UvRows = 0u;
  layout.BufferBytes = sizeof(a);
  layout.Width = 1920u;
  layout.Height = 1080u;
  layout.ColorFormat = HRX_COLOR_FMT_RGB;

  // 1) 正确布局：毒值先写进首、中、末行，随后整帧内容覆盖它（也不含 0xA5），残留为 0；覆盖 100%。
  (void)HrxFramePoisonFill(a, sizeof(a), &layout);
  for (y = 0u; y < 1080u; y++) {
    for (x = 0u; x < 1920u; x++) {
      uint32_t v = ((x / 8u) + (y / 4u)) & 0x7Fu;   // 0..127：不会与毒值 0xA5 相同
      uint32_t q = y * 5760u + x * 3u;

      a[q] = (uint8_t)v;
      a[q + 1u] = (uint8_t)v;
      a[q + 2u] = (uint8_t)v;
    }
  }
  left = HrxFramePoisonLeft(a, sizeof(a), &layout, &checked);
  Check(left == 0u && checked == 3u * 5760u,
        "correct layout: the three poison rows are overwritten (0 left of 3 rows of 5760 bytes)");
  Check(HrxFrameCoverage(a, sizeof(a), &layout) == 1000u, "correct layout: every row is filled (100.0%, board frame-a)");
  Check(HrxFrameRowOffset(a, sizeof(a), &layout, &milli0) == 0u,
        "correct layout: the minimum row difference is at offset 0 (board frame-a: 1558 at 0, 6564 at 64)");
  (void)HrxFrameRowDiff(a, sizeof(a), &layout, 0u, &milli);
  Check(milli < 2000u, "correct layout: the row difference at offset 0 is small (below 2.0)");

  // 2) 行距少 64 字节：内容按真实的 5760 排列，布局报 5696，偏移 0 比 64 多差一行 64 字节，最小值在 64。
  shifted = layout;
  shifted.YStride = 5696u;
  Check(HrxFrameRowOffset(a, sizeof(a), &shifted, &milli64) == 64u,
        "row stride 64 bytes short: the minimum row difference is at offset 64");

  // 3) UV 互换：NV12 布局的 Y 相同、UV 的 Cb/Cr 互换，逐字节比较在 UV 起点报出整片差异。
  memset(&nv12, 0, sizeof(nv12));
  nv12.StoreFormat = 2u;        // NV12（4:2:0）
  nv12.YStride = 1920u;
  nv12.UvOffset = 1920u * 1080u;
  nv12.UvStride = 1920u;
  nv12.UvRows = 540u;
  nv12.BufferBytes = sizeof(a);
  nv12.Width = 1920u;
  nv12.Height = 1080u;
  nv12.ColorFormat = HRX_COLOR_FMT_420;
  memset(a, 0, sizeof(a));
  memset(b, 0, sizeof(b));
  for (p = 0u; p < 1920u * 540u; p++) {
    a[nv12.UvOffset + p] = (uint8_t)((p & 0x7Fu) + 16u);       // Cb
    b[nv12.UvOffset + p] = (uint8_t)((p & 0x3Fu) + 64u);       // Cr（与 a 不同）
  }
  diff = HrxFrameByteDiff(a, b, sizeof(a), &first);
  Check(diff == 1920u * 540u && first == nv12.UvOffset,
        "UV swapped: every UV byte differs and the first is at the UV offset");
  Check(HrxFrameRangeOut(a, sizeof(a), &nv12) == 1000u,
        "range out: all-zero NV12 Y samples fall outside 16..235 (recorded share 1000)");

  // 4) 末 10 行没写：毒值写满首、中、末行，内容只填前 1070 行；末行整行保留毒值。
  (void)HrxFramePoisonFill(a, sizeof(a), &layout);
  for (y = 0u; y < 1070u; y++) {
    for (x = 0u; x < 1920u; x++) {
      uint32_t v = ((x / 8u) + (y / 4u)) & 0x7Fu;
      uint32_t q = y * 5760u + x * 3u;

      a[q] = (uint8_t)v;
      a[q + 1u] = (uint8_t)v;
      a[q + 2u] = (uint8_t)v;
    }
  }
  left = HrxFramePoisonLeft(a, sizeof(a), &layout, &checked);
  Check(left == 5760u, "last 10 rows not written: the last row keeps 5760 poison bytes");

  // 5) 毒值残留：只覆盖首行，中、末行保留毒值；分行接口给出各自的行与字节数。
  (void)HrxFramePoisonFill(a, sizeof(a), &layout);
  for (x = 0u; x < 1920u; x++) {
    uint32_t q = x * 3u;

    a[q] = 0u;
    a[q + 1u] = 0u;
    a[q + 2u] = 0u;
  }
  left = HrxFramePoisonLeft(a, sizeof(a), &layout, &checked);
  Check(left == 2u * 5760u, "poison left: the middle and last rows keep two rows of poison");
  Check(HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 0u) == 0u &&
        HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 540u) == 5760u &&
        HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 1079u) == 5760u,
        "poison per row: first 0, middle 5760, last 5760 (the tool names the row)");
  // 正常灰 0xA5（BGR 三分量都是 165）不判残留：单字节值不是签名。
  memset(a, 0xA5, sizeof(a));
  Check(HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 0u) == 0u &&
        HrxFramePoisonLeft(a, sizeof(a), &layout, &checked) == 0u,
        "normal gray 0xA5 rows are not poison (the signature is DE AD BE EF, not one byte)");
  // 少量偶然出现的签名（连着的 4 个字节与 8 个字节）不算残留；连续 16 字节才判出。
  memset(a, 0, sizeof(a));
  a[0] = 0xDE; a[1] = 0xAD; a[2] = 0xBE; a[3] = 0xEF;
  a[8] = 0xDE; a[9] = 0xAD; a[10] = 0xBE; a[11] = 0xEF;
  Check(HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 0u) == 0u,
        "short signature runs (4 and 8 bytes) are not poison");
  for (p = 0u; p < 16u; p++) {
    a[p] = HrxFramePoisonByteAt(p);
  }
  Check(HrxFramePoisonRowLeft(a, sizeof(a), &layout, 0u, 0u) == 16u,
        "16 consecutive signature bytes are poison");

  // 6) 随机噪声：整帧伪随机（两条不同的序列），覆盖仍是 100%，相邻行差远大于正确布局，两帧网格哈希不同。
  seed = 12345u;
  for (p = 0u; p < sizeof(a); p++) {
    seed = seed * 1103515245u + 12345u;
    a[p] = (uint8_t)(seed >> 16);
  }
  seed = 54321u;
  for (p = 0u; p < sizeof(b); p++) {
    seed = seed * 1103515245u + 12345u;
    b[p] = (uint8_t)(seed >> 16);
  }
  Check(HrxFrameCoverage(a, sizeof(a), &layout) == 1000u, "random noise: every row is filled");
  (void)HrxFrameRowDiff(a, sizeof(a), &layout, 0u, &milli);
  Check(milli > 20000u, "random noise: the row difference is far above the correct layout (recorded, not a bar)");
  Check(HrxFrameGridHash(a, sizeof(a), &layout) != HrxFrameGridHash(b, sizeof(b), &layout),
        "random noise: two frames give different 16x9 grid hashes");

  // 新鲜与序号：相等不通过（严格增加）。
  Check(HrxFrameFresh(1u, 100u, 2u, 200u) == 1u &&
        HrxFrameFresh(1u, 100u, 1u, 200u) == 0u &&
        HrxFrameFresh(1u, 100u, 2u, 100u) == 0u,
        "fresh: the sequence and the ISR time must both strictly increase (equal fails)");
}

// =====================================================================================================================
// 帧布局（HRX-CAP-FDMA-BUF，hrx_calc.h 的 HrxFrameLayoutCompute）。
// 期望值按 frame-dma/design.md 的"大小"表算出：行距 = 一行的
// 字节数按 64 字节向上取整，UV 平面紧跟 Y 平面，缓冲字节数按 64 KB 向上取整，行标志行号
// 逐行为高 ÷ 2、隔行为高 ÷ 4。真实输入是开发板实测的 14 个原始读数（见文件头的本组说明）。
// =====================================================================================================================
static int
CheckLayout (const HRX_SIGNAL *Sig, uint32_t WantFormat, uint32_t WantUvSwap, uint32_t WantYStride,
             uint32_t WantUvOffset, uint32_t WantUvStride, uint32_t WantUvRows, uint32_t WantBytes,
             uint32_t WantLineFlag, const char *What)
{
  HRX_FRAME_LAYOUT lay = { 0 };
  uint32_t status = HrxFrameLayoutCompute (Sig, &lay);
  int ok = status == HRX_UNSUPPORTED_NONE &&
           lay.StoreFormat == WantFormat && lay.UvSwapEn == WantUvSwap &&
           lay.YStride == WantYStride && lay.UvOffset == WantUvOffset &&
           lay.UvStride == WantUvStride && lay.UvRows == WantUvRows &&
           lay.BufferBytes == WantBytes && lay.LineFlag == WantLineFlag &&
           lay.Width == Sig->Width && lay.Height == Sig->Height &&
           lay.ColorFormat == Sig->ColorFormat;

  Check(ok,
        "%s: store %u swap %u, y stride %u, uv at %u stride %u rows %u, %u bytes, line flag %u",
        What, lay.StoreFormat, lay.UvSwapEn, lay.YStride, lay.UvOffset, lay.UvStride, lay.UvRows,
        lay.BufferBytes, lay.LineFlag);
  return ok;
}

void
TestFrameLayout (void)
{
  HRX_SIGNAL sig;
  HRX_FRAME_LAYOUT lay;
  HRX_SIGNAL_RAW board;
  HRX_SIGNAL boardSig;
  uint32_t status;

  Section ("frame layout");

  // 十行期望值：输入与期望逐一对照（"大小"表；1920×1080 与 1280×720 是开发板实测的两种信号，
  // 事实第 3 条；缓冲字节数按 64 KB 向上取整）。
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 5760u, 0u, 0u, 0u, 6225920u, 540u,
               "1920x1080 RGB");
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_444, 24u);
  CheckLayout (&sig, 6u, 1u, 1920u, 2073600u, 3840u, 1080u, 6225920u, 540u,
               "1920x1080 4:4:4");
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_422, 24u);
  CheckLayout (&sig, 4u, 0u, 1920u, 2073600u, 1920u, 1080u, 4194304u, 540u,
               "1920x1080 4:2:2");
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_420, 24u);
  CheckLayout (&sig, 2u, 1u, 1920u, 2073600u, 1920u, 540u, 3145728u, 540u,
               "1920x1080 4:2:0");
  MakeSignal (&sig, 1u, 1280u, 720u, 0u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 3840u, 0u, 0u, 0u, 2818048u, 360u,
               "1280x720 RGB");
  MakeSignal (&sig, 1u, 720u, 480u, 0u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 2176u, 0u, 0u, 0u, 1048576u, 240u,
               "720x480 RGB");
  MakeSignal (&sig, 1u, 720u, 480u, 0u, HRX_COLOR_FMT_444, 24u);
  CheckLayout (&sig, 6u, 1u, 768u, 368640u, 1472u, 480u, 1114112u, 240u,
               "720x480 4:4:4");
  MakeSignal (&sig, 1u, 720u, 576u, 0u, HRX_COLOR_FMT_420, 24u);
  CheckLayout (&sig, 2u, 1u, 768u, 442368u, 768u, 288u, 720896u, 288u,
               "720x576 4:2:0");
  MakeSignal (&sig, 1u, 4096u, 2160u, 0u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 12288u, 0u, 0u, 0u, 26542080u, 1080u,
               "4096x2160 RGB");
  MakeSignal (&sig, 1u, 3840u, 2160u, 0u, HRX_COLOR_FMT_420, 24u);
  CheckLayout (&sig, 2u, 1u, 3840u, 8294400u, 3840u, 1080u, 12451840u, 1080u,
               "3840x2160 4:2:0");

  // 隔行：行标志行号取高 ÷ 4（帧高 1080 为 270），逐行取高 ÷ 2（1080 为 540）。缓冲的高
  // 是帧高（两场），缓冲字节数与逐行相同。
  MakeSignal (&sig, 1u, 1920u, 1080u, 1u, HRX_COLOR_FMT_RGB, 24u);
  CheckLayout (&sig, 0u, 1u, 5760u, 0u, 0u, 0u, 6225920u, 270u,
               "1920x1080i RGB: line flag is a quarter of the frame height");
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NONE &&
        lay.BufferBytes == 6225920u && lay.UvOffset == 0u,
        "1920x1080i RGB: the buffer keeps the frame height (two fields)");

  // 不支持的原因：宽 4098、高 2162、宽 721（奇数）、未锁定、位深 30。
  MakeSignal (&sig, 1u, 4098u, 1080u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_WIDTH,
        "width 4098 is rejected (HRX_SIGNAL_MAX_WIDTH is 4096)");
  MakeSignal (&sig, 1u, 1920u, 2162u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_HEIGHT,
        "height 2162 is rejected (HRX_SIGNAL_MAX_HEIGHT is 2160)");
  MakeSignal (&sig, 1u, 721u, 480u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_SIZE_PARITY,
        "width 721 (odd) is rejected");
  MakeSignal (&sig, 1u, 720u, 481u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_SIZE_PARITY,
        "height 481 (odd) is rejected");
  MakeSignal (&sig, 0u, 1920u, 1080u, 0u, HRX_COLOR_FMT_RGB, 24u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_NOT_LOCKED,
        "an unlocked signal is rejected");
  MakeSignal (&sig, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_RGB, 30u);
  Check(HrxFrameLayoutCompute (&sig, &lay) == HRX_UNSUPPORTED_BIT_DEPTH,
        "bit depth 30 is rejected (the mainline driver stores 8-bit samples only)");

  // 开发板实测：1920x1080p 60.00 Hz
  // RGB 24-bit full BT.709 HDMI 的 14 个原始读数按原样输入，经现有解码得到信号描述，
  // 再输入布局计算。期望：RGB 的存储格式 0、Y 行距 5760、缓冲 6 225 920 字节、行标志 540。
  memset (&board, 0, sizeof (board));
  board.MainUnitStatus = 0x00000002u;
  board.DmaStatus10 = 0x0000001Cu;
  board.CmuStatus = 0x10000051u;
  board.CmuTmdsQpClkFreq = 0x00009106u;
  board.DmaStatus2 = 0x07800438u;
  board.DmaStatus3 = 0x08980465u;
  board.DmaStatus4 = 0x00300005u;
  board.DmaStatus5 = 0x00940024u;
  board.DmaStatus11 = 0x01111020u;
  board.DeframerStatus = 0x00000011u;
  board.AviPh2_1 = 0x00000D02u;
  board.AviPb3_0 = 0x0828101Fu;
  board.AviPb7_4 = 0x00000010u;
  board.ScdcRegbankStatus1 = 0x00000000u;
  HrxSignalDecode (&board, &boardSig);
  Check(boardSig.Locked == 1u && boardSig.Width == 1920u && boardSig.Height == 1080u &&
        boardSig.ColorFormat == HRX_COLOR_FMT_RGB && boardSig.BitDepth == 24u &&
        boardSig.Interlaced == 0u,
        "board reading decodes to 1920x1080p RGB 24-bit (DMA_STATUS11 0x01111020)");
  status = HrxFrameLayoutCompute (&boardSig, &lay);
  Check(status == HRX_UNSUPPORTED_NONE && lay.StoreFormat == 0u && lay.UvSwapEn == 1u &&
        lay.YStride == 5760u && lay.UvOffset == 0u && lay.UvStride == 0u && lay.UvRows == 0u &&
        lay.BufferBytes == 6225920u && lay.LineFlag == 540u,
        "board reading layout: store 0, y stride 5760, 6225920 bytes, line flag 540");
}

// =====================================================================================================================
// 缓冲状态机（HRX-CAP-FDMA-DMA，hrx_calc.h 的 HRX_RING 与五个函数）。期望值按 frame-dma/
// design.md"缓冲状态机"的两张表逐条算出：行距无关，事件按位输入。真实输入是开发板实测的
// DMA_STATUS10 = 0x0000001C（本组末尾的一条，只核对位定义）。
// =====================================================================================================================

// 从第 from 帧喂到第 to 帧（每帧先行标志后 DMA 空闲，计数控制前 6 次的过滤），每帧完成后
// 立即取走并归还。返回完成帧数（隔行的奇数次不处理，完成数会少于帧数）。
static uint64_t
FeedFrames (HRX_RING *ring, uint32_t From, uint32_t To, uint32_t Interlaced)
{
  HRX_RING_EVENTS ev;
  HRX_RING_TAKEN  taken;
  uint32_t        i;
  uint64_t        done = 0;
  int             b;

  for (i = From; i <= To; i++) {
    HrxRingOnEvents (ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, Interlaced, &ev);
    HrxRingOnEvents (ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, Interlaced, &ev);
    if (ev.DoneBlock >= 0) {
      done++;
      b = HrxRingTake (ring, &taken);
      if (b >= 0) {
        HrxRingReturn (ring, (uint32_t)b);
      }
    }
  }
  return done;
}

void
TestBufferRing (void)
{
  HRX_RING       ring;
  HRX_RING_EVENTS ev;
  HRX_RING_TAKEN taken;
  uint32_t       i;
  uint32_t       writes;
  uint32_t       completions;
  int            b;

  Section ("buffer ring");

  // 情形 1（4 块逐行）：复位后块 0 为当前、其余空闲、计数全 0；行标志与 DMA 空闲各 6 次
  // 都不处理；第 7 次行标志写块 1；第 7 次 DMA 空闲块 0 完成（序号 1、时刻 700）、块 1 为当前。
  Check (HrxRingReset (&ring, 4u) == 0u, "HrxRingReset returns block 0 (written to DMA_CONFIG2/3)");
  Check (ring.Block[0].State == HRX_RING_CURRENT && ring.Block[1].State == HRX_RING_FREE &&
         ring.Block[2].State == HRX_RING_FREE && ring.Block[3].State == HRX_RING_FREE &&
         ring.CompletedFrames == 0ull && ring.Dropped == 0ull,
         "reset: block 0 current, the others free, counters zero");
  for (i = 1u; i <= 6u; i++) {
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    Check (ev.WriteBlock == -1 && ev.DoneBlock == -1 && ring.Overwrite == 0ull,
           "line flag and dma idle %u (the first 6): nothing happens, no overwrite", (unsigned)i);
  }
  HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 700ull, 0u, &ev);
  Check (ev.WriteBlock == 1 && ev.DoneBlock == -1 && ring.Block[1].State == HRX_RING_NEXT,
         "7th line flag: block 1 becomes the next block");
  HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 700ull, 0u, &ev);
  Check (ev.DoneBlock == 0 && ev.WriteBlock == -1 && ring.Block[0].State == HRX_RING_DONE &&
         ring.Block[0].Sequence == 1ull && ring.Block[0].IsrTime == 700ull &&
         ring.Block[1].State == HRX_RING_CURRENT && ring.CompletedFrames == 1ull,
         "7th dma idle: block 0 done with sequence 1 and the ISR time, block 1 current");

  // 连续 20 帧，每帧完成后立即取走并归还（第 7 帧在这里取走）：完成帧数 14、丢帧 0，
  // 行标志与 DMA 空闲各计数 20（含前 6 次不处理的）。
  b = HrxRingTake (&ring, &taken);
  Check (b == 0 && taken.Sequence == 1ull && ring.Block[0].State == HRX_RING_COPYING,
         "frame 7 is taken right away (sequence 1, copying)");
  HrxRingReturn (&ring, (uint32_t)b);
  Check (FeedFrames (&ring, 8u, 20u, 0u) == 13ull, "frames 8..20: 13 more frames completed and taken");
  Check (ring.CompletedFrames == 14ull && ring.Dropped == 0ull &&
         ring.LineFlagCount == 20ull && ring.DmaIdleCount == 20ull,
         "20 frames with take and return each time: 14 completed, 0 dropped, 20 events of each kind");

  // 情形 2（不取帧）：第 1～20 帧之间不调 Take。空闲块用完后，第 10～20 次行标志每次取
  // 最旧的完成块并计一次丢帧（共 11 次），完成帧数 14；最后的 Take 取序号最大的块（14）
  // 改为复制中，其余两块完成块回空闲并各计一次丢帧（合计 13），之后没有完成块。
  HrxRingReset (&ring, 4u);
  writes = 0u;
  for (i = 1u; i <= 20u; i++) {
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
    if (ev.WriteBlock >= 0) {
      writes++;
    }
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
  }
  Check (writes == 14u && ring.CompletedFrames == 14ull && ring.Dropped == 11ull,
         "20 frames without take: 14 writes, 14 completed, the line flag took the oldest done block 11 times");
  b = HrxRingTake (&ring, &taken);
  Check (b >= 0 && taken.Sequence == 14ull && ring.Block[b].State == HRX_RING_COPYING,
         "take returns the block with the largest sequence (14), it becomes copying");
  Check (ring.Dropped == 13ull && ring.DropRing == 13ull,
         "the other two done blocks return to free and each count a ring dropped frame");
  HrxRingReturn (&ring, (uint32_t)b);
  Check (ring.Block[b].State == HRX_RING_FREE && HrxRingTake (&ring, &taken) == -1,
         "the taken block returns to free; no done block is left");

  // 情形 3：某帧的行标志没来（只来 DMA 空闲）。覆盖计数加 1，当前块不变、不完成。
  HrxRingReset (&ring, 4u);
  FeedFrames (&ring, 1u, 7u, 0u);
  Check (ring.CompletedFrames == 1ull && ring.Block[1].State == HRX_RING_CURRENT,
         "one frame completed and taken, block 1 current");
  HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 800ull, 0u, &ev);
  Check (ring.Overwrite == 1ull && ev.DoneBlock == -1 && ev.WriteBlock == -1 &&
         ring.Block[1].State == HRX_RING_CURRENT && ring.CompletedFrames == 1ull,
         "dma idle without the line flag: overwrite 1, the current block unchanged, nothing completed");

  // 情形 4（隔行）：12 帧的行标志与 DMA 空闲里只有偶数次（第 8、10、12 次）处理，
  // 写地址 3 次、完成 3 帧、丢帧 0（每帧完成后立即取走并归还）。
  HrxRingReset (&ring, 4u);
  writes = 0u;
  completions = 0u;
  for (i = 1u; i <= 12u; i++) {
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 1u, &ev);
    if (ev.WriteBlock >= 0) {
      writes++;
    }
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 1u, &ev);
    if (ev.DoneBlock >= 0) {
      completions++;
      b = HrxRingTake (&ring, &taken);
      Check (b >= 0, "interlaced frame %u: the completed block is taken", (unsigned)i);
      HrxRingReturn (&ring, (uint32_t)b);
    }
  }
  Check (writes == 3u && completions == 3u && ring.CompletedFrames == 3ull && ring.Dropped == 0ull,
         "interlaced: only the even events (8, 10, 12) are processed, 3 frames completed, 0 dropped");

  // 情形 5：DMA 空闲（bit7）、行标志（bit8）与 FIFO 上溢（bit2）同时（0x00000184）。
  // 一次调用内先 FIFO 位（计数并把"下一个完成的块"标"可能不完整"）、再 DMA 空闲（完成）、
  // 最后行标志（写地址）：完成块带"可能不完整"、序号 1，待标记标志用掉即清除，
  // 下一个完成块不再带。
  HrxRingReset (&ring, 4u);
  FeedFrames (&ring, 1u, 6u, 0u);
  HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 700ull, 0u, &ev);
  HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE | HRX_DMA_EVT_LINE_FLAG | HRX_DMA_EVT_FIFO_OVERFLOW,
                   800ull, 0u, &ev);
  Check (ev.DoneBlock == 0 && ev.WriteBlock == 2 && ring.FifoOverflow == 1ull &&
         ring.PendingIncomplete == 0u && ring.Block[0].State == HRX_RING_DONE &&
         ring.Block[0].Sequence == 1ull && ring.Block[0].MaybeIncomplete == 1u &&
         ring.Block[2].State == HRX_RING_NEXT,
         "0x184: the completion comes before the address write, the completed block is marked (fifo overflow 1)");
  HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 900ull, 0u, &ev);
  Check (ev.DoneBlock == 1 && ring.Block[1].MaybeIncomplete == 0u,
         "the mark applies to the next completed block only");

  // 情形 6：总线错误（0x00000001）要求停止 DMA、总线错误计数 1；锁定丢失（0x00000040）
  // 要求唤醒信号线程、锁定丢失计数 1。两者都不改各块的状态、不写地址、不完成帧。
  HrxRingReset (&ring, 4u);
  HrxRingOnEvents (&ring, HRX_DMA_EVT_BUS_ERROR, 100ull, 0u, &ev);
  Check (ev.StopDma == 1u && ev.WakeSignal == 0u && ring.BusError == 1ull &&
         ev.DoneBlock == -1 && ev.WriteBlock == -1 && ring.Block[0].State == HRX_RING_CURRENT,
         "bus error: stop requested, bus error count 1, no buffer state change");
  HrxRingOnEvents (&ring, HRX_DMA_EVT_LOCK_LOST, 200ull, 0u, &ev);
  Check (ev.WakeSignal == 1u && ev.StopDma == 0u && ring.LockLost == 1ull,
         "lock lost: wake requested, lock lost count 1, no stop requested");

  // 情形 7：2 块与 3 块各跑一遍情形 1（分配降级后的块数）：完成帧数 14、丢帧 0。
  Check (HrxRingReset (&ring, 2u) == 0u && FeedFrames (&ring, 1u, 20u, 0u) == 14ull,
         "2 buffers: 14 frames completed in 20, each taken and returned");
  Check (ring.CompletedFrames == 14ull && ring.Dropped == 0ull, "2 buffers: 14 completed, 0 dropped");
  Check (HrxRingReset (&ring, 3u) == 0u && FeedFrames (&ring, 1u, 20u, 0u) == 14ull,
         "3 buffers: 14 frames completed in 20, each taken and returned");
  Check (ring.CompletedFrames == 14ull && ring.Dropped == 0ull, "3 buffers: 14 completed, 0 dropped");

  // 情形 8（中止）：中止时有一块"复制中"：除它之外全部回空闲、置"已中止"；它仍是复制中，
  // 归还后为空闲；再复位后块 0 为当前、其余空闲、"已中止"清除。
  HrxRingReset (&ring, 4u);
  for (i = 1u; i <= 7u; i++) {
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
  }
  b = HrxRingTake (&ring, &taken);
  Check (ring.CompletedFrames == 1ull && b == 0 && ring.Block[0].State == HRX_RING_COPYING,
         "frame 7 completed without take, block 0 is copying");
  HrxRingAbort (&ring);
  Check (ring.Aborted == 1u && ring.Block[0].State == HRX_RING_COPYING &&
         ring.Block[1].State == HRX_RING_FREE && ring.Block[2].State == HRX_RING_FREE &&
         ring.Block[3].State == HRX_RING_FREE,
         "abort: the copying block stays copying, the others are free, aborted is set");
  HrxRingReturn (&ring, (uint32_t)b);
  Check (ring.Block[0].State == HRX_RING_FREE, "the copying block returns to free after the abort");
  HrxRingReset (&ring, 4u);
  Check (ring.Aborted == 0u && ring.Block[0].State == HRX_RING_CURRENT &&
         ring.Block[1].State == HRX_RING_FREE && ring.Block[2].State == HRX_RING_FREE &&
         ring.Block[3].State == HRX_RING_FREE,
         "reset after the abort: aborted cleared, block 0 current, the others free");

  // 情形 9（释放与活动复制交错）：两个已完成块分别进入 COPYING；关闭后拒绝新取帧，
  // 第一次归还不置完成条件，最后一次归还才置位。重复关闭与重复归还均不改变计数。
  {
    HRX_COPY_GATE gate;
    int second;

    memset (&gate, 0, sizeof (gate));
    HrxRingReset (&ring, 4u);
    for (i = 1u; i <= 7u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    }
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 800ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 800ull, 0u, &ev);
    second = HrxRingTakeTracked (&ring, &gate, &taken);
    Check (b == 0 && second == 1 && gate.Active == 2u && gate.Closed == 0u &&
           ring.Block[b].State == HRX_RING_COPYING && ring.Block[second].State == HRX_RING_COPYING,
           "two completed ring event sequences produce two tracked COPYING blocks");
    Check (HrxCopyGateClose (&gate) == 2u && HrxCopyGateClose (&gate) == 2u &&
           HrxRingTakeTracked (&ring, &gate, &taken) == -1 &&
           taken.Sequence == 0ull && taken.IsrTime == 0ull && taken.MaybeIncomplete == 0u &&
           gate.Active == 2u,
           "release closes new takes idempotently and reports both active copies");
    Check (HrxRingReturnTracked (&ring, &gate, (uint32_t)b) == 0u && gate.Active == 1u &&
           ring.Block[b].State == HRX_RING_FREE,
           "the first returned copy does not signal release completion");
    Check (HrxRingReturnTracked (&ring, &gate, (uint32_t)second) == 1u && gate.Active == 0u &&
           ring.Block[second].State == HRX_RING_FREE &&
           HrxRingReturnTracked (&ring, &gate, (uint32_t)second) == 0u && gate.Active == 0u,
           "the last return signals completion; a duplicate return cannot underflow the count");

    // 正常 Abort 不释放池：COPYING 保留到原处理路径归还，关闭等待也在该归还时完成。
    HrxCopyGateOpen (&gate);
    HrxRingReset (&ring, 4u);
    for (i = 1u; i <= 7u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    }
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    HrxRingAbort (&ring);
    Check (b == 0 && ring.Aborted == 1u && ring.Block[b].State == HRX_RING_COPYING &&
           HrxCopyGateClose (&gate) == 1u,
           "normal Abort preserves the tracked COPYING block while release waits");
    Check (HrxRingReturnTracked (&ring, &gate, (uint32_t)b) == 1u && gate.Active == 0u &&
           ring.Block[b].State == HRX_RING_FREE,
           "the normal post-Abort return completes the pending release wait");

    // 下一次成功开始复用同一状态：复位环后打开，能取到新 DONE；无活动时关闭不需等待。
    HrxCopyGateOpen (&gate);
    HrxRingReset (&ring, 4u);
    for (i = 1u; i <= 7u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    }
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    Check (b == 0 && gate.Active == 1u && gate.Closed == 0u &&
           HrxRingReturnTracked (&ring, &gate, (uint32_t)b) == 1u &&
           HrxCopyGateClose (&gate) == 0u,
           "a restarted ring takes and returns normally; an idle repeated close needs no wait");
    HrxCopyGateOpen (&gate);
  }

  // 情形 10（可缓存帧缓冲的缓存维护调用序列）：开发板实测 4 块、每块 6,225,920 字节（64 字节
  // 缓存行共 97,280 条）。验证：分配清零后交给 DMA 前 4 块各做一次整块清脏，冷启动紧接着再调
  // HrxDmaCachePreparePool 跳过已清脏块（不产生 8 块双刷）；块 0 完成 → 取帧 → 完成后 CPU 读前
  // 做整块失效维护 → 转换仅在失效之后读取且不改写帧缓冲 → 直接归还并再交给 DMA，不再做冗余第二次刷写。
  {
    static uint8_t         dmaBuf0[8192u];
    static uint8_t         dmaRef0[8192u];
    static uint8_t         convDst[8192u];
    static uint32_t        convMap[16u];
    HRX_DMA_CACHE_TRACKER  tracker;
    HRX_TEST_CACHE_LOG     clog;
    HRX_COPY_GATE          gate;
    HRX_SIGNAL             sigSmall;
    HRX_FRAME_LAYOUT       laySmall;
    HRX_CONV_PLAN          convPlan;
    const uint32_t         boardBlockBytes = 6225920u;

    Check (HrxCacheLineCount (boardBlockBytes) == 97280u &&
           HrxCacheLineCount (26542080u) == 414720u &&
           HrxCacheLineCount (65u) == 2u &&
           HrxCacheLineCount (0u) == 0u,
           "64-byte cache line count: 1080p block 6225920 -> 97280 lines, 4K max 26542080 -> 414720");

    memset (&clog, 0, sizeof (clog));
    memset (&gate, 0, sizeof (gate));
    HrxDmaCacheInit (&tracker, 4u, boardBlockBytes);
    HrxDmaCachePreparePool (&tracker, TestCacheSyncRecord, &clog);
    Check (clog.Count == 4u &&
           clog.Evt[0].Block == 0u && clog.Evt[0].Bytes == boardBlockBytes && clog.Evt[0].Op == HRX_CACHE_SYNC_FOR_DEVICE &&
           clog.Evt[1].Block == 1u && clog.Evt[1].Bytes == boardBlockBytes && clog.Evt[1].Op == HRX_CACHE_SYNC_FOR_DEVICE &&
           clog.Evt[2].Block == 2u && clog.Evt[2].Bytes == boardBlockBytes && clog.Evt[2].Op == HRX_CACHE_SYNC_FOR_DEVICE &&
           clog.Evt[3].Block == 3u && clog.Evt[3].Bytes == boardBlockBytes && clog.Evt[3].Op == HRX_CACHE_SYNC_FOR_DEVICE &&
           tracker.State[0] == HRX_CACHE_STATE_CLEAN && tracker.State[3] == HRX_CACHE_STATE_CLEAN,
           "before DMA start: all 4 newly allocated blocks of 6225920 bytes get one FOR_DEVICE clean");

    // 紧接着第二次调 PreparePool（模拟冷启动 HrxBufPoolEnsure 后 HrxDmaStart 再调一次）：0 次重复刷写。
    HrxDmaCachePreparePool (&tracker, TestCacheSyncRecord, &clog);
    Check (clog.Count == 4u,
           "repeated HrxDmaCachePreparePool on already-clean pool emits 0 extra flushes (no cold-start double flush)");

    HrxRingReset (&ring, 4u);
    HrxCopyGateOpen (&gate);
    for (i = 1u; i <= 6u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 100ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 100ull, 0u, &ev);
    }
    // 模拟硬件向块 0 写入一帧像素：写入时块 0 处于已清脏态（CPU 缓存无脏行）。
    Check (tracker.State[0] == HRX_CACHE_STATE_CLEAN, "DMA writes block 0 while state is CLEAN (no dirty lines)");
    for (i = 0u; i < sizeof (dmaBuf0); i++) {
      dmaBuf0[i] = (uint8_t)((i * 37u + 19u) & 0xFFu);
      dmaRef0[i] = dmaBuf0[i];
    }
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 700ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 700ull, 0u, &ev);
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    Check (b == 0 && ev.DoneBlock == 0, "completed block 0 is taken for CPU conversion");

    // 完成后 CPU 读之前做整块失效维护，随后执行只读转换并记录读取事件；归还前不再做第二次整块刷写。
    HrxDmaCacheBeforeCpuRead (&tracker, (uint32_t)b, TestCacheSyncRecord, &clog);
    MakeSignal (&sigSmall, 1u, 4u, 2u, 0u, HRX_COLOR_FMT_RGB, 24u);
    sigSmall.QuantRange = HRX_RANGE_FULL;
    sigSmall.ChromaStandard = HRX_CHROMA_BT709;
    HrxFrameLayoutCompute (&sigSmall, &laySmall);
    HrxConvPlanInit (&convPlan, &sigSmall, &laySmall, HRX_CONV_OUT_NV12, 4u, 2u, 4u, 0u,
                     convMap, sizeof (convMap));
    clog.Evt[clog.Count].Kind = HRX_TEST_CACHE_EVT_READ;
    clog.Evt[clog.Count].Block = (uint32_t)b;
    clog.Evt[clog.Count].Bytes = boardBlockBytes;
    clog.Count++;
    HrxConvFrame (&convPlan, dmaBuf0, dmaBuf0, convDst);
    Check (memcmp (dmaBuf0, dmaRef0, sizeof (dmaBuf0)) == 0,
           "CPU conversion reads the frame buffer without writing a single byte to it");

    Check (HrxRingReturnTracked (&ring, &gate, (uint32_t)b) == 1u,
           "block 0 returned to FREE directly after read-only conversion (no redundant return flush)");
    // 块 1 当前，块 2、3 依次进 NEXT/CURRENT 后下一次行标志再次选中空闲的块 0 交给 DMA。
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 800ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 800ull, 0u, &ev);
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    HrxRingReturnTracked (&ring, &gate, (uint32_t)b);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 900ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 900ull, 0u, &ev);
    b = HrxRingTakeTracked (&ring, &gate, &taken);
    HrxRingReturnTracked (&ring, &gate, (uint32_t)b);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 1000ull, 0u, &ev);
    Check (ev.WriteBlock == 0 && tracker.State[0] == HRX_CACHE_STATE_CLEAN,
           "block 0 is handed back to DMA clean without dirty lines");
    Check (clog.Count == 6u &&
           clog.Evt[4].Kind == HRX_TEST_CACHE_EVT_SYNC && clog.Evt[4].Block == 0u &&
           clog.Evt[4].Bytes == boardBlockBytes && clog.Evt[4].Op == HRX_CACHE_SYNC_FOR_CPU &&
           clog.Evt[5].Kind == HRX_TEST_CACHE_EVT_READ && clog.Evt[5].Block == 0u,
           "cache trace: single FOR_CPU (6225920 B) -> read-only CPU conversion, 0 redundant FOR_DEVICE on return");
  }

  // 情形 11（PAUSE -> RUN 预热丢弃与计数对齐）：ACQUIRE 到 RUN 之间无人消费导致环溢出，进入 RUN
  // 前调 HrxRingDiscardDone 丢弃陈旧 DONE 块并清零预热计数，保留 CURRENT/NEXT 与前 6 帧过滤进度，
  // 随后到达的第一帧为新鲜画面且 DropCount 与不连续标志均为 0；暂停恢复保留已累计计数。
  {
    HRX_PIN_STREAM_STATS st;
    uint32_t             discarded;

    HrxRingReset (&ring, 4u);
    HrxPinStreamStatsInit (&st, 1ull, 0ull, 0ull);
    for (i = 1u; i <= 11u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 166667ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 166667ull, 0u, &ev);
    }
    Check (ring.CompletedFrames == 5ull && ring.DropRing > 0ull && ring.Dropped > 0ull,
           "pre-RUN warmup overflows unconsumed ring (completed 5, dropRing %llu)", (unsigned long long)ring.DropRing);

    discarded = HrxRingDiscardDone (&ring, 1u);
    HrxPinStreamStatsSyncBaseline (&st, 1ull, ring.CompletedFrames, ring.DropRing);
    Check (discarded == 3u && ring.CompletedFrames == 0ull && ring.Dropped == 0ull &&
           ring.DropRing == 0ull && ring.Overwrite == 0ull &&
           ring.LineFlagCount == 11u && ring.DmaIdleCount == 11u &&
           HrxRingTake (&ring, &taken) == -1,
           "initial PAUSE->RUN discards 3 stale DONE blocks and clears warmup ring counters while keeping 6-frame filter passed");

    // 下一帧到达即直接进入完成态且无预热假丢帧、无首帧不连续。
    HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, 12ull * 166667ull, 0u, &ev);
    HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, 12ull * 166667ull, 0u, &ev);
    b = HrxRingTake (&ring, &taken);
    HrxPinSyncRingCounters (&st, 1ull, ring.CompletedFrames, ring.DropRing);
    Check (b >= 0 && taken.IsrTime == 12ull * 166667ull &&
           st.CompletedFrames == 1ull && st.DropCount == 0ull && st.Discontinuity == 0u,
           "first frame in RUN is fresh with 0 drops and discontinuity 0");
    HrxRingReturn (&ring, (uint32_t)b);
    st.PictureNumber = 1ull;

    // 模拟 RUN -> PAUSE 停顿期间完成 5 帧并溢出，随后 PAUSE -> RUN（PictureNumber > 0，不清历史环计数）。
    for (i = 13u; i <= 17u; i++) {
      HrxRingOnEvents (&ring, HRX_DMA_EVT_LINE_FLAG, (uint64_t)i * 166667ull, 0u, &ev);
      HrxRingOnEvents (&ring, HRX_DMA_EVT_DMA_IDLE, (uint64_t)i * 166667ull, 0u, &ev);
    }
    discarded = HrxRingDiscardDone (&ring, 0u);
    HrxPinStreamStatsSyncBaseline (&st, 1ull, ring.CompletedFrames, ring.DropRing);
    Check (discarded == 3u && st.PictureNumber == 1ull && st.DropCount == 0ull && st.Discontinuity == 0u &&
           ring.CompletedFrames == 6ull,
           "resume PAUSE->RUN discards 3 stale DONE blocks and aligns baseline without mutating PictureNumber or DropCount");
  }

  // 真实输入（开发板实测：
  // "DMA_STATUS10 0x4454 = 0x0000001C"）：只核对位定义，不进 OnEvents——DMA_STATUS10 不是
  // 中断状态（中断状态在 DMA_STATUS1，位同 DMA_CONFIG4）。位定义按 TRM 25.4.3 对这个寄存器
  // 的逐位说明：bit3 为 hdmirx_lock、bit4 为 hdmirx_dma_idle
  // [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3078 页]
  // [参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:12122-12126]；读数里 bit3、bit4 都为
  // 1，与信号已锁定、DMA 尚未开始（空闲）一致。0x1C 的 bit2 若误当 DMA_STATUS1 的 FIFO 上溢
  // 位喂进 OnEvents 会多计一次上溢，因此这个读数不喂给状态机。
  Check ((0x0000001Cu & HRX_CTRL_HDMIRX_LOCK_MASK) != 0u,
         "board DMA_STATUS10 0x1C: bit3 is HDMIRX_LOCK (the dma side is locked, registers.md)");
  Check ((0x0000001Cu & 0x00000010u) != 0u,
         "board DMA_STATUS10 0x1C: bit4 is 1 (dma idle; the dma had not been started yet)");
}

// =====================================================================================================================
// 寄存器写值（HRX-CAP-FDMA-DMA，hrx_regs.h 的 HrxDmaConfig1Word、HrxDmaConfig6Update、
// HrxDmaConfig7Word 与 HRX_CTRL_DMA_INT_OPEN_MASK）。真实输入是开发板实测的 1080p 原始读数
// （BoardRawDiag，14 个读数，经 HrxSignalDecode 得到 1920x1080 RGB 24-bit）；期望值按
// frame-dma/design.md 的"配置与开始"与主线 hdmirx_dma_config 的写值算出（registers.md 的
// "帧 DMA"一节：UV_WID 1、Y_WID 2、ABANDON_EN 1，锁定帧数 2，行标志行号 = 高 ÷ 2）。
// =====================================================================================================================
void
TestDmaConfigWords (void)
{
  HRX_SIGNAL       sig;
  HRX_SIGNAL       sig422;
  HRX_FRAME_LAYOUT lay1080;
  HRX_FRAME_LAYOUT lay422;

  Section ("dma config words");

  // 真实输入：开发板实测的 1080p（BoardRawDiag）解码出的信号描述与帧布局。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.Locked == 1u && sig.Width == 1920u && sig.Height == 1080u &&
         sig.ColorFormat == HRX_COLOR_FMT_RGB && sig.BitDepth == 24u && sig.Interlaced == 0u,
         "board reading decodes to locked 1920x1080p RGB 24-bit");
  Check (HrxFrameLayoutCompute (&sig, &lay1080) == HRX_UNSUPPORTED_NONE && lay1080.StoreFormat == 0u &&
         lay1080.UvSwapEn == 1u && lay1080.LineFlag == 540u,
         "board signal layout: store 0, uv swap 1, line flag 540");

  // DMA_CONFIG1 整字写值：UV_WID 1（[31:28]）、Y_WID 2（[27:24]）、存储格式 0（[15:12]）、
  // ABANDON_EN 1（bit0）→ 0x12000001。
  Check (HrxDmaConfig1Word (lay1080.StoreFormat) == 0x12000001u,
         "board 1080p RGB: DMA_CONFIG1 word is 0x12000001 (uv_wid 1, y_wid 2, store 0, abandon 1)");
  Check (((HrxDmaConfig1Word (lay1080.StoreFormat) & HRX_CTRL_DMA_STORE_MASK) >> HRX_CTRL_DMA_STORE_SHIFT) == 0u &&
         ((HrxDmaConfig1Word (lay1080.StoreFormat) & HRX_CTRL_DMA_UV_WID_MASK) >> HRX_CTRL_DMA_UV_WID_SHIFT) == 1u &&
         ((HrxDmaConfig1Word (lay1080.StoreFormat) & HRX_CTRL_DMA_Y_WID_MASK) >> HRX_CTRL_DMA_Y_WID_SHIFT) == 2u &&
         (HrxDmaConfig1Word (lay1080.StoreFormat) & HRX_CTRL_DMA_ABANDON_EN) == 1u,
         "board 1080p RGB: DMA_CONFIG1 fields [15:12]=0, UV_WID 1, Y_WID 2, ABANDON_EN 1");

  // DMA_CONFIG6 读改写 uv_swap_en（bit9）：RGB 置 1，其余位（两个翻转使能 0x30、DMA_EN 等）不动。
  Check (HrxDmaConfig6Update (0x00000030u, lay1080.UvSwapEn) == 0x00000230u,
         "board 1080p RGB: DMA_CONFIG6 update sets bit 9 and keeps 0x30");

  // DMA_CONFIG7 整字写值：行标志行号 540 在 [31:16]、锁定帧数 2 在 [11:0] → 0x021C0002。
  Check (HrxDmaConfig7Word (lay1080.LineFlag) == 0x021C0002u,
         "board 1080p RGB: DMA_CONFIG7 word is 0x021C0002 (line flag 540, lock frames 2)");
  Check (((HrxDmaConfig7Word (lay1080.LineFlag) & HRX_CTRL_DMA_LINE_FLAG_MASK) >> HRX_CTRL_DMA_LINE_FLAG_SHIFT) == 540u &&
         (HrxDmaConfig7Word (lay1080.LineFlag) & HRX_CTRL_DMA_LOCK_FRAME_MASK) == 2u,
         "board 1080p RGB: DMA_CONFIG7 line number 540 and lock frame count 2");

  // DMA_CONFIG4 的打开位：0x1E7（bit0、1、2、5、6、7、8，七个中断）；bit3（时序不符）与
  // bit4（假帧结束）两个中断不开（frame-dma/design.md 的"配置与开始"）。
  Check (HRX_CTRL_DMA_INT_OPEN_MASK == 0x1E7u,
         "the opened interrupt bits of DMA_CONFIG4 are 0x1E7 (bits 0, 1, 2, 5, 6, 7, 8)");
  Check (HRX_CTRL_DMA_INT_OPEN_MASK ==
         (HRX_CTRL_DMA_INT_BUS_ERROR | HRX_CTRL_DMA_INT_FIFO_UNDERFLOW |
          HRX_CTRL_DMA_INT_FIFO_OVERFLOW | HRX_CTRL_DMA_INT_AXI_UNFINISH |
          HRX_CTRL_DMA_INT_LOCK_DISABLE | HRX_CTRL_DMA_INT_DMA_IDLE |
          HRX_CTRL_DMA_INT_LINE_FLAG),
         "the open mask is the union of the seven interrupt enable bits");
  Check ((HRX_CTRL_DMA_INT_OPEN_MASK & 0x00000018u) == 0u,
         "bit 3 (timing mismatch) and bit 4 (false frame end) stay closed");

  // 4:2:2（NV16）：存储格式 4，uv_swap_en 清 0（表 25-17：格式为 YCbCr422 时置 0），其余位不动。
  MakeSignal (&sig422, 1u, 1920u, 1080u, 0u, HRX_COLOR_FMT_422, 24u);
  Check (HrxFrameLayoutCompute (&sig422, &lay422) == HRX_UNSUPPORTED_NONE && lay422.StoreFormat == 4u &&
         lay422.UvSwapEn == 0u && lay422.LineFlag == 540u,
         "1920x1080 4:2:2 layout: store 4, uv swap 0, line flag 540");
  Check (HrxDmaConfig1Word (lay422.StoreFormat) == 0x12004001u,
         "1920x1080 4:2:2: DMA_CONFIG1 word is 0x12004001 (store 4)");
  Check (HrxDmaConfig6Update (0x00000230u, lay422.UvSwapEn) == 0x00000030u,
         "4:2:2: DMA_CONFIG6 update clears bit 9 and keeps 0x30");
  Check (HrxDmaConfig7Word (lay422.LineFlag) == 0x021C0002u,
         "1920x1080 4:2:2: DMA_CONFIG7 word is 0x021C0002 (line flag 540, lock frames 2)");
}

// =====================================================================================================================
// 帧 DMA 的"开始"挡标志（节名 dma start fence，hrx_calc.h 的 HrxDmaStartGate）：设备停止、意外
// 移除、移除、进入 D3 与关机通知五条收尾路径在调"停止"之前置位设备级挡标志，"开始"在入口与取闸
// 之后各判一次，置位时不打开 DMA（frame-dma/design.md 的"开始与停止持单飞闸"）。FRAME 导出与
// 采集引脚按同一规则领取 DMA 占用凭据（avstream/design.md 的"引脚与帧交付"的占用序列）。
// 输入：信号描述是开发板实测的 1080p 读数（BoardRawDiag）经 HrxSignalDecode 得到的，判为受支持、
// 帧布局可建成（计划已建成）；收尾置挡之后"停止"关掉 DMA、引脚置重试与回到 D0 清挡的先后在开发板
// 上没有出现过（触发难，以代码审查为主），先后是设想值。
// =====================================================================================================================
void
TestDmaStartFence (void)
{
  HRX_SIGNAL       sig;
  HRX_FRAME_LAYOUT layout;
  const uint64_t   now = 14543978310ull;   // 开发板实测：帧导出的 isr time（100 ns）
  uint64_t         owner = 0ull, serial = 41ull, diagTok = 0ull, pinTok = 0ull;

  Section ("dma start fence");

  // 判定次序：挡标志排第一，其次是开关，最后是控制状态。挡标志 1（还没写过原因）与 2（已写过）
  // 都判 FENCED。
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_OPEN,
         "no fence, the device is on, control state IDLE -> the frame DMA may open");
  Check (HrxDmaStartGate (1u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_FENCED,
         "fence 1 (the reason is not written yet) -> FENCED");
  Check (HrxDmaStartGate (2u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_FENCED,
         "fence 2 (the reason is already written) -> FENCED");
  Check (HrxDmaStartGate (1u, 0u, HRX_CTRL_STATE_OFF) == HRX_DMA_START_FENCED,
         "the fence is judged before the switch and the control state");
  Check (HrxDmaStartGate (0u, 0u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_DISABLED,
         "switch 0 -> DISABLED");
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_OFF) == HRX_DMA_START_NOT_IDLE,
         "control state OFF -> NOT_IDLE");
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_WAIT) == HRX_DMA_START_NOT_IDLE,
         "control state WAIT -> NOT_IDLE");
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_FAILED) == HRX_DMA_START_NOT_IDLE,
         "control state FAILED -> NOT_IDLE");

  // 收尾序列的先后。真实输入：开发板实测的 1080p 读数解码出的信号描述——受支持、计划可建成。
  HrxSignalDecode (&BoardRawDiag, &sig);
  Check (sig.Locked == 1u && sig.Width == 1920u && sig.Height == 1080u &&
         HrxSignalUnsupported (&sig) == HRX_UNSUPPORTED_NONE &&
         HrxFrameLayoutCompute (&sig, &layout) == HRX_UNSUPPORTED_NONE,
         "board reading 0x01111020 decodes to a supported 1920x1080 signal whose plan is built");

  // 引脚打开过 DMA，收尾置挡之后"停止"把它关掉：引脚按"DMA 丢失"处置（代号未变）。
  Check (HrxPinDmaLost (1u, 0u, 1u) == 1u,
         "expect open 1, dma open 0 after the teardown stop, same generation -> DMA lost");
  // 引脚置"开始"重试，处理函数此刻重试。
  Check (HrxPinStartRetryDue (1u, 1u, 1u, 0u, now, now) == 1u,
         "start retry pending, plan ready, same generation, dma closed, retry time reached -> retry now");
  // 下电之前控制状态仍是 IDLE：挡标志先判，DMA 不打开。对照是起点的判定（没有挡标志时打开），
  // 也就是原单的窗口。
  Check (HrxDmaStartGate (1u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_FENCED &&
         HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_OPEN,
         "before power off the control state is still IDLE: fenced -> FENCED, unfenced -> OPEN");
  // "开始"成功返回而没有打开 DMA：引脚保留重试（返回错误会让它停在黑帧）。
  Check (HrxPinStartNeedsRetry (1u, 0u, 1u, 0u) == 1u,
         "start succeeded without opening the dma -> the pin keeps the retry");
  // 下电之后控制状态是 OFF，仍然 FENCED；回到 D0、清挡、重新上电之后可以打开。
  Check (HrxDmaStartGate (1u, 1u, HRX_CTRL_STATE_OFF) == HRX_DMA_START_FENCED,
         "after power off (control state OFF) the fence still keeps the dma closed");
  Check (HrxDmaStartGate (0u, 1u, HRX_CTRL_STATE_IDLE) == HRX_DMA_START_OPEN,
         "after returning to D0 and clearing the fence a new start may open the dma");

  // 导出与引脚按同一规则领、放占用凭据：起始 owner 0、serial 41。
  Check (HrxPinDmaClaimGated (&owner, &serial, &diagTok, 0u) == 1u &&
         diagTok == 42ull && owner == 42ull,
         "the FRAME export claims token 42 while nobody owns the dma");
  pinTok = 0ull;
  Check (HrxPinDmaClaimGated (&owner, &serial, &pinTok, 0u) == 0u && pinTok == 0ull &&
         owner == 42ull,
         "while the export owns the dma a capture pin cannot claim and gets no token");
  HrxPinDmaRelease (&owner, diagTok, 1u);
  Check (owner == 0ull && HrxPinDmaClaimGated (&owner, &serial, &pinTok, 0u) == 1u &&
         pinTok == 43ull,
         "a successful export stop releases the claim; the pin then claims token 43");
  diagTok = 0ull;
  Check (HrxPinDmaClaimGated (&owner, &serial, &diagTok, 0u) == 0u && diagTok == 0ull,
         "while the pin owns the dma the FRAME export cannot claim");
  HrxPinDmaRelease (&owner, pinTok, 0u);
  Check (owner == 43ull && HrxPinDmaClaimGated (&owner, &serial, &diagTok, 0u) == 0u,
         "a failed pin stop keeps token 43 and the export stays refused");
  // 适配器释放期间（DmaResourceRelease 为 1）即使 owner 已清也不能领下一轮。
  owner = 0ull;
  Check (HrxPinDmaClaimGated (&owner, &serial, &diagTok, 1u) == 0u && owner == 0ull &&
         HrxPinDmaClaimGated (&owner, &serial, &diagTok, 0u) == 1u && diagTok == 44ull,
         "the resource release refuses a new claim; after it ends the export claims token 44");
}

