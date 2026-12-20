// csffw.h：Mali CSF 固件镜像解析、共享段全局接口结构与校验、非缓存内存的对齐拷贝/清零——纯逻辑，驱动与主机自测共用。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 不依赖 ntddk.h / windows.h：只用 MSVC 内建整数类型，不分配内存、不访问硬件，只做计算和填表。
// 结构布局、位定义、校验规则照 Linux panthor（GPL-2.0 or MIT 双许可，这里按 MIT 使用，保留其版权行）：
//   panthor_fw.c / panthor_fw.h：Copyright 2023 Collabora ltd.
// 固件镜像各段的布局与全局接口的字段含义见模块文档 [KMD-FW-LOAD]、[KMD-FW-BOOT]。
// 文档：KMD-FW-LOAD、KMD-FW-BOOT
#pragma once

typedef unsigned char    CSF_U8;
typedef unsigned short   CSF_U16;
typedef unsigned int     CSF_U32;
typedef unsigned __int64 CSF_U64;

#define CSF_NULL  ((void *)0)

// 编译期断言（不依赖 winnt.h 的 C_ASSERT，避免和它的宏重定义冲突）
#define CSF_C_ASSERT_JOIN2(a, b)  a##b
#define CSF_C_ASSERT_JOIN(a, b)   CSF_C_ASSERT_JOIN2(a, b)
#define CSF_C_ASSERT(e)           typedef char CSF_C_ASSERT_JOIN(CsfCAssert_, __LINE__)[(e) ? 1 : -1]
#define CSF_OFFSETOF(t, f)        ((CSF_U32)(CSF_U64)&(((t *)0)->f))

// ---- 固件文件头（panthor_fw.c struct panthor_fw_binary_hdr，20 字节） ----------------------------
#define CSF_FW_HDR_MAGIC            0xC3F13A6Eu   // CSF_FW_BINARY_HEADER_MAGIC
#define CSF_FW_HDR_MAJOR_MAX        0u            // CSF_FW_BINARY_HEADER_MAJOR_MAX
#define CSF_FW_HDR_SIZE             20u

// ---- entry 头（panthor_fw.c CSF_FW_BINARY_ENTRY_*） ----------------------------------------------
#define CSF_ENTRY_TYPE(e)           ((e) & 0xFFu)
#define CSF_ENTRY_SIZE(e)           (((e) >> 8) & 0xFFu)          // 含 ehdr 自身的字节数
#define CSF_ENTRY_UPDATE            0x40000000u                   // bit30，panthor 不用
#define CSF_ENTRY_OPTIONAL          0x80000000u                   // bit31，不认识的类型带它就跳过

#define CSF_ENTRY_TYPE_IFACE              0u
#define CSF_ENTRY_TYPE_CONFIG             1u
#define CSF_ENTRY_TYPE_FUTF_TEST          2u
#define CSF_ENTRY_TYPE_TRACE_BUFFER       3u
#define CSF_ENTRY_TYPE_TIMELINE_METADATA  4u
#define CSF_ENTRY_TYPE_BUILD_INFO         6u

// ---- IFACE（段）flags（panthor_fw.c CSF_FW_BINARY_IFACE_ENTRY_*） --------------------------------
#define CSF_IFACE_RD                0x00000001u
#define CSF_IFACE_WR                0x00000002u
#define CSF_IFACE_EX                0x00000004u
#define CSF_IFACE_CACHE_MODE_MASK   0x00000018u   // [4:3]：0 NONE，1 CACHED，2 UNCACHED_COHERENT，3 CACHED_COHERENT
#define CSF_IFACE_CACHE_MODE_CACHED 0x00000008u
#define CSF_IFACE_PROT              0x00000020u   // 保护模式段：整段跳过
#define CSF_IFACE_SHARED            0x40000000u   // 与主机共享（接口区）
#define CSF_IFACE_ZERO              0x80000000u   // 数据之外清零
#define CSF_IFACE_SUPPORTED         (CSF_IFACE_RD | CSF_IFACE_WR | CSF_IFACE_EX | CSF_IFACE_CACHE_MODE_MASK | \
                                     CSF_IFACE_PROT | CSF_IFACE_SHARED | CSF_IFACE_ZERO)
CSF_C_ASSERT(CSF_IFACE_SUPPORTED == 0xC000003Fu);   // 与伪代码 f & ~0xC000003F 一致

#define CSF_MCU_SHARED_VA           0x04000000u   // CSF_MCU_SHARED_REGION_START（panthor_fw.c）
#define CSF_PAGE_SIZE               0x1000u       // MCU VM 页大小 4 KiB（panthor_vm_page_size）
#define CSF_FW_MAX_SECTIONS         16u           // = RK3588GPU_FW_MAX_SECTIONS
#define CSF_NO_INDEX                0xFFFFFFFFu

// 段跳过原因
#define CSF_SKIP_NONE               0u
#define CSF_SKIP_PROT               1u            // PROT 段（panthor：warn 后 return 0）
#define CSF_SKIP_EMPTY              2u            // va.end == va.start（panthor：!section_size 直接 return 0）

// 解析错误码（0 = 成功）
#define CSF_OK                      0
#define CSF_E_TRUNCATED             1             // 镜像比头部/entry 说的短
#define CSF_E_MAGIC                 2
#define CSF_E_VERSION               3
#define CSF_E_ALIGN                 4             // entry 偏移/大小不是 4 的倍数
#define CSF_E_ENTRY                 5             // entry 越界或大小 < 4
#define CSF_E_SECTION               6             // 段头字段不合理
#define CSF_E_FLAGS                 7             // 段带不支持的 flags
#define CSF_E_SHARED                8             // 0x04000000 段没有 SHARED，或找不到共享段
#define CSF_E_TOO_MANY              9             // IFACE entry 超过 CSF_FW_MAX_SECTIONS
#define CSF_E_OVERLAP               10            // 两个要装载的段 VA 重叠（panthor 由 VM 层拒绝）
#define CSF_E_UNKNOWN               11            // 不认识且不带 OPTIONAL 的 entry 类型

typedef struct _CSF_FW_SECTION {
  CSF_U32  EntryOffset;     // ehdr 在镜像里的偏移
  CSF_U32  Ehdr;
  CSF_U32  Flags;           // CSF_IFACE_*
  CSF_U32  VaStart;         // va.start（含）
  CSF_U32  VaEnd;           // va.end（不含）
  CSF_U32  DataStart;       // data.start：整个文件里的偏移
  CSF_U32  DataEnd;         // data.end（不含）
  CSF_U32  NameOffset;      // 名字在镜像里的偏移（entry 剩余字节）
  CSF_U32  NameLen;
  CSF_U32  Load;            // 1 = 要分配、拷数据、映射；0 = 跳过
  CSF_U32  SkipReason;      // CSF_SKIP_*
  CSF_U32  ReadOnly;        // 没有 WR → GPU 只读映射（DRM_PANTHOR_VM_BIND_OP_MAP_READONLY）
  CSF_U32  NoExec;          // 没有 EX → 不可执行（MAP_NOEXEC）
  CSF_U32  Cached;          // cache mode == CACHED 才 GPU 侧可缓存，其余 MAP_UNCACHED
} CSF_FW_SECTION;

typedef struct _CSF_FW_INFO {
  CSF_U32  ImageSize;
  CSF_U32  Magic;
  CSF_U32  Minor;
  CSF_U32  Major;
  CSF_U32  VersionHash;
  CSF_U32  EntriesEnd;      // 头部 size 字段：entry 区结束偏移
  CSF_U32  EntryCount;
  CSF_U32  SectionCount;    // IFACE entry 数（含 PROT/空段）
  CSF_FW_SECTION Section[CSF_FW_MAX_SECTIONS];
  CSF_U32  SharedIndex;     // VA 0x04000000 那一段在 Section[] 的下标，CSF_NO_INDEX = 没有
  CSF_U32  LoadBytes;       // 要分配的段字节合计（非 PROT、非空）
  CSF_U32  BuildInfoOffset; // "git_sha: " 之后的字符串在镜像里的偏移（0 = 没有）
  CSF_U32  BuildInfoLen;    // 不含结尾 NUL
  CSF_U32  ErrorOffset;     // 出错的 entry 偏移
  const char *Error;        // 第一个错误的说明（静态 ASCII 字符串），成功时为 "ok"
} CSF_FW_INFO;

// 每解析完一个 entry 回调一次（主机自测用它按 tools/fwparse.py 的格式打印；驱动用它记日志）
typedef struct _CSF_FW_ENTRY {
  CSF_U32  Offset;          // ehdr 偏移
  CSF_U32  Ehdr;
  CSF_U32  Type;
  CSF_U32  Size;            // 含 ehdr
  const CSF_U8 *Body;       // ehdr 之后
  CSF_U32  BodyLen;
  const CSF_FW_SECTION *Section;   // IFACE：解析结果；其它类型 CSF_NULL
  CSF_U32  MetaStart;       // BUILD_INFO：meta_start / meta_size（原样）
  CSF_U32  MetaSize;
} CSF_FW_ENTRY;

typedef void CSF_FW_ENTRY_FN(void *Ctx, const CSF_FW_ENTRY *Entry);

// 按 panthor_fw_load() / panthor_fw_load_entry() / panthor_fw_load_section_entry() / panthor_fw_read_build_info()
// 的规则解析镜像。只读 Image，不分配。返返回 CSF_OK 或 CSF_E_*，Info->Error 给出原因。
int CsfFwParse(const CSF_U8 *Image, CSF_U32 Size, CSF_FW_INFO *Info, CSF_FW_ENTRY_FN *OnEntry, void *Ctx);

// ---- 非缓存（可能是 Device 属性）内存的对齐写（不用 memset/memcpy，只用对齐的 4/8 字节访问） -------
// Dst 必须 4 字节对齐；Len 字节（清零要求 4 的倍数）。8 字节对齐处用 64 位写，其余 32 位写。
void CsfNcZero(volatile CSF_U32 *Dst, CSF_U32 Len);
// Src 是普通内存（按字节读，可以不对齐：panthor_fw_load_section_entry() 不要求 data.start 对齐；本开发板 7 段的
// data.start 0x131C/0x13A0/0x26C4/0x16AC8/0x43000 恰好都是 4 的倍数，但不是 8 的倍数，依据 tools/fwparse.py 输出）；
// Dst 按 ULONG 写，
// 尾部不足 4 字节时对目标做一次 ULONG 读-改-写。
void CsfNcCopy(volatile CSF_U32 *Dst, const CSF_U8 *Src, CSF_U32 Len);

// ---- 全局接口（panthor_fw.h） -----------------------------------------------------------------
#define CSF_IFACE_VERSION(maj, min, pat)  (((CSF_U32)(maj) << 24) | ((CSF_U32)(min) << 16) | (CSF_U32)(pat))
#define CSF_IFACE_VERSION_EXPECTED        CSF_IFACE_VERSION(1, 5, 0)       // 必须是 0x01050000
CSF_C_ASSERT(CSF_IFACE_VERSION_EXPECTED == 0x01050000u);
#define CSF_GROUP_CONTROL_OFFSET          0x1000u   // panthor_fw.c CSF_GROUP_CONTROL_OFFSET
#define CSF_STREAM_CONTROL_OFFSET         0x40u     // panthor_fw.c CSF_STREAM_CONTROL_OFFSET
#define CSF_MIN_CSGS                      3u        // panthor_fw.c MIN_CSGS
#define CSF_MAX_CSGS                      31u       // panthor_fw.h MAX_CSGS
#define CSF_MIN_CS_PER_CSG                8u        // panthor_fw.c MIN_CS_PER_CSG
#define CSF_MAX_CS_PER_CSG                32u       // panthor_fw.h MAX_CS_PER_CSG

// GLB_REQ / GLB_ACK 位（panthor_fw.h struct panthor_fw_global_input_iface）
#define CSF_GLB_HALT                0x00000001u
#define CSF_GLB_CFG_PROGRESS_TIMER  0x00000002u
#define CSF_GLB_CFG_ALLOC_EN        0x00000004u
#define CSF_GLB_CFG_POWEROFF_TIMER  0x00000008u
#define CSF_GLB_COUNTER_EN          0x00000080u
#define CSF_GLB_PING                0x00000100u
#define CSF_GLB_IDLE_EN             0x00000400u
#define CSF_GLB_IDLE                0x04000000u
#define CSF_GLB_REQ_MASK            0x000007FFu   // GENMASK(10, 0)
#define CSF_GLB_EVT_MASK            0x07F00000u   // GENMASK(26, 20)
#define CSF_GLB_CFG_MASK            (CSF_GLB_CFG_ALLOC_EN | CSF_GLB_CFG_POWEROFF_TIMER | CSF_GLB_CFG_PROGRESS_TIMER)
CSF_C_ASSERT(CSF_GLB_CFG_MASK == 0xEu);
// ack_irq_mask（panthor_fw_init_global_iface，v < 4.1 不加 GLB_STATE_MASK）= 0x0400050E
#define CSF_GLB_ACK_IRQ_MASK        (CSF_GLB_CFG_ALLOC_EN | CSF_GLB_PING | CSF_GLB_CFG_PROGRESS_TIMER | \
                                     CSF_GLB_CFG_POWEROFF_TIMER | CSF_GLB_IDLE_EN | CSF_GLB_IDLE)
CSF_C_ASSERT(CSF_GLB_ACK_IRQ_MASK == 0x0400050Eu);
// 定时器（panthor_fw.c 顶部宏、panthor_fw_conv_timeout）
#define CSF_PROGRESS_TIMEOUT_CYCLES  (5ull * 500 * 1024 * 1024)   // PROGRESS_TIMEOUT_CYCLES
#define CSF_PROGRESS_TIMEOUT_SHIFT   10                           // PROGRESS_TIMEOUT_SCALE_SHIFT
#define CSF_PROGRESS_TIMER_VALUE     ((CSF_U32)(CSF_PROGRESS_TIMEOUT_CYCLES >> CSF_PROGRESS_TIMEOUT_SHIFT))
CSF_C_ASSERT(CSF_PROGRESS_TIMER_VALUE == 0x271000u);
#define CSF_IDLE_HYSTERESIS_US       800u                         // IDLE_HYSTERESIS_US
#define CSF_PWROFF_HYSTERESIS_US     10000u                       // PWROFF_HYSTERESIS_US
#define CSF_GLB_TIMER_VAL_MASK       0x7FFFFFFFu                  // GLB_TIMER_VAL(x) = x & GENMASK(30, 0)
#define CSF_GLB_TIMER_SOURCE_GPU     0x80000000u                  // GLB_TIMER_SOURCE_GPU_COUNTER
// halt_status（panthor_fw.h enum panthor_fw_halt_status）
#define CSF_HALT_OK                  0u
#define CSF_HALT_ON_PANIC            0x4Eu
#define CSF_HALT_ON_WATCHDOG         0x4Fu

// ---- 性能计数器：GLB_REQ / GLB_ACK 的四个位与 perfcnt_config、perfcnt_size 两个字段 --------------------------------
// 位号同 panthor_fw.h 的 GLB_PERFCNT_*；字段与握手同 Arm kbase 的 csf/mali_kbase_csf_registers.h（GLB_REQ_PRFCNT_*、
// GLB_PRFCNT_CONFIG、GLB_PRFCNT_SIZE）与 hwcnt/backend/mali_kbase_hwcnt_backend_csf_if_fw.c。
// EN 是 level 位：主机置 1 打开计数器、清 0 关闭，固件把 ack 的同一位设为相同的值表示已生效。
// SAMPLE 是 toggle 位：主机把它翻成与 ack 相反并写全局门铃寄存器，固件写完一个样本后把 ack 翻成一致。
// THRESHOLD、OVERFLOW 是事件位：固件翻 ack，主机把 ack 的值写回 req 表示已处理。
#define CSF_GLB_PERFCNT_EN           0x00000020u
#define CSF_GLB_PERFCNT_SAMPLE       0x00000040u
#define CSF_GLB_PERFCNT_THRESHOLD    0x01000000u   // 环形缓冲里未取走的样本数到达阈值
#define CSF_GLB_PERFCNT_OVERFLOW     0x02000000u   // 环形缓冲已满，样本丢失
#define CSF_GLB_PERFCNT_EVTS         (CSF_GLB_PERFCNT_THRESHOLD | CSF_GLB_PERFCNT_OVERFLOW)
CSF_C_ASSERT((CSF_GLB_PERFCNT_EN | CSF_GLB_PERFCNT_SAMPLE) == ((1u << 5) | (1u << 6)));
CSF_C_ASSERT((CSF_GLB_PERFCNT_EVTS & CSF_GLB_EVT_MASK) == CSF_GLB_PERFCNT_EVTS);
// perfcnt_config：[7:0] 环形缓冲的样本数（2 的幂），[9:8] 计数器组（0 = 主组）
#define CSF_PRFCNT_CONFIG(count, set) (((CSF_U32)(count) & 0xFFu) | (((CSF_U32)(set) & 0x3u) << 8))
// perfcnt_size（全局控制区 0x18）：[15:0] 一个样本里硬件块的字节数、[31:16] 固件块的字节数，单位都是 256 字节
#define CSF_PRFCNT_SIZE_HW(v)        (((CSF_U32)(v) & 0xFFFFu) << 8)
#define CSF_PRFCNT_SIZE_FW(v)        (((CSF_U32)(v) >> 16) << 8)

// 全局控制区（只读，shared 段偏移 0）：panthor_fw.h struct panthor_fw_global_control_iface
typedef struct _CSF_GLB_CONTROL {
  CSF_U32  Version;         // 0x00
  CSF_U32  Features;        // 0x04
  CSF_U32  InputVa;         // 0x08
  CSF_U32  OutputVa;        // 0x0C
  CSF_U32  GroupNum;        // 0x10
  CSF_U32  GroupStride;     // 0x14
  CSF_U32  PerfcntSize;     // 0x18
  CSF_U32  InstrFeatures;   // 0x1C（version >= 1.1.0 才有效）
} CSF_GLB_CONTROL;

// 全局 input（主机写）：panthor_fw.h struct panthor_fw_global_input_iface
typedef struct _CSF_GLB_INPUT {
  CSF_U32  Req;                 // 0x00
  CSF_U32  AckIrqMask;          // 0x04
  CSF_U32  DoorbellReq;         // 0x08
  CSF_U32  Reserved1;           // 0x0C
  CSF_U32  ProgressTimer;       // 0x10
  CSF_U32  PoweroffTimer;       // 0x14
  CSF_U64  CoreEnMask;          // 0x18
  CSF_U32  Reserved2;           // 0x20
  CSF_U32  PerfcntAs;           // 0x24
  CSF_U64  PerfcntBase;         // 0x28
  CSF_U32  PerfcntExtract;      // 0x30
  CSF_U32  Reserved3[3];        // 0x34
  CSF_U32  PerfcntConfig;       // 0x40
  CSF_U32  PerfcntCsgSelect;    // 0x44
  CSF_U32  PerfcntFwEnable;     // 0x48
  CSF_U32  PerfcntCsgEnable;    // 0x4C
  CSF_U32  PerfcntCsfEnable;    // 0x50
  CSF_U32  PerfcntShaderEnable; // 0x54
  CSF_U32  PerfcntTilerEnable;  // 0x58
  CSF_U32  PerfcntMmuL2Enable;  // 0x5C
  CSF_U32  Reserved4[8];        // 0x60
  CSF_U32  IdleTimer;           // 0x80
} CSF_GLB_INPUT;

// 全局 output（固件写）：panthor_fw.h struct panthor_fw_global_output_iface
typedef struct _CSF_GLB_OUTPUT {
  CSF_U32  Ack;             // 0x00
  CSF_U32  Reserved1;       // 0x04
  CSF_U32  DoorbellAck;     // 0x08
  CSF_U32  Reserved2;       // 0x0C
  CSF_U32  HaltStatus;      // 0x10
  CSF_U32  PerfcntStatus;   // 0x14
  CSF_U32  PerfcntInsert;   // 0x18
} CSF_GLB_OUTPUT;

// CSG / CS 控制区与 input/output（只用来按 panthor 的 sizeof 检查 VA 是否落在共享段内）
typedef struct _CSF_CSG_CONTROL {
  CSF_U32  Features;          // 0x00
  CSF_U32  InputVa;           // 0x04
  CSF_U32  OutputVa;          // 0x08
  CSF_U32  SuspendSize;       // 0x0C
  CSF_U32  ProtmSuspendSize;  // 0x10
  CSF_U32  StreamNum;         // 0x14
  CSF_U32  StreamStride;      // 0x18
} CSF_CSG_CONTROL;

typedef struct _CSF_CSG_INPUT {
  CSF_U32  Req;               // 0x00
  CSF_U32  AckIrqMask;        // 0x04
  CSF_U32  DoorbellReq;       // 0x08
  CSF_U32  CsIrqAck;          // 0x0C
  CSF_U32  Reserved1[4];      // 0x10
  CSF_U64  AllowCompute;      // 0x20
  CSF_U64  AllowFragment;     // 0x28
  CSF_U32  AllowOther;        // 0x30
  CSF_U32  EndpointReq;       // 0x34
  CSF_U64  EndpointReq2;      // 0x38
  CSF_U64  SuspendBuf;        // 0x40
  CSF_U64  ProtmSuspendBuf;   // 0x48
  CSF_U32  Config;            // 0x50
  CSF_U32  IterTraceConfig;   // 0x54
} CSF_CSG_INPUT;

typedef struct _CSF_CSG_OUTPUT {
  CSF_U32  Ack;
  CSF_U32  Reserved1;
  CSF_U32  DoorbellAck;
  CSF_U32  CsIrqReq;
  CSF_U32  StatusEndpointCurrent;
  CSF_U32  StatusEndpointReq;
  CSF_U32  StatusState;
  CSF_U32  ResourceDep;
} CSF_CSG_OUTPUT;

typedef struct _CSF_CS_CONTROL {
  CSF_U32  Features;          // 0x00：[7:0]+1 = 工作寄存器数
  CSF_U32  InputVa;           // 0x04
  CSF_U32  OutputVa;          // 0x08
} CSF_CS_CONTROL;

typedef struct _CSF_CS_INPUT {
  CSF_U32  Req;               // 0x00
  CSF_U32  Config;            // 0x04
  CSF_U32  Reserved1;         // 0x08
  CSF_U32  AckIrqMask;        // 0x0C
  CSF_U64  RingbufBase;       // 0x10
  CSF_U32  RingbufSize;       // 0x18
  CSF_U32  Reserved2;         // 0x1C
  CSF_U64  HeapStart;         // 0x20
  CSF_U64  HeapEnd;           // 0x28
  CSF_U64  RingbufInput;      // 0x30
  CSF_U64  RingbufOutput;     // 0x38
  CSF_U32  InstrConfig;       // 0x40
  CSF_U32  InstrbufSize;      // 0x44
  CSF_U64  InstrbufBase;      // 0x48
  CSF_U64  InstrbufOffsetPtr; // 0x50
} CSF_CS_INPUT;

typedef struct _CSF_CS_OUTPUT {
  CSF_U32  Ack;                     // 0x00
  CSF_U32  Reserved1[15];           // 0x04
  CSF_U64  StatusCmdPtr;            // 0x40
  CSF_U32  StatusWait;              // 0x48
  CSF_U32  StatusReqResource;       // 0x4C
  CSF_U64  StatusWaitSyncPtr;       // 0x50
  CSF_U32  StatusWaitSyncValue;     // 0x58
  CSF_U32  StatusScoreboards;       // 0x5C
  CSF_U32  StatusBlockedReason;     // 0x60
  CSF_U32  StatusWaitSyncValueHi;   // 0x64
  CSF_U32  Reserved2[6];            // 0x68
  CSF_U32  Fault;                   // 0x80
  CSF_U32  Fatal;                   // 0x84
  CSF_U64  FaultInfo;               // 0x88
  CSF_U64  FatalInfo;               // 0x90
  CSF_U32  Reserved3[10];           // 0x98
  CSF_U32  HeapVtStart;             // 0xC0
  CSF_U32  HeapVtEnd;               // 0xC4
  CSF_U32  Reserved4;               // 0xC8
  CSF_U32  HeapFragEnd;             // 0xCC
  CSF_U64  HeapAddress;             // 0xD0
} CSF_CS_OUTPUT;

// 偏移表，编译期固定（驱动和主机自测都编这几行）
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_CONTROL, Version) == 0x00);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_CONTROL, Features) == 0x04);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_CONTROL, InputVa) == 0x08);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_CONTROL, OutputVa) == 0x0C);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_CONTROL, GroupNum) == 0x10);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_CONTROL, GroupStride) == 0x14);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_CONTROL, PerfcntSize) == 0x18);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_CONTROL, InstrFeatures) == 0x1C);
CSF_C_ASSERT(sizeof(CSF_GLB_CONTROL) == 0x20);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, Req) == 0x00);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, AckIrqMask) == 0x04);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, DoorbellReq) == 0x08);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, ProgressTimer) == 0x10);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, PoweroffTimer) == 0x14);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, CoreEnMask) == 0x18);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, PerfcntAs) == 0x24);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, PerfcntBase) == 0x28);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, PerfcntExtract) == 0x30);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, PerfcntConfig) == 0x40);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, PerfcntCsgSelect) == 0x44);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, PerfcntFwEnable) == 0x48);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, PerfcntMmuL2Enable) == 0x5C);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_INPUT, IdleTimer) == 0x80);
CSF_C_ASSERT(sizeof(CSF_GLB_INPUT) == 0x88);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_OUTPUT, Ack) == 0x00);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_OUTPUT, DoorbellAck) == 0x08);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_OUTPUT, HaltStatus) == 0x10);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_OUTPUT, PerfcntStatus) == 0x14);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_GLB_OUTPUT, PerfcntInsert) == 0x18);
CSF_C_ASSERT(sizeof(CSF_GLB_OUTPUT) == 0x1C);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_CSG_CONTROL, StreamNum) == 0x14);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_CSG_CONTROL, StreamStride) == 0x18);
CSF_C_ASSERT(sizeof(CSF_CSG_CONTROL) == 0x1C);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_CSG_INPUT, EndpointReq) == 0x34);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_CSG_INPUT, EndpointReq2) == 0x38);
CSF_C_ASSERT(sizeof(CSF_CSG_INPUT) == 0x58);
CSF_C_ASSERT(sizeof(CSF_CSG_OUTPUT) == 0x20);
CSF_C_ASSERT(sizeof(CSF_CS_CONTROL) == 0x0C);
CSF_C_ASSERT(sizeof(CSF_CS_INPUT) == 0x58);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_CS_OUTPUT, StatusCmdPtr) == 0x40);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_CS_OUTPUT, Fault) == 0x80);
CSF_C_ASSERT(sizeof(CSF_CS_OUTPUT) == 0xD8);

// 控制区校验结果（panthor_fw_init_ifaces / panthor_init_csg_iface / panthor_init_cs_iface 的规则）
typedef struct _CSF_GLB_SUMMARY {
  CSF_U32  Version;
  CSF_U32  Features;
  CSF_U32  InputVa;
  CSF_U32  OutputVa;
  CSF_U32  GroupNum;
  CSF_U32  GroupStride;
  CSF_U32  PerfcntSize;
  CSF_U32  InstrFeatures;   // version < 1.1.0 时为 0（panthor_get_instr_features）
  CSF_U32  InputOffset;     // input 区在共享段内的偏移
  CSF_U32  OutputOffset;
  CSF_U32  CsgFeatures;     // CSG0
  CSF_U32  SuspendSize;
  CSF_U32  ProtmSuspendSize;
  CSF_U32  StreamNum;
  CSF_U32  StreamStride;
  CSF_U32  CsFeatures;      // CSG0/CS0
  CSF_U32  BadGroup;        // 出错的 CSG 下标（CSF_NO_INDEX = 不是 CSG 的问题）
  CSF_U32  BadStream;       // 出错的 CS 下标
} CSF_GLB_SUMMARY;

// Shared = 共享段的 CPU 映射（4 字节对齐，只做 32 位对齐读），SharedSize = 段长，SharedVa = 0x04000000。
// 不检查 version（镜像里是 0；运行后由调用者核对 0x01050000）。返返回 CSF_OK 或 CSF_E_SHARED，*Error 给原因。
int CsfGlbCheck(const volatile CSF_U32 *Shared, CSF_U32 SharedSize, CSF_U32 SharedVa,
                CSF_GLB_SUMMARY *Sum, const char **Error);

// MCU VA → 共享段内偏移（iface_fw_to_cpu_addr 的规则）；不在段内返返回 CSF_NO_INDEX
CSF_U32 CsfSharedOffset(CSF_U32 SharedVa, CSF_U32 SharedSize, CSF_U32 McuVa, CSF_U32 ObjSize);

// req 的翻转/更新（panthor_fw.h panthor_fw_toggle_reqs / panthor_fw_update_reqs 的算式）
CSF_U32 CsfToggleReqs(CSF_U32 Req, CSF_U32 Ack, CSF_U32 Mask);
CSF_U32 CsfUpdateReqs(CSF_U32 Req, CSF_U32 Val, CSF_U32 Mask);

// panthor_fw.c panthor_fw_conv_timeout()：TimerHz = 0 时返返回 GLB_TIMER_VAL(~0) | GPU 计数器源
CSF_U32 CsfConvTimeout(CSF_U32 TimeoutUs, CSF_U64 TimerHz);

// ---- GPU 一侧的时基 -----------------------------------------------------------------------------------------------
// GPU 一侧的时基：系统计数器（CNTFRQ）的频率，单位 Hz。使用它的有三处：
//   * GPU_TIMESTAMP 计数器：每个计数是一个系统计数器周期；
//   * 固件的 poweroff_timer 与 idle_timer：时钟源是系统计数器（CsfConvTimeout 的 TimerHz，bit31 = 0）；
//   * 报给系统的 GpuFrequency 与报给用户态的时间戳频率：GPU 计数按它折算成时间。
// 上游 panthor 用 arch_timer_get_cntfrq() 取这个频率（panthor_fw.c 的 panthor_fw_conv_timeout、panthor_drv.c 的
// panthor_query_timestamp_info）。
// QPC（KeQueryPerformanceCounter）的频率不能代替它。当虚拟机监控程序运行时，QPC 的频率与系统计数器的频率不等。
// 开发板实测：QPC 为 10 MHz，GPU 时间戳计数器为 24 MHz。因此，按 QPC 频率折算时，GPU 时间戳的时长是实际值的 2.4 倍
// （开发板实测），固件定时器的实际时长约为设定值的 0.42 倍（按 CsfConvTimeout 的算式推算，未实测）。
// 取值次序：CNTFRQ_EL0 在 1 MHz～100 MHz 之间时用它；否则 QPC 频率在这个范围内时用 QPC 频率；否则按本板的 24 MHz。
// QPC 频率可以作第二选择，理由：没有虚拟机监控程序时它与 CNTFRQ 相同（开发板实测两者都是 24 MHz）。
// CPU 一侧的时间是 QPC 计数，调用者按 QPC 频率换算，不使用这个值。
#define CSF_TIMEBASE_MIN_HZ        1000000ull
#define CSF_TIMEBASE_MAX_HZ        100000000ull
#define CSF_TIMEBASE_DEFAULT_HZ    24000000ull

// 时基的来源
#define CSF_TIMEBASE_CNTFRQ_EL0    0u   // CNTFRQ_EL0 在 1 MHz～100 MHz 之间
#define CSF_TIMEBASE_QPC           1u   // CNTFRQ_EL0 不在这个范围内，QPC 频率在这个范围内
#define CSF_TIMEBASE_DEFAULT       2u   // 两者都不在这个范围内：本板的 24 MHz

// 选出 GPU 一侧的时基（Hz）。QpcHz 是 KeQueryPerformanceCounter 给出的频率；CntfrqEl0Hz 是 CNTFRQ_EL0 的读数，
// 读不到时传 0。*Source 写入来源（CSF_TIMEBASE_*），可以为 NULL。纯函数，不访问硬件。
static __inline CSF_U64
CsfTimebasePick (CSF_U64 QpcHz, CSF_U64 CntfrqEl0Hz, CSF_U32 *Source)
{
  CSF_U32 Src = CSF_TIMEBASE_DEFAULT;
  CSF_U64 Hz = CSF_TIMEBASE_DEFAULT_HZ;

  if (CntfrqEl0Hz >= CSF_TIMEBASE_MIN_HZ && CntfrqEl0Hz <= CSF_TIMEBASE_MAX_HZ) {
    Src = CSF_TIMEBASE_CNTFRQ_EL0;
    Hz = CntfrqEl0Hz;
  } else if (QpcHz >= CSF_TIMEBASE_MIN_HZ && QpcHz <= CSF_TIMEBASE_MAX_HZ) {
    Src = CSF_TIMEBASE_QPC;
    Hz = QpcHz;
  }
  if (Source != CSF_NULL) {
    *Source = Src;
  }
  return Hz;
}

// 时基来源的说明，日志用。
static __inline const char *
CsfTimebaseName (CSF_U32 Source)
{
  switch (Source) {
  case CSF_TIMEBASE_CNTFRQ_EL0: return "CNTFRQ_EL0 is in 1 MHz..100 MHz";
  case CSF_TIMEBASE_QPC:        return "CNTFRQ_EL0 is out of 1 MHz..100 MHz, the QPC frequency is in range and is used "
                                       "as the system counter frequency";
  case CSF_TIMEBASE_DEFAULT:    return "CNTFRQ_EL0 and the QPC frequency are out of 1 MHz..100 MHz, using the default of "
                                       "this board";
  default:                      return "?";
  }
}

// ---- CSG / CS 接口位与队列环接口（照 panthor_fw.h struct panthor_fw_cs_input_iface /
//      panthor_fw_cs_output_iface / panthor_fw_csg_input_iface / panthor_fw_csg_output_iface 里的宏，以及
//      struct panthor_fw_ringbuf_input_iface / panthor_fw_ringbuf_output_iface；Copyright 2023 Collabora ltd.，
//      GPL-2.0 or MIT 按 MIT 使用）。CS_EXCEPTION 类型值照 panthor_device.h enum drm_panthor_exception_type。 ----------
// CS_FEATURES（CS 控制区 features）
#define CSF_CS_FEATURES_WORK_REGS(x)     (((x) & 0xFFu) + 1u)
#define CSF_CS_FEATURES_SCOREBOARDS(x)   (((x) >> 8) & 0xFFu)
#define CSF_CS_FEATURES_COMPUTE          0x00010000u
#define CSF_CS_FEATURES_FRAGMENT         0x00020000u
#define CSF_CS_FEATURES_TILER            0x00040000u
// CS req / ack
#define CSF_CS_STATE_MASK                0x00000007u   // GENMASK(2, 0)
#define CSF_CS_STATE_STOP                0u
#define CSF_CS_STATE_START               1u
#define CSF_CS_EXTRACT_EVENT             0x00000010u
#define CSF_CS_IDLE_SYNC_WAIT            0x00000100u
#define CSF_CS_IDLE_PROTM_PENDING        0x00000200u
#define CSF_CS_IDLE_EMPTY                0x00000400u
#define CSF_CS_IDLE_RESOURCE_REQ         0x00000800u
#define CSF_CS_TILER_OOM                 0x04000000u
#define CSF_CS_PROTM_PENDING             0x08000000u
#define CSF_CS_FATAL                     0x40000000u
#define CSF_CS_FAULT                     0x80000000u
#define CSF_CS_REQ_MASK                  (CSF_CS_STATE_MASK | CSF_CS_EXTRACT_EVENT | CSF_CS_IDLE_SYNC_WAIT | \
                                          CSF_CS_IDLE_PROTM_PENDING | CSF_CS_IDLE_EMPTY | CSF_CS_IDLE_RESOURCE_REQ)
#define CSF_CS_EVT_MASK                  (CSF_CS_TILER_OOM | CSF_CS_PROTM_PENDING | CSF_CS_FATAL | CSF_CS_FAULT)
// CS config
#define CSF_CS_CONFIG_PRIORITY(x)        ((CSF_U32)(x) & 0xFu)
#define CSF_CS_CONFIG_DOORBELL(x)        (((CSF_U32)(x) << 8) & 0xFF00u)
// CS output status_wait / status_blocked_reason
#define CSF_CS_STATUS_WAIT_SB_MASK       0x0000FFFFu
#define CSF_CS_STATUS_WAIT_SYNC_COND_MASK 0x0F000000u
#define CSF_CS_STATUS_WAIT_SYNC_COND_GT  0x01000000u
#define CSF_CS_STATUS_WAIT_PROGRESS      0x10000000u
#define CSF_CS_STATUS_WAIT_PROTM         0x20000000u
#define CSF_CS_STATUS_WAIT_SYNC_64B      0x40000000u
#define CSF_CS_STATUS_WAIT_SYNC          0x80000000u
#define CSF_CS_BLOCKED_UNBLOCKED         0u
#define CSF_CS_BLOCKED_SB_WAIT           1u
#define CSF_CS_BLOCKED_PROGRESS_WAIT     2u
#define CSF_CS_BLOCKED_SYNC_WAIT         3u
#define CSF_CS_BLOCKED_DEFERRED          4u
#define CSF_CS_BLOCKED_RESOURCE          5u
#define CSF_CS_BLOCKED_FLUSH             6u
#define CSF_CS_BLOCKED_REASON_MASK       0xFu
// CS output fault / fatal
#define CSF_CS_EXCEPTION_TYPE(x)         ((x) & 0xFFu)
#define CSF_CS_EXCEPTION_DATA(x)         (((x) >> 8) & 0xFFFFFFu)
#define CSF_EXCEPTION_CS_CONFIG_FAULT    0x40u          // DRM_PANTHOR_EXCEPTION_CS_CONFIG_FAULT
#define CSF_EXCEPTION_CS_UNRECOVERABLE   0x41u          // DRM_PANTHOR_EXCEPTION_CS_UNRECOVERABLE：整机复位
// CSG req / ack
#define CSF_CSG_STATE_MASK               0x00000007u   // GENMASK(2, 0)
#define CSF_CSG_STATE_TERMINATE          0u
#define CSF_CSG_STATE_START              1u
#define CSF_CSG_STATE_SUSPEND            2u
#define CSF_CSG_STATE_RESUME             3u
#define CSF_CSG_ENDPOINT_CONFIG          0x00000010u
#define CSF_CSG_STATUS_UPDATE            0x00000020u
#define CSF_CSG_SYNC_UPDATE              0x10000000u
#define CSF_CSG_IDLE                     0x20000000u
#define CSF_CSG_DOORBELL                 0x40000000u
#define CSF_CSG_PROGRESS_TIMER_EVENT     0x80000000u
#define CSF_CSG_REQ_MASK                 (CSF_CSG_STATE_MASK | CSF_CSG_ENDPOINT_CONFIG | CSF_CSG_STATUS_UPDATE)
#define CSF_CSG_EVT_MASK                 (CSF_CSG_SYNC_UPDATE | CSF_CSG_IDLE | CSF_CSG_PROGRESS_TIMER_EVENT)
// CSG endpoint_req（接口 < 4.0 用 32 位 endpoint_req，≥ 4.0 用 64 位 endpoint_req2：panthor_fw_has_64bit_ep_req）
#define CSF_CSG_EP_REQ_COMPUTE(x)        ((CSF_U64)(x) & 0xFFu)
#define CSF_CSG_EP_REQ_FRAGMENT(x)       (((CSF_U64)(x) << 8) & 0xFF00u)
#define CSF_CSG_EP_REQ_TILER(x)          (((CSF_U64)(x) << 16) & 0xF0000u)
#define CSF_CSG_EP_REQ_EXCL_COMPUTE      0x00100000u
#define CSF_CSG_EP_REQ_EXCL_FRAGMENT     0x00200000u
#define CSF_CSG_EP_REQ_PRIORITY_MASK     0xF0000000u
#define CSF_CSG_EP_REQ_PRIORITY(x)       (((CSF_U64)(x) << 28) & CSF_CSG_EP_REQ_PRIORITY_MASK)
#define CSF_IFACE_VERSION_64BIT_EP_REQ   CSF_IFACE_VERSION(4, 0, 0)
// CSG output status_state
#define CSF_CSG_STATUS_STATE_IS_IDLE     0x00000001u

CSF_C_ASSERT(CSF_CS_REQ_MASK == 0x00000F17u);
CSF_C_ASSERT(CSF_CS_EVT_MASK == 0xCC000000u);
CSF_C_ASSERT(CSF_CSG_REQ_MASK == 0x00000037u);
CSF_C_ASSERT(CSF_CSG_EVT_MASK == 0xB0000000u);

// 队列环的 input/output 接口（每队列一个 8 KiB MCU 内核 BO：input 在 +0，output 在 +4 KiB，panthor_fw.c:490）
typedef struct _CSF_RINGBUF_INPUT {
  CSF_U64  Insert;          // 0x00：主机写，单调字节偏移
  CSF_U64  Extract;         // 0x08：主机写（START 与每次推入前抄 output.extract）
} CSF_RINGBUF_INPUT;

typedef struct _CSF_RINGBUF_OUTPUT {
  CSF_U64  Extract;         // 0x00：固件写，单调字节偏移
  CSF_U32  Active;          // 0x08
} CSF_RINGBUF_OUTPUT;

#define CSF_RINGBUF_OUTPUT_OFFSET        0x1000u
#define CSF_QUEUE_IFACE_SIZE             0x2000u        // SZ_8K
CSF_C_ASSERT(sizeof(CSF_RINGBUF_INPUT) == 0x10);
CSF_C_ASSERT(CSF_OFFSETOF(CSF_RINGBUF_OUTPUT, Active) == 0x08);

// ---- 主机侧镜像副本能否用来重装固件（D0 的装载入口用；无参考，按本驱动的镜像寿命规则写） --------------------------
// 副本在 StartDevice 读文件时取得，只在设备释放时释放；装载借用它，失败也不释放。所以一次装载失败之后，副本仍在、
// 段已收回（Loaded = 0），下一次 D0 仍然可以重装。
#define CSF_FW_RELOAD_OK          0u   // 有副本、段已收回：可以重装
#define CSF_FW_RELOAD_NO_IMAGE    1u   // 没有副本（StartDevice 没读到文件，或设备已释放）
#define CSF_FW_RELOAD_EMPTY       2u   // 副本长度为 0
#define CSF_FW_RELOAD_LOADED      3u   // 段仍装着：要先经拆除收回 GPU 侧

static __inline CSF_U32
CsfFwReloadCheck (CSF_U32 HaveImage, CSF_U32 ImageSize, CSF_U32 Loaded)
{
  if (HaveImage == 0u) {
    return CSF_FW_RELOAD_NO_IMAGE;
  }
  if (ImageSize == 0u) {
    return CSF_FW_RELOAD_EMPTY;
  }
  if (Loaded != 0u) {
    return CSF_FW_RELOAD_LOADED;
  }
  return CSF_FW_RELOAD_OK;
}

static __inline const char *
CsfFwReloadCheckName (CSF_U32 Why)
{
  switch (Why) {
  case CSF_FW_RELOAD_OK:       return "ok";
  case CSF_FW_RELOAD_NO_IMAGE: return "no image copy";
  case CSF_FW_RELOAD_EMPTY:    return "image copy is empty";
  case CSF_FW_RELOAD_LOADED:   return "sections still loaded";
  default:                     return "?";
  }
}
