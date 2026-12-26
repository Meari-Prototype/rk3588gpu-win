// log.c：内核环形日志（2 MB）+ 写穿文件 C:\rock5t\gpu\logs\rk3588gpu-kernel.log + 注册表持久状态键的 SavedLog。
// 文档：KMD-DIAG-KLOG
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 行格式 "[sssss.uuuuuu] L 消息\n"（开机秒.微秒，L = E/W/I/D），纯 ASCII。
// ≤ DISPATCH_LEVEL 写环（ISR 里不调）；落盘只在 PASSIVE，每个风险点之前由调用者调 GpuLogPersist()，
// 整机停止响应后文件最后一行就是停止响应前的最后一步。环是静态数组，KSPIN_LOCK 零初始化即已释放。
// 注册表用 Zw* 访问，不用 KMDF 的 WdfRegistry*：GpuLogInit 收 DriverEntry 给的驱动对象与 RegistryPath，留服务键
// 路径的副本（读 ImagePath 用）。开关的两处位置由系统按驱动对象给出：参数键（DriverRegKeyParameters，驱动包 INF
// 写的只读缺省值）与持久状态键（DriverRegKeyPersistentState，驱动运行时写回的值），都经 IoOpenDriverRegistryKey
// 打开；GpuRegOpenParameters/GpuRegOpenPersistentState/GpuRegQueryULong/GpuRegQueryString 由本文件提供，
// StartDevice 读 JobTimeoutMs、BoQuotaMB、FirmwarePath 也调它们。写穿文件在 LiveLog=1 且首次 GpuLogPersist 时打开。
// 限制：GpuLogSetNoOpen 置位期间文件只写已打开的那一个，不开新文件。原型在 wddmif.h（rk3588gpu.h 只追加
// RKG_DIAG，故照 GpuFwLoadFromImageCopy 的做法放在交界头，本文件包含它核对签名）。置位期间 GpuLogPersistWorker
// 的 AllowOpen 一律按 FALSE：GpuLogPersist 等同 GpuLogPersistIfOpen（文件已开就追加，没开不试 ZwCreateFile）。
// device.c 的 SetPowerState(D0) 在 bringup 前后置位与清除：恢复时存储栈可能还没返回 D0，D0 沿途的"风险点先落盘"
// GpuLogPersist 因此不去开文件。
// GPU 自己出显示时 dwm 一直在提交，日志量变大，环可能在两次落盘之间写满、落盘前被覆盖。因此：
//   ①环里没落盘的内容到 GPU_LOG_PERSIST_HIGH（固定 128 KB）时，GpuLogWrite 只置位 mPersistEvent（不落盘、不分配），
//     由本文件的 PASSIVE 线程 GpuLogPersistThread 落盘，另加每秒一次的定时落盘（作为最后的处理）；同一时刻只有一个落盘在运行（mFileMutex）。
//   ②overwritten 记号行行首补换行，总在行首（拼法在 logring.h，主机单测编同一份）。
// 环取 2 MB，一轮落盘取 64 KiB（常量在 logring.h）：开发板实测 0.3 s 写进 746 KB，256 KB 的环装不下（丢 75453 字节）；
// 16 ms 里执行 12 轮、每轮 4 KiB 时丢掉 6 KB 上下，说明每轮的开销（写穿刷盘）占大头，
// 块加大才能把每字节摊到的固定开销降下来。
// 轮转由落盘线程与风险点两条路径都执行：判断放在每块写之前，环里没有新内容（N == 0）也判一次；落盘线程允许轮转
// （AllowRotate），D0 与休眠路径（mNoOpen）不许。不要求"文件里上一个字节是换行"：还有数据就等下一块，
// 没有更多数据时在半行处断开，避免一直等下去。单份上限与保留份数由 Parameters\LogFileMaxMB 与 LogFilesKeep 给出
// （缺省 64 MiB 与 4 份，上下限在 logring.h）；轮转时最老的一份删除、其余依次改名为后一代、当前文件改名为 .log.1，
// 因此留下的证据跨度是上限乘份数。每次轮转都写一行（成功、改名失败），
// 改名失败只写同一状态的第一行，之后只累计次数。判断、改名计划、下一次阈值与 rotated 记号行都是纯函数（logring.h），
// 主机单测编同一份。
// GpuRegQueryServiceString 读服务键自己的字符串值（不是 Parameters 子键）。固件随驱动包装进驱动库后，
// fw.c 按服务键 ImagePath（驱动库里 rk3588gpu.sys 的全路径）所在目录找固件，用的就是它。服务键路径另存一份
// （mServicePath，GpuLogInit 从 RegistryPath 存下；参数键与持久状态键不存路径，由系统按驱动对象定位），
// 读值的规则复用 GpuRegQueryString。
// 读环（GpuLogRead）的锁内暂存：自旋锁把 IRQL 提到 DISPATCH_LEVEL，而调用者的缓冲可能分页（诊断 Escape 的 GET_LOG
//   传进来的是 dxgkrnl 给的内核缓冲，页可能处于 Transition），锁下直接写它就是 0xD1。PASSIVE 时锁下只拷进非分页的
//   mReadStage（64 KiB，mReadMutex 串行），放锁后再写 Out；高于 PASSIVE 时调用者必须传非分页缓冲。
#include "rk3588gpu.h"
#include "wddmif.h"                                  // GpuLogSetNoOpen 的原型
#include "logring.h"                                 // 环大小、落盘阈值与 overwritten 记号行（主机单测同一份）

#define GPU_LOG_LINE_MAX    512u                     // 单行上限（栈上缓冲）
#define GPU_LOG_SAVED_SIZE  0x4000u                  // SavedLog：环尾 16 KB
// 日志文件的位置：系统卷的 C:\rock5t\gpu\logs\rk3588gpu-kernel.log，轮转后的各代是同一目录的
// rk3588gpu-kernel.log.1、.2……。驱动以内核权限打开文件，系统不按调用者核对访问权，所以路径的每一级都由驱动自己核对
// （GpuLogOpenNoReparse）：
//   卷根写全局名字空间 \GLOBAL??\。风险点的落盘可能在用户进程的线程里执行，\??\ 在那里先查该登录会话自己的
//     设备名映射，会话里可以把 C: 另指到别处。
//   各级目录与文件逐级相对上一级的句柄打开，每一级都带 FILE_OPEN_REPARSE_POINT 并核对属性：是重解析点（目录联接、
//     符号链接、挂载点）就拒绝。C:\ 之下的目录缺省允许普通用户建子目录，日志目录可能先于安装脚本被别人建成
//     指向系统目录的联接。
//   文件另核对硬链接数：多于 1 就拒绝，免得把日志追加进另一个名字下的文件。
#define GPU_LOG_VOLUME_ROOT L"\\GLOBAL??\\C:\\"
#define GPU_LOG_NAME        L"rk3588gpu-kernel.log"
// 轮转后的第 n 代：同一目录的 rk3588gpu-kernel.log.n（n 从 1 起，最多两位），由 GpuLogGenName 拼
#define GPU_LOG_GEN_NAME_MAX  (sizeof(GPU_LOG_NAME) / sizeof(WCHAR) + 3)   // 基础名 + "." + 两位代号 + 结尾 NUL
static const PCWSTR mLogDirs[] = { L"rock5t", L"gpu", L"logs" };
// 单份文件的上限与保留份数。常驻配置下驱动一直加载、文件一直开着（共享方式不含 DELETE，用户态改不了名），
// 开发板实测 17 分钟写 4.7 万行、约 5.6 MB——没有上限就一直长；调试级日志约 2.7 MiB/分钟，一块 64 MiB 约 24 分钟写满，
// 只留一份时上一次开机的证据约半小时就没了。两个值由 Parameters\LogFileMaxMB 与 Parameters\LogFilesKeep 给出
// （缺省 64 MiB 与 4 份，即约 96 分钟；上下限与越界的处理见 logring.h）。到上限就轮转：关文件 → 删掉最老的一份、
// 其余依次改名为后一代 → 当前文件改名为 .log.1 → 开新文件。
// 改名失败（有人不带 FILE_SHARE_DELETE 开着它）就接着写，再长 GPU_LOG_ROTATE_RETRY 后重试。
#define GPU_LOG_ROTATE_RETRY   (1ull * 1024 * 1024)

C_ASSERT((GPU_LOG_RING_SIZE & (GPU_LOG_RING_SIZE - 1)) == 0);

// ZwFlushBuffersFile 在 ntifs.h 里声明（ntoskrnl 导出）；驱动只包含 ntddk.h，这里补一个同样的声明
NTSYSAPI NTSTATUS NTAPI ZwFlushBuffersFile(_In_ HANDLE FileHandle, _Out_ PIO_STATUS_BLOCK IoStatusBlock);
// ZwWaitForSingleObject 同样只在 ntifs.h（ntoskrnl 导出），落盘线程的退出要用
NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject(_In_ HANDLE Handle, _In_ BOOLEAN Alertable, _In_opt_ PLARGE_INTEGER Timeout);
// FILE_RENAME_INFORMATION 也只在 ntifs.h；同布局补一个（RS1 起首成员是 BOOLEAN/ULONG 联合，
// 64 位下 RootDirectory 都在偏移 8）。FileRenameInformation 类用 ReplaceIfExists。
typedef struct _GPU_FILE_RENAME_INFORMATION {
  union {
    BOOLEAN ReplaceIfExists;
    ULONG   Flags;
  } u;
  HANDLE  RootDirectory;
  ULONG   FileNameLength;
  WCHAR   FileName[1];
} GPU_FILE_RENAME_INFORMATION;

static CHAR       mRing[GPU_LOG_RING_SIZE];          // 2 MB，非分页，静态
static CHAR       mReadStage[GPU_LOG_READ_MAX];      // 读环暂存：锁下只拷到这里（非分页静态），放锁后再写调用者的缓冲
static KMUTEX     mReadMutex;                        // 串行使用 mReadStage（PASSIVE 的读环调用之间）
static BOOLEAN    mReadMutexReady;
static ULONG64    mTotal;                            // 累计写入字节；环里是 [mTotal - 环大小, mTotal)
static KSPIN_LOCK mLock;
static BOOLEAN    mLiveLog = FALSE;                  // Parameters\LiveLog（缺省 0：发行版不在 C:\ 下的固定路径写文件）
static KMUTEX     mFileMutex;                        // 落盘互斥：KMUTEX 不提升 IRQL，ZwWriteFile 要 PASSIVE
static BOOLEAN    mFileMutexReady;
static HANDLE     mFile;
static ULONG64    mPersisted;                        // 已写进文件的流位置
static BOOLEAN    mOpenWarned;                       // 打开失败的警告已写过；同一个失败码与同一级只写第一次（mFileMutex 保护）
static NTSTATUS   mOpenWarnStatus;                   // 上一次写进警告的失败码
static ULONG      mOpenWarnLevel;                    // 上一次写进警告的那一级
static ULONG      mOpenFailLevel;                    // 最近一次打开失败在哪一级（GpuLogOpenNoReparse 的 Level；mFileMutex 保护）
static CHAR       mChunk[GPU_LOG_CHUNK];             // 落盘中转（mFileMutex 保护）；64 KiB
static ULONG64    mFileBytes;                        // 当前文件长度（打开时查、写入累加；mFileMutex 保护）
static ULONG64    mRotateLimit = (ULONG64)GPU_LOG_FILE_MB_DEFAULT * 1024u * 1024u;   // 单份上限（GpuLogInit 按注册表改）
static ULONG64    mRotateAt = (ULONG64)GPU_LOG_FILE_MB_DEFAULT * 1024u * 1024u;      // 长到这里就轮转
                                                     // （改名失败后推后 GPU_LOG_ROTATE_RETRY）
static ULONG      mRotateKeep = GPU_LOG_KEEP_DEFAULT;    // 轮转文件保留几份（含当前文件；GpuLogInit 按注册表改）
static ULONG      mRotateFailCount;                  // 改名失败的累计次数（mFileMutex 保护）
static NTSTATUS   mRotateFailStatus;                 // 上一次失败的改名状态——同一个状态只写一行，之后只计数
// 驱动对象（GpuLogInit 记下）。参数键与持久状态键都经 IoOpenDriverRegistryKey 按它取位置；记下之前一律读不了。
static PDRIVER_OBJECT mDriverObject;
// 服务键本身（RegistryPath，不带 "\Parameters"），读 ImagePath 用。DriverEntry 之后只读
#define GPU_REG_PATH_MAX    512u                     // WCHAR 数（服务键路径实际约 60 个字符）
static WCHAR          mServicePathBuf[GPU_REG_PATH_MAX];
static UNICODE_STRING mServicePath;                  // Length = 0 → 没存成：GpuRegQueryServiceString 一律失败
// 非 0 = 落盘只写已开的文件、不打开文件（GpuLogSetNoOpen；SetPowerState(D0) 期间置位）。任意线程读，原子量
static volatile LONG  mNoOpen;
// 落盘线程。写日志的函数只置位 mPersistEvent，落盘在这个 PASSIVE 线程里做。
#define GPU_LOG_TICK_MS       1000u                  // 定时落盘周期（作为最后的处理）：没有阈值信号也每秒写一次文件，停止响应时文件只差不到一秒
#define GPU_LOG_THREAD_DELAY_MS 10000u               // 建线程的最早时刻（见 GpuLogStartThread）
#define GPU_LOG_THREAD_STOP_MS  5000u                // GpuLogClose 等线程退出的上限
static KEVENT         mPersistEvent;                 // 通知型：环里没落盘的内容到阈值（任意线程置位，落盘线程清）
static KEVENT         mPersistStop;                  // 通知型：GpuLogClose 置位，落盘线程退出
static BOOLEAN        mPersistReady;                 // 两个事件已初始化
static PETHREAD       mPersistThread;                // 线程对象；非空 = 线程在跑。建在 mFileMutex 下，停之前先置 mClosed 定序
static BOOLEAN        mClosed;                       // GpuLogClose 已跑过（RemoveDevice 或卸载）：不再建落盘线程；AddDevice 经
                                                     // GpuLogReopen 清掉（驱动映像没卸载、设备再次添加）（mFileMutex 保护）
static ULONG64        mLastWarnAt;                   // 最近一行 'W'/'E' 的行首流位置 + 1（0 = 还没有；mLock 保护，GpuLogScanNew 读）
static ULONG64        mPersistMark;                  // 上次置位时的 mTotal（mLock 保护）
static ULONG64        mInitTime;                     // GpuLogInit 的时刻（100ns）
static BOOLEAN        mFileLineStart = TRUE;         // 文件里上一个字节是不是换行（mFileMutex 保护）

// 从流位置 Pos 起拷 Len 字节（调用者持 mLock，且 [Pos, Pos+Len) 在环内）
static VOID
GpuLogCopyOut (ULONG64 Pos, PCHAR Out, ULONG Len)
{
  ULONG Start = (ULONG)(Pos & (GPU_LOG_RING_SIZE - 1));
  ULONG First = min(Len, GPU_LOG_RING_SIZE - Start);

  RtlCopyMemory(Out, &mRing[Start], First);
  if (Len > First) {
    RtlCopyMemory(Out + First, &mRing[0], Len - First);
  }
}

_Use_decl_annotations_
VOID
GpuLogWrite (CHAR Level, PCSTR Fmt, ...)
{
  CHAR     Line[GPU_LOG_LINE_MAX];
  va_list  Ap;
  size_t   Len = 0;
  size_t   Prefix = 0;
  ULONG64  T;
  KIRQL    Irql;
  ULONG    Start;
  ULONG    First;
  ULONG    Wake = 0;

  if (KeGetCurrentIrql() > DISPATCH_LEVEL) {
    return;                                          // ISR：只改计数，不写日志
  }

  T = GpuNow100ns();
  (VOID)RtlStringCbPrintfA(Line, sizeof(Line), "[%5llu.%06llu] %c ", T / 10000000, (T % 10000000) / 10, Level);
  (VOID)RtlStringCbLengthA(Line, sizeof(Line), &Prefix);
  va_start(Ap, Fmt);
  (VOID)RtlStringCbVPrintfA(Line + Prefix, sizeof(Line) - Prefix - 1, Fmt, Ap);   // 过长就截断，留 1 字节给换行
  va_end(Ap);
  (VOID)RtlStringCbLengthA(Line, sizeof(Line), &Len);
  if (Len == 0 || Line[Len - 1] != '\n') {
    Line[Len++] = '\n';
    Line[Len] = '\0';
  }

  DbgPrintEx(DPFLTR_IHVVIDEO_ID, DPFLTR_INFO_LEVEL, "rk3588gpu: %s", Line);

  KeAcquireSpinLock(&mLock, &Irql);
  Start = (ULONG)(mTotal & (GPU_LOG_RING_SIZE - 1));
  First = min((ULONG)Len, GPU_LOG_RING_SIZE - Start);
  RtlCopyMemory(&mRing[Start], Line, First);
  if (Len > First) {
    RtlCopyMemory(&mRing[0], Line + First, Len - First);
  }
  if (Level == 'W' || Level == 'E') {
    mLastWarnAt = mTotal + 1;                        // 写入时记下位置，GpuLogScanNew 不必在锁内逐字节扫
  }
  mTotal += Len;
  // 环快满了就叫醒落盘线程。这里只置位，不落盘、不分配（本函数在 ≤ DISPATCH 都会被调）
  if (mPersistReady && mLiveLog && GpuLogShouldWake(mTotal, mPersisted, mPersistMark, GPU_LOG_PERSIST_HIGH)) {
    mPersistMark = mTotal;
    Wake = 1;
  }
  KeReleaseSpinLock(&mLock, Irql);
  if (Wake != 0) {
    KeSetEvent(&mPersistEvent, IO_NO_INCREMENT, FALSE);
  }
}

// 打开服务键的 Parameters 子键：驱动包 INF 写入的缺省值在这里，按系统规定只读。键的位置由系统按驱动对象给出
// （DriverRegKeyParameters），不拼路径。GpuLogInit 之前没有驱动对象，主机单测里也没有，回"找不到"。
// PASSIVE；返回的句柄由调用者 ZwClose。
_Use_decl_annotations_
NTSTATUS
GpuRegOpenParameters (ACCESS_MASK Access, PHANDLE Key)
{
  *Key = NULL;
  if (mDriverObject == NULL || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return STATUS_OBJECT_NAME_NOT_FOUND;
  }
  return IoOpenDriverRegistryKey(mDriverObject, DriverRegKeyParameters, Access, 0, Key);
}

// 打开服务键的持久状态键：驱动运行时写回的值（一次性开关写回的 0、SavedLog）放在这里，每个服务一份，位置由系统
// 按驱动对象给出（DriverRegKeyPersistentState）。参数键按系统规定只读，驱动不改它，所以覆盖值写在持久状态里。
// PASSIVE；返回的句柄由调用者 ZwClose。键由系统在服务建立时建出，打不开时把状态原样返回给调用者。
_Use_decl_annotations_
NTSTATUS
GpuRegOpenPersistentState (ACCESS_MASK Access, PHANDLE Key)
{
  *Key = NULL;
  if (mDriverObject == NULL || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return STATUS_OBJECT_NAME_NOT_FOUND;
  }
  return IoOpenDriverRegistryKey(mDriverObject, DriverRegKeyPersistentState, Access, 0, Key);
}

// 持久状态键里的开关值只有一种来源：一次性开关（参数键写 2）用过之后写回的撤销值（HwSch、视频单元开关、探查档的
// Mpo 都是把 2 撤成 0）。撤销值只对它撤掉的那个 2 作数：参数键仍是 2 时它照旧优先（打开后整机复位，下次开机读到 0）；
// 参数键是别的值或没有这个值时它已过期，删掉它、读参数键。不删的话它会一直遮住参数键：之后写 1 不生效，再写 2 也
// 不再是一次性打开（开发板实测：一次 HwSch = 2 写回的 0 遮住了之后各批上板写的 HwSch = 2 与 1）。
#define GPU_REG_ONESHOT_ARM  2u

// 删掉持久状态键里的一个值。PASSIVE；返回 ZwDeleteValueKey 或打开一步的状态。不刷盘：删除没落盘就复位时，下次加载
// 再判一次过期、再删一次。
static NTSTATUS
GpuRegDeleteStateValue (PCWSTR Name)
{
  HANDLE         Key = NULL;
  UNICODE_STRING ValueName;
  NTSTATUS       St;

  St = GpuRegOpenPersistentState(KEY_SET_VALUE, &Key);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  if (Key == NULL) {
    return STATUS_UNSUCCESSFUL;
  }
  RtlInitUnicodeString(&ValueName, Name);
  St = ZwDeleteValueKey(Key, &ValueName);
  ZwClose(Key);
  return St;
}

// 读一个允许运行时覆盖的 REG_DWORD 开关：持久状态键里的同名值（一次性开关的撤销值）在参数键仍是 2 时优先，参数键
// 打不开时同样优先（判不出它过没过期）；其余情形读参数键（系统文档的读写建议：先查可变状态，再查只读的 Parameters）。
//   持久状态键里有这个值但读不出来时把那个状态返回给调用者，不再看参数键：值坏了要报出来，不能悄悄换成缺省。
//   持久状态的值过期（参数键里没有这个值，或不是 2）时删掉它并写一行原因，这一次就读参数键。
//   两个键都没有这个值时返回 STATUS_OBJECT_NAME_NOT_FOUND。*Src（可为 NULL）写值从哪里来（GPU_REG_SRC_*）。PASSIVE。
_Use_decl_annotations_
NTSTATUS
GpuRegQueryULongSwitchEx (PCWSTR Name, PULONG Value, PULONG Src)
{
  HANDLE   Key = NULL;
  NTSTATUS StateSt = STATUS_OBJECT_NAME_NOT_FOUND;
  NTSTATUS ParamSt;
  NTSTATUS DelSt;
  ULONG    StateValue = 0;
  ULONG    ParamValue = 0;
  BOOLEAN  ParamOpen = FALSE;
  BOOLEAN  Stale;

  *Value = 0;
  if (Src != NULL) {
    *Src = GPU_REG_SRC_NONE;
  }
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return STATUS_OBJECT_NAME_NOT_FOUND;
  }
  if (NT_SUCCESS(GpuRegOpenPersistentState(KEY_READ, &Key)) && Key != NULL) {
    StateSt = GpuRegQueryULong(Key, Name, &StateValue);
    ZwClose(Key);
    if (!NT_SUCCESS(StateSt) && StateSt != STATUS_OBJECT_NAME_NOT_FOUND) {
      return StateSt;
    }
  }
  ParamSt = GpuRegOpenParameters(KEY_READ, &Key);
  if (NT_SUCCESS(ParamSt) && Key == NULL) {
    ParamSt = STATUS_UNSUCCESSFUL;
  }
  if (NT_SUCCESS(ParamSt)) {
    ParamOpen = TRUE;
    ParamSt = GpuRegQueryULong(Key, Name, &ParamValue);
    ZwClose(Key);
  }
  if (NT_SUCCESS(StateSt)) {
    // 过期：参数键打得开，且里面没有这个值或不是 2。参数键打不开、值读不出来时判不出，持久状态照旧作数。
    Stale = ParamOpen && ((NT_SUCCESS(ParamSt) && ParamValue != GPU_REG_ONESHOT_ARM) || ParamSt == STATUS_OBJECT_NAME_NOT_FOUND);
    if (!Stale) {
      *Value = StateValue;
      if (Src != NULL) {
        *Src = GPU_REG_SRC_STATE;
      }
      return StateSt;
    }
    DelSt = GpuRegDeleteStateValue(Name);
    if (NT_SUCCESS(ParamSt)) {
      GpuLog(NT_SUCCESS(DelSt) ? 'I' : 'W', "reg: persistent state %ws %lu dropped (delete 0x%08x): Parameters\\%ws is %lu, "
             "not the one-shot 2 it was written back over, so Parameters\\%ws is read", Name, StateValue, DelSt, Name,
             ParamValue, Name);
    } else {
      GpuLog(NT_SUCCESS(DelSt) ? 'I' : 'W', "reg: persistent state %ws %lu dropped (delete 0x%08x): Parameters\\%ws is unset, "
             "not the one-shot 2 it was written back over", Name, StateValue, DelSt, Name);
    }
  }
  if (!NT_SUCCESS(ParamSt)) {
    return ParamSt;
  }
  *Value = ParamValue;
  if (Src != NULL) {
    *Src = GPU_REG_SRC_PARAMS;
  }
  return ParamSt;
}

_Use_decl_annotations_
NTSTATUS
GpuRegQueryULongSwitch (PCWSTR Name, PULONG Value)
{
  return GpuRegQueryULongSwitchEx(Name, Value, NULL);
}

// 把驱动运行时写回的值写进持久状态键（REG_DWORD），写完立即刷盘：一次性开关的 0 要在整机复位之前落盘，否则复位后
// 读到的仍是 2。打开、写值、刷盘三步的结果分开返回给调用者（拒绝行要写出停在哪一步）；写值成功即返回 TRUE，刷盘失败
// 只记进 *FlushSt，值仍在内存的注册表里，由系统的延迟写落盘。PASSIVE；不在 PASSIVE 时打开一步就失败。
_Use_decl_annotations_
BOOLEAN
GpuRegWriteStateULong (PCWSTR Name, ULONG Value, NTSTATUS *OpenSt, NTSTATUS *SetSt, NTSTATUS *FlushSt)
{
  HANDLE         Key = NULL;
  UNICODE_STRING ValueName;

  *OpenSt = STATUS_NOT_FOUND;
  *SetSt = STATUS_NOT_FOUND;
  *FlushSt = STATUS_NOT_FOUND;
  *OpenSt = GpuRegOpenPersistentState(KEY_SET_VALUE, &Key);
  if (!NT_SUCCESS(*OpenSt) || Key == NULL) {
    return FALSE;
  }
  RtlInitUnicodeString(&ValueName, Name);
  *SetSt = ZwSetValueKey(Key, &ValueName, 0, REG_DWORD, &Value, sizeof(Value));
  if (NT_SUCCESS(*SetSt)) {
    *FlushSt = ZwFlushKey(Key);
  }
  ZwClose(Key);
  return (BOOLEAN)NT_SUCCESS(*SetSt);
}

// 写一段 REG_BINARY 到持久状态键（SavedLog）。不刷盘：开机早期刷盘会失败，由系统的延迟写落盘（日志里已写出的内容
// 在环里，文件与这个值都只是复盘用）。PASSIVE；不在 PASSIVE 时回"找不到"。
_Use_decl_annotations_
NTSTATUS
GpuRegWriteStateBinary (PCWSTR Name, const VOID *Data, ULONG Bytes)
{
  HANDLE         Key = NULL;
  UNICODE_STRING ValueName;
  NTSTATUS       St;

  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return STATUS_OBJECT_NAME_NOT_FOUND;
  }
  St = GpuRegOpenPersistentState(KEY_SET_VALUE, &Key);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  if (Key == NULL) {
    return STATUS_UNSUCCESSFUL;
  }
  RtlInitUnicodeString(&ValueName, Name);
  St = ZwSetValueKey(Key, &ValueName, 0, REG_BINARY, (PVOID)Data, Bytes);
  ZwClose(Key);
  return St;
}

// REG_DWORD 才算数
_Use_decl_annotations_
NTSTATUS
GpuRegQueryULong (HANDLE Key, PCWSTR Name, PULONG Value)
{
  UCHAR                           Buf[FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG)];
  PKEY_VALUE_PARTIAL_INFORMATION  Info = (PKEY_VALUE_PARTIAL_INFORMATION)Buf;
  UNICODE_STRING                  N;
  ULONG                           Len = 0;
  NTSTATUS                        St;

  RtlInitUnicodeString(&N, Name);
  St = ZwQueryValueKey(Key, &N, KeyValuePartialInformation, Info, sizeof(Buf), &Len);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  if (Info->Type != REG_DWORD || Info->DataLength != sizeof(ULONG)) {
    return STATUS_OBJECT_TYPE_MISMATCH;
  }
  RtlCopyMemory(Value, Info->Data, sizeof(ULONG));
  return STATUS_SUCCESS;
}

// REG_SZ/REG_EXPAND_SZ 原样取出（不展开），去掉结尾 NUL，Out 指向 Buf；读 FirmwarePath 用它
_Use_decl_annotations_
NTSTATUS
GpuRegQueryString (HANDLE Key, PCWSTR Name, PWCHAR Buf, ULONG BufBytes, PUNICODE_STRING Out)
{
  PKEY_VALUE_PARTIAL_INFORMATION  Info;
  UNICODE_STRING                  N;
  ULONG                           InfoLen = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + BufBytes;
  ULONG                           Len = 0;
  ULONG                           Bytes;
  NTSTATUS                        St;

  RtlZeroMemory(Out, sizeof(*Out));
  Info = (PKEY_VALUE_PARTIAL_INFORMATION)ExAllocatePool2(POOL_FLAG_PAGED, InfoLen, GPU_POOL_TAG);
  if (Info == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  RtlInitUnicodeString(&N, Name);
  St = ZwQueryValueKey(Key, &N, KeyValuePartialInformation, Info, InfoLen, &Len);
  if (NT_SUCCESS(St) && Info->Type != REG_SZ && Info->Type != REG_EXPAND_SZ) {
    St = STATUS_OBJECT_TYPE_MISMATCH;
  }
  if (NT_SUCCESS(St)) {
    Bytes = Info->DataLength & ~(ULONG)1;
    while (Bytes >= sizeof(WCHAR) && ((const WCHAR *)Info->Data)[Bytes / sizeof(WCHAR) - 1] == L'\0') {
      Bytes -= sizeof(WCHAR);                        // 去掉结尾 NUL（可能不止一个）
    }
    if (Bytes == 0 || Bytes > BufBytes || Bytes > MAXUSHORT) {
      St = (Bytes == 0) ? STATUS_OBJECT_NAME_NOT_FOUND : STATUS_BUFFER_OVERFLOW;
    } else {
      RtlCopyMemory(Buf, Info->Data, Bytes);
      Out->Buffer = Buf;
      Out->Length = (USHORT)Bytes;
      Out->MaximumLength = (USHORT)min(BufBytes, (ULONG)MAXUSHORT);
    }
  }
  ExFreePoolWithTag(Info, GPU_POOL_TAG);
  return St;
}

// 读服务键自己的字符串值——服务键是 RegistryPath 本身，不是 Parameters 子键。驱动库里 rk3588gpu.sys
// 的全路径就在它的 ImagePath 里，固件按这个目录找（INF 不写 FirmwarePath 缺省值）。取值规则与 GpuRegQueryString 相同：
// REG_SZ/REG_EXPAND_SZ 原样取出（不展开）、去掉结尾 NUL、Buf 放不下返回 STATUS_BUFFER_OVERFLOW。
// 键路径没存成（GpuLogInit 之前、路径过长）或不在 PASSIVE 时返回 STATUS_OBJECT_NAME_NOT_FOUND；键打不开时返回 ZwOpenKey 的状态。
_Use_decl_annotations_
NTSTATUS
GpuRegQueryServiceString (PCWSTR Name, PWCHAR Buf, ULONG BufBytes, PUNICODE_STRING Out)
{
  OBJECT_ATTRIBUTES Oa;
  HANDLE            Key = NULL;
  NTSTATUS          St;

  RtlZeroMemory(Out, sizeof(*Out));
  if (mServicePath.Length == 0 || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return STATUS_OBJECT_NAME_NOT_FOUND;
  }
  InitializeObjectAttributes(&Oa, &mServicePath, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
  St = ZwOpenKey(&Key, KEY_READ, &Oa);
  if (!NT_SUCCESS(St)) {
    return St;
  }
  St = GpuRegQueryString(Key, Name, Buf, BufBytes, Out);
  ZwClose(Key);
  return St;
}

// 记下驱动对象、存服务键路径，读 LiveLog（缺省 0）与文件轮转的两个值（LogFileMaxMB、LogFilesKeep，缺省 64 MiB
// 与 4 份）。三个值先读持久状态键、再读参数键（GpuRegQueryULongSwitch），与其余开关一致。LiveLog 缺值、类型不对
// （不是 REG_DWORD）或键打不开都按 0：发行版不写日志文件，开发板的安装脚本在设备启动之前显式写 1
// （tools\install-gpu.ps1 与 tools\install-resident.ps1 共用 Set-GpuLiveLogOn）。轮转的两个值同理缺值按缺省；
// 越界写一行警告再用缺省。读完写一行开机的取值（文件上限与份数决定留下的证据跨度）。
_Use_decl_annotations_
VOID
GpuLogInit (PDRIVER_OBJECT DriverObject, PCUNICODE_STRING RegistryPath)
{
  ULONG          Val = 0;
  ULONG          Mb = GPU_LOG_FILE_MB_DEFAULT;
  ULONG          Keep = GPU_LOG_KEEP_DEFAULT;
  int            BadMb = 0;
  int            BadKeep = 0;

  KeInitializeMutex(&mFileMutex, 0);
  mFileMutexReady = TRUE;
  KeInitializeMutex(&mReadMutex, 0);
  mReadMutexReady = TRUE;

  mDriverObject = DriverObject;
  // 服务键本身也存一份（读 ImagePath 用）；存不下就让 GpuRegQueryServiceString 一律失败
  mServicePath.Buffer = mServicePathBuf;
  mServicePath.Length = 0;
  mServicePath.MaximumLength = sizeof(mServicePathBuf);
  if (RegistryPath == NULL || RegistryPath->Length == 0 ||
      !NT_SUCCESS(RtlAppendUnicodeStringToString(&mServicePath, RegistryPath))) {
    mServicePath.Length = 0;
  }
  if (!NT_SUCCESS(GpuRegQueryULongSwitch(L"LiveLog", &Val))) {
    Val = 0;                                         // 缺值或不是 REG_DWORD
  }
  // 轮转的单份上限（MiB）与保留份数（含当前文件）：缺值或类型不对按缺省，越界下面写一行再用缺省
  if (!NT_SUCCESS(GpuRegQueryULongSwitch(L"LogFileMaxMB", &Mb))) {
    Mb = GPU_LOG_FILE_MB_DEFAULT;
  }
  if (!NT_SUCCESS(GpuRegQueryULongSwitch(L"LogFilesKeep", &Keep))) {
    Keep = GPU_LOG_KEEP_DEFAULT;
  }
  mLiveLog = (Val != 0);
  mRotateLimit = GpuLogLimitBytes(Mb, &BadMb);
  mRotateAt = mRotateLimit;
  mRotateKeep = GpuLogKeepFiles(Keep, &BadKeep);
  if (BadMb != 0) {
    GpuLog('W', "log: Parameters\\LogFileMaxMB = %u is out of range (%u to %u MiB); using %u MiB",
           Mb, GPU_LOG_FILE_MB_MIN, GPU_LOG_FILE_MB_MAX, GPU_LOG_FILE_MB_DEFAULT);
  }
  if (BadKeep != 0) {
    GpuLog('W', "log: Parameters\\LogFilesKeep = %u is out of range (%u to %u); using %u",
           Keep, GPU_LOG_KEEP_MIN, GPU_LOG_KEEP_MAX, GPU_LOG_KEEP_DEFAULT);
  }
  // 开机的这一行给排障用：文件上限与保留份数决定留下的证据跨度，值与来源都写出来
  GpuLog('I', "log: live log file limit %llu bytes, keeping %u file(s) (Parameters\\LogFileMaxMB = %u, "
         "Parameters\\LogFilesKeep = %u)", mRotateLimit, mRotateKeep, Mb, Keep);
  // 落盘线程的两个事件在这里初始化，线程本身推迟到第一次落盘时建（GpuLogStartThread）
  KeInitializeEvent(&mPersistEvent, NotificationEvent, FALSE);
  KeInitializeEvent(&mPersistStop, NotificationEvent, FALSE);
  mPersistReady = TRUE;
  mInitTime = GpuNow100ns();
}

ULONG64
GpuLogTotal (VOID)
{
  KIRQL   Irql;
  ULONG64 T;

  KeAcquireSpinLock(&mLock, &Irql);
  T = mTotal;
  KeReleaseSpinLock(&mLock, Irql);
  return T;
}

BOOLEAN
GpuLogFileOpen (VOID)
{
  return mFile != NULL;
}

// 从 *From 起拷最多 OutLen 字节，一次不超过 GPU_LOG_READ_MAX（调用者按返回的 *From 接着读）。
// 起点早于环里最老内容时，被覆盖的字节数返回给 *Dropped。
// 自旋锁把 IRQL 提到 DISPATCH_LEVEL，而调用者的缓冲可能分页：诊断 Escape 的 GET_LOG 传进来的是 dxgkrnl 给的
// 内核缓冲，它的页可以不在内存里（0xD1 蓝屏就是这样：在 IRQL 2 上写一个处于 Transition 的页）。
// 所以 PASSIVE 时锁下只拷进非分页的 mReadStage，放锁后再写 Out；高于 PASSIVE 时调用者必须传非分页缓冲
// （CollectDbgInfo 与 CollectDiagnosticInfo 各自的暂存区）。
_Use_decl_annotations_
VOID
GpuLogRead (ULONG64 *From, PCHAR Out, ULONG OutLen, ULONG *Copied, ULONG64 *Dropped)
{
  KIRQL    Irql;
  ULONG64  F = *From;
  ULONG64  Oldest;
  ULONG64  Lost = 0;
  ULONG    N;
  BOOLEAN  Stage;

  *Copied = 0;
  *Dropped = 0;
  Stage = (KeGetCurrentIrql() <= APC_LEVEL && mReadMutexReady) ? TRUE : FALSE;   // APC_LEVEL 也能等 KMUTEX
  if (Stage) {
    (VOID)KeWaitForSingleObject(&mReadMutex, Executive, KernelMode, FALSE, NULL);
  }
  KeAcquireSpinLock(&mLock, &Irql);
  Oldest = GpuLogRingOldest(mTotal, GPU_LOG_RING_SIZE);
  if (F == MAXULONG64 || F > mTotal) {               // MAXULONG64：只要结尾位置
    F = mTotal;
  }
  if (F < Oldest) {
    Lost = Oldest - F;
    F = Oldest;
  }
  N = (Out == NULL) ? 0 : (ULONG)min(min(mTotal - F, (ULONG64)OutLen), (ULONG64)GPU_LOG_READ_MAX);
  if (N != 0) {
    GpuLogCopyOut(F, Stage ? mReadStage : Out, N);
  }
  KeReleaseSpinLock(&mLock, Irql);
  if (Stage) {
    if (N != 0) {
      RtlCopyMemory(Out, mReadStage, N);             // 已返回 PASSIVE：写调用者的分页缓冲合法
    }
    KeReleaseMutex(&mReadMutex, FALSE);
  }
  *From = F + N;
  *Copied = N;
  *Dropped = Lost;
}

// 句柄指向的对象是不是重解析点。查不到属性按失败处理，不当成普通对象放行。PASSIVE。
static NTSTATUS
GpuLogRefuseReparse (HANDLE H)
{
  FILE_BASIC_INFORMATION Bi;
  IO_STATUS_BLOCK        Iosb;
  NTSTATUS               Status;

  Status = ZwQueryInformationFile(H, &Iosb, &Bi, sizeof(Bi), FileBasicInformation);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  return (Bi.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ? STATUS_REPARSE_POINT_ENCOUNTERED : STATUS_SUCCESS;
}

// 打开日志目录下名为 Name 的文件，路径上不经过重解析点（规则见文件头的 GPU_LOG_VOLUME_ROOT 一段）。
// Access 由本函数补上 FILE_READ_ATTRIBUTES（核对属性要用）。失败时 *Out = NULL，*Level 返回失败的那一级：
// 0 = 卷根，1～3 = mLogDirs 的第几级，4 = 文件本身。失败码的含义：STATUS_REPARSE_POINT_ENCOUNTERED = 这一级是
// 重解析点，STATUS_TOO_MANY_LINKS = 文件有别的硬链接，其余是 ZwCreateFile 或查询属性的原样返回。PASSIVE。
static NTSTATUS
GpuLogOpenNoReparse (PHANDLE Out, PCWSTR Name, ACCESS_MASK Access, ULONG Share, ULONG Disposition, ULONG Options, PULONG Level)
{
  FILE_STANDARD_INFORMATION Si;
  UNICODE_STRING            Us;
  OBJECT_ATTRIBUTES         Oa;
  IO_STATUS_BLOCK           Iosb;
  HANDLE                    Dir = NULL;
  HANDLE                    Next = NULL;
  NTSTATUS                  Status;
  ULONG                     i;

  *Out = NULL;
  *Level = 0;
  RtlInitUnicodeString(&Us, GPU_LOG_VOLUME_ROOT);
  InitializeObjectAttributes(&Oa, &Us, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
  Status = ZwCreateFile(&Dir, FILE_TRAVERSE | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &Oa, &Iosb, NULL, 0,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                        FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  // 各级目录：相对上一级的句柄打开单个名字。句柄指向的就是核对过的那个目录，之后目录被改名或换掉也不影响它。
  for (i = 0; i < RTL_NUMBER_OF(mLogDirs); i++) {
    *Level = i + 1;
    RtlInitUnicodeString(&Us, mLogDirs[i]);
    InitializeObjectAttributes(&Oa, &Us, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, Dir, NULL);
    Status = ZwCreateFile(&Next, FILE_TRAVERSE | FILE_READ_ATTRIBUTES | SYNCHRONIZE, &Oa, &Iosb, NULL, 0,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                          FILE_DIRECTORY_FILE | FILE_OPEN_REPARSE_POINT | FILE_SYNCHRONOUS_IO_NONALERT, NULL, 0);
    ZwClose(Dir);
    Dir = NULL;
    if (!NT_SUCCESS(Status)) {
      return Status;
    }
    Status = GpuLogRefuseReparse(Next);
    if (!NT_SUCCESS(Status)) {
      ZwClose(Next);
      return Status;
    }
    Dir = Next;
    Next = NULL;
  }
  *Level = RTL_NUMBER_OF(mLogDirs) + 1;
  RtlInitUnicodeString(&Us, Name);
  InitializeObjectAttributes(&Oa, &Us, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, Dir, NULL);
  Status = ZwCreateFile(&Next, Access | FILE_READ_ATTRIBUTES, &Oa, &Iosb, NULL, FILE_ATTRIBUTE_NORMAL, Share, Disposition,
                        Options | FILE_OPEN_REPARSE_POINT | FILE_NON_DIRECTORY_FILE, NULL, 0);
  ZwClose(Dir);
  if (!NT_SUCCESS(Status)) {
    return Status;
  }
  Status = GpuLogRefuseReparse(Next);
  if (NT_SUCCESS(Status)) {
    Status = ZwQueryInformationFile(Next, &Iosb, &Si, sizeof(Si), FileStandardInformation);
    if (NT_SUCCESS(Status) && Si.NumberOfLinks > 1) {
      Status = STATUS_TOO_MANY_LINKS;
    }
  }
  if (!NT_SUCCESS(Status)) {
    ZwClose(Next);
    return Status;
  }
  *Out = Next;
  return STATUS_SUCCESS;
}

static NTSTATUS
GpuLogOpenFile (VOID)
{
  NTSTATUS           Status;

  // 目录由安装脚本建，驱动不建目录；打不开只记一次警告（失败在哪一级记在 mOpenFailLevel）
  Status = GpuLogOpenNoReparse(&mFile, GPU_LOG_NAME, FILE_APPEND_DATA | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               FILE_OPEN_IF, FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH, &mOpenFailLevel);
  if (!NT_SUCCESS(Status)) {
    mFile = NULL;
  } else {
    // 追加写。新文件、或上一段以整行结尾的文件，都按行首算；上一段停在半行上（上次写失败、蓝屏）时
    // 只影响第一个 overwritten 记号前多不多一个空行，不值得为它读文件尾
    mFileLineStart = TRUE;
  }
  return Status;
}

// 刚打开的文件当前长度（FileStandardInformation 不要求特定访问权）；查不到按 0（不因此轮转）。持 mFileMutex
static ULONG64
GpuLogQueryFileBytes (VOID)
{
  FILE_STANDARD_INFORMATION Si;
  IO_STATUS_BLOCK           Iosb;

  if (mFile != NULL && NT_SUCCESS(ZwQueryInformationFile(mFile, &Iosb, &Si, sizeof(Si), FileStandardInformation))) {
    return (ULONG64)Si.EndOfFile.QuadPart;
  }
  return 0;
}

// 第 Gen 代轮转文件的名字 rk3588gpu-kernel.log.<Gen>（Gen 从 1 起，最多两位）。Buf 至少 GPU_LOG_GEN_NAME_MAX 个
// WCHAR，返回这个缓冲（结尾有 NUL），调用者拿它当文件名用。
static PCWSTR
GpuLogGenName (PWSTR Buf, ULONG Gen)
{
  const ULONG Base = (ULONG)(sizeof(GPU_LOG_NAME) / sizeof(WCHAR) - 1);   // 基础名的字符数
  PWSTR       P = Buf + Base;

  RtlCopyMemory(Buf, GPU_LOG_NAME, Base * sizeof(WCHAR));
  *P++ = L'.';
  if (Gen >= 10) {
    *P++ = (WCHAR)(L'0' + (Gen / 10) % 10);
  }
  *P++ = (WCHAR)(L'0' + Gen % 10);
  *P = L'\0';
  return Buf;
}

// 把句柄指向的文件改名为第 Gen 代（持 mFileMutex，PASSIVE）。只给文件名、RootDirectory 留空：在源文件所在的目录里
// 改名，系统不再按路径解析目标。源文件的目录已经由 GpuLogOpenNoReparse 逐级核对过；目标写成完整路径时系统会重新
// 解析一遍，途中的重解析点会把覆盖引到别的目录。同名的一代存在时覆盖它（ReplaceIfExists）。
static NTSTATUS
GpuLogRenameToGen (HANDLE H, ULONG Gen)
{
  static union {                                     // 联合保证 HANDLE 成员对齐；只在 mFileMutex 下用
    GPU_FILE_RENAME_INFORMATION Ri;
    UCHAR                       B[FIELD_OFFSET(GPU_FILE_RENAME_INFORMATION, FileName) + GPU_LOG_GEN_NAME_MAX * sizeof(WCHAR)];
  } RenameBuf;
  GPU_FILE_RENAME_INFORMATION *Ri = &RenameBuf.Ri;
  WCHAR             Name[GPU_LOG_GEN_NAME_MAX];
  UNICODE_STRING    Us;
  IO_STATUS_BLOCK   Iosb;

  RtlInitUnicodeString(&Us, GpuLogGenName(Name, Gen));
  RtlZeroMemory(&RenameBuf, sizeof(RenameBuf));
  Ri->u.ReplaceIfExists = TRUE;
  Ri->RootDirectory = NULL;
  Ri->FileNameLength = Us.Length;
  RtlCopyMemory(Ri->FileName, Us.Buffer, Us.Length);
  return ZwSetInformationFile(H, &Iosb, Ri,
                              (ULONG)(FIELD_OFFSET(GPU_FILE_RENAME_INFORMATION, FileName) + Ri->FileNameLength),
                              FileRenameInformation);
}

// 轮转（持 mFileMutex，PASSIVE，mFile 已开）。关写句柄 → 以 DELETE 打开当前文件 → 按 GpuLogRotatePlan 给出的计划
// 依次做（删除最老的一份、把留给下一代的那几份后移一位、当前文件改名为 .log.1）→ 重开日志文件。
// 每一步的旧文件都经 GpuLogOpenNoReparse 打开（路径逐级核对），这一代还不存在就跳过这一步。
// 任何一步失败就停在原地：当前文件不改名，重开原文件接着写，mRotateAt 推后 GPU_LOG_ROTATE_RETRY。
// 返回失败那一步的状态（STATUS_SUCCESS = 全部成功）；*Reopen 回重开的状态；*OldBytes 回改名前的长度；
// *NextAt 回这一次之后的下一个阈值；*FailFrom、*FailTo 返回失败那一步的代（0 = 当前文件，目标 0 = 删除）。
static NTSTATUS
GpuLogRotateLocked (NTSTATUS *Reopen, ULONG64 *OldBytes, ULONG64 *NextAt, ULONG *FailFrom, ULONG *FailTo)
{
  GPU_LOG_ROTATE_STEP        Steps[GPU_LOG_KEEP_MAX];
  FILE_DISPOSITION_INFORMATION Disp;
  WCHAR             Name[GPU_LOG_GEN_NAME_MAX];
  IO_STATUS_BLOCK   Iosb;
  NTSTATUS          Status;
  NTSTATUS          Close;
  HANDLE            H = NULL;                        // 当前文件的 DELETE 句柄，最后一步用它改名
  HANDLE            S = NULL;                        // 某一代旧文件的 DELETE 句柄
  LARGE_INTEGER     Off;
  CHAR              Marker[GPU_LOG_ROTATE_MAX];
  uint32_t          MLen;
  ULONG             NSteps;
  ULONG             Level;
  ULONG             i;

  *OldBytes = mFileBytes;
  *FailFrom = 0;
  *FailTo = 0;
  (VOID)ZwFlushBuffersFile(mFile, &Iosb);
  ZwClose(mFile);
  mFile = NULL;

  NSteps = GpuLogRotatePlan(mRotateKeep, Steps, RTL_NUMBER_OF(Steps));
  if (NSteps == 0) {
    // 保留份数越界（GpuLogInit 已夹进范围）：不动文件，按改名失败处理，下一轮再试
    Status = STATUS_INVALID_PARAMETER;
    *FailTo = 1;
  } else {
    Status = GpuLogOpenNoReparse(&H, GPU_LOG_NAME, DELETE | SYNCHRONIZE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                                 FILE_SYNCHRONOUS_IO_NONALERT, &Level);
    if (!NT_SUCCESS(Status)) {
      *FailTo = 1;                                   // 当前文件打不开：最后一步没法做
    }
  }
  for (i = 0; NT_SUCCESS(Status) && i < NSteps; i++) {
    ULONG GenLevel = 0;

    if (Steps[i].From != 0) {
      Close = GpuLogOpenNoReparse(&S, GpuLogGenName(Name, Steps[i].From), DELETE | SYNCHRONIZE,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, FILE_OPEN,
                                  FILE_SYNCHRONOUS_IO_NONALERT, &GenLevel);
      if (Close == STATUS_OBJECT_NAME_NOT_FOUND || Close == STATUS_OBJECT_PATH_NOT_FOUND) {
        continue;                                    // 这一代还没轮转到过：没有要删、要移的文件
      }
      if (!NT_SUCCESS(Close)) {
        Status = Close;
      } else if (Steps[i].To == 0) {
        Disp.DeleteFile = TRUE;                      // 删除在关句柄时生效
        Status = ZwSetInformationFile(S, &Iosb, &Disp, sizeof(Disp), FileDispositionInformation);
        ZwClose(S);
        S = NULL;
      } else {
        Status = GpuLogRenameToGen(S, Steps[i].To);
        ZwClose(S);
        S = NULL;
      }
    } else {
      Status = GpuLogRenameToGen(H, Steps[i].To);    // 当前文件成为第 1 代
      ZwClose(H);
      H = NULL;
    }
    if (!NT_SUCCESS(Status)) {
      *FailFrom = Steps[i].From;
      *FailTo = Steps[i].To;
    }
  }
  if (H != NULL) {
    ZwClose(H);                                      // 中途停下时当前文件的 DELETE 句柄还拿着
  }
  if (S != NULL) {
    ZwClose(S);
  }

  *Reopen = GpuLogOpenFile();
  mFileBytes = GpuLogQueryFileBytes();
  if (NT_SUCCESS(Status)) {
    mRotateAt = mRotateLimit;
    if (mFile != NULL) {
      // 新文件第一行：给按行号截段的板上脚本一个记号（不是 "[时间] L" 格式，按 E/W 行截段的脚本不会数到它）
      MLen = GpuLogRotateMarker(Marker, (uint32_t)sizeof(Marker), *OldBytes);
      Off.HighPart = -1;
      Off.LowPart = FILE_WRITE_TO_END_OF_FILE;
      if (MLen != 0 && NT_SUCCESS(ZwWriteFile(mFile, NULL, NULL, NULL, &Iosb, Marker, MLen, &Off, NULL))) {
        mFileBytes += MLen;
      }
    }
  } else {
    // 改名失败：接着写原文件，阈值推到当前长度加 1 MiB 再试。重开也失败时按改名前的长度算
    mRotateAt = GpuLogNextRotateAt((mFile != NULL) ? mFileBytes : *OldBytes, GPU_LOG_ROTATE_RETRY);
  }
  *NextAt = mRotateAt;
  return Status;
}

static VOID GpuLogPersistWorker (BOOLEAN AllowOpen, BOOLEAN AllowRotate);

// 落盘线程本体。等"到阈值的信号"或每秒一次的定时落盘（作为最后的处理），醒来就往已打开的文件写。
// 只走 GpuLogPersistWorker(FALSE, TRUE)：开文件仍由风险点的 GpuLogPersist 做，本线程不新开文件——D0/休眠沿途开文件会失败或阻塞。
// 轮转允许（AllowRotate = TRUE）。轮转要关文件再重开，但那是同一个文件、同一条路径，且本线程是主要的写入者；
// 不让它轮转就没有别人轮转了（风险点在开机显示初始化之后基本不再出现）。
_Function_class_(KSTART_ROUTINE)
static VOID
GpuLogPersistThread (PVOID Context)
{
  PVOID         Objs[2];
  LARGE_INTEGER Timeout;
  NTSTATUS      St;

  UNREFERENCED_PARAMETER(Context);
  Objs[0] = &mPersistStop;
  Objs[1] = &mPersistEvent;
  for (;;) {
    Timeout.QuadPart = -(LONGLONG)GPU_LOG_TICK_MS * 10000;
    St = KeWaitForMultipleObjects(2, Objs, WaitAny, Executive, KernelMode, FALSE, &Timeout, NULL);
    if (St == STATUS_WAIT_0) {
      break;                                         // GpuLogClose 叫停
    }
    if (St == STATUS_WAIT_1) {
      KeClearEvent(&mPersistEvent);                  // 这一次的请求由下面这次落盘还掉
    }
    GpuLogPersistWorker(FALSE, TRUE);
  }
  PsTerminateSystemThread(STATUS_SUCCESS);
}

// 建落盘线程。只在 PASSIVE 且持 mFileMutex 时调（与 GpuLogClose 置 mClosed、GpuLogStopThread 互斥），同一时刻只建一个。
// 不在 GpuLogInit 里建：DriverEntry 失败时驱动被直接卸下（不调 DxgkDdiUnload），那时还有活线程就是蓝屏。所以推迟到
// "距 GpuLogInit 已过 GPU_LOG_THREAD_DELAY_MS 的第一次落盘"——那时 DriverEntry 早已返回成功，失败路径不可能再有落盘调用。
// 返回 TRUE = 线程在跑（或刚建好）。
static BOOLEAN
GpuLogStartThread (VOID)
{
  OBJECT_ATTRIBUTES Oa;
  HANDLE            H = NULL;
  NTSTATUS          St;

  if (!mPersistReady || KeGetCurrentIrql() != PASSIVE_LEVEL || mClosed) {
    return FALSE;
  }
  if (mPersistThread != NULL) {
    LARGE_INTEGER Zero;

    // RemoveDevice 等线程超时后（GpuLogStopThread(FALSE)）引用留着，线程已收到停止事件、退出后不再落盘。以 0 超时
    // 查一次线程对象：还在跑（没叫停过，或叫停后还卡在一次写里）就照旧；已退出就放掉引用，往下新建一个。
    Zero.QuadPart = 0;
    if (KeWaitForSingleObject(mPersistThread, Executive, KernelMode, FALSE, &Zero) != STATUS_SUCCESS) {
      return TRUE;
    }
    ObDereferenceObject(mPersistThread);
    mPersistThread = NULL;
    GpuLog('I', "log: the previous persist thread has exited (its stop timed out at RemoveDevice): starting a new one");
  }
  if (GpuNow100ns() - mInitTime < (ULONG64)GPU_LOG_THREAD_DELAY_MS * 10000u) {
    return FALSE;
  }
  KeClearEvent(&mPersistStop);                       // 上一次 GpuLogClose 停过线程时留下的置位
  InitializeObjectAttributes(&Oa, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
  St = PsCreateSystemThread(&H, THREAD_ALL_ACCESS, &Oa, NULL, NULL, GpuLogPersistThread, NULL);
  if (!NT_SUCCESS(St)) {
    GpuLog('W', "log: PsCreateSystemThread failed 0x%08x; the file is only written at risk points", St);
    return FALSE;
  }
  St = ObReferenceObjectByHandle(H, THREAD_ALL_ACCESS, *PsThreadType, KernelMode, (PVOID *)&mPersistThread, NULL);
  if (!NT_SUCCESS(St)) {
    // 无法获得线程对象：线程已经在跑。置停止事件后等它退出，否则它退出后我们再也停不了它
    mPersistThread = NULL;
    KeSetEvent(&mPersistStop, IO_NO_INCREMENT, FALSE);
    (VOID)ZwWaitForSingleObject(H, FALSE, NULL);
    ZwClose(H);
    GpuLog('W', "log: ObReferenceObjectByHandle(thread) failed 0x%08x (thread stopped and waited for)", St);
    return FALSE;
  }
  ZwClose(H);
  return TRUE;
}

// 停落盘线程。Forever = FALSE（RemoveDevice）时最多等 GPU_LOG_THREAD_STOP_MS；超时返回 FALSE，线程引用照旧保留
// （mPersistThread 不清），调用者别关文件——它可能正卡在一次写里，卸载路径再以 Forever = TRUE 等它退出。
// 等待结果只认 STATUS_SUCCESS：STATUS_TIMEOUT 的 NT_SUCCESS 也为真。
static BOOLEAN
GpuLogStopThread (BOOLEAN Forever)
{
  LARGE_INTEGER Timeout;
  NTSTATUS      St;

  if (mPersistThread == NULL) {
    return TRUE;
  }
  KeSetEvent(&mPersistStop, IO_NO_INCREMENT, FALSE);
  Timeout.QuadPart = -(LONGLONG)GPU_LOG_THREAD_STOP_MS * 10000;
  St = KeWaitForSingleObject(mPersistThread, Executive, KernelMode, FALSE, Forever ? NULL : &Timeout);
  if (St != STATUS_SUCCESS) {
    return FALSE;
  }
  ObDereferenceObject(mPersistThread);
  mPersistThread = NULL;
  return TRUE;
}

// "风险步骤前逐步落盘"的开关：1 = 每一次 GpuLogPersistStep 都同步写穿，推迟期内也照常同步写穿（见下面
// GpuLogPersistDeferred）。由 device.c 的 GpuHwUpLocked 按残留状态标记（上电之前 GPU 电源域已开着，说明上一次启动没走完
// 上电链）置、清；本项目只有一张 GPU，按文件静态变量存（同 device.c 的 g_RkgStartFailStatus）。
static volatile LONG mStepPersist;

// 处在"推迟同步落盘"期内的线程（NULL = 没有）：整卡运行时电源切换（gpu_rtpm.c 的 gpuRtpmDo）在温断电、温重启前后
// 经 GpuLogDeferSyncEnter / GpuLogDeferSyncLeave 进出。切换在 CtlLock 下串行、本项目只有一张 GPU，记一个线程就够。
static PVOID volatile mDeferThread;

// 置/清"本线程推迟同步落盘"。期内本线程的 GpuLogPersist / GpuLogPersistIfOpen 不拿 mFileMutex、不访问文件，只叫醒
// 落盘线程。理由（开发板读数见 docs/kmd/power/runtime-pm/design.md"温重启的耗时"）：写穿在
// SD 卡上没有上界，等 mFileMutex、ZwWriteFile、ZwFlushBuffersFile 各段都出现过秒级，切换期间持 CtlLock、提交方都在等，
// 一次上电被拖过 2 s 就触发了真实的整卡复位。Leave 只清本线程置的那一次，没在期内时调也无害（device.c 的失败分支先调
// 它，失败现场照常同步写穿）。任意 IRQL（只写原子量）。
_Use_decl_annotations_
VOID
GpuLogDeferSyncEnter (VOID)
{
  (VOID)InterlockedExchangePointer(&mDeferThread, (PVOID)KeGetCurrentThread());
}

_Use_decl_annotations_
VOID
GpuLogDeferSyncLeave (VOID)
{
  (VOID)InterlockedCompareExchangePointer(&mDeferThread, NULL, (PVOID)KeGetCurrentThread());
}

// GpuLogPersistWorker 入口的推迟判断：当前线程在推迟期内且逐步落盘没开时，叫醒落盘线程并返回 TRUE（调用方随即返回，
// 一次都不拿 mFileMutex）。落盘线程不在（驱动加载后约 10 s 内、建线程失败或日志已关）时什么都不做，同 GpuLogPersistStep：
// 退成"只写已开文件"也要拿 mFileMutex；这一段日志由之后的同步落盘或落盘线程补写。
static BOOLEAN
GpuLogPersistDeferred (VOID)
{
  if (InterlockedCompareExchangePointer(&mDeferThread, NULL, NULL) != (PVOID)KeGetCurrentThread() ||
      InterlockedCompareExchange(&mStepPersist, 0, 0) != 0) {
    return FALSE;
  }
  (VOID)GpuLogPersistAsync();
  return TRUE;
}

static VOID
GpuLogPersistWorker (BOOLEAN AllowOpen, BOOLEAN AllowRotate)
{
  IO_STATUS_BLOCK  Iosb;
  LARGE_INTEGER    Off;
  NTSTATUS         Status;
  KIRQL            Irql;
  BOOLEAN          OpenFailed = FALSE;
  NTSTATUS         OpenStatus = STATUS_SUCCESS;
  ULONG            OpenLevel = 0;                    // 打开失败在路径的哪一级（下标对应 LevelName）
  NTSTATUS         WriteStatus = STATUS_SUCCESS;
  BOOLEAN          Rotated = FALSE;                  // 本次落盘轮转过（结果在锁外记日志）
  NTSTATUS         RotStatus = STATUS_SUCCESS;
  NTSTATUS         RotReopen = STATUS_SUCCESS;
  ULONG64          RotOldBytes = 0;
  ULONG64          RotNextAt = 0;                    // 轮转后的下一个阈值
  ULONG64          RotLimit = 0;                     // 本次轮转用的上限
  ULONG            RotKeep = 0;                      // 本次轮转保留的份数
  ULONG            RotFailFrom = 0;                  // 失败那一步的代（0 = 当前文件）
  ULONG            RotFailTo = 0;                    // 失败那一步的目标代（0 = 删除）
  BOOLEAN          RotLogFail = FALSE;               // 这次改名失败要写一行（同一个状态只写第一次）
  ULONG            RotFailCount = 0;                 // 同一个状态之前失败过几次
  NTSTATUS         RotFailStatus = STATUS_SUCCESS;

  if (!mLiveLog || !mFileMutexReady || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return;
  }
  if (GpuLogPersistDeferred()) {
    return;                                          // 本线程在推迟期内（整卡运行时电源切换）：只叫醒了落盘线程
  }
  if (InterlockedCompareExchange(&mNoOpen, 0, 0) != 0) {
    AllowOpen = FALSE;                               // D0 期间只写已开的文件
    AllowRotate = FALSE;                             // 轮转要关文件再重开，同属"这条路径上别开文件"
  }

  (VOID)KeWaitForSingleObject(&mFileMutex, Executive, KernelMode, FALSE, NULL);
  (VOID)GpuLogStartThread();                         // 第一次到这个点（且驱动早已加载完）才建落盘线程；持锁建，与关文件互斥
  if (mFile == NULL) {
    if (!AllowOpen) {
      KeReleaseMutex(&mFileMutex, FALSE);
      return;
    }
    OpenStatus = GpuLogOpenFile();
    if (!NT_SUCCESS(OpenStatus)) {
      OpenLevel = mOpenFailLevel;
      OpenFailed = (BOOLEAN)(!mOpenWarned || OpenStatus != mOpenWarnStatus || OpenLevel != mOpenWarnLevel);
      mOpenWarned = TRUE;
      mOpenWarnStatus = OpenStatus;
      mOpenWarnLevel = OpenLevel;
    } else if (mPersisted == 0) {
      // 本次加载后第一次打开文件：从环里最老的内容开始写。
      // 文件关过再开（写失败关闭后、ReleaseHardware 关闭后设备在驱动不卸载的情况下再启动）不再把 mPersisted 拉回环里
      // 最老的位置，否则已落过盘的最多一个环会再追加一遍；接着上次的位置写，环已覆盖的部分由下面循环写"overwritten"标记。
      KeAcquireSpinLock(&mLock, &Irql);
      mPersisted = GpuLogRingOldest(mTotal, GPU_LOG_RING_SIZE);
      KeReleaseSpinLock(&mLock, Irql);
    }
    if (mFile != NULL) {
      // 打开时就已超上限（上一次加载留下的大文件）→ 先轮转再写
      mFileBytes = GpuLogQueryFileBytes();
      if (AllowRotate && GpuLogShouldRotate(mFileBytes, mRotateAt, 1, 0)) {
        Rotated = TRUE;
        RotStatus = GpuLogRotateLocked(&RotReopen, &RotOldBytes, &RotNextAt, &RotFailFrom, &RotFailTo);
      }
    }
  }

  while (mFile != NULL) {
    ULONG   N;
    ULONG64 Oldest;
    ULONG64 Lost = 0;

    // 一块 64 KiB。拷完就放锁，让写入方在两次 ZwWriteFile 之间追上；写文件在锁外做
    KeAcquireSpinLock(&mLock, &Irql);
    Oldest = GpuLogRingOldest(mTotal, GPU_LOG_RING_SIZE);
    if (mPersisted < Oldest) {
      Lost = Oldest - mPersisted;
      mPersisted = Oldest;
    }
    N = (ULONG)min(mTotal - mPersisted, (ULONG64)GPU_LOG_CHUNK);
    GpuLogCopyOut(mPersisted, mChunk, N);
    KeReleaseSpinLock(&mLock, Irql);

    if (Lost != 0) {
      CHAR     Marker[GPU_LOG_MARK_MAX];
      uint32_t MLen;

      // 上一个字节不是换行时行首补 '\n'（环覆盖把一段截在半行上，记号不许黏在消息后面）
      MLen = GpuLogOverwrittenMarker(Marker, (uint32_t)sizeof(Marker), Lost, mFileLineStart ? 1 : 0);
      Off.HighPart = -1;
      Off.LowPart = FILE_WRITE_TO_END_OF_FILE;
      if (MLen != 0 && NT_SUCCESS(ZwWriteFile(mFile, NULL, NULL, NULL, &Iosb, Marker, MLen, &Off, NULL))) {
        mFileLineStart = TRUE;                       // 记号行以换行结尾
        mFileBytes += MLen;
      }
    }
    // 轮转判断放在写这一块之前，环里没新内容（N == 0）也判一次。一次落盘最多轮转一次。
    // 不要求文件里上一个字节是换行：还有数据（N != 0）就等下一块，好在行首断开；
    // 没有更多数据就不再等，在这半行处断开——一直等下去就永远不轮转。
    if (AllowRotate && !Rotated && GpuLogShouldRotate(mFileBytes, mRotateAt, mFileLineStart ? 1 : 0, (N != 0) ? 1 : 0)) {
      Rotated = TRUE;
      RotStatus = GpuLogRotateLocked(&RotReopen, &RotOldBytes, &RotNextAt, &RotFailFrom, &RotFailTo);
      if (mFile == NULL) {
        break;                                       // 重开失败：这一轮不再写，下次落盘再试开
      }
    }
    if (N == 0) {
      break;
    }
    Off.HighPart = -1;
    Off.LowPart = FILE_WRITE_TO_END_OF_FILE;
    Status = ZwWriteFile(mFile, NULL, NULL, NULL, &Iosb, mChunk, N, &Off, NULL);
    if (!NT_SUCCESS(Status)) {
      WriteStatus = Status;
      ZwClose(mFile);
      mFile = NULL;
      break;
    }
    mPersisted += N;
    mFileBytes += N;
    mFileLineStart = (mChunk[N - 1] == '\n') ? TRUE : FALSE;   // 下一个记号要不要补换行看这个字节
  }
  if (mFile != NULL) {
    (VOID)ZwFlushBuffersFile(mFile, &Iosb);
  }
  // 阈值从"已经落到哪"重新起算。文件没开时上面没写，mPersisted 不动，下一次置位要再攒够一个阈值
  KeAcquireSpinLock(&mLock, &Irql);
  mPersistMark = mPersisted;
  KeReleaseSpinLock(&mLock, Irql);
  // 轮转的记账在锁内做，日志在锁外写。同一个改名状态只写第一行，之后只累计次数
  if (Rotated) {
    RotLimit = mRotateLimit;
    RotKeep = mRotateKeep;
    if (NT_SUCCESS(RotStatus)) {
      RotFailCount = mRotateFailCount;
      RotFailStatus = mRotateFailStatus;
      mRotateFailCount = 0;
      mRotateFailStatus = STATUS_SUCCESS;
    } else if (RotStatus != mRotateFailStatus) {
      RotLogFail = TRUE;
      RotFailCount = 1;
      mRotateFailStatus = RotStatus;
      mRotateFailCount = 1;
    } else {
      RotFailCount = ++mRotateFailCount;              // 同一个状态：只累计，不写行
    }
  }
  KeReleaseMutex(&mFileMutex, FALSE);

  // 警告写在锁外（写环不需要文件锁；下一次落盘时进文件）
  if (OpenFailed) {
    static const PCSTR LevelName[] = { "C:\\", "rock5t", "gpu", "logs", "rk3588gpu-kernel.log" };

    GpuLog('W', "log: cannot open the live log file C:\\rock5t\\gpu\\logs\\rk3588gpu-kernel.log: status 0x%08x at path "
           "component '%s'%s; ring buffer only", OpenStatus,
           (OpenLevel < RTL_NUMBER_OF(LevelName)) ? LevelName[OpenLevel] : "?",
           (OpenStatus == STATUS_REPARSE_POINT_ENCOUNTERED) ? " (it is a reparse point: junction, symbolic link or mount "
                                                              "point; the driver does not follow it)" :
           (OpenStatus == STATUS_TOO_MANY_LINKS) ? " (the file has more than one hard link; the driver does not append "
                                                   "to it)" : "");
  }
  if (!NT_SUCCESS(WriteStatus)) {
    GpuLog('W', "log: write to the live log file failed (status 0x%08x); file closed", WriteStatus);
  }
  if (Rotated && NT_SUCCESS(RotStatus)) {
    if (RotFailCount != 0) {
      GpuLog('I', "log: rotated at %llu bytes (limit %llu, keeping %u file(s)): previous file renamed to "
             "rk3588gpu-kernel.log.1; reopen 0x%08x; %u earlier attempts failed (last 0x%08x)",
             RotOldBytes, RotLimit, RotKeep, RotReopen, RotFailCount, RotFailStatus);
    } else {
      GpuLog('I', "log: rotated at %llu bytes (limit %llu, keeping %u file(s)): previous file renamed to "
             "rk3588gpu-kernel.log.1; reopen 0x%08x",
             RotOldBytes, RotLimit, RotKeep, RotReopen);
    }
  } else if (Rotated && RotLogFail) {
    // 失败的那一步写成"第几代改名为第几代"：0 作来源表示当前文件，0 作目标表示删除
    GpuLog('W', "log: rotation at %llu bytes failed at generation %u to %u (rename status 0x%08x, reopen 0x%08x); "
           "still appending, next attempt at %llu bytes (limit %llu, keeping %u file(s)); %u failure(s) of this "
           "status so far",
           RotOldBytes, RotFailFrom, RotFailTo, RotStatus, RotReopen, RotNextAt, RotLimit, RotKeep, RotFailCount);
  }
}

VOID
GpuLogPersist (VOID)
{
  GpuLogPersistWorker(TRUE, TRUE);
}

VOID
GpuLogPersistIfOpen (VOID)
{
  GpuLogPersistWorker(FALSE, FALSE);
}

// 不等文件的落盘请求：落盘线程在跑时只置位 mPersistEvent 叫醒它，调用方立即返回（≤ DISPATCH，不拿 mFileMutex、不访问文件）。
// 给不能被文件 I/O 卡住的线程用：写穿文件的一次写入加刷盘用时没有上限（开发板实测每次约 5 ms），调度线程在等待
// 期间不能绑槽、不能处理抢占。返回 FALSE = 落盘线程不在（驱动加载后 GPU_LOG_THREAD_DELAY_MS 以内、建线程失败或 GpuLogClose 之后），
// 由调用方决定是否改走同步的 GpuLogPersistIfOpen。mPersistThread 不加锁读：读到刚停掉的线程只多置位一次事件，无害。
_Use_decl_annotations_
BOOLEAN
GpuLogPersistAsync (VOID)
{
  if (!mPersistReady || mPersistThread == NULL) {
    return FALSE;
  }
  KeSetEvent(&mPersistEvent, IO_NO_INCREMENT, FALSE);
  return TRUE;
}

// mStepPersist 的说明见 GpuLogPersistWorker 之前
_Use_decl_annotations_
VOID
GpuLogSetStepPersist (BOOLEAN On)
{
  InterlockedExchange(&mStepPersist, (On != FALSE) ? 1 : 0);
}

// 风险步骤之前的那一次落盘。正常启动只叫醒落盘线程（不等文件，PASSIVE 路径也按它的代价省掉 4 ms 一步）：
// 真要卡死，下一次开机读到残留状态标记，这一遍的落盘就是逐步写穿，卡住时的最后几步都在文件里。落盘线程不在（驱动加载后的
// 前 10 s、建线程失败或日志已关）时什么都不做；同步的收尾落盘（GpuLogPersist）之后仍会把这一段写进文件。
_Use_decl_annotations_
VOID
GpuLogPersistStep (VOID)
{
  if (InterlockedCompareExchange(&mStepPersist, 0, 0) != 0) {
    GpuLogPersist();
    return;
  }
  (VOID)GpuLogPersistAsync();
}

// 置/清"不打开文件"开关。任意 IRQL（只写原子量）。
_Use_decl_annotations_
VOID
GpuLogSetNoOpen (BOOLEAN On)
{
  InterlockedExchange(&mNoOpen, On ? 1 : 0);
}

// 停落盘线程并关文件。Unload = FALSE（RemoveDevice、DriverEntry 失败之外的设备移除）时等线程最多
// GPU_LOG_THREAD_STOP_MS，超时则保留线程引用与文件句柄（它可能正卡在一次写里，关掉句柄它会往无效句柄上写），
// 留给卸载路径收尾；Unload = TRUE（DxgkDdiUnload、DriverEntry 失败出口）时不限时等到线程退出，驱动映像卸下之前
// 不再有线程在执行驱动代码。mClosed 先置上（持 mFileMutex，与建线程互斥）：置上之后落盘路径不会再建线程。
_Use_decl_annotations_
VOID
GpuLogClose (BOOLEAN Unload)
{
  if (!mFileMutexReady || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return;
  }
  (VOID)KeWaitForSingleObject(&mFileMutex, Executive, KernelMode, FALSE, NULL);
  mClosed = TRUE;
  KeReleaseMutex(&mFileMutex, FALSE);
  if (!GpuLogStopThread(Unload)) {
    GpuLog('W', "log: the persist thread did not exit in %u ms; the thread reference and the live log file are kept until "
           "the driver unloads", GPU_LOG_THREAD_STOP_MS);
    return;
  }
  (VOID)KeWaitForSingleObject(&mFileMutex, Executive, KernelMode, FALSE, NULL);
  if (mFile != NULL) {
    ZwClose(mFile);
    mFile = NULL;
  }
  KeReleaseMutex(&mFileMutex, FALSE);
}

// AddDevice 调：上一次 RemoveDevice 关过日志而驱动映像没有卸载时，清掉 mClosed，落盘线程按需重建、文件按需重开。
VOID
GpuLogReopen (VOID)
{
  if (!mFileMutexReady || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return;
  }
  (VOID)KeWaitForSingleObject(&mFileMutex, Executive, KernelMode, FALSE, NULL);
  mClosed = FALSE;
  KeReleaseMutex(&mFileMutex, FALSE);
}

VOID
GpuLogSaveToRegistry (VOID)
{
  PCHAR          Buf;
  KIRQL          Irql;
  ULONG          N;

  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return;
  }
  Buf = (PCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, GPU_LOG_SAVED_SIZE, GPU_POOL_TAG);
  if (Buf == NULL) {
    return;
  }
  KeAcquireSpinLock(&mLock, &Irql);
  N = (ULONG)min(mTotal, (ULONG64)GPU_LOG_SAVED_SIZE);
  GpuLogCopyOut(mTotal - N, Buf, N);
  KeReleaseSpinLock(&mLock, Irql);

  // 开机早期注册表刷不了盘，只写不强制刷（rtw89 实测）。用 ZwSetValueKey，不用 WdfRegistryAssignValue。
  // 写进持久状态键：参数键按系统规定只读，SavedLog 是驱动每次停止时覆盖写的运行时状态，重启 GPU 设备不能丢。
  (VOID)GpuRegWriteStateBinary(L"SavedLog", Buf, N);
  ExFreePoolWithTag(Buf, GPU_POOL_TAG);
}

// 给调度线程判断"环里有没有新内容、新内容里有没有 'W'/'E' 行"：返回当前结尾（下次的 From）；*WarnOrError = 从 From
// 起写入过级别为 W/E 的行。判定用写入时记下的最近一行 W/E 的位置（mLastWarnAt），持 mLock 只读两个数，不逐字节扫环——
// 两次调用之间写入量可达环的大小，逐字节扫时各 CPU 上的 GpuLogWrite（含 DPC）都在同一把锁上自旋。
_Use_decl_annotations_
ULONG64
GpuLogScanNew (ULONG64 From, BOOLEAN *WarnOrError)
{
  KIRQL   Irql;
  ULONG64 End;
  ULONG64 Last;

  KeAcquireSpinLock(&mLock, &Irql);
  End = mTotal;
  Last = mLastWarnAt;
  KeReleaseSpinLock(&mLock, Irql);
  *WarnOrError = (BOOLEAN)(GpuLogWarnSince(Last, From, End) != 0);
  return End;
}
