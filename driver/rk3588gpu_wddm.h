// rk3588gpu_wddm.h：第 2 段 WDDM 共享契约头。内容是 rk3588gpu.sys 与用户态（W1/kmtprobe/gpudiag）
//   共用的 Escape 信封、Escape 码表（含每个码的 Level/权限/入出参大小）、诊断段参数结构、0xE01 计数块、QAI/分配/上下文/
//   提交私有数据结构、版本常量。
// 文档：KMD-UAPI-RESC、KMD-DIAG-DESC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本文件的内容：
//   本头是伞头，显示段与视频段分在两个子头里，节号沿用本头，各方仍只包含本头（子头只经本头包含，直接包含时 #error）：
//     本头：前导与 §1～§15、§17～§20、§22；
//     rk3588gpu_wddm_disp.h（显示段）：§16、§16b、§16c、§16f、§16g、§16h、§16i；
//     rk3588gpu_wddm_video.h（视频段）：§16d、§16e（含 §16e.1～§16e.3）、§16j、§21（含 §21.1～§21.3）。
//   下面各节的说明行照旧。
//   §1 Escape 信封 rkgpu_esc_hdr、版本/magic 常量、入出参规则；
//   §2 Escape 码表 RKGPU_ESC_LIST / RKGPU_ESC_ATTR_LIST（电源与固件生命周期的 8 个码仅保留号段，标 EOPNOTSUPP；
//      已取消的 25 个隧道码不列入）；
//   §3 0xE00 回环参数；
//   §4 诊断段 0x800～0x817 存活码的入参/出参结构（字段名、顺序、宽度与 rk3588gpu_ioctl.h 的原结构相同，类型为定宽整数）；
//   §5 渲染段 0xC00 存活码：结构即 rk3588gpu_uapi.h 原结构（码表里写数值大小；要发这些码的用户 TU 自行 include 它），
//      以及这些码在 WDDM 下按 hDevice/hContext 定位对象的用法；
//   §6 0xE01 诊断计数块 rkgpu_diag_counters（与 GPU_DEVICE.Diag 布局逐项对应）+ DDI 下标表 + §6.1 信封 ABI 的受理规则
//      + §6.2 分配计数记到哪个进程；
//   §7 RKG_QAI_PRIV_HDR（= rkgpu_wddm_ident）、§8 RKG_ALLOC_PRIV、§9 RKG_CTX_PRIV、§10 RKG_SUB_PRIV、
//   §11 RKG_PROT_*。
//   §10 RKG_SUB_PRIV 的 Flags 含 RKG_SUB_F_PRESENT_BLT（内核写的呈现记录）；§10.1 RKG_PRESENT_BLT_PARAMS
//   （内核写给用户态复制程序的参数块）。
//   §2 码表的 0xE02 PT_WALK 与 §12 其参数结构；
//   §13 RKG_ALLOC_PRIV2（分配私有数据 Version 2，含请求尺寸；§8 无尺寸字段）。
//   §6 rkgpu_diag_counters 尾部的 paging_ext / alloc 两块（分页扩展计数与分配对象计数，ABI 3 起有）；
//   §7 RKG_QAI_PRIV_PAYLOAD_OFFSET。
//   §15 RKG_SURF_PRIV（共享 / 主表面资源的资源级私有数据：表面描述，用于 OpenResource 还原；dxgkrnl 仅透传）。
//   §16 Escape 0xE03 DISP_STATE 的输出布局（诊断与虚拟显示器共用）。
//   §16g Escape 0xE0E DISP_PORTS 的输出布局：每个显示口的就绪结论与硬件翻转队列的合计（公开级、只读）。
//   §16j Escape 0xE11 VIDEO_UNITS 的输出布局：每个视频单元的上电结论与电源状态（公开级、只读；按需上电，不读寄存器）。
//   §16h Escape 0xE0F DISP_FLIP_REJECT 的入参与出参：运行中设定拒绝注入开关 FlipRejectOnce（管理级，只写内存标志）。
//   §16i Escape 0xE10 DISP_WB 的入参与出参：VOP2 写回通道的校准、取帧、读出与释放（管理级 + Level 2）。
//   §16c Escape 0xE05 DISP_HDCP 的入参 rkgpu_esc_hdcp_in 与出参 rkgpu_disp_hdcp（按需读取显示器的 HDCP 端口，只读）。
//   §19 Mali 硬件性能计数器：Escape 0x815 HWC_SAMPLE 的入参、出参与样本布局的判定函数。
//   共享后备存储：§4 的 Escape 0x816 BSTOR_PEEK 入参 rkgpu_esc_bstor_in 与出参 rkgpu_esc_bstor_out（按 Label 读写
//   一块共享分配的后备存储 16 字节）。
//   CPU 事件：§4 的 Escape 0x817 CPUEV_FIRE 入参 rkgpu_esc_cpuev_fire_in 与出参 rkgpu_esc_cpuev_fire_out（对调用者的
//   设备置位一次调试用的 CPU 事件，KMD-UAPI-CPUEV 的测试入口）。
//   §2 码表的 0xE06 GPU_CLOCK 与 §20 其入出参（运行中切换 GPU 频率）。
//   视频平台诊断（VID-PLAT-DIAG）：§2 码表的 0xE07 VIDEO_PROBE 与 §16d 其入参 rkgpu_esc_video_probe_in、
//   出参 rkgpu_esc_video_probe_out（按需为 vdec0 上电、读快照、下电；流程、失败阶段与日志行见
//   docs/video/platform/diagnostics/reference.md）。
//   §2 码表的 0xE08 VIDEO_STATE，§16e 是它的出参 rkgpu_video_state：只读节点数、开关生效值、vdec0 能否接作业、
//   vdec0 的作业计数与 AV1（引擎 1）的作业计数。公开级、不读写视频寄存器。版本 2 在末尾增加 AV1 段，已有字段偏移不变。
//   版本 4～10 依次在末尾追加在途作业段、VDPU121 与 rkjpegd 段、两个第二引擎与两个节点段、运行时电源段、
//   VEPU121 四个核段、RGA3 两核与节点段、IEP2 段（当前版本 10，共 1400 字节）；各版已有字段偏移不变，
//   段口径见 §16e。
//   §21 视频上下文私有数据 RKG_VID_CTX_PRIV（16 B）与视频提交私有数据 RKG_VID_SUB_PRIV（3088 B，
//   384 条寄存器写表）、编码节点的写表 RKG_VID_SUB_PRIV_VEPU580（16400 B，2048 条）与编码节点的提交私有数据
//   RKG_VID_SUB_ENC_PRIV（写表之后接 8 字节的用户序号，16408 B）及其编译期断言（格式见
//   docs/video/engine/submit-format/reference.md）。
//   §2 码表尾行 0xE0A VIDEO_ENC_RESULT、0xE0B VIDEO_DEC_RESULT、0xE0C VIDEO_IEP_RESULT 与 §21.1～§21.3 各自的入参、出参：
//   按提交时的用户序号取编码、解码或 IEP2 上下文的一项结果（公开级、必须传入 hContext），另含共用的结果环写入、查找与定位链纯函数。
//   伞头的内联函数有信封 ABI 受理、分配计数归属与初始优先级、QAI 版本与缓存属性判定、性能计数器样本布局与 GPU 时钟出参回填几类；
//   视频子头另有编码换算、版本选择、结果环三类纯函数（视频状态的饱和与填充、出参版本选择，结果环的写入、查找与定位）；
//   其余是常量、结构、X 宏、编译期断言。
//
// 编译约束（同 rk3588gpu_uapi.h）：内核 MSVC /kernel 与用户态 clang-cl/MSVC 都能编译；不依赖 windows.h/ntddk.h，
// 仅用 <stddef.h>（用户态另加 <stdint.h>；内核态 km/crt 无 stdint.h，用内建类型 typedef）。不引用 DXGKDDI_INTERFACE_VERSION
// 等版本宏（用户 TU 与内核 TU 各取各值）。
// 布局约束：仅追加，不改已有布局；任何已有结构改动把 RKGPU_WDDM_ABI_VERSION 加 1。
// 上一版（4）的信封仍全部受理（用户态驱动不随驱动包重新编译，仅发 4），版本号仅决定 0xE01 返回哪一版计数块。
#pragma once
// 给两个子头核对"经本头包含"：本头用 #pragma once，没有守卫宏可查。
#define RKGPU_WDDM_H_INSIDE 1

#include <stddef.h>

// ---- 定宽整数：与 rk3588gpu_uapi.h 同款（用户态 <stdint.h>；内核态 km/crt 里没有，用编译器内建类型） ----------------------
#if defined(_KERNEL_MODE)
#  if !defined(_STDINT) && !defined(RKGPU_HAVE_STDINT_TYPES)
#    define RKGPU_HAVE_STDINT_TYPES 1
typedef signed char        int8_t;
typedef unsigned char      uint8_t;
typedef short              int16_t;
typedef unsigned short     uint16_t;
typedef int                int32_t;
typedef unsigned int       uint32_t;
typedef __int64            int64_t;
typedef unsigned __int64   uint64_t;
#  endif
#else
#  include <stdint.h>
#endif

// 本头自足：不 include 第 1 段契约头 rk3588gpu_uapi.h。渲染段 0xC00 存活码的参数结构、RKGPU_ST_* 结果码、RKGPU_ENGINE_*
// 状态值仍在那里（该头不改，Escape 原样沿用）。要发 0xC00 段码的用户 TU 自行 include 它；码表里这些码的
// 大小写成数值，escape.c 用 C_ASSERT 逐个核对 == sizeof(对应结构)。不 include 的原因：uapi.h 的 offsetof 断言在
// clang C++ + UCRT 下不是常量表达式，include 后本头的 C++ 用户无法编译。

#if defined(__cplusplus)
extern "C" {
#endif

// ---- 编译期断言：与 rk3588gpu_uapi.h 同款 ----------------------------------------------------------------------------
#if defined(__cplusplus) && __cplusplus >= 201103L
#  define RKGPU_W_STATIC_ASSERT(e, msg)  static_assert((e), msg)
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
#  define RKGPU_W_STATIC_ASSERT(e, msg)  _Static_assert((e), msg)
#else
#  define RKGPU_W_SA_JOIN2(a, b)         a##b
#  define RKGPU_W_SA_JOIN(a, b)          RKGPU_W_SA_JOIN2(a, b)
#  define RKGPU_W_STATIC_ASSERT(e, msg)  typedef char RKGPU_W_SA_JOIN(rkgpu_w_static_assert_, __LINE__)[(e) ? 1 : -1]
#endif
// offsetof：clang/gcc 用内建（UCRT 的 C++ offsetof 是 reinterpret_cast，进不了 clang 的常量表达式）
#if defined(__clang__) || defined(__GNUC__)
#  define RKGPU_W_OFFSETOF(t, m)         __builtin_offsetof(t, m)
#else
#  define RKGPU_W_OFFSETOF(t, m)         offsetof(t, m)
#endif

// =====================================================================================================================
// 1. 版本常量与 Escape 信封
// =====================================================================================================================

#define RKGPU_WDDM_ABI_VERSION_4    4u              // 上一版信封 abi：所有码都受理，0xE01 只返回 1048 B 旧短块
#define RKGPU_WDDM_ABI_VERSION      5u              // 当前信封 abi；入口另认上一版 4（见信封 ABI 受理规则）
#define RKGPU_DIAG_COUNTERS_SIZE_ABI4 1048u         // ABI 4 的 0xE01 计数块字节数（新版只在其后追加）
                                                    // ABI 3：0xE01 计数块尾部含 paging_ext/alloc（920 → 1048 B）；
                                                    // ABI 4：paging_ext 的 reserved[0] 命名为 resv_relink_l2，偏移/大小不变；
                                                    // ABI 5：尾部含 process_alloc（1048 → 1064 B；ABI 4 仍返回旧大小）
#define RKGPU_ESC_MAGIC             0x32474B52u     // 'R','K','G','2'（小端）；与第 1 段 'RKG1' 区分，拿错通道立刻识别
#define RKGPU_ESC_ARGS_OFFSET       32u             // 顶层参数结构在缓冲里的偏移 = sizeof(struct rkgpu_esc_hdr)
#define RKGPU_ESC_MAX_SIZE          (1u << 20)      // 自限 1 MiB（OS 侧的上限没有查到文档）

// 发送：D3DKMTEscape(Type = D3DKMT_ESCAPE_DRIVERPRIVATE, pPrivateDriverData = 缓冲,
//   PrivateDriverDataSize = total_size, Flags.HardwareAccess = 该码有 RKGPU_ESCF_LEVEL2 时置 1,
//   hDevice = 该码有 RKGPU_ESCF_DEVICE/ADMIN 时必须给（D3DKMTCreateDevice 得到）)。
//
// 缓冲 = [0,32) 本头 + [32, total_size) 参数区。两种参数风格（码表 RKGPU_ESCF_INPLACE 区分）：
//   * 第 1 段风格（INPLACE，0xC00 段与 0xE00）：参数结构入出同一块，args_size == sizeof(结构)；嵌套数组/输出数据区放在
//     [32+args_size, total_size)，结构里的"指针"字段填相对缓冲起点的字节偏移（规则同 rk3588gpu_uapi.h 文件头：
//     偏移 >= 32+args_size、8 对齐、不溢出、字符串 4096 内 NUL）。
//   * 第 0 段风格（非 INPLACE，0x800 段与 0xE01）：等同第 0 段 METHOD_BUFFERED——入参结构放在偏移 32，
//     args_size 必须 == 该码入参大小（无入参的码 = 0）；出参从偏移 32 写起（覆盖入参，内核先拷走入参），
//     出参容量 = total_size − 32，必须 >= 该码的最小出参大小（码表 out_min；变长出参另按内容核对）。
// 校验与结果：
//   * 信封坏（长度 < 32 / > 1 MiB / 非 8 倍数 / total_size != PrivateDriverDataSize / magic 错 / 入 status != 0 /
//     args_size 或出参容量与码表不符）→ DDI 返回 STATUS_INVALID_PARAMETER；abi 不是 5 也不是 4（上一版）→
//     STATUS_REVISION_MISMATCH（ABI 4 的请求全部受理，只有 0xE01 按 1048 字节旧版面回答，见信封 ABI 受理规则）；码表里没有的码
//     → STATUS_INVALID_DEVICE_REQUEST。这三种情况缓冲不保证回写。
//   * 信封合法 → DDI 返回 STATUS_SUCCESS，结果在 status（NTSTATUS 数值，RKGPU_ST_*，与第 1 段信封同义）：
//       码表标 EOPNOTSUPP 的码 → RKGPU_ST_EOPNOTSUPP（不看参数、不查权限）；
//       需要 hDevice 而没给 / 管理级码而创建该设备的进程不是 elevated 管理员 → RKGPU_ST_EACCES；
//       Level 2 码而 Flags.HardwareAccess 未置 → RKGPU_ST_EINVAL；
//       其余 = 处理函数的结果。第 0 段"操作类"码（IRQ_TEST/PING/ACPI_EVAL）执行了就 status = 0，操作本身的成败在
//       出参开头的 rkgpu_esc_result（同第 0 段 RK3588GPU_RESULT）。
//   * 出：第 0 段风格码 status 成功时 args_size = 实际写出的出参字节数（第 0 段 IOCTL 的 Information 等价物，
//     GET_LOG 靠它知道文本长度），status 失败时 args_size = 0；INPLACE 码 args_size 不变；分发前被拒（EOPNOTSUPP/
//     权限/Level）时 args_size 不变。user_tag 内核从不改。
#pragma pack(push, 8)
typedef struct rkgpu_esc_hdr {
  uint32_t          magic;          // RKGPU_ESC_MAGIC
  uint32_t          abi;            // RKGPU_WDDM_ABI_VERSION
  uint32_t          total_size;     // 整个缓冲字节数，必须 == PrivateDriverDataSize，8 的倍数，<= RKGPU_ESC_MAX_SIZE
  uint32_t          args_size;      // 入：顶层参数结构字节数（按码表核对）；出：见上"出"
  int32_t           status;         // 出：结果（NTSTATUS 数值）；入：必须 0
  uint32_t          code;           // Escape 码（RKGPU_ESC_*；多数码沿用第 0/1 段功能号，新增码例外——例如 0xC41
                                    // PRESENT_BLT_REG 只在这个号段里有意义，见 rk3588gpu_uapi.h 第 7 节的 0xC41 说明）
  uint64_t          user_tag;       // W1/工具私用，内核原样回写
} rkgpu_esc_hdr;
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_hdr) == 32, "rkgpu_esc_hdr must be 32 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_hdr, status) == 16, "rkgpu_esc_hdr.status at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_hdr, code) == 20, "rkgpu_esc_hdr.code at 20");

// =====================================================================================================================
// 2. Escape 码表
//    RKGPU_ESC_LIST(X)：X(名字, 码)，两参形式（用于枚举与按码打包）。
//    RKGPU_ESC_ATTR_LIST(X)：X(名字, 码, 属性 RKGPU_ESCF_*, 入参字节数, 最小出参字节数)——内核分发表（escape.c）与
//    工具打包表（kmtprobe/gpudiag）同源。两者由同一张 RKGPU_ESC_TABLE 投影出来，不会不一致。
//    入/出大小：INPLACE 码两者都 = sizeof(参数结构)；EOPNOTSUPP 码两者为 0（不核对）；
//    LOOPBACK 入参 = 4（rkgpu_esc_loopback.size，后跟变长载荷）。
// =====================================================================================================================

#define RKGPU_ESCF_LEVEL2      0x01u   // Level 2：调用必须置 D3DKMT_ESCAPE.Flags.HardwareAccess（否则 RKGPU_ST_EINVAL）
#define RKGPU_ESCF_ADMIN       0x02u   // 管理级：必须带 hDevice，该设备由 elevated 管理员进程创建（CreateDevice 时缓存），
                                        // 且调用线程的有效令牌是 elevated 管理员（Escape 现场复核；见 escape_calc.h 的 RkgEscAdmit）
#define RKGPU_ESCF_DEVICE      0x04u   // 渲染级：必须带 hDevice（任何打开了设备的进程）
#define RKGPU_ESCF_EOPNOTSUPP  0x08u   // 保留号段：恒返回 RKGPU_ST_EOPNOTSUPP（电源/固件生命周期仅由 StartDevice/SetPowerState 管理）
#define RKGPU_ESCF_INPLACE     0x10u   // 第 1 段风格（参数结构入出同一块）；不带此位 = 第 0 段风格（入参/出参分开）
// 来宾可发：虚拟机进程（hDevice 或 hKmdProcessHandle 所属进程带虚拟机进程标志，或 Flags.VirtualMachineData 置位）只能发
// 带这一位的码，其余在分发层拒绝（escape.c 的 RkgEscVmAllowed）。这一位给用户态驱动实际会发的码：mesa 的 kmod、D3D 用户态
// 驱动与 Vulkan、D3D12 驱动引用的码是 0xC00、0xC04、0xC0A、0xC0B、0xC0C、0xC41、0xE08 七个（按 RKGPU_ESC_*、
// RKGPU_FN_* 统计，不含测试文件），另加编码库取结果用的 0xE0A。新增码时由定义者判断用户态驱动会不会在虚拟机里发它；
// 漏置这一位来宾就用不了这个码。
#define RKGPU_ESCF_GUEST       0x20u
// 公开级 = 不带 ADMIN/DEVICE（0xE00 回环、0xE03 DISP_STATE、0xE08 VIDEO_STATE、0xE0A VIDEO_ENC_RESULT、0xE0B
// VIDEO_DEC_RESULT、0xE0C VIDEO_IEP_RESULT；后三个另由处理函数要求 hContext）。

// 诊断段的公共属性（0x800 段全部管理级；Level 除注明外为 2）
#define RKGPU_ESCF_DIAG0       (RKGPU_ESCF_ADMIN)                       // 管理级 + Level 0
#define RKGPU_ESCF_DIAG2       (RKGPU_ESCF_ADMIN | RKGPU_ESCF_LEVEL2)   // 管理级 + Level 2
#define RKGPU_ESCF_DIAGX       (RKGPU_ESCF_DIAG2 | RKGPU_ESCF_EOPNOTSUPP)
#define RKGPU_ESCF_RENDER      (RKGPU_ESCF_DEVICE | RKGPU_ESCF_INPLACE)  // 渲染级 + Level 0 + 第 1 段风格
#define RKGPU_ESCF_RENDER_G    (RKGPU_ESCF_RENDER | RKGPU_ESCF_GUEST)    // 同上 + 来宾可发

// 主表：P(X, 名字, 码, 属性, 入参字节数, 最小出参字节数)。sizeof 里的结构在 §3～§6 与两个子头的各节定义；宏在使用处展开，使用处只包含本头。
#define RKGPU_ESC_TABLE(P, X)                                                                                              \
  /* ---- 诊断段 0x800～0x817（第 0 段风格 24 个；其中 8 个只保留号段，恒返回 EOPNOTSUPP）---- */                                    \
  P(X, GET_STATE,                  0x800, RKGPU_ESCF_DIAG0, 0,                                  sizeof(rkgpu_esc_state))         \
  P(X, GET_LOG,                    0x801, RKGPU_ESCF_DIAG0, sizeof(rkgpu_esc_log_in),           sizeof(rkgpu_esc_log_out) + 1)   \
  P(X, READ_REG,                   0x802, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_reg_read_in),      4)                               \
  P(X, WRITE_REG,                  0x803, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_reg_write_in),     sizeof(rkgpu_esc_reg_write_out)) \
  P(X, POWER_ON,                   0x804, RKGPU_ESCF_DIAGX, 0,                                  0)                               \
  P(X, POWER_OFF,                  0x805, RKGPU_ESCF_DIAGX, 0,                                  0)                               \
  P(X, RESET,                      0x806, RKGPU_ESCF_DIAGX, 0,                                  0)                               \
  P(X, L2_POWER,                   0x807, RKGPU_ESCF_DIAGX, 0,                                  0)                               \
  P(X, IRQ_TEST,                   0x808, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_irq_test_in),      sizeof(rkgpu_esc_irq_test_out))  \
  P(X, FW_LOAD,                    0x809, RKGPU_ESCF_DIAGX, 0,                                  0)                               \
  P(X, FW_START,                   0x80A, RKGPU_ESCF_DIAGX, 0,                                  0)                               \
  P(X, FW_STOP,                    0x80B, RKGPU_ESCF_DIAGX, 0,                                  0)                               \
  P(X, FW_UNLOAD,                  0x80C, RKGPU_ESCF_DIAGX, 0,                                  0)                               \
  P(X, PING,                       0x80D, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_ping_in),          sizeof(rkgpu_esc_ping_out))      \
  P(X, AS_DUMP,                    0x80E, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_as_dump_in),       sizeof(rkgpu_esc_as_dump_out))   \
  P(X, MCU_READ,                   0x80F, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_mcu_read_in),      4)                               \
  P(X, ACPI_EVAL,                  0x810, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_acpi_eval_in),     sizeof(rkgpu_esc_acpi_eval_out)) \
  P(X, READ_PHYS,                  0x811, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_phys_read_in),     4)                               \
  P(X, WRITE_PHYS,                 0x812, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_phys_write_in),    sizeof(rkgpu_esc_reg_write_out)) \
  /* 0x813：电源循环测试入口；0x814：模拟固件接管显示 */                                       \
  P(X, POWER_CYCLE,                0x813, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_power_cycle_in),   sizeof(rkgpu_esc_power_cycle_out)) \
  P(X, DISP_RESUME,                0x814, RKGPU_ESCF_DIAG2, 0,                                  sizeof(rkgpu_esc_disp_resume_out)) \
  /* 0x815：Mali 硬件性能计数器取一次样本（入出参见 §19；只在 Parameters\HwCounters 为 1 时取到样本） */                     \
  P(X, HWC_SAMPLE,                 0x815, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_hwc_in),           sizeof(rkgpu_esc_hwc_out))       \
  /* 0x816：按 Label 读写一块共享分配的后备存储 16 字节（入出参见 §4；KMD-MEM-BSTOR 的测试入口） */                            \
  P(X, BSTOR_PEEK,                 0x816, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_bstor_in),         sizeof(rkgpu_esc_bstor_out))     \
  /* 0x817：对调用者的设备置位一次调试用的 CPU 事件（入出参见 §4；KMD-UAPI-CPUEV 的测试入口） */                                \
  P(X, CPUEV_FIRE,                 0x817, RKGPU_ESCF_DIAG2, sizeof(rkgpu_esc_cpuev_fire_in),     sizeof(rkgpu_esc_cpuev_fire_out)) \
  /* ---- 渲染段 0xC00～0xCFF 存活码（共 10 个，含 0xC41、0xC42；不提供隧道码；Level 0 渲染级除注明外）---- */  \
  P(X, PANTHOR_DEV_QUERY,          0xC00, RKGPU_ESCF_RENDER_G, 16 /* rkgpu_panthor_dev_query */,  16)          \
  P(X, VM_GET_STATE,               0xC04, RKGPU_ESCF_RENDER_G, 8 /* rkgpu_panthor_vm_get_state */, 8)     \
  P(X, GROUP_GET_STATE,            0xC0A, RKGPU_ESCF_RENDER_G, 16 /* rkgpu_panthor_group_get_state */, 16)  \
  P(X, PANTHOR_TILER_HEAP_CREATE,  0xC0B, RKGPU_ESCF_RENDER_G, 40 /* rkgpu_panthor_tiler_heap_create */, 40)  \
  P(X, PANTHOR_TILER_HEAP_DESTROY, 0xC0C, RKGPU_ESCF_RENDER_G, 8 /* rkgpu_panthor_tiler_heap_destroy */, 8) \
  P(X, VERSION,                    0xC40, RKGPU_ESCF_RENDER, 152 /* rkgpu_version */,             152)                    \
  P(X, PRESENT_BLT_REG,            0xC41, RKGPU_ESCF_RENDER_G, 48 /* RKG_PRESENT_BLT_REG，在 rk3588gpu_uapi.h */, 48)  \
  P(X, PRESENT_DURATION_QUERY,     0xC42, RKGPU_ESCF_RENDER, 24 /* RKG_PRESENT_DURATION_QUERY，在 rk3588gpu_uapi.h */, 24)  \
  P(X, DEVICE_INFO,                0xC80, RKGPU_ESCF_RENDER, 176 /* rkgpu_device_info */,         176)                \
  P(X, ENGINE_CTL,                 0xCC0, RKGPU_ESCF_ADMIN | RKGPU_ESCF_LEVEL2 | RKGPU_ESCF_INPLACE, 32 /* rkgpu_engine_ctl */, 32) \
  /* ---- WDDM 段 0xE00～0xEFF（仅追加，不复用号）---- */                                                         \
  P(X, LOOPBACK,                   0xE00, RKGPU_ESCF_INPLACE, 4,                               4)                                \
  P(X, DIAG_COUNTERS,              0xE01, RKGPU_ESCF_DEVICE,  0,                               sizeof(rkgpu_diag_counters)) \
  P(X, PT_WALK,                    0xE02, RKGPU_ESCF_DIAG0,   sizeof(rkgpu_pt_walk_in),        sizeof(rkgpu_pt_walk_out)) \
  P(X, DISP_STATE,                 0xE03, 0,                   0,                               sizeof(rkgpu_disp_state)) \
  /* 0xE04 DISP_LINK 每口 HDMI 2.0 链路状态（管理级 + Level 2，同 0x814 的 DIAG2；只读，出参见 §16b）---- */         \
  P(X, DISP_LINK,                  0xE04, RKGPU_ESCF_DIAG2,   0,                               sizeof(rkgpu_disp_link))         \
  /* 0xE05 DISP_HDCP 按需只读显示器的 HDCP 端口（管理级 + Level 2，同 0x814 的 DIAG2；入参 8 字节 */           \
  /* rkgpu_esc_hdcp_in（端口号、保留），出参见 §16c）---- */                                                                  \
  P(X, DISP_HDCP,                  0xE05, RKGPU_ESCF_DIAG2,   sizeof(rkgpu_esc_hdcp_in),       sizeof(rkgpu_disp_hdcp))         \
  /* 0xE06 GPU_CLOCK 运行中切换 GPU 频率（管理级 + Level 2，同 0x814；入参 8 字节、出参 32 字节，见 §20）---- */   \
  P(X, GPU_CLOCK,                  0xE06, RKGPU_ESCF_DIAG2,   sizeof(rkgpu_esc_gpu_clock_in),  sizeof(rkgpu_esc_gpu_clock_out))  \
  /* 视频平台诊断：0xE07 VIDEO_PROBE 按需为 vdec0 上电／下电（管理级 + Level 2，同 0x814 的 DIAG2；入参 8 字节 */           \
  /* rkgpu_esc_video_probe_in（单元、模式），出参见 §16d）---- */                                                                \
  P(X, VIDEO_PROBE,                0xE07, RKGPU_ESCF_DIAG2,   sizeof(rkgpu_esc_video_probe_in), sizeof(rkgpu_esc_video_probe_out)) \
  /* 0xE08 VIDEO_STATE：节点数、vdec0 与 AV1 与编码核 0 的作业计数（公开级、只读，同 0xE03；不读写视频寄存器，出参见 §16e）---- */ \
  P(X, VIDEO_STATE,                0xE08, RKGPU_ESCF_GUEST,    0,                               RKGPU_VIDEO_STATE_SIZE_V3) \
  /* 0xE09 DISP_CTM 按预设装 3×4 矩阵并读回（管理级 + Level 2，同 0x814 的 DIAG2；入参 8 字节，见 §16f） */ \
  P(X, DISP_CTM,                   0xE09, RKGPU_ESCF_DIAG2,   sizeof(rkgpu_esc_disp_ctm_in),   sizeof(rkgpu_esc_disp_ctm_out)) \
  /* 编码作业的结果读回：0xE0A VIDEO_ENC_RESULT 按用户序号取该编码上下文一项结果（公开级、必须带 hContext，入参 16 字节 */ \
  /* rkgpu_esc_video_enc_result_in（用户序号），出参见 §21.1）。最小出参仍是版本 2 的 64 字节：出参容量不小于 96 时写版本 3， */ \
  /* 否则写前 64 字节，按 64 字节取的调用方不受影响）---- */                                                                    \
  P(X, VIDEO_ENC_RESULT,           0xE0A, RKGPU_ESCF_GUEST,    sizeof(rkgpu_esc_video_enc_result_in), RKGPU_VIDEO_ENC_RESULT_V2_SIZE) \
  /* 解码作业的结果读回：0xE0B VIDEO_DEC_RESULT 按用户序号取该解码上下文一项结果（公开级、必须传入 hContext，入参 16 字节 */ \
  /* rkgpu_esc_video_dec_result_in，出参 56 字节 rkgpu_video_dec_result，见 §21.2）---- */                                     \
  P(X, VIDEO_DEC_RESULT,           0xE0B, RKGPU_ESCF_GUEST,    sizeof(rkgpu_esc_video_dec_result_in), sizeof(rkgpu_video_dec_result)) \
  /* IEP2 作业的检测结果读回：0xE0C VIDEO_IEP_RESULT 按用户序号取该 IEP2 上下文一项结果（公开级、必须传入 hContext，入参 16 字节 */ \
  /* 复用 rkgpu_esc_video_enc_result_in，出参 264 字节 rkgpu_video_iep_result，见 §21.3）---- */                                \
  P(X, VIDEO_IEP_RESULT,           0xE0C, RKGPU_ESCF_GUEST,    sizeof(rkgpu_esc_video_enc_result_in), sizeof(rkgpu_video_iep_result)) \
  /* 显示引擎复位：0xE0D DISP_RESET 做一次显示引擎复位（管理级 + Level 2，同 0x814 的 DIAG2；入参无，出参 rkgpu_esc_disp_reset_out； */ \
  /* 开关 PowerCycleTest 为 1 才受理，不是 1 时拒绝并在日志写出原因）---- */                                                   \
  P(X, DISP_RESET,                 0xE0D, RKGPU_ESCF_DIAG2,   0,                                  sizeof(rkgpu_esc_disp_reset_out)) \
  /* 每个显示口的就绪结论与硬件翻转队列的合计：0xE0E DISP_PORTS（公开级、只读，同 0xE03；不读寄存器，入参无， */ \
  /* 出参 rkgpu_disp_ports_out，见 §16g）---- */                                                                              \
  P(X, DISP_PORTS,                 0xE0E, 0,                   0,                                  sizeof(rkgpu_disp_ports_out)) \
  /* 拒绝注入开关的写入：0xE0F DISP_FLIP_REJECT（管理级，同 0x800 的 DIAG0；只写显示上下文里的内存标志，不读寄存器； */ \
  /* 入参 8 字节 rkgpu_esc_disp_flip_reject_in、出参 16 字节 rkgpu_esc_disp_flip_reject_out，见 §16h）---- */             \
  P(X, DISP_FLIP_REJECT,           0xE0F, RKGPU_ESCF_DIAG0,    sizeof(rkgpu_esc_disp_flip_reject_in), sizeof(rkgpu_esc_disp_flip_reject_out)) \
  /* 画面回读的写回通道：0xE10 DISP_WB 校准、取帧、读出与释放（管理级 + Level 2，同 0xE0D 的 DIAG2；另要 DiagPhysAccess = 1； */ \
  /* 入参 16 字节 rkgpu_esc_disp_wb_in、出参 96 字节固定部分，读出时其后接数据，见 §16i）---- */                                \
  P(X, DISP_WB,                    0xE10, RKGPU_ESCF_DIAG2,   sizeof(rkgpu_esc_disp_wb_in),      sizeof(rkgpu_esc_disp_wb_out)) \
  /* 每个视频单元的上电结论与电源状态：0xE11 VIDEO_UNITS（公开级、只读；入参无，出参 rkgpu_video_units_out，见 §16j）---- */ \
  P(X, VIDEO_UNITS,                0xE11, 0,                   0,                                 sizeof(rkgpu_video_units_out)) \
  /* 可缓存分配的按地址缓存维护：0xE12 BO_CPU_SYNC 对调用者给的一段用户态地址做一次 clean（或 clean + invalidate）， */ \
  /* 用户在映射边界请内核做（WDDM 后端的 WB_MMAP 的 BO）；渲染级 + 第 1 段风格，入出 16 字节 RKG_BO_CPU_SYNC，见 */ \
  /* rk3588gpu_uapi.h 的 7.2 节。来宾不发（不带 RKGPU_ESCF_GUEST：载荷是调用者进程的用户态地址） */ \
  P(X, BO_CPU_SYNC,                0xE12, RKGPU_ESCF_RENDER,   16 /* RKG_BO_CPU_SYNC，在 rk3588gpu_uapi.h */, 16)

#define RKGPU_ESC_PROJ2_(X, name, code, flags, in_size, out_min)  X(name, code)
#define RKGPU_ESC_PROJ5_(X, name, code, flags, in_size, out_min)  X(name, code, flags, in_size, out_min)
#define RKGPU_ESC_LIST(X)       RKGPU_ESC_TABLE(RKGPU_ESC_PROJ2_, X)
#define RKGPU_ESC_ATTR_LIST(X)  RKGPU_ESC_TABLE(RKGPU_ESC_PROJ5_, X)

#define RKGPU_ESC_ENUM(name, code)  RKGPU_ESC_##name = code,
enum rkgpu_esc_code {
  RKGPU_ESC_LIST(RKGPU_ESC_ENUM)
};
#undef RKGPU_ESC_ENUM
#define RKGPU_ESC_COUNT            53u   // 24 诊断段（含 8 个保留号段的 EOPNOTSUPP 码）+ 10 渲染段 + 19 WDDM 段（0xE00～0xE12）

// 号段边界（按段计数/权限判定用）
#define RKGPU_ESC_SEG_DIAG_BASE    0x800u
#define RKGPU_ESC_SEG_RENDER_BASE  0xC00u
#define RKGPU_ESC_SEG_WDDM_BASE    0xE00u

// 有界等待上限（诊断类 Escape 允许有界等待，上限都小于 TdrDdiDelay；PING ≤100 ms）。内核把入参里的超时夹到上限，
// 0 = 上限值。
#define RKGPU_ESC_IRQ_TEST_MAX_MS     500u
#define RKGPU_ESC_PING_MAX_MS         100u
#define RKGPU_ESC_ENGINE_CTL_MAX_MS   4000u

// =====================================================================================================================
// 3. 回环参数（0xE00；变长，args_size = 4）
// =====================================================================================================================

#pragma pack(push, 8)
typedef struct rkgpu_esc_loopback {
  uint32_t          size;           // 载荷字节数 N；其后跟 N 字节（36 + N <= total_size；缓冲尾部 8 对齐补齐）
  uint8_t           bytes[1];       // 变长：内核校验后原样留在缓冲里（in/out 同一块），逐字节返回给调用者
} rkgpu_esc_loopback;
#pragma pack(pop)

#define RKGPU_ESC_LOOPBACK_DATA_OFFSET  (RKGPU_ESC_ARGS_OFFSET + 4u)   // 载荷在缓冲里的偏移

// =====================================================================================================================
// 4. 诊断段 0x800～0x817 存活码的参数结构与常量。这里是唯一定义：内核头 rk3588gpu_ioctl.h 的 RK3588GPU_* 结构与常量
//    是本节的别名（typedef / #define），驱动按哪个名字访问都是同一布局。8 个 EOPNOTSUPP 码的结构不在本节。
// =====================================================================================================================

// 第 0 段 HwState（RK3588GPU_HW_*）；WDDM 下 StartDevice 成功后恒为 FW_RUNNING [推断]
#define RKGPU_ESC_HW_OFF          0u
#define RKGPU_ESC_HW_ON           1u
#define RKGPU_ESC_HW_FW_LOADED    2u
#define RKGPU_ESC_HW_FW_RUNNING   3u
#define RKGPU_ESC_HW_BROKEN       4u
#define RKGPU_ESC_HW_OFF_KEPT     5u      // 温断电：固件段、AS0 页表、内存池与镜像副本都保留，D0 温重启用

// 中断路序号（RK3588GPU_IRQ_*：_CRS 顺序 job/mmu/gpu）
#define RKGPU_ESC_IRQ_JOB         0u      // GSIV 124，JOB_INT_BASE 0x1000
#define RKGPU_ESC_IRQ_MMU         1u      // GSIV 125，MMU_INT_BASE 0x2000
#define RKGPU_ESC_IRQ_GPU         2u      // GSIV 126，GPU_INT_BASE 0x0020
#define RKGPU_ESC_IRQ_COUNT       3u

// 操作停在哪一步（RK3588GPU_STEP_*；rkgpu_esc_result.Step）
#define RKGPU_ESC_STEP_DONE        0u
#define RKGPU_ESC_STEP_STATE       1u     // HwState/引擎状态不对（含"引擎运行时拦"），什么都没做
#define RKGPU_ESC_STEP_ACPI        2u
#define RKGPU_ESC_STEP_PRECHECK    3u
#define RKGPU_ESC_STEP_FIRST_READ  4u
#define RKGPU_ESC_STEP_RESET       5u
#define RKGPU_ESC_STEP_L2          6u
#define RKGPU_ESC_STEP_IRQ         7u     // IRQ_TEST：中断没到 ISR
#define RKGPU_ESC_STEP_FW_PARSE    8u
#define RKGPU_ESC_STEP_FW_ALLOC    9u
#define RKGPU_ESC_STEP_FW_MAP     10u
#define RKGPU_ESC_STEP_AS_ENABLE  11u
#define RKGPU_ESC_STEP_MCU_BOOT   12u
#define RKGPU_ESC_STEP_GLB_IFACE  13u
#define RKGPU_ESC_STEP_PING       14u     // PING：GLB_PING 超时未 ack
#define RKGPU_ESC_STEP_MCU_HALT   15u

#define RKGPU_ESC_F_POLL           0x00000001u   // IRQ_TEST 不用；PING：只轮询（JOB 屏蔽置 0）

typedef struct rkgpu_esc_result {               // = RK3588GPU_RESULT：每个操作类出参的第一个成员
  int32_t           Status;                     //  0 操作的 NTSTATUS
  uint32_t          Step;                       //  4 RKGPU_ESC_STEP_*
  uint64_t          ElapsedUs;                  //  8
} rkgpu_esc_result;                             // 16

// ---- 0x800 GET_STATE（入：无；出：rkgpu_esc_state） ----
#define RKGPU_ESC_STATE_F_POOL       0x00000001u
#define RKGPU_ESC_STATE_F_LIVELOG    0x00000002u
#define RKGPU_ESC_STATE_F_ACPI_ON    0x00000004u
#define RKGPU_ESC_STATE_F_LEAKED     0x00000008u
#define RKGPU_ESC_STATE_F_POOL_WC    0x00000010u
#define RKGPU_ESC_STATE_F_PWR_DRIVER 0x00000020u

typedef struct rkgpu_esc_irq_info {             // = RK3588GPU_IRQ_INFO
  uint32_t          Gsiv;                       //  0 翻译后的 u.Interrupt.Vector（本板 2823/2567/2311；与 Vector 同值）
  uint32_t          Vector;                     //  4 转换后的向量
  uint32_t          Irql;                       //  8 转换后的级别（DIRQL）
  uint32_t          Flags;                      // 12 描述符 Flags（CM_RESOURCE_INTERRUPT_LATCHED = 边沿，否则电平）
  uint32_t          Mask;                       // 16 HwState >= ON 期间驱动写入的 INT_MASK
  uint32_t          LastStat;                   // 20 最后一次认领中断的 ISR 读到的 INT_STAT
  uint64_t          IsrCount;                   // 24 ISR 认领次数（IRQ_TEST 以本路的增量判定中断是否送达）
  uint64_t          LastIsrTime;                // 32 最后一次认领中断的时刻：KeQueryInterruptTimePrecise（100 ns）
  uint32_t          NotOurs;                    // 40 INT_STAT == 0 的 ISR 调用次数（返回 FALSE）
  uint32_t          WhileOff;                   // 44 寄存器不可访问期间的 ISR 调用次数（返回 FALSE，什么都没读）
} rkgpu_esc_irq_info;                           // 48

typedef struct rkgpu_esc_state {                // = RK3588GPU_STATE
  uint32_t          Size;                       //   0 sizeof(rkgpu_esc_state)
  uint32_t          AbiVersion;                 //   4 第 0 段 RK3588GPU_ABI_VERSION（= 1）
  char              DriverVersion[32];          //   8 驱动版本，以 NUL 结尾
  uint32_t          HwState;                    //  40 RKGPU_ESC_HW_*
  uint32_t          Flags;                      //  44 RKGPU_ESC_STATE_F_*
  uint64_t          MmioPhys;                   //  48 来自 _CRS（应为 0xFB000000）
  uint32_t          MmioLength;                 //  56 来自 _CRS（应为 0x200000）
  uint32_t          GpuId;                      //  60 最后一次上电读到的 GPU_ID，0 = 从未读过
  uint32_t          PmuRepair;                  //  64 实时读 PMU1 0xFD8D8000 + 0x290（bit 1 = GPU 电源域已开）
  uint32_t          PmuIdle;                    //  68 实时读 PMU1 + 0x120（bit 0 = GPU 总线空闲）
  uint32_t          PmuIdleAck;                 //  72 实时读 PMU1 + 0x118（bit 0 = 空闲确认）
  uint32_t          PmuPwrGate;                 //  76 实时读 PMU1 + 0x14C（bit 0 = GPU 下电请求）
  rkgpu_esc_irq_info Irq[RKGPU_ESC_IRQ_COUNT];  //  80 按 RKGPU_ESC_IRQ_* 索引
  uint64_t          PoolCpuVa;                  // 224 恒 0：池的内核虚拟地址不交给用户态，只写在内核日志里（mem: pool cpu=…）
  uint64_t          PoolPhys;                   // 232 池的物理地址（0 = 无）
  uint32_t          PoolSize;                   // 240 字节数
  uint32_t          PoolUsed;                   // 244 已分出去的字节数（按页粒度）
  uint64_t          PtRootPhys;                 // 248 AS0 页表根 = AS_TRANSTAB（0 = 无）
  uint64_t          SharedPhys;                 // 256 MCU VA 0x04000000 处那一节的物理地址（0 = 无）
  uint32_t          FwSize;                     // 264 已加载镜像的大小（0 = 无）
  uint32_t          FwVersionHash;              // 268 镜像头的 version_hash
  uint32_t          McuStatus;                  // 272 最后一次读到的 MCU_STATUS（0xFFFFFFFF = 从未读过）
  uint32_t          GlbVersion;                 // 276 全局接口版本（0 = 未启动；v1.5.0 = 0x01050000）
  int32_t           LastStatus;                 // 280 最近一次操作类的 Result.Status
  uint32_t          LastIoctl;                  // 284 最近一次操作类的码（WDDM 版 = Escape 码，0x808…）
  uint64_t          LogTotal;                   // 288 累计写入日志环的字节数
  uint32_t          GpuRtpmMode;                // 296 整个 GPU 运行时电源的模式：开关 Parameters\GpuRtpm 换算后的值
                                                //     RKGPU_ESC_GPU_RTPM_*（类型不符或取值越界按 0）。启动设备时定下，
                                                //     读它不唤醒 GPU。没有这一字段的旧驱动在此处填 0
  uint32_t          Reserved0;                  // 300 0
  uint64_t          Reserved[3];                // 304 0
} rkgpu_esc_state;                              // 328

// rkgpu_esc_state.GpuRtpmMode 的取值
#define RKGPU_ESC_GPU_RTPM_OFF       0u         // 关闭：组件 0 只报 F0，GPU 一直上电
#define RKGPU_ESC_GPU_RTPM_WDDM      1u         // 组件 0 向系统报 F0、F1，由系统下发 F 状态
#define RKGPU_ESC_GPU_RTPM_DRIVER    2u         // 驱动按空闲时长自行温断电、有工作时温重启

// ---- 0x801 GET_LOG（入：rkgpu_esc_log_in；出：rkgpu_esc_log_out + 文本，文本字节数 = 出 args_size − 16） ----
typedef struct rkgpu_esc_log_in {
  uint64_t          From;                       //  0 日志流字节位置（0 = 最老保留；UINT64_MAX = 只回结尾）
} rkgpu_esc_log_in;                             //  8

typedef struct rkgpu_esc_log_out {
  uint64_t          Next;                       //  0 下次当 From 传
  uint64_t          Dropped;                    //  8 被覆盖没读到的字节数
} rkgpu_esc_log_out;                            // 16，后跟文本（不以 NUL 结尾）；出参容量 >= 17

// ---- 0x802 READ_REG（出：uint32_t[Count]）/ 0x803 WRITE_REG / 0x811 READ_PHYS（出：uint32_t[Count]）/ 0x812 WRITE_PHYS ----
#define RKGPU_ESC_REG_READ_MAX       1024u      // 每次 READ_REG / READ_PHYS 的 uint32_t 个数上限
#define RKGPU_ESC_WRITE_F_NO_READ    0x00000001u

typedef struct rkgpu_esc_reg_read_in {
  uint32_t          Offset;                     //  0 4 对齐，Offset + 4*Count <= MmioLength
  uint32_t          Count;                      //  4 1..RKGPU_ESC_REG_READ_MAX
} rkgpu_esc_reg_read_in;                        //  8

typedef struct rkgpu_esc_reg_write_in {
  uint32_t          Offset;                     //  0
  uint32_t          Value;                      //  4
  uint32_t          Flags;                      //  8 RKGPU_ESC_WRITE_F_*
  uint32_t          Reserved;                   // 12
} rkgpu_esc_reg_write_in;                       // 16

typedef struct rkgpu_esc_reg_write_out {        // WRITE_REG 与 WRITE_PHYS 共用
  uint32_t          Before;                     //  0
  uint32_t          After;                      //  4
} rkgpu_esc_reg_write_out;                      //  8

typedef struct rkgpu_esc_phys_read_in {
  uint64_t          Phys;                       //  0 4 对齐；整段在 PMU1(0xFD8D8000+0x400) 或 CRU(0xFD7C0000+0x1000) 窗口内
  uint32_t          Count;                      //  8 1..RKGPU_ESC_REG_READ_MAX
  uint32_t          Reserved;                   // 12
} rkgpu_esc_phys_read_in;                       // 16

typedef struct rkgpu_esc_phys_write_in {
  uint64_t          Phys;                       //  0
  uint32_t          Value;                      //  8
  uint32_t          Flags;                      // 12 RKGPU_ESC_WRITE_F_*
} rkgpu_esc_phys_write_in;                      // 16；出 rkgpu_esc_reg_write_out

// ---- 0x813 POWER_CYCLE（管理级 + Level 2；开关 PowerCycleTest 为 1 才受理） ----
#define RKGPU_ESC_PC_MODE_WARM       0u           // 温断电后温重启
#define RKGPU_ESC_PC_MODE_COLD       1u           // 冷拆除后冷 bringup
#define RKGPU_ESC_PC_OFF_MS_MAX      500u         // OffMs 上限，留在 TDR 2 s 以内
// 出参 Result.Step：整个循环停在哪一段。执行在 device.c 的 RkgPowerCycleTest。
#define RKGPU_ESC_PC_STEP_DONE      0u           // 循环完成
#define RKGPU_ESC_PC_STEP_REFUSED    1u           // 开关、参数或状态不允许；原因见日志与 Result.Status
#define RKGPU_ESC_PC_STEP_SUSPEND    2u           // 断电那一步失败
#define RKGPU_ESC_PC_STEP_RESUME     3u           // 重启那一步失败

typedef struct rkgpu_esc_power_cycle_in {
  uint32_t          OffMs;                      //  0 0..RKGPU_ESC_PC_OFF_MS_MAX
  uint32_t          Mode;                       //  4 RKGPU_ESC_PC_MODE_*
} rkgpu_esc_power_cycle_in;                     //  8

typedef struct rkgpu_esc_power_cycle_out {
  rkgpu_esc_result  Result;                     //  0 Status = 整体 NTSTATUS；Step = RKGPU_ESC_PC_STEP_*；ElapsedUs = 整个 Escape
  uint64_t          SuspendUs;                  // 16 断电用时，微秒
  uint64_t          OffUs;                      // 24 实际断电停留用时，微秒
  uint64_t          ResumeUs;                   // 32 重启用时，微秒
  int32_t           SuspendStatus;              // 40 断电那一步的 NTSTATUS
  uint32_t          SuspendStep;                // 44 断电失败步骤 RKGPU_ESC_STEP_*（成功为 0）
  int32_t           ResumeStatus;               // 48 重启那一步的 NTSTATUS
  uint32_t          ResumeStep;                 // 52 温重启失败步骤（0..5，见文档）；冷 bringup 或成功为 0
  uint32_t          GroupsSuspended;            // 56 挂起保留的组数（冷模式为 0）
  uint32_t          GroupsTerminated;           // 60 终止的组数
  uint32_t          HwStateAfterSuspend;        // 64 断电后的 HwState
  uint32_t          HwStateAfterResume;         // 68 重启后的 HwState
  uint32_t          Mode;                       // 72 原样回写入参 Mode
  uint32_t          Reserved;                   // 76 0
} rkgpu_esc_power_cycle_out;                    // 80

// ---- 0x814 DISP_RESUME（管理级 + Level 2；开关 PowerCycleTest 为 1 才受理；入参无） ----
// 执行在 dispout_resume.c 的 RkgDispResumeSim：把第一个口写回接管时记下的固件帧缓冲与时序、让第二个口待机，停 1 s
// （固定，不做参数），再调 RkgDispAdapterPowerUp 接管回来。画面是桌面 → 开机画面约 1 s → 桌面，只切换一次。
// 出参 Result.Step：
#define RKGPU_ESC_DISP_RESUME_STEP_DONE       0u  // 模拟与接管都完成
#define RKGPU_ESC_DISP_RESUME_STEP_REFUSED    1u  // 开关、显示上下文或接管记录不允许
#define RKGPU_ESC_DISP_RESUME_STEP_SIMULATE   2u  // 写回固件帧缓冲/时序失败，或模拟后判定仍是"未变"
#define RKGPU_ESC_DISP_RESUME_STEP_POWERUP    3u  // 接管回来没恢复两个口

typedef struct rkgpu_esc_disp_resume_out {
  rkgpu_esc_result  Result;                     //  0 Status = 整体 NTSTATUS；Step = RKGPU_ESC_DISP_RESUME_STEP_*；ElapsedUs = 整个 Escape
  uint64_t          PrepareUs;                  // 16 写回与待机用时，微秒
  uint64_t          HoldUs;                     // 24 停留用时，微秒（固定 1 s 的实测值）
  uint64_t          PowerUpUs;                  // 32 接管回来的用时，微秒
  uint64_t          FwScanPa;                   // 40 模拟用的固件帧缓冲
  uint32_t          ClassBefore;                // 48 模拟前的判定位图
  uint32_t          ClassAfter;                 // 52 模拟后、接管前的判定位图
  uint32_t          ClassUp;                    // 56 接管后的判定位图（0 = 回到软件状态）
  uint32_t          PortsLit;                   // 60 bit0/bit1 = 第一个/第二个口已点亮（只算应当出图的口）
  uint32_t          Port0Wanted;                // 64 第一个口按开关应当出图
  uint32_t          Port1Wanted;                // 68 第二个口应当出图
  uint32_t          TimingHTotalHsEnd;          // 72 模拟用的固件时序（VP2 四个寄存器原文）
  uint32_t          TimingHactStEnd;            // 76
  uint32_t          TimingVTotalVsEnd;          // 80
  uint32_t          TimingVactStEnd;            // 84
  int32_t           PrepareStatus;              // 88 写回那一步的 NTSTATUS（成功为 0）
  uint32_t          Reserved;                   // 92 0
} rkgpu_esc_disp_resume_out;                    // 96

// ---- 0xE0D DISP_RESET（管理级 + Level 2；开关 PowerCycleTest 为 1 才受理；入参无） ----
// 执行在 dispout_resume.c 的 RkgDispEngineReset（与 3.2 档的 DxgkDdiResetDisplayEngine 同一个本体）：停两个口的输出、
// 按停机交回的次序停 VOP2 的 IOMMU、复位 VOP2 的 AXI 主口、按接管的次序重新接上 IOMMU、按软件状态重新点亮。画面是
// 两个口黑约 1～3 s 再回桌面，只切换一次。判定结论码的取值与名字见 driver/dispout_calc.h 的 RKG_DISP_RST_*。
#define RKGPU_ESC_DISP_RESET_VERSION       1u
#define RKGPU_ESC_DISP_RESET_CODE_NONE     0xFFFFFFFFu  // 没有走判定（开关 PowerCycleTest 不是 1）
// 出参 Result.Step：整个调用停在哪一段。各步用时见 StepUs（下标 = 步骤码 - 1，见 dispout_calc.h 的 RKG_DISP_RST_STEP_*）。
#define RKGPU_ESC_DISP_RESET_STEP_DONE      0u  // 步骤表走完，重新点亮之后的读回符合软件状态
#define RKGPU_ESC_DISP_RESET_STEP_REFUSED   1u  // 开关拒绝，或判定拒绝（没有显示上下文、蓝屏之后、超时恢复中、另一次复位中）
#define RKGPU_ESC_DISP_RESET_STEP_FAILED    2u  // 走了步骤表，某一步失败（FailedStep 给出第一个失败的步骤码）

#pragma pack(push, 8)
typedef struct rkgpu_esc_disp_reset_out {
  rkgpu_esc_result  Result;                     //  0 Status = 结果 NTSTATUS；Step = RKGPU_ESC_DISP_RESET_STEP_*；ElapsedUs = 整个 Escape
  uint32_t          Version;                    // 16 RKGPU_ESC_DISP_RESET_VERSION
  uint32_t          Code;                       // 20 判定结论码（RKG_DISP_RST_*；开关拒绝时为 RKGPU_ESC_DISP_RESET_CODE_NONE）
  uint32_t          Seq;                        // 24 第几次复位尝试（日志里的 #<n>）
  uint32_t          StepsRun;                   // 28 执行的步数（拒绝时为 0）
  uint32_t          FailedStep;                 // 32 第一个失败的步骤码（0 = 没有失败）
  uint32_t          LitBefore;                  // 36 复位前的出图掩码：bit0/bit1 = 两个口，bit2 = 目标 2
  uint32_t          LitAfter;                   // 40 重新点亮之后的出图掩码（同口径）
  uint32_t          RegChangedMask;             // 44 复位前后五项读回里变化的那几项（位 = RKG_DISP_RST_RB_*）
  uint32_t          RegBefore[5];               // 48 复位前的五项读回
  uint32_t          RegAfter[5];                // 68 复位后的五项读回
  uint64_t          StepUs[9];                  // 88 各步用时（µs；下标 = 步骤码 - 1）
} rkgpu_esc_disp_reset_out;                     // 160

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_disp_reset_out) == 160u, "rkgpu_esc_disp_reset_out is 160 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_disp_reset_out, Version) == 16u, "rkgpu_esc_disp_reset_out.Version at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_disp_reset_out, RegBefore) == 48u, "rkgpu_esc_disp_reset_out.RegBefore at 48");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_disp_reset_out, StepUs) == 88u, "rkgpu_esc_disp_reset_out.StepUs at 88");
#pragma pack(pop)

// ---- 0x816 BSTOR_PEEK（共享后备存储：管理级 + Level 2；按 Label 找一块共享分配的后备存储，可选先写 16 字节再读） ----
// 入参：Label = 用户态放在分配私有数据 RKG_ALLOC_PRIV.Label 里的值（一律不解引用）；Offset = 后备存储里的字节偏移；
// Flags 只认 bit0（1 = 先把 Write[16] 写进 Offset 处，再读返回 Read[16]）。
// 出参：Found = 0 表示没有找到（信封 status 仍为成功）、1 = 找到；Size = 分配尺寸（4 KiB 取整后的字节数）；
// Read[16] = Offset 处的 16 字节原值。Offset + 16 大于分配尺寸时返回 STATUS_INVALID_PARAMETER。
// 取用与释放走 bstor.c 的 RkgBstorAcquire / RkgBstorRelease，只在 PASSIVE 访问（见 docs/kmd/memory/shared-backing-store）。
#define RKGPU_ESC_BSTOR_F_WRITE      0x00000001u   // Flags：先写 Write[16] 再读

#pragma pack(push, 8)
typedef struct rkgpu_esc_bstor_in {
  uint64_t          Label;                      //  0 RKG_ALLOC_PRIV.Label（按值比较，不解引用）
  uint32_t          Offset;                     //  8 后备存储里的字节偏移；Offset + 16 不得超过分配尺寸
  uint32_t          Flags;                      // 12 RKGPU_ESC_BSTOR_F_*；其它位非 0 返回 STATUS_INVALID_PARAMETER
  uint8_t           Write[16];                  // 16 Flags 的 bit0 置位时先写这 16 字节
} rkgpu_esc_bstor_in;                           // 32

typedef struct rkgpu_esc_bstor_out {
  uint32_t          Found;                      //  0 0 = 没有找到（信封 status 成功）、1 = 找到
  uint32_t          Size;                        //  4 分配尺寸（4 KiB 取整后）
  uint8_t           Read[16];                    //  8 Offset 处的 16 字节
} rkgpu_esc_bstor_out;                          // 24
#pragma pack(pop)

// ---- 0x817 CPUEV_FIRE（KMD-UAPI-CPUEV 的测试入口：管理级 + Level 2；对调用者的设备置位一次调试用的 CPU 事件） ----
// 入参 Kind 只接受 RKG_CPUEV_KIND_DEBUG（0x8），Reserved 必须为 0；出参 Matched 写 0（只是预留的回执，置位由工作项在
// 之后做，调用方以自己等的事件是否被置位为准）。没有 hDevice 时返回 STATUS_INVALID_PARAMETER（管理级码的分发层已经要求
// hDevice，这一路只作防御）。种类位与用途码见 §22，判定与置位路径见 docs/kmd/uapi/cpu-event/reference.md。
typedef struct rkgpu_esc_cpuev_fire_in {
  uint32_t          Kind;                       //  0 RKG_CPUEV_KIND_DEBUG（0x8）；其余种类（含 0）都拒绝
  uint32_t          Reserved;                   //  4 必须为 0
} rkgpu_esc_cpuev_fire_in;                      //  8

typedef struct rkgpu_esc_cpuev_fire_out {
  uint32_t          Matched;                    //  0 恒 0（本版没有"匹配到几个对象"的统计，置位结果由事件本身给出）
} rkgpu_esc_cpuev_fire_out;                     //  4

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_cpuev_fire_in) == 8u, "rkgpu_esc_cpuev_fire_in is 8 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_cpuev_fire_out) == 4u, "rkgpu_esc_cpuev_fire_out is 4 bytes");

// ---- 0x808 IRQ_TEST（引擎运行时同样受理；判据 = 该路 IsrCount 增量；TimeoutMs 夹到 500） ----
typedef struct rkgpu_esc_irq_test_in {
  uint32_t          Which;                      //  0 RKGPU_ESC_IRQ_*
  uint32_t          TimeoutMs;                  //  4 0 = 500；> 500 按 500
} rkgpu_esc_irq_test_in;                        //  8

typedef struct rkgpu_esc_irq_test_out {
  rkgpu_esc_result  Result;                     //  0
  uint32_t          Fired;                      // 16 1 = 本路 ISR 认领了
  uint32_t          RawStatAfter;               // 20
  uint64_t          LatencyUs;                  // 24
} rkgpu_esc_irq_test_out;                       // 32

// ---- 0x80D PING（TimeoutMs 夹到 100；第 0 段"引擎运行时拦"规则照旧，WDDM 下引擎在跑时返回 Step = STATE） ----
typedef struct rkgpu_esc_ping_in {
  uint32_t          TimeoutMs;                  //  0 0 = 100；> 100 按 100
  uint32_t          Flags;                      //  4 RKGPU_ESC_F_POLL
} rkgpu_esc_ping_in;                            //  8

typedef struct rkgpu_esc_ping_out {
  rkgpu_esc_result  Result;                     //  0
  uint32_t          ReqBefore;                  // 16
  uint32_t          ReqAfter;                   // 20
  uint32_t          Ack;                        // 24
  uint32_t          ByIrq;                      // 28
} rkgpu_esc_ping_out;                           // 32

// ---- 0x80E AS_DUMP ----
#define RKGPU_ESC_AS_F_WALK          0x00000001u   // 只对 AS0（MCU 页表）有效；用户 AS 的页表归 VidMm

typedef struct rkgpu_esc_as_dump_in {
  uint32_t          As;                         //  0 0..7
  uint32_t          Flags;                      //  4 RKGPU_ESC_AS_F_*
  uint64_t          Va;                         //  8
} rkgpu_esc_as_dump_in;                         // 16

typedef struct rkgpu_esc_as_dump_out {
  uint64_t          Transtab;                   //   0
  uint64_t          Memattr;                    //   8
  uint64_t          Lockaddr;                   //  16
  uint64_t          FaultAddress;               //  24
  uint64_t          Transcfg;                   //  32
  uint64_t          FaultExtra;                 //  40
  uint32_t          FaultStatus;                //  48
  uint32_t          Status;                     //  52
  uint32_t          MmuRawStat;                 //  56
  uint32_t          GpuFaultStatus;             //  60
  uint64_t          GpuFaultAddress;            //  64
  uint64_t          WalkPte[4];                 //  72
  uint64_t          WalkPhys;                   // 104
  uint32_t          WalkLevels;                 // 112
  uint32_t          Reserved;                   // 116
} rkgpu_esc_as_dump_out;                        // 120

// ---- 0x80F MCU_READ（出：Length 字节） ----
#define RKGPU_ESC_MCU_READ_MAX       65536u

typedef struct rkgpu_esc_mcu_read_in {
  uint64_t          McuVa;                      //  0 4 对齐
  uint32_t          Length;                     //  8 4 的倍数，4..RKGPU_ESC_MCU_READ_MAX
  uint32_t          Reserved;                   // 12
} rkgpu_esc_mcu_read_in;                        // 16

// ---- 0x810 ACPI_EVAL（第 0 段"引擎运行时拦"规则照旧；传输层 = DxgkCbEvalAcpiMethod） ----
#define RKGPU_ESC_ACPI_MAX_ARGS      4u
#define RKGPU_ESC_ACPI_MAX_VALUES    8u
#define RKGPU_ESC_ACPI_TYPE_NONE     0xFFFFFFFFu

typedef struct rkgpu_esc_acpi_eval_in {
  char              Name[8];                    //  0 \_SB.GPU0 下的方法名，1..4 字符，NUL 补齐
  uint32_t          ArgCount;                   //  8
  uint32_t          Reserved;                   // 12
  uint64_t          Args[RKGPU_ESC_ACPI_MAX_ARGS]; // 16
} rkgpu_esc_acpi_eval_in;                       // 48

typedef struct rkgpu_esc_acpi_eval_out {
  rkgpu_esc_result  Result;                     //  0
  uint32_t          Type;                       // 16 RKGPU_ESC_ACPI_TYPE_NONE 或 ACPI_METHOD_ARGUMENT_*
  uint32_t          Count;                      // 20
  uint64_t          Value[RKGPU_ESC_ACPI_MAX_VALUES]; // 24
} rkgpu_esc_acpi_eval_out;                      // 88

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_result) == 16, "rkgpu_esc_result == RK3588GPU_RESULT");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_irq_info) == 48, "rkgpu_esc_irq_info == RK3588GPU_IRQ_INFO");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_state, HwState) == 40, "state.HwState");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_state, Irq) == 80, "state.Irq");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_state, PoolCpuVa) == 224, "state.PoolCpuVa");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_state, LogTotal) == 288, "state.LogTotal");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_state, GpuRtpmMode) == 296, "state.GpuRtpmMode");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_state, Reserved) == 304, "state.Reserved");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_state) == 328, "rkgpu_esc_state == RK3588GPU_STATE");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_log_in) == 8, "log_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_log_out) == 16, "log_out");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_reg_read_in) == 8, "reg_read_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_reg_write_in) == 16, "reg_write_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_reg_write_out) == 8, "reg_write_out");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_phys_read_in) == 16, "phys_read_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_phys_write_in) == 16, "phys_write_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_power_cycle_in) == 8, "power_cycle_in");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_power_cycle_out, HwStateAfterSuspend) == 64, "power_cycle_out.HwStateAfterSuspend");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_power_cycle_out) == 80, "power_cycle_out");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_irq_test_in) == 8, "irq_test_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_irq_test_out) == 32, "irq_test_out");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_ping_in) == 8, "ping_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_ping_out) == 32, "ping_out");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_as_dump_in) == 16, "as_dump_in");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_as_dump_out, WalkPte) == 72, "as_dump_out.WalkPte");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_as_dump_out) == 120, "as_dump_out");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_mcu_read_in) == 16, "mcu_read_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_acpi_eval_in) == 48, "acpi_eval_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_acpi_eval_out) == 88, "acpi_eval_out");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_bstor_in) == 32, "bstor_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_bstor_out) == 24, "bstor_out");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_bstor_in, Write) == 16, "bstor_in.Write");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_bstor_out, Read) == 8, "bstor_out.Read");

// =====================================================================================================================
// 5. 渲染段 0xC00 存活码（参数结构 = rk3588gpu_uapi.h 原结构，第 1 段风格，入出同一块；码表大小 = 下列 sizeof，escape.c 核对）
//    0xC00 PANTHOR_DEV_QUERY  struct rkgpu_panthor_dev_query（pointer = 缓冲内偏移；只问尺寸时 pointer = 0）
//    0xC40 VERSION            struct rkgpu_version
//    0xC80 DEVICE_INFO        struct rkgpu_device_info
//    0xCC0 ENGINE_CTL         struct rkgpu_engine_ctl（管理级 + Level 2；timeout_ms 夹到 RKGPU_ESC_ENGINE_CTL_MAX_MS）
//    以下四个码在 WDDM 下用 D3DKMT_ESCAPE 自带的 hDevice/hContext 定位进程与组，不用第 1 段的 vm_id/group_handle：
//    0xC0B TILER_HEAP_CREATE / 0xC0C TILER_HEAP_DESTROY：进程由
//      D3DKMT_ESCAPE.hDevice → RKG_DEVICE.hKmdProcess → RKG_PROCESS.Vm 定位；vm_id 入参字段保留（调用方填 0，非 0 拒）；
//      handle 出参 = KMD 分配的进程内 heap id（DESTROY 传返回它）。
//    0xC04 VM_GET_STATE / 0xC0A GROUP_GET_STATE：0xC04 的 VM 同上按 hDevice 定位
//      （vm_id 保留字段，调用方填 0，非 0 拒）；0xC0A 的组按 D3DKMT_ESCAPE.hContext 定位（dxgkrnl 换算成 CreateContext
//      返回给它的驱动句柄 RKG_CONTEXT*，与 hDevice 同套 magic 核法；group_handle 保留字段填 0，非 0 拒；不带 hContext
//      = 驱动收到 NULL、系统上下文无组，都返回 EINVAL）。
//    （渲染段的码全部已实现。）
// =====================================================================================================================

// =====================================================================================================================
// 6. 0xE01 诊断计数块（第 0 段风格：入参无、出参 rkgpu_diag_counters；渲染级 + Level 0）
//    计数数组与内核 GPU_DEVICE.Diag（rk3588gpu.h 的 RKG_DIAG）逐项对应；分页块来自 RKG_DIAG（escape.c RkgEscFillPaging）；
//    ABI 3 起有：paging_ext = RKG_DIAG.Pg[RKG_PGC_RESV_REWRITE..RKG_PGC_COUNT)（扩展分页计数，键名 = ddi.c RkgPgcNames），
//    alloc = RKG_DIAG.Alloc* + NullSubmits（键名 = StopDevice 'alloc counts' 行）；halloc_* 口径 = 仅计 Level 0 的 UPDATE；
//    尾部 esc_* 是本次 Escape 的执行上下文（Escape 是否在调用者进程上下文、IRQL）。
// =====================================================================================================================

#define RKGPU_DIAG_MAGIC          0x44474B52u   // 'R','K','G','D'（小端）
#define RKGPU_DIAG_QAI_SLOTS      64u           // = RKG_DIAG_QAI_SLOTS：下标 = DXGKQAITYPE_* 值
#define RKGPU_DIAG_DDI_SLOTS      64u           // = RKG_DIAG_DDI_SLOTS：下标 = RKGPU_DIAG_DDI_*（下表）
#define RKGPU_DIAG_IRQ_LINES      3u            // job / mmu / gpu（RKGPU_ESC_IRQ_*）
#define RKGPU_DIAG_UNKNOWN_QAI    8u            // = RKG_DIAG_UNKNOWN_QAI：未知 QAI 类型表槽数
#define RKGPU_DIAG_PAGING_OPS     32u           // 分页操作计数：下标 = DXGK_BUILDPAGINGBUFFER_OPERATION 值（WDDM3_2 到 22）

// DDI 计数下标（= wddmif.h 的 RKG_DDI_* 枚举顺序；escape.c 逐项 C_ASSERT 核对）。新 DDI 只能在尾部追加。
#define RKGPU_DIAG_DDI_LIST(X)                                                                                        \
  X(ADD_DEVICE) X(START_DEVICE) X(STOP_DEVICE) X(REMOVE_DEVICE) X(UNLOAD) X(RESET_DEVICE) X(SET_POWER_STATE)          \
  X(INTERRUPT_ROUTINE) X(DPC_ROUTINE) X(CREATEDEVICE) X(DESTROYDEVICE) X(CREATECONTEXT) X(DESTROYCONTEXT)              \
  X(SUBMITCOMMANDVIRTUAL) X(PREEMPTCOMMAND) X(CREATEALLOCATION) X(DESTROYALLOCATION) X(DESCRIBEALLOCATION)            \
  X(OPENALLOCATION) X(CLOSEALLOCATION) X(RESETFROMTIMEOUT) X(RESTARTFROMTIMEOUT) X(COLLECTDBGINFO)                     \
  X(QUERYDEPENDENTENGINEGROUP) X(QUERYENGINESTATUS) X(RESETENGINE) X(GETNODEMETADATA) X(QUERY_CHILD_RELATIONS)         \
  X(QUERY_CHILD_STATUS) X(QUERY_DEVICE_DESCRIPTOR) X(GETSTANDARDALLOCATIONDRIVERDATA) X(CALIBRATEGPUCLOCK)             \
  X(FORMATHISTORYBUFFER) X(SETSTABLEPOWERSTATE) X(SETVIRTUALMACHINEDATA) X(DISPATCH_IO_REQUEST) X(CONTROL_ETW_LOGGING) \
  X(QUERY_INTERFACE) X(CANCELCOMMAND) X(NOTIFY_ACPI_EVENT) X(QUERYADAPTERINFO) X(ESCAPE) X(CREATEPROCESS)              \
  X(DESTROYPROCESS) X(SETROOTPAGETABLE) X(GETROOTPAGETABLESIZE) X(BUILDPAGINGBUFFER)                                    \
  X(IS_SUPPORTED_VIDPN) X(ENUMVIDPNCOFUNCMODALITY) X(RECOMMENDFUNCTIONALVIDPN) X(SETVIDPNSOURCEVISIBILITY)             \
  X(COMMITVIDPN) X(UPDATEACTIVEVIDPNPRESENTPATH) X(QUERYVIDPNHWCAPABILITY) X(RECOMMENDMONITORMODES)                    \
  X(SETVIDPNSOURCEADDRESS) X(GETSCANLINE) X(SETPOINTERPOSITION) X(SETPOINTERSHAPE) X(SYSTEMDISPLAYENABLE)              \
  X(SYSTEMDISPLAYWRITE) X(STOPDEVICEANDRELEASEPOSTDISPLAYOWNERSHIP) X(GETCHILDCONTAINERID)

#define RKGPU_DIAG_DDI_ENUM(name)  RKGPU_DIAG_DDI_##name,
enum rkgpu_diag_ddi {
  RKGPU_DIAG_DDI_LIST(RKGPU_DIAG_DDI_ENUM)
  RKGPU_DIAG_DDI_COUNT                          // = 63（A 类 34 + B 类 13 + 显示 16）
};
#undef RKGPU_DIAG_DDI_ENUM

// esc_flags（本次 Escape 的调用形态）
#define RKGPU_ESCCTX_F_HW_ACCESS     0x00000001u   // D3DKMT_ESCAPE.Flags.HardwareAccess = 1（Level 2 调用）
#define RKGPU_ESCCTX_F_HDEVICE       0x00000002u   // 带了 hDevice
#define RKGPU_ESCCTX_F_HCONTEXT      0x00000004u   // 带了 hContext
#define RKGPU_ESCCTX_F_HKMDPROCESS   0x00000008u   // dxgkrnl 给了 hKmdProcessHandle（本驱动 CreateProcess 回的句柄）
#define RKGPU_ESCCTX_F_ADMIN         0x00000010u   // hDevice 的创建进程是 elevated 管理员（CreateDevice 缓存位）

#pragma pack(push, 8)
typedef struct rkgpu_diag_unknown_qai {
  uint32_t          type;                       // DXGKQAITYPE_* 原始值；0xFFFFFFFF = 空槽
  uint32_t          count;
} rkgpu_diag_unknown_qai;                       // 8

// 本进程预留区：CreateProcess 时经 DxgkCbReserveGpuVirtualAddressRange 为每个进程预留的一段 GPU VA，
//   用于映射 CSF 内核对象（环、syncobjs、heap ctx、tiler chunk）。区内的叶表由 KMD 分配并常驻；
//   装着预留项的上级表（Level 1）归 VidMm，VidMm 会经 UPDATE_PAGE_TABLE 把这些项写成无效，KMD 在执行时改写回指向 KMD 叶表。
typedef struct rkgpu_diag_paging {              // 分页引擎计数（可据此确认 dxgkrnl 是否调用了分页引擎）
  uint32_t          op[RKGPU_DIAG_PAGING_OPS];  //   0 BuildPagingBuffer 按 Operation 值计数
  uint32_t          immediate;                  // 128 pDmaBuffer == NULL 当场执行的次数
  uint32_t          records;                    // 132 写进 pDmaBufferPrivateData 的记录条数
  uint32_t          executed;                   // 136 RkgPagingExecute 执行的记录条数（Paging 提交路径）
  uint32_t          insufficient;               // 140 返回 STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER 的次数
  uint32_t          pte_written;                // 144 写出的页表项数（UPDATE + COPY）
  uint32_t          bad;                        // 148 参数不合法、记日志按空操作处理的次数
  uint32_t          reserved_hits;              // 152 Level 1 更新落在本进程预留区（VidMm 把预留项写成无效）
  uint32_t          evict_notify;               // 156 UpdatePageTable.Flags.NotifyEviction
  uint32_t          process_created;            // 160 CreateProcess
  uint32_t          process_destroyed;          // 164 DestroyProcess
  uint32_t          resv_ok;                    // 168 预留区预留成功
  uint32_t          resv_fail;                  // 172 预留区预留失败（不致命）
  uint32_t          set_root;                   // 176 SetRootPageTable
  uint32_t          dc_clean;                   // 180 RkgDcCleanRange 调用次数
  uint32_t          reserved[2];                // 184
} rkgpu_diag_paging;                            // 192

// ABI 3 起有：扩展分页计数（wddmif.h 的扩展分页计数 RKG_PGC_RESV_REWRITE..RKG_PGC_KOBJ_FAIL，逐项同名同序；escape.c 逐项复制）
typedef struct rkgpu_diag_paging_ext {
  uint32_t          resv_rewrite;               //  0 执行时改写了预留项的记录数（与 reserved_hits 对照）
  uint32_t          resv_unlink;                //  4 NotifyEviction 涉及装预留项的上级表、清除"已链接"位的操作数
  uint32_t          resv_leaf_write;            //  8 Level 0 覆盖区落进本进程预留区（应为 0）
  uint32_t          leaf_alloc;                 // 12 KMD 叶表页分配张数（每进程 32）
  uint32_t          leaf_free;                  // 16 KMD 叶表页释放张数（进程全部退出后 = leaf_alloc）
  uint32_t          leaf_fail;                  // 20 叶表分配失败的进程数
  uint32_t          excl_mismatch;              // 24 独占分配映射进别的进程（仅写 'E' 日志；ABI 2/3 下 F_EXCLUSIVE 恒报）
  uint32_t          halloc_ours;                // 28 Level 0 UPDATE 的 hAllocation 是本驱动 RKG_ALLOC（操作数）
  uint32_t          halloc_foreign;             // 32 Level 0 UPDATE 的 hAllocation 非空但不是本驱动的
  uint32_t          halloc_null;                // 36 Level 0 UPDATE 的 hAllocation == NULL
  uint32_t          as_flush;                   // 40 写完 PTE / FLUSH_TLB 时 VM 占 AS → LOCK/UNLOCK 成功（执行时按记录数）
  uint32_t          as_flush_fail;              // 44 同上 AS 命令失败
  uint32_t          root_as_update;             // 48 SetRootPageTable 时 VM 已占 AS → TRANSTAB + UPDATE
  uint32_t          proc_gone;                  // 52 执行时 hProcess 已不是本驱动进程（按记录数，UPDATE 与 FLUSH_TLB 合计）
  uint32_t          kobj_map;                   // 56 内核对象映射进本进程预留区
  uint32_t          kobj_unmap;                 // 60 内核对象解除映射（应 = kobj_map）
  uint32_t          kobj_fail;                  // 64 内核对象映射失败
  uint32_t          resv_relink_l2;             // 68 Level 2 记录把预留区所在项置无效 → 改写为指向本进程
                                                //     KMD level-1 表（预留区保持链接；按记录数，记录重放不计）。占用原 reserved[0]
  uint32_t          reserved[2];                // 72 0（RKG_PGC_COUNT 以后再追加时先用这里）
} rkgpu_diag_paging_ext;                        // 80

// ABI 3 起有：分配对象与空包计数（rk3588gpu.h RKG_DIAG 的 Alloc* 10 项 + NullSubmits）
typedef struct rkgpu_diag_alloc {
  uint32_t          created;                    //  0 CreateAllocation 建成的 RKG_ALLOC 个数
  uint32_t          destroyed;                  //  4 DestroyAllocation 列表里认得的句柄个数
  uint32_t          freed;                      //  8 引用归零、真正释放的 RKG_ALLOC 个数（全部释放后 created == destroyed == freed）
  uint32_t          opened;                     // 12 OpenAllocation 建的设备侧引用个数
  uint32_t          closed;                     // 16 CloseAllocation 放掉的设备侧引用个数（全部关闭后 = opened）
  uint32_t          rejected;                   // 20 CreateAllocation 私有数据不合格（INVALID_PARAMETER）的分配个数
  uint32_t          bad_handle;                 // 24 Destroy/Open/Close 遇到不认识的句柄
  uint32_t          resident_on;                // 28 NOTIFY_RESIDENCY Resident = 1（本驱动分配）
  uint32_t          resident_off;               // 32 NOTIFY_RESIDENCY Resident = 0（本驱动分配）
  uint32_t          residency_foreign;          // 36 NOTIFY_RESIDENCY 的 hAllocation 不是本驱动分配
  uint32_t          null_submits;               // 40 系统上下文空包按空操作完成的次数
  uint32_t          reserved;                   // 44 0
} rkgpu_diag_alloc;                             // 48

// ABI 5 起有：调用进程发起的分配 DDI 成功对象数；共享分配按本次调用进程记，不按创建者记
typedef struct rkgpu_diag_process_alloc {
  uint32_t          created;                    //  0 本进程 CreateAllocation 建成的 RKG_ALLOC 个数
  uint32_t          destroyed;                  //  4 本进程 DestroyAllocation 认得的句柄个数（含创建失败回滚）
  uint32_t          opened;                     //  8 本进程 OpenAllocation 建的设备侧引用个数
  uint32_t          closed;                     // 12 本进程 CloseAllocation 放掉的设备侧引用个数（含打开失败回滚）
} rkgpu_diag_process_alloc;                     // 16

typedef struct rkgpu_diag_counters {
  uint32_t          magic;                      //   0 RKGPU_DIAG_MAGIC
  uint32_t          abi;                        //   4 本次请求的信封 ABI（5 或兼容的 4）
  uint32_t          size;                       //   8 本次返回的计数块字节数（1064 或旧版 1048）
  uint32_t          flags;                      //  12 0
  uint32_t          qai_slots;                  //  16 RKGPU_DIAG_QAI_SLOTS
  uint32_t          ddi_slots;                  //  20 RKGPU_DIAG_DDI_SLOTS
  uint32_t          ddi_count;                  //  24 驱动挂的 DDI 计数下标个数（= RKGPU_DIAG_DDI_COUNT）
  uint32_t          irq_lines;                  //  28 RKGPU_DIAG_IRQ_LINES
  uint32_t          qai[RKGPU_DIAG_QAI_SLOTS];  //  32 每个 DXGKQAITYPE_* 被问次数（Diag.Qai）
  uint32_t          ddi[RKGPU_DIAG_DDI_SLOTS];  // 288 每个 DDI 入口被调次数（Diag.Ddi）
  uint32_t          isr_claimed[RKGPU_DIAG_IRQ_LINES];   // 544 ISR 认领（Diag.IsrClaimed）
  uint32_t          isr_not_ours[RKGPU_DIAG_IRQ_LINES];  // 556 STAT == 0 不认领（Diag.IsrNotOurs）
  uint32_t          isr_while_off[RKGPU_DIAG_IRQ_LINES]; // 568 HwOn = 0 时进 ISR（Diag.IsrWhileOff）
  uint32_t          dpc;                        // 580 Diag.Dpc
  uint32_t          notify_interrupt;           // 584 Diag.NotifyInterrupt
  uint32_t          escape_by_seg[3];           // 588 Diag.EscapeBySeg：[0] 0x800 段 [1] 0xC00 段 [2] 0xE00 段
  uint32_t          unknown_qai_total;          // 600 Diag.UnknownQaiTotal
  uint32_t          unknown_qai_slots;          // 604 RKGPU_DIAG_UNKNOWN_QAI
  rkgpu_diag_unknown_qai unknown_qai[RKGPU_DIAG_UNKNOWN_QAI]; // 608 Diag.UnknownQai
  rkgpu_diag_paging paging;                     // 672
  uint64_t          esc_process_id;             // 864 PsGetCurrentProcessId()（与调用进程 GetCurrentProcessId 比较）
  uint64_t          esc_thread_id;              // 872 PsGetCurrentThreadId()
  uint32_t          esc_irql;                   // 880 KeGetCurrentIrql()（期望 0 = PASSIVE）
  uint32_t          esc_flags;                  // 884 RKGPU_ESCCTX_F_*
  uint64_t          reserved[4];                // 888
  // ---- ABI 3 起有：以上偏移不变 ----
  rkgpu_diag_paging_ext paging_ext;             // 920 RKG_DIAG.Pg[RKG_PGC_RESV_REWRITE..)
  rkgpu_diag_alloc  alloc;                      // 1000 RKG_DIAG.Alloc* + NullSubmits（适配器全局）
  // ---- ABI 5 起有：以上偏移不变；ABI 4 仅返回到这里之前 ----
  rkgpu_diag_process_alloc process_alloc;       // 1048 调用进程的 RKG_PROCESS.Alloc* 四项
} rkgpu_diag_counters;                          // 1064（ABI 4/3 为 1048，ABI 2 为 920）
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_diag_unknown_qai) == 8, "rkgpu_diag_unknown_qai");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_diag_paging) == 192, "rkgpu_diag_paging");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, qai) == 32, "diag.qai");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, ddi) == 288, "diag.ddi");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, isr_claimed) == 544, "diag.isr_claimed");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, unknown_qai) == 608, "diag.unknown_qai");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, paging) == 672, "diag.paging");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, esc_process_id) == 864, "diag.esc_process_id");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_diag_paging_ext) == 80, "rkgpu_diag_paging_ext");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_diag_alloc) == 48, "rkgpu_diag_alloc");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_diag_process_alloc) == 16, "rkgpu_diag_process_alloc");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, reserved) == 888, "diag.reserved");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, paging_ext) == 920, "diag.paging_ext (ABI 3)");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, alloc) == 1000, "diag.alloc (ABI 3)");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_diag_counters, process_alloc) == 1048, "diag.process_alloc (ABI 5)");
RKGPU_W_STATIC_ASSERT(RKGPU_DIAG_COUNTERS_SIZE_ABI4 == RKGPU_W_OFFSETOF(rkgpu_diag_counters, process_alloc),
                      "ABI 4 counters end before process_alloc");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_diag_counters) == 1064, "rkgpu_diag_counters (ABI 5)");

// =====================================================================================================================
// 6.1 信封 ABI 的受理规则
//   ABI 5 与 ABI 4 的唯一区别：0xE01 计数块尾部有 process_alloc（1048 → 1064 B）。其它码的参数结构、
//   入出参大小相同。因此调用方发 abi 4 时仍然受理，结果与 ABI 4 的驱动逐字节相同：
//     * D3D 用户态驱动（mesa pan_wddm）建 D3D 设备后发的第一个私有调用是 0xC00 PANTHOR_DEV_QUERY，头部 abi = 4；
//     * 旧版 gpudiag / kmtprobe 同样发 4。用户态驱动不随驱动包重新编译，入口受理 4 才能让新旧版本的组件共存。
//   仅受理当前版与上一版（4）；更老的（≤3）与未知版本返回 STATUS_REVISION_MISMATCH。
//   版本号只影响 0xE01 的出参长度：ABI 4 回旧短块 1048 B，ABI 5 返回 1064 B。入口 RkgDxgkEscape 的 abi 判定与出参
//   下限、RkgEscDiagCounters 的填充都用下面三个函数，主机测试（test\hosttest_core.c 的 KMD-DIAG-DESC 组）走同一份规则。
// =====================================================================================================================
#define RKGPU_ESC_ABI_UNKNOWN   0u                  // 入口返回 STATUS_REVISION_MISMATCH
#define RKGPU_ESC_ABI_LEGACY    1u                  // 4：上一版的调用方
#define RKGPU_ESC_ABI_CURRENT   2u                  // 5：当前版

static __inline uint32_t
RkgpuEscAbiVerdict(uint32_t Abi)
{
  if (Abi == RKGPU_WDDM_ABI_VERSION) {
    return RKGPU_ESC_ABI_CURRENT;
  }
  if (Abi == RKGPU_WDDM_ABI_VERSION_4) {
    return RKGPU_ESC_ABI_LEGACY;
  }
  return RKGPU_ESC_ABI_UNKNOWN;
}

// 0xE01 计数块的出参字节数 = 本次调用实际写出的长度（也写进块内 size）
static __inline uint32_t
RkgpuEscDiagCountersOutSize(uint32_t Abi)
{
  return (Abi == RKGPU_WDDM_ABI_VERSION_4) ? (uint32_t)RKGPU_DIAG_COUNTERS_SIZE_ABI4
                                           : (uint32_t)sizeof(rkgpu_diag_counters);
}

// 码的最小出参字节数：只有 0xE01 随调用方版本变，其它码照码表（ABI 5 没改它们的版面）
static __inline uint32_t
RkgpuEscOutMin(uint32_t Code, uint32_t Abi, uint32_t TableOutMin)
{
  return (Code == RKGPU_ESC_DIAG_COUNTERS) ? RkgpuEscDiagCountersOutSize(Abi) : TableOutMin;
}

// =====================================================================================================================
// 6.2 分配计数记到哪个进程
//   process_alloc 的四项由 RKG_PROCESS 持有（§6 的尾部块）。四个分配 DDI 不保证都在发起进程的上下文里执行。开发板实测：
//   kmtprobe alloc 建分配时查得到发起进程，销毁时按当前 PID 查不到；适配器计数与 DDI 调用次数都是建毁平衡的，
//   本进程的 proc_created=4、proc_destroyed=0。
//   因此建 / 毁记到建分配时记下的归属进程，开 / 关记本次 hDevice 的进程（共享分配可能由另一个进程打开、关闭）。
//   归属进程在销毁前已经 DestroyProcess 时不计：它不再有 RKG_PROCESS_MAGIC，没有可记的对象。
//   驱动与本组规则的唯一实现见 driver/alloc.c 的 RkgAllocAcctProcess，主机测试 test\hosttest_core.c 的 KMD-DIAG-DESC 组用它回放。
// =====================================================================================================================
#define RKGPU_ALLOC_ACCT_CREATED     0u   // 建分配：记本次调用定位到的进程
#define RKGPU_ALLOC_ACCT_DESTROYED   1u   // 销毁分配：记建分配时记下的归属进程
#define RKGPU_ALLOC_ACCT_OPENED      2u   // 打开共享分配：记本次调用的进程
#define RKGPU_ALLOC_ACCT_CLOSED      3u   // 关闭共享分配：记本次调用的进程

// 这一次分配 DDI 要不要把某个 RKG_PROCESS 的计数加一（返回 1 = 计，0 = 不计）。
//   Op：RKGPU_ALLOC_ACCT_*
//   OwnerRecorded：建分配时记到了归属进程（1/0）；建 / 开 / 关不看
//   OwnerLive：那个归属进程现在还是活的 RKG_PROCESS（1/0）；建 / 开 / 关不看。驱动持它的 VM 引用保证对象未被释放
//   CallerRecorded：本次调用能定位到的进程（1/0）；销毁不看——销毁时当前进程不是发起进程，正是要绕开的那一步
static __inline uint32_t
RkgpuAllocAcctCharges (uint32_t Op, uint32_t OwnerRecorded, uint32_t OwnerLive, uint32_t CallerRecorded)
{
  if (Op == RKGPU_ALLOC_ACCT_DESTROYED) {
    return (OwnerRecorded != 0u && OwnerLive != 0u) ? 1u : 0u;
  }
  return (CallerRecorded != 0u) ? 1u : 0u;
}

// =====================================================================================================================
// 6.3 分配的初始优先级
//   系统每建一个分配就查一次驱动填的 DXGK_ALLOCATIONINFO.AllocationPriority，为 0 时记一条诊断事件
//   （triage 4309）。为 0 时换出分配没有轻重依据，显存紧张时系统分不清主表面与普通缓冲。
//   三个入参就是 driver/alloc.c 建分配时的三个判断，原因见 RkgpuAllocPriority 的注释。
//   驱动入口是 driver/alloc.c 的 RkgDxgkCreateAllocation，主机测试 test\hosttest_core.c 的 KMD-MEM-ALLOC 组走同一份。
// =====================================================================================================================
#define RKG_ALLOC_PRIORITY_NORMAL  0x78000000u   // 同 d3dukmdt.h 的 D3DDDI_ALLOCATIONPRIORITY_NORMAL
#define RKG_ALLOC_PRIORITY_HIGH    0xA0000000u   // 同 d3dukmdt.h 的 D3DDDI_ALLOCATIONPRIORITY_HIGH

// 建分配时填的初始优先级。返回 HIGH 或 NORMAL，不会是 0。
//   Primary：主表面（带 F_SCANOUT，或标准分配的 SHAREDPRIMARYSURFACE）。退回第 1 段时仍是主表面
//   Displayable：带 F_DISPLAYABLE 的可显示表面候选
//   Scanout：这条分配实际只放第 2 段（扫描段）
// 主表面与扫描段里的可显示分配被换出时，画面要等它换回，代价最大，所以取 HIGH；其余取 NORMAL。
static __inline uint32_t
RkgpuAllocPriority (uint32_t Primary, uint32_t Displayable, uint32_t Scanout)
{
  return (Primary != 0u || (Displayable != 0u && Scanout != 0u)) ? RKG_ALLOC_PRIORITY_HIGH : RKG_ALLOC_PRIORITY_NORMAL;
}

// =====================================================================================================================
// 7. QAI 私有数据（DXGKQAITYPE_UMDRIVERPRIVATE 的请求/应答头）
//    请求 pInputData = RKG_QAI_PRIV_HDR（Type、Type = DEV_QUERY 时的 QueryType）；应答 pOutputData = RKG_QAI_PRIV_HDR +
//    PayloadSize 字节载荷：Type = VERSION → struct rkgpu_qai_version（176 B，= RKG_QAI_VERSION_OUT：struct rkgpu_version 加
//    适配器的硬件事实与 LUID；载荷空间不足时回前 168 或 152 字节，见 RkgpuQaiVersionBytes）；DEVICE_INFO →
//    struct rkgpu_device_info（176 B）；DEV_QUERY → QueryType = RKGPU_PANTHOR_DEV_QUERY_* 对应的 gpu_info / csif_info /
//    timestamp_info / group_priorities_info。实现在 qai.c。
//    适配器标识块 rkgpu_wddm_ident（旧名）= 本结构：适配器标识由 RKG_QAI_PRIV_HDR 承载。
// =====================================================================================================================

#define RKG_QAI_PRIV_MAGIC   'QKGR'          // 4 字节魔数（MSVC/clang 多字符常量值 = 0x514B4752）
#define RKG_QAI_PRIV_VERSION 1
// Type 取值：
#define RKG_QAI_VERSION        1   // 出：RKG_QAI_VERSION_OUT（rkgpu_version 加 GPU 号、核掩码与适配器 LUID，rk3588gpu_uapi.h 第 5 节）
#define RKG_QAI_DEVICE_INFO    2   // 出：引擎/槽/AS/BO/复位计数等（同 rkgpu_device_info）
#define RKG_QAI_DEV_QUERY      3   // 入：{QueryType}；出：紧随其后的数据区（GPU_INFO/CSIF/TIMESTAMP/GROUP_PRIORITIES）

#pragma pack(push, 4)
typedef struct _RKG_QAI_PRIV_HDR {
  uint32_t          Magic;          // RKG_QAI_PRIV_MAGIC
  uint16_t          Version;        // RKG_QAI_PRIV_VERSION
  uint16_t          Type;           // RKG_QAI_*
  uint32_t          QueryType;      // Type = DEV_QUERY 时有效（RKGPU_PANTHOR_DEV_QUERY_*）
  uint32_t          PayloadSize;    // 头部之后的有效字节
  uint32_t          Reserved;
} RKG_QAI_PRIV_HDR;                 // 20 B，payload 紧跟
#pragma pack(pop)

typedef RKG_QAI_PRIV_HDR       rkgpu_wddm_ident;      // 旧名（UMDRIVERPRIVATE 返回的标识块）= 本结构
typedef struct rkgpu_qai_version RKG_QAI_VERSION_OUT; // struct rkgpu_version（152 B）+ struct rkgpu_adapter_hw（16 B）+ LUID（8 B）

RKGPU_W_STATIC_ASSERT(sizeof(RKG_QAI_PRIV_HDR) == 20, "RKG_QAI_PRIV_HDR must be 20 bytes");
RKGPU_W_STATIC_ASSERT(RKG_QAI_PRIV_MAGIC == 0x514B4752, "'QKGR' multi-char value");

// ABI 3 起有：UMDRIVERPRIVATE 应答里载荷的偏移 = 头紧跟（20，不是 8 对齐的 24）；工具按它取载荷
#define RKG_QAI_PRIV_PAYLOAD_OFFSET 20u
RKGPU_W_STATIC_ASSERT(RKG_QAI_PRIV_PAYLOAD_OFFSET == sizeof(RKG_QAI_PRIV_HDR), "payload follows the 20-byte header");

// VERSION 子类型的三种载荷长度与各段在载荷里的偏移（结构在 rk3588gpu_uapi.h，本头不 include 它，大小在 qai.c 与
// uapi.h 里断言）。长度按调用方给的载荷空间协商：空间不小于 176 回整个 struct rkgpu_qai_version，不小于 168 回到硬件
// 事实为止，不小于 152 只回 struct rkgpu_version（只认 152 或 168 字节的旧用户态不受影响），更小返回 0（驱动返回
// STATUS_BUFFER_TOO_SMALL）。
#define RKG_QAI_VERSION_BYTES_V1    152u   // struct rkgpu_version
#define RKG_QAI_VERSION_BYTES_HW    168u   // 到 struct rkgpu_adapter_hw 为止
#define RKG_QAI_VERSION_BYTES       176u   // struct rkgpu_qai_version（含适配器 LUID）
#define RKG_QAI_VERSION_HW_OFFSET   152u   // struct rkgpu_adapter_hw 在载荷里的偏移（应答缓冲里 = 20 + 152 = 172）
#define RKG_QAI_VERSION_LUID_OFFSET 168u   // luid_low 在载荷里的偏移（应答缓冲里 = 20 + 168 = 188；luid_high 在其后 4 字节）

static __inline uint32_t
RkgpuQaiVersionBytes (uint32_t Room)
{
  if (Room >= RKG_QAI_VERSION_BYTES) {
    return RKG_QAI_VERSION_BYTES;
  }
  if (Room >= RKG_QAI_VERSION_BYTES_HW) {
    return RKG_QAI_VERSION_BYTES_HW;
  }
  return (Room >= RKG_QAI_VERSION_BYTES_V1) ? RKG_QAI_VERSION_BYTES_V1 : 0u;
}

// =====================================================================================================================
// 8. 分配私有数据（CreateAllocation2 的 pPrivateDriverData）
// =====================================================================================================================

#define RKG_ALLOC_PRIV_MAGIC    'AKGR'       // = 0x414B4752
#define RKG_ALLOC_PRIV_VERSION  1
// Flags（uint16_t）：
#define RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE 0x0001   // UMD 不会 Lock2（≈ 第 1 段 BO NO_MMAP）
#define RKG_ALLOC_PRIV_F_EXCLUSIVE      0x0002   // exclusive VM（≈ panthor exclusive_vm_id）
#define RKG_ALLOC_PRIV_F_UNCACHED       0x0004   // GPU 侧 UNCACHED（AttrIdx0+外部共享）；缺省 0 = GPU 缓存但 CPU WC
// 可扫描内存段两位
#define RKG_ALLOC_PRIV_F_SCANOUT        0x0008   // 主表面候选（UMD 置）：只放第 2 段，扫描控制器按物理地址读
#define RKG_ALLOC_PRIV_F_SCANOUT_TEST   0x0010   // 第一次实验的测试分配（kmtprobe 置）：KMD 打 AccessedPhysically 与
                                                 // ExplicitResidencyNotification，逼出第 2 段的连续分配
// 可显示表面候选（UMD 置）：首选第 1 段，读写段集合加第 2 段
#define RKG_ALLOC_PRIV_F_DISPLAYABLE    0x0020   // 翻页模型交换链的缓冲（MISC_DISPLAYABLE_SURFACE）：首选段 1，
                                                 // 读/写段集合为第 1 段 | 第 2 段（0x3），VidMm 为直接翻转钉住时搬进第 2 段
#define RKG_ALLOC_PRIV_F_HISTORY_BUFFER 0x0040   // 历史缓冲（UMD 置）：KMD 报 HistoryBuffer 与 CpuVisible、只放第 1 段、
                                                 // GPU 侧不缓存。不能与 F_SCANOUT、F_SCANOUT_TEST、F_DISPLAYABLE、
                                                 // F_NO_CPU_VISIBLE 同置，也不能建成资源共享（规则见 perf-data/reference.md）
// 共享后备存储（DXGK_FEATURE_SHARE_BACKING_STORE_WITH_KMD）：UMD 置这一位，内核驱动判定通过后置
// DXGK_ALLOCATIONINFO.Flags2.ShareBackingStoreWithKmd，系统随后把后备存储的系统空间视图交给 SetAllocationBackingStore。
// 只接受光圈段（段集合 0x1）的共享分配，且不能与主表面、扫描测试、可显示候选或已有系统内存同用。
#define RKG_ALLOC_PRIV_F_SHARE_KMD      0x0080
// CPU 可缓存的映射（UMD 置）：这块分配的 CPU 映射要是可缓存内存而不是写合并，KMD 据它在光圈段分配上报
// DXGK_ALLOCATIONINFO.FlagsWddm2.Cached（判定见下面的 RkgAllocCachedFlag）。用户态另按目标 BO 标志
// RKGPU_CAP_BO_WB_MMAP 判断内核接不接受这一位：报了这一位而内核不设该能力位的旧驱动会忽略它，映射仍是写合并。
// 一致性由用户态在映射边界请内核按地址做（Escape 0xE12，见 rk3588gpu_uapi.h 的 7.2 节）：WDK 的 Cached 一节只写
// 非一致段上由 VidMm 在"适当的时候"清处理器缓存，常驻的光圈段映射没有那个时机，所以内核另给一条按地址维护的入口。
// 用户态要同时看到 RKGPU_CAP_BO_WB_MMAP 与 RKGPU_CAP_BO_CPU_SYNC 才报带 HOST_CACHED 的内存类型。
#define RKG_ALLOC_PRIV_F_CPU_CACHED     0x0100
// 报 Cached 的分配只允许光圈段（位号 = 段号 - 1，见 alloc.c 的 RKG_ALLOC_SEGMENT_SET）
#define RKG_ALLOC_CACHED_SEG_SET        0x00000001u

#pragma pack(push, 8)
typedef struct _RKG_ALLOC_PRIV {
  uint32_t          Magic;                 // RKG_ALLOC_PRIV_MAGIC
  uint16_t          Version;               // RKG_ALLOC_PRIV_VERSION
  uint16_t          Flags;                 // RKG_ALLOC_PRIV_F_*
  uint32_t          BoFlags;               // 第 1 段 RKGPU_PANTHOR_BO_* 原样（诊断/兼容；KMD 只读不强制）
  uint64_t          ExclusiveVmSeq;        // F_EXCLUSIVE 时 = UMD 知道的进程 VM 代号；0 = 不独占
  uint64_t          Label;                 // UMD 侧标签指针值（仅诊断显示用，KMD 一律不解引用）
} RKG_ALLOC_PRIV;                           // 32 B
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(RKG_ALLOC_PRIV) == 32, "RKG_ALLOC_PRIV must be 32 bytes");
RKGPU_W_STATIC_ASSERT(RKG_ALLOC_PRIV_MAGIC == 0x414B4752, "'AKGR' multi-char value");

// 建分配时 FlagsWddm2.Cached 的取值：私有标志带 F_CPU_CACHED 且下面四条同时成立时报 1，其余一律报 0
// （分配照建，CPU 映射仍是写合并）：
//   * 段集合恰是光圈段（RKG_ALLOC_CACHED_SEG_SET）：dxgmms2 只让 Cached 的分配支持光圈段（适配器另须没有
//     一致的光圈段，本平台的段 1 就是这种非一致光圈段）；
//   * 不是主表面、不是扫描测试分配、不是可显示候选：WDK 要求主表面不报 Cached，后两类的段集合本来就不含光圈段；
//   * 不是历史缓冲、不是标准分配：这两类的 FlagsWddm2 各有定值（历史缓冲恰是 HistoryBuffer | CpuVisible）；
//   * 私有标志不带 F_UNCACHED：GPU 侧不缓存的分配不需要 CPU 缓存。
// 一致性由 VidMm 负责：WDK 的 Cached 一节写明缓存分配用在非一致段上时，视频内存管理器在适当的时候把内容从处理器
// 缓存里清出去 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/
// ns-d3dkmddi-_dxgk_allocationinfoflags_wddm2_0.md:71、:75]。主机单测与 alloc.c 编同一份。
static __inline uint32_t
RkgAllocCachedFlag (uint32_t PrivFlags, uint32_t SegSet, uint32_t Primary, uint32_t Test, uint32_t Displayable,
                    uint32_t History, uint32_t Std)
{
  if ((PrivFlags & RKG_ALLOC_PRIV_F_CPU_CACHED) == 0u || SegSet != RKG_ALLOC_CACHED_SEG_SET) {
    return 0u;
  }
  if (Primary != 0u || Test != 0u || Displayable != 0u || History != 0u || Std != 0u) {
    return 0u;
  }
  return ((PrivFlags & RKG_ALLOC_PRIV_F_UNCACHED) != 0u) ? 0u : 1u;
}

// =====================================================================================================================
// 9. 上下文私有数据（CreateContext(Virtual).pPrivateDriverData = 组参数）
// =====================================================================================================================

#define RKG_CTX_PRIV_MAGIC    'XKGR'         // = 0x584B4752
#define RKG_CTX_PRIV_VERSION  1
// GroupPriority（uint8_t）：与第 1 段 RKGPU_PANTHOR_GROUP_PRIORITY_* 同值
#define RKG_CTX_PRIO_LOW      0
#define RKG_CTX_PRIO_MEDIUM   1
#define RKG_CTX_PRIO_HIGH     2                      // HIGH 需 SeIncreaseBasePriorityPrivilege；REALTIME → STATUS_ACCESS_DENIED（EACCES）

#pragma pack(push, 8)
typedef struct _RKG_CTX_QUEUE_PRIV {
  uint8_t           Priority;          // 0..15
  uint8_t           Reserved[3];
  uint32_t          RingSize;          // 4 KiB..64 KiB，2 的幂
} RKG_CTX_QUEUE_PRIV;                  // 8 B

typedef struct _RKG_CTX_PRIV {
  uint32_t          Magic;             // RKG_CTX_PRIV_MAGIC
  uint16_t          Version;           // RKG_CTX_PRIV_VERSION
  uint16_t          Flags;             // UMD 恒 0。bit0 不表示"系统上下文"：系统上下文一律用
                                      // DXGKARG_CREATECONTEXT.Flags.SystemContext 识别
  uint8_t           GroupPriority;     // RKG_CTX_PRIO_*
  uint8_t           MaxCompute;        // 每类 endpoint 最大核数（popcount(mask) >= max_*）
  uint8_t           MaxFragment;
  uint8_t           MaxTiler;
  uint8_t           QueueCount;        // 1..min(8, cs_slot_count)
  uint8_t           Reserved[3];
  uint64_t          ComputeMask;       // ⊆ shader_present
  uint64_t          FragmentMask;      // ⊆ shader_present
  uint64_t          TilerMask;         // ⊆ tiler_present（低 32 位写 AllowOther，见 group.c）
  RKG_CTX_QUEUE_PRIV Queues[8];
} RKG_CTX_PRIV;                         // 104 B
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(RKG_CTX_QUEUE_PRIV) == 8, "RKG_CTX_QUEUE_PRIV must be 8 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_CTX_PRIV) == 104, "RKG_CTX_PRIV must be 104 bytes");
RKGPU_W_STATIC_ASSERT(RKG_CTX_PRIV_MAGIC == 0x584B4752, "'XKGR' multi-char value");

// =====================================================================================================================
// 10. 提交私有数据（SubmitCommand(Virtual) 的 pPrivateDriverData = 子队列提交数组）
// =====================================================================================================================

#define RKG_SUB_PRIV_MAGIC    'SKGR'         // = 0x534B4752
#define RKG_SUB_PRIV_VERSION  1
// Flags（uint16_t）：bit0 = 空流同步点（等价第 1 段 stream_size = 0 的空作业）
//                 bit1 = 这次提交的队列流是内核写的呈现记录（不只是用户态交的流）：DMA 私有数据里看过这个位，
//                        提交路径把包交给 RkgWddmSubmit 而在环上执行，其余 Present 包照旧按空包完成
#define RKG_SUB_F_EMPTY_SYNC   0x0001
#define RKG_SUB_F_PRESENT_BLT  0x0002

#pragma pack(push, 8)
typedef struct _RKG_SUB_QUEUE {
  uint8_t           QueueIndex;        // < CreateContext 的 QueueCount
  uint8_t           Reserved[3];
  uint32_t          LatestFlush;       // cache flush id；bit24..30 必须 0。0 = 内核在收下提交时读 LATEST_FLUSH 代取
  uint64_t          StreamAddr;        // CS 流 GPU VA（进程地址空间；通常 = DmaBufferVirtualAddress）
  uint32_t          StreamSize;        // 字节；0 且 Flags.bit0=1 → 空流
  uint32_t          Reserved2;
  uint64_t          FenceGpuVa;        // 用户态填 0。内核不按这两个字段写栅栏，非 0 时记一行 W 后忽略（有组队列的
  uint64_t          FenceValue;        // 呈现栅栏由 SignalMonitoredFence 在命令流末尾追加写值指令）
} RKG_SUB_QUEUE;                        // 40 B

typedef struct _RKG_SUB_PRIV {
  uint32_t          Magic;             // RKG_SUB_PRIV_MAGIC
  uint16_t          Version;           // RKG_SUB_PRIV_VERSION
  uint16_t          Flags;             // RKG_SUB_F_*
  uint32_t          QueueCount;        // 1..8：一次 SubmitCommand 携带的子队列提交数组
  RKG_SUB_QUEUE     Queues[8];
} RKG_SUB_PRIV;                         // 336 B（8 队列 × 40 B + 16 B 头）
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(RKG_SUB_QUEUE) == 40, "RKG_SUB_QUEUE must be 40 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_SUB_PRIV) == 336, "RKG_SUB_PRIV is 16 + 8*40 = 336 bytes");
RKGPU_W_STATIC_ASSERT(RKG_SUB_PRIV_MAGIC == 0x534B4752, "'SKGR' multi-char value");

// =====================================================================================================================
// 10.1 呈现 GPU 拷贝的参数块（内核写给用户态的拷贝程序）
// =====================================================================================================================
// 内核在 Present 的 DMA 缓冲里写这块，紧跟着 MOV48 / MOV32 / CALL 三条指令调用户的模板流；模板流按这块取源与目的。
// 每个子矩形一块，地址是矩形左上角像素的 GPU VA（已按矩形起点偏移）。DMA 缓冲在应用的地址空间里，模板流与
// 目的、源都在同一进程，所以写的是 GPU VA，不是物理地址。
#pragma pack(push, 8)
typedef struct _RKG_PRESENT_BLT_PARAMS {
  uint64_t SrcVa;          //  0 源矩形左上角像素的 GPU VA
  uint64_t DstVa;          //  8 目的矩形左上角像素的 GPU VA
  uint32_t SrcPitch;       // 16 源行距（字节）
  uint32_t DstPitch;       // 20 目的行距（字节）
  uint32_t Width;          // 24 矩形宽（像素）
  uint32_t Height;         // 28 矩形高（像素）
  uint32_t GroupCountX;    // 32 工作组数 X = ceil(Width / (4 × GroupSize))，一个调用拷 4 个像素
  uint32_t GroupCountY;    // 36 工作组数 Y = Height，一个工作组一行
  uint32_t GroupCountZ;    // 40 恒 1
  uint32_t GroupSize;      // 44 每个工作组的调用数（与登记的 RKG_PRESENT_BLT_REG 一致）
  uint64_t Reserved[2];    // 48 0
} RKG_PRESENT_BLT_PARAMS;  // 64 B
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(RKG_PRESENT_BLT_PARAMS) == 64, "RKG_PRESENT_BLT_PARAMS must be 64 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_PRESENT_BLT_PARAMS, SrcPitch) == 16, "params.SrcPitch at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_PRESENT_BLT_PARAMS, GroupCountX) == 32, "params.GroupCountX at 32");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_PRESENT_BLT_PARAMS, GroupSize) == 44, "params.GroupSize at 44");

// =====================================================================================================================
// 11. VA 保护位（MapGpuVirtualAddress 的 64 位 DriverProtection 位分配）
// =====================================================================================================================

#define RKG_PROT_READONLY   0x1ull   // 对应第 1 段 MAP_READONLY
#define RKG_PROT_NOEXEC     0x2ull   // 对应 MAP_NOEXEC
#define RKG_PROT_UNCACHED   0x4ull   // 对应 MAP_UNCACHED

// =====================================================================================================================
// 12. 0xE02 PT_WALK：遍历一个 GPU VA 的进程页表。管理级 + Level 0、第 0 段风格（入 rkgpu_pt_walk_in，出 rkgpu_pt_walk_out，
//     出 args_size = 写出字节数）。必须带 hDevice：遍历的是"创建该 hDevice 的进程"的地址空间（CreateDevice.hKmdProcess）。
//     用途：核对 DXGK_PTE 地址字段的单位（字节地址）、预留区上级项是否指向 KMD 叶表、叶描述符的 AttrIdx（缓存属性）。
//     描述符是 LPAE 原值，属性位由工具解码（mcupt.h 的位定义）；table_pa/desc 下标 0 = 根（WDDM Level 3）… 3 = 叶（Level 0）。
// =====================================================================================================================

#define RKGPU_PT_WALK_LEVELS        4u
#define RKGPU_PT_WALK_AS_NONE       0xFFFFFFFFu  // as_id：该进程 VM 不占 AS（= 内核侧 AS 号 −1 按 uint32 截断，语义同 RKG_VM.AsId = −1）
// flags（出）
#define RKGPU_PT_WALK_F_ROOT        0x00000001u  // 有根表 PA 可走（SetRootPageTable 记下的，或 F_ROOT_OBSERVED 时的观察值；都没有则不走表）
#define RKGPU_PT_WALK_F_IN_RESV     0x00000002u  // va 落在本进程预留区
#define RKGPU_PT_WALK_F_KMD_LEAF    0x00000004u  // 走到的叶表 = 本进程管这段的 KMD 叶表（上级预留项的改写已生效）
#define RKGPU_PT_WALK_F_LINKED      0x00000008u  // 进程"已链接"状态位（上级预留项改写成功时置位、NotifyEviction 时清位）
#define RKGPU_PT_WALK_F_AS_BOUND    0x00000010u  // 该进程 VM 当前占 AS（as_id 有效）
#define RKGPU_PT_WALK_F_READ_FAIL   0x00000020u  // 某一级表读失败（levels 之后的项无效）
#define RKGPU_PT_WALK_F_MAPPED      0x00000040u  // 叶描述符有效（out_pa 有效）
#define RKGPU_PT_WALK_F_ROOT_OBSERVED 0x00000080u // root_pa 不是 SetRootPageTable 给的，而是该进程根级（Level 3）UPDATE_PAGE_TABLE 时
                                                  // 观察到的表 PA（没有 SetRootPageTable 时使用；普通进程通常如此）
#define RKGPU_PT_WALK_F_KMD_L1      0x00000100u  // 走表第 2 步（WDDM Level 2，desc[1]）的项指向本进程自管的 KMD level-1 表
                                                  // （预留区经它链接；va 在预留区时才有意义。期望：lvl 2 idx 0 → KMD L1）

#pragma pack(push, 8)
typedef struct rkgpu_pt_walk_in {
  uint64_t          va;                         //  0 GPU VA（hDevice 所属进程的地址空间）
  uint32_t          flags;                      //  8 0（保留，非 0 返回 EINVAL）
  uint32_t          reserved;                   // 12 0
} rkgpu_pt_walk_in;                             // 16

typedef struct rkgpu_pt_walk_out {
  uint64_t          va;                         //   0 回显入参 va
  uint64_t          root_pa;                    //   8 根表 PA（0 = 未知）
  uint64_t          resv_start;                 //  16 本进程预留区起点（resv_size = 0 时无预留）
  uint64_t          resv_size;                  //  24
  uint64_t          table_pa[RKGPU_PT_WALK_LEVELS]; //  32 第 i 步读的表 PA（[0] 根 … [3] 叶表）
  uint64_t          desc[RKGPU_PT_WALK_LEVELS];     //  64 第 i 步读到的描述符原值
  uint64_t          kmd_leaf_pa;                //  96 va 在预留区时：本进程管这 2 MiB 的 KMD 叶表 PA（期望 = desc[2] 指向的表）
  uint64_t          kmd_leaf_pte;               // 104 va 在预留区时：KMD 叶表里该页的描述符原值（KMD 直接读自己的叶表，不经走表；
                                                //     根表未知、走不到叶级时也有值；核对内核对象映射与叶描述符的 AttrIdx 时读它）
  uint64_t          out_pa;                     // 112 叶描述符有效时的输出 PA（含页内偏移）
  uint32_t          levels;                     // 120 实际读到的级数（0..4）
  uint32_t          flags;                      // 124 RKGPU_PT_WALK_F_*
  uint32_t          as_id;                      // 128 VM 占的 AS 号（RKGPU_PT_WALK_AS_NONE = 不占；有值时 flags 带 F_AS_BOUND）
  uint32_t          root_entries;               // 132 SetRootPageTable 的 NumEntries（F_ROOT_OBSERVED 时为 0）
  uint32_t          linked_mask;                // 136 "已链接"位图快照：bit i = 预留区第 i 个 2 MiB 段的上级项已改写为 KMD 叶表描述符
  uint32_t          as_active_cnt;              // 140 该 VM 在 CSG 槽上的组数（> 0 = 已绑且在用；0 且 as_id 有效 = 在 AS LRU 里）
                                                //     占用原 reserved 字段，偏移/大小不变
} rkgpu_pt_walk_out;                            // 144
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_pt_walk_in) == 16, "rkgpu_pt_walk_in");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_pt_walk_out, table_pa) == 32, "pt_walk_out.table_pa");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_pt_walk_out, levels) == 120, "pt_walk_out.levels");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_pt_walk_out, as_id) == 128, "pt_walk_out.as_id");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_pt_walk_out, as_active_cnt) == 140, "pt_walk_out.as_active_cnt");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_pt_walk_out) == 144, "rkgpu_pt_walk_out");

// =====================================================================================================================
// 13. 分配私有数据 Version 2：带请求尺寸
//     DXGK_ALLOCATIONINFO.Size 是 KMD 的出参（d3dkmddi.h 的 DXGK_ALLOCATIONINFO.Size："out: Allocation size"），UMD 侧
//     D3DDDI_ALLOCATIONINFO2 也没有尺寸字段，请求尺寸只能经每分配私有数据传入。§8 的 RKG_ALLOC_PRIV（32 B，Version 1）
//     没有尺寸字段；Version 2 = §8 结构 + Size/Alignment，§8 布局不变、ABI 版本不变。KMD 只接受 Version 2（Version 1 无尺寸可取 → STATUS_INVALID_PARAMETER）。
// =====================================================================================================================

#define RKG_ALLOC_PRIV_VERSION_2  2              // Base.Version 取此值时私有数据 = RKG_ALLOC_PRIV2（48 B）

#pragma pack(push, 8)
typedef struct _RKG_ALLOC_PRIV2 {
  RKG_ALLOC_PRIV    Base;                  //  0 Magic = RKG_ALLOC_PRIV_MAGIC、Version = RKG_ALLOC_PRIV_VERSION_2，其余字段语义同 §8
  uint64_t          Size;                  // 32 请求字节数（> 0；KMD 按 4 KiB 向上取整后返回 DXGK_ALLOCATIONINFO.Size）
  uint32_t          Alignment;             // 40 0 = 4 KiB；否则 2 的幂、>= 4 KiB（返回 DXGK_ALLOCATIONINFO.Alignment）
  uint32_t          Reserved;              // 44 0
} RKG_ALLOC_PRIV2;                          // 48 B
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(RKG_ALLOC_PRIV2) == 48, "RKG_ALLOC_PRIV2 must be 48 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_ALLOC_PRIV2, Size) == 32, "RKG_ALLOC_PRIV2.Size at 32");

// =====================================================================================================================
// 14. ENGINE_CTL（0xCC0）的诊断注入子操作。
//     rk3588gpu_uapi.h 的 RKGPU_ENGINE_OP_* 到 RESET(3) 为止，这里续 4。用途：在开发板上触发内部复位交给 TDR 的路径
//     （WDDM 下驱动不自行复位，标记引擎 faulted、停报完成，交 TDR）：
//     kmtsmoke 提交后注入原因 1（ping timeout）→ 引擎 Faulted、fence 不推进 → TdrDelay 后 VidSch TDR →
//     ResetFromTimeout 以 FaultReason 作为复位原因（PING_TIMEOUT 一类不发 TERMINATE）。
//     参数（struct rkgpu_engine_ctl，入出同一块）：入 reason = RKGPU_RESET_PING_TIMEOUT..RKGPU_RESET_MCU_FAULT(1..6)、
//     flags = 0；出 reason 回显注入值、engine_state/hw_state/elapsed_us 同其它子操作。管理级 + Level 2 已由码表
//    （RKGPU_ESCF_ADMIN|RKGPU_ESCF_LEVEL2）在 Escape 分发层核过；内核实现在 escape.c（engine.c 的 RkgIo_ENGINE_CTL 不认 4）。
// =====================================================================================================================

#define RKGPU_ENGINE_OP_FAULT_INJECT  4u   // 诊断注入：只调 RkgResetRequest(reason)——置 Faulted、停报完成，等 VidSch TDR

// =====================================================================================================================
// 15. 资源级私有数据 RKG_SURF_PRIV：共享 / 主表面资源挂在
//     D3DDDICB_ALLOCATE.hResource（= hRTResource）上时，随建分配请求交给 dxgkrnl 的表面描述；OpenResource 时由运行时
//     交还给打开方 UMD 的 D3D10DDIARG_OPENRESOURCE.pPrivateDriverData [推断：微软文档称该字段为资源的私有数据；
//     D3DKMT 层仅验证过分配级私有数据的回程，kmtsmoke 不带资源级私有数据]。
//     dxgkrnl 只透传、不解码；KMD 在 CreateAllocation 里读它（RkgAllocNoteSurf，alloc.c），把布局与表面描述记进分配记录。
//     两种布局都按不可信输入核（魔数 / 版本 / 宽高 / 单 mip / array 元素数 / 无 MSAA / 格式 / 行距 / 分配大小），
//     口径见 driver/surfdesc.h 的 RkgSurfValidate：线性（Modifier = RKG_SURF_MOD_LINEAR = 0）按 Pitch × Height ≤ 分配大小与
//     Pitch ≥ 一行字节核，不核对齐；创建方按 RKG_SURF_PITCH_ALIGN 对齐行距（见下）；AFBC（RKG_SURF_MOD_AFBC）按 panfrost 的
//     16×16 | YTR | SPARSE 布局核，Pitch = ⌈宽 ÷ 16⌉ × 64 B、分配大小不小于 AFBC 总长（公式见 surfdesc.h）。
//     Flags 的 bit0 置位时是立体主表面：两个全尺寸视图放在一个分配里，ArraySize = 2，偏移 44 的格子是右视图相对
//     分配起点的字节偏移 RightOffset；非立体时 Flags 与 RightOffset 都为 0、ArraySize = 1。版本与 56 字节布局不变，
//     偏移 44 同时保留旧名 Reserved 作编译兼容（新代码一律用 RightOffset）。
//     无位域、无 enum。
// =====================================================================================================================

#define RKG_SURF_PRIV_MAGIC     'TKGR'       // = 0x544B4752
#define RKG_SURF_PRIV_VERSION   1
#define RKG_SURF_PRIV_F_STEREO  0x1u         // Flags bit0：立体主表面（两个全尺寸视图）

// 资源级私有数据的布局修饰符：线性（DRM_FORMAT_MOD_LINEAR）与本驱动唯一认的 ARM AFBC 修饰符
// （16×16 | YTR | SPARSE，即 DRM_FORMAT_MOD_ARM_AFBC(16x16|YTR|SPARSE)；见 docs/display/mpo/cluster-afbc/）。
// KMD 只认这两个值，其余修饰符一律拒绝并写原因（driver/surfdesc.h 的 RkgSurfValidate）。
#define RKG_SURF_MOD_LINEAR    0x0000000000000000ull
#define RKG_SURF_MOD_AFBC      0x0800000000000051ull

// 线性表面行距的两种口径（内核 RkgSurfValidate 不核对齐，只核 Pitch ≥ 宽 × 每像素字节、Pitch × Height ≤ 分配大小）：
//   创建口径：D3D10/11/9 建共享与主表面、KMD 标准分配（stdalloc.h 的 RKG_STD_PITCH_ALIGN）与显示主表面
//   （dispout_calc.c 的 RKG_DISP_PRIMARY_PITCH_ALIGN）按它对齐行距；
//   导入下限：D3D12 资源与 PanVK 导出带描述块的共享表面按它对齐（mesa pan_wddm_shared_desc.h 的
//   PAN_WDDM_SHARED_PITCH_ALIGN），各导入路径按它或创建口径核对，见那份头的说明。
#define RKG_SURF_PITCH_ALIGN         256u
#define RKG_SURF_IMPORT_PITCH_ALIGN  64u

#pragma pack(push, 8)
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable:4201)           // MSVC 把匿名 union 当非标准扩展；这里用它保留旧字段名的编译兼容
#endif
typedef struct _RKG_SURF_PRIV {
  uint32_t          Magic;             // RKG_SURF_PRIV_MAGIC
  uint16_t          Version;           // RKG_SURF_PRIV_VERSION
  uint16_t          Flags;             // bit0 = RKG_SURF_PRIV_F_STEREO，其余位为 0
  uint32_t          Width;             // 像素
  uint32_t          Height;            // 像素
  uint32_t          Pitch;             // 字节：线性 = 行距（D3D10/11/9 创建方按 RKG_SURF_PITCH_ALIGN，带描述块的
                                       //   D3D12/PanVK 导出按 RKG_SURF_IMPORT_PITCH_ALIGN）；AFBC = Wb × 64（1366 宽为 5504）
  uint32_t          Format;            // DXGI_FORMAT 原值（UMD 侧枚举，双方同一 WDK 头）
  uint32_t          BindFlags;         // D3D10_DDI_BIND_* 原值（打开方还原 templat 用）
  uint32_t          MiscFlags;         // D3D10_DDI_RESOURCE_MISC_* 原值（诊断用）
  uint32_t          MipLevels;         // 恒 1（>1 时创建方不走共享分流）
  uint32_t          ArraySize;         // 非立体恒 1；立体恒 2
  uint32_t          SampleCount;       // 恒 1
  union {
    uint32_t        RightOffset;       // 立体位置位时是右视图的字节偏移，否则为 0
    uint32_t        Reserved;          // RightOffset 的旧名：同一格，非立体时同样要求为 0
  };
  uint64_t          Modifier;          // RKG_SURF_MOD_LINEAR（0）或 RKG_SURF_MOD_AFBC（0x0800000000000051）
} RKG_SURF_PRIV;                         // 56 B
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(RKG_SURF_PRIV) == 56, "RKG_SURF_PRIV is 4 + 2 + 2 + 10*4 + 8 = 56 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_SURF_PRIV, Width) == 8, "RKG_SURF_PRIV.Width at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_SURF_PRIV, Pitch) == 16, "RKG_SURF_PRIV.Pitch at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_SURF_PRIV, Format) == 20, "RKG_SURF_PRIV.Format at 20");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_SURF_PRIV, MipLevels) == 32, "RKG_SURF_PRIV.MipLevels at 32");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_SURF_PRIV, RightOffset) == 44, "RKG_SURF_PRIV.RightOffset at 44");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_SURF_PRIV, Modifier) == 48, "RKG_SURF_PRIV.Modifier at 48");
RKGPU_W_STATIC_ASSERT(RKG_SURF_PRIV_MAGIC == 0x544B4752, "'TKGR' multi-char value");
RKGPU_W_STATIC_ASSERT((RKG_SURF_PITCH_ALIGN % RKG_SURF_IMPORT_PITCH_ALIGN) == 0, "the creation pitch passes the import pitch check");

// 17. ENGINE_CTL（0xCC0）的测试子操作 op 5。
//     编号接在 §14 的 RKGPU_ENGINE_OP_FAULT_INJECT（4）之后。kmtsmoke -FatalPreempt 用它使"CS 致命错误与挂起同时发生"
//     稳定复现：设置后，调度线程读到的下一个 CS 致命错误先不处理（事件位保持未确认），最多推迟这么多毫秒；
//     推迟期间这个 CSG 进入挂起等待时，等待结束后由挂起检查（RkgErSuspendPlan）按致命错误处理。一次性，只推迟
//     这一个组的这一次事件；到时还没遇挂起就按原路径处理，不让肇事组一直占槽。设备停止、整卡复位时清掉。
//     入参（struct rkgpu_engine_ctl，入出同一块）：timeout_ms = 推迟毫秒数（1..500，超范围返回 STATUS_INVALID_PARAMETER，
//     不走 §5 的 RKGPU_ESC_ENGINE_CTL_MAX_MS 夹取）、flags = 0；出参 engine_state / hw_state / elapsed_us 同其它子操作。
//     闸门与 op 4 相同：管理级 + Level 2 由码表（0xCC0）在分发层核过，引擎须 READY；实现在 escape.c → group.c。
// =====================================================================================================================

#define RKGPU_ENGINE_OP_DEFER_FATAL  5u   // 测试钩子：推迟调度线程读到的下一个 CS 致命错误的处理（一次性）
#define RKGPU_ENGINE_DEFER_MS_MIN    1u   // timeout_ms 下限
#define RKGPU_ENGINE_DEFER_MS_MAX    500u // timeout_ms 上限（要小于 TdrDelay 2 s：到时处理必须赶在 VidSch TDR 前）

// =====================================================================================================================
// 18. 硬件队列私有数据（CreateHwQueue 的 pPrivateDriverData；kmtsmoke -hwqueue
//     按它填）。硬件上下文的私有数据沿用建上下文的 RKG_CTX_PRIV（§9），不在这里重复。
//     长度 0 = 没有私有数据，按缺省（优先级 0、环 64 KiB）建；0 < 长度 < sizeof(RKG_HWQ_PRIV) 拒绝；
//     长度够时核 Magic / Version / Flags / Priority / RingSize，超长取前缀（hwq_calc.c 的 RkgHwQueuePrivPlan）。
// =====================================================================================================================

#define RKG_HWQ_PRIV_MAGIC    'HKGR'       // = 0x484B4752（§9 上下文 'XKGR'、§10 提交 'SKGR' 的同族写法）
#define RKG_HWQ_PRIV_VERSION  1

#pragma pack(push, 8)
typedef struct _RKG_HWQ_PRIV {
  uint32_t          Magic;             // RKG_HWQ_PRIV_MAGIC
  uint16_t          Version;           // RKG_HWQ_PRIV_VERSION
  uint16_t          Flags;             // 恒 0（保留）
  uint8_t           Priority;          // 0..15（CSF_MAX_QUEUE_PRIO；组内 CS 的优先级，组的固件优先级另算）
  uint8_t           Reserved[3];
  uint32_t          RingSize;          // 4 KiB..64 KiB，2 的幂（规则与 §9 的 RKG_CTX_QUEUE_PRIV.RingSize 同一条）
} RKG_HWQ_PRIV;                         // 16 B
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(RKG_HWQ_PRIV) == 16, "RKG_HWQ_PRIV must be 16 bytes");
RKGPU_W_STATIC_ASSERT(RKG_HWQ_PRIV_MAGIC == 0x484B4752, "'HKGR' multi-char value");

// =====================================================================================================================
// 19. Mali 硬件性能计数器（Escape 0x815 HWC_SAMPLE；管理级 + Level 2）
//     驱动只在服务键 Parameters\HwCounters 为 1 时打开固件的性能计数器，固件把样本写进 AS0 里的环形缓冲。
//     一次 0x815：驱动请求固件采一个样本并等应答，再把环里上次取走之后的样本按产生的先后原样复制到出参。
//     出参 = rkgpu_esc_hwc_out（96 字节）后接 sample_count 个样本，每个 sample_bytes 字节。
//     固件每采一个样本就把硬件计数器清零，一个样本里的值是它与前一个样本之间的增量。环里除了本次请求的样本，
//     还可能有固件自己采的样本，同一次返回的样本相加，才是两次 0x815 之间的总量。
//     样本由 256 字节的块组成，顺序是：前端 1 块、tiler 1 块、L2 与 MMU 每个 L2 切片 1 块，着色器核心按
//     shader_present 的位号排到最高的置位位。不存在的核也占一块，内容不写。
//     每块 64 个 32 位值：[0]、[1] 是时间戳的低、高 32 位，[2] 是本块的使能掩码，[3] 保留，[4..63] 是计数器。
//     使能掩码的 bit n 管值 [4n, 4n+3]；bit1 为 0 时本块在这个样本里没有数据（核下电或没有这个核）。
//     驱动的实现在 driver/iface.c（GpuHwcEnable、GpuHwcSample），主机测试 test\hosttest_core.c 的 DIAG-HWC hw-counters 一组用同一组函数。
// =====================================================================================================================

#define RKGPU_HWC_BLOCK_VALUES   64u     // 每块的 32 位值个数（arch 10 的固定值）
#define RKGPU_HWC_BLOCK_BYTES    256u
#define RKGPU_HWC_HDR_TS_LO      0u      // 块头：时间戳低 32 位
#define RKGPU_HWC_HDR_TS_HI      1u      // 块头：时间戳高 32 位
#define RKGPU_HWC_HDR_ENABLE     2u      // 块头：本块的使能掩码
#define RKGPU_HWC_HDR_WORDS      4u      // 块头占的值个数，计数器从下标 4 开始
#define RKGPU_HWC_EN_HAS_DATA    0x2u    // 使能掩码的这一位为 1 时本块有数据
#define RKGPU_HWC_RING_MAX       32u     // 环形缓冲样本数的上限（2 的幂）
#define RKGPU_ESC_HWC_MAX_MS     100u    // 等采样应答的上限（毫秒）

// 块的类型（RkgpuHwcBlockOf 的返回值）
#define RKGPU_HWC_BLK_FE         0u      // 前端（命令流前端与迭代器）
#define RKGPU_HWC_BLK_TILER      1u
#define RKGPU_HWC_BLK_MEMSYS     2u      // L2 切片与 MMU
#define RKGPU_HWC_BLK_SHADER     3u      // 着色器核心
#define RKGPU_HWC_BLK_NONE       0xFFu   // 下标超出样本

// 0x815 的结果原因（rkgpu_esc_hwc_out.reason）
#define RKGPU_HWC_R_OK           0u      // 取到了样本（sample_count 可以为 0）
#define RKGPU_HWC_R_SWITCH_OFF   1u      // Parameters\HwCounters 不是 1
#define RKGPU_HWC_R_BAD_ARGS     2u      // 入参 flags 不是 0
#define RKGPU_HWC_R_BUSY         3u      // 2 s 内无法获得控制锁：启动、复位或电源切换正在进行
#define RKGPU_HWC_R_NOT_READY    4u      // GPU 没有上电，或固件不在运行
#define RKGPU_HWC_R_NOT_ACTIVE   5u      // 开关为 1，但最近一次固件启动没有打开计数器，原因在内核日志的 hwc: 行
#define RKGPU_HWC_R_TIMEOUT      6u      // 采样请求在时限内没有应答
#define RKGPU_HWC_R_COUNT        7u

// 样本布局的检查结果（RkgpuHwcLayout 的返回值）
#define RKGPU_HWC_L_OK           0u
#define RKGPU_HWC_L_INPUT        1u      // shader_present 或 L2 切片数为 0
#define RKGPU_HWC_L_FW_BLOCKS    2u      // 样本里有固件块（perfcnt_size 的高 16 位不为 0），本布局不覆盖
#define RKGPU_HWC_L_SIZE         3u      // 硬件部分为 0，或不是块大小的整数倍
#define RKGPU_HWC_L_MISMATCH     4u      // 块数不等于 1 + 1 + L2 切片数 + 着色器核心块数

typedef struct rkgpu_hwc_layout {
  uint32_t          sample_bytes;       // 一个样本的字节数（硬件部分）
  uint32_t          block_count;        // sample_bytes / 256
  uint32_t          memsys_count;       // = L2 切片数
  uint32_t          shader_count;       // shader_present 最高置位位的位号 + 1（含不存在的核）
  uint32_t          expected_blocks;    // 1 + 1 + memsys_count + shader_count
} rkgpu_hwc_layout;

// 一个样本的块布局。HwBytes、FwBytes 是 perfcnt_size 解出的硬件与固件部分的字节数，L2Slices = MEM_FEATURES[11:8] + 1。
// 返回 RKGPU_HWC_L_*；不是 OK 时 *L 仍填已算出的值，供日志写出。
static __inline uint32_t
RkgpuHwcLayout (uint32_t HwBytes, uint32_t FwBytes, uint64_t ShaderPresent, uint32_t L2Slices, rkgpu_hwc_layout *L)
{
  uint32_t Cores = 0u;
  uint64_t M = ShaderPresent;

  while (M != 0u) {
    Cores++;
    M >>= 1;
  }
  L->sample_bytes = HwBytes;
  L->block_count = HwBytes / RKGPU_HWC_BLOCK_BYTES;
  L->memsys_count = L2Slices;
  L->shader_count = Cores;
  L->expected_blocks = 2u + L2Slices + Cores;
  if (ShaderPresent == 0u || L2Slices == 0u) {
    return RKGPU_HWC_L_INPUT;
  }
  if (FwBytes != 0u) {
    return RKGPU_HWC_L_FW_BLOCKS;
  }
  if (HwBytes == 0u || (HwBytes % RKGPU_HWC_BLOCK_BYTES) != 0u) {
    return RKGPU_HWC_L_SIZE;
  }
  return (L->block_count == L->expected_blocks) ? RKGPU_HWC_L_OK : RKGPU_HWC_L_MISMATCH;
}

// 样本里第 Index 块的类型（RKGPU_HWC_BLK_*）与它在同类块中的序号；着色器核心的序号就是核号。
static __inline uint32_t
RkgpuHwcBlockOf (const rkgpu_hwc_layout *L, uint32_t Index, uint32_t *Instance)
{
  *Instance = 0u;
  if (Index == 0u) {
    return RKGPU_HWC_BLK_FE;
  }
  if (Index == 1u) {
    return RKGPU_HWC_BLK_TILER;
  }
  Index -= 2u;
  if (Index < L->memsys_count) {
    *Instance = Index;
    return RKGPU_HWC_BLK_MEMSYS;
  }
  Index -= L->memsys_count;
  if (Index < L->shader_count) {
    *Instance = Index;
    return RKGPU_HWC_BLK_SHADER;
  }
  return RKGPU_HWC_BLK_NONE;
}

// 每个值一位的使能图（Lo 管值 0..63，Hi 管值 64..127）换成写进 perfcnt_*_enable 的物理掩码：bit n 管值 [4n, 4n+3]，
// 四个值里有一个要就置位。算法同 Arm kbase hwcnt/mali_kbase_hwcnt_gpu.h 的 kbase_hwcnt_backend_gpu_block_map_to_physical。
static __inline uint32_t
RkgpuHwcPhysMask (uint64_t Lo, uint64_t Hi)
{
  uint32_t Phys = 0u;
  uint32_t Bit;

  for (Bit = 0u; Bit < 32u; Bit++) {
    uint64_t W = (Bit < 16u) ? Lo : Hi;

    if (((W >> ((Bit % 16u) * 4u)) & 0xFull) != 0u) {
      Phys |= 1u << Bit;
    }
  }
  return Phys;
}

// 块头里的使能掩码 Enable 是否包含第 Value 个值（返回 1 / 0）
static __inline uint32_t
RkgpuHwcValueEnabled (uint32_t Enable, uint32_t Value)
{
  return (Value < 128u && ((Enable >> (Value / 4u)) & 1u) != 0u) ? 1u : 0u;
}

// 环形缓冲配几个样本：取不超过 Max、也不超过 RingBytes / SampleBytes 的最大的 2 的幂。放不下 2 个时返回 0。
static __inline uint32_t
RkgpuHwcRingCount (uint32_t RingBytes, uint32_t SampleBytes, uint32_t Max)
{
  uint32_t Fit;
  uint32_t N = 1u;

  if (SampleBytes == 0u) {
    return 0u;
  }
  Fit = RingBytes / SampleBytes;
  if (Fit > Max) {
    Fit = Max;
  }
  while (N <= Fit / 2u) {
    N *= 2u;
  }
  return (N >= 2u) ? N : 0u;
}

// 本次复制哪些样本。Extract、Insert 是读取与写入位置，都是只增不减的 32 位计数，回绕后按无符号差计算；
// Count 是环的样本数（2 的幂），Cap 是出参还能放的样本数。保留最新的样本：返回复制个数，*First 是第一个的位置
// （环内下标 = 位置 & (Count - 1)），*Dropped 是环里已有但不复制的个数。多于 Count 的部分已被覆盖，同样计入 *Dropped。
static __inline uint32_t
RkgpuHwcRingPlan (uint32_t Extract, uint32_t Insert, uint32_t Count, uint32_t Cap, uint32_t *First, uint32_t *Dropped)
{
  uint32_t Avail = Insert - Extract;
  uint32_t N = Avail;

  if (N > Count) {
    N = Count;
  }
  if (N > Cap) {
    N = Cap;
  }
  *First = Insert - N;
  *Dropped = Avail - N;
  return N;
}

#pragma pack(push, 8)
typedef struct rkgpu_esc_hwc_in {
  uint32_t          timeout_ms;         //  0 等采样应答的毫秒数；0 或大于 RKGPU_ESC_HWC_MAX_MS 按上限
  uint32_t          flags;              //  4 恒 0
} rkgpu_esc_hwc_in;                     //  8

typedef struct rkgpu_esc_hwc_out {
  int32_t           result;             //  0 NTSTATUS：0 = 取到了样本
  uint32_t          reason;             //  4 RKGPU_HWC_R_*
  uint32_t          refusals;           //  8 驱动加载以来同一 reason 的失败次数（含本次；成功时为 0）
  uint32_t          perfcnt_size;       // 12 全局控制区 perfcnt_size 的原值
  uint32_t          sample_bytes;       // 16 每个样本的字节数
  uint32_t          ring_count;         // 20 环形缓冲的样本数
  uint32_t          sample_count;       // 24 本结构之后的样本个数，按产生的先后排列
  uint32_t          dropped;            // 28 环里已有但没有复制的样本数
  uint32_t          extract;            // 32 采样前的读取位置
  uint32_t          insert_before;      // 36 采样前固件的写入位置
  uint32_t          insert_after;       // 40 采样后固件的写入位置
  uint32_t          glb_req;            // 44 采样后的 GLB_REQ
  uint32_t          glb_ack;            // 48 采样后的 GLB_ACK
  uint32_t          perfcnt_status;     // 52 全局输出区 perfcnt_status 的原值
  uint32_t          wait_us;            // 56 写全局门铃寄存器到应答的微秒数
  uint32_t          l2_slices;          // 60 L2 切片数
  uint32_t          enable_mask;        // 64 写进四个 perfcnt_*_enable 的物理掩码
  uint32_t          reserved0;          // 68 0
  uint64_t          shader_present;     // 72
  uint64_t          ring_gva;           // 80 环形缓冲在 AS0 里的虚拟地址
  uint64_t          reserved1;          // 88 0
} rkgpu_esc_hwc_out;                    // 96
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_hwc_in) == 8, "rkgpu_esc_hwc_in");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_hwc_out) == 96, "rkgpu_esc_hwc_out");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_hwc_out, shader_present) == 72, "rkgpu_esc_hwc_out.shader_present");

// =====================================================================================================================
// 20. Escape 0xE06 GPU_CLOCK：运行中把 GPU 频率切到指定档。
//     属性的入出参大小见 §2 的码表行；入参 rkgpu_esc_gpu_clock_in（8 B），出参 rkgpu_esc_gpu_clock_out（32 B）。
//     切换走 hw.c 的 GpuClockSetRuntime：不关门控、CtlLock 等待 0、HwState 必须是 ON / FW_LOADED / FW_RUNNING。
//     因此这是操作类码：信封 status 恒为成功，切换本身的成败在 Result.Status 与 Result.Step 里（Step 0 = 成功，
//     1 = 状态或参数不允许，例如锁被占、HwState 不对、上次读回不一致后本次加载已停止调档）。
//     只给板上轮换测试用：用户在压力负载下按 198 / 594 / 750 MHz 逐档切换，判据是 AppliedMhz 与 SelAfter 读回。
// =====================================================================================================================

#pragma pack(push, 8)
typedef struct rkgpu_esc_gpu_clock_in {
  uint32_t          Mhz;                        //  0 198、297、396、594、750 之一；其它值返回 STATUS_INVALID_PARAMETER
  uint32_t          Reserved;                   //  4 必须为 0
} rkgpu_esc_gpu_clock_in;                       //  8

typedef struct rkgpu_esc_gpu_clock_out {
  rkgpu_esc_result  Result;                     //  0 Status = 切换的 NTSTATUS；Step = RKGPU_ESC_STEP_DONE/STATE；ElapsedUs
  uint32_t          AppliedMhz;                 // 16 切换后的 Dev->GpuClockMhz（750 的 CPLL 核对不过时是 594，成功时才有意义）
  uint32_t          SelAfter;                   // 20 读回的 CLKSEL_CON158（原值，不是 & 0x40FF 之后的值）
  uint32_t          DivFirst;                   // 24 1 = 先写分频，0 = 先写源（gpuclk.h GpuClkDivFirst 的结果）
  uint32_t          Reserved;                   // 28 必须为 0
} rkgpu_esc_gpu_clock_out;                      // 32
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_gpu_clock_in) == 8, "gpu_clock_in == 8");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_gpu_clock_out) == 32, "gpu_clock_out == 32");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_gpu_clock_out, AppliedMhz) == 16, "gpu_clock_out.AppliedMhz at 16");

// 复用同一块缓冲连续调用 0xE06 时，每次发送前按本函数重填。入参与出参同在偏移 32，出参（32 B）盖写入参（8 B），
// 分发层还把信封 args_size 回写成写出字节数；不重填时下一次调用被信封校验以 STATUS_INVALID_PARAMETER 拒掉
// （入参 8 与码表不符），板上只剩通道级的通用拒绝行。魔数、abi、total_size、code、user_tag 由发送方每次另填。
static __inline void
rkgpu_esc_gpu_clock_refill (void *Buf, uint32_t Mhz)
{
  rkgpu_esc_hdr          *H   = (rkgpu_esc_hdr *)Buf;
  rkgpu_esc_gpu_clock_in *In  = (rkgpu_esc_gpu_clock_in *)((uint8_t *)Buf + RKGPU_ESC_ARGS_OFFSET);

  H->args_size = (uint32_t)sizeof(*In);
  H->status = 0;
  In->Mhz = Mhz;
  In->Reserved = 0;
}

// =====================================================================================================================
// §22 CPU 事件的用途码（WDDM 3.0 的已知 Escape D3DDDI_DRIVERESCAPETYPE_CPUEVENTUSAGE，类型 2）
//   用户态以 D3DDDI_DRIVERESCAPE_CPUEVENTUSAGE 的 Usage[0] 报事件种类的位集。用户态与内核同源，改这里就是改接口；
//   本版只登记常量，没有用户态发送方（Mesa 与 D3D 用户态驱动都不发这个 Escape）。
//   组过滤与种类含义见 docs/kmd/uapi/cpu-event/design.md 的"用途码"与 reference.md。
// =====================================================================================================================

#define RKG_CPUEV_KIND_GROUP_FAULT 0x1u   // 本设备的组出现 CS_FATAL 或 CS_FAULT（按 GroupFilter 过滤）
#define RKG_CPUEV_KIND_PAGE_FAULT  0x2u   // 页错误
#define RKG_CPUEV_KIND_RESET       0x4u   // 引擎复位
#define RKG_CPUEV_KIND_DEBUG       0x8u   // CPUEV_FIRE（调试用途）
#define RKG_CPUEV_KIND_DISPLAY_CHANGE 0x10u   // 显示口接上或拔掉（目标过滤不看，按设备）
#define RKG_CPUEV_KIND_ALL         0x1Fu  // 上面五个种类位的合集；Usage[0] 里其余位是保留位，必须为 0

// 显示段与视频段的子头放在末尾包含：子头用到 §1 的常量与 §7～§18 的 magic（§18 在 §16 各节之后），两个子头之间没有依赖。
#include "rk3588gpu_wddm_disp.h"
#include "rk3588gpu_wddm_video.h"

#if defined(__cplusplus)
}
#endif
