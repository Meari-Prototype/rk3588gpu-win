// test_ddi.c：hosttest_core 的用例之一，覆盖 DDI 接口、查询与诊断——日志环、CollectDiagnosticInfo、Escape 信封 ABI、
//   接口版本与级别、新 DDI 槽、内核态 CPU 事件、QueryAdapterInfo 的新类型、呈现时长查询、3.2 特性表、固件路径与重装、
//   QueryInterface 名表、半虚拟化与虚拟机进程的策略、硬件性能计数器、DEV_QUERY 布局、Escape 追加块、时基与历史缓冲、
//   诊断报告与显示诊断接口。
// 各节的说明见 test/hosttest_core.c 开头。本文件单独编译，同 test/hosttest_core.c、其余 test/core/test_*.c 与 driver 下的
//   纯逻辑源文件链接成 hosttest_core.exe（test/run-core.ps1）；节的先后由 hosttest_core.c 的 main 决定。
//   跨文件共用的常量、类型、模拟器与各节入口在 hosttest_core.h 声明；只在本文件用到的辅助保持 static。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "hosttest_core.h"

// KMD-DIAG-KLOG logring：内核日志环的纯逻辑——落盘唤醒的阈值判断、overwritten 记号行的拼法、
// 最老内容的位置，以及用环模拟验证"板上那次 746 KB 的突发不丢"。
// 板上真值取自新路径那两次回归：记号 532920、13037、6307、340、113724 字节；半行那一条原文是
// "D pg update: process FFFF8A88436CB6" 后面直接接记号；
// 0.3 s 写进 746533 字节、丢 75453、16 ms 里 12 轮。
// 文件轮转的判断、改名失败后的下一次阈值与 rotated 记号行：第一次轮转的长度 68971574（阈值 67108864）、
// 之后文件长到 3675250119 字节也没再轮转，新文件第一行是 rotated 记号。
static int
MarkerIs (const char *Want, uint64_t Lost, int AtLineStart)
{
  char     Buf[GPU_LOG_MARK_MAX];
  uint32_t N = GpuLogOverwrittenMarker(Buf, (uint32_t)sizeof(Buf), Lost, AtLineStart);

  return (N == strlen(Want) && memcmp(Buf, Want, N) == 0);
}

// rotated 记号行
static int
RotateMarkerIs (const char *Want, uint64_t OldBytes)
{
  char     Buf[GPU_LOG_ROTATE_MAX];
  uint32_t N = GpuLogRotateMarker(Buf, (uint32_t)sizeof(Buf), OldBytes);

  return (N == strlen(Want) && memcmp(Buf, Want, N) == 0);
}

// 环的模拟。Ring = 环字节数，High = 叫醒阈值，Chunk = 一轮取多少，RoundUs = 一轮耗时（写穿刷盘为主）。
// Prod[i] = 第 i 毫秒写进环的字节数；跑完生产再空转 SIM_DRAIN_MS 毫秒，让落盘线程把环抽干。
// 覆盖判断用 log.c 同一份 GpuLogRingOldest。返回丢掉的字节数，*Peak 回峰值"没落盘"的量。
#define SIM_DRAIN_MS 2000
static uint64_t
SimRingLost (uint32_t Ring, uint32_t High, uint32_t Chunk, uint32_t RoundUs,
             const uint32_t *Prod, int Ms, uint64_t *Peak)
{
  uint64_t Total = 0;
  uint64_t Persisted = 0;
  uint64_t Lost = 0;
  uint64_t Next = 0;                                   // 落盘线程空闲下来的时刻（µs）
  uint64_t PeakBacklog = 0;
  int      Started = 0;
  int      i;

  for (i = 0; i < Ms + SIM_DRAIN_MS; i++) {
    uint64_t Now = (uint64_t)(i + 1) * 1000;

    if (i < Ms) {
      Total += Prod[i];
    }
    if (!Started && Total - Persisted >= High) {
      Started = 1;                                     // 没落盘的量到阈值：叫醒
      Next = Now;
    }
    while (Started && Next <= Now && Persisted < Total) {
      uint64_t Oldest = GpuLogRingOldest(Total, Ring);
      uint64_t N;

      if (Next < Now) {
        Next = Now;                                    // 空闲过一段：这一轮从现在开始
      }
      if (Persisted < Oldest) {                        // 这一轮开写时环已经盖掉了这个位置
        Lost += Oldest - Persisted;
        Persisted = Oldest;
      }
      N = Total - Persisted;
      if (N > Chunk) {
        N = Chunk;
      }
      Persisted += N;
      Next += RoundUs;
    }
    if (Total - Persisted > PeakBacklog) {
      PeakBacklog = Total - Persisted;
    }
  }
  *Peak = PeakBacklog;
  return Lost;
}

void
TestLogring (void)
{
  char     Buf[GPU_LOG_MARK_MAX];
  GPU_LOG_ROTATE_STEP Steps[GPU_LOG_KEEP_MAX];
  int      Bad;
  uint32_t N;
  uint32_t i;
  uint32_t Prod[300];
  uint64_t Lost;
  uint64_t Peak;

  Section("KMD-DIAG-KLOG logring");

  // 阈值判断：两个条件都要——①没落盘的够多；②距上次叫醒又新写了够多
  Check(GpuLogShouldWake(0, 0, 0, GPU_LOG_PERSIST_HIGH) == 0, "阈值：环空 → 不叫");
  Check(GpuLogShouldWake(GPU_LOG_PERSIST_HIGH - 1, 0, 0, GPU_LOG_PERSIST_HIGH) == 0, "阈值：差一个字节 → 不叫");
  Check(GpuLogShouldWake(GPU_LOG_PERSIST_HIGH, 0, 0, GPU_LOG_PERSIST_HIGH) == 1, "阈值：正好 128 KB → 叫");
  Check(GpuLogShouldWake(GPU_LOG_PERSIST_HIGH, 0, GPU_LOG_PERSIST_HIGH, GPU_LOG_PERSIST_HIGH) == 0,
        "阈值：文件打不开、这个量已经叫过（Mark = Total）→ 不再叫，免得每行都叫一次");
  Check(GpuLogShouldWake(GPU_LOG_PERSIST_HIGH * 2, 0, GPU_LOG_PERSIST_HIGH, GPU_LOG_PERSIST_HIGH) == 1,
        "阈值：又叫过之后又攒够 128 KB → 再叫");
  Check(GpuLogShouldWake(GPU_LOG_PERSIST_HIGH * 2, GPU_LOG_PERSIST_HIGH * 2, GPU_LOG_PERSIST_HIGH * 2, GPU_LOG_PERSIST_HIGH) == 0,
        "阈值：刚落完盘（Mark = Persisted = Total）→ 不叫");
  // 板上真值：0.3 s 的突发写进 746533 字节，其中丢 75453（256 KB 的环兜不住）
  Check(GpuLogShouldWake(746533ull, 0, 0, GPU_LOG_PERSIST_HIGH) == 1,
        "阈值：板上那次 746 KB 的突发 → 叫（这个量够叫 5 次）");
  Check(GpuLogShouldWake(746533ull, 746533ull - GPU_LOG_PERSIST_HIGH + 1, 746533ull, GPU_LOG_PERSIST_HIGH) == 0,
        "阈值：这个量已经落掉一半只差一个字节、上次也已是它叫的 → 不叫");
  Check(GpuLogShouldWake(100, 200, 0, GPU_LOG_PERSIST_HIGH) == 0 && GpuLogShouldWake(100, 0, 200, GPU_LOG_PERSIST_HIGH) == 0,
        "阈值：位置超前（不可能）→ 按不叫处理");
  Check(GPU_LOG_RING_SIZE == 0x200000u && (GPU_LOG_RING_SIZE & (GPU_LOG_RING_SIZE - 1)) == 0 &&
        GPU_LOG_PERSIST_HIGH == 0x20000u && GPU_LOG_CHUNK == 0x10000u,
        "常量：环 %u 字节（2 的幂）、阈值固定 %u（不是环的一半）、一块 %u",
        (unsigned)GPU_LOG_RING_SIZE, (unsigned)GPU_LOG_PERSIST_HIGH, (unsigned)GPU_LOG_CHUNK);

  // 最老内容的位置：环里能留住的起点
  Check(GpuLogRingOldest(0, GPU_LOG_RING_SIZE) == 0 && GpuLogRingOldest(GPU_LOG_RING_SIZE, GPU_LOG_RING_SIZE) == 0 &&
        GpuLogRingOldest(GPU_LOG_RING_SIZE + 1, GPU_LOG_RING_SIZE) == 1 &&
        GpuLogRingOldest(5u * 1024 * 1024, GPU_LOG_RING_SIZE) == 5u * 1024 * 1024 - GPU_LOG_RING_SIZE,
        "最老位置：不到一个环从 0 起，超过就减一个环");

  // 板上 119.7～120.0 s 的形状——最忙的 10 ms 约 100 KB，0.3 s 共 746533 字节。
  // 这里把 100 KB/10 ms 的尖峰撑 50 ms（比板上那一次更狠），看两种配置的差别。
  for (i = 0; i < 300; i++) {
    Prod[i] = (i < 50) ? 10000u : (i < 100) ? 3000u : 480u;
  }
  // 一轮 1330 µs 是板上实测（16 ms 里 12 轮）
  Lost = SimRingLost(GPU_LOG_RING_SIZE, GPU_LOG_PERSIST_HIGH, GPU_LOG_CHUNK, 1330, Prod, 300, &Peak);
  Check(Lost == 0, "突发：2 MB 环 + 128 KB 阈值 + 64 KiB 一块兜住那 746 KB（峰值没落盘 %llu 字节）",
        (unsigned long long)Peak);
  Lost = SimRingLost(0x40000u, 0x20000u, 0x1000u, 1330, Prod, 300, &Peak);
  Check(Lost > 0, "突发：换回 256 KB 环 + 4 KiB 一块就丢（%llu 字节；板上那次 75453）——两处都得改",
        (unsigned long long)Lost);
  // 最坏情况：落盘线程整段突发都被挡住（一轮 1 s）。2 MB 减去 128 KB 的阈值要兜住 746 KB
  Lost = SimRingLost(GPU_LOG_RING_SIZE, GPU_LOG_PERSIST_HIGH, GPU_LOG_CHUNK, 1000000, Prod, 300, &Peak);
  Check(Lost == 0 && Peak <= GPU_LOG_RING_SIZE,
        "最坏情况：0.3 s 一次都没落盘，2 MB 也兜得住（峰值 %llu，环 %u）",
        (unsigned long long)Peak, (unsigned)GPU_LOG_RING_SIZE);
  Lost = SimRingLost(0x40000u, 0x20000u, 0x1000u, 1000000, Prod, 300, &Peak);
  Check(Lost > 0, "最坏情况：同样被挡住，256 KB 环丢 %llu 字节", (unsigned long long)Lost);

  // 记号行：行首补换行、十进制、结尾换行
  Check(MarkerIs("--- rk3588gpu: 340 log bytes overwritten before they reached the file\n", 340, 1),
        "记号：行首、340 字节");
  Check(MarkerIs("\n--- rk3588gpu: 340 log bytes overwritten before they reached the file\n", 340, 0),
        "记号：上一个字节不是换行 → 前面补一个换行");
  Check(MarkerIs("--- rk3588gpu: 0 log bytes overwritten before they reached the file\n", 0, 1), "记号：0 字节");
  Check(MarkerIs("--- rk3588gpu: 532920 log bytes overwritten before they reached the file\n", 532920, 1) &&
        MarkerIs("--- rk3588gpu: 13037 log bytes overwritten before they reached the file\n", 13037, 1) &&
        MarkerIs("--- rk3588gpu: 6307 log bytes overwritten before they reached the file\n", 6307, 1) &&
        MarkerIs("--- rk3588gpu: 113724 log bytes overwritten before they reached the file\n", 113724, 1),
        "记号：板上那四次的字节数逐字对上（532920 / 13037 / 6307 / 113724）");
  Check(MarkerIs("--- rk3588gpu: 18446744073709551615 log bytes overwritten before they reached the file\n",
                 0xFFFFFFFFFFFFFFFFull, 1),
        "记号：2^64-1 是 20 位，缓冲还够");

  // 半行那一条：板上原文黏在一起，补换行后记号自成一行（15 + 5 位 + 52 = 72，加前导换行 73）
  N = GpuLogOverwrittenMarker(Buf, (uint32_t)sizeof(Buf), 13037, 0);
  Check(N == 73 && Buf[0] == '\n' && strncmp(Buf + 1, "--- rk3588gpu: 13037", 20) == 0,
        "半行：\"D pg update: process FFFF8A88436CB6\" 之后是换行再记号（原来黏成一行，按行截段的脚本认错）");
  Check(Buf[1] == '-' && Buf[2] != '[', "半行：记号行不以 '[' 开头，按 \"[时间] L\" 判级别的脚本不会把它数成 E/W");

  // 缓冲不够时回 0：调用者别写半行
  Check(GpuLogOverwrittenMarker(Buf, 69, 340, 1) == 0 && GpuLogOverwrittenMarker(Buf, 70, 340, 0) == 0,
        "缓冲：差一个字节（69 与 70）→ 0");
  Check(GpuLogOverwrittenMarker(NULL, 96, 340, 1) == 0, "缓冲：Buf 为空 → 0");
  for (i = 0; i < GPU_LOG_MARK_MAX; i++) {
    Buf[i] = 'x';
  }
  N = GpuLogOverwrittenMarker(Buf, (uint32_t)sizeof(Buf), 340, 1);
  Check(N == 70 && Buf[N] == 'x', "缓冲：只写到第 %u 个字节，后面的字节不碰", (unsigned)N);

  // 轮转判断。板上第一次轮转的长度 68971574，阈值 67108864（超 1862710）；之后文件长到 3675250119 字节，
  // .log.1 的修改时间停在轮转那一刻没动
  Check(GpuLogShouldRotate(67108864ull - 1, 67108864ull, 1, 1) == 0, "轮转：差一个字节 → 不转");
  Check(GpuLogShouldRotate(67108864ull, 67108864ull, 1, 1) == 1, "轮转：正好到阈值、在行首 → 转");
  Check(GpuLogShouldRotate(68971574ull, 67108864ull, 1, 1) == 1, "轮转：板上那次的 68971574（超阈值 1862710）→ 转");
  Check(GpuLogShouldRotate(3675250119ull, 67108864ull, 1, 1) == 1,
        "轮转：轮转后又写了 3675250119 字节 → 仍该转（旧代码只在风险点里判，线程从不判）");
  // 块尾不是换行（环覆盖把一段截在半行上）：还有数据就等下一块，没有更多数据就不再等
  Check(GpuLogShouldRotate(68971574ull, 67108864ull, 0, 1) == 0, "轮转：停在半行、还有数据 → 等下一块");
  Check(GpuLogShouldRotate(68971574ull, 67108864ull, 0, 0) == 1,
        "轮转：停在半行、没有更多数据 → 不再等，就在半行处断开（一直等下去就永远不轮转）");
  Check(GpuLogShouldRotate(68971574ull, 3676298695ull, 1, 0) == 0, "轮转：改名失败把阈值推到 3676298695 之后 → 不转");
  // 改名失败后的下一次阈值 = 当前长度 + 1 MiB
  Check(GpuLogNextRotateAt(3675250119ull, 1048576ull) == 3676298695ull, "下次阈值：3675250119 + 1 MiB = 3676298695");
  Check(GpuLogNextRotateAt(68971574ull, 1048576ull) == 70020150ull, "下次阈值：68971574 + 1 MiB = 70020150");
  Check(GpuLogNextRotateAt(0, 1048576ull) == 1048576ull, "下次阈值：长度为 0 时就是 1 MiB");
  Check(GpuLogNextRotateAt(0xFFFFFFFFFFFFFFFFull, 1) == 0xFFFFFFFFFFFFFFFFull, "下次阈值：接近 2^64 不回绕");

  // 单份上限与保留份数：两个注册表值的上下限与缺省。开发板实测 .log.1 是 67109316 字节（调试级约 24 分钟写满一份，
  // 约 2.7 MiB/分钟），缺省 64 MiB 加 4 份留下的证据约 96 分钟；只留一份时约 24 分钟前的证据就没了
  Check(GPU_LOG_FILE_MB_DEFAULT == 64u && GPU_LOG_KEEP_DEFAULT == 4u &&
        GPU_LOG_FILE_MB_MIN == 8u && GPU_LOG_FILE_MB_MAX == 512u && GPU_LOG_KEEP_MIN == 2u && GPU_LOG_KEEP_MAX == 8u,
        "常量：缺省 %u MiB 与 %u 份，上限 %u~%u MiB、%u~%u 份",
        (unsigned)GPU_LOG_FILE_MB_DEFAULT, (unsigned)GPU_LOG_KEEP_DEFAULT, (unsigned)GPU_LOG_FILE_MB_MIN,
        (unsigned)GPU_LOG_FILE_MB_MAX, (unsigned)GPU_LOG_KEEP_MIN, (unsigned)GPU_LOG_KEEP_MAX);
  Bad = 9;
  Check(GpuLogLimitBytes(64, &Bad) == 67108864ull && Bad == 0, "上限：64 MiB = 67108864 字节，不越界");
  Check(GpuLogLimitBytes(8, &Bad) == 8388608ull && Bad == 0, "上限：下限 8 MiB = 8388608 字节，收");
  Check(GpuLogLimitBytes(512, &Bad) == 536870912ull && Bad == 0, "上限：上限 512 MiB = 536870912 字节，收");
  Bad = 0;
  Check(GpuLogLimitBytes(0, &Bad) == 67108864ull && Bad == 1, "上限：0 越界 → 64 MiB 并置位（写一行警告）");
  Bad = 0;
  Check(GpuLogLimitBytes(GPU_LOG_FILE_MB_MIN - 1, &Bad) == 67108864ull && Bad == 1, "上限：7 越界 → 64 MiB");
  Bad = 0;
  Check(GpuLogLimitBytes(GPU_LOG_FILE_MB_MAX + 1, &Bad) == 67108864ull && Bad == 1, "上限：513 越界 → 64 MiB");
  Bad = 0;
  Check(GpuLogLimitBytes(0xFFFFFFFFu, &Bad) == 67108864ull && Bad == 1, "上限：0xFFFFFFFF 越界 → 64 MiB");
  Bad = 9;
  Check(GpuLogKeepFiles(4, &Bad) == 4u && Bad == 0 && GpuLogKeepFiles(GPU_LOG_KEEP_MIN, &Bad) == 2u &&
        GpuLogKeepFiles(GPU_LOG_KEEP_MAX, &Bad) == 8u, "份数：2、4、8 都在范围内");
  Bad = 0;
  Check(GpuLogKeepFiles(0, &Bad) == 4u && Bad == 1, "份数：0 越界 → 4 份并置位");
  Bad = 0;
  Check(GpuLogKeepFiles(1, &Bad) == 4u && Bad == 1, "份数：1 越界（1 份等于不留旧文件）→ 4 份");
  Bad = 0;
  Check(GpuLogKeepFiles(GPU_LOG_KEEP_MAX + 1, &Bad) == 4u && Bad == 1, "份数：9 越界 → 4 份");
  Bad = 0;
  Check(GpuLogKeepFiles(0xFFFFFFFFu, &Bad) == 4u && Bad == 1, "份数：0xFFFFFFFF 越界 → 4 份");

  // 轮转的改名计划：最老的一份删除、其余后移一位、当前文件成为第 1 代
  Check(GpuLogRotatePlan(4, Steps, 8) == 4 && Steps[0].From == 3 && Steps[0].To == 0 && Steps[1].From == 2 &&
        Steps[1].To == 3 && Steps[2].From == 1 && Steps[2].To == 2 && Steps[3].From == 0 && Steps[3].To == 1,
        "计划 4 份：删 .log.3、.log.2→.log.3、.log.1→.log.2、当前→.log.1");
  Check(GpuLogRotatePlan(2, Steps, 8) == 2 && Steps[0].From == 1 && Steps[0].To == 0 &&
        Steps[1].From == 0 && Steps[1].To == 1,
        "计划 2 份：删 .log.1、当前→.log.1（与只留一份的老做法相同）");
  Check(GpuLogRotatePlan(8, Steps, 8) == 8 && Steps[0].From == 7 && Steps[0].To == 0 && Steps[1].From == 6 &&
        Steps[1].To == 7 && Steps[6].From == 1 && Steps[6].To == 2 && Steps[7].From == 0 && Steps[7].To == 1,
        "计划 8 份：删 .log.7 之后依次后移，最后当前→.log.1");
  for (i = 0; i < 7; i++) {
    Check(GpuLogRotatePlan(i + 2, Steps, 8) == i + 2, "计划 %u 份：%u 步（删除 1 步、后移 %u 步、改名 1 步）",
          (unsigned)(i + 2), (unsigned)(i + 2), (unsigned)i);
    Check(GpuLogRotatePlan(i + 2, Steps, 8) == i + 2 && Steps[0].From == i + 1 && Steps[0].To == 0,
          "计划 %u 份：最老的一份是 .log.%u（删除）", (unsigned)(i + 2), (unsigned)(i + 1));
  }
  Check(GpuLogRotatePlan(1, Steps, 8) == 0 && GpuLogRotatePlan(9, Steps, 8) == 0 && GpuLogRotatePlan(0, Steps, 8) == 0,
        "计划：份数越界 → 0 步（不动文件，按改名失败处理）");
  Check(GpuLogRotatePlan(4, Steps, 3) == 0 && GpuLogRotatePlan(4, NULL, 8) == 0, "计划：缓冲放不下、Steps 为空 → 0 步");

  // 改由注册表给上限之后，同样的板值判在不同上限下的结果：128 MiB 时那块 67109316 字节的文件还不该转
  Check(GpuLogShouldRotate(67109316ull, GpuLogLimitBytes(64, &Bad), 1, 0) == 1 &&
        GpuLogShouldRotate(67109316ull, GpuLogLimitBytes(128, &Bad), 1, 0) == 0,
        "上限 128 MiB：开发板上的 67109316 字节（.log.1 的大小）不转；缺省的 64 MiB 判它该转");
  Check(RotateMarkerIs("--- rk3588gpu: log rotated, previous 67109316 bytes are in rk3588gpu-kernel.log.1\n", 67109316ull),
        "rotated 记号：开发板实测 .log.1 的 67109316 字节逐字对上");
  // rotated 记号行：板上新文件的第一行
  Check(RotateMarkerIs("--- rk3588gpu: log rotated, previous 68971574 bytes are in rk3588gpu-kernel.log.1\n", 68971574ull),
        "rotated 记号：与板上文件第一行逐字相同");
  Check(RotateMarkerIs("--- rk3588gpu: log rotated, previous 0 bytes are in rk3588gpu-kernel.log.1\n", 0),
        "rotated 记号：0 字节");
  Check(RotateMarkerIs("--- rk3588gpu: log rotated, previous 18446744073709551615 bytes are in rk3588gpu-kernel.log.1\n",
                       0xFFFFFFFFFFFFFFFFull), "rotated 记号：2^64-1 是 20 位，缓冲还够");
  Check(GpuLogRotateMarker(Buf, 81, 68971574ull) == 0 && GpuLogRotateMarker(Buf, 82, 68971574ull) == 82,
        "rotated 记号：82 字节的记号，缓冲差一个字节（81）→ 0");
  Check(GpuLogRotateMarker(NULL, GPU_LOG_ROTATE_MAX, 68971574ull) == 0, "rotated 记号：Buf 为空 → 0");
  for (i = 0; i < GPU_LOG_ROTATE_MAX; i++) {
    Buf[i] = 'x';
  }
  N = GpuLogRotateMarker(Buf, (uint32_t)sizeof(Buf), 68971574ull);
  Check(N == 82 && Buf[N] == 'x', "rotated 记号：只写到第 %u 个字节，后面的字节不碰", (unsigned)N);
  Check(Buf[0] == '-' && Buf[1] == '-' && Buf[2] == '-', "rotated 记号：不以 '[' 开头，按 \"[时间] L\" 判级别的脚本不会数成 E/W");

  // 新内容里有没有 W/E 行：写入时记下最近一行 W/E 的行首位置（+1），判定只比两个数
  Check(GpuLogWarnSince(0, 0, 100) == 0, "W/E 判定：还没写过 W/E 行 → 0");
  Check(GpuLogWarnSince(41, 40, 100) == 1, "W/E 判定：W 行在 From 处（行首 40）→ 1");
  Check(GpuLogWarnSince(40, 40, 100) == 0, "W/E 判定：W 行在 From 之前（行首 39）→ 0");
  Check(GpuLogWarnSince(100, 40, 100) == 1 && GpuLogWarnSince(101, 40, 100) == 0, "W/E 判定：行首 99 在区间内、行首 100 = End 不在");
  Check(GpuLogWarnSince((uint64_t)GPU_LOG_RING_SIZE * 3 + 1, (uint64_t)GPU_LOG_RING_SIZE * 2, (uint64_t)GPU_LOG_RING_SIZE * 4) == 1,
        "W/E 判定：两次调用之间写满两个环，不必扫环也能判出");
}

// KMD-DIAG-ETW diaginfo：CollectDiagnosticInfo 的两个字符串与数据块长度。纯函数在 driver\diaginfo.h。
// 板上真值取自 tools\board\startfail.ps1 的 Inject 点表（注入点 1～10 的状态码就是 StartDevice 实际返回的码）
// 与 -Broken（bit 8，0x100）的写法一致（开发板实测）。
// SDK 的 DXGK_DIAGNOSTICINFO_TYPE 只有 1 AddDevice、2 StartDevice、3 黑屏，没有"未定"值；
// "未定/表外"按 0 与 4 喂，两个字符串不随类型变（dispmprt.h 的 DXGK_DIAGNOSTICINFO_TYPE）。
void
TestDiaginfo (void)
{
  static const struct {
    uint32_t    Point;
    uint32_t    Status;      // startfail.ps1 的 Expect：注入点返回的状态码
    const char *Token;
  } Pts[] = {
    { 1u,  0xC00000B5u, "BEFORE_POWER_ON" },
    { 2u,  0xC00000B5u, "AFTER_POWER_ON" },
    { 3u,  0xC00000B5u, "AFTER_SOFT_RESET" },
    { 4u,  0xC000007Bu, "AFTER_L2_ON" },
    { 5u,  0xC00000B5u, "AFTER_FW_LOAD" },
    { 6u,  0xC0000483u, "AFTER_FW_START" },
    { 7u,  0xC0000483u, "AFTER_ENGINE_START" },
    { 8u,  0xC0000483u, "BEFORE_START_OK" },
    { 9u,  0xC0000182u, "BEFORE_RESOURCES" },
    { 10u, 0xC000009Au, "AFTER_MMIO_MAP" },
  };
  RKG_DIAG_INFO_INPUT In;
  RKG_DIAG_INFO_INPUT Other;
  char                Bucket[RKG_DIAG_BUCKET_SIZE + 2];
  char                Desc[RKG_DIAG_DESCRIPTION_SIZE + 2];
  char                Want[192];
  uint32_t            i;
  uint32_t            N;

  Section("KMD-DIAG-ETW diaginfo");

  memset(&In, 0, sizeof(In));
  In.HasDevice = 1;
  In.Version = "0.0.1022.2300";
  In.Type = 2;

  // 板上注入点 1～10：BucketingString 与 DescriptionString 都按该点实际返回的码写
  for (i = 0; i < sizeof(Pts) / sizeof(Pts[0]); i++) {
    In.StartFailAt = Pts[i].Point;
    In.StartFailHit = 1;
    In.Status = (int32_t)Pts[i].Status;
    memset(Bucket, 'x', sizeof(Bucket));
    N = RkgDiagBucket(&In, Bucket, RKG_DIAG_BUCKET_SIZE);
    snprintf(Want, sizeof(Want), "RK3588GPU_START_STEP_%s_%08X", Pts[i].Token, Pts[i].Status);
    Check(strcmp(Bucket, Want) == 0 && N == (uint32_t)strlen(Want), "注入点 %u：%s", Pts[i].Point, Bucket);
    memset(Desc, 'x', sizeof(Desc));
    N = RkgDiagDescription(&In, Desc, RKG_DIAG_DESCRIPTION_SIZE);
    snprintf(Want, sizeof(Want), "rk3588gpu_0.0.1022.2300:_start_failed_at_%s,_status_0x%08X", Pts[i].Token,
             Pts[i].Status);
    Check(strcmp(Desc, Want) == 0 && N == (uint32_t)strlen(Want), "注入点 %u 说明：%s", Pts[i].Point, Desc);
  }

  // bit 8：板上 -Broken 写成 注入点|0x100；8|0x100 是文档里的例子
  In.StartFailAt = 8u | RKG_DIAG_TEARDOWN_BIT;
  In.StartFailHit = 1;
  In.Status = (int32_t)0xC0000483u;
  (void)RkgDiagBucket(&In, Bucket, RKG_DIAG_BUCKET_SIZE);
  Check(strcmp(Bucket, "RK3588GPU_START_STEP_BEFORE_START_OK_TD_C0000483") == 0, "bit 8（0x108）：%s", Bucket);
  (void)RkgDiagDescription(&In, Desc, RKG_DIAG_DESCRIPTION_SIZE);
  Check(strstr(Desc, "teardown_timeout") != NULL, "bit 8：说明里写 teardown_timeout");
  // bit 8 只在命中注入点时生效：没有命中按未定步骤
  In.StartFailAt = 8u | RKG_DIAG_TEARDOWN_BIT;
  In.StartFailHit = 0;
  (void)RkgDiagBucket(&In, Bucket, RKG_DIAG_BUCKET_SIZE);
  Check(strcmp(Bucket, "RK3588GPU_START_STEP_UNKNOWN_C0000483") == 0, "bit 8 未命中：%s", Bucket);
  // 注入点是表外的 0、11、0xFF：一律未定
  In.StartFailAt = 0;
  In.StartFailHit = 1;
  (void)RkgDiagBucket(&In, Bucket, RKG_DIAG_BUCKET_SIZE);
  Check(strcmp(Bucket, "RK3588GPU_START_STEP_UNKNOWN_C0000483") == 0, "注入点 0：%s", Bucket);
  In.StartFailAt = 11;
  (void)RkgDiagBucket(&In, Bucket, RKG_DIAG_BUCKET_SIZE);
  Check(strcmp(Bucket, "RK3588GPU_START_STEP_UNKNOWN_C0000483") == 0, "注入点 11：%s", Bucket);
  In.StartFailAt = 0xFF;
  (void)RkgDiagBucket(&In, Bucket, RKG_DIAG_BUCKET_SIZE);
  Check(strcmp(Bucket, "RK3588GPU_START_STEP_UNKNOWN_C0000483") == 0, "注入点 0xFF：%s", Bucket);

  // 没有设备（AddDevice 失败）：只写两个字符串
  memset(&In, 0, sizeof(In));
  In.HasDevice = 0;
  In.Type = 1;
  In.Version = "0.0.1022.2300";
  N = RkgDiagBucket(&In, Bucket, RKG_DIAG_BUCKET_SIZE);
  Check(strcmp(Bucket, "RK3588GPU_START_NO_DEVICE") == 0 && N == (uint32_t)strlen("RK3588GPU_START_NO_DEVICE"),
        "无设备分桶：%s", Bucket);
  N = RkgDiagDescription(&In, Desc, RKG_DIAG_DESCRIPTION_SIZE);
  Check(strcmp(Desc, "rk3588gpu_0.0.1022.2300:_no_device_(AddDevice_failed)") == 0, "无设备说明：%s", Desc);
  // 版本为空时用 "?"，不写空串
  In.Version = NULL;
  (void)RkgDiagDescription(&In, Desc, RKG_DIAG_DESCRIPTION_SIZE);
  Check(strncmp(Desc, "rk3588gpu_?:_no_device", 22) == 0, "版本为空：%s", Desc);

  // 类型：SDK 表里只有 1、2、3；0 与 4 是表外值。两个字符串与类型无关，黑屏（3）与启动失败同内容
  memset(&In, 0, sizeof(In));
  In.HasDevice = 1;
  In.Version = "0.0.1022.2300";
  In.StartFailAt = 4;
  In.StartFailHit = 1;
  In.Status = (int32_t)0xC000007Bu;
  In.Type = 2;
  (void)RkgDiagBucket(&In, Bucket, RKG_DIAG_BUCKET_SIZE);
  (void)RkgDiagDescription(&In, Desc, RKG_DIAG_DESCRIPTION_SIZE);
  for (i = 0; i < 5; i++) {
    Other = In;
    Other.Type = i;                                  // 0、1、2、3、4
    (void)RkgDiagBucket(&Other, Bucket, RKG_DIAG_BUCKET_SIZE);
    (void)RkgDiagDescription(&Other, Desc, RKG_DIAG_DESCRIPTION_SIZE);
    Check(strcmp(Bucket, "RK3588GPU_START_STEP_AFTER_L2_ON_C000007B") == 0 &&
          strcmp(Desc, "rk3588gpu_0.0.1022.2300:_start_failed_at_AFTER_L2_ON,_status_0xC000007B") == 0,
          "类型 %u（表外也按同样内容）：%s", i, Bucket);
  }
  // learn 规定两个字符串只能用 0x21-0x7E [网页: learn DXGKARG_COLLECTDIAGNOSTICINFO]：逐字节核，空格也不允许
  {
    const char *P;
    int         Printable = 1;

    for (P = Bucket; *P != 0; P++) {
      if ((unsigned char)*P < 0x21u || (unsigned char)*P > 0x7Eu) {
        Printable = 0;
      }
    }
    Check(Printable, "分桶字符串只用 0x21-0x7E：%s", Bucket);
    Printable = 1;
    for (P = Desc; *P != 0; P++) {
      if ((unsigned char)*P < 0x21u || (unsigned char)*P > 0x7Eu) {
        Printable = 0;
      }
    }
    Check(Printable, "说明字符串只用 0x21-0x7E：%s", Desc);
  }

  // 数据块长度：BufferSizeIn 的边界，上限 16 KiB
  Check(RkgDiagCopyLength(0) == 0 && RkgDiagCopyLength(1) == 1, "长度：0 → 0、1 → 1");
  Check(RkgDiagCopyLength(RKG_DIAG_LOG_MAX - 1) == RKG_DIAG_LOG_MAX - 1 &&
        RkgDiagCopyLength(RKG_DIAG_LOG_MAX) == RKG_DIAG_LOG_MAX, "长度：16383、16384 原样");
  Check(RkgDiagCopyLength(RKG_DIAG_LOG_MAX + 1) == RKG_DIAG_LOG_MAX &&
        RkgDiagCopyLength(0xFFFFFFFFu) == RKG_DIAG_LOG_MAX, "长度：16385、2^32-1 截到 16384");

  // 缓冲边界：Cap = 0 不写、Cap = 1 只写结尾 0、Cap 小截断、64/128 缓冲外的哨兵不动
  memset(&In, 0, sizeof(In));
  In.HasDevice = 1;
  In.Version = "0.0.1022.2300";
  In.StartFailAt = 7;
  In.StartFailHit = 1;
  In.Status = (int32_t)0xC0000483u;
  memset(Bucket, 'x', sizeof(Bucket));
  Check(RkgDiagBucket(&In, Bucket, 0) == 0 && Bucket[0] == 'x', "Cap 0：一个字节都不写");
  Check(RkgDiagBucket(&In, Bucket, 1) == 0 && Bucket[0] == 0, "Cap 1：只写结尾 0");
  Check(RkgDiagBucket(&In, Bucket, 16) == 15 && Bucket[15] == 0 && Bucket[16] == 'x',
        "Cap 16：截到 15 个字节，第 16 个不碰");
  memset(Bucket, 'x', sizeof(Bucket));
  memset(Desc, 'x', sizeof(Desc));
  N = RkgDiagBucket(&In, Bucket, RKG_DIAG_BUCKET_SIZE);
  Check(Bucket[N] == 0 && Bucket[RKG_DIAG_BUCKET_SIZE] == 'x' && N < RKG_DIAG_BUCKET_SIZE,
        "64 字节缓冲：第 %u 个字节是结尾 0，缓冲外不碰", N);
  N = RkgDiagDescription(&In, Desc, RKG_DIAG_DESCRIPTION_SIZE);
  Check(Desc[N] == 0 && Desc[RKG_DIAG_DESCRIPTION_SIZE] == 'x' && N < RKG_DIAG_DESCRIPTION_SIZE,
        "128 字节缓冲：第 %u 个字节是结尾 0，缓冲外不碰", N);
  // 入参为空：不碰任何字节，回 0
  Check(RkgDiagBucket(NULL, Bucket, RKG_DIAG_BUCKET_SIZE) == 0 &&
        RkgDiagDescription(NULL, Desc, RKG_DIAG_DESCRIPTION_SIZE) == 0, "入参为空：回 0");
}

// =====================================================================================================================
// KMD-DIAG-DESC escabi
//   信封 ABI 从 4 升到 5 只为一件事：0xE01 计数块尾部追加 process_alloc（1048 → 1064 B）。受理规则为
//   "当前版与上一版都受理，版本只决定 0xE01 回哪一版计数块"（共享头）。这里按板上实际发生过的调用形状核对：
//   dwm 建 D3D 设备后发的第一个私有调用是 0xC00 PANTHOR_DEV_QUERY，头部 abi = 4（用户态驱动
//   mesa 编译时取的是 ABI 4 的共享头）；入口只给 0xE01 开旧版，于是它在 abi 这一关被
//   STATUS_REVISION_MISMATCH 拒掉，设备建不起来。
//   0xC00 的包：INPLACE，入参 16 B（rkgpu_panthor_dev_query）、出参 16 B，总长 ALIGN_POT(32+16+16, 8) = 64，
//   与 mesa pan_wddm_kmod_util.c 的 pan_wddm_dev_query 装法一致。
// =====================================================================================================================
void
TestEscAbi (void)
{
  rkgpu_esc_hdr H;
  uint32_t      Cap;

  Section("KMD-DIAG-DESC escabi");

  memset(&H, 0, sizeof(H));
  H.magic = RKGPU_ESC_MAGIC;
  H.total_size = 64;                               // 32 头 + 16 入参 + 16 出参，8 对齐
  H.args_size = 16;                                // sizeof(rkgpu_panthor_dev_query)
  H.code = RKGPU_ESC_PANTHOR_DEV_QUERY;
  Cap = H.total_size - RKGPU_ESC_ARGS_OFFSET;      // 出参容量 = 32

  // 1. 用户态驱动发的那一个（abi 4）：入口的 abi 关与大小关都不拦
  H.abi = RKGPU_WDDM_ABI_VERSION_4;
  Check(RkgpuEscAbiVerdict(H.abi) == RKGPU_ESC_ABI_LEGACY,
        "用户态驱动（mesa pan_wddm）的 0xC00：头部 abi 4 判受理，不判版本不符");
  Check(H.args_size == 16u && Cap >= RkgpuEscOutMin(H.code, H.abi, 16u),
        "0xC00 的 abi 4 包：入参 16 B、出参容量 %u ≥ 16，入口的大小关通过", Cap);

  // 2. 同一条调用换成当前版（新 kmtprobe / 新 gpudiag）照样受理，最小出参照码表不变
  H.abi = RKGPU_WDDM_ABI_VERSION;
  Check(RkgpuEscAbiVerdict(H.abi) == RKGPU_ESC_ABI_CURRENT, "0xC00 的 abi 5 包判当前版");
  Check(RkgpuEscOutMin(H.code, H.abi, 16u) == 16u, "0xC00 的最小出参不随版本变（仍 16 B）");

  // 3. 更老或未知的版本仍拒（旧版入口也只认 4）
  Check(RkgpuEscAbiVerdict(3u) == RKGPU_ESC_ABI_UNKNOWN, "abi 3 判未知，入口回 STATUS_REVISION_MISMATCH");
  Check(RkgpuEscAbiVerdict(0u) == RKGPU_ESC_ABI_UNKNOWN, "abi 0 判未知");
  Check(RkgpuEscAbiVerdict(RKGPU_WDDM_ABI_VERSION + 1u) == RKGPU_ESC_ABI_UNKNOWN,
        "比当前版新的 6 也判未知（不会静默放行）");

  // 4. 0xE01 诊断计数：返回长度按调用方版本，1048 / 1064
  Check(RkgpuEscDiagCountersOutSize(RKGPU_WDDM_ABI_VERSION_4) == 1048u,
        "0xE01 的 abi 4 请求返回 1048 字节（S14-23 之前的版面）");
  Check(RkgpuEscDiagCountersOutSize(RKGPU_WDDM_ABI_VERSION) == 1064u,
        "0xE01 的 abi 5 请求返回 1064 字节（含 process_alloc）");
  Check(RkgpuEscDiagCountersOutSize(RKGPU_WDDM_ABI_VERSION) == sizeof(rkgpu_diag_counters),
        "1064 = sizeof(rkgpu_diag_counters)");
  Check(RkgpuEscDiagCountersOutSize(RKGPU_WDDM_ABI_VERSION_4) == RKGPU_W_OFFSETOF(rkgpu_diag_counters, process_alloc),
        "1048 = process_alloc 的偏移（旧短块正好停在它前面）");

  // 5. 0xE01 的出参容量按版本核：旧工具 1080 字节的包够 ABI 4、不够 ABI 5；新工具 1096 字节的包够 ABI 5
  Check(1080u - RKGPU_ESC_ARGS_OFFSET >= RkgpuEscOutMin(RKGPU_ESC_DIAG_COUNTERS, RKGPU_WDDM_ABI_VERSION_4, 1064u),
        "旧 gpudiag 的 0xE01 包（32+1048）在 abi 4 下够大");
  Check(1080u - RKGPU_ESC_ARGS_OFFSET < RkgpuEscOutMin(RKGPU_ESC_DIAG_COUNTERS, RKGPU_WDDM_ABI_VERSION, 1064u),
        "同一个 1080 字节的包在 abi 5 下判出参不足（新工具按 1064 装包）");
  Check(1096u - RKGPU_ESC_ARGS_OFFSET >= RkgpuEscOutMin(RKGPU_ESC_DIAG_COUNTERS, RKGPU_WDDM_ABI_VERSION, 1064u),
        "新 gpudiag 的 0xE01 包（32+1064）在 abi 5 下够大");

  // 6. 其它码的出参下限照码表，不因版本变（0xE03 DISP_STATE 200 B）
  Check(RkgpuEscOutMin(RKGPU_ESC_DISP_STATE, RKGPU_WDDM_ABI_VERSION_4, 200u) == 200u &&
        RkgpuEscOutMin(RKGPU_ESC_DISP_STATE, RKGPU_WDDM_ABI_VERSION, 200u) == 200u,
        "0xE03 的最小出参两个版本都是 200 B（ABI 5 没改它的版面）");
}

// =====================================================================================================================
// KMD-HWS-VER ddiver：接口版本从 WDDM 2.6 升到 2.7 的静态核对。
//   版本码取自 SDK 头：2.6 = 0xB004、2.7 = 0xC004、2.8 = 0xD001（d3dukmdt.h）。系统给的接口版本取板上实测值
//   0x11007、size 480，比驱动声明的 0xC004 高，与 0xB004 一样被接受。
//   结构体按镜像重算：初始化表的 2.6 大小 1224 = 4 字节版本号补齐到 8 + 152 个指针，2.7 多一个指针成 1232，多出的
//   只有末项 DxgkDdiControlInterrupt3（偏移 1224）；PHYSICALADAPTERCAPS 2.6 为 24 字节、2.7 末尾加 4 字节
//   VirtualCopyNodeIndex（偏移 24），因 HANDLE 的 8 字节对齐整构成 32。这两组数与 driver/ddi.c、driver/qai.c 里
//   C_ASSERT 锁住的数一致（两处同值才算数）。QUERYSEGMENT4 的输出 40 与段描述 96 在 2.7 一个字节都没变，2.7 也没给
//   它们加字段，与 docs/kmd/hw-scheduling/version-feature/README.md 的"2.7 的结构差"一节一致。2.7 加的位在别处：
//   DRIVERCAPS 的 MiscCaps.IndependentVidPnVSyncControl（d3dkmddi.h）、VIDMMCAPS 的 IoMmuSecureModeRequired
//   （d3dkmddi.h）；两个位域撑在原字节里，所以 DRIVERCAPS 仍是 584 字节。
//   DRIVERCAPS 不镜像：它有二十多个子结构与位域，镜像要写上百行；它的 584 字节与 WDDMVersion 偏移 336 只由
//   driver/qai.c 的 C_ASSERT 在驱动构建里核对。
//   版本值与两处 WDDMVersion 的取值（0xC004、0x2700）不在本文件判：它们由 driver/qai.c 的赋值和 driver/ddi.c 的
//   C_ASSERT 锁住。本文件只能重复写同几个常量，宏比自己、两个变量由同一宏初始化再互比都是恒真，驱动报回 0x2600
//   也照样全绿。这里只留镜像结构的大小与偏移；系统给的接口版本 0x11007 高于声明的 0xC004、驱动照常启动，这一条
//   只是板上记录，不比常量——比两个常量同样恒真，判不出驱动实际报了什么。
// =====================================================================================================================

typedef struct _DDI_TABLE_26 {
  uint32_t Version;
  void    *Slot[152];                    // 2.6 的表：4 字节版本号 + 4 字节对齐 + 152 个函数指针
} DDI_TABLE_26;

typedef struct _DDI_TABLE_27 {
  uint32_t Version;
  void    *Slot[152];
  void    *ControlInterrupt3;            // 2.7 唯一新增的一项，排在最后
} DDI_TABLE_27;

typedef struct _PAC_26 {
  uint16_t NumExecutionNodes;
  uint16_t PagingNodeIndex;
  void    *DxgkPhysicalAdapterHandle;
  uint32_t Flags;
  uint32_t VPRPagingNode;
} PAC_26;

typedef struct _PAC_27 {
  uint16_t NumExecutionNodes;
  uint16_t PagingNodeIndex;
  void    *DxgkPhysicalAdapterHandle;
  uint32_t Flags;
  uint32_t VPRPagingNode;
  uint32_t VirtualCopyNodeIndex;         // 2.7 新增
} PAC_27;

// QUERYSEGMENT4 的输出：字段与顺序照 DXGK_QUERYSEGMENTOUT4，2.7 没有新字段
typedef struct _QSO4_MIRROR {
  uint32_t NbSegment;
  uint8_t *pSegmentDescriptor;
  uint32_t PagingBufferSegmentId;
  uint32_t PagingBufferSize;
  uint32_t PagingBufferPrivateDataSize;
  uint64_t SegmentDescriptorStride;      // SIZE_T
} QSO4_MIRROR;

// 段描述：字段与顺序照 DXGK_SEGMENTDESCRIPTOR4，2.7 没有新字段（最后的 UEFI 帧缓冲范围数是 2.2 加的）
typedef struct _SEGD_MIRROR {
  uint32_t Flags;                        // DXGK_SEGMENTFLAGS
  uint64_t BaseAddress;                  // PHYSICAL_ADDRESS
  uint64_t Size;                         // SIZE_T
  uint64_t CommitLimit;
  uint64_t SystemMemoryEndAddress;
  union {
    uint64_t CpuTranslatedAddress;                                   // PHYSICAL_ADDRESS
    struct { uint64_t PhysicalAddress; uint32_t SizeInPages; } CpuHostAperture;
  } Cpu;                                 // 取名只为避开 C4201（无名称的联合）
  uint32_t NumInvalidMemoryRanges;
  uint64_t VprRangeStartOffset;
  uint64_t VprRangeSize;
  uint32_t VprAlignment;
  uint32_t NumVprSupported;
  uint32_t VprReserveSize;
  uint32_t NumUEFIFrameBufferRanges;
} SEGD_MIRROR;

void
TestDdiVersion (void)
{
  Section("KMD-HWS-VER ddiver");

  // 2.6 = 0xB004、2.7 = 0xC004、2.8 = 0xD001（d3dukmdt.h）；两处 WDDMVersion 都是 0x2700。
  // 这几个值由 driver/qai.c 的赋值与 driver/ddi.c 的 C_ASSERT 锁住，本文件不重复判（理由见上面的注释）。

  // 初始化表：2.7 只在末尾多一项
  Check(sizeof(DDI_TABLE_26) == 1224, "2.6 的初始化表 1224 字节（%u）", (unsigned)sizeof(DDI_TABLE_26));
  Check(sizeof(DDI_TABLE_27) == 1232, "2.7 的初始化表 1232 字节（%u）", (unsigned)sizeof(DDI_TABLE_27));
  Check(sizeof(DDI_TABLE_27) - sizeof(DDI_TABLE_26) == sizeof(void *), "两者只差一个函数指针");
  Check(offsetof(DDI_TABLE_26, Slot[25]) == 208 && offsetof(DDI_TABLE_27, Slot[25]) == 208,
        "第 25 项（DxgkDdiSubmitCommand）两版都在偏移 208");
  Check(offsetof(DDI_TABLE_27, ControlInterrupt3) == 1224 && offsetof(DDI_TABLE_27, ControlInterrupt3) == sizeof(DDI_TABLE_26),
        "DxgkDdiControlInterrupt3 在 1224，正好是 2.6 的表尾");

  // PHYSICALADAPTERCAPS：2.7 末尾多 4 字节，因对齐整构成 32
  Check(sizeof(PAC_26) == 24 && offsetof(PAC_26, VPRPagingNode) == 20, "2.6：24 字节，VPRPagingNode 在 20");
  Check(sizeof(PAC_27) == 32 && offsetof(PAC_27, VirtualCopyNodeIndex) == 24, "2.7：32 字节，VirtualCopyNodeIndex 在 24");
  Check(offsetof(PAC_27, VPRPagingNode) == offsetof(PAC_26, VPRPagingNode), "已有字段 VPRPagingNode 的偏移不变");
  Check(sizeof(PAC_27) - sizeof(PAC_26) == 8, "多的 4 字节字段因指针粒度对齐占掉 8 字节");

  // 不变的两样：QUERYSEGMENT4 的输出、段描述。DRIVERCAPS 不镜像，它的 584 与 336 由 driver/qai.c 的 C_ASSERT 核对
  Check(sizeof(QSO4_MIRROR) == 40 && offsetof(QSO4_MIRROR, pSegmentDescriptor) == 8 &&
        offsetof(QSO4_MIRROR, SegmentDescriptorStride) == 32,
        "QUERYSEGMENT4 的输出 40 字节，段数组指针在 8、段描述步长在 32");
  Check(sizeof(SEGD_MIRROR) == 96 && offsetof(SEGD_MIRROR, NumUEFIFrameBufferRanges) == 92,
        "段描述 96 字节，最后一个字段 NumUEFIFrameBufferRanges 在 92");
}

// =====================================================================================================================
// KMD-LC-UPG ddilevel：接口级别开关的映射。
//   级别只有五档：27、29、30、31、32。2.8 不提供，所以 2.8 的接口版本 0xD001 与 2.6 的 0xB004 都不是级别，必须回
//   "不认识"。五档的接口版本取自 d3dukmdt.h（2.7 = 0xC004、2.9 = 0xE003、3.0 = 0xF003、3.1 = 0x10004、
//   3.2 = 0x11007），WDDMVersion 取自 d3dkmddi.h 的 DXGKDDI_WDDMv2_7 … DXGKDDI_WDDMv3_2（0x2700、0x2900、0x3000、
//   0x3100、0x3200）。级别号同时是 tools\build.ps1 -DdiLevel 与 vcxproj 属性 RkgDdiLevel 的取值。
//   板上系统交给 StartDevice 的 dxgkrnl 接口版本是 0x11007、size 480，
//   与 3.2 一档同值；那是系统报的值，不是驱动声明的级别，本组不判它。驱动实际报出去的级别由 driver/ddi.c 的 C_ASSERT
//   与 loaded / start device 两行的打印锁住；本文件判这张表本身。
// =====================================================================================================================

void
TestDdiLevel (void)
{
  static const struct {
    uint32_t    Level;
    uint32_t    Iface;
    uint32_t    Wddm;
    const char *Name;
  } Rows[] = {
    { 27u, 0xC004u,  0x2700u, "2.7" },
    { 29u, 0xE003u,  0x2900u, "2.9" },
    { 30u, 0xF003u,  0x3000u, "3.0" },
    { 31u, 0x10004u, 0x3100u, "3.1" },
    { 32u, 0x11007u, 0x3200u, "3.2" },
  };
  static const struct {
    uint32_t    Level;
    const char *What;
  } Unknown[] = {
    { 0u,          "0（不是级别）" },
    { 0xB004u,     "0xB004（2.6 的接口版本，不是级别）" },
    { 0xD001u,     "0xD001（2.8 的接口版本：2.8 不提供）" },
    { 28u,         "28（2.8 不提供）" },
    { 26u,         "26（2.6 不在五档里）" },
    { 33u,         "33（3.3 不在五档里）" },
    { 0xFFFFFFFFu, "0xFFFFFFFF（注册表或构建参数写错时的极端值）" },
  };
  int I;

  Section("KMD-LC-UPG ddilevel");

  Check(RKG_DDI_LEVEL_COUNT == 5u, "表里五档");

  // 五档：接口版本、WDDMVersion、名字，以及三个取值函数与表逐个一致
  for (I = 0; I < (int)(sizeof(Rows) / sizeof(Rows[0])); I++) {
    const RKG_DDI_LEVEL_INFO *P = RkgDdiLevelInfo(Rows[I].Level);

    Check(P != NULL && P->Level == Rows[I].Level && P->InterfaceVersion == Rows[I].Iface &&
          P->WddmVersion == Rows[I].Wddm && strcmp(P->Name, Rows[I].Name) == 0,
          "级别 %u -> %s：接口 0x%lx、WDDMVersion 0x%lx", Rows[I].Level, Rows[I].Name,
          (unsigned long)Rows[I].Iface, (unsigned long)Rows[I].Wddm);
    Check(RkgDdiLevelKnown(Rows[I].Level) == 1u, "级别 %u 认识", Rows[I].Level);
    Check(RkgDdiLevelInterfaceVersion(Rows[I].Level) == Rows[I].Iface &&
          RkgDdiLevelWddmVersion(Rows[I].Level) == Rows[I].Wddm &&
          strcmp(RkgDdiLevelName(Rows[I].Level), Rows[I].Name) == 0,
          "级别 %u 的三个取值函数与表一致（%s）", Rows[I].Level, Rows[I].Name);
    // WDDMVersion 的写法：主版本 * 0x1000 + 次版本 * 0x100（2.7 = 0x2700、3.0 = 0x3000）
    Check(Rows[I].Wddm == ((Rows[I].Level / 10u) << 12) + ((Rows[I].Level % 10u) << 8),
          "级别 %u 的 WDDMVersion 0x%lx 按主次版本拼出来", Rows[I].Level, (unsigned long)Rows[I].Wddm);
  }

  // 级别与接口版本同序：上板二分时按级别一段一段往上装，两个序不能相反
  for (I = 1; I < (int)(sizeof(Rows) / sizeof(Rows[0])); I++) {
    Check(Rows[I].Level > Rows[I - 1].Level && Rows[I].Iface > Rows[I - 1].Iface,
          "级别与接口版本同序：%s（0x%lx）在 %s（0x%lx）之后", Rows[I].Name, (unsigned long)Rows[I].Iface,
          Rows[I - 1].Name, (unsigned long)Rows[I - 1].Iface);
  }

  // 不认识的级别：表回 NULL，三个函数回 0 / 0 / "?"
  for (I = 0; I < (int)(sizeof(Unknown) / sizeof(Unknown[0])); I++) {
    Check(RkgDdiLevelInfo(Unknown[I].Level) == NULL && RkgDdiLevelKnown(Unknown[I].Level) == 0u &&
          RkgDdiLevelInterfaceVersion(Unknown[I].Level) == 0u && RkgDdiLevelWddmVersion(Unknown[I].Level) == 0u &&
          strcmp(RkgDdiLevelName(Unknown[I].Level), "?") == 0,
          "%s -> 不认识（NULL、0、0、\"?\"）", Unknown[I].What);
  }

  // 名字不重复：日志里靠名字认级别，两个级别同名就分不清装了哪一档
  for (I = 1; I < (int)(sizeof(Rows) / sizeof(Rows[0])); I++) {
    Check(strcmp(Rows[I].Name, Rows[I - 1].Name) != 0, "名字不重复：%s 与 %s", Rows[I].Name, Rows[I - 1].Name);
  }
}

// =====================================================================================================================
// KMD-LC-UPG new DDI slots：2.9、3.0 与 3.2 在初始化表末尾追加的十个槽位，以及挂不挂的判定（开关 NewDdiStubs）。
//   槽位存不存在由编译级别定（dispmprt.h 的 DRIVER_INITIALIZATION_DATA：2.9 四项、3.0 四项、3.2 两项）。
//   已实现的三个槽位（SetAllocationBackingStore、CreateCpuEvent、DestroyCpuEvent）级别够就恒挂；其余七个还要开关等于 1。
//   输入用本机和板上能见到的全部取值：开关 0（缺省）、1、其它值（注册表里写成 2 或 0xFFFFFFFF，DriverEntry 归一成 0
//   并写原因），级别 27、29、30、31、32（32 是板上 dxgkrnl 报的接口版本 0x11007 对应的一档）。
//   AtomicOnly 标出最高在设备中断级被调的四个槽位：桩里只许原子计数。桩的行为在 driver/ddi.c，本组只判判定函数。
// =====================================================================================================================

void
TestNewDdiSlots (void)
{
  static const struct {
    uint32_t    Slot;
    uint32_t    Level;
    uint32_t    AtomicOnly;
    uint32_t    Implemented;    // 1 = 已有真实现，级别够就恒挂（不看开关）
    const char *Name;
  } Rows[] = {
    { 0u, 29u, 0u, 0u, "SetFlipQueueLogBuffer" },       // PASSIVE
    { 1u, 29u, 1u, 0u, "UpdateFlipQueueLog" },          // 设备中断级
    { 2u, 29u, 1u, 0u, "CancelQueuedFlips" },           // 设备中断级
    { 3u, 29u, 1u, 0u, "SetInterruptTargetPresentId" }, // 设备中断级
    { 4u, 30u, 0u, 1u, "SetAllocationBackingStore" },   // PASSIVE，已实现（bstor.c）
    { 5u, 30u, 0u, 1u, "CreateCpuEvent" },              // PASSIVE，已实现（cpuev.c）
    { 6u, 30u, 0u, 1u, "DestroyCpuEvent" },             // PASSIVE，已实现（cpuev.c）
    { 7u, 30u, 1u, 0u, "CancelFlips" },                 // 设备中断级
    { 8u, 32u, 0u, 0u, "NotifyContextPriorityChange" }, // PASSIVE
    { 9u, 32u, 0u, 0u, "ResetDisplayEngine" },          // PASSIVE
  };
  static const uint32_t Levels[] = { 27u, 29u, 30u, 31u, 32u };
  static const uint32_t Stubs[] = { 0u, 1u, 2u, 0xFFFFFFFFu };
  static const uint32_t Unknown[] = { 10u, 11u, 100u, 0xFFFFFFFFu };
  const uint32_t N = (uint32_t)(sizeof(Rows) / sizeof(Rows[0]));
  uint32_t I;
  uint32_t J;

  Section("KMD-LC-UPG new DDI slots");

  Check((uint32_t)RKG_DDI_NEWSLOT_COUNT == N && N == 10u, "槽位表 10 项，与 RKG_DDI_NEWSLOT_COUNT 一致");

  // 表本身：级别、是否设备中断级、名字
  for (I = 0; I < N; I++) {
    const RKG_DDI_NEWSLOT_INFO *P = RkgDdiNewSlotInfo(Rows[I].Slot);

    Check(P != NULL && P->Level == Rows[I].Level && P->AtomicOnly == Rows[I].AtomicOnly &&
          P->Implemented == Rows[I].Implemented && strcmp(P->Name, Rows[I].Name) == 0,
          "槽位 %u：级别 %u、%s、%s、名字 %s", Rows[I].Slot, Rows[I].Level,
          (Rows[I].AtomicOnly != 0u) ? "设备中断级" : "PASSIVE",
          (Rows[I].Implemented != 0u) ? "已实现" : "记录桩", Rows[I].Name);
  }

  // 名字不重复：stop device 的 ddi counts 行靠名字认槽位
  for (I = 0; I < N; I++) {
    for (J = I + 1; J < N; J++) {
      Check(strcmp(RkgDdiNewSlotInfo(I)->Name, RkgDdiNewSlotInfo(J)->Name) != 0, "名字不重复：%u 与 %u", I, J);
    }
  }

  // 存在性：级别 >= 引入级别才有这个槽位；27 一个都没有
  for (I = 0; I < (uint32_t)(sizeof(Levels) / sizeof(Levels[0])); I++) {
    uint32_t Count = 0u;

    for (J = 0; J < N; J++) {
      uint32_t Expect = (Levels[I] >= Rows[J].Level) ? 1u : 0u;

      Check(RkgDdiNewSlotExists(Levels[I], Rows[J].Slot) == Expect, "级别 %u 的槽位 %u 存在 = %u", Levels[I], Rows[J].Slot,
            Expect);
      Count += Expect;
    }
    Check(RkgDdiNewSlotExists(Levels[I], (uint32_t)RKG_DDI_NEWSLOT_COUNT) == 0u, "级别 %u 的越界下标回 0", Levels[I]);
  }

  // 挂不挂：只有开关等于 1 且槽位存在才挂
  for (I = 0; I < (uint32_t)(sizeof(Levels) / sizeof(Levels[0])); I++) {
    for (J = 0; J < (uint32_t)(sizeof(Stubs) / sizeof(Stubs[0])); J++) {
      uint32_t Slot;

      for (Slot = 0; Slot < N; Slot++) {
        // 已实现的槽位（SetAllocationBackingStore）级别够就恒挂，不看开关；其余槽位只有开关等于 1 才挂。
        uint32_t Expect = (Rows[Slot].Implemented != 0u)
                            ? RkgDdiNewSlotExists(Levels[I], Slot) : ((Stubs[J] == 1u) ? RkgDdiNewSlotExists(Levels[I], Slot) : 0u);

        Check(RkgDdiNewSlotHooked(Levels[I], Stubs[J], Slot) == Expect, "级别 %u、开关 0x%x -> 槽位 %u 挂 = %u", Levels[I],
              Stubs[J], Slot, Expect);
      }
      Check(RkgDdiNewSlotHooked(Levels[I], Stubs[J], (uint32_t)RKG_DDI_NEWSLOT_COUNT) == 0u, "级别 %u、开关 0x%x 的越界下标回 0",
            Levels[I], Stubs[J]);
    }
  }

  // 表外的下标：信息、存在性、挂不挂都回空 / 0
  for (I = 0; I < (uint32_t)(sizeof(Unknown) / sizeof(Unknown[0])); I++) {
    Check(RkgDdiNewSlotInfo(Unknown[I]) == NULL && RkgDdiNewSlotExists(32u, Unknown[I]) == 0u &&
          RkgDdiNewSlotHooked(32u, 1u, Unknown[I]) == 0u,
          "下标 %u 不在表里（NULL、0、0）", Unknown[I]);
  }

  // 硬件翻转队列：这五个槽位在 3.0 起由 dispout_hwfq.c 的实体回答（开关 HwFlipQueue = 1 且级别不低于 3.0，
  // 挂表段的判定是 RkgHwfqCalcHook，在 hosttest_hwfq 里核，本支不链 dispout_hwfq_calc.c）。这里核两件与槽位表
  // 有关的事：五个槽位在 3.0 与 3.2 档都存在（实体只在 3.0 档编入，3.2 档沿用同一批槽位），且 NewDdiStubs 为 0
  // 时它们不在记录桩那一批里（挂表段先挂记录桩、再由实体覆盖）。
  {
    static const uint32_t HwfqSlots[] = {
      RKG_DDI_NEWSLOT_SETFLIPQUEUELOGBUFFER, RKG_DDI_NEWSLOT_UPDATEFLIPQUEUELOG,
      RKG_DDI_NEWSLOT_CANCELQUEUEDFLIPS, RKG_DDI_NEWSLOT_SETINTERRUPTTARGETPRESENTID, RKG_DDI_NEWSLOT_CANCELFLIPS,
    };

    for (I = 0; I < (uint32_t)(sizeof(HwfqSlots) / sizeof(HwfqSlots[0])); I++) {
      Check(RkgDdiNewSlotExists(30u, HwfqSlots[I]) == 1u && RkgDdiNewSlotExists(32u, HwfqSlots[I]) == 1u,
            "槽位 %u 在 3.0 与 3.2 档存在（硬件翻转队列的实体挂在 3.0 起）", HwfqSlots[I]);
      Check(RkgDdiNewSlotHooked(30u, 0u, HwfqSlots[I]) == 0u && RkgDdiNewSlotHooked(27u, 1u, HwfqSlots[I]) == 0u,
            "槽位 %u：NewDdiStubs=0 或级别低于 2.9 时不挂记录桩（实体由 RkgHwfqCalcHook 决定）", HwfqSlots[I]);
    }
  }
}

// =====================================================================================================================
// KMD-UAPI-CPUEV（cpuev_calc.c）：内核态 CPU 事件的建对象判定（RkgCpuevCreateVerdict）、已知 Escape CPUEVENTUSAGE
//   的用途 / 长度 / 类型判定（RkgCpuEvUsageVerdict、RkgCpuEvUsageSizeVerdict、RkgCpuEvUsageTypeIs）、待报环的合并
//   （RkgCpuEvRingMerge）、对象与事件的匹配（RkgCpuEvMatch）与原因名。
//   判定次序（design.md）：入参为空 → Flags 不为 0 → 设备认不得或不属于本适配器 →
//   hDxgCpuEvent 为空；用途：Usage[0] 含保留位 → Usage[2]～Usage[7] 不全为 0 → 接受（含 Usage[0] 为 0）。
//   输入：Flags {0, 1, 0x80000000, 0xFFFFFFFF} × 设备 {认得且属于本适配器, 认不得} × hDxgCpuEvent {非空, 空} 共 16 格；
//   另加"入参为空"一格（这时后面三项都不看）。
//   Flags 的真实取值：系统在 InitializeAdapterObject 里恒传 0（DXGK_CREATECPUEVENTFLAGS 只有一个 32 位保留位
//   字段，见 shared/d3dkmddi.h；结构里没有"未定""未指定"一类的枚举成员，所以保留位取 1、最高位、全 1 各输入一遍）。
//   设备两格按 CreateDevice 写回的句柄（认得且 D->Dev 是本适配器）与"不是本适配器的设备"（判定收到 0）各输入一次。
//   Usage[0] 的取值：说明页的例子是 1（D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE 只报一种用途）
//   [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/signaling-cpu-event-from-kmd.md:66]；另按头文件把
//   五种种类、保留位（0x20）、最高位与 0 各输入一遍。Usage[2]～Usage[7]：全 0、Usage[2] 为 1、Usage[7] 为 0xFFFFFFFF。
//   结构大小取 48（sizeof 与 hKmdCpuEvent、Usage 的两个偏移由 cpuev.h 的静态断言核对）；长度按 0、3、47、48、56 各输入。
//   类型按头文件的 D3DDDI_DRIVERESCAPETYPE 0～3 与 MAX（4）和越界值各输入一遍。
//   待报环：空环放 1 项、未满追加、放满 32 项、第 33 项收缩为一项；匹配：对象的 Kinds {0, GROUP_FAULT, 全部} × 事件
//   {GROUP_FAULT, PAGE_FAULT, RESET, DEBUG, DISPLAY_CHANGE} × 目标 {相同, 不同, 全部} × GroupFilter {0, 7} × 组号
//   {0, 7, 9} 逐格（270 格，期望写成表）。目标的指针取值用两个非零的数（只比较，不解引用）。另按种类核对目标的解释
//   （RkgCpuEvObjectMatch）：组故障与页错误比对象的进程、CPUEV_FIRE 比设备、引擎复位与显示口变化只看"全部"。
//   开发板实测：CreateCpuEvent 与 DestroyCpuEvent 目前一次都没被调（3.0 档挂记录桩时 "stop device" 的 ddi counts 行里
//   没有这两项）。这两个槽位现在恒挂；CPUEVENTUSAGE 的发送方是 tools/kmtprobe.c 的 cpuevent 与 IDD 启动时的注册
//   （显示口变化 0x10），板上分别由 cpuevent 与 VDP-CFG-POL:notify 核对。
// =====================================================================================================================

void
TestCpuev (void)
{
  // [Flags][设备][hDxgCpuEvent 空] → 期望的原因码
  static const uint32_t Expect[4][2][2] = {
    {   // Flags 0
      { RKG_CPUEV_CREATE_OK, RKG_CPUEV_R_DXG_EVENT },   // 设备认得：事件非空 → 合格；事件为空 → 拦事件
      { RKG_CPUEV_R_DEVICE,  RKG_CPUEV_R_DEVICE },      // 设备认不得：先拦设备
    },
    {   // Flags 1（保留位 0）
      { RKG_CPUEV_R_FLAGS, RKG_CPUEV_R_FLAGS },
      { RKG_CPUEV_R_FLAGS, RKG_CPUEV_R_FLAGS },
    },
    {   // Flags 0x80000000（保留位 31）
      { RKG_CPUEV_R_FLAGS, RKG_CPUEV_R_FLAGS },
      { RKG_CPUEV_R_FLAGS, RKG_CPUEV_R_FLAGS },
    },
    {   // Flags 0xFFFFFFFF（保留位全 1）
      { RKG_CPUEV_R_FLAGS, RKG_CPUEV_R_FLAGS },
      { RKG_CPUEV_R_FLAGS, RKG_CPUEV_R_FLAGS },
    },
  };
  static const uint32_t Flags[] = { 0u, 1u, 0x80000000u, 0xFFFFFFFFu };
  static const uint32_t Device[] = { 1u, 0u };
  static const uint32_t DxgNull[] = { 0u, 1u };
  // Usage[0] × Usage[2]～Usage[7] → 期望的原因码（保留位排在保留区之前）
  static const uint32_t Usage0[] = { 0u, 0x1u, 0x1Fu, 0x20u, 0x80000000u };
  static const uint32_t UsageTail[3][6] = {
    { 0u, 0u, 0u, 0u, 0u, 0u },                       // 全 0
    { 1u, 0u, 0u, 0u, 0u, 0u },                       // Usage[2] 为 1
    { 0u, 0u, 0u, 0u, 0u, 0xFFFFFFFFu },              // Usage[7] 为 0xFFFFFFFF
  };
  static const uint32_t ExpectUsage[5][3] = {
    { RKG_CPUEV_USAGE_OK, RKG_CPUEV_R_USAGE_TAIL, RKG_CPUEV_R_USAGE_TAIL },   // Usage[0] 0（停用对象）
    { RKG_CPUEV_USAGE_OK, RKG_CPUEV_R_USAGE_TAIL, RKG_CPUEV_R_USAGE_TAIL },   // 0x1 GROUP_FAULT
    { RKG_CPUEV_USAGE_OK, RKG_CPUEV_R_USAGE_TAIL, RKG_CPUEV_R_USAGE_TAIL },   // 0x1F 五种全置
    { RKG_CPUEV_R_USAGE_RESERVED, RKG_CPUEV_R_USAGE_RESERVED, RKG_CPUEV_R_USAGE_RESERVED },   // 0x20 保留位
    { RKG_CPUEV_R_USAGE_RESERVED, RKG_CPUEV_R_USAGE_RESERVED, RKG_CPUEV_R_USAGE_RESERVED },   // 0x80000000 最高位
  };
  static const uint32_t Sizes[] = { 0u, 3u, 47u, 48u, 56u };
  static const uint32_t ExpectSize[] = {
    RKG_CPUEV_R_USAGE_SIZE, RKG_CPUEV_R_USAGE_SIZE, RKG_CPUEV_R_USAGE_SIZE, RKG_CPUEV_USAGE_OK, RKG_CPUEV_R_USAGE_SIZE,
  };
  static const uint32_t Types[] = { 0u, 1u, 2u, 3u, 4u, 0xFFFFFFFFu };
  static const uint32_t ExpectType[] = { 0u, 0u, 1u, 0u, 0u, 0u };
  uint32_t F;
  uint32_t D;
  uint32_t X;
  uint32_t U;
  uint32_t T;
  uint32_t I;

  Section("KMD-UAPI-CPUEV");

  // 常量：结果码与原因码的个数（改一个就要同时改文档与判定表）
  Check(RKG_CPUEV_CREATE_OK == 0u && RKG_CPUEV_USAGE_OK == 0u, "两个判定的通过码都是 0");
  Check(RKG_CPUEV_R_COUNT == 13u, "原因码 13 个（含 OK、OS_OFF 与 CPUEVENTUSAGE 的五个）");
  Check(sizeof(RKG_CPUEV_USAGE_ESCAPE) == 48u && RKGPU_W_OFFSETOF(RKG_CPUEV_USAGE_ESCAPE, hKmdCpuEvent) == 8u &&
        RKGPU_W_OFFSETOF(RKG_CPUEV_USAGE_ESCAPE, Usage) == 16u, "CPUEVENTUSAGE 结构 48 字节、两个偏移 8 与 16");
  Check(RKG_CPUEV_KIND_GROUP_FAULT == 0x1u && RKG_CPUEV_KIND_PAGE_FAULT == 0x2u && RKG_CPUEV_KIND_RESET == 0x4u &&
        RKG_CPUEV_KIND_DEBUG == 0x8u && RKG_CPUEV_KIND_DISPLAY_CHANGE == 0x10u && RKG_CPUEV_KIND_ALL == 0x1Fu,
        "五个种类位与合集");

  // 逐格：16 格全表
  for (F = 0; F < 4u; F++) {
    for (D = 0; D < 2u; D++) {
      for (X = 0; X < 2u; X++) {
        uint32_t R = RkgCpuevCreateVerdict(0u, Flags[F], Device[D], DxgNull[X]);

        Check(R == Expect[F][D][X], "判定：flags 0x%x、设备 %u、事件空 %u -> %u（%s）", Flags[F], Device[D], DxgNull[X],
              Expect[F][D][X], RkgCpuevReasonName(Expect[F][D][X]));
      }
    }
  }

  // 入参为空：排在所有项之前，后面三项取什么都不看
  Check(RkgCpuevCreateVerdict(1u, 0u, 1u, 0u) == RKG_CPUEV_R_ARGS, "入参为空、其余合格 -> 入参");
  Check(RkgCpuevCreateVerdict(1u, 0xFFFFFFFFu, 0u, 1u) == RKG_CPUEV_R_ARGS, "入参为空、其余全不合格 -> 仍报入参");
  // 次序：Flags 排在设备之前，设备排在事件之前
  Check(RkgCpuevCreateVerdict(0u, 1u, 0u, 1u) == RKG_CPUEV_R_FLAGS, "Flags 与设备都不合格 -> 报 flags");
  Check(RkgCpuevCreateVerdict(0u, 0u, 0u, 1u) == RKG_CPUEV_R_DEVICE, "设备与事件都不合格 -> 报设备");

  // 用途判定：Usage[0] 5 档 × 保留区 3 档
  for (U = 0; U < 5u; U++) {
    for (T = 0; T < 3u; T++) {
      uint32_t R = RkgCpuEvUsageVerdict(Usage0[U], UsageTail[T], 6u);

      Check(R == ExpectUsage[U][T], "用途：Usage[0] 0x%x、保留区第 %u 档 -> %u（%s）", Usage0[U], T, ExpectUsage[U][T],
            RkgCpuevReasonName(ExpectUsage[U][T]));
    }
  }
  // 保留位排在保留区之前：两者都不合格时报 Usage[0]
  Check(RkgCpuEvUsageVerdict(0x20u, UsageTail[1], 6u) == RKG_CPUEV_R_USAGE_RESERVED, "保留位与保留区都不合格 -> 报保留位");

  // 长度判定：只有等于结构大小才接受
  for (I = 0; I < 5u; I++) {
    uint32_t R = RkgCpuEvUsageSizeVerdict(Sizes[I]);

    Check(R == ExpectSize[I], "长度：%u -> %u（%s）", Sizes[I], ExpectSize[I], RkgCpuevReasonName(ExpectSize[I]));
  }
  // 类型判定：长度够读出类型字段且类型为 2
  for (I = 0; I < 6u; I++) {
    uint32_t R = RkgCpuEvUsageTypeIs(48u, Types[I]);

    Check(R == ExpectType[I], "类型：%u -> %u", Types[I], ExpectType[I]);
  }
  Check(RkgCpuEvUsageTypeIs(0u, 2u) == 0u && RkgCpuEvUsageTypeIs(3u, 2u) == 0u && RkgCpuEvUsageTypeIs(4u, 2u) == 1u,
        "类型字段占开头 4 字节：长度 0、3 读不出，长度 4 读得出");

  // 原因名：日志用，一行一个英文串；不认识的号码回 "?"
  Check(strcmp(RkgCpuevReasonName(RKG_CPUEV_CREATE_OK), "accepted") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_OS_OFF), "the OS did not enable KMD_SIGNAL_CPU_EVENT") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_ARGS), "the DDI arguments are NULL") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_FLAGS),
               "the flags value is not 0 (the header defines only a reserved field)") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_DEVICE), "hKmdDevice is not a device of this adapter") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_DXG_EVENT), "hDxgCpuEvent is NULL") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_HANDLE), "hKmdCpuEvent is not a CPU event object of this adapter") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_NO_MEMORY), "out of memory for the CPU event object") == 0,
        "8 个建对象原因名的英文串");
  Check(strcmp(RkgCpuevReasonName(RKG_CPUEV_R_USAGE_SIZE),
               "PrivateDriverDataSize is not sizeof(D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE)") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_USAGE_DEVICE), "hDevice is not a device of this adapter") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_USAGE_HANDLE), "hKmdCpuEvent is not a CPU event object of this device") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_USAGE_RESERVED), "Usage[0] has reserved kind bits set") == 0 &&
        strcmp(RkgCpuevReasonName(RKG_CPUEV_R_USAGE_TAIL), "Usage[2] to Usage[7] are not all 0") == 0,
        "5 个 CPUEVENTUSAGE 原因名的英文串");
  Check(strcmp(RkgCpuevReasonName(RKG_CPUEV_R_COUNT), "?") == 0 && strcmp(RkgCpuevReasonName(0xFFFFFFFFu), "?") == 0,
        "表外的原因码回 ?");

  // ---- 待报环的合并（RkgCpuEvRingMerge，design.md）：已被覆盖的不入环、未满追加、满了收缩为一项
  //      {全部种类位的并集, 全部, 任意组} ----
  {
    RKG_CPUEV_RING_ITEM Ring[RKG_CPUEV_RING_CAP];
    RKG_CPUEV_RING_ITEM Item;
    uint32_t            N = 0u;
    uint32_t            i;

    Check(RKG_CPUEV_RING_CAP == 32u && RKG_CPUEV_TARGET_ALL == 0ull && sizeof(RKG_CPUEV_RING_ITEM) == 16u,
          "待报环 32 项、每项 16 字节（Kind 4 + Group 4 + Target 8）");
    memset(Ring, 0, sizeof(Ring));
    memset(&Item, 0, sizeof(Item));
    Item.Kind = RKG_CPUEV_KIND_DEBUG;                // CPUEV_FIRE 的目标是设备指针（这里用两个取值不同的非零数当指针）
    Item.Group = 0u;
    Item.Target = 0x1000ull;
    N = RkgCpuEvRingMerge(Ring, 0u, &Item);
    Check(N == 1u && Ring[0].Kind == RKG_CPUEV_KIND_DEBUG && Ring[0].Target == 0x1000ull && Ring[0].Group == 0u,
          "空环放 1 项：项数 1，种类与目标原样");
    Item.Kind = RKG_CPUEV_KIND_GROUP_FAULT;
    Item.Group = 7u;
    Item.Target = 0x2000ull;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == 2u && Ring[0].Kind == RKG_CPUEV_KIND_DEBUG && Ring[0].Target == 0x1000ull &&
          Ring[1].Kind == RKG_CPUEV_KIND_GROUP_FAULT && Ring[1].Group == 7u && Ring[1].Target == 0x2000ull,
          "未满时追加在第 2 格，前面的项不动");
    // 放满 32 项
    memset(Ring, 0, sizeof(Ring));
    N = 0u;
    for (i = 0u; i < RKG_CPUEV_RING_CAP; i++) {
      Item.Kind = RKG_CPUEV_KIND_PAGE_FAULT;
      Item.Group = 0u;
      Item.Target = (uint64_t)(i + 1u);
      N = RkgCpuEvRingMerge(Ring, N, &Item);
    }
    Check(N == RKG_CPUEV_RING_CAP && Ring[0].Target == 1ull && Ring[31].Target == 32ull,
          "放满 32 项：项数 32，第 1 格与第 32 格是第 1 个与第 32 个目标");
    // 满环时再来一项已被覆盖的（与第 5 格同种类、同目标）：不收缩，项数与内容都不变
    Item.Kind = RKG_CPUEV_KIND_PAGE_FAULT;
    Item.Group = 0u;
    Item.Target = 5ull;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == RKG_CPUEV_RING_CAP && Ring[0].Kind == RKG_CPUEV_KIND_PAGE_FAULT && Ring[0].Target == 1ull &&
          Ring[31].Target == 32ull,
          "满环时同种类、同目标的页错误已被第 5 格覆盖：项数仍 32（%u），不收缩", N);
    // 第 33 项（新目标的组故障，组号 9）：整个环收缩为一项 {页错误 | 组故障, 全部, 任意组}，原先 32 个页错误不丢
    Item.Kind = RKG_CPUEV_KIND_GROUP_FAULT;
    Item.Group = 9u;
    Item.Target = 0x3000ull;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == 1u && Ring[0].Kind == (RKG_CPUEV_KIND_PAGE_FAULT | RKG_CPUEV_KIND_GROUP_FAULT) &&
          Ring[0].Target == RKG_CPUEV_TARGET_ALL && Ring[0].Group == RKG_CPUEV_GROUP_ANY,
          "第 33 项：环里只剩一项 {Kind 0x%x, 全部, 组 0x%x}（项数 %u）：种类是环里与新项的并集", Ring[0].Kind,
          Ring[0].Group, N);
    // 收缩项覆盖之后到达的同种类事件（任何目标、任何组）：不再入环
    Item.Kind = RKG_CPUEV_KIND_GROUP_FAULT;
    Item.Group = 0x1234u;
    Item.Target = 0x4000ull;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == 1u, "收缩项 {页错误 | 组故障, 全部, 任意组} 覆盖之后的组故障（组 0x1234）：项数仍 1（%u）", N);
    // 收缩项没有的种类（引擎复位）照常追加
    Item.Kind = RKG_CPUEV_KIND_RESET;
    Item.Group = 0u;
    Item.Target = RKG_CPUEV_TARGET_ALL;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == 2u && Ring[1].Kind == RKG_CPUEV_KIND_RESET && Ring[1].Target == RKG_CPUEV_TARGET_ALL && Ring[1].Group == 0u,
          "收缩项不含引擎复位：追加在第 2 格（项数 %u）", N);
    // 未满时的覆盖：同目标同组号的组故障只占一格，别的组号、别的目标各占一格；全部目标的复位覆盖后到的复位
    memset(Ring, 0, sizeof(Ring));
    N = 0u;
    Item.Kind = RKG_CPUEV_KIND_GROUP_FAULT;
    Item.Group = 7u;
    Item.Target = 0x2000ull;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == 1u, "同种类、同目标、同组号的组故障第二次：已被覆盖，项数 1（%u）", N);
    Item.Group = 8u;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == 2u && Ring[1].Group == 8u, "同进程的另一个组（8）：不同组号不算覆盖，追加（项数 %u）", N);
    Item.Group = 7u;
    Item.Target = 0x3000ull;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == 3u && Ring[2].Target == 0x3000ull, "另一个进程的同号组：不同目标不算覆盖，追加（项数 %u）", N);
    Item.Kind = RKG_CPUEV_KIND_PAGE_FAULT;
    Item.Group = 0u;
    Item.Target = 0x2000ull;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == 4u && Ring[3].Kind == RKG_CPUEV_KIND_PAGE_FAULT,
          "同进程的页错误：种类不同不算覆盖，追加（项数 %u）", N);
    Item.Kind = RKG_CPUEV_KIND_RESET;
    Item.Target = RKG_CPUEV_TARGET_ALL;
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    N = RkgCpuEvRingMerge(Ring, N, &Item);
    Check(N == 5u, "引擎复位两次：第二次被第一次覆盖（项数 %u）", N);
    Check(RkgCpuEvRingMerge(Ring, N, NULL) == 5u && RkgCpuEvRingMerge(Ring, 40u, NULL) == RKG_CPUEV_RING_CAP,
          "新项为空：项数不变；项数大于容量时按容量");
  }

  // ---- 收缩项与匹配：任意组放过组过滤，几位并集的种类按其中任一位匹配，目标恒为全部 ----
  {
    uint64_t DevPtr = 0x1000ull;
    uint64_t ProcPtr = 0x2000ull;
    uint32_t Merged = RKG_CPUEV_KIND_PAGE_FAULT | RKG_CPUEV_KIND_GROUP_FAULT;

    Check(RKG_CPUEV_GROUP_ANY == 0xFFFFFFFFu, "任意组的取值 0xFFFFFFFF（组号是 0x1000 加递增序号）");
    Check(RkgCpuEvMatch(RKG_CPUEV_KIND_GROUP_FAULT, 7u, Merged, 0u, 1u, RKG_CPUEV_GROUP_ANY) == 1u,
          "组过滤 7 的对象遇到收缩项（任意组）：置位（原先组号 0 会被过滤掉，组故障因此丢失）");
    Check(RkgCpuEvMatch(RKG_CPUEV_KIND_DEBUG, 0u, Merged, 0u, 1u, RKG_CPUEV_GROUP_ANY) == 0u,
          "只要调试种类的对象：收缩项不含这一位，不置位");
    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_PAGE_FAULT, 0u, Merged, DevPtr, ProcPtr, RKG_CPUEV_TARGET_ALL,
                              RKG_CPUEV_GROUP_ANY) == 1u &&
          RkgCpuEvObjectMatch(RKG_CPUEV_KIND_GROUP_FAULT, 9u, Merged, DevPtr, ProcPtr, RKG_CPUEV_TARGET_ALL,
                              RKG_CPUEV_GROUP_ANY) == 1u,
          "收缩项按目标全部解释：页错误对象与组过滤 9 的组故障对象都置位");
    Check(RkgCpuEvMatch(RKG_CPUEV_KIND_GROUP_FAULT, 7u, RKG_CPUEV_KIND_GROUP_FAULT, 1u, 0u, 9u) == 0u,
          "普通项的组号 9 遇到组过滤 7：仍不置位（只有任意组放过）");
  }

  // ---- 匹配函数（RkgCpuEvMatch，design.md）：对象的 Kinds × 事件种类 × 目标 × GroupFilter × 组号 逐格 ----
  // 目标三档：相同（TargetSame 1、All 0）、不同（0、0）、全部（0、1）。期望写成表，次序是种类位 → 目标 → 组号。
  {
    static const uint32_t KindsIn[3] = { 0u, RKG_CPUEV_KIND_GROUP_FAULT, RKG_CPUEV_KIND_ALL };
    static const uint32_t KindIn[5] = {
      RKG_CPUEV_KIND_GROUP_FAULT, RKG_CPUEV_KIND_PAGE_FAULT, RKG_CPUEV_KIND_RESET, RKG_CPUEV_KIND_DEBUG,
      RKG_CPUEV_KIND_DISPLAY_CHANGE,
    };
    static const uint32_t SameIn[3] = { 1u, 0u, 0u };         // 目标相同 / 不同 / 全部
    static const uint32_t AllIn[3]  = { 0u, 0u, 1u };
    static const uint32_t FilterIn[2] = { 0u, 7u };
    static const uint32_t GroupIn[3]  = { 0u, 7u, 9u };
    // [对象 Kinds][事件种类][目标][GroupFilter][组号] → 1 = 置位这个对象
    static const uint8_t ExpectMatch[3][5][3][2][3] = {
      {   // Kinds 0：停用（还没有收到用途），任何事件都不置位
        { { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } } },   // GROUP_FAULT
        { { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } } },   // PAGE_FAULT
        { { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } } },   // RESET
        { { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } } },   // DEBUG
        { { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } } },   // DISPLAY_CHANGE（目标恒为全部）
      },
      {   // Kinds GROUP_FAULT：只有组故障那一位
        { { { 1, 1, 1 }, { 0, 1, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 1, 1, 1 }, { 0, 1, 0 } } },   // GROUP_FAULT
        { { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } } },   // PAGE_FAULT
        { { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } } },   // RESET
        { { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } } },   // DEBUG
        { { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } } },   // DISPLAY_CHANGE（目标恒为全部）
      },
      {   // Kinds ALL：五位都置上
        { { { 1, 1, 1 }, { 0, 1, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 1, 1, 1 }, { 0, 1, 0 } } },   // GROUP_FAULT
        { { { 1, 1, 1 }, { 0, 1, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 1, 1, 1 }, { 0, 1, 0 } } },   // PAGE_FAULT
        { { { 1, 1, 1 }, { 0, 1, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 1, 1, 1 }, { 0, 1, 0 } } },   // RESET
        { { { 1, 1, 1 }, { 0, 1, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 1, 1, 1 }, { 0, 1, 0 } } },   // DEBUG
        { { { 1, 1, 1 }, { 0, 1, 0 } }, { { 0, 0, 0 }, { 0, 0, 0 } }, { { 1, 1, 1 }, { 0, 1, 0 } } },   // DISPLAY_CHANGE（目标恒为全部）
      },
    };
    uint32_t k;
    uint32_t e;
    uint32_t d;
    uint32_t f;
    uint32_t g;

    for (k = 0u; k < 3u; k++) {
      for (e = 0u; e < 5u; e++) {
        for (d = 0u; d < 3u; d++) {
          for (f = 0u; f < 2u; f++) {
            for (g = 0u; g < 3u; g++) {
              uint32_t R = RkgCpuEvMatch(KindsIn[k], FilterIn[f], KindIn[e], SameIn[d], AllIn[d], GroupIn[g]);

              Check(R == ExpectMatch[k][e][d][f][g],
                    "匹配：Kinds 0x%x、事件 0x%x、目标 %s、Filter %u、组 %u -> %u（期望 %u）", KindsIn[k], KindIn[e],
                    (d == 0u) ? "same" : ((d == 1u) ? "other" : "all"), FilterIn[f], GroupIn[g], R, ExpectMatch[k][e][d][f][g]);
            }
          }
        }
      }
    }
  }

  // ---- 目标按种类解释（RkgCpuEvObjectMatch）：组故障与页错误比对象的进程，CPUEV_FIRE 比设备，引擎复位不看目标 ----
  // 对象的两个指针取两个不同的非零数（只比较、不解引用）。事件源给的是哪一个由种类决定，写错一边就整类事件不置位。
  {
    uint64_t DevPtr = 0x1000ull;                     // 对象的 Device（RKG_DEVICE 指针的取值）
    uint64_t ProcPtr = 0x2000ull;                    // 对象的 Process（RKG_PROCESS 指针的取值）

    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_GROUP_FAULT, 0u, RKG_CPUEV_KIND_GROUP_FAULT, DevPtr, ProcPtr, ProcPtr, 7u) == 1u,
          "组故障：事件目标是进程 -> 置位（group.c 传的就是 G->Vm->Process）");
    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_GROUP_FAULT, 0u, RKG_CPUEV_KIND_GROUP_FAULT, DevPtr, ProcPtr, DevPtr, 7u) == 0u,
          "组故障：事件目标是设备 -> 不置位（组故障不比设备）");
    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_GROUP_FAULT, 0u, RKG_CPUEV_KIND_GROUP_FAULT, DevPtr, ProcPtr,
                              RKG_CPUEV_TARGET_ALL, 7u) == 1u,
          "组故障：全部目标 -> 置位");
    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_PAGE_FAULT, 0u, RKG_CPUEV_KIND_PAGE_FAULT, DevPtr, ProcPtr, ProcPtr, 0u) == 1u &&
          RkgCpuEvObjectMatch(RKG_CPUEV_KIND_PAGE_FAULT, 0u, RKG_CPUEV_KIND_PAGE_FAULT, DevPtr, ProcPtr, DevPtr, 0u) == 0u,
          "页错误：按进程匹配，不比设备");
    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_DEBUG, 0u, RKG_CPUEV_KIND_DEBUG, DevPtr, ProcPtr, DevPtr, 0u) == 1u &&
          RkgCpuEvObjectMatch(RKG_CPUEV_KIND_DEBUG, 0u, RKG_CPUEV_KIND_DEBUG, DevPtr, ProcPtr, ProcPtr, 0u) == 0u,
          "CPUEV_FIRE：按设备匹配，不比进程");
    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_RESET, 0u, RKG_CPUEV_KIND_RESET, DevPtr, ProcPtr, RKG_CPUEV_TARGET_ALL, 0u) == 1u &&
          RkgCpuEvObjectMatch(RKG_CPUEV_KIND_RESET, 0u, RKG_CPUEV_KIND_RESET, DevPtr, ProcPtr, DevPtr, 0u) == 0u,
          "引擎复位：只看全部目标，带目标的项不置位");
    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_DISPLAY_CHANGE, 0u, RKG_CPUEV_KIND_DISPLAY_CHANGE, DevPtr, ProcPtr,
                              RKG_CPUEV_TARGET_ALL, 0u) == 1u &&
          RkgCpuEvObjectMatch(RKG_CPUEV_KIND_DISPLAY_CHANGE, 0u, RKG_CPUEV_KIND_DISPLAY_CHANGE, DevPtr, ProcPtr, DevPtr, 0u) == 0u,
          "显示口变化：只看全部目标（置位一侧传 NULL），带目标的项不置位");
    // 目标为空（没有进程时事件源不置位；这里直接喂 NULL 值也按"不相等"处理）
    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_GROUP_FAULT, 0u, RKG_CPUEV_KIND_GROUP_FAULT, DevPtr, RKG_CPUEV_TARGET_ALL,
                              RKG_CPUEV_TARGET_ALL, 7u) == 1u,
          "组故障：对象的进程为空、全部目标 -> 仍置位");
    // 种类位与组过滤照旧（这一层只换目标，不改变前两条规则）
    Check(RkgCpuEvObjectMatch(0u, 0u, RKG_CPUEV_KIND_GROUP_FAULT, DevPtr, ProcPtr, ProcPtr, 7u) == 0u,
          "Kinds 为 0（停用）：目标对得上也不置位");
    Check(RkgCpuEvObjectMatch(RKG_CPUEV_KIND_GROUP_FAULT, 7u, RKG_CPUEV_KIND_GROUP_FAULT, DevPtr, ProcPtr, ProcPtr, 9u) == 0u &&
          RkgCpuEvObjectMatch(RKG_CPUEV_KIND_GROUP_FAULT, 7u, RKG_CPUEV_KIND_GROUP_FAULT, DevPtr, ProcPtr, ProcPtr, 7u) == 1u,
          "组过滤 7：同号组置位、别的组不置位");
  }
}

// =====================================================================================================================
// KMD-LC-CAPS new query types：2.9～3.2 新增的查询类型 34～46 的回答方式。
//   34、35 在 2.9 引入（34 报 GPU 物理地址 40 位，35 全 0），36～38 在 3.1
//   引入、39～46 在 3.2 引入，全部回不支持并写原因（页式显存管理、GPU 分区、用户态提交都没有握手）。
//   逐格：类型 33～48 × 级别 27 与 32（32 是板上 dxgkrnl 报的接口版本 0x11007 对应的一档）；另加 0、28、29、30、31、33 六档看引入级别的边界。
//   级别低于引入级别时表项回 NULL，按未知类型处理（返回的不支持与升级前逐字相同）。
//   "未定/未指定"一类取值：DXGK_QUERYADAPTERINFOTYPE 没有这样的成员，按原样输入的是 3（RESERVED）、32（枚举里
//   跳过的号，没有名字）、47、48（本表之外的两个 3.2 类型，47 在板上被 3.2 系统问过一次）、0（UMDRIVERPRIVATE）、0xFFFFFFFF。
//   回答的取值：34 报 2^40 − 1（GPU 物理地址 40 位），35 报全 0（不支持隔离与重映射）。
// =====================================================================================================================

void
TestQaiNewTypes (void)
{
  static const struct {
    uint32_t        Type;
    uint32_t        Level;
    RKG_QAI_ANSWER   Answer;
    const char     *What;
  } Rows[] = {
    { 34u, 29u, RKG_QAI_ANSWER_PHYSICAL_MEMORY, "PHYSICAL_MEMORY_CAPS" },
    { 35u, 29u, RKG_QAI_ANSWER_ZERO_CAPS,       "IOMMU_CAPS" },
    { 36u, 31u, RKG_QAI_ANSWER_REFUSED,         "HARDWARERESERVEDRANGES2" },
    { 37u, 31u, RKG_QAI_ANSWER_REFUSED,         "NATIVE_FENCE_CAPS" },
    { 38u, 31u, RKG_QAI_ANSWER_REFUSED,         "USERMODESUBMISSION_CAPS" },
    { 39u, 32u, RKG_QAI_ANSWER_REFUSED,         "DIRTYBITTRACKINGCAPS" },
    { 40u, 32u, RKG_QAI_ANSWER_REFUSED,         "DIRTYBITTRACKINGSEGMENTCAPS" },
    { 41u, 32u, RKG_QAI_ANSWER_REFUSED,         "SCATTER_RESERVE" },
    { 42u, 32u, RKG_QAI_ANSWER_REFUSED,         "QUERYPAGINGBUFFERINFO" },
    { 43u, 32u, RKG_QAI_ANSWER_REFUSED,         "QUERYSEGMENTCOUNT" },
    { 44u, 32u, RKG_QAI_ANSWER_REFUSED,         "QUERYSEGMENT5" },
    { 45u, 32u, RKG_QAI_ANSWER_REFUSED,         "QUERYMMUCOUNT" },
    { 46u, 32u, RKG_QAI_ANSWER_REFUSED,         "QUERYMMUS" },
  };
  static const uint32_t Levels[] = { 0u, 27u, 28u, 29u, 30u, 31u, 32u, 33u };
  static const struct {
    uint32_t    Type;
    const char *What;
  } NotInTable[] = {
    { 0u,          "0（UMDRIVERPRIVATE，由别的分支应答）" },
    { 3u,          "3（RESERVED）" },
    { 32u,         "32（枚举里跳过的号，没有名字）" },
    { 33u,         "33（SCANOUT_CAPS，本表不管）" },
    { 47u,         "47（64BITONLYCAPS，3.2 的另一个类型）" },
    { 48u,         "48（PAGINGPROCESSGPUVASIZE，3.2 的另一个类型）" },
    { 100u,        "100（表外）" },
    { 0xFFFFFFFFu, "0xFFFFFFFF（极端值）" },
  };
  const uint32_t N = (uint32_t)(sizeof(Rows) / sizeof(Rows[0]));
  uint32_t I;
  uint32_t J;
  uint32_t T;

  Section("KMD-LC-CAPS new query types");

  Check((uint32_t)RKG_QAI_ANSWER_COUNT == N && N == 13u, "表 13 项，与 RKG_QAI_ANSWER_COUNT 一致");
  Check(RKG_QAI_TYPE_PHYSICAL_MEMORY_CAPS == 34u && RKG_QAI_TYPE_IOMMU_CAPS == 35u &&
        RKG_QAI_TYPE_HARDWARERESERVEDRANGES2 == 36u && RKG_QAI_TYPE_USERMODESUBMISSION_CAPS == 38u &&
        RKG_QAI_TYPE_DIRTYBITTRACKINGCAPS == 39u && RKG_QAI_TYPE_QUERYMMUS == 46u,
        "本文件的类型号与 DXGKQAITYPE_* 的数值一致（34、35、36、38、39、46）");
  Check(RKG_QAI_PA_LIMIT == 0xFFFFFFFFFFull && RKG_QAI_PA_CAPS_SIZE == 8u && RKG_QAI_IOMMU_CAPS_SIZE == 4u,
        "34 的上限 2^40 − 1、输出 8 字节；35 的输出 4 字节");

  // 类型 33～48 逐格：表里有且级别够才给回答方式，否则 NULL（落回未知类型）
  for (I = 0; I < (uint32_t)(sizeof(Levels) / sizeof(Levels[0])); I++) {
    for (T = 33u; T <= 48u; T++) {
      const RKG_QAI_ANSWER_INFO *P = RkgQaiAnswerInfo(Levels[I], T);
      const char *ExpectReason = NULL;
      uint32_t    ExpectLevel = 0u;
      uint32_t    Found = 0u;

      for (J = 0; J < N; J++) {
        if (Rows[J].Type == T) {
          ExpectLevel = Rows[J].Level;
          ExpectReason = Rows[J].What;
          Found = 1u;
        }
      }
      if (Found == 0u || Levels[I] < ExpectLevel) {
        Check(P == NULL, "级别 %u、类型 %u -> 不在表里，按未知类型处理", Levels[I], T);
      } else {
        Check(P != NULL && P->Type == T && P->Level == ExpectLevel && P->Reason != NULL && P->Reason[0] != '\0',
              "级别 %u、类型 %u（%s）-> 引入级别 %u，原因非空", Levels[I], T, ExpectReason, ExpectLevel);
      }
    }
  }

  // 回答方式逐项：34 报 40 位地址，35 全 0，36～46 回不支持
  for (J = 0; J < N; J++) {
    const RKG_QAI_ANSWER_INFO *P = RkgQaiAnswerInfo(32u, Rows[J].Type);

    Check(P != NULL && P->Answer == Rows[J].Answer, "类型 %u（%s）在 3.2 档的回答方式 = %d", Rows[J].Type, Rows[J].What,
          (int)Rows[J].Answer);
  }
  Check(RkgQaiAnswerInfo(32u, 34u)->Answer == RKG_QAI_ANSWER_PHYSICAL_MEMORY && RkgQaiAnswerInfo(32u, 35u)->Answer == RKG_QAI_ANSWER_ZERO_CAPS,
        "34 成功报地址、35 成功报全 0");
  for (T = 36u; T <= 46u; T++) {
    Check(RkgQaiAnswerInfo(32u, T)->Answer == RKG_QAI_ANSWER_REFUSED, "类型 %u 在 3.2 档回不支持并写原因", T);
  }

  // 引入级别的边界：2.9 档还没有 36，3.1 档还没有 39
  Check(RkgQaiAnswerInfo(29u, 34u) != NULL && RkgQaiAnswerInfo(29u, 35u) != NULL && RkgQaiAnswerInfo(29u, 36u) == NULL,
        "2.9 档：34、35 有回答，36 还没有");
  Check(RkgQaiAnswerInfo(31u, 36u) != NULL && RkgQaiAnswerInfo(31u, 38u) != NULL && RkgQaiAnswerInfo(31u, 39u) == NULL,
        "3.1 档：36～38 有回答，39 还没有");
  Check(RkgQaiAnswerInfo(30u, 34u) != NULL && RkgQaiAnswerInfo(30u, 36u) == NULL, "3.0 档：只有 2.9 的类型");
  Check(RkgQaiAnswerInfo(33u, 46u) != NULL, "3.3 档（不在级别表里）仍按 3.2 的类型回答");

  // 表外的类型号：任何级别都回 NULL
  for (I = 0; I < (uint32_t)(sizeof(NotInTable) / sizeof(NotInTable[0])); I++) {
    Check(RkgQaiAnswerInfo(32u, NotInTable[I].Type) == NULL && RkgQaiAnswerInfo(27u, NotInTable[I].Type) == NULL,
          "%s -> 不在表里（2.7 与 3.2 两个档都是）", NotInTable[I].What);
  }

  // 同一个类型只出现一次：表是线性查找，重复会让后面的项永远查不到
  for (I = 0; I < N; I++) {
    for (J = I + 1; J < N; J++) {
      Check(Rows[I].Type != Rows[J].Type, "类型号不重复：%u 与 %u", Rows[I].Type, Rows[J].Type);
    }
  }
}

// =====================================================================================================================
// KMD-LC-CAPS caps contextless present（header-only ddilevel.h）：DRIVERCAPS 的 MiscCaps.SupportContextlessPresent。
//   WDDM 2.4 起这一位要求为 1，WDDM2.4 Mandatory Caps 的原文是
//   "SUCCEEDED(pCaps->SupportContextlessPresent ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL): SupportContextlessPresent
//   required on WDDM2.4+"，同一轮的 "Driver version is 3000" 说明板上的适配器报的是 WDDM 3.0。
//   真实输入取这一轮的取值：接口级别 30（WDDMVersion 0x3000）与"这一位为 0"的失败结论。逐格：五个编译级别
//   27、29、30、31、32 × 挂 / 不挂 DxgkDdiPresent（显示与渲染变体挂，只计算变体不挂），另加不认识级别的
//   0、23、24、28、33。位值与"从哪一版起"按 [SDK: shared/d3dkmddi.h] 的 MiscCaps 与 DXGKDDI_WDDMv2_4 = 0x2400。
// =====================================================================================================================

void
TestQaiContextlessPresent (void)
{
  static const uint32_t Levels[] = { 27u, 29u, 30u, 31u, 32u };
  static const uint32_t Unknown[] = { 0u, 23u, 24u, 28u, 33u };
  const uint32_t N = (uint32_t)(sizeof(Levels) / sizeof(Levels[0]));
  uint32_t I;

  Section("KMD-LC-CAPS caps contextless present");

  // 位值与起始版本：MiscCaps 的位 0，从 DXGKDDI_WDDMv2_4 = 0x2400 起要求
  Check(RKG_DDI_MISC_CAPS_CONTEXTLESS_PRESENT == 0x1u, "这一位是 MiscCaps 的位 0（0x%08x）", RKG_DDI_MISC_CAPS_CONTEXTLESS_PRESENT);
  Check(RKG_DDI_CONTEXTLESS_PRESENT_WDDM == 0x2400u, "这一位从 WDDM 2.4（0x2400）起要求");

  // 逐格：挂了 DxgkDdiPresent 的变体在每个编译级别上都报这一位
  for (I = 0; I < N; I++) {
    Check(RkgDdiLevelContextlessPresent(Levels[I], 1u) == RKG_DDI_MISC_CAPS_CONTEXTLESS_PRESENT,
          "[board 级别 %u] 挂了 DxgkDdiPresent -> 报这一位", Levels[I]);
    Check(RkgDdiLevelContextlessPresent(Levels[I], 0u) == 0u, "级别 %u：只计算变体不挂 DxgkDdiPresent -> 不报", Levels[I]);
    Check(RkgDdiLevelContextlessPresent(Levels[I], 2u) == RKG_DDI_MISC_CAPS_CONTEXTLESS_PRESENT,
          "级别 %u：开关类的非 0 取值按\"挂了\"处理", Levels[I]);
  }

  // 板上这一轮：接口级别 30 报 WDDMVersion 0x3000（原文 "Driver version is 3000"），这一位由 0 变成 1
  Check(RkgDdiLevelWddmVersion(30u) == 0x3000u, "[board] 级别 30 -> WDDMVersion 0x3000，与原文 \"Driver version is 3000\" 一致");
  Check(RkgDdiLevelContextlessPresent(30u, 1u) == RKG_DDI_MISC_CAPS_CONTEXTLESS_PRESENT &&
        (RkgDdiLevelContextlessPresent(30u, 1u) & RKG_DDI_MISC_CAPS_CONTEXTLESS_PRESENT) != 0u,
        "[board] 原文判据 SUCCEEDED(pCaps->SupportContextlessPresent) 在这一档成立");

  // 不认识的级别：不管挂没挂 Present 都回 0
  for (I = 0; I < (uint32_t)(sizeof(Unknown) / sizeof(Unknown[0])); I++) {
    Check(RkgDdiLevelContextlessPresent(Unknown[I], 1u) == 0u && RkgDdiLevelContextlessPresent(Unknown[I], 0u) == 0u,
          "级别 %u 不在五档里 -> 回 0（不报这一位）", Unknown[I]);
  }
}

// =====================================================================================================================
// KMD-LC-CAPS caps cross adapter resource（header-only ddilevel.h）：DRIVERCAPS 的 MemoryManagementCaps.CrossAdapterResource。
//   WDDM 1.3 起这一位有效；HLK 的 WDDM2.4 Mandatory Caps 在 SupportContextlessPresent 之后检查
//   "SUCCEEDED(pCaps13->SupportCrossAdapterResource ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL):
//   SupportCrossAdapterResource required on WDDM2.4+ - Value (0xc0000001)"。同一轮的 "Driver version is 3000"
//   说明板上的适配器报的是 WDDM 3.0，DRIVERCAPS 的 misc caps 已带 SupportContextlessPresent。
//   真实输入取这一轮的取值：接口级别 30 与 WDDMVersion 0x3000。HLK 原文的失败值 0xc0000001 只说明该轮这一位
//   为 0，本用例不构造 DRIVERCAPS 应答。位值按 [SDK: shared/d3dkmddi.h]：DXGK_VIDMMCAPS 的位 4，dxgkrnl 把它放到用户态查询
//   KMTQAITYPE_WDDM_1_3_CAPS（22）的位 5。
// =====================================================================================================================

void
TestQaiCrossAdapterResource (void)
{
  static const uint32_t Levels[] = { 27u, 29u, 30u, 31u, 32u };
  static const uint32_t Unknown[] = { 0u, 23u, 24u, 28u, 33u };
  const uint32_t N = (uint32_t)(sizeof(Levels) / sizeof(Levels[0]));
  uint32_t I;

  Section("KMD-LC-CAPS caps cross adapter resource");

  // 位值与起始版本：MemoryManagementCaps 的位 4，从 WDDM 1.3（0x1300）起有效
  Check(RKG_DDI_MMCAPS_CROSS_ADAPTER_RESOURCE == 0x10u, "这一位是 MemoryManagementCaps 的位 4（0x%08x）",
        RKG_DDI_MMCAPS_CROSS_ADAPTER_RESOURCE);
  Check(RKG_DDI_CROSS_ADAPTER_RESOURCE_WDDM == 0x1300u, "这一位从 WDDM 1.3（0x1300）起有效");

  // 用户态查询 22 的位 5：dxgkrnl 把驱动侧位 4 左移一位放进 D3DKMT_WDDM_1_3_CAPS
  Check(RKG_DDI_MMCAPS_CROSS_ADAPTER_RESOURCE == (0x20u >> 1),
        "用户态查询 KMTQAITYPE_WDDM_1_3_CAPS 的 SupportCrossAdapterResource 是位 5（0x20），驱动侧是位 4");

  // 逐格：五档编译级别都报这一位
  for (I = 0; I < N; I++) {
    Check(RkgDdiLevelCrossAdapterResource(Levels[I]) == RKG_DDI_MMCAPS_CROSS_ADAPTER_RESOURCE,
          "级别 %u -> 报这一位", Levels[I]);
  }

  // 板上这一轮：接口级别 30 报 WDDMVersion 0x3000（原文 "Driver version is 3000"），这一位由 0 变成 1
  Check(RkgDdiLevelWddmVersion(30u) == 0x3000u, "[board] 级别 30 -> WDDMVersion 0x3000，与原文 \"Driver version is 3000\" 一致");
  Check(RkgDdiLevelCrossAdapterResource(30u) == RKG_DDI_MMCAPS_CROSS_ADAPTER_RESOURCE,
        "[board] 级别 30 报这一位，原文判据 SUCCEEDED(pCaps13->SupportCrossAdapterResource) 在这一档成立");

  // 不认识的级别：回 0，与其它按级别取值的函数一致
  for (I = 0; I < (uint32_t)(sizeof(Unknown) / sizeof(Unknown[0])); I++) {
    Check(RkgDdiLevelCrossAdapterResource(Unknown[I]) == 0u, "级别 %u 不在五档里 -> 回 0", Unknown[I]);
  }
}

// =====================================================================================================================
// KMD-LC-UPG feature interface：3.2 特性接口的纯判定（feature.h / feature_calc.c）。
//   特性表的报告规则：
//   HWSCH（0）在开关 HwSch 等于 1 时报支持，HWFLIPQUEUE（1）在开关 HwFlipQueue 等于 1 且本模块就绪时报支持，
//   NATIVE_FENCE（37）在开关 FeatureProbe 的位 0 为 1 时报支持，KMD_SIGNAL_CPU_EVENT（3）与
//   SHARE_BACKING_STORE_WITH_KMD（5）不看开关、恒报支持，其余驱动类特性（0～5、31～37 中的其余 8 项）不报、版本 0～0。
//   逐格：特性号 0～5、6、31～37、38、0x10000000（系统类）、0xFFFFFFFF × HwSch 0/1/2 × FeatureProbe 0/1 ×
//   AllowExperimental 真假（HwFlipQueue 的开关与就绪位在这张表里固定取 0，两种取值的组合另列）；QueryFeatureInterface
//   再乘版本 0、1、2。
//   真实输入：板上 26100 的 dxgkrnl 在 StartDevice 之前先要 2 版（56 字节）、再要 1 版（48 字节）
//   所以版本 2 必须落在"不支持"那一档。
//   DXGK_FEATURE_ID 没有"未定 / 未指定"成员，表外的取值用 6（RESERVED_1）、38（越过最后一个号）、
//   0x10000000（系统类的第一个号）与 0xFFFFFFFF（全 1）。
// =====================================================================================================================

void
TestFeatureInterface (void)
{
  static const struct {
    uint32_t    Id;
    const char *Name;
    uint32_t    NeedsHwSch;      // 1 = 报支持要求开关 Parameters\HwSch 等于 1
    uint32_t    NeedsProbe;      // 1 = 报支持要求开关 Parameters\FeatureProbe 的位 0
    uint32_t    NeedsHwfq;       // 1 = 报支持要求开关 Parameters\HwFlipQueue 等于 1 且本模块就绪
    uint32_t    Always;          // 1 = 驱动已实现，不看开关（表中 3、5 两行恒报支持）
  } Rows[] = {
    {  0u, "HWSCH",                        1u, 0u, 0u, 0u },
    {  1u, "HWFLIPQUEUE",                  0u, 0u, 1u, 0u },
    {  2u, "LDA_GPUPV",                    0u, 0u, 0u, 0u },
    {  3u, "KMD_SIGNAL_CPU_EVENT",         0u, 0u, 0u, 1u },
    {  4u, "USER_MODE_SUBMISSION",         0u, 0u, 0u, 0u },
    {  5u, "SHARE_BACKING_STORE_WITH_KMD", 0u, 0u, 0u, 1u },
    { 31u, "SAMPLE",                       0u, 0u, 0u, 0u },
    { 32u, "PAGE_BASED_MEMORY_MANAGER",    0u, 0u, 0u, 0u },
    { 33u, "KERNEL_MODE_TESTING",          0u, 0u, 0u, 0u },
    { 34u, "64K_PT_DEMOTION_FIX",          0u, 0u, 0u, 0u },
    { 35u, "GPUPV_PRESENT_HWQUEUE",        0u, 0u, 0u, 0u },
    { 36u, "GPUVAIOMMU",                   0u, 0u, 0u, 0u },
    { 37u, "NATIVE_FENCE",                 0u, 1u, 0u, 0u },
  };
  static const uint32_t Ids[] = { 0u, 1u, 2u, 3u, 4u, 5u, 6u, 31u, 32u, 33u, 34u, 35u, 36u, 37u, 38u, 0x10000000u,
                                  0xFFFFFFFFu };
  static const uint32_t HwSch[] = { 0u, 1u, 2u };     // 2 = 只询问系统、不声明支持，所以 HWSCH 不报
  static const uint32_t Probe[] = { 0u, 1u };
  static const uint32_t Allow[] = { 0u, 1u };
  static const uint32_t Versions[] = { 0u, 1u, 2u };
  const uint32_t N = (uint32_t)(sizeof(Rows) / sizeof(Rows[0]));
  uint32_t I;
  uint32_t J;
  uint32_t K;
  uint32_t A;
  uint32_t V;

  Section("KMD-LC-UPG feature interface");

  // 表本身：13 项、号与名字、号不重复、名字不重复（日志靠名字认特性）
  Check(N == 13u && RKG_FEATURE_ID_MAX == 37u && RKG_FEATURE_ID_OS_FIRST == 0x10000000u,
        "表 13 项、最后一个号 37、系统类从 0x10000000 起");
  for (I = 0; I < N; I++) {
    const RKG_FEATURE_ENTRY *P = RkgFeatureEntry(Rows[I].Id);

    Check(P != NULL && P->Id == Rows[I].Id && strcmp(P->Name, Rows[I].Name) == 0 &&
          strcmp(RkgFeatureName(Rows[I].Id), Rows[I].Name) == 0 && P->Experimental == 0u,
          "特性 %u 的名字 %s、不标实验", Rows[I].Id, Rows[I].Name);
  }
  Check(RKG_FEATURE_INTERFACE_SIZE_V1 == 48u && RKG_FEATURE_INTERFACE_SIZE_V2 == 56u &&
        RKG_FEATURE_INTERFACE_VERSION_1 == 1u,
        "1 版 48 字节（Size 2 + Version 2 + 对齐 4 + Context 8 + 四个函数指针 32）、2 版 56 字节");
  Check(RKG_FEATURE_VERSION_MIN == 1u && RKG_FEATURE_VERSION_MAX == 1u, "报支持的特性版本范围 1～1");
  for (I = 0; I < N; I++) {
    for (J = I + 1; J < N; J++) {
      Check(Rows[I].Id != Rows[J].Id && strcmp(Rows[I].Name, Rows[J].Name) != 0, "号与名字都不重复：%u %s / %u %s",
            Rows[I].Id, Rows[I].Name, Rows[J].Id, Rows[J].Name);
    }
  }

  // QueryFeatureSupport：出参先填垃圾，函数必须自己清成不支持再按表回答
  for (I = 0; I < (uint32_t)(sizeof(Ids) / sizeof(Ids[0])); I++) {
    const RKG_FEATURE_ENTRY *Row = RkgFeatureEntry(Ids[I]);
    uint32_t                 NeedsHwSch = 0u;
    uint32_t                 NeedsProbe = 0u;
    uint32_t                 NeedsHwfq = 0u;
    uint32_t                 Always = 0u;
    // 硬件翻转队列的开关与就绪位在这里固定取 0：第 1 号因此不报支持，与起点的期望相同。四种取值组合在函数末尾单列。
    const uint32_t           HwfqOn = 0u;
    const uint32_t           HwfqReady = 0u;
    const uint32_t           NHw = (uint32_t)(sizeof(HwSch) / sizeof(HwSch[0]));
    const uint32_t           NPr = (uint32_t)(sizeof(Probe) / sizeof(Probe[0]));
    const uint32_t           NAl = (uint32_t)(sizeof(Allow) / sizeof(Allow[0]));

    for (J = 0; J < N; J++) {
      if (Rows[J].Id == Ids[I]) {
        NeedsHwSch = Rows[J].NeedsHwSch;
        NeedsProbe = Rows[J].NeedsProbe;
        NeedsHwfq = Rows[J].NeedsHwfq;
        Always = Rows[J].Always;
      }
    }
    for (J = 0; J < NHw; J++) {
      for (K = 0; K < NPr; K++) {
        for (A = 0; A < NAl; A++) {
          RKG_FEATURE_SUPPORT S;
          uint32_t            R;
          uint32_t            Supported;

          memset(&S, 0xAA, sizeof(S));
          R = RkgFeatureSupport(Ids[I], Allow[A], HwSch[J], Probe[K], HwfqOn, HwfqReady, &S);
          Supported = (Row == NULL) ? 0u
                                    : (uint32_t)((Always != 0u || (NeedsHwSch != 0u && HwSch[J] == 1u) ||
                                                  (NeedsProbe != 0u && Probe[K] == 1u) ||
                                                  (NeedsHwfq != 0u && HwfqOn == 1u && HwfqReady == 1u)) ? 1u : 0u);
          Check(R == ((Row != NULL) ? RKG_FEATURE_QUERY_KNOWN : RKG_FEATURE_QUERY_UNKNOWN) &&
                S.SupportedByDriver == Supported && S.SupportedOnCurrentConfig == Supported &&
                S.MinVersion == (Supported ? 1u : 0u) && S.MaxVersion == (Supported ? 1u : 0u) &&
                S.Experimental == 0u,
                "id 0x%08x（%s）HwSch %u FeatureProbe %u AllowExperimental %u -> %s，版本 %u..%u",
                Ids[I], (Row != NULL) ? Row->Name : "表外", HwSch[J], Probe[K], Allow[A],
                (Row == NULL) ? "不在表里" : (Supported ? "报支持" : "不报支持"), S.MinVersion, S.MaxVersion);
        }
      }
    }
  }

  // QueryFeatureInterface：不支持的特性与越界版本都不成功，支持的版本 1 成功且没有接口（大小 0）
  for (I = 0; I < (uint32_t)(sizeof(Ids) / sizeof(Ids[0])); I++) {
    const RKG_FEATURE_ENTRY *Row = RkgFeatureEntry(Ids[I]);
    uint32_t                 NeedsHwSch = 0u;
    uint32_t                 NeedsProbe = 0u;
    uint32_t                 NeedsHwfq = 0u;
    uint32_t                 Always = 0u;
    const uint32_t           HwfqOn = 0u;             // 同上一段：第 1 号不报支持，与起点相同
    const uint32_t           HwfqReady = 0u;
    const uint32_t           NHw = (uint32_t)(sizeof(HwSch) / sizeof(HwSch[0]));
    const uint32_t           NPr = (uint32_t)(sizeof(Probe) / sizeof(Probe[0]));
    const uint32_t           NVer = (uint32_t)(sizeof(Versions) / sizeof(Versions[0]));

    for (J = 0; J < N; J++) {
      if (Rows[J].Id == Ids[I]) {
        NeedsHwSch = Rows[J].NeedsHwSch;
        NeedsProbe = Rows[J].NeedsProbe;
        NeedsHwfq = Rows[J].NeedsHwfq;
        Always = Rows[J].Always;
      }
    }
    for (J = 0; J < NHw; J++) {
      for (K = 0; K < NPr; K++) {
        uint32_t NowSupported = (Row == NULL) ? 0u
                                             : (uint32_t)((Always != 0u || (NeedsHwSch != 0u && HwSch[J] == 1u) ||
                                                           (NeedsProbe != 0u && Probe[K] == 1u) ||
                                                           (NeedsHwfq != 0u && HwfqOn == 1u && HwfqReady == 1u)) ? 1u : 0u);

        for (V = 0; V < NVer; V++) {
          uint32_t Size = 0xDEADBEEFu;
          uint32_t R = RkgFeatureInterfaceQuery(Ids[I], Versions[V], 1u, HwSch[J], Probe[K], HwfqOn, HwfqReady, &Size);
          uint32_t Expect = (NowSupported == 0u) ? RKG_FEATURE_IFACE_UNSUPPORTED
                                                 : ((Versions[V] < 1u || Versions[V] > 1u)
                                                        ? RKG_FEATURE_IFACE_BAD_VERSION
                                                        : RKG_FEATURE_IFACE_OK);

          Check(R == Expect && Size == 0u, "id 0x%08x（%s）版本 %u、HwSch %u、FeatureProbe %u -> 结果 %u，接口大小 0",
                Ids[I], RkgFeatureName(Ids[I]), Versions[V], HwSch[J], Probe[K], R);
        }
      }
    }
  }

  // 出参为空、接口大小为空时不写内存；开关 FeatureProbe 的归一只有 1 算打开
  Check(RkgFeatureSupport(0u, 0u, 1u, 0u, 0u, 0u, NULL) == RKG_FEATURE_QUERY_KNOWN &&
        RkgFeatureSupport(6u, 0u, 1u, 0u, 0u, 0u, NULL) == RKG_FEATURE_QUERY_UNKNOWN,
        "出参为空时只回号在不在表里");
  Check(RkgFeatureInterfaceQuery(0u, 1u, 1u, 1u, 0u, 0u, 0u, NULL) == RKG_FEATURE_IFACE_OK,
        "接口大小出参为空时不写内存，判定照旧");
  Check(RkgFeatureProbeNormalize(0u, 1u) == 0u && RkgFeatureProbeNormalize(1u, 1u) == 1u &&
        RkgFeatureProbeNormalize(1u, 0u) == 0u && RkgFeatureProbeNormalize(1u, 2u) == 0u &&
        RkgFeatureProbeNormalize(1u, 0xFFFFFFFFu) == 0u,
        "FeatureProbe 只有写 1 算打开，没有这个值 / 0 / 2 / 0xFFFFFFFF 都按 0");

  // 第 1 号 HWFLIPQUEUE：开关 HwFlipQueue 0、1 × 就绪位 0、1 四种组合。其余条件固定为 HwSch 1、FeatureProbe 0、
  // AllowExperimental 0。只有开关 1 且就绪 1 时报支持（版本 1～1、当前配置 1）；其余三格与没有实现的行相同。
  // 就绪位由入参给：本模块就绪位为 0，取 1 的两格是模块就绪之后的样子。
  {
    static const uint32_t Ons[] = { 0u, 1u };
    static const uint32_t Readies[] = { 0u, 1u };
    uint32_t              On;
    uint32_t              Ready;

    for (On = 0; On < 2u; On++) {
      for (Ready = 0; Ready < 2u; Ready++) {
        RKG_FEATURE_SUPPORT S;
        uint32_t            R;
        uint32_t            Expect = (Ons[On] == 1u && Readies[Ready] == 1u) ? 1u : 0u;

        memset(&S, 0xAA, sizeof(S));
        R = RkgFeatureSupport((uint32_t)RKG_FEATURE_ID_HWFLIPQUEUE, 0u, 1u, 0u, Ons[On], Readies[Ready], &S);
        Check(R == RKG_FEATURE_QUERY_KNOWN && S.SupportedByDriver == Expect && S.SupportedOnCurrentConfig == Expect &&
              S.MinVersion == (Expect ? 1u : 0u) && S.MaxVersion == (Expect ? 1u : 0u),
              "HWFLIPQUEUE：开关 %u、就绪 %u -> %s，版本 %u..%u", Ons[On], Readies[Ready],
              (Expect != 0u) ? "报支持" : "不报支持", S.MinVersion, S.MaxVersion);
        Check(RkgFeatureInterfaceQuery((uint32_t)RKG_FEATURE_ID_HWFLIPQUEUE, 1u, 0u, 1u, 0u, Ons[On], Readies[Ready],
                                       NULL) == (uint32_t)((Expect != 0u) ? RKG_FEATURE_IFACE_OK
                                                                          : RKG_FEATURE_IFACE_UNSUPPORTED),
              "HWFLIPQUEUE：开关 %u、就绪 %u 的接口查询与特性表同一结论", Ons[On], Readies[Ready]);
      }
    }
  }
  // 开关 HwFlipQueue 的规范化：写 1 报支持；写 2 与"没有这个值"都不报。feature.c 读取时用 RkgHwfqCalcSwitch 归一
  // 成 0 或 1（归一本身的用例在 hosttest_hwfq 的 DSP-SCAN-HWFQ-CAP 组），这里核对特性表这一层看到的三种取值。
  {
    static const uint32_t Switch[] = { 1u, 2u, 0u };      // 1 = 写 1，2 = 写了别的数（归一成 0），0 = 没有这个值

    for (I = 0; I < (uint32_t)(sizeof(Switch) / sizeof(Switch[0])); I++) {
      RKG_FEATURE_SUPPORT S;
      uint32_t            Expect = (Switch[I] == 1u) ? 1u : 0u;

      memset(&S, 0xAA, sizeof(S));
      (void)RkgFeatureSupport((uint32_t)RKG_FEATURE_ID_HWFLIPQUEUE, 0u, 1u, 0u, Switch[I], 1u, &S);
      Check(S.SupportedByDriver == Expect, "HWFLIPQUEUE：开关取值 %u -> %s", Switch[I],
            (Expect != 0u) ? "报支持" : "不报支持");
    }
  }
  // 真实的就绪常量参与时第 1 号的回答：RKG_HWFQ_READY 为 0 时开关写 1 也不报支持，包因此收不到带目标时刻的翻页。
  Check(RKG_HWFQ_READY == 0u || RKG_HWFQ_READY == 1u, "RKG_HWFQ_READY 只取 0 或 1（现在是 %u）", (uint32_t)RKG_HWFQ_READY);
  {
    RKG_FEATURE_SUPPORT S;

    memset(&S, 0xAA, sizeof(S));
    (void)RkgFeatureSupport((uint32_t)RKG_FEATURE_ID_HWFLIPQUEUE, 0u, 1u, 0u, 1u, (uint32_t)RKG_HWFQ_READY, &S);
    Check(S.SupportedByDriver == (uint32_t)((RKG_HWFQ_READY != 0u) ? 1u : 0u),
          "开关 1 时第 1 号报支持与 RKG_HWFQ_READY 一致");
  }
}

// =====================================================================================================================
// KMD-LC-UPG feature probe：系统侧特性查询的三条路（3.2 特性接口、2.9 起的 DxgkCbQueryFeatureSupport、
//   2.7 的 DxgkCbIsFeatureEnabled）的选路与答复整理（feature.h / feature_calc.c）。
//   逐格：三条路 × 三种答复（系统允许、系统不允许、调用失败）。
//   真实输入一：本机 2.7 包在板上问 HWSCH 的回调成功、系统答 os allows 0
//   按 ife 一路原样输入。
//   真实输入二：板上 26100 在 StartDevice 之前先要特性接口 2 版（56 字节）、再要 1 版（48 字节）
//   按这两个大小核对常量。
// =====================================================================================================================

void
TestFeatureProbe (void)
{
  static const struct {
    uint32_t    Iface;
    uint32_t    Level;
    uint32_t    Via;
    const char *What;
  } Routes[] = {
    { 1u, 27u, RKG_FEATURE_VIA_IFACE, "有系统接口、级别 27" },
    { 1u, 32u, RKG_FEATURE_VIA_IFACE, "有系统接口、级别 32" },
    { 0u, 29u, RKG_FEATURE_VIA_QFS,   "无接口、级别 29" },
    { 0u, 30u, RKG_FEATURE_VIA_QFS,   "无接口、级别 30" },
    { 0u, 31u, RKG_FEATURE_VIA_QFS,   "无接口、级别 31" },
    { 0u, 32u, RKG_FEATURE_VIA_QFS,   "无接口、级别 32" },
    { 0u, 27u, RKG_FEATURE_VIA_IFE,   "无接口、级别 27" },
    { 0u, 28u, RKG_FEATURE_VIA_NONE,  "无接口、级别 28（构建不会出现）" },
    { 0u, 33u, RKG_FEATURE_VIA_NONE,  "无接口、级别 33（构建不会出现）" },
    { 0u, 26u, RKG_FEATURE_VIA_NONE,  "无接口、级别 26（构建不会出现）" },
    { 0u, 0u,  RKG_FEATURE_VIA_NONE,  "无接口、级别 0" },
  };
  static const struct {
    uint32_t    Via;
    uint32_t    What;
  } Paths[] = {
    { RKG_FEATURE_VIA_IFACE, 1u },
    { RKG_FEATURE_VIA_QFS,   1u },
    { RKG_FEATURE_VIA_IFE,   1u },
  };
  static const struct {
    uint32_t    Enabled;
    uint32_t    CallOk;
    const char *What;
  } Answers[] = {
    { 1u, 1u, "系统允许" },
    { 0u, 1u, "系统不允许" },
    { 1u, 0u, "调用失败（Enabled 仍回 1，必须不采用）" },
  };
  RKG_FEATURE_PROBE P;
  uint32_t            I;
  uint32_t            J;

  Section("KMD-LC-UPG feature probe");

  // 选路：有接口优先；没有接口时 29～32 用 qfs、27 用 ife；28 与 33 及以上不查询
  for (I = 0; I < (uint32_t)(sizeof(Routes) / sizeof(Routes[0])); I++) {
    Check(RkgFeatureRoute(Routes[I].Iface, Routes[I].Level) == Routes[I].Via, "%s -> 路 %s", Routes[I].What,
          RkgFeatureViaName(Routes[I].Via));
  }

  // 三条路 × 三种答复：调用失败时四项全 0、OsEnabled = 0
  for (I = 0; I < (uint32_t)(sizeof(Paths) / sizeof(Paths[0])); I++) {
    for (J = 0; J < (uint32_t)(sizeof(Answers) / sizeof(Answers[0])); J++) {
      RKG_FEATURE_ANSWER A;
      uint32_t           Os = (Answers[J].CallOk != 0u && Answers[J].Enabled != 0u) ? 1u : 0u;
      uint32_t           Known;
      uint32_t           Driver;
      uint32_t           Version;

      memset(&A, 0, sizeof(A));
      A.Enabled = Answers[J].Enabled;
      A.Known = 1u;
      A.Driver = 1u;
      A.Config = Answers[J].Enabled;
      A.Version = 1u;
      memset(&P, 0xA5, sizeof(P));
      Check(RkgFeatureProbe(Paths[I].Via, 1u, Answers[J].CallOk, &A, &P) == Paths[I].Via,
            "%s + %s -> 路仍为 %s", RkgFeatureViaName(Paths[I].Via), Answers[J].What, RkgFeatureViaName(P.Via));
      if (Paths[I].Via == RKG_FEATURE_VIA_IFACE) {
        Known = (Answers[J].CallOk != 0u) ? 1u : 0u;
        Driver = (Answers[J].CallOk != 0u) ? 1u : 0u;
        Version = (Answers[J].CallOk != 0u) ? 1u : 0u;
      } else {
        Known = (Answers[J].CallOk != 0u) ? 1u : 0u;
        Driver = (Answers[J].CallOk != 0u) ? 1u : 0u;
        Version = (Answers[J].CallOk != 0u) ? ((Paths[I].Via == RKG_FEATURE_VIA_QFS) ? 1u : 0u) : 0u;
      }
      Check(P.OsEnabled == Os && P.CallOk == ((Answers[J].CallOk != 0u) ? 1u : 0u) && P.Known == Known &&
            P.Driver == Driver && P.Config == Os && P.Version == Version,
            "%s + %s -> os %u call ok %u known %u drv %u cfg %u ver %u", RkgFeatureViaName(Paths[I].Via),
            Answers[J].What, P.OsEnabled, P.CallOk, P.Known, P.Driver, P.Config, P.Version);
    }
  }

  // ife 一路没有支持级别：Driver 取本驱动表的值；表里不报支持时 drv 为 0
  memset(&P, 0, sizeof(P));
  (void)RkgFeatureProbe(RKG_FEATURE_VIA_IFE, 0u, 1u, NULL, &P);
  Check(P.OsEnabled == 0u && P.Known == 1u && P.Driver == 0u && P.Config == 0u && P.Version == 0u,
        "ife + 答复为空 + 本驱动不报支持 -> os 0 known 1 drv 0 cfg 0 ver 0");

  // 真实输入：板上 2.7 包问 HWSCH，回调成功、系统答 os allows 0
  {
    RKG_FEATURE_ANSWER Board;
    RKG_FEATURE_PROBE  Out;

    memset(&Board, 0, sizeof(Board));
    Board.Enabled = 0u;
    memset(&Out, 0xA5, sizeof(Out));
    Check(RkgFeatureProbe(RKG_FEATURE_VIA_IFE, 1u, 1u, &Board, &Out) == RKG_FEATURE_VIA_IFE && Out.OsEnabled == 0u &&
          Out.CallOk == 1u && Out.Known == 1u && Out.Driver == 1u && Out.Config == 0u && Out.Version == 0u,
          "板上 HWSCH 的 ife 答复（os allows 0）-> os 0 call ok 1 known 1 drv 1 cfg 0 ver 0");
  }

  // 真实输入：板上系统先要 2 版 56 字节、再要 1 版 48 字节；驱动只交 1 版
  Check(RKG_FEATURE_INTERFACE_VERSION_1 == 1u && RKG_FEATURE_INTERFACE_SIZE_V1 == 48u &&
        RKG_FEATURE_INTERFACE_SIZE_V2 == 56u,
        "板上请求 2 版 56 字节、1 版 48 字节：常量按这两个值固定");

  // 空出参、未知的路、路名
  Check(RkgFeatureProbe(RKG_FEATURE_VIA_QFS, 1u, 1u, NULL, NULL) == RKG_FEATURE_VIA_QFS,
        "出参为空时只回选中的路");
  Check(RkgFeatureProbe(99u, 1u, 1u, NULL, &P) == RKG_FEATURE_VIA_NONE && P.Via == 99u,
        "不认识的路 -> 回 NONE，出参的 Via 保留原值");
  Check(strcmp(RkgFeatureViaName(RKG_FEATURE_VIA_IFACE), "iface") == 0 &&
        strcmp(RkgFeatureViaName(RKG_FEATURE_VIA_QFS), "qfs") == 0 &&
        strcmp(RkgFeatureViaName(RKG_FEATURE_VIA_IFE), "ife") == 0 &&
        strcmp(RkgFeatureViaName(RKG_FEATURE_VIA_NONE), "?") == 0,
        "路名 iface / qfs / ife，NONE 回 \"?\"");

  // DXGK_FEATURE_SUPPORT_* 的四个取值（0 永远关、1 实验、2 稳定、3 永远开）经退回链各一格。本驱动的 qfs 一路固定
  // 按 2（稳定）询问，drv 与 ver 都报 1，与调用方传的支持级别无关；ife 一路没有支持级别，drv 取调用方给的表值、
  // ver 报 0。系统答复为允许，四格的 os 都为 1。
  {
    static const uint32_t States[] = { 0u, 1u, 2u, 3u };    // ALWAYS_OFF / EXPERIMENTAL / STABLE / ALWAYS_ON
    static const struct {
      uint32_t    Via;
      uint32_t    Driver;
      uint32_t    Version;
    } Paths2[] = {
      { RKG_FEATURE_VIA_QFS, 1u, 1u },
      { RKG_FEATURE_VIA_IFE, 1u, 0u },
    };
    RKG_FEATURE_ANSWER Allow;
    uint32_t           S;
    uint32_t           K;

    memset(&Allow, 0, sizeof(Allow));
    Allow.Enabled = 1u;
    for (S = 0u; S < (uint32_t)(sizeof(States) / sizeof(States[0])); S++) {
      for (K = 0u; K < (uint32_t)(sizeof(Paths2) / sizeof(Paths2[0])); K++) {
        RKG_FEATURE_PROBE Out;

        memset(&Out, 0xA5, sizeof(Out));
        (void)RkgFeatureProbe(Paths2[K].Via, States[S], 1u, &Allow, &Out);
        Check(Out.OsEnabled == 1u && Out.CallOk == 1u && Out.Known == 1u &&
              Out.Driver == ((Paths2[K].Via == RKG_FEATURE_VIA_QFS) ? 1u : ((States[S] != 0u) ? 1u : 0u)) &&
              Out.Version == Paths2[K].Version,
              "支持级别 %u + %s -> os 1 drv %u ver %u", States[S], RkgFeatureViaName(Paths2[K].Via), Out.Driver,
              Out.Version);
      }
    }
  }
}

// =====================================================================================================================
// INS-PKG-FW fwpath：固件随驱动库目录。固件与 rk3588gpu.sys 一起装进驱动库，目录名由系统按包内容起，INF 写不出绝对
//   路径；Parameters\FirmwarePath 没有覆盖（没有这个值，或还留着旧缺省路径）时，驱动按服务键 ImagePath
//   所在目录找固件。被测的两条纯函数在 fwpath.h，fw.c 与这里编同一份：RkgFwPathSibling 推目录并拼文件名，
//   RkgFwPathSame 比较 FirmwarePath 与旧缺省路径。
//   输入按板上原文：服务键 ImagePath 是驱动库里 rk3588gpu.sys 的全路径，本次包装出的目录是
//   rk3588gpu.inf_arm64_5ec66abe7ad28d14；
//   旧缺省路径取旧版 INF 写的原值。
// =====================================================================================================================
// H34 fwreload：D0 的固件装载从主机侧镜像副本重装。副本在 StartDevice 读文件时取得，装载只借用它，失败时只收回 GPU 侧
//   （段已收回、Loaded = 0、副本仍在），所以一次装载失败之后下一次 D0 照常可以重装。开发板上没有 D0 装载失败的记录，
//   副本长度用设想值 300544 字节（判定只看是否为 0）。
void
TestFwReload (void)
{
  Section("H34 fwreload");
  Check(CsfFwReloadCheck(1u, 300544u, 0u) == CSF_FW_RELOAD_OK, "副本在、段已收回：可以重装");
  // 第一次 D0 装载失败：装载借用副本、只收回 GPU 侧 → 状态仍是"副本在、Loaded = 0"
  Check(CsfFwReloadCheck(1u, 300544u, 0u) == CSF_FW_RELOAD_OK, "装载失败一次之后（副本保留、段已收回）：下一次 D0 仍可重装");
  Check(CsfFwReloadCheck(0u, 0u, 0u) == CSF_FW_RELOAD_NO_IMAGE, "没有副本（设备已释放或 StartDevice 没读到文件）：拒绝");
  Check(CsfFwReloadCheck(1u, 0u, 0u) == CSF_FW_RELOAD_EMPTY, "副本长度 0：拒绝");
  Check(CsfFwReloadCheck(1u, 300544u, 1u) == CSF_FW_RELOAD_LOADED, "段仍装着：要先拆除收回 GPU 侧");
  Check(CsfFwReloadCheck(0u, 300544u, 1u) == CSF_FW_RELOAD_NO_IMAGE, "没有副本优先于其它原因");
  Check(strcmp(CsfFwReloadCheckName(CSF_FW_RELOAD_OK), "ok") == 0 &&
        strcmp(CsfFwReloadCheckName(CSF_FW_RELOAD_LOADED), "sections still loaded") == 0 && strcmp(CsfFwReloadCheckName(9u), "?") == 0,
        "原因名：0 ok、3 sections still loaded、表外 ?");
}

#define FWPATH_CHARS(s)  ((uint32_t)(sizeof(s) / sizeof((s)[0]) - 1u))

void
TestFwPath (void)
{
  // 板上原文：ImagePath 指向驱动库里的 rk3588gpu.sys
  static const wchar_t Image[] =
    L"\\SystemRoot\\System32\\DriverStore\\FileRepository\\rk3588gpu.inf_arm64_5ec66abe7ad28d14\\rk3588gpu.sys";
  // 期望值：同一个目录里的固件
  static const wchar_t Store[] =
    L"\\SystemRoot\\System32\\DriverStore\\FileRepository\\rk3588gpu.inf_arm64_5ec66abe7ad28d14\\mali_csffw.bin";
  // 旧版两个 INF 写进 Parameters\FirmwarePath 的缺省值（= device.c 的 GPU_FW_DEFAULT_PATH）
  static const wchar_t Legacy[] = L"\\SystemRoot\\System32\\drivers\\rk3588gpu\\mali_csffw.bin";
  static const wchar_t LegacyUpper[] = L"\\SYSTEMROOT\\System32\\drivers\\RK3588GPU\\mali_csffw.bin";
  static const wchar_t LegacySlash[] = L"/SystemRoot/System32/drivers/rk3588gpu/mali_csffw.bin";
  static const wchar_t Override[] = L"\\SystemRoot\\System32\\drivers\\rk3588gpu-fw-test\\mali_csffw.bin";
  static const wchar_t Name[] = L"mali_csffw.bin";
  static const wchar_t Bare[] = L"rk3588gpu.sys";
  uint16_t Buf[300];
  uint32_t N;

  Section("INS-PKG-FW fwpath");

  // 1. 板上原文：由 ImagePath 推目录，拼上固件文件名
  N = RkgFwPathSibling((const uint16_t *)Image, FWPATH_CHARS(Image), (const uint16_t *)Name, FWPATH_CHARS(Name),
                       Buf, (uint32_t)(sizeof(Buf) / sizeof(Buf[0])));
  Check(N == FWPATH_CHARS(Store) && memcmp(Buf, Store, N * sizeof(uint16_t)) == 0,
        "板上 ImagePath(…inf_arm64_5ec66abe7ad28d14\\rk3588gpu.sys) -> 同目录的 mali_csffw.bin");
  Check(RkgFwPathSame(Buf, N, (const uint16_t *)Store, FWPATH_CHARS(Store)) == 1, "推出来的路径与期望值逐字相同");
  Check(RkgFwPathSame(Buf, N, (const uint16_t *)Legacy, FWPATH_CHARS(Legacy)) == 0,
        "推出来的路径不是旧的 System32\\drivers\\rk3588gpu：先找驱动库，退回旧路径是另一条");

  // 2. 拼不出的三种输入
  Check(RkgFwPathSibling((const uint16_t *)Bare, FWPATH_CHARS(Bare), (const uint16_t *)Name, FWPATH_CHARS(Name), Buf,
                        (uint32_t)(sizeof(Buf) / sizeof(Buf[0]))) == 0,
        "ImagePath 只有文件名、没有分隔符 -> 0（调用者按拼不出处理，退回旧路径）");
  Check(RkgFwPathSibling((const uint16_t *)Image, 0u, (const uint16_t *)Name, FWPATH_CHARS(Name), Buf,
                        (uint32_t)(sizeof(Buf) / sizeof(Buf[0]))) == 0, "ImagePath 是空串 -> 0");
  Check(RkgFwPathSibling(NULL, 0u, (const uint16_t *)Name, FWPATH_CHARS(Name), Buf,
                        (uint32_t)(sizeof(Buf) / sizeof(Buf[0]))) == 0, "ImagePath 是空指针 -> 0");

  // 3. 超长：装得下与差一个字符
  Check(RkgFwPathSibling((const uint16_t *)Image, FWPATH_CHARS(Image), (const uint16_t *)Name, FWPATH_CHARS(Name),
                        Buf, FWPATH_CHARS(Store)) == FWPATH_CHARS(Store), "缓冲区正好 99 个字符 -> 写出整条路径");
  Check(RkgFwPathSibling((const uint16_t *)Image, FWPATH_CHARS(Image), (const uint16_t *)Name, FWPATH_CHARS(Name),
                        Buf, FWPATH_CHARS(Store) - 1u) == 0, "缓冲区少一个字符 -> 0（不截断）");

  // 4. FirmwarePath 是不是"没有覆盖"：等于旧缺省值（不分大小写、'/' 当 '\\'）算没有覆盖，别的值算覆盖
  Check(RkgFwPathSame((const uint16_t *)Legacy, FWPATH_CHARS(Legacy), (const uint16_t *)Legacy, FWPATH_CHARS(Legacy)) == 1,
        "FirmwarePath 等于旧缺省值 -> 没有覆盖（先找驱动库目录）");
  Check(RkgFwPathSame((const uint16_t *)LegacyUpper, FWPATH_CHARS(LegacyUpper), (const uint16_t *)Legacy,
                     FWPATH_CHARS(Legacy)) == 1, "旧缺省值写成大写 -> 仍算没有覆盖");
  Check(RkgFwPathSame((const uint16_t *)LegacySlash, FWPATH_CHARS(LegacySlash), (const uint16_t *)Legacy,
                     FWPATH_CHARS(Legacy)) == 1, "旧缺省值写成 '/' 分隔 -> 仍算没有覆盖");
  Check(RkgFwPathSame((const uint16_t *)Override, FWPATH_CHARS(Override), (const uint16_t *)Legacy,
                     FWPATH_CHARS(Legacy)) == 0, "FirmwarePath 是别的值 -> 按覆盖用，不找驱动库目录");
  Check(RkgFwPathSame((const uint16_t *)Store, FWPATH_CHARS(Store), (const uint16_t *)Legacy, FWPATH_CHARS(Legacy)) == 0,
        "FirmwarePath 指到驱动库里的固件 -> 仍按覆盖用（覆盖语义不变）");
  Check(RkgFwPathSame((const uint16_t *)Legacy, FWPATH_CHARS(Legacy) - 1u, (const uint16_t *)Legacy,
                     FWPATH_CHARS(Legacy)) == 0, "长度不同 -> 0");
  Check(RkgFwPathSame((const uint16_t *)Legacy, 0u, (const uint16_t *)Legacy, FWPATH_CHARS(Legacy)) == 0, "空值 -> 0");
}

// =====================================================================================================================
// DSP-PROT-OPM qiname：QueryInterface 的接口名表（header-only qiname.h，ddi.c 用同一份）。
//   真实输入：板上一次添加设备的 22 条接口查询，GUID 文本按日志原文逐条抄。
//   判据：17 条有名（WDDM feature 一个 GUID 问两次）、5 条 unknown；OPM 四个归 OPM 类；名表内 GUID 互不相同。
// =====================================================================================================================

// 日志文本 → GUID：四段十六进制（%8x-%4x-%4x-八个字节），与 qiname.h 不相关，只服务本组用例
static int
QiParse (const char *Text, GUID *G)
{
  unsigned D1, D2, D3, B[8];
  int      I;

  if (sscanf(Text, "%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x",
             &D1, &D2, &D3, &B[0], &B[1], &B[2], &B[3], &B[4], &B[5], &B[6], &B[7]) != 11) {
    return 0;
  }
  G->Data1 = D1;
  G->Data2 = (unsigned short)D2;
  G->Data3 = (unsigned short)D3;
  for (I = 0; I < 8; I++) {
    G->Data4[I] = (unsigned char)B[I];
  }
  return 1;
}

void
TestQiname (void)
{
  static const GUID ThermalCooling = { 0xECBE47A8u, 0xC498u, 0x4BB9u,
                                      { 0xBD, 0x70, 0xE8, 0x67, 0xE0, 0x94, 0x0D, 0x22 } };
  // 板上日志原文的 22 条查询，按出现顺序（行号见本组头注）；右列是日志里同一行的期望名字
  static const char *Rows[] = {
    "2564aa4f-dddb-4495-b497-6ad4a84163d7",   // I2C
    "086467fb-dddf-4c19-97d5-c41d767221c8",   // display mux v2
    "693a2cb1-8c8d-4ab6-9555-4b85ef2c7c6b",   // OPM v3
    "7f098726-2ebb-4ff3-a27f-1046b95dc517",   // OPM v2
    "e929eea4-b9f1-407b-aab9-ab08bb44fbf4",   // OPM v2 JTP
    "bf4672de-6b4e-4be4-a325-68a91ea49c09",   // OPM v1
    "af03f190-22af-48cb-94bb-b78e76a25107",   // Miracast display
    "94bb3993-c6c3-4da7-8949-a1138232e759",   // WDDM feature（问 version 2）
    "94bb3993-c6c3-4da7-8949-a1138232e759",   // WDDM feature（同一 GUID 再问 version 1）
    "7d1788d3-92db-4e8b-8e85-6cc56d87f1cc",   // 面板缓冲控制接口
    "14f9db8b-85e1-4aa5-8daf-ff4a7806d5e9",   // MIPI DSI
    "462bc153-40eb-484a-8168-9972e3cd5aef",   // GPU partition
    "197a4a6e-0391-4322-96ea-c2760f881d3a",   // brightness v3
    "148a3c98-0ecd-465a-b634-b05f195f7739",   // brightness v2
    "fde5bba4-b3f9-46fb-bdaa-0728ce3100b4",   // brightness
    "2d09818e-dfeb-4173-b5e9-aefd66b202f3",   // DisplayPort
    "962639f3-e9dc-42ab-94eb-06516deca126",   // display diagnostics
    "b8e992ec-a797-4dc4-8846-84d041707446",   // WDK 头里没有
    "70211b0e-0afb-47db-afc1-410bf842497a",   // WDK 头里没有
    "1efee0b2-d278-4ae4-bddc-1b34dd648043",   // WDK 头里没有
    "b38290e5-3cd0-4f9d-9937-f5fe2b44d47a",   // WDK 头里没有
    "2aeb0243-6a6e-486b-82fc-d815f6b97006",   // WDK 头里没有
  };
  static const char *WantName[] = {
    "I2C", "display mux v2", "OPM v3", "OPM v2", "OPM v2 JTP", "OPM v1", "Miracast display",
    "WDDM feature", "WDDM feature", "panel buffer control", "MIPI DSI", "GPU partition", "brightness v3",
    "brightness v2", "brightness", "DisplayPort", "display diagnostics",
    NULL, NULL, NULL, NULL, NULL,
  };
  const unsigned N = (unsigned)(sizeof(Rows) / sizeof(Rows[0]));
  unsigned       I, J;
  unsigned       Named = 0, Unknown = 0;
  GUID           G;
  const RKG_QI_DESC *D = NULL;

  Section("DSP-PROT-OPM qiname");

  // 1. 板上 22 条逐条解析并查表：17 条有名、名字对上，5 条 unknown
  for (I = 0; I < N; I++) {
    Check(QiParse(Rows[I], &G) == 1, "板上文本 %s 能解析成 GUID", Rows[I]);
    D = RkgQiLookup(&G);
    if (WantName[I] != NULL) {
      // 显示诊断接口交出时不写原因：这一行的 Why 为空，I 行末尾没有原因；其余有名接口的原因不为空。
      const int NoReason = (strcmp(WantName[I], "display diagnostics") == 0);

      Named++;
      Check(D != NULL && strcmp(D->Name, WantName[I]) == 0 && ((D->Why == NULL) == NoReason),
            "板上 %s -> %s（原因 %s）", Rows[I], (D != NULL) ? D->Name : "unknown",
            (D != NULL && D->Why != NULL) ? D->Why : "none");
    } else {
      Unknown++;
      Check(D == NULL, "板上 %s 不在名表里（unknown）", Rows[I]);
    }
  }
  Check(Named == 17u && Unknown == 5u, "22 条里 17 条有名（WDDM feature 问两次）、5 条 unknown");

  // 2. OPM 四个归 OPM 类、GPU 分区归分区类、其余归其它类；原因按类
  for (I = 2; I <= 5; I++) {  // Rows 下标 2～5：OPM v3、v2、v2 JTP、v1
    Check(QiParse(Rows[I], &G) == 1 && (D = RkgQiLookup(&G)) != NULL && D->Kind == RKG_QI_KIND_OPM,
          "板上 %s（%s）归 OPM 类", Rows[I], WantName[I]);
  }
  Check(QiParse("693a2cb1-8c8d-4ab6-9555-4b85ef2c7c6b", &G) == 1 && (D = RkgQiLookup(&G)) != NULL &&
        D->Kind == RKG_QI_KIND_OPM && strcmp(D->Why, "no OPM certificate (needs a vendor OPM license)") == 0 &&
        strcmp(D->Name, "OPM v3") == 0,
        "OPM v3 归 OPM 类，原因 no OPM certificate");
  Check(QiParse("462bc153-40eb-484a-8168-9972e3cd5aef", &G) == 1 && (D = RkgQiLookup(&G)) != NULL &&
        D->Kind == RKG_QI_KIND_PARTITION && strcmp(D->Why, "not implemented") == 0 &&
        strcmp(D->Name, "GPU partition") == 0,
        "GPU partition 归分区类，原因 not implemented");
  Check(QiParse("2564aa4f-dddb-4495-b497-6ad4a84163d7", &G) == 1 && (D = RkgQiLookup(&G)) != NULL &&
        D->Kind == RKG_QI_KIND_OTHER && strcmp(D->Why, "provided") == 0 && strcmp(D->Name, "I2C") == 0,
        "I2C 归其它类，原因 provided");
  Check(QiParse("15cca904-0671-4876-9413-e302d87d887a", &G) == 1 && (D = RkgQiLookup(&G)) != NULL &&
        D->Kind == RKG_QI_KIND_OTHER && strcmp(D->Why, RKG_QI_WHY_I2CV2) == 0 && strcmp(D->Name, "I2C v2") == 0,
        "I2C 第 2 版（GUID_DEVINTERFACE_I2C_VERSION_2）归其它类，原因是不提供合并收发、系统退回第 1 版");

  // 3. display mux 第 1 版（板上只问到 v2；GUID 取 WDK dispmprt.h 的 GUID_WDDM_INTERFACE_DISPLAYMUX）也能查到
  Check(QiParse("086467fb-dddf-4c19-97d5-c41d767221c7", &G) == 1 && (D = RkgQiLookup(&G)) != NULL &&
        strcmp(D->Name, "display mux") == 0,
        "display mux 第 1 版（末字节 c7）也能查到");
  // dispmprt.h 里另外五个接口：都在表内，原因 not provided
  {
    static const char *const Extra[][2] = {
      { "4f4e3abc-ee6b-4098-b31a-b919b0cae55f", "display core" },
      { "d3a8ec81-bdef-43d6-9471-223814605e38", "wait-wake" },
      { "d7172248-f296-4c50-a6f5-d25d8073063a", "SR-IOV" },
      { "1387f270-121a-4a4a-b25e-3b1589976c61", "mitigable device" },
      { "7b73a997-48e8-4cab-9fab-e0774b44f599", "FlexIOV device" },
    };
    for (I = 0; I < (unsigned)(sizeof(Extra) / sizeof(Extra[0])); I++) {
      Check(QiParse(Extra[I][0], &G) == 1 && (D = RkgQiLookup(&G)) != NULL && strcmp(D->Name, Extra[I][1]) == 0 &&
            strcmp(D->Why, "not provided") == 0,
            "%s -> %s / not provided", Extra[I][0], Extra[I][1]);
    }
  }

  // 4. 表外：OPM v1 末字节改一位、全 0 都回 unknown
  Check(QiParse("bf4672de-6b4e-4be4-a325-68a91ea49c08", &G) == 1 && RkgQiLookup(&G) == NULL,
        "OPM v1 末字节 09 改 08 -> unknown（不认半个 GUID）");
  Check(QiParse("00000000-0000-0000-0000-000000000000", &G) == 1 && RkgQiLookup(&G) == NULL,
        "全 0 GUID -> unknown");

  // 5. OPM 第 1 版的识别：能力汇总行只跟着它走
  Check(QiParse("bf4672de-6b4e-4be4-a325-68a91ea49c09", &G) == 1 && RkgQiIsOpmV1(&G) == 1, "OPM v1 文本识别为第 1 版");
  Check(QiParse("7f098726-2ebb-4ff3-a27f-1046b95dc517", &G) == 1 && RkgQiIsOpmV1(&G) == 0,
        "OPM v2 不是第 1 版（汇总行只跟 v1）");
  Check(RkgQiIsOpmV1(NULL) == 0, "空指针 -> 不是第 1 版");

  // 开发板实测的散热接口查询：版本 1、大小 56，GUID 文本按日志原文输入。
  Check(QiParse("ecbe47a8-c498-4bb9-bd70-e867e0940d22", &G) == 1 && (D = RkgQiLookup(&G)) != NULL &&
        strcmp(D->Name, "thermal cooling") == 0 && strcmp(D->Why, RKG_QI_WHY_PROVIDED) == 0 &&
        D->Kind == RKG_QI_KIND_OTHER, "board thermal cooling GUID: name, provided reason and other kind");
  Check(D != NULL && RkgQiGuidEq(&ThermalCooling, &D->Guid), "thermal cooling local GUID equals the table field by field");
  Check(sizeof(RkgQiTable) / sizeof(RkgQiTable[0]) == 24u, "interface table has 24 GUIDs");

  // 6. 表内 24 个 GUID 互不相同（日志靠名字与原因区分接口，表先要不重）
  for (I = 0; I < (unsigned)(sizeof(RkgQiTable) / sizeof(RkgQiTable[0])); I++) {
    for (J = I + 1; J < (unsigned)(sizeof(RkgQiTable) / sizeof(RkgQiTable[0])); J++) {
      Check(RkgQiGuidEq(&RkgQiTable[I].Guid, &RkgQiTable[J].Guid) == 0, "名表第 %u、%u 行的 GUID 不同", I, J);
    }
  }
}

// =====================================================================================================================
// VRT-KPV-CAPS gpu-pv：半虚拟化开关 GpuPv 的归一、进程标志的分类、进程名的截断，以及三处观测日志"该不该记"的判定。
//   开关按没有这个值、0、1、0xFFFFFFFF 四组输入（另加 2 与高位非零各一组）；进程标志按 0、只有 VirtualMachineProcess、
//   只有 VirtualMachineWorkerProcess、两个都有四组；进程名按 NULL、长度 0、超过 64 个字符三组。
//   系统送进来的值按 SDK 头的位布局算出再喂（PV_CPFLAGS / PV_QAIFLAGS / PV_SUBMITFLAGS 三个镜像），不是随手取的数：
//   DXGK_CREATEPROCESSFLAGS 的两位在 bit2 与 bit3 [SDK: shared/d3dkmddi.h]，
//   DXGK_QUERYADAPTERINFOFLAGS 在 bit0 与 bit1 [SDK: shared/d3dkmddi.h]，
//   DXGK_SUBMITCOMMANDFLAGS 的 VirtualMachineData 在 bit8 [SDK: shared/d3dkmddi.h]。
//   本模块还没有板上取值：GpuPv 是新增的开关，第一次上板按 docs/virtualization/kmd-pv/caps/testing.md 记。
// =====================================================================================================================

// 三个标志结构的位布局镜像（只有这里用到的位；联合体取名以避开 C4201）
typedef struct _PV_CPFLAGS {
  union {
    struct {
      uint32_t SystemProcess               : 1;
      uint32_t GdiProcess                  : 1;
      uint32_t VirtualMachineProcess       : 1;
      uint32_t VirtualMachineWorkerProcess : 1;
      uint32_t SessionIsolatedContainer    : 1;
      uint32_t Reserved                    : 27;
    } B;
    uint32_t Value;
  } U;
} PV_CPFLAGS;

typedef struct _PV_QAIFLAGS {
  union {
    struct {
      uint32_t VirtualMachineData   : 1;
      uint32_t SecureVirtualMachine : 1;
      uint32_t Reserved             : 30;
    } B;
    uint32_t Value;
  } U;
} PV_QAIFLAGS;

typedef struct _PV_SUBMITFLAGS {
  union {
    struct {
      uint32_t Paging             : 1;
      uint32_t Present            : 1;
      uint32_t RedirectedPresent  : 1;
      uint32_t NullRendering      : 1;
      uint32_t Flip               : 1;
      uint32_t FlipWithNoWait     : 1;
      uint32_t ContextSwitch      : 1;
      uint32_t Resubmission       : 1;
      uint32_t VirtualMachineData : 1;
      uint32_t Reserved           : 23;
    } B;
    uint32_t Value;
  } U;
} PV_SUBMITFLAGS;

// 位图的本地模拟：按驱动里 InterlockedOr 的用法——先取旧值、再置位，把旧值交给 RkgPvFirstLog。
static int32_t
PvSeenTake (int32_t *Mask, uint32_t Slot)
{
  int32_t Old = Mask[RkgPvSeenWord(Slot)];

  Mask[RkgPvSeenWord(Slot)] |= (int32_t)RkgPvSeenBit(Slot);
  return Old;
}

// 把 ASCII 进程名转成系统给的 WCHAR 缓冲区（含结尾 NUL）。
static void
PvNameFromAscii (const char *Text, uint16_t *Name, size_t Cap)
{
  size_t I;

  for (I = 0; Text[I] != '\0' && I + 1u < Cap; I++) {
    Name[I] = (uint16_t)(unsigned char)Text[I];
  }
  Name[I] = 0u;
}

// 模拟 GpuLog 打 "name %wZ … timeouts %lu" 的后半段：按 NameChars 个字符拷名字（UNICODE_STRING.Length 算几个
// 字符就拷几个），再接右括号与超时计数；返回 strlen 量出的行尾位置。名字的 Length 含结尾 NUL 时，NUL 被拷进
// 日志行，strlen 在那里停，后缀留在缓冲区后面却不算这一行——正是板上进程名行断掉的原因。
static size_t
PvNameTailLine (const uint16_t *Name, uint32_t NameChars, uint32_t Timeouts, char *Line, size_t LineSize)
{
  size_t   N = 0;
  uint32_t I;

  for (I = 0; I < NameChars && N + 1u < LineSize; I++) {
    Line[N++] = (Name[I] < 0x80) ? (char)Name[I] : '?';
  }
  if (N == 0u || Line[N - 1u] != '\0') {
    Line[N] = '\0';
  }
  if (N + 1u < LineSize) {
    int M = snprintf(Line + N, LineSize - N, ") timeouts %u", Timeouts);

    if (M > 0) {
      N += (size_t)M;
    }
  }
  return strlen(Line);
}

void
TestGpuPv (void)
{
  static const struct {
    uint32_t    QueryOk;
    uint32_t    Value;
    uint32_t    Want;
    const char *What;
  } Switches[] = {
    { 0u, 0u,          RKG_PV_ON,  "没有 Parameters\\GpuPv（缺省开）" },
    { 0u, 0xFFFFFFFFu, RKG_PV_ON,  "查询失败（缺省开，旧值 0xFFFFFFFF 不用）" },
    { 1u, 0u,          RKG_PV_OFF, "写 0（显式关）" },
    { 1u, 1u,          RKG_PV_ON,  "写 1" },
    { 1u, 2u,          RKG_PV_ON,  "写 2（非 0 即开）" },
    { 1u, 0x80000000u, RKG_PV_ON,  "写 0x80000000" },
    { 1u, 0xFFFFFFFFu, RKG_PV_ON,  "写 0xFFFFFFFF" },
  };
  PV_CPFLAGS          F;
  PV_QAIFLAGS         Q;
  PV_SUBMITFLAGS      S;
  int32_t             Seen[RKG_PV_SEEN_WORDS(RKG_PV_QAI_COUNT)];
  int32_t             ProcSeen;
  int                 I;
  uint32_t            J;
  uint32_t            Stored;
  size_t              LineChars;
  uint16_t            NameBuf[RKG_PV_NAME_CHARS + 32];
  char                Line[256];

  Section("VRT-KPV-CAPS gpu-pv");

  // 两档常量与日志、注册表写法一致：0 = 关，1 = 开
  Check(RKG_PV_OFF == 0u && RKG_PV_ON == 1u, "两档取值 0 / 1");

  // 开关：没有这个值、类型不对（查询不成功）按缺省开；查询成功时 0 关、非 0 开
  for (I = 0; I < (int)(sizeof(Switches) / sizeof(Switches[0])); I++) {
    Check(RkgPvParseSwitch(Switches[I].QueryOk, Switches[I].Value) == Switches[I].Want,
          "%s -> %u", Switches[I].What, Switches[I].Want);
  }

  // 进程标志：按 SDK 头的位布局造值（bit2 = VirtualMachineProcess，bit3 = VirtualMachineWorkerProcess）
  memset(&F, 0, sizeof(F));
  Check(F.U.Value == 0u && RkgPvProcessClass(F.U.B.VirtualMachineProcess, F.U.B.VirtualMachineWorkerProcess) == 0u,
        "标志全 0（普通进程）-> 分类 0");
  memset(&F, 0, sizeof(F));
  F.U.B.VirtualMachineProcess = 1;
  Check(F.U.Value == 0x4u && RkgPvProcessClass(F.U.B.VirtualMachineProcess, F.U.B.VirtualMachineWorkerProcess) == 1u,
        "只有 VirtualMachineProcess（Value 0x4）-> 分类 1");
  memset(&F, 0, sizeof(F));
  F.U.B.VirtualMachineWorkerProcess = 1;
  Check(F.U.Value == 0x8u && RkgPvProcessClass(F.U.B.VirtualMachineProcess, F.U.B.VirtualMachineWorkerProcess) == 2u,
        "只有 VirtualMachineWorkerProcess（Value 0x8）-> 分类 2");
  memset(&F, 0, sizeof(F));
  F.U.B.VirtualMachineProcess = 1;
  F.U.B.VirtualMachineWorkerProcess = 1;
  Check(F.U.Value == 0xCu && RkgPvProcessClass(F.U.B.VirtualMachineProcess, F.U.B.VirtualMachineWorkerProcess) == 3u,
        "两个都有（Value 0xC）-> 分类 3");
  // 系统另带 SystemProcess / GdiProcess 时只改变 Value，分类不变
  memset(&F, 0, sizeof(F));
  F.U.B.SystemProcess = 1;
  Check(F.U.Value == 0x1u && RkgPvProcessClass(F.U.B.VirtualMachineProcess, F.U.B.VirtualMachineWorkerProcess) == 0u,
        "SystemProcess（Value 0x1）不是虚拟机进程 -> 分类 0");
  // 位域取值只有 0/1；传入非 0 的非 1 值也按"有这一位"算
  Check(RkgPvProcessClass(2u, 0u) == 1u && RkgPvProcessClass(0u, 0xFFu) == 2u, "位字段传非 1 的非零值 -> 同一位照算");

  // 进程名：pProcessName 为 NULL、长度为 0、超过 64 个字符
  Check(RkgPvNameChars(0u, 12u) == 0u, "pProcessName 为 NULL -> 记 0 个字符");
  Check(RkgPvNameChars(1u, 0u) == 0u, "ProcessNameLength 0 -> 记 0 个字符");
  Check(RkgPvNameChars(1u, 5u) == 5u, "长度 5 -> 记 5 个字符");
  Check(RkgPvNameChars(1u, 64u) == 64u, "长度 64 -> 记 64 个字符");
  Check(RkgPvNameChars(1u, 80u) == RKG_PV_NAME_CHARS && RKG_PV_NAME_CHARS == 64u,
        "长度 80 -> 截到 64 个字符（RKG_PV_NAME_CHARS）");

  // 系统给的 ProcessNameLength 含结尾 NUL。板上建进程行在真实名字后断掉、静态串 "(none)" 的行后缀
  // 完整。取名的公共处按缓冲区末字符是不是
  // NUL 判断，兼容含 NUL 与不含 NUL 两种长度；再去掉后拼一行，右括号与 timeouts 计数必须留在同一行。
  Check(RkgPvNameCharsFrom(0u, 12u, NULL) == 0u && RkgPvNameCharsFrom(1u, 0u, NULL) == 0u,
        "没有名字（NULL 或长度 0）-> 记 0 个字符");
  PvNameFromAscii("\\Device\\HarddiskVolume3\\Windows\\System32\\csrss.exe", NameBuf,
                  sizeof(NameBuf) / sizeof(NameBuf[0]));
  Stored = RkgPvNameCharsFrom(1u, (uint32_t)strlen("\\Device\\HarddiskVolume3\\Windows\\System32\\csrss.exe") + 1u,
                              NameBuf);
  Check(Stored == 50u, "板上名字 50 个字符、Length 51（含 NUL）-> 记 50 个字符 [板上: klog.txt:157]");
  Check(PvNameTailLine(NameBuf, (uint32_t)strlen("\\Device\\HarddiskVolume3\\Windows\\System32\\csrss.exe") + 1u, 7u,
                       Line, sizeof(Line)) == 50u,
        "反证：Length 含 NUL 时日志量到名字末尾就停，后缀不在行里");
  LineChars = PvNameTailLine(NameBuf, Stored, 7u, Line, sizeof(Line));
  Check(LineChars == 50u + strlen(") timeouts 7") && strstr(Line, ") timeouts 7") != NULL,
        "去掉 NUL 后整行是名字加 \") timeouts 7\"，行里没有内嵌 NUL");
  PvNameFromAscii("\\Device\\HarddiskVolume3\\rktest\\kmtsmoke-arm64.exe", NameBuf,
                  sizeof(NameBuf) / sizeof(NameBuf[0]));
  Stored = RkgPvNameCharsFrom(1u, (uint32_t)strlen("\\Device\\HarddiskVolume3\\rktest\\kmtsmoke-arm64.exe") + 1u,
                              NameBuf);
  LineChars = PvNameTailLine(NameBuf, Stored, 1u, Line, sizeof(Line));
  Check(Stored == 49u && LineChars == 49u + strlen(") timeouts 1") && strstr(Line, ") timeouts 1") != NULL,
        "板上肇事进程 49 个字符、Length 50（含 NUL）-> 整行以 ) timeouts 1 结尾 [板上: 20261031-pkgo/18c-klog-hang-raw.txt:2]");
  // 很长的名字：80 个字符 + NUL，截到 64 后仍保留右括号与计数
  for (J = 0u; J < 80u; J++) {
    NameBuf[J] = (uint16_t)'x';
  }
  NameBuf[80] = 0u;
  Stored = RkgPvNameCharsFrom(1u, 81u, NameBuf);
  Check(Stored == RKG_PV_NAME_CHARS && RKG_PV_NAME_CHARS == 64u, "Length 81（80 个字符 + NUL）-> 截到 64 个字符");
  LineChars = PvNameTailLine(NameBuf, Stored, 12u, Line, sizeof(Line));
  Check(LineChars == RKG_PV_NAME_CHARS + strlen(") timeouts 12") && strstr(Line, ") timeouts 12") != NULL,
        "超过 64 个字符的名字截断后整行仍有右括号与 timeouts 12");
  // 边界：64 个字符 + NUL 仍记 64，不能把第 64 个真实字符误删；63 个字符 + NUL 记 63；不含 NUL 的 64 个字符也记 64
  for (J = 0u; J < 64u; J++) {
    NameBuf[J] = (uint16_t)'y';
  }
  NameBuf[64] = 0u;
  Check(RkgPvNameCharsFrom(1u, 65u, NameBuf) == 64u, "64 个字符 + NUL（Length 65）-> 记 64 个字符");
  Check(RkgPvNameCharsFrom(1u, 64u, NameBuf) == 64u, "不含 NUL 的 64 个字符（Length 64）-> 记 64 个字符");
  NameBuf[63] = 0u;
  Check(RkgPvNameCharsFrom(1u, 64u, NameBuf) == 63u, "63 个字符 + NUL（Length 64）-> 记 63 个字符");

  // 适配器查询：VirtualMachineData / SecureVirtualMachine 任一非 0 才算虚拟机发来的
  memset(&Q, 0, sizeof(Q));
  Check(Q.U.Value == 0u && RkgPvQueryIsVirtual(Q.U.B.VirtualMachineData, Q.U.B.SecureVirtualMachine) == 0,
        "查询标志全 0 -> 不记");
  memset(&Q, 0, sizeof(Q));
  Q.U.B.VirtualMachineData = 1;
  Check(Q.U.Value == 0x1u && RkgPvQueryIsVirtual(Q.U.B.VirtualMachineData, Q.U.B.SecureVirtualMachine) == 1,
        "VirtualMachineData（Value 0x1）-> 记");
  memset(&Q, 0, sizeof(Q));
  Q.U.B.SecureVirtualMachine = 1;
  Check(Q.U.Value == 0x2u && RkgPvQueryIsVirtual(Q.U.B.VirtualMachineData, Q.U.B.SecureVirtualMachine) == 1,
        "SecureVirtualMachine（Value 0x2）-> 记");
  memset(&Q, 0, sizeof(Q));
  Q.U.B.VirtualMachineData = 1;
  Q.U.B.SecureVirtualMachine = 1;
  Check(Q.U.Value == 0x3u && RkgPvQueryIsVirtual(Q.U.B.VirtualMachineData, Q.U.B.SecureVirtualMachine) == 1,
        "两位都有（Value 0x3）-> 记");

  // 提交：只有 VirtualMachineData（bit8）算虚拟机提交，分页包的 Paging 位不算
  memset(&S, 0, sizeof(S));
  S.U.B.Paging = 1;
  Check(S.U.Value == 0x1u && RkgPvSubmitFlagsVirtual(S.U.Value) == 0, "只有 Paging（Value 0x1）-> 不记");
  memset(&S, 0, sizeof(S));
  S.U.B.VirtualMachineData = 1;
  Check(S.U.Value == 0x100u && RkgPvSubmitFlagsVirtual(S.U.Value) == 1,
        "VirtualMachineData（Value 0x100）-> 记");
  memset(&S, 0, sizeof(S));
  S.U.B.Paging = 1;
  S.U.B.VirtualMachineData = 1;
  Check(S.U.Value == 0x101u && RkgPvSubmitFlagsVirtual(S.U.Value) == 1,
        "Paging + VirtualMachineData（Value 0x101）-> 记（分页包里也带来宾的包）");

  // 槽位：0..63 原样，类型号 >= 64 的共用"其他"槽；位图按 32 位一字摊开
  Check(RKG_PV_QAI_COUNT == 65u && RKG_PV_SEEN_WORDS(RKG_PV_QAI_COUNT) == 3u, "65 个槽、位图 3 个字");
  Check(RkgPvQaiSlot(0u) == 0u && RkgPvQaiSlot(5u) == 5u && RkgPvQaiSlot(63u) == 63u, "类型号 0、5、63 -> 同号槽");
  Check(RkgPvQaiSlot(64u) == RKG_PV_QAI_OTHER && RkgPvQaiSlot(200u) == RKG_PV_QAI_OTHER, "类型号 64、200 -> 其他槽");
  Check(RkgPvSeenWord(0u) == 0u && RkgPvSeenBit(0u) == 0x1u && RkgPvSeenWord(33u) == 1u && RkgPvSeenBit(33u) == 0x2u,
        "槽 0 在第 0 字第 0 位、槽 33 在第 1 字第 1 位");

  // 该不该记：同一槽第一次记、之后只计数
  memset(Seen, 0, sizeof(Seen));
  Check(RkgPvFirstLog(PvSeenTake(Seen, RkgPvQaiSlot(5u)), RkgPvQaiSlot(5u)) == 1, "槽 5 第一次 -> 记");
  Check(RkgPvFirstLog(PvSeenTake(Seen, RkgPvQaiSlot(5u)), RkgPvQaiSlot(5u)) == 0, "槽 5 第二次 -> 不记");
  Check(RkgPvFirstLog(PvSeenTake(Seen, RkgPvQaiSlot(5u)), RkgPvQaiSlot(5u)) == 0, "槽 5 第三次 -> 不记");
  Check(RkgPvFirstLog(PvSeenTake(Seen, RkgPvQaiSlot(6u)), RkgPvQaiSlot(6u)) == 1, "槽 6 第一次 -> 记（别的槽不受影响）");
  Check(RkgPvFirstLog(PvSeenTake(Seen, RkgPvQaiSlot(64u)), RkgPvQaiSlot(64u)) == 1, "类型号 64 第一次 -> 记");
  Check(RkgPvFirstLog(PvSeenTake(Seen, RkgPvQaiSlot(200u)), RkgPvQaiSlot(200u)) == 0,
        "类型号 200 与 64 共用其他槽 -> 不记");
  Check(RkgPvFirstLog(PvSeenTake(Seen, RkgPvQaiSlot(63u)), RkgPvQaiSlot(63u)) == 1, "槽 63 第一次 -> 记（第 3 个字）");

  // 进程标志分类也用同一套位图：3 类的第一次记，之后不记
  ProcSeen = 0;
  Check(RkgPvFirstLog(PvSeenTake(&ProcSeen, RkgPvProcessClass(1u, 0u)), RkgPvProcessClass(1u, 0u)) == 1,
        "分类 1 第一次 -> 记");
  Check(RkgPvFirstLog(PvSeenTake(&ProcSeen, RkgPvProcessClass(1u, 1u)), RkgPvProcessClass(1u, 1u)) == 1,
        "分类 3 第一次 -> 记");
  Check(RkgPvFirstLog(PvSeenTake(&ProcSeen, RkgPvProcessClass(1u, 0u)), RkgPvProcessClass(1u, 0u)) == 0,
        "分类 1 第二次 -> 不记");
  Check(ProcSeen == (int32_t)(0x2u | 0x8u), "分类位图 = 0xA（分类 1 与 3 各一位）");
}

// =====================================================================================================================
// VRT-KPV-PROC vm-process：建设备时的管理员位与建上下文时的按映像名优先级映射，对虚拟机进程怎么判。
//   四种组合各一组：是否虚拟机进程 × 令牌是否管理员。管理员只可能在"非虚拟机进程 + 令牌是管理员"时为真，另外
//   三种一律假。虚拟机进程的三种标志组合（VirtualMachineProcess、VirtualMachineWorkerProcess、两个都有）各走一遍。
//   输入按 SDK 头的位布局造（PV_CPFLAGS 的 VirtualMachineProcess 在 bit2、VirtualMachineWorkerProcess 在 bit3
//   [SDK: shared/d3dkmddi.h]）；令牌判定取 RkgCallerIsElevatedAdmin 的两种返回值（BOOLEAN 0 / 1）。
//   本模块还没有板上取值：来宾进程的调用在宿主 vmmem 上下文里执行，令牌判定拿到的是宿主的令牌，所以
//   "虚拟机进程 + 令牌是管理员"这一组是第一次上板要看的重点（docs/virtualization/kmd-pv/vm-process/README.md）。
// =====================================================================================================================

void
TestVmProcess (void)
{
  static const struct {
    uint32_t    VmProcess;
    uint32_t    VmWorkerProcess;
    uint32_t    TokenAdmin;
    int         WantAdmin;
    const char *What;
  } Cases[] = {
    { 0u, 0u, 0u, 0, "非虚拟机进程 + 令牌不是管理员 -> 不是管理员" },
    { 0u, 0u, 1u, 1, "非虚拟机进程 + 令牌是管理员 -> 是管理员（与起点相同）" },
    { 1u, 0u, 0u, 0, "VirtualMachineProcess + 令牌不是管理员 -> 不是管理员" },
    { 1u, 0u, 1u, 0, "VirtualMachineProcess + 令牌是管理员 -> 一律不是管理员" },
    { 0u, 1u, 0u, 0, "VirtualMachineWorkerProcess + 令牌不是管理员 -> 不是管理员" },
    { 0u, 1u, 1u, 0, "VirtualMachineWorkerProcess + 令牌是管理员 -> 一律不是管理员" },
    { 1u, 1u, 1u, 0, "两个标志都有 + 令牌是管理员 -> 一律不是管理员" },
  };
  PV_CPFLAGS F;
  int32_t    Seen;
  int        I;

  Section("VRT-KPV-PROC vm-process");

  // 判定函数本身：四种组合与三种虚拟机进程标志组合
  for (I = 0; I < (int)(sizeof(Cases) / sizeof(Cases[0])); I++) {
    uint32_t VmClass;

    memset(&F, 0, sizeof(F));
    F.U.B.VirtualMachineProcess = (Cases[I].VmProcess != 0u) ? 1u : 0u;
    F.U.B.VirtualMachineWorkerProcess = (Cases[I].VmWorkerProcess != 0u) ? 1u : 0u;
    VmClass = RkgPvProcessClass(F.U.B.VirtualMachineProcess, F.U.B.VirtualMachineWorkerProcess);
    Check(RkgPvAdminGranted(VmClass, Cases[I].TokenAdmin) == Cases[I].WantAdmin, "%s（标志 0x%x、分类 %u）", Cases[I].What,
          F.U.Value, VmClass);
  }

  // 按映像名的映射：只有非虚拟机进程才做
  Check(RkgPvSkipImagePrioMap(0u) == 0, "分类 0（非虚拟机进程）-> 照做按映像名映射");
  for (I = 1; I <= 3; I++) {
    Check(RkgPvSkipImagePrioMap((uint32_t)I) == 1, "分类 %d（虚拟机进程）-> 跳过按映像名映射", I);
  }

  // 位字段传非 1 的非零值也按虚拟机进程算（同 H41 的口径）
  Check(RkgPvAdminGranted(RkgPvProcessClass(2u, 0u), 1u) == 0, "位字段传 2 + 令牌是管理员 -> 仍不给管理员位");
  Check(RkgPvSkipImagePrioMap(RkgPvProcessClass(0u, 0xFFu)) == 1, "位字段传 0xFF + 仍跳过按映像名映射");
  // 令牌判定只有 0 / 1（RkgCallerIsElevatedAdmin 回 BOOLEAN）；传别的非零值时非虚拟机进程按"是"处理
  Check(RkgPvAdminGranted(0u, 2u) == 1, "非虚拟机进程 + 令牌判定 2 -> 1（非 0 即真）");
  // 取不到进程对象时按分类 0 传：结果与起点的令牌判定逐字相同
  Check(RkgPvAdminGranted(0u, 1u) == 1 && RkgPvAdminGranted(0u, 0u) == 0,
        "取不到进程对象（按分类 0）-> 结果与起点的令牌判定相同");

  // 两行日志的"只记第一次"：两个各自一位、都在位 0；第一次记、之后只计数
  Seen = 0;
  Check(RkgPvFirstLog(PvSeenTake(&Seen, 0u), 0u) == 1, "admin rights not granted 第一次 -> 记");
  Check(RkgPvFirstLog(PvSeenTake(&Seen, 0u), 0u) == 0, "admin rights not granted 第二次 -> 不记（只计数）");
  Seen = 0;
  Check(RkgPvFirstLog(PvSeenTake(&Seen, 0u), 0u) == 1, "优先级映射跳过第一次 -> 记（另一个量，首次仍记）");
  Check(RkgPvFirstLog(PvSeenTake(&Seen, 0u), 0u) == 0, "优先级映射跳过第二次 -> 不记（只计数）");
}

// =====================================================================================================================
// VRT-KPV-DATA vm-data（虚拟机数据）：SetVirtualMachineData 的拒绝分类、安全位的来源与"由来宾进程对象取虚拟机
//   记录"的判定。三个判定都是 vmpolicy.h 的纯函数，内核（ddi.c 写入、paging.c 读出）与主机单测编同一份。
//   系统送进来的值按板上实际收到的输入一遍：
//   工作者进程 flags 0x8（只有 VirtualMachineWorkerProcess，分类 2）、来宾进程 flags 0x6（GdiProcess +
//   VirtualMachineProcess，分类 1）、来宾的 hKmdVmWorkerProcess 指向工作者进程对象。DXGK_VIRTUALMACHINEDATAFLAGS
//   还没上过板，按 SDK 头把 0～3 与带未定义位的 0x4 都输入 [SDK: shared/d3dkmddi.h]。
// =====================================================================================================================

// DXGK_VIRTUALMACHINEDATAFLAGS 的位布局镜像（SecureVirtualMachine bit0、LinuxVirtualMachine bit1）
typedef struct _PV_VMFLAGS {
  union {
    struct {
      uint32_t SecureVirtualMachine : 1;
      uint32_t LinuxVirtualMachine  : 1;
      uint32_t Reserved             : 30;
    } B;
    uint32_t Value;
  } U;
} PV_VMFLAGS;

void
TestVmData (void)
{
  static const struct {
    uint32_t    HaveWorker;
    uint32_t    WorkerKnown;
    uint32_t    WorkerClass;
    uint32_t    HaveGuid;
    uint32_t    Want;
    const char *What;
  } Rejects[] = {
    { 1u, 1u, 2u, 1u, 0u, "工作者句柄 + 认识 + 分类 2 + 有 GUID -> 收下" },
    { 1u, 1u, 3u, 1u, 0u, "分类 3（两个标志都置）-> 也收下（与建进程观测同口径）" },
    { 0u, 0u, 0u, 0u, 1u, "hKmdVmWorkerProcess 为 NULL -> 原因 1" },
    { 0u, 0u, 0u, 1u, 1u, "句柄 NULL 优先于 GUID NULL -> 仍是原因 1" },
    { 1u, 0u, 0u, 1u, 2u, "句柄不是本驱动建的进程对象（magic 不对或已销毁）-> 原因 2" },
    { 1u, 1u, 0u, 1u, 3u, "认识的进程但不是工作者进程（分类 0）-> 原因 3" },
    { 1u, 1u, 1u, 1u, 3u, "认识的进程只有 VirtualMachineProcess（分类 1）-> 原因 3" },
    { 1u, 1u, 2u, 0u, 4u, "pVmGuid 为 NULL -> 原因 4" },
  };
  PV_VMFLAGS F;
  PV_CPFLAGS C;
  int32_t    Seen;
  int        I;

  Section("VRT-KPV-DATA vm-data");

  // 拒绝分类：八组输入（含判定顺序——句柄先于 GUID）
  for (I = 0; I < (int)(sizeof(Rejects) / sizeof(Rejects[0])); I++) {
    Check(RkgPvSvmdReject(Rejects[I].HaveWorker, Rejects[I].WorkerKnown, Rejects[I].WorkerClass,
                          Rejects[I].HaveGuid) == Rejects[I].Want, "%s", Rejects[I].What);
  }

  // 板上实际收到的两个进程标志（DXGK_CREATEPROCESSFLAGS：bit2 VirtualMachineProcess、bit3 VirtualMachineWorkerProcess）
  memset(&C, 0, sizeof(C));
  C.U.Value = 0x8u;   // 工作者进程
  Check(RkgPvProcessClass(0u, C.U.B.VirtualMachineWorkerProcess) == 2u, "板上工作者进程 flags 0x8 -> 分类 2");
  C.U.Value = 0x6u;   // 来宾进程（GdiProcess + VirtualMachineProcess）
  Check(RkgPvProcessClass(C.U.B.VirtualMachineProcess, 0u) == 1u, "板上来宾进程 flags 0x6 -> 分类 1");
  // 位字段传非 1 的非零值也按置位算（同 H41/H42 的口径）：0xFF 两位都算 -> 分类 3，收下
  Check(RkgPvSvmdReject(1u, 1u, RkgPvProcessClass(0xFFu, 0xFFu), 1u) == 0u, "位字段传 0xFF -> 分类 3，收下");

  // DXGK_VIRTUALMACHINEDATAFLAGS 的 0～3 与带未定义位的 0x4 都输入（还没上过板，按 SDK 头逐个取值）：安全位只取
  // SecureVirtualMachine（bit0）这一位；没有记录时没有安全位来源（DXGKARG_QUERYADAPTERINFO 不带进程句柄，来宾查询的
  // 安全位落不到某个进程上），按非安全处理
  for (I = 0; I <= 4; I++) {
    memset(&F, 0, sizeof(F));
    F.U.Value = (uint32_t)I;
    Check(F.U.B.SecureVirtualMachine == (uint32_t)(I & 1), "flags 0x%x -> 安全位 %u（只看 bit0）", F.U.Value, (uint32_t)(I & 1));
  }

  // 由来宾进程对象取虚拟机记录（Escape 限制、故障归属、退出清理共用的入口）。进程分类 0～3 × 有无记录 ×
  // 工作者进程是否已销毁（销毁 = magic 复核失败，WorkerValid = 0，不得再解引用）
  Check(RkgPvVmResolve(0u, 0u, 0u, 0u) == 1u, "分类 0（非虚拟机进程）-> 判不出（行为与起点相同）");
  Check(RkgPvVmResolve(1u, 0u, 0u, 0u) == 1u, "分类 1 + 没有工作者句柄 -> 判不出");
  Check(RkgPvVmResolve(1u, 1u, 0u, 0u) == 1u, "分类 1 + 工作者进程已销毁 -> 判不出（不解引用）");
  Check(RkgPvVmResolve(1u, 1u, 1u, 0u) == 1u, "分类 1 + 工作者进程没有记录（SetVirtualMachineData 没来过）-> 判不出");
  Check(RkgPvVmResolve(1u, 1u, 1u, 1u) == 0u, "分类 1 + 工作者进程有效且有记录 -> 记录可用");
  Check(RkgPvVmResolve(0u, 1u, 1u, 1u) == 1u, "不是虚拟机进程但其余都有 -> 判不出（只认 VmProcess）");
  Check(RkgPvVmResolve(0u, 0u, 1u, 1u) == 1u, "工作者进程对象自己（分类 2，没有 VirtualMachineProcess）-> 判不出");
  // 板上那对进程：来宾 0x6 是分类 1，工作者 0x8 是分类 2、带记录——来宾经句柄应取到记录；工作者销毁后判不出
  Check(RkgPvVmResolve(1u, 1u, 1u, 1u) == 0u && RkgPvVmResolve(1u, 1u, 0u, 1u) == 1u,
        "板上组合：来宾(flags 0x6)经工作者(flags 0x8)取到记录；工作者销毁后判不出");

  // 拒绝日志的"同一个原因只写第一次"：原因 1..4 各占一位，互不影响
  Seen = 0;
  for (I = 1; I <= 4; I++) {
    Check(RkgPvFirstLog(PvSeenTake(&Seen, (uint32_t)I), (uint32_t)I) == 1, "拒绝原因 %d 第一次 -> 记", I);
  }
  for (I = 1; I <= 4; I++) {
    Check(RkgPvFirstLog(PvSeenTake(&Seen, (uint32_t)I), (uint32_t)I) == 0, "拒绝原因 %d 第二次 -> 不记（只计数）", I);
  }
}

// =====================================================================================================================
// VRT-KPV-ESC escape-policy（Escape 与诊断接口的限制）：虚拟机进程的放行判定与码表的来宾属性。两个判定都是
//   vmpolicy.h 的纯函数，内核（escape.c 的 RkgEscVmAllowed）与主机单测编同一份；"能不能发"是码表的逐码属性
//   RKGPU_ESCF_GUEST（rk3588gpu_wddm.h），不另存名单。
//   进程标志按板上实际收到的输入一遍：工作者进程
//   flags 0x8（分类 2）、来宾进程 flags 0x6（分类 1）。D3DDDI_ESCAPEFLAGS 还没上过板，按 SDK 头把 0x20
//   （VirtualMachineData，用户态置不了）、0x40（DriverKnownEscape）、0x80（DriverCommonEscape）的组合逐个输入
//   [SDK: shared/d3dukmdt.h]。
//   用户态驱动实际会发的码：在 mesa 的 d3d10umd、panfrost/lib/kmod、panfrost/vulkan、panfrost/d3d12 下按
//   RKGPU_ESC_*、RKGPU_FN_* 统计（不含测试文件，去掉 ARGS_OFFSET、MAGIC）恰好七个：kmod 发 0xC00、0xC04、0xC0A、
//   0xC0B、0xC0C，交帧登记发 0xC41，视频能力与 kmod 读视频状态发 0xE08
//   [参考: mesa 334d7bfc:src/gallium/frontends/d3d10umd/VideoCaps.cpp:213、src/panfrost/lib/kmod/pan_wddm_kmod_video.c:64]。
//   另加第八个 0xE0A VIDEO_ENC_RESULT：它的使用方是 mesa 的硬件编码库（取编码作业的结果），与 0xE08 同属用户态视频
//   驱动在虚拟机里也要发的码；0xE0B VIDEO_DEC_RESULT 与 0xE0C VIDEO_IEP_RESULT 是解码与 IEP2 的同一种读回，同属性。
//   测试里的 kExpectGuest 是独立写的一份字面值，改码表的属性而不同步这里就会失败，防止两边漂移。
// =====================================================================================================================

// 码表里一个码的属性（RKGPU_ESC_ATTR_LIST 展开）；码表外回 0xFFFFFFFF
static uint32_t
TestEscFlagsOf (uint32_t Code)
{
  #define RKG_TEST_ESC_FLAGS(name, code, flags, in_size, out_min)  if ((uint32_t)(code) == Code) { return (uint32_t)(flags); }
  RKGPU_ESC_ATTR_LIST(RKG_TEST_ESC_FLAGS)
  #undef RKG_TEST_ESC_FLAGS
  return 0xFFFFFFFFu;
}

// 码表里一个码的入参字节数（RKGPU_ESC_ATTR_LIST 展开）；码表外回 0xFFFFFFFF
static uint32_t
TestEscInSizeOf (uint32_t Code)
{
  #define RKG_TEST_ESC_IN(name, code, flags, in_size, out_min)  if ((uint32_t)(code) == Code) { return (uint32_t)(in_size); }
  RKGPU_ESC_ATTR_LIST(RKG_TEST_ESC_IN)
  #undef RKG_TEST_ESC_IN
  return 0xFFFFFFFFu;
}

// 码表里一个码的最小出参字节数（RKGPU_ESC_ATTR_LIST 展开）；码表外回 0xFFFFFFFF
static uint32_t
TestEscOutMinOf (uint32_t Code)
{
  #define RKG_TEST_ESC_OUT(name, code, flags, in_size, out_min)  if ((uint32_t)(code) == Code) { return (uint32_t)(out_min); }
  RKGPU_ESC_ATTR_LIST(RKG_TEST_ESC_OUT)
  #undef RKG_TEST_ESC_OUT
  return 0xFFFFFFFFu;
}

void
TestEscapePolicy (void)
{
  // 与码表的 RKGPU_ESCF_GUEST 独立核对的字面值清单（mesa 统计的七个码与三个作业结果读回的 0xE0A、0xE0B、0xE0C）
  static const uint32_t kExpectGuest[] = { 0xC00u, 0xC04u, 0xC0Au, 0xC0Bu, 0xC0Cu, 0xC41u, 0xE08u, 0xE0Au, 0xE0Bu,
                                           0xE0Cu };
  static const struct {
    uint32_t    DevVm;
    uint32_t    KmdVm;
    uint32_t    Flags;
    int         WantVm;
    const char *What;
  } Callers[] = {
    { 0u, 0u, 0x00u, 0, "非虚拟机进程 + 不带标志 -> 不是虚拟机调用（Escape 走原路径）" },
    { 0u, 0u, 0x20u, 1, "非虚拟机进程 + VirtualMachineData -> 按虚拟机调用（系统替用户态置位）" },
    { 1u, 0u, 0x00u, 1, "hDevice 所属进程是虚拟机进程 -> 是" },
    { 0u, 1u, 0x00u, 1, "hKmdProcessHandle 所属进程是虚拟机进程 -> 是" },
    { 1u, 1u, 0x00u, 1, "两处都是 -> 是" },
    { 0u, 0u, 0x40u, 0, "只带 DriverKnownEscape -> 不是虚拟机调用（安全虚拟机另判）" },
    { 0u, 0u, 0x80u, 0, "只带 DriverCommonEscape -> 不是虚拟机调用" },
    { 0u, 0u, 0x60u, 1, "DriverKnownEscape + VirtualMachineData -> 是" },
    { 0u, 0u, 0xE0u, 1, "三位都置 -> 是" },
    { 0u, 0u, 0x2Fu, 1, "0x20 加低位杂散位 -> 是（按位判）" },
    { 1u, 0u, 0x20u, 1, "虚拟机进程 + 标志 -> 是" },
  };
  static const struct {
    uint32_t    Code;
    const char *What;
  } Outside[] = {
    { 0xC81u, "旧用户映射 BO_MMAP 的 0xC81（只住在 rk3588gpu_uapi.h）" },
    { 0xCFFu, "渲染段未用号 0xCFF" },
    { 0xD00u, "号段之间的 0xD00" },
  };
  uint32_t F;
  int      I;
  int      Marked = 0;

  Section("VRT-KPV-ESC escape-policy");

  // 属性位的值：0x20，与其它五位不重叠
  Check(RKGPU_ESCF_GUEST == 0x20u, "RKGPU_ESCF_GUEST = 0x20");
  Check((RKGPU_ESCF_GUEST & (RKGPU_ESCF_LEVEL2 | RKGPU_ESCF_ADMIN | RKGPU_ESCF_DEVICE | RKGPU_ESCF_EOPNOTSUPP |
                             RKGPU_ESCF_INPLACE)) == 0u, "RKGPU_ESCF_GUEST 与其它属性位不重叠");
  Check(RkgPvEscGuestAllowed(RKGPU_ESCF_GUEST) == 1 && RkgPvEscGuestAllowed(0u) == 0 &&
        RkgPvEscGuestAllowed(RKGPU_ESCF_RENDER) == 0 && RkgPvEscGuestAllowed(RKGPU_ESCF_RENDER_G) == 1,
        "放行判定只看 RKGPU_ESCF_GUEST 这一位");

  // 调用方判定：进程输入（0/1 已归一）× 标志组合
  for (I = 0; I < (int)(sizeof(Callers) / sizeof(Callers[0])); I++) {
    Check(RkgPvEscCallerIsVm(Callers[I].DevVm, Callers[I].KmdVm, Callers[I].Flags) == Callers[I].WantVm, "%s", Callers[I].What);
  }
  // 板上那对进程的标志原样过一遍：来宾 0x6 分类 1、工作者 0x8 分类 2，都算虚拟机进程
  Check(RkgPvEscCallerIsVm(RkgPvProcessClass(1u, 0u), 0u, 0x00u) == 1, "板上来宾进程 flags 0x6（分类 1）-> 虚拟机调用");
  Check(RkgPvEscCallerIsVm(0u, RkgPvProcessClass(0u, 1u), 0x00u) == 1, "板上工作者进程 flags 0x8（分类 2）-> 虚拟机调用");
  // 非虚拟机进程：0x20 以外的 256 个标志值逐个输入（聚合断言），结果与不做虚拟机判定时相同
  {
    int Bad = 0;

    for (F = 0u; F <= 0xFFu; F++) {
      if ((F & 0x20u) == 0u && RkgPvEscCallerIsVm(0u, 0u, F) != 0) {
        Bad++;
      }
      if ((F & 0x20u) != 0u && RkgPvEscCallerIsVm(0u, 0u, F) != 1) {
        Bad++;
      }
    }
    Check(Bad == 0, "非虚拟机进程 + flags 0x00～0xFF 逐个输入：只有带 0x20 的判虚拟机调用（%d 个不符）", Bad);
  }

  // 码表每一行：带 RKGPU_ESCF_GUEST 当且仅当在独立清单里；带这一位的码不能是管理级、不能是 EOPNOTSUPP 号段
  #define RKG_TEST_ESC_ROW(name, code, flags, in_size, out_min) {                                                        \
      uint32_t InList = 0u;                                                                                              \
      for (I = 0; I < (int)(sizeof(kExpectGuest) / sizeof(kExpectGuest[0])); I++) {                                      \
        InList |= (uint32_t)((code) == kExpectGuest[I]);                                                                 \
      }                                                                                                                  \
      Check(RkgPvEscGuestAllowed((uint32_t)(flags)) == (int)InList,                                                      \
            "码表 0x%x " #name ": 来宾属性与 mesa 统计的清单一致（%d）", (uint32_t)(code), (int)InList);                  \
      Marked += RkgPvEscGuestAllowed((uint32_t)(flags));                                                                 \
      Check(RkgPvEscGuestAllowed((uint32_t)(flags)) == 0 ||                                                              \
            ((uint32_t)(flags) & (RKGPU_ESCF_ADMIN | RKGPU_ESCF_EOPNOTSUPP)) == 0u,                                      \
            "码表 0x%x " #name ": 带来宾属性的码不是管理级、不是保留号段", (uint32_t)(code));                            \
    }
  RKGPU_ESC_ATTR_LIST(RKG_TEST_ESC_ROW)
  #undef RKG_TEST_ESC_ROW
  Check(Marked == 10, "码表里带 RKGPU_ESCF_GUEST 的码恰好 10 个（实际 %d）", Marked);
  // 反向：独立清单的每个码都在驱动码表里并带来宾属性
  for (I = 0; I < (int)(sizeof(kExpectGuest) / sizeof(kExpectGuest[0])); I++) {
    uint32_t Fl = TestEscFlagsOf(kExpectGuest[I]);

    Check(Fl != 0xFFFFFFFFu, "清单 0x%x 在驱动码表里", kExpectGuest[I]);
    Check(Fl != 0xFFFFFFFFu && RkgPvEscGuestAllowed(Fl) == 1, "清单 0x%x 带来宾属性", kExpectGuest[I]);
  }
  // 0xE08 VIDEO_STATE 是公开级（不带 ADMIN/DEVICE），由虚拟机进程发出时放行
  Check(TestEscFlagsOf(0xE08u) == RKGPU_ESCF_GUEST, "0xE08 VIDEO_STATE 的属性 = 公开级 + 来宾可发");

  // 码表以外的码不在表里（查表层回 STATUS_INVALID_DEVICE_REQUEST，到不了放行判定）；0xC81（旧用户映射）经 Escape 到不了
  for (I = 0; I < (int)(sizeof(Outside) / sizeof(Outside[0])); I++) {
    Check(TestEscFlagsOf(Outside[I].Code) == 0xFFFFFFFFu, "%s 0x%x 不在码表", Outside[I].What, Outside[I].Code);
  }

  // 内核入口语义（RkgEscVmAllowed 的组合结果）：码表每一行 × 进程分类 0～3 × VirtualMachineData 0/1 全跑一遍。
  // 非虚拟机调用（分类 0 且不带 VirtualMachineData）原样放行；虚拟机调用只放行带来宾属性的码，其余拒绝。
  // 分类 3（两个标志都有）带 VirtualMachineData=1 也在组合里。
  #define RKG_TEST_ESC_ROW(name, code, flags, in_size, out_min) {                                                        \
      uint32_t InList = 0u;                                                                                              \
      uint32_t Cls;                                                                                                      \
      uint32_t Vmd;                                                                                                      \
      for (I = 0; I < (int)(sizeof(kExpectGuest) / sizeof(kExpectGuest[0])); I++) {                                      \
        InList |= (uint32_t)((uint32_t)(code) == kExpectGuest[I]);                                                       \
      }                                                                                                                  \
      for (Cls = 0u; Cls <= 3u; Cls++) {                                                                                 \
        for (Vmd = 0u; Vmd <= 1u; Vmd++) {                                                                               \
          int IsVm = RkgPvEscCallerIsVm(Cls, 0u, (Vmd != 0u) ? RKG_PV_ESC_FLAG_VMDATA : 0u);                             \
          int Pass = (IsVm == 0) || (RkgPvEscGuestAllowed((uint32_t)(flags)) != 0);                                      \
          int Want = ((Cls == 0u) && (Vmd == 0u)) ? 1 : (int)InList;                                                     \
          Check(Pass == Want, "码表 0x%x " #name ": 分类 %u + VirtualMachineData %u 的入口结果 = %d",                    \
                (uint32_t)(code), Cls, Vmd, Pass);                                                                       \
        }                                                                                                                \
      }                                                                                                                  \
    }
  RKGPU_ESC_ATTR_LIST(RKG_TEST_ESC_ROW)
  #undef RKG_TEST_ESC_ROW
}

// =====================================================================================================================
// DSP-SCAN-PDUR pdur-query 呈现时长查询（0xC42）：码表行的属性与 24 字节载荷
//   用户态驱动发 0xC42 取一帧时长的两个最接近可达值，载荷 RKG_PRESENT_DURATION_QUERY（24 B，第 1 段风格，
//   入出同一块）。入口按码表的入参字节数核对信封的 args_size：23 字节的载荷在分发层就回 STATUS_INVALID_PARAMETER，
//   到不了处理函数（同一套核对在 escape.c 的信封关上，单测只核码表里的字节数）。
// =====================================================================================================================
void
TestPresentDurationQuery (void)
{
  RKG_PRESENT_DURATION_QUERY Q;

  Section("DSP-SCAN-PDUR pdur-query");

  Check(RKGPU_FN_PRESENT_DURATION_QUERY == 0xC42u, "渲染类 Escape 码 0xC42（0xC41 之后的一个号）");
  Check(sizeof(RKG_PRESENT_DURATION_QUERY) == 24u, "查询载荷 24 字节");
  Check(RKGPU_W_OFFSETOF(RKG_PRESENT_DURATION_QUERY, VidPnSourceId) == 4u &&
        RKGPU_W_OFFSETOF(RKG_PRESENT_DURATION_QUERY, DesiredPresentDuration) == 8u &&
        RKGPU_W_OFFSETOF(RKG_PRESENT_DURATION_QUERY, ClosestSmallerDuration) == 12u &&
        RKGPU_W_OFFSETOF(RKG_PRESENT_DURATION_QUERY, ClosestLargerDuration) == 16u &&
        RKGPU_W_OFFSETOF(RKG_PRESENT_DURATION_QUERY, Reason) == 20u,
        "字段偏移 4 / 8 / 12 / 16 / 20：三个入参在前、三个出参在后，全是 32 位");
  Check(RKG_PRESENT_DURATION_QUERY_VERSION == 1u, "载荷的版本 1（入口只认这一版）");
  Check(TestEscFlagsOf(0xC42u) == RKGPU_ESCF_RENDER,
        "0xC42 的属性 = 渲染级 + Level 0 + 第 1 段风格（不带来宾位：用户态驱动在物理机上发）");
  Check(TestEscInSizeOf(0xC42u) == 24u && TestEscOutMinOf(0xC42u) == 24u,
        "码表入参 24 字节、最小出参 24 字节（与载荷同一个结构）");
  Check(TestEscInSizeOf(0xC42u) != 23u,
        "23 字节的载荷与码表入参 24 不符：入口按 args_size 回 STATUS_INVALID_PARAMETER");

  // 板上实测的那三个时长原样过一遍：用户态驱动发来的就是这三个 u32（源 0）。
  memset(&Q, 0, sizeof(Q));
  Q.Version = RKG_PRESENT_DURATION_QUERY_VERSION;
  Q.VidPnSourceId = 0u;
  Q.DesiredPresentDuration = 416667u;
  Check(Q.Version == 1u && Q.VidPnSourceId == 0u && Q.DesiredPresentDuration == 416667u,
        "板上实测的载荷（源 0、416667）按 24 字节原样装得下，字段不被截断");
  Q.DesiredPresentDuration = 417083u;
  Q.DesiredPresentDuration = 333333u;
  Check(Q.DesiredPresentDuration == 333333u && sizeof(Q) == TestEscInSizeOf(0xC42u),
        "第三、第二个实测时长（333333、417083）与载荷大小（%u）", (uint32_t)sizeof(Q));
}

// =====================================================================================================================
// VRT-KPV-DATA secure-vm（安全虚拟机只认 DriverKnownEscape）：vmpolicy.h 三个纯判定的单测，内核（escape.c 的
//   RkgEscSecureKnownEscape 与 RkgEscVmAllowed 的安全段）与主机单测编同一份。
//   输入来源：安全位在板上没有取值——本板搭不出安全虚拟机（GPU 不在系统 IOMMU 后面），
//   板上那台虚拟机的记录 secure 0（上板判据 6）；secure 1 的取值
//   按 SDK 头逐个输入（DXGK_VIRTUALMACHINEDATAFLAGS 位 0）。D3DDDI_ESCAPEFLAGS 还没上过板，0x40
//   （DriverKnownEscape）与 0x20、0x80 的组合按 SDK 头逐个输入 [SDK: shared/d3dukmdt.h]。
//   D3DDDI_DRIVERESCAPETYPE 四种与越界值、私有数据比类型字段短，同样按 SDK 头输入
//   [SDK: shared/d3dukmdt.h；接口版本 2.9 的头文件只定义 0、1，2、3 按位值自定，见 vmpolicy.h]。
// =====================================================================================================================

void
TestSecureVm (void)
{
  // 与 SDK 头独立的标志组合表：0x20 VirtualMachineData、0x40 DriverKnownEscape、0x80 DriverCommonEscape
  static const struct {
    uint32_t    Flags;
    const char *What;
  } EscFlags[] = {
    { 0x00u, "不带标志" },
    { 0x20u, "只带 VirtualMachineData" },
    { 0x40u, "只带 DriverKnownEscape" },
    { 0x60u, "VirtualMachineData + DriverKnownEscape" },
    { 0x80u, "只带 DriverCommonEscape" },
    { 0xC0u, "DriverKnownEscape + DriverCommonEscape" },
    { 0xE0u, "三位都置" },
    { 0x2Fu, "0x20 加低位杂散位" },
  };
  uint32_t T;
  int      I;

  Section("VRT-KPV-DATA secure-vm");

  // 安全虚拟机的处理分类：四种基本组合，外加板上那台的记录（secure 0）按非安全处理
  Check(RkgPvEscSecureAction(0u, 0u) == 0u, "非安全虚拟机 + 不带标志 -> 0（照旧，与本单之前相同）");
  Check(RkgPvEscSecureAction(0u, 1u) == 0u, "非安全虚拟机 + DriverKnownEscape -> 0（照旧：宿主与非安全虚拟机结果与起点相同）");
  Check(RkgPvEscSecureAction(1u, 0u) == 1u, "安全虚拟机 + 不带 DriverKnownEscape -> 1（一律拒绝）");
  Check(RkgPvEscSecureAction(1u, 1u) == 2u, "安全虚拟机 + DriverKnownEscape -> 2（分类后回不支持）");
  Check(RkgPvEscSecureAction(2u, 0u) == 1u, "安全位传非 0 的 2 -> 非 0 即 1");
  Check(RkgPvEscSecureAction(0u, 2u) == 0u, "标志位传非 0 的 2 但非安全 -> 0（不收紧非安全调用方）");

  // D3DDDI_ESCAPEFLAGS 的组合逐个输入：安全虚拟机只看 0x40 这一位；非安全虚拟机任何组合都是 0
  for (I = 0; I < (int)(sizeof(EscFlags) / sizeof(EscFlags[0])); I++) {
    uint32_t Known = (EscFlags[I].Flags & RKG_PV_ESC_FLAG_KNOWNESC) ? 1u : 0u;

    Check(RkgPvEscSecureAction(1u, Known) == ((Known != 0u) ? 2u : 1u),
          "安全虚拟机 + %s (flags 0x%x) -> %u", EscFlags[I].What, EscFlags[I].Flags, (Known != 0u) ? 2u : 1u);
    Check(RkgPvEscSecureAction(0u, Known) == 0u,
          "非安全虚拟机 + %s (flags 0x%x) -> 0", EscFlags[I].What, EscFlags[I].Flags);
  }
  // 板上那台虚拟机的记录 secure 0（来宾进程 flags 0x6 建设备、工作者进程 flags 0x8 收记录）：
  // 安全位 0，全部按非安全处理，Escape 结果与上一组逐码相同
  Check(RkgPvEscSecureAction(0u, 1u) == 0u, "板上那台 secure 0：带 DriverKnownEscape 也按非安全处理（结果与起点相同）");

  // 类型字段在不在四种之内：四种逐个 + 越界值（还没上过板，按 SDK 头与枚举上限输入）
  Check(RkgPvKnownEscTypeKnown(RKG_PV_KNOWNESC_TRANSLATE_ALLOCATION) == 1, "类型 0 TRANSLATEALLOCATIONHANDLE -> 四种之内");
  Check(RkgPvKnownEscTypeKnown(RKG_PV_KNOWNESC_TRANSLATE_RESOURCE) == 1, "类型 1 TRANSLATERESOURCEHANDLE -> 四种之内");
  Check(RkgPvKnownEscTypeKnown(RKG_PV_KNOWNESC_CPUEVENT_USAGE) == 1, "类型 2 CPUEVENTUSAGE（WDDM 3.0 起）-> 四种之内");
  Check(RkgPvKnownEscTypeKnown(RKG_PV_KNOWNESC_BUILDTEST_CMDBUF) == 1, "类型 3 BUILDTESTCOMMANDBUFFER（WDDM 3.2 起）-> 四种之内");
  {
    static const uint32_t kOutside[] = { 4u, 5u, 0x10u, 0x7FFFFFFFu, 0xFFFFFFFFu };
    int Bad = 0;

    for (I = 0; I < (int)(sizeof(kOutside) / sizeof(kOutside[0])); I++) {
      if (RkgPvKnownEscTypeKnown(kOutside[I]) != 0) {
        Bad++;
      }
    }
    Check(Bad == 0, "越界类型值 4、5、0x10、0x7FFFFFFF、0xFFFFFFFF 都判越界（%d 个不符）", Bad);
  }
  // 四种与越界值都按"不支持"处理——分类判定不改变返回值，只区分日志（入口语义在下面组合里断言）

  // 私有数据够不够读出类型字段（私有数据比类型字段短的情形）
  Check(RkgPvKnownEscHaveType(0u) == 0, "长度 0 -> 读不出类型（type short）");
  Check(RkgPvKnownEscHaveType(1u) == 0, "长度 1 -> 读不出类型");
  Check(RkgPvKnownEscHaveType(3u) == 0, "长度 3（比 32 位类型字段短）-> 读不出类型");
  Check(RkgPvKnownEscHaveType(4u) == 1, "长度 4 -> 恰好读出类型");
  Check(RkgPvKnownEscHaveType(8u) == 1, "长度 8（对齐后的最小结构）-> 读得出类型");
  Check(RkgPvKnownEscHaveType(336u) == 1, "长度 336（板上提交私有数据的长度量级）-> 读得出类型");

  // 入口语义组合：安全层叠在来宾属性之上。带来宾属性的七个码与不带的 0xE00 各一遍 ×
  // 安全位 0/1 × DriverKnownEscape 0/1。安全 + 不带标志一律拒绝（放行表不再起作用）；
  // 其余组合与上一组的入口结果相同（宿主逐码与起点相同）。
  {
    static const uint32_t kCodes[] = { 0xC00u, 0xC04u, 0xC0Au, 0xC0Bu, 0xC0Cu, 0xC41u, 0xE08u, 0xE00u };
    static const uint32_t kAllow[] = { 0xC00u, 0xC04u, 0xC0Au, 0xC0Bu, 0xC0Cu, 0xC41u, 0xE08u };
    int C;
    int S;
    int K;
    int J;
    int InList;

    for (C = 0; C < (int)(sizeof(kCodes) / sizeof(kCodes[0])); C++) {
      InList = 0;
      for (J = 0; J < (int)(sizeof(kAllow) / sizeof(kAllow[0])); J++) {
        InList |= (kCodes[C] == kAllow[J]);
      }
      for (S = 0; S <= 1; S++) {
        for (K = 0; K <= 1; K++) {
          uint32_t Action = RkgPvEscSecureAction((uint32_t)S, (uint32_t)K);
          int      Pass = 0;
          int      Want = 0;

          if (Action == 1u) {
            /* 安全 + 不带标志：VM 段拒绝（放行表不再起作用） */
          } else if (Action == 2u) {
            /* 安全 + 带标志：入口在信封校验之前收走，回 STATUS_NOT_SUPPORTED，不进分发 */
          } else {
            /* 非安全：只看码表的来宾属性 */
            Pass = (RkgPvEscGuestAllowed(TestEscFlagsOf(kCodes[C])) != 0) ? 1 : 0;
            Want = InList;
          }
          Check(Pass == Want, "码 0x%x：安全 %d + DriverKnownEscape %d 的入口结果 = %d", kCodes[C], S, K, Pass);
        }
      }
    }
  }

  // T 未在前面用到：类型越界值的"不支持"语义已由入口组合断言（四种与越界值都回不支持），
  // 这里按 SDK 头把枚举上限逐值过一遍 RkgPvKnownEscTypeKnown，防将来有人把它当范围检查用
  for (T = 0; T <= 8u; T++) {
    Check(RkgPvKnownEscTypeKnown(T) == ((T < RKG_PV_KNOWNESC_COUNT) ? 1 : 0),
          "类型 %u 的在表判定与枚举上限一致", T);
  }
}

// =====================================================================================================================
// VRT-KPV-SUB submit-private（提交与建分配的私有数据）：vmpolicy.h 三个纯判定的单测，内核
//   （ddi.c 的 RkgPvNoteSubmit、alloc.c 的 RkgAllocPvNote）与主机单测编同一份。
//   输入来源：板上虚拟机提交 flags 0x100、私有数据 336 字节；
//   提交标志的其它位（Paging 到 Resubmission，0x1..0x80）与
//   保留位还没上过板，按 SDK 头逐位输入 [SDK: shared/d3dkmddi.h]。RKG_ALLOC_PRIV 的 Flags 位
//   （RKG_ALLOC_PRIV_F_*，0x1..0x20）与 Label 的非 0 取值还没在来宾里见过，按共享头逐位输入
//   128 KB 上限与各结构尺寸的换算见 docs/virtualization/kmd-pv/
//   submit-private/design.md。
// =====================================================================================================================

void
TestSubmitPriv (void)
{
  // DXGK_SUBMITCOMMANDFLAGS 的每一位：只有位 8（0x100，VirtualMachineData）算虚拟机提交
  static const struct {
    uint32_t    Flags;
    int         Virtual;
    const char *What;
  } SubFlags[] = {
    { 0x001u, 0, "Paging" },
    { 0x002u, 0, "Present" },
    { 0x004u, 0, "RedirectedPresent" },
    { 0x008u, 0, "NullRendering" },
    { 0x010u, 0, "Flip" },
    { 0x020u, 0, "FlipWithNoWait" },
    { 0x040u, 0, "ContextSwitch" },
    { 0x080u, 0, "Resubmission" },
    { 0x100u, 1, "VirtualMachineData" },
    { 0x200u, 0, "保留位 9" },
    { 0x400u, 0, "保留位 10" },
    { 0x80000000u, 0, "保留位 31" },
    { 0x000u, 0, "全 0" },
  };
  // RKG_ALLOC_PRIV 的 Flags 位（共享头）：只有 F_EXCLUSIVE（0x2）进 bit1，其余位与观测无关
  static const uint32_t AllocFlags[] = {
    0x0000u, 0x0001u, 0x0002u, 0x0004u, 0x0008u, 0x0010u, 0x0020u, 0x0021u, 0x003Fu,
  };
  int I;

  Section("VRT-KPV-SUB submit-private");

  // 提交标志逐位与组合：板上的原值 0x100 单独一遍，其余位都不算虚拟机提交
  Check(RkgPvSubmitFlagsVirtual(0x100u) == 1, "flags 0x100（板上虚拟机提交的原值）-> 虚拟机提交");
  for (I = 0; I < (int)(sizeof(SubFlags) / sizeof(SubFlags[0])); I++) {
    Check(RkgPvSubmitFlagsVirtual(SubFlags[I].Flags) == SubFlags[I].Virtual,
          "flags 0x%x（%s）-> %d", SubFlags[I].Flags, SubFlags[I].What, SubFlags[I].Virtual);
  }
  Check(RkgPvSubmitFlagsVirtual(0x100u | 0x0FFu) == 1, "flags 0x1FF（VirtualMachineData 加全部低位）-> 虚拟机提交");
  Check(RkgPvSubmitFlagsVirtual(0x0C0u) == 0, "flags 0x0C0（ContextSwitch + Resubmission）-> 非虚拟机提交");
  Check(RkgPvSubmitFlagsVirtual(0x101u) == 1, "flags 0x101（Paging + VirtualMachineData，来宾分页包的形态）-> 虚拟机提交");

  // 建分配的观测分类：非虚拟机进程一律 0（行为与之前相同）；虚拟机进程按 Label 与 F_EXCLUSIVE 出位图
  for (I = 0; I < (int)(sizeof(AllocFlags) / sizeof(AllocFlags[0])); I++) {
    Check(RkgPvAllocPrivNote(0u, AllocFlags[I], 0u) == 0u, "非虚拟机进程 + flags 0x%x + Label 0 -> 0", AllocFlags[I]);
    Check(RkgPvAllocPrivNote(0u, AllocFlags[I], 1u) == 0u, "非虚拟机进程 + flags 0x%x + Label 非 0 -> 0（宿主不多日志）", AllocFlags[I]);
  }
  Check(RkgPvAllocPrivNote(1u, 0x0000u, 0u) == 0u, "虚拟机进程 + flags 0 + Label 0 -> 0（不用记）");
  Check(RkgPvAllocPrivNote(1u, 0x0000u, 1u) == 1u, "虚拟机进程 + flags 0 + Label 非 0 -> bit0（记 Label 一行）");
  Check(RkgPvAllocPrivNote(1u, 0x0001u, 1u) == 1u, "虚拟机进程 + F_NO_CPU_VISIBLE + Label 非 0 -> bit0（F_NO_CPU_VISIBLE 不进观测）");
  Check(RkgPvAllocPrivNote(1u, 0x0002u, 0u) == 2u, "虚拟机进程 + F_EXCLUSIVE + Label 0 -> bit1（记 ExclusiveVmSeq 一行）");
  Check(RkgPvAllocPrivNote(1u, 0x0002u, 1u) == 3u, "虚拟机进程 + F_EXCLUSIVE + Label 非 0 -> bit0 | bit1");
  Check(RkgPvAllocPrivNote(1u, 0x003Fu, 1u) == 3u, "虚拟机进程 + 全部标志位 + Label 非 0 -> bit0 | bit1（其余位无关）");
  Check(RkgPvAllocPrivNote(2u, 0x0002u, 1u) == 3u, "CallerVm 传非 0 的 2 -> 非 0 即虚拟机进程");

  // 128 KB 上限的换算：一条 VMBus 消息按各结构尺寸最多装几个（向下取整），供来宾侧打包用
  Check(RKG_PV_VMBUS_MSG_MAX == 131072u, "128 KB 上限 = 131072 字节");
  Check(RkgPvPrivMsgMaxCount(RKG_PV_VMBUS_MSG_MAX, 48u) == 2730u,
        "RKG_ALLOC_PRIV2（48 B）：一条消息最多 2730 个分配（VRT-GST.T3 用）");
  Check(RkgPvPrivMsgMaxCount(RKG_PV_VMBUS_MSG_MAX, 88u) == 1489u, "RKG_STD_ALLOC_PRIV（88 B）：最多 1489 个");
  Check(RkgPvPrivMsgMaxCount(RKG_PV_VMBUS_MSG_MAX, 32u) == 4096u, "RKG_ALLOC_PRIV（32 B）：最多 4096 个");
  Check(RkgPvPrivMsgMaxCount(RKG_PV_VMBUS_MSG_MAX, 20u) == 6553u, "RKG_QAI_PRIV_HDR（20 B）：最多 6553 个");
  Check(RkgPvPrivMsgMaxCount(RKG_PV_VMBUS_MSG_MAX, 104u) == 1260u, "RKG_CTX_PRIV（104 B）：最多 1260 个");
  Check(RkgPvPrivMsgMaxCount(RKG_PV_VMBUS_MSG_MAX, 336u) == 390u, "RKG_SUB_PRIV（336 B，板上私有数据长度）：最多 390 个");
  Check(RkgPvPrivMsgMaxCount(RKG_PV_VMBUS_MSG_MAX, 56u) == 2340u, "RKG_SURF_PRIV（56 B）：最多 2340 个");
  Check(RkgPvPrivMsgMaxCount(RKG_PV_VMBUS_MSG_MAX, 0u) == 0u, "结构尺寸 0 -> 0（没有意义，不除零）");
  Check(RkgPvPrivMsgMaxCount(0u, 48u) == 0u, "消息 0 字节 -> 0 个");
  Check(RkgPvPrivMsgMaxCount(47u, 48u) == 0u, "消息比一个结构还短 -> 0 个");
  Check(RkgPvPrivMsgMaxCount(48u, 48u) == 1u, "消息恰好一个结构 -> 1 个");

  // 建分配按 PID 认调用方（alloc.c 的 RkgAllocCallerProcess 逐个喂同一 PID 下各设备的进程对象句柄）。虚拟机的全部进程
  // 在宿主上共用 vmmem 的 PID [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/gpu-paravirtualization.md:119-125]
  {
    uint64_t Pick;

    // 同一 PID 下两个不同进程对象的设备（同一台虚拟机的两个来宾）-> 认不出，调用方返回 NULL 并写一次原因
    Pick = 0u;
    Check(RkgPvPidPickStep(&Pick, 0xFFFFA00011112000ull) == 0u && Pick == 0xFFFFA00011112000ull &&
          RkgPvPidPickStep(&Pick, 0xFFFFA00022223000ull) == 1u,
          "同一 PID、两个不同进程对象的设备 -> 第二个判认不出（归属不记）");
    // 同一进程对象的两个设备（宿主进程开了两个设备）-> 仍是该进程
    Pick = 0u;
    Check(RkgPvPidPickStep(&Pick, 0xFFFFA00011112000ull) == 0u && RkgPvPidPickStep(&Pick, 0xFFFFA00011112000ull) == 0u &&
          Pick == 0xFFFFA00011112000ull, "同一进程对象的两个设备 -> 认出该进程，结果与只按 PID 找第一个相同");
    // 只有一个设备 -> 该进程；没有设备 -> Pick 留 0
    Pick = 0u;
    Check(RkgPvPidPickStep(&Pick, 0xFFFFA00033334000ull) == 0u && Pick == 0xFFFFA00033334000ull, "只有一个设备 -> 认出该进程");
    Pick = 0u;
    Check(Pick == 0u, "没有同 PID 的设备 -> 没有进程（与之前相同）");
  }
}

// =====================================================================================================================
// VRT-KPV-FAULT fault-cleanup（故障归属）：vmpolicy.h 的归属分类纯函数 RkgPvFaultAttr 的单测。
//   内核（vm.c 的页错误现场、submit.c 的作业超时行、group.c 的 PreReset 抓肇事组、ddi.c 的 tdr "done" 行）都经
//   paging.c 的 RkgProcessVmAttr 取分类，与主机单测编同一份。
//   输入来源：板上实际收到的两个进程标志（工作者 flags 0x8、来宾 flags 0x6）
// "有无虚拟机记录"与"工作者进程已销毁"来自上一组的
//   取记录判定 RkgPvVmResolve（四元组组合在 VRT-KPV-DATA vm-data 组测过，这里用等价输入过一遍归属分类）。
//   "组在槽上与不在槽上 × 有无在途作业"不进单测：归属分类与每虚拟机计数只看进程对象，这两维不改变任何判定
//   （内核里超时行每组只写一次，见 submit.c 的守卫），它们的差异属于虚拟机退出清理的路径。
// =====================================================================================================================

void
TestFaultAttr (void)
{
  static const struct {
    uint32_t    ProcClass;
    uint32_t    RecordOk;
    uint32_t    Want;
    const char *What;
  } Cases[] = {
    { 0u, 0u, 0u, "分类 0（宿主进程）-> 归属 0：行与起点逐字相同，不计数" },
    { 0u, 1u, 0u, "分类 0 + 有记录（不该出现的组合）-> 仍 0：只认 VirtualMachineProcess" },
    { 1u, 0u, 1u, "分类 1（来宾）+ 判不出记录 -> 归属 1：vm unknown，不计数" },
    { 1u, 1u, 2u, "分类 1 + 有记录 -> 归属 2：写 GUID 与来宾进程名，计数自增" },
    { 2u, 0u, 0u, "分类 2（工作者进程自己）-> 归属 0：不是来宾进程，按宿主处理" },
    { 2u, 1u, 0u, "分类 2 + 有记录 -> 仍 0" },
    { 3u, 0u, 1u, "分类 3（两位都置）+ 判不出 -> 归属 1" },
    { 3u, 1u, 2u, "分类 3 + 有记录 -> 归属 2" },
  };
  PV_CPFLAGS C;
  int        I;

  Section("VRT-KPV-FAULT fault-cleanup");

  // 归属分类全矩阵：进程分类 0～3 × 有无虚拟机记录
  for (I = 0; I < (int)(sizeof(Cases) / sizeof(Cases[0])); I++) {
    Check(RkgPvFaultAttr(Cases[I].ProcClass, Cases[I].RecordOk) == Cases[I].Want, "%s", Cases[I].What);
  }

  // 板上实际收到的两个进程标志（DXGK_CREATEPROCESSFLAGS：bit2 VirtualMachineProcess、bit3 VirtualMachineWorkerProcess）
  memset(&C, 0, sizeof(C));
  C.U.Value = 0x8u;   // 工作者进程
  Check(RkgPvFaultAttr(RkgPvProcessClass(0u, C.U.B.VirtualMachineWorkerProcess), 1u) == 0u,
        "板上工作者进程 flags 0x8 -> 分类 2 -> 归属 0（页错误行与起点逐字相同）");
  C.U.Value = 0x6u;   // 来宾进程（GdiProcess + VirtualMachineProcess）
  Check(RkgPvFaultAttr(RkgPvProcessClass(C.U.B.VirtualMachineProcess, 0u), 1u) == 2u,
        "板上来宾进程 flags 0x6 + 有记录 -> 归属 2");
  Check(RkgPvFaultAttr(RkgPvProcessClass(C.U.B.VirtualMachineProcess, 0u), 0u) == 1u,
        "板上来宾进程 flags 0x6 + 工作者进程已销毁（判不出）-> 归属 1（vm unknown）");

  // 位字段传非 1 的非零值也按置位算（同 H41/H42 的口径）：0xFF 两位都算 -> 分类 3
  Check(RkgPvFaultAttr(RkgPvProcessClass(0xFFu, 0xFFu), 1u) == 2u, "位字段传 0xFF -> 分类 3 -> 归属 2");

  // 与上一组取记录判定的衔接：RecordOk = (RkgPvVmResolve(...) == 0)
  Check(RkgPvFaultAttr(1u, (RkgPvVmResolve(1u, 1u, 1u, 1u) == 0u) ? 1u : 0u) == 2u,
        "来宾 + 工作者进程有效且有记录 -> 归属 2");
  Check(RkgPvFaultAttr(1u, (RkgPvVmResolve(1u, 1u, 0u, 1u) == 0u) ? 1u : 0u) == 1u,
        "来宾 + 工作者进程已销毁 -> 归属 1（vm unknown，不解引用）");
}

// 引擎复位判出肇事组的那一行（group.c 的 RkgSchedTerminateVictimsLocked，日志写
// culprit）加归属后缀的判定 RkgPvErCulpritAttr 的单测。三种形态与页错误、作业超时行一致：
//   宿主进程 -> 0，行与加入归属之前逐字相同，不计数；
//   虚拟机进程判不出记录 -> 1，行加 ", vm unknown"，不计数（计数在工作者进程对象上，判不出就没有落点）；
//   有虚拟机记录 -> 2，行加 GUID 与进程名，VmTimeouts 自增。
// 无辜组（Innocent = 1，日志写 aborted）不是肇事者：回 0，行原样。
// 板上现场：kmtsmoke -Hang 走引擎复位，组 4119 挂起中被终止、in-flight 1，那行写 culprit 而没有归属
// 进程标志取同一来源的两份板上值。
void
TestErCulpritAttr (void)
{
  PV_CPFLAGS C;

  Section("VRT-KPV-FAULT engine-reset-attr");

  Check(RkgPvErCulpritAttr(0u, 0u, 0u) == 0u, "肇事组（宿主进程）-> 0：行原样，不计数");
  Check(RkgPvErCulpritAttr(0u, 1u, 0u) == 1u, "肇事组（来宾，判不出记录）-> 1：vm unknown，不计数");
  Check(RkgPvErCulpritAttr(0u, 1u, 1u) == 2u, "肇事组（来宾，有记录）-> 2：行带 GUID 与进程名，VmTimeouts 自增");
  Check(RkgPvErCulpritAttr(0u, 2u, 1u) == 0u, "肇事组（工作者进程自己）-> 0：不是来宾进程，按宿主处理");
  Check(RkgPvErCulpritAttr(0u, 3u, 1u) == 2u, "肇事组（两位都置，有记录）-> 2");
  Check(RkgPvErCulpritAttr(1u, 0u, 0u) == 0u, "无辜组（aborted）-> 0：不是肇事组，行原样");
  Check(RkgPvErCulpritAttr(1u, 1u, 1u) == 0u, "无辜组（aborted，来宾且有记录）-> 0：后缀只跟肇事行");

  // 板上实际收到的两个进程标志（同一来源）进引擎复位的口径：来宾 flags 0x6 的肇事组 + 有记录 -> 2；
  // 工作者进程 flags 0x8 的组 -> 0。
  memset(&C, 0, sizeof(C));
  C.U.Value = 0x6u;
  Check(RkgPvErCulpritAttr(0u, RkgPvProcessClass(C.U.B.VirtualMachineProcess, 0u), 1u) == 2u,
        "板上来宾 flags 0x6 的肇事组 + 有记录 -> 归属 2 [板上: 13e-klog-hang-all.txt]");
  C.U.Value = 0x8u;
  Check(RkgPvErCulpritAttr(0u, RkgPvProcessClass(0u, C.U.B.VirtualMachineWorkerProcess), 1u) == 0u,
        "板上工作者进程 flags 0x8 的组 -> 归属 0（行原样）");
}

// =====================================================================================================================
// VRT-KPV-FAULT attr-text（归属后缀的文字）：vmpolicy.h 的 RkgPvAttrText，paging.c 的 RkgProcessVmAttrFormat 调它，
//   作业超时、页错误、整机超时恢复、引擎复位在槽与离槽五处日志行各只有一条 GpuLog，后缀以 %s 拼进去；硬件调度节点的
//   页错误行与软件调度下没有上报的页错误行带同一个后缀：宿主进程的这两行与不带后缀的格式串逐字相同。
//   覆盖三种 Attr、名字长度 0 与最大长度（64，超过的部分不写）、缓冲恰好够与差一个字节。另把五处的行按"原三条
//   格式串"与"现行一条格式串 + 后缀"各展开一次逐字比较（主机上 %wZ 换成 %s，名字取 ASCII）：宿主进程（Attr 0）
//   的行逐字不变，另两种形态也与现行相同。
//   输入来源：GUID 用板上那台虚拟机的形态（8-4-4-4-12 位），进程名用开发板实测的来宾进程名
//   \Device\HarddiskVolume3\rktest\kmtsmoke-arm64.exe（49 个字符）。
// =====================================================================================================================

// GUID 的 16 字节原样（Data1 = 0x8f3c1a2b、Data2 = 0x4d5e、Data3 = 0x6f70，Data4 = 81 92 a3 b4 c5 d6 e7 f8；小端）
static const uint8_t kAtGuid[16] = { 0x2Bu, 0x1Au, 0x3Cu, 0x8Fu, 0x5Eu, 0x4Du, 0x70u, 0x6Fu,
                                     0x81u, 0x92u, 0xA3u, 0xB4u, 0xC5u, 0xD6u, 0xE7u, 0xF8u };
#define AT_GUID_TEXT  "8f3c1a2b-4d5e-6f70-8192-a3b4c5d6e7f8"
#define AT_NAME       "\\Device\\HarddiskVolume3\\rktest\\kmtsmoke-arm64.exe"

// 原三条格式串在主机上的展开：Attr 0 / 1 / 2 各一条，%wZ 换成 %s、GUID 的 11 个参数换成一个 %s
static void
AtOldLine (char *Out, size_t Cb, int Which, uint32_t Attr, uint32_t Count)
{
  const char *G = AT_GUID_TEXT;
  const char *N = AT_NAME;

  switch (Which) {
  case 0:    // 作业超时
    if (Attr == 0u) {
      snprintf(Out, Cb, "sched: job timeout: group %u %s queue %lu seqno %llu..%llu, extract %llx insert %llx, blocked reason %lu "
               "scoreboards %08lx, idle %02lx blocked %02lx, waited %llu ms, suspends %lu, deadline %llu (100 ns); killing the group",
               0x1003u, "CSG 2", 1ul, 40ull, 42ull, 0x100ull, 0x180ull, 4ul, 0x3ul, 0x1ul, 0x2ul, 2500ull, 1ul, 123456ull);
    } else if (Attr == 1u) {
      snprintf(Out, Cb, "sched: job timeout: group %u %s queue %lu seqno %llu..%llu, extract %llx insert %llx, blocked reason %lu "
               "scoreboards %08lx, idle %02lx blocked %02lx, waited %llu ms, suspends %lu, deadline %llu (100 ns); killing the group, "
               "vm unknown", 0x1003u, "CSG 2", 1ul, 40ull, 42ull, 0x100ull, 0x180ull, 4ul, 0x3ul, 0x1ul, 0x2ul, 2500ull, 1ul, 123456ull);
    } else {
      snprintf(Out, Cb, "sched: job timeout: group %u %s queue %lu seqno %llu..%llu, extract %llx insert %llx, blocked reason %lu "
               "scoreboards %08lx, idle %02lx blocked %02lx, waited %llu ms, suspends %lu, deadline %llu (100 ns); killing the group, "
               "vm %s (%s) timeouts %lu", 0x1003u, "CSG 2", 1ul, 40ull, 42ull, 0x100ull, 0x180ull, 4ul, 0x3ul, 0x1ul, 0x2ul, 2500ull,
               1ul, 123456ull, G, N, (unsigned long)Count);
    }
    break;
  case 1:    // 页错误
    if (Attr == 0u) {
      snprintf(Out, Cb, "pagefault: page fault AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) fence %u level %lu "
               "process %p: %s", 3ul, 7ul, 0x5000ull, 0x10C1u, 0xC1ul, 1ul, 77u, 3ul, (void *)0x1234, "tail");
    } else if (Attr == 1u) {
      snprintf(Out, Cb, "pagefault: page fault AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) fence %u level %lu "
               "process %p, vm unknown: %s", 3ul, 7ul, 0x5000ull, 0x10C1u, 0xC1ul, 1ul, 77u, 3ul, (void *)0x1234, "tail");
    } else {
      snprintf(Out, Cb, "pagefault: page fault AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) fence %u level %lu "
               "process %p, vm %s (%s) faults %lu: %s", 3ul, 7ul, 0x5000ull, 0x10C1u, 0xC1ul, 1ul, 77u, 3ul, (void *)0x1234, G, N,
               (unsigned long)Count, "tail");
    }
    break;
  case 2:    // 整机超时恢复
    if (Attr == 0u) {
      snprintf(Out, Cb, "tdr: ResetFromTimeout done in %llu us (stage %u, failed %u, hard reset %u): groups terminated, in-flight "
               "work failed, GPU reset and firmware reloaded, scheduling waits for RestartFromTimeout", 9000ull, 7u, 0u, 0u);
    } else if (Attr == 1u) {
      snprintf(Out, Cb, "tdr: ResetFromTimeout done in %llu us (stage %u, failed %u, hard reset %u): groups terminated, in-flight "
               "work failed, GPU reset and firmware reloaded, scheduling waits for RestartFromTimeout, vm unknown", 9000ull, 7u, 0u, 0u);
    } else {
      snprintf(Out, Cb, "tdr: ResetFromTimeout done in %llu us (stage %u, failed %u, hard reset %u): groups terminated, in-flight "
               "work failed, GPU reset and firmware reloaded, scheduling waits for RestartFromTimeout, vm "
               "%s (%s)", 9000ull, 7u, 0u, 0u, G, N);
    }
    break;
  case 3:    // 引擎复位在槽
    if (Attr == 0u) {
      snprintf(Out, Cb, "sched: engine-reset group %u CSG %ld: %s (in-flight %u, held %lu, terminate %u)", 0x1004u, 1l, "culprit",
               2u, 0ul, 1u);
    } else if (Attr == 1u) {
      snprintf(Out, Cb, "sched: engine-reset group %u CSG %ld: culprit (in-flight %u, held %lu, terminate %u), vm unknown", 0x1004u,
               1l, 2u, 0ul, 1u);
    } else {
      snprintf(Out, Cb, "sched: engine-reset group %u CSG %ld: culprit (in-flight %u, held %lu, terminate %u), "
               "vm %s (%s) timeouts %lu", 0x1004u, 1l, 2u, 0ul, 1u, G, N, (unsigned long)Count);
    }
    break;
  default:   // 引擎复位离槽
    if (Attr == 0u) {
      snprintf(Out, Cb, "sched: engine-reset group %u off slot (was %s): %s (in-flight %u, held %lu, terminate 0)", 0x1005u,
               "suspended", "culprit", 0u, 1ul);
    } else if (Attr == 1u) {
      snprintf(Out, Cb, "sched: engine-reset group %u off slot (was %s): culprit (in-flight %u, held %lu, terminate 0), "
               "vm unknown", 0x1005u, "suspended", 0u, 1ul);
    } else {
      snprintf(Out, Cb, "sched: engine-reset group %u off slot (was %s): culprit (in-flight %u, held %lu, terminate 0), "
               "vm %s (%s) timeouts %lu", 0x1005u, "suspended", 0u, 1ul, G, N, (unsigned long)Count);
    }
    break;
  }
}

// 后加后缀的两行（硬件调度节点的页错误行、软件调度下没有上报的页错误行）：Suffix 为 NULL 时是加后缀之前的格式串，
// 否则是驱动现在的格式串，后缀以 %s 拼在 process %p 之后
static void
AtFaultLine (char *Out, size_t Cb, int Which, const char *Suffix)
{
  const char *S = (Suffix != NULL) ? Suffix : "";

  if (Which == 0) {
    if (Suffix == NULL) {
      snprintf(Out, Cb, "pagefault: HWQUEUE_PAGE_FAULTED AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) progress "
               "fence %llu rt hw queue %p hw context %p%s%s process %p", 3ul, 7ul, 0x5000ull, 0x10C1u, 0xC1ul, 1ul, 12ull,
               (void *)0x2000, (void *)0, "", "", (void *)0x1234);
    } else {
      snprintf(Out, Cb, "pagefault: HWQUEUE_PAGE_FAULTED AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) progress "
               "fence %llu rt hw queue %p hw context %p%s%s process %p%s", 3ul, 7ul, 0x5000ull, 0x10C1u, 0xC1ul, 1ul, 12ull,
               (void *)0x2000, (void *)0, "", "", (void *)0x1234, S);
    }
  } else {
    if (Suffix == NULL) {
      snprintf(Out, Cb, "pagefault: DMA_PAGE_FAULTED AS%lu vm %lu va %llx status %08x flags 0x%lx process %p not reported: no "
               "faulting job in flight (#%ld)", 3ul, 7ul, 0x5000ull, 0x10C1u, 0x1ul, (void *)0x1234, 2l);
    } else {
      snprintf(Out, Cb, "pagefault: DMA_PAGE_FAULTED AS%lu vm %lu va %llx status %08x flags 0x%lx process %p%s not reported: no "
               "faulting job in flight (#%ld)", 3ul, 7ul, 0x5000ull, 0x10C1u, 0x1ul, (void *)0x1234, S, 2l);
    }
  }
}

// 改后的一条格式串 + 后缀
static void
AtNewLine (char *Out, size_t Cb, int Which, const char *S)
{
  switch (Which) {
  case 0:
    snprintf(Out, Cb, "sched: job timeout: group %u %s queue %lu seqno %llu..%llu, extract %llx insert %llx, blocked reason %lu "
             "scoreboards %08lx, idle %02lx blocked %02lx, waited %llu ms, suspends %lu, deadline %llu (100 ns); killing the group%s",
             0x1003u, "CSG 2", 1ul, 40ull, 42ull, 0x100ull, 0x180ull, 4ul, 0x3ul, 0x1ul, 0x2ul, 2500ull, 1ul, 123456ull, S);
    break;
  case 1:
    snprintf(Out, Cb, "pagefault: page fault AS%lu vm %lu va %llx status %08x (exception 0x%02lx access %lu) fence %u level %lu "
             "process %p%s: %s", 3ul, 7ul, 0x5000ull, 0x10C1u, 0xC1ul, 1ul, 77u, 3ul, (void *)0x1234, S, "tail");
    break;
  case 2:
    snprintf(Out, Cb, "tdr: ResetFromTimeout done in %llu us (stage %u, failed %u, hard reset %u): groups terminated, in-flight "
             "work failed, GPU reset and firmware reloaded, scheduling waits for RestartFromTimeout%s", 9000ull, 7u, 0u, 0u, S);
    break;
  case 3:
    snprintf(Out, Cb, "sched: engine-reset group %u CSG %ld: %s (in-flight %u, held %lu, terminate %u)%s", 0x1004u, 1l, "culprit",
             2u, 0ul, 1u, S);
    break;
  default:
    snprintf(Out, Cb, "sched: engine-reset group %u off slot (was %s): %s (in-flight %u, held %lu, terminate 0)%s", 0x1005u,
             "suspended", "culprit", 0u, 1ul, S);
    break;
  }
}

void
TestAttrText (void)
{
  static const char *const kWhat[5] = { "作业超时", "页错误", "整机超时恢复", "引擎复位在槽", "引擎复位离槽" };
  static const char *const kWord[5] = { "timeouts", "faults", NULL, "timeouts", "timeouts" };
  uint16_t Name[RKG_PV_NAME_CHARS + 8];
  char     Buf[RKG_PV_ATTR_TEXT_MAX];
  char     Old[600];
  char     New[600];
  char     Want[200];
  char     Zs[RKG_PV_NAME_CHARS + 1u];
  uint32_t NameChars;
  uint32_t Attr;
  uint32_t I;
  size_t   Len;
  int      W;

  Section("VRT-KPV-FAULT attr-text");

  PvNameFromAscii(AT_NAME, Name, sizeof(Name) / sizeof(Name[0]));
  NameChars = (uint32_t)strlen(AT_NAME);

  // 三种形态
  Check(RkgPvAttrText(Buf, sizeof(Buf), 0u, kAtGuid, Name, NameChars, "faults", 3u) == 1u && Buf[0] == '\0',
        "Attr 0（宿主进程）-> 空串");
  Check(RkgPvAttrText(Buf, sizeof(Buf), 1u, kAtGuid, Name, NameChars, "faults", 3u) == 1u && strcmp(Buf, ", vm unknown") == 0,
        "Attr 1 -> \", vm unknown\"");
  Check(RkgPvAttrText(Buf, sizeof(Buf), 2u, kAtGuid, Name, NameChars, "faults", 3u) == 1u &&
        strcmp(Buf, ", vm " AT_GUID_TEXT " (" AT_NAME ") faults 3") == 0, "Attr 2 + 计数词 -> GUID、名字与 faults 3");
  Check(RkgPvAttrText(Buf, sizeof(Buf), 2u, kAtGuid, Name, NameChars, NULL, 3u) == 1u &&
        strcmp(Buf, ", vm " AT_GUID_TEXT " (" AT_NAME ")") == 0, "Attr 2 不带计数词（整机超时恢复）-> 没有计数");
  Check(RkgPvAttrText(Buf, sizeof(Buf), 3u, kAtGuid, Name, NameChars, "faults", 3u) == 1u && Buf[0] == '\0',
        "未定义的 Attr 3 -> 空串（不写半个后缀）");
  // 名字长度 0：写 (none)
  Check(RkgPvAttrText(Buf, sizeof(Buf), 2u, kAtGuid, Name, 0u, "timeouts", 0u) == 1u &&
        strcmp(Buf, ", vm " AT_GUID_TEXT " ((none)) timeouts 0") == 0, "名字长度 0 -> (none)，计数 0 照写");
  // 最大长度：64 个字符全写；超过 64 的部分不写
  for (I = 0u; I < RKG_PV_NAME_CHARS + 8u; I++) {
    Name[I] = (uint16_t)'z';
  }
  memset(Zs, 'z', sizeof(Zs) - 1u);
  Zs[sizeof(Zs) - 1u] = 0;
  W = snprintf(Want, sizeof(Want), ", vm " AT_GUID_TEXT " (%s) timeouts 4294967295", Zs);
  Check(W > 0 && RkgPvAttrText(Buf, sizeof(Buf), 2u, kAtGuid, Name, RKG_PV_NAME_CHARS, "timeouts", 0xFFFFFFFFu) == 1u &&
        strcmp(Buf, Want) == 0, "名字 64 个字符 + 计数 4294967295（最长的后缀）-> 全写，长度 %u", (uint32_t)strlen(Want));
  Check(RkgPvAttrText(Buf, sizeof(Buf), 2u, kAtGuid, Name, RKG_PV_NAME_CHARS + 8u, "timeouts", 0xFFFFFFFFu) == 1u &&
        strcmp(Buf, Want) == 0, "名字 72 个字符 -> 只写前 64 个");
  Check(strlen(Want) + 1u <= RKG_PV_ATTR_TEXT_MAX, "最长的后缀加 NUL 不超过 RKG_PV_ATTR_TEXT_MAX（%u 字节）",
        (uint32_t)RKG_PV_ATTR_TEXT_MAX);
  // 缓冲恰好够与差一个字节
  Len = strlen(Want);
  Check(RkgPvAttrText(Buf, (uint32_t)(Len + 1u), 2u, kAtGuid, Name, RKG_PV_NAME_CHARS, "timeouts", 0xFFFFFFFFu) == 1u &&
        strcmp(Buf, Want) == 0, "缓冲恰好是长度加 1 -> 写下");
  Check(RkgPvAttrText(Buf, (uint32_t)Len, 2u, kAtGuid, Name, RKG_PV_NAME_CHARS, "timeouts", 0xFFFFFFFFu) == 0u && Buf[0] == '\0',
        "缓冲差一个字节 -> 回 0，空串（不写半个后缀）");
  Check(RkgPvAttrText(Buf, 1u, 0u, kAtGuid, Name, 0u, NULL, 0u) == 1u && Buf[0] == '\0', "Attr 0 + 1 字节缓冲 -> 空串，写下");
  Check(RkgPvAttrText(Buf, 1u, 1u, kAtGuid, Name, 0u, NULL, 0u) == 0u && Buf[0] == '\0', "Attr 1 + 1 字节缓冲 -> 回 0，空串");
  Check(RkgPvAttrText(Buf, 0u, 0u, kAtGuid, Name, 0u, NULL, 0u) == 0u, "缓冲 0 字节 -> 回 0，不写");
  // 非 ASCII 与控制字符写 '?'
  Name[0] = 0x4E2Du;
  Name[1] = 0x0009u;
  Name[2] = (uint16_t)'a';
  Check(RkgPvAttrText(Buf, sizeof(Buf), 2u, kAtGuid, Name, 3u, NULL, 0u) == 1u && strcmp(Buf, ", vm " AT_GUID_TEXT " (??a)") == 0,
        "非 ASCII 与控制字符 -> '?'");

  // 五处日志行：改前三条格式串与改后一条格式串 + 后缀，三种形态逐字相同
  PvNameFromAscii(AT_NAME, Name, sizeof(Name) / sizeof(Name[0]));
  for (I = 0u; I < 5u; I++) {
    for (Attr = 0u; Attr <= 2u; Attr++) {
      (void)RkgPvAttrText(Buf, sizeof(Buf), Attr, kAtGuid, Name, NameChars, kWord[I], 5u);
      AtOldLine(Old, sizeof(Old), (int)I, Attr, 5u);
      AtNewLine(New, sizeof(New), (int)I, Buf);
      Check(strcmp(Old, New) == 0, "%s的行，Attr %u：改前与改后逐字相同", kWhat[I], Attr);
    }
  }
  // 后加后缀的两行：宿主进程（Attr 0）逐字不变；判不出与判出时后缀紧跟在 process %p 之后
  for (I = 0u; I < 2u; I++) {
    static const char *const kFault[2] = { "HWQUEUE_PAGE_FAULTED", "没有上报的 DMA_PAGE_FAULTED" };

    for (Attr = 0u; Attr <= 2u; Attr++) {
      (void)RkgPvAttrText(Buf, sizeof(Buf), Attr, kAtGuid, Name, NameChars, "faults", 5u);
      AtFaultLine(New, sizeof(New), (int)I, Buf);
      if (Attr == 0u) {
        AtFaultLine(Old, sizeof(Old), (int)I, NULL);
        Check(strcmp(Old, New) == 0, "%s 的行，Attr 0：与加后缀之前逐字相同", kFault[I]);
      } else {
        AtFaultLine(Old, sizeof(Old), (int)I, (Attr == 1u) ? ", vm unknown" : ", vm " AT_GUID_TEXT " (" AT_NAME ") faults 5");
        Check(strcmp(Old, New) == 0, "%s 的行，Attr %u：后缀紧跟在 process %%p 之后", kFault[I], Attr);
      }
    }
  }
}

// =====================================================================================================================
// VRT-KPV-FAULT vm-cleanup（虚拟机退出清理）：vmpolicy.h 两个纯函数的单测。
//   RkgPvVmGroupAction 是整组清理"收不收"的判定：group.c 的 RkgGroupsOfVmTerminate 扫描用它逐组判，KillLocked 的
//   终止计数用它核对"活状态才计"（Destroyed 传 0，见 group.c 的注释）；RkgPvVmCleanupSummaryEmit 是汇总行
//   "写不写"的判定（paging.c 的 RkgProcessRelease 用）。
//   输入来源：组状态值按 render.h 的 RKG_GROUP_*（CREATED 0 / ACTIVE 1 / TERMINATED 2 / DEAD 3 / SUSPENDED 4）
//   板上进程标志（工作者 flags 0x8、来宾 flags 0x6）
//   单测覆盖的"组在槽上与不在槽上 ×
//   有无在途作业"两维按全矩阵输入：判定对这两维不敏感（在槽与否、有无在途作业都收，在途作业带错完成，
//   见 vmpolicy.h 函数注释），矩阵里逐项断言与两维全 0 的结论相同。
// =====================================================================================================================

void
TestVmCleanup (void)
{
  uint32_t Destroyed, State, OnSlot, InFlight;

  Section("VRT-KPV-FAULT vm-cleanup");

  // 收不收的全矩阵：Destroyed 0/1 × 状态 0..4 × 在槽 0/1 × 在途 0/1 = 40 组。
  // 期望：未终止过（Destroyed 0）的活状态（CREATED/ACTIVE/SUSPENDED）一律收；已 Destroyed 与
  // TERMINATED/DEAD 一律跳过；在槽与在途两维不改变结论。
  for (Destroyed = 0; Destroyed <= 1; Destroyed++) {
    for (State = 0; State <= 4; State++) {
      for (OnSlot = 0; OnSlot <= 1; OnSlot++) {
        for (InFlight = 0; InFlight <= 1; InFlight++) {
          uint32_t Want = (Destroyed != 0u || State == 2u || State == 3u) ? 0u : 1u;
          uint32_t Got = RkgPvVmGroupAction(Destroyed, State, OnSlot, InFlight);

          Check(Got == Want, "Destroyed %u state %u on-slot %u in-flight %u -> %u（期望 %u）",
                Destroyed, State, OnSlot, InFlight, Got, Want);
          Check(Got == RkgPvVmGroupAction(Destroyed, State, 0u, 0u),
                "在槽/在途不改变结论：state %u on-slot %u in-flight %u", State, OnSlot, InFlight);
        }
      }
    }
  }

  // 汇总行"写不写"全矩阵：只有工作者进程 + 有记录 + 没写过 = 写。
  {
    uint32_t W, R, D;

    for (W = 0; W <= 1; W++) {
      for (R = 0; R <= 1; R++) {
        for (D = 0; D <= 1; D++) {
          Check(RkgPvVmCleanupSummaryEmit(W, R, D) == ((W != 0u && R != 0u && D == 0u) ? 1u : 0u),
                "汇总行判定：worker %u recorded %u done %u", W, R, D);
        }
      }
    }
  }

  // 板上实际收到的两个进程标志进"销毁路径按哪类清理走"的口径（内核侧 RkgDxgkDestroyProcess 按
  // RkgPvProcessClass 分流：分类 2 走工作者清理，分类 1/3 走来宾清理，0 不进清理路径）。
  {
    PV_CPFLAGS C;

    memset(&C, 0, sizeof(C));
    C.U.Value = 0x8u;   // 工作者进程
    Check(RkgPvProcessClass(0u, C.U.B.VirtualMachineWorkerProcess) == 2u,
          "板上工作者进程 flags 0x8 -> 分类 2（销毁时走工作者清理）");
    C.U.Value = 0x6u;   // 来宾进程（GdiProcess + VirtualMachineProcess）
    Check(RkgPvProcessClass(C.U.B.VirtualMachineProcess, 0u) == 1u,
          "板上来宾进程 flags 0x6 -> 分类 1（销毁时走整组清理并从工作者对象摘链）");
    Check(RkgPvProcessClass(0u, 0u) == 0u, "宿主进程分类 0 -> 不进清理路径，行为与起点相同");
  }
}

// =====================================================================================================================
// VRT-KPV-FAULT vm-lifetime（来宾与工作者进程对象的生存期）：vmpolicy.h 的 RkgPvVmLifeAction 与 RkgPvVmGroupTermKind。
//   内核对象在主机上构造不出，这里按 paging.c 的四处调用（登记、来宾销毁、工作者销毁、来宾最终释放）与 vm.c 的
//   引用规则（VM 持进程对象一个引用，VM 归零时放）写一个计数模型，按规则函数的返回值动作，逐步核对：
//   每个引用恰好放一次；工作者对象在最后一个来宾对象释放之后才归零；来宾 VM 的引用归零；没有对已归零对象的访问。
//   四种销毁次序：工作者先销毁；来宾先销毁；工作者清理时来宾正在销毁（来宾 magic 已是 DEAD、还没摘链）；工作者在锁内
//   取完快照（来宾 VM 的临时引用）之后、终止组之前，来宾在另一线程走完销毁，临时引用成为来宾 VM 的最后一个引用，
//   来宾对象与登记引用在工作者线程上放掉。工作者清理按 paging.c 的 RkgPvVmWorkerCleanup 分成"锁内快照"与"锁外终止
//   并放临时引用"两步，交错落在两步之间。
//   输入来源：板上一台虚拟机同时有多个来宾进程，强制关机时清理行写 guest processes destroyed 6
//   模型里用两个来宾。系统销毁两类进程的
//   先后没有文档依据（fault-cleanup/design.md"系统的销毁顺序"），所以两种先后与交错的一种都跑。
// =====================================================================================================================

typedef struct _LT_OBJ {
  int Ref;          // 进程对象引用（RKG_PROCESS.Ref）
  int VmRef;        // 该进程 VM 的引用（RKG_VM 的引用；VM 归零时放进程对象的一个引用）
  int Live;         // Magic 是活值（DestroyProcess 之前）
  int Linked;       // 在工作者对象的 VmGuestList 上
  int Registered;   // VmWorker 非 NULL
  int Released;     // 进程对象已释放（RkgProcessRelease 跑过）
  int WorkerPuts;   // 放登记引用的次数（应恰好等于登记次数）
  int TermGroups;   // 组被终止的次数（同一组由 Destroyed 守卫只收一次，这里只核"至少一次"）
  int Bad;          // 对已释放对象的访问次数
} LT_OBJ;

typedef struct _LT_WORLD {
  LT_OBJ W;
  LT_OBJ G[2];
  int    GuestsGone;     // VmGuestsGone
  int    WorkerFreedAfterGuests;   // 工作者释放时两个来宾都已释放
} LT_WORLD;

static void LtProcPut (LT_WORLD *X, LT_OBJ *O);

// VM 引用：归零时放进程对象的一个引用（vm.c 的 RkgVmRelease）
static void
LtVmPut (LT_WORLD *X, LT_OBJ *O)
{
  if (O->Released) {
    O->Bad++;
    return;
  }
  if (--O->VmRef == 0) {
    LtProcPut(X, O);
  }
}

// 进程对象引用：归零时 RkgProcessRelease——来宾放登记引用（GUEST_RELEASE）
static void
LtProcPut (LT_WORLD *X, LT_OBJ *O)
{
  if (O->Released) {
    O->Bad++;
    return;
  }
  if (--O->Ref != 0) {
    return;
  }
  O->Released = 1;
  if (O == &X->W) {
    X->WorkerFreedAfterGuests = (X->G[0].Released && X->G[1].Released) ? 1 : 0;
    return;
  }
  if ((RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_RELEASE, (uint32_t)O->Registered, 0u, 0u) & RKG_PV_LIFE_A_WORKER_PUT) != 0u) {
    O->WorkerPuts++;
    LtProcPut(X, &X->W);
  }
}

static void
LtInit (LT_WORLD *X)
{
  int      I;
  uint32_t Act;

  memset(X, 0, sizeof(*X));
  X->W.Ref = 1;      // 工作者自己的 VM 持一个
  X->W.VmRef = 1;    // 工作者进程持自己的 VM
  X->W.Live = 1;
  for (I = 0; I < 2; I++) {
    X->G[I].Ref = 1;
    X->G[I].VmRef = 1;
    X->G[I].Live = 1;
    Act = RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_REGISTER, 0u, 0u, (uint32_t)X->W.Live);
    if ((Act & RKG_PV_LIFE_A_LINK) != 0u) {
      X->G[I].Linked = 1;
      X->G[I].Registered = 1;
    }
    if ((Act & RKG_PV_LIFE_A_WORKER_GET) != 0u) {
      X->W.Ref++;
    }
  }
}

// 工作者 DestroyProcess 的第一步：Magic 置 DEAD，在 ProcessLock 内扫链，对仍登记、还活着的来宾取 VM 临时引用记进
// 快照 Snap[]（RkgPvVmWorkerCleanup 的锁内一段）
static void
LtWorkerSnap (LT_WORLD *X, uint32_t Snap[2])
{
  int I;

  X->W.Live = 0;
  for (I = 0; I < 2; I++) {
    uint32_t Act;

    Snap[I] = 0u;
    if (!X->G[I].Linked) {
      continue;
    }
    Act = RkgPvVmLifeAction(RKG_PV_LIFE_WORKER_CLEANUP, 1u, (uint32_t)X->G[I].Live, 0u);
    if ((Act & RKG_PV_LIFE_A_GUEST_VM_TEMP) != 0u) {
      X->G[I].VmRef++;
      Snap[I] = Act;
    }
    if ((Act & (RKG_PV_LIFE_A_UNLINK | RKG_PV_LIFE_A_WORKER_PUT)) != 0u) {
      X->W.Bad++;    // 工作者清理不得摘来宾的链、不得放来宾的引用
    }
  }
}

// 第二步（锁外）：按快照终止组、放临时引用（可能是来宾 VM 的最后一个），最后放工作者自己的 VM
static void
LtWorkerFinish (LT_WORLD *X, const uint32_t Snap[2])
{
  int I;

  for (I = 0; I < 2; I++) {
    if ((Snap[I] & RKG_PV_LIFE_A_TERM_GROUPS) != 0u) {
      X->G[I].TermGroups++;
    }
    if ((Snap[I] & RKG_PV_LIFE_A_GUEST_VM_TEMP) != 0u) {
      LtVmPut(X, &X->G[I]);
    }
  }
  LtVmPut(X, &X->W);
}

// 两步之间没有交错的工作者销毁
static void
LtWorkerDestroy (LT_WORLD *X)
{
  uint32_t Snap[2];

  LtWorkerSnap(X, Snap);
  LtWorkerFinish(X, Snap);
}

// 来宾 DestroyProcess 的前半（Magic 置 DEAD）与后半（终止组、摘链、放进程持的 VM）分开，交错次序用得到
static void
LtGuestDestroyBegin (LT_WORLD *X, int I)
{
  X->G[I].Live = 0;
}

static void
LtGuestDestroyEnd (LT_WORLD *X, int I)
{
  uint32_t Act = RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_DESTROY, (uint32_t)X->G[I].Registered, 0u, 0u);

  if (X->G[I].Registered && X->W.Released) {
    X->W.Bad++;      // 来宾持登记引用期间工作者对象不得已释放
  }
  if ((Act & RKG_PV_LIFE_A_TERM_GROUPS) != 0u) {
    X->G[I].TermGroups++;
  }
  if ((Act & RKG_PV_LIFE_A_UNLINK) != 0u && X->G[I].Linked) {
    X->G[I].Linked = 0;
    X->GuestsGone++;
  }
  if ((Act & RKG_PV_LIFE_A_WORKER_PUT) != 0u) {
    X->W.Bad++;      // 来宾销毁不放登记引用（归最终释放）
  }
  LtVmPut(X, &X->G[I]);
}

static void
LtCheckEnd (const LT_WORLD *X, const char *What)
{
  int I;

  Check(X->W.Released == 1 && X->W.Ref == 0 && X->W.Bad == 0, "%s：工作者对象归零释放一次，没有对已释放对象的访问", What);
  Check(X->WorkerFreedAfterGuests == 1, "%s：工作者对象在最后一个来宾对象释放之后才释放", What);
  for (I = 0; I < 2; I++) {
    Check(X->G[I].Released == 1 && X->G[I].Ref == 0 && X->G[I].VmRef == 0 && X->G[I].Bad == 0,
          "%s：来宾 %d 的进程对象与 VM 引用都归零", What, I);
    Check(X->G[I].WorkerPuts == 1, "%s：来宾 %d 的登记引用恰好放一次", What, I);
    Check(X->G[I].TermGroups >= 1 && X->G[I].Linked == 0, "%s：来宾 %d 的组被终止过、已摘链", What, I);
  }
  Check(X->GuestsGone == 2, "%s：销毁的来宾数 = 2（每个来宾在自己的销毁里计一次）", What);
}

void
TestVmLifetime (void)
{
  LT_WORLD X;
  uint32_t S;

  Section("VRT-KPV-FAULT vm-lifetime");

  // 规则函数逐事件：登记只在工作者活着时挂链取引用；工作者清理只终止活来宾的组；来宾销毁摘链不放引用；
  // 最终释放才放登记引用
  Check(RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_REGISTER, 0u, 0u, 1u) == (RKG_PV_LIFE_A_LINK | RKG_PV_LIFE_A_WORKER_GET),
        "登记：工作者活着 -> 挂链 + 取引用");
  Check(RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_REGISTER, 0u, 0u, 0u) == 0u, "登记：工作者已销毁 -> 不登记");
  Check(RkgPvVmLifeAction(RKG_PV_LIFE_WORKER_CLEANUP, 1u, 1u, 0u) ==
            (RKG_PV_LIFE_A_TERM_GROUPS | RKG_PV_LIFE_A_GUEST_VM_TEMP),
        "工作者清理：来宾活着 -> 取 VM 临时引用并终止组");
  Check(RkgPvVmLifeAction(RKG_PV_LIFE_WORKER_CLEANUP, 1u, 0u, 0u) == 0u, "工作者清理：来宾正在销毁 -> 不动它");
  Check(RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_DESTROY, 1u, 0u, 0u) == (RKG_PV_LIFE_A_UNLINK | RKG_PV_LIFE_A_TERM_GROUPS),
        "来宾销毁：登记过 -> 摘链 + 终止组，不放引用");
  Check(RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_DESTROY, 0u, 0u, 0u) == RKG_PV_LIFE_A_TERM_GROUPS,
        "来宾销毁：没登记 -> 只终止组");
  Check(RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_RELEASE, 1u, 0u, 0u) == RKG_PV_LIFE_A_WORKER_PUT, "来宾最终释放：登记过 -> 放登记引用");
  Check(RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_RELEASE, 0u, 0u, 0u) == 0u, "来宾最终释放：没登记 -> 不放");
  Check(RkgPvVmLifeAction(4u, 1u, 1u, 1u) == 0u, "未知事件 -> 不动作");
  // 工作者清理与来宾销毁的动作里都没有"放登记引用"：放的一方只有来宾最终释放
  for (S = 0u; S < 8u; S++) {
    Check((RkgPvVmLifeAction(RKG_PV_LIFE_WORKER_CLEANUP, S & 1u, (S >> 1) & 1u, (S >> 2) & 1u) &
           (RKG_PV_LIFE_A_WORKER_PUT | RKG_PV_LIFE_A_UNLINK)) == 0u &&
          (RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_DESTROY, S & 1u, (S >> 1) & 1u, (S >> 2) & 1u) & RKG_PV_LIFE_A_WORKER_PUT) == 0u,
          "输入组合 %u：工作者清理不摘链不放引用，来宾销毁不放引用", S);
  }

  // 次序 1：工作者先销毁（强制关机时系统先拆工作者），之后两个来宾依次销毁
  LtInit(&X);
  LtWorkerDestroy(&X);
  Check(X.W.Released == 0 && X.W.Ref == 2, "次序 1：工作者销毁之后对象仍在（两个来宾各持一个登记引用）");
  LtGuestDestroyBegin(&X, 0);
  LtGuestDestroyEnd(&X, 0);
  Check(X.W.Released == 0, "次序 1：第一个来宾释放之后工作者对象仍在");
  LtGuestDestroyBegin(&X, 1);
  LtGuestDestroyEnd(&X, 1);
  LtCheckEnd(&X, "次序 1（工作者先销毁）");

  // 次序 2：来宾先销毁，最后工作者
  LtInit(&X);
  LtGuestDestroyBegin(&X, 0);
  LtGuestDestroyEnd(&X, 0);
  LtGuestDestroyBegin(&X, 1);
  LtGuestDestroyEnd(&X, 1);
  Check(X.W.Released == 0 && X.W.Ref == 1, "次序 2：两个来宾都释放之后只剩工作者自己 VM 的引用");
  LtWorkerDestroy(&X);
  LtCheckEnd(&X, "次序 2（来宾先销毁）");

  // 次序 3：来宾 0 已进入销毁（magic DEAD、还没摘链）时工作者清理到来：清理跳过它，它自己收完
  LtInit(&X);
  LtGuestDestroyBegin(&X, 0);
  LtWorkerDestroy(&X);
  Check(X.G[0].TermGroups == 0 && X.G[1].TermGroups == 1, "次序 3：工作者清理跳过正在销毁的来宾 0，终止来宾 1 的组");
  LtGuestDestroyEnd(&X, 0);
  LtGuestDestroyBegin(&X, 1);
  LtGuestDestroyEnd(&X, 1);
  LtCheckEnd(&X, "次序 3（工作者清理时来宾正在销毁）");

  // 次序 4：工作者取完快照（两个来宾都活着，各取一个 VM 临时引用）之后，来宾 0 在另一线程走完销毁；工作者再终止组、
  // 放临时引用，这时临时引用是来宾 0 的 VM 的最后一个，来宾 0 的对象与登记引用在工作者线程上放掉
  {
    uint32_t Snap[2];

    LtInit(&X);
    LtWorkerSnap(&X, Snap);
    Check(Snap[0] != 0u && Snap[1] != 0u && X.G[0].VmRef == 2 && X.G[1].VmRef == 2,
          "次序 4：快照对两个活来宾各取一个 VM 临时引用");
    LtGuestDestroyBegin(&X, 0);
    LtGuestDestroyEnd(&X, 0);
    Check(X.G[0].Released == 0 && X.G[0].VmRef == 1 && X.W.Released == 0,
          "次序 4：来宾 0 销毁走完之后它的 VM 只剩临时引用，来宾对象与工作者对象都还在");
    LtWorkerFinish(&X, Snap);
    Check(X.G[0].Released == 1 && X.G[0].WorkerPuts == 1 && X.W.Released == 0 && X.W.Ref == 1,
          "次序 4：放临时引用时来宾 0 释放并放登记引用，工作者对象仍由来宾 1 持着");
    LtGuestDestroyBegin(&X, 1);
    LtGuestDestroyEnd(&X, 1);
    LtCheckEnd(&X, "次序 4（快照之后来宾走完销毁，临时引用是最后一个）");
  }

  // 组终止的计数分类：活状态才计，终止后仍在槽计入留槽；组状态按 render.h 的 RKG_GROUP_* 逐值输入
  for (S = 0u; S <= 4u; S++) {
    uint32_t Live = (S == 0u || S == 1u || S == 4u) ? 1u : 0u;

    Check(RkgPvVmGroupTermKind(S, 0u) == (Live ? RKG_PV_GROUP_TERM_DONE : RKG_PV_GROUP_TERM_NONE),
          "组状态 %u 终止后离槽 -> %u", S, Live ? RKG_PV_GROUP_TERM_DONE : RKG_PV_GROUP_TERM_NONE);
    Check(RkgPvVmGroupTermKind(S, 1u) == (Live ? RKG_PV_GROUP_TERM_LEFT : RKG_PV_GROUP_TERM_NONE),
          "组状态 %u 终止后仍在槽 -> %u", S, Live ? RKG_PV_GROUP_TERM_LEFT : RKG_PV_GROUP_TERM_NONE);
  }
}

// =====================================================================================================================
// KMD-UAPI-APRIV version-bytes（适配器私有信息 VERSION 子类型的载荷长度）：rk3588gpu_wddm.h 的 RkgpuQaiVersionBytes，
//   qai.c 的 RkgQaiUmdPrivate 按它决定回 176 字节（struct rkgpu_version 加 GPU 号、核掩码与适配器 LUID）、168 字节（到
//   核掩码为止）还是 152 字节。
//   输入来源：mesa 的 D3D12 用户态驱动给 172 字节的应答缓冲（20 字节头 + 152，载荷空间 152），kmod、D3D 用户态驱动、
//   gpudiag 与 kmtprobe 给 256 字节（载荷空间 236）[参考: mesa-r-d12a:src/panfrost/d3d12/d3d12_adapter.c:47-51]。
// =====================================================================================================================

void
TestQaiVersionBytes (void)
{
  Section("KMD-UAPI-APRIV version-bytes");

  Check(RKG_QAI_VERSION_BYTES_V1 == 152u && RKG_QAI_VERSION_BYTES_HW == 168u && RKG_QAI_VERSION_BYTES == 176u &&
        RKG_QAI_VERSION_HW_OFFSET == 152u && RKG_QAI_VERSION_LUID_OFFSET == 168u,
        "三种载荷长度 152 / 168 / 176，硬件事实在载荷偏移 152（应答缓冲偏移 172），LUID 在 168（应答缓冲偏移 188）");
  Check(sizeof(struct rkgpu_version) == RKG_QAI_VERSION_BYTES_V1 && sizeof(RKG_QAI_VERSION_OUT) == RKG_QAI_VERSION_BYTES &&
        offsetof(RKG_QAI_VERSION_OUT, hw) == RKG_QAI_VERSION_HW_OFFSET && offsetof(struct rkgpu_adapter_hw, shader_present) == 8u &&
        offsetof(RKG_QAI_VERSION_OUT, luid_low) == RKG_QAI_VERSION_LUID_OFFSET &&
        offsetof(RKG_QAI_VERSION_OUT, luid_high) == RKG_QAI_VERSION_LUID_OFFSET + 4u,
        "结构大小与偏移与常量一致：rkgpu_version 152、rkgpu_qai_version 176、hw 在 152、shader_present 在 hw 的 8、LUID 在 168 与 172");
  Check(RkgpuQaiVersionBytes(172u - RKG_QAI_PRIV_PAYLOAD_OFFSET) == 152u,
        "D3D12 用户态驱动的 172 字节缓冲（载荷空间 152）-> 只回 152 字节，PayloadSize 仍是它核对的 152");
  Check(RkgpuQaiVersionBytes(256u - RKG_QAI_PRIV_PAYLOAD_OFFSET) == 176u, "256 字节缓冲（载荷空间 236）-> 回 176 字节（含 LUID）");
  Check(RkgpuQaiVersionBytes(176u) == 176u && RkgpuQaiVersionBytes(175u) == 168u,
        "载荷空间恰好 176 -> 176；差 1 字节 -> 168（只认 168 的旧读者照旧得到 168）");
  Check(RkgpuQaiVersionBytes(168u) == 168u && RkgpuQaiVersionBytes(167u) == 152u, "载荷空间恰好 168 -> 168；差 1 字节 -> 152");
  Check(RKGPU_ADAPTER_HW_F_VALID == 1u && RKGPU_ADAPTER_HW_F_LUID == 2u,
        "hw.flags：bit0 = 硬件事实已读到，bit1 = LUID 是系统在 StartDevice 给的值");
  Check(RkgpuQaiVersionBytes(152u) == 152u && RkgpuQaiVersionBytes(151u) == 0u && RkgpuQaiVersionBytes(0u) == 0u,
        "载荷空间恰好 152 -> 152；不足 152 -> 0（驱动回 STATUS_BUFFER_TOO_SMALL）");
}

// =====================================================================================================================
// KMD-DIAG-DREP 诊断报告：支持表与 Control 的受理判定（header-only diagrep.h，driver/diagrep.c 用同一份）。
//   输入：两个类别位（0x1 Notifications、0x2 Progressions）与五组 Caps；类别按头文件把两个已知位与 Reserved 位
//   各喂一遍（0x0、0x3、0x4、0x80000000），类型按 Reserved 位喂一遍（0x4）。开发板实测：没有——现包不挂这两个
//   DDI，系统不调（docs/external/dxgkrnl/other.md 的"诊断与性能数据"）。
//   判据：Caps 全 0 时两组出参都是 0；PsrSw 只置非侵入 0x1、PsrHw 只置 0x2、SyncLock 只影响 Progressions；
//         全 1 时类别 1 的非侵入为 0x3、类别 2 为 0x1，侵入恒 0；请求不是"非侵入 ∪ 侵入"的子集、或类别非法时
//         回参数无效；请求为 0 一定受理。
// =====================================================================================================================
void
TestDiagrep (void)
{
  static const struct {
    uint32_t PsrSw;
    uint32_t PsrHw;
    uint32_t SyncLock;
    uint32_t Non[2];      // 类别 Notifications、Progressions 的非侵入出参；侵入两类恒 0
  } Rows[] = {
    { 0u, 0u, 0u, { 0x0u, 0x0u } },   // 本驱动的取值：三位都是 0
    { 1u, 0u, 0u, { 0x1u, 0x0u } },   // 只有 PSR 软件
    { 0u, 1u, 0u, { 0x2u, 0x0u } },   // 只有 PSR 硬件
    { 0u, 0u, 1u, { 0x0u, 0x1u } },   // 只有同步锁：Progressions 的位 0
    { 1u, 1u, 1u, { 0x3u, 0x1u } },   // 三位都置
    { 2u, 0u, 0u, { 0x1u, 0x0u } },   // 非 0 都按置位处理（开关的取值范围不限 0、1）
  };
  static const uint32_t BadCategory[] = { 0x0u, 0x3u, 0x4u, 0x80000000u };
  RKG_DIAG_REP_CAPS     Caps;
  RKG_DIAGREP_VERDICT   Verdict;
  uint32_t              Cat;
  uint32_t              Non;
  uint32_t              Invasive;
  uint32_t              Supported;
  unsigned              i;
  unsigned              c;

  Section("KMD-DIAG-DREP diag-report");

  // 1. 六组 Caps × 两个类别：非侵入出参与表一致，侵入恒 0
  for (i = 0; i < (unsigned)(sizeof(Rows) / sizeof(Rows[0])); i++) {
    Caps.PsrSw = Rows[i].PsrSw;
    Caps.PsrHw = Rows[i].PsrHw;
    Caps.SyncLock = Rows[i].SyncLock;
    for (c = 0; c < 2u; c++) {
      Cat = (c == 0u) ? RKG_DIAGREP_CAT_NOTIFICATIONS : RKG_DIAGREP_CAT_PROGRESSIONS;
      Non = 0xFFFFFFFFu;
      Invasive = 0xFFFFFFFFu;
      Verdict = RkgDiagRepSupport(Cat, &Caps, &Non, &Invasive);
      Check(Verdict == RKG_DIAGREP_OK && Non == Rows[i].Non[c] && Invasive == 0u,
            "Caps %u（psr_sw %u psr_hw %u sync_lock %u）类别 0x%x：非侵入 0x%x 侵入 0x%x", i, Rows[i].PsrSw,
            Rows[i].PsrHw, Rows[i].SyncLock, Cat, Non, Invasive);
    }
  }

  // 2. 类别非法：两个已知位以外的取值都回 RKG_DIAGREP_BAD_CATEGORY，两组出参不写（保持调用前的 0xFFFFFFFF，
  //    用于区分"没写"与"写了 0"）
  Caps.PsrSw = 1u;
  Caps.PsrHw = 1u;
  Caps.SyncLock = 1u;
  for (i = 0; i < (unsigned)(sizeof(BadCategory) / sizeof(BadCategory[0])); i++) {
    Non = 0xFFFFFFFFu;
    Invasive = 0xFFFFFFFFu;
    Verdict = RkgDiagRepSupport(BadCategory[i], &Caps, &Non, &Invasive);
    Check(Verdict == RKG_DIAGREP_BAD_CATEGORY && Non == 0xFFFFFFFFu && Invasive == 0xFFFFFFFFu,
          "类别 0x%x：参数无效，出参不写", BadCategory[i]);
    Check(RkgDiagRepCategoryIndex(BadCategory[i]) == -1, "类别 0x%x 没有下标", BadCategory[i]);
  }
  Check(RkgDiagRepCategoryIndex(RKG_DIAGREP_CAT_NOTIFICATIONS) == 0 &&
        RkgDiagRepCategoryIndex(RKG_DIAGREP_CAT_PROGRESSIONS) == 1,
        "两个已知类别的下标是 0（Notifications）与 1（Progressions）");

  // 3. Control：不支持任何类型时只受理 0；全支持时请求必须是支持集合的子集
  memset(&Caps, 0, sizeof(Caps));
  Verdict = RkgDiagRepControlVerdict(RKG_DIAGREP_CAT_NOTIFICATIONS, 0x0u, &Caps, &Supported);
  Check(Verdict == RKG_DIAGREP_OK && Supported == 0u, "不支持任何类型：请求 0 受理，支持集合 0");
  Verdict = RkgDiagRepControlVerdict(RKG_DIAGREP_CAT_NOTIFICATIONS, 0x1u, &Caps, &Supported);
  Check(Verdict == RKG_DIAGREP_NOT_SUBSET && Supported == 0u,
        "不支持任何类型：请求 0x1 是参数无效（不是子集），支持集合 0");
  Verdict = RkgDiagRepControlVerdict(RKG_DIAGREP_CAT_NOTIFICATIONS, 0x4u, &Caps, &Supported);
  Check(Verdict == RKG_DIAGREP_NOT_SUBSET, "不支持任何类型：请求 Reserved 位 0x4 是参数无效");

  Caps.PsrSw = 1u;
  Caps.PsrHw = 1u;
  Caps.SyncLock = 1u;
  Verdict = RkgDiagRepControlVerdict(RKG_DIAGREP_CAT_NOTIFICATIONS, 0x3u, &Caps, &Supported);
  Check(Verdict == RKG_DIAGREP_OK && Supported == 0x3u, "全支持：类别 1 请求 0x3 受理，支持集合 0x3");
  Verdict = RkgDiagRepControlVerdict(RKG_DIAGREP_CAT_NOTIFICATIONS, 0x4u, &Caps, &Supported);
  Check(Verdict == RKG_DIAGREP_NOT_SUBSET && Supported == 0x3u,
        "全支持：类别 1 请求 Reserved 位 0x4 是参数无效，支持集合 0x3");
  Verdict = RkgDiagRepControlVerdict(RKG_DIAGREP_CAT_NOTIFICATIONS, 0x80000000u, &Caps, &Supported);
  Check(Verdict == RKG_DIAGREP_NOT_SUBSET, "全支持：类别 1 请求最高位 0x80000000 是参数无效");
  Verdict = RkgDiagRepControlVerdict(RKG_DIAGREP_CAT_PROGRESSIONS, 0x1u, &Caps, &Supported);
  Check(Verdict == RKG_DIAGREP_OK && Supported == 0x1u, "全支持：类别 2 请求 0x1 受理，支持集合 0x1");
  Verdict = RkgDiagRepControlVerdict(RKG_DIAGREP_CAT_PROGRESSIONS, 0x2u, &Caps, &Supported);
  Check(Verdict == RKG_DIAGREP_NOT_SUBSET && Supported == 0x1u,
        "全支持：类别 2 请求 PSR 位 0x2 是参数无效（两类各自的类型位不通用）");
  for (i = 0; i < (unsigned)(sizeof(BadCategory) / sizeof(BadCategory[0])); i++) {
    Verdict = RkgDiagRepControlVerdict(BadCategory[i], 0x3u, &Caps, &Supported);
    Check(Verdict == RKG_DIAGREP_BAD_CATEGORY && Supported == 0u,
          "Control 类别 0x%x：参数无效（原因类别），支持集合不写", BadCategory[i]);
  }

  // 4. 原因名：日志与停止设备的计数行按这些英文名区分
  Check(strcmp(RkgDiagRepVerdictName(RKG_DIAGREP_BAD_CATEGORY), "category not exactly one known bit") == 0 &&
        strcmp(RkgDiagRepVerdictName(RKG_DIAGREP_NOT_SUBSET), "not a subset of the supported types") == 0 &&
        strcmp(RkgDiagRepVerdictName(RKG_DIAGREP_OK), "ok") == 0 &&
        strcmp(RkgDiagRepVerdictName((RKG_DIAGREP_VERDICT)0x7F), "?") == 0,
        "判定名：ok / category not exactly one known bit / not a subset of the supported types，越界回 ?");
  Check(strcmp(RkgDiagRepReasonName(RKG_DIAGREP_R_CATEGORY), "rejected_category") == 0 &&
        strcmp(RkgDiagRepReasonName(RKG_DIAGREP_R_SUBSET), "rejected_subset") == 0 &&
        strcmp(RkgDiagRepReasonName((uint32_t)RKG_DIAGREP_R_COUNT), "?") == 0,
        "拒绝原因名：rejected_category / rejected_subset，越界回 ?");
}

// =====================================================================================================================
// KMD-DIAG-DDIAG 接口判定：显示诊断接口的版本与大小（header-only dispdiag.h，dispout_diag.c 用同一份）。
//   输入：版本 0、1、2 乘大小 0、47、48、64 乘有没有显示上下文，共 24 格；接口缓冲为空另按大小 48 输入两遍
//   （有、没有显示上下文各一遍）。开发板实测的一组：版本 1、大小 48、有显示上下文，按原值输入一遍。
//   判据：没有显示上下文一律先回 NO_DISPLAY；版本不是 1 回 BAD_VERSION；大小小于 48 或缓冲为空回 BAD_BUFFER；
//         只有版本 1、大小不小于 48、缓冲非空且有显示上下文才回 OK（写回的 Size 恒为 48）。
// =====================================================================================================================
void
TestDispDiagIface (void)
{
  static const uint32_t Versions[] = { 0u, 1u, 2u };        // 0 = 未指定，1 = 本驱动回答的版本，2 = 更高的版本
  static const uint32_t Sizes[] = { 0u, 47u, 48u, 64u };    // 0 = 结构缺失，47 = 差一个字节，48 = 系统实测，64 = 更大的缓冲
  RKG_DISP_DIAG_IFACE_VERDICT Want;
  unsigned                    d;
  unsigned                    v;
  unsigned                    s;

  Section("KMD-DIAG-DDIAG interface");

  // 1. 有没有显示上下文 × 三个版本 × 四个大小逐格
  for (d = 0; d < 2u; d++) {
    for (v = 0; v < (unsigned)(sizeof(Versions) / sizeof(Versions[0])); v++) {
      for (s = 0; s < (unsigned)(sizeof(Sizes) / sizeof(Sizes[0])); s++) {
        Want = (d == 0u)                           ? RKG_DISP_DIAG_IFACE_NO_DISPLAY
               : (Versions[v] != 1u)               ? RKG_DISP_DIAG_IFACE_BAD_VERSION
               : (Sizes[s] < 48u)                  ? RKG_DISP_DIAG_IFACE_BAD_BUFFER
                                                   : RKG_DISP_DIAG_IFACE_OK;
        Check(RkgDispDiagIfaceVerdict(d, Versions[v], Sizes[s], 0u) == Want,
              "显示上下文 %u、版本 %u、大小 %u -> %s", d, Versions[v], Sizes[s],
              (Want == RKG_DISP_DIAG_IFACE_OK)            ? "ok"
              : (Want == RKG_DISP_DIAG_IFACE_NO_DISPLAY)  ? "no display"
              : (Want == RKG_DISP_DIAG_IFACE_BAD_VERSION) ? "bad version"
                                                          : "bad buffer");
      }
    }
  }

  // 2. 接口缓冲为空：有显示上下文、版本 1、大小 48 仍回 BAD_BUFFER；没有显示上下文时先回 NO_DISPLAY
  Check(RkgDispDiagIfaceVerdict(1u, 1u, 48u, 1u) == RKG_DISP_DIAG_IFACE_BAD_BUFFER,
        "缓冲为空：版本 1、大小 48 有显示上下文 -> bad buffer");
  Check(RkgDispDiagIfaceVerdict(0u, 1u, 48u, 1u) == RKG_DISP_DIAG_IFACE_NO_DISPLAY,
        "缓冲为空且没有显示上下文：先回 no display");

  // 3. 开发板实测：系统以版本 1、大小 48（0x30）查询，缓冲有效 -> 可以交出
  Check(RkgDispDiagIfaceVerdict(1u, 1u, 48u, 0u) == RKG_DISP_DIAG_IFACE_OK,
        "开发板实测 version 1 size 48 -> ok");
  Check(RKG_DISP_DIAG_IFACE_VERSION_1 == 1u && RKG_DISP_DIAG_IFACE_SIZE_V1 == 48u,
        "接口的版本常量 1、大小常量 48 与开发板实测一致");
}

// =====================================================================================================================
// DIAG-HWC hw-counters：Mali 硬件性能计数器的纯函数——样本布局（rk3588gpu_wddm.h 的 RkgpuHwcLayout、RkgpuHwcBlockOf）、
//   使能掩码（RkgpuHwcPhysMask、RkgpuHwcValueEnabled）、环形缓冲（RkgpuHwcRingCount、RkgpuHwcRingPlan），以及 csffw.h 的
//   性能计数器位与两个字段的编码。driver/iface.c 的 GpuHwcEnable、GpuHwcSample 与 tools/kmtprobe.c 的 hwcnt 用同一组函数。
//   真实输入：开发板实测 perfcnt_size 0x19、shader_present 0x50005、GPU_MEM_FEATURES 0x301（L2 切片 4）。
//   固件写的 perfcnt_insert 与 perfcnt_status 还没在开发板上取到过：环的位置按 32 位计数的取值范围输入
//   （0、回绕前后、超过环长、超过出参容量）；perfcnt_size 的固件部分、0 与非整块的取值同样各输入一遍。
// =====================================================================================================================

void
TestHwcCounters (void)
{
  const uint32_t   BoardPerfcntSize = 0x19u;                 // 开发板实测：第一次上板的 glb: 行
  const uint64_t   BoardShaderPresent = 0x50005ull;          // 开发板实测
  const uint32_t   BoardMemFeatures = 0x301u;                // 开发板实测：gpudiag regs 的 GPU_MEM_FEATURES
  const uint32_t   BoardL2 = ((BoardMemFeatures >> 8) & 0xFu) + 1u;
  rkgpu_hwc_layout L;
  uint32_t         Rc;
  uint32_t         Inst = 0;
  uint32_t         First = 0;
  uint32_t         Dropped = 0;
  uint32_t         N;
  uint32_t         I;
  int              Bad;
  int              Rows = 0;

  Section("DIAG-HWC hw-counters");

  // 本板的样本：0x19 × 256 = 6400 字节 = 25 块 = 1 前端 + 1 tiler + 4 L2 + 19 着色器核心块（shader_present 最高位 18）
  Check(BoardL2 == 4u, "[board] MEM_FEATURES 0x301 gives 4 L2 slices");
  Check(CSF_PRFCNT_SIZE_HW(BoardPerfcntSize) == 6400u && CSF_PRFCNT_SIZE_FW(BoardPerfcntSize) == 0u,
        "[board] perfcnt_size 0x19 decodes to 6400 hardware bytes and no firmware blocks");
  Rc = RkgpuHwcLayout(CSF_PRFCNT_SIZE_HW(BoardPerfcntSize), CSF_PRFCNT_SIZE_FW(BoardPerfcntSize), BoardShaderPresent,
                      BoardL2, &L);
  Check(Rc == RKGPU_HWC_L_OK && L.sample_bytes == 6400u && L.block_count == 25u && L.memsys_count == 4u &&
        L.shader_count == 19u && L.expected_blocks == 25u,
        "[board] layout: 25 blocks = 1 fe + 1 tiler + 4 memsys + 19 shader (rc %u, blocks %u, expected %u)", Rc,
        L.block_count, L.expected_blocks);

  // 块的顺序：0 前端、1 tiler、2..5 L2 0..3、6..24 着色器核心 0..18，25 起越界
  Check(RkgpuHwcBlockOf(&L, 0u, &Inst) == RKGPU_HWC_BLK_FE && Inst == 0u, "block 0 is the front-end");
  Check(RkgpuHwcBlockOf(&L, 1u, &Inst) == RKGPU_HWC_BLK_TILER && Inst == 0u, "block 1 is the tiler");
  Check(RkgpuHwcBlockOf(&L, 2u, &Inst) == RKGPU_HWC_BLK_MEMSYS && Inst == 0u &&
        RkgpuHwcBlockOf(&L, 5u, &Inst) == RKGPU_HWC_BLK_MEMSYS && Inst == 3u, "blocks 2..5 are L2 slices 0..3");
  Check(RkgpuHwcBlockOf(&L, 6u, &Inst) == RKGPU_HWC_BLK_SHADER && Inst == 0u &&
        RkgpuHwcBlockOf(&L, 24u, &Inst) == RKGPU_HWC_BLK_SHADER && Inst == 18u, "blocks 6..24 are shader cores 0..18");
  Check(RkgpuHwcBlockOf(&L, 25u, &Inst) == RKGPU_HWC_BLK_NONE && RkgpuHwcBlockOf(&L, 0xFFFFFFFFu, &Inst) == RKGPU_HWC_BLK_NONE,
        "block 25 and beyond are outside the sample");
  Bad = 0;
  for (I = 6u; I < 25u; I++) {
    uint32_t Present;

    (void)RkgpuHwcBlockOf(&L, I, &Inst);
    Present = (uint32_t)((BoardShaderPresent >> Inst) & 1u);
    Bad += (Present != ((Inst == 0u || Inst == 2u || Inst == 16u || Inst == 18u) ? 1u : 0u)) ? 1 : 0;
  }
  Check(Bad == 0, "[board] of the 19 shader blocks only cores 0, 2, 16 and 18 exist (%d wrong)", Bad);

  // 布局检查的拒绝路径：固件块、0、非整块、块数对不上、空的 shader_present 与 L2
  Check(RkgpuHwcLayout(CSF_PRFCNT_SIZE_HW(0x00010019u), CSF_PRFCNT_SIZE_FW(0x00010019u), BoardShaderPresent, BoardL2, &L) ==
        RKGPU_HWC_L_FW_BLOCKS, "perfcnt_size 0x00010019 (one firmware block) is outside this layout");
  Check(RkgpuHwcLayout(CSF_PRFCNT_SIZE_HW(0u), 0u, BoardShaderPresent, BoardL2, &L) == RKGPU_HWC_L_SIZE,
        "perfcnt_size 0 is rejected");
  Check(RkgpuHwcLayout(6400u + 4u, 0u, BoardShaderPresent, BoardL2, &L) == RKGPU_HWC_L_SIZE,
        "a hardware size that is not a whole number of blocks is rejected");
  Check(RkgpuHwcLayout(CSF_PRFCNT_SIZE_HW(0x18u), 0u, BoardShaderPresent, BoardL2, &L) == RKGPU_HWC_L_MISMATCH &&
        L.block_count == 24u && L.expected_blocks == 25u, "24 blocks against the board's 25 is a mismatch");
  Check(RkgpuHwcLayout(6400u, 0u, 0ull, BoardL2, &L) == RKGPU_HWC_L_INPUT &&
        RkgpuHwcLayout(6400u, 0u, BoardShaderPresent, 0u, &L) == RKGPU_HWC_L_INPUT,
        "shader_present 0 or 0 L2 slices are rejected before the size check");
  Check(RkgpuHwcLayout(10u * 256u, 0u, 0xFull, 4u, &L) == RKGPU_HWC_L_OK && L.shader_count == 4u,
        "a contiguous 4-core mask needs 10 blocks");
  Check(RkgpuHwcLayout(RKGPU_HWC_BLOCK_BYTES * (2u + 1u + 64u), 0u, 0x8000000000000000ull, 1u, &L) == RKGPU_HWC_L_OK &&
        L.shader_count == 64u, "core 63 alone still needs 64 shader blocks");

  // 使能掩码：bit n 管值 [4n, 4n+3]（kbase_hwcnt_backend_gpu_block_map_to_physical）
  Check(RkgpuHwcPhysMask(~0ull, 0ull) == 0x0000FFFFu, "all 64 values of a block -> mask 0xFFFF");
  Check(RkgpuHwcPhysMask(~0ull, ~0ull) == 0xFFFFFFFFu, "all 128 values -> mask 0xFFFFFFFF");
  Check(RkgpuHwcPhysMask(0ull, 0ull) == 0u, "no values -> mask 0");
  Check(RkgpuHwcPhysMask(0xFull, 0ull) == 0x1u && RkgpuHwcPhysMask(0x8ull, 0ull) == 0x1u,
        "the 4 header values share bit 0");
  Check(RkgpuHwcPhysMask(1ull << 4, 0ull) == 0x2u, "value 4 (GPU_ACTIVE in the front-end) -> bit 1");
  Check(RkgpuHwcPhysMask(1ull << 63, 0ull) == 0x8000u && RkgpuHwcPhysMask(0ull, 1ull) == 0x10000u,
        "value 63 -> bit 15, value 64 -> bit 16");
  Check(RkgpuHwcPhysMask(3ull | (1ull << 4), 0ull) == 0x3u, "kbase's default 3 = header plus values 4..7");
  Check(RkgpuHwcValueEnabled(0xFFFFu, 4u) == 1u && RkgpuHwcValueEnabled(0xFFFFu, 63u) == 1u &&
        RkgpuHwcValueEnabled(0xFFFFu, 64u) == 0u, "mask 0xFFFF enables values up to 63");
  Check(RkgpuHwcValueEnabled(RKGPU_HWC_EN_HAS_DATA, 4u) == 1u && RkgpuHwcValueEnabled(RKGPU_HWC_EN_HAS_DATA, 7u) == 1u &&
        RkgpuHwcValueEnabled(RKGPU_HWC_EN_HAS_DATA, 8u) == 0u && RkgpuHwcValueEnabled(RKGPU_HWC_EN_HAS_DATA, 3u) == 0u,
        "the has-data bit is the bit of values 4..7");
  Check(RkgpuHwcValueEnabled(0xFFFFFFFFu, 128u) == 0u && RkgpuHwcValueEnabled(0u, 4u) == 0u,
        "values past 127 and a zero mask are never enabled");

  // 环的样本数：256 KiB 的环、本板 6400 字节的样本
  Check(RkgpuHwcRingCount(0x40000u, 6400u, RKGPU_HWC_RING_MAX) == 32u, "[board] 256 KiB holds 32 samples of 6400 bytes");
  Check(RkgpuHwcRingCount(0x40000u, 6400u, 16u) == 16u && RkgpuHwcRingCount(0x40000u, 6400u, 20u) == 16u,
        "the count stays a power of two under a cap of 16 or 20");
  Check(RkgpuHwcRingCount(0x40000u, 0x9000u, RKGPU_HWC_RING_MAX) == 4u, "7 samples fit -> 4 (power of two)");
  Check(RkgpuHwcRingCount(0x40000u, 0x20000u, RKGPU_HWC_RING_MAX) == 2u && RkgpuHwcRingCount(0x40000u, 0x20001u, 32u) == 0u &&
        RkgpuHwcRingCount(0x40000u, 0u, 32u) == 0u, "2 samples are the minimum; fewer or a 0-byte sample give 0");
  Check(CSF_PRFCNT_CONFIG(32u, 0u) == 0x20u && CSF_PRFCNT_CONFIG(16u, 1u) == 0x110u && CSF_PRFCNT_CONFIG(128u, 3u) == 0x380u,
        "perfcnt_config: count in [7:0], counter set in [9:8]");

  // 环的位置：只增不减的 32 位计数
  N = RkgpuHwcRingPlan(0u, 0u, 32u, 40u, &First, &Dropped);
  Check(N == 0u && Dropped == 0u, "extract == insert: nothing to copy");
  N = RkgpuHwcRingPlan(0u, 1u, 32u, 40u, &First, &Dropped);
  Check(N == 1u && First == 0u && Dropped == 0u, "one new sample at position 0");
  N = RkgpuHwcRingPlan(5u, 9u, 32u, 40u, &First, &Dropped);
  Check(N == 4u && First == 5u && Dropped == 0u, "four new samples from position 5");
  N = RkgpuHwcRingPlan(0u, 40u, 32u, 40u, &First, &Dropped);
  Check(N == 32u && First == 8u && Dropped == 8u, "40 positions in a ring of 32: the 8 oldest are lost");
  N = RkgpuHwcRingPlan(0u, 10u, 32u, 3u, &First, &Dropped);
  Check(N == 3u && First == 7u && Dropped == 7u, "output room for 3: the 3 newest are copied");
  N = RkgpuHwcRingPlan(0xFFFFFFFEu, 2u, 32u, 40u, &First, &Dropped);
  Check(N == 4u && First == 0xFFFFFFFEu && Dropped == 0u && ((First + 0u) & 31u) == 30u && ((First + 2u) & 31u) == 0u,
        "positions wrap past 0xFFFFFFFF: slots 30, 31, 0, 1");
  N = RkgpuHwcRingPlan(7u, 7u + 32u, 32u, 0u, &First, &Dropped);
  Check(N == 0u && Dropped == 32u, "no output room: every sample counts as dropped");

  // 固件接口的位：panthor_fw.h 的 GLB_PERFCNT_*，事件位落在事件掩码里、不在请求掩码里
  Check(CSF_GLB_PERFCNT_EN == 0x20u && CSF_GLB_PERFCNT_SAMPLE == 0x40u && CSF_GLB_PERFCNT_THRESHOLD == 0x01000000u &&
        CSF_GLB_PERFCNT_OVERFLOW == 0x02000000u, "GLB_REQ bits 5, 6, 24 and 25");
  Check((CSF_GLB_PERFCNT_EVTS & CSF_GLB_REQ_MASK) == 0u && ((CSF_GLB_PERFCNT_EN | CSF_GLB_PERFCNT_SAMPLE) & CSF_GLB_REQ_MASK) ==
        (CSF_GLB_PERFCNT_EN | CSF_GLB_PERFCNT_SAMPLE), "EN and SAMPLE are request bits, THRESHOLD and OVERFLOW are events");
  Check((CSF_GLB_ACK_IRQ_MASK & (CSF_GLB_PERFCNT_EN | CSF_GLB_PERFCNT_SAMPLE | CSF_GLB_PERFCNT_EVTS)) == 0u,
        "the interrupt mask written at start-up stays unchanged: no counter bit raises GLOBAL_IF");

  // 码表：0x815 是管理级 + Level 2，入参 8 字节，最小出参 96 字节；码号不与别的码重复
  #define RKG_TEST_HWC_ROW(name, code, flags, in_size, out_min) {                                                        \
      uint32_t RowCode = (uint32_t)(code);                                                                               \
      if (RowCode == 0x815u) {                                                                                           \
        Rows++;                                                                                                          \
        Check((uint32_t)(flags) == (uint32_t)RKGPU_ESCF_DIAG2 && (uint32_t)(in_size) == 8u && (uint32_t)(out_min) == 96u,\
              "escape 0x815 " #name ": admin + Level 2, 8-byte input, 96-byte minimum output");                          \
      }                                                                                                                  \
    }
  RKGPU_ESC_ATTR_LIST(RKG_TEST_HWC_ROW)
  #undef RKG_TEST_HWC_ROW
  Check(Rows == 1 && RKGPU_ESC_HWC_SAMPLE == 0x815 && RKGPU_ESC_COUNT == 53u,
        "escape 0x815 appears once; %u codes in the table", (unsigned)RKGPU_ESC_COUNT);
  Check(RKGPU_ESC_DISP_FLIP_REJECT == 0xE0Fu && sizeof(rkgpu_esc_disp_flip_reject_in) == 8u &&
        sizeof(rkgpu_esc_disp_flip_reject_out) == 16u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_disp_flip_reject_out, applied) == 8u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_disp_flip_reject_out, done) == 12u,
        "DISP_FLIP_REJECT = 0xE0F, 8-byte input and 16-byte output, applied at 8 and done at 12");
  Check(RKGPU_ESC_DISP_RESET == 0xE0Du && sizeof(rkgpu_esc_disp_reset_out) == 160u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_disp_reset_out, RegBefore) == 48u &&
        RKGPU_W_OFFSETOF(rkgpu_esc_disp_reset_out, StepUs) == 88u,
        "DISP_RESET = 0xE0D, the output is 160 bytes, RegBefore at 48 and StepUs at 88");
  Check(sizeof(rkgpu_esc_hwc_out) % 8u == 0u && RKGPU_W_OFFSETOF(rkgpu_esc_hwc_out, ring_gva) == 80u,
        "the samples start 8-byte aligned right after the 96-byte header");
}

// =====================================================================================================================
// H71 DEV_QUERY 应答布局：Escape 的 RkgIo_PANTHOR_DEV_QUERY 与 QAI 的 UMDRIVERPRIVATE 都由 engine.c 的 RkgEngineQueryInfo
//   给出应答，四类结构的尺寸、字段偏移与最小尺寸必须与 panthor 1.6 的 uapi 一致；mesa 的 Windows kmod 后端
//   （pan_wddm_kmod_util.c 的 RKGPU_ESC_PANTHOR_DEV_QUERY）按这份布局解析，任何一项变化都会让用户态读错字段。
//   取值照 Linux include/uapi/drm/panthor_drm.h 的 drm_panthor_gpu_info、drm_panthor_csif_info、
//   drm_panthor_timestamp_info、drm_panthor_group_priorities_info 与 drm_panthor_dev_query。
// =====================================================================================================================

void
TestDevQueryLayout (void)
{
  Section("H71 dev query reply layout");

  Check(sizeof(struct rkgpu_panthor_dev_query) == 16u && offsetof(struct rkgpu_panthor_dev_query, type) == 0u &&
        offsetof(struct rkgpu_panthor_dev_query, size) == 4u && offsetof(struct rkgpu_panthor_dev_query, pointer) == 8u,
        "request header: 16 bytes, type @0, size @4, pointer @8");
  Check(RKGPU_PANTHOR_DEV_QUERY_GPU_INFO == 0u && RKGPU_PANTHOR_DEV_QUERY_CSIF_INFO == 1u &&
        RKGPU_PANTHOR_DEV_QUERY_TIMESTAMP_INFO == 2u && RKGPU_PANTHOR_DEV_QUERY_GROUP_PRIORITIES_INFO == 3u,
        "query types 0..3: GPU_INFO, CSIF_INFO, TIMESTAMP_INFO, GROUP_PRIORITIES_INFO");
  Check(sizeof(struct rkgpu_panthor_gpu_info) == 112u && offsetof(struct rkgpu_panthor_gpu_info, gpu_id) == 0u &&
        offsetof(struct rkgpu_panthor_gpu_info, mmu_features) == 24u &&
        offsetof(struct rkgpu_panthor_gpu_info, coherency_features) == 44u &&
        offsetof(struct rkgpu_panthor_gpu_info, texture_features) == 48u &&
        offsetof(struct rkgpu_panthor_gpu_info, as_present) == 64u &&
        offsetof(struct rkgpu_panthor_gpu_info, shader_present) == 72u &&
        offsetof(struct rkgpu_panthor_gpu_info, l2_present) == 80u &&
        offsetof(struct rkgpu_panthor_gpu_info, tiler_present) == 88u &&
        offsetof(struct rkgpu_panthor_gpu_info, core_features) == 96u &&
        offsetof(struct rkgpu_panthor_gpu_info, gpu_features) == 104u && RKGPU_GPU_INFO_MIN_SIZE == 96u,
        "GPU_INFO: 112 bytes, shader_present @72, tiler_present @88, gpu_features @104, minimum 96 (up to tiler_present)");
  Check(sizeof(struct rkgpu_panthor_csif_info) == 24u && offsetof(struct rkgpu_panthor_csif_info, csg_slot_count) == 0u &&
        offsetof(struct rkgpu_panthor_csif_info, cs_slot_count) == 4u &&
        offsetof(struct rkgpu_panthor_csif_info, cs_reg_count) == 8u &&
        offsetof(struct rkgpu_panthor_csif_info, scoreboard_slot_count) == 12u &&
        offsetof(struct rkgpu_panthor_csif_info, unpreserved_cs_reg_count) == 16u && RKGPU_CSIF_INFO_MIN_SIZE == 24u,
        "CSIF_INFO: 24 bytes, five counts @0..16, minimum 24");
  Check(sizeof(struct rkgpu_panthor_timestamp_info) == 24u &&
        offsetof(struct rkgpu_panthor_timestamp_info, timestamp_frequency) == 0u &&
        offsetof(struct rkgpu_panthor_timestamp_info, current_timestamp) == 8u &&
        offsetof(struct rkgpu_panthor_timestamp_info, timestamp_offset) == 16u && RKGPU_TIMESTAMP_INFO_MIN_SIZE == 16u,
        "TIMESTAMP_INFO: 24 bytes, frequency @0, current @8, offset @16, minimum 16 (up to current_timestamp)");
  Check(sizeof(struct rkgpu_panthor_group_priorities_info) == 4u &&
        offsetof(struct rkgpu_panthor_group_priorities_info, allowed_mask) == 0u && RKGPU_GROUP_PRIO_INFO_MIN_SIZE == 4u,
        "GROUP_PRIORITIES_INFO: 4 bytes, allowed_mask @0, minimum 4");
  Check(((1u << RKGPU_PANTHOR_GROUP_PRIORITY_LOW) | (1u << RKGPU_PANTHOR_GROUP_PRIORITY_MEDIUM)) == 0x3u,
        "allowed_mask reported by the driver: LOW | MEDIUM = 0x3");
}

// =====================================================================================================================
// KMD-DIAG-DESC calc（header-only escape_calc.h；escape.c 的 RkgEscDispState、RkgEscDispHdcp 与 qai.c 的 RkgQaiLogFirst 用同一份）。
//   1. 0xE03 的追加块：固定头 200 字节，其后七块的起点是 200、440、536、888、952、1000、1032，整份 1096（escape.c 用
//      C_ASSERT 锁住同一组数）。缓冲容量取每个起点、终点与它们各短一字节：容得下一整块才写，容不下就停。
//   2. 接口查询日志的去重表：同键只第一次、异键各占一格、表满之后新键只计数；键的四个位段互不覆盖。
//   3. 0xE05 的端口号：0、1 合法，2 与 0xFFFFFFFF 不合法。
// =====================================================================================================================

static int64_t
EscCalcCas (volatile int64_t *Target, int64_t Exchange, int64_t Comparand)
{
  int64_t Old = *Target;

  if (Old == Comparand) {
    *Target = Exchange;
  }
  return Old;
}

void
TestEscCalc (void)
{
  static const uint32_t Sizes[8] = { 240u, 96u, 352u, 64u, 48u, 32u, 64u, 24u };
  static const struct {
    uint32_t Cap;
    uint32_t WantBytes;
    uint32_t WantBlocks;
  } Case[] = {
    { 200u, 200u, 0u },     /* 只有固定头：老调用方的 200 字节缓冲 */
    { 199u, 0u, 0u },       /* 比固定头短一字节（分发层已挡，这里防御） */
    { 439u, 200u, 0u },     /* 第一块差一字节 */
    { 440u, 440u, 1u },
    { 951u, 888u, 3u },     /* Present 计数块差一字节：停在线路块之后 */
    { 952u, 952u, 4u },
    { 999u, 952u, 4u },
    { 1000u, 1000u, 5u },
    { 1031u, 1000u, 5u },
    { 1032u, 1032u, 6u },
    { 1095u, 1032u, 6u },   /* Gamma 块差一字节 */
    { 1096u, 1096u, 7u },   /* 到 Gamma 块为止：只给 1096 字节的调用方（旧版 gpudiag）收到的与加中断块之前逐字节相同 */
    { 1119u, 1096u, 7u },   /* 中断块差一字节 */
    { 1120u, 1120u, 8u },   /* 整份 */
    { 4096u, 1120u, 8u },   /* 大缓冲：写满块表就停，不写块表之外 */
  };
  volatile int64_t Keys[3];
  uint32_t         I;
  uint32_t         Blocks;
  uint32_t         Bytes;
  uint32_t         Bad = 0u;
  int64_t          K1;
  int64_t          K2;

  Section("KMD-DIAG-DESC calc");

  for (I = 0u; I < (uint32_t)(sizeof(Case) / sizeof(Case[0])); I++) {
    Bytes = RkgEscTailPlan(Case[I].Cap, 200u, Sizes, 8u, &Blocks);
    if (Bytes != Case[I].WantBytes || Blocks != Case[I].WantBlocks) {
      Bad++;
      printf("    FAIL capacity %u: %u bytes in %u block(s), want %u in %u\n", Case[I].Cap, Bytes, Blocks,
             Case[I].WantBytes, Case[I].WantBlocks);
    }
  }
  Check(Bad == 0u, "0xE03 append blocks: a block is written only when the whole of it fits (capacities 200, 440, 952, "
        "1000, 1032, 1096, 1120 and one byte short of each)");
  /* 调用方不是管理员时驱动按块表为空来判（块数传 0）：缓冲多大都只回 200 字节的固定头，一块都不写 */
  Bad = 0u;
  for (I = 0u; I < (uint32_t)(sizeof(Case) / sizeof(Case[0])); I++) {
    Blocks = 99u;
    Bytes = RkgEscTailPlan(Case[I].Cap, 200u, Sizes, 0u, &Blocks);
    if (Bytes != ((Case[I].Cap >= 200u) ? 200u : 0u) || Blocks != 0u) {
      Bad++;
      printf("    FAIL capacity %u with an empty block table: %u bytes in %u block(s), want %u in 0\n", Case[I].Cap, Bytes,
             Blocks, (Case[I].Cap >= 200u) ? 200u : 0u);
    }
  }
  Check(Bad == 0u, "0xE03 for a caller that is not an administrator: with a block count of 0 the reply is the 200-byte "
        "head at every capacity from 200 to 4096 and no block is written");
  /* 中断块 RKG_DISP_IRQ_STATE 在带内核头的 dispout_diagout.h，本文件包含不了，按数值写 24（dispout_diagout.h 与 escape.c 各有一条静态断言） */
  Check(200u + 240u + 96u + 352u + 64u + 48u + 32u + 64u == 1096u && 1096u + 24u == 1120u,
        "the first seven block sizes add up to 1096 (the reply before the interrupt block) and the 24-byte VOP2 "
        "interrupt block makes the 1120-byte full reply that escape.c asserts");

  memset((void *)Keys, 0, sizeof(Keys));
  K1 = RkgQaiLogKey(2u, 0u, 0u);
  K2 = RkgQaiLogKey(2u, 0xC000000Du, 0u);
  Check(RkgLogDedupClaim(Keys, 3u, K1, EscCalcCas) == RKG_LOG_DEDUP_NEW &&
        RkgLogDedupClaim(Keys, 3u, K1, EscCalcCas) == RKG_LOG_DEDUP_SEEN && Keys[0] == K1 && Keys[1] == 0,
        "the same type/status pair is new once, then only counted; it takes exactly one slot");
  Check(RkgLogDedupClaim(Keys, 3u, K2, EscCalcCas) == RKG_LOG_DEDUP_NEW && Keys[1] == K2 &&
        RkgLogDedupClaim(Keys, 3u, RkgQaiLogKey(2u, 0u, 1u), EscCalcCas) == RKG_LOG_DEDUP_NEW,
        "a different status (0xC000000D) and a different sub-kind each take their own slot");
  Check(RkgLogDedupClaim(Keys, 3u, RkgQaiLogKey(9u, 0u, 0u), EscCalcCas) == RKG_LOG_DEDUP_FULL &&
        RkgLogDedupClaim(Keys, 3u, K2, EscCalcCas) == RKG_LOG_DEDUP_SEEN,
        "with the table full a new pair is reported as full (only counted), a pair already in the table is still seen");
  Check(K1 != 0 && RkgQaiLogKey(0u, 0u, 0u) != 0 && RkgQaiLogKey(0x10002u, 0u, 0u) == RkgQaiLogKey(2u, 0u, 0u) &&
        RkgQaiLogKey(2u, 0u, 0x101u) == RkgQaiLogKey(2u, 0u, 1u) &&
        RkgQaiLogKey(1u, 0u, 0u) != RkgQaiLogKey(0u, 0u, 1u) &&
        RkgQaiLogKey(0u, 0xFFFFFFFFu, 0u) != RkgQaiLogKey(0u, 0u, 0xFFu),
        "the key is never 0, keeps the low 16 bits of the type and the low 8 bits of the sub-kind, and the type, "
        "sub-kind and status fields do not overlap");

  Check(RkgEscHdcpPortOk(0u, 2u) == 1u && RkgEscHdcpPortOk(1u, 2u) == 1u && RkgEscHdcpPortOk(2u, 2u) == 0u &&
        RkgEscHdcpPortOk(0xFFFFFFFFu, 2u) == 0u,
        "0xE05 ports 0 and 1 are accepted, 2 and 0xFFFFFFFF are refused");
}

// =====================================================================================================================
// KMD-DIAG-PERF timebase：GPU 一侧的时基怎样选（csffw.h 的 CsfTimebasePick 与 CsfTimebaseName）。
//   driver/device.c 的 RkgDxgkStartDevice 用同一份选出 Dev->GpuCntFrq。GPU_TIMESTAMP 计数器与固件的 poweroff_timer、
//   idle_timer 按它折算；报给系统的 GpuFrequency 与报给用户态的时间戳频率也是它。QPC 计数不按它折算。
//   输入是两个频率（Hz）：QPC 的频率与 CNTFRQ_EL0 的读数。
//   真实输入（开发板实测，取自 d3d12probe -queue 的 que_ts 行与启动日志的 cntfrq 行）：
//   * 没有虚拟机监控程序：启动日志 `QPC frequency 24000000 Hz, CNTFRQ_EL0 24000000 Hz`；探针 `qpc_freq=24000000
//     freq=24000000 gpu_delta=2576105 cpu_delta=2576112 gpu_us=107337 cpu_us=107338`。
//   * 用一次性启动项开了虚拟机监控程序：探针 `qpc_freq=10000000 freq=10000000 gpu_delta=2411640 cpu_delta=1004853`，
//     第二个适配器 `gpu_delta=2601144 cpu_delta=1083810`。GPU 计数器仍是 24 MHz，驱动报的是 QPC 的 10 MHz。
//     这次开机的内核日志没有取回；CNTFRQ_EL0 的 24000000 取自没有监控程序时的 cntfrq 行。
//   其余用例输入设想的值与范围的边界。
// =====================================================================================================================

void
TestTimebase (void)
{
  static const struct {
    CSF_U64     QpcHz;
    CSF_U64     CntfrqEl0Hz;
    CSF_U64     WantHz;
    CSF_U32     WantSource;
    const char *Note;
  } Case[] = {
    /* 开发板实测 */
    { 24000000ull, 24000000ull, 24000000ull, CSF_TIMEBASE_CNTFRQ_EL0, "[board, no hypervisor]" },
    { 10000000ull, 24000000ull, 24000000ull, CSF_TIMEBASE_CNTFRQ_EL0, "[board, hypervisor] the GPU side keeps 24 MHz although QPC is 10 MHz" },
    /* CNTFRQ_EL0 读不到（0）：退到 QPC 频率 */
    { 24000000ull, 0ull, 24000000ull, CSF_TIMEBASE_QPC, "CNTFRQ_EL0 unreadable, QPC 24 MHz" },
    { 19200000ull, 0ull, 19200000ull, CSF_TIMEBASE_QPC, "CNTFRQ_EL0 unreadable, QPC 19.2 MHz" },
    /* CNTFRQ_EL0 不在 1 MHz～100 MHz 之内：退到 QPC 频率 */
    { 24000000ull, 200000000ull, 24000000ull, CSF_TIMEBASE_QPC, "CNTFRQ_EL0 200 MHz is out of range" },
    { 24000000ull, 0xFFFFFFFFFFFFFFFFull, 24000000ull, CSF_TIMEBASE_QPC, "CNTFRQ_EL0 all ones is out of range" },
    { 1000000ull, 999999ull, 1000000ull, CSF_TIMEBASE_QPC, "CNTFRQ_EL0 out of range, QPC at the lower bound" },
    /* 两者都不在范围之内：本板的 24 MHz */
    { 0ull, 0ull, 24000000ull, CSF_TIMEBASE_DEFAULT, "both 0" },
    { 4000000000ull, 0ull, 24000000ull, CSF_TIMEBASE_DEFAULT, "QPC 4 GHz is out of range" },
    /* 两者都在范围之内且不等：CNTFRQ_EL0 优先 */
    { 19200000ull, 13000000ull, 13000000ull, CSF_TIMEBASE_CNTFRQ_EL0, "CNTFRQ_EL0 wins over a different QPC frequency" },
    /* 范围的两端含端点 */
    { 24000000ull, 1000000ull, 1000000ull, CSF_TIMEBASE_CNTFRQ_EL0, "CNTFRQ_EL0 at the lower bound" },
    { 24000000ull, 100000000ull, 100000000ull, CSF_TIMEBASE_CNTFRQ_EL0, "CNTFRQ_EL0 at the upper bound" },
    { 24000000ull, 999999ull, 24000000ull, CSF_TIMEBASE_QPC, "CNTFRQ_EL0 one below the lower bound" },
    { 24000000ull, 100000001ull, 24000000ull, CSF_TIMEBASE_QPC, "CNTFRQ_EL0 one above the upper bound" },
    { 100000000ull, 0ull, 100000000ull, CSF_TIMEBASE_QPC, "QPC at the upper bound" },
    { 999999ull, 0ull, 24000000ull, CSF_TIMEBASE_DEFAULT, "QPC one below the lower bound" },
    { 100000001ull, 0ull, 24000000ull, CSF_TIMEBASE_DEFAULT, "QPC one above the upper bound" },
  };
  CSF_U32 I;
  CSF_U32 Source;
  CSF_U64 Hz;
  CSF_U64 GpuUs;
  CSF_U64 CpuUs;

  Section("KMD-DIAG-PERF timebase");

  for (I = 0u; I < (CSF_U32)(sizeof(Case) / sizeof(Case[0])); I++) {
    Source = 0xFFFFFFFFu;
    Hz = CsfTimebasePick(Case[I].QpcHz, Case[I].CntfrqEl0Hz, &Source);
    Check(Hz == Case[I].WantHz && Source == Case[I].WantSource,
          "QPC %llu Hz, CNTFRQ_EL0 %llu Hz -> %llu Hz (%s), want %llu Hz (source %u): %s", Case[I].QpcHz,
          Case[I].CntfrqEl0Hz, Hz, CsfTimebaseName(Source), Case[I].WantHz, Case[I].WantSource, Case[I].Note);
  }
  Check(CsfTimebasePick(10000000ull, 24000000ull, CSF_NULL) == 24000000ull,
        "Source may be NULL: the frequency is still returned");
  Check(strcmp(CsfTimebaseName(CSF_TIMEBASE_CNTFRQ_EL0), CsfTimebaseName(CSF_TIMEBASE_QPC)) != 0 &&
        strcmp(CsfTimebaseName(CSF_TIMEBASE_CNTFRQ_EL0), CsfTimebaseName(CSF_TIMEBASE_DEFAULT)) != 0 &&
        strcmp(CsfTimebaseName(CSF_TIMEBASE_QPC), CsfTimebaseName(CSF_TIMEBASE_DEFAULT)) != 0 &&
        CsfTimebaseName(CSF_TIMEBASE_CNTFRQ_EL0)[0] != '\0' && CsfTimebaseName(CSF_TIMEBASE_QPC)[0] != '\0' &&
        CsfTimebaseName(CSF_TIMEBASE_DEFAULT)[0] != '\0' && strcmp(CsfTimebaseName(3u), "?") == 0,
        "each source has its own non-empty name; an unknown source is \"?\"");

  // 两侧分别折算，算式同 que_ts：GPU 计数差除以驱动报的频率，CPU 计数差除以 QPC 频率。两段时长相等表示两侧的时基都对。
  Hz = CsfTimebasePick(24000000ull, 24000000ull, &Source);
  GpuUs = 2576105ull * 1000000ull / Hz;
  CpuUs = 2576112ull * 1000000ull / 24000000ull;
  Check(GpuUs == 107337ull && CpuUs == 107338ull,
        "[board, no hypervisor] gpu_us %llu, cpu_us %llu (the log has 107337 and 107338)", GpuUs, CpuUs);
  Hz = CsfTimebasePick(10000000ull, 24000000ull, &Source);
  GpuUs = 2411640ull * 1000000ull / Hz;
  CpuUs = 1004853ull * 1000000ull / 10000000ull;
  Check(GpuUs == 100485ull && CpuUs == 100485ull,
        "[board, hypervisor] gpu_us %llu, cpu_us %llu (the log has 241164 and 100485: the driver reported the QPC frequency)",
        GpuUs, CpuUs);
  GpuUs = 2601144ull * 1000000ull / Hz;
  CpuUs = 1083810ull * 1000000ull / 10000000ull;
  Check(GpuUs == 108381ull && CpuUs == 108381ull,
        "[board, hypervisor, second adapter] gpu_us %llu, cpu_us %llu (the log has 260114 and 108381)", GpuUs, CpuUs);
}

// =====================================================================================================================
// KMD-DIAG-PERF histbuf：类型 10 的精度出参与 DxgkDdiFormatHistoryBuffer 的格式化拷贝（histbuf_calc.c 的两个纯函数）。
//   类型 10 的真实输入：开发板实测启动查询为输入 4 字节（物理适配器号，单 GPU 为 0）、输出 4 字节，这次报的节点数
//   是 1（docs/external/dxgkrnl/adapter-startup.md）。出参 4 × 节点数 是说明页的公式
//   （sizeof(DXGKARG_HISTORYBUFFERPRECISION) * NbAsymetricProcessingNodes），与板上映像的反汇编结论一致；本驱动
//   节点数 1～4，其中节点数 2、4 两格的出参大小按这个公式推得，不是板上实测值。
//   格式化的真实参数取自板上 10.0.26100.9444 的 dxgkrnl 与 dxgmms2 的离线反汇编（见
//   docs/kmd/diagnostics/perf-data/platform.md）：输出缓冲 0xFC00 字节，Offset 初值 0。
//   其余用例输入设想值与范围的边界（0、3、4、8、16 字节出参，节点数 1、2、4）。
//   分配判定（RkgHistAllocVerdict）另测：新位 × 另带六个标志 × 共享的两两组合 24 格；不带新位的一格是原路径
//   （建分配的输出与对照输出逐字节相同），输入含板上实测的私有标志 0x20 与 0x21；带新位的组合是设想值——历史缓冲的
//   分配还没有在开发板上跑过。
// =====================================================================================================================

// 历史缓冲分配的空位：私有标志的位 6（0x40）与报给系统的两位（CpuVisible 位 0、HistoryBuffer 位 14）
//   [SDK: shared/d3dkmddi.h]。段集合的位号 = 段号 - 1，只放第 1 段是 0x1。
RKGPU_W_STATIC_ASSERT(RKG_ALLOC_PRIV_F_HISTORY_BUFFER == 0x0040u, "F_HISTORY_BUFFER is private flag bit 6");
RKGPU_W_STATIC_ASSERT(RKG_HIST_ALLOC_F2_CPUVISIBLE == 0x00000001u, "CpuVisible is FlagsWddm2 bit 0");
RKGPU_W_STATIC_ASSERT(RKG_HIST_ALLOC_F2_HISTORY_BUFFER == 0x00004000u, "HistoryBuffer is FlagsWddm2 bit 14");
RKGPU_W_STATIC_ASSERT(RKG_HIST_ALLOC_SEG_SET == 0x00000001u, "segment set bit 0 is segment 1");
RKGPU_W_STATIC_ASSERT((RKG_HIST_ALLOC_F2_HISTORY_BUFFER | RKG_HIST_ALLOC_F2_CPUVISIBLE) == 0x00004001u,
                      "a history buffer reports exactly FlagsWddm2 0x00004001");

void
TestHistBuf (void)
{
  static const uint32_t NodeCase[] = { 1u, 2u, 4u };
  static const struct {
    uint32_t OutSize;
    uint32_t Code;
  } SizeCase[] = {
    { 0u, RKG_HIST_PREC_SMALL }, { 3u, RKG_HIST_PREC_SMALL }, { 4u, RKG_HIST_PREC_OK },
    { 8u, RKG_HIST_PREC_OK },    { 16u, RKG_HIST_PREC_OK },
  };
  static const uint64_t Want[5] = { 0x1000ull, 0x2000ull, 0x2100ull, 0x2200ull, 0x2300ull };
  uint64_t          HistWords[16];
  uint32_t          Out32[16];
  uint8_t          *Hist = (uint8_t *)HistWords;
  uint8_t          *Out = (uint8_t *)Out32;
  RKG_HIST_HEADER  *H = (RKG_HIST_HEADER *)Hist;
  uint64_t          Before[16];
  uint32_t          Written;
  uint32_t          OutOffset;
  uint32_t          Code;
  uint32_t          Nodes;
  uint32_t          Count;
  uint32_t          I;
  uint32_t          K;
  uint32_t          N;
  int               Ok;

  Section("KMD-DIAG-PERF histbuf");

  // 1. 头与常量：与 SDK 的 DXGK_HISTORY_BUFFER_HEADER 一致（ddi.c 的 C_ASSERT 从内核一侧核同一组值）
  Check(sizeof(RKG_HIST_HEADER) == RKG_HIST_HEADER_BYTES && RKG_HIST_HEADER_BYTES == 16u &&
        offsetof(RKG_HIST_HEADER, RenderCbSequence) == 0u && offsetof(RKG_HIST_HEADER, NumTimestamps) == 4u &&
        offsetof(RKG_HIST_HEADER, PrivateDataSize) == 8u && offsetof(RKG_HIST_HEADER, Reserved) == 12u &&
        RKG_HIST_TS_BYTES == 8u && RKG_HIST_PRECISION_BITS == 64u && sizeof(uint32_t) == 4u,
        "the header is four 32-bit fields at 0/4/8/12 (16 bytes), a timestamp is 8 bytes, the precision is 64 bits");

  // 2. 类型 10：出参 {0, 3, 4, 8, 16} 字节 × 节点数 {1, 2, 4}。写的个数 = min(OutSize / 4, 节点数)，每个写的
  //    值都是 64；0、3 字节回"缓冲过小"，一个都不写，出参内容不变
  for (N = 0u; N < (uint32_t)(sizeof(NodeCase) / sizeof(NodeCase[0])); N++) {
    for (K = 0u; K < (uint32_t)(sizeof(SizeCase) / sizeof(SizeCase[0])); K++) {
      Count = SizeCase[K].OutSize / 4u;
      if (Count > NodeCase[N]) {
        Count = NodeCase[N];
      }
      for (I = 0u; I < 16u; I++) {
        Out32[I] = 0xFFFFFFFFu;
      }
      Written = 0xEEEEEEEEu;
      Code = RkgHistPrecisionFill(Out, SizeCase[K].OutSize, NodeCase[N], &Written);
      Ok = (Code == SizeCase[K].Code) && (Written == Count);
      for (I = 0u; Ok && I < Count; I++) {
        Ok = (Out32[I] == RKG_HIST_PRECISION_BITS);
      }
      for (I = Count; Ok && I < 16u; I++) {
        Ok = (Out32[I] == 0xFFFFFFFFu);
      }
      Check(Ok, "out %u bytes, %u node(s) -> code %u, %u written: each written value is 64 and the rest of the "
            "output is untouched; want code %u, %u written", SizeCase[K].OutSize, NodeCase[N], Code, Written,
            SizeCase[K].Code, Count);
    }
  }
  // 启动查询的真实输入：板上实测 `in 4 out 4`、节点数 1（docs/external/dxgkrnl/adapter-startup.md）。节点数 2、4 两格
  //   的出参大小按说明页的公式 sizeof(DXGKARG_HISTORYBUFFERPRECISION) * NbAsymetricProcessingNodes 推得，不是实测值
  for (N = 0u; N < (uint32_t)(sizeof(NodeCase) / sizeof(NodeCase[0])); N++) {
    Nodes = NodeCase[N];
    for (I = 0u; I < 16u; I++) {
      Out32[I] = 0xFFFFFFFFu;
    }
    Written = 0u;
    Ok = (RkgHistPrecisionFill(Out, 4u * Nodes, Nodes, &Written) == RKG_HIST_PREC_OK) && (Written == Nodes);
    for (I = 0u; Ok && I < Nodes; I++) {
      Ok = (Out32[I] == RKG_HIST_PRECISION_BITS);
    }
    Check(Ok, "%s in 4 out %u: %u node(s) -> %u precision(s) of 64", (Nodes == 1u) ? "[board]" : "[formula]",
          4u * Nodes, Nodes, Written);
  }
  // 出参指针为空：按缓冲过小回，不写
  Written = 0xEEEEEEEEu;
  Check(RkgHistPrecisionFill(NULL, 16u, 4u, &Written) == RKG_HIST_PREC_SMALL && Written == 0u,
        "out is NULL -> buffer too small, nothing written");

  // 3. 格式化：头 {7, 5, 0, 0}、5 个时间戳、HistSize 56。出参 40 字节拷 5 个、偏移 0；16 字节拷 2 个、偏移 16；
  //    从偏移 16 起 16 字节拷 0x2100、0x2200、偏移 32；从偏移 32 起 16 字节拷 1 个、偏移 0
  for (I = 0u; I < 16u; I++) {
    HistWords[I] = 0xAAAAAAAAAAAAAAAAull;
  }
  H->RenderCbSequence = 7u;
  H->NumTimestamps = 5u;
  H->PrivateDataSize = 0u;
  H->Reserved = 0u;
  for (I = 0u; I < 5u; I++) {
    *(uint64_t *)(Hist + 16u + 8u * I) = Want[I];
  }
  for (I = 0u; I < 16u; I++) {
    Before[I] = HistWords[I];
  }
  Written = 0xEEEEEEEEu;
  OutOffset = 0xEEEEEEEEu;
  Code = RkgHistFormat(Hist, 56u, Out, 40u, 0u, &Written, &OutOffset);
  Ok = (Code == RKG_HIST_OK) && (Written == 5u) && (OutOffset == 0u);
  for (I = 0u; Ok && I < 5u; I++) {
    Ok = (((uint64_t *)Out)[I] == Want[I]);
  }
  Check(Ok, "HistSize 56, out 40, offset 0 -> 5 timestamps, out offset 0, the values in order");
  Written = 0xEEEEEEEEu;
  OutOffset = 0xEEEEEEEEu;
  Code = RkgHistFormat(Hist, 56u, Out, 16u, 0u, &Written, &OutOffset);
  Check(Code == RKG_HIST_OK && Written == 2u && OutOffset == 16u && ((uint64_t *)Out)[0] == 0x1000ull &&
        ((uint64_t *)Out)[1] == 0x2000ull, "out 16, offset 0 -> 2 timestamps 0x1000 0x2000, out offset 16");
  Code = RkgHistFormat(Hist, 56u, Out, 16u, 16u, &Written, &OutOffset);
  Check(Code == RKG_HIST_OK && Written == 2u && OutOffset == 32u && ((uint64_t *)Out)[0] == 0x2100ull &&
        ((uint64_t *)Out)[1] == 0x2200ull, "out 16, offset 16 -> 2 timestamps 0x2100 0x2200, out offset 32");
  Code = RkgHistFormat(Hist, 56u, Out, 16u, 32u, &Written, &OutOffset);
  Check(Code == RKG_HIST_OK && Written == 1u && OutOffset == 0u && ((uint64_t *)Out)[0] == 0x2300ull,
        "out 16, offset 32 -> the last timestamp 0x2300, out offset 0");
  // 系统给的出参 0xFC00 字节、Offset 初值 0：5 个都拷完，偏移 0
  Code = RkgHistFormat(Hist, 56u, Out, 0xFC00u, 0u, &Written, &OutOffset);
  Check(Code == RKG_HIST_OK && Written == 5u && OutOffset == 0u,
        "[board] out 0xFC00 bytes, offset 0 -> all 5 timestamps, out offset 0");
  // 不改 Hist
  Ok = 1;
  for (I = 0u; Ok && I < 16u; I++) {
    Ok = (Before[I] == HistWords[I]);
  }
  Check(Ok, "formatting leaves the history buffer unchanged");

  // 4. 私有数据 8 字节：时间戳从第 24 字节起读，私有数据的 8 字节不会被当成时间戳
  for (I = 0u; I < 16u; I++) {
    HistWords[I] = 0xAAAAAAAAAAAAAAAAull;
  }
  H->RenderCbSequence = 7u;
  H->NumTimestamps = 5u;
  H->PrivateDataSize = 8u;
  H->Reserved = 0u;
  *(uint64_t *)(Hist + 16u) = 0x1122334455667788ull;
  for (I = 0u; I < 5u; I++) {
    *(uint64_t *)(Hist + 24u + 8u * I) = Want[I];
  }
  Code = RkgHistFormat(Hist, 64u, Out, 8u, 0u, &Written, &OutOffset);
  Check(Code == RKG_HIST_OK && Written == 1u && OutOffset == 8u && ((uint64_t *)Out)[0] == 0x1000ull,
        "PrivateDataSize 8, HistSize 64 -> the first timestamp is at byte 24 (0x1000), not the private data");

  // 5. 没有时间戳：写 0 个、偏移 0；再给非 0 的偏移是参数无效
  H->NumTimestamps = 0u;
  H->PrivateDataSize = 0u;
  Code = RkgHistFormat(Hist, 16u, Out, 8u, 0u, &Written, &OutOffset);
  Check(Code == RKG_HIST_OK && Written == 0u && OutOffset == 0u, "NumTimestamps 0 -> 0 written, out offset 0");
  Code = RkgHistFormat(Hist, 16u, Out, 8u, 8u, &Written, &OutOffset);
  Check(Code == RKG_HIST_E_OFFSET && Written == 0u && OutOffset == 0u,
        "NumTimestamps 0 with offset 8 -> INVALID, E_OFFSET (past the last timestamp)");

  // 6. Reserved 非 0：说明页只写 "must be set to zero"，把它置 0 由用户态负责；内核不读 Reserved，因此不拒绝，
  //    仍然从第一个时间戳起拷
  H->NumTimestamps = 5u;
  H->Reserved = 0xFFFFFFFFu;
  for (I = 0u; I < 5u; I++) {
    *(uint64_t *)(Hist + 16u + 8u * I) = Want[I];
  }
  Written = 0xEEEEEEEEu;
  OutOffset = 0xEEEEEEEEu;
  Code = RkgHistFormat(Hist, 56u, Out, 16u, 0u, &Written, &OutOffset);
  Check(Code == RKG_HIST_OK && Written == 2u && OutOffset == 16u && ((uint64_t *)Out)[0] == 0x1000ull &&
        ((uint64_t *)Out)[1] == 0x2000ull,
        "Reserved 0xFFFFFFFF -> the kernel does not read Reserved and does not refuse: code OK, 2 timestamps, "
        "out offset 16");
  H->Reserved = 0u;

  // 7. 参数无效的五种原因
  Written = 0xEEEEEEEEu;
  OutOffset = 0xEEEEEEEEu;
  Check(RkgHistFormat(NULL, 56u, Out, 16u, 0u, &Written, &OutOffset) == RKG_HIST_E_NULL &&
        Written == 0u && OutOffset == 0u, "history buffer NULL -> INVALID, E_NULL");
  Check(RkgHistFormat(Hist, 56u, NULL, 16u, 0u, &Written, &OutOffset) == RKG_HIST_E_NULL,
        "formatted buffer NULL -> INVALID, E_NULL");
  H->NumTimestamps = 5u;
  Check(RkgHistFormat(Hist, 15u, Out, 16u, 0u, &Written, &OutOffset) == RKG_HIST_E_HIST_SIZE,
        "HistSize 15 -> INVALID, E_HIST_SIZE (below the 16-byte header)");
  H->PrivateDataSize = 4u;
  Check(RkgHistFormat(Hist, 56u, Out, 16u, 0u, &Written, &OutOffset) == RKG_HIST_E_PRIV,
        "PrivateDataSize 4 -> INVALID, E_PRIV (not a multiple of 8)");
  H->PrivateDataSize = 0u;
  H->NumTimestamps = 6u;
  Check(RkgHistFormat(Hist, 56u, Out, 16u, 0u, &Written, &OutOffset) == RKG_HIST_E_RANGE,
        "NumTimestamps 6 with HistSize 56 -> INVALID, E_RANGE (16 + 48 > 56)");
  H->NumTimestamps = 5u;
  Check(RkgHistFormat(Hist, 56u, Out, 16u, 4u, &Written, &OutOffset) == RKG_HIST_E_OFFSET,
        "Offset 4 -> INVALID, E_OFFSET (not a multiple of 8)");
  Check(RkgHistFormat(Hist, 56u, Out, 16u, 48u, &Written, &OutOffset) == RKG_HIST_E_OFFSET,
        "Offset 48 -> INVALID, E_OFFSET (past 8 x 5 = 40)");

  // 8. 回码的名字：每个原因各有一个非空且互不相同的名字，未知回码回 "?"
  Ok = (strcmp(RkgHistReason(RKG_HIST_E_NULL), RkgHistReason(RKG_HIST_E_HIST_SIZE)) != 0) &&
       (strcmp(RkgHistReason(RKG_HIST_E_NULL), RkgHistReason(RKG_HIST_E_PRIV)) != 0) &&
       (strcmp(RkgHistReason(RKG_HIST_E_NULL), RkgHistReason(RKG_HIST_E_RANGE)) != 0) &&
       (strcmp(RkgHistReason(RKG_HIST_E_NULL), RkgHistReason(RKG_HIST_E_OFFSET)) != 0) &&
       (strcmp(RkgHistReason(RKG_HIST_E_HIST_SIZE), RkgHistReason(RKG_HIST_E_PRIV)) != 0) &&
       (strcmp(RkgHistReason(RKG_HIST_E_HIST_SIZE), RkgHistReason(RKG_HIST_E_RANGE)) != 0) &&
       (strcmp(RkgHistReason(RKG_HIST_E_HIST_SIZE), RkgHistReason(RKG_HIST_E_OFFSET)) != 0) &&
       (strcmp(RkgHistReason(RKG_HIST_E_PRIV), RkgHistReason(RKG_HIST_E_RANGE)) != 0) &&
       (strcmp(RkgHistReason(RKG_HIST_E_PRIV), RkgHistReason(RKG_HIST_E_OFFSET)) != 0) &&
       (strcmp(RkgHistReason(RKG_HIST_E_RANGE), RkgHistReason(RKG_HIST_E_OFFSET)) != 0) &&
       RkgHistReason(RKG_HIST_E_NULL)[0] != '\0' && RkgHistReason(RKG_HIST_E_HIST_SIZE)[0] != '\0' &&
       RkgHistReason(RKG_HIST_E_PRIV)[0] != '\0' && RkgHistReason(RKG_HIST_E_RANGE)[0] != '\0' &&
       RkgHistReason(RKG_HIST_E_OFFSET)[0] != '\0' && strcmp(RkgHistReason(6u), "?") == 0 &&
       strcmp(RkgHistReason(RKG_HIST_OK), "no error") == 0;
  Check(Ok, "each refusal reason has its own non-empty name, an unknown code is \"?\"");

  // 9. 历史缓冲的分配判定（histbuf_calc.c 的 RkgHistAllocVerdict）：新位 {无, 有} × 另带
  //    {无、F_SCANOUT、F_SCANOUT_TEST、F_DISPLAYABLE、F_NO_CPU_VISIBLE、F_UNCACHED} × 共享 {否, 是} 逐格。
  //    不带新位时判定为普通分配、输出原样（建分配的输出与对照输出逐字节相同）；带新位且只再带 F_UNCACHED（或不再带
  //    别的）时是历史缓冲：FlagsWddm2 = 0x00004001、段集合 0x1、私有标志并入 F_UNCACHED；其余组合拒绝，原因按
  //    判定次序 F_SCANOUT → F_SCANOUT_TEST → F_DISPLAYABLE → F_NO_CPU_VISIBLE → 资源分配。
  {
    static const uint32_t Extra[] = {
      0u, RKG_ALLOC_PRIV_F_SCANOUT, RKG_ALLOC_PRIV_F_SCANOUT_TEST, RKG_ALLOC_PRIV_F_DISPLAYABLE,
      RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE, RKG_ALLOC_PRIV_F_UNCACHED
    };
    static const uint32_t ExtraWhy[] = {
      RKG_HIST_ALLOC_E_NONE,    RKG_HIST_ALLOC_E_SCANOUT, RKG_HIST_ALLOC_E_TEST,
      RKG_HIST_ALLOC_E_DISPLAY, RKG_HIST_ALLOC_E_NOCPU,   RKG_HIST_ALLOC_E_NONE
    };
    RKG_HIST_ALLOC_IN  In;
    RKG_HIST_ALLOC_OUT Res;
    uint32_t           Flags;
    uint32_t           Kind;
    uint32_t           Why;

    for (N = 0u; N < 2u; N++) {
      for (I = 0u; I < (uint32_t)(sizeof(Extra) / sizeof(Extra[0])); I++) {
        for (K = 0u; K < 2u; K++) {
          Flags = ((N != 0u) ? (uint32_t)RKG_ALLOC_PRIV_F_HISTORY_BUFFER : 0u) | Extra[I];
          memset(&In, 0, sizeof(In));
          In.PrivFlags = Flags;
          In.Resource = K;
          memset(&Res, 0xEE, sizeof(Res));
          RkgHistAllocVerdict(&In, &Res);
          if (N == 0u) {
            Kind = RKG_HIST_ALLOC_PLAIN;
            Why = RKG_HIST_ALLOC_E_NONE;
          } else if (ExtraWhy[I] != RKG_HIST_ALLOC_E_NONE) {
            Kind = RKG_HIST_ALLOC_REJECT;
            Why = ExtraWhy[I];
          } else if (K != 0u) {
            Kind = RKG_HIST_ALLOC_REJECT;
            Why = RKG_HIST_ALLOC_E_SHARED;
          } else {
            Kind = RKG_HIST_ALLOC_HISTORY;
            Why = RKG_HIST_ALLOC_E_NONE;
          }
          Ok = (Res.Kind == Kind) && (Res.Why == Why);
          if (Kind == RKG_HIST_ALLOC_PLAIN) {
            Ok = Ok && (Res.FlagsWddm2 == 0u) && (Res.SegSet == 0u) && (Res.PrivFlags == Flags);
          } else if (Kind == RKG_HIST_ALLOC_HISTORY) {
            Ok = Ok && (Res.FlagsWddm2 == 0x00004001u) && (Res.SegSet == 0x1u) &&
                 (Res.PrivFlags == (Flags | (uint32_t)RKG_ALLOC_PRIV_F_UNCACHED));
          } else {
            Ok = Ok && (Res.PrivFlags == Flags);
          }
          Check(Ok, "priv flags 0x%04X shared=%u -> kind %u (want %u), flags2 0x%04X, set 0x%X, priv 0x%04X, "
                "why %u (want %u)", Flags, K, Res.Kind, Kind, Res.FlagsWddm2, Res.SegSet, Res.PrivFlags, Res.Why, Why);
        }
      }
    }
  }

  // 开发板实测：kmtprobe histbuf 建分配的私有标志 0x0040、设备分配（Flags.Resource 0）、4096 字节，驱动日志
  // "created 0/1: size 1000 … seg 1 sets r/w 1 e 0 flags2 4001 (cpuvis 1) priv flags 44"。判定给出同样的输出：
  // 历史缓冲，FlagsWddm2 0x4001（只有 HistoryBuffer 与 CpuVisible），段集合 0x1，私有标志并入 F_UNCACHED 成 0x44。
  // 这组输出满足 WDK 与 dxgmms2 的核对；系统随后回 0xC0000001 是设备没有经 Escape 打开历史缓冲开关，与输出无关。
  {
    RKG_HIST_ALLOC_IN  In;
    RKG_HIST_ALLOC_OUT Res;

    memset(&In, 0, sizeof(In));
    In.PrivFlags = 0x0040u;
    In.Resource = 0u;
    memset(&Res, 0xEE, sizeof(Res));
    RkgHistAllocVerdict(&In, &Res);
    Check(RKG_ALLOC_PRIV_F_HISTORY_BUFFER == 0x0040u && RKG_ALLOC_PRIV_F_UNCACHED == 0x0004u &&
          Res.Kind == RKG_HIST_ALLOC_HISTORY && Res.Why == RKG_HIST_ALLOC_E_NONE && Res.FlagsWddm2 == 0x00004001u &&
          Res.SegSet == 0x1u && Res.PrivFlags == 0x0044u,
          "[board] priv flags 0x0040, device allocation -> kind %u (want %u), flags2 0x%04X (want 0x4001), set 0x%X "
          "(want 0x1), priv 0x%04X (want 0x0044)", Res.Kind, (unsigned)RKG_HIST_ALLOC_HISTORY, Res.FlagsWddm2,
          Res.SegSet, Res.PrivFlags);
  }

  // 板上实测的私有标志：可显示候选 0x20 与修正档 0x21（docs/kmd/memory/allocations/testing.md 的 H22 一节）不带
  // 历史缓冲位，判定为普通分配、输出原样。
  for (N = 0u; N < 3u; N++) {
    static const uint32_t BoardFlags[] = { 0u, 0x20u, 0x21u };
    RKG_HIST_ALLOC_IN     In;
    RKG_HIST_ALLOC_OUT    Res;

    memset(&In, 0, sizeof(In));
    In.PrivFlags = BoardFlags[N];
    In.Resource = (N != 0u) ? 1u : 0u;                 // 0x20、0x21 都是资源分配（共享表面）的私有标志
    memset(&Res, 0xEE, sizeof(Res));
    RkgHistAllocVerdict(&In, &Res);
    Check(Res.Kind == RKG_HIST_ALLOC_PLAIN && Res.FlagsWddm2 == 0u && Res.SegSet == 0u &&
          Res.PrivFlags == BoardFlags[N], "[board] priv flags 0x%04X without F_HISTORY_BUFFER is a plain allocation "
          "(kind %u, flags2 0x%04X, set 0x%X, outputs unchanged)", BoardFlags[N], Res.Kind, Res.FlagsWddm2, Res.SegSet);
  }

  // 多个原因同时成立：按判定次序回先判到的那一个，标志在资源之前
  {
    static const struct {
      uint32_t Mods;
      uint32_t Resource;
      uint32_t Why;
    } OrderCase[] = {
      { RKG_ALLOC_PRIV_F_SCANOUT | RKG_ALLOC_PRIV_F_DISPLAYABLE, 0u, RKG_HIST_ALLOC_E_SCANOUT },
      { RKG_ALLOC_PRIV_F_SCANOUT_TEST | RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE, 0u, RKG_HIST_ALLOC_E_TEST },
      { RKG_ALLOC_PRIV_F_DISPLAYABLE, 1u, RKG_HIST_ALLOC_E_DISPLAY },
      { RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE, 1u, RKG_HIST_ALLOC_E_NOCPU },
    };
    RKG_HIST_ALLOC_IN  In;
    RKG_HIST_ALLOC_OUT Res;

    for (I = 0u; I < (uint32_t)(sizeof(OrderCase) / sizeof(OrderCase[0])); I++) {
      memset(&In, 0, sizeof(In));
      In.PrivFlags = (uint32_t)RKG_ALLOC_PRIV_F_HISTORY_BUFFER | OrderCase[I].Mods;
      In.Resource = OrderCase[I].Resource;
      memset(&Res, 0xEE, sizeof(Res));
      RkgHistAllocVerdict(&In, &Res);
      Check(Res.Kind == RKG_HIST_ALLOC_REJECT && Res.Why == OrderCase[I].Why,
            "priv flags 0x%04X shared=%u -> reject why %u (want %u, the flags are judged before the resource bit)",
            In.PrivFlags, In.Resource, Res.Why, OrderCase[I].Why);
    }
  }

  // 输入为空：按没有私有标志的普通分配处理
  {
    RKG_HIST_ALLOC_OUT Res;

    memset(&Res, 0xEE, sizeof(Res));
    RkgHistAllocVerdict(NULL, &Res);
    Check(Res.Kind == RKG_HIST_ALLOC_PLAIN && Res.PrivFlags == 0u,
          "no input -> plain allocation with no private flags");
  }

  // 回码的名字：每个原因各有一个非空且互不相同的名字，未知回码回 "?"；E_NONE 是 "no error"
  {
    uint32_t Codes[5];
    uint32_t A;
    uint32_t B;

    Codes[0] = RKG_HIST_ALLOC_E_SCANOUT;
    Codes[1] = RKG_HIST_ALLOC_E_TEST;
    Codes[2] = RKG_HIST_ALLOC_E_DISPLAY;
    Codes[3] = RKG_HIST_ALLOC_E_NOCPU;
    Codes[4] = RKG_HIST_ALLOC_E_SHARED;
    Ok = 1;
    for (A = 0u; Ok && A < 5u; A++) {
      Ok = (RkgHistAllocReason(Codes[A])[0] != '\0') && (strcmp(RkgHistAllocReason(Codes[A]), "?") != 0);
      for (B = A + 1u; Ok && B < 5u; B++) {
        Ok = (strcmp(RkgHistAllocReason(Codes[A]), RkgHistAllocReason(Codes[B])) != 0);
      }
    }
    Check(Ok && strcmp(RkgHistAllocReason(RKG_HIST_ALLOC_E_NONE), "no error") == 0 &&
          strcmp(RkgHistAllocReason(6u), "?") == 0,
          "each allocation refusal reason has its own non-empty name, an unknown code is \"?\"");
  }
}
