// aud_log.c：输入音频驱动的日志——64 KB 内存环、工作项落盘与拒绝原因计数（[HRX-CAP-AUD] 的"输入音频驱动"）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：HRX-CAP-AUD
//
// 参照 hdmirx/hrx_log.c 另写的精简版（两个工程不共用源文件，避免互相依赖）：
//   - 行格式 "[ssssss.uuuuuu] L hdmirxaud: 正文\n"（开机秒.微秒，L = E/W/I/D），纯 ASCII；
//     <= DISPATCH_LEVEL 都可以写环（回调在 ExNotifyCallback 的调用者 IRQL 上运行）。
//   - 落盘：工作项（CriticalWorkQueue，PASSIVE_LEVEL）把环里新增的行追加到
//     C:\rock5t\hdmirx\logs\hdmirxaud-kernel.log（与采集驱动的 hdmirx-kernel.log 同目录，目录由
//     tools/install-resident.ps1 建）；文件到 4 MB 时改名 .1 并重开，改名失败接着写原文件、
//     再试间隔 1 MB。打不开文件只警告一次，行先留在环里。
//   - AudLogPersist 同步落盘：写 I2S7 与 CRU 之前调用（这些访问出错时整机停止响应，
//     落盘后的文件最后一行就是出错前的最后一步）。
//   - AudLogStopFile：此后不再打开、写文件（Flush 参数两态照 hdmirx/hrx_log.c）。调用处是系统关机的
//     关机通知（aud_driver.c 的 AudEvtWdmIrpPreprocessShutdown，Flush 为 1：先把环里的行写进文件、
//     再关文件）、离开 D0（AudEvtD0Exit，为 0）与设备对象删除时的上下文清理。
//   - 收尾的等待有时限：等落盘工作项最多 AUD_LOG_DETACH_WAIT_MS，等落盘互斥体最多
//     AUD_LOG_FILE_MUTEX_WAIT_MS（aud_calc.h；取值与 hdmirx/hrx_log.c 相同）。
//   - AudLogRejectOnce：同一原因只在第一次写行，其后只计数（本驱动没有诊断属性，计数留在内存）。
// 与 hdmirx/hrx_log.c 相比去掉：诊断属性的 HrxLogRead 与拒绝表导出、8 MB/64 KiB 的大容量参数。

#include "aud.h"
#include <ntstrsafe.h>

// ZwFlushBuffersFile 在 ntifs.h 里声明（ntoskrnl 导出）；本驱动只包含 ntddk.h，这里补一个同样的声明
NTSYSAPI NTSTATUS NTAPI ZwFlushBuffersFile(_In_ HANDLE FileHandle, _Out_ PIO_STATUS_BLOCK IoStatusBlock);

// FILE_RENAME_INFORMATION 只在 ntifs.h（同布局补一个，照 hdmirx/hrx_log.c：RS1 起首成员是
// BOOLEAN/ULONG 联合，64 位下 RootDirectory 都在偏移 8）。FileRenameInformation 类用 ReplaceIfExists。
typedef struct _AUD_FILE_RENAME_INFORMATION {
    union {
        BOOLEAN ReplaceIfExists;
        ULONG   Flags;
    } u;
    HANDLE  RootDirectory;
    ULONG   FileNameLength;                            // FileName 的字节数
    WCHAR   FileName[1];
} AUD_FILE_RENAME_INFORMATION;

#define AUD_LOG_RING_SIZE    (64u * 1024)               // 设计：内存环 64 KB
#define AUD_LOG_LINE_MAX     512u                       // 单行上限（栈上缓冲）
#define AUD_LOG_FLUSH_MAX    (32u * 1024)               // 单轮落盘最多取 32 KiB
#define AUD_LOG_FILE         L"\\??\\C:\\rock5t\\hdmirx\\logs\\hdmirxaud-kernel.log"
#define AUD_LOG_FILE_OLD     L"\\??\\C:\\rock5t\\hdmirx\\logs\\hdmirxaud-kernel.log.1"
#define AUD_LOG_FILE_MAX     (4ull * 1024 * 1024)       // 设计：4 MB 轮转
#define AUD_LOG_ROTATE_RETRY (1ull * 1024 * 1024)       // 改名失败后推后的再试间隔
#define AUD_REJECT_SLOTS     32                         // 原因槽数（本驱动的去重键个位数，32 个够用）
#define AUD_REJECT_KEY_MAX   64                         // 键的长度上限

C_ASSERT((AUD_LOG_RING_SIZE & (AUD_LOG_RING_SIZE - 1)) == 0);

static CHAR       mRing[AUD_LOG_RING_SIZE];          // 字节环：[mTotal - 环大小, mTotal) 为有效内容
static ULONG64    mTotal;                            // 累计写入字节
static ULONG64    mPersisted;                        // 已写进文件的流位置
static KSPIN_LOCK mLock;                             // 环与 mPersisted 的锁（<= DISPATCH 写入）
static KMUTEX     mFileMutex;                        // 落盘互斥：KMUTEX 不提升 IRQL，ZwWriteFile 要 PASSIVE
static BOOLEAN    mMutexReady;
static HANDLE     mFile;                             // 常开的日志文件句柄；NULL = 未开（下次落盘再试）
static ULONG64    mFileBytes;                        // 当前文件长度（打开时查、写入累加）
static ULONG64    mRotateAt = AUD_LOG_FILE_MAX;      // 长到这里就轮转（改名失败后推后 AUD_LOG_ROTATE_RETRY）
static BOOLEAN    mOpenWarned;                       // 打不开文件只警告一次
static CHAR       mChunk[AUD_LOG_FLUSH_MAX];         // 落盘中转（mFileMutex 保护）
static ULONG      mRotateFailCount;                  // 改名失败的累计次数（同一状态只写第一行）
static NTSTATUS   mRotateFailStatus;
static PIO_WORKITEM   mWorkItem;                     // PrepareHardware 建（IoAllocateWorkItem），ReleaseHardware 释放
static volatile LONG  mWorkQueued;                   // 1 = 工作项已排队（排队与回调经它互斥）
static volatile LONG  mWorkStopped;                  // 1 = 不再排队（释放工作项之前置位）
static volatile LONG  mFileStopped;                  // 1 = 关机时已关文件：此后不再打开、不再写文件

// 拒绝原因表（mRejectLock 保护）：同一键只在第一次写行，Count 为出现总次数
static KSPIN_LOCK mRejectLock;
static struct {
    CHAR  Key[AUD_REJECT_KEY_MAX];
    UCHAR KeyLen;                                    // 键的字节数（比较用）
    ULONG Count;
} mReject[AUD_REJECT_SLOTS];
static ULONG mRejectUsed;
static ULONG mRejectOverflow;

static VOID   AudFlushWorker(VOID);
static VOID   AudFlushWorkItem(PDEVICE_OBJECT DeviceObject, PVOID Context);
static BOOLEAN AudHasUnflushed(VOID);

// 有未落盘的内容时排一轮落盘。任何 IRQL 可调（只做排队）。
// 先占排队标志、再看是否已停：AudLogDetachDevice 先置 mWorkStopped、等 mWorkQueued 归 0 才释放
// 工作项，所以占到标志之后看到"未停"时工作项一定还在（照 hdmirx/hrx_log.c 的 HrxQueueFlush）。
static VOID
AudQueueFlush (VOID)
{
  if (InterlockedCompareExchange(&mWorkQueued, 1, 0) != 0) {
    return;
  }
  if (mWorkItem == NULL || InterlockedOr(&mWorkStopped, 0) != 0 || InterlockedOr(&mFileStopped, 0) != 0) {
    InterlockedExchange(&mWorkQueued, 0);
    return;
  }
  IoQueueWorkItem(mWorkItem, AudFlushWorkItem, CriticalWorkQueue, NULL);
}

// 写一行进环。任何 <= DISPATCH_LEVEL 的 IRQL 可调用；正文为英文。
// 行同时送内核调试输出（前缀 "hdmirxaud: <级别字母> "，与进环前一致，上板串口直接可读）。
VOID
AudLogLine (CHAR Level, PCSTR Format, ...)
{
  CHAR     Line[AUD_LOG_LINE_MAX];
  CHAR     PrefixStr[14];
  va_list  Ap;
  size_t   Len = 0;
  ULONG64  T;
  KIRQL    Irql;
  ULONG    Start;
  ULONG    First;

  if (KeGetCurrentIrql() > DISPATCH_LEVEL) {
    return;                                          // 中断级只丢这一行，不写日志
  }

  // 调试输出：前缀与正文
  RtlCopyMemory(PrefixStr, "hdmirxaud: ", 11);
  PrefixStr[11] = Level;
  PrefixStr[12] = ' ';
  PrefixStr[13] = '\0';
  va_start(Ap, Format);
  vDbgPrintExWithPrefix(PrefixStr, DPFLTR_IHVDRIVER_ID, DPFLTR_INFO_LEVEL, Format, Ap);
  va_end(Ap);

  // 进环的行：时间戳（开机秒.微秒，KeQueryInterruptTimePrecise 的返回值 100 ns 单位）+ 级别字母 + 正文
  // （出参是 24 MHz QPC 计数，不能拿来算时间）
  T = KeQueryInterruptTimePrecise(&T);
  (VOID)RtlStringCbPrintfA(Line, sizeof(Line), "[%6llu.%06llu] %c hdmirxaud: ",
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
  Start = (ULONG)(mTotal & (AUD_LOG_RING_SIZE - 1));
  First = (ULONG)min((ULONG)Len, AUD_LOG_RING_SIZE - Start);
  RtlCopyMemory(&mRing[Start], Line, First);
  if (Len > First) {
    RtlCopyMemory(&mRing[0], Line + First, Len - First);
  }
  mTotal += Len;
  KeReleaseSpinLock(&mLock, Irql);
  AudQueueFlush();
}

// DriverEntry：初始化锁与互斥体（环是静态数组，无需分配）。
VOID
AudLogInit (VOID)
{
  KeInitializeSpinLock(&mLock);
  KeInitializeSpinLock(&mRejectLock);
  KeInitializeMutex(&mFileMutex, 0);
  mMutexReady = TRUE;
}

// PrepareHardware：建落盘工作项（IoAllocateWorkItem 按设备对象）。失败时设备启动失败
// （没有工作项就没有落盘，日志只剩环与调试输出）。可重复调用（重新启动时重建）。
NTSTATUS
AudLogAttachDevice (PDEVICE_OBJECT DeviceObject)
{
  if (mWorkItem != NULL) {
    return STATUS_SUCCESS;                           // 已建：同一设备的再次启动不重复分配
  }
  InterlockedExchange(&mWorkStopped, 0);
  mWorkItem = IoAllocateWorkItem(DeviceObject);
  if (mWorkItem == NULL) {
    AudLogLine(AUD_LOG_ERROR, "log: IoAllocateWorkItem failed -> STATUS_INSUFFICIENT_RESOURCES");
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  return STATUS_SUCCESS;
}

// ReleaseHardware 与上下文清理：不再排队，等排队中的工作项执行完（最多 AUD_LOG_DETACH_WAIT_MS），
// 把剩余的行同步落盘并关文件。之后 PrepareHardware 再次建工作项。可重复调用。PASSIVE（等待与
// 文件 I/O）。到时限工作项仍在队或运行（卡在文件写入里）时写一行原因（只进环与调试输出），
// 工作项不释放（有意泄漏：它排队时引用着设备对象、运行时还要用它），也不再同步落盘与关文件——
// 它手里的落盘互斥体与文件句柄留给它；下一次 PrepareHardware 另建工作项。落盘互斥体最多等
// AUD_LOG_FILE_MUTEX_WAIT_MS，等不到时句柄同样留给持有者。照 hdmirx/hrx_log.c 的 HrxLogDetachDevice。
VOID
AudLogDetachDevice (VOID)
{
  LARGE_INTEGER   Delay;
  LARGE_INTEGER   MutexWait;
  IO_STATUS_BLOCK Iosb;
  ULONG           Since;
  ULONG           Now;

  if (mWorkItem == NULL) {
    return;
  }
  InterlockedExchange(&mWorkStopped, 1);
  Delay.QuadPart = -(LONGLONG)100 * 10000;           // 100 ms 一轮，等工作项执行完（通常不到 1 ms）
  Since = (ULONG)(KeQueryInterruptTime() / 10000ull);
  Now = Since;
  while (InterlockedOr(&mWorkQueued, 0) != 0) {
    if (AudCalcWaitExpired(Now, Since, AUD_LOG_DETACH_WAIT_MS) != 0u) {
      AudLogLine(AUD_LOG_ERROR,
                 "log: detach: the flush work item %p is still queued or running %u ms after the stop"
                 " (limit %u ms, stuck in a file write); it is kept (leaked), the remaining lines stay"
                 " in the memory ring and the log file is left to it",
                 (PVOID)mWorkItem, Now - Since, AUD_LOG_DETACH_WAIT_MS);
      mWorkItem = NULL;
      return;
    }
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
    Now = (ULONG)(KeQueryInterruptTime() / 10000ull);
  }
  IoFreeWorkItem(mWorkItem);
  mWorkItem = NULL;
  AudFlushWorker();                                  // 剩余的行同步落盘
  MutexWait.QuadPart = -(LONGLONG)AUD_LOG_FILE_MUTEX_WAIT_MS * 10000LL;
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

// 落盘工作项还挂着（PrepareHardware 建过、还没有被 AudLogDetachDevice 收掉）。上下文清理按它判
// "ReleaseHardware 没有收尾"这一条：那一条是设备删除途中的异常，正常路径上 ReleaseHardware 已把工作项
// 释放、这个判断为假。任何 IRQL（只读一个指针的拷贝；指针只在 PASSIVE 的建与收两处改）。
BOOLEAN
AudLogAttached (VOID)
{
  return (mWorkItem != NULL) ? TRUE : FALSE;
}

// 环里有效内容的最老流位置。
static ULONG64
AudRingOldest (VOID)
{
  return (mTotal <= AUD_LOG_RING_SIZE) ? 0 : (mTotal - AUD_LOG_RING_SIZE);
}

// 从流位置 Pos 拷 Len 字节（调用者持 mLock，且 [Pos, Pos+Len) 在环内）。
static VOID
AudCopyOut (ULONG64 Pos, PCHAR Out, ULONG Len)
{
  ULONG Start = (ULONG)(Pos & (AUD_LOG_RING_SIZE - 1));
  ULONG First = (ULONG)min(Len, AUD_LOG_RING_SIZE - Start);

  RtlCopyMemory(Out, &mRing[Start], First);
  if (Len > First) {
    RtlCopyMemory(Out + First, &mRing[0], Len - First);
  }
}

// 打开日志文件（追加写、写穿）。目录由安装脚本建；打不开回状态，由调用者警告一次。
static NTSTATUS
AudOpenFile (PHANDLE File)
{
  UNICODE_STRING     Path;
  OBJECT_ATTRIBUTES  Oa;
  IO_STATUS_BLOCK    Iosb;

  RtlInitUnicodeString(&Path, AUD_LOG_FILE);
  InitializeObjectAttributes(&Oa, &Path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  return ZwCreateFile(File, FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &Oa, &Iosb, NULL,
                      FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN_IF,
                      FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH | FILE_NON_DIRECTORY_FILE, NULL, 0);
}

// 轮转（持 mFileMutex，PASSIVE，mFile 已开）：关写句柄 -> 以 DELETE 打开 -> 改名为 .1（覆盖旧的）->
// 重开 AUD_LOG_FILE。改名失败也重开（还是原文件，接着写，mRotateAt 推后）。照 hdmirx/hrx_log.c。
static NTSTATUS
AudRotateLocked (NTSTATUS *ReopenStatus, ULONG64 *OldBytes)
{
  static union {                                     // 联合保证 HANDLE 成员对齐；只在 mFileMutex 下用
    AUD_FILE_RENAME_INFORMATION Ri;
    UCHAR                       B[sizeof(AUD_FILE_RENAME_INFORMATION) + sizeof(AUD_LOG_FILE_OLD)];
  } RenameBuf;
  AUD_FILE_RENAME_INFORMATION *Ri = &RenameBuf.Ri;
  UNICODE_STRING     Path;
  OBJECT_ATTRIBUTES  Oa;
  IO_STATUS_BLOCK    Iosb;
  HANDLE             H = NULL;
  NTSTATUS           Status;

  *OldBytes = mFileBytes;
  ZwClose(mFile);
  mFile = NULL;

  RtlInitUnicodeString(&Path, AUD_LOG_FILE);
  InitializeObjectAttributes(&Oa, &Path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  Status = ZwCreateFile(&H, DELETE | SYNCHRONIZE, &Oa, &Iosb, NULL, FILE_ATTRIBUTE_NORMAL,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                        FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
  if (NT_SUCCESS(Status)) {
    RtlZeroMemory(&RenameBuf, sizeof(RenameBuf));
    Ri->u.ReplaceIfExists = TRUE;
    Ri->RootDirectory = NULL;                        // FileName 是完整 NT 路径
    Ri->FileNameLength = sizeof(AUD_LOG_FILE_OLD) - sizeof(WCHAR);
    RtlCopyMemory(Ri->FileName, AUD_LOG_FILE_OLD, Ri->FileNameLength);
    Status = ZwSetInformationFile(H, &Iosb, Ri,
                                  (ULONG)(FIELD_OFFSET(AUD_FILE_RENAME_INFORMATION, FileName) + Ri->FileNameLength),
                                  FileRenameInformation);
    ZwClose(H);
  }

  *ReopenStatus = AudOpenFile(&mFile);
  if (NT_SUCCESS(*ReopenStatus)) {
    FILE_STANDARD_INFORMATION Si;

    mFileBytes = NT_SUCCESS(ZwQueryInformationFile(mFile, &Iosb, &Si, sizeof(Si), FileStandardInformation))
                 ? (ULONG64)Si.EndOfFile.QuadPart : 0;
    mRotateAt = AUD_LOG_FILE_MAX;
  } else {
    mFile = NULL;                                    // 重开失败：下次落盘再试开
  }
  return Status;
}

// 落盘一轮（PASSIVE_LEVEL）：保证文件已开、按块把环里新增的行追加进文件、到 4 MB 轮转。
// 工作项与 AudLogPersist 都走这里，mFileMutex 串行。照 hdmirx/hrx_log.c 的 HrxFlushWorker。
// 互斥体最多等 AUD_LOG_FILE_MUTEX_WAIT_MS：另一次落盘卡在文件写入里时不跟着等，这一轮不落盘
// 直接返回（行留在环里，下一轮再落）。
static VOID
AudFlushWorker (VOID)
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
  MutexWait.QuadPart = -(LONGLONG)AUD_LOG_FILE_MUTEX_WAIT_MS * 10000LL;
  if (KeWaitForSingleObject(&mFileMutex, Executive, KernelMode, FALSE, &MutexWait) != STATUS_SUCCESS) {
    return;                                          // 另一次落盘卡在文件写入里：这一轮不落盘
  }
  if (InterlockedOr(&mFileStopped, 0) != 0) {
    KeReleaseMutex(&mFileMutex, FALSE);              // 等锁期间关机路径已关文件
    return;
  }
  if (mFile == NULL) {
    OpenStatus = AudOpenFile(&mFile);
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
    Oldest = AudRingOldest();
    if (mPersisted < Oldest) {
      Lost = Oldest - mPersisted;
      mPersisted = Oldest;
    }
    N = (ULONG)min(mTotal - mPersisted, (ULONG64)AUD_LOG_FLUSH_MAX);
    if (N != 0) {
      AudCopyOut(mPersisted, mChunk, N);
    }
    KeReleaseSpinLock(&mLock, Irql);

    if (Lost != 0) {
      CHAR    Marker[128];
      size_t  MLen = 0;

      RtlStringCbPrintfA(Marker, sizeof(Marker), "hdmirxaud: W log: %llu bytes overwritten before they were saved\n", Lost);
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
      RotStatus = AudRotateLocked(&RotReopen, &RotOldBytes);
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
        AudLogLine(AUD_LOG_INFO, "log: rotated at %llu bytes (limit %llu): previous file renamed to hdmirxaud-kernel.log.1;"
                   " reopen 0x%08X; %u earlier attempt(s) failed (last 0x%08X)",
                   RotOldBytes, (ULONG64)AUD_LOG_FILE_MAX, RotReopen, mRotateFailCount, mRotateFailStatus);
        mRotateFailCount = 0;
        mRotateFailStatus = STATUS_SUCCESS;
      } else {
        AudLogLine(AUD_LOG_INFO, "log: rotated at %llu bytes (limit %llu): previous file renamed to hdmirxaud-kernel.log.1; reopen 0x%08X",
                   RotOldBytes, (ULONG64)AUD_LOG_FILE_MAX, RotReopen);
      }
    } else {
      mRotateAt = RotOldBytes + AUD_LOG_ROTATE_RETRY;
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
    AudLogLine(AUD_LOG_WARNING, "log: cannot open the live log file (status 0x%08X); ring buffer only", OpenStatus);
  }
  if (!NT_SUCCESS(WriteStatus)) {
    AudLogLine(AUD_LOG_WARNING, "log: write to the live log file failed (status 0x%08X); file closed", WriteStatus);
  }
  if (RotLogFail) {
    AudLogLine(AUD_LOG_WARNING, "log: rotation at %llu bytes failed (rename status 0x%08X, reopen 0x%08X); still appending, next attempt at %llu bytes",
               RotOldBytes, RotStatus, RotReopen, mRotateAt);
  }
}

// 同步落盘（PASSIVE_LEVEL）：写 I2S7 与 CRU 之前调用。
VOID
AudLogPersist (VOID)
{
  AudFlushWorker();
}

// 关机（PASSIVE_LEVEL）：此后不再打开、不再写文件，也不再排落盘工作项；行仍进内存环与
// 内核调试输出。Flush 为 1 时先同步落盘一次再关文件（系统关机的通知回调走这一支：那时文件系统还在）；
// 为 0 时只置位、不改动文件（进入 D3 在文件系统关闭之后到达的那种路径）。照 hdmirx/hrx_log.c 的
// HrxLogStopFile。
VOID
AudLogStopFile (int Flush)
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
  AudFlushWorker();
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
AudFlushWorkItem (PDEVICE_OBJECT DeviceObject, PVOID Context)
{
  UNREFERENCED_PARAMETER(DeviceObject);
  UNREFERENCED_PARAMETER(Context);

  AudFlushWorker();
  InterlockedExchange(&mWorkQueued, 0);
  if (AudHasUnflushed()) {
    AudQueueFlush();                                 // 落盘期间写进的行再排一轮
  }
}

// 环里有没有还没落盘的内容（工作项的收尾判断用）。
static BOOLEAN
AudHasUnflushed (VOID)
{
  KIRQL   Irql;
  BOOLEAN Has;

  KeAcquireSpinLock(&mLock, &Irql);
  Has = (BOOLEAN)(mTotal > mPersisted);
  KeReleaseSpinLock(&mLock, Irql);
  return Has;
}

// 同一原因的拒绝只写第一次，其后只计数。
// Reason 是简短的字符串字面量（<= AUD_REJECT_KEY_MAX - 1 字符），同一原因传同一个字面量；
// 第一次出现时写一行 "<Reason>: <Format 的展开>"，其后调用只把计数加一。槽满后不再写行，
// 只累计溢出次数（本驱动没有诊断属性，计数只留内存）。任何 IRQL 可调。
VOID
AudLogRejectOnce (CHAR Level, PCSTR Reason, PCSTR Format, ...)
{
  CHAR     Body[AUD_LOG_LINE_MAX - 96];              // 留出行首前缀与 "<Reason>: "
  va_list  Ap;
  size_t   Len = 0;
  KIRQL    Irql;
  ULONG    i;
  BOOLEAN  Stored = FALSE;

  if (!NT_SUCCESS(RtlStringCbLengthA(Reason, AUD_REJECT_KEY_MAX, &Len))) {
    Len = AUD_REJECT_KEY_MAX - 1;                    // 过长的键：按前 63 字节比较与存放（键应为短字面量）
  }
  KeAcquireSpinLock(&mRejectLock, &Irql);
  for (i = 0; i < mRejectUsed; i++) {
    if (mReject[i].KeyLen == (UCHAR)Len && RtlCompareMemory(mReject[i].Key, Reason, Len) == Len) {
      mReject[i].Count++;
      KeReleaseSpinLock(&mRejectLock, Irql);
      return;
    }
  }
  if (mRejectUsed < AUD_REJECT_SLOTS) {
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
  AudLogLine(Level, "%s: %s", Reason, Body);
}
