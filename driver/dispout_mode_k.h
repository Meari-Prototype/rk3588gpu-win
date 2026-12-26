// dispout_mode_k.h：模式、热插拔、电源与链路的原型（只由 dispout.h 包含）
// 文档：DSP-TOP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本头在 dispout.h 末尾展开（RKG_DISP 与成员类型之后），各节原样取自 dispout.h 结构体之后的同名节，节内次序不变。
#pragma once

#ifndef RKG_DISPOUT_INSIDE
#error "dispout_mode_k.h 只由 dispout.h 包含"
#endif

// ---- dispout_mode.c ------------------------------------------------------------
// 点亮第二个口之前的上电前提只读核对。读 CRU、PMU1、PMU1CRU、SYS_GRF、VOP_GRF 与 VOP2 主窗，
// 不读 HDMI 控制器与 PHY 的窗口。日志一行 `disp.mode: port 1 preflight:`，每项写值与 ok/miss，结尾 `ready`
// 或缺哪几项。返回 TRUE = 全部满足（调用者据此决定点亮）。RkgDispStart 不管 Hdmi1Port 都调一次；
// 点亮与换模式之前再调一次。PASSIVE。
// 就绪准备：设备启动（RkgDispStart）与第二个口的接上入口（RkgDispPort1Connect）共用这一步。核对之后若
// PortMask 含第二个口、唯一缺项是 hdmi1_free 且 HPD 为高，先复用停设备的第二个口收尾；新驱动的视频端口一层
// 没有第二个口的点亮记录时通用撤回一笔不写，所以随后若 hdmi1_en 仍置位，只读改写清这一位并读回，再复检一次。其它缺项保持只读
// 拒绝、一笔不写。Verdict 非空时写出结论（"ready" 或 "missing <项名…>"），VerdictLen 是它的字节数；Prep 非空时
// 写出这一路跑过收尾与清位没有（门禁判定不成立时两者都为 FALSE）。PASSIVE，调用方不得持 Disp->Lock（收尾入口自己拿）。
// 门禁判定与清位值是 dispout_calc.c 的 RkgDispCalcPort1StartCleanup 与 RkgDispCalcPort1StartClearHdmi1。
// 就绪准备这一路实际做过的写入。接上入口按它写失败日志：门禁判定不成立时一笔不写，收尾过时写出收尾与
// hdmi1_en 清位各自做没做。
typedef struct _RKG_DISP_PORT1_PREP {
  BOOLEAN CleanupRan;                          // 跑过停设备的第二个口收尾
  BOOLEAN ClearRan;                            // 往 DSP_IF_EN 写过 hdmi1_en 的清位值
} RKG_DISP_PORT1_PREP, *PRKG_DISP_PORT1_PREP;
BOOLEAN RkgDispPort1Preflight(_Inout_ PRKG_DISP Disp, _Out_writes_opt_(VerdictLen) PSTR Verdict,
                              _In_ size_t VerdictLen, _Out_opt_ PRKG_DISP_PORT1_PREP Prep);

// 第二个口的接上、换模式与关输出三个入口。都只在 PASSIVE 调；端口只服务 RKG_DISP_PORT1。日志前缀
// disp.mode:。
//   Connect：只读 EDID、记连接态，不点亮（主线 dw-hdmi-qp 的 detect 与 edid_read 只读 DDC [参考: ext-src/
//            linux-hdmi-audio/drivers/gpu/drm/bridge/synopsys/dw-hdmi-qp.c:795-824]；点亮由系统随后的提交做）。
//            口没在出图时先做前提核对与就绪准备（RkgDispPort1Preflight，锁外：开机时第二个口没接、固件留着
//            hdmi1_en 时，接上那一刻把它清掉再复检），缺项没补上时不读、Tgt[1].Connected = 0、返回 FALSE。
//            之后经 RkgDispPort1EdidRead 读 EDID；读失败照样记连接态（描述符回"没有描述符"）。返回 TRUE = 已记连接。
//   SetMode：撤图层 → 撤回 VP1（等待机回执）→ 新模式的 PHY → VP1 → 控制器 → lane → 清 avmute。
//            请求的模式失败时先换回 Back（提交前的模式，NULL = 没有），再失败按 1080p60 重做；都失败关输出、
//            Tgt[1].Connected = 0。先后由 RkgDispCalcPort1NextTry 定。模式校验（锁相环参数、时序）或前提核对不通过时
//            一笔硬件都不写。*Why 给静态原因串。点亮了任一次都在锁内把 Port1Applied 记成实际生效的模式（Applied 同值）。
//            返回 TRUE 只表示请求的模式生效；FALSE 时 *Why 是请求模式失败的原因，*Result（可空）给硬件停在哪个模式：
//            RKG_DISP_MODESET_REFUSED（没写硬件）、_BACK（回到 Back）或 _LOST（1080p60 或已关输出）。TestFail 非 0 时
//            请求的模式在第 5 步（PHY1 lane）按失败处理（测试开关 DispTestCommitFail），换回与 1080p60 那两次不受影响。
//   Off：关图层 → 撤回 VP1 → PHY1 复位 → 恢复 TX_ON，Tgt[1].Connected = 0。可重复调。
BOOLEAN RkgDispPort1Connect(_Inout_ PRKG_DISP Disp, _Out_ PCSTR *Why);
// 读一次第二个口的 EDID 进 Tgt[1]，不改变口的状态。全程持 Disp->Lock（与点亮序列内的读相同）。
//   * 口在出图（VP1 亮着）：控制器的时钟开着，直接读。
//   * 口关着（VP1 待机、PHY1 在复位中）：GRF 复用与 TX_ON → PHY1 按 1080p60 8 位锁相 → 等控制器的链路时钟开
//     （CMU_STATUS 的 LINKQP off 位为 0）→ 读 EDID → PHY1 复位 → TX_ON 恢复。VP1、图层与控制器的配置寄存器一笔不写，
//     线上没有信号；返回时硬件与进入时相同。
//   * 其余（点亮序列做了一半：一次性准备做过或 PHY1 已出复位而 VP1 没亮）、前提核对不过、锁相失败或链路时钟没开时
//     不读，返回失败且 *Why 给静态原因串。
// 接上入口与被忽略的 HPD 脉冲之后的重读调它。PASSIVE，调用方不得持 Disp->Lock 以外的锁。
NTSTATUS RkgDispPort1EdidRead(_Inout_ PRKG_DISP Disp, _Out_ PCSTR *Why);
// 开机时第二个口的后台接上与读 EDID 的三个小入口（dispout_mode.c）。接上与读都由热插拔线程在 StartDevice 返回之后做，
// 系统的子设备查询与描述符查询可能先到：
//   Begin：置 Port1EdidPending（读还没结束）并清 Port1EdidDone。StartDevice 在读到 HPD 已高、前提核对通过之后调一次。
//   End：清 Port1EdidPending 并置 Port1EdidDone；Ok 只记进 Port1EdidOk（描述符查询不判它，缓存空着自然回"没有描述符"）。
//   Wait：Port1EdidPending 为 0 时立即回 TRUE、*WaitedMs = 0；否则等 Port1EdidDone 最多 RKG_DISP_PORT1_EDID_WAIT_MS，
//     回 TRUE = 这一次读已结束。PASSIVE，不持 Disp->Lock。
VOID RkgDispPort1EdidBegin(_Inout_ PRKG_DISP Disp);
VOID RkgDispPort1EdidEnd(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN Ok);
BOOLEAN RkgDispPort1EdidWait(_Inout_ PRKG_DISP Disp, _Out_ PULONG WaitedMs);
// 读一次第一个口的 EDID 进 Tgt[0]，不改变口的状态（不点亮、不换模式、不动连接态）。计划由 dispout_calc.h 的纯函数
// RkgDispCalcPort0EdidReadPlan 定（RKG_DISP_P0EDID_*），判定次序是第二个口 RkgDispPort1EdidRead 的次序在"本层
// 点亮"之后、"口关着"之前多一档"固件点亮着"；*PlanOut（可空）带回所走的计划，失败时 *Why 给静态原因串。全程持
// Disp->Lock（KMUTEX 可重入，调用方持锁调进来也成立）。
//   * DIRECT 有两种情形，都直接读、PHY0 一笔不写：
//     - VP2 由本层点亮着：控制器的时钟开着。
//     - 固件点亮着：本驱动的记录（RkgDispCalcPort0FwRecord）表明 PHY0 仍是固件点亮的样子，且一次只读的 CMU_STATUS
//       表明链路时钟开着（RkgDispCalcPort0FwLit）。这时临时锁相会断开固件的输出，所以不锁相；读失败也不退回锁相。
//       记录成立而链路时钟没开时，写一行取值，按其余几档判。
//   * PHY_LOCK（口关着：VP2 待机、PHY0 在复位中、快照有效）：锁相之前置 Port0PhyTouched（PHY0 从此不是快照的
//     样子，之后的写回按重走时钟（Port0RelockKhz）重走它）→ GRF 复用与 TX_ON（端口 0 的这两步与 GPIO4 归固件与 Windows 的 GPIO
//     驱动，只读核对、一笔不写）→ PHY0 按 1080p60 8 位锁相 → 等控制器的链路时钟开（CMU_STATUS 的 LINKQP off 位
//     为 0；开发板锁相前 0x0000026a 读被拒、锁相后 0x0000024a 可读，开发板实测）→ 读 EDID → PHY0 三个复位置位
//     （回到与进入时相同的关着样子）。VP2、图层与控制器的配置寄存器一笔不写，线上没有信号。与第二个口的差别
//     只有：第 0 步的前提核对换成计划判；一次准备固件已做好，只核对；收尾只动 PHY0，TX_ON 无需恢复。
//   * REFUSE（其余：既不亮也不关——点亮序列做了一半，锁相会打断它；或快照无效——写回按重走时钟重走不了 PHY0）：
//     一笔不写，写一行原因与四个取值，返回失败。
//   * NO_SINK：计划是 DIRECT 或 PHY_LOCK 时，访问 DDC 与 PHY0 之前先读一次第一个口的热插拔电平（SOC_STATUS1
//     bit16），为低时判为本档（纯函数 RkgDispCalcPort0EdidPlanHpd）：接收端没接或没上电，不读、一笔不写，回
//     STATUS_DEVICE_NOT_CONNECTED（与 DDC 入口查到热插拔为低时同一个状态），调用方按没有 EDID 处置。本层为此写
//     一行 I，每次启动只写第一次（Port0EdidNoSinkCount）。调用方汇总行的级别各自定：停机补读与只读一次
//     （RkgDispPort0EdidReadOnce）口空着属预期，记 I；热插拔的接上处置刚判为高、读时又为低，属异常，仍记 W。
//     本档不置 Port0PhyTouched（PHY0 一笔没写）：别的步骤也没写过 PHY0 时，停机写回不重走 PHY0。热插拔为高或读不到时
//     计划不变。
// 锁相失败或链路时钟没开时同样不读、返回失败。FirstPortModeset 为 0 时热插拔的步骤表本就不走到读（PHY0 也不收
// 驱动写），这一层不另拦。热插拔的接上处置与显示器上电之后的补读调它。PASSIVE。
NTSTATUS RkgDispPort0EdidRead(_Inout_ PRKG_DISP Disp, _Out_opt_ uint32_t *PlanOut, _Out_ PCSTR *Why);
// 第一个口稳定态翻转之后的处置，热插拔线程调（Port0Hotplug = 1 时才有）。按
// RkgDispCalcPort0HpdSteps 清 Tgt[0] 的 EDID 缓存与目标 0 的模式表；接上时经 RkgDispPort0EdidRead 重读 EDID
// （口关着按 PHY0 临时锁相读）；最后写 Tgt[0].Connected。拔掉方向不关输出，但进过立体时趁控制器时钟还在
// 清 VSI 使能；接上方向只写 PHY_LOCK 一支的 PHY0 锁相与收尾。PASSIVE，调用方不得持任何锁（读 EDID 的入口自己拿锁）。
// 快照时钟（含 1000/1001 一档）在取快照时一次判完，这里不再补核。
VOID RkgDispPort0Hotplug(_Inout_ PRKG_DISP Disp, _In_ ULONG Connected);
BOOLEAN RkgDispPort1SetMode(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_EDID_MODE *Mode,
                            _In_opt_ const RKG_DISP_EDID_MODE *Back, _In_ uint32_t Stereo, _In_ uint32_t BackStereo,
                            _In_ uint32_t TestFail, _Out_opt_ RKG_DISP_EDID_MODE *Applied, _Out_ PCSTR *Why,
                            _Out_opt_ uint32_t *Result);
VOID RkgDispPort1Off(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN WaitHold);
// 停止设备专用的两段式关第二个口：Mute 按 RkgDispPort1Off 的原次序做完 avmute 写入之前的步骤（关表事件、VSI 收尾）
// 并写入 avmute（不等待），同时把 Port1OffTwoPhase 置 1（RkgDispStop 的关表那一步据此只访问第一个口）。停止路径随后做
// 第一个口的写回（其中 100 ms 的扰码稳定等待盖过这里要等的 50 ms），Finish 先结算余下的等待再走 avmute 之后的全部
// 步骤与终态（关链路 → 光标/桌面解绑 → VP1 → PHY1 → TX_ON），最后补旧路径里排在 RkgDispPort1Off 之后的两步：关第二个
// 口剩余的叠加窗口与两个口的 Gamma 表（汇总行），并把标记清 0。每一口的写入次序与 RkgDispPort1Off 逐笔相同，只有两个
// 口的等待并行。PASSIVE；两个入口各自持 Disp->Lock。Mute 返回 TRUE = 写入了 avmute。
BOOLEAN RkgDispPort1Mute(_Inout_ PRKG_DISP Disp);
VOID RkgDispPort1OffFinish(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN WaitHold);
// 关第二个口的输出而保留 Tgt[1].Connected（在同一把锁里先读后写回）：提交摘掉目标 1 或换回提交前的状态时用。PASSIVE。
VOID RkgDispPort1OffKeepConnected(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN WaitHold);

// 读一个目标缓存的 EDID，计算这条链路的判据输入：有没有 EDID（HasEdid）、这台显示器的链路上限
// （LinkMaxKhz，kHz）、显示器有没有声明 SCDC（ScdcPresent，来自论坛块）。没有有效 EDID 或解析失败时
// HasEdid = 0、LinkMaxKhz 返回 340000、ScdcPresent = 0。实现在 dispout_mode.c，热插拔守护也要同一份输入，
// 因此单独放出来：只读缓存的字节、不访问 DDC，调用方要么持 Disp->Lock，要么已保证缓存稳定。
// 这个函数对端口 0 有副作用——它顺带记一次 EDID 指纹（冻结"取快照时那台显示器"，
// 见 Disp->Port0.Port0SnapEdid），所以端口 0 的调用方必须持 Disp->Lock，不能只靠"缓存稳定"。
// 当前四个端口 0 的调用点都在锁里：热插拔线程的每秒守护（dispout_hpd.c）、换模式的链路判定与换模式
// 六步（dispout_mode.c）、插拔处置记指纹（dispout_mode.c，两处）。
// 端口 1 的调用点不改（端口 1 不记指纹），但本函数整体仍按"调用方持锁或已保证缓存稳定"这一口径用。
VOID RkgDispModeLinkInfo(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ uint32_t *HasEdid,
                         _Out_ uint32_t *LinkMaxKhz, _Out_ uint32_t *ScdcPresent);

// Escape 0xE04 DISP_LINK 的查询入口。只读 Disp->Link[]、Disp->Tgt[]、两个口的生效模式与 VP 的现成状态与
// 缓存读数：填一个 rkgpu_disp_link（272 字节）给诊断工具，每口一组链路状态。PASSIVE。
// 只在 Disp->Lock 里拷一份链路记录与生效模式，放锁后再读 VOP2 的时序与 INT_RAW、按需只读映射一次 CRU 取第二个口的
// 点时钟源 [10:9]，并只持 Disp->Ddc.DdcLock[1] 发一笔 SCDC 读事务，现场读第二个口显示器的
// 0x50～0x55 三条通道字符错误计数（门禁判定 = 纯函数 RkgDispCalcScdcErrReadGate：这一口在出图、真实 HPD 高、这台
// 显示器声明 SCDC；三格不齐就一笔都不发）。这一段绝不拿 Disp->Lock（锁序：持 DDC 锁时不许拿 Disp->Lock），
// 读不到或超时都不回错、不阻塞换模式，三项填 0xFFFFFFFF 并由缓存的那次读数与它的年龄说明。
// 不改变链路状态：除 SCDC 入口自身的 I2CM 初始化与收尾（与守护、读 EDID 同一口径）之外不写寄存器，VP INT_RAW
// （锁存的事件位）只读不清；除那一笔之外不发起 DDC 事务，SCDC 0x20/0x21/0x40 三项仍是守护上一拍缓存的读数。
// 没有显示上下文（Disp == NULL）时只写块头（GpuDisplay/PortMask 与两口全 0），两口字段留初值。
// Regs = FALSE（调用方判硬件不能读：适配器不在 D0 或 VOP2 没映射）时只填软件记录：VOP2 时序、INT_RAW 与点时钟源留 0，
// 不发 SCDC 读事务，错误计数与新鲜度报 0xFFFFFFFF。
// 依据见 docs/display/hdmi/hdmi20-tmds/reference.md 的链路状态查询一节。
VOID RkgDispLinkQuery(_Inout_ PRKG_DISP Disp, _Out_ rkgpu_disp_link *Out, _In_ BOOLEAN Regs);

// 第 2 版的查询体：先按 RkgDispLinkQuery 填第 1 版整块，块头的 Size/Version 写 392 与 2，再给三个目标各填一段
// 40 字节的显示诊断段（rkgpu_disp_diag_tgt，见共享头 §16b）。诊断段由 RkgDispDiagCollect 的快照与纯映射函数得出：
// 非侵入的四个字段始终取；侵入的五个字段只在 Regs 为 TRUE 时取（Regs 为 FALSE 时这些项与子状态留 0）。这一路不发
// AUX（快照的 NoAux = TRUE），目标 2 的显示器电源按 DP 视频流是否打开推算。没有显示上下文时除块头外全为 0、三个
// 诊断段也全 0。依据见 docs/kmd/diagnostics/display-diag/design.md 与 diag-escapes/reference.md 的 0xE04 一节。
VOID RkgDispLinkQuery2(_Inout_ PRKG_DISP Disp, _Out_ rkgpu_disp_link2 *Out, _In_ BOOLEAN Regs);

// 第一个口的只读快照与按快照写回。快照项表与取值函数是纯函数（dispout_calc.c 的 RkgDispCalcSnap*），
// 本文件只管读/写寄存器；读到的值存在 Disp->Post.Port0Snap，项表只描述"读哪些寄存器、按什么顺序、读改写的掩码"。
//   Snapshot：RkgDispStart 在读回 VP2 时序之后调一次，不管 FirstPortModeset 都调。只读 VOP2 主窗、PHY0 与
//             HDMI0 的窗口；HDMI0 先读 CMU_STATUS，三路时钟有 off 位时整块跳过（不访问 0xB0 以上的偏移）。
//             读到的值按项表存进 Disp->Post.Port0Snap，并打一行 `disp.mode: port 0 snapshot:`（每项的值按项表
//             顺序写在同一行），再打一行四个计数。首页（快照有效）只在 VOP2 已映射时置。PASSIVE，不持锁
//             （Start 里 CtlLock 已持）。
//   Restore：先处理 PHY0，再按项表的倒序写回其余四块（ESMART2 → HDMI0 → VP2 → 接口位），VOP2 的影子寄存器都写完之后
//             发一笔 CFG_DONE 并等本口的提交位自清（端口在跑时才会自清，超时只记日志）。这一笔之前先把端口 0 的
//             扫描地址写成 FwScanPa，交还的地址与写回的窗口同一笔提交；之后 Port0Win 记成快照的窗口。
//             PHY0 那 12 项不逐项写：自快照以来换模式写过 PHY0 时（Port0PhyTouched），最先按重走时钟（Port0RelockKhz）重走一遍 PHY0 的初始化
//             （锁相环 → lane）；没写过就跳过 PHY0。值打一行，计数另打一行。
//             跳过的项按原因各写一行（块号、槽号、偏移、掩码、取值），同一原因只写第一次。
//             PASSIVE；不自己拿锁，调用者负责与 Commit 和热插拔线程互斥：本入口只给 Stop 用（先停两条线程，见
//             dispout_core.c 的 RkgDispStop）；换模式失败与 10 秒重写回持 Disp->Lock 直接调本体。没有有效快照时
//             不写任何寄存器、返回 TRUE。进门先调 RkgDispPort0RetryStop（调用方不得持 Disp->Lock）；没等到重写回线程
//             退出时一笔不写、返回 FALSE。返回 TRUE = 该写的都写了；FALSE = 某个窗口映射不到（其余块照写）、PHY0
//             没重走成或重写回线程还在。
VOID RkgDispSnapshotPort0(_Inout_ PRKG_DISP Disp);
BOOLEAN RkgDispRestorePort0(_Inout_ PRKG_DISP Disp, _In_ PCSTR Where);
// 第一个口的换模式（FirstPortModeset = 1 时才走，Commit 路径用）。Mode 是目标 0 模式表里的一条（EDID 的完整时序），
// Geom 是本次提交的主表面几何（图层跟着新模式），Stereo 是这条模式这次显式对应的立体源状态；BackStereo 是
// 提交前生效输出的立体源状态，失败写回保持提交前模式时只用它（换回时提交方给提交前的值，函数内不实时读新记账）。
// 内部先经 RkgDispPort0TryModeLocked 按六步尝试点亮：PHY0 锁相环 →
// VP2 时序（含一笔 CFG_DONE）→ hdmi0 控制器 → PHY0 lane → 清 avmute → 按新几何记下桌面窗口待写描述。
// 一次性准备（GRF 复用、HPD 通路、GRANT_SEL、TX_ON）由固件做好，拿锁后、第 1 步之前只读核对一次，不通过就返回 FALSE、
// 一笔不写、不写回、不排重写回。Commit 路径不做 1080p60 重做：第 1 步起任一步失败按快照写回，再排一次 10 秒后的重写回
// （RkgDispPort0RetryArm），返回 FALSE 并给出静态原因串。
// 校验（锁相环参数、VP2 时序）不通过时一笔硬件都不写。校验通过后、拿锁之前先 RkgDispPort0RetryStop 收掉上一次失败排上的
// 重写回线程，等不到就返回 FALSE、一笔不写。PASSIVE，调用方不得持 Disp->Lock，拿锁后持到做完。失败时先放锁、在锁外等重写回
// 线程退出，再拿 Disp->Lock 写回（与热插拔线程改同一批共享寄存器，读改写要在锁里），放锁后排重写回。
// 第 6 步关掉桌面窗口、把新几何记成待写描述，窗口由后到的翻页按新主表面写；失败写回之后在锁外调 RkgDispPort0ScanToFw
// 核对端口 0 在扫固件帧缓冲（写回那一笔已带上 FwScanPa，通常只读不写）。
// TestFail 非 0 时这一次在第 4 步（PHY0 lane）按失败处理，走与 lane 真失败同一条写回路径（测试开关 DispTestCommitFail）。
// *Result（可空）给硬件停在哪个模式：RKG_DISP_MODESET_OK（六步都做了）、_REFUSED（没写硬件）或 _LOST（第 1 步起失败，
// 已按快照写回固件模式）。换回提交前的模式不在本入口里做，由 Commit 再调一次本入口（dispout_vidpn.c 的
// RkgDispCommitPort0Back）。
BOOLEAN RkgDispPort0SetMode(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_EDID_MODE *Mode,
                            _In_ const RKG_DISP_WIN_GEOM *Geom, _In_ uint32_t Stereo, _In_ uint32_t BackStereo,
                            _In_ uint32_t TestFail, _Out_ PCSTR *Why, _Out_opt_ uint32_t *Result);
// 时序不变而窗口几何变了时只把新几何记成待写描述（RkgDispPort0DeskWant），不写寄存器：窗口由后到的翻页按新主表面
// 与地址写进同一笔 CFG_DONE。不改时序、不访问 PHY0、不发 AVI。几何写不进窗口寄存器时返回 FALSE。PASSIVE，进入后持 Disp->Lock。
BOOLEAN RkgDispPort0LayerOnly(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_WIN_GEOM *Geom, _Out_ PCSTR *Why);
// 第一个口不换模式的三种提交结果（沿用固件时序、layer only、no register written）之后补开音频包：按点亮序列
// 真正写成的输出时钟（帧封装时是加倍后的时钟）与线路编码、位深算字符率，交给 dispout_audio.c 的
// RkgDispAudioPort0Ensure 判要不要写（Point 取 dispout_audio.h 的
// RKG_DISP_AUDIO_AT_*）。音频包已按这个字符率开着时不写。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispModePort0AudioEnsure(_Inout_ PRKG_DISP Disp, _In_ uint32_t Point);
// 提交按这个模式与显式立体状态要出的线路编码、位深、帧封装输出时钟与 VSI 状态是否与本口实际在出的相同；
// 不同时提交按换模式处理。Stereo 不能实时读提交后的新记账：换回提交前的模式时由提交方给提交前的值。
// 四个出参给日志用，可为 NULL。
// 调用方持 Disp->Lock（dispout_mode.c）。
BOOLEAN RkgDispModeWireSame(_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_EDID_MODE *Mode,
                            _In_ uint32_t Stereo, _Out_opt_ uint32_t *WantEnc, _Out_opt_ uint32_t *WantBits,
                            _Out_opt_ uint32_t *NowEnc, _Out_opt_ uint32_t *NowBits);
// 提交沿用固件时序、不经点亮时补写本口的位深结论行（"port N wire depth"，与点亮时同一格式），取值与 RkgDispModeWireSame
// 同一份。何时写由 RkgDispCalcPort0WireNote 定。调用方持 Disp->Lock（dispout_mode.c）。
VOID RkgDispModeWireNote(_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_EDID_MODE *Mode, _In_ uint32_t Stereo);
// 时序提交（dispout_vidpn.c）把某目标的输出色彩空间在 0 与 12 之间切换之后调一次：按新记录重写 AVI（带色度）并开或停
// DRM 信息帧。返回 RKG_DISP_HDR_SWITCH_*（dispout_regs.h）：0 = 失败，1 = 已切换，2 = 端口没点亮、留给下一次点亮，
// 3 = 显示器关着、留给唤醒（后两种记录已生效，硬件没动）。*AviResult 与 *DrmResult 是给调用方写日志的静态串，可传空。
// 调用方持 Disp->Lock、PASSIVE。
uint32_t RkgDispModeHdrSwitch(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_opt_ PCSTR *AviResult,
                              _Out_opt_ PCSTR *DrmResult);
// 排一次"10 秒内没有垂直同步就再写回一次"。只排一次，已经排过就只写一行日志。
// 线程在 10 秒后看 Disp->Irq.VsyncCount 有没有涨：涨了就只记日志，没涨就在 Disp->Lock 里再写回一次快照。PASSIVE。
VOID RkgDispPort0RetryArm(_Inout_ PRKG_DISP Disp);
// 取消 10 秒重写回并等线程退出（最多 5 秒）。调用方不得持 Disp->Lock。返回 TRUE = 没有线程或已退出；
// FALSE = 没等到：写过一行 E，线程引用留在 Port0RetryThread，调用方不能写回，RkgDispDestroy 据此不放上下文。PASSIVE。
// 显示器电源关停与上电第一个口之前，调用方都在锁外先调本入口收掉重写回线程：线程到点没看到垂直同步会在锁里按快照写回，
// 既会把关着的第一个口重新点亮，也会覆盖上电后的生效模式；所有调用点均在 Disp->Lock 外，无持锁例外。
BOOLEAN RkgDispPort0RetryStop(_Inout_ PRKG_DISP Disp, _In_ PCSTR Where);
// 第二个口点亮之后把桌面窗口绑到为目标 1 提供画面 的那个源的扫描地址，几何取提交时记下的描述（Port1Win 一节）。
// 已绑、没点亮、描述不属于本源当前的提交、没有同号提交的地址时是空操作；Source 必须是 Tgt[1].Feed。PASSIVE，
// 进入后持 Disp->Lock。翻页（PASSIVE 时）与可见性入口也调它。
VOID RkgDispPort1Bind(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ PCSTR Where);
// 第一个口桌面窗口的待写描述（字段见 RKG_DISP 的 Port0Want 一节）。Geom 非空：描述记成这份几何，所属提交号取
// 为目标 0 提供画面 的源当前的提交号，等后到的翻页写。Geom 为空：窗口已由调用方按 Win（打包的源宽高与行距，0 = 不知道）
// 写定（按快照写回、显示器关着只记模式），描述按 Win 1:1、不限提交号、不等翻页。不写寄存器。PASSIVE，调用方持
// Disp->Lock；停止设备的写回不持锁，那时提交与翻页都已停。
VOID RkgDispPort0DeskWant(_Inout_ PRKG_DISP Disp, _In_opt_ const RKG_DISP_WIN_GEOM *Geom, _In_ ULONG64 Win,
                          _In_ PCSTR Where);

// ---- dispout_hpd.c -------------------------------------------------------------------------------------
// 热插拔轮询线程（搬自 archive/display/hpd.c）。PortMask 含端口 1 时线程总是起，与当前有没有点亮无关：开机后才接上的
// 第二台由线程在稳定态 0→1 时调接上入口读 EDID、报接上，点亮由系统随后的提交做。轮询周期是 KeWaitForSingleObject 的
// 相对超时，线程栈上没有 KTIMER——退出时不会有驱动设下的定时器还指着已回收的栈（旧路径 0xA 的原因）。
// 稳定态变化时：接上先调 RkgDispPort1Connect（只读 EDID），拔掉先调 RkgDispPort1Off，然后对 child 1 报连接态。
// 线程写连接态与访问硬件的动作都在 Disp->Lock 里（接上/关输出两个入口自己持锁）。
// Start 在 RkgDispStart 的第二个口接线之后调；Stop 在 RkgDispDestroy 的最前面调（先停线程再交还、解映射、放上下文），
// RkgDispStop 的第 1 步也调一次（POST 交还那条路先走 RkgDispStop）。
// 两者都可重复调：GpuDisplay = 0 或 PortMask 不含端口 1 时 Start 是空操作（不映射、不建线程、不打日志）。PASSIVE。
// Start 先读 Port0Hotplug，按 RkgDispCalcHpdPorts 定采哪几个口，两个口任一要采就起线程；端口 0 的
// 连接态初值（Tgt[0].Connected）在建线程之前按开机电平写好，系统第一次查子设备 0 时就是它。
VOID RkgDispHpdStart(_Inout_ PGPU_DEVICE Dev);
VOID RkgDispHpdStop(_Inout_ PGPU_DEVICE Dev);
// 0xE03 查询时调，给出 ConnectedMask 与 ConnectedSeq。端口 0 在这里只读一次 HPD 电平（SYS_GRF +0x384
// bit16），端口 1 取 Tgt[1].Connected，目标 2（DP）取 Tgt[2].Connected；重读 HpdForceMask 后套掩码，掩码变了
// 序号加 1。不拿锁。PASSIVE。
// 线程在采端口 0 时，端口 0 那一位改取去抖后的 Tgt[0].Connected（与系统看到的一致）。
// HwReadable 为 FALSE（适配器不在 D0，或这次 Escape 不经适配器同步）时不读 SYS_GRF：线程在采端口 0 时仍按记录算，
// 否则回上一次的掩码与序号、不改状态。
VOID RkgDispHpdQueryConn(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN HwReadable, _Out_ PULONG Mask, _Out_ PULONG Seq);
// 子设备 0（目标 0）报给系统的连接态（判据 RkgDispCalcPort0Connected）：上电两次失败断开期间返回 FALSE，其余按
// RkgDispCalcPort0Reported 判定。原子一致读取，不拿锁；任意 IRQL。实现在 dispout_hpd.c。
BOOLEAN RkgDispPort0Connected(_In_ PRKG_DISP Disp);
// Parameters\HdmiTestMask 的当前值（位的含义见 dispout_hpd.h 的测试开关一节）。轮询线程每 1 s 重读
// 一次并刷新这份缓存；线程起来之前只有开机的上电前提核对读一次注册表，之后它只取缓存，所以采样、开机播种与
// 前提核对三处用的是同一个量（掩码后的电平都经 RkgDispCalcHpdMasked）。PASSIVE。
ULONG RkgDispHpdTestMask(_Inout_ PRKG_DISP Disp);
// Parameters\EdidTestPort1：第二个口读到 EDID 之后（不论成败）用注册表里那份顶掉 Tgt[1] 的缓存，
// 记一行写清字节数与厂商。值没写时缓存与日志都与没有这个开关时相同；类型不是 REG_BINARY、长度不是
// [128, 512] 的整块数或整份校验不过时按没设处理，并写一行原因（同一原因只写第一次，之后计数）。
// 只动 Tgt[1]：第一个口的缓存与它的模式表都不经过这里。返回 TRUE = 已替换。
// PASSIVE，本入口自己在 Disp->Lock 里写缓存：调用方（读 EDID 的收尾）不得持任何锁。
BOOLEAN RkgDispHpdApplyEdidTest(_Inout_ PRKG_DISP Disp);

// ---- dispout_dptgt.c（DPA-OUT-TGT-HPD） --------------------------------------------------------------------------
// 目标 2 的链路守护记录，归热插拔线程所有（线程栈上），不进显示上下文。Last100ns 是上一次守护的时刻（GpuNow100ns；
// 建线程时取一次初值，所以训练刚通过时也会立即读一次状态）；LastIrqHpdSeq 是上一次守护看到的 IRQ_HPD 序号，序号
// 一变化就立即再读（纯函数 RkgDispCalcDpWatchDue）。
typedef struct _RKG_DISP_DP_WATCH {
  uint64_t          Last100ns;
  ULONG             LastIrqHpdSeq;
  uint32_t          NoSink;     // 1 = 最近一次接上确认转接头后面没有显示器；物理世代或 IRQ_HPD 变化前不重连
  RKG_DISP_DP_RETRY Retry;      // 快照仍接着而驱动连接态为 0 时的重连预算（纯状态机见 dispout_hpd.h）
} RKG_DISP_DP_WATCH;

// 目标 2（DP）的热插拔处置：热插拔线程每拍在 PortMask 含 bit2 时调一次。取一次连接器的状态快照，与 Prev 比较
// （纯函数 RkgDispCalcDpEvent，入参是 RKG_DISP_DP_SNAP）后处置：接上（上电、读 DPCD 与 EDID、建模式表、报告
// 连接）、断开（关输出、清缓存、报告断开）、重连（先断开再接上）与 IRQ_HPD（记下序号）。Prev 归线程所有，
// 初值全 0；返回时已更新为这一拍的快照，所以同一个变化只处置一次。同一拍按 Watch 判要不要调 RkgDpWatch：训练通过
// 后每 1 s 一次、IRQ_HPD 立即，SinkGone 为真或重训失败时按断开处置。
// 快照每拍抄进 Disp->DpTgt.DpStats，接上与断开计进它的两个计数。
// AUX 与读 EDID 不持 Disp->Lock，只在写 Tgt[2] 与模式数时短暂持锁；接上失败时写一行原因，先 RkgDpOutputOff
// 再 RkgDpPowerOff，不报告连接，由 Watch->Retry 的预算按退避重走完整接上。PASSIVE，调用方（线程）不得持任何锁。
VOID RkgDispDpTick(_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_DP_SNAP *Prev,
                   _Inout_ RKG_DISP_DP_WATCH *Watch);
// DPA-OUT-TGT-SET：目标 2（DP）换模式的第 2 步。按 dclk（RkgDispCalcDpDclk 给的那个，4:2:0 是像素时钟的一半）设
// V0PLL 与 dclk_vop0（十笔 CRU 高 16 位写使能），七个寄存器与锁定位的读回已是目标值时一笔不写。成功回
// STATUS_SUCCESS；CRU 没映射返回 STATUS_DEVICE_NOT_READY；
// 这个 dclk 没有可用频点或参数越界（不写一笔）返回 STATUS_INVALID_PARAMETER；锁定超时或读回不符返回 STATUS_UNSUCCESSFUL。
// 不睡眠、不入队。调用方不持 Disp->Lock、在 PASSIVE 调用（设频在锁外做，锁只用于记录状态）。
NTSTATUS RkgDispDpSetClock(_Inout_ PRKG_DISP Disp, _In_ uint32_t DclkHz);
// DPA-OUT-TGT-SET：目标 2（DP）换模式的第 1～6 步：视频流已开时关输出、VP0 待机 → 像素时钟 → VP0 时序与接口位 →
// CLUSTER0 的窗口（ScanPa 为 0 时不绑）→ 提交并等 VP0 的 CFG_DONE 自清 → 链路训练后打开视频流。
// 失败按第 7 步收尾：VP0 待机、清 DSP_IF_EN 的 DP0 位、Tgt[2].Connected 清 0 并报告断开；日志写出失败的步号与读数。
// 返回 STATUS_SUCCESS = 已点亮。PASSIVE，调用方不持 Disp->Lock（AUX 与训练在锁外做）。
NTSTATUS RkgDispDpSetMode(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_EDID_MODE *Mode, _In_ ULONG64 ScanPa);
// DPA-OUT-TGT-SET：目标 2 的子设备电源请求，由 dispout_child.c 的 RkgDispChildPower 在 UID 2 的 D0/D3 时调。
// 关（On = 0）：VP0 待机、清 DP0 的使能位、关视频流与链路（控制器保持上电），清 DpAppliedValid，连接态保留。
// 开（On = 1）：目标 2 仍连接且记着上一次的模式时按这份模式整次重做点亮：VP0 时序、DSP_IF_EN 的 DP0 位、
// CLUSTER0 的窗口、链路训练与视频流。扫描地址只取仍被系统记着扫描、能命中目标 2 表面描述且光圈页仍有效的地址；
// 取不到时点亮相同时序与背景，CLUSTER0 保持关，等下一笔翻页。PASSIVE，调用方不持 Disp->Lock。
VOID RkgDispDpPowerRequest(_Inout_ PGPU_DEVICE Dev, _In_ ULONG On, _In_ PCSTR Who);
// 锁内版本：调用方已持 DpOpLock。整卡复位在第 8 步用它把目标 2 的重放排在同一轮慢操作排空里。
VOID RkgDispDpPowerRequestLocked(_Inout_ PGPU_DEVICE Dev, _In_ ULONG On, _In_ PCSTR Who);
// 目标 2 关输出并下电：VP0 待机、清 DSP_IF_EN 的 DP0 位、关视频流与链路、控制器下电、清 DpAppliedValid。停止设备与
// 适配器离开 D0 时用。目标 2 没有任何输出或电源状态（视频流没开、没有生效模式、控制器与组合 PHY 都关着）时一笔不写，
// 返回 FALSE；写过时返回 TRUE。connect/detect 后从未点亮的 Powered/PhyOn 半开状态也按写过处理，保证关停幂等收口。
// 不给显示器写 DPCD D3（停止设备与断电途中不发 AUX）。PASSIVE，调用方不持 Disp->Lock。停止设备时热插拔线程已经退出；
// 适配器离开 D0 时线程仍在跑，各步可重复调，输出保持关闭。
BOOLEAN RkgDispDpOutputStop(_Inout_ PRKG_DISP Disp, _In_ PCSTR Why);
// 目标 2 不在拓扑时的输出去除：先关翻页门并排干，再按关窗 → VP0 待机 → 清 DP0 接口位 → 关 DP 输出的次序收尾；
// 连接态保留，控制器与 PHY 电源口径与摘除拓扑的现行行为相同。自带目标 2 操作锁，调用方不得持它。
VOID RkgDispDpTopologyRemove(_Inout_ PRKG_DISP Disp, _In_ PCSTR Why);
// 目标 2 翻页门（实现在 dispout_flip.c）：enter/leave 只包 DIRQL 或中断同步回调里的短寄存器写段；关门并排干只在
// PASSIVE 的目标 2 操作锁内调，点亮成功且 DpAppliedValid 已发布后开门。可见性写 CLUSTER0 也走同一扇门。
BOOLEAN RkgDispDpFlipGateEnter(_Inout_ PRKG_DISP Disp);
VOID RkgDispDpFlipGateLeave(_Inout_ PRKG_DISP Disp);
VOID RkgDispDpFlipGateCloseAndDrain(_Inout_ PRKG_DISP Disp);
VOID RkgDispDpFlipGateOpen(_Inout_ PRKG_DISP Disp);

// ---- dispout_ddc.c ----------------------------------------------------------------------
// 读一个口的 EDID（经本口 hdmi 控制器的 I2CM，最多 4 块 = 512 B）进 Tgt[Port] 缓存。端口越界、GpuDisplay = 0、
// 端口表没有 HDMI 基址时拒绝并写原因。端口 0 也读：只在 FirstPortModeset != 0 时走，且访问 hdmi0 之前
// 先过 CMU_STATUS 守卫、只访问第二个口已经访问过的偏移（RkgDispCalcHdmi0Access）。
// 读取过程不持 Disp->Lock，只在写缓存时短暂持锁。PASSIVE。
NTSTATUS RkgDispDdcReadEdid(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 下面三件（RkgDispDdcI2cmInvalidate、RkgDispDdcLinkHold、RkgDispDdcLinkRelease）是本头的内联，不在 dispout_ddc.c。
// 放在头里的理由：PHY（dispout_hdptx.c）、控制器（dispout_hdmiqp.c）、DDC/CI（dispout_ddcci.c）与 DDC 事务共用本口
// 这把锁和"已初始化"标记；定义放在 dispout_ddc.c 会把 PHY 与 DDC/CI 拉进调用大环。三件只动 Disp 的 DdcLock、
// DdcI2cmReady 两个成员，只调 rk3588gpu.h 的锁内联与 dispout_calc.c 的纯函数（RkgDispCalcDdcReadyNext，叶子）；
// 不要在这里调别的 .c 里的函数。
//
// 本口 I2CM 要重新初始化：只把 Disp->Ddc.DdcI2cmReady[Port] 清 0，不访问任何寄存器：下一次 DDC 事务拿到本口 DdcLock、
// 过了时钟守卫之后才做初始化。调用方持本口 DdcLock（DDC/CI 切回 HDMI 功能之后；其余经 RkgDispDdcLinkHold）：标记的
// 读、置 1 与清 0 都在这把锁里，清除不会落在事务"读到 0"与"初始化后置 1"之间而丢失。不访问寄存器，所以本口时钟
// 关着、PHY 在复位中时调用也安全。
FORCEINLINE VOID
RkgDispDdcI2cmInvalidate (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  InterlockedExchange(&Disp->Ddc.DdcI2cmReady[Port],
                      (LONG)RkgDispCalcDdcReadyNext((uint32_t)Disp->Ddc.DdcI2cmReady[Port], RKG_DISP_DDC_READY_EV_INVALIDATE));
}

// PHY 写锁相环、lane 或关断，控制器配置：这几段会关掉本口链路时钟或改控制器状态，事务途中发生时访问 0xB0 以上的
// 偏移会 SError（开发板实测）。调用方在动寄存器之前调 RkgDispDdcLinkHold：拿本口 DdcLock（进行中的事务先做完，
// 新事务在这把锁里查时钟守卫），并把本口"已初始化"标记清 0；写完调 RkgDispDdcLinkRelease。调用方可以持 Disp->Lock
// （锁序先 Disp->Lock 后 DdcLock）。PASSIVE。
FORCEINLINE VOID
RkgDispDdcLinkHold (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RkgLockAcquire(&Disp->Ddc.DdcLock[Port]);
  RkgDispDdcI2cmInvalidate(Disp, Port);
}

FORCEINLINE VOID
RkgDispDdcLinkRelease (_Inout_ PRKG_DISP Disp, _In_ ULONG Port)
{
  if (Disp == NULL || Port >= RKG_DISP_PORT_COUNT) {
    return;
  }
  RkgLockRelease(&Disp->Ddc.DdcLock[Port]);
}

// 读 EDID 时每一块最多读几次（校验和或块头不对就重读）。失败行按它写次数。
#define RKG_DISP_DDC_BLOCK_TRIES      4u
// 第一个口的 EDID 每次接上只读一次（Port0EdidTried，缓存空着才读），描述符查询与目标 0 的模式表重建共用。实现在
// dispout_child.c。PASSIVE，调用方不持 Disp->Lock。
NTSTATUS RkgDispPort0EdidReadOnce(_Inout_ PRKG_DISP Disp, _In_ PCSTR Where);
// 读写显示器上 I2C 从机 0x54 的 SCDC。Reg 是 SCDC 的寄存器号（0x01 显示器版本、0x02 源端版本、
// 0x20 TMDS 配置、0x21 扰码状态、0x40 状态标志、0x50～0x55 三条通道的字符错误计数），Count 1～8 逐字节读。
// 每次调用的前置检查同 RkgDispDdcReadEdid（端口号、FirstPortModeset、GpuDisplay、端口表的 HDMI 基址），
// 两个口都先过 CMU_STATUS 守卫，HPD 低直接返回 STATUS_DEVICE_NOT_CONNECTED；传输全程持本口的 DdcLock，
// I2CM 的初始化与收尾同读 EDID。失败写端口、SCDC 寄存器号、值与原因，同一原因每口只写第一次，之后只计数；
// 成功不写日志。PASSIVE，调用方不得持 DdcLock。
// 锁序：持 Disp->Lock 时可以拿 DdcLock；持 DdcLock 时不许拿 Disp->Lock。读 EDID 在写缓存之前已经放掉 DdcLock。
// 本口三路时钟没全开时两个入口都返回 STATUS_DEVICE_POWERED_OFF（一个 0xB0 以上的偏移都不访问）。
// I2CM 每次软复位之后先读一笔显示器的 0x01 丢掉、等 1 ms 再清完成位：软复位之后的第一笔在数据进 RDDATA 之前
// 就报完成位，不丢弃时单字节的 SCDC 读拿到上一次 DDC 读剩下的字节。
NTSTATUS RkgDispDdcScdcRead(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Reg, _In_ ULONG Count,
                            _Out_writes_bytes_(Count) PUCHAR Buf);
NTSTATUS RkgDispDdcScdcWrite(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Reg, _In_ ULONG Val);
// 同上面两个入口，访问序列、检查与返回值都一样；Info 为空时完全相同，非空时失败由调用方定级并写行（每秒守护用）：
// 入口不写 E 行、不置 DdcScdcFailSeen 的位，失败细节写进 *Info，HdmiTestMask 的 bit10 打开时入口另写一行 D。
// 每原因的次数照加，只有两种不加：本口时钟关着、进传输之前 HPD 低。守护与恢复、关输出、显示器撤销 HPD 的短脉冲赛跑，
// 撞上这两种时这一拍跳过即可，不算失败。
NTSTATUS RkgDispDdcScdcReadEx(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Reg, _In_ ULONG Count,
                              _Out_writes_bytes_(Count) PUCHAR Buf, _Out_opt_ RKG_DISP_DDC_FAILINFO *Info);
NTSTATUS RkgDispDdcScdcWriteEx(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Reg, _In_ ULONG Val,
                               _Out_opt_ RKG_DISP_DDC_FAILINFO *Info);

// 一趟探测的结果。只记原始读数与计数：Bksv 只出 1 的个数（KsvOnes），五个原值字节不出本结构、不保存。
typedef struct _RKG_DISP_HDCP_PROBE {
  ULONG Result;          // RKG_DISP_HDCP_*（名字见 dispout_calc.c 的 RkgDispCalcHdcpResultName）
  ULONG ReadMask;        // RKG_DISP_HDCP_READ_*：这一趟实际读到的字节
  ULONG KsvOnes;         // Bksv 40 位里 1 的个数；Bksv 没读全时 0
  ULONG Bcaps;           // 0x40 的原值；没读到时 0
  ULONG Hdcp2Version;    // 0x50 的原值；没读到时 0
  ULONG Nacks;           // 这一趟的 NACK 次数
  ULONG Timeouts;        // 这一趟的超时次数
  ULONG ElapsedMs;       // 这一趟用时（毫秒）
} RKG_DISP_HDCP_PROBE, *PRKG_DISP_HDCP_PROBE;

NTSTATUS RkgDispDdcHdcpRead(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ PRKG_DISP_HDCP_PROBE Out);

// 诊断 Escape 0xE05 DISP_HDCP 的查询体（实现在 dispout_ddc.c）。端口号不是本驱动的显示口（0 或 1）时回
// STATUS_INVALID_PARAMETER 并写一行原因（对象、字段与取值；只写 E 行、不写结果 I 行——没有探测可言，见
// hdcp-sink-probe/reference.md 的例外一节）；其余调 RkgDispDdcHdcpRead 读一趟，再经 dispout_calc.c 的纯函数解码，
// 填 rkgpu_disp_hdcp（rk3588gpu_wddm.h §16c；Bksv 原值不进、不存）。没有显示上下文时不经这里：escape.c 先判
// Disp == NULL，把结果记 not-ready。PASSIVE，调用方不得持 DdcLock。
NTSTATUS RkgDispHdcpQuery(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ rkgpu_disp_hdcp *Out);

// hdmi 控制器时钟守卫的取值部分（实现在 dispout_hdmiqp.c，两个口共用一份判据）。
// 读一个已映射的控制器窗口的 CMU_STATUS，三路时钟（IPI / VIDQP / LINKQP）全开返回 TRUE 并把值写进 *Cmu、
// 关着的位写进 *ClkOff；有任一路关着返回 FALSE（调用方据此一个 0xB0 以上的偏移都不访问，否则读改写会蓝屏）。
// 只读一个寄存器，不打日志、不映射窗口：日志由调用方按自己的前缀写。PASSIVE。
BOOLEAN RkgDispHdmiQpCmuClocksOn(_In_ volatile ULONG *Hdmi, _Out_ ULONG *Cmu, _Out_ ULONG *ClkOff);
// 只读一次本口的 CMU_STATUS（自己映射、读完即解，不访问其它偏移、不写日志）。前提：本口的 PHY 已出复位并锁相。
// 映射失败或端口没有控制器基址返回 FALSE。PASSIVE。
BOOLEAN RkgDispHdmiQpCmuPeek(_In_ ULONG Port, _Out_ ULONG *Cmu);

// 0x811 的 HDMI 只读窗口：按 14 个字的许可表（RkgDispCalcHdmiDiagWindow）读本口的控制器。
//   次序：显示上下文在、端口点亮（与 HDR 开关同一个门禁判定：Port0AppliedValid / RkgDispVpLit 加 PortPowerOff）
//   → 本笔映射本口的控制器窗（RkgDispPortHw[Port].HdmiPa，RKG_DISP_HDMIQP_HDMI_LEN，PAGE_READONLY |
//   PAGE_NOCACHE，同 RkgDispHdmiQpCmuPeek）→ 映射内先读 CMU_STATUS 过时钟守卫（不过就解映射、不读许可表）
//   → 许可表检查 → 读 Count 个字，所有返回路径先解映射。适配器在 D0 与 DiagPhysAccess 由调用方（Escape 分发层
//   与 0x811 的窗口判定）先判，这里不看。
//   返回 TRUE = 读过；FALSE = 被拒，Result 写出原因（RKG_DISP_HDMIQP_PKT_*，Cmu 与 ClkOff 在 CmuValid 为 1 时有效）。
//   不拿锁、不写控制器；PASSIVE（MmMapIoSpaceEx）。
typedef struct _RKG_DISP_HDMI_PKT_RESULT {
  ULONG Reason;          // RKG_DISP_HDMIQP_PKT_*
  ULONG Cmu;             // CMU_STATUS 原值；CmuValid 为 1 时有效
  ULONG ClkOff;          // CMU_STATUS 的时钟关闭位；CmuValid 为 1 时有效
  ULONG CmuValid;        // 1 = 这一次读过 CMU_STATUS
} RKG_DISP_HDMI_PKT_RESULT, *PRKG_DISP_HDMI_PKT_RESULT;

BOOLEAN RkgDispHdmiQpPktRead(_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Off, _In_ ULONG Count,
                             _Out_writes_(Count) PULONG Out, _Out_ PRKG_DISP_HDMI_PKT_RESULT Result);
const char *RkgDispHdmiQpPktReasonName(_In_ ULONG Reason);

// ---- DescribeAllocation 给共享表面回的刷新率 ---------------------------------------------------------------
// 分配的句柄里没有源号，按宽高找提交过这个模式的源，再取该源允许连的目标的信号时序；找不到时按目标模式表
// 找同尺寸的模式。值与 VidPn 报的目标模式 / 监视器源模式的 VSyncFreq 同源。显示开关不设（Disp 为空或
// GpuDisplay = 0）时返回 0/0，缺省路径不变；其余情况不报 0/0（dxgkrnl 见分母 0 就判模式设置失败）。
D3DDDI_RATIONAL RkgDispCommitRefreshRate(_In_opt_ PRKG_DISP Disp, _In_ ULONG Width, _In_ ULONG Height);
// DescribeAllocation 回的旋转：回 -1（不报）。dxgkrnl 的 DXGDEVICE::SetDisplayMode 把
// DXGKARG_DESCRIBEALLOCATION.Rotation 与显示模式的旋转逐值比较，回 -1 时跳过这项比较。主表面在内存里从不
// 旋转（旋转是路径的属性），驱动在描述分配这一刻也看不到这次请求的角度。依据见 driver/dispout_vidpn.c 的
// RkgDispDescribeRotation。
D3DDDI_ROTATION RkgDispDescribeRotation(VOID);

// ---- 每口的就绪结论（Escape 0xE0E 与 disp.port 日志） ------------------------------------------------------------
// 记一行结论并写日志：接收端名与首选模式取 Tgt[Port].EdidInfo，生效模式取 Port0Applied / Port1Applied，扫描状态
// 按本口当前是否在出帧判（第一个口 RkgDispPort0NotScanning，第二个口 VP1 的点亮与生效模式）。Start100ns 是事件
// 开始的时刻（GpuNow100ns），ElapsedMs 由它与当前之差算出。PASSIVE；不读硬件寄存器，可以在提交与热插拔里调。
VOID RkgDispPortReadyNote(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Ready, _In_ ULONG64 Start100ns,
                          _In_ uint32_t Step, _In_opt_ PCSTR Reason);
// 把两个口的结论记录与硬件翻转队列的合计填进 0xE0E 的出参。没有显示上下文时只写块头（口记录为空）。
// PASSIVE；不持 Disp->Lock、不读寄存器，字段可能来自上一次结论。
VOID RkgDispPortsStateFill(_Inout_opt_ PRKG_DISP Disp, _Out_ rkgpu_disp_ports_out *Out);
// 本口的视频端口是否在出时序（经 RkgDispVpLightUp 写过时序、未撤回）。翻页路径据此决定能不能往这个口写基址：
// 端口没点亮时写 MST 是给一个还没有时序的口换地址。撤回中途失败（接口位或 CRU 没还原）时也返回 FALSE：VP 已进待机。
// 端口 0 由固件点亮、本驱动没有换过模式（或已按快照写回固件时序）时返回 FALSE；它的翻页按接管路径记的 FwScanPa 判。
// 判据是 VP 时序已写且没有进待机撤回（VpEntry[Port].Stage 的 RKG_DISP_VP_ST_VP，由 dispout_vop2.c 的点亮与撤回写）。
// 撤回第 1 步进了待机就清 ST_VP，即使后面的接口位或 CRU 因为映射失败没还原，翻页、中断与绑定也不再把待机中的口
// 当成在出帧（剩下的 Stage 位只用来拒绝重复点亮）。任意 IRQL，不持锁。
// 写成头文件内联：dispout_port0.c 的 RkgDispReadyMask 要调它，定义留在 dispout_vop2.c 会让第一个口状态的写者文件回调
// 视频端口层，把它和 dispout_hdptx.c 拉进调用大环。它只读 Disp->Desk.VpEntry；以后不要在这里调任何 .c 里的函数。
FORCEINLINE BOOLEAN
RkgDispVpLit (_In_ PRKG_DISP Disp, _In_ ULONG Port)
{
  return (Disp != NULL && Port < RKG_DISP_PORT_COUNT && (Disp->Desk.VpEntry[Port].Stage & RKG_DISP_VP_ST_VP) != 0) ? TRUE
                                                                                                                : FALSE;
}

// 一个视频端口是否正在出帧取数（只读，任意 IRQL，不获取锁）。第一个口（VP2）那一支经纯函数 RkgDispCalcVp2Scanning：
// 除已接管、未关停之外还看 Port0VpStandby 与 VP2 的待机位，PHY0 不出像素时钟时判为不出帧。停扫描读窗口之前的等待、
// 页错误注入选口、平面全关的口就绪与平面全关等不等本口 CFG_DONE（取反）都用这一处。VP3 不归本驱动，返回 0。
uint32_t RkgDispVpScanning(_In_ PRKG_DISP Disp, _In_ uint32_t Vp);

// 点亮与撤回序列（PASSIVE，调用者持 Disp->Lock）。端口差异按 RkgDispCalcVpPortParam 取，两个口走同一条序列。
// 第一个口由固件点亮时本层没有记录：调用者先调 RkgDispVpStandby 让它进待机，再调 LightUp。
// LightUp：按模式算时序、切 CRU 像素时钟源、写接口位与 VP 时序；VP 级四项（DSP_CTRL 整字、DSP_BG、DSP_CLK_CTRL 的
// core 分频、OVL_CTRL 的本 VP 位）按 Encoding 与 Bits 一次写好，与时序同一笔 CFG_DONE 提交，等提交位自清。
// FALSE = 什么都没留下（已按相反顺序撤回），*Why 给静态原因串（调用者传非空指针）。
// Restore：逆序撤回（待机 → 接口 → CRU），可重复调；窗口的转换位随窗口下一次的整张写表写；不写回线路格式的
// VP 级四项（下一次点亮整字重算）。
// WaitHold = TRUE 时等待机生效的回执再返回。
BOOLEAN RkgDispVpLightUp(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_EDID_MODE *Mode,
                         _In_ uint32_t Encoding, _In_ uint32_t Bits, _Out_ PCSTR *Why);
VOID RkgDispVpRestore(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN WaitHold);
// 本口进待机（DSP_CTRL 以软件缓存里最后写入的整字为底置 standby、写本口 CFG_DONE，不轮询提交位）。WaitHold = TRUE 时另等
// DSP_HOLD_VALID 回执。已在待机时一笔不写。两个口都可调；端口 1 同时关它的垂直同步中断源。
BOOLEAN RkgDispVpStandby(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN WaitHold);
// 混合槽划分的写入（层序与 port mux 的写点集中在 dispout_vop2.c）：只在图层池的启动日志这一步、显示上下文建立时由
// dispout_mpo.c 调一次。原型放在本头而不是 dispout_mpo.h：那个是纯函数头，不带内核类型。PASSIVE，设备启停的单线程。
VOID RkgDispVpSlotsSplitApply(_Inout_ PRKG_DISP Disp);
// 目标 2（DP）的视频端口 VP0（DPA-OUT-TGT-SET）。VP0 不属任何 HDMI 口，按视频端口号写，不经过按口定长的表。
// LightUp：换模式的第 3～5 步，按模式写 DSP_CLK_CTRL（core 与 out 分频取 RkgDispCalcDpDclk 的两个 log2）、五个时序
// 寄存器、DSP_CTRL 整字（DP 的编码表）、背景、后处理五笔、OVL_CTRL 的本 VP 位与 CLUSTER0 的窗口（ScanPa 非 0 时，
// YCbCr 时并入 R2Y 与 CSC）成一个写组，一笔 CFG_DONE 提交；接口位的 DSP_IF_EN/DSP_IF_POL 两笔按 DP0 的掩码单独提交，
// 再等提交位自清、按 DP0 字段读回。Encoding、Bits、Csc 取本次要出的线路格式（RkgDispCalcDpWireWant 的结论与
// RkgDispCalcYuvCsc），CoreLog、OutLog 取 RkgDispCalcDpDclk 的两个出参。返回 TRUE = 已生效且读回一致，
// FALSE 时 *Step 是失败的那一步（RKG_DISP_DPSET_STEP_*）、*Why 是原因串。
// Standby：VP0 进待机。WaitHold = TRUE 时另等 DSP_HOLD_VALID 回执。IfOff：按掩码清 DSP_IF_EN 的 DP0 使能位，与 VP0
// 的 CFG_DONE 经中断同步发出。
// 三者都在 PASSIVE 调，调用方不持 Disp->Lock。
BOOLEAN RkgDispDpLightUp(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_EDID_MODE *Mode, _In_ ULONG64 ScanPa,
                         _In_ uint32_t Encoding, _In_ uint32_t Bits, _In_ uint32_t Csc, _In_ uint32_t CoreLog,
                         _In_ uint32_t OutLog, _Out_ uint32_t *Step, _Out_ PCSTR *Why);
VOID RkgDispDpStandby(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN WaitHold);
VOID RkgDispDpIfOff(_Inout_ PRKG_DISP Disp);
// 目标 2 各条收尾路径关 CLUSTER0 的桌面窗口：两个使能位清 0、YRGB_MST 清 0，排在 VP0 待机之前；VP0 在出帧时等提交位
// 自清，在待机时只写影子寄存器不等。返回 TRUE = 窗口已关净。PASSIVE，调用方不持 Disp->Lock。
BOOLEAN RkgDispDpDeskClose(_Inout_ PRKG_DISP Disp, _In_ PCSTR Who);
// CLUSTER0 的搬口：按纯函数 RkgDispCalcCluster0MovePlan 的步骤表改 OVL_PORT_SEL 的 port mux 与 cluster0_sel_port，
// 并把层序（与第二个口层 1 的混合器）排进第二个口的写组一笔提交。ToVp0 = TRUE 是给 VP0（目标 2 进入已提交拓扑：先关
// 第二个口放在 CLUSTER0 上的窗口并等提交位自清），FALSE 是还给第二个口（CLUSTER0 必须已经关着，之后按池核对）。
// 两笔读回都等于目标值才返回成功；每一步超时或读回不符时返回失败并写一行 W（对象 CLUSTER0、字段与两笔的取值），
// 失败时不写 CLUSTER0 的窗口。Where 是调用者名（进日志）。PASSIVE，调用方持 Disp->Lock，与 RkgDispVop2OvlApply 同一
// 条件：两个共享寄存器的写不在 DIRQL 路径上。见 docs/display/mpo/layer-pool/design.md 的"CLUSTER0 的归属"一节。
BOOLEAN RkgDispCluster0Move(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN ToVp0, _In_ PCSTR Where);
// 第一个口按快照写回固件时序之后清本层记录（只改记录）。调用者持 Disp->Lock。
VOID RkgDispVpForget(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 只改本目标视频端口 LINE_FLAG 的 NUM1（行标志 1 的比较行）并写本口的 CFG_DONE：周期帧通知在扫描期间改比较行时用
// （建第一个通知、帧开始行变了之后的重算、恢复接管、点亮）。NUM0 与 LINE_FLAG 的其余位不动。两个 HDMI 口经
// RkgDispVop2Settle 发出写组并等本口提交位自清，不比读回（LINE_FLAG 是影子寄存器，提交前读到的仍是旧值）；目标 2
// 经 VP0 的写组发出，那一支另按写组读回比对。返回 TRUE = 写组已发出、提交位已自清（目标 2 还要读回一致）。
// PASSIVE，调用方持 Disp->Lock，且只在有话要写时调（口没在出帧时提交位不会自清）。
BOOLEAN RkgDispPfnWriteLine(_Inout_ PRKG_DISP Disp, _In_ ULONG Target, _In_ uint32_t Line);
// 本口按本层记录在待机时清 standby（其余位取记录），不发 CFG_DONE；回是否写了。调用者持 Disp->Lock。
BOOLEAN RkgDispVpWake(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 线路编码或位深变了时补写 VP 级四项并提交（端口 1 没点亮、第一个口归固件时不写，返回 TRUE）。PASSIVE，持 Disp->Lock。
BOOLEAN RkgDispVpYuvVpSet(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Encoding,
                          _In_ uint32_t Bits);
// 本口实际在出的线路编码（RKG_DISP_WIRE_*）：控制器配置写成后记进 Disp->Output.Wire.Port[] 的那一份，没有记录时回 RGB
// （第一个口由固件点亮时只出 RGB）。桌面窗口、光标窗口与叠加窗口的 R2Y 与 CSC 都按它写，与 VP 输出同一份记录。
// 调用方持 Disp->Lock，或在 DIRQL 的翻页路径上只读（字段是 32 位对齐的标量）。
uint32_t RkgDispWireEncodingNow(_In_ PRKG_DISP Disp, _In_ ULONG Port);

// ---- dispout_color.c：Gamma 查找表的执行层 ---------------------------------------------------------------
// 两个入口都是 PASSIVE，调用方持 Disp->Lock；口不在出帧（RkgDispColorPortState 不回 LIVE）或 Gamma 窗口没映射时
// 只记日志、不写寄存器。抖动位不归这两个入口：它们只动 DSP_CTRL 的 bit28 与 bit22。
// Install：选端口（只改 LUT_PORT_SEL [13:12]）→ 置 bit28 → 写 1024 项 → 置 bit22 → 写本口 CFG_DONE。
// DSP_CTRL 在 CFG_DONE 前读旧值，第二笔沿用保存的软件影子值；第一次装表采样第 0/511/1023 项，只作诊断。
// 提交之后按 RkgDispCalcGammaCommit 判：先看 CFG_DONE 是否自清，再核对 bit28 留下、其它位不变；超时与读回不合格
// 都按写前值清 bit28/bit22 的影子值回滚、写本口 CFG_DONE。返回 RKG_DISP_GAMMA_*。只写硬件、不改期望状态；
// 系统斜坡与量化范围的下发只经 RkgDispColorRange、RkgDispColorEvent 与 RkgDispSetTargetGamma 三个入口。
// Disable：清 bit28 → 写本口 CFG_DONE；表本来就没开时不写。返回 RKG_DISP_GAMMA_OFF_OK 或拒绝原因。
uint32_t RkgDispColorInstall(_Inout_ PRKG_DISP Disp, _In_ ULONG Port,
                             _In_reads_(Count) const uint32_t *Entries, _In_ ULONG Count);
uint32_t RkgDispColorDisable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 量化范围的查找表配合。Q = AVI 里选的量化范围（0 缺省、1 有限、2 全范围），Vic 是本模式的 VIC。
// Q = 1 且 VIC ≥ 2 时打开有限范围压缩：装表时每项压到 10 位的 64～940；没有用户斜坡时装恒等表。
// 其它 Q 关掉压缩。压缩状态变了时按期望状态（RkgDispCalcGammaWant）下发一次。PASSIVE，调用方持 Disp->Lock。
// 返回 RKG_DISP_GAMMA_*。
uint32_t RkgDispColorRange(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Q, _In_ uint32_t Vic);
// 按时机表处置一次。Event 是 RKG_DISP_GAMMA_EV_*，Port 是被影响的口。读现场的 DSP_CTRL bit31 与端口状态，
// 交给 RkgDispCalcGammaEvent 判定，再按处置重装（用 GammaCur）、关表、不动或延后；每个（事件，端口，原因）写一行日志，
// 同一原因只写第一次，之后只计数。返回 RKG_DISP_GAMMA_*（重装时是装表的结果）。PASSIVE，调用方持 Disp->Lock。
// 不得从每帧翻页、垂直同步中断或光标路径调进来。
uint32_t RkgDispColorEvent(_Inout_ PRKG_DISP Disp, _In_ uint32_t Event, _In_ ULONG Port);
// 只做上面事件的 Gamma 表部分，不重装也不关 3D 表。显示器电源恢复的末尾用：3D 表本次唤醒已经重装过时，
// Gamma 表仍按事件表补判一次。其余同 RkgDispColorEvent。
uint32_t RkgDispColorEventGamma(_Inout_ PRKG_DISP Disp, _In_ uint32_t Event, _In_ ULONG Port);
// 停止设备时关两个口的表（交回固件之前）。对两个口各做一次 RKG_DISP_GAMMA_EV_STOP，回端口 0 的结果。
// PASSIVE，调用方持 Disp->Lock。
uint32_t RkgDispColorStop(_Inout_ PRKG_DISP Disp);
// Gamma 表与 3D 表（dispout_ctm.c）共用的"口能不能写"判定（两者的 VOP2 读写都经 dispout_vop2.c 的访问层）。
// PortState 返回 RKG_DISP_COLOR_PORT_*：只有 LIVE 才写颜色寄存器；STANDBY（VP 待机，不取影子寄存器）与
// NO_CLOCK（显示器电源关着而 VP 不在待机，CFG_DONE 不会自清）只记待装。PortStateName 给日志用的英文说明。
// PortState 要求调用方持 Disp->Lock、端口号已核对。
uint32_t RkgDispColorPortState(_In_ PRKG_DISP Disp, _In_ ULONG Port);
PCSTR RkgDispColorPortStateName(_In_ uint32_t PortState);

// ---- dispout_ctm.c：3D 查找表的执行层 ---------------------------------------------------------------
// 开关 ColorTransform 不是 1 时全部入口直接返回：不分配缓冲、不读写 3D 表寄存器，行为与没有本模块时逐项相同。
// Create 在 RkgDispCreate 映射 VOP2 之后、RkgDispStart 取快照之前调：给两个口各分配一块连续缓冲（4 GiB 以下、
// 4 KiB 对齐），并把出帧的口的 3D 表控制寄存器清成关闭；分配失败只让这个口不可用，写原因。Destroy 在 RkgDispDestroy 释放。
// Install/Disable/Reinstall 都是 PASSIVE，调用方持 Disp->Lock。Install 在矩阵恒等时关表；同一内容且表开着时只计数、
// 不写寄存器；其余按厂商写序装表，表开着也不先关。Disable 清两位使能、提交并读回。Reinstall 在端口点亮、换模式与
// 显示器电源恢复之后按缓存的矩阵重写。三个入口在口不在出帧（RkgDispColorPortState 不回 LIVE：待机或没有像素时钟）时
// 一笔不写，只缓存请求并记为待装，返回 RKG_DISP_CTM_STANDBY（按目标入口按成功处理）；表本来就关着的关表请求回
// RKG_DISP_CTM_OFF_OK。唤醒后由 Reinstall 按缓存装表或关表。
// Available 返回 1 = 这个口可以报色彩变换能力位。SnapForceOff 在取快照之后清掉快照里 3D 表控制项的两位使能。
NTSTATUS RkgDispCtmCreate(_Inout_ PRKG_DISP Disp);
VOID RkgDispCtmDestroy(_Inout_ PRKG_DISP Disp);
uint32_t RkgDispCtmInstall(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_CTM_Q16 *Matrix,
                           _In_ uint32_t Identity);
uint32_t RkgDispCtmDisable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
uint32_t RkgDispCtmReinstall(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
uint32_t RkgDispCtmAvailable(_In_ PRKG_DISP Disp, _In_ ULONG Port);
VOID RkgDispCtmSnapForceOff(_Inout_ PRKG_DISP Disp);

// ---- dispout_color.c：SetTargetGamma 与 VidPn 路径共用的装表入口 -------------------------------------------
// 校验目标号、按斜坡换算的纯函数判类型与 DataSize 并换算，按目标存 1024 项并记进这个口的期望状态（GammaUser），
// 再按端口经唯一的下发点装表、关表或只存不装。类型 0～4 走同一条路。没有报告的目标回
// STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET；目标 2（DP，VP0 没有斜坡）返回 STATUS_NOT_SUPPORTED。
// 缺省/恒等斜坡的期望状态是关表（有限范围输出时装恒等表）；类型 4 在开关 ColorTransform 为 1 时经 dispout_ctm_calc.c 换算、dispout_ctm.c 装表，3D 表不可用的口回
// STATUS_NOT_SUPPORTED；类型 5 与其它值、开关为 0 时的类型 4 返回 STATUS_NOT_SUPPORTED；目标未连接或口在待机时
// 存下、置 pending、返回成功。PASSIVE；本函数自己取 Disp->Lock，调用方不得持锁。VidPn 提交路径在提交成功后对
// 类型 2、3 的路径调这一处，开关为 1 时类型 4 也调这一处。
NTSTATUS RkgDispTargetGamma(_Inout_ PRKG_DISP Disp, _In_ ULONG Target, _In_ uint32_t Type, _In_ uint64_t DataSize,
                            _In_ const void *Data);
VOID RkgDispColorCtmReadback(_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ uint32_t *Result, _Out_ uint32_t *Ctrl,
                             _Out_ uint32_t *On);
// DDI 入口（ddi.c 的显示段挂它）。显示关着时只记日志、返回成功。
DXGKDDI_SETTARGETGAMMA RkgDispSetTargetGamma;

// ---- 显示器电源（按端口关停与恢复） ---------------------------------------------------------------------------
// 本节放在文件末尾：前面的分节与原型已定序，插在中间会打乱它们。
#define RKG_DISP_LOG_POWER             "disp.power:"   // 显示器关闭时按端口关停与恢复的日志前缀

// 显示器关闭时按端口停输出与恢复。按 RkgDispCalcPowerSteps 的步骤表逐步做，每步一行 disp.power:。
//   PowerOff：端口 1 = 关扰码与清显示器 SCDC → 关 ESMART0 → 撤回 VP1（等待机回执）→ PHY1 复位 → 恢复 TX_ON（拔线撤回的
//             硬件部分，不改连接态、生效模式、复制状态与地址记录）；端口 0 = 核对（开关）→ 设 avmute → 关扰码与清显示器 SCDC
//             → 关所有绑定 VP2 的图层 → 撤回 VP2（等待机回执）→ PHY0 三个复位置位。端口 0 核对不过时一笔不写、返回 FALSE。
//   PowerOn：端口 1 = （VP1 仍由本驱动点着时先走一遍端口 1 的关停五步）前提核对 → 按 Port1Applied 重做点亮（失败按
//             1080p60 再试一次）→ 绑 ESMART0 → 写当前扫描地址；复制模式下点亮后把 hdmi1 改回 VP2 驱动、VP1 进待机。端口 1
//             没连着或没有要恢复的输出时不点亮、返回 TRUE；点不亮时按关输出收口（Tgt[1].Connected = 0，调用方报断开）、返回 FALSE。
//             端口 0 = 核对（开关、连接态、Port0AppliedValid）→ 经内部六步尝试按 Port0Applied 重做点亮（失败且非 1080p60 时
//             再按 1080p60 回落试一次，绝不写回固件快照、绝不排 10 秒重写回）→ 写当前扫描地址。端口 0 没连着或没有要恢复的
//             输出时不点亮、设 Port0LeftOff = 1、返回 TRUE；两次都点不亮时按端口 0 关输出收口（停在关输出态、Port0AppliedValid = 0、
//             Port0GeomValid = 0、Tgt[0].Connected = 0、Port0LeftOff = 1，由调用方在锁外报断开）、返回 FALSE。
// 两个入口都可重复调：已关再关、已开再开时步骤表为空，一笔不写、返回 TRUE。返回 TRUE 而 *Why 非空表示恢复走了回退（端口 0
// 或端口 1 回落 1080p60），*Why 是首次尝试失败的原因。PowerOn 的端口 0 真正点亮之后（Port0LeftOff == 0）有一个补读：
// Tgt[0].Connected 为 1 而 EDID 缓存还空着时直接读一次（这时时钟已开），只更新缓存并写一行，不向系统另报子设备状态（报断开
// 会引起再一次关停与上电）。PASSIVE，调用方持 Disp->Lock。
// 端口 0 关停与上电之前调用方都要在锁外先 RkgDispPort0RetryStop：重写回线程到点会在锁里写回快照，干扰关停或上电。
BOOLEAN RkgDispPortPowerOff(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ PCSTR *Why);
BOOLEAN RkgDispPortPowerOn(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ PCSTR *Why);

// dispout_hdptx.c：把本口 PHY 的三个复位置位（与锁相环相步骤 2/8 的头两笔、失败收口的两笔同值），显示器关闭时停输出用。
// 与 PhyAbort、StopCleanup 的差别是不看本次启动放没放开过复位：第一个口没换过模式时复位是固件放开的。端口 0 要
// FirstPortModeset 非 0。原型放本头，因为 dispout_hdptx.h 是纯头，没有 RKG_DISP。TRUE = 两笔已写。PASSIVE，调用方持 Disp->Lock。
BOOLEAN RkgDispHdptxPhyPowerOff(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// ---- 第一个口写回的处置（纯函数，任意 IRQL） --------------------------------------------------------

// 本节的值与 driver/dispout_calc.c 的同值断言逐条同值：任一处单独改错，那一个文件编不过。主机单测核不到本头，
// 所以这一组是按本头布局调 dispout_calc.c 的唯一保护。子矩形上限多一条：本头另外断言它等于
// RKG_DISP_BLT_OPS_MAX（那个宏只在 dispout_scan_k.h 里，同样只由 dispout.h 包含），dispout_calc.c 只能断言字面值 6。
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_OPS_MAX == 6u && RKG_DISP_PBLT_OPS_MAX == RKG_DISP_BLT_OPS_MAX,
                      "pblt ops max 6, same as RKG_DISP_BLT_OPS_MAX");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_OK == 0u && RKG_DISP_PBLT_E_NULL == 1u && RKG_DISP_PBLT_E_MAGIC == 2u,
                      "pblt reason codes 0..2");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_E_OPS == 15u && RKG_DISP_PBLT_E_CALL_REGS == 18u &&
                      RKG_DISP_PBLT_E_CONV == 19u && RKG_DISP_PBLT_E_TILED == 20u &&
                      RKG_DISP_PBLT_E_COUNT == 21u,
                      "pblt reason codes 15..20, 21 in all");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_SWAP_NONE == 0x100u && RKG_DISP_PBLT_SWAP_RB == 0x101u &&
                      RKG_DISP_PBLT_SWAP_BAD == 0x102u && RKG_DISP_PBLT_SWAP_CONV == 0x103u,
                      "pblt swap codes start at 0x100");

// ---- 显示引擎复位（dispout_resume.c 实现） --------------------------------------------------------------------------
// 本体由 3.2 档的 DDI 实体与诊断类 Escape 的测试入口共用：判定次序与步骤表来自无 WDK 头的纯函数
// （dispout_calc.c 的 RkgDispCalcEngineResetPlan），这里按表逐步执行。步骤：持锁并置"复位中"、按持锁之后重读的判定输入
// 重定步骤表（锁外那一遍只决定拒绝与否和要不要取活跃引用）、停每个在出图的口与目标 2
// 的输出并等提交位自清、按停机交回的次序停 VOP2 的 IOMMU、读回五项、复位 VOP2 的 AXI 主口、再读回并逐项比较、按接管的
// 次序重新接上 IOMMU、恢复复位清掉的全局状态（窗口电源域与全局寄存器）后清多平面待生效并按软件状态重新点亮、按读回判
// 两个口与目标 2。PASSIVE，调用方不持 Disp->Lock；
// 两个调用方（DDI 与测试入口）的步骤、日志与计数相同。
// 返回 TRUE = 每一步都完成且重新点亮之后的读回符合软件状态；FALSE 时 Res->Status 是 DDI 的返回值（拒绝与失败都是
// STATUS_UNSUCCESSFUL，见 RkgDispCalcEngineResetPlan 的 Status）。
#define RKG_DISP_RST_SRC_DDI    0u   // 3.2 档的 DxgkDdiResetDisplayEngine
#define RKG_DISP_RST_SRC_TEST   1u   // 诊断类 Escape 的测试入口
// 拒绝原因各一个去重计数：下标 = RKG_DISP_RST_NO_DISPLAY..RKG_DISP_RST_BUSY（判定结论码前四支）
#define RKG_DISP_RST_REF_COUNT  (RKG_DISP_RST_BUSY + 1u)
// 一次复位的结论与执行记录（Escape 的出参由它填）。StepUs 的下标 = 步骤码 - 1（步骤码 1..RKG_DISP_RST_STEP_MAX）。
typedef struct _RKG_DISP_RST_RESULT {
  uint32_t Seq;                                       // 第几次复位尝试（Disp->Reset.ResetSeq；日志里的 #<n>）
  uint32_t Code;                                      // RKG_DISP_RST_* 判定结论
  uint32_t Status;                                    // DDI 的返回值（RKG_DISP_RST_STATUS_OK / _FAIL 的数值）
  uint32_t StepsRun;                                  // 执行的步数（= 步骤表长度；拒绝时为 0）
  uint32_t FailedStep;                                // 第一个失败的步骤码（0 = 没有失败）
  uint32_t LitBefore;                                 // 复位前的出图掩码：bit0/bit1 = 两个口，bit2 = 目标 2
  uint32_t LitAfter;                                  // 重新点亮之后的实际出图掩码（同口径）
  uint32_t RegBefore[RKG_DISP_RST_RB_COUNT];          // 复位前的五项读回（顺序见 RKG_DISP_RST_RB_*）
  uint32_t RegAfter[RKG_DISP_RST_RB_COUNT];           // 复位后的五项读回
  uint32_t RegChangedMask;                            // 五项里变化的那几项（位 = RKG_DISP_RST_RB_*）
  uint32_t StepUs[RKG_DISP_RST_STEP_MAX];             // 各步用时（µs；下标 = 步骤码 - 1）
} RKG_DISP_RST_RESULT, *PRKG_DISP_RST_RESULT;
BOOLEAN RkgDispEngineReset(_Inout_ PGPU_DEVICE Dev, _In_ ULONG Source, _In_ ULONG64 InputFlags,
                           _Out_ RKG_DISP_RST_RESULT *Res);

// ---- 显示控制器电源组件的执行入口（dispout_pwr.c） ----------------------------------------------------------------
// RkgDispPwrWindowBlocked 的路径类别：第一次跳过按类写一行原因，之后只计数。
#define RKG_DISP_PWR_SKIP_MPO      0x0001u   // 多平面的窗口读写（RKG_DISP.MPO 的访问层与池、翻页写表）
#define RKG_DISP_PWR_SKIP_CURSOR   0x0002u   // 光标图层的窗口
#define RKG_DISP_PWR_SKIP_COLOR    0x0004u   // Gamma 表、3D 表与颜色矩阵
#define RKG_DISP_PWR_SKIP_DIAG     0x0008u   // 显示状态的诊断读法
#define RKG_DISP_PWR_SKIP_IRQ      0x0010u   // ISR 与 DPC 里的窗口读回
#define RKG_DISP_PWR_SKIP_STOP     0x0020u   // 停机路径（快照写回、桌面换回 ESMART2、交回核对）的 Cluster 窗口块
#define RKG_DISP_PWR_SKIP_ESMART   0x0040u   // 停机路径与 IOMMU 交还的 ESMART1～3 窗口块（PD_ESMART 关着）
#define RKG_DISP_PWR_SKIP_COUNT    7u        // 类别数（常量是掩码，位图里按最低位的序号各占一位）
// RkgDispPwrFState / RkgDispPwrControl 的原型在 rk3588gpu.h（视频运行时电源 DDI 在 video_rtpm.c 也调它们，那里不包含本头）。
// 点亮之前取显示组件的活跃引用并等"在 F0"，最长 2 s：组件没有报告、还没收到 STARTED、已收到 STOPPED 或已经持有引用时
// 直接返回。PASSIVE（PwrLock 是 KMUTEX，等待要睡），调用方不得持 Disp->Lock；Why 是日志里的来由。超时写一行 E 后返回，
// 点亮继续（窗口绑定按电源域关着拒绝，不会悄悄写进关着的域）。
VOID RkgDispPwrEnsure(_In_opt_ PGPU_DEVICE Dev, _In_ PCSTR Why);
// 打开 VOP2 的五个窗口电源域（按 CLUSTER0、1、2、3、ESMART 逐位写 0，不看读回；每位轮询 SYS_STATUS0、最后等 PD_ESMART
// 的上电延迟），与 F 状态工作项的 F0 是同一段执行；全部到位时清 PwrPdOff，不改 F 状态的记录（PwrFState、F0 事件与计数）。
// 用于点亮之前、停设备与 AXI 复位把电源域恢复为缺省的关之后。回轮询超时的位数（0 = 全部上电），写一行结论。调用方持
// Disp->Lock，PASSIVE。
ULONG RkgDispPwrDomainsOn(_Inout_ PRKG_DISP Disp, _In_ PCSTR Why);
// 显示器电源的开启步骤里、点亮之前：PwrPdOff 为 1 时调 RkgDispPwrDomainsOn，否则一笔不写。调用方持 Disp->Lock，PASSIVE。
VOID RkgDispPwrPortOnLocked(_Inout_ PRKG_DISP Disp, _In_ PCSTR Why);
// 显示器电源的关停步骤里、关窗之后写待机之前：报告了显示组件、本口是最后一个仍在出帧的口时，把窗口挂在本口视频端口上的
// Cluster 域（父域 CLUSTER0 另要求子域都关）的关电位与本口 CFG_DONE 一起写出并轮询状态位（判定见 dispout_calc.c 的
// RkgDispCalcPwrPdOffPlan）；不写的域写一行原因（同一原因只写第一次）。超时写一行原因，请求留给下一次开电先等，不影响
// 随后的待机。没有报告组件时一笔不写。Frames = 本口此刻在出帧。调用方持 Disp->Lock，PASSIVE。
VOID RkgDispPwrPdOffBeforeStandby(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Frames);
// 同一个取引用，按调用方给出的上下文（RKG_DISP_PWR_CTX_*）判定，返回 RKG_DISP_PWR_ENSURE_*（RkgDispCalcPwrEnsureDecide）。
// 回 DEFER 时一条回调都没调，写一行 I（来由、PwrHeld、组件序），调用方不得在本线程写窗口块，改由 RkgDispPwrUpQueue
// 排的工作项点亮。RkgDispPwrEnsure 等于 Ctx 取 RKG_DISP_PWR_CTX_NORMAL。PASSIVE，调用方不得持 Disp->Lock。
ULONG RkgDispPwrEnsureCtx(_In_opt_ PGPU_DEVICE Dev, _In_ PCSTR Why, _In_ ULONG Ctx);
// 把适配器回 D0 时推迟的点亮排进工作项（例程调 RkgDispAdapterPowerUpLate）。已经排着时只记"再走一遍"。返回 FALSE =
// 没排成（停设备进行中，驱动对象没有登记，或工作项分配失败），原因行已写。PASSIVE（回 D0 的电源 IRP 的上下文）。
BOOLEAN RkgDispPwrUpQueue(_In_ PGPU_DEVICE Dev);
// 适配器离开 D0（device.c 的 D3 分支在下电之前调，睡眠与关机两支都调）：置 PwrAdapterDown、清"再走一遍"，再等推迟的
// 点亮退出，最多 RKG_DISP_PWR_UP_WAIT_MS；等不到时写一行 W 后返回，不再等（见函数注释）。不取 PwrLock。PASSIVE。
VOID RkgDispPwrAdapterDown(_In_opt_ PGPU_DEVICE Dev);
// 适配器回到 D0（RkgDispAdapterPowerUp 在恢复之前调）：清 PwrAdapterDown。任意 IRQL。
VOID RkgDispPwrAdapterUp(_In_opt_ PGPU_DEVICE Dev);
// 关停完成、拔线处置完成、提交收尾时放引用：两个口与目标 2 都不需要硬件（RkgDispPwrAllOff）且持有引用时调一次 Idle 并写
// 一行 idle；否则直接返回。PASSIVE，调用方不得持 Disp->Lock。
VOID RkgDispPwrRelease(_In_opt_ PGPU_DEVICE Dev, _In_ PCSTR Why);
// 停设备时的配对与计数行（RkgDispStop 开头调一次）：没有收到 STOPPED 而仍持有引用时调一次 Idle，再写一行
// "disp pwr counts: …"。PASSIVE，调用方不持 Disp->Lock。可重复调。同时置"停止中"、等 F 状态工作项退出并释放它。
VOID RkgDispPwrStopDevice(_In_opt_ PGPU_DEVICE Dev);
// 拆除显示上下文之前（RkgDispDestroy 清 Dev->Disp、排空 ISR 与 DPC 之后）再核对一次 F 状态工作项：已经退出（PwrQueued
// 为 0）时放掉停设备没能释放的那一份工作项，返回 TRUE；仍在队列里或仍在执行时返回 FALSE，调用方必须保留整个上下文：例程在
// 入口取到的 Disp 在它退出之前一直被使用（取 Disp->Lock、读写寄存器、在 PwrWorkLock 里清"已排队"）。PASSIVE。
BOOLEAN RkgDispPwrWorkRelease(_Inout_ PRKG_DISP Disp);
// 窗口块（Cluster 与 Esmart 的窗口寄存器，RKG_DISP_VOP2_WIN_BLOCK_*）此刻能不能读写：Cluster 域关着（PwrPdOff 为 1）
// 时返回 TRUE，并按类写一次跳过的原因行（之后只计数），调用方随即按"口关着"处置。What 是调用路径（RKG_DISP_PWR_SKIP_*）。
BOOLEAN RkgDispPwrWindowBlocked(_In_ PRKG_DISP Disp, _In_ ULONG What);
// 停机路径与快照写回访问一个 Cluster 窗口块之前调：这个窗口的电源域（或父域 CLUSTER0）此刻关着时返回 TRUE，调用方不读
// 不写这一块，按"窗口已关"处置。PwrPdOff 为 0 时直接返回 FALSE、不读任何寄存器；为 1 时读一次 SYS_STATUS0 按窗口判
// （RkgDispCalcMpoClusterPower），开着的域仍然访问。Esmart 窗口与不是窗口的编号返回 FALSE：ESMART1～3 的电源域由
// RkgDispPwrEsmartDown 判。第一次跳过按 RKG_DISP_PWR_SKIP_STOP 写一行原因，之后只计数。PASSIVE。
BOOLEAN RkgDispPwrClusterDown(_In_ PRKG_DISP Disp, _In_ ULONG Window, _In_z_ PCSTR Where);
// 停机路径与 IOMMU 交还访问一个 Esmart 窗口块之前调：PwrPdOff 为 1、这个窗口是 ESMART1、ESMART2 或 ESMART3、
// SYS_STATUS0 的 bit15 说 PD_ESMART 关着时返回 TRUE，调用方不读不写这一块，按"窗口已关"处置。只认这三个窗口：ESMART0
// 没有电源域。PwrPdOff 为 0 时直接返回 FALSE、不读任何寄存器；为 1 时读一次 SYS_STATUS0，开着的域返回 FALSE。第一次跳过按
// RKG_DISP_PWR_SKIP_ESMART 写一行 E（ESMART2 是第一个口交还固件帧缓冲的窗口，它关着意味着交还做不成），之后只计数。
// PASSIVE（读 SYS_STATUS0 与写日志的那一份）。
BOOLEAN RkgDispPwrEsmartDown(_In_ PRKG_DISP Disp, _In_ ULONG Window, _In_z_ PCSTR Where);
// 翻页之外重写一个口的桌面窗口（休眠恢复、显示器唤醒）：按为本口提供画面的源最近一次翻页记下的主表面（RKG_DISP.Flip.MainBuf）
// 与翻页同一个判定选写法（RkgDispCalcDeskFlipPlan）：整张表、只写地址，或配不上时不写。经慢路径 RkgDispSwitchDesk
// 写并等读回。返回 RKG_DISP_DESK_RW_*；*Pa 是这块缓冲的地址（没有时 0），*Why 是结论或原因（日志用）。
// 整卡复位关窗标记为 OLD 时一笔不写、回 SKIP（记录是复位前的地址）；为 RECORDED 时照写，并按可见状态写使能位、清标记。
// PASSIVE，调用方持 Disp->Lock。dispout_flip.c 实现。
#define RKG_DISP_DESK_RW_DONE 0u   // 写成并读回确认，或只写地址的一支本来就在扫它
#define RKG_DISP_DESK_RW_SKIP 1u   // 没有可写的（没有源、口 1 没绑桌面、没有记录、配不上描述），一笔不写
#define RKG_DISP_DESK_RW_FAIL 2u   // 写了但没确认；或立体右窗信息/核对不够，为不写半幅而整次失败
uint32_t RkgDispDeskRewrite(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ ULONG64 *Pa, _Out_ PCSTR *Why);
// 为源 Source 提供画面 的最近一次翻页记下的主表面地址（RKG_DISP.Flip.MainBuf）；没有记录或正赶上改写时返回 0。任意 IRQL。
ULONG64 RkgDispMainBufPa(_In_ PRKG_DISP Disp, _In_ ULONG Source);
// 一个目标（Port 是目标号：0、1 是两个 HDMI 口，RKG_DISP_TGT_DP 是目标 2）在一条开窗路径（RKG_DISP_DESKEN_*）上对桌面
// 窗口使能位的处置：读整卡复位关窗标记、多平面全关标记（目标 2 没有，按 0）与为本目标提供画面的源的可见状态，交纯函数
// RkgDispCalcDeskEnPlan，标记不动；回读到的复位关窗标记。做完之后调 RkgDispDeskEnDone 按 *Plan 改两个标记（复位关窗
// 标记只在仍等于 TdrWas 时改）。任意 IRQL，只用 Interlocked。dispout_flip.c 实现。
uint32_t RkgDispDeskEnTake(_In_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Path, _Out_ RKG_DISP_DESKEN_PLAN *Plan);
VOID RkgDispDeskEnDone(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESKEN_PLAN *Plan,
                       _In_ uint32_t TdrWas);
// 整卡复位关窗那几行日志用的文件级静态量（不在 RKG_DISP 里，不随显示上下文释放）在停设备时清 0：dispout_flip.c 的
// 复位之后第一次处置那一行的待写项、地址与序号，dispout_vidpn.c 的三个"被标记挡住"计数。RkgDispStop 在热插拔线程
// 退出之后各调一次。可重复调，任意 IRQL，只用 Interlocked。
VOID RkgDispFlipTdrDeskReset(VOID);
VOID RkgDispVidPnTdrHeldReset(VOID);

// ---- 头末尾包含 dispout_hdmiqp.h 的执行入口段 ----------------------------------------------------------------------
// dispout_hdmiqp.h 与 dispout_hdptx.h 的纯函数段经 dispout_calc.h 在 dispout.h 开头就已包含；两者末尾的执行入口段
// （_NTDDK_ 下，原型用 PRKG_DISP）各有自己的守卫，只在 RKG_DISP_CTX_DECLARED 定义之后展开。这里定义它：
// dispout.h 的 RKG_DISP 与 RKG_DISP_LINK 已经定义好。之后再包含这两张头时展开执行入口段。
#define RKG_DISP_CTX_DECLARED
#include "dispout_hdmiqp.h"

// ---- 第二个口点亮序列内的 EDID 读取（原型追加在文件末尾） ----
// 判"这一次点亮要不要在点亮序列内读一次 EDID"：第二个口、开关 DeepColor 非 0 且目标缓存没有有效
// EDID 时为真。点亮前读不了 EDID（DDC 的 I2CM 要控制器三路内部时钟，最早在 VP1 出时序之后全开；PHY1 在
// 复位中读它会 SError），所以序列先按 8 位配、VP 出时序后读一次再定位深。定义在
// dispout_edid.c（纯函数，主机单测直接链），点亮序列的调用点在 dispout_mode.c 的 RkgDispModeProgram。
uint32_t RkgDispEdidLightPending(uint32_t Port, uint32_t DeepColor, uint32_t EdidValid, uint32_t EdidLen);
// 点亮序列内读 EDID 失败时位深结论行的覆盖原因名（定义在 dispout_edid.c，同一判断的失败分支用）。
extern const char RkgDispDeepEdidFailName[];

// ---- 显示能力扩展结构的 HDR 两位（追加在文件末尾） ------------------------------------------------------
// DXGK_DISPLAY_DRIVERCAPS_EXTENSION 的位值 [SDK: d3dkmddi.h]：HdrFP16ScanoutSupport = 0x04、
// HdrARGB10ScanoutSupport = 0x08（2.5 段）、Hdr10MetadataSupport = 0x10（2.7 段）。本驱动只报后两位：
// 10 位 ARGB 由 Cluster 窗口按 AFBC 扫描（D3D 用户态驱动的 AFBC 主表面，缺省打开）；FP16 硬件做不到。
#define RKG_DISP_HDR_CAP_ARGB10    0x00000008u   // HdrARGB10ScanoutSupport
#define RKG_DISP_HDR_CAP_METADATA  0x00000010u   // Hdr10MetadataSupport

// ---- UpdateMonitorLinkInfo 报的 MonitorLinkInfo 能力位 -----------------------------------------------
// DXGK_MONITORLINKINFO_CAPABILITIES 的位值 [SDK: d3dkmdt.h]：位 1 = WideColorSpace（0x2）、
// 位 2 = HighColorSpace（0x4）、位 11 = VariableRefresh（0x800，WDDM 2.6 起）。系统判高级颜色与 HDR 时
// 以位 1、位 2 为门槛、再与它自解显示器描述符的广色域/HDR 声明相与（docs/external/dxgkrnl/advanced-color.md），
// EDID 侧的声明就来自色度数据块与 HDR 静态元数据块（解析在 dispout_edid.c）。位 11 不来自 EDID：
// 它按本目标的链路能力（RkgVrrCalcCaps 的 Capable）报，见 dispout_vidpn.c。
#define RKG_DISP_MLINK_CAP_STEREO      0x00000001u   // Capabilities 位 0（Stereo）
#define RKG_DISP_MLINK_CAP_WIDE_COLOR  0x00000002u   // Capabilities 位 1（WideColorSpace）
#define RKG_DISP_MLINK_CAP_HIGH_COLOR  0x00000004u   // Capabilities 位 2（HighColorSpace）
#define RKG_DISP_MLINK_CAP_VARIABLE_REFRESH 0x00000800u  // Capabilities 位 11（VariableRefresh）

// ---- 打开 HDR 时系统要的源模式像素格式与线路格式（追加在文件末尾） ----------------------------------------------------
// 系统打开 HDR 时，最佳模式逻辑按输出色彩空间定一种 HDR 主表面像素格式，再用它核对源模式的像素格式：FP16 一档只认
// D3DDDIFMT_A16B16G16R16F（113），10 位一档只认 A2B10G10R10（31）或 A2R10G10B10（35）（dxgkrnl 的
// BmlPixelFormatMatchHdrPixelFormat，见 docs/display/hdr/auto-color/platform.md 的"主表面像素格式与线路"）。本驱动只
// 声明 10 位 ARGB 扫描（HdrARGB10ScanoutSupport），源模式集里只有 8 位格式时对不上，系统保持 SDR、不调时序提交。
#define RKG_DISP_FMT_A2B10G10R10       31u   // D3DDDIFMT_A2B10G10R10（shared/d3dukmdt.h）

// ---- 第一个口上电失败后的延迟子设备断开上报（dispout_hpd.c 实现） ---------------------------------------------------
// RkgDispHpdQueuePort0PowerDisc：登记第一个口上电两次失败后的待报断开请求，不在此处调用系统回调。PASSIVE，调用方不持
// Disp->Lock（可持或不持 Disp->Mon.PowerReqLock）。
// RkgDispHpdKickPort0PowerDisc：当 PowerDdiInFlight 归零（已离开时序提交与电源 DDI 调用栈）且存在待报请求时，
// 唤醒热插拔线程或动态分配并排队绑定本驱动对象的 PASSIVE 工作项执行上报。调用条件：PASSIVE，调用方不持 Disp->Lock。
VOID RkgDispHpdQueuePort0PowerDisc(_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _In_opt_ PCSTR Why);
VOID RkgDispHpdKickPort0PowerDisc(_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp);

// ---- 可变刷新率的帧长引擎（dispout_vrr.c） ---------------------------------------------------------------
// 每口的状态是 dispout.h 里 RKG_DISP 的 Vrr[]，纯函数在 dispout_vrr.h。本头末尾包含内核一侧的原型与清空点的原因码
// （dispout_vrr_k.h 要用 dispout.h 里的 RKG_DISP 与 WDK 类型，所以不能放进纯函数头）。
#include "dispout_vrr_k.h"

// ---- 画面回读的执行层（dispout_wb.c） ---------------------------------------------------------------------------
// 释放 8 MiB 取帧缓冲：停设备、设备移除与进休眠时调，可重复调。取 Disp->Lock 之后放页（缓冲的页在 vop_mmu 自管区，
//   页表未建时 RkgVopMmuSelfFree 只清小表，不访问硬件）。Disp 为空时什么都不做。
VOID RkgDispWbRelease(_Inout_opt_ PRKG_DISP Disp);
