// rk3588gpu_wddm_disp.h：第 2 段 WDDM 共享契约头的显示段：Escape 0xE03～0xE05、0xE09、0xE0E、0xE0F、0xE10 的入参与出参布局。
// 文档：KMD-DIAG-DESC、DSP-PROT-SINK、DSP-SCAN-WB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本头是 rk3588gpu_wddm.h 的子头，只经它包含：伞头在末尾、extern "C" 之内包含本头，各方仍只包含伞头。
// 本头用到伞头的定宽整数、RKGPU_W_STATIC_ASSERT / RKGPU_W_OFFSETOF、§1 常量；节号沿用伞头。
#pragma once
#if !defined(RKGPU_WDDM_H_INSIDE)
#  error "rk3588gpu_wddm_disp.h is included only through rk3588gpu_wddm.h"
#endif

// =====================================================================================================================
// 16. Escape 0xE03 DISP_STATE 的输出布局。
//     驱动未填的字段为 0；gpudiag 与虚拟显示器驱动按同一份布局读，偏移固定。计数都取累计值（64 位）：长时间运行也不回绕。
// =====================================================================================================================

// 结构版本。两版的大小（200）与偏移 0～167 的字段相同，只有 Reserved[8] 的含义不同：
//   第 1 版：Reserved 装 Present 计数（相对 Reserved[0]：[0..1] 调用总数 u64、[2..5] flip/blt/fill/other 各 u32、
//            [6..7] 被拒数 u64）；
//   第 2 版：Reserved 恒 0，Present 计数在出参末尾的追加块里。
// 只读前缀字段的调用方（虚拟显示器驱动、kmtprobe）两版都认；要读 Present 计数的调用方（gpudiag）按版本取。
#define RKGPU_DISP_STATE_VERSION_1 1u
#define RKGPU_DISP_STATE_VERSION   2u

#pragma pack(push, 8)
typedef struct rkgpu_disp_state {
  uint32_t          Size;              //   0 sizeof(rkgpu_disp_state)
  uint32_t          Version;           //   4 RKGPU_DISP_STATE_VERSION（旧驱动返回 RKGPU_DISP_STATE_VERSION_1）
  uint32_t          GpuDisplay;        //   8 注册表 GpuDisplay 原值（0/1）
  uint32_t          PortMask;          //  12 bit0 第一个口、bit1 第二个口、bit2 目标 2（DP）
  uint32_t          ConnectedMask;     //  16 同 PortMask 的位：该口报告有显示器
  uint32_t          ConnectedSeq;      //  20 连接状态序号，每次变化 +1
  uint64_t          ApertureBase;      //  24 光圈段 IOVA 基址（0 = 页表未建）
  uint64_t          ApertureSize;      //  32 光圈段长度（字节）
  uint64_t          MappedBytes;       //  40 光圈当前在映字节（MAP 累计减 UNMAP 累计）
  uint64_t          MapCount;          //  48 光圈 MAP 次数
  uint64_t          UnmapCount;        //  56 光圈 UNMAP 次数
  uint64_t          FaultCount;        //  64 页错误次数
  uint64_t          TestAllocAddr;      //  72 上一次 F_SCANOUT_TEST 分配的段内地址（字节）
  uint32_t          TestAllocSeg;      //  80 同上，段号（0 = 没有测试分配）
  uint32_t          AddrForm;          //  84 最近一次 SetVidPnSourceAddress 的地址口径（RKG_SEG_FORM_*）
  // 扫描地址在光圈内时是 IOVA，开机接管与停机交回期间是固件帧缓冲的物理地址。调用方不是管理员时驱动写 0。
  uint64_t          ScanPa[2];         //  88 每个口当前的扫描地址（0 = 未知）
  uint64_t          VsyncCount;        // 104 第一个口的垂直同步计数
  uint64_t          IsrCount;          // 112 VOP2 中断进 ISR 的次数
  uint64_t          FlipCount;         // 120 翻页指令成功次数
  uint64_t          FlipReject;        // 128 翻页被拒绝次数
  uint32_t          Mode[2][4];        // 136 每个源当前模式：宽、高、行距、DXGI_FORMAT
  // 第 2 版保留，驱动写 0（第 1 版的含义见上面的版本说明）。Present 计数、多平面翻页计数与 Gamma 状态在出参末尾的
  //   追加块里（驱动侧结构，不进本头；调用方是管理员且缓冲容得下才写，见 docs/kmd/diagnostics/diag-escapes/reference.md
  //   的 0xE03 一节）。
  uint32_t          Reserved[8];       // 168 0
} rkgpu_disp_state;                    // 200
#pragma pack(pop)

typedef rkgpu_disp_state RKGPU_DISP_STATE;   // 大写别名

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_disp_state) == 200, "rkgpu_disp_state is 200 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_state, GpuDisplay) == 8, "disp_state.GpuDisplay at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_state, ApertureBase) == 24, "disp_state.ApertureBase at 24");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_state, MappedBytes) == 40, "disp_state.MappedBytes at 40");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_state, TestAllocAddr) == 72, "disp_state.TestAllocAddr at 72");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_state, ScanPa) == 88, "disp_state.ScanPa at 88");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_state, Mode) == 136, "disp_state.Mode at 136");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_state, Reserved) == 168, "disp_state.Reserved at 168");

// =====================================================================================================================
// 16b. Escape 0xE04 DISP_LINK 的输出布局（只读，每口一组 HDMI 2.0 链路状态）。
//      驱动未填的字段为 0；gpudiag 按同一份布局读，偏移固定。
//      权限管理级 + Level 2（与 0x814 同一套属性）。出参取 Disp->Link[]、Tgt[] 与 VP 的现成状态与缓存读数，
//      不改变链路状态；除 SCDC 入口自身的 I2CM 初始化与收尾（与守护、读 EDID 同一口径）之外不写寄存器：
//      SCDC 0x01/0x20/0x21/0x40 与写/失败/重写次数都取本口链路记录里的最后缓存值，各字段的行注释写谁填。
//      三条通道的字符错误计数在释放 Disp->Lock 后、仅持 DDC 锁时现场读取：查询在放掉
//      Disp->Lock 之后，只在第二个口出图、真实 HPD 高、这台显示器声明 SCDC 三格都成立时发一笔 SCDC 读事务
//      （读显示器 SCDC 0x50～0x55 共 6 个字节）。门判是 dispout_calc.c 的纯函数 RkgDispCalcScdcErrReadGate，
//      驱动里只有那一处；这一段只持 Disp->Ddc.DdcLock[1]，不获取 Disp->Lock。等待预算沿用
//      dispout_ddc.c 的现口径（整笔 RKG_DISP_DDC_BUDGET_MS = 2 s 封顶，不另加等待），读失败或超时不报错、
//      不阻塞换模式：三项填 0xFFFFFFFF，由 ScdcErrAgeMs 说明这三项是哪一次读到的（距今毫秒数；
//      0xFFFFFFFF = 一笔都没读成）。端口 0 不发 DDC、不访问 hdmi0 控制器窗（VP2 的时序与 INT_RAW 照读），
//      错误计数这四格没有 [2]：只有第二个口读得到。
//      偏移 0～15 是块头四格，16～239 是 28 个 u32[2]，其后是第二个口的 SCDC 字符错误计数四格（240～255）与每口的位深诊断
//      DeepPack[2]、DeepTmdsKhz[2]（256～271），块大小 272；结构里没有保留格。
// =====================================================================================================================

#define RKGPU_DISP_LINK_VERSION   1u
#define RKGPU_DISP_LINK_PORTS     2u     // 两个口：0 = 第一个口（hdmi0/VP2），1 = 第二个口（hdmi1/VP1）

#pragma pack(push, 8)
// 每口一列（下标 = 端口号），与 0xE03 的 ScanPa[2]/Mode[2][4] 同一写法，诊断工具按同一份布局逐字段读。
typedef struct _rkgpu_disp_link {
  uint32_t  Size;                //   0 sizeof(rkgpu_disp_link)
  uint32_t  Version;             //   4 RKGPU_DISP_LINK_VERSION
  uint32_t  GpuDisplay;          //   8 注册表 GpuDisplay 原值（0/1）
  uint32_t  PortMask;            //  12 bit0 第一个口、bit1 第二个口、bit2 目标 2（DP）
  uint32_t  Lit[2];              //  16 是否出图（生效模式在输出）
  uint32_t  PixelKhz[2];         //  24 生效模式的像素时钟（kHz）
  uint32_t  CharRateKhz[2];      //  32 生效模式的 TMDS 字符率（kHz）：8 位 RGB 时等于像素时钟
  uint32_t  TmdsRateKhz[2];      //  40 生效模式的 TMDS 码率（kHz = 字符率 ×10）
  uint32_t  Lane140[2];          //  48 时钟比档：1 = 1/40（字符率高于 340 000），0 = 1/10
  uint32_t  LnTop804[2];         //  56 最后写进 LNTOP 0x804 的值（软件记录，这一偏移从不读；1/40 写 0x00、1/10 写 0x07）
  uint32_t  ScrambleState[2];    //  64 扰码状态：0 关、1 开、2 未知（RKG_DISP_LINK_STATE_*）
  uint32_t  ScrambLast[2];       //  72 最后写进 SCRAMB_CONFIG0 的值（0/1；0xFFFFFFFF = 没写过）
  uint32_t  ClkSrc109[2];        //  80 CLKSEL_CON112 [10:9] 读回（2 = PHY1 像素时钟）；端口 0 或未映射 = 0xFFFFFFFF
  uint32_t  ScdcPresent[2];      //  88 这台显示器的 EDID 是否声明 SCDC
  uint32_t  SinkVer[2];          //  96 SCDC 0x01 的最后读数（0 = 没读到）
  uint32_t  Scdc20[2];           // 104 SCDC 0x20 的最后读数（0xFFFFFFFF = 没读到）
  uint32_t  Scdc21[2];           // 112 SCDC 0x21 的最后读数
  uint32_t  Scdc40[2];           // 120 SCDC 0x40 的最后读数
  uint32_t  RegAgeMs[2];         // 128 上面三项读数距今的毫秒数；0xFFFFFFFF = 还没守护过
  uint32_t  WriteCount[2];       // 136 本口对显示器 SCDC 的写次数（含守护重写）
  uint32_t  FailCount[2];        // 144 本口链路设置的失败次数
  uint32_t  RestoreCount[2];     // 152 守护重写 0x20 的次数
  uint32_t  LastWhy[2];          // 160 最后一次失败的原因码（RKG_DISP_LINK_WHY_*，0 = 没失败过）
  uint32_t  LinkMaxKhz[2];       // 168 这台显示器的链路上限（kHz）
  uint32_t  LinkWhy[2];          // 176 链路上限的来源（RKG_DISP_EDID_LINK_WHY_*）
  uint32_t  ModeWidth[2];        // 184 生效模式宽
  uint32_t  ModeHeight[2];       // 192 生效模式高
  uint32_t  VpHTotal[2];         // 200 VP 时序读回的总列数
  uint32_t  VpVTotal[2];         // 208 VP 时序读回的总行数
  uint32_t  VpHActive[2];        // 216 VP 时序读回的有效宽
  uint32_t  VpVActive[2];        // 224 VP 时序读回的有效高
  uint32_t  IntRaw[2];           // 232 VP INT_RAW 读回（bit4 = POST_BUF_EMPTY）；只读不清。它是锁存的事件位，按位写
                                 //     INT_CLR 清得掉（会改变下一次读到的值），清除归中断服务例程那一路（见 §16b）
  uint32_t  ScdcErrLane0;        // 240 第二个口：现场读显示器 SCDC 0x50/0x51 的通道 0 字符错误计数（15 位，0..0x7FFF）；
                                 //     0xFFFFFFFF = 这一拍没读到，或显示器给这条通道的计数标成无效
  uint32_t  ScdcErrLane1;        // 244 同上，SCDC 0x52/0x53 的通道 1
  uint32_t  ScdcErrLane2;        // 248 同上，SCDC 0x54/0x55 的通道 2
  uint32_t  ScdcErrAgeMs;        // 252 上面三项那一次现场读距今的毫秒数（本次读到 = 0）；
                                 //     0xFFFFFFFF = 本驱动加载以来一笔都没读成（三项都是 0xFFFFFFFF）
  uint32_t  DeepPack[2];         // 256 每口的位深诊断一包，位段见下面的 RKGPU_DISP_LINK_DEEP_*；0 = 没读到
  uint32_t  DeepTmdsKhz[2];      // 264 每口的 PHY 码率（kHz），按 GRF 读回的位深折算（8 位 = 像素时钟 × 10、
                                 //     10 位 = × 12.5）；没读到或像素时钟为 0 时 0xFFFFFFFF
} rkgpu_disp_link;               // 272
#pragma pack(pop)

typedef rkgpu_disp_link RKGPU_DISP_LINK;

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_disp_link) == 272, "rkgpu_disp_link is 272 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link, Lit) == 16, "disp_link.Lit at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link, ScrambleState) == 64, "disp_link.ScrambleState at 64");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link, RegAgeMs) == 128, "disp_link.RegAgeMs at 128");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link, IntRaw) == 232, "disp_link.IntRaw at 232");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link, ScdcErrLane0) == 240, "disp_link.ScdcErrLane0 at 240");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link, ScdcErrAgeMs) == 252, "disp_link.ScdcErrAgeMs at 252");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link, DeepPack) == 256, "disp_link.DeepPack at 256");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link, DeepTmdsKhz) == 264, "disp_link.DeepTmdsKhz at 264");

// DeepPack[端口] 的位段。查询时驱动现场只读三处：VO1 GRF 的颜色字段（每口 CON3 / CON6）、PHY 的 0x218、VP 的 DSP_CTRL。
#define RKGPU_DISP_LINK_DEEP_GRF_MASK     0x000000FFu   // [7:0]  VO1 GRF 颜色字段 [7:0] 读回（[7:4] 位深：0 = 8 位、6 = 10 位）
#define RKGPU_DISP_LINK_DEEP_PHY_SHIFT    8u            // [15:8] PHY 0x218 的 [7:0] 读回（[7:4] sdiv、[3:1] 位深分频）
#define RKGPU_DISP_LINK_DEEP_PHY_MASK     0x0000FF00u
#define RKGPU_DISP_LINK_DEEP_DITHER_MASK  0x001F0000u   // [20:16] DSP_CTRL 的抖动位（与 DSP_CTRL 同位）
#define RKGPU_DISP_LINK_DEEP_10BIT        0x01000000u   // [24] 线路按 10 位输出（GRF 位深为 6）
#define RKGPU_DISP_LINK_DEEP_VALID        0x80000000u   // [31] 三处都读到；为 0 时其余位没有意义
#define RKGPU_DISP_LINK_DEEP_UNREAD_KHZ   0xFFFFFFFFu   // DeepTmdsKhz 没读到

// ---- 第 2 版：同一码按出参容量追加显示诊断段 ----------------------------------------------------------------
// 出参容量不小于 392 字节时回第 2 版：第 1 版的 272 字节原样在前，其后三个目标各一段 40 字节的诊断段；块头的
// Size 写 392、Version 写 2。容量在 272～391 字节之间时仍回第 1 版，逐字节与加入本版之前相同。码表的最小出参
// 保持 272，旧调用方不受影响。诊断段的取值与 DXGK_DISPLAY_DIAGNOSTICS_INTERFACE 的两个读法同源（同一个快照
// 函数与同一组映射函数），字段名与 dispmprt.h 的对应枚举同值。
#define RKGPU_DISP_LINK_VERSION_2   2u
#define RKGPU_DISP_LINK_TGT_COUNT   3u     // 目标号即下标：0、1 是 HDMI 口，2 是 DP

#pragma pack(push, 8)
// 一个目标的诊断段：10 个 u32，次序即偏移。
typedef struct _rkgpu_disp_diag_tgt {
  uint32_t  Connectivity;      //   0 DXGK_DIAG_DISPLAY_CONNECTIVITY（0 = 未初始化、1 = 没接、2 = 接了）
  uint32_t  Topology;          //   4 DXGK_DIAG_BASIC_DISPLAY_TOPOLOGY
  uint32_t  LinkState;         //   8 DXGK_DIAG_DISPLAY_LINK_STATE
  uint32_t  ModeSet;           //  12 DXGK_DIAG_DISPLAY_MODE_SET
  uint32_t  MonitorState;      //  16 DXGK_DIAG_MONITOR_STATE
  uint32_t  ScanoutState;      //  20 DXGK_DIAG_DISPLAY_SCANOUT_STATE
  uint32_t  ErrorState;        //  24 DXGK_DIAG_DISPLAY_HARDWARE_ERROR_STATE
  uint32_t  Bandwidth;         //  28 DXGK_DIAG_DISPLAY_HARDWARE_BANDWIDTH
  uint32_t  BufferCrc;         //  32 DXGK_DIAG_DISPLAY_SCANOUT_BUFFER_CRC
  uint32_t  SubStatus;         //  36 DXGK_DIAG_GETDISPLAYSTATE_SUBSTATUS_FLAGS 各位的按位或
} rkgpu_disp_diag_tgt;          // 40

// 第 2 版的出参：第 1 版整块（只有块头的 Size/Version 改写为 392 / 2）之后接三个目标的诊断段。
typedef struct _rkgpu_disp_link2 {
  rkgpu_disp_link      Link;        //   0 第 1 版原样；块头 Size = 392、Version = 2
  rkgpu_disp_diag_tgt  Tgt[3];      // 272 目标 0、1、2 各一段；没有显示上下文时全 0
} rkgpu_disp_link2;                 // 392
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_disp_diag_tgt) == 40, "rkgpu_disp_diag_tgt is 40 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_diag_tgt, MonitorState) == 16, "disp_diag_tgt.MonitorState at 16");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_diag_tgt, SubStatus) == 36, "disp_diag_tgt.SubStatus at 36");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_disp_link2) == 392, "rkgpu_disp_link2 is 392 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link2, Link) == 0, "disp_link2.Link at 0");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link2, Tgt) == 272, "disp_link2.Tgt at 272");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link2, Tgt) + sizeof(rkgpu_disp_diag_tgt) == 312,
                      "disp_link2 target 1 at 312");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_link2, Tgt) + 2u * sizeof(rkgpu_disp_diag_tgt) == 352,
                      "disp_link2 target 2 at 352");

// =====================================================================================================================
// 16c. Escape 0xE05 DISP_HDCP 的入参与输出布局（按需只读，一次读一个口的显示器 HDCP 端口）。
//      权限管理级 + Level 2（与 0x814/0xE04 同一套属性）。读的实现在 dispout_ddc.c 的 RkgDispDdcHdcpRead（
//      从机 0x3A 只读 0x40 Bcaps、0x00～0x04 Bksv、0x50 HDCP2Version，无任何 I2CM 写），查询体 RkgDispHdcpQuery 也在
//      那个文件；结果码取 driver/dispout_calc.c 的 RKG_DISP_HDCP_*（固定英文名见 RkgDispCalcHdcpResultName）。
//      端口号不是 0 或 1 时驱动返回 STATUS_INVALID_PARAMETER 并写一行原因（只写 E 行、不写结果 I 行——端口号非法时
//      没有探测可言，这是入口拒绝里唯一不写结果 I 行的例外）；其余情况 Escape 一律返回 STATUS_SUCCESS，读不成也在
//      result 里（没有显示上下文时为 not-ready）。Bksv 原值不进日志、不进出参、不保存（每台显示器唯一的标识）。
// =====================================================================================================================

#pragma pack(push, 8)
// 入参：端口号。reserved 调用方填 0，驱动不核。
typedef struct rkgpu_esc_hdcp_in {
  uint32_t port;                 // 0 = 第一个口（hdmi0）、1 = 第二个口（hdmi1）；其它值 STATUS_INVALID_PARAMETER
  uint32_t reserved;             // 调用方填 0，驱动不核
} rkgpu_esc_hdcp_in;             // 8
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_hdcp_in) == 8, "rkgpu_esc_hdcp_in is 8 bytes");

// read_mask 的位（这一趟实际读到的字节），与 driver/dispout.h 的 RKG_DISP_HDCP_READ_* 同值。
#define RKGPU_DISP_HDCP_READ_BCAPS    0x1u   // bit0：0x40 读到
#define RKGPU_DISP_HDCP_READ_KSV      0x2u   // bit1：0x00～0x04 五个字节读全
#define RKGPU_DISP_HDCP_READ_HDCP2VER 0x4u   // bit2：0x50 读到

// hdcp22 的三档，与 driver/dispout.h 的 RKG_DISP_HDCP22_* 同值。
#define RKGPU_DISP_HDCP22_NO        0u       // 0x50 读到且 bit2 = 0
#define RKGPU_DISP_HDCP22_YES       1u       // 0x50 读到且 bit2 = 1
#define RKGPU_DISP_HDCP22_UNKNOWN   2u       // 0x50 没读到：不知道，不算失败

#pragma pack(push, 8)
typedef struct _rkgpu_disp_hdcp {
  uint32_t port;           //   0 回显请求的端口号
  uint32_t result;         //   4 结果码（driver/dispout_calc.c 的 RKG_DISP_HDCP_*；名字见 RkgDispCalcHdcpResultName）
  uint32_t read_mask;      //   8 RKGPU_DISP_HDCP_READ_*：这一趟实际读到的字节
  uint32_t ksv_ones;       //  12 Bksv 40 位里 1 的个数；Bksv 没读全时 0（原值不出驱动）
  uint32_t bcaps;          //  16 0x40 的原值；没读到时 0
  uint32_t hdcp2_version;  //  20 0x50 的原值；没读到时 0
  uint32_t hdcp14;         //  24 支持 HDCP 1.x（Bksv 恰好 20 个 1）：0 否、1 是
  uint32_t repeater;       //  28 Bcaps bit6 中继器：0 否、1 是
  uint32_t hdcp22;         //  32 支持 HDCP 2.2（0x50 bit2）：0 否、1 是、2 未知（RKGPU_DISP_HDCP22_*）
  uint32_t nacks;          //  36 这一趟的 NACK 次数
  uint32_t timeouts;       //  40 这一趟的超时次数
  uint32_t elapsed_ms;     //  44 这一趟用时（毫秒）
  uint32_t reserved[4];    //  48 恒 0
} rkgpu_disp_hdcp;         // 64
#pragma pack(pop)

typedef rkgpu_disp_hdcp RKGPU_DISP_HDCP;

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_disp_hdcp) == 64, "rkgpu_disp_hdcp is 64 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_hdcp, read_mask) == 8, "disp_hdcp.read_mask at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_hdcp, hdcp14) == 24, "disp_hdcp.hdcp14 at 24");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_hdcp, hdcp22) == 32, "disp_hdcp.hdcp22 at 32");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_disp_hdcp, reserved) == 48, "disp_hdcp.reserved at 48");

// =====================================================================================================================
// 16f. Escape 0xE09 DISP_CTM 的入参与输出布局。管理级 + Level 2（同 0x814 的 DIAG2）。
//      入参 8 字节：目标号 0/1 与预设号 0/1/2（0 = 恒等并关表，1 = 通道轮换，2 = 全通道 × 0.5）。
//      出参 40 字节：类型 4 按目标入口的 NTSTATUS、本口 3D 表执行层最后一次结果码、控制寄存器读回与
//      表是否开着。开关不是 1 或目标号、预设号越界时不出参（*OutBytes = 0），内核日志写对象、字段与取值。
// =====================================================================================================================

#pragma pack(push, 8)
typedef struct rkgpu_esc_disp_ctm_in {
  uint32_t          target;            //  0 目标号：0 = 第一个口（VP2），1 = 第二个口（VP1）
  uint32_t          preset;            //  4 预设号：0 = 恒等并关表，1 = 通道轮换，2 = 全通道 × 0.5
} rkgpu_esc_disp_ctm_in;               //  8

typedef struct rkgpu_esc_disp_ctm_out {
  uint32_t          size;              //  0 sizeof(rkgpu_esc_disp_ctm_out)
  uint32_t          target;            //  4 入参目标号
  uint32_t          preset;            //  8 入参预设号
  uint32_t          port;              // 12 实际处理的端口号（等于 target）
  uint32_t          vp;                // 16 端口对应的 VP：第一个口 2，第二个口 1
  int32_t           status;            // 20 类型 4 按目标入口的 NTSTATUS
  uint32_t          ctm_result;        // 24 3D 表执行层最后一次结果码（RKG_DISP_CTM_*）
  uint32_t          ctrl;              // 28 3D 表控制寄存器的读返回值
  uint32_t          table_on;          // 32 1 = cubic_lut_en 位为 1
  uint32_t          readback;          // 36 1 = 表状态与预设相符（预设 0 关，1/2 开）
} rkgpu_esc_disp_ctm_out;              // 40
#pragma pack(pop)

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_disp_ctm_in) == 8, "rkgpu_esc_disp_ctm_in is 8 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_disp_ctm_out) == 40, "rkgpu_esc_disp_ctm_out is 40 bytes");

// =====================================================================================================================
// 16g. Escape 0xE0E DISP_PORTS 的输出布局。公开级、只读，入参 0 字节（同 0xE03 的属性）。
//      每个显示口一份最近一次的结论：驱动在接上、提交与换模式之后写一行结论，同一次结论的字段留存到下一次；
//      出参另带硬件翻转队列的合计（入队、按时显示、late、取消、清空）。判定口径见
//      docs/display/monitors/hotplug/reference.md 的"结论行"与 docs/display/scanout/hw-flip-queue/reference.md 的"计数器"。
//      字段全部取自驱动的记录与计数，不读寄存器，因此任何电源状态下都可以查询。
//      Flags：bit0 = 有一行结论（没有时其余字段为 0、AgeMs = 0xFFFFFFFF），bit1 = 这一行是就绪，
//      bit2 = 扫描正常（VOP2 在出帧），bit3 = 口接着显示器，bit4 = EDID 有效（有接收端名与首选模式）。
//      AgeMs 是查询时刻与结论时刻之差（0xFFFFFFFF = 没有结论）。
// =====================================================================================================================

#pragma pack(push, 8)
typedef struct rkgpu_disp_ports_port {
  uint32_t          Port;              //  0 目标号：0 = 第一个口，1 = 第二个口
  uint32_t          Flags;             //  4 位图，见上面的说明
  uint32_t          ElapsedMs;         //  8 从事件开始到写出结论的用时（毫秒）
  uint32_t          AgeMs;             // 12 结论距查询时刻的毫秒数（0xFFFFFFFF = 还没有结论）
  uint32_t          PreferredW;        // 16 接收端首选模式（来自 EDID；没有 EDID 时为 0）
  uint32_t          PreferredH;        // 20
  uint32_t          PreferredHz;       // 24
  uint32_t          CommittedW;        // 28 已生效（提交并点亮）的模式；没有点亮时为 0
  uint32_t          CommittedH;        // 32
  uint32_t          CommittedHz;       // 36
  uint32_t          Step;              // 40 未就绪时停在的步骤（RKGPU_DISP_READY_STEP_*）
  uint32_t          Reserved;          // 44 0
  char              Receiver[16];      // 48 接收端名（EDID 0xFC 描述符，ASCII，NUL 结尾）
  char              Reason[64];        // 64 未就绪的原因（ASCII，NUL 结尾；就绪时为空）
} rkgpu_disp_ports_port;               // 128

typedef struct rkgpu_disp_ports_out {
  uint32_t          size;              //  0 sizeof(rkgpu_disp_ports_out)
  uint32_t          version;           //  4 1
  uint32_t          query_ms;          //  8 查询时刻（本次开机的毫秒数）
  uint32_t          port_count;        // 12 后面跟几个口（固定 2）
  rkgpu_disp_ports_port Port[2];       // 16 每口一份，下标 = 目标号（每份 128 字节）
  uint32_t          hwfq_queued;       // 272 硬件翻转队列的合计：入队（有的层都算）
  uint32_t          hwfq_shown;        // 276 按时显示（翻页日志确认的笔数）
  uint32_t          hwfq_late;         // 280 驱动侧晚的笔数
  uint32_t          hwfq_cancelled;    // 284 取消的笔数
  uint32_t          hwfq_flushed;      // 288 清空（整卡复位等）的笔数
  uint32_t          hwfq_os_late;      // 292 系统交来晚的笔数
  uint32_t          hwfq_layers;       // 296 有计数非 0 的层数
  uint32_t          reserved;          // 300 0
} rkgpu_disp_ports_out;                // 304
#pragma pack(pop)

#define RKGPU_DISP_PORTS_VERSION    1u
#define RKGPU_DISP_PORTS_FLAG_VALID     0x1u   // 有一行结论
#define RKGPU_DISP_PORTS_FLAG_READY     0x2u   // 这一行是就绪
#define RKGPU_DISP_PORTS_FLAG_SCAN_OK   0x4u   // 扫描正常（口在出帧）
#define RKGPU_DISP_PORTS_FLAG_CONNECTED 0x8u   // 口接着显示器
#define RKGPU_DISP_PORTS_FLAG_EDID      0x10u  // 有 EDID（接收端名与首选模式有效）
#define RKGPU_DISP_PORTS_AGE_NONE       0xFFFFFFFFu

// 结论行停在的步骤（rkgpu_disp_ports_port.Step 与 gpudiag ports 的行文共用）。
#define RKGPU_DISP_READY_STEP_NONE     0u   // 没有结论
#define RKGPU_DISP_READY_STEP_CONNECT  1u   // 接上与读 EDID
#define RKGPU_DISP_READY_STEP_APPLY    2u   // 提交与换模式
#define RKGPU_DISP_READY_STEP_BIND     3u   // 绑图层与扫描地址

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_disp_ports_port) == 128, "rkgpu_disp_ports_port is 128 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_disp_ports_out) == 304, "rkgpu_disp_ports_out is 304 bytes");

// =====================================================================================================================
// 16h. Escape 0xE0F DISP_FLIP_REJECT 的入参与出参。管理级（码表属性 RKGPU_ESCF_DIAG0，与 0x800 同一套），
//      只写显示上下文里的内存标志，不读寄存器，因此不要求 Level 2；没有显示上下文时拒绝并写原因。
//      作用是把注册表开关 FlipRejectOnce 的当前值直接带进显示上下文：翻页路径在任意 IRQL 运行、不能读注册表，
//      热插拔线程每 1 s 读一次注册表作后备；这条 Escape 设定之后，下一笔翻页立即按新值，不必等下一次重读，
//      也不必重启 GPU 设备。取值与注册表相同：0 = 关掉注入；1（或其它不是 2、3 的非 0 值）= 下一笔翻转在入口按
//      "段号不是 2"拒绝一次；2 = 下一笔每帧翻页在写点之前按"写点拒绝"一次；3 = 下一笔慢路径翻页在写点写入并读回
//      之后按超时一次。只注入一次，命中之后要再注入必须重新设定。判定与日志见
//      docs/kmd/diagnostics/diag-escapes/reference.md 的 0xE0F 一节。
//      入参 Value 是开关值，Reserved 必须为 0（非 0 拒绝，原因写出字段与取值）。
//      出参 applied 是驱动实际存下的值（只保留低 24 位，实际取值 0～3；高 8 位是"已命中一次"的记录，不进这个字段），
//      done 是设定之后的已命中位（0 = 还没被翻页用掉，1 = 已经注入过一次）。
// =====================================================================================================================

#pragma pack(push, 8)
typedef struct rkgpu_esc_disp_flip_reject_in {
  uint32_t          Value;             //  0 开关值（0 = 关，1/2/3 = 各注入一次）
  uint32_t          Reserved;          //  4 必须为 0
} rkgpu_esc_disp_flip_reject_in;       //  8

typedef struct rkgpu_esc_disp_flip_reject_out {
  uint32_t          size;              //  0 sizeof(rkgpu_esc_disp_flip_reject_out)
  uint32_t          version;           //  4 1
  uint32_t          applied;           //  8 驱动实际存下的开关值
  uint32_t          done;              // 12 1 = 这个值已经注入过一次
} rkgpu_esc_disp_flip_reject_out;      // 16
#pragma pack(pop)

#define RKGPU_DISP_FLIP_REJECT_VERSION    1u

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_disp_flip_reject_in) == 8, "rkgpu_esc_disp_flip_reject_in is 8 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_disp_flip_reject_out) == 16, "rkgpu_esc_disp_flip_reject_out is 16 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_disp_flip_reject_out, applied) == 8u, "applied at 8");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_disp_flip_reject_out, done) == 12u, "done at 12");

// =====================================================================================================================
// 16i. Escape 0xE10 DISP_WB 的入参与出参：VOP2 写回通道的校准、取帧、读出与释放。
//      管理级 + Level 2（同 0xE04、0xE09、0xE0D），另要 Parameters\DiagPhysAccess = 1（每一笔判定之前重读）。流程、
//      寄存器次序、锁与帧开始来源见 docs/display/scanout/writeback/design.md，寄存器位见同目录 platform.md。
//      入参 16 字节：Op（1 = 校准、2 = 取帧、3 = 读出、4 = 释放）、显示口号（0 = 第一个口 VP2，1 = 第二个口 VP1）、
//      读出的字节偏移与字节数（Op 3 用，按 4 字节对齐）。出参 96 字节固定部分；Op 3 在它后面接读出的字节，
//      单次不超过 1 MiB 减信封头与固定部分。
//      信封 status 恒为成功（缓冲不够或信封坏时除外），每一笔的成败在 Status 与 Reason；Reason 用
//      dispout_wb.h 的 RKG_DISP_WB_* 码，同一原因只写第一次日志。
//      RawBefore/RawAfter 是系统中断 0 的写回三位（bit5 写回完成、bit4 与 bit3 两个 FIFO 满）在取帧前后的读值，
//      VpRawBefore/VpRawAfter 是该口 VP 的 INT_RAW（bit4 后处理缓冲空）。Step 是失败时停在哪一步。
// =====================================================================================================================

#pragma pack(push, 8)
typedef struct rkgpu_esc_disp_wb_in {
  uint32_t          Op;                //  0 1 = 校准，2 = 取帧，3 = 读出，4 = 释放
  uint32_t          Port;              //  4 显示口号 0～1（0 = 第一个口 VP2，1 = 第二个口 VP1）
  uint32_t          Offset;            //  8 读出：取帧缓冲内的字节偏移
  uint32_t          Bytes;             // 12 读出：字节数
} rkgpu_esc_disp_wb_in;               // 16

typedef struct rkgpu_esc_disp_wb_out {
  uint32_t          Version;           //  0 RKGPU_DISP_WB_VERSION
  int32_t           Status;            //  4 这一笔的 NTSTATUS
  uint32_t          Reason;            //  8 失败原因（RKG_DISP_WB_*）；0 = 成功
  uint32_t          Port;              // 12 实际处理的显示口号
  uint32_t          Vp;                // 16 端口对应的 VP
  uint32_t          SrcW;              // 20 源（目标时序的有效区）宽
  uint32_t          SrcH;              // 24 源高
  uint32_t          OutW;              // 28 写回输出宽
  uint32_t          OutH;              // 32 写回输出高
  uint32_t          Stride;            // 36 行距（OutW × 4）
  uint32_t          Format;            // 40 0 = ARGB888
  uint32_t          ScaleX;            // 44 1 = x 方向缩放生效
  uint32_t          YThrow;            // 48 1 = 隔行丢行生效
  uint32_t          Polarity;          // 52 0 = 厂商读法，1 = TRM 读法，2 = 还没有结论
  uint32_t          Seq;               // 56 成功取帧的序号；0 = 没有成功的取帧
  uint32_t          FsWaited;          // 60 这一次等到的帧开始次数
  uint32_t          ElapsedUs;         // 64 这一次的用时（微秒）
  uint32_t          TailDirty;         // 68 期望字节数之后不是哨兵的字节数
  uint32_t          RawBefore;         // 72 取帧前系统中断 0 的写回三位
  uint32_t          RawAfter;          // 76 取帧后同一寄存器的写回三位
  uint32_t          VpRawBefore;       // 80 取帧前该口 INT_RAW 的 POST_BUF_EMPTY 位
  uint32_t          VpRawAfter;        // 84 取帧后同一位
  uint32_t          Step;              // 88 失败时停在哪一步（RKGPU_DISP_WB_STEP_*）
  uint32_t          Reserved;          // 92 0
} rkgpu_esc_disp_wb_out;              // 96
#pragma pack(pop)

#define RKGPU_DISP_WB_VERSION          1u
#define RKGPU_DISP_WB_OP_CALIBRATE     1u
#define RKGPU_DISP_WB_OP_CAPTURE       2u
#define RKGPU_DISP_WB_OP_READ          3u
#define RKGPU_DISP_WB_OP_RELEASE       4u
#define RKGPU_DISP_WB_FORMAT_ARGB888   0u
// 读出时接在固定部分之后的字节数上限：1 MiB 信封减信封头与出参固定部分。
#define RKGPU_DISP_WB_READ_MAX         (RKGPU_ESC_MAX_SIZE - RKGPU_ESC_ARGS_OFFSET - sizeof(rkgpu_esc_disp_wb_out))

// Step：失败时停在哪一步。取帧的次序见 design.md 的 DSP-SCAN-WB-RUN。
#define RKGPU_DISP_WB_STEP_NONE        0u    // 还没开始
#define RKGPU_DISP_WB_STEP_GATE        1u    // 核前提与参数
#define RKGPU_DISP_WB_STEP_ALLOC       2u    // 取帧缓冲
#define RKGPU_DISP_WB_STEP_FILL        3u    // 填哨兵
#define RKGPU_DISP_WB_STEP_WRITE       4u    // 写寄存器与提交位
#define RKGPU_DISP_WB_STEP_WAIT_ON     5u    // 等第一个帧开始（使能生效）
#define RKGPU_DISP_WB_STEP_DISABLE     6u    // 关写回并提交
#define RKGPU_DISP_WB_STEP_WAIT_OFF    7u    // 等第二个帧开始（关闭生效）
#define RKGPU_DISP_WB_STEP_RESTORE     8u    // 写回 LUT_PORT_SEL 与 VAR_FREQ_CTRL 的原值
#define RKGPU_DISP_WB_STEP_TAIL        9u    // 核尾段
#define RKGPU_DISP_WB_STEP_READ        10u   // 读出
#define RKGPU_DISP_WB_STEP_RELEASE     11u   // 释放

RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_disp_wb_in) == 16, "rkgpu_esc_disp_wb_in is 16 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(rkgpu_esc_disp_wb_out) == 96, "rkgpu_esc_disp_wb_out is 96 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_disp_wb_out, Status) == 4u, "Status at 4");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_disp_wb_out, Polarity) == 52u, "Polarity at 52");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_disp_wb_out, TailDirty) == 68u, "TailDirty at 68");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(rkgpu_esc_disp_wb_out, Step) == 88u, "Step at 88");

