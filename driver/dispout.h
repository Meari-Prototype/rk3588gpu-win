// dispout.h：显示输出的公共头——RKG_DISP 上下文、源/目标状态、开关名与缺省值、日志前缀、跨文件原型。
// 文档：DSP-TOP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 内容：RKG_DISP 的字段组、各文件共用的原型、注册表开关与日志前缀。寄存器事实见 dispout_regs.h。
//   开关名与缺省值集中在本文件，读写与分支由各自的实现文件做。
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
  // AVI 没写成时这里不改，已生效的那一份另记在 Disp->Wire.Port[Port].ContentItc/ContentCn，下一次写 AVI 的路径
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
// 写在 Disp->Lock 里；守护的读只持 Disp->DdcLock[]，不带 Disp->Lock，所以这几项是尽力记录，读到的可能是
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

// ---- 呈现 GPU 拷贝路线的拒绝格子（RKG_DISP.PBltReasons 的下标） ------------------------------------------------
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
//（Disp->SetTimingRec），本体的 RkgDispCommitPendingApply 在取完提交前的记录之后写进 Tgt[]；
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

// 一个源最近一次翻页送来的主表面（翻页记下，RKG_DISP.MainBuf）：地址、所属提交号与分配记录（读不到记录时按提交模式）。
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

  // ---- 寄存器映射 ----
  volatile ULONG *Vop2;        // VOP2 主窗 0xFDD90000 / 0x4200
  ULONG Vop2Len;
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
  // Gamma 查找表窗口 0xFDD95000 / 0x1000。新表从 _CRS 第 7 块映射，6 块表与旧表按固定地址自映射；
  // 映射失败时保持 NULL，颜色功能关闭，显示其余部分不受影响。
  volatile ULONG *Gamma;
  ULONG GammaLen;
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
  volatile ULONG *Hdmi[RKG_DISP_PORT_COUNT];  // 每口 HDMI 控制器窗；NULL = 未映射
  volatile ULONG *Phy[RKG_DISP_PORT_COUNT];   // 每口 PHY 窗；NULL = 未映射
  volatile ULONG *Grf;          // VO0_GRF/VO1_GRF 页（按需）；NULL = 未映射
  ULONG GrfLen;
  volatile ULONG *Cru;          // CRU 0xFD7C0000（建立显示上下文时映射一页）；NULL = 未映射
  ULONG CruLen;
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

  // ---- 互斥锁：只在 PASSIVE 下用；持锁时不拿 GPU 的 CtlLock ----
  KMUTEX Lock;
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
  // 每口一把 DDC 锁，锁住本口 I2CM 的一整次传输（读 EDID、读或写显示器的 SCDC、按需读 HDCP 端口）。
  // I2CM 有三个使用者：热插拔线程读 EDID，点亮与换模式写 SCDC，诊断 Escape 按需读 HDCP 端口。锁序见本文件
  // 末尾的 DDC 一节：持 Disp->Lock 时可以拿 DdcLock，持 DdcLock 时不许拿 Disp->Lock。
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
  // 时序提交入口这一次选中的线路格式与色彩空间：在提交本体之前写成 pending，由本体的
  // RkgDispCommitPendingApply 在取完提交前记录之后写进 Tgt[]，所以同一次提交的换模式读到的就是本次的编码；
  // 提交失败时本体按提交前的记录退回，入口再把 pending 清掉。SetTimingPending 是目标位图（0 = 没有）。
  ULONG SetTimingPending;
  RKG_DISP_SET_TIMING_REC SetTimingRec[RKG_DISP_TGT_COUNT];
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
  // 停止设备把第二个口的关输出分成两段：RkgDispPort1Mute 之后置 1，第二段（RkgDispPort1OffFinish）做完置 0。
  // RkgDispStop 的关表那一步据此只关第一个口的叠加窗口与 Gamma 表：第二个口的叠加窗口、光标图层、桌面窗口与 Gamma
  // 事件都留给第二段，排在它自己的 link off 之后，与旧路径（RkgDispPort1Off 一次做完）的逐笔次序相同。
  BOOLEAN Port1OffTwoPhase;
  // 每口 DRM 静态元数据信息帧的状态（在发与否、当前帧、已写序号与同一帧重写次数）。
  RKG_DISP_DRM_STATE Drm[RKG_DISP_PORT_COUNT];
  // 每口 HDMI 厂商信息帧的状态（RKG_DISP_VSI_STATE_*）与同一状态连续重写的次数。
  // 从没进过立体的口一直是"没发"；只在写成或停成的笔真正生效后更新。清使能尝试之后读回不能证实
  // 已停时记 UNKNOWN，不把不确定的硬件说成确定没发。
  ULONG VsiState[RKG_DISP_PORT_COUNT];
  ULONG VsiRepeat[RKG_DISP_PORT_COUNT];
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

  // ---- 固件与 POST ----
  ULONG64 FwScanPa;                        // Start 只读到的 ESMART2 MST（固件帧缓冲）
  NTSTATUS AcquireStatus;                  // DxgkCbAcquirePostDisplayOwnership 返回码
  DXGK_DISPLAY_INFORMATION AcquireInfo;    // 回执原样；回退时改写为 FwScanPa + VP2 时序
  RKG_DISP_PORT0_SNAP Port0Snap;           // 第一个口快照
  RKG_DISP_TIMING_REGS Timing;             // VP2 固件时序的寄存器原文（只读）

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

  // ---- 蓝屏锁存（SystemDisplayEnable 写，SystemDisplayWrite 只读） ----
  volatile LONG BsActive;                  // 1 = 已锁存
  volatile LONG BsSource;                  // 锁存的源号
  PVOID volatile BsVa;                     // 锁存的源扫描地址的块内 CPU 指针
  ULONG BsWidth;
  ULONG BsHeight;
  ULONG BsPitch;
  ULONG BsFormat;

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

  // ---- 光标状态 ----
  RKG_DISP_CURSOR Cursor;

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

  // ---- 蓝屏：事先映射好的蓝屏缓冲 ----
  // 所有口扫同一块 PASSIVE 路径备好的蓝屏缓冲（IOVA 0x0100_0000），Enable 只把各口窗口切过去；Write 按锁存的
  // CPU 指针逐行写，只写一遍。BsOther* 字段保留为预留位，当前路径不再使用第二、第三目的地。
  // 字段由 Enable 写、Write 读，都在 DIRQL，用 Interlocked* 与屏障定序。
  volatile LONG BsOtherActive[RKG_DISP_BS_DEST_MAX - 1u];
  PVOID volatile BsOtherVa[RKG_DISP_BS_DEST_MAX - 1u];
  ULONG BsOtherWidth[RKG_DISP_BS_DEST_MAX - 1u];
  ULONG BsOtherHeight[RKG_DISP_BS_DEST_MAX - 1u];
  ULONG BsOtherPitch[RKG_DISP_BS_DEST_MAX - 1u];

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
  volatile LONG       Port0LeftOff;
  // 换模式成功时写给 ESMART2 的行距（字节），只在 Port0AppliedValid != 0 时有意义。Commit 在目标 0 离开
  // 拓扑时拿它和固件帧缓冲比；Port0Applied 只有时序，没有图层行距。与 Port0Applied 同在 Disp->Lock 里读写。
  ULONG               Port0AppliedPitch;
  // 每口最近一次的结论（下标 = 目标号）：接上、提交、绑定失败与换模式之后由 RkgDispPortReadyNote 写、Escape 0xE0E
  // 读。写入与读取都在 PASSIVE，两侧持 Disp->Lock，写侧递增 Seq 包住整份更新，读侧比较前后 Seq 相同才采用（写法见
  // RKG_DISP_PORT_READY 的说明）。
  RKG_DISP_PORT_READY Ready[RKG_DISP_PORT_COUNT];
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

  // 两个口模式表那一行日志上一次的内容（签名）与"写过没有"，按目标号。每次重建都打这一行，内容与上一次相同时降为 D，
  // 变了（含换了显示器）才打 I（系统开机后几秒内会枚举几十次，内容一字不差）。
  uint64_t            PortTableSig[RKG_DISP_TGT_COUNT];
  ULONG               PortTableLogged[RKG_DISP_TGT_COUNT];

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

  // ---- 多平面叠加的开关与两个 DDI 的计数（追加在结构体末尾） ----
  // Mpo 在显示上下文建立时读一次：0 = 不报叠加平面、每源一个平面；1 = 按每口的池；2 = 探测档，
  // 能力按池报、核对只放行单平面，两个以上平面的请求一律拒并把原因写成 "probe mode"。
  // 其余非 0 值按 1 处理（日志写原值）。改后要重启 GPU 设备。
  ULONG                 Mpo;
  // 两个 DDI 的调用计数与拒绝去重。MpoCapsCalls 每源记能力查询次数（含返回 0 个平面的那几次）；
  // MpoCheckCalls 每源记核对次数（三档都计，一次调用涉及该源记一次），探测档用它的前 8 次逐平面
  // 写日志。放行与拒绝的分计数、能力的最近一次取值在结构体末尾的结论计数一节。MpoRejectCount 按（源，字段码）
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
  // ---- 最近一次两平面翻页的拒绝（追加在结构体末尾，诊断用） ----
  // 计数仍在上面的 MpoFlipRejects；这里只留最近一次，0xE03 末尾的那一块（本文件末尾的 RKG_DISP_MPO_STATE）报"哪一个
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

  // ---- SetTimingsFromVidPn 的拒绝去重与计数（追加在结构体末尾） ----
  // 键 = 结果码 × 10 + 字段码（见 dispout.h 末尾的 RKG_DISP_SET_TIMING_*），100 个键。SetTimingRejectSeen 是
  // 4 个 32 位字（100 位）的已写位图；SetTimingRejectCount 是每个键的总次数（含写日志的那次）。同一键只在第一次
  // 写出完整原因（路径序号、目标、端口、字段与取值），之后只计数。SetTimingCalls 是调用次数，供诊断读。
  // 写在 PASSIVE 的 DDI 入口，只有这一处；不加锁（该入口系统串行调用）。
  ULONG                 SetTimingCalls;
  ULONG                 SetTimingRejectSeen[4];
  ULONG                 SetTimingRejectCount[RKG_DISP_SET_TIMING_REJECT_KEYS];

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

  // ---- 拒绝路径的上板开关（追加在结构体末尾） ----
  // Parameters\FlipRejectOnce：1（或其它不是 2、3 的非 0 值）时设备启动后的第一笔翻转按"段号不是 2"拒绝一次；
  // 2 时第一笔每帧翻页在写点之前按"写点拒绝"处理一次；3 时第一笔慢路径翻页在写点写入并读回之后按超时处理一次
  // （按原值读，缺省不设）。值与"已命中一次"的记录放在同一个 32 位字里（下面的 RKG_DISP_FLIP_REJECT_*）：翻页用比较
  // 交换把它并上已命中位，保证只命中这一笔；设定侧（写入 Escape 0xE0F 与每 1 s 的注册表重读）整字换成新值，
  // 同时清掉已命中位，两笔 Interlocked 竞争时不会丢掉新值、也不会命中两次。翻页每笔只读上下文里的字、不读注册表；
  // 改后不用重启 GPU 设备。
  volatile LONG         FlipRejectOnce;
  // 上一次从注册表读到的 FlipRejectOnce 原值（FlipRejectOnceReg）。每 1 s 的重读只在注册表里的值变了时换掉上面那个字：
  // 经 0xE0F 设定的值因此不会被注册表里的旧值盖掉，而管理员改了注册表仍然在下一次重读时生效（后备）。
  ULONG                 FlipRejectOnceReg;

  // ---- 第 3 版翻页原始参数行的计数（追加在结构体末尾） ----
  // MpoRawSeen 是显示上下文建好之后第 3 版设扫描地址的调用次数，MpoRawOffSeen 是其中没有开着的平面的次数；
  // 只用来按 dispout_mpo.h 的 RkgDispCalcMpoRawDue 限次。写在 DDI 入口（中断同步，Interlocked）。
  volatile LONG         MpoRawSeen;
  volatile LONG         MpoRawOffSeen;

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

  // ---- 所属的 GPU 设备（追加在结构体末尾） ----
  // RkgDispCreate 填，之后只读。PASSIVE 一侧的写组要经 RkgDxgkSynchronize（DxgkCbSynchronizeExecution）与 DIRQL 的
  // 翻页串行，回调表在设备上；只拿到 Disp 的函数经它取设备。
  PGPU_DEVICE           Owner;
  // 光标换槽那一笔提交没确认的次数（按口）：第一次写一行原因，之后只计数（dispout_cursor.c 的 RkgDispCursorApply）。
  ULONG                 CursorSlotTimeout[RKG_DISP_PORT_COUNT];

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

  // ---- 每个源最近一次翻页送来的主表面（追加在结构体末尾） ----
  // 翻页在写硬件（或口都关着、只记地址）之前记下（RkgDispFlipMainBufNote）；被拒、降级与配不上描述的那几笔不记。
  // 翻页之外重写桌面窗口（休眠恢复、显示器唤醒，RkgDispDeskRewrite）按它与翻页同一个判定选写法。翻页可能在 DIRQL，
  // 记录按序号保护：写前 MainBufGen 加 1（奇数 = 正在写），写完再加 1；读侧前后两次序号相同且为偶数才用。
  RKG_DISP_MAIN_BUF     MainBuf[RKG_DISP_SRC_COUNT];
  volatile LONG         MainBufGen[RKG_DISP_SRC_COUNT];

  // ---- 每个目标的帧时刻与帧长（追加在结构体末尾） ----
  // 出这个目标像素的 VP 最近一次 FS_FIELD 的 QPC（100 ns 的中断时间）与相邻两次的间隔（一帧的 QPC；0 = 还没测到），
  // 下标是目标号：0、1 是两个 HDMI 口（VP2、VP1），2 是 DP（VP0，只在 DpAppliedValid 时记）。只有 ISR 写，扫描行查询
  // 按目标取一份：扩展时各目标的刷新率可以不同；第一个口的固件模式按 PortPeriod100ns[0] 报刷新率。
  volatile ULONG64      PortVsync100ns[RKG_DISP_TGT_COUNT];
  volatile ULONG64      PortPeriod100ns[RKG_DISP_TGT_COUNT];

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

  // ---- 视频端口的点亮记录（追加在结构体末尾） ----
  // 每口一份（RKG_DISP_VP_ENTRY）。点亮与撤回在 Disp->Lock 内写；RkgDispVpLit 在任意 IRQL 只读 Stage。
  RKG_DISP_VP_ENTRY     VpEntry[RKG_DISP_PORT_COUNT];

  // ---- 第二个口桌面窗口的绑定记录（追加在结构体末尾） ----
  // RKG_DISP_LAYER_ENTRY。绑定与撤回都在 Disp->Lock 内读写。
  RKG_DISP_LAYER_ENTRY  LayerEntry;

  // ---- 同一层在一笔生效之前被提两次的次数（追加在结构体末尾） ----
  // 中断同步里记账时加 1（dispout_mpo.c 的 RkgDispMpoPendSync），第一次与之后每 256 次经日志环写一行。
  volatile LONG         MpoPendOverwrite;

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

  // ---- 第一个口 VP2 扫描状态与代报完成日志计数（追加在结构体末尾） ----
  // Port0VpStandby 为 1 表示 VP2 当前处于待机或无像素时钟状态，不会产生帧起点中断；启动接管、VP2 待机与点亮、PHY0 关断、
  // 快照写回与适配器 D0 恢复各生命周期入口通过 Interlocked* 维护该字段，任意 IRQL 的统一就绪掩码读取它。
  // SrcVsyncReported 记录各源场同步取自端口的日志签名；OffReportSeen 与 OffSynthReports 按目标对代报与无扫描口完成上报去重计数；
  // Port0UnlitSeen 与 Port0UnlitCount 记录时序提交中目标 0 请求激活而仍未点亮的首次日志与累计次数。
  volatile LONG         Port0VpStandby;
  ULONG                 SrcVsyncReported[RKG_DISP_SRC_COUNT];
  volatile LONG         OffReportSeen[RKG_DISP_TGT_COUNT];
  volatile LONG         OffSynthReports[RKG_DISP_TGT_COUNT];
  ULONG                 Port0UnlitSeen;
  ULONG                 Port0UnlitCount;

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

  // ---- 第二个口换模式全部失败之后的待报断开（追加在结构体末尾） ----
  // RkgDispPort1SetMode 全部失败、关输出并清 Tgt[1].Connected 之后在提交的调用栈里登记：先写 Port1DiscTime
  // （GpuNow100ns），再给 Port1DiscPending 加 1。热插拔线程每一拍按 RkgDispCalcPort1DiscAct 判（做法见 dispout_hpd.h 的
  // 同名一节），清掉时用比较交换，只清它读到的那一个值：读完之后又登记的一次留到下一拍。第二个口的拔插处置
  // （RkgDispHpdChange）上报过连接态时直接清 0；RkgDispHpdStart 起线程之前清 0。都只经 Interlocked 读写，不加锁。
  volatile LONG         Port1DiscPending;
  volatile LONG64       Port1DiscTime;

  // ---- CLUSTER0 的归属与搬口的记录（追加在结构体末尾） ----
  // Cl0Vp：CLUSTER0 现归哪个视频端口（OVL_PORT_SEL 的 cluster0_sel_port 字段的值，0 = VP0、1 = 第二个口的 VP1）。
  // 启动的划分、搬口成功与整组写回之后按读回值写；日志与诊断按它报"CLUSTER0 现归谁"。
  // Cl0LastResult：最近一次搬口的结论（RKG_DISP_CL0_*；启动的划分不写它）。
  // Cl0MoveRejects：搬口执行步骤失败的数量，按原因（RKG_DISP_CL0_REJ_*）分格，同一原因只写第一次日志。
  ULONG                 Cl0Vp;
  uint32_t              Cl0LastResult;
  volatile LONG         Cl0MoveRejects[RKG_DISP_CL0_REJ_COUNT];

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

  // ---- 慢路径等 VOP2 生效的高分辨率定时器（追加在结构体末尾） ----
  // RkgDispVop2Wait 每等一步用它：到期置 Vop2Tick，做法照 group.c 的 RkgCsgAckSleep（高分辨率定时器不受系统时钟节拍
  // 取整，开发板实测 KeDelayExecutionThread 的 5 ms 实际落在 9～16 ms）。分配不到时 Vop2Timer 为 NULL，等待退回
  // KeDelayExecutionThread。RkgDispDestroy 删除。
  PEX_TIMER             Vop2Timer;
  KEVENT                Vop2Tick;           // 定时器到期时置位（RkgDispVop2TimerFire）
};

// ---- 内核态 Blt / ColorFill Present ----------------------------------------------------------------------
// DxgkDdiPresent 把要做的事记在 pDmaBufferPrivateData 里，并往 pDmaBuffer 写一条标记命令再前移指针
// （系统核 DMABufferLength > 0；空上下文没有 GPU 队列，这条命令只用于满足 DDI 约定）。RkgSubmitNull 在这个 DMA
// 按序执行的位置用 CPU 完成拷贝/填充。记录占 336 B，正好是空上下文私有数据的全部
// （RKG_USRCTX_PRIVATE_DATA_SIZE = sizeof(RKG_SUB_PRIV)，见 ddi.c 的空上下文私有数据定义）。
#define RKG_DISP_BLT_MAGIC        0x544C4244u  // 'DBLT'
#define RKG_DISP_BLT_DMA_MAGIC    0x414D4442u  // 'BDMA'：pDmaBuffer 里的标记命令
#define RKG_DISP_BLT_KIND_BLT     1u
#define RKG_DISP_BLT_KIND_FILL    2u
#define RKG_DISP_BLT_OPS_MAX      6u           // 记录里能放下的子矩形数（GDI 路径只发 1 个）
#define RKG_DISP_BLT_BPP          32u          // 只支持 32 位 RGB
#define RKG_DISP_BLT_LAYOUT_NONE  0u
#define RKG_DISP_BLT_LAYOUT_INFO  1u           // pAllocationInfo（DXGK_PRESENTALLOCATIONINFO[]），唯一的读法

// RKG_DISP_BLT_RECT 在 dispout_calc.h（四个 int32_t）。它与 SDK 的 RECT 逐字段同偏移，DDI 入参里的 RECT 只经
// RkgDispBltRectOf 按指针读成它，不逐字段拷贝。
C_ASSERT(sizeof(RKG_DISP_BLT_RECT) == sizeof(RECT));
C_ASSERT(FIELD_OFFSET(RKG_DISP_BLT_RECT, left) == FIELD_OFFSET(RECT, left) &&
         FIELD_OFFSET(RKG_DISP_BLT_RECT, top) == FIELD_OFFSET(RECT, top) &&
         FIELD_OFFSET(RKG_DISP_BLT_RECT, right) == FIELD_OFFSET(RECT, right) &&
         FIELD_OFFSET(RKG_DISP_BLT_RECT, bottom) == FIELD_OFFSET(RECT, bottom));
C_ASSERT(sizeof(((RECT *)0)->left) == sizeof(int32_t));

FORCEINLINE const RKG_DISP_BLT_RECT *
RkgDispBltRectOf (_In_opt_ const RECT *R)
{
  return (const RKG_DISP_BLT_RECT *)R;
}

typedef struct _RKG_DISP_BLT_OP {
  RKG_DISP_BLT_RECT Src;                       // 源矩形（fill 时不用）
  RKG_DISP_BLT_RECT Dst;                       // 目的矩形
  ULONG             Color;                     // ColorFill 的 32 位颜色
  ULONG             Reserved;
} RKG_DISP_BLT_OP;

typedef struct _RKG_DISP_BLT_REC {
  ULONG             Magic;                     // RKG_DISP_BLT_MAGIC（RkgSubmitNull 先核它）
  ULONG             Size;                      // sizeof(RKG_DISP_BLT_REC)
  ULONG             Kind;                      // RKG_DISP_BLT_KIND_*
  ULONG             Bpp;                       // 32
  ULONG             Layout;                    // RKG_DISP_BLT_LAYOUT_*（日志）
  ULONG             SrcSeg;                    // 源段号，取自分配记录（1 = 系统内存，2 = 可扫描块）
  ULONG             DstSeg;                    // 目的段号，取自分配记录
  ULONG             SrcSysSeg;                 // 系统在 pAllocationInfo 里给的源段号（只用于对照日志）
  ULONG             DstSysSeg;                 // 系统给的目的段号（只用于对照日志；开发板是 0）
  ULONG             OpCount;
  ULONG             SrcWidth;                  // 源分配宽高（像素）
  ULONG             SrcHeight;
  ULONG             DstWidth;
  ULONG             DstHeight;
  ULONG             SrcPitch;                  // 字节
  ULONG             DstPitch;
  ULONG64           SrcVa;                     // 源 GPU VA（分配起点）
  ULONG64           DstVa;
  ULONG64           DstPa;                     // 目的 PA（pAllocationInfo 里给的；0 = 没有）
  ULONG64           hKmdProcess;               // 源 GPU VA 所属进程（RkgProcessQueryPt 用）
  RKG_DISP_BLT_OP   Ops[RKG_DISP_BLT_OPS_MAX];
} RKG_DISP_BLT_REC, *PRKG_DISP_BLT_REC;

C_ASSERT(sizeof(RKG_DISP_BLT_RECT) == 16u);
C_ASSERT(sizeof(RKG_DISP_BLT_OP) == 40u);
C_ASSERT(sizeof(RKG_DISP_BLT_REC) == 336u);

// Present 往 pDmaBuffer 写的标记命令。空上下文不执行它，只让系统看到 DMA 长度非 0；
// 记录仍在私有数据里，执行由 RkgSubmitNull 按记录做。16 B 保证常见的 DMA 对齐要求。
typedef struct _RKG_DISP_BLT_DMA_CMD {
  ULONG             Magic;                     // RKG_DISP_BLT_DMA_MAGIC
  ULONG             Size;                      // sizeof(RKG_DISP_BLT_DMA_CMD)
  ULONG             Kind;                      // RKG_DISP_BLT_KIND_*
  ULONG             Reserved;
} RKG_DISP_BLT_DMA_CMD, *PRKG_DISP_BLT_DMA_CMD;

C_ASSERT(sizeof(RKG_DISP_BLT_DMA_CMD) == 16u);

// 联合体的两种布局探测结果（ddi.c 的拒绝日志与 dispout_blt.c 共用一份解码）。
typedef struct _RKG_DISP_BLT_PROBE {
  ULONG   Layout;                              // RKG_DISP_BLT_LAYOUT_*
  ULONG   SrcSeg;                              // 分配记录里的段号（Present 校验与日志）
  ULONG   DstSeg;
  ULONG   SrcSysSeg;                           // 系统给的 SegmentId（只用于对照日志）
  ULONG   DstSysSeg;
  HANDLE  SrcHandle;                           // 打开句柄（RKG_ALLOC_OPEN*）
  HANDLE  DstHandle;
  ULONG64 SrcVa;
  ULONG64 DstVa;
  ULONG64 DstPa;
} RKG_DISP_BLT_PROBE;

// ---- 系统内存一侧的走表缓存与按物理地址读（RkgDispBltReadVa） --------------------------------------------------
// 源与目的都在 VidMm 的光圈段分配里：只有 GPU VA 与走表得来的物理地址，没有 CPU 地址。源按物理地址读
// （MmCopyMemory，MM_COPY_MEMORY_PHYSICAL），不建 MDL、不建系统映射；目的要写，仍要一份 MDL 系统映射
// （MmCopyMemory 的 TargetAddress 是虚拟地址，没有按物理地址写的入口）。放在本头是为了让主机单测直接调
// RkgDispBltReadVa：走表缓存是 4 KiB 的叶表副本，测试自己清零一份就够。
typedef struct _RKG_DISP_BLT_WALK {
  ULONG64                      Root;                       // 分页进程根表 PA
  ULONG64                      Leaf;                       // 最近读过的叶表 PA（0 = 空）
  ULONG64                      Pte[512];                   // 叶表整页（512 项 × 8 B）
  const PHYSICAL_MEMORY_RANGE *Ram;                        // MmGetPhysicalMemoryRanges 的表（调用方持有）
} RKG_DISP_BLT_WALK, *PRKG_DISP_BLT_WALK;

// ---- 打开句柄 → 分配表面描述（只读；Present 校验用） ------------------------------------------------------
// alloc.c 的 RkgAllocQueryOpen 只认本驱动的 RKG_ALLOC_OPEN；Out 清零后填 RKG_ALLOC 的只读字段。
// 与 wddmif.h §9.2 的 RKG_ALLOC_INFO（分页路径的分配快照）不是同一个结构，名字必须分开。
typedef struct _RKG_DISP_BLT_ALLOC {
  ULONG   Width;
  ULONG   Height;
  ULONG   Format;                              // D3DDDIFORMAT
  ULONG   Pitch;                               // 字节
  ULONG   StdType;                             // D3DKMDT_STANDARDALLOCATION_TYPE（0 = 普通 UMD 分配）
  ULONG   Surf;                                // 非 0 = UMD 建的共享表面
  ULONG   PreferredSeg;
  ULONG   SegSet;                              // 读/写段集合位图（0x1 = 光圈段；退役连续块之后只有第 1 段）
  ULONG   ResSeg;
  ULONG64 Size;
  ULONG64 ResAddr;
  LONG    Resident;
  LONG    Destroyed;
  ULONG   Stereo;                               // 1 = 立体两层表面（RKG_SURF_PRIV 的立体位且分配核对合格）
  ULONG64 RightOffset;                          // 右视图在分配内的起点（字节）；非立体为 0
  ULONG   Layout;                               // 表面布局（RKG_DISP_LAYOUT_*）：0 = 线性、1 = AFBC
} RKG_DISP_BLT_ALLOC, *PRKG_DISP_BLT_ALLOC;

// ---- 编译期核对（值来自 dispout_regs.h） -------------------------------------------------------------
C_ASSERT(RKG_DISP_MST_OFF_PORT0 == 0x1C14u);
C_ASSERT(RKG_DISP_MST_OFF_PORT1 == 0x1814u);
C_ASSERT(RKG_DISP_CFG_DONE_VP2 == 0x00048004u);
C_ASSERT(RKG_DISP_CFG_DONE_VP1 == 0x00028002u);
C_ASSERT(sizeof(RKG_DISP_PORT_HW) == 72u);

// ---- dispout_core.c ------------------------------------------------------------
// Create/Destroy：读 GpuDisplay、Vop2Irq，任一为 1 时建上下文并自映射 VOP2；失败只降级（Disp = NULL）。
NTSTATUS RkgDispCreate(_Inout_ PGPU_DEVICE Dev);
VOID RkgDispDestroy(_Inout_ PGPU_DEVICE Dev);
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
  return (ULONG)RkgDispCalcSourceCount(Disp->PortMask, RkgDispCalcScanAddrUsable(Disp->FwScanPa));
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
  return (RkgDispCalcPort0NotScanning((uint32_t)Disp->PortPowerOff[RKG_DISP_PORT0],
                                      (uint32_t)InterlockedCompareExchange(&Disp->Port0LeftOff, 0, 0),
                                      (uint32_t)InterlockedCompareExchange(&Disp->Port0VpStandby, 0, 0)) != 0u)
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
// 选一个不与 Windows 管的物理内存重叠的扫描地址，写 Disp->FwScanPa 与源 0 的 PendingPa/ScanPa；都不满足时 FwScanPa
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
// 写点）后把固件帧缓冲的信息填进 DisplayInfo，再停设备；任一步不能确认时回错误，系统会改调 StopDevice。
// 先按 RkgDispCalcPostKeep（本文件末尾）选保留哪个口——两个口都亮时不接受交回；只有一个口亮时，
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
// 见 Disp->Port0SnapEdid），所以端口 0 的调用方必须持 Disp->Lock，不能只靠"缓存稳定"。
// 当前四个端口 0 的调用点都在锁里：热插拔线程的每秒守护（dispout_hpd.c）、换模式的链路判定与换模式
// 六步（dispout_mode.c）、插拔处置记指纹（dispout_mode.c，两处）。
// 端口 1 的调用点不改（端口 1 不记指纹），但本函数整体仍按"调用方持锁或已保证缓存稳定"这一口径用。
VOID RkgDispModeLinkInfo(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ uint32_t *HasEdid,
                         _Out_ uint32_t *LinkMaxKhz, _Out_ uint32_t *ScdcPresent);

// Escape 0xE04 DISP_LINK 的查询入口。只读 Disp->Link[]、Disp->Tgt[]、两个口的生效模式与 VP 的现成状态与
// 缓存读数：填一个 rkgpu_disp_link（272 字节）给诊断工具，每口一组链路状态。PASSIVE。
// 只在 Disp->Lock 里拷一份链路记录与生效模式，放锁后再读 VOP2 的时序与 INT_RAW、按需只读映射一次 CRU 取第二个口的
// 点时钟源 [10:9]，并只持 Disp->DdcLock[1] 发一笔 SCDC 读事务，现场读第二个口显示器的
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
// 本文件只管读/写寄存器；读到的值存在 Disp->Port0Snap，项表只描述"读哪些寄存器、按什么顺序、读改写的掩码"。
//   Snapshot：RkgDispStart 在读回 VP2 时序之后调一次，不管 FirstPortModeset 都调。只读 VOP2 主窗、PHY0 与
//             HDMI0 的窗口；HDMI0 先读 CMU_STATUS，三路时钟有 off 位时整块跳过（不访问 0xB0 以上的偏移）。
//             读到的值按项表存进 Disp->Port0Snap，并打一行 `disp.mode: port 0 snapshot:`（每项的值按项表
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
// 排一次"10 秒内没有垂直同步就再写回一次"。只排一次，已经排过就只写一行日志。
// 线程在 10 秒后看 Disp->VsyncCount 有没有涨：涨了就只记日志，没涨就在 Disp->Lock 里再写回一次快照。PASSIVE。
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
// 快照每拍抄进 Disp->DpStats，接上与断开计进它的两个计数。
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
// 本口 I2CM 要重新初始化：只把 Disp->DdcI2cmReady[Port] 清 0，不访问寄存器。下一次 DDC 事务过了时钟守卫之后
// 做初始化。调用方持本口 DdcLock（DDC/CI 切回 HDMI 功能之后；其余经 RkgDispDdcLinkHold）。
VOID RkgDispDdcI2cmInvalidate(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// PHY 写锁相环、lane 或关断，控制器配置在动寄存器之前调 Hold：拿本口 DdcLock（与 DDC 事务串行，事务的时钟守卫在
// 这把锁里查）并清本口"已初始化"标记；写完调 Release。调用方可以持 Disp->Lock。PASSIVE。
VOID RkgDispDdcLinkHold(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
VOID RkgDispDdcLinkRelease(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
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
// 模式行为请求（判定与原因码见本文件末尾 RkgDispCalcModeBehaviorAnswer 一节）。系统在适配器启动与翻页历史回调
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

// ---- dispout_vop2.c ------------------------------------------------------------
// VOP2 寄存器访问层：本驱动对 VOP2 主窗的读写都经这几个函数。Ctx 是 PRKG_DISP。偏移超出映射长度或不是 4 字节
// 对齐时，写丢弃、读回 0。任意 IRQL，不拿锁、不分配。
//   WriteReg：写硬件，偏移在缓存区间内时同时记下写入值。
//   ReadReg：读硬件（读回核对、读生效值用）。
//   ReadCached：读改写的底值。缓存区间内回记下的值（写后、CFG_DONE 生效之前也是新值），没有记下时读硬件并填入；
//     区间外读硬件。
//   WriteMasked：一笔读改写（Mask 为 0xFFFFFFFF 时整字写），底值取 ReadCached，回写入的整字。
//   WriteTable：按写表逐笔 WriteMasked（不发 CFG_DONE）。
//   CacheDrop：清空缓存与两个层序寄存器的记录（PASSIVE，恢复接管之前调；这时没有并发的写入方）。
//   OvlRead：OVL_LAYER_SEL 或 OVL_PORT_SEL 最后写入的值（没有记录时读硬件并记下）；别的偏移读硬件。层序计划以它为底。
VOID RkgDispVop2WriteReg(_In_ void *Ctx, _In_ uint32_t Off, _In_ uint32_t Val);
uint32_t RkgDispVop2ReadReg(_In_ void *Ctx, _In_ uint32_t Off);
uint32_t RkgDispVop2ReadCached(_In_ void *Ctx, _In_ uint32_t Off);
uint32_t RkgDispVop2WriteMasked(_Inout_ PRKG_DISP Disp, _In_ uint32_t Off, _In_ uint32_t Mask, _In_ uint32_t Val);
VOID RkgDispVop2WriteTable(_Inout_ PRKG_DISP Disp, _In_reads_(N) const RKG_DISP_WIN_WRITE *W, _In_ ULONG N);
VOID RkgDispVop2CacheDrop(_Inout_ PRKG_DISP Disp);
uint32_t RkgDispVop2OvlRead(_Inout_ PRKG_DISP Disp, _In_ uint32_t Off);
// PASSIVE 一侧的写组与本口 CFG_DONE：经 RkgDxgkSynchronize 在中断同步里整组写进影子寄存器再提交，与 DIRQL 的翻页
// 串行；中断没连上时直接写。不等提交位自清。N 可以为 0（只提交）。返回 FALSE = 参数不合格、一笔都没写。
// 调用方不高于 DISPATCH。慢路径通常经下面的 RkgDispVop2Settle 用它。
BOOLEAN RkgDispVop2CommitSync(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_reads_opt_(N) const RKG_DISP_WIN_WRITE *W,
                              _In_ ULONG N);
// 慢路径的一笔写组：写、提交、等、读回（PASSIVE；带 RKG_DISP_SETTLE_NOWAIT 时不高于 DISPATCH）。写组与本口 CFG_DONE
// 经 RkgDispVop2CommitSync 发出，再等生效（缺省等本口提交位自清；RKG_DISP_SETTLE_MST 时等本口桌面窗口的 MST 读回
// 等于 Pa），RKG_DISP_SETTLE_CHECK 时按写组读回比对，RKG_DISP_SETTLE_LOG 时写之前逐笔记一行。返回 TRUE = 生效且读回一致。
#define RKG_DISP_SETTLE_LOG     0x1u   // 写之前逐笔记一行（Tag、名字、写前缓存值、写入值与掩码）
#define RKG_DISP_SETTLE_CHECK   0x2u   // 生效之后按写组读回比对（同一偏移只比最后一笔）
#define RKG_DISP_SETTLE_MST     0x4u   // 等 MST 读回等于 Pa；不置时等本口提交位自清
#define RKG_DISP_SETTLE_NOWAIT  0x8u   // 只发出、不等
#define RKG_DISP_VOP2_GROUP_MAX 32u    // 带 LOG 或 CHECK 的写组最多的笔数
typedef struct _RKG_DISP_VOP2_SETTLE {
  ULONG   Polls;       // 轮询次数
  ULONG   ElapsedMs;   // 等了多久
  ULONG   Last;        // 最后一次读回（等 MST 时是 MST，否则是 CFG_DONE）
  ULONG   CfgDone;     // 等完时的 CFG_DONE
  ULONG   Bad;         // 读回不一致的笔数（没生效时为写组笔数；没发出时同样为写组笔数）
  BOOLEAN Ok;          // 写组已发出并生效（NOWAIT 时为已发出）
} RKG_DISP_VOP2_SETTLE;
BOOLEAN RkgDispVop2Settle(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_reads_opt_(N) const RKG_DISP_WIN_WRITE *W,
                          _In_ ULONG N, _In_ uint32_t Flags, _In_ ULONG64 Pa, _In_opt_ PCSTR Tag,
                          _In_reads_opt_(N) const PCSTR *Names, _Out_ RKG_DISP_VOP2_SETTLE *Out);
// RkgDispVop2Wait 每两步之间等 5 ms（RKG_DISP_VOP2_POLL_INTERVAL_MS）用的高分辨率定时器到期回调：上下文是 PRKG_DISP，
// 只置 Vop2Tick（dispout_vop2.c）。定时器在 RkgDispCreate 分配、RkgDispDestroy 删除。
EXT_CALLBACK RkgDispVop2TimerFire;
// 接管时的只读快照——第一个口 ESMART2 的 MST 与 VP2 的 DSP_CTRL（standby 位）。不写任何寄存器。
VOID RkgDispVop2ReadPort0(_In_ PRKG_DISP Disp, _Out_ ULONG64 *Mst, _Out_ ULONG *DspCtrl);
ULONG64 RkgDispReadBase(_In_ PRKG_DISP Disp, _In_ ULONG Port);
// 关一个口的当前桌面窗口：只清使能位，与本口 CFG_DONE 经中断同步一起发出；Wait 时在 PASSIVE 轮询提交位自清。
// 返回 FALSE 时 *Why 是原因。换模式第 6 步、显示器关停与慢路径超时用它。PASSIVE（Wait 为 FALSE 时不高于 DISPATCH）。
BOOLEAN RkgDispDeskClose(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ BOOLEAN Wait, _Out_opt_ ULONG *Polls,
                         _Out_opt_ ULONG *ElapsedMs, _Out_ PCSTR *Why);
// 开一个口的当前桌面窗口：只把使能位写 1（与 RkgDispDeskClose 同一组笔），与本口 CFG_DONE 经中断同步一起发出，不等。
// 源可见性由 FALSE 变 TRUE 时用：关着期间翻页仍然写了窗口表与地址，只差使能位。返回 FALSE 时 *Why 是原因。不高于 DISPATCH。
BOOLEAN RkgDispDeskOpen(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ PCSTR *Why);
// 口 Port 现在为它提供画面的源被系统置为不可见（SrcHidden）：翻页与绑定写窗口表时把使能位写 0，光标与叠加平面不开。任意 IRQL。
BOOLEAN RkgDispPortHidden(_In_ PRKG_DISP Disp, _In_ ULONG Port);
// 桌面窗口的写法（两个口相同）。窗口由本驱动描述时，每一笔翻页写整张窗口表（RkgDispIssueDeskTable：整张线性表或
// AFBC 表、转换位与可见性），与本帧地址同一笔 CFG_DONE；窗口不归本驱动描述时（第一个口沿用固件窗口、第二个口还没绑
// 桌面）只写扫描地址（RkgDispIssueBaseLayout：线性一笔、AFBC 两笔 MST 与 HDR_PTR）。两者只写不等，可在 DIRQL 调用。
// 慢路径（PASSIVE）是 RkgDispSwitchDesk：同样两种写法，经 RkgDispVop2Settle 发出并等 MST 读回；超时时只写地址的一支
// 写回旧地址，整张表的一支关窗口（下一笔翻页写整张表重开）。RkgDispSwitchScanBase 是它"只写地址、线性"的入口。
// 一块要写进桌面窗口的缓冲：布局与格式决定写哪张表；几何给整张表用：Width/Height 是窗口的源宽高（也是目标矩形），
// BufW/BufH 是分配宽高（AFBC 要求两者相等），Pitch 是这块缓冲的行距（线性表写进 VIR；AFBC 表自己按 Wb × 64 算）。
typedef struct _RKG_DISP_DESK_BUF {
  uint32_t Layout;     // RKG_DISP_LAYOUT_*
  uint32_t Format;     // D3DDDIFMT_*
  uint32_t Width;      // 窗口源宽高
  uint32_t Height;
  uint32_t BufW;       // 分配宽高
  uint32_t BufH;
  uint32_t Pitch;      // 这块缓冲的行距（字节）
} RKG_DISP_DESK_BUF, *PRKG_DISP_DESK_BUF;
// 每帧的轻量路径：TRUE = 写了，FALSE = 参数不合格、一笔都没写（写一行原因，翻页据此计拒绝）。
BOOLEAN RkgDispIssueBaseLayout(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ ULONG Layout);
// 蓝屏画面钉住线性口：按读回地址写一张线性整表（几何取本口的窗口几何记录）与本口 CFG_DONE，不按可见性清使能位。
// 表排不出来时一笔不写、返回 FALSE。任意 IRQL，不分配、不拿锁、不写日志。dispout_vop2.c 实现。
BOOLEAN RkgDispVop2BsDeskTable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                               _In_ ULONG64 Pa);
BOOLEAN RkgDispIssueDeskTable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                              _In_ ULONG64 Pa);
// 排本口桌面窗口的整张写清单（Cluster 13 笔线性或 20 笔 AFBC，Esmart 11 笔线性）。回笔数，0 = 参数不可用。
// 慢路径的写点预核与 RkgDispIssueDeskTable 用同一个函数，两处的判据不会漂移。
uint32_t RkgDispVop2DeskTableWrites(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                                    _In_ ULONG64 Pa, _Out_ RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max);
// How：RKG_DISP_DESK_SW_ADDR = 只写地址（按 Buf->Layout），其余 = 整张表。STATUS_SUCCESS = MST 读回确认；
// STATUS_INVALID_PARAMETER = 清单排不出来，一笔没写；STATUS_UNSUCCESSFUL = 超时，*Undone 回补救（写回旧地址或关窗口）
// 是否生效。InjectTimeout 为 TRUE 时写入并确认之后仍按超时处理（上板开关 FlipRejectOnce 的值 3）。Undone 可为 NULL。
NTSTATUS RkgDispSwitchDesk(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa, _In_ const RKG_DISP_DESK_BUF *Buf,
                           _In_ ULONG How, _In_ BOOLEAN InjectTimeout, _Out_opt_ BOOLEAN *Undone);
// 只写地址（线性）的慢路径：STATUS_SUCCESS = 新地址已确认；RollbackOk 只在失败时有意义——TRUE = 旧地址已回写并确认，
// FALSE = 回写跳过或也没确认。RollbackOk 可为 NULL。
NTSTATUS RkgDispSwitchScanBase(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG64 Pa,
                               _Out_ BOOLEAN *RollbackOk);
// 读 SYS_STATUS0（只读，任意 IRQL）。整张 Cluster 表的电源核对用它；VOP2 没映射时返回 0（写表会拒绝）。
uint32_t RkgDispReadSysStatus0(_In_ PRKG_DISP Disp);

// 第二个口桌面窗口的绑定按（窗口, 端口）取参数（窗口参数表与纯函数见上面的 dispout_calc.c 一节）。
// Bind：层序（RkgDispVop2OvlApply：OVL_CTRL 的生效端口、port mux 先生效、再写层序）与窗口的写表、混合器、BG_MIX_CTRL 的
// bg_dly 与 PRE_SCAN_HTIMING 排成一个写组，连同本口 CFG_DONE 经中断同步一笔写完，再等提交位自清并读回；
// 返回 TRUE = 写入与读回都一致。桌面窗口提交确认之后按同一条路径绑本口的光标图层（RkgDispCursorLayerBind）。
// 几何（宽、高）与 pre-scan 的行同步宽度按 Mode（EDID 模式）取；行距取 Pitch（要扫的那块缓冲的行距，
// 端口 1 的调用方给源提交的行距，它等于系统给主表面分配的行距），长度下限按这两样算；
// 端口要先点亮（RkgDispVpLit），否则拒绝。只收端口 1：第一个口的桌面窗口由接管与翻页写，光标图层走 RkgDispCursorLayerBind。
// Unbind：先撤回本口的光标图层与叠加窗口，再只关本窗口（经中断同步），不动槽与 port mux（回收要连带挪后面口的槽）。
// PASSIVE，调用者持 Disp->Lock。
// 按窗口几何绑定（RKG_DISP_WIN_GEOM，含源宽高、源行距、本口有效区与缩放计划）：
// Mode 只用来取 pre-scan 的行同步宽度；行距与几何取 Geom，缓冲长度下限按源的整面算。第二个口的桌面绑定走它。
// PASSIVE，调用者持 Disp->Lock。缓冲宽高取 Geom 的源宽高（第二个口是源提交的模式）；当前布局是 AFBC 时按它判
// 宽高是否等于新几何。
BOOLEAN RkgDispLayerBindGeom(_Inout_ PRKG_DISP Disp, _In_ ULONG Window, _In_ ULONG Port, _In_ ULONG64 Pa,
                             _In_ ULONG Len, _In_opt_ const RKG_DISP_EDID_MODE *Mode,
                             _In_ const RKG_DISP_WIN_GEOM *Geom);
VOID RkgDispLayerUnbind(_Inout_ PRKG_DISP Disp, _In_ ULONG Window, _In_ ULONG Port);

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
BOOLEAN RkgDispVpLit(_In_ PRKG_DISP Disp, _In_ ULONG Port);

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
// 本口实际在出的线路编码（RKG_DISP_WIRE_*）：控制器配置写成后记进 Disp->Wire.Port[] 的那一份，没有记录时回 RGB
// （第一个口由固件点亮时只出 RGB）。桌面窗口、光标窗口与叠加窗口的 R2Y 与 CSC 都按它写，与 VP 输出同一份记录。
// 调用方持 Disp->Lock，或在 DIRQL 的翻页路径上只读（字段是 32 位对齐的标量）。
uint32_t RkgDispWireEncodingNow(_In_ PRKG_DISP Disp, _In_ ULONG Port);

// ---- dispout_cursor.c：硬件光标图层 ----------------------------------------------------------------------------------
// Start：HwCursor = 1 时由 RkgDispStart 在接管第一个口之后调。取 64 KiB 非分页页映射到自管区 IOVA 0x0040_0000，
// 清成全透明，再绑第一个口的光标图层（RkgDispCursorLayerBind）。缓冲取不到或绑定被拒时只记日志，系统照旧用软件光标。
// Stop：RkgDispStop 的光标一步调，光标没绑时是空操作。两者都在 PASSIVE、设备启停的单线程里，不拿 Disp->Lock。
VOID RkgDispCursorStart(_Inout_ PGPU_DEVICE Dev);
VOID RkgDispCursorStop(_Inout_ PRKG_DISP Disp);
// 整组写回之后的光标一步。Kind 是 RKG_DISP_RESTORE_KIND_*：写回已把光标窗口关掉，先只改记录
// （RkgDispCursorLayerForget）；换模式失败与 10 秒重写回之后，写回那一笔 CFG_DONE 已自清（Committed）时按同一条绑定路径
// 重绑（RkgDispCursorLayerBind），再按当前形状与位置写窗口；没自清时不重绑、记为不可用并写一行 W；停止设备不重绑。
// 前两种调用方持 Disp->Lock，停止设备在启停的单线程里。PASSIVE。
VOID RkgDispCursorAfterRestore(_Inout_ PRKG_DISP Disp, _In_ uint32_t Kind, _In_ BOOLEAN Committed);
// 光标图层（dispout_vop2.c），两个口同一条路径：光标窗口（RkgDispCalcCursorWindowOf）作本口最上层的普通平面。
// Bind：按 RkgDispCalcCursorPlan 算层序与混合器；只读核对窗口关着、ESMART 电源域开着、窗口在读通道号表里的两个号与同一
// 总线上开着的窗口不重号；层序要改时先经 RkgDispVop2OvlApply；再把窗口身份三笔（读通道号、总线号、窗口延迟，
// RkgDispCalcMpoEnableIds）、混合器的四个 Alpha、关着的窗口 11 笔（与 BG_MIX_CTRL、PRE_SCAN_HTIMING，层序改了时）排成一个
// 写组，连同本口 CFG_DONE 经中断同步一笔写完，等自清并读回。任一条核对不过时一笔不写、记为不可用（Failed）；写后失败
// 当场撤回。第一个口在 RkgDispCursorStart（设备启停的单线程，不拿锁）与整组写回之后调，第二个口在桌面窗口绑上之后调
// （持 Disp->Lock）。Unbind：关窗口（一个写组）、再把混合器的 Alpha 与两个读通道号写回绑定前的值（一个写组）；没绑时
// 只写回还没写回的读通道号；可重复调。Forget：整组写回已把光标窗口关掉之后只改记录（不写寄存器），读通道号的撤回值
// 留给之后的撤回。三者 PASSIVE。
BOOLEAN RkgDispCursorLayerBind(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
VOID RkgDispCursorLayerUnbind(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
VOID RkgDispCursorLayerForget(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 一个口的光标图层刚绑上（第二个口随桌面窗口重绑）之后，按为本口提供画面的源当前的形状与位置把窗口写一遍。
// PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorPortRefresh(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 一个口的光标图层撤回之后清本口窗口的记录（窗口已由撤回关掉）。调用方持 Disp->Lock。
VOID RkgDispCursorPortClosed(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 第一个口换模式与关停在进待机之前只关本口的光标窗口（WIN_EN 写 0、CursorPort[].WinOn 清 0），不撤回图层，Bound 不变；
// 换模式成功之后由 PortOn 按当前形状与位置重开（不重绑，记录里的缩放标志留着）。光标没开或图层没绑时两者都是空操作。
// What 是日志里的场合。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorPortOff(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR What);
VOID RkgDispCursorPortOn(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ PCSTR What);
// 当启动接管时第一个口处于不出帧态而延后了光标图层绑定，待第一个口点亮或唤醒恢复出帧后补做一次绑定。
// PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorPort0BindIfNeeded(_Inout_ PRKG_DISP Disp);
// 源可见性变了之后，把这个源接着的每个口的光标窗口按当前状态写一遍（不可见时关）。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorSourceRefresh(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);
// 源进入立体输出时作废旧形状并关掉它接着的 HDMI 口光标窗口；不恢复旧形状，等系统下一次形状调用。PASSIVE，
// 调用方持 Disp->Lock。
VOID RkgDispCursorStereoYield(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);
// 把一个源接着的口上开着的叠加窗口全部关掉（每口一笔 CFG_DONE），写、CFG_DONE 与记账在同一次中断同步里做，与翻页和
// ISR 的锁存串行；PASSIVE 时经 RkgDxgkSynchronize，已在中断同步里或中断没连上时直接写。源置为不可见、关平面时用。
// dispout_flip.c 实现。
VOID RkgDispMpoSourceClose(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);
// 只关一个口上开着的叠加窗口（为本口提供画面的源、只这一个口），同一条中断同步路径，本口一笔 CFG_DONE、不等。第一个口换模式
// 与关停在进待机之前、关桌面窗口的同一处调：参考停用 CRTC 时先停用其上的全部平面。PASSIVE。dispout_flip.c 实现。
VOID RkgDispMpoPortClose(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
// 设备启动与回到 D0 时把全部源置为不可见（WDK 的要求，系统渲染出第一帧之后置回可见）。Record：调用方持 Disp->Lock，
// 改记录并重写光标窗口；Apply：不持锁，关每个源接着的口的叠加窗口与桌面窗口、写一行日志。dispout_vidpn.c 实现。PASSIVE。
VOID RkgDispSourcesHideRecord(_Inout_ PRKG_DISP Disp);
VOID RkgDispSourcesHideApply(_Inout_ PRKG_DISP Disp, _In_ PCSTR Where);
// 轮询本口的提交位直到自清（100 ms 预算、5 ms 一步）；TRUE = 已自清。只在 PASSIVE 调（会睡）。dispout_vop2.c 实现。
BOOLEAN RkgDispVpPollCfgDone(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_opt_ ULONG *Polls, _Out_opt_ ULONG *ElapsedMs);
// 本口的提交位：bit(VP 号)。写 CFG_DONE 时置上，硬件取走影子寄存器后自清，读回只剩使能位 bit15
// （提交轮询与帧起点中断的生效确认共用）。
#define RKG_DISP_VOP2_CFG_DONE_BIT(Port)    (1u << (RkgDispPortHw[(Port)].Vp))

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

// ---- dispout_blt.c：Blt / ColorFill Present --------------------------------------------------------------
// Probe：按 pAllocationInfo 取源与目的（读哪几项按项数与标志）；1 = 认出（Probe 填好），0 = 项数不够或句柄不是本驱动的分配。
// 本函数是 pAllocationInfo 唯一的读者：返回 0 而项数够时，要读的那几项的句柄原值仍填进 SrcHandle / DstHandle（只供日志），
// 其余字段为 0、Layout 为 RKG_DISP_BLT_LAYOUT_NONE。
BOOLEAN RkgDispBltProbe(_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_PRESENT *P, _Out_ RKG_DISP_BLT_PROBE *Probe);
// RkgAllocQueryOpen：分配打开句柄（DXGK_PRESENTALLOCATIONINFO.hDeviceSpecificAllocation）→ 只读表面描述；不是本驱动的
// 打开句柄、分配已销毁或不属于 Dev 时返回 STATUS_INVALID_HANDLE。alloc.c 实现。
NTSTATUS RkgAllocQueryOpen(_In_opt_ HANDLE hOpen, _In_opt_ PGPU_DEVICE Dev, _Out_ PRKG_DISP_BLT_ALLOC Info);
// Present：校验标志、布局、格式、段与矩形，把要做的拷贝/填充记进 P->pDmaBufferPrivateData，并往 P->pDmaBuffer
// 写一条 RKG_DISP_BLT_DMA_CMD 后前移指针。成功返回 STATUS_SUCCESS（像素在提交路径里才写）；DMA 空间不足回
// STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER（系统会换更大的缓冲重试）；其余失败时 *Why 给静态原因串，返回
// NOT_SUPPORTED（能力不支持）或 INVALID_PARAMETER（参数不合格）。
// 段号取自打开句柄对应的分配记录，不用系统在联合体里给的 SegmentId（开发板是 0）。
// hKmdProcess 是 hContext 所属设备记的进程句柄（C->Device->hKmdProcess），记录里存一份供执行时走页表。
// 成功时记录写好就当场登记（hwq.c 的 RkgHwqGdiRecRegister，登记的是栈上那一份）；Owner 是交帧的上下文，只进登记的日志。
NTSTATUS RkgDispBltPresent(_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hKmdProcess, _In_ const VOID *Owner, _Inout_ DXGKARG_PRESENT *P,
                           _Out_ PCSTR *Why);
// 系统内存一侧按物理地址读 [Va, Va+Bytes)：逐页走表取物理地址、页内一次 MmCopyMemory(MM_COPY_MEMORY_PHYSICAL)，
// 不建 MDL、不建系统映射、不借 MDL_PAGES_LOCKED。页在真正读之前才走表，走表与读之间只有一次 MmCopyMemory 的距离。
// W 由调用方清零一次、按 op 复用（RKG_DISP_BLT_WALK）。返回 FALSE 时 *WhyOut 给原因：走表读不出
// （system memory page not mapped）、页内偏移对不上（system memory page is not page aligned）、超出 GPU 可寻址
// 范围（system memory page is above the GPU address limit）、不在物理内存表里（system memory page is not in the
// managed physical memory）、或按物理地址只拷到一部分（the physical copy came back short）。PASSIVE
// （MmCopyMemory 不高于 APC_LEVEL）。非 static：主机单测（test_kmd_disp）直接调。
_Success_(return != FALSE) BOOLEAN RkgDispBltReadVa(_Inout_ PRKG_DISP_BLT_WALK W, _In_ ULONG64 Va, _In_ ULONG64 Bytes,
                         _Out_writes_bytes_(Bytes) PVOID Buf, _Out_ PCSTR *WhyOut);
// Execute：只执行已认领的拷贝。调用方（ddi.c 的 RkgHwqExecGdiRecord，空上下文与 GDI 队列都经它）把私有数据里的记录
// 拷到栈上，与 RkgDispBltPresent 的登记逐字节相同才认领并交来这份拷贝；本函数在 PagingLock 下按序完成其中的拷贝/填充，
// 先复核 magic/size/矩形，PASSIVE 才做。Fence 只用于限频日志里的 #fence，不参与地址计算。
NTSTATUS RkgDispBltExecute(_In_ PGPU_DEVICE Dev, _In_ ULONG Fence, _In_ const RKG_DISP_BLT_REC *Rec);
// 普通上下文的 Blt 被拒时的诊断。按 hKmdProcess 的 GPU 页表逐个查 Va[i] 是否映射，走表与 Execute 同一套；
// 只读页表，不改页表、不建映射，PASSIVE 才查。State[i] 取 RKG_DISP_BLT_MAP_*，Pa[i] 是映射到的物理地址。
// 取不到根表或内存时全部记 NA，返回失败码，*Why 给静态原因串。
#define RKG_DISP_BLT_APP_LOG_FIRST 8u          // 普通上下文 Blt 被拒的详情行只记前 8 条
#define RKG_DISP_BLT_MAP_NA        0u          // 没查：VA 为 0，或取不到根表
#define RKG_DISP_BLT_MAP_YES       1u          // 4 级都走通，叶表项有效
#define RKG_DISP_BLT_MAP_NO        2u          // 某一级表项无效，或表页读不到
NTSTATUS RkgDispBltQueryMapped(_In_opt_ HANDLE hKmdProcess, _In_ ULONG Count, _In_reads_(Count) const ULONG64 *Va,
                               _Out_writes_(Count) ULONG *State, _Out_writes_(Count) ULONG64 *Pa, _Out_ PCSTR *Why);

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

// ---- 混合器编号 ----------------------------------------------------------------------------------------

// dispout_cursor.c：端口 0 恢复之后的补写。关闭期间跳过光标的寄存器写入（CFG_DONE 不自清，会等满轮询预算），
// 这里按当前形状与位置把窗口重写一遍（不等提交：位置更新本来不等，下一笔 CFG_DONE 会一起带上）。
// HwCursor = 0 或图层没绑时是空操作。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispCursorAfterPowerOn(_Inout_ PRKG_DISP Disp);

// ---- 第一个口写回的处置（纯函数，任意 IRQL） --------------------------------------------------------

// 本节的值与 driver/dispout_calc.c 的同值断言逐条同值：任一处单独改错，那一个文件编不过。主机单测核不到本头，
// 所以这一组是按本头布局调 dispout_calc.c 的唯一保护。子矩形上限多一条：本头另外断言它等于
// RKG_DISP_BLT_OPS_MAX（那个宏只在本头里），dispout_calc.c 只能断言字面值 6。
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

// ---- DxgkDdiPresent 普通上下文的 GPU 拷贝路线（driver/dispout_pblt.c） -------------------------------------------
// 一帧的走法：布局探测认出两个打开句柄（调用方已调过 RkgDispBltProbe）→ 按句柄查分配记录取宽高、行距、格式 →
// RkgDispCalcPBltParams 核两块表面与两个矩形、计算每个子矩形的参数块 → RkgDispCalcPBltStream 编整帧参数与指令 →
// 参数块与指令区一次写进这次 Present 的 DMA 缓冲，DMA 私有数据写成带 RKG_SUB_F_PRESENT_BLT 的 RKG_SUB_PRIV。
// 参数块在 DMA 开头，指令区紧跟其后；记录的 StreamAddr 指向指令区，StreamSize 是指令区的字节数。pDmaBuffer 前移
// 参数块加指令区的总字节数，写入点落在指令区末尾：硬件调度下 SignalMonitoredFence 在这里追加 GPU 写值指令、把
// StreamSize 加长（hwq.c），软件调度下没有追加。DmaSize 与私有数据写入点不改。所有核对在写字节之前做完，任一项不符整帧拒绝。
//
// 地址从哪来：源与目的起点的 GPU 地址只能用 dxgkrnl 在联合体里给的值（pAllocationInfo 的 AllocationVirtualAddress）。
// 本驱动的分配记录里没有进程内的 GPU 地址，只有段号与段内地址（RKG_ALLOC.ResAddr）
// 所以宽高、行距、格式取自分配记录，地址没法从记录取。用户态给的任何地址
// （交帧的 pPrivateDriverData、登记里的两个模板流地址）都不参与算源与目的的地址；模板流地址只经 MOV48 装入 CALL 的目标寄存器对。
// 矩形同时按分配记录的宽高裁（纯函数里核），不做裁剪、不做拉伸。
//
// 补丁位置：WDDM 的 GPU 虚拟地址模式下 DXGKARG_PRESENT.pPatchLocationListOut 标为 Not used
// [SDK: d3dkmddi.h 的 DXGKARG_PRESENT]，所以这条路线一条补丁都不写，也不看 PatchLocationListOutSize。
#define RKG_DISP_PBLT_INSTRS      4u          // 每个子矩形四条指令：MOV48 参数、MOV48 模板、MOV32 长度、CALL
#define RKG_DISP_PBLT_INSTRS_BYTES 32u        // 四条指令按 8 字节编码
#define RKG_DISP_PBLT_OP_BYTES    96u         // 一个子矩形的 DMA 占用（参数块 64 + 四条指令 32）
#define RKG_DISP_PBLT_ALL_BYTES   584u        // 六个子矩形的总占用上限（6 × 96，加指令区开头的 REQ_RESOURCE 8）
#define RKG_DISP_PBLT_DMA_ALIGN   64u         // 提交路径要求 StreamAddr 64 字节对齐：DMA 地址按 64 对齐，指令区在
                                             // Ops × 64 字节的参数块之后，仍 64 字节对齐；StreamSize 是 8 的倍数
#define RKG_DISP_PBLT_LOG_FIRST   8u          // 帧级日志：前 8 条逐条，之后每 256 条一条
#define RKG_DISP_PBLT_LOG_EVERY   256u

// 本路线自己判出的拒绝原因串（静态表的返回值；日志用，不打印数字）
const char *RkgDispPBltWhyName(_In_ ULONG Index);

// 写好一帧之后的数（调用方记日志用）
typedef struct _RKG_DISP_PBLT_DONE {
  ULONG   Ops;           // 写出的子矩形数（1～RKG_DISP_PBLT_OPS_MAX）
  ULONG   Bytes;         // 命令流字节数（8 + Ops × 32），等于记录的 StreamSize；pDmaBuffer 前移量是 8 + Ops × 96
  ULONG64 StreamVa;      // 命令流的 GPU 地址（= 这次 DMA 缓冲的 GPU 地址 + Ops × 64）
  ULONG   TemplateSize;  // 用到的模板流长度
  ULONG   Rb;            // 1 = 用了红蓝交换模板
  ULONG   Conv;          // 1 = 用了 10 位转换模板（参数块 Reserved[0] 带目的字节序）
} RKG_DISP_PBLT_DONE;

// Pblt：普通上下文的 Blt 走 GPU 拷贝。Reg 是调用方在上下文锁下拷出来的登记副本，Probe / Known 是布局探测结果。
// 返回 STATUS_SUCCESS 时 DMA 与私有数据都已写好、pDmaBuffer 已前移，Done 给日志用的数；DmaSize 装不下这次要写的
// 数量时返回 STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER 且一个字节都没写（系统换更大的缓冲重试）；其余情形 *Why 给静态
// 原因串，返回 STATUS_NOT_SUPPORTED（这条路线不做）或 STATUS_INVALID_PARAMETER（参数不合格）。PASSIVE。
NTSTATUS RkgDispPBltPresent(_In_ PGPU_DEVICE Dev, _In_ const RKG_PRESENT_BLT_REG *Reg,
                            _In_ const RKG_DISP_BLT_PROBE *Probe, _In_ BOOLEAN Known,
                            _Inout_ DXGKARG_PRESENT *P, _Out_ RKG_DISP_PBLT_DONE *Done, _Out_ PCSTR *Why);

RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_OP_BYTES == sizeof(RKG_PRESENT_BLT_PARAMS) + RKG_DISP_PBLT_INSTRS_BYTES,
                      "one subrect costs a 64-byte params block plus four 8-byte instructions");
RKGPU_W_STATIC_ASSERT((sizeof(RKG_PRESENT_BLT_PARAMS) % RKG_DISP_PBLT_DMA_ALIGN) == 0u,
                      "the instruction range after Ops params blocks stays 64-byte aligned");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_ALL_BYTES == RKG_DISP_PBLT_OPS_MAX * RKG_DISP_PBLT_OP_BYTES + RKG_DISP_PBLT_REQ_RES_BYTES,
                      "six subrects plus the leading REQ_RESOURCE fit in 584 bytes");
RKGPU_W_STATIC_ASSERT((RKG_DISP_PBLT_INSTRS_BYTES & 7u) == 0u, "stream size stays a multiple of 8");
RKGPU_W_STATIC_ASSERT(RKG_DISP_PBLT_I_COUNT == 9u, "nine reject counters");

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_SUB_PACKET) == 32, "submit packet 8 x 4 bytes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_SUB_NULL == 0u && RKG_DISP_SUB_USER == 1u && RKG_DISP_SUB_PBLT == 2u &&
                      RKG_DISP_SUB_REJECT == 3u, "four submit classes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_SUB_R_OK == 0u && RKG_DISP_SUB_R_COUNT == 5u, "five submit reject reasons");

// 系统缺省的直接翻转内存门槛：注册表 MemoryManager\DirectFlipMemoryRequirement 的单位是 MB，缺省 200。
// 判据按报给系统的段长算（硬件光标占尾部 64 KiB 之后的值）。
#define RKG_DISP_DFLIP_REQ_MB 200u

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_SEG_IN) == 44, "segment input 11 x 4 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_SEG_PLAN) == 44, "segment plan 11 x 4 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DFLIP_CAPS) == 8, "direct flip caps 2 x 4 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_SEGDESC_PLAN) == 32, "aperture segment plan 8 + 8 + 8 + 4 + 4 bytes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_SEG_APERTURE == 1u && RKG_DISP_SEG_APERTURE_SET == 0x1u,
                      "aperture segment id and set bit");
RKGPU_W_STATIC_ASSERT(RKG_DISP_DFLIP_REQ_MB == 200u, "direct flip requirement defaults to 200 MB");

// RkgAllocQueryFlip：hAllocation（本驱动 CreateAllocation 回的句柄）→ 分配记录快照。DIRQL 安全：不拿锁、不分配、
// 不写日志。只读 Magic/PrivFlags/StdType/Surf/宽高/格式/行距/布局/色度起点/段/大小与归属进程的 PID。返回 STATUS_SUCCESS =
// 快照已填（字段可能仍是 0，调用点另判）；STATUS_INVALID_HANDLE = 句柄为空/不是本驱动记录；STATUS_DELETE_PENDING = 已销毁。
NTSTATUS RkgAllocQueryFlip(_In_opt_ HANDLE hAllocation, _In_opt_ PGPU_DEVICE Dev,
                           _Out_ RKG_DISP_FLIP_ALLOC *Out);

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_FLIP_ALLOC) == 88, "flip allocation snapshot 88 bytes");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Size) == 0 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, OwnerPid) == 8 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Magic) == 16 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Width) == 32 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Format) == 40 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, PreferredSeg) == 48 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Layout) == 60 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, ChromaOffset) == 64 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, Stereo) == 72 && RKGPU_W_OFFSETOF(RKG_DISP_FLIP_ALLOC, RightOffset) == 80,
                      "flip allocation snapshot field offsets, same as dispout_calc.h and hosttest_core.c");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DFLIP_MODE) == 20, "flip mode input 5 x 4 bytes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_FLIP_STD_SHAREDPRIMARY == 1u && RKG_DISP_FLIP_CLASS_MAIN == 0u &&
                      RKG_DISP_FLIP_CLASS_DISPLAYABLE == 1u && RKG_DISP_FLIP_CLASS_OTHER == 2u &&
                      RKG_DISP_DFLIP_R_RECORD == 1u && RKG_DISP_DFLIP_R_10BIT_LINEAR == 7u &&
                      RKG_DISP_DFLIP_R_10BIT_WINDOW == 8u && RKG_DISP_DFLIP_R_COUNT == 9u,
                      "flip class and downgrade reason codes, same as H23");
RKGPU_W_STATIC_ASSERT(RKG_DISP_FLIP_NOREC_COUNT == 4u, "four no-record causes");

// 每口"当前布局与格式"的记录（RKG_DISP.DeskState[Port]）的打包与解包。两个字段合成一个 LONG，
// 写入用 InterlockedExchange，读侧一次拿到一致的组合（翻页在 DIRQL 读，蓝屏路径在任意 IRQL 读）。
// 线性重开窗口（图层绑定、第一个口换窗、按快照写回）写的是 ARGB8888；记录里填它的
// D3DDDIFORMAT 值，不能填 0（0 表示"未记录"，下一帧换另一种 32 位格式时计划会当成同一种而不重写窗口）。
#define RKG_DISP_DESK_FMT_ARGB8888 RKG_DISP_FMT_A8R8G8B8
#define RKG_DISP_DESK_LAYFMT(LAYOUT, FORMAT) \
  ((LONG)((((LONG)(FORMAT)) << 16) | ((LONG)(LAYOUT) & 0xFFFF)))
#define RKG_DISP_DESK_LAYFMT_LAYOUT(STATE)   ((uint32_t)((uint32_t)(STATE) & 0xFFFFu))
#define RKG_DISP_DESK_LAYFMT_FORMAT(STATE)   ((uint32_t)(((uint32_t)(STATE) >> 16) & 0xFFFFu))

RKGPU_W_STATIC_ASSERT(RKG_DISP_DESK_SW_COUNT == 3u, "desktop write kinds");
RKGPU_W_STATIC_ASSERT(RKG_DISP_DESK_OPEN_COUNT == 3u, "desktop open outputs");

// ---- 翻页诊断（Parameters\FlipTrace 打开） ----------------------------------------------------
// 每帧翻页多在 DIRQL 进来，GpuLog 在那里直接丢弃（log.c 只到 DISPATCH），逐条日志到不了环上。这里用两份
// 无锁记录（RKG_DISP 里预分配，任意 IRQL 只写自己的槽），停设备时在 PASSIVE 转储成日志：
//   1. 翻页环形（FlipTrace）：最近 RKG_DISP_FLIP_TRACE_N 条，每条记层号、窗口、分配句柄、私有标志、分类、驻留段、
//      是否每帧/模式切换、IndependentFlipExclusive、降级与否、记录读不到与否。层 0 来自设扫描地址与多平面翻页
//      的层 0；叠加层（层 1、层 2）来自第 3 版多平面翻页写通的叠加层。
//   2. 类别转变表（FlipTrans）：按（源、层）分别记 dwm 主表面 ↔ 可显示分配 ↔ 其它 的每次转变（含第一条）。
//      直接翻转是否发生，从这张表一眼看出：层 0 主表面 → 可显示分配 = 应用缓冲翻上屏了；叠加层出现可显示分配 =
//      应用缓冲由叠加层扫出；一直只有层 0 的主表面 = dwm 合成后翻自己的主表面。
#define RKG_DISP_FLIP_TRACE_N        1024u  // 环形条数（40 KiB，60 fps 合成约 17 s 一圈）
#define RKG_DISP_FLIP_TRANS_N        64u    // 类别转变表条数（转变很少，满了就只计数）
#define RKG_DISP_FLIP_TRACE_DUMP_N   128u   // 停设备转储的环形尾部条数（更早的只报条数）
// 环形记录与类别转变表条目的布局在 dispout_calc.h（纯函数文件与主机单测共用）。
// RKG_DISP_FLIP_TRACE_ENTRY.Flags 的位。
#define RKG_DISP_FLIP_TF_PERFRAME  0x01u  // ContextCount != 0（每帧翻页；0 = 模式切换）
#define RKG_DISP_FLIP_TF_IFEX      0x02u  // Flags.IndependentFlipExclusive
#define RKG_DISP_FLIP_TF_DOWNGRADE 0x04u  // 按分配核对不兼容、没写硬件
#define RKG_DISP_FLIP_TF_NORECORD  0x08u  // 分配记录读不到（没核对）
#define RKG_DISP_FLIP_TF_REJECT    0x10u  // 这条是拒绝路径（Class = REJECT，PrivFlags/StdType/段是 0）

// 翻页诊断开关（DriverEntry 读 Parameters\FlipTrace 一次；0 = 关，非 0 = 开）。翻页路径只读。
extern volatile LONG RkgDispFlipTraceEnable;
// FlipTraceRecord：翻页路径（任意 IRQL，含拒绝路径）记一条环形；分类与该（源、层）上一个分类不同时再记一条转变。
// Layer 是层号（0 = 桌面层，1、2 = 叠加层），Window 是这一层写的窗口（RKG_DISP_WIN_*，没有时 0）。
// 开关关（FlipTrace == NULL）时一笔不写。不拿锁、不分配；转变的现场日志只在 DISPATCH 及以下落环。
void RkgDispFlipTraceRecord(_In_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer, _In_ ULONG Window, _In_ uint32_t Class,
                            _In_opt_ const RKG_DISP_FLIP_ALLOC *Alloc, _In_ HANDLE hAllocation, _In_ ULONG64 Addr,
                            _In_ uint32_t ContextCount, _In_ uint32_t Ifex, _In_ uint32_t Downgrade,
                            _In_ uint32_t NoRecord, _In_ uint32_t Reject);
// FlipTraceDump：停设备时把转变表全量与环形尾部转储成日志（PASSIVE；开关关时是空操作）。
void RkgDispFlipTraceDump(_In_ PRKG_DISP Disp);

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_FLIP_TRACE_ENTRY) == 40, "flip trace entry 40 bytes, same as hosttest_core.c");
RKGPU_W_STATIC_ASSERT(RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Handle) == 0 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Seq) == 16 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Source) == 24 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Flags) == 30 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, SegSet) == 31 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Layer) == 32 &&
                      RKGPU_W_OFFSETOF(RKG_DISP_FLIP_TRACE_ENTRY, Window) == 33,
                      "flip trace entry field offsets, same as hosttest_core.c");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_FLIP_TRANS) == 24, "flip transition entry 24 bytes");
RKGPU_W_STATIC_ASSERT(RKG_DISP_FLIP_COUNT_CLASSES == RKG_DISP_FLIP_CLASS_COUNT,
                      "flip count classes in dispout_calc.h, same as RKG_DISP_FLIP_CLASS_COUNT");
RKGPU_W_STATIC_ASSERT(RKG_DISP_FLIP_CLASS_NONE == 0xFFu && RKG_DISP_FLIP_TF_CLASS_REJECT == 0xFEu,
                      "flip trace class sentinels");

#define RKG_DISP_LOG_RESUME       "disp.resume:"

// AdapterPowerUp：D3 之后回到 D0 的显示恢复入口。PASSIVE；Tag 是日志里的来由（"power D0"）。两个显示开关都为 0 时
// 没有显示上下文（`Dev->Disp` 为 NULL），入口直接返回、一行都不记；GpuDisplay 为 0 而 Vop2Irq 非 0 时有上下文但
// 没有显示源：记一行 `no display takeover`，不做接管与热插拔，只重设垂直同步中断（设备启动时这种配置也开了中断）。
// 任意次调用幂等：已点亮的口按软件状态不再写寄存器。不返回状态，显示失败不影响适配器电源状态。
VOID RkgDispAdapterPowerUp(_In_ PGPU_DEVICE Dev, _In_ PCSTR Tag);
// AdapterPowerUpBody：同一个恢复，Hide 选是否先把全部源置为不可见。真正回到 D0 走上面的入口（TRUE）；系统不知道
// 发生过恢复的测试入口（电源循环测试的温模式、恢复模拟）传 FALSE，因为系统之后不会调 SetVidPnSourceVisibility(TRUE)。
VOID RkgDispAdapterPowerUpBody(_In_ PGPU_DEVICE Dev, _In_ PCSTR Tag, _In_ BOOLEAN Hide);
// AdapterPowerUpLate：报告了显示组件且回 D0 时没有持有活跃引用，RkgDispAdapterPowerUp 在电源 IRP 里只记隐藏，点亮由
// 工作项在 IRP 返回之后调本函数：取引用并等"在 F0"、走同一个恢复、对仍隐藏着的源关平面，最后按"全部输出都关"放引用。
// PASSIVE，调用方不持任何驱动锁。
VOID RkgDispAdapterPowerUpLate(_In_ PGPU_DEVICE Dev);

VOID RkgDispResumeSim(_Inout_ PGPU_DEVICE Dev, _Out_ RK3588GPU_DISP_RESUME_OUT *Out);

#define RKG_DISP_LOG_RESET       "disp.reset:"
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
  uint32_t Seq;                                       // 第几次复位尝试（Disp->ResetSeq；日志里的 #<n>）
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
// 翻页之外重写一个口的桌面窗口（休眠恢复、显示器唤醒）：按为本口提供画面的源最近一次翻页记下的主表面（RKG_DISP.MainBuf）
// 与翻页同一个判定选写法（RkgDispCalcDeskFlipPlan）：整张表、只写地址，或配不上时不写。经慢路径 RkgDispSwitchDesk
// 写并等读回。返回 RKG_DISP_DESK_RW_*；*Pa 是这块缓冲的地址（没有时 0），*Why 是结论或原因（日志用）。
// 整卡复位关窗标记为 OLD 时一笔不写、回 SKIP（记录是复位前的地址）；为 RECORDED 时照写，并按可见状态写使能位、清标记。
// PASSIVE，调用方持 Disp->Lock。dispout_flip.c 实现。
#define RKG_DISP_DESK_RW_DONE 0u   // 写成并读回确认，或只写地址的一支本来就在扫它
#define RKG_DISP_DESK_RW_SKIP 1u   // 没有可写的（没有源、口 1 没绑桌面、没有记录、配不上描述），一笔不写
#define RKG_DISP_DESK_RW_FAIL 2u   // 写了但没确认；或立体右窗信息/核对不够，为不写半幅而整次失败
uint32_t RkgDispDeskRewrite(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ ULONG64 *Pa, _Out_ PCSTR *Why);
// 为源 Source 提供画面 的最近一次翻页记下的主表面地址（RKG_DISP.MainBuf）；没有记录或正赶上改写时返回 0。任意 IRQL。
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
// dispout_hdmiqp.h 与 dispout_hdptx.h 的纯函数段经 dispout_calc.h 在本文件开头就已包含；两者末尾的执行入口段
// （_NTDDK_ 下，原型用 PRKG_DISP）各有自己的守卫，只在 RKG_DISP_CTX_DECLARED 定义之后展开。这里定义它：
// 本文件的 RKG_DISP 与 RKG_DISP_LINK 已经定义好。之后再包含这两张头时展开执行入口段。
#define RKG_DISP_CTX_DECLARED
#include "dispout_hdmiqp.h"

// ---- 多平面叠加的开关、两个 DDI 与启动日志（dispout_mpo.c） ------------------------------------------
// Mpo 的取值：0 = 不报叠加平面，每源一个平面（接口 3.2 起仍报桌面一个平面，见 RkgDispCalcMpoDriverCaps）；
// 1（缺省）= 按每口的池报能力与核对；2 = 探测档，能力按池报、核对只放行单平面。定义之外的数值按 1 处理，日志写原始值。
// 显示上下文建立时读一次。缺省 1 时 DeskCluster 没写在注册表里也跟着取两位都开（RkgDispCalcDeskClusterDefault），
// 两个口各有三个平面，系统才会给窗口程序做叠加；写 Mpo = 0 同时回到 Esmart 桌面，是整套叠加的回退开关。
#define RKG_DISP_REG_MPO          L"Mpo"
#define RKG_DISP_DEF_MPO          1u

// 本口池的平面数（0、1、2），按 Disp->Mpo 现读层序与归属之后调用纯函数。qai.c 用它决定两个能力位。
// 开关为 0、端口号越界或 Disp 为空时返回 0。任意 IRQL（只读寄存器与开关值）。
ULONG RkgDispMpoPoolPlanes(_In_ PRKG_DISP Disp, _In_ ULONG Port);

// 本口有没有叠加池与池的第一层叠加窗口（RKG_DISP_WIN_*）。qai.c 据此回答"每个有叠加池的口，第一层叠加窗口都是
// Cluster 窗口"（RKGPU_ADAPTER_HW_F_AFBC_OVL_SCANOUT）。池按窗口布局算、不看当前拓扑（复制时第二个口只报桌面
// 这一条不算）：这个答案在打开适配器时读一次，要在设备的整个生命期里不随拓扑变。有池返回 1 并写 *OverlayWin；
// 开关为 0、口不在 PortMask 里或池只有桌面时返回 0、*OverlayWin 写 0。任意 IRQL（只读寄存器与开关值）。
ULONG RkgDispMpoPoolOverlay(_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ ULONG *OverlayWin);

// 启动日志：写 Mpo 的取值与来源、每个在 PortMask 里的口的池（窗口、槽、混合器与不可用原因）。
// Mpo 为 0 时按 1 算一遍布局，仍把窗口与槽写出来，并在行尾注明叠加平面没启用。PASSIVE，只在 RkgDispCreate 里调一次。
VOID RkgDispMpoStartup(_In_ PRKG_DISP Disp, _In_ ULONG FromRegistry);

// 两个显示 DDI。能力查询按本源的平面数填 DXGKARG_GETMULTIPLANEOVERLAYCAPS；核对把第 3 版的平面表
// 转成纯结构的输入，交给 RkgDispCalcMpoCheck3。两者都在 PASSIVE，不写硬件、不分配。
DXGKDDI_GETMULTIPLANEOVERLAYCAPS RkgDispGetMultiPlaneOverlayCaps;
DXGKDDI_CHECKMULTIPLANEOVERLAYSUPPORT3 RkgDispCheckMultiPlaneOverlaySupport3;

// 合成后能力查询。只在开关 PostComp 的有效值为 1 时安装（ddi.c 的显示 DDI 段）；没安装时系统替驱动返回
// 放大与缩小倍率 1.0/1.0。按 RkgDispPostCompAtLoad 的结果填两个倍率，每次调用写一行日志。PASSIVE，不写硬件。
DXGKDDI_GETPOSTCOMPOSITIONCAPS RkgDispGetPostCompositionCaps;

// ---- 探查档的自退出 ---------------------------------------------------------------------------------------------------
// 执行入口（dispout_mpo.c）：只在 PASSIVE 做，别的 IRQL 直接返回、留给下一个 PASSIVE 调用点。调用点是超时恢复之后
// 一定会来的几处：能力查询、核对与模式切换的设扫描地址（dwm 重建设备时依次调）。Where 写进日志。
VOID RkgDispMpoProbeExitCheck(_In_ PGPU_DEVICE Dev, _In_ PCSTR Where);

// ---- 多平面翻页的完成上报（dispout_flip.c） ---------------------------------------------------------------------------
// 填一张垂直同步通知。Kind 是 RkgDispCalcVsyncKind 的回值：RKG_DISP_VSYNC_CRTC 按地址填 CrtcVsync，
// RKG_DISP_VSYNC_MPO2 填 CrtcVsyncWithMultiPlaneOverlay2，已生效的一笔（Scan，调用方按 MpoScanGen 读的一份；层 0 的
// 编号是 Scan->Id[0]）里编号非 0 的每一层一项。RKG_DISP_VSYNC_MPO3 填 CrtcVsyncWithMultiPlaneOverlay3：本源有日志
// 缓冲的每一层一项 {层号, 日志的写下标}，下标在中断同步里读。Info 与 Info3 是调用方栈上的数组
// （RKG_DISP_MPO_MAX_PLANES 项），DxgkCbNotifyInterrupt 是同步调用，这里当场用，返回后不用。DISPATCH（DPC）调用；
// MPO2 时层 0 编号变化的前 8 次与之后每 3600 次写一行日志，MPO3 不计"收下未报"。Notify 是调用方是否调
// RkgNotifyInterrupt（RkgDispHwfqNotifyWanted 的结论）：MPO3 且为 FALSE 时这一张不上报，只写一次原因（源、目标、
// 各层的中断目标与已生效编号）。
struct _RKG_DISP_MPO_SET;   // dispout_mpo.h 的 RKG_DISP_MPO_SET（本头在后面才包含它）
VOID RkgDispVsyncFill(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Target, _In_ ULONG64 Pa,
                      _In_ const struct _RKG_DISP_MPO_SET *Scan, _In_ uint32_t Kind, _In_ BOOLEAN Notify,
                      _Out_ DXGKARGCB_NOTIFY_INTERRUPT_DATA *Data,
                      _Out_writes_(RKG_DISP_MPO_LOG_PLANES) DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2 *Info,
                      _Out_ RKG_DISP_HWFQ_INFO3 *Info3);

// ---- 图层池的启用与撤回（dispout_mpo.c） ------------------------------------------------------------------
// 启用：端口绑上桌面之后，对池里那个关着的叠加窗口写两个 AXI 读通道号（CTRL1 的 [8:4]、[16:12]）、总线号
// （AXI_CTRL bit1）与窗口延迟（SMART_DLY_NUM 的 23 那一字节），三笔一起提交；首次启用前记下整字 CTRL1。
// 池报不出两个平面、窗口已经开着、ESMART 电源域关着、读通道号与同总线的桌面窗口撞号时不写寄存器，按（口，原因）
// 只写第一次原因日志。调用点：第二个口在 RkgDispLayerBindGeom 末尾；第一个口在 RkgDispCursorStart（HwCursor = 0 时）。
VOID RkgDispMpoPoolEnable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);

// 撤回：关本口的叠加窗口（清 WIN_EN，格式位不动）并提交、读回，清掉翻页记录里用这些窗口的层（按 MpoFlipWin 反查源）。
// 读通道号与总线号不写回。没启用时是空操作、可重复调。调用点：桌面解绑（RkgDispLayerUnbind）、关输出与复制模式进出（都经桌面解绑或停设备）、
// 停设备（RkgDispStop 的关表那一步之前）、第一个口的 RkgDispCursorStop 与整组写回之后的 RkgDispCursorAfterRestore。
VOID RkgDispMpoPoolDisable(_Inout_ PRKG_DISP Disp, _In_ ULONG Port);
VOID RkgDispMpoPoolDisableAll(_Inout_ PRKG_DISP Disp);

// 关本口池里的一个叠加窗口：清它的使能位（Cluster 是 WIN_CTRL0 与 CLUSTER_CTRL 的 bit0），与本口 CFG_DONE 一起提交、
// 等提交位自清、读回使能位，并清掉用这个窗口的层记录与这一格的启用记录。窗口按编号给（CLUSTER0 的编号是 0，所以不按
// "0 = 没有窗口"判）。返回 TRUE = 窗口已关净（含本来就没开）；撤回与 CLUSTER0 的搬口共用它。
BOOLEAN RkgDispMpoPoolCloseWindow(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t WinNo);

// 按池再写一遍每个口的结论行（格式与启动那一行相同）：混合槽划分或 CLUSTER0 的归属改过之后，池与层的数目跟着两个
// 共享寄存器的现值变，切片按这些行判。Mpo 取当前开关的值；没报出来的口照写"no pool"。
VOID RkgDispMpoPoolLogPorts(_In_ PRKG_DISP Disp);

// 立体源的右视图窗口：借本口池里的第一个叠加窗口，还的时候关窗并清借用记录。Borrow 返回 TRUE 并把窗口号写进 *WinNo：
// 第一个叠加窗口可以是 CLUSTER0（编号就是 0），所以"借到没有"看返回值、不看窗口号；已经借给同一个源时幂等（返回 TRUE
// 与同一个窗口号），借给别的源或池报不出两个平面时返回 FALSE。两个入口都只在 PASSIVE 的 VidPN 提交事务里调。
// RightWrites 只排右视图窗口的写表，不提交，供翻页与桌面窗口同一笔 CFG_DONE；回笔数，0 = 参数或窗口不合格。
BOOLEAN RkgDispMpoStereoBorrow(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port, _Out_ uint32_t *WinNo);
VOID RkgDispMpoStereoReturn(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port);
BOOLEAN RkgDispMpoStereoRightClose(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Window);
uint32_t RkgDispMpoStereoRightWrites(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ uint32_t Window,
                                     _In_ uint32_t Format, _In_ uint32_t Pitch, _In_ uint32_t Width,
                                     _In_ uint32_t Height, _In_ uint32_t RightLine, _In_ ULONG64 Pa,
                                     _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max);

// 蓝屏：关两个口上还开着的叠加窗口（清使能位，再发本口的 CFG_DONE），让蓝屏画面不被叠加平面盖住。清单与复位同一份
// （dispout_mpo.h 的 RkgDispCalcMpoResetWrites）。任意 IRQL：不等待、不拿锁、不分配、不写日志、不动记录。
// 调用点 RkgDispPostSystemDisplayEnable。
VOID RkgDispMpoBsClose(_Inout_ PRKG_DISP Disp);

// 复位：关两个口上还开着的全部叠加窗口（池启用记录与翻页记录里的都算），清掉层 1、层 2 的多平面记录（待确认与已扫的
// 编号和地址、收下记录、这一层用哪个窗口）；桌面窗口一笔不写、照旧扫描，层 0 的记录不动，之后系统发
// 单平面翻页时只换桌面地址。清单是 dispout_mpo.h 的 RkgDispCalcMpoResetWrites；在中断同步里读记录与使能位并写寄存器，
// 中断没连上或同步没执行时直接做；不等待提交自清。回来后写一行日志：关了哪些窗口、写了几笔、哪些口发了 CFG_DONE。
// 调用点：超时恢复两个阶段（ddi.c）与停止设备关表那一步（RkgDispStop；交回固件与重启设备都经它）。PASSIVE。
VOID RkgDispMpoPlanesReset(_In_ PGPU_DEVICE Dev, _In_opt_z_ PCSTR Where);
// 整卡复位返回之前停止 VOP2 对光圈段缓冲的扫描（实现在 dispout_core.c）：先在出帧的口上等还没锁存的提交自清（同一预算；
// 有在等的提交时写一行，等不到时为 W），再读回 8 个图层窗口的使能位、归属的视频端口与
// 扫描地址，按 RkgDispCalcTdrScanClose 关掉扫描地址在光圈之内的窗口，与各口 CFG_DONE 经中断同步一笔写出，再在出帧的
// 口上等提交位自清（预算 100 ms、5 ms 一步）。关了桌面窗口的口清掉层 0 的几何记录，下一笔写整张窗口表的翻页把窗口重开。
// 每次写一行 I（每个关掉的窗口、地址、等了多久、读回的使能位）；等不到时另写一行 W，仍然返回。没有显示上下文、VOP2 没
// 映射、IOMMU 没就绪或 Cluster 电源域关着时一笔不写。调用点：DxgkDdiResetFromTimeout（ddi.c），在清空硬件翻转队列之后：
// 队列不空时中断的回放会在读完窗口状态之后重开窗口或换地址。PASSIVE，调用方持 Disp->Lock（RkgDispTdrLockEnter）：
// 本 DDI 与其它 DDI 互斥，驱动自己的线程与工作项（热插拔线程的链路重建会关第二个口、可能关 Cluster 域）不受这一保证，
// 持锁才使"先核电源域、再读写窗口块"与它们串行。ISR 与 DPC 仍会进入，写组经中断同步与它们串行。
VOID RkgDispTdrScanStop(_In_ PGPU_DEVICE Dev, _In_opt_z_ PCSTR Where);
// 整卡复位显示一段的取锁与放锁（实现在 dispout_core.c，RkgDispTdrScanStop 旁）。Phase 是下面两个值之一。
//   * Enter：取 Disp->Lock（无限等待：持锁方在持锁期间不等系统回调、GPU 或另一个 DDI，清单见
//     docs/kmd/recovery/tdr/design.md）；Phase 为 RESET 时随后置 TdrDisplayHold、清 TdrRelinkDefers，写一行 I。
//   * Leave：Phase 为 RESTART 时先清 TdrDisplayHold，写一行 I（带这段复位里延后的链路重建拍数），再放锁。
// 没有显示上下文时两者都什么都不做。PASSIVE；调用方是 ddi.c 的两个超时恢复 DDI，同一 DDI 里成对调用。
#define RKG_DISP_TDR_PHASE_RESET    0u   // DxgkDdiResetFromTimeout 的显示一段
#define RKG_DISP_TDR_PHASE_RESTART  1u   // DxgkDdiRestartFromTimeout 的显示一段
VOID RkgDispTdrLockEnter(_In_ PGPU_DEVICE Dev, _In_ ULONG Phase);
VOID RkgDispTdrLockLeave(_In_ PGPU_DEVICE Dev, _In_ ULONG Phase);
// 只复位一个口：本口的整组写回或恢复重写了窗口寄存器之后调。与 RkgDispMpoPlanesReset 同一份清单与记录口径，只取这个口的
// 候选、只清这个口的池窗口与这个口上的源的层 1、层 2 记录，并清掉本口的池启用记录（MpoOverlayOn/Win），调用方随后按池
// 重新启用（RkgDispMpoPoolEnable）。PASSIVE，调用方持 Disp->Lock。
VOID RkgDispMpoPortReset(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_z_ PCSTR Where);
// 只关一个口的全部叠加窗口与这个口的记录，活动 stereo 右窗也关（与 RkgDispMpoPlanesReset 同一份清单与撤销口径，
// 只取这个口）。停止设备的两段用：第一个口在按快照写回之前关，第二个口在自己的关输出（link off、图层解绑、VP1 与
// PHY1）之后关，排在与旧路径相同的时刻。PASSIVE；停止路径在设备停止的单线程里调（此刻没有别的写入方），持锁的调用方
// 与 RkgDispMpoPortReset 相同。
VOID RkgDispMpoPlanesResetPort(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_z_ PCSTR Where);

// ---- 两个平面一笔提交（dispout_mpo.c） -------------------------------------------------------------------
// 下面两个原型按值用 RKG_DISP_MPO_FLIP，它在本文件末尾追加包含的纯头里（dispout_mpo.h：不依赖内核头，
// 主机单测也包含它）。放在末尾的理由：本文件的包含顺序是 rk3588gpu.h → dispout_regs.h → 本文件，纯头在哪一行
// 包含都一样，追加在末尾不动已有的行。
#include "dispout_mpo.h"

// 一笔提交的完成记账（dispout_mpo.c；规则见 dispout_mpo.h 的 RKG_DISP_MPO_SET，记录见 RKG_DISP 末尾"一笔提交的完成
// 记账"一组）。除 RkgDispMpoPublish 与 RkgDispMpoScanRead 以外都只在中断同步里调：设扫描地址的 DDI 与 ISR 已在里面，
// PASSIVE 的调用方经 RkgDispMpoRecSync 进去。
//   RkgDispMpoPend：把（源，层）记进待生效的一笔（编号、窗口 MST、关掉没有），这一笔没有写组序号时打上 MpoCommitSeq + 1。
//   RkgDispMpoPendDrop：把 Layers（位 L = 层 L）从待生效的一笔里去掉（这几层已直接记成已生效）。
//   RkgDispMpoScanPut：把 Set 里的层不等帧起点直接合进已生效的一笔（口关着、源不可见、被拒），并从待生效的一笔里去掉。
//   RkgDispMpoLatch：ISR 判待生效的一笔整笔生效之后调：层 0 的地址搬进 ScanPa，各层编号合进已生效的一笔，待生效清空，
//     各层编号按 Confirmed 写成翻页日志（Confirmed 为 FALSE 表示需要确认的口为 0：记已取消）。
//   RkgDispMpoRecordsClear：清（源，层）在两笔里的记录与"这一层用哪个窗口"（撤回与复位）。回清掉的非 0 项数。
//   RkgDispMpoOpenBits：两笔合起来看本源开着的叠加层（位 0 = 层 1、位 1 = 层 2；平面集合变化行用，判据
//     RkgDispCalcMpoSetOpen）。
//   RkgDispMpoPublish：设扫描地址的 DDI 把这次的寄存器与 CFG_DONE 都写完之后调，发布写组。任意 IRQL。
//   RkgDispMpoScanRead：DPC 读已生效的一笔（各层编号、地址与关掉的层），按 MpoScanGen 读到一致的一份返回 TRUE；
//     ISR 一直在改时最多读四遍，读不到时返回 FALSE，Scan 是最后一遍读到的值（可能新旧两笔各半：这一张通知比不上，
//     下一个垂直同步再报，最坏晚一帧）。
//   RkgDispMpoRecSync：在中断同步里执行 Proc（DIRQL 的调用方直接执行；中断没连上时没有并发的 ISR，直接执行）。
VOID RkgDispMpoPend(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer, _In_ ULONG64 Id, _In_ ULONG64 Mst,
                    _In_ BOOLEAN Closed);
VOID RkgDispMpoPendDrop(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layers);
VOID RkgDispMpoScanPut(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ const RKG_DISP_MPO_SET *Set);
VOID RkgDispMpoLatch(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ BOOLEAN Confirmed);
ULONG RkgDispMpoRecordsClear(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer);
ULONG RkgDispMpoOpenBits(_In_ PRKG_DISP Disp, _In_ ULONG Source);
VOID RkgDispMpoPublish(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);
BOOLEAN RkgDispMpoScanRead(_In_ PRKG_DISP Disp, _In_ ULONG Source, _Out_ RKG_DISP_MPO_SET *Scan);
VOID RkgDispMpoRecSync(_Inout_ PRKG_DISP Disp, _In_ BOOLEAN (*Proc)(_In_ PVOID Ctx), _In_ PVOID Ctx);

// DriverEntry 读 Parameters\PostComp（合成后缩放开关），按 RkgDispCalcMpoPostCompSwitch 定有效值并写启动日志，
// 回判定结果。须在 RkgDispWantedAtLoad 之后调；显示 DDI 没挂时不读注册表、不写日志，结果是有效值 0。
// 结果记在 dispout_core.c，本次加载内都经 RkgDispPostCompAtLoad 取它，不再读注册表：DDI 表在 DriverEntry 定下，
// DDI 的安装、类型 16 的应答与能力查询因此用同一个值。
const RKG_DISP_MPO_POSTCOMP_SWITCH *RkgDispPostCompWantedAtLoad(_In_ PCUNICODE_STRING RegistryPath);
// DriverEntry 记下的 PostComp 判定结果。DriverEntry 之后只读，任意 IRQL。
const RKG_DISP_MPO_POSTCOMP_SWITCH *RkgDispPostCompAtLoad(VOID);

// ---- 桌面窗口的层 0 写表（层 0 带缩放的那一支；翻页一侧用） ------------------------------------------
// 排本口桌面窗口的整张写清单，几何按 L0 的复合几何（RkgDispMpoLayer0Table，与核对同一张表）；其余与
// RkgDispVop2DeskTableWrites 相同。回笔数，0 = 参数不可用。
uint32_t RkgDispVop2DeskTableWritesL0(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                                      _In_ ULONG64 Pa, _In_opt_ const RKG_DISP_MPO_LAYER0_GEOM *L0,
                                      _Out_writes_(Max) RKG_DISP_WIN_WRITE *Out, _In_ uint32_t Max,
                                      _Out_opt_ RKG_DISP_WRITE_WHY *Why);
// 每帧的轻量路径，层 0 带缩放的那一支：整张表按 L0 的复合几何排，转换位与可见性照并入，与本帧地址同一笔
// CFG_DONE。TRUE = 写了，FALSE = 排不出来、一笔都没写。可在 DIRQL 调用。
BOOLEAN RkgDispIssueDeskTableL0(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ const RKG_DISP_DESK_BUF *Buf,
                                _In_ ULONG64 Pa, _In_ const RKG_DISP_MPO_LAYER0_GEOM *L0);
// 读本口的窗口几何记录（序号保护，与翻页同一读法）：返回 1 = 读到一份完整的记录；0 = 没有记录或正赶上改写
// （层 0 的核对与翻页都按 1:1 复合）。任意 IRQL，不拿锁。
uint32_t RkgDispDeskGeomReadOk(_In_ PRKG_DISP Disp, _In_ ULONG Port, _Out_ RKG_DISP_WIN_GEOM *Out);
// 层 0 几何变化的那一行经日志环由 DPC 写出（DIRQL 上 GpuLog 丢弃）：Text 是几何行本身（"layer 0 geometry …"）。
// 每口前 32 次写出，之后只计数。任意 IRQL。
VOID RkgDispMpoDeskGeomNote(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Port, _In_ PCSTR Text);

// 一次多平面设扫描地址的调用（拒绝行与通过行要写它的平面）。第 1 版没有第 3 版的平面表，ppPlanes 为空。
typedef struct _RKG_DISP_MPO_CALL {
  PGPU_DEVICE                                  Dev;
  ULONG                                        Version;      // 1 或 3
  ULONG                                        Source;
  ULONG                                        PlaneCount;
  const DXGK_MULTIPLANE_OVERLAY_PLANE3 *const *ppPlanes;     // 第 3 版的平面表（可能为空，记录时逐项判空）
  // 层 0 的段号与段地址。第 1 版从平面 0 取，第 3 版在层号归位之后填；拒绝时按它们把这次翻页
  // 记成已扫，仍能报完成。读不出层 0 的调用留 0。
  ULONG64                                      DeskAddr;
  ULONG                                        DeskSegment;
  // 层 0 平面的源与目标矩形（第 3 版层 0 开着时从平面属性原样搬入，DeskHasRect 置 1；其余路径全 0——桌面窗口
  // 按整幅 1:1 扫）。每帧写点据此判"这一笔的层 0 几何与上一次写进桌面窗口的相同还是不同"（DeskL0）。
  int32_t                                      DeskSrcLeft;
  int32_t                                      DeskSrcTop;
  int32_t                                      DeskSrcRight;
  int32_t                                      DeskSrcBottom;
  int32_t                                      DeskDstLeft;
  int32_t                                      DeskDstTop;
  int32_t                                      DeskDstRight;
  int32_t                                      DeskDstBottom;
  // 层 0 平面的拉伸质量（PlaneAttributes.StretchQuality 经 RkgDispCalcMpoFlipQuality 换算，0 按 2）：带缩放的层 0
  // 按它选桌面窗口横向放大的滤波（RkgDispCalcMpoSclFilter），其余路径全 0。
  ULONG                                        DeskStretchQuality;
  ULONG                                        DeskHasRect;
  // 这次调用已经走了拒绝路径并记好了完成（RkgDispMpoFlipRejectNote / RkgDispFlipRefuse 置 1）。
  // 两个入口据此不把这一次算成放行（MpoCount / Mpo3Count 不加、不写通过行），第 3 版入口还据此跳过"收下"的
  // 两笔诊断记录与集合变化行；排写清单失败那一支也据它返回成功。
  ULONG                                        Refused;
  // 本体拒绝之后回填的两项（RkgDispFlipRefuse）：这次由谁报完成（RKG_DISP_FLIP_REFUSE_*）与"已经写进硬件的
  // 笔"的说明（字符串常量，"no register written" 或慢路径/写点那几支已写的笔）。入口写拒绝行用。
  uint32_t                                     RefuseReport;
  PCSTR                                        RefuseWrote;
} RKG_DISP_MPO_CALL;

// 排一次多平面提交的写清单。Set 是这次调用按层号归位的结果（RkgDispCalcMpoLayerSet）：开着的叠加层排写表，
// 提了而关着的叠加层记进清单的 OvClose，没提的层不动。DeskPa 是层 0 的段内地址，这次不换桌面时传 0。
// 先读分配记录、换算段地址，再交给纯函数 RkgDispCalcMpoFlipTable 排表（分配与源矩形的判据在写表里，与核对同一份）；任何一条不合就
// 整次拒绝、一笔不写，经 RkgDispMpoFlipRejectNote 计数并写原因。不写寄存器、不发 CFG_DONE：写清单由
// RkgDispMpoFlipEmit 写，提交由翻页本体（或只换叠加平面的那一路）发。中断同步里调（不拿锁、不分配）。
BOOLEAN RkgDispMpoFlipPrepare(_In_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call,
                              _In_ const RKG_DISP_MPO_LAYER_SET *Set, _In_ ULONG64 DeskPa,
                              _Out_ RKG_DISP_MPO_FLIP *Out);

// 只提层 0（不提叠加层、层 0 开着）的第 3 版翻页：把层 0 的状态记进本口（与 RkgDispMpoFlipPrepare 同一规则、
// 同一个纯函数 RkgDispCalcMpoLayer0Plan），本口有开着的叠加层时排一张写桌面混合器四笔的清单
// （RkgDispCalcMpoDeskOnlyTable，第 0 笔留位给桌面地址），由翻页本体与桌面地址同一笔 CFG_DONE 写出去；没有开着的
// 叠加层、求不到口或桌面窗口在本口首槽不经混合器时给空清单（Flip->Port = RKG_DISP_PORT_COUNT，一笔不写）。
// 层 0 的状态改变时按口限频记一行（前 RKG_DISP_MPO_FLIP_LOG_FIRST 次，之后只计数）。中断同步里调：不拿锁、不分配。
VOID RkgDispMpoDeskOnlyPrepare(_In_ PRKG_DISP Disp, _In_ RKG_DISP_MPO_CALL *Call,
                               _In_ const RKG_DISP_MPO_LAYER_SET *Set, _Out_ RKG_DISP_MPO_FLIP *Flip);

// 两个设扫描地址 DDI 的入口自己的每一次拒绝都经这里：计本版本的拒绝数（MpoReject 或 Mpo3Reject）、按（源，原因）
// 的 MpoFlipRejects 格、0xE03 的"最近一次拒绝"，再按源限频记一条拒绝行（源、平面数、各平面、原因、字段、取值与
// 返回码）。Plane/Layer 是造成拒绝的平面，Why 是字段码说不清的补充（可为空，会被拷贝）。
// 平面表读得出来时先按 RkgDispMpoFlipRefuseMark 记好完成（零写入、各层编号记成已扫），行尾补一句这笔怎样报完成，
// 返回 STATUS_SUCCESS；读不出来（空表、空平面指针、超过三个平面、源号越界、没有显示上下文）时保留
// STATUS_INVALID_PARAMETER，行里的返回码也是它。任意 IRQL：不拿锁、不分配；DIRQL 时这一行进日志环，由 DPC 写出。
NTSTATUS RkgDispMpoFlipRejectNote(_Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call, _In_ ULONG Port,
                                  _In_ ULONG Plane, _In_ ULONG Layer, _In_ uint32_t Reason, _In_ uint32_t Field,
                                  _In_ int32_t Value, _In_opt_ PCSTR Why);

// 翻页本体拒绝之后的那一条拒绝行（入口在 RkgDispMpoApply 里写）：完成已经由本体记好，这里只计数与写行——
// 本版本的拒绝数、按（源，原因）的格子、0xE03 的"最近一次拒绝"，行经日志环由 DPC 写出。原因沿用 FL_PORT
// （"口接不下这次翻转"），value 沿用本体原先回给系统的 0xc000000d，便于与旧日志对比；status 是这次的返回码
// （STATUS_SUCCESS）。Wrote 是本体的写入情况，Report 是"由谁报完成"。返回 STATUS_SUCCESS。
NTSTATUS RkgDispMpoFlipRefuseNote(_Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call, _In_ ULONG Port,
                                  _In_ ULONG Plane, _In_ ULONG Layer, _In_opt_ PCSTR Why, _In_opt_ PCSTR Wrote,
                                  _In_ uint32_t Report);

// 第 3 版收下一次写或关叠加窗口的翻页之后调：按源限频记一条通过行，各平面带上选中的窗口（层 0 是本口的桌面窗口，
// 叠加层取写清单的 OvWin）与这次关掉的层。任意 IRQL，口径同上。
VOID RkgDispMpoFlipPassNote(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_MPO_CALL *Call,
                            _In_ const RKG_DISP_MPO_FLIP *Flip);

// 第 3 版调用的分类（dispout_mpo.h 的 RKG_DISP_MPO_RAW_KIND_*）：按平面表里前 RKG_DISP_MPO_MAX_PLANES 个平面的
// Enabled 与 PresentId 判，空的平面表与空的平面指针按"没有开着的平面、编号 0"算。第 1 版的调用没有平面表
// （ppPlanes 为空），总是回 OFF_SYS，所以只对第 3 版的调用有意义。任意 IRQL，只读平面表。
uint32_t RkgDispMpoRawKindOf(_In_ const RKG_DISP_MPO_CALL *Call);

// 执行一次第 3 版设扫描地址调用（DDI 入口与回放共用）：HDR 元数据、原始参数行、本体、关层记账、集合变化行、
// 发布，次序与拆分之前逐项相同。回放（Replay 非 0）的参数由队列里的快照重建，原始参数行不写（另记 replayed）。
// Publish 为 FALSE 时这一次不发布写组：帧开始时的回放把同一源的几项写进同一笔写组，全部执行完由调用方发布一次。
// Refused（可空）回这一次是否走了拒绝路径（记账已做好、零写入）。IRQL 同 DDI 入口：PASSIVE 与设备中断级都可调；
// 不拿锁、不分配。
NTSTATUS RkgDispMpo3Run(_In_ PGPU_DEVICE Dev,
                        _Inout_ IN_OUT_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3
                            pSetVidPnSourceAddressWithMultiPlaneOverlay3,
                        _In_ BOOLEAN Replay, _In_ BOOLEAN Publish, _Out_opt_ ULONG *Refused);

// 第 3 版入口在已声明时的判定与入队（dispout_hwfq.c）：读本源各层的队列与现在、按 RkgHwfqCalcSubmit 取处置；
// 入队的保存快照，重试的写 OutputFlags 并记原因。返回 RKG_HWFQ_ACT_*（PASS_THROUGH、IMMEDIATE、ENQUEUE、
// RETRY_BUSY、RETRY_FULL），只有重试时已写 OutputFlags。入口在中断同步之外调，队列的读写在本函数里进同步。
// Snap 由入口给出：判定通过时它装着这一次调用的快照，立即执行的那一条路径据它记"最近一次执行的配置"。
uint32_t RkgDispHwfqSubmit(_Inout_ PRKG_DISP Disp, _In_ PGPU_DEVICE Dev,
                           _Inout_ IN_OUT_PDXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3
                               pSetVidPnSourceAddressWithMultiPlaneOverlay3,
                           _Out_ RKG_HWFQ_SNAP *Snap);

// 一次执行成功（没走拒绝路径）之后记下各层"最近一次执行的配置"（中断同步里改）：立即执行之后由入口调，
// 回放由帧开始时的执行调。任意 IRQL，不分配。
VOID RkgDispHwfqNoteExecuted(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ const RKG_HWFQ_SNAP *Snap);

// 第 3 版设扫描地址的原始参数行（诊断）：执行一次调用时在本体之前调，按 RkgDispCalcMpoRawDue 限次记一条；
// 本源的合成后参数与上一次不同时另记一条（RkgDispCalcMpoFlipPostDue，每源最多 RKG_DISP_MPO_FLIP_POST_LINES 条）。
// 入队的那一次不写（调用还没在目标时刻执行），回放的那一次也不写（同一笔在入口已经记过）。
// 写调用本身的字段与最多三个平面的全部字段（结构布局见 dispout_mpo.c 开头的编译期核对）。只读系统给的结构，
// 不改任何记录与寄存器，不影响这次调用的处理与返回值。任意 IRQL；DIRQL 时经日志环由 DPC 写出。
VOID RkgDispMpoRawNote(_Inout_ PRKG_DISP Disp, _In_ PGPU_DEVICE Dev,
                       _In_ const DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3 *Arg);

// 把日志环里还没写出的记录写成日志行（DPC 里调，DISPATCH）。被新记录盖掉的条数另写一行。
VOID RkgDispMpoFlipLogDrain(_Inout_ PRKG_DISP Disp);

// 把硬件翻转队列积累的待写原因行写成日志行（DPC 里调，DISPATCH，紧跟 RkgDispMpoFlipLogDrain）：每源每层第一次
// 没有日志缓冲而丢弃、两个中断级的 DDI 的两种原因（入参为空、源或层越界）各第一次、入队判定的两种重试原因
// （每源每种第一次）、没有显示上下文的第一次。设备中断级只置待写：GpuLogWrite 在 IRQL 高于 DISPATCH 时直接返回。
VOID RkgDispHwfqLogDrain(_Inout_ PRKG_DISP Disp);

// 统计行：DPC 每 10 秒至多检查一次，某一层的十三项计数与上一次写出的不同时写这一层的一行
// （disp.hwfq: source <S> layer <L>: immediate … flushed）。计数取各层与各源的现有字段。DISPATCH。
VOID RkgDispHwfqStatsDrain(_Inout_ PRKG_DISP Disp);

// 停设备时的一行合计：源、层与十二项计数（次序按 RKG_DISP_HWFQ_STAT_*）。在销毁路径上、日志与中断都排空
// 之后调一次；PASSIVE。
VOID RkgDispHwfqCountsLog(_In_opt_ PRKG_DISP Disp);

// 所有源所有层的七项合计（Escape 0xE0E 的 hwfq_* 字段）：与停设备时的合计行同一份计数，随时可读。
// PASSIVE；没声明或从没用过队列时各项与层数都是 0。
VOID RkgDispHwfqTotalsFill(_In_opt_ PRKG_DISP Disp, _Out_ PRKG_HWFQ_TOTALS Out);

// 声明结论（qai.c 每次 DRIVERCAPS 重算，显示一侧只看它）与"本源至少一层有日志缓冲"：类型 18 判定的两个输入。
// 任意 IRQL，只读记录。
BOOLEAN RkgDispHwfqDeclared(_In_opt_ PRKG_DISP Disp);
BOOLEAN RkgDispHwfqLogBuf(_In_opt_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer);
BOOLEAN RkgDispHwfqLogBufAny(_In_opt_ PRKG_DISP Disp, _In_ ULONG Source);

// 一层的日志写下标：中断同步里读，与 ISR 的写入互斥。DISPATCH 或更低。没有缓冲时返回 0。
ULONG RkgDispHwfqLogIndex(_In_opt_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Layer);

// 任一源的队列还有项：ControlInterrupt 关中断时置保持位、DPC 判何时撤。任意 IRQL，只原子读 Count。
BOOLEAN RkgDispHwfqQueueNonEmpty(_In_opt_ PRKG_DISP Disp);

// 清空与冻结（DSP-SCAN-HWFQ-CAN）。清空的来源：系统在模式切换、电源切换与停机之前完成或取消队列，这些时刻到达的
// 翻页本不应该在队列里；下面几处清空只防系统之外的情形（例如驱动自己的超时恢复留下的项）。
// Flush 的 Where：日志行的位置名与"每处第一次"的位（RKG_DISP.Hwfq.FlushSeen）。每处最多写一行，此后只计数。
#define RKG_DISP_HWFQ_FLUSH_VIDPN       0u   // 提交 VidPn：目标位图要变的源
#define RKG_DISP_HWFQ_FLUSH_SCAN_V1     1u   // 第 1 版设扫描地址
#define RKG_DISP_HWFQ_FLUSH_MPO_V1      2u   // 第 1 版多平面入口
#define RKG_DISP_HWFQ_FLUSH_TDR_RESET   3u   // 超时恢复第一阶段
#define RKG_DISP_HWFQ_FLUSH_TDR_RESTART 4u   // 超时恢复第二阶段
#define RKG_DISP_HWFQ_FLUSH_HANDBACK    5u   // 停机交回
#define RKG_DISP_HWFQ_FLUSH_DESTROY     6u   // 停设备
#define RKG_DISP_HWFQ_FLUSH_COUNT       7u

// 清空一个源或全部源的队列（入口在中断同步里改队列）。Source 为 RKG_HWFQ_FLUSH_ALL 时清全部源。
// Log 非 0：每项按层写一条已取消的翻页日志（编号 0 的层不写），计 flushed；Log 为 0：丢弃、不写日志，并把各层的
// 日志环指针清空（系统在这些时刻重建自己的翻页状态）。队列清空后保留各层"最近一次执行的配置"。
// 未声明时队列本来就是空的。清掉项时该处第一次写一行（记已取消 'W'、丢弃 'I'），此后只计数。
// IRQL：PASSIVE 或设备中断级；不拿锁、不分配。
VOID RkgDispHwfqFlush(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ BOOLEAN Log, _In_ ULONG Where);

// 冻结（蓝屏的 SystemDisplayEnable 调）：只置一次冻结位。此后 ISR 不选不回放、入口不入队、取消不取项。
// 任意 IRQL；不拿锁、不分配、不写日志、不改队列。
VOID RkgDispHwfqFreeze(_Inout_ PRKG_DISP Disp);

// 2.9 的 CancelQueuedFlips 与 3.0 的 CancelFlips（设备中断级）：同步取消队列里还没写进影子寄存器的项，一律回
// STATUS_SUCCESS，出参给每层被取走的第一项的编号（没有时 0）；同步取消的项由系统自己记成取消，驱动不写翻页
// 日志。实体在 dispout_hwfq.c，只在 3.0 档编入，所以声明也包在 #if 里；2.9 档由 ddi.c 的记录桩作答。
#if RKG_DDI_LEVEL >= 30
NTSTATUS RkgDispHwfqCancelQueuedFlips(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CANCELQUEUEDFLIPS pArgs);
NTSTATUS RkgDispHwfqCancelFlips(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CANCELFLIPS pArgs);
#endif

// 这一次垂直同步要不要上报类型 18：读三层的中断目标与镜像的 FS_FIELD，走纯函数 RkgHwfqCalcNotify。FS_FIELD 开着且
// 有一层的中断目标不是 UINT64_MAX 时每次都报。DISPATCH。
BOOLEAN RkgDispHwfqNotifyWanted(_In_opt_ PRKG_DISP Disp, _In_ ULONG Source);

// 回放队里的一项（帧开始时的执行调，中断同步里）：按快照重建一次第 3 版调用、执行一次（原始参数行不写）、
// 记 replayed 与"最近一次执行的配置"。Slot 是队列里的下标，Source 是源号。回放与立即执行经过同一个本体。
// 这一次不发布写组：同一源的几项由 RkgDispHwfqIsr 全部回放完之后发布一次。IRQL：设备中断级（ISR）可调，
// 不拿锁、不分配。返回本体的返回码。
NTSTATUS RkgDispHwfqReplay(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Slot);

// 按移除位图整理一源的队列（帧开始时的执行与取消调，中断同步里）：Remove[i] 非 0 的项（摘要与快照）丢掉，
// 其余按下标次序前移，项数减掉移除的个数。位图项数不足时没覆盖到的项保留。不写日志、不计数。
VOID RkgDispHwfqQueueCompact(_Inout_ PRKG_DISP_HWFQ_SOURCE Queue, _In_ const uint32_t *Remove, _In_ ULONG Count);

// 生效、覆盖与直接记账三处共用的日志写入（中断同步或 ISR 里调，任意 IRQL，不拿锁、不分配、不写日志行）：
// Mask 的每一层，编号非 0 的写一条翻页日志。Shown 非 0 时记已显示（时间戳取这一次帧开始的计数），否则记已取消
// （时间戳 0）；已显示的一条晚于该层的目标时刻加一帧时计 late。编号 0 的层不写，这些层也不占队列的项。
VOID RkgDispHwfqRetire(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ ULONG Mask, _In_ const ULONG64 *Ids,
                       _In_ BOOLEAN Shown);

// 帧开始时的执行（ISR 在各源的生效确认之后调）：每个源取节拍口、算下一次帧起点、按 RkgHwfqCalcSelect 选择，
// 已到时的项逐项回放（同一笔写组）、更早的同层项记已取消，最后发布一次。未声明、冻结或队列空时什么也不做。
// DIRQL：只读自己的记录、只写寄存器与内存，不写日志行、不拿锁、不分配。
VOID RkgDispHwfqIsr(_Inout_ PRKG_DISP Disp);

// 把写清单从第 1 笔写起（第 0 笔是桌面地址，归翻页本体的桌面写点），按掩码读改写，不发 CFG_DONE：由调用方紧接着
// 写桌面地址与那一笔 CFG_DONE，两者一起生效。写之前先把叠加平面的编号与地址记进待确认的那一份（编号先于地址）。
// DIRQL 可调：不拿锁、不分配、不写日志。
VOID RkgDispMpoFlipEmit(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_ ULONG Source, _In_ const RKG_DISP_MPO_FLIP *Table);

// ---- 0xE03 出参末尾追加的多平面叠加状态（追加在文件末尾） ------------------------------------------
// 位置：紧接 rkgpu_disp_state（共享头 §16，200 字节）之后，本文件的每个结构不放进共享头：0xE03 的出参只在末尾追加，
// 共享头的 rkgpu_disp_state 一个字段、一个偏移都没动，所以老的调用方（缓冲只有 200 字节）读到的与改动前逐字节相同。
// 写不写这一块看出参缓冲：容得下 200 + sizeof(RKG_DISP_MPO_STATE) 就写并把出参字节数报成 200 + 240，容不下就只写前
// 200 字节、报 200（见 escape.c 的 RkgEscDispState）。填充函数在 dispout_mpo.c，只在 PASSIVE 读寄存器。
#define RKG_DISP_MPO_STATE_VERSION 1u

// 一口的池与叠加平面的当前状态。地址与编号取两处：WinPa 是这次现读叠加窗口的 REGION0_YRGB_MST（窗口关着时留着上次的
// 地址，硬件就是这样），ScanPa/ScanId 是驱动记下的"已确认扫到的那一份"（层 1 的 MpoScanPa/MpoScanId，撤回时清成 0）。
typedef struct _RKG_DISP_MPO_PORT_STATE {
  ULONG64 WinPa;         //   0 现读叠加窗口 REGION0_YRGB_MST（没有窗口时为 0）
  ULONG64 ScanPa;        //   8 已确认扫出的叠加平面地址（软件记；0 = 没有）
  ULONG64 ScanId;        //  16 上面那个地址的 PresentId（0 = 没有）
  ULONG   Port;          //  24 端口号（0 = 第一个口、1 = 第二个口）
  ULONG   Feed;          //  28 为本口提供画面的源号（Tgt[Port].Feed；0xFF = 没有）
  ULONG   Planes;        //  32 池给的平面数（0、1、2；现算，开关为 0 时按 1 算布局）
  ULONG   OverlayOn;     //  36 本驱动已启用这个叠加窗口（Disp->MpoOverlayOn）
  ULONG   OverlayWin;    //  40 池里本口的叠加窗口（RKG_DISP_WIN_*；没有时为 0，看 Planes 判）
  ULONG   WinEn;         //  44 现读这个窗口的 WIN_EN（REGION0_CTRL bit0）
  ULONG   DesktopWin;    //  48 池里本口的桌面窗口
  ULONG   Reserved;      //  52
} RKG_DISP_MPO_PORT_STATE;      // 56

typedef struct _RKG_DISP_MPO_STATE {
  ULONG                    Size;          //    0 sizeof(RKG_DISP_MPO_STATE) = 240
  ULONG                    Version;       //    4 RKG_DISP_MPO_STATE_VERSION
  ULONG                    Mpo;           //    8 开关 Mpo 的原值
  ULONG                    MpoCapsOn;     //   12 适配器报了多平面叠加
  ULONG                    FlipCount;     //   16 两平面写清单排出来的次数（Disp->MpoFlipCount）
  ULONG                    RejTotal;      //   20 两个源加起来被拒的次数
  ULONG                    LastSrc;       //   24 最近一次拒绝的源号（0xFF = 没有拒绝过）
  ULONG                    LastPlane;     //   28 最近一次拒绝的平面序号（平面表里的下标）
  ULONG                    LastLayer;     //   32 最近一次拒绝的层号
  ULONG                    LastPort;      //   36 最近一次拒绝的端口号
  ULONG                    LastWhy;       //   40 最近一次拒绝的原因码（RKG_DISP_MPO_FL_*）
  ULONG                    LastField;     //   44 最近一次拒绝的字段码（RKG_DISP_MPO_WF_*）
  ULONG                    LastValue;     //   48 最近一次拒绝的取值（按 32 位原样，有符号值由工具转）
  ULONG                    Reserved0;     //   52
  CHAR                     LastText[RKG_DISP_MPO_WHY_CHARS];   //   56 原因名（RkgDispCalcMpoFlipName），零结尾
  ULONG                    RejSrc[RKG_DISP_DIAG_SRCS];         //  120 每源被拒的次数（只有源 0、1，见 RKG_DISP_DIAG_SRCS）
  RKG_DISP_MPO_PORT_STATE  Port[RKG_DISP_PORT_COUNT];          //  128 一口一块
} RKG_DISP_MPO_STATE;      // 240

// 这一块的长度就是 0xE03 里旧读者认的字节数：源数与目标数改 3 时它不能变。
C_ASSERT(sizeof(RKG_DISP_MPO_STATE) == 240);

// 填充上面那一块：读层序、归属、池与两个叠加窗口（只读），把计数与最近一次拒绝搬进去。PASSIVE。
// Disp 为空时整块清 0 并把 Size/Version 写好（与 rkgpu_disp_state 在 Disp 为空时的口径一致）。
// Regs 为 FALSE（调用方判定 VOP2 不能读：适配器不在 D0 或窗口没映射）时不读任何寄存器：每口的池（Planes、
// DesktopWin、OverlayWin）与叠加窗口的 WinEn、WinPa 留 0，计数、拒绝记录与软件记下的扫描地址仍然搬。
VOID RkgDispMpoStateFill(_In_ PRKG_DISP Disp, _In_ BOOLEAN Regs, _Out_ RKG_DISP_MPO_STATE *Out);

// ---- 0xE03 出参末尾追加的桌面窗口状态（追加在 RKG_DISP_MPO_STATE 之后） ----------------------------
// 位置：紧接 RKG_DISP_MPO_STATE（240 字节）之后。0xE03 的出参只在末尾追加，前面的块一个字节不动，老的调用方
// （缓冲只有 200 或 200+240 字节）读到的与改动前逐字节相同。写不写这一块看出参缓冲：容得下
// 200 + 240 + sizeof(RKG_DISP_DESK_STATE) 就写并把出参字节数报足，容不下就只写前面的块（escape.c 的
// RkgEscDispState）。填充函数在 dispout_vop2.c（换窗执行函数同一文件），只在 PASSIVE 读。
// 换窗的结果码 RKG_DISP_DESK_R_* 在 dispout_regs.h 的桌面窗口一节（主机单测只包含那一个纯头）。
#define RKG_DISP_DESK_STATE_VERSION 1u

typedef struct _RKG_DISP_DESK_STATE {
  ULONG Size;          //    0 sizeof(RKG_DISP_DESK_STATE) = 96
  ULONG Version;       //    4 RKG_DISP_DESK_STATE_VERSION
  ULONG DeskCluster;   //    8 开关 DeskCluster 的原值（RKG_DISP.DeskCluster）
  ULONG Port0Win;      //   12 第一个口当前桌面窗口记录（RKG_DISP.DeskWin[0]）
  ULONG Port1Win;      //   16 第二个口当前桌面窗口记录（RKG_DISP.DeskWin[1]）
  ULONG FwdTries;      //   20 换到 CLUSTER2 的尝试次数（含失败）
  ULONG FwdOk;         //   24 换到 CLUSTER2 的成功次数
  ULONG BackTries;     //   28 换回 ESMART2 的尝试次数（含失败）
  ULONG BackOk;        //   32 换回 ESMART2 的成功次数
  ULONG LastDir;       //   36 最近一次的方向（0 = →CLUSTER2、1 = →ESMART2；0xFF = 没换过）
  ULONG LastResult;    //   40 最近一次的结果码（RKG_DISP_DESK_R_*）
  ULONG Reserved;      //   44
  CHAR  LastWhy[RKG_DISP_DESK_WHY_CHARS];   //   48 最近一次的原因名（RkgDispCalcDeskSwName），零结尾
} RKG_DISP_DESK_STATE;      // 96

// 这一块的长度就是 0xE03 里旧读者认的字节数。
C_ASSERT(sizeof(RKG_DISP_DESK_STATE) == 96);

// 填充上面那一块：搬计数与记录，不读寄存器。Disp 为空时整块清 0 并把 Size/Version 写好（与 rkgpu_disp_state
// 在 Disp 为空时的口径一致）。
VOID RkgDispDeskStateFill(_In_ PRKG_DISP Disp, _Out_ RKG_DISP_DESK_STATE *Out);

// ---- 0xE03 出参末尾追加的两个多平面 DDI 的计数（追加在 RKG_DISP_DESK_STATE 之后） --------------------
// 位置：紧接 RKG_DISP_DESK_STATE（出参偏移 536）之后。前面的块一个字节不动，老的调用方（缓冲只有 200、440 或 536
// 字节）读到的与改动前逐字节相同。缓冲容得下 536 + sizeof(RKG_DISP_MPO_DDI_STATE) 才写这一块（escape.c 的
// RkgEscDispState）。填充函数在 dispout_mpo.c，只搬计数，不读寄存器。计数的归属见 RKG_DISP 末尾的结论计数一节。
// 第 2 版在这一块末尾追加每源最近一次完成上报的记录（Now 与 Vsync[]），整块从 104 字节变成 352 字节，前 104 字节一个
// 字段都不动。escape.c 按 sizeof 判缓冲：只给 640 字节的老调用方从此拿不到这一块（出参报 536），新工具给 888 字节。
#define RKG_DISP_MPO_DDI_STATE_VERSION 2u

// 一个源最近一次完成上报（DPC 写的记录，见 RKG_DISP 末尾"完成上报的诊断"一节）。时刻是 100 ns 单位，与日志行首同一个钟。
typedef struct _RKG_DISP_MPO_VSYNC_REC {
  ULONG64 RepId[3];        //    0 最近一张通知里层 0～2 的编号（0 = 这一层不在通知里；按地址报时全 0）
  ULONG64 DoneId[3];       //   24 各层报出过的最近一个非 0 编号
  ULONG64 AccId[3];        //   48 各层第 3 版翻页收下的最新编号（不等于 DoneId 就是还没报出）
  ULONG64 AccT[3];         //   72 上面那个编号收下的时刻
  ULONG64 RepT;            //   96 最近一张通知的时刻（0 = 还没报过）
  ULONG64 ChangeT;         //  104 通知里的编号上一次变的时刻
  ULONG   RepKind;         //  112 最近一张通知的类型（RKG_DISP_VSYNC_*；0 = 还没报过）
  ULONG   WaitLines;       //  116 本源写过的 500 ms 等待行数
} RKG_DISP_MPO_VSYNC_REC;  // 120

typedef struct _RKG_DISP_MPO_DDI_STATE {
  ULONG Size;                                  //    0 sizeof(RKG_DISP_MPO_DDI_STATE) = 352
  ULONG Version;                               //    4 RKG_DISP_MPO_DDI_STATE_VERSION
  ULONG CheckCalls[RKG_DISP_DIAG_SRCS];        //    8 每源核对的调用次数（一次调用涉及该源记一次；只有源 0、1）
  ULONG CheckPass[RKG_DISP_DIAG_SRCS];         //   16 其中放行的次数
  ULONG CheckReject[RKG_DISP_DIAG_SRCS];       //   24 其中拒绝的次数（整次拒绝时涉及的源都记）
  ULONG CheckEmpty;                            //   32 平面数为 0 的调用（关平面，放行）
  ULONG CheckNoSource;                         //   36 平面数非 0 却没有合法源的调用（拒）
  ULONG CapsCalls[RKG_DISP_DIAG_SRCS];         //   40 每源能力查询的调用次数
  ULONG CapsBadSource;                         //   48 源号越界的能力查询
  ULONG Reserved;                              //   52
  ULONG CapsLast[RKG_DISP_DIAG_SRCS][6];       //   56 每源最近一次报的六个字段：MaxPlanes、MaxRGBPlanes、MaxYUVPlanes、
                                               //      OverlayCaps、MaxStretchFactor 与 MaxShrinkFactor 的位型
  ULONG64 Now;                                 //  104 填这一块的时刻（100 ns），工具据此算"多久以前"
  RKG_DISP_MPO_VSYNC_REC Vsync[RKG_DISP_DIAG_SRCS];   //  112 每源最近一次完成上报（每源 120 字节；只有源 0、1）
} RKG_DISP_MPO_DDI_STATE;      // 352

// 这一块的长度就是 0xE03 里旧读者认的字节数：源数与目标数改 3 时它不能变。
C_ASSERT(sizeof(RKG_DISP_MPO_DDI_STATE) == 352);

// 填充上面那一块。Disp 为空时整块清 0 并把 Size/Version 写好（与另外两块的口径一致）。PASSIVE。
VOID RkgDispMpoDdiStateFill(_In_ PRKG_DISP Disp, _Out_ RKG_DISP_MPO_DDI_STATE *Out);

// 换第一个口的桌面窗口（执行函数，dispout_vop2.c）。ToWin 是目标窗口（RKG_DISP_WIN_CLUSTER2 或
// RKG_DISP_WIN_ESMART2）：记录已等于目标时是空操作（返回 TRUE，不写寄存器、不记日志）；正向按
// RkgDispCalcPort0DeskFwdPlan 的前置执行，反向按 RkgDispCalcPort0DeskBackWrites 执行。一笔 CFG_DONE 提交，
// 确认并读回一致才改 DeskWin[0]；正向读回不符当场按快照写回（留在 ESMART2），反向失败也把记录搬回 ESMART2
// （写 W 行带读回值：随后的整组写回与交回都按 ESMART2 的偏移写，记录必须先行）。Where 写进日志（"takeover"、
// "stop"）。PASSIVE；调用方保证与每帧翻页互斥（StartDevice 里、停止设备收完两条线程之后）。
BOOLEAN RkgDispPort0DeskSwitchTo(_Inout_ PRKG_DISP Disp, _In_ ULONG ToWin, _In_ PCSTR Where);
// 两个桌面窗口都不出画面时把第一个口的桌面记录从 ESMART2 搬到 CLUSTER2：接管时 VP2 不出帧或桌面窗口已为分页关掉
// （Geom 为 NULL），或换模式第 6 步已关掉桌面窗口（Geom 是要记的新几何，按 Cluster 类核对缩放）。只写两个窗口的关窗位与
// 层序，一笔 CFG_DONE（端口 0 不出帧时只进影子寄存器、不等）；之后由翻页按新主表面打开 CLUSTER2。判定是
// RkgDispCalcPort0DeskClosedPlan。记录已是 CLUSTER2 时是空操作返回 TRUE；不搬时返回 FALSE，同一原因只在第一次写一行（开关
// 没设时不写）。PASSIVE，与每帧翻页互斥（StartDevice 里，或第 6 步持 Disp->Lock）。
BOOLEAN RkgDispPort0DeskToClusterClosed(_Inout_ PRKG_DISP Disp, _In_opt_ const RKG_DISP_WIN_GEOM *Geom,
                                        _In_ PCSTR Where);
// 同上，供与每帧翻页并发的调用方（10 秒重写回线程在快照写回之后）：前置判定、写组与日志相同，Geom 取空（窗口几何不变）；
// 写组、本口 CFG_DONE、作废层 0 几何记录与改 DeskWin[0] 在同一个中断同步例程里做，翻页看不到中间态。之后在 PASSIVE 等提交
// 位自清，没确认也不回滚。返回 TRUE = 记录已是 CLUSTER2。PASSIVE，调用方持 Disp->Lock（与提交、显示器电源 DDI 互斥）。
BOOLEAN RkgDispPort0DeskToClusterLive(_Inout_ PRKG_DISP Disp, _In_ PCSTR Where);

// ---- 第二个口点亮序列内的 EDID 读取（原型追加在文件末尾） ----
// 判"这一次点亮要不要在点亮序列内读一次 EDID"：第二个口、开关 DeepColor 非 0 且目标缓存没有有效
// EDID 时为真。点亮前读不了 EDID（DDC 的 I2CM 要控制器三路内部时钟，最早在 VP1 出时序之后全开；PHY1 在
// 复位中读它会 SError），所以序列先按 8 位配、VP 出时序后读一次再定位深。定义在
// dispout_edid.c（纯函数，主机单测直接链），点亮序列的调用点在 dispout_mode.c 的 RkgDispModeProgram。
uint32_t RkgDispEdidLightPending(uint32_t Port, uint32_t DeepColor, uint32_t EdidValid, uint32_t EdidLen);
// 点亮序列内读 EDID 失败时位深结论行的覆盖原因名（定义在 dispout_edid.c，同一判断的失败分支用）。
extern const char RkgDispDeepEdidFailName[];

// ---- 多平面完成上报的诊断（原型追加在文件末尾） ----
// 第 3 版翻页收下之后本源开着的叠加层变了（开或关）时记一条集合变化行：源、口、平面数、调用前后开着的叠加层、
// 每个平面的层号与 PresentId，关掉的层带上这一笔给它的编号。每次都写、不限频（集合变化一次退出只有一两次）。
// Old/New 的位 0 = 层 1、位 1 = 层 2。任意 IRQL：DIRQL 记进日志环由 DPC 写出（同 RkgDispMpoFlipPassNote）。
VOID RkgDispMpoSetNote(_Inout_ PRKG_DISP Disp, _In_ const RKG_DISP_MPO_CALL *Call, _In_ ULONG Port, _In_ ULONG Old,
                       _In_ ULONG New, _In_ NTSTATUS Status);

// TargetState 的 ConnectionChangeId 在连接变化接口没挂（开关 ConnChange 为 0，或 SetTimings 不挂）时恒为这个常量，
// 同一会话里不随路径变化；接口挂着时状态相同抄记录里的编号、否则用队列的同一个计数器取新编号（链路状态不入队），
// 见 docs/display/monitors/connector-change/design.md 的"设置时序的目标状态"。
#define RKG_DISP_SET_TIMING_CONN_ID     1ull

// RkgDispCalcWireFormat 的结果按开关 DeepColor 截位（为 0 时 RGB、4:4:4 与 4:2:0 只留 8 位，4:2:2 一组原样）、
// 再去掉锁相环表里算不出参数的位深（dispout_vidpn.c）。报给系统的线路格式位（目标模式集与类型 19 的应答）都经它，
// 签名与 RkgDispCalcWireFormat 相同。纯计算，任意 IRQL。
uint32_t RkgDispVidpnWireFormat(uint32_t DeepColor, uint32_t WireFormat, uint32_t Port,
                                const RKG_DISP_EDID_INFO *Info, uint32_t PixelKhz, uint32_t Vic,
                                uint32_t SetTimings);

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

// ---- 被拒翻转的完成记账（追加在文件末尾） --------------------------------------------------------------

// 当前实际在扫描出帧（会产生垂直同步）的目标位图（bit0 端口 0、bit1 端口 1、bit2 目标 2）。
// 定义在 dispout_irq.c，经纯函数 RkgDispCalcReadyMask 计算；中断确认、垂直同步代报与全部翻页路径共用这一入口。
uint32_t RkgDispReadyMask(_In_opt_ PRKG_DISP Disp);
// 一个源待生效的一笔要等哪些目标的帧起点确认（位图同上）：按源的 TargetMask 与就绪位图取要写的目标，去掉 PortPowerOff
// 非 0 的口。为 0 时没有帧起点可等，写组发布即整笔生效。定义在 dispout_irq.c；中断里的确认（RkgDispIsrConfirm）与第 3 版
// 翻页关掉的层的记账（dispout_flip.c 的 RkgDispMpoCallRecord）共用，两处对"要不要等帧起点"的结论相同。任意 IRQL。
ULONG RkgDispConfirmTargets(_In_ PRKG_DISP Disp, _In_ ULONG Source);

// 按镜像写三个 VP 的 INT_EN（定义在 dispout_irq.c）。调用方持 Disp->Lock，并已把镜像从 Prev 更新为 New。
// 位值取 New 里的 RKG_DISP_IRQ_LINE1(目标)：本口有周期帧通知时行标志 1 的使能随帧开始（场）位一起写；
// 口一直开着而只有这一位变化时，只写这一位的写使能与数据，不动帧开始（场）位。
VOID RkgDispIrqApply(_Inout_ PRKG_DISP Disp, _In_ ULONG Prev, _In_ ULONG New,
                     _Out_writes_(RKG_DISP_TGT_COUNT) ULONG *En);

// 当某源下没有任何正在扫描的端口时，在翻页写组发布后立即锁存待生效记录；若整张适配器上没有任何端口在扫描，同时排队一次
// 适配器 DPC 上报完成，防止翻页队列因缺少硬件帧起点中断而超时。定义在 dispout_irq.c。
VOID RkgDispQueueNoScanVsync(_Inout_ PRKG_DISP Disp, _In_ ULONG Source);

// 把一笔被拒的翻转的图层 0 记成已扫（不写寄存器）：按 RkgDispCalcFlipRefuse 的结论写 Src[].ScanPa /
// ScanPresentId / ScanSeq，清 PendingPa / PendingPresentId，置或清 ScanRefused。Src 为空或源号越界时什么
// 都不做，返回 0（那种调用没有可记的源记录，调用方保留原返回码）。Plan 非空时回填纯函数的结论（日志用）。
// 定义在 dispout_flip.c；调用方是翻页本体与两个多平面入口的拒绝路径。
uint32_t RkgDispFlipRefuseMark(_Inout_ PRKG_DISP Disp, _In_ ULONG Source, _In_ uint64_t Addr, _In_ uint64_t Pa,
                               _In_ uint64_t PresentId, _In_ LONG CommitSeq,
                               _Out_opt_ RKG_DISP_FLIP_REFUSE *Plan);

// 把纯函数算好的一笔记账写回源记录（不写寄存器）：先清待确认、再写已扫。返回 1 = 写好了；源号越界或 Plan 为空
// 返回 0。翻页本体的拒绝按 RkgDispCalcFlipBranch 的输出调它，多平面入口经 RkgDispFlipRefuseMark 调它。
uint32_t RkgDispFlipRefuseMarkPlan(_Inout_ PRKG_DISP Disp, _In_ ULONG Source,
                                   _In_ const RKG_DISP_FLIP_REFUSE *Plan, _In_ LONG CommitSeq);

// 多平面提交被拒时，把平面表里各叠加层与关着的层 0 的编号直接记成已生效（RkgDispMpoScanPut），并置 Call->Refused。
// 窗口一笔没写：开着的层照旧显示上一张内容，关掉的层下一次翻页再处理。KeepWritten 为 TRUE 时（这一笔的叠加窗口笔
// 已进影子寄存器）已在待生效的一笔里的层不动：它们随之后任一笔本口 CFG_DONE 生效，由中断整笔搬成已生效再报。
// 返回 1 = 记好了。定义在 dispout_mpo.c；调用方是翻页本体（带 Flip 的那一路）与 RkgDispMpoFlipRejectNote。
uint32_t RkgDispMpoFlipRefusePages(_Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call, _In_ BOOLEAN KeepWritten);

// 多平面入口的一次拒绝：按层 0（Call->DeskSegment / DeskAddr）与各叠加平面记成已扫，再置 Call->Refused。
// 返回 1 = 记好了（这次调用的 DDI 返回 STATUS_SUCCESS），Report 返回 RKG_DISP_FLIP_REFUSE_*（日志用）；0 = 读不出
// 平面表或源号越界（保留 STATUS_INVALID_PARAMETER，见 docs/display/mpo/plane-flip/design.md 的"拒绝之后"
// 一节）。定义在 dispout_mpo.c。
uint32_t RkgDispMpoFlipRefuseMark(_Inout_ PRKG_DISP Disp, _Inout_ RKG_DISP_MPO_CALL *Call,
                                  _Out_opt_ uint32_t *Report);

// ---- 桌面窗口 AFBC 写表的窗口几何 ----
// AFBC 布局只换格式、AFBC 解码与地址那几格；源矩形、目标矩形与缩放取与线性表同一份窗口几何（RKG_DISP_WIN_GEOM）。
// 记下本口桌面窗口的窗口几何（dispout_vop2.c）：Geom 为空时把记录置无效。只由绑定与换模式第 6 步在写完窗口、确认
// 提交之后调；PASSIVE，调用者持 Disp->Lock（同一口的写入方因此不并发）。读取方见 RKG_DISP 的 DeskGeom 一节。
VOID RkgDispDeskGeomPublish(_Inout_ PRKG_DISP Disp, _In_ ULONG Port, _In_opt_ const RKG_DISP_WIN_GEOM *Geom);

// ---- 打开 HDR 时系统要的源模式像素格式与线路格式（追加在文件末尾） ----------------------------------------------------
// 系统打开 HDR 时，最佳模式逻辑按输出色彩空间定一种 HDR 主表面像素格式，再用它核对源模式的像素格式：FP16 一档只认
// D3DDDIFMT_A16B16G16R16F（113），10 位一档只认 A2B10G10R10（31）或 A2R10G10B10（35）（dxgkrnl 的
// BmlPixelFormatMatchHdrPixelFormat，见 docs/display/hdr/auto-color/platform.md 的"主表面像素格式与线路"）。本驱动只
// 声明 10 位 ARGB 扫描（HdrARGB10ScanoutSupport），源模式集里只有 8 位格式时对不上，系统保持 SDR、不调时序提交。
#define RKG_DISP_FMT_A2B10G10R10       31u   // D3DDDIFMT_A2B10G10R10（shared/d3dukmdt.h）

// ---- 0xE03 出参末尾的第 5～7 块：Present、多平面翻页计数与 Gamma 查找表 ----------------------------------------------------
// 位置依次接在 RKG_DISP_WIRE_STATE（出参偏移 888，64 字节）之后：Present 块在 952、多平面计数块在 1000、Gamma 块在
// 1032，整份出参 1096 字节。escape.c 的 RkgEscDispState 按块表逐块判"缓冲容得下"才写，前面的块一个字节不动；
// 每块以 Size、Version 开头，计数一律用完整宽度的字段。三块的填充都在 escape.c，只搬 RKG_DISP 的计数与装表记录；
// Gamma 块另读 VOP2 的三个寄存器，读之前判适配器在 D0，不在 D0 时 RegsValid 为 0、寄存器字段为 0。
#define RKG_DISP_PRESENT_STATE_VERSION   1u
#define RKG_DISP_MPO_COUNT_STATE_VERSION 1u
#define RKG_DISP_GAMMA_DIAG_VERSION     1u

typedef struct _RKG_DISP_PRESENT_STATE {
  ULONG   Size;                             //   0 sizeof(RKG_DISP_PRESENT_STATE) = 48
  ULONG   Version;                          //   4 RKG_DISP_PRESENT_STATE_VERSION
  ULONG64 Calls;                            //   8 DxgkDdiPresent 的调用总数（Disp->PresentCalls）
  ULONG64 Reject;                           //  16 返回 STATUS_NOT_SUPPORTED 的次数（Disp->PresentReject）
  ULONG   Kinds[RKG_DISP_PRESENT_KINDS];    //  24 按 RKG_DISP_PRESENT_* 分类：flip、blt、fill、other
  ULONG   Reserved[2];                      //  40 0
} RKG_DISP_PRESENT_STATE;                   //  48

// 两版多平面翻页 DDI（SetVidPnSourceAddressWithMultiPlaneOverlay 第 1 版与第 3 版）各自收下、关平面与拒绝的次数
typedef struct _RKG_DISP_MPO_COUNT_STATE {
  ULONG Size;                               //   0 sizeof(RKG_DISP_MPO_COUNT_STATE) = 32
  ULONG Version;                            //   4 RKG_DISP_MPO_COUNT_STATE_VERSION
  ULONG V1Count;                            //   8 第 1 版收下的次数（Disp->MpoCount）
  ULONG V1Off;                              //  12 第 1 版关平面（平面数 0 或没写地址）的次数（Disp->MpoOff）
  ULONG V1Reject;                           //  16 第 1 版被拒的次数（Disp->MpoReject）
  ULONG V3Count;                            //  20 第 3 版收下的次数（Disp->Mpo3Count）
  ULONG V3Off;                              //  24 第 3 版关平面的次数（Disp->Mpo3Off）
  ULONG V3Reject;                           //  28 第 3 版被拒的次数，即源 1 每帧翻页被拒的次数（Disp->Mpo3Reject）
} RKG_DISP_MPO_COUNT_STATE;                 //  32

typedef struct _RKG_DISP_GAMMA_DIAG_PORT {
  ULONG Last;                               //   0 最后一次装表的结果码（RKG_DISP_GAMMA_*，失败的装表也写）
  ULONG On;                                 //   4 1 = 这个口的表装着
  ULONG Count;                              //   8 成功装表的次数
  ULONG LutEn;                              //  12 VP DSP_CTRL bit28（LUT 使能）；RegsValid 为 0 时是 0
  ULONG GammaUpdate;                        //  16 VP DSP_CTRL bit22（Gamma 更新）；RegsValid 为 0 时是 0
} RKG_DISP_GAMMA_DIAG_PORT;                //  20

typedef struct _RKG_DISP_GAMMA_DIAG {
  ULONG Size;                               //   0 sizeof(RKG_DISP_GAMMA_DIAG) = 64
  ULONG Version;                            //   4 RKG_DISP_GAMMA_DIAG_VERSION
  ULONG Valid;                              //   8 1 = 有显示上下文；0 时其余字段都是 0
  ULONG RegsValid;                          //  12 1 = 本次查询读了 VOP2 的寄存器（适配器在 D0、VOP2 窗口已映射）
  ULONG RegsSkipped;                        //  16 驱动加载以来因适配器不在 D0 而没读寄存器的查询次数
  ULONG LutPortSel;                         //  20 LUT_PORT_SEL [13:12]；RegsValid 为 0 时是 0
  RKG_DISP_GAMMA_DIAG_PORT Port[RKG_DISP_PORT_COUNT];   //  24 每口一份，下标 = 端口号
} RKG_DISP_GAMMA_DIAG;                     //  64

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_PRESENT_STATE) == 48, "RKG_DISP_PRESENT_STATE is 48 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_MPO_COUNT_STATE) == 32, "RKG_DISP_MPO_COUNT_STATE is 32 bytes");
RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_GAMMA_DIAG) == 64, "RKG_DISP_GAMMA_DIAG is 64 bytes");

// ---- 0xE03 出参末尾的第 8 块：VOP2 系统中断（追加在 RKG_DISP_GAMMA_DIAG 之后） --------------------------------------------
// 位置接在 Gamma 块（出参偏移 1032，64 字节）之后，起点 1096，整份出参 1120 字节。填充在 dispout_irq.c
// （RkgDispIrqStateFill）：只搬 ISR 记下的计数与状态，不读寄存器。Disp 为空时整块清 0，只写 Size、Version。
#define RKG_DISP_IRQ_STATE_VERSION 1u

typedef struct _RKG_DISP_IRQ_STATE {
  ULONG Size;                                         //   0 sizeof(RKG_DISP_IRQ_STATE) = 24
  ULONG Version;                                      //   4 RKG_DISP_IRQ_STATE_VERSION
  ULONG BusErr[RKG_DISP_VOP2_SYS_INT_COUNT];          //   8 SYS0、SYS1 的 BUS_ERRPR 次数（每次设备启动以来）
  ULONG BusErrStatus[RKG_DISP_VOP2_SYS_INT_COUNT];    //  16 最近一次读到的非 0 INT_STATUS（0 = 没有过）
} RKG_DISP_IRQ_STATE;                                 //  24

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_IRQ_STATE) == 24, "RKG_DISP_IRQ_STATE is 24 bytes");

VOID RkgDispIrqStateFill(_In_opt_ PRKG_DISP Disp, _Out_ RKG_DISP_IRQ_STATE *Out);

// ---- 0xE03 出参末尾的第 9 块：目标 2（DP）的状态（追加在 RKG_DISP_IRQ_STATE 之后） --------------------------------------------
// 位置接在 VOP2 系统中断块（出参偏移 1096，24 字节）之后，起点 1120，整份出参 1276 字节。块以 Size、Version 开头，
// 与其他八块的标识方式相同。填充在 escape.c 的 RkgEscDispFillDp：只搬 RKG_DP 与 RKG_DPCONN 的记录与 Tgt[2] 的连接态，
// 不读寄存器、不发 AUX、不等待，因此不看适配器在不在 D0。没有显示上下文时除 Size、Version 与下面几个"未读取"哨兵外
// 都是 0。
// 读不到的字段写 RKG_DISP_DP_UNREAD：连接器驱动的状态快照与目标 2 的接上、断开次数由热插拔处置记录，记录它们的那部分
// 还没有代码时读者看到的是这个哨兵，不是 0。
#define RKG_DISP_DP_STATE_VERSION 1u
#define RKG_DISP_DP_UNREAD        0xFFFFFFFFu

typedef struct _RKG_DISP_DP_STATE {
  ULONG Size;             //   0 sizeof(RKG_DISP_DP_STATE) = 156
  ULONG Version;          //   4 RKG_DISP_DP_STATE_VERSION
  ULONG Valid;            //   8 1 = 有显示上下文；0 时除哨兵字段外都是 0
  ULONG DpPort;           //  12 归一后的 DpPort（RkgDispReadSwitch 返回 0 或 1）
  ULONG Mapped;           //  16 1 = DP0 的寄存器窗口已映射（RkgDpAttach 接受了长度）
  ULONG Bound;            //  20 1 = 连接器驱动的接口已绑定（RKG_DPCONN.Bound）
  ULONG Binds;            //  24 连接器接口绑定的次数（重新绑定也计）
  // 最近一次 RK3588USBC_DP_STATE 快照的关键字段（热插拔处置每拍抄进 RKG_DISP.DpStats）。热插拔线程还没有取过快照、
  // 或没有显示上下文时写 RKG_DISP_DP_UNREAD。取值含义见 usbc/usbc_dpif.h 的同名成员。
  ULONG Available;        //  28
  ULONG DpConfigured;     //  32
  ULONG PinAssignment;    //  36 USBC_PIN_ASSIGNMENT_*
  ULONG DpLanes;          //  40
  ULONG HpdHigh;          //  44
  ULONG HpdSeq;           //  48
  ULONG IrqHpdSeq;        //  52
  ULONG PhyFailed;        //  56
  // DP0 控制器（RKG_DP）的记录
  ULONG Powered;          //  60 PD_VO0、时钟与复位已就绪
  ULONG DpcdRevision;     //  64 DPCD 0x0000 的读数（0x11、0x12、0x14 等）；0 = 没读到
  ULONG MaxRate;          //  68 本次可用的最高链路速率，kHz；0 = 还没算过
  ULONG MaxLanes;         //  72 本次可用的通道数；0 = 还没算过
  ULONG Rate;             //  76 当前链路速率，kHz
  ULONG Lanes;            //  80 当前通道数
  ULONG Trained;          //  84 1 = 链路训练通过
  ULONG StreamOn;         //  88 1 = 视频流已打开
  ULONG EdidLen;          //  92 EDID 缓存的字节数
  // 目标 2 与计数。接上与断开由热插拔处置计数；训练与 AUX 的四个计数抄 RKG_DP 的同名计数。没有显示上下文时接上、
  // 断开写 RKG_DISP_DP_UNREAD。
  ULONG Connected;        //  96 Tgt[2].Connected
  ULONG ModeW;            // 100 DP 当前时序的有效区宽度；0 = 没有时序
  ULONG ModeH;            // 104 有效区高度
  ULONG ModeKhz;          // 108 像素时钟，kHz
  ULONG Connects;         // 112 接上的次数
  ULONG Disconnects;      // 116 断开的次数
  ULONG TrainOk;          // 120 训练通过的次数（RKG_DP.Trainings 减 TrainFailures；视频流打开失败也计入）
  ULONG TrainFail;        // 124 训练失败的次数（RKG_DP.TrainFailures）
  ULONG Retrain;          // 128 链路守护重训的次数（RKG_DP.Retrains）
  ULONG AuxFail;          // 132 AUX 传输失败的次数（RKG_DP.AuxFailures）
  // 最近一次失败：阶段号与读数，以及最近一次 AUX 失败的地址、状态与结果码。阶段号见 dispout_calc.h 的
  // RKG_DISP_DPFAIL_*：0 = 没有记录过失败。
  ULONG FailStage;        // 136 阶段号
  ULONG FailRead;         // 140 该阶段失败时读到的寄存器或状态值；0 = 没有记录
  ULONG AuxLastAddress;   // 144 最近一次 AUX 失败的 DPCD 地址；0 = 没有失败过
  ULONG AuxLastStatus;    // 148 那次失败的 AUX_STATUS 读数
  ULONG AuxLastResult;    // 152 那次失败的结果码（RKG_DP_AUX_*）；0 = 没有失败过
} RKG_DISP_DP_STATE;      // 156

RKGPU_W_STATIC_ASSERT(sizeof(RKG_DISP_DP_STATE) == 156, "RKG_DISP_DP_STATE is 156 bytes");

// ---- 第一个口上电失败后的延迟子设备断开上报（dispout_hpd.c 实现） ---------------------------------------------------
// RkgDispHpdQueuePort0PowerDisc：登记第一个口上电两次失败后的待报断开请求，不在此处调用系统回调。PASSIVE，调用方不持
// Disp->Lock（可持或不持 Disp->PowerReqLock）。
// RkgDispHpdKickPort0PowerDisc：当 PowerDdiInFlight 归零（已离开时序提交与电源 DDI 调用栈）且存在待报请求时，
// 唤醒热插拔线程或动态分配并排队绑定本驱动对象的 PASSIVE 工作项执行上报。调用条件：PASSIVE，调用方不持 Disp->Lock。
VOID RkgDispHpdQueuePort0PowerDisc(_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp, _In_opt_ PCSTR Why);
VOID RkgDispHpdKickPort0PowerDisc(_In_ PGPU_DEVICE Dev, _Inout_ PRKG_DISP Disp);

// ---- vop_mmu 就绪之后的蓝屏缓冲（dispout_post.c 实现） ---------------------------------------------------------------
// RkgDispPostBsBufferSync：每次提交模式之后按各目标模式的最大 宽 × 4 × 高 备一块缓冲，映射系统空间与 IOVA
// 0x0100_0000；只在变大时重新取一块，不缩小。PASSIVE，不持 Disp->Lock；就绪为 0 时是空操作（蓝屏照旧写正在扫的
// 缓冲）。失败与超过 48 MiB 时写一行 'W'，蓝屏不可用（Enable 返回 STATUS_UNSUCCESSFUL）。
// RkgDispPostBsBufferFree：放蓝屏缓冲（停机交回与设备删除时调）。先改指哑页、清整表，再解除系统映射与还页；
// 没备过时是空操作。PASSIVE。
VOID RkgDispPostBsBufferSync(_In_ PGPU_DEVICE Dev);
VOID RkgDispPostBsBufferFree(VOID);

// ---- 显示诊断的快照（dispout_diag.c 实现） ---------------------------------------------------------------------------
// RkgDispDiagCollect：把一个目标（系统的 VidPnTargetId）的原始量取进 RKG_DISP_DIAG_SNAP（dispdiag.h）。只读：不写
// 寄存器、不写显示状态、不清中断位。软件状态（连接态、模式设置、链路记录、伽马表、颜色矩阵、DP 的缓存）在
// Disp->Lock 里一次拷出，锁里只有内存拷贝；放锁后取 0xE04 的链路记录（RkgDispLinkQuery，Regs = FALSE），侵入读法
// 再读本口 VP 的 INT_RAW、数本口使能的图层。
// NoAux = TRUE 时侵入读法不发 AUX：目标 2 的 SET_POWER 按 DP 视频流是否打开推算（流已开 = D0、未开 = D3）并置
// 有效位，不读 DPCD、不算读失败。0xE04 第 2 版块用这一路；两个 DDI 读法传 FALSE，现读 DPCD 0x600（失败不重试）。
// PASSIVE、零级同步；调用方不持 Disp->Lock。适配器不在 D0 时调用方不调本函数：两个读法整体返回 STATUS_DEVICE_POWERED_OFF，
// 0xE04 第 2 版块的诊断段里寄存器来的项写 UNINITIALIZED（与 0xE03、0xE04 同一套判据，判据在调用方）。
// 回码：Snap 为空 STATUS_INVALID_PARAMETER；Disp 为空 STATUS_DRIVER_INTERNAL_ERROR（由调用者转成各自的回码）；
// 目标号 ≥ RKG_DISP_TGT_COUNT 时成功，快照只写 Target（映射函数按它报 VIDPNTARGETID_NOT_FOUND）。
// 字段的取法与快照的来源见 docs/kmd/diagnostics/display-diag/ 的 design.md 与 reference.md。
NTSTATUS RkgDispDiagCollect(_In_opt_ PRKG_DISP Disp, _In_ ULONG Target, _In_ BOOLEAN Intrusive, _In_ BOOLEAN NoAux,
                            _Out_ PRKG_DISP_DIAG_SNAP Snap);

// ---- 显示诊断接口的交出（dispout_diag.c 实现） -----------------------------------------------------------------------
// RkgDispDiagProvideInterface：QueryInterface 收到 GUID_DXGK_DISPLAY_DIAGNOSTICS_INTERFACE 时填接口并交出（版本 1、
// 48 字节）。判定次序：没有显示上下文（Dev 为空或 Dev->Disp 为空，仅渲染档或 MCDM 档）→ STATUS_NOT_SUPPORTED；版本
// 不是 1 → STATUS_NOT_SUPPORTED；接口缓冲为空或大小小于 48 → STATUS_INVALID_PARAMETER；否则填 Context（适配器）、
// 两个引用函数与两个读法，返回 STATUS_SUCCESS。拒绝时写一行 W 说明对象与取值，同一原因只写第一次。
// 两个读法：DxgkDdiGetDisplayStateNonIntrusive 与 DxgkDdiGetDisplayStateIntrusive，PASSIVE、零级同步，全程只读。
NTSTATUS RkgDispDiagProvideInterface(_In_ PGPU_DEVICE Dev, _In_ PQUERY_INTERFACE QueryInterface);

// ---- 可变刷新率的帧长引擎（dispout_vrr.c） ---------------------------------------------------------------
// 每口的状态是上面 RKG_DISP 的 Vrr[]，纯函数在 dispout_vrr.h。本头末尾包含内核一侧的原型与清空点的原因码
// （dispout_vrr_k.h 要用本文件里的 RKG_DISP 与 WDK 类型，所以不能放进纯函数头）。
#include "dispout_vrr_k.h"

// ---- 画面回读的执行层（dispout_wb.c） ---------------------------------------------------------------------------
// 释放 8 MiB 取帧缓冲：停设备、设备移除与进休眠时调，可重复调。取 Disp->Lock 之后放页（缓冲的页在 vop_mmu 自管区，
//   页表未建时 RkgVopMmuSelfFree 只清小表，不访问硬件）。Disp 为空时什么都不做。
VOID RkgDispWbRelease(_Inout_opt_ PRKG_DISP Disp);
