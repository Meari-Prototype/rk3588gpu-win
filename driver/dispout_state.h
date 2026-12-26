// dispout_state.h：RKG_DISP 的成员类型与 28 个子状态结构（只由 dispout.h 包含）
// 文档：DSP-TOP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本头在 dispout.h 前段（包含的头、规模上限、注册表开关与日志前缀）之后展开，依赖那里的定义；RKG_DISP 本体仍在
//   dispout.h。前半是成员类型，原样取自 dispout.h；后半是 28 个子状态结构，按 NEW-kdv-2 分 4 层排列。
#pragma once

#ifndef RKG_DISPOUT_INSIDE
#error "dispout_state.h 只由 dispout.h 包含"
#endif

// ---- 提交模式、源与目标 ------------------------------------------------------------------------------
typedef struct _RKG_DISP_MODE {
  ULONG Width;             // 有效宽
  ULONG Height;            // 有效高
  ULONG Pitch;             // 行距（字节）
  ULONG Format;            // D3DDDIFORMAT
  ULONG Rotation;          // D3DDDI_ROTATION
  ULONG Reserved;          // 0
} RKG_DISP_MODE, *PRKG_DISP_MODE;

// HDR10 元数据收取结果的个数（0 = 收下、1 = 清回缺省、2～5 = 不收的原因）。与 dispout_hdmiqp.h 的
// RKG_DISP_HDR_META_COUNT 同值；本头不能包含那个头（包含顺序会成环），dispout_hdmiqp.c 用编译期断言钉住两者。
#define RKG_DISP_HDR_META_REASON_COUNT 6u

typedef struct _RKG_DISP_SOURCE {
  RKG_DISP_MODE Mode;          // 最近一次提交的模式（记账，不写硬件）
  ULONG         AddrForm;      // 最近一次段地址换算口径（RKG_SEG_FORM_*；0xE03 AddrForm）
  // CommitVidPn 记下的目标位图（bit0 目标 0、bit1 目标 1）。DPC 按它逐目标报 CRTC_VSYNC：
  // 系统拿通知里的 VidPnTargetId 与翻页项的目标号比对（dxgmms2!VidSchiIsExpectedVSyncCookie），
  // 恒报目标 0 时 0->1 的单路径拓扑永远等不到自己的垂直同步，源 0 的翻页队列超时（0x117/0x116）。
  // PASSIVE 的 Commit 写、DPC 读；单个对齐的 ULONG，不需要锁。
  volatile ULONG TargetMask;
  // 最近一次收下的提交是不是立体源模式。Commit 在 Disp->Lock 里写；叠加能力与光标入口按单个对齐的 ULONG 读。
  // 它只表示源模式类型，帧封装时序与右视图窗口由模式设置与翻页路径另按它处置。
  volatile ULONG Stereo;
  // CommitVidPn 记下的次数。翻页日志里带它，才能在开发板把"哪次提交之后的第一次翻页、
  // 用的是哪块分配"对上（分配句柄由 SetVidPnSourceAddress 的 hAllocation 给出）。
  volatile LONG CommitSeq;
  volatile ULONG64 PendingPa;  // 已交给翻页路径、待 ISR 确认的 PA；DIRQL 共用，Interlocked* 访问
  volatile ULONG64 ScanPa;     // ISR 确认 / DPC 上报的当前扫描 PA
  // PendingPa / ScanPa 属于哪一次提交。Commit 换过模式后，旧地址不能拿来绑目标 1 的图层
  // （整面长度对不上新模式的分配）；绑定只认与最新 CommitSeq 同一个号的地址。
  volatile LONG PendingSeq;    // PendingPa 送进来时的 CommitSeq
  volatile LONG ScanSeq;       // ScanPa 确认时的 CommitSeq
  // 这个源的主路径目标（ImportanceOrdinal 最小的路径，相同时目标号小；RKG_DISP_FEED_NONE =
  // 没有路径）。DescribeAllocation 的刷新率按主路径目标的生效模式报。Commit 记模式时一并写；
  // 池清零后的 0 是目标 0，第一次记模式的提交会把它覆盖成真实的主路径。
  ULONG PrimaryTgt;
  // 提交时主路径目标 pin 的目标模式的 VSyncFreq 原值（有理数）；DescribeAllocation 认出源后回它。分母 0 = 没有记录
  // （主路径的目标模式没 pin，或这个源从没按带路径的提交记过模式）。
  ULONG RefreshNum;
  ULONG RefreshDen;
  // 多平面翻页的完成上报：图层 0 在"待生效的一笔"与"已生效的一笔"里的 PresentId（规则见 dispout_mpo.h 的
  // RKG_DISP_MPO_SET）。翻页路径写 PendingPa 时同时写 PendingPresentId（普通翻页与模式切换写 0），第 3 版把层 0 列着而
  // 关着时只写编号；ISR 在这一笔整笔生效时搬进 ScanPresentId。系统给带多平面标志的翻页项只认带 PresentId 的垂直同步
  // （RkgDispCalcVsyncKind），所以 DPC 要知道现在扫的这一帧是哪个 PresentId。只在中断同步里写，DPC 按 MpoScanGen 读；
  // 64 位量一律 Interlocked*64 访问。
  volatile ULONG64 PendingPresentId;
  volatile ULONG64 ScanPresentId;
  // 记成已扫的这一份地址来自被拒的翻转，而且地址本身不可用（0、≥ 4 GiB 或非页对齐）。系统拿
  // 翻页项里记的地址比完成通知，拒绝之后这次翻页仍要报出去，所以 DPC 对这一份记录照报（闸门见
  // dispout_irq.c 的 RkgDispDpcReportSource）。翻页被接受的路径（写 PendingPa、ISR 确认、慢路径记 ScanPa）
  // 清掉它；被拒的翻转按 RkgDispCalcFlipRefuse 的结论写。
  volatile LONG ScanRefused;
  // 这个源接到目标 1 的那条路径实际执行的缩放（RKG_DISP_SCALE_IDENTITY..ARCCENTEREDMAX；
  // 0 = 没有目标 1 的路径，或那条路径没有 pin 目标模式）。提交记账时写，第二个口绑定窗口时读：源宽高与生效模式
  // 的有效区按它算窗口几何。只在 Disp->Lock 里读写。
  ULONG Port1Scaling;
  // 这个源接到目标 0 的那条路径实际执行的缩放，取值与 Port1Scaling 相同。提交时写，第一个口唤醒重做六步时
  // 据此重算窗口几何（目标有效区取生效模式）。只在 Disp->Lock 里读写。
  ULONG Port0Scaling;
  // 本源的 HDR10 元数据待写槽（28 字节，与 D3DDDI_HDR_METADATA_HDR10 同宽同序），按序号锁读写：翻页路径拷之前
  // 用 Interlocked 把 HdrMetaSeq 加 1（奇数 = 正在写）、拷完再加 1（偶数 = 完整），不拿锁、不访问控制器；时序提交与
  // 热插拔线程在 Disp->Lock 下经 RkgDispHdmiQpHdrMetaRead 取它造 DRM 信息帧（前后两次序号相同且是偶数才用）。
  // 序号 0 表示还没有收到过元数据，开信息帧时按缺省帧（EOTF = 2、描述字段全 0）发。
  volatile LONG HdrMetaSeq;
  UCHAR         HdrMeta[28];
  // 收取 pHDRMetaData 失败的去重位图与每原因次数（位 = 1 << RKG_DISP_HDR_META_*，见
  // dispout_hdmiqp.h）。翻页路径在 DIRQL 改，只用于日志去重与计数，不参与判定。
  volatile LONG HdrMetaRejectSeen;
  volatile LONG HdrMetaRejectCount[RKG_DISP_HDR_META_REASON_COUNT];
} RKG_DISP_SOURCE, *PRKG_DISP_SOURCE;

typedef struct _RKG_DISP_TARGET {
  // HPD 去抖后的连接态。端口 1 由接上、关输出与换模式入口写；端口 0 由热插拔线程的处置写（
  // Port0Hotplug = 1 时才有），报给系统前经 RkgDispCalcPort0Reported。停机交回按 FwScanPa 是否可用判第一个口能不能留。
  ULONG         Connected;
  ULONG         EdidValid;     // 1 = Edid 有效
  ULONG         EdidLen;       // Edid 实际字节数（<= RKG_DISP_EDID_MAX）
  ULONG         ModeCount;     // Mode 表有效项数
  ULONG         PowerState;    // DEVICE_POWER_STATE
  ULONG         Reserved;      // 0
  UCHAR         Edid[RKG_DISP_EDID_MAX];
  RKG_DISP_MODE Mode[RKG_DISP_MODE_MAX];
  // 为这个目标提供画面的源号（RKG_DISP_FEED_NONE = 没有路径）。Commit 写、翻页与 ISR 读；
  // 目标 t 的扫描寄存器写在本口的 VPt/ESMART 上，与源号无关。
  volatile ULONG Feed;
  // 最近一次 SetTimingsFromVidPn 给这个目标的路径（线路格式与输出色彩空间，供后续按目标输出）。
  // SetTimingValid = 1 表示这条路径被收下并已生效；更新类型 3（移除）或色彩空间不支持时为 0，其余字段仍保留
  // 原请求。提交失败时不改写（提交前的值继续有效）。写在 PASSIVE 的提交里、持 Disp->Lock。
  ULONG         SetTimingValid;
  ULONG         SetTimingUpdate;      // Input.VidPnPathUpdates
  ULONG         SetTimingActive;      // Input.Active
  ULONG         SetTimingEncoding;    // RKG_DISP_WIRE_*
  ULONG         SetTimingBits;        // 8 / 10 / 12
  ULONG         SetTimingColorSpace;  // OutputWireColorSpace
  // 系统经 DxgkDdiSetTargetContentType 给这个目标的内容类型（RKG_DISP_CONTENT_*，dispout_hdmiqp.h）。
  // ContentValid = 1 表示收到过请求且本口由驱动写 AVI；此后本口每次写 AVI 都按它填 IT 内容位与 CN 字节。
  // AVI 没写成时这里不改，已生效的那一份另记在 Disp->Output.Wire.Port[Port].ContentItc/ContentCn，下一次写 AVI 的路径
  // 自动重试。
  ULONG         ContentValid;
  ULONG         ContentType;
  // 写 EDID 缓存时解析一次的能力与模式列表（与模式表同一组上限），读侧（模式表、线路格式、链路上限、类型 19）都读
  // 这一份，不再各自解析。EdidInfoValid = 1 表示 Edid 有效且校验与解析都成功；没有 EDID 或解析失败时为 0。
  // 写点是 DDC 读成功写缓存的那一处与 EDID 测试开关的替换（都持 Disp->Lock）；读侧在锁内拷一份再使用。
  ULONG              EdidInfoValid;
  RKG_DISP_EDID_INFO EdidInfo;
  ULONG              EdidModeCount;
  RKG_DISP_EDID_MODE EdidModes[RKG_DISP_EDID_MAX_MODES];
  // EDID 缓存的序号：每次换进一份新的 EDID（读成功写缓存、测试开关替换）加 1，持 Disp->Lock 写。描述符查询在
  // 偏移 0 那一块记下它（DescSeq），后续块序号变了就不拷，免得两块之间换过缓存、拼出两份 EDID。
  ULONG              EdidSeq;
  ULONG              DescSeq;
  // 可变刷新率的链路能力（RkgVrrCalcCaps 的结果）：UpdateMonitorLinkInfo 每次调用按当前的开关、本目标的
  // 链路类型、DPCD 0x007 bit6 与 EDID 缓存重算一次并写在这里，结论变化时写一行 disp.vrr。VrrCapsValid = 0
  // 表示还没有算过（没有算过的目标按不支持处理）。写在 Disp->Lock 内（PASSIVE）。
  ULONG              VrrCapsValid;
  RKG_VRR_CAPS       VrrCaps;
  // 目标 2 的 DP 音频是否已打开（RkgDpAudioEnable 成功之后置 1；关输出、断开、停止设备之后清 0，因为控制器
  // 软复位会清掉音频配置与 SDP 寄存器组）。音频状态消息的 Flags bit2 取它。写在 PASSIVE，持 Disp->Lock；
  // 两个 HDMI 口不用这一项（它们的音频包状态在 dispout_audio.c 的按口数组里）。
  ULONG              AudioOn;
} RKG_DISP_TARGET, *PRKG_DISP_TARGET;

// ---- 每口的 HDMI 2.0 链路状态 ----------------------------------------------------------------------------
// 一条链路记录 = 这一口现在按什么字符率出图、扰码开没有、显示器一侧的 SCDC 最后读到什么。
// 源端的 SCRAMB_CONFIG0（0x960）与 DDC 的 WRDATA（0xFC）在任何路径都只写不读，所以扰码状态只能记在软件里
// 显示器的扰码状态经 I2CM 读 SCDC 的 0x21 取得。
// 状态三档：关、开、未知。初值在 dispout_core.c 里给：第一个口先记"关"，接管快照之后按快照时的像素时钟记成"开"
// 或"关"；第二个口按 RkgDispCalcPort1LinkStateInit 取，回退开关放得出高码率时是"未知"
// （显示器的 SCDC 跨源端重启保留），恢复时同样重置。
// 写在 Disp->Lock 里；守护的读只持 Disp->Ddc.DdcLock[]，不带 Disp->Lock，所以这几项是尽力记录，读到的可能是
// 上一拍的值得不到锁保护（口径同下面的 DdcScdcFailSeen/Count）。
#define RKG_DISP_LINK_UNREAD         0xFFFFFFFFu   // 一个寄存器都没读过 / 0x960 还没写过
// 显示器 SCDC 的三条通道字符错误计数：0x50～0x55 六个字节，每通道一个低字节 + 一个高字节，高字节的 bit7 是
// "这一条计数有效"（SCDC_CHANNEL_VALID）、[6:0] 是计数的[14:8]（计数本身 15 位，0..0x7FFF）
// [参考: ref/linux/drm/drm_scdc.h 的 SCDC_CHANNEL_VALID 与通道错误计数寄存器；docs/display/hdmi/hdmi20-tmds/platform.md 的显示器的 SCDC 一节]。
// 只有 0xE04 查询现场读这一段（一笔 SCDC 读事务、6 个字节），取值与拆解在 dispout_calc.c
// 的纯函数里；守护（每秒那一拍）读的是 0x20/0x21/0x40 三项，不读这一段。
#define RKG_DISP_SCDC_ERR_BASE       0x50u         // 第一条通道字符错误计数的第一个字节（连着 6 个字节）
#define RKG_DISP_SCDC_ERR_BYTES      6u            // 三条通道共 6 个字节，一次读完（不超过 SCDC 入口的 8 字节上限）
// 状态的三档取值 RKG_DISP_LINK_STATE_OFF / _ON / _UNKNOWN 定义在 dispout_hdmiqp.h：这一拍动哪几步由
// dispout_calc.c 的纯函数 RkgDispCalcLinkSteps 决定，它与主机单测都只包含那张单的头，包含不进本内核头。
// 按扰码状态决定动不动的地方只有 dispout_calc.c 的那一个函数，本文件与 dispout_hdmiqp.c 都只取用它的结论。

// 最后一次失败的原因码（诊断与 0xE04 用；0 = 没有失败过）。传输级的细节由 dispout_ddc.c 自己按
// RKG_DISP_DDC_FAIL_* 去重与计数，这里只记链路这一层的原因。
#define RKG_DISP_LINK_WHY_NONE        0u
#define RKG_DISP_LINK_WHY_PLAN        1u   // 链路计划没过（调用方给了不该出的模式）
#define RKG_DISP_LINK_WHY_GUARD       2u   // 本口的 CMU_STATUS 有三路时钟没开
#define RKG_DISP_LINK_WHY_HPD         3u   // 本口的 HPD 是低的：显示器没接或正在拔
#define RKG_DISP_LINK_WHY_SINK        4u   // 要扰码但显示器没声明 SCDC
#define RKG_DISP_LINK_WHY_SCDC_READ   5u   // 读 SCDC 失败（0x01 与 0x02 的失败只记不判，见 0x20）
#define RKG_DISP_LINK_WHY_SCDC_WRITE  6u   // 写 SCDC 的 0x20 失败：不出高码率，走回落
#define RKG_DISP_LINK_WHY_SCRAMB      7u   // 写 SCRAMB_CONFIG0 被端口 0 的白名单拒掉
#define RKG_DISP_LINK_WHY_MMAP        8u   // 本口的控制器窗或 SYS_GRF 没映射上
#define RKG_DISP_LINK_WHY_PARAM       9u   // 调用方传的计划或端口号不合格
#define RKG_DISP_LINK_WHY_COUNT       10u

typedef struct _RKG_DISP_LINK {
  ULONG   State;             // RKG_DISP_LINK_STATE_*
  ULONG   PixelKhz;          // 最后一次真动过链路的那一拍要用的像素时钟（kHz）；零写入那一拍不记
  ULONG   CharRateKhz;       // 那一拍的 TMDS 字符率（kHz）；失败的那一拍记的是它要动的值，日志写得出对象与取值
  ULONG   TmdsRateKhz;       // TMDS 码率（kHz = 字符率 × 10），PHY 的 lane 档位按它判；与上面两格同一拍
  ULONG   Lane140;           // 1 = TMDS 时钟走 1/40 档；与上面三格同一拍
  ULONG   ScrambLast;        // 最后写进 SCRAMB_CONFIG0 的值（0 或 1）；RKG_DISP_LINK_UNREAD = 没写过
  ULONG   SinkVer;           // SCDC 0x01 的最后读数（原样记，合不合规范另判）；0 = 没读到
  ULONG   TmdsConfig;        // SCDC 0x20：守护的最后读数，或链路设置与重写最后写进去的值；RKG_DISP_LINK_UNREAD = 都没有
  ULONG   ScramblerStatus;   // SCDC 0x21 的最后读数；第二个口初值 RKG_DISP_LINK_UNREAD（没守护过）
  ULONG   StatusFlags;       // SCDC 0x40 的最后读数；第二个口初值 RKG_DISP_LINK_UNREAD（没守护过）
  ULONG64 RegTime100ns;      // 上面三项的读数时刻（KeQueryInterruptTime，100 ns 单位）；0 = 还没读过
  ULONG   WriteCount;        // 本口对显示器 SCDC 的写次数（含守护重写）
  ULONG   FailCount;         // 本口链路设置的失败次数
  ULONG   RestoreCount;      // 守护重写 0x20 的次数
  // 守护做链路重建（第二个口按显示器电源关停与恢复两张表关掉再点亮）的次数，驱动加载以来累计；在 Disp->Lock 里加。
  // 只写进守护的日志行（恢复行与重建行），0xE04 的出参没有这一格。
  ULONG   RelinkCount;
  ULONG   LastWhy;           // 最后一次失败的原因（RKG_DISP_LINK_WHY_*）
  // 0xE04 查询现场读到的三条通道字符错误计数（显示器 SCDC 0x50～0x55）与它读到的时刻。只有查询这一路
  // 写这一组（守护不读这一段），写的时候一把锁都不持：RkgDispDdcScdcRead 返回时它的收尾已经放掉了 DdcLock[1]
  // 口径同 DdcScdcFailCount：不持锁的尽力
  // 记录，下一次查询读到更新过的一份，读失败时留着上一次成功那一份。端口 0 三格恒 0（查询不发 DDC）。
  ULONG   ErrLane0;          // 通道 0 的字符错误计数（0..0x7FFF）；RKG_DISP_LINK_UNREAD = 没读到或计数无效
  ULONG   ErrLane1;          // 通道 1，同上
  ULONG   ErrLane2;          // 通道 2，同上
  ULONG64 ErrTime100ns;      // 上面三项那一次现场读的时刻（KeQueryInterruptTime，100 ns 单位）；0 = 从没读到过
} RKG_DISP_LINK, *PRKG_DISP_LINK;

// ---- 第一个口快照（RkgDispSnapshotPort0 填、RkgDispRestorePort0 按它写回） -----------------------------------------------------
// 一项 = 一个寄存器偏移（相对所属块基址）与原值。哪些寄存器、按什么顺序、读改写的掩码由 dispout_calc.c 的项表
// 描述（RKG_DISP_SNAP_ITEM）；本结构体只存值，不重复描述寄存器：四个数组按项表的槽号顺序填，IF 块的两项
// 各占一个专用字段（DspIfCtrl 是 DSP_IF_CTRL、DspIfEn 是 DSP_IF_EN）。数组容量装不下时编不过（dispout_mode.c
// 的 C_ASSERT），改项表时先看那几个常量。
typedef struct _RKG_DISP_REG_SNAP {
  ULONG Off;
  ULONG Val;
} RKG_DISP_REG_SNAP, *PRKG_DISP_REG_SNAP;

// ---- VP2 固件时序（只读） --------------------------------------------------------------------------------
// Start 时读一次，VidPn 枚举按它给第一个口的目标模式与监视器源模式填完整时序（总尺寸、刷新率、行频、
// 像素时钟、扫描顺序）。系统在驱动提供 ControlInterrupt 时不再接受全 NOTSPECIFIED 的目标模式
// （STATUS_GRAPHICS_INVALID_FREQUENCY，见 dispout_calc.c 的说明）。
// 只存寄存器原文：刷新率要等 ISR 实测出帧长，换算在 VidPn 层每次枚举时做（dispout_calc.c 的纯函数）。
typedef struct _RKG_DISP_TIMING_REGS {
  ULONG Valid;          // 1 = 四个时序寄存器已读到
  ULONG HTotalHsEnd;    // DSP_HTOTAL_HS_END（+0x48）：高 16 位总列数、低 16 位行同步结束
  ULONG HactStEnd;      // DSP_HACT_ST_END（+0x4C）：高 16 位行有效起点、低 16 位行有效结束
  ULONG VTotalVsEnd;    // DSP_VTOTAL_VS_END（+0x50）：高 16 位总行数、低 16 位场同步结束
  ULONG VactStEnd;      // DSP_VACT_ST_END（+0x54）：高 16 位场有效起点、低 16 位场有效结束
  ULONG DspCtrl;        // DSP_CTRL（+0x00）：bit7 = 隔行
} RKG_DISP_TIMING_REGS, *PRKG_DISP_TIMING_REGS;

// 接口位两项的"取到了"标记。这两项没有数组项（RkgDispModeSnapSlot 对它们回 Slot == NULL），不能像数组项
// 那样看快照里记下的偏移是否为 0，所以另记两个位。写回时没取到的项跳过：按项表里的偏移读改写会把 hdmi0 的
// 字段或本块基址的第一个寄存器写成 0。
#define RKG_DISP_SNAP_IF_CTRL_BIT          0x1u   // DSP_IF_CTRL 取到了
#define RKG_DISP_SNAP_IF_EN_BIT            0x2u   // DSP_IF_EN 取到了
#define RKG_DISP_SNAP_GRF_POL_BIT          0x4u   // VO1_GRF CON0 的第一个口极性取到了（同样没有数组项）
#define RKG_DISP_SNAP_GRF_COLOR_BIT        0x8u   // VO1_GRF CON3 的第一个口颜色字段取到了（同样没有数组项）

typedef struct _RKG_DISP_PORT0_SNAP {
  ULONG Valid;                                   // 1 = 快照有效（Start 成功读到之后置）
  ULONG DspIfEn;                                 // VOP2 DSP_IF_EN 原值（hdmi0 字段要按位写回）
  ULONG DspIfCtrl;                               // VOP2 DSP_IF_CTRL 原值
  ULONG Vp2Count;                                // Vp2 有效项数
  ULONG PhyCount;                                // Phy 有效项数
  ULONG HdmiCount;                               // Hdmi 有效项数
  RKG_DISP_REG_SNAP Vp2[RKG_DISP_SNAP_VP2_MAX];  // VP2 时序与 standby
  RKG_DISP_REG_SNAP Phy[RKG_DISP_SNAP_PHY_MAX];  // PHY0 锁相环
  RKG_DISP_REG_SNAP Hdmi[RKG_DISP_SNAP_HDMI_MAX]; // HDMI0 控制器配置
  ULONG IfValid;                                 // 接口位两项取到了没有：RKG_DISP_SNAP_IF_*_BIT
  // ESMART2 窗口几何（尺寸、行距、显示位置、缩放、格式与使能位），扫描地址不在这里。追加在结构体末尾。
  ULONG WinCount;                                // Win 有效项数
  RKG_DISP_REG_SNAP Win[RKG_DISP_SNAP_WIN_MAX];  // 窗口块：ESMART2、光标、CLUSTER2/3 与混合器 4/5
  // 窗口块的新项（槽 15～42，两个 Cluster 的窗口项与混合器 4/5 的 Alpha）全部取到了。
  // 0 = 缺任一项：DeskCluster bit0 不生效（换窗会改这些寄存器而写回没有基准），第一个口的桌面留在 ESMART2。
  // 取快照时置位，之后只读。
  ULONG ClusterValid;
  ULONG Vo1Con0;                                 // VO1_GRF CON0 & [6:5]：第一个口的同步极性原值
  ULONG Vo1Con3;                                 // VO1_GRF CON3 & [7:0]：第一个口的颜色格式与位深原值
} RKG_DISP_PORT0_SNAP, *PRKG_DISP_PORT0_SNAP;

// ---- 硬件光标状态 -------------------------------------------------------------------------------
typedef struct _RKG_DISP_CURSOR {
  ULONG Visible;           // 1 = 位置在屏内且形状已装载
  ULONG X;                 // 屏幕坐标
  ULONG Y;
  ULONG Width;             // 形状尺寸
  ULONG Height;
  ULONG Pitch;             // 形状行距（字节）
  ULONG Format;            // 1 = 单色，2 = ARGB
  ULONG HotX;              // 热点
  ULONG HotY;
  ULONG Reserved;
} RKG_DISP_CURSOR, *PRKG_DISP_CURSOR;

// 一个口的光标图层：光标窗口（第一个口 ESMART3、第二个口 ESMART1）作本口最上层的普通平面，绑定与撤回两个口走同一条
// 路径（dispout_vop2.c 的 RkgDispCursorLayerBind / RkgDispCursorLayerUnbind）。撤回值在写前读出：混合器的四个 Alpha 每次
// 绑定都重读；CTRL1（只用其中两个 AXI 读通道号）只在第一次绑定前读一次，整组写回之后的重绑不覆盖它（写回不含 CTRL1）。
typedef struct _RKG_DISP_CURSOR_LAYER {
  ULONG Bound;                               // 1 = 已绑：层序、混合器与窗口身份已写，窗口按形状与位置开关
  ULONG Failed;                              // 1 = 上一次绑定被拒或失败：接着本口的源不收形状，系统画软件光标
  ULONG Ctrl1Saved;                          // 1 = Ctrl1Old 是第一次绑定前的值、还没写回
  ULONG Ctrl1Old;                            // 第一次绑定前光标窗口的 CTRL1
  ULONG AlphaOff;                            // 绑定时写的混合器的第一个 Alpha 寄存器
  ULONG AlphaOld[RKG_DISP_MIX_ALPHA_REGS];   // 绑定前这个混合器的四个 Alpha
  PCSTR LastWhy;                             // 上一次被拒的原因（同一原因连续出现时只写第一次）
  ULONG Rejects;                             // 被拒的累计次数（只进日志）
} RKG_DISP_CURSOR_LAYER, *PRKG_DISP_CURSOR_LAYER;

// 一个源的指针：系统最近一次给这个源的形状与位置。形状转成预乘 ARGB 放在光标缓冲的一个槽里。
typedef struct _RKG_DISP_CURSOR_SRC {
  ULONG ShapeOk;           // 1 = 这个源的形状已转好放在 Slot
  ULONG Slot;              // 形状所在的槽（1～3）；0 = 这个源还没有形状
  ULONG Width;             // 形状尺寸
  ULONG Height;
  ULONG HotX;              // 热点（只进日志：位置 DDI 给的坐标已减过热点）
  ULONG HotY;
  ULONG Format;            // 1 = 单色，2 = ARGB
  ULONG ReqVisible;        // 系统最近一次对这个源调 SetPointerPosition 的 Visible
  LONG  ReqX;              // 同一次的坐标（图左上角，源坐标，可为负）
  LONG  ReqY;
} RKG_DISP_CURSOR_SRC, *PRKG_DISP_CURSOR_SRC;

// 一个口的光标窗口在硬件上的现状。
typedef struct _RKG_DISP_CURSOR_PORT {
  ULONG                 WinOn;     // 1 = 本口光标窗口的 WIN_EN 现在是 1
  ULONG                 Slot;      // 窗口开着时扫的槽
  ULONG                 Scaled;    // 1 = 上一次写进去的放置带缩放：之后 1:1 的放置要把缩放的两笔与隔行取位写回不缩放的值
  RKG_DISP_CURSOR_PLACE Place;     // 窗口开着时写进去的放置
} RKG_DISP_CURSOR_PORT, *PRKG_DISP_CURSOR_PORT;

#define RKG_DISP_PRESENT_KINDS  4u           // PresentKinds[] 的项数

// ---- 中断待报位（IsrPending 的位） --------------------------------------------------------------------------------
// 按目标置位。端口 p 的帧开始（场）置目标 p 的待报位，两个口各自点亮时各置自己那个目标；
// 目标 2 的帧开始来自 VP0，置 bit2。DPC 对每个待报的目标逐个上报（按 Tgt[t].Feed 找提供像素的源）。
#define RKG_DISP_PEND_TARGET0  0x00000001u   // 目标 0 有一个垂直同步待 DPC 上报
#define RKG_DISP_PEND_TARGET1  0x00000002u   // 目标 1 有一个垂直同步待 DPC 上报
#define RKG_DISP_PEND_TARGET2  0x00000004u   // 目标 2（DP，VP0）有一个垂直同步待 DPC 上报
#define RKG_DISP_PEND_OFF_SYNTH 0x00000008u  // 整卡无扫描出帧端口时，翻页发布或打开中断触发一次代报 DPC

// ---- IrqEnable 的附加位 RKG_DISP_IRQ_PORT1 在 dispout_regs.h（初始化的纯函数要用） -----------------------------------
// 目标 2 在运行另用 RKG_DISP_TGT_BIT_DP（dispout_calc.h）记在同一个镜像里：位图 bit2 与 PortMask 的 bit2 是同一个目标。

// ---- 呈现 GPU 拷贝路线的拒绝格子（RKG_DISP.Present.PBltReasons 的下标） ------------------------------------------------
// 放在这里是因为 RKG_DISP 要用 RKG_DISP_PBLT_I_COUNT 定数组长度；这一条路线的其余声明在文件末尾的呈现 GPU 拷贝路线一节。
// 前一组是纯函数判出的拒绝（原因串取 RkgDispCalcPBltReasonName），后一组是本路线自己判的
// （原因串在 dispout_pblt.c 的静态表里）。两种分开计，日志里每种原因只写第一次，之后只计这一格。
// shape 一格底下有十几种原因，所以纯函数那一组另按原因码记第一次（位图 PBltShapeSeen，位 = RKG_DISP_PBLT_E_*）。
#define RKG_DISP_PBLT_I_SHAPE     0u   // 矩形越界/为空、拉伸、格式、行距、几何、子矩形、指令编码（按原因码分别记第一次）
#define RKG_DISP_PBLT_I_LAYOUT    1u   // 联合体两种布局都不认识（RkgDispBltProbe 返回 0）
#define RKG_DISP_PBLT_I_RECORD    2u   // 打开句柄查不到分配记录
#define RKG_DISP_PBLT_I_FILL      3u   // ColorFill 不走 GPU 拷贝
#define RKG_DISP_PBLT_I_DMA       4u   // DMA 缓冲指针为空、GPU 地址为 0 或没按 64 字节对齐
#define RKG_DISP_PBLT_I_PRIV      5u   // DMA 私有数据缓冲短于 RKG_SUB_PRIV
#define RKG_DISP_PBLT_I_REGS      6u   // 取不到队列的 CS 参数寄存器号
#define RKG_DISP_PBLT_I_FLAGS     7u   // Flags 除 Blt（0x1）外还有别的位：色键、LinearToSrgb、立体、MPO、保留位
#define RKG_DISP_PBLT_I_MULTIPASS 8u   // MultipassOffset 非 0（多趟呈现不做）
#define RKG_DISP_PBLT_I_COUNT     9u

// ---- 翻页按分配核对（分类与降级原因码） ---------------------------------------------------------------------
// 翻页时把 hAllocation 当本驱动的分配记录读（RkgAllocQueryFlip），按"这张分配是什么"分类，再与提交模式比。
// 分类：主表面（标准分配 SHAREDPRIMARYSURFACE 或 UMD 置 F_SCANOUT）、可显示分配（F_DISPLAYABLE）、其它。
// 降级原因码：记录不可用、宽不同、高不同、行距不同、格式不同、可显示分配带旋转、10 位线性不能扫描、
// 10 位 AFBC 遇到非 Cluster 桌面。原因 0 是兼容。
// 值另有两份副本（dispout_calc.c 与 test/hosttest_core.c），由各处的静态断言钉住。
#define RKG_DISP_FLIP_CLASS_MAIN        0u   // dwm 主表面
#define RKG_DISP_FLIP_CLASS_DISPLAYABLE 1u   // 可显示分配（翻页模型交换链的缓冲）
#define RKG_DISP_FLIP_CLASS_OTHER       2u   // 其它分配
#define RKG_DISP_FLIP_CLASS_COUNT       3u

#define RKG_DISP_FLIP_STD_SHAREDPRIMARY 1u   // D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE [SDK: d3dkmdt.h]

#define RKG_DISP_DFLIP_R_OK      0u          // 兼容
#define RKG_DISP_DFLIP_R_RECORD  1u          // 分配记录不可用（句柄为空、不是本驱动记录、已销毁、记录未填）
#define RKG_DISP_DFLIP_R_WIDTH   2u          // 分配宽与提交模式不同
#define RKG_DISP_DFLIP_R_HEIGHT  3u          // 分配高与提交模式不同
#define RKG_DISP_DFLIP_R_PITCH   4u          // 分配行距与提交模式不同
#define RKG_DISP_DFLIP_R_FORMAT  5u          // 分配格式与提交模式不同
#define RKG_DISP_DFLIP_R_ROTATE  6u          // 路径带旋转且分类是可显示分配
#define RKG_DISP_DFLIP_R_10BIT_LINEAR 7u     // 10 位格式（31 线性或 35）不能扫描
#define RKG_DISP_DFLIP_R_10BIT_WINDOW 8u     // 10 位 AFBC 分配，但桌面窗口不是 Cluster
#define RKG_DISP_DFLIP_R_COUNT   9u          // 原因码个数（含 OK）

// 记录读不到的原因（FlipNoRecordSeen 的位）：句柄为空、不是本驱动记录、已销毁、记录未填。
#define RKG_DISP_FLIP_NOREC_EMPTY    0u
#define RKG_DISP_FLIP_NOREC_FOREIGN  1u
#define RKG_DISP_FLIP_NOREC_GONE     2u
#define RKG_DISP_FLIP_NOREC_UNFILLED 3u
#define RKG_DISP_FLIP_NOREC_COUNT    4u

// 斜坡接口的失败原因（同一原因只写第一次，之后只计数）。类型不支持包括 4、5 与其它值。
#define RKG_DISP_TGT_GAMMA_FAIL_BAD_TARGET    0u
#define RKG_DISP_TGT_GAMMA_FAIL_NOT_SUPPORTED 1u
#define RKG_DISP_TGT_GAMMA_FAIL_BAD_SIZE      2u
#define RKG_DISP_TGT_GAMMA_FAIL_BAD_DATA      3u
#define RKG_DISP_TGT_GAMMA_FAIL_CTM_UNAVAILABLE 4u
#define RKG_DISP_TGT_GAMMA_FAIL_CTM_VALUE     5u
#define RKG_DISP_TGT_GAMMA_FAIL_CTM_INSTALL   6u
#define RKG_DISP_TGT_GAMMA_FAIL_DP            7u   // 目标 2（DP）：VP0 没有斜坡，返回 STATUS_NOT_SUPPORTED
#define RKG_DISP_TGT_GAMMA_FAIL_COUNT         8u

// DRIVERCAPS 的 Gamma 能力位（DXGK_GAMMARAMPCAPS / DXGK_COLORTRANSFORMCAPS 是同一个联合）。
// bit0 = Gamma_Rgb256x3x16、bit1 = Gamma_Dxgi1；本批只报这两位。
#define RKG_DISP_GAMMA_RAMP_CAPS              0x00000003u
#define RKG_DISP_COLOR_TRANSFORM_CAPS_3X4     0x00000004u   // DXGK_COLORTRANSFORMCAPS.Transform_3x4Matrix

// 端口 0 的"取快照时那台显示器"的 EDID 长度与指纹打成一个 64 位量（高 32 位长度、低 32 位指纹）。
// 两格合成一个量是为了整体读写：写方在停止设备那条路径不持锁（靠"两条线程已停"保证），将来加一个并发读者时，
// 两次独立的 32 位写会让人读到"长度已更新、指纹还是旧的"那一瞬，误判成"现在没有 EDID"、多写一行"换过"的 W。
// 只用 InterlockedExchange64 写、InterlockedCompareExchange64 读，与 Port0Win 同一套写法。
#define RKG_DISP_EDID_PACK(Len, Hash)   ((((ULONG64)(uint32_t)(Len)) << 32) | (ULONG64)(uint32_t)(Hash))
#define RKG_DISP_EDID_PACK_LEN(V)       ((uint32_t)(((ULONG64)(V)) >> 32))
#define RKG_DISP_EDID_PACK_HASH(V)      ((uint32_t)((ULONG64)(V) & 0xFFFFFFFFu))

// ---- 时序提交入口记在每个目标上的线路格式 ---------------------------------------------------------
// 记录结构在 dispout_regs.h（纯头，主机单测也包含它）。时序提交入口在提交本体之前把它写成 pending
//（Disp->SetTiming.SetTimingRec），本体的 RkgDispCommitPendingApply 在取完提交前的记录之后写进 Tgt[]；
// 提交失败时 Tgt[] 按提交前的记录退回，入口再把 pending 清掉。

// ---- 显示上下文（GpuDisplay 与 Vop2Irq 都为 0 时 GPU_DEVICE.Disp 为 NULL，所有显示挂钩直接返回） -----------------
// 每口"上一次写进桌面窗口的层 0 几何"（字段含义见 RKG_DISP 里的 DeskL0 一节；只由翻页一侧读写）。
typedef struct _RKG_DISP_DESK_L0 {
  int32_t  WantSeq;    // 上一次整张表写成时的窗口描述提交号（0 = 当时没有描述或不限）
  uint32_t Valid;      // 1 = 记录有效
  uint32_t Whole;      // 1 = 上一次写的是按窗口几何记录的整张表（整幅 1:1）
  uint32_t Layout;     // 上一次写表时缓冲的布局（RKG_DISP_LAYOUT_*）
  uint32_t Format;     // 上一次写表时的格式（D3DDDIFMT_*）
  uint32_t Pitch;      // 上一次写表时缓冲的行距（字节）
  int32_t  SrcLeft;    // 上一次写的层 0 源矩形（Whole = 1 时为 0）
  int32_t  SrcTop;
  uint32_t SrcW;
  uint32_t SrcH;
  int32_t  DstLeft;    // 上一次写的屏上目标矩形（复合后；Whole = 1 时为 0）
  int32_t  DstTop;
  uint32_t DstW;
  uint32_t DstH;
} RKG_DISP_DESK_L0, *PRKG_DISP_DESK_L0;

// ---- 硬件翻转队列：每源每层的日志环、中断目标与计数（RKG_DISP.Hwfq） ----
// 类型 18 的每层一项：这一层的日志写下标。SDK 的 DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO3 从 2.9 起才有，低档整段
// 不编（RkgDispVsyncFill 的这一支也不编），用同形状的本地结构让签名在低档也能编过。
#if RKG_DDI_LEVEL >= 30
typedef DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO3 RKG_DISP_HWFQ_INFO3;
#else
typedef struct _RKG_DISP_HWFQ_INFO3 {
  ULONG LayerIndex;
  ULONG FirstFreeFlipQueueLogEntryIndex;
} RKG_DISP_HWFQ_INFO3;
#endif

// 一层的日志环是系统给的环形缓冲，条目是 DXGK_FLIPQUEUE_LOG_ENTRY（编号与时刻，写进 RKG_HWFQ_LOGRING 记录的
// 下标）；下标只用 Interlocked* 换，读侧看到新下标时条目已经写完。中断目标初值 0（每个垂直同步都上报）。
// "已写过"的标志让每种原因只写一行日志：SetSeen 是这一次上下文里第一次设置缓冲，DroppedSeen 是"从没给过缓冲"
// 的丢弃行、ReleasedSeen 是"缓冲已释放"的丢弃行已经写过；两个 Pending 只表示有一条待写，DPC 取走后清 0。
typedef struct _RKG_DISP_HWFQ_LAYER {
  RKG_HWFQ_LOGRING Ring;           // 系统的日志环：指针（0 = 没有）、项数、下一条要写的下标
  volatile ULONG64 Target;         // 中断目标 PresentId（UINT64_MAX = 此后不要中断）
  volatile LONG    Shown;          // 记成已显示的条数（时间戳非 0）
  volatile LONG    Cancelled;      // 记成已取消的条数（时间戳 0）
  volatile LONG    Dropped;        // 没有日志缓冲而丢弃的条数（两种原因合计）
  volatile LONG    DroppedPending; // 1 = 有一条"从没给过缓冲"的丢弃行还没写（设备中断级只置这一位）
  volatile LONG    DroppedSeen;    // 1 = "从没给过缓冲"的丢弃行已经写过，此后只计数
  volatile LONG    Released;       // 缓冲释放之后丢弃的条数（也计在 Dropped 里）
  volatile LONG    ReleasedPending; // 1 = 有一条"缓冲已释放"的丢弃行还没写
  volatile LONG    ReleasedSeen;   // 1 = "缓冲已释放"的丢弃行已经写过，此后只计数
  volatile LONG64  ReleasedLastId; // 释放之后丢弃的最后一条的编号
  volatile LONG    SetSeen;        // 1 = 这一次上下文里已经写过头一次设置的日志行
} RKG_DISP_HWFQ_LAYER, *PRKG_DISP_HWFQ_LAYER;

// 设备中断级写不出日志（GpuLogWrite 在 DISPATCH 以上直接返回第一行就退出），所以那两个 DDI 只把要写的对象与
// 取值记在这里，由 DPC 写出。每种原因一格，下标是下面的 RKG_DISP_HWFQ_BAD_*：0 = 空、1 = 正在填（DPC 不动）、
// 2 = 填好了。抢到 0 的一方才填，抢不到说明同一原因已有一条在等，只计数；另一种原因各有自己的格，不受影响。
// "已经写过"的位在 DPC 真正写出时才置。
#define RKG_DISP_HWFQ_PEND_NONE   0u
#define RKG_DISP_HWFQ_PEND_CLAIM  1u    // 正在填字段，DPC 跳过这一格
#define RKG_DISP_HWFQ_PEND_READY  2u    // 填好了，DPC 在这一轮写出并清回空
typedef struct _RKG_DISP_HWFQ_PEND {
  volatile LONG    Kind;            // RKG_DISP_HWFQ_PEND_*；0 = 空，非 0 = 有一条待写
  volatile LONG    Source;          // 系统给的源号原值
  volatile LONG    Layer;           // 系统给的层号原值
  volatile ULONG64 Target;          // 中断目标的原值（SetInterruptTargetPresentId 才有意义）
} RKG_DISP_HWFQ_PEND;

// BadSeen 的位，BadCalls 与 Pend 的下标：两个中断级的 DDI 各有两种原因，每种一位、一格。原因行写出后置自己那
// 一位，此后只计数；次数也按原因分别累计，不跨原因混入。
#define RKG_DISP_HWFQ_BAD_UPDATE_NIL    0u
#define RKG_DISP_HWFQ_BAD_UPDATE_RANGE  1u
#define RKG_DISP_HWFQ_BAD_TARGET_NIL    2u
#define RKG_DISP_HWFQ_BAD_TARGET_RANGE  3u
#define RKG_DISP_HWFQ_BAD_COUNT         4u

// ---- 硬件翻转队列：每源的队列池与"最近一次执行的配置"（RKG_DISP.Hwfq.Src） ----
// 一次第 3 版调用按目标时刻排队：两段摘要（RKG_HWFQ_ITEM：目标时刻、涉及的层、复杂与否、各层编号）供帧开始时的
// 选择与取消只读，快照（RKG_HWFQ_SNAP）供回放重建整次调用。摘要与快照同下标，队列从下标 0 起连续。
// 队列、项数与"最近一次执行的配置"只在中断同步里改（设备中断级的 DDI 与 ISR 本来就在里面，低于设备中断级的调用
// 经 RkgDispMpoRecSync 进去）：入口在判定与入队处进入，帧开始时的执行与取消本来就在里面。
// 计数由 DPC 读（统计行），所以都按 Interlocked 累加。

// 入队判定的两种重试原因（RKG_DISP_HWFQ_RETRY_PEND 的下标与 RetrySeen 的位）。每源每种原因只写一行原因，
// 之后只计数：系统每秒送来上百次翻页，同一原因重复写会把日志填满。
#define RKG_DISP_HWFQ_RETRY_BUSY  0u   // 复杂翻页而本源某层的队列不空
#define RKG_DISP_HWFQ_RETRY_FULL  1u   // 简单翻页而该层的队列已满
#define RKG_DISP_HWFQ_RETRY_COUNT 2u

// 一条待写的重试原因行：设备中断级填、DPC 写出（原因同 RkgDispHwfqLogDrain 的两个中断级 DDI）。Kind 用
// RKG_DISP_HWFQ_PEND_*，DPC 只认 READY，不会读到半份。
typedef struct _RKG_DISP_HWFQ_RETRY_PEND {
  volatile LONG    Kind;
  volatile LONG    Source;   // 系统给的源号
  volatile LONG    Layer;    // 判定的那一层
  volatile LONG    Planes;   // 这一笔的平面数
  // 这一笔的编号：简单翻页只有一个平面，首项就是该层的编号；成组时没有单层的编号，只写首项。
  volatile ULONG64 PresentId;
  volatile LONG    Count;    // 判定的依据：本源某一层的项数（BUSY）、该层的项数（FULL）
  volatile ULONG64 Target;   // 这一笔的目标时刻
} RKG_DISP_HWFQ_RETRY_PEND;

typedef struct _RKG_DISP_HWFQ_SOURCE {
  RKG_HWFQ_ITEM          Item[RKG_HWFQ_POOL];
  RKG_HWFQ_SNAP          Snap[RKG_HWFQ_POOL];
  volatile LONG          Count;                  // 队列里的项数（0 = 空）
  RKG_HWFQ_PLANE_CFG     Exec[RKG_HWFQ_LAYERS];  // 这一层最近一次执行（立即执行或回放）的配置
  volatile LONG          ExecValid[RKG_HWFQ_LAYERS];  // 1 = 上面那一项有效（队列空时简单判定取它）
  volatile LONG          Immediate[RKG_HWFQ_LAYERS];  // 立即交本体执行的笔数
  volatile LONG          Queued[RKG_HWFQ_LAYERS];     // 入队的笔数
  volatile LONG          Replayed[RKG_HWFQ_LAYERS];   // 帧开始时回放的笔数
  volatile LONG          RetryBusy[RKG_HWFQ_LAYERS];  // 因本源某层队列不空而返回 STATUS_RETRY 的次数（记在那一层）
  volatile LONG          RetryFull[RKG_HWFQ_LAYERS];  // 因该层队列已满而返回 STATUS_RETRY 的次数
  volatile LONG          RetrySeen;                   // 位 = 已写过原因行（RKG_DISP_HWFQ_RETRY_*）
  volatile LONG          RetryCalls[RKG_DISP_HWFQ_RETRY_COUNT]; // 每种原因的调用次数（含合并掉的）
  RKG_DISP_HWFQ_RETRY_PEND RetryPend[RKG_DISP_HWFQ_RETRY_COUNT]; // 每源每种原因一格的待写行
  volatile ULONG64       Target[RKG_HWFQ_LAYERS];     // 各层在途的一笔的目标时刻（生效记账判晚）
  // 按写影子寄存器那一刻（KeQueryPerformanceCounter 的计数）计算的下一次帧开始，按层记：这一笔最早在这一次帧开始
  // 显示。生效记账取走之后清 0。同一层后一笔覆盖前一笔（与 Target 同一个口径）。
  volatile ULONG64       FirstFs[RKG_HWFQ_LAYERS];
  volatile LONG          Superseded[RKG_HWFQ_LAYERS]; // 被同层更晚的已到时项取代、记成已取消的笔数
  volatile LONG          Late[RKG_HWFQ_LAYERS];       // 驱动侧晚：确认晚于最早可以显示的那一帧半帧以上的笔数
  volatile LONG          OsLate[RKG_HWFQ_LAYERS];     // 系统交来晚：写入之后的第一次帧开始晚于目标所在那一帧的笔数
} RKG_DISP_HWFQ_SOURCE, *PRKG_DISP_HWFQ_SOURCE;

// 帧开始的时钟（每个目标一份，两个口与目标 2）：ISR 里记的 KeQueryPerformanceCounter 计数与相邻两次之差。
// 与 PortVsync100ns / PortPeriod100ns 分开：那两个是 100 ns 的中断时间，供扫描行查询与刷新率用；系统的
// TargetFlipTime 用 KeQueryPerformanceCounter 的计数，两种单位不能混用。0 = 还不知道。
typedef struct _RKG_DISP_HWFQ_CLK {
  volatile ULONG64 Fs;      // 最近一次帧开始的计数
  volatile ULONG64 Period;  // 帧长：相邻两次帧开始的差
} RKG_DISP_HWFQ_CLK, *PRKG_DISP_HWFQ_CLK;

// 一源一层的计数按统计行的次序打包：DPC 每 10 秒取一次，与上一次写出的值比较，变了才写这一层的统计行。
// 下标就是统计行里各字段的次序。flushed 是清空丢掉的项数，统计行照实打印。
#define RKG_DISP_HWFQ_STAT_IMMEDIATE        0u
#define RKG_DISP_HWFQ_STAT_QUEUED           1u
#define RKG_DISP_HWFQ_STAT_REPLAYED         2u
#define RKG_DISP_HWFQ_STAT_SUPERSEDED       3u
#define RKG_DISP_HWFQ_STAT_RETRY_BUSY       4u
#define RKG_DISP_HWFQ_STAT_RETRY_FULL       5u
#define RKG_DISP_HWFQ_STAT_CANCELLED        6u
#define RKG_DISP_HWFQ_STAT_SHOWN            7u
#define RKG_DISP_HWFQ_STAT_LOGGED_CANCELLED 8u
#define RKG_DISP_HWFQ_STAT_LATE             9u
#define RKG_DISP_HWFQ_STAT_OS_LATE          10u
#define RKG_DISP_HWFQ_STAT_DROPPED          11u
#define RKG_DISP_HWFQ_STAT_FLUSHED          12u
#define RKG_DISP_HWFQ_STAT_COUNT            13u

typedef struct _RKG_DISP_HWFQ_STAT {
  LONG Count[RKG_DISP_HWFQ_STAT_COUNT];   // 上一次写出的值（DPC 单线程写，读它时只与本次取到的值比）
} RKG_DISP_HWFQ_STAT, *PRKG_DISP_HWFQ_STAT;

// ---- 硬件翻转队列：取消 DDI 的日志行（RKG_DISP.Hwfq.CancelLog） ----
// CancelFlips 与 CancelQueuedFlips 在设备中断级到达，GpuLog 在那里丢弃，所以取消时只把要写的对象与取值记进下面
// 这个环，由 DPC 的 RkgDispHwfqLogDrain 写出。Seq 是环序号（从 1 起）：0 = 空槽或正在写，写完最后填，读侧前后
// 各读一次、两次相等才算完整。环长等于逐条写出的次数，一帧里的前几次取消因此在下一帧之前都写得掉；写方跑过
// 一圈时更早的那些只计数（CancelLogLost）。
#define RKG_DISP_HWFQ_CANCEL_LOG_RING 8u

// 取消 DDI 的名字（日志行用）：0 = CancelFlips、1 = CancelQueuedFlips。
#define RKG_DISP_HWFQ_CANCEL_FLIPS        0u
#define RKG_DISP_HWFQ_CANCEL_QUEUED_FLIPS 1u

typedef struct _RKG_DISP_HWFQ_CANCEL_LOG {
  volatile LONG Seq;        // 环序号；0 = 空槽或正在写
  ULONG         Where;      // RKG_DISP_HWFQ_CANCEL_*
  ULONG         Refuse;     // 0 = 一次取消的结果行；否则 RKG_HWFQ_CANCEL_WHY_*（参数异常的原因行）
  LONG          Calls;      // 这是本源第几次取消（结果行按它限频），或这一类原因的第几次
  ULONG         Source;     // 系统给的源号原值
  ULONG         PlaneCount; // 请求里的平面数（CancelQueuedFlips 为 1）
  ULONG         Layer;      // 原因涉及的层号；RKG_HWFQ_LAYER_NONE = 没有具体的层
  ULONG         Plane;      // 原因涉及的平面下标（ppPlanes 里为空的项）；RKG_HWFQ_LAYER_NONE = 没有具体的平面
  ULONG         Removed;    // 结果行：取走的项数
  ULONG         Left;       // 结果行：取走之后队列里剩下的项数
  ULONG64       Mask;       // 结果行：请求里的层位图
  ULONG64       Req[RKG_HWFQ_LAYERS];      // 结果行：每层请求的编号（没有请求的层为 0）
  ULONG64       Res[RKG_HWFQ_LAYERS];      // 结果行：每层被取走的第一项的编号（没有时为 0）
  ULONG64       Latched[RKG_HWFQ_LAYERS];  // 结果行：已写进影子寄存器的一笔的各层编号（MpoPendId）
} RKG_DISP_HWFQ_CANCEL_LOG, *PRKG_DISP_HWFQ_CANCEL_LOG;

typedef struct _RKG_DISP_HWFQ {
  RKG_DISP_HWFQ_LAYER Layer[RKG_DISP_SRC_COUNT][RKG_HWFQ_LAYERS];
  volatile LONG       Frozen;       // 蓝屏之后置 1：ISR 不回放、入口不入队
  volatile LONG       Refused[RKG_HWFQ_LOGBUF_WHY_REASONS]; // SetFlipQueueLogBuffer 按原因码分别计次的拒绝次数
  volatile LONG       RefusedSeen;  // 位 = 已写过日志的原因码（RKG_HWFQ_LOGBUF_WHY_*）
  volatile LONG       BadSeen;      // 位 = RKG_DISP_HWFQ_BAD_*：该原因的原因行已经写出
  volatile LONG       BadCalls[RKG_DISP_HWFQ_BAD_COUNT];  // 按 RKG_DISP_HWFQ_BAD_* 分别计次的调用次数（含合并掉的）
  RKG_DISP_HWFQ_PEND  Pend[RKG_DISP_HWFQ_BAD_COUNT];       // 按 RKG_DISP_HWFQ_BAD_* 各一格的待写原因行（设备中断级置、DPC 写）
  RKG_DISP_HWFQ_SOURCE Src[RKG_DISP_SRC_COUNT];            // 每源的队列池与"最近一次执行的配置"
  RKG_DISP_HWFQ_CLK   Clk[RKG_DISP_TGT_COUNT];             // 每个目标的帧开始计数与帧长（ISR 记）
  volatile ULONG64    IsrNow;       // 这一次帧开始 ISR 取到的计数（生效记账写日志的时间戳）
  // 统计行：DPC 每 10 秒至多检查一次，某一层的计数与上一次写出的不同时写这一层的一行。停设备时另写一行合计。
  volatile ULONG64      StatsAt;                              // 上一次检查的时刻（100 ns；0 = 还没有检查过）
  RKG_DISP_HWFQ_STAT    StatsPrev[RKG_DISP_SRC_COUNT][RKG_HWFQ_LAYERS];  // 上一次写出的每层计数
  volatile LONG         Cancelled[RKG_DISP_SRC_COUNT][RKG_HWFQ_LAYERS];  // 取消 DDI 取走的项数
  volatile LONG         Flushed[RKG_DISP_SRC_COUNT][RKG_HWFQ_LAYERS];    // 清空丢掉的项数（每源每层，含记已取消的项）
  volatile LONG         FlushSeen;  // 位 = 该处已经写过清空行（RKG_DISP_HWFQ_FLUSH_*），此后只计数
  // 保持位的工作项：系统关掉 CRTC_VSYNC 而队列还有项时置 RKG_DISP_IRQ_HWFQ_HOLD，队列空了再撤。工作项由建上下文
  // 时分配、停止设备时等它空闲之后释放；同一时刻至多一个在排队或执行（WorkPending）。WorkItem 只由 DPC 排队。
  PIO_WORKITEM          WorkItem;
  volatile LONG         WorkPending;
  KEVENT                WorkIdle;     // 置位 = 没有工作项在排队或执行（停止设备时无超时地等它）
  volatile LONG         WorkMissing;  // 1 = 没有工作项可用（分配失败），原因行已经写过
  volatile LONG         WorkMissingCalls;  // 排不上工作项的次数
  // 取消 DDI 的日志行：设备中断级记进环（每次取消一行结果，或一类参数异常的原因行一格），DPC 写出。
  // CancelLogCalls 按源计取消次数（限频的序号）；CancelRefused 按原因计参数异常的调用次数，CancelRefusedSeen 的
  // 位 = 该类原因的原因行已经写过，此后只计数。
  volatile LONG         CancelLogSeq;
  volatile LONG         CancelLogRead;
  volatile LONG         CancelLogLost;
  RKG_DISP_HWFQ_CANCEL_LOG CancelLog[RKG_DISP_HWFQ_CANCEL_LOG_RING];
  volatile LONG         CancelLogCalls[RKG_DISP_SRC_COUNT];
  volatile LONG         CancelRefused[RKG_HWFQ_CANCEL_WHY_COUNT];
  volatile LONG         CancelRefusedSeen;
  // KeQueryPerformanceCounter 的频率（每秒的计数，0 = 还没取）：判晚要的名义帧长按它折算。
  volatile ULONG64      QpcFreq;
} RKG_DISP_HWFQ;

// 每口的就绪结论记录（Escape 0xE0E 与日志共用）。驱动在接上、提交与换模式之后写一行结论，字段留到这里，
// 下一次结论覆盖。At100ns 是结论时刻（GpuNow100ns），查询时据此算 AgeMs。写点在 PASSIVE、读点在 Escape（也是
// PASSIVE），两侧都持 Disp->Lock：写侧在锁内把 Seq 递增到奇数、整份填好字段、置 Valid、再把 Seq 递增到偶数，
// 读侧在同一把锁内先读 Seq、整份拷贝、再读 Seq，两次相同才采用。Seq 包住整份更新，即使某个写点以后不持锁，
// 读到读写之间的半份记录也不会被采用。
typedef struct _RKG_DISP_PORT_READY {
  volatile LONG Seq;                            // 序号：每次写记录前后各加 1（奇数 = 正在写）
  volatile LONG Valid;                          // 1 = 有一行结论
  ULONG   Ready;
  ULONG   ElapsedMs;
  ULONG64 At100ns;
  ULONG   Connected;
  ULONG   ScanOk;
  ULONG   HasEdid;
  ULONG   PreferredW;
  ULONG   PreferredH;
  ULONG   PreferredHz;
  ULONG   CommittedW;
  ULONG   CommittedH;
  ULONG   CommittedHz;
  ULONG   Step;
  CHAR    Receiver[RKG_DISP_READY_NAME_CHARS];
  CHAR    Reason[RKG_DISP_READY_REASON_CHARS];
} RKG_DISP_PORT_READY, *PRKG_DISP_PORT_READY;

typedef struct _RKG_DISP RKG_DISP, *PRKG_DISP;

// 一个源最近一次翻页送来的主表面（翻页记下，RKG_DISP.Flip.MainBuf）：地址、所属提交号与分配记录（读不到记录时按提交模式）。
// 翻页之外重写桌面窗口（休眠恢复、显示器唤醒，RkgDispDeskRewrite）按它与翻页同一个判定选写法。
typedef struct _RKG_DISP_MAIN_BUF {
  ULONG64 Pa;        // 段地址换算后的 PA；0 = 这个源还没有翻页记过
  ULONG64 Len;       // 整面长度：线性是行距 × 高，AFBC 是头加数据区的总长
  LONG    Seq;       // 这块缓冲所属的提交号（翻页时的 Src[].CommitSeq）
  ULONG   Layout;    // RKG_DISP_LAYOUT_*
  ULONG   Format;    // D3DDDIFORMAT
  ULONG   Width;     // 最近一次翻页写进窗口的源视图宽高（缩放/裁剪后的窗口源矩形，不等于分配宽高时按它恢复）
  ULONG   Height;
  ULONG   BufW;      // 分配宽高
  ULONG   BufH;
  ULONG   Pitch;     // 分配行距（字节）
  ULONG   Stereo;    // 1 = 分配是立体两层表面
  ULONG64 RightOffset; // 右视图在分配内的起点（字节）；非立体为 0
  ULONG64 RightPa;   // 最近一次翻页要给借来的右视图窗口扫的地址；0 = 这一帧不使用右窗
} RKG_DISP_MAIN_BUF;

// ---- 多平面翻页的日志记录（两个设扫描地址 DDI 的拒绝行与通过行） ----
// 每帧翻页在中断同步里进来，GpuLog 在 DIRQL 丢弃，所以拒绝行与通过行先记进 RKG_DISP 里的小环（MpoLog），DPC 在
// DISPATCH 写出来；PASSIVE 与 DISPATCH 进来的直接写。一条记一次调用：源、平面数、拒绝原因与返回码，加上最多三个
// 平面各自的层号、输入标志、分配、段内地址与物理地址、源与目标矩形和选中的窗口。写法见 dispout_mpo.c 的
// RkgDispMpoFlipLogPut 与 RkgDispMpoFlipLogDrain。
#define RKG_DISP_MPO_LOG_RING    8u     // 环的条数：DPC 每个垂直同步取一次，一帧之内的调用不会多于这些
#define RKG_DISP_MPO_LOG_PLANES  3u     // 一条最多记三个平面（每口最多三个平面，与 dispout_mpo.h 的 RKG_DISP_MPO_MAX_PLANES 同值）
#define RKG_DISP_MPO_LOG_WHY     320u   // 原因的补充说明（零结尾）：本体的原因 + 已写入的笔 + 由谁报完成
#define RKG_DISP_MPO_LOG_REJECT  1u
#define RKG_DISP_MPO_LOG_PASS    2u
#define RKG_DISP_MPO_LOG_SET     3u     // 第 3 版翻页收下后本源开着的叠加层变了（开或关），每次都写、不限频
#define RKG_DISP_MPO_LOG_RAW     4u     // 第 3 版调用的原始参数（诊断，限次，见 dispout_mpo.h 的 RkgDispCalcMpoRawDue）
#define RKG_DISP_MPO_LOG_OVERWRITE 5u   // 同一层在一笔生效之前被提两次（RkgDispCalcMpoSetOverwrite），前一次的编号被盖掉
// 记录里的窗口字段填"这一层没有窗口"的值：窗口编号 0 是 CLUSTER0 的合法编号，不能拿 0 当没有窗口，日志按窗口标签
// 把它写成 none（RkgDispCalcMpoWinLabel 对不认识的值回 "none"）。
#define RKG_DISP_MPO_LOG_WIN_NONE 0xFFFFFFFFu

typedef struct _RKG_DISP_MPO_LOG_PLANE {
  ULONG   Layer;        // LayerIndex
  ULONG   InFlags;      // InputFlags.Value（bit0 = Enabled）
  ULONG   Flags;        // PlaneAttributes.Flags.Value
  ULONG   Contexts;     // ContextCount
  ULONG   Segment;      // 上下文 0 的段号（没有上下文时 0）
  ULONG   Win;          // 选中的 VOP2 窗口（RKG_DISP_WIN_*，可以是 CLUSTER0；RKG_DISP_MPO_LOG_WIN_NONE = 没有窗口）
  ULONG64 Alloc;        // 上下文 0 的 hAllocation
  ULONG64 Addr;         // 上下文 0 的段内地址
  ULONG64 Pa;           // 光圈段内的扫描地址（不在光圈或换算不出时 0）
  ULONG64 PresentId;
  LONG    Src[4];       // SrcRect：left、top、right、bottom
  LONG    Dst[4];       // DstRect
  // 以下只有原始参数行（RKG_DISP_MPO_LOG_RAW）写出，其它行不读
  ULONG   Word4;        // 平面结构偏移 4 的 4 字节（LayerIndex 与 PresentId 之间的填充）
  ULONG   OutFlags;     // OutputFlags.Value
  ULONG   MaxLine;      // MaxImmediateFlipLine
  ULONG   PrivSize;     // DriverPrivateDataSize
  ULONG64 Ctx;          // 上下文 0 的 hContext
  LONG    Clip[4];      // ClipRect
  ULONG   Rotation;     // PlaneAttributes.Rotation
  ULONG   Blend;        // PlaneAttributes.Blend
  ULONG   ColorSpace;   // PlaneAttributes.ColorSpaceType
  ULONG   Stretch;      // PlaneAttributes.StretchQuality
  ULONG   SdrWhite;     // PlaneAttributes.SDRWhiteLevel
  ULONG   DirtyCnt;     // PlaneAttributes.DirtyRectCnt
} RKG_DISP_MPO_LOG_PLANE;

typedef struct _RKG_DISP_MPO_LOG_REC {
  volatile LONG          Seq;      // 环序号；0 = 空槽或正在写。写完最后填，读侧前后各读一次、相等才算完整
  ULONG                  Kind;     // RKG_DISP_MPO_LOG_REJECT、PASS、SET、RAW、OVERWRITE，或 dispout_mpo.c 里的
                                   // RKG_DISP_MPO_LOG_DESK_ONLY（只提层 0 的翻页这一行）
  ULONG                  Version;  // 1 或 3（哪一版设扫描地址）
  ULONG                  Source;
  ULONG                  Nth;      // 本源第几次拒绝（或第几次通过）
  ULONG                  Mpo;      // 开关 Mpo
  ULONG                  PlaneCount;
  ULONG                  Logged;   // P[] 里记了几个平面
  ULONG                  Port;     // 选中的口（RKG_DISP_PORT_COUNT = 没有）
  ULONG                  Plane;    // 拒绝时：造成拒绝的平面序号
  ULONG                  Layer;    // 拒绝时：那个平面的层号
  ULONG                  Reason;   // 拒绝时：RKG_DISP_MPO_FL_*；只提层 0 的翻页行：这一次的桌面混合值（0 不透明、
                                   // RKG_DISP_MPO_BLEND_ALPHA 预乘 Alpha、RKG_DISP_MPO_DESK_HIDDEN 隐藏）
  ULONG                  Field;    // 拒绝时：RKG_DISP_MPO_WF_*
  LONG                   Value;    // 拒绝时：字段的取值
  NTSTATUS               Status;   // 回给系统的值
  ULONG                  Close;    // 通过时：这次关掉的叠加层（位 0 = 层 1、位 1 = 层 2）；只提层 0 的翻页行：
                                   // 这一帧之后本口开着的叠加层（同位）
  CHAR                   Why[RKG_DISP_MPO_LOG_WHY];
  RKG_DISP_MPO_LOG_PLANE P[RKG_DISP_MPO_LOG_PLANES];
  ULONG                  SetOld;   // 集合变化时：调用前开着的叠加层（位 0 = 层 1、位 1 = 层 2）；只提层 0 的翻页行：
                                   // 层 0 在这一帧之前的状态（0 不透明、1 预乘 Alpha、2 隐藏）
  ULONG                  SetNew;   // 集合变化时：调用后开着的叠加层；只提层 0 的翻页行：层 0 在这一帧的状态（同上）
  ULONG64                CloseId[2]; // 集合变化时：层 1、层 2 这一笔关层带的 PresentId（0 = 没有），随同一笔生效后报
  // 以下只有原始参数行（RKG_DISP_MPO_LOG_RAW）写出：调用本身的字段与这次调用的分类
  ULONG                  RawKind;      // RKG_DISP_MPO_RAW_KIND_*
  ULONG                  RawIrql;      // 进入 DDI 时的 IRQL
  ULONG                  RawInFlags;   // DXGKARG_...3.InputFlags.Value
  ULONG                  RawOutFlags;  // DXGKARG_...3.OutputFlags.Value
  ULONG                  RawDuration;  // Duration
  ULONG                  RawPostFlags; // pPostComposition->Flags.Value（没有后合成时 0）
  ULONG64                RawPost;      // pPostComposition 指针值（0 = 没有）
  ULONG64                RawHdr;       // pHDRMetaData 指针值（0 = 没有）
  ULONG64                RawTarget;    // TargetFlipTime
  LONG                   RawPostSrc[4];
  LONG                   RawPostDst[4];
  ULONG                  RawPostRot;   // pPostComposition->Rotation
  ULONG                  RawPostLine;  // 合成后参数变了才写的这一条是本源第几条（RkgDispCalcMpoFlipPostDue）；0 = 不是
} RKG_DISP_MPO_LOG_REC;

// ---- 内容类型与线路状态（DxgkDdiSetTargetContentType） ---------------------------------------------------------------
// 本口最后一次真正写成的 AVI 参数。系统只换内容类型时，驱动按同一帧重建 17 个字节，所以模式 VIC、AVI 实际写的
// VIC、量化范围与色度跟着记一份（线路编码只记在 Wire.Port[]）；Qs/Qy/Source 只给量化范围那一行日志用。Valid = 1 表示本口写成过 AVI。
// 写在 PASSIVE、持 Disp->Lock。
typedef struct _RKG_DISP_AVI_LAST {
  ULONG Valid;      // 1 = AviLast 有本口写成过的 AVI
  ULONG Vic;        // 那次点亮模式的 CTA VIC（量化范围规则与日志用）
  ULONG AviVic;     // 那次 AVI 实际写的 VIC（重建同一帧按它）
  ULONG Q;          // 那次 AVI 的量化范围（RKG_DISP_AVI_RANGE_*）
  ULONG Qs;         // 那次 AVI 的 QS（日志用）
  ULONG Qy;         // 那次 AVI 的 QY（日志用）
  ULONG Source;     // 那次 AVI 的量化范围来源（RKG_DISP_AVI_SRC_*）
  ULONG Colorimetry; // 那次 AVI 的色度（0 = 不写、1 = BT.2020）；只换内容类型时按它重建同一帧
} RKG_DISP_AVI_LAST, *PRKG_DISP_AVI_LAST;

// HDMI 厂商信息帧每口的状态。OFF 也覆盖从没发过；3D 是 video format 2 / 帧封装，
// 2D 是离开立体后的 video format 0 尾随帧。
#define RKG_DISP_VSI_STATE_OFF         0u
#define RKG_DISP_VSI_STATE_3D          1u
#define RKG_DISP_VSI_STATE_2D_TRAILER  2u
// 清使能或读返回失败之后不知道硬件是否还在发；它不是"确定没发"，下一次非立体编程仍会补 2D 尾随帧，
// 关停仍会再清一次使能。
#define RKG_DISP_VSI_STATE_UNKNOWN     3u

typedef struct _RKG_DISP_DRM_STATE {
  ULONG   On;        // 1 = DRMI_TX_EN 置着，信息帧在发
  ULONG   Valid;     // 1 = Frame 是本口最后写成的帧
  ULONG   Seq;       // 最后写成的帧的序号（调用方给的待写序号）
  ULONG   Attempt;   // 热插拔线程最近一次尝试写的序号（写失败也记，避免每拍重试刷日志）
  ULONG   Repeat;    // 同一帧重写的次数（只计数，不再写换帧日志）
  uint8_t Frame[RKG_DISP_DRM_FRAME_BYTES]; // 最后写成的 30 字节帧
} RKG_DISP_DRM_STATE, *PRKG_DISP_DRM_STATE;

// 每口最后写成的线路编码、位深、AVI 的 IT 内容位与 CN 字节，给 0xE03 出参末尾的 wire 块（gpudiag disp）。只在驱动
// 真的写过控制器配置、GRF 编码或 AVI 时更新；内容是"已生效"的那一份，请求没写成时这里保持旧值（下一次写 AVI
// 自动重试）。写在 PASSIVE、持 Disp->Lock；诊断只读。
typedef struct _RKG_DISP_WIRE_PORT_STATE {
  ULONG Valid;       // 1 = 本驱动在这个口上写过线路编码
  ULONG Encoding;    // RKG_DISP_WIRE_*
  ULONG Bits;        // 控制器输入位深：8、10 或 12
  ULONG ColorSpace;  // 目标记录的输出色彩空间（RKG_DISP_SET_TIMING_CS_*）；RKG_DISP_WIRE_CS_NOT_SET = 未定
  ULONG ContentType; // 目标记录的内容类型（RKG_DISP_CONTENT_*）；RKG_DISP_CONTENT_NONE = 没有收到过请求
  USHORT ContentItc; // 最后一次真正写进 AVI 的 IT 内容位（0 或 1，数据字节 3 的 bit7）
  USHORT ContentCn;  // 最后一次真正写进 AVI 的 CN 字节（0x00/0x10/0x20/0x30，数据字节 5 的 [5:4]）
} RKG_DISP_WIRE_PORT_STATE, *PRKG_DISP_WIRE_PORT_STATE;

#define RKG_DISP_WIRE_STATE_VERSION 1u
#define RKG_DISP_WIRE_CS_NOT_SET   0xFFFFFFFFu   // wire 块的 ColorSpace：SetTimings = 0 或目标记录无效

// 0xE03 出参末尾追加的 wire 块：开关 SetTimings 与 FirstPortModeset 的生效取值（0 或 1），加每口一份线路状态。
// 位置在 RKG_DISP_MPO_DDI_STATE（出参偏移 888）之后，只在调用方的缓冲容得下整块时才写。
typedef struct _RKG_DISP_WIRE_STATE {
  ULONG                     Size;              //   0 sizeof(RKG_DISP_WIRE_STATE) = 64
  ULONG                     Version;           //   4 RKG_DISP_WIRE_STATE_VERSION
  ULONG                     SetTimings;        //   8 开关 SetTimings 的取值（驱动加载时定下，0 或 1）
  ULONG                     FirstPortModeset;  //  12 开关 FirstPortModeset 的取值（0 或 1）
  RKG_DISP_WIRE_PORT_STATE  Port[RKG_DISP_PORT_COUNT];   // 16 每口一份，下标 = 端口号
} RKG_DISP_WIRE_STATE, *PRKG_DISP_WIRE_STATE;

// 这一块的长度就是 0xE03 里旧读者认的字节数。
C_ASSERT(sizeof(RKG_DISP_WIRE_STATE) == 64);

// 目标 2（DP）的线路记录（RKG_DISP 的 DpWire）。与 RKG_DISP_WIRE_PORT_STATE 同义，只留换模式与点亮
// 要用的三项：这一口现在按什么编码、位深与输出色彩空间出图。Valid = 1 表示本驱动已按这一份给 VP0 与 DP0 配过；换模式
// 失败、D3 与停止设备时按 DpAppliedValid 一起清 0。写在 PASSIVE、持 Disp->Lock。
typedef struct _RKG_DISP_DP_WIRE {
  ULONG Valid;       // 1 = 本驱动在这个目标上按下面三项配过 VP0 与 DP0
  ULONG Encoding;    // RKG_DISP_WIRE_*
  ULONG Bits;        // 8 或 10
  ULONG ColorSpace;  // 点亮时用的输出色彩空间：0（G22_P709）或 12（G2084_P2020）；换模式按它判色彩空间变没变
} RKG_DISP_DP_WIRE, *PRKG_DISP_DP_WIRE;

// 目标 2 的组 2（HDR 静态元数据 SDP）写到哪一份元数据。与两个 HDMI 口的 RKG_DISP_DRM_STATE 的 Seq、
// Attempt 同义，帧本身不存（换帧只按序号判）。写在 PASSIVE、持 Disp->Lock；热插拔线程与点亮都读它。
typedef struct _RKG_DISP_DP_HDR {
  ULONG Seq;      // 组 2 最后写成的帧的元数据序号（0 = 写的是缺省帧）
  ULONG Attempt;  // 最近一次尝试写的序号：写失败也记，同一个序号不每拍重试
} RKG_DISP_DP_HDR, *PRKG_DISP_DP_HDR;

// 一个视频端口的点亮记录（dispout_vop2.c 的 RkgDispVpLightUp 写、RkgDispVpStandby 撤回）：点到哪一步与撤回要写回的
// 进入前值。在 RKG_DISP 的 VpEntry[口] 里，初值 0 = 没点亮（上下文分配时清零）。
#define RKG_DISP_VP_ST_CRU  0x1u    // CRU 的 dclk 源已切到本口 PHY 的像素时钟
#define RKG_DISP_VP_ST_IF   0x2u    // 接口位（VOP_GRF、VO1_GRF、DSP_IF_EN/CTRL）已写
#define RKG_DISP_VP_ST_VP   0x4u    // VP 时序已写、未进待机撤回

typedef struct _RKG_DISP_VP_ENTRY {
  uint32_t Stage;         // RKG_DISP_VP_ST_* 的或；0 = 没点亮（或已全部撤回）
  uint32_t ClkSel112;     // CRU 本口 dclk 源寄存器进入前值（撤回只写回本口字段）
  uint32_t VopCon2;       // VOP_GRF VOP_CON2 进入前值
  uint32_t Vo1Con0;       // VO1_GRF CON0 进入前值
  uint32_t DspIfEn;       // VOP2 DSP_IF_EN 进入前值
  uint32_t DspIfCtrl;     // VOP2 DSP_IF_CTRL 进入前值
} RKG_DISP_VP_ENTRY;

// 第二个口桌面窗口的绑定记录（dispout_vop2.c 的 RkgDispLayerBindCommon 写、RkgDispLayerUnbind 读）：撤回要把窗口写入前的
// 使能位与格式位写回。在 RKG_DISP 的 LayerEntry 里，初值 0 = 没绑（上下文分配时清零）。
typedef struct _RKG_DISP_LAYER_ENTRY {
  uint32_t Window;        // 绑定中的窗口编号
  uint32_t Port;          // 绑定中的端口
  uint32_t EntryCtrl;     // 写入前的 REGION0_CTRL（撤回写回 WIN_EN 与格式位）
  BOOLEAN  On;            // 1 = 窗口写过（撤回要先关窗口）
} RKG_DISP_LAYER_ENTRY;

// ---- 每口的帧长引擎（dispout_vrr.c） ------------------------------------------------------------------------
// 一个视频端口一份，按目标号索引：0 = 第一个 HDMI 口（VP2）、1 = 第二个 HDMI 口（VP1）、2 = DP 目标（VP0）。
// 一台显示器的可变刷新率是它自己的事，DP 口也要能拉长前肩，所以引擎按三个目标各一份，而不是按
// RKG_DISP_PORT_COUNT（只有两个 HDMI 口）。每份记着正在扫的那组名义时序、最长帧与当前模式。向系统报的刷新率
// 始终由名义时序决定，可变刷新率与呈现时长只改 DSP_VTOTAL_VS_END 的高 16 位，所以三种模式的画面几何不变。
// 并发：模式、名义时序、VtotalMax 与"过期"位（Stale）由 PASSIVE 的提交模式写、经中断同步发布（RkgDispMpoRecSync），
// 扫描期间只有 RkgDispVrrWriteVtotal 改 dsp_vtotal（在中断同步里），它只写 CurVtotal 与计数。计数的写方都在中断
// 同步里（ISR 或与 ISR 串行的翻页路径），停设备时只读。
#define RKG_DISP_VRR_TARGETS      3u   // 引擎的端口数 = 目标数，索引即目标号（0、1 两个 HDMI 口与 2 = DP）
#define RKG_DISP_VRR_INDEX_DP     2u   // DP 目标的引擎下标，与 RKG_DISP_TGT_DP 同值

typedef struct _RKG_DISP_VRR_PORT {
  ULONG Mode;              // RKG_VRR_MODE_*
  ULONG Stale;             // 1 = 时序写组进行中或还没有名义时序：引擎不写 VTOTAL_VS_END
  ULONG Vnom;              // 名义一帧的总行数（正在扫的那组时序）
  ULONG VsEnd;             // 场同步结束行（写 VTOTAL_VS_END 的低 13 位）
  ULONG VtotalMax;         // 最长帧的总行数（按链路的最低垂直频率算）
  ULONG PclkKhz;           // 像素时钟（kHz）
  ULONG Htotal;            // 一行的总像素数
  ULONG VactSt;            // 场有效区起始行
  ULONG VactEnd;           // 场有效区结束行
  ULONG CurVtotal;         // 最近一次经 RkgDispVrrWriteVtotal 写下去的 dsp_vtotal；0 = 不知道
  ULONG FsWriteValid;      // 1 = 下一次帧开始要写 FsWrite
  ULONG FsWrite;           // 帧开始要写下的 dsp_vtotal（0 = 不写）
  // 停设备时一行写全的计数。
  ULONG CntNoTear;         // 不撕裂立即翻页的笔数
  ULONG CntWroteNominal;   // 写了名义值（Vnom）的次数
  ULONG CntWroteLineGuard; // 写了"当前行 + 保护行数"的次数
  ULONG CntNoWrite;        // 判定为不写的次数（范围与当前行两种）
  ULONG CntFixed;          // 固定模式下帧开始写入的次数
  ULONG CntVcntRetries;    // 读当前行时连读不成立的次数
  ULONG CntStaleSkips;     // 因"过期"位而没有写的次数
  // 日志去重（这几个只有 PASSIVE 的提交模式与清空点读写）。
  ULONG TimingSeen;        // 1 = 已写过一次名义时序行；时序变化时再写
  ULONG ResetSeen;         // 位 = 这一口已写过清空行（bit = RKG_DISP_VRR_RESET_*）
  ULONG WarnSeen;          // 位 0 = 已写过一次"名义时序不可用"的 W 行；位 1 = 已写过一次"没有生效模式"的 I 行
} RKG_DISP_VRR_PORT, *PRKG_DISP_VRR_PORT;

// 引擎的端口数就是目标数，DP 的下标就是目标 2：与公共的源/目标计数同源，改了一处另一处编不过。
C_ASSERT(RKG_DISP_VRR_TARGETS == RKG_DISP_TGT_COUNT);
C_ASSERT(RKG_DISP_VRR_INDEX_DP == RKG_DISP_TGT_DP);

// ---- 周期帧通知（dispout_pfn.c） -----------------------------------------------------------------------------------
// 每个目标 4 项、共 3 个目标，表在上下文里预分配（建通知的 DDI 不分配内存）。hNotification 是表下标加魔数，
// 毁通知只按编码查表，不解引用系统给的句柄。表与计数在这一节的结构里，只有 Disp->Lock 内改；ISR 只读 Used 与
// FsLine 一类单字。一个目标上的通知共用一条比较行（每个 VP 只有一个 LINE_FLAG 的 NUM1），所以同一目标最多 4 项、
// 行号必须相同。
#define RKG_DISP_PFN_FREE        0xFFFFFFFFu   // Entry[].Target 的空项标记
#define RKG_DISP_PFN_FS_UNSET    0xFFFFFFFFu   // FsLogged / FsUsed 还没有值
// 每目标一位：待报的行标志 1、帧开始行要写一行日志、帧开始行变了要重算 NUM1、帧开始行读到过。
#define RKG_DISP_PFN_BIT(Target) (1u << (Target))
// 拒绝的原因种类（RKG_DISP_PFN.RejectSeen 的位，日志去重用）。
#define RKG_DISP_PFN_REJ_INVALID   0u   // 参数不合格：参数块为空、没有显示上下文、目标号越界、Time 超过 32 位
#define RKG_DISP_PFN_REJ_TIME      1u   // Time 长于一帧
#define RKG_DISP_PFN_REJ_LINE      2u   // 本目标已有通知而比较行不同
#define RKG_DISP_PFN_REJ_FULL      3u   // 本目标已有 4 个通知
#define RKG_DISP_PFN_REJ_HANDLE    4u   // 毁通知的句柄查不到
#define RKG_DISP_PFN_REJ_NOTIMING  5u   // 不是拒绝：登记成功但本目标还没有名义时序，没有比较行（同一组去重位）
#define RKG_DISP_PFN_REJ_COUNT     6u

typedef struct _RKG_DISP_PFN_ENTRY {
  ULONG   Target;            // 目标号；RKG_DISP_PFN_FREE = 空项
  ULONG   NotificationID;    // 系统给的编号，上报类型 14 时原样交回
  ULONG64 Time;              // 系统给的 VSync 之前的偏移（100 ns）
  ULONG   Line;              // 换计算的比较行（写进 LINE_FLAG 的 NUM1）
} RKG_DISP_PFN_ENTRY, *PRKG_DISP_PFN_ENTRY;

typedef struct _RKG_DISP_PFN {
  RKG_DISP_PFN_ENTRY Entry[RKG_PFN_COUNT];
  ULONG  Used[RKG_DISP_TGT_COUNT];              // 每个目标的通知项数（锁内写，ISR 只读）
  // 帧开始（场）中断触发时读到的当前行。FsLogged 由 DPC 写、FsUsed 由工作项写，两者初值都是 FS_UNSET：
  // ISR 与它们不同就置日志位或"要重算"位。
  ULONG  FsLine[RKG_DISP_TGT_COUNT];
  ULONG  FsLogged[RKG_DISP_TGT_COUNT];
  ULONG  FsUsed[RKG_DISP_TGT_COUNT];
  // 位 = RKG_DISP_PFN_BIT(目标号)。ISR 置，DPC 与工作项取走。
  volatile LONG Pending;                         // 有一行行标志 1 中断待上报
  volatile LONG FsLog;                           // 帧开始行要写一行日志
  volatile LONG FsDirty;                         // 帧开始行变了，要在 PASSIVE 重算 NUM1
  volatile LONG FsKnown;                         // 帧开始行读到过（清空点清）
  // 1 = 停设备已经撤掉行标志 1（RkgDispPfnMask）：之后不再写比较行、不再开中断，工作项与建通知都不再访问寄存器。
  volatile LONG Masked;
  // 停设备时每目标一行写全的计数。
  volatile LONG Created[RKG_DISP_TGT_COUNT];
  volatile LONG Destroyed[RKG_DISP_TGT_COUNT];
  volatile LONG Rejected[RKG_DISP_TGT_COUNT];
  volatile LONG LineIrqs[RKG_DISP_TGT_COUNT];
  volatile LONG Notified[RKG_DISP_TGT_COUNT];
  // 拒绝行的去重：下标是目标号，最后一项（RKG_DISP_TGT_COUNT）放目标号还没判过的原因；位 = RKG_DISP_PFN_REJ_*。
  // 同一原因只在第一次写一行，之后只计数（Rejected 与停设备的计数行）。
  volatile LONG RejectSeen[RKG_DISP_TGT_COUNT + 1];
  // 重算行号的工作项：同一时刻至多一个在排队或执行（WorkPending），停止设备时等它空闲。
  PIO_WORKITEM  WorkItem;                        // NULL = 没有（设备启动时分配失败，或已经停止）
  KEVENT        WorkIdle;
  volatile LONG WorkPending;
  volatile LONG WorkMissingSeen;
  volatile LONG WorkMissingCalls;
} RKG_DISP_PFN, *PRKG_DISP_PFN;

// 句柄的低 4 位是表下标（RKG_PFN_HANDLE_MAGIC 的编码），表长不能超过它；镜像的行标志位右移就是端口位图。
C_ASSERT(RKG_PFN_COUNT <= 16u);
C_ASSERT((RKG_DISP_IRQ_LINE1_ALL >> RKG_DISP_IRQ_LINE1_SHIFT) == RKG_DISP_TGT_MASK_ALL);
C_ASSERT((RKG_DISP_IRQ_LINE1_ALL & (RKG_DISP_VOP2_INT_FS_FIELD | RKG_DISP_IRQ_PORT1 | RKG_DISP_TGT_BIT_DP |
                                   RKG_DISP_IRQ_HWFQ_HOLD)) == 0u);

// 热插拔线程 RkgDispHpdThread 一次等待的对象个数：停止事件、连接器状态变化、第一个口延迟断开上报、系统的轮询请求。
// 线程栈上的等待对象数组与 RKG_DISP 的 HpdWaitBlocks 都按它定长。
#define RKG_DISP_HPD_WAIT_OBJECTS  4u

// CLUSTER0 的搬口（RkgDispCluster0Move）执行步骤失败的原因，按此分格记次数、每种只写第一次日志。纯函数给出的三种拒绝
// （RKG_DISP_CL0_*）写在搬口入口的那一行，这几格是执行步骤时的失败。
#define RKG_DISP_CL0_REJ_CLOSE     0u   // 关窗口那一步：提交位没自清，或读回使能位还是 1
#define RKG_DISP_CL0_REJ_WRITE     1u   // 写两笔那一步：超时，或 OVL_PORT_SEL 读回不等于目标值
#define RKG_DISP_CL0_REJ_ORDER     2u   // 层序那一笔：提交超时，或两个寄存器读回不等于目标值
#define RKG_DISP_CL0_REJ_ENABLE    3u   // 按池核对 CLUSTER0 不过（原因行由 RkgDispMpoPoolEnable 写）
#define RKG_DISP_CL0_REJ_COUNT     4u

// =====================================================================================================================
// 28 个子状态结构：RKG_DISP 里按子状态机分组的成员（成员名与起点相同，引用写成 Disp-><子结构>.<成员>）。
//   按 NEW-kdv-2 的四层排列：L1 硬件原语 → L2 服务 → L3 状态机 → L4 DDI 前端。每个结构里的成员、附注与分节注释原样
//   取自 RKG_DISP，次序同原结构体；一节的成员分到几处时，分节注释在每一处各留一份。并发口径见各节与各成员的原注释。
// =====================================================================================================================

// L1 硬件原语 · Vop2Io：VOP2 寄存器访问：读缓存、OVL 选择缓存、第一个口的写组、慢路径等待定时器。
//   收进 9 个原成员；主要写者（产品代码的写点数）：dispout_vop2.c(15) dispout_mode.c(6) dispout_core.c(3)。
typedef struct _RKG_DISP_VOP2IO_ST {
  // ---- 寄存器映射 ----
  // VOP2 软件寄存器缓存（区间与编码见 dispout_regs.h 的 RKG_DISP_VOP2_CACHE_*）。只经 dispout_vop2.c 的访问层读写：
  // RkgDispVop2WriteReg 写硬件并记下值，RkgDispVop2ReadCached 取记下的值（没有记下时读硬件并填入）。
  // 任意 IRQL；格的更新用 64 位原子操作。恢复接管时 RkgDispVop2CacheDrop 整段清空（固件可能改过寄存器）。
  volatile LONG64 Vop2Cache[RKG_DISP_VOP2_CACHE_SLOTS];
  // 两个共享的层序寄存器 OVL_LAYER_SEL、OVL_PORT_SEL 最后写入的值（Linux 的 old_layer_sel、old_port_sel [参考:
  // ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:914、rockchip_vop2_reg.c:2161、:2187]）。两个寄存器随 OVL_CTRL [31:30]
  // 选定的那个 VP 的帧同步生效，生效之前读回旧值，所以层序计划以这里为底，不读硬件。WriteReg 写这两个偏移时记下；
  // OvlValid 的 bit0（LAYER_SEL）、bit1（PORT_SEL）为 0 时 RkgDispVop2OvlRead 从硬件取一次填入。CacheDrop 一并清掉。
  // 写入方都在 PASSIVE、持 Disp->Lock 或在设备启停的单线程里。
  ULONG OvlLayerSel;
  ULONG OvlPortSel;
  ULONG OvlValid;
  // 第一个口整组写回的 VOP2 写组（dispout_mode.c）：项表里 VOP2 主窗的各项与扫描地址先排进这里，再连同本口 CFG_DONE 经
  // RkgDispVop2CommitSync 在中断同步里一笔写完，与翻页串行。写回在 Disp->Lock 里或设备启停的单线程里，同一时刻只有一次。
  RKG_DISP_WIN_WRITE Port0WbW[RKG_DISP_SNAP_ITEM_COUNT + 2u];
  ULONG Port0WbN;
  ULONG Port0WbOn;             // 1 = 正在排写组：VOP2 的项进 Port0WbW，不直接写

  // ---- 慢路径等 VOP2 生效的高分辨率定时器（追加在结构体末尾） ----
  // RkgDispVop2Wait 每等一步用它：到期置 Vop2Tick，做法照 group.c 的 RkgCsgAckSleep（高分辨率定时器不受系统时钟节拍
  // 取整，开发板实测 KeDelayExecutionThread 的 5 ms 实际落在 9～16 ms）。分配不到时 Vop2Timer 为 NULL，等待退回
  // KeDelayExecutionThread。RkgDispDestroy 删除。
  PEX_TIMER             Vop2Timer;
  KEVENT                Vop2Tick;           // 定时器到期时置位（RkgDispVop2TimerFire）
} RKG_DISP_VOP2IO_ST;

// L1 硬件原语 · Desk：桌面窗口：每口当前窗口、布局、几何与层 0 记录、第一个口换窗口计数、第二个口绑定、VP 点亮记录、
//   CLUSTER0 归属。
//   收进 19 个原成员；主要写者（产品代码的写点数）：dispout_vop2.c(45) dispout_flip.c(8) dispout_core.c(6) dispout_mode.c(6)。
typedef struct _RKG_DISP_DESK_ST {
  // ---- 每口当前桌面窗口（追加在结构体末尾） ----
  // DeskCluster 是注册表开关 DeskCluster 的原始位掩码（RKG_DISP_DESK_CL_*，见 dispout_regs.h）；建立显示上下文
  // 时读一次，之后只读。DeskWin[Port] 是该口"当前桌面窗口"（RKG_DISP_WIN_*）：翻页的写点与中断读回按它取 MST
  // 偏移（RkgDispCalcDeskMstOff），桌面绑定与解绑按它选窗口（RkgDispCalcBindWindow）。只在端口没出图的上下文里
  // 改：建立时按 DeskCluster 定值（此刻两口都没出图）；第一个口接管之后的换窗由那条路径改。
  ULONG                 DeskCluster;
  ULONG                 DeskWin[RKG_DISP_PORT_COUNT];

  // ---- 每口桌面窗口当前的布局与格式（追加在结构体末尾） ----
  // 翻页与慢路径写完桌面窗口之后用 InterlockedExchange 写。读它的有三处：翻页按它判本帧写整张表还是只写地址，慢路径
  // 打开桌面窗口（绑定与换窗）按它选线性或 AFBC 的打开表，停机交回保留第二个口时按它判要不要先把 AFBC 的 CLUSTER1
  // 写成线性。蓝屏画面不读它：蓝屏一律把各口窗口切到线性的蓝屏缓冲。
  // 低 16 位是布局（RKG_DISP_LAYOUT_*），高 16 位是本口正在扫的那块缓冲的格式（D3DDDIFMT_*）。0 = 还没记过：
  // 按"线性、格式与本帧相同"处理（桌面窗口由固件或图层绑定按 ARGB8888 线性打开）。
  volatile LONG         DeskState[RKG_DISP_PORT_COUNT];

  // ---- 第一个口换桌面窗口的计数与最近一次结果（追加在结构体末尾，诊断用） ----
  // 写点只在换窗执行函数里（PASSIVE：StartDevice 与停止设备的单线程上下文，以及换模式第 6 步——那里持 Disp->Lock，
  // WDDM 在提交与设时序期间不调别的 DDI；计数用 Interlocked，原因串不拿锁——几个调用点互不并发）。读点在 0xE03
  // （PASSIVE），可能读到半更新的组合，只用于诊断，不参与任何判据。
  // 方向下标：0 = 换到 CLUSTER2（接管之后、换模式第 6 步）、1 = 换回 ESMART2（停止设备与交回固件之前、整组写回之前）。
  volatile LONG         DeskSwTries[2];
  volatile LONG         DeskSwOk[2];
  volatile LONG         DeskSwLastDir;      // 最近一次的方向（0/1），没有换过时 -1
  volatile LONG         DeskSwLastResult;   // 最近一次的结果码（RKG_DISP_DESK_R_*，dispout_regs.h 的桌面窗口一节）
  CHAR                  DeskSwLastWhy[RKG_DISP_DESK_WHY_CHARS];   // 最近一次的原因名（零结尾）
  // 两个窗口都关着时把记录搬到 CLUSTER2（RkgDispPort0DeskToClusterClosed，接管与换模式第 6 步）没搬成时写过 W 行的原因
  // 位图（位 = 1 << 结果码 RKG_DISP_DESK_R_*）：每次换模式都会走到第 6 步，同一原因只写第一次，之后的次数计在
  // DeskSwTries[0] 与 DeskSwOk[0] 之差里、最近一次的结果码在 DeskSwLastResult（都进 0xE03 尾块）。设备生命期内不清。
  volatile LONG         DeskClosedSeen;

  // ---- 每口桌面窗口的窗口几何记录（追加在结构体末尾） ----
  // 两个口的待写描述（第一个口 RkgDispPort0DeskWant、第二个口 RkgDispPort1DeskWant）与第二个口的绑定记下的那一份：
  // 源宽高、行距、本口有效区与缩放计划。翻页写整张 AFBC 表时按它填源矩形、目标矩形与
  // 缩放（RkgDispVop2DeskTableWrites），与线性表取同一份几何。写入方在 PASSIVE、持 Disp->Lock；读取方是翻页，可能在
  // DISPATCH 或 DIRQL，不拿锁。所以按序号保护（RkgDispDeskGeomPublish）：写入前后 DeskGeomSeq 各加 1，奇数表示正在改写；
  // 读取前后各读一次序号，两次不同或为奇数时这一次读到的不用。DeskGeomValid = 1 时 DeskGeom 有效；上下文建立时全为 0。
  volatile LONG         DeskGeomSeq[RKG_DISP_PORT_COUNT];
  ULONG                 DeskGeomValid[RKG_DISP_PORT_COUNT];
  RKG_DISP_WIN_GEOM     DeskGeom[RKG_DISP_PORT_COUNT];

  // ---- 每口"上一次写进桌面窗口的层 0 几何"（追加在结构体末尾） ----
  // 翻页一侧的状态，与上面的窗口几何记录分开：翻页写整张表时记下这一次写进桌面窗口的层 0 几何（整幅 1:1 按
  // 窗口几何记录写记 Whole = 1，带缩放按复合后的几何记），下一次翻页的层 0 几何与它相同就只换扫描地址，不同
  // 就按新几何重写整张表（见 dispout_flip.c 的每帧写点与 dispout_vop2.c 的 RkgDispVop2DeskTableWritesL0）。
  // 只有翻页一侧读写（每帧路径在 DISPATCH 或 DIRQL、慢路径在 PASSIVE，都经中断同步写组，同一口串行），不拿锁；
  // 按序号保护防半份（写法与 DeskGeomSeq 相同）。WantSeq 记写表时的窗口描述提交号：换模式与第二个口绑定换过
  // 描述之后，第一次翻页必写整张表（照现行）。桌面窗口被关掉时 Valid 清 0（RkgDispDeskClose），下一笔翻页重写
  // 整张表把窗口重开。上下文建立时全为 0（下一次翻页写整张表）。
  volatile LONG         DeskL0Seq[RKG_DISP_PORT_COUNT];
  RKG_DISP_DESK_L0      DeskL0[RKG_DISP_PORT_COUNT];

  // ---- 视频端口的点亮记录（追加在结构体末尾） ----
  // 每口一份（RKG_DISP_VP_ENTRY）。点亮与撤回在 Disp->Lock 内写；RkgDispVpLit 在任意 IRQL 只读 Stage。
  RKG_DISP_VP_ENTRY     VpEntry[RKG_DISP_PORT_COUNT];

  // ---- 第二个口桌面窗口的绑定记录（追加在结构体末尾） ----
  // RKG_DISP_LAYER_ENTRY。绑定与撤回都在 Disp->Lock 内读写。
  RKG_DISP_LAYER_ENTRY  LayerEntry;

  // ---- CLUSTER0 的归属与搬口的记录（追加在结构体末尾） ----
  // Cl0Vp：CLUSTER0 现归哪个视频端口（OVL_PORT_SEL 的 cluster0_sel_port 字段的值，0 = VP0、1 = 第二个口的 VP1）。
  // 启动的划分、搬口成功与整组写回之后按读回值写；日志与诊断按它报"CLUSTER0 现归谁"。
  // Cl0LastResult：最近一次搬口的结论（RKG_DISP_CL0_*；启动的划分不写它）。
  // Cl0MoveRejects：搬口执行步骤失败的数量，按原因（RKG_DISP_CL0_REJ_*）分格，同一原因只写第一次日志。
  ULONG                 Cl0Vp;
  uint32_t              Cl0LastResult;
  volatile LONG         Cl0MoveRejects[RKG_DISP_CL0_REJ_COUNT];
} RKG_DISP_DESK_ST;

// L1 硬件原语 · Color：Gamma 查找表与 3D 查找表（CTM）的执行层状态与计数。
//   收进 21 个原成员；主要写者（产品代码的写点数）：dispout_color.c(31) dispout_core.c(1)。
typedef struct _RKG_DISP_COLOR_ST {
  // ---- 寄存器映射 ----
  // 3D 查找表的执行层状态（每口一块 DMA 缓冲、缓存矩阵、结果码计数）。开关 ColorTransform 不是 1 时
  // RkgDispCtmCreate 一笔不写、不分配，字段保持初值。字段只在 PASSIVE、持 Disp->Lock 时改；诊断只读。
  RKG_DISP_CTM Ctm;
  // 装表层状态。GammaPortOn = 1 表示这个口的表装着；GammaPortCount 只数成功装表；
  // GammaPortLast 存最后一次结果码（RKG_DISP_GAMMA_*），失败的装表也写。RkgDispCreate 把两个口预置为
  // RKG_DISP_GAMMA_OFF_OK（5，"table off"）：0 是"装表成功"，池清零后的 0 不能当"还没装过表"。
  // GammaPortFirstRead 保证"表能不能读回"的结论每个口只记一次。
  // 同一原因只写第一次。GammaFailSeen 每个口一张位图
  // （位 = 1 << RKG_DISP_GAMMA_*），GammaFailCount 是每个口每个原因的总次数（含写日志的那次），
  // 留给停止设备的颜色计数行。端口号越界没有口可归，用 GammaBadPortSeen/Count 两格。
  // 写都在 PASSIVE、持 Disp->Lock；诊断只读。
  ULONG GammaPortOn[RKG_DISP_PORT_COUNT];
  ULONG GammaPortCount[RKG_DISP_PORT_COUNT];
  ULONG GammaPortLast[RKG_DISP_PORT_COUNT];
  ULONG GammaPortFirstRead[RKG_DISP_PORT_COUNT];
  ULONG GammaFailSeen[RKG_DISP_PORT_COUNT];
  ULONG GammaFailCount[RKG_DISP_PORT_COUNT][RKG_DISP_GAMMA_REASONS];
  ULONG GammaBadPortSeen;
  ULONG GammaBadPortCount;
  // 装表与关表的时机。GammaPortPending = 1 表示硬件可能还没跟上期望状态（口不在出帧、提交失败或延后），
  // 下一次点亮、换模式或电源恢复再下发。GammaCur 是这个口期望装上的 1024 项（未压缩）；GammaCurValid = 1 表示期望
  // 状态是开表。两项都由 RkgDispColorApply 按期望状态（GammaUser 与 QuantCompress）刷新，不在别处改。
  // GammaPortCount 仍然只数成功装表的次数，给诊断用。
  // GammaEventSeen/Count 是时机判定的原因位图与计数（位 = 1 << RKG_DISP_GAMMA_WHY_*），同一原因只写第一次日志。
  ULONG GammaPortPending[RKG_DISP_PORT_COUNT];
  ULONG GammaCurValid[RKG_DISP_PORT_COUNT];
  ULONG GammaCur[RKG_DISP_PORT_COUNT][RKG_DISP_GAMMA_LUT_ENTRIES];
  ULONG GammaEventSeen[RKG_DISP_PORT_COUNT];
  ULONG GammaEventCount[RKG_DISP_PORT_COUNT][RKG_DISP_GAMMA_WHY_COUNT];
  // 按目标（VidPn target）存的斜坡，与上面的按端口缓存（GammaCur）分开：目标是系统给的，端口是物理口。
  // TgtGamma 是每个目标最后一次的 1024 项换算结果。复制模式下目标 1 的斜坡只进这里，
  // 不装表（VP1 待机），等复制模式退出或点亮的颜色事件按下口的 GammaCur 重装。
  // TgtGammaCount 是每个目标收到的斜坡次数（含缺省与恒等）；TgtGammaStoreCount 是"只存不装"的次数。
  // TgtGammaNoteSeen 记录只存不装的原因（位 = 1 << RKG_DISP_TGT_GAMMA_WHY_*），同一（目标，原因）只写第一次。
  // TgtGammaFailSeen/Count 是斜坡接口拒因的位图与总次数，给停止设备的颜色计数行。
  ULONG TgtGammaCount[RKG_DISP_TGT_COUNT];
  ULONG TgtGammaStoreCount;
  ULONG TgtGammaNoteSeen[RKG_DISP_TGT_COUNT];
  ULONG TgtGammaFailSeen;
  ULONG TgtGammaFailCount[RKG_DISP_TGT_GAMMA_FAIL_COUNT];
  ULONG TgtGamma[RKG_DISP_TGT_COUNT][RKG_DISP_GAMMA_LUT_ENTRIES];
  // Gamma 表的期望状态只有两项。GammaUser = 1 表示系统最后一次给这个口的斜坡不是恒等表，存在 TgtGamma[口]；
  // QuantCompress = 1 表示这个口按有限范围输出（AVI Q = 1），装表时把每项压到 10 位的 64～940。
  // QuantRangeCount 数这个口收到过多少次范围结论（状态没变也计），留作诊断。写都在 PASSIVE、持 Disp->Lock。
  ULONG GammaUser[RKG_DISP_PORT_COUNT];
} RKG_DISP_COLOR_ST;

// L1 硬件原语 · InfoFrame：HDMI 信息帧：AVI（含量化范围）、DRM、VSI 与 AVMUTE。
//   收进 13 个原成员；主要写者（产品代码的写点数）：dispout_hdmiqp.c(13) dispout_mode.c(5) dispout_color.c(2)。
typedef struct _RKG_DISP_INFOFRAME_ST {
  // ---- 寄存器映射 ----
  ULONG QuantCompress[RKG_DISP_PORT_COUNT];
  ULONG QuantRangeCount[RKG_DISP_PORT_COUNT];
  // AVI 日志的去重位图与计数（位 = 1 << RKG_DISP_AVI_SRC_*）：同一个口同一个来源只写第一次，之后只计数。
  // 停止设备的颜色计数行把两个口的写 AVI 次数打出来。
  ULONG AviQuantSeen[RKG_DISP_PORT_COUNT];
  ULONG AviQuantCount[RKG_DISP_PORT_COUNT][RKG_DISP_AVI_SRC_COUNT];
  // AVI 的 VIC 原因日志的去重位图与计数（位 = 1 << 原因码；原因码 RKG_DISP_HDMIQP_AVI_VIC_* 与总数 7 在
  // dispout_hdmiqp.h，本头不能包含它）：同一个口同一个原因只写第一次，之后只计数。调用路径有的持 Disp->Lock、
  // 有的不持，位图与计数用 Interlocked 改。
  volatile LONG AviVicSeen[RKG_DISP_PORT_COUNT];
  LONG AviVicCount[RKG_DISP_PORT_COUNT][7];

  // ---- 源与目标 ----
  // 每口最后一次写成的 AVI 参数（只换内容类型时按它重建帧）与线路状态（0xE03 的 wire 块）。两格都由
  // dispout_hdmiqp.c 在真的写成功之后填；设置内容类型的入口只读 AviLast，AVI 没写成时不改 Wire。
  RKG_DISP_AVI_LAST AviLast[RKG_DISP_PORT_COUNT];
  // 置 avmute 时控制器三路时钟有关着的口而跳过的次数（RkgDispHdmiQpAvmuteSetBegin）：每口第一次写一行，之后只计数。
  // 调用方持 Disp->Lock。
  ULONG HdmiAvmuteSkipped[RKG_DISP_PORT_COUNT];
  // 置 avmute 的写入时刻（KeQueryInterruptTime，100 ns）与"已写、还没等满 50 ms"的标记。停止路径用它把这一口的
  // 50 ms 等待与第一个口写回里的 100 ms 扰码稳定并行：写完之后先做第一个口，再按余下的时间等（见
  // RkgDispHdmiQpAvmuteSetBegin / RkgDispHdmiQpAvmuteSetSettle）。其余调用方经 dispout_mode.c 的 RkgDispModeAvmuteOn
  // 先调 Begin 写入、再调 Settle 等满 50 ms。
  ULONG64 HdmiAvmuteSetAt[RKG_DISP_PORT_COUNT];
  BOOLEAN HdmiAvmutePending[RKG_DISP_PORT_COUNT];
  // 每口 DRM 静态元数据信息帧的状态（在发与否、当前帧、已写序号与同一帧重写次数）。
  RKG_DISP_DRM_STATE Drm[RKG_DISP_PORT_COUNT];
  // 每口 HDMI 厂商信息帧的状态（RKG_DISP_VSI_STATE_*）与同一状态连续重写的次数。
  // 从没进过立体的口一直是"没发"；只在写成或停成的笔真正生效后更新。清使能尝试之后读回不能证实
  // 已停时记 UNKNOWN，不把不确定的硬件说成确定没发。
  ULONG VsiState[RKG_DISP_PORT_COUNT];
  ULONG VsiRepeat[RKG_DISP_PORT_COUNT];
} RKG_DISP_INFOFRAME_ST;

// L1 硬件原语 · Ddc：DDC：每口 DdcLock、I2CM 已初始化标记、SCDC/HDCP 失败去重。
//   收进 7 个原成员；主要写者（产品代码的写点数）：dispout_ddc.c(4) dispout_hpd.c(3) dispout.h(1)。
typedef struct _RKG_DISP_DDC_ST {
  // ---- 互斥锁：只在 PASSIVE 下用；持锁时不拿 GPU 的 CtlLock ----
  // 每口一把 DDC 锁，锁住本口 I2CM 的一整次传输（读 EDID、读或写显示器的 SCDC、按需读 HDCP 端口）。
  // I2CM 有三个使用者：热插拔线程读 EDID，点亮与换模式写 SCDC，诊断 Escape 按需读 HDCP 端口。锁序见
  // dispout_mode_k.h 的 DDC 一节：持 Disp->Lock 时可以拿 DdcLock，持 DdcLock 时不许拿 Disp->Lock。
  KMUTEX DdcLock[RKG_DISP_PORT_COUNT];
  // 每口 I2CM 的"已初始化"标记：0 = 下一次 DDC 事务先做初始化（软复位、SCL 计数、清 FM_EN），初始化后置 1。
  // 初值 0（RkgDispCreate 清零分配）；PHY 写锁相环、lane 或关断，控制器配置与 DDC/CI 切回经 RkgDispDdcI2cmInvalidate
  // 清 0。读、置 1 与清 0 都在本口 DdcLock 里。
  volatile LONG DdcI2cmReady[RKG_DISP_PORT_COUNT];
  // 本口 SCDC 读写的失败：DdcScdcFailSeen 是入口写过 E 的原因位图（位 = 1 << RKG_DISP_DDC_FAIL_*，归类在
  // dispout_hdmiqp.h），DdcScdcFailCount 是每原因的总次数。同一原因每口只写第一行日志，之后只加计数；失败由守护写行时
  // 只加计数、不置位。改它们的两小段在 DDC 锁之外，守护的读也不带 Disp->Lock，所以是不加锁的尽力计数：
  // 只影响日志去重与计数，不影响正确性；诊断与停止设备只读。
  ULONG DdcScdcFailSeen[RKG_DISP_PORT_COUNT];
  ULONG DdcScdcFailCount[RKG_DISP_PORT_COUNT][RKG_DISP_DDC_FAIL_COUNT];
  // SCDC 守护写过 E 的原因位图（位同上），只有热插拔线程读写。与上一份分开：守护写过的原因，点亮、换模式与诊断查询
  // 第一次遇到时入口仍然写 E。驱动加载以来不清，换显示器也不清。
  uint32_t ScdcWatchErrSeen[RKG_DISP_PORT_COUNT];
  // HDCP 端口探测的失败去重位图与每原因总次数，口径同上面的 DdcScdcFailSeen/Count。
  // 与 SCDC 各用各的一组：两边同原因互不冲掉对方的"第一次"。探测只由诊断 Escape 按需调用，
  // 改它的小段在 DDC 锁之外，同样是不加锁的尽力计数。
  ULONG DdcHdcpFailSeen[RKG_DISP_PORT_COUNT];
  ULONG DdcHdcpFailCount[RKG_DISP_PORT_COUNT][RKG_DISP_DDC_FAIL_COUNT];
} RKG_DISP_DDC_ST;

// L2 服务 · Irq：中断：待报位、VSYNC 计数与时刻、使能镜像、总线错误、上报计数、每目标帧时刻与帧长。
//   收进 12 个原成员；主要写者（产品代码的写点数）：dispout_irq.c(38) dispout_pfn.c(8) dispout_mode.c(6) dispout_flip.c(3)。
typedef struct _RKG_DISP_IRQ_ST {
  // ---- 中断：pending 位、VSYNC 计数与 QPC、使能位 ----
  volatile ULONG64 VsyncCount;             // 第一个口的 FS_FIELD 次数（Interlocked*64）；帧时刻与帧长见 PortVsync100ns/PortPeriod100ns
  volatile ULONG IsrCount;                 // ISR 认领次数
  volatile ULONG IsrPending;               // RKG_DISP_PEND_*，ISR 置、DPC 取走
  ULONG IrqEnable;                         // INT_EN 已使能位的镜像（FS_FIELD、RKG_DISP_IRQ_PORT1 与目标 2 的
                                           // RKG_DISP_TGT_BIT_DP）；按它写三个 VP 的 INT_EN
  // 系统中断的总线错误：ISR 读清 SYS0/SYS1 的 INT_STATUS，置了 BUS_ERRPR 的那一组加 1，并记下读到的非 0 状态。
  // DPC 在第一次看到计数非 0 时写一行 W（BusErrLogged 置 1，只有 DPC 写），之后只计数；计数经 RkgDispIrqStateFill 交给诊断查询。
  volatile LONG BusErrCount[RKG_DISP_VOP2_SYS_INT_COUNT];
  volatile LONG BusErrStatus[RKG_DISP_VOP2_SYS_INT_COUNT];
  ULONG BusErrLogged;
  // 每个目标上一次记下的上报签名（源号、提供节拍的端口与源的位图打包成一个值，恒非 0；
  // 0 = 目标不在拓扑里）。签名变化后的第一次上报写一行日志，开发板能看出每个目标由哪个口供节拍、哪个源供像素；
  // DPC 写、别的路径只读日志，单个对齐的 ULONG，不需要锁。
  volatile ULONG VsyncReported[RKG_DISP_TGT_COUNT];
  // 上一次代报的关着的目标集合（RkgDispCalcVsyncOffTargets 的结果）。集合变化时写一行
  // 日志；只有 DPC 写，单个对齐的 ULONG，不需要锁。
  volatile ULONG OffReported;
  // 每个源上一次记下的"需要确认的口"签名（源位图、就绪位图、关停位图与确认口，各 4 位
  // 打包）。签名变化时写一行日志；只有 DPC 写。
  volatile ULONG FlipConfirmReported[RKG_DISP_SRC_COUNT];

  // ---- 每个目标的帧时刻与帧长（追加在结构体末尾） ----
  // 出这个目标像素的 VP 最近一次 FS_FIELD 的 QPC（100 ns 的中断时间）与相邻两次的间隔（一帧的 QPC；0 = 还没测到），
  // 下标是目标号：0、1 是两个 HDMI 口（VP2、VP1），2 是 DP（VP0，只在 DpAppliedValid 时记）。只有 ISR 写，扫描行查询
  // 按目标取一份：扩展时各目标的刷新率可以不同；第一个口的固件模式按 PortPeriod100ns[0] 报刷新率。
  volatile ULONG64      PortVsync100ns[RKG_DISP_TGT_COUNT];
  volatile ULONG64      PortPeriod100ns[RKG_DISP_TGT_COUNT];
} RKG_DISP_IRQ_ST;

// L2 服务 · Pwr：显示控制器电源组件（运行时电源 F 状态、电源域、上电工作项）。
//   收进 35 个原成员；主要写者（产品代码的写点数）：dispout_pwr.c(85) dispout_core.c(8) qai.c(1)。
typedef struct _RKG_DISP_PWR_ST {
  // ---- 显示控制器电源组件（运行时电源，开关 Parameters\DisplayRtpm） ----
  // Rtpm 是 DisplayRtpm 的原值（0 = 不报告、1 = 报告、其它值按 0 处理）。RkgDispCreate 读一次；qai.c 的 RkgVidNodesSet
  //   按它决定组件表的合表。GpuDisplay 为 0 时没读注册表，记 0。
  ULONG Rtpm;
  // PwrComp 是合表时定下的显示组件序（RKG_RTPM_INDEX_NONE = 没有这个组件）。qai.c 的建表写、RkgDispDestroy 清。
  ULONG PwrComp;
  // PwrFState 是系统请求的目标 F 状态（RKG_VID_RTPM_F0 / _F1）。请求到达时先记下，切换在工作项里做。
  volatile LONG PwrFState;
  // PwrFApplied 是已经生效的 F 状态（0 = F0，1 = F1）：切换完成时写，日志的 "F<a> -> F<b>" 用它。组件登记后从 F0 开始。
  volatile LONG PwrFApplied;
  // 1 = 已收到电源管理的 STARTED 控制请求。STOPPED 之后清 0，此后不再调任何运行时电源回调。
  volatile LONG PwrStarted;
  // "显示组件在 F0"事件：初始置位（组件在 F0）。切换开始到完成期间清、F 状态完成切换时置；点亮路径取活跃引用之后等它。
  KEVENT PwrF0Event;
  // PwrLock 是活跃引用的一把 PASSIVE 互斥量（KMUTEX）：PwrHeld 的改与 DxgkCbSetPowerComponentActive / Idle 的调用都在它里面，
  //   取、放引用因此按同一把锁的次序配对；PASSIVE 上收到的 STOPPED 也在它里面配对。高于 PASSIVE 的 STOPPED 拿不了它，只置
  //   PwrStopped 并写一行 W（不配对、不调回调，见 dispout_pwr.c），此后 Ensure 与 Release 直接返回。持它时不拿 Disp->Lock。
  KMUTEX PwrLock;
  // PwrHeld = 1 表示驱动持有显示组件的一次活跃引用（一次 DxgkCbSetPowerComponentActive 已经调出、还没有配对的 Idle）。
  //   只在 PwrLock 里改。DxgkDdiSetPowerComponentFState 的工作项不得取这把锁（留给执行 F 状态切换的代码遵守）：Active
  //   只允许在 PASSIVE 调，持锁调它的线程可能在回调里同步等到一次 F 状态请求，工作项再取锁就与它互相等待。
  volatile LONG PwrHeld;
  // 1 = 已收到 STOPPED：此后不再调任何运行时电源回调，Ensure 与 Release 直接返回。
  volatile LONG PwrStopped;
  // 引用与切换的计数，停设备汇总行用：Active / Idle 调用的次数、F1 与 F0 切换完成的次数、等 F0 与轮询电源域状态位的超时次数。
  volatile LONG PwrActiveCount;
  volatile LONG PwrIdleCount;
  volatile LONG PwrF1Count;
  volatile LONG PwrF0Count;
  volatile LONG PwrWaitTimeouts;
  volatile LONG PwrPollTimeouts;
  // PwrPdOff = 1 表示 VOP2 有 Cluster 域已关（或正在关、正在开）：窗口块（RKG_DISP_VOP2_WIN_BLOCK_*）的读写路径先看
  //   它，为 1 时跳过并按"口关着"处置。关停最后一个出帧的口、写关电位之前置 1，开电五笔全部到位后清 0；都在 Disp->Lock
  //   里改。系统寄存器块（SYS_*）、VP 块与中断寄存器不在这些电源域里，不受影响。
  volatile LONG PwrPdOff;
  // 本驱动写过关电位、还没有重新打开的 Cluster 域（SYS_PD_CTRL 的位）：开电之前先等它们的关电落定。在 Disp->Lock 里改。
  volatile LONG PwrPdReq;
  // "同一原因只写第一次"的位图（InterlockedBitTestAndSet）：
  //   PwrPdOffSeen：关 Cluster 域整次的结论（位号 = RKG_DISP_PDOFF_*）与关电超时、发不出、开电前等关电超时三类
  //     （dispout_pwr.c 的 RKG_DISP_PWR_SEEN_*）；
  //   PwrPdDomSeen：逐域留着的原因，位号 = 原因 × 4 + 域位（Cluster0～3）；
  //   PwrOnTimeoutSeen：开电轮询超时，位号 = 域位；
  //   PwrF1OnSeen：F1 时域没关的判定（位号 = RKG_DISP_PWRF1_*）。
  volatile LONG PwrPdOffSeen;
  volatile LONG PwrPdDomSeen;
  volatile LONG PwrOnTimeoutSeen;
  volatile LONG PwrF1OnSeen;
  // 1 = 停设备已经开始：不再排工作项，F 状态请求同步完成、不写寄存器。
  volatile LONG PwrStopping;
  // 工作项的排队标记：1 = 在排队或正在执行；收尾时又有请求进来时置 PwrRequeue，由它自己再排一次。这两个标志与下面的
  //   PwrWork 指针都在 PwrWorkLock 里检查与修改：请求侧的"排队还是再排"与例程的收尾看到同一份状态，不会出现请求读到
  //   "已排队"、例程随即清 0 并读到"再排"为 0 就返回，那一笔请求此后无人排、无人完成。例程把清 PwrQueued 放在最后一步。
  volatile LONG PwrQueued;
  volatile LONG PwrRequeue;
  // PwrWorkLock 是叶级自旋锁，任意 IRQL 可取。保护上面两个标志与下面的 PwrWork 指针，以及停设备时对它们的判断。
  //   持它时不调完成回调（DxgkCbCompleteFStateTransition 在锁外调），不取 PwrLock，也不取 Disp->Lock。
  KSPIN_LOCK PwrWorkLock;
  // 已经排给工作项、还没有调完成回调的请求数：排队期间被合并的请求也计入。工作项每调一次完成回调减一；停设备之后
  // 收尾时为余下的各补一次（系统对每一笔请求都等一次 DxgkCbCompleteFStateTransition）。
  volatile LONG PwrPending;
  // 执行 F 状态切换的工作项（启动或第一次点亮时分配，同一时刻至多一个在排队或执行）。停设备时等到"已排队"为 0 才在
  //   锁内取走并释放；读到非 0 时保留给下一次启动复用，不释放一个可能仍在队列里或仍在执行的对象。
  PIO_WORKITEM PwrWork;
  volatile LONG PwrWorkFail;   // 工作项分配失败的次数（第一次写原因，之后只累计）
  // 适配器回 D0 的电源 IRP 推迟的点亮（"待点亮"）。电源 IRP 里不调 DxgkCbSetPowerComponentActive：设备回到 D0 之前组件
  //   激活不了，dxgkrnl 的回调却阻塞等它，与 D0 互相等待。IRP 里只记隐藏，点亮排给 PwrUpWork（每次推迟分配一份，
  //   例程收尾时释放），例程在 IRP 之外取引用、等"在 F0"、再走恢复。PwrUpQueued = 1 表示排着或正在执行；排着时又来一次
  //   推迟只置 PwrUpAgain，由例程收尾时再走一遍。三者都在 PwrWorkLock 里检查与修改；例程把清 PwrUpQueued 放在锁内的
  //   最后一步，停设备与适配器 D3 在同一把锁里读到 0 之后才继续。
  PIO_WORKITEM PwrUpWork;
  volatile LONG PwrUpQueued;
  volatile LONG PwrUpAgain;
  // PwrAdapterDown = 1：适配器已进 D3（或关机），还没有回 D0。D3 分支在 PwrWorkLock 里置 1（同时清 PwrUpAgain），回 D0
  //   的入口在恢复之前清 0；初值 0（启动设备时适配器在 D0）。推迟的点亮在 PwrLock 里取样，为 1 时既不调 Active 也不写
  //   显示寄存器（RKG_DISP_PWR_ENSURE_DROP），由下一次回 D0 重新排。
  volatile LONG PwrAdapterDown;
  // PwrUpInActive = 1：推迟的点亮正在 DxgkCbSetPowerComponentActive 里（还没有写任何显示寄存器）。例程在 PwrLock 里、
  //   调 Active 之前置 1、返回之后清 0，两步都在 PwrWorkLock 里做：置 1 与读 PwrAdapterDown 在同一段里（读到 1 时判
  //   DROP、不置位），清 0 时再读一次 PwrAdapterDown，为 1 就判 DROP、不写寄存器。适配器 D3 只在它为 1 时按上限放行，
  //   为 0 时等例程退出（RkgDispPwrAdapterDown）。
  volatile LONG PwrUpInActive;
  // 窗口块路径在 Cluster 域关着（PwrPdOff 为 1）时跳过的次数与"第一次写出原因"的位图（RKG_DISP_PWR_SKIP_*）。
  volatile LONG64 PwrWinSkipSeen;
  volatile LONG PwrWinSkips;
} RKG_DISP_PWR_ST;

// L2 服务 · Reset：显示引擎复位与 TDR 期间的显示保持。
//   收进 9 个原成员；主要写者（产品代码的写点数）：dispout_resume.c(13) dispout_core.c(7) dispout_hpd.c(1) dispout_flip.c(1)。
typedef struct _RKG_DISP_RESET_ST {
  // ---- 互斥锁：只在 PASSIVE 下用；持锁时不拿 GPU 的 CtlLock ----
  // 整卡复位期间的标记：DxgkDdiResetFromTimeout 的显示一段取得 Lock 之后置 1，DxgkDdiRestartFromTimeout 的显示一段在
  // 放锁之前清 0；系统不调 RestartFromTimeout、直接停设备时由 RkgDispStop 在热插拔线程退出之后清 0。复位与重启两处都持
  // Lock 置与清。为 1 期间热插拔线程不做链路重建（SCDC 守护持 Lock 复核时读它，见 dispout_hpd.c），采样、读 EDID 与上报
  // 仍然进行。两次 DDI 之间系统撤下光圈映射、逐出主表面，这段时间里重建的图层一步会在旧地址上重开第二个口的桌面窗口。
  volatile LONG TdrDisplayHold;
  // 这一段复位里延后的链路重建拍数：第一次延后写一行日志，之后只计数。置标记时清 0，清标记时写进日志之后清 0。
  volatile LONG TdrRelinkDefers;
  // 整卡复位关窗标记，按目标号每个目标一份（下标 0、1 是两个 HDMI 口，与口号相同；2 是目标 2，DP 的 CLUSTER0；取值
  // RKG_DISP_TDRDESK_*，dispout_calc.h）：RkgDispTdrScanStop 越过显示 IOMMU 就绪的核对之后把三个目标都置成 OLD；复位
  // 之后这个目标第一笔写本目标窗口的翻页在写新地址的同一笔里按可见状态写使能位并清 0；只记地址、不写本目标窗口的翻页
  // 把它置为 RECORDED。置着期间可见性打开不写使能位，按记录写窗口的路径（恢复重放、口电源开的扫描一步、第二个口绑定、
  // 目标 2 提交时点亮 VP0）在 OLD 时不开窗。每帧翻页在 DIRQL 读写它，一律用 Interlocked；改值用比较交换，读到之后被别的
  // 写者改过就不覆盖。不在 0xE03 诊断块里，不受按口号定长的约束。
  // 判定见 RkgDispCalcDeskEnPlan，读改的包装见 RkgDispDeskEnTake / RkgDispDeskEnDone（dispout_flip.c）。
  volatile LONG TdrDeskHold[RKG_DISP_TGT_COUNT];

  // ---- 显示引擎复位（dispout_resume.c 的 RkgDispEngineReset） ----
  // ResetActive 是互锁：一次复位在入口 CAS 0->1，出口清 0；它在取 Disp->Lock 之前就占住，两个调用方共用。
  // ResetHold 是"复位中"：持 Disp->Lock 做硬件的整段里为 1，翻页入口（与显示器关闭期间同一规则）按"口关着"只记地址。
  // ResetSeq 是复位尝试的序号（含拒绝），日志里的 #<n> 与停设备汇总行的 reset 计数取它。
  // ResetRefused 是判定结论前四支（RKG_DISP_RST_NO_DISPLAY..RKG_DISP_RST_BUSY）各一个去重计数：第一行写全原因，
  // 之后只计数。数组长度 4 = 这四个原因（RKG_DISP_RST_REF_COUNT 在头文件后半的复位一节）。
  volatile LONG         ResetActive;
  volatile LONG         ResetHold;
  volatile LONG         ResetSeq;
  volatile LONG         ResetRefused[4];
  // ResetSave 是第 4 步在 AXI 复位之前读下的 VOP2 全局寄存器（下标与 RkgDispCalcEngineResetSaveOff 相同），第 8 步在重新
  // 点亮之前写回；只在持 Disp->Lock 的复位本体里读写（ResetActive 保证同一时间只有一次复位）。
  // ResetRelight 是"复位后的重新点亮进行中"：第 8 步调重新点亮入口的前后置 1、清 0；HDMI 控制器配置的时钟守卫拒绝时
  // 据此多写一行复位的原因（恢复过的寄存器读回）。原子读写。
  uint32_t              ResetSave[RKG_DISP_RST_SAVE_COUNT];
  volatile LONG         ResetRelight;
} RKG_DISP_RESET_ST;

// L2 服务 · Mon：显示器电源：按端口关停与恢复、关闭期间的事件计数、电源请求。
//   收进 12 个原成员；主要写者（产品代码的写点数）：dispout_resume.c(6) dispout_mode.c(5) dispout_child.c(3) dispout_core.c(3)。
typedef struct _RKG_DISP_MON_ST {
  // ---- 显示器电源（按端口关停与恢复） ----
  // 三组都只在 RkgDispPortPowerOff / RkgDispPortPowerOn 里改，调用方持 Disp->Lock。关停不改连接态、生效模式、复制状态
  // 与源的地址记录，恢复按它们重做，所以这里只记"本口现在关着"。
  ULONG                 PortPowerOff[RKG_DISP_PORT_COUNT];   // 1 = 本口已关停（关停成功后置，恢复时清）
  // 1 = PortPowerOff 的 1 不是显示器关闭留下的，而是恢复接管重做本口失败后记回的，等子设备 D0 重做。恢复入口
  // （RkgDispAdapterPowerUp）失败时置，唤醒步骤走过一遍（不论成败）之后清。第一个口的门槛为 0 时子设备电源请求
  // 只记录，子设备 D0 凭这个标志放行一次重做（RkgDispCalcChildPowerAction）。
  ULONG                 PortResumeRetry[RKG_DISP_PORT_COUNT];
  ULONG                 PowerFails[RKG_DISP_PORT_COUNT];     // 关停或恢复失败的次数
  PCSTR                 PowerLastWhy[RKG_DISP_PORT_COUNT];   // 上一次失败的原因串：同一原因只写第一次 W，之后只计数

  // ---- 显示器关闭期间的事件计数 ----
  // 关闭期间翻页、光标、唤醒都在别的路径上"只记不做"，这些计数跟着停止设备的 power 汇总行打出来，开发板据此判
  // "关闭期间翻页拒绝 0""光标没有等满轮询预算"。
  volatile LONG         OffFlips[RKG_DISP_PORT_COUNT];   // 关着时的翻页次数（只记地址、不写硬件；翻页路径 Interlocked 改）
  volatile LONG         OffReports[RKG_DISP_TGT_COUNT];  // 关着时由另一个目标的垂直同步代报翻页完成的次数（DPC 改）
  ULONG                 CursorSkipped;                   // 关着时跳过的光标寄存器写入次数
  ULONG                 PowerRequests[RKG_DISP_PORT_COUNT];  // 显示器电源请求次数（两个来源、关与开都算）
  // 显示器电源请求的两个来源（子设备电源请求、时序提交的 Active 位）经 RkgDispPortPowerRequest 走同一套步骤。
  // 口的关开状态只有 PortPowerOff 一份；下面三组是请求一侧的记录，在持 Disp->Lock 时读写。
  // PowerReqLock 把一次请求从头到尾串起来（含锁外收 10 秒重写回线程的那一段），两个来源同时到达时一个做完另一个
  // 才开始。锁序：先 PowerReqLock，后 Disp->Lock；持 Disp->Lock 时不拿它。
  RKG_LOCK              PowerReqLock;
  ULONG                 PowerWant[RKG_DISP_PORT_COUNT];      // 最后一次请求要这个口开（1）还是关（0）；启动时为 1
  ULONG                 PowerWantSrc[RKG_DISP_PORT_COUNT];   // 最后一次请求的来源（RKG_DISP_PWR_SRC_*）
  // 这个目标上一次被收下的未移除路径的 Active 位（时序提交）；启动时为 1。只供 RkgDispCalcSetTimingPower 判变化。
  ULONG                 PowerTimingActive[RKG_DISP_TGT_COUNT];
} RKG_DISP_MON_ST;

// L2 服务 · Post：固件与 POST：固件扫描地址、接管回执、第一个口快照、VP2 固件时序。
//   收进 5 个原成员；主要写者（产品代码的写点数）：dispout_post.c(5) dispout_core.c(3) dispout_mode.c(2)。
typedef struct _RKG_DISP_POST_ST {
  // ---- 固件与 POST ----
  ULONG64 FwScanPa;                        // Start 只读到的 ESMART2 MST（固件帧缓冲）
  NTSTATUS AcquireStatus;                  // DxgkCbAcquirePostDisplayOwnership 返回码
  DXGK_DISPLAY_INFORMATION AcquireInfo;    // 回执原样；回退时改写为 FwScanPa + VP2 时序
  RKG_DISP_PORT0_SNAP Port0Snap;           // 第一个口快照
  RKG_DISP_TIMING_REGS Timing;             // VP2 固件时序的寄存器原文（只读）
} RKG_DISP_POST_ST;

// L2 服务 · Bs：蓝屏：锁存的源与事先映射好的其它目的缓冲。
//   收进 12 个原成员；主要写者（产品代码的写点数）：dispout_post.c(13) dispout_core.c(2)。
typedef struct _RKG_DISP_BS_ST {
  // ---- 蓝屏锁存（SystemDisplayEnable 写，SystemDisplayWrite 只读） ----
  volatile LONG BsActive;                  // 1 = 已锁存
  volatile LONG BsSource;                  // 锁存的源号
  PVOID volatile BsVa;                     // 锁存的源扫描地址的块内 CPU 指针
  ULONG BsWidth;
  ULONG BsHeight;
  ULONG BsPitch;
  ULONG BsFormat;

  // ---- 蓝屏：事先映射好的蓝屏缓冲 ----
  // 所有口扫同一块 PASSIVE 路径备好的蓝屏缓冲（IOVA 0x0100_0000），Enable 只把各口窗口切过去；Write 按锁存的
  // CPU 指针逐行写，只写一遍。BsOther* 字段保留为预留位，当前路径不再使用第二、第三目的地。
  // 字段由 Enable 写、Write 读，都在 DIRQL，用 Interlocked* 与屏障定序。
  volatile LONG BsOtherActive[RKG_DISP_BS_DEST_MAX - 1u];
  PVOID volatile BsOtherVa[RKG_DISP_BS_DEST_MAX - 1u];
  ULONG BsOtherWidth[RKG_DISP_BS_DEST_MAX - 1u];
  ULONG BsOtherHeight[RKG_DISP_BS_DEST_MAX - 1u];
  ULONG BsOtherPitch[RKG_DISP_BS_DEST_MAX - 1u];
} RKG_DISP_BS_ST;

// L2 服务 · Wb：画面回读（Escape 0xE10）的取帧缓冲。
//   收进 13 个原成员；主要写者（产品代码的写点数）：dispout_wb.c(21)。
typedef struct _RKG_DISP_WB_ST {
  // ---- 画面回读的取帧缓冲（DSP-SCAN-WB-RUN）：Escape 0xE10 的校准、取帧、读出与释放 ----
  // 缓冲是 vop_mmu 自管区 [0x00800000, 0x01000000) 的 8 MiB，第一次校准或取帧时取整段，释放、停设备与进休眠时放。
  // WbCalib 是 x 缩放位极性的校准结论：0 = 还没有结论，1 = 厂商读法，2 = TRM 读法，3 = 两种读法都不是。设备启动时
  // 清零，同一次启动里只校准一次。WbHaveFrame 只在一次取帧的尾段核过之后置 1，读出（Op 3）据此拒绝"还没有成功取帧"。
  // WbWhySeen 是拒绝原因位图（位 = 1 << RKG_DISP_WB_*），同一原因只写第一次日志。取帧与校准的字段在 Escape 的
  // 串行里改（dxgkrnl 串行 Level 2 码）；释放路径取 Disp->Lock，与取帧不同时发生。缓冲的取用在 PASSIVE、不持锁。
  ULONG             WbCalib;
  ULONG             WbTaken;
  PVOID             WbVa;
  ULONG             WbHaveFrame;
  ULONG             WbSeq;
  ULONG             WbTailDirty;
  ULONG             WbSrcW;
  ULONG             WbSrcH;
  ULONG             WbOutW;
  ULONG             WbOutH;
  ULONG             WbPort;
  ULONG             WbVp;
  volatile LONG     WbWhySeen;
} RKG_DISP_WB_ST;

// L3 状态机 · Hpd：热插拔线程：线程、事件、SYS_GRF 映射、去抖与通知计数。
//   收进 14 个原成员；主要写者（产品代码的写点数）：dispout_hpd.c(34) dispout_core.c(1) dispout_mode.c(1)。
typedef struct _RKG_DISP_HPD_ST {
  // ---- HPD 线程（线程总是起，按 PortMask 决定报什么） ----
  // 线程只在 RkgDispStart 里起（PortMask 含端口 1，或 Port0Hotplug = 1 要采端口 0 时），RkgDispDestroy 里最先停。
  // 状态字段的写入口只有热插拔线程与接上/关输出两个入口（后者自己持 Lock），连接态的读入口是 QueryChildStatus、
  // Commit 与 0xE03，都按单个对齐的 ULONG 读，不需要锁。
  PKTHREAD HpdThread;                      // NULL = 没起 / 已收
  KEVENT HpdStopEvent;                     // 通知线程退出
  volatile LONG HpdStop;                   // 1 = 已请求退出（诊断用；判"还在跑"看 HpdThread）
  volatile ULONG *HpdVa;                   // SYS_GRF 只读映射（一页）；NULL = 未映射
  RKG_DISP_HPD_DEB_N HpdDeb;               // 第二个口的去抖状态：只归线程访问，Start 按开机电平播种
  ULONG HpdInitSocStatus1;                 // 播种时读到的 SOC_STATUS1 原值（启动日志用）
  // 第一个口的插拔检测。Port0Hotplug 是开关值（RkgDispHpdStart 读一次；没读过是 0）。HpdPorts 是
  // 线程正在采的口（位同 PortMask），Start 在建线程之前写、Stop 在线程退出之后清；QueryChildStatus、Commit、推荐
  // 拓扑与 0xE03 按单个对齐的 ULONG 读它，经 RkgDispCalcPort0Reported 决定子设备 0 报 Tgt[0].Connected 还是恒连接。
  // HpdDeb0 是端口 0 的计数去抖，只归线程访问（Start 播种）。
  ULONG Port0Hotplug;
  volatile ULONG HpdPorts;
  RKG_DISP_HPD_DEB_N HpdDeb0;
  volatile LONG HpdNotifies;               // 已调 DxgkCbIndicateChildStatus 的次数（停止日志用）
  // 0xE03 上次报出的连接掩码（低 32 位）与序号（高 32 位），只经 InterlockedCompareExchange64 改，
  // 并发查询时序号只加一次（RkgDispCalcConnStep）。设备重启时随上下文清零，序号从 0 重新计。
  volatile LONG64 ConnState;
  volatile LONG HpdForceBadSt;             // 上次记过日志的 HpdForceMask 读取失败码（同一个码只记一次）
  volatile LONG Port0HpdMapFails;          // 0xE03 查询时映射 SYS_GRF 失败的次数（只第一次记日志）
  volatile LONG Port0EdidNoSinkCount;      // 第一个口读 EDID 时热插拔为低、不读的次数（只第一次记日志）
} RKG_DISP_HPD_ST;

// L3 状态机 · ConnChg：连接变化队列（连接变化模型）。
//   收进 15 个原成员；主要写者（产品代码的写点数）：dispout_hpd.c(33) dispout_core.c(4) dispout_vidpn.c(2)。
typedef struct _RKG_DISP_CONNCHG_ST {
  // ---- 连接变化队列（连接变化模型；追加在结构体末尾） ----
  // Cchg 是队列与每目标"最后给出的状态"（结构在 dispout_calc.h，纯函数改它），与它同一把叶级自旋锁的是 CchgLock。
  // 锁序：可以持 Disp->Lock 或 PowerReqLock 时取 CchgLock；持 CchgLock 时不取任何别的锁、不调系统回调、不写日志。
  // CchgHooked 是启动时 ddi.c 的挂接结论（之后只读）：1 = 两个接口挂着、上报走队列；0 = 走改动前的子设备状态回调。
  // CchgHpdOn 是系统经 ENABLEHPD/DISABLEHPD 打开或关掉的通知开关，关着时上报只记 CchgPendingMask 里的待报位，
  // 并把这一条的状态记进同号的 CchgPendingStatus：下一次 ENABLEHPD 用它补报（锁外采样可能落后于一次刚发生的翻转）。
  // CchgPollReq 是系统的轮询请求（置 1 并唤醒 HpdPollEvent，热插拔线程采样后清 0）；CchgEmptyLogged 让同一次
  // 通知之后的连续空查询只写第一行；CchgStopped 在 RkgDispHpdStop 里置 1，之后不再入队（队列里的条目随适配器丢弃）。
  RKG_DISP_CCHG_QUEUE   Cchg;
  KSPIN_LOCK            CchgLock;
  KEVENT                HpdPollEvent;
  ULONG                 CchgHooked;
  volatile LONG         CchgHpdOn;
  volatile LONG         CchgPendingMask;
  // 关闭期间每个目标的待报状态（位号同 CchgPendingMask），只在 CchgLock 下读写，与待报位同进同出。初值随上下文的
  // 池清零一起为 0（与 CchgPendingMask 同一口径），RkgDispCreate 不另写。
  uint32_t              CchgPendingStatus[RKG_DISP_TGT_COUNT];
  volatile LONG         CchgPollReq;
  volatile LONG         CchgEmptyLogged;
  volatile LONG         CchgStopped;
  // 拒绝与失败的去重（口径同 HdmiTestMask 一类：只给日志读，不参与判定）。CchgRejectSeen 是已写过 W 行的原因位图，
  // CchgRejectCount 是每个原因的槽位计数（入队结果码与探测控制的拒绝原因，槽位见 dispout_calc.h）；CchgNoCbSeen
  // 让"回调槽位为空"只写一行 E。
  volatile LONG         CchgRejectSeen;
  LONG                  CchgRejectCount[RKG_DISP_CCHG_REJ_SLOTS];
  volatile LONG         CchgNoCbSeen;
  volatile LONG         CchgIndicateFails;   // 回调失败（DxgkCbIndicateConnectorChange 返回失败）的次数
  // 热插拔线程 KeWaitForMultipleObjects 的等待块数组（最后一个参数 WaitBlockArray）。等待对象超过 THREAD_WAIT_OBJECTS（3，
  // 每个线程内置的等待块数）时，调用者必须自带等待块数组，否则内核以 MAXIMUM_WAIT_OBJECTS_EXCEEDED（0xC）蓝屏；
  // 数组放在本结构（非分页池）里，等待期间内核会写它。只有 RkgDispHpdThread 一条线程使用，其它代码不读不写，
  // 也不得在别的等待里共用：两次等待同时用同一组等待块会互相覆盖。
  KWAIT_BLOCK           HpdWaitBlocks[RKG_DISP_HPD_WAIT_OBJECTS];
} RKG_DISP_CONNCHG_ST;

// L3 状态机 · Port0：第一个口：换模式、模式表与已生效模式、重写回线程、ESMART2 窗口、待写描述、VP2 扫描状态。
//   收进 36 个原成员；主要写者（产品代码的写点数）：dispout_mode.c(67) dispout_vidpn.c(24) dispout_flip.c(8) dispout_irq.c(4)。
typedef struct _RKG_DISP_PORT0_ST {
  // ---- 第一个口的换模式（Parameters\FirstPortModeset） ----
  // 开关在 RkgDispSnapshotPort0 的最前面读一次并缓存进 FirstPortModeset 字段（不在 StartDevice 那一批里读，
  // 那个读点在 dispout_core.c）；读过就置 FirstPortModesetRead，之后 Commit 与 Stop 只看字段。
  ULONG FirstPortModesetRead;  // 1 = 已读过开关（读成功与否都算读过）
  // 两个启动日志要在接管之后才写对（Mpo 的池判据读接管后的层序与归属，门槛要 FirstPortModeset 已读过），所以建上下文时
  // 只记取值来源，RkgDispStart 收尾时写那两行。1 = 注册表有值、0 = 用缺省（与 RkgDispReadRawSwitch 的出参同口径）。
  ULONG MpoSrc;
  ULONG Port0PowerOffSrc;
  // 目标 0 的模式表 = Tgt[0].Edid 给出的模式 ∩ 有锁相环参数（RkgDispCalcPort0Table），与 Port1Modes 同一条规则、同一容量，
  // 固件模式在表里时排第一。重建入口是 RkgDispTargetModeTable 调的 RkgDispPortModeTable（两个口同一个函数）；开关为 0 时这张表
  // 一直是空的，目标 0 的报文与起点相同。
  // Port0Applied 是第一个口实际生效的模式，Commit 靠它判断要不要换模式（Port0AppliedValid = 0 表示没换过）。
  // AppliedValid = 0 时要设的模式就是固件时序（RkgDispCalcPort0KeepFw），也记进这里，不写硬件。
  RKG_DISP_EDID_MODE Port0Modes[RKG_DISP_EDID_MAX_MODES];
  ULONG               Port0ModeCount;
  RKG_DISP_EDID_MODE  Port0Applied;
  ULONG               Port0AppliedValid;
  // 1 = 第一个口停在关输出态（未点亮，生效模式无效）：或是整组写回时当前显示器承受不了快照时序且回退点不亮，或是第一个口
  // 上电时请求模式与 1080p60 回落均失败后主动关输出，或是上电核对判无输出可恢复而留在关输出态。
  // 为 1 时不排 10 秒重写回（RkgDispPort0RetryArm 看它），翻页/中断就绪掩码、可见性与光标路径把端口 0 当作未点亮，
  // 等下一次提交按换模式重新点亮；换模式或上电点亮成功、或写回落在别档时清 0。经 Interlocked* 读写（DIRQL 翻页与中断也读）。
  // 只经 dispout_port0.c 的 RkgDispPort0OutSet 写（kshim 用例 dispext-port0-single-writer 核对）；其余文件只能用
  // InterlockedCompareExchange(&…, 0, 0) 读。
  volatile LONG       Port0LeftOff;
  // 换模式成功时写给 ESMART2 的行距（字节），只在 Port0AppliedValid != 0 时有意义。Commit 在目标 0 离开
  // 拓扑时拿它和固件帧缓冲比；Port0Applied 只有时序，没有图层行距。与 Port0Applied 同在 Disp->Lock 里读写。
  ULONG               Port0AppliedPitch;
  // 1 = 已经试过经 DDC 读第一个口的 EDID（失败也不重试，免得刷 DDC）。子设备 0 的描述符查询与目标 0 的模式表重建
  // 谁先遇到空缓存谁读，在 Disp->Lock 里置位。
  ULONG               Port0EdidTried;
  // 10 秒重写回：换模式失败后按快照写回，再用一个一次性线程等 10 秒看有没有垂直同步，没有就再写回一次。
  // 用 KeWaitForSingleObject 的相对超时而不是 KTIMER：线程栈上没有驱动设下的定时器对象，退出时不用取消
  // （定时器放在线程栈上、退出不取消会蓝屏 0xA；第二个口的热插拔线程同一口径）。
  // Port0RetryThread 只由 Arm 与 RkgDispPort0RetryStop 改（都在 PASSIVE、彼此不并发），线程自己不访问它。
  // RkgDispStop 在写回与交还之前调 RkgDispPort0RetryStop；没等到线程退出时引用留着，RkgDispDestroy 见它非空就不放上下文。
  KEVENT              Port0RetryCancel;
  ULONG               Port0RetryEventInit;
  PKTHREAD            Port0RetryThread;
  volatile LONG       Port0RetryArmed;     // 1 = 已经排了一次重写回（一次失败只排一次）
  // 第一个口取快照时定下的两个时钟量，之后只读到停止：
  //   * Port0SnapClockKhz 是固件实际在第一个口上出的像素时钟（kHz），0 = 固件没在出或不知道。固件模式
  //     （RkgDispCalcPort0FwMode、RkgDispCalcPort0KeepFw）、"固件点亮着"（RkgDispCalcPort0FwRecord）、链路扰码的
  //     初状态、gpudiag link 与热插拔那条"在不在出图"都用它。
  //   * Port0RelockKhz 是写回时重走 PHY0 用的像素时钟（kHz），0 = 无从写回。写回里 PHY0 重走那一支、换模式第 0 步
  //     的拒绝、唤醒前的核对、写回前的显示器判定与写回的链路计划都用它。PHY0 没在出像素时钟（DARK / FOREIGN）时
  //     它是 VP2 时序计算的时钟：写回按驱动自己的参数把 PHY0 锁到它与 VP2 自洽。
  ULONG               Port0SnapClockKhz;
  ULONG               Port0RelockKhz;
  // 取快照时判定的结论（RKG_DISP_P0SPHY_*，见 dispout_calc.h）与它的原因串：DARK / FOREIGN 与 NOCLOCK / UNREAD 存那一句
  // （DARK / FOREIGN 是 PHY0 没在出的第一条原因），RATE 存"寄存器参数不在驱动的表与算式里"那一句，EXACT 为 NULL。
  // 取快照时写，之后只读。
  ULONG               Port0SnapPhy;
  PCSTR               Port0SnapPhyWhy;
  // 1 = 自快照以来换模式写过 PHY0、还没按重走时钟（Port0RelockKhz）重走成功。换模式第 1 步开始写 PHY0 时置位，重走成功后清掉，
  // 取快照时清 0；写回只在它为 1 时重走 PHY0。换模式与写回在 Disp->Lock 里改它，停止设备时两条线程已停、不并发。
  ULONG               Port0PhyTouched;
  // 计数行 pixel clock 那一格的括注用的原因串（静态英文串）：DARK / FOREIGN、NOCLOCK / UNREAD 存那一句，EXACT / RATE 为
  // NULL，括注改写成"phy0 matched, the firmware clock is kept"；VOP2 没映射时是"no snapshot (vop2 window not mapped)"。
  // 取快照时写。
  PCSTR               Port0SnapClockWhy;
  // 本次快照以来因重走时钟为 0（写回无从重走 PHY0）拒绝换模式（或写回跳过重走）的次数：第一次写一行 E，之后只计数。
  // 取快照时清 0，换模式与写回在 Disp->Lock 里改（停止设备时两条线程已停）。
  uint32_t            Port0NoClock;
  // 取快照时第一个口那台显示器的 EDID 长度与指纹（指纹是 EDID 字节的 FNV-1a），合成一个 64 位量：
  // 高 32 位是长度、低 32 位是指纹（RKG_DISP_EDID_PACK）。快照在第一次读 EDID 之前取（dispout_core.c 的 RkgDispStart
  // 先取快照，描述符查询与模式表重建才读 EDID），所以"取快照时那台"按取快照之后第一次观测到的 EDID 记下
  // （dispout_mode.c 的 RkgDispModePort0EdidNote，由热插拔线程的每秒守护、换模式与插拔处置调）。写回判定拿它与当前
  // 缓存的指纹比：不一样就是换过。取快照时清 0（没有 EDID）；写回判定按"取快照时没有 EDID"算换过。
  // 两格合成一个量，只用 InterlockedExchange64 写、InterlockedCompareExchange64 读（理由见上面那个宏的定义处）。
  volatile LONG64     Port0SnapEdid;

  // ---- 端口 0 的 ESMART2 当前窗口 ----
  // 宽、高、行距打成一个 64 位量（RkgDispCalcPort0WinPack），0 = 不知道。它是待写描述的窗口（见 Port0Want 一节）：翻页在
  // DISPATCH/DIRQL 按它判送来的缓冲配不配，所以只用 Interlocked* 整体读写。取快照时按 ESMART2 的读回填；换模式第 6 步、
  // 只换窗口的提交与按快照写回由 RkgDispPort0DeskWant 改。
  volatile LONG64     Port0Win;

  // 第一个口桌面窗口的完整几何记录（源宽高与行距、本口有效区、缩放计划）。Port0GeomValid = 1 时有效；
  // 提交时生效时序不变而窗口几何（源宽高、行距、目标矩形或缩放）变化时，据此决定仅执行第 6 步；显示器关闭期间收到
  // 提交时由 RkgDispCommitPort0Mode 在 Disp->Lock 内保存，供唤醒第 2 步（RkgDispPowerProgram）直接采用，不清空
  // Port0Win 也不改变 Port0WantDone；目标 0 在关闭期间离开拓扑时由 RkgDispCommitPort0Left 清零 Port0GeomValid 与
  // Port0AppliedValid；按快照写回把窗口恢复为固件 1:1 窗口时同样将 Port0GeomValid 清 0。
  RKG_DISP_WIN_GEOM   Port0Geom;
  ULONG               Port0GeomValid;

  // ---- 第一个口桌面窗口的待写描述（追加在结构体末尾） ----
  // 换模式第 6 步与"只换窗口"的提交（RkgDispPort0DeskWant，PASSIVE、持 Disp->Lock）把窗口要的几何记成一份描述：
  // 几何在 Port0Geom（锁内，提交比窗口用）与 DeskGeom[0]（序号保护，翻页读）各一份、打包的源宽高与行距在 Port0Win，
  // 所属提交号在 Port0WantSeq（0 = 不限）。翻页是唯一的写点（dispout_flip.c 的 RkgDispFlipDeskPlan/Hold/Done），这块缓冲配得上
  // 描述时把整张窗口表与地址写进同一笔 CFG_DONE，并置 Port0WantDone；配不上时不动窗口，把原因记在 Port0WantWhy
  // （RKG_DISP_DESKFLIP_R_*）。描述记下 RKG_DISP_P0WAIT_WARN_MS 之后仍没写成时，第一个口的垂直同步 DPC 写一行 W
  // （Port0WantWarn 保证每份描述只写一次；Port0WantQpc 是记下的时刻，为本口提供画面的源不可见、又还没有翻页来过的那一段由
  // 这个 DPC 逐拍推后，见 RkgDispCalcPort0WaitPlan）。翻页可能在 DISPATCH 或 DIRQL，这几项只用
  // Interlocked 读写。
  volatile LONG         Port0WantSeq;
  volatile LONG         Port0WantDone;
  volatile LONG64       Port0WantQpc;
  volatile LONG         Port0WantWarn;
  volatile LONG         Port0WantWhy;

  // ---- 第一个口 VP2 扫描状态与代报完成日志计数（追加在结构体末尾） ----
  // Port0VpStandby 为 1 表示 VP2 当前处于待机或无像素时钟状态，不会产生帧起点中断；启动接管、VP2 待机与点亮、PHY0 关断、
  // 快照写回与适配器 D0 恢复各生命周期入口通过 Interlocked* 维护该字段，任意 IRQL 的统一就绪掩码读取它。
  // 只经 dispout_port0.c 的 RkgDispPort0OutSet 写（kshim 用例 dispext-port0-single-writer 核对）；其余文件只能用
  // InterlockedCompareExchange(&…, 0, 0) 读。
  // SrcVsyncReported 记录各源场同步取自端口的日志签名；OffReportSeen 与 OffSynthReports 按目标对代报与无扫描口完成上报去重计数；
  // Port0UnlitSeen 与 Port0UnlitCount 记录时序提交中目标 0 请求激活而仍未点亮的首次日志与累计次数。
  volatile LONG         Port0VpStandby;
  ULONG                 SrcVsyncReported[RKG_DISP_SRC_COUNT];
  volatile LONG         OffReportSeen[RKG_DISP_TGT_COUNT];
  volatile LONG         OffSynthReports[RKG_DISP_TGT_COUNT];
  ULONG                 Port0UnlitSeen;
  ULONG                 Port0UnlitCount;
} RKG_DISP_PORT0_ST;

// L3 状态机 · Port0Disc：第一个口上电失败后的延迟子设备断开上报。
//   收进 11 个原成员；主要写者（产品代码的写点数）：dispout_hpd.c(32) dispout_child.c(5) dispout_mode.c(4) dispout_resume.c(3)。
typedef struct _RKG_DISP_PORT0DISC_ST {
  // ---- 第一个口上电失败后的延迟子设备断开上报（追加在结构体末尾） ----
  // 当在 DxgkDdiSetTimingsFromVidPn 或子设备/适配器电源 DDI 内同步调用 DxgkCbIndicateChildStatus 上报子设备 0 断开时，
  // 系统在本次 DDI 收尾时仍保留目标 0 的监视器可用态。因此，上电失败收口仅记录 Port0PwrDiscPending、Port0PwrDisc 与静态原因串，
  // 等 PowerDdiInFlight 归零后由热插拔线程（或线程未启动时的按次动态分配系统工作项）在不持锁的上下文中上报。
  // Port0DiscLock（叶级自旋锁）、Port0DiscEvent 与 Port0DiscIdleEvent 均在 RkgDispCreate 一次性初始化（锁序位于最底层，
  // 持该锁时不获取任何其他锁、不调用系统回调）。工作项经 IoInitializeWorkItem(RkgDriverObject(), Work) 绑定本驱动对象，
  // 每次排队独立分配并在回调入口自释放，回调退出时在 Port0DiscLock 内清 Port0DiscWorkActive 并置 Port0DiscIdleEvent，
  // 停止路径等 Port0DiscIdleEvent 返回后再经 Port0DiscLock 屏障，彻底消除工作项复用、上下文 UAF 与驱动卸载竞态。
  volatile LONG         PowerDdiInFlight;
  volatile LONG         Port0PwrDiscPending;
  PCSTR volatile        Port0PwrDiscWhy;
  ULONG                 Port0PwrDisc;
  ULONG                 Port0DiscStarted;
  KSPIN_LOCK            Port0DiscLock;
  KEVENT                Port0DiscEvent;
  KEVENT                Port0DiscIdleEvent;
  ULONG                 Port0DiscWorkActive;
  ULONG                 Port0DiscNoWorkSeen;
  ULONG                 Port0DiscNoWorkCount;
} RKG_DISP_PORT0DISC_ST;

// L3 状态机 · Port1：第二个口：模式表与已生效模式、窗口几何、待报断开、开机后台接上。
//   收进 18 个原成员；主要写者（产品代码的写点数）：dispout_mode.c(18) dispout_vidpn.c(12) dispout_hpd.c(8) dispout_flip.c(3)。
typedef struct _RKG_DISP_PORT1_ST {
  // ---- 源与目标 ----
  // 停止设备把第二个口的关输出分成两段：RkgDispPort1Mute 之后置 1，第二段（RkgDispPort1OffFinish）做完置 0。
  // RkgDispStop 的关表那一步据此只关第一个口的叠加窗口与 Gamma 表：第二个口的叠加窗口、光标图层、桌面窗口与 Gamma
  // 事件都留给第二段，排在它自己的 link off 之后，与旧路径（RkgDispPort1Off 一次做完）的逐笔次序相同。
  BOOLEAN Port1OffTwoPhase;

  // ---- 第二个口的模式表与已生效模式 ----
  // Port1Modes 是 Tgt[1].Edid 经新解析入口（时钟上限 = min(开关 HdmiMaxPixelKhz, 链路上限, PHY 像素上限 600 MHz)、
  // 宽高 ≤ 4096×2304）过滤、再取"锁相环有参数"（RkgDispHdptxRopllFromPixelClock）那些后的完整时序，按 EDID 的
  // 解析顺序（首选在前，与 VidPn 报的模式集同序）；取不到可用模式时只有 1080p60（VIC 16）一条。
  // Port1Applied 是第二个口正在输出的模式：接上时为 1080p60，换模式成功后为实际生效的那条（含 1080p60
  // 回退），Port1AppliedValid = 0 表示没点亮或不输出。Port1LayerBound = 1 表示 ESMART0 已绑到 VP1；
  // 换模式与关输出都会解绑，所以调用方在它们之后清 0。
  // 并发：这些字段只在 PASSIVE 的接上、Commit、可见性与关输出路径改；除设备启动（RkgDispStart，单线程）外，
  // 读快照与写都在 Disp->Lock 里。热插拔线程也按这个口径。
  RKG_DISP_EDID_MODE Port1Modes[RKG_DISP_EDID_MAX_MODES];
  ULONG               Port1ModeCount;
  RKG_DISP_EDID_MODE  Port1Applied;
  ULONG               Port1AppliedValid;
  ULONG               Port1LayerBound;
  // 第二个口桌面窗口的描述。提交 VidPn 时（dispout_vidpn.c 的 RkgDispPort1DeskWant，PASSIVE、持 Disp->Lock）按本源的
  // 提交模式、缩放与本口的生效模式记下：几何在 Port1Geom（锁内，绑定用）与 DeskGeom[1]（序号保护，翻页读）各一份，
  // 打包的源宽高与行距（RkgDispCalcPort0WinPack，0 = 不知道）在 Port1Win，所属提交号在 Port1WantSeq。几何不可行时
  // 描述保持原样。翻页是窗口的唯一写点：Port1LayerBound = 1 时每一笔按描述与送来的缓冲选写法（整张窗口表或不写，
  // dispout_flip.c 的 RkgDispFlipDeskPlan），表的 VIR 按缓冲的行距写，描述本身翻页只读不写；
  // 没绑时绑定（RkgDispPort1Bind）按描述与同号提交的地址打开窗口。翻页在 DISPATCH/DIRQL，所以 Port1Win 与
  // Port1WantSeq 与 Port0Win 一样只用 Interlocked* 整体读写；提交号先于 Port1Win 写。
  volatile LONG64     Port1Win;
  RKG_DISP_WIN_GEOM   Port1Geom;
  ULONG               Port1GeomValid;   // 1 = Port1Geom 有效
  volatile LONG       Port1WantSeq;

  // ---- 第二个口换模式全部失败之后的待报断开（追加在结构体末尾） ----
  // RkgDispPort1SetMode 全部失败、关输出并清 Tgt[1].Connected 之后在提交的调用栈里登记：先写 Port1DiscTime
  // （GpuNow100ns），再给 Port1DiscPending 加 1。热插拔线程每一拍按 RkgDispCalcPort1DiscAct 判（做法见 dispout_hpd.h 的
  // 同名一节），清掉时用比较交换，只清它读到的那一个值：读完之后又登记的一次留到下一拍。第二个口的拔插处置
  // （RkgDispHpdChange）上报过连接态时直接清 0；RkgDispHpdStart 起线程之前清 0。都只经 Interlocked 读写，不加锁。
  volatile LONG         Port1DiscPending;
  volatile LONG64       Port1DiscTime;

  // ---- 开机时第二个口的后台接上（追加在结构体末尾） ----
  // HPD 在开机时已高：连接态在 StartDevice 里先记上（系统查子设备时 EDID 可能还没读完），接上与读 EDID 交给热插拔线程
  // （RkgDispPort1Connect），读完经连接变化队列报一次。Port1EdidPending 非 0 = 这一次读还没结束；系统的描述符查询经
  // RkgDispPort1EdidWait 等 Port1EdidDone，上限 RKG_DISP_PORT1_EDID_WAIT_MS。Port1BootConnect 是"线程第一拍去做这次
  // 接上"的标记，Port1BootReady 是启动时前提核对（只读）的结论，Port1BootStart100ns 是结论行的用时起点。都只经
  // Interlocked 或热插拔线程单写读写。
  volatile LONG         Port1EdidPending;
  volatile LONG         Port1EdidOk;        // 1 = 这一次后台读成功（只给日志与单测读，描述符按缓存判）
  KEVENT                Port1EdidDone;      // 这一次读结束（成功或失败）时置位；RkgDispPort1EdidEnd 写
  volatile LONG         Port1BootConnect;   // 1 = 等线程第一拍调一次 RkgDispPort1Connect
  volatile LONG         Port1BootReady;     // 启动时 RkgDispPort1Preflight 的结论（1 = 只读核对全部满足）
  ULONG64               Port1BootStart100ns;
} RKG_DISP_PORT1_ST;

// L3 状态机 · DpTgt：目标 2（DP 输出）：控制器、连接器绑定、已生效模式、翻页闸门与统计。
//   收进 8 个原成员；主要写者（产品代码的写点数）：dispout_dptgt.c(38) dispout_dpaux.c(13) dispout_core.c(9) dispout_flip.c(4)。
typedef struct _RKG_DISP_DPTGT_ST {
  // ---- 目标 2（DP 输出）----
  // DP0 控制器的状态：寄存器窗口（由 RkgDispCreate 按 _CRS 的资源映射）、AUX 与链路参数、EDID 缓存。窗口缺失时
  // 各指针为 NULL，目标 2 保持断开，其余显示路径不受影响。RkgDpInit 建初值，RkgDpAttach 交入窗口。
  RKG_DP Dp;
  // 与连接器驱动的绑定：设备接口的到达通知、事件回调与状态快照的查询。启动设备时由显示目标接入建立。
  RKG_DPCONN DpConn;
  // DPA-OUT-TGT-HPD：连接器的 DP 状态变化时置它，让热插拔线程提前醒（连接器驱动的事件回调只置事件，状态以
  // RkgDpConnQueryState 的快照为准）。NotificationEvent，RkgDispCreate 初始化；RkgDispStart 把它交给
  // RkgDpConnStart，线程在建线程之前就等它。DpConnStarted = 1 表示 RkgDispStart 调过 RkgDpConnStart（它的锁已
  // 初始化，失败也可以安全地调 RkgDpConnStop），RkgDispStop 只在这时为 1 时调一次 Stop。
  KEVENT DpWakeEvent;
  BOOLEAN DpConnStarted;
  // 目标 2 的模式记录：点亮成功时记硬件正在出的模式；显示器关闭或子设备 D1/D2/D3 期间的 commit 把它更新成
  // 待 D0 恢复的模式。DpAppliedValid 只有一种含义——硬件已按这份模式点亮并可扫描；记录路径绝不把它置 1。
  // 断开、失败、D3 与关输出清 Valid，但保留模式字节供恢复或下一次比较；CommitVidPn 只有在 Valid 为 1 时才按它判
  // "硬件已是这个模式"。
  RKG_DISP_EDID_MODE DpApplied;
  BOOLEAN            DpAppliedValid;
  // 目标 2 的翻页门（bit31 开放位 + 低 31 位未完成翻页数，迁移规则是 dispout_dp.h 的纯函数）。
  // DIRQL 翻页只在写 CLUSTER0/VP0 提交前的微秒段进入；PASSIVE 拆除在操作锁内先关门、等计数归零再关窗/待机/关输出。
  volatile LONG      DpFlipGate;
  // 目标 2 的统计与最近一次连接器快照，给 0xE03 的 DP 块用（不进 0xE03 的布局：块仍是 156 字节，字段从这里取）。
  // 快照由热插拔线程每拍写一次（SnapValid = 0 表示还没有取过快照，其余快照字段无意义）；接上与断开由处置计数；
  // 训练与 AUX 的四个计数抄 RKG_DP 的同名计数（dispout_dp.c 更新它们，这里在每拍与换模式之后同步）；最近一次失败
  // 由各失败路径写（阶段号见 dispout_calc.h 的 RKG_DISP_DPFAIL_*）。
  // 计数用 Interlocked 改，别的字段是单个对齐的字，诊断只读一份可能半更新的快照。
  struct {
    ULONG SnapValid;     // 1 = 下面八个快照字段取自一次真实查询
    ULONG Available;     // 连接器驱动在 D0 且组合 PHY 的寄存器已映射
    ULONG DpConfigured;  // 已按某个引脚分配完成配置
    ULONG PinAssignment; // USBC_PIN_ASSIGNMENT_*
    ULONG DpLanes;       // 连接器报告的 DP 通道数：2 或 4；未配置为 0
    ULONG HpdHigh;       // 快照的 HPD 电平
    ULONG HpdSeq;        // 快照的 HPD 变化累计次数
    ULONG IrqHpdSeq;     // 快照的 IRQ_HPD 累计次数
    ULONG PhyFailed;     // 组合 PHY 的最近一次切换失败
    volatile LONG Connects;    // 目标 2 接上的次数
    volatile LONG Disconnects; // 目标 2 断开的次数
    volatile LONG TrainOk;     // 训练通过的次数（RKG_DP.Trainings 减 TrainFailures）
    volatile LONG TrainFail;   // 训练失败的次数
    volatile LONG Retrains;    // 链路守护重新训练的次数
    volatile LONG AuxFails;    // AUX 传输失败的次数
    ULONG FailStage;     // 最近一次失败的阶段号；0 = 没有记录过失败
    ULONG FailRead;      // 那个阶段失败时读到的寄存器或状态值；0 = 没有记录
  } DpStats;
} RKG_DISP_DPTGT_ST;

// L3 状态机 · LightUp：点亮序列的上下文：一次性准备、拒绝计数、每口就绪结论、模式表日志签名。
//   收进 6 个原成员；主要写者（产品代码的写点数）：dispout_vidpn.c(6) dispout_mode.c(6)。
typedef struct _RKG_DISP_LIGHTUP_ST {
  // ---- 第一个口的换模式（Parameters\FirstPortModeset） ----
  // 每口最近一次的结论（下标 = 目标号）：接上、提交、绑定失败与换模式之后由 RkgDispPortReadyNote 写、Escape 0xE0E
  // 读。写入与读取都在 PASSIVE，两侧持 Disp->Lock，写侧递增 Seq 包住整份更新，读侧比较前后 Seq 相同才采用（写法见
  // RKG_DISP_PORT_READY 的说明）。
  RKG_DISP_PORT_READY Ready[RKG_DISP_PORT_COUNT];

  // ---- 端口 0 的 ESMART2 当前窗口 ----
  // 两个口模式表那一行日志上一次的内容（签名）与"写过没有"，按目标号。每次重建都打这一行，内容与上一次相同时降为 D，
  // 变了（含换了显示器）才打 I（系统开机后几秒内会枚举几十次，内容一字不差）。
  uint64_t            PortTableSig[RKG_DISP_TGT_COUNT];
  ULONG               PortTableLogged[RKG_DISP_TGT_COUNT];

  // ---- 点亮序列的上下文状态（dispout_mode.c） ----
  // 都随上下文分配清零，初值 0 即正确（RkgDispCreate 用 ExAllocatePool2 分配）；放在上下文里而不放文件静态，
  // 重启 GPU 设备、新建上下文时不会带着上一个上下文的值。
  // ModePrepared：第二个口的一次性准备（GRF 复用、TX_ON）已做；接上时置，关输出与显示器关停清。换模式不重复做
  //（重复调 TxOnSet 会把进入前状态记为"已高"，关输出就恢复不回去）。调用方持 Disp->Lock。
  // Port0NoBufCount：第一个口换模式在第 0 步因新窗口没有几何拒绝的次数（第一次写 W，之后降 D）。Interlocked。
  // LinkErrSkipSeq：链路诊断查询按原因（RKG_DISP_SCDC_ERR_SKIP_*，下标 0 不用）跳过 SCDC 错误读取的次数，第一次写
  // 一行原因。容量 3 与 RKG_DISP_SCDC_ERR_SKIP_COUNT 相同（那个常量定义在本结构之后，dispout_mode.c 用 C_ASSERT 钉住）。
  // Interlocked。
  BOOLEAN               ModePrepared;
  volatile LONG         Port0NoBufCount;
  volatile LONG         LinkErrSkipSeq[3];
} RKG_DISP_LIGHTUP_ST;

// L3 状态机 · Recover：提交失败之后的恢复。
//   收进 6 个原成员；主要写者（产品代码的写点数）：dispout_vidpn.c(11) dispout_hpd.c(5)。
typedef struct _RKG_DISP_RECOVER_ST {
  // ---- 第二个口的两个测试开关 ----
  // 提交失败之后的恢复（判据与时长见 dispout_hpd.h 的同名一节）。五格都只经 Interlocked 读写，不加锁：
  //   RecoverReq：Commit 判失败时置上涉及的口（位同 PortMask），热插拔线程到点处置后清掉。
  //   RecoverReqTime：每个口最后一次失败的提交的时刻（GpuNow100ns），Commit 写、线程读。
  //   RecoverReapply：线程开始按拔掉读时置上；接回之后第一次给这个口的目标模式的提交用掉它（那一次测试开关不起作用，
  //   再失败也不再排恢复）。
  //   RecoverHold：恢复挂起的口（位同 PortMask）。接回之后系统重新套用配置的那一次也失败时置上，之后的失败不排恢复；
  //   Commit 给这个口套上模式成功、或这个口真的拔掉一次时清掉（RkgDispCalcRecoverHold）。
  //   RecoverHeldFails：挂起期间每个口失败的提交数，只给日志读；挂起解除时清 0。
  //   CommitFailMask：最近一次提交里请求的模式没有生效的口（RkgDispCalcCommitFailMask）；提交本体进入时清 0，判失败时
  //   写。时序提交入口在本体返回之后读它，只给这些口的路径报链路配置失败。
  volatile LONG   CommitFailMask;
  volatile LONG   RecoverReq;
  volatile LONG64 RecoverReqTime[RKG_DISP_TGT_COUNT];
  volatile LONG   RecoverReapply;
  volatile LONG   RecoverHold;
  volatile LONG   RecoverHeldFails[RKG_DISP_TGT_COUNT];
} RKG_DISP_RECOVER_ST;

// L3 状态机 · Test：测试开关：HdmiTestMask、EdidTestPort1、DispTestCommitFail。
//   收进 10 个原成员；主要写者（产品代码的写点数）：dispout_hpd.c(10) dispout_core.c(4)。
typedef struct _RKG_DISP_TEST_ST {
  // ---- 第二个口的两个测试开关 ----
  // Parameters\HdmiTestMask 的当前值：bit1 把端口 1 的 HPD 读成低，bit9 每次由 0 变 1 清一次端口 1 显示器的
  // SCDC 0x20，其余位不起作用（位与判据见 dispout_hpd.h 的测试开关一节）。热插拔线程每 1 s 重读一次（与守护
  // 同一节拍）；线程起来之前只有开机的上电前提核对读它，所以 HdmiTestMaskRead 记下"已经读过"，那条路径只读
  // 这一次，之后只取这份缓存 —— 采样、播种与前提核对用的是同一个量，不会出现两边不一致。取值变化时只有换出
  // 旧值的那一个调用者记一行（同 HpdForceMask 的做法）。
  volatile LONG HdmiTestMask;
  volatile LONG HdmiTestMaskRead;
  volatile LONG HdmiTestBadSt;             // 上次记过日志的 HdmiTestMask 读取失败码（同一个码只记一次）
  volatile LONG HdmiTestBadCount;          // HdmiTestMask 读取失败的总次数（同一码只写第一次，之后只加它）
  // Parameters\EdidTestPort1：第二个口读到 EDID 之后（不论成败）用这里那份顶掉缓存。三个去重格都是尽力计数
  // （口径同 DdcScdcFailSeen/Count：只给日志读，不参与判定）：EdidTestRejectWritten 是已写过 W 行的原因位图
  // （位 = 1 << RKG_DISP_EDID_TEST_*），EdidTestRejects 是拒绝替换的总次数，EdidTestBadSt 是上次记过日志的
  // 读取失败码。只有第二个口的读点在动它们，第一个口与它的模式表都不经过这里。
  volatile LONG EdidTestRejectWritten;
  volatile LONG EdidTestRejects;
  volatile LONG EdidTestBadSt;
  // Parameters\DispTestCommitFail 上一次读到的值（CommitVidPn 与第一个口上电通过 RkgDispReadTestCommitFail 共用读取，
  // 值变了写一行 I）、上次记过日志的读取失败码与读取失败的总次数（同一个码只写第一次 W，之后只加计数）。都在 PASSIVE 读写，
  // 写法同 HdmiTestMask。
  volatile LONG TestCommitFail;
  volatile LONG TestCommitFailBadSt;
  volatile LONG TestCommitFailBadCount;
} RKG_DISP_TEST_ST;

// L3 状态机 · Output：每口输出：立体、像素时钟、线路状态、DP 线路与 HDR、线路格式偏好、HDR10 开关。
//   收进 7 个原成员；主要写者（产品代码的写点数）：dispout_mode.c(4) dispout_core.c(2)。
typedef struct _RKG_DISP_OUTPUT_ST {
  // ---- 源与目标 ----
  // 每口最近一次点亮序列真正使用的立体源状态与交给 VP/PHY 的像素时钟。Stereo 随提交记录可能先变，硬件
  // 回滚不能再实时读它；点亮序列真正写成时记录这两项，端口 0 的 SNAP 写回路径把两项归零失效。0 表示没有
  // 可信任的点亮输出记录（固件输出或记录失效），使用方不得由它反推帧封装。帧封装时 OutClockKhz 是加倍后的
  // 输出时钟，音频确保与重试都用它。
  ULONG PortAppliedStereo[RKG_DISP_PORT_COUNT];
  ULONG PortOutClockKhz[RKG_DISP_PORT_COUNT];
  RKG_DISP_WIRE_STATE Wire;
  // 目标 2（DP）的线路记录。与上面 Wire.Port[] 同义（这一口现在按什么编码与位深出图），但目标 2 不是
  // HDMI 口，不进按口号定长的数组：单开一格，由 RkgDispDpSetMode 在换模式开始时按 Tgt[2] 的记录写（Valid = 1），
  // 换模式失败、D3 与停止设备按 DpAppliedValid 同一处清 0。写在 PASSIVE、持 Disp->Lock；读它的是换模式比较
  // （dispout_vidpn.c 的 RkgDispCommitDpMode）与同一次换模式的后续几步（本函数内一份参数带下去）。
  RKG_DISP_DP_WIRE DpWire;
  // 目标 2 的组 2（HDR 静态元数据 SDP）的序号记录。点亮与热插拔线程的每一拍都在 Disp->Lock 下读写。
  RKG_DISP_DP_HDR DpHdr;

  // ---- 线路格式偏好（追加在结构体末尾） ----
  // Parameters\WireFormat 的原始值：0 自动（两种 YCbCr 都按 EDID 与链路上限报）、1 只报 YCbCr 4:4:4、
  // 2 只报 YCbCr 4:2:2、3 只报 YCbCr 4:2:0（测试用，让系统只见到一种编码）。RkgDispCreate 与其它显示开关一起读一次；
  // 目标模式集与模式表日志读它，改后要重启 GPU 设备。其它值按 0 处理。
  ULONG                 WireFormat;

  // ---- HDR10 开关的有效值（追加在结构体末尾） ----
  // Parameters\HdrCaps 的有效值：1 = HDR10 各项都做（没写时的缺省）；0 或其它值 = 都不做。RkgDispCreate 与其它
  // 显示开关一起按原值读一次（不归一），再经 RkgDispCalcHdrCapsEffective 定有效值：开关为 1
  // 而 GpuDisplay 为 0 或 DxgkDdiSetTimingsFromVidPn 没挂时记 0，其余情形就是原值。类型 16 与类型 19 的应答、
  // 链路能力位、格式 31 的源模式、模式行为请求与线路格式开关的连带都读这个字段，所以一处按 0 处理，各处一致。
  ULONG                 HdrCaps;
} RKG_DISP_OUTPUT_ST;

// L3 状态机 · SetTiming：SetTimingsFromVidPn：待处理位、每目标记录、拒绝去重与计数。
//   收进 5 个原成员；主要写者（产品代码的写点数）：dispout_vidpn.c(7)。
typedef struct _RKG_DISP_SETTIMING_ST {
  // ---- 源与目标 ----
  // 时序提交入口这一次选中的线路格式与色彩空间：在提交本体之前写成 pending，由本体的
  // RkgDispCommitPendingApply 在取完提交前记录之后写进 Tgt[]，所以同一次提交的换模式读到的就是本次的编码；
  // 提交失败时本体按提交前的记录退回，入口再把 pending 清掉。SetTimingPending 是目标位图（0 = 没有）。
  ULONG SetTimingPending;
  RKG_DISP_SET_TIMING_REC SetTimingRec[RKG_DISP_TGT_COUNT];

  // ---- SetTimingsFromVidPn 的拒绝去重与计数（追加在结构体末尾） ----
  // 键 = 结果码 × 10 + 字段码（见 dispout_calc.h 的 RKG_DISP_SET_TIMING_*），100 个键。SetTimingRejectSeen 是
  // 4 个 32 位字（100 位）的已写位图；SetTimingRejectCount 是每个键的总次数（含写日志的那次）。同一键只在第一次
  // 写出完整原因（路径序号、目标、端口、字段与取值），之后只计数。SetTimingCalls 是调用次数，供诊断读。
  // 写在 PASSIVE 的 DDI 入口，只有这一处；不加锁（该入口系统串行调用）。
  ULONG                 SetTimingCalls;
  ULONG                 SetTimingRejectSeen[4];
  ULONG                 SetTimingRejectCount[RKG_DISP_SET_TIMING_REJECT_KEYS];
} RKG_DISP_SETTIMING_ST;

// L4 DDI 前端 · Flip：翻页：计数、分类诊断、拒绝注入开关、每源主表面。
//   收进 22 个原成员；主要写者（产品代码的写点数）：dispout_flip.c(38) dispout_core.c(12) escape.c(2)。
typedef struct _RKG_DISP_FLIP_ST {
  // ---- 翻页计数（0xE03 FlipCount / FlipReject） ----
  volatile LONG FlipCount;
  volatile LONG FlipReject;
  // 每次翻页按分配记录分类、按降级原因分别计数（停设备的 "disp present counts" 行打出）。
  // 翻页路径在 DISPATCH/DIRQL 用 Interlocked* 改；开关为 0 时一笔不动。
  volatile LONG FlipMain;                              // 分类为 dwm 主表面的翻页次数
  volatile LONG FlipDisplayable;                       // 分类为可显示分配的翻页次数
  volatile LONG FlipOther;                             // 分类为其它（含记录读不到）的翻页次数
  volatile LONG FlipIfex;                              // Flags.IndependentFlipExclusive 为 1 的翻页次数（另计）
  volatile LONG FlipDowngrade;                         // 核对不兼容、或要写的口全都配不上描述时一笔不写的翻页次数
  volatile LONG FlipDownReasons[RKG_DISP_DFLIP_R_COUNT]; // 按原因码分的降级次数（下标 = RKG_DISP_DFLIP_R_*，0 不用）
  volatile LONG FlipNoRecord;                          // 分配记录读不到、没核对就按原路径写硬件的翻页次数
  volatile LONG FlipNoRecordSeen;                      // 记录读不到的原因位图（位 = RKG_DISP_FLIP_NOREC_*），每种只写第一次

  // ---- 翻页诊断（Parameters\FlipTrace，缺省关；记录结构见 dispout_calc.h） ----
  // RkgDispCreate 在开关打开时分配环形与转变表（PASSIVE），翻页路径在任意 IRQL 只写自己的槽：序号用
  // InterlockedIncrement 取槽，槽内写入无锁（并发只可能各写各的槽，转储时半新半旧的条目照打）。
  // FlipLastClass 按源记上一个分类（0xFF = 还没有），读改写用 InterlockedCompareExchange——并发翻页在
  // 同一源上极少见，竞争最多多记一条转变，不丢信息。
  PRKG_DISP_FLIP_TRACE_ENTRY FlipTrace;                // 翻页环形（NULL = 开关关）
  PRKG_DISP_FLIP_TRANS FlipTrans;                      // 类别转变表（NULL = 开关关）
  volatile LONG FlipTraceSeq;                          // 环形序号（从 1 起；也是条目的 Seq）
  volatile LONG FlipTransN;                            // 转变表已记条数（封顶 RKG_DISP_FLIP_TRANS_N）
  volatile LONG FlipTransOverflow;                     // 转变表满后发生转变的次数（只计数）
  volatile LONG FlipLastClass[RKG_DISP_SRC_COUNT];     // 每源层 0 上一个分类（RKG_DISP_FLIP_CLASS_NONE 起）
  // 叠加层（层 1、层 2）的诊断：开关开着时，第 3 版多平面翻页每写通一层叠加层，按它的分配记录分类、计数并记一条
  // 环形（RkgDispFlipTraceOverlays）。开关关时一笔不动。下标 [层 - 1]。
  // FlipOvLastClass 存"分类 + 1"，0 = 该（源、层）还没翻过页（RKG_DISP 整块清零即是初值，见 RkgDispCalcFlipOvLastPrev）。
  volatile LONG FlipOvLastClass[RKG_DISP_SRC_COUNT][RKG_DISP_FLIP_TRACE_LAYERS - 1u];
  volatile LONG FlipOvClass[RKG_DISP_FLIP_TRACE_LAYERS - 1u][RKG_DISP_FLIP_COUNT_CLASSES];  // 每层按分类的翻页次数

  // ---- 拒绝路径的上板开关（追加在结构体末尾） ----
  // Parameters\FlipRejectOnce：1（或其它不是 2、3 的非 0 值）时设备启动后的第一笔翻转按"段号不是 2"拒绝一次；
  // 2 时第一笔每帧翻页在写点之前按"写点拒绝"处理一次；3 时第一笔慢路径翻页在写点写入并读回之后按超时处理一次
  // （按原值读，缺省不设）。值与"已命中一次"的记录放在同一个 32 位字里（dispout.h 前段的 RKG_DISP_FLIP_REJECT_*）：翻页用比较
  // 交换把它并上已命中位，保证只命中这一笔；设定侧（写入 Escape 0xE0F 与每 1 s 的注册表重读）整字换成新值，
  // 同时清掉已命中位，两笔 Interlocked 竞争时不会丢掉新值、也不会命中两次。翻页每笔只读上下文里的字、不读注册表；
  // 改后不用重启 GPU 设备。
  volatile LONG         FlipRejectOnce;
  // 上一次从注册表读到的 FlipRejectOnce 原值（FlipRejectOnceReg）。每 1 s 的重读只在注册表里的值变了时换掉上面那个字：
  // 经 0xE0F 设定的值因此不会被注册表里的旧值盖掉，而管理员改了注册表仍然在下一次重读时生效（后备）。
  ULONG                 FlipRejectOnceReg;

  // ---- 每个源最近一次翻页送来的主表面（追加在结构体末尾） ----
  // 翻页在写硬件（或口都关着、只记地址）之前记下（RkgDispFlipMainBufNote）；被拒、降级与配不上描述的那几笔不记。
  // 翻页之外重写桌面窗口（休眠恢复、显示器唤醒，RkgDispDeskRewrite）按它与翻页同一个判定选写法。翻页可能在 DIRQL，
  // 记录按序号保护：写前 MainBufGen 加 1（奇数 = 正在写），写完再加 1；读侧前后两次序号相同且为偶数才用。
  RKG_DISP_MAIN_BUF     MainBuf[RKG_DISP_SRC_COUNT];
  volatile LONG         MainBufGen[RKG_DISP_SRC_COUNT];
} RKG_DISP_FLIP_ST;

// L4 DDI 前端 · Plane：多平面叠加：开关、两个 DDI 计数、完成上报、图层池、一笔提交与完成记账。
//   收进 34 个原成员；主要写者（产品代码的写点数）：dispout_mpo.c(65) dispout_flip.c(15) dispout_irq.c(2) dispout_core.c(1)。
typedef struct _RKG_DISP_PLANE_ST {
  // ---- 多平面叠加的开关与两个 DDI 的计数（追加在结构体末尾） ----
  // Mpo 在显示上下文建立时读一次：0 = 不报叠加平面、每源一个平面；1 = 按每口的池；2 = 探测档，
  // 能力按池报、核对只放行单平面，两个以上平面的请求一律拒并把原因写成 "probe mode"。
  // 其余非 0 值按 1 处理（日志写原值）。改后要重启 GPU 设备。
  ULONG                 Mpo;
  // 两个 DDI 的调用计数与拒绝去重。MpoCapsCalls 每源记能力查询次数（含返回 0 个平面的那几次）；
  // MpoCheckCalls 每源记核对次数（三档都计，一次调用涉及该源记一次），探测档用它的前 8 次逐平面
  // 写日志。放行与拒绝的分计数、能力的最近一次取值在 RKG_DISP_PLANEDIAG_ST 的结论计数一节。MpoRejectCount 按（源，字段码）
  // 计数：第一次写一行带原因的日志，之后只加计数（下标上限 32，字段码当前最大 22）。
  // MpoProbeRejects 记探测档因两个以上平面被拒的次数，第一次写一行，之后只计数。
  volatile LONG         MpoCapsCalls[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoCheckCalls[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoRejectCount[RKG_DISP_SRC_COUNT][32];
  volatile LONG         MpoProbeRejects[RKG_DISP_SRC_COUNT];

  // ---- 多平面翻页的完成上报与探查档的自退出（追加在结构体末尾） ----
  // MpoCapsOn：qai.c 报了 SupportMultiPlaneOverlay = 1 时置 1。只有这时系统才发带多平面标志的翻页，DPC 才可能
  // 改报带 PresentId 的垂直同步；开关 Mpo 为 0 时一直是 0，上报与改动前逐位相同。
  // MpoVsyncReports：报成 CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2 的通知数（DPC 改）。MpoVsyncLastId 与 MpoVsyncLogged
  // 只给日志用：每源上一次写进日志的 PresentId 与已写的行数，只有 DPC 读写；DPC 万一并发最多多写或少写一行。
  // MpoProbeExited：探查档已退出（Parameters\Mpo 已改回 0），本次加载不再做第二次。用 InterlockedCompareExchange 抢。
  volatile LONG         MpoCapsOn;
  volatile LONG         MpoVsyncReports;
  volatile LONG         MpoVsyncLogged;
  ULONG64               MpoVsyncLastId[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoProbeExited;

  // ---- 图层池的启用与撤回（追加在结构体末尾） ----
  // 每口最多两个叠加窗口（三平面；第二维下标 = 层号 − 1）：第二个口缺省 ESMART1（bit1 时
  // ESMART0 加 ESMART1），第一个口缺省 ESMART3（只在 HwCursor = 0 时归池；bit0 换 CLUSTER2 桌面后是
  // CLUSTER3 加 ESMART2）。启用只做一次性写（Esmart 的窗口延迟）；窗口的身份（读通道号与总线号）、内容与
  // WIN_EN 由翻页的写表写。MpoOverlayOn 记"本驱动已启用这个窗口"（蓝屏路径据此挑要关的窗口，撤回据此判要不要
  // 动寄存器）；MpoOverlayWin 是启用时那个窗口的编号（撤回按它算偏移，撤回时池可能已经不可用）。
  // MpoPoolRejects 按（口，原因）记没启用成的次数：第一次写一行带原因的日志，之后只计数。
  ULONG                 MpoOverlayOn[RKG_DISP_PORT_COUNT][2];
  ULONG                 MpoOverlayWin[RKG_DISP_PORT_COUNT][2];
  volatile LONG         MpoPoolRejects[RKG_DISP_PORT_COUNT][4];
  // 立体源的右视图窗口：借到的第一个叠加窗口（RKG_DISP_WIN_*，0 = 没借）与借用源号 + 1。提交在 PASSIVE 借还，
  // 翻页在 DIRQL 只读；单个 32 位量用 Interlocked* 读写，翻转只发生在换提交之间。
  volatile LONG         StereoRightWin[RKG_DISP_PORT_COUNT];
  volatile LONG         StereoRightOwner[RKG_DISP_PORT_COUNT];
  volatile LONG         StereoRightReject[RKG_DISP_PORT_COUNT];
  // 右窗硬件状态：1 = 最近一次右窗写表已随桌面窗口同一笔发出、或关窗没有确认，硬件可能仍开着；0 = 没开过或
  // 关窗读回确认。与借用记录分开：关窗失败时借用保留，池不能把可能仍在取数的窗口再分给别人。
  volatile LONG         StereoRightHwOpen[RKG_DISP_PORT_COUNT];

  // ---- 多平面一笔提交（追加在结构体末尾） ----
  // 叠加平面在"待生效的一笔"与"已生效的一笔"里的编号与窗口 MST，按（源，层号）记：层 0 的编号用 Src[] 里的
  // PendingPresentId 与 ScanPresentId，这里是层 1、层 2（每口最多三个平面，见 dispout_mpo.h 的 RKG_DISP_MPO_MAX_PLANES）。
  // 两笔的其余部分（提到的层、关掉的层、写组序号）在本结构末尾"一笔提交的完成记账"那一组。只在中断同步里写（翻页 DDI、
  // ISR，PASSIVE 的调用方经 RkgDxgkSynchronize），DPC 按 MpoScanGen 读；64 位量一律 Interlocked*64。
  volatile ULONG64      MpoPendId[RKG_DISP_SRC_COUNT][3];
  volatile ULONG64      MpoPendPa[RKG_DISP_SRC_COUNT][3];
  volatile ULONG64      MpoScanId[RKG_DISP_SRC_COUNT][3];
  volatile ULONG64      MpoScanPa[RKG_DISP_SRC_COUNT][3];
  // 层 1、层 2 最近一次翻页（或关窗）写到的叠加窗口（RKG_DISP_WIN_*），按（源，层号）记。哪个下标有窗口看
  // MpoFlipWinOn，不看编号是不是 0：CLUSTER0 的编号就是 0，而它可以是第二个口的第二个叠加窗口。
  // 中断确认与写点的关窗按它找窗口：窗口的身份由翻页写表带上，启用那一步只是提前写一遍，不是门
  // （第一个口 bit0 换窗后 HwCursor = 1 也没有启用调用点，翻页照样写窗口，确认照样要找到它）。
  // 写点在翻页本体与关窗那一处（中断同步），先写它再写待确认记录；清在撤回（RkgDispMpoPoolDisable）与复位。
  volatile LONG         MpoFlipWin[RKG_DISP_SRC_COUNT][3];
  // 上面那份记录有没有窗口：位 1 = 层 1、位 2 = 层 2（与 MpoFlipWin 的第二维同号）。为什么不能拿编号 0 当"没有"：
  // CLUSTER0 的窗口编号就是 0，按 0 判会让"这一层在 CLUSTER0 上开着"读成"这一层没有窗口"——按层关窗查不到它、
  // 复位与蓝屏的清单也放不进它，旧画面就一直扫着。读写在中断同步里（翻页 DDI、关窗、复位），单个 32 位量用
  // Interlocked*。
  volatile LONG         MpoFlipWinOn[RKG_DISP_SRC_COUNT];
  // 多平面的翻页计数与拒绝分格：MpoFlipCount 记写清单真的排出来的次数；MpoFlipRejects 按（源，原因）记两个
  // 设扫描地址 DDI 被拒的次数，每一次拒绝都计一格，所以各格之和 = MpoReject + Mpo3Reject。原因码见 dispout_mpo.h 的
  // RKG_DISP_MPO_FL_*，窗口写表的字段错另按字段码各占一格（原因码 RKG_DISP_MPO_FL_MAX（19）个加字段码 RKG_DISP_MPO_WF_MAX（25）个，共 44 格，数组已用满；再加原因码或字段码之前先放大数组，越界的格号由 RkgDispMpoFlipSlot 夹到最后一格）。
  volatile LONG         MpoFlipCount;
  volatile LONG         MpoFlipRejects[RKG_DISP_SRC_COUNT][44];

  // ---- 一笔提交的完成记账：整笔写组 + 本口 CFG_DONE 自清（追加在结构体末尾） ----
  // 参考在帧起点中断里读 REG_CFG_DONE，本口位已自清才把这一笔提交的事件发出
  // [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2028-2036、2347-2358]。每源一份"待生效的一笔"与"已生效的
  // 一笔"（规则见 dispout_mpo.h 的 RKG_DISP_MPO_SET；编号与地址在 Src[] 与上面的 MpoPend*/MpoScan* 里）：
  //   MpoCommitSeq[源]：本源的写组发布序号。设扫描地址的 DDI 把寄存器与 CFG_DONE 都写完之后加 1（RkgDispMpoPublish）。
  //   MpoFlipTag[源]：待生效的一笔的写组序号（0 = 没有）。记进第一层时取 MpoCommitSeq + 1（RkgDispMpoPend），所以发布
  //     之前它总比已发布的序号大。
  //   MpoPendLayers[源]、MpoPendClosed[源]：待生效的一笔提到的层与其中关掉的叠加层（位 L = 层 L）。
  //   MpoScanClosed[源]：已生效的一笔里关掉的叠加层。
  //   MpoLatchSeq[源][口]：这个口最近一次帧起点中断里 CFG_DONE 本口位已自清时读到的本源发布序号——这个序号及以前的
  //     写组都已进了硬件。中断读序号在读 CFG_DONE 之前。
  //   MpoScanGen[源]：已生效的一笔的序号锁。写方（中断同步里）先加 1（奇数 = 正在写）、写完再加 1；DPC 前后两次读到
  //     同一个偶数才用读到的一笔。
  // 中断在需要确认的口都锁存到 MpoFlipTag 时把待生效的一笔整笔合进已生效的一笔（RkgDispMpoLatch，判据
  // RkgDispCalcFlipConfirmed），不读窗口的 MST 与 WIN_EN。
  volatile LONG         MpoCommitSeq[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoFlipTag[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoPendLayers[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoPendClosed[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoScanClosed[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoLatchSeq[RKG_DISP_SRC_COUNT][RKG_DISP_PORT_COUNT];
  // 目标 2 的 VP0：最近一次帧起点中断里 CFG_DONE 的 VP0 位已自清时读到的本源发布序号（与 MpoLatchSeq 同一个口径）。
  // 两个 HDMI 口的锁存放在 MpoLatchSeq[源][口]，VP0 不是口，另放一份。
  volatile LONG         MpoLatchDp[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoScanGen[RKG_DISP_SRC_COUNT];

  // ---- 同一层在一笔生效之前被提两次的次数（追加在结构体末尾） ----
  // 中断同步里记账时加 1（dispout_mpo.c 的 RkgDispMpoPendSync），第一次与之后每 256 次经日志环写一行。
  volatile LONG         MpoPendOverwrite;
} RKG_DISP_PLANE_ST;

// L4 DDI 前端 · PlaneDiag：多平面叠加的诊断：设扫描地址计数、最近一次拒绝、结论计数、拒绝与通过行、完成上报诊断。
//   收进 42 个原成员；主要写者（产品代码的写点数）：dispout_mpo.c(48) dispout_flip.c(19) escape.c(6)。
typedef struct _RKG_DISP_PLANEDIAG_ST {
  // ---- 多平面叠加的设扫描地址：一个平面，源 0 与源 1 都接。三个量在 DIRQL 用 Interlocked* 改，
  //      0xE03 出参末尾的多平面翻页计数块（RKG_DISP_MPO_COUNT_STATE）报这几个量。
  volatile LONG MpoCount;      // 收下的次数（平面开着，翻页本体或只换叠加平面的那一路回了成功）
  volatile LONG MpoOff;        // 平面数为 0 或平面没开、没写地址的次数
  volatile LONG MpoReject;     // 被拒的次数（含翻页本体拒绝的；每一次都计进 MpoFlipRejects）
  // 第 3 版（…Overlay3）同样三个量。与第 1 版分开计，日志行按版本前缀区分（mpo / mpo3），
  // 一次翻页走了哪一版、被哪一版拒都能从停设备的日志对上。
  volatile LONG Mpo3Count;
  volatile LONG Mpo3Off;
  volatile LONG Mpo3Reject;

  // ---- 最近一次两平面翻页的拒绝（追加在结构体末尾，诊断用） ----
  // 计数仍在上面的 MpoFlipRejects；这里只留最近一次，0xE03 末尾的那一块（dispout_diagout.h 的 RKG_DISP_MPO_STATE）报"哪一个
  // 平面、什么原因"。写点在 RkgDispMpoFlipReject（中断同步里跑，只写 6 个 32 位量与一段短字符串，不拿锁、不分配）；
  // 读在 PASSIVE（0xE03），可能读到半更新的组合，只用于诊断，不参与任何判据。没有拒绝过时 Src = 0xFF。
  volatile LONG         MpoLastRejSrc;
  volatile LONG         MpoLastRejPlane;
  volatile LONG         MpoLastRejLayer;
  volatile LONG         MpoLastRejPort;
  volatile LONG         MpoLastRejWhy;
  volatile LONG         MpoLastRejField;
  volatile LONG         MpoLastRejValue;
  CHAR                  MpoLastRejText[RKG_DISP_MPO_WHY_CHARS];

  // ---- 两个多平面 DDI 的结论计数（追加在结构体末尾，诊断用） ----
  // 核对放行时以前不计数也不写日志，上板看不出系统调没调核对。计数的归属见 dispout_mpo.h 的 RkgDispCalcMpoTally：
  // 一次调用涉及的每个源记一次（MpoCheckCalls 在上面），结论按整次调用记进 MpoCheckPass 或 MpoCheckRejects；
  // 平面数为 0 的关平面调用记 MpoCheckEmpty，平面数非 0 却没有合法源的记 MpoCheckNoSource。
  // MpoCheckLastPlanes 是该源上一次放行时的平面数，变了就多写一行属性（日志限频之外）。
  // MpoCapsBadSource 记源号越界的能力查询；MpoCapsLast 是每源最近一次报的六个字段（MaxPlanes、MaxRGBPlanes、
  // MaxYUVPlanes、OverlayCaps、两个倍率的位型），返回值变了就多写一行，0xE03 也报它。
  // 两个 DDI 都在 PASSIVE；计数用 Interlocked，最近一次取值逐项原子写，读侧可能读到半更新的组合，只用于诊断。
  volatile LONG         MpoCheckPass[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoCheckRejects[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoCheckEmpty;
  volatile LONG         MpoCheckNoSource;
  volatile LONG         MpoCheckLastPlanes[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoCapsBadSource;
  volatile LONG         MpoCapsLast[RKG_DISP_SRC_COUNT][6];
  // 立体源期间的叠加让出：Rejects 按源计拒绝次数（第一次写原因），Yielded 记这个源因立体回过 0 个平面；
  // 离开立体后的第一次能力查询清 Yielded 并写恢复行。
  volatile LONG         MpoStereoRejects[RKG_DISP_SRC_COUNT];
  ULONG                 MpoStereoYielded[RKG_DISP_SRC_COUNT];

  // ---- 多平面翻页的拒绝行与通过行（追加在结构体末尾） ----
  // MpoFlipRejSeen 是每源两个设扫描地址 DDI 合计被拒的次数（与 MpoReject + Mpo3Reject 同一件事，按源分），
  // MpoFlipPassSeen 是每源写或关了叠加窗口的翻页次数；两个都只用来按 RkgDispCalcMpoFlipLogDue 限频。
  // MpoLog 是待写的日志环（结构见上面 RKG_DISP_MPO_LOG_REC）：MpoLogSeq 是写序号（从 1 起），MpoLogRead 是
  // DPC 写到哪一条，MpoLogLost 是还没写出就被新记录盖掉的条数。写在中断同步里（一次一个），读在 DPC。
  volatile LONG         MpoFlipRejSeen[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoFlipPassSeen[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoLogSeq;
  volatile LONG         MpoLogRead;
  volatile LONG         MpoLogLost;
  RKG_DISP_MPO_LOG_REC  MpoLog[RKG_DISP_MPO_LOG_RING];

  // ---- 完成上报的诊断：收下与报出的编号、500 ms 等待行（追加在结构体末尾） ----
  // 按（源，层号）记，层号 0～2。MpoAccId/MpoAccT 是第 3 版翻页收下的最新一次各层（开着的与关掉的）的编号与时刻（中断同步里写，
  // 先写时刻再写编号）；MpoDoneId 是 DPC 报出过的最近一个非 0 编号，MpoWarnedId 是已经写过等待行的编号，两者只有 DPC
  // 读写。MpoRepId/MpoRepT/MpoRepChangeT/MpoRepKind 是每源最近一张通知的各层编号（0 = 这一层不在通知里）、时刻、
  // 编号上一次变的时刻与类型（RKG_DISP_VSYNC_*），DPC 写、0xE03 读（读到半更新的组合只用于诊断）。MpoWaitLogT 是本源
  // 上一行等待行的时刻，MpoWaitLines 是本源写过的等待行数。MpoSetSeen 是本源平面集合变化行的序号。
  // 时刻都是 100 ns 单位（GpuNow100ns，与日志行首的时刻同一个钟）。判据见 dispout_mpo.h 的 RkgDispCalcMpoWaitLate。
  volatile ULONG64      MpoAccId[RKG_DISP_SRC_COUNT][3];
  volatile ULONG64      MpoAccT[RKG_DISP_SRC_COUNT][3];
  ULONG64               MpoDoneId[RKG_DISP_SRC_COUNT][3];
  ULONG64               MpoWarnedId[RKG_DISP_SRC_COUNT][3];
  volatile ULONG64      MpoRepId[RKG_DISP_SRC_COUNT][3];
  volatile ULONG64      MpoRepT[RKG_DISP_SRC_COUNT];
  volatile ULONG64      MpoRepChangeT[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoRepKind[RKG_DISP_SRC_COUNT];
  ULONG64               MpoWaitLogT[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoWaitLines[RKG_DISP_SRC_COUNT];
  volatile LONG         MpoSetSeen[RKG_DISP_SRC_COUNT];

  // ---- 第 3 版翻页原始参数行的计数（追加在结构体末尾） ----
  // MpoRawSeen 是显示上下文建好之后第 3 版设扫描地址的调用次数，MpoRawOffSeen 是其中没有开着的平面的次数；
  // 只用来按 dispout_mpo.h 的 RkgDispCalcMpoRawDue 限次。写在 DDI 入口（中断同步，Interlocked）。
  volatile LONG         MpoRawSeen;
  volatile LONG         MpoRawOffSeen;
} RKG_DISP_PLANEDIAG_ST;

// L4 DDI 前端 · Pointer：硬件光标：状态、图层、形状与位置、换槽超时。
//   收进 17 个原成员；主要写者（产品代码的写点数）：dispout_cursor.c(34) dispout_vop2.c(4)。
typedef struct _RKG_DISP_POINTER_ST {
  // ---- 光标状态 ----
  RKG_DISP_CURSOR Cursor;

  // ---- 硬件光标图层 ----
  // 光标缓冲由本驱动取 64 KiB 非分页页，映射到自管区 IOVA 0x0040_0000（HwCursor = 1 时才取）。
  // 第一个口的光标图层在 RkgDispStart 绑、在 RkgDispStop 的光标一步撤回，都在设备启停的单线程里，不拿 Disp->Lock
  // （调用者持 CtlLock）；整组写回之后的重绑与第二个口的绑定、撤回在 Disp->Lock 里。
  ULONG64             CursorPa;            // 光标缓冲的物理地址；0 = 没有
  PVOID               CursorVa;            // 同一块的 CPU 指针（写合并映射）
  ULONG               CursorLen;           // 缓冲字节数
  RKG_DISP_CURSOR_LAYER CursorLayer[RKG_DISP_PORT_COUNT];   // 两个口的光标图层

  // ---- 光标的形状与位置 ----
  // 两个指针 DDI（DXGKDDI_SETPOINTERSHAPE、DXGKDDI_SETPOINTERPOSITION，PASSIVE，[SDK: d3dkmddi.h]）与整组写回之后的重绑都在 Disp->Lock 里读写下面的字段；
  // 设备启停（绑定、撤回）在单线程里写，那时系统不调指针 DDI。Cursor.Visible 是第一个口"该开窗口"：为它提供画面的源装了形状、
  // 系统最近一次对这个源说可见、位置有一部分在屏内、这个源接的口都有可用的光标图层（RkgDispCalcCursorGate 按固定顺序
  // 回第一条不成立的）；CursorPort[].WinOn 是硬件上 WIN_EN 现在的值（写回会把第一个口的关掉）。
  // 形状与位置按源各记一份（CursorSrc[]）：系统对每个源分别发形状与位置，指针挪去另一台再回来时不一定重发形状。
  // 窗口按口各记一份（CursorPort[]）：一个口的窗口显示为它提供画面的那个源（Tgt[].Feed）的形状，复制模式下一个源接两个口，
  // 两个口各开一个窗口、扫同一个槽。
  RKG_DISP_CURSOR_SRC   CursorSrc[RKG_DISP_SRC_COUNT];
  RKG_DISP_CURSOR_PORT  CursorPort[RKG_DISP_PORT_COUNT];
  ULONG                 CursorDeclSrc;     // 最近一次被拒形状的源号（只在确有源号的被拒时更新，越界的被拒不动它；RKG_DISP_FEED_NONE = 还没有被拒过）
  // 计数（停止设备时打一行）与拒绝原因：同一原因只写第一次，之后只计数。
  ULONG                 CursorShapeCalls;
  ULONG                 CursorShapeTaken;
  ULONG                 CursorPosCalls;
  ULONG                 CursorPosWrites;   // 位置调用里真的写了寄存器的次数（位置与开关都没变时不写）
  ULONG                 CursorRej[RKG_DISP_CSHAPE_REASONS];
  ULONG                 CursorWinRej[RKG_DISP_PORT_COUNT][RKG_DISP_CWIN_REASONS];  // 每个口的窗口该开没开各原因的计数（每个原因第一次写一行取值）
  // 立体源期间形状入口的让出记录：Rejects 计拒绝次数（第一次写原因），Yielded 记这个源因立体回过失败；
  // 离开立体后的第一次形状入口清 Yielded 并写恢复行。
  ULONG                 CursorStereoRejects[RKG_DISP_SRC_COUNT];
  ULONG                 CursorStereoYielded[RKG_DISP_SRC_COUNT];

  // ---- 所属的 GPU 设备（追加在结构体末尾） ----
  // 光标换槽那一笔提交没确认的次数（按口）：第一次写一行原因，之后只计数（dispout_cursor.c 的 RkgDispCursorApply）。
  ULONG                 CursorSlotTimeout[RKG_DISP_PORT_COUNT];
} RKG_DISP_POINTER_ST;

// L4 DDI 前端 · Present：DxgkDdiPresent 的分类与 GPU 拷贝路线计数。
//   收进 15 个原成员；主要写者（产品代码的写点数）：ddi.c(10) dispout_pblt.c(6) escape.c(3) hwq_exec.c(1)。
typedef struct _RKG_DISP_PRESENT_ST {
  // ---- 呈现计数：DxgkDdiPresent 的分类与"不支持"次数。只在显示上下文存在时计，
  //      开关不设（Disp == NULL）时一笔不动，缺省路径不变。这三个量不进 0xE03 的出参，由停设备的
  //      "disp.present" 日志与 Present 日志行读出。
  volatile LONG PresentCalls;                          // 调用总数
  volatile LONG PresentKinds[RKG_DISP_PRESENT_KINDS];  // 按 RKG_DISP_PRESENT_* 分类
  volatile LONG PresentReject;                         // 返回 STATUS_NOT_SUPPORTED 的次数
  // Present 带 DXGK_PRESENTFLAGS.Rotate 时返回 STATUS_NOT_SUPPORTED 的次数。驱动不做逐帧
  // 旋转（旋转由系统合成时完成），只在这个位真的出现时计一笔，停设备的 "disp present counts" 里打出。
  volatile LONG RotateReject;
  // 普通（应用）上下文上的 Blt / ColorFill 被拒的次数。前 RKG_DISP_BLT_APP_LOG_FIRST 次各记一行详情
  // （私有数据、DMA 缓冲与三处映射），之后只计数，停设备的 "disp present counts" 里打出。
  volatile LONG BltAppReject;
  // 呈现 GPU 拷贝路线（普通上下文的 Blt）。走过就计，停设备的 "present blt gpu counts" 里打出。
  volatile LONG PBltFrames;                            // 写好 DMA 的帧数
  volatile LONG PBltOps;                               // 写出的子矩形总数
  volatile LONG PBltBytes;                             // 命令流字节数合计（不含执行范围后的参数块）
  volatile LONG PBltRejects;                           // 整帧拒绝的次数（STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER 不计）
  volatile LONG PBltReasons[RKG_DISP_PBLT_I_COUNT];    // 按格子分的拒绝数（下标 = RKG_DISP_PBLT_I_*）
  // shape 一格底下有十几种原因，按原因码分别记第一次（位 = RKG_DISP_PBLT_E_*，置位 = 这个原因写过详情行）。
  volatile LONG PBltShapeSeen;
  // 提交路径对呈现记录的分类（停设备的 "present blt submit counts" 行）。只计 Present 类包，普通提交不计。
  volatile LONG PBltSubmits;                           // 带新标志的记录交 RkgWddmSubmit 成功入队的次数
  volatile LONG PBltNullPkts;                          // Present 包没有记录、按空包按序完成的次数
  volatile LONG PBltBadPkts;                           // Present 包有 DMA 却没有可认的记录（头不是 RKG_SUB_PRIV 或没有新标志）
  volatile LONG PBltPktRejects;                        // 分类即拒绝的次数（两个标志同时置、版本不符一类）
} RKG_DISP_PRESENT_ST;
