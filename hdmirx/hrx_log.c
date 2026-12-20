// hrx_log.c：采集驱动的日志——256 KB 内存环、工作项落盘与拒绝原因计数。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：HRX-CAP-AVS、HRX-CAP-CTRL
//
// 规则来源：[HRX-CAP-AVS] 的"日志"一节；[HRX-CAP] 的"日志与拒绝原因"一节。
// - 行格式 "[ssssss.uuuuuu] L hdmirx: 正文\n"（开机秒.微秒，L = E/W/I/D），纯 ASCII；
//   ≤ DISPATCH_LEVEL 都可以写环（ISR 只写环，不落盘）。
// - 落盘：工作项（CriticalWorkQueue，PASSIVE_LEVEL）把环里新增的行追加到
//   C:\rock5t\hdmirx\logs\hdmirx-kernel.log；文件到 8 MB 时关句柄、改名为 .1（覆盖旧的 .1）、
//   重开新文件；改名失败（有人不带 FILE_SHARE_DELETE 开着它）就接着写原文件，长过 9 MB 再试。
//   目录由安装脚本建（tools/install-resident.ps1 的采集驱动一步），打不开只警告一次，行先留在环里。
//   环被覆盖而没落过盘的部分，落盘时先补一行 overwritten 记号（与 driver/log.c 同一条规则）。
// - HrxLogPersist 同步落盘，供写 PMU、CRU、IOC、GRF 与接收控制器之前调用（PASSIVE_LEVEL）：
//   这些访问出错时整机停止响应，落盘后的文件最后一行就是出错前的最后一步。
// - HrxLogStopFile 在关机时调用：此后不再打开、写入文件，行只进环与调试输出（文件系统关闭之后
//   驱动不发起文件 I/O，[HRX-CAP-CTRL] 的"调用者"中的关机路径）。
// - HrxLogRejectOnce：同一原因（键为简短的字符串字面量）只在第一次出现时写行，其后只计数；
//   计数经诊断属性 STATE 显示（HRX_DIAG_STATE 的 Reject 表）。原因槽满后不再写行，只累计溢出次数。
// - 环、落盘中转与去重表都是静态数组（非分页），零初始化即已释放，与 driver/log.c 相同；
//   结构参照 driver/log.c（GPU 内核驱动的环形日志），按本驱动的容量与触发方式改写。

#include "hrx.h"
#include <ntstrsafe.h>
#include "hrx_diag.h"

#define HRX_LOG_RING_SIZE    (256u * 1024)              // 设计：内存环 256 KB
#define HRX_LOG_LINE_MAX     768u                       // 单行上限（栈上缓冲）
#define HRX_LOG_FLUSH_MAX    (64u * 1024)               // 单轮落盘最多取 64 KiB（与 driver/log.c 同值）
#define HRX_LOG_FILE         L"\\??\\C:\\rock5t\\hdmirx\\logs\\hdmirx-kernel.log"
#define HRX_LOG_FILE_OLD     L"\\??\\C:\\rock5t\\hdmirx\\logs\\hdmirx-kernel.log.1"
#define HRX_LOG_FILE_MAX     (8ull * 1024 * 1024)       // 设计：8 MB 轮转
#define HRX_LOG_ROTATE_RETRY (1ull * 1024 * 1024)       // 改名失败后推后的再试间隔
#define HRX_REJECT_SLOTS     HRX_DIAG_REJECT_SLOTS      // 原因槽数：与 STATE 出参的原因表同一个常量（去重键的个数见 hrx_diag.h）
#define HRX_REJECT_KEY_MAX   HRX_DIAG_REASON_MAX        // 键的长度上限（与原因文本同宽）

C_ASSERT((HRX_LOG_RING_SIZE & (HRX_LOG_RING_SIZE - 1)) == 0);

// ZwFlushBuffersFile 在 ntifs.h 里声明（ntoskrnl 导出）；本驱动只包含 ntddk.h，这里补一个同样的声明
NTSYSAPI NTSTATUS NTAPI ZwFlushBuffersFile(_In_ HANDLE FileHandle, _Out_ PIO_STATUS_BLOCK IoStatusBlock);

// FILE_RENAME_INFORMATION 只在 ntifs.h（同布局补一个，照 driver/log.c 的写法：RS1 起首成员是
// BOOLEAN/ULONG 联合，64 位下 RootDirectory 都在偏移 8）。FileRenameInformation 类用 ReplaceIfExists。
typedef struct _HRX_FILE_RENAME_INFORMATION {
    union {
        BOOLEAN ReplaceIfExists;
        ULONG   Flags;
    } u;
    HANDLE  RootDirectory;
    ULONG   FileNameLength;                            // FileName 的字节数
    WCHAR   FileName[1];
} HRX_FILE_RENAME_INFORMATION;

static CHAR       mRing[HRX_LOG_RING_SIZE];          // 字节环：[mTotal - 环大小, mTotal) 为有效内容
static ULONG64    mTotal;                            // 累计写入字节
static ULONG64    mPersisted;                        // 已写进文件的流位置
static KSPIN_LOCK mLock;                             // 环与 mPersisted 的锁（≤ DISPATCH 写入）
static KMUTEX     mFileMutex;                        // 落盘互斥：KMUTEX 不提升 IRQL，ZwWriteFile 要 PASSIVE
static BOOLEAN    mMutexReady;
static HANDLE     mFile;                             // 常开的日志文件句柄；NULL = 未开（下次落盘再试）
static ULONG64    mFileBytes;                        // 当前文件长度（打开时查、写入累加）
static ULONG64    mRotateAt = HRX_LOG_FILE_MAX;      // 长到这里就轮转（改名失败后推后 HRX_LOG_ROTATE_RETRY）
static BOOLEAN    mOpenWarned;                       // 打不开文件只警告一次
static CHAR       mChunk[HRX_LOG_FLUSH_MAX];         // 落盘中转（mFileMutex 保护）
static ULONG      mRotateFailCount;                  // 改名失败的累计次数（同一状态只写第一行）
static NTSTATUS   mRotateFailStatus;
static PIO_WORKITEM   mWorkItem;                     // Add 时建（IoAllocateWorkItem），Remove 时释放
static volatile LONG  mWorkQueued;                   // 1 = 工作项已排队（排队与回调经它互斥）
static volatile LONG  mWorkStopped;                  // Remove 之后不再排队
static volatile LONG  mFileStopped;                  // 1 = 关机时已关文件：此后不再打开、不再写文件

// 拒绝原因表（mRejectLock 保护）：同一键只在第一次写行，Count 为出现总次数
static KSPIN_LOCK mRejectLock;
static struct {
    CHAR  Key[HRX_REJECT_KEY_MAX];
    UCHAR KeyLen;                                    // 键的字节数（比较与展示都用它）
    ULONG Count;
} mReject[HRX_REJECT_SLOTS];
static ULONG mRejectUsed;
static ULONG mRejectOverflow;

static VOID   HrxFlushWorker(VOID);
static VOID   HrxFlushWorkItem(PDEVICE_OBJECT DeviceObject, PVOID Context);
static BOOLEAN HrxHasUnflushed(VOID);

// 有未落盘的内容时排一轮落盘。任何 IRQL 可调（只做排队）。
// 先占排队标志、再看是否已停：HrxLogDetachDevice 先置 mWorkStopped、等 mWorkQueued 归 0 才释放
// 工作项，所以占到标志之后看到"未停"时工作项一定还在。移除设备时信号线程若还没退出，它写日志
// 与移除同时进行，次序反过来会对已释放的工作项排队。
static VOID
HrxQueueFlush (VOID)
{
  if (InterlockedCompareExchange(&mWorkQueued, 1, 0) != 0) {
    return;
  }
  if (mWorkItem == NULL || InterlockedOr(&mWorkStopped, 0) != 0 || InterlockedOr(&mFileStopped, 0) != 0) {
    InterlockedExchange(&mWorkQueued, 0);
    return;
  }
  IoQueueWorkItem(mWorkItem, HrxFlushWorkItem, CriticalWorkQueue, NULL);
}

// 写一行进环。任何 ≤ DISPATCH_LEVEL 的 IRQL 可调用；正文为英文。
// 行同时送内核调试输出（前缀 "hdmirx: <级别字母> "，与进环前一致，上板串口直接可读）。
VOID
HrxLogLine (CHAR Level, PCSTR Format, ...)
{
  CHAR     Line[HRX_LOG_LINE_MAX];
  CHAR     PrefixStr[12];
  va_list  Ap;
  size_t   Len = 0;
  ULONG64  T;
  KIRQL    Irql;
  ULONG    Start;
  ULONG    First;

  if (KeGetCurrentIrql() > DISPATCH_LEVEL) {
    return;                                          // 中断级只改计数，不写日志
  }

  // 调试输出：保持原有的 "hdmirx: <级别字母> " 前缀与正文
  RtlCopyMemory(PrefixStr, "hdmirx: ", 8);
  PrefixStr[8] = Level;
  PrefixStr[9] = ' ';
  PrefixStr[10] = '\0';
  va_start(Ap, Format);
  vDbgPrintExWithPrefix(PrefixStr, DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, Format, Ap);
  va_end(Ap);

  // 进环的行：时间戳（开机秒.微秒，KeQueryInterruptTimePrecise 的返回值 100 ns 单位）+ 级别字母 + 正文
  // （出参是 24 MHz QPC 计数，不能拿来算时间）
  T = KeQueryInterruptTimePrecise(&T);
  (VOID)RtlStringCbPrintfA(Line, sizeof(Line), "[%6llu.%06llu] %c hdmirx: ",
                           (ULONG64)(T / 10000000), (ULONG64)((T % 10000000) / 10), Level);
  (VOID)RtlStringCbLengthA(Line, sizeof(Line), &Len);
  va_start(Ap, Format);
  (VOID)RtlStringCbVPrintfA(Line + Len, sizeof(Line) - Len - 1, Format, Ap);   // 过长就截断，留 1 字节给换行
  va_end(Ap);
  (VOID)RtlStringCbLengthA(Line, sizeof(Line), &Len);
  if (Len == 0 || Line[Len - 1] != '\n') {
    Line[Len++] = '\n';
    Line[Len] = '\0';
  }

  KeAcquireSpinLock(&mLock, &Irql);
  Start = (ULONG)(mTotal & (HRX_LOG_RING_SIZE - 1));
  First = (ULONG)min((ULONG)Len, HRX_LOG_RING_SIZE - Start);
  RtlCopyMemory(&mRing[Start], Line, First);
  if (Len > First) {
    RtlCopyMemory(&mRing[0], Line + First, Len - First);
  }
  mTotal += Len;
  KeReleaseSpinLock(&mLock, Irql);
  HrxQueueFlush();
}

// DriverEntry：初始化锁与互斥体（环是静态数组，无需分配）。
VOID
HrxLogInit (VOID)
{
  KeInitializeSpinLock(&mLock);
  KeInitializeSpinLock(&mRejectLock);
  KeInitializeMutex(&mFileMutex, 0);
  mMutexReady = TRUE;
}

// Add：建落盘工作项。失败时设备启动失败（没有工作项就没有落盘，日志只剩环与调试输出）。
NTSTATUS
HrxLogAttachDevice (PDEVICE_OBJECT DeviceObject)
{
  InterlockedExchange(&mWorkStopped, 0);
  mWorkItem = IoAllocateWorkItem(DeviceObject);
  if (mWorkItem == NULL) {
    HrxLogLine(HRX_LOG_ERROR, "log: IoAllocateWorkItem failed -> STATUS_INSUFFICIENT_RESOURCES");
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  return STATUS_SUCCESS;
}

// Remove：不再排队，等排队中的工作项执行完（最多 HRX_LOG_DETACH_WAIT_MS，逐 10 ms 按 hrx_calc.h 的
// HrxPollStep 判定），把剩余的行同步落盘并关文件。此时设备的其他回调与过滤器文件对象都已
// 结束，没有新的日志来源。到时限工作项仍在队或运行（卡在文件写入里）时写一行原因（只进环与
// 调试输出），工作项不释放（有意泄漏：它排队时引用着设备对象、运行时还要用它），也不再同步
// 落盘与关文件——它手里的落盘互斥体与文件句柄留给它；下一次添加设备另建工作项，落盘正常。
VOID
HrxLogDetachDevice (VOID)
{
  LARGE_INTEGER   Delay;
  LARGE_INTEGER   MutexWait;
  IO_STATUS_BLOCK Iosb;
  uint32_t        Since;
  uint32_t        Now;
  uint32_t        Poll;

  if (mWorkItem == NULL) {
    return;
  }
  InterlockedExchange(&mWorkStopped, 1);
  Delay.QuadPart = -(LONGLONG)10 * 10000;            // 10 ms 一轮，等工作项执行完（通常不到 1 ms）
  Since = (uint32_t)(KeQueryInterruptTime() / 10000ull);
  Now = Since;
  for (;;) {
    Poll = HrxPollStep((InterlockedOr(&mWorkQueued, 0) == 0) ? 1u : 0u, Now, Since, HRX_LOG_DETACH_WAIT_MS);
    if (Poll != HRX_POLL_AGAIN) {
      break;
    }
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    Now = (uint32_t)(KeQueryInterruptTime() / 10000ull);
  }
  if (HrxAsyncMayRelease(Poll) == 0u) {
    HrxLogLine(HRX_LOG_ERROR,
               "log: detach: the flush work item %p is still queued or running %u ms after the stop"
               " (limit %u ms, stuck in a file write); it is kept (leaked), the remaining lines stay"
               " in the memory ring and the log file is left to it",
               (PVOID)mWorkItem, Now - Since, HRX_LOG_DETACH_WAIT_MS);
    mWorkItem = NULL;
    return;
  }
  IoFreeWorkItem(mWorkItem);
  mWorkItem = NULL;
  HrxFlushWorker();                                  // 剩余的行同步落盘
  MutexWait.QuadPart = -(LONGLONG)HRX_LOG_FILE_MUTEX_WAIT_MS * 10000LL;
  if (KeWaitForSingleObject(&mFileMutex, Executive, KernelMode, FALSE, &MutexWait) != STATUS_SUCCESS) {
    return;                                          // 另一次落盘卡在文件写入里：句柄留给它
  }
  if (mFile != NULL) {
    (VOID)ZwFlushBuffersFile(mFile, &Iosb);
    ZwClose(mFile);
    mFile = NULL;
  }
  KeReleaseMutex(&mFileMutex, FALSE);
}

// 环里有效内容的最老流位置。
static ULONG64
HrxRingOldest (VOID)
{
  return (mTotal <= HRX_LOG_RING_SIZE) ? 0 : (mTotal - HRX_LOG_RING_SIZE);
}

// 从流位置 Pos 拷 Len 字节（调用者持 mLock，且 [Pos, Pos+Len) 在环内）。
static VOID
HrxCopyOut (ULONG64 Pos, PCHAR Out, ULONG Len)
{
  ULONG Start = (ULONG)(Pos & (HRX_LOG_RING_SIZE - 1));
  ULONG First = (ULONG)min(Len, HRX_LOG_RING_SIZE - Start);

  RtlCopyMemory(Out, &mRing[Start], First);
  if (Len > First) {
    RtlCopyMemory(Out + First, &mRing[0], Len - First);
  }
}

// 打开日志文件（追加写、写穿）。目录由安装脚本建；打不开回状态，由调用者警告一次。
static NTSTATUS
HrxOpenFile (PHANDLE File)
{
  UNICODE_STRING     Path;
  OBJECT_ATTRIBUTES  Oa;
  IO_STATUS_BLOCK    Iosb;

  RtlInitUnicodeString(&Path, HRX_LOG_FILE);
  InitializeObjectAttributes(&Oa, &Path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  return ZwCreateFile(File, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &Oa, &Iosb, NULL,
                      FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN_IF,
                      FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH | FILE_NON_DIRECTORY_FILE, NULL, 0);
}

// 轮转（持 mFileMutex，PASSIVE，mFile 已开）：关写句柄 → 以 DELETE 打开 → 改名为 .1（覆盖旧的）→
// 重开 HRX_LOG_FILE。改名失败也重开（还是原文件，接着写，mRotateAt 推后）。返回改名的状态，
// *ReopenStatus 回重开的状态。与 driver/log.c 的 GpuLogRotateLocked 同一做法。
static NTSTATUS
HrxRotateLocked (NTSTATUS *ReopenStatus, ULONG64 *OldBytes)
{
  static union {                                     // 联合保证 HANDLE 成员对齐；只在 mFileMutex 下用
    HRX_FILE_RENAME_INFORMATION Ri;
    UCHAR                       B[sizeof(HRX_FILE_RENAME_INFORMATION) + sizeof(HRX_LOG_FILE_OLD)];
  } RenameBuf;
  HRX_FILE_RENAME_INFORMATION *Ri = &RenameBuf.Ri;
  UNICODE_STRING     Path;
  OBJECT_ATTRIBUTES  Oa;
  IO_STATUS_BLOCK    Iosb;
  HANDLE             H = NULL;
  NTSTATUS           Status;

  *OldBytes = mFileBytes;
  ZwClose(mFile);
  mFile = NULL;

  RtlInitUnicodeString(&Path, HRX_LOG_FILE);
  InitializeObjectAttributes(&Oa, &Path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  Status = ZwCreateFile(&H, DELETE | SYNCHRONIZE, &Oa, &Iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
  if (NT_SUCCESS(Status)) {
    RtlZeroMemory(&RenameBuf, sizeof(RenameBuf));
    Ri->u.ReplaceIfExists = TRUE;
    Ri->RootDirectory = NULL;                        // FileName 是完整 NT 路径
    Ri->FileNameLength = sizeof(HRX_LOG_FILE_OLD) - sizeof(WCHAR);
    RtlCopyMemory(Ri->FileName, HRX_LOG_FILE_OLD, Ri->FileNameLength);
    Status = ZwSetInformationFile(H, &Iosb, Ri,
                                  (ULONG)(FIELD_OFFSET(HRX_FILE_RENAME_INFORMATION, FileName) + Ri->FileNameLength),
                                  FileRenameInformation);
    ZwClose(H);
  }

  *ReopenStatus = HrxOpenFile(&mFile);
  if (NT_SUCCESS(*ReopenStatus)) {
    FILE_STANDARD_INFORMATION Si;

    mFileBytes = NT_SUCCESS(ZwQueryInformationFile(mFile, &Iosb, &Si, sizeof(Si), FileStandardInformation))
                 ? (ULONG64)Si.EndOfFile.QuadPart : 0;
    mRotateAt = HRX_LOG_FILE_MAX;
  } else {
    mFile = NULL;                                    // 重开失败：下次落盘再试开
  }
  return Status;
}

// 落盘一轮（PASSIVE_LEVEL）：保证文件已开、按 64 KiB 块把环里新增的行追加进文件、
// 覆盖丢失先补记号、到 8 MB 轮转。工作项与 HrxLogPersist 都走这里，mFileMutex 串行。
// 互斥体最多等 HRX_LOG_FILE_MUTEX_WAIT_MS：另一次落盘卡在文件写入里时不跟着等，这一轮不落盘
// 直接返回（行留在环里，下一轮再落）。
static VOID
HrxFlushWorker (VOID)
{
  LARGE_INTEGER    MutexWait;
  IO_STATUS_BLOCK  Iosb;
  LARGE_INTEGER    Off;
  NTSTATUS         OpenStatus = STATUS_SUCCESS;
  BOOLEAN          OpenFailed = FALSE;
  NTSTATUS         WriteStatus = STATUS_SUCCESS;
  BOOLEAN          Rotated = FALSE;
  NTSTATUS         RotStatus = STATUS_SUCCESS;
  NTSTATUS         RotReopen = STATUS_SUCCESS;
  ULONG64          RotOldBytes = 0;
  BOOLEAN          RotLogFail = FALSE;               // 本次改名失败要写一行（同一状态只写第一次）
  KIRQL            Irql;

  if (!mMutexReady || KeGetCurrentIrql() != PASSIVE_LEVEL || InterlockedOr(&mFileStopped, 0) != 0) {
    return;
  }
  MutexWait.QuadPart = -(LONGLONG)HRX_LOG_FILE_MUTEX_WAIT_MS * 10000LL;
  if (KeWaitForSingleObject(&mFileMutex, Executive, KernelMode, FALSE, &MutexWait) != STATUS_SUCCESS) {
    return;                                          // 另一次落盘卡在文件写入里：行留在环里
  }
  if (InterlockedOr(&mFileStopped, 0) != 0) {
    KeReleaseMutex(&mFileMutex, FALSE);              // 等锁期间关机路径已关文件
    return;
  }
  if (mFile == NULL) {
    OpenStatus = HrxOpenFile(&mFile);
    if (!NT_SUCCESS(OpenStatus)) {
      OpenFailed = !mOpenWarned;
      mOpenWarned = TRUE;
    }
  }

  while (mFile != NULL) {
    ULONG   N;
    ULONG64 Oldest;
    ULONG64 Lost = 0;

    // 被环覆盖而没落过盘的部分：先写一行 overwritten 记号，再从最老的内容继续
    KeAcquireSpinLock(&mLock, &Irql);
    Oldest = HrxRingOldest();
    if (mPersisted < Oldest) {
      Lost = Oldest - mPersisted;
      mPersisted = Oldest;
    }
    N = (ULONG)min(mTotal - mPersisted, (ULONG64)HRX_LOG_FLUSH_MAX);
    if (N != 0) {
      HrxCopyOut(mPersisted, mChunk, N);
    }
    KeReleaseSpinLock(&mLock, Irql);

    if (Lost != 0) {
      CHAR    Marker[96];
      size_t  MLen = 0;

      RtlStringCbPrintfA(Marker, sizeof(Marker), "hdmirx: W log: %llu bytes overwritten before they were saved\n", Lost);
      (VOID)RtlStringCbLengthA(Marker, sizeof(Marker), &MLen);
      Off.HighPart = -1;
      Off.LowPart = FILE_WRITE_TO_END_OF_FILE;
      if (NT_SUCCESS(ZwWriteFile(mFile, NULL, NULL, NULL, &Iosb, Marker, (ULONG)MLen, &Off, NULL))) {
        mFileBytes += MLen;
      }
    }

    // 轮转判断在写这一块之前（环里没新内容也判一次；一次落盘最多轮转一次）
    if (!Rotated && mFileBytes >= mRotateAt) {
      Rotated = TRUE;
      RotOldBytes = mFileBytes;
      RotStatus = HrxRotateLocked(&RotReopen, &RotOldBytes);
      if (mFile == NULL) {
        break;                                       // 重开失败：这一轮不再写，下次落盘再试开
      }
    }

    if (N == 0) {
      break;
    }
    Off.HighPart = -1;
    Off.LowPart = FILE_WRITE_TO_END_OF_FILE;
    WriteStatus = ZwWriteFile(mFile, NULL, NULL, NULL, &Iosb, mChunk, N, &Off, NULL);
    if (!NT_SUCCESS(WriteStatus)) {
      ZwClose(mFile);
      mFile = NULL;
      break;
    }
    mPersisted += N;
    mFileBytes += N;
  }
  if (mFile != NULL) {
    (VOID)ZwFlushBuffersFile(mFile, &Iosb);
  }
  // 轮转的记账在锁内做，日志行在锁外写：同一个改名状态只写第一行，之后只计数
  if (Rotated) {
    if (NT_SUCCESS(RotStatus)) {
      if (mRotateFailCount != 0) {
        HrxLogLine(HRX_LOG_INFO, "log: rotated at %llu bytes (limit %llu): previous file renamed to hdmirx-kernel.log.1; "
                   "reopen 0x%08X; %u earlier attempt(s) failed (last 0x%08X)",
                   RotOldBytes, (ULONG64)HRX_LOG_FILE_MAX, RotReopen, mRotateFailCount, mRotateFailStatus);
        mRotateFailCount = 0;
        mRotateFailStatus = STATUS_SUCCESS;
      } else {
        HrxLogLine(HRX_LOG_INFO, "log: rotated at %llu bytes (limit %llu): previous file renamed to hdmirx-kernel.log.1; reopen 0x%08X",
                   RotOldBytes, (ULONG64)HRX_LOG_FILE_MAX, RotReopen);
      }
    } else {
      mRotateAt = RotOldBytes + HRX_LOG_ROTATE_RETRY;
      if (RotStatus != mRotateFailStatus || mRotateFailCount == 0) {
        RotLogFail = TRUE;                           // 新的失败状态：写第一行；同一个状态之后只累计
        mRotateFailStatus = RotStatus;
        mRotateFailCount = 1;
      } else {
        mRotateFailCount++;
      }
    }
  }
  KeReleaseMutex(&mFileMutex, FALSE);

  // 警告与轮转行写在锁外（写环不需要文件锁，下一轮落盘进文件）
  if (OpenFailed) {
    HrxLogLine(HRX_LOG_WARNING, "log: cannot open the live log file (status 0x%08X); ring buffer only", OpenStatus);
  }
  if (!NT_SUCCESS(WriteStatus)) {
    HrxLogLine(HRX_LOG_WARNING, "log: write to the live log file failed (status 0x%08X); file closed", WriteStatus);
  }
  if (RotLogFail) {
    HrxLogLine(HRX_LOG_WARNING, "log: rotation at %llu bytes failed (rename status 0x%08X, reopen 0x%08X); still appending, next attempt at %llu bytes",
               RotOldBytes, RotStatus, RotReopen, mRotateAt);
  }
}

// 同步落盘（PASSIVE_LEVEL）：供写 PMU、CRU、IOC、GRF 与接收控制器之前调用。
VOID
HrxLogPersist (VOID)
{
  HrxFlushWorker();
}

// 关机（PASSIVE_LEVEL）：此后不再打开、不再写文件，也不再排落盘工作项；行仍进内存环与
// 内核调试输出。Flush 为 1 时先同步落盘一次再关文件：关机通知在文件系统关闭之前，用这一种。
// Flush 为 0 时只置位、不改动文件（连关句柄也不做）：系统关机时的进入 D3 在文件系统关闭之后
// 到达，这时没收到过关机通知的话用这一种，使驱动不再发起任何文件 I/O。
// 落盘互斥体最多等 1 秒：另一次落盘卡在文件写入里时不跟着等，置位后直接返回（文件句柄留着）。
VOID
HrxLogStopFile (int Flush)
{
  LARGE_INTEGER   Timeout;
  IO_STATUS_BLOCK Iosb;

  if (!mMutexReady || KeGetCurrentIrql() != PASSIVE_LEVEL || InterlockedOr(&mFileStopped, 0) != 0) {
    return;
  }
  if (Flush == 0) {
    InterlockedExchange(&mFileStopped, 1);
    return;
  }
  HrxFlushWorker();
  InterlockedExchange(&mFileStopped, 1);
  Timeout.QuadPart = -10000000LL;                    // 1 秒
  if (KeWaitForSingleObject(&mFileMutex, Executive, KernelMode, FALSE, &Timeout) != STATUS_SUCCESS) {
    return;
  }
  if (mFile != NULL) {
    (VOID)ZwFlushBuffersFile(mFile, &Iosb);
    ZwClose(mFile);
    mFile = NULL;
  }
  KeReleaseMutex(&mFileMutex, FALSE);
}

// 工作项本体（CriticalWorkQueue，PASSIVE_LEVEL）：落盘一轮，然后按剩余内容决定是否再排一轮。
static VOID
HrxFlushWorkItem (PDEVICE_OBJECT DeviceObject, PVOID Context)
{
  UNREFERENCED_PARAMETER(DeviceObject);
  UNREFERENCED_PARAMETER(Context);

  HrxFlushWorker();
  InterlockedExchange(&mWorkQueued, 0);
  if (HrxHasUnflushed()) {
    HrxQueueFlush();                                 // 落盘期间写进的行再排一轮（与 HrxQueueFlush 不会同时抢到）
  }
}

// 环里有没有还没落盘的内容（工作项的收尾判断用）。
static BOOLEAN
HrxHasUnflushed (VOID)
{
  KIRQL   Irql;
  BOOLEAN Has;

  KeAcquireSpinLock(&mLock, &Irql);
  Has = (BOOLEAN)(mTotal > mPersisted);
  KeReleaseSpinLock(&mLock, Irql);
  return Has;
}

// 诊断属性 LOG 的读取：从流位置 *From 起把环里的内容拷进 Out（至多 OutLen 字节，Out 是内核缓冲）。
// *From 早于环里最老的内容时从最老处起，跳过的字节数记进 *Dropped（被覆盖没落过盘的部分由落盘补记号）。
// *Copied = 实拷字节数；返回后 *From 指向下一位置（再读的入参）。任何 IRQL 可调。
VOID
HrxLogRead (ULONG64 *From, PCHAR Out, ULONG OutLen, ULONG *Copied, ULONG64 *Dropped)
{
  KIRQL   Irql;
  ULONG64 F;
  ULONG64 Oldest;
  ULONG   N;

  *Copied = 0;
  *Dropped = 0;
  KeAcquireSpinLock(&mLock, &Irql);
  F = *From;
  Oldest = HrxRingOldest();
  if (F > mTotal) {
    F = mTotal;
  }
  if (F < Oldest) {
    *Dropped = Oldest - F;
    F = Oldest;
  }
  N = (ULONG)min(mTotal - F, (ULONG64)OutLen);
  if (N != 0) {
    HrxCopyOut(F, Out, N);
  }
  KeReleaseSpinLock(&mLock, Irql);
  *From = F + N;
  *Copied = N;
}

// 同一原因的拒绝只写第一次，其后只计数（"日志与拒绝原因"）。
// Reason 是简短的字符串字面量（≤ HRX_REJECT_KEY_MAX - 1 字符），同一原因传同一个字面量；
// 第一次出现时写一行 "<Reason>: <Format 的展开>"，其后调用只把计数加一。槽满后不再写行，
// 只累计溢出次数（mRejectOverflow，经 STATE 显示）。任何 IRQL 可调。
VOID
HrxLogRejectOnce (CHAR Level, PCSTR Reason, PCSTR Format, ...)
{
  CHAR     Body[HRX_LOG_LINE_MAX - 96];              // 留出行首前缀与 "<Reason>: "
  va_list  Ap;
  size_t   Len = 0;
  KIRQL    Irql;
  ULONG    i;
  BOOLEAN  Stored = FALSE;

  if (!NT_SUCCESS(RtlStringCbLengthA(Reason, HRX_REJECT_KEY_MAX, &Len))) {
    Len = HRX_REJECT_KEY_MAX - 1;                    // 过长的键：按前 63 字节比较与存放（键应为短字面量）
  }
  KeAcquireSpinLock(&mRejectLock, &Irql);
  for (i = 0; i < mRejectUsed; i++) {
    if (mReject[i].KeyLen == (UCHAR)Len && RtlCompareMemory(mReject[i].Key, Reason, Len) == Len) {
      mReject[i].Count++;
      KeReleaseSpinLock(&mRejectLock, Irql);
      return;
    }
  }
  if (mRejectUsed < HRX_REJECT_SLOTS) {
    RtlCopyMemory(mReject[mRejectUsed].Key, Reason, Len);
    mReject[mRejectUsed].KeyLen = (UCHAR)Len;
    mReject[mRejectUsed].Count = 1;
    mRejectUsed++;
    Stored = TRUE;
  } else {
    mRejectOverflow++;
  }
  KeReleaseSpinLock(&mRejectLock, Irql);

  if (!Stored) {
    return;
  }
  va_start(Ap, Format);
  (VOID)RtlStringCbVPrintfA(Body, sizeof(Body), Format, Ap);
  va_end(Ap);
  HrxLogLine(Level, "%s: %s", Reason, Body);
}

// 诊断属性 STATE 读取拒绝原因表（自旋锁内拷出，Out 是内核缓冲）。
// 出参类型与 HRX_DIAG_STATE 的字段一致（uint32_t，即内核的 unsigned int）。
VOID
HrxLogGetRejects (HRX_DIAG_REJECT *Out, unsigned int OutMax, unsigned int *Used, unsigned int *Overflow)
{
  KIRQL Irql;
  ULONG i;

  *Used = 0;
  *Overflow = 0;
  KeAcquireSpinLock(&mRejectLock, &Irql);
  *Used = mRejectUsed;
  *Overflow = mRejectOverflow;
  for (i = 0; i < mRejectUsed && i < OutMax; i++) {
    RtlZeroMemory(&Out[i], sizeof(Out[i]));
    RtlCopyMemory(Out[i].Reason, mReject[i].Key, mReject[i].KeyLen);
    Out[i].Count = mReject[i].Count;
  }
  KeReleaseSpinLock(&mRejectLock, Irql);
}
