// dispout.h：显示输出的公共头——RKG_DISP 上下文、源/目标状态、开关名与缺省值、日志前缀、跨文件原型。
// 文档：DSP-TOP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 内容：RKG_DISP 的字段组、各文件共用的原型、注册表开关与日志前缀。寄存器事实见 dispout_regs.h。
//   开关名与缺省值集中在本文件，读写与分支由各自的实现文件做。
//   成员类型与 28 个子状态结构在 dispout_state.h（只由本文件包含）：RKG_DISP 本体留在本文件，按子状态机分组的成员
//   收在子结构里，引用写成 Disp-><子结构>.<成员>。
//   结构体之后的原型按主题分在三个头里，只由本文件包含（在本文件末尾依次包含）：dispout_scan_k.h（内核侧扫描与平面）、
//   dispout_mode_k.h（模式、热插拔、电源与链路）、dispout_diagout.h（0xE03 出参追加块与显示诊断）。
//   本文件只写定义与原型，不写实现；实现分散在各 dispout_*.c 中。
//
// 并发口径：
//   * Lock（KMUTEX）只在 PASSIVE 下保护 Commit、点亮、HPD、电源；持它时不再拿 GPU 的 CtlLock。
//   * Src[].PendingPa/ScanPa 与中断计数由 DIRQL 和 PASSIVE 共用：64 位量只用 Interlocked* 读写；
//     PASSIVE 侧整体改中断共享状态时经 RkgDxgkSynchronize。
//   * 显示 ISR 分支放在 hw.c 的 HwOn 判断之前（GPU 断电时 VOP2 中断仍要认领）。
//
// 包含顺序：rk3588gpu.h（ntddk/dispmprt/第 0 段）→ dispout_regs.h → 本文件。各 dispout_*.c 只包含本文件。
// 本文件还包含 dispout_edid.h（纯头，不依赖内核头），点亮的原型要用它定义的模式结构。
#pragma once

#include "rk3588gpu.h"
#include "dispout_regs.h"
#include "dispout_dp.h"     // 目标 2：DP0 控制器的状态 RKG_DP 与连接器绑定 RKG_DPCONN（执行入口在它的 _NTDDK_ 段）
#include "dispout_calc.h"   // 与纯函数文件、主机单测共用的常量与结构（纯头）
#include "dispdiag.h"       // 显示诊断的快照与两个镜像结构（RkgDispDiagCollect 的出参，纯头）
#include "dispout_ctm.h"     // 3D 查找表的执行层状态 RKG_DISP_CTM（纯头，不依赖内核头）
#include "dispout_hwfq.h"    // 硬件翻转队列的纯函数（本文件的每层日志环用它定义 RKG_HWFQ_LOGRING）
#include "dispout_edid.h"    // 点亮按 EDID 的模式（RKG_DISP_EDID_MODE）算时序，原型要用到它
#include "dispout_vrr.h"     // 每目标的可变刷新率链路能力（RKG_VRR_CAPS）与开关取值入口（纯头）
#include "dispout_hpd.h"     // 去抖状态机（RKG_DISP_HPD_DEB）与轮询周期；纯头，主机单测也包含它
#include "rk3588gpu_wddm.h"  // 契约头（纯头），呈现 GPU 拷贝的参数块 RKG_PRESENT_BLT_PARAMS 在它里面
#include "rk3588gpu_uapi.h"  // 登记的载荷 RKG_PRESENT_BLT_REG 在它里面（本头的原型按值用这个类型，
                             //   缺了它，只用本头不用 uapi.h 的编译单元在 /W4 /WX 下报 C2370/C2143）

#define RKG_DISP_POOL_TAG       'PSID'   // poolmon 显示 DISP；RKG_DISP 与其内部缓冲共用

// ---- 规模上限 ------------------------------------------------------------------------------------------------------
// 源与目标的个数、DP 的目标号与它在 PortMask 里的位在 dispout_calc.h（与纯函数的常量相邻，纯函数文件也用得到）。
// 0xE03 出参末尾各块里按源定长的数组的项数，固定为 2（只有源 0、1）。旧版 gpudiag、kmtprobe 与虚拟显示器驱动按
// 字节读这些块，源数改 3 时它们收到的字节不能变长；按口号定长的数组同样保持 RKG_DISP_PORT_COUNT 项。
#define RKG_DISP_DIAG_SRCS      2u
#define RKG_DISP_EDID_MAX       512u     // EDID 缓存上限
#define RKG_DISP_MODE_MAX       64u      // 每个目标的模式表容量（EDID 的 DTD 与 CEA 短模式）
// 系统取第二个口描述符时等开机那次后台读 EDID 的上限（RkgDispPort1EdidWait）。一次关闭着的读 = 前提核对 + PHY1 锁相 +
// 10 步 5 ms 等链路时钟 + 一次 DDC 事务；DDC 事务自身的截止是 2 s（dispout_ddc.c 的 RKG_DISP_DDC_BUDGET_MS），
// 其余几步合计不到 100 ms，取 2000 + 200 = 2200 ms。系统的次序是先启动适配器、再查子设备状态与描述符
// [WDK: enumerating-child-devices-of-a-display-adapter.md]，所以描述符查询（PASSIVE）可以等这一次读完。
#define RKG_DISP_PORT1_EDID_WAIT_MS 2200u
#define RKG_DISP_SNAP_VP2_MAX   17u      // 第一个口快照：VP2 时序寄存器条数（ColorTransform = 1 时多一项 3D 表控制）
#define RKG_DISP_SNAP_PHY_MAX   32u      // 第一个口快照：PHY0 锁相环寄存器条数
#define RKG_DISP_SNAP_HDMI_MAX  32u      // 第一个口快照：HDMI0 控制器寄存器条数
#define RKG_DISP_SNAP_WIN_MAX   43u      // 第一个口快照：窗口块条数（ESMART2 9 项、光标 6 项、Cluster 2×10 项与混合器 8 项）
// 最近一次两平面翻页拒绝的原因名长度（以零结尾）。最长的一条原因名是
// "the overlay mixer offset is not one of the seven mixers"（54 字符），64 留得下。
#define RKG_DISP_MPO_WHY_CHARS  64u
// 第一个口换桌面窗口的结果与原因名长度（以零结尾）。最长的一条是
// "the snapshot has no cluster or mixer items"（42 字符），48 留得下。
#define RKG_DISP_DESK_WHY_CHARS 48u
// SetTimingsFromVidPn 拒绝去重的键数（结果码 0～9 × 字段码 0～9，见文件末尾的 SET_TIMING 常量）。
#define RKG_DISP_SET_TIMING_REJECT_KEYS 100u

// ---- 注册表开关（服务键 Parameters，REG_DWORD，DriverEntry 或 StartDevice 读一次） -----------------------
// 只集中名字与缺省值；读写与分支由各自的单实现。GpuDisplay、SetTimings、ConnChange、PostComp、FlipTrace 在
// DriverEntry 读，改后要重载驱动；其余在 StartDevice 或显示上下文建立时读，改后要重启 GPU 设备。
// HwCursor / FirstPortModeset 缺省打开，显式设 0 才关。
#define RKG_DISP_REG_GPU_DISPLAY       L"GpuDisplay"
// 只管一次开机的显示开关不放注册表，放启动项的 loadoptions：本次开机的 SystemStartOptions 里有这个词
// （按词匹配，不分大小写）时按 GpuDisplay = 1 走。display-path.ps1 用同一个词。
#define RKG_DISP_BOOT_MARKER           "RKGPUDISPLAY"
#define RKG_DISP_REG_START_OPTIONS_KEY L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Control"
#define RKG_DISP_REG_START_OPTIONS     L"SystemStartOptions"
#define RKG_DISP_REG_VOP2_IRQ          L"Vop2Irq"
#define RKG_DISP_REG_HDMI1_PORT        L"Hdmi1Port"
// 第三个显示目标的开关 DpPort（REG_DWORD，缺省 1，缺省值常量 RKG_DISP_DEF_DP_PORT 在下面）。1 = 报告目标 2（DP）
// 与源 2：子设备表多一项 UID 2、源数报 3、PortMask 置 bit2；0 = 与没有第三个目标时逐项相同（两个源、两个目标）。
// 子设备数在启动设备时确定、之后不能增加，所以这里决定而不看连接器驱动在不在；目标 2 的接上与否由子设备查询报。
// RkgDispCreate 与其它显示开关一起读一次，改后要重启 GPU 设备。
#define RKG_DISP_REG_DP_PORT           L"DpPort"
#define RKG_DISP_REG_HW_CURSOR         L"HwCursor"
#define RKG_DISP_REG_GAMMA_LUT         L"GammaLut"
// 色彩变换矩阵开关 Parameters\ColorTransform（REG_DWORD，缺省 1，缺省值常量 RKG_DISP_DEF_COLOR_TRANSFORM 在
// dispout_regs.h 末尾）。没写或写非 0 值时分配 3D 表缓冲、读写 3D 表寄存器、报色彩变换能力位；写 0 时不分配、
// 不访问，行为与没有本模块时逐项相同。RkgDispCreate 读一次，改后要重启 GPU 设备。
#define RKG_DISP_REG_COLOR_TRANSFORM   L"ColorTransform"
#define RKG_DISP_REG_RGB_RANGE         L"RgbRange"
// 显示器关闭时第一个口也停输出的开关 Parameters\Port0PowerOff 与第一个口换模式的开关 Parameters\FirstPortModeset
// （都是 REG_DWORD，缺省 1，缺省值常量 RKG_DISP_DEF_PORT0_POWER_OFF、RKG_DISP_DEF_FIRST_PORT_MODESET 在
// dispout_regs.h 末尾）。两个都非 0 时，系统关显示器时第一个口置 PHY0 复位、停止输出，唤醒时重做换模式；
// Port0PowerOff 写 0 时第一个口只记录电源请求、保持输出。Port0PowerOff 由 RkgDispCreate 读一次，FirstPortModeset
// 由接管时的快照读一次，改后要重启 GPU 设备。
#define RKG_DISP_REG_PORT0_POWER_OFF   L"Port0PowerOff"
#define RKG_DISP_REG_FIRST_PORT_MODESET L"FirstPortModeset"
// 测试开关（REG_DWORD，缺省 0 = 不生效）。非 0 时换模式把固件帧缓冲的长度当成 min(真实长度, 这个值)，
// 用来在固件点成 1080p 的开发板走一遍"关图层等翻页送来够长的缓冲"那条路，不必插拔线缆。
// 第一个口的 SCDC 守护开关（REG_DWORD，缺省 1）。只在第一个口的扰码状态为"开"时，经 I2CM 读写显示器的
// SCDC（读 0x20/0x21/0x40、必要时重写 0x20），不写控制器其它偏移。FirstPortModeset = 0 时它是唯一放行第一个口 DDC
// 的入口；关成 0 时第一个口一次 DDC 事务都不发。Linkr（快照 ≤ 340 MHz、扰码状态"关"）下本开关为 1 也不触发。
#define RKG_DISP_REG_PORT0_SCDC_WATCH  L"Port0ScdcWatch"
// 点亮或换模式之后 SCDC 守护的宽限期（REG_DWORD，毫秒，缺省 2000）。宽限期内只有"显示器的 0x21
// 还没报解扰码"这一种异常不重写、只记 D 行；配置位丢失、读失败与通道没锁不受影响。0 = 读到没解扰就重写。
// 两个口共用这一个值，改后要重启 GPU 设备。
#define RKG_DISP_REG_SCDC_GRACE_MS     L"ScdcGraceMs"
#define RKG_DISP_REG_HPD_FORCE_MASK    L"HpdForceMask"
// 第一个口的插拔检测开关（REG_DWORD，缺省 1）。热插拔线程起来时读一次，改后要重启 GPU 设备。
// 1 = 线程也采第一个口的 HPD，拔插报给系统、接上时重读 EDID；0 = 第一个口恒报连接、不采样，与改动前相同。
#define RKG_DISP_REG_PORT0_HOTPLUG     L"Port0Hotplug"
// 回退开关 HdmiMaxPixelKhz（REG_DWORD，像素时钟口径）。缺省 600000 = 297000 上限放开到
// HDMI 2.0 的 600 MHz；设 297000 时模式表按 297000 上限。0 或没写按缺省，其余夹到 [25000, 600000]。
#define RKG_DISP_REG_HDMI_MAX_PIXEL_KHZ L"HdmiMaxPixelKhz"
// 时序提交新接口的开关 SetTimings（REG_DWORD，缺省 1，缺省值常量 RKG_DISP_DEF_SET_TIMINGS 在 dispout_regs.h
// 末尾）。与 GpuDisplay 同处读（DriverEntry）：没写或写非 0 值且显示 DDI 已挂时挂 DxgkDdiSetTimingsFromVidPn；
// 写 0 时不挂，时序提交走 DxgkDdiCommitVidPn。取值在 DriverEntry 定下后不再读注册表，改后要重载驱动。
#define RKG_DISP_REG_SET_TIMINGS       L"SetTimings"
// 连接变化接口的开关 ConnChange（REG_DWORD，缺省 1）：与 SetTimings 同处、同时机读（DriverEntry），取值由
// RkgDispConnChangeWantedAtLoad 记下，之后不再读注册表。挂接条件是取值非 0 且 SetTimings 挂着（两路联动是本项目
// 的约束，见 DSP-MON-CCHG）；两个槽位 DxgkDdiQueryConnectionChange 与
// DxgkDdiDisplayDetectControl 一起挂或一起留空。改后要重载驱动。
#define RKG_DISP_REG_CONN_CHANGE       L"ConnChange"
#define RKG_DISP_DEF_CONN_CHANGE       1u
// 输出位深开关 DeepColor（REG_DWORD，缺省 1，缺省值常量 RKG_DISP_DEF_DEEP_COLOR 在 dispout_regs.h
// 末尾）。1 = 满足条件的口按 10 位 RGB 输出，0 = 两个口都按 8 位输出；
// 位深与码率由纯函数 RkgDispCalcDeepColor 按这个开关、显示器能力与模式一起判，点亮与换模式时取它的结果。
#define RKG_DISP_REG_DEEP_COLOR        L"DeepColor"
// 可显示分配能力的开关（REG_DWORD，缺省 1）。显示打开、vop_mmu 就绪、开关非 0 三者都成立时，DRIVERCAPS 的
// MiscCaps.DisplayableSupport 报 1（判定在纯函数 RkgDispCalcDisplayableCaps）；设 0 回到不声明可显示分配。
#define RKG_DISP_REG_DISPLAYABLE       L"Displayable"
// 显示控制器电源组件的开关 DisplayRtpm（REG_DWORD，缺省 0 = 不报告）。只有 1 生效：在视频的组件表之后接一个类型为
// DXGK_POWER_COMPONENT_OTHER 的 "Display controller" 组件，系统随后按整组运行时电源 DDI 查询与下发 F 状态；其它取值
// （含 2 与更长的值）按 0 处理，建表时写一行 W。RkgDispCreate 与其它显示开关一起读一次原值（2 不能被归一成 1），
// 改后要重启 GPU 设备。
#define RKG_DISP_REG_DISPLAY_RTPM      L"DisplayRtpm"
#define RKG_DISP_DEF_DISPLAY_RTPM      0u
// 线路格式偏好开关 WireFormat（REG_DWORD，缺省 0）。0 自动、1 只报 YCbCr 4:4:4、2 只报 YCbCr 4:2:2、
// 3 只报 YCbCr 4:2:0；只改目标模式集报给系统的那一种 YCbCr 编码（测试用），不改 EDID 能力、RGB 一组与实际的换模式写入。
#define RKG_DISP_REG_WIRE_FORMAT       L"WireFormat"
// HDR10 开关 HdrCaps（REG_DWORD，缺省值 RKG_DISP_DEF_HDR_CAPS 在 dispout_regs.h，为 1）。恰为 1 时显示能力扩展结构
// （类型 16）报 HdrARGB10ScanoutSupport，接口 2.7 及以上的档另报 Hdr10MetadataSupport，声明 HDR 的显示器另报链路
// 能力位、格式 31 的源模式与类型 19 的色度，输出色彩空间切到 G2084_P2020 时重写 AVI 并发 DRM 静态元数据信息帧；
// 注册表写 0（或 1 以外的值）时这些都不做。显示上下文建立时读一次，改后要重启 GPU 设备。开关为 1 而
// DxgkDdiSetTimingsFromVidPn 没挂（开关 SetTimings 写 0）时按 0 处理：系统只经那个入口下发 HDR 的输出色彩空间。
#define RKG_DISP_REG_HDR_CAPS          L"HdrCaps"
// 合成后缩放开关 PostComp（REG_DWORD，缺省值 RKG_DISP_DEF_POST_COMP 在 dispout_regs.h，为 0）。恰为 1 时显示能力
// 扩展结构（类型 16）报 VirtualModeSupport，并安装 DxgkDdiGetPostCompositionCaps（放大 4.0、缩小 1.0）；其它值
// 两项都不做。DDI 表在 DriverEntry 定下，所以开关在驱动加载时读一次，改后要重新加载驱动（重启 GPU 设备）。
#define RKG_DISP_REG_POST_COMP         L"PostComp"
// 拒绝路径的上板开关 FlipRejectOnce（REG_DWORD，缺省不设）。1（或其它不是 2、3 的非 0 值）时，设备启动后的第一笔
// 翻转按"段号不是 2"拒绝一次；2 时第一笔每帧翻页在写点之前按"写点拒绝"处理一次；3 时第一笔慢路径翻页在写点写入
// 并读回之后按超时处理一次（真实回写旧地址并轮询）。三支都走完整的拒绝路径（返回成功、登记编号、仍然报完成）。
// 显示上下文建立时读一次（RkgDispCreate）；热插拔线程每 1 s 重读注册表作后备（RkgDispFlipRejectOnceRefresh，注册表里的
// 值变了才换），另可经写入 Escape 0xE0F 直接设定（RkgDispFlipRejectOnceSet，gpudiag 的 flipreject 命令）：两种设定都清掉
// "已命中一次"的记录，下一笔翻页立即按新值，改后不用重启 GPU 设备。只用于复现"翻转被拒之后桌面停住"那一次。
#define RKG_DISP_REG_FLIP_REJECT_ONCE  L"FlipRejectOnce"
#define RKG_DISP_DEF_FLIP_REJECT_ONCE  0u
// FlipRejectOnce 的值与"已命中一次"的记录放在上下文里的同一个 32 位字（RKG_DISP 的 FlipRejectOnce）：bit0 = 已经命中过
// 一次，bit8 起是开关值（只保留低 24 位，实际取值 0～3）。翻页命中时用比较交换把 bit0 并上去，设定侧（写入 Escape 0xE0F
// 与每 1 s 的注册表重读）整字换成新值；两笔 Interlocked 竞争时，先写的一方作废、后写的一方生效，不会丢掉新值。
#define RKG_DISP_FLIP_REJECT_DONE      0x00000001u
#define RKG_DISP_FLIP_REJECT_VAL_SHIFT 8u
#define RKG_DISP_FLIP_REJECT_VAL_MASK  0xFFFFFF00u
#define RKG_DISP_FLIP_REJECT_PACK(v)   ((((ULONG)(v)) << RKG_DISP_FLIP_REJECT_VAL_SHIFT) & RKG_DISP_FLIP_REJECT_VAL_MASK)
#define RKG_DISP_FLIP_REJECT_VALUE(p)  (((ULONG)(p) >> RKG_DISP_FLIP_REJECT_VAL_SHIFT) & 0xFFFFFFu)
#define RKG_DISP_FLIP_REJECT_ISDONE(p) ((ULONG)(p) & RKG_DISP_FLIP_REJECT_DONE)
// 两个测试开关，都只作用于第二个口，代替"拔线"与"换一台 EDID 不同的显示器"这两种要动手的测试步骤。
// HdmiTestMask 是 REG_DWORD（位与含义见 dispout_hpd.h），热插拔线程每 1 s 重读一次，改后不用重启 GPU 设备；
// EdidTestPort1 是 REG_BINARY（128～512 字节的整块数），在每次读到端口 1 的 EDID 之后取一次，所以改后要
// 模拟一次插拔才生效。两个值都没写时驱动的行为与没有它们时逐字节相同。
#define RKG_DISP_REG_HDMI_TEST_MASK      L"HdmiTestMask"
#define RKG_DISP_REG_EDID_TEST_PORT1     L"EdidTestPort1"
// 测试开关 DispTestCommitFail（REG_DWORD，缺省 0）：CommitVidPn 每次提交以及第一个口每次上电都读一次，改后不用重启 GPU 设备。
// bit0/bit1 让第一个口/第二个口 Commit 请求的模式按失败处理，bit2/bit3 在恢复重提交时仍保持失败，bit4 让第一个口上电时请求的模式
// 按失败处理（1080p60 回落不受影响），bit5 让第一个口上电的每一次尝试都按失败处理（位在 dispout_regs.h 的
// RKG_DISP_TEST_COMMIT_FAIL_*）。没写这个值时驱动的行为与没有它时逐字节相同。
#define RKG_DISP_REG_TEST_COMMIT_FAIL    L"DispTestCommitFail"
// 翻页诊断开关（0 = 关、缺省；非 0 = 开）。开时每个翻页 DDI 调用（含拒绝路径）记一条环形，
// 类别转变另记并现场写一行；停设备时把转变表与环形尾部转储成日志。
#define RKG_DISP_REG_FLIP_TRACE        L"FlipTrace"
// 两个口的桌面窗口开关（REG_DWORD 位掩码；没写时跟着 Mpo，按池为 3，否则 0）。
// bit1（RKG_DISP_DESK_CL_VP1）= 1 时第二个口的
// 桌面绑 CLUSTER1、叠加平面改用 ESMART0 与 ESMART1；bit0（RKG_DISP_DESK_CL_VP0）= 1 时第一个口接管之后桌面
// 换到 CLUSTER2（由接管的换窗路径读）。其它位不起作用。显示上下文建立时读一次，改后要重启 GPU 设备。
// 位常量在 dispout_regs.h（图层池一侧也要用）。
#define RKG_DISP_REG_DESK_CLUSTER      L"DeskCluster"

// 没写或类型不对时按 1 走（RkgDispWantedAtLoad 的 RegVal 初值为 1）；写 0 关显示。
#define RKG_DISP_DEF_GPU_DISPLAY       1u
#define RKG_DISP_DEF_VOP2_IRQ          0u
// 缺省为 1。两个口都报进 VidPn 是扩展桌面的前提；设 0 时只报一个口。
#define RKG_DISP_DEF_HDMI1_PORT        1u
// 第三个显示目标开关 DpPort 的缺省（1 = 报告目标 2 与源 2）。设 0 时 PortMask 不含 bit2，两个 HDMI 口的行为与
// 没有第三个目标时逐项相同，用来在上板时排除第三个目标的影响。
#define RKG_DISP_DEF_DP_PORT           1u
#define RKG_DISP_DEF_HW_CURSOR         1u
#define RKG_DISP_DEF_GAMMA_LUT         1u
#define RKG_DISP_DEF_RGB_RANGE         0u
// 第一个口 SCDC 守护开关的缺省值（1 = 开，只在扰码状态为"开"时守护）。
#define RKG_DISP_DEF_PORT0_SCDC_WATCH  1u
// 点亮或换模式后的 SCDC 宽限期缺省（毫秒）。依据见 docs/display/hdmi/hdmi20-tmds/design.md：
// HDMI 2.0 第 6.1.3.1 节要求源端在开扰码后轮询 Scrambling_Status，Linux i915 的补丁按 200 ms 轮询；开发板 4K60
// 点亮后约 0.7 s 的第一次守护拍仍读到 0x21 0x00，运行中快照读到 0x01，具体锁定时间未测，而守护 1 s 一拍。宽限期
// 要覆盖两个守护节拍并留余量，取 2000 ms。
#define RKG_DISP_DEF_SCDC_GRACE_MS     2000u
#define RKG_DISP_DEF_HPD_FORCE_MASK    0u
#define RKG_DISP_DEF_PORT0_HOTPLUG     1u    // 缺省 1 = 采第一个口的 HPD
// 回退开关 HdmiMaxPixelKhz 的缺省（像素时钟 kHz）= 600000，即源端上限（HDMI 2.0 TMDS 与 VOP2 每口的
// 600 MHz）。夹取区间 [25000, 600000] 的常量定义在 dispout_calc.c 的纯函数 RkgDispCalcMaxPixelKhz 上面（那个
// 函数包含不进本头，因为本头要 ntddk.h）。
#define RKG_DISP_DEF_HDMI_MAX_PIXEL_KHZ 600000u
// 可显示分配能力开关的缺省（1 = 声明）。设 0 时能力位报 0，用户态查询类型 77 的 DisplayableSupported 回到 0。
#define RKG_DISP_DEF_DISPLAYABLE       1u
// 线路格式偏好开关的缺省（0 = 自动，两种 YCbCr 编码都按 EDID 与链路上限报）。
#define RKG_DISP_DEF_WIRE_FORMAT       0u
// 测试开关的缺省值。0 = 两个开关都不起作用，HPD 读数与显示器 SCDC 都按真实值走。
// EdidTestPort1 没有"值"意义上的缺省：值没写、类型不是 REG_BINARY 或读失败都按没设处理（见 dispout_hpd.h）。
#define RKG_DISP_DEF_HDMI_TEST_MASK    0u
#define RKG_DISP_DEF_TEST_COMMIT_FAIL  0u    // 0 = 两个口的换模式都按真实结果走
// 桌面窗口开关的固定缺省（0）。0 = 两个口的桌面都在固件点的 Esmart 窗口上，行为与没有这个开关时相同。
// 注册表没写 DeskCluster 时实际取值跟着 Mpo 走（dispout_core.c 调 RkgDispCalcDeskClusterDefault）：Mpo 按池时取 3，
// 其余取这个值。
#define RKG_DISP_DEF_DESK_CLUSTER      0u

// ---- 日志前缀（字符串用英文，注释用中文） --------------------------------------------------------------
#define RKG_DISP_LOG                   "disp:"
#define RKG_DISP_LOG_IRQ               "disp.irq:"
#define RKG_DISP_LOG_CHILD             "disp.child:"
#define RKG_DISP_LOG_VIDPN             "disp.vidpn:"
#define RKG_DISP_LOG_FLIP              "disp.flip:"
#define RKG_DISP_LOG_VOP2              "disp.vop2:"
#define RKG_DISP_LOG_POST              "disp.post:"
#define RKG_DISP_LOG_CURSOR            "disp.cursor:"
#define RKG_DISP_LOG_COLOR             "disp.color:"
#define RKG_DISP_LOG_EDID              "disp.edid:"
#define RKG_DISP_LOG_DDC               "disp.ddc:"
#define RKG_DISP_LOG_PHY               "disp.phy:"
#define RKG_DISP_LOG_HDMI              "disp.hdmi:"
#define RKG_DISP_LOG_HPD               "disp.hpd:"
#define RKG_DISP_LOG_MODE              "disp.mode:"
// 每口的就绪结论（与 Escape 0xE0E 的字段一一对应）：docs/display/monitors/hotplug/reference.md 的"结论行"。
#define RKG_DISP_LOG_PORT              "disp.port:"
// 连接变化队列的行（入队、取走、探测控制、拒绝）：docs/display/monitors/connector-change/reference.md 的日志表。
#define RKG_DISP_LOG_CCHG              "disp.cchg:"
// 可变刷新率的链路能力、帧长引擎与呈现时长。
#define RKG_DISP_LOG_VRR               "disp.vrr:"
// 周期帧通知：建与毁、行标志 1 的使能、帧开始所在的行。
#define RKG_DISP_LOG_PFN               "disp.pfn:"

// 成员类型与子状态结构（只由本文件包含）
#define RKG_DISPOUT_INSIDE 1
#include "dispout_state.h"

struct _RKG_DISP {
  // ---- 开关缓存与端口掩码 ----
  ULONG GpuDisplay;            // Parameters\GpuDisplay
  ULONG Vop2Irq;               // Parameters\Vop2Irq
  ULONG Hdmi1Port;             // Parameters\Hdmi1Port
  ULONG HwCursor;              // Parameters\HwCursor
  ULONG Port0PowerOff;         // Parameters\Port0PowerOff
  ULONG FirstPortModeset;      // Parameters\FirstPortModeset
  ULONG GammaLut;              // Parameters\GammaLut（0 = 不装表）
  // Parameters\RgbRange（0 = 自动、1 = 强制有限、2 = 强制全范围）。RgbRangeRead = 1 表示 Start 读过了；
  // 读法与 FirstPortModeset 相同，值只在 StartDevice 之后生效。
  ULONG RgbRange;
  ULONG RgbRangeRead;
  // Parameters\HdmiMaxPixelKhz（像素时钟口径的回退开关，夹到 [25000, 600000]，0 或没写按缺省）。
  // RkgDispCreate 与其它显示开关一起读一次，两个口的模式表上限与链路计划的开关上限都取它。
  ULONG HdmiMaxPixelKhz;
  // Parameters\Port0ScdcWatch（第一个口 SCDC 守护开关，缺省 1）。RkgDispCreate 与其它显示开关一起读一次。
  // 只在第一个口的扰码状态为"开"时放行热插拔线程经 I2CM 读写显示器的 SCDC，不写控制器其它偏移；改后要重启 GPU 设备。
  ULONG Port0ScdcWatch;
  // Parameters\ScdcGraceMs（点亮或换模式后的 SCDC 宽限期，毫秒，缺省 2000，0 = 读到没解扰就重写）。
  // 两个口共用：宽限期内只有"0x21 还没报解扰"不重写、只记 D 行；配置位丢失与其它异常照旧。RkgDispCreate 读一次，
  // 改后要重启 GPU 设备。宽限期的起算与是否仍在窗口内由纯函数 RkgDispCalcScdcGraceStart 与
  // RkgDispCalcScdcGraceActive 判，守护线程只记时刻。
  ULONG ScdcGraceMs;
  // Parameters\DeepColor（输出位深开关，缺省 1）。RkgDispCreate 与其它显示开关一起读一次；
  // 点亮与换模式按策略纯函数 RkgDispCalcDeepColor 取位深与码率，改后要重启 GPU 设备。
  ULONG DeepColor;
  // Parameters\Displayable（可显示分配能力开关，缺省 1）。RkgDispCreate 与其它显示开关一起读一次；
  // RkgQaiDriverCaps 按 RkgDispCalcDisplayableCaps（显示开、vop_mmu 就绪、本开关非 0）填 MiscCaps.DisplayableSupport，
  // 改后要重启 GPU 设备。
  ULONG Displayable;
  // Parameters\HpdForceMask：只影响 0xE03，0xE03 每次查询时重读（改后不用重启设备）。两个查询并发时用
  // InterlockedExchange 换值，只有换出旧值的那一个记"取值变化"的日志。
  volatile LONG HpdForceMask;
  // Parameters\DpPort（第三个显示目标开关，缺省 1）。RkgDispCreate 与其它显示开关一起读一次，改后要重启 GPU 设备。
  // 1 = 报告目标 2（DP）与源 2；0 = 与没有第三个目标时逐项相同。PortMask 的 bit2 按它置位。
  ULONG DpPort;
  ULONG PortMask;              // bit0 第一个口，bit1 第二个口，bit2 DP 目标（RKG_DISP_TGT_BIT_DP）

  // ---- 寄存器映射 ----
  volatile ULONG *Vop2;        // VOP2 主窗 0xFDD90000 / 0x4200
  ULONG Vop2Len;
  // Gamma 查找表窗口 0xFDD95000 / 0x1000。新表从 _CRS 第 7 块映射，6 块表与旧表按固定地址自映射；
  // 映射失败时保持 NULL，颜色功能关闭，显示其余部分不受影响。
  volatile ULONG *Gamma;
  ULONG GammaLen;
  volatile ULONG *Hdmi[RKG_DISP_PORT_COUNT];  // 每口 HDMI 控制器窗；NULL = 未映射
  volatile ULONG *Phy[RKG_DISP_PORT_COUNT];   // 每口 PHY 窗；NULL = 未映射
  volatile ULONG *Grf;          // VO0_GRF/VO1_GRF 页（按需）；NULL = 未映射
  ULONG GrfLen;
  volatile ULONG *Cru;          // CRU 0xFD7C0000（建立显示上下文时映射一页）；NULL = 未映射
  ULONG CruLen;

  // ---- 互斥锁：只在 PASSIVE 下用；持锁时不拿 GPU 的 CtlLock ----
  KMUTEX Lock;
  // 每口一条 HDMI 2.0 链路记录（扰码状态、字符率与 SCDC 的最后读数）。初值在 RkgDispCreate 里给：
  // 两个口都是"关"、SCRAMB_CONFIG0 没写过；第一个口的初值按接管快照的像素时钟填"开"或"关"
  // （RkgDispCalcLinkStateFromSnapClock 只回这两档，读回不可用回"关"）。判定用的几格（状态、两个率、1/40、
  // 扰码最后写值）在链路设置与关输出里写，都在 Disp->Lock 内；读数那几格不带锁，见上面的 RKG_DISP_LINK 注释。
  // 判定格里唯一一处不带锁的写在停止设备的整组写回那一路：它的入口要求调用方不得持 Disp->Lock，写回末尾按
  // 快照时钟调链路设置。这一路安全是因为热插拔线程与 10 秒重写回线程都排在写回这一步之前收掉
  // （RkgDispCalcStopNext 钉住顺序，主机单测 test/hosttest_disp.c 逐格核对），这时本口没有别的写入方；换模式失败与重写回照旧在锁里调。
  RKG_DISP_LINK Link[RKG_DISP_PORT_COUNT];

  // ---- 源与目标 ----
  RKG_DISP_SOURCE Src[RKG_DISP_SRC_COUNT];
  RKG_DISP_TARGET Tgt[RKG_DISP_TGT_COUNT];
  // 每口的容器 ID，取 DxgkDdiGetChildContainerId 收到的系统缺省值，经回调对象的状态消息与查询应答
  // 转发给音频驱动。Valid = 0 时全 0（未取得）。写在 GPU 设备启动完成之后、系统的子设备查询里，都在 PASSIVE；
  // 读在 Disp->Lock 内（音频状态快照），写也在这把锁里。
  ULONG ContainerIdValid[RKG_DISP_TGT_COUNT];
  GUID  ContainerId[RKG_DISP_TGT_COUNT];

  // ---- 所属的 GPU 设备（追加在结构体末尾） ----
  // RkgDispCreate 填，之后只读。PASSIVE 一侧的写组要经 RkgDxgkSynchronize（DxgkCbSynchronizeExecution）与 DIRQL 的
  // 翻页串行，回调表在设备上；只拿到 Disp 的函数经它取设备。
  PGPU_DEVICE           Owner;

  // ---- 源可见性（追加在结构体末尾） ----
  // SrcHidden[源] = 1：这个源不可见（系统调了 SetVidPnSourceVisibility(Visible = FALSE)，或设备启动、回到 D0 时驱动按
  // WDK 自己置的），接着这个源的口的全部硬件平面关着
  // [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-vidpn-presentation.md:20、
  // plug-and-play--pnp--start-and-stop-cases.md:61]。关着期间翻页仍然把地址与整张窗口表写进影子寄存器，只是窗口的
  // 使能位写 0（RkgDispCalcWinTableHide），叠加平面与光标不开；Visible = TRUE 时清 0，只把桌面窗口的使能位写 1。
  // 源可见性只记这一份（提交不改它）。可见性 DDI 与 RkgDispSourcesHideRecord 写（Interlocked），翻页、绑定、光标与叠加
  // 路径读。
  volatile LONG         SrcHidden[RKG_DISP_SRC_COUNT];
  // 可见性的"记录 + 关开平面"整段串行：可见性 DDI 从改 SrcHidden 到按新值关开平面持它，RkgDispSourcesHideApply 从取样
  // SrcHidden 到关完平面持它。回 D0 推迟的点亮在工作项里关平面，与系统的 SetVidPnSourceVisibility(TRUE) 可以同时到达，
  // 不串行时"取样仍隐藏 → DDI 打开 → 工作项关掉"会让这个源一直黑。锁序：先 VisLock，后 Disp->Lock；持 Disp->Lock 时不拿它。
  RKG_LOCK              VisLock;

  // ---- 硬件翻转队列：每源每层的翻页日志、中断目标与计数（追加在结构体末尾） ----
  // 一层的状态见 RKG_DISP_HWFQ_LAYER。系统在某层第一次翻页之前给出日志环形（SetFlipQueueLogBuffer，PASSIVE），
  // 也可以在没有未完成的请求时释放、之后再给新的。日志条目由生效记账在中断同步里或 ISR 里写
  // （dispout_hwfq.c 的 RkgDispHwfqLogRetire）：先写编号与时刻，再换下标，读侧看到新下标时条目已经可见。
  // 中断目标由 SetInterruptTargetPresentId 在中断同步里改：UINT64_MAX 表示此后不要中断，0 表示每个垂直同步都要。
  // 声明结果不在这里另存一份：它由 qai.c 每次 DRIVERCAPS 按判定重算，显示一侧经 Owner 读 Dev->Hwfq.Declared，
  // 免得两处不一致。队列的项由第 3 版入口的实现另加。
  RKG_DISP_HWFQ         Hwfq;

  // ---- 可变刷新率的帧长引擎（追加在结构体末尾） ----
  // 每口一份（RKG_DISP_VRR_PORT），下标 = 目标号（0、1 两个 HDMI 口，2 = DP）；初值由 RkgDispVrrInit 在 RkgDispCreate
  // 里给：模式 NOMINAL、"过期"位 1。时序与最长帧在提交模式成功之后由 RkgDispVrrNoteTiming 记下（dispout_vidpn.c），
  // 扫描期间的写只有 RkgDispVrrWriteVtotal 一处（dispout_vrr.c）。
  RKG_DISP_VRR_PORT     Vrr[RKG_DISP_VRR_TARGETS];

  // ---- 周期帧通知（追加在结构体末尾） ----
  // 12 项的预分配表、每口的帧开始行与"待报"位；初值由 RkgDispPfnInit 在 RkgDispCreate 里给（表全空、
  // 帧开始行未读到），停设备时由 RkgDispPfnMask 撤掉行标志 1 的使能、由 RkgDispPfnDestroy 清表与工作项。
  RKG_DISP_PFN          Pfn;

  // ---- 子状态（类型在 dispout_state.h，按层排：L1 硬件原语 → L2 服务 → L3 状态机 → L4 DDI 前端）----
  RKG_DISP_VOP2IO_ST     Vop2Io;      // L1 VOP2 寄存器访问
  RKG_DISP_DESK_ST       Desk;        // L1 桌面窗口
  RKG_DISP_COLOR_ST      Color;       // L1 Gamma 查找表与 3D 查找表（CTM）的执行层状态与计数
  RKG_DISP_INFOFRAME_ST  InfoFrame;   // L1 HDMI 信息帧
  RKG_DISP_DDC_ST        Ddc;         // L1 DDC
  RKG_DISP_IRQ_ST        Irq;         // L2 中断
  RKG_DISP_PWR_ST        Pwr;         // L2 显示控制器电源组件
  RKG_DISP_RESET_ST      Reset;       // L2 显示引擎复位与 TDR 期间的显示保持
  RKG_DISP_MON_ST        Mon;         // L2 显示器电源
  RKG_DISP_POST_ST       Post;        // L2 固件与 POST
  RKG_DISP_BS_ST         Bs;          // L2 蓝屏
  RKG_DISP_WB_ST         Wb;          // L2 画面回读（Escape 0xE10）的取帧缓冲
  RKG_DISP_HPD_ST        Hpd;         // L3 热插拔线程
  RKG_DISP_CONNCHG_ST    ConnChg;     // L3 连接变化队列（连接变化模型）
  RKG_DISP_PORT0_ST      Port0;       // L3 第一个口
  RKG_DISP_PORT0DISC_ST  Port0Disc;   // L3 第一个口上电失败后的延迟子设备断开上报
  RKG_DISP_PORT1_ST      Port1;       // L3 第二个口
  RKG_DISP_DPTGT_ST      DpTgt;       // L3 目标 2（DP 输出）
  RKG_DISP_LIGHTUP_ST    LightUp;     // L3 点亮序列的上下文
  RKG_DISP_RECOVER_ST    Recover;     // L3 提交失败之后的恢复
  RKG_DISP_TEST_ST       Test;        // L3 测试开关
  RKG_DISP_OUTPUT_ST     Output;      // L3 每口输出
  RKG_DISP_SETTIMING_ST  SetTiming;   // L3 SetTimingsFromVidPn
  RKG_DISP_FLIP_ST       Flip;        // L4 翻页
  RKG_DISP_PLANE_ST      Plane;       // L4 多平面叠加
  RKG_DISP_PLANEDIAG_ST  PlaneDiag;   // L4 多平面叠加的诊断
  RKG_DISP_POINTER_ST    Pointer;     // L4 硬件光标
  RKG_DISP_PRESENT_ST    Present;     // L4 DxgkDdiPresent 的分类与 GPU 拷贝路线计数
};

// ---- 编译期核对（值来自 dispout_regs.h） -------------------------------------------------------------
C_ASSERT(RKG_DISP_MST_OFF_PORT0 == 0x1C14u);
C_ASSERT(RKG_DISP_MST_OFF_PORT1 == 0x1814u);
C_ASSERT(RKG_DISP_CFG_DONE_VP2 == 0x00048004u);
C_ASSERT(RKG_DISP_CFG_DONE_VP1 == 0x00028002u);
C_ASSERT(sizeof(RKG_DISP_PORT_HW) == 72u);

// ---- dispout_port0.c -----------------------------------------------------------
// 第一个口输出状态的两个字段（Port0LeftOff、Port0VpStandby）只经 RkgDispPort0OutSet 写；其余文件只用
// InterlockedCompareExchange(&…, 0, 0) 读。kshim 用例 dispext-port0-single-writer 扫 driver\ 的源文件核对这一点。
#define RKG_DISP_PORT0_KEEP (-1)   // 不改这一项
// 写第一个口的两个输出状态字段：LeftOff、VpStandby 取 RKG_DISP_PORT0_KEEP 时不改那一项，否则用 InterlockedExchange
// 原样写入（不归一取值）；两项都写时先写 LeftOff、后写 VpStandby。任意 IRQL；不取锁、不写日志（各调用点原有的日志
// 已打出取值）；Disp 为 NULL 时不做事。调用方是 10 个函数：RkgDispStart（dispout_core.c）、RkgDispHdptxDisable
// （dispout_hdptx.c）、RkgDispModeRestoreBody、RkgDispModeOffLocked、RkgDispPort0TryModeLocked、RkgDispPortPower
// （dispout_mode.c）、RkgDispResumeRun（dispout_resume.c）、RkgDispVpStandby、RkgDispVpLightUp、RkgDispVpWake
// （dispout_vop2.c）。
VOID RkgDispPort0OutSet(_Inout_opt_ PRKG_DISP Disp, _In_ LONG LeftOff, _In_ LONG VpStandby);
// 当前实际在扫描出帧（会产生垂直同步）的目标位图（bit0 端口 0、bit1 端口 1、bit2 目标 2）。
// 定义在 dispout_port0.c，经纯函数 RkgDispCalcReadyMask 计算；中断确认、垂直同步代报与全部翻页路径共用这一入口。
uint32_t RkgDispReadyMask(_In_opt_ PRKG_DISP Disp);

// ---- dispout_core.c ------------------------------------------------------------
// Create/Destroy：读 GpuDisplay、Vop2Irq，任一为 1 时建上下文并自映射 VOP2；失败只降级（Disp = NULL）。
NTSTATUS RkgDispCreate(_Inout_ PGPU_DEVICE Dev);
VOID RkgDispDestroy(_Inout_ PGPU_DEVICE Dev);
// StartDevice（device.c）交给显示侧的资源与开关，都在 RkgDispCreate 之前调、由同一个 StartDevice 的 RkgDispCreate 读：
//   * RkgDispIrqResource：第 4 个中断资源（VOP2，GSIV 188）在 GpuParseResources 里交到显示侧记一行资源信息；这一路中断
//     不进 Irq[]，RK3588GPU_IRQ_COUNT 保持 3。Dev 或 Trans 为空、或不是中断资源时什么都不做。
//   * RkgDispSetParams：显示开关由 GpuReadStartParams 读一次后交过来（RkgDispCreate 不自己读注册表）。
//   * RkgDispSetWinResources：六块显示窗口（VOP2、HDMI0、HDMI1、PHY0、PHY1、Gamma）取自 GPU0 _CRS 时交过来，第 7 块
//     内存是 Gamma 窗口；旧表传 UseResource = 0（Pa、Len 可为空），显示侧自映射。
//   * RkgDispSetDpWindow：目标 2 的 DP0 控制器寄存器窗口（0xFDE50000/0x4000）的识别结果，RkgDispCreate 据此映射并交给
//     DP 控制器；_CRS 里没有这一块时显示侧仍然建立上下文，目标 2 保持断开。每次整份覆盖。
VOID RkgDispIrqResource(_In_opt_ PGPU_DEVICE Dev, _In_opt_ PCM_PARTIAL_RESOURCE_DESCRIPTOR Trans);
VOID RkgDispSetParams(_In_ ULONG GpuDisplay, _In_ ULONG Vop2Irq);
VOID RkgDispSetWinResources(_In_ ULONG UseResource, _In_ ULONG GammaFromRes,
                            _In_reads_opt_(RKG_DISP_RES_WIN_TOTAL) const uint64_t *Pa,
                            _In_reads_opt_(RKG_DISP_RES_WIN_TOTAL) const uint32_t *Len);
VOID RkgDispSetDpWindow(_In_ const RKG_DISP_DP_WIN *Win);
// Parameters 下 REG_DWORD 开关的读取（显示模块各文件共用）：RkgDispReadParam 只读原值、回状态码、不写日志；
// RkgDispReadSwitchKind 按 RKG_DISP_SW_KIND_* 换算，GpuDisplay = 0 时不读，读失败（值存在而读不出）写一行 W。PASSIVE。
NTSTATUS RkgDispReadParam(_In_ PCWSTR Name, _Out_ PULONG Val);
ULONG RkgDispReadSwitchKind(_In_ ULONG GpuDisplay, _In_ PCWSTR Name, _In_ ULONG Kind, _In_ ULONG Default,
                            _Out_ PULONG FromRegistry);
// 读一次 Parameters\DispTestCommitFail 并返回原值（未配置或读失败时返回 0）。CommitVidPn 与第一个口上电共用，值变化时写一行 I，
// 读失败按失败码去重写 W 并累加计数。PASSIVE。
ULONG RkgDispReadTestCommitFail(_Inout_ PRKG_DISP Disp);
// 运行中重读两个注入开关：VopMmuFaultTest 在每次尝试注入之前（dispout_core.c 的 RkgDispFaultTestTry），
// FlipRejectOnce 由热插拔线程每 1 s 一次（注册表里的值变了才换掉上下文里的值，作 0xE0F 的后备）。返回这一次从注册表
// 读到的原值；值变了清掉"已注入一次"的记录并写一行 I。PASSIVE。
ULONG RkgDispFaultTestSwitchRefresh(_Inout_ PRKG_DISP Disp);
ULONG RkgDispFlipRejectOnceRefresh(_Inout_ PRKG_DISP Disp);
// 写入 Escape 0xE0F 的设定动作（dispout_core.c）：把 FlipRejectOnce 换成 Value 并清掉"已命中一次"的记录，下一笔翻页
// 立即按新值，不必等每 1 s 的重读，也不必重启 GPU 设备。值与已命中位同一个字一次换掉；0 = 关掉注入。返回存下的值。
// PASSIVE。Disp == NULL 时返回 0、什么都不做。
ULONG RkgDispFlipRejectOnceSet(_Inout_ PRKG_DISP Disp, _In_ ULONG Value);
// 上板开关 FlipRejectOnce 的注入判定与"只命中一次"（dispout_flip.c）。任意 IRQL，不拿锁；测试直接调用它核对经
// 0xE0F 设定之后下一笔翻页的行为。Path 取 RKG_DISP_FLIP_PATH_*。
BOOLEAN RkgDispFlipInjectHit(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port, _In_ uint32_t Path,
                             _In_ uint32_t Shadow, _In_ uint32_t Issued, _In_ BOOLEAN Table, _In_ uint32_t CurLayout);
// 报给 StartDevice 的源数与子设备数；Disp == NULL 时返回 0、0。
VOID RkgDispCounts(_In_ PGPU_DEVICE Dev, _Out_ ULONG *Sources, _Out_ ULONG *Children);

// 返回启动设备时向 dxgkrnl 报告的显示源个数。任意 IRQL，不持锁。返回值为 0～RKG_DISP_SRC_COUNT。
FORCEINLINE ULONG
RkgDispSourceCount (_In_opt_ const RKG_DISP *Disp)
{
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    return 0u;
  }
  return (ULONG)RkgDispCalcSourceCount(Disp->PortMask, RkgDispCalcScanAddrUsable(Disp->Post.FwScanPa));
}

// 判断目标号是否已向 dxgkrnl 报告（与 QueryChildRelations 同源）。任意 IRQL，不持锁。返回 TRUE 表示已报告。
FORCEINLINE BOOLEAN
RkgDispTargetValid (_In_opt_ const RKG_DISP *Disp, _In_ ULONG Target)
{
  if (Disp == NULL || Disp->GpuDisplay == 0) {
    return FALSE;
  }
  return (RkgDispCalcChildUidValid(Disp->PortMask, Target) != 0u) ? TRUE : FALSE;
}

// 判断第一个口当前是否处于不出帧状态（显示器电源关停、上电失败关输出或 VP2 待机/无像素时钟三者任一非 0）。
// 经纯函数 RkgDispCalcPort0NotScanning 计算；任意 IRQL，不持锁。返回 TRUE 表示端口 0 当前不出帧。
FORCEINLINE BOOLEAN
RkgDispPort0NotScanning (_In_opt_ PRKG_DISP Disp)
{
  if (Disp == NULL) {
    return TRUE;
  }
  return (RkgDispCalcPort0NotScanning((uint32_t)Disp->Mon.PortPowerOff[RKG_DISP_PORT0],
                                      (uint32_t)InterlockedCompareExchange(&Disp->Port0.Port0LeftOff, 0, 0),
                                      (uint32_t)InterlockedCompareExchange(&Disp->Port0.Port0VpStandby, 0, 0)) != 0u)
             ? TRUE
             : FALSE;
}
// Start/Stop：接管读、停机交回；幂等。由 RkgDispCreate/RkgDispDestroy 在映射 VOP2 之后、
// 屏蔽中断与解映射之前调，因此 StartDevice、StopDevice、RemoveDevice 三条路径都覆盖。
NTSTATUS RkgDispStart(_Inout_ PGPU_DEVICE Dev);
VOID RkgDispStop(_Inout_ PGPU_DEVICE Dev);
// 扫描地址的三道防线（对应 BUGCHECK 0x1A 的 0x1233/0x40001：VP2 待机热重载之后读回的 ESMART2 MST 可能是旧 VOP 光圈的
// IOVA，也就是 Windows 管的一块 RAM；停机清黑按 FwScanPa 映射并清零 31.6 MiB，踩到未锁定的系统页）。RkgDispStart 的
// 地址选择就是 RkgDispScanAddrTake：回执的 PhysicAddress → 易失记录 → 读回的 ESMART2 MST，每个候选都要过
// RkgDispPaRamCheck；全不满足时不接管（FwScanPa 留 0）。PASSIVE（查物理内存表与配置管理器都要 PASSIVE）。
#define RKG_DISP_RAM_NO_OVERLAP 0u   // 与物理内存表里的段都不重叠：可以映射、可以接管
#define RKG_DISP_RAM_OVERLAPS   1u   // 与某段 Windows 管的物理内存有任意字节重叠：绝不能映射、不能接管
#define RKG_DISP_RAM_UNKNOWN    2u   // 物理内存表取不到（或不在 PASSIVE）：保守按重叠处理，不盲信
// [Pa, Pa+Bytes) 与 Windows 管的物理内存有没有重叠。命中时 *HitBase/*HitLen 给出命中的那一段（没命中都写 0，两个出参
// 都可以为 NULL）。MmGetPhysicalMemoryRanges 的表用 ExFreePool 释放；取不到时写一次 W 并回 UNKNOWN。
uint32_t RkgDispPaRamCheck(uint64_t Pa, uint64_t Bytes, uint64_t *HitBase, uint64_t *HitLen);
// RkgDispScanAddrTake 的结论。Source 为 STORED 时 Record 是这次用到的记录（含与地址配对的几何），RkgDispStart 据此把
// 接管几何固化成那一组；Save 为 1 表示易失记录里原本没有，调用方在几何确定之后调 RkgDispScanRecordSave。
typedef struct _RKG_DISP_SCAN_TAKE {
  uint64_t           Pa;       // 采用的扫描地址；0 = 没有接管
  uint32_t           Source;   // RKG_DISP_SCAN_SRC_*（dispout_calc.h）
  uint32_t           Save;     // 1 = 首次确定，应当写进易失记录
  RKG_DISP_FWSCAN_REC Record;  // 这次用到的易失记录；Have 为 0 = 没有记录
} RKG_DISP_SCAN_TAKE, *PRKG_DISP_SCAN_TAKE;
// 选一个不与 Windows 管的物理内存重叠的扫描地址，写 Disp->Post.FwScanPa 与源 0 的 PendingPa/ScanPa；都不满足时 FwScanPa
// 留 0 并写清候选、命中的 RAM 段与拒绝原因，返回 STATUS_UNSUCCESSFUL（调用方只跳过第一个口的接管，第二个口、热插拔
// 线程与音频状态照常）。Mst 是调用方读回的 ESMART2 MST，Standby 只用于日志。PASSIVE。
NTSTATUS RkgDispScanAddrTake(_Inout_ PGPU_DEVICE Dev, uint64_t Mst, ULONG Standby, _Out_ PRKG_DISP_SCAN_TAKE Out);
// 易失记录（REG_BINARY，值名 RKG_DISP_FWSCAN_STORE_VALUE，格式与兼容规则见 dispout_calc.h 的 RKG_DISP_FWSCAN_REC）：
// 子键沿用 vopmmu 交还记录的那个易失子键（RKG_VOPMMU_HANDBACK_STORE_SUB），不新增键、不动 Last 值。整机重启消失，
// 要跨的是驱动映像重载。读不到存储（子键打不开、值不在、格式不对）时用同一映像、同一设备对象的内存副本兜底；写失败
// 只记一次 W，不影响主流程。两个都是 PASSIVE。
#define RKG_DISP_FWSCAN_STORE_VALUE L"FirmwareScan"
VOID RkgDispScanRecordSave(_Inout_ PGPU_DEVICE Dev, uint64_t Pa, uint32_t Width, uint32_t Height, uint32_t Pitch,
                           uint32_t ColorFormat);
uint32_t RkgDispScanRecordLoad(_Inout_ PGPU_DEVICE Dev, _Out_ PRKG_DISP_FWSCAN_REC Out);
// 只把端口 0 的扫描地址换成 FwScanPa（经 RkgDispSwitchScanBase 写 MST 与 CFG_DONE），不动时序与源记录。
// 停设备的交还与 Commit 的"目标 0 离开拓扑"共用。*OldPa 是写前读回；返回 STATUS_SUCCESS 且 *OldPa == FwScanPa 表示
// 本来就是、没写；STATUS_DEVICE_NOT_READY = 没接管或没有映射，一笔不写、*OldPa 为 0；其余失败同 SwitchScanBase。PASSIVE。
NTSTATUS RkgDispPort0ScanToFw(_Inout_ PRKG_DISP Disp, _Out_ ULONG64 *OldPa, _Out_ BOOLEAN *RollbackOk);
// DriverEntry 用：读服务键 Parameters\GpuDisplay（不打开适配器）；为 1 时挂显示 DDI。
// 先看本次开机的 SystemStartOptions 有没有 RKG_DISP_BOOT_MARKER，有就按 1 走（RkgDispCalcSwitchAtLoad）。
// 结果记在 dispout_core.c，本次加载内的每次 StartDevice 都经 RkgDispGpuDisplayAtLoad 取它，不再读注册表。
BOOLEAN RkgDispWantedAtLoad(_In_ PCUNICODE_STRING RegistryPath);
ULONG RkgDispGpuDisplayAtLoad(VOID);
// DriverEntry 读 Parameters\SetTimings 并返回开关值（0 或 1）：没写时取缺省 RKG_DISP_DEF_SET_TIMINGS，写了时
// 非 0 记 1（RkgDispCalcDisplaySwitch），读失败写一行 W 并取缺省。*FromRegistry = 1 表示值写在注册表里。
// 结果记在 dispout_core.c，本次加载内都经 RkgDispSetTimingsAtLoad 取它，不再读注册表：DDI 表在 DriverEntry
// 定下，挂接、模式表与能力应答因此用同一个值。挂与不挂各一行的启动日志由 ddi.c 写。
ULONG RkgDispSetTimingsWantedAtLoad(_In_ PCUNICODE_STRING RegistryPath, _Out_ PULONG FromRegistry);
// DriverEntry 记下的 SetTimings 取值（0 或 1）。DriverEntry 之后只读，任意 IRQL。
ULONG RkgDispSetTimingsAtLoad(VOID);
// 模式表、目标模式集与类型 19 的应答（driver/qai.c）取的 SetTimings：就是 RkgDispSetTimingsAtLoad 的值。非 0 时
// 目标模式集报 4:2:0 的位，并把只支持 4:2:0 的模式收进模式表。定义在 dispout_vidpn.c。
ULONG RkgDispVidpnSetTimings(_In_ PRKG_DISP Disp);
// 把 dispout_vidpn.c 里"同一原因只写第一次、之后只计数"的文件级记录清零。RkgDispCreate 建显示上下文时调一次：
// GPU 设备停止后再启动（驱动不卸载）时这些记录还留着上一次的值，不清零的话新一轮日志里看不到原因行。PASSIVE。
VOID RkgDispVidpnLogOnceReset(VOID);

// ---- dispout_post.c ---------------------------------------------------------------------
// RkgDispStart 先调 Acquire 取回执，读完接管寄存器后再调 TakeoverMode 选源 0 的初始模式。
// Acquire 只存回执与返回码；TakeoverMode 在回执可用时用回执，否则用 FwScanPa 与 VP2 时序组回退。PASSIVE。
VOID RkgDispPostAcquire(_Inout_ PGPU_DEVICE Dev);
VOID RkgDispPostTakeoverMode(_Inout_ PGPU_DEVICE Dev);
// 停机交回第 3 步：把固件帧缓冲清成黑（按行距与高度映射一次、逐行写宽 × 4 字节 0）。PASSIVE。映射之前先核
// FwScanPa 与 Clear->Bytes 是否落在 Windows 管的物理内存里（RkgDispPaRamCheck）：重叠或查不到物理内存表时一笔都不写、
// 回 FALSE，由调用方走已有的失败路径（系统随后调 StopDevice）。也对主机用例直接开放，便于核对这条拒绝。
BOOLEAN RkgDispPostClearFw(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_POST_CLEAN *Clear);
// DxgkDdiStopDeviceAndReleasePostDisplayOwnership 的本体。PASSIVE。写回 FwScanPa（经 RkgDispStop 的唯一
// 写点）后把固件帧缓冲的信息填进 DisplayInfo；本体不停设备，成功返回之后由 L4 外壳（device.c 的
// RkgDispStopDeviceAndReleasePostDisplayOwnership）停设备。任一步不能确认时回错误，系统会改调 StopDevice。
// 先按 RkgDispCalcPostKeep（dispout_calc.h）选保留哪个口——两个口都亮时不接受交回；只有一个口亮时，
// 入参目标能原样保留就保留它，否则改选第一个口。入参目标没接显示器时返回 STATUS_NOT_SUPPORTED，两个口都不能用时
// 返回 STATUS_UNSUCCESSFUL。回报的 TargetId 与真正保留的口一致。
NTSTATUS RkgDispPostStopAndRelease(_Inout_ PGPU_DEVICE Dev, _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
                                  _Out_ PDXGK_DISPLAY_INFORMATION DisplayInfo);
// DxgkDdiSystemDisplayEnable/Write 的本体。任意 IRQL、非分页；不拿锁、不分配、不写日志。
// Enable 核对 PASSIVE 路径备好的蓝屏缓冲存在、主目标模式装得下，再把各口窗口切到这块缓冲；Write 只用锁存值逐行
// CPU 拷贝，先裁到缓冲之内。目标 2（DP）点亮时按 CLUSTER0 的线性整表与 VP0 的 CFG_DONE 切窗口，不发 AUX、不调 PHY。
NTSTATUS RkgDispPostSystemDisplayEnable(_Inout_ PGPU_DEVICE Dev, _In_ D3DDDI_VIDEO_PRESENT_TARGET_ID TargetId,
                                        _In_ PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS Flags, _Out_ UINT *Width,
                                        _Out_ UINT *Height, _Out_ D3DDDIFORMAT *ColorFormat);
VOID RkgDispPostSystemDisplayWrite(_Inout_ PGPU_DEVICE Dev, _In_reads_bytes_(SourceHeight * SourceStride) PVOID Source,
                                   _In_ UINT SourceWidth, _In_ UINT SourceHeight, _In_ UINT SourceStride,
                                   _In_ UINT PositionX, _In_ UINT PositionY);

// ---- 显示 DDI 入口（DriverEntry 挂表） --------------------------------------------------------------------------------
// GpuDisplay = 1 时由 DriverEntry 挂到 DRIVER_INITIALIZATION_DATA。实做分散在下列文件：
// dispout_child.c（子设备）、dispout_vidpn.c（VidPn）、dispout_flip.c（翻页）、
// dispout_post.c（接管与蓝屏）与 dispout_cursor.c（光标）。
DXGKDDI_ISSUPPORTEDVIDPN RkgDispIsSupportedVidPn;
DXGKDDI_ENUMVIDPNCOFUNCMODALITY RkgDispEnumVidPnCofuncModality;
DXGKDDI_RECOMMENDFUNCTIONALVIDPN RkgDispRecommendFunctionalVidPn;
DXGKDDI_SETVIDPNSOURCEVISIBILITY RkgDispSetVidPnSourceVisibility;
DXGKDDI_COMMITVIDPN RkgDispCommitVidPn;
// 第 23 个显示 DDI，开关 SetTimings 非 0 时挂。系统经它提交时序，内部复用 RkgDispCommitVidPn 的
// 拓扑校验与换模式。不进 DDI 计数；开关为 0 时槽位为 NULL，表与改动前逐项相同。
DXGKDDI_SETTIMINGSFROMVIDPN RkgDispSetTimingsFromVidPn;
// 显示 DDI 已挂时缺省挂（不经开关）。系统在视频参数请求时给出目标与内容类型，驱动按目标记录写 AVI 的
// IT 内容位与 CN 字段；不进 DDI 计数。
DXGKDDI_SETTARGETCONTENTTYPE RkgDispSetTargetContentType;
DXGKDDI_UPDATEACTIVEVIDPNPRESENTPATH RkgDispUpdateActiveVidPnPresentPath;
DXGKDDI_QUERYVIDPNHWCAPABILITY RkgDispQueryVidPnHWCapability;
DXGKDDI_RECOMMENDMONITORMODES RkgDispRecommendMonitorModes;
// 第 17 个显示 DDI。没挂时 dxgkrnl 的缺省桩返回 STATUS_NOT_SUPPORTED，监视器建不出来，适配器启动失败
// 只在 GpuDisplay = 1 时挂；不进 DDI 计数，以日志行 disp.vidpn: link info 为证。
DXGKDDI_UPDATEMONITORLINKINFO RkgDispUpdateMonitorLinkInfo;
// 模式行为请求（判定与原因码见 dispout_calc.h 的 RkgDispCalcModeBehaviorAnswer 一节）。系统在适配器启动与翻页历史回调
// 各调一次；缺省桩返回 0xC00000BB，两处都容忍（docs/external/dxgkrnl/other.md）。两级构建都登记（槽位在 WDDM 2.1
// 的块里，不需要条件编译）；不进 DDI 计数，以日志行 disp.vidpn: mode behavior 为证。本体在 dispout_vidpn.c，
// 接在 RkgDispUpdateMonitorLinkInfo 之后。
DXGKDDI_CONTROLMODEBEHAVIOR RkgDispControlModeBehavior;
DXGKDDI_SETVIDPNSOURCEADDRESS RkgDispSetVidPnSourceAddress;
// 第 18 个显示 DDI。系统在 dwm 退出与改拓扑时用它发一次关平面翻页；没挂时包装不判空，蓝屏 0xD1。
// 只接源 0 与一个平面，本体在 dispout_flip.c，写点与 RkgDispSetVidPnSourceAddress 共用。
DXGKDDI_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay;
// 第 19 个。销毁一块在平面配置里的分配时，系统走这一版（DisableMPOPlanes），包装同样不判空，
// 没挂时蓝屏 0x3B、执行地址 0。行为与第 1 版一致：只接源 0、一个平面，写点仍是 RkgDispSetVidPnSourceAddress。
DXGKDDI_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay3;
DXGKDDI_GETSCANLINE RkgDispGetScanLine;
DXGKDDI_SETPOINTERPOSITION RkgDispSetPointerPosition;
DXGKDDI_SETPOINTERSHAPE RkgDispSetPointerShape;
DXGKDDI_SYSTEM_DISPLAY_ENABLE RkgDispSystemDisplayEnable;
DXGKDDI_SYSTEM_DISPLAY_WRITE RkgDispSystemDisplayWrite;
// 定义在 device.c（L4 外壳）：调本体 RkgDispPostStopAndRelease，成功之后停设备。
DXGKDDI_STOP_DEVICE_AND_RELEASE_POST_DISPLAY_OWNERSHIP RkgDispStopDeviceAndReleasePostDisplayOwnership;
DXGKDDI_GET_CHILD_CONTAINER_ID RkgDispGetChildContainerId;
DXGKDDI_QUERY_CHILD_RELATIONS RkgDispQueryChildRelations;
DXGKDDI_QUERY_CHILD_STATUS RkgDispQueryChildStatus;
DXGKDDI_QUERY_DEVICE_DESCRIPTOR RkgDispQueryDeviceDescriptor;

// ---- dispout_irq.c ----------------------------------------------------------------------------------------------
// 两个函数写不写寄存器用同一个判定（RkgDispCalcIrqSetup）：有显示上下文且 VOP2 已映射就写，只设 Vop2Irq 时也写。
// IrqEnable 镜像与三个 VP 的 INT_EN 只在 Disp->Lock 内改：下面四个入口都自己取这把锁（KMUTEX，同一线程可重入），
// 先改镜像，再按镜像写两个口与目标 2 的 VP0（RkgDispCalcIrqPortAct）。PASSIVE。
// 设备启动时初始化：屏蔽并清 VP0～VP3 的已知中断位与 SYS0/SYS1 的全部中断，再开 SYS0/SYS1 的总线错误位；
// 镜像置 FS_FIELD，按镜像开三个 VP。
NTSTATUS RkgDispIrqInit(_Inout_ PGPU_DEVICE Dev);
// 恢复接管时重设：屏蔽并清 VP0～VP3 与 SYS0/SYS1，再开总线错误位，按 IrqEnable 镜像开 VP2、VP1、VP0；镜像不改。
NTSTATUS RkgDispIrqRearm(_Inout_ PGPU_DEVICE Dev);
// 拆除显示上下文之前屏蔽 SYS0/SYS1 的全部位并清：ISR 拿不到上下文之后总线错误不能再把中断线留住。自己持 Disp->Lock。
VOID RkgDispIrqSysOff(_Inout_ PRKG_DISP Disp);
BOOLEAN RkgDispIsr(_Inout_ PGPU_DEVICE Dev);               // TRUE = 认领（某个 VP 的 FS_FIELD 或系统中断的总线错误）
VOID RkgDispDpc(_Inout_ PGPU_DEVICE Dev);                  // 按源的目标位图逐目标报 CRTC_VSYNC
DXGKDDI_CONTROLINTERRUPT RkgDispControlInterrupt;          // 只实做 CRTC_VSYNC，其余 NOT_IMPLEMENTED
// 第二个口的 VSYNC 开关（VP1 点亮后开、进待机前关；全局 CRTC_VSYNC 关着时只记意图）。
VOID RkgDispIrqPort1(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN Enable);
// 目标 2 的 VSYNC 开关：按"目标 2 在出帧"与镜像的全局 FS_FIELD 打开或屏蔽 VP0 的 FS_FIELD，并把镜像的
// RKG_DISP_TGT_BIT_DP 记为同一结论。只在 DPC 与源 2 的翻页里调（DISPATCH 或更低，不取 Disp->Lock），每次读一次
// VP0 的 INT_EN，状态一致时一笔不写。
VOID RkgDispIrqVp0OnDemand(_Inout_ PRKG_DISP Disp);

// ---- 周期帧通知（dispout_pfn.c） ----------------------------------------------------------------------------------
// 两个 DDI 在显示变体、开关 Parameters\PeriodicFrame = 1 时挂（只计算变体不挂：mcdm-implementation-guidelines 的
// Prohibited functions 列出这两个）。建与毁都在 Disp->Lock 内改 12 项表，返回码与原因串一一对应。
DXGKDDI_CREATEPERIODICFRAMENOTIFICATION  RkgDispCreatePeriodicFrameNotification;
DXGKDDI_DESTROYPERIODICFRAMENOTIFICATION RkgDispDestroyPeriodicFrameNotification;
// 建上下文时清表、清"帧开始行读到过"，并按硬件翻转队列的写法准备重算行号的工作项；停设备时先 RkgDispPfnMask
// 撤掉行标志 1 的使能（在清 Dev->Disp 之前），再在 ISR 与 DPC 排空之后 RkgDispPfnDestroy 清表、写计数并释放工作项。
// 三个都在 PASSIVE 调，不持 Disp->Lock（PfnMask 自己取锁）。
VOID RkgDispPfnInit(_Inout_ PRKG_DISP Disp);
VOID RkgDispPfnMask(_Inout_ PRKG_DISP Disp);
VOID RkgDispPfnDestroy(_Inout_ PRKG_DISP Disp);
// 本目标有通知时打开行标志 1：镜像置位，再按镜像写 INT_EN（RkgDispIrqApply）。调用方持 Disp->Lock，打开时视频端口
// 须已在出时序（先写比较行、再开中断）。没有通知、已经开着时不动。
VOID RkgDispPfnArm(_Inout_ PRKG_DISP Disp, _In_ ULONG Target);
// 恢复接管时按当前的帧开始行重写有通知的目标的 LINE_FLAG NUM1（S3/S4 之后寄存器可能被复位）。调用方持
// Disp->Lock，只在口就绪时写；一笔寄存器都不访问的无通知情形直接返回。
VOID RkgDispPfnRearmLines(_Inout_ PRKG_DISP Disp);
// ISR 的两个分支（DIRQL：只读寄存器、改计数与位，不写日志、不拿锁、不分配）：行标志 1 的状态位置起时记次数并置
// "待报"位；帧开始（场）分支里读当前行记本目标的 FsLine，与上次不同时置日志位与"要重算"位。
VOID RkgDispIsrPfnLine1(_Inout_ PRKG_DISP Disp, _In_ ULONG Target);
VOID RkgDispIsrPfnFrameStart(_Inout_ PRKG_DISP Disp, _In_ ULONG Target);
// DPC 里的上报（DISPATCH）：先写帧开始行的日志（第一次与变化时），再对"待报"的每个通知各报一次类型 14，最后按
// "要重算"位排一次工作项。与 CRTC_VSYNC 的开关无关：系统关着帧开始（场）中断时行标志 1 仍在上报。
VOID RkgDispPfnDpc(_Inout_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp);
// 本目标有通知时按给定的一组名义时序换算比较行（供时序写组在同一笔 CFG_DONE 里带上 NUM1）。任意 IRQL，只读表。
BOOLEAN RkgDispPfnLineForTarget(_In_ PRKG_DISP Disp, _In_ ULONG Target, _In_ uint32_t PclkKhz, _In_ uint32_t Htotal,
                                _In_ uint32_t Vnom, _Out_ uint32_t *Line);

// ---- 纯函数（dispout_calc.c，原型在 dispout_calc.h）的内核侧断言与取值 ------------------------------------------------
// 垂直同步通知的两种取值与 SDK 的中断类型同值。
C_ASSERT(RKG_DISP_VSYNC_CRTC == (uint32_t)DXGK_INTERRUPT_CRTC_VSYNC);
C_ASSERT(RKG_DISP_VSYNC_MPO2 == (uint32_t)DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2);
#if RKG_DDI_LEVEL >= 30
C_ASSERT(RKG_DISP_VSYNC_MPO3 == (uint32_t)DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3);
#endif
// 向系统报一个子设备的连接态（实现在 dispout_hpd.c）：热插拔线程与子设备电源请求共用。返回 TRUE = 回调成功；回调或
// 设备句柄不可用写 E、回调失败写 W，都带子设备号与要报的连接态。PASSIVE，不持锁。
BOOLEAN RkgDispHpdIndicate(_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _In_ ULONG Child, _In_ ULONG Reported);

// ---- 连接变化模型（docs/display/monitors/connector-change/；实现在 dispout_hpd.c） -----------------------------------
// 两个 DDI 要么都挂、要么都不挂：系统的判据是两个槽位都非空（docs/external/dxgkrnl/connection-change.md 的"系统按
// 哪一位改用驱动实现"）。挂接条件见 RKG_DISP_REG_CONN_CHANGE 与 RkgDispCalcConnChangeHook。
DXGKDDI_QUERYCONNECTIONCHANGE RkgDispQueryConnectionChange;   // PASSIVE，队列空时返回 STATUS_ALREADY_COMPLETE
DXGKDDI_DISPLAYDETECTCONTROL  RkgDispDisplayDetectControl;    // PASSIVE，开关通知与轮询
// 开关 ConnChange 的取值与挂接（实现在 dispout_core.c）：DriverEntry 读一次注册表并记下取值，ddi.c 按纯函数
// RkgDispCalcConnChangeHook 定出挂不挂再写回，RkgDispCreate 抄进 RKG_DISP 的 CchgHooked（之后只读）。
ULONG RkgDispConnChangeWantedAtLoad(_In_ PCUNICODE_STRING RegistryPath, _Out_ PULONG FromRegistry);
VOID  RkgDispConnChangeSetHooked(_In_ ULONG Hooked);
ULONG RkgDispConnChangeHooked(VOID);

// 队列条目与 SDK 的 DXGK_CONNECTION_CHANGE 的前 16 字节逐字段同偏移 [SDK: d3dkmddi.h]：编号 8 字节、
// 目标号 24 位 + 状态 4 位 + 保留 4 位合成一个 32 位字、接口类型紧随其后。位域取不到偏移，所以用接口类型的偏移
// 反过来核对那一个 32 位字的宽度与位置。SDK 的枚举名（DXGK_CONNECTION_STATUS 的 MonitorStatusConnected 一类）
// 只在 C++ 下展开，内核是 C，所以只按头文件的数值核对：0x8／0xA 与 0xC～0xE 写在这里的常量里。
C_ASSERT(sizeof(RKG_DISP_CCHG_ENTRY) == 16);
C_ASSERT(FIELD_OFFSET(RKG_DISP_CCHG_ENTRY, Id) == FIELD_OFFSET(DXGK_CONNECTION_CHANGE, ConnectionChangeId));
C_ASSERT(FIELD_OFFSET(RKG_DISP_CCHG_ENTRY, LinkTargetType) ==
         FIELD_OFFSET(DXGK_CONNECTION_CHANGE, MonitorConnect.LinkTargetType));
C_ASSERT(sizeof(((DXGK_CONNECTION_CHANGE *)0)->MonitorConnect.LinkTargetType) == sizeof(uint32_t));
C_ASSERT((uint32_t)D3DKMDT_VOT_HDMI == RKG_DISP_CCHG_VOT_HDMI);
C_ASSERT((uint32_t)D3DKMDT_VOT_DISPLAYPORT_EXTERNAL == RKG_DISP_CCHG_VOT_DP_EXTERNAL);
// SCDC 守护恢复阶梯的第二级：链路重建。一段异常里重写显示器 0x20 达 RKG_DISP_SCDC_RELINK_AFTER 次仍没恢复健康时，
// 下一次该重写的那一拍改做一次链路重建：第二个口按显示器电源关停与恢复的两张步骤表关掉、再按当前模式点亮（关扰码与
// 显示器 SCDC、关图层、撤回 VP1、PHY 复位，然后锁相环、VP 时序、控制器、扰码与显示器 SCDC、lane、图层）。
// 一段异常最多重建 RKG_DISP_SCDC_RELINK_MAX 次；用完之后只重写 0x20，直到连续健康 RKG_DISP_SCDC_RELINK_CALM_BEATS
// 拍、换模式或口被关掉才重新计数。三个数的理由见 docs/display/hdmi/hdmi20-tmds/design.md 的"恢复的阶梯"。
// 第一个口不重建：重建要写 hdmi0 的控制器与 PHY0，第一个口只重写 0x20。
#define RKG_DISP_SCDC_RELINK_AFTER        5u    // 一段异常里重写多少次仍不健康就改做重建
#define RKG_DISP_SCDC_RELINK_MAX          3u    // 一段异常最多重建几次
#define RKG_DISP_SCDC_RELINK_CALM_BEATS   60u   // 连续健康多少拍（1 拍 1 s）算这一段异常结束，重建次数清零

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DESKFLIP_IN) == 48, "desktop flip plan input");
RKGPU_W_STATIC_ASSERT(RKG_DISP_DESKFLIP_R_COUNT == 6u, "desktop flip hold reasons");

// ---- dispout_child.c -------------------------------------------------------------------
// 子设备电源请求：记 Tgt[].PowerState 后交 RkgDispPortPowerRequest。DISP 为空或开关为 0 时是空操作。
VOID RkgDispChildPower(_Inout_ PGPU_DEVICE Dev, _In_ ULONG ChildUid, _In_ DEVICE_POWER_STATE State);
// 显示器电源请求的共用入口：按端口关停（On = 0）或唤醒（On 非 0）。两个来源（RKG_DISP_PWR_SRC_CHILD 子设备电源请求、
// RKG_DISP_PWR_SRC_TIMING 时序提交的 Active 位）都调它，门槛、步骤表与失败处置只有这一份。Who 是这次请求的说明，
// 作每一行结果日志的开头（例如 "disp.child: power: uid 1 -> D3"）。可重复调：口已经在请求的状态时一笔不写。
// PASSIVE，调用方不持 Disp->Lock（关第一个口之前要在锁外收 10 秒重写回线程）。
// OutWakeFailedDisc（可空）：入口清零为 FALSE，仅当本次确因第一个口上电两次尝试均失败而关输出收口并排队延迟断开时置 TRUE；
// 调用方（时序提交路径）据此决定是否将目标 0 的 TargetState.ConnectionStatus 更新为 0xD，不做无锁事后猜测。
#define RKG_DISP_PWR_WHO_LEN  160u   // Who 的缓冲长度（两个来源的说明都装得下）
VOID RkgDispPortPowerRequest(_Inout_ PGPU_DEVICE Dev, _In_ ULONG Port, _In_ ULONG On, _In_ ULONG Source,
                             _In_ PCSTR Who, _Out_opt_ BOOLEAN *OutWakeFailedDisc);

// 原型按主题分在三个头里（只由本文件包含）：内核侧扫描与平面；模式、热插拔、电源与链路；0xE03 出参追加块与显示诊断。
#include "dispout_scan_k.h"
#include "dispout_mode_k.h"
#include "dispout_diagout.h"
