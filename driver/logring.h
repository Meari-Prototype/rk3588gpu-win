// logring.h：日志环里几段能在电脑上编的纯逻辑——环大小、落盘阈值与读环一次的上限、最老内容的位置、落盘唤醒的阈值判断、
// overwritten 记号行的拼法，文件轮转的上限与份数取值、轮转的判断与改名计划、改名失败后的下一次阈值、rotated 记号行的拼法。
// 文档：KMD-DIAG-KLOG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 编译约束同 gpuclk.h：不引用 ntddk.h，内核（driver/log.c）与主机单测（test/hosttest_core.c 的 KMD-DIAG-KLOG 组）编同一份；
// 定宽整数取 rk3588gpu_wddm.h 的双模式定义。环、文件、互斥量都在 log.c，这里只放常量与纯计算：最老内容在哪、
// 该不该叫醒、记号行长什么样。
#pragma once

#include "rk3588gpu_wddm.h"

// 环大小（2 的幂）、落盘唤醒阈值、一轮落盘从环里取多少
// 环取 2 MB：GPU 自己出显示时，dwm 大块映射与销毁期间 0.3 s 内写进 746 KB，256 KB 的环装不下（开发板实测丢 75453 字节）。
// 唤醒阈值取固定 128 KB，不取环的一半：文件落后环的量因此不随环变大（仍是 128 KB 加一轮落盘的量）。
#define GPU_LOG_RING_SIZE     0x200000u                // 2 MB
#define GPU_LOG_PERSIST_HIGH  0x20000u                 // 128 KB：固定值，不随环大小变
#define GPU_LOG_CHUNK         0x10000u                 // 64 KiB：一轮落盘取多少
// 读环一次最多取多少：GpuLogRead 在自旋锁内只把它拷进非分页暂存区，放锁后才写调用者的缓冲。
// 取 64 KiB 与一环落盘相同，所有读取者都按块循环（gpudiag 每次 GET_LOG 取 64 KiB，CollectDbgInfo 与
// CollectDiagnosticInfo 不超过 16 KiB），锁内拷贝的时长因此有上界。
#define GPU_LOG_READ_MAX      0x10000u                 // 64 KiB

// 日志文件的上限与保留份数：由服务键 Parameters 下的 LogFileMaxMB 与 LogFilesKeep 给出，缺省 64 MiB 与 4 份。
// 份数含当前正在写的那份：4 份就是当前文件与 .log.1、.log.2、.log.3。上下限的理由见 docs/kmd/diagnostics/kernel-log/design.md。
#define GPU_LOG_FILE_MB_DEFAULT  64u                   // 缺省的单份上限（MiB）
#define GPU_LOG_FILE_MB_MIN      8u                    // 下限：调试级速率下约 3 s 一份，更小就整天在轮转
#define GPU_LOG_FILE_MB_MAX      512u                  // 上限：单份再大时读一遍要等很久，一次丢掉的证据也更多
#define GPU_LOG_KEEP_DEFAULT     4u                    // 缺省的份数（含当前文件）
#define GPU_LOG_KEEP_MIN         2u                    // 下限：1 份等于不留旧文件
#define GPU_LOG_KEEP_MAX         8u                    // 上限：后缀到 .log.7，磁盘占用按两个上限算不超过 4 GiB

// 环里最老内容的流位置：累计写入不到一个环时从 0 起
static uint64_t
GpuLogRingOldest (uint64_t Total, uint32_t Size)
{
  return (Total > Size) ? Total - Size : 0;
}

// 该不该叫醒落盘：Total = 累计写入字节，Persisted = 已落盘的流位置，Mark = 上次叫醒时的位置。
// 两个条件都要：①环里没落盘的够多；②距上次叫醒又新写了够多。文件打不开时①一直成立，靠②把叫醒限成每 Threshold 字节一次，
// 否则每一行都要叫一次。
static int
GpuLogShouldWake (uint64_t Total, uint64_t Persisted, uint64_t Mark, uint32_t Threshold)
{
  if (Persisted > Total || Mark > Total) {
    return 0;                                          // 位置不会超前；真超前了按"不叫"处理
  }
  return (Total - Persisted >= Threshold) && (Total - Mark >= Threshold);
}

// [From, End) 里有没有写入过级别为 W/E 的行。LastWarnAt = 最近一行 W/E 的行首流位置 + 1（0 = 还没有），写入时记下；
// 判定只比两个数，不逐字节扫环。
static int
GpuLogWarnSince (uint64_t LastWarnAt, uint64_t From, uint64_t End)
{
  return (LastWarnAt != 0 && LastWarnAt - 1 >= From && LastWarnAt - 1 < End) ? 1 : 0;
}

// 该不该轮转。FileBytes = 文件当前长度，RotateAt = 阈值（改名失败后是推后的值）。
// AtLineStart = 文件里上一个字节是不是换行，More = 环里还有没有没写的数据。
// 到阈值就该转：判断在每一轮落盘都做，没有新数据时也做；文件里上一个字节不是换行时，仅在 More 为真时等下一块，
// 没有更多数据就在半行处断开（一直等下去就永远不轮转）。
static int
GpuLogShouldRotate (uint64_t FileBytes, uint64_t RotateAt, int AtLineStart, int More)
{
  if (FileBytes < RotateAt) {
    return 0;
  }
  return (AtLineStart || !More) ? 1 : 0;
}

// 改名失败后的下一次阈值 = 当前长度 + Retry（Retry 是 GPU_LOG_ROTATE_RETRY）。
// 按当前长度起算而不是按阈值起算：失败期间文件还在长，按阈值起算会每轮都试一次改名。
static uint64_t
GpuLogNextRotateAt (uint64_t FileBytes, uint64_t Retry)
{
  return (FileBytes > (uint64_t)-1 - Retry) ? (uint64_t)-1 : FileBytes + Retry;
}

// 注册表给的 MiB 数换成字节数。取值不在 [GPU_LOG_FILE_MB_MIN, GPU_LOG_FILE_MB_MAX] 里时回缺省值，
// *Bad 置 1（在范围内置 0），调用者据此写一行警告、按缺省值继续。
static uint64_t
GpuLogLimitBytes (uint32_t Mb, int *Bad)
{
  *Bad = 0;
  if (Mb < GPU_LOG_FILE_MB_MIN || Mb > GPU_LOG_FILE_MB_MAX) {
    *Bad = 1;
    Mb = GPU_LOG_FILE_MB_DEFAULT;
  }
  return (uint64_t)Mb * 1024ull * 1024ull;
}

// 注册表给的份数（含当前文件）。不在 [GPU_LOG_KEEP_MIN, GPU_LOG_KEEP_MAX] 里时回缺省值，*Bad 置 1
// （在范围内置 0）。
static uint32_t
GpuLogKeepFiles (uint32_t Keep, int *Bad)
{
  *Bad = 0;
  if (Keep < GPU_LOG_KEEP_MIN || Keep > GPU_LOG_KEEP_MAX) {
    *Bad = 1;
    Keep = GPU_LOG_KEEP_DEFAULT;
  }
  return Keep;
}

// 轮转的一步：From = 0 表示当前正在写的文件，k 表示 rk3588gpu-kernel.log.k；To = 0 表示把 From 删掉。
typedef struct {
  uint32_t From;
  uint32_t To;
} GPU_LOG_ROTATE_STEP;

// 保留 Keep 份（含当前文件）时的轮转步骤：先删掉最老的一份 .log.<Keep-1>，再把留给下一代的那几份依次后移一位
// （.log.<Keep-2> 改名为 .log.<Keep-1>，……，.log.1 改名为 .log.2），最后把当前文件改名为 .log.1。
// 步骤按这个顺序写进 Steps（最多 Max 步），返返回步数；Keep 越界或放不下时返回 0，调用者不轮转。
static uint32_t
GpuLogRotatePlan (uint32_t Keep, GPU_LOG_ROTATE_STEP *Steps, uint32_t Max)
{
  uint32_t N = 0;
  uint32_t g;

  if (Steps == 0 || Keep < GPU_LOG_KEEP_MIN || Keep > GPU_LOG_KEEP_MAX || Max < Keep) {
    return 0;
  }
  Steps[N].From = Keep - 1;                          // 最老的一份：没有更老的接替，删除
  Steps[N].To = 0;
  N++;
  for (g = Keep - 1; g >= 2; g--) {
    Steps[N].From = g - 1;                           // 后移一位，给年轻一代腾出位置
    Steps[N].To = g;
    N++;
  }
  Steps[N].From = 0;                                 // 当前文件成为第 1 代
  Steps[N].To = 1;
  N++;
  return N;
}

// 十进制数字写进 Out，返回位数（最多 20 位）。Out 至少 20 字节。两个记号行都用它
static uint32_t
GpuLogDec (char *Out, uint64_t V)
{
  char     Tmp[20];
  uint32_t N = 0;
  uint32_t i;

  do {
    Tmp[N++] = (char)('0' + (V % 10u));
    V /= 10u;
  } while (V != 0);
  for (i = 0; i < N; i++) {
    Out[i] = Tmp[N - 1 - i];
  }
  return N;
}

// overwritten 记号行：Lost = 被覆盖的字节数，AtLineStart = 文件里上一个字节是不是换行。
// 上一个字节不是换行（环覆盖把一段截在半行上）时行首补一个 '\n'，记号总在行首，按行截段的脚本不会把记号黏在消息后面。
// 返回写进 Buf 的字节数；BufLen 不够或 Buf 为空时返回 0，调用者别写。
#define GPU_LOG_MARK_HEAD     "--- rk3588gpu: "
#define GPU_LOG_MARK_TAIL     " log bytes overwritten before they reached the file\n"
#define GPU_LOG_MARK_MAX      96u                      // 15 + 20（2^64 的十进制位数）+ 52 + 1

static uint32_t
GpuLogOverwrittenMarker (char *Buf, uint32_t BufLen, uint64_t Lost, int AtLineStart)
{
  char     Num[20];
  uint32_t Head = (uint32_t)(sizeof(GPU_LOG_MARK_HEAD) - 1);
  uint32_t Tail = (uint32_t)(sizeof(GPU_LOG_MARK_TAIL) - 1);
  uint32_t Digits = GpuLogDec(Num, Lost);
  uint32_t Need;
  uint32_t Pos = 0;
  uint32_t i;

  Need = Head + Digits + Tail + (AtLineStart ? 0u : 1u);
  if (Buf == 0 || BufLen < Need) {
    return 0;
  }
  if (!AtLineStart) {
    Buf[Pos++] = '\n';
  }
  for (i = 0; i < Head; i++) {
    Buf[Pos++] = GPU_LOG_MARK_HEAD[i];
  }
  for (i = 0; i < Digits; i++) {
    Buf[Pos++] = Num[i];
  }
  for (i = 0; i < Tail; i++) {
    Buf[Pos++] = GPU_LOG_MARK_TAIL[i];
  }
  return Pos;
}

// 轮转后新文件的第一行，OldBytes = 改名前的长度。与 overwritten 记号一样不是 "[时间] L" 格式，
// 按行数截段的脚本不会把它算成 E/W 行。返回写进 Buf 的字节数；BufLen 不够或 Buf 为空时返回 0，调用者别写。
#define GPU_LOG_ROTATE_HEAD   "--- rk3588gpu: log rotated, previous "
#define GPU_LOG_ROTATE_TAIL   " bytes are in rk3588gpu-kernel.log.1\n"
#define GPU_LOG_ROTATE_MAX    96u                      // 37 + 20（2^64 的十进制位数）+ 37

static uint32_t
GpuLogRotateMarker (char *Buf, uint32_t BufLen, uint64_t OldBytes)
{
  char     Num[20];
  uint32_t Head = (uint32_t)(sizeof(GPU_LOG_ROTATE_HEAD) - 1);
  uint32_t Tail = (uint32_t)(sizeof(GPU_LOG_ROTATE_TAIL) - 1);
  uint32_t Digits = GpuLogDec(Num, OldBytes);
  uint32_t Need = Head + Digits + Tail;
  uint32_t Pos = 0;
  uint32_t i;

  if (Buf == 0 || BufLen < Need) {
    return 0;
  }
  for (i = 0; i < Head; i++) {
    Buf[Pos++] = GPU_LOG_ROTATE_HEAD[i];
  }
  for (i = 0; i < Digits; i++) {
    Buf[Pos++] = Num[i];
  }
  for (i = 0; i < Tail; i++) {
    Buf[Pos++] = GPU_LOG_ROTATE_TAIL[i];
  }
  return Pos;
}
